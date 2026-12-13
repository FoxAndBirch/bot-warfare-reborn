// Pure C++20 RFC 1951 Inflate + PKZIP archive reader for bwr-updater.exe.
// Zero external dependencies, streaming per-entry reads (low RAM on x86).
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace bwr_zip {

// ------------------------------------------------------------------ IEEE CRC-32

inline uint32_t crc32_bytes(const void* data, size_t len) {
    static const std::array<uint32_t, 256> kTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    uint32_t crc = 0xFFFFFFFFu;
    const auto* p = reinterpret_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        crc = kTable[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

// ------------------------------------------------------------------ RFC 1951 Inflate

namespace detail {

struct BitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;

    bool ensure(int n) {
        while (bitcnt < n) {
            if (pos >= size) return false;
            bitbuf |= (static_cast<uint32_t>(data[pos++]) << bitcnt);
            bitcnt += 8;
        }
        return true;
    }

    bool read_bits(int n, uint32_t* out) {
        if (n == 0) {
            *out = 0;
            return true;
        }
        if (!ensure(n)) return false;
        *out = bitbuf & ((1u << n) - 1u);
        bitbuf >>= n;
        bitcnt -= n;
        return true;
    }

    void align_byte() {
        const int drop = bitcnt & 7;
        bitbuf >>= drop;
        bitcnt -= drop;
    }

    bool read_aligned_u16(uint16_t* out) {
        uint32_t v = 0;
        if (!read_bits(16, &v)) return false;
        *out = static_cast<uint16_t>(v);
        return true;
    }

    bool read_aligned_bytes(uint8_t* dst, size_t n) {
        while (bitcnt >= 8 && n > 0) {
            *dst++ = static_cast<uint8_t>(bitbuf & 0xFFu);
            bitbuf >>= 8;
            bitcnt -= 8;
            --n;
        }
        if (bitcnt != 0) return false;
        if (pos + n > size) return false;
        if (n > 0) {
            std::memcpy(dst, data + pos, n);
            pos += n;
        }
        return true;
    }
};

struct HuffTable {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> count{};
    std::vector<uint16_t> symbols;
    int max_len = 0;

    bool build(const uint8_t* lengths, int num_syms) {
        count.fill(0);
        max_len = 0;
        for (int i = 0; i < num_syms; ++i) {
            if (lengths[i] > kMaxBits) return false;
            if (lengths[i] > 0) {
                ++count[lengths[i]];
                if (lengths[i] > max_len) max_len = lengths[i];
            }
        }
        if (max_len == 0) {
            symbols.clear();
            return true;
        }
        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= count[len];
            if (left < 0) return false;  // Over-subscribed code
        }
        std::array<int, kMaxBits + 1> offsets{};
        int total = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            offsets[len] = total;
            total += count[len];
        }
        symbols.assign(static_cast<size_t>(total), 0);
        for (int sym = 0; sym < num_syms; ++sym) {
            const int l = lengths[sym];
            if (l != 0) {
                symbols[static_cast<size_t>(offsets[l]++)] = static_cast<uint16_t>(sym);
            }
        }
        return true;
    }

    bool decode(BitReader& br, uint16_t* out_sym) const {
        if (max_len == 0) return false;
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= max_len; ++len) {
            uint32_t bit = 0;
            if (!br.read_bits(1, &bit)) return false;
            code |= static_cast<int>(bit);
            const int cnt = count[len];
            if (code - cnt < first) {
                const int idx = index + (code - first);
                if (idx < 0 || static_cast<size_t>(idx) >= symbols.size()) return false;
                *out_sym = symbols[static_cast<size_t>(idx)];
                return true;
            }
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        return false;
    }
};

inline bool decode_huffman_block(BitReader& br, const HuffTable& litlen, const HuffTable& dist,
                                 std::vector<uint8_t>& out, size_t max_out_bytes) {
    static constexpr uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    while (true) {
        uint16_t sym = 0;
        if (!litlen.decode(br, &sym)) return false;
        if (sym < 256u) {
            if (out.size() >= max_out_bytes) return false;
            out.push_back(static_cast<uint8_t>(sym));
        } else if (sym == 256u) {
            return true;
        } else {
            const uint16_t lidx = static_cast<uint16_t>(sym - 257u);
            if (lidx >= 29u) return false;
            uint32_t extra = 0;
            if (!br.read_bits(kLenExtra[lidx], &extra)) return false;
            const size_t length = static_cast<size_t>(kLenBase[lidx]) + extra;

            uint16_t dsym = 0;
            if (!dist.decode(br, &dsym) || dsym >= 30u) return false;
            uint32_t dextra = 0;
            if (!br.read_bits(kDistExtra[dsym], &dextra)) return false;
            const size_t distance = static_cast<size_t>(kDistBase[dsym]) + dextra;

            if (distance == 0 || distance > out.size()) return false;
            if (out.size() + length > max_out_bytes) return false;
            for (size_t i = 0; i < length; ++i) {
                out.push_back(out[out.size() - distance]);
            }
        }
    }
}

inline uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace detail

inline bool inflate_raw(const void* src, size_t src_len, std::vector<uint8_t>* out,
                        size_t max_out_bytes = 256ull * 1024 * 1024) {
    out->clear();
    detail::BitReader br;
    br.data = reinterpret_cast<const uint8_t*>(src);
    br.size = src_len;

    static const detail::HuffTable kFixedLit = []() {
        uint8_t lens[288];
        for (int i = 0; i <= 143; ++i) lens[i] = 8;
        for (int i = 144; i <= 255; ++i) lens[i] = 9;
        for (int i = 256; i <= 279; ++i) lens[i] = 7;
        for (int i = 280; i <= 287; ++i) lens[i] = 8;
        detail::HuffTable t;
        t.build(lens, 288);
        return t;
    }();
    static const detail::HuffTable kFixedDist = []() {
        uint8_t lens[32];
        for (int i = 0; i < 32; ++i) lens[i] = 5;
        detail::HuffTable t;
        t.build(lens, 32);
        return t;
    }();

    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!br.read_bits(1, &bfinal) || !br.read_bits(2, &btype)) return false;

        if (btype == 0u) {
            br.align_byte();
            uint16_t len = 0, nlen = 0;
            if (!br.read_aligned_u16(&len) || !br.read_aligned_u16(&nlen)) return false;
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) return false;
            if (out->size() + len > max_out_bytes) return false;
            const size_t base = out->size();
            out->resize(base + len);
            if (!br.read_aligned_bytes(out->data() + base, len)) return false;
        } else if (btype == 1u) {
            if (!detail::decode_huffman_block(br, kFixedLit, kFixedDist, *out, max_out_bytes)) return false;
        } else if (btype == 2u) {
            uint32_t hlit = 0, hdist = 0, hclen = 0;
            if (!br.read_bits(5, &hlit) || !br.read_bits(5, &hdist) || !br.read_bits(4, &hclen)) return false;
            const int nlit = static_cast<int>(hlit) + 257;
            const int ndist = static_cast<int>(hdist) + 1;
            const int nclen = static_cast<int>(hclen) + 4;
            if (nlit > 286 || ndist > 30) return false;

            static constexpr uint8_t kClOrder[19] = {
                16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
            };
            uint8_t cl_lens[19] = {};
            for (int i = 0; i < nclen; ++i) {
                uint32_t v = 0;
                if (!br.read_bits(3, &v)) return false;
                cl_lens[kClOrder[i]] = static_cast<uint8_t>(v);
            }
            detail::HuffTable cl_tab;
            if (!cl_tab.build(cl_lens, 19)) return false;

            std::vector<uint8_t> lengths(static_cast<size_t>(nlit + ndist), 0);
            int idx = 0;
            while (idx < nlit + ndist) {
                uint16_t sym = 0;
                if (!cl_tab.decode(br, &sym)) return false;
                if (sym < 16u) {
                    lengths[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
                } else if (sym == 16u) {
                    if (idx == 0) return false;
                    uint32_t rep = 0;
                    if (!br.read_bits(2, &rep)) return false;
                    const int cnt = static_cast<int>(rep) + 3;
                    if (idx + cnt > nlit + ndist) return false;
                    const uint8_t prev = lengths[static_cast<size_t>(idx - 1)];
                    for (int k = 0; k < cnt; ++k) lengths[static_cast<size_t>(idx++)] = prev;
                } else if (sym == 17u) {
                    uint32_t rep = 0;
                    if (!br.read_bits(3, &rep)) return false;
                    const int cnt = static_cast<int>(rep) + 3;
                    if (idx + cnt > nlit + ndist) return false;
                    idx += cnt;  // already zeroed
                } else if (sym == 18u) {
                    uint32_t rep = 0;
                    if (!br.read_bits(7, &rep)) return false;
                    const int cnt = static_cast<int>(rep) + 11;
                    if (idx + cnt > nlit + ndist) return false;
                    idx += cnt;  // already zeroed
                } else {
                    return false;
                }
            }

            if (lengths[256] == 0) return false;  // EOB must be present
            detail::HuffTable lit_tab, dist_tab;
            if (!lit_tab.build(lengths.data(), nlit)) return false;
            if (!dist_tab.build(lengths.data() + nlit, ndist)) return false;
            if (!detail::decode_huffman_block(br, lit_tab, dist_tab, *out, max_out_bytes)) return false;
        } else {
            return false;
        }
    } while (!bfinal);

    return true;
}

// ------------------------------------------------------------------ Streaming PKZIP Reader

struct ZipEntryInfo {
    std::string name;
    uint16_t flags = 0;
    uint16_t method = 0;
    uint32_t crc32 = 0;
    uint32_t comp_size = 0;
    uint32_t uncomp_size = 0;
    uint32_t local_header_offset = 0;
    bool is_dir = false;
};

class ZipReader {
public:
    bool open(const std::filesystem::path& path, std::string* err = nullptr) {
        close();
        in_.open(path, std::ios::binary);
        if (!in_) {
            if (err) *err = "could not open zip archive";
            return false;
        }
        in_.seekg(0, std::ios::end);
        const std::streamoff end_off = in_.tellg();
        if (end_off < 22) {
            if (err) *err = "zip archive too small";
            return false;
        }
        file_size_ = static_cast<uint64_t>(end_off);

        // Locate End of Central Directory (0x06054b50) within trailing 64 KB + 22 bytes.
        const size_t tail_len = static_cast<size_t>(std::min<uint64_t>(file_size_, 65557ull));
        std::vector<uint8_t> tail(tail_len);
        in_.seekg(static_cast<std::streamoff>(file_size_ - tail_len), std::ios::beg);
        in_.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail_len));
        if (!in_) {
            if (err) *err = "failed reading zip tail";
            return false;
        }

        size_t eocd_pos = std::string::npos;
        for (size_t i = tail_len - 22 + 1; i > 0; --i) {
            const size_t off = i - 1;
            if (detail::read_u32_le(tail.data() + off) == 0x06054b50u) {
                const uint16_t comment_len = detail::read_u16_le(tail.data() + off + 20);
                if (off + 22 + comment_len == tail_len) {
                    eocd_pos = off;
                    break;
                }
            }
        }
        if (eocd_pos == std::string::npos) {
            if (err) *err = "zip EOCD record not found";
            return false;
        }

        const uint16_t disk_no = detail::read_u16_le(tail.data() + eocd_pos + 4);
        const uint16_t cd_disk = detail::read_u16_le(tail.data() + eocd_pos + 6);
        const uint16_t num_entries = detail::read_u16_le(tail.data() + eocd_pos + 10);
        const uint32_t cd_size = detail::read_u32_le(tail.data() + eocd_pos + 12);
        const uint32_t cd_offset = detail::read_u32_le(tail.data() + eocd_pos + 16);
        if (disk_no != 0 || cd_disk != 0) {
            if (err) *err = "multi-disk zip archives unsupported";
            return false;
        }
        if (static_cast<uint64_t>(cd_offset) + cd_size > file_size_) {
            if (err) *err = "corrupt zip central directory bounds";
            return false;
        }

        std::vector<uint8_t> cd(cd_size);
        in_.seekg(static_cast<std::streamoff>(cd_offset), std::ios::beg);
        in_.read(reinterpret_cast<char*>(cd.data()), static_cast<std::streamsize>(cd_size));
        if (!in_) {
            if (err) *err = "failed reading zip central directory";
            return false;
        }

        entries_.clear();
        entries_.reserve(num_entries);
        size_t pos = 0;
        for (uint16_t idx = 0; idx < num_entries; ++idx) {
            if (pos + 46 > cd.size()) {
                if (err) *err = "truncated zip central directory entry";
                return false;
            }
            if (detail::read_u32_le(cd.data() + pos) != 0x02014b50u) {
                if (err) *err = "invalid zip central directory signature";
                return false;
            }
            ZipEntryInfo e;
            e.flags = detail::read_u16_le(cd.data() + pos + 8);
            e.method = detail::read_u16_le(cd.data() + pos + 10);
            e.crc32 = detail::read_u32_le(cd.data() + pos + 16);
            e.comp_size = detail::read_u32_le(cd.data() + pos + 20);
            e.uncomp_size = detail::read_u32_le(cd.data() + pos + 24);
            const uint16_t name_len = detail::read_u16_le(cd.data() + pos + 28);
            const uint16_t extra_len = detail::read_u16_le(cd.data() + pos + 30);
            const uint16_t comment_len = detail::read_u16_le(cd.data() + pos + 32);
            e.local_header_offset = detail::read_u32_le(cd.data() + pos + 42);
            const size_t next_pos = pos + 46 + name_len + extra_len + comment_len;
            if (next_pos > cd.size()) {
                if (err) *err = "truncated zip central directory variable fields";
                return false;
            }
            e.name.assign(reinterpret_cast<const char*>(cd.data() + pos + 46), name_len);
            e.is_dir = !e.name.empty() && e.name.back() == '/';
            entries_.push_back(std::move(e));
            pos = next_pos;
        }
        return true;
    }

    void close() {
        if (in_.is_open()) in_.close();
        entries_.clear();
        file_size_ = 0;
    }

    const std::vector<ZipEntryInfo>& entries() const { return entries_; }

    bool read_entry(const ZipEntryInfo& e, std::vector<uint8_t>* out, std::string* err = nullptr,
                    size_t max_entry_bytes = 256ull * 1024 * 1024) {
        if (!in_.is_open()) {
            if (err) *err = "zip reader not open";
            return false;
        }
        if ((e.flags & 0x0001u) != 0) {
            if (err) *err = "encrypted zip entry unsupported: " + e.name;
            return false;
        }
        if (e.method != 0u && e.method != 8u) {
            if (err) *err = "unsupported zip compression method for: " + e.name;
            return false;
        }
        if (e.uncomp_size > max_entry_bytes) {
            if (err) *err = "zip entry exceeds size limit: " + e.name;
            return false;
        }
        if (static_cast<uint64_t>(e.local_header_offset) + 30ull > file_size_) {
            if (err) *err = "invalid local header offset for: " + e.name;
            return false;
        }

        uint8_t lfh[30] = {};
        in_.seekg(static_cast<std::streamoff>(e.local_header_offset), std::ios::beg);
        in_.read(reinterpret_cast<char*>(lfh), sizeof(lfh));
        if (!in_ || detail::read_u32_le(lfh) != 0x04034b50u) {
            if (err) *err = "corrupt local file header for: " + e.name;
            return false;
        }
        const uint16_t l_name_len = detail::read_u16_le(lfh + 26);
        const uint16_t l_extra_len = detail::read_u16_le(lfh + 28);
        const uint64_t data_off = static_cast<uint64_t>(e.local_header_offset) + 30ull + l_name_len + l_extra_len;
        if (data_off + e.comp_size > file_size_) {
            if (err) *err = "truncated zip entry payload for: " + e.name;
            return false;
        }

        std::vector<uint8_t> comp(e.comp_size);
        if (e.comp_size > 0) {
            in_.seekg(static_cast<std::streamoff>(data_off), std::ios::beg);
            in_.read(reinterpret_cast<char*>(comp.data()), static_cast<std::streamsize>(e.comp_size));
            if (!in_) {
                if (err) *err = "failed reading zip entry payload: " + e.name;
                return false;
            }
        }

        if (e.method == 0u) {
            if (e.comp_size != e.uncomp_size) {
                if (err) *err = "stored zip entry size mismatch: " + e.name;
                return false;
            }
            *out = std::move(comp);
        } else {
            out->reserve(e.uncomp_size);
            if (!inflate_raw(comp.data(), comp.size(), out, max_entry_bytes)) {
                if (err) *err = "inflate failed for zip entry: " + e.name;
                return false;
            }
        }

        if (out->size() != e.uncomp_size) {
            if (err) *err = "uncompressed size mismatch for: " + e.name;
            return false;
        }
        if (crc32_bytes(out->data(), out->size()) != e.crc32) {
            if (err) *err = "CRC-32 mismatch for: " + e.name;
            return false;
        }
        return true;
    }

private:
    std::ifstream in_;
    uint64_t file_size_ = 0;
    std::vector<ZipEntryInfo> entries_;
};

}  // namespace bwr_zip
