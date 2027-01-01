#pragma once
// botnav_reload_cover.hpp -- Pure engine-free C++20 local mid-fight reload-cover reflex (v1 + v2).
// Zero Windows/game headers, zero heap allocations, pure LF, MSVC /W4 /WX clean.
//
// Reload-time-aware and Sleight-of-Hand-aware tactical reload reflex:
//   - Computes effective wall-clock remaining reload time from engine weaponState, weaponTime,
//     WeaponDef reload durations, segmented shell reloads, Akimbo dual hands, and Sleight of Hand.
//   - When v2_enabled == false: preserves exact v1 Tier 0..3 behavior (strict 0-diff parity).
//   - When v2_enabled == true:
//       * Mid-fight LOS-break proactive cover tuck (kProactiveTuck) evaluated above the
//         !reloading_blocked early return via shared botrel::eval_reload_opportunity() with direct
//         want_reload_pulse (instant abort on threat/damage, 450 ms watchdog, 4500 ms cooldown).
//       * Time-capped (350 ms) planner secondary-swap veto fallback so ReloadCover never deadlocks.
//       * Engine-verified sprint-cancel (partial reload emergency abort + ammo-add trailing cancel)
//         using floor-checked +-25 deg yaw steps and tight-cover trailing skip.
//       * Zone 0 panic melee rush (<130 u or dry <=180 u MW3 / <=140 u WaW), Zone 1 adjacent cover
//         dash (<=110 u) or smooth 450-650 ms committed lateral kJuke (vetoing stationary kDuck).
//       * Compromised-cover damage/push flush, elevation-checked .btc1 low-cover prone (>=420 u)
//         and open-ground sniper/LMG prone (>=1100 u) with +24/-48/+-15 u leg-room + 450 ms
//         PMF_PRONE crouch watchdog, skill-jittered pop-up (kPopupProneMs = 400 ms verified from
//         IW5 0x41ec50/0x41eb60 & T4 0x4185f0), and peek-edge threat gaze.

#include "botnav_reload_eval.hpp"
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
constexpr std::uint8_t kArchRambo  = 5u;

constexpr std::size_t  kMaxCoverCands = 6u;
constexpr std::size_t  kMaxMates = static_cast<std::size_t>(botnav::hal::GameTraits::kMaxClients);
constexpr int          kMaxLosRaysPerDecision = 2;

constexpr std::int32_t kTier0MaxMs = 750;
constexpr std::int32_t kTier1MaxMs = 1600;
constexpr std::int32_t kTier2MaxMs = 3800;
constexpr std::int32_t kPopupNormalMs = 200;
constexpr std::int32_t kPopupHeavyMs = 250;
constexpr std::int32_t kPopupProneMs = 400;   // IW5 0x41eb60 & T4 0x4185f0 prone->crouch lerp (400 ms; +200 ms -> stand)
constexpr std::int32_t kHardCeilingMs = 10000;

constexpr std::int32_t kSwapVetoCapMs = 350;
constexpr std::int32_t kProactivePulseTimeoutMs = 450;
constexpr std::int32_t kProactiveCooldownMs = 4500;
constexpr std::int32_t kProactiveWalkCeilingMs = 3500;
constexpr std::int32_t kSprintCancelMaxPulseMs = 200;
constexpr std::int32_t kSprintCancelCooldownMs = 1500;
constexpr std::int32_t kProneWatchdogMs = 450;
constexpr std::int32_t kJukeCommitMinMs = 450;
constexpr std::int32_t kJukeCommitMaxMs = 650;

constexpr float kMinCandDistU = 18.0f;
constexpr float kMaxCandDzU = 36.0f;
constexpr float kMaxCandDirDot = 0.25f;
constexpr float kMaxFloorZDeltaU = 24.0f;
constexpr float kMinMateDistU = 34.0f;
constexpr float kCrouchStepCutoffU = 70.0f;
constexpr float kArriveTuckDistU = 24.0f;
constexpr float kArriveBackstepDistU = 16.0f;
constexpr float kTimeWorthRatio = 0.60f;
constexpr float kZone1MaxDistU = 240.0f;
constexpr float kZone1CoverReachU = 110.0f;
constexpr float kProneBtc1MinDistU = 420.0f;
constexpr float kProneOpenMinDistU = 1100.0f;
constexpr float kProneMaxThreatElevU = 48.0f;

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
    kNone          = 0u,
    kTuck          = 1u,  // Branch A: verified LOS-blocking local cover
    kBackstep      = 2u,  // Branch B: 1-2 crouched steps away/lateral from threat
    kDuck          = 3u,  // Branch C: immediate crouch in place
    kProactiveTuck = 4u,  // Mid-fight LOS-break proactive tuck -> direct want_reload_pulse
    kJuke          = 5u,  // Zone 1 close-pressure smooth lateral/diagonal juke (450-650 ms min commit)
    kProne         = 6u,  // Zone 2/3 elevation-checked .btc1 low-cover or far sniper/LMG prone
};

struct ReloadCoverState {
    bool            was_reloading = false;
    bool            was_active = false;
    bool            did_displace = false;
    std::uint32_t   episode_seq = 0u;
    std::int32_t    episode_start_ms = -100000;
    int             episode_start_clip_ammo = 0;
    bool            episode_decided = false;
    bool            episode_accepted = false;
    bool            episode_soh_skipped = false;
    ReloadCoverMode mode = ReloadCoverMode::kNone;
    int             tier = 0;
    Vec3f           step_to{};
    Vec3f           entry_origin{};
    bool            step_from_btc1 = false;
    bool            reached_cover = false;
    std::int32_t    active_start_ms = -100000;
    bool            latched_has_threat = false;
    bool            latched_has_threat_3d = false;
    Vec3f           latched_threat_origin{};
    float           latched_threat_yaw_deg = 0.0f;
    // v2 / baseline-bugfix state
    std::int32_t    swap_veto_since_ms = -1;
    std::int32_t    proactive_pulse_since_ms = -1;
    std::int32_t    proactive_cooldown_until_ms = -100000;
    std::int32_t    sprint_cancel_since_ms = -1;
    std::int32_t    sprint_cancel_cooldown_until_ms = -100000;
    bool            sprint_cancel_is_ammo_add = false;
    Vec3f           sprint_cancel_step_to{};
    bool            sprint_cancel_need_yaw = false;
    float           sprint_cancel_yaw_deg = 0.0f;
    std::int32_t    juke_leg_start_ms = -100000;
    std::int32_t    juke_leg_commit_ms = 550;
    int             juke_side = 1;
    std::int32_t    prone_start_ms = -100000;
    bool            prone_failed_this_episode = false;
    bool            flushed_this_episode = false;
};

struct PendingSwapIn {
    bool  want_secondary_swap = false;
    int   weapon_state_r = 0;
    int   clip_ammo = 1;
    bool  has_target = false;
    bool  target_visible = false;
    bool  has_viable_secondary = false;
    float target_dist_u = 9999.0f;
    bool  use_planner_swap_signal = false;    // true when caller provides swap_pending_from_planner
    bool  swap_pending_from_planner = false;  // planner want_secondary_swap || swap_cond_since_ms >= 0 || weapon_state_r in 1..5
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
    bool          anchored = false;    // holding/capping an objective: veto displacement, allow crouch in place
    bool          has_threat = false;
    bool          has_threat_origin_3d = false;
    Vec3f         threat_origin{};     // floor position of threat when has_threat_origin_3d
    float         threat_yaw_deg = 0.0f;
    ReloadTimeIn  rt{};
    const CoverCand* cands = nullptr;
    std::size_t      cand_count = 0u;
    const Vec3f*     mates = nullptr;
    std::size_t      mate_count = 0u;
    // v2 default-safe inputs (v2_enabled == false preserves exact v1 parity)
    bool          v2_enabled = false;
    bool          low_clip_reload_enabled = true;
    float         threat_dist_u = 9999.0f;
    bool          threat_visible_now = false;
    int           visible_enemy_count = 0;
    std::int32_t  took_damage_ms = -100000;
    float         cur_yaw_deg = 0.0f;
    float         reflexes = 50.0f;
    bool          allow_combat_melee = true;
    int           prone_use_level = 0;
    bool          calm_feet = false;
    int           pre_foliage_floor = 0;
    bool          is_prone_actual = false;
    bool          is_lmg = false;
    bool          is_sniper = false;
    bool          target_hit_recently = false;
    std::int32_t  target_no_trace_ms = 0;
    bool          oor_stalk_active = false;
    bool          is_single_life = false;
    bool          is_sprinting = false;
    bool          hands_busy = false;
    bool          is_t4_game = false;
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
    bool            hold_prone = false;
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
    // v2 outputs
    bool            want_reload_pulse = false;
    bool            want_sprint_cancel = false;
    bool            want_sprint_cancel_yaw = false;
    float           sprint_cancel_yaw_deg = 0.0f;
    bool            want_panic_melee_rush = false;
    bool            allow_partial_escape_look = false;
    Vec3f           escape_look_pt{};
    bool            counted_proactive = false;
    bool            counted_juke = false;
    bool            counted_prone = false;
    bool            counted_flush = false;
    bool            counted_sprint_cancel = false;
    bool            counted_ammo_cancel = false;
    bool            counted_panic_melee = false;
};

namespace detail {

constexpr float kDeg2Rad = 0.01745329252f;
constexpr float kRad2Deg = 57.2957795131f;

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

inline float curve4_ammo_cancel(float sk) noexcept {
    // Recruit (0) = 0%, Regular (50) = 20%, Veteran (75) = 65%, Legend (100) = 90%.
    const float s = clampf(sk, 0.0f, 100.0f);
    if (s <= 50.0f) return 0.20f * (s * 0.02f);
    if (s <= 75.0f) return 0.20f + 0.45f * ((s - 50.0f) * 0.04f);
    return 0.65f + 0.25f * ((s - 75.0f) * 0.04f);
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
    st.step_from_btc1 = false;
    st.tier = 0;
    st.proactive_pulse_since_ms = -1;
    st.sprint_cancel_since_ms = -1;
    st.sprint_cancel_need_yaw = false;
    st.latched_has_threat = false;
    st.latched_has_threat_3d = false;
    st.latched_threat_origin = Vec3f{};
    st.latched_threat_yaw_deg = 0.0f;
}

inline std::int32_t compute_popup_ms(const ReloadCoverIn& in, const ReloadCoverState& st) noexcept {
    const bool is_prone = (st.mode == ReloadCoverMode::kProne);
    if (!in.v2_enabled) {
        return is_prone ? kPopupProneMs : ((st.tier >= 3) ? kPopupHeavyMs : kPopupNormalMs);
    }
    const float sk = in.use_skill_sheet
        ? clampf(0.60f * in.habits + 0.40f * in.game_sense, 0.0f, 100.0f)
        : 50.0f;
    const float j01 = episode_roll01(in.bot_ent ^ 0x55AA, st.episode_seq, st.episode_start_ms);
    if (in.unfair || sk >= 75.0f) {
        if (is_prone) return iroundf(320.0f + j01 * static_cast<float>(kPopupProneMs - 320));
        return iroundf(150.0f + j01 * 80.0f);  // 150..230 ms
    }
    if (sk >= 35.0f) {
        if (is_prone) return iroundf(200.0f + j01 * 140.0f);
        return iroundf(40.0f + j01 * 140.0f);  // 40..180 ms
    }
    // Rookie: late pop-up (0..60 ms crouch, 80..200 ms prone)
    if (is_prone) return iroundf(80.0f + j01 * 120.0f);
    return iroundf(j01 * 60.0f);
}

template <class FloorRayZFn>
inline bool check_prone_leg_room(const Vec3f& origin, float fwd_x, float fwd_y,
                                 FloorRayZFn&& check_floor_ray_z) noexcept {
    const float right_x = -fwd_y;
    const float right_y = fwd_x;
    float z = origin.z;
    if (!check_floor_ray_z(fwd_x, fwd_y, 12.0f, 24.0f, &z) || std::fabs(z - origin.z) > kMaxFloorZDeltaU) {
        return false;
    }
    z = origin.z;
    if (!check_floor_ray_z(-fwd_x, -fwd_y, 16.0f, 48.0f, &z) || std::fabs(z - origin.z) > kMaxFloorZDeltaU) {
        return false;
    }
    z = origin.z;
    if (!check_floor_ray_z(right_x, right_y, 15.0f, 15.0f, &z) || std::fabs(z - origin.z) > kMaxFloorZDeltaU) {
        return false;
    }
    z = origin.z;
    if (!check_floor_ray_z(-right_x, -right_y, 15.0f, 15.0f, &z) || std::fabs(z - origin.z) > kMaxFloorZDeltaU) {
        return false;
    }
    return true;
}

template <class FloorRayZFn>
inline bool can_reload_prone(const ReloadCoverIn& in, const ReloadCoverState& st,
                             std::int32_t eff_rem_ms, float threat_d,
                             bool behind_btc1_low_cover, float th_x, float th_y,
                             FloorRayZFn&& check_floor_ray_z) noexcept {
    if (!in.v2_enabled || st.prone_failed_this_episode || st.flushed_this_episode) return false;
    if (in.prone_use_level <= 0 || in.calm_feet || in.pre_foliage_floor != 0) return false;
    if (in.visible_enemy_count >= 2) return false;
#ifndef RC_MUTANT_PRONE_IGNORES_ELEVATION
    if (in.has_threat_origin_3d && finite3(in.threat_origin) &&
        in.threat_origin.z > (in.origin.z + kProneMaxThreatElevU)) {
        return false;
    }
#endif
    const bool btc1_ok = behind_btc1_low_cover && threat_d >= kProneBtc1MinDistU && eff_rem_ms >= 1800;
    const bool open_ok = !behind_btc1_low_cover && (in.is_sniper || in.is_lmg) &&
                         threat_d >= kProneOpenMinDistU && eff_rem_ms >= 2400;
    if (!btc1_ok && !open_ok) return false;
    return check_prone_leg_room(in.origin, th_x, th_y, check_floor_ray_z);
}

inline std::int32_t estimate_gun_reload_ms(const ReloadTimeIn& rt) noexcept {
    const std::int32_t w_rel = rt.is_akimbo ? rt.dual_reload_ms : rt.reload_ms;
    const std::int32_t w_start = rt.is_akimbo ? rt.dual_reload_start_ms : rt.reload_start_ms;
    std::int32_t raw = w_rel > 0 ? w_rel : 2400;
    if (rt.is_shell_reload) {
        const int missing = (rt.clip_size > rt.clip_ammo) ? (rt.clip_size - rt.clip_ammo) : 1;
        const int shells = (missing < 2) ? missing : 2;
        raw = w_start + shells * (w_rel > 0 ? w_rel : 450);
    }
    const float soh_mult = (rt.has_soh && rt.can_fast_reload)
        ? clampf(rt.perk_weap_reload_mult, 0.25f, 1.0f)
        : 1.0f;
    return iroundf(static_cast<float>(raw) * soh_mult);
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

inline bool eval_swap_veto_with_cap(ReloadCoverState& st, const ReloadCoverIn& in) noexcept {
    if (in.pending_swap.weapon_state_r >= 1 && in.pending_swap.weapon_state_r <= 5) {
        st.swap_veto_since_ms = -1;
        return true;
    }
    if (in.pending_swap.use_planner_swap_signal || in.v2_enabled) {
        const bool pending = in.pending_swap.swap_pending_from_planner || in.pending_swap.want_secondary_swap;
        if (!pending) {
            st.swap_veto_since_ms = -1;
            return false;
        }
        if (st.swap_veto_since_ms < 0) st.swap_veto_since_ms = in.now_ms;
#ifdef RC_MUTANT_SWAP_VETO_NO_CAP
        return true;
#else
        if ((in.now_ms - st.swap_veto_since_ms) < kSwapVetoCapMs) return true;
        return false;  // Hard 350 ms fallback cap: fall through to ReloadCover
#endif
    }
    st.swap_veto_since_ms = -1;
    return is_pending_secondary_swap_veto(in.pending_swap);
}

// Read-only counterpart to eval_swap_veto_with_cap() for caller pre-checks (cover/mate gathering):
// matches the 350 ms fallback cap without mutating st.swap_veto_since_ms.
inline bool is_swap_veto_active(const ReloadCoverState& st,
                                const PendingSwapIn& pending_swap,
                                std::int32_t now_ms,
                                bool v2_enabled = false) noexcept {
    if (pending_swap.weapon_state_r >= 1 && pending_swap.weapon_state_r <= 5) {
        return true;
    }
    if (pending_swap.use_planner_swap_signal || v2_enabled) {
        const bool pending = pending_swap.swap_pending_from_planner || pending_swap.want_secondary_swap;
        if (!pending) return false;
        if (st.swap_veto_since_ms < 0) return true;
#ifdef RC_MUTANT_SWAP_VETO_NO_CAP
        (void)now_ms;
        return true;
#else
        return (now_ms - st.swap_veto_since_ms) < kSwapVetoCapMs;
#endif
    }
    return is_pending_secondary_swap_veto(pending_swap);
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
    using RS = botnav::hal::GameTraits::ReloadStates;
    ReloadTimeOut out{};
    const bool rel_r = (in.weapon_state_r >= RS::kReloading && in.weapon_state_r <= RS::kReloadEnd) ||
                       ((in.weapon_flags & 0x1u) != 0u);
    const bool rel_l = in.is_akimbo && (in.weapon_state_l >= RS::kReloading && in.weapon_state_l <= RS::kReloadEnd);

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
            if (in.weapon_time_r <= 0 && in.weapon_state_r < RS::kReloading) {
                raw_rem_ms = w_start_ms + w_rel_ms + w_end_ms;
            } else if (in.weapon_state_r == RS::kReloadStart || in.weapon_state_r == RS::kReloadStartInt) {
                raw_rem_ms = in.weapon_time_r + w_rel_ms + w_end_ms;
            } else {
                raw_rem_ms = in.weapon_time_r + w_end_ms;
            }
        } else {
            const int missing = (in.clip_size > in.clip_ammo) ? (in.clip_size - in.clip_ammo) : 1;
            const int avail = (in.stock_ammo > 0) ? in.stock_ammo : 1;
            const int shells_raw = (missing < avail) ? missing : avail;
            const int shells_rem = (shells_raw < 1) ? 1 : ((shells_raw > 8) ? 8 : shells_raw);
            if (in.weapon_time_r <= 0 && in.weapon_state_r < RS::kReloading) {
                raw_rem_ms = w_start_ms + shells_rem * w_rel_ms + w_end_ms;
            } else if (in.weapon_state_r == RS::kReloadStart || in.weapon_state_r == RS::kReloadStartInt) {
                raw_rem_ms = in.weapon_time_r + shells_rem * w_rel_ms + w_end_ms;
            } else if (in.weapon_state_r == RS::kReloadEnd) {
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
        st.swap_veto_since_ms = -1;
        return out;
    }

    // Shared threat vector and distance helpers (used by both proactive tuck and active reload cover).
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
                const float r = in.threat_yaw_deg * detail::kDeg2Rad;
                th_x = std::cos(r);
                th_y = std::sin(r);
            }
        } else {
            const float r = in.threat_yaw_deg * detail::kDeg2Rad;
            th_x = std::cos(r);
            th_y = std::sin(r);
        }
    }
    const float threat_d = (in.threat_dist_u < 9000.0f)
        ? in.threat_dist_u
        : ((in.has_threat && in.has_threat_origin_3d && orig_threat_d2 > 0.0f) ? orig_threat_d2 : 9999.0f);

    int los_rays_used = 0;

    auto find_best_cover = [&](float max_reach_u, float max_walk_ms, bool allow_near_btc1,
                               Vec3f& out_pt, float& out_d, bool& out_btc1) noexcept -> bool {
        if (!in.cands || in.cand_count == 0u || max_reach_u < kMinCandDistU) return false;
        const std::size_t clim = (in.cand_count < kMaxCoverCands) ? in.cand_count : kMaxCoverCands;
        bool found = false;
        float best_d = 1e9f;
        Vec3f best_pt{};
        bool best_btc1 = false;

        for (std::size_t i = 0u; i < clim; ++i) {
            const CoverCand& c = in.cands[i];
            if (!detail::finite3(c.pos)) continue;
            const float dx = c.pos.x - in.origin.x;
            const float dy = c.pos.y - in.origin.y;
            const float d = std::sqrt(dx * dx + dy * dy);
            const float min_d = (allow_near_btc1 && c.from_btc1_occluded) ? 0.0f : kMinCandDistU;
            if (d < min_d || d > max_reach_u || d >= best_d) continue;
            if (std::fabs(c.pos.z - in.origin.z) > kMaxCandDzU) continue;

            float end_z = c.pos.z;
            if (d >= 4.0f) {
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
                if (max_walk_ms > 0.0f && detail::est_walk_time_ms(d, in.walk_speed_u) > max_walk_ms) continue;
                if (detail::mate_too_close(c.pos, in.mates, in.mate_count)) continue;
                if (!check_floor_ray_z(ux, uy, 16.0f, d, &end_z)) continue;
                if (std::fabs(end_z - c.pos.z) > kMaxFloorZDeltaU) continue;
            }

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
            best_btc1 = c.from_btc1_occluded;
        }
        if (found) {
            out_pt = best_pt;
            out_d = best_d;
            out_btc1 = best_btc1;
        }
        return found;
    };

    auto fill_threat_look = [&](bool peek_edge) noexcept {
        Vec3f raw_pt{};
        bool have_pt = false;
        if (in.has_threat) {
            st.latched_has_threat = true;
            st.latched_has_threat_3d = in.has_threat_origin_3d && detail::finite3(in.threat_origin);
            st.latched_threat_origin = in.threat_origin;
            st.latched_threat_yaw_deg = in.threat_yaw_deg;
            have_pt = true;
            if (st.latched_has_threat_3d) {
                raw_pt = Vec3f{in.threat_origin.x, in.threat_origin.y, in.threat_origin.z + 48.0f};
            } else {
                raw_pt = Vec3f{
                    in.origin.x + th_x * 200.0f,
                    in.origin.y + th_y * 200.0f,
                    in.origin.z + 48.0f,
                };
            }
        }
#ifndef RC_MUTANT_DROPS_LATCHED_THREAT_LOOK
        else if (st.latched_has_threat) {
            have_pt = true;
            if (st.latched_has_threat_3d && detail::finite3(st.latched_threat_origin)) {
                raw_pt = Vec3f{
                    st.latched_threat_origin.x,
                    st.latched_threat_origin.y,
                    st.latched_threat_origin.z + 48.0f,
                };
            } else {
                const float r = st.latched_threat_yaw_deg * detail::kDeg2Rad;
                raw_pt = Vec3f{
                    in.origin.x + std::cos(r) * 200.0f,
                    in.origin.y + std::sin(r) * 200.0f,
                    in.origin.z + 48.0f,
                };
            }
        }
#endif
        if (!have_pt) return;
        out.want_threat_look = true;
        if (peek_edge && in.v2_enabled && detail::finite3(st.entry_origin)) {
            out.threat_look_pt = Vec3f{
                st.entry_origin.x + 0.35f * (raw_pt.x - st.entry_origin.x),
                st.entry_origin.y + 0.35f * (raw_pt.y - st.entry_origin.y),
                in.origin.z + 48.0f,
            };
        } else {
            out.threat_look_pt = raw_pt;
        }
    };

    auto fill_escape_look = [&](const Vec3f& step_pt, int fallback_side) noexcept {
#ifdef RC_MUTANT_ESCAPE_LOOK_UNSET
        (void)step_pt;
        (void)fallback_side;
        return;
#else
        if (in.rt.clip_ammo > 0 || !detail::finite3(in.origin) || !detail::finite3(step_pt)) {
            out.allow_partial_escape_look = false;
            out.escape_look_pt = Vec3f{};
            return;
        }
        const float sdx = step_pt.x - in.origin.x;
        const float sdy = step_pt.y - in.origin.y;
        const float slen = std::sqrt(sdx * sdx + sdy * sdy);
        float side_sgn = (fallback_side >= 0) ? 1.0f : -1.0f;
        float turn_deg = 45.0f;
        if (slen > 1.0f) {
            const float sx = sdx / slen;
            const float sy = sdy / slen;
            const float cos_d = detail::clampf(th_x * sx + th_y * sy, -1.0f, 1.0f);
            const float sin_d = th_x * sy - th_y * sx;
            const float delta_deg = std::atan2(sin_d, cos_d) * detail::kRad2Deg;
            const float abs_deg = std::fabs(delta_deg);
            if (std::fabs(sin_d) > 1e-3f) {
                side_sgn = (delta_deg >= 0.0f) ? 1.0f : -1.0f;
            }
            turn_deg = detail::clampf(35.0f + ((abs_deg - 45.0f) / 135.0f) * 20.0f, 35.0f, 55.0f);
        }
        const float rad = side_sgn * turn_deg * detail::kDeg2Rad;
        const float c = std::cos(rad);
        const float s = std::sin(rad);
        const float ex = th_x * c - th_y * s;
        const float ey = th_x * s + th_y * c;
        const Vec3f pt{
            in.origin.x + ex * 200.0f,
            in.origin.y + ey * 200.0f,
            in.origin.z + 48.0f,
        };
        if (detail::finite3(pt)) {
            out.allow_partial_escape_look = true;
            out.escape_look_pt = pt;
        }
#endif
    };

    auto start_juke_leg = [&](int side, bool fresh_entry) noexcept -> bool {
        const float sgn = (side >= 0) ? 1.0f : -1.0f;
        const float j01 = detail::episode_roll01(in.bot_ent ^ (side * 37), st.episode_seq, in.now_ms);
        const float leg_u = 60.0f + j01 * 35.0f;  // 60..95 u
        // Lateral / diagonal-back angles (45..85 deg off threat axis).
        constexpr float kSin65 = 0.90630779f, kCos65 = 0.42261826f;
        constexpr float kSin80 = 0.98480775f, kCos80 = 0.17364818f;
        constexpr float kDiag  = 0.70710678f;
        const float dirs[6][2] = {
            {-kCos65 * th_x - sgn * kSin65 * th_y, -kCos65 * th_y + sgn * kSin65 * th_x},
            {-kCos80 * th_x - sgn * kSin80 * th_y, -kCos80 * th_y + sgn * kSin80 * th_x},
            {-kDiag  * th_x - sgn * kDiag  * th_y, -kDiag  * th_y + sgn * kDiag  * th_x},
            {-kCos65 * th_x + sgn * kSin65 * th_y, -kCos65 * th_y - sgn * kSin65 * th_x},
            {-kCos80 * th_x + sgn * kSin80 * th_y, -kCos80 * th_y - sgn * kSin80 * th_x},
            {-th_x, -th_y},
        };
        for (int k = 0; k < 6; ++k) {
            const float dx = dirs[k][0];
            const float dy = dirs[k][1];
            float end_z = in.origin.z;
            if (!check_floor_ray_z(dx, dy, 16.0f, leg_u, &end_z)) continue;
            const Vec3f cand{in.origin.x + dx * leg_u, in.origin.y + dy * leg_u, end_z};
            if (detail::mate_too_close(cand, in.mates, in.mate_count)) continue;
#ifndef RC_MUTANT_STEPS_TOWARD_ENEMY
            if (in.has_threat_origin_3d && orig_threat_d2 > 1.0f) {
                if (detail::dist2d(cand, in.threat_origin) < orig_threat_d2 - 12.0f) continue;
            }
#endif
            st.mode = ReloadCoverMode::kJuke;
            st.step_to = cand;
            st.reached_cover = false;
            st.step_from_btc1 = false;
            st.juke_side = (k < 3) ? side : -side;
            st.juke_leg_start_ms = in.now_ms;
            st.juke_leg_commit_ms = kJukeCommitMinMs +
                detail::iroundf(j01 * static_cast<float>(kJukeCommitMaxMs - kJukeCommitMinMs));
            out.active = true;
            out.mode = st.mode;
            out.tier = st.tier;
            out.pause_stuck_clock = true;
            out.want_step = true;
            out.step_to = cand;
            out.fm_flags = detail::build_step_flags(false);  // Full standing speed; never slow crouch-walk
            out.hold_crouch = false;
            out.hold_prone = false;
            fill_escape_look(cand, st.juke_side);
            st.did_displace = true;
            st.was_active = true;
            if (fresh_entry) out.counted_juke = true;
            return true;
        }
        return false;
    };

    // -------------------------------------------------------------------------
    // 0. Proactive mid-fight cover tuck ABOVE !rt.reloading_blocked early return (v2 only).
    // -------------------------------------------------------------------------
    if (!rt.reloading_blocked) {
        st.sprint_cancel_since_ms = -1;
        st.sprint_cancel_need_yaw = false;

        if (!in.v2_enabled) {
            detail::finish_active_episode(st, out);
            st.was_reloading = false;
            st.episode_decided = false;
            st.episode_accepted = false;
            st.episode_soh_skipped = false;
            st.swap_veto_since_ms = -1;
            return out;
        }

        // 0a. Maintain or instantly abort an active kProactiveTuck.
        if (st.mode == ReloadCoverMode::kProactiveTuck) {
            const bool pulse_timed_out =
                (st.proactive_pulse_since_ms >= 0 && (in.now_ms - st.proactive_pulse_since_ms) >= kProactivePulseTimeoutMs);
            const bool walk_timed_out = (in.now_ms - st.active_start_ms) >= kProactiveWalkCeilingMs;
            const bool threat_abort =
#ifdef RC_MUTANT_PROACTIVE_NO_INSTANT_ABORT
                false;
#else
                (in.threat_visible_now || in.visible_enemy_count >= 2 || in.took_damage_ms > st.active_start_ms);
#endif
            const bool abort_now =
                threat_abort ||
#ifndef RC_MUTANT_PROACTIVE_IGNORES_LOW_CLIP
                !in.low_clip_reload_enabled ||
#endif
                in.hard_veto || !in.on_ground || in.anchored || in.oor_stalk_active ||
                !in.has_threat || in.rt.stock_ammo <= 0 ||
                (in.rt.clip_size > 0 && in.rt.clip_ammo >= in.rt.clip_size) ||
                pulse_timed_out || walk_timed_out;
            if (abort_now) {
                if (pulse_timed_out || walk_timed_out) {
                    st.proactive_cooldown_until_ms = in.now_ms + kProactiveCooldownMs;
                }
                detail::finish_active_episode(st, out);
                st.was_reloading = false;
                return out;
            }

            out.active = true;
            out.mode = ReloadCoverMode::kProactiveTuck;
            out.pause_stuck_clock = true;
            st.was_active = true;
            const float rem_d = detail::dist2d(st.step_to, in.origin);
            if (rem_d <= kArriveTuckDistU) st.reached_cover = true;
            if (!st.reached_cover) {
                out.want_step = true;
                out.step_to = st.step_to;
                out.fm_flags = detail::build_step_flags(false);
                out.hold_crouch = false;
                st.did_displace = true;
                fill_threat_look(false);
            } else {
                out.want_fm_off = true;
                out.hold_crouch = true;
                fill_threat_look(true);
                if (!in.threat_visible_now && !in.is_sprinting && !in.hands_busy) {
                    out.want_reload_pulse = true;
                    if (st.proactive_pulse_since_ms < 0) st.proactive_pulse_since_ms = in.now_ms;
                }
            }
            return out;
        }

        // If a normal reload just completed, close out the reload episode cleanly.
        if (st.was_reloading) {
            detail::finish_active_episode(st, out);
            st.was_reloading = false;
            st.episode_decided = false;
            st.episode_accepted = false;
            st.episode_soh_skipped = false;
            st.swap_veto_since_ms = -1;
            return out;
        }

        // 0b. Fresh proactive tuck entry during mid-fight LOS break (!threat_visible_now).
        const bool swap_veto = eval_swap_veto_with_cap(st, in);
#ifdef RC_MUTANT_PROACTIVE_IGNORES_LOW_CLIP
        const bool allow_proactive_low_clip = true;
#else
        const bool allow_proactive_low_clip = in.low_clip_reload_enabled;
#endif
        if (allow_proactive_low_clip &&
            in.has_threat && !in.threat_visible_now && in.visible_enemy_count < 2 &&
            !in.anchored && !in.hard_veto && in.on_ground && !in.oor_stalk_active && !swap_veto &&
            in.now_ms >= st.proactive_cooldown_until_ms &&
            in.rt.clip_size > 0 && in.rt.clip_ammo > 0 && in.rt.clip_ammo < in.rt.clip_size &&
            in.rt.stock_ammo > 0 && in.cands && in.cand_count > 0u) {
            std::int32_t ttc_ms = 0;
            if (threat_d >= 300.0f && in.target_no_trace_ms >= 250) {
                ttc_ms = detail::iroundf((threat_d / 0.25f) + 0.55f * static_cast<float>(in.target_no_trace_ms - 250));
            }
            const bool lmg_deep = in.is_lmg && in.rt.clip_ammo <= 10 && threat_d >= 600.0f &&
                                  (!in.threat_visible_now || !in.target_hit_recently);

            botrel::ReloadEvalIn ein{};
            ein.clip_ammo = in.rt.clip_ammo;
            ein.clip_size = in.rt.clip_size;
            ein.reserve_ammo = in.rt.stock_ammo;
            ein.eff_reload_ms = detail::estimate_gun_reload_ms(in.rt);
            ein.reload_by_shell = in.rt.is_shell_reload;
            ein.is_lmg = in.is_lmg;
            ein.ttc_ms = ttc_ms;
            ein.has_target = true;
            ein.is_single_life = in.is_single_life;
            ein.lmg_deep_eligible = lmg_deep;
            ein.archetype_id = in.archetype_id;
            ein.use_skill_sheet = in.use_skill_sheet;
            ein.unfair = in.unfair;
            ein.habits = in.habits;
            ein.game_sense = in.game_sense;
            const botrel::ReloadEvalOut ev = botrel::eval_reload_opportunity(ein);
            if (ev.decision == botrel::ReloadDecision::kReloadCoverTuck) {
                const float reach_u = in.is_lmg ? 160.0f : ((in.archetype_id == kArchRusher) ? 80.0f : 120.0f);
                Vec3f best_pt{};
                float best_d = 0.0f;
                bool best_btc1 = false;
                if (find_best_cover(reach_u, 0.0f, false, best_pt, best_d, best_btc1)) {
                    st.mode = ReloadCoverMode::kProactiveTuck;
                    st.entry_origin = in.origin;
                    st.step_to = best_pt;
                    st.step_from_btc1 = best_btc1;
                    st.reached_cover = (best_d <= kArriveTuckDistU);
                    st.active_start_ms = in.now_ms;
                    st.proactive_pulse_since_ms = -1;
                    st.was_active = true;
                    out.active = true;
                    out.mode = st.mode;
                    out.pause_stuck_clock = true;
                    out.counted_proactive = true;
                    if (!st.reached_cover) {
                        out.want_step = true;
                        out.step_to = best_pt;
                        out.fm_flags = detail::build_step_flags(false);
                        st.did_displace = true;
                        fill_threat_look(false);
                    } else {
                        out.want_fm_off = true;
                        out.hold_crouch = true;
                        fill_threat_look(true);
                        if (!in.is_sprinting && !in.hands_busy) {
                            out.want_reload_pulse = true;
                            st.proactive_pulse_since_ms = in.now_ms;
                        }
                    }
                    return out;
                }
            }
        }

        detail::finish_active_episode(st, out);
        st.was_reloading = false;
        st.episode_decided = false;
        st.episode_accepted = false;
        st.episode_soh_skipped = false;
        return out;
    }

    // -------------------------------------------------------------------------
    // 1. Track reload episode rising edge (!was_reloading -> reloading_blocked).
    // -------------------------------------------------------------------------
    if (!st.was_reloading) {
        const bool from_proactive = (in.v2_enabled && st.mode == ReloadCoverMode::kProactiveTuck);
        st.was_reloading = true;
        ++st.episode_seq;
        st.episode_start_ms = in.now_ms;
        st.episode_start_clip_ammo = in.rt.clip_ammo;
        st.episode_soh_skipped = false;
        st.prone_failed_this_episode = false;
        st.flushed_this_episode = false;
        st.sprint_cancel_since_ms = -1;
        st.sprint_cancel_need_yaw = false;
        st.proactive_pulse_since_ms = -1;
        if (from_proactive) {
            st.mode = ReloadCoverMode::kTuck;
            st.episode_decided = true;
            st.episode_accepted = true;
            st.tier = (rt.tier > 0) ? rt.tier : 1;
            st.active_start_ms = in.now_ms;
            st.proactive_cooldown_until_ms = in.now_ms + kProactiveCooldownMs;
        } else {
            st.episode_decided = false;
            st.episode_accepted = false;
            st.mode = ReloadCoverMode::kNone;
            st.reached_cover = false;
            st.step_from_btc1 = false;
            st.entry_origin = in.origin;
            st.tier = 0;
            st.latched_has_threat = false;
            st.latched_has_threat_3d = false;
            st.latched_threat_origin = Vec3f{};
            st.latched_threat_yaw_deg = 0.0f;
        }
    }

    // Hard vetoes, time-capped secondary swap veto, airborne, or shell_snap_cancel yield immediately.
    if (in.hard_veto || eval_swap_veto_with_cap(st, in) ||
        !in.on_ground || rt.shell_snap_cancel_yield) {
        detail::finish_active_episode(st, out);
        return out;
    }

    // -------------------------------------------------------------------------
    // 2. Active Sprint-Cancel (partial reload emergency abort + ammo-add trailing cancel, v2 only).
    // -------------------------------------------------------------------------
    if (in.v2_enabled && !in.anchored && !in.rt.is_shell_reload) {
        if (st.sprint_cancel_since_ms >= 0) {
            if ((in.now_ms - st.sprint_cancel_since_ms) < kSprintCancelMaxPulseMs) {
                out.active = true;
                out.mode = st.mode;
                out.tier = rt.tier;
                out.want_sprint_cancel = true;
                out.want_sprint_cancel_yaw = st.sprint_cancel_need_yaw;
                out.sprint_cancel_yaw_deg = st.sprint_cancel_yaw_deg;
                out.want_step = true;
                out.step_to = st.sprint_cancel_step_to;
                out.fm_flags = kFmFlagCombat | kFmFlagSprint;
                out.hold_crouch = false;
                out.hold_prone = false;
                out.pause_stuck_clock = true;
                st.was_active = true;
                st.did_displace = true;
                fill_threat_look(false);
                return out;
            }
            // Hard 200 ms pulse cap expired -> disarm sprint pulse & arm 1500 ms cooldown.
            st.sprint_cancel_since_ms = -1;
            st.sprint_cancel_need_yaw = false;
            st.sprint_cancel_cooldown_until_ms = in.now_ms + kSprintCancelCooldownMs;
        } else if (in.has_threat && in.now_ms >= st.sprint_cancel_cooldown_until_ms) {
            const bool partial_emerg =
                in.rt.clip_ammo >= 3 && rt.eff_rem_ms >= 700 &&
                ((in.threat_visible_now && threat_d < 260.0f) ||
                 (in.took_damage_ms > st.episode_start_ms && threat_d < 320.0f));
            const bool ammo_add_trail =
                !partial_emerg &&
                in.rt.clip_ammo > st.episode_start_clip_ammo &&
                rt.eff_rem_ms >= 380;

            if (partial_emerg || ammo_add_trail) {
                const float sk = in.use_skill_sheet
                    ? detail::clampf(0.55f * in.habits + 0.45f * in.reflexes, 0.0f, 100.0f)
                    : 50.0f;
                const float prob = partial_emerg
                    ? (in.unfair ? 0.95f : detail::curve3(sk, 0.15f, 0.55f, 0.90f))
                    : (in.unfair ? 0.95f : detail::curve4_ammo_cancel(sk));
                const float sc_roll = detail::episode_roll01(
                    in.bot_ent ^ (ammo_add_trail ? 0x1337 : 0x7331), st.episode_seq, st.episode_start_ms);

                if (sc_roll < prob) {
                    // Pick a floor-checked step within +-25 deg of cur_yaw so FastMove sprint_keep_allowed (<=30 deg) passes.
                    static constexpr float kFwdOffsetsDeg[5] = {0.0f, 15.0f, -15.0f, 25.0f, -25.0f};
                    bool found_step = false;
                    bool need_yaw = false;
                    float chosen_yaw = in.cur_yaw_deg;
                    Vec3f chosen_pt{};
                    for (int k = 0; k < 5; ++k) {
                        const float yaw = in.cur_yaw_deg + kFwdOffsetsDeg[k];
                        const float rad = yaw * detail::kDeg2Rad;
                        const float dx = std::cos(rad);
                        const float dy = std::sin(rad);
                        float end_z = in.origin.z;
                        if (check_floor_ray_z(dx, dy, 14.0f, 28.0f, &end_z) &&
                            std::fabs(end_z - in.origin.z) <= kMaxFloorZDeltaU) {
                            found_step = true;
                            chosen_yaw = yaw;
                            chosen_pt = Vec3f{in.origin.x + dx * 48.0f, in.origin.y + dy * 48.0f, end_z};
                            break;
                        }
                    }

                    // For trailing ammo-add cancel: skip if hugging tight cover (forward floor <28 u blocked)
                    // or if stepping forward out of a reached tuck would expose the bot to open LOS.
                    bool skip_trailing = false;
#ifndef RC_MUTANT_TRAILING_CANCEL_WALL_LUNGE
                    if (ammo_add_trail) {
                        if (!found_step) {
                            skip_trailing = true;
                        } else if (st.mode == ReloadCoverMode::kTuck && st.reached_cover &&
                                   in.has_threat_origin_3d && los_rays_used < kMaxLosRaysPerDecision) {
                            ++los_rays_used;
                            const Vec3f step_eye{chosen_pt.x, chosen_pt.y, chosen_pt.z + 40.0f};
                            const Vec3f threat_eye{in.threat_origin.x, in.threat_origin.y, in.threat_origin.z + 56.0f};
                            if (los_clear(step_eye, threat_eye)) skip_trailing = true;
                        }
                    }
#endif
                    // Emergency partial-reload abort facing a wall <28 u: search wider open floor & turn view_yaw 1-2 ticks.
                    if (!found_step && (partial_emerg || !skip_trailing)) {
                        static constexpr float kWideOffsetsDeg[7] = {60.0f, -60.0f, 90.0f, -90.0f, 135.0f, -135.0f, 180.0f};
                        for (int k = 0; k < 7; ++k) {
                            const float yaw = in.cur_yaw_deg + kWideOffsetsDeg[k];
                            const float rad = yaw * detail::kDeg2Rad;
                            const float dx = std::cos(rad);
                            const float dy = std::sin(rad);
                            float end_z = in.origin.z;
                            if (check_floor_ray_z(dx, dy, 14.0f, 28.0f, &end_z) &&
                                std::fabs(end_z - in.origin.z) <= kMaxFloorZDeltaU) {
                                found_step = true;
                                need_yaw = true;
                                chosen_yaw = yaw;
                                chosen_pt = Vec3f{in.origin.x + dx * 48.0f, in.origin.y + dy * 48.0f, end_z};
                                break;
                            }
                        }
                    }

                    if (found_step && !skip_trailing) {
                        st.sprint_cancel_since_ms = in.now_ms;
                        st.sprint_cancel_cooldown_until_ms = in.now_ms + kSprintCancelCooldownMs;
                        st.sprint_cancel_is_ammo_add = ammo_add_trail;
                        st.sprint_cancel_step_to = chosen_pt;
                        st.sprint_cancel_need_yaw = need_yaw;
                        st.sprint_cancel_yaw_deg = chosen_yaw;
                        out.active = true;
                        out.mode = st.mode;
                        out.tier = rt.tier;
                        out.want_sprint_cancel = true;
                        out.want_sprint_cancel_yaw = need_yaw;
                        out.sprint_cancel_yaw_deg = chosen_yaw;
                        out.want_step = true;
                        out.step_to = chosen_pt;
                        out.fm_flags = kFmFlagCombat | kFmFlagSprint;
                        out.hold_crouch = false;
                        out.hold_prone = false;
                        out.pause_stuck_clock = true;
                        out.counted_sprint_cancel = partial_emerg;
                        out.counted_ammo_cancel = ammo_add_trail;
                        st.was_active = true;
                        st.did_displace = true;
                        fill_threat_look(false);
                        return out;
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. Zone 0 Barrel-Stuffing & Explicit Panic Melee Rush (v2 only).
    // -------------------------------------------------------------------------
    if (in.v2_enabled && in.has_threat && in.threat_visible_now && in.allow_combat_melee && !in.anchored) {
        const float max_dry_rush_u = in.is_t4_game ? 140.0f : 180.0f;
        const bool barrel_stuff = (threat_d < 130.0f);
        bool dry_rush = false;
        if (!barrel_stuff && threat_d <= max_dry_rush_u && in.rt.clip_ammo <= 0 &&
            !in.pending_swap.has_viable_secondary && rt.eff_rem_ms >= 1000) {
            const float mr = detail::episode_roll01(in.bot_ent ^ 0xBEEF, st.episode_seq, st.episode_start_ms);
            const bool aggro_arch = (in.archetype_id == kArchRusher || in.archetype_id == kArchRambo);
            dry_rush = (threat_d < 150.0f) || aggro_arch || (mr < 0.65f);
        }
        if (barrel_stuff || dry_rush) {
            detail::finish_active_episode(st, out);
            out.active = true;
            out.tier = rt.tier;
            out.want_panic_melee_rush = true;
            out.want_step = true;
            out.step_to = (in.has_threat_origin_3d && detail::finite3(in.threat_origin))
                ? in.threat_origin
                : Vec3f{in.origin.x + th_x * 96.0f, in.origin.y + th_y * 96.0f, in.origin.z};
            out.fm_flags = kFmFlagCombat | kFmFlagSprint;
            out.hold_crouch = false;
            out.hold_prone = false;
            out.pause_stuck_clock = true;
            out.counted_panic_melee = true;
            fill_threat_look(false);
            return out;
        }
    }

    // -------------------------------------------------------------------------
    // 4. Continue an already-active reload-cover episode until pop-up, flush, or ceiling.
    // -------------------------------------------------------------------------
    if (st.mode != ReloadCoverMode::kNone) {
        const std::int32_t elapsed_ms = in.now_ms - st.active_start_ms;
        const std::int32_t popup_ms = detail::compute_popup_ms(in, st);
        if (elapsed_ms < 0 || elapsed_ms >= kHardCeilingMs || rt.eff_rem_ms <= popup_ms) {
            detail::finish_active_episode(st, out);
            return out;
        }

        // Compromised-cover flush (v2): taking gunfire or enemy pushing <240 u visible breaks stationary cover.
        // Guarded by !st.flushed_this_episode and only counts/latches once an escape branch actually commits.
        if (in.v2_enabled &&
#ifndef RC_MUTANT_FLUSH_RECOUNTS_OR_UNCOMMITTED
            !st.flushed_this_episode &&
#endif
            (st.mode == ReloadCoverMode::kTuck ||
             st.mode == ReloadCoverMode::kProne ||
             st.mode == ReloadCoverMode::kDuck)) {
            const bool shot_in_cover = (in.took_damage_ms > st.active_start_ms + 150);
            const bool enemy_pushed = (in.has_threat && in.threat_visible_now && threat_d < kZone1MaxDistU);
            const bool prone_invalid = (st.mode == ReloadCoverMode::kProne) &&
                (in.visible_enemy_count >= 2 || in.prone_use_level <= 0 || in.calm_feet || in.pre_foliage_floor != 0);
#ifndef RC_MUTANT_NO_COMPROMISED_FLUSH
            if (shot_in_cover || enemy_pushed || prone_invalid) {
#ifdef RC_MUTANT_FLUSH_RECOUNTS_OR_UNCOMMITTED
                st.flushed_this_episode = true;
                out.counted_flush = true;
#endif
                if (in.anchored) {
                    if (st.mode == ReloadCoverMode::kProne) {
                        st.mode = ReloadCoverMode::kDuck;
                        out.active = true;
                        out.mode = st.mode;
                        out.tier = st.tier;
                        out.want_fm_off = true;
                        out.hold_crouch = true;
                        out.pause_stuck_clock = true;
                        st.was_active = true;
                        fill_threat_look(false);
                        return out;
                    }
                } else {
                    // Try adjacent cover dash <=110 u (standing), else smooth kJuke.
                    Vec3f dash_pt{};
                    float dash_d = 0.0f;
                    bool dash_btc1 = false;
                    if (!shot_in_cover && find_best_cover(kZone1CoverReachU, 0.0f, false, dash_pt, dash_d, dash_btc1)) {
                        st.flushed_this_episode = true;
                        out.counted_flush = true;
                        st.mode = ReloadCoverMode::kTuck;
                        st.step_to = dash_pt;
                        st.entry_origin = in.origin;
                        st.step_from_btc1 = dash_btc1;
                        st.reached_cover = false;
                        st.active_start_ms = in.now_ms;
                        out.active = true;
                        out.mode = st.mode;
                        out.tier = st.tier;
                        out.want_step = true;
                        out.step_to = dash_pt;
                        out.fm_flags = detail::build_step_flags(false);
                        out.hold_crouch = false;
                        out.pause_stuck_clock = true;
                        st.was_active = true;
                        st.did_displace = true;
                        const int dside = (((in.bot_ent ^ static_cast<int>(st.episode_seq)) & 1) != 0) ? 1 : -1;
                        fill_escape_look(dash_pt, dside);
                        fill_threat_look(false);
                        return out;
                    }
                    const int side = (((in.bot_ent ^ static_cast<int>(st.episode_seq)) & 1) != 0) ? 1 : -1;
                    if (start_juke_leg(side, true)) {
                        st.flushed_this_episode = true;
                        out.counted_flush = true;
                        fill_threat_look(false);
                        return out;
                    }
                    if (prone_invalid) {
                        st.mode = ReloadCoverMode::kDuck;
                        out.active = true;
                        out.mode = st.mode;
                        out.tier = st.tier;
                        out.want_fm_off = true;
                        out.hold_crouch = true;
                        out.pause_stuck_clock = true;
                        st.was_active = true;
                        fill_threat_look(false);
                        return out;
                    }
                }
            }
#else
            (void)shot_in_cover;
            (void)enemy_pushed;
            (void)prone_invalid;
#endif
        }

        out.active = true;
        out.mode = st.mode;
        out.tier = st.tier;
        out.pause_stuck_clock = true;
        st.was_active = true;

        if (st.mode == ReloadCoverMode::kTuck) {
            const float rem_d = detail::dist2d(st.step_to, in.origin);
            if (rem_d <= kArriveTuckDistU) st.reached_cover = true;
            if (st.reached_cover || in.anchored) {
                if (in.anchored && !st.reached_cover) st.mode = ReloadCoverMode::kDuck;
                // On arrival at a .btc1 low-cover spot at safe range, optionally drop prone if all guards pass.
                if (st.mode == ReloadCoverMode::kTuck && st.reached_cover && st.step_from_btc1 &&
                    detail::can_reload_prone(in, st, rt.eff_rem_ms, threat_d, true, th_x, th_y, check_floor_ray_z)) {
                    st.mode = ReloadCoverMode::kProne;
                    st.prone_start_ms = in.now_ms;
                    out.mode = st.mode;
                    out.want_fm_off = true;
                    out.hold_prone = true;
                    out.hold_crouch = false;
                    out.counted_prone = true;
                    fill_threat_look(true);
                    return out;
                }
                out.mode = st.mode;
                out.want_fm_off = true;
                out.hold_crouch = true;
                fill_threat_look(st.mode == ReloadCoverMode::kTuck && st.reached_cover);
            } else {
                const bool crouch_step = (!in.v2_enabled || !(in.threat_visible_now && threat_d < kZone1MaxDistU)) &&
                                         (rem_d <= kCrouchStepCutoffU);
                out.want_step = true;
                out.step_to = st.step_to;
                out.fm_flags = detail::build_step_flags(crouch_step);
                out.hold_crouch = crouch_step;
                if (in.v2_enabled && !crouch_step && in.threat_visible_now && threat_d < kZone1MaxDistU) {
                    const int dside = (((in.bot_ent ^ static_cast<int>(st.episode_seq)) & 1) != 0) ? 1 : -1;
                    fill_escape_look(st.step_to, dside);
                }
                st.did_displace = true;
                fill_threat_look(false);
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
            fill_threat_look(false);
        } else if (st.mode == ReloadCoverMode::kJuke) {
            if (in.anchored) {
                st.mode = ReloadCoverMode::kDuck;
                out.mode = st.mode;
                out.want_fm_off = true;
                out.hold_crouch = true;
                fill_threat_look(false);
                return out;
            }
            const float rem_d = detail::dist2d(st.step_to, in.origin);
            const std::int32_t leg_elapsed = in.now_ms - st.juke_leg_start_ms;
            if (leg_elapsed >= st.juke_leg_commit_ms && rem_d <= kArriveBackstepDistU) {
                // Commit window met and leg arrived -> smoothly flip side for next committed leg.
                if (start_juke_leg(-st.juke_side, false)) {
                    fill_threat_look(false);
                    return out;
                }
            }
            out.want_step = true;
            out.step_to = st.step_to;
            out.fm_flags = detail::build_step_flags(false);
            out.hold_crouch = false;
            out.hold_prone = false;
            fill_escape_look(st.step_to, st.juke_side);
            st.did_displace = true;
            fill_threat_look(false);
        } else if (st.mode == ReloadCoverMode::kProne) {
#ifndef RC_MUTANT_PRONE_NO_450MS_FALLBACK
            if (!in.is_prone_actual && (in.now_ms - st.prone_start_ms) >= kProneWatchdogMs) {
                st.prone_failed_this_episode = true;
                st.mode = ReloadCoverMode::kDuck;
                out.mode = st.mode;
                out.want_fm_off = true;
                out.hold_crouch = true;
                out.hold_prone = false;
                fill_threat_look(st.reached_cover);
                return out;
            }
#endif
            out.want_fm_off = true;
            out.hold_prone = true;
            out.hold_crouch = false;
            fill_threat_look(st.reached_cover);
        } else {
            out.want_fm_off = true;
            out.hold_crouch = true;
            fill_threat_look(false);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 5. Fresh decision: requires real combat threat and not yet decided for this episode.
    // -------------------------------------------------------------------------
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
    st.entry_origin = in.origin;
    st.reached_cover = false;
    st.step_from_btc1 = false;
    st.was_active = true;
    out.active = true;
    out.tier = rt.tier;
    out.pause_stuck_clock = true;
    fill_threat_look(false);

    // Objective anchor rule: never walk off a flag/HQ/bomb mid-capture; crouch in place.
    if (in.anchored) {
        st.mode = ReloadCoverMode::kDuck;
        out.mode = st.mode;
        out.want_fm_off = true;
        out.hold_crouch = true;
        out.counted_duck = true;
        return out;
    }

    // Zone 1 close pressure (130-240 u & visible, v2): veto stationary kDuck & slow crouch-walk.
    if (in.v2_enabled && in.threat_visible_now && threat_d < kZone1MaxDistU) {
        // 1) Turn & dash to adjacent LOS-breaking cover (<=110 u) standing at full walk speed.
        Vec3f best_pt{};
        float best_d = 0.0f;
        bool best_btc1 = false;
        if (find_best_cover(kZone1CoverReachU, 0.0f, false, best_pt, best_d, best_btc1)) {
            st.mode = ReloadCoverMode::kTuck;
            st.step_to = best_pt;
            st.step_from_btc1 = best_btc1;
            out.mode = st.mode;
            out.want_step = true;
            out.step_to = best_pt;
            out.fm_flags = detail::build_step_flags(false);  // Full standing speed
            out.hold_crouch = false;
            const int dside = (((in.bot_ent ^ static_cast<int>(st.episode_seq)) & 1) != 0) ? 1 : -1;
            fill_escape_look(best_pt, dside);
            st.did_displace = true;
            out.counted_tuck = true;
            return out;
        }
#ifndef RC_MUTANT_ZONE1_DUCKS_STATIONARY
        // 2) Smooth lateral/diagonal-back juke (450-650 ms minimum leg commit, standing full speed).
        const int side = (((in.bot_ent ^ static_cast<int>(st.episode_seq)) & 1) != 0) ? 1 : -1;
        if (start_juke_leg(side, true)) {
            return out;
        }
#endif
        // Only if completely boxed in on all floor rays, fall back to crouch.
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
    {
        Vec3f best_pt{};
        float best_d = 0.0f;
        bool best_btc1 = false;
        if (find_best_cover(max_tuck_u, max_walk_budget_ms, in.v2_enabled, best_pt, best_d, best_btc1)) {
            // If already right behind a .btc1 low-cover spot at >=420 u and prone is allowed, drop straight to prone.
            if (in.v2_enabled && best_btc1 && best_d <= kArriveTuckDistU &&
                detail::can_reload_prone(in, st, rt.eff_rem_ms, threat_d, true, th_x, th_y, check_floor_ray_z)) {
                st.mode = ReloadCoverMode::kProne;
                st.step_to = best_pt;
                st.step_from_btc1 = true;
                st.reached_cover = true;
                st.prone_start_ms = in.now_ms;
                out.mode = st.mode;
                out.want_fm_off = true;
                out.hold_prone = true;
                out.hold_crouch = false;
                out.counted_prone = true;
                fill_threat_look(true);
                return out;
            }
            st.mode = ReloadCoverMode::kTuck;
            st.step_to = best_pt;
            st.step_from_btc1 = best_btc1;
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

    // Open-ground prone (v2): STRICTLY snipers & belt-fed LMGs at >=1100 u with >=2400 ms remaining.
    if (detail::can_reload_prone(in, st, rt.eff_rem_ms, threat_d, false, th_x, th_y, check_floor_ray_z)) {
        st.mode = ReloadCoverMode::kProne;
        st.prone_start_ms = in.now_ms;
        out.mode = st.mode;
        out.want_fm_off = true;
        out.hold_prone = true;
        out.hold_crouch = false;
        out.counted_prone = true;
        return out;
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
