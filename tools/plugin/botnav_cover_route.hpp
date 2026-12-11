// botnav_cover_route.hpp -- Cover-aware route comparison against a known enemy position.
// Pure engine-free header: evaluates whether an alternate corridor is better concealed from a believed threat.
//
// It never asks a sight check itself. It lists lines (from the enemy's eye to a point on the way), the caller answers
// them all at once, over as many frames as it likes, and then the next stage starts:
//   1  today's route: up to kMaxPoints points. If at most kKeepPoints are exposed, today's route stays.
//   2  method kRetry: areas of exposed points and, at half the cost, areas within kNearU of one cost extra. Then search
//      again, check the new way, and if it isn't better, do it once more with the new exposed points added.
//      method kMap: up to openings openings (the middles of walked portals) near the way, and then one search.
//   3  the new way's points. It is used only for a clear gain (see judge()).
// THE ENEMY POSITION is whatever the caller passes. It must come from what the bot may know (the belief), never from a
// hidden enemy. An opening of a believed area: opening_of().
// THE SAME TRIP is compared on both sides, from the start to one end point, and it is all checked: the points are 64
// units apart, or farther on a trip of more than 1,152 units, so that kMaxPoints reach its end. With local on, the end is
// the point on today's route about kWindowU ahead. From there on, both follow today's route, and nothing there is
// checked or claimed. Otherwise, the end is the goal.
// CHEAPER SEARCHES to compare: local (above), and reach. With reach on, areas that no way within the detour limit
// can use (find_areas()) cost so much that the search leaves them for last. It can't lose the way today, whose
// areas are always in reach. A way that needs an area outside is still found, but only if nothing else is.
// COSTS are never below 0 and only for that one search (Planner::route_extra). A cost is charged each time the way
// enters an area, so it is weight x exposure x the likely time to cross the area.
#pragma once

#include "botnav_opening.hpp"
#include "botnav_poly.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace botcovroute {

using botnav::poly::Planner;
using botnav::poly::Route;
using botnav::poly::SpeedCap;
using botnav::poly::V3;

constexpr double kPointU = 64.0;           // a point about every 64 units...
constexpr std::size_t kMaxPoints = 19;     // ...and at most this many on a way
constexpr double kWindowU = 1200.0;        // how far ahead a local trip goes
constexpr double kEyeU = 60.0;             // a standing eye, and the head of the bot that is checked
constexpr double kMinTripU = 300.0;        // no comparison for a shorter trip
constexpr std::size_t kKeepPoints = 1;     // at most this many exposed points: keep today's route
constexpr double kMinGainS = 3.0 * kPointU / botnav::poly::kRun;  // three points, about 1 s
constexpr double kMinShare = 0.20;         // and at least this much less exposure
constexpr double kDetour = 1.35;
constexpr double kNearU = 96.0;            // kRetry: areas this near an exposed point also cost extra
constexpr double kNearShare = 0.5;         // ...this share of it
constexpr int kRetries = 2;
constexpr std::size_t kMaxOpenings = 24;
constexpr double kBlendU = 250.0;          // kMap: an area's exposure comes from checks this near its middle...
constexpr double kBlendZ = 96.0;           // ...and at most this much higher or lower
constexpr double kUnknown = 0.5;           // ...and this if there are none, so that unchecked areas are not cheap
constexpr double kOpeningApartU = 48.0;    // an opening this near another checked point adds nothing
constexpr std::size_t kMaxAreas = 1500;    // the most areas looked at for one trip
constexpr double kOutS = 1000.0;           // reach: the cost of an area that is not in reach
constexpr std::int32_t kFreshSightingMs = 5000;  // Pass 1: admitted sightings older than 5 s are ignored

struct Sighting {
    bool ok = false;
    V3 feet{};
    std::int32_t seen_ms = 0;
};

// Pick the admitted sighting (<= kFreshSightingMs old, never hidden enemy coords) nearest to the trip midpoint.
// Writes eye position (feet.z + kEyeU) into out_eye and returns true if a fresh threat exists.
inline bool pick_fresh_threat_eye(const V3& start, const V3& goal, std::int32_t now_ms,
                                  const Sighting* list, std::size_t n, V3& out_eye) noexcept {
    if (!list || n == 0u) return false;
    const V3 mid{(start.x + goal.x) * 0.5, (start.y + goal.y) * 0.5, (start.z + goal.z) * 0.5};
    bool found = false;
    double best_d2 = 1e30;
    std::int32_t best_ms = -1;
    V3 best_feet{};
    for (std::size_t i = 0; i < n; ++i) {
        const Sighting& s = list[i];
        if (!s.ok) continue;
        if (!std::isfinite(s.feet.x) || !std::isfinite(s.feet.y) || !std::isfinite(s.feet.z)) continue;
        if (now_ms < s.seen_ms) continue;
#ifndef COVROUTE_MUTANT_ACCEPTS_STALE_SIGHTING
        if (now_ms - s.seen_ms > kFreshSightingMs) continue;
#endif
        const double dx = s.feet.x - mid.x, dy = s.feet.y - mid.y, dz = s.feet.z - mid.z;
        const double d2 = dx * dx + dy * dy + dz * dz;
        if (!found || d2 < best_d2 - 1e-6 || (std::fabs(d2 - best_d2) <= 1e-6 && s.seen_ms > best_ms)) {
            found = true;
            best_d2 = d2;
            best_ms = s.seen_ms;
            best_feet = s.feet;
        }
    }
    if (!found) return false;
    out_eye = V3{best_feet.x, best_feet.y, best_feet.z + kEyeU};
    return true;
}

enum class Method : std::uint8_t { kRetry = 1, kMap = 2 };

struct Params {
    Method method = Method::kMap;
    bool local = false;                 // search only as far as the window's end, then follow today's route
    bool spread = true;                 // kMap: openings spread evenly, or (false) those nearest to today's route
    std::size_t openings = kMaxOpenings;
    double strength = 1.0;              // the costs times this
    std::size_t points = kMaxPoints;    // the most points on a way (2 to kMaxPoints): fewer are farther apart
    bool reach = false;                 // leave the areas that are not in reach for last
};

struct Request {
    V3 start{}, goal{};
    V3 eye{};                           // where the enemy's eye may be: never a hidden enemy's real one
    double weight = 0.90;               // the role's: press 0.20, slice and anticipate 0.90, flank 1.35
    double detour = kDetour;            // or the approved role and urgency limit, if that is lower
    std::vector<std::uint32_t> avoid;
    std::uint32_t opts = 0u;
    SpeedCap cap{};
};

struct Line { V3 from{}, to{}; };

enum class Why : std::uint8_t {
    kNone = 0, kShort, kNoRoute, kAlreadyHidden, kSameWay, kTooLong, kTooLittleGain, kWorseScore, kBetter
};
constexpr const char* kWhyNames[] = {"none", "short", "no-route", "already-hidden", "same-way", "too-long",
                                     "too-little-gain", "worse-score", "better"};

inline double dist2(const V3& a, const V3& b) noexcept {
    const double dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

// The points a bot walks on a route, in order. A link is its take-off, then its landing.
inline std::vector<V3> walk_line(const Route& r) {
    std::vector<V3> out;
    const auto add = [&out](const V3& p) {
        if (out.empty() || dist2(out.back(), p) > 0.01 || std::fabs(out.back().z - p.z) > 0.01) out.push_back(p);
    };
    for (const auto& st : r.steer) {
        if (st.link) {
            add(st.take);
            add(st.land);
        } else {
            for (const V3& p : st.pts) add(p);
        }
    }
    return out;
}

inline double length_of(const std::vector<V3>& line) noexcept {
    double sum = 0.0;
    for (std::size_t i = 1; i < line.size(); ++i) sum += dist2(line[i - 1], line[i]);
    return sum;
}

// The point this far along the line, and the index of the line point that comes after it.
inline std::pair<V3, std::size_t> point_at(const std::vector<V3>& line, double along) noexcept {
    for (std::size_t i = 1; i < line.size(); ++i) {
        const V3 &a = line[i - 1], &b = line[i];
        const double d = dist2(a, b);
        if (along <= d) {
            const double t = d > 1e-9 ? along / d : 1.0;
            return {V3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}, i};
        }
        along -= d;
    }
    return {line.empty() ? V3{} : line.back(), line.size()};
}

// A point every step units along the line, the first at its start.
inline std::vector<V3> points_on(const std::vector<V3>& line, double step, std::size_t most) {
    std::vector<V3> out;
    const double len = length_of(line);
    for (std::size_t i = 0; i < most && static_cast<double>(i) * step <= len + 1e-6; ++i) {
        out.push_back(point_at(line, static_cast<double>(i) * step).first);
    }
    return out;
}

using botopening::opening_of;  // a believed area's opening: the only place there that a bot may know

// About how long it takes to cross this area.
inline double cross_s(const Planner& p, std::uint32_t area) noexcept {
#ifndef COVROUTE_MUTANT_CHARGES_EVERY_AREA_THE_SAME
    return std::sqrt(static_cast<double>(p.f.areas[area].ncells)) * static_cast<double>(p.f.h.cell) / botnav::poly::kRun;
#else
    (void)p;
    (void)area;
    return 0.3;
#endif
}

inline double apart(const V3& a, const V3& b) noexcept {
    return std::fabs(a.z - b.z) > kBlendZ ? 1e9 : dist2(a, b);
}

// A way of at most this length only has points where the straight lines from the start and to the end add up to at most
// that. Walks outwards from the first areas, and keeps the areas that can be on such a way and their neighbours.
inline std::vector<std::uint32_t> areas_in_reach(const Planner& p, const V3& start, const V3& end, double most,
                                                 const std::vector<std::uint32_t>& first, std::size_t limit) {
    std::vector<std::uint32_t> out;
    std::vector<char> seen(p.f.areas.size(), 0);
    const auto add = [&](std::uint32_t a) {
        if (a >= seen.size() || seen[a] || out.size() >= limit) return;
        seen[a] = 1;
        out.push_back(a);
    };
    for (const std::uint32_t a : first) add(a);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const V3 mid = p.cell_point(p.f.areas[out[i]].rep);
        if (dist2(start, mid) + dist2(mid, end) > most) continue;  // its neighbours are only farther out
        for (const auto& e : p.edges[out[i]]) add(e.to);
    }
    return out;
}

struct Checked { V3 at{}; bool seen = false; };

// How exposed a place probably is, 0 to 1, from the checked points near it. Closer ones count more.
inline double exposure_at(const V3& at, const std::vector<Checked>& all) noexcept {
    double sum = 0.0, weights = 0.0;
    for (const Checked& c : all) {
        const double d = apart(c.at, at);
        if (d > kBlendU) continue;
        const double w = 1.0 / (d * d + 32.0 * 32.0);
        sum += c.seen ? w : 0.0;
        weights += w;
    }
#ifndef COVROUTE_MUTANT_UNCHECKED_IS_HIDDEN
    return weights > 0.0 ? sum / weights : kUnknown;
#else
    return weights > 0.0 ? sum / weights : 0.0;
#endif
}

// One comparison. start() and then, until done(), answer() every line of asks().
class Compare {
public:
    struct Counts { std::size_t checks = 0, searches = 0, stages = 0, areas = 0; double search_us = 0, decide_us = 0; };

    bool done() const noexcept { return stage_ == Stage::kDone; }
    const std::vector<Line>& asks() const noexcept { return asks_; }
    const Counts& counts() const noexcept { return counts_; }
    Why why() const noexcept { return why_; }
    bool changed() const noexcept { return why_ == Why::kBetter; }
    const std::vector<V3>& today() const noexcept { return today_; }       // the whole way today
    const std::vector<V3>& way() const noexcept { return changed() ? chosen_ : today_; }
    const Route& chosen_route() const noexcept { return chosen_route_; }   // full Route when changed() && !local
    const std::vector<std::vector<V3>>& tried() const noexcept { return tried_; }  // every new whole way it found
    const std::vector<std::uint32_t>& reach_areas() const noexcept { return near_; }
    const std::vector<double>& costs() const noexcept { return cost_; }            // the last search's
    const V3& trip_end() const noexcept { return end_; }                           // where the searches end

    // today: the route the bot has now, from its position to the goal.
    void start(Planner& p, const Params& pr, const Request& rq, const Route& today) {
        *this = Compare{};
        p_ = &p;
        pr_ = pr;
        rq_ = rq;
        if (!today.found) return finish(Why::kNoRoute);
        today_ = walk_line(today);
        const double whole = length_of(today_);
        if (whole < kMinTripU) return finish(Why::kShort);
        end_ = rq.goal;
        trip_ = today_;
        if (pr_.local && whole > kWindowU + kPointU) {
            const auto [at, next] = point_at(today_, kWindowU);
            trip_.assign(today_.begin(), today_.begin() + static_cast<std::ptrdiff_t>(next));
            trip_.push_back(at);
            rest_.assign(today_.begin() + static_cast<std::ptrdiff_t>(next), today_.end());
            end_ = at;
        }
        for (const auto& s : today.path) {
            today_areas_.push_back(s.area);
            if (s.via != botnav::poly::kViaLine) continue;  // a run-up line goes through more areas
            const auto& line = p.line_edges[s.idx];
            for (std::uint32_t i = 0; i < line.cor_count; ++i) {
                today_areas_.push_back(p.line_corridor[line.cor_first + i]);
            }
        }
        trip_len_ = length_of(trip_);
        today_pts_ = points_on(trip_, spacing(trip_len_), most_points());
        ask(today_pts_);
        stage_ = Stage::kToday;
    }

    // seen: one answer for each line of asks(), in the same order. True: the enemy could see that point.
    void answer(const std::vector<bool>& seen) {
        const auto t0 = now_us();
        const double search_before = counts_.search_us;
        step(seen);
        counts_.decide_us += now_us() - t0 - (counts_.search_us - search_before);
    }

private:
    enum class Stage : std::uint8_t { kIdle = 0, kToday, kOpenings, kNew, kDone };

    static double now_us() {
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    std::size_t most_points() const noexcept { return std::clamp<std::size_t>(pr_.points, 2u, kMaxPoints); }
    double spacing(double len) const noexcept {
        return std::max(kPointU, len / static_cast<double>(most_points() - 1u));
    }
    static std::size_t count(const std::vector<bool>& seen) noexcept {
        return static_cast<std::size_t>(std::count(seen.begin(), seen.end(), true));
    }

    void finish(Why why) noexcept {
        why_ = why;
        asks_.clear();
        stage_ = Stage::kDone;
    }

    void ask(const std::vector<V3>& pts) {
        asks_.clear();
        for (const V3& p : pts) asks_.push_back(Line{rq_.eye, V3{p.x, p.y, p.z + kEyeU}});
        counts_.checks += asks_.size();
        ++counts_.stages;
    }

    void step(const std::vector<bool>& seen) {
        if (seen.size() != asks_.size()) return finish(Why::kNone);
        switch (stage_) {
        case Stage::kToday: {
            today_seen_ = seen;
            today_s_ = static_cast<double>(count(seen)) * spacing(trip_len_) / botnav::poly::kRun;
            if (count(seen) <= kKeepPoints) return finish(Why::kAlreadyHidden);
            find_areas();
            if (pr_.method == Method::kRetry) {
                fresh_costs();
                add_exposed(today_pts_, seen);
                return search();
            }
            openings_ = choose_openings();
            if (openings_.empty()) return blend_and_search({});
            stage_ = Stage::kOpenings;
            return ask(openings_);
        }
        case Stage::kOpenings: return blend_and_search(seen);
        case Stage::kNew: {
            const Why w = judge(seen);
            if (w == Why::kBetter) {
                chosen_ = whole(new_);
                chosen_route_ = new_route_;
                return finish(w);
            }
            if (pr_.method == Method::kRetry && counts_.searches < static_cast<std::size_t>(kRetries) &&
                count(seen) > 0u) {
                add_exposed(new_pts_, seen);
                last_ = w;
                return search();
            }
            return finish(w);
        }
        default: return finish(Why::kNone);
        }
    }

    // A clear gain: within the detour limit, at least kMinGainS and kMinShare less exposure, and a better total.
    Why judge(const std::vector<bool>& seen) const noexcept {
        const double len = length_of(new_);
#ifndef COVROUTE_MUTANT_IGNORES_THE_DETOUR
        if (len > rq_.detour * trip_len_) return Why::kTooLong;
#endif
        const double s = static_cast<double>(count(seen)) * spacing(len) / botnav::poly::kRun;
#ifndef COVROUTE_MUTANT_TAKES_ANY_GAIN
        if (today_s_ - s < kMinGainS - 1e-9 || s > (1.0 - kMinShare) * today_s_) return Why::kTooLittleGain;
#endif
#ifndef COVROUTE_MUTANT_IGNORES_THE_SCORE
        const double before = trip_len_ / botnav::poly::kRun + rq_.weight * today_s_;
        const double after = len / botnav::poly::kRun + rq_.weight * s;
        if (after >= before) return Why::kWorseScore;
#endif
        return Why::kBetter;
    }

    std::vector<V3> whole(const std::vector<V3>& trip) const {
        std::vector<V3> out = trip;
        out.insert(out.end(), rest_.begin(), rest_.end());
        return out;
    }

    void find_areas() {
        near_ = areas_in_reach(*p_, rq_.start, end_, rq_.detour * trip_len_, today_areas_, kMaxAreas);
        counts_.areas = near_.size();
    }

    void fresh_costs() {
#ifndef COVROUTE_MUTANT_REACH_IS_EVERYWHERE
        cost_.assign(p_->f.areas.size(), pr_.reach ? kOutS : 0.0);
#else
        cost_.assign(p_->f.areas.size(), 0.0);
#endif
        for (const std::uint32_t a : near_) cost_[a] = 0.0;
    }

    V3 middle(std::uint32_t a) const { return p_->cell_point(p_->f.areas[a].rep); }

    // kRetry: what an exposed point adds to the costs. Never more than once at full price for an area.
    void add_exposed(const std::vector<V3>& pts, const std::vector<bool>& seen) {
        for (std::size_t i = 0; i < pts.size(); ++i) {
            if (!seen[i]) continue;
            const auto at = p_->project(pts[i], 24.0);
            for (const std::uint32_t a : near_) {
                const double full = rq_.weight * pr_.strength * cross_s(*p_, a);
                double c = 0.0;
                if (at.ok && at.area == a) {
                    c = full;
                } else if (dist2(middle(a), pts[i]) <= kNearU && std::fabs(middle(a).z - pts[i].z) <= kBlendZ) {
                    c = full * kNearShare;
                }
                cost_[a] = std::max(cost_[a], c);
            }
        }
    }

    // kMap: the openings to check, as floor points. Not near each other or one of today's points.
    std::vector<V3> choose_openings() const {
        const Planner& p = *p_;
        const double most = rq_.detour * trip_len_;
        std::vector<std::pair<V3, double>> all;  // and how near it is: to today's points, or to the picked ones too
        std::vector<char> here(p.f.areas.size(), 0);
        for (const std::uint32_t a : near_) here[a] = 1;
        for (const std::uint32_t a : near_) {
            for (const auto& e : p.edges[a]) {
                if (e.via != botnav::poly::kViaWalk || !here[e.to]) continue;
                const auto& q = p.f.portals[e.idx];
                if (!q.one_way && e.to < a) continue;  // the other direction of the same opening
                const V3 m{(q.p.x + q.q.x) * 0.5, (q.p.y + q.q.y) * 0.5, (q.p.z + q.q.z) * 0.5};
                if (dist2(rq_.start, m) + dist2(m, end_) > most) continue;
                double d = 1e9;
                for (const V3& t : today_pts_) d = std::min(d, apart(t, m));
                if (d >= kOpeningApartU) all.emplace_back(m, d);
            }
        }
        std::vector<V3> out;
        while (out.size() < std::min(pr_.openings, kMaxOpenings)) {
            std::size_t best = all.size();
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (all[i].second < kOpeningApartU) continue;
                if (best == all.size() ||
                    (pr_.spread ? all[i].second > all[best].second : all[i].second < all[best].second)) {
                    best = i;
                }
            }
            if (best == all.size()) break;
            out.push_back(all[best].first);
            if (pr_.spread) {
                for (auto& [m, d] : all) d = std::min(d, apart(out.back(), m));
            } else {
                for (auto& [m, d] : all) {
                    if (apart(out.back(), m) < kOpeningApartU) d = 0.0;
                }
            }
        }
        return out;
    }

    // kMap: an area's exposure from the checked points near its middle, closer ones counting more.
    void blend_and_search(const std::vector<bool>& seen) {
        std::vector<Checked> all;
        for (std::size_t i = 0; i < today_pts_.size(); ++i) all.push_back({today_pts_[i], today_seen_[i]});
        for (std::size_t i = 0; i < openings_.size(); ++i) all.push_back({openings_[i], seen[i]});
        fresh_costs();
        for (const std::uint32_t a : near_) {
            cost_[a] = rq_.weight * pr_.strength * exposure_at(middle(a), all) * cross_s(*p_, a);
        }
        search();
    }

    void search() {
        const double t0 = now_us();
        const Route r = p_->route_extra(rq_.start, end_, rq_.avoid, rq_.opts, rq_.cap,
                                        [this](std::uint32_t a) { return cost_[a]; });
        counts_.search_us += now_us() - t0;
        ++counts_.searches;
        if (!r.found) return finish(Why::kNoRoute);
        new_route_ = r;
        new_ = walk_line(r);
        if (same_line(new_, trip_) || (!tried_.empty() && same_line(whole(new_), tried_.back()))) {
            return finish(tried_.empty() ? Why::kSameWay : last_);
        }
        tried_.push_back(whole(new_));
        new_pts_ = points_on(new_, spacing(length_of(new_)), most_points());
        ask(new_pts_);
        stage_ = Stage::kNew;
    }

    // The same way to within 1 unit at every point.
    static bool same_line(const std::vector<V3>& a, const std::vector<V3>& b) noexcept {
        return a.size() == b.size() &&
               std::equal(a.begin(), a.end(), b.begin(), [](const V3& x, const V3& y) { return dist2(x, y) < 1.0; });
    }

    Planner* p_ = nullptr;
    Params pr_{};
    Request rq_{};
    Stage stage_ = Stage::kIdle;
    Why why_ = Why::kNone, last_ = Why::kNone;
    V3 end_{};
    std::vector<V3> today_, trip_, rest_, today_pts_, openings_, new_, new_pts_, chosen_;
    Route new_route_{}, chosen_route_{};
    std::vector<std::vector<V3>> tried_;
    std::vector<std::uint32_t> today_areas_, near_;
    std::vector<bool> today_seen_;
    std::vector<double> cost_;
    double trip_len_ = 0.0, today_s_ = 0.0;
    std::vector<Line> asks_;
    Counts counts_{};
};

}  // namespace botcovroute
