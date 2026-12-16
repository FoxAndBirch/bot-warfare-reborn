#pragma once
// Fast movement layer -- per-piece executor (Rules 1-9, zero heap allocations).
// Exact C++ match to tools/enginehost/s1_run.py (verified bit-exact by cross-language parity test).
// Designed to drop straight into bottickfix.cpp's 17-piece loop in.
//
// Engine facts verified in DB3 (iw5mp.exe):
//   - 0x41d3f0 pm_sprint_end_test: sprint ends on forward <= 105 (0x69); right stick unchecked.
//   - 0x41d5c1 pm_sprint_step: fresh 0x2 edge while ps.pm_flags & 0x4000 stops sprint & latches ps+0x20c.
//   - 0x422120 pm_cmd_scale: wish = 190 * (1.5 if sprinting else 1.0) * f * max(|fwd|*(0.7 if back), 0.8*|right|) / 127.
//   - 0x4225b0 pm_walk: right scaled by 0.667 while sprinting (0x4225d2); flat XY view projection; accel 9/12/19.
//   - 0x422360 pm_air_move: flat XY view projection, accel 1.0; 0x5ce820 integer velocity rounding (28.7 deg world-axis window, 333 u/s^2).
//   - _bot_aim.gsc:396-436,700-727: semi-implicit Euler view spring; movement look_turn aim_time=0.2 s -> wn=min(18, 4/0.2)=18 rad/s, zeta=0.7.

#include "hal/game_traits.hpp"

#include <cmath>
#include <cstdint>

namespace fastmove {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;
constexpr uint32_t kBtnSprint = botnav::hal::GameTraits::Buttons::kSprint;
constexpr uint32_t kPmfSprinting = botnav::hal::GameTraits::PmFlags::kSprinting;
constexpr uint32_t kPmfMantleOrLadder =
    botnav::hal::GameTraits::PmFlags::kMantle | botnav::hal::GameTraits::PmFlags::kLadder;
constexpr int32_t kEntityNone = botnav::hal::GameTraits::kEntityNumNone;
constexpr int kSprintFwdMin = 106;
constexpr float kSprintReachDeg = 33.7f;       // atan(0.667) = 33.69 deg (DB3 0x4225d2, _bot_internal.gsc:1867)
constexpr float kSprintReenterDeg = 30.0f;     // 3.7 deg hysteresis on Form A sprint re-entry (2nd reader 3f232cc5)
constexpr float kRunSpeed = 190.0f;
constexpr float kAirEffGravity = 680.0f;      // live 16x3+2 stepping (NOTES)

inline float angle_clamp_180(float a) noexcept {
    constexpr float kInv360 = 1.0f / 360.0f;
    a -= 360.0f * std::floor((a + 180.0f) * kInv360);
    return a;
}

inline float clampf(float v, float lo, float hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int8_t clamp_stick(int v) noexcept {
    if (v > 127) return 127;
    if (v < -127) return -127;
    return static_cast<int8_t>(v);
}

struct SpringParams {
    float speed = 4.0f;      // bots_aim_spring_speed default (_bot_aim.gsc:137)
    float aim_time = 0.2f;   // movement look_turn = 200 ms (_bot_difficulty.gsc:239,315,391)
    float zeta = 0.7f;       // bots_aim_zeta default (_bot_aim.gsc:196)
    float wmax = 0.0f;       // bots_aim_wmax default (0 = uncapped, _bot_aim.gsc:211)
};

struct SpringState {
    float pitch = 0.0f;
    float yaw = 0.0f;
    float wp = 0.0f;
    float wy = 0.0f;
};

// Exact _bot_aim.gsc:396-436, 700-727 semi-implicit Euler spring, stepped once per piece.
inline void step_spring(SpringState& s, float want_pitch, float want_yaw, float dt_s,
                        const SpringParams& p) noexcept {
    const float sp = clampf(p.speed, 0.25f, 8.0f);
    const float t_aim = p.aim_time < 0.05f ? 0.05f : p.aim_time;
    float wn = sp / t_aim;
    if (wn > 18.0f) wn = 18.0f;
    const float k = wn * wn;
    const float zeta = p.zeta < 0.0f ? 0.0f : p.zeta;
    const float d = 2.0f * zeta * wn;

    const float ep = angle_clamp_180(want_pitch - s.pitch);
    const float ey = angle_clamp_180(want_yaw - s.yaw);
    s.wp += (k * ep - d * s.wp) * dt_s;
    s.wy += (k * ey - d * s.wy) * dt_s;
    if (p.wmax > 0.0f) {
        s.wp = clampf(s.wp, -p.wmax, p.wmax);
        s.wy = clampf(s.wy, -p.wmax, p.wmax);
    }
    s.pitch = angle_clamp_180(s.pitch + s.wp * dt_s);
    s.yaw = angle_clamp_180(s.yaw + s.wy * dt_s);
}

struct BodyState {
    float x, y, z;
    float vx, vy, vz;
    float view_pitch, view_yaw;
    uint32_t pm_flags;
    int32_t ground_entity;
    uint32_t prev_buttons;
};

struct ApproachTarget {
    float target_x, target_y, target_z;  // entry point X
    float axis_x, axis_y;                // unit recorded axis a
    float axis_yaw;                      // degrees
    float target_speed;                  // desired entry speed u/s
    float move_scale;                    // ps+0x228 * stance_factor
    float want_pitch, want_yaw;          // takeoff/entry view angles (Rule 7)
    uint32_t hold_buttons;               // crouch/stance hold bits
    bool want_sprint;                    // whether entry state sprints
    bool form_b;                         // false = Form A (path segment), true = Form B (entry state)
    float look_dist;                     // path-follow lookahead (u), default 24.0f
    float kv;                            // velocity-heading damping gain, default 0.65f
    float ki;                            // integral gain (per 50 ms equiv scaled by dt/0.05), default 0.06f
    float integ;                         // persistent integral accumulator (bounded [-15, 15])
};

// Form B pre-takeoff tail-ground steering target (matches s1_run.py:428-439).
struct TailGroundTarget {
    float anchor_x, anchor_y;            // X (normal) or e['takeoff'] (long_flat_walk)
    float axis_x, axis_y;                // unit recorded axis a
    float axis_yaw;                      // degrees
    float target_speed;                  // program speed u/s
    float kv;                            // default 0.65f
    bool enabled;                        // true for Form B while ti < tail_ground_limit && !left_ground
    bool long_flat_walk;                 // true when tk_al > 45, |tk_ac| <= 15, |tk_dz| <= 5
};

// Stored-record-only in-air steering target (no ZERO trajectory lookup).
struct AirTarget {
    float land_x, land_y, land_z;
    float axis_x, axis_y;
    float deadband_u;                    // default 10.0 u: do not disturb healthy flights
    int air_ticks;                       // pieces elapsed since leaving ground
    bool enabled;
};

struct PieceCmd {
    int8_t fwd;
    int8_t right;
    uint32_t buttons;
    float pitch;
    float yaw;
    bool keep_sprint;
};

// S2 FastMoveApiV2 entry-window & C2 phase-mask handoff states (s15-s2-integration-inventory.md v4).
enum HandoffState : uint32_t {
    HANDOFF_PENDING = 0u,
    HANDOFF_OK = 1u,
    HANDOFF_REFUSE_SPEED = 2u,
    HANDOFF_REFUSE_HEADING = 3u,
    HANDOFF_REFUSE_LATERAL = 4u,
    HANDOFF_REFUSE_PHASE = 5u,
};

struct PhaseDecision {
    bool admit;           // true => hand off immediately (delay_pieces == 0) or after delay_pieces
    bool was_unknown;     // true if nearer-boundary bit was UNKNOWN (known == 0)
    bool is_forward;      // true if forward-boundary rescue (p in 9..16 -> next frame boundary)
    uint32_t delay_pieces;// 0 = immediate; 1..16 = pieces to wait before handoff
};

// Exact C2 phase-mask evaluator (
// docs/handoffs/records-c2-c3-.md:161-164, botnav_program_store.hpp:51-52):
//   phase_back_mask:     bits 0..16 back-land (0..16), bits 17..24 fwd-known (9..16)
//   phase_fwd_and_known: bits 0..7 fwd-land (9..16), bits 8..24 back-known (0..16), bit 25 rest-invariant
inline PhaseDecision eval_c2_phase(uint32_t back_mask, uint32_t fwd_and_known, uint32_t piece_p,
                                   bool allow_unknown, bool speed_allows_wait) noexcept {
    if ((fwd_and_known & (1u << 25)) != 0u) {
        return PhaseDecision{true, false, false, 0u};
    }
    const uint32_t p = piece_p % 17u;
    const bool back_land = ((back_mask >> p) & 1u) != 0u;
    const bool back_known = ((fwd_and_known >> (8u + p)) & 1u) != 0u;
    bool nearer_unknown = false;

    if (p <= 8u) {
        if (back_land) return PhaseDecision{true, false, false, 0u};
        if (!back_known) {
            nearer_unknown = true;
            if (allow_unknown) return PhaseDecision{true, true, false, 0u};
        }
    } else {
        const uint32_t fi = p - 9u;
        const bool fwd_land = ((fwd_and_known >> fi) & 1u) != 0u;
        const bool fwd_known = ((back_mask >> (17u + fi)) & 1u) != 0u;
        if (fwd_land) return PhaseDecision{true, false, true, 17u - p};
        if (back_land) return PhaseDecision{true, false, false, 0u};
        if (!fwd_known) {
            nearer_unknown = true;
            if (allow_unknown) {
                // If back boundary is a known miss, admit the unknown nearer forward boundary (17 - p),
                // never firing on the known-miss back boundary. If both boundaries are unknown, admit immediately.
                return PhaseDecision{true, true, back_known, back_known ? (17u - p) : 0u};
            }
        }
    }

    // Within-frame wait rescue: nearest passing back-phase within 1 frame if entry speed allows.
    if (speed_allows_wait) {
        for (uint32_t d = 1u; d <= 16u; ++d) {
            const uint32_t q = (p + d) % 17u;
            if (((back_mask >> q) & 1u) != 0u) {
                return PhaseDecision{true, nearer_unknown, false, d};
            }
        }
    }
    return PhaseDecision{false, nearer_unknown, false, 0u};
}

// Entry-window check at exact handoff piece (deterministic refusal priority: speed -> heading -> lateral).
inline HandoffState eval_entry_window(float spd, float herr_deg, float across, float target_speed,
                                      float speed_lo, float speed_hi,
                                      float heading_lo, float heading_hi,
                                      float max_across) noexcept {
    if ((speed_hi > 0.0f || speed_lo > 0.0f) && (spd < speed_lo || spd > speed_hi)) {
        return HANDOFF_REFUSE_SPEED;
    }
    if (target_speed > 1.0f && heading_hi > heading_lo && (herr_deg < heading_lo || herr_deg > heading_hi)) {
        return HANDOFF_REFUSE_HEADING;
    }
    if (max_across > 0.0f && std::fabs(across) > max_across) {
        return HANDOFF_REFUSE_LATERAL;
    }
    return HANDOFF_OK;
}

// .2b sprint-keep gate with 3.7 deg hysteresis on Form A:
//   - Form B (aligned link run-ups): preserves sprint whenever want_sprint.
//   - Form A while already sprinting: keeps sprint up to 33.7 deg (DB3 0x4225d2).
//   - Form A while not sprinting: requires <= 30.0 deg to press/re-enter sprint (prevents boundary churn).
inline bool sprint_keep_allowed(bool want_sprint, bool form_b, float wish_yaw_deg, float yaw_deg,
                                bool is_sprinting = true) noexcept {
    if (!want_sprint) return false;
    if (form_b) return true;
    const float limit = is_sprinting ? kSprintReachDeg : kSprintReenterDeg;
    return std::fabs(angle_clamp_180(wish_yaw_deg - yaw_deg)) <= limit;
}

// Exact 0x422120 pm_cmd_scale wish speed (matching physics.wish_of * move_scale).
inline float wish_speed_of(int8_t fwd, int8_t right, float move_scale, bool is_sprinting) noexcept {
    const float af = std::fabs(static_cast<float>(fwd)) * (fwd < 0 ? 0.7f : 1.0f);
    const float ar = std::fabs(static_cast<float>(right)) * 0.8f;
    const float m = af > ar ? af : ar;
    return kRunSpeed * (is_sprinting ? 1.5f : 1.0f) * move_scale * (m / 127.0f);
}

// Map desired world-XY heading (wish_yaw_deg) and target speed onto body (fwd, right)
// given current spring view yaw (yaw_deg). Exact IW5 right-hand convention:
//   fwd_vec   = ( cos(yaw),  sin(yaw))  -> bf =  cos(wish_yaw - yaw)
//   right_vec = ( sin(yaw), -cos(yaw))  -> br = -sin(wish_yaw - yaw)
// Verified bit-for-bit in Gate 0 against DB3 0x4225b0/0x422360.
inline void heading_to_stick(float wish_yaw_deg, float yaw_deg, float target_speed,
                             float move_scale, bool is_sprinting,
                             int8_t& out_fwd, int8_t& out_right,
                             bool keep_sprint = true) noexcept {
    const float rel = angle_clamp_180(wish_yaw_deg - yaw_deg) * kDeg2Rad;
    const float bf = std::cos(rel);
    const float br = -std::sin(rel);

    // While sprinting, pm_walk scales right byte by 0.667 (0x4225d2), so pre-compensate direction.
    const float br_adj = is_sprinting ? (br * (1.0f / 0.667f)) : br;
    const float mag = std::sqrt(bf * bf + br_adj * br_adj);
    const float inv_mag = mag > 1e-5f ? (1.0f / mag) : 0.0f;
    const float nf = mag > 1e-5f ? (bf * inv_mag) : 1.0f;
    const float nr = mag > 1e-5f ? (br_adj * inv_mag) : 0.0f;

    // 0x422120 pm_cmd_scale: wish = 190 * (1.5 if sprint) * move_scale * max(|f|*(0.7 if back), 0.8*|r_eff|) / 127
    const float base_wish = kRunSpeed * (is_sprinting ? 1.5f : 1.0f) * (move_scale > 0.05f ? move_scale : 0.05f);
    const float r_eff = is_sprinting ? (std::fabs(nr) * 0.667f) : std::fabs(nr);
    const float f_eff = std::fabs(nf) * (nf < 0.0f ? 0.7f : 1.0f);
    const float denom = (f_eff > 0.8f * r_eff) ? f_eff : (0.8f * r_eff);
    float scale = 127.0f;
    if (denom > 1e-4f && target_speed > 0.0f) {
        scale = (target_speed / base_wish) * (127.0f / denom);
    }
    const float max_axis = std::fabs(nf) > std::fabs(nr) ? std::fabs(nf) : std::fabs(nr);
    if (max_axis > 1e-5f && scale * max_axis > 127.0f) {
        scale = 127.0f / max_axis;
    }
    int fi = static_cast<int>(std::lround(nf * scale));
    int ri = static_cast<int>(std::lround(nr * scale));

    // Rule 1 (0x41d3f9): NEVER output forward <= 105 while sprinting (pm_flags & 0x4000) AND keeping sprint.
    // .2b: when !keep_sprint (!want_sprint or FM_APPROACH_A out of 33.7 deg reach), cap fi <= 105
    // so IW5 pm_sprint_end_test (0x41d3f0) cleanly exits sprint instead of trapping the bot in sprint.
    if (is_sprinting) {
        if (keep_sprint) {
            if (fi < kSprintFwdMin) fi = kSprintFwdMin;
        } else if (fi > kSprintFwdMin - 1) {
            fi = kSprintFwdMin - 1;
        }
    } else {
        if (fi == 0 && ri == 0) fi = 16;
    }
    out_fwd = clamp_stick(fi);
    out_right = clamp_stick(ri);
}

// Rotate a recorded ground stick (rec_fwd, rec_right) from rec_yaw_deg into cur_yaw_deg
// so Rule 9 view-spring lag (>2 deg) never deflects ground movement direction.
inline void rotate_recorded_ground_stick(int8_t rec_fwd, int8_t rec_right,
                                         float rec_yaw_deg, float cur_yaw_deg,
                                         float move_scale, bool is_sprinting,
                                         int8_t& out_fwd, int8_t& out_right) noexcept {
    if ((rec_fwd == 0 && rec_right == 0) || std::fabs(angle_clamp_180(cur_yaw_deg - rec_yaw_deg)) <= 2.0f) {
        out_fwd = rec_fwd;
        out_right = rec_right;
        return;
    }
    const float r_scaled = static_cast<float>(rec_right) * (is_sprinting ? 0.667f : 1.0f);
    const float wish_yaw = angle_clamp_180(rec_yaw_deg + std::atan2(-r_scaled, static_cast<float>(rec_fwd)) * kRad2Deg);
    const float rec_wish = wish_speed_of(rec_fwd, rec_right, move_scale, is_sprinting);
    heading_to_stick(wish_yaw, cur_yaw_deg, rec_wish, move_scale, is_sprinting, out_fwd, out_right);
}

// Form B excess-speed handoff predicate: leads handoff up to 6 u when arriving faster than target_speed.
inline bool should_handoff_entry(const BodyState& st, const ApproachTarget& tgt) noexcept {
    const float along = (st.x - tgt.target_x) * tgt.axis_x + (st.y - tgt.target_y) * tgt.axis_y;
    if (!tgt.form_b) return along >= 0.0f;
    const float spd = std::sqrt(st.vx * st.vx + st.vy * st.vy);
    const float excess = spd > tgt.target_speed ? (spd - tgt.target_speed) : 0.0f;
    const float lead = clampf(0.05f * excess, 0.0f, 6.0f);
    return along >= -lead;
}

// Per-piece ground approach step (Form A or Form B), exact match to s1_run.py:338-385.
inline PieceCmd step_ground_approach(const BodyState& st, ApproachTarget& tgt,
                                     SpringState& spr, float dt_s,
                                     const SpringParams& sp) noexcept {
    // 1. Step view spring continuously toward takeoff view (Rule 7 & Rule 9).
    step_spring(spr, tgt.want_pitch, tgt.want_yaw, dt_s, sp);

    // 2. Read sprint state from ps.pm_flags bit 0x4000.
    const bool is_sprinting = (st.pm_flags & kPmfSprinting) != 0;

    // 3. Compute lateral/along errors relative to entry X and axis a.
    const float dx = st.x - tgt.target_x;
    const float dy = st.y - tgt.target_y;
    const float nx = -tgt.axis_y;
    const float ny = tgt.axis_x;
    const float across = dx * nx + dy * ny;
    const float along = dx * tgt.axis_x + dy * tgt.axis_y;
    const float remain = along < 0.0f ? -along : 0.0f;

    const float spd = std::sqrt(st.vx * st.vx + st.vy * st.vy);
    const float vel_yaw = spd > 1.0f ? (std::atan2(st.vy, st.vx) * kRad2Deg) : tgt.axis_yaw;

    // Exact match to s1_run.py:353: Form A uses look_dist (24 u); Form B tightens to clamp(remain*0.5, 14, look_dist).
    const float base_look = tgt.look_dist > 6.0f ? tgt.look_dist : 24.0f;
    const float look = tgt.form_b ? clampf(remain * 0.5f, 14.0f, base_look) : base_look;
    // .2b/S2 mandatory low-speed anti-slide fade (FM_APPROACH_A only; Form B untouched):
    // Below 40 u/s (clipped on a teammate's 30-u capsule / starting from rest), fade lateral across pull and
    // velocity-heading feedback linearly to 0 so pure wish_yaw = axis_yaw lets PM_SlideMove slip cleanly past.
    float ls_w = 1.0f;
    if (!tgt.form_b) {
        ls_w = clampf((spd - 40.0f) * (1.0f / 40.0f), 0.0f, 1.0f);
        if (ls_w <= 0.0f) tgt.integ = 0.0f;
    }
    const float des_yaw = angle_clamp_180(tgt.axis_yaw - ls_w * std::atan2(across, look) * kRad2Deg);
    const float err = angle_clamp_180(des_yaw - vel_yaw);
    // .2b Catch #3b (FM_APPROACH_A only; Form B untouched): fade velocity-heading lead to 0
    // on sharp corner reversals (|err| in 60..110 deg) so 180-deg turns pull straight onto axis_yaw
    // instead of deflecting +-45 deg sideways.
    float kv_eff = tgt.kv * ls_w;
    float ki_eff = tgt.ki * ls_w;
    if (!tgt.form_b) {
        const float aerr = std::fabs(err);
        if (aerr >= 110.0f) {
            kv_eff = 0.0f;
            ki_eff = 0.0f;
            tgt.integ = 0.0f;
        } else if (aerr > 60.0f) {
            const float w = (110.0f - aerr) * (1.0f / 50.0f);
            kv_eff *= w;
            ki_eff *= w;
        }
    }
    tgt.integ = clampf(tgt.integ + ki_eff * (dt_s * 20.0f) * err, -15.0f, 15.0f);
    const float steer_delta = clampf(angle_clamp_180(des_yaw + kv_eff * err + tgt.integ - tgt.axis_yaw),
                                     -45.0f, 45.0f);
    const float wish_yaw = angle_clamp_180(tgt.axis_yaw + steer_delta);

    // Speed feedback: hold target_speed via analog stick (Rule 8).
    float cmd_speed = tgt.target_speed;
    if (spd > 1.0f && tgt.target_speed > 10.0f) {
        const float serr = tgt.target_speed - spd;
        cmd_speed = clampf(tgt.target_speed + 0.35f * serr, 15.0f, 350.0f);
    }

    const bool allow_sprint = sprint_keep_allowed(tgt.want_sprint, tgt.form_b, wish_yaw, spr.yaw, is_sprinting);
    int8_t fwd = 0, right = 0;
    heading_to_stick(wish_yaw, spr.yaw, cmd_speed, tgt.move_scale, is_sprinting, fwd, right, allow_sprint);

    // Sprint button guard (DB3 0x41d5c1) +.2b Catch #3a reach gate:
    // NEVER send a fresh 0x2 press while sprinting, and never re-press 0x2 while out of reach.
    uint32_t bt = tgt.hold_buttons;
    if (is_sprinting) {
        if (allow_sprint && (st.prev_buttons & kBtnSprint)) bt |= kBtnSprint;
    } else if (allow_sprint) {
        bt |= kBtnSprint;
    }

    return PieceCmd{fwd, right, bt, spr.pitch, spr.yaw, allow_sprint};
}

// Per-piece tail playback step, exact match to s1_run.py:406-455:
// Continuous view spring
// sprint guard
//   - Form B pre-takeoff tail-ground steering (incl. long_flat_walk to e['takeoff'])
//   - Rule 9 view-spring lag stick rotation on remaining ground tail pieces
// Stored-record-only world-axis air steering (signed dz + t_xy ladder cap + forward-allowed rising guard)
inline PieceCmd step_tail_piece(const BodyState& st,
                                int8_t rec_fwd, int8_t rec_right, uint32_t rec_buttons,
                                float rec_pitch, float rec_yaw, float move_scale,
                                const TailGroundTarget& tg, const AirTarget& air,
                                SpringState& spr, float dt_s,
                                const SpringParams& sp, bool preserve_air_stick) noexcept {
    // 1. View spring stays active continuously through handoff and tail.
    step_spring(spr, rec_pitch, rec_yaw, dt_s, sp);

    const bool is_sprinting = (st.pm_flags & kPmfSprinting) != 0;
    const bool on_ground = (st.ground_entity != kEntityNone);
    const bool on_special = (st.pm_flags & kPmfMantleOrLadder) != 0;
    int8_t fwd = rec_fwd;
    int8_t right = rec_right;
    uint32_t bt = rec_buttons;

    // 2. Sprint guard: never create a fresh 0x2 edge while already sprinting.
    if (is_sprinting && (bt & kBtnSprint) && !(st.prev_buttons & kBtnSprint)) {
        bt &= ~kBtnSprint;
    }

    // 3. Form B pre-takeoff tail-ground steering (matches s1_run.py:428-439) OR spring-lag stick rotation.
    if (tg.enabled && on_ground && !on_special) {
        const float spd = std::sqrt(st.vx * st.vx + st.vy * st.vy);
        const float nx = -tg.axis_y;
        const float ny = tg.axis_x;
        const float across = (st.x - tg.anchor_x) * nx + (st.y - tg.anchor_y) * ny;
        const float vel_yaw = spd > 1.0f ? (std::atan2(st.vy, st.vx) * kRad2Deg) : tg.axis_yaw;
        const float ref_spd = spd > tg.target_speed ? spd : tg.target_speed;
        const float lk = tg.long_flat_walk ? 24.0f : clampf(ref_spd * 0.14f, 14.0f, 36.0f);
        const float des_yaw = angle_clamp_180(tg.axis_yaw - std::atan2(across, lk) * kRad2Deg);
        const float err = angle_clamp_180(des_yaw - vel_yaw);
        const float wish_yaw = angle_clamp_180(
            tg.axis_yaw + clampf(angle_clamp_180(des_yaw + tg.kv * err - tg.axis_yaw), -35.0f, 35.0f));
        const float rec_wish = wish_speed_of(fwd, right, move_scale, is_sprinting);
        const float use_spd = rec_wish > tg.target_speed ? rec_wish : tg.target_speed;
        heading_to_stick(wish_yaw, spr.yaw, use_spd, move_scale, is_sprinting, fwd, right);
    } else if (on_ground && !on_special) {
        rotate_recorded_ground_stick(fwd, right, rec_yaw, spr.yaw, move_scale, is_sprinting, fwd, right);
    }

    // 4. Stored-record-only in-air world-axis steering (signed dz + t_xy ladder cap + forward-allowed rising guard).
    // Never overrides while pm_flags & 0x4000 is set (guarantees 0 Rule 1 violations).
    if (air.enabled && !preserve_air_stick && !on_ground && !on_special && !is_sprinting && air.air_ticks >= 10) {
        const float dx_l = air.land_x - st.x;
        const float dy_l = air.land_y - st.y;
        const float dist_xy = std::sqrt(dx_l * dx_l + dy_l * dy_l);
        const float spd_xy = std::sqrt(st.vx * st.vx + st.vy * st.vy);
        const float t_xy_raw = dist_xy / (spd_xy > 30.0f ? spd_xy : 30.0f);
        const float t_xy = t_xy_raw > 0.05f ? t_xy_raw : 0.05f;

        const float dz = st.z - air.land_z;  // signed!
        const float disc = st.vz * st.vz + 2.0f * kAirEffGravity * dz;
        const bool rising_below_apex = (disc < 0.0f);
        float t_rem = 0.0f;
        bool deep_vertical = false;
        if (rising_below_apex) {
            const float tv = st.vz * (1.0f / kAirEffGravity);
            const float tv_c = tv > 0.08f ? tv : 0.08f;
            t_rem = tv_c < t_xy ? tv_c : t_xy;
            deep_vertical = true;
        } else {
            const float t_z = (st.vz + std::sqrt(disc)) * (1.0f / kAirEffGravity);
            deep_vertical = (t_z > t_xy + 0.25f);
            t_rem = (deep_vertical && t_xy < t_z) ? t_xy : t_z;
        }

        if (t_rem > 0.03f) {
            const float ex = air.land_x - (st.x + st.vx * t_rem);
            const float ey = air.land_y - (st.y + st.vy * t_rem);
            const float nx = -air.axis_y;
            const float ny = air.axis_x;
            float e_along = ex * air.axis_x + ey * air.axis_y;
            const float e_cross = ex * nx + ey * ny;
            if ((rising_below_apex || deep_vertical || st.vz > 40.0f) && e_along < 0.0f) {
                e_along = 0.0f;
            }
            const float ex_use = e_along * air.axis_x + e_cross * nx;
            const float ey_use = e_along * air.axis_y + e_cross * ny;
            if (ex_use * ex_use + ey_use * ey_use > air.deadband_u * air.deadband_u) {
                float wx = 0.0f, wy = 0.0f;
                if (std::fabs(ex_use) >= std::fabs(ey_use)) {
                    wx = ex_use > 0.0f ? 1.0f : -1.0f;
                } else {
                    wy = ey_use > 0.0f ? 1.0f : -1.0f;
                }
                const float rad = spr.yaw * kDeg2Rad;
                const float cy = std::cos(rad);
                const float sy = std::sin(rad);
                const float bf = wx * cy + wy * sy;
                const float br = wx * sy - wy * cy;
                const float mx = std::fabs(bf) > std::fabs(br) ? std::fabs(bf) : std::fabs(br);
                const float sc = mx > 1e-5f ? (127.0f / mx) : 0.0f;
                fwd = clamp_stick(static_cast<int>(std::lround(bf * sc)));
                right = clamp_stick(static_cast<int>(std::lround(br * sc)));
            }
        }
    }

    // Strict Rule 1 protection on ANY piece while pm_flags & 0x4000 is set (ground OR air).
    if (is_sprinting && fwd < kSprintFwdMin) {
        fwd = static_cast<int8_t>(kSprintFwdMin);
    }

    return PieceCmd{fwd, right, bt, spr.pitch, spr.yaw, true};
}

}  // namespace fastmove
