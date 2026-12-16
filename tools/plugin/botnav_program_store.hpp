#pragma once
#include "hal/game_traits.hpp"
// Exact-program records (S1): standalone BPR1 v1 store & BPL1 v1 v5-link sidecar.
// Spec:.
//
// Header-only, zero game/DLL dependencies, zero legacy BLG1 or grid .nav dependency.
// Includes fast_move_abi.hpp only for FastMoveSlot / kMoveBtnMask / kFastMoveMaxTail.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "fast_move_abi.hpp"
#include "iw5_trace_digest.hpp"

namespace botnav::program_store {

inline constexpr std::uint32_t kBprVersion = 1u;
inline constexpr std::uint32_t kBplVersion = 1u;
inline constexpr std::size_t kMaxBprBytes = 64u * 1024u * 1024u;  // 64 MiB safety cap
inline constexpr std::uint32_t kMaxConnections = 16384u;
inline constexpr std::uint16_t kMaxKind = 15u;
inline constexpr std::uint32_t kC1JumpMinPieces = 170u;           // 10 server frames = 500 ms (DB3 0x4168d0)
inline constexpr std::int32_t kGroundNone = botnav::hal::GameTraits::kEntityNumNone;

// ConnHdr::flags
inline constexpr std::uint8_t kConnHasMoving   = 0x01u;
inline constexpr std::uint8_t kConnRestOnly    = 0x02u;
inline constexpr std::uint8_t kConnDamaging    = 0x04u;
inline constexpr std::uint8_t kConnAirStrafe   = 0x08u;
inline constexpr std::uint8_t kConnFlagsMask   = 0x0Fu;

// ProgHdr::flags
inline constexpr std::uint16_t kProgWantSprint       = 0x0001u;
inline constexpr std::uint16_t kProgPreserveAirStick = 0x0002u;
inline constexpr std::uint16_t kProgLongFlatWalk     = 0x0004u;
inline constexpr std::uint16_t kProgAirSteerEnabled  = 0x0008u;
inline constexpr std::uint16_t kProgTailGroundEnable = 0x0010u;
inline constexpr std::uint16_t kProgRestOnly         = 0x0020u;
inline constexpr std::uint16_t kProgFromRestVariant  = 0x0040u;
inline constexpr std::uint16_t kProgExitUpLanding    = 0x0080u;
inline constexpr std::uint16_t kProgExitGrounded     = 0x0100u;
inline constexpr std::uint16_t kProgFlagsMask        = 0x01FFu;

inline constexpr std::uint32_t kPhaseBackValidMask   = 0x01FFFFFFu;  // bits 0..16 back-land, 17..24 fwd-known
inline constexpr std::uint32_t kPhaseFwdValidMask    = 0x03FFFFFFu;  // bits 0..7 fwd-land, 8..24 back-known, 25 rest

// Exact POD layouts (little-endian, zero implicit compiler padding)
struct FileHdr {
    char magic[4];
    std::uint32_t version;
    std::uint32_t flags;
    std::uint32_t n_connections;
    std::uint32_t n_programs;
    std::uint32_t conn_table_offset;
    std::uint32_t body_offset;
    std::uint32_t body_bytes;
    char map[64];
    std::uint8_t floor_sha[32];
    std::uint8_t model_sha[32];
    std::uint8_t payload_sha256[32];
    std::uint8_t reserved[28];
    std::uint32_t header_fnv1a;
};
static_assert(sizeof(FileHdr) == 224, "FileHdr must be 224 bytes");
static_assert(offsetof(FileHdr, header_fnv1a) == 220, "FileHdr::header_fnv1a offset");

struct ConnHdr {
    std::uint32_t conn_id;
    std::uint32_t body_offset;
    std::uint32_t body_bytes;
    std::uint32_t body_fnv1a;
    std::uint16_t prog_count;
    std::uint16_t kind_mask;
    float take_xyz[3];
    float land_xyz[3];
    float vmin;
    float vmax;
    float vexit_min;
    float vexit_max;
    std::uint8_t flags;
    std::uint8_t dmin;
    std::uint8_t dmax;
    std::uint8_t rest_reason;
};
static_assert(sizeof(ConnHdr) == 64, "ConnHdr must be 64 bytes");
static_assert(offsetof(ConnHdr, rest_reason) == 63, "ConnHdr::rest_reason offset");

struct ProgHdr {
    std::uint32_t program_id;
    std::uint8_t kind;
    std::uint8_t pace;
    std::uint8_t damage;
    std::uint8_t rest_reason;
    std::uint16_t flags;
    std::uint8_t wait_speed_pct;
    std::uint8_t pad0;
    std::uint16_t tail_pieces;
    std::uint16_t rle_count;
    std::uint16_t press_piece;
    std::uint16_t tail_ground_limit;
    float entry_xyz[3];
    float axis_xy[2];
    float target_speed;
    float speed_lo;
    float speed_hi;
    float heading_lo;
    float heading_hi;
    float want_pitch;
    float want_yaw;
    std::uint32_t hold_buttons;
    float move_scale;
    float takeoff_xyz[3];
    float land_xyz[3];
    float exit_xyz[3];
    float exit_vel[3];
    std::uint32_t exit_pm_flags;
    std::int32_t exit_ground;
    std::uint16_t exit_pm_time_ms;
    std::uint16_t pad1;
    float time_s;
    std::uint32_t phase_back_mask;
    std::uint32_t phase_fwd_and_known;
    std::uint32_t reserved;
};
static_assert(sizeof(ProgHdr) == 152, "ProgHdr must be 152 bytes");
static_assert(offsetof(ProgHdr, entry_xyz) == 20, "ProgHdr::entry_xyz offset");
static_assert(offsetof(ProgHdr, exit_pm_flags) == 124, "ProgHdr::exit_pm_flags offset");
static_assert(offsetof(ProgHdr, reserved) == 148, "ProgHdr::reserved offset");

struct RleCmd {
    std::uint16_t count;
    std::int8_t fwd;
    std::int8_t right;
    std::uint16_t flags;
    std::uint16_t pad;
    std::uint32_t buttons;
    float pitch;
    float yaw;
};
static_assert(sizeof(RleCmd) == 20, "RleCmd must be 20 bytes");
static_assert(offsetof(RleCmd, buttons) == 8, "RleCmd::buttons offset");
static_assert(offsetof(RleCmd, yaw) == 16, "RleCmd::yaw offset");

struct BplHdr {
    char magic[4];
    std::uint32_t version;
    std::uint32_t n_links;
    std::uint8_t bna_bake_id[32];
    std::uint8_t bpr1_file_sha[32];
    std::uint32_t reserved;
    std::uint32_t header_fnv1a;
};
static_assert(sizeof(BplHdr) == 84, "BplHdr must be 84 bytes");
static_assert(offsetof(BplHdr, header_fnv1a) == 80, "BplHdr::header_fnv1a offset");

struct BplRow {
    std::uint32_t link_id;
    std::uint32_t conn_idx;
    float take_xyz[3];
};
static_assert(sizeof(BplRow) == 20, "BplRow must be 20 bytes");

inline std::uint32_t fnv1a(const std::uint8_t* p, std::size_t n) noexcept {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

inline std::string to_hex(const std::uint8_t* p, std::size_t n) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (std::size_t i = 0; i < n; ++i) {
        s.push_back(kHex[p[i] >> 4]);
        s.push_back(kHex[p[i] & 0x0Fu]);
    }
    return s;
}

inline bool from_hex32(const std::string& hex, std::array<std::uint8_t, 32>* out) noexcept {
    if (hex.size() != 64) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (std::size_t i = 0; i < 32; ++i) {
        const int hi = nib(hex[i * 2]);
        const int lo = nib(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        (*out)[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return true;
}

inline bool finite_f(float x) noexcept {
    return std::isfinite(x) && std::fabs(x) <= 1000000.0f;
}

inline bool finite_v3(const float v[3]) noexcept {
    return finite_f(v[0]) && finite_f(v[1]) && finite_f(v[2]);
}

inline bool valid_ascii_name(const char* buf, std::size_t cap, std::string* out) {
    std::size_t len = 0;
    while (len < cap && buf[len] != '\0') {
        const unsigned char c = static_cast<unsigned char>(buf[len]);
        if (c < 0x20u || c > 0x7Eu) return false;
        ++len;
    }
    if (len == 0 || len == cap) return false;
    for (std::size_t i = len; i < cap; ++i) {
        if (buf[i] != '\0') return false;
    }
    if (out) out->assign(buf, len);
    return true;
}

inline bool all_zero(const std::uint8_t* p, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) {
        if (p[i] != 0u) return false;
    }
    return true;
}

inline bool fail_msg(std::string* why, const std::string& msg) {
    if (why) *why = msg;
    return false;
}

struct DecodedProgram {
    ProgHdr hdr{};
    std::vector<RleCmd> runs;
    std::uint32_t last_change_piece = 0u;
};

struct DecodedConnection {
    std::vector<DecodedProgram> programs;
};

// Zero-heap-allocation bridge helper targeting FastMoveApiV2 (tools/plugin/fast_move_abi.hpp).
// Writes ApproachTarget, TailGroundTarget, AirTarget, move_scale, preserve_air_stick, tail_len,
// uncapped tail_ground_limit, S2 entry-window & C2 phase-mask controls, and expanded tail_cmds[0..tail_len-1].
// Atomic on failure: validates all preconditions before mutating any field of slot.
// Refuses explicitly if any command changes at piece >= kFastMoveMaxTail (512).
// Does NOT touch runtime/combat fields (mode, generation, combat_aim_active, spring_*, counters).
inline bool fill_fastmove_slot(const DecodedProgram& dp, fastmove::FastMoveSlot& slot,
                               const char** why = nullptr) noexcept {
    if (dp.last_change_piece >= fastmove::kFastMoveMaxTail) {
        if (why) *why = "command change at piece >= 512 exceeds ABI v2 kFastMoveMaxTail";
        return false;
    }
    const ProgHdr& p = dp.hdr;
    if (p.tail_pieces == 0u || dp.runs.empty()) {
        if (why) *why = "empty tail";
        return false;
    }
    const std::uint32_t out_len =
        (static_cast<std::uint32_t>(p.tail_pieces) <= fastmove::kFastMoveMaxTail)
            ? static_cast<std::uint32_t>(p.tail_pieces)
            : fastmove::kFastMoveMaxTail;
    std::uint32_t avail = 0u;
    for (const RleCmd& r : dp.runs) {
        avail += r.count;
        if (avail >= out_len) break;
    }
    if (avail < out_len) {
        if (why) *why = "rle expansion shorter than tail_len";
        return false;
    }

    const double ax_d = static_cast<double>(p.axis_xy[0]);
    const double ay_d = static_cast<double>(p.axis_xy[1]);
    constexpr double kRad2DegD = 180.0 / 3.14159265358979323846;
    const float axis_yaw = static_cast<float>(std::atan2(ay_d, ax_d) * kRad2DegD);
    const bool long_flat = (p.flags & kProgLongFlatWalk) != 0u;

    slot.approach.target_x = p.entry_xyz[0];
    slot.approach.target_y = p.entry_xyz[1];
    slot.approach.target_z = p.entry_xyz[2];
    slot.approach.axis_x = p.axis_xy[0];
    slot.approach.axis_y = p.axis_xy[1];
    slot.approach.axis_yaw = axis_yaw;
    slot.approach.target_speed = p.target_speed;
    slot.approach.move_scale = p.move_scale;
    slot.approach.want_pitch = p.want_pitch;
    slot.approach.want_yaw = p.want_yaw;
    slot.approach.hold_buttons = p.hold_buttons & (fastmove::kMoveBtnMask & ~fastmove::kBtnSprint);
    slot.approach.want_sprint = (p.flags & kProgWantSprint) != 0u;
    slot.approach.form_b = true;
    slot.approach.look_dist = 24.0f;
    slot.approach.kv = 0.65f;
    slot.approach.ki = 0.06f;
    slot.approach.integ = 0.0f;

    slot.tail_ground.anchor_x = long_flat ? p.takeoff_xyz[0] : p.entry_xyz[0];
    slot.tail_ground.anchor_y = long_flat ? p.takeoff_xyz[1] : p.entry_xyz[1];
    slot.tail_ground.axis_x = p.axis_xy[0];
    slot.tail_ground.axis_y = p.axis_xy[1];
    slot.tail_ground.axis_yaw = axis_yaw;
    slot.tail_ground.target_speed = p.target_speed;
    slot.tail_ground.kv = 0.65f;
    slot.tail_ground.enabled = (p.flags & kProgTailGroundEnable) != 0u;
    slot.tail_ground.long_flat_walk = long_flat;

    slot.air.land_x = p.land_xyz[0];
    slot.air.land_y = p.land_xyz[1];
    slot.air.land_z = p.land_xyz[2];
    slot.air.axis_x = p.axis_xy[0];
    slot.air.axis_y = p.axis_xy[1];
    slot.air.deadband_u = 10.0f;
    slot.air.air_ticks = 0;
    slot.air.enabled = (p.flags & kProgAirSteerEnabled) != 0u;

    slot.move_scale = p.move_scale;
    slot.preserve_air_stick = (p.flags & kProgPreserveAirStick) != 0u ? 1u : 0u;
    slot.tail_len = out_len;
    slot.tail_ground_limit = static_cast<std::uint32_t>(p.tail_ground_limit);
    slot.enforce_entry_window = 1u;
    slot.allow_unknown_phase = 0u;
    slot.phase_back_mask = p.phase_back_mask;
    slot.phase_fwd_and_known = p.phase_fwd_and_known;
    slot.wait_speed_pct = static_cast<float>(p.wait_speed_pct);
    slot.speed_lo = p.speed_lo;
    slot.speed_hi = p.speed_hi;
    // ProgHdr::heading_lo/hi store absolute world yaw clamp_yaw(axis_yaw +- tol) (bpr1_writer.py:679-680,761-762);
    // FastMoveSlot::heading_lo/hi store relative degrees vs axis_yaw for eval_entry_window(herr = vel_yaw - axis_yaw).
    slot.heading_lo = fastmove::angle_clamp_180(p.heading_lo - axis_yaw);
    slot.heading_hi = fastmove::angle_clamp_180(p.heading_hi - axis_yaw);
    slot.max_across = 0.0f;

    std::uint32_t dst = 0u;
    for (const RleCmd& r : dp.runs) {
        for (std::uint32_t k = 0u; k < r.count && dst < out_len; ++k) {
            fastmove::TailCmd& tc = slot.tail_cmds[dst++];
            tc.fwd = r.fwd;
            tc.right = r.right;
            tc.flags = r.flags;
            tc.buttons = r.buttons;
            tc.pitch = r.pitch;
            tc.yaw = r.yaw;
        }
        if (dst >= out_len) break;
    }
    return true;
}

class ProgramStore {
public:
    bool load_file(const std::string& path, const std::string& expected_map,
                   const std::string& expected_floor_sha_hex,
                   const std::string& expected_model_sha_hex,
                   std::string* why) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) return fail_msg(why, "cannot open " + path);
        const std::streamoff sz = in.tellg();
        if (sz < static_cast<std::streamoff>(sizeof(FileHdr)) ||
            static_cast<std::uint64_t>(sz) > kMaxBprBytes) {
            return fail_msg(why, "bpr1 file size out of bounds");
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
        in.seekg(0, std::ios::beg);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), sz)) {
            return fail_msg(why, "failed reading " + path);
        }
        return load_bytes(std::move(bytes), expected_map, expected_floor_sha_hex, expected_model_sha_hex, why);
    }

    bool load_bytes(std::vector<std::uint8_t> bytes, const std::string& expected_map,
                    const std::string& expected_floor_sha_hex,
                    const std::string& expected_model_sha_hex,
                    std::string* why) {
        clear();
        if (bytes.size() < sizeof(FileHdr) || bytes.size() > kMaxBprBytes) {
            return fail_msg(why, "bpr1 size out of bounds");
        }
        FileHdr fh{};
        std::memcpy(&fh, bytes.data(), sizeof(FileHdr));
        if (std::memcmp(fh.magic, "BPR1", 4) != 0) return fail_msg(why, "bad magic");
        if (fh.version != kBprVersion) return fail_msg(why, "unsupported bpr1 version");
        if (fh.flags != 0u) return fail_msg(why, "nonzero file flags");
        if (!all_zero(fh.reserved, sizeof(fh.reserved))) return fail_msg(why, "nonzero file reserved bytes");
        if (fnv1a(bytes.data(), offsetof(FileHdr, header_fnv1a)) != fh.header_fnv1a) {
            return fail_msg(why, "header fnv1a mismatch");
        }
        std::string map_name;
        if (!valid_ascii_name(fh.map, sizeof(fh.map), &map_name)) return fail_msg(why, "bad map name");
        if (!expected_map.empty() && map_name != expected_map) return fail_msg(why, "map name mismatch");

        if (!expected_floor_sha_hex.empty()) {
            std::array<std::uint8_t, 32> want{};
            if (!from_hex32(expected_floor_sha_hex, &want)) return fail_msg(why, "invalid expected floor_sha");
            if (std::memcmp(fh.floor_sha, want.data(), 32) != 0) return fail_msg(why, "floor_sha mismatch");
        }
        if (!expected_model_sha_hex.empty()) {
            std::array<std::uint8_t, 32> want{};
            if (!from_hex32(expected_model_sha_hex, &want)) return fail_msg(why, "invalid expected model_sha");
            if (std::memcmp(fh.model_sha, want.data(), 32) != 0) return fail_msg(why, "model_sha mismatch");
        }

        if (fh.n_connections == 0u || fh.n_connections > kMaxConnections) {
            return fail_msg(why, "connection count out of range");
        }
        if (fh.n_programs < fh.n_connections) return fail_msg(why, "program count < connection count");
        if (fh.conn_table_offset != sizeof(FileHdr)) return fail_msg(why, "bad conn_table_offset");
        const std::uint64_t expected_body_off =
            static_cast<std::uint64_t>(sizeof(FileHdr)) +
            static_cast<std::uint64_t>(fh.n_connections) * sizeof(ConnHdr);
        if (fh.body_offset != expected_body_off) return fail_msg(why, "bad body_offset");
        if (expected_body_off + static_cast<std::uint64_t>(fh.body_bytes) != bytes.size()) {
            return fail_msg(why, "file length mismatch");
        }

        // Single-pass SHA-256 verification: payload_sha256 over [224..EOF] and whole-file SHA-256.
        std::string tmp_file_sha_hex;
        std::array<std::uint8_t, 32> tmp_file_sha{};
        {
            iw5::Sha256 payload_h;
            iw5::Sha256 file_h;
            file_h.update(bytes.data(), sizeof(FileHdr));
            const std::uint8_t* pl = bytes.data() + sizeof(FileHdr);
            const std::size_t pl_len = bytes.size() - sizeof(FileHdr);
            payload_h.update(pl, pl_len);
            file_h.update(pl, pl_len);
            const std::string got_pl_hex = payload_h.hex();
            const std::string want_pl_hex = to_hex(fh.payload_sha256, 32);
            if (got_pl_hex != want_pl_hex) return fail_msg(why, "payload sha256 mismatch");
            tmp_file_sha_hex = file_h.hex();
            from_hex32(tmp_file_sha_hex, &tmp_file_sha);
        }

        // Eagerly copy & validate the flat ConnHdr table (Part 1).
        std::vector<ConnHdr> hdrs(fh.n_connections);
        std::memcpy(hdrs.data(), bytes.data() + fh.conn_table_offset,
                    static_cast<std::size_t>(fh.n_connections) * sizeof(ConnHdr));

        std::uint64_t sum_progs = 0;
        for (std::uint32_t i = 0; i < fh.n_connections; ++i) {
            const ConnHdr& c = hdrs[i];
            if (i > 0 && c.conn_id <= hdrs[i - 1].conn_id) {
                return fail_msg(why, "conn_id not strictly ascending");
            }
            if (c.prog_count == 0u) return fail_msg(why, "conn prog_count == 0");
            if (c.kind_mask == 0u) return fail_msg(why, "conn kind_mask == 0");
            if ((c.flags & ~kConnFlagsMask) != 0u) return fail_msg(why, "conn reserved flags nonzero");
            if (c.dmin > c.dmax || c.dmax > 99u) return fail_msg(why, "conn damage bounds invalid");
            if (!finite_v3(c.take_xyz) || !finite_v3(c.land_xyz)) return fail_msg(why, "conn non-finite coords");
            if (!finite_f(c.vmin) || !finite_f(c.vmax) || c.vmin < 0.0f || c.vmin > c.vmax) {
                return fail_msg(why, "conn entry speed bounds invalid");
            }
            if (!finite_f(c.vexit_min) || !finite_f(c.vexit_max) || c.vexit_min < 0.0f || c.vexit_min > c.vexit_max) {
                return fail_msg(why, "conn exit speed bounds invalid");
            }
            const std::uint64_t min_bytes =
                static_cast<std::uint64_t>(c.prog_count) * (sizeof(ProgHdr) + sizeof(RleCmd));
            if (c.body_bytes < min_bytes) return fail_msg(why, "conn body_bytes too short");
            if (static_cast<std::uint64_t>(c.body_offset) + static_cast<std::uint64_t>(c.body_bytes) > fh.body_bytes) {
                return fail_msg(why, "conn body range out of bounds");
            }
            sum_progs += c.prog_count;
        }
        if (sum_progs != fh.n_programs) return fail_msg(why, "sum(prog_count) != n_programs");

        fh_ = fh;
        map_ = std::move(map_name);
        file_sha_hex_ = std::move(tmp_file_sha_hex);
        file_sha_ = tmp_file_sha;
        raw_ = std::move(bytes);
        conns_ = std::move(hdrs);
        decoded_.assign(conns_.size(), DecodedConnection{});
        is_decoded_.assign(conns_.size(), 0u);
        decoded_count_ = 0u;
        loaded_ = true;
        return true;
    }

    void clear() {
        loaded_ = false;
        fh_ = FileHdr{};
        map_.clear();
        file_sha_hex_.clear();
        file_sha_.fill(0u);
        raw_.clear();
        conns_.clear();
        decoded_.clear();
        is_decoded_.clear();
        decoded_count_ = 0u;
    }

    bool loaded() const noexcept { return loaded_; }
    const FileHdr& file_header() const noexcept { return fh_; }
    const std::string& map() const noexcept { return map_; }
    const std::string& file_sha_hex() const noexcept { return file_sha_hex_; }
    const std::array<std::uint8_t, 32>& file_sha() const noexcept { return file_sha_; }
    std::size_t connection_count() const noexcept { return conns_.size(); }
    std::uint32_t program_count() const noexcept { return fh_.n_programs; }
    std::size_t decoded_connection_count() const noexcept { return decoded_count_; }
    const ConnHdr& header(std::size_t conn_idx) const noexcept { return conns_[conn_idx]; }
    bool is_connection_decoded(std::size_t conn_idx) const noexcept {
        return conn_idx < is_decoded_.size() && is_decoded_[conn_idx] != 0u;
    }

    // O(log N) lookup by conn_id; returns -1 if not found.
    std::int32_t find_connection_by_id(std::uint32_t conn_id) const noexcept {
        std::size_t lo = 0, hi = conns_.size();
        while (lo < hi) {
            const std::size_t mid = lo + (hi - lo) / 2;
            if (conns_[mid].conn_id < conn_id) lo = mid + 1;
            else hi = mid;
        }
        if (lo < conns_.size() && conns_[lo].conn_id == conn_id) return static_cast<std::int32_t>(lo);
        return -1;
    }

    // On-demand decode & validate one connection body (cached in decoded_[conn_idx]).
    const DecodedConnection* get_connection(std::size_t conn_idx, std::string* why) {
        if (!loaded_ || conn_idx >= conns_.size()) {
            if (why) *why = "conn_idx out of range";
            return nullptr;
        }
        if (is_decoded_[conn_idx]) return &decoded_[conn_idx];

        const ConnHdr& ch = conns_[conn_idx];
        const std::uint8_t* base = raw_.data() + fh_.body_offset + ch.body_offset;
        const std::size_t len = ch.body_bytes;
        if (fnv1a(base, len) != ch.body_fnv1a) {
            if (why) *why = "corrupt body fnv1a";
            return nullptr;
        }

        DecodedConnection dc;
        dc.programs.reserve(ch.prog_count);
        std::size_t pos = 0;
        for (std::uint32_t pi = 0; pi < ch.prog_count; ++pi) {
            if (pos + sizeof(ProgHdr) > len) {
                if (why) *why = "truncated ProgHdr";
                return nullptr;
            }
            DecodedProgram dp;
            std::memcpy(&dp.hdr, base + pos, sizeof(ProgHdr));
            pos += sizeof(ProgHdr);
            const ProgHdr& p = dp.hdr;

            if (pi > 0 && p.program_id <= dc.programs.back().hdr.program_id) {
                if (why) *why = "program_id not strictly ascending within connection";
                return nullptr;
            }
            if (!validate_prog_hdr(p, ch, pi == 0, why)) return nullptr;

            const std::uint64_t rle_bytes = static_cast<std::uint64_t>(p.rle_count) * sizeof(RleCmd);
            if (pos + rle_bytes > len) {
                if (why) *why = "truncated RleCmd array";
                return nullptr;
            }
            dp.runs.resize(p.rle_count);
            std::memcpy(dp.runs.data(), base + pos, static_cast<std::size_t>(rle_bytes));
            pos += static_cast<std::size_t>(rle_bytes);

            if (!validate_rle_cmds(dp, why)) return nullptr;
            dc.programs.push_back(std::move(dp));
        }
        if (pos != len) {
            if (why) *why = "trailing bytes in connection body";
            return nullptr;
        }

        decoded_[conn_idx] = std::move(dc);
        is_decoded_[conn_idx] = 1u;
        ++decoded_count_;
        return &decoded_[conn_idx];
    }

    // Frame-budget-guarded on-demand fetch (<= 5 ms/frame total across all bots).
    // When already decoded, returns immediately without consuming budget.
    // When frame_spent_us >= frame_budget_us, sets *deferred = true and returns nullptr cleanly.
    template <class ClockUsFn>
    const DecodedConnection* get_connection_budgeted(std::size_t conn_idx,
                                                     std::int64_t frame_budget_us,
                                                     std::int64_t& frame_spent_us,
                                                     ClockUsFn now_us,
                                                     bool* deferred,
                                                     std::string* why) {
        if (deferred) *deferred = false;
        if (!loaded_ || conn_idx >= conns_.size()) {
            if (why) *why = "conn_idx out of range";
            return nullptr;
        }
        if (is_decoded_[conn_idx]) return &decoded_[conn_idx];
        if (frame_budget_us > 0 && frame_spent_us >= frame_budget_us) {
            if (deferred) *deferred = true;
            return nullptr;
        }
        const std::int64_t t0 = now_us();
        const DecodedConnection* res = get_connection(conn_idx, why);
        const std::int64_t dt = now_us() - t0;
        if (dt > 0) frame_spent_us += dt;
        return res;
    }

private:
    static bool validate_prog_hdr(const ProgHdr& p, const ConnHdr& ch, bool is_first, std::string* why) {
        if (p.kind > kMaxKind) return fail_msg(why, "program kind out of range");
        if (p.pace > 3u) return fail_msg(why, "program pace out of range");
        if (p.damage > 99u) return fail_msg(why, "program damage >= 100 (lethal refused)");
        if ((p.flags & ~kProgFlagsMask) != 0u) return fail_msg(why, "program reserved flags nonzero");
        if (p.pad0 != 0u || p.pad1 != 0u || p.reserved != 0u) return fail_msg(why, "program pad/reserved nonzero");
        if (p.wait_speed_pct > 100u) return fail_msg(why, "wait_speed_pct > 100");
        const bool rest_only = (p.flags & kProgRestOnly) != 0u;
        if (rest_only) {
            if (p.rest_reason < 1u || p.rest_reason > 3u) return fail_msg(why, "rest_only missing valid rest_reason");
        } else {
            if (p.rest_reason != 0u) return fail_msg(why, "non-rest_only program has nonzero rest_reason");
        }
        if (p.tail_pieces == 0u || p.rle_count == 0u) return fail_msg(why, "zero tail_pieces or rle_count");
        if (p.press_piece != 0xFFFFu && p.press_piece >= p.tail_pieces) {
            return fail_msg(why, "press_piece >= tail_pieces");
        }
        if (!finite_v3(p.entry_xyz) || !finite_f(p.axis_xy[0]) || !finite_f(p.axis_xy[1]) ||
            !finite_f(p.target_speed) || !finite_f(p.speed_lo) || !finite_f(p.speed_hi) ||
            !finite_f(p.heading_lo) || !finite_f(p.heading_hi) ||
            !finite_f(p.want_pitch) || !finite_f(p.want_yaw) || !finite_f(p.move_scale) ||
            !finite_v3(p.takeoff_xyz) || !finite_v3(p.land_xyz) ||
            !finite_v3(p.exit_xyz) || !finite_v3(p.exit_vel) || !finite_f(p.time_s)) {
            return fail_msg(why, "non-finite float in ProgHdr");
        }
        const double ax_norm = std::hypot(static_cast<double>(p.axis_xy[0]), static_cast<double>(p.axis_xy[1]));
        if (std::fabs(ax_norm - 1.0) >= 1e-3) return fail_msg(why, "axis_xy not unit length");
        if (p.speed_lo < 0.0f || p.speed_lo > p.target_speed || p.target_speed > p.speed_hi) {
            return fail_msg(why, "speed window invariant failed (speed_lo <= target_speed <= speed_hi)");
        }
        if (std::fabs(p.want_pitch) > 89.0f) return fail_msg(why, "want_pitch out of [-89, 89]");
        if (std::fabs(p.want_yaw) > 360.0f) return fail_msg(why, "want_yaw out of [-360, 360]");
        if (p.move_scale <= 0.05f || p.move_scale > 3.0f) return fail_msg(why, "move_scale out of (0.05, 3.0]");
        if (p.time_s <= 0.0f) return fail_msg(why, "time_s <= 0");
        if ((p.hold_buttons & ~fastmove::kMoveBtnMask) != 0u) {
            return fail_msg(why, "hold_buttons contains non-movement bit outside 0x702");
        }
        if ((p.hold_buttons & fastmove::kBtnSprint) != 0u) {
            return fail_msg(why, "hold_buttons must not hold sprint bit 0x2");
        }
        if ((p.phase_back_mask & ~kPhaseBackValidMask) != 0u ||
            (p.phase_fwd_and_known & ~kPhaseFwdValidMask) != 0u) {
            return fail_msg(why, "phase mask reserved bits nonzero");
        }
        const bool exit_gnd = (p.flags & kProgExitGrounded) != 0u;
        if (exit_gnd != (p.exit_ground != kGroundNone)) {
            return fail_msg(why, "exit_grounded flag disagrees with exit_ground");
        }
        if ((ch.kind_mask & (1u << p.kind)) == 0u) return fail_msg(why, "program kind missing from ConnHdr.kind_mask");
        if (p.damage < ch.dmin || p.damage > ch.dmax) return fail_msg(why, "program damage outside ConnHdr [dmin,dmax]");
        if (is_first) {
            if (std::memcmp(p.takeoff_xyz, ch.take_xyz, 12) != 0) {
                return fail_msg(why, "Prog[0].takeoff_xyz differs bitwise from ConnHdr.take_xyz");
            }
            if (std::memcmp(p.land_xyz, ch.land_xyz, 12) != 0) {
                return fail_msg(why, "Prog[0].land_xyz differs bitwise from ConnHdr.land_xyz");
            }
        }
        return true;
    }

    static bool validate_rle_cmds(DecodedProgram& dp, std::string* why) {
        std::uint32_t total = 0u;
        std::uint32_t last_chg = 0u;
        bool prev_jump = false;
        std::int64_t last_jump_pc = -100000;
        for (std::size_t i = 0; i < dp.runs.size(); ++i) {
            const RleCmd& r = dp.runs[i];
            if (r.count == 0u) return fail_msg(why, "rle count == 0");
            if (r.fwd < -127 || r.right < -127) return fail_msg(why, "stick byte -128 out of [-127, 127]");
            if ((r.flags & ~1u) != 0u) return fail_msg(why, "rle reserved flags nonzero");
            if (r.pad != 0u) return fail_msg(why, "rle pad nonzero");
            if ((r.buttons & ~fastmove::kMoveBtnMask) != 0u) {
                return fail_msg(why, "rle button outside 0x702 movement mask");
            }
            if (!finite_f(r.pitch) || !finite_f(r.yaw)) return fail_msg(why, "rle non-finite angle");
            if (std::fabs(r.pitch) > 89.0f) return fail_msg(why, "rle pitch out of [-89, 89]");
            if (std::fabs(r.yaw) > 360.0f) return fail_msg(why, "rle yaw out of [-360, 360]");

            const bool cur_jump = (r.buttons & 0x400u) != 0u;
            if (cur_jump && !prev_jump) {
                if (last_jump_pc >= 0 && (static_cast<std::int64_t>(total) - last_jump_pc) < kC1JumpMinPieces) {
                    return fail_msg(why, "c1 violation: two jump presses < 500 ms (170 pieces) apart");
                }
                last_jump_pc = static_cast<std::int64_t>(total);
            }
            prev_jump = cur_jump;
            if (i > 0) last_chg = total;
            total += r.count;
            if (total > 0xFFFFu) return fail_msg(why, "rle sum overflow");
        }
        if (total != dp.hdr.tail_pieces) return fail_msg(why, "sum(rle.count) != ProgHdr.tail_pieces");
        dp.last_change_piece = last_chg;
        return true;
    }

    bool loaded_ = false;
    FileHdr fh_{};
    std::string map_;
    std::string file_sha_hex_;
    std::array<std::uint8_t, 32> file_sha_{};
    std::vector<std::uint8_t> raw_;
    std::vector<ConnHdr> conns_;
    std::vector<DecodedConnection> decoded_;
    std::vector<std::uint8_t> is_decoded_;
    std::size_t decoded_count_ = 0u;
};

// BPL1 v1 sidecar: maps existing v5 <map>.bna link_id -> BPR1 conn_idx with bitwise take_xyz verification.
class LinkSidecar {
public:
    bool load_bytes(const std::vector<std::uint8_t>& bytes,
                    const std::array<std::uint8_t, 32>& expected_bna_bake_id,
                    const ProgramStore& store,
                    std::string* why) {
        rows_.clear();
        if (!store.loaded()) return fail_msg(why, "program store not loaded");
        if (bytes.size() < sizeof(BplHdr)) return fail_msg(why, "bpl1 shorter than header");
        BplHdr h{};
        std::memcpy(&h, bytes.data(), sizeof(BplHdr));
        if (std::memcmp(h.magic, "BPL1", 4) != 0) return fail_msg(why, "bad bpl1 magic");
        if (h.version != kBplVersion) return fail_msg(why, "unsupported bpl1 version");
        if (h.reserved != 0u) return fail_msg(why, "nonzero bpl1 reserved");
        if (fnv1a(bytes.data(), offsetof(BplHdr, header_fnv1a)) != h.header_fnv1a) {
            return fail_msg(why, "bpl1 header fnv1a mismatch");
        }
        const std::uint64_t want_bytes =
            static_cast<std::uint64_t>(sizeof(BplHdr)) +
            static_cast<std::uint64_t>(h.n_links) * sizeof(BplRow);
        if (want_bytes != bytes.size()) return fail_msg(why, "bpl1 file size mismatch");
        if (std::memcmp(h.bna_bake_id, expected_bna_bake_id.data(), 32) != 0) {
            return fail_msg(why, "wrong bna_bake_id");
        }
        if (std::memcmp(h.bpr1_file_sha, store.file_sha().data(), 32) != 0) {
            return fail_msg(why, "bpr1_file_sha mismatch");
        }

        std::vector<BplRow> tmp(h.n_links);
        if (h.n_links > 0) {
            std::memcpy(tmp.data(), bytes.data() + sizeof(BplHdr),
                        static_cast<std::size_t>(h.n_links) * sizeof(BplRow));
        }
        for (std::uint32_t i = 0; i < h.n_links; ++i) {
            const BplRow& r = tmp[i];
            if (i > 0 && r.link_id <= tmp[i - 1].link_id) {
                return fail_msg(why, "bpl1 link_id not strictly ascending");
            }
            if (r.conn_idx >= store.connection_count()) {
                return fail_msg(why, "bpl1 conn_idx out of range");
            }
            const ConnHdr& ch = store.header(r.conn_idx);
            if (std::memcmp(r.take_xyz, ch.take_xyz, 12) != 0) {
                return fail_msg(why, "bpl1 take_xyz differs bitwise from ConnHdr.take_xyz");
            }
        }
        rows_ = std::move(tmp);
        return true;
    }

    // Lookup link_id -> conn_idx, verifying bitwise take_xyz against the caller's AreaFile Member[L.first].take.
    // Genuinely noexcept & zero heap allocations (const char** error pointer).
    std::int32_t resolve_link(std::uint32_t link_id, const float member_take_xyz[3],
                              const char** why = nullptr) const noexcept {
        std::size_t lo = 0, hi = rows_.size();
        while (lo < hi) {
            const std::size_t mid = lo + (hi - lo) / 2;
            if (rows_[mid].link_id < link_id) lo = mid + 1;
            else hi = mid;
        }
        if (lo >= rows_.size() || rows_[lo].link_id != link_id) {
            if (why) *why = "link_id not in bpl1 sidecar";
            return -1;
        }
        if (std::memcmp(rows_[lo].take_xyz, member_take_xyz, 12) != 0) {
            if (why) *why = "member take_xyz differs bitwise from bpl1 row";
            return -1;
        }
        return static_cast<std::int32_t>(rows_[lo].conn_idx);
    }

    std::size_t size() const noexcept { return rows_.size(); }

private:
    std::vector<BplRow> rows_;
};

}  // namespace botnav::program_store
