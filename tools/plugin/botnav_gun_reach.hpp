#pragma once
// botnav_gun_reach.hpp -- Data-driven Held-Gun Window Reach module.
//
// Pure engine-free C++20 header (zero Windows or IW5 engine headers; compiles /W4 /WX):
//   - Computes gun_window_range (in game units) from:
//       1) Weapon Lab's _bot_weapondata.gsc table (via botnav_offload_weapondata.hpp:
//          attachment-aware TTK across 0/500/1000/1500/2500 u + aimed horizontal bounce
//          and recoil per shot).
//       2) Live engine weapon optics & recoil (mirroring weapoptics::LiveOpticOut from
//          botnav_weap_optics.hpp: zoom FOV, overlay reticle, can_ads, ADS kick, fire rate,
//          weap_type, weap_class).
//       3) Clean fallback to weap_class + live zoom + live ADS recoil for unlisted custom guns.
//   - ZERO hardcoded weapon names: any Weapon Lab mod (including a slug shotgun) updates
//     bot window reach automatically when _bot_weapondata.gsc changes.
//   - Tiny 64-slot O(1) cache keyed by weapon + attachments + live optic state so runtime
//     eligibility is a single float comparison: target_dist <= gun_window_range.

#include "botnav_offload_weapondata.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace botnav::gunreach {

// Canonical Weapon Lab TTK distances (codlab/games/iw5/botcal.py::KILL_DISTANCES)
constexpr std::array<float, 5> kKillDistsU = {0.0f, 500.0f, 1000.0f, 1500.0f, 2500.0f};
constexpr float kUnreachableTtkSec = 10.0f;  // botcal writes 15.0 when a gun cannot kill at distance d
constexpr float kMinWindowRangeU = 300.0f;
constexpr float kMaxWindowRangeU = 3200.0f;

// IW5 weapType_t / weapClass_t values (verified in botnav_weap_optics.hpp)
constexpr std::int32_t kWeapTypeBullet = 1;
constexpr std::int32_t kWeapClassRifle = 0;
constexpr std::int32_t kWeapClassSniper = 1;
constexpr std::int32_t kWeapClassMg = 2;
constexpr std::int32_t kWeapClassSmg = 3;
constexpr std::int32_t kWeapClassSpread = 4;
constexpr std::int32_t kWeapClassPistol = 5;
constexpr std::int32_t kWeapClassItem = 6;
constexpr std::int32_t kWeapClassRocketLauncher = 7;
constexpr std::int32_t kWeapClassThrowingKnife = 9;
constexpr std::int32_t kWeapClassNonPlayer = 10;
constexpr std::int32_t kWeapClassRiotShield = 11;

// Pure POD subset of weapoptics::LiveOpticOut (zero SEH / engine pointer dependency).
struct LiveOpticInput {
    bool         valid = false;             // true when live engine optics/recoil were resolved
    bool         can_ads = true;            // false for hipfire-only / Akimbo weapons
    bool         is_silenced = false;       // true when live attachment walk detected a silencer
    std::uint8_t overlay_reticle = 0u;      // != 0 for full-screen Sniper / Thermal black-mask scopes
    float        raw_ads_fov_deg = 0.0f;    // IW5 4:3 ADS FOV deg (0 if unavailable or !can_ads)
    float        ads_pitch_min = 0.0f;
    float        ads_pitch_max = 0.0f;
    float        ads_yaw_min = 0.0f;
    float        ads_yaw_max = 0.0f;
    float        ads_center_speed = 1500.0f;
    std::int32_t fire_time_ms = 0;          // 0 if unavailable
    std::int32_t weap_type = 0;             // 0=unknown, 1=bullet, 2=grenade, 3=projectile
    std::int32_t weap_class = 0;            // IW5 weapClass_t
};

// Zero-overhead adapter from weapoptics::LiveOpticOut (or any structurally matching type).
template <class OpticT>
inline LiveOpticInput live_from_optic(const OpticT& opt) noexcept {
    LiveOpticInput out{};
    out.valid = (opt.weap_type != 0 || opt.raw_ads_fov_deg > 0.0f || !opt.can_ads || opt.ads_overlay_reticle != 0u);
    out.can_ads = opt.can_ads;
    out.is_silenced = opt.is_silenced;
    out.overlay_reticle = opt.ads_overlay_reticle;
    out.raw_ads_fov_deg = opt.raw_ads_fov_deg;
    out.ads_pitch_min = opt.ads_pitch_min;
    out.ads_pitch_max = opt.ads_pitch_max;
    out.ads_yaw_min = opt.ads_yaw_min;
    out.ads_yaw_max = opt.ads_yaw_max;
    out.ads_center_speed = opt.ads_center_speed;
    out.fire_time_ms = opt.fire_time_ms;
    out.weap_type = opt.weap_type;
    out.weap_class = opt.weap_class;
    return out;
}

struct ReachBreakdown {
    float window_range_u = 0.0f;   // Final gun_window_range in game units (0 = non-bullet/ineligible)
    float lethal_reach_u = 0.0f;   // TTK / damage-dropoff cap
    float control_reach_u = 0.0f;  // Recoil / horizontal bounce / optics cap
    float effective_fov_deg = 65.0f;
    bool  used_weapondata = false; // true when Weapon Lab row/times/kick contributed
    bool  used_fallback = false;   // true when unlisted custom weapon fallback was used
};

namespace detail {

inline float clampf(float v, float lo, float hi) noexcept {
    if (!(v >= lo)) return lo;
    if (v > hi) return hi;
    return v;
}

inline bool is_non_window_weapon(const LiveOpticInput& live) noexcept {
#ifdef GUN_REACH_MUTANT_NONBULLET_ALLOWED
    (void)live;
    return false;
#else
    if (!live.valid) return false;
    if (live.weap_type != 0 && live.weap_type != kWeapTypeBullet) return true;
    switch (live.weap_class) {
        case kWeapClassItem:
        case kWeapClassRocketLauncher:
        case kWeapClassThrowingKnife:
        case kWeapClassNonPlayer:
        case kWeapClassRiotShield:
            return true;
        default:
            return false;
    }
#endif
}

inline float default_fov_for_class(std::int32_t weap_class) noexcept {
    switch (weap_class) {
        case kWeapClassSniper: return 15.0f;
        case kWeapClassRifle:  return 50.0f;
        case kWeapClassMg:     return 55.0f;
        case kWeapClassSmg:    return 55.0f;
        case kWeapClassSpread: return 55.0f;
        case kWeapClassPistol: return 65.0f;
        default:               return 55.0f;
    }
}

inline float fallback_lethal_reach_for_class(std::int32_t weap_class) noexcept {
    switch (weap_class) {
        case kWeapClassSniper: return 3000.0f;
        case kWeapClassMg:     return 1850.0f;
        case kWeapClassRifle:  return 1550.0f;
        case kWeapClassSmg:    return 950.0f;
        case kWeapClassPistol: return 650.0f;
        case kWeapClassSpread: return 420.0f;
        default:               return 1000.0f;
    }
}

inline const botnav::weapondata::Row* find_base_row(const botnav::weapondata::Table* table,
                                                    std::string_view raw_name,
                                                    bool* out_akimbo_token) noexcept {
    if (out_akimbo_token) *out_akimbo_token = false;
    if (raw_name.empty()) return nullptr;
#ifdef BOTNAV_GAME_T4
    if (!table) return nullptr;
    return botnav::weapondata::find_row(*table, std::string(raw_name));
#else
    // Extract first two '_' tokens ("iw5", "<gun>") without allocating a vector of strings.
    std::string_view t0{}, t1{};
    std::size_t pos = 0u;
    int tok_idx = 0;
    while (pos < raw_name.size()) {
        while (pos < raw_name.size() && raw_name[pos] == '_') ++pos;
        if (pos >= raw_name.size()) break;
        const std::size_t start = pos;
        while (pos < raw_name.size() && raw_name[pos] != '_') ++pos;
        const std::string_view tok = raw_name.substr(start, pos - start);
        if (tok_idx == 0) t0 = tok;
        else if (tok_idx == 1) t1 = tok;
        else if (out_akimbo_token && tok == "akimbo") *out_akimbo_token = true;
        ++tok_idx;
    }

    if (!table || t0 != "iw5" || t1.empty()) return nullptr;
    for (const auto& r : table->rows) {
        if (r.name.size() == 4u + t1.size() &&
            r.name.compare(0u, 4u, "iw5_") == 0 &&
            r.name.compare(4u, t1.size(), t1.data(), t1.size()) == 0) {
            return &r;
        }
    }
    return nullptr;
#endif
}

inline std::uint64_t fnv1a_bytes(const void* data, std::size_t len,
                                 std::uint64_t h = 14695981039346656037ull) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0u; i < len; ++i) {
        h ^= static_cast<std::uint64_t>(p[i]);
        h *= 1099511628211ull;
    }
    return h;
}

inline std::uint64_t pack_optic_key(const LiveOpticInput& live) noexcept {
    if (!live.valid) return 0ull;
    const auto q10 = [](float v) noexcept -> std::int32_t {
        if (!std::isfinite(v)) return 0;
        return static_cast<std::int32_t>(std::lround(clampf(v, -10000.0f, 10000.0f) * 10.0f));
    };
    std::int32_t fields[10] = {
        1,
        (live.can_ads ? 1 : 0) |
            (static_cast<std::int32_t>(live.overlay_reticle != 0u) << 1) |
            (live.is_silenced ? 4 : 0),
        q10(live.raw_ads_fov_deg),
        q10(live.ads_pitch_min),
        q10(live.ads_pitch_max),
        q10(live.ads_yaw_min),
        q10(live.ads_yaw_max),
        q10(live.ads_center_speed),
        live.fire_time_ms,
        (live.weap_type & 0xFFFF) | ((live.weap_class & 0xFFFF) << 16),
    };
    return fnv1a_bytes(fields, sizeof(fields));
}

}  // namespace detail

// Compute held-gun window reach in game units from Weapon Lab table + live engine optics/recoil.
inline ReachBreakdown evaluate_window_reach(const botnav::weapondata::Table* table,
                                            std::string_view raw_weapon_name,
                                            const LiveOpticInput& live) noexcept {
    ReachBreakdown out{};
    if (raw_weapon_name.empty() && !live.valid) return out;
    if (detail::is_non_window_weapon(live)) return out;

    bool akimbo_token = false;
    const botnav::weapondata::Row* row = detail::find_base_row(table, raw_weapon_name, &akimbo_token);

    std::string raw_str(raw_weapon_name);
#if !defined(BOTNAV_GAME_T4) && !defined(GUN_REACH_MUTANT_IGNORE_LIVE_SILENCED)
    if (live.valid && live.is_silenced && !raw_str.empty() && raw_str.find("silencer") == std::string::npos) {
        raw_str += "_silencer";
    }
#endif
    const std::vector<botnav::weapondata::Num>* times_v =
        (table && !raw_str.empty()) ? botnav::weapondata::times(*table, raw_str) : nullptr;
    const std::vector<botnav::weapondata::Num>* kick_v =
        (table && !raw_str.empty()) ? botnav::weapondata::kick(*table, raw_str) : nullptr;

#ifdef GUN_REACH_MUTANT_IGNORE_WEAP_TIMES
    times_v = nullptr;
#endif

    const bool has_row = (row != nullptr && row->v.size() >= 16u);
    const bool has_times = (times_v != nullptr && times_v->size() >= 11u);
    const bool has_kick_table = (kick_v != nullptr && kick_v->size() >= 15u);
    out.used_weapondata = has_row || has_times || has_kick_table;
    out.used_fallback = !out.used_weapondata;

#ifdef GUN_REACH_MUTANT_UNLISTED_ZERO
    if (!out.used_weapondata) return out;
#endif

    const float row_as1 = has_row ? row->v[9].f : 0.0f;
    const float row_as2 = has_row ? row->v[10].f : 0.0f;
    const float row_ayaw = has_row ? row->v[11].f : 0.0f;
    const float row_hyaw = has_row ? row->v[14].f : 0.25f;
    const float row_zoom = (row != nullptr && row->v.size() >= 17u) ? row->v[16].f : 0.0f;
    const float row_twoshot = (row != nullptr && row->v.size() >= 18u) ? row->v[17].f : 0.0f;

#ifdef GUN_REACH_MUTANT_IGNORE_AKIMBO_NO_ADS
    (void)akimbo_token;
    const bool can_ads = true;
#else
    const bool can_ads = (live.valid ? live.can_ads : true) && !akimbo_token;
#endif

    // Effective ADS FOV: live engine optics override base Weapon Lab zoom when resolved.
    float fov = 65.0f;
    if (!can_ads) {
        fov = 65.0f;
#ifndef GUN_REACH_MUTANT_IGNORE_LIVE_OPTICS
    } else if (live.valid && live.raw_ads_fov_deg > 1.0f && live.raw_ads_fov_deg < 120.0f) {
        fov = live.raw_ads_fov_deg;
#endif
    } else if (has_row && row_zoom > 1.0f && row_zoom < 120.0f) {
        fov = row_zoom;
    } else if (live.valid) {
        fov = detail::default_fov_for_class(live.weap_class);
    } else {
        fov = 55.0f;
    }
    out.effective_fov_deg = fov;

#ifdef GUN_REACH_MUTANT_IGNORE_LIVE_OPTICS
    const bool live_overlay = false;
#else
    const bool live_overlay = live.valid && (live.overlay_reticle != 0u);
#endif
    const bool is_scoped_sniper =
        live_overlay || (can_ads && fov <= 25.0f) || (live.valid && live.weap_class == kWeapClassSniper);
    const float zoom_factor = detail::clampf(65.0f / std::max(10.0f, fov), 1.0f, 4.3f);

    // 1. Lethality reach & mid-range TTK efficiency from attachment-aware Weapon Lab times (0..2500 u)
    float lethal_reach = 0.0f;
    float ttk_eff_mult = 1.0f;
    if (has_times) {
        std::array<float, 5> ttks{};
        for (std::size_t i = 0u; i < 5u; ++i) ttks[i] = (*times_v)[6u + i].f;
        const float t0 = std::max(0.15f, ttks[0]);
        const float ttk_cap = std::min(1.25f, std::max(0.85f, t0 * 1.95f + 0.14f));

        for (std::size_t i = 0u; i < 4u; ++i) {
            const float d_a = kKillDistsU[i];
            const float d_b = kKillDistsU[i + 1u];
            const float t_a = ttks[i];
            const float t_b = ttks[i + 1u];
            if (t_a >= kUnreachableTtkSec || t_a > ttk_cap) {
                if (i == 0u) lethal_reach = 250.0f;
                break;
            }
            if (t_b >= kUnreachableTtkSec) {
                // Hard range cutoff between d_a and d_b (e.g. pellet trace ends).
                const float ratio = t_a / t0;
                if (ratio <= 1.15f) {
                    lethal_reach = d_a * 0.96f;
                } else {
                    const float frac = detail::clampf(0.84f - 0.14f * (ratio - 1.5f), 0.72f, 0.88f);
                    lethal_reach = d_a * frac;
                }
                break;
            }
            if (t_b <= ttk_cap) {
                lethal_reach = d_b;
            } else {
                const float frac = detail::clampf((ttk_cap - t_a) / std::max(1e-4f, t_b - t_a), 0.0f, 1.0f);
                lethal_reach = d_a + frac * (d_b - d_a);
                break;
            }
        }

        if (lethal_reach >= 2500.0f) {
            if (is_scoped_sniper) lethal_reach = kMaxWindowRangeU;
            else if (has_row && row_twoshot >= 1800.0f) lethal_reach = 2600.0f;
            else lethal_reach = 2400.0f;
        }

#ifndef GUN_REACH_MUTANT_SILENCER_NO_EFFECT
        if (ttks[3] < kUnreachableTtkSec) {
            const float t_mid = 0.40f * ttks[2] + 0.40f * ttks[3] + 0.20f * std::min(ttks[4], 1.50f);
            ttk_eff_mult = detail::clampf(1.06f - 0.42f * std::max(0.0f, t_mid - 0.45f), 0.68f, 1.06f);
        }
#endif
    } else {
        lethal_reach = live.valid ? detail::fallback_lethal_reach_for_class(live.weap_class) : 1000.0f;
#ifdef BOTNAV_GAME_T4
        // WaW botcal.dat stores per-weapon cal_range in row->v[0] and two_shot_range in row->v[17]
        // (without IW5's dry-gun times[] table): honor both directly so silencers, bipods, sawoff,
        // bolt-action rifles (two_shot_range=4000), and Weapon Lab mods scale reach automatically.
        if (has_row && row_twoshot > 0.0f) {
            if (row_twoshot >= 1800.0f) {
                lethal_reach = is_scoped_sniper ? kMaxWindowRangeU : std::max(lethal_reach, 2600.0f);
            } else {
                lethal_reach = std::max(lethal_reach, detail::clampf(row_twoshot * 1.8f, kMinWindowRangeU, 2400.0f));
            }
        }
        bool row_has_range_scale = false;
        if (has_row && row->v[0].f > 0.0f && std::isfinite(row->v[0].f)) {
            const float cal_r = detail::clampf(row->v[0].f, 0.25f, 2.5f);
            lethal_reach *= cal_r;
            row_has_range_scale = (cal_r < 0.95f);
        }
#ifndef GUN_REACH_MUTANT_IGNORE_LIVE_SILENCED
        if (live.valid && live.is_silenced && !row_has_range_scale) lethal_reach *= 0.90f;
#endif
#else
#ifndef GUN_REACH_MUTANT_IGNORE_LIVE_SILENCED
        if (live.valid && live.is_silenced) lethal_reach *= 0.90f;
#endif
#endif
    }

    // 2. Control / horizontal bounce reach (recoil + fire rate + optics + ADS availability)
    float control_reach = 0.0f;
    if (!can_ads) {
        // Hipfire-only (e.g. Akimbo): hipfire horizontal scatter caps window reach ~420-560 u
        control_reach = detail::clampf(560.0f - 240.0f * std::max(0.0f, row_hyaw), 420.0f, 560.0f);
    } else if (is_scoped_sniper) {
        control_reach = detail::clampf(1400.0f + 450.0f * zoom_factor, 1800.0f, kMaxWindowRangeU);
    } else {
        // Prefer attachment-aware Weapon Lab kick row; fall back to live engine ADS recoil when unlisted.
        const bool has_kick = has_kick_table || live.valid;
        const float ads_pmin = has_kick_table ? (*kick_v)[7].f : live.ads_pitch_min;
        const float ads_pmax = has_kick_table ? (*kick_v)[8].f : live.ads_pitch_max;
        const float ads_ymin = has_kick_table ? (*kick_v)[9].f : live.ads_yaw_min;
        const float ads_ymax = has_kick_table ? (*kick_v)[10].f : live.ads_yaw_max;
        const float raw_cs = has_kick_table ? (*kick_v)[11].f : live.ads_center_speed;
        const float raw_ft = has_kick_table
            ? (*kick_v)[14].f
            : (live.fire_time_ms > 0 ? static_cast<float>(live.fire_time_ms) * 0.001f : 0.085f);

        const float yaw_span = std::max(std::fabs(ads_ymin), std::fabs(ads_ymax));
        const float pitch_span = std::max(std::fabs(ads_pmin), std::fabs(ads_pmax));
        const float cs = std::max(250.0f, (raw_cs > 10.0f) ? raw_cs : 1500.0f);
        const float ft = detail::clampf((raw_ft > 0.01f) ? raw_ft : 0.085f, 0.04f, 1.0f);

        const float cadence_scale = std::sqrt(0.085f / ft);
        const float kick_yaw = has_kick ? ((yaw_span / cs) * 2.3f * cadence_scale) : 0.075f;
        const float slow_fire_relief = (ft > 0.11f) ? detail::clampf(0.085f / ft, 0.45f, 1.15f) : 1.0f;

        float err = 0.0f;
#ifdef GUN_REACH_MUTANT_IGNORE_HORIZ_BOUNCE
        (void)row_as1;
        (void)row_as2;
        (void)row_ayaw;
        (void)pitch_span;
        (void)kick_yaw;
        (void)slow_fire_relief;
        err = 0.05f;
#else
        if (has_row) {
            const float ayaw_cad = (ft < 0.082f) ? std::pow(0.082f / ft, 0.65f) : slow_fire_relief;
            const float ayaw_eff = row_ayaw * ayaw_cad;
            const float horiz_err = 0.68f * ayaw_eff + 0.32f * kick_yaw;
            const float vert_err = 0.07f * row_as2 * slow_fire_relief;
            const float iron_kick_err = (fov >= 62.0f && row_as1 > 0.5f) ? (0.055f * row_as1) : 0.0f;
            err = horiz_err + vert_err + iron_kick_err;
        } else {
            err = kick_yaw + 0.12f * (pitch_span / cs) * slow_fire_relief;
        }
#endif

        const float zoom_mult = (fov >= 62.0f)
            ? 0.74f
            : detail::clampf(std::pow(55.0f / std::max(15.0f, fov), 0.90f), 0.78f, 1.85f);

        const float base_ctrl = 1920.0f / (1.0f + 7.5f * err + 18.0f * err * err);
        control_reach = detail::clampf(base_ctrl * zoom_mult * ttk_eff_mult, 360.0f, 2400.0f);
#ifdef BOTNAV_GAME_T4
        // WaW iron-sight bolt-action rifles (kar98k/mosin/springfield/type99: row_twoshot >= 1800,
        // non-scoped 50 deg FOV) fully re-center ViewKick between bolt cycles, so optical precision
        // rather than sustained full-auto spray governs their window reach.
        if (has_row && row_twoshot >= 1800.0f && ft >= 0.25f) {
            const float bolt_iron_floor = detail::clampf(1350.0f * zoom_mult, 1200.0f, 1850.0f);
            control_reach = std::max(control_reach, bolt_iron_floor);
        }
#endif

        // Heavy flat-TTK long-barrel sustained-fire weapons (LMGs: steady 3-shot profile to 2500 u,
        // moderate cadence >= 0.068 s, high centerSpeed >= 1500) hold long lanes even when full-auto kick is high.
        if (has_times) {
            const float t0 = (*times_v)[6].f;
            const float t1000 = (*times_v)[8].f;
            const float t2500 = (*times_v)[10].f;
            if (t0 >= 0.52f && t2500 <= 0.70f && t2500 <= t0 * 1.25f &&
                std::fabs(t2500 - t1000) <= 0.02f && ft >= 0.068f && cs >= 1500.0f && fov <= 58.0f) {
                const float lmg_floor = 1350.0f * zoom_mult * detail::clampf(cs / 1700.0f, 0.90f, 1.20f);
                control_reach = std::max(control_reach, lmg_floor);
            }
        }
    }

    out.lethal_reach_u = lethal_reach;
    out.control_reach_u = control_reach;
    out.window_range_u = detail::clampf(std::min(lethal_reach, control_reach), kMinWindowRangeU, kMaxWindowRangeU);
    return out;
}

inline float compute_window_range(const botnav::weapondata::Table* table,
                                  std::string_view raw_weapon_name,
                                  const LiveOpticInput& live) noexcept {
    return evaluate_window_reach(table, raw_weapon_name, live).window_range_u;
}

inline bool can_reach_window(float target_dist_u, float gun_window_range_u) noexcept {
    return gun_window_range_u > 0.0f && target_dist_u <= gun_window_range_u;
}

// Tiny 64-slot O(1) cache keyed by (table_epoch, raw weapon+attachments name, live optic state).
// Zero heap allocations; runtime lookup is <= 4 fixed-slot hash probes + a single float comparison.
class GunReachCache {
public:
    static constexpr std::size_t kCapacity = 64u;
    static constexpr std::size_t kMaxNameLen = 63u;
    static constexpr std::size_t kProbeLen = 4u;

    void clear() noexcept {
        for (auto& s : slots_) s = Slot{};
        hits_ = 0u;
        misses_ = 0u;
        evictions_ = 0u;
    }

    // Call whenever Weapon Lab reloads _bot_weapondata.gsc so modded weapon stats take effect immediately.
    void invalidate(std::uint32_t new_table_epoch) noexcept {
#ifdef GUN_REACH_MUTANT_CACHE_NO_EPOCH_INVALIDATE
        (void)new_table_epoch;
        return;
#else
        table_epoch_ = new_table_epoch;
        for (auto& s : slots_) s.used = false;
#endif
    }

    std::uint32_t table_epoch() const noexcept { return table_epoch_; }
    std::uint64_t hits() const noexcept { return hits_; }
    std::uint64_t misses() const noexcept { return misses_; }
    std::uint64_t evictions() const noexcept { return evictions_; }

    float range_for(const botnav::weapondata::Table* table,
                    std::string_view raw_weapon_name,
                    const LiveOpticInput& live) noexcept {
        const std::uint64_t optic_key = detail::pack_optic_key(live);
        const std::size_t nlen = std::min(raw_weapon_name.size(), kMaxNameLen);
#ifdef GUN_REACH_MUTANT_CACHE_STALE_ON_SWAP
        const std::uint64_t h = 1u;
#else
        std::uint64_t h = detail::fnv1a_bytes(raw_weapon_name.data(), nlen);
        h = detail::fnv1a_bytes(&optic_key, sizeof(optic_key), h);
        h = detail::fnv1a_bytes(&table_epoch_, sizeof(table_epoch_), h);
#endif
        const std::size_t base = static_cast<std::size_t>(h & (kCapacity - 1u));
        std::size_t empty_idx = kCapacity;

        for (std::size_t p = 0u; p < kProbeLen; ++p) {
            const std::size_t idx = (base + p) & (kCapacity - 1u);
            const Slot& s = slots_[idx];
            if (!s.used) {
                if (empty_idx == kCapacity) empty_idx = idx;
                continue;
            }
#ifdef GUN_REACH_MUTANT_CACHE_STALE_ON_SWAP
            ++hits_;
            return s.range_u;
#else
            if (s.hash == h && s.table_epoch == table_epoch_ && s.optic_key == optic_key &&
                s.name_len == static_cast<std::uint8_t>(nlen) &&
                (nlen == 0u || std::memcmp(s.name, raw_weapon_name.data(), nlen) == 0)) {
                ++hits_;
                return s.range_u;
            }
#endif
        }

        ++misses_;
        const float rng = compute_window_range(table, raw_weapon_name, live);
        const std::size_t dst = (empty_idx < kCapacity) ? empty_idx : base;
        if (slots_[dst].used) ++evictions_;
        Slot& w = slots_[dst];
        w.used = true;
        w.hash = h;
        w.optic_key = optic_key;
        w.table_epoch = table_epoch_;
        w.name_len = static_cast<std::uint8_t>(nlen);
        if (nlen > 0u) std::memcpy(w.name, raw_weapon_name.data(), nlen);
        w.name[nlen] = '\0';
        w.range_u = rng;
        return rng;
    }

    bool can_reach(const botnav::weapondata::Table* table,
                   std::string_view raw_weapon_name,
                   const LiveOpticInput& live,
                   float target_dist_u) noexcept {
        return can_reach_window(target_dist_u, range_for(table, raw_weapon_name, live));
    }

    // Direct weapoptics::LiveOpticOut helper: uses full_weap_name (with decoded IW5 attachments) + is_silenced!
    template <class OpticT>
    float range_for_optic(const botnav::weapondata::Table* table, const OpticT& opt) noexcept {
        const char* nm = (opt.full_weap_name[0] != '\0') ? opt.full_weap_name : opt.weap_name;
        return range_for(table, nm ? std::string_view(nm) : std::string_view{}, live_from_optic(opt));
    }

private:
    struct Slot {
        bool          used = false;
        std::uint8_t  name_len = 0u;
        std::uint32_t table_epoch = 0u;
        std::uint64_t hash = 0u;
        std::uint64_t optic_key = 0u;
        float         range_u = 0.0f;
        char          name[kMaxNameLen + 1u] = {};
    };

    std::array<Slot, kCapacity> slots_{};
    std::uint32_t table_epoch_ = 1u;
    std::uint64_t hits_ = 0u;
    std::uint64_t misses_ = 0u;
    std::uint64_t evictions_ = 0u;
};

}  // namespace botnav::gunreach
