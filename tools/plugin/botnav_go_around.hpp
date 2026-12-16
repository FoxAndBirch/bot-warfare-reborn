#pragma once
#include "hal/game_traits.hpp"
// A bot that can't get on because a player stands in its way walks to a real point beside them, then past them
// and (d)). The rules are section 2.1 (c) and (d) of
// docs/reviews/goals-and-movement-design-.md in version 4, which gameplay approved (aa99): version
// 3's, with the 1.1 units below.
//
// Pure logic, no engine calls, so go_around_selftest.py can run it offline. NOT CONNECTED TO ANYTHING YET: the mover's
// and the glue's changes come later, in their own commits.
//
// WHO IT KNOWS ABOUT: living teammates, people too, and enemies that its own eyes see in this step. In free-for-all,
// only the enemies. An enemy's place and speed only come from the bot's own eyes (Player below).
// IN THE WAY: a known player slower than 20 units/s, whatever the reason, ahead of it (today's angle), within 56 units,
// and at most 40 units higher or lower. If there are several, it's the nearest one.
// IT STARTS after the mover has ordered a ground walk for 0.5 s while the bot moved slower than 20 units/s, if somebody
// is in the way. It doesn't start if anything in Busy applies. No goal number is an input, so new goals don't restart
// the timer.
// THE WAY: a line goes through the player's centre, in the bot's walking direction. Point 1 is 40 units to the side of
// it, level with the bot. Point 2 is on the same side, 40 units past the player. Then comes the way back: to the next
// route point, or to the one after it if the next one is less than 40 units past the player. Without one, it's the goal.
// If the bot reaches its goal on the way, the way ends there. Both points are worked out once and don't move.
//   Every part keeps 32 units from every known player. Only on the part to point 1, the player it goes round may be
//   closer, if the bot never gets more than 1.1 units closer to them than at its start. From 30 units away, where bodies
//   touch, it can cross the line from up to 8 units to one side of it. NOT SHOWN: whether the game lets touching bodies
//   slide past each other like this. So the tries that cross the line are counted, and how they end.
//   Every part follows fight legs' floor rule: floor every 8 units and for 16 units past its end, at most 8 units up
//   or down between points, areas the same or joined both ways, and only where a standing bot fits (floor_at).
// WHICH SIDE: its own right first if the player is nearly straight ahead (within 8 units), else the shorter side first.
// Then the other one. If neither fits, the mover does what it does today.
// TWO BOTS THAT FACE EACH OTHER (same team, each in the other's way): the lower player number goes first, if a side fits
// for it. The other stands still for up to 1 s, then goes round if it's still blocked. If no side fits for the first, the
// other tries at once. The wait pauses its stuck clock, but only once until it has walked normally for 2 s. Each bot
// only reads what the other one said in an earlier game step, so it doesn't matter which one moves first in a step.
// IT ENDS at point 2 (or where the bot arrives), after 1.5 times the expected time, if somebody is within 32 units of
// the rest of its way, if a fight starts, or if the goal moves to another place. The other player starting to
// move doesn't end it, but being no longer in the way does (gone() below). After a try that didn't get past, it waits
// 2 s before another one for the same player. After one that did, there's no wait.
//
// The switch is bots_go_around, off by default. It needs bots_block_known. Off: no decision, no floor check, no count.
//
// MY READINGS, where the design's words leave something open (implementation notes):
//   1. The 0.5 s needs the walk order and the low speed together ("almost still for 0.5 s" in its limits).
//   2. A player more than 72 units higher or lower than a part isn't near it (fight legs' kMateZ).
//   3. The 16 units of floor past the end apply to every part, so also past the route point. At a corner, that can
//      refuse a way that would work.
//   4. The goal has moved if its place changed by more than 24 units, as for a new goal number today.
//   5. If neither side fits, it looks again after 0.3 s (as in fight legs), because each look costs floor checks.
//   6. A teammate who isn't on the list any more is dead or has left, so it ends. An enemy may only be out of sight,
//      so it goes on, with the same points.
//   7. "In the other's way" needs the other bot to be walking, or waiting here, and not busy. Otherwise, it
//      wouldn't go first anyway.
//   8. Braking and a put-off request only stop it from starting. Braking during a go-around means that the bot has
//      arrived. Anything else in Busy ends it.
//   9. On the part to point 1, the player it goes round only counts as having moved after 8 units. Then the same rule
//      applies to their new place. Otherwise, small pushes would end it.
//  10. Walking normally means that a ground walk is ordered, the bot isn't slow or busy, and it isn't going round anybody.
//
// WIRING (integration notes). Call step once per body step and bot, with the mover's order from its last step.
//   players      every player but the bot itself. For a teammate: mate_at and mate_ups, the real ones. For an enemy:
//                seen, seen_at and seen_ups, only from this bot's own eyes in this step. Never an enemy's real place
//   next, after  the mover's next route point and the one after it. Without `after`, `next` is the route's last point
//   walk_ups     how fast it can walk now, gun included. It's only used for the time limit
//   floor_at(p)  and joined(a, b): exactly as for fight legs, so also only where a standing bot fits
// The answer: kWalk: the fast mover walks to `to`, without sprinting, and the corridor doesn't walk the bot. kHold: the
// legs stop. pause_clock: this step doesn't count for the stuck clock. gave_back (one step): the bot may be off its
// route, so its next off-route replan doesn't count (CorridorIn.replan_free).
// With the switch on, today's sidestep is off, and so is the 0.75 s replan on a plain walk (not the one before a link).
// Spacing doesn't change the pace or speed while the answer isn't kNone. Nothing else may use this list of players.
// Call clear(ent) at death, spawn and disconnect, and clear_all() at a new round or map.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "botnav_fight_legs.hpp"  // its floor rule's numbers and types, so that a change there counts here too

namespace botaround {

using botlegs::finite;
using botlegs::flat_dist;
using botlegs::Floor;
using botlegs::V3;

// Bots and people. The same size as botbody::kBotBodyMaxSlots; the glue has to assert it.
constexpr int kMaxPlayers = botnav::hal::GameTraits::kMaxClients;

// From the design (updated teammate-steering-and-jump-combat).
constexpr float kSlowUps = 65.0f;
constexpr float kStallFwdUps = 35.0f;          // forward progress along dir below this counts as stalled
constexpr float kAheadDot = 0.62f;             // today's angle (find_blocking_slot() in botnav_corridor.hpp)
constexpr float kNearU = 56.0f;
constexpr float kHeightU = 40.0f;
constexpr std::int32_t kStillMs = 200;
constexpr float kSideU = 40.0f;
constexpr float kTightSideU = 34.0f;           // narrower corridor fallback before returning no_fit
constexpr float kTightPastU = 8.0f;            // reduced leg 0/1 floor overshoot for tight fallback
constexpr float kPastU = 40.0f;
constexpr float kAngledFwdU = 16.0f;           // corner-clip fallback: shift p1 forward along dir when fwd=0 fails floor
constexpr float kClearU = 32.0f;
#if defined(GO_MUTANT_THE_DISTANCE_ALWAYS_GROWS)
constexpr float kCloserU = 0.01f;              // version 3's rule
#elif defined(GO_MUTANT_2_UNITS_CLOSER)
constexpr float kCloserU = 2.0f;
#else
constexpr float kCloserU = 1.1f;
#endif
constexpr float kStraightU = 8.0f;
constexpr std::int32_t kWaitMs = 450;
constexpr std::int32_t kWalkedMs = 2000;
constexpr std::int32_t kRetryMs = 2000;
constexpr float kTimeFactor = 1.5f;
constexpr float kGoneU = 96.0f;
constexpr std::int32_t kNoFitWindowMs = 1000;  // corridor 750 ms jam-net window after a no_fit

// Narrow 1-wide tunnel head-on / 3-bot pileup deterministic back-out (Stage B Z30 fix).
constexpr float kBackoffMinU = 48.0f;
constexpr float kBackoffMaxU = 112.0f;
constexpr std::int32_t kBackoffMaxMs = 1500;
constexpr std::int32_t kBackoffCooldownMs = 3000;
constexpr std::int32_t kBackoffYieldRetryMs = 1200;

// Proactive pre-contact teammate bend.
constexpr float kBendAheadMaxU = 96.0f;
constexpr float kBendHeightU = 36.0f;
constexpr float kBendLatMaxU = 32.0f;
constexpr float kBendFlatZMaxU = 16.0f;
constexpr float kBendSlowUps = 85.0f;
constexpr float kBendOncomingDot = -40.0f;
constexpr float kBendOncomingCenterLatU = 12.0f;
constexpr float kBendCenterLatU = 4.0f;
constexpr float kBendSideU = 36.0f;
constexpr float kBendPastU = 24.0f;
constexpr float kBendReleasePastU = -8.0f;
constexpr std::int32_t kBendMaxMs = 700;

// From the mover: when a bot has arrived.
constexpr float kArriveMinU = 4.0f;
constexpr float kArriveZ = 18.0f;

// Chosen here (see MY READINGS).
constexpr float kBodyU = 72.0f;
constexpr float kGoalMovedU = 24.0f;
constexpr std::int32_t kNoFitMs = 300;
constexpr float kMovedU = 8.0f;
constexpr float kRoundingU = 0.01f;
constexpr std::int32_t kFreshMs = 250;         // how old another bot's word may be, as for today's blocker check
constexpr std::int32_t kNever = (std::numeric_limits<std::int32_t>::min)();

// What it never starts in. All but kBrake and kPutOff also end it.
enum Busy : std::uint32_t {
    kFight     = 1u << 0,
    kFightLegs = 1u << 1,
    kLink      = 1u << 2,    // a link, ladder, mantle, stored jump or jump in the air
    kFrozen    = 1u << 3,
    kHeld      = 1u << 4,    // told to stand still, for example near a grenade
    kThrow     = 1u << 5,
    kPlant     = 1u << 6,
    kBrake     = 1u << 7,    // braking at its goal
    kPutOff    = 1u << 8,    // its route request was put off
};
constexpr std::uint32_t kBusyAll = (1u << 9) - 1u;
constexpr std::uint32_t kAnyFight = kFight | kFightLegs;
constexpr std::uint32_t kOtherEnds = kLink | kFrozen | kHeld | kThrow | kPlant;

// One player, as the glue passes them in. mate_at and mate_ups only count for a teammate. seen_at and seen_ups only
// count for an enemy that this bot's own eyes see in this step. There's no field for an enemy's real place.
struct Player {
    int ent = -1;
    int team = 0;
    bool alive = false;
    bool bot = false;                  // false: a person
    V3 mate_at{};
    float mate_ups = 0.0f;
    float mate_vx = 0.0f;
    float mate_vy = 0.0f;
    bool seen = false;
    V3 seen_at{};
    float seen_ups = 0.0f;
    float seen_vx = 0.0f;
    float seen_vy = 0.0f;
};

// What the body knows about the bot at this step.
struct In {
    std::int32_t now_ms = 0;
    bool alive = false;
    bool teambased = false;
    int team = 0;

    V3 origin{};
    float ups = 0.0f;                  // its own flat speed
    bool has_vel = false;              // true when vx/vy are supplied (forward progress stall check)
    float vx = 0.0f;
    float vy = 0.0f;
    bool walk_ordered = false;         // the mover's last order was a ground walk
    std::uint32_t busy = 0u;

    bool has_next = false;
    V3 next{};
    bool has_after = false;
    V3 after{};
    V3 goal{};
    float goal_radius = 0.0f;
    float walk_ups = 150.0f;

    const Player* players = nullptr;
    std::size_t player_n = 0u;
};

enum class Act : std::uint32_t { kNone = 0u, kWalk = 1u, kHold = 2u };

struct Out {
    Act act = Act::kNone;              // kNone: the mover has the legs. Otherwise, only this rule has them
    V3 to{};                           // kWalk only
    bool pause_clock = false;          // kHold only
    bool gave_back = false;            // the mover has the legs again, after this rule had walked the bot
    bool no_fit = false;               // true on the step when neither side fitted (even angled/tight)
    V3 no_fit_at{};                    // strictly from KnownList (never hidden enemies), valid when no_fit is true
    bool goal_occupied = false;        // true when blocker occupies a tight/unreachable goal spot
    int goal_occupied_ent = -1;
};

struct BendOut {
    bool active = false;
    V3 pt{};
    bool keep_route = false;
    int blocker_ent = -1;
    float side = 0.0f;
};

// Why a go-around ended. The first two got past.
enum class End : std::uint32_t {
    kDone = 0u, kNotInWay, kLate, kSomebodyCame, kFightBegan, kGotBusy, kGoalMoved, kCount
};
constexpr std::size_t kEnds = static_cast<std::size_t>(End::kCount);

constexpr bool got_past(End e) noexcept { return e == End::kDone || e == End::kNotInWay; }

struct Counters {
    // With the switch on only.
    std::uint64_t started = 0u;
    std::array<std::uint64_t, kEnds> ends{};
    std::uint64_t crossed = 0u;                // of the started ones, those that cross the line
    std::array<std::uint64_t, kEnds> crossed_ends{};
    std::uint64_t no_fit = 0u;                 // looks where neither side fitted
    std::uint64_t waits = 0u;
    std::uint64_t paused_waits = 0u;           // of those, with the stuck clock paused
    std::uint64_t floors = 0u;                 // floor checks
    std::uint64_t worst_floors = 0u;           // in one step
    std::uint64_t backoffs = 0u;               // 1-wide tunnel yield back-outs started
};

// A player that this bot may know about.
struct Known {
    int ent = -1;
    bool mate = false;
    bool bot = false;
    V3 at{};
    float ups = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
};

struct KnownList {
    std::array<Known, static_cast<std::size_t>(kMaxPlayers)> all{};
    std::size_t n = 0u;

    const Known* find(int ent) const noexcept {
        for (std::size_t k = 0u; k < n; ++k) {
            if (all[k].ent == ent) return &all[k];
        }
        return nullptr;
    }
};

constexpr bool valid(int ent) noexcept { return ent >= 0 && ent < kMaxPlayers; }

// (c): the only place that decides whom the bot knows about, and where they are.
inline KnownList know(int me, const In& in) noexcept {
    KnownList out{};
    for (std::size_t k = 0u; k < in.player_n && out.n < out.all.size(); ++k) {
        const Player& p = in.players[k];
        if (!valid(p.ent) || p.ent == me || !p.alive) continue;
#ifdef GO_MUTANT_IGNORES_PEOPLE
        if (!p.bot) continue;
#endif
#ifndef GO_MUTANT_TEAMMATES_IN_FREE_FOR_ALL
        const bool mate = in.teambased && in.team != 0 && p.team == in.team;
#else
        const bool mate = in.team != 0 && p.team == in.team;
#endif
        const float qvx = mate ? p.mate_vx : p.seen_vx;
        const float qvy = mate ? p.mate_vy : p.seen_vy;
        Known q{p.ent, mate, p.bot, mate ? p.mate_at : p.seen_at, mate ? p.mate_ups : p.seen_ups,
                std::isfinite(qvx) ? qvx : 0.0f, std::isfinite(qvy) ? qvy : 0.0f};
#ifndef GO_MUTANT_KNOWS_UNSEEN_ENEMIES
        if (!mate && !p.seen) continue;
#endif
#ifdef GO_MUTANT_USES_AN_ENEMYS_REAL_PLACE
        q.at = p.mate_at;
#endif
        if (!finite(q.at) || !std::isfinite(q.ups)) continue;
        out.all[out.n++] = q;
    }
    return out;
}

// A flat direction. ok is false without one.
struct Dir {
    float x = 0.0f;
    float y = 0.0f;
    bool ok = false;
};

// The bot's walking direction: from here to its next route point.
inline Dir walking_dir(const In& in) noexcept {
    if (!in.has_next || !finite(in.next)) return Dir{};
    const float d = flat_dist(in.next, in.origin);
    if (d < 1.0f) return Dir{};
    return Dir{(in.next.x - in.origin.x) / d, (in.next.y - in.origin.y) / d, true};
}

// Forward speed along dir when velocity is supplied, else flat scalar speed.
inline float forward_speed(const In& in, const Dir& dir) noexcept {
#ifndef GO_MUTANT_SLIDE_STALL_IGNORED
    if (in.has_vel && dir.ok && std::isfinite(in.vx) && std::isfinite(in.vy)) {
        return in.vx * dir.x + in.vy * dir.y;
    }
#else
    (void)dir;
#endif
    return in.ups;
}

// (c): the nearest known player in the way, or nullptr.
inline const Known* find_block(const In& in, const Dir& dir, const KnownList& known) noexcept {
    const Known* best = nullptr;
    float best_d = 0.0f;
    if (!dir.ok) return nullptr;
    for (std::size_t k = 0u; k < known.n; ++k) {
        const Known& q = known.all[k];
#ifndef GO_MUTANT_MOVING_PLAYERS_ARE_IN_THE_WAY
        if (q.ups >= kSlowUps) continue;
#endif
#if defined(GO_MUTANT_ONLY_16_UNITS_HIGH)
        if (std::fabs(q.at.z - in.origin.z) > 16.0f) continue;
#elif !defined(GO_MUTANT_ANY_FLOOR_IS_IN_THE_WAY)
        if (std::fabs(q.at.z - in.origin.z) > kHeightU) continue;
#endif
        const float dx = q.at.x - in.origin.x;
        const float dy = q.at.y - in.origin.y;
        const float d = std::sqrt(dx * dx + dy * dy);
#ifndef GO_MUTANT_ANY_DISTANCE
        if (d > kNearU) continue;
#endif
        if (d <= 0.5f) continue;               // no direction to them, as today
#ifndef GO_MUTANT_ANY_ANGLE
        if ((dx * dir.x + dy * dir.y) / d <= kAheadDot) continue;
#endif
        if (best == nullptr || d < best_d || (d == best_d && q.ent < best->ent)) {
            best = &q;
            best_d = d;
        }
    }
    return best;
}

// Is this player no longer in the way? q is nullptr if the bot doesn't know about them any more.
inline bool gone(const In& in, const Dir& dir, const Known* q, bool mate) noexcept {
    if (q == nullptr) return mate;
#ifdef GO_MUTANT_NOBODY_IS_EVER_GONE
    (void)in;
    (void)dir;
    return false;
#else
#ifdef GO_MUTANT_ENDS_WHEN_THEY_MOVE
    if (q->ups >= kSlowUps) return true;
#endif
    if (std::fabs(q->at.z - in.origin.z) > kHeightU) return true;
    if (flat_dist(q->at, in.origin) > kGoneU) return true;
    return dir.ok && (q->at.x - in.origin.x) * dir.x + (q->at.y - in.origin.y) * dir.y < 0.0f;
#endif
}

namespace detail {

constexpr std::array<std::int32_t, static_cast<std::size_t>(kMaxPlayers)> all_never() noexcept {
    std::array<std::int32_t, static_cast<std::size_t>(kMaxPlayers)> a{};
    for (std::int32_t& v : a) v = kNever;
    return a;
}

// The point of a-b that's nearest to p (flat).
inline V3 nearest_on(const V3& p, const V3& a, const V3& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1.0e-6f) return a;
    const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.0f, 1.0f);
    return V3{a.x + dx * t, a.y + dy * t, a.z + (b.z - a.z) * t};
}

inline float line_dist(const V3& p, const V3& a, const V3& b) noexcept { return flat_dist(p, nearest_on(p, a, b)); }

// The part to point 1 from a to b, and the player it goes round at p: it either stays at least 32 units from p, or it
// never gets more than 1.1 units closer than at a.
inline bool passes(const V3& p, const V3& a, const V3& b) noexcept {
    const float d = line_dist(p, a, b);
#ifdef GO_MUTANT_THE_DISTANCE_ALWAYS_GROWS
    return d >= flat_dist(p, a) - kCloserU;
#else
    return d >= kClearU - kRoundingU || d >= flat_dist(p, a) - kCloserU;
#endif
}

inline bool same_height(const V3& p, const V3& a, const V3& b) noexcept {
    return p.z <= (std::max)(a.z, b.z) + kBodyU && p.z >= (std::min)(a.z, b.z) - kBodyU;
}

inline bool arrived_at(const In& in, const V3& p) noexcept {
#ifndef GO_MUTANT_WALKS_PAST_THE_GOAL
    return finite(in.goal) && flat_dist(p, in.goal) <= (std::max)(in.goal_radius, kArriveMinU) &&
           std::fabs(p.z - in.goal.z) <= kArriveZ;
#else
    (void)in;
    (void)p;
    return false;
#endif
}

}  // namespace detail

// The way round: point 1, point 2 and the end of the way back. It has fewer points if the bot reaches its goal first.
struct Way {
    V3 from{};                         // where the bot was
    std::array<V3, 3> to{};
    std::size_t n = 0u;
};

// (d): the three points on one side, before any check. side is 1 for left and -1 for right.
// fwd shifts point 1 forward along d when perpendicular p1 clips a rear corner (0.0f is tried first).
inline std::array<V3, 3> way_points(const In& in, const Dir& d, const Known& block, float side,
                                    float fwd = 0.0f, float side_u = kSideU) noexcept {
#ifndef GO_MUTANT_ROUND_THE_ROUTE_POINT
    const V3 c = block.at;
#else
    const V3 c = in.next;
#endif
    const float nx = -d.y;             // left
    const float ny = d.x;
    const float lat = (in.origin.x - c.x) * nx + (in.origin.y - c.y) * ny;
    const float move = side * side_u - lat;
#ifndef GO_MUTANT_POINT_1_BESIDE_THE_PLAYER
    const V3 p1{in.origin.x + nx * move + d.x * fwd, in.origin.y + ny * move + d.y * fwd, in.origin.z};
#else
    const V3 p1{c.x + nx * side * side_u, c.y + ny * side * side_u, in.origin.z};  // version 2's fault
    (void)move;
    (void)fwd;
#endif
    const V3 p2{c.x + d.x * kPastU + nx * side * side_u, c.y + d.y * kPastU + ny * side * side_u, in.origin.z};
    V3 back = in.next;
#ifndef GO_MUTANT_ALWAYS_BACK_TO_THE_NEXT_POINT
    const float past = (in.next.x - block.at.x) * d.x + (in.next.y - block.at.y) * d.y;
    if (past < kPastU) back = in.has_after ? in.after : in.goal;
#endif
    return {p1, p2, back};
}

inline float way_length(const In& in, const std::array<V3, 3>& p) noexcept {
    return flat_dist(in.origin, p[0]) + flat_dist(p[0], p[1]) + flat_dist(p[1], p[2]);
}

class Table {
public:
    // Call once per body step and bot.
    template <class FloorFn, class JoinedFn>
    Out step(bool on, int ent, const In& in, FloorFn&& floor_at, JoinedFn&& joined, Counters& c) {
        if (!valid(ent)) return Out{};
#ifndef GO_MUTANT_SWITCH_IGNORED
        if (!on) return leave(ent);
#else
        (void)on;
#endif
        Slot& s = slots_[index(ent)];
        if (!in.alive || !finite(in.origin) || !finite(in.goal) || in.now_ms < s.last_ms) return leave(ent);
        s.last_ms = in.now_ms;

        const KnownList known = know(ent, in);
        const Dir dir = walking_dir(in);
        const Known* block = find_block(in, dir, known);
        if (block == nullptr || block->ent != s.no_fit_ent) s.no_fit_ent = -1;
        count_walking(s, in, dir);

        const std::uint64_t floors_before = c.floors;
        Out out{};
        switch (s.mode) {
            case Mode::kAround: out = go_on(s, in, dir, known, c); break;
            case Mode::kBackoff: out = backoff_on(s, in, dir, known); break;
            case Mode::kWait: out = wait_on(ent, s, in, dir, known, block, floor_at, joined, c); break;
            case Mode::kIdle: out = look(ent, s, in, dir, known, block, floor_at, joined, c); break;
        }
        if (s.mode != Mode::kIdle) {
            s.bend_ent = -1;
            s.bend_side = 0.0f;
            s.bend_start_ms = kNever;
        }
        c.worst_floors = (std::max)(c.worst_floors, c.floors - floors_before);
        say(ent, s, in, block);
        return out;
    }

    // True for kNoFitWindowMs after a no_fit so corridor's 750 ms jam-replan safety net can fire.
    bool in_no_fit(int ent, std::int32_t now_ms) const noexcept {
        if (!valid(ent)) return false;
        const Slot& s = slots_[index(ent)];
        if (s.last_no_fit_ms == kNever || now_ms < s.last_no_fit_ms) return false;
        return (now_ms - s.last_no_fit_ms) <= kNoFitWindowMs;
    }

    // Proactive pre-contact teammate bend (slow, busy, and oncoming teammates).
    // Reuses KnownList (teammates + own-eyes visible enemies only) and floor_at/joined.
    template <class FloorFn, class JoinedFn>
    BendOut proactive_bend(bool on, int ent, Act ga_act, const In& in, FloorFn&& floor_at, JoinedFn&& joined) {
        if (!valid(ent)) return BendOut{};
        Slot& s = slots_[index(ent)];
        auto clear_bend = [&]() noexcept {
            s.bend_ent = -1;
            s.bend_side = 0.0f;
            s.bend_start_ms = kNever;
            s.bend_pt = V3{};
        };
        if (!on || ga_act != Act::kNone || !in.alive || !finite(in.origin) || in.busy != 0u || !in.walk_ordered) {
            clear_bend();
            return BendOut{};
        }
        const Dir dir = walking_dir(in);
        if (!dir.ok || std::fabs(in.next.z - in.origin.z) > kBendFlatZMaxU) {
            clear_bend();
            return BendOut{};
        }
        const KnownList known = know(ent, in);
        const float nx = -dir.y;  // left
        const float ny = dir.x;

        auto segment_ok = [&](V3& cand, int blocker_ent) -> bool {
            if (!finite(cand)) return false;
            const Floor start_fl = floor_at(in.origin);
            if (!start_fl.ok) return false;
            V3 a = in.origin;
            a.z = start_fl.z;
            const float len = flat_dist(a, cand);
            if (len < kRoundingU) return false;
            const float dx = (cand.x - a.x) / len;
            const float dy = (cand.y - a.y) / len;
            Floor here = start_fl;
            float u = 0.0f;
            while (u < len) {
                u = (std::min)(u + botlegs::kFloorEveryU, len);
                const V3 p{a.x + dx * u, a.y + dy * u, here.z};
                const Floor nf = floor_at(p);
                if (!nf.ok) return false;
                if (std::fabs(nf.z - here.z) > botlegs::kRiseU) return false;
                if (nf.area != here.area && !joined(here.area, nf.area)) return false;
                here = nf;
            }
            cand.z = here.z;
            for (std::size_t k = 0u; k < known.n; ++k) {
                const Known& other = known.all[k];
                if (other.ent == blocker_ent) continue;
                if (!detail::same_height(other.at, a, cand)) continue;
                if (detail::line_dist(other.at, a, cand) < kClearU - kRoundingU) return false;
            }
            return true;
        };

        auto make_bend_target = [&](const Known& q, float side, V3& out_pt) -> bool {
            const float along = (q.at.x - in.origin.x) * dir.x + (q.at.y - in.origin.y) * dir.y;
            const float lat_me = (in.origin.x - q.at.x) * nx + (in.origin.y - q.at.y) * ny;
            const float lat_clear = lat_me * side;
            const V3 past_pt{q.at.x + nx * (side * kBendSideU) + dir.x * kBendPastU,
                             q.at.y + ny * (side * kBendSideU) + dir.y * kBendPastU, in.origin.z};
            if (lat_clear < 30.0f && along > 8.0f) {
                const float mid_fwd = (std::max)(8.0f, along * 0.5f);
                const float q_lat = (q.at.x - in.origin.x) * nx + (q.at.y - in.origin.y) * ny;
                V3 lead_pt{in.origin.x + dir.x * mid_fwd + nx * (q_lat + side * kBendSideU),
                           in.origin.y + dir.y * mid_fwd + ny * (q_lat + side * kBendSideU), in.origin.z};
                if (segment_ok(lead_pt, q.ent)) {
                    out_pt = lead_pt;
                    return true;
                }
            }
            V3 pt = past_pt;
            if (segment_ok(pt, q.ent)) {
                out_pt = pt;
                return true;
            }
            return false;
        };

        // 1. Check active latch first.
        if (s.bend_ent >= 0) {
            const Known* q = known.find(s.bend_ent);
            bool keep = false;
            if (q != nullptr && in.now_ms >= s.bend_start_ms && (in.now_ms - s.bend_start_ms) < kBendMaxMs) {
                const float along = (q->at.x - in.origin.x) * dir.x + (q->at.y - in.origin.y) * dir.y;
                const float dz = std::fabs(q->at.z - in.origin.z);
                const bool straight_clear = detail::line_dist(q->at, in.origin, in.next) >= kClearU;
#ifndef GO_MUTANT_BEND_RELEASES_EARLY
                const bool still_passing = (along >= kBendReleasePastU) && (along <= kBendAheadMaxU + 16.0f) &&
                                           (dz <= kBendHeightU) && !straight_clear;
#else
                const bool still_passing = (along >= 32.0f) && (along <= kBendAheadMaxU + 16.0f) &&
                                           (dz <= kBendHeightU) && !straight_clear;
#endif
                if (still_passing) {
                    V3 pt{};
                    if (make_bend_target(*q, s.bend_side, pt)) {
                        s.bend_pt = pt;
                        keep = true;
                        return BendOut{true, pt, true, s.bend_ent, s.bend_side};
                    }
                }
            }
            if (!keep) clear_bend();
        }

        // 2. Find nearest blocking candidate ahead in [0, 96 u], |dz| <= 36 u, |lat| < 32 u.
        const Known* best = nullptr;
        float best_along = 0.0f;
        float best_lat = 0.0f;
        bool best_oncoming = false;
        for (std::size_t k = 0u; k < known.n; ++k) {
            const Known& q = known.all[k];
            if (std::fabs(q.at.z - in.origin.z) > kBendHeightU) continue;
            const float dx = q.at.x - in.origin.x;
            const float dy = q.at.y - in.origin.y;
            const float along = dx * dir.x + dy * dir.y;
            if (along < 0.0f || along > kBendAheadMaxU) continue;
            const float lat_q = dx * nx + dy * ny;
            if (std::fabs(lat_q) >= kBendLatMaxU) continue;
            const float q_v_along = q.vx * dir.x + q.vy * dir.y;
#ifndef GO_MUTANT_BEND_IGNORES_ONCOMING
            const bool oncoming = q_v_along < kBendOncomingDot;
#else
            const bool oncoming = false;
            (void)q_v_along;
#endif
            if (!(q.ups < kBendSlowUps || oncoming)) continue;
            if (best == nullptr || along < best_along || (along == best_along && q.ent < best->ent)) {
                best = &q;
                best_along = along;
                best_lat = lat_q;
                best_oncoming = oncoming;
            }
        }
        if (best == nullptr) return BendOut{};

        // Side choice: oncoming head-on (|lat| <= 12 u) or centered (|lat| <= 4 u) -> always own right (-1).
        float first_side = -1.0f;
        if (!(best_oncoming && std::fabs(best_lat) <= kBendOncomingCenterLatU) &&
            std::fabs(best_lat) > kBendCenterLatU) {
            first_side = (best_lat > 0.0f) ? -1.0f : 1.0f;
        }
        V3 chosen_pt{};
        float chosen_side = first_side;
        bool ok = make_bend_target(*best, chosen_side, chosen_pt);
        if (!ok) {
            chosen_side = -first_side;
            ok = make_bend_target(*best, chosen_side, chosen_pt);
        }
        if (!ok) return BendOut{};
        s.bend_ent = best->ent;
        s.bend_side = chosen_side;
        s.bend_start_ms = in.now_ms;
        s.bend_pt = chosen_pt;
        return BendOut{true, chosen_pt, true, s.bend_ent, s.bend_side};
    }

    // A death, a spawn or a disconnect.
    void clear(int ent) noexcept {
        if (!valid(ent)) return;
        slots_[index(ent)] = Slot{};
        words_[index(ent)] = Words{};
    }

    // A new round or map.
    void clear_all() noexcept {
        slots_ = {};
        words_ = {};
    }

private:
    enum class Mode : std::uint32_t { kIdle = 0u, kWait, kAround, kBackoff };

    struct Slot {
        Mode mode = Mode::kIdle;
        std::int32_t last_ms = kNever;
        std::int32_t still_ms = kNever;        // since when it's ordered to walk and hardly moves
        std::int32_t walk_ms = kNever;         // since when it walks normally

        // Going round somebody (or backing out in a 1-wide tunnel)
        int ent = -1;
        bool mate = false;
        V3 ent_at{};                           // where they were at the start
        V3 goal{};
        Way way{};
        std::size_t leg = 0u;                  // which point it walks to
        bool crosses = false;                  // point 1 is on the other side of the line
        std::int32_t until_ms = 0;
        std::int32_t backoff_cd_ms = kNever;

        // Waiting for a bot that goes first
        int wait_ent = -1;
        std::int32_t wait_ms = 0;
        bool pausing = false;
        // Both until it has walked normally for 2 s:
        bool paused = false;                   // a wait has already paused its stuck clock
        int waited_ent = -1;                   // it has waited for this bot and goes next. A start ends that too

        int no_fit_ent = -1;                   // neither side fitted for this player...
        std::int32_t no_fit_ms = 0;            // ...so it looks again from here on
        std::int32_t last_no_fit_ms = kNever;  // timestamp of last no_fit (corridor jam safety net)
        std::array<std::int32_t, static_cast<std::size_t>(kMaxPlayers)> retry_ms = detail::all_never();  // per player

        // Proactive pre-contact teammate bend latch
        int bend_ent = -1;
        float bend_side = 0.0f;
        std::int32_t bend_start_ms = kNever;
        V3 bend_pt{};
#ifdef GO_MUTANT_A_NEW_GOAL_RESTARTS_IT
        V3 last_goal{};
#endif
    };

    // What a bot says about itself in one game step, for the other bot of a facing pair.
    struct Word {
        std::int32_t ms = kNever;
        int block = -1;                        // who's in its way (walking or waiting, not busy), or whom it goes round
        int no_fit = -1;                       // neither side fitted for this player
    };
    struct Words {
        Word now{};
        Word before{};
    };

    static constexpr std::size_t index(int ent) noexcept { return static_cast<std::size_t>(ent); }

    // Off, dead or a new match: forget everything. If it was going round somebody, the mover gets the legs back.
    Out leave(int ent) noexcept {
        Out out{};
        const Mode m = slots_[index(ent)].mode;
        out.gave_back = (m == Mode::kAround || m == Mode::kBackoff);
        clear(ent);
        return out;
    }

    void say(int ent, const Slot& s, const In& in, const Known* block) noexcept {
        Word w{};
        w.ms = in.now_ms;
        const bool walks = s.mode == Mode::kWait || (s.mode == Mode::kIdle && in.walk_ordered);
        if (walks && in.busy == 0u && block != nullptr) w.block = block->ent;
#ifndef GO_MUTANT_FORGETS_WHO_IT_GOES_ROUND
        // Also once it has started. Otherwise, the other bot could start before this one picks up speed.
        if (s.mode == Mode::kAround || s.mode == Mode::kBackoff) w.block = s.ent;
#endif
        w.no_fit = (s.mode == Mode::kBackoff) ? -1 : s.no_fit_ent;
        Words& all = words_[index(ent)];
        if (all.now.ms != w.ms) all.before = all.now;
        all.now = w;
    }

    // What this bot said in the last game step before now, or nullptr if it's too old.
    const Word* word_of(int ent, std::int32_t now_ms) const noexcept {
        const Words& all = words_[index(ent)];
#ifndef GO_MUTANT_THE_ORDER_MATTERS
        const Word& w = (all.now.ms < now_ms) ? all.now : all.before;
#else
        const Word& w = all.now;
#endif
        if (w.ms == kNever || w.ms > now_ms || now_ms - w.ms > kFreshMs) return nullptr;
        return &w;
    }

    static void count_walking(Slot& s, const In& in, const Dir& dir) noexcept {
        const bool normal =
            s.mode == Mode::kIdle && in.walk_ordered && in.busy == 0u && forward_speed(in, dir) >= kStallFwdUps;
        if (!normal) {
            s.walk_ms = kNever;
            return;
        }
        if (s.walk_ms == kNever) s.walk_ms = in.now_ms;
        if (in.now_ms - s.walk_ms >= kWalkedMs) {
            s.paused = false;
            s.waited_ent = -1;
        }
    }

    // Does this bot let the player in its way go first? Only another bot on its team that has this bot in its own way.
    bool lets_first(int ent, const Slot& s, const In& in, const Known& block) const noexcept {
        if (!block.mate || block.ent > ent || s.waited_ent == block.ent) return false;
#ifndef GO_MUTANT_WAITS_FOR_PEOPLE
        if (!block.bot) return false;
#else
        if (!block.bot) return true;
#endif
        const Word* w = word_of(block.ent, in.now_ms);
        bool facing = w != nullptr && w->block == ent;
#ifndef GO_MUTANT_WAITS_FOR_ONE_THAT_CANNOT_GO
        if (facing && w->no_fit == ent) facing = false;
#endif
#ifdef GO_MUTANT_NOBODY_GOES_FIRST
        facing = false;
#endif
        return facing;
    }

    static Out hold(const Slot& s) noexcept {
        Out out{};
        out.act = Act::kHold;
        out.pause_clock = s.pausing;
        return out;
    }

    static Out walk(const Slot& s) noexcept {
        Out out{};
        out.act = Act::kWalk;
        out.to = s.way.to[s.leg];
        return out;
    }

    // Nothing is going on: should something start?
    template <class FloorFn, class JoinedFn>
    Out look(int ent, Slot& s, const In& in, const Dir& dir, const KnownList& known, const Known* block,
             FloorFn& floor_at, JoinedFn& joined, Counters& c) {
#ifdef GO_MUTANT_A_NEW_GOAL_RESTARTS_IT
        if (flat_dist(s.last_goal, in.goal) > kGoalMovedU) s.still_ms = kNever;
        s.last_goal = in.goal;
#endif
#ifndef GO_MUTANT_STARTS_WHEN_BUSY
        const bool free = in.busy == 0u;
#else
        const bool free = true;
#endif
        if (!free || !in.walk_ordered || !dir.ok || !(forward_speed(in, dir) < kStallFwdUps)) {
            s.still_ms = kNever;
            return Out{};
        }
        if (s.still_ms == kNever) s.still_ms = in.now_ms;
#ifndef GO_MUTANT_STARTS_AT_ONCE
        if (in.now_ms - s.still_ms < kStillMs) return Out{};
#endif
        if (block == nullptr || in.now_ms < s.retry_ms[index(block->ent)]) return Out{};
        if (s.no_fit_ent == block->ent && in.now_ms < s.no_fit_ms) return Out{};
        if (lets_first(ent, s, in, *block)) {
            s.mode = Mode::kWait;
            s.wait_ent = block->ent;
            s.wait_ms = in.now_ms;
#ifndef GO_MUTANT_EVERY_WAIT_PAUSES
            s.pausing = !s.paused;
#else
            s.pausing = true;
#endif
            s.paused = true;
            ++c.waits;
            if (s.pausing) ++c.paused_waits;
            return hold(s);
        }
        return try_both(ent, s, in, dir, known, *block, floor_at, joined, c);
    }

    template <class FloorFn, class JoinedFn>
    Out wait_on(int ent, Slot& s, const In& in, const Dir& dir, const KnownList& known, const Known* block,
                FloorFn& floor_at, JoinedFn& joined, Counters& c) {
        if (in.busy != 0u || !dir.ok || gone(in, dir, known.find(s.wait_ent), true)) {
            s.mode = Mode::kIdle;
            s.still_ms = kNever;
            return Out{};
        }
        const Word* w = word_of(s.wait_ent, in.now_ms);
#ifndef GO_MUTANT_WAITS_FOR_ONE_THAT_CANNOT_GO
        const bool cannot = w != nullptr && w->no_fit == ent;
#else
        const bool cannot = false;
        (void)w;
        (void)ent;
#endif
#ifndef GO_MUTANT_WAITS_FOREVER
        const bool over = in.now_ms - s.wait_ms >= kWaitMs;
#else
        const bool over = false;
#endif
        if (!cannot && !over) return hold(s);
        s.mode = Mode::kIdle;
        s.still_ms = kNever;
        s.waited_ent = s.wait_ent;
        if (block == nullptr || block->ent != s.wait_ent || in.now_ms < s.retry_ms[index(block->ent)]) return Out{};
        return try_both(ent, s, in, dir, known, *block, floor_at, joined, c);
    }

    // Find a floor-validated back-out way (leg 0: 48..112 u back along -dir / +/-25 deg; optional leg 1: 44 u side step).
    template <class FloorFn, class JoinedFn>
    static bool find_backoff_way(const In& in, const Dir& dir, const KnownList& known, int block_ent,
                                 FloorFn& floor_at, JoinedFn& joined, Way& out_way, Counters& c) {
        out_way = Way{};
        out_way.from = in.origin;
        Floor start_fl{};
        if (!first_floor(in.origin, start_fl, floor_at, c)) return false;
        static constexpr float kAnglesRad[3] = {0.0f, 0.43633231f, -0.43633231f};  // 0, +25, -25 deg
        float best_u = 0.0f;
        V3 best_pt{};
        for (const float ang : kAnglesRad) {
            const float ca = std::cos(ang);
            const float sa = std::sin(ang);
            const float bx = -dir.x * ca - (-dir.y) * sa;
            const float by = -dir.y * ca + (-dir.x) * sa;
            Floor here = start_fl;
            V3 last_ok = V3{in.origin.x, in.origin.y, start_fl.z};
            float reached = 0.0f;
            for (float u = botlegs::kFloorEveryU; u <= kBackoffMaxU + 0.01f; u += botlegs::kFloorEveryU) {
                const V3 p{in.origin.x + bx * u, in.origin.y + by * u, here.z};
                ++c.floors;
                const Floor nf = floor_at(p);
                if (!nf.ok || std::fabs(nf.z - here.z) > botlegs::kRiseU) break;
                if (nf.area != here.area && !joined(here.area, nf.area)) break;
                const V3 cand{p.x, p.y, nf.z};
                bool blocked_other = false;
                for (std::size_t k = 0u; k < known.n; ++k) {
                    const Known& q = known.all[k];
                    if (q.ent == block_ent) continue;
                    if (!detail::same_height(q.at, last_ok, cand)) continue;
                    if (detail::line_dist(q.at, last_ok, cand) < kClearU - kRoundingU) {
                        blocked_other = true;
                        break;
                    }
                }
                if (blocked_other) break;
                here = nf;
                last_ok = cand;
                reached = u;
            }
            if (reached >= kBackoffMinU && reached > best_u) {
                best_u = reached;
                best_pt = last_ok;
            }
        }
        if (best_u < kBackoffMinU) return false;
        out_way.to[out_way.n++] = best_pt;
        // Leg 1 (optional): once out of the narrow tunnel, step 44 u to the side so the oncoming teammate passes cleanly!
        const float r_x = dir.y;   // bot's own right
        const float r_y = -dir.x;
        const Floor end_fl = floor_at(best_pt);
        if (end_fl.ok) {
            for (const float sgn : {1.0f, -1.0f}) {
                bool side_ok = true;
                Floor sh = end_fl;
                V3 sp = best_pt;
                for (float su = botlegs::kFloorEveryU; su <= 44.0f + 0.01f; su += botlegs::kFloorEveryU) {
                    const V3 q{best_pt.x + r_x * (sgn * su), best_pt.y + r_y * (sgn * su), sh.z};
                    ++c.floors;
                    const Floor nf = floor_at(q);
                    if (!nf.ok || std::fabs(nf.z - sh.z) > botlegs::kRiseU ||
                        (nf.area != sh.area && !joined(sh.area, nf.area))) {
                        side_ok = false;
                        break;
                    }
                    sh = nf;
                    sp = V3{q.x, q.y, nf.z};
                }
                if (side_ok) {
                    for (std::size_t k = 0u; k < known.n; ++k) {
                        const Known& other = known.all[k];
                        if (other.ent == block_ent) continue;
                        if (detail::same_height(other.at, best_pt, sp) &&
                            detail::line_dist(other.at, best_pt, sp) < kClearU - kRoundingU) {
                            side_ok = false;
                            break;
                        }
                    }
                }
                if (side_ok) {
                    out_way.to[out_way.n++] = sp;
                    break;
                }
            }
        }
        return true;
    }

    Out backoff_on(Slot& s, const In& in, const Dir& dir, const KnownList& known) noexcept {
        auto end_backoff = [&]() noexcept {
            if (valid(s.ent)) s.retry_ms[index(s.ent)] = in.now_ms + kBackoffYieldRetryMs;
            s.mode = Mode::kIdle;
            s.still_ms = kNever;
            s.ent = -1;
            Out out{};
            out.gave_back = true;
            return out;
        };
        if ((in.busy & (kAnyFight | kOtherEnds | kBrake)) != 0u) return end_backoff();
        if (s.way.n == 0u || s.leg >= s.way.n) return end_backoff();
        if (flat_dist(in.origin, s.way.to[s.leg]) <= botlegs::kArriveU) {
            if (s.leg + 1u >= s.way.n) return end_backoff();
            ++s.leg;
        }
        if (in.now_ms >= s.until_ms) return end_backoff();
        if (gone(in, dir, known.find(s.ent), true)) return end_backoff();
        const V3& tgt = s.way.to[s.leg];
        for (std::size_t k = 0u; k < known.n; ++k) {
            const Known& q = known.all[k];
            if (q.ent == s.ent) continue;
            if (std::fabs(q.at.z - in.origin.z) <= kHeightU && flat_dist(q.at, tgt) < 28.0f) {
                return end_backoff();
            }
        }
        return walk(s);
    }

    template <class FloorFn, class JoinedFn>
    Out try_both(int ent, Slot& s, const In& in, const Dir& dir, const KnownList& known, const Known& block,
                 FloorFn& floor_at, JoinedFn& joined, Counters& c) {
        const float lat = (in.origin.x - block.at.x) * -dir.y + (in.origin.y - block.at.y) * dir.x;
        float first = -1.0f;                   // its own right
        if (std::fabs(lat) > kStraightU) {
            const float left = way_length(in, way_points(in, dir, block, 1.0f));
            const float right = way_length(in, way_points(in, dir, block, -1.0f));
#ifndef GO_MUTANT_LONGER_SIDE_FIRST
            if (left < right) first = 1.0f;
#else
            if (left > right) first = 1.0f;
#endif
        }
#ifdef GO_MUTANT_LEFT_FIRST
        else {
            first = 1.0f;
        }
#endif
        Way way{};
        float side = first;
        bool fits = way_fits(in, dir, block, known, side, 0.0f, kSideU, botlegs::kPastU, way, floor_at, joined, c);
#ifndef GO_MUTANT_ONLY_ONE_SIDE
        if (!fits) {
            side = -first;
            fits = way_fits(in, dir, block, known, side, 0.0f, kSideU, botlegs::kPastU, way, floor_at, joined, c);
        }
#endif
#ifndef GO_MUTANT_NO_ANGLED_P1
        // Corner-clip fallback: if perpendicular p1 (fwd=0) failed on both sides, try angling p1 forward by
        // kAngledFwdU while staying strictly behind p2 and obeying every floor/clearance/passes check.
        if (!fits) {
            const float along = (block.at.x - in.origin.x) * dir.x + (block.at.y - in.origin.y) * dir.y;
            if (kAngledFwdU <= along + kPastU - 8.0f) {
                side = first;
                fits = way_fits(in, dir, block, known, side, kAngledFwdU, kSideU, botlegs::kPastU, way, floor_at,
                                joined, c);
#ifndef GO_MUTANT_ONLY_ONE_SIDE
                if (!fits) {
                    side = -first;
                    fits = way_fits(in, dir, block, known, side, kAngledFwdU, kSideU, botlegs::kPastU, way, floor_at,
                                    joined, c);
                }
#endif
            }
        }
#endif
#ifndef GO_MUTANT_NO_TIGHT_FALLBACK
        // Tighter corridor fallback (34 u offset, 8 u leg 0/1 overshoot) before returning no_fit.
        if (!fits) {
            side = first;
            fits = way_fits(in, dir, block, known, side, 0.0f, kTightSideU, kTightPastU, way, floor_at, joined, c);
#ifndef GO_MUTANT_ONLY_ONE_SIDE
            if (!fits) {
                side = -first;
                fits = way_fits(in, dir, block, known, side, 0.0f, kTightSideU, kTightPastU, way, floor_at, joined, c);
            }
#endif
#ifndef GO_MUTANT_NO_ANGLED_P1
            if (!fits) {
                const float along = (block.at.x - in.origin.x) * dir.x + (block.at.y - in.origin.y) * dir.y;
                if (kAngledFwdU <= along + kPastU - 8.0f) {
                    side = first;
                    fits = way_fits(in, dir, block, known, side, kAngledFwdU, kTightSideU, kTightPastU, way, floor_at,
                                    joined, c);
#ifndef GO_MUTANT_ONLY_ONE_SIDE
                    if (!fits) {
                        side = -first;
                        fits = way_fits(in, dir, block, known, side, kAngledFwdU, kTightSideU, kTightPastU, way,
                                        floor_at, joined, c);
                    }
#endif
                }
            }
#endif
        }
#endif
        if (!fits) {
            bool goal_occ = false;
#ifndef GO_MUTANT_GOAL_OCCUPIED_IGNORED
            const float occ_r = (std::max)(in.goal_radius, 36.0f);
            if (finite(in.goal) && std::fabs(block.at.z - in.goal.z) <= kHeightU &&
                flat_dist(block.at, in.goal) <= occ_r && flat_dist(in.origin, in.goal) <= occ_r + 44.0f) {
                goal_occ = true;
            }
#endif
#ifndef GO_MUTANT_NO_TUNNEL_BACKOFF
            // Deterministic 1-wide tunnel deadlock breaker: when neither side fits against a teammate bot
            // in a mutual head-on deadlock or 3-bot pileup, ONE bot backs out 48..112 u so the other clears!
            if (!goal_occ && block.mate && block.bot && in.now_ms >= s.backoff_cd_ms) {
                const Word* w = word_of(block.ent, in.now_ms);
                const bool mutual_face = (w != nullptr && w->block == ent);
                const bool other_cant_pass = (w != nullptr && w->no_fit == ent);
                const bool trailing_pileup = (w != nullptr && w->no_fit >= 0 && !mutual_face);
                const bool should_yield =
                    trailing_pileup || (mutual_face && other_cant_pass);
                if (should_yield) {
                    Way bway{};
                    if (find_backoff_way(in, dir, known, block.ent, floor_at, joined, bway, c)) {
                        s.mode = Mode::kBackoff;
                        s.ent = block.ent;
                        s.mate = true;
                        s.way = bway;
                        s.leg = 0u;
                        s.until_ms = in.now_ms + kBackoffMaxMs;
                        s.backoff_cd_ms = in.now_ms + kBackoffCooldownMs;
                        s.still_ms = kNever;
                        s.waited_ent = -1;
                        s.no_fit_ent = -1;
                        s.last_no_fit_ms = kNever;
                        ++c.backoffs;
                        return walk(s);
                    }
                }
            }
#else
            (void)ent;
#endif
            s.no_fit_ent = block.ent;
            s.no_fit_ms = in.now_ms + kNoFitMs;
            s.last_no_fit_ms = in.now_ms;
            ++c.no_fit;
            Out out{};
#ifndef GO_MUTANT_NO_FIT_HIDES_BLOCKER
            out.no_fit = true;
            out.no_fit_at = block.at;
#endif
            if (goal_occ) {
                out.goal_occupied = true;
                out.goal_occupied_ent = block.ent;
            }
            return out;
        }
        s.mode = Mode::kAround;
        s.ent = block.ent;
        s.mate = block.mate;
        s.ent_at = block.at;
        s.goal = in.goal;
        s.way = way;
        s.leg = 0u;
        s.still_ms = kNever;
        s.waited_ent = -1;
        s.no_fit_ent = -1;
        s.last_no_fit_ms = kNever;
        float len = flat_dist(way.from, way.to[0]);
        if (way.n > 1u) len += flat_dist(way.to[0], way.to[1]);
        const float ups = (std::max)(std::isfinite(in.walk_ups) ? in.walk_ups : 0.0f, botlegs::kSlowestUps);
        s.until_ms = in.now_ms + static_cast<std::int32_t>(kTimeFactor * 1000.0f * len / ups);
        s.crosses = lat * side < 0.0f;
        ++c.started;
        if (s.crosses) ++c.crossed;
        return walk(s);
    }

    template <class FloorFn, class JoinedFn>
    static bool way_fits(const In& in, const Dir& dir, const Known& block, const KnownList& known, float side,
                         float fwd, float side_u, float leg_past_u, Way& way, FloorFn& floor_at, JoinedFn& joined,
                         Counters& c) {
        way = Way{};
        way.from = in.origin;
        const std::array<V3, 3> points = way_points(in, dir, block, side, fwd, side_u);
        Floor at{};
        if (!first_floor(in.origin, at, floor_at, c)) return false;
        V3 a = in.origin;
        a.z = at.z;
        bool arrives = false;
#ifndef GO_MUTANT_THE_WAY_BACK_IS_NOT_CHECKED
        const std::size_t parts = points.size();
#else
        const std::size_t parts = 2u;
#endif
        for (std::size_t k = 0u; k < parts && !arrives; ++k) {
            V3 b = points[k];
            if (!finite(b)) return false;
#ifndef GO_MUTANT_LEG2_OVERSHOOT
            const float past_u = (k == 2u) ? 0.0f : leg_past_u;
#else
            const float past_u = leg_past_u;
#endif
            if (!floor_fits(in, a, b, at, arrives, past_u, floor_at, joined, c)) return false;
            if (!players_fit(a, b, k == 0u, block.ent, known)) return false;
            way.to[way.n++] = b;
            a = b;
        }
        return true;
    }

    template <class FloorFn>
    static bool first_floor(const V3& p, Floor& at, FloorFn& floor_at, Counters& c) {
#ifndef GO_MUTANT_NO_FLOOR_CHECK
        ++c.floors;
        at = floor_at(p);
        return at.ok;
#else
        (void)floor_at;
        (void)c;
        at = Floor{true, p.z, 0u};
        return true;
#endif
    }

    // Fight legs' floor rule for the part from a to b. `at` is the floor at a, and then the one at the end. If the bot
    // reaches its goal on this part, b moves there and `arrives` is set. b gets the height of its floor.
    template <class FloorFn, class JoinedFn>
    static bool floor_fits(const In& in, const V3& a, V3& b, Floor& at, bool& arrives, float leg_past_u,
                           FloorFn& floor_at, JoinedFn& joined, Counters& c) {
        float len = flat_dist(a, b);
        if (len < kRoundingU) {
            b = a;
            return true;
        }
        const float dx = (b.x - a.x) / len;
        const float dy = (b.y - a.y) / len;
        Floor here = at;
        float u = 0.0f;
#ifndef GO_MUTANT_STOPS_AT_THE_EDGE
        const float past = leg_past_u;
#else
        const float past = 0.0f;
        (void)leg_past_u;
#endif
        while (u < len + past) {
            const float before = u;
            u = (std::min)(u + botlegs::kFloorEveryU, len + past);
            // The end itself is always one of the points, so that its height is known.
            if (before < len && u > len) u = len;
            const V3 p{a.x + dx * u, a.y + dy * u, here.z};
#ifndef GO_MUTANT_NO_FLOOR_CHECK
            ++c.floors;
            const Floor next = floor_at(p);
            if (!next.ok) return false;
#ifndef GO_MUTANT_ANY_HEIGHT
            if (std::fabs(next.z - here.z) > botlegs::kRiseU) return false;
#endif
#ifndef GO_MUTANT_ANY_AREA
            if (next.area != here.area && !joined(here.area, next.area)) return false;
#else
            (void)joined;
#endif
#else
            const Floor next{true, p.z, 0u};
            (void)floor_at;
            (void)joined;
            (void)c;
#endif
            here = next;
            if (u <= len) {
                at = here;
                if (!arrives && detail::arrived_at(in, V3{p.x, p.y, here.z})) {
                    arrives = true;
                    len = u;                   // the 16 units past the end now start here
                }
            }
        }
        b = V3{a.x + dx * len, a.y + dy * len, at.z};
        return true;
    }

    static bool players_fit(const V3& a, const V3& b, bool to_point_1, int around, const KnownList& known) noexcept {
        for (std::size_t k = 0u; k < known.n; ++k) {
            const Known& q = known.all[k];
            if (!detail::same_height(q.at, a, b)) continue;
            if (to_point_1 && q.ent == around) {
#ifndef GO_MUTANT_THE_DISTANCE_MAY_SHRINK
                if (!detail::passes(q.at, a, b)) return false;
#endif
                continue;
            }
#ifdef GO_MUTANT_IGNORES_OTHER_PLAYERS
            if (q.ent != around) continue;
#endif
            if (detail::line_dist(q.at, a, b) < kClearU - kRoundingU) return false;
        }
        return true;
    }

    // Is everybody still far enough from the part of the planned way that's left? The bot's own small pushes don't
    // count, because the rest starts at the nearest point of the planned way.
    static bool rest_is_free(const Slot& s, const In& in, const KnownList& known) noexcept {
        V3 a = detail::nearest_on(in.origin, s.leg == 0u ? s.way.from : s.way.to[s.leg - 1u], s.way.to[s.leg]);
        for (std::size_t leg = s.leg; leg < s.way.n; ++leg) {
            const V3& b = s.way.to[leg];
            for (std::size_t k = 0u; k < known.n; ++k) {
                const Known& q = known.all[k];
                if (!detail::same_height(q.at, a, b)) continue;
                if (leg == 0u && q.ent == s.ent) {
                    if (flat_dist(q.at, s.ent_at) > kMovedU && !detail::passes(q.at, a, b)) return false;
                    continue;
                }
                if (detail::line_dist(q.at, a, b) < kClearU - kRoundingU) return false;
            }
            a = b;
        }
        return true;
    }

    Out go_on(Slot& s, const In& in, const Dir& dir, const KnownList& known, Counters& c) {
        const Known* q = known.find(s.ent);
#ifdef GO_MUTANT_THE_POINTS_FOLLOW_THE_PLAYER
        if (q != nullptr) {
            for (V3& p : s.way.to) p = V3{p.x + q->at.x - s.ent_at.x, p.y + q->at.y - s.ent_at.y, p.z};
            s.ent_at = q->at;
        }
#endif
#ifndef GO_MUTANT_GOES_ON_IN_A_FIGHT
        if ((in.busy & kAnyFight) != 0u) return finish(s, in, End::kFightBegan, c);
#endif
        if ((in.busy & kOtherEnds) != 0u) return finish(s, in, End::kGotBusy, c);
#ifndef GO_MUTANT_THE_GOAL_MAY_MOVE
        if (flat_dist(in.goal, s.goal) > kGoalMovedU || std::fabs(in.goal.z - s.goal.z) > kGoalMovedU) {
            return finish(s, in, End::kGoalMoved, c);
        }
#endif
        if ((in.busy & kBrake) != 0u) return finish(s, in, End::kDone, c);
        const std::size_t legs = (std::min)(s.way.n, static_cast<std::size_t>(2u));  // the mover walks the way back
        if (flat_dist(in.origin, s.way.to[s.leg]) <= botlegs::kArriveU) {
            if (s.leg + 1u >= legs) return finish(s, in, End::kDone, c);
            ++s.leg;
        }
#ifndef GO_MUTANT_NO_TIME_LIMIT
        if (in.now_ms >= s.until_ms) return finish(s, in, End::kLate, c);
#endif
        if (gone(in, dir, q, s.mate)) return finish(s, in, End::kNotInWay, c);
#ifndef GO_MUTANT_NOBODY_CAN_COME
        if (!rest_is_free(s, in, known)) return finish(s, in, End::kSomebodyCame, c);
#endif
        return walk(s);
    }

    static Out finish(Slot& s, const In& in, End why, Counters& c) noexcept {
        bool wait = !got_past(why);
#if defined(GO_MUTANT_NO_WAIT_AFTER_A_FAILED_TRY)
        wait = false;
#elif defined(GO_MUTANT_A_WAIT_AFTER_EVERY_TRY)
        wait = true;
#endif
        if (wait) s.retry_ms[index(s.ent)] = in.now_ms + kRetryMs;
        ++c.ends[static_cast<std::size_t>(why)];
        if (s.crosses) ++c.crossed_ends[static_cast<std::size_t>(why)];
        s.mode = Mode::kIdle;
        s.still_ms = kNever;
        s.ent = -1;
        Out out{};
#ifndef GO_MUTANT_NO_GIVE_BACK
        out.gave_back = true;
#endif
        return out;
    }

    std::array<Slot, static_cast<std::size_t>(kMaxPlayers)> slots_{};
    std::array<Words, static_cast<std::size_t>(kMaxPlayers)> words_{};
};

}  // namespace botaround
