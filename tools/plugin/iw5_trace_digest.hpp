// SHA-256 for the exact engine file pin. No engine API or file access here.
//
// STREAMED (optimization, 2026-11-05): Sha256 takes its input in pieces and never copies it. The old
// sha256(span) copied the whole input into a padded vector first, so pinning a 68 MiB 8 u floor briefly took
// two copies of it. sha256(span) now runs through Sha256 and answers byte for byte as before (the host test
// checks the FIPS vectors and the old copy's answers on every length 0-300 and on 1 MiB).
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <span>
#include <sstream>
#include <string>
#include <vector>
namespace botnav::iw5 {
class Sha256 {
    static constexpr std::uint32_t k[] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    std::array<std::uint32_t,8> h_ = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                                     0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    unsigned char block_[64] = {};
    std::size_t filled_ = 0;
    std::uint64_t total_ = 0;
    static std::uint32_t rotr(std::uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }
    void compress(const unsigned char* p) {
        std::uint32_t w[64] = {};
        for (unsigned i = 0; i < 16; ++i)
            for (unsigned j = 0; j < 4; ++j) w[i] = (w[i] << 8) | p[i * 4 + j];
        for (unsigned i = 16; i < 64; ++i) {
            const auto x = w[i-15], y = w[i-2];
            w[i] = w[i-16] + (rotr(x,7) ^ rotr(x,18) ^ (x>>3)) + w[i-7] +
                   (rotr(y,17) ^ rotr(y,19) ^ (y>>10));
        }
        auto v = h_;
        for (unsigned i = 0; i < 64; ++i) {
            const auto t1 = v[7] + (rotr(v[4],6)^rotr(v[4],11)^rotr(v[4],25)) +
                            ((v[4]&v[5])^(~v[4]&v[6])) + k[i] + w[i];
            const auto t2 = (rotr(v[0],2)^rotr(v[0],13)^rotr(v[0],22)) +
                            ((v[0]&v[1])^(v[0]&v[2])^(v[1]&v[2]));
            for (unsigned j = 7; j > 0; --j) v[j] = v[j-1];
            v[4] += t1; v[0] = t1 + t2;
        }
        for (unsigned i = 0; i < 8; ++i) h_[i] += v[i];
    }
public:
    void update(const unsigned char* p, std::size_t n) {
        total_ += n;
        if (filled_) {
            const std::size_t take = std::min<std::size_t>(64 - filled_, n);
            std::memcpy(block_ + filled_, p, take);
            filled_ += take; p += take; n -= take;
            if (filled_ < 64) return;
            compress(block_); filled_ = 0;
        }
        for (; n >= 64; p += 64, n -= 64) compress(p);
        if (n) { std::memcpy(block_, p, n); filled_ = n; }
    }
    // The digest, once: the padding goes through update, so total_ is read before it moves.
    std::string hex() {
        const std::uint64_t bits = total_ * 8;
        const unsigned char one = 0x80, zero = 0;
        update(&one, 1);
        while (filled_ != 56) update(&zero, 1);
        unsigned char len[8];
        for (int i = 0; i < 8; ++i) len[i] = static_cast<unsigned char>(bits >> ((7 - i) * 8));
        update(len, 8);
        std::ostringstream out; out << std::hex << std::setfill('0');
        for (auto x : h_) out << std::setw(8) << x;
        return out.str();
    }
};
inline std::string sha256(std::span<const unsigned char> input) {
    Sha256 s;
    s.update(input.data(), input.size());
    return s.hex();
}
} // namespace botnav::iw5
