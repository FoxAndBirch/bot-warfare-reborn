// THE TICK-FIX GATE FOR HIGH HOPS (optimization 11-07; guard to the hop rise fix, hop-rise-46). A supported
// hop may rise up to ladder_asset::hop_max_rise (46.43 u), the top of a jump whose movement is stepped every 3 ms. A
// bot moved by the stock engine runs one 50 ms step a command and tops out at 38.99 u (NOTES "2026-10-07: a jump's
// height depends on how often the jumper's movement is stepped", its table). So a hop above 38.99 u is a jump only a
// tick-fixed bot can make, and the planner keeps it only when THIS server's bots are tick-fixed now.
//
// WHAT SAYS "TICK-FIXED". Not the dvar alone: bots_step_ms can be set where the tick fix is not loaded, and the pack's
// own reader of it says so (_bot_links.gsc, bot_link_slide). The tick fix (bottickfix.dll) works by rewriting ONE
// call, at 0x4f97c9, which the engine makes to think a bot's command (0x4f90b0): stock it is E8 E2 F8 FF FF; armed and
// past its own dedicated-server test it is E8 to its hook inside bottickfix.dll, put back if it disarms. At
// bots_step_ms 0 the hook passes every command through whole. So here a bot is tick-fixed exactly when the call at
// 0x4f97c9 lands inside bottickfix.dll's loaded image AND bots_step_ms is in force at 3, the one step NOTES measured
// (the other steps' tops are the model's: 4 ms 41.63, 2 ms 31.30). Anything unread is not tick-fixed.
// THE TOP IS THE LIVE APEX, 45.64 u. At bots_step_ms 3 the tick fix runs a 50 ms command as sixteen
// 3 ms pieces and a 2 ms one, and the engine flew that stepping to a true top of 45.637 u (js3; NOTES 2026-11-10, "the
// live tick-fixed jump's true apex is 45.64 u"). 46.43 is the pure 3 ms model, which no live bot runs, so a hop
// between the two is one this server's bots cannot jump. No margin here: the gate says what a bot physically cannot
// jump; the bake's 0.9 u admission margin is the bake's rule.
// Pure: the reads come in as arguments, so the host tests it on a fake image.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace botnav::tickfix {

constexpr std::uint32_t kCallSite = 0x004F97C9;
constexpr std::uint32_t kStockTarget = 0x004F90B0;
constexpr unsigned char kStockCall[5] = {0xE8, 0xE2, 0xF8, 0xFF, 0xFF};
constexpr double kStockTop = 38.99;       // NOTES' table, the 50 ms row (measured)
constexpr double kTickFixedTop = 45.64;   // the live 16 x 3 + 2 ms stepping's true apex (js3); not hop_max_rise
constexpr int kMeasuredStep = 3;

struct State {
    bool read = false;       // the call site's five bytes were read
    bool patched = false;    // they call into the tick fix's image
    std::uint32_t target = 0;
    int step = 0;            // bots_step_ms as the tick fix holds it: 0, or 2..25
    double top = kStockTop;  // the highest hop a bot here can jump
    std::string why;
};

// The step the tick fix puts in force from the dvar's text: 0, or 2..25 (bottickfix.cpp holds it the same way).
inline int step_in_force(const char* text) {
    if (!text) return 0;
    char* e = nullptr;
    const long v = std::strtol(text, &e, 10);
    if (e == text || v < 2 || v > 25) return 0;
    return int(v);
}

// read(address, out, n) -> bool; [lo, hi) the tick fix's loaded image, 0, 0 when it is not loaded.
template <class Read>
State decode(Read&& read, std::uint32_t lo, std::uint32_t hi, const char* step_text) {
    State s;
    s.step = step_in_force(step_text);
    unsigned char b[5]{};
    if (!read(kCallSite, b, sizeof(b))) {
        s.why = "call site unread";
        return s;
    }
    s.read = true;
    if (b[0] != 0xE8) {
        s.why = "call site is not a call";
        return s;
    }
    std::int32_t rel = 0;
    std::memcpy(&rel, b + 1, 4);
    s.target = std::uint32_t(std::int64_t(kCallSite) + 5 + rel);
    if (std::memcmp(b, kStockCall, 5) == 0) {
        s.why = "stock call";
        return s;
    }
    if (!(lo && hi > lo && s.target >= lo && s.target < hi)) {
        s.why = "call lands outside the tick fix";
        return s;
    }
    s.patched = true;
    if (s.step != kMeasuredStep) {
        s.why = s.step ? "tick fix at an unmeasured step" : "tick fix passes commands whole (step 0)";
        return s;
    }
    s.top = kTickFixedTop;
    s.why = "tick-fixed at 3 ms";
    return s;
}

// Keep a record for the planner here? Everything but a supported hop that rises above what a bot here can jump.
template <class Record>
bool keep(const Record& r, const State& s) {
    if (!r.hop || !r.source.position || !r.endpoint.position) return true;
    const double rise = double(r.endpoint.position->z - r.source.position->z);
    return rise <= s.top;
}

}  // namespace botnav::tickfix
