// botnav_block_mask.hpp -- which stalled bots may count as being in a bot's way (
// format specification). bots_block_known, off by default.
//
// The mover looks for a stalled bot just ahead: it walks around it, or asks for a new route early. Without this, it uses
// every bot's real place, also that of an enemy behind a wall. So with the switch on, only these count:
//   - in team modes, living teammates (the game shows them to players too)
//   - in every mode, living players that this bot's own eyes see now. Remembered, guessed and heard ones don't count
// In free-for-all, there are no teammates. People never count, as before: the mover only knows bots.
//
// Pure logic. With the switch off, it's everybody, as before.
#pragma once

#include "hal/game_traits.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace botblock {

constexpr int kMaxPlayers = botnav::hal::GameTraits::kMaxClients;
constexpr std::uint64_t kEverybody = ~0ull;
constexpr std::int32_t kMaxAgeMs = 250;  // an older answer from the eyes doesn't count. The same limit as for targets

struct Player {
    bool alive = false;
    int team = 0;  // 1 axis, 2 allies, anything else: none
};
using Players = std::array<Player, kMaxPlayers>;

// One contact from this bot's own eyes.
struct Contact {
    int ent = -1;
    bool visible = false;      // it sees the player now
    bool orient_only = false;  // only where to look, not a real sighting
};

struct In {
    int self = -1;
    bool teambased = false;
    const Contact* contacts = nullptr;
    std::size_t contact_n = 0u;
    std::int32_t now_ms = 0;
    std::int32_t eyes_ms = -1;  // when the eyes gave these contacts, -1 if they haven't
};

// One bit for each player number.
inline std::uint64_t mask(bool on, const In& in, const Players& players) noexcept {
#ifndef BLOCK_MUTANT_OFF_IS_NOBODY
    if (!on) return kEverybody;
#else
    if (!on) return 0ull;
#endif
    std::uint64_t out = 0ull;
    if (in.self < 0 || in.self >= kMaxPlayers) return out;
    const int team = players[static_cast<std::size_t>(in.self)].team;
#ifdef BLOCK_MUTANT_FREE_FOR_ALL_HAS_TEAMMATES
    const bool has_mates = team == 1 || team == 2;
#else
    const bool has_mates = in.teambased && (team == 1 || team == 2);
#endif
    for (int e = 0; has_mates && e < kMaxPlayers; ++e) {
        const Player& p = players[static_cast<std::size_t>(e)];
#ifdef BLOCK_MUTANT_COUNTS_EVERY_ENEMY
        if (e != in.self && p.alive) out |= 1ull << e;
#elif defined(BLOCK_MUTANT_COUNTS_THE_DEAD)
        if (e != in.self && p.team == team) out |= 1ull << e;
#else
        if (e != in.self && p.alive && p.team == team) out |= 1ull << e;
#endif
    }
    const std::int32_t age = in.now_ms - in.eyes_ms;
#ifdef BLOCK_MUTANT_OLD_SIGHTINGS_COUNT
    const bool fresh = in.eyes_ms >= 0;
#else
    const bool fresh = in.eyes_ms >= 0 && age >= 0 && age <= kMaxAgeMs;
#endif
    (void)age;
    for (std::size_t k = 0; fresh && in.contacts && k < in.contact_n; ++k) {
        const Contact& c = in.contacts[k];
        if (c.ent < 0 || c.ent >= kMaxPlayers || c.ent == in.self) continue;
#ifdef BLOCK_MUTANT_A_HINT_IS_A_SIGHTING
        if (!c.visible) continue;
#else
        if (!c.visible || c.orient_only) continue;
#endif
        if (players[static_cast<std::size_t>(c.ent)].alive) out |= 1ull << c.ent;
    }
    return out;
}

}  // namespace botblock
