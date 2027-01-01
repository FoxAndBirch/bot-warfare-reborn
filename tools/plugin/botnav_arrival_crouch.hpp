#pragma once
#include "hal/game_traits.hpp"
// A bot whose goal asks for a crouch walks there standing and crouches once it is there
// (arrival crouch behavior on approach to tactical stops).
//
// Pure logic, no engine calls, so arrival_crouch_selftest.py can run it offline. It has no speed, direction or goal
// in it, so it cannot move a bot.
//
// TODAY (by reading, not seen in a match) it is the other way round. botnav_corridor.hpp puts the goal's stance on
// the whole walk (emit_ground_walk), and on arrival it answers MOVE_FM_OFF, which presses no buttons, so the engine
// tries to stand the bot up.
//
// THE RULE, with bots_arrival_crouch (0/1, default 0):
//   - On the way, walk_stance() turns the goal's crouch into standing. The mover still crouches where the path needs
//     it, because it takes the lower of the path's and the goal's stance. A goal's prone is left alone.
//   - On arrival, Table::hold() asks for a held crouch if the goal asks for one. It lets go when the goal changes
//     (unless the bot has already arrived at the new one, which also asks for a crouch), with a target, off the
//     ground, when dead or in a remote, and for anything in `busy`.
// Off: the stance is passed on unchanged and nothing is held, but the holds it would start are still counted.
//
// A SIDE EFFECT: the mover only sprints if the stance is standing. With the switch on, a crouch goal with pace 1 can
// sprint on the way (not in the last 96 units, as today). v2 wants that for retreats.
//
// HAS_TARGET must be the value the mover gets (CorridorIn::has_target), which bots_lost_sight can clear 0.4 s after
// the enemy is lost. The raw target can last for seconds after that, and the bot would stand up in its cover.
//
// WIRING (botnav_body_glue.inl), once per body step:
//   1. before the mover's step: cin.stance_pref = botarrive::walk_stance(on, stance_pref). Not for a knife rush,
//      which sets its own stance.
//   2. after it: call hold() for every bot, every step, with the goal's own stance_pref. If it answers true, the
//      crouch button (0x200) must be held for this frame, otherwise let go.
//   3. clear(bot) on death, spawn and disconnect, clear_all() at a round or map change.
// The caller decides how the button is held, but NOT with a FastMove approach slot at speed 0: heading_to_stick()
// (fast_move_exec.hpp) reads a speed of 0 as full stick, and turns an empty stick into 16, so the bot would walk.
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace botarrive {

// The same size as botbody::kBotBodyMaxSlots; the glue asserts it.
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
// The goal's stance as the brain and the script send it: 0 stand, 1 crouch, 2 prone.
constexpr std::int32_t kStand = 0;
constexpr std::int32_t kCrouch = 1;
constexpr std::int32_t kProne = 2;

// crouched corner-ambush combat persistence.
constexpr std::int32_t kAmbushCrouchCombatMs = 2200;
constexpr float kAmbushCrouchMinDistU = 110.0f;
// arrived INTENT_OBJECTIVE combat crouch persistence (bots_obj_tactics=1): shorter hold & wider close-fight unlock.
constexpr std::int32_t kObjAmbushCrouchCombatMs = 1500;
constexpr float kObjAmbushCrouchMinDistU = 150.0f;

// standstill prone ambush thresholds (active only when bots_ambush_prone == 1).
constexpr float kProneLegBackU = 48.0f;
constexpr float kProneLegBackRelaxedU = 36.0f;        // Prone Leg-Room Hotfix Rev 2: level >= 2 (-36..0 u -> 47.2 u > 46 u wall)
constexpr float kProneLegStepRelaxedU = 9.0f;         // 4 samples: 9, 18, 27, 36 u
constexpr float kProneLegLateralDistBackU = 18.0f;    // WS3.3 anti-planking lateral lookup distance behind origin
constexpr float kProneLegLateralHalfWidthU = 15.0f;   // +/-15 u sideways floor check (matches IW5 PM_CheckProne 30 u width)
constexpr float kProneLegFrontU = 24.0f;
constexpr float kProneLegMaxDzU = 6.0f;
constexpr float kProneLegMaxDzRelaxedU = 9.0f;        // Combat Movement Rev 4: relaxed_box == false callers
constexpr float kProneLegMaxDzBoxRelaxedU = 12.0f;    // Prone Leg-Room Hotfix Rev 2: relaxed_box == true / level >= 2
constexpr float kProneEyeHeightU = 11.0f;
constexpr float kProneRayLowHeightU = 28.0f;
constexpr float kProneRayHighHeightU = 48.0f;
constexpr float kProneRayMidHeightU = 36.0f;          // level >= 2 crouched chest / standing stomach
constexpr float kProneRayUpperHeightU = 50.0f;        // level >= 2 crouched head / standing upper chest
constexpr float kProneMinWatchDistU = 220.0f;
constexpr float kProneMinWatchDistRelaxedU = 140.0f;  // Prone Hotfix Rev 2: level >= 2 (absorbs 180 u ring - 36 u arrival radius)
constexpr float kProneDiagOffsetDeg = 25.0f;          // +/-25 deg diagonal leg-room fallback
constexpr float kProneDiagWideOffsetDeg = 45.0f;      // +/-45 deg wide diagonal leg-room fallback (relaxed_box / level >= 2)
constexpr float kProneAlignYawTolDeg = 15.0f;         // align_before_prone yaw threshold (0 deg & +/-25 deg)
constexpr float kProneAlignWideYawTolDeg = 8.0f;      // tighter align_before_prone yaw threshold (+/-45 deg)
constexpr std::int32_t kProneAlignTimeoutMs = 600;    // max yaw-alignment wait before attempting prone
constexpr std::int32_t kProneLatchWatchdogMs = 450;   // opt-in PMF_PRONE physical latch timeout after aligned
constexpr std::int32_t kProneCalmReproneNormalMs = 4000;
constexpr std::int32_t kProneCalmReproneHighMs = 2500;
constexpr float kProneCalmReproneMaxShiftU = 16.0f;
constexpr float kProneWakeCloseDistU = 180.0f;
constexpr float kProneWakeCloseInArcDistU = 135.0f;   // Prone Hotfix Rev 2 (Catch #4a): level >= 2 in-arc doorway stay-prone
constexpr float kProneWakeOffArcDeg = 55.0f;
constexpr float kProneWakeBodyClampDeg = 70.0f;       // 15 deg inside IW5/T4 hardcoded +/-85 deg prone yaw clamp
constexpr std::int32_t kProneWakeNoTraceMs = 350;
constexpr std::int32_t kProneRecentHitWindowMs = 250;
constexpr int kProneRayBudgetPerFrame = 4;  // 2 rays/bot -> at most 2 prone arrivals checked per 50 ms frame

constexpr float prone_leg_max_dz(std::uint8_t prone_use_level) noexcept {
    return (prone_use_level >= 2u) ? kProneLegMaxDzBoxRelaxedU : kProneLegMaxDzU;
}

constexpr float prone_min_watch_dist(std::uint8_t prone_use_level) noexcept {
    return (prone_use_level >= 2u) ? kProneMinWatchDistRelaxedU : kProneMinWatchDistU;
}

// The stance to give the mover.
// When ambush_prone_on == false (default), kProne passes through unchanged (100% as before).
// When ambush_prone_on == true, kProne also walks/sprints upright (kStand) and drops prone only after arrived && !walking.
constexpr std::int32_t walk_stance(bool on, std::int32_t goal_stance, bool ambush_prone_on = false) noexcept {
#ifdef ARRIVAL_MUTANT_WALK_SWITCH_IGNORED
    on = true;
#endif
#ifdef ARRIVAL_MUTANT_WALKS_CROUCHED
    on = false;
#endif
#ifdef ARRIVAL_MUTANT_PRONE_OFF_STANDS
    if (goal_stance == kProne) return kStand;
#endif
#ifdef ARRIVAL_MUTANT_PRONE_STANDS
    (void)ambush_prone_on;
    return (on && goal_stance == kCrouch) ? kStand : goal_stance;
#else
    if (goal_stance == kCrouch) return on ? kStand : goal_stance;
    if (goal_stance == kProne && ambush_prone_on) return kStand;
    return goal_stance;
#endif
}

// Block FightStance kJumpShot / kDropShot while holding a crouched corner ambush or standstill prone.
constexpr bool fight_stance_allowed(bool ambush_crouch_keep_combat, bool ambush_prone_holding) noexcept {
#ifdef ARRIVAL_MUTANT_AMBUSH_ALLOWS_FIGHT_STANCE
    (void)ambush_crouch_keep_combat;
    (void)ambush_prone_holding;
    return true;
#else
    return !ambush_crouch_keep_combat && !ambush_prone_holding;
#endif
}

struct In {
    bool alive = false;
    bool remote = false;
    bool walking = false;     // the mover's answer was MOVE_SET_TARGET
    bool arrived = false;     // the mover's answer was kGoalStatusArrived
    bool on_ground = false;
    bool has_target = false;  // CorridorIn::has_target (see HAS_TARGET above)
    // A link, ladder, mantle, jump (also one that is only armed), stored program, FastMove tail, plant or defuse.
    bool busy = false;
    std::int32_t goal_stance = kStand;  // the goal's own stance, not walk_stance()'s
    std::uint32_t goal_seq = 0u;
    bool keep_in_combat = false;        // hold crouch during opening 2200 ms of corner ambush fire
};

struct Counters {
    std::uint64_t walk = 0;        // walking steps to a goal that asks for a crouch, on or off
    std::uint64_t could = 0;       // holds that start, or would with the switch on
    std::uint64_t end_target = 0;  // ...that ended because of a target,
    std::uint64_t end_busy = 0;    // something in `busy`, or leaving the ground,
    std::uint64_t end_goal = 0;    // or a goal the bot has not arrived at, or that asks for no crouch
    std::uint64_t end_other = 0;   // dead, in a remote, or cleared
    std::uint64_t started = 0;     // holds with the switch on
    std::uint64_t held = 0;        // body steps with the crouch asked for
};

class Table {
public:
    // True if the crouch button must be held this frame.
    bool hold(bool on, int bot, const In& in, Counters& c) noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
#ifdef ARRIVAL_MUTANT_SWITCH_IGNORED
        on = true;
#endif
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        if (in.alive && in.walking && in.goal_stance == kCrouch) ++c.walk;

        bool body = in.alive && !in.remote;
#ifdef ARRIVAL_MUTANT_HOLDS_DEAD
        body = !in.remote;
#endif
#ifdef ARRIVAL_MUTANT_HOLDS_IN_REMOTE
        body = in.alive;
#endif
        bool there = in.arrived && !in.walking;
#ifdef ARRIVAL_MUTANT_CROUCHES_BEFORE_ARRIVAL
        there = !in.walking;
#endif
#ifdef ARRIVAL_MUTANT_HOLDS_WHILE_WALKING
        there = in.arrived;
#endif
#ifdef ARRIVAL_MUTANT_KEEPS_THE_OLD_GOAL
        there = there || s.holding;
#endif
        bool wants = in.goal_stance == kCrouch;
#ifdef ARRIVAL_MUTANT_STANDING_GOALS_CROUCH
        wants = in.goal_stance <= kCrouch;
#endif
#ifdef ARRIVAL_MUTANT_PRONE_GOALS_CROUCH
        wants = in.goal_stance >= kCrouch;
#endif
        bool free = in.on_ground && !in.busy;
#ifdef ARRIVAL_MUTANT_HOLDS_WHEN_BUSY
        free = in.on_ground;
#endif
#ifdef ARRIVAL_MUTANT_HOLDS_IN_THE_AIR
        free = !in.busy;
#endif
        bool calm = !in.has_target || in.keep_in_combat;
#ifdef ARRIVAL_MUTANT_HOLDS_WITH_A_TARGET
        calm = true;
#endif
#ifdef ARRIVAL_MUTANT_IGNORES_KEEP_IN_COMBAT
        calm = !in.has_target;
#endif
        const bool want = body && there && wants && free && calm;

        if (s.holding && !want) {
            s.holding = false;
            if (!body) ++c.end_other;
            else if (!calm) ++c.end_target;
            else if (!free) ++c.end_busy;
            else ++c.end_goal;
        }
        if (!want) return false;
        if (!s.holding || s.goal_seq != in.goal_seq) {  // a new goal it has already arrived at: no standing up between
            s.holding = true;
            s.goal_seq = in.goal_seq;
            ++c.could;
            if (on) ++c.started;
        }
        if (!on) return false;
        ++c.held;
        return true;
    }

    // Death, spawn and disconnect of one bot.
    void clear(int bot, Counters& c) noexcept {
        if (bot < 0 || bot >= kMaxBots) return;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        if (s.holding) ++c.end_other;
        s = Slot{};
    }
    // A round or map change.
    void clear_all(Counters& c) noexcept {
        for (int b = 0; b < kMaxBots; ++b) clear(b, c);
    }

private:
    struct Slot {
        bool holding = false;  // with the switch off: it would be holding
        std::uint32_t goal_seq = 0u;
    };
    std::array<Slot, static_cast<std::size_t>(kMaxBots)> slots_{};
};

// Crouched corner-ambush persistence during opening 2200 ms of combat while enemy >= 110 u.
// Pure logic, idempotent within the same now_ms tick so body_glue can feed both FightLegs (li.at_spot)
// and Table::hold (ai.keep_in_combat).
struct AmbushCrouchIn {
    std::int32_t now_ms = 0;
    bool alive = false;
    bool remote = false;
    bool on_ground = false;
    bool busy = false;
    bool evading_hazard = false;
    bool vantage_active = false;
    bool hold_intent = false;      // INTENT_HOLDOUT_PRIMARY / INTENT_HOLDOUT_ROTATE / INTENT_ANTICIPATE
    bool arrived = false;
    std::int32_t goal_stance = kStand;
    std::uint32_t goal_seq = 0u;
    bool has_target = false;
    float enemy_dist_u = 9999.0f;
    // Optional per-intent overrides (default preserves 2200 ms / 110 u for HOLDOUT/ANTICIPATE;
    // arrived INTENT_OBJECTIVE passes 1500 ms / 150 u when bots_obj_tactics is active).
    std::int32_t max_combat_ms = kAmbushCrouchCombatMs;
    float min_enemy_dist_u = kAmbushCrouchMinDistU;
};

class AmbushCrouchTable {
public:
    bool eval(bool on, int bot, const AmbushCrouchIn& in) noexcept {
        if (!on || bot < 0 || bot >= kMaxBots) return false;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        if (s.goal_seq != in.goal_seq) {
            s = Slot{};
            s.goal_seq = in.goal_seq;
        }
        const bool eligible = in.alive && !in.remote && in.on_ground && !in.busy && !in.evading_hazard &&
                              !in.vantage_active && in.hold_intent && in.arrived && in.goal_stance == kCrouch;
        if (!eligible || !in.has_target) {
            s.combat_active = false;
            s.broken = false;
            return false;
        }
        if (!s.combat_active) {
            s.combat_active = true;
            s.combat_start_ms = in.now_ms;
            s.broken = false;
        }
        const std::int32_t elapsed = in.now_ms - s.combat_start_ms;
        const std::int32_t limit_ms = (in.max_combat_ms > 0) ? in.max_combat_ms : kAmbushCrouchCombatMs;
        const float min_dist = (in.min_enemy_dist_u > 0.0f) ? in.min_enemy_dist_u : kAmbushCrouchMinDistU;
#ifdef ARRIVAL_MUTANT_CROUCH_COMBAT_NEVER_EXPIRES
        const bool expired = false;
        (void)elapsed;
        (void)limit_ms;
#else
        const bool expired = (elapsed < 0) || (elapsed >= limit_ms);
#endif
#ifdef ARRIVAL_MUTANT_CROUCH_COMBAT_IGNORES_CLOSE
        const bool too_close = false;
        (void)min_dist;
#else
        const bool too_close = (in.enemy_dist_u < min_dist);
#endif
        if (s.broken || expired || too_close) {
            s.broken = true;
            return false;
        }
        return true;
    }

    void clear(int bot) noexcept {
        if (bot < 0 || bot >= kMaxBots) return;
        slots_[static_cast<std::size_t>(bot)] = Slot{};
    }

    void clear_all() noexcept {
        for (int b = 0; b < kMaxBots; ++b) clear(b);
    }

private:
    struct Slot {
        std::uint32_t goal_seq = 0u;
        bool combat_active = false;
        std::int32_t combat_start_ms = 0;
        bool broken = false;
    };
    std::array<Slot, static_cast<std::size_t>(kMaxBots)> slots_{};
};

// Standstill prone ambush dual-gate + 5 instant 1-frame wake-ups (behind bots_ambush_prone).
inline float wrap_angle_deg_180(float deg) noexcept {
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    return deg;
}

struct FloorSample {
    bool ok = false;
    float z = 0.0f;
    std::uint32_t area = 0u;
};

// Gate 1: .bna flat leg-room (-48 u back to +24 u front along watch_yaw_deg within |dz| <= dz_cap, joined areas).
// Rev 4 WaW-safe extension (keeps bool return & 6-arg legacy default = 6 u, no diag, no forward drop):
//   - allow_diag: tries 0 deg, then +25 deg, then -25 deg (writes winning offset to out_diag_offset_deg).
//   - allow_forward_drop: on open rooftops/ridges, requires solid flat roof along 0..-48 u behind while
//     permitting forward drop-off (!fn.ok or fn.z < f0.z - dz_cap) along +12..+24 u ahead (still rejects
//     upward obstacles fn.z > f0.z + dz_cap).
//   - max_dz_u <= 0 selects 12 u when relaxed_box == true, 9 u when (allow_diag || allow_forward_drop), else legacy 6 u.
//   - relaxed_box == true (level >= 2): walks rear 9, 18, 27, 36 u within dz_cap (12 u default), skips forward
//     floor loop (IW5 0x41a6c0 has zero forward floor requirement), and probes 0 -> +25 -> -25 -> +45 -> -45 deg.
//   - require_lateral_width == true (narrow-ledge vantages): after centerline passes, checks 2 cheap .bna samples
//     at d = -18 u offset +/-12 u sideways to reject 16-22 u crane beams/rails while keeping 28-40 u balconies.
template <class FloorFn, class JoinedFn>
inline bool check_prone_leg_room(float ox, float oy, float oz, float watch_yaw_deg,
                                 FloorFn&& floor_at, JoinedFn&& joined,
                                 bool allow_diag = false, bool allow_forward_drop = false,
                                 float* out_diag_offset_deg = nullptr,
                                 float max_dz_u = -1.0f,
                                 bool relaxed_box = false,
                                 bool require_lateral_width = false) noexcept {
    if (out_diag_offset_deg != nullptr) *out_diag_offset_deg = 0.0f;
    const FloorSample f0 = floor_at(ox, oy, oz);
    if (!f0.ok) return false;
    const float dz_cap =
        (max_dz_u > 0.0f)
            ? max_dz_u
            : (relaxed_box
                   ? kProneLegMaxDzBoxRelaxedU
                   : ((allow_diag || allow_forward_drop) ? kProneLegMaxDzRelaxedU : kProneLegMaxDzU));

    auto check_one_yaw = [&](float yaw_deg) -> bool {
        const float rad = yaw_deg * 0.01745329252f;
        const float fx = std::cos(rad);
        const float fy = std::sin(rad);
        FloorSample mid_sample = f0;
        // Rear leg clearance: relaxed_box walks 9, 18, 27, 36 u; legacy walks 16, 32, 48 u.
        {
            FloorSample prev = f0;
            const float rear_step = relaxed_box ? kProneLegStepRelaxedU : 16.0f;
            const float rear_max = relaxed_box ? kProneLegBackRelaxedU : kProneLegBackU;
            for (float d = rear_step; d <= rear_max + 0.01f; d += rear_step) {
                const FloorSample fn = floor_at(ox - fx * d, oy - fy * d, prev.z);
                if (!fn.ok) return false;
                if (std::fabs(fn.z - f0.z) > dz_cap) return false;
                if (fn.area != prev.area && !joined(prev.area, fn.area)) return false;
                if (std::fabs(d - kProneLegLateralDistBackU) <= (rear_step * 0.5f + 0.01f)) {
                    mid_sample = fn;
                }
                prev = fn;
            }
        }
        // Forward muzzle/chest clearance (+12..+24 u): skipped when relaxed_box == true
        // (walls ahead are caught by sightline rays and forward drop-offs are permitted).
        if (!relaxed_box) {
            FloorSample prev = f0;
            bool dropped = false;
            for (float d = 12.0f; d <= kProneLegFrontU + 0.01f; d += 12.0f) {
                const FloorSample fn = floor_at(ox + fx * d, oy + fy * d, dropped ? f0.z : prev.z);
                if (!allow_forward_drop) {
                    if (!fn.ok) return false;
                    if (std::fabs(fn.z - f0.z) > dz_cap) return false;
                    if (fn.area != prev.area && !joined(prev.area, fn.area)) return false;
                    prev = fn;
                } else {
                    if (!fn.ok) {
                        dropped = true;
                        continue;
                    }
                    if (fn.z > f0.z + dz_cap) return false;  // reject upward parapet / obstacle ahead
                    if (fn.z < f0.z - dz_cap) {
                        dropped = true;                      // forward rooftop drop-off permitted
                        continue;
                    }
                    if (!dropped && fn.area != prev.area && !joined(prev.area, fn.area)) return false;
                    prev = fn;
                }
            }
        }
#ifndef ARRIVAL_MUTANT_PRONE_SKIPS_LATERAL_WIDTH
        if (require_lateral_width) {
            const float mx = ox - fx * kProneLegLateralDistBackU;
            const float my = oy - fy * kProneLegLateralDistBackU;
            const float sx = -fy;
            const float sy = fx;
            const float signs[2] = {1.0f, -1.0f};
            for (int si = 0; si < 2; ++si) {
                const FloorSample fl = floor_at(
                    mx + sx * (signs[si] * kProneLegLateralHalfWidthU),
                    my + sy * (signs[si] * kProneLegLateralHalfWidthU),
                    mid_sample.z);
                if (!fl.ok) return false;
                if (std::fabs(fl.z - f0.z) > dz_cap) return false;
                const bool joined_ok =
                    (fl.area == f0.area) || joined(f0.area, fl.area) ||
                    (mid_sample.area != f0.area && (fl.area == mid_sample.area || joined(mid_sample.area, fl.area)));
                if (!joined_ok) return false;
            }
        }
#else
        (void)require_lateral_width;
        (void)mid_sample;
#endif
        return true;
    };

    if (check_one_yaw(watch_yaw_deg)) {
        if (out_diag_offset_deg != nullptr) *out_diag_offset_deg = 0.0f;
        return true;
    }
    if (allow_diag) {
        if (check_one_yaw(wrap_angle_deg_180(watch_yaw_deg + kProneDiagOffsetDeg))) {
            if (out_diag_offset_deg != nullptr) *out_diag_offset_deg = kProneDiagOffsetDeg;
            return true;
        }
        if (check_one_yaw(wrap_angle_deg_180(watch_yaw_deg - kProneDiagOffsetDeg))) {
            if (out_diag_offset_deg != nullptr) *out_diag_offset_deg = -kProneDiagOffsetDeg;
            return true;
        }
        if (relaxed_box) {
            if (check_one_yaw(wrap_angle_deg_180(watch_yaw_deg + kProneDiagWideOffsetDeg))) {
                if (out_diag_offset_deg != nullptr) *out_diag_offset_deg = kProneDiagWideOffsetDeg;
                return true;
            }
            if (check_one_yaw(wrap_angle_deg_180(watch_yaw_deg - kProneDiagWideOffsetDeg))) {
                if (out_diag_offset_deg != nullptr) *out_diag_offset_deg = -kProneDiagWideOffsetDeg;
                return true;
            }
        }
    }
    return false;
}

struct AmbushProneIn {
    std::int32_t now_ms = 0;
    bool alive = false;
    bool remote = false;
    bool on_ground = false;
    bool busy = false;
    bool evading_hazard = false;
    bool vantage_active = false;
    bool arrived = false;
    bool walking = false;
    std::int32_t goal_stance = kStand;
    std::uint32_t goal_seq = 0u;
    bool has_watch = false;
    float watch_dist_2d = 0.0f;
    float watch_yaw_deg = 0.0f;
    bool has_target = false;
    bool target_visible = false;
    std::int32_t target_no_trace_ms = 0;
    float nearest_enemy_dist_u = 9999.0f;
    bool has_enemy_yaw = false;
    float enemy_yaw_deg = 0.0f;
    bool has_incoming_hit = false;
    std::int32_t incoming_hit_ms = -100000;
    float incoming_hit_yaw_deg = 0.0f;
    // Live aim yaw (in.viewangles.y) for 55-deg off-arc enemy/hit wake-up while s.watch_yaw_deg
    // remains the entry yaw used as the +/-50-deg sector-scanner clamp center!
    bool has_live_aim_yaw = false;
    float live_aim_yaw_deg = 0.0f;
    // Stay kPending for 1 tick on arrived && !arrived_prev while objective sector-scan populates focus_pt.
    bool defer_missing_watch = false;
    // Combat Movement Tuning Rev 4 (all default-safe = exact legacy / WaW T4 behavior).
    std::uint8_t prone_use_level = 1u;        // 1=legacy (6u/220u, no calm re-prone), 2=normal (12u/140u, 4s), 3=high (2.5s)
    bool allow_diag = false;                  // probe +/-25 deg yaw offsets if 0 deg leg-room fails
    bool allow_wide_diag = false;             // also probe +/-45 deg yaw offsets (1-arg fallback parity with relaxed_box)
    bool allow_forward_drop = false;          // rooftop/ridge forward overhang flag
    bool require_lateral_width = false;       // WS3.3: +/-12 u lateral .bna check on narrow-ledge vantages
    bool pitch_clamped = false;               // WS4: +/-37 deg prone pitch clamp veto on indirect-corner fallback
    bool check_prone_latch = false;           // opt-in 450 ms PMF_PRONE physical latch watchdog (MW3 true, WaW T4 false!)
    bool is_prone_actual = false;             // live (pm_flags & kPmFlagProne) != 0
    bool prone_suppressed_externally = false; // e.g. eff_foliage_floor tall-grass rise pauses 450 ms latch timer
    float current_body_yaw_deg = 0.0f;        // live body/view yaw for align_before_prone (>15 deg check)
    float origin_x = 0.0f;                    // bot origin XY for <=16 u 0-ray cached calm re-prone
    float origin_y = 0.0f;
};

// Classification returned by Step 1 of WS4 indirect-corner sightline fallback (2 rays max: +40 u crouch, +60 u stand).
enum class SightFallbackClass : std::uint8_t {
    kCrouchOpen  = 0u,  // +40 u crouch ray clear -> real low cover (15-35 u curb/crate) -> kDowngraded (++down_sight)
    kStandOnly   = 1u,  // !crouch_open && stand_open -> real waist-high cover (40-55 u) -> kDowngradedStand (++down_stand)
    kBothBlocked = 2u,  // !crouch_open && !stand_open -> indirect/corner watch point -> Step 2 foreground check
};

struct AmbushProneOut {
    bool hold_prone = false;
    bool downgraded_to_crouch = false;
    bool downgraded_to_stand = false;
    bool woke_up = false;
    bool align_before_prone = false;
    bool hold_align_yaw = false;              // keeps body yaw locked on align_yaw_deg during PM_CheckProne drop until is_prone_actual latches
    float align_yaw_deg = 0.0f;
};

// Round-safe, edge-counted telemetry for AmbushProneTable (Prone Hotfix Rev 2, Fix 5 / Catch #6).
// clear_all() preserves these across rounds; reset_counters() resets them only on map reset (bodyg::reset_all()).
struct ProneCounters {
    std::uint64_t arrivals = 0;
    std::uint64_t eligible = 0;
    std::uint64_t eligible_corner = 0;
    std::uint64_t held = 0;
    std::uint64_t down_watch = 0;
    std::uint64_t down_leg = 0;
    std::uint64_t down_sight = 0;
    std::uint64_t down_latch = 0;
    std::uint64_t down_stand = 0;
    std::uint64_t woke = 0;
    std::uint64_t reproned = 0;
};

class AmbushProneTable {
public:
    const ProneCounters& counters() const noexcept { return counters_; }
    void reset_counters() noexcept { counters_ = ProneCounters{}; }

    bool is_holding(int bot) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
        return slots_[static_cast<std::size_t>(bot)].holding;
    }

    bool is_aligning(int bot, std::uint32_t goal_seq) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
        const Slot& s = slots_[static_cast<std::size_t>(bot)];
        return s.goal_seq == goal_seq && s.eval == Eval::kEligible && s.aligning;
    }

    bool is_downgraded(int bot, std::uint32_t goal_seq) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
        const Slot& s = slots_[static_cast<std::size_t>(bot)];
        return s.goal_seq == goal_seq &&
               (s.eval == Eval::kDowngraded || s.eval == Eval::kDowngradeCheckPending);
    }

    bool is_downgraded_stand(int bot, std::uint32_t goal_seq) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
        const Slot& s = slots_[static_cast<std::size_t>(bot)];
        return s.goal_seq == goal_seq && s.eval == Eval::kDowngradedStand;
    }

    float watch_yaw_deg(int bot) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return 0.0f;
        return slots_[static_cast<std::size_t>(bot)].watch_yaw_deg;
    }

    float align_yaw_deg(int bot) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return 0.0f;
        return slots_[static_cast<std::size_t>(bot)].align_yaw_deg;
    }

    float latched_body_yaw_deg(int bot) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return 0.0f;
        return slots_[static_cast<std::size_t>(bot)].latched_body_yaw_deg;
    }

    // Pre-FightLegs check: if currently holding prone, verifies all 5 instant 1-frame wake-ups.
    // Returns true UNCONDITIONALLY (no 1.8 s timer!) while holding and no wake-up fired -> li.at_spot = true.
    bool check_pre_fight(bool on, int bot, const AmbushProneIn& in) noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        if (!on) {
            if (s.holding) s = Slot{};
            return false;
        }
        if (!s.holding) return false;
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_GOAL_SEQ
        if (s.goal_seq != in.goal_seq) {
            s = Slot{};
            s.goal_seq = in.goal_seq;
            s.wake_ms = in.now_ms;
            ++counters_.woke;
            return false;
        }
#endif
        const float wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : s.watch_yaw_deg;
        if (!in.alive || in.remote || !in.on_ground || in.busy || in.vantage_active ||
            !in.arrived || in.goal_stance != kProne ||
            wake_up_triggered(in, wake_yaw, s.entered_ms, s.latched_body_yaw_deg)) {
            s.holding = false;
            s.aligning = false;
            s.eval = Eval::kWokeUp;
            s.wake_ms = in.now_ms;
            s.calm_since_ms = -1;
            ++counters_.woke;
            return false;
        }
#ifdef ARRIVAL_MUTANT_PRONE_1800MS_TIMER
        if (in.has_target && (in.now_ms - s.entered_ms) >= 1800) {
            s.holding = false;
            s.aligning = false;
            s.eval = Eval::kWokeUp;
            s.wake_ms = in.now_ms;
            s.calm_since_ms = -1;
            ++counters_.woke;
            return false;
        }
#endif
        return true;
    }

    // Post-Corridor step (6-arg legacy overload; existing tests & legacy callers call this unchanged).
    template <class LegRoomFn, class SightRayFn, class CanSpendFn>
    AmbushProneOut step(bool on, int bot, const AmbushProneIn& in,
                        LegRoomFn&& leg_room_ok, SightRayFn&& sight_ray_ok, CanSpendFn&& can_spend_rays) noexcept {
        return step_impl<false, false>(on, bot, in, leg_room_ok, sight_ray_ok, can_spend_rays,
                                       []() noexcept { return SightFallbackClass::kCrouchOpen; },
                                       []() noexcept { return false; });
    }

    // Post-Corridor step (7-arg Rev 4 overload with waist-cover crouch_clear_ok callback for kDowngradedStand
    // and kDowngradeCheckPending when the 4-ray per-frame budget is full on arrival sight/leg or watchdog downgrade).
    template <class LegRoomFn, class SightRayFn, class CanSpendFn, class CrouchClearFn>
    AmbushProneOut step(bool on, int bot, const AmbushProneIn& in,
                        LegRoomFn&& leg_room_ok, SightRayFn&& sight_ray_ok, CanSpendFn&& can_spend_rays,
                        CrouchClearFn&& crouch_clear_ok) noexcept {
        auto classify = [&]() noexcept -> SightFallbackClass {
            return crouch_clear_ok() ? SightFallbackClass::kCrouchOpen : SightFallbackClass::kStandOnly;
        };
        return step_impl<true, false>(on, bot, in, leg_room_ok, sight_ray_ok, can_spend_rays,
                                      classify, []() noexcept { return false; });
    }

    // Post-Corridor step (8-arg WS4 overload with budgeted 2-ray-per-tick indirect-corner fallback:
    // crouch_stand_class classifies +40/+60 u cover vs indirect corner; corner_fg_ok traces terrain/balcony-sloped
    // 180 u foreground rays when !pitch_clamped && kBothBlocked && watch_dist_2d >= 140 u).
    template <class LegRoomFn, class SightRayFn, class CanSpendFn, class CrouchStandFn, class CornerFgFn>
    AmbushProneOut step(bool on, int bot, const AmbushProneIn& in,
                        LegRoomFn&& leg_room_ok, SightRayFn&& sight_ray_ok, CanSpendFn&& can_spend_rays,
                        CrouchStandFn&& crouch_stand_class, CornerFgFn&& corner_fg_ok) noexcept {
        return step_impl<true, true>(on, bot, in, leg_room_ok, sight_ray_ok, can_spend_rays,
                                     crouch_stand_class, corner_fg_ok);
    }

    void clear(int bot) noexcept {
        if (bot < 0 || bot >= kMaxBots) return;
        slots_[static_cast<std::size_t>(bot)] = Slot{};
    }

    void clear_all() noexcept {
        for (int b = 0; b < kMaxBots; ++b) clear(b);
    }

private:
    enum class Eval : std::uint8_t {
        kPending = 0u,
        kEligible = 1u,
        kDowngraded = 2u,
        kWokeUp = 3u,
        kDowngradedStand = 4u,
        kDowngradeCheckPending = 5u,
        kCornerCheckPending = 6u,
        kCornerFgPending = 7u,
    };

    enum class DownReason : std::uint8_t {
        kLatch = 0u,
        kSight = 1u,
        kLeg   = 2u,
    };

    struct Slot {
        std::uint32_t goal_seq = 0u;
        Eval eval = Eval::kPending;
        DownReason pending_down_reason = DownReason::kLatch;
        bool holding = false;
        bool aligning = false;
        bool aligned_once = false;
        bool deferred_once = false;
        bool verified_once = false;
        bool arrival_counted = false;
        bool from_calm_reprone = false;
        float verified_origin_x = 0.0f;
        float verified_origin_y = 0.0f;
        float watch_yaw_deg = 0.0f;
        float diag_offset_deg = 0.0f;
        float align_yaw_deg = 0.0f;
        float latched_body_yaw_deg = 0.0f;
        std::int32_t entered_ms = 0;
        std::int32_t align_start_ms = 0;
        std::int32_t latch_start_ms = -1;
        std::int32_t calm_since_ms = -1;
        std::int32_t wake_ms = -100000;
    };

    template <bool HasCrouchClearCb, bool HasCornerFallback,
              class LegRoomFn, class SightRayFn, class CanSpendFn,
              class CrouchStandFn, class CornerFgFn>
    AmbushProneOut step_impl(bool on, int bot, const AmbushProneIn& in,
                             LegRoomFn&& leg_room_ok, SightRayFn&& sight_ray_ok, CanSpendFn&& can_spend_rays,
                             CrouchStandFn&& crouch_stand_class, CornerFgFn&& corner_fg_ok) noexcept {
        AmbushProneOut out{};
        if (bot < 0 || bot >= kMaxBots) return out;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        if (!on) {
            if (s.holding || s.aligning || s.eval != Eval::kPending) s = Slot{};
            return out;
        }
        if (s.wake_ms == in.now_ms) {
            out.woke_up = true;
            return out;
        }
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_GOAL_SEQ
        if (s.goal_seq != in.goal_seq) {
            const bool was_holding = s.holding;
            s = Slot{};
            s.goal_seq = in.goal_seq;
            if (was_holding) {
                s.wake_ms = in.now_ms;
                ++counters_.woke;
                out.woke_up = true;
                return out;
            }
        }
#endif
        const bool basic_ok = in.alive && !in.remote && in.on_ground && !in.busy &&
                              !in.vantage_active && in.goal_stance == kProne;
        if (!basic_ok || !in.arrived || in.walking) {
            if (s.holding || s.aligning) {
                s.holding = false;
                s.aligning = false;
                s.eval = Eval::kWokeUp;
                s.calm_since_ms = -1;
                ++counters_.woke;
                out.woke_up = true;
            } else if (s.eval == Eval::kCornerCheckPending || s.eval == Eval::kCornerFgPending) {
                s.eval = Eval::kPending;
                s.from_calm_reprone = false;
            }
            return out;
        }

        auto bump_crouch_down_counter = [&](DownReason r) noexcept {
            if (r == DownReason::kSight) {
                ++counters_.down_sight;
            } else if (r == DownReason::kLeg) {
                ++counters_.down_leg;
            } else {
                ++counters_.down_latch;
            }
        };

        auto finish_downgrade_with_crouch_check = [&](DownReason r) noexcept {
            s.holding = false;
            s.aligning = false;
            s.from_calm_reprone = false;
            if constexpr (HasCrouchClearCb) {
                if (!can_spend_rays(2)) {
                    s.eval = Eval::kDowngradeCheckPending;
                    s.pending_down_reason = r;
                    out.downgraded_to_crouch = true;
                    return;
                }
                const SightFallbackClass cls = crouch_stand_class();
                if (cls == SightFallbackClass::kStandOnly) {
                    s.eval = Eval::kDowngradedStand;
                    ++counters_.down_stand;
                    out.downgraded_to_stand = true;
                } else {
                    s.eval = Eval::kDowngraded;
                    bump_crouch_down_counter(r);
                    out.downgraded_to_crouch = true;
                }
            } else {
                s.eval = Eval::kDowngraded;
                bump_crouch_down_counter(r);
                out.downgraded_to_crouch = true;
            }
        };

        auto enter_eligible = [&](float watch_yaw, float diag_offset, bool from_corner) noexcept {
            s.eval = Eval::kEligible;
            ++counters_.eligible;
            if (from_corner) ++counters_.eligible_corner;
            if (s.from_calm_reprone) {
                ++counters_.reproned;
                s.from_calm_reprone = false;
            }
            s.holding = false;
            s.aligning = false;
            s.aligned_once = false;
            s.goal_seq = in.goal_seq;
            s.watch_yaw_deg = watch_yaw;
            s.diag_offset_deg = diag_offset;
            s.align_yaw_deg = wrap_angle_deg_180(watch_yaw + diag_offset);
            s.latched_body_yaw_deg = s.align_yaw_deg;
            s.verified_once = true;
            s.verified_origin_x = in.origin_x;
            s.verified_origin_y = in.origin_y;
            s.entered_ms = in.now_ms;
            s.align_start_ms = in.now_ms;
            s.latch_start_ms = -1;
            s.calm_since_ms = -1;
        };

        if (s.eval == Eval::kDowngradedStand) {
            out.downgraded_to_stand = true;
            return out;
        }
        if (s.eval == Eval::kDowngradeCheckPending) {
            finish_downgrade_with_crouch_check(s.pending_down_reason);
            return out;
        }
        if (s.eval == Eval::kDowngraded) {
            out.downgraded_to_crouch = true;
            return out;
        }

        // 0-ray cached calm re-prone (level >= 2 only; level 1 / legacy stays kWokeUp permanently).
        if (s.eval == Eval::kWokeUp) {
            if (in.prone_use_level < 2u) {
                return out;
            }
            const bool recent_hit = in.has_incoming_hit && in.now_ms >= in.incoming_hit_ms &&
                                    (in.now_ms - in.incoming_hit_ms) <= kProneRecentHitWindowMs;
            const bool is_calm = !in.has_target && !in.evading_hazard && !recent_hit;
            if (!is_calm) {
                s.calm_since_ms = -1;
                return out;
            }
            if (s.calm_since_ms < 0) {
                s.calm_since_ms = in.now_ms;
                return out;
            }
            const std::int32_t settle_ms =
                (in.prone_use_level >= 3u) ? kProneCalmReproneHighMs : kProneCalmReproneNormalMs;
            if ((in.now_ms - s.calm_since_ms) < settle_ms) {
                return out;
            }
            const float sdx = in.origin_x - s.verified_origin_x;
            const float sdy = in.origin_y - s.verified_origin_y;
            const float shift_u = std::sqrt(sdx * sdx + sdy * sdy);
            const bool fresh_watch_ok =
                !in.has_watch ||
                (std::fabs(wrap_angle_deg_180(in.watch_yaw_deg - s.watch_yaw_deg)) <= 25.0f);
            s.calm_since_ms = -1;
#ifndef ARRIVAL_MUTANT_PRONE_REPRONE_SPENDS_RAYS
            if (s.verified_once && shift_u <= kProneCalmReproneMaxShiftU && fresh_watch_ok) {
                s.eval = Eval::kEligible;
                s.holding = false;
                s.aligning = false;
                s.aligned_once = false;
                s.latched_body_yaw_deg = s.align_yaw_deg;
                s.entered_ms = in.now_ms;
                s.align_start_ms = in.now_ms;
                s.latch_start_ms = -1;
                ++counters_.reproned;
            } else {
                s.eval = Eval::kPending;
                s.deferred_once = false;
                s.arrival_counted = false;
                s.from_calm_reprone = true;
            }
#else
            (void)shift_u;
            (void)fresh_watch_ok;
            s.eval = Eval::kPending;
            s.deferred_once = false;
            s.arrival_counted = false;
            s.from_calm_reprone = true;
#endif
        }

        // Eval::kPending: first arrival tick for this goal_seq (or re-verify after >16 u shift / >25 deg yaw turn).
        if (s.eval == Eval::kPending) {
            if (!s.arrival_counted) {
                s.arrival_counted = true;
                ++counters_.arrivals;
            }
            const std::int32_t pre_hit_floor = in.now_ms - kProneRecentHitWindowMs;
            const float init_wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : in.watch_yaw_deg;
            if (wake_up_triggered(in, init_wake_yaw, pre_hit_floor, init_wake_yaw)) {
                s.eval = Eval::kWokeUp;
                s.calm_since_ms = -1;
                s.from_calm_reprone = false;
                ++counters_.woke;
                out.woke_up = true;
                return out;
            }
            const float min_watch_u = prone_min_watch_dist(in.prone_use_level);
            if (!in.has_watch || in.watch_dist_2d < min_watch_u) {
                if (in.defer_missing_watch && !s.deferred_once) {
                    s.deferred_once = true;
                    out.downgraded_to_crouch = true;
                    return out;
                }
                s.eval = Eval::kDowngraded;
                s.from_calm_reprone = false;
                ++counters_.down_watch;
                out.downgraded_to_crouch = true;
                return out;
            }
            float chosen_diag_deg = 0.0f;
#ifndef ARRIVAL_MUTANT_PRONE_SKIPS_LEGROOM
            bool leg_ok = false;
            if constexpr (std::is_invocable_r_v<bool, LegRoomFn&, float, float*>) {
                // Single-call 2-arg callback: delegates diagonal retry to check_prone_leg_room(..., out_diag)
                // so diagonal probing happens in one place (never hides offsets or double-probes).
                leg_ok = leg_room_ok(in.watch_yaw_deg, &chosen_diag_deg);
            } else {
                // 1-arg callback tests a single yaw (pass allow_diag=false to check_prone_leg_room);
                // step_impl performs 0/+25/-25 (and +/-45 ONLY when allow_wide_diag is true).
                leg_ok = leg_room_ok(in.watch_yaw_deg);
                if (!leg_ok && in.allow_diag) {
                    if (leg_room_ok(wrap_angle_deg_180(in.watch_yaw_deg + kProneDiagOffsetDeg))) {
                        leg_ok = true;
                        chosen_diag_deg = kProneDiagOffsetDeg;
                    } else if (leg_room_ok(wrap_angle_deg_180(in.watch_yaw_deg - kProneDiagOffsetDeg))) {
                        leg_ok = true;
                        chosen_diag_deg = -kProneDiagOffsetDeg;
                    } else if (in.allow_wide_diag) {
                        if (leg_room_ok(wrap_angle_deg_180(in.watch_yaw_deg + kProneDiagWideOffsetDeg))) {
                            leg_ok = true;
                            chosen_diag_deg = kProneDiagWideOffsetDeg;
                        } else if (leg_room_ok(wrap_angle_deg_180(in.watch_yaw_deg - kProneDiagWideOffsetDeg))) {
                            leg_ok = true;
                            chosen_diag_deg = -kProneDiagWideOffsetDeg;
                        }
                    }
                }
            }
            if (!leg_ok) {
                finish_downgrade_with_crouch_check(DownReason::kLeg);
                return out;
            }
#else
            (void)leg_room_ok;
#endif
            if (!can_spend_rays(2)) {
                // Defer evaluation by 1 tick when per-frame sight budget is full; crouch cleanly meanwhile.
                out.downgraded_to_crouch = true;
                return out;
            }
#ifndef ARRIVAL_MUTANT_PRONE_SKIPS_SIGHT_RAYS
            const float ray_low_h = (in.prone_use_level >= 2u) ? kProneRayMidHeightU : kProneRayLowHeightU;
            const float ray_high_h = (in.prone_use_level >= 2u) ? kProneRayUpperHeightU : kProneRayHighHeightU;
            bool ray_pitch_clamped = in.pitch_clamped;
            auto run_sight_ray = [&](float h) noexcept -> bool {
                if constexpr (std::is_invocable_r_v<bool, SightRayFn&, float, bool*>) {
                    return sight_ray_ok(h, &ray_pitch_clamped);
                } else {
                    return sight_ray_ok(h);
                }
            };
            const bool low_ok = run_sight_ray(ray_low_h);
            const bool high_ok = low_ok && run_sight_ray(ray_high_h);
            if (!high_ok) {
                if constexpr (HasCornerFallback) {
#ifdef ARRIVAL_MUTANT_PRONE_CORNER_IGNORES_PITCH_CLAMP
                    const bool allow_corner = (in.prone_use_level >= 2u);
                    (void)ray_pitch_clamped;
#else
                    const bool allow_corner = (in.prone_use_level >= 2u) && !ray_pitch_clamped;
#endif
                    if (allow_corner) {
                        s.watch_yaw_deg = in.watch_yaw_deg;
                        s.diag_offset_deg = chosen_diag_deg;
                        s.align_yaw_deg = wrap_angle_deg_180(in.watch_yaw_deg + chosen_diag_deg);
                        s.eval = Eval::kCornerCheckPending;
                        // Fall through to kCornerCheckPending below: runs Step 1 immediately if can_spend_rays(2)
                        // still has headroom (MW3 / <=40p 4-ray cap), or defers cleanly to next tick (WaW >40p 2-ray cap).
                    } else {
                        finish_downgrade_with_crouch_check(DownReason::kSight);
                        return out;
                    }
                } else {
                    finish_downgrade_with_crouch_check(DownReason::kSight);
                    return out;
                }
            } else {
                enter_eligible(in.watch_yaw_deg, chosen_diag_deg, false);
            }
#else
            (void)sight_ray_ok;
            enter_eligible(in.watch_yaw_deg, chosen_diag_deg, false);
#endif
        }

        // WS4 Step 1 (Eval::kCornerCheckPending): classify +40 u crouch / +60 u stand cover vs indirect corner (<= 2 rays).
        if constexpr (HasCornerFallback) {
            if (s.eval == Eval::kCornerCheckPending) {
                const std::int32_t pre_hit_floor = in.now_ms - kProneRecentHitWindowMs;
                const float init_wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : s.watch_yaw_deg;
                if (wake_up_triggered(in, init_wake_yaw, pre_hit_floor, init_wake_yaw)) {
                    s.eval = Eval::kWokeUp;
                    s.calm_since_ms = -1;
                    s.from_calm_reprone = false;
                    ++counters_.woke;
                    out.woke_up = true;
                    return out;
                }
                if (!can_spend_rays(2)) {
                    out.downgraded_to_crouch = true;
                    return out;
                }
                const SightFallbackClass cls = crouch_stand_class();
#ifndef ARRIVAL_MUTANT_PRONE_CORNER_IGNORES_CROUCH_OPEN
                if (cls == SightFallbackClass::kCrouchOpen) {
                    s.eval = Eval::kDowngraded;
                    s.from_calm_reprone = false;
                    ++counters_.down_sight;
                    out.downgraded_to_crouch = true;
                    return out;
                }
#endif
                if (cls == SightFallbackClass::kStandOnly) {
                    s.eval = Eval::kDowngradedStand;
                    s.from_calm_reprone = false;
                    ++counters_.down_stand;
                    out.downgraded_to_stand = true;
                    return out;
                }
                if (!in.has_watch || in.watch_dist_2d < kProneMinWatchDistRelaxedU) {
                    s.eval = Eval::kDowngraded;
                    s.from_calm_reprone = false;
                    ++counters_.down_sight;
                    out.downgraded_to_crouch = true;
                    return out;
                }
                s.eval = Eval::kCornerFgPending;
            }

            // WS4 Step 2 (Eval::kCornerFgPending): terrain/balcony-sloped 180 u dual foreground ray check (<= 2 rays).
            if (s.eval == Eval::kCornerFgPending) {
                const std::int32_t pre_hit_floor = in.now_ms - kProneRecentHitWindowMs;
                const float init_wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : s.watch_yaw_deg;
                if (wake_up_triggered(in, init_wake_yaw, pre_hit_floor, init_wake_yaw)) {
                    s.eval = Eval::kWokeUp;
                    s.calm_since_ms = -1;
                    s.from_calm_reprone = false;
                    ++counters_.woke;
                    out.woke_up = true;
                    return out;
                }
#ifndef ARRIVAL_MUTANT_PRONE_CORNER_SPENDS_OVER_BUDGET
                if (!can_spend_rays(2)) {
                    out.downgraded_to_crouch = true;
                    return out;
                }
#endif
                if (corner_fg_ok()) {
                    enter_eligible(s.watch_yaw_deg, s.diag_offset_deg, true);
                } else {
                    s.eval = Eval::kDowngraded;
                    s.from_calm_reprone = false;
                    ++counters_.down_sight;
                    out.downgraded_to_crouch = true;
                    return out;
                }
            }
        } else {
            (void)corner_fg_ok;
        }

        // Eval::kEligible: check wake-ups, run align_before_prone (15 deg for 0/+/-25, 8 deg for +/-45), then hold + watchdog.
        if (s.eval == Eval::kEligible) {
            const float wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : s.watch_yaw_deg;
            if (wake_up_triggered(in, wake_yaw, s.entered_ms, s.latched_body_yaw_deg)) {
                s.holding = false;
                s.aligning = false;
                s.eval = Eval::kWokeUp;
                s.calm_since_ms = -1;
                ++counters_.woke;
                out.woke_up = true;
                return out;
            }
#ifdef ARRIVAL_MUTANT_PRONE_1800MS_TIMER
            if (in.has_target && (in.now_ms - s.entered_ms) >= 1800) {
                s.holding = false;
                s.aligning = false;
                s.eval = Eval::kWokeUp;
                s.calm_since_ms = -1;
                ++counters_.woke;
                out.woke_up = true;
                return out;
            }
#endif
            const bool align_check_on =
#ifdef ARRIVAL_MUTANT_PRONE_ALIGN_SKIPS_ZERO_DEG
                (s.diag_offset_deg != 0.0f) && (in.check_prone_latch || in.allow_diag || in.prone_use_level >= 2u);
#else
                (in.check_prone_latch || in.allow_diag || in.prone_use_level >= 2u);
#endif
            const float align_tol = (std::fabs(s.diag_offset_deg) > kProneDiagOffsetDeg + 0.1f)
                                        ? kProneAlignWideYawTolDeg
                                        : kProneAlignYawTolDeg;
            const float yaw_err = std::fabs(wrap_angle_deg_180(in.current_body_yaw_deg - s.align_yaw_deg));
            if (in.prone_suppressed_externally && !s.aligned_once && !in.is_prone_actual) {
                // Prone is temporarily suppressed externally before the initial standing turn completes
                // (tall grass/water/betty/flamethrower): pause alignment without stamping aligned_once
                // or latching an unaligned yaw, keep hold_align_yaw=false, and refresh align_start_ms
                // so the bot still gets a clean turn window once suppression clears.
                s.aligning = false;
                s.holding = false;
                s.latch_start_ms = -1;
                s.align_start_ms = in.now_ms;
                out.hold_prone = true;
                return out;
            }
            if (!s.aligned_once && align_check_on && !in.is_prone_actual && yaw_err > align_tol) {
                if (!in.has_target && (in.now_ms - s.align_start_ms) < kProneAlignTimeoutMs) {
                    s.aligning = true;
                    s.holding = false;
                    s.latch_start_ms = -1;
                    out.align_before_prone = true;
                    out.hold_align_yaw = true;
                    out.align_yaw_deg = s.align_yaw_deg;
                    return out;
                }
                if (in.prone_use_level >= 2u && s.diag_offset_deg != 0.0f) {
                    s.holding = false;
                    s.aligning = false;
                    s.eval = Eval::kDowngraded;
                    ++counters_.down_leg;
                    out.downgraded_to_crouch = true;
                    return out;
                }
            }
            if (!s.aligned_once) {
                s.latched_body_yaw_deg = in.current_body_yaw_deg;
            }
            s.aligned_once = true;
            s.aligning = false;
            s.holding = true;

            // Opt-in 450 ms PMF_PRONE physical latch watchdog (MW3 sets check_prone_latch=true; WaW T4 leaves false).
#ifdef ARRIVAL_MUTANT_PRONE_WATCHDOG_IGNORES_OPT_IN
            const bool run_watchdog = true;
#else
            const bool run_watchdog = in.check_prone_latch;
#endif
#ifndef ARRIVAL_MUTANT_PRONE_WATCHDOG_IGNORED
            if (run_watchdog) {
                if (in.is_prone_actual || in.prone_suppressed_externally) {
                    s.latch_start_ms = -1;
                } else if (s.latch_start_ms < 0) {
                    s.latch_start_ms = in.now_ms;
                } else if ((in.now_ms - s.latch_start_ms) >= kProneLatchWatchdogMs) {
                    finish_downgrade_with_crouch_check(DownReason::kLatch);
                    return out;
                }
            }
#else
            (void)run_watchdog;
#endif
            out.hold_prone = true;
            if (align_check_on && !in.is_prone_actual && !in.has_target && !in.prone_suppressed_externally) {
                // Keep body yaw locked on s.align_yaw_deg while pressing prone until PMF_PRONE physically latches
                // so the bot does not swing back into a blocked wall yaw during the ~200 ms drop animation!
                // Release immediately when prone is externally suppressed (tall grass/water/betty/flamethrower)
                // so bots never stay staring off-angle while prevented from dropping prone!
                out.hold_align_yaw = true;
                out.align_yaw_deg = s.align_yaw_deg;
            }
            ++counters_.held;
            return out;
        }
        return out;
    }

    static bool wake_up_triggered(const AmbushProneIn& in, float ref_watch_yaw, std::int32_t entered_ms,
                                  float latched_body_yaw) noexcept {
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_HAZARD
        if (in.evading_hazard) return true;
#endif
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_CLOSE
        const bool in_arc_lvl2 =
            (in.prone_use_level >= 2u) && in.has_enemy_yaw &&
            (std::fabs(wrap_angle_deg_180(in.enemy_yaw_deg - ref_watch_yaw)) <= kProneWakeOffArcDeg);
        const float close_dist_u = in_arc_lvl2 ? kProneWakeCloseInArcDistU : kProneWakeCloseDistU;
        if (in.nearest_enemy_dist_u < close_dist_u) return true;
#endif
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_OFF_ARC
        if (in.has_enemy_yaw) {
            const float dyaw = std::fabs(wrap_angle_deg_180(in.enemy_yaw_deg - ref_watch_yaw));
            if (dyaw > kProneWakeOffArcDeg) return true;
        }
        if (in.has_incoming_hit && in.incoming_hit_ms >= entered_ms &&
            in.now_ms >= in.incoming_hit_ms && (in.now_ms - in.incoming_hit_ms) <= kProneRecentHitWindowMs) {
            const float hyaw = std::fabs(wrap_angle_deg_180(in.incoming_hit_yaw_deg - ref_watch_yaw));
            if (hyaw > kProneWakeOffArcDeg) return true;
        }
#else
        (void)ref_watch_yaw;
        (void)entered_ms;
#endif
#ifndef ARRIVAL_MUTANT_PRONE_DIAG_CLAMP_NO_WAKE
        // Level >= 2 body-clamp wake: IW5/T4 clamp prone aim at +/-85 deg around ps->proneDirection
        // (latched_body_yaw), so wake in 1 frame past +/-70 deg for 0 deg, +/-25 deg, and +/-45 deg holds!
        if (in.prone_use_level >= 2u) {
            if (in.has_enemy_yaw) {
                const float bdyaw = std::fabs(wrap_angle_deg_180(in.enemy_yaw_deg - latched_body_yaw));
                if (bdyaw > kProneWakeBodyClampDeg) return true;
            }
            if (in.has_incoming_hit && in.incoming_hit_ms >= entered_ms &&
                in.now_ms >= in.incoming_hit_ms && (in.now_ms - in.incoming_hit_ms) <= kProneRecentHitWindowMs) {
                const float bhyaw = std::fabs(wrap_angle_deg_180(in.incoming_hit_yaw_deg - latched_body_yaw));
                if (bhyaw > kProneWakeBodyClampDeg) return true;
            }
        }
#else
        (void)latched_body_yaw;
#endif
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_LOS_LOSS
        if (in.has_target && !in.target_visible && in.target_no_trace_ms > kProneWakeNoTraceMs) return true;
#endif
        return false;
    }

    std::array<Slot, static_cast<std::size_t>(kMaxBots)> slots_{};
    ProneCounters counters_{};
};

}  // namespace botarrive
