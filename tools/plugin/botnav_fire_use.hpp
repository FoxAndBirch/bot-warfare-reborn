#pragma once
// One bot's use of low cover on its way to a goal (combines botnav_fire_spot.hpp search and post state).
//
// Pure engine-free logic.
//
//   decide()  at each of the brain's decisions, after it has picked its normal goal. Without a spot, it searches, and
//             sets off if it finds one. With one, it checks whether to stay.
//   step()    once per body step: what the bot does at the spot (Post, with rule B1).
//
// While active(), the caller gives the mover spot() with kSpotRadius and looks at enemy(). Post's answer sets the
// stance: kAway as today, kHidden crouched, kUp standing. The normal goal stays the bot's goal, and arriving at the spot
// is not arriving there. After kLeave, or once active() is false, it goes on to its normal goal.
//
// WHEN A SPOT ENDS (End): after two empty appearances, a hit while crouched, or 14 s without an enemy (Post's rules).
// Also if the normal goal changes, if it becomes urgent, if the way fails or takes over 6 s, if the enemy place has moved
// more than 64 units and the spot is no longer good for it, or if the bot dies. A spot that was checked against a
// sighting is only checked again for another sighting: once the sighting is over 2 s old, the enemy place is its area's
// opening, and that says less about where the enemy is. B1 also applies here: a new normal
// goal waits until an appearance has lasted 1 s or has ended for an allowed reason. An urgent goal is a protected action,
// so it doesn't wait. No new search starts for 8 s after a spot.
//
// FAIRNESS: the enemy places come from enemy_place() (the belief only). sees_enemy is what this bot really sees.
// Nothing else about enemies may be passed in.
//
// The switch is bots_fire_spots, off by default. Nothing includes this yet.
#include "botnav_fire_spot.hpp"

namespace botfire {

// My starting values. Calibration may change them.
constexpr float kSpotRadius = 8.0f;               // the mover's goal radius at a spot: it was checked at one point
constexpr std::int32_t kAgainMs = 8000;           // after a spot, until the next search
constexpr std::int32_t kWayMs = 6000;             // the longest way to a spot

enum class End : std::uint8_t {
    kNone = 0, kEmpty, kHit, kTime, kGoal, kUrgent, kBadWay, kLate, kMoved, kDead
};
constexpr std::size_t kEnds = 10u;

struct UseCounters {
    std::uint64_t set_off = 0u;                   // spots it went to
    std::uint64_t seen_on_way = 0u;               // ... and saw an enemy before it got there (today's mover may stop it)
    std::uint64_t waited_b1 = 0u;                 // decisions in which a new normal goal had to wait for B1
    std::array<std::uint64_t, kEnds> ended{};     // by End
};

struct DecideIn {
    std::int32_t now_ms = 0;
    bool may = false;          // it qualifies, is on its way to a normal goal (or waits for an enemy) and sees no enemy
    bool urgent = false;       // its normal goal is urgent or must-do, or it has a shield or carries something
    std::uint32_t goal = 0u;   // its normal goal: the same number means the same goal
    bool bad_path = false;     // the mover can't get to the spot
    std::uint32_t seed = 0u;   // only varies how long it stays down
};

class Use {
public:
    bool active() const noexcept { return post_.active(); }
    bool arrived() const noexcept { return post_.arrived(); }
    bool searching() const noexcept { return search_.running(); }
    Phase phase() const noexcept { return post_.phase(); }     // kAway without a spot
    const V3& spot() const noexcept { return spot_; }
    const Enemy& enemy() const noexcept { return enemy_; }     // that the spot was last checked against
    std::uint32_t number() const noexcept { return number_; }  // goes up by 1 for each spot
    End last_end() const noexcept { return end_; }

    // At spawn, disconnect, and a round or map change. The number goes on, so no two spots share one.
    void clear() noexcept {
        const std::uint32_t n = number_;
        *this = Use{};
        number_ = n;
    }

    // points(enemy, out): up to kMaxPoints candidate points, nearest first. settle, room and line: as for Search.
    template <class PointsFn, class SettleFn, class RoomFn, class LineFn>
    void decide(const DecideIn& in, const Enemy& enemy, PointsFn&& points, SettleFn&& settle, RoomFn&& room, LineFn&& line,
                UseCounters& u, Counters& c) {
        if (active()) {
            stay(in, enemy, room, line, u, c);
            return;
        }
#ifndef FIRE_MUTANT_NO_PAUSE
        const bool rested = in.now_ms >= next_ms_;
#else
        const bool rested = true;
#endif
        const bool go = in.may && !in.urgent && rested && enemy.source != Source::kNone;
#ifndef FIRE_MUTANT_SEARCHES_ON
        if (search_.running() && (!go || in.goal != goal_)) {
            V3 none{};
            search_.step(Enemy{}, room, line, none, c);  // without an enemy place, it ends and asks nothing
        }
#endif
        if (!go) return;
        if (!search_.running()) {
            if (!search_.ready(in.now_ms)) return;
            std::array<V3, kMaxPoints> pts{};
            const std::size_t n = std::min(points(enemy, pts), kMaxPoints);
            goal_ = in.goal;
            if (n == 0u || !search_.start(pts.data(), n, enemy, in.now_ms, settle, c)) return;
        }
        V3 at{};
        if (search_.step(enemy, room, line, at, c) != Found::kSpot) return;
        spot_ = at;
        enemy_ = enemy;
        goal_ = in.goal;
        set_ms_ = in.now_ms;
        seen_ = false;
        end_ = End::kNone;
        ++number_;
        ++u.set_off;
        post_.go(in.seed + number_);
    }

    Phase step(const PostIn& in, UseCounters& u, Counters& c) {
        if (!active()) return Phase::kAway;
        if (!in.alive) {
            stop(End::kDead, in.now_ms, u);
            return Phase::kAway;
        }
        if (!post_.arrived() && in.sees_enemy && !seen_) {
            seen_ = true;
            ++u.seen_on_way;
        }
        const Phase p = post_.step(in, c);
        if (p == Phase::kLeave) {
            const Left why = post_.left();
            stop(why == Left::kHit ? End::kHit : why == Left::kTime ? End::kTime : End::kEmpty, in.now_ms, u);
        }
        return p;
    }

    // For the caller's own reasons, a death for example
    void stop(End why, std::int32_t now_ms, UseCounters& u) noexcept {
        if (!active()) return;
        ++u.ended[static_cast<std::size_t>(why)];
        end_ = why;
        next_ms_ = now_ms + kAgainMs;
        post_.stop();
    }

private:
    template <class RoomFn, class LineFn>
    void stay(const DecideIn& in, const Enemy& enemy, RoomFn&& room, LineFn&& line, UseCounters& u, Counters& c) {
#ifndef FIRE_MUTANT_URGENT_WAITS
        if (in.urgent) return stop(End::kUrgent, in.now_ms, u);
#endif
        if (in.goal != goal_) {
#ifndef FIRE_MUTANT_GOAL_CHANGE_BREAKS_B1
            if (post_.too_short(in.now_ms)) {
                ++u.waited_b1;
                return;
            }
#endif
            return stop(End::kGoal, in.now_ms, u);
        }
        if (post_.away() && in.bad_path) return stop(End::kBadWay, in.now_ms, u);
#ifndef FIRE_MUTANT_WALKS_FOR_EVER
        if (!post_.arrived() && in.now_ms - set_ms_ >= kWayMs) return stop(End::kLate, in.now_ms, u);
#endif
#ifndef FIRE_MUTANT_KEEPS_A_BAD_SPOT
#ifndef FIRE_MUTANT_AN_AREA_BEATS_A_SIGHTING
        const bool as_good = enemy.source == Source::kSighting || enemy_.source == Source::kOpening;
#else
        const bool as_good = true;
#endif
        if (post_.crouched() && enemy.source != Source::kNone && as_good && dist(enemy.feet, enemy_.feet) > kEnemyMovedU) {
            const Found f = search_.recheck(spot_, enemy, in.now_ms, room, line, c);
            if (f == Found::kNone) return stop(End::kMoved, in.now_ms, u);
            if (f == Found::kSpot) enemy_ = enemy;
        }
#else
        (void)enemy;
        (void)room;
        (void)line;
        (void)c;
#endif
    }

    Search search_;
    Post post_;
    V3 spot_{};
    Enemy enemy_{};
    std::uint32_t goal_ = 0u;          // the normal goal of the running search, or of the spot
    std::uint32_t number_ = 0u;
    std::int32_t set_ms_ = 0;
    std::int32_t next_ms_ = 0;
    bool seen_ = false;
    End end_ = End::kNone;
};

}  // namespace botfire
