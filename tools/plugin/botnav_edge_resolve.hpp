#pragma once
// Shared pure edge resolver for Push Corner Clearing v2.1 and Lost-Sight.
//
// Engine-free, header-only, zero heap allocations, /W4 /WX /EHsc clean.
// Designed so BOTH botnav_lost_sight.hpp (0.4..4.0 s own target) and botnav_push_clear.hpp
// (own eyes 4.0+ s, teammate/human callouts, audio/UAV/death/hurt cues) delegate to ONE shared
// geometry ladder with zero 4.0 s seam jump.
//
// Strict guarantees:
//   - At most kMaxRays (6) calls to clear_line(eye, pt) per search.
//   - Every non-kNone returned point was verified clear on the FULL line from eye to pt.
//   - allow_vanish_vel is strictly an opt-in for OWN-EYES sightings only (never teammate callouts).
//   - Zero hidden enemy state: reads only the bot's own eye/vel/path, optional walkable .btz exits
//     of the bot's own zone, and the admitted cue feet (plus frozen own-eyes velocity when allowed).
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botedge {

constexpr float kChestZ            = 50.0f;         // chest height above feet
constexpr float kHeadZ             = 62.0f;         // head height above feet (low cover / headglitch)
constexpr float kMovingUps         = 40.0f;         // horizontal speed threshold for movement direction
constexpr float kVanishProjS       = 0.85f;         // own-eyes vanish projection time (s)
constexpr float kVanishMaxU        = 220.0f;        // max own-eyes vanish projection distance (u)
constexpr int   kVanishHalvings    = 3;             // 220 u -> ~27.5 u edge precision
constexpr float kCornerMinU        = 24.0f;         // min flat distance to next path corner
constexpr float kPortalMinU        = 48.0f;         // min flat distance to entry portal (blocks overhead doorway sky-aim)
constexpr float kRoofPitchCapTan   = 0.53170943f;   // tan(28.0 deg) non-combat upward pitch cap
constexpr float kCornerMaxU        = 360.0f;        // max flat distance to next path corner
constexpr float kCornerCos85       = 0.08715574f;   // cos(85 deg) — handles Favela switchback stairs
constexpr float kCornerCos60       = 0.50000000f;   // cos(60 deg) — legacy lost-sight cone option
constexpr float kCornerOutU        = 16.0f;         // horizontal reveal offset past corner toward threat
constexpr float kRoofBlendDz       = 64.0f;         // cue_feet.z - eye.z threshold for 2nd-story/rooftop blend
constexpr float kRoofBlendAlpha    = 0.70f;         // lerp(corner.z + 50, cue_feet.z + 50, 0.70)
constexpr float kStairClampDz      = 32.0f;         // |cue_feet.z - eye.z| threshold for stair-ceiling clamp
constexpr float kStairClampMinZ    = -40.0f;        // min Z offset from eye during side bisection on stairs
constexpr float kStairClampMaxZ    = 55.0f;         // max Z offset from eye during side bisection on stairs
constexpr float kSideStepDeg       = 18.0f;         // initial side probe angle (then 36 deg)
constexpr int   kSideHalvings      = 2;             // 18 deg -> 4.5 deg precision
constexpr int   kMaxRays           = 6;             // hard per-search ray cap
constexpr float kDefaultTooCloseU  = 16.0f;         // degenerate-vector floor
constexpr std::uint8_t  kNoZone    = 0xFFu;
constexpr std::uint16_t kUnreachDs = 0xFFFFu;
constexpr float kDegToRad          = 0.01745329252f;

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline float flat_dist(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

inline float dist3(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline float clampf(float v, float lo, float hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// Resolution ladder outcome.
//   kDirectSpot  : admitted cue chest is directly in unobstructed line of sight.
//   kVanishEdge  : own-eyes only; wall lip along frozen velocity where sight broke.
//   kCoverTop    : headglitch top above low cover (crates/cars/stair half-walls).
//   kPathCorner  : revealing lip past the bot's next corridor corner / stair landing.
//   kPortal      : shortest walkable .btz doorway/exit from my_zone toward cue_zone.
//   kSideEdge    : elevation-clamped horizontal angular bisection past obstructing edge.
enum class Kind : std::uint32_t {
    kNone       = 0u,
    kDirectSpot = 1u,
    kVanishEdge = 2u,
    kCoverTop   = 3u,
    kPathCorner = 4u,
    kPortal     = 5u,
    kSideEdge   = 6u,
};
constexpr std::size_t kKinds = 7u;

// Lightweight walkable .btz exit descriptor passed by caller (zero heap, engine-free).
// total_ds should be walk_time_ds(cue_zone, to_zone) + exit.travel_ds (or kUnreachDs if unreachable).
struct PortalExit {
    V3 center{};
    std::uint8_t  to_zone  = kNoZone;
    std::uint16_t total_ds = kUnreachDs;
    bool walkable          = true;
};

struct EdgeIn {
    V3 eye{};
    V3 bot_vel{};
    V3 cue_feet{};                          // admitted cue or last-seen feet position
    V3 cue_vel{};                           // frozen velocity; ONLY read when allow_vanish_vel == true
    bool allow_vanish_vel = false;          // strictly true ONLY for own-eyes sightings
    bool has_corner       = false;
    V3 corner{};                            // bot's next walk corner on floor
    bool has_beyond       = false;
    V3 beyond{};                            // path point after corner (fallback reveal offset)
    std::uint8_t my_zone  = kNoZone;
    std::uint8_t cue_zone = kNoZone;
    const PortalExit* portals = nullptr;    // optional exits of my_zone for step 4 (cross-zone only)
    std::size_t portal_count  = 0u;
    float corner_cos_min      = kCornerCos85;
    float corner_max_u        = kCornerMaxU;
    float too_close_u         = kDefaultTooCloseU;
    bool corner_offset_toward_cue = true;   // PushClear: offset toward cue_feet; lost-sight: offset along beyond
};

// Optional solver toggles (defaults = full production ladder; lets botnav_lost_sight.hpp delegate cleanly
// while preserving its offline negative-mutant harness with zero duplicated edge geometry).
struct Options {
    bool enable_vanish       = true;
    bool vanish_return_hi    = false;
    bool enable_cover_top    = true;
    bool enable_corner       = true;
    bool verify_corner_clear = true;
    bool invert_side         = false;
    bool enable_side_halving = true;
};

struct EdgeOut {
    Kind kind = Kind::kNone;
    V3 pt{};
    int rays = 0;
};

// Selects the walkable exit minimizing total_ds (cross-zone only). Returns nullptr if none qualify.
inline const PortalExit* pick_best_portal(const PortalExit* portals, std::size_t count) noexcept {
    if (!portals || count == 0u) return nullptr;
    const PortalExit* best = nullptr;
    for (std::size_t i = 0u; i < count; ++i) {
        const PortalExit& ex = portals[i];
        if (!ex.walkable || ex.to_zone == kNoZone || ex.total_ds == kUnreachDs) continue;
        if (!finite(ex.center)) continue;
        if (!best || ex.total_ds < best->total_ds) best = &ex;
    }
    return best;
}

// Five-step revealing-edge ladder, strictly <= kMaxRays (6) full-line checks.
// clear_line(from, to) must return true only when nothing solid lies on the FULL segment [from, to].
template <class ClearFn>
inline EdgeOut find_revealing_edge(const EdgeIn& in, ClearFn&& clear_line, const Options& opt = Options{}) {
    EdgeOut out{};
    if (!finite(in.eye) || !finite(in.bot_vel) || !finite(in.cue_feet)) return out;
    if (in.allow_vanish_vel && !finite(in.cue_vel)) return out;

    const float dx = in.cue_feet.x - in.eye.x;
    const float dy = in.cue_feet.y - in.eye.y;
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < in.too_close_u) return out;

    const float inv_d = 1.0f / dist;
    const float ux = dx * inv_d;
    const float uy = dy * inv_d;

    const auto clear_to = [&](const V3& p) -> bool {
        if (out.rays >= kMaxRays) return false;
        ++out.rays;
        return static_cast<bool>(clear_line(in.eye, p));
    };
    const auto found = [&](Kind k, const V3& p) -> EdgeOut {
        out.kind = k;
        out.pt = p;
        return out;
    };

    const V3 chest{in.cue_feet.x, in.cue_feet.y, in.cue_feet.z + kChestZ};

    // Step 1: Direct spot OR own-eyes vanishing edge along frozen velocity.
    if (clear_to(chest)) {
        if (in.allow_vanish_vel && opt.enable_vanish) {
            const float speed = std::sqrt(in.cue_vel.x * in.cue_vel.x + in.cue_vel.y * in.cue_vel.y);
            if (speed >= kMovingUps) {
                const float reach = (speed * kVanishProjS < kVanishMaxU) ? (speed * kVanishProjS) : kVanishMaxU;
                const float vx = in.cue_vel.x / speed;
                const float vy = in.cue_vel.y / speed;
                const auto along = [&](float u) -> V3 {
                    return V3{chest.x + vx * u, chest.y + vy * u, chest.z};
                };
                if (!clear_to(along(reach))) {
                    float lo = 0.0f;   // clear
                    float hi = reach;  // occluded
                    for (int h = 0; h < kVanishHalvings && out.rays < kMaxRays; ++h) {
                        const float mid = 0.5f * (lo + hi);
                        if (clear_to(along(mid))) {
                            lo = mid;
                        } else {
                            hi = mid;
                        }
                    }
                    return found(Kind::kVanishEdge, along(opt.vanish_return_hi ? hi : lo));
                }
            }
        }
        return found(Kind::kDirectSpot, chest);
    }

    // Step 2: Low-cover headglitch top (cars, crates, barrels, stair half-walls).
    if (opt.enable_cover_top) {
        const V3 head{in.cue_feet.x, in.cue_feet.y, in.cue_feet.z + kHeadZ};
        if (clear_to(head)) {
            return found(Kind::kCoverTop, head);
        }
    }

    // Favela 2nd-story window / tin roof elevation blend flag.
    const bool high_cue = (in.cue_feet.z - in.eye.z) > kRoofBlendDz;
#ifdef MUTANT_ROOF_AIMS_GROUND_FLOOR
    (void)high_cue;
#endif

    // Step 3: Path-corner / stair-landing reveal (<= 85 deg by default + 16 u reveal offset + roof Z blend).
    if (opt.enable_corner && in.has_corner && finite(in.corner)) {
        const float cx = in.corner.x - in.eye.x;
        const float cy = in.corner.y - in.eye.y;
        const float cd = std::sqrt(cx * cx + cy * cy);
        if (cd >= kCornerMinU && cd <= in.corner_max_u && (cx * ux + cy * uy) >= in.corner_cos_min * cd) {
            float px = in.corner.x;
            float py = in.corner.y;
            if (in.corner_offset_toward_cue) {
                const float tx = in.cue_feet.x - in.corner.x;
                const float ty = in.cue_feet.y - in.corner.y;
                const float td = std::sqrt(tx * tx + ty * ty);
                if (td > 1.0f) {
                    px += kCornerOutU * (tx / td);
                    py += kCornerOutU * (ty / td);
                } else if (in.has_beyond && finite(in.beyond)) {
                    const float bx = in.beyond.x - in.corner.x;
                    const float by = in.beyond.y - in.corner.y;
                    const float bd = std::sqrt(bx * bx + by * by);
                    if (bd > 1.0f) {
                        px += kCornerOutU * (bx / bd);
                        py += kCornerOutU * (by / bd);
                    }
                }
            } else if (in.has_beyond && finite(in.beyond)) {
                const float bx = in.beyond.x - in.corner.x;
                const float by = in.beyond.y - in.corner.y;
                const float bd = std::sqrt(bx * bx + by * by);
                if (bd > 1.0f) {
                    px += kCornerOutU * (bx / bd);
                    py += kCornerOutU * (by / bd);
                }
            }
            const float base_z = in.corner.z + kChestZ;
#ifndef MUTANT_ROOF_AIMS_GROUND_FLOOR
            if (high_cue) {
                const float raw_high_z = base_z + kRoofBlendAlpha * (chest.z - base_z);
#ifdef EDGE_MUTANT_UNCLAMPED_ROOF_PITCH
                const float high_z = raw_high_z;
#else
                const float p_flat_d = flat_dist(in.eye, V3{px, py, in.eye.z});
                const float max_high_z = in.eye.z + p_flat_d * kRoofPitchCapTan;
                const float high_z = (raw_high_z < max_high_z) ? raw_high_z : max_high_z;
#endif
                if (high_z > base_z + 4.0f) {
                    const V3 p_high{px, py, high_z};
                    if (!opt.verify_corner_clear || clear_to(p_high)) return found(Kind::kPathCorner, p_high);
                }
            }
#endif
            const V3 p_low{px, py, base_z};
            if (!opt.verify_corner_clear || clear_to(p_low)) return found(Kind::kPathCorner, p_low);
        }
    }

    // Step 4: Shortest walkable .btz entry portal (cross-zone only).
    if (in.my_zone != kNoZone && in.cue_zone != kNoZone && in.my_zone != in.cue_zone) {
        const PortalExit* best = pick_best_portal(in.portals, in.portal_count);
        if (best) {
            const float portal_flat_d = flat_dist(in.eye, best->center);
            if (portal_flat_d >= kPortalMinU) {
                const float base_z = best->center.z + kChestZ;
#ifndef MUTANT_ROOF_AIMS_GROUND_FLOOR
                if (high_cue) {
                    const float raw_high_z = base_z + kRoofBlendAlpha * (chest.z - base_z);
#ifdef EDGE_MUTANT_UNCLAMPED_ROOF_PITCH
                    const float high_z = raw_high_z;
#else
                    const float max_high_z = in.eye.z + portal_flat_d * kRoofPitchCapTan;
                    const float high_z = (raw_high_z < max_high_z) ? raw_high_z : max_high_z;
#endif
                    if (high_z > base_z + 4.0f) {
                        const V3 p_high{best->center.x, best->center.y, high_z};
                        if (clear_to(p_high)) return found(Kind::kPortal, p_high);
                    }
                }
#endif
                const V3 p_low{best->center.x, best->center.y, base_z};
                if (clear_to(p_low)) return found(Kind::kPortal, p_low);
            }
        }
    }

    // Step 5: Elevation-clamped horizontal side bisection (with stair-ceiling Z clamp).
    const float bot_left = in.bot_vel.y * ux - in.bot_vel.x * uy;
    const float cue_left = in.allow_vanish_vel ? (in.cue_vel.y * ux - in.cue_vel.x * uy) : 0.0f;
    float side = 0.0f;
    if (std::fabs(bot_left) >= kMovingUps) {
        side = (bot_left > 0.0f) ? 1.0f : -1.0f;
    } else if (std::fabs(cue_left) >= kMovingUps) {
        side = (cue_left > 0.0f) ? 1.0f : -1.0f;
    }
    if (opt.invert_side) side = -side;

    float side_z = chest.z;
    if (std::fabs(in.cue_feet.z - in.eye.z) > kStairClampDz) {
        side_z = in.eye.z + clampf(chest.z - in.eye.z, kStairClampMinZ, kStairClampMaxZ);
    }

    const auto turned = [&](float deg) -> V3 {
        const float a = deg * kDegToRad;
        const float c = std::cos(a);
        const float s = std::sin(a);
        return V3{in.eye.x + (ux * c - uy * s) * dist, in.eye.y + (ux * s + uy * c) * dist, side_z};
    };

    const std::array<float, 2> tries = (side != 0.0f)
        ? std::array<float, 2>{side * kSideStepDeg, side * 2.0f * kSideStepDeg}
        : std::array<float, 2>{kSideStepDeg, -kSideStepDeg};

    for (std::size_t k = 0u; k < tries.size() && out.rays < kMaxRays; ++k) {
        if (!clear_to(turned(tries[k]))) continue;
        float hidden = (side != 0.0f && k == 1u) ? tries[0] : 0.0f;
        float open = tries[k];
        if (opt.enable_side_halving) {
            for (int h = 0; h < kSideHalvings && out.rays < kMaxRays; ++h) {
                const float mid = 0.5f * (hidden + open);
                if (clear_to(turned(mid))) {
                    open = mid;
                } else {
                    hidden = mid;
                }
            }
        }
        return found(Kind::kSideEdge, turned(open));
    }

    // Step 6: Fail-closed.
    return out;
}

}  // namespace botedge
