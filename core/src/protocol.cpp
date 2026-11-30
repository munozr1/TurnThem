#include "tt/protocol.h"
#include <cstring>
#include <limits>
#include <math.h>

namespace tt {

static_assert(std::numeric_limits<float>::is_iec559, "floats go on the wire as IEEE-754 bits");

namespace {

enum MsgType : uint8_t {
    kFindMatch = 0x01,
    kCancelFind = 0x02,
    kPlaceRequest = 0x03,
    kLeaveMatch = 0x04,
    kTacticRequest = 0x05,
    kTrenchReleaseRequest = 0x06,
    kQueued = 0x81,
    kMatchStart = 0x82,
    kTick = 0x83,
    kPlaceResult = 0x84,
    kHandSlot = 0x85,
    kMatchEnd = 0x86,
    kTacticResult = 0x87,
    kTrenchReleaseResult = 0x88,
};

enum EventType : uint8_t { kWeaponPlaced = 1, kProjSpawn = 2, kProjHit = 3, kWeaponHit = 4,
                           kSquadPlaced = 5, kBattleState = 6, kTrenchPlaced = 7, kTacticUsed = 8, kSuppliesGranted = 9, kCombatFx = 10, kTrenchReleased = 11 };

// readers that reject out-of-range enums and cells
bool ReadSide(ByteReader& in, Side& side) {
    const uint8_t v = in.u8();
    side = (Side)v;
    return v <= 1;
}
bool ReadWeaponType(ByteReader& in, WeaponType& type) {
    const uint8_t v = in.u8();
    type = (WeaponType)v;
    return v < (uint8_t)WeaponType::Count;
}
bool ReadCell(ByteReader& in, uint8_t& col, uint8_t& row) {
    col = in.u8();
    row = in.u8();
    return Grid::InBounds(col, row);
}
bool ReadVec(ByteReader& in, Vec2& v) {
    v.x = in.f32();
    v.y = in.f32();
    return isfinite(v.x) && isfinite(v.y);
}
void WriteVec(ByteWriter& out, Vec2 v) {
    out.f32(v.x);
    out.f32(v.y);
}

bool ReadBoardPosition(ByteReader& in, Vec2& pos) {
    return ReadVec(in, pos) && pos.x >= 0 && pos.x <= kBoardW && pos.y >= 0 && pos.y <= kBoardH;
}

// Snapshot collections are bounded by battlefield capacity before allocation.
constexpr size_t kMaxStateEntities = kCols * kRows;
constexpr size_t kMaxServerMessageBytes = 64 * 1024;

void WriteWeapon(ByteWriter& out, const WeaponState& weapon) {
    out.u32(weapon.id);
    out.u8((uint8_t)weapon.type);
    out.u8((uint8_t)weapon.side);
    out.u8(weapon.col); out.u8(weapon.row);
    out.u32(weapon.placed_tick); out.u32(weapon.age);
    out.u16(weapon.health);
    out.u8(weapon.active ? 1 : 0);
    out.u16((uint16_t)weapon.aim_deg); out.u16((uint16_t)weapon.angle_deg);
    out.u8(weapon.burst_shots); out.u8(weapon.cooldown);
    out.u8((uint8_t)(weapon.shot_age + 1)); out.u8(weapon.anim_frame);
}

bool ReadWeapon(ByteReader& in, WeaponState& weapon) {
    weapon.id = in.u32();
    if (!weapon.id || !ReadWeaponType(in, weapon.type) ||
        (weapon.type != WeaponType::Cannon && weapon.type != WeaponType::SCannon) ||
        !ReadSide(in, weapon.side) || !ReadCell(in, weapon.col, weapon.row)) return false;
    weapon.placed_tick = in.u32(); weapon.age = in.u32();
    weapon.health = in.u16();
    const uint8_t active = in.u8();
    weapon.active = active != 0;
    weapon.aim_deg = in.u16(); weapon.angle_deg = in.u16();
    weapon.burst_shots = in.u8(); weapon.cooldown = in.u8();
    weapon.shot_age = (int)in.u8() - 1; weapon.anim_frame = in.u8();
    return in.ok() && weapon.health > 0 && weapon.health <= kWeaponMaxHealth && active <= 1 &&
           weapon.aim_deg < 360 && weapon.angle_deg < 360 && weapon.burst_shots < kSCannonBurstSize &&
           weapon.cooldown <= kSCannonRecovery && weapon.shot_age <= 12 && weapon.anim_frame < kAnimFrames;
}

void WriteGrid(ByteWriter& out, const Grid& grid) {
    for (int row = 0; row < kRows; row++) for (int col = 0; col < kCols; col++) {
        const Tile& tile = grid.at(col, row);
        out.u8((uint8_t)tile.side | (tile.occupied ? 2 : 0) | (tile.padding ? 4 : 0) |
               (tile.contested ? 8 : 0) | (tile.supplied ? 16 : 0));
        out.u8((uint8_t)tile.control | ((uint8_t)tile.challenger << 2));
        out.u16(tile.capture_ticks);
    }
}

bool ReadGrid(ByteReader& in, Grid& grid) {
    for (int row = 0; row < kRows; row++) for (int col = 0; col < kCols; col++) {
        Tile& tile = grid.at(col, row);
        const uint8_t flags = in.u8(), owners = in.u8();
        tile.capture_ticks = in.u16();
        if (!in.ok() || flags > 31 || owners > 15 || (owners & 3) >= (uint8_t)ControlOwner::Count ||
            (owners >> 2) >= (uint8_t)ControlOwner::Count || tile.capture_ticks > kCaptureTicks) return false;
        tile.side = (Side)(flags & 1);
        tile.occupied = flags & 2; tile.padding = flags & 4;
        tile.contested = flags & 8; tile.supplied = flags & 16;
        tile.control = (ControlOwner)(owners & 3); tile.challenger = (ControlOwner)(owners >> 2);
    }
    return true;
}

bool ReadTacticType(ByteReader& in, TacticType& type) {
    const uint8_t value = in.u8();
    type = (TacticType)value;
    return value < (uint8_t)TacticType::Count;
}

void WriteTactics(ByteWriter& out, const TacticsState& state) {
    for (const auto& side : state.cooldowns) for (uint16_t ticks : side) out.u16(ticks);
    out.u16((uint16_t)state.smokes.size());
    for (const auto& smoke : state.smokes) {
        out.u32(smoke.id); out.u8((uint8_t)smoke.side); WriteVec(out, smoke.pos); out.u16(smoke.ticks_left);
    }
    const auto& drop = state.drop;
    out.u32(drop.id); WriteVec(out, drop.pos); out.u8((uint8_t)drop.phase); out.u16(drop.ticks_left);
    out.u8((uint8_t)drop.claimant); out.u16(drop.capture_ticks); out.u8(drop.contested ? 1 : 0);
}

bool ReadTactics(ByteReader& in, TacticsState& state) {
    for (auto& side : state.cooldowns) for (int i = 0; i < kTacticCount; i++) {
        side[i] = in.u16();
        if (side[i] > TacticCooldown((TacticType)i)) return false;
    }
    const uint16_t count = in.u16();
    if (count > 16) return false; // only two can normally coexist; leave room for future variants
    state.smokes.reserve(count);
    for (uint16_t i = 0; i < count; i++) {
        SmokeState smoke;
        smoke.id = in.u32();
        if (!smoke.id || !ReadSide(in, smoke.side) || !ReadBoardPosition(in, smoke.pos)) return false;
        smoke.ticks_left = in.u16();
        if (smoke.ticks_left == 0 || smoke.ticks_left > kSmokeTicks) return false;
        for (const auto& previous : state.smokes) if (previous.id == smoke.id) return false;
        state.smokes.push_back(smoke);
    }
    auto& drop = state.drop;
    drop.id = in.u32();
    if (!ReadBoardPosition(in, drop.pos)) return false;
    const uint8_t phase = in.u8();
    drop.ticks_left = in.u16();
    const uint8_t claimant = in.u8();
    drop.capture_ticks = in.u16();
    const uint8_t contested = in.u8();
    if (phase >= (uint8_t)SupplyDropPhase::Count || claimant >= (uint8_t)ControlOwner::Count ||
        drop.ticks_left > kDropAvailableTicks || drop.capture_ticks > kDropCaptureTicks || contested > 1) return false;
    drop.phase = (SupplyDropPhase)phase;
    drop.claimant = (ControlOwner)claimant;
    drop.contested = contested != 0;
    return in.ok();
}

void WriteBattleState(ByteWriter& out, const EvBattleState& state) {
    for (const HeadquartersState& base : state.bases) {
        out.u32(base.id);
        out.u8((uint8_t)base.side);
        WriteVec(out, base.pos);
        out.u16(base.health);
    }
    out.u16((uint16_t)state.infantry.size());
    for (const InfantryState& unit : state.infantry) {
        out.u32(unit.id);
        out.u8((uint8_t)unit.side);
        WriteVec(out, unit.pos);
        out.u16(unit.health);
        out.u8((uint8_t)unit.target_kind);
        out.u32(unit.target_id);
        out.u8((uint8_t)unit.phase);
        out.u16(unit.cooldown);
        out.u32(unit.trench_id); out.u8(unit.trench_slot);
        out.u16(unit.trench_idle_ticks); out.u16(unit.trench_reentry_ticks);
        out.u8((uint8_t)unit.order); out.u16(unit.order_ticks); WriteVec(out, unit.order_pos);
        out.u32(unit.dismissed_trench_id); out.u8(unit.exiting_trench ? 1 : 0); WriteVec(out, unit.trench_exit_pos);
    }
    out.u16((uint16_t)state.weapons.size());
    for (const WeaponState& weapon : state.weapons) WriteWeapon(out, weapon);
    out.u16((uint16_t)state.trenches.size());
    for (const TrenchState& trench : state.trenches) {
        out.u32(trench.id); out.u8((uint8_t)trench.builder_side);
        out.u8(trench.col); out.u8(trench.row); out.u16(trench.dig_ticks);
        for (uint32_t slot : trench.slots) out.u32(slot);
    }
    WriteGrid(out, state.grid);
    WriteTactics(out, state.tactics);
}

bool ReadBattleState(ByteReader& in, EvBattleState& state) {
    const auto initial = MakeHeadquarters();
    for (size_t i = 0; i < state.bases.size(); i++) {
        HeadquartersState& base = state.bases[i];
        base.id = in.u32();
        if (!ReadSide(in, base.side) || !ReadBoardPosition(in, base.pos)) return false;
        base.health = in.u16();
        if (base.id != initial[i].id || base.side != initial[i].side || base.health > kBaseMaxHealth ||
            base.pos.x != initial[i].pos.x || base.pos.y != initial[i].pos.y) return false;
    }
    const uint16_t count = in.u16();
    if (count > 2 * kMaxInfantryPerSide) return false;
    std::array<int, 2> counts{};
    state.infantry.reserve(count);
    for (uint16_t i = 0; i < count && in.ok(); i++) {
        InfantryState unit;
        unit.id = in.u32();
        if (!unit.id || !ReadSide(in, unit.side) || !ReadBoardPosition(in, unit.pos)) return false;
        unit.health = in.u16();
        const uint8_t target = in.u8();
        unit.target_id = in.u32();
        const uint8_t phase = in.u8();
        unit.cooldown = in.u16();
        unit.trench_id = in.u32(); unit.trench_slot = in.u8();
        unit.trench_idle_ticks = in.u16(); unit.trench_reentry_ticks = in.u16();
        const uint8_t order = in.u8();
        unit.order_ticks = in.u16();
        if (order >= (uint8_t)InfantryOrder::Count || unit.order_ticks > TacticDuration(TacticType::Hold) ||
            !ReadBoardPosition(in, unit.order_pos)) return false;
        unit.order = (InfantryOrder)order;
        unit.dismissed_trench_id = in.u32();
        const uint8_t exiting = in.u8();
        if (exiting > 1 || !ReadBoardPosition(in, unit.trench_exit_pos)) return false;
        unit.exiting_trench = exiting != 0;
        if (!unit.health || unit.health > kInfantryMaxHealth || target >= (uint8_t)CombatTargetKind::Count ||
            phase >= (uint8_t)InfantryPhase::Count || unit.cooldown > kInfantryAttackTicks ||
            ++counts[(int)unit.side] > kMaxInfantryPerSide || unit.trench_slot >= kTrenchCapacity ||
            unit.trench_idle_ticks > kTrenchIdleTicks || unit.trench_reentry_ticks > kTrenchReentryTicks) return false;
        for (const InfantryState& previous : state.infantry) if (previous.id == unit.id) return false;
        unit.target_kind = (CombatTargetKind)target;
        unit.phase = (InfantryPhase)phase;
        state.infantry.push_back(unit);
    }
    const uint16_t weapon_count = in.u16();
    if (!in.ok() || weapon_count > kMaxStateEntities) return false;
    state.weapons.reserve(weapon_count);
    for (uint16_t i = 0; i < weapon_count; i++) {
        WeaponState weapon;
        if (!ReadWeapon(in, weapon)) return false;
        for (const WeaponState& previous : state.weapons) if (previous.id == weapon.id) return false;
        state.weapons.push_back(weapon);
    }
    const uint16_t trench_count = in.u16();
    if (!in.ok() || trench_count > kMaxStateEntities) return false;
    state.trenches.reserve(trench_count);
    for (uint16_t i = 0; i < trench_count; i++) {
        TrenchState trench;
        trench.id = in.u32();
        if (!trench.id || !ReadSide(in, trench.builder_side) || !ReadCell(in, trench.col, trench.row)) return false;
        trench.dig_ticks = in.u16();
        if (trench.col == 0 || trench.col + 1 >= kCols || trench.dig_ticks > kTrenchBuildTicks) return false;
        for (size_t slot = 0; slot < trench.slots.size(); slot++) {
            trench.slots[slot] = in.u32();
            if (trench.slots[slot] == 0) continue;
            for (size_t prior = 0; prior < slot; prior++) if (trench.slots[prior] == trench.slots[slot]) return false;
            for (const TrenchState& previous : state.trenches)
                for (uint32_t reserved : previous.slots) if (reserved == trench.slots[slot]) return false;
        }
        for (const TrenchState& previous : state.trenches) if (previous.id == trench.id) return false;
        state.trenches.push_back(trench);
    }
    return in.ok() && ReadGrid(in, state.grid) && ReadTactics(in, state.tactics);
}

} // namespace

const char* DisconnectText(uint32_t code) {
    switch ((DisconnectCode)code) {
        case DisconnectCode::None: return "disconnected";
        case DisconnectCode::VersionMismatch: return "game version doesn't match the server";
        case DisconnectCode::ProtocolError: return "protocol error";
        case DisconnectCode::Shutdown: return "server shut down";
        case DisconnectCode::ServerFull: return "server is full";
    }
    return "disconnected";
}

void ByteWriter::u16(uint16_t v) {
    u8((uint8_t)v);
    u8((uint8_t)(v >> 8));
}

void ByteWriter::u32(uint32_t v) {
    for (int i = 0; i < 4; i++) u8((uint8_t)(v >> (8 * i)));
}

void ByteWriter::f32(float v) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    u32(bits);
}

uint8_t ByteReader::u8() {
    if (!ok_ || pos_ >= size_) {
        ok_ = false;
        return 0;
    }
    return data_[pos_++];
}

uint16_t ByteReader::u16() {
    const uint16_t lo = u8();
    return (uint16_t)(lo | (u8() << 8));
}

uint32_t ByteReader::u32() {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)u8() << (8 * i);
    return v;
}

float ByteReader::f32() {
    const uint32_t bits = u32();
    float v;
    memcpy(&v, &bits, sizeof v);
    return v;
}

std::vector<uint8_t> Encode(const ClientMsg& msg) {
    ByteWriter out;
    std::visit([&](const auto& m) {
        using T = std::decay_t<decltype(m)>;
        if constexpr (std::is_same_v<T, MsgFindMatch>) {
            out.u8(kFindMatch);
        } else if constexpr (std::is_same_v<T, MsgCancelFind>) {
            out.u8(kCancelFind);
        } else if constexpr (std::is_same_v<T, MsgLeaveMatch>) {
            out.u8(kLeaveMatch);
        } else if constexpr (std::is_same_v<T, MsgTrenchReleaseRequest>) {
            out.u8(kTrenchReleaseRequest);
            out.u32(m.req_id); out.u32(m.soldier_id); out.u32(m.trench_id);
        } else if constexpr (std::is_same_v<T, MsgTacticRequest>) {
            out.u8(kTacticRequest);
            out.u32(m.req_id); out.u8((uint8_t)m.type); out.u8(m.col); out.u8(m.row);
        } else {
            out.u8(kPlaceRequest);
            out.u32(m.req_id);
            out.u8(m.slot);
            out.u8(m.col);
            out.u8(m.row);
            out.u8((uint8_t)m.expected);
            out.u8(m.setup ? 1 : 0);
        }
    }, msg);
    return std::move(out.bytes);
}

std::vector<uint8_t> Encode(const ServerMsg& msg) {
    ByteWriter out;
    std::visit([&](const auto& m) {
        using T = std::decay_t<decltype(m)>;
        if constexpr (std::is_same_v<T, MsgQueued>) {
            out.u8(kQueued);
        } else if constexpr (std::is_same_v<T, MsgMatchStart>) {
            out.u8(kMatchStart);
            out.u32(m.match_id);
            out.u8((uint8_t)m.your_side);
            out.u32(m.start_tick);
            out.u32(m.end_tick);
            for (WeaponType card : m.hand) out.u8((uint8_t)card);
            out.u16((uint16_t)m.start_elixir);
            out.u16((uint16_t)m.setup_elixir);
        } else if constexpr (std::is_same_v<T, MsgTick>) {
            out.u8(kTick);
            out.u32(m.tick);
            out.u8(m.has_checksum ? 1 : 0);
            if (m.has_checksum) out.u32(m.checksum);
            out.u16((uint16_t)m.events.size());
            for (const TickEvent& event : m.events) {
                std::visit([&](const auto& e) {
                    using E = std::decay_t<decltype(e)>;
                    if constexpr (std::is_same_v<E, EvWeaponPlaced>) {
                        out.u8(kWeaponPlaced);
                        out.u32(e.weapon_id);
                        out.u8((uint8_t)e.type);
                        out.u8((uint8_t)e.side);
                        out.u8(e.col);
                        out.u8(e.row);
                    } else if constexpr (std::is_same_v<E, EvProjSpawned>) {
                        out.u8(kProjSpawn);
                        out.u32(e.proj_id);
                        out.u32(e.weapon_id);
                        WriteVec(out, e.pos);
                        WriteVec(out, e.vel);
                        out.f32(e.max_distance);
                    } else if constexpr (std::is_same_v<E, EvProjHit>) {
                        out.u8(kProjHit);
                        out.u32(e.proj_id);
                        out.u8(e.col);
                        out.u8(e.row);
                        WriteVec(out, e.point);
                    } else if constexpr (std::is_same_v<E, EvWeaponHit>) {
                        out.u8(kWeaponHit);
                        out.u32(e.proj_id);
                        out.u32(e.weapon_id);
                        out.u16(e.health);
                        WriteVec(out, e.point);
                    } else if constexpr (std::is_same_v<E, EvSquadPlaced>) {
                        out.u8(kSquadPlaced);
                        out.u32(e.squad_id);
                        out.u8((uint8_t)e.side);
                        out.u8(e.col);
                        out.u8(e.row);
                    } else if constexpr (std::is_same_v<E, EvTrenchPlaced>) {
                        out.u8(kTrenchPlaced);
                        out.u32(e.trench_id); out.u8((uint8_t)e.side);
                        out.u8(e.col); out.u8(e.row);
                    } else if constexpr (std::is_same_v<E, EvTacticUsed>) {
                        out.u8(kTacticUsed);
                        out.u32(e.req_id); out.u8((uint8_t)e.side); out.u8((uint8_t)e.type); out.u8(e.col); out.u8(e.row);
                    } else if constexpr (std::is_same_v<E, EvSuppliesGranted>) {
                        out.u8(kSuppliesGranted); out.u8((uint8_t)e.side); out.u16((uint16_t)e.amount);
                    } else if constexpr (std::is_same_v<E, EvCombatFx>) {
                        out.u8(kCombatFx); out.u8((uint8_t)e.kind); out.u8((uint8_t)e.side);
                        WriteVec(out, e.from); WriteVec(out, e.to);
                    } else if constexpr (std::is_same_v<E, EvTrenchReleased>) {
                        out.u8(kTrenchReleased);
                        out.u32(e.req_id); out.u8((uint8_t)e.side); out.u32(e.soldier_id); out.u32(e.trench_id);
                    } else {
                        out.u8(kBattleState);
                        WriteBattleState(out, e);
                    }
                }, event);
            }
        } else if constexpr (std::is_same_v<T, MsgPlaceResult>) {
            out.u8(kPlaceResult);
            out.u32(m.req_id);
            out.u8((uint8_t)m.err);
            out.u32(m.weapon_id);
        } else if constexpr (std::is_same_v<T, MsgHandSlot>) {
            out.u8(kHandSlot);
            out.u8(m.slot);
            out.u8((uint8_t)m.type);
        } else if constexpr (std::is_same_v<T, MsgTrenchReleaseResult>) {
            out.u8(kTrenchReleaseResult); out.u32(m.req_id); out.u8((uint8_t)m.err);
        } else if constexpr (std::is_same_v<T, MsgTacticResult>) {
            out.u8(kTacticResult); out.u32(m.req_id); out.u8((uint8_t)m.err);
        } else {
            out.u8(kMatchEnd);
            out.u8((uint8_t)m.reason);
            out.u8((uint8_t)m.winner);
            out.u16(m.white);
            out.u16(m.black);
            out.u32(m.end_tick);
        }
    }, msg);
    return std::move(out.bytes);
}

bool Decode(const uint8_t* data, size_t size, ClientMsg& out) {
    ByteReader in(data, size);
    switch (in.u8()) {
        case kFindMatch: out = MsgFindMatch{}; break;
        case kCancelFind: out = MsgCancelFind{}; break;
        case kLeaveMatch: out = MsgLeaveMatch{}; break;
        case kTrenchReleaseRequest: {
            MsgTrenchReleaseRequest m;
            m.req_id = in.u32(); m.soldier_id = in.u32(); m.trench_id = in.u32();
            out = m; // entity existence and ownership are authoritative match rules
            break;
        }
        case kTacticRequest: {
            MsgTacticRequest m;
            m.req_id = in.u32();
            if (!ReadTacticType(in, m.type)) return false;
            m.col = in.u8(); m.row = in.u8(); // server returns OutOfBounds for invalid targets
            out = m;
            break;
        }
        case kPlaceRequest: {
            MsgPlaceRequest m;
            m.req_id = in.u32();
            m.slot = in.u8();
            m.col = in.u8(); // the simulation reports bad cells/slots as PlaceErrors
            m.row = in.u8();
            if (!ReadWeaponType(in, m.expected)) return false;
            const uint8_t setup = in.u8();
            if (setup > 1) return false;
            m.setup = setup != 0;
            out = m;
            break;
        }
        default: return false;
    }
    return in.done();
}

bool Decode(const uint8_t* data, size_t size, ServerMsg& out) {
    if (size > kMaxServerMessageBytes) return false;
    ByteReader in(data, size);
    switch (in.u8()) {
        case kQueued: out = MsgQueued{}; break;
        case kMatchStart: {
            MsgMatchStart m;
            m.match_id = in.u32();
            if (!ReadSide(in, m.your_side)) return false;
            m.start_tick = in.u32();
            m.end_tick = in.u32();
            for (WeaponType& card : m.hand)
                if (!ReadWeaponType(in, card)) return false;
            m.start_elixir = in.u16();
            m.setup_elixir = in.u16();
            if (m.end_tick < m.start_tick || m.start_elixir > kMaxElixirPoints || m.setup_elixir > kMaxElixirPoints) return false;
            out = m;
            break;
        }
        case kTick: {
            MsgTick m;
            m.tick = in.u32();
            const uint8_t flags = in.u8();
            if (flags > 1) return false;
            m.has_checksum = flags & 1;
            if (m.has_checksum) m.checksum = in.u32();
            const uint16_t count = in.u16();
            if (count > size || count > 4096) return false; // bound allocation before parsing
            m.events.reserve(count);
            bool have_battle_state = false;
            for (uint16_t i = 0; i < count && in.ok(); i++) {
                switch (in.u8()) {
                    case kWeaponPlaced: {
                        EvWeaponPlaced e;
                        e.weapon_id = in.u32();
                        if (!ReadWeaponType(in, e.type) || !ReadSide(in, e.side) || !ReadCell(in, e.col, e.row)) return false;
                        if (!e.weapon_id || (e.type != WeaponType::Cannon && e.type != WeaponType::SCannon)) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kProjSpawn: {
                        EvProjSpawned e;
                        e.proj_id = in.u32();
                        e.weapon_id = in.u32();
                        if (!ReadVec(in, e.pos) || !ReadVec(in, e.vel)) return false;
                        e.max_distance = in.f32();
                        if (!isfinite(e.max_distance) || e.max_distance < 0 || e.max_distance > kBoardW + kBoardH) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kProjHit: {
                        EvProjHit e;
                        e.proj_id = in.u32();
                        if (!ReadCell(in, e.col, e.row) || !ReadVec(in, e.point)) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kWeaponHit: {
                        EvWeaponHit e;
                        e.proj_id = in.u32();
                        e.weapon_id = in.u32();
                        e.health = in.u16();
                        if (e.health > kWeaponMaxHealth || !ReadVec(in, e.point)) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kSquadPlaced: {
                        EvSquadPlaced e;
                        e.squad_id = in.u32();
                        if (!e.squad_id || !ReadSide(in, e.side) || !ReadCell(in, e.col, e.row)) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kTrenchPlaced: {
                        EvTrenchPlaced e;
                        e.trench_id = in.u32();
                        if (!e.trench_id || !ReadSide(in, e.side) || !ReadCell(in, e.col, e.row) ||
                            e.col == 0 || e.col + 1 >= kCols) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kTacticUsed: {
                        EvTacticUsed e;
                        e.req_id = in.u32();
                        if (!ReadSide(in, e.side) || !ReadTacticType(in, e.type) || !ReadCell(in, e.col, e.row)) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kSuppliesGranted: {
                        EvSuppliesGranted e;
                        if (!ReadSide(in, e.side)) return false;
                        e.amount = in.u16();
                        if (e.amount > kMaxElixirPoints) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kCombatFx: {
                        EvCombatFx e;
                        const uint8_t kind = in.u8();
                        if (kind >= (uint8_t)CombatFxKind::Count || !ReadSide(in, e.side) ||
                            !ReadBoardPosition(in, e.from) || !ReadBoardPosition(in, e.to)) return false;
                        e.kind = (CombatFxKind)kind;
                        m.events.push_back(e);
                        break;
                    }
                    case kTrenchReleased: {
                        EvTrenchReleased e;
                        e.req_id = in.u32();
                        if (!ReadSide(in, e.side)) return false;
                        e.soldier_id = in.u32(); e.trench_id = in.u32();
                        if (!e.soldier_id || !e.trench_id) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kBattleState: {
                        if (have_battle_state) return false;
                        have_battle_state = true;
                        EvBattleState e;
                        if (!ReadBattleState(in, e)) return false;
                        m.events.push_back(std::move(e));
                        break;
                    }
                    default: return false;
                }
            }
            out = std::move(m);
            break;
        }
        case kPlaceResult: {
            MsgPlaceResult m;
            m.req_id = in.u32();
            const uint8_t err = in.u8();
            if (err >= (uint8_t)PlaceError::Count) return false;
            m.err = (PlaceError)err;
            m.weapon_id = in.u32();
            out = m;
            break;
        }
        case kHandSlot: {
            MsgHandSlot m;
            m.slot = in.u8();
            if (m.slot >= kHandSize || !ReadWeaponType(in, m.type)) return false;
            out = m;
            break;
        }
        case kTrenchReleaseResult: {
            MsgTrenchReleaseResult m;
            m.req_id = in.u32();
            const uint8_t err = in.u8();
            if (err >= (uint8_t)TrenchReleaseError::Count) return false;
            m.err = (TrenchReleaseError)err;
            out = m;
            break;
        }
        case kTacticResult: {
            MsgTacticResult m;
            m.req_id = in.u32();
            const uint8_t err = in.u8();
            if (err >= (uint8_t)TacticError::Count) return false;
            m.err = (TacticError)err;
            out = m;
            break;
        }
        case kMatchEnd: {
            MsgMatchEnd m;
            const uint8_t reason = in.u8(), winner = in.u8();
            if (reason >= (uint8_t)EndReason::Count || winner >= (uint8_t)Winner::Count) return false;
            m.reason = (EndReason)reason;
            m.winner = (Winner)winner;
            m.white = in.u16();
            m.black = in.u16();
            m.end_tick = in.u32();
            out = m;
            break;
        }
        default: return false;
    }
    return in.done();
}

} // namespace tt
