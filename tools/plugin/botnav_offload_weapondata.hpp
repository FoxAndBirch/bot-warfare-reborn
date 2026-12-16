// botnav_offload_weapondata.hpp -- the bots' weapon table, read from its data block and answered natively
// (optimization, 2026-11-05; OWNER GO 11-05, conditions in memory/handoffs/weapontable-native-plan).
//
// The pack's member maps/mp/bots/_bot_weapondata.gsc stays the one the Weapon Lab swaps. It holds a small
// stub and ONE comment block of numbers, which compiles to nothing; the DLL reads that member through the
// engine's own file reader and answers here what the generated GSC answered before, element for element:
//
//   rows             every profile row: [name, n1 .. nN], N from 9 to kMaxRowNumbers (bot_cal_row's arguments)
//   atts             every attachment row: [token, n1 .. nN]
//   excl             every exclusion: [scope, item]
//   kick(raw)        the kick numbers for the name a bot HOLDS: [1, n1 .. n15 (, n16 refire)] or [0]
//   times(raw)       the dry-gun times: [1, n1 .. n11] or [0]
//
// THE LOOKUP, as the legacy render wrote it (codlab/games/iw5/botcal.py render and _times_lines):
// tokens = strtok( raw, "_" ); fewer than 2 or tokens[ 0 ] != "iw5": not found. m = the OR of the bits of
// tokens[ 2 .. ]; the gun is tokens[ 1 ]; the answer is that gun's row whose want equals m & its mask.
//
// NUMBERS keep their GSC type: botcal writes them with %.8g, so a whole number has no '.', no exponent and
// no letters and is an INT literal in the GSC (95, 1000); anything else is a float. A float is converted as
// (float)strtod, the way a decimal literal becomes a float32.
//
// THE BLOCK (inside one /* ... */ of the member; line by line, single spaces):
//   BOTCAL-DATA 1
//   stamp <the rest of the line>
//   contract <n>
//   row <name> <9 to 18 numbers>     att <token> <9 to 18 numbers>     excl <scope> <item>
//   kickbit <token> <bit>            kick <gun> <mask> <want> <15 or 16 numbers>
//   timebit <token> <bit>            time <gun> <mask> <want> <11 numbers>
//   BOTCAL-DATA END
// Anything else, a repeated gun/want, a bit that is not a single power of two, or a block missing either
// marker, refuses the whole table with its reason.
#pragma once

#include "hal/game_traits.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace botnav::weapondata {

constexpr int kBlockVersion = 1;
constexpr int kContract = 2;                 // botcal.TABLE_CONTRACT for the block form
// The member's cap, set from the max-size boot (job 20261105-wdmaxsize-k12: a 2,722,596-byte member booted and
// read). botwarfare/tools/weaponblock.py MAX_MEMBER is the same number, and the build reads this line to check it.
constexpr std::size_t kMaxMemberBytes = 3u << 20;
// A row's numbers: bot_cal_row's nine multipliers at least, its whole argument list at most. botcal writes 9, 16
// (the recoil curve), 17 (zoom, C4) or 18 (two-shot reach, C5). weaponblock.py ROW_MAX is the same number and
// generates the stub's bot_cal_row call from it; the build reads this line and refuses when the two differ, so a
// nineteenth argument stops the build instead of being dropped by the stub or refused here at load.
constexpr std::size_t kMinRowNumbers = 9;
constexpr std::size_t kMaxRowNumbers = 18;

struct Num {
    bool integer = false;
    int i = 0;
    float f = 0.0f;
};

struct Row {
    std::string name;
    std::vector<Num> v;
};

struct Pick {
    int want = 0;
    std::vector<Num> v;
};

struct Gun {
    int mask = 0;
    std::vector<Pick> picks;
};

struct Table {
    std::string stamp;
    int contract = 0;
    std::vector<Row> rows, atts;
    std::vector<std::pair<std::string, std::string>> excl;
    std::map<std::string, int> kick_bits, time_bits;
    std::map<std::string, Gun> kick, time;
};

inline bool number(const std::string& s, Num& out) {
    if (s.empty()) return false;
    bool whole = true;
    for (std::size_t k = 0; k < s.size(); ++k) {
        const char c = s[k];
        if (c == '-' && k == 0) continue;
        if (c < '0' || c > '9') { whole = false; break; }
    }
    if (whole) {
        if (s == "-") return false;
        errno = 0;
        char* end = nullptr;
        const long v = std::strtol(s.c_str(), &end, 10);
        if (errno || *end || v < -2147483647L || v > 2147483647L) return false;
        out.integer = true; out.i = static_cast<int>(v); out.f = static_cast<float>(v);
        return true;
    }
    errno = 0;
    char* end = nullptr;
    const double d = std::strtod(s.c_str(), &end);
    if (errno || *end || !std::isfinite(d)) return false;
    out.integer = false; out.f = static_cast<float>(d); out.i = 0;
    return true;
}

inline std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::string w;
    std::istringstream in(line);
    while (in >> w) out.push_back(w);
    return out;
}

inline bool power_of_two(int b) { return b > 0 && (b & (b - 1)) == 0; }

// The block out of the member's text: between "BOTCAL-DATA <version>" and "BOTCAL-DATA END", both inside
// one comment. why: the refusal, worded for the console line.
inline bool parse(const std::string& member, Table& t, std::string& why) {
    t = Table{};
    if (member.size() > kMaxMemberBytes) {
        why = "the member is larger than " + std::to_string(kMaxMemberBytes) + " bytes";
        return false;
    }
    const std::string head = "BOTCAL-DATA ";
    const std::size_t a = member.find(head);
    if (a == std::string::npos) { why = "no data block in the member"; return false; }
    const std::size_t open = member.rfind("/*", a), close = member.find("*/", a);
    if (open == std::string::npos || close == std::string::npos || member.find("*/", open) != close) {
        why = "the data block is not inside one comment"; return false;
    }
    const std::size_t end = member.find("BOTCAL-DATA END", a);
    if (end == std::string::npos || end > close) { why = "the data block has no end"; return false; }
    std::istringstream in(member.substr(a, end - a));
    std::string line;
    bool first = true, have_stamp = false, have_contract = false;
    std::map<std::pair<std::string, int>, bool> seen_kick, seen_time;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (first) {
            first = false;
            if (line != head + std::to_string(kBlockVersion)) { why = "the data block's version is not 1"; return false; }
            continue;
        }
        if (line.rfind("stamp ", 0) == 0) { t.stamp = line.substr(6); have_stamp = true; continue; }
        const std::vector<std::string> w = words(line);
        if (w.empty()) continue;
        const std::string& k = w[0];
        auto nums = [&](std::size_t from, std::vector<Num>& v) {
            for (std::size_t j = from; j < w.size(); ++j) {
                Num n;
                if (!number(w[j], n)) return false;
                v.push_back(n);
            }
            return true;
        };
        if (k == "contract" && w.size() == 2) {
            Num n;
            if (!number(w[1], n) || !n.integer) { why = "a bad contract line"; return false; }
            t.contract = n.i; have_contract = true;
        } else if ((k == "row" || k == "att") && w.size() >= 2 + kMinRowNumbers && w.size() <= 2 + kMaxRowNumbers) {
            // nine multipliers; the seven recoil numbers, zoom and two-shot reach only when the gun has them
            Row r; r.name = w[1];
            if (!nums(2, r.v)) { why = "a bad number in " + k + " " + w[1]; return false; }
            (k == "row" ? t.rows : t.atts).push_back(std::move(r));
        } else if (k == "excl" && w.size() == 3) {
            t.excl.emplace_back(w[1], w[2]);
        } else if ((k == "kickbit" || k == "timebit") && w.size() == 3) {
            Num n;
            if (!number(w[2], n) || !n.integer || !power_of_two(n.i)) { why = "a bit that is not one power of two: " + line; return false; }
            auto& bits = k == "kickbit" ? t.kick_bits : t.time_bits;
            if (bits.count(w[1])) { why = "a bit named twice: " + w[1]; return false; }
            bits[w[1]] = n.i;
        } else if ((k == "kick" && (w.size() == 19 || w.size() == 20)) || (k == "time" && w.size() == 15)) {
            Num mask, want;
            if (!number(w[2], mask) || !mask.integer || !number(w[3], want) || !want.integer || (want.i & ~mask.i)) {
                why = "a bad mask or want: " + line; return false;
            }
            auto& seen = k == "kick" ? seen_kick : seen_time;
            if (seen[{w[1], want.i}]) { why = "a gun's answer written twice: " + w[1]; return false; }
            seen[{w[1], want.i}] = true;
            Gun& g = (k == "kick" ? t.kick : t.time)[w[1]];
            if (!g.picks.empty() && g.mask != mask.i) { why = "one gun under two masks: " + w[1]; return false; }
            g.mask = mask.i;
            Pick p; p.want = want.i;
            if (!nums(4, p.v)) { why = "a bad number in " + k + " " + w[1]; return false; }
            g.picks.push_back(std::move(p));
        } else {
            why = "an unknown line in the data block: " + line.substr(0, 60);
            return false;
        }
    }
    if (!have_stamp || t.stamp.empty()) { why = "the data block has no stamp"; return false; }
    if (!have_contract) { why = "the data block has no contract"; return false; }
    return true;
}

// strtok( raw, "_" ) as the GSC builtin splits: empty pieces are not tokens.
inline std::vector<std::string> tokens(const std::string& raw) {
    std::vector<std::string> out;
    std::string cur;
    for (const char c : raw) {
        if (c == '_') { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur.push_back(c);
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// Normalize a live WaW (T4) weapon asset name to its calibration row key (matches _bot_weapondata_t4.gsc):
//   - gl_<base>_mp / gl_<base> -> <base> (all 6 rifle-grenade assets)
//   - <base>_bipod_{stand,crouch,prone}_mp -> <base> (with type99_lmg -> type99lmg; all 18 deployed bipods)
//   - preserves the 5 *_scoped bolt-action/Garand rows verbatim
//   - strips single trailing WaW attachment suffix (_silenced, _aperture, _bigammo, _flash, _bayonet,
//     _telescopic, _bipod, _grip, _sawoff, _gl)
//   - zero "iw5_" prefix assumption.
inline std::string normalize_t4_weapon_key(std::string_view raw) {
    if (raw.empty()) return {};
    std::string s;
    s.reserve(raw.size());
    for (const char c : raw) {
        s.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }

    auto ends_with = [](const std::string& str, std::string_view suf) -> bool {
        return str.size() > suf.size() &&
               str.compare(str.size() - suf.size(), suf.size(), suf.data(), suf.size()) == 0;
    };

    if (ends_with(s, "_mp")) {
        s.resize(s.size() - 3u);
    }

    if (s.size() > 3u && s.compare(0u, 3u, "gl_") == 0) {
        s.erase(0u, 3u);
        return s;
    }

    static constexpr std::string_view kBipodSufs[3] = {
        "_bipod_stand", "_bipod_crouch", "_bipod_prone",
    };
    for (const std::string_view bs : kBipodSufs) {
        if (ends_with(s, bs)) {
            s.resize(s.size() - bs.size());
            if (s == "type99_lmg") return "type99lmg";
            return s;
        }
    }

    if (s == "kar98k_scoped" || s == "mosinrifle_scoped" || s == "type99rifle_scoped" ||
        s == "springfield_scoped" || s == "m1garand_scoped") {
        return s;
    }

    static constexpr std::string_view kAttSufs[10] = {
        "_silenced", "_aperture", "_bigammo", "_flash", "_bayonet",
        "_telescopic", "_bipod", "_grip", "_sawoff", "_gl",
    };
    for (const std::string_view suf : kAttSufs) {
        if (ends_with(s, suf)) {
            s.resize(s.size() - suf.size());
            return s;
        }
    }

    return s;
}

inline const Row* find_row(const Table& t, const std::string& raw) {
#ifdef BOTNAV_GAME_T4
    if (raw.empty()) return nullptr;
    // Carbon Catch #7: check exact lowercased <stem_with_att> (incl. gl_* / *_bipod_* / *_silenced / *_flash /
    // *_sawoff / *_bigammo / *_telescopic / *_grip / *_scoped) in t.rows FIRST before falling back to stripped base key.
    std::string stem;
    stem.reserve(raw.size());
    for (const char c : raw) {
        stem.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    if (stem.size() > 3u && stem.compare(stem.size() - 3u, 3u, "_mp", 3u) == 0) {
        stem.resize(stem.size() - 3u);
    }
    if (!stem.empty()) {
        for (const Row& r : t.rows) {
            if (r.name == stem) return &r;
        }
    }
    const std::string key = normalize_t4_weapon_key(raw);
    if (key.empty() || key == stem) return nullptr;
    for (const Row& r : t.rows) {
        if (r.name == key) return &r;
    }
    return nullptr;
#else
    for (const Row& r : t.rows) {
        if (r.name == raw) return &r;
    }
    const std::vector<std::string> tk = tokens(raw);
    if (tk.size() >= 2 && tk[0] == "iw5") {
        for (const Row& r : t.rows) {
            if (r.name == tk[1]) return &r;
        }
    }
    return nullptr;
#endif
}

inline const std::vector<Num>* lookup(const std::map<std::string, Gun>& guns, const std::map<std::string, int>& bits,
                                      const std::string& raw) {
#ifdef BOTNAV_GAME_T4
    const std::string gun = normalize_t4_weapon_key(raw);
    if (gun.empty()) return nullptr;
    std::string lower_raw;
    lower_raw.reserve(raw.size());
    for (const char c : raw) {
        lower_raw.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    const std::vector<std::string> tk = tokens(lower_raw);
    int m = 0;
    for (const std::string& tok : tk) {
        const auto b = bits.find(tok);
        if (b != bits.end()) m |= b->second;
    }
    const auto g = guns.find(gun);
    if (g == guns.end()) return nullptr;
    for (const Pick& p : g->second.picks) {
        if ((m & g->second.mask) == p.want) return &p.v;
    }
    return nullptr;
#else
    const std::vector<std::string> tk = tokens(raw);
    if (tk.size() < 2 || tk[0] != "iw5") return nullptr;
    int m = 0;
    for (std::size_t k = 2; k < tk.size(); ++k) {
        const auto b = bits.find(tk[k]);
        if (b != bits.end()) m |= b->second;
    }
    const auto g = guns.find(tk[1]);
    if (g == guns.end()) return nullptr;
    for (const Pick& p : g->second.picks) {
        if ((m & g->second.mask) == p.want) return &p.v;
    }
    return nullptr;
#endif
}

inline const std::vector<Num>* kick(const Table& t, const std::string& raw) { return lookup(t.kick, t.kick_bits, raw); }
inline const std::vector<Num>* times(const Table& t, const std::string& raw) { return lookup(t.time, t.time_bits, raw); }

// Why a table may not be used with the stub that asked: nothing when it may.
inline std::string refusal(const Table& t, const std::string& stub_stamp) {
    if (t.contract != kContract) return "contract";
    if (t.stamp != stub_stamp) return "stamp";
    return "";
}

// ---------------------------------------------------------------------------
// Per-mod external botcal.dat loader (Release Plan v2.1 Track R4 Sec 3 #2)
// ---------------------------------------------------------------------------

// Strictly accepts ONLY "mods/<slug>" where <slug> is 1..64 safe single-segment chars
// [A-Za-z0-9_.-], not starting with '.', and containing no "..", ":", "\", "/", or ";".
inline bool is_safe_mod_fs_game(const std::string& fs_game, std::string* out_slug = nullptr) {
    if (fs_game.size() <= 5u || fs_game.compare(0u, 5u, "mods/") != 0) return false;
    const std::string slug = fs_game.substr(5u);
    if (slug.empty() || slug.size() > 64u) return false;
    if (slug[0] == '.') return false;
    if (slug.find("..") != std::string::npos) return false;
    for (const char c : slug) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    if (out_slug) *out_slug = slug;
    return true;
}

inline std::vector<std::string> mod_botcal_candidates(const std::string& fs_game,
                                                      const std::string& fs_homepath,
                                                      const std::string& fs_basepath,
                                                      const std::string& dll_dir) {
    std::vector<std::string> out;
    std::string slug;
    const bool has_mod = !fs_game.empty();
    if (has_mod) {
        if (!is_safe_mod_fs_game(fs_game, &slug)) return out;
    }
#ifndef BOTNAV_GAME_T4
    else {
        return out;
    }
#endif

    auto trim_slash = [](std::string s) {
        while (!s.empty() && (s.back() == '\\' || s.back() == '/')) s.pop_back();
        return s;
    };
    std::vector<std::string> roots;
    auto add_root = [&](const std::string& root) {
        const std::string base = trim_slash(root);
        if (base.empty()) return;
        for (const std::string& existing : roots) {
            if (existing == base) return;
        }
        roots.push_back(base);
    };

    if (!fs_homepath.empty()) add_root(fs_homepath);
    if (!fs_basepath.empty()) add_root(fs_basepath);
    if (!dll_dir.empty()) {
        std::string d = trim_slash(dll_dir);
        const std::size_t sep = d.find_last_of("\\/");
        if (sep != std::string::npos) {
            std::string tail = d.substr(sep + 1u);
            for (char& c : tail) {
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
            }
            if (tail == "plugins") {
                const std::string parent = d.substr(0u, sep);
                add_root(parent + "\\storage\\" + std::string(botnav::hal::GameTraits::kGameTag));
                add_root(parent);
            }
        }
    }

    auto add_path = [&](const std::string& p) {
        for (const std::string& existing : out) {
            if (existing == p) return;
        }
        out.push_back(p);
    };

    if (has_mod) {
        for (const std::string& base : roots) {
            add_path(base + "\\mods\\" + slug + "\\botcal.dat");
        }
    }
#ifdef BOTNAV_GAME_T4
    for (const std::string& base : roots) {
        add_path(base + "\\raw\\botcal.dat");
    }
#endif
    return out;
}

enum class ModLoadStatus {
    kNotApplicable = 0,  // vanilla MW3 (empty fs_game)
    kUnsafeFsGame,       // non-empty fs_game failed strict mods/<slug> validation
    kNotFound,           // safe mods/<slug>, but no botcal.dat present
    kMalformed,          // botcal.dat present, but unreadable/corrupt/bad contract/empty
    kLoaded,             // valid BOTCAL-DATA 1 table loaded from mod folder
};

inline ModLoadStatus load_mod_botcal_dat(const std::string& fs_game,
                                         const std::string& fs_homepath,
                                         const std::string& fs_basepath,
                                         const std::string& dll_dir,
                                         Table& out_table,
                                         std::string& out_path,
                                         std::string& out_why,
                                         int* out_bytes = nullptr) {
    out_path.clear();
    out_why.clear();
    if (out_bytes) *out_bytes = -1;
#ifndef BOTNAV_GAME_T4
    if (fs_game.empty()) return ModLoadStatus::kNotApplicable;
#endif
    std::string slug;
    if (!fs_game.empty() && !is_safe_mod_fs_game(fs_game, &slug)) {
        out_why = "unsafe fs_game";
        return ModLoadStatus::kUnsafeFsGame;
    }
    const std::vector<std::string> cands = mod_botcal_candidates(fs_game, fs_homepath, fs_basepath, dll_dir);
    for (const std::string& cand : cands) {
        std::ifstream f(cand, std::ios::binary | std::ios::ate);
        if (!f.is_open()) continue;
        out_path = cand;
        const std::streamoff sz = f.tellg();
        if (sz <= 0 || static_cast<std::size_t>(sz) > kMaxMemberBytes) {
            out_why = "invalid botcal.dat size";
            return ModLoadStatus::kMalformed;
        }
        f.seekg(0, std::ios::beg);
        std::string text(static_cast<std::size_t>(sz), '\0');
        if (!f.read(text.data(), sz)) {
            out_why = "failed reading botcal.dat";
            return ModLoadStatus::kMalformed;
        }
        Table parsed;
        std::string pwhy;
        if (!parse(text, parsed, pwhy)) {
            out_why = pwhy;
            return ModLoadStatus::kMalformed;
        }
        if (parsed.contract != kContract) {
            out_why = "contract";
            return ModLoadStatus::kMalformed;
        }
        if (parsed.rows.empty()) {
            out_why = "no weapon rows";
            return ModLoadStatus::kMalformed;
        }
        out_table = std::move(parsed);
        if (out_bytes) *out_bytes = static_cast<int>(sz);
        return ModLoadStatus::kLoaded;
    }
    return ModLoadStatus::kNotFound;
}

}  // namespace botnav::weapondata
