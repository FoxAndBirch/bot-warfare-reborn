#pragma once
#include "hal/game_traits.hpp"
// A bot looks toward the steps or the heartbeat blip it noticed itself (Fix 1).
//
// Pure logic, no engine calls, so hear_look_selftest.py can run it offline. botnav_belief_glue.inl includes it, calls
// note() when the script sends a cue and clears cues in its slot resets. botnav_body_glue.inl calls want_look() after
// the brain has chosen its look. bottickfix.dll does not include it.
//
// The rule is the old scripts' (_bot_look.gsc bot_look_memory, _bot_memory.gsc bot_look_mode and
// bot_intel_tip), with their default settings. Each bot keeps ONE cue of its own: where it heard or sensed
// something, already blurred by the script, never who it was. A newer cue replaces it, unless the old one is surer
// and under 4 s old. For 6 s and within 2000 units:
//   hold    standing still: keep looking there;
//   near    moving toward it (within about 60 degrees): look there, sprinting too;
//   glance  otherwise: 0.6 s in every 3 s, counted from the cue, never while sprinting;
//   path    on the spot (64 units), sprinting elsewhere or between glances: no look.
//
// It never overrides anything: no look if the bot is dead, in a remote, has a target or a kill-tail look, or if
// look_free is false (a script or the brain already set a look, or the hands are busy). The wall check is today's
// (is_look_clear_of_wall), stricter than the old rule. The switch (off by default) decides only whether a look is
// sent. Cues are kept and counted either way, so a run with it off shows what it would have done. The wall check
// runs only with it on, so compare the two runs on the "could" counts.
#include "botnav_archetype_style.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstdint>

namespace bothear {

// The same size as botnav::belief::kMaxEnts and botbody::kBotBodyMaxSlots; the glue asserts it.
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;

// The script's cue kinds (botnav::belief::CueKind): only these two are a bot's own noticing.
constexpr int kKindFootstep = 1;
constexpr int kKindHeartbeat = 5;

constexpr std::int32_t kMaxAgeMs = 6000;       // bots_look_intel_ms: a cue this old is gone
constexpr float kMaxDistU = 2000.0f;           // bots_look_intel_dist, in 3D
constexpr std::int32_t kSurerMs = 4000;        // a surer cue is kept this long against a weaker one
constexpr float kOnSpotU = 64.0f;              // flat
constexpr float kStandingUps = 20.0f;          // flat speed
constexpr float kApproachDot = 0.50f;          // bots_contact_approach_dot 50
constexpr std::int32_t kGlanceEveryMs = 3000;  // bots_contact_glance_every_ms
constexpr std::int32_t kGlanceMs = 600;        // bots_contact_glance_ms

// Noise Step 1: override a brain-held look on loud close footsteps.
constexpr std::int32_t kCloseMaxAgeMs = 1500;       // cue must be under 1.5 s old to start a close reaction
constexpr int kCloseGlanceRel = 150;                // rel 150..199 (* scale): 0.6 s glance, every 3 s
constexpr int kCloseTurnRel = 200;                  // rel >= 200 (* scale): up to 2.0 s turn, every 4 s
constexpr std::int32_t kCloseGlanceMs = 600;
constexpr std::int32_t kCloseTurnMs = 2000;
constexpr std::int32_t kCloseGlanceCdMs = 3000;
constexpr std::int32_t kCloseTurnCdMs = 4000;

// Noise v2 Sec 3.3 & 3.4: 5 Hz blur latch, zone fallback, and doorway pre-aim.
constexpr std::uint8_t kNoZone = 0xFFu;
constexpr std::uint16_t kWalkUnreachable = 0xFFFFu;
constexpr float kLatchRadiusU = 120.0f;
constexpr float kLatchLouderRatio = 1.35f;
constexpr float kMinLookClearDistU = 48.0f;
constexpr float kCoverEdgeMaxProbeU = 180.0f;
constexpr float kCoverEdgeAltarProbeU = 140.0f;
constexpr float kCoverEdgeAngleRad = 25.0f * (3.14159265358979323846f / 180.0f);
constexpr float kCoverEdgeWideAngleRad = 45.0f * (3.14159265358979323846f / 180.0f);
constexpr float kCoverEdgeAltarAngleRad = 65.0f * (3.14159265358979323846f / 180.0f);
constexpr std::int32_t kStaleLostSightMs = 800;

inline bool is_holder_archetype(std::uint8_t archetype) noexcept {
    // Camper(1), Sniper(2), Coward(9), Lurker(14), Corner Rat(18)
    switch (archetype) {
        case 1u: case 2u: case 9u: case 14u: case 18u: return true;
        default: return false;
    }
}

// Noise v2 Sec 3.5: sprint-drop rewrites pace_pref == 1 -> 2 (NEVER <= 2; 0=walk, 1=sprint, 2=careful gun-up).
inline int apply_sprint_drop_pace(int pace_pref, bool close_sound_active) noexcept {
    if (!close_sound_active) return pace_pref;
    return (pace_pref == 1) ? 2 : pace_pref;
}

// Personality multiplier on both close thresholds (noise.md:262-265; matches botbrain::ArchetypeId):
//   x0.80: Camper(1), Sniper(2), Coward(9), Lurker(14), Corner Rat(18)
//   x1.25: Rusher(0), Knife Rambo(5), Actual Bot(7), Streamer(11)
//   x1.00: everyone else
inline float close_rel_scale(std::uint8_t archetype) noexcept {
#ifdef HEARLOOK_MUTANT_CLOSE_IGNORES_PERSONALITY
    (void)archetype;
    return 1.0f;
#else
    switch (archetype) {
        case 1u: case 2u: case 9u: case 14u: case 18u: return 0.80f;
        case 0u: case 5u: case 7u: case 11u: return 1.25f;
        default: return 1.0f;
    }
#endif
}

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline float dist3(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Generic portal exit descriptor for doorway resolution (mirrors BtzExitDisk without requiring botnav_btz.hpp).
struct PortalExit {
    std::uint8_t to_zone = kNoZone;
    V3 center{};
    std::uint16_t travel_ds = 1u;
};

enum class ResolveKind : std::uint8_t {
    kBlocked   = 0u,
    kDirect    = 1u,
    kCoverEdge = 2u,
    kDoorway   = 3u,
};

struct ResolveOut {
    bool ok = false;
    ResolveKind kind = ResolveKind::kBlocked;
    V3 target{};
    std::uint8_t via_zone = kNoZone;
};

// Prefer authoritative raw source zone so wide blur never teleports across walls; fall back to blurred zone if 0xFF.
inline std::uint8_t resolve_heard_zone(std::uint8_t blurred_zone, std::uint8_t raw_zone) noexcept {
#if defined(HEARLOOK_MUTANT_V2_NO_ZONE_FALLBACK)
    (void)raw_zone;
    return blurred_zone;
#elif defined(HEARLOOK_MUTANT_V2_BLUR_ZONE_OVERRIDES_RAW)
    return (blurred_zone != kNoZone) ? blurred_zone : raw_zone;
#else
    return (raw_zone != kNoZone) ? raw_zone : blurred_zone;
#endif
}

// Noise v2 Sec 3.4: Pure doorway-smart look-target resolver.
// is_clear_fn(eye, target) MUST be a full-segment sight check (e.g. trace_shot_line_clear), NEVER a 120 u stub.
// exit_slice_fn(bot_zone, out_ptr, max_n) -> count of exits leaving bot_zone.
// walk_time_fn(from_zone, to_zone) -> deciseconds (or kWalkUnreachable).
template <class IsClearFn, class ExitSliceFn, class WalkTimeFn>
inline ResolveOut resolve_look_target(const V3& eye,
                                      const V3& bot_origin,
                                      const V3& blurred_pos,
                                      std::uint8_t bot_zone,
                                      std::uint8_t heard_zone,
                                      IsClearFn&& is_clear_fn,
                                      ExitSliceFn&& exit_slice_fn,
                                      WalkTimeFn&& walk_time_fn,
                                      float fwd_x = 0.0f,
                                      float fwd_y = 0.0f) {
    ResolveOut out{};
    if (!finite(eye) || !finite(bot_origin) || !finite(blurred_pos)) return out;
    const float eye_dz = eye.z - bot_origin.z;
    const V3 direct_pt{blurred_pos.x, blurred_pos.y, blurred_pos.z + eye_dz};

    // 1. Direct full-segment sight check (with >= 48 u clearance so we never stare into a near wall face).
    if (dist3(eye, direct_pt) >= kMinLookClearDistU && is_clear_fn(eye, direct_pt)) {
        out.ok = true;
        out.kind = ResolveKind::kDirect;
        out.target = direct_pt;
        out.via_zone = bot_zone;
        return out;
    }

    // 2. Blocked along full segment: resolve by zone relationship.
    if (bot_zone == kNoZone || heard_zone == kNoZone) return out;

    // Case A -- Same zone (enemy behind cover/van/L-wall in our room): NEVER aim at exits leaving the room!
#ifndef HEARLOOK_MUTANT_V2_SAME_ZONE_PICKS_EXIT
    if (bot_zone == heard_zone) {
        const float vx = blurred_pos.x - eye.x;
        const float vy = blurred_pos.y - eye.y;
        const float flat_d = std::sqrt(vx * vx + vy * vy);
        if (flat_d >= kMinLookClearDistU) {
#ifdef HEARLOOK_MUTANT_V2_COVER_EDGE_UNCLAMPED
            const float probe_d = flat_d;
#else
            const float probe_d = (flat_d < kCoverEdgeMaxProbeU) ? flat_d : kCoverEdgeMaxProbeU;
#endif
            const float scale_d = probe_d / flat_d;
            const float px = vx * scale_d;
            const float py = vy * scale_d;
            float signs[2] = {1.0f, -1.0f};
            if (std::isfinite(fwd_x) && std::isfinite(fwd_y) && (fwd_x * fwd_x + fwd_y * fwd_y) > 1e-4f) {
                if ((px * fwd_y - py * fwd_x) < 0.0f) {
                    signs[0] = -1.0f;
                    signs[1] = 1.0f;
                }
            }
#ifdef HEARLOOK_MUTANT_V2_NO_45DEG_COVER_EDGE
            const float angles[1] = {kCoverEdgeAngleRad};
            constexpr int n_rings = 1;
#elif defined(HEARLOOK_MUTANT_V2_NARROW_ALTAR_EDGE)
            const float angles[2] = {kCoverEdgeAngleRad, kCoverEdgeWideAngleRad};
            constexpr int n_rings = 2;
#else
            const float angles[3] = {kCoverEdgeAngleRad, kCoverEdgeWideAngleRad, kCoverEdgeAltarAngleRad};
            constexpr int n_rings = 3;
#endif
            for (int r_idx = 0; r_idx < n_rings; ++r_idx) {
                const bool altar_ring = (r_idx >= 2);
                const float ring_probe_d = altar_ring
                    ? ((flat_d < kCoverEdgeAltarProbeU) ? flat_d : kCoverEdgeAltarProbeU)
                    : probe_d;
                const float rscale = ring_probe_d / flat_d;
                const float rpx = vx * rscale;
                const float rpy = vy * rscale;
                const float ca = std::cos(angles[r_idx]);
                const float sa = std::sin(angles[r_idx]);
                for (int k = 0; k < 2; ++k) {
                    const float s = signs[k] * sa;
                    const V3 edge_pt{eye.x + (rpx * ca - rpy * s), eye.y + (rpx * s + rpy * ca), blurred_pos.z + eye_dz};
                    if (dist3(eye, edge_pt) >= kMinLookClearDistU && is_clear_fn(eye, edge_pt) &&
                        (!altar_ring || is_clear_fn(edge_pt, direct_pt))) {
                        out.ok = true;
                        out.kind = ResolveKind::kCoverEdge;
                        out.target = edge_pt;
                        out.via_zone = bot_zone;
                        return out;
                    }
                }
            }
        }
        return out;
    }
#else
    (void)fwd_x;
    (void)fwd_y;
#endif

    // Case B -- Different zone: collect and sort candidate doorways by (score, -sound_dot, eye_dist) BEFORE
    // calling is_clear_fn() so the first clear exit terminates immediately (1 trace instead of 6-10).
    constexpr std::size_t kMaxLocalExits = 64u;
    std::array<PortalExit, kMaxLocalExits> exits{};
    const std::size_t n_ex = exit_slice_fn(bot_zone, exits.data(), kMaxLocalExits);
    const float svx = blurred_pos.x - eye.x;
    const float svy = blurred_pos.y - eye.y;
    const float s_flat = std::sqrt(svx * svx + svy * svy);
    const bool has_sound_dir = (s_flat > 1.0f);
    const float sux = has_sound_dir ? (svx / s_flat) : 0.0f;
    const float suy = has_sound_dir ? (svy / s_flat) : 0.0f;

    struct DoorCand {
        std::uint32_t score = 0xFFFFFFFFu;
        float sound_dot = -2.0f;
        float pd = 1e30f;
        V3 pt{};
        std::uint8_t via = kNoZone;
    };
    std::array<DoorCand, kMaxLocalExits> cands{};
    std::size_t n_cand = 0u;

    for (std::size_t i = 0u; i < n_ex; ++i) {
        const PortalExit& ex = exits[i];
        if (ex.to_zone == kNoZone || ex.to_zone == bot_zone || !finite(ex.center)) continue;
        // Skip one-way drops OUT of bot_zone: enemy must have a walkable return path ex.to_zone -> bot_zone!
#ifndef HEARLOOK_MUTANT_V2_ALLOWS_ONE_WAY_DROP
        if (walk_time_fn(ex.to_zone, bot_zone) == kWalkUnreachable) continue;
#endif
        const std::uint16_t w_enemy =
            (heard_zone == ex.to_zone) ? static_cast<std::uint16_t>(0u) : walk_time_fn(heard_zone, ex.to_zone);
        if (w_enemy == kWalkUnreachable) continue;
        const std::uint32_t score = static_cast<std::uint32_t>(w_enemy) + static_cast<std::uint32_t>(ex.travel_ds);
        const V3 portal_pt{ex.center.x, ex.center.y, ex.center.z + eye_dz};
        const float pd = dist3(eye, portal_pt);
        if (pd < kMinLookClearDistU) continue;
        float sdot = 0.0f;
        if (has_sound_dir) {
            const float dx = portal_pt.x - eye.x;
            const float dy = portal_pt.y - eye.y;
            const float dl = std::sqrt(dx * dx + dy * dy);
            if (dl > 1.0f) sdot = (dx * sux + dy * suy) / dl;
        }
        cands[n_cand++] = DoorCand{score, sdot, pd, portal_pt, ex.to_zone};
    }

    // Insertion-sort tiny candidate array (<= 64) by (score asc, sound_dot desc on tie, eye_dist asc).
    for (std::size_t i = 1u; i < n_cand; ++i) {
        const DoorCand key = cands[i];
        std::size_t j = i;
        while (j > 0u) {
            const DoorCand& prev = cands[j - 1u];
            const bool better =
                (key.score < prev.score) ||
                (key.score == prev.score &&
                 (key.sound_dot > prev.sound_dot + 1e-4f ||
                  (std::fabs(key.sound_dot - prev.sound_dot) <= 1e-4f && key.pd < prev.pd)));
            if (!better) break;
            cands[j] = prev;
            --j;
        }
        cands[j] = key;
    }

    for (std::size_t i = 0u; i < n_cand; ++i) {
#ifndef HEARLOOK_MUTANT_V2_DOORWAY_180_FALLBACK
        // Keep best walkable exit tier (score <= cands[0].score + 15 ds) eligible regardless of
        // straight-line angle (L-hall safe), and reject slow secondary fallbacks pointing >90 deg away.
        if (i > 0u && has_sound_dir && cands[i].score > cands[0].score + 20u && cands[i].sound_dot < 0.0f) {
            continue;
        }
#endif
#ifndef HEARLOOK_MUTANT_V2_NO_DOORWAY_SIGHT_CHECK
        if (!is_clear_fn(eye, cands[i].pt)) continue;
#endif
        out.ok = true;
        out.kind = ResolveKind::kDoorway;
        out.target = cands[i].pt;
        out.via_zone = cands[i].via;
        return out;
    }
    return out;
}

// Silenced-fire / teammate-death Rev 2.1: pure zero-alloc close-ally threat sightline resolver.
// Called when a teammate is hit/killed shoulder-to-shoulder (< 48 u) or < 120 u in the same zone
// without a resolved bearing: scans exit_slice_fn(bot_zone) (max 3 clear-ray checks) for the
// highest-exposure open doorway/portal entering bot_zone (walkable return path, clear from eye,
// dist >= kMinLookClearDistU), falling back to a 180 u clear ray along the bot->victim radial
// (or forward hemisphere) so shoulder-to-shoulder cues never collapse to kBlocked.
constexpr float kCloseAllyFallbackRayU = 180.0f;

template <class IsClearFn, class ExitSliceFn, class WalkTimeFn>
inline ResolveOut resolve_close_ally_threat_sightline(const V3& eye,
                                                      const V3& bot_origin,
                                                      const V3& victim_pos,
                                                      std::uint8_t bot_zone,
                                                      IsClearFn&& is_clear_fn,
                                                      ExitSliceFn&& exit_slice_fn,
                                                      WalkTimeFn&& walk_time_fn,
                                                      float fwd_x = 0.0f,
                                                      float fwd_y = 0.0f) {
    ResolveOut out{};
    if (!finite(eye) || !finite(bot_origin) || !finite(victim_pos)) return out;

    // Reference threat direction: bot->victim radial when >= 4 u, else bot facing, else +X.
    float rx = victim_pos.x - eye.x;
    float ry = victim_pos.y - eye.y;
    const float rlen = std::sqrt(rx * rx + ry * ry);
    bool has_ref_dir = false;
    if (rlen >= 4.0f) {
        rx /= rlen;
        ry /= rlen;
        has_ref_dir = true;
    } else if (std::isfinite(fwd_x) && std::isfinite(fwd_y)) {
        const float fl = std::sqrt(fwd_x * fwd_x + fwd_y * fwd_y);
        if (fl > 1e-4f) {
            rx = fwd_x / fl;
            ry = fwd_y / fl;
            has_ref_dir = true;
        }
    }
    if (!has_ref_dir) {
        rx = 1.0f;
        ry = 0.0f;
    }

    // 1. Scan open portals entering bot_zone (max 3 clear-ray checks; walkable return path required).
#ifndef HEARLOOK_MUTANT_CLOSE_ALLY_NO_PORTAL_SCAN
    const float eye_dz = eye.z - bot_origin.z;
    if (bot_zone != kNoZone) {
        constexpr std::size_t kMaxLocalExits = 64u;
        std::array<PortalExit, kMaxLocalExits> exits{};
        const std::size_t n_ex = exit_slice_fn(bot_zone, exits.data(), kMaxLocalExits);

        struct AllyDoorCand {
            bool  return_walkable = false;
            float exposure_score  = -1e30f;
            float pd              = 0.0f;
            V3    pt{};
            std::uint8_t via      = kNoZone;
        };
        std::array<AllyDoorCand, kMaxLocalExits> cands{};
        std::size_t n_cand = 0u;

        for (std::size_t i = 0u; i < n_ex; ++i) {
            const PortalExit& ex = exits[i];
            if (ex.to_zone == kNoZone || ex.to_zone == bot_zone || !finite(ex.center)) continue;
            const bool ret_walk = (walk_time_fn(ex.to_zone, bot_zone) != kWalkUnreachable);
            const V3 portal_pt{ex.center.x, ex.center.y, ex.center.z + eye_dz};
            const float pd = dist3(eye, portal_pt);
            if (pd < kMinLookClearDistU) continue;
            const float dx = portal_pt.x - eye.x;
            const float dy = portal_pt.y - eye.y;
            const float dl = std::sqrt(dx * dx + dy * dy);
            const float align = (dl > 1.0f) ? ((dx * rx + dy * ry) / dl) : 0.0f;
            const float dist_term = (pd < 450.0f ? pd : 450.0f) * 0.002f;
            const float travel_pen = static_cast<float>(ex.travel_ds) * 0.02f;
            const float score = (align * 1.5f) + dist_term - travel_pen;
            cands[n_cand++] = AllyDoorCand{ret_walk, score, pd, portal_pt, ex.to_zone};
        }

        for (std::size_t i = 1u; i < n_cand; ++i) {
            const AllyDoorCand key = cands[i];
            std::size_t j = i;
            while (j > 0u) {
                const AllyDoorCand& prev = cands[j - 1u];
                const bool better =
                    (key.return_walkable && !prev.return_walkable) ||
                    (key.return_walkable == prev.return_walkable &&
                     (key.exposure_score > prev.exposure_score + 1e-4f ||
                      (std::fabs(key.exposure_score - prev.exposure_score) <= 1e-4f && key.pd < prev.pd)));
                if (!better) break;
                cands[j] = prev;
                --j;
            }
            cands[j] = key;
        }

        constexpr std::size_t kMaxSightChecks = 3u;
        std::size_t checks = 0u;
        for (std::size_t i = 0u; i < n_cand && checks < kMaxSightChecks; ++i) {
            if (!cands[i].return_walkable) break;
            ++checks;
            if (!is_clear_fn(eye, cands[i].pt)) continue;
            out.ok = true;
            out.kind = ResolveKind::kDoorway;
            out.target = cands[i].pt;
            out.via_zone = cands[i].via;
            return out;
        }
    }
#else
    (void)exit_slice_fn;
    (void)walk_time_fn;
#endif

    // 2. Fallback: 180 u clear ray along bot->victim radial (or forward hemisphere).
#ifndef HEARLOOK_MUTANT_CLOSE_ALLY_NO_RADIAL_FALLBACK
    constexpr float kAngles[5] = {
        0.0f,
        kCoverEdgeWideAngleRad,
        -kCoverEdgeWideAngleRad,
        90.0f * (3.14159265358979323846f / 180.0f),
        -90.0f * (3.14159265358979323846f / 180.0f),
    };
    for (int k = 0; k < 5; ++k) {
        const float ca = std::cos(kAngles[k]);
        const float sa = std::sin(kAngles[k]);
        const float dx = rx * ca - ry * sa;
        const float dy = rx * sa + ry * ca;
        const V3 ray_pt{eye.x + dx * kCloseAllyFallbackRayU, eye.y + dy * kCloseAllyFallbackRayU, eye.z};
        if (is_clear_fn(eye, ray_pt)) {
            out.ok = true;
            out.kind = ResolveKind::kDirect;
            out.target = ray_pt;
            out.via_zone = bot_zone;
            return out;
        }
    }
#endif
    return out;
}

enum class Mode : std::uint32_t { kPath = 0u, kHold = 1u, kNear = 2u, kGlance = 3u };
constexpr std::size_t kModes = 4u;

// What a bot does with a spot it knows about (the old bot_look_mode with near_ok set). since_ms starts the glances.
inline Mode look_mode(const V3& at, std::int32_t since_ms, const V3& origin, const V3& vel, bool sprinting,
                      std::int32_t now_ms) noexcept {
    const float tx = at.x - origin.x;
    const float ty = at.y - origin.y;
    const float to2 = tx * tx + ty * ty;
#ifndef HEARLOOK_MUTANT_LOOKS_ON_THE_SPOT
    if (to2 < kOnSpotU * kOnSpotU) return Mode::kPath;
#endif
    const float v2 = vel.x * vel.x + vel.y * vel.y;
    if (v2 < kStandingUps * kStandingUps) return Mode::kHold;
#ifndef HEARLOOK_MUTANT_NO_NEAR
    if (to2 > 0.0f && (vel.x * tx + vel.y * ty) >= kApproachDot * std::sqrt(v2) * std::sqrt(to2)) return Mode::kNear;
#endif
#ifdef HEARLOOK_MUTANT_GLANCE_WHILE_SPRINTING
    (void)sprinting;
    const bool may_glance = true;
#else
    const bool may_glance = !sprinting;
#endif
    if (may_glance && now_ms >= since_ms && (now_ms - since_ms) % kGlanceEveryMs < kGlanceMs) return Mode::kGlance;
    return Mode::kPath;
}

struct Counters {
    std::uint64_t noted = 0u;          // cues kept
    std::uint64_t weaker = 0u;         // cues not kept, because a surer one was under 4 s old
    std::uint64_t cleared = 0u;        // cues dropped by death, spawn, round, map or disconnect, not by age
    // Body steps (50 ms each), switch on or off. could = the bot was free and the rule said to look.
    std::array<std::uint64_t, kModes> could{};
    std::uint64_t busy_target = 0u;    // the rule said to look, but the bot had a target
    std::uint64_t busy_tail = 0u;      // ... or a kill-tail look
    std::uint64_t busy_look = 0u;      // ... or look_free was false: a look set by a script or the brain, or busy hands
    std::uint64_t cues_could = 0u;     // cues with at least one could step
    // Only with the switch on. Every could step then ends as sent or wall.
    std::array<std::uint64_t, kModes> sent{};
    std::uint64_t wall = 0u;           // not sent, because a wall is close in the way
    std::uint64_t cues_sent = 0u;      // cues with at least one sent step
    // Noise Step 1 (bots_hear_close): close-footstep overrides of a brain-held look.
    std::uint64_t close_could_glance = 0u;
    std::uint64_t close_could_turn = 0u;
    std::uint64_t close_glances = 0u;      // close glances started (on only)
    std::uint64_t close_turns = 0u;        // close full turns started (on only)
    std::uint64_t close_sent_glance = 0u;  // 50 ms steps sent as a close glance
    std::uint64_t close_sent_turn = 0u;    // 50 ms steps sent as a close turn
    std::uint64_t close_wall = 0u;         // close reactions blocked by a wall
};

// What the body knows about the bot at this step. look_free must be read AFTER the brain's look.
struct LookIn {
    bool alive = false;
    bool remote = false;
    bool has_target = false;
    bool kill_tail = false;
    bool look_free = false;            // look_mode is still automatic (no script or brain look), and hands are free
    bool brain_look_only = false;      // !look_free ONLY because of a brain look (never script, near-miss, or busy hands)
    bool sprinting = false;
    std::uint8_t archetype = 13u;      // botbrain::ArchetypeId (default 13 = Rifleman -> 1.0x scale)
    V3 origin{};
    V3 vel{};
    V3 eye{};
    std::int32_t now_ms = 0;
    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool style_enabled = false;
    botstyle::TacticalPosStyleSlice style{};
    float game_sense_0_100 = 50.0f;
};

// Effective close-footstep threshold multiplier:
//   - style_enabled == false: exact legacy close_rel_scale(archetype)
//   - style_enabled == true: integrates Archetype Style v2.0 (Actual Bot floor_exempt, Unc/pre-ADS sharp)
//     and Difficulty v3.2 curve3(game_sense, 1.35, 1.00, 0.80).
inline float effective_close_rel_scale(const LookIn& in) noexcept {
    float scale = close_rel_scale(in.archetype);
    if (!in.style_enabled) return scale;
    if (in.style.floor_exempt) {
        return (scale > 1.35f) ? scale : 1.35f;
    }
#ifndef HEARLOOK_MUTANT_STYLE_IGNORES_CURVE3
    const float gs_mult = botskill::curve3(in.game_sense_0_100, 1.35f, 1.00f, 0.80f);
    scale *= gs_mult;
#endif
    if (scale < 0.60f) scale = 0.60f;
    if (scale > 1.80f) scale = 1.80f;
    return scale;
}

inline bool effective_wants_pre_ads(const LookIn& in, bool weapon_allows_ads, bool stationary) noexcept {
    if (!weapon_allows_ads) return false;
    if (!in.style_enabled) {
        return is_holder_archetype(in.archetype) || stationary;
    }
#ifdef HEARLOOK_MUTANT_STYLE_IGNORES_PRE_ADS
    return is_holder_archetype(in.archetype) || stationary;
#else
    if (in.style.floor_exempt || in.style.hipfire_native_ready) return false;
    return in.style.pre_ads_preferred || is_holder_archetype(in.archetype) || stationary;
#endif
}

class Table {
public:
    // A cue from the script for this bot. Returns true if it is kept. Kept with the switch on or off.
    // rel: footstep loudness x 100 / listener level (0 if not sent by older script).
    bool note(int bot, int kind, const V3& pos, float conf, std::int32_t now_ms, Counters& c, int rel = 0) noexcept {
        if (!valid(bot) || !finite(pos) || !std::isfinite(conf)) return false;
#ifndef HEARLOOK_MUTANT_TAKES_ANY_KIND
        if (kind != kKindFootstep && kind != kKindHeartbeat) return false;
#else
        (void)kind;
#endif
        Cue& q = cues_[static_cast<std::size_t>(bot)];
        const int eff_rel = (kind == kKindFootstep && rel > 0) ? rel : 0;
#ifndef HEARLOOK_MUTANT_WEAKER_REPLACES
        // Not after the clock has gone back: then the old cue is from before a map change.
        // Seam fix (noise-step1-notice-design-check Sec 3 #1): a loud close footstep (rel >= 150) replaces an older
        // heartbeat blip (conf 0.7) instead of being silently dropped for 4 s.
#ifdef HEARLOOK_MUTANT_HEARTBEAT_BLOCKS_CLOSE_STEP
        const bool loud_over_hb = false;
#else
        const bool loud_over_hb = (kind == kKindFootstep && eff_rel >= kCloseGlanceRel && q.kind == kKindHeartbeat);
#endif
        if (!loud_over_hb && q.live && now_ms >= q.t_ms && now_ms - q.t_ms < kSurerMs && q.conf > conf) {
            ++c.weaker;
            return false;
        }
#endif
        q = Cue{};
        q.live = true;
        q.kind = kind;
        q.rel = eff_rel;
        q.pos = pos;
        q.conf = conf;
        q.first_seen_ms = now_ms;
        q.t_ms = now_ms;
        q.heard_zone = kNoZone;
        ++c.noted;
        return true;
    }

    // Noise v2 Sec 3.3: 5 Hz cue update with decoupled first_seen_ms (so glance cadence
    // never resets on 200 ms refreshes), 120 u blur-spot latching (unless >1.35x louder), and
    // floor-clamped zone fallback (so heard_zone never fails doorway lookup with 0xFF).
    bool note_v2(int bot,
                 int kind,
                 const V3& blurred_pos,
                 const V3& fallback_origin,
                 std::uint8_t blurred_zone,
                 std::uint8_t fallback_zone,
                 float conf,
                 std::int32_t now_ms,
                 Counters& c,
                 int rel = 0) noexcept {
        if (!valid(bot) || !finite(blurred_pos) || !finite(fallback_origin) || !std::isfinite(conf)) return false;
#ifndef HEARLOOK_MUTANT_TAKES_ANY_KIND
        if (kind != kKindFootstep && kind != kKindHeartbeat) return false;
#else
        (void)kind;
#endif
        Cue& q = cues_[static_cast<std::size_t>(bot)];
        const int eff_rel = (kind == kKindFootstep && rel > 0) ? rel : 0;
        const std::uint8_t z = resolve_heard_zone(blurred_zone, fallback_zone);

        const bool same_live_track =
            q.live && q.kind == kind && now_ms >= q.t_ms && (now_ms - q.t_ms) < kMaxAgeMs;
        if (same_live_track) {
            const float jump = dist3(blurred_pos, q.pos);
            if (jump <= kLatchRadiusU) {
                const bool much_louder =
                    (q.rel > 0) && (static_cast<float>(eff_rel) > static_cast<float>(q.rel) * kLatchLouderRatio);
#ifdef HEARLOOK_MUTANT_V2_GLANCE_RESETS_ON_REFRESH
                q.first_seen_ms = now_ms;
#endif
                q.t_ms = now_ms;
                q.rel = eff_rel;
                if (conf > q.conf) q.conf = conf;
                if (z != kNoZone) q.heard_zone = z;
                q.raw_origin = fallback_origin;
#ifdef HEARLOOK_MUTANT_V2_NO_BLUR_LATCH
                (void)much_louder;
                q.pos = blurred_pos;
#else
                if (much_louder) {
                    q.pos = blurred_pos;
                }
#endif
                ++c.noted;
                return true;
            }
        }

        // New track or sound jumped > 120 u: apply standard surer-cue check, then start fresh track.
#ifndef HEARLOOK_MUTANT_WEAKER_REPLACES
#ifdef HEARLOOK_MUTANT_HEARTBEAT_BLOCKS_CLOSE_STEP
        const bool loud_over_hb = false;
#else
        const bool loud_over_hb = (kind == kKindFootstep && eff_rel >= kCloseGlanceRel && q.kind == kKindHeartbeat);
#endif
        if (!loud_over_hb && q.live && now_ms >= q.t_ms && now_ms - q.t_ms < kSurerMs && q.conf > conf) {
            ++c.weaker;
            return false;
        }
#endif
        q = Cue{};
        q.live = true;
        q.kind = kind;
        q.rel = eff_rel;
        q.pos = blurred_pos;
        q.raw_origin = fallback_origin;
        q.conf = conf;
        q.first_seen_ms = now_ms;
        q.t_ms = now_ms;
        q.heard_zone = z;
        ++c.noted;
        return true;
    }

    V3 cue_pos(int bot) const noexcept {
        return valid(bot) ? cues_[static_cast<std::size_t>(bot)].pos : V3{};
    }

    std::uint8_t cue_zone(int bot) const noexcept {
        return valid(bot) ? cues_[static_cast<std::size_t>(bot)].heard_zone : kNoZone;
    }

    std::int32_t cue_first_seen_ms(int bot) const noexcept {
        return valid(bot) ? cues_[static_cast<std::size_t>(bot)].first_seen_ms : 0;
    }

    std::int32_t cue_last_heard_ms(int bot) const noexcept {
        return valid(bot) ? cues_[static_cast<std::size_t>(bot)].t_ms : 0;
    }

    // Whether this bot looks at its cue at this step, and where. clear_of_wall(point) is asked last, and only with
    // the switch on. Call it once per body step.
    template <class ClearFn>
    bool want_look(bool on, int bot, const LookIn& in, ClearFn&& clear_of_wall, V3* out, Counters& c,
                   bool close_on = false) {
        if (!valid(bot)) return false;
        Cue& q = cues_[static_cast<std::size_t>(bot)];
        if (!q.live) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return false;
        }
#ifndef HEARLOOK_MUTANT_DEATH_KEEPS_CUE
        if (!in.alive) {
            clear(bot, c);
            return false;
        }
#else
        if (!in.alive) return false;
#endif
#ifndef HEARLOOK_MUTANT_OLD_CLOCK_KEEPS_CUE
        if (in.now_ms < q.t_ms) {
            clear(bot, c);
            return false;
        }
#endif
#ifndef HEARLOOK_MUTANT_NO_AGE_LIMIT
        if (in.now_ms - q.t_ms >= kMaxAgeMs) {
            q = Cue{};
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return false;
        }
#endif
        if (in.remote || !finite(in.origin) || !finite(in.vel) || !finite(in.eye)) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return false;
        }
        const float dx = q.pos.x - in.origin.x;
        const float dy = q.pos.y - in.origin.y;
        const float dz = q.pos.z - in.origin.z;
#ifndef HEARLOOK_MUTANT_NO_DISTANCE_LIMIT
        if (dx * dx + dy * dy + dz * dz > kMaxDistU * kMaxDistU) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return false;
        }
#else
        (void)dx;
        (void)dy;
        (void)dz;
#endif
        const Mode m = look_mode(q.pos, q.first_seen_ms, in.origin, in.vel, in.sprinting, in.now_ms);
#ifndef HEARLOOK_MUTANT_OVERRIDES_TARGET
        if (in.has_target) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            if (m != Mode::kPath) ++c.busy_target;
            return false;
        }
#endif
#ifndef HEARLOOK_MUTANT_OVERRIDES_KILL_TAIL
        if (in.kill_tail) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            if (m != Mode::kPath) ++c.busy_tail;
            return false;
        }
#endif
#ifndef HEARLOOK_MUTANT_OVERRIDES_BRAIN_LOOK
        if (!in.look_free) {
            if (m != Mode::kPath) ++c.busy_look;
            return try_close_look(on && close_on, bot, in, clear_of_wall, out, c);
        }
#else
        (void)close_on;
#endif
        close_[static_cast<std::size_t>(bot)].active = 0u;
        if (m == Mode::kPath) return false;
#ifdef HEARLOOK_MUTANT_OFF_COUNTS_NOTHING
        if (!on) return false;
#endif
        ++c.could[static_cast<std::size_t>(m)];
        if (!q.could) {
            q.could = true;
            ++c.cues_could;
        }
#ifndef HEARLOOK_MUTANT_SWITCH_IGNORED
        if (!on) return false;
#else
        (void)on;
#endif
        // The old look aimed at the spot raised by the looking bot's own eye height.
        const V3 pt{q.pos.x, q.pos.y, q.pos.z + (in.eye.z - in.origin.z)};
#ifndef HEARLOOK_MUTANT_NO_WALL_CHECK
        if (!clear_of_wall(pt)) {
            ++c.wall;
            return false;
        }
#else
        (void)clear_of_wall;
#endif
        ++c.sent[static_cast<std::size_t>(m)];
        if (!q.sent) {
            q.sent = true;
            ++c.cues_sent;
        }
        *out = pt;
        return true;
    }

    // Death, spawn and disconnect of one bot.
    void clear(int bot, Counters& c) noexcept {
        if (!valid(bot)) return;
        Cue& q = cues_[static_cast<std::size_t>(bot)];
#ifndef HEARLOOK_MUTANT_CLEAR_NOT_COUNTED
        if (q.live) ++c.cleared;
#else
        (void)c;
#endif
        q = Cue{};
        close_[static_cast<std::size_t>(bot)] = CloseState{};
    }

    // A round change or a map change.
    void clear_all(Counters& c) noexcept {
#ifndef HEARLOOK_MUTANT_ROUND_KEEPS_CUES
        for (int bot = 0; bot < kMaxBots; ++bot) clear(bot, c);
#else
        (void)c;
#endif
    }

    struct LookV2In {
        LookIn base{};
        std::uint8_t bot_zone = kNoZone;
        bool lost_sight_active = false;
        std::int32_t lost_sight_age_ms = 0;  // > 800 ms may be overridden by loud close turn (rel >= 200 * scale)
        bool weapon_allows_ads = true;       // false for shotguns, akimbo, hipfire-only guns
        float fwd_x = 0.0f;                  // optional facing unit vector to prefer closer cover-edge side
        float fwd_y = 0.0f;
    };

    struct LookV2Out {
        bool look = false;
        ResolveKind resolve_kind = ResolveKind::kBlocked;
        V3 target{};
        bool is_close_turn = false;
        bool want_sprint_drop = false;
        bool want_pre_ads = false;
        bool same_zone = false;
        bool adjacent_zone = false;
        V3 raw_cue_pos{};
    };

    // Noise v2 Sec 3.3, 3.4, 3.5 combined step: doorway-smart full-segment resolution,
    // stale lost_sight (>800 ms) override on loud close turns, sprint-drop flag, and holder pre-ADS.
    template <class IsClearFn, class ExitSliceFn, class WalkTimeFn>
    LookV2Out want_look_v2(bool v2_on,
                           int bot,
                           const LookV2In& in2,
                           IsClearFn&& is_clear_fn,
                           ExitSliceFn&& exit_slice_fn,
                           WalkTimeFn&& walk_time_fn,
                           Counters& c) {
        LookV2Out out{};
        if (!v2_on || !valid(bot)) return out;
        const LookIn& in = in2.base;
        Cue& q = cues_[static_cast<std::size_t>(bot)];
        if (!q.live) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return out;
        }
        if (!in.alive || in.now_ms < q.t_ms) {
            clear(bot, c);
            return out;
        }
        if (in.now_ms - q.t_ms >= kMaxAgeMs) {
            q = Cue{};
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return out;
        }
        if (in.remote || !finite(in.origin) || !finite(in.vel) || !finite(in.eye)) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return out;
        }
        if (dist3(q.pos, in.origin) > kMaxDistU) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return out;
        }
        // Never override a visible/active target (except an unseen target in a stale lost_sight hold) or kill-tail.
        if ((in.has_target && !in2.lost_sight_active) || in.kill_tail) {
            close_[static_cast<std::size_t>(bot)].active = 0u;
            return out;
        }

        // Fresh close reaction (rel >= 150, within 1.5 s) -> drop sprint (pace_pref 1 -> 2).
        const bool fresh_close =
            (q.kind == kKindFootstep && q.rel >= kCloseGlanceRel && (in.now_ms - q.t_ms) < kCloseMaxAgeMs);
        out.want_sprint_drop = fresh_close;

        // Lost-sight seam fix (Sec 3.5): loud close turn (rel >= 200 * scale) overrides STALE lost_sight (>800 ms),
        // while fresh (<= 800 ms) lost_sight keeps priority.
        const float scale = effective_close_rel_scale(in);
        const bool loud_turn_ready =
            fresh_close && (static_cast<float>(q.rel) >= static_cast<float>(kCloseTurnRel) * scale);
        if (in2.lost_sight_active) {
            const bool active_turn = (close_[static_cast<std::size_t>(bot)].active == 2u);
            const bool can_override_stale = (loud_turn_ready || active_turn) && (in2.lost_sight_age_ms > kStaleLostSightMs);
            if (!can_override_stale) {
                close_[static_cast<std::size_t>(bot)].active = 0u;
                return out;
            }
        }

        const auto try_resolve = [&](const V3& spot, std::uint8_t hzone) -> ResolveOut {
            return resolve_look_target(in.eye, in.origin, spot, in2.bot_zone, hzone,
                                       is_clear_fn, exit_slice_fn, walk_time_fn,
                                       in2.fwd_x, in2.fwd_y);
        };
        const auto resolve_allows_pre_ads = [](ResolveKind k) noexcept -> bool {
#ifdef HEARLOOK_MUTANT_V2_DIRECT_ALLOWS_PRE_ADS
            (void)k;
            return true;
#else
            return (k == ResolveKind::kDoorway) || (k == ResolveKind::kCoverEdge);
#endif
        };
        const auto fill_zone_meta = [&](const ResolveOut& r, const V3& cue_raw_pt) noexcept {
            out.same_zone = (q.heard_zone != kNoZone && q.heard_zone == in2.bot_zone);
            out.adjacent_zone = (r.kind == ResolveKind::kDoorway && q.heard_zone != kNoZone &&
                                 q.heard_zone != in2.bot_zone && r.via_zone == q.heard_zone);
            out.raw_cue_pos = cue_raw_pt;
        };

        // If look_free is false (brain look or stale lost_sight override), use close reaction window.
        if (!in.look_free || in2.lost_sight_active) {
            CloseState& cl = close_[static_cast<std::size_t>(bot)];
            if (!in.brain_look_only && !in2.lost_sight_active) {
                cl.active = 0u;
                return out;
            }
            if (cl.active != 0u) {
                if (in.now_ms >= cl.until_ms) {
                    cl.active = 0u;
                } else {
                    const ResolveOut r = try_resolve(cl.pt, q.heard_zone);
                    if (!r.ok) {
                        ++c.close_wall;
                        cl.active = 0u;
                        return out;
                    }
                    out.look = true;
                    out.resolve_kind = r.kind;
                    out.target = r.target;
                    out.is_close_turn = (cl.active == 2u);
                    fill_zone_meta(r, cl.pt);
                    const bool stationary = (in.vel.x * in.vel.x + in.vel.y * in.vel.y) < (kStandingUps * kStandingUps);
                    out.want_pre_ads = out.is_close_turn && resolve_allows_pre_ads(r.kind) &&
                                       effective_wants_pre_ads(in, in2.weapon_allows_ads, stationary);
                    if (cl.active == 2u) ++c.close_sent_turn;
                    else ++c.close_sent_glance;
                    return out;
                }
            }
            if (!fresh_close) return out;
            const bool turn_cd_ok = (cl.turn_next_ms == 0 || in.now_ms >= cl.turn_next_ms);
            const bool glance_cd_ok = (cl.glance_next_ms == 0 || in.now_ms >= cl.glance_next_ms);
            const bool want_turn = loud_turn_ready && turn_cd_ok;
            const bool want_glance = !want_turn && (static_cast<float>(q.rel) >= static_cast<float>(kCloseGlanceRel) * scale) && glance_cd_ok;
            if (!want_turn && !want_glance) return out;
            const ResolveOut r = try_resolve(q.pos, q.heard_zone);
            if (!r.ok) {
                ++c.close_wall;
                return out;
            }
            cl.active = want_turn ? 2u : 1u;
            cl.until_ms = in.now_ms + (want_turn ? kCloseTurnMs : kCloseGlanceMs);
            if (want_turn) cl.turn_next_ms = in.now_ms + kCloseTurnCdMs;
            else cl.glance_next_ms = in.now_ms + kCloseGlanceCdMs;
            cl.last_cue_t_ms = q.t_ms;
            cl.pt = q.pos;
            out.look = true;
            out.resolve_kind = r.kind;
            out.target = r.target;
            out.is_close_turn = want_turn;
            fill_zone_meta(r, q.pos);
            const bool stationary = (in.vel.x * in.vel.x + in.vel.y * in.vel.y) < (kStandingUps * kStandingUps);
            out.want_pre_ads = want_turn && resolve_allows_pre_ads(r.kind) &&
                               effective_wants_pre_ads(in, in2.weapon_allows_ads, stationary);
            if (want_turn) { ++c.close_turns; ++c.close_sent_turn; }
            else { ++c.close_glances; ++c.close_sent_glance; }
            return out;
        }

        // Free look: uses decoupled first_seen_ms for glance cadence, plus doorway-smart resolution!
        close_[static_cast<std::size_t>(bot)].active = 0u;
        const Mode m = look_mode(q.pos, q.first_seen_ms, in.origin, in.vel, in.sprinting, in.now_ms);
        if (m == Mode::kPath) return out;
        ++c.could[static_cast<std::size_t>(m)];
        if (!q.could) { q.could = true; ++c.cues_could; }
        const ResolveOut r = try_resolve(q.pos, q.heard_zone);
        if (!r.ok) {
            ++c.wall;
            return out;
        }
        ++c.sent[static_cast<std::size_t>(m)];
        if (!q.sent) { q.sent = true; ++c.cues_sent; }
        out.look = true;
        out.resolve_kind = r.kind;
        out.target = r.target;
        out.is_close_turn = loud_turn_ready;
        fill_zone_meta(r, q.pos);
        const bool stationary = (in.vel.x * in.vel.x + in.vel.y * in.vel.y) < (kStandingUps * kStandingUps);
        out.want_pre_ads = loud_turn_ready && resolve_allows_pre_ads(r.kind) &&
                           effective_wants_pre_ads(in, in2.weapon_allows_ads, stationary);
        return out;
    }

    bool has_cue(int bot) const noexcept {
        return valid(bot) && cues_[static_cast<std::size_t>(bot)].live;
    }

private:
    struct Cue {
        bool live = false;
        bool could = false;
        bool sent = false;
        int kind = 0;
        int rel = 0;
        V3 pos{};
        V3 raw_origin{};
        float conf = 0.0f;
        std::int32_t first_seen_ms = 0;
        std::int32_t t_ms = 0;
        std::uint8_t heard_zone = kNoZone;
    };

    struct CloseState {
        std::uint8_t active = 0u;  // 0 none, 1 glance (0.6 s), 2 turn (2.0 s)
        std::int32_t until_ms = 0;
        std::int32_t glance_next_ms = 0;
        std::int32_t turn_next_ms = 0;
        std::int32_t last_cue_t_ms = -1;
        V3 pt{};
    };

    template <class ClearFn>
    bool try_close_look(bool close_on, int bot, const LookIn& in, ClearFn&& clear_of_wall, V3* out, Counters& c) {
        CloseState& cl = close_[static_cast<std::size_t>(bot)];
#ifndef HEARLOOK_MUTANT_CLOSE_OVERRIDES_SCRIPT_LOOK
        if (!in.brain_look_only) {
            cl.active = 0u;
            return false;
        }
#endif
        // Continue an already-started close glance or full turn until its window expires (may extend past 1.5 s cue age).
        if (cl.active != 0u) {
            if (!close_on || in.now_ms >= cl.until_ms) {
                cl.active = 0u;
            } else {
                const float cx = cl.pt.x - in.origin.x, cy = cl.pt.y - in.origin.y, cz = cl.pt.z - in.origin.z;
                if (cx * cx + cy * cy < kOnSpotU * kOnSpotU || cx * cx + cy * cy + cz * cz > kMaxDistU * kMaxDistU) {
                    cl.active = 0u;
                    return false;
                }
                const V3 pt{cl.pt.x, cl.pt.y, cl.pt.z + (in.eye.z - in.origin.z)};
                if (!clear_of_wall(pt)) {
                    ++c.close_wall;
                    cl.active = 0u;
                    return false;
                }
                if (cl.active == 2u) ++c.close_sent_turn;
                else ++c.close_sent_glance;
                *out = pt;
                return true;
            }
        }
        const Cue& q = cues_[static_cast<std::size_t>(bot)];
        if (q.kind != kKindFootstep || q.rel <= 0 || q.t_ms == cl.last_cue_t_ms) return false;
#ifndef HEARLOOK_MUTANT_CLOSE_IGNORES_AGE_LIMIT
        if (in.now_ms - q.t_ms >= kCloseMaxAgeMs) return false;
#endif
        const float dx = q.pos.x - in.origin.x, dy = q.pos.y - in.origin.y;
        if (dx * dx + dy * dy < kOnSpotU * kOnSpotU) return false;
        const float scale = effective_close_rel_scale(in);
        const float rel_f = static_cast<float>(q.rel);
#ifdef HEARLOOK_MUTANT_CLOSE_IGNORES_COOLDOWN
        const bool turn_cd_ok = true;
        const bool glance_cd_ok = true;
#else
        const bool turn_cd_ok = (cl.turn_next_ms == 0 || in.now_ms >= cl.turn_next_ms);
        const bool glance_cd_ok = (cl.glance_next_ms == 0 || in.now_ms >= cl.glance_next_ms);
#endif
        const bool want_turn = (rel_f >= static_cast<float>(kCloseTurnRel) * scale) && turn_cd_ok;
        const bool want_glance = !want_turn && (rel_f >= static_cast<float>(kCloseGlanceRel) * scale) && glance_cd_ok;
        if (!want_turn && !want_glance) return false;
        if (want_turn) ++c.close_could_turn;
        else ++c.close_could_glance;
        if (!close_on) return false;
        const V3 pt{q.pos.x, q.pos.y, q.pos.z + (in.eye.z - in.origin.z)};
        if (!clear_of_wall(pt)) {
            ++c.close_wall;
            return false;
        }
        cl.active = want_turn ? 2u : 1u;
        cl.until_ms = in.now_ms + (want_turn ? kCloseTurnMs : kCloseGlanceMs);
        if (want_turn) cl.turn_next_ms = in.now_ms + kCloseTurnCdMs;
        else cl.glance_next_ms = in.now_ms + kCloseGlanceCdMs;
        cl.last_cue_t_ms = q.t_ms;
        cl.pt = q.pos;
        if (want_turn) {
            ++c.close_turns;
            ++c.close_sent_turn;
        } else {
            ++c.close_glances;
            ++c.close_sent_glance;
        }
        *out = pt;
        return true;
    }

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }

    std::array<Cue, static_cast<std::size_t>(kMaxBots)> cues_{};
    std::array<CloseState, static_cast<std::size_t>(kMaxBots)> close_{};
};

}  // namespace bothear
