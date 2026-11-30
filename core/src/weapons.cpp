#include "tt/weapons.h"
#include "tt/grid.h"
#include <math.h>
#include <stdlib.h>

namespace tt {

WeaponState MakeWeapon(uint32_t id, WeaponType type, Side side, int col, int row, uint32_t tick) {
    WeaponState weapon;
    weapon.id = id;
    weapon.type = type;
    weapon.side = side;
    weapon.col = (uint8_t)col;
    weapon.row = (uint8_t)row;
    weapon.placed_tick = tick;
    return weapon;
}

Vec2 DirFromDeg(int deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    const float h = 0.70710678f;
    switch (deg) {
        case 0: return {1, 0};
        case 45: return {h, h};
        case 90: return {0, 1};
        case 135: return {-h, h};
        case 180: return {-1, 0};
        case 225: return {-h, -h};
        case 270: return {0, -1};
        case 315: return {h, -h};
        default: break;
    }
    const float rad = deg * 3.14159265358979f / 180.0f;
    return {cosf(rad), sinf(rad)};
}

// owner-frame offset/velocity to world: black is rotated 180 degrees
static Vec2 ToWorld(Side side, Vec2 v) {
    return side == Side::White ? v : Vec2{-v.x, -v.y};
}

static bool StepCannon(WeaponState& w, Shot* shot) {
    const int m = (int)(w.age % kCannonFireInterval);
    // frame advances every kAnimTicksPerFrame ticks after a shot, then rests on frame 0
    w.anim_frame = (uint8_t)(((m + 1) / kAnimTicksPerFrame) % kAnimFrames);
    const bool fired = m == 0;
    if (fired && shot) {
        const Vec2 dir = DirFromDeg(-90); // owner frame: straight up the board
        shot->pos = CellCenter(w.col, w.row);
        shot->vel = ToWorld(w.side, {dir.x * kCannonSpeed, dir.y * kCannonSpeed});
    }
    w.age++;
    return fired;
}

static int NormalizeAngle(int angle) {
    angle %= 360;
    return angle < 0 ? angle + 360 : angle;
}

static bool StepSCannon(WeaponState& w, Shot* shot) {
    if (w.cooldown > 0) --w.cooldown;
    if (w.shot_age >= 0 && w.shot_age < 12) ++w.shot_age;
    bool fired = false;
    if (w.active) {
        w.aim_deg = NormalizeAngle(w.aim_deg);
        // Shortest turn across the 0/359 seam; an exact half-turn goes clockwise.
        const int diff = NormalizeAngle(w.aim_deg - w.angle_deg + 180) - 180;
        if (abs(diff) <= kSCannonSwivelStep) w.angle_deg = w.aim_deg;
        else w.angle_deg = NormalizeAngle(w.angle_deg + (diff == -180 || diff > 0
                                                    ? kSCannonSwivelStep : -kSCannonSwivelStep));
        if (w.angle_deg == w.aim_deg && w.cooldown == 0) {
            fired = true;
            if (shot) {
                const Vec2 dir = DirFromDeg(w.angle_deg - 90);
                const Vec2 center = CellCenter(w.col, w.row);
                const Vec2 offset = ToWorld(w.side, {dir.x * kSCannonBarrel, dir.y * kSCannonBarrel});
                shot->pos = {center.x + offset.x, center.y + offset.y};
                shot->vel = ToWorld(w.side, {dir.x * kSCannonSpeed, dir.y * kSCannonSpeed});
            }
            w.shot_age = 0;
            if (++w.burst_shots == kSCannonBurstSize) {
                w.burst_shots = 0;
                w.cooldown = kSCannonRecovery;
            } else {
                w.cooldown = kSCannonShotDelay;
            }
        }
    }
    w.anim_frame = w.shot_age >= 0 && w.shot_age < 4 ? 1 : w.shot_age >= 4 && w.shot_age < 12 ? 2 : 0;
    w.age++;
    return fired;
}

bool StepWeapon(WeaponState& weapon, Shot* shot) {
    switch (weapon.type) {
        case WeaponType::Cannon: return StepCannon(weapon, shot);
        case WeaponType::SCannon: return StepSCannon(weapon, shot);
        case WeaponType::Infantry: break; // infantry lives in Match's mobile array
        case WeaponType::Trench: break; // trenches are shared cover in Match's terrain array
        case WeaponType::Count: break;
    }
    weapon.age++;
    return false;
}

float SpriteRotationDeg(const WeaponState& weapon) {
    const float angle = weapon.type == WeaponType::SCannon ? (float)weapon.angle_deg : 0.0f;
    return weapon.side == Side::White ? angle : angle + 180.0f;
}

} // namespace tt
