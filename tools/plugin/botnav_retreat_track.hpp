#pragma once
// Did a hurt bot's retreat reach its spot? One record per retreat, print-only.
//
// Pure logic, no engine calls, so retreat_track_selftest.py can run it offline. Only botnav_brain_glue.inl includes
// it; bottickfix.dll does not, so its bytes do not change. No bot decision reads anything here.
//
// A live cover spot has goal radius 16 and today's spot has 40, so "arrived" alone cannot compare them. Each record
// keeps the radius and the closest distance to the spot, so the same limit can be used on both.
#include <cmath>
#include <cstdint>

namespace botretreat {

constexpr float kSameFloorZ = 48.0f;   // more height than this is another floor: not near the spot
constexpr float kArriveSlackU = 8.0f;  // the corridor's "arrived" is one step old; the bot may have drifted a little

enum class End : std::uint8_t {
    Arrived = 0,   // the corridor says arrived AND the bot is at this retreat's spot
    BadPath = 1,   // the corridor found no way there
    Changed = 2,   // the brain chose another goal first
    Died = 3,
    Cut = 4,       // spawn, round, disconnect, or the brain was switched off
};

inline const char* end_name(End e) noexcept {
    switch (e) {
        case End::Arrived: return "arrived";
        case End::BadPath: return "badpath";
        case End::Changed: return "changed";
        case End::Died: return "died";
        default: return "cut";
    }
}

struct Counters {
    // started = the five ends + open (see balances()).
    std::uint64_t started = 0u;
    std::uint64_t ended[5] = {};
};

struct Track {
    bool active = false;
    std::uint32_t seq = 0u;
    std::uint32_t done_seq = 0u;       // the last retreat that ended: staying on its spot is not a new retreat
    float radius = 0.0f;
    float goal[3] = {};
    std::int32_t t0_ms = 0;
    float d0 = 0.0f;                   // distance to the spot at the start (2D, like the corridor's)
    float dmin = -1.0f;                // closest on the spot's floor; -1 = never on its floor
    float dend = 0.0f;                 // at the last sample
};

struct Row {
    End end = End::Cut;
    std::uint32_t seq = 0u;
    float radius = 0.0f;
    std::int32_t age_ms = 0;
    float d0 = 0.0f;
    float dmin = -1.0f;
    float dend = 0.0f;
};

// Updates the distances. Returns true when the bot is on the spot's floor.
inline bool sample(Track& t, const float pos[3]) noexcept {
    const float dx = pos[0] - t.goal[0];
    const float dy = pos[1] - t.goal[1];
    t.dend = std::sqrt(dx * dx + dy * dy);
#ifdef RT_MUTANT_IGNORE_FLOOR
    const bool same_floor = true;
#else
    const bool same_floor = std::fabs(pos[2] - t.goal[2]) <= kSameFloorZ;
#endif
    if (same_floor && (t.dmin < 0.0f || t.dend < t.dmin)) t.dmin = t.dend;
    return same_floor;
}

// Ends the open retreat, if there is one, and fills its row.
inline bool finish(Track& t, Counters& c, End why, std::int32_t now_ms, Row* out) noexcept {
    if (!t.active) return false;
    *out = Row{why, t.seq, t.radius, now_ms - t.t0_ms, t.d0, t.dmin, t.dend};
#ifndef RT_MUTANT_CHANGED_NOT_COUNTED
    ++c.ended[static_cast<int>(why)];
#else
    if (why != End::Changed) ++c.ended[static_cast<int>(why)];
#endif
    t.active = false;
    t.done_seq = t.seq;
#ifndef RT_MUTANT_DEATH_KEEPS_DONE_SEQ
    // After a death or a cut, the goal numbers can start again, so an old one must not hide a new retreat.
    if (why == End::Died || why == End::Cut) t.done_seq = 0u;
#endif
    return true;
}

// Call first in each step. arrived and bad_path come from the corridor's last step, so they are about the goal of
// the last decision: this track's, if it is open. Returns true when the retreat ended here.
inline bool observe(Track& t, Counters& c, std::int32_t now_ms, const float pos[3], bool arrived, bool bad_path,
                    Row* out) noexcept {
    if (!t.active) return false;
    const bool same_floor = sample(t, pos);
#ifdef RT_MUTANT_TRUST_ARRIVED_FLAG
    (void)same_floor;
    const bool at_spot = true;
#else
    // The body can give the corridor another goal for a moment (a melee rush, say), and its "arrived" is then not ours.
    const bool at_spot = same_floor && t.dend <= t.radius + kArriveSlackU;
#endif
    if (arrived && at_spot) return finish(t, c, End::Arrived, now_ms, out);
    if (bad_path) return finish(t, c, End::BadPath, now_ms, out);
    return false;
}

// Call after the brain's decision. retreat = the chosen goal is a retreat. Returns true when an open retreat ended
// because the brain chose another goal. It can also start the next one.
inline bool decided(Track& t, Counters& c, std::int32_t now_ms, bool retreat, std::uint32_t seq, const float goal[3],
                    float radius, const float pos[3], Row* out) noexcept {
    bool ended = false;
    if (t.active && (!retreat || seq != t.seq)) ended = finish(t, c, End::Changed, now_ms, out);
    if (t.active) {
        // Same goal number: the brain may still move the spot by up to 24 u or change its radius.
        const float mx = goal[0] - t.goal[0], my = goal[1] - t.goal[1], mz = goal[2] - t.goal[2];
        t.radius = radius;
        if (mx * mx + my * my + mz * mz > 1.0f) {
            for (int i = 0; i < 3; ++i) t.goal[i] = goal[i];
            t.dmin = -1.0f;                // closest distance to the spot it has now
            sample(t, pos);
        }
        return ended;
    }
#ifndef RT_MUTANT_RESTART_AFTER_ARRIVAL
    if (!retreat || seq == t.done_seq) return ended;
#else
    if (!retreat) return ended;
#endif
    t.active = true;
    t.seq = seq;
    t.radius = radius;
    for (int i = 0; i < 3; ++i) t.goal[i] = goal[i];
    t.t0_ms = now_ms;
    t.dmin = -1.0f;
    sample(t, pos);
    t.d0 = t.dend;
    ++c.started;
    return ended;
}

// Every start ends in exactly one way, or is still open.
inline bool balances(const Counters& c, std::uint64_t open) noexcept {
    std::uint64_t n = open;
    for (const std::uint64_t e : c.ended) n += e;
    return c.started == n;
}

}  // namespace botretreat
