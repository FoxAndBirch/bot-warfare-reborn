#pragma once
#include "hal/game_traits.hpp"
// Bot Warfare — Tactical Positioning Pure C++20 Logic.
//
// Pure C++20 engine-free header (zero Windows or IW5 engine headers) providing:
//   - Covered travel paths (bots_tact_covpath): cached per-zone belief exposure E_vis[ctx][Z]
//     (expected_enemies >= 0.22 * threat_vis_frac(z,a), +0.35 fresh admitted sighting <=5 s,
//     lazy per-bot FFA, zero hidden coords), single-pass admissible cov_extra_s(area)
//     (0.55 Flank/Slice, 0.20 Press, 0.0 urgent/fight, scaled by cross_s(area)), and
//     2.0 s-throttled mid-walk >= 0.45 replan trigger.
//   - Low-cover execution (bots_tact_lowcover): .btc1 low-cover spot selector feeding
//     botfire::Search (cover_mask_8 & shoot_mask_8, conservative vehicle hood/trunk <= 44 u),
//     Phase::kHidden crouch/peek execution, FightLegs at_spot=true lock, and rising
//     view_height >= 53.0f fire gate.
//   - Off-angle stalking (bots_tact_offangle): off-angle stalking selector & hold controller
//     (rear/side expected_enemies < 0.15, 2.5-5.0 s hold cap, pre_ads_want=true, suppress
//     bots_look_side, SPOT_TALL_GRASS crouch while waiting, 20 s killcam/damage angle-burn
//     cooldown, wired to botnav_skill_sheet.hpp Habits/Game sense & Unc Ready-vs-Surprised).
//
// All pillars default OFF (0) and read ONLY fair BeliefEngine inputs (zero hidden enemy coords).

#include "botnav_archetype_style.hpp"
#include "botnav_belief.hpp"
#include "botnav_btc1.hpp"
#include "botnav_fire_spot.hpp"
#include "botnav_skill_sheet.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace bottact {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr int kMaxContexts = botnav::hal::GameTraits::kMaxClients;   // 0..1 team modes, 0..17 lazy FFA contexts
constexpr int kMaxZones = 256;
constexpr int kMaxAngleBurnsPerBot = 8;

// Covered travel paths
constexpr float kCovBeliefMin = 0.22f;
constexpr float kFreshSightBoost = 0.35f;
constexpr std::int32_t kFreshSightMaxAgeMs = 5000;
constexpr double kCovCapFlankSlice = 0.55;
constexpr double kCovCapPress = 0.20;
constexpr std::int32_t kMidWalkReplanThrottleMs = 2000;
constexpr float kMidWalkReplanJump = 0.45f;
constexpr int kMidWalkLookaheadZones = 3;

// Smart outdoor cover-path routing in TDM (keep open outdoor ground penalty-free
// until an enemy actually appears on an overlook watching that zone).
constexpr float kOutdoorSkyThreshold = 0.50f;
constexpr float kOverlookEnemyBeliefMin = 0.35f;
constexpr float kOverlookDzMinU = 48.0f;
constexpr float kOverlookMinThreatVis = 0.15f;

// Low-cover execution
constexpr float kConservativeVehicleTopDzMax = 44.0f;  // hood/trunk only (Seatown sedans)
constexpr float kMinFireViewHeightU = 53.0f;           // rising kHidden->kUp clearance gate
constexpr std::int32_t kDefaultHoldCrouchWindowMs = 250;

// Off-angle stalking
constexpr float kMaxRearSideExpectedEnemies = 0.15f;
constexpr float kOffAngleMinWatchBelief = 0.12f;
constexpr std::int32_t kOffAngleHoldMinMs = 2500;
constexpr std::int32_t kOffAngleHoldMaxMs = 5000;
constexpr std::int32_t kOffAngleHoldStyleMinMs = 1200;
constexpr std::int32_t kOffAngleHoldStyleMaxMs = 10000;
constexpr float kOffAngleDynamicHotBelief = 0.22f;
constexpr float kOffAngleDynamicHotDrainRate = 0.55f;
constexpr std::int32_t kAngleBurnCooldownMs = 20000;
constexpr float kAngleBurnRadiusU = 72.0f;
constexpr std::int32_t kOffAngleMaxWalkMs = 6000;
constexpr float kOffAngleArrivalRadiusU = 36.0f;

// Shared dynamic off-angle & FFA rear-smear helpers (legacy !dynamic_drain is 100% untouched).
inline float offangle_min_watch_belief(bool dynamic_drain) noexcept {
    return dynamic_drain ? 0.08f : kOffAngleMinWatchBelief;
}
inline std::int32_t offangle_max_walk_ms(bool dynamic_drain) noexcept {
    return dynamic_drain ? 9000 : kOffAngleMaxWalkMs;
}
inline bool offangle_rear_threat_blocks(
    bool dynamic_drain, bool is_ffa, float rear_e, float watch_e, bool active_hold) noexcept {
    if (!dynamic_drain) {
        return rear_e >= kMaxRearSideExpectedEnemies;
    }
    const float ffa_scale = is_ffa ? 1.40f : 1.0f;
    const float base_thr = 0.24f * ffa_scale;
    if (!active_hold) {
        return rear_e >= base_thr;
    }
    const float hard_thr = 0.35f * ffa_scale;
    return (rear_e >= hard_thr) || (rear_e >= base_thr && rear_e >= watch_e * 0.85f);
}

// Elevated Window & Ledge Vantages (.btc1 v2 sill standoff clearance)
constexpr float kVantageArrivalMinU = 12.0f;
#ifdef TACT_MUTANT_VANTAGE_RADIUS_STAYS_16U
constexpr float kVantageArrivalMaxU = 16.0f;
constexpr float kVantageArrivalRadiusU = 16.0f;
#else
constexpr float kVantageArrivalMaxU = 32.0f;
constexpr float kVantageArrivalRadiusU = 32.0f;  // clears ~27.4 u sill collision standoff
#endif
constexpr std::int32_t kVantageTransitTimeoutMs = 20000;
constexpr int kVantageDuckHpThreshold = 55;
constexpr std::int32_t kVantageDuckHoldMinMs = 1200;
constexpr std::int32_t kVantageDuckHoldMaxMs = 1800;
constexpr std::int32_t kVantageDuckHoldDefaultMs = 1500;
constexpr std::int32_t kVantageRepeekCooldownMs = 1200;
constexpr std::int32_t kVantageDamageDuckRotateMs = 450;
constexpr float kVantageBreakableGlassBlockU = 40.0f;

// Independent OFF-by-default kill switches (default 0 / false).
struct TacticalSwitches {
    bool lowcover = false;   // bots_tact_lowcover
    bool covpath = false;    // bots_tact_covpath
    bool corners = false;    // bots_tact_corners
    bool offangle = false;   // bots_tact_offangle
    bool vantages = false;   // bots_tact_vantages
};

// Personality lean clamped strictly inside difficulty-redesign.md's half-step bound.
inline int apply_personality_lean(int base_0_100, int lean_delta, int half_step_bound) noexcept {
    if (half_step_bound < 0) half_step_bound = 0;
    const int d = std::clamp(lean_delta, -half_step_bound, half_step_bound);
    return std::clamp(base_0_100 + d, 0, 100);
}

inline float clamp01(float v) noexcept {
    if (!(v > 0.0f)) return 0.0f;
    if (v >= 1.0f) return 1.0f;
    return v;
}

// =============================================================================
// Covered Travel Paths: Cached Per-Zone Belief Exposure E_vis[ctx][Z]
//                     + Single-Pass Admissible cov_extra_s + 2.0 s Replan
// =============================================================================

// Fair-only sighting summary read strictly from BeliefEngine (NEVER live hidden coords).
struct AdmittedSightingZone {
    bool ok = false;
    std::int32_t seen_ms = -100000;
    std::uint8_t zone_id = 0u;
};

class ExposureCache {
public:
    void clear() noexcept {
        for (int c = 0; c < kMaxContexts; ++c) {
            stamp_ms_[c] = -100000;
            valid_[c] = false;
            evis_[c].fill(0.0f);
        }
        zone_count_ = 0;
        recomputes_ = 0u;
    }

    int zone_count() const noexcept { return zone_count_; }
    std::uint64_t recompute_count() const noexcept { return recomputes_; }
    bool context_valid(int ctx) const noexcept {
        return ctx >= 0 && ctx < kMaxContexts && valid_[ctx];
    }
    std::int32_t context_stamp_ms(int ctx) const noexcept {
        return (ctx >= 0 && ctx < kMaxContexts) ? stamp_ms_[ctx] : -100000;
    }

    float exposure(int ctx, int zone_id) const noexcept {
        if (ctx < 0 || ctx >= kMaxContexts || !valid_[ctx]) return 0.0f;
        if (zone_id < 0 || zone_id >= zone_count_) return 0.0f;
        return evis_[ctx][static_cast<std::size_t>(zone_id)];
    }

    // Recompute E_vis[ctx][0..zone_count-1] from fair BeliefEngine expectations + admitted sightings.
    // Delegates directly to botnav::belief::compute_exposure_grid (single source of truth).
    template <class ExpectedFn, class VisFracFn>
    void compute_context(
        int ctx,
        int zone_count,
        std::int32_t belief_step_ms,
        std::int32_t now_ms,
        ExpectedFn&& expected_fn,
        VisFracFn&& vis_frac_fn,
        const AdmittedSightingZone* sightings,
        int sighting_count,
        int living_enemies = botnav::belief::kExposureRefEnemies) noexcept {
        if (ctx < 0 || ctx >= kMaxContexts) return;
        const int Z = std::clamp(zone_count, 0, static_cast<int>(botnav::belief::kMaxZones));
        zone_count_ = Z;
        auto& dst = evis_[ctx];

        // Collect fresh admitted sightings (<= 5 s old, never future-dated).
        std::array<std::uint8_t, kMaxBots> fresh_z{};
        int n_fresh = 0;
        if (sightings && sighting_count > 0) {
            for (int i = 0; i < sighting_count && n_fresh < kMaxBots; ++i) {
                const auto& s = sightings[i];
                if (!s.ok || static_cast<int>(s.zone_id) >= Z) continue;
                const std::int32_t age = now_ms - s.seen_ms;
#ifndef TACT_MUTANT_STALE_SIGHT_BOOSTS
                if (age < 0 || age > kFreshSightMaxAgeMs) continue;
#else
                if (age < 0) continue;
#endif
                fresh_z[static_cast<std::size_t>(n_fresh++)] = s.zone_id;
            }
        }

#ifdef TACT_MUTANT_NO_BELIEF_FLOOR
        const float floor_ov = 0.0f;
#else
        const float floor_ov = -1.0f;
#endif
        botnav::belief::compute_exposure_grid(
            Z,
            living_enemies,
            [&](std::uint8_t z) noexcept { return expected_fn(ctx, z); },
            [&](std::uint8_t ez, std::uint8_t az) noexcept {
#ifdef TACT_MUTANT_SWAPPED_VIS_ORIENT
                return vis_frac_fn(az, ez);
#else
                return vis_frac_fn(ez, az);
#endif
            },
            fresh_z.data(),
            n_fresh,
            dst.data(),
            floor_ov);

        stamp_ms_[ctx] = belief_step_ms;
        valid_[ctx] = true;
        ++recomputes_;
    }

    // Team mode 4 Hz end-of-step refresh (updates ctx 0 & ctx 1 eagerly; FFA stays lazy).
    template <class ExpectedFn, class VisFracFn, class SightingsFn>
    void on_belief_step(
        bool covpath_enabled,
        bool is_ffa,
        int zone_count,
        std::int32_t belief_step_ms,
        std::int32_t now_ms,
        ExpectedFn&& expected_fn,
        VisFracFn&& vis_frac_fn,
        SightingsFn&& sightings_fn) noexcept {
        if (!covpath_enabled) return;
        if (is_ffa) {
            // Lazy in 18-context FFA: only compute when a bot actually queries its context.
            zone_count_ = std::clamp(zone_count, 0, kMaxZones);
            return;
        }
        std::array<AdmittedSightingZone, kMaxBots> buf{};
        for (int ctx = 0; ctx < 2; ++ctx) {
            const int n = sightings_fn(ctx, buf.data(), kMaxBots);
            compute_context(ctx, zone_count, belief_step_ms, now_ms, expected_fn, vis_frac_fn, buf.data(), n);
        }
    }

    // Lazy on-demand context lookup (for 18-context FFA or cache miss).
    template <class ExpectedFn, class VisFracFn, class SightingsFn>
    void ensure_context(
        bool covpath_enabled,
        int ctx,
        int zone_count,
        std::int32_t belief_step_ms,
        std::int32_t now_ms,
        ExpectedFn&& expected_fn,
        VisFracFn&& vis_frac_fn,
        SightingsFn&& sightings_fn) noexcept {
        if (!covpath_enabled || ctx < 0 || ctx >= kMaxContexts) return;
        if (valid_[ctx] && stamp_ms_[ctx] == belief_step_ms) return;
        std::array<AdmittedSightingZone, kMaxBots> buf{};
        const int n = sightings_fn(ctx, buf.data(), kMaxBots);
        compute_context(ctx, zone_count, belief_step_ms, now_ms, expected_fn, vis_frac_fn, buf.data(), n);
    }

private:
    std::array<std::array<float, kMaxZones>, kMaxContexts> evis_{};
    std::array<std::int32_t, kMaxContexts> stamp_ms_{};
    std::array<bool, kMaxContexts> valid_{};
    int zone_count_ = 0;
    std::uint64_t recomputes_ = 0u;
};

// Route role matching botroute::Role (botnav_route_split.hpp:90).
enum class CovRole : std::uint8_t {
    kNone = 0,
    kPress = 1,
    kFlank = 2,
    kSlice = 3,
    kAnticipate = 4,
};

inline double cov_role_weight(CovRole role) noexcept {
    switch (role) {
        case CovRole::kPress: return 0.20;
        case CovRole::kSlice: return 0.90;
        case CovRole::kAnticipate: return 1.05;
        case CovRole::kFlank: return 1.35;
        case CovRole::kNone: break;
    }
    return 1.00;
}

inline double cov_role_cap(CovRole role, bool urgent_or_fight) noexcept {
#ifndef TACT_MUTANT_URGENT_DETOURS
    if (urgent_or_fight) return 0.0;
#else
    (void)urgent_or_fight;
#endif
    if (role == CovRole::kPress) return kCovCapPress;
    return kCovCapFlankSlice;
}

// Single-pass admissible A* extra cost for entering a polygon area.
// Scales strictly by cross_s(area) (never flat per-polygon entry) and composes
// additively with botroute::area_extra_s().
inline double cov_extra_s(
    bool covpath_enabled,
    CovRole role,
    bool urgent_or_fight,
    int tact_covpath_0_100,
    float e_vis_zone,
    double cross_s_area) noexcept {
#ifndef TACT_MUTANT_OFF_CHARGES_COVPATH
    if (!covpath_enabled) return 0.0;
#else
    (void)covpath_enabled;
#endif
    if (!(cross_s_area > 0.0) || !std::isfinite(cross_s_area)) return 0.0;
    const double cap = cov_role_cap(role, urgent_or_fight);
    if (!(cap > 0.0)) return 0.0;
    const double sk = static_cast<double>(std::clamp(tact_covpath_0_100, 0, 100)) * 0.01;
    const double ev = static_cast<double>(clamp01(e_vis_zone));
    const double mult = std::min(cap, cov_role_weight(role) * sk * ev);
#ifdef TACT_MUTANT_FLAT_PER_AREA_COST
    // Broken copy: charges a flat constant per polygon regardless of polygon traversal time!
    return mult * 1.0;
#else
    return mult * cross_s_area;
#endif
}

inline double total_route_area_extra_s(
    double route_split_extra_s,
    bool covpath_enabled,
    CovRole role,
    bool urgent_or_fight,
    int tact_covpath_0_100,
    float e_vis_zone,
    double cross_s_area) noexcept {
    const double base = (route_split_extra_s > 0.0 && std::isfinite(route_split_extra_s)) ? route_split_extra_s : 0.0;
    return base + cov_extra_s(covpath_enabled, role, urgent_or_fight, tact_covpath_0_100, e_vis_zone, cross_s_area);
}

// Open outdoor ground classifier (unroofed zone with >= 50% open sky).
inline bool is_open_outdoor_zone(float sky_exposure, std::uint8_t zone_flags) noexcept {
    return ((zone_flags & botnav::btz::kZoneFlagHasRoof) == 0u) && (sky_exposure >= kOutdoorSkyThreshold);
}

// Effective cover-path exposure for TDM smart outdoor routing.
// In non-TDM modes (tdm_smart_outdoor=false), returns raw_evis bit-identically.
// In TDM (tdm_smart_outdoor=true), returns 0.0f on open outdoor ground until an enemy actually appears on an overlook.
inline float effective_cov_evis(
    float raw_evis,
    bool tdm_smart_outdoor,
    bool zone_exposed_by_overlook) noexcept {
#ifdef TACT_MUTANT_TDM_OUTDOOR_ALWAYS_PENALIZED
    (void)tdm_smart_outdoor;
    (void)zone_exposed_by_overlook;
    return raw_evis;
#else
    if (!tdm_smart_outdoor) return raw_evis;
    return zone_exposed_by_overlook ? raw_evis : 0.0f;
#endif
}

// Fill per-zone exposure enable mask for TDM smart outdoor routing (0 = open outdoor ground
// penalty-free; 1 = roofed/indoor zone OR open outdoor ground watched by an enemy on an overlook).
// Uses ONLY fair BeliefEngine inputs (admitted sightings <= 5 s & honest expected_enemies >= 0.35).
inline bool fill_tdm_outdoor_overlook_mask(
    const botnav::btz::BtzGraph& g,
    const botnav::belief::BeliefEngine& bel,
    int ctx,
    std::int32_t now_ms,
    std::uint8_t* out_mask,
    std::uint32_t zone_count) noexcept {
    if (!out_mask || !g.loaded() || !bel.loaded() || ctx < 0) return false;
    const std::uint32_t Z = std::min(zone_count, std::min(g.zone_count(), static_cast<std::uint32_t>(kMaxZones)));
    if (Z == 0u) return false;

    // Collect zones that currently have a fresh admitted enemy sighting (<= 5 s) or strong enemy belief (>= 0.35).
    std::array<std::uint8_t, kMaxZones> active_enemy_z{};
    std::uint32_t active_n = 0u;
    std::array<std::uint8_t, kMaxZones> has_fresh_sight{};
    for (int e = 0; e < botnav::belief::kMaxEnts; ++e) {
        const auto sq = bel.last_sighting(ctx, e);
        if (!sq.ok || sq.zone_id >= Z) continue;
        const std::int32_t age = now_ms - sq.seen_ms;
        if (age >= 0 && age <= kFreshSightMaxAgeMs) {
            has_fresh_sight[sq.zone_id] = 1u;
        }
    }
    for (std::uint32_t ez = 0u; ez < Z; ++ez) {
        if (has_fresh_sight[ez] != 0u ||
            bel.expected_enemies(ctx, static_cast<std::uint8_t>(ez)) >= kOverlookEnemyBeliefMin) {
            active_enemy_z[active_n++] = static_cast<std::uint8_t>(ez);
        }
    }

    const bool use_v = bel.vantages_active();
    const botbtc1::Btc1Store* btc1 = use_v ? bel.btc1() : nullptr;

    for (std::uint32_t a = 0u; a < Z; ++a) {
        const auto az = static_cast<std::uint8_t>(a);
        const auto* azd = g.zone(az);
        if (!azd || !is_open_outdoor_zone(azd->sky_exposure, azd->flags)) {
#ifdef TACT_MUTANT_REV35_INDOOR_MASK_STAYS_1
            out_mask[a] = 1u;
#else
            out_mask[a] = 0u;  // Enclosed indoor rooms are NEVER penalized more heavily than open ground
#endif
            continue;
        }
        std::uint8_t watched_by_overlook = 0u;
#ifndef TACT_MUTANT_TDM_IGNORES_OVERLOOK_ENEMY
        for (std::uint32_t i = 0u; i < active_n; ++i) {
            const std::uint8_t ez = active_enemy_z[i];
            if (ez == az) continue;
            const auto* ezd = g.zone(ez);
            if (!ezd) continue;
            bool is_overlook_watch = false;
            if (btc1 && btc1->max_window_vis(static_cast<std::uint16_t>(ez), static_cast<std::uint16_t>(az)) > 0.0f) {
                is_overlook_watch = true;
            } else {
                const bool elevated_overlook =
                    ((ezd->flags & (botnav::btz::kZoneFlagHasOverlook | botnav::btz::kZoneFlagElevatedDeck)) != 0u) ||
                    (ezd->center[2] > azd->center[2] + kOverlookDzMinU);
                if (elevated_overlook && g.threat_vis_frac(ez, az) >= kOverlookMinThreatVis) {
                    is_overlook_watch = true;
                }
            }
            if (is_overlook_watch) {
                watched_by_overlook = 1u;
                break;
            }
        }
#else
        (void)btc1;
        (void)active_n;
        (void)active_enemy_z;
#endif
        out_mask[a] = watched_by_overlook;
    }
    return true;
}

// 2.0 s-throttled mid-walk replan trigger when fresh gunfire/sightings jump E_vis by >= 0.45
// across the next 3 corridor zones.
struct MidWalkReplanSlot {
    std::uint32_t route_id = 0u;
    std::int32_t last_replan_ms = -100000;
    std::array<std::uint8_t, kMidWalkLookaheadZones> zones{};
    std::array<float, kMidWalkLookaheadZones> baseline_evis{};
    int count = 0;

    void reset() noexcept {
        route_id = 0u;
        last_replan_ms = -100000;
        zones.fill(0u);
        baseline_evis.fill(0.0f);
        count = 0;
    }
};

class MidWalkReplanTable {
public:
    void clear_all() noexcept {
        for (auto& s : slots_) s.reset();
    }

    void clear_bot(int bot_idx) noexcept {
        if (bot_idx >= 0 && bot_idx < kMaxBots) slots_[bot_idx].reset();
    }

    bool should_replan(
        bool covpath_enabled,
        int bot_idx,
        std::uint32_t route_id,
        bool urgent_or_fight,
        std::int32_t now_ms,
        int ctx,
        const std::uint8_t* next_zones,
        int next_count,
        const ExposureCache& cache) noexcept {
        if (!covpath_enabled || bot_idx < 0 || bot_idx >= kMaxBots) return false;
        auto& st = slots_[bot_idx];
        if (urgent_or_fight || !next_zones || next_count <= 0) return false;

        const int n = std::min(next_count, kMidWalkLookaheadZones);
        if (st.route_id != route_id || st.count == 0) {
            st.route_id = route_id;
            st.last_replan_ms = now_ms;
            st.count = n;
            for (int i = 0; i < n; ++i) {
                st.zones[static_cast<std::size_t>(i)] = next_zones[i];
                st.baseline_evis[static_cast<std::size_t>(i)] = cache.exposure(ctx, next_zones[i]);
            }
            return false;
        }

#ifndef TACT_MUTANT_NO_REPLAN_THROTTLE
        if ((now_ms - st.last_replan_ms) < kMidWalkReplanThrottleMs) return false;
#endif

        // Compare current E_vis against baseline recorded when the route/window started.
        float max_jump = 0.0f;
        for (int i = 0; i < n; ++i) {
            const std::uint8_t z = next_zones[i];
            float base = 0.0f;
            bool found = false;
            for (int j = 0; j < st.count; ++j) {
                if (st.zones[static_cast<std::size_t>(j)] == z) {
                    base = st.baseline_evis[static_cast<std::size_t>(j)];
                    found = true;
                    break;
                }
            }
            const float cur = cache.exposure(ctx, z);
            const float delta = found ? (cur - base) : cur;
            if (delta > max_jump) max_jump = delta;
        }

        if (max_jump >= kMidWalkReplanJump) {
            st.last_replan_ms = now_ms;
            st.count = n;
            for (int i = 0; i < n; ++i) {
                st.zones[static_cast<std::size_t>(i)] = next_zones[i];
                st.baseline_evis[static_cast<std::size_t>(i)] = cache.exposure(ctx, next_zones[i]);
            }
            return true;
        }
        return false;
    }

private:
    std::array<MidWalkReplanSlot, kMaxBots> slots_{};
};

// =============================================================================
// Low-Cover Spot Selector & Crouch-Peek Execution Gate
// =============================================================================

struct LowCoverQuery {
    std::uint16_t zone_id = 0u;
    botbtc1::Vec3f bot_pos{};
    botfire::Enemy enemy{};              // strictly from botfire::enemy_place (fair belief only!)
    int tact_lowcover_0_100 = 50;        // from botskill::Row::tact_lowcover (Habits)
    bool conservative_vehicles = true;   // Keep conservative on sedan hoods/trunks (<= 44 u)
    float max_dist_u = 420.0f;
};

// Gathers up to botfire::kMaxPoints (8) verified .btc1 low-cover spots matching
// cover_mask_8 & shoot_mask_8 toward fair enemy.feet, sorted best-first for botfire::Search.
inline std::size_t gather_low_cover_candidates(
    bool lowcover_enabled,
    const botbtc1::Btc1Store& btc1,
    const LowCoverQuery& q,
    std::array<botfire::V3, botfire::kMaxPoints>& out_pts) noexcept {
    if (!lowcover_enabled || !btc1.loaded()) return 0u;
    if (q.tact_lowcover_0_100 <= 0) return 0u;
    if (q.enemy.source == botfire::Source::kNone || !botfire::finite(q.enemy.feet)) return 0u;

    const std::size_t count = btc1.zone_low_cover_count(q.zone_id);
    const botbtc1::LowCoverSpot* spots = btc1.zone_low_cover_data(q.zone_id);
    if (!spots || count == 0u) return 0u;

    const float w = static_cast<float>(std::clamp(q.tact_lowcover_0_100, 0, 100)) * 0.01f;
    // Scale effective search radius gently with Habits (min 180 u, full max_dist_u at 100).
    const float eff_max_d = std::max(180.0f, q.max_dist_u * (0.45f + 0.55f * w));
    const float max_d2 = eff_max_d * eff_max_d;
    const botbtc1::Vec3f threat{q.enemy.feet.x, q.enemy.feet.y, q.enemy.feet.z};

    struct ScoredPt {
        botfire::V3 pt{};
        float score = -1e9f;
    };
    std::array<ScoredPt, botfire::kMaxPoints> best{};
    std::size_t n_out = 0u;

    for (std::size_t i = 0u; i < count; ++i) {
        const botbtc1::LowCoverSpot& s = spots[i];
        if (q.conservative_vehicles && (s.flags & botbtc1::kLowFlagVehicleHull) != 0u &&
            s.cover_top_dz > kConservativeVehicleTopDzMax) {
            continue;
        }
        const float d2 = botbtc1::dist2d_sq(q.bot_pos, s.pos);
        if (d2 > max_d2) continue;

        const std::uint8_t sec = botbtc1::dir_sector_8(s.pos, threat);
        const std::uint8_t bit = static_cast<std::uint8_t>(1u << sec);
        if ((s.cover_mask_8 & bit) == 0u) continue;
#ifndef TACT_MUTANT_IGNORES_SHOOT_MASK
        if ((s.shoot_mask_8 & bit) == 0u) continue;
#endif

        const float d = std::sqrt(d2);
        const float fb = (s.flags & botbtc1::kLowFlagHasFallback) ? 0.25f : 0.0f;
        const float sc = (1.0f + fb) * w - d * 0.0020f;

        std::size_t pos = n_out;
        if (pos < botfire::kMaxPoints) {
            ++n_out;
        } else if (sc <= best[botfire::kMaxPoints - 1u].score) {
            continue;
        } else {
            pos = botfire::kMaxPoints - 1u;
        }
        while (pos > 0u && sc > best[pos - 1u].score) {
            best[pos] = best[pos - 1u];
            --pos;
        }
        best[pos] = ScoredPt{botfire::V3{s.pos.x, s.pos.y, s.pos.z}, sc};
    }

    for (std::size_t i = 0u; i < n_out; ++i) {
        out_pts[i] = best[i].pt;
    }
    return n_out;
}

struct LowCoverExec {
    bool hold_crouch = false;
    std::int32_t hold_crouch_until_ms = 0;
    bool at_spot_for_fight_legs = false;
    bool fire_allowed = true;
};

// Runtime low-cover crouch/peek + FightLegs at_spot + view_height >= 53.0f fire gate.
inline LowCoverExec eval_low_cover_exec(
    bool lowcover_enabled,
    bool spot_active,
    bool spot_arrived,
    botfire::Phase phase,
    float snap_view_height,
    std::int32_t now_ms,
    std::int32_t hold_crouch_window_ms = kDefaultHoldCrouchWindowMs) noexcept {
    LowCoverExec out{};
    if (!lowcover_enabled || !spot_active) return out;

#ifndef TACT_MUTANT_NO_AT_SPOT_LOCK
    out.at_spot_for_fight_legs = spot_arrived;
#else
    out.at_spot_for_fight_legs = false;
#endif

    if (phase == botfire::Phase::kHidden) {
        out.hold_crouch = true;
        out.hold_crouch_until_ms = now_ms + std::max<std::int32_t>(50, hold_crouch_window_ms);
        out.fire_allowed = false;
        return out;
    }

    if (spot_arrived && phase == botfire::Phase::kUp) {
#ifndef TACT_MUTANT_FIRES_BELOW_53U
        out.fire_allowed = (snap_view_height >= kMinFireViewHeightU);
#else
        (void)snap_view_height;
        out.fire_allowed = true;
#endif
    }
    return out;
}

// =============================================================================
// Off-Angle Stalking, 20 s Angle-Burn & Ready Wiring
// =============================================================================

struct AngleBurnEntry {
    botbtc1::Vec3f pos{};
    std::int32_t expire_ms = 0;
    bool active = false;
};

class AngleBurnTable {
public:
    void clear_all() noexcept {
        for (auto& b : slots_) {
            for (auto& e : b) e = AngleBurnEntry{};
        }
    }

    void clear_bot(int bot_idx) noexcept {
        if (bot_idx < 0 || bot_idx >= kMaxBots) return;
        for (auto& e : slots_[bot_idx]) e = AngleBurnEntry{};
    }

    // Record a 20 s killcam/damage burn cooldown around pos for bot_idx.
    void record_burn(int bot_idx, const botbtc1::Vec3f& pos, std::int32_t now_ms) noexcept {
        if (bot_idx < 0 || bot_idx >= kMaxBots || !botbtc1::is_finite_v3(pos)) return;
        const std::int32_t exp = now_ms + kAngleBurnCooldownMs;
        auto& b = slots_[bot_idx];
        int free_i = -1;
        int oldest_i = 0;
        std::int32_t oldest_exp = b[0].expire_ms;
        for (int i = 0; i < kMaxAngleBurnsPerBot; ++i) {
            if (b[i].active && botbtc1::dist2d_sq(b[i].pos, pos) <= (kAngleBurnRadiusU * kAngleBurnRadiusU)) {
                b[i].pos = pos;
                b[i].expire_ms = std::max(b[i].expire_ms, exp);
                return;
            }
            if (!b[i].active && free_i < 0) free_i = i;
            if (b[i].active && b[i].expire_ms < oldest_exp) {
                oldest_exp = b[i].expire_ms;
                oldest_i = i;
            }
        }
        const int dst = (free_i >= 0) ? free_i : oldest_i;
        b[dst] = AngleBurnEntry{pos, exp, true};
    }

    bool is_burned(int bot_idx, const botbtc1::Vec3f& pos, std::int32_t now_ms) const noexcept {
#ifdef TACT_MUTANT_NO_20S_ANGLE_BURN
        (void)bot_idx; (void)pos; (void)now_ms;
        return false;
#else
        if (bot_idx < 0 || bot_idx >= kMaxBots) return false;
        const float r2 = kAngleBurnRadiusU * kAngleBurnRadiusU;
        for (const auto& e : slots_[bot_idx]) {
            if (!e.active || now_ms >= e.expire_ms) continue;
            if (botbtc1::dist2d_sq(e.pos, pos) <= r2) return true;
        }
        return false;
#endif
    }

private:
    std::array<std::array<AngleBurnEntry, kMaxAngleBurnsPerBot>, kMaxBots> slots_{};
};

struct OffAngleSelectIn {
    int bot_idx = 0;
    std::uint16_t zone_id = 0u;
    std::uint16_t watch_exit_idx = botbtc1::kAnyWatchExit;
    int tact_offangle_0_100 = 30;        // from botskill::Row::tact_offangle (Game sense + bounded lean)
    float watched_exit_expected = 0.0f;  // fair BeliefEngine expected_enemies on watched exit/zone
    float rear_side_max_expected = 0.0f; // max BeliefEngine expected_enemies on unshielded rear/side neighbors
    std::int32_t now_ms = 0;
    // Archetype & difficulty styling overrides (default OFF = base values)
    bool style_enabled = false;
    botstyle::TacticalPosStyleSlice style{};
    float watch_dist_u = 0.0f;           // optional sightline distance for CQC-only Corner Rat rejection (>620 u)
    // Dynamic Hold Patience Rev 4 Section 3.5 #4 (default 1.0f / false = exact legacy parity).
    float patience_scale = 1.0f;
    bool dynamic_drain = false;
    bool is_ffa = false;
};

struct OffAnglePick {
    const botbtc1::OffAngleSpot* spot = nullptr;
    float score = 0.0f;
    std::int32_t hold_cap_ms = 0;
};

inline std::int32_t compute_offangle_hold_cap_ms(
    int tact_offangle_0_100, int bot_idx, std::uint16_t zone_id, std::int32_t start_ms) noexcept {
    // Base cap scales gently from 2.5 s (low skill) up to 4.4 s (high skill / Unc) + deterministic jitter
    // clamped strictly inside [2500, 5000] ms.
    const float w = static_cast<float>(std::clamp(tact_offangle_0_100, 0, 100)) * 0.01f;
    std::uint32_t h = 2166136261u;
    auto mix = [&](std::uint32_t v) { h ^= v; h *= 16777619u; };
    mix(static_cast<std::uint32_t>(bot_idx + 31));
    mix(static_cast<std::uint32_t>(zone_id));
    mix(static_cast<std::uint32_t>(start_ms / 250));
    h ^= (h >> 16);
    const std::int32_t jitter = static_cast<std::int32_t>(h % 601u);  // 0..600 ms
    const std::int32_t base = kOffAngleHoldMinMs + static_cast<std::int32_t>(std::lround(w * 1900.0f));
    return std::clamp(base + jitter, kOffAngleHoldMinMs, kOffAngleHoldMaxMs);
}

// Prone Hotfix Rev 2: Pure 2-zone incoming/cross-zone BTZ exit resolver (reusable for WaW Deep Parity).
// Handles direct incoming (nz -> my_zone), self-zone-inverted tall-grass/wide spots (my_zone -> nz),
// and 2-hop cross-zone doorways (A -> B watched from C).
inline bool resolve_incoming_exit(
    const botnav::btz::BtzGraph& g,
    std::uint8_t my_zone,
    std::uint16_t watch_exit_idx,
    std::uint8_t* out_primary_z,
    std::uint8_t* out_bridge_z,
    botbtc1::Vec3f* out_ec) noexcept {
    if (!g.loaded() || watch_exit_idx == botbtc1::kAnyWatchExit) return false;
    const std::uint32_t Z = g.zone_count();
    if (my_zone >= Z) return false;
    const botnav::btz::BtzExitDisk* ex = g.exit_by_index(static_cast<std::uint32_t>(watch_exit_idx));
    if (!ex || ex->from_zone >= Z || ex->to_zone >= Z) return false;
    std::uint8_t primary_z = botnav::btz::kNoZone;
    std::uint8_t bridge_z = botnav::btz::kNoZone;
    if (ex->from_zone == my_zone) {
        if (ex->to_zone == my_zone) return false;
        primary_z = ex->to_zone;
        bridge_z = botnav::btz::kNoZone;
    } else if (ex->to_zone == my_zone) {
        primary_z = ex->from_zone;
        bridge_z = botnav::btz::kNoZone;
    } else {
        primary_z = ex->from_zone;
        bridge_z = ex->to_zone;
    }
    if (out_primary_z) *out_primary_z = primary_z;
    if (out_bridge_z) *out_bridge_z = bridge_z;
    if (out_ec) *out_ec = botbtc1::Vec3f{ex->center[0], ex->center[1], ex->center[2]};
    return true;
}

// Prone Hotfix Rev 2: 3D + walk-time proximity gate before arming a NEW off-angle hold.
// Prevents cross-map walkers (800-4500 u) and multi-story bots (|dz| > 72 u / walk_time_ds > 25)
// from arming OffAngleHoldState early, burning kOffAngleMaxWalkMs on stairs, and poisoning expired locks.
inline bool is_near_offangle_hold_zone(
    const botnav::btz::BtzGraph& g,
    std::uint8_t my_zone,
    const botbtc1::Vec3f& origin,
    std::uint8_t hold_z,
    const botbtc1::Vec3f& goal_pos) noexcept {
    if (!g.loaded()) return false;
    const std::uint32_t Z = g.zone_count();
    if (my_zone >= Z || hold_z >= Z) return false;
    if (my_zone == hold_z) return true;
    const float dx = origin.x - goal_pos.x;
    const float dy = origin.y - goal_pos.y;
    return (std::fabs(origin.z - goal_pos.z) <= 72.0f) &&
           ((dx * dx + dy * dy) <= (450.0f * 450.0f)) &&
           (g.walk_time_ds(my_zone, hold_z) <= 25u);
}

inline std::int32_t compute_scaled_offangle_hold_cap_ms(
    int eff_offangle,
    const OffAngleSelectIn& in) noexcept {
    std::int32_t cap = compute_offangle_hold_cap_ms(eff_offangle, in.bot_idx, in.zone_id, in.now_ms);
    const float pscale = (std::isfinite(in.patience_scale) && in.patience_scale > 0.0f) ? in.patience_scale : 1.0f;
    const bool has_style_scale = in.style_enabled && in.style.offangle_hold_scale > 0.0f;
    if (has_style_scale || std::fabs(pscale - 1.0f) > 1e-4f) {
        const float mult = (has_style_scale ? in.style.offangle_hold_scale : 1.0f) * pscale;
        cap = std::clamp(
            static_cast<std::int32_t>(std::lround(static_cast<float>(cap) * mult)),
            kOffAngleHoldStyleMinMs, kOffAngleHoldStyleMaxMs);
    }
    return cap;
}

// Select the best unburned off-angle spot in zone_id, respecting rear/side threat safety (< 0.15)
// and 20 s killcam/damage angle-burn cooldown.
inline OffAnglePick select_offangle_spot(
    bool offangle_enabled,
    const botbtc1::Btc1Store& btc1,
    const OffAngleSelectIn& in,
    const AngleBurnTable& burns) noexcept {
    OffAnglePick out{};
    if (!offangle_enabled || !btc1.loaded()) return out;
    const int eff_offangle = in.style_enabled ? in.style.offangle_0_100 : in.tact_offangle_0_100;
    if (eff_offangle <= 0) return out;
    if (!(in.watched_exit_expected >= offangle_min_watch_belief(in.dynamic_drain))) return out;
#ifndef TACT_MUTANT_RAT_ACCEPTS_LONG_OFFANGLE
    if (in.style_enabled && in.style.cqc_interior_vantage_only &&
        in.watch_dist_u > botstyle::kCornerRatLongSwapU) {
        return out;
    }
#endif

#ifndef TACT_MUTANT_IGNORES_REAR_THREAT
    if (offangle_rear_threat_blocks(
            in.dynamic_drain, in.is_ffa, in.rear_side_max_expected, in.watched_exit_expected, false)) {
        return out;
    }
#endif

    // Ask Btc1Store for top-3 proactive off-angles (reusing exact sweet-spot + concealment ranking),
    // then hard-exclude any spot on this bot's 20 s killcam/damage burn cooldown (disciplined roles).
    botbtc1::RankedOffAngle top[3]{};
    const int n = btc1.pick_proactive_offangles(
        in.zone_id, in.watch_exit_idx, eff_offangle,
        /*has_burned_pos=*/false, botbtc1::Vec3f{}, top);
    const bool respect_burns = !in.style_enabled || in.style.angle_burn_disciplined;
    for (int i = 0; i < n; ++i) {
        if (!top[i].spot) continue;
        if (respect_burns && burns.is_burned(in.bot_idx, top[i].spot->pos, in.now_ms)) continue;
        out.spot = top[i].spot;
        out.score = top[i].score;
        out.hold_cap_ms = compute_scaled_offangle_hold_cap_ms(eff_offangle, in);
        return out;
    }
    return out;
}

struct OffAngleHoldState {
    bool active = false;
    std::uint16_t zone_id = 0u;
    std::uint16_t watch_exit_idx = 0u;
    std::uint16_t spot_flags = 0u;
    botbtc1::Vec3f pos{};
    std::int32_t start_ms = 0;
    std::int32_t arrived_ms = -1;     // hold_cap_ms starts on arrival (+6 s transit timeout while walking)
    std::int32_t hold_cap_ms = 0;
    // Dynamic Hold Patience Rev 4: integrated boredom clock for 0.55x hot-exit dynamic_drain.
    std::int32_t last_tick_ms = -1;
    float drained_ms = 0.0f;

    void reset() noexcept { *this = OffAngleHoldState{}; }
};

struct OffAngleHoldStepIn {
    int bot_idx = 0;
    std::int32_t now_ms = 0;
    float watched_exit_expected = 0.0f;
    float rear_side_max_expected = 0.0f;
    bool in_combat = false;          // true once fighting starts (stand/strafe normally out of tall grass)
    bool scored_kill_here = false;   // triggers 20 s killcam angle-burn rotation
    bool took_damage_here = false;   // triggers 20 s damage angle-burn rotation
    bool target_in_watched_cone = false;  // for honest Ready-vs-Surprised check
    // Live bot position for arrived_ms stamping (has_bot_pos=false keeps immediate arrival)
    botbtc1::Vec3f bot_pos{};
    bool has_bot_pos = false;
    // Archetype expression overrides (default OFF = base values)
    bool style_enabled = false;
    botstyle::TacticalPosStyleSlice style{};
    // Dynamic Hold Patience Rev 4 Section 3.5 #4 (default false / 0 = 100% legacy parity).
    bool dynamic_drain = false;
    bool is_ffa = false;
    std::int32_t external_sync_cap_ms = 0;  // >0 (INTENT_HOLDOUT_PRIMARY): sync hold_cap_ms to Brain remaining safety ms
};

struct OffAngleHoldOut {
    bool active = false;
    bool arrived = false;
    bool pre_ads_want = false;
    bool suppress_look_side = false;
    bool crouch_in_tall_grass = false;
    bool burned_now = false;
    bool earns_honest_ready = false;  // true iff locked Ready gaze on honestly believed watched cone
};

inline void begin_offangle_hold(
    OffAngleHoldState& st,
    const OffAnglePick& pick,
    std::int32_t now_ms) noexcept {
    st.reset();
    if (!pick.spot) return;
    st.active = true;
    st.zone_id = pick.spot->zone_id;
    st.watch_exit_idx = pick.spot->watch_exit_idx;
    st.spot_flags = pick.spot->flags;
    st.pos = pick.spot->pos;
    st.start_ms = now_ms;
#ifdef TACT_MUTANT_OFFANGLE_RECLAMPS_2500_5000
    st.hold_cap_ms = std::clamp(pick.hold_cap_ms, kOffAngleHoldMinMs, kOffAngleHoldMaxMs);
#else
    st.hold_cap_ms = std::clamp(pick.hold_cap_ms, kOffAngleHoldStyleMinMs, kOffAngleHoldStyleMaxMs);
#endif
}

inline OffAngleHoldOut step_offangle_hold(
    bool offangle_enabled,
    OffAngleHoldState& st,
    const OffAngleHoldStepIn& in,
    AngleBurnTable& burns) noexcept {
    OffAngleHoldOut out{};
    if (!offangle_enabled || !st.active) {
        st.reset();
        return out;
    }

    // Stamp st.arrived_ms on first arrival (dist2d <= 36 u) and measure hold_cap_ms
    // from arrived_ms, with a separate kOffAngleMaxWalkMs (6000 ms) travel timeout while walking.
    if (st.arrived_ms < 0) {
        if (!in.has_bot_pos) {
            st.arrived_ms = st.start_ms;
            st.last_tick_ms = st.arrived_ms;
        } else {
            const float dx = in.bot_pos.x - st.pos.x;
            const float dy = in.bot_pos.y - st.pos.y;
#ifdef TACT_MUTANT_OFFANGLE_ARRIVES_WRONG_FLOOR
            const bool z_ok = true;
#else
            const bool z_ok = (std::fabs(in.bot_pos.z - st.pos.z) <= 40.0f);
#endif
            if ((dx * dx + dy * dy) <= (kOffAngleArrivalRadiusU * kOffAngleArrivalRadiusU) && z_ok) {
                st.arrived_ms = in.now_ms;
                st.last_tick_ms = in.now_ms;
            }
        }
    }

    // Killcam / damage angle-burn rotation (20 s per-bot cooldown; Actual Bot ignores burned angles when style_enabled).
    // Never burn an off-angle spot the bot has not arrived at yet (transit damage/kills are elsewhere on the map).
    const bool arrived_now = (st.arrived_ms >= 0);
    const bool burn_disciplined = !in.style_enabled || in.style.angle_burn_disciplined;
    if (arrived_now && burn_disciplined && (in.scored_kill_here || in.took_damage_here)) {
        burns.record_burn(in.bot_idx, st.pos, in.now_ms);
        out.burned_now = true;
        st.reset();
        return out;
    }

    // One hold = one clock (Rev 4 Section 3.5 #4): when INTENT_HOLDOUT_PRIMARY supplies external_sync_cap_ms > 0,
    // keep st.hold_cap_ms anchored to Brain's remaining holdout safety cap so it never snaps back to raw cover at 10 s!
    if (arrived_now && in.external_sync_cap_ms > 0) {
#ifndef TACT_MUTANT_OFFANGLE_IGNORES_SYNC_CAP
        const std::int32_t elapsed_now = (in.now_ms > st.arrived_ms) ? (in.now_ms - st.arrived_ms) : 0;
        const std::int32_t rem_cap = (in.external_sync_cap_ms > 1000) ? in.external_sync_cap_ms : 1000;
        st.hold_cap_ms = (std::max)(static_cast<std::int32_t>(1000), elapsed_now + rem_cap);
#endif
    }

    // Hold cap (legacy real elapsed or Rev 4 dynamic_drain 0.55x hot-exit integration), max transit walk (6/9 s),
    // early belief drain, or rear/side threat emergence.
#ifndef TACT_MUTANT_NO_HOLD_CAP
    if (!arrived_now) {
        if ((in.now_ms - st.start_ms) >= offangle_max_walk_ms(in.dynamic_drain)) {
            st.reset();
            return out;
        }
    } else if (!in.dynamic_drain) {
        if ((in.now_ms - st.arrived_ms) >= st.hold_cap_ms) {
            st.reset();
            return out;
        }
    } else {
        if (st.last_tick_ms < 0) st.last_tick_ms = st.arrived_ms;
        const std::int32_t dt = std::clamp(in.now_ms - st.last_tick_ms, 0, 2500);
        st.last_tick_ms = in.now_ms;
#ifdef TACT_MUTANT_OFFANGLE_IGNORES_DYNAMIC_DRAIN
        const float rate = 1.0f;
#else
        const float rate = (in.watched_exit_expected >= kOffAngleDynamicHotBelief) ? kOffAngleDynamicHotDrainRate : 1.0f;
#endif
        st.drained_ms += static_cast<float>(dt) * rate;
        const std::int32_t real_elapsed = in.now_ms - st.arrived_ms;
        const std::int32_t hard_cap = (in.external_sync_cap_ms > 0)
            ? st.hold_cap_ms
            : std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(st.hold_cap_ms) * 1.85f)),
                         st.hold_cap_ms, 18000);
        if (st.drained_ms >= static_cast<float>(st.hold_cap_ms) || real_elapsed >= hard_cap) {
            st.reset();
            return out;
        }
    }
#endif
    const float min_watch_belief = offangle_min_watch_belief(in.dynamic_drain);
    if (in.watched_exit_expected < min_watch_belief) {
        st.reset();
        return out;
    }
#ifndef TACT_MUTANT_IGNORES_REAR_THREAT
    if (offangle_rear_threat_blocks(
            in.dynamic_drain, in.is_ffa, in.rear_side_max_expected, in.watched_exit_expected, arrived_now)) {
        st.reset();
        return out;
    }
#endif

    out.active = true;
    out.arrived = arrived_now;
#ifdef TACT_MUTANT_NO_PRE_ADS_LOCK
    out.pre_ads_want = false;
#elif defined(TACT_MUTANT_OFFANGLE_PREADS_IN_TRANSIT)
    out.pre_ads_want = true;
#else
    out.pre_ads_want = arrived_now;
#endif
#ifdef TACT_MUTANT_ALLOWS_LOOK_SIDE
    out.suppress_look_side = false;
#elif defined(TACT_MUTANT_OFFANGLE_PREADS_IN_TRANSIT)
    out.suppress_look_side = true;
#else
    out.suppress_look_side = arrived_now;
#endif
#ifdef TACT_MUTANT_NO_GRASS_CROUCH
    out.crouch_in_tall_grass = false;
#elif defined(TACT_MUTANT_OFFANGLE_PREADS_IN_TRANSIT)
    out.crouch_in_tall_grass = ((st.spot_flags & botbtc1::kOffFlagTallGrass) != 0u) && !in.in_combat;
#else
    out.crouch_in_tall_grass = arrived_now && ((st.spot_flags & botbtc1::kOffFlagTallGrass) != 0u) && !in.in_combat;
#endif

    // Honest Ready-vs-Surprised bridge:
    // Gun up (pre_ads_want) + honest belief on watched exit + target actually entering watched cone -> Ready;
    // unexpected flank outside watched cone -> Surprised (e.g. Unc 0.35 s Ready vs 0.70 s Surprised).
    out.earns_honest_ready = out.active && out.pre_ads_want &&
                             (in.watched_exit_expected >= min_watch_belief) &&
                             in.target_in_watched_cone;
    return out;
}

// =============================================================================
// Elevated Window & Ledge Vantages — Dedicated VantageHoldState
// Mirrors OffAngleHoldState so window sill-cover ducking works reliably independent
// of bots_arrival_crouch and eval_low_cover_exec.
// =============================================================================

struct VantageHoldState {
    bool active = false;
    std::uint32_t post_idx = 0u;
    std::uint16_t zone_id = 0u;
    std::uint16_t post_flags = 0u;
    std::uint8_t exposed_mask_8 = 0u;
    botbtc1::Vec3f stand_pos{};
    botbtc1::Vec3f window_aim_pos{};
    float arrival_radius_u = kVantageArrivalRadiusU;
    std::int32_t start_ms = 0;
    std::int32_t arrived_ms = -1;     // hold_cap_ms starts on arrival (+20 s transit timeout while walking)
    std::int32_t hold_cap_ms = 0;
    bool arrived = false;
    bool ducking = false;
    bool rising_from_duck = false;
    bool rotating_after_burn = false;
    std::int32_t duck_until_ms = 0;
    std::int32_t repeek_ready_ms = 0;
    std::int32_t burn_rotate_until_ms = 0;
    bool         regen_hiding = false;
    int          regen_start_hp = 0;
    std::int32_t front_punish_count = 0;

    void reset() noexcept { *this = VantageHoldState{}; }
};

struct VantageHoldStepIn {
    int bot_idx = 0;
    std::int32_t now_ms = 0;
    botbtc1::Vec3f bot_pos{};
    float view_height_u = 60.0f;
    int hp = 100;
    bool reloading = false;
    bool took_damage_here = false;
    bool scored_kill_here = false;
    bool is_sd = false;
    bool enemy_spotted = false;
    int tact_lowcover_0_100 = 50;  // Habits dial scaling sill-cover ducking
    std::int32_t duck_min_hold_ms = kVantageDuckHoldDefaultMs;
    std::int32_t hold_crouch_window_ms = kDefaultHoldCrouchWindowMs;
    // Archetype & difficulty curve3 overrides (default OFF = base values)
    bool style_enabled = false;
    botstyle::TacticalPosStyleSlice style{};
    float habits_0_100 = 50.0f;
    float game_sense_0_100 = 50.0f;
    // Under-fire tactics reconciliation (default OFF = 100% legacy behavior)
    bool under_fire_tactics = false;
    int  max_hp = 100;              // 100 Core, 30 Hardcore (normalized hp_frac)
    bool is_hardcore = false;       // Hardcore has no passive regen -> immediate rotate on critical hit
    bool damage_from_flank = false; // |hit_angle| >= 65 deg -> 20 s burn + compromised flush
};

struct VantageHoldOut {
    bool active = false;
    bool arrived = false;
    bool at_spot_for_fight_legs = false;       // clamps lateral strafing at open windows / narrow ledges
    bool hold_crouch = false;                  // explicit duck below sill on reload / <55 HP / burn-rotate
    std::int32_t hold_crouch_until_ms = 0;
    bool fire_allowed = true;                  // false while ducked behind sill OR rising < 53 u
    bool yield_hold_cover_and_offangle = false;// bypass pick_hold_cover & apply_tact_offangle while active
    bool duck_before_rotate = false;           // brief sill duck before rotating sideways on damage burn
    bool burned_now = false;
    bool rotate_ready_now = false;             // true on tick duck-before-rotate completes -> pick Window #2
    bool block_close_utility = false;          // block frag/flash/semtex within 40 u of intact breakable glass
    bool hold_glass_stealth = false;           // S&D: do not shoot/melee unbroken glass before enemy spotted
    bool crouch_shoot_ok = false;              // low rail / VANTAGE_CROUCH_SHOOT permits crouching while watching
    bool regen_hiding = false;                 // Part B: active 5.0-5.5 s Core regen hide behind sill
};

inline bool vantage_hold_yields_competitors(const VantageHoldState& st) noexcept {
    return st.active;
}

// True ONLY when the bot has physically arrived at the vantage post (never while sprinting/walking in transit!).
inline bool vantage_hold_is_arrived(const VantageHoldOut& vo) noexcept {
#ifdef TACT_MUTANT_VANTAGE_TRANSIT_ACTS_ARRIVED
    return vo.active;
#else
    return vo.active && vo.arrived;
#endif
}

// Block frag/flash/semtex throws if exiting through intact VANTAGE_BREAKABLE_GLASS within 40 u.
inline bool should_block_vantage_utility(const botbtc1::Vec3f& throw_origin,
                                         const botbtc1::Vec3f& stand_pos,
                                         const botbtc1::Vec3f& window_aim_pos,
                                         std::uint16_t post_flags,
                                         bool sightline_has_glass = false) noexcept {
#ifdef TACT_MUTANT_VANTAGE_THROWS_THROUGH_GLASS
    (void)throw_origin;
    (void)stand_pos;
    (void)window_aim_pos;
    (void)post_flags;
    (void)sightline_has_glass;
    return false;
#else
    if (!sightline_has_glass && (post_flags & botbtc1::kVantageFlagBreakableGlass) == 0u) return false;
    const float r2 = kVantageBreakableGlassBlockU * kVantageBreakableGlassBlockU;
    if (botbtc1::dist2d_sq(throw_origin, window_aim_pos) <= r2) return true;
    return botbtc1::dist2d_sq(throw_origin, stand_pos) <= (kVantageArrivalRadiusU * kVantageArrivalRadiusU);
#endif
}

inline void begin_vantage_hold(VantageHoldState& st,
                               std::uint32_t post_idx,
                               const botbtc1::VantagePost& post,
                               std::int32_t now_ms,
                               std::int32_t hold_cap_ms = 10000,
                               float arrival_radius_u = kVantageArrivalRadiusU) noexcept {
    st.reset();
    st.active = true;
    st.post_idx = post_idx;
    st.zone_id = post.zone_id;
    st.post_flags = post.flags;
    st.exposed_mask_8 = post.exposed_mask_8;
    st.stand_pos = post.stand_pos;
    st.window_aim_pos = post.window_aim_pos;
    st.arrival_radius_u = std::clamp(arrival_radius_u, kVantageArrivalMinU, kVantageArrivalMaxU);
    st.start_ms = now_ms;
    st.hold_cap_ms = std::max<std::int32_t>(1000, hold_cap_ms);
}

inline VantageHoldOut step_vantage_hold(bool vantages_enabled,
                                        VantageHoldState& st,
                                        const VantageHoldStepIn& in,
                                        AngleBurnTable& burns) noexcept {
    VantageHoldOut out{};
    if (!vantages_enabled || !st.active) {
        st.reset();
        return out;
    }

    const bool has_sill = (st.post_flags & botbtc1::kVantageFlagSillCover) != 0u;
    const bool crouch_shoot = (st.post_flags & botbtc1::kVantageFlagCrouchShoot) != 0u;
    const bool has_glass = (st.post_flags & botbtc1::kVantageFlagBreakableGlass) != 0u;
    const std::int32_t win_ms = std::max<std::int32_t>(50, in.hold_crouch_window_ms);

    // Synced 24 u arrival radius at stand_pos (with +4 u = 28 u hysteresis once arrived).
    const float d2 = botbtc1::dist2d_sq(in.bot_pos, st.stand_pos);
    const float r = st.arrived ? (st.arrival_radius_u + 4.0f) : st.arrival_radius_u;
    const float dz = std::fabs(in.bot_pos.z - st.stand_pos.z);
    st.arrived = (d2 <= r * r) && (dz <= 40.0f);
    if (st.arrived && st.arrived_ms < 0) {
        st.arrived_ms = in.now_ms;
    }

    // If already in the brief duck-before-rotate phase after damage burn on a sill-cover window:
    if (st.rotating_after_burn) {
        if (in.now_ms < st.burn_rotate_until_ms) {
            out.active = true;
            out.arrived = st.arrived;
            out.at_spot_for_fight_legs = st.arrived;
            out.hold_crouch = true;
            out.hold_crouch_until_ms = in.now_ms + win_ms;
            out.fire_allowed = false;
            out.yield_hold_cover_and_offangle = true;
            out.duck_before_rotate = true;
            out.block_close_utility = should_block_vantage_utility(
                in.bot_pos, st.stand_pos, st.window_aim_pos, st.post_flags, false);
            return out;
        }
        // Duck phase finished -> clear hold so caller cleanly rotates sideways to Window #2!
        st.reset();
        out.rotate_ready_now = true;
        return out;
    }

    // Normalized health fraction for Part B under-fire tactics reconciliation (Hardcore 30/30 == 1.00f).
#ifdef TACT_MUTANT_VANTAGE_UF_RAW_HP
    const float uf_hp_frac = std::clamp(static_cast<float>(in.hp) * 0.01f, 0.0f, 1.0f);
#else
    const float uf_mh = static_cast<float>((in.max_hp > 0) ? in.max_hp : 100);
    const float uf_hp_frac = std::clamp(static_cast<float>(in.hp) / uf_mh, 0.0f, 1.0f);
#endif

    // Killcam / damage angle-burn handling (Actual Bot ignores killcam burn when style_enabled).
    // Never burn a vantage post you never arrived at when taking transit damage/kills!
    const bool vantage_burn_disciplined = !in.style_enabled || in.style.angle_burn_disciplined;
#ifdef TACT_MUTANT_VANTAGE_BURNS_IN_TRANSIT
    const bool vantage_can_burn_now = vantage_burn_disciplined;
#else
    const bool vantage_can_burn_now = st.arrived && vantage_burn_disciplined;
#endif
    // Part B under-fire reconciliation: when under_fire_tactics == true, stop unconditionally
    // 20 s-burning on a single light front scratch (> 0.55..0.65 hp_frac); split moderate front
    // tag (0.45..0.65 -> 1.0-1.5 s rhythm-break tuck), critical front (<= 0.40 -> Core 5.0-5.5 s
    // regen hide or Hardcore immediate rotate), and flank/rear (>= 65 deg -> 20 s burn + flush).
    bool trigger_burn_rotate = false;
    if (vantage_can_burn_now) {
        if (in.scored_kill_here) {
            trigger_burn_rotate = true;
        } else if (in.took_damage_here) {
            if (!in.under_fire_tactics) {
                trigger_burn_rotate = true;
            } else if (in.damage_from_flank) {
                trigger_burn_rotate = true;
            } else {
                // Front hit under Part B tactics
#ifdef TACT_MUTANT_VANTAGE_UF_BURNS_LIGHT_SCRATCH
                trigger_burn_rotate = true;
#else
                if (uf_hp_frac <= 0.40f) {
                    if (in.is_hardcore || !has_sill || st.front_punish_count >= 1) {
                        trigger_burn_rotate = true;
                    } else {
                        ++st.front_punish_count;
                        st.ducking = true;
                        st.regen_hiding = true;
                        st.regen_start_hp = in.hp;
                        st.rising_from_duck = false;
                        st.duck_until_ms = in.now_ms + 5200;  // 5.0-5.5 s Core regen hide
                        out.active = true;
                        out.arrived = true;
                        out.at_spot_for_fight_legs = true;
                        out.hold_crouch = true;
                        out.hold_crouch_until_ms = in.now_ms + win_ms;
                        out.fire_allowed = false;
                        out.yield_hold_cover_and_offangle = true;
                        out.regen_hiding = true;
                        out.crouch_shoot_ok = crouch_shoot;
                        out.block_close_utility = should_block_vantage_utility(
                            in.bot_pos, st.stand_pos, st.window_aim_pos, st.post_flags, false);
                        return out;
                    }
                } else if (uf_hp_frac <= 0.65f) {
                    if (has_sill && st.front_punish_count < 2) {
                        ++st.front_punish_count;
                        st.ducking = true;
                        st.regen_hiding = false;
                        st.rising_from_duck = false;
                        st.duck_until_ms = in.now_ms + 1250;  // 1.0-1.5 s rhythm-break tuck
                        out.active = true;
                        out.arrived = true;
                        out.at_spot_for_fight_legs = true;
                        out.hold_crouch = true;
                        out.hold_crouch_until_ms = in.now_ms + win_ms;
                        out.fire_allowed = crouch_shoot;
                        out.yield_hold_cover_and_offangle = true;
                        out.crouch_shoot_ok = crouch_shoot;
                        out.block_close_utility = should_block_vantage_utility(
                            in.bot_pos, st.stand_pos, st.window_aim_pos, st.post_flags, false);
                        return out;
                    } else if (st.front_punish_count >= 2) {
                        trigger_burn_rotate = true;
                    }
                }
                // Else: light front scratch (> 0.65 hp_frac) holds sill without burning!
#endif
            }
        }
    }
    if (trigger_burn_rotate) {
        burns.record_burn(in.bot_idx, st.stand_pos, in.now_ms);
        out.burned_now = true;
#ifndef TACT_MUTANT_VANTAGE_ROTATES_UPRIGHT_ON_DMG
        const bool want_sill_duck_before_rotate =
            in.took_damage_here && has_sill && st.arrived &&
            (!in.under_fire_tactics || (!in.damage_from_flank && !in.is_hardcore));
        if (want_sill_duck_before_rotate) {
            // Duck behind the sill BEFORE rotating sideways to Window #2 (never crab-walk across open glass at 20 HP).
            st.rotating_after_burn = true;
            st.ducking = true;
            st.burn_rotate_until_ms = in.now_ms + kVantageDamageDuckRotateMs;
            out.active = true;
            out.arrived = true;
            out.at_spot_for_fight_legs = true;
            out.hold_crouch = true;
            out.hold_crouch_until_ms = in.now_ms + win_ms;
            out.fire_allowed = false;
            out.yield_hold_cover_and_offangle = true;
            out.duck_before_rotate = true;
            out.block_close_utility = should_block_vantage_utility(
                in.bot_pos, st.stand_pos, st.window_aim_pos, st.post_flags, false);
            return out;
        }
#endif
        st.reset();
        out.rotate_ready_now = true;
        return out;
    }

    // Hold duration cap (enforce hold_cap_ms from arrived_ms once arrived,
    // with 20,000 ms transit safety timeout while still walking to the post!).
#ifdef TACT_MUTANT_VANTAGE_CLOCK_FROM_START
    if ((in.now_ms - st.start_ms) >= st.hold_cap_ms) {
        st.reset();
        return out;
    }
#else
    if (st.arrived_ms >= 0) {
        if ((in.now_ms - st.arrived_ms) >= st.hold_cap_ms) {
            st.reset();
            return out;
        }
    } else if ((in.now_ms - st.start_ms) >= kVantageTransitTimeoutMs) {
        st.reset();
        return out;
    }
#endif

    out.active = true;
    out.arrived = st.arrived;
    out.yield_hold_cover_and_offangle = true;
    out.crouch_shoot_ok = crouch_shoot;
    out.block_close_utility = should_block_vantage_utility(
        in.bot_pos, st.stand_pos, st.window_aim_pos, st.post_flags, false);
    out.hold_glass_stealth = st.arrived && has_glass && in.is_sd && !in.enemy_spotted;

#ifdef TACT_MUTANT_VANTAGE_NO_AT_SPOT_LOCK
    out.at_spot_for_fight_legs = false;
#else
    out.at_spot_for_fight_legs = st.arrived;
#endif

    // Sill-cover reload / posture-driven low-HP ducking + re-peek cooldown + 53 u rising gate.
    const int eff_lowcover = in.style_enabled ? in.style.lowcover_0_100 : in.tact_lowcover_0_100;
#ifdef TACT_MUTANT_STYLE_IGNORES_DUCK_HP
    const int eff_duck_hp = kVantageDuckHpThreshold;
    const std::int32_t eff_repeek_ms = kVantageRepeekCooldownMs;
    const std::int32_t eff_min_hold = std::clamp(in.duck_min_hold_ms, kVantageDuckHoldMinMs, kVantageDuckHoldMaxMs);
#else
    const int eff_duck_hp = in.style_enabled ? std::clamp(in.style.vantage_duck_hp, 20, 85) : kVantageDuckHpThreshold;
    const std::int32_t eff_repeek_ms = in.style_enabled ? std::clamp(in.style.vantage_repeek_ms, 700, 2500) : kVantageRepeekCooldownMs;
    const std::int32_t eff_min_hold = in.style_enabled
        ? std::clamp(in.style.vantage_duck_hold_ms, 800, 2500)
        : std::clamp(in.duck_min_hold_ms, kVantageDuckHoldMinMs, kVantageDuckHoldMaxMs);
#endif
    const auto vsp = botskill::vantage_skill_params(in.habits_0_100, in.game_sense_0_100);
    const bool allow_sill_duck = has_sill && st.arrived && (eff_lowcover > 0) &&
                                 (!in.style_enabled || vsp.sill_duck_rate_01 >= 0.05f);
    const bool low_hp_for_duck = in.under_fire_tactics
        ? (in.hp > 0 && uf_hp_frac < (static_cast<float>(eff_duck_hp) * 0.01f))
        : (in.hp > 0 && in.hp < eff_duck_hp);
    const bool want_duck_now = allow_sill_duck && (in.reloading || low_hp_for_duck);

#ifndef TACT_MUTANT_VANTAGE_NO_RELOAD_DUCK
    if (st.ducking) {
        if (st.regen_hiding) {
            const bool regen_done = (in.now_ms >= st.duck_until_ms) ||
                                    (in.hp > st.regen_start_hp && in.now_ms >= (st.duck_until_ms - 200));
            if (!regen_done) {
                out.hold_crouch = true;
                out.hold_crouch_until_ms = in.now_ms + win_ms;
                out.fire_allowed = false;
                out.regen_hiding = true;
                return out;
            }
            st.regen_hiding = false;
            st.ducking = false;
            st.rising_from_duck = true;
            st.repeek_ready_ms = in.now_ms + eff_repeek_ms;
        } else {
            // Stay crouched until BOTH min_hold has elapsed AND reload/low-HP trigger clears.
            if (in.now_ms < st.duck_until_ms || (want_duck_now && !in.under_fire_tactics) ||
                (in.under_fire_tactics && in.reloading)) {
                out.hold_crouch = true;
                out.hold_crouch_until_ms = in.now_ms + win_ms;
                out.fire_allowed = crouch_shoot;  // behind opaque sill: cannot shoot until standing!
                return out;
            }
            // Standing back up from duck: arm re-peek cooldown & rising 53 u barrel gate.
            st.ducking = false;
            st.rising_from_duck = true;
            st.repeek_ready_ms = in.now_ms + eff_repeek_ms;
        }
    } else if (want_duck_now && in.now_ms >= st.repeek_ready_ms) {
        st.ducking = true;
        st.rising_from_duck = false;
        st.duck_until_ms = in.now_ms + eff_min_hold;
        out.hold_crouch = true;
        out.hold_crouch_until_ms = in.now_ms + win_ms;
        out.fire_allowed = crouch_shoot;
        return out;
    }
#else
    (void)want_duck_now;
    (void)eff_min_hold;
    (void)eff_repeek_ms;
#endif

    if (st.rising_from_duck) {
        if (in.view_height_u >= kMinFireViewHeightU) {
            st.rising_from_duck = false;
            out.fire_allowed = true;
        } else {
#ifdef TACT_MUTANT_VANTAGE_FIRES_RISING_SILL
            out.fire_allowed = true;
#else
            out.fire_allowed = crouch_shoot;
#endif
        }
    }
    return out;
}

// Convenience helper reading the four tactical scalars straight from the single source of truth
// (botskill::Row from botnav_skill_sheet.hpp — never a separate 4-column table).
struct SkillTactDials {
    int lowcover = 0;  // Habits -> tact_lowcover
    int corners = 0;   // Habits -> tact_corners
    int covpath = 0;   // Game sense -> tact_covpath
    int offangle = 0;  // Game sense -> tact_offangle
};

inline SkillTactDials dials_from_skill_row(
    const botskill::LevelRow& row,
    int lowcover_lean = 0,
    int corners_lean = 0,
    int covpath_lean = 0,
    int offangle_lean = 0,
    int half_step_bound = 15) noexcept {
    SkillTactDials d{};
    d.lowcover = apply_personality_lean(row.tact_lowcover, lowcover_lean, half_step_bound);
    d.corners = apply_personality_lean(row.tact_corners, corners_lean, half_step_bound);
    d.covpath = apply_personality_lean(row.tact_covpath, covpath_lean, half_step_bound);
    d.offangle = apply_personality_lean(row.tact_offangle, offangle_lean, half_step_bound);
    return d;
}

inline SkillTactDials dials_from_block(
    const botskill::Block& blk,
    int lowcover_lean = 0,
    int corners_lean = 0,
    int covpath_lean = 0,
    int offangle_lean = 0,
    int half_step_bound = 15) noexcept {
    SkillTactDials d{};
    d.lowcover = apply_personality_lean(blk.tact_lowcover, lowcover_lean, half_step_bound);
    d.corners = apply_personality_lean(blk.tact_corners, corners_lean, half_step_bound);
    d.covpath = apply_personality_lean(blk.tact_covpath, covpath_lean, half_step_bound);
    d.offangle = apply_personality_lean(blk.tact_offangle, offangle_lean, half_step_bound);
    return d;
}

// Archetype & Weapon Expression integration: replaces default neutral leans with botnav_archetype_style.hpp
// leans + Difficulty v3.2 curve3 + Actual Bot floor exemption!
inline SkillTactDials dials_from_style(const botstyle::TacticalPosStyleSlice& st) noexcept {
    SkillTactDials d{};
#ifdef TACT_MUTANT_STYLE_IGNORES_LEANS
    (void)st;
    d.lowcover = 50; d.corners = 50; d.covpath = 45; d.offangle = 30;
#else
    d.lowcover = std::clamp(st.lowcover_0_100, 0, 100);
    d.corners  = std::clamp(st.corners_0_100, 0, 100);
    d.covpath  = std::clamp(st.covpath_0_100, 0, 100);
    d.offangle = std::clamp(st.offangle_0_100, 0, 100);
#endif
    return d;
}

inline SkillTactDials dials_from_profile_and_arch(
    const botskill::BotSkillProfile& prof,
    std::uint8_t arch_id,
    const botstyle::KitCombatProfile& kit,
    bool is_gremlin_overlay = false) noexcept {
    botstyle::SkillStyleInput sk{};
    sk.reflexes = prof.reflexes;
    sk.aim = prof.aim;
    sk.habits = prof.habits;
    sk.game_sense = prof.game_sense;
    sk.steadiness = prof.steadiness;
    sk.calm_feet = prof.calm_feet;
    sk.never_tilts = prof.never_tilts;
    sk.whiskey_sway = prof.whiskey_sway;
    sk.unfair_override = prof.unfair_override;
    const auto composed = botstyle::compose_combat_style(arch_id, kit, sk, is_gremlin_overlay);
    return dials_from_style(composed.tact);
}

inline bool can_work_vantage_post(const botstyle::TacticalPosStyleSlice& st, float target_dist_u) noexcept {
    return botstyle::can_work_window(st, target_dist_u);
}

// =============================================================================
// Far-Lane Projection for .btc1 Vantages (p2_vantage & open_vantage_prone_holding)
// Prevents close sill window_aim_pos (13-39 u away) from pitching crouched/prone
// bots into the ceiling (-15..-28 deg) or standing bots into the sill (+15..+32 deg).
// =============================================================================

constexpr float kVantageApertureHalfDeg   = 30.0f;
constexpr float kVantageMaxUpPitchDeg     = 15.0f;  // CoD negative pitch up (-15 deg)
constexpr float kVantageMaxDownPitchDeg   = 22.0f;  // CoD positive pitch down (+22 deg)
constexpr float kVantageFallbackProjDistU = 420.0f;
constexpr float kVantageMinLaneProjDistU  = 240.0f;
constexpr float kVantageTargetChestZ      = 52.0f;
constexpr float kVantageHighGroundMinDropU = 80.0f;

struct VantageVisTarget {
    botbtc1::Vec3f center{};
    float          vis_frac = 0.0f;
    float          belief_heat = 0.0f;
};

struct VantageLaneAimIn {
    botbtc1::Vec3f          stand_pos{};
    botbtc1::Vec3f          window_aim_pos{};
    botbtc1::Vec3f          eye{};
    std::uint16_t           post_flags = 0u;
    float                   drop_height_u = 0.0f;
    bool                    hold_crouch = false;
    bool                    fire_allowed = true;
    const VantageVisTarget* vis_targets = nullptr;
    std::size_t             vis_count = 0u;
};

struct VantageLaneAimOut {
    bool           valid = false;
    botbtc1::Vec3f look_pt{};
    bool           used_vis_zone = false;
    bool           ducked_behind_sill = false;
};

template <class ClearWallFn>
inline VantageLaneAimOut compute_vantage_lane_aim(const VantageLaneAimIn& in,
                                                  ClearWallFn&& is_look_clear_of_wall) noexcept {
    VantageLaneAimOut out{};
    if (!std::isfinite(in.eye.x) || !std::isfinite(in.eye.y) || !std::isfinite(in.eye.z) ||
        !std::isfinite(in.window_aim_pos.x) || !std::isfinite(in.window_aim_pos.y) ||
        !std::isfinite(in.window_aim_pos.z)) {
        return out;
    }

#ifdef TACT_MUTANT_VANTAGE_RAW_WINDOW_AIM
    (void)is_look_clear_of_wall;
    out.valid = true;
    out.look_pt = in.window_aim_pos;
    return out;
#else
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kDegToRad = kPi / 180.0f;
    constexpr float kRadToDeg = 180.0f / kPi;

    float dir_x = in.window_aim_pos.x - in.stand_pos.x;
    float dir_y = in.window_aim_pos.y - in.stand_pos.y;
    float dir_len = std::hypot(dir_x, dir_y);
    if (dir_len < 1.0f) {
        dir_x = in.window_aim_pos.x - in.eye.x;
        dir_y = in.window_aim_pos.y - in.eye.y;
        dir_len = std::hypot(dir_x, dir_y);
    }
    if (dir_len < 1.0f || !std::isfinite(dir_len)) {
        return out;
    }
    dir_x /= dir_len;
    dir_y /= dir_len;
    const float dir_yaw_deg = std::atan2(dir_y, dir_x) * kRadToDeg;

    // Ducked behind solid sill (reloading / low-HP duck): hold level at eye.z along outward dir.
    if (in.hold_crouch && !in.fire_allowed) {
        out.valid = true;
        out.ducked_behind_sill = true;
        out.look_pt = botbtc1::Vec3f{
            in.eye.x + dir_x * kVantageFallbackProjDistU,
            in.eye.y + dir_y * kVantageFallbackProjDistU,
            in.eye.z
        };
        return out;
    }

    // Primary: aperture-clamped (+-30 deg), pitch-clamped ([-15 deg, +22 deg]),
    // ray-verified .btc1 vis_zones ordered by belief heat + vis_frac.
    if (in.vis_targets != nullptr && in.vis_count > 0u) {
        constexpr std::size_t kMaxLocalVis = 32u;
        const std::size_t n = (std::min)(in.vis_count, kMaxLocalVis);
        std::array<std::size_t, kMaxLocalVis> order{};
        for (std::size_t i = 0u; i < n; ++i) order[i] = i;
        auto score_of = [&](std::size_t idx) noexcept -> float {
            const auto& vt = in.vis_targets[idx];
            const float heat = std::isfinite(vt.belief_heat) ? (std::max)(0.0f, vt.belief_heat) : 0.0f;
            const float vf = std::isfinite(vt.vis_frac) ? clamp01(vt.vis_frac) : 0.0f;
            return heat * 2.0f + vf;
        };
        for (std::size_t i = 0u; i < n; ++i) {
            for (std::size_t j = i + 1u; j < n; ++j) {
                if (score_of(order[j]) > score_of(order[i])) {
                    const std::size_t tmp = order[i];
                    order[i] = order[j];
                    order[j] = tmp;
                }
            }
        }

        const float tan_up = std::tan(kVantageMaxUpPitchDeg * kDegToRad);
        const float tan_down = std::tan(kVantageMaxDownPitchDeg * kDegToRad);

        for (std::size_t k = 0u; k < n; ++k) {
            const auto& vt = in.vis_targets[order[k]];
            if (!std::isfinite(vt.center.x) || !std::isfinite(vt.center.y) || !std::isfinite(vt.center.z)) {
                continue;
            }
            const float raw_dx = vt.center.x - in.eye.x;
            const float raw_dy = vt.center.y - in.eye.y;
            const float raw_d2 = std::hypot(raw_dx, raw_dy);
            if (raw_d2 < 16.0f) continue;

            const float raw_yaw_deg = std::atan2(raw_dy, raw_dx) * kRadToDeg;
            float delta_deg = std::fmod(raw_yaw_deg - dir_yaw_deg + 180.0f, 360.0f);
            if (delta_deg < 0.0f) delta_deg += 360.0f;
            delta_deg -= 180.0f;

#ifdef TACT_MUTANT_VANTAGE_UNCLAMPED_VIS_ZONE
            const float use_yaw_deg = raw_yaw_deg;
#else
            const float use_yaw_deg = dir_yaw_deg + std::clamp(delta_deg, -kVantageApertureHalfDeg, kVantageApertureHalfDeg);
#endif
            const float use_d2 = (std::max)(raw_d2, kVantageMinLaneProjDistU);
            const float raw_dz = (vt.center.z + kVantageTargetChestZ) - in.eye.z;
            // Scale dz proportionally if projected farther, then clamp strictly inside [-15 deg up, +22 deg down]
            const float scaled_dz = raw_dz * (use_d2 / raw_d2);
            const float clamped_dz = std::clamp(scaled_dz, -use_d2 * tan_down, use_d2 * tan_up);

            const float yr = use_yaw_deg * kDegToRad;
            const botbtc1::Vec3f cand{
                in.eye.x + std::cos(yr) * use_d2,
                in.eye.y + std::sin(yr) * use_d2,
                in.eye.z + clamped_dz
            };
            if (!is_look_clear_of_wall(in.eye, cand)) continue;

            out.valid = true;
            out.used_vis_zone = true;
            out.look_pt = cand;
            return out;
        }
    }

    // Fallback: project 420 u horizontally along outward dir at eye.z
    // (or gentle 0..+10 deg downward pitch on kVantageFlagHighGround with drop_height_u >= 80 u, never upward).
    float fallback_dz = 0.0f;
    if ((in.post_flags & botbtc1::kVantageFlagHighGround) != 0u &&
        std::isfinite(in.drop_height_u) && in.drop_height_u >= kVantageHighGroundMinDropU) {
        const float down_deg = std::clamp(4.0f + (in.drop_height_u - kVantageHighGroundMinDropU) * (6.0f / 160.0f),
                                          0.0f, 10.0f);
        fallback_dz = -kVantageFallbackProjDistU * std::tan(down_deg * kDegToRad);
    }
    out.valid = true;
    out.used_vis_zone = false;
    out.look_pt = botbtc1::Vec3f{
        in.eye.x + dir_x * kVantageFallbackProjDistU,
        in.eye.y + dir_y * kVantageFallbackProjDistU,
        in.eye.z + fallback_dz
    };
    return out;
#endif
}

inline VantageLaneAimOut compute_vantage_lane_aim(const VantageLaneAimIn& in) noexcept {
    return compute_vantage_lane_aim(in, [](const botbtc1::Vec3f&, const botbtc1::Vec3f&) noexcept { return true; });
}

}  // namespace bottact
