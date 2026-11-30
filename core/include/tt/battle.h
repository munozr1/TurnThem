#pragma once
#include <array>
#include <vector>
#include "tt/grid.h"
#include "tt/cards.h"
#include "tt/weapons.h"

namespace tt {

enum class MatchPhase : uint8_t { Setup, Combat, Ended };
enum class CombatTargetKind : uint8_t { None, Weapon, Infantry, Headquarters, Count };
enum class InfantryPhase : uint8_t { Advancing, Attacking, Count };

constexpr uint16_t kBaseMaxHealth = 1200;
constexpr float kBaseRadius = 28.0f;
constexpr int kSquadSize = Card(WeaponType::Infantry).members;
constexpr int kMaxInfantryPerSide = 24;
constexpr uint16_t kInfantryMaxHealth = Card(WeaponType::Infantry).health;
constexpr uint16_t kInfantryDamage = Card(WeaponType::Infantry).damage;
constexpr uint16_t kInfantryAttackTicks = Card(WeaponType::Infantry).attack_ticks;
constexpr float kInfantrySpeed = Card(WeaponType::Infantry).speed;
constexpr float kInfantryRadius = 7.0f;
constexpr float BodyRadius(WeaponType type) { return type == WeaponType::BreachRig ? 10.0f : kInfantryRadius; }
constexpr uint16_t kShellHeadquartersDamage = 12;
constexpr float kInfantryRange = Card(WeaponType::Infantry).range;
constexpr float kInfantryAcquireRange = 180.0f;

struct HeadquartersState {
    uint32_t id = 0;
    Side side = Side::White;
    Vec2 pos{};
    uint16_t health = kBaseMaxHealth;
};

constexpr uint8_t kSignalDelay = 36;  // 0.6 seconds to move out of the marked area
constexpr uint8_t kJamDuration = 90;  // 1.5 seconds without firing
constexpr float kSignalRadius = 66.0f;
struct SignalOrder {
    Side side;
    uint8_t col, row, ticks_left;
};

struct InfantryState {
    uint32_t id = 0;
    Side side = Side::White;
    Vec2 pos{};
    uint16_t health = kInfantryMaxHealth;
    CombatTargetKind target_kind = CombatTargetKind::None;
    uint32_t target_id = 0;
    InfantryPhase phase = InfantryPhase::Advancing;
    uint16_t cooldown = 0;
    WeaponType type = WeaponType::Infantry;
    uint8_t jam_ticks = 0;
};

Vec2 BaseCenter(Side side);
std::array<HeadquartersState, 2> MakeHeadquarters();
// Infantry occupies continuous space, not permanent artillery cells/padding.
// Validates the entire formation and the per-side cap atomically.
PlaceError ValidateInfantryPlacement(const Grid& grid, Side side, int col, int row,
                                    const std::vector<InfantryState>& infantry, WeaponType type = WeaponType::Infantry);
PlaceError ValidateArtilleryPlacement(const Grid& grid, Side side, int col, int row,
                                      const std::vector<InfantryState>& infantry);
struct SquadFormation {
    std::array<Vec2, kSquadSize> positions{};
    int count;
    const Vec2* begin() const { return positions.data(); }
    const Vec2* end() const { return begin() + count; }
    Vec2 operator[](int i) const { return positions[i]; }
};
SquadFormation SquadPositions(Side side, int col, int row, WeaponType type = WeaponType::Infantry);

PlaceError ValidateCardPlacement(const Grid& grid, Side side, int col, int row,
                                 const std::vector<InfantryState>& units, WeaponType card);

// Shared server/view hash: excludes locally replayed cosmetic weapon animation.
uint32_t BattleChecksum(const Grid& grid, const std::vector<WeaponState>& weapons,
                        const std::array<HeadquartersState, 2>& bases,
                        const std::vector<InfantryState>& infantry,
                        const std::vector<SignalOrder>& signals = {});

} // namespace tt
