#pragma once
#include "hal/game_traits.hpp"
// Limit on the bots' flashes and stuns.
//
// Pure logic, no engine calls, so flash_limit_selftest.py can run it offline. Only botnav_body_glue.inl includes
// it; bottickfix.dll does not, so its bytes do not change.
//
// Two rules, for flashes and stuns thrown by bots only (smoke, EMP and lethal grenades are never limited, and a
// player's throws are never held and start no clock):
//   zone: at least 12 s between two in the same zone, whichever team throws them;
//   team: at least 4 s between two from the same team (from the same bot in free-for-all).
// A throw's zone is that of the point where it goes off, or else of its target point (pick_zone).
// A start reserves its zone and team. While it is open, no other start may use either. A release starts both
// clocks. A start needs the full wait since the last release, so two releases can never be too close and no check
// is needed at the release itself. A refused request is dropped, never held.
#include <cstdint>

namespace botflash {

#ifdef FL_MUTANT_ZONE_GAP_SHORT
constexpr std::int32_t kZoneGapMs = 11900;
#else
constexpr std::int32_t kZoneGapMs = 12000;
#endif
#ifdef FL_MUTANT_TEAM_GAP_SHORT
constexpr std::int32_t kTeamGapMs = 3900;
#else
constexpr std::int32_t kTeamGapMs = 4000;
#endif

// A throw is over within about 2 s. A reservation this old lost its end, so it counts as released at this age.
constexpr std::int32_t kReserveMaxMs = 5000;

constexpr int kSlots = botnav::hal::GameTraits::kMaxClients;               // the glue checks this against botbody::kBotBodyMaxSlots
constexpr std::uint8_t kNoZone = 0xFFu;  // the glue checks this against botnav::belief::kNoZone
constexpr int kZones = 256;              // every uint8 value. kNoZone is one shared zone like any other
constexpr int kTeamKeys = 8 + kSlots;    // 0..7 = team number, 8.. = one per bot (free-for-all)
constexpr std::int32_t kNever = -1000000;

// botoffhand::OffhandKind (the glue checks these too).
constexpr std::uint8_t kKindStun = 3u;
constexpr std::uint8_t kKindFlash = 4u;

inline bool is_limited_kind(std::uint8_t kind) noexcept {
#ifdef FL_MUTANT_LIMIT_ALL_KINDS
    (void)kind;
    return true;
#else
    return kind == kKindStun || kind == kKindFlash;
#endif
}

inline int team_key(bool teambased, int team, int slot) noexcept {
#ifndef FL_MUTANT_FFA_SHARES_ONE_KEY
    if (!teambased) return 8 + ((slot >= 0 && slot < kSlots) ? slot : 0);
#else
    (void)slot;
    if (!teambased) return 8;
#endif
    return (team >= 0 && team < 8) ? team : 0;
}

// Which zone a throw uses, and where it came from: 0 = the point where it goes off, 1 = its target point,
// 2 = neither has one, so kNoZone. A flash goes off in the air, where the lookup often finds no zone. On Dome
// that put 7 of 13 released throws in the one shared zone, where they blocked each other.
struct ZonePick {
    std::uint8_t zone = kNoZone;
    std::uint8_t src = 2u;
};
inline ZonePick pick_zone(std::uint8_t burst_zone, std::uint8_t target_zone) noexcept {
#ifdef FL_MUTANT_TARGET_FIRST
    if (target_zone != kNoZone) return ZonePick{target_zone, 1u};
#endif
    if (burst_zone != kNoZone) return ZonePick{burst_zone, 0u};
#ifndef FL_MUTANT_NO_TARGET_FALLBACK
    if (target_zone != kNoZone) return ZonePick{target_zone, 1u};
#else
    (void)target_zone;
#endif
    return ZonePick{};
}

struct Counters {
    // started = released + cancelled + superseded + cleared + open (see balances()).
    std::uint64_t started = 0u;
    std::uint64_t released = 0u;       // clocks started, also by a death, a disconnect or any other unclear end
    std::uint64_t cancelled = 0u;      // never thrown: the place was given back, no clock started
    std::uint64_t superseded = 0u;     // the same bot started again before this end arrived: counts as a release
    std::uint64_t cleared = 0u;        // still open at a new round
    std::uint64_t expired = 0u;        // open for kReserveMaxMs. Extra count: it still ends as one of the above
    // One refused request can break both rules, so zone + team can be more than the total.
    std::uint64_t refused = 0u;        // limit on: requests dropped
    std::uint64_t refused_zone = 0u;
    std::uint64_t refused_team = 0u;
    std::uint64_t would = 0u;          // limit off: requests it would have dropped
    std::uint64_t would_zone = 0u;
    std::uint64_t would_team = 0u;
};

struct Reservation {
    bool active = false;
    bool expired = false;              // its clocks have started; it no longer blocks anyone
    std::uint32_t token = 0u;
    std::uint8_t zone_slot = 0u;
    int key = 0;
    std::int32_t t0_ms = 0;
};

struct State {
    std::int32_t zone_last[kZones];
    std::int32_t team_last[kTeamKeys];
    Reservation res[kSlots];
    std::uint32_t next_token = 1u;
    Counters c{};
    State() noexcept { clear_clocks(); }
    void clear_clocks() noexcept {
        for (int i = 0; i < kZones; ++i) zone_last[i] = kNever;
        for (int i = 0; i < kTeamKeys; ++i) team_last[i] = kNever;
    }
};

struct Decision {
    bool allow = false;
    bool zone_blocked = false;
    bool team_blocked = false;
    std::uint32_t token = 0u;          // set only when allowed; the throw's track keeps it for its end
};

// Which zone clock a throw uses: its zone, for every team.
inline std::uint8_t zone_slot(std::uint8_t zone, int key) noexcept {
#ifdef FL_MUTANT_ZONE_PER_TEAM
    return static_cast<std::uint8_t>(zone ^ static_cast<std::uint8_t>(key * 37));
#else
    (void)key;
    return zone;
#endif
}

inline void start_clocks(State& s, const Reservation& r, std::int32_t at_ms) noexcept {
    if (at_ms > s.zone_last[r.zone_slot]) s.zone_last[r.zone_slot] = at_ms;
    if (at_ms > s.team_last[r.key]) s.team_last[r.key] = at_ms;
}

inline void expire_old(State& s, std::int32_t now_ms) noexcept {
#ifndef FL_MUTANT_NO_EXPIRY
    for (Reservation& r : s.res) {
        if (!r.active || r.expired || now_ms - r.t0_ms < kReserveMaxMs) continue;
        start_clocks(s, r, r.t0_ms + kReserveMaxMs);
        r.expired = true;
        ++s.c.expired;
    }
#else
    (void)s;
    (void)now_ms;
#endif
}

// Call once for each solved flash or stun, before the throw starts. allow = start it now, and keep the token for
// end(). Not allowed = drop the request. With the limit off, everything is allowed and only would* counts; the
// reservations and clocks still run, so those counts match what the limit would see.
inline Decision try_start(State& s, bool on, int slot, std::uint8_t zone, int key, std::int32_t now_ms) noexcept {
    Decision d{};
    if (slot < 0 || slot >= kSlots || key < 0 || key >= kTeamKeys) return d;
    expire_old(s, now_ms);
    Reservation& own = s.res[slot];
    if (own.active) {
        // Its end has not arrived yet (it can come later in this same step). end() will not match its token.
        start_clocks(s, own, now_ms);
        own = Reservation{};
        ++s.c.superseded;
    }
    const std::uint8_t zs = zone_slot(zone, key);
    bool zone_limited = true;
#ifdef FL_MUTANT_UNKNOWN_ZONE_FREE
    zone_limited = (zone != 0xFFu);
#endif
    d.zone_blocked = zone_limited && (now_ms - s.zone_last[zs]) < kZoneGapMs;
    d.team_blocked = (now_ms - s.team_last[key]) < kTeamGapMs;
#ifndef FL_MUTANT_NO_RESERVATION
    for (const Reservation& r : s.res) {
        if (!r.active || r.expired) continue;
        if (zone_limited && r.zone_slot == zs) d.zone_blocked = true;
        if (r.key == key) d.team_blocked = true;
    }
#endif
    if (d.zone_blocked || d.team_blocked) {
#ifdef FL_MUTANT_OFF_REFUSES
        on = true;
#endif
        if (on) {
            ++s.c.refused;
            if (d.zone_blocked) ++s.c.refused_zone;
            if (d.team_blocked) ++s.c.refused_team;
            return d;
        }
        ++s.c.would;
        if (d.zone_blocked) ++s.c.would_zone;
        if (d.team_blocked) ++s.c.would_team;
    }
    own.active = true;
    own.expired = false;
    own.token = s.next_token;
    own.zone_slot = zs;
    own.key = key;
    own.t0_ms = now_ms;
    if (++s.next_token == 0u) s.next_token = 1u;
    ++s.c.started;
    d.allow = true;
    d.token = own.token;
    return d;
}

// Does an ended throw give its place back? kept = the glue's end row says the grenade was not thrown (a cancel, or
// a start that never left the gun). saw_fire = the throw reached weapon state 19. From there the grenade always
// leaves the hand, even if a cancel was asked for, and the glue can still call that end "kept".
inline bool gives_back(bool kept, bool saw_fire) noexcept {
#if defined(FL_MUTANT_CANCEL_IS_A_RELEASE)
    (void)kept;
    (void)saw_fire;
    return false;
#elif defined(FL_MUTANT_CANCEL_AFTER_FIRE_GIVES_BACK)
    (void)saw_fire;
    return kept;
#else
    return kept && !saw_fire;
#endif
}

// Call for each end of a throw that has a token. Returns true if it ended this bot's open reservation. An end whose
// token does not match belongs to an older throw that has already been counted, and changes nothing.
inline bool end(State& s, int slot, std::uint32_t token, bool give_back, std::int32_t now_ms) noexcept {
    if (slot < 0 || slot >= kSlots || token == 0u) return false;
    Reservation& r = s.res[slot];
    if (!r.active) return false;
#ifndef FL_MUTANT_IGNORE_TOKEN
    if (r.token != token) return false;
#endif
    if (give_back) {
        ++s.c.cancelled;
    } else {
        start_clocks(s, r, now_ms);
        ++s.c.released;
    }
    r = Reservation{};
    return true;
}

// New round: no open reservation and no running clock is carried over. The counters stay.
inline void new_round(State& s) noexcept {
    for (Reservation& r : s.res) {
        if (r.active) ++s.c.cleared;
        r = Reservation{};
    }
#ifndef FL_MUTANT_ROUND_KEEPS_CLOCKS
    s.clear_clocks();
#endif
}

inline std::uint64_t open_count(const State& s) noexcept {
    std::uint64_t n = 0u;
    for (const Reservation& r : s.res) {
        if (r.active) ++n;
    }
    return n;
}

// Every start ends in exactly one way, or is still open.
inline bool balances(const State& s) noexcept {
    return s.c.started == s.c.released + s.c.cancelled + s.c.superseded + s.c.cleared + open_count(s);
}

}  // namespace botflash
