#pragma once
// Teammate spacing on a shared route (trade-gap pacing).
//
// Pure engine-free logic. When two teammates walk the same way, the
// second one aims to be 120 to 220 units behind the first along the route. If it would end up closer, it slows down (it
// never stops), and loses at most 2.0 s in total per approach. If it would end up farther behind, it may sprint to catch
// up, but only when the caller says it may (In::may_sprint). Only the second bot changes its pace. The first one
// never waits.
//
// SHARED ROUTE: the next 400 units of the front bot's route also lie on the other bot's route, in the same direction.
// Both routes are the ones the bots already have. Nothing here searches for a route or checks sight.
// THE GAP: how much farther the second bot has to go than the first, to the last shared point of both routes, at most
// kLookU ahead.
// LOOKING AHEAD: what counts is the gap at the end of the shared way (at most kLookU ahead), if the first one keeps its
// averaged speed and the second one its own.
// WHO IS SECOND: the bot with farther to go. Level (within 16 units): the lower slot leads. They swap only after the second has been more
// than 64 units ahead for 1 s. With three or more, each bot follows only the one directly ahead.
// HOW OFTEN (A2): once per approach, the second bot rolls its cohesion x the lobby's coord_mult, kept within 0 to 1.
// The result stays with that pair, also after a swap. Never without teams.
// IT ENDS AT ONCE when either bot sees an enemy, is hit or has an urgent goal, or when the first one dies, gets stuck
// or takes another way. After such an end, the same pair can start a new approach 8 s later. clear() (a death, spawn or
// disconnect) also forgets the bot's pairs, so its next life starts fresh. No approach starts within
// 2 s of either bot seeing an enemy, being hit, being stuck or having an urgent goal.
//
// NO HIDDEN POSITIONS. There is no input for where any enemy is: only whether a bot itself sees one, and teammates'
// places and routes.
//
// The switch is bots_trade_gap, off by default. Off: every bot moves as today. Approaches, rolls and how close pairs
// are get counted either way, so runs with it on and off can be compared.
//
// WIRING:
//   set_route(bot, pts, n)  after each route that was found: the points the bot will walk, from where it is, with each
//                           link's take and land. Points past kMaxPts are ignored.
//   step(...)               once per body step, before the corridor step. If out.slow: no sprint, and the mover's target
//                           speed is at most out.speed. If out.sprint: sprint. Only for a plain walk step, never for a
//                           link.
//   clear(bot)              death, spawn and disconnect. clear_all() at a round or map change.
#include <algorithm>
#include <array>
#include "hal/game_traits.hpp"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botgap {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr std::size_t kMaxPts = 96;

// Spacing and pace thresholds
constexpr float kGapLo = 120.0f;                // the second bot's place along the route, behind the first
constexpr float kGapHi = 220.0f;
constexpr float kStackedU = 110.0f;             // closer than this counts as stacked (the approved target's 110)
constexpr float kSharedU = 400.0f;
constexpr float kSwapU = 64.0f;
constexpr std::int32_t kSwapMs = 1000;
constexpr float kMaxLostMs = 2000.0f;           // max cumulative slow-down per approach (2.0 s)

// My starting values. Calibration may change them.
constexpr float kSameU = 64.0f;                 // a point this near the other route is on it, so a fork is seen up to 64 late
constexpr float kSampleU = 50.0f;               // how often the 400 units are compared
constexpr float kLevelU = 16.0f;
// These are for the gap at the end of the shared way.
constexpr float kSlowU = 135.0f;                // slow from under this, so the gap stays over 120...
constexpr float kDoneU = 160.0f;                // ...until this
constexpr float kAimU = 180.0f;                 // the gap the slow speed steers to, past kDoneU, so it gets there
// Relaxed slow-down thresholds while laterally offset (>= 38 u) in diagonal echelon stride.
constexpr float kEchelonSlowU = 85.0f;
constexpr float kEchelonDoneU = 110.0f;
constexpr float kEchelonAimU = 130.0f;
constexpr float kCatchU = 205.0f;               // sprint from over this, so the gap stays under 220...
constexpr float kCaughtU = 180.0f;              // ...until this
constexpr float kCatchFromU = 175.0f;           // start one only with the gap now at least this...
constexpr float kCatchGapU = 135.0f;            // ...and stop under this
constexpr std::int32_t kCatchMs = 800;          // a sprint lasts at least this long, unless it gets that close
constexpr float kLookU = 1200.0f;               // how much of the shared way counts
constexpr float kLookStepU = 100.0f;
constexpr float kRatioMax = 1.6f;               // how much faster one bot can count as than the other
constexpr float kGain = 1.5f;                   // u/s of speed per unit of gap
constexpr float kMinShare = 0.4f;               // never slower than this share of its own speed
constexpr float kBudgetMs = 1900.0f;            // 0.1 s under the limit, for picking up speed again
constexpr std::int32_t kTestMs = 200;           // how often a pair's routes are compared
constexpr std::int32_t kGraceMs = 500;          // one failed comparison does not part them
constexpr std::int32_t kNewMs = 8000;           // after this long apart, or after an end, it is a new approach
constexpr std::int32_t kCalmMs = 2000;          // nothing may have happened to either bot for this long
constexpr std::int32_t kStuckMs = 500;
constexpr float kStuckU = 8.0f;
constexpr std::int32_t kFreshMs = 250;          // a teammate's last step may be this old
constexpr float kNearU = 450.0f;                // flat
constexpr float kNearZ = 160.0f;
constexpr float kSpeedMs = 600.0f;              // how long the first bot's speed is averaged over

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline float dist3(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline float dist2(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

// Path::place() skips parts of a route that can't matter, only if its points are at most this far out and it is at most
// this long. Then each rounding error is well under 1 unit, and kSkipU is far more than all of them together.
constexpr float kSkipU = 2.0f;
constexpr float kSkipFarU = 100000.0f;
constexpr float kSkipLongU = 500000.0f;

// How much work one step() or set_route() did. Always counted so callers can monitor cost.
// game runs the same code whether the timers are on or off. Nothing decides by it.
enum WorkId : std::size_t {
    kWorkMates = 0u,    // teammates that mate() let through
    kWorkPairs,         // pairs whose routes were compared
    kWorkShared,        // shared_ahead() calls
    kWorkPlaces,        // Path::place() calls
    kWorkParts,         // the route parts those went through
    kWorkExact,         // ... and how many of them needed the exact distance
    kWorkEnds,          // pairs that end_all() and end_led() went through
    kWorkEmptied,       // the bot's whole entry was emptied
    kWorkCleared,       // the whole table was cleared, because the clock went back
    kWorks
};
constexpr std::array<const char*, kWorks> kWorkNames{"mates", "pairs", "shared", "places", "parts",
                                                     "exact", "ends",  "emptied", "cleared"};
using Work = std::array<std::uint32_t, kWorks>;

// ---- One bot's route
struct Path {
    std::array<V3, kMaxPts> p{};
    std::array<float, kMaxPts> s{};             // how far along each point is
    std::size_t n = 0u;
    bool small = false;                         // place() may skip parts: the rounding errors stay far below kSkipU

    float length() const noexcept { return n >= 2u ? s[n - 1u] : 0.0f; }

    void set(const V3* pts, std::size_t count) noexcept {
        n = 0u;
        small = false;
        float far_out = 0.0f;
        for (std::size_t i = 0; i < count && n < kMaxPts; ++i) {
            if (!std::isfinite(pts[i].x) || !std::isfinite(pts[i].y) || !std::isfinite(pts[i].z)) {
                n = 0u;
                return;
            }
            const float d = n > 0u ? dist3(p[n - 1u], pts[i]) : 0.0f;
            if (n > 0u && d < 1.0f) continue;
            p[n] = pts[i];
            s[n] = n > 0u ? s[n - 1u] + d : 0.0f;
            ++n;
            far_out = std::max({far_out, std::fabs(pts[i].x), std::fabs(pts[i].y), std::fabs(pts[i].z)});
        }
        small = far_out <= kSkipFarU && length() <= kSkipLongU;
    }

    // hint is only for speed, here and in place(): the part that the last answer was on. Any hint gives the same answer,
    // also kMaxPts, which means none.
    V3 at(float u) const noexcept {
        std::size_t hint = kMaxPts;
        return at(u, hint);
    }

    V3 at(float u, std::size_t& hint) const noexcept {
        if (n == 0u) return V3{};
        if (n == 1u || u <= 0.0f) return p[0];
        if (u >= length()) return p[n - 1u];
        const std::size_t i = seg(u, hint);
        hint = i;
        const float t = (u - s[i]) / (s[i + 1u] - s[i]);
        return V3{p[i].x + (p[i + 1u].x - p[i].x) * t, p[i].y + (p[i + 1u].y - p[i].y) * t,
                  p[i].z + (p[i + 1u].z - p[i].z) * t};
    }

    // Where q is on this route between `from` and `to` along it: the nearest place, if it is within max_d.
    bool place(const V3& q, float from, float to, float max_d, float& out, Work& w) const noexcept {
        std::size_t hint = kMaxPts;
        return place(q, from, to, max_d, out, hint, w);
    }

    bool place(const V3& q, float from, float to, float max_d, float& out, std::size_t& hint, Work& w) const noexcept {
        ++w[kWorkPlaces];
        if (n < 2u) return false;
        from = std::max(from, 0.0f);
        to = std::min(to, length());
        if (from > to) return false;
        float best = max_d;
        bool found = false;
        const std::size_t first = seg(from, hint);
        // A cheap first look, only to skip the parts whose exact distance can't matter. The result stays the same, bit
        // for bit: it is always the last part with the smallest distance, if that is at most max_d.
        // - near_d is the distance to the nearest corner after the first one, up to `to`, but at most max_d. Such a corner
        //   counts as a place. So apart from rounding, the smallest distance is at most near_d, or it is over max_d.
        // - Every place on a part is at most its length away from either end. So if one end is more than its length plus
        //   lim away, then all of the part is more than lim away. lim is kSkipU more than best or near_d, whichever is
        //   less, and kSkipU is far more than the rounding. So such a part can't be the result.
        std::array<float, kMaxPts> end2;        // each corner's squared distance to q. Only the ones used are set.
        float near_d = max_d;
        if (small) {
            float least2 = max_d * max_d;
            end2[first] = dist2(q, p[first]);
            for (std::size_t i = first; i + 1u < n && s[i] <= to; ++i) {
                if (i > first) least2 = std::min(least2, end2[i]);
                end2[i + 1u] = dist2(q, p[i + 1u]);
            }
            near_d = std::sqrt(least2);
        }
        std::uint32_t parts = 0u, exact = 0u;
        for (std::size_t i = first; i + 1u < n && s[i] <= to; ++i) {
            ++parts;
            const float len = s[i + 1u] - s[i];
            if (small) {
                const float lim_len = std::min(best, near_d) + kSkipU + len;
                if (std::max(end2[i], end2[i + 1u]) > lim_len * lim_len) continue;
            }
            ++exact;
            const V3 d{p[i + 1u].x - p[i].x, p[i + 1u].y - p[i].y, p[i + 1u].z - p[i].z};
            float u = ((q.x - p[i].x) * d.x + (q.y - p[i].y) * d.y + (q.z - p[i].z) * d.z) / len;
            u = std::clamp(u, std::max(from - s[i], 0.0f), std::min(to - s[i], len));
            const float t = u / len;
            const float dd = dist3(q, V3{p[i].x + d.x * t, p[i].y + d.y * t, p[i].z + d.z * t});
            if (dd <= best) {
                best = dd;
                out = s[i] + u;
                hint = i;
                found = true;
            }
        }
#ifndef GAP_MUTANT_COUNTS_ONLY_EXACT_PARTS
        w[kWorkParts] += parts;
#else
        w[kWorkParts] += parts > exact ? exact : parts;
#endif
        w[kWorkExact] += exact;
        return found;
    }

private:
    // The same as seg( u ). s never goes down, so if the hint isn't past the answer, the answer is the next part whose
    // end is past u. Without a usable hint, it searches.
    std::size_t seg(float u, std::size_t hint) const noexcept {
        if (hint + 1u >= n || !(s[hint] <= u)) return seg(u);
        while (hint + 2u < n && s[hint + 1u] <= u) ++hint;
        return hint;
    }

    std::size_t seg(float u) const noexcept {
        std::size_t i = static_cast<std::size_t>(std::upper_bound(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n), u) -
                                                 s.begin());
        i = i > 0u ? i - 1u : 0u;
        return std::min(i, n - 2u);
    }
};

// A route, and where its bot is on it.
struct Way {
    const Path& path;
    bool on;                                    // the bot is near it
    float along;                                // how far along the bot is
};

// Are the next 400 units of front's route also on back's, in the same direction? front's route must be at least
// kSharedU long from here, unless an approach is already going on, when all that is left of it counts. shift: how far
// along the last shared point is on back's route, minus how far along it is on front's. The farther ahead that point is,
// the less it matters that one route takes a corner wider than the other. If both end at the same goal, it is exact.
// reach: how much of front's route from here on stays shared, up to kLookU.
inline bool shared_ahead(const Way& front, const Way& back, bool going_on, float& shift, float& reach,
                         Work& w) noexcept {
    ++w[kWorkShared];
    if (!front.on || !back.on) return false;
    const float left = front.path.length() - front.along;
#ifndef GAP_MUTANT_SHORT_SHARE
    if (!going_on && left < kSharedU) return false;
#else
    (void)going_on;
#endif
    const float want = std::min(left, kSharedU);
    float at = 0.0f;
    std::size_t fi = kMaxPts, bi = kMaxPts;     // the hints, for front and for back: both only move on from here
    if (!back.path.place(front.path.at(front.along, fi), back.along - kLevelU, back.along + kNearU + kSameU, kSameU, at, bi, w)) return false;
    float before = at;
    for (float u = kSampleU; u < want + kSampleU; u += kSampleU) {
        if (!back.path.place(front.path.at(front.along + std::min(u, want), fi), before, before + 2.5f * kSampleU, kSameU, at, bi, w)) return false;
        before = at;
    }
    reach = want;
    const float most = std::min(left, kLookU);
    while (reach < most) {
        const float next = std::min(reach + kLookStepU, most);
        if (!back.path.place(front.path.at(front.along + next, fi), before, before + (next - reach) + 1.5f * kSampleU, kSameU, at, bi, w)) break;
        before = at;
        reach = next;
    }
    shift = before - (front.along + reach);
    return true;
}

// What the body knows about the bot at this step.
struct In {
    std::int32_t now_ms = 0;
    bool alive = false;
    bool teambased = false;
    int team = 0;                      // 1 axis, 2 allies
    V3 pos{};                          // its feet
    float speed = 0.0f;                // flat, now
    bool moving = false;               // it follows its route to a goal, links included
    bool walking = false;              // ... and this step is a plain walk: no link, ladder, mantle, jump, plant or defuse
    bool sees_enemy = false;           // a target it can see now
    bool urgent = false;               // an urgent or must-do goal
    int health = 100;
    float run_speed = 190.0f;          // its own top speeds with this gun
    float sprint_speed = 285.0f;
    bool would_sprint = false;         // without this rule, it would sprint now
    bool may_sprint = false;           // a sprint is allowed now: it stands, no careful pace, no target, no reload, hands
                                       // free, and the goal is not close
    float chance = 0.0f;               // its cohesion x coord_mult
};

struct Out {
    bool slow = false;
    float speed = 0.0f;                // u/s; no sprint with it
    bool sprint = false;               // sprint to catch up; never with slow
};

enum class End : std::size_t { kSeen = 0, kHit, kUrgent, kGone, kStuck, kRoute };
constexpr std::size_t kEnds = 6u;

struct Counters {
    // With the switch on or off. An approach counts once the second bot follows the first directly.
    std::uint64_t approaches = 0u;
    std::uint64_t allowed = 0u;                   // the roll said yes
    std::uint64_t swaps = 0u;
    std::array<std::uint64_t, kEnds> ended{};     // approaches ended at once, by End
    std::uint64_t steps = 0u, stacked = 0u, band = 0u;        // body steps of allowed pairs: all, under 110, 120 to 220
    std::uint64_t other_steps = 0u, other_stacked = 0u;       // body steps of the other pairs
    // With the switch on only.
    std::uint64_t slowed = 0u;                    // body steps slowed
    std::uint64_t spent = 0u;                     // approaches in which a bot used up its 2.0 s
    float lost_ms = 0.0f;                         // time lost, all bots together
    float worst_ms = 0.0f;                        // the most one bot lost in one approach
    std::uint64_t sprinted = 0u;                  // body steps it sprinted to catch up
};

namespace detail {

// What is saved about a bot, without its route. One step's scratch copy of it is small, because the route isn't in it.
struct Bot {
    bool live = false;
    In in{};
    bool on = false;               // it is near its route...
    float along = 0.0f;            // ...and this far along it
    float speed = 0.0f;            // averaged
    V3 still_pos{};
    std::int32_t still_ms = 0;
    std::int32_t trouble_ms = 0;   // the last enemy seen, hit, urgent goal or stuck moment
    bool slow = false;
    bool catching = false;
    std::int32_t catch_ms = 0;
    float cut = 0.0f;              // the share of its own speed the last step took away...
    int behind = 0;                // ...to stay behind this bot
    float lost_ms = 0.0f;          // lately, with any bot in front
    std::int32_t lost_at = 0;
    std::uint32_t approach = 0u;   // the approach it is second in, for approach(); 0 for none
};

struct Pair {
    bool live = false;             // an approach has started
    bool over = false;             // ... and ended at once
    bool low_leads = false;        // the lower slot is first
    bool rolled = false;
    bool allowed = false;
    bool placed = false;           // shift is for both current routes
    float shift = 0.0f;            // a shared point: how far along the higher slot's route, minus the lower's
    std::int32_t shared_ms = 0;    // last time their routes were the same
    std::int32_t tested_ms = -1;
    std::int32_t over_ms = 0;
    std::int32_t ahead_ms = -1;    // since when the second bot is more than 64 units ahead
    std::uint32_t id = 0u;         // for approach(); 0 before the first one
    bool low_front = false;        // when last compared, the lower slot was in front...
    float reach_end = 0.0f;        // ...and how far along its route the shared way ends
    std::array<float, 2> lost_ms{};  // in this approach, by the lower and the higher slot
    bool spent = false;
    std::uint32_t count = 0u;      // approaches so far, so each one rolls anew
};

// After the table was cleared, every bot, pair and route is like these.
inline constexpr Bot kNoBot{};
inline constexpr Pair kNoPair{};
inline constexpr Path kNoPath{};

}  // namespace detail

// Two-part step: plan() reads saved state without mutating it, and apply() commits the chosen Plan.
// and decides. It writes only to its Plan, so from the same saved state it gives the same plan, as often as it runs.
// apply() then saves the plan, once. The Plan is scratch space that is used again and again, so plan() sets only what it
// says. step() does both. The bot's state and each of its pairs are copied into the Plan when they're first needed.
struct Plan {
    int bot = -1;                  // -1: there is no such bot, and the step changes nothing
    bool cleared = false;          // the clock went back, so the whole table is cleared first
    bool emptied = false;          // the bot's entry is emptied, with its route. b then means nothing
    Out out{};
    detail::Bot b{};
    std::uint32_t last_id = 0u;
    std::uint64_t touched = 0ull;  // bit i: pairs[i] is set, the bot's pair with bot i. The others mean nothing
    Counters c{};                  // the caller's counters after this step
    Work work{};
    std::array<detail::Pair, static_cast<std::size_t>(kMaxBots)> pairs{};
};

class Table {
public:
    // The rolls use this, so the same seed gives the same ones. Keep it the match's seed.
    void seed(std::uint64_t s) noexcept { seed_ = s; }

    // The bot got a new route. If it is another way, every approach it leads ends, and its other pairs are compared
    // again at its next step, before it can be slowed.
    void set_route(int bot, const V3* pts, std::size_t count, std::int32_t now_ms, Counters& c) noexcept {
        route_work_ = Work{};
        if (!valid(bot)) return;
        Bot& b = bots_[idx(bot)];
        fresh_path_.set(pts, count);
#ifndef GAP_MUTANT_IGNORES_NEW_ROUTES
        if (b.live && !same_way(Way{paths_[idx(bot)], b.on, b.along}, fresh_path_, route_work_)) {
            end_led(bot, End::kRoute, now_ms, c, route_work_);
            for (int i = 0; i < kMaxBots; ++i) {
                if (i == bot) continue;
                Pair& p = pair_of(bot, i);
                p.shared_ms = std::min(p.shared_ms, now_ms - kGraceMs - 1);
            }
        }
#else
        (void)now_ms;
        (void)c;
#endif
        paths_[idx(bot)] = fresh_path_;
        b.on = false;
        b.along = 0.0f;
        if (b.live) track(b, paths_[idx(bot)], route_work_);  // so the others can place it before its next step
        for (int i = 0; i < kMaxBots; ++i) {               // the old distances mean nothing on the new route
            if (i == bot) continue;
            pair_of(bot, i).tested_ms = -1;
            pair_of(bot, i).placed = false;
        }
    }

    // Once per body step, with the switch on or off.
    Out step(bool on, int bot, const In& in, Counters& c) noexcept {
        plan(on, bot, in, c, scratch_);
        apply(scratch_, c);
        return scratch_.out;
    }

    void plan(bool on, int bot, const In& in, const Counters& counters, Plan& s) const noexcept {
        s.bot = -1;
        s.cleared = false;
        s.emptied = false;
        s.out = Out{};
        s.last_id = last_id_;
#ifndef GAP_MUTANT_PLANS_KEEP_OLD_COPIES
        s.touched = 0u;
#endif
#ifndef GAP_MUTANT_WORK_ADDS_UP
        s.work = Work{};
#endif
        s.c = counters;
        if (!valid(bot)) return;
        s.bot = bot;
        s.b = bots_[idx(bot)];
        Bot& b = s.b;
        Counters& c = s.c;
        Out& out = s.out;
        if (b.live && in.now_ms < b.in.now_ms) {  // the clock went back: another map
            s.cleared = true;
            b = Bot{};
            ++s.work[kWorkCleared];
        }
        bool teams = in.teambased && (in.team == 1 || in.team == 2);
#ifdef GAP_MUTANT_WITHOUT_TEAMS
        teams = true;
#endif
        if (!in.alive || !teams || !finite(in)) {
            end_all(s, End::kGone, in.now_ms);
            s.emptied = true;
            ++s.work[kWorkEmptied];
            return;
        }
        const std::int32_t dt = b.live ? std::min(in.now_ms - b.in.now_ms, kFreshMs) : 0;
        const bool hit = b.live && in.health < b.in.health;
        if (b.cut > 0.0f) {
            const float lost = b.cut * static_cast<float>(dt);
            float& mine = lost_of(touch(s, b.behind), bot, b.behind);
            mine += lost;
            b.lost_ms += lost;
            b.lost_at = in.now_ms;
            c.lost_ms += lost;
            c.worst_ms = std::max(c.worst_ms, mine);
        } else if (in.now_ms - b.lost_at >= kNewMs) {
            b.lost_ms = 0.0f;
        }
        b.cut = 0.0f;
        if (!b.live || !in.moving || flat(in.pos, b.still_pos) >= kStuckU) {
            b.still_pos = in.pos;
            b.still_ms = in.now_ms;
        }
        const float part = b.live ? std::min(1.0f, static_cast<float>(dt) / kSpeedMs) : 1.0f;
        b.speed += (in.speed - b.speed) * part;
        b.in = in;
        const bool first = !b.live;
        b.live = true;
        track(b, path_of(s, bot), s.work);
        const bool stuck = in.moving && in.now_ms - b.still_ms >= kStuckMs;
        if (first) b.trouble_ms = in.now_ms - kCalmMs;
        if (in.sees_enemy || hit || in.urgent || stuck) b.trouble_ms = in.now_ms;

        // What ends an approach at once
#ifndef GAP_MUTANT_KEEPS_IT_IN_CONTACT
        if (in.sees_enemy) end_all(s, End::kSeen, in.now_ms);
#endif
#ifndef GAP_MUTANT_IGNORES_HITS
        if (hit) end_all(s, End::kHit, in.now_ms);
#else
        (void)hit;
#endif
#ifndef GAP_MUTANT_IGNORES_URGENT
        if (in.urgent) end_all(s, End::kUrgent, in.now_ms);
#endif
#ifndef GAP_MUTANT_WAITS_FOR_THE_STUCK
        if (stuck) end_led(s, End::kStuck, in.now_ms);
#endif

        // The pair with the one directly ahead.
        // Spec 3 Pillar A (64p): when kMaxBots > 18 and > 4 nearby mates exist, cap compare() calls to the
        // nearest 4 teammates within 450 u in the bot's forward hemisphere (dot >= -0.15) so trailing
        // teammates at a 32v32 spawn never blind spacing to the teammate directly ahead.
        int cand_ids[kMaxBots];
        int n_cand = 0;
        if constexpr (kMaxBots > 18) {
            constexpr float kNearCapU = 450.0f;
            float fwd_x = 0.0f, fwd_y = 0.0f;
            bool has_fwd = false;
            const Path& my_path = path_of(s, bot);
            if (my_path.n >= 2u) {
                const V3 p0 = my_path.at(b.along);
                const float next_u = std::min(my_path.length(), b.along + 48.0f);
                const V3 p1 = (next_u > b.along + 1.0f) ? my_path.at(next_u) : my_path.p[my_path.n - 1u];
                const float dx = p1.x - p0.x, dy = p1.y - p0.y;
                const float l = std::sqrt(dx * dx + dy * dy);
                if (l > 1e-3f) {
                    fwd_x = dx / l;
                    fwd_y = dy / l;
                    has_fwd = true;
                }
            }
            struct NearMate { int id; float dist; };
            NearMate near_list[kMaxBots];
            int n_near = 0;
            for (int i = 0; i < kMaxBots; ++i) {
                if (i == bot || !mate(b, bot_of(s, i), in.now_ms)) continue;
                const Bot& ob = bot_of(s, i);
                const float d = flat(b.in.pos, ob.in.pos);
                if (d > kNearCapU) continue;
                if (has_fwd && d > 1e-3f) {
                    const float dot_f = ((ob.in.pos.x - b.in.pos.x) * fwd_x +
                                         (ob.in.pos.y - b.in.pos.y) * fwd_y) / d;
                    if (dot_f < -0.15f) continue;
                }
                near_list[n_near++] = NearMate{i, d};
            }
            for (int a = 1; a < n_near; ++a) {
                const NearMate key = near_list[a];
                int k = a;
                while (k > 0 && key.dist < near_list[k - 1].dist) {
                    near_list[k] = near_list[k - 1];
                    --k;
                }
                near_list[k] = key;
            }
            const int take = (n_near < 4) ? n_near : 4;
            for (int a = 0; a < take; ++a) cand_ids[n_cand++] = near_list[a].id;
        } else {
            for (int i = 0; i < kMaxBots; ++i) {
                if (i != bot && mate(b, bot_of(s, i), in.now_ms)) cand_ids[n_cand++] = i;
            }
        }

        Pair* pair = nullptr;
        int ahead = -1;
        float gap = 0.0f;
        for (int ci = 0; ci < n_cand; ++ci) {
            const int i = cand_ids[ci];
            ++s.work[kWorkMates];
            Pair& p = touch(s, i);
            compare(s, i, p, in.now_ms);
            float g = 0.0f;
            if (!p.live || p.over || !p.placed || in.now_ms - p.shared_ms > kGraceMs || leads(p, bot, i)) continue;
            if (!b.on || !bot_of(s, i).on) continue;
            g = lead_low(s, p, i, in.now_ms) * (bot < i ? -1.0f : 1.0f);  // how far the other one is ahead of this bot
            note_order(p, g, in.now_ms, c);
            if (leads(p, bot, i)) continue;               // they just swapped
#ifndef GAP_MUTANT_FOLLOWS_THE_FARTHEST
            if (pair == nullptr || std::fabs(g) < std::fabs(gap)) {
#else
            if (pair == nullptr || std::fabs(g) > std::fabs(gap)) {
#endif
                pair = &p;
                ahead = i;
                gap = g;
            }
        }
        b.approach = pair != nullptr ? pair->id : 0u;
        if (pair == nullptr) {
            b.slow = false;
            b.catching = false;
            return;
        }
        roll(s, ahead, *pair);
        (pair->allowed ? c.steps : c.other_steps) += 1u;
        if (gap < kStackedU) (pair->allowed ? c.stacked : c.other_stacked) += 1u;
        if (pair->allowed && gap >= kGapLo && gap <= kGapHi) ++c.band;
#ifndef GAP_MUTANT_SWITCH_IGNORED
        if (!on) return;
#else
        (void)on;
#endif
        if (!pair->allowed) return;
        const float own = in.would_sprint ? in.sprint_speed : in.run_speed;
#ifndef GAP_MUTANT_SLOWS_ON_LINKS
        if (!in.walking) return;
#endif
        if (!(own > 1.0f)) return;
        // The gap at the end of the shared way, if both keep their speeds. The first one can be just starting, or turning
        // a corner, so how much faster one is than the other is limited.
        const Bot& f = bot_of(s, ahead);
        const float ratio = std::clamp(own / std::max(f.speed, 1.0f), 1.0f / kRatioMax, kRatioMax);
        const int front = pair->low_front ? std::min(bot, ahead) : std::max(bot, ahead);
        const float left = pair->reach_end - along_now(bot_of(s, front), path_of(s, front), in.now_ms);
        const float end_gap = gap + std::max(0.0f, left) * (1.0f - ratio);

        // Too far behind: sprint to catch up, if it may
        if (b.catching && (gap < kCatchGapU || (end_gap <= kCaughtU && in.now_ms - b.catch_ms >= kCatchMs))) b.catching = false;
        if (!b.catching && end_gap >= kCatchU && gap >= kCatchFromU) {
            b.catching = true;
            b.catch_ms = in.now_ms;
        }
#ifndef GAP_MUTANT_SPRINTS_ANYWAY
        const bool may = in.may_sprint && !in.would_sprint && in.sprint_speed > in.run_speed;
#else
        const bool may = true;
#endif
        if (b.catching && may && gap >= kStackedU) {
            b.slow = false;
            ++c.sprinted;
            out.sprint = true;
            return;
        }
        if (end_gap >= kCatchU) return;

        const bool ech_off = echelon_offset_[idx(bot)];
        const float slow_u = ech_off ? kEchelonSlowU : kSlowU;
        const float done_u = ech_off ? kEchelonDoneU : kDoneU;
        const float aim_u = ech_off ? kEchelonAimU : kAimU;
        if (end_gap < slow_u) b.slow = true;
        if (end_gap >= done_u) b.slow = false;
        if (!b.slow) return;
        const float want = f.speed - kGain * (aim_u - end_gap);
        const float speed = std::min(std::clamp(want, kMinShare * own, own), std::min(in.run_speed, own));
        const float cut = std::max(0.0f, 1.0f - speed / own);
#ifndef GAP_MUTANT_NO_LIMIT
        // Two steps ahead, in case the next one comes late
        if (std::max(b.lost_ms, lost_of(*pair, bot, ahead)) + cut * 100.0f > kBudgetMs) {
            if (!pair->spent) ++c.spent;
            pair->spent = true;
            b.slow = false;
            return;
        }
#endif
        b.cut = cut;
        b.behind = ahead;
        ++c.slowed;
        out.slow = true;
        out.speed = speed;
    }

    // Saves a plan. It has to be the last one made from the state as it is now. c: the counters it was made with.
    void apply(const Plan& s, Counters& c) noexcept {
        work_ = s.work;
        if (s.bot < 0) return;
#ifndef GAP_MUTANT_PLANS_FORGET_THE_CLEAR
        if (s.cleared) clear_all();
#endif
        if (s.emptied) {
            bots_[idx(s.bot)] = Bot{};
            paths_[idx(s.bot)] = Path{};
        } else {
            bots_[idx(s.bot)] = s.b;
        }
#ifndef GAP_MUTANT_PLANS_FORGET_PAIRS
        for (int i = 0; i < kMaxBots; ++i) {
            if (((s.touched >> i) & 1ull) != 0ull) pair_of(s.bot, i) = s.pairs[idx(i)];
        }
#endif
        last_id_ = s.last_id;
        c = s.c;
    }

    // Is it the same answer, and did it take the same work? Bit for bit.
    static bool same_answer(const Plan& a, const Plan& b) noexcept {
        return a.out.slow == b.out.slow && a.out.sprint == b.out.sprint &&
               std::bit_cast<std::uint32_t>(a.out.speed) == std::bit_cast<std::uint32_t>(b.out.speed) && a.work == b.work;
    }

    // For the stuck log, read-only: which approach this bot is second in, as a number that goes up with
    // each new approach. 0 if it is not second in one that is going on. Nothing decides by it.
    std::uint32_t approach(int bot) const noexcept {
        return valid(bot) && bots_[idx(bot)].live ? bots_[idx(bot)].approach : 0u;
    }

    // Death, spawn and disconnect of one bot.
    void clear(int bot, std::int32_t now_ms, Counters& c) noexcept {
        if (!valid(bot)) return;
        Work none{};                                       // not part of a step
        end_all(bot, End::kGone, now_ms, c, none);
        bots_[idx(bot)] = Bot{};
        paths_[idx(bot)] = Path{};
        echelon_offset_[idx(bot)] = false;
#ifndef GAP_MUTANT_A_SPAWN_KEEPS_OLD_PAIRS
        for (int i = 0; i < kMaxBots; ++i) {               // a new life: its old pairs do not delay a new approach
            if (i == bot) continue;
            Pair& p = pair_of(bot, i);
            const std::uint32_t count = p.count;           // so the next approach still rolls anew
            p = Pair{};
            p.count = count;
        }
#endif
    }

    // What the last step(), and the last set_route(), had to do. Read-only.
    const Work& work() const noexcept { return work_; }
    const Work& route_work() const noexcept { return route_work_; }

    // Relax slow-down threshold 135 u -> 85 u while laterally offset >= 38 u in echelon.
    void set_echelon_offset(int bot, bool on) noexcept {
        if (!valid(bot)) return;
        echelon_offset_[idx(bot)] = on;
    }

    // A round change or a map change
    void clear_all() noexcept {
        bots_.fill(Bot{});
        paths_.fill(Path{});
        pairs_.fill(Pair{});
        echelon_offset_.fill(false);
    }

    // For the tests: every saved value, in the same order as the old rule's (botnav_trade_gap_reference.hpp).
    template <class F> void each_value(F&& f) const {
        f(seed_);
        f(last_id_);
        for (std::size_t k = 0u; k < bots_.size(); ++k) {
            const Bot& b = bots_[k];
            each_value_of(b.live, b.in, paths_[k], b.on, b.along, f);
            f(b.speed);
            f(b.still_pos.x), f(b.still_pos.y), f(b.still_pos.z);
            f(b.still_ms), f(b.trouble_ms), f(b.slow), f(b.catching), f(b.catch_ms), f(b.cut), f(b.behind);
            f(b.lost_ms), f(b.lost_at), f(b.approach);
        }
        for (const Pair& p : pairs_) each_value_of(p, f);
    }

private:
    using Bot = detail::Bot;
    using Pair = detail::Pair;

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }
    static std::size_t idx(int bot) noexcept { return static_cast<std::size_t>(bot); }

    static float flat(const V3& a, const V3& b) noexcept {
        return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
    }

    static bool finite(const In& in) noexcept {
        return std::isfinite(in.pos.x) && std::isfinite(in.pos.y) && std::isfinite(in.pos.z) && std::isfinite(in.speed) &&
               std::isfinite(in.run_speed) && std::isfinite(in.sprint_speed) && std::isfinite(in.chance);
    }

    static std::size_t pair_index(int a, int b) noexcept { return idx(std::min(a, b)) * kMaxBots + idx(std::max(a, b)); }
    Pair& pair_of(int a, int b) noexcept { return pairs_[pair_index(a, b)]; }

    // What a plan sees: its own copies, or what is saved, or after a clear, nothing.
    const Bot& bot_of(const Plan& s, int i) const noexcept {
        if (i == s.bot) return s.b;
        return s.cleared ? detail::kNoBot : bots_[idx(i)];
    }
    const Path& path_of(const Plan& s, int i) const noexcept { return s.cleared ? detail::kNoPath : paths_[idx(i)]; }
    Way way_of(const Plan& s, int i) const noexcept {
        const Bot& b = bot_of(s, i);
        return Way{path_of(s, i), b.on, b.along};
    }
    const Pair& look(const Plan& s, int i) const noexcept {
        if (((s.touched >> i) & 1ull) != 0ull) return s.pairs[idx(i)];
        return s.cleared ? detail::kNoPair : pairs_[pair_index(s.bot, i)];
    }
    // The bot's pair with bot i, to change. It's copied the first time.
    Pair& touch(Plan& s, int i) const noexcept {
        Pair& p = s.pairs[idx(i)];
        if (((s.touched >> i) & 1ull) == 0ull) {
            p = s.cleared ? detail::kNoPair : pairs_[pair_index(s.bot, i)];
            s.touched |= 1ull << i;
        }
        return p;
    }

    static bool leads(const Pair& p, int bot, int other) noexcept { return p.low_leads == (bot < other); }

    static float& lost_of(Pair& p, int bot, int other) noexcept { return p.lost_ms[bot < other ? 0u : 1u]; }

    static void track(Bot& b, const Path& path, Work& w) noexcept {
        float at = 0.0f;
        b.on = b.in.moving && path.place(b.in.pos, b.along - kSampleU, b.along + 300.0f, 96.0f, at, w);
        if (b.on) b.along = at;
    }

    static bool mate(const Bot& a, const Bot& b, std::int32_t now_ms) noexcept {
        return b.live && now_ms >= b.in.now_ms && now_ms - b.in.now_ms <= kFreshMs && a.in.team == b.in.team &&
               a.in.moving && b.in.moving && now_ms - a.trouble_ms >= kCalmMs && now_ms - b.trouble_ms >= kCalmMs &&
               flat(a.in.pos, b.in.pos) <= kNearU &&
               std::fabs(a.in.pos.z - b.in.pos.z) <= kNearZ;
    }

    // How far along its route a bot is now. The bots step one after the other, so when one bot steps, the others'
    // places can be a step old. A runner covers 10 to 14 units in that time.
    static float along_now(const Bot& b, const Path& path, std::int32_t now_ms) noexcept {
#ifndef GAP_MUTANT_USES_OLD_PLACES
        const std::int32_t age = std::clamp(now_ms - b.in.now_ms, 0, kFreshMs);
        return std::min(b.along + b.in.speed * static_cast<float>(age) / 1000.0f, path.length());
#else
        (void)path;
        (void)now_ms;
        return b.along;
#endif
    }

    // How far the lower slot is ahead of the higher one: how much farther the higher one has to go
    float lead_low(const Plan& s, const Pair& p, int other, std::int32_t now_ms) const noexcept {
        const int lo = std::min(s.bot, other), hi = std::max(s.bot, other);
        return p.shift + along_now(bot_of(s, lo), path_of(s, lo), now_ms) -
               along_now(bot_of(s, hi), path_of(s, hi), now_ms);
    }

    // Compare the pair's routes every kTestMs, and when one of them is new. Starts an approach, or keeps one going.
    void compare(Plan& s, int other, Pair& p, std::int32_t now_ms) const noexcept {
        if (p.tested_ms >= 0 && now_ms >= p.tested_ms && now_ms - p.tested_ms < kTestMs) return;
        p.tested_ms = now_ms;
        ++s.work[kWorkPairs];
        const int lo = std::min(s.bot, other), hi = std::max(s.bot, other);
        const Way l = way_of(s, lo);
        const Way h = way_of(s, hi);
        const bool going_on = p.live && !p.over && now_ms - p.shared_ms <= kNewMs;
        // The front one's next 400 units count. A bot can look shared when it is really behind, so check the order too.
        float shift = 0.0f, reach = 0.0f;
        const float ahead = along_now(bot_of(s, lo), l.path, now_ms) - along_now(bot_of(s, hi), h.path, now_ms);
        bool shared = shared_ahead(l, h, going_on, shift, reach, s.work) && shift + ahead >= -kLevelU;
        const bool low_front = shared;
        if (!shared) {
            shared = shared_ahead(h, l, going_on, shift, reach, s.work) && shift - ahead >= -kLevelU;
            shift = -shift;
        }
        if (!shared) return;
        const float lead = shift + ahead;                  // how far the lower slot is ahead
        if (!going_on) {
            if (p.live && now_ms - (p.over ? p.over_ms : p.shared_ms) < kNewMs) return;
            if (std::fabs(lead) > kGapHi) return;          // far enough apart already
            const std::uint32_t count = p.count + 1u;
            p = Pair{};
            p.count = count;
            p.tested_ms = now_ms;
            p.live = true;
            p.id = ++s.last_id;
#ifndef GAP_MUTANT_HIGHER_SLOT_LEADS
            p.low_leads = lead >= -kLevelU;
#else
            p.low_leads = lead > kLevelU;
#endif
        }
        p.shift = shift;
        p.low_front = low_front;
        p.reach_end = (low_front ? l.along : h.along) + reach;
        p.placed = true;
        p.shared_ms = now_ms;
    }

    static void note_order(Pair& p, float gap, std::int32_t now_ms, Counters& c) noexcept {
        if (gap >= -kSwapU) {
            p.ahead_ms = -1;
            return;
        }
        if (p.ahead_ms < 0) p.ahead_ms = now_ms;
#ifdef GAP_MUTANT_NEVER_SWAPS
        (void)c;
#else
#ifndef GAP_MUTANT_SWAPS_AT_ONCE
        if (now_ms - p.ahead_ms < kSwapMs) return;
#endif
        p.low_leads = !p.low_leads;                        // the roll stays
        p.ahead_ms = -1;
        ++c.swaps;
#endif
    }

    void roll(Plan& s, int ahead, Pair& p) const noexcept {
#ifndef GAP_MUTANT_ROLLS_EVERY_STEP
        if (p.rolled) return;
#endif
        std::uint64_t x = seed_ ^ (static_cast<std::uint64_t>(std::min(s.bot, ahead)) << 40u) ^
                          (static_cast<std::uint64_t>(std::max(s.bot, ahead)) << 32u) ^ p.count;
#ifdef GAP_MUTANT_ROLLS_EVERY_STEP
        x ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(s.b.in.now_ms)) << 8u;
#endif
        x += 0x9E3779B97F4A7C15ull;                        // splitmix64
        x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
        x ^= x >> 31u;
        const float r = static_cast<float>(x >> 40u) / static_cast<float>(1u << 24u);  // 0 to under 1
        if (!p.rolled) ++s.c.approaches;
        p.rolled = true;
#ifndef GAP_MUTANT_IGNORES_THE_CHANCE
        p.allowed = r < std::clamp(s.b.in.chance, 0.0f, 1.0f);
#else
        p.allowed = r < 2.0f + std::fabs(s.b.in.chance);
#endif
        if (p.allowed) ++s.c.allowed;
    }

    static void end(Pair& p, End why, std::int32_t now_ms, Counters& c) noexcept {
        if (!p.live) return;
        if (!p.over && p.rolled) ++c.ended[static_cast<std::size_t>(why)];
        p.over = true;
        p.over_ms = now_ms;
    }

    // In a plan. A pair that isn't live stays as it is, so it isn't copied.
    void end_all(Plan& s, End why, std::int32_t now_ms) const noexcept {
        s.work[kWorkEnds] += static_cast<std::uint32_t>(kMaxBots - 1);
        for (int i = 0; i < kMaxBots; ++i) {
            if (i != s.bot && look(s, i).live) end(touch(s, i), why, now_ms, s.c);
        }
        s.b.slow = false;
        s.b.catching = false;
    }

    void end_led(Plan& s, End why, std::int32_t now_ms) const noexcept {
        s.work[kWorkEnds] += static_cast<std::uint32_t>(kMaxBots - 1);
        for (int i = 0; i < kMaxBots; ++i) {
            if (i == s.bot) continue;
            const Pair& p = look(s, i);
            if (p.live && leads(p, s.bot, i)) end(touch(s, i), why, now_ms, s.c);
        }
    }

    // On what is saved, for clear() and set_route()
    void end_all(int bot, End why, std::int32_t now_ms, Counters& c, Work& w) noexcept {
        w[kWorkEnds] += static_cast<std::uint32_t>(kMaxBots - 1);
        for (int i = 0; i < kMaxBots; ++i) {
            if (i != bot) end(pair_of(bot, i), why, now_ms, c);
        }
        bots_[idx(bot)].slow = false;
        bots_[idx(bot)].catching = false;
    }

    void end_led(int bot, End why, std::int32_t now_ms, Counters& c, Work& w) noexcept {
        w[kWorkEnds] += static_cast<std::uint32_t>(kMaxBots - 1);
        for (int i = 0; i < kMaxBots; ++i) {
            if (i != bot && leads(pair_of(bot, i), bot, i)) end(pair_of(bot, i), why, now_ms, c);
        }
    }

    // Is the new route the old one from where the bot is? Compared up to 400 units, or to the end of the shorter one.
    static bool same_way(const Way& old, const Path& now, Work& w) noexcept {
        if (!old.on || now.n < 2u) return false;
        const float want = std::min({kSharedU, old.path.length() - old.along, now.length()});
        if (want < 2.0f * kSampleU) return false;
        float before = old.along - kSampleU, at = 0.0f;
        for (float u = 0.0f; u <= want; u += kSampleU) {
            if (!old.path.place(now.at(u), before, before + 3.0f * kSampleU, kSameU, at, w)) return false;
            before = at;
        }
        return true;
    }

    template <class F>
    static void each_value_of(bool live, const In& in, const Path& path, bool on, float along, F& f) {
        f(live);
        f(in.now_ms), f(in.alive), f(in.teambased), f(in.team), f(in.pos.x), f(in.pos.y), f(in.pos.z), f(in.speed);
        f(in.moving), f(in.walking), f(in.sees_enemy), f(in.urgent), f(in.health), f(in.run_speed), f(in.sprint_speed);
        f(in.would_sprint), f(in.may_sprint), f(in.chance);
        f(path.n), f(path.small);
        for (std::size_t i = 0u; i < path.n; ++i) {
            f(path.p[i].x), f(path.p[i].y), f(path.p[i].z), f(path.s[i]);
        }
        f(on), f(along);
    }
    template <class F> static void each_value_of(const Pair& p, F& f) {
        f(p.live), f(p.over), f(p.low_leads), f(p.rolled), f(p.allowed), f(p.placed), f(p.shift), f(p.shared_ms);
        f(p.tested_ms), f(p.over_ms), f(p.ahead_ms), f(p.id), f(p.low_front), f(p.reach_end), f(p.lost_ms[0]);
        f(p.lost_ms[1]), f(p.spent), f(p.count);
    }

    std::uint64_t seed_ = 0u;
    std::uint32_t last_id_ = 0u;
    std::array<Bot, static_cast<std::size_t>(kMaxBots)> bots_{};
    std::array<Path, static_cast<std::size_t>(kMaxBots)> paths_{};
    std::array<Pair, static_cast<std::size_t>(kMaxBots) * kMaxBots> pairs_{};
    std::array<bool, static_cast<std::size_t>(kMaxBots)> echelon_offset_{};
    Path fresh_path_{};
    Plan scratch_{};               // step()'s
    Work work_{};
    Work route_work_{};
};

}  // namespace botgap
