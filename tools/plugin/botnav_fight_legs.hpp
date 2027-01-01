#pragma once
#include "hal/game_traits.hpp"
// In a fight, a bot keeps moving: it advances on its route, or it makes irregular sidesteps while it aims and shoots
// (combat strafe & evasion legs for tactical movement).
//
// Pure logic, no engine calls, so fight_legs_selftest.py can run it offline. Not in this version, because gameplay
// said to leave retreats out: Back off, Run, the exit search and the retreat triggers. Also not: Hold and Re-peek.
//
// Today, a bot with a target stands still (the corridor's combat strafe yield). With the switch on, from the first
// sight of a target until 0.4 s after the last one, this rule controls the legs. It answers one of four things:
//   kNotMine   nothing changes, the old yield included
//   kAdvance   the corridor walks on along its route, without sprinting (no_sprint), with a slight sideways bias
//              (bias: a flat offset for the corridor's target, only where the floor beside the route is safe)
//   kStep      walk to step_to instead, without sprinting. The corridor must not walk the bot
//   kHold      the legs stop. The corridor must not walk the bot
// Exactly one system has the legs at each step: the corridor if corridor_walks is set, else this rule.
//
// ADVANCE, if its goal is open and at least one of these holds: the bot is already pushing; its goal is urgent; or
// the enemy is beyond its gun's good range and the bot wasn't hit in the last second. It doesn't advance into a new
// link (a jump, ladder, mantle or drop), because the body can't aim there. An urgent goal may.
// FIGHT ON, otherwise: sidesteps of 40 to 90 units, staying within 90 units of where the fight began. If no step is
// safe, it holds its ground. A choice lasts at least 0.8 s. It ends early if the target dies, the goal becomes
// urgent, or Advance can't go on (the path fails, it arrives, or a link comes up). A protected action ends control.
// AT A CHECKED SPOT it neither steps nor advances, unless an urgent goal needs it to move.
//
// A SAFE STEP: every 8 units along the step, and for 16 units past its end, there is floor. From point to point, the
// height changes by 8 units at most, and the areas are the same or joined by a walk (never by a link). The step
// doesn't cross a teammate's reserved line of fire, doesn't pass close to a teammate, and stays near its anchor if
// it has one (below).
//
// NO HIDDEN POSITIONS. The only enemy position here is seen_at, the feet of the target where the eyes last saw it.
// In the 0.4 s after the last sight, it has to be the place from that sight. There is no input for where an enemy
// really is, and no sight check.
//
// The switch is bots_fight_legs, off by default. It needs bots_lost_sight, the native body, the corridor and the fast
// mover; the glue passes `on` only with all of them. Off: no decision, no random number, no floor check, no count.
//
// WIRING (in botnav_body_glue.inl). Call step() once per body step, after lost sight and the knife rush
// are known and before the corridor's step.
//   protected_bits  what must not be interrupted (Protected below). A link or jump in the air, a stored jump program
//                   and a jump that is being set up all count as kProtLink.
//   urgent          the goal is urgent or must-do AND needs the bot to move (not a place it already holds)
//   pushing         the brain's intent is INTENT_BLOODLUST_PUSH or INTENT_BREACH_PUSH
//   goal_open       an active goal that the bot hasn't reached. path_failed: the corridor's bad path
//   link_next       the corridor's own answer from its last step (CorridorOut.link_next). In Advance, pass it
//                   hold_links unless the goal is urgent
//   enemy_died      the target it had at the last step has died since
//   good_range_u    good_range() of its gun. side_speed_u: its sideways speed now, gun and sights included
//   route_to        the corridor's next point (g_next_corner), with the same level and goal_seq; has_route if it's valid
//   anchored        at an objective it has reached: anchor is the goal, anchor_u how far from it a step may end.
//                   The corridor keeps "arrived" until the next goal, so nothing else keeps the bot near it
//   floor_at(p)     the floor at p, at most one step above or below it (Planner::project() without a radius), and only
//                   where a standing bot fits: the area has stance 1 at most and isn't kAreaNoStand
//   joined(a, b)    Planner::joined(): the two areas share a two-way walk portal. A link doesn't count
// Then: out.no_sprint -> pace_pref 1 becomes 2. Advance: combat_strafe_yield = false, plus the bias, with the mover's
// own walkable check. Step: fmglue::set_target(step_to, flags without sprint) instead of set_off(). Hold: set_off().
// The old yield stays on for Step and Hold, so the corridor keeps its goal and route and doesn't count as stuck.
// out.gave_back (control ended, or Advance took over): the bot may be off its route, so its next replan must not count
// towards bad_path (CorridorIn.replan_free). It's set for one step.
// Call clear(bot) in the slot resets (death, spawn, disconnect), clear_all() at a round or map change, and seed() with
// the match seed. take_row() gives each ended fight once, for the log.
#include "botnav_archetype_style.hpp"
#include "botnav_skill_sheet.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botlegs {

// The same size as botbody::kBotBodyMaxSlots; the glue asserts it.
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;

// From the plan. Most are "proposed".
constexpr std::int32_t kAfterSightMs = 400;
constexpr std::int32_t kChoiceMs = 800;
constexpr std::int32_t kHitMs = 1000;
constexpr float kStepMinU = 40.0f;
constexpr float kStepMaxU = 90.0f;
constexpr float kFightRadiusU = 90.0f;

// Chosen here.
constexpr float kDrawMinU = 48.0f;             // a normal step; only the short fallback is kStepMinU
constexpr float kTurnDeg = 30.0f;              // off the line across the enemy's direction, either way
constexpr float kOtherSide = 0.7f;             // the chance that the next step goes the other way
constexpr float kFloorEveryU = 8.0f;
constexpr float kPastU = 16.0f;                // floor needed past the end of a step
constexpr float kRiseU = 8.0f;                 // height change from point to point
constexpr float kMateU = 40.0f;                // flat, from a step to a teammate
constexpr float kMateZ = 72.0f;                // a teammate on another floor doesn't count
constexpr float kArriveU = 8.0f;
constexpr float kTimeFactor = 1.5f;            // a step ends after this much of its expected time
constexpr float kSlowestUps = 40.0f;
constexpr std::int32_t kPauseMaxMs = 250;
constexpr std::int32_t kRetryMs = 300;         // after no step was safe
constexpr float kBiasMinU = 8.0f;
constexpr float kBiasMaxU = 16.0f;
constexpr float kBiasAheadU = 32.0f;
constexpr std::int32_t kBiasMinMs = 800;
constexpr std::int32_t kBiasMaxMs = 1600;
constexpr float kTeleportU = 100.0f;           // more than this in one step isn't walking

// Fight Legs v2: ADS- & stance-normalized combat-safe stall brake.
// Evaluates net closing progress toward step_to over 0.30-0.40 s (6-8 ticks at 20 Hz) relative to the bot's
// current movement speed cap. On stall: abort step, stop-and-hold in place (NEVER blind opposite bounce),
// and cool down that blocked vector so the bot doesn't immediately re-push the same obstacle.
constexpr std::int32_t kStallWarmupMs = 100;        // 2 ticks at 20 Hz for PM_Accelerate / friction reversal
constexpr std::int32_t kStallFirstWindowMs = 250;   // 100 ms warmup + 250 ms = 350 ms (7 ticks) from step start
constexpr std::int32_t kStallMidWindowMs = 350;     // 7 ticks after hitting a mid-step dynamic blocker
constexpr std::int32_t kStallMaxWindowMs = 400;     // 8 ticks hard cap when net progress < 1 u
constexpr float kStallProgressRatio = 0.35f;        // trigger if closing progress collapses below 35% of expected
constexpr float kStallResetU = 4.0f;                // rolling anchor advances after closing >= max(4 u, 25% exp)
constexpr float kStallMinExpU = 4.0f;               // minimum expected progress before ratio trigger fires
constexpr float kStallMinUps = 12.0f;               // conservative floor for very slow (prone ADS) speed cap
constexpr std::int32_t kStallHitGraceMs = 150;      // 3 ticks grace after incoming hit-flinch
constexpr std::int32_t kStallHitGraceCapMs = 100;   // cap total hit-flinch grace per step (<= 450 ms wall push cap)
constexpr std::int32_t kStallHoldMs = 400;          // stop-and-hold in place after stall (never blind bounce)
constexpr std::int32_t kStallDirCooldownMs = 1500;  // cooldown on the blocked unit direction vector
constexpr float kStallBlockCos = 0.45f;             // ~63 deg cone (covers full +/-30 deg same-side turn; never opposite side)
constexpr float kStallClearDistU = 32.0f;           // moving away from stall point clears local obstacle cone

// Combat Movement Tuning Rev 4 Section 3.4B: in-fight duck & weave (crouch-strafe evasion).
constexpr float kCrouchWeaveMinDistU = 140.0f;
constexpr float kCrouchWeaveMaxDistU = 1050.0f;
constexpr std::int32_t kCrouchWeaveMinHoldMs = 300;
constexpr std::int32_t kCrouchWeaveCdMs = 1100;
constexpr std::int32_t kCrouchWeaveSlowCdMs = 1400;     // Casual / Unc (!sync_reversal)
constexpr std::int32_t kCrouchWeaveHitWindowMs = 250;

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline float flat_dist(const V3& a, const V3& b) noexcept {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
}

// Pick the nearest cover-corner tuck point within 0..max_dist_u that does not step closer to
// enemy_ref. Accepts candidates inside 12 u so a tucked bot stays latched to its cover point.
struct CoverTuckPick {
    bool  found = false;
    V3    pos{};
    float dist_u = 0.0f;
};

inline CoverTuckPick pick_cover_tuck_candidate(
    V3 origin, V3 enemy_ref, const V3* cands, std::size_t cand_n, float max_dist_u = 120.0f) noexcept {
    CoverTuckPick res{};
    if (cands == nullptr || cand_n == 0u) return res;
    const float cur_ed = flat_dist(origin, enemy_ref);
    float best_d = 1e9f;
    for (std::size_t i = 0u; i < cand_n; ++i) {
        const V3& c = cands[i];
        const float d = flat_dist(origin, c);
        if (d > max_dist_u || d >= best_d) continue;
        if (flat_dist(c, enemy_ref) < cur_ed - 8.0f) continue;
        best_d = d;
        res.found = true;
        res.pos = c;
        res.dist_u = d;
    }
    return res;
}

// The old script's preferred distances (docs/reviews/fight-movement-.md). They were meant for something
// else, so the long-range test and the clips have to show whether they fit.
enum class Gun : std::uint32_t {
    kOther = 0u, kShotgun, kAkimbo, kPistol, kSmg, kRifle, kLmg, kSniper
};

constexpr float good_range(Gun gun) noexcept {
    switch (gun) {
        case Gun::kShotgun: return 240.0f;
        case Gun::kAkimbo:  return 300.0f;
        case Gun::kPistol:  return 380.0f;
        case Gun::kSmg:     return 450.0f;
        case Gun::kRifle:   return 850.0f;
        case Gun::kLmg:     return 1050.0f;
        case Gun::kSniper:  return 1900.0f;
        case Gun::kOther:   break;
    }
    return 800.0f;
}

// Engine 0x422120 (tactical-step0-facts-.md Sec 2, fight-legs-v2.md):
// full-ADS speed multiplier (conservative floor: 0.32 for AR/LMG/sniper/shotgun, 0.72 for SMG/pistol/akimbo).
constexpr float ads_speed_scale(Gun gun) noexcept {
    switch (gun) {
        case Gun::kSmg:
        case Gun::kPistol:
        case Gun::kAkimbo: return 0.72f;
        case Gun::kRifle:
        case Gun::kLmg:
        case Gun::kSniper:
        case Gun::kShotgun:
        case Gun::kOther:  break;
    }
    return 0.32f;
}

// Engine 0x422120: standing 1.0, crouched 0.65, prone 0.15.
constexpr float stance_speed_scale(std::uint8_t stance) noexcept {
    if (stance == 1u) return 0.65f;
    if (stance >= 2u) return 0.15f;
    return 1.0f;
}

// Expected sideways speed cap (u/s) from base hipfire walk speed, weapon class, ADS fraction [0, 1], and stance.
inline float expected_side_speed(float walk_speed_u, Gun gun, float ads_frac, std::uint8_t stance) noexcept {
    const float w = (std::isfinite(walk_speed_u) && walk_speed_u > 0.0f) ? walk_speed_u : 190.0f;
    const float a = std::isfinite(ads_frac) ? std::clamp(ads_frac, 0.0f, 1.0f) : 0.0f;
    const float ads_mult = 1.0f - (1.0f - ads_speed_scale(gun)) * a;
    return w * 0.8f * ads_mult * stance_speed_scale(stance);
}

// What fight legs never takes over.
enum Protected : std::uint32_t {
    kProtLink    = 1u << 0,    // a link, a jump in the air or being set up, or a stored jump program
    kProtLadder  = 1u << 1,
    kProtMantle  = 1u << 2,
    kProtKnife   = 1u << 3,    // a knife rush
    kProtShield  = 1u << 4,    // a riot shield
    kProtPlant   = 1u << 5,    // planting or defusing
    kProtThrow   = 1u << 6,
};
constexpr std::uint32_t kProtAll = (1u << 7) - 1u;

// A teammate's reserved line of fire, flat. Trade spots will fill it; until then there are none.
struct Lane {
    V3 a{};
    V3 b{};
};

struct Floor {
    bool ok = false;
    float z = 0.0f;
    std::uint32_t area = 0u;
};

// What the body knows about the bot at this step.
struct In {
    std::int32_t now_ms = 0;
    bool alive = false;
    bool remote = false;
    std::uint32_t protected_bits = 0u;

    bool has_target = false;
    bool visible = false;              // noticed or only being noticed: both count
    int target_ent = -1;
    std::int32_t no_trace_ms = 0;      // since the last sight
    V3 seen_at{};                      // the target's feet at that sight
    bool enemy_died = false;

    V3 origin{};
    std::int32_t hit_ms = -100000;     // when it was last hit
    float good_range_u = 800.0f;
    float side_speed_u = 150.0f;

    bool at_spot = false;              // a checked firing or holding spot
    bool urgent = false;
    bool pushing = false;
    bool goal_open = false;
    bool path_failed = false;
    bool link_next = false;
    bool has_route = false;
    V3 route_to{};

    bool anchored = false;
    V3 anchor{};
    float anchor_u = 0.0f;

    const Lane* lanes = nullptr;
    std::size_t lane_n = 0u;
    const V3* mates = nullptr;         // living teammates, without the bot itself
    std::size_t mate_n = 0u;

    // ADS/stance-normalized stall brake inputs (default-safe for callers that don't fill them yet).
    // When walk_speed_u > 0, the rule computes expected sideways speed via expected_side_speed(walk_speed_u, gun,
    // ads_frac, stance); otherwise it falls back to side_speed_u scaled by stance (and ads_frac if non-zero).
    float walk_speed_u = 0.0f;
    float ads_frac = 0.0f;             // 0..1; also splits stall telemetry into ADS (>= 0.5) vs hipfire
    std::uint8_t stance = 0u;          // 0 = standing, 1 = crouched, 2 = prone
    Gun gun = Gun::kOther;
    bool stall_brake = true;           // active when fight legs is on (fight legs itself is off by default)

    // Archetype & Weapon Expression v2.0 + Difficulty v3.2 inputs (all default-safe = today's behavior).
    bool style_enabled = false;
    botstyle::FightLegsStyleSlice style{};
    bool fight_stance_enabled = false; // bots_fight_stance: CQC jump/drop-shot & sustained crouch-plant
    std::int32_t clip_ammo = 30;
    bool is_reloading = false;
    bool weapon_ready = true;
    bool near_cover_corner = false;    // enables Pump/Bolt Peek-Pop-Tuck when chambering near cover
    bool has_cover_tuck = false;
    V3 cover_tuck_pos{};
    bool firing_sustained = false;     // Heavy/Camper/Marksman crouch-plant on sustained bursts
    bool dropshot_active = false;      // true while committed to active prone dropshot (holds still)
    bool stance_ready = true;          // Stage B fix: false during kVisOrientOnly so stance_rolled isn't burned early
    bool hold_launcher_settle = false; // hold still standing (no strafe/kAdvance/jumpshot) while launcher settles
    bool cover_duck_active = false;    // Believable Shooting #4: real-bullet hit >1000 u in open -> bias toward cover_tuck_pos
    // Combat Movement Tuning Rev 4 Section 3.4B (default-safe = exact legacy / WaW T4 behavior).
    bool crouch_weave_enabled = false; // bots_crouch_weave > 0 && bots_fight_stance > 0
    bool jumpshot_active = false;      // live trigger_fight_jumpshot || fight_jump_air_now (not latched kJumpShot!)
    // Part A retreat pipeline fix: active INTENT_COVER_RETREAT in transit breaks kFightOn on tick 0 with sprint allowed.
    bool retreating_to_cover = false;
};

enum class Choice : std::uint32_t { kNotMine = 0u, kAdvance = 1u, kStep = 2u, kHold = 3u };
constexpr std::size_t kChoices = 4u;

enum class FightStance : std::uint8_t { kStand = 0u, kCrouchPlant = 1u, kJumpShot = 2u, kDropShot = 3u };

struct Out {
    Choice choice = Choice::kNotMine;
    bool corridor_walks = true;        // the corridor has the legs; else this rule has them
    bool no_sprint = false;
    V3 step_to{};                      // kStep only
    V3 bias{};                         // kAdvance only: a flat offset, zero for none
    bool gave_back = false;            // the corridor has the legs again, after this rule had walked the bot
    // Archetype & Weapon Expression v2.0 outputs (safe defaults when style_enabled == false)
    FightStance fight_stance = FightStance::kStand;
    bool peek_pop_tuck_active = false;
    bool bolt_weave_active = false;
    bool hipfire_stride_active = false;
    bool crouch_weave_active = false;  // Rev 4: in-fight duck & weave dip active this tick
};

enum class End : std::uint32_t { kLostSight = 0u, kNoTarget = 1u, kProtected = 2u, kGone = 3u, kOff = 4u };

// One fight under fight legs' control, for the log and the live test.
struct FightRow {
    int bot = -1;
    std::int32_t began_ms = 0;
    std::int32_t ended_ms = 0;
    End end = End::kNoTarget;
    std::int32_t advance_ms = 0;       // time by choice, up to the next step each time
    std::int32_t fight_on_ms = 0;      // Step, its pauses, and holding because no step was safe
    std::int32_t spot_ms = 0;          // holding at a checked spot
    float moved_u = 0.0f;              // flat path length while Fight on was chosen
    float farthest_u = 0.0f;           // from where the fight began, while Fight on was chosen
    std::uint32_t steps = 0u;          // started
    std::uint32_t arrived = 0u;
    std::uint32_t timed_out = 0u;
    std::uint32_t no_safe = 0u;        // searches that found no safe step
    std::uint32_t stalled = 0u;        // steps aborted by the combat-safe stall brake
    std::uint32_t stalled_ads = 0u;    // of those, while ADS (ads_frac >= 0.5)
    std::uint32_t stalled_hip = 0u;    // of those, while hipfire (ads_frac < 0.5)
    std::int32_t stall_push_ms_sum = 0;
    std::int32_t stall_push_ms_max = 0;
};

struct Counters {
    // With the switch on only.
    std::uint64_t fights = 0u;
    std::array<std::uint64_t, kChoices> answers{};       // body steps by answer, from the first sight on
    std::uint64_t changes = 0u;                          // Advance to Fight on, or back
    std::uint64_t early = 0u;                            // of those, before the 0.8 s
    std::uint64_t steps = 0u;
    std::uint64_t short_steps = 0u;                      // of those, the short fallback
    std::uint64_t no_safe = 0u;
    std::uint64_t biased = 0u;                           // Advance steps with a sideways bias
    std::uint64_t floors = 0u;                           // floor checks
    std::uint64_t worst_floors = 0u;                     // in one body step
    std::uint64_t stalled = 0u;                          // steps aborted by the stall brake
    std::uint64_t stalled_ads = 0u;                      // of those, while ADS
    std::uint64_t stalled_hip = 0u;                      // of those, while hipfire
};

namespace detail {

inline std::uint64_t mix(std::uint64_t x) noexcept {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

// Do the flat segments a-b and c-d touch?
inline bool segments_touch(const V3& a, const V3& b, const V3& c, const V3& d) noexcept {
    const auto side = [](const V3& p, const V3& q, const V3& r) {
        return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
    };
    const auto within = [](const V3& p, const V3& q, const V3& r) {
        return (std::min)(p.x, q.x) <= r.x && r.x <= (std::max)(p.x, q.x) &&
               (std::min)(p.y, q.y) <= r.y && r.y <= (std::max)(p.y, q.y);
    };
    const float s1 = side(a, b, c);
    const float s2 = side(a, b, d);
    const float s3 = side(c, d, a);
    const float s4 = side(c, d, b);
    if (((s1 > 0.0f && s2 < 0.0f) || (s1 < 0.0f && s2 > 0.0f)) &&
        ((s3 > 0.0f && s4 < 0.0f) || (s3 < 0.0f && s4 > 0.0f))) {
        return true;
    }
    return (s1 == 0.0f && within(a, b, c)) || (s2 == 0.0f && within(a, b, d)) ||
           (s3 == 0.0f && within(c, d, a)) || (s4 == 0.0f && within(c, d, b));
}

// Does the flat step from-to get close to a teammate? Not if it only moves away from them.
inline bool meets_mate(const V3& from, const V3& to, const V3& mate) noexcept {
    if (!finite(mate) || std::fabs(mate.z - from.z) > kMateZ) return false;
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1.0f) return false;
    const float t = std::clamp(((mate.x - from.x) * dx + (mate.y - from.y) * dy) / len2, 0.0f, 1.0f);
    if (t <= 0.0f) return false;
    const V3 at{from.x + dx * t, from.y + dy * t, from.z};
    return flat_dist(at, mate) < kMateU;
}

}  // namespace detail

class Table {
public:
    // Call once per body step.
    template <class FloorFn, class JoinedFn>
    Out step(bool on, int bot, const In& in, FloorFn&& floor_at, JoinedFn&& joined, Counters& c) {
        if (!valid(bot)) return Out{};
        Slot& s = slots_[static_cast<std::size_t>(bot)];
#ifndef LEGS_MUTANT_SWITCH_IGNORED
        if (!on) return finish(bot, s, in.now_ms, End::kOff);
#else
        (void)on;
#endif
        if (!in.alive || in.remote) return finish(bot, s, in.now_ms, End::kGone);
        if (!in.has_target || in.target_ent < 0 || !finite(in.origin) || !finite(in.seen_at)) {
            return finish(bot, s, in.now_ms, End::kNoTarget);
        }
#ifndef LEGS_MUTANT_IGNORES_PROTECTED
#ifndef LEGS_MUTANT_IGNORES_THROWS
        const std::uint32_t protect = in.protected_bits;
#else
        const std::uint32_t protect = in.protected_bits & ~static_cast<std::uint32_t>(kProtThrow);
#endif
        if (protect != 0u) return finish(bot, s, in.now_ms, End::kProtected);
#endif
#ifndef LEGS_MUTANT_KEEPS_THE_LEGS
        if (!in.visible && in.no_trace_ms > kAfterSightMs) return finish(bot, s, in.now_ms, End::kLostSight);
#endif
        // Time that runs backwards, or a placement: this isn't the same fight any more.
        if (s.live && (in.now_ms < s.last_ms || flat_dist(in.origin, s.last_at) > kTeleportU)) {
            return finish(bot, s, in.now_ms, End::kGone);
        }
        if (!s.live) {
#ifndef LEGS_MUTANT_STARTS_UNSEEN
            if (!in.visible) return Out{};
#endif
            s = Slot{};
            s.live = true;
            s.start = in.origin;
            s.last_at = in.origin;
            s.last_ms = in.now_ms;
            s.row.bot = bot;
            s.row.began_ms = in.now_ms;
#ifndef LEGS_MUTANT_SAME_RANDOM_FOR_ALL
            s.rng = detail::mix(seed_ ^ detail::mix(static_cast<std::uint64_t>(bot) + 1u) ^
                                detail::mix(fights_[static_cast<std::size_t>(bot)] + 0x10001u));
#else
            s.rng = detail::mix(seed_);
#endif
            ++fights_[static_cast<std::size_t>(bot)];
            ++c.fights;
        }
        count_time_and_way(s, in);

        const std::uint64_t floors_before = c.floors;
        const Out out = decide(s, in, floor_at, joined, c);
        c.worst_floors = (std::max)(c.worst_floors, c.floors - floors_before);
        ++c.answers[static_cast<std::size_t>(out.choice)];
        return out;
    }

    // Death, spawn and disconnect of one bot. No row: the fight ended without a normal last step.
    void clear(int bot) noexcept {
        if (valid(bot)) slots_[static_cast<std::size_t>(bot)] = Slot{};
    }

    // A round change or a map change.
    void clear_all() noexcept {
#ifndef LEGS_MUTANT_ROUND_KEEPS_FIGHTS
        for (auto& s : slots_) s = Slot{};
#endif
    }

    // The match seed. It also restarts each bot's count of fights, so the same seed gives the same steps.
    void seed(std::uint64_t match_seed) noexcept {
        seed_ = match_seed;
        fights_.fill(0u);
    }

    // The last ended fight of this bot, once.
    bool take_row(int bot, FightRow* out) noexcept {
        if (!valid(bot) || out == nullptr || !rows_new_[static_cast<std::size_t>(bot)]) return false;
        *out = rows_[static_cast<std::size_t>(bot)];
        rows_new_[static_cast<std::size_t>(bot)] = false;
        return true;
    }

private:
    enum class Mode : std::uint32_t { kNone = 0u, kAdvance = 1u, kFightOn = 2u, kSpot = 3u };

    struct Slot {
        bool live = false;
        std::int32_t last_ms = 0;
        V3 last_at{};
        V3 start{};                    // where the fight began
        std::uint64_t rng = 0u;

        Mode mode = Mode::kNone;
        std::int32_t mode_ms = 0;      // when this choice began
        bool was_urgent = false;
        bool was_retreating = false;
        bool walked = false;           // this rule gave a step since the corridor last had the legs

        bool stepping = false;
        V3 step_to{};
        std::int32_t step_start_ms = 0;
        std::int32_t step_until_ms = 0;
        std::int32_t wait_until_ms = 0;
        float last_side = 0.0f;
        float step_dir_x = 0.0f;
        float step_dir_y = 0.0f;

        // Per-tick motion deltas recorded in count_time_and_way() before overwriting last_ms/last_at.
        std::int32_t tick_dt_ms = 0;
        float tick_dxy = 0.0f;
        float tick_dz = 0.0f;

        // Combat-safe stall brake state for the active step + local blocked-vector cooldown.
        bool stall_armed = false;
        bool stall_first_window = true;
        float stall_anchor_rem_u = 0.0f;
        float stall_exp_u = 0.0f;
        std::int32_t stall_active_ms = 0;
        std::int32_t stall_grace_ms = 0;
        std::int32_t blocked_until_ms = -100000;
        float blocked_dx = 0.0f;
        float blocked_dy = 0.0f;
        V3 blocked_at{};

        std::int32_t bias_until_ms = 0;
        float bias_u = 0.0f;           // signed: left of the route is positive

        // in-fight stance state (rolled per fight / burst, never spam-toggled per tick)
        FightStance fight_stance = FightStance::kStand;
        bool stance_rolled = false;
        bool peek_tuck_step = false;
        bool bolt_weave_step = false;

        // Rev 4: in-fight duck & weave state (idle when crouch_weave_enabled == false)
        bool crouch_weave_active = false;
        std::int32_t crouch_weave_until_ms = 0;
        std::int32_t crouch_weave_cd_until_ms = 0;
        std::int32_t crouch_weave_pending_at_ms = -1;
        std::int32_t crouch_weave_last_hit_ms = -100000;
        std::uint8_t crouch_weave_dips_used = 0u;
        bool crouch_weave_reversed_this_tick = false;

        FightRow row{};
    };

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }

    // 0 to just under 1
    static float roll(Slot& s) noexcept {
        s.rng = detail::mix(s.rng);
        return static_cast<float>(s.rng >> 40) * (1.0f / 16777216.0f);
    }

    Out finish(int bot, Slot& s, std::int32_t now_ms, End why) noexcept {
        Out out{};
        if (!s.live) return out;
#ifndef LEGS_MUTANT_NO_GIVE_BACK
        out.gave_back = s.walked;
#endif
        s.row.ended_ms = now_ms;
        s.row.end = why;
        rows_[static_cast<std::size_t>(bot)] = s.row;
        rows_new_[static_cast<std::size_t>(bot)] = true;
        s = Slot{};
        return out;
    }

    // The time since the last step belongs to the choice of that step, and so does the way walked in it.
    void count_time_and_way(Slot& s, const In& in) noexcept {
        const std::int32_t dt = in.now_ms - s.last_ms;
        s.tick_dt_ms = std::clamp(dt, 0, 200);
        s.tick_dxy = flat_dist(in.origin, s.last_at);
        s.tick_dz = std::fabs(in.origin.z - s.last_at.z);
        if (s.mode == Mode::kAdvance) s.row.advance_ms += dt;
        if (s.mode == Mode::kFightOn) s.row.fight_on_ms += dt;
        if (s.mode == Mode::kSpot) s.row.spot_ms += dt;
        if (s.mode == Mode::kFightOn) {
            s.row.moved_u += s.tick_dxy;
            s.row.farthest_u = (std::max)(s.row.farthest_u, flat_dist(in.origin, s.start));
        }
        s.last_ms = in.now_ms;
        s.last_at = in.origin;
    }

    // Current expected sideways speed cap (u/s), normalized for weapon class, ADS, and stance.
    // Rev 4 Fix R2-#8: when crouch_weave_active is true while in.stance == 0 (transition ticks),
    // normalize speed by 0.65x crouched stance so BOTH stall_exp_u and step_until_ms never false-stall!
    static float effective_side_speed(const In& in, bool crouch_weave_active = false) noexcept {
#ifndef LEGS_MUTANT_STALL_IGNORES_ADS
        const float ads = std::isfinite(in.ads_frac) ? std::clamp(in.ads_frac, 0.0f, 1.0f) : 0.0f;
#else
        const float ads = 0.0f;
#endif
#ifndef LEGS_MUTANT_STALL_IGNORES_STANCE
#ifndef LEGS_MUTANT_CROUCH_WEAVE_STALL_UNNORMALIZED
        const std::uint8_t st = (crouch_weave_active && in.stance == 0u) ? 1u : in.stance;
#else
        (void)crouch_weave_active;
        const std::uint8_t st = in.stance;
#endif
#else
        (void)crouch_weave_active;
        const std::uint8_t st = 0u;
#endif
        if (std::isfinite(in.walk_speed_u) && in.walk_speed_u > 0.0f) {
            return expected_side_speed(in.walk_speed_u, in.gun, ads, st);
        }
        const float base = (std::isfinite(in.side_speed_u) && in.side_speed_u > 0.0f) ? in.side_speed_u : 150.0f;
        const float ads_mult = 1.0f - (1.0f - ads_speed_scale(in.gun)) * ads;
        return base * ads_mult * stance_speed_scale(st);
    }

    // Returns true if the active step has stalled against an obstacle and should abort.
    static bool check_step_stall(Slot& s, const In& in) noexcept {
#ifdef LEGS_MUTANT_NO_STALL_BRAKE
        (void)s;
        (void)in;
        return false;
#else
        if (!in.stall_brake) return false;
        const float cur_rem = flat_dist(in.origin, s.step_to);
#ifndef LEGS_MUTANT_STALL_NO_REVERSAL_GRACE
        if (in.now_ms - s.step_start_ms < kStallWarmupMs) {
            s.stall_armed = false;
            return false;
        }
#endif
        if (!s.stall_armed) {
            s.stall_armed = true;
            s.stall_anchor_rem_u = cur_rem;
            s.stall_exp_u = 0.0f;
            s.stall_active_ms = 0;
            return false;
        }
#ifndef LEGS_MUTANT_STALL_NO_HIT_GRACE
        const bool hit_grace = (in.now_ms >= in.hit_ms && in.now_ms - in.hit_ms <= kStallHitGraceMs &&
                                s.stall_grace_ms < kStallHitGraceCapMs);
#else
        const bool hit_grace = false;
#endif
        if (hit_grace) {
            s.stall_grace_ms += s.tick_dt_ms;
            return false;
        }
        const float cap = (std::max)(effective_side_speed(in, s.crouch_weave_active), kStallMinUps);
        const float slope = (s.tick_dz > 0.5f * s.tick_dxy) ? 0.75f : 1.0f;
        s.stall_exp_u += cap * (static_cast<float>(s.tick_dt_ms) * 0.001f) * slope;
        s.stall_active_ms += s.tick_dt_ms;

        const float prog = s.stall_anchor_rem_u - cur_rem;
        const std::int32_t win_ms = s.stall_first_window ? kStallFirstWindowMs : kStallMidWindowMs;
        if (s.stall_active_ms >= win_ms) {
            const bool ratio_stall = (s.stall_exp_u >= kStallMinExpU) && (prog < kStallProgressRatio * s.stall_exp_u);
            const bool hard_stall = (s.stall_active_ms >= kStallMaxWindowMs) && (prog < 1.0f);
            if (ratio_stall || hard_stall) return true;
        }
        if (s.stall_active_ms >= 100 && prog >= (std::max)(kStallResetU, kStallProgressRatio * s.stall_exp_u)) {
            s.stall_first_window = false;
            s.stall_anchor_rem_u = cur_rem;
            s.stall_exp_u = 0.0f;
            s.stall_active_ms = 0;
        }
        return false;
#endif
    }

    static bool dir_in_cooldown(const Slot& s, const In& in, float dx, float dy) noexcept {
#ifdef LEGS_MUTANT_STALL_RETRIES_BLOCKED_VECTOR
        (void)s;
        (void)in;
        (void)dx;
        (void)dy;
        return false;
#else
        if (in.now_ms >= s.blocked_until_ms) return false;
        if (flat_dist(in.origin, s.blocked_at) >= kStallClearDistU) return false;
        return (dx * s.blocked_dx + dy * s.blocked_dy) >= kStallBlockCos;
#endif
    }

    static bool can_advance(const In& in) noexcept {
#ifndef LEGS_MUTANT_IGNORES_A_FAILED_PATH
        if (in.path_failed) return false;
#endif
#ifndef LEGS_MUTANT_STARTS_LINKS
        if (in.link_next && !in.urgent) return false;
#endif
        return in.goal_open;
    }

    static bool pump_peek_tuck_want(const In& in) noexcept {
        return in.style_enabled && !in.urgent &&
               in.near_cover_corner && in.has_cover_tuck &&
               botstyle::can_bolt_weave_or_peek_tuck(
                   in.style.peek_pop_tuck_enabled, in.clip_ammo, in.is_reloading, in.weapon_ready);
    }

    static Mode want(const In& in) noexcept {
        if (in.retreating_to_cover && can_advance(in)) return Mode::kAdvance;
#ifndef LEGS_MUTANT_PUMP_ADVANCE_BEATS_PEEK_TUCK
        if (pump_peek_tuck_want(in)) return Mode::kFightOn;
#endif
#ifndef LEGS_MUTANT_LEAVES_ITS_SPOT
        if (in.at_spot && !(in.urgent && can_advance(in))) return Mode::kSpot;
#endif
#ifndef LEGS_MUTANT_ADVANCES_WHEN_HIT
        const bool hit_lately = in.now_ms >= in.hit_ms && in.now_ms - in.hit_ms <= kHitMs;
#else
        const bool hit_lately = false;
#endif
#ifndef LEGS_MUTANT_ADVANCES_IN_RANGE
        const float good = (in.good_range_u > 0.0f) ? in.good_range_u : good_range(Gun::kOther);
        const bool far_off = flat_dist(in.origin, in.seen_at) > good;
#else
        const bool far_off = true;
#endif
        bool lateral_or_away_crossing = false;
#ifndef LEGS_MUTANT_LATERAL_CROSSING_FREEZES_ON_HIT
        if (in.has_route && finite(in.route_to)) {
            const float rx = in.route_to.x - in.origin.x;
            const float ry = in.route_to.y - in.origin.y;
            const float rl = std::hypot(rx, ry);
            const float tx = in.seen_at.x - in.origin.x;
            const float ty = in.seen_at.y - in.origin.y;
            const float tl = std::hypot(tx, ty);
            if (rl > 1.0f && tl > 1.0f) {
                const float dot_rt = (rx / rl) * (tx / tl) + (ry / rl) * (ty / tl);
                lateral_or_away_crossing = (dot_rt <= 0.35f);
            }
        }
#endif
        const bool advance = in.pushing || in.urgent || (far_off && (!hit_lately || lateral_or_away_crossing));
#ifndef LEGS_MUTANT_COVER_DUCK_IGNORED
        // Believable Shooting #4: strictly on real bullet hits >1000 u while exposed in the open,
        // pick kFightOn so sidestep() ducks/strafes toward the nearest cover edge instead of marching down the open lane!
        if (in.cover_duck_active && in.has_cover_tuck && !in.urgent) {
            return Mode::kFightOn;
        }
#endif
        return (advance && can_advance(in)) ? Mode::kAdvance : Mode::kFightOn;
    }

    template <class FloorFn, class JoinedFn>
    Out decide(Slot& s, const In& in, FloorFn& floor_at, JoinedFn& joined, Counters& c) {
        const Mode wanted = want(in);
        const bool due = s.mode == Mode::kNone || in.now_ms - s.mode_ms >= kChoiceMs;
#ifndef LEGS_MUTANT_NO_MINIMUM_TIME
        bool early = false;
#else
        bool early = true;
#endif
        // Reaching or leaving a checked spot always counts at once: a bot must not step off it.
        if (s.mode == Mode::kSpot || wanted == Mode::kSpot) early = true;
#ifndef LEGS_MUTANT_PUMP_ADVANCE_BEATS_PEEK_TUCK
        if (pump_peek_tuck_want(in)) early = true;
#endif
        if (s.mode == Mode::kAdvance && !can_advance(in)) early = true;
#ifndef LEGS_MUTANT_A_DEAD_ENEMY_CHANGES_NOTHING
        if (in.enemy_died) early = true;
#endif
#ifndef LEGS_MUTANT_URGENT_WAITS
        if (in.urgent && !s.was_urgent) early = true;
#endif
#ifndef LEGS_MUTANT_RETREAT_WAITS_800MS
        if (in.retreating_to_cover && !s.was_retreating) early = true;
#endif
        s.was_urgent = in.urgent;
        s.was_retreating = in.retreating_to_cover;
        if (wanted != s.mode && (due || early)) {
            if (s.mode != Mode::kNone) {
                ++c.changes;
                if (!due) ++c.early;
            }
            s.mode = wanted;
            s.mode_ms = in.now_ms;
            s.stepping = false;
            s.peek_tuck_step = false;
            s.bolt_weave_step = false;
            s.wait_until_ms = in.now_ms;       // the first step starts without a pause
            s.bias_until_ms = in.now_ms;
            s.bias_u = 0.0f;
        }

        Out out{};
        out.no_sprint = true;
        const float target_d = flat_dist(in.origin, in.seen_at);
        if (in.style_enabled) {
            if (in.style.hipfire_stride_enabled && in.style.hipfire_stride_max_u > 0.0f &&
                target_d <= in.style.hipfire_stride_max_u) {
                out.hipfire_stride_active = true;
            }
            out.fight_stance = evaluate_fight_stance(s, in, target_d);
        }
        if (in.dropshot_active) {
            out.choice = Choice::kHold;
            out.corridor_walks = false;
            s.stepping = false;
            s.peek_tuck_step = false;
            s.bolt_weave_step = false;
            s.crouch_weave_active = false;
            s.crouch_weave_pending_at_ms = -1;
            return out;
        }
#ifndef LEGS_MUTANT_LAUNCHER_SETTLE_WALKS
        // hold still & stand while settling an offensive launcher
        // ahead of kAdvance so strafing, long-range/objective kAdvance, and synthesized 64 u jump/drop-shots never deadlock fire.
        if (in.hold_launcher_settle) {
            out.choice = Choice::kHold;
            out.corridor_walks = false;
            out.fight_stance = FightStance::kStand;
            out.hipfire_stride_active = false;
            s.stepping = false;
            s.peek_tuck_step = false;
            s.bolt_weave_step = false;
            s.crouch_weave_active = false;
            s.crouch_weave_pending_at_ms = -1;
            return out;
        }
#endif
        if (s.mode == Mode::kAdvance) {
            out.choice = Choice::kAdvance;
            out.corridor_walks = true;
            s.crouch_weave_active = false;
            s.crouch_weave_pending_at_ms = -1;
#ifndef LEGS_MUTANT_ADVANCE_KEEPS_QUIET
            out.gave_back = s.walked;
            s.walked = false;
#endif
#ifdef LEGS_MUTANT_SPRINTS
            out.no_sprint = false;
#else
            if (in.retreating_to_cover) out.no_sprint = false;
#endif
            set_bias(s, in, floor_at, joined, out, c);
            return out;
        }
        out.corridor_walks = false;
#ifdef LEGS_MUTANT_TWO_SYSTEMS
        out.corridor_walks = s.mode == Mode::kFightOn;
#endif
        if (s.mode == Mode::kFightOn) {
            if (sidestep(s, in, floor_at, joined, c)) {
                out.choice = Choice::kStep;
                out.step_to = s.step_to;
                out.peek_pop_tuck_active = s.peek_tuck_step;
                out.bolt_weave_active = s.bolt_weave_step;
                s.walked = true;
            } else {
                out.choice = Choice::kHold;
                out.peek_pop_tuck_active = s.peek_tuck_step;
                s.peek_tuck_step = false;
                s.bolt_weave_step = false;
            }
            out.crouch_weave_active = update_crouch_weave(s, in, target_d, out.fight_stance);
        } else {
            out.choice = Choice::kHold;
            s.peek_tuck_step = false;
            s.bolt_weave_step = false;
            s.crouch_weave_active = false;
            s.crouch_weave_pending_at_ms = -1;
        }
        return out;
    }

    // Combat Movement Tuning Rev 4 Section 3.4B: reversal-synced & hit-flinch duck-and-weave.
    // Fast-returns with zero RNG consumption when crouch_weave_enabled == false.
    static bool update_crouch_weave(Slot& s, const In& in, float target_dist_u, FightStance fs) noexcept {
        if (!in.crouch_weave_enabled) {
            s.crouch_weave_active = false;
            s.crouch_weave_pending_at_ms = -1;
            return false;
        }
        const std::int32_t cd_ms =
            in.style.crouch_weave_sync_reversal ? kCrouchWeaveCdMs : kCrouchWeaveSlowCdMs;
        const bool jump_suppress =
#ifdef LEGS_MUTANT_CROUCH_WEAVE_STARVED_BY_JUMPSHOT
            in.jumpshot_active || (fs == FightStance::kJumpShot);
#else
            in.jumpshot_active;
#endif
        const bool suppressed =
            !in.style_enabled ||
            s.mode != Mode::kFightOn ||
            fs == FightStance::kCrouchPlant ||
            in.dropshot_active ||
            jump_suppress ||
            in.hold_launcher_settle ||
            target_dist_u < kCrouchWeaveMinDistU ||
            target_dist_u > kCrouchWeaveMaxDistU ||
            in.style.crouch_weave_chance <= 0.0f ||
            in.style.crouch_weave_max_dips == 0u;
        if (suppressed) {
            if (s.crouch_weave_active) {
                s.crouch_weave_active = false;
                s.crouch_weave_cd_until_ms = in.now_ms + cd_ms;
            }
            s.crouch_weave_pending_at_ms = -1;
            return false;
        }
        if (s.crouch_weave_active) {
            if (in.now_ms >= s.crouch_weave_until_ms) {
                s.crouch_weave_active = false;
                s.crouch_weave_cd_until_ms = in.now_ms + cd_ms;
            }
            return s.crouch_weave_active;
        }
        const std::uint8_t max_dips = (std::min)(in.style.crouch_weave_max_dips, static_cast<std::uint8_t>(2u));
        if (s.crouch_weave_dips_used >= max_dips || in.now_ms < s.crouch_weave_cd_until_ms) {
            s.crouch_weave_pending_at_ms = -1;
            return false;
        }

        auto start_dip = [&]() noexcept {
            const std::int32_t hmin =
                (std::max)(kCrouchWeaveMinHoldMs, static_cast<std::int32_t>(in.style.crouch_weave_hold_min_ms));
            const std::int32_t hmax =
                (std::max)(hmin, static_cast<std::int32_t>(in.style.crouch_weave_hold_max_ms));
            const std::int32_t hold_ms =
                hmin + static_cast<std::int32_t>(roll(s) * static_cast<float>((hmax - hmin) + 1));
            s.crouch_weave_active = true;
            s.crouch_weave_until_ms = in.now_ms + hold_ms;
            ++s.crouch_weave_dips_used;
#ifndef LEGS_MUTANT_CROUCH_WEAVE_STALL_UNNORMALIZED
            if (s.stepping && in.stance == 0u && s.step_until_ms > in.now_ms) {
                const std::int32_t rem_ms = s.step_until_ms - in.now_ms;
                const std::int32_t overlap_ms = (std::min)(rem_ms, hold_ms);
                s.step_until_ms += static_cast<std::int32_t>(static_cast<float>(overlap_ms) * (1.0f / 0.65f - 1.0f) + 0.5f);
            }
#endif
        };

        if (s.crouch_weave_pending_at_ms >= 0) {
            if (in.now_ms >= s.crouch_weave_pending_at_ms) {
                s.crouch_weave_pending_at_ms = -1;
                start_dip();
                return true;
            }
            return false;
        }
        if (in.style.crouch_weave_sync_reversal && s.crouch_weave_reversed_this_tick) {
            if (roll(s) < in.style.crouch_weave_chance) {
                start_dip();
                return true;
            }
        }
        const bool fresh_hit = in.hit_ms > s.crouch_weave_last_hit_ms &&
                               in.now_ms >= in.hit_ms &&
                               (in.now_ms - in.hit_ms) <= kCrouchWeaveHitWindowMs;
        if (fresh_hit) {
            s.crouch_weave_last_hit_ms = in.hit_ms;
            if (roll(s) < in.style.crouch_weave_chance) {
                if (in.style.crouch_weave_delay_ms > 0) {
                    s.crouch_weave_pending_at_ms = in.now_ms + static_cast<std::int32_t>(in.style.crouch_weave_delay_ms);
                    return false;
                }
                start_dip();
                return true;
            }
        }
        return false;
    }

    // Archetype & Weapon Expression v2.0 in-fight stance (bots_fight_stance):
    // CQC jump-shot/drop-shot (Sweat/Femboy/Rusher, 0 on LMG/Shield/Unc) & crouch-plant (Heavy/Camper/Marksman).
    static FightStance evaluate_fight_stance(Slot& s, const In& in, float target_dist_u) noexcept {
        if (!in.style_enabled || !in.fight_stance_enabled) return FightStance::kStand;
#ifdef LEGS_MUTANT_UNC_JUMPSHOTS
        if (in.style.effective_posture == botstyle::POSTURE_METHODICAL_SLICER && target_dist_u <= 420.0f) {
            return FightStance::kJumpShot;
        }
#endif
        if (in.firing_sustained && in.style.crouch_plant_chance >= 0.35f) {
            if (!s.stance_rolled) {
                s.stance_rolled = true;
                s.fight_stance = (roll(s) < in.style.crouch_plant_chance) ? FightStance::kCrouchPlant : FightStance::kStand;
            }
            return s.fight_stance;
        }
        constexpr float kJumpShotMaxDistU = 480.0f;
        constexpr float kDropShotMinDistU = 140.0f;
        constexpr float kDropShotMaxDistU = 540.0f;
        if (target_dist_u <= kDropShotMaxDistU && (in.style.jumpshot_chance > 0.0f || in.style.dropshot_chance > 0.0f)) {
            if (!s.stance_rolled) {
                const float j_ch = (target_dist_u <= kJumpShotMaxDistU) ? in.style.jumpshot_chance : 0.0f;
                const float d_ch = (target_dist_u >= kDropShotMinDistU && target_dist_u <= kDropShotMaxDistU)
                                       ? in.style.dropshot_chance
                                       : 0.0f;
#ifndef LEGS_MUTANT_BURNS_STANCE_EARLY
                if (!in.stance_ready || (j_ch <= 0.0f && d_ch <= 0.0f)) {
                    return FightStance::kStand;
                }
#endif
                s.stance_rolled = true;
                const float r = roll(s);
                if (r < j_ch) {
                    s.fight_stance = FightStance::kJumpShot;
                } else if (r < (j_ch + d_ch)) {
                    s.fight_stance = FightStance::kDropShot;
                } else {
                    s.fight_stance = FightStance::kStand;
                }
            }
            if (s.fight_stance == FightStance::kJumpShot && target_dist_u > kJumpShotMaxDistU) return FightStance::kStand;
            if (s.fight_stance == FightStance::kDropShot && target_dist_u < 110.0f) return FightStance::kStand;
            return s.fight_stance;
        }
        if (s.stance_rolled) {
            if (s.fight_stance == FightStance::kJumpShot && target_dist_u > kJumpShotMaxDistU) return FightStance::kStand;
            if (s.fight_stance == FightStance::kDropShot && target_dist_u < 110.0f) return FightStance::kStand;
            return s.fight_stance;
        }
        return FightStance::kStand;
    }

    // Is there a step to walk now?
    template <class FloorFn, class JoinedFn>
    static bool sidestep(Slot& s, const In& in, FloorFn& floor_at, JoinedFn& joined, Counters& c) {
        s.crouch_weave_reversed_this_tick = false;
#ifdef LEGS_MUTANT_STYLE_IGNORES_POSTURE
        bool use_style = false;
#else
        const bool use_style = in.style_enabled;
#endif
        const std::int32_t pause_min_ms = use_style ? std::clamp(in.style.pause_min_ms, 0, 800) : 0;
        const std::int32_t pause_max_ms = use_style ? std::clamp(in.style.pause_max_ms, pause_min_ms, 900) : kPauseMaxMs;
        const float step_min_u = use_style ? std::clamp(in.style.step_min_u, 20.0f, 80.0f) : kStepMinU;
        const float step_max_u = use_style ? std::clamp(in.style.step_max_u, step_min_u + 8.0f, 110.0f) : kStepMaxU;
        const float draw_min_u = use_style ? step_min_u : kDrawMinU;
        const float other_side = use_style ? std::clamp(in.style.reverse_chance, 0.10f, 0.95f) : kOtherSide;
        const float close_bias = use_style ? std::clamp(in.style.close_in_bias, -0.55f, 0.70f) : 0.0f;

        if (s.stepping) {
            const bool there = flat_dist(in.origin, s.step_to) <= kArriveU;
#ifndef LEGS_MUTANT_NO_TIME_LIMIT
            const bool late = in.now_ms >= s.step_until_ms;
#else
            const bool late = in.now_ms >= s.step_until_ms + 1000000;
#endif
            if (!there && !late) {
                if (!check_step_stall(s, in)) return true;
                // Stall brake: abort step, stop pushing, fight in place (NEVER blind opposite bounce),
                // and put this blocked vector on a brief cooldown.
                s.stepping = false;
                s.peek_tuck_step = false;
                s.bolt_weave_step = false;
                ++s.row.stalled;
                ++c.stalled;
                if (std::isfinite(in.ads_frac) && in.ads_frac >= 0.5f) {
                    ++s.row.stalled_ads;
                    ++c.stalled_ads;
                } else {
                    ++s.row.stalled_hip;
                    ++c.stalled_hip;
                }
                const std::int32_t push_ms =
                    s.stall_first_window ? (in.now_ms - s.step_start_ms) : s.stall_active_ms;
                s.row.stall_push_ms_sum += push_ms;
                if (push_ms > s.row.stall_push_ms_max) s.row.stall_push_ms_max = push_ms;
                s.blocked_until_ms = in.now_ms + kStallDirCooldownMs;
                s.blocked_dx = s.step_dir_x;
                s.blocked_dy = s.step_dir_y;
                s.blocked_at = in.origin;
#ifndef LEGS_MUTANT_STALL_BOUNCES_IMMEDIATELY
                s.wait_until_ms = in.now_ms + kStallHoldMs;
                return false;
#else
                // Broken mutant: bounces immediately into the opposite direction without holding in place.
                s.wait_until_ms = in.now_ms;
#endif
            } else {
                s.stepping = false;
                s.peek_tuck_step = false;
                s.bolt_weave_step = false;
                if (there) {
                    ++s.row.arrived;
                } else {
                    ++s.row.timed_out;
                }
                const std::int32_t span = (pause_max_ms - pause_min_ms) + 1;
                s.wait_until_ms = in.now_ms + pause_min_ms + static_cast<std::int32_t>(roll(s) * static_cast<float>(span));
            }
        }

        // Pump/Bolt Peek-Pop-Tuck & Bolt-Cycle Weave (strictly while clip_ammo > 0 && !is_reloading && !weapon_ready!).
#ifdef LEGS_MUTANT_BOLT_WEAVE_ON_EMPTY
        const bool can_peek_tuck = use_style && in.style.peek_pop_tuck_enabled && in.near_cover_corner && in.has_cover_tuck;
        const bool can_bolt_weave = use_style && in.style.bolt_weave_enabled;
#else
        const bool can_peek_tuck = use_style && in.near_cover_corner && in.has_cover_tuck &&
            botstyle::can_bolt_weave_or_peek_tuck(in.style.peek_pop_tuck_enabled, in.clip_ammo, in.is_reloading, in.weapon_ready);
        const bool can_bolt_weave = use_style &&
            botstyle::can_bolt_weave_or_peek_tuck(in.style.bolt_weave_enabled, in.clip_ammo, in.is_reloading, in.weapon_ready);
#endif
        if (can_peek_tuck && finite(in.cover_tuck_pos)) {
            const float tlen = flat_dist(in.origin, in.cover_tuck_pos);
#ifndef LEGS_MUTANT_PUMP_TUCK_STRAFES_AT_COVER
            if (tlen < 12.0f) {
                // Already tucked behind cover while cycling pump/bolt: hold behind cover instead of open strafing.
                s.peek_tuck_step = true;
                s.bolt_weave_step = false;
                return false;
            }
#endif
            V3 end = in.cover_tuck_pos;
            if (tlen >= 12.0f && tlen <= 120.0f && step_is_safe(s, in, end, tlen, floor_at, joined, c)) {
                s.stepping = true;
                s.peek_tuck_step = true;
                s.bolt_weave_step = false;
                s.step_to = end;
                s.step_start_ms = in.now_ms;
                s.step_dir_x = (end.x - in.origin.x) / tlen;
                s.step_dir_y = (end.y - in.origin.y) / tlen;
                s.stall_armed = false;
                s.stall_first_window = true;
                s.stall_anchor_rem_u = tlen;
                s.stall_exp_u = 0.0f;
                s.stall_active_ms = 0;
                s.stall_grace_ms = 0;
                const float ups = (std::max)(effective_side_speed(in, s.crouch_weave_active), kStallMinUps);
                s.step_until_ms = in.now_ms + static_cast<std::int32_t>(kTimeFactor * 1000.0f * tlen / ups);
                ++s.row.steps;
                ++c.steps;
                return true;
            }
        }
#ifndef LEGS_MUTANT_COVER_DUCK_IGNORED
        // Believable Shooting #4: smart under-fire cover-duck strictly on real bullet hits >1000 u
        // while exposed in the open (biases step toward nearest cover_tuck_pos while bot keeps firing return bursts!).
        if (in.cover_duck_active && in.has_cover_tuck && finite(in.cover_tuck_pos)) {
            const float tlen = flat_dist(in.origin, in.cover_tuck_pos);
            if (tlen >= 12.0f) {
                const float dx = (in.cover_tuck_pos.x - in.origin.x) / tlen;
                const float dy = (in.cover_tuck_pos.y - in.origin.y) / tlen;
                const float step_u = (tlen > 100.0f) ? 100.0f : tlen;
                V3 end{in.origin.x + dx * step_u, in.origin.y + dy * step_u, in.origin.z};
                if (!dir_in_cooldown(s, in, dx, dy) && step_is_safe(s, in, end, step_u, floor_at, joined, c)) {
                    s.stepping = true;
                    s.peek_tuck_step = false;
                    s.bolt_weave_step = false;
                    s.step_to = end;
                    s.step_start_ms = in.now_ms;
                    s.step_dir_x = dx;
                    s.step_dir_y = dy;
                    s.stall_armed = false;
                    s.stall_first_window = true;
                    s.stall_anchor_rem_u = step_u;
                    s.stall_exp_u = 0.0f;
                    s.stall_active_ms = 0;
                    s.stall_grace_ms = 0;
                    const float ups = (std::max)(effective_side_speed(in, s.crouch_weave_active), kStallMinUps);
                    s.step_until_ms = in.now_ms + static_cast<std::int32_t>(kTimeFactor * 1000.0f * step_u / ups);
                    ++s.row.steps;
                    ++c.steps;
                    return true;
                }
            }
        }
#endif

        if (!can_bolt_weave && in.now_ms < s.wait_until_ms) return false;

        // Posture plant-feet roll (Planted Turret & Clumsy Statue anchor feet instead of constant weaving).
        if (use_style && !can_bolt_weave && in.style.plant_chance > 0.0f) {
            if (roll(s) < in.style.plant_chance) {
                const std::int32_t span = (pause_max_ms - pause_min_ms) + 1;
                s.wait_until_ms = in.now_ms + std::max<std::int32_t>(150, pause_min_ms) +
                                  static_cast<std::int32_t>(roll(s) * static_cast<float>(span));
                return false;
            }
        }

        float ux = in.seen_at.x - in.origin.x;
        float uy = in.seen_at.y - in.origin.y;
        const float d = std::sqrt(ux * ux + uy * uy);
        ux = (d >= 1.0f) ? ux / d : 1.0f;
        uy = (d >= 1.0f) ? uy / d : 0.0f;

        const float r_side = roll(s);
        const float r_turn = roll(s);
        const float r_len = roll(s);
        float side = (r_side < 0.5f) ? 1.0f : -1.0f;
        if (s.last_side != 0.0f) {
#ifndef LEGS_MUTANT_ALWAYS_THE_SAME_SIDE
            side = (r_side < other_side) ? -s.last_side : s.last_side;
#else
            (void)other_side;
            side = s.last_side;
#endif
        }
        const float turn = (2.0f * r_turn - 1.0f) * kTurnDeg * 0.01745329252f;
        const float ct = std::cos(turn);
        const float st = std::sin(turn);
#ifndef LEGS_MUTANT_WRONG_LENGTHS
        const float len = draw_min_u + r_len * (step_max_u - draw_min_u);
#else
        (void)step_max_u;
        (void)draw_min_u;
        const float len = 20.0f + r_len * 100.0f;
#endif
        const std::array<float, 2> lengths{len, step_min_u};
        const std::array<float, 2> sides{side, -side};
        for (std::size_t k = 0u; k < lengths.size(); ++k) {
            for (const float to_side : sides) {
                // Left of the line to the enemy is (-uy, ux). Then it's turned + posture close_in/backpedal bias.
                const float px = -uy * to_side;
                const float py = ux * to_side;
                float dir_x = px * ct - py * st + ux * close_bias;
                float dir_y = px * st + py * ct + uy * close_bias;
                const float dlen = std::sqrt(dir_x * dir_x + dir_y * dir_y);
                if (dlen > 1e-4f) {
                    dir_x /= dlen;
                    dir_y /= dlen;
                }
                if (dir_in_cooldown(s, in, dir_x, dir_y)) continue;
                V3 end{in.origin.x + dir_x * lengths[k], in.origin.y + dir_y * lengths[k], in.origin.z};
                if (!step_is_safe(s, in, end, lengths[k], floor_at, joined, c)) continue;
                s.stepping = true;
                s.peek_tuck_step = false;
                s.bolt_weave_step = can_bolt_weave;
                s.step_to = end;
                s.step_start_ms = in.now_ms;
                s.step_dir_x = dir_x;
                s.step_dir_y = dir_y;
#ifndef LEGS_MUTANT_STALL_NO_REVERSAL_GRACE
                s.stall_armed = false;
#else
                s.stall_armed = true;
#endif
                s.stall_first_window = true;
                s.stall_anchor_rem_u = lengths[k];
                s.stall_exp_u = 0.0f;
                s.stall_active_ms = 0;
                s.stall_grace_ms = 0;
                const float ups = (std::max)(effective_side_speed(in, s.crouch_weave_active), kStallMinUps);
                s.step_until_ms = in.now_ms + static_cast<std::int32_t>(kTimeFactor * 1000.0f * lengths[k] / ups);
                if (s.last_side != 0.0f && (to_side * s.last_side) < 0.0f) {
                    s.crouch_weave_reversed_this_tick = true;
                }
                s.last_side = to_side;
                ++s.row.steps;
                ++c.steps;
                if (k > 0u) ++c.short_steps;
                return true;
            }
        }
        ++s.row.no_safe;
        ++c.no_safe;
        s.wait_until_ms = in.now_ms + kRetryMs;
        return false;
    }

    // `end` gets the height of its floor.
    template <class FloorFn, class JoinedFn>
    static bool step_is_safe(const Slot& s, const In& in, V3& end, float len, FloorFn& floor_at, JoinedFn& joined,
                             Counters& c) {
        (void)s;
        (void)len;
        (void)floor_at;
        (void)joined;
        (void)c;
        const float fight_r = in.style_enabled ? std::clamp(in.style.fight_radius_u, 45.0f, 130.0f) : kFightRadiusU;
#ifndef LEGS_MUTANT_LEAVES_THE_FIGHT
        if (flat_dist(end, s.start) > fight_r) return false;
#else
        (void)fight_r;
#endif
#ifndef LEGS_MUTANT_LEAVES_ITS_GOAL
        if (in.anchored && !(finite(in.anchor) && flat_dist(end, in.anchor) <= in.anchor_u)) return false;
#endif
#ifndef LEGS_MUTANT_CROSSES_LANES
        for (std::size_t k = 0u; k < in.lane_n; ++k) {
            if (detail::segments_touch(in.origin, end, in.lanes[k].a, in.lanes[k].b)) return false;
        }
#endif
#ifndef LEGS_MUTANT_WALKS_INTO_TEAMMATES
        for (std::size_t k = 0u; k < in.mate_n; ++k) {
            if (detail::meets_mate(in.origin, end, in.mates[k])) return false;
        }
#endif
#ifndef LEGS_MUTANT_NO_FLOOR_CHECK
        ++c.floors;
        Floor at = floor_at(in.origin);
        if (!at.ok) return false;
        const float dx = (end.x - in.origin.x) / len;
        const float dy = (end.y - in.origin.y) / len;
#ifndef LEGS_MUTANT_STOPS_AT_THE_EDGE
        const float reach = len + kPastU;
#else
        const float reach = len;
#endif
        float end_z = at.z;
        float u = 0.0f;
        while (u < reach) {
            const float before = u;
            u = (std::min)(u + kFloorEveryU, reach);
            // The end itself is always one of the points, so that its height is known.
            if (before < len && u > len) u = len;
            ++c.floors;
            const Floor next = floor_at(V3{in.origin.x + dx * u, in.origin.y + dy * u, at.z});
            if (!next.ok) return false;
#ifndef LEGS_MUTANT_ANY_HEIGHT
            if (std::fabs(next.z - at.z) > kRiseU) return false;
#endif
#ifndef LEGS_MUTANT_ANY_AREA
            if (next.area != at.area && !joined(at.area, next.area)) return false;
#endif
            at = next;
            if (u <= len) end_z = at.z;
        }
        end.z = end_z;
#endif
        return true;
    }

    // A slight, changing offset from the route. It's checked again at every step, because the bot moves on.
    template <class FloorFn, class JoinedFn>
    static void set_bias(Slot& s, const In& in, FloorFn& floor_at, JoinedFn& joined, Out& out, Counters& c) {
        if (!in.has_route || !finite(in.route_to)) return;
        const float rx = in.route_to.x - in.origin.x;
        const float ry = in.route_to.y - in.origin.y;
        const float d = std::sqrt(rx * rx + ry * ry);
        if (d < kBiasAheadU) return;           // at a corner, it follows the route exactly
        const float dx = rx / d;
        const float dy = ry / d;
        if (in.now_ms >= s.bias_until_ms) {
            const float side = (roll(s) < 0.5f) ? 1.0f : -1.0f;
            s.bias_u = side * (kBiasMinU + roll(s) * (kBiasMaxU - kBiasMinU));
            s.bias_until_ms = in.now_ms + kBiasMinMs +
                              static_cast<std::int32_t>(roll(s) * static_cast<float>(kBiasMaxMs - kBiasMinMs));
            if (!bias_is_safe(in, dx, dy, s.bias_u, floor_at, joined, c)) s.bias_u = -s.bias_u;
        }
        if (s.bias_u == 0.0f) return;
#ifndef LEGS_MUTANT_UNCHECKED_BIAS
        if (!bias_is_safe(in, dx, dy, s.bias_u, floor_at, joined, c)) return;
#endif
        out.bias = V3{-dy * s.bias_u, dx * s.bias_u, 0.0f};
        ++c.biased;
    }

    // Floor beside the bot and kBiasAheadU ahead of there, at about its height, in joined areas.
    template <class FloorFn, class JoinedFn>
    static bool bias_is_safe(const In& in, float dx, float dy, float u, FloorFn& floor_at, JoinedFn& joined,
                             Counters& c) {
        ++c.floors;
        Floor at = floor_at(in.origin);
        if (!at.ok) return false;
        V3 p{in.origin.x - dy * u, in.origin.y + dx * u, at.z};
        for (int k = 0; k < 2; ++k) {
            ++c.floors;
            const Floor next = floor_at(p);
            if (!next.ok || std::fabs(next.z - at.z) > kRiseU) return false;
            if (next.area != at.area && !joined(at.area, next.area)) return false;
            at = next;
            p = V3{p.x + dx * kBiasAheadU, p.y + dy * kBiasAheadU, at.z};
        }
        return true;
    }

    std::uint64_t seed_ = 0u;
    std::array<std::uint64_t, static_cast<std::size_t>(kMaxBots)> fights_{};
    std::array<Slot, static_cast<std::size_t>(kMaxBots)> slots_{};
    std::array<FightRow, static_cast<std::size_t>(kMaxBots)> rows_{};
    std::array<bool, static_cast<std::size_t>(kMaxBots)> rows_new_{};
};

}  // namespace botlegs
