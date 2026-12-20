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
constexpr float kProneLegFrontU = 24.0f;
constexpr float kProneLegMaxDzU = 6.0f;
constexpr float kProneEyeHeightU = 11.0f;
constexpr float kProneRayLowHeightU = 28.0f;
constexpr float kProneRayHighHeightU = 48.0f;
constexpr float kProneMinWatchDistU = 220.0f;
constexpr float kProneWakeCloseDistU = 180.0f;
constexpr float kProneWakeOffArcDeg = 55.0f;
constexpr std::int32_t kProneWakeNoTraceMs = 350;
constexpr std::int32_t kProneRecentHitWindowMs = 250;
constexpr int kProneRayBudgetPerFrame = 4;  // 2 rays/bot -> at most 2 prone arrivals checked per 50 ms frame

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

// Gate 1: .bna flat leg-room (-48 u back to +24 u front along watch_yaw_deg within |dz| <= 6 u, joined areas).
template <class FloorFn, class JoinedFn>
inline bool check_prone_leg_room(float ox, float oy, float oz, float watch_yaw_deg,
                                 FloorFn&& floor_at, JoinedFn&& joined) noexcept {
    const FloorSample f0 = floor_at(ox, oy, oz);
    if (!f0.ok) return false;
    const float rad = watch_yaw_deg * 0.01745329252f;
    const float fx = std::cos(rad);
    const float fy = std::sin(rad);
    auto trace_dir = [&](float dx, float dy, float step_u, float max_u) -> bool {
        FloorSample prev = f0;
        for (float d = step_u; d <= max_u + 0.01f; d += step_u) {
            const FloorSample fn = floor_at(ox + dx * d, oy + dy * d, prev.z);
            if (!fn.ok) return false;
            if (std::fabs(fn.z - f0.z) > kProneLegMaxDzU) return false;
            if (fn.area != prev.area && !joined(prev.area, fn.area)) return false;
            prev = fn;
        }
        return true;
    };
    return trace_dir(-fx, -fy, 16.0f, kProneLegBackU) && trace_dir(fx, fy, 12.0f, kProneLegFrontU);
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
};

struct AmbushProneOut {
    bool hold_prone = false;
    bool downgraded_to_crouch = false;
    bool woke_up = false;
};

class AmbushProneTable {
public:
    bool is_holding(int bot) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
        return slots_[static_cast<std::size_t>(bot)].holding;
    }

    bool is_downgraded(int bot, std::uint32_t goal_seq) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return false;
        const Slot& s = slots_[static_cast<std::size_t>(bot)];
        return s.goal_seq == goal_seq && s.eval == Eval::kDowngraded;
    }

    float watch_yaw_deg(int bot) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return 0.0f;
        return slots_[static_cast<std::size_t>(bot)].watch_yaw_deg;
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
            return false;
        }
#endif
        const float wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : s.watch_yaw_deg;
        if (!in.alive || in.remote || !in.on_ground || in.busy || in.vantage_active ||
            !in.arrived || in.goal_stance != kProne ||
            wake_up_triggered(in, wake_yaw, s.entered_ms)) {
            s.holding = false;
            s.eval = Eval::kWokeUp;
            s.wake_ms = in.now_ms;
            return false;
        }
#ifdef ARRIVAL_MUTANT_PRONE_1800MS_TIMER
        if (in.has_target && (in.now_ms - s.entered_ms) >= 1800) {
            s.holding = false;
            s.eval = Eval::kWokeUp;
            s.wake_ms = in.now_ms;
            return false;
        }
#endif
        return true;
    }

    // Post-Corridor step: evaluates dual-gate once per arrived goal_seq, maintains hold_prone, or wakes up in 1 frame.
    template <class LegRoomFn, class SightRayFn, class CanSpendFn>
    AmbushProneOut step(bool on, int bot, const AmbushProneIn& in,
                        LegRoomFn&& leg_room_ok, SightRayFn&& sight_ray_ok, CanSpendFn&& can_spend_rays) noexcept {
        AmbushProneOut out{};
        if (bot < 0 || bot >= kMaxBots) return out;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        if (!on) {
            if (s.holding || s.eval != Eval::kPending) s = Slot{};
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
                out.woke_up = true;
                return out;
            }
        }
#endif
        const bool basic_ok = in.alive && !in.remote && in.on_ground && !in.busy &&
                              !in.vantage_active && in.goal_stance == kProne;
        if (!basic_ok || !in.arrived || in.walking) {
            if (s.holding) {
                s.holding = false;
                s.eval = Eval::kWokeUp;
                out.woke_up = true;
            }
            return out;
        }
        if (s.eval == Eval::kWokeUp) {
            return out;
        }
        if (s.eval == Eval::kDowngraded) {
            out.downgraded_to_crouch = true;
            return out;
        }
        if (s.eval == Eval::kEligible && s.holding) {
            const float wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : s.watch_yaw_deg;
            if (wake_up_triggered(in, wake_yaw, s.entered_ms)) {
                s.holding = false;
                s.eval = Eval::kWokeUp;
                out.woke_up = true;
                return out;
            }
#ifdef ARRIVAL_MUTANT_PRONE_1800MS_TIMER
            if (in.has_target && (in.now_ms - s.entered_ms) >= 1800) {
                s.holding = false;
                s.eval = Eval::kWokeUp;
                out.woke_up = true;
                return out;
            }
#endif
            out.hold_prone = true;
            return out;
        }
        // Eval::kPending: first arrival tick for this goal_seq.
        const std::int32_t pre_hit_floor = in.now_ms - kProneRecentHitWindowMs;
        const float init_wake_yaw = in.has_live_aim_yaw ? in.live_aim_yaw_deg : in.watch_yaw_deg;
        if (wake_up_triggered(in, init_wake_yaw, pre_hit_floor)) {
            s.eval = Eval::kWokeUp;
            out.woke_up = true;
            return out;
        }
        if (!in.has_watch || in.watch_dist_2d < kProneMinWatchDistU) {
            if (in.defer_missing_watch && !s.deferred_once) {
                s.deferred_once = true;
                out.downgraded_to_crouch = true;
                return out;
            }
            s.eval = Eval::kDowngraded;
            out.downgraded_to_crouch = true;
            return out;
        }
#ifndef ARRIVAL_MUTANT_PRONE_SKIPS_LEGROOM
        if (!leg_room_ok(in.watch_yaw_deg)) {
            s.eval = Eval::kDowngraded;
            out.downgraded_to_crouch = true;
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
        const bool low_ok = sight_ray_ok(kProneRayLowHeightU);
        const bool high_ok = low_ok && sight_ray_ok(kProneRayHighHeightU);
        if (!high_ok) {
            s.eval = Eval::kDowngraded;
            out.downgraded_to_crouch = true;
            return out;
        }
#else
        (void)sight_ray_ok;
#endif
        s.eval = Eval::kEligible;
        s.holding = true;
        s.goal_seq = in.goal_seq;
        s.watch_yaw_deg = in.watch_yaw_deg;
        s.entered_ms = in.now_ms;
        out.hold_prone = true;
        return out;
    }

    void clear(int bot) noexcept {
        if (bot < 0 || bot >= kMaxBots) return;
        slots_[static_cast<std::size_t>(bot)] = Slot{};
    }

    void clear_all() noexcept {
        for (int b = 0; b < kMaxBots; ++b) clear(b);
    }

private:
    enum class Eval : std::uint8_t { kPending = 0u, kEligible = 1u, kDowngraded = 2u, kWokeUp = 3u };

    struct Slot {
        std::uint32_t goal_seq = 0u;
        Eval eval = Eval::kPending;
        bool holding = false;
        bool deferred_once = false;
        float watch_yaw_deg = 0.0f;
        std::int32_t entered_ms = 0;
        std::int32_t wake_ms = -100000;
    };

    static bool wake_up_triggered(const AmbushProneIn& in, float ref_watch_yaw, std::int32_t entered_ms) noexcept {
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_HAZARD
        if (in.evading_hazard) return true;
#endif
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_CLOSE
        if (in.nearest_enemy_dist_u < kProneWakeCloseDistU) return true;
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
#ifndef ARRIVAL_MUTANT_PRONE_IGNORES_LOS_LOSS
        if (in.has_target && !in.target_visible && in.target_no_trace_ms > kProneWakeNoTraceMs) return true;
#endif
        return false;
    }

    std::array<Slot, static_cast<std::size_t>(kMaxBots)> slots_{};
};

}  // namespace botarrive
