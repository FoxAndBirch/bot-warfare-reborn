#pragma once
#include "hal/game_traits.hpp"
// Push Corner Clearing v2.1 — Pure Engine-Free Core.
//
// Zero engine calls, zero heap allocations, /W4 /WX /EHsc /std:c++20 clean.
// Delegates all geometry to botnav_edge_resolve.hpp (<= 6 rays, full-line clear check).
//
// Strictly honest inputs only:
//   - Own eyes sightings (observer_ent == bot_ent): 0 ms delay, exact pin_feet + frozen pin_vel.
//   - Teammate / Human callouts (observer_ent != bot_ent): 250..450 ms per-bot comms delay,
//     +-40 u per-bot horizontal blur, ZERO velocity vector.
//   - Per-context 8-slot ThreatCueRing (Loud Gunfire anchored to true zone before blur,
//     admitted UAV/Radar, Buddy Death Skull, Hurt Bearing): 200..500 ms per-bot stagger,
//     +-45..75 u per-bot horizontal blur for shots.
//
// Hard guardrails:
//   - Runs strictly when in.look_mode == kLookModeAuto (never overrides Brain S&D / bomb / script looks).
//   - Clear confirmation (900 ms or <= 80 u arrival) accumulates ONLY on Kind::kDirectSpot.
//   - Jump-peek archetypes never get forced sprint-drop or Pre-ADS while sprinting / at takeoff speed.
//   - Moving look caps: +-85 deg stairs / +-90 deg flat walking / +-22 deg sprinting (zero moonwalk/chatter).
//   - Last-second Pre-ADS strictly <= 135 u corner/path distance, Stage A only, disciplined non-jumpers.
//   - Single kill-switch bots_push_clear (default 0): when off, 0 traces and empty StepOut.
#include "botnav_edge_resolve.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botpush {

using V3 = botedge::V3;

constexpr int          kMaxBots              = botnav::hal::GameTraits::kMaxClients;
constexpr int          kMaxContexts          = botnav::hal::GameTraits::kMaxClients;   // Team mode: 0..1; FFA: 0..17 (strictly isolated)
constexpr std::size_t  kRingSlots            = 8u;
constexpr std::size_t  kClearedRingSlots     = 6u;
constexpr std::size_t  kMaxRouteZones        = 16u;
constexpr std::uint8_t kNoZone               = botedge::kNoZone;
constexpr std::uint32_t kLookModeAuto        = 0u;   // Matches botnav_body_planner.hpp::kLookModeAuto

// ArchetypeId constants matching botnav_brain.hpp / _bot_personality.gsc (zero circular include)
constexpr std::uint8_t kArchRusher           = 0u;
constexpr std::uint8_t kArchCamper           = 1u;
constexpr std::uint8_t kArchSniper           = 2u;
constexpr std::uint8_t kArchQuickscoper      = 3u;
constexpr std::uint8_t kArchDemolitionist    = 4u;
constexpr std::uint8_t kArchRambo            = 5u;
constexpr std::uint8_t kArchSweat            = 6u;
constexpr std::uint8_t kArchActualBot        = 7u;
constexpr std::uint8_t kArchTeamplayer       = 8u;
constexpr std::uint8_t kArchCoward           = 9u;
constexpr std::uint8_t kArchLoudmouth        = 10u;
constexpr std::uint8_t kArchStreamer         = 11u;
constexpr std::uint8_t kArchGremlin          = 12u;
constexpr std::uint8_t kArchRifleman         = 13u;
constexpr std::uint8_t kArchLurker           = 14u;
constexpr std::uint8_t kArchPointman         = 15u;
constexpr std::uint8_t kArchHeavy            = 16u;
constexpr std::uint8_t kArchMarksman         = 17u;
constexpr std::uint8_t kArchRat              = 18u;
constexpr std::uint8_t kArchFemboy           = 19u;

// Timing, distance, angle, and threshold constants
constexpr float        kRingDedupDistU       = 160.0f;
constexpr float        kMinExpectedEnemies   = 0.08f;
constexpr std::int32_t kCommsDelayMinMs      = 250;
constexpr std::int32_t kCommsDelayMaxMs      = 450;
constexpr std::int32_t kAudioStaggerMinMs    = 200;
constexpr std::int32_t kAudioStaggerMaxMs    = 500;
constexpr float        kTeamBlurMinU         = 16.0f;
constexpr float        kTeamBlurMaxU         = 40.0f;
constexpr float        kShotBlurMinU         = 45.0f;
constexpr float        kShotBlurMaxU         = 75.0f;
constexpr int          kStageAPercent        = 60;
constexpr std::int32_t kStageBGlanceMs       = 600;
constexpr std::int32_t kStickyMs             = 700;
constexpr float        kStickyBonus          = 0.30f;
constexpr float        kOffRouteHardCapU     = 450.0f;
constexpr float        kPreAdsMaxCornerU     = 135.0f;
constexpr float        kJumpPeekMinSpeedUps  = 180.0f;
constexpr float        kMoveDirMinUps        = 40.0f;
constexpr float        kStairDzU             = 16.0f;
constexpr float        kSprintAngleCapDeg    = 22.0f;
constexpr float        kStageBWalkCapDeg     = 75.0f;
// close/medium loud gunfire near corner or open stair exit
constexpr float        kCloseShotMaxU        = 750.0f;
constexpr float        kCloseShotCornerU     = 220.0f;
constexpr float        kJumperDropShotMaxU   = 500.0f;
constexpr float        kJumperDropOffDeg     = 35.0f;
constexpr float        kStairExitCornerU     = 160.0f;
constexpr float        kStairExitAngleCapDeg = 115.0f;
constexpr float        kStairExitStageBCapDeg = 105.0f;
constexpr float        kClearForwardDot      = 0.85f;
constexpr std::int32_t kClearSeenMs          = 900;
constexpr float        kArrivalClearU        = 80.0f;
constexpr std::int32_t kClearedRefreshMs     = 300;
constexpr std::int32_t kSearchThrottleMs     = 300;
constexpr float        kSearchMoveU          = 36.0f;
constexpr std::int32_t kMaxDtStepMs          = 250;

enum class Band : std::uint8_t {
    kLow      = 0u,
    kStandard = 1u,
    kSharp    = 2u,
};

enum class CueSource : std::uint8_t {
    kNone        = 0u,
    kOwnEyes     = 1u,
    kTeamCallout = 2u,
    kLoudShot    = 3u,
    kRadarUav    = 4u,
    kBuddyDeath  = 5u,
    kHurtDir     = 6u,
    kHorizonScan = 7u,
};

enum class RingCueKind : std::uint8_t {
    kLoudShot   = 0u,
    kRadarUav   = 1u,
    kBuddyDeath = 2u,
    kHurtDir    = 3u,
};

// ---------------------------------------------------------------------------
// Skill Band & Archetype Helpers
// ---------------------------------------------------------------------------

inline Band band_from_corners_dial(int tact_corners) noexcept {
    if (tact_corners >= 65) return Band::kSharp;
    if (tact_corners >= 35) return Band::kStandard;
    return Band::kLow;
}

inline bool is_jump_peeker(std::uint8_t arch) noexcept {
    switch (arch) {
        case kArchRusher:
        case kArchQuickscoper:
        case kArchRambo:
        case kArchSweat:
        case kArchLoudmouth:
        case kArchStreamer:
        case kArchGremlin:
        case kArchPointman:
        case kArchFemboy:
            return true;
        default:
            return false;
    }
}

inline bool allows_pre_ads(Band band, std::uint8_t arch) noexcept {
    if (band == Band::kLow || is_jump_peeker(arch)) return false;
    if (arch == kArchRambo || arch == kArchActualBot || arch == kArchLoudmouth) return false;
    if (band == Band::kSharp) return true;
    // Band::kStandard: disciplined / holder non-jumpers only
    switch (arch) {
        case kArchRifleman:
        case kArchTeamplayer:
        case kArchLurker:
        case kArchMarksman:
        case kArchCamper:
        case kArchSniper:
        case kArchHeavy:
        case kArchDemolitionist:
            return true;
        default:
            return false;
    }
}

struct BandSpec {
    float max_on_route_u   = 550.0f;
    float max_off_route_u  = 320.0f;
    float gun_up_corner_u  = 240.0f;
    float flat_angle_deg   = 85.0f;
    float stair_angle_deg  = 80.0f;
};

inline BandSpec band_spec(Band b) noexcept {
    switch (b) {
        case Band::kSharp:    return BandSpec{750.0f, 420.0f, 320.0f, 90.0f, 85.0f};
        case Band::kStandard: return BandSpec{550.0f, 320.0f, 240.0f, 85.0f, 80.0f};
        case Band::kLow:      return BandSpec{340.0f, 220.0f, 160.0f, 70.0f, 65.0f};
    }
    return BandSpec{};
}

// Empirically anchored memory windows (ms) from Sec 3A.
inline std::int32_t memory_window_ms(CueSource src, Band band, bool one_life_mode) noexcept {
    if (src == CueSource::kOwnEyes) {
        if (one_life_mode) {
            return (band == Band::kSharp) ? 7500 : ((band == Band::kStandard) ? 6500 : 4500);
        }
        return (band == Band::kSharp) ? 5500 : ((band == Band::kStandard) ? 4500 : 3000);
    }
    if (src == CueSource::kTeamCallout) {
        if (one_life_mode) {
            return (band == Band::kSharp) ? 6500 : ((band == Band::kStandard) ? 5500 : 3500);
        }
        return (band == Band::kSharp) ? 4500 : ((band == Band::kStandard) ? 3500 : 2000);
    }
    if (one_life_mode) {
        return (band == Band::kSharp) ? 5000 : ((band == Band::kStandard) ? 4000 : 2500);
    }
    return (band == Band::kSharp) ? 3500 : ((band == Band::kStandard) ? 2500 : 1500);
}

// ---------------------------------------------------------------------------
// Deterministic Per-Bot Stagger & Blur (Zero RNG State, Zero Hive-Mind Snaps)
// ---------------------------------------------------------------------------

inline std::uint32_t mix32(std::uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

inline std::int32_t per_bot_comms_delay_range_ms(int bot_ent, std::int32_t cue_ms, int subject_ent,
                                                 std::int32_t min_ms, std::int32_t max_ms) noexcept {
#ifdef MUTANT_HIVEMIND_ZERO_STAGGER
    (void)bot_ent;
    (void)cue_ms;
    (void)subject_ent;
    (void)min_ms;
    (void)max_ms;
    return 0;
#else
    if (max_ms <= min_ms) return (min_ms > 0) ? min_ms : 0;
    const std::uint32_t h = mix32(
        static_cast<std::uint32_t>(bot_ent * 2654435761u) ^
        static_cast<std::uint32_t>((cue_ms / 1000) * 40503u) ^
        static_cast<std::uint32_t>((subject_ent + 19) * 2246822519u) ^ 0xA1B2C3D4u);
    const std::uint32_t span = static_cast<std::uint32_t>(max_ms - min_ms + 1);
    return min_ms + static_cast<std::int32_t>(h % span);
#endif
}

inline std::int32_t per_bot_comms_delay_ms(int bot_ent, std::int32_t cue_ms, int subject_ent) noexcept {
    return per_bot_comms_delay_range_ms(bot_ent, cue_ms, subject_ent, kCommsDelayMinMs, kCommsDelayMaxMs);
}

inline std::int32_t per_bot_audio_stagger_ms(int bot_ent, std::int32_t cue_ms, CueSource src) noexcept {
#ifdef MUTANT_HIVEMIND_ZERO_STAGGER
    (void)bot_ent;
    (void)cue_ms;
    (void)src;
    return 0;
#else
    const std::uint32_t h = mix32(
        static_cast<std::uint32_t>(bot_ent * 2246822519u) ^
        static_cast<std::uint32_t>((cue_ms / 1000) * 3266489917u) ^
        static_cast<std::uint32_t>(static_cast<std::uint8_t>(src) * 668265263u) ^ 0x5EED1234u);
    const std::uint32_t span = static_cast<std::uint32_t>(kAudioStaggerMaxMs - kAudioStaggerMinMs + 1);
    return kAudioStaggerMinMs + static_cast<std::int32_t>(h % span);
#endif
}

inline V3 apply_per_bot_blur(const V3& base, int bot_ent, std::int32_t cue_ms, std::uint32_t salt,
                             float min_u, float max_u) noexcept {
#ifdef MUTANT_HIVEMIND_ZERO_STAGGER
    (void)bot_ent;
    (void)cue_ms;
    (void)salt;
    (void)min_u;
    (void)max_u;
    return base;
#else
    if (max_u <= 0.0f) return base;
    const std::uint32_t h1 = mix32(
        static_cast<std::uint32_t>(bot_ent * 374761393u) ^
        static_cast<std::uint32_t>((cue_ms / 1000) * 668265263u) ^ salt);
    const std::uint32_t h2 = mix32(h1 ^ 0x9E3779B9u);
    const float u_ang = static_cast<float>(h1 & 0xFFFFu) / 65536.0f;
    const float u_rad = static_cast<float>(h2 & 0xFFFFu) / 65535.0f;
    const float ang = u_ang * 6.283185307f;
    const float rad = min_u + u_rad * (max_u - min_u);
    return V3{base.x + std::cos(ang) * rad, base.y + std::sin(ang) * rad, base.z};
#endif
}

// Strict team/FFA context mapping. In FFA (!teambased), every bot owns its own isolated context!
inline int context_for_bot(bool teambased, int team_ctx, int bot_ent) noexcept {
    if (bot_ent < 0 || bot_ent >= kMaxBots) return -1;
    if (teambased) {
        return (team_ctx >= 0 && team_ctx < kMaxContexts) ? team_ctx : -1;
    }
#ifdef MUTANT_FFA_LEAKS_TEAM_CUES
    return 0;
#else
    return bot_ent;
#endif
}

// ---------------------------------------------------------------------------
// Static Per-Context 8-Slot ThreatCueRing (Zero Heap, True-Zone Anchored)
// ---------------------------------------------------------------------------

struct RingCue {
    V3 true_pos{};
    std::int32_t cue_ms = -100000;
    float conf = 0.0f;
    RingCueKind kind = RingCueKind::kLoudShot;
    std::uint8_t zone_id = kNoZone;   // ALWAYS anchored to shooter's true zone BEFORE per-bot blur!
    std::int8_t subject_ent = -1;
    bool active = false;
};

class ThreatCueRing {
public:
    void clear_all() noexcept {
        for (auto& ctx : slots_) {
            for (auto& s : ctx) s = RingCue{};
        }
    }

    void clear_context(int ctx) noexcept {
        if (ctx < 0 || ctx >= kMaxContexts) return;
        for (auto& s : slots_[static_cast<std::size_t>(ctx)]) s = RingCue{};
    }

    // Records a cue in ctx. Deduplicates/refreshes matching kind within 160 u.
    // true_zone is ALWAYS anchored before any blur; optional blurred_zone_hint exists solely
    // so MUTANT_BLURRED_SHOT_SELF_CANCELS can prove true-zone anchoring is enforced.
    bool record(int ctx, RingCueKind kind, const V3& true_pos, std::uint8_t true_zone,
                std::int32_t now_ms, float conf = 0.7f, int subject_ent = -1,
                std::uint8_t blurred_zone_hint = kNoZone) noexcept {
        if (ctx < 0 || ctx >= kMaxContexts || !botedge::finite(true_pos)) return false;
        auto& ring = slots_[static_cast<std::size_t>(ctx)];

#ifdef MUTANT_BLURRED_SHOT_SELF_CANCELS
        const std::uint8_t stored_zone = (kind == RingCueKind::kLoudShot && blurred_zone_hint != kNoZone)
            ? blurred_zone_hint
            : true_zone;
#else
        (void)blurred_zone_hint;
        const std::uint8_t stored_zone = true_zone;
#endif

        // Deduplicate / refresh matching kind within 160 u
        std::size_t victim = kRingSlots;
        std::int32_t oldest_ms = 0x7FFFFFFF;
        for (std::size_t i = 0u; i < kRingSlots; ++i) {
            if (ring[i].active && ring[i].kind == kind &&
                botedge::flat_dist(ring[i].true_pos, true_pos) <= kRingDedupDistU) {
                ring[i].true_pos = true_pos;
                ring[i].cue_ms = now_ms;
                ring[i].conf = conf;
                ring[i].zone_id = stored_zone;
                ring[i].subject_ent = static_cast<std::int8_t>(subject_ent);
                return true;
            }
            if (!ring[i].active && victim == kRingSlots) {
                victim = i;
            }
        }
        if (victim == kRingSlots) {
            victim = 0u;
            for (std::size_t i = 0u; i < kRingSlots; ++i) {
                if (ring[i].cue_ms < oldest_ms) {
                    oldest_ms = ring[i].cue_ms;
                    victim = i;
                }
            }
        }
        ring[victim].true_pos = true_pos;
        ring[victim].cue_ms = now_ms;
        ring[victim].conf = conf;
        ring[victim].kind = kind;
        ring[victim].zone_id = stored_zone;
        ring[victim].subject_ent = static_cast<std::int8_t>(subject_ent);
        ring[victim].active = true;
        return true;
    }

    const std::array<RingCue, kRingSlots>& cues(int ctx) const noexcept {
        static const std::array<RingCue, kRingSlots> kEmpty{};
        if (ctx < 0 || ctx >= kMaxContexts) return kEmpty;
        return slots_[static_cast<std::size_t>(ctx)];
    }

private:
    std::array<std::array<RingCue, kRingSlots>, kMaxContexts> slots_{};
};

// ---------------------------------------------------------------------------
// Sighting Input & Step I/O (Zero Hidden Live Enemy Positions!)
// ---------------------------------------------------------------------------

// Mirrors admitted BeliefEngine::SightingQuery + observer_ent / frozen pin_vel.
struct SightingCue {
    int enemy_ent         = -1;
    int observer_ent      = -1;       // bot_ent for own eyes; teammate/human ent for callout
    std::uint8_t zone_id  = kNoZone;
    std::int32_t seen_ms  = -100000;
    V3 pin_feet{};                    // admitted last-seen feet
    bool has_pin_vel      = false;
    V3 pin_vel{};                     // ONLY readable when observer_ent == bot_ent!
};

// Pure static-geometry overlook candidate for open-ground Horizon Scan (zero live E[z]).
struct HorizonOverlook {
    V3 aim_pt{};
    std::uint8_t from_zone = kNoZone;
    float vis_frac = 0.0f;
    bool from_vantage = false;
    float belief_heat = 0.0f;  // Active BeliefEngine threat heat on this overlook (>= 0.30 unlocks -28 deg while moving)
};

struct StepIn {
    std::int32_t now_ms          = 0;
    bool teambased               = true;
    int  team_ctx                = 0;
    bool one_life_mode           = false;   // S&D / finite-lives mode
    bool alive                   = false;
    bool remote                  = false;
    bool flashed                 = false;
    bool kill_tail               = false;
    bool melee_rush              = false;
    bool hands_free              = false;
    bool on_ladder               = false;
    bool mantling                = false;
    bool has_visible_target      = false;
    bool lost_sight_active       = false;   // botlost owns 0.4..4.0 s personal target
    bool ear_active              = false;   // near_miss / hear_v2 higher priority
    bool off_suppress_look       = false;
    std::uint32_t look_mode      = kLookModeAuto;
    bool sprinting               = false;
    bool on_stairs               = false;
    bool weapon_can_ads          = true;
    int  tact_corners            = 50;      // 0..100 from tact_dials_for_bot(bot)
    std::uint8_t archetype       = kArchRifleman;

    V3 origin{};
    V3 eye{};
    V3 eye_fwd{1.0f, 0.0f, 0.0f};           // bot's current facing unit vector
    V3 bot_vel{};

    bool has_corner              = false;
    V3 corner{};                            // bot's next corridor corner on floor
    bool has_beyond              = false;
    V3 beyond{};                            // path point after corner

    std::uint8_t my_zone         = kNoZone;
    std::uint8_t goal_zone       = kNoZone;
    std::array<std::uint8_t, kMaxRouteZones> route_zones{};
    std::size_t route_zone_count = 0u;

    const botedge::PortalExit* portals = nullptr;
    std::size_t portal_count           = 0u;

    const SightingCue* sightings       = nullptr;
    std::size_t sighting_count         = 0u;

    // Skill-sheet pub-lobby comms + pure-geometry Horizon Scan (all default off for legacy parity).
    bool skill_sheet_on          = false;
    float game_sense             = 50.0f;
    bool unfair_override         = false;
    bool calm_feet               = false;
    bool allow_horizon_scan      = true;    // set false to keep P4 corner slice strictly separate from P7 Horizon Scan
    const HorizonOverlook* horizon_overlooks = nullptr;
    std::size_t horizon_overlook_count       = 0u;
};

struct StepOut {
    bool look              = false;
    V3   look_pt{};
    botedge::Kind kind     = botedge::Kind::kNone;
    CueSource source       = CueSource::kNone;
    bool stage_b_glance    = false;
    bool careful           = false;         // pace_pref = 2 (gun-up, non-jumpers Stage A only)
    bool pre_ads           = false;         // <= 135 u corner dist, Stage A, disciplined non-jumpers
    float corner_dist_u    = 0.0f;
    bool horizon_scan      = false;         // pure-geometry open-ground glance (never Pre-ADS or Ready)
    std::uint8_t ready_max_level = 2u;      // 0=Surprised, 1=Alert max, 2=Full Ready allowed
};

struct Counters {
    std::uint64_t would_apply = 0u;
    std::uint64_t active_steps = 0u;
    std::uint64_t searches = 0u;
    std::uint64_t rays = 0u;
    std::uint64_t cleared = 0u;
    std::uint64_t carefuls = 0u;
    std::uint64_t pre_ads_steps = 0u;
    std::uint64_t stage_b_glances = 0u;
    std::uint64_t angle_rejected = 0u;
    std::uint64_t yield_look_mode = 0u;
    std::uint64_t horizon_scans = 0u;
    std::array<std::uint64_t, botedge::kKinds> found{};
    std::array<std::uint64_t, botedge::kKinds> looks{};
};

// ---------------------------------------------------------------------------
// Pure PushClear State Machine (Zero Heap, 18 Bot Slots)
// ---------------------------------------------------------------------------

class Table {
public:
    void clear_bot(int bot) noexcept {
        if (!valid_bot(bot)) return;
        slots_[static_cast<std::size_t>(bot)] = Slot{};
    }

    void clear_all() noexcept {
        for (auto& s : slots_) s = Slot{};
    }

    // P7 pure-geometry open-ground Horizon Scan (strictly lowest priority, ready_max=0, pre_ads=false).
    template <class ClearFn>
    StepOut step_horizon_scan(bool on, int bot, const StepIn& in, ClearFn&& clear_line, Counters& c) {
        StepOut out{};
        if (!valid_bot(bot)) return out;
        Slot& q = slots_[static_cast<std::size_t>(bot)];
        if (!on || !in.skill_sheet_on || !in.horizon_overlooks || in.horizon_overlook_count == 0u ||
            !in.alive || in.remote || in.flashed || in.kill_tail || in.melee_rush ||
            !in.hands_free || in.on_ladder || in.mantling ||
            in.has_visible_target || in.lost_sight_active || in.ear_active || in.off_suppress_look ||
            !botedge::finite(in.origin) || !botedge::finite(in.eye) || !botedge::finite(in.bot_vel)) {
            q.horizon_active = false;
            return out;
        }
        const Band band = band_from_corners_dial(in.tact_corners);
        const BandSpec spec = band_spec(band);
        const botskill::HorizonScanParams hs = botskill::horizon_scan_params(in.game_sense, in.archetype);
        if (!hs.enabled) {
            q.horizon_active = false;
            return out;
        }
        if (q.horizon_active) {
            const bool expired = (in.now_ms - q.horizon_start_ms) >= hs.glance_ms;
            const bool ang_ok = angle_within_cap(in, q.horizon_pt, spec, true);
            if (expired || !ang_ok) {
                q.horizon_active = false;
                q.horizon_next_ms = in.now_ms + hs.interval_ms;
            } else {
                out.look = true;
                out.look_pt = q.horizon_pt;
                out.kind = botedge::Kind::kDirectSpot;
                out.source = CueSource::kHorizonScan;
                out.stage_b_glance = true;
                out.horizon_scan = true;
                out.ready_max_level = 0u;
                return out;
            }
        } else if (in.now_ms >= q.horizon_next_ms) {
            const std::size_t n = in.horizon_overlook_count;
            const std::size_t start_i =
                (q.horizon_cursor + static_cast<std::size_t>(mix32(static_cast<std::uint32_t>(bot * 97 + 13)))) % n;
            const float speed2d = std::hypot(in.bot_vel.x, in.bot_vel.y);
            int rays_used = 0;
            bool found_hs = false;
            for (std::size_t k = 0u; k < n && rays_used < 2; ++k) {
                const std::size_t idx = (start_i + k) % n;
                const HorizonOverlook& ov = in.horizon_overlooks[idx];
                if (!botedge::finite(ov.aim_pt)) continue;
                const float ov_flat_d = botedge::flat_dist(in.eye, ov.aim_pt);
                if (ov_flat_d < 180.0f) continue;
                const float ov_dz = ov.aim_pt.z - in.eye.z;
                if (ov_dz > ov_flat_d * 0.90040404f) continue;  // > 42 deg overhead reject
                V3 ov_aim = ov.aim_pt;
#ifdef MUTANT_HORIZON_MOVING_SKY_STARE
                (void)speed2d;
                const float ov_max_z = in.eye.z + ov_flat_d * 0.57735027f;  // <= 30 deg clamp
#else
                // Moving (> 90 u/s) cold overlooks cap upward pitch strictly to -14 deg (tan 14 = 0.24932800)
                // so sprinting/jogging bots do not stare skyward at empty railings; stationary or hot
                // overlooks (belief_heat >= 0.30) still check up to -28 deg (tan 28 = 0.53170943).
                const bool moving_cold = (speed2d > 90.0f) && !(ov.belief_heat >= 0.30f);
                if (moving_cold && ov_dz > ov_flat_d * 0.53170943f) continue;
                const float max_tan = moving_cold ? 0.24932800f : 0.53170943f;
                const float ov_max_z = in.eye.z + ov_flat_d * max_tan;
#endif
                if (ov_aim.z > ov_max_z) ov_aim.z = ov_max_z;
                if (!angle_within_cap(in, ov_aim, spec, true)) continue;
                ++rays_used;
                ++c.rays;
                if (!clear_line(in.eye, ov_aim)) continue;
                q.horizon_active = true;
                q.horizon_start_ms = in.now_ms;
                q.horizon_pt = ov_aim;
                q.horizon_cursor = static_cast<std::uint32_t>(q.horizon_cursor + k + 1u);
                ++c.horizon_scans;
                out.look = true;
                out.look_pt = q.horizon_pt;
                out.kind = botedge::Kind::kDirectSpot;
                out.source = CueSource::kHorizonScan;
                out.stage_b_glance = true;
                out.horizon_scan = true;
                out.ready_max_level = 0u;
                found_hs = true;
                break;
            }
            if (!found_hs) {
                q.horizon_next_ms = in.now_ms + 800;
            }
            return out;
        }
        return out;
    }

    void clear_horizon_scan(int bot) noexcept {
        if (!valid_bot(bot)) return;
        slots_[static_cast<std::size_t>(bot)].horizon_active = false;
    }

    // clear_line(eye, pt) -> bool (full-line solid check)
    // expected_fn(ctx, zone_id) -> float (team/bot expected_enemies for auto-invalidating cleared zones)
    template <class ClearFn, class ExpectedFn>
    StepOut step(bool on, int bot, const StepIn& in, const ThreatCueRing* ring,
                 ClearFn&& clear_line, ExpectedFn&& expected_fn, Counters& c) {
        StepOut out{};
        if (!valid_bot(bot)) return out;
        Slot& q = slots_[static_cast<std::size_t>(bot)];

        // Clock reset guard
        if (q.last_step_ms > 0 && in.now_ms < q.last_step_ms) {
            q = Slot{};
        }
        const std::int32_t dt_ms = (q.last_step_ms > 0)
            ? clamp_i32(in.now_ms - q.last_step_ms, 0, kMaxDtStepMs)
            : 50;
        q.last_step_ms = in.now_ms;

        // Higher-priority guards
        if (!in.alive || in.remote || in.flashed || in.kill_tail || in.melee_rush ||
            !in.hands_free || in.on_ladder || in.mantling ||
            in.has_visible_target || in.lost_sight_active || in.ear_active || in.off_suppress_look) {
            reset_active(q);
            q.horizon_active = false;
            return out;
        }
        if (!botedge::finite(in.origin) || !botedge::finite(in.eye) || !botedge::finite(in.bot_vel)) {
            reset_active(q);
            q.horizon_active = false;
            return out;
        }

        // Bug 2 guard: PushClear runs STRICTLY when look_mode == kLookModeAuto.
#ifndef MUTANT_OVERRIDES_BRAIN_SD_LOOK
        if (in.look_mode != kLookModeAuto) {
            ++c.yield_look_mode;
            reset_active(q);
            q.horizon_active = false;
            return out;
        }
#endif

        const int ctx = context_for_bot(in.teambased, in.team_ctx, bot);
        if (ctx < 0) {
            reset_active(q);
            q.horizon_active = false;
            return out;
        }

        const Band band = band_from_corners_dial(in.tact_corners);
        const BandSpec spec = band_spec(band);

        // Select best valid candidate cue across sightings + ThreatCueRing.
        Candidate best{};
        select_best_candidate(bot, ctx, in, ring, band, spec, q, expected_fn, best);
        if (!best.valid) {
            reset_active(q);
            if (in.allow_horizon_scan) {
                return step_horizon_scan(on, bot, in, clear_line, c);
            }
            // Leave q.horizon_active intact when caller splits P4 (allow_horizon_scan=false)
            // from P7 (step_horizon_scan); caller clears via clear_horizon_scan() when P7 is blocked.
            return out;
        }
        q.horizon_active = false;

        ++c.would_apply;
#ifndef MUTANT_SWITCH_IGNORED
        if (!on) return out;
#else
        (void)on;
#endif

        // Cue switch? Reset per-cue search & clear-confirmation state.
        const bool cue_changed = (!q.has_active || q.active_key != best.key || q.active_cue_ms != best.cue_ms);
        if (cue_changed) {
            q.has_active = true;
            q.active_key = best.key;
            q.active_cue_ms = best.cue_ms;
            q.active_src = best.source;
            q.locked_ms = in.now_ms;
            q.searched = false;
            q.kind = botedge::Kind::kNone;
            q.clear_seen_ms = 0;
            q.glance_start_ms = -1;
        }

        // Stage B quick-glance lifecycle check
        if (best.stage_b) {
            if (q.glance_start_ms < 0) q.glance_start_ms = in.now_ms;
            if (in.now_ms - q.glance_start_ms >= kStageBGlanceMs) {
                q.glanced_key = best.key;
                q.glanced_cue_ms = best.cue_ms;
                reset_active(q);
                return out;
            }
        }

        // Throttled shared edge search (<= 6 rays, every 300 ms + >= 36 u movement, or on cue change)
        const bool search_due = !q.searched ||
            (in.now_ms - q.search_ms >= kSearchThrottleMs &&
             botedge::flat_dist(in.origin, q.search_at) >= kSearchMoveU);

        if (search_due) {
            botedge::EdgeIn ein{};
            ein.eye = in.eye;
            ein.bot_vel = in.bot_vel;
            ein.cue_feet = best.aim_feet;
            ein.allow_vanish_vel = best.allow_vanish_vel;
            ein.cue_vel = best.allow_vanish_vel ? best.cue_vel : V3{};
            ein.has_corner = in.has_corner;
            ein.corner = in.corner;
            ein.has_beyond = in.has_beyond;
            ein.beyond = in.beyond;
            ein.my_zone = in.my_zone;
            ein.cue_zone = best.zone_id;
            ein.portals = in.portals;
            ein.portal_count = in.portal_count;
            ein.corner_cos_min = botedge::kCornerCos85;
            ein.corner_max_u = botedge::kCornerMaxU;
            ein.too_close_u = botedge::kDefaultTooCloseU;

            const botedge::EdgeOut e = botedge::find_revealing_edge(ein, clear_line);
            ++c.searches;
            c.rays += static_cast<std::uint64_t>(e.rays);
            ++c.found[static_cast<std::size_t>(e.kind)];
            q.searched = true;
            q.search_ms = in.now_ms;
            q.search_at = in.origin;
            q.kind = e.kind;
            q.pt = e.pt;
        }

        if (q.kind == botedge::Kind::kNone) {
            ++c.looks[0];
            return out;
        }

        // Honest local clear confirmation (Bug 1 fix: ONLY on kDirectSpot!)
        const bool direct_spot = (q.kind == botedge::Kind::kDirectSpot);
        const bool arrived = botedge::flat_dist(in.origin, best.aim_feet) <= kArrivalClearU;
        const bool in_fwd_cone = in_forward_cone(in.eye, in.eye_fwd, q.pt, kClearForwardDot);

#ifdef MUTANT_CLEARS_ON_VANISH_EDGE
        (void)direct_spot;
        const bool can_tick_clear = (q.kind != botedge::Kind::kNone);
#else
        const bool can_tick_clear = direct_spot;
#endif
        if (can_tick_clear) {
            if (arrived) {
                q.clear_seen_ms = kClearSeenMs;
            } else if (in_fwd_cone) {
                q.clear_seen_ms += dt_ms;
            }
            if (q.clear_seen_ms >= kClearSeenMs) {
                mark_cleared(q, best.key, best.cue_ms);
                ++c.cleared;
                reset_active(q);
                return out;
            }
        }

        // Corner/path distance (measured to resolved clear corner/portal/spot, NEVER through solid walls)
        const float corner_dist = botedge::flat_dist(in.eye, q.pt);
        out.corner_dist_u = corner_dist;

        // close/medium loud gunshot near corner or open stair exit
        const float shot_dist = botedge::flat_dist(in.origin, best.aim_feet);
        const bool close_loud_shot = (best.source == CueSource::kLoudShot && shot_dist <= kCloseShotMaxU);

        // Stage A non-jumper gun-up (careful -> pace_pref = 2) fires BEFORE the sprint-angle gate so a
        // sprinting non-jumper approaching a steep corner reliably drops sprint to walk gun-up on the next tick,
        // while jump-peek archetypes keep sprint intact unless a close (<=500u) loud shot is >35 deg off travel.
        const bool jumper = is_jump_peeker(in.archetype);
        const float v_horiz = std::sqrt(in.bot_vel.x * in.bot_vel.x + in.bot_vel.y * in.bot_vel.y);
        bool shot_off_travel_35 = false;
        if (v_horiz >= kMoveDirMinUps) {
            const float dx = q.pt.x - in.eye.x;
            const float dy = q.pt.y - in.eye.y;
            const float dl = std::sqrt(dx * dx + dy * dy);
            if (dl >= 1e-3f) {
                const float cos_a = (in.bot_vel.x * dx + in.bot_vel.y * dy) / (v_horiz * dl);
                shot_off_travel_35 = (cos_a < std::cos(kJumperDropOffDeg * botedge::kDegToRad));
            }
        }
#ifdef MUTANT_STAIR_EXIT_NO_CLOSE_SHOT_TURN
        (void)close_loud_shot;
        (void)shot_off_travel_35;
        const bool jumper_close_shot_drop = false;
        const bool non_jumper_close_shot = false;
#else
        const bool jumper_close_shot_drop =
            !best.stage_b && close_loud_shot &&
            shot_dist <= kJumperDropShotMaxU &&
            corner_dist <= kCloseShotCornerU &&
            shot_off_travel_35;
        const bool non_jumper_close_shot =
            !best.stage_b && !jumper && close_loud_shot && corner_dist <= kCloseShotCornerU;
#endif
#ifdef MUTANT_BREAKS_JUMPER_SPRINT
        (void)jumper;
        (void)v_horiz;
        (void)jumper_close_shot_drop;
        (void)non_jumper_close_shot;
        const bool protect_jumper_sprint = false;
        (void)protect_jumper_sprint;
        const bool wants_careful = !best.stage_b && corner_dist <= spec.gun_up_corner_u;
#else
        const bool protect_jumper_sprint = jumper && !jumper_close_shot_drop &&
            (in.sprinting || v_horiz >= kJumpPeekMinSpeedUps);
        const bool wants_careful = !best.stage_b && (
            jumper_close_shot_drop ||
            (!protect_jumper_sprint && !jumper &&
             (corner_dist <= spec.gun_up_corner_u || non_jumper_close_shot)));
#endif
        if (wants_careful) {
            out.careful = true;
            ++c.carefuls;
        }

        // LOS-gated stair-exit boost strictly when close_loud_shot && corner_dist <= 160 u
        // AND find_revealing_edge / clear_line confirms live open LOS into the adjoining room.
        bool stair_exit_open_los = false;
#ifndef MUTANT_STAIR_EXIT_NO_CLOSE_SHOT_TURN
        if (close_loud_shot && corner_dist <= kStairExitCornerU && q.kind != botedge::Kind::kNone) {
#ifdef MUTANT_STAIR_EXIT_IGNORES_LOS_GATE
            stair_exit_open_los = true;
#else
            if (search_due) {
                stair_exit_open_los = true;  // find_revealing_edge just verified clear_line(in.eye, q.pt)
            } else {
                ++c.rays;
                stair_exit_open_los = static_cast<bool>(clear_line(in.eye, q.pt));
            }
#endif
        }
#endif

        // Moving look angle guardrails (zero stair moonwalking, zero sprint stutter)
        if (!angle_within_cap(in, q.pt, spec, best.stage_b, stair_exit_open_los)) {
            ++c.angle_rejected;
            return out;
        }

        out.look = true;
        out.look_pt = q.pt;
        out.kind = q.kind;
        out.source = best.source;
        out.stage_b_glance = best.stage_b;
        const botskill::CommsSkillParams comms = botskill::comms_skill_params(in.game_sense, in.unfair_override, in.calm_feet);
        out.ready_max_level = (in.skill_sheet_on && best.source == CueSource::kTeamCallout)
            ? comms.callout_ready_level
            : 2u;

        ++c.active_steps;
        ++c.looks[static_cast<std::size_t>(q.kind)];
        if (best.stage_b) {
            ++c.stage_b_glances;
            // Stage B: Quick corner glance ONLY — zero forced sprint-drop, zero Pre-ADS.
            return out;
        }

#ifdef MUTANT_PREADS_TOO_FAR
        const float pre_ads_cap_u = 380.0f;
#else
        const float pre_ads_cap_u = kPreAdsMaxCornerU;
#endif

#ifdef MUTANT_BREAKS_JUMPER_SPRINT
        const bool pre_ads_ok = in.weapon_can_ads && corner_dist <= pre_ads_cap_u;
#else
        const bool callout_allows_preads =
            !(in.skill_sheet_on && best.source == CueSource::kTeamCallout && comms.callout_ready_level == 0u);
        const bool pre_ads_ok = !protect_jumper_sprint && !in.sprinting && in.weapon_can_ads &&
            callout_allows_preads && allows_pre_ads(band, in.archetype) && corner_dist <= pre_ads_cap_u;
#endif
        if (pre_ads_ok) {
            out.pre_ads = true;
            ++c.pre_ads_steps;
        }

        return out;
    }

private:
    struct ClearedEntry {
        std::uint64_t key   = 0u;
        std::int32_t cue_ms = -100000;
        bool used           = false;
    };

    struct Slot {
        bool has_active         = false;
        std::uint64_t active_key = 0u;
        std::int32_t active_cue_ms = -100000;
        CueSource active_src    = CueSource::kNone;
        std::int32_t locked_ms  = -100000;
        std::int32_t last_step_ms = 0;

        bool searched           = false;
        std::int32_t search_ms  = -100000;
        V3 search_at{};
        botedge::Kind kind      = botedge::Kind::kNone;
        V3 pt{};

        std::int32_t clear_seen_ms   = 0;
        std::int32_t glance_start_ms = -1;
        std::uint64_t glanced_key    = 0u;
        std::int32_t glanced_cue_ms  = -100000;

        std::array<ClearedEntry, kClearedRingSlots> cleared_ring{};
        std::uint8_t cleared_head = 0u;

        // Pure-geometry Horizon Scan cadence state
        bool horizon_active = false;
        std::int32_t horizon_start_ms = -100000;
        std::int32_t horizon_next_ms = 0;
        std::uint32_t horizon_cursor = 0u;
        V3 horizon_pt{};
    };

    struct Candidate {
        bool valid            = false;
        std::uint64_t key     = 0u;
        std::int32_t cue_ms   = -100000;
        CueSource source      = CueSource::kNone;
        std::uint8_t zone_id  = kNoZone;
        V3 aim_feet{};
        bool allow_vanish_vel = false;
        V3 cue_vel{};
        bool stage_b          = false;
        float score           = -1e9f;
    };

    static bool valid_bot(int bot) noexcept {
        return bot >= 0 && bot < kMaxBots;
    }

    static std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    static void reset_active(Slot& q) noexcept {
        q.has_active = false;
        q.active_key = 0u;
        q.active_cue_ms = -100000;
        q.active_src = CueSource::kNone;
        q.searched = false;
        q.kind = botedge::Kind::kNone;
        q.clear_seen_ms = 0;
        q.glance_start_ms = -1;
    }

    static void mark_cleared(Slot& q, std::uint64_t key, std::int32_t cue_ms) noexcept {
        for (auto& e : q.cleared_ring) {
            if (e.used && e.key == key) {
                e.cue_ms = cue_ms;
                return;
            }
        }
        auto& dst = q.cleared_ring[q.cleared_head];
        dst.key = key;
        dst.cue_ms = cue_ms;
        dst.used = true;
        q.cleared_head = static_cast<std::uint8_t>((q.cleared_head + 1u) % kClearedRingSlots);
    }

    static bool is_cleared(const Slot& q, std::uint64_t key, std::int32_t cue_ms) noexcept {
        for (const auto& e : q.cleared_ring) {
            if (e.used && e.key == key && cue_ms <= e.cue_ms + kClearedRefreshMs) return true;
        }
        return false;
    }

    static bool zone_on_route(std::uint8_t z, const StepIn& in) noexcept {
        if (z == kNoZone) return false;
        if (z == in.my_zone || z == in.goal_zone) return true;
        const std::size_t n = (in.route_zone_count < kMaxRouteZones) ? in.route_zone_count : kMaxRouteZones;
        for (std::size_t i = 0u; i < n; ++i) {
            if (in.route_zones[i] == z) return true;
        }
        return false;
    }

    static std::uint64_t make_sighting_key(int enemy_ent) noexcept {
        return (1ull << 56) | static_cast<std::uint64_t>(static_cast<std::uint32_t>(enemy_ent + 1));
    }

    static std::uint64_t make_ring_key(RingCueKind kind, const V3& pos) noexcept {
        // Quantize to 128 u grid so ongoing burst refreshes keep one stable cue key
        const auto qx = static_cast<std::uint64_t>(static_cast<std::int32_t>(std::floor(pos.x / 128.0f)) & 0xFFFF);
        const auto qy = static_cast<std::uint64_t>(static_cast<std::int32_t>(std::floor(pos.y / 128.0f)) & 0xFFFF);
        const auto qz = static_cast<std::uint64_t>(static_cast<std::int32_t>(std::floor(pos.z / 128.0f)) & 0xFFFF);
        return (2ull << 56) | (static_cast<std::uint64_t>(static_cast<std::uint8_t>(kind)) << 48) |
               (qx << 32) | (qy << 16) | qz;
    }

    static CueSource ring_to_source(RingCueKind k) noexcept {
        switch (k) {
            case RingCueKind::kLoudShot:   return CueSource::kLoudShot;
            case RingCueKind::kRadarUav:   return CueSource::kRadarUav;
            case RingCueKind::kBuddyDeath: return CueSource::kBuddyDeath;
            case RingCueKind::kHurtDir:    return CueSource::kHurtDir;
        }
        return CueSource::kLoudShot;
    }

    static float source_base_weight(CueSource src) noexcept {
        switch (src) {
            case CueSource::kOwnEyes:     return 1.25f;
            case CueSource::kTeamCallout: return 1.05f;
            case CueSource::kBuddyDeath:  return 0.95f;
            case CueSource::kRadarUav:    return 0.90f;
            case CueSource::kLoudShot:    return 0.80f;
            case CueSource::kHurtDir:     return 0.85f;
            case CueSource::kHorizonScan: return 0.20f;
            case CueSource::kNone:        return 0.0f;
        }
        return 0.0f;
    }

    static bool in_forward_cone(const V3& eye, const V3& eye_fwd, const V3& pt, float min_dot) noexcept {
        const float dx = pt.x - eye.x;
        const float dy = pt.y - eye.y;
        const float dl = std::sqrt(dx * dx + dy * dy);
        const float fl = std::sqrt(eye_fwd.x * eye_fwd.x + eye_fwd.y * eye_fwd.y);
        if (dl < 1e-3f || fl < 1e-3f) return false;
        const float dot = (dx * eye_fwd.x + dy * eye_fwd.y) / (dl * fl);
        return dot > min_dot;
    }

    static bool angle_within_cap(const StepIn& in, const V3& look_pt, const BandSpec& spec,
                                 bool stage_b, bool stair_exit_open_los = false) noexcept {
        const float vh = std::sqrt(in.bot_vel.x * in.bot_vel.x + in.bot_vel.y * in.bot_vel.y);
        if (vh < kMoveDirMinUps) return true;  // standing / nearly stationary: no movement angle cap
        const float dx = look_pt.x - in.eye.x;
        const float dy = look_pt.y - in.eye.y;
        const float dl = std::sqrt(dx * dx + dy * dy);
        if (dl < 1e-3f) return true;
        const float cos_a = (in.bot_vel.x * dx + in.bot_vel.y * dy) / (vh * dl);

        if (in.sprinting) {
#ifdef MUTANT_SPRINT_STUTTER_ANGLE
            return true;
#else
            const float min_cos = std::cos(kSprintAngleCapDeg * botedge::kDegToRad);
            return cos_a >= min_cos;
#endif
        }

#ifdef MUTANT_STAIR_BACKPEDAL_ANGLE
        (void)spec;
        (void)stage_b;
        (void)stair_exit_open_los;
        return true;
#else
        const bool stairs = in.on_stairs ||
            std::fabs(in.bot_vel.z) > kStairDzU ||
            (in.has_corner && std::fabs(in.corner.z - in.origin.z) > kStairDzU);
        float cap_deg = stairs ? spec.stair_angle_deg : spec.flat_angle_deg;
        if (stairs && stair_exit_open_los) {
            cap_deg = stage_b ? kStairExitStageBCapDeg : kStairExitAngleCapDeg;
        } else if (stage_b && cap_deg > kStageBWalkCapDeg) {
            cap_deg = kStageBWalkCapDeg;
        }
        const float min_cos = std::cos(cap_deg * botedge::kDegToRad);
        return cos_a >= min_cos;
#endif
    }

    template <class ExpectedFn>
    void consider_candidate(int bot, const StepIn& in, Band band, const BandSpec& spec, const Slot& q,
                            std::uint64_t key, CueSource src, std::uint8_t zone_id, std::int32_t cue_ms,
                            const V3& aim_feet, bool allow_vel, const V3& vel, std::int32_t delay_ms,
                            float conf, Candidate& best) const noexcept {
        (void)bot;
        if (!botedge::finite(aim_feet)) return;
        const std::int32_t age_ms = in.now_ms - cue_ms;
        if (age_ms < delay_ms) return;
        const std::int32_t win_ms = memory_window_ms(src, band, in.one_life_mode);
        if (age_ms > win_ms) return;

#ifdef MUTANT_IGNORES_SAME_ZONE
        if (zone_id != kNoZone && zone_id == in.my_zone) return;
#endif

        if (is_cleared(q, key, cue_ms)) return;

        const std::int32_t stage_a_ms = (win_ms * kStageAPercent) / 100;
        const bool stage_b = (age_ms > stage_a_ms);
        if (stage_b && q.glanced_key == key && q.glanced_cue_ms == cue_ms) return;

        const bool on_route = zone_on_route(zone_id, in);
        const float dist_u = botedge::flat_dist(in.origin, aim_feet);
        const float off_cap = (spec.max_off_route_u < kOffRouteHardCapU) ? spec.max_off_route_u : kOffRouteHardCapU;
        float max_dist = on_route ? spec.max_on_route_u : off_cap;
        if (in.skill_sheet_on) {
            const botskill::CommsSkillParams comms = botskill::comms_skill_params(in.game_sense, in.unfair_override, in.calm_feet);
            if (src == CueSource::kTeamCallout) {
                max_dist = on_route ? comms.callout_max_dist_u : std::min(off_cap, comms.callout_max_dist_u);
            } else if (src == CueSource::kLoudShot || src == CueSource::kBuddyDeath) {
                max_dist = on_route ? std::max(spec.max_on_route_u, comms.audio_reach_u)
                                    : std::min(off_cap, comms.audio_reach_u);
            }
        }
        if (dist_u > max_dist) return;

        const float recency = 1.0f - (static_cast<float>(age_ms) / static_cast<float>(win_ms));
        const float prox = 1.0f - (dist_u / (max_dist + 1.0f));
        float score = source_base_weight(src) * (0.65f + 0.35f * conf) + 0.55f * recency + 0.30f * prox;
        if (on_route) score += 0.25f;
        if (stage_b) score -= 0.25f;
        if (q.has_active && q.active_key == key && (in.now_ms - q.locked_ms) <= kStickyMs) {
            score += kStickyBonus;
        }

        if (!best.valid || score > best.score) {
            best.valid = true;
            best.key = key;
            best.cue_ms = cue_ms;
            best.source = src;
            best.zone_id = zone_id;
            best.aim_feet = aim_feet;
            best.allow_vanish_vel = allow_vel;
            best.cue_vel = vel;
            best.stage_b = stage_b;
            best.score = score;
        }
    }

    template <class ExpectedFn>
    void select_best_candidate(int bot, int ctx, const StepIn& in, const ThreatCueRing* ring,
                               Band band, const BandSpec& spec, const Slot& q,
                               ExpectedFn&& expected_fn, Candidate& best) const {
        const botskill::CommsSkillParams comms = botskill::comms_skill_params(in.game_sense, in.unfair_override, in.calm_feet);
        // 1. Admitted Sightings (own eyes + teammate/human callouts)
        if (in.sightings && in.sighting_count > 0u) {
            for (std::size_t i = 0u; i < in.sighting_count; ++i) {
                const SightingCue& s = in.sightings[i];
                if (s.enemy_ent < 0 || s.seen_ms < 0) continue;
                const bool own_eyes = (s.observer_ent == bot);
                // In FFA (!teambased), never consume another bot's sighting callout!
                if (!in.teambased && !own_eyes) continue;
                // Pub-lobby comms: Rookie/Casual disable teammate callouts; Regular+ enforce tier proximity cap.
                if (!own_eyes && in.skill_sheet_on) {
                    if (!comms.allow_team_callouts) continue;
                    if (botedge::flat_dist(in.origin, s.pin_feet) > comms.callout_max_dist_u) continue;
                }

                const CueSource src = own_eyes ? CueSource::kOwnEyes : CueSource::kTeamCallout;
                const std::int32_t delay = own_eyes
                    ? 0
                    : (in.skill_sheet_on
                           ? per_bot_comms_delay_range_ms(bot, s.seen_ms, s.enemy_ent,
                                                          comms.callout_delay_min_ms, comms.callout_delay_max_ms)
                           : per_bot_comms_delay_ms(bot, s.seen_ms, s.enemy_ent));
                const float t_blur_min = in.skill_sheet_on ? comms.callout_blur_min_u : kTeamBlurMinU;
                const float t_blur_max = in.skill_sheet_on ? comms.callout_blur_max_u : kTeamBlurMaxU;
                const V3 aim_feet = own_eyes
                    ? s.pin_feet
                    : apply_per_bot_blur(s.pin_feet, bot, s.seen_ms,
                                         static_cast<std::uint32_t>(s.enemy_ent * 97 + 13),
                                         t_blur_min, t_blur_max);
#ifdef MUTANT_TEAMMATE_USES_EXACT_VEL
                const bool allow_vel = s.has_pin_vel;
                const V3 vel = s.pin_vel;
#else
                const bool allow_vel = own_eyes && s.has_pin_vel;
                const V3 vel = allow_vel ? s.pin_vel : V3{};
#endif
                consider_candidate<ExpectedFn>(
                    bot, in, band, spec, q,
                    make_sighting_key(s.enemy_ent), src, s.zone_id, s.seen_ms,
                    aim_feet, allow_vel, vel, delay, 1.0f, best);
            }
        }

        // 2. Per-Context ThreatCueRing (Loud Gunfire, UAV/Radar, Buddy Death Skull, Hurt Bearing)
        if (ring) {
            const auto& arr = ring->cues(ctx);
            for (std::size_t i = 0u; i < kRingSlots; ++i) {
                const RingCue& r = arr[i];
                if (!r.active) continue;
                // Auto-invalidate if the team cleared the cue's true zone (expected_enemies < 0.08)
                if (r.zone_id != kNoZone) {
                    const float exp = static_cast<float>(expected_fn(ctx, r.zone_id));
                    if (exp < kMinExpectedEnemies) continue;
                }
                const CueSource src = ring_to_source(r.kind);
                if (in.skill_sheet_on &&
                    (r.kind == RingCueKind::kLoudShot || r.kind == RingCueKind::kBuddyDeath)) {
                    if (botedge::flat_dist(in.origin, r.true_pos) > comms.audio_reach_u) continue;
                }
                const std::int32_t delay = per_bot_audio_stagger_ms(bot, r.cue_ms, src);
                V3 aim_feet = r.true_pos;
                if (r.kind == RingCueKind::kLoudShot) {
                    const float sb_min = in.skill_sheet_on ? comms.shot_blur_min_u : kShotBlurMinU;
                    const float sb_max = in.skill_sheet_on ? comms.shot_blur_max_u : kShotBlurMaxU;
                    aim_feet = apply_per_bot_blur(r.true_pos, bot, r.cue_ms,
                                                  static_cast<std::uint32_t>(i * 131 + 7),
                                                  sb_min, sb_max);
                } else if (in.skill_sheet_on && r.kind == RingCueKind::kBuddyDeath) {
                    aim_feet = apply_per_bot_blur(r.true_pos, bot, r.cue_ms,
                                                  static_cast<std::uint32_t>(i * 193 + 29),
                                                  comms.shot_blur_min_u * 0.50f, comms.shot_blur_max_u * 0.50f);
                }
                consider_candidate<ExpectedFn>(
                    bot, in, band, spec, q,
                    make_ring_key(r.kind, r.true_pos), src, r.zone_id, r.cue_ms,
                    aim_feet, false, V3{}, delay, r.conf, best);
            }
        }
    }

    std::array<Slot, kMaxBots> slots_{};
};

}  // namespace botpush
