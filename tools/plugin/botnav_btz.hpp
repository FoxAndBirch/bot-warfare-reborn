// botnav_btz.hpp -- Coarse Tactical Zone Graph (BTZ1 v1) read-only C++ loader.
//
// Wire format matches tools/navbake/btz.py.
//
// Invariants enforced fail-closed:
//   - Little-endian structs with zero implicit padding (Header 140 B, Zone 100 B, Exit 48 B, OBB 64 B).
//   - MAX_ZONES = 255 (valid zone IDs 0..254; NO_ZONE = 0xFF never collides).
//   - FNV-1a 32-bit verified over header[0..136], payload[140..EOF], and folded visual_obbs[O].
//   - Explicit 0x00 check on every 4-byte section padding byte.
//   - Optional fail-closed BNA1 v4 binding (mapname, bake_sha256[32], area_count, areas_fnv).
//   - Construction invariant clear_frac[i] <= threat_vis[i] enforced on every cell.
//   - Contiguous sorted exits[E] matching zones[z].exit_start / exit_count and exact area_count cross-check.
//   - Exact BVO1 OBB geometry & slab ray test parity with botnav_eyes.hpp (kind=0 NO inside-skip).

#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace botnav::btz {

constexpr std::uint32_t kVersion = 1u;
constexpr std::uint32_t kMaxZones = 255u;         // valid zone IDs: 0..254
constexpr std::uint8_t  kNoZone = 0xFFu;          // sentinel for unassigned / unreachable area
constexpr std::uint32_t kMaxObbs = 1536u;
constexpr std::uint16_t kWalkUnreachable = 0xFFFFu;

constexpr std::uint32_t kHeaderFlagHasBvo1Folded = 0x01u;
constexpr std::uint32_t kHeaderFlagHasHazardAabbs = 0x02u;
constexpr std::uint32_t kValidHeaderFlags = kHeaderFlagHasBvo1Folded | kHeaderFlagHasHazardAabbs;

constexpr std::uint32_t kMaxHazardAabbs = 64u;
constexpr std::uint32_t kHazardFlagLethal = 0x01000000u;
constexpr std::uint32_t kHazardFlagRadiation = 0x02000000u;
constexpr std::uint32_t kHazardFlagMinefield = 0x04000000u;
constexpr std::uint32_t kHazardReservedMask = 0xF8000000u;

constexpr std::uint8_t kZoneFlagHasRoof = 0x01u;
constexpr std::uint8_t kZoneFlagElevatedDeck = 0x02u;
constexpr std::uint8_t kZoneFlagHasOverlook = 0x04u;
constexpr std::uint8_t kValidZoneFlags =
    static_cast<std::uint8_t>(kZoneFlagHasRoof | kZoneFlagElevatedDeck | kZoneFlagHasOverlook);

// Exact BNA1 LINK4.kind numbering (tools/navbake/poly/areafile.py:17)
constexpr std::uint8_t kLinkWalk = 0u;
constexpr std::uint8_t kLinkDrop = 1u;
constexpr std::uint8_t kLinkPane = 2u;
constexpr std::uint8_t kLinkMantle = 3u;
constexpr std::uint8_t kLinkLadder = 4u;
constexpr std::uint8_t kLinkCatch = 5u;
constexpr std::uint8_t kLinkJump = 6u;
constexpr std::uint8_t kLinkRunJump = 7u;
constexpr std::uint8_t kLinkRunOff = 8u;
constexpr std::uint8_t kMaxLinkKind = kLinkRunOff;

constexpr std::uint8_t kExitFlagOneWay = 0x01u;
constexpr std::uint8_t kExitFlagChoke = 0x02u;
constexpr std::uint8_t kExitFlagRoofCut = 0x04u;
constexpr std::uint8_t kExitFlagVoronoiCut = 0x08u;
constexpr std::uint8_t kExitFlagVisCut = 0x10u;
constexpr std::uint8_t kValidExitFlags = static_cast<std::uint8_t>(
    kExitFlagOneWay | kExitFlagChoke | kExitFlagRoofCut | kExitFlagVoronoiCut | kExitFlagVisCut);

// Folded BVO1 OBB constants (exact parity with tools/plugin/botnav_eyes.hpp)
constexpr std::uint8_t  kObbOpaqueBlinds = 0u;
constexpr std::uint8_t  kObbDenseHedge = 1u;
constexpr std::uint8_t  kObbSemiOpaqueFoliage = 2u;
constexpr std::uint32_t kObbFlagIsSmodel = 0x100u;

enum class ObbRayResult : std::uint8_t {
    Clear = 0,
    Degraded = 1,
    Blocked = 2,
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct BtzHeaderDisk {
    char          magic[4];
    std::uint32_t version;
    char          mapname[64];
    std::uint8_t  bna_bake_sha256[32];
    std::uint32_t bna_area_count;
    std::uint32_t bna_areas_fnv;
    std::uint32_t zone_count;
    std::uint32_t exit_count;
    std::uint32_t obb_count;
    std::uint32_t flags;
    std::uint32_t bvo1_payload_fnv;
    std::uint32_t payload_fnv;
    std::uint32_t header_fnv;
};
static_assert(sizeof(BtzHeaderDisk) == 140, "BTZ1 header must be 140 B");
static_assert(offsetof(BtzHeaderDisk, header_fnv) == 136, "header_fnv must sit at offset 136");

struct BtzZoneDisk {
    std::uint16_t area_count;
    std::uint16_t exit_start;
    std::uint16_t exit_count;
    std::uint8_t  flags;
    std::uint8_t  cover_count;
    float         walkable_area;
    float         sky_exposure;
    float         chokiness;
    float         elevation_advantage;
    float         openness;
    float         center[3];
    float         overlook[3];
    float         cover_pos[2][3];
    float         bounds_min[3];
    float         bounds_max[3];
};
static_assert(sizeof(BtzZoneDisk) == 100, "BtzZoneDisk must be 100 B");

struct BtzExitDisk {
    std::uint8_t  from_zone;
    std::uint8_t  to_zone;
    std::uint8_t  link_kind;
    std::uint8_t  flags;
    float         center[3];
    float         p0[3];
    float         p1[3];
    float         width_u;
    std::uint16_t travel_ds;
    std::uint16_t reserved;
};
static_assert(sizeof(BtzExitDisk) == 48, "BtzExitDisk must be 48 B");

struct BtzVisualObbDisk {
    float         center[3];
    float         axis0[3];
    float         axis1[3];
    float         axis2[3];
    float         half[3];
    std::uint32_t kind_flags;
};
static_assert(sizeof(BtzVisualObbDisk) == 64, "BtzVisualObbDisk must be 64 B");

struct BtzVisualObb {
    Vec3f         center{};
    Vec3f         axis[3]{};
    Vec3f         half{};
    float         bound_radius = 0.0f;
    std::uint32_t kind_flags = 0u;
    std::uint8_t  kind = 0u;
    bool          is_smodel = false;
};

struct BtzHazardAabbDisk {
    float         mins[3];
    float         maxs[3];
    std::uint32_t flags_dmg;
};
static_assert(sizeof(BtzHazardAabbDisk) == 28, "BtzHazardAabbDisk must be 28 B");

struct BtzHazardAabb {
    Vec3f         mins{};
    Vec3f         maxs{};
    std::uint32_t flags_dmg = 0u;
};

struct BnaBinding {
    std::string   mapname;
    std::uint8_t  bake_sha256[32] = {};
    std::uint32_t area_count = 0u;
    std::uint32_t areas_fnv = 0u;
};

inline std::uint32_t fnv1a_32(const void* data, std::size_t len) noexcept {
    std::uint32_t h = 2166136261u;
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < len; ++i) {
        h ^= static_cast<std::uint32_t>(p[i]);
        h *= 16777619u;
    }
    return h;
}

inline std::size_t pad4_len(std::size_t n) noexcept {
    return (4u - (n & 3u)) & 3u;
}

inline bool is_finite_f(float v) noexcept {
    return std::isfinite(v);
}

inline bool is_finite_arr(const float* p, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isfinite(p[i])) return false;
    }
    return true;
}

inline float v3_dot(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline bool is_finite_v3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Parse BNA1 v4 header binding (exact mirror of tools/navbake/btz.py::parse_bna_v4_binding).
inline bool parse_bna_v4_binding_bytes(const void* data, std::size_t size, BnaBinding* out, std::string* err = nullptr) {
    if (!out) {
        if (err) *err = "null BnaBinding out pointer";
        return false;
    }
    *out = BnaBinding{};
    // BNA1 v4 Header layout (<4sI64s32s32s32sf6I6I = 220 B) + 4 B header_fnv = 224 B; BNA_AREA4 = 36 B
    constexpr std::size_t kBnaHdrBody = 220u;
    constexpr std::size_t kBnaHdrTotal = 224u;
    constexpr std::size_t kBnaAreaBytes = 36u;
    if (!data || size < kBnaHdrTotal) {
        if (err) *err = "BNA too short for v4 header";
        return false;
    }
    const auto* b = static_cast<const std::uint8_t*>(data);
    if (b[0] != 'B' || b[1] != 'N' || b[2] != 'A' || b[3] != '1') {
        if (err) *err = "bad BNA magic";
        return false;
    }
    std::uint32_t ver = 0;
    std::memcpy(&ver, b + 4, 4);
    if (ver != 4u) {
        if (err) *err = "BNA version is not 4";
        return false;
    }
    std::uint32_t hdr_fnv_stored = 0;
    std::memcpy(&hdr_fnv_stored, b + kBnaHdrBody, 4);
    if (fnv1a_32(b, kBnaHdrBody) != hdr_fnv_stored) {
        if (err) *err = "BNA header FNV mismatch";
        return false;
    }
    std::size_t nul = 64u;
    for (std::size_t i = 0; i < 64u; ++i) {
        if (b[8u + i] == 0u) { nul = i; break; }
    }
    if (nul == 64u || nul == 0u) {
        if (err) *err = "BNA mapname missing or not NUL-terminated";
        return false;
    }
    out->mapname.assign(reinterpret_cast<const char*>(b + 8u), nul);
    std::memcpy(out->bake_sha256, b + 72u, 32u);
    // counts[0] sits after 4+4+64+32+32+32+4 = 172; fnvs[0] sits at 172 + 24 = 196
    std::memcpy(&out->area_count, b + 172u, 4u);
    std::memcpy(&out->areas_fnv, b + 196u, 4u);
    const std::uint64_t aend = static_cast<std::uint64_t>(kBnaHdrTotal)
        + static_cast<std::uint64_t>(out->area_count) * static_cast<std::uint64_t>(kBnaAreaBytes);
    if (aend > static_cast<std::uint64_t>(size)) {
        if (err) *err = "BNA areas table runs past EOF";
        return false;
    }
    const std::size_t abytes = static_cast<std::size_t>(out->area_count) * kBnaAreaBytes;
    if (fnv1a_32(abytes ? (b + kBnaHdrTotal) : nullptr, abytes) != out->areas_fnv) {
        if (err) *err = "BNA areas table FNV mismatch";
        return false;
    }
    return true;
}

inline bool parse_bna_v4_binding_file(const std::string& path, BnaBinding* out, std::string* err = nullptr) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) {
        if (err) *err = "cannot open BNA file";
        return false;
    }
    const std::streampos end_pos = f.tellg();
    if (end_pos < 0) {
        if (err) *err = "cannot stat BNA file";
        return false;
    }
    const auto sz = static_cast<std::size_t>(end_pos);
    f.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(sz);
    if (sz > 0 && !f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
        if (err) *err = "short read on BNA file";
        return false;
    }
    return parse_bna_v4_binding_bytes(buf.data(), buf.size(), out, err);
}

class BtzGraph {
public:
    void clear() noexcept {
        loaded_ = false;
        header_ = BtzHeaderDisk{};
        mapname_.clear();
        area_to_zone_.clear();
        zones_.clear();
        exits_.clear();
        walk_time_.clear();
        threat_vis_.clear();
        clear_frac_.clear();
        obbs_.clear();
        hazards_.clear();
    }

    bool load_bytes(const void* data, std::size_t size,
                    const std::string& expected_map = {},
                    const BnaBinding* bna_binding = nullptr,
                    std::string* err = nullptr) {
        clear();
        if (!data || size < sizeof(BtzHeaderDisk)) {
            if (err) *err = "BTZ too short for header";
            return false;
        }
        const auto* raw = static_cast<const std::uint8_t*>(data);
        BtzHeaderDisk hdr{};
        std::memcpy(&hdr, raw, sizeof(hdr));

#ifndef BTZ_MUTANT_SKIP_HEADER_FNV
        const std::uint32_t calc_hfnv = fnv1a_32(raw, offsetof(BtzHeaderDisk, header_fnv));
        if (calc_hfnv != hdr.header_fnv) {
            if (err) *err = "BTZ header FNV mismatch";
            return false;
        }
#endif
        if (hdr.magic[0] != 'B' || hdr.magic[1] != 'T' || hdr.magic[2] != 'Z' || hdr.magic[3] != '1') {
            if (err) *err = "bad BTZ magic";
            return false;
        }
        if (hdr.version != kVersion) {
            if (err) *err = "unsupported BTZ version";
            return false;
        }
        std::size_t nul = sizeof(hdr.mapname);
        for (std::size_t i = 0; i < sizeof(hdr.mapname); ++i) {
            if (hdr.mapname[i] == '\0') { nul = i; break; }
        }
        if (nul == sizeof(hdr.mapname) || nul == 0u) {
            if (err) *err = "BTZ mapname missing or not NUL-terminated";
            return false;
        }
        const std::string map_str(hdr.mapname, nul);
        if (!expected_map.empty() && map_str != expected_map) {
            if (err) *err = "BTZ mapname mismatch";
            return false;
        }
        if (hdr.bna_area_count == 0u) {
            if (err) *err = "invalid bna_area_count == 0";
            return false;
        }
#ifdef BTZ_MUTANT_ALLOW_Z256
        constexpr std::uint32_t kZoneCap = 256u;
#else
        constexpr std::uint32_t kZoneCap = kMaxZones;
#endif
        if (hdr.zone_count < 1u || hdr.zone_count > kZoneCap) {
            if (err) *err = "zone_count out of [1, MAX_ZONES]";
            return false;
        }
        if (hdr.exit_count > 0xFFFFu) {
            if (err) *err = "exit_count exceeds u16";
            return false;
        }
        if (hdr.obb_count > kMaxObbs) {
            if (err) *err = "obb_count exceeds kMaxObbs";
            return false;
        }
        if ((hdr.flags & ~kValidHeaderFlags) != 0u) {
            if (err) *err = "invalid header flags";
            return false;
        }

        if (bna_binding != nullptr) {
            if (map_str != bna_binding->mapname) {
                if (err) *err = "BTZ/BNA mapname mismatch";
                return false;
            }
#ifndef BTZ_MUTANT_SKIP_BNA_BINDING
            if (std::memcmp(hdr.bna_bake_sha256, bna_binding->bake_sha256, 32u) != 0) {
                if (err) *err = "BTZ bna_bake_sha256 mismatch";
                return false;
            }
#endif
            if (hdr.bna_area_count != bna_binding->area_count) {
                if (err) *err = "BTZ bna_area_count mismatch";
                return false;
            }
            if (hdr.bna_areas_fnv != bna_binding->areas_fnv) {
                if (err) *err = "BTZ bna_areas_fnv mismatch";
                return false;
            }
        }

        const std::uint64_t Z = hdr.zone_count;
        const std::uint64_t E = hdr.exit_count;
        const std::uint64_t O = hdr.obb_count;
        const std::uint64_t A = hdr.bna_area_count;
        const std::uint64_t zz = Z * Z;
        const std::size_t pad1 = pad4_len(static_cast<std::size_t>(A & 3u));
        const std::size_t pad4 = pad4_len(static_cast<std::size_t>((zz * 2u) & 3u));
        const std::size_t pad5 = pad4_len(static_cast<std::size_t>(zz & 3u));
        const std::size_t pad6 = pad4_len(static_cast<std::size_t>(zz & 3u));

        const std::uint64_t expected_base =
            static_cast<std::uint64_t>(sizeof(BtzHeaderDisk))
            + (A + pad1)
            + Z * sizeof(BtzZoneDisk)
            + E * sizeof(BtzExitDisk)
            + (zz * 2u + pad4)
            + (zz + pad5)
            + (zz + pad6)
            + O * sizeof(BtzVisualObbDisk);
        const bool has_hazards = (hdr.flags & kHeaderFlagHasHazardAabbs) != 0u;
        std::uint32_t H = 0u;
        if (!has_hazards) {
            if (static_cast<std::uint64_t>(size) != expected_base) {
                if (err) *err = "BTZ file size mismatch";
                return false;
            }
        } else {
            if (static_cast<std::uint64_t>(size) < expected_base + 4u) {
                if (err) *err = "BTZ truncated before hazard_count";
                return false;
            }
            std::memcpy(&H, raw + static_cast<std::size_t>(expected_base), 4u);
            if (H > kMaxHazardAabbs) {
                if (err) *err = "BTZ hazard_count exceeds kMaxHazardAabbs";
                return false;
            }
            const std::uint64_t expected_total =
                expected_base + 4u + static_cast<std::uint64_t>(H) * sizeof(BtzHazardAabbDisk);
            if (static_cast<std::uint64_t>(size) != expected_total) {
                if (err) *err = "BTZ file size mismatch (with hazards)";
                return false;
            }
        }

#ifndef BTZ_MUTANT_SKIP_PAYLOAD_FNV
        const std::uint8_t* payload = raw + sizeof(BtzHeaderDisk);
        const std::size_t payload_bytes = size - sizeof(BtzHeaderDisk);
        if (fnv1a_32(payload_bytes ? payload : nullptr, payload_bytes) != hdr.payload_fnv) {
            if (err) *err = "BTZ payload FNV mismatch";
            return false;
        }
#endif

        auto check_zero_pad = [&](std::size_t offset, std::size_t count) -> bool {
#ifdef BTZ_MUTANT_SKIP_PAD_ZERO
            (void)offset;
            (void)count;
            return true;
#else
            for (std::size_t i = 0; i < count; ++i) {
                if (raw[offset + i] != 0u) return false;
            }
            return true;
#endif
        };

        std::size_t pos = sizeof(BtzHeaderDisk);

        // Section 1: area_to_zone[A] + zero pad
        std::vector<std::uint8_t> a2z(static_cast<std::size_t>(A));
        std::memcpy(a2z.data(), raw + pos, a2z.size());
        pos += a2z.size();
        if (!check_zero_pad(pos, pad1)) {
            if (err) *err = "non-zero pad byte after area_to_zone";
            return false;
        }
        pos += pad1;

        std::array<std::uint32_t, 256> zone_area_counts{};
        for (std::size_t i = 0; i < a2z.size(); ++i) {
            const std::uint8_t zi = a2z[i];
            if (!(zi < hdr.zone_count || zi == kNoZone)) {
                if (err) *err = "area_to_zone entry out of range";
                return false;
            }
            if (zi < hdr.zone_count) {
                zone_area_counts[zi] += 1u;
            }
        }

        // Section 2: zones[Z]
        std::vector<BtzZoneDisk> zones(static_cast<std::size_t>(Z));
        for (std::uint32_t zi = 0; zi < hdr.zone_count; ++zi) {
            BtzZoneDisk z{};
            std::memcpy(&z, raw + pos, sizeof(z));
            pos += sizeof(z);
            if (z.area_count < 1u || static_cast<std::uint32_t>(z.area_count) != zone_area_counts[zi]) {
                if (err) *err = "zone area_count mismatch vs area_to_zone";
                return false;
            }
            if ((z.flags & ~kValidZoneFlags) != 0u) {
                if (err) *err = "zone invalid flags";
                return false;
            }
            if (z.cover_count > 2u) {
                if (err) *err = "zone cover_count > 2";
                return false;
            }
            if (!is_finite_f(z.walkable_area) || !is_finite_f(z.sky_exposure) ||
                !is_finite_f(z.chokiness) || !is_finite_f(z.elevation_advantage) ||
                !is_finite_f(z.openness) || !is_finite_arr(z.center, 3) ||
                !is_finite_arr(z.overlook, 3) || !is_finite_arr(z.cover_pos[0], 3) ||
                !is_finite_arr(z.cover_pos[1], 3) || !is_finite_arr(z.bounds_min, 3) ||
                !is_finite_arr(z.bounds_max, 3)) {
                if (err) *err = "zone non-finite float";
                return false;
            }
            if (z.walkable_area < 0.0f) {
                if (err) *err = "zone negative walkable_area";
                return false;
            }
            if (z.sky_exposure < 0.0f || z.sky_exposure > 1.0f ||
                z.chokiness < 0.0f || z.chokiness > 1.0f ||
                z.openness < 0.0f || z.openness > 1.0f) {
                if (err) *err = "zone normalized metric out of [0,1]";
                return false;
            }
            if (z.bounds_min[0] > z.bounds_max[0] ||
                z.bounds_min[1] > z.bounds_max[1] ||
                z.bounds_min[2] > z.bounds_max[2]) {
                if (err) *err = "zone bounds_min > bounds_max";
                return false;
            }
            zones[zi] = z;
        }

        // Section 3: exits[E]
        std::vector<BtzExitDisk> exits(static_cast<std::size_t>(E));
        int prev_fz = -1;
        std::array<std::uint32_t, 256> fz_counts{};
        for (std::uint32_t ei = 0; ei < hdr.exit_count; ++ei) {
            BtzExitDisk ex{};
            std::memcpy(&ex, raw + pos, sizeof(ex));
            pos += sizeof(ex);
            if (ex.from_zone >= hdr.zone_count || ex.to_zone >= hdr.zone_count || ex.from_zone == ex.to_zone) {
                if (err) *err = "exit invalid zone endpoints";
                return false;
            }
            if (static_cast<int>(ex.from_zone) < prev_fz) {
                if (err) *err = "exits not sorted by ascending from_zone";
                return false;
            }
            prev_fz = static_cast<int>(ex.from_zone);
            fz_counts[ex.from_zone] += 1u;
            if (ex.link_kind > kMaxLinkKind) {
                if (err) *err = "exit invalid link_kind";
                return false;
            }
            if ((ex.flags & ~kValidExitFlags) != 0u) {
                if (err) *err = "exit invalid flags";
                return false;
            }
            if (!is_finite_arr(ex.center, 3) || !is_finite_arr(ex.p0, 3) ||
                !is_finite_arr(ex.p1, 3) || !is_finite_f(ex.width_u) || ex.width_u < 0.0f) {
                if (err) *err = "exit invalid geometry or negative width_u";
                return false;
            }
            if (ex.travel_ds < 1u || ex.travel_ds >= kWalkUnreachable) {
                if (err) *err = "exit invalid travel_ds";
                return false;
            }
            if (ex.reserved != 0u) {
                if (err) *err = "exit non-zero reserved field";
                return false;
            }
            exits[ei] = ex;
        }

        std::uint32_t cursor = 0u;
        for (std::uint32_t zi = 0; zi < hdr.zone_count; ++zi) {
            if (zones[zi].exit_start != cursor || zones[zi].exit_count != fz_counts[zi]) {
                if (err) *err = "zone exit_start/exit_count span mismatch";
                return false;
            }
            cursor += zones[zi].exit_count;
        }
        if (cursor != hdr.exit_count) {
            if (err) *err = "zone exit_count sum != header exit_count";
            return false;
        }

        // Section 4: walk_time[Z*Z] + zero pad
        const auto zz_sz = static_cast<std::size_t>(zz);
        std::vector<std::uint16_t> walk_time(zz_sz);
        std::memcpy(walk_time.data(), raw + pos, zz_sz * sizeof(std::uint16_t));
        pos += zz_sz * sizeof(std::uint16_t);
        if (!check_zero_pad(pos, pad4)) {
            if (err) *err = "non-zero pad byte after walk_time";
            return false;
        }
        pos += pad4;
        for (std::uint32_t zi = 0; zi < hdr.zone_count; ++zi) {
            if (walk_time[static_cast<std::size_t>(zi) * hdr.zone_count + zi] != 0u) {
                if (err) *err = "walk_time diagonal non-zero";
                return false;
            }
        }

        // Section 5: threat_vis[Z*Z] + zero pad
        std::vector<std::uint8_t> threat_vis(zz_sz);
        std::memcpy(threat_vis.data(), raw + pos, zz_sz);
        pos += zz_sz;
        if (!check_zero_pad(pos, pad5)) {
            if (err) *err = "non-zero pad byte after threat_vis";
            return false;
        }
        pos += pad5;

        // Section 6: clear_frac[Z*Z] + zero pad
        std::vector<std::uint8_t> clear_frac(zz_sz);
        std::memcpy(clear_frac.data(), raw + pos, zz_sz);
        pos += zz_sz;
        if (!check_zero_pad(pos, pad6)) {
            if (err) *err = "non-zero pad byte after clear_frac";
            return false;
        }
        pos += pad6;

#ifndef BTZ_MUTANT_SKIP_CLEAR_LE_THREAT
        for (std::size_t i = 0; i < zz_sz; ++i) {
            if (clear_frac[i] > threat_vis[i]) {
                if (err) *err = "clear_frac > threat_vis invariant violated";
                return false;
            }
        }
#endif

        // Section 7: visual_obbs[O]
#ifndef BTZ_MUTANT_SKIP_OBB_FNV
        const std::size_t obb_bytes = static_cast<std::size_t>(O) * sizeof(BtzVisualObbDisk);
        if (fnv1a_32(obb_bytes ? (raw + pos) : nullptr, obb_bytes) != hdr.bvo1_payload_fnv) {
            if (err) *err = "bvo1_payload_fnv mismatch";
            return false;
        }
#endif
        std::vector<BtzVisualObb> obbs;
        obbs.reserve(static_cast<std::size_t>(O));
        for (std::uint32_t oi = 0; oi < hdr.obb_count; ++oi) {
            BtzVisualObbDisk d{};
            std::memcpy(&d, raw + pos, sizeof(d));
            pos += sizeof(d);
            BtzVisualObb o{};
            o.center  = Vec3f{d.center[0], d.center[1], d.center[2]};
            o.axis[0] = Vec3f{d.axis0[0],  d.axis0[1],  d.axis0[2]};
            o.axis[1] = Vec3f{d.axis1[0],  d.axis1[1],  d.axis1[2]};
            o.axis[2] = Vec3f{d.axis2[0],  d.axis2[1],  d.axis2[2]};
            o.half    = Vec3f{d.half[0],   d.half[1],   d.half[2]};
            if (!is_finite_v3(o.center) || !is_finite_v3(o.half) ||
                o.half.x < 0.5f || o.half.y < 0.5f || o.half.z < 0.5f) {
                if (err) *err = "OBB invalid center or half-extents";
                return false;
            }
            for (int k = 0; k < 3; ++k) {
                if (!is_finite_v3(o.axis[k])) {
                    if (err) *err = "OBB non-finite axis";
                    return false;
                }
                const float lsq = v3_dot(o.axis[k], o.axis[k]);
                if (std::fabs(lsq - 1.0f) > 0.1f) {
                    if (err) *err = "OBB non-unit axis";
                    return false;
                }
            }
            if (std::fabs(v3_dot(o.axis[0], o.axis[1])) > 0.05f ||
                std::fabs(v3_dot(o.axis[0], o.axis[2])) > 0.05f ||
                std::fabs(v3_dot(o.axis[1], o.axis[2])) > 0.05f) {
                if (err) *err = "OBB non-orthogonal axes";
                return false;
            }
            const std::uint8_t kind = static_cast<std::uint8_t>(d.kind_flags & 0xFFu);
            if (kind > kObbSemiOpaqueFoliage) {
                if (err) *err = "OBB unknown kind";
                return false;
            }
            o.kind_flags = d.kind_flags;
            o.kind = kind;
            o.is_smodel = (d.kind_flags & kObbFlagIsSmodel) != 0u;
            o.bound_radius = std::sqrt(o.half.x * o.half.x + o.half.y * o.half.y + o.half.z * o.half.z);
            obbs.push_back(o);
        }

        // Section 8 (optional): hazard_aabbs[H] (trigger_hurt / radiation / minefield, < 128 B/map)
        std::vector<BtzHazardAabb> hazards;
        if (has_hazards) {
            pos += 4u;  // skip already-verified H count
            hazards.reserve(static_cast<std::size_t>(H));
            for (std::uint32_t hi = 0; hi < H; ++hi) {
                BtzHazardAabbDisk hd{};
                std::memcpy(&hd, raw + pos, sizeof(hd));
                pos += sizeof(hd);
#ifndef BTZ_MUTANT_SKIP_HAZARD_AABB_CHECK
                if (!is_finite_arr(hd.mins, 3) || !is_finite_arr(hd.maxs, 3) ||
                    hd.mins[0] > hd.maxs[0] || hd.mins[1] > hd.maxs[1] || hd.mins[2] > hd.maxs[2]) {
                    if (err) *err = "hazard AABB invalid or inverted bounds";
                    return false;
                }
                if ((hd.flags_dmg & kHazardReservedMask) != 0u) {
                    if (err) *err = "hazard AABB non-zero reserved flags";
                    return false;
                }
#endif
                BtzHazardAabb ha{};
                ha.mins = Vec3f{hd.mins[0], hd.mins[1], hd.mins[2]};
                ha.maxs = Vec3f{hd.maxs[0], hd.maxs[1], hd.maxs[2]};
                ha.flags_dmg = hd.flags_dmg;
                hazards.push_back(ha);
            }
        }

        if (pos != size) {
            if (err) *err = "BTZ trailing bytes";
            return false;
        }

        header_ = hdr;
        mapname_ = map_str;
        area_to_zone_ = std::move(a2z);
        zones_ = std::move(zones);
        exits_ = std::move(exits);
        walk_time_ = std::move(walk_time);
        threat_vis_ = std::move(threat_vis);
        clear_frac_ = std::move(clear_frac);
        obbs_ = std::move(obbs);
        hazards_ = std::move(hazards);
        loaded_ = true;
        return true;
    }

    bool load_file(const std::string& path,
                   const std::string& expected_map = {},
                   const BnaBinding* bna_binding = nullptr,
                   std::string* err = nullptr) {
        clear();
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f.is_open()) {
            if (err) *err = "cannot open BTZ file";
            return false;
        }
        const std::streampos end_pos = f.tellg();
        if (end_pos < 0) {
            if (err) *err = "cannot stat BTZ file";
            return false;
        }
        const auto sz = static_cast<std::size_t>(end_pos);
        f.seekg(0, std::ios::beg);
        std::vector<std::uint8_t> buf(sz);
        if (sz > 0 && !f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
            if (err) *err = "short read on BTZ file";
            return false;
        }
        return load_bytes(buf.data(), buf.size(), expected_map, bna_binding, err);
    }

    // --------------------------------------------------------- O(1) Accessors
    bool loaded() const noexcept { return loaded_; }
    const std::string& mapname() const noexcept { return mapname_; }
    const BtzHeaderDisk& header() const noexcept { return header_; }
    std::uint32_t zone_count() const noexcept { return loaded_ ? header_.zone_count : 0u; }
    std::uint32_t exit_count() const noexcept { return loaded_ ? header_.exit_count : 0u; }
    std::uint32_t obb_count() const noexcept { return loaded_ ? header_.obb_count : 0u; }
    std::uint32_t bna_area_count() const noexcept { return loaded_ ? header_.bna_area_count : 0u; }

    std::uint8_t zone_of_area(std::uint32_t area_id) const noexcept {
        if (!loaded_ || area_id >= area_to_zone_.size()) return kNoZone;
        return area_to_zone_[area_id];
    }

    const BtzZoneDisk* zone(std::uint8_t z) const noexcept {
        if (!loaded_ || z >= zones_.size()) return nullptr;
        return &zones_[z];
    }

    std::pair<const BtzExitDisk*, std::size_t> exit_slice(std::uint8_t z) const noexcept {
        if (!loaded_ || z >= zones_.size()) return {nullptr, 0u};
        const auto& zd = zones_[z];
        if (zd.exit_count == 0u) return {nullptr, 0u};
        return {exits_.data() + zd.exit_start, static_cast<std::size_t>(zd.exit_count)};
    }

    const BtzExitDisk* exit_by_index(std::uint32_t idx) const noexcept {
        if (!loaded_ || idx >= exits_.size()) return nullptr;
        return &exits_[idx];
    }

    std::uint16_t walk_time_ds(std::uint8_t a, std::uint8_t b) const noexcept {
        if (!loaded_ || a >= header_.zone_count || b >= header_.zone_count) return kWalkUnreachable;
        return walk_time_[static_cast<std::size_t>(a) * header_.zone_count + b];
    }

    std::uint8_t threat_vis_u8(std::uint8_t a, std::uint8_t b) const noexcept {
        if (!loaded_ || a >= header_.zone_count || b >= header_.zone_count) return 0u;
        return threat_vis_[static_cast<std::size_t>(a) * header_.zone_count + b];
    }

    float threat_vis_frac(std::uint8_t a, std::uint8_t b) const noexcept {
        return static_cast<float>(threat_vis_u8(a, b)) * (1.0f / 255.0f);
    }

    std::uint8_t clear_frac_u8(std::uint8_t a, std::uint8_t b) const noexcept {
        if (!loaded_ || a >= header_.zone_count || b >= header_.zone_count) return 0u;
        return clear_frac_[static_cast<std::size_t>(a) * header_.zone_count + b];
    }

    float clear_frac(std::uint8_t a, std::uint8_t b) const noexcept {
        return static_cast<float>(clear_frac_u8(a, b)) * (1.0f / 255.0f);
    }

    float self_clear_frac(std::uint8_t z) const noexcept {
        return clear_frac(z, z);
    }

    const std::vector<BtzVisualObb>& obbs() const noexcept { return obbs_; }
    bool has_hazard_aabbs() const noexcept {
        return loaded_ && (header_.flags & kHeaderFlagHasHazardAabbs) != 0u;
    }
    std::uint32_t hazard_count() const noexcept {
        return loaded_ ? static_cast<std::uint32_t>(hazards_.size()) : 0u;
    }
    const std::vector<BtzHazardAabb>& hazards() const noexcept { return hazards_; }

    // O(1) (~20-50 ns) Minkowski-expanded standing capsule vs trigger_hurt AABB test (zero allocs).
    bool capsule_hits_hazard(const Vec3f& feet, float radius = 15.0f, float height = 70.0f) const noexcept {
#ifdef BTZ_MUTANT_SKIP_HAZARD_QUERY
        (void)feet; (void)radius; (void)height;
        return false;
#else
        if (!loaded_ || hazards_.empty()) return false;
        for (const auto& h : hazards_) {
            if (feet.x >= h.mins.x - radius && feet.x <= h.maxs.x + radius &&
                feet.y >= h.mins.y - radius && feet.y <= h.maxs.y + radius &&
                feet.z >= h.mins.z - height && feet.z <= h.maxs.z) {
                return true;
            }
        }
        return false;
#endif
    }

    // O(1) (~30-50 ns) exact 3D swept-capsule segment vs trigger_hurt AABBs (zero allocs).
    bool segment_hits_hazard(const Vec3f& a, const Vec3f& b, float radius = 15.0f, float height = 70.0f) const noexcept {
#ifdef BTZ_MUTANT_SKIP_HAZARD_QUERY
        (void)a; (void)b; (void)radius; (void)height;
        return false;
#else
        if (!loaded_ || hazards_.empty()) return false;
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float dz = b.z - a.z;
        for (const auto& h : hazards_) {
            const float lo[3] = {h.mins.x - radius, h.mins.y - radius, h.mins.z - height};
            const float hi[3] = {h.maxs.x + radius, h.maxs.y + radius, h.maxs.z};
            const float p0[3] = {a.x, a.y, a.z};
            const float d[3]  = {dx, dy, dz};
            float t0 = 0.0f;
            float t1 = 1.0f;
            bool hit = true;
            for (int k = 0; k < 3; ++k) {
                if (d[k] > -1e-5f && d[k] < 1e-5f) {
                    if (p0[k] < lo[k] || p0[k] > hi[k]) { hit = false; break; }
                    continue;
                }
                const float inv_d = 1.0f / d[k];
                float x0 = (lo[k] - p0[k]) * inv_d;
                float x1 = (hi[k] - p0[k]) * inv_d;
                if (x0 > x1) std::swap(x0, x1);
                if (x0 > t0) t0 = x0;
                if (x1 < t1) t1 = x1;
                if (t0 > t1) { hit = false; break; }
            }
            if (hit) return true;
        }
        return false;
#endif
    }

    // O(1) downward fall-column check from point pt down to floor_z (catches unbridged void crossings
    // such as Highrise Area 593->597 above trigger_hurt ?9 without false-positiving over solid roofs!).
    bool column_hits_hazard(const Vec3f& pt, float floor_z, float radius = 15.0f, float height = 70.0f) const noexcept {
        if (floor_z > pt.z) return capsule_hits_hazard(pt, radius, height);
        return segment_hits_hazard(pt, Vec3f{pt.x, pt.y, floor_z}, radius, height);
    }

    // Exact slab test parity with tools/plugin/botnav_eyes.hpp::test_obb_segment & tools/navbake/btz.py.
    ObbRayResult test_obb_segment(const Vec3f& a, const Vec3f& b) const noexcept {
        if (!loaded_ || obbs_.empty()) return ObbRayResult::Clear;
        const Vec3f mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float dz = b.z - a.z;
        const float hl = std::sqrt(dx * dx + dy * dy + dz * dz) * 0.5f;

        ObbRayResult worst = ObbRayResult::Clear;
        for (const auto& o : obbs_) {
            const float reach = hl + o.bound_radius;
            const float dmx = mid.x - o.center.x;
            const float dmy = mid.y - o.center.y;
            const float dmz = mid.z - o.center.z;
            if (dmx * dmx + dmy * dmy + dmz * dmz > reach * reach) continue;

            const Vec3f da{a.x - o.center.x, a.y - o.center.y, a.z - o.center.z};
            const Vec3f db{b.x - o.center.x, b.y - o.center.y, b.z - o.center.z};
            float t0 = 0.0f;
            float t1 = 1.0f;
            bool hit = true;
            bool inside = true;
            const float half_arr[3] = {o.half.x, o.half.y, o.half.z};

            for (int k = 0; k < 3; ++k) {
                const float p = v3_dot(da, o.axis[k]);
                const float q = v3_dot(db, o.axis[k]);
                const float h = half_arr[k];
                if (p < -h || p > h) inside = false;
                const float d = q - p;
                if (d > -1e-4f && d < 1e-4f) {
                    if (p < -h || p > h) { hit = false; break; }
                    continue;
                }
                float x0 = (-h - p) / d;
                float x1 = (h - p) / d;
                if (x0 > x1) std::swap(x0, x1);
                if (x0 > t0) t0 = x0;
                if (x1 < t1) t1 = x1;
                if (t0 > t1) { hit = false; break; }
            }
            if (!hit) continue;
            if (inside && o.kind != kObbOpaqueBlinds) continue;
            if (o.kind == kObbOpaqueBlinds || o.kind == kObbDenseHedge) return ObbRayResult::Blocked;
            worst = ObbRayResult::Degraded;
        }
        return worst;
    }

private:
    bool                      loaded_ = false;
    BtzHeaderDisk             header_{};
    std::string               mapname_;
    std::vector<std::uint8_t> area_to_zone_;
    std::vector<BtzZoneDisk>  zones_;
    std::vector<BtzExitDisk>  exits_;
    std::vector<std::uint16_t> walk_time_;
    std::vector<std::uint8_t> threat_vis_;
    std::vector<std::uint8_t> clear_frac_;
    std::vector<BtzVisualObb> obbs_;
    std::vector<BtzHazardAabb> hazards_;
};

}  // namespace botnav::btz
