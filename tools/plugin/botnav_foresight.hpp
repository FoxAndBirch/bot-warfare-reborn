#pragma once
#include "hal/game_traits.hpp"
// botnav_foresight.hpp -- Stage A: 6-Slot LocalThreatSlate & Dual-Distance Route Foresight
// .
//
// Pure engine-free C++20, zero Windows/IW5 headers, zero heap allocations, pure LF.
// Strictly gated behind bots_foresight (default 0 in C+; 100% bit-identical to.1c when off).
//
// ZERO DUPLICATION:
//   - Replaces the 4 1-slot personal cue buffers (hear_look, near_miss, g_dmg_alert, lost_sight) when enabled
//     and outputs directly into existing botnav_attention.hpp (P0 / P1 / P4).
//   - Direct-spot empty confirmation (0.7 s) reuses botnav_push_clear.hpp clear semantics.
//   - Selective doorway utility (25-35%) routes strictly through botnav_tactical_utility.hpp
//     (respecting untouchable 12 s zone / 4 s team FlashLockoutState).
//   - Dual-distance 300 u / 140 u look-ahead walks already-planned route vertices with ZERO new runtime raycasts.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botforesight {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr int kMaxSlateSlots = 6;
constexpr std::uint8_t kNoZone = 0xFFu;
constexpr std::uint16_t kWalkUnreachable = 0xFFFFu;

// LocalThreatSlate constants
constexpr float kMergeDistU = 140.0f;               // 3.5 m merge radius
constexpr float kFootstepLatchRadiusU = 120.0f;     // per-slot footstep latch radius (no 5 Hz radar tracking)
constexpr float kMergeMaxDzU = 72.0f;
constexpr std::int32_t kMaxDuelPauseMs = 4000;      // <= 4.0 s wall-clock duel-pause cap
constexpr std::int32_t kDirectSpotClearMs = 700;    // 0.7 s empty-spot confirmation
constexpr float kSwitchHysteresisMult = 1.15f;      // +15% anti-ping-pong switch hysteresis
constexpr float kPostKillTransferMinScore = 65.0f;  // Threat #2 score needed for 120-180 ms kill_tail transfer
constexpr float kBuddyKillRadiusU = 590.0f;         // 15 m buddy-kill discount radius
constexpr float kBuddyKillDiscountFactor = 0.25f;   // 75% score discount
constexpr std::int32_t kBuddyKillGlanceMs = 350;    // ~0.35 s safety glance on Veteran/Elite/Unc
constexpr std::int32_t kTtlHighPriorityMs = 9000;   // 8-10 s smooth decay for damage/whiz/vanished
constexpr std::int32_t kTtlAudioMs = 6500;          // 6.5 s smooth decay for footsteps/gunfire
constexpr float kMinLiveScore = 8.0f;

// Dual-distance horizon constants (0 runtime raycasts)
constexpr float kFarHorizonU = 300.0f;              // ~1.5 s: sprint-drop + 2-front sandwich ONLY
constexpr float kNearHorizonU = 140.0f;             // ~0.7 s: Pre-ADS + interior pie + readiness pause
constexpr float kFarSprintDropMinScore = 45.0f;
constexpr float kFarVanishedDropMinScore = 35.0f;
constexpr float kSandwichFrontMinScore = 45.0f;
constexpr float kSandwichFlankMinScore = 65.0f;
constexpr float kBuddyTradeRadiusU = 394.0f;        // 10 m ahead engaged buddy
constexpr std::int32_t kSandwichIsolateMaxMs = 1400; // hard cap <= 1.2-1.5 s
constexpr std::int32_t kSandwichCooldownMs = 5000;   // >= 5 s per-bot cooldown
constexpr float kNearPreAdsMinScore = 45.0f;
constexpr float kNearPreAdsRegularMinScore = 55.0f;
constexpr float kReadinessHotMinScore = 55.0f;
constexpr std::int32_t kReadinessPauseRegMs = 800;  // hard cap <= 0.8 s (Regular/Hardened)
constexpr std::int32_t kReadinessPauseVetMs = 1200; // hard cap <= 1.2 s (Veteran/Elite/Unc)
constexpr std::int32_t kReadinessCooldownMs = 5000; // >= 5 s per-bot cooldown (covers IW5 5 s regen)
constexpr int kReadinessCriticalHp = 40;
constexpr int kReadinessLowMagRounds = 2;

// Archetype IDs (matching botutil::ArchetypeId / botbrain::Archetype)
constexpr std::uint8_t kArchRusher = 0u;
constexpr std::uint8_t kArchDemolitionist = 4u;
constexpr std::uint8_t kArchTeamPlayer = 8u;
constexpr std::uint8_t kArchRifleman = 13u;
constexpr std::uint8_t kArchLurker = 14u;
constexpr std::uint8_t kArchPointman = 15u;
constexpr std::uint8_t kArchMarksman = 17u;

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite3(const V3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float flat_dist_sq(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

inline float flat_dist(const V3& a, const V3& b) noexcept {
    return std::sqrt(flat_dist_sq(a, b));
}

inline float clampf(float v, float lo, float hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// 3-band skill scaling (Rookie-Casual / Regular-Hardened / Veteran-Elite-Unc)
struct SkillConfig {
    int max_slots = 6;
    bool fast_post_kill_transfer = false;
    std::int32_t post_kill_confirm_ms = 0;      // 0 = off, ~240 Regular, 120-180 Vet/Elite/Unc
    bool buddy_kill_full_clear = true;          // true = Rookie..Regular; false = Vet/Elite/Unc 0.35 s glance
    std::int32_t buddy_kill_glance_ms = 0;
    bool far_horizon_on = false;                // 300 u sprint-drop + 2-front sandwich
    bool near_threshold_on = false;             // 140 u Pre-ADS + doorway memory
    bool reload_pause_on = false;               // mid-reload / <=2 rounds doorframe pause
    bool hp_pause_on = false;                   // HP < 40 regenerating doorframe pause
    std::int32_t readiness_pause_max_ms = 800;
    bool selective_util_on = false;             // 25-35% selective utility via botnav_tactical_utility
};

inline SkillConfig skill_config_for(float game_sense, bool is_unc) noexcept {
    SkillConfig c{};
#ifdef FORESIGHT_MUTANT_ROOKIE_GETS_FULL_FORESIGHT
    (void)game_sense;
    (void)is_unc;
    c.max_slots = kMaxSlateSlots;
    c.fast_post_kill_transfer = true;
    c.post_kill_confirm_ms = 120;
    c.buddy_kill_full_clear = false;
    c.buddy_kill_glance_ms = kBuddyKillGlanceMs;
    c.far_horizon_on = true;
    c.near_threshold_on = true;
    c.reload_pause_on = true;
    c.hp_pause_on = true;
    c.readiness_pause_max_ms = kReadinessPauseVetMs;
    c.selective_util_on = true;
    return c;
#else
    if (!is_unc && game_sense < 40.0f) {
        // Rookie (10) - Casual (25): 1-2 slots, no fast post-kill transfer, 0 u threshold foresight
        c.max_slots = (game_sense >= 20.0f) ? 2 : 1;
        c.fast_post_kill_transfer = false;
        c.post_kill_confirm_ms = 0;
        c.buddy_kill_full_clear = true;
        c.buddy_kill_glance_ms = 0;
        c.far_horizon_on = false;
        c.near_threshold_on = false;
        c.reload_pause_on = false;
        c.hp_pause_on = false;
        c.readiness_pause_max_ms = 0;
        c.selective_util_on = false;
        return c;
    }
    if (!is_unc && game_sense < 64.0f) {
        // Regular (50) - Hardened: 4 slots, ~240 ms confirm, full buddy-kill clear, light 140 u + reload pause
        c.max_slots = 4;
        c.fast_post_kill_transfer = true;
        c.post_kill_confirm_ms = 240;
        c.buddy_kill_full_clear = true;
        c.buddy_kill_glance_ms = 0;
        c.far_horizon_on = false;
        c.near_threshold_on = true;
        c.reload_pause_on = true;
        c.hp_pause_on = false;
        c.readiness_pause_max_ms = kReadinessPauseRegMs;
        c.selective_util_on = false;
        return c;
    }
    // Veteran (66) - Elite (82) - Legend (95) - Unc (95): full 6 slots, 120-180 ms transfer, full 300/140 u foresight
    c.max_slots = kMaxSlateSlots;
    c.fast_post_kill_transfer = true;
    const float t = clampf((game_sense - 66.0f) / 29.0f, 0.0f, 1.0f);
    c.post_kill_confirm_ms = static_cast<std::int32_t>(180.0f - 60.0f * t + 0.5f);  // 180 -> 120 ms
    if (c.post_kill_confirm_ms < 120) c.post_kill_confirm_ms = 120;
    if (c.post_kill_confirm_ms > 180) c.post_kill_confirm_ms = 180;
    c.buddy_kill_full_clear = false;
    c.buddy_kill_glance_ms = kBuddyKillGlanceMs;
    c.far_horizon_on = true;
    c.near_threshold_on = true;
    c.reload_pause_on = true;
    c.hp_pause_on = true;
    c.readiness_pause_max_ms = kReadinessPauseVetMs;
    c.selective_util_on = true;
    return c;
#endif
}

enum class ThreatKind : std::uint8_t {
    kNone     = 0u,
    kDamage   = 1u,  // Directional combat hit on ME -> P0
    kWhiz     = 2u,  // Near-miss bullet whiz past my lane -> P1
    kVanished = 3u,  // Vanished in doorway or orient_only glimpse -> P4 / interior pie
    kFootstep = 4u,  // Personal own-ear footsteps -> P1
    kGunfire  = 5u,  // Local gunshot / adjacent teammate hit -> P1
};

constexpr std::uint8_t kFlagActive          = 1u << 0;
constexpr std::uint8_t kFlagDirectedAtMe    = 1u << 1;
constexpr std::uint8_t kFlagDirectLos       = 1u << 2;
constexpr std::uint8_t kFlagBuddyDiscounted = 1u << 3;
constexpr std::uint8_t kFlagOrientGlimpse   = 1u << 4;
constexpr std::uint8_t kFlagKnownCamper     = 1u << 5;
constexpr std::uint8_t kFlagAudioRefreshed  = 1u << 6;  // WS3.1: kVanished refreshed by audio >300 ms after vanish
constexpr std::uint8_t kFlagAllyHit         = 1u << 7;  // Teammate-hit alert track (preserved through merge)

constexpr std::int16_t kNoRawZ = -32768;  // sentinel: raw_z_i unset -> fall back to pos.z

inline std::int16_t pack_vel_i16(float v) noexcept {
    const float c = clampf(v, -30000.0f, 30000.0f);
    return static_cast<std::int16_t>(c);
}

inline std::int16_t pack_raw_z_i16(float z) noexcept {
    if (!std::isfinite(z)) return kNoRawZ;
    const float c = clampf(z, -32767.0f, 32767.0f);
    return static_cast<std::int16_t>(std::lround(c));
}

inline std::int8_t pack_subject_ent(std::int16_t ent) noexcept {
    return (ent >= 0 && ent <= 127) ? static_cast<std::int8_t>(ent) : static_cast<std::int8_t>(-1);
}

struct ThreatTrack {
    V3            pos{};
    float         raw_x = 0.0f;
    float         raw_y = 0.0f;
    std::int32_t  last_seen_ms = 0;
    std::int32_t  damage_blur_ms = -100000;   // hit-time stamp protecting kDamage blurred pos for 1600 ms
    std::int32_t  vanished_ms = -100000;      // WS3.1: stamped ONLY on kVanished sight-loss cues
    std::int32_t  audio_refresh_ms = -100000; // WS3.1: stamped on fresh audio/damage/whiz refresh
    float         base_score = 0.0f;
    float         score = 0.0f;
    std::int16_t  vel_x_i = 0;
    std::int16_t  vel_y_i = 0;
    std::int16_t  pause_used_ms = 0;
    std::int16_t  raw_z_i = kNoRawZ;          // packed raw source Z (kNoRawZ = unset -> fall back to pos.z)
    std::int16_t  clear_seen_ms = 0;
    std::int16_t  buddy_glance_ms = 0;
    std::uint16_t audio_rel = 0u;             // WS3: footstep/gunshot loudness rel (0 = unspecified)
    std::uint8_t  latch_seq = 0u;
    std::int8_t   subject_ent = -1;
    std::uint8_t  zone_id = kNoZone;
    std::uint8_t  portal_zone = kNoZone;
    ThreatKind    kind = ThreatKind::kNone;
    std::uint8_t  flags = 0u;
};

static_assert(sizeof(ThreatTrack) <= 64u, "Keep ThreatTrack compact (<= 1 cache line, ~384 B/bot)");

inline bool track_has_raw_pos(const ThreatTrack& t) noexcept {
    return (t.raw_z_i != kNoRawZ) || (t.raw_x != 0.0f) || (t.raw_y != 0.0f);
}

inline V3 track_raw_pos(const ThreatTrack& t) noexcept {
    if (!track_has_raw_pos(t)) return t.pos;
    const float rz = (t.raw_z_i != kNoRawZ) ? static_cast<float>(t.raw_z_i) : t.pos.z;
    return V3{t.raw_x, t.raw_y, rz};
}

struct ThreatCueIn {
    ThreatKind   kind = ThreatKind::kNone;
    V3           pos{};
    bool         has_raw_pos = false;
    V3           raw_pos{};  // optional unblurred source pos for raw-to-raw 120 u footstep latching & ally-hit victim pos
    float        vel_x = 0.0f;
    float        vel_y = 0.0f;
    std::int16_t subject_ent = -1;
    std::uint8_t zone_id = kNoZone;
    std::uint8_t portal_zone = kNoZone;
    bool         directed_at_me = false;
    bool         direct_los = false;
    bool         orient_glimpse = false;
    bool         known_camper = false;
    bool         is_ally_hit = false;
    bool         preserve_ally_bearing = false; // keep active <500 ms kFlagAllyHit glance_pt when death skull merges
    bool         preserve_damage_blur = false;  // block kFootstep/kGunfire from overwriting kDamage pos within 1600 ms
    float        base_score = 0.0f;  // 0 -> auto default for ThreatKind
    std::uint16_t audio_rel = 0u;    // footstep/gunshot loudness rel (0 = unspecified)
};

inline float default_base_score(ThreatKind k, bool directed, bool orient_glimpse) noexcept {
    switch (k) {
        case ThreatKind::kDamage:   return 95.0f;
        case ThreatKind::kWhiz:     return 82.0f;
        case ThreatKind::kVanished: return orient_glimpse ? 70.0f : 78.0f;
        case ThreatKind::kFootstep: return directed ? 68.0f : 60.0f;
        case ThreatKind::kGunfire:  return directed ? 62.0f : 48.0f;
        case ThreatKind::kNone:
        default:                    return 0.0f;
    }
}

inline std::int32_t ttl_for_kind(ThreatKind k) noexcept {
    switch (k) {
        case ThreatKind::kDamage:
        case ThreatKind::kWhiz:
        case ThreatKind::kVanished: return kTtlHighPriorityMs;
        case ThreatKind::kFootstep:
        case ThreatKind::kGunfire:  return kTtlAudioMs;
        case ThreatKind::kNone:
        default:                    return 0;
    }
}

struct AllyInfo {
    V3   origin{};
    float fwd_x = 1.0f;
    float fwd_y = 0.0f;
    bool engaged = false;
};

// Result of 0-raycast walk along planned route vertices for 140 u (near) and 300 u (far).
struct RouteHorizons {
    bool         valid = false;
    V3           pos_140{};
    std::uint8_t zone_140 = kNoZone;
    V3           pos_300{};
    std::uint8_t zone_300 = kNoZone;
    bool         has_doorframe = false;
    V3           doorframe_pt{};
    float        dist_to_doorframe_u = 9999.0f;
    float        travel_dir_x = 0.0f;
    float        travel_dir_y = 0.0f;
    bool         has_travel_dir = false;
};

// Pure float walk along planned route vertices (0 pathfinding, 0 engine raycasts).
template <class ZoneOfPosFn>
inline RouteHorizons sample_route_horizons(const V3& origin, std::uint8_t my_zone,
                                           const V3* waypoints, std::size_t wp_count,
                                           ZoneOfPosFn&& zone_of_pos) noexcept {
    RouteHorizons h{};
    if (!waypoints || wp_count == 0u || !finite3(origin)) return h;
    h.valid = true;
    h.pos_140 = origin;
    h.pos_300 = origin;
    h.zone_140 = my_zone;
    h.zone_300 = my_zone;

    bool got_140 = false;
    bool got_300 = false;
    float accum = 0.0f;
    V3 prev = origin;
    float prev_dx = 0.0f, prev_dy = 0.0f;
    bool has_prev_dir = false;

    for (std::size_t i = 0u; i < wp_count && i < 12u; ++i) {
        const V3& cur = waypoints[i];
        if (!finite3(cur)) break;
        const float dx = cur.x - prev.x;
        const float dy = cur.y - prev.y;
        const float dz = cur.z - prev.z;
        const float seg = std::sqrt(dx * dx + dy * dy);
        if (seg < 1.0f) {
            prev = cur;
            continue;
        }
        const float ux = dx / seg;
        const float uy = dy / seg;
        if (!h.has_travel_dir) {
            h.has_travel_dir = true;
            h.travel_dir_x = ux;
            h.travel_dir_y = uy;
        }
        // Corner detection within <= 160 u along path
        if (!h.has_doorframe && has_prev_dir && accum <= 160.0f) {
            const float turn_cos = prev_dx * ux + prev_dy * uy;
            if (turn_cos < 0.85f) {
                h.has_doorframe = true;
                h.doorframe_pt = prev;
                h.dist_to_doorframe_u = accum;
            }
        }
        if (!got_140 && (accum + seg) >= kNearHorizonU) {
            const float t = clampf((kNearHorizonU - accum) / seg, 0.0f, 1.0f);
            h.pos_140 = V3{prev.x + dx * t, prev.y + dy * t, prev.z + dz * t};
            got_140 = true;
        }
        if (!got_300 && (accum + seg) >= kFarHorizonU) {
            const float t = clampf((kFarHorizonU - accum) / seg, 0.0f, 1.0f);
            h.pos_300 = V3{prev.x + dx * t, prev.y + dy * t, prev.z + dz * t};
            got_300 = true;
        }
        accum += seg;
        prev = cur;
        prev_dx = ux;
        prev_dy = uy;
        has_prev_dir = true;
        if (got_300) break;
    }
    if (!got_140) h.pos_140 = prev;
    if (!got_300) h.pos_300 = prev;
    h.zone_140 = zone_of_pos(h.pos_140);
    h.zone_300 = zone_of_pos(h.pos_300);

    // Zone boundary crossing within near horizon also marks a revealing doorframe/threshold
    if (!h.has_doorframe && h.zone_140 != kNoZone && my_zone != kNoZone && h.zone_140 != my_zone) {
        h.has_doorframe = true;
        h.doorframe_pt = h.pos_140;
        h.dist_to_doorframe_u = std::min(accum, kNearHorizonU);
    }
    return h;
}

struct StepIn {
    std::int32_t now_ms = 0;
    bool         alive = false;
    bool         remote = false;
    bool         has_target = false;
    bool         target_visible = false;
    int          target_ent = -1;
    std::int32_t target_no_trace_ms = 0;  // >400 ms lost-target window lets P0/whiz override lost.look
    bool         kill_tail_active = false;
    bool         evading_hazard = false;
    bool         vantage_active = false;
    bool         melee_rush = false;
    bool         plant_defuse = false;
    bool         pause_exempt = false;    // ladder/mantle, !on_ground, LinkActive, urgent goal, etc.
    bool         weapon_allows_ads = true;
    bool         is_reloading = false;
    bool         is_sniper = false;
    bool         is_shotgun = false;
    bool         is_launcher = false;
    bool         is_riotshield = false;
    int          clip_ammo = 30;
    int          stock_ammo = 90;
    int          health = 100;
    bool         took_recent_hit_250ms = false;
    bool         is_sd_mode = false;
    bool         outnumbered = false;
    std::uint8_t archetype_id = kArchRifleman;
    bool         is_unc = false;
    float        game_sense = 50.0f;
    V3           origin{};
    V3           eye{};
    float        eye_fwd_x = 1.0f;
    float        eye_fwd_y = 0.0f;
    float        eye_fwd3_x = 0.0f;
    float        eye_fwd3_y = 0.0f;
    float        eye_fwd3_z = 0.0f;
    bool         front_cone_gate_on = false;
    std::uint8_t my_zone = kNoZone;
    const AllyInfo* allies = nullptr;
    std::size_t  ally_count = 0u;
    RouteHorizons horizons{};
    bool         push_clear_cleared_spot = false;
    V3           push_clear_spot{};
    bool         direct_spot_clear = false;  // caller verified clear sight to primary threat (0 extra traces if reused)
    bool         moving_in_transit = false;
    float        vel_x = 0.0f;
    float        vel_y = 0.0f;
    float        close_rel_scale = 1.0f;  // bothear::effective_close_rel_scale (0.80x holders .. 1.25x rushers)
};

enum class AttnChannel : std::uint8_t {
    kNone = 0u,
    kP0Damage = 1u,
    kP1Ear = 2u,
    kP4Corner = 3u,
};

struct StepOut {
    // AttentionFocus feed (P0/P1/P4)
    AttnChannel  attn_channel = AttnChannel::kNone;
    ThreatKind   focus_kind = ThreatKind::kNone;
    std::uint8_t focus_zone = kNoZone;
    V3           focus_pt{};
    V3           focus_raw_pos{};              // Honest unprojected raw source pos (victim_pos for ally-hit)
    bool         has_focus_raw_pos = false;    // True when focus_raw_pos came from stored raw coords
    bool         want_pre_ads = false;
    bool         has_near_doorframe_pt = false;
    V3           near_doorframe_pt{};
    bool         override_lost_look = false;   // P0/whiz/audio-refreshed overrides lost.look when !target_visible && no_trace>400
    float        top_score = 0.0f;
    int          active_slots = 0;
    std::uint32_t focus_change_seq = 0u;       // WS3.1: monotonic bump on track switch, fresh audio/dmg/whiz refresh, or >96 u shift
    std::int32_t focus_age_ms = 0;             // WS3.1: ms since winning focus track was last updated
    std::int16_t focus_subject_ent = -1;       // WS3.1: subject_ent of winning focus track
    bool         focus_audio_refreshed = false;// WS3.1: true when kVanished was refreshed by fresh audio <= 2000 ms
    bool         focus_is_ally_hit = false;    // true when winning track carries kFlagAllyHit
    std::uint16_t focus_audio_rel = 0u;        // WS3: winning track loudness rel (0 = unspecified)
    bool         close_footstep_sprint_drop = false;  // WS3: fresh close footstep (rel >= 150, <1.5 s) -> drop sprint

    // 120-180 ms human post-kill transfer
    bool         compress_kill_tail = false;
    std::int32_t kill_tail_confirm_ms = 0;
    bool         has_compress_threat_pt = false;
    V3           compress_threat_pt{};

    // Dual-distance immediate foresight outputs
    bool         drop_sprint = false;          // 300 u far horizon careful pace
    bool         sandwich_isolate = false;     // 300 u 2-front isolate hold (<= 1.4 s hard cap)
    bool         sandwich_buddy_trade = false; // 300 u buddy trade swing + whip
    bool         near_pre_ads = false;         // 140 u doorframe Pre-ADS
    bool         readiness_pause = false;      // 140 u reload / <=2 rounds / HP<40 pause (<= 0.8-1.2 s)
    bool         want_selective_util = false;  // 140 u vanished-room selective utility request -> botnav_tactical_utility
    V3           util_target_pt{};
    std::uint8_t util_target_zone = kNoZone;
};

struct Counters {
    std::uint64_t cues_added = 0u;
    std::uint64_t cues_merged = 0u;
    std::uint64_t cues_evicted = 0u;
    std::uint64_t post_kill_transfers = 0u;
    std::uint64_t sprint_drops = 0u;
    std::uint64_t sandwich_isolates = 0u;
    std::uint64_t sandwich_trades = 0u;
    std::uint64_t near_pre_ads = 0u;
    std::uint64_t readiness_pauses = 0u;
    std::uint64_t util_requests = 0u;
    std::uint64_t spot_clears = 0u;
    std::uint64_t buddy_discounts = 0u;
};

class Table {
public:
    void clear(int bot) noexcept {
        if (bot < 0 || bot >= kMaxBots) return;
        bots_[static_cast<std::size_t>(bot)] = BotState{};
    }

    void clear_all() noexcept {
        for (int b = 0; b < kMaxBots; ++b) clear(b);
    }

    int active_count(int bot) const noexcept {
        if (bot < 0 || bot >= kMaxBots) return 0;
        int n = 0;
        for (const auto& t : bots_[static_cast<std::size_t>(bot)].tracks) {
            if ((t.flags & kFlagActive) != 0u) ++n;
        }
        return n;
    }

    // Read-only per-slot footstep blur seed: stays constant while raw source stays within 120 u, increments on re-latch.
    std::uint32_t footstep_blur_seed(int bot, std::int16_t subject_ent, const V3& raw_pos,
                                     std::uint8_t zone_id, std::uint8_t portal_zone,
                                     const SkillConfig& cfg) const noexcept {
        if (bot < 0 || bot >= kMaxBots || !finite3(raw_pos)) return 1u;
        const int cap = (cfg.max_slots < 1) ? 1 : ((cfg.max_slots > kMaxSlateSlots) ? kMaxSlateSlots : cfg.max_slots);
        const BotState& bs = bots_[static_cast<std::size_t>(bot)];
        for (int i = 0; i < cap; ++i) {
            const ThreatTrack& t = bs.tracks[static_cast<std::size_t>(i)];
            if ((t.flags & kFlagActive) == 0u) continue;
            const float rdx = t.raw_x - raw_pos.x;
            const float rdy = t.raw_y - raw_pos.y;
            const float raw_d2 = rdx * rdx + rdy * rdy;
            const bool same_ent = (subject_ent >= 0 && t.subject_ent == subject_ent);
            const bool near_pos = ((raw_d2 <= (kMergeDistU * kMergeDistU)) ||
                                   (flat_dist_sq(t.pos, raw_pos) <= (kMergeDistU * kMergeDistU))) &&
                                  (std::fabs(t.pos.z - raw_pos.z) <= kMergeMaxDzU);
            const bool same_portal = (portal_zone != kNoZone && t.portal_zone == portal_zone &&
                                      zone_id != kNoZone && t.zone_id == zone_id);
            if (same_ent || near_pos || same_portal) {
                const std::uint32_t cur = (t.latch_seq > 0u) ? t.latch_seq : 1u;
#ifdef FORESIGHT_MUTANT_BLUR_SEED_USES_BLURRED_POS
                const float latch_d2 = flat_dist_sq(t.pos, raw_pos);
#else
                const float latch_d2 = raw_d2;
#endif
                if (t.kind == ThreatKind::kFootstep &&
                    latch_d2 > (kFootstepLatchRadiusU * kFootstepLatchRadiusU)) {
                    return cur + 1u;
                }
                return cur;
            }
        }
        return 1u;
    }

    // Record/merge a personal local threat cue into the 6-slot slate.
    void note_threat(bool on, int bot, const ThreatCueIn& cue, std::int32_t now_ms,
                     const SkillConfig& cfg, Counters& c) noexcept {
#ifndef FORESIGHT_MUTANT_ACTS_WHEN_OFF
        if (!on) return;
#else
        (void)on;
#endif
        if (bot < 0 || bot >= kMaxBots || cue.kind == ThreatKind::kNone || !finite3(cue.pos)) return;
        const int cap = (cfg.max_slots < 1) ? 1 : ((cfg.max_slots > kMaxSlateSlots) ? kMaxSlateSlots : cfg.max_slots);
        BotState& bs = bots_[static_cast<std::size_t>(bot)];

        const float in_base = (cue.base_score > 0.0f)
                                  ? clampf(cue.base_score, 10.0f, 100.0f)
                                  : default_base_score(cue.kind, cue.directed_at_me, cue.orient_glimpse);
        const V3 in_raw = (cue.has_raw_pos && finite3(cue.raw_pos)) ? cue.raw_pos : cue.pos;

        // 1. Merge within 140 u (3.5 m), matching subject_ent, or same doorway portal
        int merge_idx = -1;
#ifndef FORESIGHT_MUTANT_NO_MERGE_140U
        for (int i = 0; i < cap; ++i) {
            const ThreatTrack& t = bs.tracks[static_cast<std::size_t>(i)];
            if ((t.flags & kFlagActive) == 0u) continue;
            const float mrdx = t.raw_x - in_raw.x;
            const float mrdy = t.raw_y - in_raw.y;
            const float t_raw_z = (t.raw_z_i != kNoRawZ) ? static_cast<float>(t.raw_z_i) : t.pos.z;
            const bool same_ent = (cue.subject_ent >= 0 && t.subject_ent == cue.subject_ent);
            const bool near_raw =
                (mrdx * mrdx + mrdy * mrdy <= (kMergeDistU * kMergeDistU)) &&
#ifdef FORESIGHT_MUTANT_NO_RAW_Z_MERGE
                (std::fabs(t.pos.z - cue.pos.z) <= kMergeMaxDzU);
            (void)t_raw_z;
#else
                (std::fabs(t_raw_z - in_raw.z) <= kMergeMaxDzU);
#endif
            const bool near_blur =
                (flat_dist_sq(t.pos, cue.pos) <= (kMergeDistU * kMergeDistU)) &&
                (std::fabs(t.pos.z - cue.pos.z) <= kMergeMaxDzU);
            const bool near_pos = near_raw || near_blur;
            const bool same_portal = (cue.portal_zone != kNoZone && t.portal_zone == cue.portal_zone &&
                                      cue.zone_id != kNoZone && t.zone_id == cue.zone_id);
            if (same_ent || near_pos || same_portal) {
                merge_idx = i;
                break;
            }
        }
#endif
        if (merge_idx >= 0) {
            ThreatTrack& t = bs.tracks[static_cast<std::size_t>(merge_idx)];
            // Never rewind last_seen_ms/pos backward or inflate score on an older out-of-order cue_ms.
            if (now_ms < t.last_seen_ms) {
                return;
            }
            const bool keep_dmg_pos =
                cue.preserve_damage_blur &&
                (t.kind == ThreatKind::kDamage) &&
                (cue.kind == ThreatKind::kFootstep || cue.kind == ThreatKind::kGunfire) &&
                (now_ms >= t.damage_blur_ms) && ((now_ms - t.damage_blur_ms) <= 1600);
            bool keep_ally_bearing = false;
#ifndef FORESIGHT_MUTANT_SKULL_OVERWRITES_ALLY_BEARING
            keep_ally_bearing =
                cue.preserve_ally_bearing &&
                ((t.flags & kFlagAllyHit) != 0u) &&
                (now_ms >= t.last_seen_ms) && ((now_ms - t.last_seen_ms) <= 500);
#endif
            const bool newly_directed = cue.directed_at_me && ((t.flags & kFlagDirectedAtMe) == 0u);
            const float rdx = t.raw_x - in_raw.x;
            const float rdy = t.raw_y - in_raw.y;
#ifdef FORESIGHT_MUTANT_BLUR_SEED_USES_BLURRED_POS
            const float latch_d2 = flat_dist_sq(t.pos, cue.pos);
            (void)rdx;
            (void)rdy;
#else
            const float latch_d2 = rdx * rdx + rdy * rdy;
#endif
#ifdef FORESIGHT_MUTANT_NO_FOOTSTEP_LATCH_120U
            (void)newly_directed;
            (void)latch_d2;
            const bool latch_footstep = false;
#else
            const bool latch_footstep =
                (t.kind == ThreatKind::kFootstep) && (cue.kind == ThreatKind::kFootstep) &&
                (latch_d2 <= (kFootstepLatchRadiusU * kFootstepLatchRadiusU)) &&
                (in_base < t.base_score * 1.15f) && !newly_directed;
#endif
#ifndef FORESIGHT_MUTANT_AUDIO_ERASES_DMG_BLUR
            if (!keep_dmg_pos && !latch_footstep && !keep_ally_bearing) {
                t.pos = cue.pos;
                t.raw_x = in_raw.x;
                t.raw_y = in_raw.y;
                t.raw_z_i = (cue.has_raw_pos && finite3(cue.raw_pos)) ? pack_raw_z_i16(cue.raw_pos.z) : kNoRawZ;
                if (cue.kind == ThreatKind::kFootstep) {
                    t.latch_seq = (t.latch_seq < 255u) ? static_cast<std::uint8_t>(t.latch_seq + 1u)
                                                       : static_cast<std::uint8_t>(1u);
                }
            } else if (keep_ally_bearing && cue.has_raw_pos && finite3(cue.raw_pos)) {
                t.raw_x = in_raw.x;
                t.raw_y = in_raw.y;
                t.raw_z_i = pack_raw_z_i16(cue.raw_pos.z);
            }
#else
            (void)keep_dmg_pos;
            if (!latch_footstep && !keep_ally_bearing) {
                t.pos = cue.pos;
                t.raw_x = in_raw.x;
                t.raw_y = in_raw.y;
                t.raw_z_i = (cue.has_raw_pos && finite3(cue.raw_pos)) ? pack_raw_z_i16(cue.raw_pos.z) : kNoRawZ;
                if (cue.kind == ThreatKind::kFootstep) {
                    t.latch_seq = (t.latch_seq < 255u) ? static_cast<std::uint8_t>(t.latch_seq + 1u)
                                                       : static_cast<std::uint8_t>(1u);
                }
            }
#endif
            if (cue.kind == ThreatKind::kDamage) {
                t.damage_blur_ms = now_ms;
                t.audio_refresh_ms = now_ms;
            } else if (cue.kind == ThreatKind::kVanished) {
                t.vanished_ms = now_ms;
                t.flags &= static_cast<std::uint8_t>(~kFlagAudioRefreshed);
            } else if (t.kind == ThreatKind::kVanished &&
                       (cue.kind == ThreatKind::kGunfire || cue.kind == ThreatKind::kFootstep) &&
                       (now_ms - t.vanished_ms) > 300) {
                // WS3.1 (Sanctuary Altar fix): fresh audio >300 ms after vanish clears stale velocity,
                // updates position/zone, and stamps kFlagAudioRefreshed so step() routes via kP1Ear!
                t.vel_x_i = 0;
                t.vel_y_i = 0;
                t.flags |= kFlagAudioRefreshed;
                t.audio_refresh_ms = now_ms;
            } else if (cue.kind == ThreatKind::kWhiz ||
                       (!latch_footstep &&
                        (cue.kind == ThreatKind::kGunfire || cue.kind == ThreatKind::kFootstep))) {
                t.audio_refresh_ms = now_ms;
            }
            if (cue.vel_x * cue.vel_x + cue.vel_y * cue.vel_y > 1.0f || cue.kind == ThreatKind::kVanished) {
                t.vel_x_i = pack_vel_i16(cue.vel_x);
                t.vel_y_i = pack_vel_i16(cue.vel_y);
            }
            t.last_seen_ms = now_ms;
            t.pause_used_ms = 0;
            t.clear_seen_ms = 0;
            t.buddy_glance_ms = 0;
            if (cue.audio_rel > 0u) {
                if (latch_footstep) {
                    if (cue.audio_rel > t.audio_rel) t.audio_rel = cue.audio_rel;
                } else {
                    t.audio_rel = cue.audio_rel;
                }
            }
            if (cue.subject_ent >= 0) t.subject_ent = pack_subject_ent(cue.subject_ent);
            if (!latch_footstep && !keep_ally_bearing && cue.zone_id != kNoZone) t.zone_id = cue.zone_id;
            if (cue.portal_zone != kNoZone) t.portal_zone = cue.portal_zone;
            // Higher-severity kind wins (kDamage < kWhiz < kVanished < kFootstep < kGunfire)
            if (static_cast<std::uint8_t>(cue.kind) < static_cast<std::uint8_t>(t.kind)) {
                t.kind = cue.kind;
            }
            if (cue.directed_at_me) t.flags |= kFlagDirectedAtMe;
            if (cue.direct_los) t.flags |= kFlagDirectLos;
            if (cue.known_camper) t.flags |= kFlagKnownCamper;
            if (cue.is_ally_hit) {
                t.flags |= kFlagAllyHit;
            } else if (cue.kind == ThreatKind::kDamage || cue.kind == ThreatKind::kWhiz) {
                t.flags &= static_cast<std::uint8_t>(~kFlagAllyHit);
            }
            if (!cue.orient_glimpse) t.flags &= static_cast<std::uint8_t>(~kFlagOrientGlimpse);
            t.flags &= static_cast<std::uint8_t>(~kFlagBuddyDiscounted);
            t.base_score = clampf(std::max(t.base_score, in_base) + 4.0f, 10.0f, 100.0f);
            t.score = std::max(t.score, t.base_score);
            ++c.cues_merged;
            return;
        }

        // 2. Empty slot or evict lowest-scored slot
        int dst = -1;
        for (int i = 0; i < cap; ++i) {
            if ((bs.tracks[static_cast<std::size_t>(i)].flags & kFlagActive) == 0u) {
                dst = i;
                break;
            }
        }
        if (dst < 0) {
            float worst = 1e9f;
            int worst_i = 0;
            for (int i = 0; i < cap; ++i) {
                const float sc = bs.tracks[static_cast<std::size_t>(i)].score;
                if (sc < worst) {
                    worst = sc;
                    worst_i = i;
                }
            }
            if (in_base < worst) return;  // Keep higher-priority slate tracks intact
            dst = worst_i;
            ++c.cues_evicted;
            if (bs.primary_idx == dst) bs.primary_idx = -1;
        }

        ThreatTrack nt{};
        nt.pos = cue.pos;
        nt.raw_x = in_raw.x;
        nt.raw_y = in_raw.y;
        nt.raw_z_i = (cue.has_raw_pos && finite3(cue.raw_pos)) ? pack_raw_z_i16(cue.raw_pos.z) : kNoRawZ;
        nt.vel_x_i = pack_vel_i16(cue.vel_x);
        nt.vel_y_i = pack_vel_i16(cue.vel_y);
        nt.last_seen_ms = now_ms;
        nt.damage_blur_ms = (cue.kind == ThreatKind::kDamage) ? now_ms : -100000;
        nt.vanished_ms = (cue.kind == ThreatKind::kVanished) ? now_ms : -100000;
        nt.audio_refresh_ms = (cue.kind == ThreatKind::kDamage || cue.kind == ThreatKind::kWhiz ||
                               cue.kind == ThreatKind::kGunfire || cue.kind == ThreatKind::kFootstep)
                                  ? now_ms
                                  : -100000;
        nt.pause_used_ms = 0;
        nt.base_score = in_base;
        nt.score = in_base;
        nt.latch_seq = 1u;
        nt.subject_ent = pack_subject_ent(cue.subject_ent);
        nt.audio_rel = cue.audio_rel;
        nt.zone_id = cue.zone_id;
        nt.portal_zone = cue.portal_zone;
        nt.kind = cue.kind;
        nt.flags = kFlagActive;
        if (cue.directed_at_me) nt.flags |= kFlagDirectedAtMe;
        if (cue.direct_los) nt.flags |= kFlagDirectLos;
        if (cue.orient_glimpse) nt.flags |= kFlagOrientGlimpse;
        if (cue.known_camper) nt.flags |= kFlagKnownCamper;
        if (cue.is_ally_hit) nt.flags |= kFlagAllyHit;
        bs.tracks[static_cast<std::size_t>(dst)] = nt;
        ++c.cues_added;
    }

    // Buddy-kill 75% discount: full clear on Regular & below, 0.35 s safety glance on Veteran/Elite/Unc.
    // Also clears orphan anonymous kWhiz tracks aligned with or near the dead victim so 1v1 kills keep full kill_tail.
    void on_enemy_death(bool on, int bot, int victim_ent, const V3& victim_pos,
                        const AllyInfo* allies, std::size_t ally_count,
                        const SkillConfig& cfg, Counters& c,
                        const V3& bot_origin = V3{}, bool has_bot_origin = false) noexcept {
        if (!on || bot < 0 || bot >= kMaxBots) return;
        BotState& bs = bots_[static_cast<std::size_t>(bot)];
        bool ally_near_kill = false;
        if (allies && ally_count > 0u && finite3(victim_pos)) {
            for (std::size_t a = 0u; a < ally_count; ++a) {
                if (flat_dist_sq(allies[a].origin, victim_pos) <= (kBuddyKillRadiusU * kBuddyKillRadiusU)) {
                    ally_near_kill = true;
                    break;
                }
            }
        }
        for (int i = 0; i < kMaxSlateSlots; ++i) {
            ThreatTrack& t = bs.tracks[static_cast<std::size_t>(i)];
            if ((t.flags & kFlagActive) == 0u) continue;
            if (victim_ent >= 0 && t.subject_ent == victim_ent) {
                t = ThreatTrack{};
                if (bs.primary_idx == i) bs.primary_idx = -1;
                continue;
            }
#ifndef FORESIGHT_MUTANT_DEATH_KEEPS_OWN_WHIZ
            if (has_bot_origin && t.kind == ThreatKind::kWhiz && t.subject_ent < 0 &&
                finite3(bot_origin) && finite3(victim_pos)) {
                const bool near_victim =
                    (flat_dist_sq(t.pos, victim_pos) <= (kMergeDistU * kMergeDistU)) &&
                    (std::fabs(t.pos.z - victim_pos.z) <= 110.0f);
                bool aligned_ray = false;
                const float vx = victim_pos.x - bot_origin.x;
                const float vy = victim_pos.y - bot_origin.y;
                const float tx = t.pos.x - bot_origin.x;
                const float ty = t.pos.y - bot_origin.y;
                const float vlen = std::sqrt(vx * vx + vy * vy);
                const float tlen = std::sqrt(tx * tx + ty * ty);
                if (vlen > 1.0f && tlen > 1.0f) {
                    const float cos2d = (vx * tx + vy * ty) / (vlen * tlen);
                    aligned_ray = (cos2d >= 0.94f);
                }
                if (near_victim || aligned_ray) {
                    t = ThreatTrack{};
                    if (bs.primary_idx == i) bs.primary_idx = -1;
                    continue;
                }
            }
#else
            (void)bot_origin;
            (void)has_bot_origin;
#endif
            if (ally_near_kill && finite3(victim_pos) &&
                flat_dist_sq(t.pos, victim_pos) <= (kBuddyKillRadiusU * kBuddyKillRadiusU) &&
                std::fabs(t.pos.z - victim_pos.z) <= 110.0f) {
#ifndef FORESIGHT_MUTANT_NO_BUDDY_KILL_DISCOUNT
                ++c.buddy_discounts;
                if (cfg.buddy_kill_full_clear) {
                    t = ThreatTrack{};
                    if (bs.primary_idx == i) bs.primary_idx = -1;
                } else {
                    t.base_score *= kBuddyKillDiscountFactor;
                    t.score *= kBuddyKillDiscountFactor;
                    t.flags |= kFlagBuddyDiscounted;
                    t.buddy_glance_ms = static_cast<std::int16_t>(cfg.buddy_kill_glance_ms);
                }
#else
                (void)cfg;
                (void)c;
#endif
            }
        }
    }

    // Main 50 ms step: ranks slate, checks 0.7 s empty clear, post-kill transfer, and 300 u / 140 u foresight.
    template <class WalkTimeFn, class VisFracFn>
    StepOut step(bool on, int bot, const StepIn& in,
                 WalkTimeFn&& walk_time_ds, VisFracFn&& vis_frac, Counters& c) noexcept {
        StepOut out{};
        if (bot < 0 || bot >= kMaxBots) return out;
        BotState& bs = bots_[static_cast<std::size_t>(bot)];
#ifndef FORESIGHT_MUTANT_ACTS_WHEN_OFF
        if (!on) return out;
#else
        (void)on;
#endif
        if (!in.alive || in.remote) {
            clear(bot);
            return out;
        }
        const SkillConfig cfg = skill_config_for(in.game_sense, in.is_unc);
        std::int32_t dt_ms = (bs.last_step_ms > 0 && in.now_ms >= bs.last_step_ms) ? (in.now_ms - bs.last_step_ms) : 50;
        if (dt_ms < 0 || dt_ms > 500) dt_ms = 50;
        bs.last_step_ms = in.now_ms;

        // 1. Score & decay all active slate tracks (4-factor Time-to-Kill-ME + <=4.0 s duel-pause cap)
        bool has_tdir = in.horizons.has_travel_dir;
        float tdir_x = in.horizons.travel_dir_x;
        float tdir_y = in.horizons.travel_dir_y;
        if (!has_tdir) {
            const float vlen = std::sqrt(in.vel_x * in.vel_x + in.vel_y * in.vel_y);
            if (vlen >= 45.0f) {
                has_tdir = true;
                tdir_x = in.vel_x / vlen;
                tdir_y = in.vel_y / vlen;
            }
        }
        const bool engaged = in.has_target && in.target_visible;
        int best_idx = -1;
        float best_eff_score = -1.0f;
        int focus_idx = -1;
        float focus_eff_score = -1.0f;
        int best_stale_preempt_idx = -1;
        float best_stale_preempt_score = -1.0f;
        int best_non_target_idx = -1;
        float best_non_target_score = -1.0f;
        V3 best_non_target_pt{};
        const float len3 = std::sqrt(
            in.eye_fwd3_x * in.eye_fwd3_x + in.eye_fwd3_y * in.eye_fwd3_y + in.eye_fwd3_z * in.eye_fwd3_z);
        float ef_x = 1.0f;
        float ef_y = 0.0f;
        float ef_z = 0.0f;
        if (len3 > 1e-4f) {
            ef_x = in.eye_fwd3_x / len3;
            ef_y = in.eye_fwd3_y / len3;
            ef_z = in.eye_fwd3_z / len3;
        } else {
            const float len2 = std::sqrt(in.eye_fwd_x * in.eye_fwd_x + in.eye_fwd_y * in.eye_fwd_y);
            if (len2 > 1e-4f) {
                ef_x = in.eye_fwd_x / len2;
                ef_y = in.eye_fwd_y / len2;
            }
        }
        int active_n = 0;

        for (int i = 0; i < kMaxSlateSlots; ++i) {
            ThreatTrack& t = bs.tracks[static_cast<std::size_t>(i)];
            if ((t.flags & kFlagActive) == 0u) continue;
            if (i >= cfg.max_slots) {
                t = ThreatTrack{};
                continue;
            }
            // Clear if push_clear confirmed this exact spot empty
            if (in.push_clear_cleared_spot && finite3(in.push_clear_spot) &&
                flat_dist_sq(t.pos, in.push_clear_spot) <= (kMergeDistU * kMergeDistU)) {
                t = ThreatTrack{};
                if (bs.primary_idx == i) bs.primary_idx = -1;
                ++c.spot_clears;
                continue;
            }
            // Buddy-kill safety glance timer (350 ms on Veteran/Elite/Unc)
            if ((t.flags & kFlagBuddyDiscounted) != 0u) {
                if (in.has_target || t.buddy_glance_ms <= 0) {
                    t = ThreatTrack{};
                    if (bs.primary_idx == i) bs.primary_idx = -1;
                    continue;
                }
                t.buddy_glance_ms = static_cast<std::int16_t>(std::max<int>(0, t.buddy_glance_ms - dt_ms));
            }
            // Direct-spot 0.7 s empty clear confirmation when bot looks directly at spot & sees nobody
            if (!in.has_target && !in.kill_tail_active && i == bs.primary_idx && in.direct_spot_clear) {
                const float dx = t.pos.x - in.eye.x;
                const float dy = t.pos.y - in.eye.y;
                const float dl = std::sqrt(dx * dx + dy * dy);
                const float fwd_dot = (dl > 1.0f) ? ((dx * in.eye_fwd_x + dy * in.eye_fwd_y) / dl) : 1.0f;
                if (fwd_dot >= 0.85f || dl <= 96.0f) {
                    t.clear_seen_ms = static_cast<std::int16_t>(std::min<int>(3000, t.clear_seen_ms + dt_ms));
#ifndef FORESIGHT_MUTANT_NO_07S_SPOT_CLEAR
                    if (t.clear_seen_ms >= kDirectSpotClearMs) {
                        t = ThreatTrack{};
                        bs.primary_idx = -1;
                        ++c.spot_clears;
                        continue;
                    }
#endif
                }
            }

            // Duel-pause cap (<= 4.0 s wall-clock while engaged with another target)
            const bool other_target_duel = engaged && (t.subject_ent < 0 || t.subject_ent != in.target_ent);
            if (other_target_duel) {
#ifdef FORESIGHT_MUTANT_UNLIMITED_DUEL_PAUSE
                t.pause_used_ms = static_cast<std::int16_t>(
                    std::min<std::int32_t>(30000, static_cast<std::int32_t>(t.pause_used_ms) + dt_ms));
#else
                if (t.pause_used_ms < kMaxDuelPauseMs) {
                    t.pause_used_ms = static_cast<std::int16_t>(
                        std::min<std::int32_t>(kMaxDuelPauseMs, static_cast<std::int32_t>(t.pause_used_ms) + dt_ms));
                }
#endif
            }
            const std::int32_t raw_age = (in.now_ms >= t.last_seen_ms) ? (in.now_ms - t.last_seen_ms) : 0;
            const std::int32_t eff_age = std::max<std::int32_t>(0, raw_age - static_cast<std::int32_t>(t.pause_used_ms));
            const std::int32_t ttl = ttl_for_kind(t.kind);
            if (ttl <= 0 || eff_age >= ttl) {
                t = ThreatTrack{};
                if (bs.primary_idx == i) bs.primary_idx = -1;
                continue;
            }

            // Factor 1: Directed at ME >> ambient
            const float dir_m = ((t.flags & kFlagDirectedAtMe) != 0u) ? 1.00f : 0.78f;

            // Factor 2: True reachability (.btz walk_time_ds + LOS/vis_frac) >> other floor/wall
            float reach_m = 1.0f;
            const std::uint16_t wds = (in.my_zone != kNoZone && t.zone_id != kNoZone)
                                          ? static_cast<std::uint16_t>(walk_time_ds(in.my_zone, t.zone_id))
                                          : kWalkUnreachable;
            const float vf = (in.my_zone != kNoZone && t.zone_id != kNoZone)
                                 ? static_cast<float>(vis_frac(in.my_zone, t.zone_id))
                                 : 0.0f;
            const bool direct_los = ((t.flags & kFlagDirectLos) != 0u) || (vf >= 0.45f) || (wds == 0u);
#ifndef FORESIGHT_MUTANT_IGNORES_REACHABILITY
            if (direct_los) {
                reach_m = 1.08f;
            } else if (wds <= 15u) {
                reach_m = 1.00f;
            } else if (wds <= 35u) {
                reach_m = 0.78f;
            } else {
                reach_m = 0.35f;  // Far / other floor behind concrete & stairs
            }
            if (std::fabs(t.pos.z - in.origin.z) > 110.0f && vf < 0.15f && (t.flags & kFlagDirectLos) == 0u) {
                reach_m = std::min(reach_m, 0.35f);
            }
#else
            (void)direct_los;
            (void)wds;
            (void)vf;
#endif
            // Factor 3: Unguarded flank >> teammate-covered
            int allies_covering = 0;
            if (in.allies && in.ally_count > 0u) {
                for (std::size_t a = 0u; a < in.ally_count; ++a) {
                    const float adx = t.pos.x - in.allies[a].origin.x;
                    const float ady = t.pos.y - in.allies[a].origin.y;
                    const float ad = std::sqrt(adx * adx + ady * ady);
                    if (ad <= 450.0f && ad > 1.0f) {
                        const float adot = (adx * in.allies[a].fwd_x + ady * in.allies[a].fwd_y) / ad;
                        if (adot >= 0.65f) ++allies_covering;
                    }
                }
            }
            const float bdx = t.pos.x - in.origin.x;
            const float bdy = t.pos.y - in.origin.y;
            const float bd = std::sqrt(bdx * bdx + bdy * bdy);
            const float bdot = (bd > 1.0f) ? ((bdx * in.eye_fwd_x + bdy * in.eye_fwd_y) / bd) : 1.0f;
            float cover_m = 1.0f;
            if (allies_covering == 0) {
                cover_m = (bdot < 0.25f) ? 1.12f : 1.00f;  // unguarded flank boost
            } else if (allies_covering == 1) {
                cover_m = 0.85f;
            } else {
                cover_m = 0.65f;  // 2+ living allies watching
            }

            // Factor 4: Smooth linear decay
            const float decay_m = clampf(1.0f - static_cast<float>(eff_age) / static_cast<float>(ttl), 0.0f, 1.0f);
            t.score = clampf(t.base_score * dir_m * reach_m * cover_m * decay_m, 0.0f, 100.0f);
            if (t.score < kMinLiveScore) {
                t = ThreatTrack{};
                if (bs.primary_idx == i) bs.primary_idx = -1;
                continue;
            }
            ++active_n;

            // +15% switch hysteresis for current primary (kDamage always preempts)
#ifdef FORESIGHT_MUTANT_NO_HYSTERESIS
            const float eff_sc = t.score;
#else
            const float eff_sc = (i == bs.primary_idx && t.kind != ThreatKind::kDamage)
                                     ? (t.score * kSwitchHysteresisMult)
                                     : t.score;
#endif
            const float rank_sc = (t.kind == ThreatKind::kDamage) ? (eff_sc + 12.0f) : eff_sc;
            if (rank_sc > best_eff_score) {
                best_eff_score = rank_sc;
                best_idx = i;
            }
            const float rx = track_has_raw_pos(t) ? t.raw_x : t.pos.x;
            const float ry = track_has_raw_pos(t) ? t.raw_y : t.pos.y;
            const float rdx = rx - in.origin.x;
            const float rdy = ry - in.origin.y;
            const float rd = std::sqrt(rdx * rdx + rdy * rdy);
            const float tdot = (has_tdir && rd > 1.0f) ? ((rdx * tdir_x + rdy * tdir_y) / rd) : 1.0f;
            bool skip_rear_focus = false;
#ifndef FORESIGHT_MUTANT_TRANSIT_STARES_BEHIND
            if (in.moving_in_transit && has_tdir && t.kind != ThreatKind::kDamage && rd > 1.0f) {
                bool whiz_exempt = false;
#ifndef FORESIGHT_MUTANT_REAR_WHIZ_DROPPED_PAST_500U
                whiz_exempt = (t.kind == ThreatKind::kWhiz && raw_age <= 1500);
#endif
                if (tdot < -0.1736f && (raw_age > 1500 || (!whiz_exempt && rd > 500.0f))) {
                    skip_rear_focus = true;
                }
            }
#endif
            if (!skip_rear_focus && rank_sc > focus_eff_score) {
                focus_eff_score = rank_sc;
                focus_idx = i;
            }
            if (!skip_rear_focus &&
                (t.kind == ThreatKind::kGunfire || ((t.flags & kFlagAllyHit) != 0u)) &&
                (t.subject_ent < 0 || t.subject_ent != in.target_ent) &&
                raw_age <= 1500 && t.score >= 28.0f &&
                (direct_los || wds <= 15u)) {
                if ((rdx * rdx + rdy * rdy) <= (720.0f * 720.0f) &&
                    t.score > best_stale_preempt_score) {
                    best_stale_preempt_score = t.score;
                    best_stale_preempt_idx = i;
                }
            }
            if ((!in.has_target || !in.target_visible) && !in.kill_tail_active && raw_age < 1500) {
                const bool close_step =
                    (t.kind == ThreatKind::kFootstep || ((t.flags & kFlagAudioRefreshed) != 0u)) &&
                    t.audio_rel >= 150u && bd <= 2000.0f;
                const bool fresh_whiz = (t.kind == ThreatKind::kWhiz);
                const bool combat_audio =
                    (t.kind == ThreatKind::kGunfire || ((t.flags & kFlagAllyHit) != 0u)) &&
                    (direct_los || wds <= 15u);
                const bool forward_cone = (!in.moving_in_transit || !has_tdir || tdot >= -0.1736f);
#ifdef FORESIGHT_MUTANT_REAR_MID_GUNFIRE_DROPS_SPRINT
                const bool close_or_mid_combat = combat_audio && (rd <= 650.0f);
                (void)forward_cone;
#else
                const bool close_or_mid_combat =
                    combat_audio && ((rd <= 450.0f) || (rd <= 650.0f && forward_cone));
#endif
                if (close_step || fresh_whiz || close_or_mid_combat) {
                    out.close_footstep_sprint_drop = true;
                }
            }
            if ((t.subject_ent < 0 || t.subject_ent != in.target_ent) &&
                t.score >= kPostKillTransferMinScore && t.score > best_non_target_score) {
                const V3 cand_pt{t.pos.x, t.pos.y, t.pos.z + 44.0f};
                bool cone_ok = true;
#ifndef FORESIGHT_MUTANT_COMPRESS_IGNORES_FRONT_CONE
                if (in.front_cone_gate_on) {
                    const float dx = cand_pt.x - in.eye.x;
                    const float dy = cand_pt.y - in.eye.y;
                    const float dz = cand_pt.z - in.eye.z;
                    const float d3 = std::sqrt(dx * dx + dy * dy + dz * dz);
                    const float dot3 = (d3 > 1e-4f) ? ((dx * ef_x + dy * ef_y + dz * ef_z) / d3) : 1.0f;
                    cone_ok = (dot3 > 0.90f);
                }
#else
                (void)ef_x;
                (void)ef_y;
                (void)ef_z;
#endif
                if (cone_ok) {
                    best_non_target_score = t.score;
                    best_non_target_idx = i;
                    best_non_target_pt = cand_pt;
                }
            }
        }

        bs.primary_idx = best_idx;
        out.active_slots = active_n;

        // 2. Post-kill human transfer (120-180 ms Vet/Elite/Unc, ~240 ms Reg/Hard, NEVER 0 ms!)
        if (in.kill_tail_active && cfg.fast_post_kill_transfer && best_non_target_idx >= 0 &&
            best_non_target_score >= kPostKillTransferMinScore) {
#ifdef FORESIGHT_MUTANT_ZERO_MS_SNAP
            out.compress_kill_tail = true;
            out.kill_tail_confirm_ms = 0;
#else
            out.compress_kill_tail = true;
            out.kill_tail_confirm_ms = cfg.post_kill_confirm_ms;
#endif
            out.has_compress_threat_pt = true;
            out.compress_threat_pt = best_non_target_pt;
            if (bs.last_transfer_ms != in.now_ms && (in.now_ms - bs.last_transfer_ms) > 250) {
                bs.last_transfer_ms = in.now_ms;
                ++c.post_kill_transfers;
            }
        }

        // Primary slate feed into AttentionFocus (P0/P1/P4) when not actively shooting a live target,
        // OR when !target_visible && target_no_trace_ms > 400 and a higher-ranked P0/whiz/audio-refreshed/flank
        // or stale-lost (>1000 ms) viable mid-range gunfire/ally-hit threat is live.
        if (focus_idx >= 0) {
            const bool lost_target_window = in.has_target && !in.target_visible && (in.target_no_trace_ms > 400);
            auto eval_track_preempt = [&](const ThreatTrack& tr, bool& out_fresh_ref) noexcept -> bool {
                out_fresh_ref = ((tr.flags & kFlagAudioRefreshed) != 0u) &&
                                (in.now_ms >= tr.audio_refresh_ms) &&
                                ((in.now_ms - tr.audio_refresh_ms) <= 2000);
                const float rel_scale = (in.close_rel_scale > 0.1f) ? in.close_rel_scale : 1.0f;
                const std::int32_t tr_age_ms = std::max<std::int32_t>(0, in.now_ms - tr.last_seen_ms);
                const bool footstep_has_rel = (tr.kind == ThreatKind::kFootstep && tr.audio_rel > 0u);
                const bool loud_footstep_preempt =
                    footstep_has_rel && (in.target_no_trace_ms > 800) && (tr_age_ms < 1500) &&
                    (static_cast<float>(tr.audio_rel) >= 200.0f * rel_scale);
                const bool other_flank_preempt =
                    !footstep_has_rel &&
                    ((tr.subject_ent < 0 || tr.subject_ent != in.target_ent) && tr.score >= 65.0f);
                const std::uint16_t tr_wds = (in.my_zone != kNoZone && tr.zone_id != kNoZone)
                                                 ? static_cast<std::uint16_t>(walk_time_ds(in.my_zone, tr.zone_id))
                                                 : kWalkUnreachable;
                const float tr_vf = (in.my_zone != kNoZone && tr.zone_id != kNoZone)
                                        ? static_cast<float>(vis_frac(in.my_zone, tr.zone_id))
                                        : 0.0f;
                const bool tr_direct_los = ((tr.flags & kFlagDirectLos) != 0u) || (tr_vf >= 0.45f) || (tr_wds == 0u);
                const float tr_rx = (tr.raw_x != 0.0f || tr.raw_y != 0.0f) ? tr.raw_x : tr.pos.x;
                const float tr_ry = (tr.raw_x != 0.0f || tr.raw_y != 0.0f) ? tr.raw_y : tr.pos.y;
                const float tr_rdx = tr_rx - in.origin.x;
                const float tr_rdy = tr_ry - in.origin.y;
                const bool tr_in_midrange = (tr_rdx * tr_rdx + tr_rdy * tr_rdy) <= (720.0f * 720.0f);
                const bool stale_midrange_preempt =
                    (in.target_no_trace_ms > 1000) &&
                    (tr.kind == ThreatKind::kGunfire || ((tr.flags & kFlagAllyHit) != 0u)) &&
                    (tr.subject_ent < 0 || tr.subject_ent != in.target_ent) &&
                    (tr_age_ms <= 1500) && (tr.score >= 28.0f) &&
                    (tr_direct_los || tr_wds <= 15u) &&
                    tr_in_midrange;
                return (tr.kind == ThreatKind::kDamage) || (tr.kind == ThreatKind::kWhiz) ||
                       out_fresh_ref || loud_footstep_preempt || other_flank_preempt || stale_midrange_preempt;
            };

            bool fresh_audio_refresh = false;
#ifdef FORESIGHT_MUTANT_LOST_WINDOW_IGNORES_P0
            (void)lost_target_window;
            (void)best_stale_preempt_idx;
            (void)eval_track_preempt;
            const bool lost_window_preempt = false;
#else
            bool lost_window_preempt = false;
            if (lost_target_window && !in.kill_tail_active) {
                lost_window_preempt = eval_track_preempt(bs.tracks[static_cast<std::size_t>(focus_idx)],
                                                         fresh_audio_refresh);
#ifndef FORESIGHT_MUTANT_VANISHED_DROWNS_STALE_PREEMPT
                if (!lost_window_preempt && in.target_no_trace_ms > 1000 && best_stale_preempt_idx >= 0) {
                    focus_idx = best_stale_preempt_idx;
                    lost_window_preempt = eval_track_preempt(bs.tracks[static_cast<std::size_t>(focus_idx)],
                                                             fresh_audio_refresh);
                }
#else
                (void)best_stale_preempt_idx;
#endif
            } else {
                const ThreatTrack& cur_top = bs.tracks[static_cast<std::size_t>(focus_idx)];
                fresh_audio_refresh = ((cur_top.flags & kFlagAudioRefreshed) != 0u) &&
                                      (in.now_ms >= cur_top.audio_refresh_ms) &&
                                      ((in.now_ms - cur_top.audio_refresh_ms) <= 2000);
            }
#endif
            const ThreatTrack& top = bs.tracks[static_cast<std::size_t>(focus_idx)];
            out.top_score = top.score;
            if ((!in.has_target && !in.kill_tail_active) || lost_window_preempt) {
                out.focus_kind = top.kind;
                out.focus_zone = top.zone_id;
                out.focus_pt = V3{top.pos.x, top.pos.y, top.pos.z + 44.0f};
                out.has_focus_raw_pos = track_has_raw_pos(top);
                out.focus_raw_pos = track_raw_pos(top);
                out.focus_age_ms = std::max<std::int32_t>(0, in.now_ms - top.last_seen_ms);
                out.focus_subject_ent = top.subject_ent;
                out.focus_audio_refreshed = fresh_audio_refresh;
                out.focus_is_ally_hit = ((top.flags & kFlagAllyHit) != 0u);
                out.focus_audio_rel = top.audio_rel;
                if (lost_window_preempt) out.override_lost_look = true;
                if (top.kind == ThreatKind::kDamage) {
                    out.attn_channel = AttnChannel::kP0Damage;
                    out.want_pre_ads = false;
                } else if (fresh_audio_refresh) {
#ifdef FORESIGHT_MUTANT_VANISHED_STAYS_P4
                    out.attn_channel = AttnChannel::kP4Corner;
                    out.want_pre_ads = in.weapon_allows_ads && (top.score >= kNearPreAdsMinScore);
#else
                    out.attn_channel = AttnChannel::kP1Ear;
                    out.want_pre_ads = in.weapon_allows_ads && (top.score >= 60.0f);
#endif
                } else if (top.kind == ThreatKind::kVanished) {
                    out.attn_channel = AttnChannel::kP4Corner;
                    out.want_pre_ads = in.weapon_allows_ads && (top.score >= kNearPreAdsMinScore);
                    // Vanished-in-doorway interior pie along last velocity vector
                    const float tvx = static_cast<float>(top.vel_x_i);
                    const float tvy = static_cast<float>(top.vel_y_i);
                    const float vsq = tvx * tvx + tvy * tvy;
                    if (vsq > 1600.0f) {  // >= 40 u/s
                        const float vlen = std::sqrt(vsq);
                        const float lead = std::min(80.0f, vlen * 0.45f);
                        out.focus_pt = V3{
                            top.pos.x + (tvx / vlen) * lead,
                            top.pos.y + (tvy / vlen) * lead,
                            top.pos.z + 46.0f,
                        };
                    }
                } else {
                    out.attn_channel = AttnChannel::kP1Ear;
                    out.want_pre_ads = in.weapon_allows_ads &&
                                       (top.kind == ThreatKind::kWhiz || top.score >= 60.0f);
                }
                const bool focus_changed =
                    !bs.has_last_focus ||
                    (focus_idx != bs.last_focus_idx) ||
                    (top.audio_refresh_ms != bs.last_focus_refresh_ms) ||
                    (flat_dist_sq(out.focus_pt, bs.last_focus_pt) > (96.0f * 96.0f));
                if (focus_changed) {
                    ++bs.focus_change_seq;
                    bs.has_last_focus = true;
                    bs.last_focus_idx = focus_idx;
                    bs.last_focus_refresh_ms = top.audio_refresh_ms;
                    bs.last_focus_pt = out.focus_pt;
                }
            }
        }
        out.focus_change_seq = bs.focus_change_seq;

        // 3. — Dual-Distance Immediate Route Foresight (300 u Far + 140 u Near, 0 raycasts!)
        if (!in.horizons.valid || active_n == 0) {
            bs.sandwich_start_ms = 0;
            bs.readiness_start_ms = 0;
            return out;
        }

        auto zone_exposes = [&](std::uint8_t z_from, const ThreatTrack& t, const V3& sample_pt) -> bool {
            if (z_from != kNoZone && t.zone_id != kNoZone) {
                if (z_from == t.zone_id) return true;
                if (static_cast<float>(vis_frac(z_from, t.zone_id)) >= 0.30f) return true;
                if (static_cast<std::uint16_t>(walk_time_ds(z_from, t.zone_id)) <= 8u) return true;
            }
            return (flat_dist_sq(sample_pt, t.pos) <= (320.0f * 320.0f)) &&
                   (std::fabs(sample_pt.z - t.pos.z) <= 72.0f);
        };

        // ---- 3A. Far Immediate Horizon (~300 u): Sprint-Drop + Tightened 2-Front Sandwich (Veteran/Elite/Unc)
        if (cfg.far_horizon_on && !in.has_target && !in.melee_rush) {
            int front_idx = -1;
            float front_score = 0.0f;
            int flank_idx = -1;
            float flank_score = 0.0f;

            for (int i = 0; i < cfg.max_slots; ++i) {
                const ThreatTrack& t = bs.tracks[static_cast<std::size_t>(i)];
                if ((t.flags & kFlagActive) == 0u) continue;
                const bool exp_300 = zone_exposes(in.horizons.zone_300, t, in.horizons.pos_300);
                if (exp_300 && (t.score >= kFarSprintDropMinScore ||
                                (t.kind == ThreatKind::kVanished && t.score >= kFarVanishedDropMinScore))) {
                    out.drop_sprint = true;
                }
                if (in.horizons.has_travel_dir) {
                    const float tdx = t.pos.x - in.origin.x;
                    const float tdy = t.pos.y - in.origin.y;
                    const float td = std::sqrt(tdx * tdx + tdy * tdy);
                    const float tdot = (td > 1.0f)
                                           ? ((tdx * in.horizons.travel_dir_x + tdy * in.horizons.travel_dir_y) / td)
                                           : 1.0f;
                    if (exp_300 && t.score >= kSandwichFrontMinScore && tdot >= 0.20f && t.score > front_score) {
                        front_score = t.score;
                        front_idx = i;
                    }
                    // Directly reachable Threat B behind/flank (never muffled sound behind concrete walls!)
                    const bool directly_reachable =
                        ((t.flags & kFlagDirectLos) != 0u) || (t.kind == ThreatKind::kDamage) ||
                        (t.kind == ThreatKind::kWhiz);
                    const std::uint16_t fwds = (in.my_zone != kNoZone && t.zone_id != kNoZone)
                                                   ? static_cast<std::uint16_t>(walk_time_ds(in.my_zone, t.zone_id))
                                                   : kWalkUnreachable;
                    if (directly_reachable && fwds <= 15u && t.score >= kSandwichFlankMinScore &&
                        tdot < 0.15f && t.score > flank_score) {
                        flank_score = t.score;
                        flank_idx = i;
                    }
                }
            }
            if (out.drop_sprint) ++c.sprint_drops;

            const bool can_pause_move =
#ifdef FORESIGHT_MUTANT_PAUSE_IGNORES_EXEMPT
                !in.kill_tail_active;
#else
                !in.evading_hazard && !in.vantage_active && !in.plant_defuse &&
                !in.kill_tail_active && !in.pause_exempt;
#endif
            if (front_idx >= 0 && flank_idx >= 0 && front_idx != flank_idx && can_pause_move) {
                // Check if an engaged living buddy is < 10 m ahead along travel dir
                bool engaged_buddy_ahead = false;
                if (in.allies && in.ally_count > 0u && in.horizons.has_travel_dir) {
                    for (std::size_t a = 0u; a < in.ally_count; ++a) {
                        if (!in.allies[a].engaged) continue;
                        const float adx = in.allies[a].origin.x - in.origin.x;
                        const float ady = in.allies[a].origin.y - in.origin.y;
                        const float ad = std::sqrt(adx * adx + ady * ady);
                        if (ad <= kBuddyTradeRadiusU && ad > 1.0f) {
                            const float adot = (adx * in.horizons.travel_dir_x + ady * in.horizons.travel_dir_y) / ad;
                            if (adot >= 0.35f) {
                                engaged_buddy_ahead = true;
                                break;
                            }
                        }
                    }
                }
                const bool trade_arch = (in.archetype_id == kArchPointman ||
                                         in.archetype_id == kArchRusher ||
                                         in.archetype_id == kArchTeamPlayer);
                if (trade_arch && engaged_buddy_ahead) {
                    // Buddy Trade + 120-180 ms whip: swing Threat A, keep Threat B hot on slate
                    out.sandwich_buddy_trade = true;
                    ++c.sandwich_trades;
                    bs.sandwich_start_ms = 0;
                } else if (in.now_ms >= bs.sandwich_cd_until_ms) {
                    // Isolate: hold short of Threat A and face Threat B, hard-capped <= 1.4 s!
                    if (bs.sandwich_start_ms == 0) bs.sandwich_start_ms = in.now_ms;
                    const std::int32_t held = in.now_ms - bs.sandwich_start_ms;
#ifdef FORESIGHT_MUTANT_SANDWICH_NO_CAP
                    const bool within_cap = true;
                    (void)held;
#else
                    const bool within_cap = (held >= 0 && held < kSandwichIsolateMaxMs);
#endif
                    if (within_cap) {
                        const ThreatTrack& tb = bs.tracks[static_cast<std::size_t>(flank_idx)];
                        out.sandwich_isolate = true;
                        out.attn_channel = (tb.kind == ThreatKind::kDamage) ? AttnChannel::kP0Damage : AttnChannel::kP1Ear;
                        out.focus_kind = tb.kind;
                        out.focus_zone = tb.zone_id;
                        out.focus_pt = V3{tb.pos.x, tb.pos.y, tb.pos.z + 44.0f};
                        out.want_pre_ads = in.weapon_allows_ads && (tb.kind != ThreatKind::kDamage);
                        ++c.sandwich_isolates;
                    } else {
                        bs.sandwich_start_ms = 0;
                        bs.sandwich_cd_until_ms = in.now_ms + kSandwichCooldownMs;
                    }
                }
            } else {
                if (bs.sandwich_start_ms != 0) {
                    bs.sandwich_start_ms = 0;
                    bs.sandwich_cd_until_ms = in.now_ms + kSandwichCooldownMs;
                }
            }
        } else {
            bs.sandwich_start_ms = 0;
        }

        // ---- 3B. Near Threshold Horizon (~140 u): Pre-ADS + Vanished Pie + Selective Utility + Readiness Pause
        if (cfg.near_threshold_on && !in.has_target && !in.kill_tail_active && !in.melee_rush &&
            in.horizons.has_doorframe && in.horizons.dist_to_doorframe_u <= 160.0f) {
            int near_idx = -1;
            float near_score = 0.0f;
            for (int i = 0; i < cfg.max_slots; ++i) {
                const ThreatTrack& t = bs.tracks[static_cast<std::size_t>(i)];
                if ((t.flags & kFlagActive) == 0u) continue;
                if (zone_exposes(in.horizons.zone_140, t, in.horizons.pos_140) && t.score > near_score) {
                    near_score = t.score;
                    near_idx = i;
                }
            }
            if (near_idx >= 0) {
                const ThreatTrack& nt = bs.tracks[static_cast<std::size_t>(near_idx)];
                const float pre_ads_floor = cfg.far_horizon_on ? kNearPreAdsMinScore : kNearPreAdsRegularMinScore;
                if (near_score >= pre_ads_floor && in.weapon_allows_ads && !out.sandwich_isolate) {
                    out.near_pre_ads = true;
                    out.want_pre_ads = true;
                    out.drop_sprint = true;
                    const V3 df_pt{in.horizons.doorframe_pt.x, in.horizons.doorframe_pt.y,
                                   in.horizons.doorframe_pt.z + 48.0f};
                    out.has_near_doorframe_pt = true;
                    out.near_doorframe_pt = df_pt;
                    if (out.attn_channel == AttnChannel::kNone || out.attn_channel == AttnChannel::kP4Corner) {
                        out.attn_channel = AttnChannel::kP4Corner;
                        out.focus_kind = nt.kind;
                        out.focus_zone = nt.zone_id;
                        if (nt.kind == ThreatKind::kVanished) {
                            const float nvx = static_cast<float>(nt.vel_x_i);
                            const float nvy = static_cast<float>(nt.vel_y_i);
                            const float vsq = nvx * nvx + nvy * nvy;
                            if (vsq > 1600.0f) {
                                const float vlen = std::sqrt(vsq);
                                const float lead = std::min(80.0f, vlen * 0.45f);
                                out.focus_pt = V3{
                                    nt.pos.x + (nvx / vlen) * lead,
                                    nt.pos.y + (nvy / vlen) * lead,
                                    nt.pos.z + 46.0f,
                                };
                            } else {
                                out.focus_pt = V3{nt.pos.x, nt.pos.y, nt.pos.z + 46.0f};
                            }
                        } else {
                            out.focus_pt = df_pt;
                        }
                    }
                    ++c.near_pre_ads;
                }

                // Selective utility request (25-35% on Demolition/Pointman/Unc for vanished/hot rooms,
                // routed strictly through botnav_tactical_utility.hpp FlashLockoutState!)
                if (cfg.selective_util_on && nt.kind == ThreatKind::kVanished && near_score >= kReadinessHotMinScore &&
                    !in.evading_hazard && !in.vantage_active && !in.plant_defuse) {
                    const bool util_arch = in.is_unc ||
                                           (in.archetype_id == kArchDemolitionist) ||
                                           (in.archetype_id == kArchPointman);
                    if (util_arch) {
                        float prob = 0.25f;
                        if (in.health < 70) prob += 0.04f;
                        if (in.outnumbered) prob += 0.03f;
                        if (in.is_sd_mode) prob += 0.03f;
                        if ((nt.flags & kFlagKnownCamper) != 0u) prob += 0.04f;
                        prob = clampf(prob, 0.25f, 0.35f);
                        std::uint32_t h = 2166136261u;
                        h = (h ^ static_cast<std::uint32_t>(bot + 13)) * 16777619u;
                        h = (h ^ static_cast<std::uint32_t>(nt.zone_id + 29)) * 16777619u;
                        h = (h ^ static_cast<std::uint32_t>(in.now_ms / 4000)) * 16777619u;
                        const float roll = static_cast<float>(h % 1000u) * 0.001f;
                        if (roll < prob) {
                            out.want_selective_util = true;
                            out.util_target_pt = nt.pos;
                            out.util_target_zone = nt.zone_id;
                            ++c.util_requests;
                        }
                    }
                }

                // Threshold Self-Readiness Pause: mid-reload, <=2 bullets (non-sniper/shotgun), or HP < 40 regen
                const bool low_mag = !in.is_sniper && !in.is_shotgun && !in.is_launcher && !in.is_riotshield &&
                                     in.clip_ammo <= kReadinessLowMagRounds && in.stock_ammo > 0;
                const bool reload_unready = cfg.reload_pause_on && (in.is_reloading || low_mag);
                const bool hp_unready = cfg.hp_pause_on && (in.health > 0 && in.health < kReadinessCriticalHp &&
                                                            !in.took_recent_hit_250ms);
                const bool can_tuck =
#ifdef FORESIGHT_MUTANT_PAUSE_IGNORES_EXEMPT
                    !out.sandwich_isolate && near_score >= kReadinessHotMinScore;
#else
                    !in.evading_hazard && !in.vantage_active && !in.plant_defuse && !in.pause_exempt &&
                    !out.sandwich_isolate && near_score >= kReadinessHotMinScore;
#endif
                if ((reload_unready || hp_unready) && can_tuck && in.now_ms >= bs.readiness_cd_until_ms) {
                    if (bs.readiness_start_ms == 0) bs.readiness_start_ms = in.now_ms;
                    const std::int32_t held = in.now_ms - bs.readiness_start_ms;
#ifdef FORESIGHT_MUTANT_READINESS_NO_CAP
                    const bool within_cap = true;
                    (void)held;
#else
                    const bool within_cap = (held >= 0 && held < cfg.readiness_pause_max_ms);
#endif
                    if (within_cap) {
                        out.readiness_pause = true;
                        out.drop_sprint = true;
                        ++c.readiness_pauses;
                    } else {
                        bs.readiness_start_ms = 0;
#ifdef FORESIGHT_MUTANT_READINESS_SHORT_COOLDOWN
                        bs.readiness_cd_until_ms = in.now_ms + 50;
#else
                        bs.readiness_cd_until_ms = in.now_ms + kReadinessCooldownMs;
#endif
                    }
                } else {
                    if (bs.readiness_start_ms != 0) {
                        bs.readiness_start_ms = 0;
#ifdef FORESIGHT_MUTANT_READINESS_SHORT_COOLDOWN
                        bs.readiness_cd_until_ms = in.now_ms + 50;
#else
                        bs.readiness_cd_until_ms = in.now_ms + kReadinessCooldownMs;
#endif
                    }
                }
            } else {
                bs.readiness_start_ms = 0;
            }
        } else {
            bs.readiness_start_ms = 0;
        }

        return out;
    }

private:
    struct BotState {
        std::array<ThreatTrack, static_cast<std::size_t>(kMaxSlateSlots)> tracks{};
        int primary_idx = -1;
        std::int32_t last_step_ms = 0;
        std::int32_t last_transfer_ms = -100000;
        std::int32_t sandwich_start_ms = 0;
        std::int32_t sandwich_cd_until_ms = 0;
        std::int32_t readiness_start_ms = 0;
        std::int32_t readiness_cd_until_ms = 0;
        std::uint32_t focus_change_seq = 0u;
        int last_focus_idx = -1;
        std::int32_t last_focus_refresh_ms = -100000;
        V3 last_focus_pt{};
        bool has_last_focus = false;
    };
    std::array<BotState, static_cast<std::size_t>(kMaxBots)> bots_{};
};

}  // namespace botforesight
