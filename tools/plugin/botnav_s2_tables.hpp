// botnav_s2_tables.hpp -- Stage S2 static table stores & live-dvar difficulty resolver for.
// Pure C++20, header-only, zero IW5 binary dependency so s2_tables_host.cpp can prove 100% parity offline
// (including live bots_diff_<id>_<key> dvar overrides, bots_diff_live=0/1, leans/deny order, route_types,
// weapon_types overwrite-last, and kit_char_code ASCII 32..126).
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "botnav_offload_datablock.hpp"

namespace botnav::s2 {

namespace db = ::botnav::datablock;

using DvarGetter = std::function<std::string(const char* name, const char* fallback)>;

struct Cell {
    char type = 'i';  // 'i', 'f', or 's'
    int i = 0;
    float f = 0.0f;
    std::string s;
};

struct BandMeta {
    std::string id;
    std::string title;
};

inline std::string title_for_band_id(const std::string& id) {
    if (id == "easy") return "Easy";
    if (id == "medium") return "Medium";
    if (id == "hard") return "Hard";
    if (id == "unfair") return "Unfair";
    std::string out = id;
    if (!out.empty()) {
        out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    }
    return out;
}

inline std::vector<BandMeta> diff_bands(const db::Table& table) {
    std::vector<BandMeta> out;
    // Prefer the authoritative "diff.levels" section written by datablock.py (exact id + title order).
    for (const db::Row& r : table.rows) {
        if (r.section == "diff.levels" && r.fields.size() >= 2) {
            out.push_back(BandMeta{r.fields[0].s, r.fields[1].s});
        }
    }
    if (!out.empty()) return out;
    // Fallback for synthetic tables without a diff.levels section.
    for (const db::Row& r : table.rows) {
        if (r.section.empty() || r.section.find('.') != std::string::npos) continue;
        bool seen = false;
        for (const auto& b : out) {
            if (b.id == r.section) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            out.push_back(BandMeta{r.section, title_for_band_id(r.section)});
        }
    }
    return out;
}

inline int clamp_band_index(int band_1based, int count) {
    if (count <= 0) return -1;
    if (band_1based < 1) return 0;
    if (band_1based > count) return count - 1;
    return band_1based - 1;
}

inline bool diff_live_enabled(const DvarGetter& get_dvar) {
    if (!get_dvar) return false;
    const std::string raw = get_dvar("bots_diff_live", "0");
    if (raw.empty()) return false;
    const double v = std::strtod(raw.c_str(), nullptr);
    return v > 0.0;
}

inline Cell resolve_diff_cell(
    const std::string& band_id,
    const std::string& key,
    const db::Field& authored,
    bool live_on,
    bool authored_only,
    const DvarGetter& get_dvar
) {
#ifdef S2_MUTANT_IGNORE_LIVE_DVAR
    (void)band_id; (void)key; (void)live_on; (void)authored_only; (void)get_dvar;
#else
    if (!authored_only && live_on && get_dvar) {
        const std::string dname = "bots_diff_" + band_id + "_" + key;
        const std::string raw = get_dvar(dname.c_str(), "");
        if (!raw.empty()) {
            if (authored.type == 's') {
                return Cell{'s', 0, 0.0f, raw};
            }
            // Matches GSC diff_refresh_map: getdvarfloat(name) -> float32 (0.0f on non-numeric text).
            const float fv = static_cast<float>(std::strtod(raw.c_str(), nullptr));
            return Cell{'f', 0, fv, raw};
        }
    }
#endif
    return Cell{authored.type, authored.i, authored.f, authored.s};
}

inline std::optional<Cell> diff_get(
    const db::Table& table,
    int band_1based,
    const std::string& section,
    const std::string& key,
    bool authored_only,
    const DvarGetter& get_dvar
) {
    const auto bands = diff_bands(table);
    const int idx = clamp_band_index(band_1based, static_cast<int>(bands.size()));
    if (idx < 0) return std::nullopt;
    const std::string& bid = bands[static_cast<std::size_t>(idx)].id;
    const bool live_on = !authored_only && diff_live_enabled(get_dvar);

    // Last row matching (bid, section, key) wins, matching GSC sequential assignment.
    const db::Field* found = nullptr;
    for (const db::Row& r : table.rows) {
        if (r.section == bid && r.fields.size() >= 3 && r.fields[0].s == section && r.fields[1].s == key) {
            found = &r.fields[2];
        }
    }
    if (!found) return std::nullopt;
    return resolve_diff_cell(bid, key, *found, live_on, authored_only, get_dvar);
}

inline std::vector<std::pair<std::string, Cell>> diff_section(
    const db::Table& table,
    int band_1based,
    const std::string& section,
    bool authored_only,
    const DvarGetter& get_dvar
) {
    std::vector<std::pair<std::string, Cell>> out;
    const auto bands = diff_bands(table);
    const int idx = clamp_band_index(band_1based, static_cast<int>(bands.size()));
    if (idx < 0) return out;
    const std::string& bid = bands[static_cast<std::size_t>(idx)].id;
    const bool live_on = !authored_only && diff_live_enabled(get_dvar);

    std::unordered_map<std::string, std::size_t> pos;
    for (const db::Row& r : table.rows) {
        if (r.section != bid || r.fields.size() < 3 || r.fields[0].s != section) continue;
        const std::string& k = r.fields[1].s;
        Cell cell = resolve_diff_cell(bid, k, r.fields[2], live_on, authored_only, get_dvar);
        const auto it = pos.find(k);
        if (it != pos.end()) {
            out[it->second].second = std::move(cell);
        } else {
            pos[k] = out.size();
            out.emplace_back(k, std::move(cell));
        }
    }
    return out;
}

inline bool is_ascii_lower_alpha(char c) noexcept {
    return c >= 'a' && c <= 'z';
}

// Mirrors _bot_personality.gsc::bot_match_short_femboy_frag(): requires a non-letter left
// boundary and clean word/suffix right boundary for short fragments ("fox", "cat", "nya") so
// ordinary words like "caterpillar", "foxtrot", and "kenya" never false-match.
inline bool match_short_femboy_frag(const std::string& low, const std::string& frag) noexcept {
    const std::size_t flen = frag.size();
    const std::size_t nlen = low.size();
    if (flen == 0u || nlen < flen) return false;
    for (std::size_t pos = 0u; pos + flen <= nlen; ++pos) {
        if (low.compare(pos, flen, frag) != 0) continue;
        if (pos > 0u && is_ascii_lower_alpha(low[pos - 1u])) continue;
        if (frag == "nya") return true;
        const std::size_t end = pos + flen;
        if (end >= nlen || !is_ascii_lower_alpha(low[end])) return true;
        const std::size_t rem = nlen - end;
        if ((rem >= 3u && low.compare(end, 3u, "boy") == 0) ||
            (rem >= 4u && low.compare(end, 4u, "girl") == 0)) {
            return true;
        }
        if (frag == "cat") {
            const char c0 = low[end];
            if ((c0 == 's' || c0 == 'z') && (rem == 1u || !is_ascii_lower_alpha(low[end + 1u]))) {
                return true;
            }
        }
        if (frag == "fox") {
            const char c0 = low[end];
            if (c0 == 'y' && (rem == 1u || !is_ascii_lower_alpha(low[end + 1u]))) {
                return true;
            }
            if (rem >= 2u) {
                const bool is_ie_or_es =
                    (low.compare(end, 2u, "ie") == 0 || low.compare(end, 2u, "es") == 0);
                if (is_ie_or_es && (rem == 2u || !is_ascii_lower_alpha(low[end + 2u]))) {
                    return true;
                }
            }
        }
    }
    return false;
}

inline bool contains_lean_frag(const std::string& low, const std::string& frag) noexcept {
    if (frag == "fox" || frag == "cat" || frag == "nya") {
        return match_short_femboy_frag(low, frag);
    }
    return low.find(frag) != std::string::npos;
}

// Matches _bot_personality.gsc::bot_name_multi_table() (lines 2092-2142) with exact float32 multiplication.
inline std::vector<float> name_leans_mult(
    const db::Table& table,
    const std::string& lower_name,
    const std::vector<std::string>& ids,
    bool names_enabled
) {
    std::vector<float> mult(ids.size(), 1.0f);
    if (!names_enabled || ids.empty()) return mult;

    std::unordered_map<std::string, std::size_t> id_index;
    id_index.reserve(ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        id_index[ids[i]] = i;
    }

    for (const db::Row& r : table.rows) {
        if (r.section != "-" || r.fields.size() < 3) continue;
        const std::string& kind = r.fields[0].s;
        const bool deny = (kind == "deny");
        if (!deny && (kind != "lean" || r.fields.size() < 4)) continue;

        const std::string& frag = r.fields[1].s;
        if (!contains_lean_frag(lower_name, frag)) continue;

        const float factor = deny
            ? 0.0f
            : (r.fields[3].type == 'f' ? r.fields[3].f : static_cast<float>(r.fields[3].i));

        const auto row_ids = db::split(r.fields[2].s, ',');
        for (const std::string& id : row_ids) {
            const auto it = id_index.find(id);
            if (it == id_index.end()) continue;
            const std::size_t idx = it->second;
            if (deny) {
#ifndef S2_MUTANT_LEANS_IGNORE_DENY
                mult[idx] = 0.0f;
#endif
                continue;
            }
            if (mult[idx] > 0.0f) {
                mult[idx] = static_cast<float>(mult[idx] * factor);
            }
        }
    }
    return mult;
}

class RouteTypesStore {
public:
    void reset() { by_type_.clear(); }

    void add(const std::string& type, int node_id) {
        if (type.empty()) return;
        by_type_[type].push_back(node_id);
    }

    const std::vector<int>& get(const std::string& type) const {
        static const std::vector<int> kEmpty;
        const auto it = by_type_.find(type);
        return (it != by_type_.end()) ? it->second : kEmpty;
    }

    std::size_t type_count() const { return by_type_.size(); }

private:
    std::map<std::string, std::vector<int>> by_type_;
};

class WeaponTypesStore {
public:
    void reset() { by_name_.clear(); }

    void set(const std::string& name, const std::string& wtype) {
        if (name.empty()) return;
        by_name_[name] = wtype;
    }

    std::string get(const std::string& name) const {
        const auto it = by_name_.find(name);
        return (it != by_name_.end()) ? it->second : std::string();
    }

    std::size_t size() const { return by_name_.size(); }

private:
    std::unordered_map<std::string, std::string> by_name_;
};

// Matches _bot_loadout.gsc::kit_char_code() (ASCII 32..126 -> 1..95, else 0).
inline int kit_char_code(const std::string& ch) {
    if (ch.size() != 1) return 0;
    const unsigned char c = static_cast<unsigned char>(ch[0]);
    if (c < 32 || c > 126) return 0;
#ifdef S2_MUTANT_KIT_CHAR_OFFBY1
    return static_cast<int>(c - 32);
#else
    return static_cast<int>(c - 31);
#endif
}

// Stage S2 Tier B: static personality archetype table parsed from _bot_personality.gsc's
// already-opened datablock ("defaults" 60 rows + "roster" 13 archetypes / 435 overrides).
class PersonalityStore {
public:
    void reset() {
        order_.clear();
        by_id_.clear();
    }

    void load(const db::Table& table) {
        reset();
        std::unordered_map<std::string, Cell> defaults;
        for (const db::Row& r : table.rows) {
            if (r.section == "defaults" && r.fields.size() >= 2) {
                const db::Field& v = r.fields[1];
                defaults[r.fields[0].s] = Cell{v.type, v.i, v.f, v.s};
            }
        }
        std::unordered_map<std::string, Cell>* cur = nullptr;
        for (const db::Row& r : table.rows) {
            if (r.section != "roster" || r.fields.empty()) continue;
            const std::string& tag = r.fields[0].s;
            if (tag == "a" && r.fields.size() >= 4) {
                const std::string& id = r.fields[1].s;
                const std::string& title = r.fields[2].s;
                const db::Field& w = r.fields[3];
                auto& rec = by_id_[id];
                rec = defaults;
                rec["id"] = Cell{'s', 0, 0.0f, id};
                rec["title"] = Cell{'s', 0, 0.0f, title};
                rec["weight"] = Cell{w.type, w.i, w.f, w.s};
                order_.push_back(id);
                cur = &rec;
            } else if (tag == "f" && r.fields.size() >= 3 && cur != nullptr) {
#ifndef S2_MUTANT_PERSONA_SKIP_OVERRIDE
                const db::Field& v = r.fields[2];
                (*cur)[r.fields[1].s] = Cell{v.type, v.i, v.f, v.s};
#endif
            }
        }
    }

    const std::vector<std::string>& ids() const { return order_; }

    bool exists(const std::string& id) const {
        return by_id_.find(id) != by_id_.end();
    }

    std::optional<Cell> get(const std::string& id, const std::string& field) const {
        const auto it = by_id_.find(id);
        if (it == by_id_.end()) return std::nullopt;
        const auto fit = it->second.find(field);
        if (fit == it->second.end()) return std::nullopt;
        return fit->second;
    }

private:
    std::vector<std::string> order_;
    std::unordered_map<std::string, std::unordered_map<std::string, Cell>> by_id_;
};

}  // namespace botnav::s2
