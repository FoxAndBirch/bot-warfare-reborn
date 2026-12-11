// botnav_opening.hpp -- Entry opening point where an enemy in a believed zone would first appear.
// Shared by covered routes (botnav_cover_route.hpp) and firing spots so both agree on the exact opening.
#pragma once

#include "botnav_btz.hpp"

#include <cstddef>
#include <cstdint>

namespace botopening {

// The exit of the enemy's area that is quickest to the bot's own area: its travel time, plus the walk from its other
// side. It is a fixed point on the map, never an enemy's place. A standing eye there is 60 units above it. For a walk,
// it is the exit's middle. For a drop, jump, ladder or mantle, it is where that starts, on the enemy's side. Its middle
// is halfway to the landing and can be in mid-air, where nobody stands. False, and out unchanged, if the bot is in
// that area, or no exit leads to the bot. Point is any struct with x, y and z.
template <class Point>
bool opening_of(const botnav::btz::BtzGraph& g, std::uint8_t enemy_zone, std::uint8_t bot_zone, Point& out) noexcept {
    if (!g.loaded() || enemy_zone >= g.zone_count() || bot_zone >= g.zone_count() || enemy_zone == bot_zone) return false;
    const auto [exits, n] = g.exit_slice(enemy_zone);
    std::uint32_t best = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& e = exits[i];
        const std::uint16_t rest = g.walk_time_ds(e.to_zone, bot_zone);
        if (rest == botnav::btz::kWalkUnreachable) continue;
#ifndef COVROUTE_MUTANT_TAKES_THE_FAR_EXIT
        const std::uint32_t ds = static_cast<std::uint32_t>(e.travel_ds) + rest;
#else
        const std::uint32_t ds = 200000u - static_cast<std::uint32_t>(e.travel_ds) - rest;
#endif
        if (ds < best) {
            best = ds;
#ifndef COVROUTE_MUTANT_OPENING_IN_MID_AIR
            const float* at = e.link_kind == botnav::btz::kLinkWalk ? e.center : e.p0;
#else
            const float* at = e.center;
#endif
            out.x = at[0];
            out.y = at[1];
            out.z = at[2];
        }
    }
    return best != 0xFFFFFFFFu;
}

}  // namespace botopening
