#pragma once
// How long all of the plugin's bot work takes in each server frame, for the 10-minute Derail run
// . Print-only, behind bots_frame_cost (0|1, default 0).
//
// The glue adds up times that it measures anyway, and only the outermost ones, so nothing counts twice: the eyes'
// sync, each bot's eyes step, the belief's step and sounds, near misses, the brain's team tick, each bot's whole body
// step (with its decision, sight checks, route searches and the mover's step), and the script's own route searches
// (also the old grid's) and sight checks. With the switch on, it also times what follows each eyes step (the
// belief's sightings), and a script's nearby search with a kept result. That needs extra clock reads, but only with
// the switch on. All of this is today's work too, so it's an upper limit for what a bundle adds, as far as it goes.
//
// STILL LEFT OUT (by reading): what comes before a sound's timer (its cooldown, the zone lookup and so on), smoke,
// damage, death and other events, distances from a kept route search, the sight probe for the lab, the other small
// ops and what they return, the rows, and the step's work after its timer. Also the jump bench, the script, the
// bottickfix pieces, the engine, and a body step that stopped at a memory fault (the body's fault counter has those).
//
// A frame is one server time (level time). Frames count only while the match is being played: not before the
// prematch ends and not after the game ends. The frame in which that starts or ends can be cut short. odd_steps
// counts the frames that don't come 50 ms after the one before. They are counted as usual.
#include <cstdint>

namespace botframe {

constexpr long long kSoftUs = 1000;  // 4.8: at most 1% of the frames may take longer than this
constexpr long long kHardUs = 3000;  // and at most 0.1% longer than this

class Counter {
public:
    // Once per frame, at the sync. `playing`: the switch is on, and the match is being played.
    constexpr void play(bool playing) noexcept {
        if (!playing) close();
        playing_ = playing;
    }
    constexpr void add(std::int32_t now_ms, long long us) noexcept {
        if (!playing_) return;
        if (!open_ || now_ms != now_ms_) {
            close();
            if (has_last_ && now_ms - last_ms_ != 50) ++odd_steps;
            open_ = true;
            now_ms_ = now_ms;
            sum_ = 0;
            has_last_ = true;
            last_ms_ = now_ms;
        }
        sum_ += us;
    }
    // Ends the open frame, and counts it.
    constexpr void close() noexcept {
        if (!open_) return;
        open_ = false;
        ++frames;
        total_us += sum_;
        if (sum_ > kSoftUs) ++over_soft;
        if (sum_ > kHardUs) ++over_hard;
        if (sum_ > worst_us) {
            worst_us = sum_;
            worst_ms = now_ms_;
        }
    }

    std::uint64_t frames = 0u;
    std::uint64_t over_soft = 0u;   // over 1,000 us, the ones over 3,000 us included
    std::uint64_t over_hard = 0u;   // over 3,000 us
    std::uint64_t odd_steps = 0u;
    long long total_us = 0;
    long long worst_us = -1;
    std::int32_t worst_ms = -1;     // the server time of the slowest frame

private:
    bool playing_ = false;
    bool open_ = false;
    bool has_last_ = false;
    std::int32_t now_ms_ = 0;
    std::int32_t last_ms_ = 0;
    long long sum_ = 0;
};

// Tested while it compiles: it adds up one frame's parts, keeps frames apart, and counts the limits as "longer than".
constexpr bool self_check() noexcept {
    Counter c;
    c.add(0, 5000);                          // not playing: nothing counts
    c.play(true);
    c.add(50, 600);
    c.add(50, 400);                          // one frame of exactly 1,000 us: not over
    c.add(100, 1001);                        // over 1,000 us
    c.add(150, 3000);                        // over 1,000 us, exactly 3,000: not over that
    c.add(200, 1500);
    c.add(200, 1501);                        // 3,001 us in two parts: over both
    c.add(300, 10);                          // 100 ms later: odd
    c.play(false);                           // ends the last frame
    c.add(350, 9999);                        // not playing: nothing counts
    c.play(true);
    c.add(400, 1);                           // 100 ms after the last counted frame: odd
    c.close();
    c.close();                               // nothing is open: no second count
    return c.frames == 6u && c.over_soft == 3u && c.over_hard == 1u && c.odd_steps == 2u &&
           c.total_us == 1000 + 1001 + 3000 + 3001 + 10 + 1 && c.worst_us == 3001 && c.worst_ms == 200;
}
static_assert(self_check(), "the frame-cost counter counts wrong");

}  // namespace botframe
