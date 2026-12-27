#pragma once
#include "hal/game_traits.hpp"
// Bot Warfare — Smoke Tactics (Predicates, Reactions & Purposeful Throws).
// Pure engine-free C++20 header (zero Windows or IW5 engine headers) covering geometry-safe
// smoke predicates, blinded step-out / lane-blocked rotation reactions, purposeful throw gating,
// chooser suppression expiry, and hard-cover invariance.
//
// Key invariants:
//   - Master switch bots_smoke_tactics: 0 = OFF (exact zero-op), 1 = Reactions Only
//     (Behaviors 2 & 3), 2 = Full (Behaviors 1, 2 & 3). Default is 0 (OFF).
//   - Flat fixed-capacity storage only: zero heap allocations, zero per-bot child-var bloat.
//   - NO owner_team field: reactions are task- and optic-gated, never team-gated.
//   - Geometry-safe predicates: Z-clamped [-32u, +220u] against bot_eye AND unobstructed
//     SOLID_WORLD trace from smoke.position + (0, 0, 40) (blocks Dome bunker wall and
//     multi-floor vertical bleed).
//   - Hard-cover invariance: smoke NEVER counts as bullet-stopping hard cover.

#include "botnav_archetype_style.hpp"
#include "botnav_skill_sheet.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace botsmoke {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr int kMaxSmokes = 32;
constexpr int kMaxSuppressPerBot = 16;

// Default smoke cloud geometry parameters (matching botnav_eyes.hpp):
//   - outer_r = 255.0f, core_r = 198.9f (0.78 * 255)
//   - bloom delay = 0 ms, fade = 10000..11500 ms, clear >= 11500 ms
constexpr float kDefaultSmokeRadius = 255.0f;
constexpr float kDefaultSmokeCoreRadius = 198.9f;
constexpr float kSmokeZMinOffset = -32.0f;
constexpr float kSmokeZMaxOffset = 220.0f;
constexpr float kSmokeTraceLiftZ = 40.0f;
constexpr std::int32_t kDefaultBloomDelayMs = 0;
constexpr std::int32_t kDefaultSmokeDurationMs = 11500;

// Behavior 2 / Behavior 3 parameters:
constexpr float kMinSafeAwayDot = -0.15f;      // reject enemy-facing forward exits
constexpr std::int32_t kLaneCheckCadenceMs = 500;  // ~2 Hz on active sight holds
constexpr std::int32_t kLaneHoldBeatMinMs = 1500;
constexpr std::int32_t kLaneHoldBeatMaxMs = 3000;

// Behavior 1 (purposeful smoke throw, mode 2 only) parameters:
constexpr float kDuelSuppressMaxDistU = 1200.0f;      // close/mid clear-LOS duel cutoff
constexpr float kDupSmokeRadiusFrac = 0.85f;          // target already covered if within 0.85*r
constexpr std::int32_t kDupSmokeMinRemainMs = 2500;   // allow refresh in final 2.5 s of fade
constexpr float kMinSmokeThrowDistU = 180.0f;         // outside immediate feet/cap radius
constexpr float kMaxSmokeThrowDistU = 1100.0f;        // practical IW5 smoke lob range
constexpr float kObjEnemyExpectedMin = 0.30f;         // matches botnav_brain.hpp:1656

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool is_finite_v3(const Vec3f& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float dist2d_sq(const Vec3f& a, const Vec3f& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

inline float dist2d(const Vec3f& a, const Vec3f& b) {
    return std::sqrt(dist2d_sq(a, b));
}

// Callback returning true iff a SOLID_WORLD trace from a to b is unobstructed.
using WorldClearFn = bool (*)(const Vec3f& a, const Vec3f& b, void* user);

// Master dvar bots_smoke_tactics: 0 = OFF (default), 1 = Reactions Only, 2 = Full v2.
enum class Mode : std::uint8_t {
    kOff = 0,
    kReactionsOnly = 1,
    kFull = 2,
};

inline Mode sanitize_mode(int raw) {
    if (raw <= 0) return Mode::kOff;
    if (raw == 1) return Mode::kReactionsOnly;
    return Mode::kFull;
}

// Bot task classification for strict Behavior 2 / 3 gating.
// Presence-based tasks are explicitly exempt regardless of who threw the smoke.
enum class BotTask : std::uint8_t {
    kHoldAngle = 0,
    kOverwatch = 1,
    kGuardPost = 2,
    kCapObjective = 3,
    kPlantOrDefuse = 4,
    kReloadOrHealInCover = 5,
    kCrossThroughSmoke = 6,
    kRoam = 7,
};

inline bool is_sight_dependent_hold(BotTask task) {
    return task == BotTask::kHoldAngle ||
           task == BotTask::kOverwatch ||
           task == BotTask::kGuardPost;
}

inline bool is_smoke_exempt_task(BotTask task) {
    return !is_sight_dependent_hold(task);
}

// Flat shared smoke record (zero owner_team field).
struct ActiveSmoke {
    Vec3f position{};
    float effective_radius = kDefaultSmokeRadius;
    float z_min = kSmokeZMinOffset;
    float z_max = kSmokeZMaxOffset;
    std::int32_t bloom_ready_ms = 0;
    std::int32_t expire_ms = 0;
    bool active = false;
};

inline ActiveSmoke make_active_smoke(
    const Vec3f& detonation_pos,
    std::int32_t detonate_ms,
    float effective_radius = kDefaultSmokeRadius,
    std::int32_t bloom_delay_ms = kDefaultBloomDelayMs,
    std::int32_t duration_ms = kDefaultSmokeDurationMs) {
    ActiveSmoke s{};
    if (!is_finite_v3(detonation_pos) || !(effective_radius > 0.0f) || duration_ms <= 0) {
        return s;
    }
    if (bloom_delay_ms < 0) bloom_delay_ms = 0;
    s.position = detonation_pos;
    s.effective_radius = effective_radius;
    s.z_min = detonation_pos.z + kSmokeZMinOffset;
    s.z_max = detonation_pos.z + kSmokeZMaxOffset;
    s.bloom_ready_ms = detonate_ms + bloom_delay_ms;
    s.expire_ms = detonate_ms + duration_ms;
    s.active = true;
    return s;
}

inline bool is_smoke_bloomed(const ActiveSmoke& s, std::int32_t now_ms) {
    return s.active && now_ms >= s.bloom_ready_ms && now_ms < s.expire_ms;
}

inline Vec3f smoke_trace_origin(const ActiveSmoke& s) {
    return Vec3f{s.position.x, s.position.y, s.position.z + kSmokeTraceLiftZ};
}

// Flat fixed-capacity smoke table (L1 lifetime, cleared on map/round reset).
struct SmokeTable {
    std::array<ActiveSmoke, kMaxSmokes> items{};

    void clear() {
        for (auto& s : items) s = ActiveSmoke{};
    }

    void prune_expired(std::int32_t now_ms) {
        for (auto& s : items) {
            if (s.active && now_ms >= s.expire_ms) {
                s = ActiveSmoke{};
            }
        }
    }

    bool add_smoke(const ActiveSmoke& sm) {
        if (!sm.active) return false;
        int slot = -1;
        int oldest_idx = 0;
        std::int32_t oldest_exp = items[0].expire_ms;
        for (int i = 0; i < kMaxSmokes; ++i) {
            if (!items[i].active) {
                slot = i;
                break;
            }
            if (items[i].expire_ms < oldest_exp) {
                oldest_exp = items[i].expire_ms;
                oldest_idx = i;
            }
        }
        if (slot < 0) slot = oldest_idx;
        items[slot] = sm;
        return true;
    }

    int active_count(std::int32_t now_ms) const {
        int n = 0;
        for (const auto& s : items) {
            if (is_smoke_bloomed(s, now_ms)) ++n;
        }
        return n;
    }
};

// -----------------------------------------------------------------------------
// Geometry-Safe Smoke Predicates
// -----------------------------------------------------------------------------

// True iff bot_eye is inside an active bloomed smoke cloud AND unobstructed from
// smoke.position + (0, 0, 40) by SOLID_WORLD geometry. Thermal optics are immune.
inline bool is_bot_blinded_by_smoke(
    const Vec3f& bot_eye,
    bool has_thermal,
    const ActiveSmoke& smoke,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user) {
    if (!is_smoke_bloomed(smoke, now_ms)) return false;
    if (!is_finite_v3(bot_eye)) return false;
#ifndef SMOKE_MUTANT_IGNORES_THERMAL
    if (has_thermal) return false;
#else
    (void)has_thermal;
#endif

    // Cheap 2D horizontal + vertical eye bounds check before any world trace.
    const float r = smoke.effective_radius;
    if (dist2d_sq(bot_eye, smoke.position) > r * r) return false;
#ifndef SMOKE_MUTANT_NO_Z_CLAMP
    if (bot_eye.z < smoke.z_min || bot_eye.z > smoke.z_max) return false;
#endif

#ifndef SMOKE_MUTANT_NO_WORLD_TRACE
    if (!world_clear) return false;
    if (!world_clear(smoke_trace_origin(smoke), bot_eye, user)) return false;
#else
    (void)world_clear;
    (void)user;
#endif
    return true;
}

// Helper: find whether ANY active smoke blinds bot_eye, and return max expire_ms.
inline bool is_any_smoke_blinding(
    const Vec3f& bot_eye,
    bool has_thermal,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user,
    std::int32_t* out_max_expire_ms = nullptr) {
    bool blinded = false;
    std::int32_t max_exp = 0;
    for (const auto& sm : smokes.items) {
        if (is_bot_blinded_by_smoke(bot_eye, has_thermal, sm, now_ms, world_clear, user)) {
            if (!blinded || sm.expire_ms > max_exp) {
                max_exp = sm.expire_ms;
            }
            blinded = true;
        }
    }
    if (out_max_expire_ms) *out_max_expire_ms = blinded ? max_exp : 0;
    return blinded;
}

// True iff an active bloomed smoke obstructs an ALREADY geometry-clear sightline
// bot_eye -> post_pt strictly before post_pt (distance < dist(bot_eye, post_pt)),
// with a clear SOLID_WORLD path from smoke origin (+40u) to the lane intersection.
inline bool does_smoke_block_watched_lane(
    const Vec3f& bot_eye,
    const Vec3f& post_pt,
    bool has_thermal,
    bool bot_blinded,
    const ActiveSmoke& smoke,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user) {
    if (!is_smoke_bloomed(smoke, now_ms)) return false;
    if (!is_finite_v3(bot_eye) || !is_finite_v3(post_pt)) return false;
    if (bot_blinded) return false;
#ifndef SMOKE_MUTANT_IGNORES_THERMAL
    if (has_thermal) return false;
#else
    (void)has_thermal;
#endif
    if (!world_clear) return false;

    const float dx = post_pt.x - bot_eye.x;
    const float dy = post_pt.y - bot_eye.y;
    const float dz = post_pt.z - bot_eye.z;
    const float r = smoke.effective_radius;
    const float r2 = r * r;

    // Compute parameter interval [t_lo, t_hi] where horizontal ray intersects circle (S_xy, r).
    const float fx = bot_eye.x - smoke.position.x;
    const float fy = bot_eye.y - smoke.position.y;
    const float a2d = dx * dx + dy * dy;

    float t_lo = 0.0f;
    float t_hi = 1.0f;
#ifdef SMOKE_MUTANT_BLOCKS_BEHIND_POST
    const float t_max_limit = 1000.0f;
#else
    const float t_max_limit = 1.0f;
#endif

    if (a2d <= 1e-6f) {
        // Purely vertical sightline.
        if (fx * fx + fy * fy > r2) return false;
        t_lo = 0.0f;
        t_hi = t_max_limit;
    } else {
        const float b2d = 2.0f * (fx * dx + fy * dy);
        const float c2d = (fx * fx + fy * fy) - r2;
        const float disc = b2d * b2d - 4.0f * a2d * c2d;
        if (disc < 0.0f) return false;
        const float sq = std::sqrt(disc);
        const float inv = 0.5f / a2d;
        const float t0 = (-b2d - sq) * inv;
        const float t1 = (-b2d + sq) * inv;
        if (t1 <= 0.0f || t0 >= t_max_limit) return false;
        t_lo = std::max(0.0f, t0);
        t_hi = std::min(t_max_limit, t1);
    }
    if (t_lo >= t_hi) return false;

    // Intersect [t_lo, t_hi] with vertical smoke bounds [z_min, z_max].
#ifndef SMOKE_MUTANT_NO_Z_CLAMP
    if (std::fabs(dz) <= 1e-6f) {
        if (bot_eye.z < smoke.z_min || bot_eye.z > smoke.z_max) return false;
    } else {
        float tz0 = (smoke.z_min - bot_eye.z) / dz;
        float tz1 = (smoke.z_max - bot_eye.z) / dz;
        if (tz0 > tz1) std::swap(tz0, tz1);
        t_lo = std::max(t_lo, tz0);
        t_hi = std::min(t_hi, tz1);
        if (t_lo >= t_hi) return false;
    }
#endif

    // Ensure the smoke actually intersects strictly before post_pt (t_lo < 1.0).
#ifndef SMOKE_MUTANT_BLOCKS_BEHIND_POST
    if (t_lo >= 1.0f) return false;
#endif

    // Geometry-clear AFTER cheap circle/Z intersection (h-1220-132902-49cb): eliminates cross-map wall rays
    // while still refusing to report smoke blocking a lane already blocked by a wall!
#ifndef SMOKE_MUTANT_BLOCKS_THROUGH_WALL
    if (!world_clear(bot_eye, post_pt, user)) return false;
#endif

    // Check SOLID_WORLD reachability from smoke origin (+40u) to the lane intersection midpoint.
    const float t_mid = 0.5f * (t_lo + t_hi);
    const Vec3f q{bot_eye.x + t_mid * dx, bot_eye.y + t_mid * dy, bot_eye.z + t_mid * dz};
#ifndef SMOKE_MUTANT_NO_WORLD_TRACE
    if (!world_clear(smoke_trace_origin(smoke), q, user)) return false;
#endif
    return true;
}

inline bool is_any_smoke_blocking_lane(
    const Vec3f& bot_eye,
    const Vec3f& post_pt,
    bool has_thermal,
    bool bot_blinded,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user,
    std::int32_t* out_max_expire_ms = nullptr) {
    bool blocked = false;
    std::int32_t max_exp = 0;
    for (const auto& sm : smokes.items) {
        if (does_smoke_block_watched_lane(
                bot_eye, post_pt, has_thermal, bot_blinded, sm, now_ms, world_clear, user)) {
            if (!blocked || sm.expire_ms > max_exp) {
                max_exp = sm.expire_ms;
            }
            blocked = true;
        }
    }
    if (out_max_expire_ms) *out_max_expire_ms = blocked ? max_exp : 0;
    return blocked;
}

// -----------------------------------------------------------------------------
// Chooser Suppression Table (Zero Ping-Pong, Flat Per-Bot Fixed Slots)
// -----------------------------------------------------------------------------

struct SpotSuppression {
    std::int32_t spot_id = -1;
    std::int32_t post_id = -1;  // -1 = whole vacated spot suppressed (Behavior 2); >=0 = (spot, post) pair (Behavior 3)
    std::int32_t expire_ms = 0;
    bool active = false;
};

struct SuppressionTable {
    std::array<std::array<SpotSuppression, kMaxSuppressPerBot>, kMaxBots> slots{};

    void clear_all() {
        for (auto& bot : slots) {
            for (auto& e : bot) e = SpotSuppression{};
        }
    }

    void clear_bot(int bot_idx) {
        if (bot_idx < 0 || bot_idx >= kMaxBots) return;
        for (auto& e : slots[bot_idx]) e = SpotSuppression{};
    }

    void stamp(int bot_idx, std::int32_t spot_id, std::int32_t post_id, std::int32_t expire_ms) {
#ifdef SMOKE_MUTANT_NO_EXPIRE_STAMP
        (void)bot_idx;
        (void)spot_id;
        (void)post_id;
        (void)expire_ms;
        return;
#else
        if (bot_idx < 0 || bot_idx >= kMaxBots || spot_id < 0 || expire_ms <= 0) return;
        auto& bot = slots[bot_idx];
        int free_idx = -1;
        int oldest_idx = 0;
        std::int32_t oldest_exp = bot[0].expire_ms;
        for (int i = 0; i < kMaxSuppressPerBot; ++i) {
            auto& e = bot[i];
            if (e.active && e.spot_id == spot_id && e.post_id == post_id) {
                if (expire_ms > e.expire_ms) e.expire_ms = expire_ms;
                return;
            }
            if (!e.active && free_idx < 0) free_idx = i;
            if (e.active && e.expire_ms < oldest_exp) {
                oldest_exp = e.expire_ms;
                oldest_idx = i;
            }
        }
        const int dst = (free_idx >= 0) ? free_idx : oldest_idx;
        bot[dst] = SpotSuppression{spot_id, post_id, expire_ms, true};
#endif
    }

    // Returns true iff (spot_id, post_id) is currently suppressed for bot_idx at now_ms.
    // A vacated-spot stamp (post_id == -1) suppresses ALL posts at that spot.
    bool is_suppressed(int bot_idx, std::int32_t spot_id, std::int32_t post_id, std::int32_t now_ms) const {
        if (bot_idx < 0 || bot_idx >= kMaxBots || spot_id < 0) return false;
        for (const auto& e : slots[bot_idx]) {
            if (!e.active || now_ms >= e.expire_ms) continue;
            if (e.spot_id != spot_id) continue;
            if (e.post_id < 0 || e.post_id == post_id) return true;
        }
        return false;
    }

    void prune_expired(std::int32_t now_ms) {
        for (auto& bot : slots) {
            for (auto& e : bot) {
                if (e.active && now_ms >= e.expire_ms) {
                    e = SpotSuppression{};
                }
            }
        }
    }
};

// -----------------------------------------------------------------------------
// Behavior 2: Safe Rear Step-Out When Blinded (modes 1 & 2)
// -----------------------------------------------------------------------------

struct AdjArea {
    std::int32_t area_id = -1;
    Vec3f pos{};                 // reachable navmesh area center (feet)
    float eye_z_offset = 60.0f;  // standing eye offset
    bool has_hard_cover = false;
};

enum class StepOutAction : std::uint8_t {
    kNone = 0,
    kStepOut = 1,
    kHoldHardCover = 2,
};

struct StepOutResult {
    StepOutAction action = StepOutAction::kNone;
    std::int32_t target_area_id = -1;
    std::int32_t suppress_expire_ms = 0;
    float best_score = 0.0f;
};

struct BlindedDelayOpt {
    bool enabled = false;
    std::int32_t blinded_elapsed_ms = 0;
    float habits_0_100 = 50.0f;
    float game_sense_0_100 = 50.0f;
};

inline StepOutResult evaluate_blinded_step_out(
    Mode mode,
    int bot_idx,
    BotTask task,
    const Vec3f& bot_eye,
    bool has_thermal,
    std::int32_t cur_spot_id,
    bool has_threat_pos,
    const Vec3f& threat_pos,
    const AdjArea* adj_areas,
    int adj_count,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user,
    SuppressionTable& suppress,
    const BlindedDelayOpt& delay_opt = {}) {
    StepOutResult out{};
#ifndef SMOKE_MUTANT_OFF_ACTS
    if (mode == Mode::kOff) return out;
#else
    (void)mode;
#endif
#ifndef SMOKE_MUTANT_FLUSHES_EXEMPT_TASK
    if (!is_sight_dependent_hold(task)) return out;
#else
    (void)task;
#endif

    std::int32_t max_exp = 0;
    if (!is_any_smoke_blinding(bot_eye, has_thermal, smokes, now_ms, world_clear, user, &max_exp)) {
        return out;
    }

    // Difficulty v3.2 curve3 rear-exit reaction delay (Rookie ~1100 ms -> Regular 450 ms -> Legend 150 ms).
    if (delay_opt.enabled) {
        const botskill::SmokeSkillParams sk =
            botskill::smoke_skill_params(delay_opt.habits_0_100, delay_opt.game_sense_0_100);
        if (delay_opt.blinded_elapsed_ms < sk.rear_exit_delay_ms) {
            return out;
        }
    }

    // Threat direction unit vector in 2D (from bot toward guarded post / last enemy).
    float tx = 0.0f;
    float ty = 0.0f;
    bool valid_threat = false;
    if (has_threat_pos && is_finite_v3(threat_pos)) {
        const float vx = threat_pos.x - bot_eye.x;
        const float vy = threat_pos.y - bot_eye.y;
        const float len = std::sqrt(vx * vx + vy * vy);
        if (len > 1e-3f) {
            tx = vx / len;
            ty = vy / len;
            valid_threat = true;
        }
    }

    int best_idx = -1;
    float best_score = -1e9f;

    if (adj_areas && adj_count > 0) {
        for (int i = 0; i < adj_count; ++i) {
            const AdjArea& a = adj_areas[i];
            if (a.area_id < 0 || a.area_id == cur_spot_id || !is_finite_v3(a.pos)) continue;
            if (suppress.is_suppressed(bot_idx, a.area_id, -1, now_ms)) continue;

            const Vec3f cand_eye{a.pos.x, a.pos.y, a.pos.z + a.eye_z_offset};
            // Candidate must be clear of active smoke blindness (outside radius or behind solid cover).
            if (is_any_smoke_blinding(cand_eye, /*has_thermal=*/false, smokes, now_ms, world_clear, user)) {
                continue;
            }

            const float mx = a.pos.x - bot_eye.x;
            const float my = a.pos.y - bot_eye.y;
            const float mlen = std::sqrt(mx * mx + my * my);
            if (mlen <= 1e-3f) continue;

            float away_dot = 0.0f;
            if (valid_threat) {
                const float forward_dot = (mx * tx + my * ty) / mlen;
                away_dot = -forward_dot;
#ifndef SMOKE_MUTANT_STEPS_FORWARD_INTO_FIRE
                if (away_dot < kMinSafeAwayDot) continue;
#endif
            }

#ifdef SMOKE_MUTANT_STEPS_FORWARD_INTO_FIRE
            const float score = (-away_dot) * 100.0f - 0.05f * mlen;
#else
            const float score = away_dot * 100.0f + (a.has_hard_cover ? 25.0f : 0.0f) - 0.05f * mlen;
#endif
            if (score > best_score) {
                best_score = score;
                best_idx = i;
            }
        }
    }

    if (best_idx >= 0) {
        suppress.stamp(bot_idx, cur_spot_id, -1, max_exp);
        out.action = StepOutAction::kStepOut;
        out.target_area_id = adj_areas[best_idx].area_id;
        out.suppress_expire_ms = max_exp;
        out.best_score = best_score;
        return out;
    }

    // Boxed in (only enemy-facing exits or no unblinded adjacent areas): hold hard cover!
    out.action = StepOutAction::kHoldHardCover;
    out.target_area_id = cur_spot_id;
    out.suppress_expire_ms = max_exp;
    return out;
}

// -----------------------------------------------------------------------------
// Behavior 3: Lane-Blocked Brief Hold & Clean Rotation (modes 1 & 2)
// -----------------------------------------------------------------------------

enum class LaneHoldAction : std::uint8_t {
    kNone = 0,
    kHoldLaneFront = 1,
    kDropHoldAndRotate = 2,
};

struct LaneHoldResult {
    LaneHoldAction action = LaneHoldAction::kNone;
    std::int32_t spot_id = -1;
    std::int32_t post_id = -1;
    std::int32_t suppress_expire_ms = 0;
    std::int32_t beat_ms = 0;
    botstyle::SmokeReactionMode reaction_mode = botstyle::SMOKE_HOLD_EDGE;
};

struct LaneHoldState {
    std::int32_t spot_id = -1;
    std::int32_t post_id = -1;
    std::int32_t last_check_ms = -100000;
    std::int32_t blocked_since_ms = -1;
    std::int32_t beat_ms = 0;
    std::int32_t last_expire_ms = 0;

    void reset() {
        spot_id = -1;
        post_id = -1;
        last_check_ms = -100000;
        blocked_since_ms = -1;
        beat_ms = 0;
        last_expire_ms = 0;
    }
};

struct LaneHoldTable {
    std::array<LaneHoldState, kMaxBots> bots{};

    void clear_all() {
        for (auto& b : bots) b.reset();
    }

    void clear_bot(int bot_idx) {
        if (bot_idx < 0 || bot_idx >= kMaxBots) return;
        bots[bot_idx].reset();
    }
};

inline std::int32_t compute_lane_hold_beat_ms_bounded(
    int bot_idx, std::int32_t spot_id, std::int32_t post_id, std::int32_t start_ms,
    std::int32_t min_ms, std::int32_t max_ms) {
    if (min_ms < 100) min_ms = 100;
    if (max_ms < min_ms) max_ms = min_ms;
    std::uint32_t h = 2166136261u;
    auto mix = [&](std::uint32_t v) {
        h ^= v;
        h *= 16777619u;
    };
    mix(static_cast<std::uint32_t>(bot_idx + 17));
    mix(static_cast<std::uint32_t>(spot_id));
    mix(static_cast<std::uint32_t>(post_id));
    mix(static_cast<std::uint32_t>(start_ms));
    h ^= (h >> 16);
    h *= 0x85ebca6bu;
    h ^= (h >> 13);
    const std::uint32_t span = static_cast<std::uint32_t>(max_ms - min_ms + 1);
    return min_ms + static_cast<std::int32_t>(h % span);
}

inline std::int32_t compute_lane_hold_beat_ms(
    int bot_idx, std::int32_t spot_id, std::int32_t post_id, std::int32_t start_ms) {
    return compute_lane_hold_beat_ms_bounded(
        bot_idx, spot_id, post_id, start_ms, kLaneHoldBeatMinMs, kLaneHoldBeatMaxMs);
}

inline LaneHoldResult evaluate_lane_blocked_hold(
    Mode mode,
    int bot_idx,
    BotTask task,
    const Vec3f& bot_eye,
    bool has_thermal,
    std::int32_t spot_id,
    std::int32_t post_id,
    const Vec3f& post_pt,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user,
    LaneHoldTable& lane_state,
    SuppressionTable& suppress,
    const botstyle::SmokeStyleSlice* style_opt = nullptr) {
    LaneHoldResult out{};
    if (style_opt != nullptr) {
        out.reaction_mode = style_opt->reaction_mode;
    }
    if (bot_idx < 0 || bot_idx >= kMaxBots) return out;
    auto& st = lane_state.bots[bot_idx];

#ifndef SMOKE_MUTANT_OFF_ACTS
    if (mode == Mode::kOff) {
        st.reset();
        return out;
    }
#else
    (void)mode;
#endif

    if (!is_sight_dependent_hold(task) || spot_id < 0 || post_id < 0) {
        st.reset();
        return out;
    }
#ifndef SMOKE_MUTANT_IGNORES_THERMAL
    if (has_thermal) {
        st.reset();
        return out;
    }
#endif

    if (st.spot_id != spot_id || st.post_id != post_id) {
        st.reset();
        st.spot_id = spot_id;
        st.post_id = post_id;
    }

    // ~2 Hz check cadence while hold is unblocked or while waiting inside the beat window.
    const bool due_for_poll = (st.last_check_ms < 0) || ((now_ms - st.last_check_ms) >= kLaneCheckCadenceMs);
    const bool beat_ready = (st.blocked_since_ms >= 0) && ((now_ms - st.blocked_since_ms) >= st.beat_ms);
    if (!due_for_poll && !beat_ready) {
        if (st.blocked_since_ms >= 0) {
            out.action = LaneHoldAction::kHoldLaneFront;
            out.spot_id = spot_id;
            out.post_id = post_id;
            out.suppress_expire_ms = st.last_expire_ms;
            out.beat_ms = st.beat_ms;
        }
        return out;
    }
    st.last_check_ms = now_ms;

    // If bot is itself blinded, Behavior 2 owns the reaction.
    const bool blinded = is_any_smoke_blinding(bot_eye, has_thermal, smokes, now_ms, world_clear, user);
    if (blinded) {
        st.blocked_since_ms = -1;
        return out;
    }

    std::int32_t max_exp = 0;
    const bool blocked = is_any_smoke_blocking_lane(
        bot_eye, post_pt, has_thermal, /*bot_blinded=*/false, smokes, now_ms, world_clear, user, &max_exp);
    if (!blocked) {
        st.blocked_since_ms = -1;
        st.beat_ms = 0;
        st.last_expire_ms = 0;
        return out;
    }

    if (st.blocked_since_ms < 0) {
        st.blocked_since_ms = now_ms;
#ifndef SMOKE_MUTANT_STYLE_IGNORES_BEAT_BOUNDS
        if (style_opt != nullptr && style_opt->lane_beat_min_ms > 0 && style_opt->lane_beat_max_ms >= style_opt->lane_beat_min_ms) {
            st.beat_ms = compute_lane_hold_beat_ms_bounded(
                bot_idx, spot_id, post_id, now_ms, style_opt->lane_beat_min_ms, style_opt->lane_beat_max_ms);
        } else {
            st.beat_ms = compute_lane_hold_beat_ms(bot_idx, spot_id, post_id, now_ms);
        }
#else
        st.beat_ms = compute_lane_hold_beat_ms(bot_idx, spot_id, post_id, now_ms);
#endif
    }
    st.last_expire_ms = max_exp;

#ifndef SMOKE_MUTANT_DROPS_IMMEDIATELY
    if ((now_ms - st.blocked_since_ms) < st.beat_ms) {
        out.action = LaneHoldAction::kHoldLaneFront;
        out.spot_id = spot_id;
        out.post_id = post_id;
        out.suppress_expire_ms = max_exp;
        out.beat_ms = st.beat_ms;
        return out;
    }
#endif

    // Lane remained blocked past the randomized 1.5-3.0 s beat: drop hold and stamp (spot, post).
    suppress.stamp(bot_idx, spot_id, post_id, max_exp);
    const std::int32_t used_beat = st.beat_ms;
    st.blocked_since_ms = -1;
    st.beat_ms = 0;

    out.action = LaneHoldAction::kDropHoldAndRotate;
    out.spot_id = spot_id;
    out.post_id = post_id;
    out.suppress_expire_ms = max_exp;
    out.beat_ms = used_beat;
    return out;
}

// -----------------------------------------------------------------------------
// Hard-Cover Invariance Contract (Smoke NEVER Counts as Bullet Cover)
// -----------------------------------------------------------------------------

struct CoverSpot {
    std::int32_t spot_id = -1;
    Vec3f eye_pos{};
    float base_score = 0.0f;
};

// Returns true iff SOLID_WORLD alone blocks bullet LOS from threat_eye to spot_eye.
// Active smokes are structurally ignored so smoke can NEVER count as bullet cover.
inline bool is_hard_cover_from_threat(
    const Vec3f& spot_eye,
    const Vec3f& threat_eye,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user) {
    if (!world_clear) return false;
    const bool world_blocked = !world_clear(spot_eye, threat_eye, user);
#ifdef SMOKE_MUTANT_TREATS_SMOKE_AS_COVER
    if (world_blocked) return true;
    return is_any_smoke_blocking_lane(
        spot_eye, threat_eye, /*has_thermal=*/false, /*bot_blinded=*/false, smokes, now_ms, world_clear, user);
#else
    (void)smokes;
    (void)now_ms;
    return world_blocked;
#endif
}

inline std::int32_t pick_hard_cover_spot(
    const CoverSpot* spots,
    int count,
    const Vec3f& threat_eye,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user) {
    std::int32_t best_id = -1;
    float best_score = -1e9f;
    if (!spots || count <= 0) return -1;
    for (int i = 0; i < count; ++i) {
        if (!is_hard_cover_from_threat(spots[i].eye_pos, threat_eye, smokes, now_ms, world_clear, user)) {
            continue;
        }
        if (spots[i].base_score > best_score) {
            best_score = spots[i].base_score;
            best_id = spots[i].spot_id;
        }
    }
    return best_id;
}

// -----------------------------------------------------------------------------
// Behavior 1: Purposeful Smoke Throws (mode 2 ONLY)
// -----------------------------------------------------------------------------
// (1a) Suppress harmful throws:
//      - Active close/mid duel with clear LOS (stops 26.2% pin-pull cancel spam)
//      - Target already covered by an active smoke (> 2.5 s remaining, clear SOLID_WORLD)
//      - Sniper overwatch self-blinding its own sightline without thermal
//      - Low-HP open retreat (explicit v2 non-goal: never panic-throw while retreating!)
// (1b) Purposeful targeted throws (when bot has smoke ammo & not mid-duel / not low-HP retreat):
//      - Objective push: moving to contested/expected-enemy cap/plant/defuse from outside cap radius
//      - Hot-lane crossing: pathing across a contested choke toward an objective

enum class ThrowAction : std::uint8_t {
    kNone = 0,
    kSuppress = 1,
    kThrow = 2,
};

enum class ThrowReason : std::uint8_t {
    kNone = 0,
    kModeDisabled = 1,
    kNoSmokeAmmo = 2,
    kActiveDuelClearLos = 3,
    kDuplicateSmoke = 4,
    kSniperSelfBlind = 5,
    kLowHpRetreat = 6,
    kObjectivePush = 7,
    kHotLaneCrossing = 8,
    kLegacyAllowed = 9,
    kHumanWingmanRespect = 10,
    kThermalAmbush = 11,
    kSkillRateSkipped = 12,
};

struct SmokeEngagementResult {
    botstyle::SmokePushDecision push_decision = botstyle::SMOKE_DECISION_HOLD_OR_RETREAT;
    bool lmg_suppress_smoke_edge = false;
};

// Archetype Style v2.0 smoke engagement helper:
//   - Push-through with Active Killbox / recent-death anti-lemming veto
//   - Thermal Predator hold/ambush through smoke
//   - Gated Heavy LMG smoke-edge suppression (clip>=25, <=1.2 s post-sight, !silenced, !S&D)
inline SmokeEngagementResult evaluate_smoke_engagement(
    Mode mode,
    const botstyle::SmokeStyleSlice& style,
    const botstyle::SmokePushContext& push_ctx,
    const botstyle::LmgSmokeSuppressContext& lmg_ctx) noexcept {
    SmokeEngagementResult out{};
    if (mode == Mode::kOff) return out;
#ifdef SMOKE_MUTANT_PUSH_IGNORES_KILLBOX
    botstyle::SmokePushContext patched = push_ctx;
    patched.in_active_killbox = false;
    patched.recent_smoke_exit_death = false;
    out.push_decision = botstyle::evaluate_smoke_push_through(style, patched);
#else
    out.push_decision = botstyle::evaluate_smoke_push_through(style, push_ctx);
#endif
#ifdef SMOKE_MUTANT_LMG_SUPPRESS_IN_SD
    botstyle::LmgSmokeSuppressContext patched_lmg = lmg_ctx;
    patched_lmg.is_sd_mode = false;
    patched_lmg.is_silenced = false;
    out.lmg_suppress_smoke_edge = botstyle::can_lmg_suppress_smoke_edge(style, patched_lmg);
#else
    out.lmg_suppress_smoke_edge = botstyle::can_lmg_suppress_smoke_edge(style, lmg_ctx);
#endif
    return out;
}

struct SmokeThrowContext {
    Vec3f bot_eye{};
    bool has_smoke_ammo = false;
    bool has_thermal = false;

    // 1a: duel & retreat safety
    bool in_active_duel = false;
    bool has_clear_los_to_enemy = false;
    float enemy_dist_u = 9999.0f;
    bool retreating_low_hp = false;

    // 1a: sniper overwatch self-blind guard
    bool is_sniper_overwatch = false;
    bool has_watched_look_pt = false;
    Vec3f watched_look_pt{};

    // 1a: optional existing/legacy brain trigger target being vetted
    bool has_legacy_candidate = false;
    Vec3f legacy_target_pos{};

    // 1b: objective push candidate (no prefers_tactical_entry dead-gate)
    bool pushing_objective = false;
    bool objective_contested = false;
    float objective_enemy_prob = 0.0f;
    float objective_cap_radius_u = 160.0f;
    Vec3f objective_pos{};

    // 1b: hot-lane crossing candidate
    bool crossing_hot_choke = false;
    bool choke_contested = false;
    Vec3f choke_pos{};

    // Archetype Style v2.0 + Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool style_enabled = false;
    botstyle::SmokeStyleSlice style{};
    bool human_wingman_aim_crossed = false;     // Human Wingman invariant: never smoke across human ally's aim
    bool has_overlook_watcher = false;          // Utility v2 Play 3: enemy sniper/overwatch watching our crossing
    Vec3f overlook_watcher_pos{};
    bool has_thermal_smoke_lane = false;        // Thermal+Smoke predator ambush lane
    Vec3f thermal_ambush_pos{};
    float habits_0_100 = 50.0f;
    float game_sense_0_100 = 50.0f;
    float throw_roll_0_1 = 0.0f;
    float lobby_smoke_mult = 1.0f;              // Lobby Chemistry v2 smoke mult (1.0f = neutral / OFF)
};

struct SmokeThrowResult {
    ThrowAction action = ThrowAction::kNone;
    ThrowReason reason = ThrowReason::kNone;
    Vec3f target_pos{};
    std::int32_t commit_wait_ms = 0;  // estimated bounce-detonate + bloom wait before push
    bool overlook_shifted = false;    // true when Play 3 shifted smoke onto enemy overlook watcher
};

// In mode 2, own smoke must not trigger
// self-hazard movement freeze (goal.stand(kHazard)) on the thrower.
inline bool is_offhand_smoke_self_hazard_exempt(Mode mode) {
    return mode == Mode::kFull;
}

// Measured IW5 smoke detonation timing: short bounce (~139 u) detonates at ~1000 ms;
// long throw (~730 u) detonated at 1800-2100 ms.
inline std::int32_t estimate_smoke_commit_wait_ms(
    float throw_dist_u, std::int32_t bloom_delay_ms = kDefaultBloomDelayMs) {
    if (!(throw_dist_u > 0.0f)) throw_dist_u = 0.0f;
    float frac = (throw_dist_u - 140.0f) / (730.0f - 140.0f);
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    const std::int32_t fuse_ms = 1000 + static_cast<std::int32_t>(std::lround(frac * 900.0f));
    return fuse_ms + std::max<std::int32_t>(0, bloom_delay_ms);
}

inline bool is_target_already_smoked(
    const Vec3f& target_pos,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user) {
#ifdef SMOKE_MUTANT_B1_IGNORES_DUP_SMOKE
    (void)target_pos;
    (void)smokes;
    (void)now_ms;
    (void)world_clear;
    (void)user;
    return false;
#else
    if (!is_finite_v3(target_pos)) return false;
    const Vec3f lifted_target{target_pos.x, target_pos.y, target_pos.z + kSmokeTraceLiftZ};
    for (const auto& sm : smokes.items) {
        if (!sm.active) continue;
        if ((sm.expire_ms - now_ms) <= kDupSmokeMinRemainMs) continue;
        const float r = sm.effective_radius * kDupSmokeRadiusFrac;
        if (dist2d_sq(target_pos, sm.position) > r * r) continue;
        if (target_pos.z < sm.z_min || target_pos.z > sm.z_max) continue;
        if (world_clear && !world_clear(smoke_trace_origin(sm), lifted_target, user)) continue;
        return true;
    }
    return false;
#endif
}

inline bool would_sniper_self_blind(
    const SmokeThrowContext& ctx,
    const Vec3f& target_pos,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user) {
#ifdef SMOKE_MUTANT_B1_SNIPER_SELF_BLINDS
    (void)ctx;
    (void)target_pos;
    (void)now_ms;
    (void)world_clear;
    (void)user;
    return false;
#else
    if (!ctx.is_sniper_overwatch || ctx.has_thermal) return false;
    const ActiveSmoke cand = make_active_smoke(target_pos, now_ms);
    if (!cand.active) return false;
    if (is_bot_blinded_by_smoke(ctx.bot_eye, /*has_thermal=*/false, cand, now_ms, world_clear, user)) {
        return true;
    }
    if (ctx.has_watched_look_pt && is_finite_v3(ctx.watched_look_pt)) {
        if (does_smoke_block_watched_lane(
                ctx.bot_eye, ctx.watched_look_pt, /*has_thermal=*/false, /*bot_blinded=*/false,
                cand, now_ms, world_clear, user)) {
            return true;
        }
        // Also catch smoking directly on top of the watched look point itself.
        if (is_bot_blinded_by_smoke(ctx.watched_look_pt, /*has_thermal=*/false, cand, now_ms, world_clear, user)) {
            return true;
        }
    }
    return false;
#endif
}

inline SmokeThrowResult evaluate_smoke_throw(
    Mode mode,
    const SmokeThrowContext& ctx,
    const SmokeTable& smokes,
    std::int32_t now_ms,
    WorldClearFn world_clear,
    void* user) {
    SmokeThrowResult out{};

#ifndef SMOKE_MUTANT_B1_RUNS_IN_NON_FULL
    if (mode != Mode::kFull) {
        out.reason = ThrowReason::kModeDisabled;
        return out;
    }
#else
    (void)mode;
#endif

    if (!ctx.has_smoke_ammo || !is_finite_v3(ctx.bot_eye)) {
        out.reason = ThrowReason::kNoSmokeAmmo;
        return out;
    }

    // Explicit v2 non-goal: NEVER panic-throw smoke while retreating low-HP in the open.
    if (ctx.retreating_low_hp) {
#ifdef SMOKE_MUTANT_B1_LOW_HP_PANIC_THROW
        out.action = ThrowAction::kThrow;
        out.reason = ThrowReason::kLowHpRetreat;
        out.target_pos = ctx.bot_eye;
        out.commit_wait_ms = 1000;
        return out;
#else
        out.action = ThrowAction::kSuppress;
        out.reason = ThrowReason::kLowHpRetreat;
        return out;
#endif
    }

    // 1a: Suppress during an active close/mid clear-LOS duel.
#ifndef SMOKE_MUTANT_B1_THROWS_IN_DUEL
    if (ctx.in_active_duel && ctx.has_clear_los_to_enemy && ctx.enemy_dist_u <= kDuelSuppressMaxDistU) {
        out.action = ThrowAction::kSuppress;
        out.reason = ThrowReason::kActiveDuelClearLos;
        return out;
    }
#endif

    // Archetype Style v2.0 + Difficulty v3.2 gates when style_enabled is active.
    if (ctx.style_enabled) {
        // Human Wingman invariant: NEVER smoke across the human ally's active sightline!
#ifndef SMOKE_MUTANT_SMOKES_HUMAN_WINGMAN
        if (ctx.style.respect_human_wingman && ctx.human_wingman_aim_crossed) {
            out.action = ThrowAction::kSuppress;
            out.reason = ThrowReason::kHumanWingmanRespect;
            return out;
        }
#endif
    }

    // Skill + Lobby Chemistry throw-rate coin flip — evaluated ONLY once a throw trigger is
    // actually eligible (contested/hot, in range, non-duplicate, non-self-blind), so walking
    // toward an uncontested or out-of-range objective never emits kSkillRateSkipped.
    auto pass_throw_rate = [&]() -> bool {
        if (!ctx.style_enabled) return true;
        const botskill::SmokeSkillParams sk =
            botskill::smoke_skill_params(ctx.habits_0_100, ctx.game_sense_0_100);
        const float chem_mult = std::isfinite(ctx.lobby_smoke_mult)
            ? std::max(0.25f, std::min(2.0f, ctx.lobby_smoke_mult))
            : 1.0f;
        const float eff_throw_rate = (sk.throw_rate_01 <= 0.0f)
            ? 0.0f
            : std::max(0.0f, std::min(1.0f, sk.throw_rate_01 * chem_mult));
        return !(std::isfinite(ctx.throw_roll_0_1) && ctx.throw_roll_0_1 >= eff_throw_rate);
    };

    // Helper: Utility v2 Play 3 — shift smoke onto an active enemy overlook watcher so we blind them, not our push.
    auto maybe_shift_overlook = [&](const Vec3f& base_target, bool& shifted_out) -> Vec3f {
        shifted_out = false;
#ifndef SMOKE_MUTANT_IGNORES_OVERLOOK_SHIFT
        if (ctx.style_enabled && ctx.has_overlook_watcher && is_finite_v3(ctx.overlook_watcher_pos) &&
            ctx.style.overlook_smoke_eagerness >= 0.35f) {
            const float do_d = dist2d(ctx.bot_eye, ctx.overlook_watcher_pos);
            if (do_d >= kMinSmokeThrowDistU && do_d <= kMaxSmokeThrowDistU) {
                shifted_out = true;
                return ctx.overlook_watcher_pos;
            }
        }
#endif
        return base_target;
    };

    // 1b Trigger 0 (Thermal Predator): Thermal + Smoke ambush lane throw.
    if (ctx.style_enabled && ctx.style.thermal_smoke_ambush && ctx.has_thermal &&
        ctx.has_thermal_smoke_lane && is_finite_v3(ctx.thermal_ambush_pos)) {
        const float d = dist2d(ctx.bot_eye, ctx.thermal_ambush_pos);
        if (d >= kMinSmokeThrowDistU && d <= kMaxSmokeThrowDistU) {
            if (is_target_already_smoked(ctx.thermal_ambush_pos, smokes, now_ms, world_clear, user)) {
                out.action = ThrowAction::kSuppress;
                out.reason = ThrowReason::kDuplicateSmoke;
                return out;
            }
            if (!pass_throw_rate()) {
                out.action = ThrowAction::kNone;
                out.reason = ThrowReason::kSkillRateSkipped;
                return out;
            }
            out.action = ThrowAction::kThrow;
            out.reason = ThrowReason::kThermalAmbush;
            out.target_pos = ctx.thermal_ambush_pos;
            out.commit_wait_ms = estimate_smoke_commit_wait_ms(d);
            return out;
        }
    }

    // 1b Trigger 1: Objective push (contested or expected enemy, from outside capture radius).
    if (ctx.pushing_objective && is_finite_v3(ctx.objective_pos) &&
        (ctx.objective_contested || ctx.objective_enemy_prob >= kObjEnemyExpectedMin)) {
        bool shifted = false;
        const Vec3f chosen = maybe_shift_overlook(ctx.objective_pos, shifted);
        const float d = dist2d(ctx.bot_eye, chosen);
        const float min_d = shifted ? kMinSmokeThrowDistU : std::max(ctx.objective_cap_radius_u, kMinSmokeThrowDistU);
        if (d > min_d && d <= kMaxSmokeThrowDistU) {
            if (is_target_already_smoked(chosen, smokes, now_ms, world_clear, user)) {
                out.action = ThrowAction::kSuppress;
                out.reason = ThrowReason::kDuplicateSmoke;
                return out;
            }
            if (would_sniper_self_blind(ctx, chosen, now_ms, world_clear, user)) {
                out.action = ThrowAction::kSuppress;
                out.reason = ThrowReason::kSniperSelfBlind;
                return out;
            }
            if (!pass_throw_rate()) {
                out.action = ThrowAction::kNone;
                out.reason = ThrowReason::kSkillRateSkipped;
                return out;
            }
            out.action = ThrowAction::kThrow;
            out.reason = ThrowReason::kObjectivePush;
            out.target_pos = chosen;
            out.commit_wait_ms = estimate_smoke_commit_wait_ms(d);
            out.overlook_shifted = shifted;
            return out;
        }
    }

    // 1b Trigger 2: Hot-lane crossing (contested choke toward objective).
    if (ctx.crossing_hot_choke && ctx.choke_contested && is_finite_v3(ctx.choke_pos)) {
        bool shifted = false;
        const Vec3f chosen = maybe_shift_overlook(ctx.choke_pos, shifted);
        const float d = dist2d(ctx.bot_eye, chosen);
        if (d >= kMinSmokeThrowDistU && d <= kMaxSmokeThrowDistU) {
            if (is_target_already_smoked(chosen, smokes, now_ms, world_clear, user)) {
                out.action = ThrowAction::kSuppress;
                out.reason = ThrowReason::kDuplicateSmoke;
                return out;
            }
            if (would_sniper_self_blind(ctx, chosen, now_ms, world_clear, user)) {
                out.action = ThrowAction::kSuppress;
                out.reason = ThrowReason::kSniperSelfBlind;
                return out;
            }
            if (!pass_throw_rate()) {
                out.action = ThrowAction::kNone;
                out.reason = ThrowReason::kSkillRateSkipped;
                return out;
            }
            out.action = ThrowAction::kThrow;
            out.reason = ThrowReason::kHotLaneCrossing;
            out.target_pos = chosen;
            out.commit_wait_ms = estimate_smoke_commit_wait_ms(d);
            out.overlook_shifted = shifted;
            return out;
        }
    }

    // 1a: Vet an existing/legacy brain smoke-throw candidate (e.g. breach push / sniper overwatch).
    if (ctx.has_legacy_candidate && is_finite_v3(ctx.legacy_target_pos)) {
        if (is_target_already_smoked(ctx.legacy_target_pos, smokes, now_ms, world_clear, user)) {
            out.action = ThrowAction::kSuppress;
            out.reason = ThrowReason::kDuplicateSmoke;
            return out;
        }
        if (would_sniper_self_blind(ctx, ctx.legacy_target_pos, now_ms, world_clear, user)) {
            out.action = ThrowAction::kSuppress;
            out.reason = ThrowReason::kSniperSelfBlind;
            return out;
        }
        const float d = dist2d(ctx.bot_eye, ctx.legacy_target_pos);
        out.action = ThrowAction::kThrow;
        out.reason = ThrowReason::kLegacyAllowed;
        out.target_pos = ctx.legacy_target_pos;
        out.commit_wait_ms = estimate_smoke_commit_wait_ms(d);
        return out;
    }

    return out;
}

}  // namespace botsmoke
