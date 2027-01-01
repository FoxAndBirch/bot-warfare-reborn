#pragma once
// botnav_hold_scan.hpp -- Pure engine-free C++20 unified "Hold Attention Beat" state machine.
// Shared 1:1 between MW3 (18-slot) and WaW (64-slot) via hal/game_traits.hpp.
// Zero Windows/game headers, zero heap allocations, pure LF, MSVC /W4 /WX clean.
//
// Replaces indefinite single-pixel statue fixation on arrived holds (p2_vantage,
// p3_tactical_hold, stationary p1_audio_whiz > 2.5 s) with ONE unified attention cycle
// (zero timer collisions, per-bot seeded RNG):
//   kPrimaryDwell -> pick ONE next beat:
//     - kOpeningMicroShift       (+-2..6 deg clear shift inside opening; stays scoped on tight sniper posts)
//     - kSecondaryLane           (distinct clear watched lane >25 deg off primary)
//     - kUnscopedFlankCheck      (uncovered clear flank >=65 deg off primary when area_factor >= 0.30)
//     - kUnscopedPeripheralBreath(brief peripheral unscope after >=2 scoped beats; never on tight sniper posts)
//   -> return to kPrimaryDwell.
//
// Safety invariants:
//   - Instant 0 ms reset on enemy sight, damage, fresh close audio, hold_glance_active, or move order.
//   - Completely suppressed whenever off_suppress_look == true (OffAngleHold Ready timing preserved).
//   - Prone holds clamp ALL yaw offsets strictly to +-48 deg around latched_body_yaw_deg
//     (inside kHoldGlanceProneClampDeg = 50 deg) and never overwrite underlying_hold_pt.
//   - p5b_obj_sector remains owned by step_obj_sector_scan(); only applies gentle opening micro-shift
//     when locked to a single entrance > 4.0 s.
//   - Emits want_smooth_sweep on beat transitions (4-12 deg shifts) so BodyPlanner bypasses Tier-4's
//     14 deg deadband cleanly with a gentle smooth sweep.

#include "hal/game_traits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace bothold {

constexpr std::size_t  kMaxBots                     = static_cast<std::size_t>(botnav::hal::GameTraits::kMaxClients);
constexpr std::size_t  kMaxWatchedLanes             = 6u;
constexpr std::size_t  kMaxFlankPortals             = 6u;

constexpr float        kPi                          = 3.14159265358979323846f;
constexpr float        kDegToRad                    = kPi / 180.0f;
constexpr float        kRadToDeg                    = 180.0f / kPi;

constexpr float        kDistinctLaneMinSepDeg       = 25.0f;
constexpr float        kPrimaryExposedConeDeg       = 45.0f;
constexpr float        kFlankPortalMinOffDeg        = 60.0f;
constexpr float        kFlankCheckMinOffDeg         = 65.0f;
constexpr float        kProneMaxYawOffsetDeg        = 48.0f;  // Strictly inside kHoldGlanceProneClampDeg (50 deg)
constexpr float        kMinProjDistU                = 260.0f;
constexpr float        kHoldPitchMinDeg             = -15.0f; // CoD convention: negative = up
constexpr float        kHoldPitchMaxDeg             = 22.0f;  // CoD convention: positive = down

constexpr float        kFlankAreaFactorMin          = 0.30f;
constexpr float        kSniperTightAreaMax          = 0.35f;
constexpr float        kSniperWideAreaMin           = 0.65f;

// Dwell & beat durations (ms)
constexpr std::int32_t kRifleDwellTightMinMs        = 2400;
constexpr std::int32_t kRifleDwellTightMaxMs        = 3600;
constexpr std::int32_t kRifleDwellWideMinMs         = 2000;
constexpr std::int32_t kRifleDwellWideMaxMs         = 3200;

constexpr std::int32_t kSniperDwellTightMinMs       = 3600;
constexpr std::int32_t kSniperDwellTightMaxMs       = 4700;
constexpr std::int32_t kSniperDwellWideMinMs        = 2600;
constexpr std::int32_t kSniperDwellWideMaxMs        = 4000;

constexpr std::int32_t kMicroShiftMinMs             = 900;
constexpr std::int32_t kMicroShiftMaxMs             = 1500;
constexpr std::int32_t kSecondaryLaneMinMs          = 1500;
constexpr std::int32_t kSecondaryLaneMaxMs          = 2500;
constexpr std::int32_t kFlankCheckMinMs             = 650;
constexpr std::int32_t kFlankCheckMaxMs             = 1150;
constexpr std::int32_t kPeripheralBreathMinMs       = 700;
constexpr std::int32_t kPeripheralBreathMaxMs       = 1100;

constexpr std::int32_t kStationaryAudioHoldAfterMs  = 2500;
constexpr std::int32_t kObjSectorSingleLockAfterMs  = 4000;
constexpr std::int32_t kSmoothSweepPulseMs          = 200;

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct WatchedLane {
    Vec3f pos{};
    float weight = 0.0f;  // Belief heat / vis_frac weight
};

struct FlankPortal {
    Vec3f pos{};
    bool  covered_by_ally = false;
};

enum class Beat : std::uint8_t {
    kInactive                 = 0u,
    kPrimaryDwell             = 1u,
    kOpeningMicroShift        = 2u,
    kSecondaryLane            = 3u,
    kUnscopedFlankCheck       = 4u,
    kUnscopedPeripheralBreath = 5u,
};

inline bool is_finite3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float clampf(float v, float lo, float hi) noexcept {
    if (!(v >= lo)) return lo;
    if (v > hi) return hi;
    return v;
}

inline float wrap_deg(float deg) noexcept {
    float d = std::fmod(deg + 180.0f, 360.0f);
    if (d < 0.0f) d += 360.0f;
    return d - 180.0f;
}

inline float angle_diff_deg(float a_deg, float b_deg) noexcept {
    return std::fabs(wrap_deg(a_deg - b_deg));
}

inline float yaw_deg_to(const Vec3f& from, const Vec3f& to) noexcept {
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    if ((dx * dx + dy * dy) < 1e-4f) return 0.0f;
    return std::atan2(dy, dx) * kRadToDeg;
}

inline float flat_dist(const Vec3f& a, const Vec3f& b) noexcept {
    return std::hypot(b.x - a.x, b.y - a.y);
}

// CoD pitch convention: negative = up (+dz), positive = down (-dz).
inline float pitch_deg_to(const Vec3f& eye, const Vec3f& pt) noexcept {
    const float d2 = flat_dist(eye, pt);
    if (d2 < 1e-3f) return 0.0f;
    return -std::atan2(pt.z - eye.z, d2) * kRadToDeg;
}

// Project candidate hold look point out to >= kMinProjDistU horizontally and clamp pitch
// strictly inside [kHoldPitchMinDeg, kHoldPitchMaxDeg] (-15..+22 deg) from eye.
inline Vec3f sanitize_hold_target(const Vec3f& eye, const Vec3f& pt, bool flatten_to_eye = false) noexcept {
    const float d2 = flat_dist(eye, pt);
    const float yaw = yaw_deg_to(eye, pt);
    const float pitch = flatten_to_eye
        ? 0.0f
        : clampf(pitch_deg_to(eye, pt), kHoldPitchMinDeg, kHoldPitchMaxDeg);
    const float hd = (d2 >= kMinProjDistU) ? d2 : kMinProjDistU;
    const float yr = yaw * kDegToRad;
    return Vec3f{
        eye.x + std::cos(yr) * hd,
        eye.y + std::sin(yr) * hd,
        eye.z - std::tan(pitch * kDegToRad) * hd
    };
}

// Camper(1), Sniper(2), Marksman(17), or equipped sniper weapon.
inline bool is_sniper_or_camper(std::uint8_t archetype_id, bool is_sniper_weapon) noexcept {
    if (is_sniper_weapon) return true;
    return archetype_id == 1u || archetype_id == 2u || archetype_id == 17u;
}

inline Vec3f project_from_eye(const Vec3f& eye, float yaw_deg, float pitch_deg, float dist_u) noexcept {
    const float d = (dist_u >= kMinProjDistU) ? dist_u : kMinProjDistU;
    const float yr = yaw_deg * kDegToRad;
    const float pr = pitch_deg * kDegToRad;
    const float cp = std::cos(pr);
    return Vec3f{
        eye.x + std::cos(yr) * cp * d,
        eye.y + std::sin(yr) * cp * d,
        eye.z - std::sin(pr) * d  // CoD convention: negative pitch = up, positive pitch = down
    };
}

inline Vec3f clamp_point_yaw_around(const Vec3f& eye, const Vec3f& pt,
                                    float center_yaw_deg, float max_off_deg) noexcept {
    const float d2 = flat_dist(eye, pt);
    if (d2 < 1.0f) return pt;
    const float cur_yaw = yaw_deg_to(eye, pt);
    const float delta = wrap_deg(cur_yaw - center_yaw_deg);
    if (std::fabs(delta) <= max_off_deg) return pt;
    const float clamped_yaw = center_yaw_deg + clampf(delta, -max_off_deg, max_off_deg);
    const float yr = clamped_yaw * kDegToRad;
    return Vec3f{eye.x + std::cos(yr) * d2, eye.y + std::sin(yr) * d2, pt.z};
}

struct HoldScanIn {
    bool         enabled = true;
    bool         alive = true;
    bool         arrived_holding = false;         // p2_vantage, p3_tactical_hold, or stationary p1_audio_whiz
    std::int32_t now_ms = 0;
    std::int32_t hold_elapsed_ms = 0;             // time spent stationary at current hold
    bool         stationary_audio_hold = false;   // true for p1_audio_whiz stationary holds (>2.5 s gate)

    // Instant 0 ms interrupt & suppression flags
    bool         has_visible_enemy = false;
    bool         urgent_damage_or_audio = false;  // #3 damage or #4 fresh close gunfire/footstep/whiz
    bool         off_suppress_look = false;       // OffAngleHold active: suppress scan to preserve Ready timing
    bool         hold_glance_active = false;      // GazeArbiter::hold_glance_active owns glance
    bool         move_order_active = false;       // bot leaving hold

    // p5b_obj_sector ownership guard (step_obj_sector_scan remains authoritative)
    bool         obj_sector_active = false;
    std::int32_t obj_sector_single_lock_ms = 0;

    // Bot posture, archetype, skill & seed
    Vec3f        eye{};
    Vec3f        primary_look_pt{};               // far-projected primary lane look point
    Vec3f        underlying_hold_pt{};            // unextended tactical watch pt (for AmbushProne)
    bool         has_underlying_hold_pt = false;
    bool         prone_holding = false;
    float        latched_body_yaw_deg = 0.0f;
    std::uint8_t archetype_id = 13u;              // Rifleman default
    bool         is_sniper_weapon = false;
    int          game_sense_0_100 = 50;
    std::uint32_t seed_salt = 0u;

    // Spot geometry & coverage complexity inputs
    std::uint8_t exposed_mask_8 = 0u;             // .btc1 8-sector exposure (bit k = 45*k deg CCW from +X)
    bool         ally_covering_flanks = false;
    std::array<WatchedLane, kMaxWatchedLanes> watched_lanes{};
    std::size_t  watched_lane_count = 0u;
    std::array<FlankPortal, kMaxFlankPortals> flank_portals{};
    std::size_t  flank_portal_count = 0u;
};

struct HoldScanOut {
    bool  active = false;
    Beat  beat = Beat::kInactive;
    float area_factor = 0.0f;
    Vec3f look_pt{};
    Vec3f underlying_hold_pt{};  // Preserved untouched for AmbushProne sight-ray checks
    bool  want_pre_ads = true;
    bool  want_smooth_sweep = false;
};

struct Counters {
    std::uint64_t ticks_active = 0u;
    std::uint64_t micro_shifts = 0u;
    std::uint64_t secondary_lanes = 0u;
    std::uint64_t flank_checks = 0u;
    std::uint64_t peripheral_breaths = 0u;
    std::uint64_t interrupts = 0u;
    std::uint64_t wall_rejects = 0u;
};

// Coverage-complexity score in [0.0, 1.0] from distinct watched lanes (>25 deg apart),
// open flank exposure (exposed_mask_8 outside primary +-45 deg cone or flank portals outside +-60 deg),
// and uncovered flank bonus.
inline float compute_area_factor(const HoldScanIn& in) noexcept {
    const float primary_yaw = yaw_deg_to(in.eye, in.primary_look_pt);

    // 1) Count distinct watched lanes > 25 deg apart from primary and from each other.
    std::array<float, kMaxWatchedLanes + 1u> lane_yaws{};
    std::size_t distinct_count = 1u;
    lane_yaws[0] = primary_yaw;
    const std::size_t n_lanes = (std::min)(in.watched_lane_count, kMaxWatchedLanes);
    for (std::size_t i = 0u; i < n_lanes; ++i) {
        if (!is_finite3(in.watched_lanes[i].pos)) continue;
        if (flat_dist(in.eye, in.watched_lanes[i].pos) < 16.0f) continue;
        const float y = yaw_deg_to(in.eye, in.watched_lanes[i].pos);
        bool distinct = true;
        for (std::size_t k = 0u; k < distinct_count; ++k) {
            if (angle_diff_deg(y, lane_yaws[k]) <= kDistinctLaneMinSepDeg) {
                distinct = false;
                break;
            }
        }
        if (distinct && distinct_count < lane_yaws.size()) {
            lane_yaws[distinct_count++] = y;
        }
    }
    const int extra_lanes = static_cast<int>(distinct_count) - 1;

    // 2) Count exposed sectors outside primary +-45 deg cone.
    int flank_exposed_bits = 0;
    for (int bit = 0; bit < 8; ++bit) {
        if (((in.exposed_mask_8 >> bit) & 1u) == 0u) continue;
        const float sector_yaw = static_cast<float>(bit * 45);
        if (angle_diff_deg(sector_yaw, primary_yaw) > kPrimaryExposedConeDeg + 1.0f) {
            ++flank_exposed_bits;
        }
    }

    // 3) Count open flank portals outside +-60 deg and uncovered flank portals.
    int open_flank_portals = 0;
    int uncovered_flank_portals = 0;
    const std::size_t n_portals = (std::min)(in.flank_portal_count, kMaxFlankPortals);
    for (std::size_t i = 0u; i < n_portals; ++i) {
        if (!is_finite3(in.flank_portals[i].pos)) continue;
        if (flat_dist(in.eye, in.flank_portals[i].pos) < 16.0f) continue;
        const float y = yaw_deg_to(in.eye, in.flank_portals[i].pos);
        if (angle_diff_deg(y, primary_yaw) >= kFlankPortalMinOffDeg) {
            ++open_flank_portals;
            if (!in.flank_portals[i].covered_by_ally) {
                ++uncovered_flank_portals;
            }
        }
    }

    const float lane_term = clampf(static_cast<float>(extra_lanes) * 0.25f, 0.0f, 0.45f);
    const float exposed_term = clampf(
        (std::max)(static_cast<float>(flank_exposed_bits) * 0.14f,
                   static_cast<float>(open_flank_portals) * 0.18f),
        0.0f, 0.45f);
    const bool has_uncovered_flank =
        (uncovered_flank_portals > 0) || (flank_exposed_bits > 0 && !in.ally_covering_flanks);
    const float uncovered_bonus = has_uncovered_flank ? 0.15f : 0.0f;

    return clampf(0.10f + lane_term + exposed_term + uncovered_bonus, 0.0f, 1.0f);
}

class Table {
public:
    void clear(int bot) noexcept {
        if (!valid(bot)) return;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        const std::uint32_t rng = s.rng;
        s = Slot{};
        s.rng = rng;
    }

    void clear_all() noexcept {
        for (std::size_t i = 0u; i < kMaxBots; ++i) {
            slots_[i] = Slot{};
        }
    }

    template <class ClearWallFn>
    HoldScanOut step(int bot, const HoldScanIn& in, ClearWallFn&& clear_of_wall, Counters& c) noexcept {
        HoldScanOut out{};
        out.underlying_hold_pt = in.has_underlying_hold_pt ? in.underlying_hold_pt : in.primary_look_pt;
        if (!valid(bot)) return out;
        Slot& s = slots_[static_cast<std::size_t>(bot)];

        // Clock wrap / new map safety
        if (in.now_ms < s.last_ms) {
            clear(bot);
        }
        s.last_ms = in.now_ms;

        // Seed per-bot deterministic RNG lazily (never synchronized across bots)
        if (s.rng == 0u) {
#ifdef HOLDSCAN_MUTANT_SYNCED_RNG
            s.rng = 0x12345678u;
#else
            std::uint32_t seed = (static_cast<std::uint32_t>(bot) + 1u) * 0x9E3779B9u ^ (in.seed_salt * 0x85EBCA6Bu);
            if (seed == 0u) seed = 0xA5A5A5A5u;
            s.rng = seed;
#endif
        }

        // Instant 0 ms interrupt / suppression gate
        bool blocked = !in.enabled || !in.alive || !in.arrived_holding || !is_finite3(in.eye) || !is_finite3(in.primary_look_pt);
#ifndef HOLDSCAN_MUTANT_NO_COMBAT_INTERRUPT
        blocked = blocked || in.has_visible_enemy || in.urgent_damage_or_audio || in.move_order_active;
#endif
#ifndef HOLDSCAN_MUTANT_IGNORES_OFF_SUPPRESS
        blocked = blocked || in.off_suppress_look;
#endif
#ifndef HOLDSCAN_MUTANT_IGNORES_HOLD_GLANCE
        blocked = blocked || in.hold_glance_active;
#endif
        if (in.stationary_audio_hold && in.hold_elapsed_ms < kStationaryAudioHoldAfterMs) {
            blocked = true;
        }
        if (in.obj_sector_active && in.obj_sector_single_lock_ms < kObjSectorSingleLockAfterMs) {
            blocked = true;
        }

        if (blocked) {
            if (s.beat != Beat::kInactive) {
                ++c.interrupts;
                reset_hold(s);
            }
            return out;
        }

        const float area_factor = compute_area_factor(in);
        const bool sniper_like = is_sniper_or_camper(in.archetype_id, in.is_sniper_weapon);
        const float primary_yaw = yaw_deg_to(in.eye, in.primary_look_pt);
        const float primary_dist = (std::max)(kMinProjDistU, flat_dist(in.eye, in.primary_look_pt));

        // Reset cycle if the primary hold anchor shifted substantially (>35 deg or >96 u eye move)
        if (s.beat != Beat::kInactive) {
            if (flat_dist(s.anchor_eye, in.eye) > 96.0f || angle_diff_deg(s.anchor_primary_yaw, primary_yaw) > 35.0f) {
                reset_hold(s);
            }
        }

        // Start a fresh primary dwell if inactive
        if (s.beat == Beat::kInactive) {
            s.anchor_eye = in.eye;
            s.anchor_primary_yaw = primary_yaw;
            s.consecutive_scoped = 0;
            s.secondary_cursor = 0u;
            s.micro_sign = ((next_u32(s) & 1u) == 0u) ? 1.0f : -1.0f;
            enter_primary_dwell(s, in.now_ms, sniper_like, area_factor);
        }

        // Advance single unified state machine when current beat completes
        if (in.now_ms >= s.beat_until_ms) {
#ifdef HOLDSCAN_MUTANT_FROZEN_STATUE
            (void)clear_of_wall;
            (void)primary_dist;
            s.beat_until_ms = in.now_ms + 60000;
#else
            if (s.beat == Beat::kPrimaryDwell) {
                pick_next_beat(s, in, clear_of_wall, sniper_like, area_factor, primary_yaw, primary_dist, c);
            } else {
                enter_primary_dwell(s, in.now_ms, sniper_like, area_factor);
                s.smooth_sweep_until_ms = in.now_ms + kSmoothSweepPulseMs;
            }
#endif
        }

        // Compute current beat output point & ADS preference
        Vec3f pt = in.primary_look_pt;
        bool want_ads = true;

        switch (s.beat) {
            case Beat::kPrimaryDwell: {
                pt = in.primary_look_pt;
                want_ads = true;
                break;
            }
            case Beat::kOpeningMicroShift: {
                pt = s.beat_look_pt;
#ifdef HOLDSCAN_MUTANT_SNIPER_TIGHT_UNSCOPES
                want_ads = !(sniper_like && area_factor < kSniperTightAreaMax);
#else
                want_ads = true;  // Tight sniper/camper stays scoped ADS inside the opening
#endif
                break;
            }
            case Beat::kSecondaryLane: {
                pt = s.beat_look_pt;
                want_ads = s.beat_want_ads;
                break;
            }
            case Beat::kUnscopedFlankCheck: {
                pt = s.beat_look_pt;
                want_ads = false;
                break;
            }
            case Beat::kUnscopedPeripheralBreath: {
                pt = s.beat_look_pt;
                want_ads = false;
                break;
            }
            case Beat::kInactive:
            default:
                break;
        }

        // Prone yaw safety clamp: strictly inside +-48 deg around latched_body_yaw_deg
#ifndef HOLDSCAN_MUTANT_PRONE_EXCEEDS_CLAMP
        if (in.prone_holding) {
            pt = clamp_point_yaw_around(in.eye, pt, in.latched_body_yaw_deg, kProneMaxYawOffsetDeg);
        }
#endif

        ++c.ticks_active;
        out.active = true;
        out.beat = s.beat;
        out.area_factor = area_factor;
        out.look_pt = pt;
        out.underlying_hold_pt = in.has_underlying_hold_pt ? in.underlying_hold_pt : in.primary_look_pt;
        out.want_pre_ads = want_ads;
#ifdef HOLDSCAN_MUTANT_NO_SMOOTH_SWEEP
        out.want_smooth_sweep = false;
#else
        out.want_smooth_sweep = (in.now_ms < s.smooth_sweep_until_ms);
#endif
        return out;
    }

private:
    struct Slot {
        Beat          beat = Beat::kInactive;
        std::int32_t  last_ms = -2147483647;
        std::int32_t  beat_until_ms = 0;
        std::int32_t  smooth_sweep_until_ms = -2147483647;
        Vec3f         anchor_eye{};
        float         anchor_primary_yaw = 0.0f;
        Vec3f         beat_look_pt{};
        bool          beat_want_ads = true;
        int           consecutive_scoped = 0;
        std::size_t   secondary_cursor = 0u;
        float         micro_sign = 1.0f;
        std::uint32_t rng = 0u;
    };

    static bool valid(int bot) noexcept {
        return bot >= 0 && static_cast<std::size_t>(bot) < kMaxBots;
    }

    static void reset_hold(Slot& s) noexcept {
        s.beat = Beat::kInactive;
        s.beat_until_ms = 0;
        s.smooth_sweep_until_ms = -2147483647;
        s.consecutive_scoped = 0;
        s.secondary_cursor = 0u;
    }

    static std::uint32_t next_u32(Slot& s) noexcept {
#ifdef HOLDSCAN_MUTANT_SYNCED_RNG
        (void)s;
        return 0x55555555u;
#else
        std::uint32_t x = s.rng;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        s.rng = x;
        return x;
#endif
    }

    static std::int32_t roll_range(Slot& s, std::int32_t lo, std::int32_t hi) noexcept {
        if (hi <= lo) return lo;
        const std::uint32_t span = static_cast<std::uint32_t>(hi - lo + 1);
        return lo + static_cast<std::int32_t>(next_u32(s) % span);
    }

    static float roll_float(Slot& s, float lo, float hi) noexcept {
        if (hi <= lo) return lo;
        const float u = static_cast<float>(next_u32(s) & 0xFFFFu) * (1.0f / 65535.0f);
        return lo + (hi - lo) * u;
    }

    static std::int32_t roll_dwell_ms(Slot& s, bool sniper_like, float area_factor) noexcept {
        if (sniper_like) {
#ifdef HOLDSCAN_MUTANT_SNIPER_IGNORES_WIDE_AREA
            const float t = 0.0f;
            (void)area_factor;
#else
            const float t = clampf((area_factor - kSniperTightAreaMax) /
                                   (kSniperWideAreaMin - kSniperTightAreaMax), 0.0f, 1.0f);
#endif
            const std::int32_t lo = static_cast<std::int32_t>(
                std::lround(static_cast<float>(kSniperDwellTightMinMs) +
                            static_cast<float>(kSniperDwellWideMinMs - kSniperDwellTightMinMs) * t));
            const std::int32_t hi = static_cast<std::int32_t>(
                std::lround(static_cast<float>(kSniperDwellTightMaxMs) +
                            static_cast<float>(kSniperDwellWideMaxMs - kSniperDwellTightMaxMs) * t));
            return roll_range(s, lo, hi);
        }
        const float t = clampf(area_factor, 0.0f, 1.0f);
        const std::int32_t lo = static_cast<std::int32_t>(
            std::lround(static_cast<float>(kRifleDwellTightMinMs) +
                        static_cast<float>(kRifleDwellWideMinMs - kRifleDwellTightMinMs) * t));
        const std::int32_t hi = static_cast<std::int32_t>(
            std::lround(static_cast<float>(kRifleDwellTightMaxMs) +
                        static_cast<float>(kRifleDwellWideMaxMs - kRifleDwellTightMaxMs) * t));
        return roll_range(s, lo, hi);
    }

    static void enter_primary_dwell(Slot& s, std::int32_t now_ms, bool sniper_like, float area_factor) noexcept {
        s.beat = Beat::kPrimaryDwell;
        s.beat_until_ms = now_ms + roll_dwell_ms(s, sniper_like, area_factor);
        s.beat_want_ads = true;
    }

    template <class ClearWallFn>
    static bool check_clear(ClearWallFn&& clear_of_wall, const Vec3f& eye, const Vec3f& pt, Counters& c) noexcept {
#ifdef HOLDSCAN_MUTANT_WALL_BLIND_SWING
        (void)clear_of_wall;
        (void)eye;
        (void)pt;
        (void)c;
        return true;
#else
        if (clear_of_wall(eye, pt)) return true;
        ++c.wall_rejects;
        return false;
#endif
    }

    template <class ClearWallFn>
    static bool find_secondary_lane(Slot& s, const HoldScanIn& in, ClearWallFn&& clear_of_wall,
                                    float primary_yaw, Vec3f* out_pt, float* out_angle_deg, Counters& c) noexcept {
        const std::size_t n = (std::min)(in.watched_lane_count, kMaxWatchedLanes);
        std::array<std::size_t, kMaxWatchedLanes> cands{};
        std::size_t cand_count = 0u;
        for (std::size_t i = 0u; i < n; ++i) {
            const Vec3f& p = in.watched_lanes[i].pos;
            if (!is_finite3(p) || flat_dist(in.eye, p) < 24.0f) continue;
            const float y = yaw_deg_to(in.eye, p);
            if (angle_diff_deg(y, primary_yaw) <= kDistinctLaneMinSepDeg) continue;
            if (in.prone_holding && angle_diff_deg(y, in.latched_body_yaw_deg) > kProneMaxYawOffsetDeg) continue;
            cands[cand_count++] = i;
        }
        if (cand_count == 0u) return false;

        // Sort candidates by descending weight (small fixed array <= 6)
        for (std::size_t i = 0u; i < cand_count; ++i) {
            for (std::size_t j = i + 1u; j < cand_count; ++j) {
                if (in.watched_lanes[cands[j]].weight > in.watched_lanes[cands[i]].weight) {
                    const std::size_t tmp = cands[i];
                    cands[i] = cands[j];
                    cands[j] = tmp;
                }
            }
        }

        // Cycle starting from secondary_cursor so multi-lane posts visit lanes naturally
        for (std::size_t k = 0u; k < cand_count; ++k) {
            const std::size_t idx = cands[(s.secondary_cursor + k) % cand_count];
            const Vec3f& raw_p = in.watched_lanes[idx].pos;
#ifdef HOLDSCAN_MUTANT_UNCLAMPED_SEC_FLANK
            const Vec3f p = raw_p;
#else
            const Vec3f p = sanitize_hold_target(in.eye, raw_p, false);
#endif
            if (!check_clear(clear_of_wall, in.eye, p, c)) continue;
            s.secondary_cursor = (s.secondary_cursor + k + 1u) % cand_count;
            *out_pt = p;
            *out_angle_deg = angle_diff_deg(yaw_deg_to(in.eye, p), primary_yaw);
            return true;
        }
        return false;
    }

    template <class ClearWallFn>
    static bool find_flank_target(Slot& s, const HoldScanIn& in, ClearWallFn&& clear_of_wall,
                                  float primary_yaw, Vec3f* out_pt, Counters& c) noexcept {
        // 1) Prefer uncovered open flank portals >= 65 deg off primary
        const std::size_t n = (std::min)(in.flank_portal_count, kMaxFlankPortals);
        for (int pass = 0; pass < 2; ++pass) {
            for (std::size_t i = 0u; i < n; ++i) {
                const auto& fp = in.flank_portals[i];
                if (pass == 0 && fp.covered_by_ally) continue;
                if (!is_finite3(fp.pos) || flat_dist(in.eye, fp.pos) < 24.0f) continue;
                const float y = yaw_deg_to(in.eye, fp.pos);
                if (angle_diff_deg(y, primary_yaw) < kFlankCheckMinOffDeg) continue;
                if (in.prone_holding && angle_diff_deg(y, in.latched_body_yaw_deg) > kProneMaxYawOffsetDeg) continue;
#ifdef HOLDSCAN_MUTANT_UNCLAMPED_SEC_FLANK
                const Vec3f eye_lvl{fp.pos.x, fp.pos.y, in.eye.z};
#else
                const Vec3f eye_lvl = sanitize_hold_target(in.eye, fp.pos, true);
#endif
                if (!check_clear(clear_of_wall, in.eye, eye_lvl, c)) continue;
                *out_pt = eye_lvl;
                return true;
            }
        }

        // 2) Fallback: clear exposed sector from exposed_mask_8 >= 65 deg off primary
        const std::size_t start_bit = static_cast<std::size_t>(next_u32(s) & 7u);
        for (std::size_t k = 0u; k < 8u; ++k) {
            const int bit = static_cast<int>((start_bit + k) & 7u);
            if (((in.exposed_mask_8 >> bit) & 1u) == 0u) continue;
            const float sector_yaw = static_cast<float>(bit * 45);
            if (angle_diff_deg(sector_yaw, primary_yaw) < kFlankCheckMinOffDeg) continue;
            if (in.prone_holding && angle_diff_deg(sector_yaw, in.latched_body_yaw_deg) > kProneMaxYawOffsetDeg) continue;
            const Vec3f cand = project_from_eye(in.eye, sector_yaw, 0.0f, kMinProjDistU);
            if (!check_clear(clear_of_wall, in.eye, cand, c)) continue;
            *out_pt = cand;
            return true;
        }
        return false;
    }

    template <class ClearWallFn>
    static void enter_micro_shift(Slot& s, const HoldScanIn& in, ClearWallFn&& clear_of_wall,
                                  bool tight_sniper, float primary_yaw, float primary_pitch,
                                  float primary_dist, Counters& c) noexcept {
        const float min_deg = tight_sniper ? 2.2f : 3.2f;
        const float max_deg = tight_sniper ? 3.8f : 6.0f;
        const float yaw_mag = roll_float(s, min_deg, max_deg);
        const float pitch_off = roll_float(s, -0.9f, 0.9f);
        const float sign = s.micro_sign;
        s.micro_sign = -s.micro_sign;

        // Try chosen sign, opposite sign, then half-angle so we never aim into a window jamb
        const float tries[4] = {sign * yaw_mag, -sign * yaw_mag, sign * (yaw_mag * 0.5f), -sign * (yaw_mag * 0.5f)};
#ifdef HOLDSCAN_MUTANT_ELEVATED_SNAPS_ZERO_PITCH
        (void)primary_pitch;
        const float target_pitch = pitch_off;
#else
        const float target_pitch = clampf(primary_pitch + pitch_off, kHoldPitchMinDeg, kHoldPitchMaxDeg);
#endif
        Vec3f chosen = in.primary_look_pt;
        for (int i = 0; i < 4; ++i) {
            const Vec3f cand = project_from_eye(in.eye, primary_yaw + tries[i], target_pitch, primary_dist);
            if (check_clear(clear_of_wall, in.eye, cand, c)) {
                chosen = cand;
                break;
            }
        }
        s.beat = Beat::kOpeningMicroShift;
        s.beat_look_pt = chosen;
        s.beat_want_ads = true;
        s.beat_until_ms = in.now_ms + roll_range(s, kMicroShiftMinMs, kMicroShiftMaxMs);
        s.smooth_sweep_until_ms = in.now_ms + kSmoothSweepPulseMs;
        ++s.consecutive_scoped;
        ++c.micro_shifts;
    }

    template <class ClearWallFn>
    static void pick_next_beat(Slot& s, const HoldScanIn& in, ClearWallFn&& clear_of_wall,
                               bool sniper_like, float area_factor, float primary_yaw,
                               float primary_dist, Counters& c) noexcept {
        const bool tight_sniper = sniper_like && (area_factor < kSniperTightAreaMax);
        const float primary_pitch = clampf(pitch_deg_to(in.eye, in.primary_look_pt), kHoldPitchMinDeg, kHoldPitchMaxDeg);

        // On p5b_obj_sector (single-entrance lock > 4 s), ONLY gentle opening micro-shift is allowed.
        if (in.obj_sector_active) {
            enter_micro_shift(s, in, clear_of_wall, false, primary_yaw, primary_pitch, primary_dist, c);
            return;
        }

        // Tight single-lane sniper/camper post: stay scoped ADS with subtle opening micro-shifts
        // (NEVER unscope to swing into solid drywall!).
        if (tight_sniper) {
            enter_micro_shift(s, in, clear_of_wall, true, primary_yaw, primary_pitch, primary_dist, c);
            return;
        }

#ifdef HOLDSCAN_MUTANT_SNIPER_IGNORES_WIDE_AREA
        if (sniper_like) {
            enter_micro_shift(s, in, clear_of_wall, true, primary_yaw, primary_pitch, primary_dist, c);
            return;
        }
#endif

        // Evaluate real-geometry optional beats
        Vec3f sec_pt{};
        float sec_angle = 0.0f;
        const bool has_sec = find_secondary_lane(s, in, clear_of_wall, primary_yaw, &sec_pt, &sec_angle, c);

        Vec3f flank_pt{};
        const bool allow_flank = (area_factor >= kFlankAreaFactorMin);
        const bool has_flank = allow_flank && find_flank_target(s, in, clear_of_wall, primary_yaw, &flank_pt, c);

        const bool allow_breath = (s.consecutive_scoped >= 2) &&
                                  (!sniper_like || area_factor >= kSniperTightAreaMax);

        // Weighted pick among eligible beats (deterministic per-bot RNG)
        int w_micro = 25;
        int w_sec = has_sec ? (sniper_like ? 45 : 35) : 0;
        int w_flank = 0;
        if (has_flank) {
            w_flank = (area_factor >= kSniperWideAreaMin) ? 45 : 28;
            if (in.game_sense_0_100 >= 60) w_flank += 15;
        }
        int w_breath = allow_breath ? (sniper_like ? 20 : 30) : 0;

        const int total = w_micro + w_sec + w_flank + w_breath;
        int pick = (total > 0) ? static_cast<int>(next_u32(s) % static_cast<std::uint32_t>(total)) : 0;

        if (pick < w_sec) {
            s.beat = Beat::kSecondaryLane;
            s.beat_look_pt = sec_pt;
            s.beat_want_ads = sniper_like || (sec_angle <= 45.0f);
            s.beat_until_ms = in.now_ms + roll_range(s, kSecondaryLaneMinMs, kSecondaryLaneMaxMs);
            s.smooth_sweep_until_ms = in.now_ms + kSmoothSweepPulseMs;
            if (s.beat_want_ads) ++s.consecutive_scoped; else s.consecutive_scoped = 0;
            ++c.secondary_lanes;
            return;
        }
        pick -= w_sec;

        if (pick < w_flank) {
            s.beat = Beat::kUnscopedFlankCheck;
            s.beat_look_pt = flank_pt;
            s.beat_want_ads = false;
            s.beat_until_ms = in.now_ms + roll_range(s, kFlankCheckMinMs, kFlankCheckMaxMs);
            s.smooth_sweep_until_ms = in.now_ms + kSmoothSweepPulseMs;
            s.consecutive_scoped = 0;
            ++c.flank_checks;
            return;
        }
        pick -= w_flank;

        if (pick < w_breath) {
            const float mag = roll_float(s, 10.0f, 16.0f);
            const float sign = s.micro_sign;
            s.micro_sign = -s.micro_sign;
            const float tries[4] = {sign * mag, -sign * mag, sign * 6.0f, -sign * 6.0f};
#ifdef HOLDSCAN_MUTANT_ELEVATED_SNAPS_ZERO_PITCH
            const float breath_pitch = 0.0f;
#else
            const float breath_pitch = primary_pitch;
#endif
            Vec3f chosen = in.primary_look_pt;
            for (int i = 0; i < 4; ++i) {
                const Vec3f cand = project_from_eye(in.eye, primary_yaw + tries[i], breath_pitch, primary_dist);
                if (check_clear(clear_of_wall, in.eye, cand, c)) {
                    chosen = cand;
                    break;
                }
            }
            s.beat = Beat::kUnscopedPeripheralBreath;
            s.beat_look_pt = chosen;
            s.beat_want_ads = false;
            s.beat_until_ms = in.now_ms + roll_range(s, kPeripheralBreathMinMs, kPeripheralBreathMaxMs);
            s.smooth_sweep_until_ms = in.now_ms + kSmoothSweepPulseMs;
            s.consecutive_scoped = 0;
            ++c.peripheral_breaths;
            return;
        }

        enter_micro_shift(s, in, clear_of_wall, false, primary_yaw, primary_pitch, primary_dist, c);
    }

    std::array<Slot, kMaxBots> slots_{};
};

}  // namespace bothold
