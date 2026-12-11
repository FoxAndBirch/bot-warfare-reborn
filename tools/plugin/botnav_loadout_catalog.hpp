// botnav_loadout_catalog.hpp -- Phase 1C Part B direct wdglue + dbglue -> loadout::Catalog builder.
//
// Pure, engine-free C++20 logic mirroring _bot_weaponcal.gsc, _bot_loadout.gsc, and _bot_personality.gsc
// bit-for-bit so loadout_plan_direct_v1 builds and caches one Catalog per weapondata stamp instead of
// GSC re-uploading ~100 gun/compatible/streak/intent calls per bot.
#pragma once

#include "botnav_loadout_planner.hpp"
#include "botnav_offload_weapondata.hpp"
#include "botnav_s2_tables.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace botnav::loadout::direct {

struct GunStatic {
    std::string name;
    int clipsize = 0;
    std::vector<std::string> attachments;
};

struct StaticSeeds {
    std::vector<GunStatic> guns;
    std::vector<StreakRules> streaks;
    std::vector<std::pair<std::string, std::string>> compatible;
};

struct CachedCatalog {
    std::string wd_stamp;
    std::uint64_t seed_gen = 0u;
    std::uint64_t wtype_gen = 0u;
    bool ready = false;
    Catalog catalog;

    void clear() {
        wd_stamp.clear();
        seed_gen = 0u;
        wtype_gen = 0u;
        ready = false;
        catalog = Catalog{};
    }
};

inline float num_float(const weapondata::Num& n) noexcept {
    return n.integer ? static_cast<float>(n.i) : n.f;
}

inline int num_int(const weapondata::Num& n) noexcept {
    return n.integer ? n.i : static_cast<int>(n.f);
}

// Mirrors _bot_weaponcal.gsc::bot_cal_class_of() for statstable weapon types.
inline std::string_view class_of_type(std::string_view wtype) noexcept {
    if (wtype == "weapon_assault" || wtype == "weapon_riot") return "rifle";
    if (wtype == "weapon_smg" || wtype == "weapon_machine_pistol") return "smg";
    if (wtype == "weapon_lmg") return "mg";
    if (wtype == "weapon_sniper") return "sniper";
    if (wtype == "weapon_shotgun") return "spread";
    if (wtype == "weapon_pistol") return "pistol";
    if (wtype == "weapon_projectile") return "rocketlauncher";
    return {};
}

// Mirrors _bot_weaponcal.gsc::bot_range_for_class().
inline float range_for_class(std::string_view cls) noexcept {
    if (cls == "spread") return 240.0f;
    if (cls == "rocketlauncher") return 800.0f;
    if (cls == "smg") return 450.0f;
    if (cls == "pistol") return 380.0f;
    if (cls == "rifle") return 850.0f;
    if (cls == "mg") return 1050.0f;
    if (cls == "sniper") return 1900.0f;
    return 800.0f;
}

// Mirrors _bot_weaponcal.gsc::bot_cal_excluded().
inline bool is_excluded(const weapondata::Table& wd, std::string_view weap, std::string_view item) noexcept {
    if (item.empty() || item == "none" || item == "specialty_null") return false;
    for (const auto& [scope, blocked] : wd.excl) {
        if (blocked != item) continue;
        if (scope == "*" || (!weap.empty() && scope == weap)) return true;
    }
    return false;
}

// Mirrors _bot_loadout.gsc::kit_proficiencies() + bot_cal_excl_filter() + "specialty_null".
inline std::vector<std::string> build_buffs(const weapondata::Table& wd, std::string_view weap,
                                            std::string_view wtype) {
    static constexpr std::array<std::string_view, 6> kAssault{
        "specialty_bling", "specialty_bulletpenetration", "specialty_marksman",
        "specialty_sharp_focus", "specialty_holdbreathwhileads", "specialty_reducedsway",
    };
    static constexpr std::array<std::string_view, 6> kSmg{
        "specialty_bling", "specialty_marksman", "specialty_sharp_focus",
        "specialty_reducedsway", "specialty_longerrange", "specialty_fastermelee",
    };
    static constexpr std::array<std::string_view, 6> kLmg{
        "specialty_bling", "specialty_bulletpenetration", "specialty_marksman",
        "specialty_sharp_focus", "specialty_reducedsway", "specialty_lightweight",
    };
    static constexpr std::array<std::string_view, 6> kSniper{
        "specialty_bling", "specialty_bulletpenetration", "specialty_marksman",
        "specialty_sharp_focus", "specialty_reducedsway", "specialty_lightweight",
    };
    static constexpr std::array<std::string_view, 6> kShotgun{
        "specialty_bling", "specialty_marksman", "specialty_sharp_focus",
        "specialty_longerrange", "specialty_fastermelee", "specialty_moredamage",
    };
    static constexpr std::array<std::string_view, 2> kRiot{
        "specialty_fastermelee", "specialty_lightweight",
    };

    std::vector<std::string> out;
    auto push_filtered = [&](auto&& list) {
        for (const std::string_view p : list) {
            if (!is_excluded(wd, weap, p)) out.emplace_back(p);
        }
    };
    if (wtype == "weapon_assault") push_filtered(kAssault);
    else if (wtype == "weapon_smg") push_filtered(kSmg);
    else if (wtype == "weapon_lmg") push_filtered(kLmg);
    else if (wtype == "weapon_sniper") push_filtered(kSniper);
    else if (wtype == "weapon_shotgun") push_filtered(kShotgun);
    else if (wtype == "weapon_riot") push_filtered(kRiot);
    out.emplace_back("specialty_null");
    return out;
}

// Mirrors _bot_personality.gsc::intent_perks().
inline std::vector<std::pair<std::string, std::string>> default_intent_fragments() {
    return {
        {"close",   "longersprint,bulletaccuracy,stalker"},
        {"mobile",  "quickdraw,stalker,longersprint,lightweight"},
        {"hold",    "fastreload,blastshield,detectexplosive"},
        {"quiet",   "quieter,coldblooded"},
        {"aware",   "detectexplosive,paint,autospot"},
        {"air",     "blindeye"},
        {"sustain", "scavenger,reducedsway"},
    };
}

// Mirrors _bot_weaponcal.gsc::bot_cal_zoom_medians().
inline std::map<std::string, int> compute_zoom_medians(const weapondata::Table& wd,
                                                       const s2::WeaponTypesStore& wtypes) {
    std::map<std::string, std::vector<int>> by_cls;
    for (const auto& row : wd.rows) {
        if (row.v.size() < 17u) continue;
        const int z = num_int(row.v[16]);
        if (z <= 0) continue;
        const std::string wt = wtypes.get(row.name);
        if (wt.empty()) continue;
        const std::string_view cls = class_of_type(wt);
        if (cls.empty()) continue;
        by_cls[std::string(cls)].push_back(z);
    }
    std::map<std::string, int> medians;
    for (auto& [cls, vals] : by_cls) {
        std::sort(vals.begin(), vals.end());
        medians[cls] = vals[(vals.size() - 1u) / 2u];
    }
    return medians;
}

inline WeaponRules build_weapon_rules(const weapondata::Table& wd,
                                      const weapondata::Row* row,
                                      const std::map<std::string, int>& zoom_medians,
                                      const std::string& name,
                                      const std::string& wtype,
                                      int clipsize,
                                      const std::vector<std::string>& raw_atts) {
    WeaponRules wr;
    wr.name = name;
    wr.type = wtype;
    const std::string_view cls = class_of_type(wtype);

    float weight = 1.0f;
    wr.range_scale = 1.0f;
    wr.hip = 1.0f;
    wr.kick = 1.0f;
    wr.zoom = 0;
    bool has_twoshot = false;
    float twoshot = 0.0f;

    if (row && row->v.size() >= 4u) {
        wr.range_scale = num_float(row->v[0]);
        wr.hip = num_float(row->v[1]);
        wr.kick = num_float(row->v[2]);
        weight = num_float(row->v[3]);
        if (row->v.size() >= 17u) {
            const int z = num_int(row->v[16]);
            if (z > 0) wr.zoom = z;
        }
        if (row->v.size() >= 18u) {
            has_twoshot = true;
            twoshot = num_float(row->v[17]);
        }
    }

    wr.range = range_for_class(cls) * wr.range_scale;
    wr.long_reach = has_twoshot ? twoshot : wr.range;
    wr.clipsize = clipsize;
    wr.weight_milli = static_cast<int>(weight * 1000.0f + 0.5f);
    if (!cls.empty()) {
        const auto it = zoom_medians.find(std::string(cls));
        if (it != zoom_medians.end()) wr.class_zoom = it->second;
    }

    wr.buffs = build_buffs(wd, name, wtype);
    bool has_none = false;
    for (const auto& att : raw_atts) {
        if (att.empty()) continue;
        if (att == "none") {
            has_none = true;
            continue;
        }
        if (!is_excluded(wd, name, att)) wr.attachments.push_back(att);
    }
    if (has_none || wr.attachments.empty()) wr.attachments.emplace_back("none");
    return wr;
}

inline Catalog build_catalog(const weapondata::Table& wd,
                             const s2::WeaponTypesStore& wtypes,
                             const StaticSeeds& seeds) {
    Catalog cat;
    const auto zoom_medians = compute_zoom_medians(wd, wtypes);

    auto find_row = [&](std::string_view name) -> const weapondata::Row* {
        for (const auto& r : wd.rows) {
            if (r.name == name) return &r;
        }
        return nullptr;
    };

    // 1. All seeded guns (carry clipsize + statstable attachment pool).
    for (const auto& sg : seeds.guns) {
        if (sg.name.empty()) continue;
        const bool dup = std::any_of(cat.weapons.begin(), cat.weapons.end(),
                                     [&](const WeaponRules& w) { return w.name == sg.name; });
        if (dup) continue;
        cat.weapons.push_back(build_weapon_rules(wd, find_row(sg.name), zoom_medians,
                                                 sg.name, wtypes.get(sg.name), sg.clipsize, sg.attachments));
    }

    // 2. Any remaining weapon present in wd.rows (supports zero-seed snapshot/direct queries).
    for (const auto& r : wd.rows) {
        if (r.name.empty()) continue;
        const bool dup = std::any_of(cat.weapons.begin(), cat.weapons.end(),
                                     [&](const WeaponRules& w) { return w.name == r.name; });
        if (dup) continue;
        cat.weapons.push_back(build_weapon_rules(wd, &r, zoom_medians,
                                                 r.name, wtypes.get(r.name), 0, {}));
    }

    cat.streaks = seeds.streaks;
    for (auto& sr : cat.streaks) {
        if (sr.kill_cost <= 0) {
            const int ca = detail::parse_cost_group(sr.assault_group);
            const int cs = detail::parse_cost_group(sr.support_group);
            sr.kill_cost = ca > 0 ? ca : cs;
        }
    }
    cat.compatible = seeds.compatible;
    cat.intent_fragments = default_intent_fragments();
    return cat;
}

inline bool ensure_cached(CachedCatalog& cache,
                          bool wd_ok,
                          const weapondata::Table& wd,
                          const s2::WeaponTypesStore& wtypes,
                          std::uint64_t wtype_gen,
                          const StaticSeeds& seeds,
                          std::uint64_t seed_gen) {
    if (!wd_ok) {
        cache.ready = false;
        return false;
    }
    if (cache.ready && cache.wd_stamp == wd.stamp &&
        cache.seed_gen == seed_gen && cache.wtype_gen == wtype_gen) {
        return true;
    }
    cache.catalog = build_catalog(wd, wtypes, seeds);
    cache.wd_stamp = wd.stamp;
    cache.seed_gen = seed_gen;
    cache.wtype_gen = wtype_gen;
    cache.ready = true;
    return true;
}

}  // namespace botnav::loadout::direct
