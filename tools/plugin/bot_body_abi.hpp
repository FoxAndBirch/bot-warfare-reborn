#pragma once
// /Step 3 + Native Offhands native bot body layer -- single-owner cross-DLL ABI (BotBodyApiV5).
//
// Ownership (Step 3 ABI v4, Native Offhands ABI v5):
//   - bottickfix.dll owns the single static BotBodySlot g_body_slots[18] array alongside
//     FastMoveSlot g_fm_slots[18] (FastMoveApiV2 stays 100% intact for bots_native_body 0)
//     and exports:
//       extern "C" __declspec(dllexport) BotBodyApiV5* __cdecl bottickfix_get_body_api(uint32_t abi_ver);
//   - botnav.dll resolves the export lazily via GetModuleHandleA("bottickfix.dll") + GetProcAddress
//     (never hard-links), verifies abi_ver == 5 && struct_size == sizeof(BotBodyApiV5) &&
//     slot_size == sizeof(BotBodySlot) && api->armed == 1 before writing.
//   - On shutdown, bottickfix.dll::on_shutdown() sets api->armed = 0 and zeroes g_body_slots
//     before returning; botnav.dll::on_shutdown() clears its cached pointer. Single server main thread.
//   - Pure engine-free C++20 trivially-copyable POD, zero pointers/heap allocs in hot structs,
//     float32-clean for x87check.

#include <cstdint>
#include <cstring>
#include <type_traits>
#include "fast_move_abi.hpp"

namespace botbody {

constexpr uint32_t kBotBodyAbiVersion = 6u;
constexpr uint32_t kBotBodyMaxSlots   = fastmove::kFastMoveMaxSlots;
constexpr uint32_t kEntityNumNone     = static_cast<uint32_t>(botnav::hal::GameTraits::kEntityNumNone);

// Combat button ownership mask (sourced from GameTraits::Buttons; on T4 kCombatBtnDualLeft is 0 so
// infantry combat NEVER collides with WaW tank +gas 0x80000).
constexpr uint32_t kCombatBtnAttack     = botnav::hal::GameTraits::Buttons::kAttack;
constexpr uint32_t kCombatBtnMelee      = botnav::hal::GameTraits::Buttons::kMelee;
constexpr uint32_t kCombatBtnAds        = botnav::hal::GameTraits::Buttons::kAds;
constexpr uint32_t kCombatBtnHoldBreath = botnav::hal::GameTraits::Buttons::kHoldBreath;
constexpr uint32_t kCombatBtnDualLeft   = botnav::hal::GameTraits::Buttons::kDualLeft;

constexpr uint32_t kCombatBtnMask = botnav::hal::GameTraits::Buttons::kInfantryCombatMask;

constexpr uint32_t kBodyMoveBtnMask = fastmove::kMoveBtnMask;  // 0x2 | 0x100 | 0x200 | 0x400

inline uint32_t merge_combat_buttons(uint32_t incoming_buttons,
                                     uint32_t exec_combat_buttons,
                                     bool combat_active) noexcept {
    if (!combat_active) return incoming_buttons;
    return (incoming_buttons & ~kCombatBtnMask) | (exec_combat_buttons & kCombatBtnMask);
}

// DB3 0x421750 melee lunge guard: cmd+0x20 != 0x7ff latches pm_flags |= 0x10000 onto entity cmd+0x20.
// Never pass 0 or an unvalidated entity; default to 0x7ff (ENTITYNUM_NONE).
inline uint16_t sanitize_melee_lunge_ent(uint32_t ent) noexcept {
#ifdef BOTNAV_GAME_T4
    // T4 usercmd_s uses entity-free meleeChargeYaw (+0x1C) + meleeChargeDist (+0x20);
    // allow both client slots (0..63) and non-client actor_enemy_dog targets (64..1022).
    return (ent < kEntityNumNone) ? static_cast<uint16_t>(ent)
                                  : static_cast<uint16_t>(kEntityNumNone);
#else
    return (ent < kBotBodyMaxSlots) ? static_cast<uint16_t>(ent)
                                    : static_cast<uint16_t>(kEntityNumNone);
#endif
}

// DB3 0x410e10 AimTarget_UpdateMeleeCharge exact encoding for IW5 usercmd_s+0x22 (uint8_t meleeChargeDist):
//   raw = dist_2d_u - 30.0f  (30 u contact stop; 1 LSB = 1.0 raw world unit), clamped to [0, 255].
// Server 0x421750 copies cmd+0x22 -> ps+0x4dc; 0x421a30 launches at v0 = sqrt(2 * dist * 1200) for
// int((v0 / 1200) * 1000) ms (dist == 0 -> v0 == 0 -> instant abort / zero lunge!);
// 0x42d530 selects lunge-stab anim (9) when (ps->pm_flags & 0x10000) && dist > 64.0f.
inline uint8_t encode_melee_charge_dist(float dist_2d_u) noexcept {
    if (!(dist_2d_u > 30.0f)) return 0u;
    const float d = dist_2d_u - 30.0f;
    if (d >= 255.0f) return 255u;
    return static_cast<uint8_t>(d + 0.5f);
}

// DB3 0x421750 + 0x421a30 guard: cmd+0x22 MUST be 0 whenever cmd+0x20 == 0x7ff (non-lunge:
// glass/air/crouch/prone/no-target), and clamped to [0, 255] when lunging a valid entity 0..17.
inline uint8_t sanitize_melee_charge_dist(uint16_t sanitized_ent, uint32_t dist) noexcept {
#ifdef BOTNAV_GAME_T4
    if (sanitized_ent >= kEntityNumNone) return 0u;
#else
    if (sanitized_ent >= kBotBodyMaxSlots) return 0u;
#endif
    return (dist > 255u) ? 255u : static_cast<uint8_t>(dist);
}

// Unified 5-level view ownership priority:
enum BodyViewTier : uint32_t {
    VIEW_YIELD_REMOTE        = 0u,  // remote seat / linked / pm_type>=8 / off -> write 0 bytes to cmd
    VIEW_HARD_MOVEMENT_LOCK  = 1u,  // FLAG_LADDER_CATCH 1-tick snap, FM_TAIL, pm_flags & 0xC (mantle/ladder)
    VIEW_HANDS_HARD_OVERRIDE = 2u,  // GSC look_mode==2 (hold_fire_hands==1): grenade/C4/mine/crate/glass aim
    VIEW_COMBAT_AIM          = 3u,  // admitted target, shoot_after_time, or frozen-3D kill_tail
    VIEW_NONCOMBAT_LOOK      = 4u,  // look_mode==1 soft cue > memory > Belief query_preaim > corridor ahead
    VIEW_TIER_COUNT          = 5u,
};

enum AimCurveMode : uint32_t {
    AIM_CURVE_SPRING          = 0u,  // proven damped spring fallback (bots_aim_curve 0)
    AIM_CURVE_ABCURVES_PRODMP = 1u,  // Path (b) ABCurves-inspired ProDMP motor curve (bots_aim_curve 1)
};

// DB3 0x4283c0 hipfire spread-decay mode:
// Full ADS (ps+0x378 >= 1.0f) and non-combat look ALWAYS run at full smooth 3 ms regardless of mode.
enum CombatViewMode : uint32_t {
    COMBAT_VIEW_3MS_DEADBAND    = 0u,  // 3 ms continuous + <settle_deadband_deg exact-int freeze
    COMBAT_VIEW_50MS_PIECE0_HIP = 1u,  // non-ADS combat writes piece 0 only, holds pieces 1..16 (16/17 decay)
    COMBAT_VIEW_HIP_STEP_STRIDE = 2u,  // non-ADS combat writes every hip_step_stride pieces (e.g. 4 -> 13/17 decay)
};

enum AimCurvePhase : uint32_t {
    AIM_PHASE_SETTLED            = 0u,
    AIM_PHASE_BALLISTIC_FLICK    = 1u,
    AIM_PHASE_CORRECTIVE_SUBMOVE = 2u,
    AIM_PHASE_PURSUIT            = 3u,
};

// AimCurvePlan::plan_flags bits:
constexpr uint32_t kAimPlanFlagNone               = 0u;
constexpr uint32_t kAimPlanFlagLauncherSettleLock = 1u << 0;  // force 0-LSB hold for launcher spread decay
constexpr uint32_t kAimPlanFlagHardSnap1Tick      = 1u << 1;  // mirrors hard_snap != 0

// Flat GSC seam bitmasks (nav-2989 / nav-6142) for body_goal_v2 & body_state_v1:
constexpr uint32_t kLookModeAuto         = 0u;
constexpr uint32_t kLookModeOverrideSoft = 1u;
constexpr uint32_t kLookModeOverrideHard = 2u;

constexpr uint32_t kFirePolicyAllowFire      = 1u << 0;
constexpr uint32_t kFirePolicyAllowAds       = 1u << 1;
constexpr uint32_t kFirePolicyAllowMelee     = 1u << 2;
constexpr uint32_t kFirePolicyAllowHoldBreath= 1u << 3;
constexpr uint32_t kFirePolicyHoldFireHands  = 1u << 4;

constexpr uint32_t kSpecialFlagUsingRemote    = 1u << 0;
constexpr uint32_t kSpecialFlagPlantDefuse    = 1u << 1;
constexpr uint32_t kSpecialFlagCarryingPlace  = 1u << 2;
constexpr uint32_t kSpecialFlagStunnedShocked = 1u << 3;
constexpr uint32_t kSpecialFlagLastStand      = 1u << 4;
constexpr uint32_t kSpecialFlagFlashed        = 1u << 5;
constexpr uint32_t kSpecialFlagFriendlyFireOn = 1u << 6;
constexpr uint32_t kSpecialFlagThermalSmoke   = 1u << 7;
constexpr uint32_t kSpecialFlagHardcore       = 1u << 8;  // Hardcore 30 HP rules (incl. FFA dm where FF=0)

constexpr uint32_t kGoalStatusIdle       = 0u;
constexpr uint32_t kGoalStatusMoving     = 1u;
constexpr uint32_t kGoalStatusArrived    = 2u;
constexpr uint32_t kGoalStatusBadPath    = 3u;
constexpr uint32_t kGoalStatusLinkActive = 4u;

constexpr uint32_t kBodyFlagLadderCatchLock = 1u << 0;
constexpr uint32_t kBodyFlagMantleLock      = 1u << 1;
constexpr uint32_t kBodyFlagGlassAhead      = 1u << 2;
constexpr uint32_t kBodyFlagMeleeActive     = 1u << 3;  // c++_melee_active for GSC IsBotKnifing()
constexpr uint32_t kBodyFlagKillTailActive  = 1u << 4;

// Written at 50 ms by botnav.dll (botnav_body_planner.hpp), read at 3 ms by bottickfix.dll.
struct AimCurvePlan {
    uint32_t view_tier;            // BodyViewTier (0..4)
    uint32_t curve_mode;           // AimCurveMode (0=spring, 1=abcurves_prodmp)
    uint32_t combat_view_mode;     // CombatViewMode (0=3ms_deadband, 1=50ms_piece0_hip, 2=hip_step_stride)
    uint32_t hip_step_stride;      // non-ADS combat piece stride when combat_view_mode==2 (e.g. 4)
    uint32_t plan_seq;             // monotonic bump on new acquisition / target switch / override; 0 resets state
    uint32_t hard_snap;            // != 0: FLAG_LADDER_CATCH direct 1-tick snap to hard_lock_pitch/yaw
    uint32_t plan_flags;           // kAimPlanFlag*
    uint32_t skill_band;           // 0..7
    float    target_pitch;         // deg (desired angle incl. 50 ms recoil offset + blended angular error)
    float    target_yaw;           // deg
    float    target_vel_pitch;     // deg/s (3 ms predictive pursuit)
    float    target_vel_yaw;       // deg/s
    float    hard_lock_pitch;      // deg (-ladderFaceNormal exact snap)
    float    hard_lock_yaw;        // deg
    float    settle_deadband_deg;  // default 0.05f deg (~9.1 LSB) for 0x4283c0 non-ADS spread decay
    float    flick_dur_s;          // Fitts duration [0.09, 0.55] s
    float    arc_kappa;            // [-0.08, +0.08] lateral sin(pi*u) wrist bow
    float    overshoot_frac;       // [0.03, 0.18] primary impulse overshoot before corrective submovement
    float    reversal_lag_s;       // [0.08, 0.15] s pursuit reversal lag
    float    sway_amp_p;           // deg (0 when settled/snapping)
    float    sway_amp_y;           // deg
    float    sway_freq_hz;         // Hz (0.5..1.5)
    fastmove::SpringParams spring_params;  // fallback when curve_mode==0 or non-combat look
};

// Owned exclusively by 3 ms bottickfix.dll (botnav_aim_curve.hpp); read-back read-only by 50 ms botnav.dll.
struct AimCurveState {
    fastmove::SpringState live_view;  // pitch, yaw, wp, wy
    uint32_t applied_plan_seq;
    uint32_t phase;                   // AimCurvePhase (0..3)
    uint32_t last_cmd_valid;          // != 0 when last_cmd_p/y hold last written IW5 cmd.angles
    uint32_t initialized;             // != 0 once seeded from live ps+0x158 viewangles
    float    seg_t_s;
    float    seg_dur_s;
    float    seg_start_p;
    float    seg_start_y;
    float    seg_start_wp;
    float    seg_start_wy;
    float    seg_end_p;
    float    seg_end_y;
    float    seg_kappa;
    float    pursuit_vp;
    float    pursuit_vy;
    float    sway_phase;
    int32_t  last_cmd_p;              // exact 16-bit usercmd_s.angles[0] for 0x4283c0 0-LSB hold
    int32_t  last_cmd_y;              // exact 16-bit usercmd_s.angles[1] for 0x4283c0 0-LSB hold
    float    last_aim_err_deg;        // instantaneous |angle_delta(live_view, target)| for body_state_v1
    uint32_t deadband_holds;          // count of 3 ms pieces emitting bit-identical last_cmd_p/y
    uint32_t view_tier_counts[VIEW_TIER_COUNT];
};

// CombatBtnCmd::combat_flags bits (BotBodyApiV4)
constexpr uint32_t kCombatFlagNone        = 0u;
constexpr uint32_t kCombatFlagFireOnCross = 1u << 0;  // 3 ms Drag-Scope cross-gate (requires full_ads && weapon_ready)

// Written at 50 ms by botnav.dll (botnav_body_planner.hpp), read at 3 ms by bottickfix.dll.
// NO 6 ms autonomous semi-auto toggle in bottickfix.dll; planner enforces human
// semi_wait / bots_semi_bolt_min cadence and bumps pulse_gen only when a new press is earned.
struct CombatBtnCmd {
    uint32_t combat_btn_active;   // 0 when is_using_remote || hold_fire_hands || view_tier != VIEW_COMBAT_AIM
    uint32_t hold_mask;           // subset of kCombatBtnMask (ADS 0x800, HOLDBREATH 0x2000, full-auto fire)
    uint32_t pulse_mask;          // subset of kCombatBtnMask (semi/burst fire_btn_mask, MELEE 0x4)
    uint32_t pulse_gen;           // monotonic change counter; executor fires 1 clean release+press edge per bump
    uint32_t fire_btn_mask;       // 0x1, 0x80000, or 0x80001 per DB3 0x42a500
    uint32_t melee_lunge_ent;     // default 0x7ff (ENTITYNUM_NONE); sanitized before writing cmd+0x20
    uint32_t ff_blocked;          // diagnostic: 1 if 50 ms BulletTrace withheld fire for friendly
    int32_t  kill_tail_until_ms;  // diagnostic: server time ms when frozen-3D kill_tail expires (0 = inactive)
    uint32_t pre_ads_active;      // 1 when Tier 4 Belief Pre-ADS requests ONLY kCombatBtnAds (!)
    uint32_t combat_flags;        // kCombatFlag* (kCombatFlagFireOnCross for 3 ms Drag-Scope cross-gate)
    float    cross_cone_deg;      // 3 ms Drag-Scope angular cross threshold deg (e.g. 1.5 deg)
    uint32_t melee_charge_dist;   // IW5 cmd+0x22 1-byte lunge dist (raw world u [0..255], 0 when not lunging)
};

// Owned exclusively by 3 ms bottickfix.dll; read-back read-only by 50 ms botnav.dll.
struct CombatBtnExecState {
    uint32_t applied_pulse_gen;    // last pulse_gen consumed
    uint32_t pulse_stage;          // 0=idle, 1=release_edge_pending, 2=press_edge_pending
    uint32_t pending_pulse_mask;   // latched pulse_mask for active edge
    uint32_t last_written_combat;  // last combat bits emitted (subset of kCombatBtnMask)
    uint32_t pulses_fired;         // total discrete pulse edges emitted
    uint32_t melee_pulses_fired;   // total C++ melee (0x4) pulse edges emitted
    uint32_t melee_active_pieces;  // countdown (~17 pieces = 50 ms) after melee pulse for IsBotKnifing()
    uint32_t remote_yield_pieces;  // pieces yielded fail-open on remote seat / linked / pm_type >= 8
};

// RecoilPlan::enabled bit flags (zero ABI size change):
//   bit 0 (1): 3 ms ViewKick enabled (legacy burst behavior, bit-identical when bots_viewkick_fix=0)
//   bit 1 (2): bots_viewkick_fix=1 (pause-only burst decay time_since_shot > ft+0.08s & rapid gate ft<=0.42s)
// bit 2 (4): Unfair horizontal yaw recoil pull-down (human tiers stay 0% yaw pull, Wasteland)
// bit 3 (8): Believable Shooting (bots_human_gunplay_v2=1): hypot(pitch,roll) flinch v2 + 180-210 ms pull tau
constexpr uint32_t kRecoilPlanFlagEnabled       = 1u << 0;
constexpr uint32_t kRecoilPlanFlagPauseDecayFix = 1u << 1;
constexpr uint32_t kRecoilPlanFlagUnfairYaw     = 1u << 2;
constexpr uint32_t kRecoilPlanFlagFlinchV2      = 1u << 3;
constexpr uint32_t kRecoilPlanFlinchTierShift   = 4u;       // 3-bit tier bucket (0=Rookie..4=Legend) in bits 4..6
constexpr uint32_t kRecoilPlanFlinchTierMask    = 0x7u << kRecoilPlanFlinchTierShift;
constexpr uint32_t kRecoilPlanFlagFocusHalf     = 1u << 7;  // Focus proficiency (gclient+0x584 <= 0.75) halves jolt

// v3 Step 3: 50 ms weapon ViewKick / GunKick / Focus-flinch parameters written by botnav.dll,
// read at 3 ms by bottickfix.dll (DB3 0x436110/0x436300/0x436460/0x432db0/gclient+0x3704/+0x36bc).
struct RecoilPlan {
    uint32_t enabled;          // 0=off, bit0=enabled, bit1=bots_viewkick_fix (pause-only burst decay)
    uint32_t weapon_seq;       // bumped on wid/alt/reload/spawn -> resets RecoilState
    float    hip_pitch_min;    // 0x436110 kick velocity bounds (deg/s)
    float    hip_pitch_max;
    float    hip_yaw_min;
    float    hip_yaw_max;
    float    ads_pitch_min;
    float    ads_pitch_max;
    float    ads_yaw_min;
    float    ads_yaw_max;
    float    hip_center_speed; // 0x436300 restoring accel (deg/s^2)
    float    ads_center_speed; // 0x436460 restoring accel (deg/s^2)
    float    recoil_scale;     // ps+0x374 & 0x400 ? ps+0x3300/100.0f : 1.0f (Kick/prone)
    float    zoom_scale;       // tan(live_fov/2)/tan(40 deg) clamped [0.10, 1.0]
    float    clarity_mult;     // 0x430130 attachment tag: Iron 1.00, RDS/Holo 0.55, ACOG 1.25, Silencer 0.80
    float    fire_time_s;      // 0x432db0 iFireTime*0.001f clamped [0.03, 2.5]
    float    pull_gain;        // skill/pressure-scaled vertical hand compensation gain [0.25..0.92]
    float    pull_delay_s;     // human pull-down reaction delay [0.06..0.18] s
    float    gun_kick_pitch;   // live server gclient+0x3704
    float    gun_kick_yaw;     // live server gclient+0x3708
    float    flinch_pitch;     // live Focus-scaled gclient+0x36c4
    float    flinch_roll;      // live Focus-scaled gclient+0x36c0
    int32_t  flinch_time_ms;   // live gclient+0x36bc monotonic trigger
    uint32_t rng_seed;         // deterministic per-bot/weapon/shot seed
};

// Owned exclusively by 3 ms bottickfix.dll; read-back read-only by 50 ms botnav.dll.
struct RecoilState {
    uint32_t applied_weapon_seq;
    uint32_t pending_shots;      // incremented by bottickfix event-ring drain (EV_FIRE_WEAPON 42..45)
    uint32_t total_shots_fired;  // diagnostic monotonic shot counter
    uint32_t rng_state;
    int32_t  applied_flinch_time_ms;
    float    vk_pitch;           // exact 0x4722f0 CG_UpdateViewKick angle [-10, +10] deg
    float    vk_yaw;
    float    vk_vel_p;           // exact 0x438680 OVERWRITE kick velocity (deg/s)
    float    vk_vel_y;
    float    comp_pitch;         // active human pull-down counter-angle (deg; read back at 50 ms for post-kill pull!)
    float    comp_yaw;
    float    burst_time_s;       // continuous firing duration (s); decays when idle
    float    flinch_off_p;       // decaying Focus-scaled damage flinch offset (deg)
    float    flinch_off_y;
};

// Native Offhands (BotBodyApiV5): exact layout mirror of botoffhand::OffhandCmd (40 B)
// written at 50 ms by botnav.dll, read at 3 ms by bottickfix.dll.
// Keeps CombatBtnCmd (Tier 3) 100% untouched; active==0 passes 0x4000/0x8000/0x8 straight through from GSC.
struct OffhandCmdAbi {
    uint32_t active;             // 0 = OFF (GSC 0x4000/0x8000/0x8 pass straight through untouched!)
    uint32_t cmd_seq;            // monotonic bump per new throw request
    uint32_t slot_btn_bit;       // 0x4000 (+frag) or 0x8000 (+smoke)
    uint32_t is_throwback;       // 1 = level-triggered 0x42dbc0 throwback
    uint32_t cook_off_hold;      // 1 = hold slot_btn continuously in State 18 until release_fuse_ms
    uint32_t non_cook_cancel;    // 1 = WeaponDef+0x79a allows 0x200000 cancel in State 18
    uint32_t cancel_requested;   // 1 = mid-throw interrupt requests cancel (non-cook) or dump (cook)
    int32_t  release_fuse_ms;    // target ps+0x34 ms to release cook (clamped >= 550 ms)
    float    aim_pitch;          // deg (IW5 pitch, <0 up, >0 down), updated at 50 ms for locked anchor
    float    aim_yaw;            // deg
};

// Native Offhands (BotBodyApiV5): exact layout mirror of botoffhand::OffhandExecState (36 B)
// owned exclusively by 3 ms bottickfix.dll.
struct OffhandExecStateAbi {
    uint32_t applied_cmd_seq;    // last cmd_seq adopted
    uint32_t phase;              // botoffhand::OffhandPhase (0..8)
    uint32_t prev_emitted_slot;  // previous 3 ms substep emitted 0x4000/0x8000
    uint32_t suppress_state21;   // 1 while State-21 double-throw lockout is armed
    uint32_t view_released;      // 1 once weaponState==19 && weaponDelay==0 released Tier-2 view lock
    uint32_t edge_wait_pieces;   // 1 piece LOW before rising edge if prev was HIGH
    uint32_t emergency_dumps;    // monotonic counter of forced <= 550 ms Frag safety releases
    uint32_t state21_blocks;     // monotonic counter of 3 ms pieces where State 21 suppressed 0x4000|0x8000
    uint32_t throws_released;    // monotonic counter of exact weaponDelay==0 releases
};

struct BotBodySlot {
    uint32_t enabled;            // 0 = body inactive for this slot (FastMoveApiV2 runs untouched)
    uint32_t slot_gen;           // bumped on spawn / life reset -> bottickfix resets aim/btn/recoil/offhand state
    uint32_t applied_slot_gen;   // owned exclusively by bottickfix.dll
    // Crouch held at a standstill until this level time (ms); 0 = none. See bot_hold_crouch.hpp. It was unused
    // padding, so the layout and the ABI version stay the same.
    uint32_t hold_crouch_until_ms;
    AimCurvePlan        aim_plan;
    AimCurveState       aim_state;
    CombatBtnCmd        btn_cmd;
    CombatBtnExecState  btn_state;
    RecoilPlan          recoil_plan;
    RecoilState         recoil_state;
    OffhandCmdAbi       offhand_cmd;
    OffhandExecStateAbi offhand_exec;
};

struct BotBodyApiV5 {
    uint32_t          abi_ver;      // kBotBodyAbiVersion (6)
    uint32_t          struct_size;  // sizeof(BotBodyApiV5)
    uint32_t          slot_size;    // sizeof(BotBodySlot)
    volatile uint32_t armed;        // 1 while bottickfix.dll is armed; 0 after on_shutdown()
    BotBodySlot*      slots;        // static g_body_slots[18] owned by bottickfix.dll
    uint32_t          max_slots;    // kBotBodyMaxSlots (18)
};
using BotBodyApiV6 = BotBodyApiV5;

using get_bot_body_api_fn = BotBodyApiV5* (__cdecl*)(uint32_t abi_ver);

static_assert(std::is_trivially_copyable_v<AimCurvePlan>,        "AimCurvePlan must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<AimCurveState>,       "AimCurveState must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<CombatBtnCmd>,        "CombatBtnCmd must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<CombatBtnExecState>,  "CombatBtnExecState must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<RecoilPlan>,          "RecoilPlan must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<RecoilState>,         "RecoilState must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<OffhandCmdAbi>,       "OffhandCmdAbi must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<OffhandExecStateAbi>, "OffhandExecStateAbi must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<BotBodySlot>,         "BotBodySlot must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<BotBodyApiV5>,        "BotBodyApiV5 must be trivially copyable POD");
static_assert(sizeof(AimCurvePlan) == 104u,                      "AimCurvePlan ABI size changed");
static_assert(sizeof(AimCurveState) == 116u,                     "AimCurveState ABI size changed");
static_assert(sizeof(CombatBtnCmd) == 48u,                       "CombatBtnCmd ABI size changed");
static_assert(sizeof(CombatBtnExecState) == 32u,                 "CombatBtnExecState ABI size changed");
static_assert(sizeof(RecoilPlan) == 96u,                         "RecoilPlan ABI size changed");
static_assert(sizeof(RecoilState) == 56u,                        "RecoilState ABI size changed");
static_assert(sizeof(OffhandCmdAbi) == 40u,                      "OffhandCmdAbi ABI size changed");
static_assert(sizeof(OffhandExecStateAbi) == 36u,                "OffhandExecStateAbi ABI size changed");
static_assert(sizeof(BotBodySlot) == 544u,                       "BotBodySlot ABI size changed");

inline void reset_aim_state(AimCurveState& s) noexcept {
    std::memset(&s, 0, sizeof(s));
}

inline void reset_btn_state(CombatBtnExecState& s) noexcept {
    std::memset(&s, 0, sizeof(s));
}

inline void reset_recoil_state(RecoilState& s) noexcept {
    std::memset(&s, 0, sizeof(s));
}

inline void reset_offhand_exec(OffhandExecStateAbi& s) noexcept {
    std::memset(&s, 0, sizeof(s));
}

inline void init_default_plan(AimCurvePlan& p) noexcept {
    std::memset(&p, 0, sizeof(p));
    p.view_tier           = VIEW_YIELD_REMOTE;
    p.curve_mode          = AIM_CURVE_ABCURVES_PRODMP;
    p.combat_view_mode    = COMBAT_VIEW_3MS_DEADBAND;
    p.hip_step_stride     = 4u;
    p.settle_deadband_deg = 0.05f;
    p.flick_dur_s         = 0.22f;
    p.reversal_lag_s      = 0.11f;
    p.spring_params       = { 2.0f, 0.25f, 1.0f, 720.0f };
}

inline void init_default_btn_cmd(CombatBtnCmd& c) noexcept {
    std::memset(&c, 0, sizeof(c));
    c.fire_btn_mask   = kCombatBtnAttack;
    c.melee_lunge_ent = kEntityNumNone;
    c.cross_cone_deg  = 1.5f;
}

inline void init_default_recoil_plan(RecoilPlan& r) noexcept {
    std::memset(&r, 0, sizeof(r));
    r.hip_center_speed = 1200.0f;
    r.ads_center_speed = 1500.0f;
    r.recoil_scale     = 1.0f;
    r.zoom_scale       = 1.0f;
    r.clarity_mult     = 1.0f;
    r.fire_time_s      = 0.085f;
    r.pull_gain        = 0.55f;
    r.pull_delay_s     = 0.10f;
    r.rng_seed         = 0x5A17C0DEu;
}

}  // namespace botbody
