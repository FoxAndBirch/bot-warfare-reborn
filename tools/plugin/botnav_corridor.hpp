#pragma once
// botnav_corridor.hpp -- Stage 4B 50 ms pure engine-free C++20 Native Corridor -> FastMoveSlot Stepper
// (corridor stepper & movement safety locks).
//
// Zero Windows/IW5 headers, zero heap allocations on hot step_bot() path, pure LF, MSVC /O2 /W4 /WX,
// float32 x87check-clean arithmetic. Zero ABI changes to bottickfix.dll / bot_body_abi.hpp / fast_move_abi.hpp.
//
// Enforces all 4 mandatory pre-build safety locks + glass melee + step_ladder:
// Fail-closed corridor_enabled gate (bots_native_body && bots_native_corridor && bots_fast_move && fm_armed).
// Single-frame (50 ms) FM_FLAG_JUMP rising-edge pulse & safe ladder climb target (origin + 64 * in_dir,
//            never bare top_x/y which collapses < 1 u or flips 180 deg at ladder top).
// Explicit 0-based GSC stance_pref (0..2) -> 1-based area_stance (1..3) normalization before max.
// Braking arrival gate: drop sprint <= 96 u; inside radius set FM_OFF while keeping kGoalStatusMoving (1)
//            until on_ground && vel_sq <= 1.0f && dist2d <= radius (up to 350 ms), THEN emit kGoalStatusArrived (2).
// Breakable glass (link_kind == 2, !has_target && !hold_fire_hands) emits VIEW_COMBAT_AIM
//            combat_btn_active=1 + hold_mask=0 + pulse_mask=kCombatBtnMelee + melee_lunge_ent=0x7ff + kBodyFlagGlassAhead;
//            explicit StepKind enum separates STEP_GROUND (-18..18 u) from STEP_LADDER_BAILOUT (on_ladder only);
//            yields FM_OFF during active combat strafe (has_target && !link_active && !fm_tail_active).

#include "bot_body_abi.hpp"
#include "botnav_body_planner.hpp"
#include "fast_move_abi.hpp"

#include <array>
#include <cmath>
#include <cstdint>

namespace botcorridor {

using Vec3f = botbody::Vec3f;

constexpr uint32_t kMaxSlots = botbody::kBotBodyMaxSlots;  // 18
constexpr uint32_t kMaxAvoidLinks = 8u;
constexpr int32_t  kAvoidLinkTtlMs = 20000;
constexpr int32_t  kMateLinkAvoidTtlMs = 3500;  // short 3.5 s temporary teammate-occupied link detour (NOT 20 s!)
constexpr int32_t  kMantleCombatAbortAvoidMs = 4000;  // 4 s avoid when aborting mantle on live target_visible
constexpr int32_t  kLinkTimeoutMs = 3500;
constexpr int32_t  kLadderStallMs = 2500;
constexpr int32_t  kDropStallMs = 1200;
constexpr int32_t  kBrakeMaxMs = 350;
constexpr int32_t  kOffGroundWedgeReplanMs = 500;
constexpr int32_t  kStuckReplanMs = 1500;
constexpr int32_t  kStuckFailMs = 3000;
constexpr int32_t  kMaxReplans = 3;
constexpr float    kBiasMinDist = 64.0f;   // fight legs: no bias this close to the target
constexpr int32_t  kImpromptuAirFailsafeMs = 1000;
constexpr int32_t  kPostUpwardClimbGuardMs = 5000;
constexpr uint32_t kPmProne  = 0x1u;       // pm_flags: prone
constexpr uint32_t kPmCrouch = 0x2u;       // pm_flags: ducked
constexpr uint32_t kPmFrozen = 0x800u;     // pm_flags: freezecontrols
// mover_memory: after this long at kWalkSpeed or faster on a ground walk, the stuck replans start again at 0 (proposed).
constexpr int32_t  kWalkResetMs = 2000;
constexpr float    kWalkSpeed = 20.0f;

// Matches botnav_poly.hpp::LinkKind exactly (plus 9 = ladder bailout)
enum LinkKind : uint32_t {
    LINK_NONE        = 0u,
    LINK_DROP        = 1u,
    LINK_PANE        = 2u,
    LINK_MANTLE      = 3u,
    LINK_LADDER      = 4u,
    LINK_CATCH       = 5u,
    LINK_JUMP        = 6u,
    LINK_RUNJUMP     = 7u,
    LINK_RUNOFF      = 8u,
    LINK_LADDER_BAIL = 9u,
};

// Explicit step classifier: ground step-ups (18..18 u) NEVER alias ladder bailout!
enum StepKind : uint32_t {
    STEP_NONE           = 0u,
    STEP_GROUND         = 1u,
    STEP_DROP           = 2u,
    STEP_LADDER_BAILOUT = 3u,
};

// Matches fmglue::kFlag* bitmask in botnav_fastmove_glue.inl:41-46
constexpr uint32_t kFmFlagSprint = 0x01u;
constexpr uint32_t kFmFlagCrouch = 0x02u;
constexpr uint32_t kFmFlagProne  = 0x04u;
constexpr uint32_t kFmFlagCombat = 0x08u;
constexpr uint32_t kFmFlagLink   = 0x10u;
constexpr uint32_t kFmFlagJump   = 0x20u;

// Matches botnav::poly::kMetaLadderCatch
constexpr uint32_t kMetaFlagLadderCatch = 0x02u;

enum MoveAction : uint32_t {
    MOVE_FM_OFF     = 0u,
    MOVE_SET_TARGET = 1u,
    MOVE_BPR_HOLD   = 2u,  // active BPR1 program owns FastMoveSlot; do NOT call set_target/fm_off
};

enum BprPollResult : uint32_t {
    BPR_IDLE     = 0u,
    BPR_APPROACH = 1u,
    BPR_TAIL     = 2u,
    BPR_DONE_OK  = 3u,
    BPR_FAILED   = 4u,
};

struct RoutePlanResult {
    bool found = false;
    bool deferred = false;  // true when pg_budget deferred A* for this frame (retry next frame, not bad_path!)
};

enum NextKind : uint32_t {
    NEXT_NONE      = 0u,
    NEXT_DONE      = 1u,
    NEXT_WALK      = 2u,
    NEXT_LINK      = 3u,
    NEXT_OFF_ROUTE = 4u,
};

struct NextStep {
    NextKind kind = NEXT_NONE;
    Vec3f    point{};          // walk: steer corner; link: takeoff point
    Vec3f    land{};           // link: landing point
    int32_t  area_stance = 1;  // 1=stand, 2=crouch, 3=prone (botnav_poly.hpp 1-based!)
    uint32_t link_id = 0u;
    uint32_t link_kind = LINK_NONE;
    float    yaw = 0.0f;
    float    vmin = 0.0f;
    float    vmax = 0.0f;
    float    runup = 0.0f;
    bool     has_meta = false;
    uint32_t meta_flags = 0u;
    float    norm_x = 0.0f;
    float    norm_y = 0.0f;
    float    top_x = 0.0f;
    float    top_y = 0.0f;
    float    catch_z = 0.0f;
    bool     has_look_ahead = false;
    Vec3f    look_ahead{};
    bool     landing_mate_blocked = false;  // slow/stationary teammate occupies mantle/ladder landing
};

struct CorridorCallbacks {
    RoutePlanResult (*plan_route)(int bot_ent, const Vec3f& start, const Vec3f& goal,
                                  const uint32_t* avoid_links, uint32_t avoid_count,
                                  int32_t health, void* user) = nullptr;
    NextStep (*query_next)(int bot_ent, const Vec3f& pos, const Vec3f& vel, void* user) = nullptr;
    bool (*is_glass_broken)(uint32_t link_id, const Vec3f& take, const Vec3f& land, void* user) = nullptr;
    bool (*bpr_try_arm)(int bot_ent, uint32_t link_id, int32_t health, void* user) = nullptr;
    BprPollResult (*bpr_poll)(int bot_ent, void* user) = nullptr;
    void (*bpr_abort)(int bot_ent, const char* why, void* user) = nullptr;
    bool (*is_point_walkable)(const Vec3f& pt, void* user) = nullptr;
    int32_t (*query_point_stance)(const Vec3f& pt, void* user) = nullptr;
    void* user = nullptr;
};

struct CorridorIn {
    int32_t  now_ms = 0;
    bool     alive = false;
    bool     remote_or_dead = false;
    bool     corridor_enabled = false;  // native_body && native_corridor && fast_move && fm_armed

    uint32_t goal_active = 0u;          // 0=idle/hold, 1=move, 2=frozen
    uint32_t goal_seq = 0u;             // monotonic ticket seq (body_goal_v2 arg 12)
    Vec3f    goal_pos{};
    float    goal_radius = 32.0f;
    float    urgency_01 = 0.5f;
    int32_t  stance_pref = 0;           // GSC 0-based (0=stand, 1=crouch, 2=prone)
    int32_t  pace_pref = 1;             // 0=walk, 1=sprint, 2=careful

    Vec3f    origin{};
    Vec3f    velocity{};
    Vec3f    viewangles{};              // pitch, yaw, roll
    uint32_t pm_flags = 0u;             // 0x1 prone, 0x2 crouch, 0x4 mantle, 0x8 ladder, 0x4000 sprint
    bool     on_ground = true;
    float    max_walk_speed = 190.0f;
    float    max_sprint_speed = 285.0f;
    int32_t  health = 100;

    bool     has_target = false;        // live enemy from Eyes
    bool     hold_fire_hands = false;   // GSC HANDS owns trigger/melee
    bool     fm_tail_active = false;    // FastMoveSlot in FM_TAIL
    bool     combat_strafe_yield = true;
    bool     kill_tail_yield = false;   // active firing kill_tail yields ground walk (OrderWhy::kYieldFight)

    // For fight legs (botnav_fight_legs.hpp). With these defaults, nothing changes.
    bool     hold_links = false;        // don't start a new link: stop before it and report link_next
    Vec3f    bias{};                    // a flat offset for a ground walk, used only where it's walkable
    bool     replan_free = false;       // the bot may be off its route: its next off-route replan doesn't count

    // Frozen-player stall guard: the stuck clock stands still while the game has frozen the player (kPmFrozen). Off,
    // it runs on during the countdown, as before.
    bool     hold_frozen_clock = false;

    // Blocker fairness mask: the players whose stalled bot can be in this bot's way, one bit for each number
    // (botnav_block_mask.hpp). The default is everybody, as before.
    uint64_t block_mask = ~0ull;

    // Goal-flip stability (2.1a): a new goal waits while a link
    // moves the body, failed links are remembered across goals, and stuck and off-route replans are counted apart. Off,
    // nothing changes.
    bool     mover_memory = false;

    // Goal-flip stability (2.1c/d, botnav_go_around.hpp). With these defaults, nothing changes.
    bool     go_around_on = false;      // turns off old 22 u sidestep and 0.75 s plain-walk jam replan (keeps link jam)
    bool     pause_stuck_clock = false; // holds stuck_ref_ms during a facing-each-other wait (kHold with pause_clock)
    bool     go_around_walk = false;    // go_around owns the legs in kWalk: off-route during detour doesn't drop route

    // Drop-link fix: tighter Z landing gate for LINK_DROP/LINK_RUNOFF (prevents false-complete on
    // <=40 u ledges and completes from PHASE_APPROACH at bottom) + 1.2 s ground-stall bailout. Off, nothing changes.
    bool     drop_fix = false;

    // Immediate non-penalized replan (fresh go_around no_fit detour & mid-walk E_vis jump). Off, nothing changes.
    bool     force_replan_free = false;

    // hard exemption: true during first 5 s round-start spawn rush or on Infected survivor fortresses.
    // Skips temporary occupied-landing / teammate-jam link avoidance.
    bool     mate_detour_exempt = false;

    // strictly live visible enemy (in.has_target && in.target_visible — NEVER stale lost-sight!).
    // Aborts LINK_MANTLE approach/retries immediately when !on_mantle so bot backs up & shoots from range.
    bool     target_visible = false;

    // narrow-stairway 750 ms jam-net bypass on go_around no_fit + proactive teammate bend target.
    bool     go_around_no_fit = false;
    bool     has_avoid_bend = false;
    Vec3f    avoid_bend_pt{};
    bool     avoid_bend_keep_route = false;

    // (navmesh stance): opt-in proximity-gated crouch & link-stance preservation.
    // Default false -> 100% bit-identical to legacy when OFF.
    bool     late_crouch = false;
    bool     link_stance_fix = false;

    // Tall jump-mantle facing, fatigue, close-takeoff & anti-hop fix.
    // Default false preserves legacy behavior for callers that opt out.
    int32_t  pm_time_ms = 0;            // ps+0x08 pm_time ms (jump_slowdown countdown when pm_flags & 0x2000)
    bool     mantle_fix = false;
    float    eye_offset_z = 60.0f;      // Stance-matched eye height above origin.z (stand ~60, crouch ~40, prone ~11)
#ifdef BOTNAV_GAME_T4
    // Preserve stuck_ref_ms/stuck_ref_pos across goal_seq retargets when displaced < 22 u
    // (stops 0.4-2.0 s script refreshes from resetting the 3.0 s stuck clock). Default false.
    bool     preserve_stall_on_retarget = false;
#endif
};

// Why the mover gave its order, and why it asked for a route (diagnostic trace). Output only:
// CorridorStepper::trace() gives each bot's last step. The mover never reads any of it, and no decision may use it. The
// glue turns it into the black box's rules. It isn't part of CorridorOut, because the recordings save that field by field.
enum class OrderWhy : uint8_t {
    kNone, kNoGoal, kArrived, kBrake, kYieldFight, kHeldLink, kWaitRoute, kWaitReplanOffRoute, kWaitReplanStall,
    kWaitReplanJam, kWaitReplanLink, kBadPath, kNoCase, kWalk, kWalkStraight, kSidestepBlock, kBias, kLink, kProgram,
    kLadder, kImpromptuAir, kCount
};
enum class PlanWhy : uint8_t {
    kNone, kNewGoal, kLinkFailed, kOffRoute, kStall, kJam, kGoalInAir, kJumpFailsafe, kDeferredAgain, kCount
};
enum class BadPathWhy : uint8_t { kNone, kNoRoute, kOffRoute, kStill, kReplansUsed, kCount };

// Why the route was dropped, so why the next one is asked for.
struct PlanCause {
    PlanWhy  why = PlanWhy::kNone;
    uint32_t link_id = 0u;       // kLinkFailed
    int32_t  still_ms = 0;       // kStall, kJam: how long without 8 units of progress, and the limit
    int32_t  limit_ms = 0;
    int32_t  replans = 0;        // kOffRoute: this goal's replans, also this one if it counts
    bool     free = false;       // kOffRoute: it doesn't count (fight legs)
    int      block = -1;         // kJam: the bot in its way
};

// What the arrival check compared.
struct ArriveValues {
    float   dist = 0.0f, dz = 0.0f, radius = 0.0f, dz_limit = 0.0f, speed = 0.0f;
    bool    ground = false;
    int32_t brake_ms = 0;
};

// Why it gave up on a goal, and what it compared. -1: not compared.
struct BadPathValues {
    BadPathWhy why = BadPathWhy::kNone;
    int32_t    still_ms = -1;          // kStill, kReplansUsed: how long without 8 units of progress, and the limit
    int32_t    still_limit_ms = -1;
    int32_t    replans = -1;           // all but kNoRoute: this goal's replans, and the limit
    int32_t    replans_limit = -1;
    bool       stall_replan = false;   // kStill, kReplansUsed: no progress since an early replan for a stall or a jam
};

struct StepTrace {
    OrderWhy     order = OrderWhy::kNone;
    PlanCause    plan{};             // why it asked for a route in this step, kNone if it didn't
    PlanCause    replan{};           // kWaitReplan...: why it will ask for one in the next step
    BadPathValues bad_path{};        // kBadPath (as when it gave up)
    ArriveValues arrive{};           // kBrake, kArrived (as when it arrived), kWalkStraight (distances and radius)
    int          block = -1;         // the bot that find_blocking_slot() found in this step, also if it did nothing
    Vec3f        block_at{};         // where the mover thought that bot was: its place at its own last step
    int          side = 0;           // kSidestepBlock: 1 or -1
    uint32_t     link_id = 0u;       // kLink, kProgram, kHeldLink
    uint32_t     link_kind = 0u;
    uint32_t     link_phase = 0u;    // kLink
    uint32_t     next_kind = 0u;     // kNoCase
    int32_t      air_ms = 0;         // kImpromptuAir
};

struct CorridorOut {
    uint32_t   goal_status = botbody::kGoalStatusIdle;
    uint32_t   body_flags = 0u;
    uint32_t   link_kind = LINK_NONE;
    StepKind   step_kind = STEP_NONE;
    MoveAction move_action = MOVE_FM_OFF;
    Vec3f      move_target{};
    uint32_t   move_flags = 0u;

    // Hard view lock (FLAG_LADDER_CATCH 1-tick snap, ladder climb pitch, mantle facing)
    bool       hard_lock_view = false;
    float      hard_lock_pitch = 0.0f;
    float      hard_lock_yaw = 0.0f;

    // Breakable glass melee trigger (applied via apply_glass_melee_override)
    bool       want_glass_melee = false;
    Vec3f      glass_aim_pt{};

    // Tier 4 corridor look-ahead point (chest height)
    bool       has_corridor_look = false;
    Vec3f      corridor_look_pt{};
    bool       mantle_look_active = false;  // non-combat mantle facing (below live combat, above lost-sight/Tier-4 overrides)

    // Impromptu Jump-Arc mid-air state
    bool       impromptu_air_active = false;
    bool       impromptu_want_midair_ads = false;

    // hold_links stopped it before a link. It stays set while the bot yields in a fight, until the route is asked again
    // and the next step isn't a link, or the goal changes.
    bool       link_next = false;
};

struct CorridorStats {
    uint64_t steps = 0;
    uint64_t plans = 0;
    uint64_t defers = 0;
    uint64_t arrivals = 0;
    uint64_t bad_paths = 0;
    uint64_t bpr_arms = 0;
    uint64_t bpr_ok = 0;
    uint64_t bpr_fails = 0;
    uint64_t proc_links = 0;
    uint64_t proc_ok = 0;
    uint64_t proc_fails = 0;
    uint64_t glass_melees = 0;
    uint64_t avoid_adds = 0;
    uint64_t strafe_yields = 0;
    uint64_t stuck_replans = 0;
    uint64_t impromptu_jumps = 0;
    uint64_t impromptu_ok = 0;
    uint64_t impromptu_failsafes = 0;
    uint64_t held_links = 0;            // steps that stopped before a link (hold_links)
    uint64_t biased_walks = 0;
    uint64_t free_replans = 0;

    // mover_memory only. A waiting goal is one that came while a link moved the body. Its time is from the first such
    // goal to the first step after the link ended. Links cut short (death, no goal, remote seat) aren't in it. "Back":
    // the latest goal was the other way.
    uint64_t goal_waits = 0;            // new goals that waited
    uint64_t goal_wait_links = 0;       // links that ended with a goal waiting
    uint64_t goal_wait_ms = 0;
    uint64_t goal_wait_worst_ms = 0;
    uint64_t goal_wait_back = 0;
    uint64_t goal_wait_back_ms = 0;
    uint64_t retries_without_older = 0; // requests without the links that failed for earlier goals
    uint64_t forgot_older = 0;          // of those, the ones that found a route
    uint64_t mate_link_detours = 0;     // short 3.5 s detours triggered by occupied mantle/ladder landing
    uint64_t mantle_combat_aborts = 0;  // LINK_MANTLE aborts on live target_visible
};

namespace detail {

inline float dist2d_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

inline float dist2d(const Vec3f& a, const Vec3f& b) noexcept {
    return std::sqrt(dist2d_sq(a, b));
}

inline float dist3d_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

inline float speed2d_sq(const Vec3f& v) noexcept {
    return v.x * v.x + v.y * v.y;
}

inline float speed3d_sq(const Vec3f& v) noexcept {
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

inline float yaw_deg_of(float dx, float dy) noexcept {
    return fastmove::angle_clamp_180(std::atan2(dy, dx) * fastmove::kRad2Deg);
}

inline void yaw_to_dir(float yaw_deg, float& ox, float& oy) noexcept {
    const float rad = yaw_deg * fastmove::kDeg2Rad;
    ox = std::cos(rad);
    oy = std::sin(rad);
}

// Explicit step classifier: ground step-ups (18..0 u) NEVER trigger ladder bailout!
inline StepKind classify_step(bool on_ladder, float from_z, float to_z) noexcept {
    const float drop = from_z - to_z;  // positive = dropping down; negative = stepping up
#ifdef CORRIDOR_MUTANT_GROUND_STEP_AS_LADDER
    // Negative mutant: reproduces legacy bug (drop < 0 misclassified as ladder bailout!)
    if (on_ladder || drop < 0.0f) return STEP_LADDER_BAILOUT;
#else
    if (on_ladder) return STEP_LADDER_BAILOUT;
#endif
    if (drop > 18.0f) return STEP_DROP;
    return STEP_GROUND;
}

// normalize GSC 0-based stance_pref (0=stand,1=crouch,2=prone) -> 1-based (1..3) before max
inline int32_t resolve_effective_stance(int32_t area_stance_1based, int32_t gsc_stance_pref_0based) noexcept {
    const int32_t area_s = (area_stance_1based >= 1 && area_stance_1based <= 3) ? area_stance_1based : 1;
    const int32_t pref_clamped = (gsc_stance_pref_0based < 0) ? 0 : (gsc_stance_pref_0based > 2 ? 2 : gsc_stance_pref_0based);
#ifdef CORRIDOR_MUTANT_STANCE_OFF_BY_ONE
    // Negative mutant: skips +1 normalization so GSC crouch (1) is swallowed by area stand (1)!
    const int32_t pref_s = pref_clamped;
#else
    const int32_t pref_s = pref_clamped + 1;
#endif
    return (area_s > pref_s) ? area_s : pref_s;
}

inline uint32_t stance_to_fm_flags(int32_t eff_stance_1based) noexcept {
    if (eff_stance_1based >= 3) return kFmFlagProne;
    if (eff_stance_1based == 2) return kFmFlagCrouch;
    return 0u;
}

}  // namespace detail

// Apply breakable-glass melee override onto BotBodySlot
// with ZERO bottickfix.dll edits! Emits VIEW_COMBAT_AIM + combat_btn_active=1 + hold_mask=0 +
// pulse_mask=kCombatBtnMelee + melee_lunge_ent=kEntityNumNone while aiming at glass_aim_pt.
inline bool apply_glass_melee_override(const CorridorOut& co, const Vec3f& eye,
                                       botbody::BotBodySlot& slot, uint32_t& io_pulse_gen) noexcept {
    if (!co.want_glass_melee) return false;
    float gp = 0.0f, gy = 0.0f;
    botbody::planner_detail::vec_to_angles(botbody::planner_detail::v3_sub(co.glass_aim_pt, eye), gp, gy);
#ifdef CORRIDOR_MUTANT_GLASS_WRONG_TIER
    // Negative mutant: emits VIEW_NONCOMBAT_LOOK so botnav_aim_curve.hpp:381 drops the melee pulse!
    slot.aim_plan.view_tier = botbody::VIEW_NONCOMBAT_LOOK;
#else
    slot.aim_plan.view_tier = botbody::VIEW_COMBAT_AIM;
#endif
    slot.aim_plan.hard_snap = 0u;
    slot.aim_plan.target_pitch = gp;
    slot.aim_plan.target_yaw = gy;
    slot.aim_plan.target_vel_pitch = 0.0f;
    slot.aim_plan.target_vel_yaw = 0.0f;
    slot.aim_plan.sway_amp_p = 0.0f;
    slot.aim_plan.sway_amp_y = 0.0f;
    ++io_pulse_gen;
    slot.btn_cmd.combat_btn_active = 1u;
    slot.btn_cmd.hold_mask = 0u;
    slot.btn_cmd.pulse_gen = io_pulse_gen;
    slot.btn_cmd.pulse_mask = botbody::kCombatBtnMelee;
    slot.btn_cmd.melee_lunge_ent = botbody::kEntityNumNone;
    return true;
}

class CorridorStepper {
public:
    CorridorStepper() { on_map_init(); }

    void on_map_init() noexcept {
        for (uint32_t i = 0; i < kMaxSlots; ++i) {
            slots_[i] = SlotState{};
        }
        stats_ = CorridorStats{};
    }

    void on_round() noexcept {
        for (uint32_t i = 0; i < kMaxSlots; ++i) {
            slots_[i] = SlotState{};
        }
    }

    void on_player_spawn(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return;
        slots_[static_cast<std::size_t>(bot_ent)] = SlotState{};
    }

    void on_player_disconnect(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return;
        slots_[static_cast<std::size_t>(bot_ent)] = SlotState{};
    }

    const CorridorStats& stats() const noexcept { return stats_; }

    bool is_impromptu_air(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return false;
        return slots_[static_cast<std::size_t>(bot_ent)].link_phase == PHASE_IMPROMPTU_AIR;
    }

    // Abort an active link cleanly without charging proc_fails or adding to avoid_links.
    // When a BPR1 program is active and callbacks are supplied, tears down the native program via bpr_abort.
    void abort_active_link(int bot_ent, const CorridorCallbacks* cb = nullptr, const char* why = "evade") noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        if (s.bpr_active && cb && cb->bpr_abort) {
            cb->bpr_abort(bot_ent, why ? why : "evade", cb->user);
        }
        s.bpr_active = false;
        s.link_phase = PHASE_NONE;
        s.link_start_ms = 0;
        s.jump_pulsed = false;
        s.last_jump_pulse_ms = -10000;
        s.jump_retries = 0u;
        s.glass_last_pulse_ms = -1;
        s.glass_wait_start_ms = -1;
        s.drop_stall_pos = Vec3f{};
        s.drop_stall_ms = -1;
        s.mantle_exec_start_ms = -1;
        s.mantle_last_exec_ms = -1;
        s.mantle_fatigue_wait_ms = 0;
    }

    // For the black box only: what this bot's last step_bot() call wrote down. Empty for a number that's no slot. Read
    // it right after that call: map starts, rounds, spawns and disconnects don't clear it.
    const StepTrace& trace(int bot_ent) const noexcept {
        static const StepTrace kEmpty{};
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return kEmpty;
        return traces_[static_cast<std::size_t>(bot_ent)];
    }

    // For the black box only: the flag that other bots' sidesteps look at, as of this bot's last step.
    bool is_stalled(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return false;
        return slots_[static_cast<std::size_t>(bot_ent)].is_stalled;
    }

    // Read-only query: true for 5000 ms after completing an upward ladder or catch climb (>48 u rise).
    bool recent_upward_climb(int bot_ent, int32_t now_ms) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return false;
        const int32_t done_ms = slots_[static_cast<std::size_t>(bot_ent)].last_upward_climb_done_ms;
        if (done_ms < 0) return false;
        const int32_t dt = now_ms - done_ms;
        return dt >= 0 && dt <= kPostUpwardClimbGuardMs;
    }

    // W4 read-only stall duration query for teammate-blocked signal tracking (const: zero replay side effects).
    int32_t stuck_elapsed_ms(int bot_ent, int32_t now_ms) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return 0;
        const auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        if (!s.has_goal || s.arrived || s.bad_path || s.link_phase != PHASE_NONE || s.bpr_active) return 0;
        const int32_t dt = now_ms - s.stuck_ref_ms;
        return (dt > 0) ? dt : 0;
    }

    // Arm PHASE_IMPROMPTU_AIR latch: exempts mid-air flight from
    // kStepZ=18 u snap fallback & Combat Strafe Yield, pulses kFmFlagJump on frame 1 ONLY (cleared
    // frame 2+), and enforces a hard 1000 ms failsafe.
    bool arm_impromptu_air(int bot_ent, const Vec3f& land, int32_t now_ms,
                           bool want_sprint = true, bool want_midair_ads = false) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return false;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        if (s.bpr_active || s.link_phase != PHASE_NONE) return false;
        s.link_phase = PHASE_IMPROMPTU_AIR;
        s.impromptu_land = land;
        s.impromptu_start_ms = now_ms;
        s.impromptu_sprint = want_sprint;
        s.impromptu_midair_ads = want_midair_ads;
        s.impromptu_jump_pulsed = false;
        s.impromptu_left_ground = false;
        s.impromptu_air_frames = 0u;
        ++stats_.impromptu_jumps;
        return true;
    }

    // Main 50 ms corridor stepper entry (zero heap allocations).
    CorridorOut step_bot(int bot_ent, const CorridorIn& in, const CorridorCallbacks& cb) noexcept;

private:
    enum LinkPhase : uint32_t {
        PHASE_NONE          = 0u,
        PHASE_BACKTRACK     = 1u,
        PHASE_APPROACH      = 2u,
        PHASE_EXECUTE       = 3u,
        PHASE_LADDER_RIDE   = 4u,
        PHASE_IMPROMPTU_AIR = 5u,
    };

    struct AvoidEntry {
        uint32_t link_id = 0u;
        int32_t  until_ms = 0;
        bool     older = false;             // mover_memory: it failed for an earlier goal
    };

    struct SlotState {
        bool       has_goal = false;
        uint32_t   goal_seq = 0u;
        Vec3f      goal_pos{};
        bool       route_valid = false;
        bool       arrived = false;
        bool       bad_path = false;
        bool       braking = false;
        bool       route_done_brake = false;
        int32_t    brake_start_ms = 0;

        bool       bpr_active = false;
        LinkPhase  link_phase = PHASE_NONE;
        NextStep   active_link{};
        int32_t    link_start_ms = 0;
        bool       jump_pulsed = false;
        bool       link_left_ground = false;
        int32_t    last_jump_pulse_ms = -10000;
        uint8_t    jump_retries = 0u;
        int32_t    glass_last_pulse_ms = -1;
        int32_t    glass_wait_start_ms = -1;
        int32_t    last_upward_climb_done_ms = -100000;
        int32_t    ladder_stall_ms = 0;
        float      ladder_last_z = 0.0f;
        Vec3f      drop_stall_pos{};
        int32_t    drop_stall_ms = -1;
        int32_t    mantle_exec_start_ms = -1;
        int32_t    mantle_last_exec_ms = -1;
        int32_t    mantle_fatigue_wait_ms = 0;

        // PHASE_IMPROMPTU_AIR latch state
        Vec3f      impromptu_land{};
        int32_t    impromptu_start_ms = 0;
        bool       impromptu_sprint = true;
        bool       impromptu_midair_ads = false;
        bool       impromptu_jump_pulsed = false;
        bool       impromptu_left_ground = false;
        uint32_t   impromptu_air_frames = 0u;

        Vec3f      stuck_ref_pos{};
        int32_t    stuck_ref_ms = 0;
        bool       stuck_replanned = false;
        int32_t    replan_count = 0;
        bool       replan_free = false;     // the next off-route replan doesn't count (fight legs)
        bool       link_held = false;       // hold_links stopped it before a link

        // mover_memory. Off, all of these stay as they are here, except that link_older and walk_from_ms are only reset.
        int32_t    stuck_replans = 0;         // replan_count is then only for off-route replans
        int32_t    walk_from_ms = -1;         // when its normal walk began, -1 if its last step wasn't one
        bool       link_older = false;        // the active link is for an earlier goal
        bool       ask_without_older = false; // its next request leaves out the links that failed for earlier goals
        int32_t    goal_wait_from_ms = -1;    // when the first goal that waits for the active link came, -1 if none
        bool       goal_wait_back = false;    // the latest one is the other way

        // Only for StepTrace. No decision reads these.
        PlanCause    next_plan{PlanWhy::kNewGoal};  // why the next route is asked for
        bool         plan_put_off = false;          // the last request was put off
        BadPathValues gave_up_with{};
        ArriveValues arrived_with{};

        // Live per-slot motion/stall state for anti-traffic-jam sidestepping
        Vec3f      last_origin{};
        int32_t    last_step_ms = -10000;
        float      speed_2d = 0.0f;
        bool       is_stalled = false;

        std::array<AvoidEntry, kMaxAvoidLinks> avoid_links{};
        uint32_t   avoid_count = 0u;
    };

    static void reset_active_goal(SlotState& s) noexcept {
        s.has_goal = false;
        s.route_valid = false;
        s.arrived = false;
        s.bad_path = false;
        s.braking = false;
        s.route_done_brake = false;
        s.brake_start_ms = 0;
        s.bpr_active = false;
        s.link_phase = PHASE_NONE;
        s.impromptu_jump_pulsed = false;
        s.impromptu_left_ground = false;
        s.impromptu_air_frames = 0u;
        s.jump_pulsed = false;
        s.link_left_ground = false;
        s.last_jump_pulse_ms = -10000;
        s.jump_retries = 0u;
        s.glass_last_pulse_ms = -1;
        s.glass_wait_start_ms = -1;
        s.drop_stall_pos = Vec3f{};
        s.drop_stall_ms = -1;
        s.mantle_exec_start_ms = -1;
        s.mantle_last_exec_ms = -1;
        s.mantle_fatigue_wait_ms = 0;
        s.replan_count = 0;
        s.stuck_replanned = false;
        s.replan_free = false;
        s.link_held = false;
        s.next_plan = PlanCause{PlanWhy::kNewGoal};
        s.plan_put_off = false;
        s.gave_up_with = BadPathValues{};
        s.arrived_with = ArriveValues{};
        s.stuck_replans = 0;
        s.walk_from_ms = -1;
        s.link_older = false;
        s.ask_without_older = false;
        s.goal_wait_from_ms = -1;
        s.goal_wait_back = false;
    }

    // mover_memory: is the active link moving the body? It is on its ladder or mantle, in the air because of it, or in a
    // stored jump's tail. PHASE_EXECUTE alone isn't enough, because the bot may still be on the ground. An impromptu jump
    // has its own rule.
    static bool link_moves_body(const SlotState& s, const CorridorIn& in, bool in_tail) noexcept {
#ifdef CORRIDOR_MUTANT_A_NEW_GOAL_ENDS_ANY_LINK
        if (in.mover_memory) return false;
#endif
        if (s.bpr_active) return in_tail;
        if (s.link_phase == PHASE_NONE || s.link_phase == PHASE_IMPROMPTU_AIR) return false;
        const uint32_t kind = s.active_link.link_kind;
        const bool climbs = kind == LINK_LADDER || kind == LINK_CATCH;
        if (climbs && (in.pm_flags & 0x8u) != 0u) return true;
        if (kind == LINK_MANTLE && (in.pm_flags & 0x4u) != 0u) return true;
#ifndef CORRIDOR_MUTANT_MANTLE_GOAL_SEQ_WIPES_RETRY
        if (in.mantle_fix && kind == LINK_MANTLE && s.link_phase == PHASE_EXECUTE) {
            if (!in.on_ground || s.jump_retries > 0u ||
                (!other_way(s.active_link, in) && (s.mantle_fatigue_wait_ms > 0 || s.mantle_exec_start_ms >= 0))) {
                return true;
            }
        }
#endif
#ifdef CORRIDOR_MUTANT_A_LINK_ON_THE_GROUND_IS_KEPT
        return s.link_phase == PHASE_EXECUTE || s.link_phase == PHASE_LADDER_RIDE;
#else
        return (s.link_phase == PHASE_EXECUTE || s.link_phase == PHASE_LADDER_RIDE) && !in.on_ground;
#endif
    }

    // mover_memory: the new goal waits until the active link ends. The link keeps its state and its time limits, and the
    // route is asked for again after it. Everything else starts again, as for any new goal.
    void wait_for_link(SlotState& s, const CorridorIn& in) noexcept {
        const int32_t first_ms = s.goal_wait_from_ms >= 0 ? s.goal_wait_from_ms : in.now_ms;
        const SlotState before = s;
        reset_active_goal(s);
        s.bpr_active = before.bpr_active;
        s.link_phase = before.link_phase;
        s.link_start_ms = before.link_start_ms;
        s.jump_pulsed = before.jump_pulsed;
        s.link_left_ground = before.link_left_ground;
        s.last_jump_pulse_ms = before.last_jump_pulse_ms;
        s.jump_retries = before.jump_retries;
        s.glass_last_pulse_ms = before.glass_last_pulse_ms;
        s.glass_wait_start_ms = before.glass_wait_start_ms;
        s.drop_stall_pos = before.drop_stall_pos;
        s.drop_stall_ms = before.drop_stall_ms;
        s.mantle_exec_start_ms = before.mantle_exec_start_ms;
        s.mantle_last_exec_ms = before.mantle_last_exec_ms;
        s.mantle_fatigue_wait_ms = before.mantle_fatigue_wait_ms;
        s.link_older = true;
        s.has_goal = true;
        s.goal_seq = in.goal_seq;
        s.goal_pos = in.goal_pos;
        new_goal_for_failed_links(s, true);
        s.stuck_ref_pos = in.origin;
        s.stuck_ref_ms = in.now_ms;
        s.goal_wait_from_ms = first_ms;
        s.goal_wait_back = other_way(s.active_link, in);
        ++stats_.goal_waits;
    }

    // Is the goal the other way from where the link goes? On a ladder, that's up or down. Otherwise, it's flat.
    static bool other_way(const NextStep& lk, const CorridorIn& in) noexcept {
        if (lk.link_kind == LINK_LADDER || lk.link_kind == LINK_CATCH) {
            const float dz = in.goal_pos.z - in.origin.z;
            return (lk.land.z >= lk.point.z) ? dz < -18.0f : dz > 18.0f;
        }
        return (lk.land.x - lk.point.x) * (in.goal_pos.x - in.origin.x) +
               (lk.land.y - lk.point.y) * (in.goal_pos.y - in.origin.y) < 0.0f;
    }

    void count_goal_wait(SlotState& s, int32_t now_ms) noexcept {
        const uint64_t ms = now_ms > s.goal_wait_from_ms ? static_cast<uint64_t>(now_ms - s.goal_wait_from_ms) : 0u;
        ++stats_.goal_wait_links;
        stats_.goal_wait_ms += ms;
        if (ms > stats_.goal_wait_worst_ms) stats_.goal_wait_worst_ms = ms;
        if (s.goal_wait_back) {
            ++stats_.goal_wait_back;
            stats_.goal_wait_back_ms += ms;
        }
        s.goal_wait_from_ms = -1;
        s.goal_wait_back = false;
    }

    // Without mover_memory, a new goal forgets all failed links. With it, they keep their own 20 s.
    static void new_goal_for_failed_links(SlotState& s, bool memory) noexcept {
#ifdef CORRIDOR_MUTANT_A_NEW_GOAL_FORGETS_FAILED_LINKS
        memory = false;
#endif
        if (!memory) {
            s.avoid_count = 0u;  // fresh walk ticket clears per-goal avoid_links
            return;
        }
        for (uint32_t i = 0; i < s.avoid_count; ++i) s.avoid_links[i].older = true;
    }

    static bool has_older_failed_link(const SlotState& s) noexcept {
        for (uint32_t i = 0; i < s.avoid_count; ++i) {
            if (s.avoid_links[i].older) return true;
        }
        return false;
    }

    static void forget_older_failed_links(SlotState& s) noexcept {
        uint32_t w = 0u;
        for (uint32_t i = 0; i < s.avoid_count; ++i) {
            if (!s.avoid_links[i].older) s.avoid_links[w++] = s.avoid_links[i];
        }
        s.avoid_count = w;
    }

    // mover_memory: this step was a ground walk. After kWalkResetMs of normal walking, the replans for being stuck start
    // again at 0. from_ms: when the walk began, -1 if the last step wasn't one.
    static void walked(SlotState& s, const CorridorIn& in, int32_t from_ms) noexcept {
        if (!in.mover_memory || s.speed_2d < kWalkSpeed) return;
        s.walk_from_ms = from_ms >= 0 ? from_ms : in.now_ms;
#ifndef CORRIDOR_MUTANT_WALKING_KEEPS_THE_STUCK_COUNT
        if (in.now_ms - s.walk_from_ms >= kWalkResetMs) s.stuck_replans = 0;
#endif
    }

    // Drops the route, as before. The first reason for it counts, until there's a new route.
    static void drop_route(SlotState& s, const PlanCause& why) noexcept {
#ifdef CORRIDOR_MUTANT_THE_LAST_REASON_COUNTS
        s.next_plan = why;
#else
        if (s.route_valid) s.next_plan = why;
#endif
        s.route_valid = false;
    }

    static void trace_replan(const SlotState& s, OrderWhy order, StepTrace& tr) noexcept {
        tr.order = order;
        tr.replan = s.next_plan;
    }

    static void trace_bad_path(SlotState& s, const BadPathValues& with, StepTrace& tr) noexcept {
#ifndef CORRIDOR_MUTANT_FORGETS_WHY_IT_GAVE_UP
        s.gave_up_with = with;
#else
        (void)s;
#endif
        tr.order = OrderWhy::kBadPath;
        tr.bad_path = with;
    }

    static void trace_link(const SlotState& s, OrderWhy order, StepTrace& tr) noexcept {
        tr.order = order;
        tr.link_id = s.active_link.link_id;
        tr.link_kind = s.active_link.link_kind;
        tr.link_phase = static_cast<uint32_t>(s.link_phase);
    }

    static void prune_avoid_links(SlotState& s, int32_t now_ms) noexcept {
        uint32_t w = 0u;
        for (uint32_t i = 0; i < s.avoid_count; ++i) {
            if (now_ms < s.avoid_links[i].until_ms) {
                s.avoid_links[w++] = s.avoid_links[i];
            }
        }
        s.avoid_count = w;
    }

    // older: it failed for an earlier goal (mover_memory). If it has also failed for this one, that counts.
    void add_avoid_link(SlotState& s, uint32_t link_id, int32_t now_ms, bool older = false,
                        int32_t ttl_ms = kAvoidLinkTtlMs) noexcept {
#ifdef CORRIDOR_MUTANT_NO_LINK_AVOID_BACKOFF
        (void)s;
        (void)link_id;
        (void)now_ms;
        (void)older;
        (void)ttl_ms;
        return;
#else
        const int32_t until = now_ms + ttl_ms;
        for (uint32_t i = 0; i < s.avoid_count; ++i) {
            if (s.avoid_links[i].link_id == link_id) {
                if (until > s.avoid_links[i].until_ms) s.avoid_links[i].until_ms = until;
                s.avoid_links[i].older = s.avoid_links[i].older && older;
                return;
            }
        }
        if (s.avoid_count < kMaxAvoidLinks) {
            s.avoid_links[s.avoid_count++] = AvoidEntry{link_id, until, older};
        } else {
            // Overwrite oldest slot
            uint32_t oldest = 0u;
            for (uint32_t i = 1; i < kMaxAvoidLinks; ++i) {
                if (s.avoid_links[i].until_ms < s.avoid_links[oldest].until_ms) oldest = i;
            }
            s.avoid_links[oldest] = AvoidEntry{link_id, until, older};
        }
        ++stats_.avoid_adds;
#endif
    }

    bool find_blocking_slot(int bot_ent, uint64_t mask, const Vec3f& origin, float dir_x, float dir_y,
                            int32_t now_ms, float max_dist_u, float& out_lat_offset,
                            int& out_block, Vec3f& out_block_at) const noexcept {  // the last two: for StepTrace only
        const float max_d2 = max_dist_u * max_dist_u;
        float best_d2 = max_d2 + 1.0f;
        float best_lat = 0.0f;
        bool found = false;
        for (int j = 0; j < static_cast<int>(kMaxSlots); ++j) {
            if (j == bot_ent) continue;
#ifndef CORRIDOR_MUTANT_EVERYBODY_CAN_BLOCK
            if ((mask & (1ull << j)) == 0ull) continue;  // this bot can't know where that one is
#else
            (void)mask;
#endif
            const auto& o = slots_[static_cast<std::size_t>(j)];
            if (o.last_step_ms < 0 || (now_ms - o.last_step_ms) < 0 || (now_ms - o.last_step_ms) > 250) continue;
            // Stair-safe jam check: require GENUINELY STALLED blocker on same vertical level (<= 16 u)!
            if (!o.is_stalled) continue;
            if (std::fabs(o.last_origin.z - origin.z) > 16.0f) continue;
            const float dx = o.last_origin.x - origin.x;
            const float dy = o.last_origin.y - origin.y;
            const float d2 = dx * dx + dy * dy;
            if (d2 <= 0.25f || d2 > max_d2) continue;
            const float d = std::sqrt(d2);
            const float fwd_dot = (dx * dir_x + dy * dir_y) / d;
            if (fwd_dot <= 0.62f) continue;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_lat = dx * (-dir_y) + dy * dir_x;  // signed perpendicular offset (+left, -right)
                found = true;
                out_block = j;
                out_block_at = o.last_origin;
            }
        }
        if (found) out_lat_offset = best_lat;
        return found;
    }

    void emit_ground_walk(int bot_ent, const SlotState& s, const CorridorIn& in, const Vec3f& target,
                          int32_t area_stance_1based, float d2_goal,
                          const CorridorCallbacks& cb, const NextStep* nxt, CorridorOut& out) noexcept {
        (void)s;
        StepTrace& tr = traces_[static_cast<std::size_t>(bot_ent)];  // step_bot() has checked the number
        tr.order = nxt != nullptr ? OrderWhy::kWalk : OrderWhy::kWalkStraight;
        int32_t walk_area_stance = area_stance_1based;
#ifndef CORRIDOR_MUTANT_LATE_CROUCH_DUCKS_EARLY
        if (in.late_crouch && area_stance_1based >= 2 && cb.query_point_stance != nullptr) {
            const int32_t cur_s = cb.query_point_stance(in.origin, cb.user);
            int32_t fwd_s = 1;
            const float pdx = target.x - in.origin.x;
            const float pdy = target.y - in.origin.y;
            const float d2_tgt = std::sqrt(pdx * pdx + pdy * pdy);
            if (d2_tgt > 1e-3f) {
                const float probe_d = (d2_tgt < 32.0f) ? d2_tgt : 32.0f;
                const float frac = probe_d / d2_tgt;
                const Vec3f probe{
                    in.origin.x + pdx * frac,
                    in.origin.y + pdy * frac,
                    in.origin.z + (target.z - in.origin.z) * frac};
                fwd_s = cb.query_point_stance(probe, cb.user);
#ifndef CORRIDOR_MUTANT_LATE_CROUCH_BLIND_AT_PORTAL
                // 8 u grid half-to-even rounding & turning-corner boundary guard:
                // When within 32 u of a crouch portal and the clamped probe at target still reads standing (< 2),
                // probe BOTH +4 u (half-cell center) and +12 u past target along nxt->look_ahead (or approach dir).
                if (d2_tgt < 32.0f && fwd_s < 2) {
                    float past_dx = pdx;
                    float past_dy = pdy;
                    float past_len = d2_tgt;
                    float past_dz_per_u = 0.0f;
                    if (nxt != nullptr && nxt->has_look_ahead) {
                        const float ldx = nxt->look_ahead.x - target.x;
                        const float ldy = nxt->look_ahead.y - target.y;
                        const float llen = std::sqrt(ldx * ldx + ldy * ldy);
                        if (llen > 1.0f) {
                            past_dx = ldx;
                            past_dy = ldy;
                            past_len = llen;
                            past_dz_per_u = (nxt->look_ahead.z - target.z) / llen;
                        }
                    }
                    const float ux = past_dx / past_len;
                    const float uy = past_dy / past_len;
                    const Vec3f p4{
                        target.x + ux * 4.0f,
                        target.y + uy * 4.0f,
                        target.z + past_dz_per_u * 4.0f};
                    const Vec3f p12{
                        target.x + ux * 12.0f,
                        target.y + uy * 12.0f,
                        target.z + past_dz_per_u * 12.0f};
                    const int32_t s4 = cb.query_point_stance(p4, cb.user);
                    const int32_t s12 = cb.query_point_stance(p12, cb.user);
                    if (s4 > fwd_s) fwd_s = s4;
                    if (s12 > fwd_s) fwd_s = s12;
                }
#endif
            }
            if (cur_s < 2 && fwd_s < 2) {
                walk_area_stance = 1;
            }
        }
#endif
        const int32_t eff_stance = detail::resolve_effective_stance(walk_area_stance, in.stance_pref);
        uint32_t flags = detail::stance_to_fm_flags(eff_stance);
        // Drop sprint within 96 u of goal_pos so crate/bomb arrival brakes cleanly!
        // Allow melee_rush (!combat_strafe_yield) to sprint while chasing target!
        const bool can_sprint = (eff_stance == 1) && (in.pace_pref == 1) &&
                                (d2_goal > 96.0f) && ((!in.has_target && !in.kill_tail_yield) || !in.combat_strafe_yield);
        if (can_sprint) flags |= kFmFlagSprint;
        if (in.has_target) flags |= kFmFlagCombat;

        Vec3f move_tgt = target;
#ifndef CORRIDOR_MUTANT_NO_JAM_SIDESTEP
        // Stair-safe navmesh-checked anti-traffic-jam sidestep:
        // - Skip completely on stairs/slopes (|target.z - origin.z| > 16 u).
        // - Gentle +/-22 u lateral nudge around a genuinely stalled blocker within 44 u ahead.
        // - When cb.is_point_walkable is provided, test preferred side then opposite side; if NEITHER
        //   side is walkable (narrow stair/doorway), do NOT offset into wall and do NOT drop sprint!
        const bool on_ladder = (in.pm_flags & 0x8u) != 0u;
        const bool on_mantle = (in.pm_flags & 0x4u) != 0u;
        const bool flat_step = (std::fabs(target.z - in.origin.z) <= 16.0f);
#ifdef CORRIDOR_MUTANT_GO_AROUND_KEEPS_OLD_SIDESTEP
        const bool allow_old_sidestep = true;
#else
        const bool allow_old_sidestep = !in.go_around_on;
#endif
        if (allow_old_sidestep && !on_ladder && !on_mantle && !in.fm_tail_active && !in.has_target && flat_step) {
            const float dx = target.x - in.origin.x;
            const float dy = target.y - in.origin.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 4.0f) {
                const float dir_x = dx / len;
                const float dir_y = dy / len;
                float other_lat = 0.0f;
                if (find_blocking_slot(bot_ent, in.block_mask, in.origin, dir_x, dir_y, in.now_ms, 44.0f, other_lat,
                                       tr.block, tr.block_at)) {
                    float side = ((bot_ent & 1) != 0) ? 1.0f : -1.0f;
                    if (other_lat > 2.0f) side = -1.0f;
                    else if (other_lat < -2.0f) side = 1.0f;
                    const float perp_x = -dir_y;
                    const float perp_y = dir_x;
                    auto try_side = [&](float sgn, Vec3f& cand_out) noexcept -> bool {
                        const float ox = perp_x * (22.0f * sgn);
                        const float oy = perp_y * (22.0f * sgn);
                        if (cb.is_point_walkable) {
                            const Vec3f c_near{in.origin.x + ox, in.origin.y + oy, in.origin.z};
                            const Vec3f c_mid{0.5f * (in.origin.x + target.x) + ox,
                                              0.5f * (in.origin.y + target.y) + oy,
                                              in.origin.z};
                            if (!cb.is_point_walkable(c_near, cb.user) || !cb.is_point_walkable(c_mid, cb.user)) {
                                return false;
                            }
                        }
                        cand_out = Vec3f{target.x + ox, target.y + oy, target.z};
                        return true;
                    };
                    Vec3f sidestep_tgt = move_tgt;
                    const bool first_side = try_side(side, sidestep_tgt);
                    if (first_side || try_side(-side, sidestep_tgt)) {
                        flags &= ~kFmFlagSprint;
                        move_tgt = sidestep_tgt;
                        tr.order = OrderWhy::kSidestepBlock;
                        tr.side = (first_side ? side : -side) > 0.0f ? 1 : -1;
                    }
                }
            }
        }
#else
        (void)bot_ent;
        (void)cb;
#endif
        const Vec3f biased = biased_target(in, target, cb);
        if (move_tgt.x == target.x && move_tgt.y == target.y && (biased.x != target.x || biased.y != target.y)) {
            move_tgt = biased;
            tr.order = OrderWhy::kBias;
            ++stats_.biased_walks;
        }
#ifndef CORRIDOR_MUTANT_AVOID_BEND_IGNORED
        if (in.has_avoid_bend && std::isfinite(in.avoid_bend_pt.x) && std::isfinite(in.avoid_bend_pt.y) &&
            std::isfinite(in.avoid_bend_pt.z)) {
            move_tgt = in.avoid_bend_pt;
        }
#endif

        out.goal_status = botbody::kGoalStatusMoving;
        out.move_action = MOVE_SET_TARGET;
        out.move_target = move_tgt;
        out.move_flags = flags;

        // Stance-matched eye height + zero-ray geometric corner pieing + <= 24 u handoff continuity:
        //   - Replaces hardcoded +50.0f with clampf(in.eye_offset_z, 11.0f, 64.0f) so stand/crouch/prone
        //     corridors track at exact eye level (0 deg) while stairs pitch smoothly within [-18 deg, +20 deg].
        //   - Holds corridor_look_pt past the revealing corner edge until <= 55 u (zero inside-wall aim),
        //     then blends smoothly into nxt->look_ahead over the final 55 u.
        //   - Synthesizes eye + move_dir * 240 u across <= 24 u waypoint handoffs so has_corridor_look
        //     never drops to tier = 0 mid-walk.
#ifdef CORRIDOR_MUTANT_HARDCODED_EYE_50
        const float eye_off_z = 50.0f;
#else
        const float eye_off_z = fastmove::clampf(in.eye_offset_z, 11.0f, 64.0f);
#endif
        const float eye_z = in.origin.z + eye_off_z;
        const float d2_tgt = detail::dist2d(in.origin, target);
        auto make_projected_look = [&](float dir_x, float dir_y, float ref_dz, float ref_d2, float proj_d) noexcept -> Vec3f {
            const float d = (proj_d >= 240.0f) ? proj_d : 240.0f;
            float look_dz = 0.0f;
            if (ref_d2 > 1.0f && std::fabs(ref_dz) > 24.0f) {
                // CoD pitch: up (+dz) <= 18 deg, down (-dz) <= 20 deg
                const float raw_dz = (ref_dz / ref_d2) * d;
                const float max_up = d * 0.32491970f;    // tan(18 deg)
                const float max_down = d * 0.36397023f;  // tan(20 deg)
                look_dz = fastmove::clampf(raw_dz, -max_down, max_up);
            }
            return Vec3f{in.origin.x + dir_x * d, in.origin.y + dir_y * d, eye_z + look_dz};
        };

        float fwd_x = 0.0f, fwd_y = 0.0f;
        bool has_fwd = false;
        if (d2_tgt > 1.0f) {
            fwd_x = (target.x - in.origin.x) / d2_tgt;
            fwd_y = (target.y - in.origin.y) / d2_tgt;
            has_fwd = true;
        } else if (nxt != nullptr && nxt->has_look_ahead && detail::dist2d(target, nxt->look_ahead) > 1.0f) {
            const float dl = detail::dist2d(target, nxt->look_ahead);
            fwd_x = (nxt->look_ahead.x - target.x) / dl;
            fwd_y = (nxt->look_ahead.y - target.y) / dl;
            has_fwd = true;
        } else if (detail::dist2d(in.origin, in.goal_pos) > 1.0f) {
            const float dg = detail::dist2d(in.origin, in.goal_pos);
            fwd_x = (in.goal_pos.x - in.origin.x) / dg;
            fwd_y = (in.goal_pos.y - in.origin.y) / dg;
            has_fwd = true;
        } else {
            const float spd2 = std::hypot(in.velocity.x, in.velocity.y);
            if (spd2 > 5.0f) {
                fwd_x = in.velocity.x / spd2;
                fwd_y = in.velocity.y / spd2;
                has_fwd = true;
            } else {
                detail::yaw_to_dir(in.viewangles.y, fwd_x, fwd_y);
                has_fwd = true;
            }
        }

        const float edge_proj = (d2_tgt >= 240.0f) ? d2_tgt : 240.0f;
        Vec3f look_pt = has_fwd
            ? make_projected_look(fwd_x, fwd_y, target.z - in.origin.z, d2_tgt, edge_proj)
            : Vec3f{target.x, target.y, eye_z};

#ifndef CORRIDOR_MUTANT_NO_CORNER_SLICE
        if (nxt != nullptr && nxt->has_look_ahead) {
            const float d2_leg = detail::dist2d(target, nxt->look_ahead);
#ifdef CORRIDOR_MUTANT_EARLY_135U_WALL_BLEND
            if (d2_tgt <= 135.0f && d2_leg >= 24.0f) {
                const float t = fastmove::clampf((135.0f - d2_tgt) * (1.0f / 95.0f), 0.0f, 1.0f);
                look_pt.x = target.x + (nxt->look_ahead.x - target.x) * t;
                look_pt.y = target.y + (nxt->look_ahead.y - target.y) * t;
                look_pt.z = (target.z + (nxt->look_ahead.z - target.z) * t) + eye_off_z;
            }
#else
            if (d2_tgt <= 55.0f && d2_leg >= 24.0f) {
                const float t = fastmove::clampf((55.0f - d2_tgt) * (1.0f / 45.0f), 0.0f, 1.0f);
                const float leg_dx = (nxt->look_ahead.x - target.x) / d2_leg;
                const float leg_dy = (nxt->look_ahead.y - target.y) / d2_leg;
                const Vec3f next_pt = make_projected_look(
                    leg_dx, leg_dy, nxt->look_ahead.z - target.z, d2_leg, (d2_leg >= 240.0f) ? d2_leg : 240.0f);
                look_pt.x = look_pt.x + (next_pt.x - look_pt.x) * t;
                look_pt.y = look_pt.y + (next_pt.y - look_pt.y) * t;
                look_pt.z = look_pt.z + (next_pt.z - look_pt.z) * t;
#ifndef CORRIDOR_MUTANT_HAIRPIN_COLLAPSES_LOOK
                // On 170-180 deg hairpin turns, Cartesian lerp can pass within 24 u of in.origin
                // around t ~= 0.5 and drop has_corridor_look: renormalize XY out to >= 240 u.
                const float bdx = look_pt.x - in.origin.x;
                const float bdy = look_pt.y - in.origin.y;
                const float bd2 = std::hypot(bdx, bdy);
                if (bd2 < 240.0f) {
                    const float rdx = (bd2 > 1e-3f) ? (bdx / bd2) : ((t >= 0.5f) ? leg_dx : fwd_x);
                    const float rdy = (bd2 > 1e-3f) ? (bdy / bd2) : ((t >= 0.5f) ? leg_dy : fwd_y);
                    look_pt.x = in.origin.x + rdx * 240.0f;
                    look_pt.y = in.origin.y + rdy * 240.0f;
                }
#endif
            }
#endif
        }
#else
        (void)nxt;
#endif

#ifdef CORRIDOR_MUTANT_DROPS_LOOK_UNDER_24U
        if (d2_tgt > 24.0f && detail::dist2d_sq(look_pt, in.origin) > 24.0f * 24.0f) {
            out.has_corridor_look = true;
            out.corridor_look_pt = look_pt;
        }
#else
        if (detail::dist2d_sq(look_pt, in.origin) > 24.0f * 24.0f) {
            out.has_corridor_look = true;
            out.corridor_look_pt = look_pt;
        }
#endif
    }

    // Fight legs' sideways bias: `target` moved by in.bias, or `target` itself if there's no bias or its way isn't
    // walkable. Not close to the target, because the route only moves on near it, and not on stairs or slopes.
    static Vec3f biased_target(const CorridorIn& in, const Vec3f& target, const CorridorCallbacks& cb) noexcept {
        if (in.bias.x == 0.0f && in.bias.y == 0.0f) return target;
        if (!std::isfinite(in.bias.x) || !std::isfinite(in.bias.y) || !cb.is_point_walkable) return target;
        if ((in.pm_flags & 0xCu) != 0u || in.fm_tail_active) return target;
        if (std::fabs(target.z - in.origin.z) > 16.0f) return target;
#ifndef CORRIDOR_MUTANT_BIAS_AT_THE_CORNER
        if (detail::dist2d(in.origin, target) < kBiasMinDist) return target;
#endif
        const Vec3f out{target.x + in.bias.x, target.y + in.bias.y, target.z};
#ifndef CORRIDOR_MUTANT_UNCHECKED_BIAS
        const Vec3f near_bot{in.origin.x + in.bias.x, in.origin.y + in.bias.y, in.origin.z};
        const Vec3f halfway{0.5f * (near_bot.x + out.x), 0.5f * (near_bot.y + out.y), 0.5f * (near_bot.z + out.z)};
        if (!cb.is_point_walkable(near_bot, cb.user) || !cb.is_point_walkable(halfway, cb.user) ||
            !cb.is_point_walkable(out, cb.user)) {
            return target;
        }
#endif
        return out;
    }

    // Returns true while PHASE_IMPROMPTU_AIR owns this 50 ms tick; false on touchdown or 1000 ms failsafe.
    bool step_impromptu_air(SlotState& s, const CorridorIn& in, CorridorOut& out) noexcept {
        if (!in.on_ground) {
            s.impromptu_left_ground = true;
        }
        // Clean touchdown after airborne flight (or takeoff blocked on ground >= 3 ticks = 150 ms)
        if (in.on_ground && (s.impromptu_left_ground || s.impromptu_air_frames >= 3u)) {
            if (s.impromptu_left_ground) ++stats_.impromptu_ok;
            s.link_phase = PHASE_NONE;
            s.impromptu_jump_pulsed = false;
            s.impromptu_left_ground = false;
            s.impromptu_air_frames = 0u;
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
            return false;
        }
#ifndef CORRIDOR_MUTANT_IMPROMPTU_NO_FAILSAFE
        // Hard 1000 ms failsafe prevents stuck mid-air / geometry-wedged locks
        if ((in.now_ms - s.impromptu_start_ms) >= kImpromptuAirFailsafeMs) {
            ++stats_.impromptu_failsafes;
            s.link_phase = PHASE_NONE;
            s.impromptu_jump_pulsed = false;
            s.impromptu_left_ground = false;
            s.impromptu_air_frames = 0u;
            drop_route(s, PlanCause{PlanWhy::kJumpFailsafe});
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
            return false;
        }
#endif
        ++s.impromptu_air_frames;
        uint32_t mf = kFmFlagLink;
        if (!s.impromptu_jump_pulsed) {
            // Frame 1: rising-edge jump launch with sprint if requested
            mf |= kFmFlagJump;
            if (s.impromptu_sprint) mf |= kFmFlagSprint;
            s.impromptu_jump_pulsed = true;
        } else {
            // Frame 2+: MUST clear kFmFlagJump; drop sprint on mid-air ADS peeks so ADS snaps cleanly!
#ifdef CORRIDOR_MUTANT_IMPROMPTU_JUMP_STUCK_ON
            mf |= kFmFlagJump;
#endif
            if (s.impromptu_sprint && !s.impromptu_midair_ads) {
                mf |= kFmFlagSprint;
            }
        }
        if (in.has_target) mf |= kFmFlagCombat;

        out.goal_status = botbody::kGoalStatusLinkActive;
        out.link_kind = LINK_JUMP;
        out.move_action = MOVE_SET_TARGET;
        out.move_target = s.impromptu_land;
        out.move_flags = mf;
        out.impromptu_air_active = true;
        out.impromptu_want_midair_ads = s.impromptu_midair_ads && (s.impromptu_air_frames >= 2u);
        s.stuck_ref_pos = in.origin;
        s.stuck_ref_ms = in.now_ms;
        return true;
    }

    static void begin_procedural_link(SlotState& s, const NextStep& nxt, int32_t now_ms) noexcept {
        s.active_link = nxt;
        s.link_start_ms = now_ms;
        s.jump_pulsed = false;
        s.link_left_ground = false;
        s.jump_retries = 0u;
        s.glass_last_pulse_ms = -1;
        s.glass_wait_start_ms = -1;
        s.ladder_stall_ms = now_ms;
        s.ladder_last_z = nxt.point.z;
        s.drop_stall_pos = Vec3f{};
        s.drop_stall_ms = -1;
        s.mantle_exec_start_ms = -1;
        s.mantle_last_exec_ms = -1;
        s.mantle_fatigue_wait_ms = 0;

        const bool needs_runup = (nxt.link_kind == LINK_CATCH || nxt.link_kind == LINK_JUMP ||
                                  nxt.link_kind == LINK_RUNJUMP) &&
                                 (nxt.runup >= 24.0f || nxt.vmin > 120.0f);
        s.link_phase = needs_runup ? PHASE_BACKTRACK : PHASE_APPROACH;
    }

    // Safe ladder target (`origin + 64 * in_dir`, NEVER bare top_x/y!).
    // When bailing (unplanned ladder outside active link): derive dir from in.viewangles.y (_bot_nav_poly.gsc:1527),
    // never reading zero/stale active_link! When active link: use -norm if has_meta, else lk.yaw (_bot_nav_poly.gsc:1391).
    static void step_ladder_climb(const SlotState& s, const CorridorIn& in, bool going_up,
                                  bool bailing, CorridorOut& out) noexcept {
        const auto& lk = s.active_link;
        const bool on_ladder = (in.pm_flags & 0x8u) != 0u;
        float dir_x = 0.0f, dir_y = 0.0f;

        if (bailing) {
            detail::yaw_to_dir(in.viewangles.y, dir_x, dir_y);
        } else if (lk.has_meta && (lk.norm_x * lk.norm_x + lk.norm_y * lk.norm_y) > 0.01f) {
            // Face INTO ladder normal (-norm)
            const float nlen = std::sqrt(lk.norm_x * lk.norm_x + lk.norm_y * lk.norm_y);
            dir_x = -lk.norm_x / nlen;
            dir_y = -lk.norm_y / nlen;
        } else {
            detail::yaw_to_dir(lk.yaw, dir_x, dir_y);
        }

        // At bottom of ladder while grounded: step backward off the ladder (origin - 64 * fwd)
        float step_sign = 1.0f;
        if (on_ladder && in.on_ground && !going_up) {
            step_sign = -1.0f;
        }

#ifdef CORRIDOR_MUTANT_LADDER_BARE_TOP_FLIP
        // Negative mutant: passes bare top_x/y directly (collapses < 1 u or flips 180 deg at top!)
        (void)step_sign;
        out.move_target = Vec3f{lk.has_meta ? lk.top_x : lk.land.x,
                                lk.has_meta ? lk.top_y : lk.land.y,
                                lk.land.z};
#else
        out.move_target = Vec3f{in.origin.x + 64.0f * step_sign * dir_x,
                                in.origin.y + 64.0f * step_sign * dir_y,
                                in.origin.z};
#endif
        out.move_action = MOVE_SET_TARGET;
        out.move_flags = kFmFlagLink;
        out.hard_lock_view = true;
        out.hard_lock_yaw = detail::yaw_deg_of(dir_x, dir_y);
        out.hard_lock_pitch = going_up ? -68.0f : 68.0f;
        out.body_flags |= botbody::kBodyFlagLadderCatchLock;
    }

    // Returns true if procedural link consumed this tick; false if finished/aborted so caller can continue.
    bool step_procedural_link(int bot_ent, SlotState& s, const CorridorIn& in,
                              const CorridorCallbacks& cb, CorridorOut& out) noexcept {
        (void)bot_ent;
        const auto& lk = s.active_link;
        const bool on_ladder = (in.pm_flags & 0x8u) != 0u;
        const bool on_mantle = (in.pm_flags & 0x4u) != 0u;
        if (s.link_phase == PHASE_EXECUTE && !in.on_ground) {
            s.link_left_ground = true;
        }

        // Check landing completion
        const bool is_drop = (lk.link_kind == LINK_DROP || lk.link_kind == LINK_RUNOFF);
        const bool is_mantle = (lk.link_kind == LINK_MANTLE);
        const bool is_jump = (lk.link_kind == LINK_JUMP || lk.link_kind == LINK_RUNJUMP);
        const float d2_land = detail::dist2d(in.origin, lk.land);
        const float dz_land = std::fabs(in.origin.z - lk.land.z);
        bool land_z_ok = (dz_land <= 40.0f);
        bool phase_ok = (s.link_phase == PHASE_EXECUTE || s.link_phase == PHASE_LADDER_RIDE);
        if (is_jump && !s.link_left_ground) {
            phase_ok = false;
        }
        if (in.drop_fix) {
            const float dz_take = std::fabs(in.origin.z - lk.point.z);
            const bool drop_down = (lk.point.z > lk.land.z + 1.0f);
            const bool climb_up = (lk.land.z > lk.point.z + 1.0f);
            if (is_drop) {
#ifndef CORRIDOR_MUTANT_DROP_FALSE_COMPLETE_TOP
                land_z_ok = (dz_land <= 40.0f) && (in.origin.z <= lk.land.z + 18.0f) && (!drop_down || dz_land < dz_take);
#endif
#ifndef CORRIDOR_MUTANT_DROP_APPROACH_NO_COMPLETE
                phase_ok = (s.link_phase == PHASE_APPROACH || s.link_phase == PHASE_EXECUTE);
#endif
            } else if (is_mantle) {
#ifndef CORRIDOR_MUTANT_MANTLE_FALSE_COMPLETE_BOTTOM
                land_z_ok = (dz_land <= 40.0f) && (in.origin.z >= lk.land.z - 18.0f) && (!climb_up || dz_land < dz_take);
#endif
            } else if (climb_up) {
                // Upward LINK_JUMP / LINK_RUNJUMP / climb: require real vertical arrival near lk.land.z
                // so grounded takeoff on short dz <= 40 u jumps never false-completes in an infinite loop.
                land_z_ok = (dz_land <= 40.0f) && (in.origin.z >= lk.land.z - 18.0f) && (dz_land < dz_take);
            } else if (drop_down) {
                land_z_ok = (dz_land <= 40.0f) && (in.origin.z <= lk.land.z + 18.0f) && (dz_land < dz_take);
            } else if (is_jump && detail::dist2d(lk.point, lk.land) > 1.0f) {
                // Near-flat short jump: require landing closer in XY to lk.land than lk.point so a
                // blocked hop landing back at takeoff never false-completes in a hop-in-place loop.
                land_z_ok = (dz_land <= 40.0f) && (d2_land < detail::dist2d(in.origin, lk.point));
            }
        }
        if (in.on_ground && !on_ladder && !on_mantle && d2_land <= 48.0f && land_z_ok && phase_ok) {
            ++stats_.proc_ok;
            if ((lk.link_kind == LINK_LADDER || lk.link_kind == LINK_CATCH) &&
                (lk.land.z - lk.point.z) > 48.0f) {
                s.last_upward_climb_done_ms = in.now_ms;
            }
            s.link_phase = PHASE_NONE;
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
            return false;
        }

        // Timeout check: tall Rust/Highrise ladders (250-350 u) need height-scaled budget
        // matching _bot_nav_poly.gsc:1413; kLadderStallMs (2.5 s) catches genuinely stalled climbers!
        int32_t timeout_ms = kLinkTimeoutMs;
        bool outer_timed_out = false;
        if (lk.link_kind == LINK_LADDER || lk.link_kind == LINK_CATCH) {
            const int32_t climb_ms = static_cast<int32_t>(std::fabs(lk.land.z - lk.point.z) * 25.0f) + 3500;
            timeout_ms = (climb_ms > 8000) ? climb_ms : 8000;
            outer_timed_out = (in.now_ms - s.link_start_ms) >= timeout_ms;
        } else if (in.mantle_fix && lk.link_kind == LINK_MANTLE) {
            const bool hold_frozen_m = in.hold_frozen_clock && ((in.pm_flags & kPmFrozen) != 0u);
            if (!hold_frozen_m) {
#ifdef CORRIDOR_MUTANT_MANTLE_CLOCKS_FROM_APPROACH
                outer_timed_out = (in.now_ms - s.link_start_ms) >= kLinkTimeoutMs;
#else
                if (s.mantle_exec_start_ms < 0) {
                    outer_timed_out = (in.now_ms - s.link_start_ms) >= 8000;
                } else {
                    const int32_t exec_budget =
                        2000 + (s.mantle_fatigue_wait_ms < 1800 ? s.mantle_fatigue_wait_ms : 1800);
                    outer_timed_out = (in.now_ms - s.mantle_exec_start_ms) >= (exec_budget + 500);
                }
#endif
            }
        } else if (lk.link_kind == LINK_PANE) {
            const bool hold_frozen_p = in.hold_frozen_clock && ((in.pm_flags & kPmFrozen) != 0u);
            if (!hold_frozen_p) {
                outer_timed_out = (in.now_ms - s.link_start_ms) >= timeout_ms;
            }
        } else {
            outer_timed_out = (in.now_ms - s.link_start_ms) >= timeout_ms;
        }
        if (outer_timed_out) {
            ++stats_.proc_fails;
            add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
            s.link_phase = PHASE_NONE;
            drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
            return false;
        }

        out.goal_status = botbody::kGoalStatusLinkActive;
        out.link_kind = lk.link_kind;

        // ---- Case A: Breakable Glass Pane (LINK_PANE == 2)
        if (lk.link_kind == LINK_PANE) {
#ifdef CORRIDOR_MUTANT_LINK_STANCE_DROPPED
            const uint32_t pane_stance_flags = 0u;
#else
            const uint32_t pane_stance_flags = in.link_stance_fix ? detail::stance_to_fm_flags(lk.area_stance) : 0u;
#endif
            const bool broken = cb.is_glass_broken ? cb.is_glass_broken(lk.link_id, lk.point, lk.land, cb.user) : false;
            if (!broken && in.has_target && in.target_visible) {
                add_avoid_link(s, lk.link_id, in.now_ms, false, kMantleCombatAbortAvoidMs);
                s.link_phase = PHASE_NONE;
                s.glass_last_pulse_ms = -1;
                s.glass_wait_start_ms = -1;
                drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                out = CorridorOut{};
                return false;
            }
            const float d2_take = detail::dist2d(in.origin, lk.point);
            if (!broken) {
                out.body_flags |= botbody::kBodyFlagGlassAhead;
                const float mid_x = 0.5f * (lk.point.x + lk.land.x);
                const float mid_y = 0.5f * (lk.point.y + lk.land.y);
                float dx = lk.land.x - lk.point.x;
                float dy = lk.land.y - lk.point.y;
                float len = std::sqrt(dx * dx + dy * dy);
                if (len <= 1e-3f) {
                    dx = mid_x - in.origin.x;
                    dy = mid_y - in.origin.y;
                    len = std::sqrt(dx * dx + dy * dy);
                }
                const float ux = (len > 1e-3f) ? (dx / len) : 1.0f;
                const float uy = (len > 1e-3f) ? (dy / len) : 0.0f;
                const bool is_prone = (in.pm_flags & kPmProne) != 0u;
                const bool is_crouch = !is_prone && ((in.pm_flags & kPmCrouch) != 0u);
                const float eye_z = in.origin.z + (is_prone ? 11.0f : (is_crouch ? 40.0f : 60.0f));
#ifdef CORRIDOR_MUTANT_LINK_STANCE_DROPPED
                const float aim_z = 52.0f;
#else
                const float aim_z = is_prone
                                        ? 12.0f
                                        : ((is_crouch || (in.link_stance_fix && lk.area_stance >= 2)) ? 34.0f : 52.0f);
#endif
                const Vec3f glass_aim_pt{mid_x + ux * 24.0f, mid_y + uy * 24.0f, lk.point.z + aim_z};
                if (d2_take <= 80.0f) {
                    out.has_corridor_look = true;
                    out.corridor_look_pt = glass_aim_pt;
                    out.mantle_look_active = true;
                }
                const bool frozen_now = (in.pm_flags & kPmFrozen) != 0u;
                if (d2_take > 24.0f || in.target_visible || in.hold_fire_hands || frozen_now) {
                    s.glass_wait_start_ms = -1;
                }
                if (d2_take > 24.0f) {
                    out.move_action = MOVE_SET_TARGET;
                    out.move_target = lk.point;
                    out.move_flags = kFmFlagLink | pane_stance_flags;
                } else {
                    out.move_action = MOVE_FM_OFF;
                    out.move_flags = pane_stance_flags;
                    if (!in.target_visible && !in.hold_fire_hands && !frozen_now) {
                        if (s.glass_wait_start_ms < 0) s.glass_wait_start_ms = in.now_ms;
                        const Vec3f eye{in.origin.x, in.origin.y, eye_z};
                        float want_p = 0.0f, want_y = 0.0f;
                        botbody::planner_detail::vec_to_angles(
                            botbody::planner_detail::v3_sub(glass_aim_pt, eye), want_p, want_y);
                        const float dy_err = std::fabs(fastmove::angle_clamp_180(in.viewangles.y - want_y));
                        const float dp_err = std::fabs(fastmove::angle_clamp_180(in.viewangles.x - want_p));
                        const bool widened = (in.now_ms - s.glass_wait_start_ms) >= 400;
#ifdef CORRIDOR_MUTANT_GLASS_BLIND_SWING
                        (void)dy_err;
                        (void)dp_err;
                        (void)widened;
                        const bool aligned = true;
#else
                        const bool aligned = widened ? (dy_err <= 30.0f && dp_err <= 30.0f)
                                                     : (dy_err <= 18.0f && dp_err <= 25.0f);
#endif
#ifdef CORRIDOR_MUTANT_GLASS_NO_RETRY_COOLDOWN
                        const bool cd_ok = true;
#else
                        const bool cd_ok = (s.glass_last_pulse_ms < 0) ||
                                           ((in.now_ms - s.glass_last_pulse_ms) >= 650);
#endif
                        if (aligned && cd_ok) {
                            s.glass_last_pulse_ms = in.now_ms;
                            out.want_glass_melee = true;
                            out.glass_aim_pt = glass_aim_pt;
                            ++stats_.glass_melees;
                        }
                    }
                }
                return true;
            }
            // Pane broken -> walk across to landing
            s.link_phase = PHASE_EXECUTE;
            out.move_action = MOVE_SET_TARGET;
            out.move_target = lk.land;
            out.move_flags = kFmFlagLink | pane_stance_flags;
            return true;
        }

        // ---- Case B: Drop / RunOff (LINK_DROP == 1, LINK_RUNOFF == 8)
        if (is_drop) {
#ifndef CORRIDOR_MUTANT_DROP_NO_GROUND_STALL_BAIL
            if (in.drop_fix) {
                const bool hold_frozen = in.hold_frozen_clock && (in.pm_flags & kPmFrozen) != 0u;
                if (!in.on_ground || on_ladder || on_mantle || hold_frozen || s.drop_stall_ms < 0) {
                    s.drop_stall_pos = in.origin;
                    s.drop_stall_ms = in.now_ms;
                } else if (detail::dist2d(in.origin, s.drop_stall_pos) >= 8.0f ||
                           std::fabs(in.origin.z - s.drop_stall_pos.z) >= 8.0f) {
                    s.drop_stall_pos = in.origin;
                    s.drop_stall_ms = in.now_ms;
                } else if ((in.now_ms - s.drop_stall_ms) >= kDropStallMs) {
                    ++stats_.proc_fails;
                    add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
                    s.link_phase = PHASE_NONE;
                    drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                    out = CorridorOut{};
                    return false;
                }
            }
#endif
#ifdef CORRIDOR_MUTANT_LINK_STANCE_DROPPED
            const uint32_t drop_stance_flags = 0u;
#else
            const uint32_t drop_stance_flags = in.link_stance_fix ? detail::stance_to_fm_flags(lk.area_stance) : 0u;
#endif
            const float d2_take = detail::dist2d(in.origin, lk.point);
            if (s.link_phase == PHASE_APPROACH && d2_take > 16.0f) {
                out.move_action = MOVE_SET_TARGET;
                out.move_target = lk.point;
                if (lk.link_kind == LINK_RUNOFF) {
                    const bool origin_crouch = in.link_stance_fix && (drop_stance_flags != 0u) &&
                                               (cb.query_point_stance != nullptr) &&
                                               (cb.query_point_stance(in.origin, cb.user) >= 2);
                    if (origin_crouch) {
                        out.move_flags = kFmFlagLink | drop_stance_flags;
                    } else {
                        out.move_flags = (lk.vmin > in.max_walk_speed * 0.98f)
                                             ? (kFmFlagLink | kFmFlagSprint)
                                             : kFmFlagLink;
                    }
                } else {
                    out.move_flags = kFmFlagLink | drop_stance_flags;
                }
            } else {
                s.link_phase = PHASE_EXECUTE;
                out.move_action = MOVE_SET_TARGET;
                out.move_target = lk.land;
#ifndef CORRIDOR_MUTANT_DROP_OVERHANG_BRAKES_AT_LAND
                // Overhang/near-lip & mid-drop crate/shelf fix (59-map d2<=20u drops + Care Package mid-drops):
                // while grounded on ANY elevated ledge/crate >18 u above lk.land.z and within < 24 u of lk.land along
                // the verified drop heading, project along the centerline past lk.point instead of letting FastMove
                // brake (<1 u) or reverse 180 deg at lk.land.xy! Once airborne or within <=18 u of land.z, steer to lk.land.
                if (in.drop_fix && in.on_ground && !on_ladder && !on_mantle &&
                    (lk.point.z > lk.land.z + 16.0f) &&
                    (in.origin.z > lk.land.z + 18.0f)
#ifdef CORRIDOR_MUTANT_DROP_OVERHANG_UPPER_ONLY
                    && (in.origin.z >= lk.point.z - 16.0f)
#endif
                ) {
                    float dir_x = 0.0f, dir_y = 0.0f;
                    detail::yaw_to_dir(lk.yaw, dir_x, dir_y);
                    const float tdx = lk.land.x - lk.point.x;
                    const float tdy = lk.land.y - lk.point.y;
                    const float td2 = std::sqrt(tdx * tdx + tdy * tdy);
                    if (td2 > 1.0f && (tdx * dir_x + tdy * dir_y) <= 0.1f * td2) {
                        dir_x = tdx / td2;
                        dir_y = tdy / td2;
                    }
                    const float land_along = tdx * dir_x + tdy * dir_y;
                    const float along_from_take =
                        (in.origin.x - lk.point.x) * dir_x + (in.origin.y - lk.point.y) * dir_y;
                    const float remain_to_land = land_along - along_from_take;
                    if (remain_to_land < 24.0f) {
                        const float proj_along =
                            (along_from_take + 32.0f > 48.0f) ? (along_from_take + 32.0f) : 48.0f;
                        out.move_target = Vec3f{
                            lk.point.x + proj_along * dir_x,
                            lk.point.y + proj_along * dir_y,
                            lk.land.z};
                    }
                }
#endif
                out.move_flags = (lk.link_kind == LINK_RUNOFF && drop_stance_flags == 0u)
                                     ? (kFmFlagLink | kFmFlagSprint)
                                     : (kFmFlagLink | drop_stance_flags);
            }
            return true;
        }

        // ---- Case C: Mantle (LINK_MANTLE == 3)
        if (lk.link_kind == LINK_MANTLE) {
#ifndef CORRIDOR_MUTANT_MANTLE_NO_COMBAT_ABORT
            // if not yet mid-mantle animation and an enemy is LIVE visible
            // (strictly in.target_visible, never stale lost-sight!), abort mantle immediately, add 4 s
            // avoid on that window link, and yield to combat strafe / fight_legs!
            if (!on_mantle && in.target_visible) {
                ++stats_.mantle_combat_aborts;
                add_avoid_link(s, lk.link_id, in.now_ms, false, kMantleCombatAbortAvoidMs);
                s.link_phase = PHASE_NONE;
                drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                out = CorridorOut{};
                return false;
            }
#endif
#ifndef CORRIDOR_MUTANT_MANTLE_SINGLE_JUMP_STALL
            // Legacy bailout when mantle_fix is OFF
            if (!in.mantle_fix && !on_mantle && s.link_phase == PHASE_EXECUTE) {
                const bool retries_spent = (s.jump_retries >= 3u) && ((in.now_ms - s.last_jump_pulse_ms) >= 450);
                const bool mantle_timed_out = (in.now_ms - s.link_start_ms) >= 2000;
                if (retries_spent || mantle_timed_out) {
                    ++stats_.proc_fails;
                    add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
                    s.link_phase = PHASE_NONE;
                    drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                    out = CorridorOut{};
                    return false;
                }
            }
#endif
            // assert hard_lock_view / kBodyFlagMantleLock ONLY while engine
            // on_mantle (pm_flags & 0x4) is actually true! Never hard-lock view during ground approach
            // or jump retries so Tier-3 Combat Aim keeps full control.
#ifdef CORRIDOR_MUTANT_MANTLE_LOCKS_ON_APPROACH
            out.body_flags |= botbody::kBodyFlagMantleLock;
            out.hard_lock_view = true;
            out.hard_lock_yaw = lk.yaw;
            out.hard_lock_pitch = 0.0f;
#endif
            if (on_mantle) {
                out.body_flags |= botbody::kBodyFlagMantleLock;
                out.hard_lock_view = true;
                out.hard_lock_yaw = lk.yaw;
                out.hard_lock_pitch = 0.0f;
                s.link_phase = PHASE_EXECUTE;
                out.move_action = MOVE_SET_TARGET;
                out.move_target = lk.land;
                out.move_flags = kFmFlagLink;
                return true;
            }
            if (in.mantle_fix) {
                const float dz = lk.land.z - lk.point.z;
                const bool is_tall_mantle = (dz > 60.0f);
                const float d2_take = detail::dist2d(in.origin, lk.point);
                float ax = 0.0f, ay = 0.0f;
                detail::yaw_to_dir(lk.yaw, ax, ay);
                const float dx_pt = in.origin.x - lk.point.x;
                const float dy_pt = in.origin.y - lk.point.y;
                const float signed_along = dx_pt * ax + dy_pt * ay;
                const float abs_across = std::fabs(-dx_pt * ay + dy_pt * ax);
                const float spd2d = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
                const float vel_along = in.velocity.x * ax + in.velocity.y * ay;
                const bool hold_frozen = in.hold_frozen_clock && ((in.pm_flags & kPmFrozen) != 0u);

                const bool stay_approach = is_tall_mantle
                    ? (d2_take > 16.0f &&
                       !(signed_along >= -8.0f && abs_across <= 16.0f) &&
                       !(spd2d < 35.0f && d2_take <= 24.0f && (in.now_ms - s.link_start_ms) >= 150))
                    : (d2_take > 20.0f);
                if (s.link_phase == PHASE_APPROACH && stay_approach) {
                    if (d2_take <= 40.0f) {
                        const float look_z = fastmove::clampf(lk.land.z, in.origin.z + 36.0f, in.origin.z + 75.0f);
                        out.has_corridor_look = true;
                        out.corridor_look_pt = Vec3f{in.origin.x + 64.0f * ax, in.origin.y + 64.0f * ay, look_z};
                        out.mantle_look_active = true;
                    }
                    out.move_action = MOVE_SET_TARGET;
                    out.move_target = lk.point;
                    out.move_flags = kFmFlagLink;
                    return true;
                }

                s.link_phase = PHASE_EXECUTE;
                if (s.mantle_exec_start_ms < 0) {
                    s.mantle_exec_start_ms = in.now_ms;
                    s.mantle_last_exec_ms = in.now_ms;
                }

                // Engine pm_time jump-fatigue reach check (short-circuit !jump_slowdown so fresh legs never deadlock).
                const bool jump_slowdown =
                    ((in.pm_flags & botnav::hal::GameTraits::PmFlags::kHardLanding) != 0u) &&
                    (in.pm_time_ms > 0) && (in.pm_time_ms <= 1800);
                float avail_reach_u = 99.0f;
                if (jump_slowdown) {
                    const float div = (in.pm_time_ms < 1700)
                        ? (1.0f + static_cast<float>(in.pm_time_ms) * (1.5f / 1700.0f))
                        : 2.5f;
                    avail_reach_u = 60.0f + 39.0f / div;
                }
#ifdef CORRIDOR_MUTANT_MANTLE_IGNORES_PM_TIME
                (void)avail_reach_u;
                (void)jump_slowdown;
                const bool fatigue_ok = true;
#else
                const bool fatigue_ok = !is_tall_mantle || !jump_slowdown || (avail_reach_u >= dz + 2.0f);
#endif
                int32_t dt_exec = (s.mantle_last_exec_ms >= 0) ? (in.now_ms - s.mantle_last_exec_ms) : 0;
                if (dt_exec < 0) dt_exec = 0;
                else if (dt_exec > 100) dt_exec = 100;
                s.mantle_last_exec_ms = in.now_ms;
                if (s.jump_retries == 0u && in.on_ground && !fatigue_ok && !hold_frozen) {
                    s.mantle_fatigue_wait_ms += dt_exec;
                    if (s.mantle_fatigue_wait_ms > 1800) s.mantle_fatigue_wait_ms = 1800;
                }

#ifdef CORRIDOR_MUTANT_MANTLE_CLOCKS_FROM_APPROACH
                const int32_t exec_el = in.now_ms - s.link_start_ms;
#else
                const int32_t exec_el = (s.mantle_exec_start_ms >= 0) ? (in.now_ms - s.mantle_exec_start_ms) : 0;
#endif
                const int32_t exec_budget_ms =
                    2000 + (s.mantle_fatigue_wait_ms < 1800 ? s.mantle_fatigue_wait_ms : 1800);
#ifdef CORRIDOR_MUTANT_MANTLE_HOP_LOOPS_TALL
                const bool tall_retry_impossible = false;
#else
                const bool tall_retry_impossible =
                    (dz > 75.0f) && (s.jump_retries >= 1u) && in.on_ground &&
                    ((in.now_ms - s.last_jump_pulse_ms) >= 450);
#endif
                const bool retries_spent =
                    tall_retry_impossible ||
                    ((s.jump_retries >= 3u) && ((in.now_ms - s.last_jump_pulse_ms) >= 450));
                const bool mantle_timed_out =
                    !hold_frozen && (s.mantle_exec_start_ms >= 0) && (exec_el >= exec_budget_ms);
                if (retries_spent || mantle_timed_out) {
                    ++stats_.proc_fails;
                    add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
                    s.link_phase = PHASE_NONE;
                    drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                    out = CorridorOut{};
                    return false;
                }

                // Continuous non-combat mantle facing through alignment, fatigue wait, and airborne jump-hold.
                const float look_z = fastmove::clampf(lk.land.z, in.origin.z + 36.0f, in.origin.z + 75.0f);
#ifdef CORRIDOR_MUTANT_MANTLE_DROPS_AIRBORNE_LOOK
                const bool emit_mantle_look = in.on_ground && (s.jump_retries == 0u);
#else
                const bool emit_mantle_look = true;
#endif
                if (emit_mantle_look) {
                    out.has_corridor_look = true;
                    out.corridor_look_pt = Vec3f{in.origin.x + 64.0f * ax, in.origin.y + 64.0f * ay, look_z};
                    out.mantle_look_active = true;
                }

                const float yaw_err = std::fabs(fastmove::angle_clamp_180(in.viewangles.y - lk.yaw));
#ifdef CORRIDOR_MUTANT_MANTLE_JUMPS_SIDEWAYS
                (void)yaw_err;
                const bool yaw_ok = true;
#else
                const bool yaw_ok = (yaw_err <= 48.0f);
#endif
#ifdef CORRIDOR_MUTANT_MANTLE_EARLY_JUMP
                (void)abs_across;
                (void)vel_along;
                (void)d2_take;
                const bool close_ok = !is_tall_mantle || (signed_along >= -8.0f);
#else
                const bool close_ok = !is_tall_mantle ||
                                      ((signed_along >= 2.0f) && abs_across <= 14.0f) ||
                                      (vel_along < 45.0f && abs_across <= 14.0f && d2_take <= 24.0f && exec_el >= 50);
#endif
                const bool stance_ok = ((in.pm_flags & 0x3u) == 0u);
                const bool hands_ok = !in.hold_fire_hands;
                const uint8_t max_retries =
#ifdef CORRIDOR_MUTANT_MANTLE_HOP_LOOPS_TALL
                    3u;
#else
                    (dz > 75.0f) ? 1u : 3u;
#endif
                uint32_t mf = kFmFlagLink;
                if (in.on_ground && !hold_frozen && s.jump_retries < max_retries &&
                    (in.now_ms - s.last_jump_pulse_ms) >= 450 &&
                    fatigue_ok && yaw_ok && close_ok && stance_ok && hands_ok) {
                    mf |= kFmFlagJump;
                    s.jump_pulsed = true;
                    s.last_jump_pulse_ms = in.now_ms;
                    ++s.jump_retries;
                } else if (!in.on_ground && s.jump_pulsed && (in.now_ms - s.last_jump_pulse_ms) <= 350) {
                    mf |= kFmFlagJump;
                }
                out.move_action = MOVE_SET_TARGET;
                out.move_target = lk.land;
                out.move_flags = mf;
                return true;
            }
            const float d2_take = detail::dist2d(in.origin, lk.point);
            if (s.link_phase == PHASE_APPROACH && d2_take > 20.0f) {
                out.move_action = MOVE_SET_TARGET;
                out.move_target = lk.point;
                out.move_flags = kFmFlagLink;
            } else {
                s.link_phase = PHASE_EXECUTE;
                out.move_action = MOVE_SET_TARGET;
                out.move_target = lk.land;
#ifdef CORRIDOR_MUTANT_MANTLE_SINGLE_JUMP_STALL
                // Negative mutant: single-shot jump_pulsed stalls face-first into window wall for 3,500 ms!
                uint32_t mf = kFmFlagLink;
                if (!s.jump_pulsed) {
                    mf |= kFmFlagJump;
                    s.jump_pulsed = true;
                }
                out.move_flags = mf;
#else
                // on ground, strictly single-frame (50 ms) FM_FLAG_JUMP rising-edge pulse
                // (cleared on intermediate ground frames so retries get a crisp rising edge); while
                // airborne through jump apex (<= 350 ms after launch), keep FM_FLAG_JUMP asserted
                // so dz > 60 u jump-mantles latch mid-air in IW5 PM_CheckForMantle, then clear at
                // >= 400 ms so any retry at >= 450 ms still sees a guaranteed 0->1 edge.
                uint32_t mf = kFmFlagLink;
                if (in.on_ground && s.jump_retries < 3u && (in.now_ms - s.last_jump_pulse_ms) >= 450) {
                    mf |= kFmFlagJump;
                    s.jump_pulsed = true;
                    s.last_jump_pulse_ms = in.now_ms;
                    ++s.jump_retries;
                    // Gentle non-combat Tier-4 look toward ledge on rising-edge jump frame when no live enemy
                    // (Tier-3 Combat Aim always overrides Tier-4 whenever an enemy appears!).
                    float lx = 0.0f, ly = 0.0f;
                    detail::yaw_to_dir(lk.yaw, lx, ly);
                    out.has_corridor_look = true;
                    out.corridor_look_pt = Vec3f{in.origin.x + 64.0f * lx, in.origin.y + 64.0f * ly,
                                                 in.origin.z + fastmove::clampf(in.eye_offset_z, 11.0f, 64.0f)};
#ifndef CORRIDOR_MUTANT_MANTLE_DROPS_AIRBORNE_JUMP
                } else if (!in.on_ground && s.jump_pulsed && (in.now_ms - s.last_jump_pulse_ms) <= 350) {
                    mf |= kFmFlagJump;
#endif
                }
                out.move_flags = mf;
#endif
            }
            return true;
        }

        // ---- Case D: Ladder & Ladder-Catch (LINK_LADDER == 4, LINK_CATCH == 5)
        if (lk.link_kind == LINK_LADDER || lk.link_kind == LINK_CATCH) {
            const bool going_up = (lk.land.z >= lk.point.z);
            if (on_ladder) {
                s.link_phase = PHASE_LADDER_RIDE;
                if (std::fabs(in.origin.z - s.ladder_last_z) >= 8.0f) {
                    s.ladder_last_z = in.origin.z;
                    s.ladder_stall_ms = in.now_ms;
                } else if ((in.now_ms - s.ladder_stall_ms) >= kLadderStallMs) {
                    // Stalled on ladder >= 2.5 s -> safe bailout & avoid link
                    ++stats_.proc_fails;
                    add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
                    s.link_phase = PHASE_NONE;
                    drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                    return false;
                }
                step_ladder_climb(s, in, going_up, false /*bailing*/, out);
                return true;
            }

            // Not yet latched onto ladder: run-up backtrack -> approach -> jump + 1-tick -normal snap!
            float ax = 0.0f, ay = 0.0f;
            detail::yaw_to_dir(lk.yaw, ax, ay);
            const float ru = fastmove::clampf(lk.runup > 0.0f ? lk.runup : 48.0f, 32.0f, 128.0f);
            const Vec3f back_pt{lk.point.x - ax * ru, lk.point.y - ay * ru, lk.point.z};
            const bool want_sprint = (lk.vmin > in.max_walk_speed * 0.98f);

            if (s.link_phase == PHASE_BACKTRACK) {
                if (detail::dist2d(in.origin, back_pt) <= 20.0f) {
                    s.link_phase = PHASE_APPROACH;
                } else {
                    out.move_action = MOVE_SET_TARGET;
                    out.move_target = back_pt;
                    out.move_flags = kFmFlagLink;
                    return true;
                }
            }

            const float d2_take = detail::dist2d(in.origin, lk.point);
            if (s.link_phase == PHASE_APPROACH && d2_take > 20.0f) {
                out.move_action = MOVE_SET_TARGET;
                out.move_target = lk.point;
                out.move_flags = want_sprint ? (kFmFlagLink | kFmFlagSprint) : kFmFlagLink;
                return true;
            }

            // Launch + immediate 1-tick hard_snap facing -ladderFaceNormal (0x4230d0!)
            s.link_phase = PHASE_EXECUTE;
            uint32_t mf = want_sprint ? (kFmFlagLink | kFmFlagSprint) : kFmFlagLink;
            if (lk.link_kind == LINK_CATCH && !s.jump_pulsed) {
                mf |= kFmFlagJump;
                s.jump_pulsed = true;
            }
            out.move_action = MOVE_SET_TARGET;
            out.move_target = lk.land;
            out.move_flags = mf;
            out.hard_lock_view = true;
            out.body_flags |= botbody::kBodyFlagLadderCatchLock;
            if (lk.has_meta && (lk.norm_x * lk.norm_x + lk.norm_y * lk.norm_y) > 0.01f) {
                out.hard_lock_yaw = detail::yaw_deg_of(-lk.norm_x, -lk.norm_y);
            } else {
                out.hard_lock_yaw = lk.yaw;
            }
            out.hard_lock_pitch = 0.0f;
            return true;
        }

        // ---- Case E: Jump / RunJump (LINK_JUMP == 6, LINK_RUNJUMP == 7)
        {
            // (c) Fail-fast on missed roof jump: once airborne and back on ground > 48 u below
            //     min(lk.point.z, lk.land.z), immediately abort + add_avoid_link + replan!
#ifndef CORRIDOR_MUTANT_JUMP_FALL_NO_FAILFAST
            const float min_link_z = (lk.point.z < lk.land.z) ? lk.point.z : lk.land.z;
            if (s.link_left_ground && in.on_ground && in.origin.z < (min_link_z - 48.0f)) {
                ++stats_.proc_fails;
                add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
                s.link_phase = PHASE_NONE;
                drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                out = CorridorOut{};
                out.goal_status = botbody::kGoalStatusMoving;
                out.move_action = MOVE_FM_OFF;
                return false;
            }
#endif

            float ax = 0.0f, ay = 0.0f;
            detail::yaw_to_dir(lk.yaw, ax, ay);
            const float ru = fastmove::clampf(lk.runup > 0.0f ? lk.runup : 64.0f, 32.0f, 128.0f);
            // Keep backtrack arrival strictly outside the 20 u takeoff zone even on 32 u short runups!
            const float back_arr_r = (ru * 0.35f < 20.0f) ? (ru * 0.35f) : 20.0f;
            const Vec3f back_pt{lk.point.x - ax * ru, lk.point.y - ay * ru, lk.point.z};
            const bool want_sprint = (lk.link_kind == LINK_RUNJUMP) || (lk.vmin > in.max_walk_speed * 0.98f);
            const float min_launch_spd = lk.vmin * 0.85f;
#ifdef CORRIDOR_MUTANT_JUMP_IGNORES_FORWARD_VELOCITY
            const float fwd_spd = std::hypot(in.velocity.x, in.velocity.y);
#else
            const float fwd_spd = in.velocity.x * ax + in.velocity.y * ay;
#endif

            // (b) Walkable PHASE_BACKTRACK guard: confirm continuous floor along lk.point -> back_pt
            //     within |dz| <= 18 u (via cb.is_point_walkable at z = lk.point.z) before backtracking.
            auto backtrack_walkable = [&]() noexcept -> bool {
#ifdef CORRIDOR_MUTANT_JUMP_BLIND_BACKTRACK
                return true;
#else
                if (!cb.is_point_walkable) return true;
                const Vec3f p25{lk.point.x - ax * (ru * 0.25f), lk.point.y - ay * (ru * 0.25f), lk.point.z};
                const Vec3f p50{lk.point.x - ax * (ru * 0.50f), lk.point.y - ay * (ru * 0.50f), lk.point.z};
                const Vec3f p75{lk.point.x - ax * (ru * 0.75f), lk.point.y - ay * (ru * 0.75f), lk.point.z};
                return cb.is_point_walkable(p25, cb.user) &&
                       cb.is_point_walkable(p50, cb.user) &&
                       cb.is_point_walkable(p75, cb.user) &&
                       cb.is_point_walkable(back_pt, cb.user);
#endif
            };

            if (s.link_phase == PHASE_BACKTRACK) {
                if (!backtrack_walkable()) {
                    if (fwd_spd < min_launch_spd) {
                        ++stats_.proc_fails;
                        add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
                        s.link_phase = PHASE_NONE;
                        drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                        out = CorridorOut{};
                        out.goal_status = botbody::kGoalStatusMoving;
                        out.move_action = MOVE_FM_OFF;
                        return false;
                    }
                    s.link_phase = PHASE_APPROACH;
                } else if (detail::dist2d(in.origin, back_pt) <= back_arr_r) {
                    s.link_phase = PHASE_APPROACH;
                } else {
                    out.move_action = MOVE_SET_TARGET;
                    out.move_target = back_pt;
                    out.move_flags = kFmFlagLink;
                    return true;
                }
            }

            const float d2_take = detail::dist2d(in.origin, lk.point);
            if (s.link_phase == PHASE_APPROACH && d2_take > 20.0f) {
                out.move_action = MOVE_SET_TARGET;
#ifdef CORRIDOR_MUTANT_JUMP_BRAKES_AT_TAKEOFF
                out.move_target = lk.point;
#else
                // (a) Pass-through acceleration: once within 28 u of takeoff lip, steer THROUGH
                //     lk.land (along lk.yaw) instead of lk.point so FastMove accelerates through takeoff!
                if (d2_take <= 28.0f) {
                    out.move_target = (detail::dist2d(lk.point, lk.land) >= 16.0f)
                        ? lk.land
                        : Vec3f{lk.point.x + ax * 64.0f, lk.point.y + ay * 64.0f, lk.point.z};
                } else {
                    out.move_target = lk.point;
                }
#endif
                out.move_flags = want_sprint ? (kFmFlagLink | kFmFlagSprint) : kFmFlagLink;
                return true;
            }

            // Projected forward-speed takeoff gate: never launch sideways or backward at <=20 u!
            // If backtrack is unwalkable, abort + avoid + replan; if walkable, backtrack for a real runup
            // (or accelerate forward through lk.land if already at back_pt, never pulsing jump backward).
            if (!s.jump_pulsed && lk.vmin > 0.0f && fwd_spd < min_launch_spd) {
                if (cb.is_point_walkable && !backtrack_walkable()) {
                    ++stats_.proc_fails;
                    add_avoid_link(s, lk.link_id, in.now_ms, s.link_older);
                    s.link_phase = PHASE_NONE;
                    drop_route(s, PlanCause{PlanWhy::kLinkFailed, lk.link_id});
                    out = CorridorOut{};
                    out.goal_status = botbody::kGoalStatusMoving;
                    out.move_action = MOVE_FM_OFF;
                    return false;
                }
                if (s.link_phase != PHASE_EXECUTE) {
                    if (detail::dist2d(in.origin, back_pt) > back_arr_r && fwd_spd <= 20.0f) {
                        s.link_phase = PHASE_BACKTRACK;
                        out.move_action = MOVE_SET_TARGET;
                        out.move_target = back_pt;
                        out.move_flags = kFmFlagLink;
                    } else {
                        s.link_phase = PHASE_APPROACH;
                        out.move_action = MOVE_SET_TARGET;
                        out.move_target = (detail::dist2d(lk.point, lk.land) >= 16.0f)
                            ? lk.land
                            : Vec3f{lk.point.x + ax * 64.0f, lk.point.y + ay * 64.0f, lk.point.z};
                        out.move_flags = want_sprint ? (kFmFlagLink | kFmFlagSprint) : kFmFlagLink;
                    }
                    return true;
                }
            }

            s.link_phase = PHASE_EXECUTE;
            uint32_t mf = want_sprint ? (kFmFlagLink | kFmFlagSprint) : kFmFlagLink;
            if (!s.jump_pulsed &&
                (in.now_ms < s.last_jump_pulse_ms || (in.now_ms - s.last_jump_pulse_ms) >= 150)) {
                mf |= kFmFlagJump;
                s.jump_pulsed = true;
                s.last_jump_pulse_ms = in.now_ms;
            }
            out.move_action = MOVE_SET_TARGET;
            out.move_target = lk.land;
            out.move_flags = mf;
            return true;
        }
    }

    std::array<SlotState, kMaxSlots> slots_{};
    CorridorStats stats_{};
    std::array<StepTrace, kMaxSlots> traces_{};  // only written here. trace() is for the black box
};

#if !defined(BOTNAV_USE_SPLIT_TU) || defined(BOTNAV_TU_BODY_IMPL)
#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
CorridorOut CorridorStepper::step_bot(int bot_ent, const CorridorIn& in, const CorridorCallbacks& cb) noexcept {
    CorridorOut out{};
    if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return out;
    ++stats_.steps;
    auto& s = slots_[static_cast<std::size_t>(bot_ent)];
    StepTrace& tr = traces_[static_cast<std::size_t>(bot_ent)];
    tr = StepTrace{};

    // Fail-closed whenever disabled, dead, remote seat, or goal_active != 1
    if (!in.corridor_enabled || !in.alive || in.remote_or_dead || in.goal_active != 1u) {
        if (s.bpr_active && cb.bpr_abort) {
            cb.bpr_abort(bot_ent, "corridor_idle", cb.user);
        }
        reset_active_goal(s);
        if (!in.alive) s.last_upward_climb_done_ms = -100000;
#ifndef CORRIDOR_MUTANT_A_DEATH_KEEPS_FAILED_LINKS
        if (in.mover_memory && !in.alive) s.avoid_count = 0u;  // a spawn or a new round clears them too
#endif
        if (in.corridor_enabled && in.alive && !in.remote_or_dead) {
            s.last_origin = in.origin;
            s.last_step_ms = in.now_ms;
            s.speed_2d = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
            s.is_stalled = false;
        } else {
            s.last_step_ms = -10000;
            s.speed_2d = 0.0f;
            s.is_stalled = false;
        }
        out.goal_status = botbody::kGoalStatusIdle;
        out.move_action = MOVE_FM_OFF;
        tr.order = OrderWhy::kNoGoal;
        return out;
    }

    // Update live per-slot motion/stall state for stair-safe anti-traffic-jam sidestepping:
    // Mark is_stalled ONLY when genuinely stalled (>= 500 ms stuck AND speed_2d < 20 u/s) on ground walk —
    // NEVER trigger on normal spawn acceleration, careful walking, or stair climbing!
    {
        const float vel2d = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
        if (s.last_step_ms >= 0 && in.now_ms > s.last_step_ms && (in.now_ms - s.last_step_ms) <= 500) {
            const float dt_s = static_cast<float>(in.now_ms - s.last_step_ms) * 0.001f;
            const float disp_spd = detail::dist2d(in.origin, s.last_origin) / dt_s;
            s.speed_2d = (disp_spd < vel2d) ? disp_spd : vel2d;
            // The time before the freeze still counts, and the frozen time doesn't. So a frozen bot isn't stalled
            // because of the freeze either.
#if defined(CORRIDOR_MUTANT_HOLDS_THE_CLOCK_UNFROZEN)
            if (in.hold_frozen_clock) s.stuck_ref_ms += in.now_ms - s.last_step_ms;
#elif defined(CORRIDOR_MUTANT_THE_FREEZE_RESETS_THE_CLOCK)
            if (in.hold_frozen_clock && (in.pm_flags & kPmFrozen) != 0u) s.stuck_ref_ms = in.now_ms;
#else
            const bool hold_frozen = in.hold_frozen_clock && (in.pm_flags & kPmFrozen) != 0u;
#ifdef CORRIDOR_MUTANT_PAUSE_STUCK_CLOCK_IGNORED
            const bool hold_wait = false;
#else
            const bool hold_wait = in.pause_stuck_clock;
#endif
            if (hold_frozen || hold_wait) {
                s.stuck_ref_ms += in.now_ms - s.last_step_ms;
            }
#endif
        } else {
            s.speed_2d = vel2d;
        }
        s.last_origin = in.origin;
        s.last_step_ms = in.now_ms;
        const bool link_or_done = s.arrived || s.bad_path || (s.link_phase != PHASE_NONE) ||
                                  ((in.pm_flags & 0xCu) != 0u);
        s.is_stalled = !link_or_done && s.has_goal &&
                       ((in.now_ms - s.stuck_ref_ms) >= 500) && (s.speed_2d < 20.0f);
    }

    // mover_memory: if the link that a goal waited for has ended, count the wait. And normal walking has to go on
    // without a break: any step that isn't one ends it.
    if (s.goal_wait_from_ms >= 0 && !s.bpr_active && s.link_phase == PHASE_NONE) count_goal_wait(s, in.now_ms);
    const int32_t walk_from_ms = s.walk_from_ms;
    s.walk_from_ms = -1;

    // Honor exact goal_radius down to 4 u (matches _bot_internal.gsc::bot_at_goal)
    const float eff_radius = (in.goal_radius >= 4.0f) ? in.goal_radius : 4.0f;
    const bool on_ladder = (in.pm_flags & 0x8u) != 0u;
    const bool on_mantle = (in.pm_flags & 0x4u) != 0u;

    // Detect brand-new goal ticket via monotonic goal_seq (or > 24 u goal change if seq == 0).
    // Non-zero -> zero transition (e.g. Brain -> melee_rush) also resets sticky arrived/bad_path!
    const bool seq_changed = (in.goal_seq != s.goal_seq && (in.goal_seq != 0u || s.goal_seq != 0u));
    const bool pos_changed = !s.has_goal ||
                             (in.goal_seq == 0u && detail::dist3d_sq(in.goal_pos, s.goal_pos) > 24.0f * 24.0f);
    // Polling a stored jump can end it, so it's only polled once in a step: here, if a goal may have to wait for it.
    bool polled = false;
    BprPollResult polled_result = BPR_IDLE;
    if (seq_changed || pos_changed) {
        if (in.mover_memory && s.bpr_active) {
            polled = true;
            polled_result = cb.bpr_poll ? cb.bpr_poll(bot_ent, cb.user) : BPR_FAILED;
        }
#ifndef CORRIDOR_MUTANT_IMPROMPTU_GOAL_SEQ_WIPE
        // NEVER wipe active PHASE_IMPROMPTU_AIR on mid-air Brain goal_seq updates!
        // Queue the new goal & mark route_valid=false so step_impromptu_air finishes touchdown cleanly
        // and replans immediately on the landing tick.
        if (s.link_phase == PHASE_IMPROMPTU_AIR) {
            s.has_goal = true;
            s.goal_seq = in.goal_seq;
            s.goal_pos = in.goal_pos;
            s.route_valid = false;
            s.next_plan = PlanCause{PlanWhy::kGoalInAir};
            s.plan_put_off = false;
            s.arrived = false;
            s.bad_path = false;
            new_goal_for_failed_links(s, in.mover_memory);
        } else
#endif
        if (in.mover_memory && link_moves_body(s, in, polled_result == BPR_TAIL)) {
            wait_for_link(s, in);
        } else {
            // A stored jump that has just ended can't be aborted, and one that has just failed counts as failed.
            if (polled && (polled_result == BPR_DONE_OK || polled_result == BPR_FAILED)) {
                s.bpr_active = false;
                if (polled_result == BPR_FAILED) {
                    ++stats_.bpr_fails;
                    add_avoid_link(s, s.active_link.link_id, in.now_ms, true);
                } else {
                    ++stats_.bpr_ok;
                }
            }
            if (s.bpr_active && cb.bpr_abort) {
                cb.bpr_abort(bot_ent, "new_goal", cb.user);
            }
            // An earlier goal waited for this link, and it has landed or just ended.
            if (s.goal_wait_from_ms >= 0) count_goal_wait(s, in.now_ms);
            if ((s.link_phase == PHASE_EXECUTE || s.link_phase == PHASE_LADDER_RIDE) &&
                (s.active_link.link_kind == LINK_LADDER || s.active_link.link_kind == LINK_CATCH) &&
                (s.active_link.land.z - s.active_link.point.z) > 48.0f &&
                in.on_ground && !on_ladder &&
                detail::dist2d(in.origin, s.active_link.land) <= 48.0f &&
                std::fabs(in.origin.z - s.active_link.land.z) <= 40.0f) {
                s.last_upward_climb_done_ms = in.now_ms;
            }
#ifdef BOTNAV_GAME_T4
            const bool keep_stall = in.preserve_stall_on_retarget && s.has_goal && !s.arrived && !s.bad_path &&
                                    s.stuck_ref_ms > 0 && in.now_ms >= s.stuck_ref_ms &&
                                    detail::dist3d_sq(in.origin, s.stuck_ref_pos) < (22.0f * 22.0f);
            const Vec3f saved_stuck_pos = s.stuck_ref_pos;
            const int32_t saved_stuck_ms = s.stuck_ref_ms;
#endif
            reset_active_goal(s);
            s.has_goal = true;
            s.goal_seq = in.goal_seq;
            s.goal_pos = in.goal_pos;
            new_goal_for_failed_links(s, in.mover_memory);
#ifdef BOTNAV_GAME_T4
            if (keep_stall) {
                s.stuck_ref_pos = saved_stuck_pos;
                s.stuck_ref_ms = saved_stuck_ms;
            } else {
                s.stuck_ref_pos = in.origin;
                s.stuck_ref_ms = in.now_ms;
            }
#else
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
#endif
        }
    }

    // Fight legs: kept until the route is asked next, or the goal changes (reset_active_goal above).
    if (in.replan_free) s.replan_free = true;
    if (in.force_replan_free && s.route_valid && !s.arrived && !s.bad_path &&
        s.link_phase == PHASE_NONE && !s.bpr_active && !in.fm_tail_active && !on_ladder && !on_mantle) {
        drop_route(s, PlanCause{PlanWhy::kOffRoute, 0u, 0, 0, s.replan_count, true});
    }

    // Terminal states for current goal ticket stay sticky until a new goal_seq arrives, EXCEPT when fight_legs
    // walked an arrived bot outside its goal radius and gave control back (s.replan_free): un-arrive and walk back!
#ifndef CORRIDOR_MUTANT_FIGHT_LEGS_KEEPS_STALE_ARRIVED
    if (s.arrived && s.replan_free) {
        const float d2_arr = detail::dist2d(in.origin, in.goal_pos);
        const float dz_arr = std::fabs(in.origin.z - in.goal_pos.z);
        if (d2_arr > eff_radius || dz_arr > 48.0f) {
            s.arrived = false;
            s.braking = false;
            s.route_done_brake = false;
            drop_route(s, PlanCause{PlanWhy::kOffRoute, 0u, 0, 0, s.replan_count, true});
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
        }
    }
#endif
    if (s.arrived) {
        out.goal_status = botbody::kGoalStatusArrived;
        out.move_action = MOVE_FM_OFF;
        tr.order = OrderWhy::kArrived;
        tr.arrive = s.arrived_with;
        return out;
    }
    if (s.bad_path) {
        out.goal_status = botbody::kGoalStatusBadPath;
        out.move_action = MOVE_FM_OFF;
        tr.order = OrderWhy::kBadPath;
        tr.bad_path = s.gave_up_with;
        return out;
    }

    // Prune expired avoid_links entries (20 s TTL)
    prune_avoid_links(s, in.now_ms);

    // ---- 1. Active BPR1 Exact Program Poll (owns FastMoveSlot until done/failed)
    if (s.bpr_active) {
#ifdef CORRIDOR_MUTANT_POLLS_A_STORED_JUMP_TWICE
        polled = false;
#endif
        const BprPollResult pr = polled ? polled_result : (cb.bpr_poll ? cb.bpr_poll(bot_ent, cb.user) : BPR_FAILED);
        if (pr == BPR_APPROACH || pr == BPR_TAIL) {
            out.goal_status = botbody::kGoalStatusLinkActive;
            out.link_kind = s.active_link.link_kind;
            out.move_action = MOVE_BPR_HOLD;
            trace_link(s, OrderWhy::kProgram, tr);
            if (on_mantle) out.body_flags |= botbody::kBodyFlagMantleLock;
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
            return out;
        }
        s.bpr_active = false;
        if (pr == BPR_DONE_OK) {
            ++stats_.bpr_ok;
            s.link_phase = PHASE_NONE;
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
        } else {
            ++stats_.bpr_fails;
            add_avoid_link(s, s.active_link.link_id, in.now_ms, s.link_older);
            s.link_phase = PHASE_NONE;
            drop_route(s, PlanCause{PlanWhy::kLinkFailed, s.active_link.link_id});
        }
    }

    // ---- 2.: Braking Arrival Check (only when NOT mid-link/ladder/mantle)
    // Early arrival requires |dz| <= 18 u (exact bot_at_goal match so bots walk all the way up stairs/slopes!);
    // 48 u Z fallback is admitted ONLY after nxt.kind == NEXT_DONE (genuinely floating goals).
    const bool link_busy = (s.link_phase != PHASE_NONE) || in.fm_tail_active || on_ladder || on_mantle;
    const float d2_goal = detail::dist2d(in.origin, in.goal_pos);
    const float dz_goal = std::fabs(in.origin.z - in.goal_pos.z);
    const float z_tol = s.route_done_brake ? 48.0f : 18.0f;
    if (!link_busy && d2_goal <= eff_radius && dz_goal <= z_tol) {
        if (!s.braking) {
            s.braking = true;
            s.brake_start_ms = in.now_ms;
        }
        const float vel_sq = detail::speed3d_sq(in.velocity);
        const bool stopped = in.on_ground && (vel_sq <= 1.0f);
        const bool brake_timeout_ok = in.on_ground &&
                                      ((in.now_ms - s.brake_start_ms) >= kBrakeMaxMs) &&
                                      (vel_sq <= 16.0f);
#ifdef CORRIDOR_MUTANT_ARRIVE_WHILE_SPRINTING
        // Negative mutant: emits kGoalStatusArrived immediately even at 280 u/s sprint!
        const bool can_arrive = true;
        (void)stopped;
        (void)brake_timeout_ok;
#else
        const bool can_arrive = stopped || brake_timeout_ok;
#endif
        out.move_action = MOVE_FM_OFF;
        tr.order = can_arrive ? OrderWhy::kArrived : OrderWhy::kBrake;
        tr.arrive = ArriveValues{d2_goal, dz_goal, eff_radius, z_tol, std::sqrt(vel_sq), in.on_ground,
                                        in.now_ms - s.brake_start_ms};
        if (can_arrive) {
            s.arrived_with = tr.arrive;
            s.arrived = true;
            ++stats_.arrivals;
            out.goal_status = botbody::kGoalStatusArrived;
        } else {
            out.goal_status = botbody::kGoalStatusMoving;
        }
        return out;
    }
    // Slid out of goal_radius while braking -> resume slow walk back inside
    if (s.braking && (d2_goal > eff_radius || dz_goal > z_tol)) {
        s.braking = false;
        s.route_done_brake = false;
    }

    // ---- 3. Active Procedural Off-Mesh Link / PHASE_IMPROMPTU_AIR State Machine
    // Runs BEFORE Combat Strafe Yield & query_next so mid-air impromptu jumps are exempt from
    // kStepZ=18 u snap fallback, Combat Strafe Yield, and kMaxReplans bad-path spirals!
    if (s.link_phase == PHASE_IMPROMPTU_AIR) {
#ifdef CORRIDOR_MUTANT_IMPROMPTU_AIR_STRAFE_CLOBBER
        // Negative mutant: lets Combat Strafe Yield clobber mid-air flight with FM_OFF!
        if (in.combat_strafe_yield && in.has_target) {
            ++stats_.strafe_yields;
            out.goal_status = botbody::kGoalStatusMoving;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
#endif
        if (step_impromptu_air(s, in, out)) {
            tr.order = OrderWhy::kImpromptuAir;
            tr.air_ms = in.now_ms - s.impromptu_start_ms;
            return out;
        }
        // Landed or failsafe tripped -> resume ground corridor seamlessly below
    } else if (s.link_phase != PHASE_NONE) {
        if (step_procedural_link(bot_ent, s, in, cb, out)) {
            trace_link(s, OrderWhy::kLink, tr);
            return out;
        }
        // Procedural link finished or failed -> continue into route_next / replan below
    }

    // ---- 4. Combat Strafe Yield (yield FM_OFF when in active combat or firing kill_tail outside links!)
#ifdef CORRIDOR_MUTANT_KILLTAIL_WALKS_AND_SPRINTS
    if (in.combat_strafe_yield && in.has_target && !in.fm_tail_active && !on_ladder && !on_mantle) {
#else
    if (in.combat_strafe_yield && (in.has_target || in.kill_tail_yield) && !in.fm_tail_active && !on_ladder && !on_mantle) {
#endif
#ifndef CORRIDOR_MUTANT_COMBAT_STRAFE_CLOBBER
        out.link_next = s.link_held;
        tr.order = OrderWhy::kYieldFight;
        ++stats_.strafe_yields;
        out.goal_status = botbody::kGoalStatusMoving;
        out.move_action = MOVE_FM_OFF;
        s.stuck_ref_pos = in.origin;
        s.stuck_ref_ms = in.now_ms;
        return out;
#endif
    }

    // ---- 5. Unplanned Ladder Bailout (bot ended up on a ladder outside an active link)
    if (on_ladder) {
        step_ladder_climb(s, in, false /*going_up*/, true /*bailing*/, out);
        out.step_kind = STEP_LADDER_BAILOUT;
        tr.order = OrderWhy::kLadder;
        out.link_kind = LINK_LADDER_BAIL;
        out.goal_status = botbody::kGoalStatusLinkActive;
        return out;
    }

    // ---- 6. Plan Route if Missing
    if (!s.route_valid) {
        if (!cb.plan_route) {
            trace_bad_path(s, BadPathValues{BadPathWhy::kNoRoute}, tr);
            s.bad_path = true;
            ++stats_.bad_paths;
            out.goal_status = botbody::kGoalStatusBadPath;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
        uint32_t av_ids[kMaxAvoidLinks]{};
        const auto ask = [&](bool with_older) noexcept -> RoutePlanResult {
            uint32_t n = 0u;
            for (uint32_t i = 0; i < s.avoid_count; ++i) {
                if (with_older || !s.avoid_links[i].older) av_ids[n++] = s.avoid_links[i].link_id;
            }
            ++stats_.plans;
            return cb.plan_route(bot_ent, in.origin, in.goal_pos, av_ids, n, in.health, cb.user);
        };
        tr.plan = s.plan_put_off ? PlanCause{PlanWhy::kDeferredAgain} : s.next_plan;
        RoutePlanResult pr{};
        // mover_memory: the links that failed for earlier goals may leave no way at all. Then it asks again without
        // them, in the same step. If that's put off, the next step asks only that again. If it finds a route, they're
        // forgotten. It's the same request for the same reason, so the black box gets the same reason twice.
        if (!in.mover_memory || !s.ask_without_older) {
            pr = ask(true);
#ifndef CORRIDOR_MUTANT_NO_WAY_WITH_OLDER_FAILED_LINKS
            s.ask_without_older = in.mover_memory && !pr.deferred && !pr.found && has_older_failed_link(s);
#endif
        }
        if (in.mover_memory && s.ask_without_older) {
            ++stats_.retries_without_older;
            pr = ask(false);
#ifdef CORRIDOR_MUTANT_FORGETS_THE_PUT_OFF_RETRY
            s.ask_without_older = false;
#endif
            if (!pr.deferred) s.ask_without_older = false;
            if (pr.found && !pr.deferred) {
                ++stats_.forgot_older;
                forget_older_failed_links(s);
            }
        }
        if (pr.deferred) {
            s.plan_put_off = true;
            tr.order = OrderWhy::kWaitRoute;
            ++stats_.defers;
            out.goal_status = botbody::kGoalStatusMoving;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
        if (!pr.found) {
            trace_bad_path(s, BadPathValues{BadPathWhy::kNoRoute}, tr);
            s.bad_path = true;
            ++stats_.bad_paths;
            out.goal_status = botbody::kGoalStatusBadPath;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
        const bool preserve_stuck = (s.next_plan.why == PlanWhy::kOffRoute && s.next_plan.free &&
                                     detail::dist2d_sq(in.origin, s.stuck_ref_pos) < 8.0f * 8.0f)
#ifdef BOTNAV_GAME_T4
            || (in.preserve_stall_on_retarget && s.next_plan.why == PlanWhy::kNewGoal &&
                s.stuck_ref_ms > 0 && in.now_ms >= s.stuck_ref_ms &&
                detail::dist3d_sq(in.origin, s.stuck_ref_pos) < (22.0f * 22.0f))
#endif
            ;
        s.route_valid = true;
        s.next_plan = PlanCause{};
        s.plan_put_off = false;
#ifndef CORRIDOR_MUTANT_FREE_REPLAN_WIPES_STUCK
        if (!preserve_stuck) {
            s.stuck_ref_pos = in.origin;
            s.stuck_ref_ms = in.now_ms;
        }
#else
        (void)preserve_stuck;
        s.stuck_ref_pos = in.origin;
        s.stuck_ref_ms = in.now_ms;
#endif
    }

    // ---- 7. Query Next Corridor Target (Q3 route_next)
    const NextStep nxt = cb.query_next
        ? cb.query_next(bot_ent, in.origin, in.velocity, cb.user)
        : NextStep{};

    // Fight legs: an off-route answer right after it gave the legs back is its own doing. Any other answer means the
    // bot is on its route, so the next off-route replan counts as usual.
    const bool off_route = (nxt.kind == NEXT_OFF_ROUTE || nxt.kind == NEXT_NONE);
    const bool free_replan = s.replan_free && off_route;
#ifndef CORRIDOR_MUTANT_FREE_REPLANS_NEVER_END
    s.replan_free = false;
#endif
#ifndef CORRIDOR_MUTANT_LINK_STAYS_NEXT
    s.link_held = false;                // set again below if a link is held back
#endif

    if (nxt.kind == NEXT_DONE) {
        // Route funnel finished: if within goal_radius enter braking (48 u Z fallback for floating goals)
        if (d2_goal <= eff_radius && dz_goal <= 48.0f) {
            s.route_done_brake = true;
            s.braking = true;
            s.brake_start_ms = in.now_ms;
            out.move_action = MOVE_FM_OFF;
            out.goal_status = botbody::kGoalStatusMoving;
            tr.order = OrderWhy::kBrake;
            tr.arrive = ArriveValues{d2_goal, dz_goal, eff_radius, 48.0f,
                                            std::sqrt(detail::speed3d_sq(in.velocity)), in.on_ground, 0};
            return out;
        }
        tr.arrive = ArriveValues{d2_goal, dz_goal, eff_radius, 48.0f,
                                        std::sqrt(detail::speed3d_sq(in.velocity)), in.on_ground, 0};
        emit_ground_walk(bot_ent, s, in, in.goal_pos, 1, d2_goal, cb, nullptr, out);
        walked(s, in, walk_from_ms);
        return out;
    }

    if (off_route) {
#ifndef CORRIDOR_MUTANT_GO_AROUND_WALK_DROPS_ROUTE
        if (in.go_around_walk) {
            tr.order = OrderWhy::kWalk;
            out.goal_status = botbody::kGoalStatusMoving;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
        if (in.avoid_bend_keep_route && in.has_avoid_bend && std::isfinite(in.avoid_bend_pt.x) &&
            std::isfinite(in.avoid_bend_pt.y) && std::isfinite(in.avoid_bend_pt.z)) {
            emit_ground_walk(bot_ent, s, in, in.avoid_bend_pt, 1, d2_goal, cb, nullptr, out);
            walked(s, in, walk_from_ms);
            return out;
        }
#endif
        drop_route(s, PlanCause{PlanWhy::kOffRoute, 0u, 0, 0, s.replan_count + (free_replan ? 0 : 1), free_replan});
#ifndef CORRIDOR_MUTANT_FIGHT_REPLAN_COUNTS
        if (free_replan) {
            ++stats_.free_replans;
        } else {
            ++s.replan_count;
        }
#else
        (void)free_replan;
        ++s.replan_count;
#endif
        if (s.replan_count > kMaxReplans) {
            trace_bad_path(s, BadPathValues{BadPathWhy::kOffRoute, -1, -1, s.replan_count, kMaxReplans}, tr);
            s.bad_path = true;
            ++stats_.bad_paths;
            out.goal_status = botbody::kGoalStatusBadPath;
            out.move_action = MOVE_FM_OFF;
        } else {
            trace_replan(s, OrderWhy::kWaitReplanOffRoute, tr);
            out.goal_status = botbody::kGoalStatusMoving;
            out.move_action = MOVE_FM_OFF;
        }
        return out;
    }

    // ---- 7b. Fight legs: stop before a new link. The bot waits on purpose, so it isn't stuck.
#ifndef CORRIDOR_MUTANT_STARTS_HELD_LINKS
    if (in.hold_links && nxt.kind == NEXT_LINK) {
        ++stats_.held_links;
        s.link_held = true;
        s.stuck_ref_pos = in.origin;
        s.stuck_ref_ms = in.now_ms;
        out.link_next = true;
        tr.order = OrderWhy::kHeldLink;
        tr.link_id = nxt.link_id;
        tr.link_kind = nxt.link_kind;
        out.goal_status = botbody::kGoalStatusMoving;
        out.move_action = MOVE_FM_OFF;
        return out;
    }
#endif

    // ---- 8. Stuck Detector (50 ms; only while unobstructed ground walking)
    if (detail::dist2d_sq(in.origin, s.stuck_ref_pos) >= 8.0f * 8.0f) {
        s.stuck_ref_pos = in.origin;
        s.stuck_ref_ms = in.now_ms;
        s.stuck_replanned = false;
    } else {
        const int32_t stuck_dt = in.now_ms - s.stuck_ref_ms;
        // mover_memory: replans for being stuck have their own count. Off, off-route replans count here too.
#ifndef CORRIDOR_MUTANT_OFF_ROUTE_REPLANS_COUNT_AS_STUCK
        int32_t& stuck_count = in.mover_memory ? s.stuck_replans : s.replan_count;
#else
        int32_t& stuck_count = s.replan_count;
#endif
        if (stuck_dt >= kStuckFailMs || (s.stuck_replanned && stuck_count >= kMaxReplans)) {
            trace_bad_path(s, BadPathValues{stuck_dt >= kStuckFailMs ? BadPathWhy::kStill : BadPathWhy::kReplansUsed,
                                            stuck_dt, kStuckFailMs, stuck_count, kMaxReplans,
                                            s.stuck_replanned}, tr);
            s.bad_path = true;
            ++stats_.bad_paths;
            out.goal_status = botbody::kGoalStatusBadPath;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
        const bool off_ground_wedged =
            (nxt.kind == NEXT_WALK) && !in.has_target &&
            (in.pm_flags & (kPmFrozen | 0xCu)) == 0u &&
            !in.on_ground && std::fabs(in.velocity.z) <= 25.0f &&
            (in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y) < 15.0f * 15.0f;
        const int32_t stall_replan_ms = off_ground_wedged ? kOffGroundWedgeReplanMs : kStuckReplanMs;
        if (stuck_dt >= stall_replan_ms && (!s.stuck_replanned || stuck_count < kMaxReplans)) {
            s.stuck_replanned = true;
            drop_route(s, PlanCause{PlanWhy::kStall, 0u, stuck_dt, stall_replan_ms});
            trace_replan(s, OrderWhy::kWaitReplanStall, tr);
            ++stuck_count;
            ++stats_.stuck_replans;
            if (nxt.kind == NEXT_LINK) {
                add_avoid_link(s, nxt.link_id, in.now_ms);
            }
            out.goal_status = botbody::kGoalStatusMoving;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
#ifndef CORRIDOR_MUTANT_NO_JAM_SIDESTEP
        // Fast jam-induced reroute: if stuck >= 750 ms behind a stalled/slow bot within 56 u,
        // trigger early replan (and avoid link if NEXT_LINK) so trailing bots peel off instead of 3-stacking!
        // With go_around_on, off on a plain walk (stays on before a link, 2.1 c).
#if defined(CORRIDOR_MUTANT_GO_AROUND_KEEPS_WALK_JAM_REPLAN)
        const bool allow_jam_replan = true;
#elif defined(CORRIDOR_MUTANT_GO_AROUND_DROPS_LINK_JAM_REPLAN)
        const bool allow_jam_replan = !in.go_around_on;
#elif defined(CORRIDOR_MUTANT_NO_FIT_JAM_NET_IGNORED)
        const bool allow_jam_replan = !in.go_around_on || nxt.kind == NEXT_LINK;
#else
        const bool allow_jam_replan = !in.go_around_on || nxt.kind == NEXT_LINK || in.go_around_no_fit;
#endif
        if (allow_jam_replan && stuck_dt >= 750 && !s.stuck_replanned) {
            const Vec3f fwd_tgt = (nxt.kind == NEXT_WALK || nxt.kind == NEXT_LINK) ? nxt.point : in.goal_pos;
            const float fdx = fwd_tgt.x - in.origin.x;
            const float fdy = fwd_tgt.y - in.origin.y;
            const float flen = std::sqrt(fdx * fdx + fdy * fdy);
            if (flen > 1.0f) {
                float dummy_lat = 0.0f;
                if (find_blocking_slot(bot_ent, in.block_mask, in.origin, fdx / flen, fdy / flen, in.now_ms, 56.0f,
                                       dummy_lat, tr.block, tr.block_at)) {
                    s.stuck_replanned = true;
                    drop_route(s, PlanCause{PlanWhy::kJam, 0u, stuck_dt, 750, 0, false, tr.block});
                    trace_replan(s, OrderWhy::kWaitReplanJam, tr);
                    ++stuck_count;
                    ++stats_.stuck_replans;
                    if (nxt.kind == NEXT_LINK && !in.mate_detour_exempt) {
                        add_avoid_link(s, nxt.link_id, in.now_ms, false, kMateLinkAvoidTtlMs);
                    }
                    out.goal_status = botbody::kGoalStatusMoving;
                    out.move_action = MOVE_FM_OFF;
                    return out;
                }
            }
        }
#endif
    }

    // ---- 9. Ordinary Ground Corridor Walk (NEXT_WALK)
    if (nxt.kind == NEXT_WALK) {
        const StepKind sk = detail::classify_step(on_ladder, in.origin.z, nxt.point.z);
        out.step_kind = sk;
        if (sk == STEP_LADDER_BAILOUT) {
            step_ladder_climb(s, in, false /*going_up*/, true /*bailing*/, out);
            tr.order = OrderWhy::kLadder;
            out.link_kind = LINK_LADDER_BAIL;
            out.goal_status = botbody::kGoalStatusLinkActive;
            return out;
        }
        emit_ground_walk(bot_ent, s, in, nxt.point, nxt.area_stance, d2_goal, cb, &nxt, out);
        walked(s, in, walk_from_ms);
        return out;
    }

    // ---- 10. Off-Mesh Link Execution (NEXT_LINK): Try BPR1 Exact Program First, Else Procedural!
    if (nxt.kind == NEXT_LINK) {
        // If a mantle/ladder landing is occupied by a slow/stationary teammate (and NOT in
        // first-5s spawn rush or on an Infected survivor fortress), apply a SHORT 3.5 s temporary
        // link avoid + replan (strictly separate from 20 s geometry failure backoff!).
        const bool is_climb_or_mantle = (nxt.link_kind == LINK_MANTLE ||
                                         nxt.link_kind == LINK_LADDER ||
                                         nxt.link_kind == LINK_CATCH);
#ifdef CORRIDOR_MUTANT_MATE_LANDING_IGNORES_EXEMPT
        const bool mate_landing_block = is_climb_or_mantle && nxt.landing_mate_blocked;
#else
        const bool mate_landing_block = is_climb_or_mantle && nxt.landing_mate_blocked && !in.mate_detour_exempt;
#endif
        if (mate_landing_block) {
#ifdef CORRIDOR_MUTANT_MATE_LANDING_USES_20S_TTL
            add_avoid_link(s, nxt.link_id, in.now_ms, false, kAvoidLinkTtlMs);
#else
            add_avoid_link(s, nxt.link_id, in.now_ms, false, kMateLinkAvoidTtlMs);
#endif
            ++stats_.mate_link_detours;
            drop_route(s, PlanCause{PlanWhy::kJam, nxt.link_id, 0, 0});
            trace_replan(s, OrderWhy::kWaitReplanJam, tr);
            out.goal_status = botbody::kGoalStatusMoving;
            out.move_action = MOVE_FM_OFF;
            return out;
        }
        s.active_link = nxt;
        s.link_older = false;  // this goal's own link
        // Try BPR1 exact program store first (for non-pane links)
        if (nxt.link_kind != LINK_PANE && cb.bpr_try_arm &&
            cb.bpr_try_arm(bot_ent, nxt.link_id, in.health, cb.user)) {
            s.bpr_active = true;
            ++stats_.bpr_arms;
            trace_link(s, OrderWhy::kProgram, tr);
            out.goal_status = botbody::kGoalStatusLinkActive;
            out.link_kind = nxt.link_kind;
            out.move_action = MOVE_BPR_HOLD;
            return out;
        }
        // Start procedural link execution
        begin_procedural_link(s, nxt, in.now_ms);
        ++stats_.proc_links;
        if (step_procedural_link(bot_ent, s, in, cb, out)) {
            trace_link(s, OrderWhy::kLink, tr);
        } else if (in.drop_fix && s.route_valid) {
#ifndef CORRIDOR_MUTANT_DROP_TICK0_STALE_ROUTE
            drop_route(s, PlanCause{PlanWhy::kOffRoute, 0u, 0, 0, s.replan_count, true});
#endif
            out.goal_status = botbody::kGoalStatusMoving;
            out.move_action = MOVE_FM_OFF;
            trace_replan(s, OrderWhy::kWaitReplanOffRoute, tr);
        } else {
            trace_replan(s, OrderWhy::kWaitReplanLink, tr);
        }
        return out;
    }

    out.goal_status = botbody::kGoalStatusMoving;
    out.move_action = MOVE_FM_OFF;
    tr.order = OrderWhy::kNoCase;
    tr.next_kind = nxt.kind;
    return out;
}

#endif  // !BOTNAV_USE_SPLIT_TU || BOTNAV_TU_BODY_IMPL

}  // namespace botcorridor
