#pragma once
// botnav_gaze_arbiter.hpp -- Two-Stage Single Gaze Arbiter (Behavior Seam Arbiters WS3.2).
//
// Shared 1:1 between MW3 (botnav_body_step.inl) and WaW (games/t4/t4_body_glue.inl).
// Pure, engine-free C++20, zero heap allocations, pure LF, MSVC /W4 /WX.
//
// Replaces the double botattn::select_focus() call, 14+ scattered in.look_mode/in.look_pt
// mutations, and the end-of-pipe 1,400 ms step_rear_glance_cap() eraser with:
//   - Stage 1: check_higher_gaze_claimed() (64p ray & cooldown short-circuit for PushClear,
//              RoomCheck, HorizonScan) + select_gaze_pre() BEFORE TradeGap / Corridor / AmbushProne.
//   - Stage 2: finalize_gaze() ONCE after Corridor / ReloadCover / AmbushProne / Tbag / WaW Satchel
//              and BEFORE BodyPlanner::plan_bot(), outputting look_mode, look_pt, lost_hold_ms,
//              gaze_urgent_break, want_check_six_slow, ear_held_corner, and final AttentionFocus.

#include "hal/game_traits.hpp"
#include "botnav_attention.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace botgaze {

// Compile-time slot capacity from HAL (18 on IW5, 64 on T4).
constexpr std::size_t kMaxSlots = static_cast<std::size_t>(botnav::hal::GameTraits::kMaxClients);

// Canonical 20-slot GazeSource priority table (1:1 enum alignment with botbox::GazeSrc!).
enum class GazeSource : std::uint8_t {
    kNone               = 0u,
    kScriptHard         = 1u,   // #0  look_mode == 2 (GSC HANDS / bomb / streak)
    kMantleCorridor     = 2u,   // #1  mantle_look_active (physical mantle alignment)
    kProneAlign         = 3u,   // #2  align_before_prone / hold_align_yaw
    kSatchelLowerHull   = 4u,   // #2b WaW anti-tank Phase-4 lower-hull aim
    kP0DamageTurn       = 5u,   // #3  blurred incoming damage (<1.6 s)
    kP1FreshAudioOrWhiz = 6u,   // #4  whiz, close gunfire, ally-hit, close steps, audio-refreshed kVanished
    kLostSightEdge      = 7u,   // #5  own-eyes 400 ms..TTL edge
    kReloadCoverThreat  = 8u,   // #6  peeking threat while reloading (<=1200 ms)
    kUnderFireCoverPeek = 9u,   // #6b peeking threat while ducking/settling behind cover under fire
    kP2VantageSill      = 10u,  // #7  arrived .btc1 vantage
    kP3TacticalHold     = 11u,  // #8  arrived hold / off-angle / prone hold
    kP4PushClear        = 12u,  // #9  corner slice / doorway / unrefreshed vanished edge
    kP5bObjSectorBreak  = 13u,  // #10 arrived obj sector scan breaking stale >2.5 s P5
    kP5BeliefOrQuiet    = 14u,  // #11 belief_preaim >= 0.22 or quiet_approach
    kP5bObjSector       = 15u,  // #12 arrived objective sector scan
    kRoomCheck          = 16u,  // #13 passing doorway glance
    kTbag               = 17u,  // #14 point-blank teabag
    kP6BrainTransit     = 18u,  // #15 non-hold Brain look_pt
    kP7HorizonScan      = 19u,  // #16 open-ground overlook glance
    kCorridorAuto       = 20u,  // #17 fallback to corridor_look_pt -> kLookModeAuto
    kCount              = 21u,
};

// Tuning constants (Behavior Seam Arbiters Section 5.2).
constexpr float        kRearCos95Deg          = -0.08715574f;  // cos(95 deg)
constexpr std::int32_t kHighUrgRearCapMs      = 650;           // Max continuous rear-walk for non-whiz #4 audio
constexpr std::int32_t kDirectFireRearCapMs   = 1100;          // Max continuous rear-walk for #3 P0DamageTurn & #4 kWhiz
constexpr std::int32_t kRetreatRearCapMs      = 1200;          // Max non-visible rear-look in INTENT_COVER_RETREAT
constexpr std::int32_t kLostTransitMaxMs      = 900;           // Rear lost-sight filter age threshold
constexpr float        kLostTransitMaxDistU   = 400.0f;        // Rear lost-sight filter distance threshold
constexpr std::int32_t kLostArrivedYieldMs    = 2500;          // Arrived vantage/hold/obj yield threshold for #5
constexpr std::int32_t kReloadCoverMaxMs      = 1200;          // #6 reload-cover threat hold cap
constexpr std::int32_t kFreshAudioMaxAgeMs    = 1500;          // Fresh close audio window
constexpr float        kFreshAudioMaxDistU    = 450.0f;        // Fresh close audio distance
constexpr float        kCloseFootstepTurnRel  = 200.0f;        // Base loud close footstep rel (scaled by 0.80x..1.25x)
constexpr std::int32_t kStaleLostPreemptMs    = 800;           // Footsteps preempt lost_sight only when stale (>800 ms)
constexpr std::int32_t kMedGlanceMinMs        = 450;           // Medium-urgency glance duration [450..600] ms
constexpr std::int32_t kMedGlanceSpanMs       = 151;
constexpr std::int32_t kMedGlanceCdMinMs      = 2500;          // Medium-urgency glance cooldown [2500..3000] ms
constexpr std::int32_t kMedGlanceCdSpanMs     = 501;
constexpr std::int32_t kLostHoldOverrideMs    = 400;           // Matches botlost::kHoldMs
constexpr float        kUrgentBreakSpeedU     = 35.0f;         // Speed threshold for >30 deg source-switch break
constexpr float        kUrgentBreakAngleDeg   = 30.0f;
constexpr float        kRadToDeg              = 57.29577951308232f;

// Dynamic Mid-Range Audio, Viability-Gated Hold Glances & Lost-Sight Split
constexpr std::uint8_t kResolveBlocked           = 0u;
constexpr std::uint8_t kResolveDirect            = 1u;
constexpr std::uint8_t kResolveCoverEdge         = 2u;
constexpr std::uint8_t kResolveDoorway           = 3u;
constexpr float        kMidRangeMaxDistU         = 720.0f;  // ~18.3 m raw source distance
constexpr std::int32_t kMidRangeMaxAgeMs         = 1500;    // fresh mid-range cues only
constexpr std::int32_t kLostStaleMidrangeMs      = 1000;    // stale Lost-Sight mid-range preempt threshold
constexpr std::int32_t kHoldColdAnchorMs         = 3500;    // Anchor/Marksman/Heavy/Sniper/LMG cold threshold
constexpr std::int32_t kHoldColdDefaultMs        = 3000;    // Balanced / generic Trader gunfire cold threshold
constexpr std::int32_t kHoldColdTraderAllyHitMs  = 1800;    // Aggressive Trader viable ally-hit cold threshold
constexpr float        kHoldAnchorFlankDeg       = 60.0f;   // Adjacent-zone flank angle threshold for Anchors
constexpr float        kHoldGlanceProneClampDeg  = 50.0f;   // Prone torso-yaw clamp (safe margin inside +-85 deg)
constexpr float        kHoldGlanceKeepPreAdsDeg  = 30.0f;   // Preserve Pre-ADS on small turns <= 30 deg
constexpr std::int32_t kHoldGlanceMinMs          = 500;     // Standard hold glance [500..700] ms
constexpr std::int32_t kHoldGlanceSpanMs         = 201;
constexpr std::int32_t kHoldGlanceCdMinMs        = 4000;    // Standard hold glance cooldown [4000..5000] ms
constexpr std::int32_t kHoldGlanceCdSpanMs       = 1001;
constexpr std::int32_t kHoldDirectAllyMinMs      = 700;     // kDirect ally-hit hold glance [700..850] ms
constexpr std::int32_t kHoldDirectAllySpanMs     = 151;
constexpr std::int32_t kHoldDirectAllyCdMinMs    = 2500;    // kDirect ally-hit cooldown [2500..3000] ms
constexpr std::int32_t kHoldDirectAllyCdSpanMs   = 501;
constexpr std::int32_t kHoldGlanceAntiWhiplashMs = 1500;    // Monotonic global anti-whiplash guard
constexpr float        kHoldGlanceCdSectorDeg    = 45.0f;   // 2-slot directional cooldown cone

// Universal close-point sanitizer & moving Pre-ADS hysteresis (Human Gaze Plan Rev 2 §2.3 & §3.3)
constexpr float        kDegenerateSelfDistU      = 10.0f;   // Filter <10 u degenerate self-points in Stage 1 & 2
constexpr float        kDegenerateSelfMaxDzU     = 65.0f;   // Keep genuine overhead vertical threats (>65 u up/down)
constexpr float        kCloseSanitizeDistU       = 120.0f;  // Same-floor non-combat close point threshold
constexpr float        kCloseSanitizeMaxDzU      = 45.0f;   // Same-floor |dz| threshold (preserve stairs/balconies)
constexpr float        kCloseSanitizeProjDistU   = 240.0f;  // Projected look distance at eye.z
constexpr float        kMovingPreAdsEnterUps     = 55.0f;   // Hysteretic moving latch enter speed
constexpr float        kMovingPreAdsExitUps      = 30.0f;   // Hysteretic moving latch exit speed
constexpr float        kPreAdsCornersMaxDistU    = 350.0f;  // bots_pre_ads_move=1 close corner/audio cap
constexpr float        kPreAdsCornersMinBelief   = 0.55f;   // bots_pre_ads_move=1 high-threat doorway threshold
constexpr float        kPreAdsHighMaxDistU       = 650.0f;  // bots_pre_ads_move=3 cautious advance distance
constexpr float        kPreAdsHighMinBelief      = 0.30f;   // bots_pre_ads_move=3 cautious advance belief threshold

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float flat_dist(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    return std::sqrt(dx * dx + dy * dy);
}

inline float yaw_deg_to(const Vec3f& from, const Vec3f& to) noexcept {
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    if ((dx * dx + dy * dy) < 1e-4f) return 0.0f;
    return std::atan2(dy, dx) * kRadToDeg;
}

inline float angle_diff_deg(float a, float b) noexcept {
    float d = a - b;
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return std::fabs(d);
}

// Returns true when pt lies > 95 deg off travel direction (moving in transit).
inline bool is_rear_off_travel(const Vec3f& origin, const Vec3f& pt,
                               bool has_travel_dir, float travel_dx, float travel_dy) noexcept {
    if (!has_travel_dir) return false;
    const float dx = pt.x - origin.x;
    const float dy = pt.y - origin.y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < 1.0f) return false;
    const float dot = (dx * travel_dx + dy * travel_dy) / std::sqrt(d2);
    return dot < kRearCos95Deg;
}

inline std::int32_t p0_rear_cap_ms() noexcept {
#ifdef GAZE_MUTANT_NO_DIRECT_FIRE_1100MS_CAP
    return kHighUrgRearCapMs;
#else
    return kDirectFireRearCapMs;
#endif
}

inline std::int32_t p1_rear_cap_ms(bool is_whiz) noexcept {
#ifdef GAZE_MUTANT_NO_DIRECT_FIRE_1100MS_CAP
    (void)is_whiz;
    return kHighUrgRearCapMs;
#else
    return is_whiz ? kDirectFireRearCapMs : kHighUrgRearCapMs;
#endif
}

inline botattn::Priority priority_for_source(GazeSource src) noexcept {
    switch (src) {
        case GazeSource::kP0DamageTurn:       return botattn::Priority::kP0DamageTurn;
        case GazeSource::kP1FreshAudioOrWhiz: return botattn::Priority::kP1EarCue;
        case GazeSource::kLostSightEdge:      return botattn::Priority::kP1EarCue;
        case GazeSource::kReloadCoverThreat:  return botattn::Priority::kP2VantageSill;
        case GazeSource::kUnderFireCoverPeek: return botattn::Priority::kP2VantageSill;
        case GazeSource::kP2VantageSill:      return botattn::Priority::kP2VantageSill;
        case GazeSource::kP3TacticalHold:     return botattn::Priority::kP3TacticalHold;
        case GazeSource::kP4PushClear:        return botattn::Priority::kP4PushClearCorner;
        case GazeSource::kP5bObjSectorBreak:  return botattn::Priority::kP5bObjSectorScan;
        case GazeSource::kP5BeliefOrQuiet:    return botattn::Priority::kP5BeliefOrQuietPreaim;
        case GazeSource::kP5bObjSector:       return botattn::Priority::kP5bObjSectorScan;
        case GazeSource::kP6BrainTransit:     return botattn::Priority::kP6BrainTransitLook;
        case GazeSource::kP7HorizonScan:      return botattn::Priority::kP7HorizonScan;
        default:                              return botattn::Priority::kNone;
    }
}

inline botattn::FocusOut make_focus_out(GazeSource src, const Vec3f& pt, std::uint8_t mode,
                                        bool want_pre_ads, std::uint8_t readiness,
                                        bool ear_held_corner) noexcept {
    botattn::FocusOut af{};
    af.winner = priority_for_source(src);
    af.has_look = (src != GazeSource::kNone && src != GazeSource::kCorridorAuto);
    af.override_soft_look = (mode == 1u) && af.has_look;
    af.focus_pt = botattn::Vec3f{pt.x, pt.y, pt.z};
    af.pre_ads = want_pre_ads;
    af.ready_max_level = readiness;
    af.has_ready_focus = (readiness >= 1u) && af.has_look;
    af.held_corner = ear_held_corner || (want_pre_ads && (src == GazeSource::kP1FreshAudioOrWhiz ||
                                                          src == GazeSource::kP2VantageSill ||
                                                          src == GazeSource::kP3TacticalHold ||
                                                          src == GazeSource::kP4PushClear));
    return af;
}

// Single candidate proposal for a priority slot.
struct Proposal {
    bool         valid        = false;
    Vec3f        pt{};
    bool         want_pre_ads = false;
    std::uint8_t readiness    = 0u;
    std::uint8_t look_mode    = 1u;  // 0=auto, 1=soft, 2=hard
};

inline bool is_physical_gaze_source(GazeSource src) noexcept {
    return src == GazeSource::kNone ||
           src == GazeSource::kScriptHard ||
           src == GazeSource::kMantleCorridor ||
           src == GazeSource::kProneAlign ||
           src == GazeSource::kSatchelLowerHull ||
           src == GazeSource::kTbag;
}

inline bool is_degenerate_self_pt(const Vec3f& eye, const Vec3f& pt) noexcept {
    return (flat_dist(eye, pt) < kDegenerateSelfDistU) &&
           (std::fabs(pt.z - eye.z) <= kDegenerateSelfMaxDzU);
}

inline bool proposal_usable(const Proposal& p, const Vec3f& eye, bool allow_self = false) noexcept {
    if (!p.valid || !finite3(p.pt)) return false;
#ifdef GAZE_MUTANT_NO_CLOSE_SANITIZER
    (void)eye;
    (void)allow_self;
    return true;
#else
    if (!allow_self && is_degenerate_self_pt(eye, p.pt)) return false;
    return true;
#endif
}

// Sanitize same-floor <120 u (|dz| <= 45 u) Tier-4 non-combat look points out to 240 u at eye.z
// (physical alignment overlays #0/#1/#2/#2b/#14 are strictly exempt).
inline Vec3f sanitize_close_look_pt(GazeSource src, const Vec3f& eye, const Vec3f& pt,
                                    bool has_fwd, float fwd_x, float fwd_y) noexcept {
#ifdef GAZE_MUTANT_NO_CLOSE_SANITIZER
    (void)src;
    (void)eye;
    (void)has_fwd;
    (void)fwd_x;
    (void)fwd_y;
    return pt;
#else
    if (is_physical_gaze_source(src) || !finite3(eye) || !finite3(pt)) return pt;
    const float dx = pt.x - eye.x;
    const float dy = pt.y - eye.y;
    const float d2 = std::hypot(dx, dy);
    const float dz = pt.z - eye.z;
    if (d2 >= kCloseSanitizeDistU || std::fabs(dz) > kCloseSanitizeMaxDzU) return pt;
    if (d2 >= 1.0f) {
        const float inv = kCloseSanitizeProjDistU / d2;
        return Vec3f{eye.x + dx * inv, eye.y + dy * inv, eye.z};
    }
    if (has_fwd) {
        const float fl = std::hypot(fwd_x, fwd_y);
        if (fl > 0.01f && std::isfinite(fl)) {
            const float inv = kCloseSanitizeProjDistU / fl;
            return Vec3f{eye.x + fwd_x * inv, eye.y + fwd_y * inv, eye.z};
        }
    }
    return pt;
#endif
}

// Shared hysteretic moving latch for bots_pre_ads_move (enter >= 55 u/s, exit <= 30 u/s,
// forced false whenever arrived at a hold so stairs/doorframes never pump ADS).
inline void update_moving_preads_latch(bool& latched, float speed_2d, bool arrived_at_goal) noexcept {
    if (arrived_at_goal) {
        latched = false;
    } else if (latched) {
        if (speed_2d <= kMovingPreAdsExitUps) latched = false;
    } else {
        if (speed_2d >= kMovingPreAdsEnterUps) latched = true;
    }
}

// Unified bots_pre_ads_move (0=off, 1=corners, 2=normal [default], 3=high) gate for moving
// non-exempt sources (#4/#5/#9 non-careful/#11). Arrived holds (#7/#8/#10/#12) & PushClear careful
// walk are always exempt; mode 2 preserves legacy behavior 1:1.
inline bool apply_moving_preads_gate(GazeSource src, bool want_pre_ads, std::uint8_t mode,
                                     bool moving_latched, bool arrived_at_goal, bool sprinting,
                                     float cue_dist_u, float belief_prob,
                                     bool p4_careful_walk) noexcept {
#ifdef GAZE_MUTANT_PREADS_MOVE0_LEAKS_ARBITER
    (void)src;
    (void)mode;
    (void)moving_latched;
    (void)arrived_at_goal;
    (void)sprinting;
    (void)cue_dist_u;
    (void)belief_prob;
    (void)p4_careful_walk;
    return want_pre_ads;
#else
    if (mode == 2u || !moving_latched || arrived_at_goal) return want_pre_ads;
    const bool is_gated_src =
        (src == GazeSource::kP1FreshAudioOrWhiz) ||
        (src == GazeSource::kLostSightEdge) ||
        (src == GazeSource::kP4PushClear && !p4_careful_walk) ||
        (src == GazeSource::kP5BeliefOrQuiet);
    if (!is_gated_src) return want_pre_ads;
    if (mode == 0u) return false;
    if (mode == 1u) {
        if (!want_pre_ads) return false;
        const bool close_corner_or_audio = (cue_dist_u > 0.0f && cue_dist_u <= kPreAdsCornersMaxDistU);
        const bool high_threat_doorway = (src == GazeSource::kP5BeliefOrQuiet) &&
                                         (belief_prob >= kPreAdsCornersMinBelief);
        return close_corner_or_audio || high_threat_doorway;
    }
    // mode >= 3 (high): lower moving Pre-ADS thresholds when not sprinting
    if (!sprinting &&
        ((cue_dist_u > 0.0f && cue_dist_u <= kPreAdsHighMaxDistU) ||
         (src == GazeSource::kP5BeliefOrQuiet && belief_prob >= kPreAdsHighMinBelief))) {
        return true;
    }
    return want_pre_ads;
#endif
}

// Stage 1 input (collected BEFORE TradeGap / Corridor / AmbushProne).
struct PreIn {
    std::int32_t  now_ms               = 0;
    Vec3f         origin{};
    Vec3f         eye{};
    bool          has_eye              = false;
    bool          has_fwd_2d           = false;
    float         fwd_dir_x            = 1.0f;
    float         fwd_dir_y            = 0.0f;
    float         speed_2d             = 0.0f;
    bool          sprinting            = false;
    bool          moving_in_transit    = false;
    bool          arrived_at_goal      = false;
    bool          in_cover_retreat     = false;
    bool          has_travel_dir       = false;
    float         travel_dir_x         = 1.0f;
    float         travel_dir_y         = 0.0f;
    bool          off_suppress_look    = false;
    std::uint32_t focus_change_seq     = 0u;
    bool          recent_same_zone_cue = false;  // < 4 s same-zone gunfire/ally-death blocks #10 ObjSectorBreak
    std::uint8_t  pre_ads_move_mode    = 2u;     // bots_pre_ads_move: 0=off, 1=corners, 2=normal, 3=high
    float         p5_belief_prob       = 0.0f;   // Belief prob for moving Pre-ADS mode 1/3 gating
    bool          p4_careful_walk      = false;  // Close-corner PushClear careful walk exemption

    // Target / lost-sight context
    bool          has_target           = false;
    bool          target_visible       = false;
    std::int32_t  target_no_trace_ms   = 0;
    float         target_dist_u        = 0.0f;
    Vec3f         target_pos{};

    // #0 ScriptHard (look_mode == 2)
    Proposal      script_hard{};

    // #3 P0DamageTurn (<1.6 s)
    Proposal      p0_damage{};

    // #4 P1FreshAudioOrWhiz
    Proposal      p1_audio{};
    bool          p1_is_whiz           = false;
    bool          p1_is_footstep       = false;  // Own-ear footstep cue (honors p1_close_rel_scale 0.80x..1.25x)
    std::uint16_t p1_audio_rel         = 0u;     // Cue loudness rel (0 = unspecified -> distance/age fallback)
    float         p1_close_rel_scale   = 1.0f;   // bothear::effective_close_rel_scale (0.80x holders .. 1.25x rushers)
    std::int32_t  p1_age_ms            = 0;
    float         p1_dist_u            = 0.0f;
    bool          p1_is_corner_hold    = false;  // Feeds g_ear_held_corner -> melee_prepared
    // Dynamic mid-range viability, role stickiness & prone safety (all default-safe for legacy callers)
    std::uint8_t  p1_resolve_kind         = 0u;      // 0=Blocked, 1=Direct, 2=CoverEdge, 3=Doorway
    bool          p1_same_zone            = false;
    bool          p1_adjacent_zone        = false;
    bool          p1_is_gunfire           = false;
    bool          p1_is_ally_hit          = false;
    bool          p1_is_vanished_refresh  = false;
    std::uint8_t  archetype_id            = 13u;     // Rifleman default
    bool          is_sniper_or_lmg        = false;
    bool          prone_holding           = false;
    float         prone_entry_yaw_deg     = 0.0f;
    std::int32_t  last_enemy_vis_ms       = -100000; // Pre-OOR raw enemy visibility timestamp

    // #5 LostSightEdge (own-eyes 400 ms..TTL)
    Proposal      lost_sight{};
    std::int32_t  lost_age_ms          = 0;
    float         lost_dist_u          = 0.0f;
    bool          suppress_lost_sight  = false;  // Suppress #5 takeover while offensive launcher corner-splash is armed

    // #7 P2VantageSill (arrived)
    Proposal      p2_vantage{};

    // #8 P3TacticalHold (arrived)
    Proposal      p3_tactical_hold{};

    // #9 P4PushClear (populated only when !higher_gaze_claimed && !off_suppress_look)
    Proposal      p4_push_clear{};

    // #10 P5bObjSectorBreak (arrived obj sector scan breaking stale >2.5 s P5)
    Proposal      p5b_obj_break{};

    // #11 P5BeliefOrQuiet
    Proposal      p5_belief_quiet{};

    // #12 P5bObjSector (arrived objective sector scan)
    Proposal      p5b_obj_sector{};

    // #13 RoomCheck (populated only when !higher_gaze_claimed && !off_suppress_look)
    Proposal      room_check{};

    // #15 P6BrainTransit
    Proposal      p6_brain_transit{};

    // #16 P7HorizonScan (populated only when !higher_gaze_claimed && !off_suppress_look)
    Proposal      p7_horizon_scan{};

    // #17 CorridorAuto fallback point (if available pre-Corridor)
    Proposal      corridor_auto{};
};

inline bool is_p1_audio_urgent(const PreIn& in) noexcept {
    if (in.p1_is_whiz) return true;
    if (in.p1_age_ms > kFreshAudioMaxAgeMs || in.p1_dist_u > kFreshAudioMaxDistU) return false;
#ifndef GAZE_MUTANT_IGNORES_CLOSE_REL_SCALE
    if (in.p1_is_footstep && in.p1_audio_rel > 0u) {
        const float scale = (in.p1_close_rel_scale > 0.1f) ? in.p1_close_rel_scale : 1.0f;
        return static_cast<float>(in.p1_audio_rel) >= (kCloseFootstepTurnRel * scale);
    }
#endif
    return true;
}

inline bool is_midrange_viable(const PreIn& in) noexcept {
    if (!in.p1_audio.valid || !finite3(in.p1_audio.pt)) return false;
    if (in.p1_dist_u > kMidRangeMaxDistU || in.p1_age_ms > kMidRangeMaxAgeMs) return false;
    if (!in.p1_is_gunfire && !in.p1_is_ally_hit) return false;
#ifdef GAZE_MUTANT_BLOCKED_AUDIO_PULLS_HOLD
    return true;
#else
    if (in.p1_resolve_kind == kResolveDirect) return true;
    if (in.p1_same_zone && in.p1_resolve_kind == kResolveCoverEdge) return true;
    if (in.p1_resolve_kind == kResolveDoorway && in.p1_adjacent_zone) return true;
    return false;
#endif
}

inline bool is_anchor_role(std::uint8_t arch, bool is_sniper_or_lmg) noexcept {
    if (is_sniper_or_lmg) return true;
    // Camper(1), Sniper(2), Coward(9), Lurker(14), Heavy(16), Marksman(17), Corner Rat(18)
    switch (arch) {
        case 1u: case 2u: case 9u: case 14u: case 16u: case 17u: case 18u: return true;
        default: return false;
    }
}

inline bool is_trader_role(std::uint8_t arch, bool is_sniper_or_lmg) noexcept {
    if (is_sniper_or_lmg) return false;
    // Rusher(0), Knife Rambo(5), Streamer(11), Pointman(15)
    switch (arch) {
        case 0u: case 5u: case 11u: case 15u: return true;
        default: return false;
    }
}

// Stage 1 output (feeds TradeGap, Corridor, AmbushProne, Eyes readiness, and Stage 2).
struct PreOut {
    GazeSource        source              = GazeSource::kCorridorAuto;
    Vec3f             look_pt{};
    std::uint8_t      look_mode           = 0u;
    bool              want_pre_ads        = false;
    std::uint8_t      readiness           = 0u;
    bool              higher_gaze_claimed = false;
    bool              want_check_six_slow = false;
    bool              rear_capped         = false;
    bool              ear_held_corner     = false;
    bool              p1_is_medium        = false;  // Non-whiz >450 u or >1.5 s: yields to #5/#6/#7/#8
    bool              p1_is_hold_glance   = false;  // Bounded cold-hold glance over #7/#8
    bool              p1_hold_glance_starting = false;  // Pending new glance; committed only if it survives Stage 2
    float             p1_hold_glance_yaw_deg  = 0.0f;
    std::int32_t      p1_hold_glance_dur_ms   = 0;
    std::int32_t      p1_hold_glance_cd_ms    = 0;
    bool              p1_preempted_lost   = false;  // Mid-range viable or vanished-refresh preempted #5 LostSight
    bool              has_underlying_hold_pt = false; // True whenever underlying_hold_pt holds raw pre-sanitized / pre-glance hold coord
    Vec3f             underlying_hold_pt{};         // Raw pre-sanitized / #7/#8 hold point preserved for AmbushProne
    bool              has_live_threat     = false;  // Live #3/#4(fresh)/#5/#9 present (blocks #10 ObjSectorBreak)
    botattn::FocusOut attn_focus{};
};

// Stage 2 input (post-Corridor physical / arrival overlays collected ONCE before BodyPlanner::plan_bot).
struct PostIn {
    std::int32_t  now_ms               = 0;
    Vec3f         origin{};
    Vec3f         eye{};
    bool          has_eye              = false;
    bool          has_fwd_2d           = false;
    float         fwd_dir_x            = 1.0f;
    float         fwd_dir_y            = 0.0f;
    float         speed_2d             = 0.0f;
    bool          sprinting            = false;
    bool          moving_in_transit    = false;
    bool          arrived_at_goal      = false;
    bool          in_cover_retreat     = false;
    bool          has_travel_dir       = false;
    float         travel_dir_x         = 1.0f;
    float         travel_dir_y         = 0.0f;
    std::uint32_t focus_change_seq     = 0u;
    bool          recent_same_zone_cue = false;
    std::uint8_t  pre_ads_move_mode    = 2u;     // bots_pre_ads_move: 0=off, 1=corners, 2=normal, 3=high
    float         p5_belief_prob       = 0.0f;
    bool          p4_careful_walk      = false;

    // Target / lost-sight context for explicit lost_hold_ms emission
    bool          has_target           = false;
    bool          target_visible       = false;
    std::int32_t  target_no_trace_ms   = 0;
    float         target_dist_u        = 0.0f;
    Vec3f         target_pos{};
    bool          lost_look_active     = false;
    std::int32_t  min_lost_hold_ms     = 0;  // Floor on lost_hold_ms (e.g. 1200 ms while launcher corner-splash is armed)

    // #1 MantleCorridor
    Proposal      mantle_corridor{};
    // #2 ProneAlign
    Proposal      prone_align{};
    // #2b SatchelLowerHull (WaW anti-tank Phase-4)
    Proposal      satchel_lower_hull{};
    // #6 ReloadCoverThreat (<= 1200 ms while tucking/backing into cover)
    Proposal      reload_cover_threat{};
    std::int32_t  reload_cover_ms      = 0;
    // #6b UnderFireCoverPeek (peeking threat direction while ducking/settling behind cover)
    Proposal      under_fire_cover_peek{};
    // Post-Corridor arrival refreshes (#7/#8/#10/#12)
    Proposal      arrived_vantage{};
    Proposal      arrived_tactical_hold{};
    Proposal      arrived_obj_break{};
    Proposal      arrived_obj_sector{};
    // #14 Tbag (stationary)
    Proposal      tbag{};
    // #17 CorridorAuto final fallback point
    Proposal      corridor_auto{};
};

// Stage 2 final authoritative gaze output written ONCE to PlannerIn + g_attn_focus + Blackbox.
struct FinalOut {
    GazeSource        source              = GazeSource::kCorridorAuto;
    Vec3f             look_pt{};
    std::uint8_t      look_mode           = 0u;   // 0=auto, 1=soft, 2=hard
    bool              want_pre_ads        = false;
    std::uint8_t      readiness           = 0u;
    bool              want_check_six_slow = false;
    bool              rear_capped         = false;
    bool              ear_held_corner     = false;
    std::int32_t      lost_hold_ms        = -1;   // -1=default, 0=break Tier-3, 400=yield to #3/#4/#5
    bool              gaze_urgent_break   = false;
    botattn::FocusOut attn_focus{};
};

struct SlotState {
    std::int32_t  rear_high_urg_ms       = 0;
    std::uint32_t last_rear_seq          = 0u;
    std::int32_t  retreat_rear_ms        = 0;
    std::int32_t  med_glance_start_ms    = -100000;
    std::int32_t  med_glance_cd_until_ms = -100000;
    GazeSource    prev_source            = GazeSource::kNone;
    float         prev_look_yaw_deg      = 0.0f;
    bool          has_prev_look_yaw      = false;
    std::uint32_t prev_focus_seq           = 0u;
    std::int32_t  last_pre_ms              = -100000;
    std::int32_t  last_post_ms             = -100000;
    // Latched cold-hold glance & 2-slot directional cooldown ring
    bool          hold_glance_active       = false;
    Vec3f         hold_glance_pt{};
    bool          hold_glance_pre_ads      = false;
    float         hold_glance_yaw_deg      = 0.0f;
    std::int32_t  hold_glance_until_ms     = -100000;
    std::int32_t  hold_glance_cd_ms        = kHoldGlanceCdMinMs;
    std::int32_t  last_hold_glance_start_ms = -100000;  // monotonic: never reset on expiry
    std::uint8_t  hold_cd_next             = 0u;
    float         hold_cd_yaw_deg[2]       = {0.0f, 0.0f};
    std::int32_t  hold_cd_until_ms[2]      = {-100000, -100000};
    bool          prev_hold_glance         = false;
    bool          moving_preads_latched    = false;
};

struct Counters {
    std::uint64_t pre_steps                 = 0u;
    std::uint64_t final_steps               = 0u;
    std::uint64_t higher_claimed_skips      = 0u;
    std::uint64_t rear_filtered             = 0u;
    std::uint64_t rear_high_urg_caps        = 0u;
    std::uint64_t retreat_caps              = 0u;
    std::uint64_t lost_hold_zero_breaks     = 0u;
    std::uint64_t urgent_breaks             = 0u;
    std::uint64_t med_glances               = 0u;
    std::uint64_t hold_glances              = 0u;
    std::uint64_t stale_lost_preempts       = 0u;
    std::uint64_t vanished_refresh_preempts = 0u;
    std::uint64_t nonviable_hold_skips      = 0u;
};

class Table {
public:
    void clear(int bot) noexcept {
        if (bot < 0 || bot >= static_cast<int>(kMaxSlots)) return;
        slots_[static_cast<std::size_t>(bot)] = SlotState{};
    }

    void clear_all() noexcept {
        for (auto& s : slots_) s = SlotState{};
    }

    bool hold_glance_active(int bot) const noexcept {
        if (bot < 0 || bot >= static_cast<int>(kMaxSlots)) return false;
        return slots_[static_cast<std::size_t>(bot)].hold_glance_active;
    }

    bool moving_preads_active(int bot) const noexcept {
        if (bot < 0 || bot >= static_cast<int>(kMaxSlots)) return false;
        return slots_[static_cast<std::size_t>(bot)].moving_preads_latched;
    }

    static void finish_hold_glance(SlotState& st, std::int32_t now_ms) noexcept {
        if (!st.hold_glance_active) return;
        st.hold_glance_active = false;
        const std::uint8_t idx = st.hold_cd_next & 1u;
        st.hold_cd_yaw_deg[idx] = st.hold_glance_yaw_deg;
        st.hold_cd_until_ms[idx] = now_ms + st.hold_glance_cd_ms;
        st.hold_cd_next = static_cast<std::uint8_t>(idx ^ 1u);
    }

    // Read-only medium-urgency audio eligibility shared by BOTH check_higher_gaze_claimed()
    // and select_gaze_pre() (state mutation happens ONLY in finalize_gaze() when medium-audio
    // actually survives both Stage 1 and Stage 2 overlays!).
    static bool will_p1_medium_claim(int bot, const PreIn& in, const SlotState& st) noexcept {
        if (!in.moving_in_transit) return true;
        const bool p1_rear = is_rear_off_travel(in.origin, in.p1_audio.pt, in.has_travel_dir,
                                                in.travel_dir_x, in.travel_dir_y);
        if (in.sprinting || p1_rear) return false;
        const std::uint32_t h = static_cast<std::uint32_t>(bot * 131u) ^
                                (in.focus_change_seq * 2654435761u);
        const std::int32_t dur_ms = kMedGlanceMinMs + static_cast<std::int32_t>(h % kMedGlanceSpanMs);
        if (st.med_glance_start_ms > -50000) {
            return (in.now_ms >= st.med_glance_start_ms) &&
                   ((in.now_ms - st.med_glance_start_ms) < dur_ms);
        }
        return in.now_ms >= st.med_glance_cd_until_ms;
    }

    // 64p Ray & Cooldown Short-Circuit check (Section 5.2 Stage 1.2):
    // Call right after collecting #0/#3/#4/#5/#7/#8 and BEFORE running PushClear (#9),
    // RoomCheck (#13), or HorizonScan (#16) so 0 rays are traced and 0 cooldowns are burned
    // when a higher-priority gaze source already owns the bot's eyes (or off_suppress_look is set).
    bool check_higher_gaze_claimed(int bot, const PreIn& in, Counters& cnt) const noexcept {
        if (bot < 0 || bot >= static_cast<int>(kMaxSlots)) return false;
#ifdef GAZE_MUTANT_NO_HIGHER_CLAIMED_SHORTCIRCUIT
        (void)in;
        (void)cnt;
        return false;
#else
        if (in.off_suppress_look) {
            ++cnt.higher_claimed_skips;
            return true;
        }
        const auto& st = slots_[static_cast<std::size_t>(bot)];
        const Vec3f eff_eye = in.has_eye ? in.eye : Vec3f{in.origin.x, in.origin.y, in.origin.z + 60.0f};
        if (in.script_hard.valid && finite3(in.script_hard.pt)) {
            ++cnt.higher_claimed_skips;
            return true;
        }
        if (proposal_usable(in.p0_damage, eff_eye)) {
            const bool rear = in.moving_in_transit &&
                              is_rear_off_travel(in.origin, in.p0_damage.pt, in.has_travel_dir,
                                                 in.travel_dir_x, in.travel_dir_y);
            const bool seq_fresh = (in.focus_change_seq != st.last_rear_seq);
            if (!rear || seq_fresh || st.rear_high_urg_ms < p0_rear_cap_ms()) {
                ++cnt.higher_claimed_skips;
                return true;
            }
        }
        if (proposal_usable(in.p1_audio, eff_eye)) {
            const bool fresh_close = is_p1_audio_urgent(in);
            if (fresh_close) {
                const bool rear = in.moving_in_transit &&
                                  is_rear_off_travel(in.origin, in.p1_audio.pt, in.has_travel_dir,
                                                     in.travel_dir_x, in.travel_dir_y);
                const bool seq_fresh = (in.focus_change_seq != st.last_rear_seq);
                if (!rear || seq_fresh || st.rear_high_urg_ms < p1_rear_cap_ms(in.p1_is_whiz)) {
                    ++cnt.higher_claimed_skips;
                    return true;
                }
#ifndef GAZE_MUTANT_MED_AUDIO_NOT_SHORTCIRCUITED
            } else if (will_p1_medium_claim(bot, in, st)) {
                ++cnt.higher_claimed_skips;
                return true;
#endif
            }
        }
        if (!in.suppress_lost_sight && proposal_usable(in.lost_sight, eff_eye)) {
            const bool rear = in.moving_in_transit &&
                              is_rear_off_travel(in.origin, in.lost_sight.pt, in.has_travel_dir,
                                                 in.travel_dir_x, in.travel_dir_y);
            bool allow_lost = true;
            if (rear) {
                if (in.in_cover_retreat) {
                    allow_lost = (st.retreat_rear_ms < kRetreatRearCapMs);
                } else if (in.lost_age_ms > kLostTransitMaxMs || in.lost_dist_u > kLostTransitMaxDistU) {
                    allow_lost = false;
                }
            }
            if (allow_lost) {
                ++cnt.higher_claimed_skips;
                return true;
            }
        }
        if (proposal_usable(in.p2_vantage, eff_eye)) {
            ++cnt.higher_claimed_skips;
            return true;
        }
        if (proposal_usable(in.p3_tactical_hold, eff_eye)) {
            ++cnt.higher_claimed_skips;
            return true;
        }
        return false;
#endif
    }

    // Stage 1: runs BEFORE TradeGap / Corridor / AmbushProne.
    PreOut select_gaze_pre(int bot, const PreIn& in, Counters& cnt) noexcept {
        PreOut out{};
        if (bot < 0 || bot >= static_cast<int>(kMaxSlots)) return out;
        ++cnt.pre_steps;
        auto& st = slots_[static_cast<std::size_t>(bot)];
        const std::int32_t dt_ms = (st.last_pre_ms > -50000 && in.now_ms >= st.last_pre_ms)
                                       ? std::min<std::int32_t>(250, in.now_ms - st.last_pre_ms)
                                       : 50;
        st.last_pre_ms = in.now_ms;

        // Reset high-urgency 650 ms rear cap whenever focus_change_seq advances (fresh cue!).
#ifndef GAZE_MUTANT_NO_SEQ_RESET
        if (in.focus_change_seq != st.last_rear_seq) {
            st.rear_high_urg_ms = 0;
            st.last_rear_seq = in.focus_change_seq;
        }
#endif
        if (!in.moving_in_transit) {
            st.rear_high_urg_ms = 0;
        }
        update_moving_preads_latch(st.moving_preads_latched, in.speed_2d, in.arrived_at_goal);
        const Vec3f eff_eye = in.has_eye ? in.eye : Vec3f{in.origin.x, in.origin.y, in.origin.z + 60.0f};
        const bool eff_has_fwd = in.has_fwd_2d || in.has_travel_dir;
        const float eff_fwd_x = in.has_fwd_2d ? in.fwd_dir_x : in.travel_dir_x;
        const float eff_fwd_y = in.has_fwd_2d ? in.fwd_dir_y : in.travel_dir_y;

        auto accept = [&](GazeSource src, const Proposal& p, bool check_six_slow = false,
                          bool ear_corner = false, bool live_threat = false) noexcept {
            const float raw_d = finite3(p.pt) ? flat_dist(eff_eye, p.pt) : 0.0f;
            const Vec3f spt = sanitize_close_look_pt(src, eff_eye, p.pt, eff_has_fwd, eff_fwd_x, eff_fwd_y);
            const bool gated_preads = apply_moving_preads_gate(
                src, p.want_pre_ads, in.pre_ads_move_mode, st.moving_preads_latched, in.arrived_at_goal,
                in.sprinting, raw_d, in.p5_belief_prob, in.p4_careful_walk);
            out.source = src;
            out.look_pt = spt;
            if (!out.p1_is_hold_glance && finite3(p.pt)) {
                out.underlying_hold_pt = p.pt;
                out.has_underlying_hold_pt = true;
            }
            out.look_mode = p.look_mode;
            out.want_pre_ads = gated_preads;
            out.readiness = p.readiness;
            out.want_check_six_slow = check_six_slow;
            out.ear_held_corner = ear_corner;
            out.has_live_threat = live_threat;
            out.attn_focus = make_focus_out(src, spt, p.look_mode, gated_preads, p.readiness, ear_corner);
        };

        auto pass_passive_rear = [&](const Proposal& p) noexcept -> bool {
            if (!proposal_usable(p, eff_eye)) return false;
#ifdef GAZE_MUTANT_PASSIVE_REAR_NOT_FILTERED
            return true;
#else
            if (in.moving_in_transit &&
                is_rear_off_travel(in.origin, p.pt, in.has_travel_dir, in.travel_dir_x, in.travel_dir_y)) {
                out.rear_capped = true;
                ++cnt.rear_filtered;
                return false;
            }
            return true;
#endif
        };

        const bool has_arrived_hold =
            in.arrived_at_goal &&
            (proposal_usable(in.p2_vantage, eff_eye) ||
             proposal_usable(in.p3_tactical_hold, eff_eye) ||
             proposal_usable(in.p5b_obj_break, eff_eye) ||
             proposal_usable(in.p5b_obj_sector, eff_eye));
        (void)has_arrived_hold;

        // Evaluate #3 P0Damage eligibility
        bool p0_eligible = false;
        bool p0_rear = false;
        if (proposal_usable(in.p0_damage, eff_eye)) {
            p0_rear = in.moving_in_transit &&
                      is_rear_off_travel(in.origin, in.p0_damage.pt, in.has_travel_dir,
                                         in.travel_dir_x, in.travel_dir_y);
            if (!p0_rear) {
                p0_eligible = true;
            } else {
#ifdef GAZE_MUTANT_NO_650MS_REAR_CAP
                p0_eligible = true;
#else
                if (st.rear_high_urg_ms < p0_rear_cap_ms()) {
                    p0_eligible = true;
                } else {
                    out.rear_capped = true;
                    ++cnt.rear_high_urg_caps;
                }
#endif
            }
        }

        // Evaluate #4 P1FreshAudioOrWhiz eligibility (fresh/close vs medium-urgency glance cadence)
        bool p1_eligible = false;
        bool p1_rear = false;
        bool p1_fresh_close = false;
        if (proposal_usable(in.p1_audio, eff_eye)) {
            p1_fresh_close = is_p1_audio_urgent(in);
            p1_rear = in.moving_in_transit &&
                      is_rear_off_travel(in.origin, in.p1_audio.pt, in.has_travel_dir,
                                         in.travel_dir_x, in.travel_dir_y);
            if (p1_fresh_close) {
                if (!p1_rear) {
                    p1_eligible = true;
                } else {
#ifdef GAZE_MUTANT_NO_650MS_REAR_CAP
                    p1_eligible = true;
#else
                    if (st.rear_high_urg_ms < p1_rear_cap_ms(in.p1_is_whiz)) {
                        p1_eligible = true;
                    } else {
                        out.rear_capped = true;
                        ++cnt.rear_high_urg_caps;
                    }
#endif
                }
            } else {
                // Medium-urgency off-axis audio (>450 u or >1.5 s, non-whiz):
                // Stationary holders hold steady; moving bots apply 450-600 ms glance + 2.5-3.0 s cd
                // strictly in forward cone and NEVER while sprinting!
                if (!in.moving_in_transit) {
                    p1_eligible = true;
                } else {
#ifdef GAZE_MUTANT_MED_AUDIO_WHILE_SPRINTING
                    p1_eligible = !p1_rear;
#else
                    if (!in.sprinting && !p1_rear) {
#ifdef GAZE_MUTANT_MED_GLANCE_BURNS_UNDER_HIGHER
                        const std::uint32_t h = static_cast<std::uint32_t>(bot * 131u) ^
                                                (in.focus_change_seq * 2654435761u);
                        const std::int32_t dur_ms = kMedGlanceMinMs + static_cast<std::int32_t>(h % kMedGlanceSpanMs);
                        const std::int32_t cd_ms = kMedGlanceCdMinMs + static_cast<std::int32_t>((h >> 8u) % kMedGlanceCdSpanMs);
                        if (st.med_glance_start_ms > -50000 &&
                            in.now_ms >= st.med_glance_start_ms &&
                            (in.now_ms - st.med_glance_start_ms) < dur_ms) {
                            p1_eligible = true;
                        } else if (st.med_glance_start_ms > -50000 &&
                                   (in.now_ms - st.med_glance_start_ms) >= dur_ms &&
                                   st.med_glance_cd_until_ms <= st.med_glance_start_ms) {
                            st.med_glance_cd_until_ms = in.now_ms + cd_ms;
                            st.med_glance_start_ms = -100000;
                        } else if (in.now_ms >= st.med_glance_cd_until_ms) {
                            st.med_glance_start_ms = in.now_ms;
                            p1_eligible = true;
                            ++cnt.med_glances;
                        }
#else
                        // Read-only in Stage 1: timer/cooldown commit happens in finalize_gaze()
                        // ONLY when medium-audio actually wins over #0/#3/#5/#7/#8 and Stage 2 overlays!
                        p1_eligible = will_p1_medium_claim(bot, in, st);
#endif
                    } else if (p1_rear) {
                        out.rear_capped = true;
                        ++cnt.rear_filtered;
                    }
#endif
                }
            }
        }

        // Evaluate #5 LostSightEdge eligibility
        bool lost_eligible = false;
        if (!in.suppress_lost_sight && proposal_usable(in.lost_sight, eff_eye)) {
            const bool lost_rear = in.moving_in_transit &&
                                   is_rear_off_travel(in.origin, in.lost_sight.pt, in.has_travel_dir,
                                                      in.travel_dir_x, in.travel_dir_y);
            bool ok = true;
            if (lost_rear) {
                if (in.in_cover_retreat) {
#ifndef GAZE_MUTANT_NO_1200MS_RETREAT_CAP
                    if (st.retreat_rear_ms >= kRetreatRearCapMs) {
                        ok = false;
                        out.rear_capped = true;
                        ++cnt.retreat_caps;
                    }
#endif
                } else if (in.lost_age_ms > kLostTransitMaxMs || in.lost_dist_u > kLostTransitMaxDistU) {
                    ok = false;
                    out.rear_capped = true;
                    ++cnt.rear_filtered;
                }
            }
#ifndef GAZE_MUTANT_NO_2500MS_ARRIVED_YIELD
            if (ok && has_arrived_hold && in.lost_age_ms > kLostArrivedYieldMs) {
                ok = false;  // Yield stale >2.5 s lost-sight to arrived vantage/hold/obj sector!
            }
#endif
            lost_eligible = ok;
        }

        const bool p1_urgent = p1_eligible && p1_fresh_close;
        const bool p1_medium = p1_eligible && !p1_fresh_close;
        const bool p1_viable = is_midrange_viable(in);
        const bool p1_midrange_combat =
            proposal_usable(in.p1_audio, eff_eye) && !p1_fresh_close &&
            (in.p1_is_gunfire || in.p1_is_ally_hit) &&
            (in.p1_dist_u <= kMidRangeMaxDistU) && (in.p1_age_ms <= kMidRangeMaxAgeMs);

        // Lost-Sight (#5) split:
        // (1) Same-vanished-enemy refresh (>400 ms after sight loss, <=720 u, <=1500 ms, !kBlocked)
        //     immediately preempts #5 (obeying 650 ms high-urg rear cap in transit).
        // (2) Stale Lost-Sight (>1000 ms): any viable mid-range gunfire/ally-hit preempts #5
        //     (rejecting rear cues in transit).
        bool p1_vanished_preempt = false;
#ifndef GAZE_MUTANT_VANISHED_REFRESH_STUCK_AT_450U
        if (lost_eligible && !p1_urgent && proposal_usable(in.p1_audio, eff_eye) &&
            in.p1_is_vanished_refresh &&
            (in.p1_dist_u <= kMidRangeMaxDistU) && (in.p1_age_ms <= kMidRangeMaxAgeMs) &&
            (in.p1_resolve_kind != kResolveBlocked) &&
            (in.lost_age_ms > kLostHoldOverrideMs)) {
            if (!p1_rear) {
                p1_vanished_preempt = true;
            } else {
#ifdef GAZE_MUTANT_NO_650MS_REAR_CAP
                p1_vanished_preempt = true;
#else
                if (st.rear_high_urg_ms < kHighUrgRearCapMs) {
                    p1_vanished_preempt = true;
                } else {
                    out.rear_capped = true;
                    ++cnt.rear_high_urg_caps;
                }
#endif
            }
        }
#endif
        bool p1_stale_lost_preempt = false;
        if (lost_eligible && !p1_urgent && !p1_vanished_preempt && (in.lost_age_ms > kLostStaleMidrangeMs)) {
            if (p1_viable) {
                if (!p1_rear) {
                    p1_stale_lost_preempt = true;
                } else {
                    out.rear_capped = true;
                    ++cnt.rear_filtered;
                }
            } else if (p1_midrange_combat) {
                ++cnt.nonviable_hold_skips;
            }
        }

        const bool push_clear_eligible = !in.off_suppress_look && pass_passive_rear(in.p4_push_clear);
        const bool live_threat_present = p0_eligible || p1_urgent || p1_vanished_preempt ||
                                         p1_stale_lost_preempt || lost_eligible || push_clear_eligible;
        out.has_live_threat = live_threat_present;

        const bool has_hold_slot =
            proposal_usable(in.p2_vantage, eff_eye) ||
            proposal_usable(in.p3_tactical_hold, eff_eye);
        const bool can_sustain_hold_glance =
            !in.moving_in_transit && !(in.has_target && in.target_visible) &&
            !(in.script_hard.valid && finite3(in.script_hard.pt)) &&
            !p0_eligible && !p1_urgent && !p1_vanished_preempt && !p1_stale_lost_preempt &&
            !lost_eligible && has_hold_slot;
        if (!can_sustain_hold_glance) {
            finish_hold_glance(st, in.now_ms);
        }

        // ---- Canonical Stage 1 priority cascade (#0, #3, #4, #5, #7/#8(+hold glance), [medium-P1], #9..#17) ----
        if (in.script_hard.valid && finite3(in.script_hard.pt)) {
            Proposal p = in.script_hard;
            p.look_mode = 2u;
            p.want_pre_ads = false;
            p.readiness = 0u;
            out.higher_gaze_claimed = true;
            accept(GazeSource::kScriptHard, p, false, false, live_threat_present);
            return out;
        }
        if (p0_eligible) {
            if (p0_rear) st.rear_high_urg_ms = std::min<std::int32_t>(30000, st.rear_high_urg_ms + dt_ms);
            else st.rear_high_urg_ms = 0;
            Proposal p = in.p0_damage;
            p.look_mode = 1u;
            p.want_pre_ads = false;
            p.readiness = 2u;
            out.higher_gaze_claimed = true;
            accept(GazeSource::kP0DamageTurn, p, p0_rear, false, true);
            return out;
        }
        const bool p1_preempts_lost =
            !in.p1_is_footstep || (in.p1_audio_rel == 0u) || (in.lost_age_ms > kStaleLostPreemptMs);
        if ((p1_urgent && (!lost_eligible || p1_preempts_lost)) || p1_vanished_preempt || p1_stale_lost_preempt) {
            if (p1_rear) {
                st.rear_high_urg_ms = std::min<std::int32_t>(30000, st.rear_high_urg_ms + dt_ms);
            } else {
                st.rear_high_urg_ms = 0;
            }
            Proposal p = in.p1_audio;
            p.look_mode = 1u;
            p.readiness = 2u;
            out.higher_gaze_claimed = true;
            if (p1_vanished_preempt) {
                out.p1_preempted_lost = true;
                ++cnt.vanished_refresh_preempts;
            } else if (p1_stale_lost_preempt) {
                out.p1_preempted_lost = true;
                ++cnt.stale_lost_preempts;
            }
            accept(GazeSource::kP1FreshAudioOrWhiz, p, p1_rear, in.p1_is_corner_hold, true);
            return out;
        }
        if (lost_eligible) {
            Proposal p = in.lost_sight;
            p.look_mode = 1u;
            p.readiness = 2u;
            out.higher_gaze_claimed = true;
            accept(GazeSource::kLostSightEdge, p, false, false, true);
            return out;
        }
        if (has_hold_slot) {
            const bool is_vantage = proposal_usable(in.p2_vantage, eff_eye);
            const GazeSource hold_src = is_vantage ? GazeSource::kP2VantageSill : GazeSource::kP3TacticalHold;
            const Proposal hold_p = is_vantage ? in.p2_vantage : in.p3_tactical_hold;

            // Stationary cold-hold bounded glance-to-verify on viable mid-range gunfire / ally-hit
            if (can_sustain_hold_glance) {
                if (st.hold_glance_active) {
                    if (in.now_ms >= st.last_hold_glance_start_ms && in.now_ms < st.hold_glance_until_ms) {
                        Proposal gp{};
                        gp.valid = true;
                        gp.pt = st.hold_glance_pt;
                        gp.look_mode = 1u;
                        gp.want_pre_ads = st.hold_glance_pre_ads;
                        gp.readiness = 2u;
                        out.p1_is_hold_glance = true;
                        out.has_underlying_hold_pt = true;
                        out.underlying_hold_pt = hold_p.pt;
                        out.higher_gaze_claimed = true;
                        accept(GazeSource::kP1FreshAudioOrWhiz, gp, false, false, true);
                        return out;
                    }
                    // Expired: record directional cooldown and return cleanly to #7/#8 this tick!
                    finish_hold_glance(st, in.now_ms);
                } else if (p1_midrange_combat) {
                    if (!p1_viable) {
                        ++cnt.nonviable_hold_skips;
                    } else {
                        const float sound_yaw = yaw_deg_to(in.origin, in.p1_audio.pt);
                        const float hold_yaw = yaw_deg_to(in.origin, hold_p.pt);
                        bool allow_glance = true;
#ifndef GAZE_MUTANT_PRONE_GLANCE_IGNORES_CLAMP
                        if (in.prone_holding &&
                            angle_diff_deg(sound_yaw, in.prone_entry_yaw_deg) > kHoldGlanceProneClampDeg) {
                            allow_glance = false;
                        }
#endif
                        const bool anchor = is_anchor_role(in.archetype_id, in.is_sniper_or_lmg);
                        const bool trader = is_trader_role(in.archetype_id, in.is_sniper_or_lmg);
                        const std::int32_t since_vis_ms =
                            (in.last_enemy_vis_ms > -50000 && in.now_ms >= in.last_enemy_vis_ms)
                                ? (in.now_ms - in.last_enemy_vis_ms)
                                : 100000;
                        const std::int32_t cold_thresh_ms =
                            anchor ? kHoldColdAnchorMs
                                   : ((trader && in.p1_is_ally_hit) ? kHoldColdTraderAllyHitMs : kHoldColdDefaultMs);
#ifdef GAZE_MUTANT_HOT_HOLD_GLANCES
                        (void)since_vis_ms;
                        (void)cold_thresh_ms;
#else
                        if (since_vis_ms < cold_thresh_ms) {
                            allow_glance = false;
                        }
#endif
                        if (allow_glance && anchor) {
                            const bool anchor_ok =
                                in.p1_is_ally_hit || in.p1_same_zone ||
                                ((in.p1_adjacent_zone || in.p1_resolve_kind == kResolveDirect) &&
                                 angle_diff_deg(sound_yaw, hold_yaw) >= kHoldAnchorFlankDeg);
                            if (!anchor_ok) allow_glance = false;
                        }
#ifndef GAZE_MUTANT_HOLD_GLANCE_NO_COOLDOWN
                        if (allow_glance) {
                            const bool whiplash_blocked =
                                (st.last_hold_glance_start_ms > -50000) &&
                                (in.now_ms < st.last_hold_glance_start_ms + kHoldGlanceAntiWhiplashMs);
                            bool dir_cd_blocked = false;
                            for (int k = 0; k < 2; ++k) {
                                if (in.now_ms < st.hold_cd_until_ms[k] &&
                                    angle_diff_deg(sound_yaw, st.hold_cd_yaw_deg[k]) <= kHoldGlanceCdSectorDeg) {
                                    dir_cd_blocked = true;
                                    break;
                                }
                            }
                            if (whiplash_blocked || dir_cd_blocked) allow_glance = false;
                        }
#endif
                        if (allow_glance) {
                            const bool direct_ally = in.p1_is_ally_hit && (in.p1_resolve_kind == kResolveDirect);
                            const std::uint32_t h = static_cast<std::uint32_t>(bot * 131u) ^
                                                    (in.focus_change_seq * 2654435761u) ^
                                                    static_cast<std::uint32_t>(in.now_ms);
                            const std::int32_t dur_ms = direct_ally
                                ? (kHoldDirectAllyMinMs + static_cast<std::int32_t>(h % kHoldDirectAllySpanMs))
                                : (kHoldGlanceMinMs + static_cast<std::int32_t>(h % kHoldGlanceSpanMs));
                            const std::int32_t cd_ms = direct_ally
                                ? (kHoldDirectAllyCdMinMs + static_cast<std::int32_t>((h >> 8u) % kHoldDirectAllyCdSpanMs))
                                : (kHoldGlanceCdMinMs + static_cast<std::int32_t>((h >> 8u) % kHoldGlanceCdSpanMs));
                            const float turn_deg = angle_diff_deg(sound_yaw, hold_yaw);
                            const bool keep_pre_ads = (turn_deg <= kHoldGlanceKeepPreAdsDeg) ? hold_p.want_pre_ads : false;

#ifdef GAZE_MUTANT_HOLD_GLANCE_BURNS_UNDER_STAGE2
                            st.hold_glance_active = true;
                            st.hold_glance_pt = in.p1_audio.pt;
                            st.hold_glance_pre_ads = keep_pre_ads;
                            st.hold_glance_yaw_deg = sound_yaw;
                            st.hold_glance_until_ms = in.now_ms + dur_ms;
                            st.hold_glance_cd_ms = cd_ms;
                            st.last_hold_glance_start_ms = in.now_ms;
                            ++cnt.hold_glances;
#else
                            // Defer state latch, timers, and counter until finalize_gaze() confirms
                            // the glance survived all Stage-2 overlays (#1/#2/#2b/#6).
                            out.p1_hold_glance_starting = true;
                            out.p1_hold_glance_yaw_deg = sound_yaw;
                            out.p1_hold_glance_dur_ms = dur_ms;
                            out.p1_hold_glance_cd_ms = cd_ms;
#endif

                            Proposal gp = in.p1_audio;
                            gp.look_mode = 1u;
                            gp.want_pre_ads = keep_pre_ads;
                            gp.readiness = 2u;
                            out.p1_is_hold_glance = true;
                            out.has_underlying_hold_pt = true;
                            out.underlying_hold_pt = hold_p.pt;
                            out.higher_gaze_claimed = true;
                            accept(GazeSource::kP1FreshAudioOrWhiz, gp, false, false, true);
                            return out;
                        }
                    }
                }
            }

            Proposal p = hold_p;
            p.look_mode = 1u;
            p.readiness = 2u;
            out.higher_gaze_claimed = true;
            accept(hold_src, p, false, false, live_threat_present);
            return out;
        }
        // Medium-urgency audio (>450 u or >1.5 s, non-whiz): never pulls bots off own-eyes #5,
        // #7 vantage windows, or #8 tactical holds; stationary holders without #5/#7/#8 still hold
        // steady on the heard doorway, while walking bots apply the 450-600 ms forward glance cadence.
        if (p1_medium) {
            st.rear_high_urg_ms = 0;
            Proposal p = in.p1_audio;
            p.look_mode = 1u;
            p.readiness = 2u;
            out.p1_is_medium = true;
            out.higher_gaze_claimed = false;
            accept(GazeSource::kP1FreshAudioOrWhiz, p, false, in.p1_is_corner_hold, live_threat_present);
            return out;
        }
        if (push_clear_eligible) {
            Proposal p = in.p4_push_clear;
            p.look_mode = 1u;
            accept(GazeSource::kP4PushClear, p, false, false, true);
            return out;
        }
        if (proposal_usable(in.p5b_obj_break, eff_eye)) {
#ifdef GAZE_MUTANT_OBJ_BREAK_IGNORES_LIVE_THREAT
            const bool obj_break_ok = true;
#else
            const bool obj_break_ok = !live_threat_present && !in.recent_same_zone_cue;
#endif
            if (obj_break_ok) {
                Proposal p = in.p5b_obj_break;
                p.look_mode = 1u;
                accept(GazeSource::kP5bObjSectorBreak, p, false, false, false);
                return out;
            }
        }
        if (pass_passive_rear(in.p5_belief_quiet)) {
            Proposal p = in.p5_belief_quiet;
            p.look_mode = 1u;
            accept(GazeSource::kP5BeliefOrQuiet, p, false, false, false);
            return out;
        }
        if (proposal_usable(in.p5b_obj_sector, eff_eye)) {
            Proposal p = in.p5b_obj_sector;
            p.look_mode = 1u;
            accept(GazeSource::kP5bObjSector, p, false, false, false);
            return out;
        }
        if (!in.off_suppress_look && pass_passive_rear(in.room_check)) {
            Proposal p = in.room_check;
            p.look_mode = 1u;
            p.want_pre_ads = false;
            p.readiness = 0u;
            accept(GazeSource::kRoomCheck, p, false, false, false);
            return out;
        }
        if (pass_passive_rear(in.p6_brain_transit)) {
            Proposal p = in.p6_brain_transit;
            p.look_mode = 1u;
            p.want_pre_ads = false;
            accept(GazeSource::kP6BrainTransit, p, false, false, false);
            return out;
        }
        if (!in.off_suppress_look && pass_passive_rear(in.p7_horizon_scan)) {
            Proposal p = in.p7_horizon_scan;
            p.look_mode = 1u;
            p.want_pre_ads = false;
            p.readiness = 0u;
            accept(GazeSource::kP7HorizonScan, p, false, false, false);
            return out;
        }

        // #17 Fallback to corridor auto
        Proposal fb = in.corridor_auto;
        if (!proposal_usable(fb, eff_eye) && eff_has_fwd) {
            const float fl = std::hypot(eff_fwd_x, eff_fwd_y);
            if (fl > 0.01f && std::isfinite(fl)) {
                const float inv = kCloseSanitizeProjDistU / fl;
                fb.valid = true;
                fb.pt = Vec3f{eff_eye.x + eff_fwd_x * inv, eff_eye.y + eff_fwd_y * inv, eff_eye.z};
            }
        }
        fb.look_mode = 0u;
        fb.want_pre_ads = false;
        fb.readiness = 0u;
        accept(GazeSource::kCorridorAuto, fb, false, false, false);
        return out;
    }

    // Stage 2: runs ONCE after Corridor / ReloadCover / AmbushProne / Tbag / WaW Satchel
    // and BEFORE BodyPlanner::plan_bot().
    FinalOut finalize_gaze(int bot, const PreOut& pre, const PostIn& post, Counters& cnt) noexcept {
        FinalOut out{};
        if (bot < 0 || bot >= static_cast<int>(kMaxSlots)) return out;
        ++cnt.final_steps;
        auto& st = slots_[static_cast<std::size_t>(bot)];
        const std::int32_t dt_ms = (st.last_post_ms > -50000 && post.now_ms >= st.last_post_ms)
                                       ? std::min<std::int32_t>(250, post.now_ms - st.last_post_ms)
                                       : 50;
        st.last_post_ms = post.now_ms;

        // Track retreat rear-look timer for non-visible target during INTENT_COVER_RETREAT.
        update_moving_preads_latch(st.moving_preads_latched, post.speed_2d, post.arrived_at_goal);
        const Vec3f eff_eye = post.has_eye ? post.eye : Vec3f{post.origin.x, post.origin.y, post.origin.z + 60.0f};
        const bool eff_has_fwd = post.has_fwd_2d || post.has_travel_dir;
        const float eff_fwd_x = post.has_fwd_2d ? post.fwd_dir_x : post.travel_dir_x;
        const float eff_fwd_y = post.has_fwd_2d ? post.fwd_dir_y : post.travel_dir_y;

        const bool lost_target_now = post.has_target && !post.target_visible;
        const bool lost_target_rear =
            lost_target_now && post.moving_in_transit &&
            is_rear_off_travel(post.origin, post.target_pos, post.has_travel_dir,
                               post.travel_dir_x, post.travel_dir_y);
        if (lost_target_rear && post.in_cover_retreat) {
            st.retreat_rear_ms = std::min<std::int32_t>(30000, st.retreat_rear_ms + dt_ms);
        } else {
            st.retreat_rear_ms = 0;
        }

        // Start from Stage 1's winning proposal; filter degenerate <10 u self-points & check if
        // Stage 2 post-Corridor arrival yields stale #5 LostSight.
        GazeSource win_src = pre.source;
        Vec3f win_pt = pre.look_pt;
        std::uint8_t win_mode = pre.look_mode;
        bool win_pre_ads = pre.want_pre_ads;
        std::uint8_t win_ready = pre.readiness;
        bool win_check_six = pre.want_check_six_slow;
        bool win_ear_corner = pre.ear_held_corner;
        bool win_rear_cap = pre.rear_capped;
        bool win_p1_medium = (win_src == GazeSource::kP1FreshAudioOrWhiz && pre.p1_is_medium);
        bool win_hold_glance = (win_src == GazeSource::kP1FreshAudioOrWhiz && pre.p1_is_hold_glance);

#ifndef GAZE_MUTANT_NO_CLOSE_SANITIZER
        if (!is_physical_gaze_source(win_src) &&
            (!finite3(win_pt) || is_degenerate_self_pt(eff_eye, win_pt))) {
            win_src = GazeSource::kCorridorAuto;
            win_mode = 0u;
            win_pre_ads = false;
            win_ready = 0u;
            win_p1_medium = false;
            win_hold_glance = false;
        }
#endif

        const bool post_arrived_hold =
            post.arrived_at_goal &&
            (proposal_usable(post.arrived_vantage, eff_eye) ||
             proposal_usable(post.arrived_tactical_hold, eff_eye) ||
             proposal_usable(post.arrived_obj_break, eff_eye) ||
             proposal_usable(post.arrived_obj_sector, eff_eye));
        (void)post_arrived_hold;
#ifndef GAZE_MUTANT_NO_2500MS_ARRIVED_YIELD
        if (win_src == GazeSource::kLostSightEdge && post_arrived_hold &&
            post.target_no_trace_ms > kLostArrivedYieldMs) {
            win_src = GazeSource::kCorridorAuto;
            win_mode = 0u;
            win_pre_ads = false;
            win_ready = 0u;
        }
#endif

        // Helper: overlay candidate strictly if its canonical rank (smaller enum value) beats win_src,
        // or if #6/#7/#8 post-Corridor arrival/reload threat beats non-urgent medium-urgency audio,
        // or if #6 ReloadCoverThreat preempts an active cold-hold glance (while arrived #7/#8 do NOT clobber it).
        auto try_overlay = [&](GazeSource cand_src, const Proposal& p, bool force_mode = false,
                               std::uint8_t forced_mode = 1u, bool force_pre_ads = false,
                               bool forced_pre_ads = false, bool force_ready = false,
                               std::uint8_t forced_ready = 0u) noexcept {
            if (!proposal_usable(p, eff_eye, is_physical_gaze_source(cand_src))) return;
            const bool beats_medium_or_hold_p1 =
                (win_p1_medium &&
                 (cand_src == GazeSource::kReloadCoverThreat ||
                  cand_src == GazeSource::kUnderFireCoverPeek ||
                  cand_src == GazeSource::kP2VantageSill ||
                  cand_src == GazeSource::kP3TacticalHold)) ||
                (win_hold_glance &&
                 (cand_src == GazeSource::kReloadCoverThreat ||
                  cand_src == GazeSource::kUnderFireCoverPeek));
            if (static_cast<std::uint8_t>(cand_src) < static_cast<std::uint8_t>(win_src) || beats_medium_or_hold_p1) {
                if (win_hold_glance) {
                    finish_hold_glance(st, post.now_ms);
                    win_hold_glance = false;
                }
                win_src = cand_src;
                win_p1_medium = false;
                win_pt = p.pt;
                win_mode = force_mode ? forced_mode : p.look_mode;
                win_pre_ads = force_pre_ads ? forced_pre_ads : p.want_pre_ads;
                win_ready = force_ready ? forced_ready : p.readiness;
                win_check_six = false;
                win_ear_corner = false;
            }
        };

        // Overlay post-Corridor physical / arrival slots in canonical table order:
        // #1 MantleCorridor
        try_overlay(GazeSource::kMantleCorridor, post.mantle_corridor, true, 1u, true, false, true, 0u);
        // #2 ProneAlign
        try_overlay(GazeSource::kProneAlign, post.prone_align, true, 1u, true, false, true, 2u);
        // #2b SatchelLowerHull (WaW anti-tank Phase-4: exempt from rear rules, beats #3/#4/#5!)
#ifndef GAZE_MUTANT_NO_SATCHEL_SLOT
        try_overlay(GazeSource::kSatchelLowerHull, post.satchel_lower_hull, true, 1u, true, false, true, 0u);
#endif
        // #6 ReloadCoverThreat (<= 1,200 ms while tucking/backing into cover)
        if (post.reload_cover_threat.valid && post.reload_cover_ms <= kReloadCoverMaxMs) {
            try_overlay(GazeSource::kReloadCoverThreat, post.reload_cover_threat, true, 1u, true, false, true, 1u);
        }
        // #6b UnderFireCoverPeek (peeking threat direction while ducking/settling behind cover)
        try_overlay(GazeSource::kUnderFireCoverPeek, post.under_fire_cover_peek, true, 1u, true, false, true, 1u);
        // #7 Arrived Vantage refresh
        try_overlay(GazeSource::kP2VantageSill, post.arrived_vantage, true, 1u, false, false, true, 2u);
        // #8 Arrived TacticalHold refresh
        try_overlay(GazeSource::kP3TacticalHold, post.arrived_tactical_hold, true, 1u, false, false, true, 2u);
        // #10 Arrived ObjSectorBreak refresh (blocked if live #3/#4/#5/#9 or < 4 s same-zone cue!)
#ifdef GAZE_MUTANT_OBJ_BREAK_IGNORES_LIVE_THREAT
        try_overlay(GazeSource::kP5bObjSectorBreak, post.arrived_obj_break, true, 1u);
#else
        if (!pre.has_live_threat && !post.recent_same_zone_cue) {
            try_overlay(GazeSource::kP5bObjSectorBreak, post.arrived_obj_break, true, 1u);
        }
#endif
        // #12 Arrived ObjSector refresh
        try_overlay(GazeSource::kP5bObjSector, post.arrived_obj_sector, true, 1u);
        // #14 Tbag (stationary)
        try_overlay(GazeSource::kTbag, post.tbag, true, 1u, true, false, true, 0u);

        // Commit a newly proposed cold-hold glance ONLY if it survived all Stage-2 overlays.
        if (win_hold_glance && pre.p1_hold_glance_starting && !st.hold_glance_active) {
            st.hold_glance_active = true;
            st.hold_glance_pt = win_pt;
            st.hold_glance_pre_ads = win_pre_ads;
            st.hold_glance_yaw_deg = pre.p1_hold_glance_yaw_deg;
            st.hold_glance_until_ms = post.now_ms + pre.p1_hold_glance_dur_ms;
            st.hold_glance_cd_ms = pre.p1_hold_glance_cd_ms;
            st.last_hold_glance_start_ms = post.now_ms;
            ++cnt.hold_glances;
        }

#ifndef GAZE_MUTANT_MED_GLANCE_BURNS_UNDER_HIGHER
        // Commit medium-urgency moving glance timer ONLY when medium-audio actually won both
        // Stage 1 and Stage 2 overlays; expire an already-started glance into cooldown once elapsed or interrupted.
        {
            const std::uint32_t h = static_cast<std::uint32_t>(bot * 131u) ^
                                    (post.focus_change_seq * 2654435761u);
            const std::int32_t cd_ms = kMedGlanceCdMinMs + static_cast<std::int32_t>((h >> 8u) % kMedGlanceCdSpanMs);
            const bool med_won_moving =
                (win_src == GazeSource::kP1FreshAudioOrWhiz) && win_p1_medium && post.moving_in_transit;
            if (med_won_moving) {
                if (st.med_glance_start_ms <= -50000) {
                    st.med_glance_start_ms = post.now_ms;
                    ++cnt.med_glances;
                }
            } else if (st.med_glance_start_ms > -50000) {
                st.med_glance_cd_until_ms = post.now_ms + cd_ms;
                st.med_glance_start_ms = -100000;
            }
        }
#endif

        // #17 Fallback to authoritative post-Corridor corridor_look_pt -> kLookModeAuto
        if (win_src == GazeSource::kCorridorAuto || win_src == GazeSource::kNone) {
            win_src = GazeSource::kCorridorAuto;
            win_mode = 0u;
            win_pre_ads = false;
            win_ready = 0u;
            if (proposal_usable(post.corridor_auto, eff_eye)) {
                win_pt = post.corridor_auto.pt;
            } else if (eff_has_fwd) {
                const float fl = std::hypot(eff_fwd_x, eff_fwd_y);
                if (fl > 0.01f && std::isfinite(fl)) {
                    const float inv = kCloseSanitizeProjDistU / fl;
                    win_pt = Vec3f{eff_eye.x + eff_fwd_x * inv, eff_eye.y + eff_fwd_y * inv, eff_eye.z};
                }
            }
        }

        // Universal close-point sanitizer (<120 u, |dz| <= 45 u -> 240 u at eye.z; physical overlays exempt)
        // + unified bots_pre_ads_move moving Pre-ADS gate.
        const float win_raw_d = finite3(win_pt) ? flat_dist(eff_eye, win_pt) : 0.0f;
        win_pt = sanitize_close_look_pt(win_src, eff_eye, win_pt, eff_has_fwd, eff_fwd_x, eff_fwd_y);
        win_pre_ads = apply_moving_preads_gate(
            win_src, win_pre_ads, post.pre_ads_move_mode, st.moving_preads_latched, post.arrived_at_goal,
            post.sprinting, win_raw_d, post.p5_belief_prob, post.p4_careful_walk);

        // ---- Explicit lost_hold_ms output controlling Tier-3 target_lost_look ----
        std::int32_t lost_hold_ms = -1;
        if (lost_target_now) {
            bool force_break_tier3 = false;
            if (lost_target_rear) {
                if (post.in_cover_retreat) {
#ifndef GAZE_MUTANT_NO_1200MS_RETREAT_CAP
                    if (st.retreat_rear_ms >= kRetreatRearCapMs) {
                        force_break_tier3 = true;
                        win_rear_cap = true;
                        ++cnt.retreat_caps;
                    }
#endif
                } else {
                    // Reject rear lost target during transit even when lost.look == false!
                    if (!post.lost_look_active ||
                        post.target_no_trace_ms > kLostTransitMaxMs ||
                        post.target_dist_u > kLostTransitMaxDistU) {
                        force_break_tier3 = true;
                        win_rear_cap = true;
                    }
                }
            }
            if (force_break_tier3 && post.min_lost_hold_ms <= 0) {
#ifndef GAZE_MUTANT_NO_LOST_HOLD_ZERO
                lost_hold_ms = 0;
                ++cnt.lost_hold_zero_breaks;
#endif
            } else if (post.min_lost_hold_ms > 0) {
                lost_hold_ms = post.min_lost_hold_ms;
            } else if (post.target_no_trace_ms > kLostHoldOverrideMs &&
                       (win_src == GazeSource::kP0DamageTurn ||
                        (win_src == GazeSource::kP1FreshAudioOrWhiz && !win_p1_medium) ||
                        win_src == GazeSource::kLostSightEdge)) {
                lost_hold_ms = kLostHoldOverrideMs;
#ifndef GAZE_MUTANT_NO_2500MS_ARRIVED_YIELD
            } else if (post.arrived_at_goal && post.target_no_trace_ms > kLostArrivedYieldMs &&
                       (post_arrived_hold ||
                        win_src == GazeSource::kP2VantageSill ||
                        win_src == GazeSource::kP3TacticalHold ||
                        win_src == GazeSource::kP5bObjSectorBreak ||
                        win_src == GazeSource::kP5bObjSector)) {
                lost_hold_ms = kLostArrivedYieldMs;
#endif
            }
        }

        // ---- Tier-4 Fixation Break (gaze_urgent_break) ----
        const float new_yaw = yaw_deg_to(post.origin, win_pt);
        const bool is_urgent_src = (win_src == GazeSource::kP0DamageTurn ||
                                    (win_src == GazeSource::kP1FreshAudioOrWhiz && !win_p1_medium) ||
                                    win_src == GazeSource::kLostSightEdge ||
                                    win_src == GazeSource::kReloadCoverThreat ||
                                    win_src == GazeSource::kUnderFireCoverPeek);
        const bool switched_src = (win_src != st.prev_source);
        const bool seq_bumped = (post.focus_change_seq != st.prev_focus_seq);
        const bool big_moving_shift = switched_src && (post.speed_2d > kUrgentBreakSpeedU) &&
                                      st.has_prev_look_yaw &&
                                      (angle_diff_deg(new_yaw, st.prev_look_yaw_deg) > kUrgentBreakAngleDeg);
#ifdef GAZE_MUTANT_HOLD_GLANCE_NO_RETURN_BREAK
        const bool hold_glance_edge = win_hold_glance && !st.prev_hold_glance;
#else
        const bool hold_glance_edge = (win_hold_glance != st.prev_hold_glance);
#endif
#ifdef GAZE_MUTANT_NO_URGENT_BREAK
        (void)is_urgent_src;
        (void)seq_bumped;
        (void)big_moving_shift;
        (void)hold_glance_edge;
        const bool urgent_break = false;
#else
        const bool urgent_break = (is_urgent_src && switched_src) || seq_bumped || big_moving_shift || hold_glance_edge;
#endif
        if (urgent_break) ++cnt.urgent_breaks;

        st.prev_source = win_src;
        st.prev_look_yaw_deg = new_yaw;
        st.has_prev_look_yaw = true;
        st.prev_focus_seq = post.focus_change_seq;
        st.prev_hold_glance = win_hold_glance;

        out.source = win_src;
        out.look_pt = win_pt;
        out.look_mode = win_mode;
        out.want_pre_ads = win_pre_ads;
        out.readiness = win_ready;
        out.want_check_six_slow = win_check_six;
        out.rear_capped = win_rear_cap;
        out.ear_held_corner = win_ear_corner;
        out.lost_hold_ms = lost_hold_ms;
        out.gaze_urgent_break = urgent_break;

        out.attn_focus = make_focus_out(win_src, win_pt, win_mode, win_pre_ads, win_ready, win_ear_corner);
        // Physical-alignment overlays (#0/#1/#2/#2b/#14) own the look angle without wiping the
        // underlying tactical AttentionFocus (Eyes readiness & AmbushProne watch_yaw continuity).
        if (out.attn_focus.winner == botattn::Priority::kNone &&
            pre.attn_focus.winner != botattn::Priority::kNone &&
            (win_src == GazeSource::kScriptHard || win_src == GazeSource::kMantleCorridor ||
             win_src == GazeSource::kProneAlign || win_src == GazeSource::kSatchelLowerHull ||
             win_src == GazeSource::kTbag)) {
            out.attn_focus = pre.attn_focus;
        }
        return out;
    }

private:
    std::array<SlotState, kMaxSlots> slots_{};
};

}  // namespace botgaze
