#pragma once
#include "hal/game_traits.hpp"
// botnav_belief.hpp -- Per-Slot Factored Native Enemy-Belief & Tactical Memory Engine.
//
// Tactical zone belief model (factored enemy-belief engine).
// Seam: aligned with belief-replay-v1 and flat GSC op interface.
//
// Pure engine-free C++20 header (zero Windows or IW5 engine headers; compiles /W4 /WX):
//   - Builds strictly on botnav::btz::BtzGraph (Z <= 255, NO_ZONE = 0xFF, WALK_UNREACHABLE = 0xFFFF).
//   - Factored per-enemy occupancy prob[ctx][18][Z]:
//       * teambased == true  -> 2 shared team contexts (0=axis, 1=allies).
//       * teambased == false -> 18 independent per-bot FFA contexts (0..17, zero psychic sharing).
//       * sum_z p_e[z] == 1.0 while enemy e is alive; 0.0 while dead.
//       * Expected enemies in Zone z: E[z] = sum_{e in enemies(ctx)} p_e[z].
// Structural Anti-Cheat API: accepts ONLY admitted sightings (on_sight_pin),
//     discrete heard/radar/death cues (on_cue), killfeed deaths (on_death), honest observer poses
//     (set_observer), public match roster (set_slot_roster / on_respawn), and active objectives.
//     No method accepts hidden enemy positions or hidden enemy zones.
//   - 4 Hz update step (250 ms nominal, <80 us target):
//       1) Goal-biased non-backtracking exit flow across BTZ exits (using baked travel_ds @ 190 u/s).
//       2) Single-pass crouch-safe Bayes sight-clearing (Planner Tightening #3):
//          combines all living observers in ctx via surv[B] = prod(1 - c_obs),
//          c_eff[B] = clamp(1 - surv[B], 0, 0.95), multiplies p_e[B] *= (1 - c_eff[B]),
//          and normalizes ONCE per enemy e. Smoke plumes block observer clearing rays.
//       3) Killer-linked, survived-dwell Active Killbox (replaces legacy death_heat / fight_heat).
//   - High-level tactical queries (Spec B Section 3.3 & nav-b094):
//       preaim, flank_exposure, grenade (>= 0.6 blast-area scaled), airstrike (>= 1.5 sky_exposure
//       scaled — never bombs Highrise underground tunnels), highground, cover, streak_shelter,
//       hunt, mine, and heat.

#include "botnav_btz.hpp"
#include "botnav_btc1.hpp"
#include "botnav_push_clear.hpp"
#include "botnav_skill_sheet.hpp"

#include <emmintrin.h>  // SSE2

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace botnav::belief {

constexpr int kMaxEnts = botnav::hal::GameTraits::kMaxClients;
constexpr int kMaxContexts = botnav::hal::GameTraits::kMaxClients;          // Team mode uses [0..1]; FFA uses [0..17]
constexpr std::uint32_t kMaxZones = botnav::btz::kMaxZones;  // 255 (0..254)
constexpr std::uint8_t kNoZone = botnav::btz::kNoZone;       // 0xFF
constexpr std::uint16_t kNoExit = 0xFFFFu;                   // sentinel for invalid/untracked BTZ exit
constexpr std::uint32_t kMaxEntryExits = 4096u;              // max BTZ global exit index tracked O(1)
constexpr std::size_t kMaxEntryKillboxes = 32u;              // active killer-linked doorway entries/ctx
constexpr std::size_t kRecentDeathRingSize = 8u;             // fair recent friendly deaths/ctx
constexpr std::int32_t kEntryKillboxWindowMs = 3000;         // victim crossed exit within 3 s of death
constexpr std::uint16_t kWalkUnreachable = botnav::btz::kWalkUnreachable;
constexpr int kMaxObjectives = 16;
constexpr int kMaxSmokes = 32;

// Team enum matching botnav_eyes.hpp::PlayerSnap::team
constexpr int kTeamNone = 0;
constexpr int kTeamAxis = 1;
constexpr int kTeamAllies = 2;
constexpr int kTeamSpectator = 3;

// Timing & math constants
constexpr std::int32_t kDefaultStepMs = 250;          // 4 Hz update cadence
constexpr std::int32_t kPinHoldMs = 240;              // Skip negative clearing on zone just sighted this tick
constexpr std::int32_t kMomentumWindowMs = 10000;     // Anti-backtracking memory window
constexpr std::int32_t kDefaultSmokeDurationMs = 11500;
constexpr float kMaxClearEff = 0.95f;                 // Hard cap: never 100% single-step wipe
constexpr float kAreaPriorWeightMin = 0.30f;          // W5: gentle walkable_area prior weight floor
constexpr float kAreaPriorWeightMax = 2.50f;          // W5: gentle walkable_area prior weight cap
constexpr float kBayesPriorLeak = 0.035f;             // W5: 3.5%/step diffuse leak toward area-weighted baseline
constexpr float kBayesPriorLeakMax = 0.08f;           // W5: upper clamp for large dt_ratio
constexpr float kMaxLeaveFrac = 0.60f;                // Max fraction leaving a zone in one 250 ms step
constexpr float kBacktrackDamp = 0.25f;               // Damping for exits moving back toward origin_zone
constexpr float kForwardBoost = 1.25f;                // Boost for exits moving away from origin_zone
// Enemy motion (set_motion, off by default). It replaces three parts of the flow:
//   1. How fast an unseen enemy leaves a zone: a measured rate, whatever the number of exits. Without it every exit
//      adds its own rate: after 1 s, 11-15 % of him is left in the zone he was last seen in. In true positions from
//      live matches (bots on Favela and Highrise), 81 % of enemies lost without a zone change were still there after
//      1 s, and enemies left a zone 0.25 times a second (0.23 to 0.28 in each of four matches).
//   2. Sounds no longer move an enemy's origin. Without it every sound makes each enemy it may be about drift AWAY
//      from where the sound was.
//   3. Direction comes only from sightings: after a seen zone change, exits back toward the old zone count half,
//      the others count in full. Without a known direction there is no push.
// tools/plugin/belief_motion_eval.py compares it with the old rule on the live replays.
constexpr float kMotionLeavePerSec = 0.25f;
constexpr std::int32_t kMotionHoldMs = 4000;          // A seen zone change gives sightings up to this much later a direction
constexpr float kMotionBack = 0.5f;                   // Exits back toward the zone he moved out of
constexpr float kMotionForward = 1.0f;                // Exits farther away from it
// Stage B: Moving-track-only forward anticipation (read-only query; never mutates prob_/expected_)
constexpr float kForesightMinSpeedU = 60.0f;          // Stationary/crouched camper velocity guard when vel is known
constexpr std::uint16_t kForesight1HopMaxDs = 25u;    // Regular-Hardened 1-hop horizon (~2.0 s)
constexpr std::uint16_t kForesight2HopMaxDs = 40u;    // Veteran-Elite-Legend-Unc 1-2 hop horizon (~2.5-3.5 s)
constexpr float kForesightHop2Damp = 0.80f;           // Mild attenuation on 2nd hop so 1-hop beats 2-hop cleanly
constexpr float kGoalCloserBoost = 1.35f;             // Mild pull toward active objective zones
constexpr float kGoalFartherDamp = 0.85f;             // Mild damping away from objectives
constexpr float kKillboxHalfLifeTeamSec = 20.0f;       // Active Killbox natural decay half-life in team modes
constexpr float kAttritionHalfLifeSec = 25.0f;         // 25 s corridor attrition half-life (separate from 1.75 s dwell!)
constexpr float kAttritionMax = 4.0f;                  // max corridor attrition cap per zone
constexpr float kAttritionRoundCarryover = 0.38f;      // ~38% same-side S&D carryover across rounds
constexpr float kAttritionCarryoverFloor = 0.15f;      // zero carried-over attrition below 0.15
constexpr float kAttritionSameSideMaxDistU = 600.0f;   // spawn centroid shift <= 600 u = same side, > 600 u = halftime flip
constexpr float kKillboxHalfLifeFfaSec = 38.0f;        // Active Killbox natural decay half-life in FFA (35-40 s)
constexpr float kKillboxDwellClearSec = 1.75f;         // Safe living friendly dwell inside zone to clear (1.5-2.0 s)
constexpr std::int32_t kKillboxRecentFireMs = 2000;    // Damage within this window blocks/resets safe dwell clear
constexpr int kKillboxMaxKillers = 4;                  // Distinct killer slots tracked per (ctx, zone)
constexpr float kGrenadeSurenessMin = 0.6f;           // Spec B §3.3 honest grenade bar
constexpr float kStreakSurenessMin = 1.5f;            // Spec B §3.3 honest airstrike bar
constexpr float kStreakMinCenterSky = 0.25f;          // Never center airstrike under a roof/tunnel
constexpr float kDefaultBlastRadius = 256.0f;         // Standard IW5 frag blast radius
constexpr float kDefaultStrikeRadius = 500.0f;        // Standard IW5 airstrike footprint radius
// Heatmap Redesign: unified clutch-scaled per-zone belief exposure E_vis[ctx][Z]
constexpr float kExposureNoiseFloorFull = 0.22f;      // 6v6 diffuse post-respawn baseline filter
constexpr float kExposureNoiseFloorMin = 0.04f;       // 1v1 clutch floor (~0.22 * 1 / 6)
constexpr int kExposureRefEnemies = 6;                // Reference team size for full 0.22 floor
constexpr float kExposureMinExpected = kExposureNoiseFloorFull;
constexpr float kExposureFreshSightBoost = 0.35f;     // Bounded local boost for zones visible from fresh sighting
constexpr std::int32_t kExposureFreshSightMs = 5000;  // Fresh admitted sighting window (<= 5 s)
constexpr float kVantageEvisDiscount = 0.45f;         // discounted forward window E_vis (0.45x; non-radioactive streets)
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// Cue kinds aligned 1-to-1 with nav-b094::belief_cue_v2
enum class CueKind : std::uint8_t {
    HeardShot     = 0,
    Footstep      = 1,
    RadarUav      = 2,
    TeammateDeath = 3,
    DamageDir     = 4,
    Heartbeat     = 5,
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct ObserverPose {
    bool active = false;
    bool alive = false;
    bool in_smoke = false;
    bool flashed = false;
    bool thermal_ok = false;
    std::uint8_t zone = kNoZone;
    float yaw_deg = 0.0f;
    float fov_cos = 0.35f;  // ~69 deg half-angle (~138 deg total cone)
    // O(1) last crossed BTZ entry doorway for Entry-Edge Killboxes
    std::uint8_t  prev_zone = kNoZone;
    std::uint16_t last_entry_exit_id = kNoExit;
    std::uint8_t  last_entry_to_zone = kNoZone;
    Vec3f         last_entry_pos{};
    std::int32_t  last_entry_ms = -100000;
};

// killer-linked Active Entry-Edge / Doorway Killbox entry
struct EntryKillbox {
    std::uint16_t exit_id = kNoExit;
    std::uint8_t  from_zone = kNoZone;
    std::uint8_t  to_zone = kNoZone;
    Vec3f         portal_pos{};
    std::int8_t   killer_ent = -2;  // -2=empty, -1=anon, 0..17=killer slot
    float         weight = 0.0f;
    float         dwell_sec = 0.0f;
};

// fair Recent Friendly Death ring entry (zero hidden killer coords!)
struct RecentDeath {
    Vec3f         pos{};
    Vec3f         entry_pos{};
    std::uint8_t  from_zone = kNoZone;
    std::uint8_t  death_zone = kNoZone;
    std::uint16_t entry_exit_id = kNoExit;
    std::int32_t  ms = -100000;
};

// Optional external smoke-ray predicate for step() (e.g., EyesEngine::test_smoke_segment).
// Returns true if smoke blocks sight-clearing on segment a -> b for an observer with thermal_ok.
using SmokeBlockedFn = bool (*)(const Vec3f& a, const Vec3f& b, bool thermal_ok, std::int32_t now_ms, void* user);

struct SmokePlume {
    bool active = false;
    Vec3f origin{};
    float radius = 255.0f;
    std::int32_t start_ms = 0;
    std::int32_t duration_ms = kDefaultSmokeDurationMs;
};

// --------------------------------------------------------------- Tactical Query Outputs (nav-b094 aligned)
struct PreaimQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f aim_pt{};
    float threat_score = 0.0f;
    float expected_enemies = 0.0f;
    bool from_vantage = false;            // true when aim_pt is an exact outer .btc1 v2 window_aim_pos
    std::uint32_t vantage_post_idx = 0u;
};

// Pure static-geometry overlook / window candidate watching a zone (ZERO live E[z]).
struct StaticOverlook {
    Vec3f        aim_pt{};
    std::uint8_t from_zone = kNoZone;
    float        vis_frac  = 0.0f;
    bool         from_vantage = false;
};

// Tier-aware teammate-sighting callout filter for last_sighting() and query_preaim().
// Own eyes (observer_ent == bot_ent) ALWAYS remain instant, exact, unblurred, and unlimited range.
struct TeammateCalloutFilter {
    bool         enabled = false;         // false = legacy unfiltered (baseline & Unfair)
    bool         allow_teammates = true;  // false on Rookie / Casual (own eyes only)
    float        max_dist_u = 1e9f;       // max distance from bot_origin to spotter position at pin time
    std::int32_t delay_ms = 0;            // minimum age (now_ms - seen_ms >= delay_ms) before callout arrives
    float        blur_u = 0.0f;           // deterministic XY blur radius for teammate pins
    Vec3f        bot_origin{};
    std::int32_t now_ms = 0;
    int          bot_ent = -1;
};

inline TeammateCalloutFilter make_teammate_callout_filter(const botskill::BotSkillProfile& prof,
                                                          bool sheet_on, int bot_ent,
                                                          const Vec3f& bot_origin,
                                                          std::int32_t now_ms) noexcept {
    TeammateCalloutFilter f{};
    if (!sheet_on || prof.unfair_override) return f;
    f.enabled = true;
    f.bot_ent = bot_ent;
    f.bot_origin = bot_origin;
    f.now_ms = now_ms;
    const float gs = (prof.game_sense < 0.0f) ? 0.0f : (prof.game_sense > 100.0f ? 100.0f : prof.game_sense);
    if (gs < 38.0f) {
        f.allow_teammates = false;
        f.max_dist_u = 0.0f;
        f.delay_ms = 0;
        f.blur_u = 0.0f;
        return f;
    }
    f.allow_teammates = true;
    // Piecewise linear across Regular (50) -> Veteran/Elite mid (74) -> Legend/Unc (95):
    //   Regular (50):    dist 600 u,  delay 850 ms, blur 130 u
    //   Veteran (66):    dist 960 u,  delay 665 ms, blur 88 u
    //   Elite   (82):    dist 1280 u, delay 515 ms, blur 62 u
    //   Legend/Unc (95): dist 1500 u, delay 400 ms, blur 45 u
    if (gs <= 50.0f) {
        f.max_dist_u = 600.0f;
        f.delay_ms = 850;
        f.blur_u = 130.0f;
    } else if (gs <= 74.0f) {
        const float t = (gs - 50.0f) / 24.0f;
        f.max_dist_u = 600.0f + 540.0f * t;
        f.delay_ms = static_cast<std::int32_t>(850.0f - 280.0f * t);
        f.blur_u = 130.0f - 62.0f * t;
    } else {
        const float t = (gs >= 95.0f) ? 1.0f : ((gs - 74.0f) / 21.0f);
        f.max_dist_u = 1140.0f + 360.0f * t;
        f.delay_ms = static_cast<std::int32_t>(570.0f - 170.0f * t);
        f.blur_u = 68.0f - 23.0f * t;
    }
    return f;
}

struct GrenadeQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f target_pt{};
    float expected_in_blast = 0.0f;
    float raw_expected = 0.0f;
};

struct StreakQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f target_pt{};
    float expected_exposed = 0.0f;
    float sky_exposure = 0.0f;
};

struct MineQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f place_pt{};
    Vec3f face_dir{};
    float score = 0.0f;
};

struct HighgroundQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f overlook_pt{};
    Vec3f look_at_pt{};
    float score = 0.0f;
};

struct CoverQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f cover_pt{};
    float incoming_threat = 0.0f;
    float sky_exposure = 0.0f;
};

struct ShelterQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f shelter_pt{};
    float sky_exposure = 1.0f;
    std::uint16_t walk_ds = kWalkUnreachable;
};

struct HuntQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f center_pt{};
    float expected_enemies = 0.0f;
    std::uint16_t walk_ds = kWalkUnreachable;
    bool surrounded_hot = false;
};

struct FlankExposureQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    float flank_exposure = 0.0f;
    float expected_enemies = 0.0f;
    float death_heat = 0.0f;
};

// Heatmap Redesign: unclipped directional watcher query (NO noise-floor cutoff).
// Returns both total unclipped watch danger onto target_zone and the top threatening outward zone watching it.
struct WatcherQuery {
    bool ok = false;
    std::uint8_t watcher_zone = kNoZone;  // Top threatening zone z != target_zone watching target_zone
    Vec3f look_pt{};                      // Outer window_aim_pos when from_vantage, else watcher_zone center (+50 u)
    float watch_danger = 0.0f;            // Unclipped sum_{z != target_zone} E[z] * max(threat_vis, btc1_window_vis)
    float top_contrib = 0.0f;             // Contribution of watcher_zone: E[watcher_zone] * vis_frac
    float watcher_expected = 0.0f;        // Raw E[watcher_zone]
    bool from_vantage = false;            // true when look_pt is an exact outer .btc1 v2 window_aim_pos
    std::uint32_t vantage_post_idx = 0u;
};

// Smooth living-enemy scaling of the E_vis noise floor (0.22 at 6+ enemies down to 0.04 in 1v1).
inline float exposure_noise_floor(int living_enemies) noexcept {
#ifdef BELIEF_MUTANT_EVIS_FIXED_022_FLOOR
    (void)living_enemies;
    return kExposureNoiseFloorFull;
#else
    if (living_enemies <= 0) return kExposureNoiseFloorMin;
    const int capped = std::min(living_enemies, kExposureRefEnemies);
    const float scaled = kExposureNoiseFloorFull *
        (static_cast<float>(capped) / static_cast<float>(kExposureRefEnemies));
    return std::max(kExposureNoiseFloorMin, scaled);
#endif
}

// Single source of truth for per-zone belief exposure E_vis[0..zone_count-1] in [0, 1].
// Shared by BeliefEngine::recompute_exposure_ctx() and bottact::ExposureCache::compute_context().
//   expected_fn(z)         -> float expected_enemies(ctx, z)
//   vis_frac_fn(enemy_z,a) -> float threat_vis_frac(enemy_z, a)  (enemy watches zone a)
template <class ExpectedFn, class VisFracFn>
inline void compute_exposure_grid(int zone_count,
                                  int living_enemies,
                                  ExpectedFn&& expected_fn,
                                  VisFracFn&& vis_frac_fn,
                                  const std::uint8_t* fresh_zones,
                                  int fresh_count,
                                  float* out_evis,
                                  float floor_override = -1.0f) noexcept {
    if (!out_evis || zone_count <= 0) return;
    const int Z = std::min(zone_count, static_cast<int>(kMaxZones));
    const float floor_e = (floor_override >= 0.0f) ? floor_override : exposure_noise_floor(living_enemies);

    std::uint8_t hot_z[kMaxZones]{};
    float hot_e[kMaxZones]{};
    int hot_n = 0;
    for (int z = 0; z < Z; ++z) {
        const float ez = expected_fn(static_cast<std::uint8_t>(z));
#ifdef BELIEF_MUTANT_EVIS_NO_NOISE_FLOOR
        (void)floor_e;
        if (ez > 0.0f) {
#else
        if (ez >= floor_e && ez > 0.0f) {
#endif
            hot_z[hot_n] = static_cast<std::uint8_t>(z);
            hot_e[hot_n] = ez;
            ++hot_n;
        }
    }

    for (int a = 0; a < Z; ++a) {
        const auto az = static_cast<std::uint8_t>(a);
        float acc = 0.0f;
        for (int i = 0; i < hot_n; ++i) {
            const std::uint8_t ez = hot_z[i];
#ifdef BELIEF_MUTANT_EVIS_SWAPPED_VIS_DIR
            const float vf = vis_frac_fn(az, ez);
#else
            const float vf = vis_frac_fn(ez, az);
#endif
            if (vf > 0.0f) acc += hot_e[i] * vf;
        }
#ifndef BELIEF_MUTANT_EVIS_SKIP_FRESH_BOOST
        if (fresh_zones && fresh_count > 0) {
            float max_fv = 0.0f;
            for (int f = 0; f < fresh_count; ++f) {
                const std::uint8_t pz = fresh_zones[f];
                const float fv = (pz == az) ? 1.0f : vis_frac_fn(pz, az);
                if (fv > max_fv) max_fv = fv;
            }
            acc += kExposureFreshSightBoost * max_fv;
        }
#else
        (void)fresh_zones;
        (void)fresh_count;
#endif
        out_evis[a] = (acc <= 0.0f) ? 0.0f : ((acc >= 1.0f) ? 1.0f : acc);
    }
}

// Where a context last saw a living enemy: an admitted sighting, never the enemy's true position now.
struct SightingQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    Vec3f feet{};                 // the seen feet position, or the zone centre if the pin carried none
    std::int32_t seen_ms = 0;
    int observer_ent = -1;        // slot that personally saw this enemy (bot_ent for own eyes)
    bool has_pin_vel = false;     // frozen velocity at last sight (ONLY used when observer_ent == bot_ent)
    Vec3f pin_vel{};
};

struct HeatQuery {
    bool ok = false;
    std::uint8_t zone_id = kNoZone;
    float expected_enemies = 0.0f;
    float death_heat = 0.0f;
    float fight_heat = 0.0f;
};

struct BeliefStats {
    std::uint64_t steps = 0;
    std::uint64_t pins = 0;
    std::uint64_t cues = 0;
    std::uint64_t deaths = 0;
    std::uint64_t respawns = 0;
    std::uint64_t clears_applied = 0;
    std::uint32_t zone_count = 0;
    int active_contexts = 0;
    bool teambased = true;
};

namespace detail {

inline float clampf(float v, float lo, float hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline float dist_sq_3d(const float a[3], const float b[3]) noexcept {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

inline float dist_sq_xy(const float a[3], const float b[3]) noexcept {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    return dx * dx + dy * dy;
}

inline float dist_sq_point_seg_3d(const Vec3f& p, const float a[3], const float b[3]) noexcept {
    const float abx = b[0] - a[0];
    const float aby = b[1] - a[1];
    const float abz = b[2] - a[2];
    const float span = abx * abx + aby * aby + abz * abz;
    float t = 0.0f;
    if (span > 1e-6f) {
        t = ((p.x - a[0]) * abx + (p.y - a[1]) * aby + (p.z - a[2]) * abz) / span;
        t = clampf(t, 0.0f, 1.0f);
    }
    const float cx = a[0] + abx * t;
    const float cy = a[1] + aby * t;
    const float cz = a[2] + abz * t;
    const float dx = p.x - cx;
    const float dy = p.y - cy;
    const float dz = p.z - cz;
    return dx * dx + dy * dy + dz * dz;
}

inline float link_kind_speed_mult(std::uint8_t kind) noexcept {
    switch (kind) {
        case botnav::btz::kLinkWalk:
        case botnav::btz::kLinkPane:
        case botnav::btz::kLinkRunOff:
            return 1.0f;
        case botnav::btz::kLinkDrop:
        case botnav::btz::kLinkJump:
        case botnav::btz::kLinkRunJump:
            return 0.90f;
        case botnav::btz::kLinkMantle:
        case botnav::btz::kLinkLadder:
        case botnav::btz::kLinkCatch:
            return 0.70f;
        default:
            return 0.80f;
    }
}

}  // namespace detail

// --------------------------------------------------------------- BeliefEngine
class BeliefEngine {
public:
    BeliefEngine() = default;

    // --------------------------------------------------------- Lifecycle
    bool on_map_init(const botnav::btz::BtzGraph* graph, bool teambased,
                     const botbtc1::Btc1Store* btc1 = nullptr);

    // Enemy motion on or off. Off is the default and gives exactly the old flow. Safe to call every frame: only a
    // change does anything. A change rebuilds the flow tables and forgets every origin, so neither rule starts from
    // the other's. The value stays over rounds, map changes and shutdown.
    void set_motion(bool on) {
        if (motion_on_ == on) return;
        motion_on_ = on;
        if (!loaded()) return;
        for (auto& m : meta_) {
            m.origin_zone = kNoZone;
            m.origin_ms = -100000;
            m.from_zone = kNoZone;
            m.from_ms = -100000;
        }
        rebuild_static_flow();
    }
    bool motion() const noexcept { return motion_on_; }

    void on_round() {
        if (!loaded()) return;
        std::fill(prob_.begin(), prob_.end(), 0.0f);
        std::fill(expected_.begin(), expected_.end(), 0.0f);
        std::fill(killboxes_.begin(), killboxes_.end(), KillboxZone{});
        std::fill(killbox_total_.begin(), killbox_total_.end(), 0.0f);
        clear_entry_killboxes(-1);
        clear_recent_deaths(-1);
        std::fill(e_vis_.begin(), e_vis_.end(), 0.0f);
        std::fill(last_cleared_ms_.begin(), last_cleared_ms_.end(), -100000);
        std::fill(last_heard_shot_.begin(), last_heard_shot_.end(), LastHeardShot{});
        for (auto& ring : recent_heard_shots_) ring.fill(HeardShotEntry{});
        recent_heard_head_.fill(0u);
        e_vis_gen_.fill(0u);
        e_vis_ms_.fill(-100000);
        bump_all_e_vis_epochs();
        std::fill(meta_.begin(), meta_.end(), EnemyTrackMeta{});
        std::fill(personal_know_ms_.begin(), personal_know_ms_.end(), -100000);
        for (int e = 0; e < kMaxEnts; ++e) {
            roster_[static_cast<std::size_t>(e)].alive = false;
            observers_[static_cast<std::size_t>(e)] = ObserverPose{};
            last_damage_ms_[static_cast<std::size_t>(e)] = -100000;
        }
        clear_smokes();
#ifndef BELIEF_MUTANT_THREAT_RING_NO_ROUND_CLEAR
        threat_ring_.clear_all();
#endif
        last_step_ms_ = -1;
        ctx_last_step_ms_.fill(-1);
        round_spawn_origin_ = {kNoZone, kNoZone};
        round_spawn_ms_ = {-100000, -100000};
        // preserve corridor_attrition_ & prev_spawn_centroid_ across round restart;
        // seed_round_spawn_prior() applies 38% same-side carryover or wipes on halftime side-flip!
        round_restart_armed_ = true;
        round_carryover_applied_ = {false, false};
    }

    void on_shutdown() {
        graph_ = nullptr;
        btc1_ = nullptr;
        Z_ = 0;
        E_ = 0;
        num_ctx_ = 0;
        teambased_ = true;
        prob_.clear();
        expected_.clear();
        killboxes_.clear();
        killbox_total_.clear();
        corridor_attrition_.clear();
        prev_spawn_centroid_valid_ = {false, false};
        prev_spawn_centroid_ = {};
        round_restart_armed_ = false;
        round_carryover_applied_ = {false, false};
        prev_mapname_.clear();
        exit_killbox_total_.clear();
        clear_entry_killboxes(-1);
        clear_recent_deaths(-1);
        centrality_.clear();
        area_weight_.clear();
        area_prior_.clear();
        meta_.clear();
        personal_know_ms_.clear();
        e_vis_.clear();
        last_cleared_ms_.clear();
        last_heard_shot_.clear();
        for (auto& ring : recent_heard_shots_) ring.fill(HeardShotEntry{});
        recent_heard_head_.fill(0u);
        e_vis_gen_.fill(0u);
        e_vis_ms_.fill(-100000);
        ctx_e_vis_epoch_.fill(1u);
        scratch_next_.clear();
        scratch_surv_.clear();
        scratch_keep_.clear();
        scratch_kernel_.clear();
        sees_.clear();
        seen_from_.clear();
        exit_base_w_.clear();
        static_stay_.clear();
        static_exit_p_.clear();
        last_damage_ms_.fill(-100000);
        threat_ring_.clear_all();
        last_step_ms_ = -1;
        ctx_last_step_ms_.fill(-1);
        round_spawn_origin_ = {kNoZone, kNoZone};
        round_spawn_ms_ = {-100000, -100000};
        stats_ = BeliefStats{};
    }

    void on_player_disconnect(int ent) {
        if (!loaded() || ent < 0 || ent >= kMaxEnts) return;
        roster_[static_cast<std::size_t>(ent)] = SlotRoster{};
        observers_[static_cast<std::size_t>(ent)] = ObserverPose{};
        last_damage_ms_[static_cast<std::size_t>(ent)] = -100000;
        clear_heard_shot_all(ent);
        clear_killbox_killer_all(ent);
        zero_enemy_all_contexts(ent);
        if (!teambased_) {
            const int ctx = ent;
            clear_context_all(ctx);
        }
        clear_killboxes_if_no_living_enemies();
    }

    bool loaded() const noexcept { return graph_ != nullptr && Z_ > 0u; }
    bool teambased() const noexcept { return teambased_; }
    std::uint32_t zone_count() const noexcept { return Z_; }
    std::size_t exit_count() const noexcept { return E_; }
    int context_count() const noexcept { return num_ctx_; }
    const botnav::btz::BtzGraph* graph() const noexcept { return graph_; }
    const botbtc1::Btc1Store* btc1() const noexcept { return btc1_; }
    const BeliefStats& stats() const noexcept { return stats_; }

    // Gate for forward-only.btc1 v2 window sightlines (bots_tact_vantages=0, OFF by default).
    void set_tact_vantages(bool v) noexcept {
        if (tact_vantages_ == v) return;
        tact_vantages_ = v;
        bump_all_e_vis_epochs();
    }
    bool tact_vantages() const noexcept { return tact_vantages_; }
    bool vantages_active() const noexcept {
        return tact_vantages_ && btc1_ != nullptr && btc1_->loaded() && !btc1_->vantages().empty();
    }

    // Forward-only .btc1 v2 window sightline fraction (enemy_room -> my_zone), 0 when OFF or absent.
    float btc1_window_vis(std::uint8_t enemy_room, std::uint8_t my_zone) const noexcept {
        if (!loaded() || !vantages_active() || enemy_room >= Z_ || my_zone >= Z_ || enemy_room == my_zone) {
            return 0.0f;
        }
        return btc1_->max_window_vis(static_cast<std::uint16_t>(enemy_room), static_cast<std::uint16_t>(my_zone));
    }

    // .3 helper: live incoming enemy.btc1 v2 window exposure onto my_zone.
    // Sums E[enemy_room] * max_window_vis(enemy_room -> my_zone) across distinct enemy rooms;
    // when filter_blind_side is true, keeps only windows whose direction from stand_pos sits
    // outside the front view cone (dot(dir_xy, watch_dir_xy) < front_cone_cos, default cos(55 deg)).
    float incoming_window_exposure(int ctx, std::uint8_t my_zone,
                                   bool filter_blind_side = false,
                                   const Vec3f& stand_pos = Vec3f{},
                                   const Vec3f& watch_pos = Vec3f{},
                                   float front_cone_cos = 0.57357644f) const noexcept {
        if (!loaded() || !vantages_active() || ctx < 0 || ctx >= num_ctx_ || my_zone >= Z_) return 0.0f;
        const std::size_t inc_n = btc1_->incoming_vantage_count(static_cast<std::uint16_t>(my_zone));
        if (inc_n == 0u) return 0.0f;
        const auto* inc = btc1_->incoming_vantage_data(static_cast<std::uint16_t>(my_zone));
        const float* E = expected_array(ctx);
        if (!inc || !E) return 0.0f;

        float wx = watch_pos.x - stand_pos.x;
        float wy = watch_pos.y - stand_pos.y;
        const float wlen = std::sqrt(wx * wx + wy * wy);
        const bool have_cone = filter_blind_side && (wlen > 1e-3f);
        if (have_cone) {
            wx /= wlen;
            wy /= wlen;
        }

        float max_vis_per_room[kMaxZones]{};
        std::uint8_t touched[kMaxZones]{};
        int touched_n = 0;
        const auto& vants = btc1_->vantages();
        for (std::size_t i = 0u; i < inc_n; ++i) {
            const auto& ref = inc[i];
            if (ref.from_zone >= Z_ || ref.from_zone == my_zone || ref.post_idx >= vants.size()) continue;
            if (have_cone) {
                const auto& vp = vants[ref.post_idx];
                const float dx = vp.window_aim_pos.x - stand_pos.x;
                const float dy = vp.window_aim_pos.y - stand_pos.y;
                const float dlen = std::sqrt(dx * dx + dy * dy);
                if (dlen > 1e-3f) {
                    const float cos_a = (dx * wx + dy * wy) / dlen;
                    if (cos_a >= front_cone_cos) continue;  // inside front cone — bot is already looking there!
                }
            }
            const auto rz = static_cast<std::uint8_t>(ref.from_zone);
            if (max_vis_per_room[rz] <= 0.0f) touched[touched_n++] = rz;
            if (ref.vis_frac > max_vis_per_room[rz]) max_vis_per_room[rz] = ref.vis_frac;
        }
        float sum = 0.0f;
        for (int k = 0; k < touched_n; ++k) {
            const std::uint8_t rz = touched[k];
            const float ez = E[rz];
            if (ez > 0.0f) sum += ez * max_vis_per_room[rz];
        }
        return sum;
    }

    // Switch team vs FFA mode cleanly if discovered on first frame_sync_v1 after map_init.
    bool set_teambased(bool teambased) {
        if (!loaded()) return false;
        if (teambased_ == teambased) return true;
        return on_map_init(graph_, teambased, btc1_);
    }

    // Map an observer/bot entity slot to its belief context index, or -1 if invalid/spectator.
    int context_for_ent(int ent) const noexcept {
        if (!loaded() || ent < 0 || ent >= kMaxEnts) return -1;
        if (teambased_) {
            const int team = roster_[static_cast<std::size_t>(ent)].team;
            if (team == kTeamAxis) return 0;
            if (team == kTeamAllies) return 1;
            return -1;
        }
#ifdef BELIEF_MUTANT_FFA_LEAKS_CONTEXT
        return 0;
#else
        return ent;
#endif
    }

    int context_for_team(int team) const noexcept {
        if (!loaded() || !teambased_) return -1;
        if (team == kTeamAxis) return 0;
        if (team == kTeamAllies) return 1;
        return -1;
    }

    // --------------------------------------------------------- Structural Anti-Cheat Inputs
    // Public scoreboard/match-state roster only (never takes enemy position or zone!).
    void set_slot_roster(int ent, int team, bool active, bool alive, std::int32_t now_ms) {
        if (!loaded() || ent < 0 || ent >= kMaxEnts) return;
        auto& r = roster_[static_cast<std::size_t>(ent)];
        const bool was_alive = r.alive;
        const int old_team = r.team;
        r.active = active;
        r.team = team;
        r.alive = active && alive && (team != kTeamSpectator);

        if (!r.alive) {
            observers_[static_cast<std::size_t>(ent)].alive = false;
            last_damage_ms_[static_cast<std::size_t>(ent)] = -100000;
            if (was_alive || old_team != r.team) {
                zero_enemy_all_contexts(ent);
                clear_killboxes_if_no_living_enemies();
            }
            return;
        }
        // Team switch while alive: clear stale slot tracking before initializing honest prior
        if (old_team != r.team) {
            zero_enemy_all_contexts(ent);
            clear_killboxes_if_no_living_enemies();
        }
        if (!was_alive || old_team != r.team) {
            last_damage_ms_[static_cast<std::size_t>(ent)] = -100000;
            init_respawn_priors_for_slot(ent, now_ms);
        }
    }

    // Friendly/self observer pose ONLY (updates sight-clearing only for observer's own context).
    void set_observer(int ent, std::uint8_t zone, float yaw_deg, float fov_cos,
                      bool in_smoke, bool alive, bool flashed = false, bool thermal_ok = false,
                      std::int32_t now_ms = -1) {
        if (!loaded() || ent < 0 || ent >= kMaxEnts) return;
        auto& o = observers_[static_cast<std::size_t>(ent)];
        const bool was_alive = o.alive;
        const std::uint8_t old_zone = o.zone;
        o.active = (zone < Z_);
        o.alive = alive && o.active;
        o.in_smoke = in_smoke;
        o.flashed = flashed;
        o.thermal_ok = thermal_ok;
        o.zone = o.active ? zone : kNoZone;
        o.yaw_deg = std::isfinite(yaw_deg) ? yaw_deg : 0.0f;
        o.fov_cos = std::isfinite(fov_cos) ? detail::clampf(fov_cos, -1.0f, 0.999f) : 0.35f;
        if (!o.alive) {
            o.prev_zone = kNoZone;
            o.last_entry_exit_id = kNoExit;
            o.last_entry_to_zone = kNoZone;
            o.last_entry_pos = Vec3f{};
            o.last_entry_ms = -100000;
        } else if (was_alive && old_zone < Z_ && o.zone < Z_ && o.zone != old_zone) {
            std::uint16_t ex_id = kNoExit;
            Vec3f ex_pos{};
            if (find_btz_exit(old_zone, o.zone, ex_id, ex_pos)) {
                o.prev_zone = old_zone;
                o.last_entry_exit_id = ex_id;
                o.last_entry_to_zone = o.zone;
                o.last_entry_pos = ex_pos;
                o.last_entry_ms = (now_ms >= 0) ? now_ms : ((last_step_ms_ >= 0) ? last_step_ms_ : 0);
            }
        }
    }

    // Public objective zones for mild exit-flow goal bias (per context, per team, or shared).
    void set_objectives_for_context(int ctx, const std::uint8_t* zones, std::size_t count) {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return;
        std::size_t n = 0;
        if (zones) {
            for (std::size_t i = 0; i < count && n < kMaxObjectives; ++i) {
                if (zones[i] < Z_) {
                    obj_zones_[static_cast<std::size_t>(ctx)][n++] = zones[i];
                }
            }
        }
        obj_counts_[static_cast<std::size_t>(ctx)] = n;
        rebuild_context_flow(ctx);
    }

    // Team-keyed helper aligned with belief_obj_v2(team_id, ...): 0=all/FFA, 1=axis, 2=allies.
    void set_objectives_for_team(int team_id, const std::uint8_t* zones, std::size_t count) {
        if (!loaded()) return;
        if (team_id == kTeamNone || !teambased_) {
            set_objectives_all(zones, count);
            return;
        }
        const int ctx = context_for_team(team_id);
        if (ctx >= 0) set_objectives_for_context(ctx, zones, count);
    }

    void set_objectives_all(const std::uint8_t* zones, std::size_t count) {
        if (!loaded()) return;
        for (int c = 0; c < num_ctx_; ++c) {
            set_objectives_for_context(c, zones, count);
        }
    }

    std::uint8_t round_spawn_origin(int ctx) const noexcept {
        return (ctx >= 0 && ctx < 2) ? round_spawn_origin_[static_cast<std::size_t>(ctx)] : kNoZone;
    }

    // Public fixed-spawn round-start opposing-spawn prior.
    // Concentrates 85% initial belief mass on public opposing spawn zones + 15% on 1-hop exits for every
    // tracked living enemy in team_ctx (0=axis, 1=allies), and caches the kernel for ~8 s so staggered
    // round-start spawns inherit it with proper Round 2+ now_ms momentum.
    bool seed_round_spawn_prior(int team_ctx, const std::uint8_t* opp_spawn_zones, std::uint32_t count,
                                std::int32_t now_ms = 0) noexcept {
        if (!loaded() || team_ctx < 0 || team_ctx >= num_ctx_ || !opp_spawn_zones || count == 0u) {
            return false;
        }
        std::array<std::uint8_t, kMaxZones> tag{};  // 0=none, 1=spawn, 2=1-hop adj
        std::uint32_t n_spawn = 0u;
        std::uint8_t first_z = kNoZone;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint8_t z = opp_spawn_zones[i];
            if (z < Z_ && tag[z] == 0u) {
                tag[z] = 1u;
                ++n_spawn;
                if (first_z == kNoZone) first_z = z;
            }
        }
        if (n_spawn == 0u) return false;

        std::uint32_t n_adj = 0u;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            if (tag[z] != 1u) continue;
            const auto ex = graph_->exit_slice(static_cast<std::uint8_t>(z));
            for (std::size_t ei = 0; ei < ex.second; ++ei) {
                const std::uint8_t nz = ex.first[ei].to_zone;
                if (nz < Z_ && tag[nz] == 0u) {
                    tag[nz] = 2u;
                    ++n_adj;
                }
            }
        }

        const float w_spawn = (n_adj > 0u) ? (0.85f / static_cast<float>(n_spawn))
                                           : (1.0f / static_cast<float>(n_spawn));
        const float w_adj = (n_adj > 0u) ? (0.15f / static_cast<float>(n_adj)) : 0.0f;
        float sum = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            const float v = (tag[z] == 1u) ? w_spawn : ((tag[z] == 2u) ? w_adj : 0.0f);
            scratch_kernel_[z] = v;
            sum += v;
        }
        if (sum <= 1e-6f) return false;
        const float inv = 1.0f / sum;
        for (std::uint32_t z = 0; z < Z_; ++z) scratch_kernel_[z] *= inv;

        if (teambased_ && team_ctx >= 0 && team_ctx < 2) {
            // Same-side S&D corridor attrition carryover (~38%), or full reset on halftime side-flip (>600 u)!
            const std::size_t ci = static_cast<std::size_t>(team_ctx);
            Vec3f cent{};
            for (std::uint32_t z = 0; z < Z_; ++z) {
                if (tag[z] != 1u) continue;
                const auto* zd = graph_->zone(static_cast<std::uint8_t>(z));
                if (zd) {
                    cent.x += zd->center[0];
                    cent.y += zd->center[1];
                    cent.z += zd->center[2];
                }
            }
            const float inv_n = 1.0f / static_cast<float>(n_spawn);
            cent.x *= inv_n;
            cent.y *= inv_n;
            cent.z *= inv_n;
            if (!round_carryover_applied_[ci]) {
                round_carryover_applied_[ci] = true;
                if (prev_spawn_centroid_valid_[ci] && corridor_attrition_.size() >= (ci + 1u) * Z_) {
                    const float dx = cent.x - prev_spawn_centroid_[ci].x;
                    const float dy = cent.y - prev_spawn_centroid_[ci].y;
                    const float dz = cent.z - prev_spawn_centroid_[ci].z;
                    const bool same_side = (dx * dx + dy * dy + dz * dz) <=
                                           (kAttritionSameSideMaxDistU * kAttritionSameSideMaxDistU);
                    const std::size_t abase = ci * Z_;
                    for (std::uint32_t z = 0; z < Z_; ++z) {
#ifdef BELIEF_MUTANT_ATTRITION_WIPED_BY_DWELL
                        (void)same_side;
                        corridor_attrition_[abase + z] = 0.0f;
#else
                        if (same_side) {
                            const float carried = corridor_attrition_[abase + z] * kAttritionRoundCarryover;
                            corridor_attrition_[abase + z] = (carried >= kAttritionCarryoverFloor) ? carried : 0.0f;
                        } else {
                            corridor_attrition_[abase + z] = 0.0f;
                        }
#endif
                    }
                }
                prev_spawn_centroid_[ci] = cent;
                prev_spawn_centroid_valid_[ci] = true;
            }
            for (std::uint32_t z = 0; z < Z_; ++z) {
                round_spawn_prior_[ci][z] = scratch_kernel_[z];
            }
            round_spawn_origin_[ci] = first_z;
            round_spawn_ms_[ci] = now_ms;
        }

        for (int e = 0; e < kMaxEnts; ++e) {
            if (!is_tracked_living_enemy(team_ctx, e)) continue;
            write_prob_slot(team_ctx, e, scratch_kernel_.data());
            auto& m = meta_at(team_ctx, e);
            m.last_pin_ms = -100000;
            m.last_pin_zone = kNoZone;
            m.origin_zone = first_z;
            m.origin_ms = now_ms;
            m.from_zone = kNoZone;
            m.from_ms = -100000;
        }
        recompute_expected(team_ctx);
        return true;
    }

    void add_smoke(const Vec3f& origin, float radius, std::int32_t start_ms,
                   std::int32_t duration_ms = kDefaultSmokeDurationMs) {
        if (!std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z)) return;
        if (!(radius > 0.0f)) return;
        if (duration_ms <= 0) duration_ms = kDefaultSmokeDurationMs;
        int slot = -1;
        std::int32_t oldest_t = 0x7FFFFFFF;
        int oldest_i = 0;
        for (int i = 0; i < kMaxSmokes; ++i) {
            if (!smokes_[static_cast<std::size_t>(i)].active) { slot = i; break; }
            if (smokes_[static_cast<std::size_t>(i)].start_ms < oldest_t) {
                oldest_t = smokes_[static_cast<std::size_t>(i)].start_ms;
                oldest_i = i;
            }
        }
        if (slot < 0) slot = oldest_i;
        smokes_[static_cast<std::size_t>(slot)] = SmokePlume{true, origin, radius, start_ms, duration_ms};
    }

    void clear_smokes() {
        for (auto& s : smokes_) s = SmokePlume{};
    }

    // Admitted Native Eyes sighting: pins ONLY p_{enemy_ent} in observer's context.
    // NEVER touches any other enemy slot (eliminates flanker erasure!).
    // seen_feet: the admitted last-seen feet position (contact.last_seen_pos), kept for last_sighting().
    // seen_vel: optional frozen velocity (ONLY readable by observer_ent itself, never teammates).
    // observer_pos: optional spotter world origin at pin time (used for teammate callout proximity).
    bool on_sight_pin(int observer_ent, int enemy_ent, std::uint8_t observed_zone, std::int32_t now_ms,
                      const Vec3f* seen_feet = nullptr, const Vec3f* seen_vel = nullptr,
                      const Vec3f* observer_pos = nullptr) {
        if (!loaded() || observed_zone >= Z_) return false;
        const int ctx = context_for_ent(observer_ent);
        if (ctx < 0 || !is_tracked_living_enemy(ctx, enemy_ent)) return false;

        float* pe = slot_prob_mut(ctx, enemy_ent);
        float* exp_out = &expected_[static_cast<std::size_t>(ctx) * Z_];
        for (std::uint32_t z = 0u; z < Z_; ++z) {
            const float nv = (z == observed_zone) ? 1.0f : 0.0f;
            const float ev = exp_out[z] - pe[z] + nv;
            exp_out[z] = (ev > 0.0f) ? ev : 0.0f;
            pe[z] = nv;
        }

        auto& m = meta_at(ctx, enemy_ent);
        const std::uint8_t before_zone = m.last_pin_zone;
        const std::int32_t before_ms = m.last_pin_ms;
        m.last_pin_ms = now_ms;
        m.last_pin_zone = observed_zone;
        m.observer_ent = observer_ent;
        personal_know_set(ctx, enemy_ent, observer_ent, now_ms);
        m.has_pin_feet = seen_feet && std::isfinite(seen_feet->x) && std::isfinite(seen_feet->y) &&
                         std::isfinite(seen_feet->z);
        if (m.has_pin_feet) m.pin_feet = *seen_feet;
        m.has_pin_vel = seen_vel && std::isfinite(seen_vel->x) && std::isfinite(seen_vel->y) &&
                        std::isfinite(seen_vel->z);
        m.pin_vel = m.has_pin_vel ? *seen_vel : Vec3f{};
        m.has_pin_observer_pos = observer_pos && std::isfinite(observer_pos->x) &&
                                 std::isfinite(observer_pos->y) && std::isfinite(observer_pos->z);
        if (m.has_pin_observer_pos) {
            m.pin_observer_pos = *observer_pos;
        } else if (observer_ent >= 0 && observer_ent < kMaxEnts &&
                   observers_[static_cast<std::size_t>(observer_ent)].zone < Z_) {
            const auto* ozd = graph_->zone(observers_[static_cast<std::size_t>(observer_ent)].zone);
            m.has_pin_observer_pos = (ozd != nullptr);
            if (ozd) m.pin_observer_pos = Vec3f{ozd->center[0], ozd->center[1], ozd->center[2]};
        } else {
            m.pin_observer_pos = Vec3f{};
        }
        m.origin_zone = motion_on_ ? note_move(m, before_zone, before_ms, observed_zone, now_ms) : observed_zone;
        m.origin_ms = now_ms;

#ifdef BELIEF_MUTANT_SIGHT_ERASES_FLANKER
        // Negative mutant: mimics pooled-soup flanker erasure by collapsing other enemies onto observed_zone!
        for (int other = 0; other < kMaxEnts; ++other) {
            if (other == enemy_ent || !is_tracked_living_enemy(ctx, other)) continue;
            float* po = slot_prob_mut(ctx, other);
            for (std::uint32_t z = 0; z < Z_; ++z) po[z] *= 0.10f;
            po[observed_zone] += 0.90f;
            normalize_slot(ctx, other);
        }
#endif

        ++stats_.pins;
#ifdef BELIEF_MUTANT_SIGHT_ERASES_FLANKER
        recompute_expected(ctx);
#else
        bump_e_vis_epoch(ctx);
#endif
        return true;
    }

    // Admitted heard gunfire / footstep / radar / teammate-death / damage-dir / heartbeat cue.
    // subject_ent_or_neg1 == -1 for anonymous cues; 0..17 only when the cue honestly identifies a slot.
    bool on_cue(int observer_ent, CueKind kind, std::uint8_t cue_zone, float conf_01,
                int subject_ent_or_neg1, std::int32_t now_ms);

    // Killfeed death: zeroes ONLY p_{victim_ent} across all contexts (exact conservation on all
    // other living enemies!), deposits killer-linked Active Killbox danger for victim's context,
    // immediately clears victim_ent's own Active Killbox share across opposing contexts, and clears
    // killboxes in any context with 0 remaining living enemies.
    void on_death(int victim_ent, std::uint8_t death_zone, int killer_ent, std::int32_t now_ms) {
        if (!loaded() || victim_ent < 0 || victim_ent >= kMaxEnts) return;

        // Record killer-linked Active Killbox + Entry-Edge Doorway Killbox + fair RecentDeath in victim's context before marking dead
        if (death_zone < Z_) {
            const int victim_ctx = context_for_ent(victim_ent);
            if (victim_ctx >= 0 && killer_ent != victim_ent) {
                const bool valid_enemy =
                    (killer_ent >= 0 && killer_ent < kMaxEnts && is_enemy_of_context(victim_ctx, killer_ent));
                const std::int8_t k_id = valid_enemy
                    ? static_cast<std::int8_t>(killer_ent)
                    : ((killer_ent < 0) ? static_cast<std::int8_t>(-1) : static_cast<std::int8_t>(-2));
                if (k_id != -2) {
                    add_killbox(victim_ctx, death_zone, k_id, 1.0f);
                    const std::size_t aidx = static_cast<std::size_t>(victim_ctx) * Z_ + death_zone;
                    if (aidx < corridor_attrition_.size()) {
                        corridor_attrition_[aidx] = std::min(kAttritionMax, corridor_attrition_[aidx] + 1.0f);
                    }
                }
                // & 2: resolve victim's crossed BTZ doorway into death_zone
                const auto& vo = observers_[static_cast<std::size_t>(victim_ent)];
                std::uint16_t entry_ex = kNoExit;
                std::uint8_t entry_from = kNoZone;
                Vec3f entry_pos{};
                const auto* dzd = graph_->zone(death_zone);
                const Vec3f d_ctr = dzd ? Vec3f{dzd->center[0], dzd->center[1], dzd->center[2]} : Vec3f{};
                if (vo.last_entry_exit_id != kNoExit && vo.last_entry_to_zone == death_zone &&
                    (last_step_ms_ < 0 ||
                     (now_ms >= vo.last_entry_ms && (now_ms - vo.last_entry_ms) <= kEntryKillboxWindowMs))) {
                    entry_ex = vo.last_entry_exit_id;
                    entry_from = vo.prev_zone;
                    entry_pos = vo.last_entry_pos;
                } else if (vo.zone < Z_ && vo.zone != death_zone) {
                    if (find_btz_exit(vo.zone, death_zone, entry_ex, entry_pos)) {
                        entry_from = vo.zone;
                    }
                }
#ifndef BELIEF_MUTANT_ENTRY_KB_NO_EXIT_TAG
                if (k_id != -2 && entry_ex != kNoExit && entry_ex < E_) {
                    add_entry_killbox(victim_ctx, entry_ex, entry_from, death_zone, entry_pos, k_id, 1.0f);
                }
#endif
                RecentDeath rd{};
                rd.pos = d_ctr;
                rd.entry_pos = (entry_ex != kNoExit) ? entry_pos : d_ctr;
                rd.from_zone = entry_from;
                rd.death_zone = death_zone;
                rd.entry_exit_id = entry_ex;
                rd.ms = now_ms;
                push_recent_death(victim_ctx, rd);
            }
        }

        roster_[static_cast<std::size_t>(victim_ent)].alive = false;
        observers_[static_cast<std::size_t>(victim_ent)].alive = false;
        observers_[static_cast<std::size_t>(victim_ent)].prev_zone = kNoZone;
        observers_[static_cast<std::size_t>(victim_ent)].last_entry_exit_id = kNoExit;
        observers_[static_cast<std::size_t>(victim_ent)].last_entry_to_zone = kNoZone;
        observers_[static_cast<std::size_t>(victim_ent)].last_entry_ms = -100000;
        last_damage_ms_[static_cast<std::size_t>(victim_ent)] = -100000;
        clear_heard_shot_all(victim_ent);
        zero_enemy_all_contexts(victim_ent);
#ifndef BELIEF_MUTANT_KILLBOX_NO_KILLER_CLEAR
        clear_killbox_killer_all(victim_ent);
#endif
        clear_killboxes_if_no_living_enemies();
        ++stats_.deaths;
    }

    // Honest self-damage notification: taking fire inside an Active Killbox resets survived-dwell clear.
    void on_damage_taken(int victim_ent, std::int32_t now_ms) {
        if (!loaded() || victim_ent < 0 || victim_ent >= kMaxEnts) return;
        last_damage_ms_[static_cast<std::size_t>(victim_ent)] = now_ms;
#ifndef BELIEF_MUTANT_KILLBOX_FIRE_STILL_CLEARS
        const int ctx = context_for_ent(victim_ent);
        const std::uint8_t vz = observers_[static_cast<std::size_t>(victim_ent)].zone;
        if (ctx >= 0 && vz < Z_) {
            killboxes_[static_cast<std::size_t>(ctx) * Z_ + vz].dwell_sec = 0.0f;
        }
#endif
    }

    // Menu 'Make them forget': clears Active Killboxes for ctx (or all contexts when ctx < 0).
    void clear_killboxes(int ctx = -1) noexcept {
        if (!loaded()) return;
        if (ctx < 0) {
            std::fill(killboxes_.begin(), killboxes_.end(), KillboxZone{});
            std::fill(killbox_total_.begin(), killbox_total_.end(), 0.0f);
            clear_entry_killboxes(-1);
            return;
        }
        if (ctx >= num_ctx_) return;
        const std::size_t base = static_cast<std::size_t>(ctx) * Z_;
        std::fill(killboxes_.begin() + base, killboxes_.begin() + base + Z_, KillboxZone{});
        std::fill(killbox_total_.begin() + base, killbox_total_.begin() + base + Z_, 0.0f);
        clear_entry_killboxes(ctx);
    }

    // O(1) active Entry-Edge / Doorway Killbox weight for (ctx, BTZ exit_id).
    float exit_killbox_at(int ctx, std::uint16_t exit_id) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || exit_id >= E_) return 0.0f;
        return exit_killbox_total_[static_cast<std::size_t>(ctx) * E_ + exit_id];
    }

    // Collect active killer-linked Entry-Edge Killboxes for ctx (for Polygon A* PortalExtra/LinkExtra).
    std::size_t collect_active_entry_killboxes(int ctx, EntryKillbox* out_buf, std::size_t max_n) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || !out_buf || max_n == 0u) return 0u;
        const auto& tbl = entry_killboxes_[static_cast<std::size_t>(ctx)];
        std::size_t n = 0u;
        for (const auto& ek : tbl) {
            if (ek.exit_id == kNoExit || ek.killer_ent == -2 || !(ek.weight > 0.0f)) continue;
            if (n >= max_n) break;
            out_buf[n++] = ek;
        }
        return n;
    }

    // Collect recent friendly deaths for ctx (newest-first, up to 8; strictly fair own-team data).
    std::size_t collect_recent_deaths(int ctx, RecentDeath* out_buf, std::size_t max_n) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || !out_buf || max_n == 0u) return 0u;
        const std::size_t ci = static_cast<std::size_t>(ctx);
        const std::size_t cnt = recent_death_count_[ci];
        if (cnt == 0u) return 0u;
        const std::size_t want = std::min(cnt, max_n);
        const std::size_t head = recent_death_head_[ci];
        for (std::size_t k = 0u; k < want; ++k) {
            const std::size_t idx = (head + kRecentDeathRingSize - 1u - k) % kRecentDeathRingSize;
            out_buf[k] = recent_deaths_[ci][idx];
        }
        return want;
    }

    // Public respawn event: initializes p_{ent} with an honest far-side prior distant from
    // each context's living observers (never reads hidden engine spawn point!).
    void on_respawn(int ent, std::int32_t now_ms) {
        if (!loaded() || ent < 0 || ent >= kMaxEnts) return;
        auto& r = roster_[static_cast<std::size_t>(ent)];
        if (!r.active || r.team == kTeamSpectator) return;
        r.alive = true;
        last_damage_ms_[static_cast<std::size_t>(ent)] = -100000;
        clear_heard_shot_all(ent);
        init_respawn_priors_for_slot(ent, now_ms);
        ++stats_.respawns;
    }

    // Deprecated compatibility no-op so old BNIR BeliefFight records parse and ignore cleanly.
    void on_fight(int /*ctx*/, std::uint8_t /*zone*/, float /*weight*/) noexcept {}

    // --------------------------------------------------------- 4 Hz Update Step & 5-Tick Staggered Slice (Spec 3)
    void step(std::int32_t now_ms, SmokeBlockedFn smoke_cb = nullptr, void* smoke_user = nullptr);
    void step_slice(std::int32_t now_ms, int phase_idx, int num_phases,
                    SmokeBlockedFn smoke_cb = nullptr, void* smoke_user = nullptr);

    // Subtract-before-add single-slot prob_ writer (prevents O(N*Z) spikes and respawn double-counting).
    void write_prob_slot(int ctx, int ent, const float* new_dist) noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || ent < 0 || ent >= kMaxEnts || !new_dist) return;
        float* pe = slot_prob_mut(ctx, ent);
        float* exp_out = &expected_[static_cast<std::size_t>(ctx) * Z_];
        const bool counted = is_tracked_living_enemy(ctx, ent);
        for (std::uint32_t z = 0u; z < Z_; ++z) {
            const float nv = counted ? new_dist[z] : 0.0f;
            const float ev = exp_out[z] - pe[z] + nv;
            exp_out[z] = (ev > 0.0f) ? ev : 0.0f;
            pe[z] = nv;
        }
        bump_e_vis_epoch(ctx);
    }

    std::uint64_t context_e_vis_epoch(int ctx) const noexcept {
        return (ctx >= 0 && ctx < kMaxContexts) ? ctx_e_vis_epoch_[static_cast<std::size_t>(ctx)] : 0u;
    }
    std::size_t personal_know_bytes() const noexcept { return personal_know_ms_.size() * sizeof(std::int32_t); }

    // Heatmap Redesign: O(1) cached clutch-scaled per-zone belief exposure E_vis[ctx][Z] in [0, 1].
    // Uses strictly honest expected_enemies (>= clutch-scaled floor) and fresh admitted sightings (<= 5 s).
    const float* exposure_array(int ctx, std::int32_t now_ms) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return nullptr;
        const std::size_t ci = static_cast<std::size_t>(ctx);
        if (e_vis_gen_[ci] != ctx_e_vis_epoch_[ci] ||
            (!teambased_ && (e_vis_ms_[ci] < 0 || now_ms < e_vis_ms_[ci] || (now_ms - e_vis_ms_[ci]) >= 250))) {
            recompute_exposure_ctx(ctx, now_ms);
        }
        return &e_vis_[ci * Z_];
    }

    float zone_exposure(int ctx, std::uint8_t z, std::int32_t now_ms) const noexcept {
        if (z >= Z_) return 0.0f;
        const float* arr = exposure_array(ctx, now_ms);
        return arr ? arr[z] : 0.0f;
    }

    // Proposal D+ WS2.3: Milliseconds since zone z was last actively cleared by a friendly sightline
    // (scratch_keep_[z] < 0.25f). Used for Outer-Wing Dead-Zone Curiosity probing (>= 12000 ms).
    std::int32_t zone_unseen_age_ms(int ctx, std::uint8_t z, std::int32_t now_ms) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || z >= Z_) return 0;
        const std::size_t off = static_cast<std::size_t>(ctx) * Z_ + z;
        if (off >= last_cleared_ms_.size()) return 0;
        const std::int32_t lc = last_cleared_ms_[off];
        if (lc < 0) return (now_ms >= 0) ? now_ms : 60000;
        return (now_ms >= lc) ? (now_ms - lc) : 0;
    }

    // Proposal D+ WS3.2: Strictly fair admitted unsuppressed HeardShot cache (<= 2.0 s) for Counter-Perch Flush.
    struct LastHeardShot {
        std::uint8_t zone = kNoZone;
        std::int32_t ms   = -100000;
    };
    struct HeardShotEntry {
        std::uint8_t zone    = kNoZone;
        std::int32_t ms      = -100000;
        std::int16_t subject = -1;
    };
    static constexpr std::size_t kHeardShotRingCap = 8u;

    LastHeardShot last_heard_shot(int ctx, int enemy_ent) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || enemy_ent < 0 || enemy_ent >= kMaxEnts) {
            return LastHeardShot{};
        }
        const std::size_t idx = static_cast<std::size_t>(ctx) * static_cast<std::size_t>(kMaxEnts) +
                                static_cast<std::size_t>(enemy_ent);
        return (idx < last_heard_shot_.size()) ? last_heard_shot_[idx] : LastHeardShot{};
    }

    bool find_recent_heard_shot(int ctx, std::int32_t now_ms, std::int32_t max_age_ms,
                                int subject_or_neg1, std::uint8_t& out_zone,
                                const Vec3f& victim_origin = Vec3f{},
                                const Vec3f& vdir_attacker_to_victim = Vec3f{}) const noexcept {
        out_zone = kNoZone;
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return false;
        // 1) Exact subject match from a loud (unsuppressed) shot explicitly attributed to subject_or_neg1
        if (subject_or_neg1 >= 0 && subject_or_neg1 < kMaxEnts) {
            const auto ls = last_heard_shot(ctx, subject_or_neg1);
            if (ls.zone < Z_ && ls.ms >= 0 && now_ms >= ls.ms && (now_ms - ls.ms) <= max_age_ms) {
                out_zone = ls.zone;
                return true;
            }
        }
        // 2) Anonymous heard shots (subject < 0): REQUIRE non-zero incoming damage direction vDir AND
        //    dot(norm2d(shot_zone - victim_origin), norm2d(-vDir)) >= 0.50 so unrelated gunfire across
        //    the map can NEVER falsely attribute a hit or leak an unseen shooter!
        const float vx = -vdir_attacker_to_victim.x;
        const float vy = -vdir_attacker_to_victim.y;
        const float vlen2 = vx * vx + vy * vy;
        const bool have_dir = (vlen2 > 1e-4f);
        const float inv_vlen = have_dir ? (1.0f / std::sqrt(vlen2)) : 0.0f;
        const float ux = vx * inv_vlen;
        const float uy = vy * inv_vlen;

        const auto& ring = recent_heard_shots_[static_cast<std::size_t>(ctx)];
        std::int32_t best_ms = -1;
        for (const auto& e : ring) {
            if (e.zone >= Z_ || e.ms < 0 || now_ms < e.ms || (now_ms - e.ms) > max_age_ms) continue;
            if (e.subject >= 0) {
                if (subject_or_neg1 < 0 || e.subject != subject_or_neg1) continue;
            } else {
                if (!have_dir || !graph_) continue;
                const auto* ezd = graph_->zone(e.zone);
                if (!ezd) continue;
                const float dx = ezd->center[0] - victim_origin.x;
                const float dy = ezd->center[1] - victim_origin.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 <= 1.0f) continue;
                const float dot = (dx * ux + dy * uy) / std::sqrt(d2);
                if (dot < 0.50f) continue;
            }
            if (e.ms > best_ms) {
                best_ms = e.ms;
                out_zone = e.zone;
            }
        }
        return out_zone < Z_;
    }

    int living_enemies_for_context(int ctx) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return 0;
        int n = 0;
        for (int e = 0; e < kMaxEnts; ++e) {
            if (is_tracked_living_enemy(ctx, e)) ++n;
        }
        return n;
    }

    // Vantage: Lightweight unclipped directional watcher query onto target_zone (NO noise-floor cutoff).
    // Returns both unclipped watch danger and the exact top outward zone (z != target_zone) watching target_zone.
    // When bots_tact_vantages is ON and a .btc1 v2 window watches target_zone, returns its exact outer window_aim_pos
    // (with light per-bot/time twin-window tie rotation).
    WatcherQuery top_watcher_zone(int ctx, std::uint8_t target_zone,
                                  int tie_seed = -1, std::int32_t now_ms = 0) const noexcept;

    WatcherQuery query_top_watcher(int bot_ent, std::uint8_t target_zone, std::int32_t now_ms = 0) const noexcept {
        const int ctx = context_for_ent(bot_ent);
        return (ctx >= 0) ? top_watcher_zone(ctx, target_zone, bot_ent, now_ms) : WatcherQuery{};
    }

    // Pillar 5a: Static Map Centrality in [0, 1], computed once at map load from .btz shortest paths.
    float zone_centrality(std::uint8_t z) const noexcept {
        if (!loaded() || z >= Z_) return 0.0f;
        return centrality_[z];
    }

    const float* centrality_array() const noexcept {
        return loaded() ? centrality_.data() : nullptr;
    }

    // --------------------------------------------------------- O(1) Distribution & Heat Reads
    float expected_enemies(int ctx, std::uint8_t z) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || z >= Z_) return 0.0f;
        return expected_[static_cast<std::size_t>(ctx) * Z_ + z];
    }

    const float* expected_array(int ctx) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return nullptr;
        return &expected_[static_cast<std::size_t>(ctx) * Z_];
    }

    float slot_prob_at(int ctx, int enemy_ent, std::uint8_t z) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || enemy_ent < 0 || enemy_ent >= kMaxEnts || z >= Z_) {
            return 0.0f;
        }
        return slot_prob(ctx, enemy_ent)[z];
    }

    SightingQuery last_sighting(int ctx, int enemy_ent,
                                const TeammateCalloutFilter* filter = nullptr) const noexcept {
        SightingQuery out{};
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || !is_tracked_living_enemy(ctx, enemy_ent)) return out;
        const auto& m = meta_at(ctx, enemy_ent);
        if (m.last_pin_ms < 0 || m.last_pin_zone >= Z_) return out;
        const auto* zd = graph_->zone(m.last_pin_zone);
#ifdef BELIEF_MUTANT_SIGHTING_IS_THE_ZONE_CENTRE
        Vec3f feet{zd->center[0], zd->center[1], zd->center[2]};
#else
        Vec3f feet = m.has_pin_feet ? m.pin_feet : Vec3f{zd->center[0], zd->center[1], zd->center[2]};
#endif
        bool is_teammate_pin = false;
        if (filter && filter->enabled && m.observer_ent != filter->bot_ent) {
            is_teammate_pin = true;
#ifndef BELIEF_MUTANT_BACKDOOR_IGNORES_FILTER
            if (!teammate_pin_allowed(m, feet, *filter)) return out;
            feet = blur_teammate_feet(feet, filter->bot_ent, enemy_ent, m.last_pin_ms, filter->blur_u);
#endif
        }
        out.ok = true;
        out.zone_id = m.last_pin_zone;
        out.seen_ms = m.last_pin_ms;
        out.observer_ent = m.observer_ent;
        out.has_pin_vel = is_teammate_pin ? false : m.has_pin_vel;
        out.pin_vel = is_teammate_pin ? Vec3f{} : m.pin_vel;
        out.feet = feet;
        return out;
    }

    // Pure static-geometry overlooks & .btc1 windows watching bot_zone (ZERO live E[z] reads).
    // Sorted descending by static vis_frac (vantages prioritized on ties), deduplicated by from_zone.
    std::size_t collect_static_overlooks(std::uint8_t bot_zone, StaticOverlook* out,
                                         std::size_t cap, float min_vis = 0.25f) const noexcept {
        if (!loaded() || !out || cap == 0u || bot_zone >= Z_) return 0u;
        std::array<StaticOverlook, kMaxZones> cands{};
        std::array<int, kMaxZones> by_zone{};
        by_zone.fill(-1);
        std::size_t n = 0u;

        auto upsert = [&](std::uint8_t fz, const Vec3f& pt, float vf, bool from_vantage) noexcept {
            if (fz >= Z_ || fz == bot_zone || vf < min_vis) return;
            const int prev = by_zone[fz];
            if (prev < 0) {
                by_zone[fz] = static_cast<int>(n);
                cands[n++] = StaticOverlook{pt, fz, vf, from_vantage};
            } else {
                auto& cur = cands[static_cast<std::size_t>(prev)];
                if (vf > cur.vis_frac || (vf == cur.vis_frac && from_vantage && !cur.from_vantage)) {
                    cur = StaticOverlook{pt, fz, vf, from_vantage};
                }
            }
        };

        if (vantages_active()) {
            const std::size_t inc_n = btc1_->incoming_vantage_count(static_cast<std::uint16_t>(bot_zone));
            const auto* inc = btc1_->incoming_vantage_data(static_cast<std::uint16_t>(bot_zone));
            const auto& vants = btc1_->vantages();
            if (inc) {
                for (std::size_t i = 0u; i < inc_n; ++i) {
                    if (inc[i].from_zone >= Z_ || inc[i].post_idx >= vants.size()) continue;
                    const auto& vp = vants[inc[i].post_idx];
                    upsert(static_cast<std::uint8_t>(inc[i].from_zone),
                           Vec3f{vp.window_aim_pos.x, vp.window_aim_pos.y, vp.window_aim_pos.z},
                           inc[i].vis_frac, true);
                }
            }
        }

        for (std::uint32_t z = 0u; z < Z_; ++z) {
            if (z == bot_zone) continue;
            const float tv = graph_->threat_vis_frac(static_cast<std::uint8_t>(z), bot_zone);
            if (tv < min_vis) continue;
            const auto* zd = graph_->zone(static_cast<std::uint8_t>(z));
            if (!zd) continue;
            const bool has_ov = (zd->overlook[0] != 0.0f || zd->overlook[1] != 0.0f || zd->overlook[2] != 0.0f);
            const float* base = has_ov ? zd->overlook : zd->center;
            upsert(static_cast<std::uint8_t>(z), Vec3f{base[0], base[1], base[2] + 50.0f}, tv, false);
        }

#ifdef BELIEF_MUTANT_OVERLOOK_USES_LIVE_EZ
        if (num_ctx_ > 0) {
            const float* E0 = expected_array(0);
            for (std::size_t i = 0u; i < n; ++i) {
                cands[i].vis_frac *= (0.1f + E0[cands[i].from_zone]);
            }
        }
#endif

        std::sort(cands.begin(), cands.begin() + static_cast<std::ptrdiff_t>(n),
                  [](const StaticOverlook& a, const StaticOverlook& b) {
                      if (a.vis_frac != b.vis_frac) return a.vis_frac > b.vis_frac;
                      if (a.from_vantage != b.from_vantage) return a.from_vantage;
                      return a.from_zone < b.from_zone;
                  });
        const std::size_t ret = (n < cap) ? n : cap;
        for (std::size_t i = 0u; i < ret; ++i) out[i] = cands[i];
        return ret;
    }

    // ---- Push Corner Clearing v2.1 Query & ThreatCueRing API (Beat 2 body-glue seam) ----

    // Records an admitted 3D world-space threat cue into observer_ent's context ring (zero heap).
    // true_zone MUST be the shooter's/event's true zone BEFORE any per-bot blur!
    bool record_threat_cue(int observer_ent, botpush::RingCueKind kind, const Vec3f& true_pos,
                           std::uint8_t true_zone, std::int32_t now_ms,
                           float conf = 0.7f, int subject_ent = -1) noexcept {
        if (!loaded() || true_zone >= Z_) return false;
        const int ctx = context_for_ent(observer_ent);
        if (ctx < 0 || ctx >= num_ctx_) return false;
#ifndef BELIEF_MUTANT_RECORD_THREAT_CUE_NO_PERSONAL_STAMP
        if (observer_ent >= 0 && observer_ent < kMaxEnts &&
            subject_ent >= 0 && subject_ent < kMaxEnts &&
            is_tracked_living_enemy(ctx, subject_ent)) {
            personal_know_set(ctx, subject_ent, observer_ent, now_ms);
        }
#endif
        return threat_ring_.record(ctx, kind, botedge::V3{true_pos.x, true_pos.y, true_pos.z},
                                   true_zone, now_ms, conf, subject_ent);
    }

    // Read-only view of the static 8-slot per-context ThreatCueRing for botpush::Table::step().
    const botpush::ThreatCueRing& threat_ring() const noexcept {
        return threat_ring_;
    }

    // Safe O(1) expected_enemies lookup matching botpush::Table::step()'s expected_fn(ctx, zone_id).
    float expected_enemies_at(int ctx, std::uint8_t zone_id) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || zone_id >= Z_) return 0.0f;
        return expected_[static_cast<std::size_t>(ctx) * Z_ + zone_id];
    }

    // Collects all admitted sightings of living enemies visible to bot_ent's belief context into out[0..n).
    // Privacy guard: pin_vel is populated ONLY when m.observer_ent == bot_ent (own eyes), never for teammates.
    std::size_t collect_push_sightings(int bot_ent, botpush::SightingCue* out, std::size_t cap) const noexcept {
        if (!loaded() || !out || cap == 0u) return 0u;
        const int ctx = context_for_ent(bot_ent);
        if (ctx < 0 || ctx >= num_ctx_) return 0u;
        std::size_t n = 0u;
        for (int e = 0; e < kMaxEnts && n < cap; ++e) {
            if (!is_tracked_living_enemy(ctx, e)) continue;
            const auto& m = meta_at(ctx, e);
            if (m.last_pin_ms < 0 || m.last_pin_zone >= Z_) continue;
            botpush::SightingCue sc{};
            sc.enemy_ent = e;
            sc.observer_ent = m.observer_ent;
            sc.zone_id = m.last_pin_zone;
            sc.seen_ms = m.last_pin_ms;
            const auto* zd = graph_->zone(m.last_pin_zone);
            const Vec3f feet = m.has_pin_feet ? m.pin_feet : Vec3f{zd->center[0], zd->center[1], zd->center[2]};
            sc.pin_feet = botedge::V3{feet.x, feet.y, feet.z};
#ifdef BELIEF_MUTANT_LEAKS_PIN_VEL_TO_TEAMMATE
            const bool allow_vel = m.has_pin_vel;
#else
            const bool allow_vel = m.has_pin_vel && (m.observer_ent == bot_ent);
#endif
            sc.has_pin_vel = allow_vel;
            if (allow_vel) {
                sc.pin_vel = botedge::V3{m.pin_vel.x, m.pin_vel.y, m.pin_vel.z};
            }
            out[n++] = sc;
        }
        return n;
    }

    // Collects walkable .btz exits of my_zone scored by walk_time_ds(cue_zone, to_zone) + travel_ds for botedge Step 4.
    std::size_t collect_walkable_portals(std::uint8_t my_zone, std::uint8_t cue_zone,
                                         botedge::PortalExit* out, std::size_t cap) const noexcept {
        if (!loaded() || !out || cap == 0u || my_zone >= Z_ || cue_zone >= Z_ || my_zone == cue_zone) return 0u;
        const auto ex_slice = graph_->exit_slice(my_zone);
        std::size_t n = 0u;
        for (std::size_t i = 0u; i < ex_slice.second && n < cap; ++i) {
            const auto& ex = ex_slice.first[i];
            if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= Z_) continue;
            const std::uint16_t wd = graph_->walk_time_ds(cue_zone, ex.to_zone);
            if (wd == kWalkUnreachable) continue;
            const std::uint32_t sum = static_cast<std::uint32_t>(wd) + static_cast<std::uint32_t>(ex.travel_ds);
            botedge::PortalExit pe{};
            pe.center = botedge::V3{ex.center[0], ex.center[1], ex.center[2]};
            pe.to_zone = ex.to_zone;
            pe.total_ds = (sum >= botedge::kUnreachDs) ? static_cast<std::uint16_t>(botedge::kUnreachDs - 1u)
                                                       : static_cast<std::uint16_t>(sum);
            pe.walkable = true;
            out[n++] = pe;
        }
        return n;
    }

    // The zone this enemy was seen to move out of, or kNoZone: only with motion on, for the zone change behind his
    // current origin, and up to kMomentumWindowMs after his last sighting.
    std::uint8_t moved_from(int ctx, int enemy_ent, std::int32_t now_ms) const noexcept {
        if (!motion_on_ || !loaded() || ctx < 0 || ctx >= num_ctx_ || !is_tracked_living_enemy(ctx, enemy_ent)) {
            return kNoZone;
        }
        const auto& m = meta_at(ctx, enemy_ent);
        if (m.from_zone >= Z_ || m.origin_zone != m.from_zone || now_ms < m.origin_ms ||
            (now_ms - m.origin_ms) > kMomentumWindowMs) {
            return kNoZone;
        }
        return m.from_zone;
    }

    // Stage B: Pure const zero-alloc 1-2 hop moving- query (never mutates prob_/expected_!).
    // Projects ONLY confirmed moving enemies (recent zone transition via moved_from() within kMotionHoldMs and
    // non-stationary velocity when known) strictly forward along kLinkWalk exits increasing walk_time_ds(from_zone, z),
    // gated by TeammateCalloutFilter. Unseen spawns, single-pin sightings, sound-only cues, and stationary campers return 0.
    float projected_moving_arrival(int ctx, std::uint8_t target_zone,
                                   std::int32_t now_ms, int max_hops,
                                   const TeammateCalloutFilter* filter = nullptr) const noexcept;

    float slot_prob_sum(int ctx, int enemy_ent) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || enemy_ent < 0 || enemy_ent >= kMaxEnts) return 0.0f;
        const float* pe = slot_prob(ctx, enemy_ent);
        float s = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) s += pe[z];
        return s;
    }

    // O(1) Active Killbox danger read (replaces blind 45 s death_heat)
    float killbox_at(int ctx, std::uint8_t z) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || z >= Z_) return 0.0f;
        return killbox_total_[static_cast<std::size_t>(ctx) * Z_ + z];
    }

    const float* killbox_array(int ctx) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return nullptr;
        return &killbox_total_[static_cast<std::size_t>(ctx) * Z_];
    }

    // Component 2: 25-second Corridor Attrition Memory (independent of 1.75 s dwell / single-killer clear)
    float attrition_at(int ctx, std::uint8_t z) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_ || z >= Z_) return 0.0f;
        const std::size_t idx = static_cast<std::size_t>(ctx) * Z_ + z;
        return (idx < corridor_attrition_.size()) ? corridor_attrition_[idx] : 0.0f;
    }

    const float* attrition_array(int ctx) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return nullptr;
        const std::size_t base = static_cast<std::size_t>(ctx) * Z_;
        return (base + Z_ <= corridor_attrition_.size()) ? &corridor_attrition_[base] : nullptr;
    }

    // Compatibility aliases: death_heat_* reads Active Killbox (fight_heat_* retired completely).
    float death_heat_at(int ctx, std::uint8_t z) const noexcept { return killbox_at(ctx, z); }
    const float* death_heat_array(int ctx) const noexcept { return killbox_array(ctx); }

    // --------------------------------------------------------- High-Level Tactical Queries (Spec B §3.3)
    // 1. Pre-Aim / Corner Clearing: highest threat_vis[my_Z][z] * E[z] across visible/adjacent exits,
    // plus reverse-lookup of incoming .btc1 v2 windows watching my_zone (returning exact outer window_aim_pos).
    PreaimQuery query_preaim(int bot_ent, std::uint8_t my_zone, std::int32_t now_ms = 0,
                             const TeammateCalloutFilter* filter = nullptr,
                             const Vec3f* observer_origin = nullptr,
                             const Vec3f* travel_dir = nullptr,
                             float min_travel_dot = -2.0f) const noexcept;

    // 2. Honest Grenade Throw (>= 0.6 bar): E[z] * min(1, A_blast / walkable_area[z]) >= 0.6
    // Set min_dist=0, max_dist=1e9f for map-wide evaluation (e.g. replay HUD); live bots use
    // min_dist > blast_r + 80 u .. max_dist ~1100 u to avoid self-frag and out-of-range picks.
    GrenadeQuery query_grenade(int bot_ent, std::uint8_t my_zone,
                               float blast_r = kDefaultBlastRadius,
                               float min_dist = 336.0f,
                               float max_dist = 1100.0f) const noexcept {
        GrenadeQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || !(blast_r > 0.0f)) return out;

        const float a_blast = kPi * blast_r * blast_r;
        const float min_d2 = (min_dist > 0.0f) ? (min_dist * min_dist) : 0.0f;
        const float max_d2 = (max_dist > 0.0f) ? (max_dist * max_dist) : 1e30f;
        const auto* my_zd = (my_zone < Z_) ? graph_->zone(my_zone) : nullptr;
        const float* E = expected_array(ctx);

        float best_score = 0.0f;
        float best_raw = 0.0f;
        std::uint8_t best_z = kNoZone;

        for (std::uint32_t z = 0; z < Z_; ++z) {
            const float ez = E[z];
            if (ez <= 1e-4f) continue;
            const auto* zd = graph_->zone(static_cast<std::uint8_t>(z));
            if (my_zd) {
                const float d2 = detail::dist_sq_3d(my_zd->center, zd->center);
                if (d2 < min_d2 || d2 > max_d2) continue;
            }
#ifdef BELIEF_MUTANT_SKIP_BLAST_AREA_SCALE
            const float area_scale = 1.0f;
            (void)a_blast;
#else
            const float zone_area = std::max(1.0f, zd->walkable_area);
            const float area_scale = std::min(1.0f, a_blast / zone_area);
#endif
            const float expected_in_blast = ez * area_scale;
            if (expected_in_blast > best_score) {
                best_score = expected_in_blast;
                best_raw = ez;
                best_z = static_cast<std::uint8_t>(z);
            }
        }
        if (best_z == kNoZone) return out;
        const auto* bzd = graph_->zone(best_z);
        out.zone_id = best_z;
        out.target_pt = Vec3f{bzd->center[0], bzd->center[1], bzd->center[2] + 16.0f};
        out.expected_in_blast = best_score;
        out.raw_expected = best_raw;
        out.ok = (best_score >= kGrenadeSurenessMin);
        return out;
    }

    // 3. Honest Location Killstreak / Airstrike (>= 1.5 bar):
    //    sum_{z in strike_r} E[z] * sky_exposure[z] >= 1.5 — NEVER bombs indoor/underground tunnels!
    StreakQuery query_airstrike(int bot_ent, float strike_r = kDefaultStrikeRadius) const noexcept {
        StreakQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || !(strike_r > 0.0f)) return out;
        return query_airstrike_ctx(ctx, strike_r);
    }

    StreakQuery query_airstrike_ctx(int ctx, float strike_r = kDefaultStrikeRadius) const noexcept;

    // 4. Flanking Danger Exposure at zone_id: sum_t threat_vis[t][zone_id] * E[t]
    FlankExposureQuery query_flank_exposure(int bot_ent, std::uint8_t zone_id) const noexcept {
        FlankExposureQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || zone_id >= Z_) return out;

        const float* E = expected_array(ctx);
        float threat = 0.0f;
        for (std::uint32_t t = 0; t < Z_; ++t) {
            const float et = E[t];
            if (et <= 1e-4f) continue;
            threat += graph_->threat_vis_frac(static_cast<std::uint8_t>(t), zone_id) * et;
        }
        out.ok = true;
        out.zone_id = zone_id;
        out.flank_exposure = threat;
        out.expected_enemies = E[zone_id];
        out.death_heat = death_heat_at(ctx, zone_id);
        return out;
    }

    // 5. High Ground & Dominant Overlooks (Spec B §3.3 + nav-b094 kind=0)
    // Optional skip_mask (length skip_len): zones with skip_mask[z] != 0 are excluded (nullptr = bit-identical legacy).
    HighgroundQuery query_highground(int bot_ent, std::uint8_t my_zone,
                                     std::uint16_t max_walk_ds = 80u,
                                     const std::uint8_t* skip_mask = nullptr,
                                     std::size_t skip_len = 0u) const noexcept;

    // 6. Retreat / Reload Cover (min incoming threat_vis * E[t], nav-b094 kind=1)
    // Optional skip_mask (length skip_len): zones with skip_mask[z] != 0 are excluded (nullptr = bit-identical legacy).
    CoverQuery query_cover(int bot_ent, std::uint8_t my_zone,
                           std::uint16_t max_walk_ds = 40u,
                           const std::uint8_t* skip_mask = nullptr,
                           std::size_t skip_len = 0u) const noexcept {
        CoverQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || my_zone >= Z_) return out;

        const float* E = expected_array(ctx);
        float best_cost = 1e30f;
        float best_threat = 0.0f;
        std::uint8_t best_z = kNoZone;

        NearAreas near_by;
        find_near(my_zone, max_walk_ds, near_by);
        sum_rows<false>(seen_from_, E, near_by);
#ifdef BELIEF_MUTANT_SKIP_MASK_IGNORED_HG_COVER
        (void)skip_mask;
        (void)skip_len;
#endif
        for (std::size_t i = 0; i < near_by.n; ++i) {
            const std::uint32_t z = near_by.z[i];
#ifndef BELIEF_MUTANT_SKIP_MASK_IGNORED_HG_COVER
            if (skip_mask && z < skip_len && skip_mask[z] != 0u) continue;
#endif
            const std::uint16_t wd = near_by.wd[i];
            const float threat = near_by.sum[i];
            // Prefer low incoming threat + low immediate enemy occupancy + short sprint
            const float cost = threat + 1.5f * E[z] + 0.01f * static_cast<float>(wd);
            if (cost < best_cost) {
                best_cost = cost;
                best_threat = threat;
                best_z = static_cast<std::uint8_t>(z);
            }
        }
        if (best_z == kNoZone) return out;
        const auto* bzd = graph_->zone(best_z);
        const float* pt = (bzd->cover_count > 0u) ? bzd->cover_pos[0] : bzd->center;
        out.ok = true;
        out.zone_id = best_z;
        out.cover_pt = Vec3f{pt[0], pt[1], pt[2]};
        out.incoming_threat = best_threat;
        out.sky_exposure = bzd->sky_exposure;
        return out;
    }

    // 7. Enemy Killstreak Indoor Shelter (max 1 - sky_exposure nearby, kind=2)
    ShelterQuery query_streak_shelter(int bot_ent, std::uint8_t my_zone,
                                      std::uint16_t max_walk_ds = 80u) const noexcept {
        ShelterQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || my_zone >= Z_) return out;

        // Already sheltered under a roof (sky_exposure < 0.35): stay put (walk_ds = 0) instead of
        // walking into a cramped stairwell or cubby!
        const auto* my_zd = graph_->zone(my_zone);
        if (my_zd->sky_exposure < 0.35f) {
            out.ok = true;
            out.zone_id = my_zone;
            out.shelter_pt = Vec3f{my_zd->center[0], my_zd->center[1], my_zd->center[2]};
            out.sky_exposure = my_zd->sky_exposure;
            out.walk_ds = 0u;
            return out;
        }

        // Prefer real indoor rooms (>= 25,000 sq u) over cramped stairwells/cubbies (~10-12k sq u)
        // when a larger low-sky room exists within reasonable walk distance.
        constexpr float kShelterRoomAreaRef = 25000.0f;
        float best_score = -1.0f;
        std::uint8_t best_z = kNoZone;
        std::uint16_t best_wd = kWalkUnreachable;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            const std::uint16_t wd = graph_->walk_time_ds(my_zone, static_cast<std::uint8_t>(z));
            if (wd == kWalkUnreachable || wd > max_walk_ds) continue;
            const auto* zd = graph_->zone(static_cast<std::uint8_t>(z));
            const float shelter = 1.0f - zd->sky_exposure;
            if (shelter <= 0.10f) continue;
            const float area_scale = (zd->walkable_area >= kShelterRoomAreaRef)
                ? 1.0f
                : detail::clampf(zd->walkable_area / kShelterRoomAreaRef, 0.25f, 1.0f);
            const float score = (shelter * area_scale) / (1.0f + 0.03f * static_cast<float>(wd));
            if (score > best_score) {
                best_score = score;
                best_z = static_cast<std::uint8_t>(z);
                best_wd = wd;
            }
        }
        if (best_z == kNoZone) return out;
        const auto* bzd = graph_->zone(best_z);
        out.ok = true;
        out.zone_id = best_z;
        out.shelter_pt = Vec3f{bzd->center[0], bzd->center[1], bzd->center[2]};
        out.sky_exposure = bzd->sky_exposure;
        out.walk_ds = best_wd;
        return out;
    }

    // 8. Hunt / Roam Target (highest reachable E[z] discounted by travel time, nav-b094 kind=3)
    // Optional skip_mask (length skip_len): zones with skip_mask[z] != 0 are skipped (Noise Step 2 bots_hunt_spread).
    // Optional ally_cluster_counts (length ally_len): lightweight physical teammate-cluster discounting during
    // target selection (nullptr = bit-identical non-TDM parity).
    // Optional lane_weight (length lane_weight_len): legacy multiplicative tie-break (nullptr = unused).
    // Rule 2 (Pure 3D Fight-Surrounding): when killbox_damp > 0, dampens direct stepping into active
    // killboxes and awards surround score to cold (kb < 0.8) adjacent doorways/overlooks (<= 65 ds, >= 1 cold
    // escape walk exit, outside spawn_excl), with an anti-doorway-ping-pong guard if my_zone already surrounds hz.
    HuntQuery query_hunt(int bot_ent, std::uint8_t my_zone,
                         const std::uint8_t* skip_mask = nullptr, std::size_t skip_len = 0u,
                         const std::uint8_t* ally_cluster_counts = nullptr, std::size_t ally_len = 0u,
                         const float* lane_weight = nullptr, std::size_t lane_weight_len = 0u,
                         const TeammateCalloutFilter* filter = nullptr,
                         float killbox_damp = 0.0f,
                         const std::uint8_t* spawn_excl = nullptr, std::size_t spawn_excl_len = 0u,
                         std::uint64_t hunt_seed = 0u,
                         float hot_ignore_ally_e = 0.0f) const noexcept {
        HuntQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || my_zone >= Z_) return out;

        const float* E = expected_array(ctx);
        std::array<float, kMaxZones> hidden_mass{};
        bool use_hidden = false;
#ifndef BELIEF_MUTANT_PREAIM_IGNORES_FILTER
        if (filter && filter->enabled) {
            use_hidden = true;
            compute_hidden_mass(ctx, *filter, hidden_mass);
        }
#else
        (void)filter;
#endif
        auto eff_expected = [&](std::uint32_t z) noexcept -> float {
            const float raw = E[z];
            if (!use_hidden) return raw;
            const float rem = raw - hidden_mass[z];
            return (rem > 0.0f) ? rem : 0.0f;
        };

        auto has_walk_link = [&](std::uint8_t from_z, std::uint8_t to_z) noexcept -> bool {
            const auto sl = graph_->exit_slice(from_z);
            for (std::size_t i = 0u; i < sl.second; ++i) {
                if (sl.first[i].link_kind == botnav::btz::kLinkWalk && sl.first[i].to_zone == to_z) return true;
            }
            return false;
        };

        const float* KB = killbox_array(ctx);
        std::array<float, kMaxZones> surround_e{};
        if (killbox_damp > 0.0f && KB != nullptr) {
#ifndef BELIEF_MUTANT_W2_HUNT_NO_SURROUND
            const float my_kb = KB[my_zone];
            for (std::uint32_t hz = 0u; hz < Z_; ++hz) {
                if (KB[hz] < 0.8f) continue;
                const float ehz = eff_expected(hz);
                if (ehz <= 0.05f) continue;
                const std::uint8_t hzb = static_cast<std::uint8_t>(hz);
                const float contrib = 0.72f * ehz;

                // Anti-doorway-ping-pong guard: if my_zone is already cold and borders or overlooks hz (<= 65 ds),
                // hold this surround angle instead of pacing to a sibling doorway around the same plaza.
                if (my_kb < 0.8f) {
                    const std::uint16_t wd_mh = graph_->walk_time_ds(my_zone, hzb);
                    const bool my_surrounds =
                        (wd_mh != kWalkUnreachable && wd_mh <= 65u) &&
                        (graph_->threat_vis_frac(my_zone, hzb) >= 0.15f || has_walk_link(my_zone, hzb));
                    if (my_surrounds) continue;
                }

                for (std::uint32_t n = 0u; n < Z_; ++n) {
                    if (contrib <= surround_e[n]) continue;
                    if (n == my_zone || n == hz || KB[n] >= 0.8f) continue;
                    if (skip_mask && n < skip_len && skip_mask[n] != 0u) continue;
                    if (spawn_excl && n < spawn_excl_len && spawn_excl[n] != 0u) continue;
                    const std::uint8_t nb = static_cast<std::uint8_t>(n);
                    const std::uint16_t wd_nh = graph_->walk_time_ds(nb, hzb);
                    if (wd_nh == kWalkUnreachable || wd_nh > 65u) continue;
                    if (graph_->threat_vis_frac(nb, hzb) < 0.15f && !has_walk_link(nb, hzb)) continue;

                    // Escape-exit guard: reject dead-end closets whose only exit dumps back into hz or another killbox.
                    bool has_cold_escape = false;
                    const auto n_ex = graph_->exit_slice(nb);
                    for (std::size_t ei = 0u; ei < n_ex.second; ++ei) {
                        if (n_ex.first[ei].link_kind != botnav::btz::kLinkWalk) continue;
                        const std::uint8_t ez_to = n_ex.first[ei].to_zone;
                        if (ez_to >= Z_ || ez_to == hzb) continue;
                        if (KB[ez_to] < 0.8f) {
                            has_cold_escape = true;
                            break;
                        }
                    }
                    if (!has_cold_escape) continue;

                    surround_e[n] = contrib;
                }
            }
#else
            (void)spawn_excl;
            (void)spawn_excl_len;
            (void)has_walk_link;
#endif
        } else {
            (void)spawn_excl;
            (void)spawn_excl_len;
            (void)has_walk_link;
        }

#ifndef BELIEF_MUTANT_HUNT_LINEAR_ARGMAX
        struct HuntCand {
            std::uint8_t zone_id = kNoZone;
            float score = 0.0f;
            std::uint16_t wd = kWalkUnreachable;
            float eff_e = 0.0f;
            bool surrounded = false;
        };
        const bool use_sublinear_softmax = (hunt_seed != 0u);
        constexpr std::size_t kTopK = 6u;
        HuntCand top[kTopK]{};
        std::size_t top_n = 0u;
#else
        (void)hunt_seed;
#endif
        float best_score = 0.0f;
        std::uint8_t best_z = kNoZone;
        std::uint16_t best_wd = kWalkUnreachable;
        float best_eff_e = 0.0f;
        bool best_surrounded = false;
#ifdef BELIEF_MUTANT_HUNT_IGNORES_ALLY_CLUSTER
        (void)ally_cluster_counts;
        (void)ally_len;
#endif
#ifdef BELIEF_MUTANT_REV35_HUNT_IGNORES_LANE_WEIGHT
        (void)lane_weight;
        (void)lane_weight_len;
#endif
        for (std::uint32_t z = 0; z < Z_; ++z) {
            if (z == my_zone) continue;
            if (skip_mask && z < skip_len && skip_mask[z] != 0u) continue;
            const float ez = eff_expected(z);
            const float se = surround_e[z];
            if (ez <= 1e-4f && se <= 1e-4f) continue;
            const std::uint16_t wd = graph_->walk_time_ds(my_zone, static_cast<std::uint8_t>(z));
            if (wd == kWalkUnreachable) continue;
            const float dist_div = 1.0f + 0.015f * static_cast<float>(wd);
#ifndef BELIEF_MUTANT_HUNT_LINEAR_ARGMAX
            const float ez_val = use_sublinear_softmax ? std::sqrt(ez) : ez;
            const float se_val = use_sublinear_softmax ? std::sqrt(se) : se;
#else
            const float ez_val = ez;
            const float se_val = se;
#endif
            float direct_score = (ez > 1e-4f) ? (ez_val / dist_div) : 0.0f;
            if (killbox_damp > 0.0f && direct_score > 0.0f && KB != nullptr) {
                const float kb = KB[z];
                if (kb > 0.0f) {
                    direct_score /= (1.0f + killbox_damp * kb);
                }
            }
            const float surround_score = (se > 1e-4f) ? (se_val / dist_div) : 0.0f;
            const bool is_surr = (surround_score > direct_score);
            float score = is_surr ? surround_score : direct_score;
#ifndef BELIEF_MUTANT_HUNT_IGNORES_ALLY_CLUSTER
            // (Infected smart horde): when hot_ignore_ally_e > 0 (e.g. 0.35),
            // keep ally_cluster_counts active on cold zones (search fan-out), but skip crowding
            // penalty on hot zones (ez >= hot_ignore_ally_e) so the whole horde converges!
            const bool hot_converge = (hot_ignore_ally_e > 0.0f) && (ez >= hot_ignore_ally_e);
            if (!hot_converge && ally_cluster_counts && z < ally_len && ally_cluster_counts[z] > 0u) {
                const float occ = static_cast<float>(ally_cluster_counts[z] > 4u ? 4u : ally_cluster_counts[z]);
#ifndef BELIEF_MUTANT_HUNT_LINEAR_ARGMAX
                const float occ_w = use_sublinear_softmax ? 0.45f : 0.35f;
#else
                const float occ_w = 0.35f;
#endif
                score /= (1.0f + occ_w * occ);
            }
#else
            (void)hot_ignore_ally_e;
#endif
#ifndef BELIEF_MUTANT_REV35_HUNT_IGNORES_LANE_WEIGHT
            if (lane_weight && z < lane_weight_len && lane_weight[z] > 0.0f) {
                score *= lane_weight[z];
            }
#endif
            const float cand_e = is_surr ? se : ez;
            if (score > best_score) {
                best_score = score;
                best_z = static_cast<std::uint8_t>(z);
                best_wd = wd;
                best_eff_e = cand_e;
                best_surrounded = is_surr;
            }
#ifndef BELIEF_MUTANT_HUNT_LINEAR_ARGMAX
            if (use_sublinear_softmax && score > 0.0f) {
                if (top_n < kTopK) {
                    top[top_n++] = HuntCand{static_cast<std::uint8_t>(z), score, wd, cand_e, is_surr};
                } else {
                    std::size_t min_i = 0u;
                    for (std::size_t ti = 1u; ti < kTopK; ++ti) {
                        if (top[ti].score < top[min_i].score) min_i = ti;
                    }
                    if (score > top[min_i].score) {
                        top[min_i] = HuntCand{static_cast<std::uint8_t>(z), score, wd, cand_e, is_surr};
                    }
                }
            }
#endif
        }
        if (best_z == kNoZone) return out;
#ifndef BELIEF_MUTANT_HUNT_LINEAR_ARGMAX
        if (use_sublinear_softmax && top_n > 1u && best_score > 1e-6f) {
            // Component 3: Top-6 Softmax with 0.45x relative floor & temp = 0.28f (never picks dead 0.005 closets!)
            const float floor_cut = best_score * 0.45f;
            const float denom = 0.28f * best_score;
            float wts[kTopK]{};
            float wsum = 0.0f;
            for (std::size_t ti = 0u; ti < top_n; ++ti) {
                if (top[ti].score < floor_cut) continue;
                const float w = std::exp((top[ti].score - best_score) / denom);
                wts[ti] = w;
                wsum += w;
            }
            if (wsum > 1e-6f) {
                std::uint64_t h = hunt_seed ^ (static_cast<std::uint64_t>(bot_ent) << 32) ^
                                  static_cast<std::uint64_t>(my_zone);
                h += 0x9E3779B97F4A7C15ull;
                h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
                h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
                h ^= (h >> 31);
                float roll = static_cast<float>(h >> 40) * (1.0f / 16777216.0f) * wsum;
                for (std::size_t ti = 0u; ti < top_n; ++ti) {
                    if (!(wts[ti] > 0.0f)) continue;
                    roll -= wts[ti];
                    if (roll <= 0.0f) {
                        best_z = top[ti].zone_id;
                        best_wd = top[ti].wd;
                        best_eff_e = top[ti].eff_e;
                        best_surrounded = top[ti].surrounded;
                        break;
                    }
                }
            }
        }
#endif
        const auto* bzd = graph_->zone(best_z);
        out.ok = true;
        out.zone_id = best_z;
        out.center_pt = Vec3f{bzd->center[0], bzd->center[1], bzd->center[2]};
        out.expected_enemies = best_eff_e;
        out.walk_ds = best_wd;
        out.surrounded_hot = best_surrounded;
        return out;
    }

    // 9. Mines & Claymores: high-chokiness exit portal facing incoming enemy belief flow.
    // (Bug #1): when local_zone_only == true, restrict to my_zone's own walk exits
    // so holdout bots never burn 80% of holdout time walking 600-1400 u to another room's doorway.
    MineQuery query_mine(int bot_ent, std::uint8_t my_zone,
                         float min_dist = 0.0f, float max_dist = 900.0f,
                         bool local_zone_only = false) const noexcept {
        MineQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || my_zone >= Z_) return out;

        const auto* my_zd = graph_->zone(my_zone);
        const float min_d2 = (min_dist > 0.0f) ? (min_dist * min_dist) : 0.0f;
        const float max_d2 = (max_dist > 0.0f) ? (max_dist * max_dist) : 1e30f;
        const float* E = expected_array(ctx);

        float best_score = 0.0f;
        std::uint8_t best_z = kNoZone;
        Vec3f best_pt{};
        Vec3f best_dir{};

#ifndef BELIEF_MUTANT_W31_MINE_CROSS_ROOM
        const std::uint32_t z_beg = local_zone_only ? static_cast<std::uint32_t>(my_zone) : 0u;
        const std::uint32_t z_end = local_zone_only ? (static_cast<std::uint32_t>(my_zone) + 1u) : Z_;
#else
        (void)local_zone_only;
        const std::uint32_t z_beg = 0u;
        const std::uint32_t z_end = Z_;
#endif
        for (std::uint32_t z = z_beg; z < z_end; ++z) {
            const auto* zd = graph_->zone(static_cast<std::uint8_t>(z));
            const float d2 = detail::dist_sq_3d(my_zd->center, zd->center);
            if (d2 < min_d2 || d2 > max_d2) continue;
            const auto ex_slice = graph_->exit_slice(static_cast<std::uint8_t>(z));
            if (ex_slice.second == 0u) continue;

            const float base_choke = 0.25f + 0.75f * zd->chokiness;
            for (std::size_t i = 0; i < ex_slice.second; ++i) {
                const auto& ex = ex_slice.first[i];
                if (ex.link_kind != botnav::btz::kLinkWalk) continue;
                const std::uint8_t to_z = ex.to_zone;
                if (to_z >= Z_) continue;

                // Score incoming belief flow + Pillar 5a static centrality baseline (zero runtime heatmaps)
                const float incoming = E[to_z] + 0.20f * centrality_[to_z];
                if (incoming <= 1e-4f) continue;
                const float choke_bonus = ((ex.flags & botnav::btz::kExitFlagChoke) != 0u) ? 1.50f : 1.0f;
                const float width_bonus = (ex.width_u > 1.0f && ex.width_u <= 140.0f) ? 1.25f : 0.90f;
                const float score = base_choke * choke_bonus * width_bonus * incoming;
                if (score > best_score) {
                    best_score = score;
                    best_z = static_cast<std::uint8_t>(z);
                    best_pt = Vec3f{ex.center[0], ex.center[1], ex.center[2]};
                    const float dx = ex.center[0] - zd->center[0];
                    const float dy = ex.center[1] - zd->center[1];
                    const float len = std::sqrt(dx * dx + dy * dy);
                    if (len > 1e-3f) {
                        best_dir = Vec3f{dx / len, dy / len, 0.0f};
                    } else {
                        const auto* tzd = graph_->zone(to_z);
                        const float tdx = tzd->center[0] - zd->center[0];
                        const float tdy = tzd->center[1] - zd->center[1];
                        const float tlen = std::sqrt(tdx * tdx + tdy * tdy);
                        best_dir = (tlen > 1e-3f) ? Vec3f{tdx / tlen, tdy / tlen, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f};
                    }
                }
            }
        }
        if (best_z == kNoZone) return out;
        out.ok = true;
        out.zone_id = best_z;
        out.place_pt = best_pt;
        out.face_dir = best_dir;
        out.score = best_score;
        return out;
    }

    // 10. Zone Tactical Memory read (replaces _bot_heat & spatial _bot_memory, nav-b094::belief_heat_v1)
    HeatQuery query_heat(int bot_ent, std::uint8_t zone_id) const noexcept {
        HeatQuery out{};
        const int ctx = context_for_ent(bot_ent);
        if (!loaded() || ctx < 0 || zone_id >= Z_) return out;
        out.ok = true;
        out.zone_id = zone_id;
        out.expected_enemies = expected_enemies(ctx, zone_id);
        out.death_heat = killbox_at(ctx, zone_id);
        out.fight_heat = 0.0f;
        return out;
    }

private:
    // ---- The slow loops of query_airstrike_ctx(), query_highground() and query_cover(), four areas at a time (SSE2).
    // Each area's sum is added up in the same order as one by one, with the same float operations, so it is the same
    // bit for bit. Where one by one would skip a number, +0 is added here. That changes nothing: no sum is ever -0.
    static constexpr std::size_t kLanes = 4u;

    // The areas within a walking time, in their order, and what sum_rows() adds up for each of them
    struct NearAreas {
        std::array<std::uint8_t, kMaxZones> z;
        std::array<std::uint16_t, kMaxZones> wd;
        std::array<float, kMaxZones + kLanes - 1u> sum;  // the last four may end after the last area
        std::size_t n = 0u;
    };
    void find_near(std::uint8_t my_zone, std::uint16_t max_walk_ds, NearAreas& out) const noexcept {
        for (std::uint32_t z = 0; z < Z_; ++z) {
            const std::uint16_t wd = graph_->walk_time_ds(my_zone, static_cast<std::uint8_t>(z));
            if (wd == kWalkUnreachable || wd > max_walk_ds) continue;
            out.z[out.n] = static_cast<std::uint8_t>(z);
            out.wd[out.n] = wd;
            ++out.n;
        }
    }

    // For each near area z: the sum of (its row in the table)[t] / 255 * w[t] over all t whose w[t] isn't at most 0.0001.
    // kOthers: without z itself, and without any t that its row has 0 for. (w[t] could be infinite, so 0 * w[t] isn't
    // always 0.)
    template <bool kOthers>
    void sum_rows(const std::vector<std::uint8_t>& table, const float* w, NearAreas& near_by) const noexcept {
        const auto load4 = [](const std::uint8_t* p) noexcept {
            std::int32_t v;
            std::memcpy(&v, p, sizeof(v));
            return _mm_cvtsi32_si128(v);
        };
        const __m128i zero = _mm_setzero_si128();
        const __m128 to_frac = _mm_set1_ps(1.0f / 255.0f);  // as in threat_vis_frac()
        for (std::size_t i = 0; i < near_by.n; i += kLanes) {
            std::array<std::uint8_t, kLanes> zs;
            for (std::size_t k = 0; k < kLanes; ++k) zs[k] = near_by.z[std::min(i + k, near_by.n - 1u)];
            const __m128i own = _mm_setr_epi32(zs[0], zs[1], zs[2], zs[3]);
            const std::uint8_t* r0 = table.data() + static_cast<std::size_t>(zs[0]) * Z_;
            const std::uint8_t* r1 = table.data() + static_cast<std::size_t>(zs[1]) * Z_;
            const std::uint8_t* r2 = table.data() + static_cast<std::size_t>(zs[2]) * Z_;
            const std::uint8_t* r3 = table.data() + static_cast<std::size_t>(zs[3]) * Z_;
            __m128 sum = _mm_setzero_ps();
            const auto add = [&](std::uint32_t t, const __m128i& bytes) noexcept {  // the four areas' bytes for t
                const __m128i wide = _mm_unpacklo_epi16(_mm_unpacklo_epi8(bytes, zero), zero);
                const __m128 frac = _mm_mul_ps(_mm_cvtepi32_ps(wide), to_frac);
                __m128 part = _mm_mul_ps(frac, _mm_set1_ps(w[t]));
                if constexpr (kOthers) {
                    const __m128 itself = _mm_castsi128_ps(_mm_cmpeq_epi32(own, _mm_set1_epi32(static_cast<int>(t))));
                    part = _mm_and_ps(part, _mm_andnot_ps(itself, _mm_cmpgt_ps(frac, _mm_setzero_ps())));
                }
                sum = _mm_add_ps(sum, part);
            };
            std::uint32_t t = 0u;
            for (; t + kLanes <= Z_; t += static_cast<std::uint32_t>(kLanes)) {
                // Four bytes of each of the four rows, turned into four times the four areas' bytes for one t
                const __m128i ab = _mm_unpacklo_epi8(load4(r0 + t), load4(r1 + t));
                const __m128i cd = _mm_unpacklo_epi8(load4(r2 + t), load4(r3 + t));
                const __m128i abcd = _mm_unpacklo_epi16(ab, cd);
                if (!(w[t] <= 1e-4f)) add(t, abcd);
                if (!(w[t + 1u] <= 1e-4f)) add(t + 1u, _mm_srli_si128(abcd, 4));
                if (!(w[t + 2u] <= 1e-4f)) add(t + 2u, _mm_srli_si128(abcd, 8));
                if (!(w[t + 3u] <= 1e-4f)) add(t + 3u, _mm_srli_si128(abcd, 12));
            }
            for (; t < Z_; ++t) {
                if (!(w[t] <= 1e-4f)) add(t, _mm_setr_epi8(static_cast<char>(r0[t]), static_cast<char>(r1[t]),
                                                           static_cast<char>(r2[t]), static_cast<char>(r3[t]),
                                                           0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0));
            }
            _mm_storeu_ps(near_by.sum.data() + i, sum);
        }
    }

#ifdef BELIEF_MUTANT_MOTION_ON_BY_DEFAULT
    bool motion_on_ = true;
#else
    bool motion_on_ = false;
#endif

    struct SlotRoster {
        bool active = false;
        bool alive = false;
        int team = kTeamNone;
    };

    struct EnemyTrackMeta {
        std::int32_t last_pin_ms = -100000;
        std::uint8_t last_pin_zone = kNoZone;
        std::uint8_t origin_zone = kNoZone;
        std::int32_t origin_ms = -100000;
        bool has_pin_feet = false;
        Vec3f pin_feet{};
        int observer_ent = -1;                 // who personally sighted this enemy (own-eyes vs teammate split)
        bool has_pin_observer_pos = false;     // spotter world position at pin time (teammate callout proximity)
        Vec3f pin_observer_pos{};
        bool has_pin_vel = false;              // frozen velocity at last sight (own eyes only)
        Vec3f pin_vel{};
        std::uint8_t from_zone = kNoZone;      // motion: the zone he was seen to move out of
        std::int32_t from_ms = -100000;        // motion: when he was first seen in the next one
    };

    EnemyTrackMeta& meta_at(int ctx, int ent) noexcept {
        return meta_[static_cast<std::size_t>(ctx) * static_cast<std::size_t>(kMaxEnts) +
                     static_cast<std::size_t>(ent)];
    }

    const EnemyTrackMeta& meta_at(int ctx, int ent) const noexcept {
        return meta_[static_cast<std::size_t>(ctx) * static_cast<std::size_t>(kMaxEnts) +
                     static_cast<std::size_t>(ent)];
    }

    void reset_meta_slot(int ctx, int ent) noexcept {
        if (ctx < 0 || ctx >= num_ctx_ || ent < 0 || ent >= kMaxEnts) return;
        meta_at(ctx, ent) = EnemyTrackMeta{};
        if (teambased_ && !personal_know_ms_.empty()) {
            const std::size_t base =
                (static_cast<std::size_t>(ctx) * static_cast<std::size_t>(kMaxEnts) +
                 static_cast<std::size_t>(ent)) * static_cast<std::size_t>(kMaxEnts);
            std::fill_n(&personal_know_ms_[base], static_cast<std::size_t>(kMaxEnts), -100000);
        }
    }

    void personal_know_set(int ctx, int enemy_ent, int observer_ent, std::int32_t now_ms) noexcept {
        if (!teambased_ || personal_know_ms_.empty()) return;
        if (ctx < 0 || ctx >= num_ctx_ || enemy_ent < 0 || enemy_ent >= kMaxEnts ||
            observer_ent < 0 || observer_ent >= kMaxEnts) return;
        const std::size_t idx =
            (static_cast<std::size_t>(ctx) * static_cast<std::size_t>(kMaxEnts) +
             static_cast<std::size_t>(enemy_ent)) * static_cast<std::size_t>(kMaxEnts) +
            static_cast<std::size_t>(observer_ent);
        personal_know_ms_[idx] = now_ms;
    }

    std::int32_t personal_know_get(int ctx, int enemy_ent, int observer_ent) const noexcept {
        if (ctx < 0 || ctx >= num_ctx_ || enemy_ent < 0 || enemy_ent >= kMaxEnts ||
            observer_ent < 0 || observer_ent >= kMaxEnts) return -100000;
        if (!teambased_ || personal_know_ms_.empty()) {
            const auto& m = meta_at(ctx, enemy_ent);
            return (m.observer_ent == observer_ent) ? m.last_pin_ms : -100000;
        }
        const std::size_t idx =
            (static_cast<std::size_t>(ctx) * static_cast<std::size_t>(kMaxEnts) +
             static_cast<std::size_t>(enemy_ent)) * static_cast<std::size_t>(kMaxEnts) +
            static_cast<std::size_t>(observer_ent);
        return personal_know_ms_[idx];
    }

    void bump_e_vis_epoch(int ctx) noexcept {
        if (ctx >= 0 && ctx < kMaxContexts) ++ctx_e_vis_epoch_[static_cast<std::size_t>(ctx)];
    }

    void bump_all_e_vis_epochs() noexcept {
        for (int c = 0; c < kMaxContexts; ++c) ++ctx_e_vis_epoch_[static_cast<std::size_t>(c)];
    }

    float* slot_prob_mut(int ctx, int ent) noexcept {
        return &prob_[(static_cast<std::size_t>(ctx) * kMaxEnts + static_cast<std::size_t>(ent)) * Z_];
    }

    const float* slot_prob(int ctx, int ent) const noexcept {
        return &prob_[(static_cast<std::size_t>(ctx) * kMaxEnts + static_cast<std::size_t>(ent)) * Z_];
    }

    bool is_enemy_of_context(int ctx, int ent) const noexcept {
        if (ent < 0 || ent >= kMaxEnts) return false;
        const auto& r = roster_[static_cast<std::size_t>(ent)];
        if (!r.active || r.team == kTeamSpectator) return false;
        if (teambased_) {
            if (ctx == 0) return r.team == kTeamAllies;
            if (ctx == 1) return r.team == kTeamAxis;
            return false;
        }
#ifdef BELIEF_MUTANT_FFA_LEAKS_CONTEXT
        (void)ctx;
        return true;
#else
        return ent != ctx;
#endif
    }

    bool is_tracked_living_enemy(int ctx, int ent) const noexcept {
        if (ent < 0 || ent >= kMaxEnts) return false;
        return roster_[static_cast<std::size_t>(ent)].alive && is_enemy_of_context(ctx, ent);
    }

    void zero_enemy_all_contexts(int ent) noexcept {
        for (int c = 0; c < num_ctx_; ++c) {
            float* pe = slot_prob_mut(c, ent);
            float* exp_out = &expected_[static_cast<std::size_t>(c) * Z_];
            for (std::uint32_t z = 0u; z < Z_; ++z) {
                const float ev = exp_out[z] - pe[z];
                exp_out[z] = (ev > 0.0f) ? ev : 0.0f;
                pe[z] = 0.0f;
            }
            reset_meta_slot(c, ent);
            bump_e_vis_epoch(c);
        }
    }

    struct KillboxEntry {
        std::int8_t killer = -2;  // -2 = empty, -1 = unattributed, 0..17 = public killfeed killer slot
        float weight = 0.0f;
    };

    struct KillboxZone {
        std::array<KillboxEntry, kKillboxMaxKillers> entries{};
        float dwell_sec = 0.0f;
    };

    void clear_context_all(int ctx) noexcept {
        if (ctx < 0 || ctx >= num_ctx_) return;
        float* base = &prob_[static_cast<std::size_t>(ctx) * kMaxEnts * Z_];
        std::fill(base, base + static_cast<std::size_t>(kMaxEnts) * Z_, 0.0f);
        float* exp = &expected_[static_cast<std::size_t>(ctx) * Z_];
        std::fill(exp, exp + Z_, 0.0f);
        clear_killboxes(ctx);
        clear_recent_deaths(ctx);
        threat_ring_.clear_context(ctx);
        for (int e = 0; e < kMaxEnts; ++e) {
            reset_meta_slot(ctx, e);
        }
        bump_e_vis_epoch(ctx);
    }

    void normalize_slot(int ctx, int ent) noexcept {
        float* pe = slot_prob_mut(ctx, ent);
        float s = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            if (!(pe[z] > 0.0f) || !std::isfinite(pe[z])) pe[z] = 0.0f;
            s += pe[z];
        }
        if (s > 1e-12f) {
            const float inv = 1.0f / s;
            for (std::uint32_t z = 0; z < Z_; ++z) pe[z] *= inv;
        } else {
            const float u = 1.0f / static_cast<float>(Z_);
            std::fill(pe, pe + Z_, u);
        }
    }

    void recompute_expected(int ctx) noexcept {
        float* exp_out = &expected_[static_cast<std::size_t>(ctx) * Z_];
        std::fill(exp_out, exp_out + Z_, 0.0f);
        for (int e = 0; e < kMaxEnts; ++e) {
            if (!is_tracked_living_enemy(ctx, e)) continue;
            const float* pe = slot_prob(ctx, e);
            for (std::uint32_t z = 0; z < Z_; ++z) exp_out[z] += pe[z];
        }
        bump_e_vis_epoch(ctx);
    }

    void recompute_exposure_ctx(int ctx, std::int32_t now_ms) const noexcept {
        if (!loaded() || ctx < 0 || ctx >= num_ctx_) return;
        const std::size_t ci = static_cast<std::size_t>(ctx);
        float* out = &e_vis_[ci * Z_];
        const float* E = &expected_[ci * Z_];

        std::uint8_t fresh_z[kMaxEnts]{};
        int fresh_n = 0;
        for (int e = 0; e < kMaxEnts; ++e) {
            if (!is_tracked_living_enemy(ctx, e)) continue;
            const auto& m = meta_at(ctx, e);
            if (m.last_pin_ms < 0 || m.last_pin_zone >= Z_) continue;
            if (now_ms < m.last_pin_ms || (now_ms - m.last_pin_ms) > kExposureFreshSightMs) continue;
            bool dup = false;
            for (int k = 0; k < fresh_n; ++k) {
                if (fresh_z[k] == m.last_pin_zone) { dup = true; break; }
            }
            if (!dup) fresh_z[fresh_n++] = m.last_pin_zone;
        }

        constexpr float kInv255 = 1.0f / 255.0f;
        const int living = living_enemies_for_context(ctx);
        const bool use_v = vantages_active();
        compute_exposure_grid(
            static_cast<int>(Z_),
            living,
            [E](std::uint8_t z) noexcept { return E[z]; },
            [this, use_v](std::uint8_t enemy_z, std::uint8_t bot_z) noexcept {
                float vf = static_cast<float>(seen_from_[static_cast<std::size_t>(bot_z) * Z_ + enemy_z]) * kInv255;
                if (use_v) {
                    const float wv = btc1_->max_window_vis(static_cast<std::uint16_t>(enemy_z),
                                                           static_cast<std::uint16_t>(bot_z));
#ifdef BELIEF_MUTANT_VANTAGE_UNSCALED_EVIS
                    const float disc = wv;
#else
                    const float disc = kVantageEvisDiscount * wv;
#endif
                    if (disc > vf) vf = disc;
#ifdef BELIEF_MUTANT_VANTAGE_POISONS_BEDROOM
                    const float rev = kVantageEvisDiscount * btc1_->max_window_vis(
                        static_cast<std::uint16_t>(bot_z), static_cast<std::uint16_t>(enemy_z));
                    if (rev > vf) vf = rev;
#endif
                }
                return vf;
            },
            fresh_z,
            fresh_n,
            out);
        e_vis_gen_[ci] = ctx_e_vis_epoch_[ci];
        e_vis_ms_[ci] = now_ms;
    }

    void recompute_all_expected() noexcept {
        for (int c = 0; c < num_ctx_; ++c) recompute_expected(c);
    }

    void recompute_killbox_total(std::size_t idx) noexcept {
        const auto& kz = killboxes_[idx];
        float sum = 0.0f;
        for (const auto& en : kz.entries) {
            if (en.killer != -2 && en.weight > 0.0f) sum += en.weight;
        }
        killbox_total_[idx] = std::min(10.0f, sum);
    }

    void add_killbox(int ctx, std::uint8_t z, std::int8_t killer, float w) noexcept {
        const std::size_t idx = static_cast<std::size_t>(ctx) * Z_ + z;
        auto& kz = killboxes_[idx];
        kz.dwell_sec = 0.0f;
        int match = -1;
        int empty = -1;
        int weakest = 0;
        for (int i = 0; i < kKillboxMaxKillers; ++i) {
            const auto& en = kz.entries[static_cast<std::size_t>(i)];
            if (en.killer == killer && en.weight > 0.0f) { match = i; break; }
            if ((en.killer == -2 || en.weight <= 0.0f) && empty < 0) empty = i;
            if (en.weight < kz.entries[static_cast<std::size_t>(weakest)].weight) weakest = i;
        }
        if (match >= 0) {
            auto& en = kz.entries[static_cast<std::size_t>(match)];
            en.weight = std::min(10.0f, en.weight + w);
        } else {
            const int slot = (empty >= 0) ? empty : weakest;
            kz.entries[static_cast<std::size_t>(slot)] = KillboxEntry{killer, std::min(10.0f, w)};
        }
        recompute_killbox_total(idx);
    }

    bool find_btz_exit(std::uint8_t from_z, std::uint8_t to_z,
                       std::uint16_t& out_exit_id, Vec3f& out_pos) const noexcept {
        if (!graph_ || from_z >= Z_ || to_z >= Z_ || from_z == to_z) return false;
        const auto* zd = graph_->zone(from_z);
        if (!zd) return false;
        const auto ex = graph_->exit_slice(from_z);
        for (std::size_t k = 0u; k < ex.second; ++k) {
            if (ex.first[k].to_zone == to_z) {
                const std::uint32_t eid = static_cast<std::uint32_t>(zd->exit_start) + static_cast<std::uint32_t>(k);
                if (eid < E_ && eid < kMaxEntryExits) {
                    out_exit_id = static_cast<std::uint16_t>(eid);
                    out_pos = Vec3f{ex.first[k].center[0], ex.first[k].center[1], ex.first[k].center[2]};
                    return true;
                }
            }
        }
        return false;
    }

    void clear_entry_killboxes(int ctx) noexcept {
        if (ctx < 0) {
            for (auto& tbl : entry_killboxes_) tbl.fill(EntryKillbox{});
            std::fill(exit_killbox_total_.begin(), exit_killbox_total_.end(), 0.0f);
            return;
        }
        if (ctx >= num_ctx_) return;
        entry_killboxes_[static_cast<std::size_t>(ctx)].fill(EntryKillbox{});
        if (E_ > 0u) {
            const std::size_t base = static_cast<std::size_t>(ctx) * E_;
            std::fill(exit_killbox_total_.begin() + base, exit_killbox_total_.begin() + base + E_, 0.0f);
        }
    }

    void clear_recent_deaths(int ctx) noexcept {
        if (ctx < 0) {
            for (auto& ring : recent_deaths_) ring.fill(RecentDeath{});
            recent_death_head_.fill(0u);
            recent_death_count_.fill(0u);
            return;
        }
        if (ctx >= num_ctx_) return;
        const std::size_t ci = static_cast<std::size_t>(ctx);
        recent_deaths_[ci].fill(RecentDeath{});
        recent_death_head_[ci] = 0u;
        recent_death_count_[ci] = 0u;
    }

    void push_recent_death(int ctx, const RecentDeath& rd) noexcept {
        if (ctx < 0 || ctx >= num_ctx_) return;
        const std::size_t ci = static_cast<std::size_t>(ctx);
        const std::size_t h = recent_death_head_[ci];
        recent_deaths_[ci][h] = rd;
        recent_death_head_[ci] = (h + 1u) % kRecentDeathRingSize;
        if (recent_death_count_[ci] < kRecentDeathRingSize) ++recent_death_count_[ci];
    }

    void recompute_exit_killbox_total_ctx(int ctx) noexcept {
        if (ctx < 0 || ctx >= num_ctx_ || E_ == 0u) return;
        const std::size_t base = static_cast<std::size_t>(ctx) * E_;
        std::fill(exit_killbox_total_.begin() + base, exit_killbox_total_.begin() + base + E_, 0.0f);
        for (const auto& ek : entry_killboxes_[static_cast<std::size_t>(ctx)]) {
            if (ek.exit_id < E_ && ek.killer_ent != -2 && ek.weight > 0.0f) {
                float& dst = exit_killbox_total_[base + ek.exit_id];
                dst = std::min(10.0f, dst + ek.weight);
            }
        }
    }

    void add_entry_killbox(int ctx, std::uint16_t exit_id, std::uint8_t from_z, std::uint8_t to_z,
                           const Vec3f& portal_pos, std::int8_t killer, float w) noexcept {
        if (ctx < 0 || ctx >= num_ctx_ || exit_id >= E_) return;
        auto& tbl = entry_killboxes_[static_cast<std::size_t>(ctx)];
        int match = -1;
        int empty = -1;
        int weakest = 0;
        for (int i = 0; i < static_cast<int>(kMaxEntryKillboxes); ++i) {
            const auto& ek = tbl[static_cast<std::size_t>(i)];
            if (ek.exit_id == exit_id && ek.killer_ent == killer && ek.weight > 0.0f) {
                match = i;
                break;
            }
            if ((ek.exit_id == kNoExit || ek.killer_ent == -2 || !(ek.weight > 0.0f)) && empty < 0) {
                empty = i;
            }
            if (ek.weight < tbl[static_cast<std::size_t>(weakest)].weight) weakest = i;
        }
        if (match >= 0) {
            auto& ek = tbl[static_cast<std::size_t>(match)];
            ek.weight = std::min(10.0f, ek.weight + w);
            ek.dwell_sec = 0.0f;
            ek.portal_pos = portal_pos;
        } else {
            const int slot = (empty >= 0) ? empty : weakest;
            EntryKillbox ne{};
            ne.exit_id = exit_id;
            ne.from_zone = from_z;
            ne.to_zone = to_z;
            ne.portal_pos = portal_pos;
            ne.killer_ent = killer;
            ne.weight = std::min(10.0f, w);
            ne.dwell_sec = 0.0f;
            tbl[static_cast<std::size_t>(slot)] = ne;
        }
        recompute_exit_killbox_total_ctx(ctx);
    }

    void clear_killbox_killer_all(int dead_killer_ent) noexcept {
        if (dead_killer_ent < 0 || dead_killer_ent >= kMaxEnts) return;
        const auto k = static_cast<std::int8_t>(dead_killer_ent);
        const std::size_t total_cells = static_cast<std::size_t>(num_ctx_) * Z_;
        for (std::size_t idx = 0u; idx < total_cells; ++idx) {
            if (!(killbox_total_[idx] > 0.0f)) continue;
            auto& kz = killboxes_[idx];
            bool changed = false;
            for (auto& en : kz.entries) {
                if (en.killer == k) {
                    en = KillboxEntry{};
                    changed = true;
                }
            }
            if (changed) {
                recompute_killbox_total(idx);
                if (killbox_total_[idx] <= 0.0f) kz.dwell_sec = 0.0f;
            }
        }
#ifndef BELIEF_MUTANT_ENTRY_KB_NOT_CLEARED_ON_KILLER_DEATH
        for (int c = 0; c < num_ctx_; ++c) {
            auto& tbl = entry_killboxes_[static_cast<std::size_t>(c)];
            bool changed = false;
            for (auto& ek : tbl) {
                if (ek.killer_ent == k && ek.exit_id != kNoExit) {
                    ek = EntryKillbox{};
                    changed = true;
                }
            }
            if (changed) recompute_exit_killbox_total_ctx(c);
        }
#endif
    }

    void clear_killboxes_if_no_living_enemies() noexcept {
#ifdef BELIEF_MUTANT_KILLBOX_NO_ZERO_ENEMY_CLEAR
        return;
#else
        for (int c = 0; c < num_ctx_; ++c) {
            if (living_enemies_for_context(c) == 0) clear_killboxes(c);
        }
#endif
    }

    void step_killboxes_ctx(int ctx, float dt_sec, float kb_decay, std::int32_t now_ms) noexcept {
        const std::size_t base = static_cast<std::size_t>(ctx) * Z_;
        // Component 2: 25-second smooth exponential decay on corridor_attrition_
        // (independent of 1.75 s dwell, single-killer death, and 0-living-enemies clear!).
        if (base + Z_ <= corridor_attrition_.size() && dt_sec > 0.0f) {
            const float att_decay = std::pow(0.5f, dt_sec / kAttritionHalfLifeSec);
            for (std::uint32_t z = 0u; z < Z_; ++z) {
                float& a = corridor_attrition_[base + z];
                if (a > 0.0f) {
                    a *= att_decay;
                    if (a < 0.02f) a = 0.0f;
                }
            }
        }
#ifndef BELIEF_MUTANT_KILLBOX_NO_ZERO_ENEMY_CLEAR
        if (living_enemies_for_context(ctx) == 0) {
            clear_killboxes(ctx);
            return;
        }
#endif
        for (std::uint32_t z = 0u; z < Z_; ++z) {
            const std::size_t idx = base + z;
            if (!(killbox_total_[idx] > 0.0f)) continue;
            auto& kz = killboxes_[idx];

            // Survived-dwell check: living friendly observer physically inside zone z without recent damage.
            bool any_inside = false;
            bool under_fire = false;
            for (int o = 0; o < kMaxEnts; ++o) {
                const auto& obs = observers_[static_cast<std::size_t>(o)];
                if (!obs.alive || obs.zone >= Z_) continue;
                if (context_for_ent(o) != ctx) continue;
#ifdef BELIEF_MUTANT_KILLBOX_GLANCE_CLEARS
                const bool covers = (obs.zone == z) || (graph_->clear_frac(obs.zone, static_cast<std::uint8_t>(z)) > 0.0f);
#else
                const bool covers = (obs.zone == z);
#endif
                if (!covers) continue;
                any_inside = true;
#ifndef BELIEF_MUTANT_KILLBOX_FIRE_STILL_CLEARS
                const std::int32_t dmg_t = last_damage_ms_[static_cast<std::size_t>(o)];
                if (dmg_t >= 0 && now_ms >= dmg_t && (now_ms - dmg_t) < kKillboxRecentFireMs) {
                    under_fire = true;
                }
#else
                (void)now_ms;
#endif
            }
            if (any_inside && !under_fire) {
                kz.dwell_sec += dt_sec;
#ifdef BELIEF_MUTANT_KILLBOX_INSTANT_DWELL
                const float clear_s = 0.15f;
#else
                const float clear_s = kKillboxDwellClearSec;
#endif
                if (kz.dwell_sec >= clear_s) {
                    kz = KillboxZone{};
                    killbox_total_[idx] = 0.0f;
#ifdef BELIEF_MUTANT_ATTRITION_WIPED_BY_DWELL
                    if (idx < corridor_attrition_.size()) corridor_attrition_[idx] = 0.0f;
#endif
                    continue;
                }
            } else {
                kz.dwell_sec = 0.0f;
            }

            // Natural mode-scaled decay on each active killer entry
            float sum = 0.0f;
            for (auto& en : kz.entries) {
                if (en.killer == -2 || !(en.weight > 0.0f)) {
                    en = KillboxEntry{};
                    continue;
                }
                en.weight *= kb_decay;
                if (en.weight < 1e-4f) {
                    en = KillboxEntry{};
                } else {
                    sum += en.weight;
                }
            }
            killbox_total_[idx] = std::min(10.0f, sum);
            if (killbox_total_[idx] <= 0.0f) kz.dwell_sec = 0.0f;
        }
        // decay & safe-crossing dwell clear for Active Entry-Edge Killboxes
        {
            auto& tbl = entry_killboxes_[static_cast<std::size_t>(ctx)];
            bool any_changed = false;
            for (auto& ek : tbl) {
                if (ek.exit_id == kNoExit || ek.killer_ent == -2 || !(ek.weight > 0.0f)) continue;
                bool crossed_inside = false;
                bool under_fire = false;
                for (int o = 0; o < kMaxEnts; ++o) {
                    const auto& obs = observers_[static_cast<std::size_t>(o)];
                    if (!obs.alive || obs.zone != ek.to_zone) continue;
                    if (context_for_ent(o) != ctx) continue;
                    if (obs.last_entry_exit_id != ek.exit_id) continue;
                    crossed_inside = true;
                    const std::int32_t dmg_t = last_damage_ms_[static_cast<std::size_t>(o)];
                    if (dmg_t >= 0 && now_ms >= dmg_t && (now_ms - dmg_t) < kKillboxRecentFireMs) {
                        under_fire = true;
                    }
                }
                if (crossed_inside && !under_fire) {
                    ek.dwell_sec += dt_sec;
                    if (ek.dwell_sec >= kKillboxDwellClearSec) {
                        ek = EntryKillbox{};
                        any_changed = true;
                        continue;
                    }
                } else {
                    ek.dwell_sec = 0.0f;
                }
                ek.weight *= kb_decay;
                if (ek.weight < 0.02f) {
                    ek = EntryKillbox{};
                }
                any_changed = true;
            }
            if (any_changed) recompute_exit_killbox_total_ctx(ctx);
        }
    }

    // Pillar 5a: Static Map Centrality computed once at map load via exact unweighted Brandes betweenness
    // over the .btz exit graph (O(Z * (Z + E)), <0.2 ms even on Z=200 maps, normalized to [0, 1]).
    void compute_static_centrality();

    // Precompute gentle walkable_area weights (sqrt(area / median_area), clamped [0.30, 3.00])
    // and normalized area_prior_[Z] once at map load (W5: prevents tiny cubbies/bunkers from
    // absorbing disproportionate prior mass on mixed open-field/indoor maps like Wasteland).
    void compute_area_prior() {
        area_weight_.assign(Z_, 1.0f);
        area_prior_.assign(Z_, (Z_ > 0u) ? (1.0f / static_cast<float>(Z_)) : 0.0f);
#ifdef BELIEF_MUTANT_IGNORE_AREA_PRIOR
        return;
#else
        if (Z_ == 0u) return;
        std::array<float, kMaxZones> areas{};
        for (std::uint32_t z = 0; z < Z_; ++z) {
            const float a = graph_->zone(static_cast<std::uint8_t>(z))->walkable_area;
            areas[z] = (std::isfinite(a) && a > 1.0f) ? a : 1.0f;
        }
        std::array<float, kMaxZones> sorted = areas;
        const std::uint32_t mid = Z_ / 2u;
        std::nth_element(sorted.begin(), sorted.begin() + mid, sorted.begin() + Z_);
        const float ref_area = std::max(1.0f, sorted[mid]);

        float sum = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            const float w = detail::clampf(std::sqrt(areas[z] / ref_area),
                                           kAreaPriorWeightMin, kAreaPriorWeightMax);
            area_weight_[z] = w;
            sum += w;
        }
        const float inv = (sum > 1e-12f) ? (1.0f / sum) : (1.0f / static_cast<float>(Z_));
        for (std::uint32_t z = 0; z < Z_; ++z) {
            area_prior_[z] = area_weight_[z] * inv;
        }
#endif
    }

    // Honest respawn prior: spreads probability over far-side zones distant from living observers
    // of ctx (uses ONLY friendly/self observer zones + static BTZ graph — never engine spawn picks).
    void init_honest_prior(int ctx, int ent) noexcept {
        reset_meta_slot(ctx, ent);

        std::array<std::uint8_t, kMaxEnts> obs_zones{};
        int obs_n = 0;
        for (int o = 0; o < kMaxEnts; ++o) {
            if (!observers_[static_cast<std::size_t>(o)].alive) continue;
            if (context_for_ent(o) != ctx) continue;
            const std::uint8_t oz = observers_[static_cast<std::size_t>(o)].zone;
            if (oz < Z_) obs_zones[static_cast<std::size_t>(obs_n++)] = oz;
        }

        if (obs_n == 0) {
            write_prob_slot(ctx, ent, area_prior_.data());
            return;
        }

        float sum = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            std::uint16_t min_ds = kWalkUnreachable;
            float max_vis = 0.0f;
            for (int i = 0; i < obs_n; ++i) {
                const std::uint8_t oz = obs_zones[static_cast<std::size_t>(i)];
                const std::uint16_t d = graph_->walk_time_ds(oz, static_cast<std::uint8_t>(z));
                if (d < min_ds) min_ds = d;
                const float tv = graph_->threat_vis_frac(oz, static_cast<std::uint8_t>(z));
                if (tv > max_vis) max_vis = tv;
            }
            float dist_w = 1.0f;
            if (min_ds != kWalkUnreachable) {
                if (min_ds < 25u) {
                    dist_w = 0.08f;
                } else {
                    dist_w = detail::clampf(static_cast<float>(min_ds) / 70.0f, 0.25f, 1.50f);
                }
            }
            const float vis_w = 1.0f - 0.85f * max_vis;
            const float w = std::max(0.01f, dist_w * vis_w * area_weight_[z]);
            scratch_next_[z] = w;
            sum += w;
        }
        const float inv = (sum > 1e-12f) ? (1.0f / sum) : (1.0f / static_cast<float>(Z_));
        for (std::uint32_t z = 0; z < Z_; ++z) scratch_next_[z] *= inv;
        write_prob_slot(ctx, ent, scratch_next_.data());
    }

    void init_respawn_priors_for_slot(int ent, std::int32_t now_ms) noexcept {
        for (int c = 0; c < num_ctx_; ++c) {
            if (is_enemy_of_context(c, ent)) {
                if (teambased_ && c >= 0 && c < 2 &&
                    round_spawn_origin_[static_cast<std::size_t>(c)] < Z_ &&
                    now_ms >= round_spawn_ms_[static_cast<std::size_t>(c)] &&
                    (now_ms - round_spawn_ms_[static_cast<std::size_t>(c)]) <= 8000) {
                    const auto& ker = round_spawn_prior_[static_cast<std::size_t>(c)];
                    write_prob_slot(c, ent, ker.data());
                    auto& m = meta_at(c, ent);
                    m.last_pin_ms = -100000;
                    m.last_pin_zone = kNoZone;
                    m.origin_zone = round_spawn_origin_[static_cast<std::size_t>(c)];
                    m.origin_ms = now_ms;
                    m.from_zone = kNoZone;
                    m.from_ms = -100000;
                } else {
                    init_honest_prior(c, ent);
                }
            }
        }
        // In FFA, when ent spawns, initialize its own context's beliefs for all other living players
        if (!teambased_) {
            const int my_ctx = context_for_ent(ent);
            if (my_ctx >= 0) {
                for (int other = 0; other < kMaxEnts; ++other) {
                    if (other != ent && is_tracked_living_enemy(my_ctx, other)) {
                        if (slot_prob_sum(my_ctx, other) < 0.5f) {
                            init_honest_prior(my_ctx, other);
                        }
                    }
                }
            }
        }
    }

    void apply_cue_kernel_to_slot(int ctx, int ent, std::uint8_t cue_zone,
                                  float alpha, float beta, float inv_ksum,
                                  std::int32_t now_ms) noexcept {
        float* pe = slot_prob_mut(ctx, ent);
        const float rejuv = detail::clampf(beta, 0.0f, 0.65f);
        float b_sum = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            const float kv = scratch_kernel_[z];
            const float v = (kv > 0.0f) ? (pe[z] * (1.0f + alpha * kv)) : pe[z];
            scratch_next_[z] = v;
            b_sum += v;
        }
        const float inv_bsum = (b_sum > 1e-12f) ? (1.0f / b_sum) : 0.0f;
        float sum = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            const float p_bayes = (inv_bsum > 0.0f) ? (scratch_next_[z] * inv_bsum) : (1.0f / static_cast<float>(Z_));
            const float p_cue = scratch_kernel_[z] * inv_ksum;
            const float v = (1.0f - rejuv) * p_bayes + rejuv * p_cue;
            scratch_next_[z] = v;
            sum += v;
        }
        if (sum > 1e-12f) {
            const float inv = 1.0f / sum;
            for (std::uint32_t z = 0; z < Z_; ++z) scratch_next_[z] *= inv;
        }
        write_prob_slot(ctx, ent, scratch_next_.data());
        // Motion: a sound says where somebody is, not which way he came, so it leaves the origin alone.
#ifndef BELIEF_MUTANT_MOTION_SOUND_PUSHES
        if (motion_on_) return;
#endif
        auto& m = meta_at(ctx, ent);
        m.origin_zone = cue_zone;
        m.origin_ms = now_ms;
    }

    // Motion: the origin for a sighting in `zone`, from the one before it. Seeing him again in the same zone keeps
    // the direction, so a direction does not end 50 ms after he changes zones. A long gap is not a direction.
    std::uint8_t note_move(EnemyTrackMeta& m, std::uint8_t before_zone, std::int32_t before_ms, std::uint8_t zone,
                           std::int32_t now_ms) noexcept {
        if (before_zone < Z_ && before_zone != zone) {
            const std::int32_t gap = now_ms - before_ms;
            const bool counts = gap >= 0 && gap <= kMomentumWindowMs;
            m.from_zone = counts ? before_zone : kNoZone;
            m.from_ms = counts ? now_ms : -100000;
        }
#ifdef BELIEF_MUTANT_MOTION_SAME_ZONE_FORGETS
        else {
            m.from_zone = kNoZone;
        }
#endif
#ifdef BELIEF_MUTANT_MOTION_NEVER_EXPIRES
        const bool fresh = true;
#else
        const bool fresh = (now_ms - m.from_ms) <= kMotionHoldMs;
#endif
        return (m.from_zone < Z_ && m.from_zone != zone && fresh) ? m.from_zone : kNoZone;
    }

    // Motion: the part of an enemy that leaves a zone in a step of dt_ratio x 250 ms. Without it, all exits together
    // (sum_w) decide.
    float leave_frac(float sum_w, float dt_ratio) const noexcept {
#ifdef BELIEF_MUTANT_MOTION_LEAVES_PER_EXIT
        (void)dt_ratio;
        return sum_w;
#else
        return motion_on_ ? kMotionLeavePerSec * 0.25f * dt_ratio : sum_w;
#endif
    }

    void expire_smokes(std::int32_t now_ms) noexcept {
        for (auto& sm : smokes_) {
            if (!sm.active) continue;
            if (now_ms >= sm.start_ms + sm.duration_ms || now_ms + 5000 < sm.start_ms) {
                sm.active = false;
            }
        }
    }

    bool smoke_blocks_zones(std::uint8_t a, std::uint8_t b, std::int32_t now_ms) const noexcept {
        const auto* za = graph_->zone(a);
        const auto* zb = graph_->zone(b);
        for (const auto& sm : smokes_) {
            if (!sm.active) continue;
            if (now_ms < sm.start_ms || now_ms >= sm.start_ms + sm.duration_ms) continue;
            const float r = sm.radius * 0.85f;
            if (detail::dist_sq_point_seg_3d(sm.origin, za->center, zb->center) <= r * r) {
                return true;
            }
        }
        return false;
    }

    // Precompute base exit flow weights per context whenever graph or objectives change
    void rebuild_static_flow() {
        const std::size_t E = graph_->exit_count();
        exit_base_w_.assign(static_cast<std::size_t>(num_ctx_) * E, 0.0f);
        static_stay_.assign(static_cast<std::size_t>(num_ctx_) * Z_, 1.0f);
        static_exit_p_.assign(static_cast<std::size_t>(num_ctx_) * E, 0.0f);
        for (int c = 0; c < num_ctx_; ++c) {
            rebuild_context_flow(c);
        }
    }

    void rebuild_context_flow(int ctx) {
        const std::size_t E = graph_->exit_count();
        float* base_w = &exit_base_w_[static_cast<std::size_t>(ctx) * E];
        float* stay_p = &static_stay_[static_cast<std::size_t>(ctx) * Z_];
        float* exit_p = &static_exit_p_[static_cast<std::size_t>(ctx) * E];

        // Precompute min walk_time_ds to any active objective zone for ctx
        std::array<std::uint16_t, kMaxZones> min_goal{};
        min_goal.fill(kWalkUnreachable);
        const std::size_t n_obj = obj_counts_[static_cast<std::size_t>(ctx)];
        if (n_obj > 0u) {
            for (std::uint32_t z = 0; z < Z_; ++z) {
                std::uint16_t best = kWalkUnreachable;
                for (std::size_t i = 0; i < n_obj; ++i) {
                    const std::uint8_t gz = obj_zones_[static_cast<std::size_t>(ctx)][i];
                    const std::uint16_t d = graph_->walk_time_ds(static_cast<std::uint8_t>(z), gz);
                    if (d < best) best = d;
                }
                min_goal[z] = best;
            }
        }

        constexpr std::size_t kNoExitIdx = ~std::size_t{0};
        for (std::uint32_t u = 0; u < Z_; ++u) {
            const auto* zd = graph_->zone(static_cast<std::uint8_t>(u));
            const auto ex_slice = graph_->exit_slice(static_cast<std::uint8_t>(u));
            if (ex_slice.second == 0u) {
                stay_p[u] = 1.0f;
                continue;
            }
            // W5: deduplicate parallel BTZ links per distinct (u, v) neighbor, keeping the single
            // fastest/strongest link per destination v (eliminates the multi-link Markov degree sink).
            std::array<std::size_t, kMaxZones> best_ei{};
            std::array<float, kMaxZones> best_w{};
            best_ei.fill(kNoExitIdx);
            best_w.fill(0.0f);
            float sum_w = 0.0f;
            for (std::size_t i = 0; i < ex_slice.second; ++i) {
                const auto& ex = ex_slice.first[i];
                const std::size_t ei = static_cast<std::size_t>(zd->exit_start) + i;
                base_w[ei] = 0.0f;
                if (ex.to_zone >= Z_ || ex.to_zone == u || ex.travel_ds == 0u || ex.travel_ds == kWalkUnreachable) {
                    continue;
                }
                const float travel_s = std::max(0.25f, static_cast<float>(ex.travel_ds) * 0.1f);
                // Nominal 250 ms outflow rate calibrated to baked 190 u/s travel_ds
                float w = (0.25f / travel_s) * detail::link_kind_speed_mult(ex.link_kind);
                if (n_obj > 0u) {
                    const std::uint16_t du = min_goal[u];
                    const std::uint16_t dv = min_goal[ex.to_zone];
                    if (du != kWalkUnreachable && dv != kWalkUnreachable) {
                        if (dv < du) w *= kGoalCloserBoost;
                        else if (dv > du) w *= kGoalFartherDamp;
                    }
                }
#ifdef BELIEF_MUTANT_DUP_PARALLEL_EXITS
                base_w[ei] = w;
                sum_w += w;
#else
                const std::uint8_t v = ex.to_zone;
                if (w > best_w[v]) {
                    if (best_ei[v] != kNoExitIdx) {
                        sum_w -= best_w[v];
                        base_w[best_ei[v]] = 0.0f;
                    }
                    best_ei[v] = ei;
                    best_w[v] = w;
                    base_w[ei] = w;
                    sum_w += w;
                }
#endif
            }
            if (sum_w <= 1e-9f) {
                stay_p[u] = 1.0f;
                for (std::size_t i = 0; i < ex_slice.second; ++i) {
                    exit_p[static_cast<std::size_t>(zd->exit_start) + i] = 0.0f;
                }
            } else {
                const float leave = std::min(kMaxLeaveFrac, leave_frac(sum_w, 1.0f));
                const float scale = leave / sum_w;
                stay_p[u] = 1.0f - leave;
                for (std::size_t i = 0; i < ex_slice.second; ++i) {
                    const std::size_t ei = static_cast<std::size_t>(zd->exit_start) + i;
                    exit_p[ei] = base_w[ei] * scale;
                }
            }
        }
    }

    // Goal-biased non-backtracking exit flow for one enemy distribution pe[0..Z-1]
    void apply_exit_flow(int ctx, float* pe, std::uint8_t origin_zone, float dt_ratio) noexcept;

    // Build single-pass combined crouch-safe clearing mask keep[B] = 1 - c_eff[B] for ctx
    bool build_context_keep_mask(int ctx, float dt_sec, std::int32_t now_ms,
                                 SmokeBlockedFn smoke_cb, void* smoke_user) noexcept;

    // Planner Tightening #3: Single-pass Bayes update + single normalization per enemy e,
    // followed by W5 small diffuse prior leak toward area-weighted baseline.
    void apply_single_pass_bayes_clear(int ctx, int ent, float* pe, float dt_ratio = 1.0f) noexcept {
        float sum = 0.0f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            pe[z] *= scratch_keep_[z];
            sum += pe[z];
        }
        ++stats_.clears_applied;

#ifdef BELIEF_MUTANT_PROB_NOT_NORMALIZED
        // Negative mutant: skips single-pass normalization after sight-clearing!
        (void)ctx;
        (void)ent;
        (void)sum;
        (void)dt_ratio;
        return;
#else
        if (sum > 1e-12f) {
            const float inv = 1.0f / sum;
            for (std::uint32_t z = 0; z < Z_; ++z) pe[z] *= inv;
        } else {
            init_honest_prior(ctx, ent);
        }
#ifndef BELIEF_MUTANT_NO_BAYES_PRIOR_LEAK
        const float leak = detail::clampf(kBayesPriorLeak * dt_ratio, 0.0f, kBayesPriorLeakMax);
        if (leak > 0.0f) {
            const float keep_m = 1.0f - leak;
            for (std::uint32_t z = 0; z < Z_; ++z) {
                pe[z] = keep_m * pe[z] + leak * area_prior_[z];
            }
        }
#else
        (void)dt_ratio;
#endif
#endif
    }

    void compute_hidden_mass(int ctx, const TeammateCalloutFilter& filter,
                             std::array<float, kMaxZones>& hidden_mass) const noexcept {
        constexpr std::int32_t kRecentTeammatePinWindowMs = 10000;
        for (int e = 0; e < kMaxEnts; ++e) {
            if (!is_tracked_living_enemy(ctx, e)) continue;
            const auto& m = meta_at(ctx, e);
            if (m.last_pin_ms < 0 || m.last_pin_zone >= Z_ || m.observer_ent == filter.bot_ent) continue;
            if ((filter.now_ms - m.last_pin_ms) > kRecentTeammatePinWindowMs) continue;
#ifndef BELIEF_MUTANT_PERSONAL_KNOW_OVERWRITTEN
            if (filter.bot_ent >= 0 && filter.bot_ent < kMaxEnts) {
                const std::int32_t pk = personal_know_get(ctx, e, filter.bot_ent);
                if (pk >= 0 && filter.now_ms >= pk && (filter.now_ms - pk) <= kRecentTeammatePinWindowMs) {
                    continue;
                }
            }
#endif
            const auto* zd = graph_->zone(m.last_pin_zone);
            const Vec3f feet = m.has_pin_feet ? m.pin_feet : Vec3f{zd->center[0], zd->center[1], zd->center[2]};
            if (!teammate_pin_allowed(m, feet, filter)) {
                const float* pe = slot_prob(ctx, e);
                for (std::uint32_t z = 0u; z < Z_; ++z) {
                    hidden_mass[z] += pe[z];
                }
            }
        }
    }

    static bool teammate_pin_allowed(const EnemyTrackMeta& m, const Vec3f& fallback_feet,
                                     const TeammateCalloutFilter& f) noexcept {
        if (!f.enabled || m.observer_ent == f.bot_ent) return true;
        if (!f.allow_teammates || !(f.max_dist_u > 0.0f)) return false;
        if (m.last_pin_ms > f.now_ms || (f.now_ms - m.last_pin_ms) < f.delay_ms) return false;
        const Vec3f& ref_pos = m.has_pin_observer_pos ? m.pin_observer_pos : fallback_feet;
        const float dx = ref_pos.x - f.bot_origin.x;
        const float dy = ref_pos.y - f.bot_origin.y;
        const float dz = ref_pos.z - f.bot_origin.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        return d2 <= f.max_dist_u * f.max_dist_u;
    }

    static Vec3f blur_teammate_feet(Vec3f feet, int bot_ent, int enemy_ent,
                                    std::int32_t seen_ms, float blur_u) noexcept {
        if (!(blur_u > 0.0f)) return feet;
        std::uint64_t h = 0x9e3779b97f4a7c15ull;
        h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(bot_ent + 17)) * 0xbf58476d1ce4e5b9ull;
        h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(enemy_ent + 53)) * 0x94d049bb133111ebull;
        h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(seen_ms)) * 0x517cc1b727220a95ull;
        h ^= h >> 30;
        h *= 0xbf58476d1ce4e5b9ull;
        h ^= h >> 27;
        h *= 0x94d049bb133111ebull;
        h ^= h >> 31;
        const float u0 = static_cast<float>(h & 0xFFFFu) / 65536.0f;
        const float u1 = static_cast<float>((h >> 16) & 0xFFFFu) / 65536.0f;
        const float ang = u0 * (2.0f * kPi);
        const float rad = blur_u * (0.45f + 0.55f * u1);
        feet.x += std::cos(ang) * rad;
        feet.y += std::sin(ang) * rad;
        return feet;
    }

    // Twin-window tie rotation helper: picks exact outer window_aim_pos among posts in from_zone watching target_zone.
    bool pick_vantage_aim_for_pair(std::uint8_t from_zone, std::uint8_t target_zone,
                                   int tie_seed, std::int32_t now_ms,
                                   std::uint32_t* out_post_idx, Vec3f* out_aim) const noexcept {
        if (!vantages_active() || from_zone >= Z_ || target_zone >= Z_) return false;
        const std::size_t inc_n = btc1_->incoming_vantage_count(static_cast<std::uint16_t>(target_zone));
        const auto* inc = btc1_->incoming_vantage_data(static_cast<std::uint16_t>(target_zone));
        const auto& vants = btc1_->vantages();
        if (!inc || inc_n == 0u) return false;

        float best_vf = 0.0f;
        for (std::size_t i = 0u; i < inc_n; ++i) {
            if (inc[i].from_zone == from_zone && inc[i].post_idx < vants.size() && inc[i].vis_frac > best_vf) {
                best_vf = inc[i].vis_frac;
            }
        }
        if (best_vf <= 0.0f) return false;

        std::uint32_t tied[8]{};
        int tied_n = 0;
        const float thresh = std::max(0.0f, best_vf - 0.15f);
        for (std::size_t i = 0u; i < inc_n && tied_n < 8; ++i) {
            if (inc[i].from_zone == from_zone && inc[i].post_idx < vants.size() && inc[i].vis_frac >= thresh) {
                tied[tied_n++] = inc[i].post_idx;
            }
        }
        if (tied_n == 0) return false;
        const std::uint32_t rot = static_cast<std::uint32_t>((tie_seed >= 0 ? tie_seed : 0) +
                                                             (now_ms > 0 ? (now_ms / 4000) : 0));
        const std::uint32_t chosen = tied[rot % static_cast<std::uint32_t>(tied_n)];
        const auto& vp = vants[chosen];
        if (out_post_idx) *out_post_idx = chosen;
        if (out_aim) *out_aim = Vec3f{vp.window_aim_pos.x, vp.window_aim_pos.y, vp.window_aim_pos.z};
        return true;
    }

    const botnav::btz::BtzGraph* graph_ = nullptr;
    const botbtc1::Btc1Store* btc1_ = nullptr;
    bool tact_vantages_ = false;
    std::uint32_t Z_ = 0;
    std::size_t E_ = 0;
    int num_ctx_ = 0;
    bool teambased_ = true;
    std::int32_t last_step_ms_ = -1;
    std::array<std::int32_t, kMaxContexts> ctx_last_step_ms_{};
    BeliefStats stats_{};

    std::array<SlotRoster, kMaxEnts> roster_{};
    std::array<ObserverPose, kMaxEnts> observers_{};
    std::array<SmokePlume, kMaxSmokes> smokes_{};
    std::array<std::array<std::uint8_t, kMaxObjectives>, kMaxContexts> obj_zones_{};
    std::array<std::size_t, kMaxContexts> obj_counts_{};
    std::vector<EnemyTrackMeta> meta_;
    std::vector<std::int32_t> personal_know_ms_;
    botpush::ThreatCueRing threat_ring_{};

    // Contiguous flat arrays (cache-friendly, zero map/unordered_map COFF bloat)
    std::vector<float> prob_;           // [num_ctx_ * kMaxEnts * Z_]
    std::vector<float> expected_;       // [num_ctx_ * Z_]
    std::vector<KillboxZone> killboxes_;// [num_ctx_ * Z_] Active Killbox entries + dwell
    std::vector<float> killbox_total_;  // [num_ctx_ * Z_] O(1) cached Active Killbox danger total
    std::vector<float> corridor_attrition_;  // [num_ctx_ * Z_] 25 s half-life corridor attrition memory
    std::array<bool, 2> prev_spawn_centroid_valid_{false, false};
    std::array<Vec3f, 2> prev_spawn_centroid_{};
    bool round_restart_armed_ = false;
    std::array<bool, 2> round_carryover_applied_{false, false};
    std::string prev_mapname_;
    std::array<std::array<EntryKillbox, kMaxEntryKillboxes>, kMaxContexts> entry_killboxes_{};
    std::vector<float> exit_killbox_total_;  // [num_ctx_ * E_] O(1) cached Active Entry-Edge Killbox total
    std::array<std::array<RecentDeath, kRecentDeathRingSize>, kMaxContexts> recent_deaths_{};
    std::array<std::size_t, kMaxContexts> recent_death_head_{};
    std::array<std::size_t, kMaxContexts> recent_death_count_{};
    std::vector<float> centrality_;     // [Z_] Pillar 5a static map centrality in [0, 1]
    std::vector<float> area_weight_;    // [Z_] W5 gentle walkable_area prior weights
    std::vector<float> area_prior_;     // [Z_] W5 normalized area-weighted baseline distribution
    std::array<std::int32_t, kMaxEnts> last_damage_ms_{};
    mutable std::vector<float> e_vis_;  // [num_ctx_ * Z_] cached unified clutch-scaled E_vis in [0, 1]
    std::vector<std::int32_t> last_cleared_ms_;       // [num_ctx_ * Z_] last ms when scratch_keep_[z] < 0.25f
    std::vector<LastHeardShot> last_heard_shot_;      // [num_ctx_ * kMaxEnts] admitted unsuppressed HeardShot per enemy
    std::array<std::array<HeardShotEntry, kHeardShotRingCap>, kMaxContexts> recent_heard_shots_{};
    std::array<std::size_t, kMaxContexts> recent_heard_head_{};
    void clear_heard_shot_all(int ent) noexcept {
        if (ent < 0 || ent >= kMaxEnts || last_heard_shot_.empty()) return;
        for (int c = 0; c < num_ctx_; ++c) {
            const std::size_t idx = static_cast<std::size_t>(c) * static_cast<std::size_t>(kMaxEnts) +
                                    static_cast<std::size_t>(ent);
            if (idx < last_heard_shot_.size()) last_heard_shot_[idx] = LastHeardShot{};
        }
    }
    mutable std::array<std::uint64_t, kMaxContexts> e_vis_gen_{};
    mutable std::array<std::int32_t, kMaxContexts> e_vis_ms_{};
    std::array<std::uint64_t, kMaxContexts> ctx_e_vis_epoch_{};

    // Precomputed static flow per context
    std::vector<float> exit_base_w_;    // [num_ctx_ * E]
    std::vector<float> static_stay_;    // [num_ctx_ * Z_]
    std::vector<float> static_exit_p_;  // [num_ctx_ * E]

    // Cached round-start opposing-spawn prior kernel (inherited by staggered spawns within 8 s)
    std::array<std::array<float, kMaxZones>, 2> round_spawn_prior_{};
    std::array<std::uint8_t, 2> round_spawn_origin_{kNoZone, kNoZone};
    std::array<std::int32_t, 2> round_spawn_ms_{-100000, -100000};

    // Scratch buffers reused across step() / on_cue() — zero per-step heap allocations
    std::vector<float> scratch_next_;
    std::vector<float> scratch_surv_;
    std::vector<float> scratch_keep_;
    std::vector<float> scratch_kernel_;

    // The map's threat_vis table, copied when the map loads, so that sum_rows() can read whole rows. [Z_ * Z_]
    std::vector<std::uint8_t> sees_;       // row a: graph_->threat_vis_u8(a, b) for every b
    std::vector<std::uint8_t> seen_from_;  // row b: graph_->threat_vis_u8(a, b) for every a
};

#if !defined(BOTNAV_USE_SPLIT_TU) || defined(BOTNAV_TU_BELIEF_IMPL)
#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
bool BeliefEngine::on_map_init(const botnav::btz::BtzGraph* graph, bool teambased,
                 const botbtc1::Btc1Store* btc1) {
    // preserve corridor_attrition_ & prev_spawn_centroid_ across live IW5 S&D round-restarts
    // on the same map (on_round() -> on_map_init(same_map)); real map loads or on_shutdown() wipe cleanly!
    const int want_ctx = teambased ? 2 : kMaxEnts;
    const bool preserve_att =
        round_restart_armed_ && graph && graph->loaded() &&
        graph->zone_count() == Z_ && want_ctx == num_ctx_ &&
        !prev_mapname_.empty() && graph->mapname() == prev_mapname_ &&
        corridor_attrition_.size() == static_cast<std::size_t>(want_ctx) * Z_;
    std::vector<float> saved_att;
    std::array<bool, 2> saved_cent_valid{false, false};
    std::array<Vec3f, 2> saved_cent{};
    if (preserve_att) {
        saved_att = std::move(corridor_attrition_);
        saved_cent_valid = prev_spawn_centroid_valid_;
        saved_cent = prev_spawn_centroid_;
    }
    on_shutdown();
    if (!graph || !graph->loaded() || graph->zone_count() < 1u || graph->zone_count() > kMaxZones) {
        return false;
    }
    graph_ = graph;
    Z_ = graph->zone_count();
    E_ = std::min(graph->exit_count(), static_cast<std::size_t>(kMaxEntryExits));
    btc1_ = (btc1 && btc1->loaded() && btc1->btz_zone_count() == Z_) ? btc1 : nullptr;
    teambased_ = teambased;
    num_ctx_ = teambased_ ? 2 : kMaxEnts;
    prev_mapname_ = graph->mapname();
    stats_ = BeliefStats{};
    stats_.zone_count = Z_;
    stats_.active_contexts = num_ctx_;
    stats_.teambased = teambased_;

    // Allocate compact flat storage: prob_[ctx * 18 * Z + e * Z + z]
    const std::size_t prob_n = static_cast<std::size_t>(num_ctx_) * kMaxEnts * Z_;
    const std::size_t ctx_z_n = static_cast<std::size_t>(num_ctx_) * Z_;
    prob_.assign(prob_n, 0.0f);
    expected_.assign(ctx_z_n, 0.0f);
    killboxes_.assign(ctx_z_n, KillboxZone{});
    killbox_total_.assign(ctx_z_n, 0.0f);
    if (preserve_att && saved_att.size() == ctx_z_n) {
        corridor_attrition_ = std::move(saved_att);
        prev_spawn_centroid_valid_ = saved_cent_valid;
        prev_spawn_centroid_ = saved_cent;
    } else {
        corridor_attrition_.assign(ctx_z_n, 0.0f);
        prev_spawn_centroid_valid_ = {false, false};
        prev_spawn_centroid_ = {};
    }
    round_restart_armed_ = false;
    round_carryover_applied_ = {false, false};
    exit_killbox_total_.assign(static_cast<std::size_t>(num_ctx_) * E_, 0.0f);
    clear_entry_killboxes(-1);
    clear_recent_deaths(-1);
    meta_.assign(static_cast<std::size_t>(num_ctx_) * static_cast<std::size_t>(kMaxEnts), EnemyTrackMeta{});
    if (teambased_) {
        personal_know_ms_.assign(
            static_cast<std::size_t>(num_ctx_) * static_cast<std::size_t>(kMaxEnts) * static_cast<std::size_t>(kMaxEnts),
            -100000);
    } else {
        personal_know_ms_.clear();
    }
    e_vis_.assign(ctx_z_n, 0.0f);
    last_cleared_ms_.assign(ctx_z_n, -100000);
    last_heard_shot_.assign(static_cast<std::size_t>(num_ctx_) * static_cast<std::size_t>(kMaxEnts), LastHeardShot{});
    for (auto& ring : recent_heard_shots_) ring.fill(HeardShotEntry{});
    recent_heard_head_.fill(0u);
    e_vis_gen_.fill(0u);
    e_vis_ms_.fill(-100000);
    ctx_e_vis_epoch_.fill(1u);
    scratch_next_.assign(Z_, 0.0f);
    scratch_surv_.assign(Z_, 1.0f);
    scratch_keep_.assign(Z_, 1.0f);
    scratch_kernel_.assign(Z_, 0.0f);
    sees_.resize(static_cast<std::size_t>(Z_) * Z_);
    seen_from_.resize(static_cast<std::size_t>(Z_) * Z_);
    for (std::uint32_t a = 0; a < Z_; ++a) {
        for (std::uint32_t b = 0; b < Z_; ++b) {
            const std::uint8_t v = graph_->threat_vis_u8(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b));
            sees_[static_cast<std::size_t>(a) * Z_ + b] = v;
            seen_from_[static_cast<std::size_t>(b) * Z_ + a] = v;
        }
    }

    for (int c = 0; c < kMaxContexts; ++c) {
        obj_counts_[static_cast<std::size_t>(c)] = 0;
    }
    for (int e = 0; e < kMaxEnts; ++e) {
        roster_[static_cast<std::size_t>(e)] = SlotRoster{};
        observers_[static_cast<std::size_t>(e)] = ObserverPose{};
        last_damage_ms_[static_cast<std::size_t>(e)] = -100000;
    }
    clear_smokes();
    threat_ring_.clear_all();
    last_step_ms_ = -1;
    ctx_last_step_ms_.fill(-1);
    round_spawn_origin_ = {kNoZone, kNoZone};
    round_spawn_ms_ = {-100000, -100000};

    compute_static_centrality();
    compute_area_prior();
    rebuild_static_flow();
    return true;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
bool BeliefEngine::on_cue(int observer_ent, CueKind kind, std::uint8_t cue_zone, float conf_01,
            int subject_ent_or_neg1, std::int32_t now_ms) {
    if (!loaded() || cue_zone >= Z_) return false;
    const int ctx = context_for_ent(observer_ent);
    if (ctx < 0) return false;

    const float conf = detail::clampf(std::isfinite(conf_01) ? conf_01 : 0.7f, 0.05f, 1.0f);
    // Spatial uncertainty kernel scale (in walk_time deciseconds) & Bayes boost by cue kind
    float sigma_ds = 22.0f;
    float alpha = 5.0f;     // multiplicative likelihood lift
    float beta = 0.08f;     // rejuvenation floor (wakes cleared zones on real audio/radar)
    switch (kind) {
        case CueKind::HeardShot:     sigma_ds = 22.0f; alpha = 6.0f;  beta = 0.30f; break;
        case CueKind::Footstep:      sigma_ds = 14.0f; alpha = 8.0f;  beta = 0.35f; break;
        case CueKind::RadarUav:      sigma_ds = 10.0f; alpha = 12.0f; beta = 0.50f; break;
        case CueKind::TeammateDeath: sigma_ds = 28.0f; alpha = 4.5f;  beta = 0.25f; break;
        case CueKind::DamageDir:     sigma_ds = 25.0f; alpha = 5.5f;  beta = 0.28f; break;
        case CueKind::Heartbeat:     sigma_ds = 12.0f; alpha = 10.0f; beta = 0.45f; break;
    }
    alpha *= conf;
    beta *= conf;

    // Build compact normalized spatial kernel centered on cue_zone using walk_time_ds
    float k_sum = 0.0f;
    for (std::uint32_t z = 0; z < Z_; ++z) {
        float kv = 0.0f;
        if (z == cue_zone) {
            kv = 1.0f;
        } else {
            const std::uint16_t ds = graph_->walk_time_ds(cue_zone, static_cast<std::uint8_t>(z));
            if (ds != kWalkUnreachable && static_cast<float>(ds) <= sigma_ds * 2.5f) {
                const float r = static_cast<float>(ds) / sigma_ds;
                kv = std::exp(-0.5f * r * r);
            }
        }
        scratch_kernel_[z] = kv;
        k_sum += kv;
    }
    const float inv_ksum = (k_sum > 1e-6f) ? (1.0f / k_sum) : 1.0f;

    // Case 1: Attributed cue (identifies a specific living enemy slot)
    if (kind == CueKind::HeardShot && ctx >= 0 && ctx < num_ctx_) {
        auto& head = recent_heard_head_[static_cast<std::size_t>(ctx)];
        recent_heard_shots_[static_cast<std::size_t>(ctx)][head % kHeardShotRingCap] =
            HeardShotEntry{cue_zone, now_ms, static_cast<std::int16_t>(subject_ent_or_neg1)};
        head = (head + 1u) % kHeardShotRingCap;
        if (subject_ent_or_neg1 >= 0 && subject_ent_or_neg1 < kMaxEnts &&
            is_tracked_living_enemy(ctx, subject_ent_or_neg1)) {
            const std::size_t idx = static_cast<std::size_t>(ctx) * static_cast<std::size_t>(kMaxEnts) +
                                    static_cast<std::size_t>(subject_ent_or_neg1);
            if (idx < last_heard_shot_.size()) {
                last_heard_shot_[idx] = LastHeardShot{cue_zone, now_ms};
            }
        }
    }
    if (subject_ent_or_neg1 >= 0 && subject_ent_or_neg1 < kMaxEnts) {
        if (!is_tracked_living_enemy(ctx, subject_ent_or_neg1)) {
            ++stats_.cues;
            return false;
        }
        apply_cue_kernel_to_slot(ctx, subject_ent_or_neg1, cue_zone, alpha, beta, inv_ksum, now_ms);
        personal_know_set(ctx, subject_ent_or_neg1, observer_ent, now_ms);
        ++stats_.cues;
        return true;
    }

    // Case 2: Anonymous cue — distribute softly across unseen living enemies by affinity
    std::array<float, kMaxEnts> aff{};
    float aff_sum = 0.0f;
    int cand_count = 0;
    for (int e = 0; e < kMaxEnts; ++e) {
        if (!is_tracked_living_enemy(ctx, e)) continue;
        const auto& m = meta_at(ctx, e);
        // Skip enemies freshly pinned right now in a far zone (we literally see them elsewhere!)
        if (m.last_pin_ms >= 0 && (now_ms - m.last_pin_ms) <= 350 &&
            m.last_pin_zone < Z_ && scratch_kernel_[m.last_pin_zone] < 0.05f) {
            continue;
        }
        const float* pe = slot_prob(ctx, e);
        float a = 0.02f;
        for (std::uint32_t z = 0; z < Z_; ++z) {
            if (scratch_kernel_[z] > 0.0f) a += pe[z] * scratch_kernel_[z];
        }
        aff[static_cast<std::size_t>(e)] = a;
        aff_sum += a;
        ++cand_count;
    }
    if (cand_count == 0 || aff_sum <= 1e-9f) {
        ++stats_.cues;
        return false;
    }
    for (int e = 0; e < kMaxEnts; ++e) {
        const float a = aff[static_cast<std::size_t>(e)];
        if (a <= 0.0f) continue;
        const float w = detail::clampf(a / aff_sum, 0.15f, 1.0f);
        apply_cue_kernel_to_slot(ctx, e, cue_zone, alpha * w, beta * w, inv_ksum, now_ms);
    }

    ++stats_.cues;
    return true;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
void BeliefEngine::step(std::int32_t now_ms, SmokeBlockedFn smoke_cb, void* smoke_user) {
    step_slice(now_ms, 0, 1, smoke_cb, smoke_user);
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
void BeliefEngine::step_slice(std::int32_t now_ms, int phase_idx, int num_phases,
                              SmokeBlockedFn smoke_cb, void* smoke_user) {
    if (!loaded()) return;
    const int eff_phases = (num_phases > 1) ? num_phases : 1;
    const int eff_phase = ((phase_idx % eff_phases) + eff_phases) % eff_phases;
    last_step_ms_ = now_ms;
    expire_smokes(now_ms);

#ifdef BELIEF_MUTANT_KILLBOX_FFA_FAST_DECAY
    const float kb_hl = kKillboxHalfLifeTeamSec;
#else
    const float kb_hl = teambased_ ? kKillboxHalfLifeTeamSec : kKillboxHalfLifeFfaSec;
#endif

    for (int ctx = 0; ctx < num_ctx_; ++ctx) {
        if (eff_phases > 1) {
            if (teambased_) {
                const int target_phase = (ctx == 0) ? 0 : (eff_phases / 2);
                if (eff_phase != target_phase) continue;
            } else {
                if ((ctx % eff_phases) != eff_phase) continue;
            }
        }
        // Skip inactive FFA contexts to keep 64-slot CPU well under budget
        if (!teambased_ && (!roster_[static_cast<std::size_t>(ctx)].active ||
                            !roster_[static_cast<std::size_t>(ctx)].alive)) {
            continue;
        }

        const std::int32_t prev_ms = ctx_last_step_ms_[static_cast<std::size_t>(ctx)];
        float dt_sec = static_cast<float>(kDefaultStepMs) * 0.001f;
        if (prev_ms >= 0 && now_ms > prev_ms) {
            dt_sec = detail::clampf(static_cast<float>(now_ms - prev_ms) * 0.001f, 0.05f, 1.0f);
        }
        ctx_last_step_ms_[static_cast<std::size_t>(ctx)] = now_ms;
        const float dt_ratio = dt_sec / 0.25f;
        const float kb_decay = std::pow(0.5f, dt_sec / kb_hl);

        // 1. Update Active Killboxes: 0-enemy instant clear, survived-dwell clear, mode-scaled decay
        step_killboxes_ctx(ctx, dt_sec, kb_decay, now_ms);

        // 2. Precompute combined single-pass crouch-safe clearing keep[B] ONCE for ctx
        const bool any_clear = build_context_keep_mask(ctx, dt_sec, now_ms, smoke_cb, smoke_user);
        if (any_clear && !last_cleared_ms_.empty()) {
            std::int32_t* lc_row = &last_cleared_ms_[static_cast<std::size_t>(ctx) * Z_];
            for (std::uint32_t z = 0u; z < Z_; ++z) {
                if (scratch_keep_[z] < 0.25f) {
                    lc_row[z] = now_ms;
                }
            }
        }

        // 3. Advance each living enemy e in ctx: Exit Flow -> Single-Pass Bayes Clear
        float* exp_out = &expected_[static_cast<std::size_t>(ctx) * Z_];
        std::fill(exp_out, exp_out + Z_, 0.0f);

        for (int e = 0; e < kMaxEnts; ++e) {
            if (!is_tracked_living_enemy(ctx, e)) continue;
            auto& m = meta_at(ctx, e);
            float* pe = slot_prob_mut(ctx, e);

            const bool fresh_pin = (m.last_pin_ms >= 0) && ((now_ms - m.last_pin_ms) < kPinHoldMs);

            if (!fresh_pin) {
                // 3a. Goal-biased non-backtracking exit flow
                const std::uint8_t orig =
                    (m.origin_zone < Z_ && m.origin_ms >= 0 && (now_ms - m.origin_ms) <= kMomentumWindowMs)
                        ? m.origin_zone
                        : kNoZone;
                apply_exit_flow(ctx, pe, orig, dt_ratio);

                // 3b. Single-pass crouch-safe Bayes sight-clearing (Planner Tightening #3)
                if (any_clear) {
                    apply_single_pass_bayes_clear(ctx, e, pe, dt_ratio);
                }
            }

            // Accumulate E[z] = sum_{e in enemies} p_e[z]
            for (std::uint32_t z = 0; z < Z_; ++z) {
                exp_out[z] += pe[z];
            }
        }
        bump_e_vis_epoch(ctx);
        if (teambased_) {
            recompute_exposure_ctx(ctx, now_ms);
        }
    }
    ++stats_.steps;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
WatcherQuery BeliefEngine::top_watcher_zone(int ctx, std::uint8_t target_zone,
                              int tie_seed, std::int32_t now_ms) const noexcept {
    WatcherQuery out{};
    if (!loaded() || ctx < 0 || ctx >= num_ctx_ || target_zone >= Z_) return out;
    const float* E = expected_array(ctx);
    const std::uint8_t* row = &seen_from_[static_cast<std::size_t>(target_zone) * Z_];
    constexpr float kInv255 = 1.0f / 255.0f;

    // Precompute per-from_zone max incoming .btc1 v2 window vis onto target_zone (O(incoming windows), usually 0..6).
    float win_vis[kMaxZones]{};
    const bool use_v = vantages_active();
    if (use_v) {
        const std::size_t inc_n = btc1_->incoming_vantage_count(static_cast<std::uint16_t>(target_zone));
        const auto* inc = btc1_->incoming_vantage_data(static_cast<std::uint16_t>(target_zone));
        for (std::size_t i = 0u; i < inc_n; ++i) {
            const auto fz = inc[i].from_zone;
            if (fz < Z_ && fz != target_zone && inc[i].vis_frac > win_vis[fz]) {
                win_vis[fz] = inc[i].vis_frac;
            }
        }
    }

    float total = 0.0f;
    float best_c = 0.0f;
    std::uint8_t best_z = kNoZone;
    for (std::uint32_t z = 0u; z < Z_; ++z) {
#ifndef BELIEF_MUTANT_WATCHER_AIMS_SELF
        if (z == target_zone) continue;
#endif
        const float ez = E[z];
#ifdef BELIEF_MUTANT_WATCHER_USES_FLOOR
        if (!(ez >= kExposureNoiseFloorFull)) continue;
#else
        if (!(ez > 0.0f)) continue;
#endif
        const float btz_vf = static_cast<float>(row[z]) * kInv255;
        const float vf = (use_v && win_vis[z] > btz_vf) ? win_vis[z] : btz_vf;
        if (vf <= 0.0f) continue;
        const float contrib = ez * vf;
        total += contrib;
        if (contrib > best_c) {
            best_c = contrib;
            best_z = static_cast<std::uint8_t>(z);
        }
    }
    out.watch_danger = total;
    if (best_z == kNoZone) return out;

    out.ok = true;
    out.watcher_zone = best_z;
    out.top_contrib = best_c;
    out.watcher_expected = E[best_z];

#ifndef BELIEF_MUTANT_VANTAGE_CENTER_NOT_WINDOW
    if (use_v && win_vis[best_z] > 0.0f) {
        std::uint32_t picked_idx = 0u;
        Vec3f aim{};
        if (pick_vantage_aim_for_pair(best_z, target_zone, (tie_seed >= 0) ? tie_seed : ctx, now_ms, &picked_idx, &aim)) {
            out.look_pt = aim;
            out.from_vantage = true;
            out.vantage_post_idx = picked_idx;
            return out;
        }
    }
#else
    (void)tie_seed;
    (void)now_ms;
#endif
    const auto* wzd = graph_->zone(best_z);
    out.look_pt = Vec3f{wzd->center[0], wzd->center[1], wzd->center[2] + 50.0f};
    return out;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
PreaimQuery BeliefEngine::query_preaim(int bot_ent, std::uint8_t my_zone, std::int32_t now_ms,
                                       const TeammateCalloutFilter* filter,
                                       const Vec3f* observer_origin,
                                       const Vec3f* travel_dir,
                                       float min_travel_dot) const noexcept {
    PreaimQuery out{};
    const int ctx = context_for_ent(bot_ent);
    if (!loaded() || ctx < 0 || my_zone >= Z_) return out;

    const float* E = expected_array(ctx);
    std::array<float, kMaxZones> hidden_mass{};
    bool use_hidden = false;
#ifndef BELIEF_MUTANT_PREAIM_IGNORES_FILTER
    if (filter && filter->enabled) {
        use_hidden = true;
        compute_hidden_mass(ctx, *filter, hidden_mass);
    }
#else
    (void)filter;
#endif
    auto eff_expected = [&](std::uint32_t z) noexcept -> float {
        const float raw = E[z];
        if (!use_hidden) return raw;
        const float rem = raw - hidden_mass[z];
        return (rem > 0.0f) ? rem : 0.0f;
    };

    const auto* my_zd = graph_->zone(my_zone);
    const Vec3f obs = observer_origin
        ? *observer_origin
        : (my_zd ? Vec3f{my_zd->center[0], my_zd->center[1], my_zd->center[2]} : Vec3f{});
    bool has_cone = false;
    float tdir_x = 0.0f;
    float tdir_y = 0.0f;
    if (travel_dir != nullptr && min_travel_dot > -1.5f) {
        const float tl = std::sqrt(travel_dir->x * travel_dir->x + travel_dir->y * travel_dir->y);
        if (tl > 1e-4f) {
            tdir_x = travel_dir->x / tl;
            tdir_y = travel_dir->y / tl;
            has_cone = true;
        }
    }
    const auto ex_slice = graph_->exit_slice(my_zone);
    const bool use_v = vantages_active();
    auto resolve_aim = [&](std::uint8_t z, bool try_vantage,
                           Vec3f& aim_out, bool& from_v_out, std::uint32_t& v_idx_out) noexcept {
        from_v_out = false;
        v_idx_out = 0u;
#ifndef BELIEF_MUTANT_VANTAGE_CENTER_NOT_WINDOW
        if (try_vantage && use_v) {
            std::uint32_t picked_idx = 0u;
            Vec3f aim{};
            if (pick_vantage_aim_for_pair(z, my_zone, bot_ent, now_ms, &picked_idx, &aim)) {
                aim_out = aim;
                from_v_out = true;
                v_idx_out = picked_idx;
                return;
            }
        }
#else
        (void)try_vantage;
        (void)now_ms;
#endif
        for (std::size_t i = 0; i < ex_slice.second; ++i) {
            if (ex_slice.first[i].to_zone == z) {
                aim_out = Vec3f{ex_slice.first[i].center[0],
                                ex_slice.first[i].center[1],
                                ex_slice.first[i].center[2] + 50.0f};
                return;
            }
        }
        const auto* zd = graph_->zone(z);
        aim_out = Vec3f{zd->center[0], zd->center[1], zd->center[2] + 50.0f};
    };
    auto passes_cone = [&](const Vec3f& aim_pt) noexcept -> bool {
#ifdef BELIEF_MUTANT_PREAIM_IGNORES_TRAVEL_DIR
        (void)aim_pt;
        (void)obs;
        (void)has_cone;
        (void)tdir_x;
        (void)tdir_y;
        (void)min_travel_dot;
        return true;
#else
        if (!has_cone) return true;
        const float dx = aim_pt.x - obs.x;
        const float dy = aim_pt.y - obs.y;
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d <= 1.0f) return true;
        return ((dx * tdir_x + dy * tdir_y) / d) >= min_travel_dot;
#endif
    };
    // WS2.2 eye-height overhead reject & <= 30 deg clamp for mid-range 2nd-story windows.
    auto check_and_clamp_preaim_pitch = [&](Vec3f& aim_pt) noexcept -> bool {
        const float eye_z = obs.z + 56.0f;
        const float dx = aim_pt.x - obs.x;
        const float dy = aim_pt.y - obs.y;
        const float flat_d = std::sqrt(dx * dx + dy * dy);
        const float dz = aim_pt.z - eye_z;
        constexpr float kTan42Deg = 0.90040404f;
        constexpr float kTan30Deg = 0.57735027f;
        if ((flat_d < 110.0f && dz > 64.0f) || (flat_d > 1.0f ? (dz > flat_d * kTan42Deg) : (dz > 64.0f))) {
            return false;
        }
        if (flat_d > 1.0f) {
            const float max_z = eye_z + flat_d * kTan30Deg;
            if (aim_pt.z > max_z) aim_pt.z = max_z;
        }
        return true;
    };

    float best_score = 0.0f;
    std::uint8_t best_z = kNoZone;
    bool best_from_vantage = false;
    std::uint32_t best_vantage_idx = 0u;
    Vec3f best_aim{};
    for (std::uint32_t z = 0; z < Z_; ++z) {
        if (z == my_zone) continue;
        const float ez = eff_expected(z);
        if (ez <= 1e-4f) continue;
        const float tv = graph_->threat_vis_frac(my_zone, static_cast<std::uint8_t>(z));
        if (tv <= 0.0f) continue;
        const float score = tv * ez;
        if (score <= best_score) continue;
        Vec3f cand_aim{};
        bool cand_from_v = false;
        std::uint32_t cand_v_idx = 0u;
        resolve_aim(static_cast<std::uint8_t>(z), false, cand_aim, cand_from_v, cand_v_idx);
        if (!passes_cone(cand_aim) || !check_and_clamp_preaim_pitch(cand_aim)) continue;
        best_score = score;
        best_z = static_cast<std::uint8_t>(z);
        best_from_vantage = cand_from_v;
        best_vantage_idx = cand_v_idx;
        best_aim = cand_aim;
    }
    if (use_v) {
        const std::size_t inc_n = btc1_->incoming_vantage_count(static_cast<std::uint16_t>(my_zone));
        const auto* inc = btc1_->incoming_vantage_data(static_cast<std::uint16_t>(my_zone));
        for (std::size_t i = 0u; i < inc_n; ++i) {
            const std::uint16_t fz = inc[i].from_zone;
            if (fz >= Z_ || fz == my_zone) continue;
            const float ez = eff_expected(fz);
            if (ez <= 1e-4f) continue;
            const float score = inc[i].vis_frac * ez;
            if (!(score > best_score || (score == best_score && fz == best_z && !best_from_vantage))) continue;
            Vec3f cand_aim{};
            bool cand_from_v = false;
            std::uint32_t cand_v_idx = 0u;
            resolve_aim(static_cast<std::uint8_t>(fz), true, cand_aim, cand_from_v, cand_v_idx);
            if (!passes_cone(cand_aim) || !check_and_clamp_preaim_pitch(cand_aim)) continue;
            best_score = score;
            best_z = static_cast<std::uint8_t>(fz);
            best_from_vantage = cand_from_v;
            best_vantage_idx = cand_v_idx;
            best_aim = cand_aim;
        }
    }
    if (best_z == kNoZone) return out;

    out.ok = true;
    out.zone_id = best_z;
    out.threat_score = best_score;
    out.expected_enemies = eff_expected(best_z);
    out.aim_pt = best_aim;
    out.from_vantage = best_from_vantage;
    out.vantage_post_idx = best_vantage_idx;
    return out;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
StreakQuery BeliefEngine::query_airstrike_ctx(int ctx, float strike_r) const noexcept {
    StreakQuery out{};
    if (!loaded() || ctx < 0 || ctx >= num_ctx_ || !(strike_r > 0.0f)) return out;

    const float r2 = strike_r * strike_r;
    const float* E = expected_array(ctx);
    float best_exposed = 0.0f;
    std::uint8_t best_c = kNoZone;

    // Four centres at a time (see sum_rows). Both lists stay in the order of the areas, so each centre's additions,
    // and the choice between equal centres, are the same as one by one.
    std::array<float, kMaxZones> cx, cy, zx, zy, zw;
    std::array<std::uint8_t, kMaxZones> c_of;
    std::size_t n_c = 0u, n_z = 0u;
    for (std::uint32_t z = 0; z < Z_; ++z) {
        const auto* zz = graph_->zone(static_cast<std::uint8_t>(z));
#ifndef BELIEF_MUTANT_BOMB_UNDERGROUND_TUNNEL
        const bool centre_ok = !(zz->sky_exposure < kStreakMinCenterSky);
#else
        const bool centre_ok = true;
#endif
        if (centre_ok) {
            cx[n_c] = zz->center[0];
            cy[n_c] = zz->center[1];
            c_of[n_c] = static_cast<std::uint8_t>(z);
            ++n_c;
        }
        const float ez = E[z];
        if (ez <= 1e-4f) continue;
        zx[n_z] = zz->center[0];
        zy[n_z] = zz->center[1];
#ifdef BELIEF_MUTANT_BOMB_UNDERGROUND_TUNNEL
        zw[n_z] = ez;
#else
        zw[n_z] = ez * zz->sky_exposure;
#endif
        ++n_z;
    }
    const __m128 vr2 = _mm_set1_ps(r2);
    for (std::size_t i = 0; i < n_c; i += kLanes) {
        alignas(16) float x[kLanes]{}, y[kLanes]{}, sum[kLanes];
        const std::size_t lanes = std::min(kLanes, n_c - i);
        for (std::size_t k = 0; k < lanes; ++k) {
            x[k] = cx[i + k];
            y[k] = cy[i + k];
        }
        const __m128 vx = _mm_load_ps(x), vy = _mm_load_ps(y);
        __m128 exposed = _mm_setzero_ps();
        for (std::size_t j = 0; j < n_z; ++j) {
            const __m128 dx = _mm_sub_ps(vx, _mm_set1_ps(zx[j]));
            const __m128 dy = _mm_sub_ps(vy, _mm_set1_ps(zy[j]));
            const __m128 d2 = _mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dy, dy));
            // An area that is too far away adds +0, which changes nothing: no sum is ever -0
            exposed = _mm_add_ps(exposed, _mm_and_ps(_mm_cmple_ps(d2, vr2), _mm_set1_ps(zw[j])));
        }
        _mm_store_ps(sum, exposed);
        for (std::size_t k = 0; k < lanes; ++k) {
            if (sum[k] > best_exposed) {
                best_exposed = sum[k];
                best_c = c_of[i + k];
            }
        }
    }
    if (best_c == kNoZone) return out;
    const auto* bcz = graph_->zone(best_c);
    out.zone_id = best_c;
    out.target_pt = Vec3f{bcz->center[0], bcz->center[1], bcz->center[2]};
    out.expected_exposed = best_exposed;
    out.sky_exposure = bcz->sky_exposure;
    out.ok = (best_exposed >= kStreakSurenessMin);
    return out;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
HighgroundQuery BeliefEngine::query_highground(int bot_ent, std::uint8_t my_zone,
                                 std::uint16_t max_walk_ds,
                                 const std::uint8_t* skip_mask,
                                 std::size_t skip_len) const noexcept {
    HighgroundQuery out{};
    const int ctx = context_for_ent(bot_ent);
    if (!loaded() || ctx < 0 || my_zone >= Z_) return out;

    const float* E = expected_array(ctx);
    float best_score = 0.0f;
    std::uint8_t best_z = kNoZone;
    std::uint8_t best_look_z = kNoZone;

    std::array<float, kMaxZones> hot;
    for (std::uint32_t t = 0; t < Z_; ++t) hot[t] = E[t] + 0.15f * centrality_[t];
    NearAreas near_by;
    find_near(my_zone, max_walk_ds, near_by);
    sum_rows<true>(sees_, hot.data(), near_by);
    const bool vantages_on = vantages_active();
#ifdef BELIEF_MUTANT_SKIP_MASK_IGNORED_HG_COVER
    (void)skip_mask;
    (void)skip_len;
#endif
    for (std::size_t i = 0; i < near_by.n; ++i) {
        // Also skipped before: an area without a look target. That never decides, because a sum above 0 has one, and
        // a sum that isn't a number never gets the best score.
        float vis_hot = near_by.sum[i];
        const std::uint8_t nz = near_by.z[i];
#ifndef BELIEF_MUTANT_SKIP_MASK_IGNORED_HG_COVER
        if (skip_mask && nz < skip_len && skip_mask[nz] != 0u) continue;
#endif
        if (vantages_on && btc1_->zone_vantage_count(static_cast<std::uint16_t>(nz)) > 0u) {
            const auto* vp = btc1_->zone_vantage_data(static_cast<std::uint16_t>(nz));
            const std::size_t vn = btc1_->zone_vantage_count(static_cast<std::uint16_t>(nz));
            float best_post_extra = 0.0f;
            for (std::size_t vi = 0u; vi < vn; ++vi) {
                const auto& p = vp[vi];
                const auto* tgts = btc1_->vantage_targets(p);
                if (!tgts) continue;
                // Reward walled windows (low exposed sectors, high pie_score) over 360-deg exposed fishbowls,
                // and score by best single target lane (never total sightline count).
                const int exp_sec = p.exposed_sector_count();
                const float wall_w = (exp_sec <= 3) ? (0.85f + 0.35f * (static_cast<float>(p.pie_score_u8) * (1.0f / 255.0f)))
                                                    : (0.45f + 0.20f * (static_cast<float>(p.pie_score_u8) * (1.0f / 255.0f)));
                for (std::uint16_t k = 0u; k < p.vis_count; ++k) {
                    const std::uint16_t tz = tgts[k].target_zone;
                    if (tz >= Z_ || tz == nz || hot[tz] <= 1e-4f) continue;
                    const float btz_tv = graph_->threat_vis_frac(nz, static_cast<std::uint8_t>(tz));
                    const float extra_vis = (tgts[k].vis_frac > btz_tv) ? (tgts[k].vis_frac - btz_tv) : 0.0f;
                    const float contrib = extra_vis * hot[tz] * wall_w;
                    if (contrib > best_post_extra) best_post_extra = contrib;
                }
            }
            vis_hot += best_post_extra;
        }
        if (vis_hot <= 0.0f) continue;
        const auto* zd = graph_->zone(nz);
        const float elev_w = std::max(0.0f, zd->elevation_advantage) + 20.0f;
        const float travel_pen = 1.0f + 0.015f * static_cast<float>(near_by.wd[i]);
        const float score = (elev_w * vis_hot) / travel_pen;
        if (score > best_score) {
            best_score = score;
            best_z = nz;
        }
    }
    if (best_z == kNoZone) return out;
    // Only the best area needs its look target: the first one with the largest part of its sum
    float top_target_s = 0.0f;
    for (std::uint32_t t = 0; t < Z_; ++t) {
        if (t == best_z || hot[t] <= 1e-4f) continue;
        float tv = graph_->threat_vis_frac(best_z, static_cast<std::uint8_t>(t));
        if (vantages_on) {
            const float wv = btc1_->max_window_vis(static_cast<std::uint16_t>(best_z), static_cast<std::uint16_t>(t));
            if (wv > tv) tv = wv;
        }
        if (tv <= 0.0f) continue;
        const float contrib = tv * hot[t];
        if (contrib > top_target_s) {
            top_target_s = contrib;
            best_look_z = static_cast<std::uint8_t>(t);
        }
    }
    if (best_look_z == kNoZone) return out;
    const auto* bzd = graph_->zone(best_z);
    const auto* lzd = graph_->zone(best_look_z);
    const bool has_ov = (bzd->flags & botnav::btz::kZoneFlagHasOverlook) != 0u;
    const float* pt = has_ov ? bzd->overlook : bzd->center;
    out.ok = true;
    out.zone_id = best_z;
    out.overlook_pt = Vec3f{pt[0], pt[1], pt[2]};
    out.look_at_pt = Vec3f{lzd->center[0], lzd->center[1], lzd->center[2] + 50.0f};
    out.score = best_score;
    return out;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
void BeliefEngine::compute_static_centrality() {
    centrality_.assign(Z_, 0.0f);
    if (!loaded() || Z_ < 3u) return;
#ifdef BELIEF_MUTANT_CENTRALITY_ALL_ZERO
    return;
#endif
    const std::size_t max_e = graph_->exit_count();
    std::vector<std::uint8_t> adj_to;
    adj_to.reserve(max_e);
    std::array<std::uint32_t, kMaxZones + 1u> adj_off{};
    std::array<std::uint32_t, kMaxZones> in_deg{};
    std::array<std::uint16_t, kMaxZones> seen{};
    std::uint16_t stamp = 0u;

    for (std::uint32_t u = 0u; u < Z_; ++u) {
        adj_off[u] = static_cast<std::uint32_t>(adj_to.size());
        ++stamp;
        const auto ex = graph_->exit_slice(static_cast<std::uint8_t>(u));
        for (std::size_t i = 0u; i < ex.second; ++i) {
            const std::uint8_t v = ex.first[i].to_zone;
            if (v >= Z_ || v == u || ex.first[i].travel_ds == 0u || ex.first[i].travel_ds == kWalkUnreachable) {
                continue;
            }
            if (seen[v] == stamp) continue;
            seen[v] = stamp;
            adj_to.push_back(v);
            ++in_deg[v];
        }
    }
    adj_off[Z_] = static_cast<std::uint32_t>(adj_to.size());

    std::array<std::uint32_t, kMaxZones + 1u> radj_off{};
    std::array<std::uint32_t, kMaxZones> radj_cur{};
    std::uint32_t rsum = 0u;
    for (std::uint32_t v = 0u; v < Z_; ++v) {
        radj_off[v] = rsum;
        radj_cur[v] = rsum;
        rsum += in_deg[v];
    }
    radj_off[Z_] = rsum;
    std::vector<std::uint8_t> radj_from(rsum, 0u);
    for (std::uint32_t u = 0u; u < Z_; ++u) {
        for (std::uint32_t ei = adj_off[u]; ei < adj_off[u + 1u]; ++ei) {
            const std::uint8_t v = adj_to[ei];
            radj_from[radj_cur[v]++] = static_cast<std::uint8_t>(u);
        }
    }

    std::array<float, kMaxZones> cb{};
    std::array<std::int16_t, kMaxZones> dist{};
    std::array<float, kMaxZones> sigma{};
    std::array<float, kMaxZones> delta{};
    std::array<std::uint8_t, kMaxZones> order{};

    for (std::uint32_t s = 0u; s < Z_; ++s) {
        for (std::uint32_t i = 0u; i < Z_; ++i) {
            dist[i] = -1;
            sigma[i] = 0.0f;
            delta[i] = 0.0f;
        }
        dist[s] = 0;
        sigma[s] = 1.0f;
        std::uint32_t q_head = 0u, q_tail = 0u;
        order[q_tail++] = static_cast<std::uint8_t>(s);

        while (q_head < q_tail) {
            const std::uint8_t v = order[q_head++];
            const std::int16_t dv1 = static_cast<std::int16_t>(dist[v] + 1);
            const float sv = sigma[v];
            for (std::uint32_t ei = adj_off[v]; ei < adj_off[v + 1u]; ++ei) {
                const std::uint8_t w = adj_to[ei];
                if (dist[w] < 0) {
                    dist[w] = dv1;
                    order[q_tail++] = w;
                }
                if (dist[w] == dv1) {
                    sigma[w] += sv;
                }
            }
        }

        for (std::uint32_t k = q_tail; k > 1u; --k) {
            const std::uint8_t w = order[k - 1u];
            const float sw = sigma[w];
            if (!(sw > 0.0f)) continue;
            const std::int16_t pred_d = static_cast<std::int16_t>(dist[w] - 1);
            const float coeff = (1.0f + delta[w]) / sw;
            for (std::uint32_t ei = radj_off[w]; ei < radj_off[w + 1u]; ++ei) {
                const std::uint8_t u = radj_from[ei];
                if (dist[u] == pred_d) {
                    delta[u] += sigma[u] * coeff;
                }
            }
            cb[w] += delta[w];
        }
    }

    float max_cb = 0.0f;
    for (std::uint32_t z = 0u; z < Z_; ++z) {
        if (cb[z] > max_cb) max_cb = cb[z];
    }
    if (max_cb > 1e-6f) {
        const float inv = 1.0f / max_cb;
        for (std::uint32_t z = 0u; z < Z_; ++z) {
            centrality_[z] = detail::clampf(cb[z] * inv, 0.0f, 1.0f);
        }
    }
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
float BeliefEngine::projected_moving_arrival(int ctx, std::uint8_t target_zone,
                                             std::int32_t now_ms, int max_hops,
                                             const TeammateCalloutFilter* filter) const noexcept {
    if (!loaded() || !motion_on_ || ctx < 0 || ctx >= num_ctx_ || target_zone >= Z_ || max_hops <= 0) {
        return 0.0f;
    }
    const int hops = (max_hops >= 2) ? 2 : 1;
    const std::uint16_t max_ds = (hops >= 2) ? kForesight2HopMaxDs : kForesight1HopMaxDs;
    const float* base_w = (E_ > 0u) ? &exit_base_w_[static_cast<std::size_t>(ctx) * E_] : nullptr;
    float total = 0.0f;

    for (int e = 0; e < kMaxEnts; ++e) {
        if (!is_tracked_living_enemy(ctx, e)) continue;
        const auto& m = meta_at(ctx, e);
        if (m.last_pin_zone >= Z_ || m.last_pin_ms < 0 || now_ms < m.last_pin_ms) continue;
        const std::uint8_t cur_z = m.last_pin_zone;
        if (cur_z == target_zone) continue;

        const std::uint8_t from_z = moved_from(ctx, e, now_ms);
#ifdef BELIEF_MUTANT_W4_PROJECTS_STATIONARY
        const std::uint8_t eff_from = (from_z < Z_) ? cur_z : cur_z;
        (void)eff_from;
#else
        // Require confirmed zone-to-zone transition within kMotionHoldMs (4 s)
        // so unseen spawns (last_pin_zone==kNoZone), single sightings, sound-only cues, and campers stay 0.0!
        if (from_z >= Z_ || m.from_zone >= Z_ || m.origin_zone != m.from_zone ||
            m.from_zone == cur_z || now_ms < m.from_ms || (now_ms - m.from_ms) > kMotionHoldMs ||
            (now_ms - m.last_pin_ms) > kMotionHoldMs) {
            continue;
        }
        if (m.has_pin_vel) {
            const float spd2 = m.pin_vel.x * m.pin_vel.x + m.pin_vel.y * m.pin_vel.y;
            if (spd2 < kForesightMinSpeedU * kForesightMinSpeedU) continue;
        }
#endif

#ifndef BELIEF_MUTANT_W4_IGNORES_CALLOUT_FILTER
        if (filter != nullptr && filter->enabled && m.observer_ent != filter->bot_ent) {
            bool allowed = false;
            if (filter->bot_ent >= 0 && filter->bot_ent < kMaxEnts) {
                const std::int32_t pk = personal_know_get(ctx, e, filter->bot_ent);
                if (pk >= 0 && now_ms >= pk && (now_ms - pk) <= kMotionHoldMs) {
                    allowed = true;
                }
            }
            if (!allowed) {
                const auto* czd = graph_->zone(cur_z);
                const Vec3f feet = m.has_pin_feet
                    ? m.pin_feet
                    : Vec3f{czd->center[0], czd->center[1], czd->center[2]};
                allowed = teammate_pin_allowed(m, feet, *filter);
            }
            if (!allowed) continue;
        }
#else
        (void)filter;
#endif

        const float age_s = static_cast<float>(now_ms - m.last_pin_ms) * 0.001f;
        const float rec = detail::clampf(1.0f - age_s * (1.0f / 4.5f), 0.25f, 1.0f);
        const float* pe = slot_prob(ctx, e);
        const auto* czd = graph_->zone(cur_z);
        const auto ex1 = graph_->exit_slice(cur_z);
        if (!czd || ex1.second == 0u) continue;

        const std::uint16_t d0 = (from_z < Z_) ? graph_->walk_time_ds(from_z, cur_z) : 0u;
        if (from_z < Z_ && d0 == kWalkUnreachable) continue;

        float w1_buf[32]{};
        const std::size_t deg1 = (ex1.second < 32u) ? ex1.second : 32u;
        float sum1 = 0.0f;
        for (std::size_t i = 0u; i < deg1; ++i) {
            if (ex1.first[i].link_kind != botnav::btz::kLinkWalk) continue;
            const std::uint8_t v = ex1.first[i].to_zone;
            if (v >= Z_ || v == cur_z) continue;
            if (from_z < Z_) {
                if (v == from_z) continue;
                const std::uint16_t dv = graph_->walk_time_ds(from_z, v);
                if (dv == kWalkUnreachable || dv <= d0) continue;
            }
            const std::size_t ei = static_cast<std::size_t>(czd->exit_start) + i;
            const float w = (base_w && ei < E_) ? std::max(0.05f, base_w[ei]) : 1.0f;
            w1_buf[i] = w;
            sum1 += w;
        }
        if (sum1 <= 1e-6f) continue;

        for (std::size_t i = 0u; i < deg1; ++i) {
            if (w1_buf[i] <= 0.0f) continue;
            const std::uint8_t v = ex1.first[i].to_zone;
            const std::uint16_t ds1 = ex1.first[i].travel_ds;
            const float p1 = w1_buf[i] / sum1;

            if (v == target_zone) {
                if (ds1 <= max_ds) {
                    const float mass_w = detail::clampf(pe[cur_z] + 0.5f * pe[v], 0.0f, 1.0f);
                    total += rec * mass_w * p1;
                }
                continue;
            }
            if (hops < 2 || ds1 >= max_ds) continue;

            const auto* vzd = graph_->zone(v);
            const auto ex2 = graph_->exit_slice(v);
            if (!vzd || ex2.second == 0u) continue;
            const std::uint16_t d1 = (from_z < Z_) ? graph_->walk_time_ds(from_z, v) : ds1;
            if (from_z < Z_ && d1 == kWalkUnreachable) continue;

            float w2_buf[32]{};
            const std::size_t deg2 = (ex2.second < 32u) ? ex2.second : 32u;
            float sum2 = 0.0f;
            for (std::size_t j = 0u; j < deg2; ++j) {
                if (ex2.first[j].link_kind != botnav::btz::kLinkWalk) continue;
                const std::uint8_t u = ex2.first[j].to_zone;
                if (u >= Z_ || u == cur_z || u == v) continue;
                if (from_z < Z_) {
                    if (u == from_z) continue;
                    const std::uint16_t du = graph_->walk_time_ds(from_z, u);
                    if (du == kWalkUnreachable || du <= d1) continue;
                }
                const std::size_t ej = static_cast<std::size_t>(vzd->exit_start) + j;
                const float w = (base_w && ej < E_) ? std::max(0.05f, base_w[ej]) : 1.0f;
                w2_buf[j] = w;
                sum2 += w;
            }
            if (sum2 <= 1e-6f) continue;

            for (std::size_t j = 0u; j < deg2; ++j) {
                if (w2_buf[j] <= 0.0f) continue;
                if (ex2.first[j].to_zone != target_zone) continue;
                const std::uint32_t ds_tot =
                    static_cast<std::uint32_t>(ds1) + static_cast<std::uint32_t>(ex2.first[j].travel_ds);
                if (ds_tot <= static_cast<std::uint32_t>(max_ds)) {
                    const float p2 = w2_buf[j] / sum2;
                    const float mass_w = detail::clampf(pe[cur_z] + pe[v], 0.0f, 1.0f);
                    total += rec * mass_w * p1 * p2 * kForesightHop2Damp;
                }
            }
        }
    }
    return total;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
void BeliefEngine::apply_exit_flow(int ctx, float* pe, std::uint8_t origin_zone, float dt_ratio) noexcept {
    std::fill(scratch_next_.begin(), scratch_next_.end(), 0.0f);
    const std::size_t E = graph_->exit_count();
    const float* base_w = &exit_base_w_[static_cast<std::size_t>(ctx) * E];
    const float* stay_p = &static_stay_[static_cast<std::size_t>(ctx) * Z_];
    const float* exit_p = &static_exit_p_[static_cast<std::size_t>(ctx) * E];

#ifdef BELIEF_MUTANT_MOTION_STRONG_PUSH
    const float back_f = kBacktrackDamp;
    const float forward_f = kForwardBoost;
#else
    const float back_f = motion_on_ ? kMotionBack : kBacktrackDamp;
    const float forward_f = motion_on_ ? kMotionForward : kForwardBoost;
#endif
    const bool fast_static = (origin_zone == kNoZone) && (std::fabs(dt_ratio - 1.0f) < 1e-3f);
    const float max_leave = detail::clampf(kMaxLeaveFrac * dt_ratio, 0.05f, 0.85f);

    for (std::uint32_t u = 0; u < Z_; ++u) {
        const float mass = pe[u];
        if (mass < 1e-6f) continue;

        const auto* zd = graph_->zone(static_cast<std::uint8_t>(u));
        const auto ex_slice = graph_->exit_slice(static_cast<std::uint8_t>(u));
        if (ex_slice.second == 0u) {
            scratch_next_[u] += mass;
            continue;
        }

        if (fast_static) {
            scratch_next_[u] += mass * stay_p[u];
            for (std::size_t i = 0; i < ex_slice.second; ++i) {
                const std::size_t ei = static_cast<std::size_t>(zd->exit_start) + i;
                const float ep = exit_p[ei];
                if (ep > 0.0f) {
                    scratch_next_[ex_slice.first[i].to_zone] += mass * ep;
                }
            }
            continue;
        }

        // Modulate exits with anti-backtracking away from origin_zone and dt_ratio
        const std::uint16_t d_orig_u =
            (origin_zone < Z_) ? graph_->walk_time_ds(origin_zone, static_cast<std::uint8_t>(u))
                               : kWalkUnreachable;

        float ew_buf[32];
        const std::size_t deg = ex_slice.second;
        float sum_w = 0.0f;
        for (std::size_t i = 0; i < deg; ++i) {
            const std::size_t ei = static_cast<std::size_t>(zd->exit_start) + i;
            float w = base_w[ei] * dt_ratio;
            if (w > 0.0f && d_orig_u != kWalkUnreachable) {
                const std::uint16_t d_orig_v = graph_->walk_time_ds(origin_zone, ex_slice.first[i].to_zone);
                if (d_orig_v != kWalkUnreachable) {
                    if (d_orig_v < d_orig_u) w *= back_f;
                    else if (d_orig_v > d_orig_u) w *= forward_f;
                }
            }
            if (i < 32u) ew_buf[i] = w;
            sum_w += w;
        }

        if (sum_w <= 1e-9f) {
            scratch_next_[u] += mass;
            continue;
        }
        const float leave = std::min(max_leave, leave_frac(sum_w, dt_ratio));
        const float scale = (mass * leave) / sum_w;
        scratch_next_[u] += mass * (1.0f - leave);
        for (std::size_t i = 0; i < deg; ++i) {
            float w = 0.0f;
            if (i < 32u) {
                w = ew_buf[i];
            } else {
                const std::size_t ei = static_cast<std::size_t>(zd->exit_start) + i;
                w = base_w[ei] * dt_ratio;
                if (w > 0.0f && d_orig_u != kWalkUnreachable) {
                    const std::uint16_t d_orig_v = graph_->walk_time_ds(origin_zone, ex_slice.first[i].to_zone);
                    if (d_orig_v != kWalkUnreachable) {
                        if (d_orig_v < d_orig_u) w *= back_f;
                        else if (d_orig_v > d_orig_u) w *= forward_f;
                    }
                }
            }
            if (w > 0.0f) {
                scratch_next_[ex_slice.first[i].to_zone] += w * scale;
            }
        }
    }

    // Copy back (exact probability conservation guaranteed; guard tiny FP drift)
    float sum = 0.0f;
    for (std::uint32_t z = 0; z < Z_; ++z) {
        pe[z] = scratch_next_[z];
        sum += pe[z];
    }
    if (sum > 1e-12f && std::fabs(sum - 1.0f) > 1e-5f) {
        const float inv = 1.0f / sum;
        for (std::uint32_t z = 0; z < Z_; ++z) pe[z] *= inv;
    }
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
bool BeliefEngine::build_context_keep_mask(int ctx, float dt_sec, std::int32_t now_ms,
                             SmokeBlockedFn smoke_cb, void* smoke_user) noexcept {
    std::fill(scratch_surv_.begin(), scratch_surv_.end(), 1.0f);
    bool any_obs = false;
    const float time_dwell = detail::clampf(dt_sec / 0.25f, 0.25f, 1.0f);
    bool has_active_smoke = false;
    if (!smoke_cb) {
        for (const auto& sm : smokes_) {
            if (sm.active) { has_active_smoke = true; break; }
        }
    }

    for (int o = 0; o < kMaxEnts; ++o) {
        const auto& obs = observers_[static_cast<std::size_t>(o)];
        if (!obs.alive || obs.flashed || obs.zone >= Z_) continue;
        if (context_for_ent(o) != ctx) continue;

        any_obs = true;
        const std::uint8_t A = obs.zone;
        const auto* za = graph_->zone(A);
        const Vec3f eye_a{za->center[0], za->center[1], za->center[2] + 55.0f};
        const float rad = obs.yaw_deg * kDegToRad;
        const float fwd_x = std::cos(rad);
        const float fwd_y = std::sin(rad);

        for (std::uint32_t B = 0; B < Z_; ++B) {
#ifdef BELIEF_MUTANT_SKIP_CLEAR_FRAC_CAP
            // Negative mutant: uses standing threat_vis instead of crouch-safe clear_frac!
            const float cf = graph_->threat_vis_frac(A, static_cast<std::uint8_t>(B));
#else
            const float cf = graph_->clear_frac(A, static_cast<std::uint8_t>(B));
#endif
            if (cf <= 0.0f) continue;

            float dwell = time_dwell;
            if (B != A) {
                if (obs.in_smoke && !obs.thermal_ok) continue;
                const auto* zb = graph_->zone(static_cast<std::uint8_t>(B));
                const float dx = zb->center[0] - za->center[0];
                const float dy = zb->center[1] - za->center[1];
                const float len2 = dx * dx + dy * dy;
                if (len2 > 1.0f) {
                    const float dot = (dx * fwd_x + dy * fwd_y) / std::sqrt(len2);
                    if (dot < obs.fov_cos) continue;
                    const float denom = std::max(0.05f, 1.0f - obs.fov_cos);
                    const float cone_center = detail::clampf((dot - obs.fov_cos) / denom, 0.0f, 1.0f);
                    dwell *= (0.75f + 0.25f * cone_center);
                }
                if (!obs.thermal_ok) {
                    if (smoke_cb) {
                        const Vec3f pt_b{zb->center[0], zb->center[1], zb->center[2] + 45.0f};
                        if (smoke_cb(eye_a, pt_b, obs.thermal_ok, now_ms, smoke_user)) continue;
                    } else if (has_active_smoke && smoke_blocks_zones(A, static_cast<std::uint8_t>(B), now_ms)) {
                        continue;
                    }
                }
            } else {
                if (obs.in_smoke && !obs.thermal_ok) {
                    // Standing inside smoke heavily degrades even self-zone clearing
                    dwell *= 0.25f;
                }
            }

#ifdef BELIEF_MUTANT_OVER_CLEAR_100PCT
            // Negative mutant: ignores partial clear_frac and wipes 100% of any observed zone!
            (void)dwell;
            const float c_obs = 1.0f;
#else
            const float c_obs = detail::clampf(cf * dwell, 0.0f, kMaxClearEff);
#endif
            scratch_surv_[B] *= (1.0f - c_obs);
        }
    }

    if (!any_obs) return false;
    bool any_clear = false;
    for (std::uint32_t B = 0; B < Z_; ++B) {
#ifdef BELIEF_MUTANT_OVER_CLEAR_100PCT
        const float c_eff = detail::clampf(1.0f - scratch_surv_[B], 0.0f, 1.0f);
#else
        const float c_eff = detail::clampf(1.0f - scratch_surv_[B], 0.0f, kMaxClearEff);
#endif
        scratch_keep_[B] = 1.0f - c_eff;
        if (c_eff > 1e-5f) any_clear = true;
    }
    return any_clear;
}

#endif  // !BOTNAV_USE_SPLIT_TU || BOTNAV_TU_BELIEF_IMPL

}  // namespace botnav::belief
