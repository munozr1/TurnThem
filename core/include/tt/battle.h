#pragma once
#include <array>
#include <optional>
#include <vector>
#include "tt/grid.h"
#include "tt/weapons.h"

namespace tt {

enum class MatchPhase : uint8_t { Setup, Combat, Ended };
enum class CombatTargetKind : uint8_t { None, Weapon, Infantry, Headquarters, Count };
enum class InfantryPhase : uint8_t { Advancing, Attacking, Count };
enum class InfantryOrder : uint8_t { Advance, Assault, Hold, Rally, Count };
enum class TacticType : uint8_t { Smoke, Assault, Hold, Rally, Count };
enum class TacticError : uint8_t { Ok, NotRunning, OutOfBounds, NoTroops, Blocked,
                                 Cooldown, NotEnoughSupplies, Pending, BadType, Count };
enum class SupplyDropPhase : uint8_t { Waiting, Incoming, Available, Claimed, Count };
enum class TrenchReleaseError : uint8_t { Ok, NotRunning, NoSoldier, NotOwnSoldier,
                                        StaleTrench, NotInTrench, Blocked, Pending, Count };
const char* TrenchReleaseErrorText(TrenchReleaseError error);

constexpr int kTacticCount = (int)TacticType::Count;
constexpr float kSmokeRadius = 70.0f;
constexpr float kSmokeCloseRange = 28.0f;
constexpr uint16_t kSmokeTicks = 6 * kTickRate;
constexpr float kOrderRadius = 120.0f;
constexpr float kRallyRadius = 180.0f;
constexpr float kAssaultSpeedMultiplier = 1.6f;
constexpr uint16_t kAssaultAttackTicks = 24;
constexpr uint16_t kDropFirstDelay = 10 * kTickRate;
constexpr uint16_t kDropIncomingTicks = 4 * kTickRate;
constexpr uint16_t kDropAvailableTicks = 25 * kTickRate;
constexpr uint16_t kDropClaimedTicks = 2 * kTickRate;
constexpr uint16_t kDropIntervalTicks = 15 * kTickRate;
constexpr uint16_t kDropCaptureTicks = 3 * kTickRate;
constexpr float kDropRadius = 60.0f;
constexpr int kDropSupplies = 2;

constexpr int TacticCost(TacticType type) { return type == TacticType::Smoke ? 2 : 1; }
constexpr float TacticRadius(TacticType type) {
    return type == TacticType::Smoke ? kSmokeRadius : type == TacticType::Rally ? kRallyRadius : kOrderRadius;
}
constexpr uint16_t TacticDuration(TacticType type) {
    return type == TacticType::Smoke || type == TacticType::Assault ? 6 * kTickRate
         : type == TacticType::Hold ? 10 * kTickRate : 8 * kTickRate;
}
constexpr uint16_t TacticCooldown(TacticType type) {
    return type == TacticType::Smoke || type == TacticType::Assault ? 8 * kTickRate : 4 * kTickRate;
}
const char* TacticName(TacticType type);
const char* TacticErrorText(TacticError error);

constexpr uint16_t kBaseMaxHealth = 1200;
constexpr float kBaseRadius = 28.0f;
constexpr int kSquadSize = 3;
constexpr int kMaxInfantryPerSide = 24;
constexpr uint16_t kInfantryMaxHealth = 90;
constexpr uint16_t kInfantryDamage = 10;
constexpr uint16_t kInfantryAttackTicks = 36;
constexpr float kInfantrySpeed = 35.0f;
constexpr float kInfantryRadius = 7.0f;
constexpr float kInfantryRange = 92.0f;
constexpr float kInfantryAcquireRange = 180.0f;
constexpr uint16_t kCaptureTicks = 120;
constexpr float kCaptureRadius = 60.0f;
constexpr int kTrenchCapacity = 3;
constexpr uint16_t kTrenchBuildTicks = 180;
constexpr float kTrenchSeekRange = 80.0f;
constexpr uint16_t kTrenchIdleTicks = 180;
constexpr uint16_t kTrenchReentryTicks = 120;
constexpr float kTrenchArrivalRadius = 3.0f;

struct HeadquartersState {
    uint32_t id = 0;
    Side side = Side::White;
    Vec2 pos{};
    uint16_t health = kBaseMaxHealth;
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
    uint32_t trench_id = 0;
    uint8_t trench_slot = 0;
    uint16_t trench_idle_ticks = 0;
    uint16_t trench_reentry_ticks = 0;
    InfantryOrder order = InfantryOrder::Advance;
    uint16_t order_ticks = 0;
    Vec2 order_pos{};
    uint32_t dismissed_trench_id = 0; // ignored until the soldier has left its vicinity
    bool exiting_trench = false;
    Vec2 trench_exit_pos{};
};

struct SmokeState {
    uint32_t id = 0;
    Side side = Side::White;
    Vec2 pos{};
    uint16_t ticks_left = kSmokeTicks;
};
struct SupplyDropState {
    uint32_t id = 0;
    Vec2 pos{(float)kBoardW / 2, (float)kBoardH / 2};
    SupplyDropPhase phase = SupplyDropPhase::Waiting;
    uint16_t ticks_left = kDropFirstDelay;
    ControlOwner claimant = ControlOwner::Neutral;
    uint16_t capture_ticks = 0;
    bool contested = false;
};
struct TacticsState {
    std::array<std::array<uint16_t, kTacticCount>, 2> cooldowns{};
    std::vector<SmokeState> smokes{};
    SupplyDropState drop{};
};
// Smoke blocks sight for both teams; point-blank fighting remains possible.
bool HasVisibility(Vec2 from, Vec2 to, const std::vector<SmokeState>& smokes);
PlaceError ValidateRallyPoint(const Grid& grid, int col, int row);
TacticError ValidateTactic(const Grid& grid, Side side, TacticType type, int col, int row,
                          const std::vector<InfantryState>& infantry);
// Called once per combat tick. Returns a claimant only on the award tick.
std::optional<Side> StepTactics(TacticsState& state, const std::vector<InfantryState>& infantry);

// Earthworks persist independently of their builder. Slots reserve soldier IDs.
struct TrenchState {
    uint32_t id = 0;
    Side builder_side = Side::White;
    uint8_t col = 0, row = 0;
    uint16_t dig_ticks = 0;
    std::array<uint32_t, kTrenchCapacity> slots{};
};
struct TrenchSlotChoice { uint32_t id; uint8_t slot; Vec2 pos; };

void StepGroundControl(Grid& grid, const std::vector<InfantryState>& infantry,
                       const std::vector<WeaponState>& weapons,
                       const std::array<HeadquartersState, 2>& bases);
std::array<Vec2, kTrenchCapacity> TrenchSlots(const TrenchState& trench);
bool TrenchContainsCell(const TrenchState& trench, int col, int row);
PlaceError ValidateTrenchPlacement(const Grid& grid, Side side, int col, int row,
                                  const std::vector<InfantryState>& infantry,
                                  const std::vector<TrenchState>& trenches);
void StepTrenches(const Grid& grid, std::vector<TrenchState>& trenches,
                 std::vector<InfantryState>& infantry);
std::optional<TrenchSlotChoice> FindTrenchSlot(const Grid& grid, const InfantryState& soldier,
                                            const std::vector<TrenchState>& trenches,
                                            const std::vector<InfantryState>& infantry);
std::optional<Vec2> TrenchExitPosition(const Grid& grid, const InfantryState& soldier,
                                     uint32_t trench_id, const std::vector<TrenchState>& trenches,
                                     const std::vector<InfantryState>& infantry);
TrenchReleaseError ValidateTrenchRelease(const Grid& grid, Side side, uint32_t soldier_id,
                                         uint32_t trench_id, const std::vector<InfantryState>& infantry,
                                         const std::vector<TrenchState>& trenches);
void ReleaseTrench(InfantryState& soldier, std::vector<TrenchState>& trenches);
bool IsInTrench(const InfantryState& soldier, const std::vector<TrenchState>& trenches);
uint16_t CoverDamage(uint16_t damage, bool shell, Side occupant_side, Vec2 occupant_pos, Vec2 source_pos);

Vec2 BaseCenter(Side side);
std::array<HeadquartersState, 2> MakeHeadquarters();
// Infantry occupies continuous space, not permanent artillery cells/padding.
// Validates all three formation positions and the per-side cap atomically.
PlaceError ValidateInfantryPlacement(const Grid& grid, Side side, int col, int row,
                                    const std::vector<InfantryState>& infantry);
PlaceError ValidateArtilleryPlacement(const Grid& grid, Side side, int col, int row,
                                      const std::vector<InfantryState>& infantry,
                                      const std::vector<TrenchState>& trenches = {});
std::array<Vec2, kSquadSize> SquadPositions(Side side, int col, int row);

// Shared server/view hash: excludes locally replayed cosmetic weapon animation.
uint32_t BattleChecksum(const Grid& grid, const std::vector<WeaponState>& weapons,
                        const std::array<HeadquartersState, 2>& bases,
                        const std::vector<InfantryState>& infantry,
                        const std::vector<TrenchState>& trenches = {},
                        const TacticsState& tactics = {});

} // namespace tt
