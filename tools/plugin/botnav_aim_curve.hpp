#pragma once
// botnav_aim_curve.hpp -- Stage 4A 3 ms zero-alloc human aim-curve & combat-button executor
// (human aim-curve motor model).
//
// Shared header included by BOTH 3 ms bottickfix.dll and 50 ms botnav.dll / offline host tests.
// Pure engine-free C++20, zero Windows/IW5 headers, zero heap allocations, pure LF, MSVC /W4 /WX.
//
// Path (b) ABCurves-inspired ProDMP motor model:
//   - Decouples 50 ms intent/trajectory planning (botnav_body_planner.hpp) from 3 ms biomechanical
//     execution (this header).
//   - Asymmetric Fitts's-law minimum-jerk ballistic flicks (velocity peak at u ~= 0.39) with C1
//     initial-velocity continuity, deterministic-per-flick wrist arc curvature sin(pi*u), Meyer
//     skill-scaled primary overshoot + corrective submovement, visuomotor pursuit with reversal lag,
//     and continuous Lissajous hand sway.
//   - Proven damped spring fallback (AIM_CURVE_SPRING) when bots_aim_curve == 0.
//   - IW5 Engine Guardrails (verified against engine binary):
//       1) 0x4283c0 hipfire spread decay: full ADS (ps+0x378 >= 1.0f) & non-combat look run at full
//          smooth 3 ms; non-ADS combat honors combat_view_mode (0=3ms+deadband, 1=50ms piece0,
//          2=hip_step_stride) and freezes bit-identical 16-bit cmd.angles when within settle_deadband_deg.
//       2) 5-tier view priority (VIEW_YIELD_REMOTE > VIEW_HARD_MOVEMENT_LOCK > VIEW_HANDS_HARD_OVERRIDE
//          > VIEW_COMBAT_AIM > VIEW_NONCOMBAT_LOOK); FLAG_LADDER_CATCH snaps in 1 tick, never overridden.
//       3) Monotonic pulse_gen single-edge button executor (NO 6 ms autonomous semi-auto toggle) and
//          0x421750 melee lunge guard (cmd+0x20 sanitized to 0x7ff unless explicitly lunging valid slot).

#include "bot_body_abi.hpp"

#include <bit>
#include <cmath>
#include <cstdint>

namespace botbody {

constexpr float kAimPi = 3.14159265358979323846f;
constexpr float kShortToDeg = 360.0f / 65536.0f;

// v3 Step 1/3 internal AimCurvePlan::plan_flags bits (bits 0..1 owned by bot_body_abi.hpp)
constexpr uint32_t kAimPlanFlagMousepadLift  = 1u << 2;  // multi-stroke mousepad lift when turn > 95*sens
constexpr uint32_t kAimPlanFlagPostKillDip   = 1u << 3;  // 150-200 ms post-kill confirm/recoil relax beat
constexpr uint32_t kAimPlanFlagPointBlankUrg = 1u << 4;  // <160 u urgency boost so 0.55 Actual Bot never deadlocks
constexpr uint32_t kAimPlanFlagScopedOptic   = 1u << 5;  // scoped optic (fov <= 30 deg / black-mask -> full check-tuck)
constexpr uint32_t kAimPlanFlagPanicFlail    = 1u << 6;  // Bad Hands 2-stage Windshield-Wiper flail (zero ABI change!)
constexpr uint32_t kAimPlanFlagPanicDirNeg   = 1u << 7;  // original turn yaw sign (<0) for Sec 5 #3 impulse floor
constexpr uint32_t kAimPlanPanicMinErrShift  = 8u;       // 5-bit [0..30] deg panic impulse floor (bits 8..12)
constexpr uint32_t kAimPlanPanicMinErrMask   = 0x1Fu << kAimPlanPanicMinErrShift;
constexpr uint32_t kAimPlanFlagPanicCap16    = 1u << 13; // 0 = 24 deg Rookie cap, 1 = 16 deg Casual cap
constexpr uint32_t kAimPlanFlagHastyOvershoot = 1u << 14; // >45 deg micro-overshoot (excl. PanicFlail; bits 8..12 = ov_deg/0.25)
constexpr uint32_t kAimPlanFlagTurretMount    = 1u << 15; // WS-C: Seat-1 tank cupola MG (no mousepad lift, 260/180 deg/s skill-scaled cap, live view resync)
constexpr float    kTurretPitchCapDps         = 180.0f;   // Player-occupied Seat-1 cupola pitch ceiling (deg/s)
constexpr float    kTurretYawCapDps           = 260.0f;   // Player-occupied Seat-1 cupola yaw ceiling (deg/s)
constexpr uint32_t kAimPlanSensShift          = 16u;
constexpr uint32_t kAimPlanSensMask           = 0xFFu << kAimPlanSensShift;
constexpr uint32_t kAimPlanFlickVelShift      = 24u;      // 5-bit [0=legacy 1.0, 1..20 = q*0.05] ballistic vel track
constexpr uint32_t kAimPlanFlickVelMask       = 0x1Fu << kAimPlanFlickVelShift;

// WS-D / WS1: T4 Satchel & Bouncing Betty 3 ms button flags in CombatBtnCmd::combat_flags (zero ABI size change!)
constexpr uint32_t kCombatFlagSatchelThrowHold = 1u << 1; // OR kThrow|kAds (0x400800), strip kAttack|kSprint
constexpr uint32_t kCombatFlagSatchelAltDet    = 1u << 2; // OR kActivate (0x000008) when !PM_LASTSTAND (timed double-tap)
constexpr uint32_t kCombatFlagSatchelClacker   = 1u << 3; // OR kAttack (0x000001), strip kThrow|kAds (works in any view tier)
constexpr uint32_t kCombatFlagBettyPlantTap    = 1u << 4; // T4 Bouncing Betty: OR kAttack (0x1), strip kAds|kSprint|kThrow

inline uint32_t pack_flick_vel_track_flag(float frac_01) noexcept {
    const float c = fastmove::clampf(frac_01, 0.05f, 1.00f);
    const uint32_t q = static_cast<uint32_t>(c * 20.0f + 0.5f);
    return ((q >= 20u) ? 0u : ((q < 1u ? 1u : q) & 0x1Fu)) << kAimPlanFlickVelShift;
}

inline float unpack_flick_vel_track_flag(uint32_t plan_flags) noexcept {
    const uint32_t q = (plan_flags & kAimPlanFlickVelMask) >> kAimPlanFlickVelShift;
    return (q >= 1u && q <= 20u) ? (static_cast<float>(q) * 0.05f) : 1.0f;
}

inline uint32_t pack_panic_flail_flags(float orient_initial_err_deg, float orig_dir_yaw,
                                       float overshoot_cap_deg) noexcept {
    const float half_e = fastmove::clampf(orient_initial_err_deg * 0.5f, 0.0f, 30.0f);
    const uint32_t q = static_cast<uint32_t>(half_e + 0.5f) & 0x1Fu;
    uint32_t f = kAimPlanFlagPanicFlail | (q << kAimPlanPanicMinErrShift);
    if (orig_dir_yaw < 0.0f) f |= kAimPlanFlagPanicDirNeg;
    if (overshoot_cap_deg < 20.0f) f |= kAimPlanFlagPanicCap16;
    return f;
}

// pack clamped micro-overshoot ov_deg (0.25..7.75 deg) in 0.25 deg steps into bits 8..12 + sign in bit 7.
inline uint32_t pack_hasty_overshoot_flags(float ov_deg, float orig_dir_yaw) noexcept {
    const float c = fastmove::clampf(ov_deg, 0.25f, 7.75f);
    const uint32_t q = static_cast<uint32_t>(c * 4.0f + 0.5f);
    const uint32_t qc = (q < 1u ? 1u : (q > 31u ? 31u : q)) & 0x1Fu;
    uint32_t f = kAimPlanFlagHastyOvershoot | (qc << kAimPlanPanicMinErrShift);
    if (orig_dir_yaw < 0.0f) f |= kAimPlanFlagPanicDirNeg;
    return f;
}

inline float unpack_hasty_overshoot_deg(uint32_t plan_flags) noexcept {
    if ((plan_flags & kAimPlanFlagHastyOvershoot) == 0u || (plan_flags & kAimPlanFlagPanicFlail) != 0u) {
        return 0.0f;
    }
    const uint32_t q = (plan_flags & kAimPlanPanicMinErrMask) >> kAimPlanPanicMinErrShift;
    return static_cast<float>(q) * 0.25f;
}

inline uint32_t pack_mouse_sens_flag(float sens) noexcept {
    const float c = fastmove::clampf(sens, 0.50f, 2.00f);
    const uint32_t q = static_cast<uint32_t>(c * 100.0f + 0.5f) & 0xFFu;
    return q << kAimPlanSensShift;
}

inline float unpack_mouse_sens_flag(uint32_t plan_flags) noexcept {
    const uint32_t q = (plan_flags & kAimPlanSensMask) >> kAimPlanSensShift;
    return (q >= 50u && q <= 200u) ? (static_cast<float>(q) * 0.01f) : 1.0f;
}

// Extended AimCurveState::phase values (0..3 in bot_body_abi.hpp; 4..8 killcam-truth v2 + Bad Hands phases)
constexpr uint32_t kAimPhaseMousepadLift    = 4u;  // 60-90 ms flat 0-delta mousepad lift pause
constexpr uint32_t kAimPhaseUndershootPause = 5u;  // 65-95 ms undershoot sight-check pause before micro-tuck
constexpr uint32_t kAimPhasePostKillDip     = 6u;  // 150-200 ms post-kill downward mouse relax dip
constexpr uint32_t kAimPhasePanicTurnPause  = 7u;  // 40-70 ms startled turnaround glide before opposite counter-bounce
constexpr uint32_t kAimPhasePanicBounce     = 8u;  // opposite-side -35% Windshield-Wiper counter-bounce submovement

struct AimPieceIn {
    float    live_pitch = 0.0f;        // ps+0x158[0]
    float    live_yaw = 0.0f;          // ps+0x158[1]
    float    delta_pitch = 0.0f;       // ps+0x60[0] (unnormalized turns absorbed by angle_to_cmd)
    float    delta_yaw = 0.0f;         // ps+0x60[1]
    float    dt_s = 0.003f;            // piece duration in seconds (3 ms combat/jump or up to 10 ms distant cruise)
    uint32_t piece_idx = 0u;           // 0..16 within 50 ms server frame
    float    piece_elapsed_s = -1.0f;  // optional real elapsed time (prev_t - t0)*0.001f; <0 falls back to piece_idx*0.003f
    bool     full_ads = false;         // ps+0x378 >= 1.0f (skips 0x4283c0 non-ADS turn-add)
    bool     remote_or_dead = false;   // ps+0x14 & 4 || ps+0xf8 & 0x3800 || pm_type >= 8
    bool     mantle_or_ladder = false; // (ps.pm_flags & 0xC) != 0
    bool     fm_tail_active = false;   // FastMoveSlot in FM_TAIL
    uint32_t incoming_buttons = 0u;    // cmd.buttons before combat merge
    bool     weapon_ready = true;      // ps+0x240==0 && ps+0x24c==0 (required for 3 ms Drag-Scope cross-gate!)
    bool     hold_breath_active = false; // (ps+0x4f0 & 0x100) != 0 (0x4722f0 scope hold-breath recoil scale)
    bool     is_prone = false;         // (ps.pm_flags & 0x1u) != 0 (PMF_PRONE -> refuses melee lunge; retail 0x410e10 allows crouch!)
};

struct AimPieceOut {
    bool     write_angles = false;     // false on VIEW_YIELD_REMOTE or non-snap VIEW_HARD_MOVEMENT_LOCK
    int32_t  cmd_p = 0;                // exact 16-bit masked usercmd_s.angles[0]
    int32_t  cmd_y = 0;                // exact 16-bit masked usercmd_s.angles[1]
    bool     zero_delta_hold = false;  // true when cmd.angles bit-identical to previous piece (0x4283c0 decays!)
    bool     write_buttons = false;    // false on VIEW_YIELD_REMOTE or !combat_btn_active
    uint32_t out_buttons = 0u;         // merged cmd.buttons (GSC bits untouched)
    bool     write_melee_ent = false;  // true ONLY when C++ emits kCombatBtnMelee pulse
    uint16_t out_melee_ent = static_cast<uint16_t>(kEntityNumNone);
    uint8_t  out_melee_dist = 0u;      // sanitized 1-byte IW5 cmd+0x22 meleeChargeDist (0 when ent==0x7ff)
};

namespace detail {

inline float clamp_pitch(float p) noexcept {
    return fastmove::clampf(p, -85.0f, 85.0f);
}

// Fast-path [-180, 180) wrap avoiding CRT floorf() on 99.99% of angles; exact fallback if |a| >= 540.
inline float wrap_180(float a) noexcept {
    if (a >= 180.0f) {
        a -= 360.0f;
        if (a >= 180.0f) return fastmove::angle_clamp_180(a);
    } else if (a < -180.0f) {
        a += 360.0f;
        if (a < -180.0f) return fastmove::angle_clamp_180(a);
    }
    return a;
}

// Bit-exact IW5 short-angle encoder matching fastmove::angle_to_cmd (zero CRT floor calls).
inline int32_t fast_angle_to_cmd(float view_deg, float delta_deg) noexcept {
    const float diff = view_deg - delta_deg;
    const double x = static_cast<double>(diff) * (65536.0 / 360.0);
    const int64_t r = (x >= 0.0) ? static_cast<int64_t>(x + 0.5)
                                 : -static_cast<int64_t>(-x + 0.5);
    return static_cast<int32_t>(r & 0xFFFF);
}

// Pure float32 SSE2-friendly trig approximations (zero CRT libm/x87 calls in 3 ms hot loop).
// Bhaskara I for sin(pi * u) on u in [0, 1]: exact 0 at 0 & 1, exact 1 at 0.5, max err < 0.00163.
inline float fast_sin_pi_u(float u) noexcept {
    const float p = u * (1.0f - u);
    return (16.0f * p) / (5.0f - 4.0f * p);
}

// Fast sine on angle in [0, 2*pi): odd-symmetric parabolic + cubic refinement, max err < 0.0011.
inline float fast_sin_rad(float rad) noexcept {
    constexpr float kTwoPi = 2.0f * kAimPi;
    while (rad >= kAimPi) rad -= kTwoPi;
    while (rad < -kAimPi) rad += kTwoPi;
    constexpr float kB = 4.0f / kAimPi;
    constexpr float kC = -4.0f / (kAimPi * kAimPi);
    const float y = kB * rad + kC * rad * std::fabs(rad);
    return 0.225f * (y * std::fabs(y) - y) + y;
}

inline float fast_cos_rad(float rad) noexcept {
    return fast_sin_rad(rad + 0.5f * kAimPi);
}

inline float short_angle_delta_deg(int32_t a, int32_t b) noexcept {
    const int16_t diff = static_cast<int16_t>((a - b) & 0xFFFF);
    return static_cast<float>(diff) * kShortToDeg;
}

// Skewed minimum-jerk basis s(w(u)):
//   w(u) = u + 0.28 * u * (1 - u)  -> monotonic on [0,1], shifts peak velocity from u=0.50 to u~=0.39.
//   s(w) = 10*w^3 - 15*w^4 + 6*w^5 -> s(0)=0, s(1)=1, s'(0)=0, s'(1)=0, s''(0)=0, s''(1)=0.
inline float prodmp_progress(float u) noexcept {
    const float w = u + 0.28f * u * (1.0f - u);
    const float w2 = w * w;
    const float w3 = w2 * w;
    return w3 * (10.0f + w * (-15.0f + 6.0f * w));
}

// Start a C1-continuous ballistic flick or corrective submovement segment.
inline void begin_segment(AimCurveState& st, uint32_t phase, float dur_s,
                          float end_p, float end_y, float kappa, bool panic_wide = false) noexcept {
    st.phase = phase;
    st.seg_t_s = 0.0f;
    st.seg_dur_s = fastmove::clampf(dur_s, 0.045f, 0.65f);
    st.seg_start_p = st.live_view.pitch;
    st.seg_start_y = st.live_view.yaw;
    // Clamp carried initial velocity so an abrupt target reversal never launches a wild cubic loop
    st.seg_start_wp = fastmove::clampf(st.live_view.wp, -360.0f, 360.0f);
    st.seg_start_wy = fastmove::clampf(st.live_view.wy, -480.0f, 480.0f);
    st.seg_end_p = clamp_pitch(end_p);
    st.seg_end_y = wrap_180(end_y);
    const float kcap = panic_wide ? 0.16f : 0.10f;
    st.seg_kappa = fastmove::clampf(kappa, -kcap, kcap);
}

inline void step_abcurve_motor(AimCurveState& st, const AimCurvePlan& plan,
                               float want_p, float want_y, float dt_s) noexcept {
    const float ep_now = wrap_180(want_p - st.live_view.pitch);
    const float ey_now = wrap_180(want_y - st.live_view.yaw);
    const float err_now_sq = ep_now * ep_now + ey_now * ey_now;
    const float deadband = fastmove::clampf(plan.settle_deadband_deg, 0.01f, 0.5f);
    const bool is_turret_mount = (plan.plan_flags & kAimPlanFlagTurretMount) != 0u;
    const bool lift_enabled = !is_turret_mount && ((plan.plan_flags & kAimPlanFlagMousepadLift) != 0u);
    const bool pb_urgency = (plan.plan_flags & kAimPlanFlagPointBlankUrg) != 0u;
    const bool post_kill_dip = !is_turret_mount && ((plan.plan_flags & kAimPlanFlagPostKillDip) != 0u);
    const bool panic_flail = !is_turret_mount && ((plan.plan_flags & kAimPlanFlagPanicFlail) != 0u);
    const bool hasty_overshoot = !is_turret_mount && !panic_flail && ((plan.plan_flags & kAimPlanFlagHastyOvershoot) != 0u);
    const float hasty_ov_deg = unpack_hasty_overshoot_deg(plan.plan_flags);
    const float panic_min_err = panic_flail
        ? static_cast<float>((plan.plan_flags & kAimPlanPanicMinErrMask) >> kAimPlanPanicMinErrShift)
        : 0.0f;
    const float panic_dir_sign = ((plan.plan_flags & kAimPlanFlagPanicDirNeg) != 0u) ? -1.0f : 1.0f;
    const float panic_cap_deg = ((plan.plan_flags & kAimPlanFlagPanicCap16) != 0u) ? 16.0f : 24.0f;
    const float mouse_sens = unpack_mouse_sens_flag(plan.plan_flags);
    float swipe_max_deg = 95.0f * mouse_sens;
    if (pb_urgency && swipe_max_deg < 110.0f) swipe_max_deg = 110.0f;

    if (plan.plan_seq == 0u) {
        st.applied_plan_seq = 0u;
        st.phase = AIM_PHASE_SETTLED;
    }

    // 0. Post-Kill Settle Dip (150-200 ms gentle downward relax beat, trigger up)
    if (post_kill_dip) {
        const bool start_dip = (st.phase != kAimPhasePostKillDip) ||
                               (plan.plan_seq != 0u && plan.plan_seq != st.applied_plan_seq);
        if (start_dip) {
            st.applied_plan_seq = plan.plan_seq;
            const float dip_dur = (plan.flick_dur_s >= 0.14f && plan.flick_dur_s <= 0.24f) ? plan.flick_dur_s : 0.175f;
            begin_segment(st, kAimPhasePostKillDip, dip_dur, want_p, want_y, 0.0f);
        }
        const float prev_p = st.live_view.pitch;
        const float prev_y = st.live_view.yaw;
        st.seg_t_s += dt_s;
        const float u = fastmove::clampf(st.seg_t_s / (st.seg_dur_s > 0.05f ? st.seg_dur_s : 0.175f), 0.0f, 1.0f);
        const float s = prodmp_progress(u);
        const float dp = wrap_180(st.seg_end_p - st.seg_start_p);
        const float dy = wrap_180(st.seg_end_y - st.seg_start_y);
        const float next_p = clamp_pitch(st.seg_start_p + dp * s);
        const float next_y = wrap_180(st.seg_start_y + dy * s);
        const float inv_dt = (dt_s > 1e-4f) ? (1.0f / dt_s) : 333.3333f;
        st.live_view.pitch = next_p;
        st.live_view.yaw = next_y;
        st.live_view.wp = wrap_180(next_p - prev_p) * inv_dt;
        st.live_view.wy = wrap_180(next_y - prev_y) * inv_dt;
        return;
    }

    // Helper: launch next ballistic stroke (either partial mousepad stroke or full expression flick)
    auto launch_stroke = [&](float cur_ep, float cur_ey, float cur_err_sq) noexcept {
        const float err_deg = std::sqrt(cur_err_sq);
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
        const float eff_wmax = (plan.spring_params.wmax > 0.0f) ? plan.spring_params.wmax : 420.0f;
#endif
        if (lift_enabled && err_deg > swipe_max_deg + 4.0f) {
            // Multi-Stroke Mousepad Lift: cover one comfortable single-swipe stroke first!
            const float stroke_frac = fastmove::clampf((swipe_max_deg * 0.94f) / err_deg, 0.25f, 0.92f);
            const float end_p = clamp_pitch(st.live_view.pitch + cur_ep * stroke_frac);
            const float end_y = wrap_180(st.live_view.yaw + cur_ey * stroke_frac);
            const float base_dur = (plan.flick_dur_s > 0.05f) ? plan.flick_dur_s : 0.28f;
            float stroke_dur = fastmove::clampf(base_dur * (0.55f + 0.45f * stroke_frac), 0.13f, 0.34f);
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
            const float min_stroke_dur = (err_deg * stroke_frac) / (0.58f * eff_wmax);
            if (stroke_dur < min_stroke_dur) {
                stroke_dur = (min_stroke_dur < 1.50f) ? min_stroke_dur : 1.50f;
            }
#endif
            begin_segment(st, AIM_PHASE_BALLISTIC_FLICK, stroke_dur, end_p, end_y, plan.arc_kappa);
            return;
        }
        // Final-approach expression: Overshoot (+0.08..+0.16), Undershoot (-0.16..-0.10), Crisp Lock-In (0),
        // or Bad Hands Panic Flail (0.23..+0.45 capped at 24 deg Rookie / 16 deg Casual with Sec 5 #3 impulse floor).
        float ov = 0.0f;
        float end_p = clamp_pitch(st.live_view.pitch + cur_ep);
        float end_y = wrap_180(st.live_view.yaw + cur_ey);
        float eff_travel_deg = err_deg;
        if (panic_flail) {
            ov = fastmove::clampf(plan.overshoot_frac, -0.22f, 0.45f);
            if (ov >= 0.0f) {
                const float eff_err = (err_deg > panic_min_err) ? err_deg : panic_min_err;
                float ov_deg = eff_err * ov;
                if (ov_deg > panic_cap_deg) ov_deg = panic_cap_deg;
                const float dir_p = (err_deg >= 4.0f) ? (cur_ep / err_deg) : 0.0f;
                const float dir_y = (err_deg >= 4.0f) ? (cur_ey / err_deg) : panic_dir_sign;
                end_p = clamp_pitch(st.live_view.pitch + cur_ep + dir_p * ov_deg);
                end_y = wrap_180(st.live_view.yaw + cur_ey + dir_y * ov_deg);
                eff_travel_deg = err_deg + ov_deg;
            } else {
                end_p = clamp_pitch(st.live_view.pitch + cur_ep * (1.0f + ov));
                end_y = wrap_180(st.live_view.yaw + cur_ey * (1.0f + ov));
                eff_travel_deg = err_deg * (1.0f + std::fabs(ov));
            }
#ifndef BODY_MUTANT_HASTY_OVERSHOOT_DROPPED_SMALL_ERR
        } else if (hasty_overshoot && hasty_ov_deg >= 0.25f) {
            // crisp 0.075..0.135 s micro-overshoot stroke past target even when err_now < 3.0 deg!
            const float dir_p = (err_deg >= 4.0f) ? (cur_ep / err_deg) : 0.0f;
            const float dir_y = (err_deg >= 4.0f) ? (cur_ey / err_deg) : panic_dir_sign;
            end_p = clamp_pitch(st.live_view.pitch + cur_ep + dir_p * hasty_ov_deg);
            end_y = wrap_180(st.live_view.yaw + cur_ey + dir_y * hasty_ov_deg);
            eff_travel_deg = err_deg + hasty_ov_deg;
            float dur = fastmove::clampf(0.075f + 0.0045f * eff_travel_deg, 0.075f, 0.135f);
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
            const float min_dur = eff_travel_deg / (0.58f * eff_wmax);
            if (dur < min_dur) {
                dur = (min_dur < 1.50f) ? min_dur : 1.50f;
            }
#endif
            begin_segment(st, AIM_PHASE_BALLISTIC_FLICK, dur, end_p, end_y, plan.arc_kappa, false);
            return;
#endif
        } else {
            if (cur_err_sq >= 100.0f) {
                ov = fastmove::clampf(plan.overshoot_frac, -0.18f, 0.22f);
            } else if (cur_err_sq >= 6.25f && plan.overshoot_frac < -0.05f) {
                ov = fastmove::clampf(plan.overshoot_frac, -0.16f, 0.0f);
            } else if (cur_err_sq >= 9.0f && plan.overshoot_frac > 0.05f) {
                ov = fastmove::clampf(plan.overshoot_frac, 0.0f, 0.16f);
            }
            if (is_turret_mount) {
                ov = fastmove::clampf(ov, -0.06f, 0.06f);
            }
            end_p = clamp_pitch(st.live_view.pitch + cur_ep * (1.0f + ov));
            end_y = wrap_180(st.live_view.yaw + cur_ey * (1.0f + ov));
            eff_travel_deg = err_deg * (1.0f + std::fabs(ov));
        }
        float dur = (plan.flick_dur_s > 0.05f) ? plan.flick_dur_s : 0.22f;
        if (is_turret_mount) {
            // Skill-scaled player-occupied Seat-1 cupola limits (180/260 deg/s Veteran+, scaled down via wmax for Rookie/Reg).
            const float turret_scale = (plan.spring_params.wmax > 0.0f)
                ? fastmove::clampf(plan.spring_params.wmax / kTurretYawCapDps, 0.55f, 1.0f)
                : 1.0f;
            const float dur_p = (std::fabs(cur_ep) * (1.0f + std::fabs(ov))) / (0.65f * kTurretPitchCapDps * turret_scale);
            const float dur_y = (std::fabs(cur_ey) * (1.0f + std::fabs(ov))) / (0.65f * kTurretYawCapDps * turret_scale);
            const float min_turret_dur = (dur_p > dur_y) ? dur_p : dur_y;
            if (dur < min_turret_dur) dur = fastmove::clampf(min_turret_dur, 0.08f, 2.50f);
        }
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
        // Physical peak-velocity duration floor: large_jump NEVER executes a huge turn in a stale tiny duration!
        const float min_dur = eff_travel_deg / (0.58f * eff_wmax);
        if (dur < min_dur) {
            dur = (min_dur < 1.50f) ? min_dur : 1.50f;
        }
#endif
        begin_segment(st, AIM_PHASE_BALLISTIC_FLICK, dur, end_p, end_y, is_turret_mount ? 0.0f : plan.arc_kappa, panic_flail);
    };

    // 1. Active Multi-Stroke Mousepad Lift Pause (60-90 ms flat 0-delta hold between strokes)
    if (st.phase == kAimPhaseMousepadLift) {
        st.seg_t_s += dt_s;
        st.live_view.wp = 0.0f;
        st.live_view.wy = 0.0f;
        if (st.seg_t_s >= st.seg_dur_s) {
            if (err_now_sq >= 25.0f) {
                launch_stroke(ep_now, ey_now, err_now_sq);
            } else {
                st.phase = AIM_PHASE_PURSUIT;
            }
        }
        return;
    }

    // 1b. Active Undershoot Check-Glide:
    // NEVER drop to a dead 0.00 deg/s brick wall (only Mousepad Lift drops to 0.00 deg/s!).
    // Maintain a gentle slow-creep deceleration glide (~25-30% speed toward target) before the micro-tuck!
    if (st.phase == kAimPhaseUndershootPause) {
        st.seg_t_s += dt_s;
        const float rp = wrap_180(want_p - st.live_view.pitch);
        const float ry = wrap_180(want_y - st.live_view.yaw);
        const float dur_p = (st.seg_dur_s > 0.025f) ? st.seg_dur_s : 0.055f;
        const float glide_k = 0.30f / dur_p;
        const float gwp = rp * glide_k;
        const float gwy = ry * glide_k;
        st.live_view.pitch = clamp_pitch(st.live_view.pitch + gwp * dt_s);
        st.live_view.yaw   = wrap_180(st.live_view.yaw + gwy * dt_s);
        st.live_view.wp    = gwp;
        st.live_view.wy    = gwy;
        if (st.seg_t_s >= st.seg_dur_s) {
            const float rp2 = wrap_180(want_p - st.live_view.pitch);
            const float ry2 = wrap_180(want_y - st.live_view.yaw);
            const float rem = std::sqrt(rp2 * rp2 + ry2 * ry2);
            const float tuck_s = fastmove::clampf(0.055f + 0.006f * rem, 0.055f, 0.095f);
            begin_segment(st, AIM_PHASE_CORRECTIVE_SUBMOVE, tuck_s, want_p, want_y, 0.0f);
        }
        return;
    }

    // 1c. Bad Hands Panic Turnaround Pause (40-70 ms gentle decel glide -> -35% opposite counter-bounce!)
    if (st.phase == kAimPhasePanicTurnPause) {
        st.seg_t_s += dt_s;
        const float rp = wrap_180(want_p - st.live_view.pitch);
        const float ry = wrap_180(want_y - st.live_view.yaw);
        const float dur_p = (st.seg_dur_s > 0.03f) ? st.seg_dur_s : 0.050f;
        const float glide_k = 0.22f / dur_p;
        const float gwp = rp * glide_k;
        const float gwy = ry * glide_k;
        st.live_view.pitch = clamp_pitch(st.live_view.pitch + gwp * dt_s);
        st.live_view.yaw   = wrap_180(st.live_view.yaw + gwy * dt_s);
        st.live_view.wp    = gwp;
        st.live_view.wy    = gwy;
        if (st.seg_t_s >= st.seg_dur_s) {
            const float rp2 = wrap_180(want_p - st.live_view.pitch);
            const float ry2 = wrap_180(want_y - st.live_view.yaw);
            const float rem2 = std::sqrt(rp2 * rp2 + ry2 * ry2);
            const float bounce_p = clamp_pitch(want_p + 0.35f * rp2);
            const float bounce_y = wrap_180(want_y + 0.35f * ry2);
            const float bounce_dur = fastmove::clampf(0.085f + 0.005f * rem2, 0.085f, 0.165f);
            begin_segment(st, kAimPhasePanicBounce, bounce_dur, bounce_p, bounce_y, -0.45f * st.seg_kappa, true);
        }
        return;
    }

    // Trigger a fresh ballistic flick on new plan_seq (target switch/acquisition) or large sudden jump
    const bool new_plan = (plan.plan_seq != 0u && plan.plan_seq != st.applied_plan_seq);
    const bool large_jump = (st.phase == AIM_PHASE_SETTLED || st.phase == AIM_PHASE_PURSUIT || st.phase == kAimPhasePostKillDip) &&
                            (err_now_sq >= 100.0f);
    if (new_plan || large_jump) {
        st.applied_plan_seq = plan.plan_seq;
        // Allow fresh new_plan ballistic flicks down to 2.0 deg (supports scoped sniper/varzoom, panic & hasty overshoot!)
        const float min_flick_sq = new_plan ? 4.0f : 25.0f;
        if (err_now_sq >= min_flick_sq ||
            (new_plan && panic_flail && panic_min_err >= 4.0f) ||
            (new_plan && hasty_overshoot && hasty_ov_deg >= 0.25f)) {
            launch_stroke(ep_now, ey_now, err_now_sq);
        } else {
            st.phase = AIM_PHASE_PURSUIT;
        }
    }

    // 2. Active ballistic flick, panic counter-bounce, or corrective submovement (ProDMP skewed minimum-jerk + capped wrist bow)
    if (st.phase == AIM_PHASE_BALLISTIC_FLICK || st.phase == AIM_PHASE_CORRECTIVE_SUBMOVE ||
        st.phase == kAimPhasePanicBounce) {
        const float prev_p = st.live_view.pitch;
        const float prev_y = st.live_view.yaw;
        st.seg_t_s += dt_s;
        const float dur_safe = (st.seg_dur_s > 0.03f) ? st.seg_dur_s : 0.03f;

        // Bug #2 Fix + Believable Shooting: target_vel across ballistic segments
        // blended by skill (100% when v2 OFF or Unfair; 45% Reg / 65% Vet / 85% Elite+Legend when v2 ON!).
#ifndef BODY_MUTANT_OPEN_LOOP_FREEZE
        if (st.phase == AIM_PHASE_BALLISTIC_FLICK || st.phase == kAimPhasePanicBounce) {
            const float vel_scale = (st.phase == AIM_PHASE_BALLISTIC_FLICK)
                ? unpack_flick_vel_track_flag(plan.plan_flags)
                : 1.0f;
            st.seg_end_p = clamp_pitch(st.seg_end_p + plan.target_vel_pitch * dt_s * vel_scale);
            st.seg_end_y = wrap_180(st.seg_end_y + plan.target_vel_yaw * dt_s * vel_scale);
        }
#endif

        const float u = fastmove::clampf(st.seg_t_s / dur_safe, 0.0f, 1.0f);
        const float s = prodmp_progress(u);

        // During final corrective submovement, softly track live target drift so moving targets don't slip away
        if (st.phase == AIM_PHASE_CORRECTIVE_SUBMOVE) {
            const float drift_p = wrap_180(want_p - st.seg_end_p);
            const float drift_y = wrap_180(want_y - st.seg_end_y);
            st.seg_end_p = clamp_pitch(st.seg_end_p + drift_p * 0.25f);
            st.seg_end_y = wrap_180(st.seg_end_y + drift_y * 0.25f);
        }

        const float dp = wrap_180(st.seg_end_p - st.seg_start_p);
        const float dy = wrap_180(st.seg_end_y - st.seg_start_y);
        const float one_m_u = 1.0f - u;
        const float h10 = u * one_m_u * one_m_u * dur_safe;
        const float bow = st.seg_kappa * fast_sin_pi_u(u) * (1.0f - 0.30f * u);

        // Bug #1 Fix: Cap vertical wrist pitch-bow <= 3.5 deg (5.5 deg during panic flail)
#ifdef BODY_MUTANT_PITCH_BOW_FLOOR_PLUNGE
        const float bow_p = -dy * bow;
        const float bow_y = dp * bow;
#else
        const float bow_cap = panic_flail ? 5.5f : 3.5f;
        const float bow_p = fastmove::clampf(-dy * bow, -bow_cap, bow_cap);
        const float bow_y = fastmove::clampf(dp * bow, -bow_cap, bow_cap);
#endif

        float next_p = clamp_pitch(st.seg_start_p + dp * s + st.seg_start_wp * h10 + bow_p);
        float next_y = wrap_180(st.seg_start_y + dy * s + st.seg_start_wy * h10 + bow_y);

        const float inv_dt = (dt_s > 1e-4f) ? (1.0f / dt_s) : 333.3333f;
        float wp = wrap_180(next_p - prev_p) * inv_dt;
        float wy = wrap_180(next_y - prev_y) * inv_dt;
        if (is_turret_mount) {
            const float turret_scale = (plan.spring_params.wmax > 0.0f)
                ? fastmove::clampf(plan.spring_params.wmax / kTurretYawCapDps, 0.55f, 1.0f)
                : 1.0f;
            const float wlim_p = kTurretPitchCapDps * turret_scale;
            const float wlim_y = kTurretYawCapDps * turret_scale;
            if (std::fabs(wp) > wlim_p || std::fabs(wy) > wlim_y) {
                wp = fastmove::clampf(wp, -wlim_p, wlim_p);
                wy = fastmove::clampf(wy, -wlim_y, wlim_y);
                next_p = clamp_pitch(prev_p + wp * dt_s);
                next_y = wrap_180(prev_y + wy * dt_s);
            }
        } else if (plan.spring_params.wmax > 0.0f) {
            const float wlim = plan.spring_params.wmax;
            if (std::fabs(wp) > wlim || std::fabs(wy) > wlim) {
                wp = fastmove::clampf(wp, -wlim, wlim);
                wy = fastmove::clampf(wy, -wlim, wlim);
                next_p = clamp_pitch(prev_p + wp * dt_s);
                next_y = wrap_180(prev_y + wy * dt_s);
            }
        }
        st.live_view.pitch = next_p;
        st.live_view.yaw = next_y;
        st.live_view.wp = wp;
        st.live_view.wy = wy;

        if (u >= 1.0f) {
            const float rp = wrap_180(want_p - next_p);
            const float ry = wrap_180(want_y - next_y);
            const float rem_sq = rp * rp + ry * ry;
            if (st.phase == AIM_PHASE_BALLISTIC_FLICK && lift_enabled && rem_sq > 144.0f) {
                // Mid-turn mousepad lift pause (60-90 ms flat 0-delta hold; 45 ms under point-blank urgency!)
                const float lift_s = pb_urgency ? 0.045f : fastmove::clampf(plan.reversal_lag_s, 0.060f, 0.090f);
                st.phase = kAimPhaseMousepadLift;
                st.seg_t_s = 0.0f;
                st.seg_dur_s = lift_s;
                st.live_view.wp = 0.0f;
                st.live_view.wy = 0.0f;
            } else if (st.phase == AIM_PHASE_BALLISTIC_FLICK && panic_flail &&
                       plan.overshoot_frac > 0.18f && rem_sq >= 6.25f
#ifdef BODY_MUTANT_PANIC_NO_BOUNCE
                       && false
#endif
                       ) {
                // Bad Hands 2-stage Windshield-Wiper: 40-70 ms turnaround glide -> opposite counter-bounce!
                const float rem = std::sqrt(rem_sq);
                const float pause_s = fastmove::clampf(0.040f + 0.002f * rem, 0.040f, 0.070f);
                st.phase = kAimPhasePanicTurnPause;
                st.seg_t_s = 0.0f;
                st.seg_dur_s = pause_s;
                const float glide_k0 = 0.22f / pause_s;
                st.live_view.wp = rp * glide_k0;
                st.live_view.wy = ry * glide_k0;
            } else if (st.phase == kAimPhasePanicBounce && rem_sq >= 0.1225f) {
                const float rem = std::sqrt(rem_sq);
                const float corr_dur = fastmove::clampf(0.070f + 0.008f * rem, 0.070f, 0.155f);
                begin_segment(st, AIM_PHASE_CORRECTIVE_SUBMOVE, corr_dur, want_p, want_y, 0.0f, false);
            } else if (st.phase == AIM_PHASE_BALLISTIC_FLICK &&
                       rem_sq >= ((plan.overshoot_frac < -0.05f) ? 0.0625f : 0.1225f)) {
                // Launch 20 Hz-killcam-proof corrective submovement:
                // - Overshoot (+): 65-115 ms snap-back
                // Undershoot: 65-95 ms CHECK_PAUSE -> 70-115 ms micro-tuck
                const float rem = std::sqrt(rem_sq);
                if (!hasty_overshoot && plan.overshoot_frac < -0.05f) {
                    // Undershoot & check-glide tuning:
                    // Small unzoomed ~15 deg undershoots use a brisk 30-45 ms soft slowdown;
                    // larger >=25 deg & scoped sniper undershoots use a 55-75 ms gentle slow-creep glide
                    // (NEVER a dead 0.00 deg/s brick wall!).
                    const float flick_span = std::fabs(wrap_180(st.seg_end_y - st.seg_start_y));
                    const bool small_unzoomed = (rem < 2.6f) && (flick_span < 22.0f) &&
                                                ((plan.plan_flags & kAimPlanFlagScopedOptic) == 0u);
                    const float pause_s = small_unzoomed
                        ? fastmove::clampf(0.032f + 0.005f * rem, 0.030f, 0.045f)
                        : fastmove::clampf(plan.reversal_lag_s * 0.72f, 0.055f, 0.075f);
                    st.phase = kAimPhaseUndershootPause;
                    st.seg_t_s = 0.0f;
                    st.seg_dur_s = pause_s;
                    const float glide_k0 = 0.30f / ((pause_s > 0.025f) ? pause_s : 0.055f);
                    st.live_view.wp = rp * glide_k0;
                    st.live_view.wy = ry * glide_k0;
                } else {
                    const float base_corr = fastmove::clampf(plan.reversal_lag_s, 0.065f, 0.105f);
                    const float corr_dur = fastmove::clampf(base_corr + 0.008f * rem, 0.070f, 0.165f);
                    begin_segment(st, AIM_PHASE_CORRECTIVE_SUBMOVE, corr_dur, want_p, want_y, -0.35f * st.seg_kappa);
                }
            } else {
                st.phase = (rem_sq < deadband * deadband) ? AIM_PHASE_SETTLED : AIM_PHASE_PURSUIT;
            }
        }
        return;
    }

    // 2. Closed-loop visuomotor pursuit with skill-scaled reversal lag (clamped up to 0.35 s for degraded bush lag)
    const float tau = fastmove::clampf(plan.reversal_lag_s, 0.04f, 0.35f);
    const float alpha = fastmove::clampf(dt_s / (tau + dt_s), 0.0f, 1.0f);
    st.pursuit_vp += (plan.target_vel_pitch - st.pursuit_vp) * alpha;
    st.pursuit_vy += (plan.target_vel_yaw - st.pursuit_vy) * alpha;

    const float sp = fastmove::clampf(plan.spring_params.speed, 0.5f, 8.0f);
    const float t_aim = (plan.spring_params.aim_time > 0.08f) ? plan.spring_params.aim_time : 0.08f;
    const float wn = fastmove::clampf(sp / t_aim, 6.0f, 20.0f);
    const float k = wn * wn;
    const float zeta_min = panic_flail ? 0.50f : 0.65f;
    const float zeta = (plan.spring_params.zeta > 0.1f)
        ? fastmove::clampf(plan.spring_params.zeta, zeta_min, 1.15f)
        : 0.92f;
    const float d = 2.0f * zeta * wn;  // archetype- & pressure-shaped pursuit damping

    const float ep = wrap_180(want_p - st.live_view.pitch);
    const float ey = wrap_180(want_y - st.live_view.yaw);
    st.live_view.wp += (k * ep + d * (st.pursuit_vp - st.live_view.wp)) * dt_s;
    st.live_view.wy += (k * ey + d * (st.pursuit_vy - st.live_view.wy)) * dt_s;
    if (is_turret_mount) {
        const float turret_scale = (plan.spring_params.wmax > 0.0f)
            ? fastmove::clampf(plan.spring_params.wmax / kTurretYawCapDps, 0.55f, 1.0f)
            : 1.0f;
        const float wlim_p = kTurretPitchCapDps * turret_scale;
        const float wlim_y = kTurretYawCapDps * turret_scale;
        st.live_view.wp = fastmove::clampf(st.live_view.wp, -wlim_p, wlim_p);
        st.live_view.wy = fastmove::clampf(st.live_view.wy, -wlim_y, wlim_y);
    } else if (plan.spring_params.wmax > 0.0f) {
        st.live_view.wp = fastmove::clampf(st.live_view.wp, -plan.spring_params.wmax, plan.spring_params.wmax);
        st.live_view.wy = fastmove::clampf(st.live_view.wy, -plan.spring_params.wmax, plan.spring_params.wmax);
    }
    st.live_view.pitch = clamp_pitch(st.live_view.pitch + st.live_view.wp * dt_s);
    st.live_view.yaw = wrap_180(st.live_view.yaw + st.live_view.wy * dt_s);

    const float rem_p = wrap_180(want_p - st.live_view.pitch);
    const float rem_y = wrap_180(want_y - st.live_view.yaw);
    const float rem_sq = rem_p * rem_p + rem_y * rem_y;
    const float wmag_sq = st.live_view.wp * st.live_view.wp + st.live_view.wy * st.live_view.wy;
    const float tvmag_sq = plan.target_vel_pitch * plan.target_vel_pitch +
                           plan.target_vel_yaw * plan.target_vel_yaw;
    st.phase = (rem_sq < deadband * deadband && wmag_sq < 16.0f && tvmag_sq < 4.0f)
                   ? AIM_PHASE_SETTLED
                   : AIM_PHASE_PURSUIT;
}

inline uint32_t recoil_xorshift32(uint32_t& s) noexcept {
    uint32_t x = (s != 0u) ? s : 0xA5A55A5Au;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s = x;
    return x;
}

inline float recoil_rand01(uint32_t& s) noexcept {
    return static_cast<float>(recoil_xorshift32(s) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

// Exact IW5 0x4722f0 (CG_UpdateViewKick) axis step (<= 5 ms substep):
// - Restoring accel +/-centerSpeed applies ONLY when ang != 0.0f.
// - Exact asymmetric 0.06f return damping when step moves back toward 0 (step * ang < 0.0f).
// - Zero-crossing snaps both ang & vel to 0.0f; |ang| > 10.0f clamps & zeroes vel.
inline void step_vk_axis_0x4722f0(float& ang, float& vel, float center_speed, float dt_s) noexcept {
    if (ang != 0.0f) {
        const float cs = (center_speed > 10.0f) ? center_speed : 1200.0f;
        if (ang > 0.0f) vel -= cs * dt_s;
        else            vel += cs * dt_s;
    }
    float step = vel * dt_s;
    if (step * ang < 0.0f) {
        step *= 0.06f;
    }
    const float prev = ang;
    ang += step;
    if ((prev > 0.0f && ang <= 0.0f) || (prev < 0.0f && ang >= 0.0f)) {
        ang = 0.0f;
        vel = 0.0f;
        return;
    }
    if (ang > 10.0f) {
        ang = 10.0f;
        vel = 0.0f;
    } else if (ang < -10.0f) {
        ang = -10.0f;
        vel = 0.0f;
    }
}

// Step 3 ms ViewKick (0x438680 OVERWRITE + 0x4722f0 return) + delayed vertical hand pull-down
// + Focus-scaled damage flinch (v2 behind kRecoilPlanFlagFlinchV2). Returns true if a new shot was consumed.
inline bool step_viewkick_3ms(RecoilState& rst, const RecoilPlan& rplan,
                              bool full_ads, bool hold_breath_active, float dt_s,
                              float* out_jolt_p = nullptr, float* out_jolt_y = nullptr) noexcept {
    if (out_jolt_p) *out_jolt_p = 0.0f;
    if (out_jolt_y) *out_jolt_y = 0.0f;
    if (rplan.weapon_seq != rst.applied_weapon_seq) {
        const uint32_t keep_tot = rst.total_shots_fired;
        const uint32_t keep_pend = rst.pending_shots;
        reset_recoil_state(rst);
        rst.applied_weapon_seq = rplan.weapon_seq;
        rst.total_shots_fired = keep_tot;
        rst.pending_shots = keep_pend;
        rst.rng_state = (rplan.rng_seed != 0u) ? rplan.rng_seed : 0xA5A55A5Au;
    }
    if (rst.rng_state == 0u) {
        rst.rng_state = (rplan.rng_seed != 0u) ? rplan.rng_seed : 0xA5A55A5Au;
    }

    const bool flinch_v2 = (rplan.enabled & kRecoilPlanFlagFlinchV2) != 0u;
    const uint32_t f_tier = (rplan.enabled & kRecoilPlanFlinchTierMask) >> kRecoilPlanFlinchTierShift;
    const bool focus_half = (rplan.enabled & kRecoilPlanFlagFocusHalf) != 0u;
    (void)focus_half;
    // Tier-scaled ADS punch (on top of IW5 Focus 0.5x), decay rate, motor jolt, and vertical recoil pull tau.
    float f_ads_scale = 0.72f;
    float f_decay = 4.0f;
    float f_jolt = 0.28f;
    float v2_pull_tau = 0.210f;
    (void)f_ads_scale;
    (void)f_jolt;
    switch (f_tier) {
        case 0u: f_ads_scale = 0.78f; f_decay = 3.4f; f_jolt = 0.30f; v2_pull_tau = 0.210f; break;  // Rookie/Casual
        case 1u: f_ads_scale = 0.72f; f_decay = 4.0f; f_jolt = 0.30f; v2_pull_tau = 0.210f; break;  // Regular (70/30 split)
        case 2u: f_ads_scale = 0.62f; f_decay = 4.3f; f_jolt = 0.25f; v2_pull_tau = 0.198f; break;  // Veteran/Unc (75/25)
        case 3u: f_ads_scale = 0.52f; f_decay = 4.7f; f_jolt = 0.20f; v2_pull_tau = 0.188f; break;  // Elite (80/20)
        case 4u: f_ads_scale = 0.44f; f_decay = 5.0f; f_jolt = 0.20f; v2_pull_tau = 0.180f; break;  // Legend (80/20)
        default: break;
    }

    // Focus-scaled damage flinch trigger (gclient+0x36bc monotonic timestamp)
    if (rplan.flinch_time_ms != 0 && rplan.flinch_time_ms != rst.applied_flinch_time_ms) {
        rst.applied_flinch_time_ms = rplan.flinch_time_ms;
#ifndef BODY_MUTANT_FLINCH_V2_ZERO_PITCH_90DEG
        if (flinch_v2) {
            // Live aim-motor flinch & hard-override guards:
            // true-magnitude hypot(pitch, roll) fixes 90-deg flank zero-pitch bug, and split 70/30 (Reg) or 80/20
            // (Elite/Legend) between transient flinch_off and live_view motor jolt so frame 1 sums to 100% (no 130% double-count!).
            const float hit_mag = std::hypot(rplan.flinch_pitch, rplan.flinch_roll);
            const float raw_p_up = (rplan.flinch_pitch <= 0.0f) ? rplan.flinch_pitch : (-0.65f * rplan.flinch_pitch);
            const float eff_scale = full_ads ? f_ads_scale : 1.0f;
            const float kick_p = (0.75f * (-hit_mag * 0.75f) + 0.25f * raw_p_up) * eff_scale;
            const float kick_y = (rplan.flinch_roll * 0.45f) * eff_scale;
            const float j_frac = focus_half ? (f_jolt * 0.5f) : f_jolt;
            const float trans_frac = 1.0f - j_frac;
            rst.flinch_off_p = fastmove::clampf(rst.flinch_off_p + kick_p * trans_frac, -5.5f, 5.5f);
            rst.flinch_off_y = fastmove::clampf(rst.flinch_off_y + kick_y * trans_frac, -3.2f, 3.2f);
            if (out_jolt_p) *out_jolt_p = fastmove::clampf(kick_p * j_frac, -1.8f, 1.8f);
            if (out_jolt_y) *out_jolt_y = fastmove::clampf(kick_y * j_frac, -1.2f, 1.2f);
        } else
#endif
        {
            rst.flinch_off_p = fastmove::clampf(rst.flinch_off_p + rplan.flinch_pitch, -4.0f, 4.0f);
            rst.flinch_off_y = fastmove::clampf(rst.flinch_off_y + rplan.flinch_roll * 0.35f, -3.0f, 3.0f);
        }
    }
    if (rst.flinch_off_p != 0.0f || rst.flinch_off_y != 0.0f) {
        const float dec_rate = flinch_v2 ? f_decay : 9.0f;
        const float fdec = 1.0f - fastmove::clampf(dt_s * dec_rate, 0.0f, 0.5f);
        rst.flinch_off_p *= fdec;
        rst.flinch_off_y *= fdec;
        if (std::fabs(rst.flinch_off_p) < 0.01f) rst.flinch_off_p = 0.0f;
        if (std::fabs(rst.flinch_off_y) < 0.01f) rst.flinch_off_y = 0.0f;
    }

    bool fired_now = false;
#ifdef BODY_MUTANT_3MS_VIEWKICK_DEAD
    // Negative mutant M10: ignores pending_shots (EV_FIRE_WEAPON 42..45) -> ViewKick never fires!
    (void)full_ads;
    (void)hold_breath_active;
    rst.pending_shots = 0u;
#else
    const float ft = fastmove::clampf(rplan.fire_time_s, 0.03f, 2.5f);
#ifdef BODY_MUTANT_VIEWKICK_FIX_ACTS_WHEN_OFF
    const bool viewkick_fix = (rplan.enabled != 0u);
#else
    const bool viewkick_fix = (rplan.enabled & kRecoilPlanFlagPauseDecayFix) != 0u;
#endif
#ifdef BODY_MUTANT_VIEWKICK_FIX_OLD_FT_GATE
    const float fix_ft_gate = 0.22f;
#else
    const float fix_ft_gate = 0.42f;
#endif
    uint32_t fix_burst_ms = 0u;
    uint32_t fix_idle_ms = 0u;
    if (viewkick_fix) {
        const uint32_t raw_t = std::bit_cast<uint32_t>(rst.burst_time_s);
        fix_burst_ms = raw_t & 0xFFFFu;
        fix_idle_ms = (raw_t >> 16u) & 0xFFFFu;
        if (fix_burst_ms > 3000u) fix_burst_ms = 3000u;
        if (fix_idle_ms > 10000u) fix_idle_ms = 10000u;
    }
    const uint32_t dt_ms = static_cast<uint32_t>(fastmove::clampf(dt_s * 1000.0f + 0.5f, 1.0f, 50.0f));
    const uint32_t pause_ms = static_cast<uint32_t>(fastmove::clampf((ft + 0.08f) * 1000.0f + 0.5f, 80.0f, 1000.0f));

    if (rplan.enabled != 0u && rst.pending_shots > 0u) {
        fired_now = true;
        const float p_min = full_ads ? rplan.ads_pitch_min : rplan.hip_pitch_min;
        const float p_max = full_ads ? rplan.ads_pitch_max : rplan.hip_pitch_max;
        const float y_min = full_ads ? rplan.ads_yaw_min   : rplan.hip_yaw_min;
        const float y_max = full_ads ? rplan.ads_yaw_max   : rplan.hip_yaw_max;
        float rscale = (rplan.recoil_scale > 0.0f) ? rplan.recoil_scale : 1.0f;
        if (hold_breath_active) rscale *= 0.65f;
        uint32_t n_shots = rst.pending_shots;
        if (n_shots > 4u) n_shots = 4u;
        for (uint32_t si = 0u; si < n_shots; ++si) {
            const float up = recoil_rand01(rst.rng_state);
            const float uy = recoil_rand01(rst.rng_state);
            const float kp = (p_min + (p_max - p_min) * up) * rscale;
            const float ky = (y_min + (y_max - y_min) * uy) * rscale;
            // CRITICAL (IW5 0x438680):
            // OVERWRITE vk_vel (NEVER +=, which slams high-RPM weapons into -10 deg in 3 shots!)
            rst.vk_vel_p = -kp;
            rst.vk_vel_y = ky;
        }
        if (viewkick_fix) {
            // bots_viewkick_fix=1: cover all auto/rapid weapons up to ft<=0.42 s (USAS-12 0.230 s,
            // Striker 0.200 s, AA-12 0.160 s, Deagle/MP412/.44Mag, KSG/1887/Barrett) while still
            // excluding bolt snipers (0.90 s) & slow pumps (>0.42 s); reset idle_ms on every shot.
            if (ft <= fix_ft_gate) {
                fix_idle_ms = 0u;
                fix_burst_ms = (fix_burst_ms == 0u) ? 1u : (fix_burst_ms + dt_ms);
                if (fix_burst_ms > 3000u) fix_burst_ms = 3000u;
            } else {
                fix_burst_ms = 0u;
                fix_idle_ms = 0u;
            }
        } else {
            // Legacy (bots_viewkick_fix=0): bit-identical to pre-fix behavior.
            if (ft < 0.22f) {
                const float add_s = (ft < 0.12f) ? ft : 0.12f;
                rst.burst_time_s = fastmove::clampf(rst.burst_time_s + add_s * static_cast<float>(n_shots), 0.0f, 3.0f);
            } else {
                rst.burst_time_s = 0.0f;
            }
        }
        rst.pending_shots = 0u;
    } else if (viewkick_fix) {
        if (fix_burst_ms > 0u) {
            fix_idle_ms = (fix_idle_ms + dt_ms < 10000u) ? (fix_idle_ms + dt_ms) : 10000u;
#ifdef BODY_MUTANT_VIEWKICK_FIX_DECAYS_BETWEEN_SHOTS
            (void)pause_ms;
            const uint32_t dec = dt_ms * 3u;
            fix_burst_ms = (fix_burst_ms > dec) ? (fix_burst_ms - dec) : 0u;
            if (fix_burst_ms == 0u) fix_idle_ms = 0u;
#else
            // Decay burst_time_s ONLY after firing pauses (time_since_shot > ft + 0.08 s)!
            if (fix_idle_ms <= pause_ms) {
                fix_burst_ms = (fix_burst_ms + dt_ms < 3000u) ? (fix_burst_ms + dt_ms) : 3000u;
            } else {
                const uint32_t dec = dt_ms * 3u;
                fix_burst_ms = (fix_burst_ms > dec) ? (fix_burst_ms - dec) : 0u;
                if (fix_burst_ms == 0u) fix_idle_ms = 0u;
            }
#endif
        }
    } else if (rst.burst_time_s > 0.0f) {
        rst.burst_time_s -= dt_s * 0.85f;
        if (rst.burst_time_s < 0.0f) rst.burst_time_s = 0.0f;
    }
    if (viewkick_fix) {
        const uint32_t packed = (fix_idle_ms << 16u) | fix_burst_ms;
        rst.burst_time_s = std::bit_cast<float>(packed);
    }

    if (rplan.enabled != 0u || rst.vk_pitch != 0.0f || rst.vk_yaw != 0.0f ||
        rst.vk_vel_p != 0.0f || rst.vk_vel_y != 0.0f) {
        float cs = full_ads ? rplan.ads_center_speed : rplan.hip_center_speed;
        if (cs <= 10.0f) cs = full_ads ? 1500.0f : 1200.0f;
        if (hold_breath_active) cs *= 1.5f;
        if (dt_s <= 0.005f) {
            const float sub_dt = fastmove::clampf(dt_s, 0.001f, 0.005f);
            step_vk_axis_0x4722f0(rst.vk_pitch, rst.vk_vel_p, cs, sub_dt);
            step_vk_axis_0x4722f0(rst.vk_yaw, rst.vk_vel_y, cs, sub_dt);
        } else {
            // Sub-step in <= 3.5 ms chunks when adaptive 10 ms stepping runs so recoil decay stays exact.
            float rem = fastmove::clampf(dt_s, 0.001f, 0.050f);
            while (rem > 1e-6f) {
                const float chunk = (rem > 0.0035f) ? 0.0035f : rem;
                step_vk_axis_0x4722f0(rst.vk_pitch, rst.vk_vel_p, cs, chunk);
                step_vk_axis_0x4722f0(rst.vk_yaw, rst.vk_vel_y, cs, chunk);
                rem -= chunk;
            }
        }
    }

    // Delayed vertical hand pull-down compensation (engages only after pull_delay_s of sustained auto fire;
    // decays smoothly over ~150 ms after firing stops -> proportional recoil x RPM post-kill relax!).
    // opened clamp 0.25 s -> 0.60 s so startled Beginner Recoil Climb executes in 3 ms!
#ifdef BODY_MUTANT_RECOIL_DELAY_CLAMPED_250
    const float pull_delay = fastmove::clampf(rplan.pull_delay_s, 0.04f, 0.25f);
    const uint32_t pull_delay_ms = static_cast<uint32_t>(fastmove::clampf(pull_delay * 1000.0f + 0.5f, 40.0f, 250.0f));
#else
    const float pull_delay = fastmove::clampf(rplan.pull_delay_s, 0.04f, 0.60f);
    const uint32_t pull_delay_ms = static_cast<uint32_t>(fastmove::clampf(pull_delay * 1000.0f + 0.5f, 40.0f, 600.0f));
#endif
    const bool pull_eligible = viewkick_fix
        ? (rplan.enabled != 0u && ft <= fix_ft_gate && fix_burst_ms >= pull_delay_ms && std::fabs(rst.vk_pitch) > 0.05f)
        : (rplan.enabled != 0u && ft < 0.22f && rst.burst_time_s >= pull_delay && std::fabs(rst.vk_pitch) > 0.05f);
#ifdef BODY_MUTANT_WEAK_RECOIL_PULLDOWN
    // Negative mutant: weak pull-down with zoom damping + +6.0 deg cap -> sustained spray climbs off torso!
    const float pull_gain  = fastmove::clampf(rplan.pull_gain, 0.0f, 0.95f);
    const float zscale     = (rplan.zoom_scale > 0.05f) ? fastmove::clampf(rplan.zoom_scale, 0.10f, 1.0f) : 1.0f;
    if (pull_eligible) {
        const float want_cp = fastmove::clampf(-rst.vk_pitch * pull_gain * (0.65f + 0.35f * zscale), -4.0f, 6.0f);
        const float want_cy = fastmove::clampf(-rst.vk_yaw * (pull_gain * 0.45f), -3.0f, 3.0f);
#else
    // Wasteland: vertical spray pull-down covering IW5 0x4722f0's full [-10..+10] deg range;
    // 0% human horizontal yaw recoil pull-down (keep 0.80 yaw pull ONLY when kRecoilPlanFlagUnfairYaw is set).
    const float pull_gain  = fastmove::clampf(rplan.pull_gain, 0.0f, 0.98f);
    if (pull_eligible) {
        const float want_cp = fastmove::clampf(-rst.vk_pitch * pull_gain, -10.5f, 10.5f);
#ifdef BODY_MUTANT_HUMAN_YAW_RECOIL_PULL
        const float want_cy = fastmove::clampf(-rst.vk_yaw * (pull_gain * 0.80f), -6.0f, 6.0f);
#else
        const bool unfair_yaw = (rplan.enabled & kRecoilPlanFlagUnfairYaw) != 0u;
        const float want_cy = unfair_yaw
            ? fastmove::clampf(-rst.vk_yaw * (pull_gain * 0.80f), -6.0f, 6.0f)
            : 0.0f;
#endif
#endif
#ifdef BODY_MUTANT_RECOIL_PULL_STAYS_75MS
        const float pull_tau = 0.075f;
        (void)v2_pull_tau;
#else
        const float pull_tau = flinch_v2 ? v2_pull_tau : 0.075f;
#endif
        const float ap = fastmove::clampf(dt_s / (pull_tau + dt_s), 0.0f, 1.0f);
        rst.comp_pitch += (want_cp - rst.comp_pitch) * ap;
        rst.comp_yaw   += (want_cy - rst.comp_yaw) * ap;
    } else if (rst.comp_pitch != 0.0f || rst.comp_yaw != 0.0f) {
        const float ar = fastmove::clampf(dt_s / (0.140f + dt_s), 0.0f, 1.0f);
        rst.comp_pitch -= rst.comp_pitch * ar;
        rst.comp_yaw   -= rst.comp_yaw * ar;
        if (std::fabs(rst.comp_pitch) < 0.01f) rst.comp_pitch = 0.0f;
        if (std::fabs(rst.comp_yaw) < 0.01f) rst.comp_yaw = 0.0f;
    }
#endif
    return fired_now;
}

}  // namespace detail

// Step one 3 ms piece for BotBodySlot (zero heap allocs, zero traces).
inline AimPieceOut step_body_piece(BotBodySlot& slot, const AimPieceIn& in) noexcept {
    AimPieceOut out{};
    if (!slot.enabled) {
        return out;
    }

    // Tier 0: Remote killstreak seat / dead / linked -> FAIL-OPEN (write ZERO bytes to cmd!)
#ifndef BODY_MUTANT_REMOTE_SEAT_STOLEN
    if (in.remote_or_dead || slot.aim_plan.view_tier == VIEW_YIELD_REMOTE) {
        slot.aim_state.last_cmd_valid = 0u;
        ++slot.aim_state.view_tier_counts[VIEW_YIELD_REMOTE];
        ++slot.btn_state.remote_yield_pieces;
        return out;
    }
#endif

    // Reset runtime state cleanly on spawn / life reset
    if (slot.applied_slot_gen != slot.slot_gen) {
        reset_aim_state(slot.aim_state);
        reset_btn_state(slot.btn_state);
        reset_recoil_state(slot.recoil_state);
        slot.applied_slot_gen = slot.slot_gen;
    }

    auto& st = slot.aim_state;
    const auto& plan = slot.aim_plan;
    auto& bs = slot.btn_state;

    if (!st.initialized) {
        st.live_view.pitch = detail::clamp_pitch(in.live_pitch);
        st.live_view.yaw = fastmove::angle_clamp_180(in.live_yaw);
        st.live_view.wp = 0.0f;
        st.live_view.wy = 0.0f;
        st.initialized = 1u;
    }

    // Effective 5-tier view ownership arbitration
    uint32_t eff_tier = plan.view_tier;
#ifndef BODY_MUTANT_COMBAT_BREAKS_LADDER_CATCH
    if (in.mantle_or_ladder || in.fm_tail_active || plan.hard_snap != 0u) {
        eff_tier = VIEW_HARD_MOVEMENT_LOCK;
    }
#endif
    if (eff_tier >= VIEW_TIER_COUNT) eff_tier = VIEW_NONCOMBAT_LOOK;
    ++st.view_tier_counts[eff_tier];

    auto decay_melee_active = [&]() noexcept {
        if (bs.melee_active_pieces == 0u) return;
        const uint32_t dec = (in.dt_s <= 0.004f)
                                 ? 1u
                                 : static_cast<uint32_t>(fastmove::clampf(in.dt_s * (1000.0f / 3.0f) + 0.5f, 1.0f, 17.0f));
        bs.melee_active_pieces = (bs.melee_active_pieces > dec) ? (bs.melee_active_pieces - dec) : 0u;
    };

    // Tier 1: Hard Movement Lock (FLAG_LADDER_CATCH 1-tick snap, FM_TAIL, mantle/ladder)
    if (eff_tier == VIEW_HARD_MOVEMENT_LOCK) {
        if (plan.hard_snap != 0u) {
            const float hp = detail::clamp_pitch(plan.hard_lock_pitch);
            const float hy = fastmove::angle_clamp_180(plan.hard_lock_yaw);
            st.live_view.pitch = hp;
            st.live_view.yaw = hy;
            st.live_view.wp = 0.0f;
            st.live_view.wy = 0.0f;
            st.phase = AIM_PHASE_SETTLED;
            st.last_aim_err_deg = 0.0f;
            out.cmd_p = fastmove::angle_to_cmd(hp, in.delta_pitch);
            out.cmd_y = fastmove::angle_to_cmd(hy, in.delta_yaw);
            out.zero_delta_hold = (st.last_cmd_valid != 0u && out.cmd_p == st.last_cmd_p && out.cmd_y == st.last_cmd_y);
            st.last_cmd_p = out.cmd_p;
            st.last_cmd_y = out.cmd_y;
            st.last_cmd_valid = 1u;
            out.write_angles = true;
        } else {
            // FM_TAIL / mantle / ladder: fast_move_exec owns view; mirror live angles read-only
            st.live_view.pitch = detail::clamp_pitch(in.live_pitch);
            st.live_view.yaw = fastmove::angle_clamp_180(in.live_yaw);
            st.live_view.wp = 0.0f;
            st.live_view.wy = 0.0f;
            st.last_cmd_valid = 0u;
            out.write_angles = false;
        }
        // Combat buttons NEVER fire during hard movement lock
        decay_melee_active();
        return out;
    }

    // Tier 2 (HANDS_HARD_OVERRIDE), Tier 3 (COMBAT_AIM), Tier 4 (NONCOMBAT_LOOK)
    const float raw_off_s = (in.piece_elapsed_s >= 0.0f)
                                ? in.piece_elapsed_s
                                : (static_cast<float>(in.piece_idx) * 0.003f);
    const float piece_off_s = fastmove::clampf(raw_off_s, 0.0f, 0.05f);
    float want_p = detail::clamp_pitch(plan.target_pitch + plan.target_vel_pitch * piece_off_s);
    float want_y = detail::wrap_180(plan.target_yaw + plan.target_vel_yaw * piece_off_s);

    const bool launcher_lock = (plan.plan_flags & kAimPlanFlagLauncherSettleLock) != 0u;
    const bool post_kill_dip = (plan.plan_flags & kAimPlanFlagPostKillDip) != 0u;
    if (!launcher_lock && !post_kill_dip && eff_tier == VIEW_COMBAT_AIM &&
        (plan.sway_amp_p > 0.0f || plan.sway_amp_y > 0.0f) && plan.sway_freq_hz > 0.0f) {
        const float freq = fastmove::clampf(plan.sway_freq_hz, 0.2f, 2.5f);
        st.sway_phase += 2.0f * kAimPi * freq * in.dt_s;
        if (st.sway_phase >= 2.0f * kAimPi) st.sway_phase -= 2.0f * kAimPi;
        want_p = detail::clamp_pitch(want_p + plan.sway_amp_p * detail::fast_sin_rad(st.sway_phase));
        want_y = detail::wrap_180(want_y + plan.sway_amp_y * detail::fast_cos_rad(st.sway_phase * 0.79f));
    }

    const bool is_turret_mount = (plan.plan_flags & kAimPlanFlagTurretMount) != 0u;
    if (plan.curve_mode == AIM_CURVE_ABCURVES_PRODMP) {
        detail::step_abcurve_motor(st, plan, want_p, want_y, in.dt_s);
    } else {
        const float sp_prev_p = st.live_view.pitch;
        const float sp_prev_y = st.live_view.yaw;
        fastmove::step_spring(st.live_view, want_p, want_y, in.dt_s, plan.spring_params);
        if (is_turret_mount) {
            const float turret_scale = (plan.spring_params.wmax > 0.0f)
                ? fastmove::clampf(plan.spring_params.wmax / kTurretYawCapDps, 0.55f, 1.0f)
                : 1.0f;
            const float wlim_p = kTurretPitchCapDps * turret_scale;
            const float wlim_y = kTurretYawCapDps * turret_scale;
            const float inv_dt = (in.dt_s > 1e-4f) ? (1.0f / in.dt_s) : 333.3333f;
            float wp = detail::wrap_180(st.live_view.pitch - sp_prev_p) * inv_dt;
            float wy = detail::wrap_180(st.live_view.yaw - sp_prev_y) * inv_dt;
            if (std::fabs(wp) > wlim_p || std::fabs(wy) > wlim_y) {
                wp = fastmove::clampf(wp, -wlim_p, wlim_p);
                wy = fastmove::clampf(wy, -wlim_y, wlim_y);
                st.live_view.wp = wp;
                st.live_view.wy = wy;
                st.live_view.pitch = detail::clamp_pitch(sp_prev_p + wp * in.dt_s);
                st.live_view.yaw = detail::wrap_180(sp_prev_y + wy * in.dt_s);
            }
        }
        st.live_view.pitch = detail::clamp_pitch(st.live_view.pitch);
        const float ep = detail::wrap_180(want_p - st.live_view.pitch);
        const float ey = detail::wrap_180(want_y - st.live_view.yaw);
        const float rem_sq = ep * ep + ey * ey;
        const float wmag_sq = st.live_view.wp * st.live_view.wp + st.live_view.wy * st.live_view.wy;
        const float db2 = plan.settle_deadband_deg * plan.settle_deadband_deg;
        st.phase = (rem_sq < db2 && wmag_sq < 25.0f)
                       ? AIM_PHASE_SETTLED
                       : ((rem_sq >= 64.0f) ? AIM_PHASE_BALLISTIC_FLICK : AIM_PHASE_PURSUIT);
    }

    // Step 3: 3 ms ViewKick (0x438680 OVERWRITE + 0x4722f0 return) + delayed pull-down + Focus flinch (v2)
    // NEVER apply flinch or motor jolt during VIEW_HANDS_HARD_OVERRIDE
    // or active offhand throws (offhand_cmd.active != 0) so tagging a bot mid-throw never bounces a frag off its doorframe!
    float jolt_p = 0.0f, jolt_y = 0.0f;
    const bool just_fired_shot = detail::step_viewkick_3ms(
        slot.recoil_state, slot.recoil_plan, in.full_ads, in.hold_breath_active, in.dt_s, &jolt_p, &jolt_y);
    const bool flinch_v2_on = (slot.recoil_plan.enabled & kRecoilPlanFlagFlinchV2) != 0u;
    const bool offhand_throw_active = (slot.offhand_cmd.active != 0u);
    if (flinch_v2_on && !offhand_throw_active && (jolt_p != 0.0f || jolt_y != 0.0f) &&
        (eff_tier == VIEW_COMBAT_AIM || eff_tier == VIEW_NONCOMBAT_LOOK)) {
        st.live_view.pitch = detail::clamp_pitch(st.live_view.pitch + jolt_p);
        st.live_view.yaw   = detail::wrap_180(st.live_view.yaw + jolt_y);
    }

    const bool apply_combat_vk = (eff_tier == VIEW_COMBAT_AIM && slot.recoil_plan.enabled != 0u);
    const bool apply_noncombat_flinch =
        (flinch_v2_on && !offhand_throw_active && eff_tier == VIEW_NONCOMBAT_LOOK && slot.recoil_plan.enabled != 0u);
    const float eff_flinch_p = offhand_throw_active ? 0.0f : slot.recoil_state.flinch_off_p;
    const float eff_flinch_y = offhand_throw_active ? 0.0f : slot.recoil_state.flinch_off_y;
#ifndef BODY_MUTANT_PRONE_CLAMP_NO_SYNC
    if (in.is_prone) {
        // Prone / PM_LASTSTAND yaw/pitch clamp sync (0x41f4d0 -> 0x420d00):
        // Engine limits proneDirection spin to 55 deg/s and clamps viewangles (+/-85 deg yaw, +/-45 deg pitch)
        // when geometry blocks rotation. Pull st.live_view back within the engine's live clamp envelope so
        // live_view and ps->delta_angles never wind up past the physical clamp.
        constexpr float kProneYawSlackDeg = 3.0f;
        constexpr float kPronePitchSlackDeg = 3.5f;
        const float vk_p_off = apply_combat_vk
            ? (slot.recoil_state.vk_pitch + slot.recoil_state.comp_pitch + eff_flinch_p)
            : (apply_noncombat_flinch ? eff_flinch_p : 0.0f);
        const float vk_y_off = apply_combat_vk
            ? (slot.recoil_state.vk_yaw + slot.recoil_state.comp_yaw + eff_flinch_y)
            : (apply_noncombat_flinch ? eff_flinch_y : 0.0f);
        const float est_base_p = detail::clamp_pitch(detail::clamp_pitch(in.live_pitch) - vk_p_off);
        const float est_base_y = detail::wrap_180(fastmove::angle_clamp_180(in.live_yaw) - vk_y_off);
        const float dy_live = detail::wrap_180(st.live_view.yaw - est_base_y);
        bool clamped_prone = false;
        if (std::fabs(dy_live) > kProneYawSlackDeg) {
            st.live_view.yaw = detail::wrap_180(
                est_base_y + ((dy_live > 0.0f) ? kProneYawSlackDeg : -kProneYawSlackDeg));
            if ((dy_live > 0.0f && st.live_view.wy > 0.0f) ||
                (dy_live < 0.0f && st.live_view.wy < 0.0f)) {
                st.live_view.wy = 0.0f;
            }
            clamped_prone = true;
        }
        const float dp_live = st.live_view.pitch - est_base_p;
        if (std::fabs(dp_live) > kPronePitchSlackDeg) {
            st.live_view.pitch = detail::clamp_pitch(
                est_base_p + ((dp_live > 0.0f) ? kPronePitchSlackDeg : -kPronePitchSlackDeg));
            if ((dp_live > 0.0f && st.live_view.wp > 0.0f) ||
                (dp_live < 0.0f && st.live_view.wp < 0.0f)) {
                st.live_view.wp = 0.0f;
            }
            clamped_prone = true;
        }
        if (clamped_prone &&
            (st.phase == AIM_PHASE_BALLISTIC_FLICK ||
             st.phase == AIM_PHASE_CORRECTIVE_SUBMOVE ||
             st.phase == kAimPhasePanicBounce)) {
            st.phase = AIM_PHASE_PURSUIT;
        }
    }
#endif
    if (is_turret_mount) {
        // WS-C: Smoothly resync internal live_view against engine ps->viewangles when the driver
        // rotates the tank hull/turret underneath Seat 1 or physical cupola stops clamp rotation.
        constexpr float kTurretResyncSlackDeg = 4.0f;
        const float live_p = detail::clamp_pitch(in.live_pitch);
        const float live_y = fastmove::angle_clamp_180(in.live_yaw);
        const float dy_live = detail::wrap_180(st.live_view.yaw - live_y);
        const float dp_live = st.live_view.pitch - live_p;
        bool resynced = false;
        if (std::fabs(dy_live) > kTurretResyncSlackDeg) {
            st.live_view.yaw = detail::wrap_180(
                live_y + ((dy_live > 0.0f) ? kTurretResyncSlackDeg : -kTurretResyncSlackDeg));
            if ((dy_live > 0.0f && st.live_view.wy > 0.0f) || (dy_live < 0.0f && st.live_view.wy < 0.0f)) {
                st.live_view.wy = 0.0f;
            }
            resynced = true;
        }
        if (std::fabs(dp_live) > kTurretResyncSlackDeg) {
            st.live_view.pitch = detail::clamp_pitch(
                live_p + ((dp_live > 0.0f) ? kTurretResyncSlackDeg : -kTurretResyncSlackDeg));
            if ((dp_live > 0.0f && st.live_view.wp > 0.0f) || (dp_live < 0.0f && st.live_view.wp < 0.0f)) {
                st.live_view.wp = 0.0f;
            }
            resynced = true;
        }
        if (resynced &&
            (st.phase == AIM_PHASE_BALLISTIC_FLICK || st.phase == AIM_PHASE_CORRECTIVE_SUBMOVE)) {
            st.phase = AIM_PHASE_PURSUIT;
        }
    }
    const float cmd_view_p = apply_combat_vk
        ? detail::clamp_pitch(st.live_view.pitch + slot.recoil_state.vk_pitch +
                              slot.recoil_state.comp_pitch + eff_flinch_p)
        : (apply_noncombat_flinch
            ? detail::clamp_pitch(st.live_view.pitch + eff_flinch_p)
            : st.live_view.pitch);
    const float cmd_view_y = apply_combat_vk
        ? detail::wrap_180(st.live_view.yaw + slot.recoil_state.vk_yaw +
                           slot.recoil_state.comp_yaw + eff_flinch_y)
        : (apply_noncombat_flinch
            ? detail::wrap_180(st.live_view.yaw + eff_flinch_y)
            : st.live_view.yaw);

    const float err_p = detail::wrap_180(plan.target_pitch - st.live_view.pitch);
    const float err_y = detail::wrap_180(plan.target_yaw - st.live_view.yaw);
    const float err_sq = err_p * err_p + err_y * err_y;
    const float err_live_deg = std::sqrt(err_sq);
    if (in.piece_idx == 0u || launcher_lock) {
        st.last_aim_err_deg = err_live_deg;
    }

    int32_t enc_p = detail::fast_angle_to_cmd(cmd_view_p, in.delta_pitch);
    int32_t enc_y = detail::fast_angle_to_cmd(cmd_view_y, in.delta_yaw);

    // IW5 0x4283c0 hipfire/launcher spread-decay guardrail (Step 3 preservation):
    // Full ADS (ps+0x378 >= 1.0f) & non-combat look ALWAYS run full smooth 3 ms.
    // Between hipfire shots (!full_ads && !just_fired_shot), residual kick recovery steps on hip_step_stride
    // and freezes 0-LSB inside 0.08 deg so 0x4283c0 spread decay stays intact!
    bool hold_prev = false;
#ifdef BODY_MUTANT_SKIP_SETTLE_DEADBAND
    // Negative mutant: defeats 0x4283c0 exact-int hold by toggling 1 LSB every piece!
    (void)just_fired_shot;
    if (st.last_cmd_valid != 0u && enc_p == st.last_cmd_p && enc_y == st.last_cmd_y) {
        enc_y = (enc_y + ((in.piece_idx & 1u) ? 1 : -1)) & 0xFFFF;
    }
#else
    const float deadband = fastmove::clampf(plan.settle_deadband_deg, 0.0f, 1.0f);
    if (st.last_cmd_valid != 0u) {
        if (st.phase == kAimPhaseMousepadLift) {
            // Flat 0-delta hold while lifting mouse back across mousepad!
            hold_prev = true;
        } else if (launcher_lock && st.last_aim_err_deg <= (deadband > 0.25f ? deadband : 0.25f)) {
            hold_prev = true;
        } else if (eff_tier == VIEW_COMBAT_AIM && !in.full_ads && !just_fired_shot) {
#ifdef BODY_MUTANT_RECOIL_BREAKS_0X4283C0_DECAY
            // Negative mutant M11: disables hipfire spread-decay stride & 0.08 deg freeze whenever Step 3 recoil is enabled!
            const bool recoil_bypass_hip = (slot.recoil_plan.enabled != 0u);
#else
            const bool recoil_bypass_hip = false;
#endif
            if (!recoil_bypass_hip) {
                if (plan.combat_view_mode == COMBAT_VIEW_50MS_PIECE0_HIP) {
                    if (in.piece_idx != 0u) hold_prev = true;
                } else if (plan.combat_view_mode == COMBAT_VIEW_HIP_STEP_STRIDE) {
                    const uint32_t stride = (plan.hip_step_stride >= 1u) ? plan.hip_step_stride : 4u;
                    if ((in.piece_idx % stride) != 0u) hold_prev = true;
                } else if (slot.recoil_plan.enabled != 0u) {
                    const float res_mag = std::fabs(slot.recoil_state.vk_pitch) + std::fabs(slot.recoil_state.vk_yaw) +
                                          std::fabs(slot.recoil_state.comp_pitch);
                    if (res_mag > 0.0f) {
                        const uint32_t stride = (plan.hip_step_stride >= 1u) ? plan.hip_step_stride : 4u;
                        if ((in.piece_idx % stride) != 0u) hold_prev = true;
                    }
                    if (!hold_prev && (res_mag + err_live_deg) <= 0.08f) {
                        hold_prev = true;
                    }
                }
                if (!hold_prev && deadband > 0.0f) {
                    const float dp_cmd = std::fabs(detail::short_angle_delta_deg(enc_p, st.last_cmd_p));
                    const float dy_cmd = std::fabs(detail::short_angle_delta_deg(enc_y, st.last_cmd_y));
                    if (dp_cmd < deadband && dy_cmd < deadband &&
                        std::fabs(st.live_view.wp) < 8.0f && std::fabs(st.live_view.wy) < 8.0f) {
                        hold_prev = true;
                    }
                }
            }
        }
    }
#endif

    if (hold_prev) {
        out.cmd_p = st.last_cmd_p;
        out.cmd_y = st.last_cmd_y;
        out.zero_delta_hold = true;
        ++st.deadband_holds;
    } else {
        out.cmd_p = enc_p;
        out.cmd_y = enc_y;
        out.zero_delta_hold = (st.last_cmd_valid != 0u && enc_p == st.last_cmd_p && enc_y == st.last_cmd_y);
        if (out.zero_delta_hold) ++st.deadband_holds;
        st.last_cmd_p = enc_p;
        st.last_cmd_y = enc_y;
        st.last_cmd_valid = 1u;
    }
    out.write_angles = true;

    // Combat Button Edge Executor (Locks #1 & #3 + Step 3 Tier 4 Pre-ADS + Drag-Scope):
    // - On VIEW_NONCOMBAT_LOOK && pre_ads_active != 0: injects ONLY kCombatBtnAds (0x800), zero fire/melee/GSC!
    // - On VIEW_HANDS_HARD_OVERRIDE or hold_fire_hands: write_buttons stays strictly false!
    const bool combat_btn_on = (eff_tier == VIEW_COMBAT_AIM && slot.btn_cmd.combat_btn_active != 0u);
    if (!combat_btn_on) {
        bs.pulse_stage = 0u;
        bs.pending_pulse_mask = 0u;
        decay_melee_active();
        if (eff_tier == VIEW_NONCOMBAT_LOOK && slot.btn_cmd.pre_ads_active != 0u) {
#ifdef BODY_MUTANT_TIER4_PREADS_INJECTS_FIRE
            // Negative mutant M15: leaks kCombatBtnAttack during Tier 4 Belief Pre-ADS!
            const uint32_t pre_bits = kCombatBtnAds | kCombatBtnAttack;
#else
            const uint32_t pre_bits = kCombatBtnAds;
#endif
            out.out_buttons = merge_combat_buttons(in.incoming_buttons, pre_bits, true);
            out.write_buttons = true;
            bs.last_written_combat = pre_bits;
            return out;
        }
        bs.last_written_combat = 0u;
        return out;
    }

    uint32_t exec_bits = slot.btn_cmd.hold_mask & kCombatBtnMask;
    if (slot.btn_cmd.pulse_gen != bs.applied_pulse_gen) {
        bs.applied_pulse_gen = slot.btn_cmd.pulse_gen;
        bs.pending_pulse_mask = slot.btn_cmd.pulse_mask & kCombatBtnMask;
        if (bs.pending_pulse_mask != 0u) {
            bs.pulse_stage = ((bs.pending_pulse_mask & bs.last_written_combat) != 0u) ? 1u : 2u;
        } else {
            bs.pulse_stage = 0u;
        }
    }

    // 3 ms Drag-Scope cross-gate (kCombatFlagFireOnCross): strictly requires in.full_ads && in.weapon_ready
    // AND instantaneous 3 ms error <= cross_cone_deg! Holds fire pulse armed until the exact 3 ms crossing tick.
    bool fire_cross_gate_hold = false;
    if ((slot.btn_cmd.combat_flags & kCombatFlagFireOnCross) != 0u) {
        const float ep_3 = detail::wrap_180(want_p - cmd_view_p);
        const float ey_3 = detail::wrap_180(want_y - cmd_view_y);
        const float err_3 = std::sqrt(ep_3 * ep_3 + ey_3 * ey_3);
        const float cone = (slot.btn_cmd.cross_cone_deg > 0.1f) ? slot.btn_cmd.cross_cone_deg : 1.5f;
#ifdef BODY_MUTANT_DRAGSCOPE_FIRES_HIP
        // Negative mutant M13: ignores in.full_ads && in.weapon_ready on Drag-Scope cross-gate!
        const bool cross_ok = (err_3 <= cone);
#else
        const bool cross_ok = in.full_ads && in.weapon_ready && (err_3 <= cone);
#endif
        if (!cross_ok) {
            fire_cross_gate_hold = true;
            exec_bits &= ~slot.btn_cmd.fire_btn_mask;
        }
    }

    if (bs.pulse_stage == 1u) {
        // Clean 1-piece release so IW5 sees a fresh rising edge on the next piece
        exec_bits &= ~bs.pending_pulse_mask;
        bs.pulse_stage = 2u;
    } else if (bs.pulse_stage == 2u) {
        const bool is_fire_pulse = (bs.pending_pulse_mask & slot.btn_cmd.fire_btn_mask) != 0u;
        if (!(is_fire_pulse && fire_cross_gate_hold)) {
            exec_bits |= bs.pending_pulse_mask;
            ++bs.pulses_fired;
            if ((bs.pending_pulse_mask & kCombatBtnMelee) != 0u) {
                ++bs.melee_pulses_fired;
                bs.melee_active_pieces = 17u;  // ~50 ms window for GSC IsBotKnifing()
                out.write_melee_ent = true;
#ifdef BODY_MUTANT_MELEE_ENTITY0_TRAP
                // Negative mutant: leaves cmd+0x20 == 0 instead of sanitizing to 0x7ff!
                out.out_melee_ent = 0u;
                out.out_melee_dist = sanitize_melee_charge_dist(out.out_melee_ent, slot.btn_cmd.melee_charge_dist);
#else
#ifdef BODY_MUTANT_MELEE_PRONE_LUNGES
                const uint16_t raw_ent = sanitize_melee_lunge_ent(slot.btn_cmd.melee_lunge_ent);
#else
                const uint16_t raw_ent = in.is_prone
                                             ? static_cast<uint16_t>(kEntityNumNone)
                                             : sanitize_melee_lunge_ent(slot.btn_cmd.melee_lunge_ent);
#endif
                out.out_melee_ent = raw_ent;
#ifdef BODY_MUTANT_MELEE_ZERO_DIST_TRAP
                // Negative mutant: leaves cmd+0x22 == 0 even when lunging a valid target (0x421a30 v0=0 -> zero lunge!)
                out.out_melee_dist = 0u;
#else
                out.out_melee_dist = sanitize_melee_charge_dist(raw_ent, slot.btn_cmd.melee_charge_dist);
#endif
#endif
            }
            bs.pulse_stage = 0u;
            bs.pending_pulse_mask = 0u;
        }
    }

    if (bs.melee_active_pieces > 0u && !out.write_melee_ent) {
        decay_melee_active();
    }

    out.out_buttons = merge_combat_buttons(in.incoming_buttons, exec_bits, true);
    out.write_buttons = true;
    bs.last_written_combat = exec_bits;
    return out;
}

}  // namespace botbody
