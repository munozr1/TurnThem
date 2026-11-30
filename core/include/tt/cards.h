#pragma once
#include "tt/types.h"

namespace tt {

// In-game distances are board pixels. Attack intervals are simulation ticks.
// Emplacements use StepWeapon for firing and have no mobile formation.
struct CardSpec {
    const char* label;
    const char* role;
    int supplies;
    int members;
    uint16_t health, damage, attack_ticks;
    float range, speed, splash_radius;
};

inline constexpr CardSpec kCompanyCards[] = {
    // Label          Field role        Supply  Count  HP   Damage  Ticks  Range  Speed  Splash
    {"CANNON",       "Straight fire",      3,    0,    0,      0,     0,     0,     0,    0},
    {"S-CANNON",     "Sweeping fire",      3,    0,    0,      0,     0,     0,     0,    0},
    {"RIFLE SQUAD",  "3 line troops",      3,    3,   90,     10,    36,    92,    55,    0},
    {"BREACH RIG",   "Structures only",    5,    1,  355,     36,    54,    65,    36,    0},
    {"DRUM TEAM",    "Area fire",          3,    1,   85,     32,    58,   120,    45,   36},
    {"RELAY PAIR",   "2 fast scouts",      2,    2,   48,      7,    32,   112,    72,    0},
    {"AXLE GUARD",   "Anti-armor",         4,    1,  125,     22,    46,   112,    48,    0},
    {"SIGNAL JAM",   "Interrupt fire",     2,    0,    0,      0,     0,     0,     0,    0},
};
static_assert(sizeof(kCompanyCards) / sizeof(CardSpec) == static_cast<unsigned>(WeaponType::Count));

constexpr const CardSpec& Card(WeaponType type) { return kCompanyCards[static_cast<unsigned>(type)]; }
constexpr bool IsMobile(WeaponType type) { return type >= WeaponType::Infantry && type <= WeaponType::AxleGuard; }
constexpr bool IsEmplacement(WeaponType type) { return type == WeaponType::Cannon || type == WeaponType::SCannon; }
constexpr uint16_t kAxleArmorDamage = 66;

} // namespace tt
