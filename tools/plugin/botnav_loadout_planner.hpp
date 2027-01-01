#pragma once

#include "botnav_loadout_math.hpp"

#include <array>
#include <bit>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace botnav::loadout {

enum class Pool { Primary, Secondary, Tactical, Lethal, Perk1, Perk2, Perk3, Perk4, Package, Count };

struct WeaponRules {
    std::string name;
    std::string type;
    float range_scale = 1;
    float range = 0;
    float long_reach = 0;
    float hip = 1;
    float kick = 1;
    int clipsize = 0;
    int weight_milli = 1000;
    int zoom = 0;
    int class_zoom = 0;
    std::vector<std::string> attachments;
    std::vector<std::string> buffs;
};

struct StreakRules {
    std::string name;
    std::string assault_group;
    std::string support_group;
    std::string specialist_group;
    int kill_cost = 0;
};

struct Catalog {
    std::vector<WeaponRules> weapons;
    std::vector<StreakRules> streaks;
    std::vector<std::pair<std::string, std::string>> compatible;
    std::vector<std::pair<std::string, std::string>> intent_fragments;
};

struct Force {
    std::vector<std::string> legal;
    std::optional<std::string> selected;
};

struct PlanContext {
    int seed = 0;
    std::string primary_request;
    std::string primary_exclude;
    std::string primary_pref;
    std::string primary_atts;
    std::string secondary_required;
    std::string secondary_pref;
    std::string secondary_atts;
    std::string tactical;
    std::string lethal;
    std::string tactical_want;
    std::string lethal_want;
    std::string intents;
    std::optional<int> overkill;
    float want_range = 0;
    float want_hip = 0;
    float range_tol = 0;
    float reach_min = 0;
    int mag_floor = 0;
    int mag_weight = 0;
    int zoom_lean = 0;
    bool zoom_want = false;
    bool job_needs = false;
    bool aa_role = false;
    bool carry_weight = false;

    // Archetype & weapon expression loadout styling (strike packages, synergies, offensive launchers).
    // Defaulted OFF (style_enabled = false) so callers without styling stay bit-identical.
    bool style_enabled = false;
    std::string archetype_id;
    int skill_tier = 2;  // 0=Rookie, 1=Casual, 2=Regular, 3=Veteran, 4=Elite, 5=Legend, 6=Unc, 7=Unfair
    std::string mode_id;
    bool is_gremlin = false;

    std::array<std::vector<std::string>, static_cast<std::size_t>(Pool::Count)> pools;
    std::array<Force, 4> forces;

    auto& pool(Pool kind) { return pools[static_cast<std::size_t>(kind)]; }
    const auto& pool(Pool kind) const { return pools[static_cast<std::size_t>(kind)]; }

    // Only Primary, Secondary, Tactical and Lethal take calibration forces.
    auto& force(Pool kind) { return forces.at(static_cast<std::size_t>(kind)); }
    const auto& force(Pool kind) const { return forces.at(static_cast<std::size_t>(kind)); }
};

struct WeaponSetup {
    std::string weapon;
    std::string buff;
    std::array<std::string, 2> attachments;
    std::string camo = "none";
    std::string reticle = "none";

    bool operator==(const WeaponSetup&) const = default;
};

struct FullRecord {
    std::array<WeaponSetup, 2> weapons;
    std::array<std::string, 7> perks;
    std::string deathstreak;
    std::array<std::string, 3> streaks;

    bool operator==(const FullRecord&) const = default;
};

struct PlanResult {
    std::optional<FullRecord> record;
    std::string_view refusal;
};

struct LeanReceipt {
    int active_tie = 0;
    int total = 0;
    int draw = 0;
    std::size_t pick = 0;
};

struct VaryResult {
    FullRecord record;
    std::string_view mode;
};

namespace detail {

constexpr std::string_view no_buff = "specialty_null";
constexpr std::string_view overkill = "specialty_twoprimaries";
constexpr std::string_view specialist = "streaktype_specialist";
constexpr std::string_view support = "streaktype_support";

constexpr std::array slot_names{
    "primary", "secondary", "tactical", "lethal", "perk1", "perk2", "perk3", "perk4", "package",
};

template<class Range, class Value>
bool has(const Range& range, const Value& value) {
    return std::find(range.begin(), range.end(), value) != range.end();
}

inline std::vector<std::string_view> words(std::string_view text) {
    std::vector<std::string_view> result;
    while (!text.empty()) {
        const auto comma = text.find(',');
        const auto word = text.substr(0, comma);
        if (!word.empty() && !has(result, word)) result.push_back(word);
        if (comma == text.npos) break;
        text.remove_prefix(comma + 1);
    }
    return result;
}

inline bool prefers(std::string_view value, std::string_view wanted) {
    if (value.empty()) return false;
    for (const auto fragment : words(wanted)) {
        if (value.find(fragment) != value.npos) return true;
    }
    return false;
}

template<class Value>
struct Offer {
    Value value;
    RankedOffer rank;
};

template<class Value>
void retain(std::optional<Offer<Value>>& best, Offer<Value> candidate) {
    if (offer_better(&candidate.rank, best ? &best->rank : nullptr)) best = std::move(candidate);
}

using ItemOffer = Offer<std::string>;
using SetupOffer = Offer<WeaponSetup>;
struct Streak {
    std::string name;
    std::string group;
};
using StreakOffer = Offer<Streak>;

struct Base {
    WeaponSetup secondary;
    std::string first;
    std::string second;
    std::string third;
    std::array<std::string, 3> streaks;
};

struct Package {
    std::string name;
    Base base;
};

struct SynergyRoll {
    int id = 0;  // 0=none, 1=Thermal+Smoke, 2=Quickdraw+C4, 3=BlastShield+Trophy, 4=Recon+Flash/Stun
    std::string primary_att;
    std::string tactical;
    std::string lethal;
    std::string perk1;
    std::string perk2;
};

inline int wrap_signed(std::uint32_t n) {
    return std::bit_cast<std::int32_t>(n);
}

inline int parse_cost_group(std::string_view group) {
    if (group.size() <= 5 || group.substr(0, 5) != "cost_") return 0;
    int val = 0;
    for (std::size_t i = 5; i < group.size(); ++i) {
        const char ch = group[i];
        if (ch < '0' || ch > '9') return 0;
        val = val * 10 + (ch - '0');
    }
    return val;
}

inline int effective_kill_cost(const StreakRules& streak, std::string_view group) {
    if (streak.kill_cost > 0) return streak.kill_cost;
    return parse_cost_group(group);
}

inline bool mode_is_obj_hold(std::string_view mode_id) {
    return mode_id == "dom" || mode_id == "hq" || mode_id == "grnd" || mode_id == "dz" || mode_id == "dd";
}

inline bool mode_is_sd(std::string_view mode_id) {
    return mode_id == "sd";
}

inline bool mode_is_dropzone(std::string_view mode_id) {
    return mode_id == "grnd" || mode_id == "dz";
}

// Deterministic integer weighted draw mirroring Planner::lean() / kit_lean_pick().
// Sorts indices by key_less(keys[a], keys[b]) so catalog/hash iteration order never affects the pick.
inline std::size_t weighted_pick_index(int seed, std::string_view slot,
                                       const std::vector<std::string>& keys,
                                       const std::vector<int>& weights) {
    if (keys.empty()) return 0;
    if (keys.size() == 1) return 0;
    std::vector<std::size_t> order(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return key_less(keys[a], keys[b]);
    });
    std::uint32_t sum = 0;
    for (const std::size_t idx : order) {
        const int w = weights[idx] > 0 ? weights[idx] : 0;
        sum += static_cast<std::uint32_t>(w);
    }
    const int total = wrap_signed(sum);
    if (total <= 0) return order[0];
    const int u = offer_order(seed, slot, {}).tie;
    const int draw = u % total;
    sum = 0;
    for (const std::size_t idx : order) {
        const int w = weights[idx] > 0 ? weights[idx] : 0;
        sum += static_cast<std::uint32_t>(w);
        if (draw < wrap_signed(sum)) return idx;
    }
    return order[0];
}

// Strike Package weights (Ass / Sup / Spec) across all 20 archetypes.
inline int style_package_weight(std::string_view arch, std::string_view mode_id, std::string_view package) {
    if (mode_is_dropzone(mode_id)) {
        if (package == support) return 45;
        if (package == specialist) return 45;
        return 10;
    }
    int ass = 45, sup = 35, spec = 20;
    if (arch == "sweat" || arch == "quickscoper") {
        ass = 40; sup = 5; spec = 55;
    } else if (arch == "femboy" || arch == "lurker") {
        ass = 70; sup = 5; spec = 25;
    } else if (arch == "rambo" || arch == "rusher" || arch == "demolitionist" || arch == "streamer" ||
               arch == "loudmouth" || arch == "pointman" || arch == "sniper" || arch == "marksman" ||
               arch == "camper" || arch == "gremlin") {
        ass = 80; sup = 15; spec = 5;
    } else if (arch == "teamplayer" || arch == "heavy" || arch == "coward" || arch == "bot") {
        ass = 30; sup = 60; spec = 10;
    } else if (arch == "rifleman" || arch == "rat") {
        ass = 45; sup = 35; spec = 20;
    }
    if (package == support) return sup;
    if (package == specialist) return spec;
    return ass;
}

inline int style_streak_theme_weight(std::string_view arch, std::string_view token) {
    if (arch == "camper" || arch == "rat" || arch == "sniper" || arch == "marksman") {
        if (token == "ims" || token == "airdrop_sentry_minigun" || token == "airdrop_trap" ||
            token == "remote_mg_turret" || token == "sam_turret" || token == "uav" ||
            token == "uav_support" || token == "counter_uav") return 3;
        return 1;
    }
    if (arch == "teamplayer" || arch == "heavy" || arch == "pointman" || arch == "coward" || arch == "bot") {
        if (token == "uav" || token == "uav_support" || token == "counter_uav" || token == "deployable_vest" ||
            token == "sam_turret" || token == "airdrop_sentry_minigun" || token == "emp" ||
            token == "triple_uav" || token == "escort_airdrop" || token == "airdrop_juggernaut_recon" ||
            token == "remote_mg_turret") return 3;
        return 1;
    }
    if (arch == "rusher" || arch == "rambo" || arch == "femboy" || arch == "sweat" ||
        arch == "quickscoper" || arch == "streamer" || arch == "loudmouth" || arch == "lurker") {
        if (token == "uav" || token == "predator_missile" || token == "precision_airstrike" ||
            token == "helicopter" || token == "littlebird_flock" || token == "littlebird_support" ||
            token == "helicopter_flares" || token == "ac130" || token == "uav_support" ||
            token == "counter_uav" || token == "triple_uav" || token == "stealth_airstrike" ||
            token == "emp") return 3;
        return 1;
    }
    if (arch == "demolitionist" || arch == "gremlin") {
        if (token == "predator_missile" || token == "precision_airstrike" || token == "ims" ||
            token == "remote_mortar" || token == "ac130" || token == "airdrop_trap" ||
            token == "stealth_airstrike" || token == "airdrop_remote_tank" || token == "osprey_gunner" ||
            token == "airdrop_assault") return 3;
        return 1;
    }
    if (token == "uav" || token == "predator_missile" || token == "airdrop_assault" ||
        token == "helicopter" || token == "uav_support" || token == "counter_uav" ||
        token == "deployable_vest" || token == "sam_turret" || token == "triple_uav") return 3;
    return 1;
}

inline int style_streak_cost_weight(std::string_view arch, int skill_tier, int cost) {
    if (skill_tier <= 0 || arch == "bot") {
        if (cost <= 5) return 10;
        if (cost <= 7) return 6;
        if (cost <= 10) return 2;
        return 1;
    }
    if (skill_tier == 1) {
        if (cost <= 6) return 8;
        if (cost <= 9) return 5;
        if (cost <= 12) return 2;
        return 1;
    }
    if (skill_tier <= 3) {
        if (cost <= 5) return 6;
        if (cost <= 9) return 7;
        if (cost <= 12) return 4;
        return 2;
    }
    if (cost <= 4) return 5;
    if (cost <= 8) return 7;
    if (cost <= 15) return 7;
    return 4;
}

inline int style_streak_weight(std::string_view arch, bool is_gremlin, int skill_tier,
                               std::string_view token, int cost) {
    if (is_gremlin || arch == "gremlin") {
        if (token == "airdrop_trap" || token == "ims" || token == "remote_mortar" ||
            token == "airdrop_remote_tank" || token == "airdrop_juggernaut" ||
            token == "osprey_gunner" || token == "escort_airdrop") return 4;
        return 2;
    }
    return style_streak_theme_weight(arch, token) * style_streak_cost_weight(arch, skill_tier, cost);
}

inline int style_deathstreak_weight(std::string_view arch, bool is_gremlin, std::string_view item) {
    if (is_gremlin || arch == "demolitionist" || arch == "gremlin" || arch == "rambo" || arch == "loudmouth") {
        if (item == "specialty_grenadepulldeath" || item == "specialty_c4death") return 3;
        return 1;
    }
    if (arch == "camper" || arch == "coward" || arch == "heavy" || arch == "rat" || arch == "bot") {
        if (item == "specialty_finalstand" || item == "specialty_juiced") return 3;
        return 1;
    }
    if (arch == "sweat" || arch == "quickscoper" || arch == "sniper" || arch == "marksman" || arch == "lurker") {
        if (item == "specialty_stopping_power" || item == "specialty_revenge") return 3;
        return 1;
    }
    if (item == "specialty_juiced" || item == "specialty_revenge") return 3;
    return 1;
}

inline int style_tactical_mode_weight(std::string_view mode_id, std::string_view item) {
    if (mode_is_obj_hold(mode_id) && (item == "trophy_mp" || item == "smoke_grenade_mp")) return 3;
    if (mode_is_sd(mode_id) && item == "smoke_grenade_mp") return 3;
    return 1;
}

inline int style_soft_att_weight(std::string_view arch, bool is_gremlin, std::string_view wtype,
                                 std::string_view a0, std::string_view a1) {
    int w = 1;
    if (a0 != "none") w += 1;
    const auto hit = [&](std::string_view list) { return prefers(a0, list) || prefers(a1, list); };
    if (is_gremlin || arch == "gremlin") {
        if ((wtype == "weapon_shotgun" || wtype == "weapon_smg") && hit("acog,thermal,heartbeat,hybrid,hamrhybrid")) w += 6;
        else if (wtype == "weapon_sniper" && hit("acog,silencer,heartbeat")) w += 5;
        else if (hit("thermal,heartbeat,gl,gp25,m320,shotgun")) w += 5;
        return w;
    }
    if (arch == "heavy" && hit("grip,xmags,reflex,eotech")) w += 3;
    else if (arch == "demolitionist" && hit("gl,gp25,m320,xmags")) w += 3;
    else if (arch == "marksman" && hit("acog,hybrid,hamrhybrid,reflex,eotech")) w += 3;
    else if (arch == "sniper" && hit("vzscope,thermal,silencer,xmags")) w += 3;
    else if ((arch == "lurker" || arch == "rat" || arch == "coward") && hit("silencer,heartbeat,xmags")) w += 3;
    else if ((arch == "rusher" || arch == "pointman" || arch == "femboy" || arch == "sweat") &&
             hit("xmags,rof,silencer,reflex,eotech,grip")) w += 3;
    else if ((arch == "rifleman" || arch == "teamplayer") && hit("reflex,eotech,hybrid,hamrhybrid,xmags,silencer")) w += 2;
    return w;
}

inline bool is_offensive_launcher(std::string_view name) {
    return name == "iw5_smaw" || name == "rpg" || name == "m320" || name == "xm25";
}

// Post-AA non-AA archetype offensive launcher roll rates (0..100).
inline int style_offensive_launcher_rate(std::string_view arch) {
    if (arch == "demolitionist") return 75;
    if (arch == "heavy") return 45;
    if (arch == "gremlin") return 35;
    if (arch == "rambo" || arch == "loudmouth") return 30;
    if (arch == "rifleman") return 25;
    if (arch == "teamplayer" || arch == "pointman" || arch == "bot") return 20;
    return 0;
}

class Planner {
public:
    Planner(const Catalog& catalog, const PlanContext& context) : catalog(catalog), ctx(context) {}

    std::optional<std::string> primary(LeanReceipt* receipt = nullptr) const;
    PlanResult make_plan() const;
    bool valid(const FullRecord& record) const;
    VaryResult vary_record(const FullRecord& record, const FullRecord& source) const;

private:
    template<class Value>
    Offer<Value> offer(std::string_view slot, Value value, OfferScore score,
                       std::span<const std::string> tokens) const {
        return {std::move(value), {offer_order(ctx.seed, slot, tokens), score}};
    }

    template<class Value>
    Offer<Value> offer(std::string_view slot, Value value, OfferScore score,
                       std::initializer_list<std::string> tokens) const {
        return offer(slot, std::move(value), score, std::span<const std::string>(tokens));
    }

    const WeaponRules* gun(std::string_view name) const;
    std::vector<std::string_view> intents(const WeaponRules& weapon) const;
    int intent_score(std::string_view item, std::span<const std::string_view> wants) const;
    int primary_fit(const WeaponRules& weapon) const;
    ItemOffer weapon_offer(Pool slot, const WeaponRules& weapon, const WeaponRules* primary) const;
    const ItemOffer& lean(Pool slot, const std::vector<ItemOffer>& offers,
                          const ItemOffer& best, LeanReceipt* receipt = nullptr) const;
    std::optional<std::string> secondary(const WeaponRules& primary, bool two,
                                         bool offensive_launcher = false) const;

    bool attachments_compatible(const std::string& first, const std::string& second) const;
    SynergyRoll roll_synergy_kit(const WeaponRules& weapon) const;
    bool roll_offensive_launcher() const;
    int style_perk_bonus(Pool slot, std::string_view item, const SynergyRoll& syn) const;
    std::optional<WeaponSetup> config(const WeaponRules& weapon, bool secondary, bool ordinary,
                                      int budget, const SynergyRoll* syn = nullptr) const;
    std::optional<ItemOffer> perk(Pool slot, const WeaponRules& weapon, std::string_view exclude = {},
                                  const SynergyRoll* syn = nullptr) const;
    std::optional<ItemOffer> equipment(Pool slot, std::string_view exclude = {},
                                       const SynergyRoll* syn = nullptr) const;
    std::array<int, 3> equipment_score(Pool slot, std::string_view item, const SynergyRoll* syn = nullptr) const;

    std::vector<StreakOffer> ranked_streaks(std::string_view package, const WeaponRules& weapon) const;
    std::optional<std::array<std::string, 3>> weighted_streak_set(std::string_view package) const;
    std::optional<Offer<Base>> package_base(const WeaponRules& primary, const std::string& package,
                                           const std::array<std::optional<WeaponSetup>, 2>& shapes,
                                           const SynergyRoll& syn,
                                           bool offensive_launcher = false) const;
    bool setup_valid(const WeaponSetup& setup, bool ordinary, int budget) const;
    bool slot_valid(Pool slot, const std::string& value) const;
    const Catalog& catalog;
    const PlanContext& ctx;
};

inline const WeaponRules* Planner::gun(std::string_view name) const {
    const auto hit = std::find_if(catalog.weapons.begin(), catalog.weapons.end(),
                                 [name](const WeaponRules& weapon) { return weapon.name == name; });
    return hit == catalog.weapons.end() ? nullptr : &*hit;
}

inline std::vector<std::string_view> Planner::intents(const WeaponRules& weapon) const {
    auto result = words(ctx.intents);
    if (weapon.kick > 1.25f && !has(result, "sustain")) result.push_back("sustain");
    if (weapon.range_scale < 0.8f && !has(result, "close")) result.push_back("close");
    return result;
}

inline int Planner::intent_score(std::string_view item, std::span<const std::string_view> wants) const {
    int result = 0;
    for (const auto intent : wants) {
        const auto fragments = std::find_if(catalog.intent_fragments.begin(), catalog.intent_fragments.end(),
            [intent](const auto& row) { return row.first == intent; });
        if (fragments != catalog.intent_fragments.end() && prefers(item, fragments->second)) ++result;
    }
    return result;
}

inline int Planner::primary_fit(const WeaponRules& weapon) const {
    const float slack = ctx.want_range * ctx.range_tol;
    const bool in_band = ctx.want_range > 0 && weapon.range >= ctx.want_range - slack
                                              && weapon.range <= ctx.want_range + slack;
    if (ctx.job_needs) {
        if (weapon.type == "weapon_riot") return 0;
        int need = in_band;
        if (ctx.reach_min > 0 && weapon.long_reach >= ctx.reach_min) ++need;
        if (ctx.want_hip > 0 && weapon.hip >= ctx.want_hip) ++need;
        if (ctx.mag_weight > 0 && weapon.clipsize >= ctx.mag_floor) need += ctx.mag_weight;
        return need;
    }
    const bool profile = in_band && !(weapon.range_scale > 0.9f && weapon.range_scale < 1.1f)
                                 && (ctx.want_hip <= 0 || weapon.hip >= ctx.want_hip);
    return profile || prefers(weapon.type, ctx.primary_pref);
}

inline ItemOffer Planner::weapon_offer(Pool slot, const WeaponRules& weapon,
                                       const WeaponRules* primary) const {
    OfferScore score{};
    if (slot == Pool::Primary) {
        score[0] = static_cast<int>(weapon.name == ctx.primary_request);
        score[1] = primary_fit(weapon);
    } else {
        score[0] = static_cast<int>(ctx.aa_role && weapon.name == "stinger");
        score[1] = static_cast<int>(prefers(weapon.type, ctx.secondary_pref)
                                  || prefers(weapon.name, ctx.secondary_pref));
        if (primary && weapon.type != "weapon_projectile") score[2] = std::abs(weapon.range - primary->range);
    }
    return offer(slot_names[static_cast<std::size_t>(slot)], weapon.name, score, {weapon.name});
}

inline const ItemOffer& Planner::lean(Pool slot, const std::vector<ItemOffer>& offers,
                                     const ItemOffer& best, LeanReceipt* receipt) const {
    std::vector<const ItemOffer*> group;
    for (const auto& candidate : offers) {
        if (std::equal(candidate.rank.score.begin(), candidate.rank.score.end(), best.rank.score.begin(),
                       [](ScoreCell a, ScoreCell b) { return compare_score(a, b) == 0; })) {
            group.push_back(&candidate);
        }
    }
    if (group.size() < 2) return best;

    std::stable_sort(group.begin(), group.end(), [](const ItemOffer* a, const ItemOffer* b) {
        return key_less(a->rank.order.key, b->rank.order.key);
    });
    std::vector<int> weights;
    std::uint32_t sum = 0;
    for (const auto* candidate : group) {
        const auto& data = *gun(candidate->value);
        std::uint32_t weight = static_cast<std::uint32_t>(data.weight_milli);
        const int zoom = data.zoom > 0 ? data.zoom : data.class_zoom;
        if (slot == Pool::Primary && ctx.zoom_want) {
            int factor = 1000;
            if (ctx.zoom_lean > 0 && zoom > 0) {
                const int ratio = static_cast<int>(50000.0f / static_cast<float>(zoom));
                factor = std::max(1, 1000 + (ctx.zoom_lean * (ratio - 1000)) / 100);
            }
            weight *= static_cast<std::uint32_t>(factor);
        }
        weights.push_back(wrap_signed(weight));
        sum += weight;
    }
    const int total = wrap_signed(sum);
    if (total <= 0) return best;

    const auto slot_name = slot == Pool::Primary ? "lean_primary" : "lean_secondary";
    const int active_tie = offer_order(ctx.seed, slot_name, {}).tie;
    const int draw = active_tie % total;
    sum = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        sum += static_cast<std::uint32_t>(weights[i]);
        if (draw < wrap_signed(sum)) {
            if (receipt) *receipt = {active_tie, total, draw, i};
            return ctx.carry_weight ? *group[i] : best;
        }
    }
    return best;
}

inline std::optional<std::string> Planner::primary(LeanReceipt* receipt) const {
    if (ctx.force(Pool::Primary).selected) return ctx.force(Pool::Primary).selected;
    std::optional<ItemOffer> best;
    std::vector<ItemOffer> offers;
    for (const auto& name : ctx.pool(Pool::Primary)) {
        const auto* data = gun(name);
        if (name == ctx.primary_exclude || !data) continue;
        offers.push_back(weapon_offer(Pool::Primary, *data, nullptr));
        retain(best, offers.back());
    }
    if (!best) return std::nullopt;
    return lean(Pool::Primary, offers, *best, receipt).value;
}

inline std::optional<std::string> Planner::secondary(const WeaponRules& primary, bool two,
                                                     bool offensive_launcher) const {
    if (!two && ctx.force(Pool::Secondary).selected) return ctx.force(Pool::Secondary).selected;
    if (!ctx.secondary_required.empty()) {
        if (two || !has(ctx.pool(Pool::Secondary), ctx.secondary_required)) return std::nullopt;
        return ctx.secondary_required;
    }
    const auto& pool = ctx.pool(two ? Pool::Primary : Pool::Secondary);
    std::optional<ItemOffer> best;
    std::vector<ItemOffer> offers;
    for (const auto& name : pool) {
        const auto* data = gun(name);
        if ((two && name == primary.name) || !data) continue;
        if (!two && offensive_launcher && !is_offensive_launcher(name)) continue;
        offers.push_back(weapon_offer(Pool::Secondary, *data, &primary));
        retain(best, offers.back());
    }
    if (!best) return std::nullopt;
    return lean(Pool::Secondary, offers, *best).value;
}

inline bool Planner::attachments_compatible(const std::string& first, const std::string& second) const {
    if (first == "none" || second == "none") return true;
    if (first == second) return false;
    return has(catalog.compatible, std::pair(first, second));
}

inline SynergyRoll Planner::roll_synergy_kit(const WeaponRules& weapon) const {
    SynergyRoll syn{};
    if (!ctx.style_enabled) return syn;
    const bool tac_free = !ctx.force(Pool::Tactical).selected && ctx.tactical_want.empty();
    const bool leth_free = !ctx.force(Pool::Lethal).selected && ctx.lethal_want.empty();
    const bool has_smoke = tac_free && has(ctx.pool(Pool::Tactical), std::string("smoke_grenade_mp"));
    const bool has_trophy = tac_free && has(ctx.pool(Pool::Tactical), std::string("trophy_mp"));
    const bool has_flash_stun = tac_free && (has(ctx.pool(Pool::Tactical), std::string("flash_grenade_mp")) ||
                                             has(ctx.pool(Pool::Tactical), std::string("concussion_grenade_mp")));
    const bool has_c4 = leth_free && has(ctx.pool(Pool::Lethal), std::string("c4_mp"));
    const bool has_thermal = has(weapon.attachments, std::string("thermal"));
    const bool has_qd = has(ctx.pool(Pool::Perk2), std::string("specialty_quickdraw"));
    const bool has_bs = has(ctx.pool(Pool::Perk2), std::string("_specialty_blastshield"));
    const bool has_recon = has(ctx.pool(Pool::Perk1), std::string("specialty_paint"));

    const int u = offer_order(ctx.seed, "style_synergy", {}).tie % 100;
    const std::string_view arch = ctx.archetype_id;

    if (arch == "lurker" || arch == "marksman") {
        if (u < 30 && has_thermal && has_smoke) {
            syn.id = 1;
            syn.primary_att = "thermal";
            syn.tactical = "smoke_grenade_mp";
        }
    } else if (arch == "demolitionist") {
        if (u < 30 && has_qd && has_c4) {
            syn.id = 2;
            syn.perk2 = "specialty_quickdraw";
            syn.lethal = "c4_mp";
        }
    } else if (arch == "pointman") {
        if (u < 30 && has_bs && has_trophy) {
            syn.id = 3;
            syn.perk2 = "_specialty_blastshield";
            syn.tactical = "trophy_mp";
        }
    } else if (arch == "teamplayer") {
        if (u < 18 && has_bs && has_trophy) {
            syn.id = 3;
            syn.perk2 = "_specialty_blastshield";
            syn.tactical = "trophy_mp";
        } else if (u >= 18 && u < 35 && has_recon && has_flash_stun) {
            syn.id = 4;
            syn.perk1 = "specialty_paint";
            syn.tactical = "flash_grenade_mp,concussion_grenade_mp";
        }
    } else if (arch == "sweat") {
        if (u < 18 && has_qd && has_c4) {
            syn.id = 2;
            syn.perk2 = "specialty_quickdraw";
            syn.lethal = "c4_mp";
        } else if (u >= 18 && u < 35 && has_recon && has_flash_stun) {
            syn.id = 4;
            syn.perk1 = "specialty_paint";
            syn.tactical = "flash_grenade_mp,concussion_grenade_mp";
        }
    } else if (ctx.skill_tier == 6) {
        if (u < 25 && has_bs && has_trophy) {
            syn.id = 3;
            syn.perk2 = "_specialty_blastshield";
            syn.tactical = "trophy_mp";
        }
    }
    return syn;
}

inline bool Planner::roll_offensive_launcher() const {
    if (!ctx.style_enabled) return false;
    if (ctx.aa_role) return false;
    if (ctx.force(Pool::Secondary).selected || !ctx.force(Pool::Secondary).legal.empty()) return false;
    if (!ctx.secondary_required.empty()) return false;
    const int rate = style_offensive_launcher_rate(ctx.archetype_id);
    if (rate <= 0) return false;
    bool has_launcher = false;
    for (const auto& name : ctx.pool(Pool::Secondary)) {
        if (is_offensive_launcher(name) && gun(name) != nullptr) {
            has_launcher = true;
            break;
        }
    }
    if (!has_launcher) return false;
    const int u = offer_order(ctx.seed, "launcher_sec", {}).tie % 100;
    return u < rate;
}

inline int Planner::style_perk_bonus(Pool slot, std::string_view item, const SynergyRoll& syn) const {
    if (!ctx.style_enabled) return 0;
    int bonus = 0;
    if (slot == Pool::Perk1 && !syn.perk1.empty() && item == syn.perk1) bonus += 2;
    if (slot == Pool::Perk2) {
        if (!syn.perk2.empty() && item == syn.perk2) bonus += 2;
        else if (syn.perk2.empty() && mode_is_obj_hold(ctx.mode_id) && item == "_specialty_blastshield") bonus += 1;
    }
    if (slot == Pool::Perk3 && mode_is_sd(ctx.mode_id) &&
        (item == "specialty_quieter" || item == "specialty_detectexplosive")) {
        bonus += 1;
    }
    return bonus;
}

inline std::optional<WeaponSetup> Planner::config(const WeaponRules& weapon, bool secondary,
                                                   bool ordinary, int budget, const SynergyRoll* syn) const {
    const auto wants = intents(weapon);
    const auto& preferred = secondary ? ctx.secondary_atts : ctx.primary_atts;
    const std::string_view syn_att = (!secondary && ctx.style_enabled && syn) ? std::string_view(syn->primary_att) : std::string_view{};
    const auto* slot = secondary ? "secondary_config" : "primary_config";
    const std::array<std::string, 1> null_buff{std::string(no_buff)};
    const std::span<const std::string> buffs = ordinary ? std::span<const std::string>(null_buff)
                                                       : std::span<const std::string>(weapon.buffs);
    std::optional<SetupOffer> best;
    std::vector<SetupOffer> styled_offers;
    const bool use_style_att = ctx.style_enabled && !secondary;
    for (const auto& buff : buffs) {
        const int slots = std::min(budget, buff == "specialty_bling" ? 2 : 1);
        const int intent = intent_score(buff, wants);
        const int need = (weapon.kick > 1.15f && prefers(buff, "marksman,sharp_focus,reducedsway"))
                       + (weapon.range_scale < 0.85f && prefers(buff, "longerrange,moredamage"))
                       + (weapon.hip > 1.25f && prefers(buff, "bling,bulletpenetration"));
        for (const auto& left : weapon.attachments) {
            for (const auto& right : weapon.attachments) {
                if (!attachments_compatible(left, right) || (slots < 1 && left != "none")
                                                          || (slots < 2 && right != "none")) continue;
                std::array<std::string, 2> atts{left, right};
                if (left == "none" || (right != "none" && key_less(right, left)
                                                       && attachments_compatible(right, left))) {
                    std::swap(atts[0], atts[1]);
                }
                const int pref_hit = static_cast<int>(prefers(atts[0], preferred) || prefers(atts[1], preferred));
                const int syn_hit = (!syn_att.empty() && (prefers(atts[0], syn_att) || prefers(atts[1], syn_att))) ? 1 : 0;
                const int want = syn_hit ? (syn_hit * 2 + pref_hit) : pref_hit;
                auto choice = WeaponSetup{weapon.name, buff, atts};
                auto cand = offer(slot, std::move(choice), {want, intent, need, 0},
                                  {weapon.name, buff, atts[0], atts[1]});
                if (use_style_att) {
                    const bool dup = std::any_of(styled_offers.begin(), styled_offers.end(),
                        [&](const SetupOffer& e) { return e.rank.order.key == cand.rank.order.key; });
                    if (!dup) styled_offers.push_back(cand);
                }
                retain(best, std::move(cand));
            }
        }
    }
    if (!best) return std::nullopt;
    if (use_style_att && styled_offers.size() >= 2) {
        std::vector<const SetupOffer*> top;
        std::vector<std::string> keys;
        std::vector<int> weights;
        for (const auto& cand : styled_offers) {
            if (std::equal(cand.rank.score.begin(), cand.rank.score.end(), best->rank.score.begin(),
                           [](ScoreCell a, ScoreCell b) { return compare_score(a, b) == 0; })) {
                top.push_back(&cand);
                keys.push_back(cand.rank.order.key);
                weights.push_back(style_soft_att_weight(ctx.archetype_id, ctx.is_gremlin, weapon.type,
                                                        cand.value.attachments[0], cand.value.attachments[1]));
            }
        }
        if (top.size() >= 2) {
            const std::size_t idx = weighted_pick_index(ctx.seed, "style_primary_config", keys, weights);
            return top[idx]->value;
        }
    }
    return std::optional(std::move(best->value));
}

inline std::optional<ItemOffer> Planner::perk(Pool slot, const WeaponRules& weapon,
                                              std::string_view exclude, const SynergyRoll* syn) const {
    const auto wants = intents(weapon);
    if (ctx.style_enabled && slot == Pool::Perk4) {
        std::vector<ItemOffer> cands;
        std::vector<std::string> keys;
        std::vector<int> weights;
        for (const auto& item : ctx.pool(slot)) {
            if (item == exclude) continue;
            auto cand = offer(slot_names[static_cast<std::size_t>(slot)], item, {0, 0, 0, 0}, {item});
            keys.push_back(cand.rank.order.key);
            weights.push_back(style_deathstreak_weight(ctx.archetype_id, ctx.is_gremlin, item));
            cands.push_back(std::move(cand));
        }
        if (cands.empty()) return std::nullopt;
        if (cands.size() == 1) return std::move(cands[0]);
        const std::size_t idx = weighted_pick_index(ctx.seed, "style_perk4", keys, weights);
        return std::move(cands[idx]);
    }
    std::optional<ItemOffer> best;
    for (const auto& item : ctx.pool(slot)) {
        if (item == exclude) continue;
        int score = slot == Pool::Perk4 || slot == Pool::Package ? 0 : intent_score(item, wants);
        if (ctx.style_enabled && syn && (slot == Pool::Perk1 || slot == Pool::Perk2 || slot == Pool::Perk3)) {
            score += style_perk_bonus(slot, item, *syn);
        }
        retain(best, offer(slot_names[static_cast<std::size_t>(slot)], item, {score, 0, 0, 0}, {item}));
    }
    return best;
}

inline std::array<int, 3> Planner::equipment_score(Pool slot, std::string_view item,
                                                   const SynergyRoll* syn) const {
    if (slot == Pool::Tactical) {
        const std::string_view eff_want = (!ctx.tactical_want.empty() || !ctx.style_enabled || !syn)
            ? std::string_view(ctx.tactical_want)
            : std::string_view(syn->tactical);
        return {static_cast<int>(prefers(item, eff_want)), static_cast<int>(prefers(item, ctx.tactical)), 0};
    }
    const std::string_view eff_want = (!ctx.lethal_want.empty() || !ctx.style_enabled || !syn)
        ? std::string_view(ctx.lethal_want)
        : std::string_view(syn->lethal);
    return {static_cast<int>(prefers(item, eff_want)), static_cast<int>(prefers(item, ctx.lethal)), 0};
}

inline std::optional<ItemOffer> Planner::equipment(Pool slot, std::string_view exclude,
                                                   const SynergyRoll* syn) const {
    std::optional<ItemOffer> best;
    std::vector<ItemOffer> all;
    const bool use_mode_tac = ctx.style_enabled && slot == Pool::Tactical &&
                              (mode_is_obj_hold(ctx.mode_id) || mode_is_sd(ctx.mode_id));
    for (const auto& item : ctx.pool(slot)) {
        if (item == exclude) continue;
        const auto [want, taste, mode_b] = equipment_score(slot, item, syn);
        auto cand = offer(slot_names[static_cast<std::size_t>(slot)], item, {want, taste, mode_b, 0}, {item});
        if (use_mode_tac) all.push_back(cand);
        retain(best, std::move(cand));
    }
    if (!best) return std::nullopt;
    if (use_mode_tac && all.size() >= 2) {
        std::vector<const ItemOffer*> top;
        std::vector<std::string> keys;
        std::vector<int> weights;
        for (const auto& cand : all) {
            if (std::equal(cand.rank.score.begin(), cand.rank.score.end(), best->rank.score.begin(),
                           [](ScoreCell a, ScoreCell b) { return compare_score(a, b) == 0; })) {
                top.push_back(&cand);
                keys.push_back(cand.rank.order.key);
                weights.push_back(style_tactical_mode_weight(ctx.mode_id, cand.value));
            }
        }
        if (top.size() >= 2) {
            return *top[weighted_pick_index(ctx.seed, "style_tactical", keys, weights)];
        }
    }
    return best;
}

inline const std::string& streak_group(std::string_view package, const StreakRules& streak) {
    if (package == specialist) return streak.specialist_group;
    if (package == support) return streak.support_group;
    return streak.assault_group;
}

inline std::vector<StreakOffer> Planner::ranked_streaks(std::string_view package,
                                                       const WeaponRules& weapon) const {
    std::vector<StreakOffer> representatives;
    const auto wants = intents(weapon);
    for (const auto& streak : catalog.streaks) {
        const auto& group = streak_group(package, streak);
        if (group.empty()) continue;
        const int benefit = package == specialist ? intent_score(group, wants) : 0;
        auto candidate = offer("streak", Streak{streak.name, group}, {benefit, 0, 0, 0},
                               {std::string(package), streak.name});
        const auto same = std::find_if(representatives.begin(), representatives.end(),
            [&group](const StreakOffer& item) { return item.value.group == group; });
        if (same == representatives.end()) representatives.push_back(std::move(candidate));
        else if (offer_better(&candidate.rank, &same->rank)) *same = std::move(candidate);
    }
    std::stable_sort(representatives.begin(), representatives.end(), [](const auto& a, const auto& b) {
        return offer_better(&a.rank, &b.rank);
    });
    return representatives;
}

inline std::optional<std::array<std::string, 3>> first_streaks(
    const std::vector<StreakOffer>& ranked, bool specialist_package,
    const std::array<std::string_view, 3>& equipped) {
    std::array<std::string, 3> result;
    std::size_t slot = 0;
    for (const auto& candidate : ranked) {
        if (specialist_package && has(equipped, candidate.value.group)) continue;
        result[slot++] = candidate.value.name;
        if (slot == result.size()) return result;
    }
    return std::nullopt;
}

inline std::optional<std::array<std::string, 3>> Planner::weighted_streak_set(std::string_view package) const {
    struct Entry {
        std::string name;
        std::string group;
        int weight = 1;
    };
    std::vector<Entry> pool;
    for (const auto& streak : catalog.streaks) {
        const auto& group = streak_group(package, streak);
        if (group.empty()) continue;
        const int cost = effective_kill_cost(streak, group);
        const int w = style_streak_weight(ctx.archetype_id, ctx.is_gremlin, ctx.skill_tier, streak.name, cost);
        pool.push_back({streak.name, group, w});
    }
    static constexpr std::array<std::string_view, 3> kSlots{"style_streak_0", "style_streak_1", "style_streak_2"};
    std::array<std::string, 3> chosen;
    std::array<std::string, 3> used_groups;
    for (std::size_t pick_i = 0; pick_i < 3; ++pick_i) {
        std::vector<std::size_t> cands;
        std::vector<std::string> keys;
        std::vector<int> weights;
        for (std::size_t i = 0; i < pool.size(); ++i) {
            bool conflict = false;
            for (std::size_t j = 0; j < pick_i; ++j) {
                if (used_groups[j] == pool[i].group) { conflict = true; break; }
            }
            if (conflict) continue;
            cands.push_back(i);
            keys.push_back(pool[i].name);
            weights.push_back(pool[i].weight);
        }
        if (cands.empty()) return std::nullopt;
        const std::size_t picked = weighted_pick_index(ctx.seed, kSlots[pick_i], keys, weights);
        const auto& win = pool[cands[picked]];
        chosen[pick_i] = win.name;
        used_groups[pick_i] = win.group;
    }
    return chosen;
}

inline std::optional<Offer<Base>> Planner::package_base(const WeaponRules& primary,
                                                        const std::string& package,
                                                        const std::array<std::optional<WeaponSetup>, 2>& shapes,
                                                        const SynergyRoll& syn,
                                                        bool offensive_launcher) const {
    const auto first = perk(Pool::Perk1, primary, {}, &syn);
    const auto third = perk(Pool::Perk3, primary, {}, &syn);
    if (!first || !third) return std::nullopt;

    const bool specialist_package = package == specialist;
    const std::array first_winner{first->value};
    const std::array third_winner{third->value};
    const std::span<const std::string> firsts = specialist_package ? std::span<const std::string>(ctx.pool(Pool::Perk1))
                                                                  : std::span<const std::string>(first_winner);
    const std::span<const std::string> thirds = specialist_package ? std::span<const std::string>(ctx.pool(Pool::Perk3))
                                                                  : std::span<const std::string>(third_winner);
    const bool use_weighted_streaks = ctx.style_enabled && !specialist_package && !mode_is_dropzone(ctx.mode_id);
    std::vector<StreakOffer> ranked;
    std::optional<std::array<std::string, 3>> weighted_set;
    if (use_weighted_streaks) {
        weighted_set = weighted_streak_set(package);
        if (!weighted_set) return std::nullopt;
    } else {
        ranked = ranked_streaks(package, primary);
    }
    const auto wants = intents(primary);
    std::optional<Offer<Base>> best;
    for (const auto& second : ctx.pool(Pool::Perk2)) {
        const bool two = second == overkill;
        if (two && offensive_launcher) continue;
        const auto& setup = shapes[two ? 1 : 0];
        if (!setup) continue;
        const auto& sidearm = *gun(setup->weapon);
        const int preference = prefers(sidearm.type, ctx.secondary_pref) || prefers(sidearm.name, ctx.secondary_pref)
                               || (!two && offensive_launcher && is_offensive_launcher(sidearm.name));
        const int aa = ctx.aa_role && sidearm.name == "stinger";
        const int affinity = ctx.overkill ? (two ? *ctx.overkill : 100 - *ctx.overkill) : 0;
        ScoreCell coverage = 0;
        if (sidearm.type != "weapon_projectile") coverage = std::abs(sidearm.range - primary.range);
        for (const auto& one : firsts) {
            for (const auto& three : thirds) {
                const auto streaks = use_weighted_streaks
                    ? weighted_set
                    : first_streaks(ranked, specialist_package, {one, second, three});
                if (!streaks) continue;
                int benefit = preference + aa + intent_score(one, wants)
                              + intent_score(second, wants) + intent_score(three, wants);
                if (ctx.style_enabled) {
                    benefit += style_perk_bonus(Pool::Perk1, one, syn)
                             + style_perk_bonus(Pool::Perk2, second, syn)
                             + style_perk_bonus(Pool::Perk3, three, syn);
                }
                Base base{*setup, one, second, three, *streaks};
                const std::array tokens{primary.name, one, second, three, setup->weapon, setup->buff,
                    setup->attachments[0], setup->attachments[1], (*streaks)[0], (*streaks)[1], (*streaks)[2]};
                retain(best, offer("base_shape", std::move(base), {benefit, affinity, coverage, 0}, tokens));
            }
        }
    }
    return best;
}

inline bool Planner::setup_valid(const WeaponSetup& setup, bool ordinary, int budget) const {
    const auto* weapon = gun(setup.weapon);
    if (!weapon) return false;
    if (ordinary ? setup.buff != no_buff : !has(weapon->buffs, setup.buff)) return false;
    const int slots = std::min(budget, setup.buff == "specialty_bling" ? 2 : 1);
    const auto& [a, b] = setup.attachments;
    if (!has(weapon->attachments, a) || !has(weapon->attachments, b)) return false;
    if ((slots < 1 && a != "none") || (slots < 2 && b != "none")) return false;
    return attachments_compatible(a, b);
}

inline bool Planner::slot_valid(Pool slot, const std::string& value) const {
    const auto& force = ctx.force(slot).legal;
    if (!force.empty()) return has(force, value);
    if (slot == Pool::Secondary && !ctx.secondary_required.empty() && value != ctx.secondary_required) return false;
    return has(ctx.pool(slot), value);
}

inline bool Planner::valid(const FullRecord& record) const {
    const auto& primary = record.weapons[0];
    const auto& sidearm = record.weapons[1];
    const auto& perks = record.perks;
    if (!slot_valid(Pool::Primary, primary.weapon)) return false;
    if (!ctx.primary_request.empty() && primary.weapon != ctx.primary_request
                                     && ctx.force(Pool::Primary).legal.empty()) return false;
    if (!has(ctx.pool(Pool::Perk1), perks[1]) || !has(ctx.pool(Pool::Perk2), perks[2])
          || !has(ctx.pool(Pool::Perk3), perks[3]) || !has(ctx.pool(Pool::Package), perks[5])) return false;

    const bool two = perks[2] == overkill;
    if (two) {
        if (!ctx.force(Pool::Primary).legal.empty() || !ctx.force(Pool::Secondary).legal.empty()
            || primary.weapon == sidearm.weapon || !has(ctx.pool(Pool::Primary), sidearm.weapon)) return false;
    } else if (!slot_valid(Pool::Secondary, sidearm.weapon)) {
        return false;
    }

    if (!setup_valid(primary, false, 2) || !setup_valid(sidearm, !two, two ? 2 : 1)
        || !slot_valid(Pool::Lethal, perks[0]) || !slot_valid(Pool::Tactical, perks[6])
        || !has(ctx.pool(Pool::Perk4), record.deathstreak)) return false;

    const std::array<std::string_view, 3> equipped{perks[1], perks[2], perks[3]};
    std::vector<std::string_view> groups;
    for (const auto& token : record.streaks) {
        const auto found = std::find_if(catalog.streaks.begin(), catalog.streaks.end(),
                                       [&token](const StreakRules& streak) { return streak.name == token; });
        if (found == catalog.streaks.end()) return false;
        const auto& group = streak_group(perks[5], *found);
        if (group.empty() || has(groups, group) || (perks[5] == specialist && has(equipped, group))) return false;
        groups.push_back(group);
    }
    return true;
}

inline PlanResult Planner::make_plan() const {
    const auto name = primary();
    if (!name) return {{}, "primary"};
    const auto* weapon = gun(*name);
    if (!weapon) return {{}, "primary_config"};
    // Pre-lock Synergy & Offensive Launcher Rolls: run right after primary() and BEFORE config()/equipment()/shapes/package_base().
    const SynergyRoll syn = roll_synergy_kit(*weapon);
    const bool offensive_launcher = roll_offensive_launcher();
    auto setup = config(*weapon, false, false, 2, &syn);
    auto tactical = ctx.force(Pool::Tactical).selected;
    if (!tactical) {
        const auto picked = equipment(Pool::Tactical, {}, &syn);
        if (picked) tactical = picked->value;
    }
    auto lethal = ctx.force(Pool::Lethal).selected;
    if (!lethal) {
        const auto picked = equipment(Pool::Lethal, {}, &syn);
        if (picked) lethal = picked->value;
    }
    auto deathstreak = perk(Pool::Perk4, *weapon, {}, &syn);
    if (!setup) return {{}, "primary_config"};
    if (!tactical) return {{}, "tactical"};
    if (!lethal) return {{}, "lethal"};
    if (!deathstreak) return {{}, "perk4"};

    std::array<std::optional<WeaponSetup>, 2> shapes;
    for (std::size_t slot = 0; slot < shapes.size(); ++slot) {
        const bool two = slot == 1;
        if (two && (!ctx.force(Pool::Primary).legal.empty() || !ctx.force(Pool::Secondary).legal.empty()
                    || !ctx.secondary_required.empty() || offensive_launcher)) continue;
        const auto second = secondary(*weapon, two, offensive_launcher);
        if (second) {
            const auto* sidearm = gun(*second);
            if (sidearm) shapes[slot] = config(*sidearm, true, !two, two ? 2 : 1, &syn);
        }
    }

    std::optional<Offer<Package>> best;
    std::vector<Offer<Package>> feasible_packages;
    for (const auto& package : ctx.pool(Pool::Package)) {
        const auto base = package_base(*weapon, package, shapes, syn, offensive_launcher);
        if (base) {
            auto cand = offer("package", Package{package, base->value}, {}, {package});
            if (ctx.style_enabled) feasible_packages.push_back(cand);
            retain(best, std::move(cand));
        }
    }
    if (!best) return {{}, "base_package_set"};

    if (ctx.style_enabled && feasible_packages.size() >= 2) {
        std::vector<std::string> keys;
        std::vector<int> weights;
        for (const auto& p : feasible_packages) {
            keys.push_back(p.rank.order.key);
            weights.push_back(style_package_weight(ctx.archetype_id, ctx.mode_id, p.value.name));
        }
        const std::size_t idx = weighted_pick_index(ctx.seed, "style_package", keys, weights);
        best = std::move(feasible_packages[idx]);
    }

    auto& [package, base] = best->value;
    FullRecord record{
        {std::move(*setup), std::move(base.secondary)},
        {std::move(*lethal), std::move(base.first), std::move(base.second), std::move(base.third),
         {}, std::move(package), std::move(*tactical)},
        std::move(deathstreak->value), std::move(base.streaks),
    };
    if (!valid(record)) return {{}, "record_validation"};
    return {std::move(record), {}};
}

inline VaryResult Planner::vary_record(const FullRecord& record, const FullRecord& source) const {
    const auto& a = record.weapons[1];
    const auto& b = source.weapons[1];
    if (a.weapon != b.weapon || a.buff != b.buff || a.attachments != b.attachments
        || record.deathstreak != source.deathstreak || record.streaks != source.streaks) return {record, "plan"};
    constexpr std::array authored_perk_slots{0, 1, 2, 3, 5, 6};
    for (const auto i : authored_perk_slots) {
        if (record.perks[i] != source.perks[i]) return {record, "plan"};
    }
    const auto* weapon = gun(record.weapons[0].weapon);
    if (!weapon) return {record, "none"};

    const SynergyRoll syn = ctx.style_enabled ? roll_synergy_kit(*weapon) : SynergyRoll{};
    const SynergyRoll* syn_ptr = ctx.style_enabled ? &syn : nullptr;

    constexpr std::array candidates{std::pair(Pool::Perk1, 1), std::pair(Pool::Perk3, 3),
                                    std::pair(Pool::Tactical, 6), std::pair(Pool::Lethal, 0)};
    const auto wants = intents(*weapon);
    std::optional<std::array<int, 4>> best_gap;
    VaryResult best{record, "none"};
    for (const auto [kind, slot] : candidates) {
        const auto& have = record.perks[slot];
        std::optional<ItemOffer> alternative;
        std::array<int, 4> own{};
        if (kind == Pool::Perk1 || kind == Pool::Perk3) {
            alternative = perk(kind, *weapon, have, syn_ptr);
            own[0] = intent_score(have, wants);
            if (ctx.style_enabled) own[0] += style_perk_bonus(kind, have, syn);
        } else {
            if (!ctx.force(kind).legal.empty()) continue;
            alternative = equipment(kind, have, syn_ptr);
            const auto [explicit_want, affinity, mode_b] = equipment_score(kind, have, syn_ptr);
            own[0] = explicit_want;
            own[1] = affinity;
            own[2] = mode_b;
        }
        if (!alternative) continue;
        auto trial = record;
        trial.perks[slot] = alternative->value;
        if (!valid(trial)) continue;
        for (std::size_t i = 0; i < own.size(); ++i) own[i] -= std::get<int>(alternative->rank.score[i]);
        if (!best_gap || own < *best_gap) {
            best_gap = own;
            best = {std::move(trial), slot_names[static_cast<std::size_t>(kind)]};
        }
    }
    return best;
}

} // namespace detail

inline std::optional<std::string> snapshot_primary(const Catalog& catalog, const PlanContext& context,
                                                   LeanReceipt* receipt = nullptr) {
    if (receipt) *receipt = {};
    return detail::Planner(catalog, context).primary(receipt);
}

inline PlanResult plan(const Catalog& catalog, const PlanContext& context) {
    return detail::Planner(catalog, context).make_plan();
}

inline bool valid_record(const Catalog& catalog, const PlanContext& context, const FullRecord& record) {
    return detail::Planner(catalog, context).valid(record);
}

inline VaryResult vary(const Catalog& catalog, const PlanContext& context, const FullRecord& record,
                       const FullRecord& source) {
    return detail::Planner(catalog, context).vary_record(record, source);
}

} // namespace botnav::loadout
