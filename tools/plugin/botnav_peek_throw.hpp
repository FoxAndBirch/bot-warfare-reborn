#pragma once
// Corner peek x native throw: overlap counters and an optional guard.
//
// Pure logic, no engine calls, so peek_throw_selftest.py can run it offline. Only botnav_body_glue.inl includes
// it; bottickfix.dll does not, so its bytes do not change.
//
// Two overlaps can happen (read in the code on 2026-11-30, not seen in a match):
//   A) a corner peek starts while this bot has a throw running: the bot hops round a corner with no gun up;
//   B) a throw starts while the bot is in a peek's jump: the gun goes down in the air.
// The counters always run. The guard (dvar bots_peek_throw_guard, default 0) runs only when it is on: with it off,
// nothing here may refuse, hold or clear anything.
#include <cstdint>

namespace botpxt {

// Engine weapon states that mean a throw is under way (0x42dc10 and its state machine): 16 gun away, 17 pin pull,
// 18 hold or cook, 19 release, 20 detonator. 21 (gun coming back up) is NOT counted as busy: it is printed in the
// rows instead. Mines placed by the scripts use the same states without a native track.
constexpr std::uint32_t kWsThrowFirst = 16u;
constexpr std::uint32_t kWsThrowLast = 20u;

// Longest a throw request may be held for a peek. A peek's own hard limit is 1,000 ms
// (botcorridor::kImpromptuAirFailsafeMs), so a request older than this was not released by its peek ending.
constexpr std::int32_t kHeldThrowMaxMs = 1200;

struct Counters {
    // Always counted, guard on or off. launched = the jump key was sent. jumped = the bot was seen off the ground
    // afterwards. They differ when a takeoff is blocked, so results use jumped, with launched beside it.
    std::uint64_t peek_launched = 0u;
    std::uint64_t peek_dropped = 0u;         // armed but not launched. By reading this cannot happen: if not 0, find out why
    std::uint64_t peek_jumped = 0u;
    std::uint64_t peek_in_throw_jumped = 0u; // A, as a jump: started during a native throw, then left the ground
    std::uint64_t peek_in_throw = 0u;        // A, launched only: peek started while this bot had a native throw running
    std::uint64_t peek_in_ws = 0u;           // peek started in weapon state 16..20 with no native throw (a mine)
    std::uint64_t throw_in_peek = 0u;        // B: native throw started while in a peek's jump
    // Only the guard moves these.
    std::uint64_t blocked_peek = 0u;         // peek checks refused (one per 50 ms step, before the peek's own tests)
    std::uint64_t blocked_peek_throws = 0u;  // native throws during which at least one check was refused
    std::uint64_t blocked_throw = 0u;        // throw requests put on hold
    std::uint64_t held_used = 0u;            // held requests handed on to the solver after the peek
    std::uint64_t held_expired = 0u;         // held requests dropped for age
    std::uint64_t held_cleared = 0u;         // held requests dropped by death, spawn, round, reset, or guard off
};

// Every held request ends in exactly one of used, expired, cleared, or still held.
inline bool held_balances(const Counters& c, std::uint64_t still_held) noexcept {
    return c.blocked_throw == c.held_used + c.held_expired + c.held_cleared + still_held;
}

inline bool ws_in_throw(std::uint32_t weapon_state) noexcept {
#ifdef PXT_MUTANT_STATE21_BUSY
    return weapon_state >= kWsThrowFirst && weapon_state <= 21u;
#else
    return weapon_state >= kWsThrowFirst && weapon_state <= kWsThrowLast;
#endif
}

// One peek, from its launch to its end. Only the counters and rows read it.
struct PeekTrack {
    bool launched = false;
    bool in_throw = false;     // a native throw was running at the launch; it may end before the bot is in the air
    bool left_ground = false;
};

// Call once for each armed peek, after the corridor's step. launched = the corridor sent its jump key. That is not a
// jump yet: a blocked takeoff ends after 3 steps on the ground. Starts the peek's track afresh. Counts only.
inline void note_peek_start(bool launched, bool throw_active, std::uint32_t weapon_state,
                            PeekTrack& t, Counters& c) noexcept {
    t = PeekTrack{};
    t.launched = launched;
    t.in_throw = launched && throw_active;
#ifndef PXT_MUTANT_COUNT_DROPPED_PEEK
    if (!launched) {
        ++c.peek_dropped;
        return;
    }
#else
    (void)launched;
#endif
    ++c.peek_launched;
    if (throw_active) {
        ++c.peek_in_throw;
    } else if (ws_in_throw(weapon_state)) {
        ++c.peek_in_ws;
    }
#ifdef PXT_MUTANT_LAUNCHED_IS_JUMPED
    t.left_ground = true;
    ++c.peek_jumped;
    if (t.in_throw) ++c.peek_in_throw_jumped;
#endif
}

// Call on each later 50 ms step while the peek's jump track is active, before its end row. Returns true the first
// time the bot is off the ground. That is one jump, counted there, so a death later in the jump does not lose it.
inline bool note_peek_step(bool on_ground, PeekTrack& t, Counters& c) noexcept {
    if (!t.launched || on_ground || t.left_ground) return false;
    t.left_ground = true;
    ++c.peek_jumped;
#ifndef PXT_MUTANT_THROW_FLAG_NOT_KEPT
    if (t.in_throw) ++c.peek_in_throw_jumped;
#endif
    return true;
}

// Call once when a native throw has really been started. Counts only.
inline void note_throw_start(bool in_peek, Counters& c) noexcept {
    if (in_peek) ++c.throw_in_peek;
}

// Before the peek's own tests. True = the guard refuses this check. io_throw_counted belongs to the running native
// throw and is reset when a new one starts; a mine (no native throw) counts checks only.
inline bool refuse_peek(bool guard_on, bool throw_active, std::uint32_t weapon_state,
                        bool& io_throw_counted, Counters& c) noexcept {
#ifndef PXT_MUTANT_PEEK_GUARD_ALWAYS_ON
    if (!guard_on) return false;
#else
    (void)guard_on;
#endif
#ifdef PXT_MUTANT_NEVER_REFUSE_PEEK
    (void)throw_active;
    (void)weapon_state;
    (void)io_throw_counted;
    (void)c;
    return false;
#else
    if (!throw_active && !ws_in_throw(weapon_state)) return false;
    ++c.blocked_peek;
    if (throw_active && !io_throw_counted) {
        io_throw_counted = true;
        ++c.blocked_peek_throws;
    }
    return true;
#endif
}

template <class Act>
struct HeldThrow {
    bool active = false;
    std::int32_t t0_ms = 0;
    Act act{};
};

// Drop a held request and count it. Does nothing when nothing is held, which is always so while the guard is off.
template <class Act>
inline void clear_held(HeldThrow<Act>& held, Counters& c) noexcept {
    if (!held.active) return;
    held = HeldThrow<Act>{};
#ifndef PXT_MUTANT_CLEAR_NOT_COUNTED
    ++c.held_cleared;
#else
    (void)c;
#endif
}

// Take the bot's next throw request. consume(Act*) is the existing call that takes AND clears the Brain's request.
// Guard off: exactly consume(out), whatever in_peek says.
// Guard on: during a peek the request is taken and kept here; after the peek it is handed on once. The Brain's own
// slot is free meanwhile, so a newer request waits there and cannot overwrite the held one.
template <class Act, class Consume>
inline bool take_throw(bool guard_on, bool in_peek, std::int32_t now_ms,
                       HeldThrow<Act>& held, Counters& c, Consume&& consume, Act* out) {
#ifndef PXT_MUTANT_THROW_GUARD_ALWAYS_ON
    if (!guard_on) return consume(out);
#else
    (void)guard_on;
#endif
    if (held.active) {
#ifndef PXT_MUTANT_NO_EXPIRY
        if (now_ms - held.t0_ms >= kHeldThrowMaxMs) {
            held = HeldThrow<Act>{};
            ++c.held_expired;
        } else
#endif
        if (in_peek) {
            return false;
        } else {
            *out = held.act;
            held = HeldThrow<Act>{};
            ++c.held_used;
            return true;
        }
    }
    if (!consume(out)) return false;
#ifdef PXT_MUTANT_NEVER_HOLD
    (void)in_peek;
    return true;
#else
    if (!in_peek) return true;
    held.active = true;
    held.t0_ms = now_ms;
    held.act = *out;
    *out = Act{};
    ++c.blocked_throw;
    return false;
#endif
}

}  // namespace botpxt
