#pragma once
// botnav_reload_cover.hpp -- Pure engine-free C++20 local mid-fight reload-cover reflex.
// Zero Windows/IW5 headers, zero heap allocations, pure LF, MSVC /W4 /WX clean.
//
// Reload-time-aware and Sleight-of-Hand-aware tactical reload reflex:
//   - Computes effective wall-clock remaining reload time from engine weaponState (8..12),
//     weaponTime, WeaponDef reload durations, segmented shell reloads, Akimbo dual hands,
//     and Sleight of Hand (perk_weapReloadMultiplier).
//   - Tier 0 (<750 ms): skip new cover step; hold existing tuck until early pop-up.
//   - Tier 1 (750..1599 ms): tight cover tuck (<=90 u, Rusher <=60 u), 55 u crouch backstep, or crouch.
//   - Tier 2 (1600..3799 ms): local cover tuck (<=160 u, Rusher <=90 u), 75 u crouch backstep, or crouch.
//   - Tier 3 (>=3800 ms): deep local cover tuck (<=240 u, Rusher <=140 u), 85 u crouch backstep, or crouch.
//   - Enforces strict LOS-occlusion or .btc1 directional cover_mask_8 on Branch A, objective anchor
//     step veto, kFmFlagCombat + no-sprint invariants, pause_stuck_clock, and 1-tick replan_free on exit.

#include "hal/game_traits.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botrc {

constexpr std::uint32_t kFmFlagSprint = 0x01u;
constexpr std::uint32_t kFmFlagCrouch = 0x02u;
constexpr std::uint32_t kFmFlagProne  = 0x04u;
constexpr std::uint32_t kFmFlagCombat = 0x08u;

constexpr std::uint8_t kArchRusher = 0u;

constexpr std::size_t  kMaxCoverCands = 6u;
constexpr std::size_t  kMaxMates = static_cast<std::size_t>(botnav::hal::GameTraits::kMaxClients);
constexpr int          kMaxLosRaysPerDecision = 2;

constexpr std::int32_t kTier0MaxMs = 750;
constexpr std::int32_t kTier1MaxMs = 1600;
constexpr std::int32_t kTier2MaxMs = 3800;
constexpr std::int32_t kPopupNormalMs = 200;
constexpr std::int32_t kPopupHeavyMs = 250;
constexpr std::int32_t kHardCeilingMs = 10000;

constexpr float kMinCandDistU = 18.0f;
constexpr float kMaxCandDzU = 36.0f;
constexpr float kMaxCandDirDot = 0.25f;
constexpr float kMaxFloorZDeltaU = 24.0f;
constexpr float kMinMateDistU = 34.0f;
constexpr float kCrouchStepCutoffU = 70.0f;
constexpr float kArriveTuckDistU = 24.0f;
constexpr float kArriveBackstepDistU = 16.0f;
constexpr float kTimeWorthRatio = 0.60f;

constexpr float kBackstepTier1U = 55.0f;
constexpr float kBackstepTier2U = 75.0f;
constexpr float kBackstepTier3U = 85.0f;
constexpr float kPendingSwapMaxDistU = 520.0f;

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct CoverCand {
    Vec3f pos{};
    bool  from_btc1_occluded = false;  // .btc1 LowCoverSpot with cover_mask_8 matching threat sector
    bool  needs_los_check = false;     // zone cover_pos or route corner requiring !los_clear
};

enum class ReloadCoverMode : std::uint8_t {
    kNone     = 0u,
    kTuck     = 1u,  // Branch A: verified LOS-blocking local cover
    kBackstep = 2u,  // Branch B: 1-2 crouched steps away/lateral from threat
    kDuck     = 3u,  // Branch C: immediate crouch in place
};

struct ReloadCoverState {
    bool            was_reloading = false;
    bool            was_active = false;
    bool            did_displace = false;
    std::uint32_t   episode_seq = 0u;
    std::int32_t    episode_start_ms = -100000;
    bool            episode_decided = false;
    bool            episode_accepted = false;
    bool            episode_soh_skipped = false;
    ReloadCoverMode mode = ReloadCoverMode::kNone;
    int             tier = 0;
    Vec3f           step_to{};
    bool            reached_cover = false;
    std::int32_t    active_start_ms = -100000;
    bool            latched_has_threat = false;
    bool            latched_has_threat_3d = false;
    Vec3f           latched_threat_origin{};
    float           latched_threat_yaw_deg = 0.0f;
};

struct PendingSwapIn {
    bool  want_secondary_swap = false;
    int   weapon_state_r = 0;
    int   clip_ammo = 1;
    bool  has_target = false;
    bool  target_visible = false;
    bool  has_viable_secondary = false;
    float target_dist_u = 9999.0f;
};

struct ReloadTimeIn {
    int           weapon_state_r = 0;
    int           weapon_state_l = 0;
    int           weapon_time_r = 0;
    int           weapon_time_l = 0;
    std::uint32_t weapon_flags = 0u;
    bool          is_akimbo = false;
    bool          is_shell_reload = false;
    bool          can_shell_snap_cancel = false;
    bool          target_visible = false;
    int           clip_ammo = 0;
    int           clip_ammo_r = 1;
    int           clip_ammo_l = 1;
    int           clip_size = 0;
    int           stock_ammo = 1;
    std::int32_t  reload_ms = 2400;
    std::int32_t  empty_reload_ms = 2600;
    std::int32_t  reload_start_ms = 500;
    std::int32_t  reload_end_ms = 400;
    std::int32_t  dual_reload_ms = 2400;
    std::int32_t  dual_empty_reload_ms = 2600;
    std::int32_t  dual_reload_start_ms = 500;
    std::int32_t  dual_reload_end_ms = 400;
    bool          has_soh = false;
    bool          can_fast_reload = true;
    float         perk_weap_reload_mult = 0.5f;
};

struct ReloadTimeOut {
    bool         reloading_blocked = false;
    bool         shell_snap_cancel_yield = false;
    std::int32_t raw_rem_ms = 0;
    std::int32_t eff_rem_ms = 0;
    int          tier = 0;
};

struct ReloadCoverIn {
    bool          enabled = false;
    std::int32_t  now_ms = 0;
    int           bot_ent = 0;
    std::uint8_t  archetype_id = 13u;
    bool          use_skill_sheet = false;
    bool          unfair = false;
    float         habits = 50.0f;
    float         game_sense = 50.0f;
    float         walk_speed_u = 190.0f;
    Vec3f         origin{};
    bool          on_ground = true;
    bool          hard_veto = false;   // dead/remote/air/link/evade/hazard/plant/offhand/shield/urgent/vantage/fire_spot/dropshot/open_field/prone
    PendingSwapIn pending_swap{};
    bool          anchored = false;    // holding/capping an objective: veto Branches A & B, allow Branch C crouch
    bool          has_threat = false;
    bool          has_threat_origin_3d = false;
    Vec3f         threat_origin{};     // floor position of threat when has_threat_origin_3d
    float         threat_yaw_deg = 0.0f;
    ReloadTimeIn  rt{};
    const CoverCand* cands = nullptr;
    std::size_t      cand_count = 0u;
    const Vec3f*     mates = nullptr;
    std::size_t      mate_count = 0u;
};

struct ReloadCoverOut {
    bool            active = false;
    ReloadCoverMode mode = ReloadCoverMode::kNone;
    int             tier = 0;
    std::int32_t    eff_rem_ms = 0;
    bool            reloading_blocked = false;
    bool            shell_snap_cancel_yield = false;
    bool            want_step = false;
    bool            want_fm_off = false;
    bool            hold_crouch = false;
    bool            pause_stuck_clock = false;
    bool            replan_free_on_exit = false;
    bool            want_threat_look = false;
    Vec3f           step_to{};
    std::uint32_t   fm_flags = 0u;
    Vec3f           threat_look_pt{};
    bool            counted_tuck = false;
    bool            counted_back = false;
    bool            counted_duck = false;
    bool            soh_skipped = false;
};

namespace detail {

inline float clampf(float v, float lo, float hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline std::int32_t iroundf(float v) noexcept {
    return static_cast<std::int32_t>(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
}

inline float curve3(float sk, float lo, float mid, float hi) noexcept {
    const float s = clampf(sk, 0.0f, 100.0f);
    if (s <= 50.0f) return lo + (mid - lo) * (s * 0.02f);
    return mid + (hi - mid) * ((s - 50.0f) * 0.02f);
}

inline float dist2d_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

inline float dist2d(const Vec3f& a, const Vec3f& b) noexcept {
    return std::sqrt(dist2d_sq(a, b));
}

inline bool finite3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float est_walk_time_ms(float dist_u, float walk_speed_u) noexcept {
    if (dist_u > kCrouchStepCutoffU) {
        const float spd = (walk_speed_u > 120.0f) ? walk_speed_u : 120.0f;
        return (dist_u / spd) * 1000.0f;
    }
    const float crouch_spd = walk_speed_u * 0.65f;
    const float spd = (crouch_spd > 80.0f) ? crouch_spd : 80.0f;
    return (dist_u / spd) * 1000.0f;
}

inline float max_tuck_reach_u(int tier, std::uint8_t archetype_id) noexcept {
    const bool rusher = (archetype_id == kArchRusher);
    if (tier >= 3) return rusher ? 140.0f : 240.0f;
    if (tier == 2) return rusher ? 90.0f : 160.0f;
    if (tier == 1) return rusher ? 60.0f : 90.0f;
    return 0.0f;
}

inline float backstep_dist_u(int tier) noexcept {
    if (tier >= 3) return kBackstepTier3U;
    if (tier == 2) return kBackstepTier2U;
    return kBackstepTier1U;
}

inline bool mate_too_close(const Vec3f& pt, const Vec3f* mates, std::size_t mate_count) noexcept {
    if (!mates || mate_count == 0u) return false;
    const float min_sq = kMinMateDistU * kMinMateDistU;
    const std::size_t lim = (mate_count < kMaxMates) ? mate_count : kMaxMates;
    for (std::size_t i = 0u; i < lim; ++i) {
        if (std::fabs(pt.z - mates[i].z) <= 48.0f && dist2d_sq(pt, mates[i]) < min_sq) {
            return true;
        }
    }
    return false;
}

inline float episode_roll01(int bot_ent, std::uint32_t seq, std::int32_t start_ms) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(bot_ent) * 2654435761u;
    h ^= seq * 2246822519u;
    h ^= static_cast<std::uint32_t>(start_ms) * 3266489917u;
    h = (h ^ (h >> 16)) * 0x45d9f3bu;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFu) / 65536.0f;
}

inline std::uint32_t build_step_flags(bool crouch) noexcept {
    std::uint32_t flags = crouch ? kFmFlagCrouch : 0u;
#ifndef RC_MUTANT_DROPS_COMBAT_FLAG
    flags |= kFmFlagCombat;
#endif
#ifdef RC_MUTANT_LEAKS_SPRINT
    flags |= kFmFlagSprint;
#else
    flags &= ~kFmFlagSprint;
#endif
    return flags;
}

inline void finish_active_episode(ReloadCoverState& st, ReloadCoverOut& out) noexcept {
    if (st.was_active && st.did_displace) {
#ifndef RC_MUTANT_NO_REPLAN_FREE_ON_EXIT
        out.replan_free_on_exit = true;
#else
        (void)out;
#endif
    }
    st.mode = ReloadCoverMode::kNone;
    st.was_active = false;
    st.did_displace = false;
    st.reached_cover = false;
    st.tier = 0;
    st.latched_has_threat = false;
    st.latched_has_threat_3d = false;
    st.latched_threat_origin = Vec3f{};
    st.latched_threat_yaw_deg = 0.0f;
}

}  // namespace detail

inline bool is_pending_secondary_swap_veto(const PendingSwapIn& p) noexcept {
    if (p.want_secondary_swap) return true;
    if (p.weapon_state_r >= 1 && p.weapon_state_r <= 5) return true;
#ifndef RC_MUTANT_IGNORES_PENDING_SWAP
    if (p.clip_ammo <= 0 && p.has_target && p.target_visible &&
        p.has_viable_secondary && p.target_dist_u <= kPendingSwapMaxDistU) {
        return true;
    }
#else
    (void)p.clip_ammo;
    (void)p.has_target;
    (void)p.target_visible;
    (void)p.has_viable_secondary;
    (void)p.target_dist_u;
#endif
    return false;
}

// Quantizes a 2D vector (dx, dy) into the same 8 compass sector bits as botbtc1::dir_sector_8 (+X = bit 0).
inline std::uint8_t sector_bit_8(float dx, float dy) noexcept {
    constexpr float kTwoPi = 6.28318530717958647692f;
    float a = std::atan2(dy, dx);
    if (a < 0.0f) a += kTwoPi;
    const int sec = static_cast<int>(std::floor((a / kTwoPi) * 8.0f + 0.5f)) & 7;
    return static_cast<std::uint8_t>(1u << sec);
}

inline ReloadTimeOut compute_effective_reload_ms(const ReloadTimeIn& in) noexcept {
    ReloadTimeOut out{};
    const bool rel_r = (in.weapon_state_r >= 8 && in.weapon_state_r <= 12) || ((in.weapon_flags & 0x1u) != 0u);
    const bool rel_l = in.is_akimbo && (in.weapon_state_l >= 8 && in.weapon_state_l <= 12);

    // Akimbo: if one hand is NOT reloading and still has rounds, the bot can keep firing.
#ifdef RC_MUTANT_HIDES_AKIMBO_LIVE_HAND
    const bool reloading_blocked = in.is_akimbo ? (rel_r || rel_l) : rel_r;
#else
    const bool reloading_blocked = in.is_akimbo
        ? ((rel_r && (rel_l || in.clip_ammo_l <= 0)) || (rel_l && (rel_r || in.clip_ammo_r <= 0)))
        : rel_r;
#endif
    out.reloading_blocked = reloading_blocked;
    if (!reloading_blocked) return out;

    const std::int32_t w_rel_ms   = in.is_akimbo ? in.dual_reload_ms       : in.reload_ms;
    const std::int32_t w_emp_ms   = in.is_akimbo ? in.dual_empty_reload_ms : in.empty_reload_ms;
    const std::int32_t w_start_ms = in.is_akimbo ? in.dual_reload_start_ms : in.reload_start_ms;
    const std::int32_t w_end_ms   = in.is_akimbo ? in.dual_reload_end_ms   : in.reload_end_ms;

    std::int32_t raw_rem_ms = 0;
    if (in.is_akimbo && rel_r && rel_l) {
        const std::int32_t rr = (in.weapon_time_r > 0) ? in.weapon_time_r : (in.clip_ammo_r <= 0 ? w_emp_ms : w_rel_ms);
        const std::int32_t rl = (in.weapon_time_l > 0) ? in.weapon_time_l : (in.clip_ammo_l <= 0 ? w_emp_ms : w_rel_ms);
        raw_rem_ms = (rr < rl) ? rr : rl;
    } else if (in.is_akimbo && rel_l && !rel_r) {
        raw_rem_ms = (in.weapon_time_l > 0) ? in.weapon_time_l : (in.clip_ammo_l <= 0 ? w_emp_ms : w_rel_ms);
    } else if (in.is_shell_reload) {
#if defined(RC_MUTANT_BLOCKS_SHELL_CANCEL)
        const bool will_snap_cancel_on_one = false;
#elif defined(RC_MUTANT_UNIVERSAL_SHELL_CANCEL)
        const bool will_snap_cancel_on_one = in.target_visible;
#else
        const bool will_snap_cancel_on_one = in.can_shell_snap_cancel && in.target_visible;
#endif
        if (in.clip_ammo > 0 && will_snap_cancel_on_one) {
            out.shell_snap_cancel_yield = true;
            return out;
        }
        if (in.clip_ammo <= 0 && will_snap_cancel_on_one) {
            if (in.weapon_time_r <= 0 && in.weapon_state_r < 8) {
                raw_rem_ms = w_start_ms + w_rel_ms + w_end_ms;
            } else if (in.weapon_state_r == 10 || in.weapon_state_r == 11) {
                raw_rem_ms = in.weapon_time_r + w_rel_ms + w_end_ms;
            } else {
                raw_rem_ms = in.weapon_time_r + w_end_ms;
            }
        } else {
            const int missing = (in.clip_size > in.clip_ammo) ? (in.clip_size - in.clip_ammo) : 1;
            const int avail = (in.stock_ammo > 0) ? in.stock_ammo : 1;
            const int shells_raw = (missing < avail) ? missing : avail;
            const int shells_rem = (shells_raw < 1) ? 1 : ((shells_raw > 8) ? 8 : shells_raw);
            if (in.weapon_time_r <= 0 && in.weapon_state_r < 8) {
                raw_rem_ms = w_start_ms + shells_rem * w_rel_ms + w_end_ms;
            } else if (in.weapon_state_r == 10 || in.weapon_state_r == 11) {
                raw_rem_ms = in.weapon_time_r + shells_rem * w_rel_ms + w_end_ms;
            } else if (in.weapon_state_r == 12) {
                raw_rem_ms = in.weapon_time_r;
            } else {
                raw_rem_ms = in.weapon_time_r + (shells_rem - 1) * w_rel_ms + w_end_ms;
            }
        }
    } else {
        raw_rem_ms = (in.weapon_time_r > 0) ? in.weapon_time_r : (in.clip_ammo <= 0 ? w_emp_ms : w_rel_ms);
    }

    if (raw_rem_ms < 0) raw_rem_ms = 0;

#ifdef RC_MUTANT_IGNORES_SOH
    const float soh_mult = 1.0f;
#else
    const float soh_mult = (in.has_soh && in.can_fast_reload)
        ? detail::clampf(in.perk_weap_reload_mult, 0.25f, 1.0f)
        : 1.0f;
#endif
    const std::int32_t eff_rem_ms = detail::iroundf(static_cast<float>(raw_rem_ms) * soh_mult);

    out.raw_rem_ms = raw_rem_ms;
    out.eff_rem_ms = eff_rem_ms;
    if (eff_rem_ms >= kTier2MaxMs) out.tier = 3;
    else if (eff_rem_ms >= kTier1MaxMs) out.tier = 2;
    else if (eff_rem_ms >= kTier0MaxMs) out.tier = 1;
    else out.tier = 0;
    return out;
}

// FloorRayZFn: bool(float dir_x, float dir_y, float step_u, float max_u, float* out_end_z)
// LosClearFn:  bool(const Vec3f& from_eye, const Vec3f& to_eye) -- true iff sight line is CLEAR (unblocked)
template <class FloorRayZFn, class LosClearFn>
inline ReloadCoverOut step_reload_cover(ReloadCoverState& st,
                                        const ReloadCoverIn& in,
                                        FloorRayZFn&& check_floor_ray_z,
                                        LosClearFn&& los_clear) noexcept {
    ReloadCoverOut out{};
    const ReloadTimeOut rt = compute_effective_reload_ms(in.rt);
    out.reloading_blocked = rt.reloading_blocked;
    out.shell_snap_cancel_yield = rt.shell_snap_cancel_yield;
    out.eff_rem_ms = rt.eff_rem_ms;
    out.tier = rt.tier;

    if (!in.enabled) {
        detail::finish_active_episode(st, out);
        st.was_reloading = false;
        return out;
    }

    // Track reload episode rising edge strictly on !was_reloading -> reloading_blocked.
    if (!rt.reloading_blocked) {
        detail::finish_active_episode(st, out);
        st.was_reloading = false;
        st.episode_decided = false;
        st.episode_accepted = false;
        st.episode_soh_skipped = false;
        return out;
    }
    if (!st.was_reloading) {
        st.was_reloading = true;
        ++st.episode_seq;
        st.episode_start_ms = in.now_ms;
        st.episode_decided = false;
        st.episode_accepted = false;
        st.episode_soh_skipped = false;
        st.mode = ReloadCoverMode::kNone;
        st.reached_cover = false;
        st.tier = 0;
        st.latched_has_threat = false;
        st.latched_has_threat_3d = false;
        st.latched_threat_origin = Vec3f{};
        st.latched_threat_yaw_deg = 0.0f;
    }

    // Hard vetoes, pending close-range secondary swap, or shell_snap_cancel yield immediately.
    if (in.hard_veto || is_pending_secondary_swap_veto(in.pending_swap) ||
        !in.on_ground || rt.shell_snap_cancel_yield) {
        detail::finish_active_episode(st, out);
        return out;
    }

    // Compute normalized 2D threat direction (origin -> threat).
    float th_x = 1.0f;
    float th_y = 0.0f;
    float orig_threat_d2 = 0.0f;
    if (in.has_threat) {
        if (in.has_threat_origin_3d && detail::finite3(in.threat_origin)) {
            const float dx = in.threat_origin.x - in.origin.x;
            const float dy = in.threat_origin.y - in.origin.y;
            orig_threat_d2 = std::sqrt(dx * dx + dy * dy);
            if (orig_threat_d2 > 1.0f) {
                th_x = dx / orig_threat_d2;
                th_y = dy / orig_threat_d2;
            } else {
                const float r = in.threat_yaw_deg * 0.01745329252f;
                th_x = std::cos(r);
                th_y = std::sin(r);
            }
        } else {
            const float r = in.threat_yaw_deg * 0.01745329252f;
            th_x = std::cos(r);
            th_y = std::sin(r);
        }
    }

    auto fill_threat_look = [&]() noexcept {
        if (in.has_threat) {
            st.latched_has_threat = true;
            st.latched_has_threat_3d = in.has_threat_origin_3d && detail::finite3(in.threat_origin);
            st.latched_threat_origin = in.threat_origin;
            st.latched_threat_yaw_deg = in.threat_yaw_deg;
            out.want_threat_look = true;
            if (st.latched_has_threat_3d) {
                out.threat_look_pt = Vec3f{in.threat_origin.x, in.threat_origin.y, in.threat_origin.z + 48.0f};
            } else {
                out.threat_look_pt = Vec3f{
                    in.origin.x + th_x * 200.0f,
                    in.origin.y + th_y * 200.0f,
                    in.origin.z + 48.0f,
                };
            }
            return;
        }
#ifndef RC_MUTANT_DROPS_LATCHED_THREAT_LOOK
        if (st.latched_has_threat) {
            out.want_threat_look = true;
            if (st.latched_has_threat_3d && detail::finite3(st.latched_threat_origin)) {
                out.threat_look_pt = Vec3f{
                    st.latched_threat_origin.x,
                    st.latched_threat_origin.y,
                    st.latched_threat_origin.z + 48.0f,
                };
            } else {
                const float r = st.latched_threat_yaw_deg * 0.01745329252f;
                out.threat_look_pt = Vec3f{
                    in.origin.x + std::cos(r) * 200.0f,
                    in.origin.y + std::sin(r) * 200.0f,
                    in.origin.z + 48.0f,
                };
            }
        }
#endif
    };

    // 1. Continue an already-active reload-cover episode until pop-up or ceiling.
    if (st.mode != ReloadCoverMode::kNone) {
        const std::int32_t elapsed_ms = in.now_ms - st.active_start_ms;
        const std::int32_t popup_ms = (st.tier >= 3) ? kPopupHeavyMs : kPopupNormalMs;
        if (elapsed_ms < 0 || elapsed_ms >= kHardCeilingMs || rt.eff_rem_ms <= popup_ms) {
            detail::finish_active_episode(st, out);
            return out;
        }
        out.active = true;
        out.mode = st.mode;
        out.tier = st.tier;
        out.pause_stuck_clock = true;
        st.was_active = true;
        fill_threat_look();

        if (st.mode == ReloadCoverMode::kTuck) {
            const float rem_d = detail::dist2d(st.step_to, in.origin);
            if (rem_d <= kArriveTuckDistU) st.reached_cover = true;
            if (st.reached_cover || in.anchored) {
                if (in.anchored && !st.reached_cover) st.mode = ReloadCoverMode::kDuck;
                out.mode = st.mode;
                out.want_fm_off = true;
                out.hold_crouch = true;
            } else {
                const bool crouch_step = (rem_d <= kCrouchStepCutoffU);
                out.want_step = true;
                out.step_to = st.step_to;
                out.fm_flags = detail::build_step_flags(crouch_step);
                out.hold_crouch = crouch_step;
                st.did_displace = true;
            }
        } else if (st.mode == ReloadCoverMode::kBackstep) {
            const float rem_d = detail::dist2d(st.step_to, in.origin);
            if (rem_d <= kArriveBackstepDistU) st.reached_cover = true;
            if (st.reached_cover || in.anchored) {
                if (in.anchored && !st.reached_cover) st.mode = ReloadCoverMode::kDuck;
                out.mode = st.mode;
                out.want_fm_off = true;
                out.hold_crouch = true;
            } else {
                out.want_step = true;
                out.step_to = st.step_to;
                out.fm_flags = detail::build_step_flags(true);
                out.hold_crouch = true;
                st.did_displace = true;
            }
        } else {
            out.want_fm_off = true;
            out.hold_crouch = true;
        }
        return out;
    }

    // 2. Fresh decision: requires real combat threat and not yet decided for this episode.
    if (!in.has_threat || st.episode_decided) {
        return out;
    }

    float tuck_prob = 0.75f;
    std::int32_t react_delay_ms = 120;
    if (in.use_skill_sheet) {
        const float rc_sk = detail::clampf(0.65f * in.habits + 0.35f * in.game_sense, 0.0f, 100.0f);
        tuck_prob = in.unfair ? 0.98f : detail::clampf(detail::curve3(rc_sk, 0.20f, 0.72f, 0.95f), 0.15f, 0.98f);
        react_delay_ms = in.unfair ? 0 : detail::iroundf(detail::clampf(detail::curve3(rc_sk, 320.0f, 140.0f, 50.0f), 0.0f, 350.0f));
    }
    if ((in.now_ms - st.episode_start_ms) < react_delay_ms) {
        return out;
    }

    // Tier 0 (<750 ms): too brief to start a new cover step.
    if (rt.tier <= 0) {
        if (!st.episode_soh_skipped && rt.raw_rem_ms >= kTier0MaxMs && in.rt.has_soh && in.rt.can_fast_reload) {
            st.episode_soh_skipped = true;
            out.soh_skipped = true;
        }
        st.episode_decided = true;
        st.episode_accepted = false;
        return out;
    }

    const float roll = detail::episode_roll01(in.bot_ent, st.episode_seq, st.episode_start_ms);
    st.episode_decided = true;
    st.episode_accepted = (roll < tuck_prob);
    if (!st.episode_accepted) {
        return out;
    }

    st.tier = rt.tier;
    st.active_start_ms = in.now_ms;
    st.reached_cover = false;
    st.was_active = true;
    out.active = true;
    out.tier = rt.tier;
    out.pause_stuck_clock = true;
    fill_threat_look();

    // Objective anchor rule: never walk off a flag/HQ/bomb mid-capture; crouch in place.
    if (in.anchored) {
        st.mode = ReloadCoverMode::kDuck;
        out.mode = st.mode;
        out.want_fm_off = true;
        out.hold_crouch = true;
        out.counted_duck = true;
        return out;
    }

    const float max_tuck_u = detail::max_tuck_reach_u(rt.tier, in.archetype_id);
    const float max_walk_budget_ms = kTimeWorthRatio * static_cast<float>(rt.eff_rem_ms);

    // Branch A: verified LOS-blocking local cover within tier reach & time-worth budget.
    if (in.cands && in.cand_count > 0u && max_tuck_u >= kMinCandDistU) {
        const std::size_t clim = (in.cand_count < kMaxCoverCands) ? in.cand_count : kMaxCoverCands;
        bool found = false;
        float best_d = 1e9f;
        Vec3f best_pt{};
        int los_rays_used = 0;

        for (std::size_t i = 0u; i < clim; ++i) {
            const CoverCand& c = in.cands[i];
            if (!detail::finite3(c.pos)) continue;
            const float dx = c.pos.x - in.origin.x;
            const float dy = c.pos.y - in.origin.y;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d < kMinCandDistU || d > max_tuck_u || d >= best_d) continue;
            if (std::fabs(c.pos.z - in.origin.z) > kMaxCandDzU) continue;

            const float ux = dx / d;
            const float uy = dy / d;
#ifndef RC_MUTANT_STEPS_TOWARD_ENEMY
            const float dir_dot = ux * th_x + uy * th_y;
            if (dir_dot > kMaxCandDirDot) continue;
            if (in.has_threat_origin_3d && orig_threat_d2 > 1.0f) {
                const float cand_th_d = detail::dist2d(c.pos, in.threat_origin);
                if (cand_th_d < orig_threat_d2 - 8.0f) continue;
            }
#endif
            const float est_ms = detail::est_walk_time_ms(d, in.walk_speed_u);
            if (est_ms > max_walk_budget_ms) continue;
            if (detail::mate_too_close(c.pos, in.mates, in.mate_count)) continue;

            float end_z = c.pos.z;
            if (!check_floor_ray_z(ux, uy, 16.0f, d, &end_z)) continue;
            if (std::fabs(end_z - c.pos.z) > kMaxFloorZDeltaU) continue;

#ifndef RC_MUTANT_ACCEPTS_EXPOSED_CORNER
            if (!c.from_btc1_occluded) {
                if (!c.needs_los_check || !in.has_threat_origin_3d || los_rays_used >= kMaxLosRaysPerDecision) {
                    continue;
                }
                ++los_rays_used;
                const Vec3f cand_eye{c.pos.x, c.pos.y, end_z + 40.0f};
                const Vec3f threat_eye{in.threat_origin.x, in.threat_origin.y, in.threat_origin.z + 56.0f};
                if (los_clear(cand_eye, threat_eye)) continue;  // exposed -> reject
            }
#else
            (void)los_rays_used;
            (void)los_clear;
#endif
            found = true;
            best_d = d;
            best_pt = Vec3f{c.pos.x, c.pos.y, end_z};
        }

        if (found) {
            st.mode = ReloadCoverMode::kTuck;
            st.step_to = best_pt;
            out.mode = st.mode;
            const bool crouch_step = (best_d <= kCrouchStepCutoffU);
            out.want_step = true;
            out.step_to = best_pt;
            out.fm_flags = detail::build_step_flags(crouch_step);
            out.hold_crouch = crouch_step;
            st.did_displace = true;
            out.counted_tuck = true;
            return out;
        }
    }

    // Branch B: 1-2 crouched steps back / diagonal-back / lateral away from threat.
    const float back_u = detail::backstep_dist_u(rt.tier);
    if (detail::est_walk_time_ms(back_u, in.walk_speed_u) <= max_walk_budget_ms) {
        const float sgn = (((in.bot_ent ^ static_cast<int>(st.episode_seq)) & 1) != 0) ? 1.0f : -1.0f;
        constexpr float kDiag = 0.70710678f;
        const float dirs[5][2] = {
            {-th_x, -th_y},
            {kDiag * (-th_x - sgn * th_y), kDiag * (-th_y + sgn * th_x)},
            {kDiag * (-th_x + sgn * th_y), kDiag * (-th_y - sgn * th_x)},
            {-sgn * th_y, sgn * th_x},
            {sgn * th_y, -sgn * th_x},
        };
        for (int k = 0; k < 5; ++k) {
            const float dx = dirs[k][0];
            const float dy = dirs[k][1];
            float end_z = in.origin.z;
            if (!check_floor_ray_z(dx, dy, 16.0f, back_u, &end_z)) continue;
            const Vec3f cand{in.origin.x + dx * back_u, in.origin.y + dy * back_u, end_z};
            if (detail::mate_too_close(cand, in.mates, in.mate_count)) continue;
#ifndef RC_MUTANT_STEPS_TOWARD_ENEMY
            if (in.has_threat_origin_3d && orig_threat_d2 > 1.0f) {
                if (detail::dist2d(cand, in.threat_origin) < orig_threat_d2 - 8.0f) continue;
            }
#endif
            st.mode = ReloadCoverMode::kBackstep;
            st.step_to = cand;
            out.mode = st.mode;
            out.want_step = true;
            out.step_to = cand;
            out.fm_flags = detail::build_step_flags(true);
            out.hold_crouch = true;
            st.did_displace = true;
            out.counted_back = true;
            return out;
        }
    }

    // Branch C: immediate crouch in place.
    st.mode = ReloadCoverMode::kDuck;
    out.mode = st.mode;
    out.want_fm_off = true;
    out.hold_crouch = true;
    out.counted_duck = true;
    return out;
}

}  // namespace botrc
