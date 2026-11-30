#pragma once
#include "tt/types.h"

namespace tt {

// Gameplay constants, in ticks at kTickRate.
constexpr int kAnimFrames = 3;
constexpr uint16_t kWeaponMaxHealth = 100;
constexpr uint16_t kProjectileDamage = 35; // three direct hits defeat either artillery type
constexpr int kAnimTicksPerFrame = 10;
constexpr int kCannonFireInterval = 30;      // 0.5 s
constexpr float kCannonSpeed = 800.0f;       // px/s
constexpr float kSCannonSpeed = 500.0f;      // px/s
constexpr float kSCannonBarrel = 18.0f;      // px from the cell center to the muzzle
constexpr float kSCannonRange = 200.0f;      // circular target acquisition / projectile range
constexpr uint16_t kSCannonDamage = 25;
constexpr int kSCannonSwivelStep = 2;        // degrees per tick
constexpr int kSCannonBurstSize = 3;
constexpr int kSCannonShotDelay = 12;        // 0.2 s between rounds in a burst
constexpr int kSCannonRecovery = 48;         // 0.8 s after the third round

struct WeaponState {
    uint32_t id = 0;
    WeaponType type = WeaponType::Cannon;
    Side side = Side::White;
    uint8_t col = 0, row = 0;
    uint32_t placed_tick = 0;
    uint32_t age = 0;           // ticks stepped so far
    uint16_t health = kWeaponMaxHealth;
    // SCannon sentry state. Match supplies active/aim from live targets each tick.
    bool active = false;
    int aim_deg = 0;            // target angle in owner's frame, normalized to 0..359
    int angle_deg = 0;          // barrel angle in owner's frame, 0 = straight at the enemy
    uint8_t burst_shots = 0;    // rounds already fired in this burst, 0..2
    uint8_t cooldown = 0;       // ticks until another round; advances even without a target
    int shot_age = -1;          // -1 before the first shot, then ticks since it, capped at 12
    uint8_t anim_frame = 0;     // which animation frame to draw
};

struct Shot {
    Vec2 pos;
    Vec2 vel; // px/s
};

WeaponState MakeWeapon(uint32_t id, WeaponType type, Side side, int col, int row, uint32_t tick);

// Advances one tick. Returns true when the weapon fires, filling *shot if given.
// Black's weapons are the point reflection of white's (the board is symmetric
// under (col,row) -> (12-col, 19-row)), so their shots are negated.
bool StepWeapon(WeaponState& weapon, Shot* shot);

// world-space sprite rotation in degrees
float SpriteRotationDeg(const WeaponState& weapon);

// unit vector for an angle measured like raylib (0 = +x, 90 = +y); exact for multiples of 45
Vec2 DirFromDeg(int deg);

} // namespace tt
