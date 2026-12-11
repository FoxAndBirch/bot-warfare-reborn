#pragma once
// Low cover to fight from (tactical low-cover spot selection).
//
// Pure logic, no engine calls, so fire_spot_selftest.py can run it offline. LOW COVER is a place where a crouched bot is
// hidden from the enemy, and the same bot standing there has a clear shot. Two parts:
//
// Search  looks at up to 8 points, with at most 24 lines. The caller gives the points, nearest first.
//   First it asks where the mover would really stop (settle). Only that place is checked and returned.
//   Quick pass, 2 lines a point: the crouched head is hidden, and the standing eye sees the enemy's head.
//   Then the best two get up to 4 more each: crouched chest and pelvis hidden, and at least one shoulder hidden.
//   An Unknown line (a trace that failed or started inside something) never counts as hidden or as clear.
//   It can stop when the frame has no lines left, and go on later. If the enemy place has moved more than 64 units
//   since it began, it starts again. One search every 2 s a bot, and a recheck of an old spot counts as part of it.
//
// Post    what a bot does at the spot: it hides crouched, stands up, and fights. If it sees an enemy while it hides,
//         it stands up at once (the crouch on arrival ends with a target in any case).
//   B1, NO BAIT PEEKS: once it stands up, it stays up for at least 1 s. It goes back down sooner only if its target
//   died or was lost, it was hit, it must reload, or a protected action began. After two appearances without seeing
//   an enemy, it leaves the spot.
//
// ENEMY PLACES (section 4.2): choose_enemy() takes only what the belief allows: a sighting up to 2 s old, or else the
// opening of the strongest believed area with at least 0.25 enemies expected. enemy_place() gets both from the belief.
// No input of either is a hidden enemy's place.
//
// The caller keeps a protected action's own stance and pace: Post only says what the bot would do otherwise.
//
// The switch is bots_fire_spots, off by default. Only botnav_fire_use.hpp includes this.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace botfire {

// From the plan
constexpr std::size_t kMaxPoints = 8u;
constexpr std::uint32_t kQuickLines = 2u;         // a point
constexpr std::size_t kBest = 2u;
constexpr std::uint32_t kDeepLines = 4u;          // a point
constexpr std::uint32_t kMaxLines = 24u;
constexpr std::int32_t kSearchMs = 2000;
constexpr std::uint32_t kRecheckLines = 2u;
constexpr std::int32_t kSightingMs = 2000;
constexpr float kBelievedMin = 0.25f;
constexpr std::int32_t kSameSightingsMs = 1000;   // sightings this close to the newest one count as equally new
constexpr std::int32_t kUpMinMs = 1000;
constexpr int kEmptyUps = 2;

// Heights above the feet. The first two are live cover's, and the other crouched ones are my choice.
constexpr float kCrouchHeadZ = 44.0f;
constexpr float kCrouchChestZ = 28.0f;
constexpr float kCrouchPelvisZ = 16.0f;
constexpr float kCrouchShoulderZ = 36.0f;
constexpr float kShoulderU = 9.0f;                // to each side of the line to the enemy
constexpr float kStandEyeZ = 60.0f;               // the enemy's eye, and the bot's when it shoots
constexpr float kEnemyHeadZ = 60.0f;

// My starting values. Calibration may change them.
constexpr float kEnemyMovedU = 64.0f;
constexpr float kSettleMoveU = 48.0f;             // a point that settles farther away than this is another place
constexpr float kSameSpotU = 24.0f;               // two points that settle this close are one
constexpr std::int32_t kHideMs = 900;             // crouched before it stands up, plus up to as long again
constexpr std::int32_t kLookMs = 1600;            // standing without seeing an enemy
constexpr std::int32_t kLostMs = 1000;            // out of sight for this long, a target is lost
constexpr std::int32_t kStayMs = 14000;           // the longest stay without an enemy seen
static_assert(kLookMs >= kUpMinMs, "an appearance lasts at least 1 s");

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

inline float dist(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline V3 up(const V3& p, float z) noexcept { return V3{p.x, p.y, p.z + z}; }

// ---- The enemy place
enum class Source : std::uint8_t { kNone = 0, kSighting = 1, kOpening = 2 };

struct Enemy {
    Source source = Source::kNone;
    V3 feet{};
};

// sighting: the last admitted one, if any. opening: a fixed point at the opening of the strongest believed area.
inline Enemy choose_enemy(bool has_sighting, const V3& seen_feet, std::int32_t seen_age_ms, float believed,
                          bool has_opening, const V3& opening) noexcept {
#ifndef FIRE_MUTANT_OLD_SIGHTING
    const bool fresh = seen_age_ms >= 0 && seen_age_ms <= kSightingMs;
#else
    const bool fresh = true;
    (void)seen_age_ms;
#endif
    if (has_sighting && fresh && finite(seen_feet)) return Enemy{Source::kSighting, seen_feet};
#ifndef FIRE_MUTANT_WEAK_BELIEF
    if (!(believed >= kBelievedMin)) return Enemy{};
#else
    (void)believed;
#endif
    if (has_opening && finite(opening)) return Enemy{Source::kOpening, opening};
    return Enemy{};
}

// The enemy place for a bot, from its side's belief and nothing else. FAIRNESS: an enemy's live place can't get in here.
// Keep this invariant at all call sites.
//   belief: last_sighting(ctx, enemy) gives ok, seen_ms and feet (where that enemy was seen), and
//     expected_enemies(ctx, area) the number of enemies expected in an area.
//   opening(enemy's area, own area, out): where an enemy there would come into view, a fixed point on the map. False if
//     there is none.
// The sighting is the newest one. Of those at most 1 s older than it, it is the nearest to the bot, as in live cover.
// The area is the one with the most enemies expected, or the lowest number if several are equal. If that one has no
// opening, there is no place: it doesn't take the next one.
template <class Belief, class OpeningFn>
Enemy enemy_place(const Belief& belief, int ctx, int enemies, int areas, int own_area, const V3& me, std::int32_t now_ms,
                  OpeningFn&& opening) {
    if (ctx < 0) return Enemy{};
    std::int32_t newest = -1;
    for (int e = 0; e < enemies; ++e) {
        const auto q = belief.last_sighting(ctx, e);
#ifndef FIRE_MUTANT_FUTURE_SIGHTING
        if (q.ok && q.seen_ms <= now_ms) newest = std::max(newest, q.seen_ms);
#else
        if (q.ok) newest = std::max(newest, q.seen_ms);
#endif
    }
    V3 seen{};
    std::int32_t seen_ms = -1;
    float best = 0.0f;
    for (int e = 0; newest >= 0 && e < enemies; ++e) {
        const auto q = belief.last_sighting(ctx, e);
        if (!q.ok || q.seen_ms > newest) continue;
#ifndef FIRE_MUTANT_NEAREST_OLD_SIGHTING
        if (newest - q.seen_ms > kSameSightingsMs) continue;
#endif
        const V3 at{q.feet.x, q.feet.y, q.feet.z};
        const float d = dist(at, me);
        if (seen_ms < 0 || d < best) {
            best = d;
            seen = at;
            seen_ms = q.seen_ms;
        }
    }
    int area = -1;
    float most = 0.0f;
    for (int z = 0; z < areas; ++z) {
        const float n = belief.expected_enemies(ctx, static_cast<std::uint8_t>(z));
        if (n > most) {
            most = n;
            area = z;
        }
    }
    V3 at{};
    bool open = area >= 0 && opening(area, own_area, at);
#ifdef FIRE_MUTANT_NEXT_BEST_AREA
    for (int z = 0; !open && z < areas; ++z) {
        const float n = belief.expected_enemies(ctx, static_cast<std::uint8_t>(z));
        open = n >= kBelievedMin && opening(z, own_area, at);
        if (open) most = n;
    }
#endif
    return choose_enemy(seen_ms >= 0, seen, seen_ms >= 0 ? now_ms - seen_ms : -1, most, open, at);
}

// ---- The search
enum class Line : std::uint8_t { kOpen = 0, kBlocked = 1, kUnknown = 2 };

// What a line is for: could the enemy see the spot (kHide), or could the bot shoot from it (kLook)? Both go from the one
// who looks. A line function can take it as its first argument. One without it still works.
enum class LineKind : std::uint8_t { kHide = 0, kLook = 1 };
#ifndef FIRE_MUTANT_SHOT_LINE_COUNTS_AS_HIDING
constexpr LineKind kShotLine = LineKind::kLook;
#else
constexpr LineKind kShotLine = LineKind::kHide;
#endif

template <class LineFn>
Line ask_line(LineFn& line, LineKind kind, const V3& from, const V3& to) {
    if constexpr (std::is_invocable_v<LineFn&, LineKind, const V3&, const V3&>) {
        return line(kind, from, to);
    } else {
        (void)kind;
        return line(from, to);
    }
}
enum class Found : std::uint8_t { kNone = 0, kSpot = 1, kWait = 2 };  // kWait: no lines left in this frame

struct Counters {
    std::uint64_t searches = 0u;                  // started
    std::uint64_t restarts = 0u;                  // the enemy place moved during one
    std::uint64_t lines = 0u;
    std::uint64_t waits = 0u;                     // steps that had to stop for lack of lines
    std::array<std::uint64_t, 3> found{};         // by Source
    std::array<std::uint64_t, 3> none{};          // by Source
    std::uint64_t rechecks = 0u;
    std::uint64_t recheck_bad = 0u;
    std::uint64_t settled_away = 0u;              // points dropped because the mover would stop somewhere else
    std::uint32_t most_lines = 0u;                // the most one search used
    // At the spot
    std::uint64_t arrivals = 0u;
    std::uint64_t ups = 0u;
    std::uint64_t ups_seen = 0u;                  // ... with an enemy seen
    std::uint64_t ups_short = 0u;                 // ... under 1 s, for an allowed reason
    std::uint64_t left_empty = 0u;                // left after two appearances without an enemy
    std::uint64_t left_hit = 0u;                  // left because it was hit while crouched
    std::uint64_t left_time = 0u;
};

class Search {
public:
    // Start with up to kMaxPoints points, nearest first. False, and nothing changes, if one started under 2 s ago.
    // settle(point, out): where the mover would really stop for this point, or false if it can't get there.
    template <class SettleFn>
    bool start(const V3* pts, std::size_t count, const Enemy& enemy, std::int32_t now_ms, SettleFn&& settle, Counters& c) {
        if (enemy.source == Source::kNone || !finite(enemy.feet)) return false;
#ifndef FIRE_MUTANT_SEARCHES_TOO_OFTEN
        if (!ready(now_ms)) return false;
#endif
        started_ = true;
        start_ms_ = now_ms;
        lines_ = 0u;
        enemy_ = enemy;
        n_ = 0u;
#ifndef FIRE_MUTANT_TAKES_ANY_NUMBER
        count = std::min(count, kMaxPoints);
#else
        count = std::min(count, pts_.size());
#endif
        for (std::size_t i = 0; i < count; ++i) {
            V3 at = pts[i];
            if (!finite(at)) continue;
#ifndef FIRE_MUTANT_CHECKS_BEFORE_SETTLING
            V3 stop{};
            if (!settle(pts[i], stop) || !finite(stop) || dist(stop, pts[i]) > kSettleMoveU) {
                ++c.settled_away;
                continue;
            }
            at = stop;
#else
            (void)settle;
#endif
            bool twice = false;
            for (std::size_t k = 0; k < n_; ++k) twice = twice || dist(pts_[k], at) < kSameSpotU;
            if (!twice) pts_[n_++] = at;
        }
        begin();
        ++c.searches;
        return true;
    }

    bool running() const noexcept { return running_; }
    // May a search start now? Not under 2 s after the last start.
    bool ready(std::int32_t now_ms) const noexcept {
        return !started_ || now_ms < start_ms_ || now_ms - start_ms_ >= kSearchMs;
    }
    const Enemy& enemy() const noexcept { return enemy_; }

    // Go on with it. room(n): may n more lines be asked in this frame? line(from, to): the answer. kWait: call again
    // later. Otherwise the search is over.
    template <class RoomFn, class LineFn>
    Found step(const Enemy& now, RoomFn&& room, LineFn&& line, V3& out, Counters& c) {
        if (!running_) return Found::kNone;
        if (now.source == Source::kNone) return finish(Found::kNone, c);
        if (now.source != enemy_.source || dist(now.feet, enemy_.feet) > kEnemyMovedU) {
            // What it knows is about another place now. The lines it already used still count.
            ++c.restarts;
            enemy_ = now;
            begin();
        }
        const auto ask = [&](LineKind kind, const V3& a, const V3& b) {
            ++lines_;
            ++c.lines;
            return ask_line(line, kind, a, b);
        };
        const V3 eye = up(enemy_.feet, kStandEyeZ);
        for (; next_ < n_ && n_best_ < kBest; ++next_) {  // nearest first, so the first two that pass are the best two
            if (!may(kQuickLines, room)) return pause(c);
            const V3& p = pts_[next_];
            if (!hides(ask(LineKind::kHide, eye, up(p, kCrouchHeadZ)))) continue;
#ifndef FIRE_MUTANT_NO_SHOT_CHECK
            if (ask(kShotLine, up(p, kStandEyeZ), up(enemy_.feet, kEnemyHeadZ)) != Line::kOpen) continue;
#endif
            best_[n_best_++] = next_;
        }
        for (; deep_ < n_best_; ++deep_) {
            if (!may(kDeepLines, room)) return pause(c);
            const V3& p = pts_[best_[deep_]];
            if (!hides(ask(LineKind::kHide, eye, up(p, kCrouchChestZ))) ||
                !hides(ask(LineKind::kHide, eye, up(p, kCrouchPelvisZ)))) continue;
            const float dx = enemy_.feet.x - p.x, dy = enemy_.feet.y - p.y;
            const float flat = std::sqrt(dx * dx + dy * dy);
            if (!(flat > 1.0f)) continue;
            const float sx = -dy / flat * kShoulderU, sy = dx / flat * kShoulderU;
            const V3 at = up(p, kCrouchShoulderZ);
#ifndef FIRE_MUTANT_SKIPS_SHOULDERS
            if (!hides(ask(LineKind::kHide, eye, V3{at.x + sx, at.y + sy, at.z})) &&
                !hides(ask(LineKind::kHide, eye, V3{at.x - sx, at.y - sy, at.z}))) {
                continue;
            }
#else
            (void)sx;
            (void)sy;
            (void)at;
#endif
            out = p;
            return finish(Found::kSpot, c);
        }
        return finish(Found::kNone, c);
    }

    // Before an old spot is used again: is the crouched head still hidden, and the standing shot still clear? Two
    // lines, counted as part of the newest search. kWait if there is no room for them. The lines are not asked if
    // this bot's search has none left, and then the answer is kNone: an unchecked spot is never used.
    template <class RoomFn, class LineFn>
    Found recheck(const V3& spot, const Enemy& enemy, std::int32_t now_ms, RoomFn&& room, LineFn&& line, Counters& c) {
        if (enemy.source == Source::kNone || !finite(spot)) return Found::kNone;
        if (!running_ && ready(now_ms)) {
            started_ = true;                      // the search before it is over, so this is a new one
            start_ms_ = now_ms;
            lines_ = 0u;
        }
#ifndef FIRE_MUTANT_OLD_SPOT_UNCHECKED
        if (lines_ + kRecheckLines > kMaxLines) return Found::kNone;
        if (!room(kRecheckLines)) {
            ++c.waits;
            return Found::kWait;
        }
        ++c.rechecks;
        lines_ += kRecheckLines;
        c.lines += kRecheckLines;
        c.most_lines = std::max(c.most_lines, lines_);
        const bool good =
            hides(ask_line(line, LineKind::kHide, up(enemy.feet, kStandEyeZ), up(spot, kCrouchHeadZ))) &&
            ask_line(line, kShotLine, up(spot, kStandEyeZ), up(enemy.feet, kEnemyHeadZ)) == Line::kOpen;
        if (!good) ++c.recheck_bad;
        return good ? Found::kSpot : Found::kNone;
#else
        (void)room;
        (void)line;
        (void)c;
        return Found::kSpot;
#endif
    }

private:
    void begin() noexcept {
        next_ = deep_ = n_best_ = 0u;
        running_ = true;
    }

    // Only a blocked line hides. Unknown never does.
    static bool hides(Line l) noexcept {
#ifndef FIRE_MUTANT_UNKNOWN_HIDES
        return l == Line::kBlocked;
#else
        return l != Line::kOpen;
#endif
    }

    template <class RoomFn>
    bool may(std::uint32_t n, RoomFn&& room) {
        full_ = false;
#ifndef FIRE_MUTANT_NO_LINE_LIMIT
        if (lines_ + n > kMaxLines) {
            full_ = true;                         // not a wait: this search is over
            return false;
        }
#endif
        return room(n);
    }

    Found pause(Counters& c) noexcept {
        if (full_) return finish(Found::kNone, c);
        ++c.waits;
        return Found::kWait;
    }

    Found finish(Found f, Counters& c) noexcept {
        running_ = false;
        c.most_lines = std::max(c.most_lines, lines_);
        ++(f == Found::kSpot ? c.found : c.none)[static_cast<std::size_t>(enemy_.source)];
        return f;
    }

    bool started_ = false;
    bool running_ = false;
    bool full_ = false;
    std::int32_t start_ms_ = 0;
    std::uint32_t lines_ = 0u;                    // since the last start, restarts and rechecks included
    Enemy enemy_{};
    std::array<V3, 2u * kMaxPoints> pts_{};
    std::size_t n_ = 0u;
    std::size_t next_ = 0u;
    std::array<std::size_t, kBest> best_{};
    std::size_t n_best_ = 0u;
    std::size_t deep_ = 0u;
};

// ---- At the spot
enum class Phase : std::uint8_t { kAway = 0, kHidden = 1, kUp = 2, kLeave = 3 };
enum class Left : std::uint8_t { kNotYet = 0, kEmpty = 1, kHit = 2, kTime = 3 };  // why it left

struct PostIn {
    std::int32_t now_ms = 0;
    bool alive = false;
    bool at_spot = false;              // standing or crouching at it, as the mover reports it
    bool sees_enemy = false;           // a target it can see now
    bool target_dead = false;          // the target it fought died since the last step
    bool must_reload = false;
    bool protected_action = false;     // a link, ladder, mantle, jump, knife rush, shield, plant or defuse
    int health = 100;
};

class Post {
public:
    // Going to a new spot. seed only varies how long it stays down.
    void go(std::uint32_t seed) noexcept {
        *this = Post{};
        active_ = true;
        seed_ = seed;
    }

    void stop() noexcept { *this = Post{}; }
    bool active() const noexcept { return active_; }
    Phase phase() const noexcept { return phase_; }
    bool away() const noexcept { return phase_ == Phase::kAway; }
    bool crouched() const noexcept { return phase_ == Phase::kHidden; }
    bool arrived() const noexcept { return arrived_; }  // at least once
    Left left() const noexcept { return left_; }
    // It stands, and for less than 1 s so far (rule B1)
    bool too_short(std::int32_t now_ms) const noexcept { return phase_ == Phase::kUp && now_ms - up_ms_ < kUpMinMs; }

    // Once per body step. kAway: still on the way, with today's behaviour. kHidden: crouch. kUp: stand. kLeave: the
    // spot is done with, and the caller picks another goal.
    Phase step(const PostIn& in, Counters& c) noexcept {
        if (!active_ || !in.alive) {
            stop();
            return Phase::kAway;
        }
        const bool hit = known_ && in.health < health_;
        health_ = in.health;
        known_ = true;
        if (phase_ == Phase::kLeave) return phase_;
        if (in.sees_enemy) seen_ms_ = in.now_ms;
        if (arrived_ && phase_ != Phase::kUp && in.now_ms - std::max(arrived_ms_, seen_ms_) >= kStayMs) {
            return leave(c.left_time, Left::kTime);
        }
        if (phase_ == Phase::kHidden && !in.at_spot) phase_ = Phase::kAway;  // pushed off it: walk back
        if (phase_ == Phase::kAway) {
            if (!in.at_spot) return phase_;
            if (!arrived_) {
                arrived_ = true;
                arrived_ms_ = in.now_ms;
                ++c.arrivals;
            }
            hide(in.now_ms);
            return phase_;
        }
        if (phase_ == Phase::kHidden) {
            if (hit) return leave(c.left_hit, Left::kHit);
#ifndef FIRE_MUTANT_HIDES_FROM_A_FIGHT
            const bool up_now = in.sees_enemy || in.now_ms >= up_at_ms_;
#else
            const bool up_now = in.now_ms >= up_at_ms_;
#endif
            if (in.protected_action || in.must_reload || !up_now) return phase_;
            phase_ = Phase::kUp;
            up_ms_ = in.now_ms;
            seen_this_up_ = false;
            ++c.ups;
            return phase_;
        }
        // Up
        if (in.sees_enemy && !seen_this_up_) {
            seen_this_up_ = true;
            ++c.ups_seen;
        }
        const std::int32_t for_ms = in.now_ms - up_ms_;
        const bool lost = seen_this_up_ && in.now_ms - seen_ms_ >= kLostMs;
        const bool allowed = in.target_dead || lost || hit || in.must_reload || in.protected_action;
#ifndef FIRE_MUTANT_BAIT_PEEK
        constexpr std::int32_t look_ms = kLookMs;
#else
        constexpr std::int32_t look_ms = 400;
#endif
        // With an enemy seen, only an allowed reason ends it. Without one, it ends after the look, which is over 1 s.
        if (!allowed && (seen_this_up_ || for_ms < look_ms)) return phase_;
        if (for_ms < kUpMinMs) ++c.ups_short;
        empty_ = seen_this_up_ ? 0 : empty_ + 1;
#ifndef FIRE_MUTANT_PEEKS_FOR_EVER
        if (empty_ >= kEmptyUps) return leave(c.left_empty, Left::kEmpty);
#endif
        hide(in.now_ms);
        return phase_;
    }

private:
    void hide(std::int32_t now_ms) noexcept {
        phase_ = Phase::kHidden;
        seed_ = seed_ * 1664525u + 1013904223u;
        up_at_ms_ = now_ms + kHideMs + static_cast<std::int32_t>((seed_ >> 8) % static_cast<std::uint32_t>(kHideMs));
    }

    Phase leave(std::uint64_t& count, Left why) noexcept {
        ++count;
        left_ = why;
        phase_ = Phase::kLeave;
        return phase_;
    }

    bool active_ = false;
    Phase phase_ = Phase::kAway;
    std::uint32_t seed_ = 0u;
    bool known_ = false;               // health_ is set
    int health_ = 0;
    bool arrived_ = false;
    std::int32_t arrived_ms_ = 0;
    std::int32_t up_at_ms_ = 0;
    std::int32_t up_ms_ = 0;
    std::int32_t seen_ms_ = -1000000;  // an enemy was last in sight
    bool seen_this_up_ = false;
    int empty_ = 0;
    Left left_ = Left::kNotYet;
};

}  // namespace botfire
