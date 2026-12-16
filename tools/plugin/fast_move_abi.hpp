#pragma once
// Fast movement layer -- single-owner cross-DLL ABI (FastMoveApiV2).
//
// Ownership:
//   - bottickfix.dll owns the single static FastMoveSlot g_fm_slots[18] array and exports:
//       extern "C" __declspec(dllexport) FastMoveApiV2* __cdecl bottickfix_get_fastmove_api(uint32_t abi_ver);
//   - botnav.dll resolves the export lazily via GetModuleHandleA("bottickfix.dll") + GetProcAddress
//     (never hard-links), verifies abi_ver == 2 && struct_size == sizeof(FastMoveApiV2) &&
//     slot_size == sizeof(FastMoveSlot) && api->armed == 1 before writing.
//   - On shutdown, bottickfix.dll::on_shutdown() sets api->armed = 0 and zeroes g_fm_slots before
//     returning; botnav.dll::on_shutdown() clears its cached pointer. Single server main thread.
//   - Zero heap allocations anywhere in the hot 17-piece loop or ABI struct.

#include <cstdint>
#include <cstring>
#include "fast_move_exec.hpp"

namespace fastmove {

constexpr uint32_t kFastMoveAbiVersion = 2u;
constexpr uint32_t kFastMoveMaxSlots = static_cast<uint32_t>(botnav::hal::GameTraits::kMaxClients);
constexpr uint32_t kFastMoveMaxTail = 512u;

// Movement-only button ownership mask (sourced from GameTraits::Buttons::kInfantryMoveMask):
// Executor owns ONLY SPRINT, PRONE, CROUCH, JUMP; attack/ads/reload/use/melee/frag/smoke pass untouched.
constexpr uint32_t kMoveBtnMask = botnav::hal::GameTraits::Buttons::kInfantryMoveMask;

inline uint32_t merge_move_buttons(uint32_t incoming_buttons, uint32_t exec_buttons) noexcept {
    return (incoming_buttons & ~kMoveBtnMask) | (exec_buttons & kMoveBtnMask);
}

enum FastMoveMode : uint32_t {
    FM_OFF = 0u,
    FM_APPROACH_A = 1u,  // Form A: ordinary polygon path segment
    FM_APPROACH_B = 2u,  // Form B: link entry state -> automatic handoff into FM_TAIL
    FM_TAIL = 3u,        // Stored link tail playback (continuous spring + stored-record air steer)
};

struct TailCmd {
    int8_t fwd;
    int8_t right;
    uint16_t flags;      // bit 0: preserve_air_stick (e.g. air-strafe)
    uint32_t buttons;
    float pitch;
    float yaw;
};

// S2 FastMoveApiV2 exact 3 ms handoff / refusal receipt (owned exclusively by bottickfix.dll).
struct HandoffReceipt {
    uint32_t state;         // HandoffState: 0=pending, 1=handed_off, 2=speed, 3=heading, 4=lateral, 5=phase
    uint32_t phase;         // exact server-frame piece index 0..16 at handoff/refusal
    uint32_t delay_pieces;  // pieces waited before handoff (0=immediate, 1..16=forward/wait rescue)
    uint32_t was_unknown;   // 1 if phase evaluation touched an UNKNOWN (known==0) bit
    int32_t t_ms;           // exact piece cmd time (ms) at handoff/refusal
    float ex, ey, ez;       // exact body origin at handoff/refusal
    float ev;               // exact horizontal speed (u/s) at handoff/refusal
    float eyaw;             // exact velocity heading (deg) at handoff/refusal
    float herr;             // exact heading error vs axis_yaw (deg) at handoff/refusal
    float across;           // exact lateral offset vs axis (u) at handoff/refusal
    float vmin_approach;    // minimum horizontal speed observed across FM_APPROACH_B
    uint32_t still_ms;      // cumulative ms with spd <= 1.0 u/s across FM_APPROACH_B
};

struct FastMoveSlot {
    // Control written at 50 ms by botnav.dll (GSC -> botnav_op_v1 -> botnav.dll):
    uint32_t mode;                  // FastMoveMode
    uint32_t generation;            // bumped when starting a new segment or link
    uint32_t combat_aim_active;     // != 0: combat owns cmd.angles; bottickfix does not touch view
    uint32_t spring_seed_seq;       // bumped on combat -> movement hand-over to seed spring

    // Bidirectional spring hand-over:
    //   combat -> movement: GSC writes seed_spring and increments spring_seed_seq
    //   movement -> combat: bottickfix writes live_spring after every piece
    SpringState seed_spring;
    SpringState live_spring;
    SpringParams spring_params;

    // Targets for Form A / Form B / Tail:
    ApproachTarget approach;
    TailGroundTarget tail_ground;
    AirTarget air;
    float move_scale;               // fallback if ps+0x228 unreadable

    // Stored link tail (fixed capacity, zero heap allocations):
    uint32_t tail_len;
    uint32_t tail_ground_limit;
    uint32_t preserve_air_stick;
    TailCmd tail_cmds[kFastMoveMaxTail];

    // S2 FastMoveApiV2 entry-window & C2 phase-mask controls (written by botnav.dll / fill_fastmove_slot):
    uint32_t enforce_entry_window;  // 0 = legacy unconstrained handoff, 1 = S2 window + C2 phase enforcement
    uint32_t allow_unknown_phase;   // 0 = refuse UNKNOWN C2 phase bits (default), 1 = allow UNKNOWN nearer boundary
    uint32_t phase_back_mask;       // ProgHdr::phase_back_mask (bits 0..16 back-land, 17..24 fwd-known)
    uint32_t phase_fwd_and_known;   // ProgHdr::phase_fwd_and_known (bits 0..7 fwd-land, 8..24 back-known, 25 rest)
    float wait_speed_pct;           // max % speed deviation for within-frame phase wait (e.g. 3.0f)
    float speed_lo;                 // min entry horizontal speed (u/s)
    float speed_hi;                 // max entry horizontal speed (u/s)
    float heading_lo;               // min entry heading error vs axis_yaw (deg)
    float heading_hi;               // max entry heading error vs axis_yaw (deg)
    float max_across;               // max |across| lateral offset at entry (u; 0 = disabled)

    // Internal per-piece runtime state (owned exclusively by bottickfix.dll):
    uint32_t applied_generation;
    uint32_t applied_seed_seq;
    uint32_t handed_off_tail;       // != 0 once FM_APPROACH_B handed off into tail (never mutates slot.mode)
    uint32_t tail_idx;
    uint32_t left_ground;
    uint32_t air_ticks;
    uint32_t piece_phase;           // exact 0..16 server-frame piece index from think_hook
    uint32_t spring_initialized;
    uint32_t handoff_delay_pieces;  // pieces remaining before delayed forward/wait-rescue handoff
    uint32_t handoff_wait_origin;   // 0=none, 1=forward_boundary, 2=wait_rescue
    uint32_t approach_samples;      // FM_APPROACH_B pieces observed (for vmin_approach init)
    HandoffReceipt receipt;

    // Per-slot.2 counters (PROBE_MIN & Rule 1-9 proof):
    uint32_t executor_moves;        // Form A ordinary path-segment pieces executed
    uint32_t executor_link_moves;   // Form B / Tail link pieces executed
    uint32_t rule1_viol;            // sprint rule violations (must stay 0)
    uint32_t rule9_snap_viol;       // view-spring continuity violations (must stay 0)
};

struct FastMoveApiV1 {
    uint32_t abi_ver;
    uint32_t struct_size;
    uint32_t slot_size;
    volatile uint32_t armed;        // 1 while bottickfix.dll is armed; 0 after on_shutdown()
    FastMoveSlot* slots;
    uint32_t max_slots;
};
using FastMoveApiV2 = FastMoveApiV1;

using get_fastmove_api_fn = FastMoveApiV1* (__cdecl*)(uint32_t abi_ver);

// Exact IW5 usercmd_s angle encoding: float32 subtraction, double scale, int64 round, & 0xFFFF.
// Bit-exact match to tools/enginehost/s1host.cpp:397-402, f7b.py:94-100, DB3 0x420670 pm_view_from_cmd.
inline int32_t angle_to_cmd(float view_deg, float delta_deg) noexcept {
    const float diff = view_deg - delta_deg;
    const double x = static_cast<double>(diff) * (65536.0 / 360.0);
    const int64_t r = (x >= 0.0) ? static_cast<int64_t>(std::floor(x + 0.5))
                                 : -static_cast<int64_t>(std::floor(-x + 0.5));
    return static_cast<int32_t>(r & 0xFFFF);
}

// Check single-piece spring velocity continuity:
// |wy_after - wy_before| <= |k * ey - d * wy_before| * dt + tol
inline bool spring_continuity_ok(float before_yaw, float before_wy, float want_yaw,
                                 float after_wy, float dt_s, const SpringParams& p,
                                 float tol = 1e-3f) noexcept {
    const float sp = clampf(p.speed, 0.25f, 8.0f);
    const float t_aim = p.aim_time < 0.05f ? 0.05f : p.aim_time;
    float wn = sp / t_aim;
    if (wn > 18.0f) wn = 18.0f;
    const float k = wn * wn;
    const float zeta = p.zeta < 0.0f ? 0.0f : p.zeta;
    const float d = 2.0f * zeta * wn;
    const float ey = angle_clamp_180(want_yaw - before_yaw);
    const float max_dwy = std::fabs(k * ey - d * before_wy) * dt_s + tol;
    return std::fabs(after_wy - before_wy) <= max_dwy;
}

}  // namespace fastmove
