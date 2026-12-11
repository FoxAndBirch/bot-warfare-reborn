// botnav_offload_datablock.hpp -- the bots' pure data tables, read from their members' blocks and answered natively
// (optimization, 2026-11-10; gsc-to-dll's first cut, design go 11-10). botwarfare/tools/datablock.py is the
// writer and the reference reader; this file must read every block that one writes exactly as it does.
//
// Four members of the pack hold a stub in place of a table function and ONE comment block of rows, which compiles
// to nothing: maps/mp/bots/_bot_config.gsc (config_schema), _bot_difficulty.gsc (diff_add), _bot_personality.gsc
// (build_name_leans) and, from W9, _menu.gsc (addOptions' plain rows, in sections). The DLL reads each member through the engine's own file reader (botnav_datablock_glue.inl) and
// answers a section's rows, in the block's order, each field typed as the GSC literal was.
//
// THE BLOCK (LF or CRLF lines; a TAB never occurs inside a field):
//   /* DATABLOCK 1
//   codec datablock-v1
//   contract 1
//   member <the member's path>
//   table config | diff | leans
//   stamp <16 hex: the first of sha256 over the row lines joined by LF>
//   rows <n>
//   row TAB <section> TAB <field> ...       field: i:INT | f:FLOAT | s:TEXT
//   DATABLOCK END */
// An INT is a 32-bit decimal literal; a FLOAT is the literal's own text, made a float32 as (float)strtod, the
// weapon table's reading. The writer refuses any literal whose strtof and (float)strtod differ, so both readings,
// and the compiler's, give the same bits. Anything else -- a missing marker or header line, a row count or stamp
// that differs from the rows, a bad field -- refuses the whole member with its reason.
#pragma once

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

#include "iw5_trace_digest.hpp"

namespace botnav::datablock {

constexpr std::size_t kMaxMemberBytes = 1u << 20;   // datablock.py MAX_MEMBER
constexpr std::size_t kMaxRows = 4096;
constexpr std::size_t kMaxFields = 16;
constexpr int kContract = 1;
constexpr const char* kCodec = "datablock-v1";

struct Field {
    char type = 's';        // 'i', 'f' or 's'
    int i = 0;
    float f = 0;
    std::string s;          // the text after "s:", or the literal text of an i or f
};
struct Row {
    std::string section;
    std::vector<Field> fields;
};
struct Table {
    std::string member, table, stamp;
    std::vector<Row> rows;
};

inline bool field_of(const std::string& text, Field* out, std::string* why) {
    if (text.size() < 2 || text[1] != ':') { *why = "a field without its type: " + text.substr(0, 30); return false; }
    Field f;
    f.type = text[0];
    f.s = text.substr(2);
    if (f.s.find('\t') != std::string::npos || f.s.find('\r') != std::string::npos) { *why = "a field with a tab"; return false; }
    if (f.type == 'i') {
        if (f.s.empty()) { *why = "an empty int"; return false; }
        char* end = nullptr;
        errno = 0;
        const long v = std::strtol(f.s.c_str(), &end, 10);
        if (errno || *end || v < INT_MIN || v > INT_MAX) { *why = "a bad int: " + f.s.substr(0, 30); return false; }
        f.i = static_cast<int>(v);
    } else if (f.type == 'f') {
        if (f.s.empty()) { *why = "an empty float"; return false; }
        char* end = nullptr;
        errno = 0;
        const double v = std::strtod(f.s.c_str(), &end);
        if (errno || *end) { *why = "a bad float: " + f.s.substr(0, 30); return false; }
        f.f = static_cast<float>(v);
    } else if (f.type != 's') {
        *why = std::string("an unknown field type ") + f.type;
        return false;
    }
    *out = std::move(f);
    return true;
}

inline std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::size_t at = 0;
    for (;;) {
        const std::size_t k = s.find(sep, at);
        out.push_back(s.substr(at, k == std::string::npos ? std::string::npos : k - at));
        if (k == std::string::npos) return out;
        at = k + 1;
    }
}

// The one block of a member's text. False and why on anything the writer would not have written.
inline bool parse(const std::string& member_text, Table* out, std::string* why) {
    std::string text;
    text.reserve(member_text.size());
    for (char c : member_text) if (c != '\r') text.push_back(c);
    const std::string begin = "/* DATABLOCK 1\n", end = "\nDATABLOCK END */";
    const std::size_t a = text.find(begin);
    if (a == std::string::npos) { *why = "no data block"; return false; }
    if (text.find(begin, a + 1) != std::string::npos) { *why = "two data blocks"; return false; }
    const std::size_t b = text.find(end, a + begin.size());
    if (b == std::string::npos) { *why = "an unclosed data block"; return false; }
    const auto lines = split(text.substr(a + begin.size(), b - a - begin.size()), '\n');
    static const char* const keys[6] = {"codec", "contract", "member", "table", "stamp", "rows"};
    std::string head[6];
    if (lines.size() < 6) { *why = "a short header"; return false; }
    for (int k = 0; k < 6; ++k) {
        const std::string want = std::string(keys[k]) + " ";
        if (lines[k].rfind(want, 0) != 0) { *why = std::string("no ") + keys[k] + " line"; return false; }
        head[k] = lines[k].substr(want.size());
    }
    if (head[0] != kCodec) { *why = "codec " + head[0]; return false; }
    if (head[1] != std::to_string(kContract)) { *why = "contract " + head[1]; return false; }
    Table t;
    t.member = head[2];
    t.table = head[3];
    t.stamp = head[4];
    std::string joined;
    for (std::size_t k = 6; k < lines.size(); ++k) {
        const auto cols = split(lines[k], '\t');
        if (cols.size() < 3 || cols[0] != "row" || cols[1].empty()) { *why = "a bad row line " + std::to_string(k - 5); return false; }
        if (cols.size() - 2 > kMaxFields) { *why = "a row with too many fields"; return false; }
        if (t.rows.size() == kMaxRows) { *why = "too many rows"; return false; }
        Row r;
        r.section = cols[1];
        for (std::size_t c = 2; c < cols.size(); ++c) {
            Field f;
            if (!field_of(cols[c], &f, why)) { *why = "row " + std::to_string(k - 5) + ": " + *why; return false; }
            r.fields.push_back(std::move(f));
        }
        t.rows.push_back(std::move(r));
        if (k > 6) joined += '\n';
        joined += lines[k];
    }
    if (std::to_string(t.rows.size()) != head[5]) { *why = "the row count differs: " + head[5]; return false; }
    const auto digest = botnav::iw5::sha256(std::span<const unsigned char>(
        reinterpret_cast<const unsigned char*>(joined.data()), joined.size()));
    if (digest.substr(0, 16) != t.stamp) { *why = "the rows are not the stamp's"; return false; }
    *out = std::move(t);
    return true;
}

// Why a parsed block must not be answered for this member and this stub, or "".
inline std::string refusal(const Table& t, const std::string& member, const std::string& stub_stamp) {
    if (t.member != member) return "member " + t.member;
    if (t.stamp != stub_stamp) return "stamp";
    return "";
}

}  // namespace botnav::datablock
