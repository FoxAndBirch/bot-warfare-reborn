#pragma once
// botnav_impromptu_jump.hpp -- Pure Engine-Free C+20 Impromptu Jump-Arc & Corner Jump-Peek Core
// .
//
// Zero Windows/IW5 headers, zero heap allocations on hot path, pure LF, MSVC /O2 /W4 /WX /std:c++20,
// float32 x87check-clean arithmetic.
//
// DB3-verified physics & Stage 0a/0c empirical locks:
//   - Takeoff vertical speed: v_z0 = sqrt(2 * 800 * 39) = 249.8 u/s (pm_jump_takeoff 0x416650)
//   - Live effective gravity: g_eff = 680.0 u/s^2 (bottickfix.dll 16x3+2 ms + 0x5ce820 int rounding;
//     Stage 0a verified 663/665 = 0.30% false-clear overall, 0.15% on flat slope <= 0.25!)
//   - 4-chord parabola with knot #2 pinned at t_apex = v_z0 / g_eff (0.36735 s, apex 45.88 u)
//   - Upstream approach hurdle trigger: 32..72 u from LINK_MANTLE st.take (48..88 u before barrier), dz <= +38 u (8.4x vs <=24 u)
//   - Hard 0-fall-damage cap: z_takeoff - z_land <= 96 u (IW5 0x41e6b0 fall damage begins at 128 u)
//   - O(1) (~50 ns) .btz Section 8 trigger_hurt AABB prefilter (closes Highrise Area 593->597 ?9 void)
//   - 0-trace combat sprint-jump -> mid-air ADS corner peeks ("cameraing"): strictly aggressive archetypes
//     (sweat, rusher, quickscoper, streamer, pointman, femboy; 0% camper/sniper/bot), 8-15 s cooldown,
//     boosted on drives.bloodlust, gated on !area_no_stand & slope <= 0.25.

#include "bot_body_abi.hpp"
#include "botnav_archetype_style.hpp"
#include "botnav_body_planner.hpp"
#include "botnav_btz.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstdint>

namespace botjump {

using Vec3f = botbody::Vec3f;

constexpr uint32_t kMaxSlots = botbody::kBotBodyMaxSlots;  // 18

// DB3-verified IW5 jump physics (pm_jump_takeoff 0x416650, bottickfix.dll effective gravity)
constexpr float kVz0 = 249.8f;
#ifdef IMPROMPTU_MUTANT_WRONG_GRAVITY_800
constexpr float kGravityEff = 800.0f;  // Negative mutant: ignores bottickfix 16x3+2 ms int-rounding gravity!
#else
constexpr float kGravityEff = 680.0f;
#endif
constexpr float kTApex = kVz0 / kGravityEff;                          // 0.36735 s @ 680
constexpr float kApexHeightU = (kVz0 * kVz0) / (2.0f * kGravityEff);  // 45.88 u @ 680

constexpr float kCapsuleRadius = 15.0f;
constexpr float kCapsuleHeight = 70.0f;

// Locked safety & feel thresholds
constexpr float   kMaxSlope = 0.25f;                // Stage 0a: cuts false-clear 0.30% -> 0.15%
constexpr float   kMinGroundNormalZ = 0.96f;
constexpr float   kMaxHurdleDz = 38.0f;             // dz <= +38 u (45/45 S1Worker pass)
constexpr float   kHurdleMinSetbackU = 32.0f;       // Upstream approach window from st.take (48..88 u from barrier wall)
constexpr float   kHurdleMaxSetbackU = 72.0f;
constexpr float   kChord0TakeoffPadZ = 1.0f;        // Clears takeoff floor-seam startsolid on 0x50cf40
constexpr float   kChord3LandingPadZ = 2.5f;        // Clears CLIP_EPSILON (0.125 u) + .bna plane offset (7x < kStepZ)
constexpr float   kMaxDropDz = 96.0f;               // Hard 0-fall-damage cap (< 128 u IW5 min)
constexpr float   kRailDropMinDz = 18.0f;           // Open ledges <= 18 u walk off penalty-free
constexpr float   kRailMinBlockerHeightU = 18.0f;   // Real > 18 u rail blocker required for vault-drop
constexpr float   kMinInsideByU = 16.0f;            // Interior navmesh polygon landing margin
constexpr float   kMinCombatPeekFlatInsideByU = 12.0f;  // Flat (|dz| <= 12 u) combat corner peek interior margin
constexpr float   kMaxVoidDropU = 128.0f;           // Reject unbridged void drops > 128 u
constexpr float   kVoidProbeDepthU = 512.0f;        // Downward column depth into map trigger_hurt
constexpr float   kThinBarrierSpanU = 96.0f;        // Span beyond which unwalkable midpoints need void check
constexpr int32_t kJumpPrecondCooldownMs = 500;     // pm_check_jump 0x4168d0: now_ms - ps+0x7c > 500 ms
constexpr int32_t kShortcutCooldownMs = 2500;       // 2.5 s anti-pogo shortcut cooldown
constexpr int32_t kCombatPeekCdMinMs = 4000;        // 4-8 s combat corner jump-peek cooldown
constexpr int32_t kCombatPeekCdMaxMs = 8000;
constexpr int32_t kAirFailsafeMs = 1000;            // PHASE_IMPROMPTU_AIR hard failsafe
constexpr uint32_t kDefaultMaxTracesPerFrame = 12u; // Global 50 ms cap (tunable after Stage 0b benchclock)

// Archetype IDs matching botbrain::ArchetypeId (0..19)
constexpr uint8_t kArchRusher      = 0u;
constexpr uint8_t kArchCamper      = 1u;
constexpr uint8_t kArchSniper      = 2u;
constexpr uint8_t kArchQuickscoper = 3u;
constexpr uint8_t kArchRambo       = 5u;
constexpr uint8_t kArchSweat       = 6u;
constexpr uint8_t kArchActualBot   = 7u;
constexpr uint8_t kArchLoudmouth   = 10u;
constexpr uint8_t kArchStreamer    = 11u;
constexpr uint8_t kArchGremlin     = 12u;
constexpr uint8_t kArchPointman    = 15u;
constexpr uint8_t kArchFemboy      = 19u;

enum JumpKind : uint8_t {
    JUMP_NONE        = 0u,
    JUMP_HURDLE      = 1u,  // Upstream 32-72 u from st.take (48-88 u before barrier) LINK_MANTLE hurdle (dz <= +38 u)
    JUMP_BEND        = 2u,  // Corridor-bend shortcut
    JUMP_RAIL_DROP   = 3u,  // Sparse waist-rail vault-drop (-96 <= dz < -18 u)
    JUMP_COMBAT_PEEK = 4u,  // 0-trace aggressive sprint-jump -> mid-air ADS corner peek
    JUMP_COMBAT_BAIL = 5u,  // Under-fire rail bailout
};

enum RejectReason : uint8_t {
    REJ_NONE                  = 0u,
    REJ_PRECOND_NOT_GROUNDED  = 1u,
    REJ_PRECOND_PREV_JUMP     = 2u,
    REJ_PRECOND_JUMP_CD       = 3u,
    REJ_PRECOND_STANCE        = 4u,
    REJ_PRECOND_NO_STAND_AREA = 5u,
    REJ_PRECOND_SLOPE         = 6u,
    REJ_ARCHETYPE_DISALLOWED  = 7u,
    REJ_COOLDOWN              = 8u,
    REJ_HEIGHT_EXCEEDED       = 9u,
    REJ_DROP_EXCEEDED         = 10u,
    REJ_INSIDE_MARGIN         = 11u,
    REJ_HURDLE_SETBACK        = 12u,
    REJ_RAIL_NO_BLOCKER       = 13u,
    REJ_KINEMATICS_UNREACHABLE = 14u,
    REJ_NET_TIME_SAVINGS      = 15u,
    REJ_TRIGGER_HURT          = 16u,
    REJ_VOID_DROP             = 17u,
    REJ_TRACE_BUDGET          = 18u,
    REJ_CHORD_BLOCKED         = 19u,
    REJ_PEEK_CONTEXT          = 20u,
};

struct JumpPrecondIn {
    int32_t  now_ms = 0;
    bool     on_ground = true;
    bool     prev_jump_held = false;    // prev cmd 0x400 != 0
    int32_t  last_jump_ms = -10000;     // ps+0x7c (pm_check_jump requires > 500 ms)
    uint32_t pm_flags = 0u;             // 0x1 prone, 0x2 crouch, 0x4 mantle, 0x8 ladder, 0x4000 sprint
    bool     standing_stance = true;    // ps+0x164 == standing
    bool     area_no_stand = false;     // !kAreaNoStand
    float    area_slope = 0.0f;         // area floor slope (<= 0.25)
    float    ground_normal_z = 1.0f;    // live ground_normal.z (>= 0.96)
};

struct FourChordArc {
    bool  valid = false;
    float t_flight = 0.0f;
    float t_apex = 0.0f;
    float v_horiz = 0.0f;
    Vec3f v0{};
    Vec3f knots[5]{};  // 4 chords: [0->1], [1->2(t_apex)], [2->3], [3->4(t_flight)]
};

struct JumpQueryCallbacks {
    // 0x50cf40 mask 0x2810011 standing capsule (r=15, H=70) sweep; returns true iff completely clear.
    bool (*capsule_trace_clear)(const Vec3f& a, const Vec3f& b, void* user) = nullptr;
    // O(1) .bna navmesh floor check (0 traces!).
    bool (*is_point_walkable)(const Vec3f& pt, void* user) = nullptr;
    // Optional downward floor probe from pt down max_drop_u; sets out_floor_z and returns true if solid hit.
    bool (*probe_floor_z)(const Vec3f& pt, float max_drop_u, float& out_floor_z, void* user) = nullptr;
    void* user = nullptr;
};

struct CombatPeekIn {
    JumpPrecondIn pre{};
    uint8_t       archetype_id = 0u;
    Vec3f         origin{};
    Vec3f         landing{};
    float         horiz_speed_ups = 0.0f;
    float         min_horiz_speed_ups = 180.0f;  // caller scales to max(145, 0.85 * max_walk_speed)
    float         corner_dist_u = 0.0f;       // distance to corridor corner ahead ([24..96] u)
    float         corner_past_u = 24.0f;      // Stage B fix: signed clearance of landing past corner_pt along approach
    float         v_along_land_ups = -1.0f;   // Stage B fix: actual velocity component along origin->landing (<0 = use horiz_speed_ups)
    float         threat_prob = 0.0f;         // Belief threat probability at corner (>= 0.20)
    bool          enemy_recently_seen = false;
    bool          landing_walkable = false;   // verified navmesh polygon at landing
    float         landing_inside_by = 0.0f;   // >= 16 u
    float         bloodlust_01 = 0.0f;        // drives.bloodlust [0..1] boosts peek tempo
    bool          is_scoped_sniper = false;
    bool          is_launcher = false;
    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool                          style_enabled = false;
    botstyle::FightLegsStyleSlice style{};
    float                         habits_0_100 = 50.0f;
    // Combat Movement Tuning Rev 4 Section 3.3B (default 2 = normal).
    uint8_t                       jumpshot_use_level = 2u;
};

struct TraversalJumpIn {
    JumpPrecondIn pre{};
    JumpKind      kind = JUMP_BEND;
    Vec3f         takeoff{};
    Vec3f         land{};
    float         max_horiz_speed = 285.0f;   // sprint 285 u/s or walk 190 u/s
    float         walk_detour_u = 0.0f;       // alternative on-mesh walk distance (for net time savings)
    float         walk_speed_ups = 190.0f;
    float         landing_inside_by = 0.0f;   // >= 16 u
    float         barrier_dist_u = 0.0f;      // JUMP_HURDLE: distance from takeoff to LINK_MANTLE st.take (32..72 u)
    float         rail_blocker_height_u = 0.0f;  // JUMP_RAIL_DROP: height of rail blocker (> 18 u)
    bool          bypass_time_savings = false;   // true for under-fire bailouts or explicit mantle hurdles
};

struct JumpDecision {
    bool         accepted = false;
    JumpKind     kind = JUMP_NONE;
    RejectReason reject = REJ_NONE;
    Vec3f        takeoff{};
    Vec3f        land{};
    float        launch_yaw_deg = 0.0f;
    bool         want_sprint = true;
    bool         want_midair_ads = false;
    uint32_t     traces_used = 0u;
    FourChordArc arc{};
};

struct JumpStats {
    uint64_t eval_peek = 0;
    uint64_t accept_peek = 0;
    uint64_t eval_hurdle = 0;
    uint64_t accept_hurdle = 0;
    uint64_t eval_bend = 0;
    uint64_t accept_bend = 0;
    uint64_t eval_rail = 0;
    uint64_t accept_rail = 0;
    uint64_t rej_trigger_hurt = 0;
    uint64_t rej_void_drop = 0;
    uint64_t rej_slope = 0;
    uint64_t rej_trace_budget = 0;
    uint64_t traces_issued = 0;
    uint64_t rej_chord[4]{};
    uint64_t rej_time_save = 0;
    uint64_t rej_kinematic = 0;
    uint64_t rej_cd = 0;
    uint64_t rej_inside = 0;
    uint64_t rej_setback = 0;
    uint64_t rej_rail_blk = 0;
    uint64_t rej_peek_arch = 0;
    uint64_t rej_peek_ctx = 0;
};

namespace detail {

inline float dist2d(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    return std::sqrt(dx * dx + dy * dy);
}

inline float yaw_deg_of(float dx, float dy) noexcept {
    return fastmove::angle_clamp_180(std::atan2(dy, dx) * fastmove::kRad2Deg);
}

inline botnav::btz::Vec3f to_btz_v3(const Vec3f& v) noexcept {
    return botnav::btz::Vec3f{v.x, v.y, v.z};
}

inline uint32_t xorshift32(uint32_t& s) noexcept {
    uint32_t x = (s != 0u) ? s : 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s = x;
    return x;
}

inline float rand01(uint32_t& s) noexcept {
    return static_cast<float>(xorshift32(s) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

}  // namespace detail

// 6 jumpshot-hungry archetypes (Sweat, Femboy, Rusher, Streamer, Quickscoper, Gremlin):
// receive 0.80x corner jump-peek cooldown tempo boost (Section 3.3B).
inline bool is_jumpshot_hungry_archetype(uint8_t archetype_id) noexcept {
    return archetype_id == kArchSweat ||
           archetype_id == kArchFemboy ||
           archetype_id == kArchRusher ||
           archetype_id == kArchStreamer ||
           archetype_id == kArchQuickscoper ||
           archetype_id == kArchGremlin;
}

// Strict archetype whitelist for 0-trace combat sprint-jump -> mid-air ADS corner peeks:
// aggressive roles only (sweat, rusher, quickscoper, streamer, pointman, femboy); 0% camper/sniper/bot!
inline bool is_combat_jump_peek_archetype(uint8_t archetype_id) noexcept {
#ifdef IMPROMPTU_MUTANT_CAMPER_JUMP_PEEKS
    // Negative mutant: allows camper/sniper/bot to jump-peek corners!
    (void)archetype_id;
    return true;
#else
    return archetype_id == kArchRusher ||
           archetype_id == kArchQuickscoper ||
           archetype_id == kArchRambo ||
           archetype_id == kArchSweat ||
           archetype_id == kArchLoudmouth ||
           archetype_id == kArchStreamer ||
           archetype_id == kArchGremlin ||
           archetype_id == kArchPointman ||
           archetype_id == kArchFemboy;
#endif
}

// Pure-math DB3 precondition gate (pm_check_jump 0x4168d0 + Stage 0a slope <= 0.25 guard).
inline RejectReason check_jump_preconditions(const JumpPrecondIn& pre) noexcept {
    if (!pre.on_ground) return REJ_PRECOND_NOT_GROUNDED;
    if (pre.prev_jump_held) return REJ_PRECOND_PREV_JUMP;
    if ((pre.now_ms - pre.last_jump_ms) <= kJumpPrecondCooldownMs) return REJ_PRECOND_JUMP_CD;
    if (!pre.standing_stance || (pre.pm_flags & (0x1u | 0x2u | 0x4u | 0x8u)) != 0u) return REJ_PRECOND_STANCE;
    if (pre.area_no_stand) return REJ_PRECOND_NO_STAND_AREA;
#ifndef IMPROMPTU_MUTANT_SKIP_SLOPE_GUARD
    if (pre.area_slope > kMaxSlope || pre.ground_normal_z < kMinGroundNormalZ) return REJ_PRECOND_SLOPE;
#endif
    return REJ_NONE;
}

// Pure-math 4-chord g_eff = 680 kinematic solver with knot #2 pinned at t_apex (Stage 0a 663/665).
inline FourChordArc solve_four_chord_arc(const Vec3f& takeoff, const Vec3f& land,
                                         float max_horiz_speed) noexcept {
    FourChordArc arc{};
    if (!(max_horiz_speed > 1.0f)) return arc;
    const float dx = land.x - takeoff.x;
    const float dy = land.y - takeoff.y;
    const float dz = land.z - takeoff.z;
    const float d2 = std::sqrt(dx * dx + dy * dy);
    if (d2 < 1.0f) return arc;

    // Solve takeoff.z + kVz0 * t - 0.5 * kGravityEff * t^2 = land.z (descending root)
    const float disc = kVz0 * kVz0 - 2.0f * kGravityEff * dz;
    if (disc < 0.0f) return arc;
    const float t_flight = (kVz0 + std::sqrt(disc)) / kGravityEff;
    if (!(t_flight > 0.05f)) return arc;

    const float v_horiz = d2 / t_flight;
    if (v_horiz > max_horiz_speed) return arc;

    const float vx = dx / t_flight;
    const float vy = dy / t_flight;
    const float t_apex = (kTApex < t_flight) ? kTApex : (0.5f * t_flight);
    const float ts[5] = {
        0.0f,
        0.5f * t_apex,
        t_apex,
        0.5f * (t_apex + t_flight),
        t_flight,
    };

    arc.valid = true;
    arc.t_flight = t_flight;
    arc.t_apex = t_apex;
    arc.v_horiz = v_horiz;
    arc.v0 = Vec3f{vx, vy, kVz0};
    arc.knots[0] = takeoff;
    for (int i = 1; i < 4; ++i) {
        const float t = ts[i];
        arc.knots[i] = Vec3f{
            takeoff.x + vx * t,
            takeoff.y + vy * t,
            takeoff.z + kVz0 * t - 0.5f * kGravityEff * t * t,
        };
    }
    arc.knots[4] = land;
    return arc;
}

// IW5 pm_jump_landing_cut (0x4161e0 / 0x416270) net landing-slowdown time penalty (seconds):
//   dz >= +18 u: 0.5x speed for 1200 ms -> 0.60 s equivalent lost travel time
//   else:        0.65x speed for 1800 ms -> 0.63 s equivalent lost travel time
inline float iw5_landing_slowdown_penalty_s(float dz) noexcept {
    return (dz >= 18.0f) ? 0.60f : 0.63f;
}

class ImpromptuJumpEvaluator {
public:
    ImpromptuJumpEvaluator() { on_map_init(1337u); }

    void on_map_init(uint32_t seed = 1337u) noexcept {
        for (uint32_t i = 0; i < kMaxSlots; ++i) {
            slots_[i] = SlotState{};
            slots_[i].rng = seed ^ ((i + 1u) * 2654435761u);
        }
        frame_traces_used_ = 0u;
        frame_trace_cap_ = kDefaultMaxTracesPerFrame;
        stats_ = JumpStats{};
    }

    void on_player_spawn(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        s.next_shortcut_ms = 0;
        s.next_combat_peek_ms = 0;
    }

    void begin_frame(uint32_t max_traces_per_frame = kDefaultMaxTracesPerFrame) noexcept {
        frame_traces_used_ = 0u;
        frame_trace_cap_ = max_traces_per_frame;
    }

    uint32_t frame_traces_used() const noexcept { return frame_traces_used_; }
    const JumpStats& stats() const noexcept { return stats_; }

    // ---- 1. 0-Trace Aggressive Sprint-Jump -> Mid-Air ADS Corner Peek ("cameraing") ----
    JumpDecision evaluate_combat_corner_peek(int bot_ent, const CombatPeekIn& in,
                                             const botnav::btz::BtzGraph* btz) noexcept {
        JumpDecision out{};
        out.kind = JUMP_COMBAT_PEEK;
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) {
            out.reject = REJ_PEEK_CONTEXT;
            return out;
        }
        ++stats_.eval_peek;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];

        if (!is_combat_jump_peek_archetype(in.archetype_id)) {
            ++stats_.rej_peek_arch;
            out.reject = REJ_ARCHETYPE_DISALLOWED;
            return out;
        }
        if (in.style_enabled) {
            // Central Archetype Style v2.0 + Unc calm_feet + heavy weapon (LMG/Shield) jump-peek veto.
#ifndef IMPROMPTU_MUTANT_UNC_JUMP_PEEKS
            if (in.style.jumpshot_chance <= 0.0f ||
                in.style.effective_posture == botstyle::POSTURE_PLANTED_TURRET ||
                in.style.effective_posture == botstyle::POSTURE_CLUMSY_STATUE) {
                ++stats_.rej_peek_arch;
                out.reject = REJ_ARCHETYPE_DISALLOWED;
                return out;
            }
#endif
            // Difficulty v3.2 curve3: Rookies (habits < 25) do not camera jump-peek corners!
#ifndef IMPROMPTU_MUTANT_ROOKIE_JUMP_PEEKS
            if (in.habits_0_100 < 25.0f) {
                ++stats_.rej_peek_ctx;
                out.reject = REJ_PEEK_CONTEXT;
                return out;
            }
#endif
        }
        if (in.jumpshot_use_level == 0u) {
            ++stats_.rej_peek_ctx;
            out.reject = REJ_PEEK_CONTEXT;
            return out;
        }
        if (in.is_scoped_sniper || in.is_launcher) {
            ++stats_.rej_peek_ctx;
            out.reject = REJ_PEEK_CONTEXT;
            return out;
        }
        const RejectReason pre_rej = check_jump_preconditions(in.pre);
        if (pre_rej != REJ_NONE) {
            if (pre_rej == REJ_PRECOND_SLOPE) ++stats_.rej_slope;
            out.reject = pre_rej;
            return out;
        }
        if (in.pre.now_ms < s.next_combat_peek_ms) {
            ++stats_.rej_cd;
            out.reject = REJ_COOLDOWN;
            return out;
        }
        // Require real hot-corner context (NEVER open-courtyard RNG hop!)
        // Rev 4 Section 3.3B: sync threat gate with botnav_body_step.inl (0.14 at high, 0.20 at normal/low).
#ifdef IMPROMPTU_MUTANT_HIGH_THREAT_GATE_STAYS_020
        const float min_threat_prob = 0.20f;
#else
        const float min_threat_prob = (in.jumpshot_use_level >= 3u) ? 0.14f : 0.20f;
#endif
        const bool hot_corner = (in.threat_prob >= min_threat_prob) || in.enemy_recently_seen;
        if (!hot_corner || in.corner_dist_u < 24.0f || in.corner_dist_u > 96.0f ||
            in.horiz_speed_ups < in.min_horiz_speed_ups) {
            ++stats_.rej_peek_ctx;
            out.reject = REJ_PEEK_CONTEXT;
            return out;
        }
        const float dz = in.landing.z - in.origin.z;
        const float min_inside = (std::fabs(dz) <= 12.0f) ? kMinCombatPeekFlatInsideByU : kMinInsideByU;
        if (!in.landing_walkable || in.landing_inside_by < min_inside) {
            ++stats_.rej_inside;
            out.reject = REJ_INSIDE_MARGIN;
            return out;
        }
        if (dz > kMaxHurdleDz) {
            out.reject = REJ_HEIGHT_EXCEEDED;
            return out;
        }
        if (in.origin.z - in.landing.z > kMaxDropDz) {
            out.reject = REJ_DROP_EXCEEDED;
            return out;
        }

        const float eff_launch_v = (in.v_along_land_ups >= 0.0f) ? in.v_along_land_ups : in.horiz_speed_ups;
#ifndef IMPROMPTU_MUTANT_ALLOW_SHORT_CORNER_LAND
        // Stage B fix (peek_short_land == 0): landing must clear >= 24 u past corner_pt along approach plane,
        // AND actual launch velocity toward landing must carry >= 16 u past corner_dist_u in 0.68 s of airtime!
        if (in.corner_past_u < 24.0f || eff_launch_v * 0.68f < (in.corner_dist_u + 16.0f)) {
            ++stats_.rej_kinematic;
            out.reject = REJ_KINEMATICS_UNREACHABLE;
            return out;
        }
#endif
#ifdef IMPROMPTU_MUTANT_FIXED_295_ARC
        const float max_arc_v = 295.0f;
#else
        const float max_arc_v = (std::min)(295.0f, eff_launch_v + 15.0f);
#endif
        const FourChordArc arc = solve_four_chord_arc(in.origin, in.landing, max_arc_v);
        if (!arc.valid) {
            ++stats_.rej_kinematic;
            out.reject = REJ_KINEMATICS_UNREACHABLE;
            return out;
        }

#ifndef IMPROMPTU_MUTANT_SKIP_TRIGGER_HURT
        if (btz && btz->loaded() && btz->has_hazard_aabbs()) {
            for (int i = 0; i < 4; ++i) {
                if (btz->segment_hits_hazard(detail::to_btz_v3(arc.knots[i]),
                                             detail::to_btz_v3(arc.knots[i + 1]),
                                             kCapsuleRadius, kCapsuleHeight)) {
                    ++stats_.rej_trigger_hurt;
                    out.reject = REJ_TRIGGER_HURT;
                    return out;
                }
            }
        }
#else
        (void)btz;
#endif

        // Stamp 4-8 s cooldown: hungry 6 get 0.80x base cd, menu level scales (1.45x / 1.00x / 0.65x),
        // Difficulty v3.2 habits curve3, bloodlust 0.70x, clamped >= 2000 ms (Section 3.3B).
        const float r = detail::rand01(s.rng);
        float cd_ms = static_cast<float>(kCombatPeekCdMinMs) +
                      r * static_cast<float>(kCombatPeekCdMaxMs - kCombatPeekCdMinMs);
#ifndef IMPROMPTU_MUTANT_HUNGRY_NO_080_CD
        if (is_jumpshot_hungry_archetype(in.archetype_id)) {
            cd_ms *= 0.80f;
        }
#endif
        if (in.jumpshot_use_level == 1u) {
            cd_ms *= 1.45f;
        } else if (in.jumpshot_use_level >= 3u) {
            cd_ms *= 0.65f;
        }
        if (in.style_enabled) {
            cd_ms *= botskill::curve3(in.habits_0_100, 1.45f, 1.00f, 0.78f);
        }
        if (in.bloodlust_01 >= 0.35f) {
            cd_ms *= 0.70f;
        }
        if (cd_ms < 2000.0f) cd_ms = 2000.0f;
        s.next_combat_peek_ms = in.pre.now_ms + static_cast<int32_t>(cd_ms + 0.5f);

        out.accepted = true;
        out.reject = REJ_NONE;
        out.takeoff = in.origin;
        out.land = in.landing;
        out.launch_yaw_deg = detail::yaw_deg_of(in.landing.x - in.origin.x, in.landing.y - in.origin.y);
        out.want_sprint = true;
        out.want_midair_ads = true;
        out.traces_used = 0u;  // Strictly 0-trace!
        out.arc = arc;
        ++stats_.accept_peek;
        return out;
    }

    // ---- 2. Traversal Jump Evaluator (Upstream Hurdle / Corridor Bend / Waist-Rail Vault-Drop / Bail) ----
    JumpDecision evaluate_traversal_jump(int bot_ent, const TraversalJumpIn& in,
                                         const botnav::btz::BtzGraph* btz,
                                         const JumpQueryCallbacks& cb) noexcept {
        JumpDecision out{};
        out.kind = in.kind;
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) {
            out.reject = REJ_KINEMATICS_UNREACHABLE;
            return out;
        }
        if (in.kind == JUMP_HURDLE) ++stats_.eval_hurdle;
        else if (in.kind == JUMP_BEND) ++stats_.eval_bend;
        else if (in.kind == JUMP_RAIL_DROP || in.kind == JUMP_COMBAT_BAIL) ++stats_.eval_rail;

        auto& s = slots_[static_cast<std::size_t>(bot_ent)];

        // 1) Engine preconditions + slope <= 0.25 guard
        const RejectReason pre_rej = check_jump_preconditions(in.pre);
        if (pre_rej != REJ_NONE) {
            if (pre_rej == REJ_PRECOND_SLOPE) ++stats_.rej_slope;
            out.reject = pre_rej;
            return out;
        }

        // 2) Anti-pogo 2.5 s shortcut cooldown (under-fire bailout bypasses shortcut CD)
        if (in.kind != JUMP_COMBAT_BAIL && in.pre.now_ms < s.next_shortcut_ms) {
            ++stats_.rej_cd;
            out.reject = REJ_COOLDOWN;
            return out;
        }

        // 3) Interior landing margin >= 16 u
        if (in.landing_inside_by < kMinInsideByU) {
            ++stats_.rej_inside;
            out.reject = REJ_INSIDE_MARGIN;
            return out;
        }

        // 4) Hard vertical caps: dz <= +38 u (hurdle/bend) and drop <= 96 u (0 fall damage)
        const float dz = in.land.z - in.takeoff.z;
#ifdef IMPROMPTU_MUTANT_ALLOW_DZ_45
        constexpr float kHurdleCap = 46.0f;
#else
        constexpr float kHurdleCap = kMaxHurdleDz;
#endif
        if (dz > kHurdleCap) {
            out.reject = REJ_HEIGHT_EXCEEDED;
            return out;
        }
#ifdef IMPROMPTU_MUTANT_ALLOW_DROP_120
        constexpr float kDropCap = 124.0f;
#else
        constexpr float kDropCap = kMaxDropDz;
#endif
        if ((in.takeoff.z - in.land.z) > kDropCap) {
            out.reject = REJ_DROP_EXCEEDED;
            return out;
        }

        // 5) Category-specific geometry gates
        if (in.kind == JUMP_HURDLE) {
            if (in.barrier_dist_u < kHurdleMinSetbackU || in.barrier_dist_u > kHurdleMaxSetbackU) {
                ++stats_.rej_setback;
                out.reject = REJ_HURDLE_SETBACK;
                return out;
            }
        } else if (in.kind == JUMP_RAIL_DROP) {
            // Waist-rail vault-drops require -96 <= dz < -18 u AND a real > 18 u rail blocker!
            if (!(dz < -kRailDropMinDz) || in.rail_blocker_height_u <= kRailMinBlockerHeightU) {
                ++stats_.rej_rail_blk;
                out.reject = REJ_RAIL_NO_BLOCKER;
                return out;
            }
        }

        // 6) Exact 4-chord g_eff = 680 kinematics (t_apex-pinned)
        const FourChordArc arc = solve_four_chord_arc(in.takeoff, in.land, in.max_horiz_speed);
        if (!arc.valid) {
            ++stats_.rej_kinematic;
            out.reject = REJ_KINEMATICS_UNREACHABLE;
            return out;
        }

        // 7) Net time-savings gate pricing IW5 landing slowdown (0x4161e0)
        if (!in.bypass_time_savings && in.kind != JUMP_HURDLE && in.kind != JUMP_COMBAT_BAIL &&
            in.walk_detour_u > 0.0f && in.walk_speed_ups > 1.0f) {
            const float t_walk = in.walk_detour_u / in.walk_speed_ups;
            const float t_jump_eff = arc.t_flight + iw5_landing_slowdown_penalty_s(dz);
            if (t_jump_eff >= t_walk - 0.15f) {
                ++stats_.rej_time_save;
                out.reject = REJ_NET_TIME_SAVINGS;
                return out;
            }
        }

        // 8) O(1) (~50 ns) .btz Section 8 trigger_hurt AABB & unbridged void rejection (BEFORE any trace!)
#ifndef IMPROMPTU_MUTANT_SKIP_TRIGGER_HURT
        const bool has_haz = (btz != nullptr && btz->loaded() && btz->has_hazard_aabbs());
        if (has_haz) {
            for (int i = 0; i < 4; ++i) {
                if (btz->segment_hits_hazard(detail::to_btz_v3(arc.knots[i]),
                                             detail::to_btz_v3(arc.knots[i + 1]),
                                             kCapsuleRadius, kCapsuleHeight)) {
                    ++stats_.rej_trigger_hurt;
                    out.reject = REJ_TRIGGER_HURT;
                    return out;
                }
            }
        }
        // Check unbridged void under arc apex (closes Highrise Area 593->597 flat crossing into ?9!)
        const Vec3f mid = arc.knots[2];
        const float d2 = detail::dist2d(in.takeoff, in.land);
        const bool mid_unwalkable = (cb.is_point_walkable != nullptr) && !cb.is_point_walkable(mid, cb.user);
        if (mid_unwalkable) {
            if (cb.probe_floor_z != nullptr) {
                float floor_z = mid.z - kVoidProbeDepthU;
                const bool hit_floor = cb.probe_floor_z(mid, kVoidProbeDepthU, floor_z, cb.user);
                const float col_z = hit_floor ? floor_z : (mid.z - kVoidProbeDepthU);
                if (has_haz && btz->column_hits_hazard(detail::to_btz_v3(mid), col_z, kCapsuleRadius, kCapsuleHeight)) {
                    ++stats_.rej_trigger_hurt;
                    out.reject = REJ_TRIGGER_HURT;
                    return out;
                }
                if (!hit_floor || (in.takeoff.z - floor_z) > kMaxVoidDropU) {
                    ++stats_.rej_void_drop;
                    out.reject = REJ_VOID_DROP;
                    return out;
                }
            } else if (d2 > kThinBarrierSpanU && in.kind != JUMP_HURDLE) {
                // 0-trace O(1) void guard for wide unwalkable crossings (e.g. Highrise 593->597, d2=198.2 u)
                if (has_haz && btz->column_hits_hazard(detail::to_btz_v3(mid), mid.z - kVoidProbeDepthU,
                                                       kCapsuleRadius, kCapsuleHeight)) {
                    ++stats_.rej_trigger_hurt;
                    out.reject = REJ_TRIGGER_HURT;
                    return out;
                }
            }
        }
#else
        (void)btz;
#endif

        // 9) 4-chord capsule sweep (0x50cf40, mask 0x2810011) respecting global <= 12 traces/frame cap
        if (cb.capsule_trace_clear != nullptr) {
            if (frame_traces_used_ + 4u > frame_trace_cap_) {
                ++stats_.rej_trace_budget;
                out.reject = REJ_TRACE_BUDGET;
                return out;
            }
            for (int i = 0; i < 4; ++i) {
                ++frame_traces_used_;
                ++out.traces_used;
                ++stats_.traces_issued;
                Vec3f a = arc.knots[i];
                Vec3f b = arc.knots[i + 1];
#ifndef IMPROMPTU_MUTANT_CHORD3_FLOOR_GRAZE
                if (i == 0) a.z += kChord0TakeoffPadZ;
                if (i == 3) b.z += kChord3LandingPadZ;
#endif
                if (!cb.capsule_trace_clear(a, b, cb.user)) {
                    ++stats_.rej_chord[static_cast<std::size_t>(i)];
                    out.reject = REJ_CHORD_BLOCKED;
                    return out;
                }
            }
        }

        // Accepted! Stamp anti-pogo cooldown & return executable jump plan
        s.next_shortcut_ms = in.pre.now_ms + kShortcutCooldownMs;
        out.accepted = true;
        out.reject = REJ_NONE;
        out.takeoff = in.takeoff;
        out.land = in.land;
        out.launch_yaw_deg = detail::yaw_deg_of(in.land.x - in.takeoff.x, in.land.y - in.takeoff.y);
        out.want_sprint = (arc.v_horiz > 185.0f);
        out.want_midair_ads = (in.kind == JUMP_COMBAT_BAIL);
        out.arc = arc;

        if (in.kind == JUMP_HURDLE) ++stats_.accept_hurdle;
        else if (in.kind == JUMP_BEND) ++stats_.accept_bend;
        else if (in.kind == JUMP_RAIL_DROP || in.kind == JUMP_COMBAT_BAIL) ++stats_.accept_rail;
        return out;
    }

    bool combat_peek_ready(int bot_ent, int32_t now_ms) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return false;
        return now_ms >= slots_[static_cast<std::size_t>(bot_ent)].next_combat_peek_ms;
    }

private:
    struct SlotState {
        int32_t  next_shortcut_ms = 0;
        int32_t  next_combat_peek_ms = 0;
        uint32_t rng = 1u;
    };

    std::array<SlotState, kMaxSlots> slots_{};
    uint32_t  frame_traces_used_ = 0u;
    uint32_t  frame_trace_cap_ = kDefaultMaxTracesPerFrame;
    JumpStats stats_{};
};

}  // namespace botjump
