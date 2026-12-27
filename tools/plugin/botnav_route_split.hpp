#pragma once
#include "hal/game_traits.hpp"
// Teammates going to the same fight take different ways in.
//
// Pure engine-free logic for teammate route splitting and lobby-chemistry coordination.
//
// Each bot claims its way: the target area and the last 4 areas and exits on the way there. A bot asks for a plan when
// its goal's area changes. If no teammate is on the way to the same fight, the plan is the shortest way over the area
// graph and nothing is steered. Otherwise, the exits and areas its teammates claimed cost
// more, and so do exposed areas. How much the claims count is the bot's cohesion x the lobby chemistry's number. If
// that is under kMinPeerWeight, the bot goes its own way and is never steered.
//
// "The same fight" is the same target area, or one directly next to it. Free-for-all modes never use claims.
//
// A detour never takes longer than the allowed ratio: 1.75 times the shortest way, less when urgent (1.225 times at
// urgency 1), plus 2 s if the shortest way is under 4.5 s. If nothing fits, the bot keeps the shortest way.
//
// Attack roles: with a Role set, its own weights and detour slack replace the default values.
// flank route's. Claims of a lower-ranked kind do not count for a bot: breachers come first, then flankers, then
// support. So a breacher keeps the direct way, and the others go around it.
//
// Plan::steer says the glue should follow Plan::zones: areas off it cost kOffLaneS more to enter. That cannot tell two
// doors between the same two areas apart. Plan::splits_zones says whether the way in differs by area.
#include "botnav_btz.hpp"

#include <array>
#include <cmath>
#include <cstdint>

namespace botroute {

using botnav::btz::BtzGraph;

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr std::uint32_t kMaxZones = botnav::btz::kMaxZones;
constexpr std::uint8_t kNoZone = botnav::btz::kNoZone;
constexpr std::uint16_t kNoExit = 0xFFFFu;
constexpr std::uint32_t kMaxExits = 4096u;  // exits with a higher index are never counted as claimed
constexpr std::uint32_t kMaxSteps = 32u;    // a longer way is neither steered nor claimed
constexpr std::uint32_t kClaimSteps = 4u;

constexpr std::int32_t kClaimMs = 20000;    // an older claim no longer counts
constexpr float kMinPeerWeight = 0.35f;
constexpr float kExitClaim = 1.00f;         // Cost added when a teammate takes this exit (full-path corridor load)
constexpr float kZoneClaim = 0.70f;         // Cost added when a teammate passes through this intermediate area
constexpr float kPeerScale = 1.35f;         // Flank route scale for peer, exposure, and death weights
constexpr float kExposure = 1.35f;
constexpr float kDeathHeat = 0.35f;
constexpr float kJitter = 0.04f;            // breaks exact ties
constexpr float kDetour = 1.75f;            // legacy max_detour_ds() default
constexpr float kDetourUrgency = 0.70f;     // how much of the extra urgency takes away
constexpr float kShortWayDs = 45.0f;
constexpr float kShortWaySlackDs = 20.0f;
constexpr float kClimbPenaltyDs = 35.0f;       // +3.5 s for unneeded upward ladder/catch detours
constexpr float kHighDropPenaltyDs = 45.0f;    // +4.5 s for damaging high drops when avoid_fall_dmg
constexpr float kHazardDetourSlackDs = 80.0f;  // +8.0 s slack when shortest path hits climb/drop hazard
constexpr double kOffLaneS = 2.5;              // seconds, for the route planner's area costs
constexpr std::uint32_t kMaxCorridors = 4u; // K=4 diverse corridor discovery
constexpr float kMidDiversityPenalty = 2.8f;
constexpr float kMaxCorridorJaccard = 0.70f;
constexpr std::uint32_t kParetoMaxLabels = 2u;

enum class Lobby : std::uint8_t { kBalanced, kBlitz, kCrossfire, kPowderKeg, kSiegeBlitz, kSiegeFortress };

// Lobby chemistry coordination multiplier
inline float coord_mult(Lobby lobby) noexcept {
#ifdef ROUTESPLIT_MUTANT_IGNORES_CHEMISTRY
    (void)lobby;
    return 1.45f;
#else
    switch (lobby) {
        case Lobby::kBlitz: return 0.80f;
        case Lobby::kCrossfire: return 1.45f;
        case Lobby::kPowderKeg: return 0.45f;
        case Lobby::kSiegeBlitz: return 1.15f;
        case Lobby::kSiegeFortress: return 1.45f;
        case Lobby::kBalanced: break;
    }
    return 1.0f;
#endif
}

// How likely a bot in this lobby is to flank around
inline float flank_bias(Lobby lobby) noexcept {
    switch (lobby) {
        case Lobby::kBlitz: return 0.95f;
        case Lobby::kCrossfire: return 1.25f;
        case Lobby::kPowderKeg: return 0.75f;
        case Lobby::kSiegeBlitz: return 1.10f;
        case Lobby::kSiegeFortress: return 0.85f;
        case Lobby::kBalanced: break;
    }
    return 1.0f;
}

// Lobby Chemistry v2 coordination multiplier (d-1221-205737-db2d §4.3).
// Keeps legacy coord_mult(Lobby) bit-exact for v1/.bnir replays.
inline float coord_mult_v2(Lobby lobby) noexcept {
#ifdef ROUTESPLIT_MUTANT_IGNORES_CHEMISTRY
    (void)lobby;
    return 1.65f;
#else
    switch (lobby) {
        case Lobby::kBlitz: return 0.85f;
        case Lobby::kCrossfire: return 1.65f;
        case Lobby::kPowderKeg: return 0.35f;
        case Lobby::kSiegeBlitz: return 1.20f;
        case Lobby::kSiegeFortress: return 1.65f;
        case Lobby::kBalanced: break;
    }
    return 1.0f;
#endif
}

// Lobby Chemistry v2 flank bias (d-1221-205737-db2d §4.3).
inline float flank_bias_v2(Lobby lobby) noexcept {
    switch (lobby) {
        case Lobby::kBlitz: return 1.15f;
        case Lobby::kCrossfire: return 1.35f;
        case Lobby::kPowderKeg: return 0.70f;
        case Lobby::kSiegeBlitz: return 1.25f;
        case Lobby::kSiegeFortress: return 0.80f;
        case Lobby::kBalanced: break;
    }
    return 1.0f;
}

inline float coord_mult_for(Lobby lobby, bool chemistry_v2) noexcept {
    return chemistry_v2 ? coord_mult_v2(lobby) : coord_mult(lobby);
}

inline float flank_bias_for(Lobby lobby, bool chemistry_v2) noexcept {
    return chemistry_v2 ? flank_bias_v2(lobby) : flank_bias(lobby);
}

enum class Role : std::uint8_t { kNone, kPress, kFlank, kSlice, kAnticipate };

// In order of rank
enum class Kind : std::uint8_t { kBreacher, kFlanker, kSupport };

struct Weights {
    float exposure = kExposure;
    float peers = kPeerScale;
    float detour = kDetour;
};

// Off-clock detour slack: kPress=1.55, kSlice=1.80, kFlank/kNone=2.00.
inline Weights weights_of(Role role) noexcept {
    switch (role) {
        case Role::kPress: return Weights{0.20f, 0.95f, 1.55f};
        case Role::kSlice: return Weights{0.90f, 0.95f, 1.80f};
        case Role::kAnticipate: return Weights{1.05f, 0.95f, 1.45f};
        case Role::kFlank:
        case Role::kNone: break;
    }
    return Weights{kExposure, kPeerScale, 2.00f};
}

// Teammates on the way to the same fight, and how many of them press it
struct Fight {
    std::uint32_t peers = 0u;
    std::uint32_t press = 0u;
};

// Tunable 0%-100% Route & Flank Spread curve (bots_route_spread; default 50 = exact MW3 parity).
struct SpreadConfig {
    bool  enabled            = true;
    float peer_mult          = 1.0f;
    float detour_excess_mult = 1.0f;
    float off_lane_mult      = 1.0f;
    float variety_scale      = 1.0f;
    float variety_bonus      = 0.0f;
    float flank_bias_mult    = 1.0f;
    float extra_flank_share  = 0.0f;
};

inline SpreadConfig spread_config(int pct) noexcept {
    if (pct < 0) pct = 50;
    if (pct > 100) pct = 100;
    SpreadConfig c{};
    if (pct == 0) {
        c.enabled = false;
        c.peer_mult = 0.0f;
        c.detour_excess_mult = 0.0f;
        c.off_lane_mult = 0.0f;
        c.variety_scale = 0.0f;
        c.variety_bonus = 0.0f;
        c.flank_bias_mult = 0.0f;
        c.extra_flank_share = 0.0f;
        return c;
    }
    if (pct == 50) {
        return c;  // Exact 1.0f multipliers & 0.0f bonuses -> 100% bit-for-bit MW3 parity
    }
    if (pct < 50) {
        const float t = static_cast<float>(pct) / 50.0f;
        c.peer_mult = t;
        c.detour_excess_mult = t;
        c.off_lane_mult = t;
        c.variety_scale = t;
        c.variety_bonus = 0.0f;
        c.flank_bias_mult = 0.60f + 0.40f * t;
        c.extra_flank_share = 0.0f;
        return c;
    }
    const float hi = static_cast<float>(pct - 50) / 50.0f;
    c.peer_mult = 1.0f + 1.40f * hi;
    c.detour_excess_mult = 1.0f + 0.90f * hi;
    c.off_lane_mult = 1.0f + 0.85f * hi;
    c.variety_scale = 1.0f;
    c.variety_bonus = 0.45f * hi;
    c.flank_bias_mult = 1.0f + 0.80f * hi;
    c.extra_flank_share = hi;
    return c;
}

// Role selection (the brain's own candidate handles anticipate waits). w is cohesion x the lobby's
// coord_mult(); flank is the bot's own liking for it x flank_bias().
// Optional spread_pct (0..100, default 50) and urgency (>= 0.85 skips extra_flank_share).
inline Role choose_role(Kind kind, const Fight& fight, float w, float flank,
                        int spread_pct = 50, float urgency = 0.3f) noexcept {
    const SpreadConfig sc = spread_config(spread_pct);
    if (!sc.enabled) {
        return kind == Kind::kBreacher ? Role::kPress : Role::kSlice;
    }
    const float eff_flank = (sc.flank_bias_mult == 1.0f) ? flank : (flank * sc.flank_bias_mult);
    if (w >= kMinPeerWeight) {
        if (kind == Kind::kFlanker && (fight.press > 0u || eff_flank >= 0.55f)) return Role::kFlank;
        if (kind == Kind::kSupport && fight.peers >= 2u && eff_flank >= 0.45f) return Role::kFlank;
        if (urgency < 0.85f && sc.extra_flank_share > 0.0f) {
            const int clamped_pct = (spread_pct > 100) ? 100 : spread_pct;
            if (clamped_pct >= 70 && kind == Kind::kSupport && fight.peers >= 1u) return Role::kFlank;
            if (clamped_pct >= 90 && kind == Kind::kBreacher && fight.press >= 2u) return Role::kFlank;
        }
    }
    return kind == Kind::kBreacher ? Role::kPress : Role::kSlice;
}

struct Claim {
    bool live = false;
    Role role = Role::kNone;
    Kind kind = Kind::kBreacher;
    int team = 0;
    std::uint8_t target = kNoZone;
    std::uint8_t n = 0u;  // Full planned path length (zones[0..n-1], exits[0..n-2])
    std::array<std::uint8_t, kMaxSteps> zones{};
    std::array<std::uint16_t, kMaxSteps> exits{};
    std::int32_t t_ms = 0;
};

struct Request {
    int bot = -1;
    int team = 0;                  // 1 axis, 2 allies
    bool teambased = true;
    std::uint8_t start = kNoZone;
    std::uint8_t target = kNoZone;
    float cohesion = 0.0f;         // 0 to 1, the bot's own
    float coord = 1.0f;            // coord_mult()
    float urgency = 0.3f;          // 0 (a relaxed hunt) to 1 (a defuse)
    Role role = Role::kNone;       // kNone: no roles
    Kind kind = Kind::kBreacher;   // only with a role
    const float* death_heat = nullptr;  // per area, 0 to 1+, or null
    const std::uint8_t* exposure_mask = nullptr;  // optional per-zone 0/1 gate (0 = open outdoor ground penalty-free)
    // Cached 4 Hz belief exposure & Game-Sense-scaled zone killbox weight
    const float* watch_exposure = nullptr;        // per zone [0..1] from BeliefEngine::exposure_array(ctx, now_ms)
    float        zone_death_weight = 0.0f;        // Game-Sense scaled zone killbox weight (0 = legacy kDeathHeat parity)
    // Per-BTZ-exit Entry-Doorway Killbox heat + Game-Sense weight + optional extra zone cost
    const float* exit_death_heat = nullptr;       // per BTZ exit_id (0..exit_death_len-1), active entry killbox weight
    std::size_t  exit_death_len  = 0u;
    float        exit_death_weight = 0.0f;        // Game-Sense scaled seconds per unit exit killbox (0 = legacy off)
    const float* extra_zone_cost = nullptr;       // optional per-zone additive multiplier (e.g. indoor tunnel -0.15f)
    // K=4 corridor diversity temperature & 25 s corridor attrition memory
    float        variety_temp = 0.0f;             // 0.0 = tight/deterministic, 0.45 = roam/FFA, 0.30 = non-urgent obj/S&D
    const float* attrition_heat = nullptr;        // per zone [0..4] from BeliefEngine::attrition_array(ctx)
    float        attrition_weight = 0.0f;         // Game-Sense scaled attrition multiplier (curve3(gs, 0.25, 0.55, 0.90))
    bool         penalize_unneeded_climbs = false;// penalize upward ladder/catch detours above target floor
    bool         avoid_fall_dmg = false;          // penalize >=128 u non-walk drops (wounded or recent climb)
    bool         anti_dhl = false;                // Proposal D+: dynamic lane-adaptive free travel window + 3D spatial tube
    bool         no_calm_backtrack = false;       // d-1222-101324-1cab: forbid calm backward route-split steps & via_zones
    bool         direct_calm_sprint = false;      // d-1222-101324-1cab: uncontested opening home cappers sprint direct when calm
    int          spread_pct = 50;                 // bots_route_spread (0..100, default 50 = exact MW3 parity)
    std::uint64_t seed = 1u;
    std::int32_t now_ms = 0;
};

struct Plan {
    bool ok = false;                              // a way exists, and it fits in zones
    bool steer = false;                           // it is not the shortest way: follow zones
    bool splits_zones = false;                    // it enters the target from another area than the shortest way
    std::uint32_t peers = 0u;                     // teammates on the way to the same fight
    std::uint32_t n = 0u;
    std::array<std::uint8_t, kMaxSteps> zones{};  // from start to target
    std::array<std::uint16_t, kMaxSteps> exits{}; // exits[i] leads from zones[i] to zones[i + 1]
    std::uint16_t entry = kNoExit;                // the exit into the target
    std::uint16_t short_entry = kNoExit;          // the same on the shortest way
    std::uint8_t via_zone = kNoZone;              // Proposal D+: peak-offset intermediate side-lane Via-Gate zone
    std::uint16_t via_exit = kNoExit;             // Proposal D+: forward outgoing portal from via_zone -> next zone
    float short_ds = 0.0f;
    float lane_ds = 0.0f;
    float max_ds = 0.0f;                          // the detour limit
    double off_lane_s = kOffLaneS;                // scaled off-lane penalty used by area_extra_s()

    bool on_lane(std::uint8_t zone) const noexcept {
        for (std::uint32_t i = 0; i < n; ++i) {
            if (zones[i] == zone) return true;
        }
        return false;
    }

    bool matches_goal_zone(std::uint8_t gz) const noexcept {
        if (n == 0u || gz == kNoZone) return false;
        if (gz == zones[n - 1u]) return true;
        if (via_zone != kNoZone) {
            if (gz == via_zone) return true;
            for (std::uint32_t i = 1u; i + 1u < n; ++i) {
                if (zones[i] == via_zone && zones[i + 1u] == gz) return true;
            }
        }
        return false;
    }
};

// Extra seconds for the route planner to enter this area while the plan steers. Never negative, so its search stays
// exact. An area that belongs to no zone costs nothing extra. Scales by clamped area crossing time so polygon
// subdivision cannot inflate an off-lane zone's penalty.
inline double area_extra_s(const BtzGraph& g, const Plan& p, std::uint32_t area,
                           double cross_s_area) noexcept {
    if (!p.steer) return 0.0;
    const std::uint8_t z = g.zone_of_area(area);
    if (z == kNoZone || p.on_lane(z)) return 0.0;
    const double off = (std::isfinite(p.off_lane_s) && p.off_lane_s >= 0.0) ? p.off_lane_s : kOffLaneS;
#ifdef ROUTESPLIT_MUTANT_FLAT_OFFLANE_AREA_PENALTY
    (void)cross_s_area;
    return off;
#else
    const double s = std::isfinite(cross_s_area)
        ? (cross_s_area < 0.15 ? 0.15 : (cross_s_area > 1.50 ? 1.50 : cross_s_area))
        : 1.0;
    return off * s;
#endif
}

inline double area_extra_s(const BtzGraph& g, const Plan& p, std::uint32_t area) noexcept {
    return area_extra_s(g, p, area, 1.0);
}

inline float max_detour_ds(float short_ds, float urgency, float detour = kDetour) noexcept {
#ifdef ROUTESPLIT_MUTANT_NO_DETOUR_LIMIT
    (void)urgency;
    (void)detour;
    return short_ds * 10.0f;
#else
    const float u = urgency < 0.0f ? 0.0f : (urgency > 1.0f ? 1.0f : urgency);
    return short_ds * (1.0f + (detour - 1.0f) * (1.0f - kDetourUrgency * u)) +
           (short_ds < kShortWayDs ? kShortWaySlackDs : 0.0f);
#endif
}

class Splitter {
public:
    // The way for this bot. It does not claim it: call claim() with the plan if the bot takes it.
    Plan plan(const BtzGraph& g, const Request& r) noexcept {
        Plan best{};
        const std::uint32_t nz = g.zone_count();
        if (!valid(r.bot) || !g.loaded() || nz > kMaxZones || r.start >= nz || r.target >= nz || r.start == r.target ||
            !(std::isfinite(r.cohesion) && std::isfinite(r.coord) && std::isfinite(r.urgency))) {
            return best;
        }
        SearchWork work;
        const auto one = [](std::uint8_t, std::uint16_t, const botnav::btz::BtzExitDisk*, float&) noexcept {
            return 1.0f;
        };
        int shortest_lbl = -1;
        const std::uint16_t sp_ds = g.walk_time_ds(r.start, r.target);
        const float sp_bound = (sp_ds < 65000u) ? (static_cast<float>(sp_ds) + 1.0f) : 1e9f;
        bool got_short = search(g, r.start, r.target, sp_bound, one, work, shortest_lbl, false);
        if (!got_short && sp_bound < 1e8f) {
            got_short = search(g, r.start, r.target, 1e9f, one, work, shortest_lbl, false);
        }
        if (!got_short || !take(g, r, work, shortest_lbl, best)) return best;
        best.short_ds = best.lane_ds;
        best.short_entry = best.entry;
        const SpreadConfig sc = spread_config(r.spread_pct);
        best.off_lane_s = kOffLaneS * static_cast<double>(sc.off_lane_mult);
        if (!sc.enabled) {
            best.max_ds = best.short_ds;
            best.steer = false;
            return best;
        }
        const Weights wt = weights_of(r.role);

        // Inspect shortest path for active Entry-Doorway Killbox, exposure, or corridor load
        // zone killbox, 25 s corridor attrition, live watch exposure, or extra zone cost.
        bool path_hits_danger = false;
        bool path_hits_mid_danger = false;
        bool path_hits_hot_exit = false;
        bool path_hits_hot_zone = false;
        bool path_hits_extra_zone = false;
        bool path_hits_hazard = false;
        bool has_any_extra_zone = false;
        if (r.extra_zone_cost) {
            for (std::uint32_t zi = 0u; zi < nz; ++zi) {
                if (std::fabs(r.extra_zone_cost[zi]) > 1e-4f) {
                    has_any_extra_zone = true;
                    break;
                }
            }
        }
        for (std::uint32_t i = 0u; i + 1u < best.n; ++i) {
            const std::uint8_t fz = best.zones[i];
            const std::uint16_t eid = best.exits[i];
            const std::uint8_t tz = best.zones[i + 1u];
            const bool is_mid = (i + 2u < best.n);
            const auto* fzd = g.zone(fz);
            const auto fsl = g.exit_slice(fz);
            if (fzd && eid >= fzd->exit_start && static_cast<std::size_t>(eid - fzd->exit_start) < fsl.second) {
                if (exit_hazard_ds(g, r, fsl.first[eid - fzd->exit_start]) > 0.0f) {
                    path_hits_danger = true;
                    path_hits_mid_danger = true;
                    path_hits_hazard = true;
                }
            }
            const float eh = (r.exit_death_heat && eid < r.exit_death_len) ? r.exit_death_heat[eid] : 0.0f;
            const float raw_kb = (r.death_heat && tz < nz && r.death_heat[tz] > 0.0f) ? r.death_heat[tz] : 0.0f;
            const float zh = clamp01(raw_kb);
            const float we = (r.watch_exposure && tz < nz) ? clamp01(r.watch_exposure[tz]) : 0.0f;
            const float ez = (r.extra_zone_cost && tz < nz) ? r.extra_zone_cost[tz] : 0.0f;
            const float raw_att = (r.attrition_heat && tz < nz && r.attrition_heat[tz] > 0.0f) ? r.attrition_heat[tz] : 0.0f;
            if ((eh > 0.15f && r.exit_death_weight > 0.0f) || zh > 0.15f || ez > 0.15f ||
                (is_mid && we >= 0.25f)) {
                path_hits_danger = true;
            }
            if ((eh > 0.15f && r.exit_death_weight > 0.0f) ||
                (is_mid && (zh > 0.15f || we >= 0.25f || ez > 0.15f))) {
                path_hits_mid_danger = true;
            }
#ifndef ROUTESPLIT_MUTANT_IGNORES_ATTRITION
            if (is_mid && raw_att >= 0.40f && r.attrition_weight > 0.0f) {
                path_hits_danger = true;
                path_hits_mid_danger = true;
            }
            if (is_mid && raw_att >= 1.5f && r.attrition_weight > 0.0f) {
                path_hits_hot_zone = true;
            }
#else
            (void)raw_att;
#endif
            if (eh >= 0.40f && r.exit_death_weight > 0.0f) {
                path_hits_hot_exit = true;
            }
#ifndef ROUTESPLIT_MUTANT_W2_IGNORES_WATCH_AND_ZONE_KB
            if (is_mid && ((raw_kb >= 1.0f && r.zone_death_weight > 0.0f) || we >= 0.55f)) {
                path_hits_hot_zone = true;
            }
#endif
            if (ez > 0.15f) {
                path_hits_extra_zone = true;
            }
        }
        if (r.direct_calm_sprint && !path_hits_mid_danger) {
            best.max_ds = best.short_ds;
            best.steer = false;
            return best;
        }
        auto scale_detour = [&](float base) noexcept -> float {
            return (sc.detour_excess_mult == 1.0f) ? base : (1.0f + (base - 1.0f) * sc.detour_excess_mult);
        };
        float eff_detour = scale_detour(wt.detour);
        const float hot_press_floor = scale_detour(1.70f);
        const float hot_other_floor = scale_detour(2.25f);
#ifdef ROUTESPLIT_MUTANT_EXTRA_ZONE_NO_WIDE_DETOUR
        (void)path_hits_extra_zone;
        if (r.urgency < 0.90f && (path_hits_hot_exit || path_hits_hot_zone)) {
            if (path_hits_hot_zone) {
                if (r.role == Role::kPress) {
                    if (eff_detour < hot_press_floor) eff_detour = hot_press_floor;
                } else if (eff_detour < hot_other_floor) {
                    eff_detour = hot_other_floor;
                }
            } else if (r.role == Role::kPress && eff_detour < hot_press_floor) eff_detour = hot_press_floor;
            else if (eff_detour < hot_other_floor) eff_detour = hot_other_floor;
        }
#else
        if (r.urgency < 0.90f && (path_hits_hot_exit || path_hits_hot_zone || path_hits_extra_zone)) {
            if (path_hits_extra_zone || path_hits_hot_zone) {
                if (r.role == Role::kPress) {
                    if (eff_detour < hot_press_floor) eff_detour = hot_press_floor;
                } else if (eff_detour < hot_other_floor) {
                    eff_detour = hot_other_floor;
                }
            } else if (r.role == Role::kPress) {
                if (eff_detour < hot_press_floor) eff_detour = hot_press_floor;
            } else if (eff_detour < hot_other_floor) {
                eff_detour = hot_other_floor;
            }
        }
#endif
        const bool anti_dhl_on = r.anti_dhl && sc.enabled && (r.urgency < 0.85f);
        const int clamped_pct = (r.spread_pct < 0) ? 50 : ((r.spread_pct > 100) ? 100 : r.spread_pct);
        const float sc_window_scale = (clamped_pct <= 50)
            ? (static_cast<float>(clamped_pct) / 50.0f)
            : (1.0f + 0.65f * (static_cast<float>(clamped_pct - 50) / 50.0f));
#ifndef ROUTESPLIT_MUTANT_HAZARD_NO_DETOUR_SLACK
        if (path_hits_hazard && eff_detour < 2.25f) {
            eff_detour = 2.25f;
        }
        best.max_ds = max_detour_ds(best.short_ds, r.urgency, eff_detour) +
                      (path_hits_hazard ? kHazardDetourSlackDs : 0.0f);
#else
        (void)path_hits_hazard;
        best.max_ds = max_detour_ds(best.short_ds, r.urgency, eff_detour);
#endif
#ifndef ROUTESPLIT_MUTANT_NO_DETOUR_LIMIT
        if (anti_dhl_on) {
            // Dynamic trip-proportional detour ceiling (+5.5 s..+22.0 s, capped 2.35x on tiny sprints).
            float anti_excess = best.short_ds * (1.05f * sc.detour_excess_mult);
            const float floor_excess = 55.0f * sc_window_scale;
            if (anti_excess < floor_excess) anti_excess = floor_excess;
            const float tiny_cap = 1.35f * best.short_ds;
            if (anti_excess > tiny_cap) anti_excess = tiny_cap;
            const float giant_cap = 220.0f * (sc_window_scale > 1.0f ? sc_window_scale : 1.0f);
            if (anti_excess > giant_cap) anti_excess = giant_cap;
            const float anti_max_ds = best.short_ds + anti_excess;
            if (anti_max_ds > best.max_ds) best.max_ds = anti_max_ds;
        }
#endif

        best.peers = count_claims(g, r);
        const float w = r.cohesion * r.coord;
#ifdef ROUTESPLIT_MUTANT_VARIETY_ON_URGENT_CLOCK
        float eff_temp = (r.variety_temp > 0.0f) ? r.variety_temp : 0.0f;
#elif defined(ROUTESPLIT_MUTANT_NO_K4_DIVERSE_VARIETY)
        float eff_temp = 0.0f;
#else
        float eff_temp = (r.urgency >= 0.85f) ? 0.0f : ((r.variety_temp > 0.0f) ? r.variety_temp : 0.0f);
        if (anti_dhl_on) {
            const float min_anti_temp = 0.22f * sc.variety_scale;
            if (eff_temp < min_anti_temp) eff_temp = min_anti_temp;
            // Cap Softmax temp at 0.35 in Anti-DHL so high bots_route_spread (100%) lets stronger
            // peer repulsion & wider detour windows steer MORE bots instead of flattening back onto cand[0]!
            if (eff_temp > 0.35f) eff_temp = 0.35f;
        }
#endif
#ifdef ROUTESPLIT_MUTANT_SKIPS_DANGER_WHEN_ALONE
        if (best.peers == 0u || w < kMinPeerWeight) return best;
#else
        const bool peer_steer = (best.peers > 0u && w >= kMinPeerWeight);
        const bool run_alt = peer_steer || path_hits_danger || has_any_extra_zone ||
                             (r.role == Role::kFlank) || (eff_temp > 0.0f);
        if (!run_alt) return best;
#endif
        const float eff_w = (w >= kMinPeerWeight) ? w : 0.0f;
        float z_base[kMaxZones];
        for (std::uint32_t to_i = 0u; to_i < nz; ++to_i) {
            const std::uint8_t to = static_cast<std::uint8_t>(to_i);
            const float raw_kb = (r.death_heat && r.death_heat[to] > 0.0f) ? r.death_heat[to] : 0.0f;
#ifdef ROUTESPLIT_MUTANT_W2_IGNORES_WATCH_AND_ZONE_KB
            const float zone_kb_term = kDeathHeat * clamp01(raw_kb);
            const float eff_vis = g.threat_vis_frac(to, r.target);
#else
            const float zone_kb_term = (r.zone_death_weight > 0.0f)
                                           ? (((raw_kb > 2.5f) ? 2.5f : raw_kb) * r.zone_death_weight)
                                           : (kDeathHeat * clamp01(raw_kb));
            const float tv = g.threat_vis_frac(to, r.target);
            const float we = (r.watch_exposure && to != r.target) ? clamp01(r.watch_exposure[to]) : 0.0f;
            const float eff_vis = (we > tv) ? we : tv;
#endif
#ifdef ROUTESPLIT_MUTANT_IGNORES_ATTRITION
            const float att_term = 0.0f;
#else
            const float raw_att = (r.attrition_heat && to != r.target && r.attrition_heat[to] > 0.0f)
                                      ? r.attrition_heat[to]
                                      : 0.0f;
            const float att_term = (raw_att > 0.0f && r.attrition_weight > 0.0f)
                                       ? (((raw_att > 4.0f) ? 4.0f : raw_att) * r.attrition_weight)
                                       : 0.0f;
#endif
#ifdef ROUTESPLIT_MUTANT_REV35_NO_NEGATIVE_EXTRA_ZONE
            const float raw_ez = r.extra_zone_cost ? r.extra_zone_cost[to] : 0.0f;
            const float z_extra = (raw_ez > 0.0f) ? ((raw_ez > 10.0f) ? 10.0f : raw_ez) : 0.0f;
#else
            // Signed extra_zone_cost clamped [-0.20, 10.0] keeps edge multiplier >= 0.80 (strictly admissible)
            // while supporting a 15% indoor-tunnel routing discount (-0.15f) for outer-wing wraps!
            const float raw_ez = r.extra_zone_cost ? r.extra_zone_cost[to] : 0.0f;
            const float z_extra = (raw_ez < -0.20f) ? -0.20f : ((raw_ez > 10.0f) ? 10.0f : raw_ez);
#endif
#ifdef ROUTESPLIT_MUTANT_IGNORES_EXPOSURE_MASK
            const float exp_term = wt.exposure * eff_vis;
#else
            const bool apply_exp = (!r.exposure_mask || r.exposure_mask[to] != 0u);
            const float exp_term = apply_exp ? (wt.exposure * eff_vis) : 0.0f;
#endif
            z_base[to] = 1.0f + exp_term + zone_kb_term + att_term + z_extra;
        }
        const float peer_w = (sc.peer_mult == 1.0f) ? (wt.peers * eff_w) : (wt.peers * eff_w * sc.peer_mult);
        const std::uint64_t bot_seed = r.seed ^ (static_cast<std::uint64_t>(r.bot) << 32);
        const auto base_cost = [&](std::uint8_t to, std::uint16_t exit,
                                   const botnav::btz::BtzExitDisk* ex, float& add_ds) noexcept {
            add_ds = 0.0f;
            float load = exit < kMaxExits ? exit_load_[exit] : 0.0f;
            if (anti_dhl_on) {
                if (to != r.start && to != r.target && zone_load_[to] > load) load = zone_load_[to];
            } else if (load <= 0.0f && to != r.start && to != r.target) {
                load = zone_load_[to];
            }
#ifndef ROUTESPLIT_MUTANT_IGNORES_EXIT_KILLBOX
            if (r.exit_death_heat && exit < r.exit_death_len && r.exit_death_weight > 0.0f) {
                const float eh = r.exit_death_heat[exit];
                if (eh > 0.0f) {
                    const float capped = (eh > 2.0f) ? 2.0f : eh;
                    add_ds = 10.0f * r.exit_death_weight * capped;  // deciseconds (10 ds = 1.0 s)
                }
            }
#endif
            if (ex != nullptr) {
                add_ds += exit_hazard_ds(g, r, *ex);
            }
            return z_base[to] + peer_w * load + kJitter * unit(bot_seed ^ exit);
        };

        struct CandCostParts {
            float total = 0.0f;
            float travel_ds = 0.0f;
            float risk_ds = 0.0f;
            float add_ds = 0.0f;
        };
        auto eval_true_cost_parts = [&](const Plan& p) noexcept -> CandCostParts {
            CandCostParts cp{};
            for (std::uint32_t i = 0u; i + 1u < p.n; ++i) {
                const std::uint8_t u = p.zones[i];
                const std::uint8_t v = p.zones[i + 1u];
                const std::uint16_t eid = p.exits[i];
                const auto* uz = g.zone(u);
                const auto ex = g.exit_slice(u);
                float t = 0.0f;
                const botnav::btz::BtzExitDisk* ex_ptr = nullptr;
                if (uz && eid >= uz->exit_start && static_cast<std::size_t>(eid - uz->exit_start) < ex.second) {
                    ex_ptr = &ex.first[eid - uz->exit_start];
                    t = static_cast<float>(ex_ptr->travel_ds);
                }
                float add_ds = 0.0f;
                const float mult = base_cost(v, eid, ex_ptr, add_ds);
                cp.travel_ds += t;
                cp.risk_ds += t * (mult - 1.0f);
                cp.add_ds += add_ds;
                cp.total += t * mult + add_ds;
            }
            return cp;
        };

        auto mid_jaccard = [](const Plan& a, const Plan& b) noexcept -> float {
            const std::uint32_t an = (a.n > 2u) ? (a.n - 2u) : 0u;
            const std::uint32_t bn = (b.n > 2u) ? (b.n - 2u) : 0u;
            if (an == 0u && bn == 0u) return (a.entry == b.entry) ? 1.0f : 0.0f;
            if (an == 0u || bn == 0u) return 0.0f;
            std::uint32_t inter = 0u;
            for (std::uint32_t i = 0u; i < an; ++i) {
                const std::uint8_t za = a.zones[1u + i];
                for (std::uint32_t j = 0u; j < bn; ++j) {
                    if (b.zones[1u + j] == za) {
                        ++inter;
                        break;
                    }
                }
            }
            const std::uint32_t uni = an + bn - inter;
            return (uni > 0u) ? (static_cast<float>(inter) / static_cast<float>(uni)) : 1.0f;
        };

        auto spatial_mid_overlap = [&](const Plan& a, const Plan& b) noexcept -> float {
            const std::uint32_t an = (a.n > 2u) ? (a.n - 2u) : 0u;
            const std::uint32_t bn = (b.n > 2u) ? (b.n - 2u) : 0u;
            if (an == 0u && bn == 0u) return (a.entry == b.entry) ? 1.0f : 0.0f;
            if (an == 0u || bn == 0u) return 0.0f;
            auto near_any = [&](const Plan& src, std::uint32_t sn, const Plan& dst, std::uint32_t dn) noexcept -> float {
                constexpr float kSepR2 = 340.0f * 340.0f;
                constexpr float kSepDz = 96.0f;
                std::uint32_t hit = 0u;
                for (std::uint32_t i = 0u; i < sn; ++i) {
                    const std::uint8_t za = src.zones[1u + i];
                    const auto* zda = g.zone(za);
                    bool close = false;
                    for (std::uint32_t j = 0u; j < dn; ++j) {
                        const std::uint8_t zb = dst.zones[1u + j];
                        if (za == zb) {
                            close = true;
                            break;
                        }
                        const auto* zdb = g.zone(zb);
                        if (!zda || !zdb) continue;
                        if (std::fabs(zda->center[2] - zdb->center[2]) > kSepDz) continue;
                        const float dx = zda->center[0] - zdb->center[0];
                        const float dy = zda->center[1] - zdb->center[1];
                        if (dx * dx + dy * dy <= kSepR2) {
                            close = true;
                            break;
                        }
                    }
                    if (close) ++hit;
                }
                return static_cast<float>(hit) / static_cast<float>(sn);
            };
            const float oa = near_any(a, an, b, bn);
            const float ob = near_any(b, bn, a, an);
            return (oa > ob) ? oa : ob;
        };

#ifdef ROUTESPLIT_MUTANT_POISONS_SPAWN_APRON
        const std::uint32_t k_passes = (eff_temp > 0.0f) ? 3u : 1u;
#else
        const std::uint32_t k_passes = (eff_temp > 0.0f) ? kMaxCorridors : 1u;
#endif
        float div_pen[kMaxZones];
        for (std::uint32_t i = 0u; i < nz; ++i) div_pen[i] = 0.0f;
        Plan cands[kMaxCorridors];
        float cand_cost[kMaxCorridors];
        CandCostParts cand_parts[kMaxCorridors];
        std::uint32_t n_cands = 0u;

        const auto cost_with_div = [&](std::uint8_t to, std::uint16_t exit,
                                       const botnav::btz::BtzExitDisk* ex, float& add_ds) noexcept {
            const float bc = base_cost(to, exit, ex, add_ds);
            const float dp = (to < nz && to != r.start && to != r.target) ? div_pen[to] : 0.0f;
            return bc + dp;
        };

        const float h_scale = has_any_extra_zone ? 0.80f : 1.0f;
        float zcx[kMaxZones];
        float zcy[kMaxZones];
        float zcz[kMaxZones];
        if (anti_dhl_on) {
            for (std::uint32_t zi = 0u; zi < nz; ++zi) {
                const auto* zd = g.zone(static_cast<std::uint8_t>(zi));
                if (zd) {
                    zcx[zi] = zd->center[0];
                    zcy[zi] = zd->center[1];
                    zcz[zi] = zd->center[2];
                } else {
                    zcx[zi] = zcy[zi] = zcz[zi] = 0.0f;
                }
            }
        }
        const bool enforce_calm_fwd =
#ifdef ROUTESPLIT_MUTANT_CALM_ALLOWS_BACKTRACK
            false;
#else
            (r.no_calm_backtrack && !path_hits_mid_danger);
#endif
        const float calm_max_rem_ds = enforce_calm_fwd ? (best.short_ds + 5.0f) : kFar;
        for (std::uint32_t pass = 0u; pass < k_passes; ++pass) {
            if (anti_dhl_on && nz > 128u && n_cands >= 3u) break;
            Plan cand{};
            int cand_lbl = -1;
            const bool use_pareto =
#ifdef ROUTESPLIT_MUTANT_POISONS_SPAWN_APRON
                false;
#else
                (pass > 0u) && (!anti_dhl_on || nz <= 128u);
#endif
            if (!search(g, r.start, r.target, best.max_ds, cost_with_div, work, cand_lbl, use_pareto, h_scale,
                        enforce_calm_fwd, calm_max_rem_ds) ||
                !take(g, r, work, cand_lbl, cand) || cand.lane_ds > best.max_ds) {
                break;
            }
            bool distinct = true;
            for (std::uint32_t j = 0u; j < n_cands; ++j) {
                const bool dup = anti_dhl_on
                    ? (spatial_mid_overlap(cand, cands[j]) > 0.55f)
                    : (mid_jaccard(cand, cands[j]) > kMaxCorridorJaccard);
                if (dup) {
                    distinct = false;
                    break;
                }
            }
            if (distinct && n_cands < kMaxCorridors) {
                cands[n_cands] = cand;
                cand_parts[n_cands] = eval_true_cost_parts(cand);
                cand_cost[n_cands] = cand_parts[n_cands].total;
                ++n_cands;
            }
            if (anti_dhl_on && nz > 128u && n_cands >= 3u) break;
            if (pass + 1u < k_passes && cand.n > 2u) {
                const std::uint32_t mid_n = cand.n - 2u;
#ifdef ROUTESPLIT_MUTANT_POISONS_SPAWN_APRON
                // Negative mutant: poisons shared spawn apron & target doorway with +5.0!
                for (std::uint32_t k = 0u; k < mid_n; ++k) {
                    div_pen[cand.zones[1u + k]] += 5.0f;
                }
#else
                // Penalize ONLY middle ~60% (lo=mid_n/5, hi=mid_n-lo), never spawn apron or target door!
                const std::uint32_t raw_lo = mid_n / 5u;
                const std::uint32_t lo = (mid_n >= 3u && raw_lo == 0u) ? 1u : raw_lo;
                const std::uint32_t hi = (mid_n >= 3u && raw_lo == 0u) ? (mid_n - 1u) : (mid_n - raw_lo);
                if (anti_dhl_on) {
                    // 380 u (|dz| <= 96 u) 3D spatial-tube diversity across middle 60% (capped per pass so WaW
                    // 254-micro-zone streets never over-penalize, and spawn apron / target door stay untouched).
                    float tube_add[kMaxZones];
                    for (std::uint32_t zi = 0u; zi < nz; ++zi) tube_add[zi] = 0.0f;
                    const std::uint8_t apron_z = (lo >= 1u) ? cand.zones[1u] : kNoZone;
                    const std::uint8_t door_z = (hi < mid_n) ? cand.zones[cand.n - 2u] : kNoZone;
                    constexpr float kTubeR = 380.0f;
                    constexpr float kTubeR2 = kTubeR * kTubeR;
                    constexpr float kTubeDz = 96.0f;
                    for (std::uint32_t k = lo; k < hi; ++k) {
                        const std::uint8_t cz = cand.zones[1u + k];
                        if (cz >= nz) continue;
                        if (kMidDiversityPenalty > tube_add[cz]) tube_add[cz] = kMidDiversityPenalty;
                        const float cx = zcx[cz], cy = zcy[cz], cz_z = zcz[cz];
                        for (std::uint32_t oz = 0u; oz < nz; ++oz) {
                            if (oz == cz || oz == r.start || oz == r.target ||
                                oz == apron_z || oz == door_z) {
                                continue;
                            }
                            if (std::fabs(zcz[oz] - cz_z) > kTubeDz) continue;
                            const float dx = zcx[oz] - cx;
                            if (std::fabs(dx) >= kTubeR) continue;
                            const float dy = zcy[oz] - cy;
                            if (std::fabs(dy) >= kTubeR) continue;
                            const float d2 = dx * dx + dy * dy;
                            if (d2 >= kTubeR2) continue;
                            const float decay = 1.0f - (d2 * (1.0f / kTubeR2));
                            const float pen = kMidDiversityPenalty * (0.45f + 0.55f * decay);
                            if (pen > tube_add[oz]) tube_add[oz] = pen;
                        }
                    }
                    for (std::uint32_t zi = 0u; zi < nz; ++zi) {
                        div_pen[zi] += tube_add[zi];
                    }
                } else {
                    for (std::uint32_t k = lo; k < hi; ++k) {
                        div_pen[cand.zones[1u + k]] += kMidDiversityPenalty;
                    }
                }
#endif
            }
        }

        if (n_cands == 0u) return best;

        if (anti_dhl_on && n_cands > 1u && eff_temp > 0.0f) {
            // Lane-Adaptive Free Travel Window (deadband_ds) WITH exact Softmax normalization:
            // Keep eff_travel_ds >= short_ds (so denom never collapses on quiet maps) AND scale integrated
            // per-second exposure/peer/risk terms by eff_travel_ds / max(lane_ds, 1.0f) so an 8 s direct lane
            // and a 13.5 s outer lane with identical per-second density score identically!
            float second_lane_ds = best.short_ds;
            for (std::uint32_t i = 0u; i < n_cands; ++i) {
                if (cands[i].lane_ds > best.short_ds + 1.0f) {
                    if (second_lane_ds <= best.short_ds + 1.0f || cands[i].lane_ds < second_lane_ds) {
                        second_lane_ds = cands[i].lane_ds;
                    }
                }
            }
            const float base_gap = (second_lane_ds - best.short_ds) + 15.0f;
            const float floor_gap = 0.45f * best.short_ds;
            const float raw_db = ((base_gap > floor_gap) ? base_gap : floor_gap) * sc_window_scale;
            const float max_slack = (best.max_ds > best.short_ds) ? (best.max_ds - best.short_ds) : 0.0f;
            const float deadband_ds = (raw_db < max_slack) ? raw_db : max_slack;
            const float cost_floor = (best.short_ds > 2.0f) ? (0.50f * best.short_ds) : 1.0f;
            for (std::uint32_t i = 0u; i < n_cands; ++i) {
                const float lds = cands[i].lane_ds;
                const float over_db = lds - (best.short_ds + deadband_ds);
                const float eff_travel_ds = best.short_ds + ((over_db > 0.0f) ? over_db : 0.0f);
                const float risk_scale = eff_travel_ds / ((lds > 1.0f) ? lds : 1.0f);
                float norm_c = eff_travel_ds + cand_parts[i].risk_ds * risk_scale + cand_parts[i].add_ds;
                if (norm_c < cost_floor) norm_c = cost_floor;
                cand_cost[i] = norm_c;
            }
        }

        std::uint32_t chosen_idx = 0u;
        if (n_cands > 1u && eff_temp > 0.0f) {
            float min_c = cand_cost[0];
            for (std::uint32_t i = 1u; i < n_cands; ++i) {
                if (cand_cost[i] < min_c) min_c = cand_cost[i];
            }
            const float denom = (min_c > 1.0f) ? min_c : 1.0f;
            float wts[kMaxCorridors]{};
            float wsum = 0.0f;
            for (std::uint32_t i = 0u; i < n_cands; ++i) {
                const float rel = (cand_cost[i] / denom) - 1.0f;
                const float wt_i = std::exp(-((rel > 0.0f) ? rel : 0.0f) / eff_temp);
                wts[i] = wt_i;
                wsum += wt_i;
            }
            if (wsum > 1e-6f) {
                float roll = unit(r.seed ^ (static_cast<std::uint64_t>(r.bot) << 32) ^ r.target) * wsum;
                for (std::uint32_t i = 0u; i < n_cands; ++i) {
                    roll -= wts[i];
                    if (roll <= 0.0f || i + 1u == n_cands) {
                        chosen_idx = i;
                        break;
                    }
                }
            }
        }

        Plan other = cands[chosen_idx];
        bool same = other.n == best.n;
        for (std::uint32_t i = 0; same && i < best.n; ++i) {
            same = other.zones[i] == best.zones[i] && other.exits[i] == best.exits[i];
        }
        if (same) return best;
        other.steer = true;
        other.peers = best.peers;
        other.short_ds = best.short_ds;
        other.short_entry = best.short_entry;
        other.max_ds = best.max_ds;
        other.off_lane_s = best.off_lane_s;
        other.splits_zones = other.zones[other.n - 2u] != best.zones[best.n - 2u];
        other.via_zone = kNoZone;
        other.via_exit = kNoExit;
        if (anti_dhl_on && other.n >= 3u) {
            const auto* szd = g.zone(other.zones[0u]);
            const auto* tzd = g.zone(other.zones[other.n - 1u]);
            if (szd && tzd) {
                const float sx = szd->center[0];
                const float sy = szd->center[1];
                const float cx = tzd->center[0] - sx;
                const float cy = tzd->center[1] - sy;
                const float clen = std::sqrt(cx * cx + cy * cy);
                if (clen > 1.0f) {
                    float best_perp = 180.0f;
                    std::uint32_t best_i = 0u;
                    for (std::uint32_t i = 1u; i + 1u < other.n; ++i) {
                        if (enforce_calm_fwd) {
                            const std::uint16_t rem_i = g.walk_time_ds(other.zones[i], r.target);
                            if (rem_i == botnav::btz::kWalkUnreachable || static_cast<float>(rem_i) > best.short_ds) {
                                continue;
                            }
                        }
                        const auto* izd = g.zone(other.zones[i]);
                        if (!izd) continue;
                        const float perp = std::fabs((izd->center[0] - sx) * cy - (izd->center[1] - sy) * cx) / clen;
                        if (perp > best_perp) {
                            best_perp = perp;
                            best_i = i;
                        }
                    }
                    if (best_i >= 1u && best_i + 1u < other.n) {
                        other.via_zone = other.zones[best_i];
                        other.via_exit = other.exits[best_i];
                    }
                }
            }
        }
        return other;
    }

    // The bot takes this plan. It replaces the bot's last claim (stores full planned path).
    void claim(const Request& r, const Plan& p) noexcept {
        if (!valid(r.bot)) return;
        Claim& c = claims_[static_cast<std::size_t>(r.bot)];
        c = Claim{};
        if (!p.ok || p.n < 2u || p.n > kMaxSteps || !r.teambased) return;
        c.live = true;
        c.team = r.team;
        c.role = r.role;
        c.kind = r.kind;
        c.target = r.target;
        c.t_ms = r.now_ms;
        c.n = static_cast<std::uint8_t>(p.n);
        for (std::uint32_t k = 0; k < p.n; ++k) {
            c.zones[k] = p.zones[k];
        }
        for (std::uint32_t k = 0; k + 1u < p.n; ++k) {
            c.exits[k] = p.exits[k];
        }
    }

    // Teammates (never this bot) on the way to the same fight as r.target, of any kind
    Fight fight(const BtzGraph& g, const Request& r) const noexcept {
        Fight f{};
        for (int i = 0; i < kMaxBots; ++i) {
            const Claim& c = claims_[static_cast<std::size_t>(i)];
            if (!counts(g, r, c, i)) continue;
            ++f.peers;
            if (c.role == Role::kPress) ++f.press;
        }
        return f;
    }

    // The bot died, arrived, left or has another kind of goal.
    void clear(int bot) noexcept {
        if (valid(bot)) claims_[static_cast<std::size_t>(bot)] = Claim{};
    }

    // A round change or a map change.
    void clear_all() noexcept { claims_.fill(Claim{}); }

    const Claim& claim_of(int bot) const noexcept {
        static const Claim none{};
        return valid(bot) ? claims_[static_cast<std::size_t>(bot)] : none;
    }

private:
    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }

    static float exit_hazard_ds(const BtzGraph& g, const Request& r,
                                const botnav::btz::BtzExitDisk& ex) noexcept {
        float add = 0.0f;
#ifndef ROUTESPLIT_MUTANT_IGNORES_CLIMB_PENALTY
        if (r.penalize_unneeded_climbs &&
            (ex.link_kind == botnav::btz::kLinkLadder || ex.link_kind == botnav::btz::kLinkCatch) &&
            (ex.p1[2] - ex.p0[2]) > 24.0f) {
            const auto* to_z = g.zone(ex.to_zone);
            const auto* tgt_z = g.zone(r.target);
            if (to_z && tgt_z && to_z->center[2] > tgt_z->center[2] + 64.0f) {
                add += kClimbPenaltyDs;
            }
        }
#endif
#ifndef ROUTESPLIT_MUTANT_IGNORES_HIGH_DROP_PENALTY
        if (r.avoid_fall_dmg) {
            const bool is_drop_kind =
                (ex.link_kind == botnav::btz::kLinkDrop ||
                 ex.link_kind == botnav::btz::kLinkRunOff ||
                 ex.link_kind == botnav::btz::kLinkJump ||
                 ex.link_kind == botnav::btz::kLinkRunJump);
            if (is_drop_kind && (ex.p0[2] - ex.p1[2]) >= 128.0f) {
                add += kHighDropPenaltyDs;
            }
        }
#endif
        (void)g;
        (void)r;
        (void)ex;
        return add;
    }

    static float clamp01(float v) noexcept { return !(v > 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v); }

    static float unit(std::uint64_t x) noexcept {  // 0 to 1, the same for the same x
        std::uint64_t z = x + 0x9E3779B97F4A7C15ull;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<float>(z >> 40) * (1.0f / 16777216.0f);
    }

    static bool next_to(const BtzGraph& g, std::uint8_t a, std::uint8_t b) noexcept {
        for (int pass = 0; pass < 2; ++pass) {
            const auto ex = g.exit_slice(pass == 0 ? a : b);
            for (std::size_t k = 0; k < ex.second; ++k) {
                if (ex.first[k].to_zone == (pass == 0 ? b : a)) return true;
            }
        }
        return false;
    }

    // Is claim c (of bot i) a live, fresh claim from another teammate?
    static bool same_team_claim_ok(const Request& r, const Claim& c, int i) noexcept {
#ifndef ROUTESPLIT_MUTANT_USES_CLAIMS_IN_FFA
        if (!r.teambased) return false;
#endif
#ifdef ROUTESPLIT_MUTANT_COUNTS_ITS_OWN_CLAIM
        if (!c.live) return false;
        (void)i;
#else
        if (!c.live || i == r.bot) return false;
#endif
#ifndef ROUTESPLIT_MUTANT_COUNTS_ENEMIES
        if (c.team != r.team) return false;
#endif
#ifndef ROUTESPLIT_MUTANT_OLD_CLAIMS_COUNT
        // Not after the clock has gone back either: then the claim is from before a map change.
        if (r.now_ms < c.t_ms || r.now_ms - c.t_ms >= kClaimMs) return false;
#endif
        return c.n >= 2u;
    }

    // Is claim c (of bot i) by a teammate on the way to the same fight? (Strictly same or adjacent target for fight().)
    static bool counts(const BtzGraph& g, const Request& r, const Claim& c, int i) noexcept {
        if (!same_team_claim_ok(r, c, i)) return false;
        return c.target == r.target || next_to(g, c.target, r.target);
    }

    // Stamps full-path corridor load across ALL living teammates from Bot #1 regardless of c.target,
    // while keeping rank hierarchy (c.kind <= r.kind) for same-fight teammates so breachers hold direct entries.
    std::uint32_t count_claims(const BtzGraph& g, const Request& r) noexcept {
        const std::uint32_t nz = g.zone_count();
        const std::uint32_t ne = (g.exit_count() < kMaxExits) ? g.exit_count() : kMaxExits;
        for (std::uint32_t i = 0u; i < ne; ++i) exit_load_[i] = 0.0f;
        for (std::uint32_t i = 0u; i < nz; ++i) zone_load_[i] = 0.0f;
        std::uint32_t peers = 0u;
        for (int i = 0; i < kMaxBots; ++i) {
            const Claim& c = claims_[static_cast<std::size_t>(i)];
            if (!same_team_claim_ok(r, c, i)) continue;
            const bool same_fight = (c.target == r.target || next_to(g, c.target, r.target));
#ifdef ROUTESPLIT_MUTANT_IGNORES_OTHER_TARGET_TRUNK
            if (!same_fight) continue;
#endif
#ifndef ROUTESPLIT_MUTANT_RANKS_DO_NOT_MATTER
            if (same_fight && r.role == Role::kPress && c.role != Role::kNone && c.kind > r.kind) continue;
#else
            (void)same_fight;
#endif
            ++peers;
            for (std::uint32_t k = 1u; k + 1u < c.n; ++k) {
                if (c.zones[k] < kMaxZones) zone_load_[c.zones[k]] += kZoneClaim;
            }
            for (std::uint32_t k = 0u; k + 1u < c.n; ++k) {
                if (c.exits[k] < kMaxExits) exit_load_[c.exits[k]] += kExitClaim;
            }
        }
        // Proposal D+: 360 u 2D / |dz| <= 96 u 3D neighborhood peer crowding so parallel WaW street
        // micro-zones repel crowd load while upper catwalks (|dz| > 96 u) stay distinct.
        if (r.anti_dhl && peers > 0u) {
            float raw_load[kMaxZones];
            float zcx[kMaxZones], zcy[kMaxZones], zcz[kMaxZones];
            for (std::uint32_t zi = 0u; zi < nz; ++zi) {
                raw_load[zi] = zone_load_[zi];
                const auto* zd = g.zone(static_cast<std::uint8_t>(zi));
                if (zd) { zcx[zi] = zd->center[0]; zcy[zi] = zd->center[1]; zcz[zi] = zd->center[2]; }
                else    { zcx[zi] = zcy[zi] = zcz[zi] = 0.0f; }
            }
            constexpr float kCrowdR = 360.0f;
            constexpr float kCrowdR2 = kCrowdR * kCrowdR;
            constexpr float kCrowdDz = 96.0f;
            for (std::uint32_t cz = 0u; cz < nz; ++cz) {
                if (raw_load[cz] <= 0.0f) continue;
                const float cx = zcx[cz], cy = zcy[cz], cz_z = zcz[cz];
                const float rl = raw_load[cz] * 0.65f;
                for (std::uint32_t oz = 0u; oz < nz; ++oz) {
                    if (oz == cz || oz == r.start || oz == r.target) continue;
                    if (std::fabs(zcz[oz] - cz_z) > kCrowdDz) continue;
                    const float dx = zcx[oz] - cx;
                    if (std::fabs(dx) >= kCrowdR) continue;
                    const float dy = zcy[oz] - cy;
                    if (std::fabs(dy) >= kCrowdR) continue;
                    const float d2 = dx * dx + dy * dy;
                    if (d2 >= kCrowdR2) continue;
                    const float decay = 1.0f - (d2 * (1.0f / kCrowdR2));
                    zone_load_[oz] += rl * decay;
                }
            }
        }
        // Spec 3 Pillar F: scale peer-claim load inversely above 9v9 (team_bots = peers + 1 > 9)
        // so 18v18 and 32v32 lobbies spread cleanly across all 3 lanes instead of saturating max_detour_ds.
        const std::uint32_t team_bots = peers + 1u;
        if (team_bots > 9u) {
            const float inv = 9.0f / static_cast<float>(team_bots);
            for (std::uint32_t i = 0u; i < ne; ++i) exit_load_[i] *= inv;
            for (std::uint32_t i = 0u; i < nz; ++i) zone_load_[i] *= inv;
        }
        return peers;
    }

    static constexpr float kFar = 1e30f;
    static constexpr std::uint32_t kMaxHeap = kMaxZones * kParetoMaxLabels * 2u;
    struct Label {
        float cost;
        float ds;
        std::uint8_t prev_z;
        std::uint8_t prev_lbl;
        std::uint16_t exit;
        bool done;
    };
    struct HeapItem {
        float cost;
        std::uint16_t sid;
    };
    // Kept off Splitter's member footprint (~14 KB stack local inside plan() only, uninitialized — search() zeroes [0..nz))!
    struct SearchWork {
        Label labels[kMaxZones][kParetoMaxLabels];
        std::uint8_t lbl_count[kMaxZones];
        float min_pop_ds[kMaxZones];
        HeapItem heap[kMaxHeap];
    };

    // Pareto-lite A* over zones (<= 2 non-dominated (cost, ds) labels per zone, fixed stack arrays).
    // h(u) = h_scale * walk_time_ds(u, target) is admissible & constant per node, so labels at each node still
    // pop in ascending g-cost order and the first label popped at target is strictly optimal within max_ds!
    template <class CostFn>
    static bool search(const BtzGraph& g, std::uint8_t start, std::uint8_t target, float max_ds, CostFn&& cost,
                       SearchWork& w, int& out_target_lbl, bool allow_pareto, float h_scale = 1.0f,
                       bool calm_no_backtrack = false, float max_rem_ds = kFar) noexcept {
        out_target_lbl = -1;
        const std::uint32_t nz = g.zone_count();
        const std::uint32_t cap = allow_pareto ? kParetoMaxLabels : 1u;
        for (std::uint32_t i = 0; i < nz; ++i) {
            w.lbl_count[i] = 0u;
            w.min_pop_ds[i] = kFar;
        }
        w.labels[start][0] = Label{0.0f, 0.0f, kNoZone, 0u, kNoExit, false};
        w.lbl_count[start] = 1u;

        std::uint32_t heap_n = 0u;
        auto heap_push = [&](float c, std::uint16_t sid) noexcept {
            if (heap_n >= kMaxHeap) return;
            std::uint32_t idx = heap_n++;
            w.heap[idx] = HeapItem{c, sid};
            while (idx > 0u) {
                const std::uint32_t p = (idx - 1u) >> 1;
                if (w.heap[p].cost <= w.heap[idx].cost) break;
                const HeapItem tmp = w.heap[p];
                w.heap[p] = w.heap[idx];
                w.heap[idx] = tmp;
                idx = p;
            }
        };
        auto heap_pop = [&]() noexcept -> HeapItem {
            const HeapItem top = w.heap[0];
            w.heap[0] = w.heap[--heap_n];
            std::uint32_t idx = 0u;
            for (;;) {
                const std::uint32_t l = idx * 2u + 1u;
                if (l >= heap_n) break;
                const std::uint32_t r = l + 1u;
                const std::uint32_t sm = (r < heap_n && w.heap[r].cost < w.heap[l].cost) ? r : l;
                if (w.heap[idx].cost <= w.heap[sm].cost) break;
                const HeapItem tmp = w.heap[idx];
                w.heap[idx] = w.heap[sm];
                w.heap[sm] = tmp;
                idx = sm;
            }
            return top;
        };

        const std::uint16_t h0_ds = g.walk_time_ds(start, target);
        const float h0 = (h0_ds < 65000u) ? (h_scale * static_cast<float>(h0_ds)) : 0.0f;
        heap_push(h0, static_cast<std::uint16_t>(start * kParetoMaxLabels));

        while (heap_n > 0u) {
            const HeapItem cur = heap_pop();
            const std::uint32_t u = static_cast<std::uint32_t>(cur.sid) / kParetoMaxLabels;
            const std::uint32_t ul = static_cast<std::uint32_t>(cur.sid) % kParetoMaxLabels;
            Label& ulbl = w.labels[u][ul];
            if (ulbl.done) continue;
            const std::uint16_t uh_ds = g.walk_time_ds(static_cast<std::uint8_t>(u), target);
            const float uh = (uh_ds < 65000u) ? (h_scale * static_cast<float>(uh_ds)) : 0.0f;
            if (cur.cost > ulbl.cost + uh + 1e-4f) continue;
            if (ulbl.ds >= w.min_pop_ds[u] - 1e-4f) {
                ulbl.done = true;
                continue;
            }
            ulbl.done = true;
            w.min_pop_ds[u] = ulbl.ds;
            if (u == target) {
                out_target_lbl = static_cast<int>(ul);
                return true;
            }
            const auto* zd = g.zone(static_cast<std::uint8_t>(u));
            const auto ex = g.exit_slice(static_cast<std::uint8_t>(u));
            for (std::size_t k = 0; k < ex.second; ++k) {
                const std::uint8_t v = ex.first[k].to_zone;
                if (v >= nz) continue;
                const std::uint16_t rest = g.walk_time_ds(v, target);
                if (rest == botnav::btz::kWalkUnreachable) continue;
                if (calm_no_backtrack && v != target) {
                    if (static_cast<float>(rest) > max_rem_ds) continue;
                    if (uh_ds < 65000u && rest > static_cast<std::uint32_t>(uh_ds) + 6u) continue;
                }
                const float t = static_cast<float>(ex.first[k].travel_ds);
                const float ds = ulbl.ds + t;
                if (ds + static_cast<float>(rest) > max_ds) continue;
                if (ds >= w.min_pop_ds[v] - 1e-4f) continue;
                const auto id = static_cast<std::uint16_t>(zd->exit_start + k);
                float add_ds = 0.0f;
                const float mult = cost(v, id, &ex.first[k], add_ds);
                const float total = ulbl.cost + t * mult + add_ds;

                const std::uint8_t cnt = w.lbl_count[v];
                bool dominated = false;
                int replace_idx = -1;
                float worst_open_cost = -1.0f;
                int worst_open_idx = -1;
                for (std::uint8_t l = 0u; l < cnt; ++l) {
                    const Label& L = w.labels[v][l];
                    if (L.cost <= total + 1e-4f && L.ds <= ds + 1e-4f) {
                        dominated = true;
                        break;
                    }
                    if (!L.done) {
                        if (total <= L.cost + 1e-4f && ds <= L.ds + 1e-4f && replace_idx < 0) {
                            replace_idx = static_cast<int>(l);
                        }
                        if (L.cost > worst_open_cost) {
                            worst_open_cost = L.cost;
                            worst_open_idx = static_cast<int>(l);
                        }
                    }
                }
                if (dominated) continue;
                int dst_l = -1;
                if (replace_idx >= 0) {
                    dst_l = replace_idx;
                } else if (cnt < cap) {
                    dst_l = static_cast<int>(cnt);
                    w.lbl_count[v] = static_cast<std::uint8_t>(cnt + 1u);
                } else if (worst_open_idx >= 0 && total < worst_open_cost) {
                    dst_l = worst_open_idx;
                }
                if (dst_l >= 0) {
                    w.labels[v][dst_l] = Label{total, ds, static_cast<std::uint8_t>(u),
                                               static_cast<std::uint8_t>(ul), id, false};
                    const float vh = (rest < 65000u) ? (h_scale * static_cast<float>(rest)) : 0.0f;
                    heap_push(total + vh, static_cast<std::uint16_t>(v * kParetoMaxLabels + static_cast<std::uint32_t>(dst_l)));
                }
            }
        }
        return false;
    }

    // Reads the last search's winning label chain into p.
    static bool take(const BtzGraph& g, const Request& r, const SearchWork& w, int target_lbl, Plan& p) noexcept {
        if (target_lbl < 0 || static_cast<std::uint32_t>(target_lbl) >= kParetoMaxLabels) return false;
        std::array<std::uint8_t, kMaxSteps> back_z{};
        std::array<std::uint16_t, kMaxSteps> back_e{};
        std::uint32_t n = 0u;
        std::uint8_t z = r.target;
        std::uint8_t l = static_cast<std::uint8_t>(target_lbl);
        for (;;) {
            if (n == kMaxSteps || z >= g.zone_count() || l >= w.lbl_count[z]) return false;
            const Label& cur = w.labels[z][l];
            back_z[n] = z;
            back_e[n] = cur.exit;
            ++n;
            if (z == r.start) break;
            z = cur.prev_z;
            l = cur.prev_lbl;
        }
        if (n < 2u) return false;
        p.n = n;
        for (std::uint32_t i = 0; i < n; ++i) p.zones[i] = back_z[n - 1u - i];
        for (std::uint32_t i = 0; i + 1u < n; ++i) p.exits[i] = back_e[n - 2u - i];
        p.entry = p.exits[n - 2u];
        p.lane_ds = w.labels[r.target][target_lbl].ds;
        p.ok = true;
        return true;
    }

    std::array<Claim, static_cast<std::size_t>(kMaxBots)> claims_{};
    std::array<float, kMaxExits> exit_load_{};
    std::array<float, kMaxZones> zone_load_{};
};

}  // namespace botroute
