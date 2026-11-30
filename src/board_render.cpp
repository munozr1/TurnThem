#include "board_render.h"
#include "weapon_visual.h"
#include <algorithm>
#include <math.h>
#include "tt/weapons.h"

namespace {

const Color kFriendlyTint = {150, 210, 255, 255};
const Color kEnemyTint = {255, 115, 115, 255};

Color WithOpacity(Color color, float opacity) {
    color.a = (unsigned char)(color.a * std::clamp(opacity, 0.0f, 1.0f));
    return color;
}

Vector2 Radial(Vector2 center, float angle, float radius) {
    return {center.x + cosf(angle) * radius, center.y + sinf(angle) * radius};
}

void DrawDashedRing(Vector2 center, float radius, Color color, float phase = 0) {
    constexpr int segments = 24;
    for (int i = 0; i < segments; i++) {
        const float angle = phase + i * 2 * PI / segments;
        DrawLineEx(Radial(center, angle, radius), Radial(center, angle + 0.14f, radius), 1.5f, color);
    }
}

void DrawSupplyCrate(Vector2 center, float opacity = 1.0f) {
    const auto ink = [&](Color color) { return WithOpacity(color, opacity); };
    DrawRectangleRounded({center.x - 14, center.y - 11, 28, 23}, 0.1f, 3, ink({48, 48, 34, 255}));
    DrawRectangleRec({center.x - 12, center.y - 10, 24, 20}, ink({157, 130, 76, 255}));
    for (int y = -6; y <= 6; y += 6)
        DrawLineEx({center.x - 11, center.y + y}, {center.x + 11, center.y + y}, 1, ink({114, 92, 55, 255}));
    for (float x : {-7.0f, 5.0f}) {
        DrawRectangleRec({center.x + x, center.y - 10, 3, 20}, ink({64, 72, 55, 255}));
        DrawCircleV({center.x + x + 1, center.y - 7}, 1, ink({200, 190, 137, 255}));
    }
    DrawRectangleRec({center.x - 3, center.y - 3, 6, 6}, ink({225, 211, 157, 255}));
    DrawRectangleRec({center.x - 1, center.y - 6, 2, 12}, ink({225, 211, 157, 255}));
}

void DrawEarthworks(Vector2 center, float width, float progress, float opacity) {
    const auto ink = [&](Color color) { return WithOpacity(color, opacity); };
    const float left = center.x - width / 2;
    DrawRectangleRounded({left, center.y - 17, width, 35}, 0.15f, 3, ink({112, 90, 55, 255}));
    // Earth first, then the dark dug channel. Unfinished works remain shallow.
    const float depth = 3 + 17 * progress;
    DrawRectangleRec({left + 4, center.y - depth / 2, width - 8, depth}, ink({46, 43, 32, 255}));
    if (progress < 1) {
        for (int i = 0; i < 3; i++) {
            const float x = left + (i + 0.5f) * width / 3;
            DrawLineEx({x - 5, center.y + 5}, {x + 4, center.y - 5}, 2, ink({163, 136, 82, 255}));
        }
        return;
    }
    for (int i = 0; i < 3; i++) {
        const float x = left + (i + 0.5f) * width / 3;
        DrawLineEx({x - 10, center.y + 5}, {x + 10, center.y + 5}, 3, ink({99, 86, 59, 255}));
        DrawCircleLines((int)x, (int)center.y, 4, ink({145, 132, 95, 200}));
    }
    const int bags = std::max(3, (int)(width / 14));
    const float bag_width = (width - 4) / bags;
    for (int i = 0; i < bags; i++) {
        const Rectangle bag = {left + 2 + i * bag_width, center.y - 17, bag_width - 1, 8};
        DrawRectangleRounded(bag, 0.25f, 3, ink({159, 143, 98, 255}));
        DrawLineEx({bag.x + 2, bag.y + 2}, {bag.x + bag.width - 2, bag.y + 2}, 1, ink({193, 173, 119, 180}));
    }
    DrawRectangleRec({left + 3, center.y + 10, width - 6, 7}, ink({127, 104, 62, 255}));
    DrawLineEx({left + 3, center.y + 10}, {left + width - 3, center.y + 10}, 2, ink({167, 141, 86, 255}));
}

// One compact top-down rifleman, shared by the field, card and squad preview.
// Local y points toward the aim; the feet alternate only while marching.
void DrawTrooper(Vector2 center, Vector2 direction, float stride, Color team,
                 float opacity, bool firing, bool fallen, bool covered = false) {
    const float length = hypotf(direction.x, direction.y);
    if (length > 0.01f) { direction.x /= length; direction.y /= length; }
    else direction = {0, -1};
    if (fallen) direction = {-direction.y, direction.x};
    const auto point = [&](float x, float y) {
        return Vector2{center.x - direction.y * x + direction.x * y,
                       center.y + direction.x * x + direction.y * y};
    };
    const auto ink = [&](Color color) { return WithOpacity(color, opacity); };
    DrawEllipse((int)center.x + 1, (int)center.y + 4, 8, 5, ink({23, 27, 23, 100}));
    if (!covered) {
        DrawLineEx(point(-3, -3), point(-3, -10 + stride), 4, ink({45, 48, 38, 255}));
        DrawLineEx(point(3, -3), point(3, -10 - stride), 4, ink({45, 48, 38, 255}));
        DrawCircleV(point(-3, -10 + stride), 2, ink({28, 31, 27, 255}));
        DrawCircleV(point(3, -10 - stride), 2, ink({28, 31, 27, 255}));
    }
    // An occupied, completed trench conceals the legs and most of the torso.
    DrawLineEx(point(0, covered ? 0.0f : -5.0f), point(0, 3), covered ? 9.0f : 11.0f, ink({66, 76, 48, 255}));
    DrawLineEx(point(-4, covered ? 0.0f : -3.0f), point(-4, 3), 2, ink({145, 133, 91, 255}));
    DrawLineEx(point(4, -2), point(4, 7), 3, ink({165, 137, 98, 255}));
    // Wood stock, steel receiver and a long narrow barrel make the role readable.
    DrawLineEx(point(5, -1), point(5, 6), 3, ink({102, 72, 44, 255}));
    DrawLineEx(point(5, 6), point(5, 16), 2, ink({34, 40, 38, 255}));
    DrawCircleV(point(0, 4), 5.5f, ink({31, 38, 28, 255}));
    DrawCircleV(point(0, 5), 4.5f, ink({108, 119, 72, 255}));
    DrawLineEx(point(-4, 7), point(4, 7), 2, ink({149, 155, 103, 255}));
    DrawCircleV(point(covered ? -5.0f : 0.0f, covered ? 1.0f : -4.0f), 2.2f, ink(team));
    if (firing && !fallen) {
        DrawLineEx(point(5, 16), point(5, 23), 3, ink({247, 192, 84, 230}));
        DrawCircleV(point(5, 18), 3, ink({255, 238, 178, 255}));
    }
}

} // namespace

GameSprites::GameSprites(Atlas& atlas) : atlas_(atlas) {
    for (int i = 0; i < (int)tt::WeaponType::Count; i++) {
        // Infantry and trenches share primitive art across field and card views.
        if ((tt::WeaponType)i == tt::WeaponType::Infantry || (tt::WeaponType)i == tt::WeaponType::Trench) continue;
        const CardData card = atlas.GetCard(CardNameFor((tt::WeaponType)i));
        WeaponSprites& sprites = weapons_[i];
        for (int f = 0; f < tt::kAnimFrames && f < (int)card.animation_frames.size(); f++) {
            sprites.frames[f] = atlas.GetSprite(card.animation_frames[f]).source_rectangle;
        }
        sprites.card = atlas.GetSprite(card.card_image).source_rectangle;
    }
    shell_ = atlas.GetSprite("shell_projectile.png").source_rectangle;
    deck_ = atlas.GetSprite("Deck.png").source_rectangle;
}

const char* CardNameFor(tt::WeaponType type) {
    switch (type) {
        case tt::WeaponType::Cannon: return "cannon";
        case tt::WeaponType::SCannon: return "scannon";
        case tt::WeaponType::Infantry: return "infantry";
        case tt::WeaponType::Trench: return "trench";
        case tt::WeaponType::Count: break;
    }
    return "cannon";
}

void DrawBoard(const tt::Grid& grid, tt::Side viewer, bool deployment, tt::WeaponType deployment_type) {
    DrawRectangle(0, 0, tt::kBoardW, tt::kBoardH, Color{92, 98, 69, 255});
    for (int row = 0; row < tt::kRows; row++) {
        for (int col = 0; col < tt::kCols; col++) {
            const Rectangle rect = {(float)(col * tt::kCell), (float)(row * tt::kCell), (float)tt::kCell, (float)tt::kCell};
            const int shade = (col * 17 + row * 11) % 9;
            const Color color = {(unsigned char)(91 + shade), (unsigned char)(96 + shade), 69, 255};
            DrawRectangleRec(rect, color);
            if ((col + row * 3) % 7 == 0) {
                DrawLine((int)rect.x + 10, (int)rect.y + 24, (int)rect.x + 17, (int)rect.y + 21, Color{118, 119, 83, 140});
            }
            const auto& tile = grid.at(col, row);
            const bool ours = tile.control == tt::ControlFor(viewer);
            const bool eligible = ours && tile.supplied && !tile.contested &&
                                  (deployment_type != tt::WeaponType::Infantry || tt::InRearZone(viewer, col, row));
            if (tile.control != tt::ControlOwner::Neutral) {
                const Color team = ours ? kFriendlyTint : kEnemyTint;
                DrawRectangleRec(rect, Fade(team, deployment && (eligible || !ours) ? 0.19f : 0.075f));
                // Trace the current frontier rather than a permanent midfield line.
                const Color edge = Fade(team, deployment ? 0.75f : 0.4f);
                if (row == 0 || grid.at(col, row - 1).control != tile.control)
                    DrawLineEx({rect.x, rect.y}, {rect.x + rect.width, rect.y}, 2, edge);
                if (row == tt::kRows - 1 || grid.at(col, row + 1).control != tile.control)
                    DrawLineEx({rect.x, rect.y + rect.height}, {rect.x + rect.width, rect.y + rect.height}, 2, edge);
                if (col == 0 || grid.at(col - 1, row).control != tile.control)
                    DrawLineEx({rect.x, rect.y}, {rect.x, rect.y + rect.height}, 2, edge);
                if (col == tt::kCols - 1 || grid.at(col + 1, row).control != tile.control)
                    DrawLineEx({rect.x + rect.width, rect.y}, {rect.x + rect.width, rect.y + rect.height}, 2, edge);
            }
            if (deployment) {
                DrawRectangleLinesEx(rect, 1, Color{183, 184, 139, 60});
                if (tile.contested) {
                    DrawRectangleRec(rect, Color{209, 162, 74, 35});
                    DrawLineEx({rect.x + 14, rect.y + 14}, {rect.x + 26, rect.y + 26}, 2, Color{226, 181, 91, 160});
                    DrawLineEx({rect.x + 26, rect.y + 14}, {rect.x + 14, rect.y + 26}, 2, Color{226, 181, 91, 160});
                } else if (ours && !tile.supplied) {
                    DrawRectangleRec(rect, Color{28, 31, 28, 55});
                    DrawLineEx({rect.x + 12, rect.y + 28}, {rect.x + 28, rect.y + 12}, 2, Color{187, 183, 160, 180});
                } else if (eligible) {
                    DrawCircleV({rect.x + 5, rect.y + 5}, 1.5f, Fade(kFriendlyTint, 0.8f));
                }
                if (tile.capture_ticks > 0 && tile.challenger != tt::ControlOwner::Neutral) {
                    const float progress = std::clamp(tile.capture_ticks / (float)tt::kCaptureTicks, 0.0f, 1.0f);
                    const Color capturing = tile.challenger == tt::ControlFor(viewer) ? kFriendlyTint : kEnemyTint;
                    DrawRectangleRec({rect.x + 5, rect.y + rect.height - 5, (rect.width - 10) * progress, 2}, capturing);
                }
            }
        }
    }
    if (deployment && deployment_type == tt::WeaponType::Infantry) {
        const float rear_y = viewer == tt::Side::White ? (tt::kRows - tt::kRearZoneRows) * (float)tt::kCell : 0;
        DrawRectangleLinesEx({2, rear_y + 2, tt::kBoardW - 4.0f, tt::kRearZoneRows * (float)tt::kCell - 4},
                             2, Fade(kFriendlyTint, 0.7f));
    }
    DrawRectangleLinesEx({1, 1, tt::kBoardW - 2.0f, tt::kBoardH - 2.0f}, 3, Color{46, 52, 40, 255});
}

void DrawHeadquarters(const tt::HeadquartersState& base, tt::Side viewer) {
    const Vector2 p = ToRay(base.pos);
    const Color team = base.side == viewer ? kFriendlyTint : kEnemyTint;
    const float health = base.health / (float)tt::kBaseMaxHealth;
    DrawRectangleRounded({p.x - 45, p.y - 34, 92, 74}, 0.15f, 3, Color{42, 46, 35, 180});
    for (int i = 0; i < 5; i++) {
        DrawRectangleRounded({p.x - 44 + i * 18, p.y - 38, 17, 10}, 0.3f, 3, Color{140, 129, 90, 255});
        DrawRectangleRounded({p.x - 44 + i * 18, p.y + 29, 17, 10}, 0.3f, 3, Color{140, 129, 90, 255});
    }
    if (base.health == 0) {
        DrawEllipse((int)p.x, (int)p.y, 28, 23, Color{43, 43, 34, 255});
        for (int i = 0; i < 6; i++) {
            DrawRectanglePro({p.x - 20 + (i % 3) * 15.0f, p.y - 11 + (i / 3) * 20.0f, 18, 11},
                             {9, 5}, i * 43.0f, Color{107, 108, 86, 255});
        }
        return;
    }
    DrawRectangleRec({p.x - 25, p.y - 21, 50, 42}, Color{51, 57, 44, 255});
    DrawRectangleRec({p.x - 22, p.y - 18, 44, 34}, Color{(unsigned char)(88 + health * 29), (unsigned char)(93 + health * 29), 80, 255});
    DrawRectangleLinesEx({p.x - 22, p.y - 18, 44, 34}, 2, Color{155, 151, 119, 255});
    DrawRectangleRec({p.x - 16, p.y - 12, 32, 9}, Color{38, 45, 37, 255});
    DrawRectangleRec({p.x - 7, p.y + 8, 14, 13}, Color{43, 47, 39, 255});
    DrawRectangleRec({p.x - 18, p.y + 2, 10, 4}, team);
    DrawLineEx({p.x + 20, p.y - 16}, {p.x + 20, p.y - 41}, 2, Color{43, 47, 39, 255});
    DrawTriangle({p.x + 20, p.y - 41}, {p.x + 20, p.y - 28}, {p.x + 37, p.y - 35}, team);
    if (health < 0.5f) {
        DrawLineEx({p.x - 22, p.y - 19}, {p.x - 8, p.y - 8}, 3, Color{56, 57, 45, 255});
        DrawLineEx({p.x - 8, p.y - 8}, {p.x - 17, p.y + 1}, 2, Color{56, 57, 45, 255});
    }
}

void DrawInfantry(const tt::InfantryState& unit, tt::Vec2 position, tt::Vec2 aim,
                  tt::Side viewer, double tick, float opacity, bool fallen, bool covered) {
    const float rally_dx = unit.pos.x - unit.order_pos.x, rally_dy = unit.pos.y - unit.order_pos.y;
    const bool holding = unit.order_ticks > 0 && (unit.order == tt::InfantryOrder::Hold ||
        (unit.order == tt::InfantryOrder::Rally && rally_dx * rally_dx + rally_dy * rally_dy <= 8 * 8));
    const bool walking = unit.phase == tt::InfantryPhase::Advancing && !fallen && !covered && !holding;
    const bool assault = unit.order == tt::InfantryOrder::Assault && unit.order_ticks > 0;
    const float pace = assault ? tt::kAssaultSpeedMultiplier : 1.0f;
    const float stride = walking ? sinf((float)tick * (tt::kInfantrySpeed / 180.0f) * pace + unit.id * 2.0f) * (assault ? 3 : 2) : 0;
    // Rifle flashes come from played-back shot events, including assault's
    // faster cadence. A cooldown alone is not proof that a shot was fired.
    DrawTrooper(ToRay(position), {aim.x - position.x, aim.y - position.y}, stride,
                unit.side == viewer ? kFriendlyTint : kEnemyTint, opacity, false, fallen, covered && !fallen);
    if (fallen || unit.order_ticks == 0 || unit.order == tt::InfantryOrder::Advance) return;
    const Vector2 badge{position.x + 11, position.y + 10};
    const Color color = WithOpacity(unit.side == viewer ? Color{237, 208, 123, 245} : Color{230, 151, 111, 245}, opacity);
    DrawCircleV(badge, 5, WithOpacity({30, 35, 29, 220}, opacity));
    if (unit.order == tt::InfantryOrder::Assault) {
        const float forward = unit.side == tt::Side::White ? -1.0f : 1.0f;
        for (float offset : {-2.0f, 1.5f}) {
            DrawLineEx({badge.x - 3, badge.y + offset}, {badge.x, badge.y + offset + 3 * forward}, 1.5f, color);
            DrawLineEx({badge.x, badge.y + offset + 3 * forward}, {badge.x + 3, badge.y + offset}, 1.5f, color);
        }
    } else if (unit.order == tt::InfantryOrder::Hold) {
        DrawRectangleLinesEx({badge.x - 3, badge.y - 3, 6, 6}, 1.5f, color);
        DrawLineEx({badge.x - 2, badge.y}, {badge.x + 2, badge.y}, 1.5f, color);
    } else if (unit.order == tt::InfantryOrder::Rally) {
        DrawLineEx({badge.x - 2, badge.y - 4}, {badge.x - 2, badge.y + 4}, 1.5f, color);
        DrawTriangle({badge.x - 2, badge.y - 4}, {badge.x - 2, badge.y}, {badge.x + 4, badge.y - 2}, color);
    }
}

void DrawSquadIcon(Vector2 center, tt::Side side, float opacity) {
    const Vector2 forward = {0, side == tt::Side::White ? -1.0f : 1.0f};
    for (int i = -1; i <= 1; i++) {
        DrawTrooper({center.x + i * 13.0f, center.y}, forward, 0, kFriendlyTint, opacity, false, false);
    }
}

void DrawHover(int col, int row, bool valid, tt::WeaponType type) {
    const int start_col = type == tt::WeaponType::Trench ? col - 1 : col;
    const int cells = type == tt::WeaponType::Trench ? 3 : 1;
    const Rectangle rect = {(float)(start_col * tt::kCell), (float)(row * tt::kCell), (float)(cells * tt::kCell), (float)tt::kCell};
    const Color tint = valid ? Color{141, 197, 146, 110} : Color{223, 105, 86, 125};
    DrawRectangleRec(rect, tint);
    DrawRectangleLinesEx(rect, 2, Fade(tint, 0.9f));
}

void DrawWeaponRange(tt::Vec2 center, bool friendly, bool valid) {
    const Color tint = friendly && valid ? kFriendlyTint : kEnemyTint;
    DrawCircleV(ToRay(center), tt::kSCannonRange, Fade(tint, 0.045f));
    DrawCircleLinesV(ToRay(center), tt::kSCannonRange, Fade(tint, 0.5f));
}

void DrawTrench(const tt::TrenchState& trench, float opacity) {
    const auto slots = tt::TrenchSlots(trench);
    const float progress = std::clamp(trench.dig_ticks / (float)tt::kTrenchBuildTicks, 0.0f, 1.0f);
    DrawEarthworks(ToRay(slots[1]), tt::kCell * 3.0f, progress, opacity);
}

void DrawTrenchIcon(Vector2 center, float width, float opacity) {
    DrawEarthworks(center, width, 1.0f, opacity);
}

void DrawTrenchProgress(const tt::TrenchState& trench, Vector2 center) {
    if (trench.dig_ticks >= tt::kTrenchBuildTicks) return;
    const float progress = trench.dig_ticks / (float)tt::kTrenchBuildTicks;
    const Rectangle bar = {center.x - 35, center.y - 30, 70, 4};
    DrawRectangleRec(bar, Color{29, 31, 26, 230});
    DrawRectangleRec({bar.x, bar.y, bar.width * progress, bar.height}, Color{201, 173, 108, 255});
    const int seconds = (tt::kTrenchBuildTicks - trench.dig_ticks + tt::kTickRate - 1) / tt::kTickRate;
    const char* label = TextFormat("DIGGING %ds", seconds);
    DrawText(label, (int)(center.x - MeasureText(label, 10) / 2.0f), (int)bar.y - 12, 10, Color{233, 212, 160, 255});
}

void DrawSmokeIcon(Vector2 center, float opacity) {
    const auto ink = [&](Color color) { return WithOpacity(color, opacity); };
    DrawCircleV({center.x - 7, center.y - 8}, 8, ink({125, 136, 126, 185}));
    DrawCircleV({center.x + 6, center.y - 13}, 9, ink({181, 185, 165, 195}));
    DrawCircleV({center.x + 12, center.y - 4}, 6, ink({149, 159, 145, 190}));
    DrawRectanglePro({center.x - 4, center.y + 3, 10, 20}, {5, 10}, -22, ink({62, 74, 51, 255}));
    DrawRectanglePro({center.x - 4, center.y + 3, 10, 5}, {5, 2.5f}, -22, ink({200, 187, 133, 255}));
    DrawCircleLines((int)center.x - 7, (int)center.y - 8, 3, ink({203, 204, 181, 255}));
}

void DrawSmoke(const tt::SmokeState& smoke, double tick) {
    if (smoke.ticks_left == 0) return;
    const Vector2 center = ToRay(smoke.pos);
    const float age = (float)(tt::kSmokeTicks - std::min<uint16_t>(smoke.ticks_left, tt::kSmokeTicks));
    const float fade = std::min(1.0f, smoke.ticks_left / 35.0f);
    const float bloom = std::clamp(age / 18.0f, 0.2f, 1.0f);
    // The footprint is authoritative; the puffs never extend beyond its radius.
    DrawCircleV(center, tt::kSmokeRadius, WithOpacity({78, 88, 77, 35}, fade));
    DrawDashedRing(center, tt::kSmokeRadius, WithOpacity({194, 195, 169, 110}, fade), smoke.id * 0.17f);
    for (int layer = 0; layer < 2; layer++) {
        for (int i = 0; i < 9; i++) {
            const float seed = smoke.id * 1.71f + i * 2.39996f;
            const float angle = seed + (float)tick * (layer == 0 ? 0.003f : -0.002f);
            const float orbit = tt::kSmokeRadius * (0.23f + 0.21f * (0.5f + 0.5f * sinf(seed * 3.0f))) * bloom;
            const float size = tt::kSmokeRadius * (0.30f + 0.10f * (0.5f + 0.5f * cosf(seed * 2.0f))) * bloom;
            const Vector2 pos = Radial(center, angle, orbit);
            const Color inner = layer == 0 ? Color{91, 101, 89, 63} : Color{181, 186, 163, 75};
            DrawCircleGradient((int)pos.x, (int)pos.y, size, WithOpacity(inner, fade), {164, 173, 154, 0});
        }
    }
    // Leave the shapes underneath readable while signaling broken sight lines.
    DrawCircleGradient((int)center.x, (int)center.y, tt::kSmokeRadius * 0.5f,
                       WithOpacity({190, 193, 170, 65}, fade), {157, 168, 150, 0});
    DrawRectanglePro({center.x, center.y, 5, 11}, {2.5f, 5.5f}, 28, WithOpacity({57, 67, 47, 210}, fade));
}

void DrawSupplyDrop(const tt::SupplyDropState& drop, double tick, tt::Side viewer) {
    if (drop.phase == tt::SupplyDropPhase::Waiting || drop.phase == tt::SupplyDropPhase::Count) return;
    const Vector2 center = ToRay(drop.pos);
    const bool incoming = drop.phase == tt::SupplyDropPhase::Incoming;
    const bool claimed = drop.phase == tt::SupplyDropPhase::Claimed;
    const float opacity = claimed ? std::clamp(drop.ticks_left / (float)tt::kDropClaimedTicks, 0.0f, 1.0f) : 1.0f;
    const Color ring = drop.contested ? Color{230, 161, 76, 185} : Color{222, 207, 137, 145};
    DrawCircleV(center, tt::kDropRadius, WithOpacity({207, 188, 106, 13}, opacity));
    DrawDashedRing(center, tt::kDropRadius, WithOpacity(ring, opacity), (float)tick * 0.003f);
    for (int i = 0; i < 4; i++) {
        const float angle = i * PI / 2;
        DrawLineEx(Radial(center, angle, tt::kDropRadius - 8), Radial(center, angle, tt::kDropRadius + 1),
                   2, WithOpacity(ring, opacity));
    }
    DrawEllipse((int)center.x + 2, (int)center.y + 8, 18, 7, WithOpacity({34, 38, 28, 100}, opacity));
    Vector2 crate = center;
    if (incoming) {
        const float descent = std::clamp(drop.ticks_left / (float)tt::kDropIncomingTicks, 0.0f, 1.0f);
        // Camera rotation reverses world Y for black; the canopy remains screen-up.
        const float up = viewer == tt::Side::White ? -1.0f : 1.0f;
        const float canopy_start = viewer == tt::Side::White ? 180.0f : 0.0f;
        crate.y += up * 60 * descent;
        crate.x += sinf((float)tick * 0.035f + drop.id) * 5 * descent;
        const Vector2 canopy{crate.x, crate.y + up * 48};
        DrawLineEx({canopy.x - 27, canopy.y}, {crate.x - 10, crate.y + up * 8}, 1, Color{205, 200, 166, 225});
        DrawLineEx({canopy.x + 27, canopy.y}, {crate.x + 10, crate.y + up * 8}, 1, Color{205, 200, 166, 225});
        DrawLineEx({canopy.x - 9, canopy.y}, {crate.x - 6, crate.y + up * 8}, 1, Color{170, 170, 140, 225});
        DrawLineEx({canopy.x + 9, canopy.y}, {crate.x + 6, crate.y + up * 8}, 1, Color{170, 170, 140, 225});
        DrawCircleSector(canopy, 29, canopy_start, canopy_start + 180, 20, Color{198, 187, 137, 255});
        DrawCircleSector(canopy, 29, canopy_start + 30, canopy_start + 58, 6, Color{150, 157, 105, 255});
        DrawCircleSector(canopy, 29, canopy_start + 122, canopy_start + 150, 6, Color{150, 157, 105, 255});
        DrawLineEx({canopy.x - 29, canopy.y}, {canopy.x + 29, canopy.y}, 2, Color{132, 137, 93, 255});
    }
    DrawSupplyCrate(crate, opacity);
    if (drop.phase == tt::SupplyDropPhase::Available && drop.capture_ticks > 0) {
        const float progress = std::clamp(drop.capture_ticks / (float)tt::kDropCaptureTicks, 0.0f, 1.0f);
        DrawRectangleRec({center.x - 18, center.y + 18, 36, 4}, Color{37, 41, 31, 230});
        DrawRectangleRec({center.x - 18, center.y + 18, 36 * progress, 4}, drop.contested ? Color{230, 161, 76, 255} : Color{226, 211, 148, 255});
    }
}

void DrawSupplyDropStatus(const tt::SupplyDropState& drop, tt::Side viewer, Vector2 center, double tick) {
    if (drop.phase == tt::SupplyDropPhase::Waiting || drop.phase == tt::SupplyDropPhase::Count) return;
    const int seconds = (drop.ticks_left + tt::kTickRate - 1) / tt::kTickRate;
    const bool ours = drop.claimant == tt::ControlFor(viewer);
    Color accent{226, 211, 148, 255};
    const char* title = "SUPPLY DROP";
    if (drop.phase == tt::SupplyDropPhase::Incoming) title = TextFormat("SUPPLIES INBOUND  %ds", seconds);
    else if (drop.phase == tt::SupplyDropPhase::Claimed) {
        title = ours ? TextFormat("RESUPPLIED  +%d", tt::kDropSupplies) : "ENEMY CLAIMED SUPPLIES";
        accent = ours ? kFriendlyTint : kEnemyTint;
    } else if (drop.contested) {
        title = "SUPPLY DROP CONTESTED";
        accent = {235, 174, 91, (unsigned char)(220 + 25 * sinf((float)tick * 0.04f))};
    } else if (drop.claimant != tt::ControlOwner::Neutral && drop.capture_ticks > 0) {
        title = ours ? "SECURING SUPPLIES" : "ENEMY SECURING SUPPLIES";
        accent = ours ? kFriendlyTint : kEnemyTint;
    } else title = TextFormat("HOLD THE DROP  +%d SUPPLIES  |  %ds", tt::kDropSupplies, seconds);
    const int size = 12;
    const float width = std::max(190.0f, MeasureText(title, size) + 24.0f);
    const Rectangle panel{center.x - width / 2, center.y - 12, width, 27};
    DrawRectangleRounded(panel, 0.14f, 4, Color{27, 33, 28, 235});
    DrawRectangleLinesEx(panel, 1, WithOpacity(accent, 0.6f));
    DrawText(title, (int)(center.x - MeasureText(title, size) / 2.0f), (int)center.y - 7, size, accent);
    if (drop.phase == tt::SupplyDropPhase::Available && drop.capture_ticks > 0) {
        const float progress = std::clamp(drop.capture_ticks / (float)tt::kDropCaptureTicks, 0.0f, 1.0f);
        DrawRectangleRec({panel.x + 5, panel.y + panel.height - 5, (panel.width - 10) * progress, 2}, accent);
    }
}

void DrawBattleEffect(const tt::ViewCombatFx& effect, double tick, bool ground_pass) {
    const float age = (float)(tick - effect.tick);
    if (age < 0 || age > 720) return;
    const auto& event = effect.effect;
    const Vector2 point = ToRay(event.to);
    if (event.kind == tt::CombatFxKind::Rifle) {
        if (ground_pass || age >= 8) return;
        Vector2 direction{event.to.x - event.from.x, event.to.y - event.from.y};
        const float length = hypotf(direction.x, direction.y);
        if (length < 0.01f) return;
        direction.x /= length;
        direction.y /= length;
        const Vector2 muzzle{event.from.x + direction.x * 16 - direction.y * 5,
                              event.from.y + direction.y * 16 + direction.x * 5};
        const float fade = 1 - age / 8;
        DrawLineEx(muzzle, point, 3, WithOpacity({224, 183, 93, 60}, fade));
        DrawLineEx(muzzle, point, 1, WithOpacity({255, 232, 158, 210}, fade));
        if (age < 3) {
            const Vector2 tip{muzzle.x + direction.x * 8, muzzle.y + direction.y * 8};
            DrawLineEx(muzzle, tip, 3, WithOpacity({252, 193, 78, 240}, fade));
            DrawCircleV(muzzle, 2.5f, WithOpacity({255, 240, 184, 235}, fade));
            DrawCircleV(point, 2, WithOpacity({212, 195, 139, 210}, fade));
        }
        return;
    }
    if (event.kind != tt::CombatFxKind::ShellImpact && event.kind != tt::CombatFxKind::Destroyed) return;
    const bool destroyed = event.kind == tt::CombatFxKind::Destroyed;
    const float size = destroyed ? 1.65f : 1.0f;
    const float seed = effect.tick * 0.031f + point.x * 0.07f + point.y * 0.013f;
    if (ground_pass) {
        const float fade = std::max(0.0f, 1 - age / 720);
        DrawEllipse((int)point.x, (int)point.y + 2, 11 * size, 7 * size, WithOpacity({37, 35, 27, 115}, fade));
        DrawEllipse((int)point.x - 1, (int)point.y, 6 * size, 4 * size, WithOpacity({26, 28, 24, 95}, fade));
        for (int i = 0; i < 5; i++) {
            const float angle = seed + i * 2.39996f;
            DrawLineEx(Radial(point, angle, 7 * size), Radial(point, angle + 0.1f, (11 + i % 3) * size),
                       1.5f, WithOpacity({49, 44, 31, 100}, fade));
        }
        return;
    }
    const float duration = destroyed ? 60.0f : 36.0f;
    if (age >= duration) return;
    const float progress = age / duration;
    const float fade = 1 - progress;
    if (age < 5) {
        DrawCircleV(point, (7 - age) * size, WithOpacity({248, 192, 88, 215}, 1 - age / 5));
        DrawCircleV(point, (4 - age * 0.6f) * size, WithOpacity({255, 239, 177, 220}, 1 - age / 5));
    }
    if (age < 18) DrawCircleLinesV(point, (5 + age * 1.1f) * size, WithOpacity({195, 172, 114, 135}, 1 - age / 18));
    for (int i = 0; i < 7; i++) {
        const float angle = seed + i * 2.39996f;
        const float distance = (2 + progress * (11 + i % 3 * 5)) * size;
        Vector2 puff = Radial(point, angle, distance);
        puff.y -= progress * 5 * size;
        const float radius = (2 + progress * (4 + i % 3)) * size;
        const Color dust = destroyed ? Color{120, 117, 94, 95} : Color{161, 141, 95, 100};
        DrawCircleGradient((int)puff.x, (int)puff.y, radius, WithOpacity(dust, fade), {137, 125, 93, 0});
        if (age < 20) {
            const Vector2 chip = Radial(point, angle, (3 + age * (0.6f + i % 3 * 0.2f)) * size);
            DrawLineEx(chip, Radial(chip, angle, 2.5f * size), 1.5f,
                       WithOpacity(destroyed ? Color{92, 91, 70, 220} : Color{201, 177, 115, 210}, 1 - age / 20));
        }
    }
}

void DrawWeapon(const GameSprites& sprites, const tt::WeaponState& weapon, tt::Side viewer) {
    const WeaponVisual visual = WeaponVisualFor(weapon);
    const Rectangle frame = sprites.weapon(weapon.type).frames[visual.frame];
    const tt::Vec2 center = tt::CellCenter(weapon.col, weapon.row);
    const Rectangle dest = {center.x, center.y, frame.width, frame.height};
    const Vector2 origin = {frame.width / 2.0f, frame.height / 2.0f};
    // Preserve olive paint and steel highlights; a team pip carries the strong
    // blue/red identifier instead of washing the entire weapon in that color.
    Color tint = weapon.side == viewer ? Color{230, 240, 225, 255} : Color{245, 210, 195, 255};
    const float brightness = 0.65f + 0.35f * weapon.health / tt::kWeaponMaxHealth;
    tint.r = (unsigned char)(tint.r * brightness);
    tint.g = (unsigned char)(tint.g * brightness);
    tint.b = (unsigned char)(tint.b * brightness);
    DrawTexturePro(sprites.texture(), frame, dest, origin, tt::SpriteRotationDeg(weapon), tint);

    const tt::Vec2 dir = tt::DirFromDeg(tt::SpriteRotationDeg(weapon) - 90);
    const Vector2 pip = {center.x - dir.x * 18, center.y - dir.y * 18};
    DrawCircleV(pip, 4, Color{24, 29, 27, 255});
    DrawCircleV(pip, 2.5f, weapon.side == viewer ? kFriendlyTint : kEnemyTint);

    if (visual.shot_ticks >= 0 && visual.shot_ticks < 12) {
        const float recoil = visual.frame == 1 ? 7.0f : 3.0f;
        const Vector2 muzzle = {center.x + dir.x * (27 - recoil), center.y + dir.y * (27 - recoil)};
        if (visual.shot_ticks < 3) {
            const float flare = 1.0f - visual.shot_ticks / 3.0f;
            const Vector2 tip = {muzzle.x + dir.x * 12 * flare, muzzle.y + dir.y * 12 * flare};
            const Vector2 left = {muzzle.x - dir.y * 5, muzzle.y + dir.x * 5};
            const Vector2 right = {muzzle.x + dir.y * 5, muzzle.y - dir.x * 5};
            DrawTriangle(tip, right, left, Color{245, 174, 65, 230});
            DrawCircleV(muzzle, 3 * flare, Color{255, 238, 182, 255});
        } else {
            const float drift = (float)(visual.shot_ticks - 3);
            const Vector2 smoke = {muzzle.x + dir.x * drift, muzzle.y + dir.y * drift};
            DrawCircleV(smoke, 2.0f + drift * 0.35f, Fade(Color{145, 143, 123, 255}, (12 - visual.shot_ticks) / 24.0f));
        }
    }
}

void DrawGhost(const GameSprites& sprites, const tt::Ghost& ghost, tt::Side side) {
    if (ghost.type == tt::WeaponType::Trench) {
        tt::TrenchState trench;
        trench.builder_side = side;
        trench.col = ghost.col;
        trench.row = ghost.row;
        trench.dig_ticks = tt::kTrenchBuildTicks;
        DrawTrench(trench, 0.55f);
        return;
    }
    if (ghost.type == tt::WeaponType::Infantry) {
        const Vector2 direction = {0, side == tt::Side::White ? -1.0f : 1.0f};
        for (const auto& pos : tt::SquadPositions(side, ghost.col, ghost.row))
            DrawTrooper(ToRay(pos), direction, 0, kFriendlyTint, 0.55f, false, false);
        return;
    }
    const Rectangle frame = sprites.weapon(ghost.type).frames[0];
    const tt::Vec2 center = tt::CellCenter(ghost.col, ghost.row);
    const Rectangle dest = {center.x, center.y, frame.width, frame.height};
    const Vector2 origin = {frame.width / 2.0f, frame.height / 2.0f};
    Color tint = kFriendlyTint;
    tint.a = 128;
    DrawTexturePro(sprites.texture(), frame, dest, origin, side == tt::Side::White ? 0.0f : 180.0f, tint);
}

void DrawWeaponHealth(const tt::WeaponState& weapon, tt::Side viewer, Vector2 center) {
    const float health = std::clamp(weapon.health / (float)tt::kWeaponMaxHealth, 0.0f, 1.0f);
    const Rectangle bar = {std::clamp(center.x - 22.0f, 2.0f, tt::kBoardW - 46.0f),
                           std::max(2.0f, center.y - 51.0f), 44, 8};
    const Color fill = health > 0.66f ? Color{80, 215, 100, 255} :
                       health > 0.33f ? Color{255, 205, 70, 255} : Color{240, 80, 70, 255};
    DrawRectangleRec(bar, Color{25, 25, 30, 255});
    DrawRectangleRec({bar.x + 2, bar.y + 2, (bar.width - 4) * health, bar.height - 4}, fill);
    DrawRectangleLinesEx(bar, 1, weapon.side == viewer ? kFriendlyTint : kEnemyTint);
}

void DrawInfantryHealth(const tt::InfantryState& unit, tt::Side viewer, Vector2 center) {
    const float health = std::clamp(unit.health / (float)tt::kInfantryMaxHealth, 0.0f, 1.0f);
    const Rectangle bar = {center.x - 7, center.y - 17, 14, 3};
    DrawRectangleRec(bar, Color{24, 29, 25, 235});
    DrawRectangleRec({bar.x, bar.y, bar.width * health, bar.height}, unit.side == viewer ? kFriendlyTint : kEnemyTint);
}

void DrawTrenchReleaseIndicator(Vector2 center, bool pending, bool pressed) {
    const Color color = pending ? Color{215, 184, 110, 235} : kFriendlyTint;
    if (pressed) DrawCircleV(center, 13, Fade(color, 0.2f));
    DrawCircleLinesV(center, 13, Fade(color, pending || pressed ? 0.85f : 0.4f));
    if (pending) {
        for (int i = -1; i <= 1; i++) DrawCircleV({center.x + i * 4.0f, center.y + 20}, 1.5f, color);
    } else {
        DrawLineEx({center.x, center.y + 22}, {center.x, center.y + 15}, 2, color);
        DrawLineEx({center.x - 3, center.y + 18}, {center.x, center.y + 15}, 2, color);
        DrawLineEx({center.x + 3, center.y + 18}, {center.x, center.y + 15}, 2, color);
    }
}

void DrawProjectile(const GameSprites& sprites, tt::Vec2 pos, tt::Vec2 vel) {
    const Rectangle frame = sprites.shell();
    const Rectangle dest = {pos.x, pos.y, frame.width, frame.height};
    const Vector2 origin = {frame.width / 2.0f, 6.5f}; // 6.5 is the bullet minus the swoosh
    const float angle = atan2f(vel.y, vel.x) * RAD2DEG;
    DrawTexturePro(sprites.texture(), frame, dest, origin, angle + 90, WHITE);
}
