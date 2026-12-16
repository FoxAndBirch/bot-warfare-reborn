#pragma once
// botnav_btc1.hpp -- Fail-closed .btc1 v1/v2 tactical sidecar loader and query helpers
// for low-cover spots, off-angle posts, and elevated window/ledge vantages.
//
// Pure C++20 engine-free header (zero Windows or IW5 headers).
// Binary contract locked with tools/navbake/bake_btc1.py (v1 & v2 backwards-compatible):
//   Header (128 B): magic="BTC1", version=1|2, flags=0, payload_fnv1a, bna_bake_sha256[32], mapname[32],
//                   btz_zone_count, bna_portal_count, low_cover_count, portal_mask_count, off_angle_count,
//                   source_ff_tag, btz_header_fnv, btz_payload_fnv,
//                   vantage_count (112..115; 0 in v1), vantage_vis_count (116..119; 0 in v1), reserved[8]=0 (120..127)
//   Sec 1  (low_cover_count * 20 B):   pos[3] f32, zone_id u16, cover_mask_8 u8, shoot_mask_8 u8, flags u16, cover_top_dz_q u16
//   Sec 2  (portal_mask_count * 4 B):  mask_left_16 u16, mask_right_16 u16
//   Sec 3  (off_angle_count * 24 B):   pos[3] f32, zone_id u16, watch_exit_idx u16, approach_offset_deg u16, flags u16,
//                                      watch_sector_8 u8, score_u8 u8, reserved u16
//   Sec 4A (vantage_count * 40 B, v2): stand_pos[3] f32, window_aim_pos[3] f32, vis_first u32, vis_count u16,
//                                      zone_id u16, flags u16, drop_height_q u16, sill_top_dz_q u16,
//                                      pie_score_u8 u8, exposed_mask_8 u8 (byte 39: 8-sector 360-deg other-zone exposure)
//   Sec 4B (vantage_vis_count * 4 B):  target_zone u16, vis_frac_u8 u8 (1..255), vis_flags u8

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace botbtc1 {

constexpr std::uint32_t kBtc1VersionV1 = 1u;
constexpr std::uint32_t kBtc1VersionV2 = 2u;
constexpr std::uint32_t kBtc1Version = kBtc1VersionV2;
constexpr std::size_t kBtc1HeaderSize = 128u;
constexpr std::size_t kBtc1LowSize = 20u;
constexpr std::size_t kBtc1PortalSize = 4u;
constexpr std::size_t kBtc1OffSize = 24u;
constexpr std::size_t kBtc1VantageSize = 40u;
constexpr std::size_t kBtc1VantageVisSize = 4u;

// Section 1 low-cover flags (mirror bake_btc1.py).
constexpr std::uint16_t kLowFlagSolidBsp = 0x0001u;
constexpr std::uint16_t kLowFlagVerifiedSmodel = 0x0002u;
constexpr std::uint16_t kLowFlagVehicleHull = 0x0004u;
constexpr std::uint16_t kLowFlagHasFallback = 0x0008u;
constexpr std::uint16_t kLowFlagExplosiveHazard = 0x0010u;

// Section 3 off-angle / concealment flags (mirror bake_btc1.py).
constexpr std::uint16_t kOffFlagArchRoof = 0x0001u;
constexpr std::uint16_t kOffFlagWallAlcove = 0x0002u;
constexpr std::uint16_t kOffFlagTallGrass = 0x0004u;
constexpr std::uint16_t kOffFlagHasFallback = 0x0008u;
constexpr std::uint16_t kOffFlagExplosiveHazard = 0x0010u;

// Section 4A elevated vantage post flags (mirror bake_btc1.py).
constexpr std::uint16_t kVantageFlagHighGround = 0x0001u;
constexpr std::uint16_t kVantageFlagSillCover = 0x0002u;
constexpr std::uint16_t kVantageFlagCrouchShoot = 0x0004u;
constexpr std::uint16_t kVantageFlagHasDrop = 0x0008u;
constexpr std::uint16_t kVantageFlagBreakableGlass = 0x0010u;
constexpr std::uint16_t kVantageFlagRoofShelter = 0x0020u;
constexpr std::uint16_t kVantageFlagNarrowLedge = 0x0040u;
constexpr std::uint16_t kVantageFlagExplosiveHazard = 0x0080u;
constexpr std::uint16_t kVantageValidFlags =
    kVantageFlagHighGround | kVantageFlagSillCover | kVantageFlagCrouchShoot |
    kVantageFlagHasDrop | kVantageFlagBreakableGlass | kVantageFlagRoofShelter |
    kVantageFlagNarrowLedge | kVantageFlagExplosiveHazard;

// Section 4B per-sightline flags (mirror bake_btc1.py).
constexpr std::uint8_t kVantageVisBreakableGlass = 0x01u;
constexpr std::uint8_t kVantageVisCrouchClear = 0x02u;
constexpr std::uint8_t kVantageVisValidFlags = kVantageVisBreakableGlass | kVantageVisCrouchClear;

constexpr std::uint16_t kAnyWatchExit = 0xFFFFu;

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

#pragma pack(push, 1)
struct Btc1HeaderDisk {
    char          magic[4];
    std::uint32_t version;
    std::uint32_t flags;
    std::uint32_t payload_fnv1a;
    std::uint8_t  bna_bake_sha256[32];
    char          mapname[32];
    std::uint32_t btz_zone_count;
    std::uint32_t bna_portal_count;
    std::uint32_t low_cover_count;
    std::uint32_t portal_mask_count;
    std::uint32_t off_angle_count;
    std::uint32_t source_ff_tag;
    std::uint32_t btz_header_fnv;
    std::uint32_t btz_payload_fnv;
    std::uint32_t vantage_count;      // 112..115 (0 in v1)
    std::uint32_t vantage_vis_count;  // 116..119 (0 in v1)
    std::uint8_t  reserved[8];        // 120..127 (all 0)
};

struct Btc1LowCoverDisk {
    float         pos[3];
    std::uint16_t zone_id;
    std::uint8_t  cover_mask_8;
    std::uint8_t  shoot_mask_8;
    std::uint16_t flags;
    std::uint16_t cover_top_dz_q;  // 0.25 u units
};

struct Btc1PortalMaskDisk {
    std::uint16_t mask_left_16;
    std::uint16_t mask_right_16;
};

struct Btc1OffAngleDisk {
    float         pos[3];
    std::uint16_t zone_id;
    std::uint16_t watch_exit_idx;
    std::uint16_t approach_offset_deg;
    std::uint16_t flags;
    std::uint8_t  watch_sector_8;
    std::uint8_t  score_u8;
    std::uint16_t reserved;
};

struct Btc1VantageDisk {
    float         stand_pos[3];
    float         window_aim_pos[3];
    std::uint32_t vis_first;
    std::uint16_t vis_count;
    std::uint16_t zone_id;
    std::uint16_t flags;
    std::uint16_t drop_height_q;   // 0.25 u units
    std::uint16_t sill_top_dz_q;   // 0.25 u units
    std::uint8_t  pie_score_u8;
    std::uint8_t  exposed_mask_8;  // byte 39: 8-sector 360-deg other-zone exposure (bit k = 45*k deg CCW from +X)
};

struct Btc1VantageVisDisk {
    std::uint16_t target_zone;
    std::uint8_t  vis_frac_u8;     // 1..255
    std::uint8_t  vis_flags;       // kVantageVis*
};
#pragma pack(pop)

static_assert(sizeof(Btc1HeaderDisk) == kBtc1HeaderSize, "Btc1HeaderDisk must be 128 B");
static_assert(offsetof(Btc1HeaderDisk, btz_header_fnv) == 104u, "btz_header_fnv must sit at offset 104");
static_assert(offsetof(Btc1HeaderDisk, btz_payload_fnv) == 108u, "btz_payload_fnv must sit at offset 108");
static_assert(offsetof(Btc1HeaderDisk, vantage_count) == 112u, "vantage_count must sit at offset 112");
static_assert(offsetof(Btc1HeaderDisk, vantage_vis_count) == 116u, "vantage_vis_count must sit at offset 116");
static_assert(offsetof(Btc1HeaderDisk, reserved) == 120u, "reserved[8] must sit at offset 120");
static_assert(sizeof(Btc1LowCoverDisk) == kBtc1LowSize, "Btc1LowCoverDisk must be 20 B");
static_assert(sizeof(Btc1PortalMaskDisk) == kBtc1PortalSize, "Btc1PortalMaskDisk must be 4 B");
static_assert(sizeof(Btc1OffAngleDisk) == kBtc1OffSize, "Btc1OffAngleDisk must be 24 B");
static_assert(sizeof(Btc1VantageDisk) == kBtc1VantageSize, "Btc1VantageDisk must be 40 B");
static_assert(offsetof(Btc1VantageDisk, exposed_mask_8) == 39u, "exposed_mask_8 must sit at byte 39");
static_assert(sizeof(Btc1VantageVisDisk) == kBtc1VantageVisSize, "Btc1VantageVisDisk must be 4 B");

struct LowCoverSpot {
    Vec3f         pos{};
    std::uint16_t zone_id = 0u;
    std::uint8_t  cover_mask_8 = 0u;
    std::uint8_t  shoot_mask_8 = 0u;
    std::uint16_t flags = 0u;
    float         cover_top_dz = 0.0f;
};

struct PortalMask {
    std::uint16_t mask_left_16 = 0u;
    std::uint16_t mask_right_16 = 0u;
};

struct OffAngleSpot {
    Vec3f         pos{};
    std::uint16_t zone_id = 0u;
    std::uint16_t watch_exit_idx = 0u;
    std::uint16_t approach_offset_deg = 0u;
    std::uint16_t flags = 0u;
    std::uint8_t  watch_sector_8 = 0u;
    std::uint8_t  score_u8 = 0u;
};

struct VantageVis {
    std::uint16_t target_zone = 0u;
    std::uint8_t  vis_frac_u8 = 0u;
    std::uint8_t  vis_flags = 0u;
    float         vis_frac = 0.0f;
};

inline int popcount_u8(std::uint8_t m) noexcept {
    int c = 0;
    while (m != 0u) {
        c += static_cast<int>(m & 1u);
        m >>= 1u;
    }
    return c;
}

struct VantagePost {
    Vec3f         stand_pos{};
    Vec3f         window_aim_pos{};
    std::uint32_t vis_first = 0u;
    std::uint16_t vis_count = 0u;
    std::uint16_t zone_id = 0u;
    std::uint16_t flags = 0u;
    float         drop_height_u = 0.0f;
    float         sill_top_dz = 0.0f;
    std::uint8_t  pie_score_u8 = 0u;
    std::uint8_t  exposed_mask_8 = 0u;

    int exposed_sector_count() const noexcept { return popcount_u8(exposed_mask_8); }
    bool has_sill_cover() const noexcept { return (flags & kVantageFlagSillCover) != 0u; }
    bool can_crouch_shoot() const noexcept { return (flags & kVantageFlagCrouchShoot) != 0u; }
    bool has_breakable_glass() const noexcept { return (flags & kVantageFlagBreakableGlass) != 0u; }
    bool is_narrow_ledge() const noexcept { return (flags & kVantageFlagNarrowLedge) != 0u; }
};

struct IncomingVantageRef {
    std::uint32_t post_idx = 0u;
    std::uint16_t from_zone = 0u;
    std::uint8_t  vis_flags = 0u;
    float         vis_frac = 0.0f;
};

struct ExpectedBinding {
    bool          check_mapname = false;
    std::string   mapname{};
    bool          check_bna_sha = false;
    std::array<std::uint8_t, 32> bna_bake_sha256{};
    bool          check_zone_count = false;
    std::uint32_t btz_zone_count = 0u;
    bool          check_portal_count = false;
    std::uint32_t bna_portal_count = 0u;
    bool          check_btz_fnv = false;
    std::uint32_t btz_header_fnv = 0u;
    std::uint32_t btz_payload_fnv = 0u;
};

enum class LoadError : std::uint8_t {
    kOk = 0,
    kIoFailed,
    kTooSmall,
    kBadMagic,
    kBadVersion,
    kNonZeroReserved,
    kBadCounts,
    kSizeMismatch,
    kBadMapname,
    kMapMismatch,
    kBnaShaMismatch,
    kZoneCountMismatch,
    kPortalCountMismatch,
    kBtzFnvMismatch,
    kPayloadFnvMismatch,
    kBadRecord,
};

inline std::uint32_t fnv1a_32(const void* data, std::size_t len) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0u; i < len; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

inline bool is_finite_v3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float dist2d_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

// Quantizes a 2D direction vector (from -> to) into 8 compass sectors (0..7, 45 deg each, centered on +X=0).
inline std::uint8_t dir_sector_8(const Vec3f& from, const Vec3f& to) noexcept {
    constexpr float kTwoPi = 6.28318530717958647692f;
    float a = std::atan2(to.y - from.y, to.x - from.x);
    if (a < 0.0f) a += kTwoPi;
    const int sec = static_cast<int>(std::floor((a / kTwoPi) * 8.0f + 0.5f)) & 7;
    return static_cast<std::uint8_t>(sec);
}

// Sweet-spot off-angle score: favors 20-55 deg offset from the doorway axis and clean sightlines.
// Peak 1.0 at 45..80 deg from attacker inward vector v_in; 0.0 at <=20 deg (obvious head-on); 0.2 above 100 deg.
inline float offangle_sweet_spot(float deg) noexcept {
#ifdef BTC1_MUTANT_HEADON_BEATS_OFFANGLE
    // Broken copy: prefers 0 deg head-on posts over 45-80 deg off-angles!
    const float clamped = (deg < 0.0f) ? 0.0f : ((deg > 180.0f) ? 180.0f : deg);
    return 1.0f - (clamped / 180.0f);
#else
    if (deg <= 20.0f) return 0.0f;
    if (deg < 45.0f) return (deg - 20.0f) / 25.0f;
    if (deg <= 80.0f) return 1.0f;
    if (deg < 100.0f) return 1.0f - 0.8f * ((deg - 80.0f) / 20.0f);
    return 0.2f;
#endif
}

struct RankedOffAngle {
    const OffAngleSpot* spot = nullptr;
    float score = 0.0f;
};

class Btc1Store {
public:
    void clear() {
        loaded_ = false;
        last_error_ = LoadError::kOk;
        version_ = 0u;
        mapname_.clear();
        bna_sha_.fill(0u);
        btz_zone_count_ = 0u;
        bna_portal_count_ = 0u;
        source_ff_tag_ = 0u;
        btz_header_fnv_ = 0u;
        btz_payload_fnv_ = 0u;
        payload_fnv1a_ = 0u;
        low_cover_.clear();
        portal_masks_.clear();
        off_angles_.clear();
        vantages_.clear();
        vantage_vis_.clear();
        low_span_.clear();
        off_span_.clear();
        vantage_span_.clear();
        incoming_vantages_.clear();
        incoming_span_.clear();
    }

    bool load_file(const std::string& path, const ExpectedBinding& expect = ExpectedBinding{}) {
        clear();
        std::ifstream ifs(path, std::ios::binary | std::ios::ate);
        if (!ifs) {
            last_error_ = LoadError::kIoFailed;
            return false;
        }
        const std::streamoff sz = ifs.tellg();
        if (sz < 0 || static_cast<std::uint64_t>(sz) > (64u * 1024u * 1024u)) {
            last_error_ = LoadError::kIoFailed;
            return false;
        }
        std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
        ifs.seekg(0, std::ios::beg);
        if (sz > 0 && !ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
            last_error_ = LoadError::kIoFailed;
            return false;
        }
        return load_bytes(buf.data(), buf.size(), expect);
    }

    bool load_bytes(const void* data, std::size_t len, const ExpectedBinding& expect = ExpectedBinding{}) {
        clear();
        if (data == nullptr || len < kBtc1HeaderSize) {
            last_error_ = LoadError::kTooSmall;
            return false;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        Btc1HeaderDisk hdr{};
        std::memcpy(&hdr, bytes, kBtc1HeaderSize);

#ifndef BTC1_MUTANT_SKIP_MAGIC
        if (std::memcmp(hdr.magic, "BTC1", 4u) != 0) {
            last_error_ = LoadError::kBadMagic;
            return false;
        }
#endif
        if (hdr.version != kBtc1VersionV1 && hdr.version != kBtc1VersionV2) {
            last_error_ = LoadError::kBadVersion;
            return false;
        }
        if (hdr.flags != 0u) {
            last_error_ = LoadError::kNonZeroReserved;
            return false;
        }
        for (std::uint8_t rb : hdr.reserved) {
            if (rb != 0u) {
                last_error_ = LoadError::kNonZeroReserved;
                return false;
            }
        }
#ifndef BTC1_MUTANT_V1_ALLOWS_VANTAGES
        if (hdr.version == kBtc1VersionV1 && (hdr.vantage_count != 0u || hdr.vantage_vis_count != 0u)) {
            last_error_ = LoadError::kNonZeroReserved;
            return false;
        }
#endif
        if (hdr.btz_zone_count == 0u || hdr.btz_zone_count > 65535u) {
            last_error_ = LoadError::kBadCounts;
            return false;
        }
        if (hdr.portal_mask_count != 0u && hdr.portal_mask_count != hdr.bna_portal_count) {
            last_error_ = LoadError::kBadCounts;
            return false;
        }
        const std::uint64_t want_sz =
            static_cast<std::uint64_t>(kBtc1HeaderSize) +
            static_cast<std::uint64_t>(hdr.low_cover_count) * kBtc1LowSize +
            static_cast<std::uint64_t>(hdr.portal_mask_count) * kBtc1PortalSize +
            static_cast<std::uint64_t>(hdr.off_angle_count) * kBtc1OffSize +
            static_cast<std::uint64_t>(hdr.vantage_count) * kBtc1VantageSize +
            static_cast<std::uint64_t>(hdr.vantage_vis_count) * kBtc1VantageVisSize;
        if (static_cast<std::uint64_t>(len) != want_sz) {
            last_error_ = LoadError::kSizeMismatch;
            return false;
        }

        // Validate NUL-terminated ASCII mapname.
        std::size_t name_len = 0u;
        while (name_len < sizeof(hdr.mapname) && hdr.mapname[name_len] != '\0') {
            const unsigned char c = static_cast<unsigned char>(hdr.mapname[name_len]);
            if (c < 0x20u || c > 0x7Eu) {
                last_error_ = LoadError::kBadMapname;
                return false;
            }
            ++name_len;
        }
        if (name_len == 0u || name_len == sizeof(hdr.mapname)) {
            last_error_ = LoadError::kBadMapname;
            return false;
        }
        const std::string parsed_map(hdr.mapname, name_len);
        if (expect.check_mapname && parsed_map != expect.mapname) {
            last_error_ = LoadError::kMapMismatch;
            return false;
        }
#ifndef BTC1_MUTANT_SKIP_BNA_SHA
        if (expect.check_bna_sha && std::memcmp(hdr.bna_bake_sha256, expect.bna_bake_sha256.data(), 32u) != 0) {
            last_error_ = LoadError::kBnaShaMismatch;
            return false;
        }
#endif
        if (expect.check_zone_count && hdr.btz_zone_count != expect.btz_zone_count) {
            last_error_ = LoadError::kZoneCountMismatch;
            return false;
        }
        if (expect.check_portal_count && hdr.bna_portal_count != expect.bna_portal_count) {
            last_error_ = LoadError::kPortalCountMismatch;
            return false;
        }
#ifndef BTC1_MUTANT_SKIP_BTZ_FNV
        if (expect.check_btz_fnv &&
            (hdr.btz_header_fnv != expect.btz_header_fnv || hdr.btz_payload_fnv != expect.btz_payload_fnv)) {
            last_error_ = LoadError::kBtzFnvMismatch;
            return false;
        }
#endif
#ifndef BTC1_MUTANT_SKIP_FNV
        const std::uint32_t got_fnv = fnv1a_32(bytes + kBtc1HeaderSize, len - kBtc1HeaderSize);
        if (got_fnv != hdr.payload_fnv1a) {
            last_error_ = LoadError::kPayloadFnvMismatch;
            return false;
        }
#endif

        // Parse & validate all three sections into temporary vectors before committing (atomic fail-closed).
        std::size_t off = kBtc1HeaderSize;
        std::vector<LowCoverSpot> tmp_low;
        tmp_low.reserve(hdr.low_cover_count);
        std::uint16_t prev_low_z = 0u;
        for (std::uint32_t i = 0u; i < hdr.low_cover_count; ++i) {
            Btc1LowCoverDisk d{};
            std::memcpy(&d, bytes + off, kBtc1LowSize);
            off += kBtc1LowSize;
            LowCoverSpot s{};
            s.pos = Vec3f{d.pos[0], d.pos[1], d.pos[2]};
            s.zone_id = d.zone_id;
            s.cover_mask_8 = d.cover_mask_8;
            s.shoot_mask_8 = d.shoot_mask_8;
            s.flags = d.flags;
            s.cover_top_dz = static_cast<float>(d.cover_top_dz_q) * 0.25f;
#ifndef BTC1_MUTANT_ACCEPT_BAD_ZONE_ID
            if (!is_finite_v3(s.pos) || s.zone_id >= hdr.btz_zone_count || (i > 0u && s.zone_id < prev_low_z)) {
                last_error_ = LoadError::kBadRecord;
                return false;
            }
#endif
            prev_low_z = s.zone_id;
            tmp_low.push_back(s);
        }

        std::vector<PortalMask> tmp_portals;
        tmp_portals.reserve(hdr.portal_mask_count);
        for (std::uint32_t i = 0u; i < hdr.portal_mask_count; ++i) {
            Btc1PortalMaskDisk d{};
            std::memcpy(&d, bytes + off, kBtc1PortalSize);
            off += kBtc1PortalSize;
            tmp_portals.push_back(PortalMask{d.mask_left_16, d.mask_right_16});
        }

        std::vector<OffAngleSpot> tmp_off;
        tmp_off.reserve(hdr.off_angle_count);
        std::uint16_t prev_off_z = 0u;
        for (std::uint32_t i = 0u; i < hdr.off_angle_count; ++i) {
            Btc1OffAngleDisk d{};
            std::memcpy(&d, bytes + off, kBtc1OffSize);
            off += kBtc1OffSize;
            OffAngleSpot s{};
            s.pos = Vec3f{d.pos[0], d.pos[1], d.pos[2]};
            s.zone_id = d.zone_id;
            s.watch_exit_idx = d.watch_exit_idx;
            s.approach_offset_deg = d.approach_offset_deg;
            s.flags = d.flags;
            s.watch_sector_8 = d.watch_sector_8;
            s.score_u8 = d.score_u8;
#ifndef BTC1_MUTANT_ACCEPT_BAD_ZONE_ID
            if (!is_finite_v3(s.pos) || s.zone_id >= hdr.btz_zone_count ||
                (i > 0u && s.zone_id < prev_off_z) || s.approach_offset_deg > 180u ||
                s.watch_sector_8 >= 8u || d.reserved != 0u) {
                last_error_ = LoadError::kBadRecord;
                return false;
            }
#endif
            prev_off_z = s.zone_id;
            tmp_off.push_back(s);
        }

        // Section 4A + 4B: Elevated Vantage Posts + Sparse Forward Sightlines (v2; 0 in v1).
        std::vector<VantagePost> tmp_vant;
        std::vector<VantageVis> tmp_vvis;
        tmp_vant.reserve(hdr.vantage_count);
        tmp_vvis.reserve(hdr.vantage_vis_count);
        std::uint16_t prev_vant_z = 0u;
        std::uint64_t expected_vis_first = 0u;
        for (std::uint32_t i = 0u; i < hdr.vantage_count; ++i) {
            Btc1VantageDisk d{};
            std::memcpy(&d, bytes + off, kBtc1VantageSize);
            off += kBtc1VantageSize;
            VantagePost p{};
            p.stand_pos = Vec3f{d.stand_pos[0], d.stand_pos[1], d.stand_pos[2]};
            p.window_aim_pos = Vec3f{d.window_aim_pos[0], d.window_aim_pos[1], d.window_aim_pos[2]};
            p.vis_first = d.vis_first;
            p.vis_count = d.vis_count;
            p.zone_id = d.zone_id;
            p.flags = d.flags;
            p.drop_height_u = static_cast<float>(d.drop_height_q) * 0.25f;
            p.sill_top_dz = static_cast<float>(d.sill_top_dz_q) * 0.25f;
            p.pie_score_u8 = d.pie_score_u8;
            p.exposed_mask_8 = d.exposed_mask_8;
#ifdef BTC1_MUTANT_REJECT_EXPOSED_MASK
            if (p.exposed_mask_8 != 0u) {
                last_error_ = LoadError::kBadRecord;
                return false;
            }
#endif
#ifndef BTC1_MUTANT_SKIP_VANTAGE_VALIDATION
            if (!is_finite_v3(p.stand_pos) || !is_finite_v3(p.window_aim_pos) ||
                p.zone_id >= hdr.btz_zone_count || (i > 0u && p.zone_id < prev_vant_z) ||
                (p.flags & ~kVantageValidFlags) != 0u || p.vis_count == 0u ||
                static_cast<std::uint64_t>(p.vis_first) != expected_vis_first ||
                static_cast<std::uint64_t>(p.vis_first) + static_cast<std::uint64_t>(p.vis_count) >
                    static_cast<std::uint64_t>(hdr.vantage_vis_count)) {
                last_error_ = LoadError::kBadRecord;
                return false;
            }
#endif
            prev_vant_z = p.zone_id;
            expected_vis_first += static_cast<std::uint64_t>(p.vis_count);
            tmp_vant.push_back(p);
        }
#ifndef BTC1_MUTANT_SKIP_VANTAGE_VALIDATION
        if (expected_vis_first != static_cast<std::uint64_t>(hdr.vantage_vis_count)) {
            last_error_ = LoadError::kBadRecord;
            return false;
        }
#endif
        for (std::uint32_t i = 0u; i < hdr.vantage_vis_count; ++i) {
            Btc1VantageVisDisk d{};
            std::memcpy(&d, bytes + off, kBtc1VantageVisSize);
            off += kBtc1VantageVisSize;
            VantageVis v{};
            v.target_zone = d.target_zone;
            v.vis_frac_u8 = d.vis_frac_u8;
            v.vis_flags = d.vis_flags;
            v.vis_frac = static_cast<float>(d.vis_frac_u8) * (1.0f / 255.0f);
#ifndef BTC1_MUTANT_SKIP_VANTAGE_VALIDATION
            if (v.target_zone >= hdr.btz_zone_count || v.vis_frac_u8 == 0u ||
                (v.vis_flags & ~kVantageVisValidFlags) != 0u) {
                last_error_ = LoadError::kBadRecord;
                return false;
            }
#endif
            tmp_vvis.push_back(v);
        }
#ifndef BTC1_MUTANT_SKIP_VANTAGE_VALIDATION
        // Verify each post's target slice has strictly increasing, non-self target zones.
        for (const VantagePost& p : tmp_vant) {
            for (std::uint16_t k = 0u; k < p.vis_count; ++k) {
                const VantageVis& v = tmp_vvis[static_cast<std::size_t>(p.vis_first) + k];
                if (v.target_zone == p.zone_id) {
                    last_error_ = LoadError::kBadRecord;
                    return false;
                }
                if (k > 0u && v.target_zone <= tmp_vvis[static_cast<std::size_t>(p.vis_first) + k - 1u].target_zone) {
                    last_error_ = LoadError::kBadRecord;
                    return false;
                }
            }
        }
#endif

        // Build O(1) per-zone span lookup tables (including forward & reverse vantage indices).
        std::vector<ZoneSpan> low_sp(hdr.btz_zone_count);
        for (std::uint32_t i = 0u; i < tmp_low.size(); ++i) {
            auto& sp = low_sp[tmp_low[i].zone_id];
            if (sp.count == 0u) sp.start = i;
            ++sp.count;
        }
        std::vector<ZoneSpan> off_sp(hdr.btz_zone_count);
        for (std::uint32_t i = 0u; i < tmp_off.size(); ++i) {
            auto& sp = off_sp[tmp_off[i].zone_id];
            if (sp.count == 0u) sp.start = i;
            ++sp.count;
        }
        std::vector<ZoneSpan> vant_sp(hdr.btz_zone_count);
        for (std::uint32_t i = 0u; i < tmp_vant.size(); ++i) {
            auto& sp = vant_sp[tmp_vant[i].zone_id];
            if (sp.count == 0u) sp.start = i;
            ++sp.count;
        }
        std::vector<ZoneSpan> inc_sp(hdr.btz_zone_count);
        for (std::uint32_t pi = 0u; pi < tmp_vant.size(); ++pi) {
            const VantagePost& p = tmp_vant[pi];
            for (std::uint16_t k = 0u; k < p.vis_count; ++k) {
                const std::uint16_t tz = tmp_vvis[static_cast<std::size_t>(p.vis_first) + k].target_zone;
                if (tz < hdr.btz_zone_count) ++inc_sp[tz].count;
            }
        }
        std::uint32_t inc_cursor = 0u;
        for (std::uint32_t z = 0u; z < hdr.btz_zone_count; ++z) {
            inc_sp[z].start = inc_cursor;
            inc_cursor += inc_sp[z].count;
        }
        std::vector<IncomingVantageRef> tmp_inc(inc_cursor);
        std::vector<std::uint32_t> inc_fill(hdr.btz_zone_count, 0u);
        for (std::uint32_t pi = 0u; pi < tmp_vant.size(); ++pi) {
            const VantagePost& p = tmp_vant[pi];
            for (std::uint16_t k = 0u; k < p.vis_count; ++k) {
                const VantageVis& v = tmp_vvis[static_cast<std::size_t>(p.vis_first) + k];
                if (v.target_zone < hdr.btz_zone_count) {
                    const std::uint32_t slot = inc_sp[v.target_zone].start + inc_fill[v.target_zone]++;
                    tmp_inc[slot] = IncomingVantageRef{pi, p.zone_id, v.vis_flags, v.vis_frac};
                }
            }
        }

        loaded_ = true;
        last_error_ = LoadError::kOk;
        version_ = hdr.version;
        mapname_ = parsed_map;
        std::memcpy(bna_sha_.data(), hdr.bna_bake_sha256, 32u);
        btz_zone_count_ = hdr.btz_zone_count;
        bna_portal_count_ = hdr.bna_portal_count;
        source_ff_tag_ = hdr.source_ff_tag;
        btz_header_fnv_ = hdr.btz_header_fnv;
        btz_payload_fnv_ = hdr.btz_payload_fnv;
        payload_fnv1a_ = hdr.payload_fnv1a;
        low_cover_ = std::move(tmp_low);
        portal_masks_ = std::move(tmp_portals);
        off_angles_ = std::move(tmp_off);
        vantages_ = std::move(tmp_vant);
        vantage_vis_ = std::move(tmp_vvis);
        low_span_ = std::move(low_sp);
        off_span_ = std::move(off_sp);
        vantage_span_ = std::move(vant_sp);
        incoming_vantages_ = std::move(tmp_inc);
        incoming_span_ = std::move(inc_sp);
        return true;
    }

    bool loaded() const noexcept { return loaded_; }
    LoadError last_error() const noexcept { return last_error_; }
    std::uint32_t version() const noexcept { return version_; }
    const std::string& mapname() const noexcept { return mapname_; }
    const std::array<std::uint8_t, 32>& bna_sha256() const noexcept { return bna_sha_; }
    std::uint32_t btz_zone_count() const noexcept { return btz_zone_count_; }
    std::uint32_t bna_portal_count() const noexcept { return bna_portal_count_; }
    std::uint32_t source_ff_tag() const noexcept { return source_ff_tag_; }
    std::uint32_t btz_header_fnv() const noexcept { return btz_header_fnv_; }
    std::uint32_t btz_payload_fnv() const noexcept { return btz_payload_fnv_; }
    std::uint32_t payload_fnv1a() const noexcept { return payload_fnv1a_; }

    const std::vector<LowCoverSpot>& low_cover() const noexcept { return low_cover_; }
    const std::vector<PortalMask>& portal_masks() const noexcept { return portal_masks_; }
    const std::vector<OffAngleSpot>& off_angles() const noexcept { return off_angles_; }
    const std::vector<VantagePost>& vantages() const noexcept { return vantages_; }
    const std::vector<VantageVis>& vantage_vis() const noexcept { return vantage_vis_; }

    std::size_t zone_vantage_count(std::uint16_t zone_id) const noexcept {
        return (loaded_ && zone_id < vantage_span_.size()) ? vantage_span_[zone_id].count : 0u;
    }

    const VantagePost* zone_vantage_data(std::uint16_t zone_id) const noexcept {
        if (!loaded_ || zone_id >= vantage_span_.size() || vantage_span_[zone_id].count == 0u) return nullptr;
        return &vantages_[vantage_span_[zone_id].start];
    }

    const VantageVis* vantage_targets(const VantagePost& p) const noexcept {
        if (!loaded_ || p.vis_count == 0u ||
            static_cast<std::size_t>(p.vis_first) + static_cast<std::size_t>(p.vis_count) > vantage_vis_.size()) {
            return nullptr;
        }
        return &vantage_vis_[p.vis_first];
    }

    std::size_t incoming_vantage_count(std::uint16_t target_zone) const noexcept {
        return (loaded_ && target_zone < incoming_span_.size()) ? incoming_span_[target_zone].count : 0u;
    }

    const IncomingVantageRef* incoming_vantage_data(std::uint16_t target_zone) const noexcept {
        if (!loaded_ || target_zone >= incoming_span_.size() || incoming_span_[target_zone].count == 0u) return nullptr;
        return &incoming_vantages_[incoming_span_[target_zone].start];
    }

    // Maximum forward window sightline vis_frac from any vantage in from_zone watching to_zone (0 if none).
    float max_window_vis(std::uint16_t from_zone, std::uint16_t to_zone) const noexcept {
        if (!loaded_ || from_zone >= vantage_span_.size()) return 0.0f;
        const ZoneSpan sp = vantage_span_[from_zone];
        float best = 0.0f;
        for (std::uint32_t i = 0u; i < sp.count; ++i) {
            const VantagePost& p = vantages_[sp.start + i];
            const VantageVis* tgts = vantage_targets(p);
            if (!tgts) continue;
            for (std::uint16_t k = 0u; k < p.vis_count; ++k) {
                if (tgts[k].target_zone == to_zone) {
                    if (tgts[k].vis_frac > best) best = tgts[k].vis_frac;
                    break;
                }
                if (tgts[k].target_zone > to_zone) break;
            }
        }
        return best;
    }

    PortalMask portal_mask(std::uint32_t portal_idx) const noexcept {
        if (!loaded_ || portal_idx >= portal_masks_.size()) return PortalMask{};
        return portal_masks_[portal_idx];
    }

    bool portal_sheltered_against(std::uint32_t portal_idx, std::uint16_t threat_mask_16, bool left_side) const noexcept {
        if (!loaded_ || portal_idx >= portal_masks_.size() || threat_mask_16 == 0u) return false;
        const std::uint16_t m = left_side ? portal_masks_[portal_idx].mask_left_16 : portal_masks_[portal_idx].mask_right_16;
        return (m & threat_mask_16) != 0u;
    }

    std::size_t zone_low_cover_count(std::uint16_t zone_id) const noexcept {
        return (loaded_ && zone_id < low_span_.size()) ? low_span_[zone_id].count : 0u;
    }

    const LowCoverSpot* zone_low_cover_data(std::uint16_t zone_id) const noexcept {
        if (!loaded_ || zone_id >= low_span_.size() || low_span_[zone_id].count == 0u) return nullptr;
        return &low_cover_[low_span_[zone_id].start];
    }

    std::size_t zone_off_angle_count(std::uint16_t zone_id) const noexcept {
        return (loaded_ && zone_id < off_span_.size()) ? off_span_[zone_id].count : 0u;
    }

    const OffAngleSpot* zone_off_angle_data(std::uint16_t zone_id) const noexcept {
        if (!loaded_ || zone_id >= off_span_.size() || off_span_[zone_id].count == 0u) return nullptr;
        return &off_angles_[off_span_[zone_id].start];
    }

    // Best verified low-cover spot in zone_id protecting against threat_pos (returns nullptr if tact_lowcover <= 0
    // or no spot both covers and shoots toward the threat sector).
    const LowCoverSpot* best_low_cover(std::uint16_t zone_id, const Vec3f& bot_pos, const Vec3f& threat_pos,
                                       int tact_lowcover_0_100) const noexcept {
        if (!loaded_ || tact_lowcover_0_100 <= 0 || zone_id >= low_span_.size()) return nullptr;
        const ZoneSpan sp = low_span_[zone_id];
        if (sp.count == 0u) return nullptr;
        const float w = static_cast<float>(std::clamp(tact_lowcover_0_100, 0, 100)) * 0.01f;
        const LowCoverSpot* best = nullptr;
        float best_score = -1e9f;
        for (std::uint32_t i = 0u; i < sp.count; ++i) {
            const LowCoverSpot& s = low_cover_[sp.start + i];
            const std::uint8_t sec = dir_sector_8(s.pos, threat_pos);
            const std::uint8_t bit = static_cast<std::uint8_t>(1u << sec);
            if ((s.cover_mask_8 & bit) == 0u || (s.shoot_mask_8 & bit) == 0u) continue;
            const float d = std::sqrt(dist2d_sq(bot_pos, s.pos));
            const float fallback_bonus = (s.flags & kLowFlagHasFallback) ? 0.25f : 0.0f;
            float sc = (1.0f + fallback_bonus) * w - d * 0.0020f;
            if (s.flags & kLowFlagExplosiveHazard) sc -= 0.85f;
            if (sc > best_score) {
                best_score = sc;
                best = &s;
            }
        }
        return best;
    }

    // Proactive pre-contact off-angle post-claim ranker:
    // Returns up to 3 top-ranked candidates in zone_id for a single post-claim sees_guard check (<50 us, 0 per-tick cost).
    // Scaled by tact_offangle_0_100 (Game sense); applies anti-cheese angle_burn rotation away from burned_pos.
    int pick_proactive_offangles(std::uint16_t zone_id, std::uint16_t watch_exit_idx, int tact_offangle_0_100,
                                 bool has_burned_pos, const Vec3f& burned_pos,
                                 RankedOffAngle out_top[3]) const noexcept {
        if (!loaded_ || tact_offangle_0_100 <= 0 || zone_id >= off_span_.size()) return 0;
        const ZoneSpan sp = off_span_[zone_id];
        if (sp.count == 0u) return 0;
        const float w = static_cast<float>(std::clamp(tact_offangle_0_100, 0, 100)) * 0.01f;
        int n_out = 0;
        for (std::uint32_t i = 0u; i < sp.count; ++i) {
            const OffAngleSpot& s = off_angles_[sp.start + i];
            if (watch_exit_idx != kAnyWatchExit && s.watch_exit_idx != watch_exit_idx) continue;
            const float angle_sc = offangle_sweet_spot(static_cast<float>(s.approach_offset_deg));
            const float bake_sc = static_cast<float>(s.score_u8) * (1.0f / 255.0f);
            float conceal = 0.0f;
            if (s.flags & kOffFlagArchRoof) conceal += 0.12f;
            if (s.flags & kOffFlagWallAlcove) conceal += 0.10f;
            if (s.flags & kOffFlagTallGrass) conceal += 0.12f;
            if (s.flags & kOffFlagHasFallback) conceal += 0.15f;
            float sc = (angle_sc * 0.65f + bake_sc * 0.35f + conceal) * w;
            if (s.flags & kOffFlagExplosiveHazard) sc -= 0.85f;
#ifndef BTC1_MUTANT_IGNORE_ANGLE_BURN
            if (has_burned_pos && dist2d_sq(s.pos, burned_pos) <= (72.0f * 72.0f)) {
                sc -= 0.85f;
            }
#else
            (void)has_burned_pos; (void)burned_pos;
#endif
            // Insert into sorted top-3 array (zero heap allocation).
            int pos = n_out;
            if (pos < 3) {
                ++n_out;
            } else if (sc <= out_top[2].score) {
                continue;
            } else {
                pos = 2;
            }
            while (pos > 0 && sc > out_top[pos - 1].score) {
                out_top[pos] = out_top[pos - 1];
                --pos;
            }
            out_top[pos] = RankedOffAngle{&s, sc};
        }
        return n_out;
    }

private:
    struct ZoneSpan {
        std::uint32_t start = 0u;
        std::uint32_t count = 0u;
    };

    bool loaded_ = false;
    LoadError last_error_ = LoadError::kOk;
    std::uint32_t version_ = 0u;
    std::string mapname_{};
    std::array<std::uint8_t, 32> bna_sha_{};
    std::uint32_t btz_zone_count_ = 0u;
    std::uint32_t bna_portal_count_ = 0u;
    std::uint32_t source_ff_tag_ = 0u;
    std::uint32_t btz_header_fnv_ = 0u;
    std::uint32_t btz_payload_fnv_ = 0u;
    std::uint32_t payload_fnv1a_ = 0u;
    std::vector<LowCoverSpot> low_cover_{};
    std::vector<PortalMask> portal_masks_{};
    std::vector<OffAngleSpot> off_angles_{};
    std::vector<VantagePost> vantages_{};
    std::vector<VantageVis> vantage_vis_{};
    std::vector<ZoneSpan> low_span_{};
    std::vector<ZoneSpan> off_span_{};
    std::vector<ZoneSpan> vantage_span_{};
    std::vector<IncomingVantageRef> incoming_vantages_{};
    std::vector<ZoneSpan> incoming_span_{};
};

}  // namespace botbtc1
