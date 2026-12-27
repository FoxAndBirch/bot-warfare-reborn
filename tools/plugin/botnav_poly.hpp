// botnav_poly.hpp -- polygon navigation: the area file (format v2) and the fixed navigation questions
// Q1 project, Q2 route, Q3 steer / route_next, Q10 identity.
//
// Header-only and engine-free. botnav_host.exe and botnav.dll include the same text, so a route the
// host prints is the route the DLL answers. Nothing here calls the game.
//
// Native C++ port of tools/navbake/poly/planner.py (and areafile.py for the binary format):
//   * the same edges in the same order: each area's portals in table order, then its link pairs in
//     link-then-member insertion order;
//   * the same heap order (f, g, area, at.x, at.y, at.z) and the same strict 1e-9 relax and skip tests;
//   * Q1 rounds half to even, as Python's round() does (std::nearbyint in the default rounding mode);
//   * all arithmetic in double, from the file's f32 values, in the reference's operation order.
// A departure from the reference is a bug here until the reference moves first.
// Proof: tools/plugin/botnav_poly_check.py; registration
// offline registration config
//
// The file is self-contained (format v2+): the DLL never needs the grid floor, which does not
// ship (polygons only). Q1 reads the cells table; links read their members' own points.

#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <queue>
#include <set>
#include <string>
#include <vector>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>

namespace botnav {
namespace poly {

constexpr std::uint32_t kVersion = 6;            // the newest format this loader reads; versions 2 to 5 still load
constexpr std::uint32_t kNoArea = 0xFFFFFFFFu;    // v3: a cell cleared (no walked join out: no body fits)
constexpr std::uint32_t kRepNone = 0xFFFFFFFFu;   // a CELL-LESS area's representative cell (ncells 0)
constexpr int kBuiltins = 10;      // the GSC builtins botnav_poly_glue.inl registers
constexpr double kRun = 190.0;     // walk speed, u/s (planner.RUN)
constexpr double kCrouch = 115.0;  // opt-in crouch edge pricing speed, u/s (favors standing detours)
constexpr double kCrouchEnterPenaltyS = 0.65;  // standing->crouch transition cost (s) when crouch_cost_enabled_
constexpr double kSprint = 285.0;  // heuristic speed, u/s (planner.SPRINT): never overestimates
constexpr double kStepZ = 18.0;    // Q1: a cell answers within one step of height
constexpr double kEps = 1e-9;
// live weapon/perk speed-aware A* link filtering.
// Adjacent IW5 weapon classes differ by 0.875/0.90 = 0.9722 < 0.98, so 0.98 cleanly separates every weapon class
// (0.80x LMG, 0.875x Riot, 0.90x Sniper, 0.95x AR, 1.00x SMG) while rejecting straddle links above vmax * 1.05.
constexpr double kSpeedGateRatio = 0.98;
constexpr double kSpeedMaxRatio  = 1.05;
struct SpeedCap {
    double max_walk = std::numeric_limits<double>::infinity();
    double max_sprint = std::numeric_limits<double>::infinity();
    bool active() const { return std::isfinite(max_walk) || std::isfinite(max_sprint); }
};

// Smooth health-aware + post-upward-climb fall-damage soft cost (seconds) for LinkExtra.
// Keeps healthy moderate drops (health >= 85, dmax <= 35, remaining >= 55) free (+0.0 s) while
// smoothly penalizing wounded/heavy drops and 5 s post-climb reversals without breaking 1-exit escapes.
inline double fall_damage_link_extra_s(int dmax, int health, bool recent_upward_climb, bool in_fight) noexcept {
    if (dmax <= 0) return 0.0;
#ifdef ROUTEEXTRA_MUTANT_FALL_DAMAGE_ZERO
    (void)health;
    (void)recent_upward_climb;
    (void)in_fight;
    return 0.0;
#else
    if (recent_upward_climb && !in_fight) {
        return 4.0 + 0.35 * static_cast<double>(dmax);
    }
    const int rem = health - dmax;
    if (health >= 85 && dmax <= 35 && rem >= 55) return 0.0;
    const int excess = (std::max)(0, (std::max)(dmax - 35, (std::max)(85 - health, 55 - rem)));
    if (excess <= 0) return 0.0;
    return 2.0 + 0.65 * static_cast<double>(excess);
#endif
}
// Q12's eight layers (reference planner): layer k is named by opts bit k (k 0-3) or bit k + 12
// (k 4-7), so every opts value in use before keeps its meaning. kOptsValid is every bit Q2 / Q4 / Q13 opts may carry.
constexpr std::uint32_t kLayerMask = 0x000F000Fu;
constexpr std::uint32_t kOptsValid = 0x000FFFFFu;   // bits 6 and 7 (run, sprint) since
constexpr std::uint32_t kOptsRun = 0x40u, kOptsSprint = 0x80u;   // opts bits 6 / 7: the bot's speed class, 190 / 285
constexpr std::uint8_t kAreaNoStand = 0x04u;   // v4 AREA flags bit 2: no-stand (Q5 never answers it)
constexpr std::uint32_t layer_bit(std::size_t k) { return k < 4 ? (1u << k) : (1u << (k + 12)); }
// Q13 (planner.shape): the most items one answer returns (mode 2: of each kind), extra's most entries, and the
// longest extra string the glue reads whole: 64 entries of ":-1.23457e+038," are 1,536 characters, and a
// longer string is refused as "bad extra", never cut.
constexpr std::size_t kShapeItems = 64, kShapeEach = 32, kExtraMax = 64, kExtraChars = 2048;
constexpr std::uint8_t kTyped = 255;   // a member's d for a typed move (no floor direction)
// v5: mode masks, waits, exit speeds and landing flags. LINK flags bit 3 rest-only, bit 4 the
// landing starts the jump slowdown, bit 5 an UP landing (only with bit 4); at most 16 groups (tag words, row = bit).
constexpr std::uint8_t kLinkRestOnly = 0x08u, kLinkSlowdown = 0x10u, kLinkUpLanding = 0x20u;
// (navmesh v2): Option (B) <map>.bnm1 companion metadata flags
constexpr std::uint32_t kMetaTargetConvergent = 0x01u;
constexpr std::uint32_t kMetaLadderCatch = 0x02u;
constexpr std::uint32_t kMetaValidMask = kMetaTargetConvergent | kMetaLadderCatch;
constexpr std::uint8_t kLineRuleNone = 0, kLineRuleII = 1, kLineRuleA = 2;
constexpr std::uint8_t kLineFlagWantSprint = 0x01u, kLineFlagHoldTrim = 0x02u, kLineFlagStepCrossed = 0x04u;
constexpr std::uint32_t kMaxGroups = 16;
// IMPOSSIBLE PORTALS (reference, crossing-portal-no-join; areafile and): a portal whose two sides meet
// nowhere along its span within kLevel u (two-way either way, one-way going up; a one-way drop is a walk-off) is
// refused. kLevel is areafile.STEP: above every two-way walked join of the floors (22.4 u between cell centres on Rust),
// below a level (Highrise's 128 u). There is NO allow-list here: areafile.PRE_FIX_READ keeps a few pre-fix files
// readable for the tools and the viewer, but a pre-fix file never ships, so this loader refuses every one.
constexpr double kLevel = 32.0;

enum LinkKind : std::uint8_t {
    kDrop = 1, kPane = 2, kMantle = 3, kLadder = 4, kCatch = 5, kJump = 6, kRunJump = 7, kRunOff = 8
};
inline const char* kind_name(unsigned k) {
    static const char* names[] = {"?", "drop", "pane", "mantle", "ladder", "catch", "jump", "runjump", "runoff"};
    return k <= 8 ? names[k] : "?";
}

struct V3 { double x = 0, y = 0, z = 0; };

inline double dist2d(const V3& a, const V3& b) {
    const double dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

inline std::uint32_t fnv1a(const std::uint8_t* p, std::size_t n) {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 16777619u; }
    return h;
}

// ------------------------------------------------------------------ the file, as read
struct Area {
    std::uint32_t region, first, nv;
    std::uint8_t stance, flags;
    std::uint32_t rep;
    float pa, pb, pc, dev;
    std::uint32_t ncells;
    // v5: ABSENT under a gametype's active mask iff (blocked_by & active) != 0, or needs != 0 and (needs & active) == 0
    std::uint16_t blocked_by = 0, needs = 0;
};
struct Portal {
    std::uint32_t from, to;
    V3 p, q;              // p on the LEFT of travel from -> to
    std::uint8_t one_way;
};
struct Link {
    std::uint8_t kind, d;
    std::uint16_t piece;
    std::uint32_t from_region, to_region;
    V3 take[2], land[2];
    float vmin, vmax, heading, reserved;
    std::uint8_t dmin, dmax;
    float air, time_s;
    std::uint8_t source;
    std::uint32_t record, first, count;
    // v4: the heading RANGE [heading, h1] (v2/v3: h1 = heading), flags (bit 0 verified, 1 provisional,
    // 2 run-up-only), the height margin over the live apex and the run-up length; v2/v3 read 0 for all three
    float h1 = 0.0f, margin = 0.0f, runup = 0.0f;
    std::uint8_t flags = 0;
    // v5: the rest-only reason (1 flown only from rest, 2 precision takeoff, 3 starts from a stand), the exit-speed window,
    // the masks (as an area's) and the waits after a landing (level, up); v2-v4 read 0
    std::uint8_t reason = 0;
    float vexit_min = 0.0f, vexit_max = 0.0f;
    std::uint16_t blocked_by = 0, needs = 0, wait_ms = 0, wait_up_ms = 0;
    // v6 (S1.4 / Stage 1b): baked LINE-START geometry & run-up plan; v2-v5 read defaults (line_rule 0)
    std::uint8_t line_rule = 0;
    std::uint8_t line_none_reason = 0;
    std::int8_t line_stick_fw = 0;
    std::uint8_t line_flags = 0;
    float line_lf = 0.0f, line_room = 0.0f, line_ahead = 0.0f, line_axis_yaw = 0.0f;
    float line_entry_speed = 0.0f, line_speed_factor = 1.0f;
    float line_time_s = std::numeric_limits<float>::quiet_NaN();
    V3 line_start = {};
    std::uint32_t line_start_area = kNoArea;
    std::uint32_t line_corridor_first = 0, line_corridor_count = 0;
    std::uint16_t line_reserved = 0;
};
struct LinkMeta {
    std::uint32_t meta_flags = 0;
    float target_x = 0.0f, target_y = 0.0f;
    float norm_x = 0.0f, norm_y = 0.0f;
    float catch_z = 0.0f;
    float top_x = 0.0f, top_y = 0.0f;
};
struct Member {
    std::uint32_t from_cell, to_cell;
    std::uint8_t d;       // 255 = a typed move
    V3 take, land;
};
struct Cell {
    std::int32_t ix, iy;
    float z;
    std::uint32_t area;
};

struct Header {
    std::string map;
    std::uint32_t version = 0;
    std::uint8_t bake[32] = {}, floor[32] = {}, asset[32] = {};
    float cell = 0;
    std::uint32_t counts[9] = {}, fnvs[9] = {};                       // v2-v4: six tables; v5: eight; v6: nine
    std::uint8_t runup_model_sha[32] = {};                            // v6: 32-byte run-up model SHA-256
    std::vector<std::string> groups;                                  // v5 GROUPS: tag words, row index = bit
    std::vector<std::pair<std::string, std::uint16_t>> gametypes;     // v5 GAMETYPES: g_gametype value, active mask
};

// THE BYTE LAYOUT, in one place (areafile.py v2 is the writer; this must follow it).
namespace layout {
constexpr std::size_t kHeader = 4 + 4 + 64 + 32 + 32 + 32 + 4 + 24 + 24;   // then its own FNV (u32)
// struct.calcsize of areafile.py's formats (its PORTAL comment says 40; '<II3f3fB3x' is 36)
constexpr std::size_t kArea = 36, kVert = 8, kPortal = 36, kLink = 104, kMember = 36, kCell = 16;
constexpr std::size_t kSizes[6] = {kArea, kVert, kPortal, kLink, kMember, kCell};
constexpr std::size_t kLink4 = 112;     // v4's LINK row: v3's 104 bytes, then margin f32 and runup f32
// v5 (areafile HEADER5 '<4sI64s32s32s32sf8I8I', AREA5 '<IIHBBIffffIHH', LINK5 LINK4 with its pad at 79 as reason, then
// vexit_min @112, vexit_max @116, blocked_by @120, needs @122, wait_ms @124, wait_up_ms @126; GROUP5 '<32s', GAMETYPE5
// '<32sHH'): eight tables, the header's counts at 172 and its FNVs at 204
constexpr std::size_t kHeader5 = 4 + 4 + 64 + 32 + 32 + 32 + 4 + 32 + 32;
constexpr std::size_t kArea5 = 40, kLink5 = 128, kGroup5 = 32, kGametype5 = 36;
// v6 (S1.4 / Stage 1b): HEADER6 '<4sI64s32s32s32sf9I9I32s' (276 B + 4 B FNV = 280 B; counts@172, fnvs@208,
// runup_model_sha@244), LINK6 = LINK5 (128 B) + '<BBbB7f3fIIHH8x>' (64 B) = 192 B, Table 9 LINE_CORRIDOR '<I' (4 B)
constexpr std::size_t kHeader6 = 4 + 4 + 64 + 32 + 32 + 32 + 4 + 36 + 36 + 32;
constexpr std::size_t kLink6 = 192, kCorridorRow = 4;
}  // namespace layout

// splitmix64's first output from state x: Q5's seeded draw (planner.splitmix64; splitmix64(0) = 0xe220a8397b1dcdaf)
inline std::uint64_t splitmix64(std::uint64_t x) {
    std::uint64_t z = x + 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

inline std::string hex(const std::uint8_t* p, std::size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (std::size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}

class AreaFile {
public:
    Header h;
    std::vector<Area> areas;
    std::vector<double> vx, vy;   // vertices
    std::vector<Portal> portals;
    std::vector<Link> links;
    std::vector<Member> members;
    std::vector<Cell> cells;
    std::vector<std::uint32_t> line_corridor_table;   // v6 Table 9: LINE_CORRIDOR (u32[] area ids)
    bool has_bnm1 = false;
    std::uint32_t bnm1_rows = 0;
    bool bnm1_degraded = false;
    std::string bnm1_warn;
    std::vector<LinkMeta> link_meta;                  // Option (B) .bnm1 rows parallel to links

    bool load(const std::string& path, std::string* why, bool usermap_compat = false) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return fail(why, "cannot open " + path);
        std::vector<std::uint8_t> b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!parse(b, why)) return false;
        const std::string bnm1_path =
            (path.size() >= 4 && path.compare(path.size() - 4, 4, ".bna") == 0)
                ? (path.substr(0, path.size() - 4) + ".bnm1")
                : (path + ".bnm1");
        std::ifstream bm(bnm1_path, std::ios::binary);
        if (bm.is_open()) {
            std::vector<std::uint8_t> mb((std::istreambuf_iterator<char>(bm)), std::istreambuf_iterator<char>());
            std::string bnm_err;
            if (!parse_bnm1(mb, &bnm_err)) {
                if (usermap_compat) {
                    link_meta.clear();
                    has_bnm1 = false;
                    bnm1_rows = 0;
                    bnm1_degraded = true;
                    bnm1_warn = bnm_err;
                    return true;
                }
                if (why) *why = bnm_err;
                *this = AreaFile();
                return false;
            }
        } else {
            std::string bnm_err;
            if (!verify_bnm1_absent_ok(&bnm_err)) {
                if (usermap_compat) {
                    link_meta.clear();
                    has_bnm1 = false;
                    bnm1_rows = 0;
                    bnm1_degraded = true;
                    bnm1_warn = bnm_err;
                    return true;
                }
                if (why) *why = bnm_err;
                *this = AreaFile();
                return false;
            }
        }
        return true;
    }

    // Fail-closed Option (B) <map>.bnm1 companion parser (matches tools/navbake/bnm1.py byte-for-byte).
    // Header: <4sI32sIIII (56 B) + u32 header_fnv (4 B) = 60 B; Row: <II7f (36 B).
    bool parse_bnm1(const std::vector<std::uint8_t>& b, std::string* why) {
        if (b.size() < 60) return fail(why, "bnm1 shorter than header");
        if (std::memcmp(b.data(), "BNM1", 4) != 0) return fail(why, "bnm1 bad magic");
        if (u32(b, 4) != 1u) return fail(why, "bnm1 bad version");
        if (fnv1a(b.data(), 56) != u32(b, 56)) return fail(why, "bnm1 header checksum");
        if (std::memcmp(b.data() + 8, h.bake, 32) != 0) return fail(why, "bnm1 bake sha mismatch");
        if (u32(b, 40) != h.counts[3]) return fail(why, "bnm1 link count mismatch");
        if (u32(b, 44) != h.fnvs[3]) return fail(why, "bnm1 links fnv mismatch");
        const std::uint32_t nrows = u32(b, 48);
        const std::uint32_t rows_fnv = u32(b, 52);
        const std::uint64_t expected_size = 60ull + static_cast<std::uint64_t>(nrows) * 36ull;
        if (expected_size != static_cast<std::uint64_t>(b.size())) return fail(why, "bnm1 size mismatch");
        if (fnv1a(b.data() + 60, static_cast<std::size_t>(nrows) * 36u) != rows_fnv)
            return fail(why, "bnm1 rows checksum");
        std::vector<LinkMeta> parsed(links.size());
        bool has_prev = false;
        std::uint32_t prev_idx = 0;
        for (std::uint32_t i = 0; i < nrows; ++i) {
            const std::size_t o = 60u + static_cast<std::size_t>(i) * 36u;
            const std::uint32_t link_idx = u32(b, o);
            const std::uint32_t mflags = u32(b, o + 4);
            const float tx = f32(b, o + 8), ty = f32(b, o + 12);
            const float nx = f32(b, o + 16), ny = f32(b, o + 20);
            const float cz = f32(b, o + 24);
            const float topx = f32(b, o + 28), topy = f32(b, o + 32);
            if (link_idx >= links.size()) return fail(why, "bnm1 link_idx out of range");
            if (has_prev && link_idx <= prev_idx) return fail(why, "bnm1 duplicate or unsorted link_idx");
            if (mflags == 0 || (mflags & ~kMetaValidMask) != 0) return fail(why, "bnm1 invalid meta_flags");
            if (!(std::isfinite(tx) && std::isfinite(ty) && std::isfinite(nx) && std::isfinite(ny) &&
                  std::isfinite(cz) && std::isfinite(topx) && std::isfinite(topy)))
                return fail(why, "bnm1 non-finite float");
            if ((mflags & kMetaLadderCatch) != 0) {
                if ((mflags & kMetaTargetConvergent) == 0)
                    return fail(why, "bnm1 ladder catch without target_convergent");
                if (links[link_idx].kind != kCatch)
                    return fail(why, "bnm1 ladder catch on non-kCatch link");
                const double nlen = std::hypot(static_cast<double>(nx), static_cast<double>(ny));
                if (!(nlen >= 0.9 && nlen <= 1.1))
                    return fail(why, "bnm1 bad ladder normal length");
                const double terr = std::hypot(static_cast<double>(topx) - links[link_idx].land[0].x,
                                               static_cast<double>(topy) - links[link_idx].land[0].y);
                if (!(terr <= 1.0))
                    return fail(why, "bnm1 top_land mismatch");
            }
            parsed[link_idx] = LinkMeta{mflags, tx, ty, nx, ny, cz, topx, topy};
            has_prev = true;
            prev_idx = link_idx;
        }
        for (std::size_t i = 0; i < links.size(); ++i) {
            if (links[i].kind == kCatch && links[i].source == 2 && (parsed[i].meta_flags & kMetaLadderCatch) == 0)
                return fail(why, "bnm1 missing kCatch metadata");
        }
        link_meta.swap(parsed);
        has_bnm1 = true;
        bnm1_rows = nrows;
        return true;
    }

    bool verify_bnm1_absent_ok(std::string* why) const {
        for (std::size_t i = 0; i < links.size(); ++i) {
            if (links[i].kind == kCatch && links[i].source == 2)
                return fail(why, "missing required bnm1 sidecar for kCatch links");
        }
        return true;
    }

    // Every check areafile.read makes, in its order, plus the ones v2 makes possible without the floor.
    bool parse(const std::vector<std::uint8_t>& b, std::string* why);

    double signed_area(const Area& a) const {
        double s = 0.0;
        for (std::uint32_t i = 0; i < a.nv; ++i) {
            const std::uint32_t j = a.first + i, k = a.first + (i + 1) % a.nv;
            s += vx[j] * vy[k] - vx[k] * vy[j];
        }
        return 0.5 * s;
    }

    // Every turn of the outline is a left turn or straight (a reflex corner refuses), relative to the edges' lengths.
    bool convex(const Area& a) const {
        for (std::uint32_t i = 0; i < a.nv; ++i) {
            const std::uint32_t p = a.first + i, q = a.first + (i + 1) % a.nv, r = a.first + (i + 2) % a.nv;
            const double ax = vx[q] - vx[p], ay = vy[q] - vy[p], bx = vx[r] - vx[q], by = vy[r] - vy[q];
            const double la = std::sqrt(ax * ax + ay * ay), lb = std::sqrt(bx * bx + by * by);
            if (la < 1e-12 || lb < 1e-12) continue;
            if ((ax * by - ay * bx) / (la * lb) < -1e-6) return false;
        }
        return true;
    }

    // A point in a convex counter-clockwise outline, within tol of its edges.
    bool inside(const Area& a, double x, double y, double tol) const {
        for (std::uint32_t i = 0; i < a.nv; ++i) {
            const std::uint32_t j = a.first + i, k = a.first + (i + 1) % a.nv;
            const double ex = vx[k] - vx[j], ey = vy[k] - vy[j], len = std::sqrt(ex * ex + ey * ey);
            if (len < 1e-12) continue;
            if ((ex * (y - vy[j]) - ey * (x - vx[j])) / len < -tol) return false;
        }
        return true;
    }

    // areafile.impossible_portals, read the same way: along each portal's span a point every cell (numpy's linspace:
    // k / m, the last exactly 1), and at each the cells of each side within 1.5 cells of it, by the 3 x 3 addresses round
    // the point's own (rounded half to even); a portal whose sides meet NOWHERE within kLevel by any pair (two-way either
    // way, one-way going up) is impossible. Returns whether any is; *n how many, *first the first, its one-way flag and
    // its least height change.
    bool impossible_portals(std::size_t* n, std::size_t* first, int* one_out, double* dz_out) const {
        const double cell = h.cell, r2 = (1.5 * cell) * (1.5 * cell);
        std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> at;
        auto key = [](std::int64_t ix, std::int64_t iy) {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(ix)) << 32) | static_cast<std::uint32_t>(iy);
        };
        for (std::uint32_t k = 0; k < cells.size(); ++k)
            if (cells[k].area != kNoArea) at[key(cells[k].ix, cells[k].iy)].push_back(k);
        *n = 0;
        for (std::size_t i = 0; i < portals.size(); ++i) {
            const Portal& P = portals[i];
            const double p0x = P.p.x, p0y = P.p.y, p1x = P.q.x, p1y = P.q.y;
            const double len = std::sqrt((p1x - p0x) * (p1x - p0x) + (p1y - p0y) * (p1y - p0y));
            const long m = (std::max)(1L, static_cast<long>(std::ceil(len / cell)));
            const double step = 1.0 / static_cast<double>(m);
            bool judged = false, ok = false;
            double best = 0.0;
            bool have_best = false;
            std::vector<double> za, zb;
            for (long k = 0; k <= m && !ok; ++k) {
                const double t = k == m ? 1.0 : static_cast<double>(k) * step;
                const double x = p0x + (p1x - p0x) * t, y = p0y + (p1y - p0y) * t;
                const std::int64_t kx = static_cast<std::int64_t>(std::nearbyint(x / cell));
                const std::int64_t ky = static_cast<std::int64_t>(std::nearbyint(y / cell));
                za.clear(); zb.clear();
                for (int dx = -1; dx <= 1; ++dx)
                    for (int dy = -1; dy <= 1; ++dy) {
                        auto it = at.find(key(kx + dx, ky + dy));
                        if (it == at.end()) continue;
                        for (const std::uint32_t c : it->second) {
                            const std::uint32_t ar = cells[c].area;
                            if (ar != P.from && ar != P.to) continue;
                            const double ex = cells[c].ix * cell - x, ey = cells[c].iy * cell - y;
                            if (ex * ex + ey * ey > r2) continue;
                            (ar == P.from ? za : zb).push_back(cells[c].z);
                        }
                    }
                if (za.empty() || zb.empty()) continue;
                judged = true;
                for (const double a : za) {
                    for (const double c : zb) {
                        const double dz = c - a;
                        if (P.one_way == 0 ? std::fabs(dz) <= kLevel : dz <= kLevel) { ok = true; break; }
                        if (!have_best || std::fabs(dz) < std::fabs(best)) { best = dz; have_best = true; }
                    }
                    if (ok) break;
                }
            }
            if (judged && !ok && have_best) {
                if ((*n)++ == 0) { *first = i; *one_out = P.one_way; *dz_out = best; }
            }
        }
        return *n > 0;
    }

private:
    static bool fail(std::string* why, const std::string& w) { if (why) *why = w; return false; }
    // a v5 name: NUL-padded non-empty ASCII in 32 bytes (areafile's name_of)
    static bool name_of(const std::vector<std::uint8_t>& b, std::size_t o, std::string* out) {
        std::size_t n = 0;
        while (n < 32 && b[o + n] != 0) { if (b[o + n] >= 0x80) return false; ++n; }
        if (n == 0) return false;
        for (std::size_t i = n; i < 32; ++i) if (b[o + i] != 0) return false;
        out->assign(reinterpret_cast<const char*>(b.data() + o), n);
        return true;
    }
    static std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t o) { std::uint32_t v; std::memcpy(&v, b.data() + o, 4); return v; }
    static std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t o) { std::uint16_t v; std::memcpy(&v, b.data() + o, 2); return v; }
    static float f32(const std::vector<std::uint8_t>& b, std::size_t o) { float v; std::memcpy(&v, b.data() + o, 4); return v; }
    static V3 v3(const std::vector<std::uint8_t>& b, std::size_t o) { return V3{f32(b, o), f32(b, o + 4), f32(b, o + 8)}; }
};

#if !defined(BOTNAV_USE_SPLIT_TU) || defined(BOTNAV_TU_POLY_IMPL)
#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
bool AreaFile::parse(const std::vector<std::uint8_t>& b, std::string* why) {
    using namespace layout;
    *this = AreaFile();
    if (b.size() < 8) return fail(why, "shorter than a header");
    if (std::memcmp(b.data(), "BNA1", 4) != 0) return fail(why, "magic");
    h.version = u32(b, 4);
    if (h.version < 2 || h.version > kVersion)
        return fail(why, "version " + std::to_string(h.version) + ", this loader reads 2 to " + std::to_string(kVersion));
    const bool v5 = h.version >= 5, v6 = h.version >= 6;
    const std::size_t hs = v6 ? kHeader6 : v5 ? kHeader5 : kHeader, nt = v6 ? 9 : v5 ? 8 : 6;
    if (b.size() < hs + 4) return fail(why, "shorter than a header");
    const std::size_t area_row = v5 ? kArea5 : kArea;
    const std::size_t link_row = v6 ? kLink6 : v5 ? kLink5 : h.version >= 4 ? kLink4 : kLink;
    if (fnv1a(b.data(), hs) != u32(b, hs)) return fail(why, "header checksum");
    const char* m = reinterpret_cast<const char*>(b.data() + 8);
    h.map.assign(m, strnlen(m, 64));
    std::memcpy(h.bake, b.data() + 72, 32);
    std::memcpy(h.floor, b.data() + 104, 32);
    std::memcpy(h.asset, b.data() + 136, 32);
    h.cell = f32(b, 168);
    for (std::size_t i = 0; i < nt; ++i) { h.counts[i] = u32(b, 172 + 4 * i); h.fnvs[i] = u32(b, 172 + 4 * nt + 4 * i); }
    if (v6) std::memcpy(h.runup_model_sha, b.data() + 244, 32);
    const std::size_t rows[9] = {area_row, kVert, kPortal, link_row, kMember, kCell, kGroup5, kGametype5, kCorridorRow};
    std::size_t pos = hs + 4, start[9] = {};
    for (std::size_t i = 0; i < nt; ++i) {
        const std::uint64_t len = static_cast<std::uint64_t>(h.counts[i]) * rows[i];
        if (len > b.size() - pos) return fail(why, "a table is short");
        if (fnv1a(b.data() + pos, static_cast<std::size_t>(len)) != h.fnvs[i]) return fail(why, "a table's checksum");
        start[i] = pos;
        pos += static_cast<std::size_t>(len);
    }
    if (pos != b.size()) return fail(why, "bytes after the last table");
    if (!(h.cell > 0.0f)) return fail(why, "cell pitch");
    // v5's GROUPS and GAMETYPES (areafile.read's order and words): at most 16 groups, names unique, non-empty ASCII
    // NUL-padded; a gametype's active mask inside the groups and its reserved u16 zero; gametype names unique
    std::uint32_t full = 0;
    if (v5) {
        if (h.counts[6] > kMaxGroups)
            return fail(why, std::to_string(h.counts[6]) + " groups: a v5 file holds at most " + std::to_string(kMaxGroups));
        for (std::uint32_t i = 0; i < h.counts[6]; ++i) {
            std::string nm;
            if (!name_of(b, start[6] + i * kGroup5, &nm)) return fail(why, "group " + std::to_string(i) + ": its name is empty, not ASCII or not NUL-padded");
            h.groups.push_back(nm);
        }
        for (std::size_t i = 0; i < h.groups.size(); ++i)
            for (std::size_t j = i + 1; j < h.groups.size(); ++j)
                if (h.groups[i] == h.groups[j]) return fail(why, "a group name repeats");
        full = h.groups.size() >= 32 ? 0xFFFFFFFFu : ((1u << h.groups.size()) - 1u);
        for (std::uint32_t i = 0; i < h.counts[7]; ++i) {
            const std::size_t o = start[7] + i * kGametype5;
            std::string nm;
            if (!name_of(b, o, &nm)) return fail(why, "gametype " + std::to_string(i) + ": its name is empty, not ASCII or not NUL-padded");
            const std::uint16_t active = u16(b, o + 32), zero = u16(b, o + 34);
            if (zero != 0) return fail(why, "gametype " + std::to_string(i) + ": its reserved field is not zero");
            if (active & ~full) return fail(why, "gametype " + std::to_string(i) + ": its active mask names a group the file does not have");
            h.gametypes.emplace_back(nm, active);
        }
        for (std::size_t i = 0; i < h.gametypes.size(); ++i)
            for (std::size_t j = i + 1; j < h.gametypes.size(); ++j)
                if (h.gametypes[i].first == h.gametypes[j].first) return fail(why, "a gametype name repeats");
    }

    const std::uint32_t na = h.counts[0];
    areas.resize(na);
    for (std::uint32_t k = 0; k < na; ++k) {
        const std::size_t o = start[0] + k * area_row;
        Area& a = areas[k];
        a.region = u32(b, o); a.first = u32(b, o + 4); a.nv = u16(b, o + 8);
        a.stance = b[o + 10]; a.flags = b[o + 11]; a.rep = u32(b, o + 12);
        a.pa = f32(b, o + 16); a.pb = f32(b, o + 20); a.pc = f32(b, o + 24); a.dev = f32(b, o + 28);
        a.ncells = u32(b, o + 32);
        if (v5) { a.blocked_by = u16(b, o + 36); a.needs = u16(b, o + 38); }
    }
    vx.resize(h.counts[1]); vy.resize(h.counts[1]);
    for (std::uint32_t i = 0; i < h.counts[1]; ++i) {
        vx[i] = f32(b, start[1] + i * kVert); vy[i] = f32(b, start[1] + i * kVert + 4);
    }
    portals.resize(h.counts[2]);
    for (std::uint32_t i = 0; i < h.counts[2]; ++i) {
        const std::size_t o = start[2] + i * kPortal;
        Portal& p = portals[i];
        p.from = u32(b, o); p.to = u32(b, o + 4);
        p.p = v3(b, o + 8); p.q = v3(b, o + 20); p.one_way = b[o + 32];
    }
    links.resize(h.counts[3]);
    for (std::uint32_t i = 0; i < h.counts[3]; ++i) {
        const std::size_t o = start[3] + i * link_row;
        Link& L = links[i];
        L.kind = b[o]; L.d = b[o + 1]; L.piece = u16(b, o + 2);
        L.from_region = u32(b, o + 4); L.to_region = u32(b, o + 8);
        L.take[0] = v3(b, o + 12); L.take[1] = v3(b, o + 24); L.land[0] = v3(b, o + 36); L.land[1] = v3(b, o + 48);
        L.vmin = f32(b, o + 60); L.vmax = f32(b, o + 64); L.heading = f32(b, o + 68); L.reserved = f32(b, o + 72);
        // '<BBHII3f3f3f3fffffBBxxfIIfB3xI': air 23, first 24, count 25, time_s 26, source 27, record 28
        L.dmin = b[o + 76]; L.dmax = b[o + 77];
        L.air = f32(b, o + 80); L.first = u32(b, o + 84); L.count = u32(b, o + 88);
        L.time_s = f32(b, o + 92); L.source = b[o + 96]; L.record = u32(b, o + 100);
        if (h.version >= 4) { L.h1 = L.reserved; L.flags = b[o + 78]; L.margin = f32(b, o + 104); L.runup = f32(b, o + 108); }
        else L.h1 = L.heading;
        if (v5) {
            L.reason = b[o + 79]; L.vexit_min = f32(b, o + 112); L.vexit_max = f32(b, o + 116);
            L.blocked_by = u16(b, o + 120); L.needs = u16(b, o + 122); L.wait_ms = u16(b, o + 124); L.wait_up_ms = u16(b, o + 126);
        }
        if (v6) {
            L.line_rule = b[o + 128]; L.line_none_reason = b[o + 129];
            L.line_stick_fw = static_cast<std::int8_t>(b[o + 130]); L.line_flags = b[o + 131];
            L.line_lf = f32(b, o + 132); L.line_room = f32(b, o + 136); L.line_ahead = f32(b, o + 140);
            L.line_axis_yaw = f32(b, o + 144); L.line_entry_speed = f32(b, o + 148);
            L.line_speed_factor = f32(b, o + 152); L.line_time_s = f32(b, o + 156);
            L.line_start = v3(b, o + 160); L.line_start_area = u32(b, o + 172);
            L.line_corridor_first = u32(b, o + 176); L.line_corridor_count = u16(b, o + 180);
            L.line_reserved = u16(b, o + 182);
        }
    }
    members.resize(h.counts[4]);
    for (std::uint32_t i = 0; i < h.counts[4]; ++i) {
        const std::size_t o = start[4] + i * kMember;
        Member& M = members[i];
        M.from_cell = u32(b, o); M.to_cell = u32(b, o + 4); M.d = b[o + 8];
        M.take = v3(b, o + 12); M.land = v3(b, o + 24);
    }
    cells.resize(h.counts[5]);
    for (std::uint32_t i = 0; i < h.counts[5]; ++i) {
        const std::size_t o = start[5] + i * kCell;
        Cell& c = cells[i];
        c.ix = static_cast<std::int32_t>(u32(b, o)); c.iy = static_cast<std::int32_t>(u32(b, o + 4));
        c.z = f32(b, o + 8); c.area = u32(b, o + 12);
    }
    if (v6) {
        line_corridor_table.resize(h.counts[8]);
        for (std::uint32_t i = 0; i < h.counts[8]; ++i)
            line_corridor_table[i] = u32(b, start[8] + static_cast<std::size_t>(i) * kCorridorRow);
    }

    // the reference reader's checks
    std::vector<std::uint32_t> per(na, 0);
    bool seen_needs = false;
    for (const Cell& c : cells) {
        if (c.area == kNoArea) {       // v3: a cleared cell belongs to no area
            if (h.version < 3) return fail(why, "a cell with no area (0xFFFFFFFF) in a version 2 file");
            continue;
        }
        if (c.area >= na) return fail(why, "a cell's area is out of range");
        ++per[c.area];
    }
    for (std::uint32_t k = 0; k < na; ++k) {
        const Area& a = areas[k];
        const std::string at = "area " + std::to_string(k) + ": ";
        if (!(a.nv >= 3 && static_cast<std::uint64_t>(a.first) + a.nv <= vx.size())) return fail(why, at + "vertex range");
        if (!(signed_area(a) > 0.0)) return fail(why, at + "not counter-clockwise");
        // Stricter than areafile.read, which trusts the writer: point-in-area answers assume convexity.
        // Any corner count; collinear corners (a Recast-style merge leaves them) are allowed.
        if (!convex(a)) return fail(why, at + "not convex");
        // a CELL-LESS area (ncells 0) carries kRepNone for its
        // representative cell; position lookup never returns it, routes cross it by its portals. Any other rep, or
        // the sentinel on an area that holds cells, is refused.
        if (a.ncells == 0) {
            if (a.rep != kRepNone) return fail(why, at + "a cell-less area's representative cell is not the sentinel");
            if (per[k] != 0) return fail(why, at + "cell count");
        } else {
            if (a.rep < cells.size() && cells[a.rep].area == kNoArea) return fail(why, at + "its representative cell is a cleared cell");
            if (a.rep >= cells.size() || cells[a.rep].area != k) return fail(why, at + "its representative cell is in another area");
            if (per[k] != a.ncells) return fail(why, at + "cell count");
        }
        if (a.stance > 3) return fail(why, at + "stance");
        // flags bits 0-1: the support class (0 unknown, 1 stop-safe, 2 conditional, 3 transit-only);
        // bit 2 (v4): NO-STAND, a set-down SETTLES area: routed through, never a Q5 answer;
        // bits 3-4 (T4 v4+): water-tier tags (Spec 4); remaining high bits reserved.
#ifdef BOTNAV_GAME_T4
        if (h.version >= 4 ? (a.flags & 0xE0) : (a.flags & 0xFC))
            return fail(why, at + (h.version >= 4 ? "flags bits 5-7 are reserved for tags, not in this format"
                                                   : "flags bits 2-7 are reserved for tags, not in this format"));
#else
        if (h.version >= 4 ? (a.flags & 0xF8) : (a.flags & 0xFC))
            return fail(why, at + (h.version >= 4 ? "flags bits 3-7 are reserved for tags, not in this format"
                                                   : "flags bits 2-7 are reserved for tags, not in this format"));
#endif
        if (v5) {
            if ((a.blocked_by | a.needs) & ~full) return fail(why, at + "a mask bit past the groups");
            if (seen_needs && a.needs == 0) return fail(why, at + "a needs-0 area after a needs area (needs-0 areas come first)");
            seen_needs = seen_needs || a.needs != 0;
        }
        if (a.ncells == 0) continue;     // no representative cell to test
        const Cell& r = cells[a.rep];
        if (!inside(a, r.ix * static_cast<double>(h.cell), r.iy * static_cast<double>(h.cell), 1e-3))
            return fail(why, at + "its representative cell is outside its polygon");
    }
    for (std::size_t i = 0; i < portals.size(); ++i) {
        const Portal& p = portals[i];
        if (!(p.from < na && p.to < na && p.from != p.to)) return fail(why, "portal " + std::to_string(i) + ": areas");
    }
    {
        std::size_t n = 0, first = 0;
        int one = 0;
        double dz = 0.0;
        if (impossible_portals(&n, &first, &one, &dz)) {
            char buf[200];
            std::snprintf(buf, sizeof(buf), "portal %zu: its two sides are more than %g u apart where they meet (%s, dz %.1f; %zu such)",
                          first, kLevel, one == 0 ? "two-way" : "one-way going up", dz, n);
            return fail(why, buf);
        }
    }
    // v6 helpers built once when v6: two-way portal lookup & live-cell spatial index for line_start_xyz Z check
    std::unordered_set<std::uint64_t> two_way;
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> live_addr;
    auto pair_key = [](std::uint32_t a, std::uint32_t c) {
        return (static_cast<std::uint64_t>(a) << 32) | static_cast<std::uint64_t>(c);
    };
    auto cell_key = [](std::int64_t ix, std::int64_t iy) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(ix)) << 32) | static_cast<std::uint32_t>(iy);
    };
    if (v6) {
        two_way.reserve(portals.size());
        for (const Portal& p : portals)
            if (p.one_way == 0) two_way.insert(pair_key(p.from, p.to));
        live_addr.reserve(cells.size());
        for (std::uint32_t k = 0; k < cells.size(); ++k)
            if (cells[k].area != kNoArea) live_addr[cell_key(cells[k].ix, cells[k].iy)].push_back(k);
    }
    auto area_ref_z = [&](std::uint32_t area_id, double x, double y, double z_hint, double* tol_out) {
        const double cell = static_cast<double>(h.cell);
        const double r2 = (1.5 * cell) * (1.5 * cell);
        const std::int64_t cx = static_cast<std::int64_t>(std::nearbyint(x / cell));
        const std::int64_t cy = static_cast<std::int64_t>(std::nearbyint(y / cell));
        bool found = false;
        double best_d2 = 0.0, best_dz = 0.0;
        std::uint32_t best_k = 0;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                auto it = live_addr.find(cell_key(cx + dx, cy + dy));
                if (it == live_addr.end()) continue;
                for (const std::uint32_t k : it->second) {
                    if (cells[k].area != area_id) continue;
                    const double ex = static_cast<double>(cells[k].ix) * cell - x;
                    const double ey = static_cast<double>(cells[k].iy) * cell - y;
                    const double d2 = ex * ex + ey * ey;
                    if (d2 > r2) continue;
                    const double dz = std::fabs(static_cast<double>(cells[k].z) - z_hint);
                    if (!found || d2 < best_d2 || (d2 == best_d2 && (dz < best_dz || (dz == best_dz && k < best_k)))) {
                        found = true; best_d2 = d2; best_dz = dz; best_k = k;
                    }
                }
            }
        }
        if (found) { *tol_out = kStepZ; return static_cast<double>(cells[best_k].z); }
        const Area& a = areas[area_id];
        *tol_out = (std::max)(kStepZ, static_cast<double>(a.dev) + kStepZ);
        return static_cast<double>(a.pa) * x + static_cast<double>(a.pb) * y + static_cast<double>(a.pc);
    };
    for (std::size_t i = 0; i < links.size(); ++i) {
        const Link& L = links[i];
        const std::string at = "link " + std::to_string(i) + ": ";
        if (!(L.count > 0 && static_cast<std::uint64_t>(L.first) + L.count <= members.size())) return fail(why, at + "member range");
        if (L.kind < kDrop || L.kind > kRunOff) return fail(why, at + "kind " + std::to_string(L.kind));
        if (!(L.time_s >= 0.0f && std::isfinite(L.time_s))) return fail(why, at + "time");
        if (L.source > (h.version >= 4 ? 2 : 1)) return fail(why, at + "source " + std::to_string(L.source));
        if (h.version >= 4) {
            if (!(L.vmin <= L.vmax)) return fail(why, at + "speed window (vmin above vmax)");
            if (!(std::isfinite(L.heading) && std::isfinite(L.h1) && L.heading <= L.h1 &&
                  static_cast<double>(L.h1) < static_cast<double>(L.heading) + 360.0))
                return fail(why, at + "heading range");
            if (!(std::isfinite(L.margin) && L.margin >= 0.0f)) return fail(why, at + "margin");
            if (!(std::isfinite(L.runup) && L.runup >= 0.0f)) return fail(why, at + "runup");
            if (!v5 && (L.flags & 0xF8)) return fail(why, at + "flags bits 3-7 are reserved");
        }
        if (v5) {
            if (L.flags & 0xC0) return fail(why, at + "flags bits 6-7 set");
            if ((L.flags & kLinkUpLanding) && !(L.flags & kLinkSlowdown)) return fail(why, at + "an up landing without the slowdown bit");
            if (L.reason > 3) return fail(why, at + "reason " + std::to_string(L.reason) + " is none of 1-3");
            if (((L.flags & kLinkRestOnly) != 0) != (L.reason != 0)) return fail(why, at + "the rest-only bit and its reason disagree");
            if (!(std::isfinite(L.vexit_min) && std::isfinite(L.vexit_max) && L.vexit_min >= 0.0f && L.vexit_min <= L.vexit_max &&
                  L.vexit_max <= 400.0f))
                return fail(why, at + "exit speed range");
            if (L.wait_up_ms > L.wait_ms) return fail(why, at + "wait_up_ms over wait_ms");
            if ((L.blocked_by | L.needs) & ~full) return fail(why, at + "a mask bit past the groups");
            // the cover invariant (areafile): a link's masks cover every member's area, so at runtime the
            // link alone decides it: A.blocked_by inside L.blocked_by, and A.needs 0 or L.needs a non-zero subset of it
            for (std::uint32_t j = L.first; j < L.first + L.count && j < members.size(); ++j) {
                for (const std::uint32_t c : {members[j].from_cell, members[j].to_cell}) {
                    if (c >= cells.size() || cells[c].area == kNoArea || cells[c].area >= na) continue;
                    const Area& A = areas[cells[c].area];
                    if ((A.blocked_by & ~L.blocked_by) || (A.needs != 0 && (L.needs == 0 || (L.needs & ~A.needs))))
                        return fail(why, at + "its masks do not cover a member's area " + std::to_string(cells[c].area));
                }
            }
        }
        for (std::uint32_t j = L.first; j < L.first + L.count; ++j) {
            const Member& M = members[j];
            if (M.from_cell >= cells.size() || M.to_cell >= cells.size()) return fail(why, at + "a member's cell is out of range");
            if (!(M.d < 8 || M.d == kTyped)) return fail(why, at + "a member's direction");
            if (cells[M.from_cell].area == kNoArea || cells[M.to_cell].area == kNoArea)
                return fail(why, at + "a member is on a cleared cell (no area)");
            if (areas[cells[M.from_cell].area].region != L.from_region) return fail(why, at + "a member leaves from another region");
            if (v6 && areas[cells[M.to_cell].area].region != L.to_region) return fail(why, at + "a member lands in another region");
        }
        if (v6) {
            const std::size_t lo = start[3] + i * link_row;
            for (std::size_t p = 184; p < 192; ++p)
                if (b[lo + p] != 0) return fail(why, at + "nonzero pad[8]");
            if (!(std::isfinite(L.vmin) && std::isfinite(L.vmax))) return fail(why, at + "speed window");
            if (!(std::isfinite(L.air) && L.air >= 0.0f)) return fail(why, at + "air");
            if (!(L.dmin <= L.dmax && L.dmax <= 99)) return fail(why, at + "damage bounds");
            if (L.line_rule > kLineRuleA) return fail(why, at + "invalid line_rule " + std::to_string(L.line_rule));
            if (((L.line_rule == 0) != (L.line_none_reason != 0)) || L.line_none_reason > 4)
                return fail(why, at + "line_rule / line_none_reason mismatch");
            if (L.line_stick_fw < -127) return fail(why, at + "invalid line_stick_fw");
            if ((L.line_flags & ~0x07u) != 0) return fail(why, at + "reserved line_flags");
            if (L.line_reserved != 0) return fail(why, at + "nonzero line_reserved");
            if (!(std::isfinite(L.line_lf) && L.line_lf >= 0.0f &&
                  std::isfinite(L.line_room) && L.line_room >= 0.0f &&
                  std::isfinite(L.line_ahead) && L.line_ahead >= 0.0f &&
                  std::isfinite(L.line_entry_speed) && L.line_entry_speed >= 0.0f))
                return fail(why, at + "invalid line_lf/room/ahead/entry_speed");
            if (!(std::isfinite(L.line_speed_factor) && L.line_speed_factor > 0.0f))
                return fail(why, at + "invalid line_speed_factor");
            if (!(std::isfinite(L.line_axis_yaw) && L.line_axis_yaw >= 0.0f && L.line_axis_yaw < 360.0f))
                return fail(why, at + "invalid line_axis_yaw");
            if (!(std::isnan(L.line_time_s) || (std::isfinite(L.line_time_s) && L.line_time_s >= 0.0f)))
                return fail(why, at + "invalid line_time_s");
            if (L.line_rule == kLineRuleNone) {
                if (L.line_start_area != kNoArea || L.line_corridor_first != 0 || L.line_corridor_count != 0)
                    return fail(why, at + "line_rule=0 must have NO_AREA and empty corridor");
                if (!(L.line_start.x == 0.0 && L.line_start.y == 0.0 && L.line_start.z == 0.0))
                    return fail(why, at + "line_rule=0 must have zero line_start_xyz");
                if (L.line_speed_factor != 1.0f || L.line_entry_speed != 0.0f || (L.line_flags & kLineFlagStepCrossed) != 0)
                    return fail(why, at + "line_rule=0 must have speed_factor=1.0, entry_speed=0, step_crossed=0");
            } else {
                if (L.line_lf < 12.0f || L.line_room < 12.0f || L.line_entry_speed <= 1.0f)
                    return fail(why, at + "active line invalid lf/room/entry_speed");
                if (((L.line_flags & kLineFlagWantSprint) != 0) != (L.line_rule == kLineRuleA))
                    return fail(why, at + "line_rule disagrees with WANT_SPRINT flag");
                if (L.line_start_area >= na) return fail(why, at + "line_start_area out of range");
                if (!(std::isfinite(L.line_start.x) && std::isfinite(L.line_start.y) && std::isfinite(L.line_start.z)))
                    return fail(why, at + "non-finite line_start_xyz");
                if (!inside(areas[L.line_start_area], L.line_start.x, L.line_start.y, 1e-3))
                    return fail(why, at + "line_start_xyz outside line_start_area");
                double tol_z = kStepZ;
                const double ref_z = area_ref_z(L.line_start_area, L.line_start.x, L.line_start.y, L.line_start.z, &tol_z);
                if (!(std::fabs(L.line_start.z - ref_z) <= tol_z))
                    return fail(why, at + "line_start_xyz z deviates from line_start_area");
                if (static_cast<std::uint64_t>(L.line_corridor_first) + static_cast<std::uint64_t>(L.line_corridor_count) >
                    line_corridor_table.size())
                    return fail(why, at + "corridor slice out of range");
                auto check_cover = [&](std::uint32_t aid) {
                    const Area& A = areas[aid];
                    return !((A.blocked_by & ~L.blocked_by) || (A.needs != 0 && (L.needs == 0 || (L.needs & ~A.needs))));
                };
                if (!check_cover(L.line_start_area))
                    return fail(why, at + "its masks do not cover line_start_area " + std::to_string(L.line_start_area));
                const std::uint32_t from_area = cells[members[L.first].from_cell].area;
                if (L.line_start_area == from_area) {
                    if (L.line_corridor_count != 0 || L.line_corridor_first != 0)
                        return fail(why, at + "same-area line must have empty corridor");
                } else {
                    if (L.line_corridor_count < 1) return fail(why, at + "cross-area line must have corridor_count >= 1");
                    const std::uint32_t last_a = line_corridor_table[L.line_corridor_first + L.line_corridor_count - 1];
                    if (last_a != from_area) return fail(why, at + "corridor does not end at from_area");
                    std::unordered_set<std::uint32_t> seen;
                    seen.reserve(static_cast<std::size_t>(L.line_corridor_count) + 1);
                    seen.insert(L.line_start_area);
                    std::uint32_t prev = L.line_start_area;
                    for (std::uint32_t ci = 0; ci < L.line_corridor_count; ++ci) {
                        const std::uint32_t nxt = line_corridor_table[L.line_corridor_first + ci];
                        if (nxt >= na) return fail(why, at + "corridor area out of range");
                        if (!seen.insert(nxt).second) return fail(why, at + "duplicate/cycle area in corridor");
                        if (!two_way.count(pair_key(prev, nxt)))
                            return fail(why, at + "corridor step is not a two-way portal");
                        if (!check_cover(nxt))
                            return fail(why, at + "its masks do not cover corridor area " + std::to_string(nxt));
                        prev = nxt;
                    }
                }
            }
        }
    }
    link_meta.assign(links.size(), LinkMeta{});
    has_bnm1 = false;
    bnm1_rows = 0;
    bnm1_degraded = false;
    bnm1_warn.clear();
    return true;
}

#endif  // !BOTNAV_USE_SPLIT_TU || BOTNAV_TU_POLY_IMPL

// ------------------------------------------------------------------ the answers
struct Projection {
    bool ok = false;
    std::uint32_t cell = 0, area = 0;
    double z = 0, dz = 0;
};

enum Via : std::uint8_t { kViaNone = 0, kViaWalk = 1, kViaLink = 2, kViaLine = 3 };

struct Edge { std::uint32_t to; std::uint8_t via; std::uint32_t idx; double cost; };   // idx: portal or link pair
struct LinkPair { std::uint32_t link, from_area, to_area; std::vector<V3> take, land; };
struct PathStep { std::uint32_t area; std::uint8_t via; std::uint32_t idx; };          // the edge taken FROM area

struct Stretch {
    bool link = false;
    bool is_line = false;                // Stage 1b: forced straight run-up stretch (line_start -> take)
    std::vector<V3> pts;                 // walk: the funnel's steer points (start first)
    std::vector<std::size_t> ports;      // walk: each point's port (0 the start, i the span into areas[i], n+1 the end)
    std::vector<std::uint8_t> lead_mask; // walk: 1 for synthetic pre-portal lead-in points (never a step_portal), 0 else
    std::vector<std::uint32_t> areas;    // walk: the stretch's corridor
    std::vector<std::pair<V3, V3>> spans;  // walk: the portal spans funnelled through (span i leads into areas[i + 1])
    std::uint32_t pair = 0;              // link: the link pair taken
    V3 take, land;                       // link: the member point the route chose, and its landing
};

// One thing Q3 can answer, in route order: a walk point (not a stretch's start) or a link.
constexpr long long kNever = (std::numeric_limits<long long>::max)();
struct Target {
    bool link = false;
    std::size_t stretch = 0, point = 0;  // its steer stretch, and the point within a walk stretch
    long long leads_into = 0;            // the route position of the area it leads into; kNever for the goal
};

struct Route {
    bool found = false;
    std::string why;
    double cost = 0, length = 0;          // length: the steered path's (the funnel), for Q3
    double plan_length = 0;               // Q2's answer: the plan's polyline through its nodes (planner.route's length)
    Projection from, to;
    std::vector<PathStep> path;
    std::vector<Stretch> steer;
    std::vector<Target> targets;         // what Q3 answers, in order (index_targets)
    std::vector<std::uint32_t> order;    // every walk stretch's corridor areas, concatenated: the route positions
    std::vector<std::size_t> base;       // each steer stretch's first route position (a link: its landing area's)
    std::size_t cursor = 0;              // route_next's place in targets
};

// THE PLAN BUDGET (milestone 2's starting value): at most budget_us of searching (Q2 plans and Q4
// trees) per server frame. A call past it is refused with "plan budget" and counted. The caller says which frame it
// is (the DLL reads the game's level.time); tick() returns true when the frame that just ended deferred anything,
// with its numbers, so the defer is printed once per frame and never per call.
struct PlanBudget {
    struct Ended { std::int64_t frame; long long used_us; int plans, deferred; };
    long long budget_us = 10000;
    std::int64_t frame = std::numeric_limits<std::int64_t>::min();
    long long used_us = 0;
    int plans = 0, deferred = 0;
    long long total_deferred = 0, frames_deferring = 0;
    std::uint64_t prev_deferred_mask = 0ull;
    std::uint64_t cur_deferred_mask = 0ull;
    int rr_cursor = 0;
    bool tick(std::int64_t now, Ended* ended) {
        if (now == frame) return false;
        const bool report = deferred > 0;
        if (report) { ++frames_deferring; if (ended) *ended = Ended{frame, used_us, plans, deferred}; }
        prev_deferred_mask = cur_deferred_mask;
        cur_deferred_mask = 0ull;
        frame = now; used_us = 0; plans = 0; deferred = 0;
        return report;
    }
    bool allow() const { return used_us < budget_us; }
    void spent(long long us) { used_us += us; ++plans; }
    void defer() { ++deferred; ++total_deferred; }
    void defer_slot(int slot) {
        defer();
        if (slot >= 0 && slot < 64) {
            cur_deferred_mask |= (1ull << static_cast<unsigned>(slot));
            rr_cursor = slot;
        }
    }
    // Deferred-first round-robin order over [0..n-1] (Spec 3 Pillar D.1: zero high-slot starvation).
    int build_rr_order(int n, int* out) const {
        if (n <= 0 || !out) return 0;
        if (n > 64) n = 64;
        const int start = ((rr_cursor % n) + n) % n;
        int w = 0;
        for (int k = 0; k < n; ++k) {
            const int s = (start + k) % n;
            if ((prev_deferred_mask & (1ull << static_cast<unsigned>(s))) != 0ull) out[w++] = s;
        }
        for (int k = 0; k < n; ++k) {
            const int s = (start + k) % n;
            if ((prev_deferred_mask & (1ull << static_cast<unsigned>(s))) == 0ull) out[w++] = s;
        }
        return w;
    }
};

// Why Q3 moved on from a target (the print names the rule, so 16 u / 48 u are tuned per rule).
enum ArriveRule { kByDistance = 1, kBeyondPortal = 2, kLandingArea = 3, kLaterStretch = 4 };
inline const char* rule_name(int r) {
    static const char* names[] = {"?", "distance", "beyond-portal", "landing-area", "later-stretch"};
    return r >= 1 && r <= 4 ? names[r] : "?";
}
struct Advance { std::size_t target; bool link; int rule; double dist, dz; };

// Q3's per-pass answer (API: [0] | [1, point, area, stance] |
// [2, link, kind, takeoff, yaw, speed, speed_lo, speed_hi, runup, press_in, landing, stance, record]).
struct Next {
    enum Kind { kDone, kWalk, kLink, kNone } kind = kNone;
    V3 point;                            // walk: steer point; link: takeoff point
    V3 land;                             // link: landing point
    std::uint32_t area = 0;              // walk: the area the point is in or enters
    int stance = 1;                      // 1 stand, 2 crouch, 3 prone: the most restrictive up to the point
    std::uint32_t link = 0;              // link: the link id (row in the file)
    int link_kind = 0;
    double yaw = 0, speed = 0, speed_lo = 0, speed_hi = 0, runup = 0, press_in = 0;
    long record = -1;                    // link: the asset record of a typed move (source 1), else -1
    std::string why;
    std::vector<Advance> advances;       // what this call moved on from, and why (the walker prints them)
};

class Planner {
public:
    AreaFile f;
    std::vector<std::vector<Edge>> edges;
    std::vector<LinkPair> pairs;
    std::vector<float> pair_best_vmax_;    // per pair: the most vmax among the links joining its areas (opts 6/7)

    bool load(const std::string& path, std::string* why, bool mutant_nolinks = false, std::uint16_t active = 0) {
        if (!f.load(path, why)) return false;
        line_specs_.clear();
        apply_active(active);
        build(mutant_nolinks);
        return true;
    }

    // The glue's load: a v5 file is read under g_gametype's active mask, the mask its GAMETYPES row names; a
    // gametype the file does not list is refused, never guessed. A v2-v4 file has no masks and loads as it did.
    bool load_for(const std::string& path, const std::string& gametype, std::string* why,
                  bool usermap_compat = false) {
        if (!f.load(path, why, usermap_compat)) return false;
        line_specs_.clear();
        std::uint16_t active = 0;
        if (f.h.version >= 5) {
            bool found = false;
            for (const auto& g : f.h.gametypes)
                if (g.first == gametype) { active = g.second; found = true; break; }
            if (!found) {
                if (why) *why = "gametype [" + gametype + "] is not in the file's GAMETYPES";
                f = AreaFile();
                return false;
            }
        }
        apply_active(active);
        build(false);
        return true;
    }

    // v5 under an active mask, as planner.py reads it: a row is ABSENT iff (blocked_by & active) != 0, or
    // needs != 0 and (needs & active) == 0. An absent area's cells take no area (never a Q1 answer, in no Q5 list), a
    // portal touching one is left out (the rest keep their table order), and an absent link, or one with a member cell
    // in an absent area, keeps its file index but makes no pair. The loader's cover invariant makes the member rule
    // redundant on any file it accepts; it stays for parity with the reference.
    static bool row_absent(std::uint16_t blocked_by, std::uint16_t needs, std::uint16_t active) {
        return (blocked_by & active) != 0 || (needs != 0 && (needs & active) == 0);
    }
    std::uint16_t active() const { return active_; }
    long step_fallbacks() const { return step_fallbacks_; }
    std::size_t absent_areas() const { return absent_areas_; }
    std::uint32_t filtered_kcatch_links() const { return filtered_kcatch_; }
    void apply_active(std::uint16_t active) {
        active_ = active;
        absent_areas_ = 0;
        link_absent_.assign(f.links.size(), false);
        if (f.h.version < 5) return;
        std::vector<bool> gone(f.areas.size(), false);
        for (std::size_t k = 0; k < f.areas.size(); ++k)
            if (row_absent(f.areas[k].blocked_by, f.areas[k].needs, active)) { gone[k] = true; ++absent_areas_; }
        if (!absent_areas_) {
            for (std::size_t i = 0; i < f.links.size(); ++i)
                link_absent_[i] = row_absent(f.links[i].blocked_by, f.links[i].needs, active);
            return;
        }
        for (Cell& c : f.cells)
            if (c.area != kNoArea && gone[c.area]) c.area = kNoArea;
        std::vector<Portal> kept;
        kept.reserve(f.portals.size());
        for (const Portal& p : f.portals)
            if (!gone[p.from] && !gone[p.to]) kept.push_back(p);
        f.portals.swap(kept);
        for (std::size_t i = 0; i < f.links.size(); ++i) {
            const Link& L = f.links[i];
            bool absent = row_absent(L.blocked_by, L.needs, active);
            for (std::uint32_t j = L.first; !absent && j < L.first + L.count; ++j)
                absent = f.cells[f.members[j].from_cell].area == kNoArea || f.cells[f.members[j].to_cell].area == kNoArea;
            link_absent_[i] = absent;
        }
    }

    void build(bool mutant_nolinks) {
        const std::size_t na = f.areas.size();
        edges.assign(na, {});
        pairs.clear();
        filtered_kcatch_ = 0;
        for (std::uint32_t i = 0; i < f.portals.size(); ++i)
            edges[f.portals[i].from].push_back(Edge{f.portals[i].to, kViaWalk, i, 0.0});
        for (std::uint32_t i = 0; i < f.links.size(); ++i) {
            const Link& L = f.links[i];
            if (i < link_absent_.size() && link_absent_[i]) continue;   // v5: absent under the active mask
            if (f.bnm1_degraded && L.source == 2u && L.kind == kCatch) {
                ++filtered_kcatch_;
                continue;
            }
            std::vector<LinkPair> mine;   // in the order members first make each (from, to) pair
            for (std::uint32_t j = L.first; j < L.first + L.count; ++j) {
                const Member& M = f.members[j];
                const std::uint32_t a = f.cells[M.from_cell].area, b = f.cells[M.to_cell].area;
                LinkPair* lp = nullptr;
                for (LinkPair& x : mine) if (x.from_area == a && x.to_area == b) { lp = &x; break; }
                if (!lp) { mine.push_back(LinkPair{i, a, b, {}, {}}); lp = &mine.back(); }
                lp->take.push_back(M.take);
                lp->land.push_back(M.land);
            }
            for (LinkPair& x : mine) {
                if (x.from_area == x.to_area) continue;
                pairs.push_back(std::move(x));
                if (!mutant_nolinks)
                    edges[pairs.back().from_area].push_back(
                        Edge{pairs.back().to_area, kViaLink, static_cast<std::uint32_t>(pairs.size() - 1),
                             static_cast<double>(L.time_s)});
            }
        }
        // opts bits 6/7: each pair's fastest sibling, the most vmax among the links joining its (from, to) areas
        pair_best_vmax_.assign(pairs.size(), 0.0f);
        {
            std::map<std::pair<std::uint32_t, std::uint32_t>, float> best;
            for (const LinkPair& lp : pairs) {
                float& b = best[{lp.from_area, lp.to_area}];
                b = (std::max)(b, f.links[lp.link].vmax);
            }
            for (std::size_t i = 0; i < pairs.size(); ++i) pair_best_vmax_[i] = best[{pairs[i].from_area, pairs[i].to_area}];
        }
        // Q1's address index: (ix, iy) ascending, then the cell's own index, as the reference's lists
        addr_.resize(f.cells.size());
        for (std::uint32_t i = 0; i < f.cells.size(); ++i) addr_[i] = Addr{f.cells[i].ix, f.cells[i].iy, i};
        std::sort(addr_.begin(), addr_.end(), [](const Addr& a, const Addr& b) {
            if (a.ix != b.ix) return a.ix < b.ix;
            if (a.iy != b.iy) return a.iy < b.iy;
            return a.cell < b.cell;
        });
        entry_.assign(na, std::pair<V3, V3>{});
        last_mutant_nolinks_ = mutant_nolinks;
        build_nodes(mutant_nolinks);
        rt_ = Tree{};
        qt_ = Tree{};
        tree_valid_ = false;
        searches = 0;
        route_searches = 0;
        route_cap_fallbacks = 0;
        last_search_pops = 0;
        last_first_cap = 0;
        area_cells_.assign(na, {});            // Q5: each area's cells in cell index order
        for (std::uint32_t k = 0; k < f.cells.size(); ++k)
            if (f.cells[k].area != kNoArea) area_cells_[f.cells[k].area].push_back(k);
        for (auto& L : layers_) L.clear();      // Q12: a new file starts with no costs
        ++layer_gen_;
        extra_.clear();
        extra_stamp_.clear();
        extra_touched_.clear();
        extra_gen_ = 0;
        extra_on_ = false;
        extra_fn_ = nullptr;
        extra_user_ = nullptr;
    }

    // PORTAL NODES (planner.py build_nodes), numbered in this order: each directed
    // portal in table order, its points along the span from p (the two ends pulled in by kBodyR, the middle, and a
    // point every kSpacing u between the ends; only the middle when the span is 2 x kBodyR or shorter), each an EXIT
    // of the area it leaves and an ENTRY of the area it enters. Then each link pair, each member: its takeoff (an exit
    // of the pair's from-area whose one edge is the link at its time_s) and its landing (an entry of the to-area).
    // VH, the heuristic's speed: the largest of 285 and every member's own plan speed, so h never overestimates.
    static constexpr double kBodyR = 15.0, kSpacing = 64.0;
    static constexpr double kMinLineLen = 12.0, kWallInset = 1.0, kPortalHitTol = 0.5;
    static constexpr int kMaxLineHops = 16;
    enum NodeKind : std::uint8_t { kNodeWalk = 0, kNodeTakeoff = 1, kNodeLanding = 2, kNodeLineStart = 3 };
    struct Node {
        V3 pt;
        std::uint8_t kind;
        std::uint32_t idx;          // walk: portal; takeoff/landing: link pair; line_start: line_edges_ index
        std::uint32_t member;       // takeoff, landing, line_start: member in pair; walk: 1 if left half (t <= 0.5)
        std::int64_t entry_area;    // the area this node is an entry of, or -1 (takeoff, line_start)
        std::int64_t link_to;       // takeoff: landing node; line_start: takeoff node; else -1
        double link_time;           // takeoff: link's time_s; line_start: t_line
    };
    // Stage 1b: dual-source run-up specification (accepts either pre-baked LINK6 geometry or
    // on-the-fly v5 fallback). Kept OFF by default (line_start_enabled_ == false) so default routing is bit-identical.
    struct LineSpec {
        double axis_x = 0.0, axis_y = 0.0;
        double entry_speed = 0.0;
        double lf = 0.0;
        double time_s = std::numeric_limits<double>::quiet_NaN();   // NaN => interim Le / entry_speed
        bool rest_only = false;
        bool has_baked_geom = false;
        bool step_crossed = false;
        V3 baked_start{};
        std::uint32_t baked_area = kNoArea;
        std::vector<std::uint32_t> baked_corridor;   // forward order: [line_area, ..., from_area]
        std::vector<std::uint32_t> baked_portals;    // forward portal indices in f.portals
    };
    struct LineEdge {
        std::uint32_t nt = 0;
        std::uint32_t pair = 0;
        std::uint32_t member = 0;
        std::uint32_t line_area = 0;
        V3 start{}, take{};
        double le = 0.0;
        double room = 0.0;
        double t_line = 0.0;
        std::uint32_t cor_first = 0, cor_count = 0;
        std::uint32_t port_first = 0, port_count = 0;
        bool step_crossed = false;
    };
    std::vector<Node> nodes;
    std::vector<LineEdge> line_edges;
    std::vector<std::uint32_t> line_corridor;
    std::vector<std::uint32_t> line_portals;
    double VH = kSprint;
    long searches = 0;

    bool line_start_enabled() const { return line_start_enabled_; }
    bool crouch_cost_enabled() const { return crouch_cost_enabled_; }
    void set_crouch_cost_enabled(bool on) {
        if (crouch_cost_enabled_ == on) return;
        crouch_cost_enabled_ = on;
        edge_at_.clear(); edge_to_.clear(); edge_w_.clear();
        rt_ = Tree{}; qt_ = Tree{}; tree_valid_ = false;
    }
    double area_walk_speed(std::uint32_t area) const {
#ifdef POLY_MUTANT_NO_CROUCH_COST
        (void)area;
        return kRun;
#else
        return (crouch_cost_enabled_ && area < f.areas.size() && stance_of(f.areas[area].stance) >= 2)
            ? kCrouch : kRun;
#endif
    }
    double crouch_enter_penalty(std::int64_t from_area, std::int64_t to_area) const {
#ifdef POLY_MUTANT_NO_CROUCH_ENTER_PENALTY
        (void)from_area; (void)to_area;
        return 0.0;
#else
        if (!crouch_cost_enabled_ || from_area < 0 || to_area < 0) return 0.0;
        const std::size_t fa = static_cast<std::size_t>(from_area);
        const std::size_t ta = static_cast<std::size_t>(to_area);
        if (fa >= f.areas.size() || ta >= f.areas.size()) return 0.0;
        return (stance_of(f.areas[fa].stance) < 2 && stance_of(f.areas[ta].stance) >= 2)
            ? kCrouchEnterPenaltyS : 0.0;
#endif
    }
    void set_line_specs(std::unordered_map<std::uint32_t, LineSpec> specs) {
        line_specs_ = std::move(specs);
        if (line_start_enabled_ && !f.areas.empty()) {
            build_nodes(last_mutant_nolinks_);
            rt_ = Tree{}; qt_ = Tree{}; tree_valid_ = false;
        }
    }
    void set_line_start_enabled(bool on, bool native_v5_fallback = true) {
        if (line_start_enabled_ == on && line_start_native_fallback_ == native_v5_fallback) return;
        line_start_enabled_ = on;
        line_start_native_fallback_ = native_v5_fallback;
        if (!f.areas.empty()) {
            build_nodes(last_mutant_nolinks_);
            rt_ = Tree{}; qt_ = Tree{}; tree_valid_ = false;
        }
    }
    static bool make_native_line_spec(const Link& L, LineSpec* out) {
        if (L.flags & kLinkRestOnly) return false;
        const double vmin = static_cast<double>(L.vmin);
        const double vmax = static_cast<double>(L.vmax);
        const double runup = static_cast<double>(L.runup);
        if (runup <= 0.0 && vmin <= 10.0) return false;
        double yaw = std::fmod((static_cast<double>(L.heading) + static_cast<double>(L.h1)) * 0.5, 360.0);
        if (yaw < 0.0) yaw += 360.0;
        const double rad = yaw * (3.14159265358979323846 / 180.0);
        double tspd = 0.0;
        if (vmax > 195.0 && vmin <= 285.0) {
            tspd = (vmax >= 260.0 && (vmin > 190.0 || runup >= 64.0)) ? kSprint : (std::max)(kRun, vmin);
            if (vmax > 1.0) tspd = (std::min)(tspd, vmax);
        } else {
            tspd = vmax > 1.0 ? (std::max)(vmin, (std::min)(vmax, kRun)) : (std::max)(vmin, kRun);
        }
        if (tspd <= 1.0) return false;
        const double base = tspd > 195.0 ? 96.0 : 64.0;
        *out = LineSpec{};
        out->axis_x = std::cos(rad);
        out->axis_y = std::sin(rad);
        out->entry_speed = tspd;
        out->lf = (std::max)(base, runup);
        out->time_s = std::numeric_limits<double>::quiet_NaN();
        out->rest_only = false;
        return true;
    }
    long route_searches = 0;    // Q2 and Q13 searches made; a refusal before the search makes none
    long route_cap_fallbacks = 0;  // route() searches that hit the A* pop cap and ran fast closed-set fallback
    std::uint32_t last_search_pops = 0;  // pops in the last route() search (diagnostic / test)
    std::uint32_t last_first_cap = 0;    // first-pass pop cap used in the last route() search (diagnostic / test)
    std::uint32_t search_pop_cap_override = 0;  // 0 = default auto caps; non-zero = force pop cap in tests
    // (2) stored in-area edges: OFF by default. Measured back to back on the final floors, they were no faster on
    // Rust and 10-15% slower on Highrise (memory traffic outweighs the sqrt saved), for 2.4 / 4.5 MB. Same answers.
    bool stored_edges = false;              // Q4 trees built (one per from-point)

    // Python's float floor division (CPython float_floor_div), so k is the reference's own k at every boundary.
    static double py_floordiv(double vx, double wx) {
        double mod = std::fmod(vx, wx);
        double div = (vx - mod) / wx;
        if (mod != 0.0) {
            if ((wx < 0) != (mod < 0)) { mod += wx; div -= 1.0; }
        }
        double floordiv;
        if (div != 0.0) {
            floordiv = std::floor(div);
            if (div - floordiv > 0.5) floordiv += 1.0;
        } else {
            floordiv = std::copysign(0.0, vx / wx);
        }
        return floordiv;
    }

    void build_nodes(bool mutant_nolinks) {
        const std::size_t na = f.areas.size();
        nodes.clear();
        exits_.assign(na, {});
        entries_.assign(na, {});
        for (std::uint32_t i = 0; i < f.portals.size(); ++i) {
            const Portal& P = f.portals[i];
            const double L = dist2d(P.q, P.p);
            std::set<double> ts;
            if (L <= 2 * kBodyR) {
                ts.insert(0.5);
            } else {
                const double s0 = kBodyR / L, s1 = 1.0 - kBodyR / L;
                const long long k = static_cast<long long>(py_floordiv((s1 - s0) * L, kSpacing));
                ts.insert(s0); ts.insert(0.5); ts.insert(s1);
                for (long long j = 1; j <= k; ++j)
                    ts.insert(s0 + (s1 - s0) * static_cast<double>(j) / static_cast<double>(k + 1));
            }
            for (double t : ts) {
                const std::uint32_t n = static_cast<std::uint32_t>(nodes.size());
                const std::uint32_t left_half = (t <= 0.5) ? 1u : 0u;
                nodes.push_back(Node{V3{P.p.x + (P.q.x - P.p.x) * t, P.p.y + (P.q.y - P.p.y) * t, P.p.z + (P.q.z - P.p.z) * t},
                                     kNodeWalk, i, left_half, static_cast<std::int64_t>(P.to), -1, 0.0});
                exits_[P.from].push_back(n);
                entries_[P.to].push_back(n);
            }
        }
        VH = kSprint;
        // the control (mutant_nolinks): no link nodes at all (planner.agreement's drop_links)
        for (std::uint32_t pi = 0; !mutant_nolinks && pi < pairs.size(); ++pi) {
            const LinkPair& lp = pairs[pi];
            const double ts_ = static_cast<double>(f.links[lp.link].time_s);
            for (std::uint32_t j = 0; j < lp.take.size(); ++j) {
                const std::uint32_t nt = static_cast<std::uint32_t>(nodes.size());
                nodes.push_back(Node{lp.take[j], kNodeTakeoff, pi, j, -1, static_cast<std::int64_t>(nt + 1), ts_});
                const std::uint32_t nl = static_cast<std::uint32_t>(nodes.size());
                nodes.push_back(Node{lp.land[j], kNodeLanding, pi, j, static_cast<std::int64_t>(lp.to_area), -1, 0.0});
                exits_[lp.from_area].push_back(nt);
                entries_[lp.to_area].push_back(nl);
                if (ts_ > 1e-9) VH = (std::max)(VH, dist2d(lp.take[j], lp.land[j]) / ts_);
            }
        }
        line_edges.clear();
        line_corridor.clear();
        line_portals.clear();
        if (line_start_enabled_ && !mutant_nolinks) build_line_start_nodes();
        build_slivers();
        edge_at_.clear(); edge_to_.clear(); edge_w_.clear();   // (2) is built on first use, only if switched on
        build_reach(mutant_nolinks);
    }

    // 59-map narrow tightrope sliver penalty (Wasteland 1u concrete-lip highway & similar PLAYERCLIP slivers):
    // strictly targets long wall/cliff-bounded tightrope beams (min convex breadth <= 12 u, max edge >= 48 u,
    // walkable portal perimeter share < 30%) and pinch portals (< 14 u) entering/connecting narrow slivers,
    // leaving every >= 32 u doorway AND open-field terrain strips / tiny 1-cell corner triangles 100% untouched!
#ifdef POLY_MUTANT_SLIVER_PENALIZES_DOORWAY
    static constexpr double kSliverAreaMaxExtentU = 40.0;
    static constexpr double kSliverPortalMaxWidthU = 40.0;
#else
    static constexpr double kSliverAreaMaxExtentU = 12.0;
    static constexpr double kSliverPortalMaxWidthU = 14.0;
#endif
    static constexpr double kSliverBeamMinLenU = 48.0;
    static constexpr double kSliverMaxOpenRatio = 0.30;
    static constexpr double kSliverPenaltyS = 4.0;

    bool sliver_penalty_enabled() const { return sliver_penalty_enabled_; }
    void set_sliver_penalty_enabled(bool on) {
        if (sliver_penalty_enabled_ == on) return;
        sliver_penalty_enabled_ = on;
        rt_ = Tree{}; qt_ = Tree{}; tree_valid_ = false;
    }
    bool is_sliver_area(std::uint32_t a) const { return a < sliver_area_.size() && sliver_area_[a] != 0u; }
    bool is_sliver_portal(std::uint32_t p) const { return p < sliver_portal_.size() && sliver_portal_[p] != 0u; }

    // Exact rotation-invariant minimum width (breadth) of convex polygon area `a` across all edge normals.
    double poly_min_extent(std::uint32_t a) const {
        if (a >= f.areas.size()) return 0.0;
        const Area& A = f.areas[a];
        if (A.nv < 3u) return 0.0;
        double min_w = kInf;
        for (std::uint32_t i = 0; i < A.nv; ++i) {
            const std::uint32_t k0 = A.first + i;
            const std::uint32_t k1 = A.first + ((i + 1u) % A.nv);
            const double ex = static_cast<double>(f.vx[k1]) - static_cast<double>(f.vx[k0]);
            const double ey = static_cast<double>(f.vy[k1]) - static_cast<double>(f.vy[k0]);
            const double el = std::sqrt(ex * ex + ey * ey);
            if (el <= 1e-9) continue;
            const double nx = -ey / el, ny = ex / el;
            double lo = kInf, hi = -kInf;
            for (std::uint32_t j = 0; j < A.nv; ++j) {
                const std::uint32_t kj = A.first + j;
                const double p = static_cast<double>(f.vx[kj]) * nx + static_cast<double>(f.vy[kj]) * ny;
                if (p < lo) lo = p;
                if (p > hi) hi = p;
            }
            const double w = hi - lo;
            if (w < min_w) min_w = w;
        }
        return (min_w < kInf) ? min_w : 0.0;
    }

    void build_slivers() {
        const std::size_t na = f.areas.size();
        const std::size_t np = f.portals.size();
        sliver_area_.assign(na, 0u);
        sliver_portal_.assign(np, 0u);
        for (std::uint32_t a = 0; a < na; ++a) {
            if (poly_min_extent(a) > kSliverAreaMaxExtentU) continue;
#ifdef POLY_MUTANT_SLIVER_HITS_OPEN_FIELD
            sliver_area_[a] = 1u;
#else
            const Area& A = f.areas[a];
            double perim = 0.0, max_e = 0.0;
            for (std::uint32_t i = 0; i < A.nv; ++i) {
                const std::uint32_t k0 = A.first + i;
                const std::uint32_t k1 = A.first + ((i + 1u) % A.nv);
                const double l = std::hypot(static_cast<double>(f.vx[k1]) - static_cast<double>(f.vx[k0]),
                                            static_cast<double>(f.vy[k1]) - static_cast<double>(f.vy[k0]));
                perim += l;
                if (l > max_e) max_e = l;
            }
            if (max_e < kSliverBeamMinLenU) continue;
            double port_sum = 0.0;
            if (a < edges.size()) {
                for (const Edge& e : edges[a]) {
                    if (e.via != kViaWalk) continue;
                    const Portal& P = f.portals[e.idx];
                    port_sum += dist2d(P.p, P.q);
                }
            }
            const double open_ratio = (perim > 1e-6) ? (port_sum / perim) : 1.0;
            if (open_ratio < kSliverMaxOpenRatio) sliver_area_[a] = 1u;
#endif
        }
        for (std::uint32_t i = 0; i < np; ++i) {
            const Portal& P = f.portals[i];
            if (dist2d(P.p, P.q) < kSliverPortalMaxWidthU) {
                const bool into_beam = (P.to < na && sliver_area_[P.to] != 0u);
                const bool from_beam = (P.from < na && sliver_area_[P.from] != 0u);
                if (into_beam || from_beam) sliver_portal_[i] = 1u;
            }
        }
    }

    // (2) THE IN-AREA EDGES, STORED ONCE: for each entry node, every exit of its area in the exits' order,
    // weighted dist2d(entry, exit) / kRun -- the same operands and the same expression the search used on the fly, so
    // every g is bit-identical. Rust 200,070 edges, Highrise 376,394: 12 bytes each.
    void build_edges() {
        edge_at_.assign(nodes.size() + 1, 0);
        edge_to_.clear();
        edge_w_.clear();
        for (std::size_t n = 0; n < nodes.size(); ++n) {
            edge_at_[n] = static_cast<std::uint32_t>(edge_to_.size());
            if (nodes[n].kind == kNodeTakeoff || nodes[n].kind == kNodeLineStart || nodes[n].entry_area < 0) continue;
            const double spd = area_walk_speed(static_cast<std::uint32_t>(nodes[n].entry_area));
            for (std::uint32_t x : exits_[static_cast<std::size_t>(nodes[n].entry_area)]) {
                edge_to_.push_back(x);
                edge_w_.push_back(dist2d(nodes[n].pt, nodes[x].pt) / spd);
            }
        }
        edge_at_[nodes.size()] = static_cast<std::uint32_t>(edge_to_.size());
    }

    // (1) REACHABILITY FIRST: the areas' strongly connected components over walk portals and link pairs
    // (exactly the node graph's reachability: every entry of an area reaches every exit, and every portal and pair has
    // a node), then for each component the set it reaches, as a bitset. A goal whose area the start's area cannot
    // reach answers "no route" in microseconds instead of a whole-map search.
    void build_reach(bool mutant_nolinks) {
        const std::size_t na = f.areas.size();
        std::vector<std::vector<std::uint32_t>> adj(na);
        for (const Portal& P : f.portals) adj[P.from].push_back(P.to);
        if (!mutant_nolinks)
            for (const LinkPair& lp : pairs) adj[lp.from_area].push_back(lp.to_area);
        // Tarjan, iterative: components come out so that a component is emitted after every component it reaches
        comp_.assign(na, -1);
        std::vector<std::int64_t> index(na, -1), low(na, 0);
        std::vector<std::uint8_t> on(na, 0);
        std::vector<std::uint32_t> stack, emitted;
        std::vector<std::pair<std::uint32_t, std::size_t>> call;
        std::int64_t counter = 0, ncomp = 0;
        for (std::uint32_t root = 0; root < na; ++root) {
            if (index[root] >= 0) continue;
            call.push_back({root, 0});
            while (!call.empty()) {
                const std::uint32_t v = call.back().first;
                std::size_t& i = call.back().second;
                if (i == 0 && index[v] < 0) { index[v] = low[v] = counter++; stack.push_back(v); on[v] = 1; }
                if (i < adj[v].size()) {
                    const std::uint32_t w = adj[v][i++];
                    if (index[w] < 0) call.push_back({w, 0});
                    else if (on[w]) low[v] = (std::min)(low[v], index[w]);
                    continue;
                }
                if (low[v] == index[v]) {
                    std::uint32_t w;
                    do { w = stack.back(); stack.pop_back(); on[w] = 0; comp_[w] = ncomp; } while (w != v);
                    ++ncomp;
                }
                call.pop_back();
                if (!call.empty()) { const std::uint32_t u = call.back().first; low[u] = (std::min)(low[u], low[v]); }
            }
        }
        ncomp_ = static_cast<std::size_t>(ncomp);
        words_ = (ncomp_ + 63) / 64;
        reach_.assign(ncomp_ * words_, 0);
        // component k is emitted after every component it reaches, so filling in emission order sees each target done
        std::vector<std::vector<std::uint32_t>> members(ncomp_);
        for (std::uint32_t a = 0; a < na; ++a) members[static_cast<std::size_t>(comp_[a])].push_back(a);
        for (std::size_t k = 0; k < ncomp_; ++k) {
            std::uint64_t* row = &reach_[k * words_];
            row[k / 64] |= 1ull << (k % 64);
            for (std::uint32_t a : members[k])
                for (std::uint32_t w : adj[a]) {
                    const std::size_t c = static_cast<std::size_t>(comp_[w]);
                    if (c == k) continue;
                    const std::uint64_t* other = &reach_[c * words_];
                    for (std::size_t t = 0; t < words_; ++t) row[t] |= other[t];
                }
        }
    }

public:
    // Can a bot in area a get to area b at all (walks and links, ignoring any avoid list)?
    bool reaches(std::uint32_t a, std::uint32_t b) const {
        const std::size_t ka = static_cast<std::size_t>(comp_[a]), kb = static_cast<std::size_t>(comp_[b]);
        return (reach_[ka * words_ + kb / 64] >> (kb % 64)) & 1ull;
    }
    std::size_t components() const { return ncomp_; }

    // (nodes, in-area edges + one per link member), the reference's counts()
    std::pair<std::size_t, std::size_t> counts() const {
        std::size_t e = 0;
        for (std::size_t a = 0; a < exits_.size(); ++a) e += entries_[a].size() * exits_[a].size();
        for (const Node& n : nodes) e += (n.kind == kNodeTakeoff || n.kind == kNodeLineStart) ? 1 : 0;
        return {nodes.size(), e};
    }

    // Q8: an area's row, as botnav_poly_get( "area", id ) answers it: region, stance, flags (bit 31 set when the outline
    // has more than kMaxCorners corners and only the first kMaxCorners are given), cells, representative point, corners.
    static constexpr std::uint32_t kMaxCorners = 16;
    struct AreaInfo {
        std::uint32_t region = 0, stance = 0, flags = 0, cells = 0;
        V3 rep;
        std::vector<std::pair<double, double>> corners;
    };
    bool area_info(std::uint32_t id, AreaInfo* out) const {
        if (id >= f.areas.size()) return false;
        const Area& a = f.areas[id];
        out->region = a.region; out->stance = a.stance; out->flags = a.flags; out->cells = a.ncells;
        if (a.ncells == 0) {
            // a cell-less area's representative point is its outline's vertex mean on its own plane
            double cx = 0.0, cy = 0.0;
            for (std::uint32_t i = 0; i < a.nv; ++i) { cx += f.vx[a.first + i]; cy += f.vy[a.first + i]; }
            if (a.nv > 0) { cx /= a.nv; cy /= a.nv; }
            out->rep = V3{cx, cy, plane_z(id, cx, cy)};
        } else {
            out->rep = cell_point(a.rep);
        }
        out->corners.clear();
        for (std::uint32_t i = 0; i < a.nv && i < kMaxCorners; ++i)
            out->corners.push_back({f.vx[a.first + i], f.vy[a.first + i]});
        if (a.nv > kMaxCorners) out->flags |= 0x80000000u;
        return true;
    }

    // Q9: a link's row is the file's Link as read (botnav_poly_get( "link", id )).
    const Link* link_info(std::uint32_t id) const { return id < f.links.size() ? &f.links[id] : nullptr; }
    // (navmesh v2): Option (B) BNM1 metadata row (botnav_poly_get("link_meta", id)).
    const LinkMeta* link_meta_info(std::uint32_t id) const { return id < f.link_meta.size() ? &f.link_meta[id] : nullptr; }

    // Q10
    std::string identity() const {
        char buf[512];
        std::snprintf(buf, sizeof(buf), "map %s version %u bake %s floor %s asset %s cell %g areas %u vertices %u portals %u links %u members %u cells %u",
                      f.h.map.c_str(), f.h.version, hex(f.h.bake, 32).c_str(), hex(f.h.floor, 32).c_str(),
                      hex(f.h.asset, 32).c_str(), static_cast<double>(f.h.cell), f.h.counts[0], f.h.counts[1],
                      f.h.counts[2], f.h.counts[3], f.h.counts[4], f.h.counts[5]);
        if (f.h.version >= 5) {
            const std::size_t n = std::strlen(buf);
            std::snprintf(buf + n, sizeof(buf) - n, " active %u absent %zu", static_cast<unsigned>(active_), absent_areas_);
        }
        return buf;
    }

    // Q1, the reference form: the cell at pos's own address (rounded half to even), nearest in height
    // within one step; the first such cell wins a tie.
    Projection project(const V3& pos) const {
        Projection out;
        if (addr_.empty() || !(f.h.cell > 0.0f)) return out;
        const double cell = f.h.cell;
        const std::int32_t ix = static_cast<std::int32_t>(std::nearbyint(pos.x / cell));
        const std::int32_t iy = static_cast<std::int32_t>(std::nearbyint(pos.y / cell));
        auto lo = std::lower_bound(addr_.begin(), addr_.end(), Addr{ix, iy, 0}, [](const Addr& a, const Addr& b) {
            return a.ix != b.ix ? a.ix < b.ix : a.iy < b.iy;
        });
        for (auto it = lo; it != addr_.end() && it->ix == ix && it->iy == iy; ++it) {
            if (f.cells[it->cell].area == kNoArea) continue;     // v3: a cleared cell is no floor
            const double dz = std::fabs(static_cast<double>(f.cells[it->cell].z) - pos.z);
            if (dz <= kStepZ && (!out.ok || dz < out.dz)) {
                out.ok = true; out.dz = dz; out.cell = it->cell; out.area = f.cells[it->cell].area;
                out.z = f.cells[it->cell].z;
            }
        }
        return out;
    }

    // Q1 with a radius: the reference form first; if it finds nothing and radius > 0, the nearest cell
    // centre within radius in plan and one step in height (ties: nearer in height, then the lower cell index). Bounded:
    // (2 * ceil(radius / pitch) + 1)^2 addresses, radius capped at 64 u.
    Projection project(const V3& pos, double radius) const {
        Projection out = project(pos);
        if (out.ok || !(radius > 0.0) || addr_.empty() || !(f.h.cell > 0.0f)) return out;
        if (radius > 64.0) radius = 64.0;
        const double cell = f.h.cell;
        const std::int32_t cx = static_cast<std::int32_t>(std::nearbyint(pos.x / cell));
        const std::int32_t cy = static_cast<std::int32_t>(std::nearbyint(pos.y / cell));
        const std::int32_t k = static_cast<std::int32_t>(std::ceil(radius / cell));
        const double r2 = radius * radius;
        double best_d2 = 0.0;
        for (std::int32_t ix = cx - k; ix <= cx + k; ++ix) {
            auto lo = std::lower_bound(addr_.begin(), addr_.end(), Addr{ix, cy - k, 0}, [](const Addr& a, const Addr& b) {
                return a.ix != b.ix ? a.ix < b.ix : a.iy < b.iy;
            });
            for (auto it = lo; it != addr_.end() && it->ix == ix && it->iy <= cy + k; ++it) {
                const Cell& c = f.cells[it->cell];
                if (c.area == kNoArea) continue;     // v3: a cleared cell is no candidate
                const double dx = c.ix * cell - pos.x, dy = c.iy * cell - pos.y;
                const double d2 = dx * dx + dy * dy, dz = std::fabs(static_cast<double>(c.z) - pos.z);
                if (d2 > r2 || dz > kStepZ) continue;
                if (!out.ok || d2 < best_d2 || (d2 == best_d2 && (dz < out.dz || (dz == out.dz && it->cell < out.cell)))) {
                    out.ok = true; best_d2 = d2; out.dz = dz; out.cell = it->cell; out.area = c.area; out.z = c.z;
                }
            }
        }
        return out;
    }

    // Multi-story-safe downward-only fallback floor snap (fixes +34 u Care Package crate-top paralysis across all 59 maps,
    // plus >18 u floating/crate-top objective triggers up to radius <= 48 u):
    // runs normal strict project(pos, radius) first; ONLY when !out.ok, searches strictly BELOW pos.z
    // (0 < pos.z - c.z <= max_drop, radius <= 48 u), picking nearest in XY, tie-breaking smallest drop (highest floor
    // directly beneath the trigger/crate — never snapping upward to an upper story or deeper than max_drop).
    Projection project_down_fallback(const V3& pos, double radius = 32.0, double max_drop = 56.0) const {
        Projection out = project(pos, radius);
#ifdef POLY_MUTANT_NO_DOWN_FALLBACK
        (void)max_drop;
        return out;
#else
        if (out.ok || !(max_drop > 0.0) || addr_.empty() || !(f.h.cell > 0.0f)) return out;
        if (radius < 0.0) radius = 0.0;
        if (radius > 48.0) radius = 48.0;
#ifdef POLY_MUTANT_FALLBACK_SNAPS_TOO_DEEP
        max_drop = 200.0;
#endif
        const double cell = f.h.cell;
        const std::int32_t cx = static_cast<std::int32_t>(std::nearbyint(pos.x / cell));
        const std::int32_t cy = static_cast<std::int32_t>(std::nearbyint(pos.y / cell));
        const std::int32_t k = static_cast<std::int32_t>(std::ceil(radius / cell));
        const double r2 = radius * radius;
        double best_d2 = 0.0;
        for (std::int32_t ix = cx - k; ix <= cx + k; ++ix) {
            auto lo = std::lower_bound(addr_.begin(), addr_.end(), Addr{ix, cy - k, 0}, [](const Addr& a, const Addr& b) {
                return a.ix != b.ix ? a.ix < b.ix : a.iy < b.iy;
            });
            for (auto it = lo; it != addr_.end() && it->ix == ix && it->iy <= cy + k; ++it) {
                const Cell& c = f.cells[it->cell];
                if (c.area == kNoArea) continue;
                const double dx = c.ix * cell - pos.x, dy = c.iy * cell - pos.y;
                const double d2 = dx * dx + dy * dy;
                if (d2 > r2) continue;
                const double drop = pos.z - static_cast<double>(c.z);
#ifdef POLY_MUTANT_FALLBACK_SNAPS_UPWARD
                const double ad = std::fabs(drop);
                if (ad <= 0.0 || ad > max_drop) continue;
                const double zmetric = ad;
#else
                if (drop <= 0.0 || drop > max_drop) continue;
                const double zmetric = drop;
#endif
                if (!out.ok || d2 < best_d2 ||
                    (d2 == best_d2 && (zmetric < out.dz || (zmetric == out.dz && it->cell < out.cell)))) {
                    out.ok = true; best_d2 = d2; out.dz = zmetric; out.cell = it->cell; out.area = c.area; out.z = c.z;
                }
            }
        }
        return out;
#endif
    }

    // For fight legs' safe steps: can a bot walk straight from area a into area b,
    // and back? Only two-way portals count, never links. An area isn't joined to itself.
    bool joined(std::uint32_t a, std::uint32_t b) const {
        if (a >= edges.size() || b >= edges.size() || a == b) return false;
        for (const Edge& e : edges[a])
            if (e.to == b && e.via == kViaWalk && f.portals[e.idx].one_way == 0) return true;
        return false;
    }

    V3 cell_point(std::uint32_t c) const {
        if (c >= f.cells.size()) return V3{};
        return V3{f.cells[c].ix * static_cast<double>(f.h.cell), f.cells[c].iy * static_cast<double>(f.h.cell), f.cells[c].z};
    }

    static V3 nearest_on(const V3& p, const V3& q, const V3& pt) {
        const double dx = q.x - p.x, dy = q.y - p.y;
        const double L2 = dx * dx + dy * dy;
        if (L2 < 1e-9) return p;
        double s = ((pt.x - p.x) * dx + (pt.y - p.y) * dy) / L2;
        s = s < 0.0 ? 0.0 : (s > 1.0 ? 1.0 : s);
        return V3{p.x + (q.x - p.x) * s, p.y + (q.y - p.y) * s, p.z + (q.z - p.z) * s};
    }

    // Tactical Positioning v2 (Sec 5, OFF behind
    // bots_tact_corners=0):
    //   Half A: optional non-negative extra seconds on walk portal nodes in search() (zero cost when fn == nullptr).
    //   Half B: one-time static L-corner wide vs. narrow swing pins inside make_walk_stretch() (Pass-2 funnel()).
    using PortalExtraFn = double (*)(std::uint32_t portal_idx, const V3& node_pt, bool left_side, void* user) noexcept;
    struct PortalExtra {
        PortalExtraFn fn = nullptr;
        void* user = nullptr;
    };
    // & 4: optional per-link additive time penalty (strictly >= 0.0, finite;
    // preserves A* admissibility and is bit-identical when fn == nullptr).
    using LinkExtraFn = double (*)(std::uint32_t link_idx, std::uint8_t link_kind,
                                   std::uint32_t to_area, void* user) noexcept;
    struct LinkExtra {
        LinkExtraFn fn = nullptr;
        void* user = nullptr;
    };
    enum class CornerSwingMode : std::uint8_t {
        kOff = 0,       // default: bit-identical to standard funnel()
        kHugNarrow = 1, // retreating / breaking LOS: keep default tight funnel() apex (15 u)
        kSwingWide = 2, // approaching / slicing threat: shift swing_pt +28..56 u away from inside jamb
    };
    struct CornerSwingSpec {
        CornerSwingMode mode = CornerSwingMode::kOff;
        bool has_threat = false;
        V3 threat{};
        double threat_max_dist = 1200.0; // swing wide only when corner is within 1200 u of threat (if has_threat)
        double swing_u = 42.0;           // requested shift from inside jamb, clamped to [28, 56] and [kBodyR+4, L-(kBodyR+4)]
    };
    // Quantizes a 2D direction (from -> to) into 16 compass sectors (0..15, 22.5 deg each, matching bake_btc1.py sec16).
    static std::uint8_t dir_sector_16(const V3& from, const V3& to) noexcept {
        constexpr double kTwoPi = 6.28318530717958647692;
        double a = std::atan2(to.y - from.y, to.x - from.x);
        if (a < 0.0) a += kTwoPi;
        const int sec = static_cast<int>(std::floor((a / kTwoPi) * 16.0 + 0.5)) & 15;
        return static_cast<std::uint8_t>(sec);
    }

    // Q2 over portal nodes (planner.py route + search). avoid: link ids this bot will not take (API:
    // up to 8, from a string); the reference has none, and with none the answer is the reference's. A full search is
    // bounded by the node count, so "search budget" cannot fire on this graph.
    static constexpr std::int64_t kStart = -2, kGoalNode = -1;
    // opts (planner.py; for layers 4-7): bits 0-3 and 16-19 the Q12 layers (kLayerMask), 4 / 5
    // forbid crouch-only / prone-only areas, 8-15 the largest link damage (0: 99); with opts 0 and no avoid the answer
    // is the reference's, unchanged.
    Route route_projected(const V3& sp, const Projection& from_proj, const V3& tp, const Projection& to_proj,
                          const std::vector<std::uint32_t>& avoid = {}, std::uint32_t opts = 0,
                          SpeedCap cap = {}, PortalExtra portal_extra = {},
                          const CornerSwingSpec& corner_swing = {}, LinkExtra link_extra = {},
                          bool preserve_soft_on_fallback = false);

    Route route(const V3& sp, const V3& tp, const std::vector<std::uint32_t>& avoid = {}, std::uint32_t opts = 0,
                SpeedCap cap = {}, PortalExtra portal_extra = {}, const CornerSwingSpec& corner_swing = {},
                LinkExtra link_extra = {}) {
        return route_projected(sp, project(sp), tp, project(tp), avoid, opts, cap, portal_extra, corner_swing, link_extra);
    }

    // Q13 (planner.shape, reference): the same A* as Q2 plus a per-call extra cost or bar on
    // ENTERING named areas, kept nowhere: Q2's slots, Q4's tree and the layers are untouched, so any thread may ask.
    // pts: the turn points of the whole route in order, every one 3D from its own source (the start as given, a funnel
    // turn's portal corner, each link's landing; the takeoff is the walk's last point, as Q3 hands it out once).
    // areas: the route's areas in order, the start's first, a link's landing area after its takeoff area. Both lists
    // are whole; the glue returns their first pts_back / areas_back items and says the full counts.
    struct Shape {
        bool ok = false;
        std::string why;
        double cost = 0, length = 0;          // the whole route's, as Q2 answers them (length: the plan's, Q4's quantity)
        std::vector<V3> pts;
        std::vector<std::uint32_t> areas;
        std::size_t pts_back(int mode) const {
            return mode == 1 ? 0 : (std::min)(pts.size(), mode == 2 ? kShapeEach : kShapeItems);
        }
        std::size_t areas_back(int mode) const {
            return mode == 0 ? 0 : (std::min)(areas.size(), mode == 2 ? kShapeEach : kShapeItems);
        }
    };
    // extra's seconds (strict, the form GSC writes a float in, C %g): -?[0-9]+(\.[0-9]+)?([eE][-+]?[0-9]+)?,
    // read exactly (from_chars rounds as Python's float() does), then refused unless finite and >= 0, so "-0" is 0. An
    // exponent past the double range reads as Python reads it: inf (refused) up, 0 down.
    static bool parse_seconds(const std::string& v, double* out) {
        const std::size_t n = v.size();
        std::size_t k = 0;
        auto digits = [&]() { const std::size_t k0 = k; while (k < n && v[k] >= '0' && v[k] <= '9') ++k; return k > k0; };
        if (k < n && v[k] == '-') ++k;
        if (!digits()) return false;
        if (k < n && v[k] == '.') { ++k; if (!digits()) return false; }
        bool down = false;
        if (k < n && (v[k] == 'e' || v[k] == 'E')) {
            ++k;
            if (k < n && (v[k] == '+' || v[k] == '-')) { down = v[k] == '-'; ++k; }
            if (!digits()) return false;
        }
        if (k != n) return false;
        double x = 0.0;
        const auto r = std::from_chars(v.data(), v.data() + n, x);
        if (r.ec == std::errc::result_out_of_range) x = down ? 0.0 : kInf;
        else if (r.ec != std::errc() || r.ptr != v.data() + n) return false;
        if (!(x >= 0.0) || !std::isfinite(x)) return false;
        *out = x;
        return true;
    }
    // Q13's extra (planner.parse_extra): "area:seconds,area:seconds,..." with at most kExtraMax entries; seconds as
    // parse_seconds or "x" (barred: never entered). "" is none. Refused in the reference's order: more than kExtraMax
    // entries; then, entry by entry, an area that is not [0-9]{1,9}, a missing ':' or a duplicate area ("bad extra"), an
    // area outside the file ("unknown area"), a bad value ("bad extra").
    bool parse_extra(const std::string& s, std::vector<std::pair<std::uint32_t, double>>* out, std::string* why) const {
        out->clear();
        if (s.empty()) return true;
        if (static_cast<std::size_t>(std::count(s.begin(), s.end(), ',')) + 1 > kExtraMax) { *why = "bad extra"; return false; }
        std::size_t i = 0;
        for (;;) {
            std::size_t j = s.find(',', i);
            if (j == std::string::npos) j = s.size();
            const std::string part = s.substr(i, j - i);
            const std::size_t c = part.find(':');
            const std::string a = part.substr(0, c == std::string::npos ? part.size() : c);
            if (a.empty() || a.size() > 9 || a.find_first_not_of("0123456789") != std::string::npos) { *why = "bad extra"; return false; }
            const std::uint32_t area = static_cast<std::uint32_t>(std::strtoul(a.c_str(), nullptr, 10));
            bool dup = false;
            for (const auto& e : *out) dup = dup || e.first == area;
            if (c == std::string::npos || dup) { *why = "bad extra"; return false; }
            if (area >= f.areas.size()) { *why = "unknown area"; return false; }
            const std::string v = part.substr(c + 1);
            double sec = 0.0;
            if (v == "x") sec = kInf;
            else if (!parse_seconds(v, &sec)) { *why = "bad extra"; return false; }
            out->push_back({area, sec});
            if (j == s.size()) break;
            i = j + 1;
        }
        return true;
    }
    Shape shape(const V3& sp, const V3& tp, std::uint32_t opts, const std::vector<std::uint32_t>& avoid,
                const std::vector<std::pair<std::uint32_t, double>>& extra) {
        Shape out;
        if (extra_.size() != f.areas.size()) extra_.assign(f.areas.size(), 0.0);
        for (const auto& e : extra) extra_[e.first] = e.second;
        extra_on_ = !extra.empty();
        struct Off {                          // the extra holds for this call only, whatever leaves it
            Planner* p;
            const std::vector<std::pair<std::uint32_t, double>>* e;
            ~Off() { for (const auto& x : *e) p->extra_[x.first] = 0.0; p->extra_on_ = false; }
        } off{this, &extra};
        const Route r = route(sp, tp, avoid, opts);
        if (!r.found) { out.why = r.why; return out; }
        out.ok = true;
        out.cost = r.cost;
        out.length = r.plan_length;
        for (const Stretch& st : r.steer) {
            if (st.link) { out.pts.push_back(st.land); continue; }
            for (std::size_t j = out.pts.empty() ? 0 : 1; j < st.pts.size(); ++j) out.pts.push_back(st.pts[j]);
        }
        for (const PathStep& ps : r.path) {
            if (ps.via == kViaLine) {
                const LineEdge& LE = line_edges[ps.idx];
                for (std::uint32_t ci = 0; ci + 1 < LE.cor_count; ++ci)
                    out.areas.push_back(line_corridor[LE.cor_first + ci]);
            } else {
                out.areas.push_back(ps.area);
            }
        }
        return out;
    }

    // route with extra seconds for entering each area, for this call only. extra(area)
    // is queried lazily at most once per area actually touched by search(), and must not call this planner. Anything
    // that is not finite and above 0 (negative, -0, NaN, inf) counts as 0: the search stays exact, and no area is ever
    // barred. If no value is above 0, this is route() itself. The seconds are charged on entering an area, by a portal,
    // a link's landing or a run-up line, so the start's own area is never charged. cost includes them; lengths do not.
    template <class Fn>
    Route route_extra_projected(const V3& sp, const Projection& from_proj, const V3& tp, const Projection& to_proj,
                                const std::vector<std::uint32_t>& avoid, std::uint32_t opts,
                                SpeedCap cap, Fn&& extra, PortalExtra portal_extra = {},
                                const CornerSwingSpec& corner_swing = {}, LinkExtra link_extra = {},
                                bool preserve_soft_on_fallback = false) {
        if (extra_.size() != f.areas.size()) extra_.assign(f.areas.size(), 0.0);
        if (extra_stamp_.size() != f.areas.size()) extra_stamp_.assign(f.areas.size(), 0u);
        if (++extra_gen_ == 0u) {
            std::fill(extra_stamp_.begin(), extra_stamp_.end(), 0u);
            extra_gen_ = 1u;
        }
        extra_touched_.clear();
        using FnDecayed = typename std::remove_reference<Fn>::type;
        extra_fn_ = [](std::uint32_t a, void* u) -> double {
            return static_cast<double>((*static_cast<FnDecayed*>(u))(a));
        };
        extra_user_ = const_cast<void*>(static_cast<const void*>(&extra));
        struct Off {                          // the seconds hold for this call only, whatever leaves it
            Planner* p;
            ~Off() {
                p->extra_fn_ = nullptr;
                p->extra_user_ = nullptr;
#ifndef ROUTEEXTRA_MUTANT_KEEPS_THE_SECONDS
                for (std::uint32_t a : p->extra_touched_) p->extra_[a] = 0.0;
                p->extra_touched_.clear();
                p->extra_on_ = false;
#endif
            }
        } off{this};
#ifdef ROUTEEXTRA_MUTANT_IGNORES_THE_SECONDS
        extra_on_ = false;
#else
        extra_on_ = true;
#endif
#if defined(ROUTEEXTRA_MUTANT_DROPS_AVOID)
        return route_projected(sp, from_proj, tp, to_proj, {}, opts, cap, portal_extra, corner_swing, link_extra, preserve_soft_on_fallback);
#elif defined(ROUTEEXTRA_MUTANT_DROPS_OPTS)
        return route_projected(sp, from_proj, tp, to_proj, avoid, 0, cap, portal_extra, corner_swing, link_extra, preserve_soft_on_fallback);
#elif defined(ROUTEEXTRA_MUTANT_DROPS_CAP)
        return route_projected(sp, from_proj, tp, to_proj, avoid, opts, SpeedCap{}, portal_extra, corner_swing, link_extra, preserve_soft_on_fallback);
#else
        return route_projected(sp, from_proj, tp, to_proj, avoid, opts, cap, portal_extra, corner_swing, link_extra, preserve_soft_on_fallback);
#endif
    }

    template <class Fn>
    Route route_extra(const V3& sp, const V3& tp, const std::vector<std::uint32_t>& avoid, std::uint32_t opts,
                      SpeedCap cap, Fn&& extra, PortalExtra portal_extra = {},
                      const CornerSwingSpec& corner_swing = {}, LinkExtra link_extra = {}) {
        return route_extra_projected(sp, project(sp), tp, project(tp), avoid, opts, cap,
                                     std::forward<Fn>(extra), portal_extra, corner_swing, link_extra);
    }

    // Q4 (planner.py dist): one Dijkstra tree per from-point, kept until a different from-point; a target's answer is
    // its area's cheapest entry node plus the walk on (the direct walk when from and to share an area). Equal to Q2's
    // cost by construction: the same graph's shortest path.
    // WHAT A TREE COSTS (polytime on a quiet box, final-v2, 300 from-points): median / p90 / worst 4.09 / 4.29 /
    // 5.63 ms on Rust and 4.99 / 6.45 / 9.24 ms on Highrise; each further target from a kept tree about 1 us. One tree
    // can take nearly the whole 10 ms frame budget, so a reader wanting distances from SEVERAL from-points in one frame
    // gets one tree a frame: reuse a kept tree (ask every target from one point together), or accept a frame's latency
    // per from-point.
    struct Dist { bool ok = false; double cost = 0, length = 0; std::string why; };
    // Q4's tree is kept until a different from-point or, in the game, the next frame (forget_tree)
    // The tree's key (planner.dist): the from-point, opts, the avoided links, and the layer generation when
    // opts names a layer (a Q12 write then builds a new tree).
    // A tree may be BOUNDED (Q5 by walk cost): grown only to walk cost `bound`; it serves a request whose bound it
    // covers, so a Q4 (bound kInf) never meets a bounded tree.
    bool has_tree_for(const V3& sp, std::uint32_t opts = 0, const std::vector<std::uint32_t>& avoid = {},
                      double bound = kInf) const {
        return tree_valid_ && sp.x == tree_key_.x && sp.y == tree_key_.y && sp.z == tree_key_.z && opts == tree_opts_ &&
               avoid == tree_avoid_ && ((opts & kLayerMask) ? layer_gen_ : 0) == tree_gen_ && tree_bound_ >= bound;
    }
    // Q5's bound: by walk cost, rmax / kRun and one second of margin; by plan distance (filter bit 8), none
    static double near_bound(double rmax, std::uint32_t filt) { return (filt & 0x100u) ? kInf : rmax / kRun + 1.0; }
    void forget_tree() { tree_valid_ = false; }
    // builds Q4's tree from sp unless the kept one has this key; true when it built one
    bool ensure_tree(const V3& sp, const V3& tp, std::uint32_t sa, std::uint32_t ta, std::uint32_t opts,
                     const std::vector<std::uint32_t>& avoid, double bound = kInf) {
        if (has_tree_for(sp, opts, avoid, bound)) return false;
        tree_key_ = sp; tree_opts_ = opts; tree_avoid_ = avoid; tree_gen_ = (opts & kLayerMask) ? layer_gen_ : 0;
        tree_bound_ = bound;
        tree_valid_ = true;
        search(qt_, sp, tp, sa, ta, false, false, avoid, opts, bound);
        ++searches;
        return true;
    }
    Dist distance(const V3& sp, const V3& tp, std::uint32_t opts = 0, const std::vector<std::uint32_t>& avoid = {}) {
        Dist out;
        const Projection a = project(sp), b = project(tp);
        if (!a.ok || !b.ok) { out.why = "a point is on no floor cell"; return out; }
        const std::uint32_t sa = a.area, ta = b.area;
        ensure_tree(sp, tp, sa, ta, opts, avoid);
        if (!reaches(sa, ta)) { out.why = "no route"; return out; }   // (1)
        bool have = false;
        double best = 0.0;
        std::int64_t via = kStart;
        const double ta_spd = area_walk_speed(ta);
        if (sa == ta) { have = true; best = dist2d(sp, tp) / ta_spd; via = kStart; }
        for (std::uint32_t n : entries_[ta]) {
            if (!qt_.has(n)) continue;
            const double c = qt_.dist[n] + dist2d(nodes[n].pt, tp) / ta_spd;
            if (!have || c < best - kEps) { have = true; best = c; via = n; }
        }
        if (!have) { out.why = "no route"; return out; }
        double length = dist2d(via == kStart ? sp : nodes[static_cast<std::size_t>(via)].pt, tp);
        for (std::int64_t n = via; n >= 0;) {
            const std::int64_t q = qt_.prev[static_cast<std::size_t>(n)];
            const V3& from = q == kStart ? sp : nodes[static_cast<std::size_t>(q)].pt;
            length += dist2d(from, nodes[static_cast<std::size_t>(n)].pt);
            n = q;
        }
        out.ok = true; out.cost = best; out.length = length;
        return out;
    }

    // Q7 (planner.ports): the area's portals out or in, in portal-table order, at most 16, and whether there were more.
    // "in" is the true in-degree (portals whose to-area is this one).
    struct PortRow { std::uint32_t other; V3 p, q; std::uint8_t one_way; };
    bool ports(bool out_dir, std::uint32_t area, std::vector<PortRow>* rows, bool* more) const {
        if (area >= f.areas.size()) return false;
        rows->clear();
        std::size_t n = 0;
        for (const Portal& P : f.portals) {
            if ((out_dir ? P.from : P.to) != area) continue;
            if (n < 16) rows->push_back(PortRow{out_dir ? P.to : P.from, P.p, P.q, P.one_way});
            ++n;
        }
        *more = n > 16;
        return true;
    }

    // Q12 (planner.cost): seconds added on ENTERING area, on layer 0-7 (layers 4-7 are opts bits 16-19);
    // area < 0 clears the layer. A negative or
    // non-finite value is refused (A* needs costs it can never undercut). Every write moves the layer generation.
    bool set_cost(int layer, std::int64_t area, double value, std::string* why) {
        if (layer < 0 || layer > 7) { *why = "bad arguments"; return false; }
        auto& L = layers_[static_cast<std::size_t>(layer)];
        if (area < 0) {
            L.clear();
        } else {
            if (static_cast<std::uint64_t>(area) >= f.areas.size()) { *why = "unknown area"; return false; }
            if (!(value >= 0.0) || !std::isfinite(value)) { *why = "bad arguments"; return false; }
            if (L.empty()) L.assign(f.areas.size(), 0.0);
            L[static_cast<std::size_t>(area)] = value;
        }
        ++layer_gen_;
        return true;
    }

    // Q5 (planner.near): the areas whose d lies in the INCLUSIVE annulus rmin <= d <= rmax:
    // d = (the cheapest entry of the area in Q4's opts-0 tree + the walk on to its rep point) x kRun, or the plan
    // distance to the rep point with filter bit 8; the start's own area by the direct walk; unreached areas never
    // answer. Filter bits 0-3 the support classes (0: any); bits 4-5 not read. Rows: at most 16, ascending by d, then
    // area index. Seeded: ONE cell, drawn uniformly over the annulus areas' cells in (area, cell index) order by
    // splitmix64((uint64)(uint32)seed) modulo their count. built: whether this call built a tree (the plan budget's).
    struct NearRow { std::uint32_t area; V3 point; };
    struct Near { bool ok = false; std::string why; std::vector<NearRow> rows; bool built = false; };
    // nearby, not near: windows.h defines near (and far) as empty macros, and the plugin includes it (see Q3 below)
    Near nearby(const V3& sp, double rmin, double rmax, std::uint32_t filt, bool seeded, std::uint32_t seed) {
        Near out;
        const Projection pa = project(sp);
        if (!pa.ok) { out.why = "a point is on no floor cell"; return out; }
        const std::uint32_t sa = pa.area;
        out.built = ensure_tree(sp, sp, sa, sa, 0, {}, near_bound(rmax, filt));
        const std::uint32_t classes = filt & 0xFu;
        struct Cand { double d; std::uint32_t area; V3 rp; };
        std::vector<Cand> cand;
        for (std::uint32_t a = 0; a < f.areas.size(); ++a) {
            const Area& A = f.areas[a];
            if (classes && !(classes & (1u << (A.flags & 3u)))) continue;
            if (A.flags & kAreaNoStand) continue;      // v4: no goal, hold or arrival point on a no-stand area
            if (A.ncells == 0) continue;               // a cell-less area is a waypoint, never a Q5 answer
            const V3 rp = cell_point(A.rep);
            double walk;
            if (a == sa) {
                walk = dist2d(sp, rp);
            } else {
                bool have = false;
                double best = 0.0;
                for (std::uint32_t n : entries_[a]) {
                    if (!qt_.has(n)) continue;
                    const double c = qt_.dist[n] + dist2d(nodes[n].pt, rp) / kRun;
                    if (!have || c < best - kEps) { have = true; best = c; }
                }
                if (!have) continue;                 // never reached: never answers
                walk = best * kRun;
            }
            const double d = (filt & 0x100u) ? dist2d(sp, rp) : walk;
            if (rmin <= d && d <= rmax) cand.push_back(Cand{d, a, rp});
        }
        if (!seeded) {
            std::stable_sort(cand.begin(), cand.end(), [](const Cand& x, const Cand& y) {
                return x.d != y.d ? x.d < y.d : x.area < y.area;
            });
            for (std::size_t k = 0; k < cand.size() && k < 16; ++k) out.rows.push_back(NearRow{cand[k].area, cand[k].rp});
            out.ok = true;
            return out;
        }
        std::vector<std::uint32_t> inside;
        for (const Cand& c : cand) inside.push_back(c.area);
        std::sort(inside.begin(), inside.end());
        std::uint64_t total = 0;
        for (std::uint32_t a : inside) total += area_cells_[a].size();
        if (!total) { out.why = "nothing in the annulus"; return out; }
        std::uint64_t pick = splitmix64(static_cast<std::uint64_t>(seed)) % total;
        for (std::uint32_t a : inside) {
            const auto& cs = area_cells_[a];
            if (pick < cs.size()) {
                out.rows.push_back(NearRow{a, cell_point(cs[static_cast<std::size_t>(pick)])});
                out.ok = true;
                return out;
            }
            pick -= cs.size();
        }
        out.why = "nothing in the annulus";
        return out;
    }

    // Build one walk stretch with 2-pass narrow-portal lead-in (L <= 36 u, two-way, flat under Guard D1)
    // and optional static L-corner wide swing pins (Half B, bots_tact_corners, L >= 64 u, two-way,
    // flat under Guard D1, standing areas, turn >= 25 deg, clamped [kBodyR+4, L-(kBodyR+4)]).
    // Stretch::spans stays RAW for step_push() normals; Pass 2 re-funnels once through zero-width pins
    // verified inside convex from_area via ray_poly_interval(), never mutating st.pts mid-walk.
    Stretch make_walk_stretch(const V3& start, const V3& end, const std::vector<std::pair<V3, V3>>& spans,
                              const std::vector<std::uint8_t>& span_ow,
                              const std::vector<std::uint32_t>& areas,
                              const CornerSwingSpec& corner_swing = {}) const {
        Stretch w;
        w.areas = areas;
        w.spans = spans;
        funnel_into(start, end, spans, funnel_ports_, w.pts, &w.ports);
        if (spans.empty() || w.pts.size() <= 2 || w.ports.size() != w.pts.size()) return w;
        ws_has_lead_.assign(spans.size(), 0);
        ws_lead_for_.resize(spans.size());
        ws_has_swing_.assign(spans.size(), 0);
        ws_swing_for_.resize(spans.size());
        bool any_aug = false;
        for (std::size_t j = 1; j + 1 < w.pts.size(); ++j) {
            const std::size_t b = w.ports[j];
            if (b < 1 || b > spans.size()) continue;
            const std::size_t k = b - 1;
            if (ws_has_lead_[k] || ws_has_swing_[k] || span_ow[k] != 0) continue;
            const V3& p = spans[k].first;
            const V3& q = spans[k].second;
            const double L = dist2d(p, q);
            if (!(L > 1e-4)) continue;
            const V3 M{(p.x + q.x) * 0.5, (p.y + q.y) * 0.5, (p.z + q.z) * 0.5};
            const std::uint32_t from = areas[k], to = areas[k + 1];
            // Guard D1: exact step_push fast-zero flatness guard.
            const double devs = (std::max)(0.0, static_cast<double>(f.areas[from].dev)) +
                                (std::max)(0.0, static_cast<double>(f.areas[to].dev));
            const double nx = (q.y - p.y) / L, ny = -(q.x - p.x) / L;   // incoming normal into convex from_area
            if (L <= 36.0) {
                if (std::fabs(plane_z(to, M.x, M.y) - plane_z(from, M.x, M.y)) > kStepPortal - devs) continue;
                double s_enter = 0.0, s_exit = 0.0;
                if (!ray_poly_interval(f, from, M.x, M.y, nx, ny, 1e-4, &s_enter, &s_exit) || s_exit < 10.0) continue;
                const double d = (std::min)(16.0, s_exit - 2.0);
                const V3 lead{M.x + d * nx, M.y + d * ny, M.z};
                const V3& prev = w.pts[j - 1];
                const double vx = prev.x - M.x, vy = prev.y - M.y;
                const double fwd = vx * nx + vy * ny;
                const double lat = std::fabs(vx * (-ny) + vy * nx);
                if (lat <= (std::max)(4.0, 0.35 * (std::max)(0.0, fwd))) continue;
                if (dist2d(prev, lead) <= 4.0) continue;
                if (j == 1 && fwd < d && lat <= 0.5 * L) continue;
                ws_has_lead_[k] = 1;
                ws_lead_for_[k] = lead;
                any_aug = true;
                continue;
            }
            // Half B: one-time static L-corner wide swing pin (kOff / kHugNarrow leave funnel untouched).
            if (corner_swing.mode != CornerSwingMode::kSwingWide) continue;
#ifndef CORNERS_MUTANT_ALLOW_NARROW_DOOR
            if (L < 64.0) continue;
#endif
#ifndef CORNERS_MUTANT_ALLOW_CROUCH_AREA
            if (f.areas[from].stance >= 2 || f.areas[to].stance >= 2) continue;
#endif
#ifndef CORNERS_MUTANT_SKIP_GUARD_D1
            if (std::fabs(plane_z(to, M.x, M.y) - plane_z(from, M.x, M.y)) > kStepPortal - devs) continue;
#endif
            const V3& prev = w.pts[j - 1];
            const V3& curr = w.pts[j];
            const V3& next = w.pts[j + 1];
            if (corner_swing.has_threat) {
                const double max_d = (corner_swing.threat_max_dist > 0.0 && std::isfinite(corner_swing.threat_max_dist))
                                         ? corner_swing.threat_max_dist : 1200.0;
                if (dist2d(curr, corner_swing.threat) > max_d) continue;
            }
#ifndef CORNERS_MUTANT_SKIP_TURN_ANGLE
            {
                const double ix = curr.x - prev.x, iy = curr.y - prev.y;
                const double ox = next.x - curr.x, oy = next.y - curr.y;
                const double il = std::sqrt(ix * ix + iy * iy);
                const double ol = std::sqrt(ox * ox + oy * oy);
                if (!(il > 1e-4 && ol > 1e-4)) continue;
                const double cos_turn = (ix * ox + iy * oy) / (il * ol);
                constexpr double kCos25Deg = 0.9063077870366499;  // cos(25 deg)
                if (cos_turn > kCos25Deg) continue;
            }
#endif
            constexpr double kClearWall = kBodyR + 4.0;  // >= 19.0 u clearance from both jambs
            const double raw_req = std::isfinite(corner_swing.swing_u) ? corner_swing.swing_u : 42.0;
            const double req = raw_req < 28.0 ? 28.0 : (raw_req > 56.0 ? 56.0 : raw_req);
            const double max_s = L - kClearWall;
            if (max_s < kClearWall) continue;
#ifdef CORNERS_MUTANT_NO_WALL_CLAMP
            const double shift = raw_req;
#else
            const double shift = req < kClearWall ? kClearWall : (req > max_s ? max_s : req);
#endif
            const double dp = dist2d(curr, p), dq = dist2d(curr, q);
            const bool near_p = (dp <= dq);
            const double d_jamb = near_p ? dp : dq;
            if (d_jamb >= shift - 1.0) continue;
            const double s_along = near_p ? shift : (L - shift);
            const double frac = s_along / L;
            const V3 sw{p.x + (q.x - p.x) * frac, p.y + (q.y - p.y) * frac, p.z + (q.z - p.z) * frac};
#ifndef CORNERS_MUTANT_SKIP_GUARD_D1
            if (std::fabs(plane_z(to, sw.x, sw.y) - plane_z(from, sw.x, sw.y)) > kStepPortal - devs) continue;
#endif
#ifndef CORNERS_MUTANT_SKIP_RAY_POLY
            {
                double s_enter = 0.0, s_exit = 0.0;
                if (!ray_poly_interval(f, from, sw.x, sw.y, nx, ny, 1e-4, &s_enter, &s_exit) ||
                    s_enter > 1e-3 || s_exit < 4.0) continue;
            }
#endif
            ws_has_swing_[k] = 1;
            ws_swing_for_[k] = sw;
            any_aug = true;
        }
        if (!any_aug) return w;
        ws_aug_spans_.clear();
        ws_span_port_id_.clear();
        ws_span_is_lead_.clear();
        ws_aug_spans_.reserve(spans.size() + 4);
        ws_span_port_id_.reserve(spans.size() + 4);
        ws_span_is_lead_.reserve(spans.size() + 4);
        for (std::size_t k = 0; k < spans.size(); ++k) {
            if (ws_has_lead_[k]) {
                ws_aug_spans_.push_back({ws_lead_for_[k], ws_lead_for_[k]});
                ws_span_port_id_.push_back(k + 1);
                ws_span_is_lead_.push_back(1);
                ws_aug_spans_.push_back(spans[k]);
                ws_span_port_id_.push_back(k + 1);
                ws_span_is_lead_.push_back(0);
            } else if (ws_has_swing_[k]) {
                ws_aug_spans_.push_back({ws_swing_for_[k], ws_swing_for_[k]});
                ws_span_port_id_.push_back(k + 1);
                ws_span_is_lead_.push_back(0);
            } else {
                ws_aug_spans_.push_back(spans[k]);
                ws_span_port_id_.push_back(k + 1);
                ws_span_is_lead_.push_back(0);
            }
        }
        funnel_into(start, end, ws_aug_spans_, funnel_ports_, w.pts, &ws_aug_ports_);
        w.ports.resize(ws_aug_ports_.size());
        w.lead_mask.assign(ws_aug_ports_.size(), 0);
        for (std::size_t m = 0; m < ws_aug_ports_.size(); ++m) {
            const std::size_t a = ws_aug_ports_[m];
            if (a == 0) {
                w.ports[m] = 0;
            } else if (a <= ws_span_port_id_.size()) {
                w.ports[m] = ws_span_port_id_[a - 1];
                w.lead_mask[m] = ws_span_is_lead_[a - 1];
            } else {
                w.ports[m] = spans.size() + 1;
            }
        }
        return w;
    }

    // Q3 over a whole route (planner.steer): a walk stretch is funnelled through its portal spans; a link
    // steers to the takeoff point the route chose and resumes from its landing.
    void steer(Route& r, const V3& sp, const V3& tp, const CornerSwingSpec& corner_swing = {});

    // The route's targets and positions. Each walk stretch's corridor areas take the next route positions; a link's
    // base is the next stretch's (its landing area). A walk point at port b (1..n) leads into areas[b]; a stretch's
    // last point leads into the next stretch (a takeoff), or nowhere (the goal); a link leads into its landing area.
    static void index_targets(Route& r) {
        r.targets.clear(); r.order.clear(); r.base.assign(r.steer.size(), 0);
        std::size_t pos = 0;
        for (std::size_t si = 0; si < r.steer.size(); ++si) {
            r.base[si] = pos;
            if (r.steer[si].link) continue;
            for (std::uint32_t a : r.steer[si].areas) r.order.push_back(a);
            pos += r.steer[si].areas.size();
        }
        for (std::size_t si = 0; si < r.steer.size(); ++si) {
            const Stretch& st = r.steer[si];
            const long long next = si + 1 < r.steer.size() ? static_cast<long long>(r.base[si + 1]) : kNever;
            if (st.link) { r.targets.push_back(Target{true, si, 0, next}); continue; }
            const std::size_t na = st.areas.size() - 1;
            for (std::size_t j = 1; j < st.pts.size(); ++j) {
                long long into = next;
                if (j + 1 < st.pts.size() && st.ports.size() == st.pts.size()) {
                    const std::size_t b = st.ports[j];
                    if (b >= 1 && b <= na) into = static_cast<long long>(r.base[si] + b);
                } else if (j + 1 == st.pts.size() && si + 1 < r.steer.size() && r.steer[si + 1].is_line) {
                    // Stage 1b kBeyondPortal guard: do not skip line_start merely on entering line_area;
                    // require kByDistance (<= 16 u) before advancing onto the forced run-up stretch.
                    into = kNever;
                }
                r.targets.push_back(Target{false, si, j, into});
            }
        }
    }

    // Mononen's simple stupid funnel, as planner.funnel, through (left, right) spans with start and end as
    // zero-width portals. Points keep their z, each its own source's (planner). No point is the one before
    // it (reference, as Detour's appendVertex): a new apex at the last point's place (same, the end's own test)
    // is not appended again, and the earlier point keeps its port; two portals sharing a corner made the same turn
    // twice, so Q3 handed out one target twice. A portal whose segment holds the apex strictly inside it, while the
    // funnel is a point at the apex, is passed untouched (reference): a start on a portal's line opened the first
    // wedge to 180 degrees and the funnel ran straight through a wall (Rust dev4-shared-seams pair 15). A bounded loop: the
    // reference has no bound, and a funnel that does not converge returns what it has plus the end.
    // `idx`, when given, gets each output point's port index (the steer points are unchanged by it).
    // Each non-degenerate portal span is inset inward by min(kBodyR, 0.45 * L) inside funnel() only, keeping
    // Stretch::spans raw for step_push() normals while clearing wall jambs by a full body radius (L > 30 u)
    // and keeping a centered 0.10 * L window on narrow portals (0 < L <= 30 u) without collapsing or inverting.
    static void funnel_into(const V3& start, const V3& end, const std::vector<std::pair<V3, V3>>& spans,
                            std::vector<std::pair<V3, V3>>& ports, std::vector<V3>& out,
                            std::vector<std::size_t>* idx = nullptr) {
        ports.clear();
        ports.reserve(spans.size() + 2);
        ports.push_back({start, start});
        for (const auto& s : spans) {
            const V3& p = s.first;
            const V3& q = s.second;
            const double L = dist2d(p, q);
            if (L > 1e-4) {
                const double f = (std::min)(kBodyR, 0.45 * L) / L;
                ports.push_back({V3{p.x + (q.x - p.x) * f, p.y + (q.y - p.y) * f, p.z + (q.z - p.z) * f},
                                 V3{q.x + (p.x - q.x) * f, q.y + (p.y - q.y) * f, q.z + (p.z - q.z) * f}});
            } else {
                ports.push_back(s);
            }
        }
        ports.push_back({end, end});
        auto tri2 = [](const V3& a, const V3& b, const V3& c) {
            return (c.x - a.x) * (b.y - a.y) - (b.x - a.x) * (c.y - a.y);
        };
        auto same = [](const V3& a, const V3& b) {
            return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) < 1e-6;
        };
        // the apex strictly inside a portal's segment: collinear within 1e-6 of its length squared, 0 < t < 1, and not
        // at either end (reference, the narrow form; an apex at a portal's END is left to the restarts)
        auto holds = [&](const V3& a, const V3& p_, const V3& q_) {
            const double L2 = (q_.x - p_.x) * (q_.x - p_.x) + (q_.y - p_.y) * (q_.y - p_.y);
            if (L2 < 1e-6 || std::fabs(tri2(p_, q_, a)) > 1e-6 * (std::max)(1.0, L2)) return false;
            const double t = ((a.x - p_.x) * (q_.x - p_.x) + (a.y - p_.y) * (q_.y - p_.y)) / L2;
            return 0.0 < t && t < 1.0 && !same(a, p_) && !same(a, q_);
        };
        V3 apex = ports[0].first, pl = ports[0].first, pr = ports[0].second;
        std::size_t ai = 0, li = 0, ri = 0, i = 1;
        out.clear();
        out.push_back(apex);
        if (idx) { idx->clear(); idx->push_back(0); }
        std::size_t guard = 4 * ports.size() * ports.size() + 64;
        while (i < ports.size() && guard-- > 0) {
            const V3& left = ports[i].first;
            const V3& right = ports[i].second;
            if (same(apex, pl) && same(apex, pr) && holds(apex, left, right)) {   // passed, the funnel untouched
                li = ri = i; ++i; continue;
            }
            if (tri2(apex, pr, right) <= 0.0) {
                if (same(apex, pr) || tri2(apex, pl, right) > 0.0) {
                    pr = right; ri = i;
                } else {
                    apex = pl; ai = li;
                    if (!same(out.back(), apex)) { out.push_back(apex); if (idx) idx->push_back(ai); }
                    pl = pr = apex; li = ri = ai; i = ai + 1; continue;
                }
            }
            if (tri2(apex, pl, left) >= 0.0) {
                if (same(apex, pl) || tri2(apex, pr, left) < 0.0) {
                    pl = left; li = i;
                } else {
                    apex = pr; ai = ri;
                    if (!same(out.back(), apex)) { out.push_back(apex); if (idx) idx->push_back(ai); }
                    pl = pr = apex; li = ri = ai; i = ai + 1; continue;
                }
            }
            ++i;
        }
        if (!same(out.back(), end)) { out.push_back(end); if (idx) idx->push_back(ports.size() - 1); }
    }

    static std::vector<V3> funnel(const V3& start, const V3& end, const std::vector<std::pair<V3, V3>>& spans,
                                  std::vector<std::size_t>* idx = nullptr) {
        std::vector<std::pair<V3, V3>> ports;
        std::vector<V3> out;
        funnel_into(start, end, spans, ports, out, idx);
        return out;
    }

    // Q3, per pass: the next thing to do from pos on a found route. THE DLL IS THE ONE JUDGE OF ARRIVAL.
    // A target is done by DISTANCE (within 16 u in plan and 48 u in height of its point; a link's of its landing), or
    // because the body already stands at or beyond it on the route: BEYOND-PORTAL for a walk point, LANDING-AREA or
    // LATER-STRETCH for a link (any later area: a bot that drops or slides ahead is not turned back). A body on an area
    // that is on no part of the route and not a walk step from it is OFF ROUTE, and the walker replans: never "the same
    // link again". Each move-on is recorded in Next::advances with its rule and the body's distance, for the walker's
    // print, so the starting 16 u / 48 u are tuned from rows by rule. vel (optional): for a link's speed and press_in.
    Next route_next(Route& r, const V3& pos, const V3* vel = nullptr) const;

    // Up to `count` targets after the cursor (walk points and link takeoffs), for look and stance readers.
    std::vector<V3> ahead(const Route& r, std::size_t count) const {
        std::vector<V3> out;
        for (std::size_t k = r.cursor + 1; k < r.targets.size() && out.size() < count; ++k) {
            const Target& T = r.targets[k];
            out.push_back(T.link ? r.steer[T.stretch].take : r.steer[T.stretch].pts[T.point]);
        }
        return out;
    }

    static int stance_of(std::uint8_t s) { return s == 0 ? 1 : static_cast<int>(s); }

    // A walk point's area (the one it is in or enters) and the most restrictive stance from the point before it.
    // Ports: 0 the start (in areas[0]), i in 1..n the span into areas[i], n+1 the end (in areas[n]).
    void walk_answer(Next& n, const Stretch& st, std::size_t j) const {
        const std::size_t na = st.areas.size() - 1;
        if (st.ports.size() != st.pts.size()) {   // no port record: the whole corridor, conservatively
            n.area = st.areas.back();
            for (std::uint32_t a : st.areas) n.stance = (std::max)(n.stance, stance_of(f.areas[a].stance));
            return;
        }
        const std::size_t a = (std::min)(st.ports[j - 1], na), b = (std::min)(st.ports[j], na);
        n.area = st.areas[b];
        n.stance = 1;
        for (std::size_t i = a; i <= b; ++i) n.stance = (std::max)(n.stance, stance_of(f.areas[st.areas[i]].stance));
    }

    // A heading a (degrees) clamped into [h0, h1] (h1 < h0 + 360; past 360 when the range crosses north): inside it, a
    // itself; outside, the nearer end by angle (a tie goes to h1). Answered in [0, 360), except a degenerate range
    // (h1 <= h0), which answers h0 exactly. v4.
    static double clamp_heading(double a, double h0, double h1) {
        if (!(h1 > h0)) return h0;
        double t = std::fmod(a - h0, 360.0);
        if (t < 0.0) t += 360.0;
        double y = t <= h1 - h0 ? h0 + t : (t - (h1 - h0) <= 360.0 - t ? h1 : h0);
        y = std::fmod(y, 360.0);
        return y < 0.0 ? y + 360.0 : y;
    }
    // A link step: the member point the route chose, the link's heading and speed band, and press_in from pos and vel.
    // A kind-7 family will choose its takeoff inside the checked span here, once the format carries one.
    void link_answer(Next& n, const Stretch& st, const V3& pos, const V3* vel) const {
        const LinkPair& lp = pairs[st.pair];
        const Link& L = f.links[lp.link];
        n.kind = Next::kLink; n.point = st.take; n.land = st.land; n.link = lp.link; n.link_kind = L.kind;
        // the yaw: the approach heading (from the body to the takeoff) clamped into the link's range [h0, h1]; v2/v3
        // links have h0 = h1, so the yaw is their one heading exactly, as before v4. The run-up is the row's (v4).
        const double ax = st.take.x - pos.x, ay = st.take.y - pos.y;
        n.yaw = std::sqrt(ax * ax + ay * ay) > 1e-6
                    ? clamp_heading(std::atan2(ay, ax) * 180.0 / 3.14159265358979323846, L.heading, L.h1)
                    : clamp_heading(0.5 * (static_cast<double>(L.heading) + L.h1), L.heading, L.h1);
        n.speed_lo = L.vmin; n.speed_hi = L.vmax; n.runup = L.runup;
        n.record = L.source == 1 ? static_cast<long>(L.record) : -1;
        n.stance = (std::max)(stance_of(f.areas[lp.from_area].stance), stance_of(f.areas[lp.to_area].stance));
        const double rad = n.yaw * 3.14159265358979323846 / 180.0, dx = std::cos(rad), dy = std::sin(rad);
        const double along = vel ? vel->x * dx + vel->y * dy : 0.0;
        n.speed = along < n.speed_lo ? n.speed_lo : (along > n.speed_hi ? n.speed_hi : along);
        const double d = (st.take.x - pos.x) * dx + (st.take.y - pos.y) * dy;   // distance to takeoff along yaw
        n.press_in = d <= 0.0 ? 0.0 : (along > 1.0 ? d / along : 999.0);
    }

private:
    static constexpr double kInf = std::numeric_limits<double>::infinity();
    struct Addr { std::int32_t ix, iy; std::uint32_t cell; };
    // The heap order is the reference's (f, g, node): the start -2 and the goal -1 sort before every node on ties.
    struct NItem {
        double f, g;
        std::int64_t n;
        bool operator>(const NItem& o) const {
            if (f != o.f) return f > o.f;
            if (g != o.g) return g > o.g;
            return n > o.n;
        }
    };
    // (b) a 4-ary min-heap over the caller's vector. Measured: no faster than std::priority_queue (within noise),
    // KEPT because its storage stays warm between queries, so a plan in the game process does not allocate and free a
    // heap of up to a few MB each call. Same pop order as any correct heap: the keys (f, g, node) are total and unique.
    struct Heap4 {
        std::vector<NItem>& v;
        explicit Heap4(std::vector<NItem>& storage) : v(storage) { v.clear(); }
        bool empty() const { return v.empty(); }
        void push(const NItem& x) {
            std::size_t i = v.size();
            v.push_back(x);
            while (i > 0) {
                const std::size_t p = (i - 1) / 4;
                if (!(v[p] > x)) break;
                v[i] = v[p];
                i = p;
            }
            v[i] = x;
        }
        NItem pop() {
            const NItem top = v[0];
            const NItem last = v.back();
            v.pop_back();
            if (!v.empty()) {
                std::size_t i = 0;
                const std::size_t n = v.size();
                for (;;) {
                    const std::size_t c0 = 4 * i + 1;
                    if (c0 >= n) break;
                    std::size_t m = c0;
                    const std::size_t ce = (std::min)(c0 + 4, n);
                    for (std::size_t c = c0 + 1; c < ce; ++c)
                        if (v[m] > v[c]) m = c;
                    if (!(last > v[m])) break;
                    v[i] = v[m];
                    i = m;
                }
                v[i] = last;
            }
            return top;
        }
    };
    struct Tree {
        std::vector<double> dist;
        std::vector<std::int64_t> prev;
        std::vector<std::uint32_t> stamp;
        std::vector<std::uint32_t> closed;   // lazily allocated only when use_closed == true
        std::vector<NItem> heap;             // (b) the 4-ary heap's storage, kept between queries
        std::uint32_t gen = 0;
        double goal_dist = kInf;
        std::int64_t goal_prev = kStart;
        bool goal_set = false;
        bool capped = false;
        std::uint32_t last_pops = 0;
        bool has(std::uint32_t n) const { return stamp[n] == gen; }
        double get(std::uint32_t n) const { return stamp[n] == gen ? dist[n] : kInf; }
    };

    // planner.search: A* with h the straight xy at VH (heuristic) or Dijkstra over the whole map (Q4's tree). A node is
    // expanded once (the 1e-9 skip test); a takeoff's only edge is its link; an entry reaches every exit of its area in
    // the exits' order at the straight walk; in the goal's area (target) the goal itself, at f = g.
    // opts and avoid as planner.search: a takeoff whose link is avoided or over the damage cap is reached
    // but not taken; an entry (a walk portal's node or a link's landing) into a forbidden stance class is not taken;
    // the opts' layers add their seconds on entering; then Q13's extra (shape(), extra_on_) adds its own or bars the
    // area, in the reference's order: stance bar, layers, extra.
    bool barred(std::int64_t area, std::uint32_t opts) const {
        const std::uint8_t st = f.areas[static_cast<std::size_t>(area)].stance;
        return ((opts & 0x10u) && st == 2) || ((opts & 0x20u) && st == 3);
    }
    double enter_cost(std::int64_t area, std::uint32_t opts) const {
        double sum = 0.0;
        for (std::size_t k = 0; k < 8; ++k)
            if ((opts & layer_bit(k)) && !layers_[k].empty()) sum += layers_[k][static_cast<std::size_t>(area)];
        return sum;
    }
    bool link_barred(std::uint32_t pair, std::uint32_t opts, const std::vector<std::uint32_t>& avoid,
                     const SpeedCap& cap = {}) const {
        const std::uint32_t li = pairs[pair].link;
        if (std::find(avoid.begin(), avoid.end(), li) != avoid.end()) return true;
        std::uint32_t cap_dmg = (opts >> 8) & 0xFFu;
        if (cap_dmg == 0) cap_dmg = 99;
        else if (cap_dmg == 255) cap_dmg = 0;   // S1.5/S2 1-HP sentinel: strictly 0-damage links only
        const Link& L = f.links[li];
        if (static_cast<double>(L.dmax) > static_cast<double>(cap_dmg)) return true;
        if (cap.active() && L.vmin > 0.0f && (L.kind == kCatch || L.kind == kJump || L.kind == kRunJump)) {
            const double req_min = static_cast<double>(L.vmin) * kSpeedGateRatio;
            const double cap_max = (L.vmax > 0.0f) ? static_cast<double>(L.vmax) * kSpeedMaxRatio : kInf;
            const bool walk_ok   = (cap.max_walk >= req_min) && (cap.max_walk <= cap_max);
            const bool sprint_ok = (cap.max_sprint >= req_min) && (cap.max_sprint <= cap_max);
            if (!(walk_ok || sprint_ok)) return true;
        }
        return false;
    }
    void search(Tree& T, const V3& sp, const V3& tp, std::uint32_t sa, std::uint32_t ta, bool heuristic, bool target,
                const std::vector<std::uint32_t>& avoid, std::uint32_t opts = 0, double gmax = kInf,
                const SpeedCap& cap = {}, PortalExtra portal_extra = {},
                std::uint32_t max_pops = 0u, double h_speed = 0.0, bool use_closed = false,
                bool ignore_soft_extra = false, std::uint32_t lazy_pen_cap = 0u,
                LinkExtra link_extra = {}) {
        const std::size_t nn = nodes.size();
        if (T.dist.size() != nn) {
            T.dist.assign(nn, kInf); T.prev.assign(nn, kStart); T.stamp.assign(nn, 0); T.closed.clear(); T.gen = 0;
        }
        if (use_closed && T.closed.size() != nn) T.closed.assign(nn, 0u);
        if (portal_extra.fn) {
            if (portal_extra_stamp_.size() != nn) {
                portal_extra_stamp_.assign(nn, 0u);
                portal_extra_val_.assign(nn, 0.0);
                portal_extra_gen_ = 0u;
            }
            if (++portal_extra_gen_ == 0u) {
                std::fill(portal_extra_stamp_.begin(), portal_extra_stamp_.end(), 0u);
                portal_extra_gen_ = 1u;
            }
        }
        ++T.gen;
        T.goal_dist = kInf; T.goal_prev = kStart; T.goal_set = false; T.capped = false; T.last_pops = 0u;
        const double hs = (h_speed > 0.0) ? h_speed : VH;
        auto h = [&](const V3& x) { return heuristic ? dist2d(x, tp) / hs : 0.0; };
        // (a), h cached once per node per query, was Measured and gave nothing (within noise): not kept.
        auto hn = [&](std::uint32_t x) { return h(nodes[x].pt); };
        auto relax = [&](std::uint32_t x, double g2, std::int64_t from) {
            if (use_closed && T.closed[x] == T.gen) return false;
            if (g2 < T.get(x) - kEps) {
                T.stamp[x] = T.gen; T.dist[x] = g2; T.prev[x] = from;
                return true;
            }
            return false;
        };
        Heap4 pq(T.heap);
        pq.push(NItem{h(sp), 0.0, kStart});
        while (!pq.empty()) {
            const NItem it = pq.pop();
            const std::int64_t n = it.n;
            const double g = it.g;
            const double dn = n == kStart ? 0.0 : (n == kGoalNode ? T.goal_dist : T.get(static_cast<std::uint32_t>(n)));
            if (g > dn + kEps) continue;
            if (g > gmax) break;         // a bounded tree (Q5): every node at or under gmax is settled; the rest stay above it
            if (n == kGoalNode) return;
            if (use_closed && n >= 0) {
                const auto nu = static_cast<std::uint32_t>(n);
                if (T.closed[nu] == T.gen) continue;
                T.closed[nu] = T.gen;
            }
            if (max_pops > 0u || lazy_pen_cap > 0u) {
                ++T.last_pops;
                const std::uint32_t eff_cap = (lazy_pen_cap > 0u && !extra_touched_.empty()) ? lazy_pen_cap : max_pops;
                if (eff_cap > 0u && T.last_pops > eff_cap) {
                    T.capped = true;
                    return;
                }
            }
            if (n >= 0 && nodes[static_cast<std::size_t>(n)].kind == kNodeLineStart) {
                const Node& N = nodes[static_cast<std::size_t>(n)];
                const LineEdge& LE = line_edges[N.idx];
                if (((opts & 0xFF00u) || !avoid.empty() || cap.active()) && link_barred(LE.pair, opts, avoid, cap)) continue;
                if (opts & (kOptsRun | kOptsSprint)) {
                    const double v = (opts & kOptsSprint) ? 285.0 : 190.0;
                    if (f.links[pairs[LE.pair].link].vmax < v && pair_best_vmax_[LE.pair] >= v) continue;
                }
                bool blocked = false;
                double g2 = g + LE.t_line;
                std::int64_t prev_a = static_cast<std::int64_t>(LE.line_area);
                for (std::uint32_t ci = 1; ci < LE.cor_count; ++ci) {
                    const std::uint32_t mid = line_corridor[LE.cor_first + ci];
                    if ((opts & 0x30u) && barred(mid, opts)) { blocked = true; break; }
#ifndef POLY_MUTANT_NO_SLIVER_PENALTY
                    if (sliver_penalty_enabled_ && mid < sliver_area_.size() && sliver_area_[mid] != 0u) g2 += kSliverPenaltyS;
#endif
                    g2 += crouch_enter_penalty(prev_a, static_cast<std::int64_t>(mid));
                    prev_a = static_cast<std::int64_t>(mid);
                    if (opts & kLayerMask) g2 += enter_cost(mid, opts);
                    if (extra_on_) {
                        const double xa = area_extra_cost(mid);
                        if (xa == kInf) { blocked = true; break; }
                        if (!ignore_soft_extra) g2 += xa;
                    }
                }
                if (blocked) continue;
                if (relax(LE.nt, g2, n)) pq.push(NItem{g2 + hn(LE.nt), g2, LE.nt});
                continue;
            }
            if (n >= 0 && nodes[static_cast<std::size_t>(n)].kind == kNodeTakeoff) {
                const Node& N = nodes[static_cast<std::size_t>(n)];
                if (((opts & 0xFF00u) || !avoid.empty() || cap.active()) && link_barred(N.idx, opts, avoid, cap)) continue;
                if (opts & (kOptsRun | kOptsSprint)) {     // keep pace: a slower variant, where a faster one joins the pair
                    const double v = (opts & kOptsSprint) ? 285.0 : 190.0;
                    if (f.links[pairs[N.idx].link].vmax < v && pair_best_vmax_[N.idx] >= v) continue;
                }
                const std::uint32_t landing = static_cast<std::uint32_t>(N.link_to);
                const std::int64_t la = nodes[landing].entry_area;
                if ((opts & 0x30u) && barred(la, opts)) continue;
                double g2 = g + N.link_time;
                g2 += crouch_enter_penalty(static_cast<std::int64_t>(pairs[N.idx].from_area), la);
#ifndef POLY_MUTANT_NO_SLIVER_PENALTY
                if (sliver_penalty_enabled_ && la >= 0 && static_cast<std::size_t>(la) < sliver_area_.size() &&
                    sliver_area_[static_cast<std::size_t>(la)] != 0u) {
                    g2 += kSliverPenaltyS;
                }
#endif
                if (link_extra.fn && !ignore_soft_extra) {
                    const std::uint32_t link_idx = pairs[N.idx].link;
                    const std::uint8_t link_kind = f.links[link_idx].kind;
                    const double lx = link_extra.fn(link_idx, link_kind, static_cast<std::uint32_t>(la), link_extra.user);
#ifdef ROUTEEXTRA_MUTANT_IGNORES_LINK_EXTRA
                    (void)lx;
#else
                    if (lx > 0.0 && std::isfinite(lx)) g2 += lx;
#endif
                }
                if (opts & kLayerMask) g2 += enter_cost(la, opts);
                if (extra_on_) {
                    const double xa = area_extra_cost(static_cast<std::uint32_t>(la));
                    if (xa == kInf) continue;
                    if (!ignore_soft_extra) g2 += xa;
                }
                if (relax(landing, g2, n)) pq.push(NItem{g2 + hn(landing), g2, landing});
                continue;
            }
            const V3& here = n == kStart ? sp : nodes[static_cast<std::size_t>(n)].pt;
            const std::int64_t area = n == kStart ? static_cast<std::int64_t>(sa) : nodes[static_cast<std::size_t>(n)].entry_area;
            if (area < 0) continue;
            auto edge = [&](std::uint32_t x, double w) {
                double g2 = g + w;
                const std::int64_t ea = nodes[x].entry_area;     // a walk portal's node: the entry of its to-area
                if ((opts & 0x30u) && ea >= 0 && barred(ea, opts)) return;
#ifndef POLY_MUTANT_NO_SLIVER_PENALTY
                if (sliver_penalty_enabled_) {
                    const bool bad_area = (ea >= 0 && static_cast<std::size_t>(ea) < sliver_area_.size() &&
                                           sliver_area_[static_cast<std::size_t>(ea)] != 0u);
                    const bool bad_port = (nodes[x].kind == kNodeWalk && nodes[x].idx < sliver_portal_.size() &&
                                           sliver_portal_[nodes[x].idx] != 0u);
                    if (bad_area || bad_port) g2 += kSliverPenaltyS;
                }
#endif
                if (ea >= 0) g2 += crouch_enter_penalty(area, ea);
                if ((opts & kLayerMask) && ea >= 0) g2 += enter_cost(ea, opts);
                if (extra_on_ && ea >= 0) {
                    const double xa = area_extra_cost(static_cast<std::uint32_t>(ea));
                    if (xa == kInf) return;
                    if (!ignore_soft_extra) g2 += xa;
                }
                if (portal_extra.fn && nodes[x].kind == kNodeWalk) {
                    double px = 0.0;
                    if (portal_extra_stamp_[x] == portal_extra_gen_) {
                        px = portal_extra_val_[x];
                    } else {
                        const double raw = portal_extra.fn(nodes[x].idx, nodes[x].pt, nodes[x].member != 0u, portal_extra.user);
#if defined(CORNERS_MUTANT_PORTAL_TAKES_NEGATIVE)
                        if (std::isfinite(raw)) px = raw;
#elif defined(CORNERS_MUTANT_PORTAL_TAKES_NAN)
                        if (!(raw <= 0.0) && !std::isinf(raw)) px = raw;
#elif defined(CORNERS_MUTANT_PORTAL_TAKES_INF)
                        if (raw > 0.0) px = raw;
#elif defined(CORNERS_MUTANT_PORTAL_IGNORES_EXTRA)
                        (void)raw;
#else
                        if (raw > 0.0 && std::isfinite(raw)) px = raw;
#endif
                        portal_extra_stamp_[x] = portal_extra_gen_;
                        portal_extra_val_[x] = px;
                    }
                    g2 += px;
                }
                if (relax(x, g2, n)) pq.push(NItem{g2 + hn(x), g2, x});
            };
            const double area_spd = area_walk_speed(static_cast<std::uint32_t>(area));
            if (stored_edges && edge_at_.empty()) build_edges();
            if (n == kStart || !stored_edges) {
                for (std::uint32_t x : exits_[static_cast<std::size_t>(area)]) edge(x, dist2d(here, nodes[x].pt) / area_spd);
            } else {
                const std::size_t nn_ = static_cast<std::size_t>(n);
                for (std::uint32_t e = edge_at_[nn_]; e < edge_at_[nn_ + 1]; ++e) edge(edge_to_[e], edge_w_[e]);
            }
            if (target && area == static_cast<std::int64_t>(ta)) {
                const double g2 = g + dist2d(here, tp) / area_spd;
                if (g2 < T.goal_dist - kEps) {
                    T.goal_dist = g2; T.goal_prev = n; T.goal_set = true;
                    pq.push(NItem{g2, g2, kGoalNode});
                }
            }
        }
    }
    // A portal is a STEP when BOTH its two areas' floor planes AND their cells nearest the walk point differ by more than
    // this (area-plane-height): a ramp's side step (9-14 u) is one; two pieces of one smooth slope are not.
    static constexpr double kStepPortal = 6.0;
    // The cell of area a nearest the walk point pt in plan: the 3 x 3 addresses round pt's own (rounded half to even),
    // within 1.5 cells; ties nearer in height to pt, then the lower cell index. Its z in *z.
    bool near_cell_z(std::uint32_t a, const V3& pt, double* z) const {
        const double cell = f.h.cell, r2 = 2.25 * cell * cell;
        const std::int32_t cx = static_cast<std::int32_t>(std::nearbyint(pt.x / cell));
        const std::int32_t cy = static_cast<std::int32_t>(std::nearbyint(pt.y / cell));
        bool found = false;
        double bd = 0.0, bdz = 0.0;
        std::uint32_t bc = 0;
        for (std::int32_t ix = cx - 1; ix <= cx + 1; ++ix) {
            auto lo = std::lower_bound(addr_.begin(), addr_.end(), Addr{ix, cy - 1, 0}, [](const Addr& u, const Addr& v) {
                return u.ix != v.ix ? u.ix < v.ix : u.iy < v.iy;
            });
            for (auto it = lo; it != addr_.end() && it->ix == ix && it->iy <= cy + 1; ++it) {
                const Cell& c = f.cells[it->cell];
                if (c.area != a) continue;
                const double ex = c.ix * cell - pt.x, ey = c.iy * cell - pt.y, d2 = ex * ex + ey * ey;
                if (d2 > r2) continue;
                const double dz = std::fabs(static_cast<double>(c.z) - pt.z);
                if (!found || d2 < bd || (d2 == bd && (dz < bdz || (dz == bdz && it->cell < bc)))) {
                    found = true; bd = d2; bdz = dz; bc = it->cell;
                }
            }
        }
        if (found) *z = f.cells[bc].z;
        return found;
    }
    double plane_z(std::uint32_t a, double x, double y) const {
        const Area& A = f.areas[a];
        return static_cast<double>(A.pa) * x + static_cast<double>(A.pb) * y + static_cast<double>(A.pc);
    }
    bool inside_area(std::uint32_t a, double x, double y) const {   // convex, counter-clockwise (the loader's check)
        const Area& A = f.areas[a];
        for (std::uint32_t i = 0; i < A.nv; ++i) {
            const std::uint32_t k = A.first + i, k2 = A.first + (i + 1) % A.nv;
            const double ex = f.vx[k2] - f.vx[k], ey = f.vy[k2] - f.vy[k];
            if (ex * (y - f.vy[k]) - ey * (x - f.vx[k]) < -1e-9) return false;
        }
        return true;
    }
    // How far (x, y) lies inside convex area a: the least distance to its edges' lines (negative outside).
    double inside_by(std::uint32_t a, double x, double y) const {
        const Area& A = f.areas[a];
        double m = kInf;
        for (std::uint32_t i = 0; i < A.nv; ++i) {
            const std::uint32_t k = A.first + i, k2 = A.first + (i + 1) % A.nv;
            const double ex = f.vx[k2] - f.vx[k], ey = f.vy[k2] - f.vy[k];
            const double L = std::sqrt(ex * ex + ey * ey);
            if (L > 0.0) m = (std::min)(m, (ex * (y - f.vy[k]) - ey * (x - f.vx[k])) / L);
        }
        return m;
    }
    // Is walk point j of a stretch on a STEP portal Q3 can aim across? Then *push is a point across it (step_push).
    bool step_portal(const Stretch& st, std::size_t j, V3* push) const {
        if (st.ports.size() != st.pts.size() || j >= st.pts.size()) return false;
        if (st.lead_mask.size() == st.pts.size() && st.lead_mask[j] != 0) return false;
        const std::size_t b = st.ports[j], na = st.areas.size() - 1;
        if (b < 1 || b > na || b - 1 >= st.spans.size()) return false;
        return step_push(st.areas[b - 1], st.areas[b], st.spans[b - 1].first, st.spans[b - 1].second, st.pts[j], push) == 1;
    }
public:
    // A STEP (area-plane-height): the planes of from and into differ at the walk point pt by more
    // than 6 u, AND the cells of from and into nearest pt (near_cell_z) differ by more than 6 u. The planes keep a stair's
    // own risers from reading as steps (two pieces of one slope agree there); the cells keep a plane that strays from its
    // cells (an area's worst residual: 42 u on a Highrise stair) from hiding a real step or inventing one. Before
    // the planes alone decided, against 6 u plus both areas' devs, and a stair's dev hid the steps of 388 portals into it.
    // No cell of a side within 1.5 cells of pt: the pre-pin-15 rule decides (counted). Its push, rule C
    // (after AB-p12, where 's 8 u push landed ON an 8 u strip's far border, on no cell, and the bot
    // fell): from pt moved half a cell along the span (p, q) toward its middle (at most to the middle), 16, 8 or 4 u
    // along the span's normal toward into; a ZERO-LENGTH span has no normal, so from pt itself toward into's centroid
    // (steppt-7d4: held a body 5 min on such a corner). The first point whose Q1 at r 0 is a cell of into AND
    // which lies at least half a cell inside into's border is the push. None: not treated as a step; the distance rule
    // passes it, as before. (took the first point inside into's polygon, border included: the walk point
    // sits on a cell edge and 16 and 8 u are whole cells, so most pushes landed exactly on a border.)
    // Answers 0: not a step; 1: a step, *push set; 2: a step with no aim (passed by distance).
    int step_push(std::uint32_t from, std::uint32_t into, const V3& p, const V3& q, const V3& pt, V3* push,
                  bool* fell_back = nullptr) const {
        *push = pt;
        if (fell_back) *fell_back = false;
        const double planes = std::fabs(plane_z(into, pt.x, pt.y) - plane_z(from, pt.x, pt.y));
        // (polygon's read): an area's plane may lie up to its dev off its floor (a floor region within a
        // height band), so two planes within 6 u prove "no step" only when they are within 6 u less both devs; between,
        // the nearest cells decide, as above 6 u (on hr18b this turns 24 of 9,039 low-plane portals into steps)
        const double devs = (std::max)(0.0, static_cast<double>(f.areas[from].dev)) +
                            (std::max)(0.0, static_cast<double>(f.areas[into].dev));
        if (planes <= kStepPortal - devs) return 0;
        double zf = 0.0, zi = 0.0;
        const bool has_f = near_cell_z(from, pt, &zf), has_i = near_cell_z(into, pt, &zi);
        if (has_f && has_i) {
            if (std::fabs(zi - zf) <= kStepPortal) return 0;
        } else {
            // the cells cannot judge here (no cell of a side within 1.5 cells of pt): the pre-pin-15 rule decides, the
            // planes against 6 u plus both devs, so changes nothing where the cells have no say
            ++step_fallbacks_;
            if (fell_back) *fell_back = true;
            if (planes <= kStepPortal + static_cast<double>(f.areas[from].dev) + static_cast<double>(f.areas[into].dev)) return 0;
            if (!has_i) zi = plane_z(into, pt.x, pt.y);      // no cell of into near pt: probe at its plane, as before
        }
        const double half = static_cast<double>(f.h.cell) / 2.0;
        double dx = -(q.y - p.y), dy = q.x - p.x;    // p is LEFT of travel, so this normal points from -> into
        double L = std::sqrt(dx * dx + dy * dy);
        double sx = pt.x, sy = pt.y;
        if (L <= 1e-9) {
            const Area& A = f.areas[into];
            double cx = 0.0, cy = 0.0;
            for (std::uint32_t i = 0; i < A.nv; ++i) { cx += f.vx[A.first + i]; cy += f.vy[A.first + i]; }
            if (A.nv > 0) { cx /= A.nv; cy /= A.nv; }
            dx = cx - pt.x; dy = cy - pt.y;
            L = std::sqrt(dx * dx + dy * dy);
        } else {
            const double mx = (p.x + q.x) / 2.0 - pt.x, my = (p.y + q.y) / 2.0 - pt.y;
            const double ml = std::sqrt(mx * mx + my * my);
            if (ml > 1e-9) { const double sh = (std::min)(half, ml); sx += mx / ml * sh; sy += my / ml * sh; }
        }
        if (!(L > 1e-9)) return 2;
        dx /= L; dy /= L;
        for (const double k : {16.0, 8.0, 4.0}) {
            // probed at the into side's cell height, and the push takes the matched cell's z: before, both were
            // into's plane at (x, y), the only route point that carried a plane z (up to 16 u off its floor on Highrise)
            const double x = sx + dx * k, y = sy + dy * k;
            const Projection pr = project(V3{x, y, zi});
            if (pr.ok && pr.area == into && inside_by(into, x, y) >= half - 1e-6) { *push = V3{x, y, pr.z}; return 1; }
        }
        return 2;
    }
private:
    // Fix 1B (Guardrail 1): fixed run-up start point for the final walk target before a
    // kCatch / kJump / kRunJump link with runup > 0 or vmin > 120. Computed strictly from fixed link geometry
    // (st.take & midpoint of [L.heading, L.h1], never pos-dependent n.yaw) and clamped strictly inside convex
    // from_area via ray_poly_interval() + project(r=16) so q3_holds() is invariant and never aims off-area.
    bool link_runup_aim(const Route& r, std::size_t ti, V3* out) const {
        if (ti + 1 >= r.targets.size()) return false;
        const Target& T = r.targets[ti];
        const Target& Tn = r.targets[ti + 1];
        if (T.link || !Tn.link) return false;
        const Stretch& st = r.steer[T.stretch];
        if (st.is_line || T.point + 1 != st.pts.size()) return false;
        const Stretch& lst = r.steer[Tn.stretch];
        const LinkPair& lp = pairs[lst.pair];
        const Link& L = f.links[lp.link];
        if (L.kind != kCatch && L.kind != kJump && L.kind != kRunJump) return false;
        if (L.flags & kLinkRestOnly) return false;
        if (!(L.runup > 0.0f || L.vmin > 120.0f)) return false;
        const double floor_back = L.vmin >= 210.0f ? 72.0 : 48.0;
        double want_back = (std::max)(static_cast<double>(L.runup), floor_back);
        if (want_back < 48.0) want_back = 48.0;
        if (want_back > 128.0) want_back = 128.0;
        const double yaw = (L.h1 > L.heading) ? 0.5 * (static_cast<double>(L.heading) + static_cast<double>(L.h1))
                                              : static_cast<double>(L.heading);
        const double rad = yaw * (3.14159265358979323846 / 180.0);
        const double dx = -std::cos(rad), dy = -std::sin(rad);
        double s_enter = 0.0, s_exit = 0.0;
        if (!ray_poly_interval(f, lp.from_area, lst.take.x, lst.take.y, dx, dy, 1e-3, &s_enter, &s_exit)) return false;
        const double back = (std::min)(want_back, s_exit - 4.0);
        if (back < (std::max)(8.0, s_enter + 1.0)) return false;
        const double rx = lst.take.x + back * dx, ry = lst.take.y + back * dy;
        double rz = lst.take.z;
        if (!near_cell_z(lp.from_area, V3{rx, ry, lst.take.z}, &rz)) rz = plane_z(lp.from_area, rx, ry);
        const Projection pr = project(V3{rx, ry, rz}, 16.0);
        if (!pr.ok || pr.area != lp.from_area) return false;
        *out = V3{rx, ry, pr.z};
        return true;
    }
    static bool reached(const V3& pos, const V3& t, double r = 16.0, double rz = 48.0) {
        return dist2d(pos, t) <= r && std::fabs(pos.z - t.z) <= rz;
    }
    static bool ray_poly_interval(const AreaFile& af, std::uint32_t area, double ox, double oy, double dx, double dy,
                                  double eps, double* s_enter_out, double* s_exit_out) {
        const Area& A = af.areas[area];
        double s_enter = -kInf, s_exit = kInf;
        for (std::uint32_t i = 0; i < A.nv; ++i) {
            const std::uint32_t k0 = A.first + i, k1 = A.first + (i + 1) % A.nv;
            const double x0 = af.vx[k0], y0 = af.vy[k0];
            const double ex = af.vx[k1] - x0, ey = af.vy[k1] - y0;
            const double ln = std::sqrt(ex * ex + ey * ey);
            if (ln < 1e-12) continue;
            const double num = (ex * (oy - y0) - ey * (ox - x0)) / ln;
            const double den = (ey * dx - ex * dy) / ln;
            if (den > 1e-12) {
                s_exit = (std::min)(s_exit, num / den);
            } else if (den < -1e-12) {
                s_enter = (std::max)(s_enter, num / den);
            } else if (num < -eps) {
                return false;
            }
        }
        if (s_enter > s_exit + eps || s_exit < 0.0) return false;
        *s_enter_out = (std::max)(0.0, s_enter);
        *s_exit_out = (std::max)(0.0, s_exit);
        return true;
    }
    static double dist_point_to_seg_2d(const V3& p, const V3& q, double x, double y) {
        const double vx = q.x - p.x, vy = q.y - p.y;
        const double l2 = vx * vx + vy * vy;
        if (l2 < 1e-9) return std::sqrt((x - p.x) * (x - p.x) + (y - p.y) * (y - p.y));
        double t = ((x - p.x) * vx + (y - p.y) * vy) / l2;
        if (t < 0.0) t = 0.0;
        else if (t > 1.0) t = 1.0;
        const double cx = p.x + t * vx, cy = p.y + t * vy;
        return std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
    }
    double portal_step_dz(std::uint32_t prev_a, std::uint32_t cur_a, double ex, double ey, double ref_z) const {
        double zc = 0.0, zp = 0.0;
        const V3 pt{ex, ey, ref_z};
        if (near_cell_z(cur_a, pt, &zc) && near_cell_z(prev_a, pt, &zp)) return std::fabs(zc - zp);
        return std::fabs(plane_z(cur_a, ex, ey) - plane_z(prev_a, ex, ey));
    }
    struct LineGeom {
        bool ok = false;
        std::uint32_t line_area = 0;
        V3 line_start{};
        double le = 0.0, room = 0.0;
        std::vector<std::uint32_t> corridor;
        std::vector<std::uint32_t> portals;
        bool step_crossed = false;
    };
    LineGeom measure_line_room(std::uint32_t from_area, const V3& take, double ax, double ay, double lf,
                               const std::vector<std::vector<std::uint32_t>>& incoming) const {
        LineGeom out;
        out.line_area = from_area;
        out.line_start = take;
        const double alen = std::sqrt(ax * ax + ay * ay);
        if (alen < 1e-6 || lf <= 0.0) return out;
        ax /= alen; ay /= alen;
        const double dx = -ax, dy = -ay;
        const double ox = take.x, oy = take.y, oz = take.z;

        std::uint32_t cur_area = from_area;
        double cur_z = oz;
        std::vector<std::uint32_t> visited{cur_area};
        auto was_visited = [&](std::uint32_t a) {
            return std::find(visited.begin(), visited.end(), a) != visited.end();
        };
        struct Seg { std::uint32_t area; double s_in, s_out; };
        std::vector<Seg> rev_segs;
        std::vector<std::uint32_t> rev_portals;
        bool step_crossed = false;

        double cur_s = 0.0, cur_exit = 0.0;
        if (!ray_poly_interval(f, cur_area, ox, oy, dx, dy, 1e-3, &cur_s, &cur_exit)) {
            bool found = false;
            const double lip_tol = static_cast<double>(f.h.cell) * 0.6;
            for (const std::uint32_t pid : incoming[cur_area]) {
                const Portal& P = f.portals[pid];
                if (dist_point_to_seg_2d(P.p, P.q, ox, oy) > lip_tol) continue;
                double ps_in = 0.0, ps_out = 0.0;
                if (!ray_poly_interval(f, P.from, ox, oy, dx, dy, 1e-3, &ps_in, &ps_out)) continue;
                if (ps_in > lip_tol || ps_out <= ps_in + 1e-3) continue;
                const double dz = portal_step_dz(P.from, cur_area, ox, oy, oz);
                if (dz > kStepZ) continue;
                rev_segs.push_back(Seg{cur_area, 0.0, ps_in});
                rev_portals.push_back(pid);
                visited.push_back(P.from);
                step_crossed = step_crossed || (dz > kStepPortal);
                cur_area = P.from;
                cur_s = ps_in;
                cur_exit = ps_out;
                found = true;
                break;
            }
            if (!found) return out;
        }

        auto finalize_at = [&](double le_val, double room_val) -> LineGeom {
            std::size_t idx = rev_segs.size() - 1;
            while (idx > 0 && le_val < rev_segs[idx].s_in - 1e-6) --idx;
            const std::uint32_t la = rev_segs[idx].area;
            const double s_in = rev_segs[idx].s_in, s_out = rev_segs[idx].s_out;
            if (le_val > s_out) {
                const double seg_l = (std::max)(0.0, s_out - s_in);
                le_val = (std::max)(s_in, s_out - (std::min)(kWallInset, 0.25 * seg_l));
            }
            if (le_val < s_in) le_val = s_in;
            const double ls_x = ox + le_val * dx, ls_y = oy + le_val * dy;
            double ls_z = 0.0;
            if (!near_cell_z(la, V3{ls_x, ls_y, cur_z}, &ls_z)) ls_z = plane_z(la, ls_x, ls_y);
            const bool inside = inside_by(la, ls_x, ls_y) >= -1e-2;
            LineGeom g;
            g.line_area = la;
            g.line_start = V3{ls_x, ls_y, ls_z};
            g.le = le_val;
            g.room = room_val;
            g.step_crossed = step_crossed;
            g.corridor.reserve(idx + 1);
            for (std::size_t k = idx + 1; k > 0; --k) g.corridor.push_back(rev_segs[k - 1].area);
            g.portals.reserve(idx);
            for (std::size_t k = idx; k > 0; --k) g.portals.push_back(rev_portals[k - 1]);
            g.ok = (le_val >= kMinLineLen) && inside;
            return g;
        };

        for (int hop = 0; hop < kMaxLineHops; ++hop) {
            rev_segs.push_back(Seg{cur_area, cur_s, cur_exit});
            if (cur_exit >= lf) return finalize_at(lf, lf);
            const double ex = ox + cur_exit * dx, ey = oy + cur_exit * dy;
            bool stepped = false;
            for (const std::uint32_t pid : incoming[cur_area]) {
                const Portal& P = f.portals[pid];
                if (was_visited(P.from)) continue;
                if (dist_point_to_seg_2d(P.p, P.q, ex, ey) > kPortalHitTol) continue;
                double ps_in = 0.0, ps_out = 0.0;
                if (!ray_poly_interval(f, P.from, ex, ey, dx, dy, 0.25, &ps_in, &ps_out)) continue;
                if (ps_out <= 1e-2) continue;
                const double dz = portal_step_dz(P.from, cur_area, ex, ey, cur_z);
                if (dz > kStepZ) continue;
                double z_next = 0.0;
                if (!near_cell_z(P.from, V3{ex, ey, cur_z}, &z_next)) z_next = plane_z(P.from, ex, ey);
                visited.push_back(P.from);
                rev_portals.push_back(pid);
                step_crossed = step_crossed || (dz > kStepPortal);
                cur_area = P.from;
                cur_s = cur_exit + ps_in;
                cur_exit = cur_exit + ps_out;
                cur_z = z_next;
                stepped = true;
                break;
            }
            if (!stepped) {
                const double room = cur_exit;
                const double seg_len = (std::max)(0.0, cur_exit - cur_s);
                const double inset = seg_len < 2.0 * kWallInset ? 0.25 * seg_len : kWallInset;
                const double le = (std::max)(0.0, room - inset);
                return finalize_at(le, room);
            }
        }
        return finalize_at((std::max)(0.0, cur_exit - kWallInset), cur_exit);
    }
    void build_line_start_nodes();
    bool line_start_enabled_ = false;
    bool line_start_native_fallback_ = true;
    bool crouch_cost_enabled_ = false;
    bool sliver_penalty_enabled_ = true;
    bool last_mutant_nolinks_ = false;
    std::vector<std::uint8_t> sliver_area_;
    std::vector<std::uint8_t> sliver_portal_;
    std::unordered_map<std::uint32_t, LineSpec> line_specs_;
    std::vector<Addr> addr_;
    mutable long step_fallbacks_ = 0;         // step_push calls the cells could not judge ('s fallback)
    std::uint16_t active_ = 0;                // v5: the active mask the file was read under
    std::size_t absent_areas_ = 0;
    std::uint32_t filtered_kcatch_ = 0;
    std::vector<bool> link_absent_;           // v5: links absent under it (they keep their index, make no pair)
    std::vector<std::pair<V3, V3>> entry_;
    std::vector<std::vector<std::uint32_t>> exits_, entries_;
    Tree rt_, qt_;                 // Q2's search, and Q4's cached tree
    std::vector<std::uint32_t> edge_at_, edge_to_;   // (2) the stored in-area edges, per entry node
    std::vector<double> edge_w_;
    std::vector<std::int64_t> comp_;                  // (1) each area's component, and what each component reaches
    std::vector<std::uint64_t> reach_;
    std::size_t ncomp_ = 0, words_ = 0;
    bool tree_valid_ = false;
    V3 tree_key_;
    std::uint32_t tree_opts_ = 0;                          // the rest of Q4's tree key (planner.dist)
    std::vector<std::uint32_t> tree_avoid_;
    double tree_bound_ = kInf;                             // the tree's walk-cost bound (Q5's cut), kInf when whole
    std::uint64_t tree_gen_ = 0;
    using ExtraFn = double (*)(std::uint32_t area, void* user);
    double area_extra_cost(std::uint32_t a) {
        if (!extra_fn_) return extra_[a];
        if (extra_stamp_[a] != extra_gen_) {
            extra_stamp_[a] = extra_gen_;
            const double x = extra_fn_(a, extra_user_);
#if defined(ROUTEEXTRA_MUTANT_TAKES_NEGATIVE)
            const bool take = (x != 0.0 && std::isfinite(x));
#elif defined(ROUTEEXTRA_MUTANT_TAKES_NAN)
            const bool take = (!(x <= 0.0) && !std::isinf(x));
#elif defined(ROUTEEXTRA_MUTANT_TAKES_INF)
            const bool take = (x > 0.0);
#else
            const bool take = (x > 0.0 && std::isfinite(x));
#endif
            if (take) {
                extra_[a] = x;
                extra_touched_.push_back(a);
            }
        }
        return extra_[a];
    }
    std::array<std::vector<double>, 8> layers_;            // Q12: per layer, seconds added on entering each area
    std::vector<double> extra_;                            // Q13 / route_extra: this call's extra per area (kInf barred), else 0
    std::vector<std::uint32_t> extra_stamp_;               // sparse lazy route_extra() eval stamp per area
    std::vector<std::uint32_t> extra_touched_;             // sparse list of non-zero extra_ slots to zero on exit
    std::uint32_t extra_gen_ = 0u;
    std::vector<double> portal_extra_val_;                 // per-search generation-stamped PortalExtra cache per node
    std::vector<std::uint32_t> portal_extra_stamp_;
    std::uint32_t portal_extra_gen_ = 0u;
    ExtraFn extra_fn_ = nullptr;
    void* extra_user_ = nullptr;
    bool extra_on_ = false;
    std::uint64_t layer_gen_ = 1;
    std::vector<std::vector<std::uint32_t>> area_cells_;   // Q5: each area's cells in cell index order
    // Reusable scratch vectors across route()/steer()/make_walk_stretch()/funnel() plans (zero steady-state allocs):
    std::vector<std::uint32_t> route_seq_;
    std::vector<std::pair<V3, V3>> steer_spans_;
    std::vector<std::uint8_t> steer_span_ow_;
    std::vector<std::uint32_t> steer_areas_;
    mutable std::vector<std::uint8_t> ws_has_lead_;
    mutable std::vector<V3> ws_lead_for_;
    mutable std::vector<std::uint8_t> ws_has_swing_;
    mutable std::vector<V3> ws_swing_for_;
    mutable std::vector<std::pair<V3, V3>> ws_aug_spans_;
    mutable std::vector<std::size_t> ws_span_port_id_;
    mutable std::vector<std::uint8_t> ws_span_is_lead_;
    mutable std::vector<std::size_t> ws_aug_ports_;
    mutable std::vector<std::pair<V3, V3>> funnel_ports_;
};

#if !defined(BOTNAV_USE_SPLIT_TU) || defined(BOTNAV_TU_POLY_IMPL)
#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
Route Planner::route_projected(const V3& sp, const Projection& from_proj, const V3& tp, const Projection& to_proj,
                      const std::vector<std::uint32_t>& avoid, std::uint32_t opts,
                      SpeedCap cap, PortalExtra portal_extra,
                      const CornerSwingSpec& corner_swing, LinkExtra link_extra,
                      bool preserve_soft_on_fallback) {
    Route r;
    r.from = from_proj;
    r.to = to_proj;
    if (!r.from.ok || !r.to.ok || r.from.area >= f.areas.size() || r.to.area >= f.areas.size()) {
        r.why = "a point is on no floor cell";
        return r;
    }
    const std::uint32_t sa = r.from.area, ta = r.to.area;
    if (!reaches(sa, ta)) { r.why = "no route"; return r; }   // (1): the components say so, no search
    // Q13's extra bars the goal's own area: every route enters it (only the start's area is never entered), so a
    // search could only exhaust the graph to say "no route" (the glue paid >= 4.4 ms for one)
    if (extra_on_ && sa != ta && area_extra_cost(ta) == kInf) { r.why = "no route"; return r; }
    ++route_searches;
    // Per-search A* expansion cap + fast closed-set weighted fallback:
    // Bounds worst-case A* pops on huge maps (>32k nodes, e.g. mp_derail 87,789 nodes / 38,045 portals)
    // and on penalized searches (extra_on_ || portal_extra.fn) so a single cross-map or unreachable
    // route.not_found can never burn 20-40 ms on one 50 ms tick. Small/medium unpenalized maps (<=32k
    // nodes: Dome, Favela, Rust, Terminal, Seatown, Highrise) keep max_pops = 0 (100% bit-identical).
    static constexpr std::size_t kHugeGraphNodes = 32768u;
    static constexpr std::uint32_t kPenalizedPopsNormal = 12000u;
    static constexpr std::uint32_t kPenalizedPopsHuge   = 4500u;
    static constexpr std::uint32_t kSoftFirstPopsHuge   = 1800u;
    static constexpr std::uint32_t kPlainPopsHuge       = 6000u;
    static constexpr std::uint32_t kSoftFallbackMaxPops = 5500u;
    static constexpr std::uint32_t kFallbackMaxPops     = 12000u;
    static constexpr double kFallbackHSpeed             = 100.0;  // closed-set weighted A* (w = 1.90x over kRun)
#ifdef ROUTEEXTRA_MUTANT_LINK_EXTRA_SHRINKS_HUGE_POP_CAP
    const bool static_penalized = (extra_on_ && !extra_fn_) || (portal_extra.fn != nullptr) || (link_extra.fn != nullptr);
#else
    const bool static_penalized = (extra_on_ && !extra_fn_) || (portal_extra.fn != nullptr);
#endif
    const bool huge = (nodes.size() > kHugeGraphNodes);
    std::uint32_t first_cap = 0u;
    std::uint32_t pen_cap = 0u;
#ifndef CORNERS_MUTANT_ASTAR_NO_POP_CAP
    if (search_pop_cap_override > 0u) {
        first_cap = search_pop_cap_override;
        pen_cap = search_pop_cap_override;
    } else {
        pen_cap = huge ? (preserve_soft_on_fallback ? kSoftFirstPopsHuge : kPenalizedPopsHuge) : kPenalizedPopsNormal;
        if (static_penalized) first_cap = pen_cap;
        else if (huge) first_cap = kPlainPopsHuge;
    }
#endif
    last_first_cap = first_cap;
    search(rt_, sp, tp, sa, ta, true, true, avoid, opts, kInf, cap, portal_extra, first_cap,
           0.0, false, false, (extra_on_ && extra_fn_) ? pen_cap : 0u, link_extra);
    last_search_pops = rt_.last_pops;
    if (!rt_.goal_set && rt_.capped) {
        // 1) When requested by live bot routing (preserve_soft_on_fallback), try closed-set weighted A*
        // PRESERVING soft detour extras (split corridors, sky_shadow, covpath, killboxes).
        const bool has_soft = (extra_on_ && (!extra_fn_ || !extra_touched_.empty())) ||
                              (portal_extra.fn != nullptr) || (link_extra.fn != nullptr);
        if (preserve_soft_on_fallback && has_soft && search_pop_cap_override == 0u) {
            search(rt_, sp, tp, sa, ta, true, true, avoid, opts, kInf, cap, portal_extra,
                   kSoftFallbackMaxPops, kFallbackHSpeed, true, false, 0u, link_extra);
            last_search_pops += rt_.last_pops;
        }
        // 2) Last-resort fallback: drop soft detour extras (preserving kInf hard bars) if still capped.
        if (!rt_.goal_set) {
            search(rt_, sp, tp, sa, ta, true, true, avoid, opts, kInf, cap, PortalExtra{},
                   kFallbackMaxPops, kFallbackHSpeed, true, true, 0u, LinkExtra{});
            last_search_pops += rt_.last_pops;
            ++route_cap_fallbacks;
        }
    }
    if (!rt_.goal_set) { r.why = "no route"; return r; }
    route_seq_.clear();
    for (std::int64_t n = rt_.goal_prev; n >= 0; n = rt_.prev[static_cast<std::size_t>(n)])
        route_seq_.push_back(static_cast<std::uint32_t>(n));
    std::reverse(route_seq_.begin(), route_seq_.end());
    r.path.reserve(route_seq_.size() + 1);
    std::uint32_t area = sa;
    entry_[sa] = {sp, sp};
    V3 here = sp;
    double plan_len = 0.0;
    for (std::uint32_t n : route_seq_) {
        const Node& N = nodes[n];
        plan_len += dist2d(here, N.pt);
        here = N.pt;
        if (N.kind == kNodeWalk) {
            r.path.push_back(PathStep{area, kViaWalk, N.idx});
            area = f.portals[N.idx].to;
            entry_[area] = {N.pt, N.pt};
        } else if (N.kind == kNodeLineStart) {
            const LineEdge& LE = line_edges[N.idx];
            r.path.push_back(PathStep{area, kViaLine, N.idx});
            area = line_corridor[LE.cor_first + LE.cor_count - 1];
        } else if (N.kind == kNodeTakeoff) {
            const Node& Lnd = nodes[static_cast<std::size_t>(N.link_to)];
            r.path.push_back(PathStep{area, kViaLink, N.idx});
            area = static_cast<std::uint32_t>(Lnd.entry_area);
            entry_[area] = {N.pt, Lnd.pt};
        }
    }
    r.path.push_back(PathStep{area, kViaNone, 0});
    r.plan_length = plan_len + dist2d(here, tp);
    r.found = true;
    r.cost = rt_.goal_dist;
    steer(r, sp, tp, corner_swing);
    return r;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
void Planner::steer(Route& r, const V3& sp, const V3& tp, const CornerSwingSpec& corner_swing) {
    r.steer.clear();
    V3 cur = sp;
    steer_spans_.clear();
    steer_span_ow_.clear();
    steer_areas_.assign(1, r.path[0].area);
    for (std::size_t i = 0; i + 1 < r.path.size(); ++i) {
        const PathStep& s = r.path[i];
        const std::uint32_t bnext = r.path[i + 1].area;
        if (s.via == kViaWalk) {
            steer_spans_.push_back({f.portals[s.idx].p, f.portals[s.idx].q});
            steer_span_ow_.push_back(f.portals[s.idx].one_way);
            steer_areas_.push_back(bnext);
        } else if (s.via == kViaLine) {
            const LineEdge& LE = line_edges[s.idx];
            r.steer.push_back(make_walk_stretch(cur, LE.start, steer_spans_, steer_span_ow_, steer_areas_, corner_swing));
            Stretch wl;
            wl.is_line = true;
            wl.pair = LE.pair;
            wl.pts = {LE.start, LE.take};
            wl.areas.assign(line_corridor.begin() + LE.cor_first,
                            line_corridor.begin() + LE.cor_first + LE.cor_count);
            wl.spans.reserve(LE.port_count);
            for (std::uint32_t pi = 0; pi < LE.port_count; ++pi) {
                const Portal& P = f.portals[line_portals[LE.port_first + pi]];
                wl.spans.push_back({P.p, P.q});
            }
            wl.ports = {0, wl.areas.size()};
            r.steer.push_back(std::move(wl));
            cur = LE.take;
            steer_spans_.clear();
            steer_span_ow_.clear();
            steer_areas_.assign(1, bnext);
        } else {
            const auto& en = entry_[bnext];
            const bool preceded_by_line = !r.steer.empty() && r.steer.back().is_line &&
                                          dist2d(r.steer.back().pts.back(), en.first) < 1e-4;
            if (!preceded_by_line) {
                r.steer.push_back(make_walk_stretch(cur, en.first, steer_spans_, steer_span_ow_, steer_areas_, corner_swing));
            }
            Stretch l;
            l.link = true; l.pair = s.idx; l.take = en.first; l.land = en.second;
            r.steer.push_back(std::move(l));
            cur = en.second;
            steer_spans_.clear();
            steer_span_ow_.clear();
            steer_areas_.assign(1, bnext);
        }
    }
    r.steer.push_back(make_walk_stretch(cur, tp, steer_spans_, steer_span_ow_, steer_areas_, corner_swing));
    index_targets(r);
    r.length = 0.0;
    for (const Stretch& st : r.steer) {
        if (st.link) { r.length += dist2d(st.take, st.land); continue; }
        for (std::size_t i = 1; i < st.pts.size(); ++i) r.length += dist2d(st.pts[i - 1], st.pts[i]);
    }
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
Next Planner::route_next(Route& r, const V3& pos, const V3* vel) const {
    Next n;
    if (!r.found) { n.kind = Next::kNone; n.why = r.why.empty() ? "no route" : r.why; return n; }
    // where the body stands along the route: the first position of its area at or after the current target's
    // stretch, so a revisited area does not jump ahead. -1: on the route only behind that; -2: on none of it;
    // -3: in the air or over no floor (not judged).
    const Projection p = project(pos, 16.0);
    long long at = -3;
    if (p.ok) {
        at = -2;
        const std::size_t from = r.cursor < r.targets.size() ? r.base[r.targets[r.cursor].stretch] : r.order.size();
        for (std::size_t i = 0; i < r.order.size(); ++i) {
            if (r.order[i] != p.area) continue;
            if (i >= from) { at = static_cast<long long>(i); break; }
            at = -1;
        }
        if (at < 0 && r.cursor < r.targets.size()) {
            // a walk step from the body's area back onto the current or a later stretch is tolerated (a corner
            // clipped, not a drop off-route). Check edges[p.area] (outgoing from the body) against r.order[from..]
            // so falling down a one-way drop portal or falling back behind a climb link (at == -1) reports
            // "off route". While executing a link target (T.link), its takeoff area (pairs[st.pair].from_area)
            // also counts as on-route because index_targets() sets a link's base to its landing stretch.
            const Target& curT = r.targets[r.cursor];
            const std::uint32_t take_area = curT.link ? pairs[r.steer[curT.stretch].pair].from_area : kNoArea;
            bool can_rejoin = (p.area == take_area);
            if (!can_rejoin) {
                for (const Edge& e : edges[p.area]) {
                    if (e.via != kViaWalk) continue;
                    if (e.to == take_area) { can_rejoin = true; break; }
                    for (std::size_t i = from; i < r.order.size(); ++i)
                        if (r.order[i] == e.to) { can_rejoin = true; break; }
                    if (can_rejoin) break;
                }
            }
            if (!can_rejoin) { n.kind = Next::kNone; n.why = "off route"; return n; }
        }
    }
    while (r.cursor < r.targets.size()) {
        const Target& T = r.targets[r.cursor];
        const Stretch& st = r.steer[T.stretch];
        const V3& pt = T.link ? st.land : st.pts[T.point];
        int rule = 0;
        // a STEP portal (the floors either side differ by a step at the point) is crossed, not approached: while the
        // body stands behind it, the distance rule does not pass it (e.g., Rust's ramp: a side-step point 16.6 u
        // above a body still on the ground beside it was passed, and the next point lay up the ramp, out of reach)
        V3 push;
        const bool pre_portal = !T.link && T.point + 1 < st.pts.size() && T.leads_into != kNever && at < T.leads_into;
        const bool step = pre_portal && step_portal(st, T.point, &push);
        // A link is CROSSED, never passed by distance from its takeoff side (Fix 1A):
        // mantles (d2 ~ 16 u, dz 19-48 u), short drops, and panes must not advance via kByDistance while the body
        // still stands on from_area or behind T.leads_into, and link kByDistance uses kStepZ (18 u) in Z so
        // off-cell/adjacent-area landings (land_none on mantle#97) still complete cleanly without skipping climbs.
        const bool pre_link = T.link && p.ok && (p.area != pairs[st.pair].to_area) &&
                              (p.area == pairs[st.pair].from_area || at == -1 || (at >= 0 && at < T.leads_into));
        V3 runup_pt;
        const bool has_runup = link_runup_aim(r, r.cursor, &runup_pt);
        const bool hit_runup = has_runup && reached(pos, runup_pt, 16.0);
        // Before crossing a turning portal (at < T.leads_into), tighten kByDistance from 16 u to 4 u (strictly > 2 u
        // precision motor deadband sqrt(4) on poly q3_holds legs in _bot_movement.gsc::bot_poly_near_sq, keeping
        // deadlock-free clearance on stair-top/doorway corners; final goals, link takeoffs, is_line, and link
        // landings stay 16 u).
        if (!step && !pre_link &&
            (reached(pos, pt, pre_portal ? 4.0 : 16.0, T.link ? kStepZ : 48.0) || hit_runup))
            rule = kByDistance;
        else if (at >= 0 && T.leads_into != kNever && at >= T.leads_into)
            rule = !T.link ? kBeyondPortal : (at == T.leads_into ? kLandingArea : kLaterStretch);
        if (!rule) break;
        const V3& adv_pt = (rule == kByDistance && hit_runup) ? runup_pt : pt;
        n.advances.push_back(Advance{r.cursor, T.link, rule, dist2d(pos, adv_pt), std::fabs(pos.z - adv_pt.z)});
        ++r.cursor;
        if (r.cursor < r.targets.size() && r.steer[r.targets[r.cursor].stretch].is_line) break;
    }
    if (r.cursor >= r.targets.size()) { n.kind = Next::kDone; return n; }
    const Target& T = r.targets[r.cursor];
    const Stretch& st = r.steer[T.stretch];
    if (T.link) { link_answer(n, st, pos, vel); return n; }
    n.kind = Next::kWalk; n.point = st.pts[T.point];
    // behind a step portal Q3 aims a little inside the area it leads into, across the step, so the body steps up
    // (or down) there rather than stopping on the edge beside it; before a run-up link (k5/k6/k7), aim at its
    // fixed run-up start point inside from_area so the bot does not walk to the ledge and backtrack.
    V3 push;
    if (T.leads_into != kNever && at < T.leads_into && step_portal(st, T.point, &push)) n.point = push;
    else if (link_runup_aim(r, r.cursor, &push)) n.point = push;
    walk_answer(n, st, T.point);
    return n;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
void Planner::build_line_start_nodes() {
    const std::size_t na = f.areas.size();
    std::vector<std::vector<std::uint32_t>> incoming(na);
    for (std::uint32_t pid = 0; pid < f.portals.size(); ++pid)
        if (f.portals[pid].one_way == 0) incoming[f.portals[pid].to].push_back(pid);

    const std::size_t base_nodes = nodes.size();
    std::vector<std::uint8_t> pair_got_ls(pairs.size(), 0);
    for (std::size_t nt = 0; nt < base_nodes; ++nt) {
        if (nodes[nt].kind != kNodeTakeoff) continue;
        const std::uint32_t pair_idx = nodes[nt].idx;
        const std::uint32_t mem_idx = nodes[nt].member;
        const LinkPair& lp = pairs[pair_idx];
        LineSpec spec;
        bool has_spec = false;
        auto it = line_specs_.find(lp.link);
        if (it != line_specs_.end()) {
            spec = it->second;
            has_spec = true;
        } else if (f.h.version >= 6) {
            // v6 LINK6 is authoritative: line_rule == 0 skips without falling back to make_native_line_spec()
            const Link& L = f.links[lp.link];
            if (L.line_rule == kLineRuleNone || (L.flags & kLinkRestOnly) != 0) continue;
            spec.has_baked_geom = true;
            spec.rest_only = false;
            spec.step_crossed = (L.line_flags & kLineFlagStepCrossed) != 0;
            spec.lf = static_cast<double>(L.line_lf);
            spec.entry_speed = static_cast<double>(L.line_entry_speed);
            spec.time_s = static_cast<double>(L.line_time_s);
            const double rad = static_cast<double>(L.line_axis_yaw) * (3.14159265358979323846 / 180.0);
            spec.axis_x = std::cos(rad);
            spec.axis_y = std::sin(rad);
            spec.baked_area = L.line_start_area;
            spec.baked_start = L.line_start;
            spec.baked_corridor.clear();
            spec.baked_corridor.reserve(static_cast<std::size_t>(L.line_corridor_count) + 1);
            spec.baked_corridor.push_back(L.line_start_area);
            for (std::uint32_t ci = 0; ci < L.line_corridor_count; ++ci)
                spec.baked_corridor.push_back(f.line_corridor_table[L.line_corridor_first + ci]);
            spec.baked_portals.clear();
            has_spec = true;
        } else if (line_start_native_fallback_) {
            has_spec = make_native_line_spec(f.links[lp.link], &spec);
        }
        if (!has_spec || spec.rest_only ||
            !std::isfinite(spec.lf) || spec.lf < kMinLineLen ||
            !std::isfinite(spec.entry_speed) || spec.entry_speed <= 1.0) continue;

        LineGeom geom;
        if (spec.has_baked_geom) {
            bool corridor_ok = spec.baked_area < na && !spec.baked_corridor.empty() &&
                               std::isfinite(spec.baked_start.x) && std::isfinite(spec.baked_start.y) &&
                               std::isfinite(spec.baked_start.z) &&
                               spec.baked_corridor.front() == spec.baked_area &&
                               spec.baked_corridor.back() == lp.from_area &&
                               inside_by(spec.baked_area, spec.baked_start.x, spec.baked_start.y) >= -1e-2;
            for (std::size_t ci = 0; corridor_ok && ci < spec.baked_corridor.size(); ++ci) {
                const std::uint32_t ca = spec.baked_corridor[ci];
                if (ca >= na) { corridor_ok = false; break; }
                if (f.h.version >= 5 && row_absent(f.areas[ca].blocked_by, f.areas[ca].needs, active_)) {
                    corridor_ok = false; break;
                }
            }
            std::vector<std::uint32_t> resolved_portals;
            if (corridor_ok && spec.baked_corridor.size() > 1) {
                const std::size_t nsteps = spec.baked_corridor.size() - 1;
                if (!spec.baked_portals.empty()) {
                    if (spec.baked_portals.size() != nsteps) {
                        corridor_ok = false;
                    } else {
                        for (std::size_t pi = 0; pi < nsteps; ++pi) {
                            const std::uint32_t pid = spec.baked_portals[pi];
                            if (pid >= f.portals.size() ||
                                f.portals[pid].one_way != 0 ||
                                f.portals[pid].from != spec.baked_corridor[pi] ||
                                f.portals[pid].to != spec.baked_corridor[pi + 1]) {
                                corridor_ok = false; break;
                            }
                        }
                        if (corridor_ok) resolved_portals = spec.baked_portals;
                    }
                } else {
                    resolved_portals.reserve(nsteps);
                    for (std::size_t pi = 0; pi < nsteps; ++pi) {
                        const std::uint32_t ca = spec.baked_corridor[pi], cb = spec.baked_corridor[pi + 1];
                        bool found_p = false;
                        for (const Edge& e : edges[ca]) {
                            if (e.via == kViaWalk && e.to == cb && f.portals[e.idx].one_way == 0) {
                                resolved_portals.push_back(e.idx);
                                found_p = true;
                                break;
                            }
                        }
                        if (!found_p) { corridor_ok = false; break; }
                    }
                }
            } else if (corridor_ok && !spec.baked_portals.empty()) {
                corridor_ok = false;
            }
            if (corridor_ok) {
                const double le = dist2d(spec.baked_start, nodes[nt].pt);
                if (le >= kMinLineLen - 1e-3) {
                    geom.ok = true;
                    geom.line_area = spec.baked_area;
                    geom.line_start = spec.baked_start;
                    geom.le = le;
                    geom.room = le;
                    geom.corridor = spec.baked_corridor;
                    geom.portals = std::move(resolved_portals);
                    geom.step_crossed = spec.step_crossed;
                }
            }
        } else {
            geom = measure_line_room(lp.from_area, nodes[nt].pt, spec.axis_x, spec.axis_y, spec.lf, incoming);
        }
        if (!geom.ok || geom.le < kMinLineLen - 1e-3) continue;

        auto& from_ex = exits_[lp.from_area];
        from_ex.erase(std::remove(from_ex.begin(), from_ex.end(), static_cast<std::uint32_t>(nt)), from_ex.end());

        const double t_line = (std::isfinite(spec.time_s) && spec.time_s > 1e-9)
                                  ? spec.time_s
                                  : (geom.le / spec.entry_speed);
        const std::uint32_t le_idx = static_cast<std::uint32_t>(line_edges.size());
        LineEdge LE;
        LE.nt = static_cast<std::uint32_t>(nt);
        LE.pair = pair_idx;
        LE.member = mem_idx;
        LE.line_area = geom.line_area;
        LE.start = geom.line_start;
        LE.take = nodes[nt].pt;
        LE.le = geom.le;
        LE.room = geom.room;
        LE.t_line = t_line;
        LE.cor_first = static_cast<std::uint32_t>(line_corridor.size());
        LE.cor_count = static_cast<std::uint32_t>(geom.corridor.size());
        LE.port_first = static_cast<std::uint32_t>(line_portals.size());
        LE.port_count = static_cast<std::uint32_t>(geom.portals.size());
        LE.step_crossed = geom.step_crossed;
        line_corridor.insert(line_corridor.end(), geom.corridor.begin(), geom.corridor.end());
        line_portals.insert(line_portals.end(), geom.portals.begin(), geom.portals.end());
        line_edges.push_back(LE);

        const std::uint32_t ns = static_cast<std::uint32_t>(nodes.size());
        nodes.push_back(Node{geom.line_start, kNodeLineStart, le_idx, mem_idx, -1, static_cast<std::int64_t>(nt), t_line});
        exits_[geom.line_area].push_back(ns);
        pair_got_ls[pair_idx] = 1;
        if (t_line > 1e-9) VH = (std::max)(VH, geom.le / t_line);
    }
    // (partial multi-member pairs): if a LinkPair has >= 1 valid LINE-START member, prune any cramped
    // (< kMinLineLen) sibling takeoff nodes of that same pair from exits_[from_area] so off-axis routes cannot
    // bypass LINE-START by taking a wall-hugging corner member of the same link pair. Reachability is invariant
    // because the pair retains >= 1 valid LINE-START in the same SCC.
    for (std::size_t nt = 0; nt < base_nodes; ++nt) {
        if (nodes[nt].kind != kNodeTakeoff) continue;
        const std::uint32_t pair_idx = nodes[nt].idx;
        if (!pair_got_ls[pair_idx]) continue;
        auto& from_ex = exits_[pairs[pair_idx].from_area];
        from_ex.erase(std::remove(from_ex.begin(), from_ex.end(), static_cast<std::uint32_t>(nt)), from_ex.end());
    }
}

#endif  // !BOTNAV_USE_SPLIT_TU || BOTNAV_TU_POLY_IMPL

// WHICH LOADED ASSET RECORD A TYPED LINK BINDS (Registry::bind_record).
// The link must come from an asset record (source 1) with a typed first member (d 255); the
// file's header must name the LOADED asset (asset_sha(), the sha256 of the .blg1 the plugin loaded, compared as
// lowercase hex); the record index must be in range; and that record's source position must equal the member's
// takeoff BITWISE as float32. So a file written against another asset, or another bake of it, never binds a
// different move: it is refused by name. Returns the record index, or -1 with *why.
struct RecordSource { bool has = false; float x = 0, y = 0, z = 0; };

template <class SourceOf>
long record_for_link(const AreaFile& f, std::uint32_t link, const std::string& loaded_asset_sha, std::size_t records,
                     SourceOf source_of, std::string* why) {
    const auto no = [why](const char* w) { if (why) *why = w; return -1L; };
    if (link >= f.links.size()) return no("unknown link");
    const Link& L = f.links[link];
    if (L.source != 1) return no("link not a record");
    if (L.count < 1 || L.first >= f.members.size()) return no("link has no member");
    const Member& m = f.members[L.first];
    if (m.d != 255) return no("link member not typed");
    std::string sha = loaded_asset_sha;
    for (char& ch : sha)
        if (ch >= 'A' && ch <= 'F') ch = static_cast<char>(ch - 'A' + 'a');
    if (sha.size() != 64 || sha != hex(f.h.asset, 32)) return no("asset differs");
    if (L.record >= records) return no("record index out of range");
    const RecordSource s = source_of(static_cast<std::size_t>(L.record));
    const auto same = [](double a, float b) { const float fa = static_cast<float>(a); return std::memcmp(&fa, &b, 4) == 0; };
    if (!s.has || !same(m.take.x, s.x) || !same(m.take.y, s.y) || !same(m.take.z, s.z)) return no("record source moved");
    return static_cast<long>(L.record);
}

// Companion S1.2/S1.5 bitwise float32 landing join check (leaves record_for_link signature backwards-compatible).
inline bool link_land_matches(const AreaFile& f, std::uint32_t link, float lx, float ly, float lz) {
    if (link >= f.links.size()) return false;
    const Link& L = f.links[link];
    if (L.count < 1 || L.first >= f.members.size()) return false;
    const Member& m = f.members[L.first];
    const auto same = [](double a, float b) { const float fa = static_cast<float>(a); return std::memcmp(&fa, &b, 4) == 0; };
    return same(m.land.x, lx) && same(m.land.y, ly) && same(m.land.z, lz);
}

// Safe multiplayer map identifier validation (aligned with bwded_common::is_safe_map_name):
// requires "mp_" prefix, length 4..48, and only ASCII [a-zA-Z0-9_-] (allows hyphenated custom
// maps like mp_nuketown-v2 while rejecting path traversal, slashes, dots, and non-mp_ names).
inline bool is_safe_map_name(const std::string& s) {
    if (s.size() < 4u || s.size() > 48u) return false;
    if (s.compare(0u, 3u, "mp_") != 0) return false;
    for (const char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

struct MapDataCandidate {
    std::string dir;      // normalized with trailing '\\'
    bool is_usermap = false;
};

struct MapDataDir {
    std::string dir;      // winning folder (with trailing '\\'), or default botnav\\ fallback
    bool found_bna = false;
    bool is_usermap = false;
};

// Ordered search list for a map's atomic nav/sidecar directory:
//   1. bots_nav_dir (if set)
//   2. <fs_homepath>/usermaps/<map>/botnav/
//   3. <fs_basepath>/usermaps/<map>/botnav/
//   4. <dll_parent>/storage/iw5/usermaps/<map>/botnav/ (when dll_dir ends with /plugins)
//   5. <dll_dir>/botnav/
inline std::vector<MapDataCandidate> map_data_candidates(const std::string& mapname,
                                                         const std::string& bots_nav_dir,
                                                         const std::string& fs_homepath,
                                                         const std::string& fs_basepath,
                                                         const std::string& dll_dir) {
    std::vector<MapDataCandidate> out;
    if (!is_safe_map_name(mapname)) return out;

    auto norm_dir = [](std::string s) {
        for (char& c : s) {
            if (c == '/') c = '\\';
        }
        while (!s.empty() && s.back() == '\\') s.pop_back();
        return s;
    };
    auto ascii_lower = [](std::string s) {
        for (char& c : s) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        }
        return s;
    };
    auto add_unique = [&](const std::string& raw_dir, bool is_usermap) {
        const std::string base = norm_dir(raw_dir);
        if (base.empty()) return;
        const std::string dir = base + "\\";
        const std::string key = ascii_lower(dir);
        for (const auto& existing : out) {
            if (ascii_lower(existing.dir) == key) return;
        }
        out.push_back(MapDataCandidate{dir, is_usermap});
    };

    if (!bots_nav_dir.empty()) {
        const std::string low = ascii_lower(norm_dir(bots_nav_dir));
        const bool um = (low.find("\\usermaps\\") != std::string::npos);
        add_unique(bots_nav_dir, um);
    }
    if (!fs_homepath.empty()) {
        add_unique(norm_dir(fs_homepath) + "\\usermaps\\" + mapname + "\\botnav", true);
    }
    if (!fs_basepath.empty()) {
        add_unique(norm_dir(fs_basepath) + "\\usermaps\\" + mapname + "\\botnav", true);
    }
    if (!dll_dir.empty()) {
        const std::string d = norm_dir(dll_dir);
        const std::size_t sep = d.find_last_of('\\');
        if (sep != std::string::npos && ascii_lower(d.substr(sep + 1u)) == "plugins") {
            const std::string parent = d.substr(0u, sep);
            add_unique(parent + "\\storage\\iw5\\usermaps\\" + mapname + "\\botnav", true);
        }
        add_unique(d + "\\botnav", false);
    }
    return out;
}

template <class FileExistsFn>
inline MapDataDir resolve_map_data_dir(const std::string& mapname,
                                       const std::string& bots_nav_dir,
                                       const std::string& fs_homepath,
                                       const std::string& fs_basepath,
                                       const std::string& dll_dir,
                                       FileExistsFn&& file_exists) {
    MapDataDir res{};
    const auto cands = map_data_candidates(mapname, bots_nav_dir, fs_homepath, fs_basepath, dll_dir);
    for (const auto& c : cands) {
        if (file_exists(c.dir + mapname + ".bna")) {
            res.dir = c.dir;
            res.found_bna = true;
            res.is_usermap = c.is_usermap;
            return res;
        }
    }
    if (!dll_dir.empty()) {
        std::string d = dll_dir;
        for (char& c : d) {
            if (c == '/') c = '\\';
        }
        while (!d.empty() && d.back() == '\\') d.pop_back();
        if (!d.empty()) res.dir = d + "\\botnav\\";
    } else if (!cands.empty()) {
        res.dir = cands.back().dir;
    }
    return res;
}

// Shared corner-slicing look-ahead resolver (MW3 + T4 parity):
// Peeks route.targets[cursor + 1]. Only skips a short (<64 u flat) stair-landing kink to targets[cursor + 2]
// when n.stance < 2; any n.stance >= 2 step ALWAYS preserves true immediate targets[cursor + 1] so late_crouch
// boundary probes (+4/+12 u) aim into the crouch segment instead of cutting diagonally across a <64 u bend.
inline bool resolve_walk_look_ahead(const Route& route, const Next& n, V3& out_la) noexcept {
    auto resolve_target_pt = [&](std::size_t idx, V3& out_pt) -> bool {
        if (idx >= route.targets.size()) return false;
        const Target& t = route.targets[idx];
        if (t.stretch >= route.steer.size()) return false;
        const Stretch& st = route.steer[t.stretch];
        if (t.link) {
            const double dx = st.take.x - n.point.x;
            const double dy = st.take.y - n.point.y;
            out_pt = ((dx * dx + dy * dy) < 64.0) ? st.land : st.take;
            return true;
        }
        if (t.point < st.pts.size()) {
            out_pt = st.pts[t.point];
            return true;
        }
        return false;
    };
    if (route.cursor + 1u >= route.targets.size()) return false;
    V3 la{};
    if (!resolve_target_pt(route.cursor + 1u, la)) return false;
    const bool kink_not_link = !route.targets[route.cursor + 1u].link;
    const double kdx = la.x - n.point.x;
    const double kdy = la.y - n.point.y;
    const double kdz = std::fabs(la.z - n.point.z);
    if (n.stance < 2 && kink_not_link && (kdx * kdx + kdy * kdy) < (64.0 * 64.0) && kdz <= 24.0 &&
        route.cursor + 2u < route.targets.size()) {
        V3 la2{};
        if (resolve_target_pt(route.cursor + 2u, la2)) {
            la = la2;
        }
    }
    out_la = la;
    return true;
}

// Route-gated check: returns true ONLY if the bot's active route enters any stance >= 2 area
// within max_dist_u of forward corridor travel from route.cursor (zero raycasts).
inline bool route_enters_crouch_within(const Planner& p, const Route& route,
                                       const V3& origin, double max_dist_u,
                                       double* out_crouch_dist_u = nullptr) noexcept {
    if (out_crouch_dist_u) *out_crouch_dist_u = 1e9;
    if (!route.found || route.targets.empty() || route.cursor >= route.targets.size()) return false;

    const Projection cur_pr = p.project(origin, 16.0);
    if (cur_pr.ok && cur_pr.area < p.f.areas.size() &&
        Planner::stance_of(p.f.areas[cur_pr.area].stance) >= 2) {
        if (out_crouch_dist_u) *out_crouch_dist_u = 0.0;
        return true;
    }

    double acc_d = 0.0;
    V3 prev = origin;
    for (std::size_t ti = route.cursor; ti < route.targets.size() && acc_d <= max_dist_u; ++ti) {
        const Target& t = route.targets[ti];
        if (t.stretch >= route.steer.size()) break;
        const Stretch& st = route.steer[t.stretch];
        V3 pt{};
        if (t.link) {
            pt = st.take;
        } else if (t.point < st.pts.size()) {
            pt = st.pts[t.point];
        } else {
            continue;
        }
        const double seg_d = std::hypot(pt.x - prev.x, pt.y - prev.y);
        const double rem_d = max_dist_u - acc_d;
        const double step_limit = (seg_d < rem_d) ? seg_d : rem_d;
        if (seg_d > 1.0 && step_limit > 0.0) {
            const int n_samp = (std::max)(1, static_cast<int>(std::ceil(step_limit / 8.0)));
            for (int k = 1; k <= n_samp; ++k) {
                const double frac = (step_limit * static_cast<double>(k) / static_cast<double>(n_samp)) / seg_d;
                const V3 sp{
                    prev.x + (pt.x - prev.x) * frac,
                    prev.y + (pt.y - prev.y) * frac,
                    prev.z + (pt.z - prev.z) * frac};
                const Projection pr = p.project(sp, 16.0);
                if (pr.ok && pr.area < p.f.areas.size() &&
                    Planner::stance_of(p.f.areas[pr.area].stance) >= 2) {
                    if (out_crouch_dist_u) *out_crouch_dist_u = acc_d + seg_d * frac;
                    return true;
                }
            }
        } else {
            const Projection pr = p.project(pt, 16.0);
            if (pr.ok && pr.area < p.f.areas.size() &&
                Planner::stance_of(p.f.areas[pr.area].stance) >= 2) {
                if (out_crouch_dist_u) *out_crouch_dist_u = acc_d;
                return true;
            }
        }
        acc_d += seg_d;
        prev = pt;
        if (t.link) break;
    }
    return false;
}

// Route-gated 56 u + +/-14 u shoulder pre-duck (shared MW3 + T4 parity, zero raycasts):
// ONLY returns true when the bot's own active route actually enters a stance >= 2 area within
// max_route_dist_u (default 64 u) AND either crouch entry is <= 52 u away or any of the 5 body/shoulder
// probes (origin, +32 u, +56 u, +28 u +/-14 u left/right) lands on a stance >= 2 area.
inline bool route_needs_shoulder_pre_duck(const Planner& p, const Route& route,
                                          const V3& origin, double view_yaw_deg,
                                          bool has_next_corner, const V3& next_corner,
                                          double max_route_dist_u = 64.0) noexcept {
    double crouch_dist_u = 1e9;
    if (!route_enters_crouch_within(p, route, origin, max_route_dist_u, &crouch_dist_u)) {
        return false;
    }
    if (crouch_dist_u <= 52.0) return true;
    double hx = 0.0, hy = 0.0;
    if (has_next_corner) {
        const double dx = next_corner.x - origin.x;
        const double dy = next_corner.y - origin.y;
        const double hd = std::hypot(dx, dy);
        if (hd > 1.0) { hx = dx / hd; hy = dy / hd; }
    }
    if (hx == 0.0 && hy == 0.0) {
        const double yr = view_yaw_deg * (3.14159265358979323846 / 180.0);
        hx = std::cos(yr); hy = std::sin(yr);
    }
    const double rx = -hy, ry = hx;
    const V3 probes[5] = {
        origin,
        V3{origin.x + hx * 32.0, origin.y + hy * 32.0, origin.z},
        V3{origin.x + hx * 56.0, origin.y + hy * 56.0, origin.z},
        V3{origin.x + hx * 28.0 + rx * 14.0, origin.y + hy * 28.0 + ry * 14.0, origin.z},
        V3{origin.x + hx * 28.0 - rx * 14.0, origin.y + hy * 28.0 - ry * 14.0, origin.z},
    };
    for (int pi = 0; pi < 5; ++pi) {
        const Projection pr = p.project(probes[pi]);
        if (pr.ok && pr.area < p.f.areas.size() &&
            Planner::stance_of(p.f.areas[pr.area].stance) >= 2) {
            return true;
        }
    }
    return false;
}

}  // namespace poly
}  // namespace botnav
