#pragma once
#include "hal/game_traits.hpp"
// Counts how often teammates take the same way into the same area. Print-only: nothing
// reads it, and it has no switch, so a match with route splitting off can be compared with one that has it on.
//
// Pure logic, no engine calls, so lane_stack_selftest.py can run it offline. The glue calls entry_area() and
// note_route() for each route the corridor gets, and clear() when the bot dies, spawns, arrives or leaves.
//
// A bot's lane is the area it is going to and the area it will enter that from, on the route it really got. When a bot
// takes a new lane, each living teammate with a lane to the same area from the last kLaneMs is one pair. The pair is
// stacked if both enter from the same area. Planning the same lane again only keeps it fresh.
#include <array>
#include <cstddef>
#include <cstdint>

namespace botlane {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr std::uint8_t kNoZone = 0xFFu;
constexpr std::int32_t kLaneMs = 20000;  // as botnav_route_split.hpp's claims

struct Counters {
    std::uint64_t lanes = 0u;    // new lanes
    std::uint64_t pairs = 0u;    // with a teammate going to the same area
    std::uint64_t stacked = 0u;  // ... who enters it from the same area
};

// The area the route enters its goal's area from: the last one before the goal's that is another area. kNoZone if the
// whole route is in the goal's area. zone(i) is the area of the route's i-th step, kNoZone if unknown.
template <class ZoneFn>
std::uint8_t entry_area(std::size_t steps, std::uint8_t goal, ZoneFn&& zone) {
    if (goal == kNoZone) return kNoZone;
    bool in_goal = false;
    for (std::size_t i = steps; i-- > 0u;) {
        const std::uint8_t z = zone(i);
        if (z == goal) {
            in_goal = true;
        } else if (z != kNoZone) {
            return in_goal ? z : kNoZone;  // a route that does not end in the goal's area has no entry
        }
    }
    return kNoZone;
}

class Table {
public:
    // The bot got a route to goal, entering it from `from`. team: 1 axis, 2 allies. Free-for-all is not counted.
    void note_route(int bot, int team, bool teambased, std::uint8_t goal, std::uint8_t from, std::int32_t now_ms,
                    Counters& c) noexcept {
        if (!valid(bot)) return;
        Lane& me = lanes_[static_cast<std::size_t>(bot)];
        if (!teambased || (team != 1 && team != 2) || goal == kNoZone || from == kNoZone) {
            me = Lane{};
            return;
        }
#ifndef LANESTACK_MUTANT_COUNTS_EVERY_PLAN
        if (fresh(me, now_ms) && me.team == team && me.goal == goal && me.from == from) {
            me.t_ms = now_ms;
            return;
        }
#endif
        ++c.lanes;
        for (int i = 0; i < kMaxBots; ++i) {
            const Lane& other = lanes_[static_cast<std::size_t>(i)];
            if (i == bot || !fresh(other, now_ms) || other.goal != goal) continue;
#ifndef LANESTACK_MUTANT_COUNTS_ENEMIES
            if (other.team != team) continue;
#endif
            ++c.pairs;
            if (other.from == from) ++c.stacked;
        }
        me = Lane{true, team, goal, from, now_ms};
    }

    void clear(int bot) noexcept {
        if (valid(bot)) lanes_[static_cast<std::size_t>(bot)] = Lane{};
    }

    // A round change or a map change
    void clear_all() noexcept { lanes_.fill(Lane{}); }

private:
    struct Lane {
        bool live = false;
        int team = 0;
        std::uint8_t goal = kNoZone;
        std::uint8_t from = kNoZone;
        std::int32_t t_ms = 0;
    };

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }

    // Not after the clock has gone back: then the lane is from before a map change.
    static bool fresh(const Lane& l, std::int32_t now_ms) noexcept {
#ifdef LANESTACK_MUTANT_OLD_LANES_COUNT
        (void)now_ms;
        return l.live;
#else
        return l.live && now_ms >= l.t_ms && now_ms - l.t_ms < kLaneMs;
#endif
    }

    std::array<Lane, static_cast<std::size_t>(kMaxBots)> lanes_{};
};

}  // namespace botlane
