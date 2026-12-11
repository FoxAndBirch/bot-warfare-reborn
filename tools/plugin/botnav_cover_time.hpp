#pragma once
// Diagnostic timer for live cover and hold cover searches.
// Print-only, behind bots_frame_cost (0|1, default 0).
//
// Fixed per-search and per-frame timing limits:
//   - One cover search (live cover retreat search, or hold cover search): 99.9% <= 250 us, slowest reported.
//   - All cover work in one server frame (every bot's searches and hold guard rechecks together): 99.9% of frames
//     that have any cover work <= 500 us, slowest frame reported.
//
// Pure engine-free logic. Only botnav_brain_glue.inl includes it;
// bottickfix.dll does not. No bot decision reads anything here.
//
// A frame is one server time (now_ms). Counts run only while playing (prematch done and game not ended), matching
// botnav_frame_cost.hpp.
#include <cstdint>

namespace botcovertime {

constexpr long long kSearchLimitUs = 250;  // 99.9% of cover searches at or below this
constexpr long long kFrameLimitUs = 500;   // 99.9% of frames with cover work at or below this

class Counter {
public:
    // Once per frame, at the sync. `playing`: bots_frame_cost is on, prematch is done, and the game has not ended.
    constexpr void play(bool playing) noexcept {
        if (!playing) close();
        playing_ = playing;
    }

    // Records one cover span at server time `now_ms`. `is_search` is true for a live cover or hold cover search, and
    // false for a hold cover guard-point recheck (which still does sight-line work in that frame).
    constexpr void add(std::int32_t now_ms, long long us, bool is_search, bool is_hold) noexcept {
#ifndef CT_MUTANT_COUNTS_BEFORE_PLAY
        if (!playing_) return;
#endif
        if (us < 0) us = 0;

#ifdef CT_MUTANT_NO_FRAME_ON_GUARD
        if (is_search)
#endif
        {
#ifdef CT_MUTANT_SEPARATE_BOTS_SAME_FRAME
            close();
            open_ = true;
            now_ms_ = now_ms;
            frame_sum_ = 0;
#else
            if (!open_ || now_ms != now_ms_) {
                close();
                open_ = true;
                now_ms_ = now_ms;
                frame_sum_ = 0;
            }
#endif
            frame_sum_ += us;
        }

#ifdef CT_MUTANT_GUARD_COUNTS_AS_SEARCH
        (void)is_search;
        const bool count_search = true;
#else
        const bool count_search = is_search;
#endif
        if (count_search) {
            ++searches;
            if (is_hold) ++hold_searches;
            else ++retreat_searches;
            search_total_us += us;
#ifdef CT_MUTANT_LIMIT_IS_STRICT_EQ
            if (us >= kSearchLimitUs) ++searches_over;
#else
            if (us > kSearchLimitUs) ++searches_over;
#endif
            if (us > search_worst_us) {
                search_worst_us = us;
                search_worst_ms = now_ms;
            }
        } else {
            ++guard_checks;
            guard_total_us += us;
        }
    }

    // Ends the open frame, if any, and counts it.
    constexpr void close() noexcept {
#ifdef CT_MUTANT_FORGETS_LAST_FRAME
        return;
#else
        if (!open_) return;
        open_ = false;
        ++frames;
        frame_total_us += frame_sum_;
#ifdef CT_MUTANT_FRAME_LIMIT_IS_STRICT_EQ
        if (frame_sum_ >= kFrameLimitUs) ++frames_over;
#else
        if (frame_sum_ > kFrameLimitUs) ++frames_over;
#endif
        if (frame_sum_ > frame_worst_us) {
            frame_worst_us = frame_sum_;
            frame_worst_ms = now_ms_;
        }
#endif
    }

    std::uint64_t searches = 0u;
    std::uint64_t retreat_searches = 0u;
    std::uint64_t hold_searches = 0u;
    std::uint64_t guard_checks = 0u;
    std::uint64_t searches_over = 0u;     // strictly over 250 us
    long long search_total_us = 0;
    long long guard_total_us = 0;
    long long search_worst_us = -1;
    std::int32_t search_worst_ms = -1;

    std::uint64_t frames = 0u;            // frames that had at least one cover search or guard check
    std::uint64_t frames_over = 0u;       // strictly over 500 us
    long long frame_total_us = 0;
    long long frame_worst_us = -1;
    std::int32_t frame_worst_ms = -1;

private:
    bool playing_ = false;
    bool open_ = false;
    std::int32_t now_ms_ = 0;
    long long frame_sum_ = 0;
};

}  // namespace botcovertime
