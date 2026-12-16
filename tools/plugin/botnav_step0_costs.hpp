#pragma once
#include "hal/game_traits.hpp"
// Two measurements for Step 0, of
// Print-only: nothing else reads them.
//
// ROUTE OPPORTUNITIES (RouteOpps). How often could a bot compare routes? It counts a found route of at least 300
// units, planned outside a fight, while the bot believes an enemy is in some area (E >= 0.25, section 4.2 of the
// plan), at most once every 5 s per bot. The plan wants the rate per bot for every two minutes alive, so the body
// steps a bot is alive for are counted too. The body step runs once a frame, so alive time is 50 ms a step.
// Left out: the plan also allows a sighting under 2 s old. That is not checked by itself, so if the belief spreads a
// fresh sighting out to under 0.25 everywhere, the route is not counted. The count can only be too low by that.
//
// BURSTS (Burst). In the lab, all 18 bots ask at once: exit searches of 11 lines or rechecks of 2. Each frame gets at
// most `budget` lines, first come first served. It measures how long each request waits. The caller makes the lines
// and times each frame.
//
// Pure logic, no engine calls: step0_costs_selftest.py runs it offline.
#include <array>
#include <cstddef>
#include <cstdint>

namespace botcost {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr double kOppMinUnits = 300.0;
constexpr float kOppMinExpected = 0.25f;
constexpr std::int32_t kOppGapMs = 5000;

struct OppCounters {
    std::uint64_t alive_steps = 0;    // body steps of living bots, 50 ms each
    std::uint64_t routes = 0;         // found routes, of any length; each is counted in one of the next five:
    std::uint64_t too_short = 0;
    std::uint64_t in_fight = 0;
    std::uint64_t no_info = 0;        // no believed area at 0.25 or more
    std::uint64_t too_soon = 0;       // within 5 s of this bot's last opportunity
    std::uint64_t opportunities = 0;
};

class RouteOpps {
public:
    void note(int bot, std::int32_t now_ms, double length, bool in_fight, bool has_info, OppCounters& c) noexcept {
        if (bot < 0 || bot >= kMaxBots) return;
        ++c.routes;
#ifndef COST_MUTANT_COUNTS_SHORT_ROUTES
        if (!(length >= kOppMinUnits)) { ++c.too_short; return; }
#endif
#ifndef COST_MUTANT_COUNTS_FIGHTS
        if (in_fight) { ++c.in_fight; return; }
#endif
#ifndef COST_MUTANT_NEEDS_NO_INFO
        if (!has_info) { ++c.no_info; return; }
#endif
        Last& l = last_[static_cast<std::size_t>(bot)];
#ifndef COST_MUTANT_COUNTS_EVERY_ROUTE
        if (l.set && now_ms - l.ms < kOppGapMs) { ++c.too_soon; return; }
#endif
        l = Last{true, now_ms};
        ++c.opportunities;
        (void)length; (void)in_fight; (void)has_info;
    }
    // Level time can start over at a new map.
    void clear_all() noexcept { last_ = {}; }

private:
    struct Last { bool set = false; std::int32_t ms = 0; };
    std::array<Last, static_cast<std::size_t>(kMaxBots)> last_{};
};

class Burst {
public:
    static constexpr int kMaxRequests = kMaxBots;

    // Starts a burst: `requests` requests of `lines_each` lines, all asked for now. False: one is still running, or
    // the numbers are out of range.
    bool begin(int requests, int lines_each, std::int32_t now_ms) noexcept {
        if (running() || requests < 1 || requests > kMaxRequests || lines_each < 1 || lines_each > 64) return false;
        *this = Burst{};
        requests_ = requests;
        lines_each_ = lines_each;
        start_ms_ = now_ms;
        return true;
    }
    bool running() const noexcept { return requests_ > 0 && done_ < requests_; }
    // Stops a burst that can't finish, for example at a level change.
    void stop() noexcept { *this = Burst{}; }

    // One frame: at most `budget` lines, for the oldest request first. A second call in the same frame does nothing.
    // Returns how many lines it asked for.
    template <class Ask>
    int step(std::int32_t now_ms, int budget, Ask&& ask) {
#ifndef COST_MUTANT_STEPS_TWICE_A_FRAME
        if (!running() || (stepped_ && now_ms == last_ms_)) return 0;
#else
        if (!running()) return 0;
#endif
        stepped_ = true;
        last_ms_ = now_ms;
        ++frames_;
        int lines = 0;
#ifdef COST_MUTANT_IGNORES_THE_BUDGET
        budget = 1 << 20;
#endif
        while (running() && lines < budget) {
            ask();
            ++lines;
            ++asked_;
            if (++progress_ < lines_each_) continue;
            progress_ = 0;
#ifdef COST_MUTANT_WAIT_FROM_LAST_FRAME
            wait_ms_[static_cast<std::size_t>(done_)] = 0;
#else
            wait_ms_[static_cast<std::size_t>(done_)] = now_ms - start_ms_;
#endif
            ++done_;
        }
        return lines;
    }

    int requests() const noexcept { return requests_; }
    int lines_each() const noexcept { return lines_each_; }
    int done() const noexcept { return done_; }
    int frames() const noexcept { return frames_; }
    int asked() const noexcept { return asked_; }
    std::int32_t worst_wait_ms() const noexcept {
        std::int32_t w = 0;
        for (int i = 0; i < done_; ++i) w = wait_ms_[static_cast<std::size_t>(i)] > w ? wait_ms_[static_cast<std::size_t>(i)] : w;
        return w;
    }
    int within(std::int32_t ms) const noexcept {  // requests finished in at most this time
        int n = 0;
        for (int i = 0; i < done_; ++i) {
            if (wait_ms_[static_cast<std::size_t>(i)] <= ms) ++n;
        }
        return n;
    }

private:
    int requests_ = 0, lines_each_ = 0;
    int done_ = 0, progress_ = 0;      // the request being served is number done_, with this many lines asked
    int frames_ = 0, asked_ = 0;
    std::int32_t start_ms_ = 0, last_ms_ = 0;
    bool stepped_ = false;
    std::array<std::int32_t, static_cast<std::size_t>(kMaxRequests)> wait_ms_{};
};

}  // namespace botcost
