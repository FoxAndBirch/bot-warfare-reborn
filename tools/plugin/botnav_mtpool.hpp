// SCRIPT STRING MEMORY (optimization, 2026-11-06; work item mtpool-dll-print, nav's ask for split asset jobs): what the
// engine's script allocator can still serve, read in the plugin so a job prints it at the moments it chooses (the scene
// begin, a part's end, done) instead of relying on an external capture.
//
// The layout is NOTES "Blocks are aligned (0x562080)" and tools/agentlab/mtpool_aligned.py, read again against iw5mp.exe
// DB3 (sha256 db3e87dc...) for this code:
//   0x561f90, the initializer: push 0x2000; push 0xff; push 0x1e2ff00 (a memset of the 8,192-byte BITMAP at 0x1e2ff00),
//     the pool's base 0x1d6ff00 stored at 0x1e32000, then `and [0x1e2ff00], 0x7fffffff` (unit 0 means "none").
//   0x562080, MT_AllocIndex: a request is served if and only if an ALIGNED free block of its size class exists (1, 2, 4
//     ... 8,192 units of 12 bytes); blocks of 1-16 units sit inside one 32-bit word at a multiple of their size, larger
//     ones are 2^(class-5) whole words, all 0xffffffff, at a multiple of that many words.
// A set bit is a FREE unit, and bit 31 of a word is that word's first unit (the allocator's 31 - bsr).
//
// What it gives: free units; the aligned free blocks of each size 1 ... 8,192 (the figure a request needs); and the
// bitmap itself as run lengths, so mtpool_aligned.py can recount it (print the inputs, never only the verdict).
//
// SAFETY. It reads only when the code at both places is DB3's own, byte for byte (kInitCode, kAllocCode); a build whose
// code differs answers "unknown", as does any failed read. It writes nothing.
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace botnav::mtpool {

constexpr std::uint32_t kInit = 0x561f90;     // the initializer that fills the bitmap
constexpr std::uint32_t kAlloc = 0x562080;    // MT_AllocIndex
constexpr std::uint32_t kBitmap = 0x1e2ff00;  // 2,048 words
constexpr std::size_t kWords = 2048, kBytes = kWords * 4;
constexpr int kClasses = 14;                  // block sizes 1, 2, 4 ... 8,192 units

// 0x561f90..0x561fb7: push 0x2000; push 0xff; push 0x1e2ff00; mov [0x1e32000], 0x1d6ff00; call; and [0x1e2ff00], 0x7fffffff
inline constexpr std::array<std::uint8_t, 40> kInitCode = {
    0x68, 0x00, 0x20, 0x00, 0x00, 0x68, 0xff, 0x00, 0x00, 0x00, 0x68, 0x00, 0xff, 0xe2, 0x01, 0xc7, 0x05, 0x00, 0x20, 0xe3,
    0x01, 0x00, 0xff, 0xd6, 0x01, 0xe8, 0x72, 0x08, 0x1d, 0x00, 0x81, 0x25, 0x00, 0xff, 0xe2, 0x01, 0xff, 0xff, 0xff, 0x7f};
// 0x562080..0x56209f: MT_AllocIndex's head (the size class, the per-class start table 0x1e31f14, the jump table)
inline constexpr std::array<std::uint8_t, 32> kAllocCode = {
    0x83, 0xec, 0x0c, 0x53, 0x55, 0x56, 0x8b, 0x74, 0x24, 0x1c, 0x57, 0xe8, 0x80, 0xff, 0xff, 0xff,
    0x8b, 0x1c, 0x85, 0x14, 0x1f, 0xe3, 0x01, 0x89, 0x44, 0x24, 0x18, 0x89, 0x5c, 0x24, 0x14, 0x83};

struct State {
    bool known = false;
    std::string why;
    std::uint32_t free_units = 0;
    std::array<std::uint32_t, kClasses> aligned{};   // aligned free blocks of 2^c units
    std::string runs;                                // "F:L,L,L..." the first unit's state, then alternating run lengths
};

// Pure over the words, so the host tests it without an engine.
inline void count(const std::array<std::uint32_t, kWords>& w, State& s) {
    s.free_units = 0;
    s.aligned.fill(0);
    for (const auto x : w) {
        std::uint32_t v = x;
        while (v) { v &= v - 1; ++s.free_units; }
        // 1 ... 16 units inside the word, at a multiple of the size; bit 31 is unit 0
        for (int c = 0; c <= 4; ++c) {
            const int size = 1 << c;
            const std::uint32_t mask = size == 32 ? 0xffffffffu : ((1u << size) - 1u);
            for (int u = 0; u < 32; u += size) {
                const int shift = 32 - u - size;
                if (((x >> shift) & mask) == mask) ++s.aligned[static_cast<std::size_t>(c)];
            }
        }
    }
    for (int c = 5; c < kClasses; ++c) {
        const std::size_t n = std::size_t(1) << (c - 5);
        for (std::size_t at = 0; at + n <= kWords; at += n) {
            bool all = true;
            for (std::size_t k = 0; k < n && all; ++k) all = w[at + k] == 0xffffffffu;
            if (all) ++s.aligned[static_cast<std::size_t>(c)];
        }
    }
    // runs over the 65,536 units in the allocator's order
    s.runs.clear();
    bool cur = (w[0] >> 31) & 1u;
    s.runs = cur ? "1:" : "0:";
    std::uint32_t len = 0;
    bool first = true;
    for (std::size_t i = 0; i < kWords; ++i)
        for (int b = 31; b >= 0; --b) {
            const bool bit = (w[i] >> b) & 1u;
            if (bit == cur) { ++len; continue; }
            s.runs += (first ? "" : ",") + std::to_string(len);
            first = false;
            cur = bit;
            len = 1;
        }
    s.runs += (first ? "" : ",") + std::to_string(len);
}

template <class Read>
State decode(Read&& read) {
    State s;
    auto fail = [&](const char* why) { s = State{}; s.why = why; return s; };
    std::array<std::uint8_t, kInitCode.size()> init{};
    if (!read(kInit, init.data(), init.size())) return fail("initializer code unreadable");
    if (init != kInitCode) return fail("initializer code is not DB3's");
    std::array<std::uint8_t, kAllocCode.size()> alloc{};
    if (!read(kAlloc, alloc.data(), alloc.size())) return fail("allocator code unreadable");
    if (alloc != kAllocCode) return fail("allocator code is not DB3's");
    std::array<std::uint32_t, kWords> words{};
    if (!read(kBitmap, words.data(), kBytes)) return fail("bitmap unreadable");
    s.known = true;
    count(words, s);
    return s;
}

}  // namespace botnav::mtpool
