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
    kQueued = 0x81,
    kMatchStart = 0x82,
    kTick = 0x83,
    kPlaceResult = 0x84,
    kHandSlot = 0x85,
    kMatchEnd = 0x86,
};

enum EventType : uint8_t { kWeaponPlaced = 1, kProjSpawn = 2, kProjHit = 3, kWeaponHit = 4,
                           kFieldDeployed = 5, kBattleState = 6 };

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
        out.u8((uint8_t)unit.type);
        out.u8(unit.jam_ticks);
    }
    out.u8((uint8_t)state.signals.size());
    for (const auto& signal : state.signals) {
        out.u8((uint8_t)signal.side);
        out.u8(signal.col); out.u8(signal.row); out.u8(signal.ticks_left);
    }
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
        if (!ReadWeaponType(in, unit.type) || !IsMobile(unit.type)) return false;
        unit.jam_ticks = in.u8();
        if (unit.jam_ticks > kJamDuration || !unit.health || unit.health > Card(unit.type).health || target >= (uint8_t)CombatTargetKind::Count ||
            phase >= (uint8_t)InfantryPhase::Count || unit.cooldown > Card(unit.type).attack_ticks ||
            ++counts[(int)unit.side] > kMaxInfantryPerSide) return false;
        for (const InfantryState& previous : state.infantry) if (previous.id == unit.id) return false;
        unit.target_kind = (CombatTargetKind)target;
        unit.phase = (InfantryPhase)phase;
        state.infantry.push_back(unit);
    }
    const uint8_t orders = in.u8();
    // A player at the supply cap cannot pay for more than this in one warning window.
    if (orders > 2 * (kMaxElixir / CardCost(WeaponType::SignalJam) + 1)) return false;
    for (int i = 0; i < orders; ++i) {
        SignalOrder signal{};
        if (!ReadSide(in, signal.side) || !ReadCell(in, signal.col, signal.row)) return false;
        signal.ticks_left = in.u8();
        if (!signal.ticks_left || signal.ticks_left > kSignalDelay) return false;
        state.signals.push_back(signal);
    }
    return in.ok();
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
            out.u8((uint8_t)m.next);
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
                    } else if constexpr (std::is_same_v<E, EvFieldDeployed>) {
                        out.u8(kFieldDeployed);
                        out.u32(e.deployment_id);
                        out.u8((uint8_t)e.side);
                        out.u8(e.col);
                        out.u8(e.row);
                        out.u8((uint8_t)e.type);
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
            out.u8((uint8_t)m.next);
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
            if (!ReadWeaponType(in, m.next)) return false;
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
            if (count > size) return false; // every event is at least one byte
            m.events.reserve(count);
            for (uint16_t i = 0; i < count && in.ok(); i++) {
                switch (in.u8()) {
                    case kWeaponPlaced: {
                        EvWeaponPlaced e;
                        e.weapon_id = in.u32();
                        if (!ReadWeaponType(in, e.type) || !ReadSide(in, e.side) || !ReadCell(in, e.col, e.row)) return false;
                        if (!e.weapon_id || !IsEmplacement(e.type)) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kProjSpawn: {
                        EvProjSpawned e;
                        e.proj_id = in.u32();
                        e.weapon_id = in.u32();
                        if (!ReadVec(in, e.pos) || !ReadVec(in, e.vel)) return false;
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
                    case kFieldDeployed: {
                        EvFieldDeployed e;
                        e.deployment_id = in.u32();
                        if (!e.deployment_id || !ReadSide(in, e.side) || !ReadCell(in, e.col, e.row) ||
                            !ReadWeaponType(in, e.type) || IsEmplacement(e.type)) return false;
                        m.events.push_back(e);
                        break;
                    }
                    case kBattleState: {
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
            if (m.slot >= kHandSize || !ReadWeaponType(in, m.type) || !ReadWeaponType(in, m.next)) return false;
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
