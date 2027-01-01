#pragma once
// botnav_offhand.hpp -- Native Offhands & Grenade Physics / Solver Core.
//
// Pure engine-free C++20, zero Windows/IW5 headers, zero heap allocations on hot path,
// pure LF, MSVC /O2 /W4 /WX /std:c++20 /arch:SSE2, float32 arithmetic.
//
// IW5 engine-verified physics & offhand state machine:
//   - WeaponDef+0x4fc/+0x500/+0x504 (projectileSpeed, projectileSpeedUp, projectileSpeedForward)
//     are int32_t (NOT float!): cast to float after reading; speedForward adds along XY aim.
//   - Exact launch velocity (0x4f7a70 -> 0x530d40 -> 0x530090, 0x437400):
//       v0 = fwd * spd + (0,0,spd_up) + xy_fwd * spd_fwd
//       n  = normalize(v0)
//       v_final = v0 + n * dot(ps->velocity, n)    (perpendicular strafing adds ZERO drift)
//     Gravity g = 800.0 u/s^2 (0x41a180).
//   - Point trace in flight (0x50e900, 0x50cfb0, 0x512fa0): zero-extent point, mask 0x02806091.
//   - Bounce/stick/fuse (0x50e970, 0x50e9f0, 0x50f1d2):
//       wall restitution R_n = 0.30, R_t = 0.60; Semtex sticks on first impact;
//       Concussion detonates on ground (nz > 0.7); Flash airbursts at 1.5 s (up to 5.5 s blind).
//   - 0x42dc10 initiation gates: edge on 0x4000 (+frag) / 0x8000 (+smoke); blocked by sprint
//     (ps+0x0c & 0x4000), (ps+0xf8 & 0x203800), (ps+0x374 & 0x1080), weaponState 29/30, or
//     (WeaponDef+0x793 && !on_ground). Allows re-initiation in State 21 (0x15) -> MUST suppress
//     0x4000|0x8000 LOW in State 21 to prevent double-throws!
//   - 0x42dbc0 throwback: level-triggered on cmd & 0x4000, runs BEFORE normal +frag when
//     ps+0x3c > 0 && ps+0x1e8 != 0x7ff.
//   - 0x42da90 State-18 hold: requires BOTH oldcmd & 0xc000 AND cmd & 0xc000 across all 17x3 ms
//     substeps. 0x42b510 suicides via EV_GRENADE_SUICIDE (0x60) when ps+0x34 <= 0 -> emergency
//     dump BEFORE ps+0x34 <= 550 ms!
//   - 0x42b260 State-19 windup: fires EV_FIRE_OFFHAND (0x31) at EXACT weaponDelay == 0 ->
//     release Tier-2 view lock immediately at weaponState == 19 && weaponDelay == 0!

#include "bot_body_abi.hpp"
#include "botnav_archetype_style.hpp"
#include "botnav_btz.hpp"
#include "botnav_flash_limit.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace botoffhand {

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

constexpr uint32_t kMaxSlots = botbody::kBotBodyMaxSlots;  // 18

// Offhand ownership bits (sourced from GameTraits::Buttons; on T4 kOffhandBtnCancel is 0 so
// infantry offhand NEVER collides with WaW tank +handbrake 0x200000).
constexpr uint32_t kOffhandBtnFrag   = botnav::hal::GameTraits::Buttons::kFrag;
constexpr uint32_t kOffhandBtnSmoke  = botnav::hal::GameTraits::Buttons::kSmoke;
constexpr uint32_t kOffhandBtnCancel = botnav::hal::GameTraits::Buttons::kOffhandCancel;
constexpr uint32_t kOffhandBtnUse    = botnav::hal::GameTraits::Buttons::kActivate;
constexpr uint32_t kOffhandSlotMask  = kOffhandBtnFrag | kOffhandBtnSmoke;
constexpr uint32_t kOffhandOwnedMask = botnav::hal::GameTraits::Buttons::kInfantryOffhandMask;

// IW5 weaponState (ps+0x24c)
constexpr uint32_t kWeapStateReady       = 0u;
constexpr uint32_t kWeapStateOffhandInit = 16u;  // 0x10 putaway gun
constexpr uint32_t kWeapStateOffhandPrep = 17u;  // 0x11 pin pull (sets ps+0x34 = WeaponDef+0x2e0)
constexpr uint32_t kWeapStateOffhandHold = 18u;  // 0x12 hold/cook (WeaponDef+0x792 skips to 19)
constexpr uint32_t kWeapStateOffhandFire = 19u;  // 0x13 throw windup (EV_FIRE_OFFHAND 0x31 at weaponDelay==0)
constexpr uint32_t kWeapStateDetonate    = 20u;  // 0x14 0-ammo C4 detonator (WeaponDef+0x78e != 0)
constexpr uint32_t kWeapStateOffhandEnd  = 21u;  // 0x15 raise weapon (0x42dc10 allows re-init -> LOCKOUT!)
constexpr uint32_t kWeapStateBlocked29   = 29u;
constexpr uint32_t kWeapStateBlocked30   = 30u;

// pm_flags & playerState gate masks (sourced from GameTraits)
constexpr uint32_t kPmFlagSprint     = botnav::hal::GameTraits::PmFlags::kSprinting;
constexpr uint32_t kPsF8BlockMask    = botnav::hal::GameTraits::OffhandMasks::kPsEFlagsBlock;
constexpr uint32_t kPs374BlockMask   = botnav::hal::GameTraits::OffhandMasks::kPsWeapFlagsBlock;
constexpr uint32_t kPerkQuickdrawPro = botnav::hal::GameTraits::OffhandMasks::kPerkQuickdrawPro;

// Offhand flight physics & trace constants
constexpr float    kGravityU           = 800.0f;       // 0x41a180
constexpr uint32_t kFlightTraceMask    = botnav::hal::GameTraits::OffhandMasks::kFlightTraceMask;
constexpr uint32_t kBlastLosTraceMask  = kFlightTraceMask & ~0x02000000u;  // World-only (strip CONTENTS_BODY!)
constexpr float    kDetLosLiftU        = 12.0f;        // Lift det_pos off surface before blast LOS
constexpr float    kWallRestitutionN   = 0.30f;        // 0x50e970 normal bounce
constexpr float    kWallRestitutionT   = 0.60f;        // 0x50e970 tangential retention (40% loss)
constexpr float    kGroundNormalMinZ   = 0.70f;        // Concussion ground-detonate threshold
constexpr float    kSkyExposureHighArc = 0.30f;        // High lob requires sky_exposure > 0.30
constexpr float    kTacticalFuseMargin = 0.15f;        // Concussion/Flash flight_t <= fuse - 0.15 s
constexpr float    kMaxSelfFlashS      = 0.25f;        // Unconditional self-flash veto >= 0.25 s
constexpr float    kMaxFlashDurationS  = 5.50f;        // MW3 max flash blind duration
constexpr float    kSelfBlastPadU      = 64.0f;        // Safety clearance outside own blast radius (+ 0.35s walk proj)
constexpr float    kC4OpenSelfSafeU    = 245.0f;       // OFFHAND_C4 open-LOS throw-time self-safe floor (no +kSelfBlastPadU!)
constexpr float    kC4ProtectedSelfSafeU = 185.0f;     // OFFHAND_C4 Blast Shield or solid-occlusion throw-time self-safe floor
constexpr float    kC4HardcoreOpenSafeU  = 280.0f;     // OFFHAND_C4 Hardcore (30 HP) open-LOS self & ally floor (>272 u lethal splash)
constexpr float    kC4WallInFaceU      = 64.0f;        // OFFHAND_C4 close wall-in-face veto
constexpr float    kSelfWalkProjS      = 0.35f;        // Pin-pull forward walk projection window (s)
constexpr float    kDoorwayHoldPadU    = 24.0f;        // Hold distance margin outside pending blast radius
constexpr int32_t  kFragEmergencyDumpMs = 550;         // Force Frag release BEFORE ps+0x34 <= 550 ms
constexpr float    kEmergencyDumpMaxDeg = 105.0f;      // +-105 deg 5-ray dump search fan
constexpr uint32_t kArcChords          = 3u;           // 3 parabolic chord segments via 0x50cfb0
constexpr uint32_t kMaxTracesPerSolve  = 8u;           // Hard per-solve trace cap <= 8 (<= 250 us on dense maps)
constexpr uint32_t kMaxFarWallBanks    = 2u;           // At most 2 far/back-wall banks for non-sticky offhands
constexpr uint32_t kDefaultMaxSolvesPerTick = 1u;      // Global <= 1 bot solve per 50 ms tick
constexpr uint32_t kMaxAlliesCheck     = kMaxSlots;

enum OffhandKind : uint8_t {
    OFFHAND_NONE       = 0u,
    OFFHAND_FRAG       = 1u,  // cookOffHold=1, 3.5 s fuse, 256 u blast
    OFFHAND_SEMTEX     = 2u,  // stickiness!=0, 2.0 s fuse, 256 u blast, 0 banks, 0 cook
    OFFHAND_CONCUSSION = 3u,  // 1.0 s ground-detonate, 512 u radius, 0 banks, 0 cook
    OFFHAND_FLASH      = 4u,  // 1.5 s airburst, 800 u radius, 0 banks, 0 cook
    OFFHAND_SMOKE      = 5u,  // 1.0 s fuse, 960 u/s, 0 banks, 0 cook
    OFFHAND_EMP        = 6u,  // 1.0 s fuse, 512 u wall-penetrating, 0 banks, 0 cook
    OFFHAND_THROWBACK  = 7u,  // native 0x42dbc0 level-triggered +frag throwback
    OFFHAND_C4         = 8u,  // remote-detonated C4 throw (no timed fuse, sticks near goal)
};

enum ArcFamily : uint8_t {
    ARC_NONE          = 0u,
    ARC_DIRECT_LOW    = 1u,  // Direct low arc
    ARC_COVER_OFFSET  = 2u,  // +32 / +64 / +96 u vertical cover-clearing offset
    ARC_DOORWAY_FLOOR = 3u,  // Direct doorway floor thread (tacticals; skips VORONOI_CUT/VIS_CUT)
    ARC_HIGH_LOB      = 4u,  // High mortar arc (sky_exposure > 0.30)
    ARC_FAR_WALL_BANK = 5u,  // Frag-only 2-point far/back-wall bank (0.3 N / 0.6 T)
    ARC_EMERGENCY_DUMP = 6u, // Mid-cook blocked Frag emergency dump within +-60 deg
};

enum SolveReject : uint8_t {
    SOLVE_OK                  = 0u,
    SOLVE_REJ_INVALID_INPUT   = 1u,
    SOLVE_REJ_TICK_BUDGET     = 2u,
    SOLVE_REJ_PRECOND         = 3u,
    SOLVE_REJ_OUT_OF_RANGE    = 4u,
    SOLVE_REJ_FUSE_EXCEEDED   = 5u,
    SOLVE_REJ_START_SOLID     = 6u,
    SOLVE_REJ_BLOCKED         = 7u,
    SOLVE_REJ_SLOW_GLASS      = 8u,
    SOLVE_REJ_CLIPMISSILE     = 9u,
    SOLVE_REJ_FRIENDLY_BODY   = 10u,
    SOLVE_REJ_SELF_HARM       = 11u,
    SOLVE_REJ_SELF_FLASH      = 12u,
    SOLVE_REJ_FRIENDLY_FIRE   = 13u,
    SOLVE_REJ_THROWBACK_PRIO  = 14u,
};

enum OffhandPhase : uint32_t {
    OH_PHASE_IDLE           = 0u,
    OH_PHASE_WAIT_NO_SPRINT = 1u,  // wait for ps+0x0c & 0x4000 to clear before rising edge
    OH_PHASE_PULSE_EDGE     = 2u,  // emit 0 -> 1 rising edge on 0x4000 or 0x8000
    OH_PHASE_PIN_PULL       = 3u,  // weaponState 16/17
    OH_PHASE_COOK_HOLD      = 4u,  // weaponState 18 (continuous hold across 17x3 ms substeps)
    OH_PHASE_THROW_WINDUP   = 5u,  // weaponState 19 (release view lock at weaponDelay == 0)
    OH_PHASE_RAISE_LOCKOUT  = 6u,  // weaponState 21 (force 0x4000|0x8000 LOW)
    OH_PHASE_CANCELING      = 7u,  // emit 0x200000 cancel for non-cookable
    OH_PHASE_DONE           = 8u,
};

// IW5 WeaponDef snapshot (projectile speeds are int32_t in WeaponDef)
struct OffhandWeaponDef {
    OffhandKind kind = OFFHAND_NONE;
    int32_t     projectile_speed_i = 940;     // WeaponDef+0x4fc (int32_t!)
    int32_t     projectile_speed_up_i = 120;  // WeaponDef+0x500 (int32_t!)
    int32_t     projectile_speed_fwd_i = 0;   // WeaponDef+0x504 (int32_t!, added along XY aim)
    int32_t     fuse_time_ms = 3500;          // WeaponDef+0x2e0 (int32_t ms)
    int32_t     pin_pull_ms = 350;            // WeaponDef+0x264 (int32_t ms)
    float       blast_radius_u = 256.0f;      // damage / flash / stun radius
    float       glass_shatter_vel = 400.0f;   // missileGlassShatterVel
    uint8_t     cook_off_hold = 0u;           // WeaponDef+0x779
    uint8_t     skip_state18_hold = 0u;       // WeaponDef+0x792 (skips State 18 straight to 19)
    uint8_t     requires_on_ground = 0u;      // WeaponDef+0x793
    uint8_t     non_cook_cancel = 1u;         // WeaponDef+0x79a (0x200000 cancel in State 18)
    uint8_t     stickiness = 0u;              // Semtex sticks on first impact (0x50f1d2)
    uint8_t     detonate_on_ground = 0u;      // Concussion detonates on ground (nz > 0.7)
    uint8_t     is_flash = 0u;                // Flashbang self-flash duration veto
    uint8_t     wall_penetrating = 0u;        // EMP ignores wall occlusion at detonation
    uint8_t     is_secondary_slot = 0u;       // 0 -> +frag (0x4000), 1 -> +smoke (0x8000)
};

inline OffhandWeaponDef make_iw5_frag_def() noexcept {
    OffhandWeaponDef d{};
    d.kind = OFFHAND_FRAG;
    d.projectile_speed_i = 940;
    d.projectile_speed_up_i = 120;
    d.projectile_speed_fwd_i = 0;
    d.fuse_time_ms = 3500;
    d.pin_pull_ms = 350;
    d.blast_radius_u = 256.0f;
    d.glass_shatter_vel = 400.0f;
    d.cook_off_hold = 1u;
    d.skip_state18_hold = 0u;
    d.requires_on_ground = 0u;
    d.non_cook_cancel = 0u;
    d.stickiness = 0u;
    d.detonate_on_ground = 0u;
    d.is_flash = 0u;
    d.wall_penetrating = 0u;
    d.is_secondary_slot = 0u;
    return d;
}

inline OffhandWeaponDef make_iw5_semtex_def() noexcept {
    OffhandWeaponDef d{};
    d.kind = OFFHAND_SEMTEX;
    d.projectile_speed_i = 940;
    d.projectile_speed_up_i = 120;
    d.projectile_speed_fwd_i = 0;
    d.fuse_time_ms = 2000;
    d.pin_pull_ms = 350;
    d.blast_radius_u = 256.0f;
    d.glass_shatter_vel = 400.0f;
    d.cook_off_hold = 0u;
    d.skip_state18_hold = 0u;
    d.requires_on_ground = 0u;
    d.non_cook_cancel = 1u;
    d.stickiness = 1u;
    d.detonate_on_ground = 0u;
    d.is_flash = 0u;
    d.wall_penetrating = 0u;
    d.is_secondary_slot = 0u;
    return d;
}

inline OffhandWeaponDef make_iw5_c4_def() noexcept {
    OffhandWeaponDef d{};
    d.kind = OFFHAND_C4;
    d.projectile_speed_i = 600;
    d.projectile_speed_up_i = 0;
    d.projectile_speed_fwd_i = 0;
    d.fuse_time_ms = 3500;
    d.pin_pull_ms = 200;
    d.blast_radius_u = 256.0f;
    d.glass_shatter_vel = 400.0f;
    d.cook_off_hold = 0u;
    d.skip_state18_hold = 0u;
    d.requires_on_ground = 0u;
    d.non_cook_cancel = 1u;
    d.stickiness = 1u;
    d.detonate_on_ground = 0u;
    d.is_flash = 0u;
    d.wall_penetrating = 0u;
    d.is_secondary_slot = 0u;
    return d;
}

inline OffhandWeaponDef make_iw5_concussion_def() noexcept {
    OffhandWeaponDef d{};
    d.kind = OFFHAND_CONCUSSION;
    d.projectile_speed_i = 940;
    d.projectile_speed_up_i = 120;
    d.projectile_speed_fwd_i = 0;
    d.fuse_time_ms = 1000;
    d.pin_pull_ms = 300;
    d.blast_radius_u = 512.0f;
    d.glass_shatter_vel = 400.0f;
    d.cook_off_hold = 0u;
    d.skip_state18_hold = 0u;
    d.requires_on_ground = 0u;
    d.non_cook_cancel = 1u;
    d.stickiness = 0u;
    d.detonate_on_ground = 1u;
    d.is_flash = 0u;
    d.wall_penetrating = 0u;
    d.is_secondary_slot = 1u;
    return d;
}

inline OffhandWeaponDef make_iw5_flash_def() noexcept {
    OffhandWeaponDef d{};
    d.kind = OFFHAND_FLASH;
    d.projectile_speed_i = 940;
    d.projectile_speed_up_i = 120;
    d.projectile_speed_fwd_i = 0;
    d.fuse_time_ms = 1500;
    d.pin_pull_ms = 300;
    d.blast_radius_u = 800.0f;
    d.glass_shatter_vel = 400.0f;
    d.cook_off_hold = 0u;
    d.skip_state18_hold = 0u;
    d.requires_on_ground = 0u;
    d.non_cook_cancel = 1u;
    d.stickiness = 0u;
    d.detonate_on_ground = 0u;
    d.is_flash = 1u;
    d.wall_penetrating = 0u;
    d.is_secondary_slot = 1u;
    return d;
}

inline OffhandWeaponDef make_iw5_smoke_def() noexcept {
    OffhandWeaponDef d{};
    d.kind = OFFHAND_SMOKE;
    d.projectile_speed_i = 960;
    d.projectile_speed_up_i = 120;
    d.projectile_speed_fwd_i = 0;
    d.fuse_time_ms = 1000;
    d.pin_pull_ms = 300;
    d.blast_radius_u = 256.0f;
    d.glass_shatter_vel = 400.0f;
    d.cook_off_hold = 0u;
    d.skip_state18_hold = 0u;
    d.requires_on_ground = 0u;
    d.non_cook_cancel = 1u;
    d.stickiness = 0u;
    d.detonate_on_ground = 0u;
    d.is_flash = 0u;
    d.wall_penetrating = 0u;
    d.is_secondary_slot = 1u;
    return d;
}

inline OffhandWeaponDef make_iw5_emp_def() noexcept {
    OffhandWeaponDef d{};
    d.kind = OFFHAND_EMP;
    d.projectile_speed_i = 940;
    d.projectile_speed_up_i = 120;
    d.projectile_speed_fwd_i = 0;
    d.fuse_time_ms = 1000;
    d.pin_pull_ms = 300;
    d.blast_radius_u = 512.0f;
    d.glass_shatter_vel = 400.0f;
    d.cook_off_hold = 0u;
    d.skip_state18_hold = 0u;
    d.requires_on_ground = 0u;
    d.non_cook_cancel = 1u;
    d.stickiness = 0u;
    d.detonate_on_ground = 0u;
    d.is_flash = 0u;
    d.wall_penetrating = 1u;
    d.is_secondary_slot = 1u;
    return d;
}

// Live IW5 playerState_s offhand fields read via SEH in Part B
struct OffhandPlayerState {
    uint32_t weapon_state = 0u;           // ps+0x24c (16..21, 29, 30)
    int32_t  weapon_time_ms = 0;          // ps+0x240
    int32_t  weapon_delay_ms = 0;         // ps+0x244 (EV_FIRE_OFFHAND 0x31 fires at == 0 in State 19!)
    int32_t  grenade_time_left_ms = 0;    // ps+0x34 (counts down in State 18 when cookOffHold set)
    uint32_t pm_flags = 0u;               // ps+0x0c (0x4000 sprint)
    uint32_t ps_f8_flags = 0u;            // ps+0xf8 (0x203800 blocks 0x42dc10)
    uint32_t ps_374_flags = 0u;           // ps+0x374 (0x1080 blocks 0x42dc10)
    uint32_t perks_4ec = 0u;              // ps+0x4ec (0x80000 Quickdraw Pro)
    int32_t  throwback_time_ms = 0;       // ps+0x3c (> 0 means throwback active!)
    uint32_t cursor_hint_ent = botbody::kEntityNumNone;  // ps+0x1e8 (!= 0x7ff means throwback active!)
    bool     on_ground = true;            // ps+0x6c != 0x7ff
};

// BotBodyApiV5-ready trivially-copyable POD written at 50 ms by botnav.dll, read at 3 ms by bottickfix.dll
struct OffhandCmd {
    uint32_t active;             // 0 = OFF (GSC 0x4000/0x8000/0x8 pass straight through untouched!)
    uint32_t cmd_seq;            // monotonic bump per new throw request
    uint32_t slot_btn_bit;       // kOffhandBtnFrag (0x4000) or kOffhandBtnSmoke (0x8000)
    uint32_t is_throwback;       // 1 = level-triggered 0x42dbc0 throwback (Tier 3 allowed)
    uint32_t cook_off_hold;      // 1 = hold slot_btn continuously in State 18 until release_fuse_ms
    uint32_t non_cook_cancel;    // 1 = WeaponDef+0x79a allows 0x200000 cancel in State 18
    uint32_t cancel_requested;   // 1 = mid-throw interrupt requests cancel (non-cook) or dump (cook)
    int32_t  release_fuse_ms;    // target ps+0x34 ms to release cook (clamped >= kFragEmergencyDumpMs)
    float    aim_pitch;          // deg (IW5 pitch, <0 up, >0 down), updated at 50 ms for locked anchor
    float    aim_yaw;            // deg
};

// BotBodyApiV5-ready trivially-copyable POD owned exclusively by 3 ms bottickfix.dll
struct OffhandExecState {
    uint32_t applied_cmd_seq;     // last cmd_seq adopted
    uint32_t phase;               // OffhandPhase (0..8)
    uint32_t prev_emitted_slot;   // previous 3 ms substep emitted 0x4000/0x8000 (0x42dc10 edge & 0x42da90 hold)
    uint32_t suppress_state21;    // 1 while State-21 double-throw lockout is armed
    uint32_t view_released;       // 1 once weaponState==19 && weaponDelay==0 released Tier-2 view lock
    uint32_t edge_wait_pieces;    // 1 piece LOW before rising edge if prev was HIGH
    uint32_t emergency_dumps;     // monotonic counter of forced <= 550 ms Frag safety releases
    uint32_t state21_blocks;      // monotonic counter of 3 ms pieces where State 21 suppressed 0x4000|0x8000
    uint32_t throws_released;     // monotonic counter of exact weaponDelay==0 releases
};

static_assert(std::is_trivially_copyable_v<OffhandCmd>,       "OffhandCmd must be trivially copyable POD");
static_assert(std::is_trivially_copyable_v<OffhandExecState>, "OffhandExecState must be trivially copyable POD");
static_assert(sizeof(OffhandCmd) == 40u,                      "OffhandCmd POD size mismatch");
static_assert(sizeof(OffhandExecState) == 36u,                "OffhandExecState POD size mismatch");

inline void reset_offhand_cmd(OffhandCmd& c) noexcept {
    std::memset(&c, 0, sizeof(c));
}

inline void reset_offhand_exec_state(OffhandExecState& s) noexcept {
    std::memset(&s, 0, sizeof(s));
}

// Engine-free 0x50cfb0 zero-extent point trace result (mask 0x02806091)
struct PointTraceHit {
    bool     hit = false;
    bool     startsolid = false;
    float    fraction = 1.0f;
    Vec3f    pos{};
    Vec3f    normal{0.0f, 0.0f, 1.0f};
    uint32_t contents = 0u;
    bool     hit_glass = false;
    bool     hit_clipmissile = false;
    bool     hit_friendly_body = false;
};

struct OffhandTraceCallbacks {
    // 0x50cfb0(out, start, end, pass_ent, mask, priority_map) with zero bounds 0x812E18.
    PointTraceHit (*point_trace)(const Vec3f& a, const Vec3f& b, uint32_t mask, void* user) = nullptr;
    void* user = nullptr;
};

// Optional far/back-wall bank point visible through opening (non-sticky only, max 2)
struct FarWallBankCandidate {
    Vec3f wall_pos{};
    Vec3f wall_normal{0.0f, 0.0f, 1.0f};  // outward unit normal facing thrower/target
};

// Optional .btz doorway opening segment for direct tactical floor threading
struct DoorwayOpening {
    bool    valid = false;
    Vec3f   floor_center{};    // BtzExitDisk::center
    Vec3f   interior_floor{};  // point past doorway on interior floor
    uint8_t exit_flags = 0u;   // BtzExitDisk::flags (skip kExitFlagVoronoiCut | kExitFlagVisCut!)
};

struct OffhandSolveIn {
    OffhandWeaponDef   def{};
    OffhandPlayerState ps{};
    Vec3f              eye{};
    Vec3f              vel{};
    Vec3f              target{};
    float              sky_exposure = 0.0f;       // > 0.30 unlocks high lob arc (thrower zone)
    float              target_sky_exposure = 1.0f; // > 0.30 required on target zone too (default 1.0f = backward compat)
    float              skill_cook_margin_s = 0.55f;  // Frag cook buffer above flight_t (0.35-0.50 Sweat, 0.65-0.90 normal)
    bool               friendly_fire_on = false;  // false = Core (FF 0), true = Hardcore / Reflected FF
    bool               has_blast_shield = false;  // Blast Shield / Pro (allows 185 u Core C4 throw-time self-safe floor)
    bool               is_hardcore = false;       // Hardcore 30 HP rules (incl. HC FFA; enforces >=280 u open C4 self/ally safety)
    DoorwayOpening     doorway{};                 // optional .btz doorway opening for Concussion/Flash
    uint32_t           far_wall_count = 0u;       // capped to kMaxFarWallBanks (2) for Frag ONLY
    FarWallBankCandidate far_wall_banks[kMaxFarWallBanks]{};
    uint32_t           ally_count = 0u;           // active friendly positions (checked when friendly_fire_on)
    Vec3f              allies[kMaxAlliesCheck]{};
    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool                         style_enabled = false;
    botstyle::OffhandStyleSlice  style{};
    float                        aim_0_100 = 50.0f;
    bool                         unfair_override = false;
};

struct OffhandSolveOut {
    bool        accepted = false;
    SolveReject reject = SOLVE_REJ_BLOCKED;
    ArcFamily   family = ARC_NONE;
    float       aim_pitch = 0.0f;
    float       aim_yaw = 0.0f;
    float       flight_time_s = 0.0f;
    float       vertical_offset_u = 0.0f;
    int32_t     release_fuse_ms = kFragEmergencyDumpMs;
    Vec3f       anchor_target{};    // locked anchor target for 50 ms velocity-compensated re-aim
    Vec3f       det_pos{};          // predicted detonation position (for Core thrower-only hold & hitmarker)
    Vec3f       launch_vel{};
    uint32_t    traces_used = 0u;
    uint32_t    wall_banks_tested = 0u;
    bool        hold_until_release = false;  // True when doorway/roof-transition/close-lethal throw must pause walk-in
};

// Shared IW5 + T4 effective sky exposure (min of thrower zone & target zone; Rev 2 Fix 3)
inline float effective_sky_exposure(const OffhandSolveIn& in) noexcept {
    return std::fminf(in.sky_exposure, in.target_sky_exposure);
}

// WS2.4: AimCurvePlan::plan_flags bit 29 (zero ABI change; matches botbody::kAimPlanFlagCloseCombatDmg).
// Set by BodyPlanner when the bot took bullet/combat damage within 500 ms so post-release offhand
// camera recovery immediately yields to combat aim instead of capping downward return speed.
constexpr uint32_t kOffhandRecoveryDmgFlag = 1u << 29;
constexpr float    kOffhandRecoveryDegPerS = 200.0f;  // ~0.25-0.35 s smooth return for 50-70 deg high-lob

// WS2.4: Narrow ARC_HIGH_LOB braking strictly to skyward (<-45 deg) OR off-axis/backpedaling
// (dot(vel_2d, throw_dir_2d) < 0.5 && aim_pitch < -28 deg) lobs; forward jog-lobs stay mobile!
inline bool should_hold_high_lob_brake(const OffhandSolveIn& in, ArcFamily family,
                                       float aim_pitch, float aim_yaw) noexcept {
    if (family != ARC_HIGH_LOB) return false;
    if (in.def.kind == OFFHAND_NONE || in.def.kind == OFFHAND_SMOKE || in.def.kind == OFFHAND_THROWBACK) {
        return false;
    }
    if (aim_pitch < -45.0f) return true;
    if (aim_pitch < -28.0f) {
        const float spd2 = in.vel.x * in.vel.x + in.vel.y * in.vel.y;
        if (spd2 > 25.0f * 25.0f) {
            const float inv_spd = 1.0f / std::sqrtf(spd2);
            const float yr = aim_yaw * fastmove::kDeg2Rad;
            const float dot = (in.vel.x * inv_spd) * std::cosf(yr) +
                              (in.vel.y * inv_spd) * std::sinf(yr);
            if (dot < 0.5f) return true;
        }
    }
    return false;
}

// Shared IW5 + T4 doorway / roof-transition / close-lethal / high-lob-brake threshold-hold rule:
// Halts walk-in during putaway + pin-pull so the thrower doesn't walk under a low roof, into own blast,
// or backpedal while staring skyward. Leaves mobile forward jog-lobs (-28..-45 deg) & Smoke/Throwback free!
inline bool should_hold_offhand_threshold(const OffhandSolveIn& in,
                                          ArcFamily family = ARC_NONE,
                                          float aim_pitch = 0.0f,
                                          float aim_yaw = 0.0f) noexcept {
    if (in.def.kind == OFFHAND_NONE || in.def.kind == OFFHAND_SMOKE || in.def.kind == OFFHAND_THROWBACK) {
        return false;
    }
    if (in.doorway.valid) return true;
    if (in.sky_exposure > kSkyExposureHighArc && in.target_sky_exposure <= kSkyExposureHighArc) {
        return true;
    }
    if (in.def.is_secondary_slot == 0u) {
        const float dx = in.target.x - in.eye.x;
        const float dy = in.target.y - in.eye.y;
        const float dz = in.target.z - in.eye.z;
        const float d = std::sqrtf(dx * dx + dy * dy + dz * dz);
        if (d < (in.def.blast_radius_u + 160.0f)) return true;
    }
    if (should_hold_high_lob_brake(in, family, aim_pitch, aim_yaw)) return true;
    return false;
}

struct OffhandStats {
    uint64_t solves_requested = 0;
    uint64_t solves_accepted = 0;
    uint64_t solves_rej_budget = 0;
    uint64_t solves_rej_precond = 0;
    uint64_t solves_rej_self_harm = 0;
    uint64_t solves_rej_self_flash = 0;
    uint64_t solves_rej_ff = 0;
    uint64_t solves_rej_glass = 0;
    uint64_t solves_rej_clipmissile = 0;
    uint64_t solves_rej_friendly_body = 0;
    uint64_t solves_rej_fuse = 0;
    uint64_t solves_rej_blocked = 0;
    uint64_t wall_bank_attempts = 0;
    uint64_t traces_issued = 0;
    uint64_t cancels_issued = 0;
    uint64_t emergency_dumps_issued = 0;
};

// Pending friendly ordnance hazard (for Core thrower-only vs Hardcore team-wide doorway hold)
struct PendingOffhandHazard {
    int32_t thrower_ent = -1;
    Vec3f   det_pos{};
    float   blast_radius_u = 256.0f;
    bool    is_flash = false;
    int32_t expires_ms = 0;
};

namespace detail {

inline float dot3(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float len3(const Vec3f& v) noexcept {
    return std::sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline float dist3(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float dz = b.z - a.z;
    return std::sqrtf(dx * dx + dy * dy + dz * dz);
}

inline float dist2d(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    return std::sqrtf(dx * dx + dy * dy);
}

inline Vec3f add3(const Vec3f& a, const Vec3f& b) noexcept {
    return Vec3f{a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3f sub3(const Vec3f& a, const Vec3f& b) noexcept {
    return Vec3f{a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3f scale3(const Vec3f& v, float s) noexcept {
    return Vec3f{v.x * s, v.y * s, v.z * s};
}

inline float clamp_pitch_deg(float p) noexcept {
    return fastmove::clampf(p, -85.0f, 85.0f);
}

inline float wrap_180(float a) noexcept {
    while (a >= 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}

inline float yaw_deg_of(float dx, float dy) noexcept {
    return wrap_180(std::atan2f(dy, dx) * fastmove::kRad2Deg);
}

// IW5 forward unit vector from (pitch_deg, yaw_deg): pitch < 0 looks UP, pitch > 0 looks DOWN.
inline Vec3f forward_from_angles(float pitch_deg, float yaw_deg) noexcept {
    const float pr = pitch_deg * fastmove::kDeg2Rad;
    const float yr = yaw_deg * fastmove::kDeg2Rad;
    const float cp = std::cosf(pr);
    const float sp = std::sinf(pr);
    const float cy = std::cosf(yr);
    const float sy = std::sinf(yr);
    return Vec3f{cp * cy, cp * sy, -sp};
}

}  // namespace detail

// ---- 1. Pre-Gates & Capability Predicates ----

// Allow 1-bounce inner-doorframe / far-wall bank for non-sticky
// Frag (cookOffHold && !stickiness), Concussion (!stickiness), and Flash (!stickiness).
// Strictly keep Semtex (stickiness != 0), Smoke, and EMP at 0 wall-banks!
inline bool can_use_wall_bank(const OffhandWeaponDef& def) noexcept {
#ifdef OFFHAND_MUTANT_ALLOW_SEMTEX_STUN_BANK
    // Negative mutant: illegally enables wall banking for sticky Semtex & Smoke!
    (void)def;
    return true;
#else
    if (def.stickiness != 0u) return false;
    if (def.kind == OFFHAND_FRAG) return def.cook_off_hold != 0u;
    return def.kind == OFFHAND_CONCUSSION || def.kind == OFFHAND_FLASH;
#endif
}

// 0x42dbc0 throwback priority: level-triggered on +frag when ps+0x3c > 0 && ps+0x1e8 != 0x7ff
inline bool is_throwback_ready(const OffhandPlayerState& ps) noexcept {
    return ps.throwback_time_ms > 0 && ps.cursor_hint_ent != botbody::kEntityNumNone;
}

// IW5 0x42dc10 initiation gate
inline bool can_initiate_offhand(const OffhandPlayerState& ps, const OffhandWeaponDef& def) noexcept {
    if ((ps.pm_flags & kPmFlagSprint) != 0u) return false;
    if ((ps.ps_f8_flags & kPsF8BlockMask) != 0u) return false;
    if ((ps.ps_374_flags & kPs374BlockMask) != 0u) return false;
    if (ps.weapon_state == kWeapStateBlocked29 || ps.weapon_state == kWeapStateBlocked30) return false;
    if (def.requires_on_ground != 0u && !ps.on_ground) return false;
    // Block re-initiation while already in offhand states 16..20 (or State 21 weapon raise lockout!)
    if (ps.weapon_state >= kWeapStateOffhandInit && ps.weapon_state <= kWeapStateOffhandEnd) return false;
    return true;
}

// ---- 2. IW5 Launch Velocity (0x4f7a70 -> 0x530d40 -> 0x530090, 0x437400) ----
// Casts int32_t WeaponDef+0x4fc/+0x500/+0x504 to float; adds speedForward along XY aim;
// adds ONLY along-aim component of player velocity: v_final = v0 + n * dot(vel, n).
inline Vec3f compute_iw5_launch_velocity(float pitch_deg, float yaw_deg,
                                         const Vec3f& player_vel,
                                         const OffhandWeaponDef& def) noexcept {
    const float spd     = static_cast<float>(def.projectile_speed_i);
    const float spd_up  = static_cast<float>(def.projectile_speed_up_i);
    const float spd_fwd = static_cast<float>(def.projectile_speed_fwd_i);

    const Vec3f fwd = detail::forward_from_angles(pitch_deg, yaw_deg);
    const float yr  = yaw_deg * fastmove::kDeg2Rad;
    const Vec3f xy_fwd{std::cosf(yr), std::sinf(yr), 0.0f};

    const Vec3f v0{
        fwd.x * spd + xy_fwd.x * spd_fwd,
        fwd.y * spd + xy_fwd.y * spd_fwd,
        fwd.z * spd + spd_up,
    };
    const float v0_len = detail::len3(v0);
    if (v0_len <= 1e-3f) return v0;
    const float inv = 1.0f / v0_len;
    const Vec3f n{v0.x * inv, v0.y * inv, v0.z * inv};
    const float v_along = detail::dot3(player_vel, n);
    return Vec3f{
        v0.x + n.x * v_along,
        v0.y + n.y * v_along,
        v0.z + n.z * v_along,
    };
}

// Exact IW5 wall bounce velocity reflection (0x50e970): R_n = 0.30, R_t = 0.60
inline Vec3f reflect_iw5_wall_velocity(const Vec3f& v_in, const Vec3f& wall_normal) noexcept {
    const float vn = detail::dot3(v_in, wall_normal);
    const Vec3f v_norm = detail::scale3(wall_normal, vn);
    const Vec3f v_tang = detail::sub3(v_in, v_norm);
    return Vec3f{
        v_tang.x * kWallRestitutionT - v_norm.x * kWallRestitutionN,
        v_tang.y * kWallRestitutionT - v_norm.y * kWallRestitutionN,
        v_tang.z * kWallRestitutionT - v_norm.z * kWallRestitutionN,
    };
}

// Exact ballistic elevation solver for IW5 launch velocity (handles int32 spd/spd_up/spd_fwd + player_vel).
// Solves via unimodal peak search + 12-step bisection (< 0.04 deg / < 0.3 u landing accuracy, 0 singularities).
inline bool solve_ballistic_aim(const Vec3f& eye, const Vec3f& target,
                                const Vec3f& player_vel, const OffhandWeaponDef& def,
                                bool high_arc,
                                float& out_pitch_deg, float& out_yaw_deg,
                                Vec3f& out_launch_vel, float& out_t_flight) noexcept {
    const float dx = target.x - eye.x;
    const float dy = target.y - eye.y;
    const float dz = target.z - eye.z;
    const float R  = std::sqrtf(dx * dx + dy * dy);
    if (R < 1.0f) return false;

    const float yaw_deg = detail::yaw_deg_of(dx, dy);
    const float ux = dx / R;
    const float uy = dy / R;

    auto eval_z_err = [&](float elev_deg, Vec3f& v_out, float& t_out) -> float {
        const float pitch_deg = detail::clamp_pitch_deg(-elev_deg);
        v_out = compute_iw5_launch_velocity(pitch_deg, yaw_deg, player_vel, def);
        const float v_horiz = v_out.x * ux + v_out.y * uy;
        if (v_horiz <= 25.0f) {
            t_out = 99.0f;
            return -1e6f;
        }
        t_out = R / v_horiz;
        return v_out.z * t_out - 0.5f * kGravityU * t_out * t_out - dz;
    };

    // Coarse scan across elevation [-65 deg, +82 deg] to locate peak & bracket low/high root cleanly
    constexpr int kSteps = 24;
    constexpr float kElevMin = -65.0f;
    constexpr float kElevMax = 82.0f;
    const float d_elev = (kElevMax - kElevMin) / static_cast<float>(kSteps);

    float best_elev = 40.0f;
    float best_err = -1e9f;
    Vec3f tmp_v{};
    float tmp_t = 0.0f;
    for (int i = 0; i <= kSteps; ++i) {
        const float e = kElevMin + static_cast<float>(i) * d_elev;
        const float err = eval_z_err(e, tmp_v, tmp_t);
        if (err > best_err) {
            best_err = err;
            best_elev = e;
        }
    }
    if (best_err < 0.0f) return false;  // Out of ballistic range!

    // Bracket root on ascending side (low arc) or descending side (high arc)
    float lo = 0.0f;
    float hi = 0.0f;
    if (!high_arc) {
        lo = kElevMin;
        hi = best_elev;
        if (eval_z_err(lo, tmp_v, tmp_t) > 0.0f) {
            // Even at -65 deg still overshoots target -> clamp near straight-down aim if close
            const float direct_p = detail::clamp_pitch_deg(-std::atan2f(dz, R) * fastmove::kRad2Deg);
            out_pitch_deg = direct_p;
            out_yaw_deg = yaw_deg;
            out_launch_vel = compute_iw5_launch_velocity(direct_p, yaw_deg, player_vel, def);
            const float vh = out_launch_vel.x * ux + out_launch_vel.y * uy;
            if (vh <= 25.0f) return false;
            out_t_flight = R / vh;
            return true;
        }
        for (int it = 0; it < 12; ++it) {
            const float mid = 0.5f * (lo + hi);
            if (eval_z_err(mid, tmp_v, tmp_t) < 0.0f) lo = mid;
            else hi = mid;
        }
    } else {
        lo = best_elev;
        hi = kElevMax;
        if (eval_z_err(hi, tmp_v, tmp_t) > 0.0f) return false;  // Cannot steepen enough for high lob
        for (int it = 0; it < 12; ++it) {
            const float mid = 0.5f * (lo + hi);
            if (eval_z_err(mid, tmp_v, tmp_t) > 0.0f) lo = mid;
            else hi = mid;
        }
    }

    const float solved_elev = 0.5f * (lo + hi);
    const float final_err = eval_z_err(solved_elev, out_launch_vel, out_t_flight);
    if (std::fabsf(final_err) > 12.0f || out_t_flight <= 0.02f) return false;

    out_pitch_deg = detail::clamp_pitch_deg(-solved_elev);
    out_yaw_deg = yaw_deg;
    return true;
}

// ---- 3. Core (FF=0) Thrower-Only vs Hardcore (FF!=0) Team-Wide Doorway Hold ----
inline bool should_hold_for_pending_hazard(int32_t bot_ent, const Vec3f& bot_pos,
                                           const PendingOffhandHazard& haz,
                                           int32_t now_ms, bool friendly_fire_on) noexcept {
    if (now_ms >= haz.expires_ms) return false;
    const bool is_thrower = (bot_ent == haz.thrower_ent);
#ifndef OFFHAND_MUTANT_CORE_STALLS_TEAMMATES
    if (!friendly_fire_on && !is_thrower) {
        // Core (friendlyfire == 0): teammates take 0 damage/blind from friendly ordnance -> NEVER stall!
        return false;
    }
#else
    (void)is_thrower;
    (void)friendly_fire_on;
#endif
    const float d = detail::dist3(bot_pos, haz.det_pos);
    return d < (haz.blast_radius_u + kDoorwayHoldPadU);
}

// ---- 4. 3 ms Bottickfix Executor Step (Rising Edge, Cook Hold, weaponDelay==0 Release, State-21 Lockout) ----
constexpr float kOffhandAlignGateDeg = 25.0f;  // Pre-initiation yaw/pitch gate before pulling pin (zero fuse risk)

inline void step_offhand_3ms(const OffhandCmd& cmd, OffhandExecState& st,
                             const OffhandPlayerState& ps,
                             uint32_t incoming_buttons,
                             uint32_t& out_buttons,
                             bool& out_view_lock,
                             float& out_pitch,
                             float& out_yaw,
                             bool has_cur_view = false,
                             float cur_pitch = 0.0f,
                             float cur_yaw = 0.0f) noexcept {
    out_buttons = incoming_buttons;
    out_view_lock = false;
    out_pitch = cmd.aim_pitch;
    out_yaw = cmd.aim_yaw;

    // 1) State-21 double-throw lockout persists even after cmd.active drops to 0 until weapon_state leaves 21!
    if (st.suppress_state21 != 0u) {
        if (ps.weapon_state == kWeapStateOffhandEnd) {
#ifndef OFFHAND_MUTANT_ALLOW_STATE21_DOUBLE_THROW
            out_buttons &= ~kOffhandSlotMask;  // Force 0x4000|0x8000 LOW in State 21 (0x42dc10)!
#endif
            st.prev_emitted_slot = 0u;
            ++st.state21_blocks;
            st.phase = OH_PHASE_RAISE_LOCKOUT;
            if (cmd.active == 0u) return;
        } else if (ps.weapon_state != kWeapStateOffhandFire) {
            st.suppress_state21 = 0u;
            if (cmd.active == 0u) {
                st.phase = OH_PHASE_IDLE;
                st.prev_emitted_slot = 0u;
                return;
            }
        }
    }

    // 2) GSC pass-through guarantee when offhand_cmd.active == 0 (Claymores/Betties/C4/Trophy/TI/Radar/Bombs!)
    if (cmd.active == 0u) {
#ifdef OFFHAND_MUTANT_STOMP_GSC_MINES
        // Negative mutant: illegally clears GSC offhand/use buttons when native offhand is inactive!
        out_buttons &= ~(kOffhandSlotMask | kOffhandBtnUse);
#endif
        st.phase = OH_PHASE_IDLE;
        st.prev_emitted_slot = 0u;
        return;
    }

    // Adopt new cmd_seq cleanly
    if (cmd.cmd_seq != st.applied_cmd_seq) {
        st.applied_cmd_seq = cmd.cmd_seq;
        st.view_released = 0u;
        st.edge_wait_pieces = (st.prev_emitted_slot != 0u) ? 1u : 0u;
        st.phase = ((ps.pm_flags & kPmFlagSprint) != 0u) ? OH_PHASE_WAIT_NO_SPRINT : OH_PHASE_PULSE_EDGE;
    }

    const uint32_t slot_btn = cmd.slot_btn_bit & kOffhandSlotMask;
    uint32_t emit_bits = 0u;

    // 3) State 21 lockout if engine already entered raise (NEVER re-initiate!)
    if (ps.weapon_state == kWeapStateOffhandEnd) {
        st.suppress_state21 = 1u;
        st.view_released = 1u;
        st.phase = OH_PHASE_RAISE_LOCKOUT;
#ifndef OFFHAND_MUTANT_ALLOW_STATE21_DOUBLE_THROW
        out_buttons = (incoming_buttons & ~kOffhandOwnedMask);
#else
        out_buttons = (incoming_buttons & ~kOffhandOwnedMask) | slot_btn;
#endif
        st.prev_emitted_slot = 0u;
        ++st.state21_blocks;
        out_view_lock = false;
        return;
    }

    // 4) State 19 throw windup: release Tier-2 view lock at EXACT weaponDelay == 0 (EV_FIRE_OFFHAND 0x31!)
    if (ps.weapon_state == kWeapStateOffhandFire) {
        st.phase = OH_PHASE_THROW_WINDUP;
        st.suppress_state21 = 1u;  // Arm State-21 lockout BEFORE weaponTime hits 0!
        emit_bits = 0u;
        if (ps.weapon_delay_ms <= 0) {
#ifdef OFFHAND_MUTANT_LATE_VIEW_RELEASE
            // Negative mutant: holds skyward view lock past EV_FIRE_OFFHAND until State 21!
            out_view_lock = true;
#else
            if (st.view_released == 0u) {
                st.view_released = 1u;
                ++st.throws_released;
            }
            out_view_lock = false;
#endif
        } else {
            out_view_lock = true;
        }
        out_buttons = (incoming_buttons & ~kOffhandOwnedMask) | emit_bits;
        st.prev_emitted_slot = 0u;
        return;
    }

    // 5) State 18 hold / cook (0x42da90 requires BOTH oldcmd & 0xc000 AND cmd & 0xc000 every 3 ms substep!)
    if (ps.weapon_state == kWeapStateOffhandHold) {
        out_view_lock = true;
        const bool allow_non_cook_cancel =
            (kOffhandBtnCancel != 0u) && (cmd.cancel_requested != 0u) && (cmd.non_cook_cancel != 0u);
        if (allow_non_cook_cancel) {
            // IW5 0x42da90: cancel (FUN_0042b2d0 -> State 21) ONLY runs inside ((oldcmd & 0xc000) && (cmd & 0xc000))!
            // MUST emit BOTH slot_btn AND kOffhandBtnCancel and arm State-21 double-throw lockout immediately!
            st.phase = OH_PHASE_CANCELING;
            st.suppress_state21 = 1u;
            st.view_released = 1u;  // Prevent step 7 re-initiation if State 21 -> State 0 occurs before 50 ms clears cmd.active!
#ifdef OFFHAND_MUTANT_CANCEL_DROPS_SLOT_BIT
            // Negative mutant: drops slot_btn on cancel so 0x42da90 throws instead of cancelling!
            emit_bits = kOffhandBtnCancel;
#else
            emit_bits = slot_btn | kOffhandBtnCancel;
#endif
            out_view_lock = false;
        } else if (cmd.cook_off_hold != 0u) {
            st.phase = OH_PHASE_COOK_HOLD;
#ifdef OFFHAND_MUTANT_NO_COOK_DUMP
            // Negative mutant: ignores 550 ms emergency dump guard & interrupt release -> EV_GRENADE_SUICIDE!
            const bool release_now = (ps.grenade_time_left_ms <= cmd.release_fuse_ms) && (cmd.cancel_requested == 0u);
#else
            const int32_t safe_release_ms =
                (cmd.release_fuse_ms > kFragEmergencyDumpMs) ? cmd.release_fuse_ms : kFragEmergencyDumpMs;
            const bool emergency_fuse = (ps.grenade_time_left_ms <= kFragEmergencyDumpMs);
            // Rev 2 Fix 4 (State-18 alignment wait): when an emergency dump is requested with plenty of
            // fuse (> 850 ms) and live view is still > 20 deg off the safe dump angle, hold slot_btn HIGH
            // while slew_offhand_view_3ms finishes turning away from the wall. Unconditionally releases
            // once within 20 deg OR <= 850 ms (hard safety floor remains kFragEmergencyDumpMs = 550 ms).
            bool dump_wait_align = false;
            if (cmd.cancel_requested != 0u && has_cur_view &&
                ps.grenade_time_left_ms > (kFragEmergencyDumpMs + 300) &&
                std::isfinite(cur_pitch) && std::isfinite(cur_yaw) &&
                std::isfinite(cmd.aim_pitch) && std::isfinite(cmd.aim_yaw)) {
                const float dp = std::fabsf(fastmove::clampf(cmd.aim_pitch, -85.0f, 85.0f) -
                                            fastmove::clampf(cur_pitch, -85.0f, 85.0f));
                const float dy = std::fabsf(fastmove::angle_clamp_180(
                    fastmove::angle_clamp_180(cmd.aim_yaw) - fastmove::angle_clamp_180(cur_yaw)));
                dump_wait_align = (dp > 20.0f) || (dy > 20.0f);
            }
            const bool dump_release = (cmd.cancel_requested != 0u) && !dump_wait_align;
            const bool normal_cook_done = (cmd.cancel_requested == 0u) && (ps.grenade_time_left_ms <= safe_release_ms);
            const bool release_now = emergency_fuse || dump_release || normal_cook_done;
            //  Latch emergency_dumps strictly ONCE on the HIGH->LOW release edge!
            if (release_now && (emergency_fuse || dump_release) && st.prev_emitted_slot != 0u) {
                ++st.emergency_dumps;
            }
#endif
            emit_bits = release_now ? 0u : slot_btn;
        } else {
            // Non-cookable (Semtex/Flash/Concussion/Smoke/EMP): drop button LOW immediately -> State 19!
            st.phase = OH_PHASE_THROW_WINDUP;
            emit_bits = 0u;
        }
        out_buttons = (incoming_buttons & ~kOffhandOwnedMask) | emit_bits;
        st.prev_emitted_slot = emit_bits & kOffhandSlotMask;
        return;
    }

    // 6) State 16/17 putaway & pin pull
    if (ps.weapon_state == kWeapStateOffhandInit || ps.weapon_state == kWeapStateOffhandPrep) {
        st.phase = OH_PHASE_PIN_PULL;
        out_view_lock = true;
        const bool allow_non_cook_cancel =
            (kOffhandBtnCancel != 0u) && (cmd.cancel_requested != 0u) && (cmd.non_cook_cancel != 0u);
        if (allow_non_cook_cancel) {
            // Hold slot_btn | 0x200000 into State 18 so 0x42da90 sees oldcmd & 0xc000 AND cmd & 0x200000!
            st.phase = OH_PHASE_CANCELING;
            st.suppress_state21 = 1u;
            st.view_released = 1u;  // Prevent step 7 re-initiation if State 21 -> State 0 occurs before 50 ms clears cmd.active!
#ifdef OFFHAND_MUTANT_CANCEL_DROPS_SLOT_BIT
            emit_bits = kOffhandBtnCancel;
#else
            emit_bits = slot_btn | kOffhandBtnCancel;
#endif
            out_view_lock = false;
        } else {
            // Hold slot_btn HIGH into State 18 for both cookable & cancelable offhands so 0x42da90 sees oldcmd & 0xc000!
            // Normal non-cook throws drop slot_btn LOW on tick 1 of State 18 (0 ms extra delay).
            // When kOffhandBtnCancel == 0 (T4), never hold slot_btn for non-cookable offhands.
            const bool hold_into_s18 =
                (cmd.cook_off_hold != 0u) || ((kOffhandBtnCancel != 0u) && (cmd.non_cook_cancel != 0u));
            emit_bits = hold_into_s18 ? slot_btn : 0u;
        }
        out_buttons = (incoming_buttons & ~kOffhandOwnedMask) | emit_bits;
        st.prev_emitted_slot = emit_bits & kOffhandSlotMask;
        return;
    }

    // 7) Pre-initiation: wait for sprint to clear, then emit 1 clean rising edge (0 -> 1)
    if (st.view_released != 0u) {
        // Throw already completed and returned to ready state; stay quiet until next cmd_seq!
        st.phase = OH_PHASE_DONE;
        out_buttons = (incoming_buttons & ~kOffhandOwnedMask);
        st.prev_emitted_slot = 0u;
        out_view_lock = false;
        return;
    }
#ifndef OFFHAND_MUTANT_NO_PREINIT_CANCEL
    if (cmd.cancel_requested != 0u) {
        // Cancelled BEFORE pulling the pin (State 0 pre-turn / sprint wait): abort immediately
        // and return primary gun control with zero pin pull or wasted grenade!
        st.view_released = 1u;
        st.phase = OH_PHASE_DONE;
        out_buttons = (incoming_buttons & ~kOffhandOwnedMask);
        st.prev_emitted_slot = 0u;
        out_view_lock = false;
        return;
    }
#endif

    bool need_align = false;
#ifndef OFFHAND_MUTANT_THROWS_BEFORE_ALIGNED
    if (has_cur_view && cmd.is_throwback == 0u &&
        std::isfinite(cur_pitch) && std::isfinite(cur_yaw) &&
        std::isfinite(cmd.aim_pitch) && std::isfinite(cmd.aim_yaw)) {
        const float dp = std::fabsf(fastmove::clampf(cmd.aim_pitch, -85.0f, 85.0f) -
                                    fastmove::clampf(cur_pitch, -85.0f, 85.0f));
        const float dy = std::fabsf(fastmove::angle_clamp_180(
            fastmove::angle_clamp_180(cmd.aim_yaw) - fastmove::angle_clamp_180(cur_yaw)));
        need_align = (dp > kOffhandAlignGateDeg) || (dy > kOffhandAlignGateDeg);
    }
#else
    (void)has_cur_view;
    (void)cur_pitch;
    (void)cur_yaw;
#endif

    if ((ps.pm_flags & kPmFlagSprint) != 0u) {
        st.phase = OH_PHASE_WAIT_NO_SPRINT;
        emit_bits = 0u;
        out_view_lock = true;
    } else if (need_align) {
        // Hold pin until smooth view slew brings live_view within ~25 deg of throw angle (zero fuse risk;
        // final <=25 deg finishes during putaway/pin-pull so every grenade launches dead-on its cleared arc).
        st.phase = OH_PHASE_PULSE_EDGE;
        emit_bits = 0u;
        out_view_lock = true;
    } else if (st.edge_wait_pieces != 0u && cmd.is_throwback == 0u) {
        --st.edge_wait_pieces;
        st.phase = OH_PHASE_PULSE_EDGE;
        emit_bits = 0u;
        out_view_lock = true;
    } else {
        st.phase = OH_PHASE_PULSE_EDGE;
        emit_bits = slot_btn;
        out_view_lock = true;
    }

    out_buttons = (incoming_buttons & ~kOffhandOwnedMask) | emit_bits;
    st.prev_emitted_slot = emit_bits & kOffhandSlotMask;
}

// Rate-limited 3 ms view slew during Tier-2 offhand view lock (States 16-19 putaway/pull/cook/windup).
// Eliminates single-tick 180-deg teleport while landing smoothly on throw angle before EV_FIRE_OFFHAND.
// Pure float32 (x87check-clean), fallback 300 deg/s, clamped to [150, 480] deg/s.
inline void slew_offhand_view_3ms(float cur_pitch, float cur_yaw,
                                  float target_pitch, float target_yaw,
                                  float wmax_deg_s, float dt_s,
                                  float& out_pitch, float& out_yaw) noexcept {
    const float tp = fastmove::clampf(std::isfinite(target_pitch) ? target_pitch : 0.0f, -85.0f, 85.0f);
    const float ty = fastmove::angle_clamp_180(std::isfinite(target_yaw) ? target_yaw : 0.0f);
#ifdef OFFHAND_MUTANT_TELEPORT_VIEW_LOCK
    (void)cur_pitch;
    (void)cur_yaw;
    (void)wmax_deg_s;
    (void)dt_s;
    out_pitch = tp;
    out_yaw = ty;
    return;
#else
    if (!std::isfinite(cur_pitch) || !std::isfinite(cur_yaw)) {
        out_pitch = tp;
        out_yaw = ty;
        return;
    }
    const float rate = (std::isfinite(wmax_deg_s) && wmax_deg_s > 1.0f)
                           ? fastmove::clampf(wmax_deg_s, 150.0f, 480.0f)
                           : 300.0f;
    const float eff_dt = (std::isfinite(dt_s) && dt_s > 0.0f)
                             ? fastmove::clampf(dt_s, 0.001f, 0.050f)
                             : 0.003f;
    const float max_step = rate * eff_dt;
    const float cp = fastmove::clampf(cur_pitch, -85.0f, 85.0f);
    const float cy = fastmove::angle_clamp_180(cur_yaw);
    const float dp = tp - cp;
    const float dy = fastmove::angle_clamp_180(ty - cy);
    const float dist = std::sqrtf(dp * dp + dy * dy);
    if (dist <= max_step || dist <= 1e-4f) {
        out_pitch = tp;
        out_yaw = ty;
        return;
    }
    const float frac = max_step / dist;
    out_pitch = fastmove::clampf(cp + dp * frac, -85.0f, 85.0f);
    out_yaw = fastmove::angle_clamp_180(cy + dy * frac);
#endif
}

// WS2.4: Smooth 0.25-0.35 s post-release camera recovery while weaponState == 19 || 21 (empty-hands raise).
// Caps downward whip after skyward throws unless actively taking close combat damage!
inline void slew_offhand_recovery_3ms(float cur_pitch, float cur_yaw,
                                      float target_pitch, float target_yaw,
                                      float dt_s, bool taking_close_combat_dmg,
                                      float& out_pitch, float& out_yaw) noexcept {
    if (taking_close_combat_dmg) {
        out_pitch = fastmove::clampf(std::isfinite(target_pitch) ? target_pitch : 0.0f, -85.0f, 85.0f);
        out_yaw = fastmove::angle_clamp_180(std::isfinite(target_yaw) ? target_yaw : 0.0f);
        return;
    }
    slew_offhand_view_3ms(cur_pitch, cur_yaw, target_pitch, target_yaw,
                          kOffhandRecoveryDegPerS, dt_s, out_pitch, out_yaw);
}

namespace detail {

struct ParabolicDumpResult {
    bool     safe = false;
    float    aim_pitch = 0.0f;
    float    aim_yaw = 0.0f;
    float    best_clear_dist = 0.0f;
    Vec3f    det_pos{};
    uint32_t traces_used = 0u;
};

// Shared ceiling-aware 2-chord parabolic fan search (Rev 2 Fix 1 + Catch #2 & #6):
//   - Launches with real compute_iw5_launch_velocity(cand_pitch, cand_yaw, vel, def) (honoring +120 u/s spd_up!).
//   - Starts at cand_pitch = 0.0 deg (+9.0 u apex above eye) across 5 yaw offsets {0, +45, -45, +105, -105}.
//   - Early-outs at 2 traces when 0.0 deg is completely clear with zero FF penalty.
//   - Retries at +8.0 deg (0.0 u rise above eye) when either Chord 1 or Chord 2 hits overhead / vertical lintel
//     (h.normal.z < -0.35f || h.pos.z > eye.z + 0.5f) within blast_radius_u + kSelfBlastPadU, capped <= max_traces (12).
//   - Exempts forward-rolling floor skips (normal.z >= 0.70, non-sticky, non-ground-det, clear_dist >= 120 u)
//     from the -2000 wall-rebound penalty, and subtracts 0.5 * |offset_deg| so smaller turns win ties.
inline ParabolicDumpResult solve_parabolic_dump_fan(
    const Vec3f& eye, const Vec3f& vel, const OffhandWeaponDef& def,
    float base_yaw_deg, float min_safe_clear_u,
    bool friendly_fire_on, const Vec3f* allies, uint32_t ally_count,
    const OffhandTraceCallbacks& cb, uint32_t max_traces = 12u) noexcept {
    static constexpr float kOffsetsDeg[5] = {0.0f, 45.0f, -45.0f, 105.0f, -105.0f};
    ParabolicDumpResult res{};
    float best_score = -1e9f;
    res.aim_pitch = 0.0f;
    res.aim_yaw = detail::wrap_180(base_yaw_deg);
    res.det_pos = eye;

    const float blast_r = (def.blast_radius_u > 32.0f) ? def.blast_radius_u : 256.0f;
    const float probe_dist = blast_r + 180.0f;
    const float overhead_thresh_u = blast_r + kSelfBlastPadU;

    auto eval_one = [&](float cand_pitch, float cand_yaw, float offset_deg,
                        float& out_score, float& out_clear, Vec3f& out_pos,
                        bool& out_hit, bool& out_overhead, bool& out_ff) noexcept -> bool {
        out_hit = false;
        out_overhead = false;
        out_ff = false;
        const Vec3f v_launch = compute_iw5_launch_velocity(cand_pitch, cand_yaw, vel, def);
        const float vh = std::sqrtf(v_launch.x * v_launch.x + v_launch.y * v_launch.y);
        const float t_probe = fastmove::clampf((vh > 10.0f) ? (probe_dist / vh) : 0.45f, 0.20f, 0.75f);
        const float t_mid = 0.5f * t_probe;
        const Vec3f p_mid{
            eye.x + v_launch.x * t_mid,
            eye.y + v_launch.y * t_mid,
            eye.z + v_launch.z * t_mid - 0.5f * kGravityU * t_mid * t_mid,
        };
        const Vec3f p_end{
            eye.x + v_launch.x * t_probe,
            eye.y + v_launch.y * t_probe,
            eye.z + v_launch.z * t_probe - 0.5f * kGravityU * t_probe * t_probe,
        };

        float clear_d = detail::dist3(eye, p_end);
        Vec3f est_pos = p_end;
        Vec3f hit_n{0.0f, 0.0f, 0.0f};
        bool any_hit = false;
        bool hit_over = false;

        if (cb.point_trace != nullptr) {
            if (res.traces_used >= max_traces) return false;
            ++res.traces_used;
            const PointTraceHit h1 = cb.point_trace(eye, p_mid, kFlightTraceMask, cb.user);
            if (h1.startsolid) {
                any_hit = true;
                clear_d = 0.0f;
                est_pos = eye;
                hit_over = true;
            } else if (h1.hit) {
                any_hit = true;
                est_pos = h1.pos;
                clear_d = detail::dist3(eye, h1.pos);
                hit_n = h1.normal;
                if (clear_d < overhead_thresh_u && (h1.normal.z < -0.35f || h1.pos.z > eye.z + 0.5f)) {
                    hit_over = true;
                }
            } else {
                if (res.traces_used >= max_traces) return false;
                ++res.traces_used;
                const PointTraceHit h2 = cb.point_trace(p_mid, p_end, kFlightTraceMask, cb.user);
                if (h2.startsolid) {
                    any_hit = true;
                    est_pos = p_mid;
                    clear_d = detail::dist3(eye, p_mid);
                    if (clear_d < overhead_thresh_u && p_mid.z > eye.z + 0.5f) hit_over = true;
                } else if (h2.hit) {
                    any_hit = true;
                    est_pos = h2.pos;
                    clear_d = detail::dist3(eye, h2.pos);
                    hit_n = h2.normal;
                    if (clear_d < overhead_thresh_u && (h2.normal.z < -0.35f || h2.pos.z > eye.z + 0.5f)) {
                        hit_over = true;
                    }
                }
            }
        }

        const bool floor_skip_ok = any_hit && (hit_n.z >= kGroundNormalMinZ) &&
                                   (def.stickiness == 0u) && (def.detonate_on_ground == 0u) &&
                                   (clear_d >= 120.0f);
        float score = clear_d - 0.5f * std::fabsf(offset_deg);
        if (hit_over && clear_d < 220.0f) {
            score -= 2500.0f;
        }
        if (clear_d < min_safe_clear_u && !floor_skip_ok) {
            score -= 2000.0f;
        }
        bool ff_hit = false;
        if (friendly_fire_on && allies != nullptr) {
            const uint32_t na = (ally_count < kMaxAlliesCheck) ? ally_count : kMaxAlliesCheck;
            for (uint32_t ai = 0u; ai < na; ++ai) {
                if (detail::dist3(allies[ai], est_pos) < blast_r) {
                    score -= 1500.0f;
                    ff_hit = true;
                }
            }
        }
        out_score = score;
        out_clear = clear_d;
        out_pos = est_pos;
        out_hit = any_hit;
        out_overhead = hit_over;
        out_ff = ff_hit;
        return true;
    };

    // Two-pass search (<= max_traces = 12):
    //   Pass 1: probe 0.0 deg across ALL 5 yaws first (early-out at 2 traces on clear 0.0 deg) so
    //           ordinary vertical corner walls on forward/diagonal yaws NEVER starve +/-105 deg exits!
    //   Pass 2: only if Pass 1 found no safe clear 0.0 deg direction, retry overhead/lintel-flagged
    //           yaws at +8.0 deg downward (0.0 u rise above eye) within remaining trace budget.
    bool  pass1_over[5]{};
    float pass1_yaw[5]{};
    for (int i = 0; i < 5; ++i) {
        if (cb.point_trace != nullptr && res.traces_used >= max_traces) break;
        const float cand_yaw = detail::wrap_180(base_yaw_deg + kOffsetsDeg[i]);
        pass1_yaw[i] = cand_yaw;
        float s0 = -1e9f, c0 = 0.0f;
        Vec3f p0 = eye;
        bool hit0 = false, over0 = false, ff0 = false;
        if (!eval_one(0.0f, cand_yaw, kOffsetsDeg[i], s0, c0, p0, hit0, over0, ff0)) break;
        pass1_over[i] = over0;

        if (s0 > best_score) {
            best_score = s0;
            res.aim_pitch = 0.0f;
            res.aim_yaw = cand_yaw;
            res.best_clear_dist = c0;
            res.det_pos = p0;
        }
        // Fast early-out: completely clear 0.0 deg arc with zero FF penalty (2 traces on yaw 0!)
        if (!hit0 && !ff0 && c0 >= min_safe_clear_u) {
            res.safe = true;
            return res;
        }
    }

    for (int i = 0; i < 5; ++i) {
        if (!pass1_over[i]) continue;
        if (cb.point_trace != nullptr && res.traces_used + 2u > max_traces) break;
        float s8 = -1e9f, c8 = 0.0f;
        Vec3f p8 = eye;
        bool hit8 = false, over8 = false, ff8 = false;
        if (eval_one(8.0f, pass1_yaw[i], kOffsetsDeg[i], s8, c8, p8, hit8, over8, ff8)) {
            if (s8 > best_score) {
                best_score = s8;
                res.aim_pitch = 8.0f;
                res.aim_yaw = pass1_yaw[i];
                res.best_clear_dist = c8;
                res.det_pos = p8;
            }
            if (!hit8 && !ff8 && c8 >= min_safe_clear_u) {
                res.safe = true;
                return res;
            }
        }
    }
    res.safe = (best_score > 0.0f);
    return res;
}

}  // namespace detail

// ---- 5. 50 ms Offhand Trajectory Solver, Anchor Lock & Mid-Throw Interrupt Manager ----
class OffhandSolver {
public:
    OffhandSolver() { on_map_init(); }

    void on_map_init() noexcept {
        for (uint32_t i = 0; i < kMaxSlots; ++i) {
            slots_[i] = ActiveThrowSlot{};
        }
        tick_solves_used_ = 0u;
        tick_solve_cap_ = kDefaultMaxSolvesPerTick;
        stats_ = OffhandStats{};
    }

    void on_player_spawn(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return;
        slots_[static_cast<std::size_t>(bot_ent)] = ActiveThrowSlot{};
    }

    void begin_tick(uint32_t max_solves_per_tick = kDefaultMaxSolvesPerTick) noexcept {
        tick_solves_used_ = 0u;
        tick_solve_cap_ = max_solves_per_tick;
    }

    uint32_t tick_solves_used() const noexcept { return tick_solves_used_; }
    const OffhandStats& stats() const noexcept { return stats_; }

    // Query active emergency-dumped detonation point for hazard sync (Rev 2 Fix 1, Catch #1)
    bool get_active_dump_hazard(int bot_ent, Vec3f& out_det_pos) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots)) return false;
        const auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        if (!s.locked || !s.emergency_dumped) return false;
        out_det_pos = s.det_pos;
        return true;
    }

    // Solve candidate throw with global <= 2 bot solves/tick cap and strict early-out!
    OffhandSolveOut solve_throw(int bot_ent, const OffhandSolveIn& in,
                                const OffhandTraceCallbacks& cb) noexcept;

    // Build initial OffhandCmd from an accepted OffhandSolveOut
    void start_active_throw(int bot_ent, const OffhandWeaponDef& def,
                            const OffhandSolveOut& sol, uint32_t cmd_seq,
                            OffhandCmd& out_cmd) noexcept {
        reset_offhand_cmd(out_cmd);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots) || !sol.accepted) return;

        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        s.locked = true;
        s.def = def;
        s.family = sol.family;
        s.high_arc = (sol.family == ARC_HIGH_LOB);
        s.hold_until_release = sol.hold_until_release;
        s.anchor_target = sol.anchor_target;
        s.det_pos = sol.det_pos;
        s.release_fuse_ms = sol.release_fuse_ms;
        s.emergency_dumped = false;

        out_cmd.active = 1u;
        out_cmd.cmd_seq = cmd_seq;
        out_cmd.slot_btn_bit = (def.is_secondary_slot != 0u) ? kOffhandBtnSmoke : kOffhandBtnFrag;
        out_cmd.is_throwback = (def.kind == OFFHAND_THROWBACK) ? 1u : 0u;
        out_cmd.cook_off_hold = def.cook_off_hold;
        // IW5 0x42b6f0 & 0x42da90 ignore 0x200000 cancel in States 17/18 whenever WeaponDef+0x792 (skip_state18_hold) != 0.
        out_cmd.non_cook_cancel = (def.non_cook_cancel != 0u && def.skip_state18_hold == 0u) ? 1u : 0u;
        out_cmd.cancel_requested = 0u;
        out_cmd.release_fuse_ms = sol.release_fuse_ms;
        out_cmd.aim_pitch = sol.aim_pitch;
        out_cmd.aim_yaw = sol.aim_yaw;
    }

    // 50 ms locked-anchor re-aim + combat interrupt / mid-cook Frag emergency dump!
    // Never flips arc family (e.g. low -> high mortar) mid-throw!
    void update_active_throw_50ms(int bot_ent, const Vec3f& eye, const Vec3f& vel,
                                  const OffhandPlayerState& ps,
                                  bool close_enemy_interrupt, bool friendly_fire_on,
                                  const Vec3f* allies, uint32_t ally_count,
                                  const OffhandTraceCallbacks& cb,
                                  OffhandCmd& io_cmd) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots) || io_cmd.active == 0u) return;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        if (!s.locked) return;

        // Release active flag cleanly once engine enters State 21 or finishes back to State 0 after throw
        if (ps.weapon_state == kWeapStateOffhandEnd ||
            (ps.weapon_state == kWeapStateOffhandFire && ps.weapon_delay_ms <= 0)) {
            s.locked = false;
            io_cmd.active = 0u;
            return;
        }

        if ((kOffhandBtnCancel == 0u || s.def.skip_state18_hold != 0u) && s.emergency_dumped) {
            // Once a non-cancelable post-pin emergency dump aim is selected, hold that safe dump aim through release.
            if (s.def.cook_off_hold != 0u) io_cmd.cancel_requested = 1u;
            return;
        }

        // Recompute smooth velocity-compensated aim toward LOCKED anchor (same arc family!).
        // WS2.4: When ARC_HIGH_LOB brakes (hold_until_release), keep vel={0,0,0} consistent with solve!
        float pitch = io_cmd.aim_pitch;
        float yaw = io_cmd.aim_yaw;
        Vec3f v_launch{};
        float t_flight = 0.0f;
        const Vec3f eff_vel = (s.high_arc && s.hold_until_release) ? Vec3f{0.0f, 0.0f, 0.0f} : vel;
        const bool aim_ok = solve_ballistic_aim(eye, s.anchor_target, eff_vel, s.def, s.high_arc,
                                                pitch, yaw, v_launch, t_flight);
        bool path_blocked = !aim_ok;
        if (aim_ok && cb.point_trace != nullptr) {
            // Quick 2-chord clearance check along first 45% of locked arc to catch moving blockers/doorways
            const float dt = 0.225f * t_flight;
            Vec3f p0 = eye;
            for (int ci = 0; ci < 2; ++ci) {
                const float t1 = static_cast<float>(ci + 1) * dt;
                const Vec3f p1{
                    eye.x + v_launch.x * t1,
                    eye.y + v_launch.y * t1,
                    eye.z + v_launch.z * t1 - 0.5f * kGravityU * t1 * t1,
                };
                ++stats_.traces_issued;
                const PointTraceHit h = cb.point_trace(p0, p1, kFlightTraceMask, cb.user);
                const float min_clear_u =
                    (s.def.kind == OFFHAND_SMOKE) ? 96.0f
                    : ((s.def.kind == OFFHAND_C4) ? kC4WallInFaceU : (s.def.blast_radius_u + kSelfBlastPadU));
                if (h.startsolid || h.hit_clipmissile || h.hit_friendly_body ||
                    (h.hit && detail::dist3(eye, h.pos) < min_clear_u)) {
                    path_blocked = true;
                    break;
                }
                p0 = p1;
            }
        }

        const bool interrupted = close_enemy_interrupt || path_blocked;
        if (!interrupted) {
            io_cmd.aim_pitch = pitch;
            io_cmd.aim_yaw = yaw;
            return;
        }

#ifndef OFFHAND_MUTANT_NO_PREINIT_CANCEL
        // Pre-initiation abort (weapon_state < 16, pin NOT pulled yet): safe for EVERY offhand
        // kind including Frag! Abort immediately and return primary gun control without pulling pin.
        if (ps.weapon_state < kWeapStateOffhandInit) {
            s.locked = false;
            io_cmd.cancel_requested = 1u;
            io_cmd.active = 0u;
            ++stats_.cancels_issued;
            return;
        }
#endif

        // Non-cookable offhands (WeaponDef+0x79a != 0): immediate 0x200000 cancel for primary gun-up!
        // On games without an offhand cancel button (T4: kOffhandBtnCancel == 0), post-pin throws
        // cannot be pocketed; fall through to commit-and-throw + emergency dump when blocked.
        if constexpr (kOffhandBtnCancel != 0u) {
            if (s.def.non_cook_cancel != 0u && s.def.cook_off_hold == 0u && s.def.skip_state18_hold == 0u) {
                io_cmd.cancel_requested = 1u;
                ++stats_.cancels_issued;
                return;
            }
        }

        // Anchor yaw derived from locked anchor_target (never mutated io_cmd.aim_yaw!) so multi-tick
        // ws 16-17 pre-steer inside an enclosed room never drifts or oscillates across ticks.
        const float anchor_yaw = (detail::dist2d(eye, s.anchor_target) >= 1.0f)
                                     ? detail::yaw_deg_of(s.anchor_target.x - eye.x, s.anchor_target.y - eye.y)
                                     : io_cmd.aim_yaw;

        // Rev 2 Fix 4: Cookable Frag in ws 16/17 (putaway / pin-pull):
        //   - When path_blocked: non-latching pre-steer preview toward safe parabolic dump angle so
        //     slew_offhand_view_3ms starts turning away from the wall BEFORE State 18! Does NOT latch
        //     s.emergency_dumped or cancel_requested (if blocker clears before ws 18, normal anchor resumes).
        //   - When close_enemy_interrupt && !path_blocked: keep updating locked-anchor aim (never freeze view!).
        if (s.def.cook_off_hold != 0u &&
            (ps.weapon_state == kWeapStateOffhandInit || ps.weapon_state == kWeapStateOffhandPrep)) {
#ifndef OFFHAND_MUTANT_NO_WS17_PRESTEER
            if (path_blocked) {
                float dump_pitch = 0.0f;
                float dump_yaw = anchor_yaw;
                select_emergency_dump_aim(eye, vel, s.def, anchor_yaw,
                                          friendly_fire_on, allies, ally_count, cb,
                                          dump_pitch, dump_yaw, nullptr);
                io_cmd.aim_pitch = dump_pitch;
                io_cmd.aim_yaw = dump_yaw;
            } else {
                io_cmd.aim_pitch = pitch;
                io_cmd.aim_yaw = yaw;
            }
#endif
            return;
        }

        // Cooking Frag in State 18: cannot pocket -> force release (aligned via State-18 alignment wait)!
        // If close_enemy_interrupt fired while !path_blocked, KEEP the already-verified clear original arc!
        if (s.def.cook_off_hold != 0u && ps.weapon_state == kWeapStateOffhandHold) {
            if (!s.emergency_dumped) {
#ifdef OFFHAND_MUTANT_DUMP_OVERWRITES_CLEAR_ARC
                const bool need_dump_steer = true;
#else
                const bool need_dump_steer = path_blocked;
#endif
                if (need_dump_steer) {
                    float dump_yaw = anchor_yaw;
                    float dump_pitch = 0.0f;
                    Vec3f dump_det = s.det_pos;
                    select_emergency_dump_aim(eye, vel, s.def, anchor_yaw,
                                              friendly_fire_on, allies, ally_count, cb,
                                              dump_pitch, dump_yaw, &dump_det);
                    io_cmd.aim_pitch = dump_pitch;
                    io_cmd.aim_yaw = dump_yaw;
                    s.det_pos = dump_det;
                } else {
                    io_cmd.aim_pitch = pitch;
                    io_cmd.aim_yaw = yaw;
                }
                s.emergency_dumped = true;
                ++stats_.emergency_dumps_issued;
            }
            io_cmd.cancel_requested = 1u;  // Releases once aligned <= 20 deg or <= 850 ms (hard floor 550 ms)!
        } else {
            bool cannot_pocket = (s.def.skip_state18_hold != 0u);
            if constexpr (kOffhandBtnCancel == 0u) cannot_pocket = true;
            if (cannot_pocket) {
            // Commit-and-throw guard for post-pin throws that cannot be pocketed via 0x200000 (T4 or
            // IW5 WeaponDef+0x792 != 0): NEVER unlock view early. If path_blocked mid-windup,
            // steer to a safe parabolic emergency dump angle and sync s.det_pos.
            if (!s.emergency_dumped) {
                if (path_blocked) {
                    float dump_yaw = anchor_yaw;
                    float dump_pitch = 0.0f;
                    Vec3f dump_det = s.det_pos;
                    select_emergency_dump_aim(eye, vel, s.def, anchor_yaw,
                                              friendly_fire_on, allies, ally_count, cb,
                                              dump_pitch, dump_yaw, &dump_det);
                    io_cmd.aim_pitch = dump_pitch;
                    io_cmd.aim_yaw = dump_yaw;
                    s.det_pos = dump_det;
                    s.emergency_dumped = true;
                    ++stats_.emergency_dumps_issued;
                } else {
                    io_cmd.aim_pitch = pitch;
                    io_cmd.aim_yaw = yaw;
                }
            }
            if (s.def.cook_off_hold != 0u) {
                io_cmd.cancel_requested = 1u;
            }
            }
        }
    }

    // Ceiling-aware 2-chord parabolic emergency dump fan (Rev 2 Fix 1, Catch #2):
    // Replaces hardcoded upward -15 deg straight ray (+82.5 u ceiling slam) with 0.0 / +8.0 deg
    // parabolic trajectories honoring projectileSpeedUp, returning out_det_pos for hazard sync.
    bool select_emergency_dump_aim(const Vec3f& eye, const Vec3f& vel,
                                   const OffhandWeaponDef& def,
                                   float base_yaw_deg,
                                   bool friendly_fire_on, const Vec3f* allies, uint32_t ally_count,
                                   const OffhandTraceCallbacks& cb,
                                   float& out_pitch_deg, float& out_yaw_deg,
                                   Vec3f* out_det_pos = nullptr) noexcept {
#ifdef OFFHAND_MUTANT_DUMP_UPWARD_CEILING
        (void)vel;
        static constexpr float kOffsetsDeg[5] = {0.0f, 45.0f, -45.0f, 105.0f, -105.0f};
        float best_score = -1e9f;
        float best_yaw = base_yaw_deg;
        Vec3f best_pos = eye;
        const float blast_r = (def.blast_radius_u > 32.0f) ? def.blast_radius_u : 256.0f;
        const float probe_dist = blast_r + 180.0f;
        for (int i = 0; i < 5; ++i) {
            const float cand_yaw = detail::wrap_180(base_yaw_deg + kOffsetsDeg[i]);
            const Vec3f dir = detail::forward_from_angles(-15.0f, cand_yaw);
            const Vec3f end_pt = detail::add3(eye, detail::scale3(dir, probe_dist));
            float clear_dist = probe_dist;
            Vec3f est_pos = end_pt;
            if (cb.point_trace != nullptr) {
                ++stats_.traces_issued;
                const PointTraceHit h = cb.point_trace(eye, end_pt, kFlightTraceMask, cb.user);
                if (h.startsolid) {
                    clear_dist = 0.0f;
                    est_pos = eye;
                } else if (h.hit) {
                    clear_dist = probe_dist * h.fraction;
                    est_pos = h.pos;
                }
            }
            float score = clear_dist;
            if (clear_dist < blast_r + kSelfBlastPadU) score -= 2000.0f;
            if (friendly_fire_on && allies != nullptr) {
                for (uint32_t ai = 0; ai < ally_count && ai < kMaxAlliesCheck; ++ai) {
                    if (detail::dist3(allies[ai], est_pos) < blast_r) score -= 1500.0f;
                }
            }
            if (score > best_score) {
                best_score = score;
                best_yaw = cand_yaw;
                best_pos = est_pos;
            }
        }
        out_pitch_deg = -15.0f;
        out_yaw_deg = best_yaw;
        if (out_det_pos) *out_det_pos = best_pos;
        return best_score > 0.0f;
#else
        const float blast_r = (def.blast_radius_u > 32.0f) ? def.blast_radius_u : 256.0f;
        const detail::ParabolicDumpResult pr = detail::solve_parabolic_dump_fan(
            eye, vel, def, base_yaw_deg, blast_r + kSelfBlastPadU,
            friendly_fire_on, allies, ally_count, cb, 12u);
        stats_.traces_issued += pr.traces_used;
        out_pitch_deg = pr.aim_pitch;
        out_yaw_deg = pr.aim_yaw;
        if (out_det_pos) *out_det_pos = pr.det_pos;
        return pr.safe;
#endif
    }

    // Legacy signature thin wrapper (100% backward compatible for concurrent callers & existing hosts)
    bool select_emergency_dump_aim(const Vec3f& eye, float base_yaw_deg, float blast_radius_u,
                                   bool friendly_fire_on, const Vec3f* allies, uint32_t ally_count,
                                   const OffhandTraceCallbacks& cb,
                                   float& out_pitch_deg, float& out_yaw_deg) noexcept {
        OffhandWeaponDef def = make_iw5_frag_def();
        if (blast_radius_u > 32.0f) def.blast_radius_u = blast_radius_u;
        return select_emergency_dump_aim(
            eye, Vec3f{0.0f, 0.0f, 0.0f}, def, base_yaw_deg,
            friendly_fire_on, allies, ally_count, cb,
            out_pitch_deg, out_yaw_deg, nullptr);
    }

private:
    struct ActiveThrowSlot {
        bool             locked = false;
        OffhandWeaponDef def{};
        ArcFamily        family = ARC_NONE;
        bool             high_arc = false;
        bool             hold_until_release = false;
        Vec3f            anchor_target{};
        Vec3f            det_pos{};
        int32_t          release_fuse_ms = kFragEmergencyDumpMs;
        bool             emergency_dumped = false;
    };

    OffhandSolveOut finalize_accept(int bot_ent, const OffhandSolveIn& in, OffhandSolveOut& out) noexcept {
        (void)bot_ent;
        out.accepted = true;
        out.reject = SOLVE_OK;
        out.hold_until_release = out.hold_until_release ||
                                 should_hold_offhand_threshold(in, out.family, out.aim_pitch, out.aim_yaw);
        // Compute Frag State-18 cook target: release when ps+0x34 <= (flight_t + cook_margin_s)
        if (in.def.cook_off_hold != 0u) {
            float cook_margin_s = in.skill_cook_margin_s;
            if (in.style_enabled) {
                const botskill::OffhandSkillParams sk =
                    botskill::offhand_skill_params(50.0f, in.aim_0_100, 50.0f, in.unfair_override);
#ifdef OFFHAND_MUTANT_STYLE_IGNORES_COOK_DELTA
                cook_margin_s = sk.cook_margin_s;
#else
                cook_margin_s = fastmove::clampf(sk.cook_margin_s + in.style.frag_cook_delta_s, 0.25f, 1.00f);
#endif
            }
            const float desired_rem_s = out.flight_time_s + cook_margin_s;
            int32_t rem_ms = static_cast<int32_t>(desired_rem_s * 1000.0f + 0.5f);
            if (rem_ms < kFragEmergencyDumpMs) rem_ms = kFragEmergencyDumpMs;
            if (rem_ms > in.def.fuse_time_ms) rem_ms = in.def.fuse_time_ms;
            out.release_fuse_ms = rem_ms;
        } else {
            out.release_fuse_ms = in.def.fuse_time_ms;
        }
        ++stats_.solves_accepted;
        return out;
    }

    void record_reject_stat(SolveReject r) noexcept {
        switch (r) {
            case SOLVE_REJ_SELF_HARM:     ++stats_.solves_rej_self_harm; break;
            case SOLVE_REJ_SELF_FLASH:    ++stats_.solves_rej_self_flash; break;
            case SOLVE_REJ_FRIENDLY_FIRE: ++stats_.solves_rej_ff; break;
            case SOLVE_REJ_SLOW_GLASS:    ++stats_.solves_rej_glass; break;
            case SOLVE_REJ_CLIPMISSILE:   ++stats_.solves_rej_clipmissile; break;
            case SOLVE_REJ_FRIENDLY_BODY: ++stats_.solves_rej_friendly_body; break;
            case SOLVE_REJ_FUSE_EXCEEDED: ++stats_.solves_rej_fuse; break;
            default:                      ++stats_.solves_rej_blocked; break;
        }
    }

    static bool trace_budget_ok(uint32_t traces_used) noexcept {
#ifdef OFFHAND_MUTANT_UNBOUNDED_TRACES
        (void)traces_used;
        return true;
#else
        return traces_used < kMaxTracesPerSolve;
#endif
    }

    // Hard self-damage > 0, self-flash, and Hardcore friendly-fire veto:
    // Lifts det_pos +12 u along impact normal, traces victim -> lifted_det with world-only mask
    // (no CONTENTS_BODY), fails CLOSED on startsolid, projects self +0.35 s forward walk, and
    // enforces full blast_radius_u + kSelfBlastPadU self-LOS veto for Flash too!
    SolveReject check_detonation_safety(const OffhandSolveIn& in, const Vec3f& det_pos,
                                        const Vec3f& det_normal,
                                        const OffhandTraceCallbacks& cb,
                                        uint32_t& io_traces,
                                        bool force_hold = false) noexcept {
        (void)force_hold;
        const float nlen = detail::len3(det_normal);
        const Vec3f lift_n = (nlen > 0.25f)
                                 ? Vec3f{det_normal.x / nlen, det_normal.y / nlen, det_normal.z / nlen}
                                 : Vec3f{0.0f, 0.0f, 1.0f};
        const Vec3f lifted_det{
            det_pos.x + lift_n.x * kDetLosLiftU,
            det_pos.y + lift_n.y * kDetLosLiftU,
            det_pos.z + lift_n.z * kDetLosLiftU,
        };

        // Helper: check unobstructed world LOS between victim_pos and lifted_det (EMP ignores wall occlusion!)
        auto has_blast_los = [&](const Vec3f& victim_pos) -> bool {
            if (in.def.wall_penetrating != 0u) return true;
            if (cb.point_trace == nullptr) return true;
#ifdef OFFHAND_MUTANT_BLAST_LOS_FAIL_OPEN
            // Negative mutant M9: raw surface det_pos + kFlightTraceMask (incl. CONTENTS_BODY) + fail-open startsolid!
            ++stats_.traces_issued;
            ++io_traces;
            const PointTraceHit lh = cb.point_trace(det_pos, victim_pos, kFlightTraceMask, cb.user);
            return !lh.hit && !lh.startsolid;
#else
            if (!trace_budget_ok(io_traces)) return true;  // fail CLOSED if trace cap reached
            ++stats_.traces_issued;
            ++io_traces;
            const PointTraceHit lh = cb.point_trace(victim_pos, lifted_det, kBlastLosTraceMask, cb.user);
            if (lh.startsolid) return true;  // fail CLOSED on surface graze!
            return !lh.hit;
#endif
        };

#ifndef OFFHAND_MUTANT_ALLOW_WALL_IN_FACE
        // Rev 2 Fix 2 (Catch #3): coordinate pin-pull forward walk projection with threshold hold.
        // Threshold-held throws brake within 0.15 s (no false SOLVE_REJ_SELF_HARM on 320-443 u doorway Frags),
        // while moving open-field cookable Frags project 0.65 s of walk-in!
        const bool will_hold = force_hold || should_hold_offhand_threshold(in);
        const float pin_pull_proj_s =
            will_hold ? 0.15f : ((in.def.cook_off_hold != 0u) ? 0.65f : kSelfWalkProjS);
        const Vec3f self_proj{
            in.eye.x + in.vel.x * pin_pull_proj_s,
            in.eye.y + in.vel.y * pin_pull_proj_s,
            in.eye.z + in.vel.z * pin_pull_proj_s,
        };
        const float d_now = detail::dist3(in.eye, det_pos);
        const float d_proj = detail::dist3(self_proj, det_pos);
        const float d_self = (d_proj < d_now) ? d_proj : d_now;
        const bool moved_closer = (d_proj + 1.0f < d_now);
        if (in.def.is_flash != 0u) {
            if (d_self < (in.def.blast_radius_u + kSelfBlastPadU) &&
                (has_blast_los(in.eye) || (moved_closer && has_blast_los(self_proj)))) {
                return SOLVE_REJ_SELF_FLASH;
            }
        } else if (in.def.kind == OFFHAND_C4) {
            // Remote-detonated C4 enforces its own throw-time self-safe floor without timed-frag
            // +kSelfBlastPadU inflation:
            // - Core: >= 245 u open LOS, >= 185 u with Blast Shield or solid occlusion.
            // - Hardcore (30 HP, incl. HC FFA): >= 280 u open LOS (NO 185 u open Blast Shield drop!).
            const bool self_los = has_blast_los(in.eye) || (moved_closer && has_blast_los(self_proj));
            const bool hc_c4 = in.is_hardcore || in.friendly_fire_on;
            const float c4_min_u = !self_los
                ? kC4ProtectedSelfSafeU
                : (hc_c4 ? kC4HardcoreOpenSafeU
                         : (in.has_blast_shield ? kC4ProtectedSelfSafeU : kC4OpenSelfSafeU));
            if (d_self < c4_min_u) {
                return SOLVE_REJ_SELF_HARM;
            }
        } else if (in.def.kind != OFFHAND_SMOKE) {
            // Self-damage > 0 veto (Frag, Semtex, Concussion, EMP)
            if (d_self < (in.def.blast_radius_u + kSelfBlastPadU) &&
                (has_blast_los(in.eye) || (moved_closer && has_blast_los(self_proj)))) {
                return SOLVE_REJ_SELF_HARM;
            }
        }
#endif

        // Hardcore / Reflected Friendly Fire veto (Core FF=0 skips teammate veto!)
        if (in.friendly_fire_on && in.def.kind != OFFHAND_SMOKE) {
            const float ally_min_u = (in.def.kind == OFFHAND_C4)
                ? ((in.def.blast_radius_u > kC4HardcoreOpenSafeU) ? in.def.blast_radius_u : kC4HardcoreOpenSafeU)
                : in.def.blast_radius_u;
            const uint32_t na = (in.ally_count < kMaxAlliesCheck) ? in.ally_count : kMaxAlliesCheck;
            for (uint32_t ai = 0; ai < na; ++ai) {
                const float da = detail::dist3(in.allies[ai], det_pos);
                if (da < ally_min_u && has_blast_los(in.allies[ai])) {
                    return SOLVE_REJ_FRIENDLY_FIRE;
                }
            }
        }
        return SOLVE_OK;
    }

    // 4-chord 0x50cfb0 (mask 0x02806091) parabolic trace simulation (capped <= kMaxTracesPerSolve)
    bool simulate_eight_chords(const OffhandSolveIn& in, const Vec3f& start, const Vec3f& v_init,
                               float t_total, const Vec3f& goal_pos,
                               const OffhandTraceCallbacks& cb,
                               Vec3f& out_det_pos, Vec3f& out_det_normal, float& out_det_t,
                               uint32_t& io_traces, SolveReject& out_rej) noexcept {
#ifdef OFFHAND_MUTANT_UNBOUNDED_TRACES
        constexpr uint32_t n_chords = 8u;
#else
        constexpr uint32_t n_chords = kArcChords;
#endif
        const float dt = t_total / static_cast<float>(n_chords);
        Vec3f prev = start;
        out_det_normal = Vec3f{0.0f, 0.0f, 1.0f};
        for (uint32_t ci = 1u; ci <= n_chords; ++ci) {
            if (!trace_budget_ok(io_traces)) {
                out_rej = SOLVE_REJ_BLOCKED;
                return false;
            }
            const float t_end = static_cast<float>(ci) * dt;
            const Vec3f next{
                start.x + v_init.x * t_end,
                start.y + v_init.y * t_end,
                start.z + v_init.z * t_end - 0.5f * kGravityU * t_end * t_end,
            };
            ++stats_.traces_issued;
            ++io_traces;
            const PointTraceHit h = cb.point_trace(prev, next, kFlightTraceMask, cb.user);
            if (h.startsolid) {
                out_rej = SOLVE_REJ_START_SOLID;
                return false;
            }
            if (h.hit_friendly_body) {
                out_rej = SOLVE_REJ_FRIENDLY_BODY;
                return false;
            }
            if (h.hit_clipmissile) {
                out_rej = SOLVE_REJ_CLIPMISSILE;
                return false;
            }
            if (h.hit) {
                const float t_hit = (static_cast<float>(ci - 1u) + h.fraction) * dt;
                const Vec3f v_at_hit{v_init.x, v_init.y, v_init.z - kGravityU * t_hit};
                if (h.hit_glass) {
                    const float impact_spd = detail::len3(v_at_hit);
                    if (impact_spd < in.def.glass_shatter_vel) {
                        out_rej = SOLVE_REJ_SLOW_GLASS;
                        return false;
                    }
                    // Fast enough to shatter glass cleanly -> continue arc!
                    prev = next;
                    continue;
                }

                // Wall-in-face guard: hitting solid geometry right in front of thrower!
#ifndef OFFHAND_MUTANT_ALLOW_WALL_IN_FACE
                const float d_from_eye = detail::dist3(in.eye, h.pos);
                if (in.def.kind == OFFHAND_C4 && d_from_eye < kC4WallInFaceU) {
                    out_rej = SOLVE_REJ_SELF_HARM;
                    return false;
                }
                if (d_from_eye < 96.0f && detail::dist3(h.pos, goal_pos) > 0.65f * in.def.blast_radius_u) {
                    out_rej = SOLVE_REJ_SELF_HARM;
                    return false;
                }
#endif

                // Concussion: detonates on first ground hit (nz > 0.7), rejects vertical wall hits (0 banks!)
                if (in.def.detonate_on_ground != 0u) {
                    if (h.normal.z > kGroundNormalMinZ &&
                        detail::dist3(h.pos, goal_pos) <= 0.75f * in.def.blast_radius_u) {
                        out_det_pos = h.pos;
                        out_det_normal = h.normal;
                        out_det_t = t_hit;
                        return true;
                    }
                    out_rej = SOLVE_REJ_BLOCKED;
                    return false;
                }

                // Semtex: sticks on first impact — valid iff within lethal radius of goal
                if (in.def.stickiness != 0u) {
                    if (detail::dist3(h.pos, goal_pos) <= 0.65f * in.def.blast_radius_u) {
                        out_det_pos = h.pos;
                        out_det_normal = h.normal;
                        out_det_t = t_hit;
                        return true;
                    }
                    out_rej = SOLVE_REJ_BLOCKED;
                    return false;
                }

                // Frag / Flash / Smoke / EMP: accept late floor contact near goal, reject early wall obstruction
                if (t_hit >= 0.72f * t_total && detail::dist3(h.pos, goal_pos) <= 0.65f * in.def.blast_radius_u) {
                    out_det_pos = h.pos;
                    out_det_normal = h.normal;
                    out_det_t = t_hit;
                    return true;
                }
                out_rej = SOLVE_REJ_BLOCKED;
                return false;
            }
            prev = next;
        }
        out_det_pos = prev;
        out_det_normal = Vec3f{0.0f, 0.0f, 1.0f};
        out_det_t = t_total;
        return true;
    }

    static int reject_priority(SolveReject r) noexcept {
        switch (r) {
            case SOLVE_REJ_SELF_HARM:     return 5;
            case SOLVE_REJ_SELF_FLASH:    return 5;
            case SOLVE_REJ_FRIENDLY_FIRE: return 5;
            case SOLVE_REJ_FRIENDLY_BODY: return 4;
            case SOLVE_REJ_CLIPMISSILE:   return 4;
            case SOLVE_REJ_SLOW_GLASS:    return 4;
            case SOLVE_REJ_START_SOLID:   return 3;
            case SOLVE_REJ_FUSE_EXCEEDED: return 3;
            case SOLVE_REJ_BLOCKED:       return 2;
            case SOLVE_REJ_OUT_OF_RANGE:  return 1;
            default:                      return 0;
        }
    }

    static void update_reject(SolveReject& io_best, SolveReject cand) noexcept {
        if (reject_priority(cand) >= reject_priority(io_best)) {
            io_best = cand;
        }
    }

    bool try_arc_candidate(const OffhandSolveIn& in, const Vec3f& aim_target,
                           float offset_z, bool high_arc, ArcFamily family,
                           const OffhandTraceCallbacks& cb,
                           OffhandSolveOut& out, SolveReject& io_last_rej) noexcept {
        float pitch = 0.0f, yaw = 0.0f, t_flight = 0.0f;
        Vec3f v_launch{};
        if (!solve_ballistic_aim(in.eye, aim_target, in.vel, in.def, high_arc,
                                 pitch, yaw, v_launch, t_flight)) {
            update_reject(io_last_rej, SOLVE_REJ_OUT_OF_RANGE);
            return false;
        }

        // WS2.4: If ARC_HIGH_LOB triggers braking (hold_until_release), re-solve trajectory with vel={0,0,0}
        // and pass force_hold=true (0.15 s brake projection) into detonation safety so tick-1 never shifts apex!
        const bool lob_brakes = should_hold_high_lob_brake(in, family, pitch, yaw);
        if (lob_brakes && (in.vel.x * in.vel.x + in.vel.y * in.vel.y) > 1.0f) {
            const Vec3f zero_vel{0.0f, 0.0f, 0.0f};
            if (!solve_ballistic_aim(in.eye, aim_target, zero_vel, in.def, high_arc,
                                     pitch, yaw, v_launch, t_flight)) {
                update_reject(io_last_rej, SOLVE_REJ_OUT_OF_RANGE);
                return false;
            }
        }

        // Concussion (1.0 s) & Flash (1.5 s) strict fuse gate: total_flight_t <= fuse - 0.15 s
        const float fuse_s = static_cast<float>(in.def.fuse_time_ms) * 0.001f;
        if ((in.def.kind == OFFHAND_CONCUSSION || in.def.kind == OFFHAND_FLASH) &&
            t_flight > (fuse_s - kTacticalFuseMargin)) {
            update_reject(io_last_rej, SOLVE_REJ_FUSE_EXCEEDED);
            return false;
        }
        if (in.def.kind == OFFHAND_FRAG && t_flight > (fuse_s - 0.35f)) {
            update_reject(io_last_rej, SOLVE_REJ_FUSE_EXCEEDED);
            return false;
        }

        Vec3f det_pos{};
        Vec3f det_normal{0.0f, 0.0f, 1.0f};
        float det_t = t_flight;
        SolveReject sim_rej = SOLVE_REJ_BLOCKED;
        if (!simulate_eight_chords(in, in.eye, v_launch, t_flight, in.target, cb,
                                   det_pos, det_normal, det_t, out.traces_used, sim_rej)) {
            update_reject(io_last_rej, sim_rej);
            return false;
        }

        const SolveReject safe_rej =
            check_detonation_safety(in, det_pos, det_normal, cb, out.traces_used, lob_brakes);
        if (safe_rej != SOLVE_OK) {
            update_reject(io_last_rej, safe_rej);
            return false;
        }

        out.family = family;
        out.aim_pitch = pitch;
        out.aim_yaw = yaw;
        out.flight_time_s = det_t;
        out.vertical_offset_u = offset_z;
        out.anchor_target = aim_target;
        out.det_pos = det_pos;
        out.launch_vel = v_launch;
        out.hold_until_release = lob_brakes;
        return true;
    }

    // Non-sticky far/back-wall bank (0.30 normal / 0.60 tangential restitution)
    bool try_far_wall_bank(const OffhandSolveIn& in, const FarWallBankCandidate& bank,
                           const OffhandTraceCallbacks& cb,
                           OffhandSolveOut& out, SolveReject& io_last_rej) noexcept {
        // Leg 1: thrower eye -> far/back wall point
        float pitch = 0.0f, yaw = 0.0f, t1 = 0.0f;
        Vec3f v_launch{};
        if (!solve_ballistic_aim(in.eye, bank.wall_pos, in.vel, in.def, false,
                                 pitch, yaw, v_launch, t1)) {
            io_last_rej = SOLVE_REJ_OUT_OF_RANGE;
            return false;
        }

        // Trace Leg 1 (1 chord for tactical doorframe bank, 2 for Frag) + Leg 2 (1 chord) under <= 8 trace cap
#ifdef OFFHAND_MUTANT_UNBOUNDED_TRACES
        const int kBankLeg1Chords = 4;
        const int kBankLeg2Chords = 4;
#else
        const int kBankLeg1Chords =
            (in.def.kind == OFFHAND_CONCUSSION || in.def.kind == OFFHAND_FLASH) ? 1 : 2;
        const int kBankLeg2Chords = 1;
#endif
        const float dt1 = t1 / static_cast<float>(kBankLeg1Chords);
        Vec3f prev = in.eye;
        for (int ci = 1; ci <= kBankLeg1Chords; ++ci) {
            if (!trace_budget_ok(out.traces_used)) {
                io_last_rej = SOLVE_REJ_BLOCKED;
                return false;
            }
            const float tc = static_cast<float>(ci) * dt1;
            const Vec3f next{
                in.eye.x + v_launch.x * tc,
                in.eye.y + v_launch.y * tc,
                in.eye.z + v_launch.z * tc - 0.5f * kGravityU * tc * tc,
            };
            ++stats_.traces_issued;
            ++out.traces_used;
            const PointTraceHit h = cb.point_trace(prev, next, kFlightTraceMask, cb.user);
            if (h.startsolid || h.hit_clipmissile || h.hit_friendly_body) {
                io_last_rej = h.hit_friendly_body ? SOLVE_REJ_FRIENDLY_BODY
                             : (h.hit_clipmissile ? SOLVE_REJ_CLIPMISSILE : SOLVE_REJ_START_SOLID);
                return false;
            }
            if (h.hit && ci < kBankLeg1Chords) {
                io_last_rej = SOLVE_REJ_BLOCKED;
                return false;
            }
            prev = next;
        }

        // Exact IW5 wall reflection at bank.wall_pos (0.30 N / 0.60 T)
        const Vec3f v_impact{v_launch.x, v_launch.y, v_launch.z - kGravityU * t1};
        if (detail::dot3(v_impact, bank.wall_normal) >= -10.0f) {
            io_last_rej = SOLVE_REJ_BLOCKED;  // Must actually strike front face of far wall
            return false;
        }
        const Vec3f v_reb = reflect_iw5_wall_velocity(v_impact, bank.wall_normal);
        const Vec3f reb_start = detail::add3(bank.wall_pos, detail::scale3(bank.wall_normal, 2.0f));

        // Estimate rebound flight time toward target
        const float reb_h = std::sqrtf(v_reb.x * v_reb.x + v_reb.y * v_reb.y);
        if (reb_h < 20.0f) {
            io_last_rej = SOLVE_REJ_BLOCKED;
            return false;
        }
        const float d2_reb = detail::dist2d(reb_start, in.target);
        float t2 = d2_reb / reb_h;
        if (t2 > 1.2f) t2 = 1.2f;
        const float fuse_s = static_cast<float>(in.def.fuse_time_ms) * 0.001f;
        const float fuse_margin_s =
            (in.def.kind == OFFHAND_CONCUSSION || in.def.kind == OFFHAND_FLASH) ? kTacticalFuseMargin : 0.35f;
        if ((t1 + t2) > (fuse_s - fuse_margin_s)) {
            io_last_rej = SOLVE_REJ_FUSE_EXCEEDED;
            return false;
        }

        // Trace Leg 2 (2 chords under trace cap) and verify rebound settles inside blast radius of target
        const float dt2 = t2 / static_cast<float>(kBankLeg2Chords);
        Vec3f p_cur = reb_start;
        Vec3f det_pos = reb_start;
        Vec3f det_normal{0.0f, 0.0f, 1.0f};
        for (int ci = 1; ci <= kBankLeg2Chords; ++ci) {
            if (!trace_budget_ok(out.traces_used)) {
                io_last_rej = SOLVE_REJ_BLOCKED;
                return false;
            }
            const float tc = static_cast<float>(ci) * dt2;
            const Vec3f p_nxt{
                reb_start.x + v_reb.x * tc,
                reb_start.y + v_reb.y * tc,
                reb_start.z + v_reb.z * tc - 0.5f * kGravityU * tc * tc,
            };
            ++stats_.traces_issued;
            ++out.traces_used;
            const PointTraceHit h = cb.point_trace(p_cur, p_nxt, kFlightTraceMask, cb.user);
            if (h.startsolid || h.hit_clipmissile || h.hit_friendly_body) {
                io_last_rej = SOLVE_REJ_BLOCKED;
                return false;
            }
            if (h.hit) {
                det_pos = h.pos;
                det_normal = h.normal;
                break;
            }
            det_pos = p_nxt;
            p_cur = p_nxt;
        }

        if (detail::dist3(det_pos, in.target) > 0.75f * in.def.blast_radius_u) {
            io_last_rej = SOLVE_REJ_BLOCKED;
            return false;
        }

        const SolveReject safe_rej = check_detonation_safety(in, det_pos, det_normal, cb, out.traces_used);
        if (safe_rej != SOLVE_OK) {
            io_last_rej = safe_rej;
            return false;
        }

        out.family = ARC_FAR_WALL_BANK;
        out.aim_pitch = pitch;
        out.aim_yaw = yaw;
        out.flight_time_s = t1 + t2;
        out.vertical_offset_u = 0.0f;
        out.anchor_target = bank.wall_pos;
        out.det_pos = det_pos;
        out.launch_vel = v_launch;
        return true;
    }

    std::array<ActiveThrowSlot, kMaxSlots> slots_{};
    uint32_t     tick_solves_used_ = 0u;
    uint32_t     tick_solve_cap_ = kDefaultMaxSolvesPerTick;
    OffhandStats stats_{};
};

#if !defined(BOTNAV_USE_SPLIT_TU) || defined(BOTNAV_TU_BODY_IMPL)
#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
OffhandSolveOut OffhandSolver::solve_throw(int bot_ent, const OffhandSolveIn& in,
                            const OffhandTraceCallbacks& cb) noexcept {
    OffhandSolveOut out{};
    ++stats_.solves_requested;

    if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxSlots) ||
        in.def.kind == OFFHAND_NONE || cb.point_trace == nullptr) {
        out.reject = SOLVE_REJ_INVALID_INPUT;
        return out;
    }
    if (tick_solves_used_ >= tick_solve_cap_) {
        ++stats_.solves_rej_budget;
        out.reject = SOLVE_REJ_TICK_BUDGET;
        return out;
    }
    if (!can_initiate_offhand(in.ps, in.def)) {
        ++stats_.solves_rej_precond;
        out.reject = SOLVE_REJ_PRECOND;
        return out;
    }
    // IW5 0x42dbc0 guard: if throwback is active on +frag, do not mis-fire own primary lethal!
    if (in.def.is_secondary_slot == 0u && in.def.kind != OFFHAND_THROWBACK && is_throwback_ready(in.ps)) {
        ++stats_.solves_rej_precond;
        out.reject = SOLVE_REJ_THROWBACK_PRIO;
        return out;
    }

    ++tick_solves_used_;
    SolveReject last_rej = SOLVE_REJ_BLOCKED;

    const bool is_tactical_flash_conc =
        (in.def.kind == OFFHAND_CONCUSSION || in.def.kind == OFFHAND_FLASH);

    // Candidate 1: Direct doorway floor thread for Concussion/Flash (skipping VORONOI_CUT/VIS_CUT)
    if (is_tactical_flash_conc && in.doorway.valid) {
        const uint8_t open_cut_mask = static_cast<uint8_t>(
            botnav::btz::kExitFlagVoronoiCut | botnav::btz::kExitFlagVisCut);
        if ((in.doorway.exit_flags & open_cut_mask) == 0u && trace_budget_ok(out.traces_used)) {
            // Verify lintel clearance above .btz floor segment midpoint (+44 u head/lintel probe)
            const Vec3f lintel_pt{in.doorway.floor_center.x, in.doorway.floor_center.y,
                                  in.doorway.floor_center.z + 44.0f};
            ++stats_.traces_issued;
            ++out.traces_used;
            const PointTraceHit lhit = cb.point_trace(in.eye, lintel_pt, kFlightTraceMask, cb.user);
            if (!lhit.hit && !lhit.startsolid && !lhit.hit_clipmissile && !lhit.hit_friendly_body) {
                if (try_arc_candidate(in, in.doorway.interior_floor, 0.0f, false,
                                      ARC_DOORWAY_FLOOR, cb, out, last_rej)) {
                    return finalize_accept(bot_ent, in, out);
                }
            }
        }
    }

    // Candidate 2: Direct low arc (offset_z = 0)
    if (trace_budget_ok(out.traces_used) &&
        try_arc_candidate(in, in.target, 0.0f, false, ARC_DIRECT_LOW, cb, out, last_rej)) {
        return finalize_accept(bot_ent, in, out);
    }

    // Indoors with explicit doorframe bank candidates, try 1-ray tactical bank BEFORE burning
    // 3 traces on a +64 u cover lift so Direct (<=3) + Bank (2+1 LOS) fits comfortably inside kMaxTracesPerSolve (8)!
    uint32_t max_banks = kMaxFarWallBanks;
    if (in.style_enabled) {
        if (in.style.far_wall_bank_weight <= 0.0f) {
            max_banks = 0u;
        } else if (in.style.far_wall_bank_weight < 0.50f) {
            max_banks = 1u;
        }
    }
    bool tried_banks = false;
    auto run_wall_banks = [&]() noexcept -> bool {
        if (tried_banks || !can_use_wall_bank(in.def) || in.far_wall_count == 0u ||
            max_banks == 0u || !trace_budget_ok(out.traces_used)) {
            return false;
        }
        tried_banks = true;
        const uint32_t nb = (in.far_wall_count < max_banks) ? in.far_wall_count : max_banks;
        for (uint32_t bi = 0; bi < nb; ++bi) {
            if (!trace_budget_ok(out.traces_used)) break;
            ++stats_.wall_bank_attempts;
            ++out.wall_banks_tested;
            if (try_far_wall_bank(in, in.far_wall_banks[bi], cb, out, last_rej)) {
                return true;
            }
        }
        return false;
    };

    if (is_tactical_flash_conc && effective_sky_exposure(in) <= kSkyExposureHighArc && run_wall_banks()) {
        return finalize_accept(bot_ent, in, out);
    }

    // Candidate 3: Cover-clearing vertical lift (+64 u within <= 8 trace cap)
#ifdef OFFHAND_MUTANT_UNBOUNDED_TRACES
    const int n_offsets = is_tactical_flash_conc ? 2 : 3;
    static constexpr float kCoverOffsets[3] = {32.0f, 64.0f, 96.0f};
#else
    const int n_offsets = 1;
    static constexpr float kCoverOffsets[1] = {64.0f};
#endif
    for (int oi = 0; oi < n_offsets; ++oi) {
        if (!trace_budget_ok(out.traces_used)) break;
        const Vec3f lifted{in.target.x, in.target.y, in.target.z + kCoverOffsets[oi]};
        if (try_arc_candidate(in, lifted, kCoverOffsets[oi], false, ARC_COVER_OFFSET, cb, out, last_rej)) {
            return finalize_accept(bot_ent, in, out);
        }
    }

    // Candidate 4: High lob arc when effective_sky_exposure > 0.30 (both thrower AND target zone unroofed!)
    if (effective_sky_exposure(in) > kSkyExposureHighArc && trace_budget_ok(out.traces_used)) {
        if (try_arc_candidate(in, in.target, 0.0f, true, ARC_HIGH_LOB, cb, out, last_rej)) {
            return finalize_accept(bot_ent, in, out);
        }
    }

    // Candidate 5: At most 2 far/back-wall banks (Frag, Flash, Concussion; NEVER Semtex/Smoke)
    if (run_wall_banks()) {
        return finalize_accept(bot_ent, in, out);
    }

    // Unconditional refusal — ZERO lift=64 fallback!
    out.accepted = false;
    out.reject = last_rej;
    record_reject_stat(last_rej);
    return out;
}

#endif  // !BOTNAV_USE_SPLIT_TU || BOTNAV_TU_BODY_IMPL

// ---- 6. Grenade Evasion, Throwback & Flush-Cover Core ----
// Pure engine-free C++20 helpers for botnav_body_glue.inl (zero Windows/IW5 headers, zero heap allocs,
// float32 x87check-clean):
//   A) Live enemy Frag / Semtex ET_MISSILE evasion (wall cover + hard-ledge guards + Core FF=0 filter).
//   B) Native ps+0x3c Frag throwback decision (reach + >1.2 s fuse margin + clear aim; Semtex dodge-only!).
//   C) #1 Priority Flush-Cover trigger wired off BodyPlanner's last_seen_pos + target_no_trace_ms + recent
//      damage hit, routed through OffhandSolver self-harm veto & botflash 12 s zone / 4 s team lockouts.

constexpr uint32_t kMaxLiveMissiles          = (botnav::hal::GameTraits::kMaxClients > 18) ? 32u : 16u;
constexpr float    kHudGrenadeIndicatorU     = 250.0f;  // Honest IW5 HUD grenade indicator radius
constexpr float    kEvasionPadU              = 48.0f;   // Clearance margin beyond blast_radius_u
constexpr float    kMaxSafeDropU             = 72.0f;   // Hard-ledge max safe floor drop (u)
constexpr float    kThrowbackMaxReachU       = 160.0f;  // IW5 0x533bd0 outer throwback radius
constexpr int32_t  kThrowbackMinFuseMs       = 1200;    // > 1.2 s fuse margin for safe throwback
constexpr float    kThrowbackMinClearU       = 220.0f;  // Refuse throwback if walled-in < 220 u
constexpr int32_t  kFlushMinNoTraceMs        = 250;     // 250..1800 ms post-LOS break
constexpr int32_t  kFlushMaxNoTraceMs        = 1800;
constexpr int32_t  kFlushDamagedMaxNoTraceMs = 2200;    // Widened window when we recently damaged target
constexpr int32_t  kFlushRecentDamageMs      = 2500;
constexpr float    kFlushMaxRangeU           = 1450.0f;
constexpr int32_t  kTempo1LethalCdMs         = 12000;   // bots_nade_tempo 1 (Moderate Default)
constexpr int32_t  kTempo1TacticalCdMs       = 15000;
constexpr int32_t  kTempo2LethalCdMs         = 4500;    // bots_nade_tempo 2 (Classic Chaotic MW3)
constexpr int32_t  kTempo2TacticalCdMs       = 4000;

struct LiveMissileInfo {
    int32_t     ent_num = -1;
    int32_t     owner_ent = -1;
    OffhandKind kind = OFFHAND_NONE;   // OFFHAND_FRAG or OFFHAND_SEMTEX
    Vec3f       pos{};
    Vec3f       vel{};
    float       blast_radius_u = 256.0f;
    int32_t     fuse_left_ms = 0;      // > 0 while live
    bool        is_friendly = false;
    bool        stuck = false;         // true for stuck Semtex
};

struct EvasionCallbacks {
    // Optional navmesh walkability predicate (.bna floor / hard-ledge check).
    // When nullptr, evaluate_missile_evasion falls back to a downward world point_trace floor check.
    bool (*is_walkable)(const Vec3f& from, const Vec3f& to, void* user) = nullptr;
    void* user = nullptr;
};

struct MissileEvasionIn {
    int32_t                bot_ent = -1;
    Vec3f                  origin{};
    Vec3f                  eye{};
    float                  view_pitch = 0.0f;
    float                  view_yaw = 0.0f;
    bool                   friendly_fire_on = false;
    uint32_t               missile_count = 0u;
    const LiveMissileInfo* missiles = nullptr;
    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool                        style_enabled = false;
    botstyle::OffhandStyleSlice style{};
    float                       reflexes_0_100 = 50.0f;
    bool                        unfair_override = false;
    int32_t                     missile_age_ms = 10000;
};

struct MissileEvasionOut {
    bool        should_evade = false;
    bool        want_sprint = false;
    int32_t     threat_ent = -1;
    OffhandKind threat_kind = OFFHAND_NONE;
    Vec3f       threat_pos{};
    Vec3f       flee_pos{};
    float       flee_yaw = 0.0f;
    float       dist_to_threat_u = 0.0f;
    bool        found_wall_cover = false;
    bool        found_safe_escape = false;
};

// 6A. Live enemy Frag / Semtex ET_MISSILE evasion helper (Core FF=0 safe, wall-cover & ledge-safe).
inline MissileEvasionOut evaluate_missile_evasion(const MissileEvasionIn& in,
                                                  const OffhandTraceCallbacks& trace_cb,
                                                  const EvasionCallbacks& ev_cb = {}) noexcept {
    MissileEvasionOut out{};
    if (in.missiles == nullptr || in.missile_count == 0u) return out;

    // Difficulty v3.2 curve3 missile evasion reaction delay (Rookie ~670-850 ms -> Regular 400 ms -> Legend 180 ms -> Unfair 100 ms).
#ifndef OFFHAND_MUTANT_EVASION_IGNORES_SKILL_DELAY
    if (in.style_enabled) {
        const botskill::OffhandSkillParams sk =
            botskill::offhand_skill_params(in.reflexes_0_100, 50.0f, 50.0f, in.unfair_override);
        if (in.missile_age_ms < sk.evasion_delay_ms) {
            return out;
        }
    }
#endif

    const Vec3f eye_fwd = detail::forward_from_angles(in.view_pitch, in.view_yaw);
    const uint32_t nm = (in.missile_count < kMaxLiveMissiles) ? in.missile_count : kMaxLiveMissiles;

    int best_idx = -1;
    int32_t best_fuse = 0x7FFFFFFF;
    float best_dist = 1e9f;

    for (uint32_t i = 0u; i < nm; ++i) {
        const LiveMissileInfo& m = in.missiles[i];
        if (m.kind != OFFHAND_FRAG && m.kind != OFFHAND_SEMTEX) continue;
        if (m.fuse_left_ms <= 0) continue;

        // Core (friendlyfire == 0): ignore friendly grenades not thrown by self (ZERO doorway panic!)
#ifndef OFFHAND_MUTANT_CORE_DODGES_FRIENDLY_MISSILE
        if (m.is_friendly && !in.friendly_fire_on && m.owner_ent != in.bot_ent) {
            continue;
        }
#endif

        const float blast_r = (m.blast_radius_u > 32.0f) ? m.blast_radius_u : 256.0f;
        const float danger_r = blast_r + kEvasionPadU;
        const float d = detail::dist3(in.origin, m.pos);
        if (d > danger_r) continue;

        // Honest perception gate: within 250 u HUD indicator OR inside forward sight cone
        bool perceived = (d <= kHudGrenadeIndicatorU);
        if (!perceived) {
            const Vec3f to_m = detail::sub3(m.pos, in.eye);
            const float tm_len = detail::len3(to_m);
            if (tm_len > 1e-3f) {
                const float cdot = detail::dot3(to_m, eye_fwd) / tm_len;
                if (cdot >= 0.35f) perceived = true;
            }
        }
        if (!perceived) continue;

        // Wall-cover check: if solid world geometry already blocks blast LOS to bot eye, stay safe!
#ifndef OFFHAND_MUTANT_EVASION_IGNORES_WALL_COVER
        if (trace_cb.point_trace != nullptr) {
            const Vec3f lifted_m{m.pos.x, m.pos.y, m.pos.z + kDetLosLiftU};
            const PointTraceHit wh = trace_cb.point_trace(in.eye, lifted_m, kBlastLosTraceMask, trace_cb.user);
            if (wh.hit && !wh.startsolid) {
                continue;
            }
        }
#endif

        if (m.fuse_left_ms < best_fuse || (m.fuse_left_ms == best_fuse && d < best_dist)) {
            best_fuse = m.fuse_left_ms;
            best_dist = d;
            best_idx = static_cast<int>(i);
        }
    }

    if (best_idx < 0) return out;

    const LiveMissileInfo& th = in.missiles[best_idx];
    const float blast_r = (th.blast_radius_u > 32.0f) ? th.blast_radius_u : 256.0f;
    const float danger_r = blast_r + kEvasionPadU;
    out.should_evade = true;
    out.want_sprint = (th.fuse_left_ms <= 2200 || best_dist < blast_r);
    out.threat_ent = th.ent_num;
    out.threat_kind = th.kind;
    out.threat_pos = th.pos;
    out.dist_to_threat_u = best_dist;

    const float dx_away = in.origin.x - th.pos.x;
    const float dy_away = in.origin.y - th.pos.y;
    const float away_yaw = (dx_away * dx_away + dy_away * dy_away > 1.0f)
                               ? detail::yaw_deg_of(dx_away, dy_away)
                               : detail::wrap_180(in.view_yaw + 180.0f);
    const float step_d = fastmove::clampf((danger_r - best_dist) + 96.0f, 160.0f, 320.0f);
    const Vec3f lifted_th{th.pos.x, th.pos.y, th.pos.z + kDetLosLiftU};
    const Vec3f waist_start{in.origin.x, in.origin.y, in.origin.z + 36.0f};

    static constexpr float kBearingsDeg[7] = {0.0f, 35.0f, -35.0f, 70.0f, -70.0f, 110.0f, -110.0f};
    float best_score = -1e9f;
    Vec3f best_pos = in.origin;
    float best_yaw = away_yaw;
    bool best_wall_cov = false;
    bool any_safe = false;

    for (int bi = 0; bi < 7; ++bi) {
        const float cand_yaw = detail::wrap_180(away_yaw + kBearingsDeg[bi]);
        const float yr = cand_yaw * fastmove::kDeg2Rad;
        const float cx = std::cosf(yr);
        const float cy = std::sinf(yr);

        float walk_d = step_d;
        if (trace_cb.point_trace != nullptr) {
            const Vec3f waist_end{waist_start.x + cx * step_d, waist_start.y + cy * step_d, waist_start.z};
            const PointTraceHit hw = trace_cb.point_trace(waist_start, waist_end, kBlastLosTraceMask, trace_cb.user);
            if (hw.startsolid) continue;
            if (hw.hit) {
                walk_d = step_d * hw.fraction - 28.0f;
            }
        }
        if (walk_d < 48.0f) continue;

        const Vec3f cand_pos{in.origin.x + cx * walk_d, in.origin.y + cy * walk_d, in.origin.z};

        // Hard-ledge guard: reject steps off cliffs / lethal drops (> 72 u drop or off-navmesh)!
#ifndef OFFHAND_MUTANT_EVASION_STEPS_OFF_LEDGE
        if (ev_cb.is_walkable != nullptr) {
            if (!ev_cb.is_walkable(in.origin, cand_pos, ev_cb.user)) continue;
        } else if (trace_cb.point_trace != nullptr) {
            const Vec3f drop_top{cand_pos.x, cand_pos.y, cand_pos.z + 36.0f};
            const Vec3f drop_bot{cand_pos.x, cand_pos.y, cand_pos.z - kMaxSafeDropU};
            const PointTraceHit fh = trace_cb.point_trace(drop_top, drop_bot, kBlastLosTraceMask, trace_cb.user);
            if (!fh.hit || fh.startsolid) continue;
        }
#else
        (void)ev_cb;
#endif

        const float d_after = detail::dist3(cand_pos, th.pos);
        bool has_wall_cov = false;
        if (trace_cb.point_trace != nullptr) {
            const Vec3f cand_eye{cand_pos.x, cand_pos.y, cand_pos.z + 48.0f};
            const PointTraceHit ch = trace_cb.point_trace(cand_eye, lifted_th, kBlastLosTraceMask, trace_cb.user);
            if (ch.hit && !ch.startsolid) has_wall_cov = true;
        }

        float score = d_after - 0.25f * std::fabsf(kBearingsDeg[bi]);
        if (d_after >= danger_r) score += 400.0f;
        const float wall_cov_bonus = (in.style_enabled && in.style.cover_first_missile_evade) ? 900.0f : 500.0f;
        if (has_wall_cov) score += wall_cov_bonus;

        if (!any_safe || score > best_score) {
            any_safe = true;
            best_score = score;
            best_pos = cand_pos;
            best_yaw = cand_yaw;
            best_wall_cov = has_wall_cov;
        }
    }

    out.flee_pos = best_pos;
    out.flee_yaw = best_yaw;
    out.found_wall_cover = best_wall_cov;
    out.found_safe_escape = any_safe;
    return out;
}

enum ThrowbackReject : uint8_t {
    TB_OK                 = 0u,
    TB_REJ_NOT_READY      = 1u,  // ps+0x3c <= 0 or ps+0x1e8 == 0x7ff
    TB_REJ_NOT_FRAG       = 2u,  // Semtex / non-Frag: dodge-only, NEVER throwback!
    TB_REJ_FRIENDLY_CORE  = 3u,  // Core FF=0 friendly Frag: ignore
    TB_REJ_FUSE_TOO_SHORT = 4u,  // ps+0x3c < 1200 ms: too hot to catch, evade instead!
    TB_REJ_OUT_OF_REACH   = 5u,  // > 160 u throwback reach
    TB_REJ_NO_SAFE_DIR    = 6u,  // Boxed in against wall (< 220 u clear), evade instead!
    TB_REJ_STYLE_OR_SKILL = 7u,  // Archetype boldness == 0 (Coward/Sniper/Camper/Bot) or curve3 reflexes gate
};

struct ThrowbackIn {
    int32_t            bot_ent = -1;
    Vec3f              origin{};
    Vec3f              eye{};
    float              view_yaw = 0.0f;
    OffhandPlayerState ps{};
    LiveMissileInfo    missile{};
    bool               has_return_target = false;
    Vec3f              return_target{};
    bool               friendly_fire_on = false;
    uint32_t           ally_count = 0u;
    Vec3f              allies[kMaxAlliesCheck]{};
    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool                        style_enabled = false;
    botstyle::OffhandStyleSlice style{};
    float                       reflexes_0_100 = 50.0f;
    bool                        unfair_override = false;
    float                       roll_0_1 = 0.0f;
};

struct ThrowbackOut {
    bool            should_throwback = false;
    ThrowbackReject reject = TB_REJ_NOT_READY;
    float           aim_pitch = -18.0f;
    float           aim_yaw = 0.0f;
    int32_t         fuse_left_ms = 0;
};

// 6B. Native ps+0x3c Frag throwback decision helper (Frag ONLY, >1.2 s fuse, <=160 u reach, clear aim).
inline ThrowbackOut evaluate_throwback(const ThrowbackIn& in,
                                       const OffhandTraceCallbacks& trace_cb) noexcept {
    ThrowbackOut out{};
    if (!is_throwback_ready(in.ps)) {
        out.reject = TB_REJ_NOT_READY;
        return out;
    }

    // Semtex sticks & CANNOT be thrown back -> dodge-only!
#ifndef OFFHAND_MUTANT_THROWBACK_SEMTEX
    if (in.missile.kind != OFFHAND_FRAG || in.missile.stuck) {
        out.reject = TB_REJ_NOT_FRAG;
        return out;
    }
#endif

    if (in.missile.is_friendly && !in.friendly_fire_on && in.missile.owner_ent != in.bot_ent) {
        out.reject = TB_REJ_FRIENDLY_CORE;
        return out;
    }

    // Require > 1.2 s fuse left so bot does not blow up in hand; hot Frags fall through to evasion!
#ifndef OFFHAND_MUTANT_THROWBACK_SHORT_FUSE
    if (in.ps.throwback_time_ms < kThrowbackMinFuseMs) {
        out.reject = TB_REJ_FUSE_TOO_SHORT;
        return out;
    }
#endif

    const float reach_d = detail::dist3(in.origin, in.missile.pos);
    if (reach_d > kThrowbackMaxReachU) {
        out.reject = TB_REJ_OUT_OF_REACH;
        return out;
    }

    // Archetype boldness & Difficulty v3.2 curve3 throwback gate (Coward/Sniper/Camper/Bot == 0 -> ALWAYS evades!).
    if (in.style_enabled) {
        float boldness = in.style.frag_throwback_boldness;
#ifdef OFFHAND_MUTANT_COWARD_THROWS_BACK
        boldness = (boldness < 0.75f) ? 0.75f : boldness;
#endif
        if (boldness <= 0.0f) {
            out.reject = TB_REJ_STYLE_OR_SKILL;
            return out;
        }
        const botskill::OffhandSkillParams sk =
            botskill::offhand_skill_params(in.reflexes_0_100, 50.0f, 50.0f, in.unfair_override);
        const float rate = fastmove::clampf(boldness * sk.throwback_rate_01, 0.0f, 1.0f);
        if (in.roll_0_1 >= rate) {
            out.reject = TB_REJ_STYLE_OR_SKILL;
            return out;
        }
    }

    // Choose safest clear return yaw (prefer return_target if clear; else 5-ray fan away from walls & allies)
    float base_yaw = in.view_yaw;
    if (in.has_return_target) {
        const float rdx = in.return_target.x - in.eye.x;
        const float rdy = in.return_target.y - in.eye.y;
        if (rdx * rdx + rdy * rdy > 16.0f) {
            base_yaw = detail::yaw_deg_of(rdx, rdy);
        }
    }

#ifdef OFFHAND_MUTANT_THROWBACK_UPWARD_CEILING
    static constexpr float kFanDeg[5] = {0.0f, 45.0f, -45.0f, 105.0f, -105.0f};
    const float probe_d = 440.0f;
    const float blast_r = (in.missile.blast_radius_u > 32.0f) ? in.missile.blast_radius_u : 256.0f;

    float best_score = -1e9f;
    float best_clear = 0.0f;
    float best_yaw = base_yaw;
    for (int i = 0; i < 5; ++i) {
        const float cyaw = detail::wrap_180(base_yaw + kFanDeg[i]);
        const Vec3f dir = detail::forward_from_angles(-18.0f, cyaw);
        const Vec3f end_pt = detail::add3(in.eye, detail::scale3(dir, probe_d));

        float clear_d = probe_d;
        Vec3f est_pos = end_pt;
        if (trace_cb.point_trace != nullptr) {
            const PointTraceHit h = trace_cb.point_trace(in.eye, end_pt, kFlightTraceMask, trace_cb.user);
            if (h.startsolid) {
                clear_d = 0.0f;
                est_pos = in.eye;
            } else if (h.hit) {
                clear_d = probe_d * h.fraction;
                est_pos = h.pos;
            }
        }

        float score = clear_d - 0.5f * std::fabsf(kFanDeg[i]);
        if (clear_d < kThrowbackMinClearU) score -= 2000.0f;
        if (in.friendly_fire_on) {
            const uint32_t na = (in.ally_count < kMaxAlliesCheck) ? in.ally_count : kMaxAlliesCheck;
            for (uint32_t ai = 0u; ai < na; ++ai) {
                if (detail::dist3(in.allies[ai], est_pos) < blast_r) {
                    score -= 1500.0f;
                }
            }
        }
        if (score > best_score) {
            best_score = score;
            best_clear = clear_d;
            best_yaw = cyaw;
        }
    }

    if (best_clear < kThrowbackMinClearU) {
        out.reject = TB_REJ_NO_SAFE_DIR;
        return out;
    }

    out.should_throwback = true;
    out.reject = TB_OK;
    out.aim_pitch = -18.0f;
    out.aim_yaw = best_yaw;
    out.fuse_left_ms = in.ps.throwback_time_ms;
    return out;
#else
    // Rev 2 Fix 1 (Catch #6): reuse ceiling-aware 2-chord parabolic solver (0.0 / +8.0 deg)
    // instead of hardcoded -18 deg straight ray (+105.3 u apex ceiling slam!).
    OffhandWeaponDef tb_def = make_iw5_frag_def();
    if (in.missile.blast_radius_u > 32.0f) tb_def.blast_radius_u = in.missile.blast_radius_u;
    const detail::ParabolicDumpResult pr = detail::solve_parabolic_dump_fan(
        in.eye, Vec3f{0.0f, 0.0f, 0.0f}, tb_def, base_yaw, kThrowbackMinClearU,
        in.friendly_fire_on, in.allies, in.ally_count, trace_cb, 12u);

    if (pr.best_clear_dist < kThrowbackMinClearU || !pr.safe) {
        out.reject = TB_REJ_NO_SAFE_DIR;
        return out;
    }

    out.should_throwback = true;
    out.reject = TB_OK;
    out.aim_pitch = pr.aim_pitch;
    out.aim_yaw = pr.aim_yaw;
    out.fuse_left_ms = in.ps.throwback_time_ms;
    return out;
#endif
}

// Helper to populate BotBodySlot::offhand_cmd directly from an accepted ThrowbackOut
inline void start_throwback_cmd(const ThrowbackOut& tb, uint32_t cmd_seq, OffhandCmd& out_cmd) noexcept {
    reset_offhand_cmd(out_cmd);
    if (!tb.should_throwback) return;
    out_cmd.active = 1u;
    out_cmd.cmd_seq = cmd_seq;
    out_cmd.slot_btn_bit = kOffhandBtnFrag;  // 0x42dbc0 level-triggered +frag
    out_cmd.is_throwback = 1u;
    out_cmd.cook_off_hold = 0u;
    out_cmd.non_cook_cancel = 0u;
    out_cmd.cancel_requested = 0u;
    out_cmd.release_fuse_ms = tb.fuse_left_ms;
    out_cmd.aim_pitch = tb.aim_pitch;
    out_cmd.aim_yaw = tb.aim_yaw;
}

enum FlushReject : uint8_t {
    FLUSH_OK              = 0u,
    FLUSH_REJ_TEMPO_OFF   = 1u,  // bots_nade_tempo == 0
    FLUSH_REJ_NO_TARGET   = 2u,  // no BodyPlanner last_seen_pos or invalid weapon def
    FLUSH_REJ_VISIBLE     = 3u,  // enemy is visible in the open (shoot, do not flush!)
    FLUSH_REJ_WINDOW      = 4u,  // target_no_trace_ms outside [250, 1800/2200] ms
    FLUSH_REJ_COOLDOWN    = 5u,  // per-bot lethal/tactical cooldown active
    FLUSH_REJ_RANGE       = 6u,  // too close (self-blast) or > 1450 u
    FLUSH_REJ_SOLVE       = 7u,  // OffhandSolver rejected (self-harm / wall-in-face / FF / blocked)
    FLUSH_REJ_FLASH_LIMIT = 8u,  // botflash 12 s zone or 4 s team lockout refused Flash/Stun
    FLUSH_REJ_SKILL_SKIP  = 9u,  // Difficulty v3.2 curve3 game_sense flush_rate_01 gate skipped
};

struct FlushCoverIn {
    int32_t            now_ms = 0;
    uint32_t           nade_tempo = 1u;              // 0=off, 1=moderate (default), 2=chaotic MW3
    bool               has_last_seen = false;        // from BodyPlanner::last_seen_hint()
    bool               target_visible = false;       // from Eyes / BodyPlanner
    Vec3f              last_seen_pos{};              // exact BodyPlanner last_seen_pos
    int32_t            target_no_trace_ms = 0;       // ms since LOS broke
    int32_t            last_damage_hit_ms = -100000; // recent hitmarker on this enemy (wounded flush boost)
    int32_t            last_lethal_throw_ms = -100000;
    int32_t            last_tactical_throw_ms = -100000;
    OffhandSolveIn     solve_in{};                   // def, ps, eye, vel, sky_exposure, ff, doorway, allies...
    // Conservative 12 s zone / 4 s team Flash/Stun lockout parameters:
    bool               flash_limit_on = true;
    bool               teambased = true;
    int32_t            team = 0;
    uint8_t            target_zone = botflash::kNoZone;
    uint8_t          (*zone_of_point)(const Vec3f& pt, void* user) = nullptr;
    void*              zone_user = nullptr;
    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool                        style_enabled = false;
    botstyle::OffhandStyleSlice style{};
    float                       game_sense_0_100 = 50.0f;
    float                       roll_0_1 = 0.0f;
};

struct FlushCoverOut {
    bool            accepted = false;
    FlushReject     reject = FLUSH_REJ_NO_TARGET;
    bool            recent_damage_boost = false;
    float           priority_score = 0.0f;          // 1.00 wounded flush, 0.70 standard flush
    uint32_t        flash_token = 0u;               // non-zero when botflash reservation acquired
    uint8_t         flash_zone = botflash::kNoZone;
    bool            flash_zone_blocked = false;
    bool            flash_team_blocked = false;
    OffhandSolveOut solve{};
};

// 6C. Flush-Cover Trigger (self-harm veto + 12 s zone / 4 s team Flash/Stun lockouts).
inline FlushCoverOut evaluate_flush_cover(int bot_ent, const FlushCoverIn& in,
                                          OffhandSolver& solver,
                                          const OffhandTraceCallbacks& cb,
                                          botflash::State* flash_limit = nullptr) noexcept {
    FlushCoverOut out{};
    if (in.nade_tempo == 0u) {
        out.reject = FLUSH_REJ_TEMPO_OFF;
        return out;
    }
    if (!in.has_last_seen || in.solve_in.def.kind == OFFHAND_NONE) {
        out.reject = FLUSH_REJ_NO_TARGET;
        return out;
    }
#ifndef OFFHAND_MUTANT_FLUSH_ON_VISIBLE_ENEMY
    if (in.target_visible) {
        out.reject = FLUSH_REJ_VISIBLE;
        return out;
    }
#endif

    const bool recent_hit = (in.last_damage_hit_ms >= 0) &&
                            (in.now_ms >= in.last_damage_hit_ms) &&
                            ((in.now_ms - in.last_damage_hit_ms) <= kFlushRecentDamageMs);
    out.recent_damage_boost = recent_hit;

    const int32_t max_no_trace = recent_hit ? kFlushDamagedMaxNoTraceMs : kFlushMaxNoTraceMs;
#ifndef OFFHAND_MUTANT_FLUSH_STALE_TARGET
    if (in.target_no_trace_ms < kFlushMinNoTraceMs || in.target_no_trace_ms > max_no_trace) {
        out.reject = FLUSH_REJ_WINDOW;
        return out;
    }
#else
    (void)max_no_trace;
#endif

    // Per-bot lethal / tactical cooldown from bots_nade_tempo (1=Moderate, 2=Chaotic), scaled by Archetype Style v2.0.
    const bool is_tactical = (in.solve_in.def.is_secondary_slot != 0u);
    int32_t cd_ms = (in.nade_tempo >= 2u)
                        ? (is_tactical ? kTempo2TacticalCdMs : kTempo2LethalCdMs)
                        : (is_tactical ? kTempo1TacticalCdMs : kTempo1LethalCdMs);
    if (in.style_enabled) {
#ifndef OFFHAND_MUTANT_FLUSH_IGNORES_STYLE_CD
        const float raw_mult = is_tactical ? in.style.tac_flush_cd_mult : in.style.lethal_flush_cd_mult;
        const float cd_mult = fastmove::clampf(raw_mult, 0.55f, 1.50f);
        cd_ms = static_cast<int32_t>(static_cast<float>(cd_ms) * cd_mult + 0.5f);
#endif
    }
    const int32_t last_ms = is_tactical ? in.last_tactical_throw_ms : in.last_lethal_throw_ms;
    if (in.now_ms >= last_ms && (in.now_ms - last_ms) < cd_ms) {
        out.reject = FLUSH_REJ_COOLDOWN;
        return out;
    }

    // Difficulty v3.2 curve3 flush rate gate (Rookie ~0.05..0.15 -> Regular 0.50 -> Legend 0.92).
    if (in.style_enabled) {
#ifndef OFFHAND_MUTANT_FLUSH_IGNORES_SKILL_RATE
        const botskill::OffhandSkillParams sk =
            botskill::offhand_skill_params(50.0f, 50.0f, in.game_sense_0_100, false);
        if (in.roll_0_1 >= sk.flush_rate_01) {
            out.reject = FLUSH_REJ_SKILL_SKIP;
            return out;
        }
#endif
    }

    const float d = detail::dist3(in.solve_in.eye, in.last_seen_pos);
    const float min_d = (!is_tactical) ? (in.solve_in.def.blast_radius_u + 32.0f) : 120.0f;
    if (d < min_d || d > kFlushMaxRangeU) {
        out.reject = FLUSH_REJ_RANGE;
        return out;
    }

    // Run OffhandSolver (self-harm veto, wall-in-face, self-flash, Hardcore FF, <=8 trace cap)
    OffhandSolveIn sin = in.solve_in;
    sin.target = in.last_seen_pos;
    if (in.style_enabled && !sin.style_enabled) {
        sin.style_enabled = true;
        sin.style = in.style;
    }
    out.solve = solver.solve_throw(bot_ent, sin, cb);
    if (!out.solve.accepted) {
        out.reject = FLUSH_REJ_SOLVE;
        return out;
    }

    // Enforce conservative 12 s per-zone / 4 s per-team Flash & Stun lockouts
    if (flash_limit != nullptr && botflash::is_limited_kind(static_cast<uint8_t>(sin.def.kind))) {
        const uint8_t burst_z = (in.zone_of_point != nullptr)
                                    ? in.zone_of_point(out.solve.det_pos, in.zone_user)
                                    : botflash::kNoZone;
        const botflash::ZonePick zp = botflash::pick_zone(burst_z, in.target_zone);
        const int tk = botflash::team_key(in.teambased, static_cast<int>(in.team), bot_ent);
#ifdef OFFHAND_MUTANT_FLUSH_BYPASSES_FLASH_LIMIT
        out.flash_zone = zp.zone;
        (void)tk;
#else
        const botflash::Decision dec =
            botflash::try_start(*flash_limit, in.flash_limit_on, bot_ent, zp.zone, tk, in.now_ms);
        out.flash_zone = zp.zone;
        out.flash_zone_blocked = dec.zone_blocked;
        out.flash_team_blocked = dec.team_blocked;
        if (!dec.allow) {
            out.reject = FLUSH_REJ_FLASH_LIMIT;
            return out;
        }
        out.flash_token = dec.token;
#endif
    }

    out.accepted = true;
    out.reject = FLUSH_OK;
    out.priority_score = recent_hit ? 1.00f : 0.70f;
    return out;
}

}  // namespace botoffhand
