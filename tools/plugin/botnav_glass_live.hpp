// LIVE GLASS (optimization, 2026-11-05; work item glass-live-price): which breakable panes the engine reads broken
// NOW, so the route search stops charging glass_price for a pane already gone (botnav_core.hpp, RouteOptions).
//
// The decode is NOTES "Breakable glass", "A pane's live state, for a reader" (51e920452), read again against
// iw5mp.exe DB3 (sha256 db3e87dc...) for this code:
//   0x505560, the brush test's callback for glass piece p (its [esp+4]): entry = *(u32*)(*(u32*)0x1a39df4) + p * 12;
//     the u16 at entry + 0 is the piece's damage; it answers "no collision" when that word is 0xFFFF, or when it is
//     not below the u16 at +0xC of the dvar at [0x1a39dfc] (glass_damageToDestroy: name 0x7fe16c, registered by
//     the call at 0x505314, stored at 0x505331, default 100, range 1..65535). The compare is 16-bit
//     (`cmp ax, word [edx+0xc]`), which equals the int across that range.
//   0x5053ad, at map load: [0x1a39df4] = [0x1a39924], a struct whose +0 is the pieces and +4 their count; all
//     count * 12 bytes are zeroed (0x5053c7), so every pane starts each level intact.
// A pane step's piece (brush+2 - 1: BNAV v3's u16 table entry, else its walld; botnav_core.hpp) is that index, so
// bit p of the answer is the pane step whose piece is p.
//
// SAFETY. The reader runs only when the code at both places is DB3's own, byte for byte (kCallbackCode,
// kLoadCode): a build whose code differs answers "unknown", as does any read that fails, a level with no glass data,
// or a threshold of 0. "unknown" prices every pane as intact, which is the rule before this file. It writes nothing.
#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// Pure: no engine access here. The plugin's reader of the engine's memory is glass_engine_read (botnav_plugin.cpp).
namespace botnav::glass_live {

constexpr std::uint32_t kCallback = 0x505560;   // the brush test's callback
constexpr std::uint32_t kLoad = 0x5053ad;       // where the map load points kPieces at the level's glass struct
constexpr std::uint32_t kPieces = 0x1a39df4;    // -> struct { pieces*, count, ... }
constexpr std::uint32_t kThreshold = 0x1a39dfc; // -> glass_damageToDestroy's dvar
constexpr std::uint32_t kStride = 12, kDvarValue = 0xC;
constexpr std::size_t kMaxPieces = 2048;        // = botnav::kMaxGlassPieces (BNAV v3's u16 pieces; bootleg has 956)
constexpr std::uint16_t kGone = 0xFFFF;

// 0x505560..0x5055b3: the three tests, with 0x1a39df4, the stride, 0xFFFF, 0x1a39dfc and +0xC in them.
inline constexpr std::array<std::uint8_t, 84> kCallbackCode = {
    0x8b, 0x0d, 0xf4, 0x9d, 0xa3, 0x01, 0x8b, 0x44, 0x24, 0x04, 0x8b, 0x11, 0x8d, 0x04, 0x40, 0x8d, 0x04, 0x82, 0x0f,
    0xb7, 0x00, 0xb9, 0xff, 0xff, 0x00, 0x00, 0x66, 0x3b, 0xc1, 0x75, 0x10, 0xb8, 0x03, 0x00, 0x00, 0x00, 0x33, 0xd2,
    0x83, 0xf8, 0x02, 0x0f, 0x9c, 0xc2, 0x8a, 0xc2, 0xc3, 0x8b, 0x15, 0xfc, 0x9d, 0xa3, 0x01, 0x66, 0x3b, 0x42, 0x0c,
    0x72, 0x0f, 0xb8, 0x02, 0x00, 0x00, 0x00, 0x33, 0xd2, 0x3b, 0xc0, 0x0f, 0x9c, 0xc2, 0x8a, 0xc2, 0xc3, 0x8b, 0x0d,
    0xec, 0x9d, 0xa3, 0x01, 0x66, 0x3b, 0x41, 0x0c};
// 0x5053ad..0x5053c2: [0x1a39df4] = [0x1a39924]; count = [eax+4]; pieces = [eax]; count * 12.
inline constexpr std::array<std::uint8_t, 22> kLoadCode = {
    0xa1, 0x24, 0x99, 0xa3, 0x01, 0xa3, 0xf4, 0x9d, 0xa3, 0x01, 0x8b, 0x48, 0x04, 0x8b, 0x10, 0x8d, 0x0c, 0x49,
    0x03, 0xc9, 0x03, 0xc9};

struct State {
    bool known = false;            // false: price every pane as intact
    std::string why;               // what made it unknown
    std::uint32_t count = 0;       // pieces the engine holds this level
    std::uint32_t threshold = 0;   // glass_damageToDestroy now
    int broken_count = 0;          // pieces read broken, of the first kMaxPieces
    std::bitset<kMaxPieces> broken{};
    std::array<std::uint16_t, kMaxPieces> word{};  // each piece's damage word, as read (the probe prints it)
};

// The decode apart from the engine. read(address, out, n) copies n bytes from the address or answers false. Pure,
// so the host tests it against a fake memory image (botnav_host.cpp, test_glass_live).
template <class Read>
State decode(Read&& read) {
    State s;
    auto fail = [&](const char* why) { s = State{}; s.why = why; return s; };
    std::array<std::uint8_t, kCallbackCode.size()> code{};
    if (!read(kCallback, code.data(), code.size())) return fail("callback code unreadable");
    if (code != kCallbackCode) return fail("callback code is not DB3's");
    std::array<std::uint8_t, kLoadCode.size()> load{};
    if (!read(kLoad, load.data(), load.size())) return fail("map-load code unreadable");
    if (load != kLoadCode) return fail("map-load code is not DB3's");
    std::uint32_t st = 0, pieces = 0, count = 0, dvar = 0;
    std::uint16_t threshold = 0;
    if (!read(kPieces, &st, 4)) return fail("glass pointer unreadable");
    if (!st) return fail("no glass data: no level loaded");
    if (!read(st, &pieces, 4) || !read(st + 4, &count, 4)) return fail("glass data unreadable");
    if (!read(kThreshold, &dvar, 4) || !dvar || !read(dvar + kDvarValue, &threshold, 2))
        return fail("glass_damageToDestroy unreadable");
    if (!threshold) return fail("glass_damageToDestroy reads 0");
    const std::uint32_t n = std::min<std::uint32_t>(count, kMaxPieces);
    if (n) {
        if (!pieces) return fail("glass pieces pointer is 0");
        std::vector<std::uint8_t> raw(static_cast<std::size_t>(n) * kStride);
        if (!read(pieces, raw.data(), raw.size())) return fail("glass pieces unreadable");
        for (std::uint32_t p = 0; p < n; ++p) {
            std::uint16_t w = 0;
            std::memcpy(&w, raw.data() + p * kStride, 2);
            s.word[p] = w;
            if (w == kGone || w >= threshold) {
                s.broken.set(p);
                ++s.broken_count;
            }
        }
    }
    s.count = count;
    s.threshold = threshold;
    s.known = true;
    return s;
}

}  // namespace botnav::glass_live
