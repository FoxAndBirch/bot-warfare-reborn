// Playtester Feedback Kit report packer for bwded-host.exe (Release Plan Sec 5).
// Pure C++20 + Win32, zero external dependencies:
//   - Standard IEEE CRC-32 + RFC 1951 fixed-Huffman LZ77 DEFLATE + PKZIP + RFC 1952 GZIP
//   - Parses "!bug <note>" bookmarks from IW5 g_log ("Bot Warfare bookmark: ...")
//   - Slices +-45 s around every bookmark in *.bbox.jsonl (with BOOKMARK events injected)
//     so Discord reports stay strictly < 10 MB, and saves full-match .bbox.jsonl.gz locally
//   - Privacy-scrubs Windows usernames, local drive/UNC paths, and IPv4/IPv6 addresses
//   - Auto-prunes reports directory to last 5 match reports and max 500 MB
#pragma once

#include "bwded_common.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <set>
#include <utility>

namespace bwded {

inline constexpr uint64_t kMaxDiscordZipBytes = 10ull * 1024 * 1024;            // 10 MB hard Discord cap
inline constexpr uint64_t kMaxZipWithDemoBytes = 9ull * 1024 * 1024;            // 9 MB cap when embedding .demo
inline constexpr int64_t kBookmarkHalfWindowMs = 45000;                         // +-45 seconds
inline constexpr size_t kDefaultMaxReports = 5;
inline constexpr uint64_t kDefaultMaxReportsBytes = 500ull * 1024 * 1024;
inline constexpr uint64_t kDefaultMaxFullTraceRawBytes = 0;                     // 0 = unlimited by default (streaming 4 MB chunks use ~11 MB RSS)
inline constexpr size_t kGzipChunkTargetBytes = 4ull * 1024 * 1024;             // 4 MB multi-member gzip chunks
inline constexpr size_t kMaxCandidateSliceBytes = 32ull * 1024 * 1024;          // 32 MB peak candidate slice budget
inline constexpr size_t kMaxCandidateMetaBytes = 2ull * 1024 * 1024;            // 2 MB cap on metadata lines
inline constexpr size_t kNoBookmarkHeaderScanBytes = 256ull * 1024;             // opening 256 KB scan for head/rules/phase/lobby

// ------------------------------------------------------------------ CRC-32 (IEEE 802.3)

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

// ------------------------------------------------------------------ RFC 1951 fixed-Huffman DEFLATE

namespace deflate_detail {

struct BitWriter {
    std::vector<uint8_t> out;
    uint32_t bitbuf = 0;
    int bitcnt = 0;

    void put_bits(uint32_t val, int n) {
        bitbuf |= (val << bitcnt);
        bitcnt += n;
        while (bitcnt >= 8) {
            out.push_back(static_cast<uint8_t>(bitbuf & 0xFFu));
            bitbuf >>= 8;
            bitcnt -= 8;
        }
    }

    void put_rev_bits(uint32_t code, int n) {
        uint32_t rev = 0;
        for (int i = 0; i < n; ++i) {
            rev = (rev << 1) | ((code >> i) & 1u);
        }
        put_bits(rev, n);
    }

    void flush() {
        if (bitcnt > 0) {
            out.push_back(static_cast<uint8_t>(bitbuf & 0xFFu));
            bitbuf = 0;
            bitcnt = 0;
        }
    }
};

inline void emit_fixed_litlen(BitWriter& bw, uint32_t sym) {
    if (sym <= 143u) {
        bw.put_rev_bits(0x30u + sym, 8);
    } else if (sym <= 255u) {
        bw.put_rev_bits(0x190u + (sym - 144u), 9);
    } else if (sym <= 279u) {
        bw.put_rev_bits(sym - 256u, 7);
    } else {
        bw.put_rev_bits(0xC0u + (sym - 280u), 8);
    }
}

inline void emit_match(BitWriter& bw, uint32_t length, uint32_t dist) {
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

    uint32_t lcode = 28;
    for (uint32_t i = 0; i < 28; ++i) {
        if (length < kLenBase[i + 1]) {
            lcode = i;
            break;
        }
    }
    emit_fixed_litlen(bw, 257u + lcode);
    if (kLenExtra[lcode] > 0) {
        bw.put_bits(length - kLenBase[lcode], kLenExtra[lcode]);
    }

    uint32_t dcode = 29;
    for (uint32_t i = 0; i < 29; ++i) {
        if (dist < kDistBase[i + 1]) {
            dcode = i;
            break;
        }
    }
    bw.put_rev_bits(dcode, 5);
    if (kDistExtra[dcode] > 0) {
        bw.put_bits(dist - kDistBase[dcode], kDistExtra[dcode]);
    }
}

}  // namespace deflate_detail

inline std::vector<uint8_t> deflate_fixed(const void* raw_data, size_t len) {
    const auto* data = reinterpret_cast<const uint8_t*>(raw_data);
    deflate_detail::BitWriter bw;
    bw.out.reserve(len / 3 + 32);

    // BFINAL=1 (1 bit), BTYPE=01 fixed Huffman (2 bits, LSB first -> 0b011 = 3)
    bw.put_bits(0x03u, 3);

    constexpr uint32_t kHashBits = 15;
    constexpr uint32_t kHashSize = 1u << kHashBits;
    constexpr uint32_t kWindow = 32768;
    constexpr uint32_t kMaxChain = 16;
    constexpr uint32_t kMaxMatch = 258;

    std::vector<int32_t> head(kHashSize, -1);
    std::vector<int32_t> prev(kWindow, -1);

    auto hash3 = [&](size_t pos) -> uint32_t {
        const uint32_t v = (static_cast<uint32_t>(data[pos]) << 16) |
                           (static_cast<uint32_t>(data[pos + 1]) << 8) |
                           static_cast<uint32_t>(data[pos + 2]);
        return ((v * 2654435761u) >> (32 - kHashBits)) & (kHashSize - 1u);
    };

    auto insert_pos = [&](size_t pos) {
        if (pos + 2 >= len) return;
        const uint32_t h = hash3(pos);
        prev[pos & (kWindow - 1u)] = head[h];
        head[h] = static_cast<int32_t>(pos);
    };

    size_t pos = 0;
    while (pos < len) {
        uint32_t best_len = 0;
        uint32_t best_dist = 0;

        if (pos + 2 < len) {
            const uint32_t h = hash3(pos);
            int32_t cand = head[h];
            uint32_t steps = 0;
            const size_t min_pos = (pos > kWindow) ? (pos - kWindow) : 0;
            const size_t max_len = std::min<size_t>(kMaxMatch, len - pos);

            while (cand >= 0 && static_cast<size_t>(cand) >= min_pos && steps < kMaxChain) {
                const size_t cpos = static_cast<size_t>(cand);
                if (data[cpos] == data[pos] &&
                    data[cpos + best_len] == data[pos + best_len]) {
                    size_t mlen = 0;
                    while (mlen < max_len && data[cpos + mlen] == data[pos + mlen]) {
                        ++mlen;
                    }
                    if (mlen >= 3 && mlen > best_len) {
                        best_len = static_cast<uint32_t>(mlen);
                        best_dist = static_cast<uint32_t>(pos - cpos);
                        if (best_len >= 64) break;
                    }
                }
                const int32_t next_cand = prev[cpos & (kWindow - 1u)];
                if (next_cand >= cand) break;
                cand = next_cand;
                ++steps;
            }
        }

        if (best_len >= 3) {
            deflate_detail::emit_match(bw, best_len, best_dist);
            if (best_len < 16) {
                const size_t end_ins = std::min(pos + best_len, len);
                for (size_t k = pos; k < end_ins; ++k) insert_pos(k);
            } else {
                // Standard deflate_fast heuristic: skip intermediate hash inserts on long matches.
                insert_pos(pos);
            }
            pos += best_len;
        } else {
            deflate_detail::emit_fixed_litlen(bw, data[pos]);
            insert_pos(pos);
            ++pos;
        }
    }

    deflate_detail::emit_fixed_litlen(bw, 256u);  // End-of-block
    bw.flush();
    return bw.out;
}

// ------------------------------------------------------------------ GZIP (RFC 1952) & PKZIP

inline std::vector<uint8_t> gzip_compress(const void* data, size_t len) {
    const uint32_t crc = crc32_bytes(data, len);
    const std::vector<uint8_t> body = deflate_fixed(data, len);
    std::vector<uint8_t> out;
    out.reserve(10 + body.size() + 8);
    const uint8_t hdr[10] = {0x1Fu, 0x8Bu, 0x08u, 0x00u, 0, 0, 0, 0, 0x00u, 0x03u};
    out.insert(out.end(), hdr, hdr + 10);
    out.insert(out.end(), body.begin(), body.end());
    auto put_u32 = [&](uint32_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    };
    put_u32(crc);
    put_u32(static_cast<uint32_t>(len & 0xFFFFFFFFu));
    return out;
}

struct ZipEntry {
    std::string name;
    std::vector<uint8_t> data;
    uint32_t crc = 0;
    uint16_t method = 0;
    uint32_t raw_size = 0;
    uint32_t comp_size = 0;
};

class ZipArchiveBuilder {
public:
    void add_bytes(const std::string& name, const void* raw_data, size_t len) {
        ZipEntry e;
        e.name = name;
        e.crc = crc32_bytes(raw_data, len);
        e.raw_size = static_cast<uint32_t>(len);
        std::vector<uint8_t> comp = deflate_fixed(raw_data, len);
        if (comp.size() < len) {
            e.method = 8;  // DEFLATE
            e.data = std::move(comp);
        } else {
            e.method = 0;  // STORE
            const auto* p = reinterpret_cast<const uint8_t*>(raw_data);
            e.data.assign(p, p + len);
        }
        e.comp_size = static_cast<uint32_t>(e.data.size());
        entries_.push_back(std::move(e));
    }

    void add_text(const std::string& name, const std::string& text) {
        add_bytes(name, text.data(), text.size());
    }

    uint64_t estimated_zip_size() const {
        uint64_t total = 22;  // EOCD
        for (const auto& e : entries_) {
            total += 30 + e.name.size() + e.comp_size;  // local header + payload
            total += 46 + e.name.size();                // central dir entry
        }
        return total;
    }

    std::vector<uint8_t> serialize() const {
        std::vector<uint8_t> out;
        out.reserve(static_cast<size_t>(estimated_zip_size()));

        auto put16 = [&](uint16_t v) {
            out.push_back(static_cast<uint8_t>(v & 0xFFu));
            out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        };
        auto put32 = [&](uint32_t v) {
            out.push_back(static_cast<uint8_t>(v & 0xFFu));
            out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
            out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
            out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
        };

        std::vector<uint32_t> offsets;
        offsets.reserve(entries_.size());

        // Local file headers + payloads
        for (const auto& e : entries_) {
            offsets.push_back(static_cast<uint32_t>(out.size()));
            put32(0x04034B50u);  // signature
            put16(20);           // version needed (2.0)
            put16(0);            // flags
            put16(e.method);
            put16(0);            // mod time
            put16(0x5421u);      // mod date (deterministic)
            put32(e.crc);
            put32(e.comp_size);
            put32(e.raw_size);
            put16(static_cast<uint16_t>(e.name.size()));
            put16(0);            // extra len
            out.insert(out.end(), e.name.begin(), e.name.end());
            out.insert(out.end(), e.data.begin(), e.data.end());
        }

        const uint32_t cd_offset = static_cast<uint32_t>(out.size());
        for (size_t i = 0; i < entries_.size(); ++i) {
            const auto& e = entries_[i];
            put32(0x02014B50u);  // CD signature
            put16(20);           // version made by
            put16(20);           // version needed
            put16(0);            // flags
            put16(e.method);
            put16(0);            // mod time
            put16(0x5421u);      // mod date
            put32(e.crc);
            put32(e.comp_size);
            put32(e.raw_size);
            put16(static_cast<uint16_t>(e.name.size()));
            put16(0);            // extra len
            put16(0);            // comment len
            put16(0);            // disk start
            put16(0);            // internal attr
            put32(0);            // external attr
            put32(offsets[i]);
            out.insert(out.end(), e.name.begin(), e.name.end());
        }
        const uint32_t cd_size = static_cast<uint32_t>(out.size()) - cd_offset;

        // End of Central Directory
        put32(0x06054B50u);
        put16(0);
        put16(0);
        put16(static_cast<uint16_t>(entries_.size()));
        put16(static_cast<uint16_t>(entries_.size()));
        put32(cd_size);
        put32(cd_offset);
        put16(0);
        return out;
    }

private:
    std::vector<ZipEntry> entries_;
};

// ------------------------------------------------------------------ privacy scrubbing

namespace privacy_detail {

inline bool is_path_char(unsigned char c) {
    if (c <= 0x20 || c >= 0x7F) return false;
    switch (c) {
        case '"': case '\'': case '<': case '>': case '|':
        case ';': case ',': case '[': case ']': case '(': case ')':
        case '{': case '}':
            return false;
        default:
            return true;
    }
}

inline std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline bool parse_ipv4_at(const std::string& s, size_t pos, size_t* end_out) {
    if (pos > 0 && (std::isdigit(static_cast<unsigned char>(s[pos - 1])) || s[pos - 1] == '.')) {
        return false;
    }
    size_t p = pos;
    for (int oct = 0; oct < 4; ++oct) {
        if (oct > 0) {
            if (p >= s.size() || s[p] != '.') return false;
            ++p;
        }
        size_t dstart = p;
        int val = 0;
        while (p < s.size() && std::isdigit(static_cast<unsigned char>(s[p])) && (p - dstart) < 4) {
            val = val * 10 + (s[p] - '0');
            ++p;
        }
        if (p == dstart || (p - dstart) > 3 || val > 255) return false;
    }
    if (p < s.size() && (std::isdigit(static_cast<unsigned char>(s[p])) || s[p] == '.')) return false;
    *end_out = p;
    return true;
}

inline bool is_hex_char(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

inline bool parse_ipv6_at(const std::string& s, size_t pos, size_t* end_out) {
    size_t p = pos;
    const bool bracketed = (p < s.size() && s[p] == '[');
    if (bracketed) ++p;
    if (!bracketed && pos > 0 && (is_hex_char(static_cast<unsigned char>(s[pos - 1])) || s[pos - 1] == ':')) {
        return false;
    }
    size_t start = p;
    int colons = 0;
    int hex_digits = 0;
    bool has_double_colon = false;
    while (p < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[p]);
        if (is_hex_char(c)) {
            ++hex_digits;
            ++p;
        } else if (c == ':') {
            if (p + 1 < s.size() && s[p + 1] == ':') has_double_colon = true;
            ++colons;
            ++p;
        } else {
            break;
        }
    }
    if (bracketed) {
        if (p >= s.size() || s[p] != ']') return false;
        ++p;
    }
    // Require at least two colons with "::" (e.g. fe80::1) or >=3 colons with hex digits (avoid HH:MM:SS timestamps)
    const size_t body_len = p - start - (bracketed ? 1 : 0);
    if (hex_digits == 0 || body_len < 3) return false;
    if (!(has_double_colon && colons >= 2) && colons < 3) return false;
    // Exclude plain HH:MM:SS.mmm or 3-colon pure-decimal timestamps without hex letters if no ::
    if (!has_double_colon && colons < 4) return false;
    *end_out = p;
    return true;
}

inline const std::vector<std::string>& cached_local_usernames_lower() {
    static const std::vector<std::string> kCached = []() {
        std::vector<std::string> out;
        auto add_unique = [&](const std::string& raw) {
            if (raw.size() < 3) return;
            const std::string low = to_lower_ascii(raw);
            if (std::find(out.begin(), out.end(), low) == out.end()) {
                out.push_back(low);
            }
        };
        char buf[256] = {};
        DWORD n = GetEnvironmentVariableA("USERNAME", buf, sizeof(buf));
        if (n >= 3 && n < sizeof(buf)) add_unique(std::string(buf, n));
        n = GetEnvironmentVariableA("USERPROFILE", buf, sizeof(buf));
        if (n > 0 && n < sizeof(buf)) {
            const std::string base = fs::path(std::string(buf, n)).filename().string();
            add_unique(base);
        }
        return out;
    }();
    return kCached;
}

inline std::vector<std::string> detect_local_usernames() {
    return cached_local_usernames_lower();
}

}  // namespace privacy_detail

// Redact local drive/UNC paths, IPv4/IPv6 addresses, and Windows usernames.
inline std::string scrub_privacy_text(const std::string& input,
                                      const std::vector<std::string>& extra_usernames = {}) {
    std::string pass1;
    pass1.reserve(input.size());

    size_t i = 0;
    while (i < input.size()) {
        // 1. Windows drive path: [A-Za-z]:\... or [A-Za-z]:/...
        if (i + 2 < input.size() &&
            std::isalpha(static_cast<unsigned char>(input[i])) &&
            input[i + 1] == ':' &&
            (input[i + 2] == '\\' || input[i + 2] == '/') &&
            (i == 0 || !std::isalnum(static_cast<unsigned char>(input[i - 1])))) {
            size_t j = i + 3;
            while (j < input.size() && privacy_detail::is_path_char(static_cast<unsigned char>(input[j]))) {
                ++j;
            }
            const std::string seg = input.substr(i, j - i);
            // Keep only a harmless basename for known game/log extensions; otherwise fully redact.
            const size_t slash = seg.find_last_of("\\/");
            const std::string base = (slash != std::string::npos) ? seg.substr(slash + 1) : "";
            const std::string low_base = privacy_detail::to_lower_ascii(base);
            const bool keep_base = !base.empty() && (
                low_base.ends_with(".bna") || low_base.ends_with(".bnm1") ||
                low_base.ends_with(".btz") || low_base.ends_with(".bvo1") ||
                low_base.ends_with(".btc1") || low_base.ends_with(".bsk1") ||
                low_base.ends_with(".log") || low_base.ends_with(".jsonl") ||
                low_base.ends_with(".demo") || low_base.ends_with(".iwd") ||
                low_base.ends_with(".cfg"));
            pass1 += keep_base ? ("<LOCAL_PATH>/" + base) : "<LOCAL_PATH>";
            i = j;
            continue;
        }
        // 2. UNC path: \\server\share...
        if (i + 3 < input.size() && input[i] == '\\' && input[i + 1] == '\\' &&
            std::isalnum(static_cast<unsigned char>(input[i + 2]))) {
            size_t j = i + 2;
            while (j < input.size() && privacy_detail::is_path_char(static_cast<unsigned char>(input[j]))) {
                ++j;
            }
            pass1 += "<UNC_PATH>";
            i = j;
            continue;
        }
        // 3. IPv4
        size_t ip_end = 0;
        if (std::isdigit(static_cast<unsigned char>(input[i])) &&
            privacy_detail::parse_ipv4_at(input, i, &ip_end)) {
            pass1 += "<IP>";
            i = ip_end;
            continue;
        }
        // 4. IPv6
        if ((input[i] == '[' || privacy_detail::is_hex_char(static_cast<unsigned char>(input[i])) || input[i] == ':') &&
            privacy_detail::parse_ipv6_at(input, i, &ip_end)) {
            pass1 += "<IP>";
            i = ip_end;
            continue;
        }
        pass1.push_back(input[i]);
        ++i;
    }

    // 5. Case-insensitive username scrubbing (cached local usernames; skip copy when absent)
    const auto& local_names = privacy_detail::cached_local_usernames_lower();
    if (local_names.empty() && extra_usernames.empty()) return pass1;

    std::string cur = std::move(pass1);
    std::string low = privacy_detail::to_lower_ascii(cur);
    auto scrub_needle = [&](const std::string& needle) {
        if (needle.size() < 3) return;
        size_t hit = low.find(needle);
        if (hit == std::string::npos) return;
        std::string next;
        next.reserve(cur.size());
        size_t pos = 0;
        while (hit != std::string::npos) {
            next.append(cur, pos, hit - pos);
            next += "<USER>";
            pos = hit + needle.size();
            hit = low.find(needle, pos);
        }
        next.append(cur, pos, std::string::npos);
        cur = std::move(next);
        low = privacy_detail::to_lower_ascii(cur);
    };

    for (const auto& needle : local_names) {
        scrub_needle(needle);
    }
    for (const auto& raw_u : extra_usernames) {
        if (raw_u.size() >= 3) {
            scrub_needle(privacy_detail::to_lower_ascii(raw_u));
        }
    }
    return cur;
}

// ------------------------------------------------------------------ !bug bookmark parsing & trace slicing

struct BugBookmark {
    int64_t t_ms = 0;
    std::string map_name;
    std::string mode;
    int pos_x = 0;
    int pos_y = 0;
    int pos_z = 0;
    int bot_slot = -1;
    std::string bot_ref = "none";
    std::string note;
};

inline std::vector<BugBookmark> parse_bookmarks_from_glog(const std::string& glog) {
    std::vector<BugBookmark> out;
    const std::string tag = "Bot Warfare bookmark: ";
    std::istringstream ss(glog);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t at = line.find(tag);
        if (at == std::string::npos) continue;
        const std::string body = line.substr(at + tag.size());

        // Format: t <ms> map <map> mode <mode> pos <x,y,z> bot <slot> ref <ref> note <note...>
        BugBookmark bm;
        const size_t note_pos = body.find(" note ");
        const std::string head = (note_pos != std::string::npos) ? body.substr(0, note_pos) : body;
        bm.note = (note_pos != std::string::npos) ? body.substr(note_pos + 6) : "no note";

        std::istringstream hs(head);
        std::string k, v;
        bool has_t = false;
        while (hs >> k >> v) {
            if (k == "t") {
                try { bm.t_ms = std::stoll(v); has_t = true; } catch (...) {}
            } else if (k == "map") {
                bm.map_name = v;
            } else if (k == "mode") {
                bm.mode = v;
            } else if (k == "pos") {
                int x = 0, y = 0, z = 0;
                if (std::sscanf(v.c_str(), "%d,%d,%d", &x, &y, &z) == 3) {
                    bm.pos_x = x; bm.pos_y = y; bm.pos_z = z;
                }
            } else if (k == "bot") {
                try { bm.bot_slot = std::stoi(v); } catch (...) {}
            } else if (k == "ref") {
                bm.bot_ref = v;
            }
        }
        if (has_t) out.push_back(std::move(bm));
    }
    return out;
}

inline std::string format_bookmarks_txt(const std::vector<BugBookmark>& bms,
                                        const std::vector<std::string>& extra_usernames = {}) {
    if (bms.empty()) return "No !bug bookmarks recorded in this match.\n";
    std::ostringstream ss;
    ss << "# Bot Warfare Reborn Playtest Bug Bookmarks\n";
    for (size_t i = 0; i < bms.size(); ++i) {
        const auto& b = bms[i];
        ss << "[" << (i + 1) << "] t=" << b.t_ms << "ms (" << (b.t_ms / 1000) << "s)"
           << " map=" << b.map_name
           << " mode=" << b.mode
           << " pos=(" << b.pos_x << "," << b.pos_y << "," << b.pos_z << ")"
           << " bot=" << b.bot_slot << "(" << b.bot_ref << ")"
           << " note=" << b.note << "\n";
    }
    return scrub_privacy_text(ss.str(), extra_usernames);
}

inline std::string format_bookmark_jsonl(const BugBookmark& b,
                                         const std::vector<std::string>& extra_usernames = {}) {
    JsonVal j = JsonVal::make_obj();
    j.obj["k"] = JsonVal::make_str("BOOKMARK");
    j.obj["ms"] = JsonVal::make_int(b.t_ms);
    j.obj["map"] = JsonVal::make_str(b.map_name);
    j.obj["mode"] = JsonVal::make_str(b.mode);
    JsonVal pos = JsonVal::make_arr();
    pos.arr.push_back(JsonVal::make_int(b.pos_x));
    pos.arr.push_back(JsonVal::make_int(b.pos_y));
    pos.arr.push_back(JsonVal::make_int(b.pos_z));
    j.obj["pos"] = std::move(pos);
    j.obj["bot"] = JsonVal::make_int(b.bot_slot);
    j.obj["ref"] = JsonVal::make_str(b.bot_ref);
    j.obj["note"] = JsonVal::make_str(scrub_privacy_text(b.note, extra_usernames));
    // Compact single-line JSONL
    std::ostringstream ss;
    ss << "{\"k\":\"BOOKMARK\",\"ms\":" << b.t_ms
       << ",\"map\":" << json_escape(b.map_name)
       << ",\"mode\":" << json_escape(b.mode)
       << ",\"pos\":[" << b.pos_x << "," << b.pos_y << "," << b.pos_z << "]"
       << ",\"bot\":" << b.bot_slot
       << ",\"ref\":" << json_escape(b.bot_ref)
       << ",\"note\":" << json_escape(scrub_privacy_text(b.note, extra_usernames))
       << "}";
    return ss.str();
}

inline std::optional<int64_t> extract_jsonl_ms(const std::string& line) {
    size_t pos = line.find("\"ms\":");
    if (pos == std::string::npos) return std::nullopt;
    pos += 5;
    while (pos < line.size() && line[pos] == ' ') ++pos;
    if (pos >= line.size()) return std::nullopt;
    bool neg = false;
    if (line[pos] == '-') { neg = true; ++pos; }
    if (pos >= line.size() || !std::isdigit(static_cast<unsigned char>(line[pos]))) return std::nullopt;
    int64_t val = 0;
    while (pos < line.size() && std::isdigit(static_cast<unsigned char>(line[pos]))) {
        val = val * 10 + (line[pos] - '0');
        ++pos;
    }
    return neg ? -val : val;
}

inline bool is_header_or_meta_jsonl(const std::string& line) {
    return line.find("\"type\":\"head\"") != std::string::npos ||
           line.find("\"type\":\"rules\"") != std::string::npos ||
           line.find("\"type\":\"lobby\"") != std::string::npos ||
           line.find("\"type\":\"phase\"") != std::string::npos ||
           line.find("\"type\":\"end\"") != std::string::npos ||
           line.find("\"type\":\"close\"") != std::string::npos ||
           line.find("\"k\":\"head\"") != std::string::npos ||
           line.find("\"k\":\"rules\"") != std::string::npos ||
           line.find("\"k\":\"lobby\"") != std::string::npos ||
           line.find("\"k\":\"phase\"") != std::string::npos ||
           line.find("\"k\":\"end\"") != std::string::npos ||
           line.find("\"k\":\"close\"") != std::string::npos ||
           line.find("\"head\"") == 1;
}

struct SliceResult {
    std::string jsonl;
    size_t lines_total = 0;
    size_t lines_kept = 0;
    bool overflowed_raw_cap = false;
};

inline SliceResult slice_bbox_lines(const std::vector<std::string>& raw_lines,
                                    const std::vector<BugBookmark>& bookmarks,
                                    int64_t half_window_ms,
                                    size_t max_raw_bytes,
                                    const std::vector<std::string>& extra_usernames = {}) {
    SliceResult res;
    res.lines_total = raw_lines.size();

    // Sort bookmarks chronologically and merge overlapping [t - half, t + half] windows
    std::vector<BugBookmark> sorted_bms = bookmarks;
    std::sort(sorted_bms.begin(), sorted_bms.end(),
              [](const BugBookmark& a, const BugBookmark& b) { return a.t_ms < b.t_ms; });

    std::vector<std::pair<int64_t, int64_t>> windows;
    for (const auto& bm : sorted_bms) {
        const int64_t lo = bm.t_ms - half_window_ms;
        const int64_t hi = bm.t_ms + half_window_ms;
        if (!windows.empty() && lo <= windows.back().second) {
            windows.back().second = std::max(windows.back().second, hi);
        } else {
            windows.emplace_back(lo, hi);
        }
    }

    auto in_window = [&](int64_t ms) -> bool {
        for (const auto& [lo, hi] : windows) {
            if (ms >= lo && ms <= hi) return true;
        }
        return false;
    };

    std::string out;
    out.reserve(std::min<size_t>(max_raw_bytes, 1024 * 1024));

    if (!sorted_bms.empty()) {
        size_t next_bm = 0;
        std::optional<int64_t> cur_ms;
        for (const auto& raw_line : raw_lines) {
            if (raw_line.empty()) continue;
            const auto raw_ms = extract_jsonl_ms(raw_line);
            if (raw_ms.has_value()) cur_ms = raw_ms;
            const auto ms = raw_ms.has_value() ? raw_ms : cur_ms;
            if (ms.has_value()) {
                while (next_bm < sorted_bms.size() && sorted_bms[next_bm].t_ms <= *ms) {
                    const std::string bml = format_bookmark_jsonl(sorted_bms[next_bm], extra_usernames) + "\n";
                    out += bml;
                    ++res.lines_kept;
                    ++next_bm;
                }
            }
            const bool meta = is_header_or_meta_jsonl(raw_line);
            const bool keep = meta || (ms.has_value() && in_window(*ms));
            if (!keep) continue;
            if (!meta && out.size() + raw_line.size() + 1 > max_raw_bytes) {
                res.overflowed_raw_cap = true;
                continue;
            }
            out += scrub_privacy_text(raw_line, extra_usernames);
            out.push_back('\n');
            ++res.lines_kept;
        }
        while (next_bm < sorted_bms.size()) {
            out += format_bookmark_jsonl(sorted_bms[next_bm], extra_usernames) + "\n";
            ++res.lines_kept;
            ++next_bm;
        }
    } else {
        // No bookmarks: keep all header/meta lines + trailing body lines within budget
        std::vector<std::string> headers;
        std::vector<size_t> body_indices;
        for (size_t idx = 0; idx < raw_lines.size(); ++idx) {
            if (raw_lines[idx].empty()) continue;
            if (is_header_or_meta_jsonl(raw_lines[idx])) {
                headers.push_back(scrub_privacy_text(raw_lines[idx], extra_usernames));
            } else {
                body_indices.push_back(idx);
            }
        }
        for (const auto& h : headers) {
            out += h;
            out.push_back('\n');
            ++res.lines_kept;
        }
        // Take trailing body lines that fit in remaining raw budget
        size_t budget = (out.size() < max_raw_bytes) ? (max_raw_bytes - out.size()) : 0;
        size_t take_from = body_indices.size();
        size_t accum = 0;
        while (take_from > 0) {
            const size_t line_sz = raw_lines[body_indices[take_from - 1]].size() + 1;
            if (accum + line_sz > budget) break;
            accum += line_sz;
            --take_from;
        }
        for (size_t k = take_from; k < body_indices.size(); ++k) {
            out += scrub_privacy_text(raw_lines[body_indices[k]], extra_usernames);
            out.push_back('\n');
            ++res.lines_kept;
        }
    }

    res.jsonl = std::move(out);
    return res;
}

// ------------------------------------------------------------------ rolling auto-prune (5 reports / 500 MB)

inline std::string report_group_stem(const std::string& filename) {
    if (filename.rfind("match_", 0) != 0) return {};
    static const char* kSuffixes[] = {".bbox.jsonl.gz", ".zip", ".demo"};
    for (const char* suf : kSuffixes) {
        const size_t slen = std::strlen(suf);
        if (filename.size() > slen && filename.compare(filename.size() - slen, slen, suf) == 0) {
            return filename.substr(0, filename.size() - slen);
        }
    }
    return {};
}

struct PruneSummary {
    size_t groups_kept = 0;
    size_t groups_removed = 0;
    uint64_t bytes_kept = 0;
};

inline PruneSummary prune_reports_dir(const fs::path& reports_dir,
                                      size_t max_reports = kDefaultMaxReports,
                                      uint64_t max_total_bytes = kDefaultMaxReportsBytes) {
    PruneSummary ps;
    std::error_code ec;
    if (!fs::is_directory(reports_dir, ec)) return ps;

    struct Group {
        std::string stem;
        std::vector<fs::path> files;
        uint64_t bytes = 0;
    };
    std::map<std::string, Group> by_stem;
    for (const auto& entry : fs::directory_iterator(reports_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string fn = entry.path().filename().string();
        // Clean orphan interrupted .tmp files (mutex-serialized packer renames before pruning)
        if (fn.rfind("match_", 0) == 0 && fn.size() > 4 && fn.compare(fn.size() - 4, 4, ".tmp") == 0) {
            std::error_code rm_ec;
            fs::remove(entry.path(), rm_ec);
            continue;
        }
        const std::string stem = report_group_stem(fn);
        if (stem.empty()) continue;
        auto& g = by_stem[stem];
        g.stem = stem;
        g.files.push_back(entry.path());
        g.bytes += entry.file_size(ec);
    }

    // Map keys are sorted ascending by stem ("match_YYYYMMDD_HHMMSS_..."), so oldest is first.
    std::vector<Group> ordered;
    ordered.reserve(by_stem.size());
    uint64_t total_bytes = 0;
    for (auto& [k, g] : by_stem) {
        total_bytes += g.bytes;
        ordered.push_back(std::move(g));
    }

    size_t idx = 0;
    while (idx < ordered.size() &&
           ((ordered.size() - idx) > max_reports || total_bytes > max_total_bytes)) {
        for (const auto& fp : ordered[idx].files) {
            fs::remove(fp, ec);
        }
        total_bytes -= ordered[idx].bytes;
        ++ps.groups_removed;
        ++idx;
    }
    ps.groups_kept = ordered.size() - idx;
    ps.bytes_kept = total_bytes;
    return ps;
}

// ------------------------------------------------------------------ report packer

inline fs::path default_reports_dir() {
    char buf[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return fs::path(std::string(buf, n)) / "BotWarfareReborn" / "reports";
    }
    return fs::temp_directory_path() / "BotWarfareReborn" / "reports";
}

struct PackReportOptions {
    fs::path reports_dir;              // empty -> %LOCALAPPDATA%/BotWarfareReborn/reports
    fs::path trace_dir;                // session *.bbox.jsonl directory
    fs::path demo_path;                // optional Theater .demo file
    std::string map_name;
    std::string gametype;
    std::string fs_game;
    std::string date_stamp;            // optional override "YYYYMMDD_HHMMSS"
    std::string glog_text;
    std::string botnav_log_text;
    std::map<std::string, std::string> bot_dvars;
    std::vector<std::string> extra_usernames;  // selftest only
    uint64_t max_zip_bytes = kMaxDiscordZipBytes;
    uint64_t max_zip_with_demo_bytes = kMaxZipWithDemoBytes;
    size_t max_reports_keep = kDefaultMaxReports;
    uint64_t max_reports_bytes = kDefaultMaxReportsBytes;
    uint64_t max_full_trace_raw_bytes = kDefaultMaxFullTraceRawBytes;
    size_t max_candidate_slice_bytes = kMaxCandidateSliceBytes;
    bool write_full_trace_gz = true;
};

struct PackReportResult {
    bool ok = false;
    fs::path zip_path;
    fs::path full_trace_gz_path;
    fs::path sidecar_demo_path;
    uint64_t zip_bytes = 0;
    uint64_t total_raw_trace_bytes = 0;
    size_t bookmark_count = 0;
    int64_t used_window_sec = 45;
    bool demo_embedded = false;
    bool full_trace_gz_skipped_cap = false;
    PruneSummary prune;
    std::string error;
};

inline std::string make_report_datestamp() {
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04u%02u%02u_%02u%02u%02u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

inline std::string tail_bounded(const std::string& s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    const size_t cut = s.size() - max_bytes;
    const size_t nl = s.find('\n', cut);
    if (nl != std::string::npos && nl + 1 < s.size()) return s.substr(nl + 1);
    return s.substr(cut);
}

inline fs::path find_recent_theater_demo(const fs::path& storage_dir, const fs::path& game_dir,
                                         fs::file_time_type min_mtime) {
    std::error_code ec;
    const std::vector<fs::path> search_dirs = {
        storage_dir / "demo",
        storage_dir / "players2" / "demo",
        game_dir / "players2" / "demo",
        game_dir / "demo",
    };
    fs::path best;
    fs::file_time_type best_t = min_mtime;
    for (const auto& dir : search_dirs) {
        if (dir.empty() || !fs::is_directory(dir, ec)) continue;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (!e.is_regular_file(ec)) continue;
            const std::string fn = e.path().filename().string();
            if (fn.size() <= 5 || fn.substr(fn.size() - 5) != ".demo") continue;
            const auto mt = e.last_write_time(ec);
            if (!ec && mt >= best_t) {
                best_t = mt;
                best = e.path();
            }
        }
    }
    return best;
}

struct BboxFileInfo {
    fs::path path;
    std::string filename;
    std::string map_name_lower;
    bool parsed = false;
    uint64_t series_num = 0;
    uint64_t part_num = 0;
    int64_t mtime_ticks = 0;
    uint64_t file_size = 0;
};

// Parse `<map>-<pid>-<series>-<part>.bbox.jsonl` from the right so hyphenated custom map names work.
inline bool parse_bbox_filename(const std::string& fn, BboxFileInfo* out) {
    if (!out) return false;
    static constexpr const char kSuf[] = ".bbox.jsonl";
    static constexpr size_t kSufLen = sizeof(kSuf) - 1;
    if (fn.size() <= kSufLen || fn.compare(fn.size() - kSufLen, kSufLen, kSuf) != 0) {
        return false;
    }
    const std::string stem = fn.substr(0, fn.size() - kSufLen);
    auto parse_u64 = [](const std::string& s, uint64_t* v) -> bool {
        if (s.empty() || s.size() > 20) return false;
        uint64_t acc = 0;
        for (unsigned char c : s) {
            if (!std::isdigit(c)) return false;
            acc = acc * 10 + static_cast<uint64_t>(c - '0');
        }
        *v = acc;
        return true;
    };
    const size_t d3 = stem.rfind('-');
    if (d3 == std::string::npos || d3 == 0) return false;
    const size_t d2 = stem.rfind('-', d3 - 1);
    if (d2 == std::string::npos || d2 == 0) return false;
    const size_t d1 = stem.rfind('-', d2 - 1);
    if (d1 == std::string::npos || d1 == 0) return false;

    uint64_t pid_v = 0, series_v = 0, part_v = 0;
    if (!parse_u64(stem.substr(d1 + 1, d2 - d1 - 1), &pid_v) ||
        !parse_u64(stem.substr(d2 + 1, d3 - d2 - 1), &series_v) ||
        !parse_u64(stem.substr(d3 + 1), &part_v)) {
        return false;
    }
    (void)pid_v;
    out->map_name_lower = privacy_detail::to_lower_ascii(stem.substr(0, d1));
    out->series_num = series_v;
    out->part_num = part_v;
    out->parsed = true;
    return true;
}

inline std::vector<BboxFileInfo> collect_sorted_bbox_files(const fs::path& trace_dir) {
    std::vector<BboxFileInfo> out;
    std::error_code ec;
    if (trace_dir.empty() || !fs::is_directory(trace_dir, ec)) return out;
    for (const auto& e : fs::directory_iterator(trace_dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string fn = e.path().filename().string();
        if (fn.size() <= 11 || fn.compare(fn.size() - 11, 11, ".bbox.jsonl") != 0) continue;
        BboxFileInfo info;
        info.path = e.path();
        info.filename = fn;
        parse_bbox_filename(fn, &info);
        std::error_code sz_ec, mt_ec;
        const uint64_t sz = e.file_size(sz_ec);
        info.file_size = sz_ec ? 0 : sz;
        const auto mt = e.last_write_time(mt_ec);
        info.mtime_ticks = mt_ec ? 0 : static_cast<int64_t>(mt.time_since_epoch().count());
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(), [](const BboxFileInfo& a, const BboxFileInfo& b) {
        if (a.parsed != b.parsed) return a.parsed;
        if (a.parsed) {
            if (a.series_num != b.series_num) return a.series_num < b.series_num;
            if (a.part_num != b.part_num) return a.part_num < b.part_num;
        }
        if (a.mtime_ticks != b.mtime_ticks) return a.mtime_ticks < b.mtime_ticks;
        return a.filename < b.filename;
    });
    return out;
}

namespace report_stream_detail {

struct CandidateLine {
    size_t file_idx = 0;
    size_t owner_bm = static_cast<size_t>(-1);
    uint64_t seq = 0;
    int64_t ms = 0;
    bool has_ms = false;
    bool is_meta = false;
    std::string text;
};

inline constexpr int64_t kCoreBookmarkHalfWindowMs = 10000;  // +-10 s fair core tier reserved per bookmark

// Bounded-memory fair per-bookmark candidate collector:
// Guarantees every bookmark an equal share of the candidate budget, with +-10 s core lines
// reserved BEFORE outer +-45 s shoulders consume remaining bytes (preventing Bookmark #1's
// 40 MB +-45 s window on 16-bot traces from starving Bookmark #2+).
struct FairBookmarkCollector {
    std::vector<CandidateLine> meta_lines;
    size_t meta_bytes = 0;
    size_t max_meta_bytes = kMaxCandidateMetaBytes;

    struct Slot {
        std::deque<CandidateLine> pre_shoulder;   // closest-to-bookmark lines in [t-45s, t-10s)
        size_t pre_bytes = 0;
        std::deque<CandidateLine> core_pre;       // closest-to-bookmark core lines in [t-10s, t)
        size_t core_pre_bytes = 0;
        std::vector<CandidateLine> core_post;     // core lines at & after bug [t, t+10s]
        size_t core_post_bytes = 0;
        std::vector<CandidateLine> post_shoulder; // (t+10s, t+45s]
        size_t post_bytes = 0;
    };
    std::vector<Slot> slots;
    size_t per_bm_core_pre_cap = 0;
    size_t per_bm_core_post_cap = 0;
    size_t per_bm_pre_cap = 0;
    size_t per_bm_post_cap = 0;
    uint64_t next_seq = 0;

    void init(size_t num_bookmarks, size_t total_body_budget) {
        slots.assign(num_bookmarks, Slot{});
        const size_t n = std::max<size_t>(1, num_bookmarks);
        const size_t per_bm = std::max<size_t>(4096, total_body_budget / n);
        // Reserve 2/3 of each bookmark's share for centered core +-10 s (split 50/50 pre/post so
        // lines right at t=bm.t_ms are never evicted by earlier core lines), and 1/3 for shoulders.
        const size_t core_cap = std::max<size_t>(2048, (per_bm * 2) / 3);
        per_bm_core_pre_cap = core_cap / 2;
        per_bm_core_post_cap = core_cap - per_bm_core_pre_cap;
        const size_t shoulder_cap = (per_bm > core_cap) ? (per_bm - core_cap) : 0;
        per_bm_pre_cap = shoulder_cap / 2;
        per_bm_post_cap = shoulder_cap - per_bm_pre_cap;
    }

    void add_meta(size_t fi, int64_t ms, bool has_ms, std::string&& text) {
        const size_t lsz = text.size() + 1;
        if (meta_bytes + lsz <= max_meta_bytes) {
            meta_bytes += lsz;
            meta_lines.push_back(CandidateLine{fi, static_cast<size_t>(-1), next_seq++, ms, has_ms, true, std::move(text)});
        }
    }

    // Assigns a windowed body line to its closest matching bookmark on file `fi` (preferring any
    // bookmark whose +-10 s core contains `ms`).
    void add_body(size_t fi, int64_t ms, const std::vector<BugBookmark>& sorted_bms,
                  const std::vector<size_t>& bm_indices_for_file, int64_t max_half_ms,
                  std::string&& text) {
        size_t best_bi = static_cast<size_t>(-1);
        int64_t best_dist = max_half_ms + 1;
        for (size_t bi : bm_indices_for_file) {
            const int64_t d = (ms >= sorted_bms[bi].t_ms) ? (ms - sorted_bms[bi].t_ms) : (sorted_bms[bi].t_ms - ms);
            if (d <= max_half_ms && d < best_dist) {
                best_dist = d;
                best_bi = bi;
            }
        }
        if (best_bi == static_cast<size_t>(-1) || best_bi >= slots.size()) return;
        Slot& sl = slots[best_bi];
        const size_t lsz = text.size() + 1;
        if (best_dist <= kCoreBookmarkHalfWindowMs) {
            if (ms < sorted_bms[best_bi].t_ms) {
                if (per_bm_core_pre_cap > 0 && lsz <= per_bm_core_pre_cap) {
                    sl.core_pre.push_back(CandidateLine{fi, best_bi, next_seq++, ms, true, false, std::move(text)});
                    sl.core_pre_bytes += lsz;
                    while (sl.core_pre_bytes > per_bm_core_pre_cap && sl.core_pre.size() > 1) {
                        sl.core_pre_bytes -= sl.core_pre.front().text.size() + 1;
                        sl.core_pre.pop_front();
                    }
                }
            } else {
                if (sl.core_post_bytes + lsz <= per_bm_core_post_cap) {
                    sl.core_post_bytes += lsz;
                    sl.core_post.push_back(CandidateLine{fi, best_bi, next_seq++, ms, true, false, std::move(text)});
                }
            }
        } else if (ms < sorted_bms[best_bi].t_ms) {
            if (per_bm_pre_cap > 0 && lsz <= per_bm_pre_cap) {
                sl.pre_shoulder.push_back(CandidateLine{fi, best_bi, next_seq++, ms, true, false, std::move(text)});
                sl.pre_bytes += lsz;
                while (sl.pre_bytes > per_bm_pre_cap && sl.pre_shoulder.size() > 1) {
                    sl.pre_bytes -= sl.pre_shoulder.front().text.size() + 1;
                    sl.pre_shoulder.pop_front();
                }
            }
        } else {
            if (sl.post_bytes + lsz <= per_bm_post_cap) {
                sl.post_bytes += lsz;
                sl.post_shoulder.push_back(CandidateLine{fi, best_bi, next_seq++, ms, true, false, std::move(text)});
            }
        }
    }

    std::vector<CandidateLine> finalize() {
        std::vector<CandidateLine> out;
        size_t total = meta_lines.size();
        for (const auto& sl : slots) {
            total += sl.pre_shoulder.size() + sl.core_pre.size() + sl.core_post.size() + sl.post_shoulder.size();
        }
        out.reserve(total);
        for (auto& m : meta_lines) out.push_back(std::move(m));
        for (auto& sl : slots) {
            for (auto& c : sl.pre_shoulder) out.push_back(std::move(c));
            for (auto& c : sl.core_pre) out.push_back(std::move(c));
            for (auto& c : sl.core_post) out.push_back(std::move(c));
            for (auto& c : sl.post_shoulder) out.push_back(std::move(c));
        }
        std::sort(out.begin(), out.end(), [](const CandidateLine& a, const CandidateLine& b) {
            return a.seq < b.seq;
        });
        return out;
    }
};

using TimeWindow = std::pair<int64_t, int64_t>;

inline std::vector<TimeWindow> build_merged_windows(const std::vector<BugBookmark>& sorted_bms,
                                                    const std::vector<size_t>& bm_indices,
                                                    int64_t half_ms) {
    std::vector<TimeWindow> wins;
    for (size_t bi : bm_indices) {
        const int64_t lo = sorted_bms[bi].t_ms - half_ms;
        const int64_t hi = sorted_bms[bi].t_ms + half_ms;
        if (!wins.empty() && lo <= wins.back().second) {
            wins.back().second = std::max(wins.back().second, hi);
        } else {
            wins.emplace_back(lo, hi);
        }
    }
    return wins;
}

inline bool in_merged_windows(int64_t ms, const std::vector<TimeWindow>& wins) {
    for (const auto& [lo, hi] : wins) {
        if (ms >= lo && ms <= hi) return true;
    }
    return false;
}

inline SliceResult slice_candidates_in_memory(
    const std::vector<CandidateLine>& candidates,
    size_t total_lines_scanned,
    const std::vector<BugBookmark>& sorted_bms,
    const std::vector<std::vector<size_t>>& file_bms,
    const std::vector<size_t>& last_file_for_bm,
    int64_t half_window_ms,
    size_t max_raw_bytes,
    const std::vector<std::string>& extra_usernames) {
    SliceResult res;
    res.lines_total = total_lines_scanned;

    std::string out;
    out.reserve(std::min<size_t>(max_raw_bytes, 1024 * 1024));

    if (!sorted_bms.empty()) {
        std::vector<std::vector<TimeWindow>> file_wins(file_bms.size());
        for (size_t fi = 0; fi < file_bms.size(); ++fi) {
            if (!file_bms[fi].empty()) {
                file_wins[fi] = build_merged_windows(sorted_bms, file_bms[fi], half_window_ms);
            }
        }
        std::vector<bool> bm_emitted(sorted_bms.size(), false);
        auto flush_pending_bms_for_file = [&](size_t fi) {
            if (fi >= file_bms.size()) return;
            for (size_t bi : file_bms[fi]) {
                if (!bm_emitted[bi] && last_file_for_bm[bi] == fi) {
                    out += format_bookmark_jsonl(sorted_bms[bi], extra_usernames);
                    out.push_back('\n');
                    ++res.lines_kept;
                    bm_emitted[bi] = true;
                }
            }
        };

        // Select body lines centered on each bookmark timestamp (|ms - bm.t_ms| ascending) within
        // each bookmark's fair per-bookmark body share so tightening raw_cap trims outer edges first
        // and NEVER drops the bug moment itself or starves Bookmark #2+.
        const size_t n_bms = std::max<size_t>(1, sorted_bms.size());
        const size_t per_bm_cap = std::max<size_t>(1, max_raw_bytes / n_bms);
        std::vector<uint8_t> selected(candidates.size(), 0);
        std::vector<std::vector<size_t>> bm_in_win(sorted_bms.size());
        std::vector<size_t> bm_win_bytes(sorted_bms.size(), 0);
        std::vector<size_t> unowned_in_win;

        for (size_t ci = 0; ci < candidates.size(); ++ci) {
            const auto& c = candidates[ci];
            if (c.is_meta) {
                selected[ci] = 1;
                continue;
            }
            if (!(c.has_ms && c.file_idx < file_wins.size() &&
                  in_merged_windows(c.ms, file_wins[c.file_idx]))) {
                continue;
            }
            size_t bi = c.owner_bm;
            if (bi >= sorted_bms.size() && c.file_idx < file_bms.size()) {
                int64_t best_d = half_window_ms + 1;
                for (size_t cand_bi : file_bms[c.file_idx]) {
                    const int64_t d = (c.ms >= sorted_bms[cand_bi].t_ms)
                                          ? (c.ms - sorted_bms[cand_bi].t_ms)
                                          : (sorted_bms[cand_bi].t_ms - c.ms);
                    if (d <= half_window_ms && d < best_d) {
                        best_d = d;
                        bi = cand_bi;
                    }
                }
            }
            if (bi < sorted_bms.size()) {
                bm_in_win[bi].push_back(ci);
                bm_win_bytes[bi] += c.text.size() + 1;
            } else {
                unowned_in_win.push_back(ci);
            }
        }

        size_t total_selected_body = 0;
        for (size_t bi = 0; bi < sorted_bms.size(); ++bi) {
            auto& idxs = bm_in_win[bi];
            if (bm_win_bytes[bi] <= per_bm_cap) {
                for (size_t ci : idxs) {
                    selected[ci] = 1;
                    total_selected_body += candidates[ci].text.size() + 1;
                }
            } else {
                res.overflowed_raw_cap = true;
                const int64_t target_ms = sorted_bms[bi].t_ms;
                std::sort(idxs.begin(), idxs.end(), [&](size_t a, size_t b) {
                    const int64_t da = (candidates[a].ms >= target_ms) ? (candidates[a].ms - target_ms) : (target_ms - candidates[a].ms);
                    const int64_t db = (candidates[b].ms >= target_ms) ? (candidates[b].ms - target_ms) : (target_ms - candidates[b].ms);
                    if (da != db) return da < db;
                    return candidates[a].seq < candidates[b].seq;
                });
                size_t used = 0;
                for (size_t ci : idxs) {
                    const size_t lsz = candidates[ci].text.size() + 1;
                    if (used + lsz > per_bm_cap) continue;
                    used += lsz;
                    total_selected_body += lsz;
                    selected[ci] = 1;
                }
            }
        }
        for (size_t ci : unowned_in_win) {
            const size_t lsz = candidates[ci].text.size() + 1;
            if (total_selected_body + lsz > max_raw_bytes) {
                res.overflowed_raw_cap = true;
                continue;
            }
            total_selected_body += lsz;
            selected[ci] = 1;
        }

        size_t cur_fi = static_cast<size_t>(-1);
        for (size_t ci = 0; ci < candidates.size(); ++ci) {
            if (!selected[ci]) continue;
            const auto& c = candidates[ci];
            if (cur_fi != static_cast<size_t>(-1) && c.file_idx != cur_fi) {
                flush_pending_bms_for_file(cur_fi);
            }
            cur_fi = c.file_idx;
            if (c.has_ms && c.file_idx < file_bms.size()) {
                for (size_t bi : file_bms[c.file_idx]) {
                    if (!bm_emitted[bi] && sorted_bms[bi].t_ms <= c.ms) {
                        out += format_bookmark_jsonl(sorted_bms[bi], extra_usernames);
                        out.push_back('\n');
                        ++res.lines_kept;
                        bm_emitted[bi] = true;
                    }
                }
            }
            out += c.text;
            out.push_back('\n');
            ++res.lines_kept;
        }
        if (cur_fi != static_cast<size_t>(-1)) {
            flush_pending_bms_for_file(cur_fi);
        }
        for (size_t bi = 0; bi < sorted_bms.size(); ++bi) {
            if (!bm_emitted[bi]) {
                out += format_bookmark_jsonl(sorted_bms[bi], extra_usernames);
                out.push_back('\n');
                ++res.lines_kept;
                bm_emitted[bi] = true;
            }
        }
    } else {
        std::vector<size_t> body_indices;
        body_indices.reserve(candidates.size());
        for (size_t idx = 0; idx < candidates.size(); ++idx) {
            if (candidates[idx].is_meta) {
                out += candidates[idx].text;
                out.push_back('\n');
                ++res.lines_kept;
            } else {
                body_indices.push_back(idx);
            }
        }
        const size_t budget = (out.size() < max_raw_bytes) ? (max_raw_bytes - out.size()) : 0;
        size_t take_from = body_indices.size();
        size_t accum = 0;
        while (take_from > 0) {
            const size_t lsz = candidates[body_indices[take_from - 1]].text.size() + 1;
            if (accum + lsz > budget) break;
            accum += lsz;
            --take_from;
        }
        for (size_t k = take_from; k < body_indices.size(); ++k) {
            out += candidates[body_indices[k]].text;
            out.push_back('\n');
            ++res.lines_kept;
        }
    }

    res.jsonl = std::move(out);
    return res;
}

}  // namespace report_stream_detail

inline PackReportResult pack_playtest_report(const PackReportOptions& opts) {
    PackReportResult res;
    const fs::path out_dir = opts.reports_dir.empty() ? default_reports_dir() : opts.reports_dir;
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec) {
        res.error = "could not create reports directory: " + ec.message();
        return res;
    }

    const std::string stamp = opts.date_stamp.empty() ? make_report_datestamp() : opts.date_stamp;
    const std::string safe_map = is_safe_ident(opts.map_name, 48) ? opts.map_name : "unknown_map";
    const std::string safe_mode = is_safe_ident(opts.gametype, 24) ? opts.gametype : "unknown_mode";
    const std::string stem = "match_" + stamp + "_" + safe_map + "_" + safe_mode;

    const std::vector<BugBookmark> bookmarks = parse_bookmarks_from_glog(opts.glog_text);
    res.bookmark_count = bookmarks.size();
    std::string bookmarks_txt = format_bookmarks_txt(bookmarks, opts.extra_usernames);

    // Collect *.bbox.jsonl sorted chronologically by (series_num, part_num), not alphabetically by map.
    const std::vector<BboxFileInfo> bbox_files = collect_sorted_bbox_files(opts.trace_dir);
    uint64_t total_raw_bytes = 0;
    for (const auto& bf : bbox_files) total_raw_bytes += bf.file_size;
    res.total_raw_trace_bytes = total_raw_bytes;

    // Safeguard: cap full-trace .bbox.jsonl.gz at <= 256 MB raw trace bytes so huge multi-map
    // public sessions never grind background CPU for minutes while still producing the Discord ZIP.
    bool build_full_gz = opts.write_full_trace_gz && !bbox_files.empty();
    std::string full_gz_skip_reason;
    if (build_full_gz && opts.max_full_trace_raw_bytes > 0 &&
        total_raw_bytes > opts.max_full_trace_raw_bytes) {
        build_full_gz = false;
        res.full_trace_gz_skipped_cap = true;
        const uint64_t raw_mb = (total_raw_bytes + (1024ull * 1024 - 1)) / (1024ull * 1024);
        const uint64_t cap_mb = (opts.max_full_trace_raw_bytes + (1024ull * 1024 - 1)) / (1024ull * 1024);
        full_gz_skip_reason = "raw trace (" + std::to_string(raw_mb) + " MB) exceeded " +
                              std::to_string(cap_mb) + " MB cap; sliced Discord ZIP still built";
        bookmarks_txt += "\nNote: Full-match .bbox.jsonl.gz was skipped because " + full_gz_skip_reason + ".\n";
    }

    // Prepare chronologically sorted bookmarks and per-file map isolation table.
    std::vector<BugBookmark> sorted_bms = bookmarks;
    std::stable_sort(sorted_bms.begin(), sorted_bms.end(),
                     [](const BugBookmark& a, const BugBookmark& b) { return a.t_ms < b.t_ms; });

    std::vector<std::vector<size_t>> file_bms(bbox_files.size());
    std::vector<size_t> last_file_for_bm(sorted_bms.size(), static_cast<size_t>(-1));
    for (size_t bi = 0; bi < sorted_bms.size(); ++bi) {
        const std::string bm_map = privacy_detail::to_lower_ascii(sorted_bms[bi].map_name);
        bool any_map_match = false;
        if (!bm_map.empty()) {
            for (const auto& bf : bbox_files) {
                if (bf.map_name_lower == bm_map) {
                    any_map_match = true;
                    break;
                }
            }
        }
        for (size_t fi = 0; fi < bbox_files.size(); ++fi) {
            if (bm_map.empty() || !any_map_match || bbox_files[fi].map_name_lower == bm_map) {
                file_bms[fi].push_back(bi);
                last_file_for_bm[bi] = fi;
            }
        }
    }

    // Progressive slice budgets (largest window first; all attempts run in memory over candidates <=32 MB).
    const size_t cand_budget = std::max<size_t>(4096, opts.max_candidate_slice_bytes);
    struct Attempt {
        int64_t half_ms;
        size_t raw_cap;
    };
    const std::array<Attempt, 6> kAttempts = {{
        {kBookmarkHalfWindowMs, cand_budget},
        {30000,                 std::min<size_t>(cand_budget, 16ull * 1024 * 1024)},
        {20000,                 std::min<size_t>(cand_budget,  8ull * 1024 * 1024)},
        {10000,                 std::min<size_t>(cand_budget,  4ull * 1024 * 1024)},
        {5000,                  std::min<size_t>(cand_budget,  1ull * 1024 * 1024)},
        {2000,                  std::min<size_t>(cand_budget, 256ull * 1024)},
    }};

    using report_stream_detail::CandidateLine;
    using report_stream_detail::FairBookmarkCollector;
    using report_stream_detail::TimeWindow;
    std::vector<CandidateLine> candidates;
    size_t total_lines_scanned = 0;

    if (build_full_gz) {
        // Single-pass forward stream: write 4 MB chunked RFC 1952 gzip members to .bbox.jsonl.gz.tmp
        // AND collect <=32 MB of scrubbed candidate lines in the same pass (~45 MB peak RAM).
        const fs::path gz_path = out_dir / (stem + ".bbox.jsonl.gz");
        const fs::path gz_tmp = gz_path.string() + ".tmp";
        std::ofstream gz_out(gz_tmp, std::ios::binary | std::ios::trunc);
        bool gz_ok = static_cast<bool>(gz_out);
        bool gz_wrote_any = false;
        std::string gz_chunk;
        if (gz_ok) gz_chunk.reserve(kGzipChunkTargetBytes + 65536);

        auto flush_gz_chunk = [&]() {
            if (!gz_ok || gz_chunk.empty()) return;
            try {
                const std::vector<uint8_t> member = gzip_compress(gz_chunk.data(), gz_chunk.size());
                gz_out.write(reinterpret_cast<const char*>(member.data()),
                             static_cast<std::streamsize>(member.size()));
                if (!gz_out.good()) gz_ok = false;
                else gz_wrote_any = true;
            } catch (...) {
                gz_ok = false;
            }
            gz_chunk.clear();
        };

        std::vector<std::vector<TimeWindow>> max_wins(bbox_files.size());
        FairBookmarkCollector bm_collector;
        if (!sorted_bms.empty()) {
            bm_collector.init(sorted_bms.size(), cand_budget);
            for (size_t fi = 0; fi < bbox_files.size(); ++fi) {
                if (!file_bms[fi].empty()) {
                    max_wins[fi] = report_stream_detail::build_merged_windows(
                        sorted_bms, file_bms[fi], kAttempts[0].half_ms);
                }
            }
        }

        size_t cand_meta_bytes = 0;
        std::vector<std::vector<CandidateLine>> meta_by_file(bbox_files.size());
        std::deque<CandidateLine> tail_ring;
        size_t tail_ring_bytes = 0;
        uint64_t seq = 0;

        for (size_t fi = 0; fi < bbox_files.size(); ++fi) {
            std::ifstream in(bbox_files[fi].path, std::ios::binary);
            if (!in) continue;
            const bool file_has_bms = !file_bms[fi].empty();
            std::optional<int64_t> cur_ms;
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                ++total_lines_scanned;

                std::string scrubbed = scrub_privacy_text(line, opts.extra_usernames);
                if (gz_ok) {
                    gz_chunk += scrubbed;
                    gz_chunk.push_back('\n');
                    if (gz_chunk.size() >= kGzipChunkTargetBytes) {
                        flush_gz_chunk();
                    }
                }

                // Blackbox v2 "type":"row"/"players" omit "ms": and inherit from preceding "type":"step".
                const auto raw_ms = extract_jsonl_ms(scrubbed);
                if (raw_ms.has_value()) cur_ms = raw_ms;
                const auto ms = raw_ms.has_value() ? raw_ms : cur_ms;
                const bool meta = is_header_or_meta_jsonl(scrubbed);
                if (!sorted_bms.empty()) {
                    if (!file_has_bms) continue;
                    if (meta) {
                        bm_collector.add_meta(fi, ms.value_or(0), ms.has_value(), std::move(scrubbed));
                    } else if (ms.has_value() && report_stream_detail::in_merged_windows(*ms, max_wins[fi])) {
                        bm_collector.add_body(fi, *ms, sorted_bms, file_bms[fi],
                                              kAttempts[0].half_ms, std::move(scrubbed));
                    }
                } else {
                    if (meta) {
                        if (cand_meta_bytes + scrubbed.size() + 1 <= kMaxCandidateMetaBytes) {
                            cand_meta_bytes += scrubbed.size() + 1;
                            meta_by_file[fi].push_back(CandidateLine{fi, static_cast<size_t>(-1), seq++, ms.value_or(0), ms.has_value(), true, std::move(scrubbed)});
                        }
                    } else {
                        const size_t lsz = scrubbed.size() + 1;
                        tail_ring.push_back(CandidateLine{fi, static_cast<size_t>(-1), seq++, ms.value_or(0), ms.has_value(), false, std::move(scrubbed)});
                        tail_ring_bytes += lsz;
                        while (tail_ring_bytes > cand_budget && tail_ring.size() > 1) {
                            tail_ring_bytes -= tail_ring.front().text.size() + 1;
                            tail_ring.pop_front();
                        }
                    }
                }
            }
        }

        flush_gz_chunk();
        gz_out.flush();
        gz_out.close();
        if (gz_ok && gz_wrote_any &&
            MoveFileExW(gz_tmp.c_str(), gz_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            res.full_trace_gz_path = gz_path;
        } else {
            DeleteFileW(gz_tmp.c_str());
        }

        if (!sorted_bms.empty()) {
            candidates = bm_collector.finalize();
        } else {
            std::set<size_t> active_files;
            for (const auto& c : tail_ring) active_files.insert(c.file_idx);
            for (size_t fi = 0; fi < meta_by_file.size(); ++fi) {
                if (active_files.empty() || active_files.count(fi) > 0) {
                    for (auto& m : meta_by_file[fi]) candidates.push_back(std::move(m));
                }
            }
            for (auto& c : tail_ring) candidates.push_back(std::move(c));
        }
    } else if (!sorted_bms.empty()) {
        // No full .gz needed + bookmarks present: scan ONLY files with matching bookmarks,
        // inherit cur_ms for Blackbox v2 row/players lines, enforce fair per-bookmark budget,
        // and privacy-scrub ONLY retained lines.
        FairBookmarkCollector bm_collector;
        bm_collector.init(sorted_bms.size(), cand_budget);
        for (size_t fi = 0; fi < bbox_files.size(); ++fi) {
            if (file_bms[fi].empty()) continue;
            const auto max_wins = report_stream_detail::build_merged_windows(
                sorted_bms, file_bms[fi], kAttempts[0].half_ms);
            std::ifstream in(bbox_files[fi].path, std::ios::binary);
            if (!in) continue;
            std::optional<int64_t> cur_ms;
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                ++total_lines_scanned;
                const auto raw_ms = extract_jsonl_ms(line);
                if (raw_ms.has_value()) cur_ms = raw_ms;
                const auto ms = raw_ms.has_value() ? raw_ms : cur_ms;
                const bool meta = is_header_or_meta_jsonl(line);
                if (meta) {
                    bm_collector.add_meta(fi, ms.value_or(0), ms.has_value(),
                                          scrub_privacy_text(line, opts.extra_usernames));
                } else if (ms.has_value() && report_stream_detail::in_merged_windows(*ms, max_wins)) {
                    bm_collector.add_body(fi, *ms, sorted_bms, file_bms[fi],
                                          kAttempts[0].half_ms,
                                          scrub_privacy_text(line, opts.extra_usernames));
                }
            }
        }
        candidates = bm_collector.finalize();
    } else if (!bbox_files.empty()) {
        // No full .gz needed + no bookmarks: walk backward across chronological files until cand_budget
        // of trailing body bytes are covered, scanning each kept file's opening 256 KB so
        // head/rules/phase/lobby (seed + chemistry) are preserved.
        size_t first_kept_idx = bbox_files.size() - 1;
        uint64_t accum_bytes = bbox_files[first_kept_idx].file_size;
        while (first_kept_idx > 0 && accum_bytes < cand_budget) {
            --first_kept_idx;
            accum_bytes += bbox_files[first_kept_idx].file_size;
        }

        std::vector<CandidateLine> kept_meta;
        size_t kept_meta_bytes = 0;
        std::deque<CandidateLine> tail_ring;
        size_t tail_ring_bytes = 0;
        uint64_t seq = 0;

        auto push_meta_raw = [&](size_t fi, const std::string& raw, const std::optional<int64_t>& ms) {
            if (kept_meta_bytes + raw.size() + 1 <= kMaxCandidateMetaBytes) {
                kept_meta_bytes += raw.size() + 1;
                kept_meta.push_back(CandidateLine{fi, static_cast<size_t>(-1), seq++, ms.value_or(0), ms.has_value(), true, raw});
            }
        };
        auto push_body_raw = [&](size_t fi, std::string&& raw, const std::optional<int64_t>& ms) {
            const size_t lsz = raw.size() + 1;
            tail_ring.push_back(CandidateLine{fi, static_cast<size_t>(-1), seq++, ms.value_or(0), ms.has_value(), false, std::move(raw)});
            tail_ring_bytes += lsz;
            while (tail_ring_bytes > cand_budget && tail_ring.size() > 1) {
                tail_ring_bytes -= tail_ring.front().text.size() + 1;
                tail_ring.pop_front();
            }
        };

        for (size_t fi = first_kept_idx; fi < bbox_files.size(); ++fi) {
            std::ifstream in(bbox_files[fi].path, std::ios::binary);
            if (!in) continue;
            const uint64_t fsz = bbox_files[fi].file_size;
            if (fi == first_kept_idx && fsz > cand_budget + kNoBookmarkHeaderScanBytes) {
                // 1. Scan opening 256 KB for head / rules / phase / lobby metadata lines
                size_t head_read = 0;
                std::optional<int64_t> cur_ms;
                std::string line;
                while (head_read < kNoBookmarkHeaderScanBytes && std::getline(in, line)) {
                    head_read += line.size() + 1;
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;
                    ++total_lines_scanned;
                    const auto raw_ms = extract_jsonl_ms(line);
                    if (raw_ms.has_value()) cur_ms = raw_ms;
                    const auto ms = raw_ms.has_value() ? raw_ms : cur_ms;
                    if (is_header_or_meta_jsonl(line)) {
                        push_meta_raw(fi, line, ms);
                    }
                }
                // 2. Seek to trailing cand_budget and stream to EOF
                in.clear();
                cur_ms.reset();
                const std::streamoff tail_off = static_cast<std::streamoff>(fsz - cand_budget);
                in.seekg(tail_off, std::ios::beg);
                std::getline(in, line);  // discard partial line at seek offset
                while (std::getline(in, line)) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;
                    ++total_lines_scanned;
                    const auto raw_ms = extract_jsonl_ms(line);
                    if (raw_ms.has_value()) cur_ms = raw_ms;
                    const auto ms = raw_ms.has_value() ? raw_ms : cur_ms;
                    if (is_header_or_meta_jsonl(line)) {
                        push_meta_raw(fi, line, ms);
                    } else {
                        push_body_raw(fi, std::move(line), ms);
                    }
                }
            } else {
                std::optional<int64_t> cur_ms;
                std::string line;
                while (std::getline(in, line)) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;
                    ++total_lines_scanned;
                    const auto raw_ms = extract_jsonl_ms(line);
                    if (raw_ms.has_value()) cur_ms = raw_ms;
                    const auto ms = raw_ms.has_value() ? raw_ms : cur_ms;
                    if (is_header_or_meta_jsonl(line)) {
                        push_meta_raw(fi, line, ms);
                    } else {
                        push_body_raw(fi, std::move(line), ms);
                    }
                }
            }
        }

        // Scrub ONLY the final retained metadata + tail lines.
        candidates.reserve(kept_meta.size() + tail_ring.size());
        for (auto& m : kept_meta) {
            m.text = scrub_privacy_text(m.text, opts.extra_usernames);
            candidates.push_back(std::move(m));
        }
        for (auto& c : tail_ring) {
            c.text = scrub_privacy_text(c.text, opts.extra_usernames);
            candidates.push_back(std::move(c));
        }
    }

    const std::string glog_scrubbed = scrub_privacy_text(tail_bounded(opts.glog_text, 256 * 1024), opts.extra_usernames);
    const std::string nav_scrubbed = scrub_privacy_text(tail_bounded(opts.botnav_log_text, 256 * 1024), opts.extra_usernames);

    std::vector<uint8_t> demo_bytes;
    bool has_demo = false;
    if (!opts.demo_path.empty() && fs::is_regular_file(opts.demo_path, ec)) {
        std::ifstream din(opts.demo_path, std::ios::binary);
        if (din) {
            demo_bytes.assign(std::istreambuf_iterator<char>(din), std::istreambuf_iterator<char>());
            has_demo = !demo_bytes.empty();
        }
    }

    std::vector<uint8_t> final_zip;
    bool packed = false;
    bool demo_embedded = false;
    std::string sidecar_demo_name;

    for (size_t ai = 0; ai < kAttempts.size(); ++ai) {
        const auto& att = kAttempts[ai];
        const SliceResult sliced = report_stream_detail::slice_candidates_in_memory(
            candidates, total_lines_scanned, sorted_bms, file_bms, last_file_for_bm,
            att.half_ms, att.raw_cap, opts.extra_usernames);

        auto build_zip = [&](bool include_demo, const std::string& ext_demo_name) -> std::vector<uint8_t> {
            JsonVal meta = JsonVal::make_obj();
            meta.obj["format_version"] = JsonVal::make_int(1);
            meta.obj["report_stem"] = JsonVal::make_str(stem);
            meta.obj["map"] = JsonVal::make_str(safe_map);
            meta.obj["gametype"] = JsonVal::make_str(safe_mode);
            meta.obj["fs_game"] = JsonVal::make_str(is_safe_fs_game(opts.fs_game) ? opts.fs_game : "");
            meta.obj["bookmark_count"] = JsonVal::make_int(static_cast<int64_t>(bookmarks.size()));
            meta.obj["slice_window_sec"] = JsonVal::make_int(att.half_ms / 1000);
            meta.obj["trace_lines_total"] = JsonVal::make_int(static_cast<int64_t>(sliced.lines_total));
            meta.obj["trace_lines_kept"] = JsonVal::make_int(static_cast<int64_t>(sliced.lines_kept));
            meta.obj["trace_raw_bytes"] = JsonVal::make_int(static_cast<int64_t>(total_raw_bytes));
            meta.obj["full_trace_gz_written"] = JsonVal::make_bool(!res.full_trace_gz_path.empty());
            if (!full_gz_skip_reason.empty()) {
                meta.obj["full_trace_gz_skipped_reason"] = JsonVal::make_str(full_gz_skip_reason);
            }
            meta.obj["demo_embedded"] = JsonVal::make_bool(include_demo);
            if (!ext_demo_name.empty()) {
                meta.obj["demo_external"] = JsonVal::make_str(ext_demo_name);
            }
            JsonVal bd = JsonVal::make_obj();
            for (const auto& [k, v] : opts.bot_dvars) {
                if (is_safe_dvar_name(k)) {
                    bd.obj[k] = JsonVal::make_str(scrub_privacy_text(v, opts.extra_usernames));
                }
            }
            meta.obj["bot_dvars"] = std::move(bd);

            ZipArchiveBuilder zb;
            zb.add_text("match_meta.json", scrub_privacy_text(json_dump(meta) + "\n", opts.extra_usernames));
            zb.add_text("bookmarks.txt", bookmarks_txt);
            if (!sliced.jsonl.empty()) {
                zb.add_text("trace_sliced.bbox.jsonl", sliced.jsonl);
            }
            if (!glog_scrubbed.empty()) {
                zb.add_text("server_tail.log", glog_scrubbed);
            }
            if (!nav_scrubbed.empty()) {
                zb.add_text("botnav_tail.log", nav_scrubbed);
            }
            if (include_demo && has_demo) {
                zb.add_bytes("theater.demo", demo_bytes.data(), demo_bytes.size());
            }
            return zb.serialize();
        };

        if (has_demo) {
            std::vector<uint8_t> with_demo = build_zip(true, "");
            if (with_demo.size() < opts.max_zip_with_demo_bytes && with_demo.size() < opts.max_zip_bytes) {
                final_zip = std::move(with_demo);
                res.used_window_sec = att.half_ms / 1000;
                demo_embedded = true;
                packed = true;
                break;
            }
            sidecar_demo_name = stem + ".demo";
        }

        std::vector<uint8_t> no_demo = build_zip(false, sidecar_demo_name);
        if (no_demo.size() < opts.max_zip_bytes) {
            final_zip = std::move(no_demo);
            res.used_window_sec = att.half_ms / 1000;
            demo_embedded = false;
            packed = true;
            break;
        }
    }

    if (!packed) {
        res.error = "report exceeded maximum zip size budget";
        return res;
    }

    const fs::path zip_path = out_dir / (stem + ".zip");
    const fs::path tmp_zip = zip_path.string() + ".tmp";
    {
        std::ofstream zout(tmp_zip, std::ios::binary | std::ios::trunc);
        if (!zout) {
            res.error = "could not open temp zip for writing";
            return res;
        }
        zout.write(reinterpret_cast<const char*>(final_zip.data()), static_cast<std::streamsize>(final_zip.size()));
        zout.flush();
        if (!zout) {
            res.error = "failed writing temp zip";
            return res;
        }
    }
    if (!MoveFileExW(tmp_zip.c_str(), zip_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_zip.c_str());
        res.error = "failed moving report zip into place";
        return res;
    }

    if (has_demo && !demo_embedded && !sidecar_demo_name.empty()) {
        const fs::path sidecar = out_dir / sidecar_demo_name;
        fs::copy_file(opts.demo_path, sidecar, fs::copy_options::overwrite_existing, ec);
        if (!ec) res.sidecar_demo_path = sidecar;
    }

    res.ok = true;
    res.zip_path = zip_path;
    res.zip_bytes = final_zip.size();
    res.demo_embedded = demo_embedded;
    res.prune = prune_reports_dir(out_dir, opts.max_reports_keep, opts.max_reports_bytes);
    return res;
}

}  // namespace bwded
