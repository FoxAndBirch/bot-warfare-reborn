#pragma once
// Holding crouch at a standstill (bots_arrival_crouch, default 0).
//
// botnav.dll (50 ms) writes until_ms() into BotBodySlot::hold_crouch_until_ms on every body step: a time limit while
// its rule (botnav_arrival_crouch.hpp) wants a crouch, 0 otherwise. bottickfix.dll (3 ms) runs apply() on every piece
// while the bot's FastMove slot is off. No ABI change: the field was unused padding, so a bottickfix.dll from before
// this ignores it.
//
// A HOLD ENDS BY ITSELF. It lasts at most kHoldMs after the last body step that asked for it, so a bot whose body step
// stops (for example when the native body is turned off) can't stay crouched. A limit more than kMaxHoldMs ahead is
// not one of ours and is ignored.
//
// It only adds the crouch button. The stick, the view and the other buttons stay as they are.
//
// Pure logic, no engine calls: hold_crouch_selftest.py runs it offline.
#include <cstdint>

namespace holdcrouch {

constexpr std::uint32_t kBtnProne = 0x100u;
constexpr std::uint32_t kBtnCrouch = 0x200u;
constexpr std::uint32_t kBtnJump = 0x400u;
constexpr std::uint32_t kProneFlag = 0x80000000u;  // bit 31: standstill prone (0 = crouch, 1 = prone; zero ABI change)
constexpr std::uint32_t kTimeMask = 0x7FFFFFFFu;

constexpr std::int32_t kHoldMs = 120;      // two 50 ms frames and a bit: one missed body step doesn't drop the hold
constexpr std::int32_t kMaxHoldMs = 250;

// What botnav.dll writes: the level time until which crouch or prone (bit 31) is held, or 0 for none.
constexpr std::uint32_t until_ms(bool hold_crouch, bool hold_prone, std::int32_t now_ms) noexcept {
    if ((!hold_crouch && !hold_prone) || now_ms <= 0) return 0u;
    const std::uint32_t t = static_cast<std::uint32_t>(now_ms + kHoldMs) & kTimeMask;
    return hold_prone ? (t | kProneFlag) : t;
}

constexpr std::uint32_t until_ms(bool hold, std::int32_t now_ms) noexcept {
    return until_ms(hold, false, now_ms);
}

// Is this limit ours, and not over yet? (Strips bit 31 prone flag before checking time window.)
constexpr bool live(std::uint32_t until, std::int32_t level_ms) noexcept {
    const std::uint32_t raw_t = until & kTimeMask;
    if (raw_t == 0u) return false;
    const auto left = static_cast<std::int32_t>(raw_t - (static_cast<std::uint32_t>(level_ms) & kTimeMask));
#ifdef HOLD_MUTANT_NEVER_ENDS
    return left <= kMaxHoldMs;
#endif
#ifdef HOLD_MUTANT_TAKES_ANY_LIMIT
    return left > 0;
#else
    return left > 0 && left <= kMaxHoldMs;
#endif
}

// The buttons for one piece. can_hold: FastMove is off, and the bot is not dead, in a remote, mantling or on a ladder.
constexpr std::uint32_t apply(std::uint32_t buttons, std::uint32_t until, std::int32_t level_ms, bool can_hold) noexcept {
    if (!live(until, level_ms)) return buttons;
#ifndef HOLD_MUTANT_IGNORES_CAN_HOLD
    if (!can_hold) return buttons;
#else
    (void)can_hold;
#endif
#ifndef HOLD_MUTANT_CROUCHES_IN_A_JUMP
    if ((buttons & kBtnJump) != 0u) return buttons;     // a script is jumping
#endif
#ifndef HOLD_MUTANT_PRONE_IGNORED
    if ((until & kProneFlag) != 0u) {
#ifdef HOLD_MUTANT_DROPS_OTHER_BUTTONS
        return kBtnProne;
#elif defined(HOLD_MUTANT_PRONE_KEEPS_CROUCH)
        return buttons | kBtnProne;
#else
        return (buttons & ~kBtnCrouch) | kBtnProne;
#endif
    }
#endif
#ifndef HOLD_MUTANT_CROUCHES_IN_PRONE
    if ((buttons & kBtnProne) != 0u) return buttons;    // or has gone prone
#endif
#ifdef HOLD_MUTANT_DROPS_OTHER_BUTTONS
    return kBtnCrouch;
#else
    return buttons | kBtnCrouch;
#endif
}

}  // namespace holdcrouch
