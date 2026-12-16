#pragma once
#include "hal/game_traits.hpp"
// botnav_sky_shadow.hpp -- Fail-closed .bsk1 v1 sky shadow-map sidecar loader,
// O(1) sky-dome / portal-corner / curated-hold / area visibility queries, and bounded
// sunlit-area + PortalExtra shaded-curb route-cost helpers.
//
// Pure C++20 engine-free header (zero Windows or IW5 headers).
// Binary contract locked byte-for-byte with tools/navbake/bake_sky.py (BSK1 v1):
//   Header (160 B): magic="BSK1", version=1, flags=0, payload_fnv1a, bna_bake_sha256[32], mapname[32],
//                   bna_area_count, bna_portal_count, btz_zone_count, btz_header_fnv, btz_payload_fnv,
//                   btc1_payload_fnv, btc1_low_count, btc1_off_count, btc1_vantage_count,
//                   dome_count (1..65535), hold_count, az_bins=24, el_bins=6, fault_ray_count, reserved[24]=0
//   Sec 1 (dome_count * 40 B):       solid_shaded[18], clear_sight[18], flags u16, solid_shade_pct u8, clear_sight_pct u8
//   Sec 2 (bna_portal_count * 4 B):  left_dome_idx u16, right_dome_idx u16
//   Sec 3 (hold_count * 24 B):       pos[3] f32, zone_id u16, dome_idx u16, source_idx u16,
//                                    source_kind u8, hold_flags u8, inset_dist_q u16, reserved u16 (sorted by zone_id)
//   Sec 4 (bna_area_count * 2 B):    area_dome_idx u16

#include "botnav_poly.hpp"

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

namespace botskyshadow {

constexpr std::uint32_t kBsk1Version = 1u;
constexpr std::size_t kBsk1HeaderSize = 160u;
constexpr std::size_t kBsk1DomeSize = 40u;
constexpr std::size_t kBsk1PortalSize = 4u;
constexpr std::size_t kBsk1HoldSize = 24u;
constexpr std::size_t kBsk1AreaSize = 2u;

constexpr std::uint32_t kAzBins = 24u;
constexpr std::uint32_t kElBins = 6u;
constexpr std::uint32_t kDomeBits = kAzBins * kElBins;  // 144
constexpr std::size_t kDomeMaskBytes = 18u;             // 144 / 8
constexpr std::uint32_t kMaxDomes = 65535u;
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;

// Section 1 dome flags (mirror bake_sky.py).
constexpr std::uint16_t kDomeFlagRoof = 0x0001u;
constexpr std::uint16_t kDomeFlagRoofClearSight = 0x0002u;
constexpr std::uint16_t kDomeFlagHadFault = 0x0004u;
constexpr std::uint16_t kDomeFlagInsetShifted = 0x0008u;
constexpr std::uint16_t kDomeValidFlags =
    kDomeFlagRoof | kDomeFlagRoofClearSight | kDomeFlagHadFault | kDomeFlagInsetShifted;

// Section 3 curated hold source kinds (mirror bake_sky.py).
constexpr std::uint8_t kHoldSrcLowCover = 0u;
constexpr std::uint8_t kHoldSrcOffAngle = 1u;
constexpr std::uint8_t kHoldSrcVantage = 2u;

// Section 3 curated hold flags (mirror bake_sky.py).
constexpr std::uint8_t kHoldFlagInsetShifted = 0x01u;
constexpr std::uint8_t kHoldFlagHasRoof = 0x02u;
constexpr std::uint8_t kHoldFlagHighShade = 0x04u;
constexpr std::uint8_t kHoldValidFlags =
    kHoldFlagInsetShifted | kHoldFlagHasRoof | kHoldFlagHighShade;

// Bounded route-cost caps (seconds) so A* pop caps on huge maps (e.g. mp_derail) stay healthy.
constexpr double kMaxAreaPenaltyS = 2.5;
constexpr double kMaxPortalPenaltyS = 0.6;
constexpr double kDefaultAreaPenaltyS = 1.25;
constexpr double kDefaultPortalPenaltyS = 0.35;
constexpr std::int32_t kRouteThreatTtlMs = 2500;

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct SkyDirBin {
    std::uint8_t az = 0u;       // 0..23 (15 deg CCW from +X East)
    std::uint8_t el = 0u;       // 0..5  ([0,15), [15,30), ..., [75,90))
    bool is_zenith = false;     // elev >= 85 deg -> checks roof flag
};

struct PortalShade {
    bool valid = false;
    bool left_shaded = false;
    bool right_shaded = false;
};

#pragma pack(push, 1)
struct Bsk1HeaderDisk {
    char          magic[4];            // 0..3     "BSK1"
    std::uint32_t version;             // 4..7     1
    std::uint32_t flags;               // 8..11    0
    std::uint32_t payload_fnv1a;       // 12..15   FNV-1a of payload
    std::uint8_t  bna_bake_sha256[32]; // 16..47   paired .bna SHA-256
    char          mapname[32];         // 48..79   ASCII NUL-padded
    std::uint32_t bna_area_count;      // 80..83
    std::uint32_t bna_portal_count;    // 84..87
    std::uint32_t btz_zone_count;      // 88..91
    std::uint32_t btz_header_fnv;      // 92..95
    std::uint32_t btz_payload_fnv;     // 96..99
    std::uint32_t btc1_payload_fnv;    // 100..103
    std::uint32_t btc1_low_count;      // 104..107
    std::uint32_t btc1_off_count;      // 108..111
    std::uint32_t btc1_vantage_count;  // 112..115
    std::uint32_t dome_count;          // 116..119
    std::uint32_t hold_count;          // 120..123
    std::uint32_t az_bins;             // 124..127 (24)
    std::uint32_t el_bins;             // 128..131 (6)
    std::uint32_t fault_ray_count;     // 132..135
    std::uint8_t  reserved[24];        // 136..159 (all 0)
};

struct Bsk1DomeDisk {
    std::uint8_t  solid_shaded[18];    // 0..17
    std::uint8_t  clear_sight[18];     // 18..35
    std::uint16_t flags;               // 36..37
    std::uint8_t  solid_shade_pct;     // 38
    std::uint8_t  clear_sight_pct;     // 39
};

struct Bsk1PortalDisk {
    std::uint16_t left_dome_idx;       // 0..1
    std::uint16_t right_dome_idx;      // 2..3
};

struct Bsk1HoldDisk {
    float         pos[3];              // 0..11
    std::uint16_t zone_id;             // 12..13
    std::uint16_t dome_idx;            // 14..15
    std::uint16_t source_idx;          // 16..17
    std::uint8_t  source_kind;         // 18
    std::uint8_t  hold_flags;          // 19
    std::uint16_t inset_dist_q;        // 20..21 (0.25 u units)
    std::uint16_t reserved;            // 22..23 (0)
};
#pragma pack(pop)

static_assert(sizeof(Bsk1HeaderDisk) == kBsk1HeaderSize, "Bsk1HeaderDisk size mismatch");
static_assert(sizeof(Bsk1DomeDisk) == kBsk1DomeSize, "Bsk1DomeDisk size mismatch");
static_assert(sizeof(Bsk1PortalDisk) == kBsk1PortalSize, "Bsk1PortalDisk size mismatch");
static_assert(sizeof(Bsk1HoldDisk) == kBsk1HoldSize, "Bsk1HoldDisk size mismatch");
static_assert(offsetof(Bsk1HeaderDisk, bna_area_count) == 80u, "bna_area_count offset mismatch");
static_assert(offsetof(Bsk1HeaderDisk, btc1_payload_fnv) == 100u, "btc1_payload_fnv offset mismatch");
static_assert(offsetof(Bsk1HeaderDisk, dome_count) == 116u, "dome_count offset mismatch");
static_assert(offsetof(Bsk1HeaderDisk, reserved) == 136u, "reserved offset mismatch");

struct HoldSpot {
    Vec3f pos{};
    std::uint16_t zone_id = 0u;
    std::uint16_t dome_idx = 0u;
    std::uint16_t source_idx = 0u;
    std::uint8_t source_kind = 0u;
    std::uint8_t hold_flags = 0u;
    float inset_dist_u = 0.0f;
};

struct Span {
    std::uint32_t begin = 0u;
    std::uint32_t count = 0u;
};

struct HoldSlice {
    const HoldSpot* data = nullptr;
    std::size_t count = 0u;

    bool empty() const noexcept { return count == 0u; }
    const HoldSpot* begin() const noexcept { return data; }
    const HoldSpot* end() const noexcept { return data + count; }
    const HoldSpot& operator[](std::size_t i) const noexcept { return data[i]; }
};

enum class LoadError : std::uint8_t {
    kOk = 0,
    kIoFailed = 1,
    kTooSmall = 2,
    kBadMagic = 3,
    kBadVersion = 4,
    kNonZeroReserved = 5,
    kBadBins = 6,
    kBadCounts = 7,
    kSizeMismatch = 8,
    kBadMapname = 9,
    kMapMismatch = 10,
    kBnaShaMismatch = 11,
    kAreaCountMismatch = 12,
    kPortalCountMismatch = 13,
    kZoneCountMismatch = 14,
    kBtzFnvMismatch = 15,
    kBtc1Mismatch = 16,
    kPayloadFnvMismatch = 17,
    kBadRecord = 18,
};

struct ExpectedBinding {
    bool check_mapname = false;
    std::string mapname{};
    bool check_bna_sha = false;
    std::array<std::uint8_t, 32> bna_bake_sha256{};
    bool check_area_count = false;
    std::uint32_t bna_area_count = 0u;
    bool check_portal_count = false;
    std::uint32_t bna_portal_count = 0u;
    bool check_zone_count = false;
    std::uint32_t btz_zone_count = 0u;
    bool check_btz_fnv = false;
    std::uint32_t btz_header_fnv = 0u;
    std::uint32_t btz_payload_fnv = 0u;
    bool check_btc1_bind = false;
    std::uint32_t btc1_payload_fnv = 0u;
    std::uint32_t btc1_low_count = 0u;
    std::uint32_t btc1_off_count = 0u;
    std::uint32_t btc1_vantage_count = 0u;
};

inline std::uint32_t fnv1a_32(const std::uint8_t* data, std::size_t len) noexcept {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0u; i < len; ++i) {
        h ^= static_cast<std::uint32_t>(data[i]);
        h *= 0x01000193u;
    }
    return h;
}

// Quantize a spot -> aircraft vector into (az in 0..23, el in 0..5, is_zenith).
// Matches tools/navbake/bake_sky.py::dir_to_az_el bit-for-bit without slow x86 CRT hypot/atan2.
inline SkyDirBin dir_to_az_el(double dx, double dy, double dz) noexcept {
    const double d2_sq = dx * dx + dy * dy;
    if (!(d2_sq >= 1e-8)) {
        return SkyDirBin{0u, static_cast<std::uint8_t>(kElBins - 1u), dz >= 0.0};
    }
    const double d2d = std::sqrt(d2_sq);
    constexpr double kTan15 = 0.26794919243112270647;
    constexpr double kTan30 = 0.57735026918962576451;
    constexpr double kTan60 = 1.73205080756887729353;
    constexpr double kTan75 = 3.73205080756887729353;
    constexpr double kTan85 = 11.4300523027613430672;
    std::uint8_t el = 0u;
    bool is_zenith = false;
    if (dz < d2d) {
        if (dz < d2d * kTan15) el = 0u;
        else if (dz < d2d * kTan30) el = 1u;
        else el = 2u;
    } else {
        if (dz < d2d * kTan60) el = 3u;
        else if (dz < d2d * kTan75) el = 4u;
        else {
            el = 5u;
            is_zenith = (dz >= d2d * kTan85);
        }
    }
    constexpr double kTan7_5  = 0.13165249758739585347;
    constexpr double kTan22_5 = 0.41421356237309504880;
    constexpr double kTan37_5 = 0.76732698797896034292;
    const double ax = std::fabs(dx);
    const double ay = std::fabs(dy);
    const bool dec_q = (dx < 0.0) != (dy < 0.0);
    int q = 0;
    if (!dec_q) {
        if (ay < ax) {
            if (ay < ax * kTan7_5) q = 0;
            else if (ay < ax * kTan22_5) q = 1;
            else if (ay < ax * kTan37_5) q = 2;
            else q = 3;
        } else {
            if (ax < ay * kTan7_5) q = 6;
            else if (ax < ay * kTan22_5) q = 5;
            else if (ax < ay * kTan37_5) q = 4;
            else q = 3;
        }
    } else {
        if (ay <= ax) {
            if (ay <= ax * kTan7_5) q = 0;
            else if (ay <= ax * kTan22_5) q = 1;
            else if (ay <= ax * kTan37_5) q = 2;
            else q = 3;
        } else {
            if (ax <= ay * kTan7_5) q = 6;
            else if (ax <= ay * kTan22_5) q = 5;
            else if (ax <= ay * kTan37_5) q = 4;
            else q = 3;
        }
    }
    int az = 0;
    if (dx >= 0.0) {
        az = (dy >= 0.0) ? q : ((24 - q) % 24);
    } else {
        az = (dy >= 0.0) ? (12 - q) : (12 + q);
    }
    return SkyDirBin{static_cast<std::uint8_t>(az), el, is_zenith};
}

inline SkyDirBin dir_from_points(const Vec3f& spot, const Vec3f& air_pos) noexcept {
    return dir_to_az_el(static_cast<double>(air_pos.x) - static_cast<double>(spot.x),
                        static_cast<double>(air_pos.y) - static_cast<double>(spot.y),
                        static_cast<double>(air_pos.z) - static_cast<double>(spot.z));
}

inline bool dome_bit_get(const std::uint8_t (&mask18)[kDomeMaskBytes], std::uint8_t az, std::uint8_t el) noexcept {
    if (az >= kAzBins || el >= kElBins) return false;
    const std::size_t idx = static_cast<std::size_t>(el) * kAzBins + static_cast<std::size_t>(az);
    return (mask18[idx >> 3u] & static_cast<std::uint8_t>(1u << (idx & 7u))) != 0u;
}

class Bsk1Store {
public:
    void clear() noexcept {
        loaded_ = false;
        err_ = LoadError::kOk;
        hdr_ = {};
        mapname_.clear();
        domes_.clear();
        portals_.clear();
        holds_.clear();
        area_domes_.clear();
        zone_hold_spans_.clear();
    }

    bool loaded() const noexcept { return loaded_; }
    LoadError last_error() const noexcept { return err_; }
    const Bsk1HeaderDisk& header() const noexcept { return hdr_; }
    const std::string& mapname() const noexcept { return mapname_; }
    std::uint32_t version() const noexcept { return hdr_.version; }
    std::uint32_t fault_ray_count() const noexcept { return hdr_.fault_ray_count; }

    const std::vector<Bsk1DomeDisk>& domes() const noexcept { return domes_; }
    const std::vector<Bsk1PortalDisk>& portals() const noexcept { return portals_; }
    const std::vector<HoldSpot>& holds() const noexcept { return holds_; }
    const std::vector<std::uint16_t>& area_domes() const noexcept { return area_domes_; }

    bool load_file(const std::string& path, const ExpectedBinding& expect = {}) {
        clear();
        std::ifstream ifs(path, std::ios::binary | std::ios::ate);
        if (!ifs) {
            err_ = LoadError::kIoFailed;
            return false;
        }
        const std::streamoff sz = ifs.tellg();
        if (sz < 0) {
            err_ = LoadError::kIoFailed;
            return false;
        }
        if (static_cast<std::size_t>(sz) < kBsk1HeaderSize) {
            err_ = LoadError::kTooSmall;
            return false;
        }
        std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
        ifs.seekg(0, std::ios::beg);
        if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
            err_ = LoadError::kIoFailed;
            return false;
        }
        return load_bytes(buf.data(), buf.size(), expect);
    }

    bool load_bytes(const std::uint8_t* data, std::size_t len, const ExpectedBinding& expect = {}) {
        clear();
        if (!data || len < kBsk1HeaderSize) {
            err_ = LoadError::kTooSmall;
            return false;
        }
        Bsk1HeaderDisk h{};
        std::memcpy(&h, data, kBsk1HeaderSize);

#ifndef BSK1_MUTANT_SKIP_MAGIC
        if (std::memcmp(h.magic, "BSK1", 4u) != 0) {
            err_ = LoadError::kBadMagic;
            return false;
        }
#endif
        if (h.version != kBsk1Version) {
            err_ = LoadError::kBadVersion;
            return false;
        }
        if (h.flags != 0u) {
            err_ = LoadError::kNonZeroReserved;
            return false;
        }
        for (std::uint8_t b : h.reserved) {
            if (b != 0u) {
                err_ = LoadError::kNonZeroReserved;
                return false;
            }
        }
        if (h.az_bins != kAzBins || h.el_bins != kElBins) {
            err_ = LoadError::kBadBins;
            return false;
        }
        if (h.dome_count == 0u || h.dome_count > kMaxDomes) {
            err_ = LoadError::kBadCounts;
            return false;
        }

        // Exact file size check (overflow-safe uint64_t).
        const std::uint64_t want_sz =
            static_cast<std::uint64_t>(kBsk1HeaderSize) +
            static_cast<std::uint64_t>(h.dome_count) * kBsk1DomeSize +
            static_cast<std::uint64_t>(h.bna_portal_count) * kBsk1PortalSize +
            static_cast<std::uint64_t>(h.hold_count) * kBsk1HoldSize +
            static_cast<std::uint64_t>(h.bna_area_count) * kBsk1AreaSize;
        if (want_sz != static_cast<std::uint64_t>(len)) {
            err_ = LoadError::kSizeMismatch;
            return false;
        }

        // Validate mapname (ASCII printable, NUL-terminated, non-empty, all NUL after first NUL).
        std::size_t name_len = 0u;
        while (name_len < 32u && h.mapname[name_len] != '\0') {
            const unsigned char ch = static_cast<unsigned char>(h.mapname[name_len]);
            if (ch < 32u || ch > 126u) {
                err_ = LoadError::kBadMapname;
                return false;
            }
            ++name_len;
        }
        if (name_len == 0u || name_len == 32u) {
            err_ = LoadError::kBadMapname;
            return false;
        }
        for (std::size_t k = name_len; k < 32u; ++k) {
            if (h.mapname[k] != '\0') {
                err_ = LoadError::kBadMapname;
                return false;
            }
        }
        const std::string parsed_map(h.mapname, name_len);

        if (expect.check_mapname && parsed_map != expect.mapname) {
            err_ = LoadError::kMapMismatch;
            return false;
        }
#ifndef BSK1_MUTANT_SKIP_BNA_SHA
        if (expect.check_bna_sha &&
            std::memcmp(h.bna_bake_sha256, expect.bna_bake_sha256.data(), 32u) != 0) {
            err_ = LoadError::kBnaShaMismatch;
            return false;
        }
#endif
        if (expect.check_area_count && h.bna_area_count != expect.bna_area_count) {
            err_ = LoadError::kAreaCountMismatch;
            return false;
        }
        if (expect.check_portal_count && h.bna_portal_count != expect.bna_portal_count) {
            err_ = LoadError::kPortalCountMismatch;
            return false;
        }
        if (expect.check_zone_count && h.btz_zone_count != expect.btz_zone_count) {
            err_ = LoadError::kZoneCountMismatch;
            return false;
        }
#ifndef BSK1_MUTANT_SKIP_BTZ_FNV
        if (expect.check_btz_fnv &&
            (h.btz_header_fnv != expect.btz_header_fnv || h.btz_payload_fnv != expect.btz_payload_fnv)) {
            err_ = LoadError::kBtzFnvMismatch;
            return false;
        }
#endif
#ifndef BSK1_MUTANT_SKIP_BTC1_BIND
        if (expect.check_btc1_bind &&
            (h.btc1_payload_fnv != expect.btc1_payload_fnv ||
             h.btc1_low_count != expect.btc1_low_count ||
             h.btc1_off_count != expect.btc1_off_count ||
             h.btc1_vantage_count != expect.btc1_vantage_count)) {
            err_ = LoadError::kBtc1Mismatch;
            return false;
        }
#endif

        const std::uint8_t* payload = data + kBsk1HeaderSize;
        const std::size_t payload_len = len - kBsk1HeaderSize;
#ifndef BSK1_MUTANT_SKIP_FNV
        if (fnv1a_32(payload, payload_len) != h.payload_fnv1a) {
            err_ = LoadError::kPayloadFnvMismatch;
            return false;
        }
#else
        (void)payload_len;
#endif

        std::size_t off = 0u;

        // Section 1: Unique Sky Domes (40 B each).
        std::vector<Bsk1DomeDisk> domes(h.dome_count);
        for (std::uint32_t i = 0u; i < h.dome_count; ++i) {
            Bsk1DomeDisk dm{};
            std::memcpy(&dm, payload + off, kBsk1DomeSize);
            off += kBsk1DomeSize;
            if ((dm.flags & ~kDomeValidFlags) != 0u) {
                err_ = LoadError::kBadRecord;
                return false;
            }
            domes[i] = dm;
        }

        // Section 2: Portal Corner Sky Indices (4 B each).
        std::vector<Bsk1PortalDisk> portals(h.bna_portal_count);
        for (std::uint32_t i = 0u; i < h.bna_portal_count; ++i) {
            Bsk1PortalDisk pd{};
            std::memcpy(&pd, payload + off, kBsk1PortalSize);
            off += kBsk1PortalSize;
#ifndef BSK1_MUTANT_ACCEPT_BAD_DOME_IDX
            if (pd.left_dome_idx >= h.dome_count || pd.right_dome_idx >= h.dome_count) {
                err_ = LoadError::kBadRecord;
                return false;
            }
#endif
            portals[i] = pd;
        }

        // Section 3: Curated .btc1 v2 Tactical Hold Spots (24 B each, sorted ascending by zone_id).
        std::vector<HoldSpot> holds;
        holds.reserve(h.hold_count);
        std::vector<Span> zone_spans(h.btz_zone_count);
        std::uint32_t prev_zone = 0u;
        bool has_prev_zone = false;
        for (std::uint32_t i = 0u; i < h.hold_count; ++i) {
            Bsk1HoldDisk hd{};
            std::memcpy(&hd, payload + off, kBsk1HoldSize);
            off += kBsk1HoldSize;
            if (!std::isfinite(hd.pos[0]) || !std::isfinite(hd.pos[1]) || !std::isfinite(hd.pos[2])) {
                err_ = LoadError::kBadRecord;
                return false;
            }
            if (hd.zone_id >= h.btz_zone_count) {
                err_ = LoadError::kBadRecord;
                return false;
            }
#ifndef BSK1_MUTANT_ACCEPT_BAD_DOME_IDX
            if (hd.dome_idx >= h.dome_count) {
                err_ = LoadError::kBadRecord;
                return false;
            }
#endif
            if (hd.reserved != 0u || (hd.hold_flags & ~kHoldValidFlags) != 0u) {
                err_ = LoadError::kBadRecord;
                return false;
            }
            if (hd.source_kind == kHoldSrcLowCover) {
                if (hd.source_idx >= h.btc1_low_count) { err_ = LoadError::kBadRecord; return false; }
            } else if (hd.source_kind == kHoldSrcOffAngle) {
                if (hd.source_idx >= h.btc1_off_count) { err_ = LoadError::kBadRecord; return false; }
            } else if (hd.source_kind == kHoldSrcVantage) {
                if (hd.source_idx >= h.btc1_vantage_count) { err_ = LoadError::kBadRecord; return false; }
            } else {
                err_ = LoadError::kBadRecord;
                return false;
            }
            if (has_prev_zone && static_cast<std::uint32_t>(hd.zone_id) < prev_zone) {
                err_ = LoadError::kBadRecord;
                return false;
            }
            const std::uint32_t zid = hd.zone_id;
            if (zone_spans[zid].count == 0u) {
                zone_spans[zid].begin = i;
            }
            zone_spans[zid].count += 1u;
            prev_zone = zid;
            has_prev_zone = true;

            HoldSpot hs{};
            hs.pos = Vec3f{hd.pos[0], hd.pos[1], hd.pos[2]};
            hs.zone_id = hd.zone_id;
            hs.dome_idx = hd.dome_idx;
            hs.source_idx = hd.source_idx;
            hs.source_kind = hd.source_kind;
            hs.hold_flags = hd.hold_flags;
            hs.inset_dist_u = static_cast<float>(hd.inset_dist_q) * 0.25f;
            holds.push_back(hs);
        }

        // Section 4: Navmesh Area Sky Indices (2 B each).
        std::vector<std::uint16_t> area_domes(h.bna_area_count);
        for (std::uint32_t i = 0u; i < h.bna_area_count; ++i) {
            std::uint16_t ad = 0u;
            std::memcpy(&ad, payload + off, kBsk1AreaSize);
            off += kBsk1AreaSize;
#ifndef BSK1_MUTANT_ACCEPT_BAD_DOME_IDX
            if (ad >= h.dome_count) {
                err_ = LoadError::kBadRecord;
                return false;
            }
#endif
            area_domes[i] = ad;
        }

        hdr_ = h;
        mapname_ = parsed_map;
        domes_ = std::move(domes);
        portals_ = std::move(portals);
        holds_ = std::move(holds);
        area_domes_ = std::move(area_domes);
        zone_hold_spans_ = std::move(zone_spans);
        loaded_ = true;
        err_ = LoadError::kOk;
        return true;
    }

    // ---- O(1) Dome Queries -------------------------------------------------

    bool dome_solid_shaded(std::uint16_t dome_idx, SkyDirBin bin) const noexcept {
        if (!loaded_ || dome_idx >= domes_.size()) return false;
        const Bsk1DomeDisk& d = domes_[dome_idx];
#ifdef BSK1_MUTANT_CONFLATES_LEAF_WITH_SOLID
        // Broken copy: reads clear_sight (foliage-blocked) instead of pure physical solid_shaded!
        if (bin.is_zenith) return (d.flags & kDomeFlagRoofClearSight) == 0u;
        return !dome_bit_get(d.clear_sight, bin.az, bin.el);
#else
#ifndef BSK1_MUTANT_ZENITH_IGNORES_ROOF
        if (bin.is_zenith) return (d.flags & kDomeFlagRoof) != 0u;
#endif
        return dome_bit_get(d.solid_shaded, bin.az, bin.el);
#endif
    }

    bool dome_clear_sight(std::uint16_t dome_idx, SkyDirBin bin) const noexcept {
        if (!loaded_ || dome_idx >= domes_.size()) return false;
        const Bsk1DomeDisk& d = domes_[dome_idx];
#ifndef BSK1_MUTANT_ZENITH_IGNORES_ROOF
        if (bin.is_zenith) return (d.flags & kDomeFlagRoofClearSight) != 0u;
#endif
        return dome_bit_get(d.clear_sight, bin.az, bin.el);
    }

    bool dome_has_roof(std::uint16_t dome_idx) const noexcept {
        if (!loaded_ || dome_idx >= domes_.size()) return false;
        return (domes_[dome_idx].flags & kDomeFlagRoof) != 0u;
    }

    std::uint8_t dome_solid_shade_pct(std::uint16_t dome_idx) const noexcept {
        if (!loaded_ || dome_idx >= domes_.size()) return 0u;
        return domes_[dome_idx].solid_shade_pct;
    }

    std::uint8_t dome_clear_sight_pct(std::uint16_t dome_idx) const noexcept {
        if (!loaded_ || dome_idx >= domes_.size()) return 0u;
        return domes_[dome_idx].clear_sight_pct;
    }

    // ---- O(1) Area Queries -------------------------------------------------

    bool area_dome_idx(std::uint32_t area_id, std::uint16_t& out) const noexcept {
        if (!loaded_ || area_id >= area_domes_.size()) return false;
        out = area_domes_[area_id];
        return true;
    }

    bool is_area_solid_shaded(std::uint32_t area_id, SkyDirBin bin) const noexcept {
        if (!loaded_ || area_id >= area_domes_.size()) return false;
        return dome_solid_shaded(area_domes_[area_id], bin);
    }

    bool is_area_solid_shaded(std::uint32_t area_id, double dx, double dy, double dz) const noexcept {
        return is_area_solid_shaded(area_id, dir_to_az_el(dx, dy, dz));
    }

    bool is_area_clear_sight(std::uint32_t area_id, SkyDirBin bin) const noexcept {
        if (!loaded_ || area_id >= area_domes_.size()) return false;
        return dome_clear_sight(area_domes_[area_id], bin);
    }

    bool is_area_clear_sight(std::uint32_t area_id, double dx, double dy, double dz) const noexcept {
        return is_area_clear_sight(area_id, dir_to_az_el(dx, dy, dz));
    }

    bool is_area_roofed(std::uint32_t area_id) const noexcept {
        if (!loaded_ || area_id >= area_domes_.size()) return false;
        return dome_has_roof(area_domes_[area_id]);
    }

    std::uint8_t area_solid_shade_pct(std::uint32_t area_id) const noexcept {
        if (!loaded_ || area_id >= area_domes_.size()) return 0u;
        return dome_solid_shade_pct(area_domes_[area_id]);
    }

    std::uint8_t area_clear_sight_pct(std::uint32_t area_id) const noexcept {
        if (!loaded_ || area_id >= area_domes_.size()) return 0u;
        return dome_clear_sight_pct(area_domes_[area_id]);
    }

    // ---- O(1) Portal Corner Queries ----------------------------------------

    bool portal_is_asymmetric(std::uint32_t portal_id) const noexcept {
        if (!loaded_ || portal_id >= portals_.size()) return false;
        const Bsk1PortalDisk& p = portals_[portal_id];
        return p.left_dome_idx != p.right_dome_idx;
    }

    PortalShade portal_side_shaded(std::uint32_t portal_id, SkyDirBin bin) const noexcept {
        PortalShade out{};
        if (!loaded_ || portal_id >= portals_.size()) return out;
        const Bsk1PortalDisk& p = portals_[portal_id];
        out.valid = true;
        out.left_shaded = dome_solid_shaded(p.left_dome_idx, bin);
        out.right_shaded = (p.right_dome_idx == p.left_dome_idx)
                               ? out.left_shaded
                               : dome_solid_shaded(p.right_dome_idx, bin);
        return out;
    }

    PortalShade portal_side_shaded(std::uint32_t portal_id, double dx, double dy, double dz) const noexcept {
        return portal_side_shaded(portal_id, dir_to_az_el(dx, dy, dz));
    }

    bool portal_corner_shaded(std::uint32_t portal_id, bool left_side, SkyDirBin bin) const noexcept {
        if (!loaded_ || portal_id >= portals_.size()) return false;
        const Bsk1PortalDisk& p = portals_[portal_id];
        return dome_solid_shaded(left_side ? p.left_dome_idx : p.right_dome_idx, bin);
    }

    // ---- O(1) Curated .btc1 Hold Spot Queries ------------------------------

    HoldSlice zone_holds(std::uint32_t zone_id) const noexcept {
        if (!loaded_ || zone_id >= zone_hold_spans_.size()) return {};
        const Span& sp = zone_hold_spans_[zone_id];
        if (sp.count == 0u || sp.begin + sp.count > holds_.size()) return {};
        return HoldSlice{holds_.data() + sp.begin, sp.count};
    }

    bool hold_solid_shaded(const HoldSpot& h, SkyDirBin bin) const noexcept {
        return dome_solid_shaded(h.dome_idx, bin);
    }

    bool hold_clear_sight(const HoldSpot& h, SkyDirBin bin) const noexcept {
        return dome_clear_sight(h.dome_idx, bin);
    }

    bool hold_has_roof(const HoldSpot& h) const noexcept {
        return dome_has_roof(h.dome_idx);
    }

    // Checks clear 60u eye sight (including foliage blocking!) across the [arrival, arrival + lock]
    // window for anti-air rocket/gun firing spot selection.
    bool hold_clear_sight_window(const HoldSpot& h, const Vec3f& air_at_arrival,
                                 const Vec3f& air_at_lock) const noexcept {
        if (!loaded_) return false;
        const SkyDirBin b0 = dir_from_points(h.pos, air_at_arrival);
        if (!dome_clear_sight(h.dome_idx, b0)) return false;
        const SkyDirBin b1 = dir_from_points(h.pos, air_at_lock);
        if (!dome_clear_sight(h.dome_idx, b1)) return false;
        const Vec3f mid{
            0.5f * (air_at_arrival.x + air_at_lock.x),
            0.5f * (air_at_arrival.y + air_at_lock.y),
            0.5f * (air_at_arrival.z + air_at_lock.z),
        };
        return dome_clear_sight(h.dome_idx, dir_from_points(h.pos, mid));
    }

private:
    bool loaded_ = false;
    LoadError err_ = LoadError::kOk;
    Bsk1HeaderDisk hdr_{};
    std::string mapname_{};
    std::vector<Bsk1DomeDisk> domes_{};
    std::vector<Bsk1PortalDisk> portals_{};
    std::vector<HoldSpot> holds_{};
    std::vector<std::uint16_t> area_domes_{};
    std::vector<Span> zone_hold_spans_{};
};

// ---- Route Shade Cost & PortalExtra Composer (behind bots_sky_shadow=0) ----

struct RouteThreat {
    bool active = false;
    Vec3f air_pos{};                          // Active threatening aircraft position
    double sunlit_area_s = kDefaultAreaPenaltyS;
    double sunlit_portal_s = kDefaultPortalPenaltyS;
};

// Fast O(1) representative floor point for a navmesh area.
inline Vec3f area_rep_point(const botnav::poly::Planner& poly, std::uint32_t area_id) noexcept {
    if (area_id >= poly.f.areas.size()) return Vec3f{};
    const botnav::poly::Area& a = poly.f.areas[area_id];
    if (a.rep < poly.f.cells.size()) {
        const botnav::poly::V3 rp = poly.cell_point(a.rep);
        return Vec3f{static_cast<float>(rp.x), static_cast<float>(rp.y), static_cast<float>(rp.z)};
    }
    if (a.nv > 0u && a.first < poly.f.vx.size() && a.first < poly.f.vy.size()) {
        const double x = poly.f.vx[a.first];
        const double y = poly.f.vy[a.first];
        const double z = static_cast<double>(a.pa) * x + static_cast<double>(a.pb) * y + static_cast<double>(a.pc);
        return Vec3f{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
    }
    return Vec3f{};
}

// Bounded sunlit-area extra cost (seconds) for A* route_extra when an enemy aircraft threatens
// this bot. Returns 0.0 when OFF, no active threat, .bsk1 not loaded, start/goal area, or shaded.
inline double sky_area_extra_s(const Bsk1Store& bsk, bool enabled, const RouteThreat& threat,
                               std::uint32_t area_id, const Vec3f& area_center,
                               std::uint32_t from_area, std::uint32_t goal_area) noexcept {
#ifndef BSK1_MUTANT_OFF_STILL_CHARGES
    if (!enabled) return 0.0;
#else
    (void)enabled;
#endif
    if (!threat.active || !bsk.loaded() || !(threat.sunlit_area_s > 0.0)) return 0.0;
    if (area_id == from_area || area_id == goal_area) return 0.0;
    const SkyDirBin bin = dir_from_points(area_center, threat.air_pos);
    if (bsk.is_area_solid_shaded(area_id, bin)) return 0.0;
    const double pen = std::clamp(threat.sunlit_area_s, 0.0, kMaxAreaPenaltyS);
    return std::isfinite(pen) ? pen : 0.0;
}

// Additive PortalExtra composer: pulls path corners onto the building-shaded curb of wide
// streets while preserving any base PortalExtra (e.g. bots_tact_corners + walk_stall_avoid).
// Fast-skips symmetric portals (left_dome_idx == right_dome_idx) in O(1) with 0 atan2.
struct SkyPortalCtx {
    botnav::poly::Planner::PortalExtra base{};
    const Bsk1Store* bsk = nullptr;
    RouteThreat threat{};
    bool enabled = false;
};

inline double sky_portal_extra_fn(std::uint32_t portal_idx, const botnav::poly::V3& node_pt,
                                  bool left_side, void* user) noexcept {
    const auto* c = static_cast<const SkyPortalCtx*>(user);
    if (!c) return 0.0;
    double total = 0.0;
    if (c->base.fn) {
        const double bx = c->base.fn(portal_idx, node_pt, left_side, c->base.user);
        if (bx > 0.0 && std::isfinite(bx)) total += bx;
    }
#ifndef BSK1_MUTANT_OFF_STILL_CHARGES
    if (!c->enabled) return total;
#endif
    if (!c->threat.active || !c->bsk || !c->bsk->loaded() || !(c->threat.sunlit_portal_s > 0.0)) {
        return total;
    }
#ifdef BSK1_MUTANT_PORTAL_IGNORES_SHADE
    (void)portal_idx;
    (void)node_pt;
    (void)left_side;
    return total;
#else
    if (!c->bsk->portal_is_asymmetric(portal_idx)) return total;
    const SkyDirBin bin = dir_to_az_el(
        static_cast<double>(c->threat.air_pos.x) - node_pt.x,
        static_cast<double>(c->threat.air_pos.y) - node_pt.y,
        static_cast<double>(c->threat.air_pos.z) - node_pt.z);
    const PortalShade ps = c->bsk->portal_side_shaded(portal_idx, bin);
    if (!ps.valid) return total;
    const bool this_shaded = left_side ? ps.left_shaded : ps.right_shaded;
    const bool other_shaded = left_side ? ps.right_shaded : ps.left_shaded;
    if (!this_shaded && other_shaded) {
        const double pen = std::clamp(c->threat.sunlit_portal_s, 0.0, kMaxPortalPenaltyS);
        if (std::isfinite(pen) && pen > 0.0) total += pen;
    }
    return total;
#endif
}

inline botnav::poly::Planner::PortalExtra make_sky_portal_extra(SkyPortalCtx& ctx) noexcept {
    botnav::poly::Planner::PortalExtra pe{};
    pe.fn = &sky_portal_extra_fn;
    pe.user = &ctx;
    return pe;
}

// Per-bot short-TTL active aircraft threat slot for route planning (populated by brain glue
// when an active known enemy aircraft threatens this bot; 0-cost when empty).
class BotRouteThreatTable {
public:
    void clear_all() noexcept {
        for (Slot& s : slots_) s = Slot{};
    }

    void clear_bot(int bot_ent) noexcept {
        if (bot_ent >= 0 && bot_ent < kMaxBots) {
            slots_[static_cast<std::size_t>(bot_ent)] = Slot{};
        }
    }

    void set(int bot_ent, const RouteThreat& threat, std::int32_t now_ms,
             std::int32_t ttl_ms = kRouteThreatTtlMs) noexcept {
        if (bot_ent < 0 || bot_ent >= kMaxBots) return;
        Slot& s = slots_[static_cast<std::size_t>(bot_ent)];
        if (!threat.active || !std::isfinite(threat.air_pos.x) ||
            !std::isfinite(threat.air_pos.y) || !std::isfinite(threat.air_pos.z)) {
            s = Slot{};
            return;
        }
        s.threat = threat;
        s.until_ms = now_ms + (ttl_ms > 0 ? ttl_ms : kRouteThreatTtlMs);
    }

    bool active_for(int bot_ent, std::int32_t now_ms, RouteThreat& out) const noexcept {
        out = RouteThreat{};
        if (bot_ent < 0 || bot_ent >= kMaxBots) return false;
        const Slot& s = slots_[static_cast<std::size_t>(bot_ent)];
        if (!s.threat.active || now_ms >= s.until_ms) return false;
        out = s.threat;
        return true;
    }

private:
    struct Slot {
        RouteThreat threat{};
        std::int32_t until_ms = -1;
    };
    std::array<Slot, kMaxBots> slots_{};
};

}  // namespace botskyshadow
