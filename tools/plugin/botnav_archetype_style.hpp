#pragma once
// botnav_archetype_style.hpp -- Archetype & Weapon Expression Pure C++20 Core.
//
// Pure engine-free C++20 header:
//   - Zero Windows or IW5 engine headers; stdlib-only.
//   - Pure LF endings, zero heap allocations on hot path, float32 arithmetic.
//   - Compiles cleanly under MSVC /O2 /W4 /WX /EHsc /std:c++20 and x86 /arch:SSE2 /W4 /WX.
//
// 3-Factor Combat Expression Model:
//   [1] 6 Sharp Combat Postures + 20 Archetype table + Role Quirks + Gremlin Chaos Overlay
//   [2] Data-Driven Live KitCombatProfile (zero hardcoded gun names; handles ACR/MP7 window reach,
//       Dragunov scoped-sniper detection, secondary-slot SMG Machine Pistols, custom Slugs,
//       and script-packed brain_equip_v1 perks + EMP-checked Thermal)
//   [3] Difficulty v3.2 5-Skill Pull via curve3(skill, v0, v50, v100) (Regular=50 locked,
//       Unc calm_feet grounded filter, Actual Bot floor-exempt)
//
// Exposes 5 typed POD consumer slices for Body, FightLegs, Eyes, Brain, and Loadout:
//   - FightLegsStyleSlice   -> botnav_fight_legs.hpp + bots_fight_stance
//   - TacticalPosStyleSlice -> botnav_tactical_pos.hpp + vantages
//   - SmokeStyleSlice       -> botnav_smoke_tactics.hpp
//   - OffhandStyleSlice     -> botnav_offhand.hpp + Utility v2 Brain helpers
//   - BodyStyleSlice        -> botnav_body_planner.hpp

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace botstyle {

// =============================================================================
// 1. Canonical 20 Archetypes & 6 Sharp Combat Postures
// =============================================================================

// Exact 20-archetype IDs matching botbrain::ArchetypeId, botbuddy::ArchetypeId,
// botskill::Sheet::persons[20], and _bot_personality.gsc.
enum ArchetypeId : uint8_t {
    ARCH_RUSHER        = 0u,
    ARCH_CAMPER        = 1u,
    ARCH_SNIPER        = 2u,
    ARCH_QUICKSCOPER   = 3u,
    ARCH_DEMOLITIONIST = 4u,
    ARCH_RAMBO         = 5u,
    ARCH_SWEAT         = 6u,
    ARCH_ACTUAL_BOT    = 7u,
    ARCH_TEAMPLAYER    = 8u,
    ARCH_COWARD        = 9u,
    ARCH_LOUDMOUTH     = 10u,
    ARCH_STREAMER      = 11u,
    ARCH_GREMLIN       = 12u,
    ARCH_RIFLEMAN      = 13u,
    ARCH_LURKER        = 14u,
    ARCH_POINTMAN      = 15u,
    ARCH_HEAVY         = 16u,
    ARCH_MARKSMAN      = 17u,
    ARCH_RAT           = 18u,
    ARCH_FEMBOY        = 19u,
    ARCH_COUNT         = 20u,
};

enum CombatPosture : uint8_t {
    POSTURE_HYPER_STRAFE      = 0u,  // Wide snappy weaves, aggressive corners, CQC jump/drop-shots
    POSTURE_PLANTED_TURRET    = 1u,  // Anchored feet, crouch-plant bursts, power windows/low-cover
    POSTURE_METHODICAL_SLICER = 2u,  // Controlled steps, Sprint-Drop + doorway ADS-Pie, crisp burn discipline (+ Unc)
    POSTURE_CORNER_AMBUSH     = 3u,  // Tight interior corner anchor, CQC off-angles only, shell snap-cancel
    POSTURE_BACKPEDAL_ESCAPEE = 4u,  // Evasive backpedal angle, early 70 HP duck & deep hide, zero near-miss flinch
    POSTURE_CLUMSY_STATUE     = 5u,  // Slow pauses, predictable feet, -25 tactical leans (floor-exempt!)
    POSTURE_COUNT             = 6u,
};

enum SmokeReactionMode : uint8_t {
    SMOKE_PUSH_THROUGH  = 0u,  // Aggressive CQC push through smoke (propensity + anti-lemming veto)
    SMOKE_ROTATE_FAST   = 1u,  // Drop blocked hold on 0.6-0.9 s beat and flank around smoke
    SMOKE_HOLD_EDGE     = 2u,  // Hold smoke edge 1.6-3.0 s (+ gated Heavy LMG suppression)
    SMOKE_RETREAT_COVER = 3u,  // Step back cleanly to hard cover on 1.0-2.5 s beat
    SMOKE_MODE_COUNT    = 4u,
};

enum HitmarkerFollowUp : uint8_t {
    HM_SWING_PUSH      = 0u,  // Immediate gun-up swing on Flash/Stun hitmarker
    HM_LETHAL_FOLLOWUP = 1u,  // Cooked Frag / Semtex follow-up on hitmarker
    HM_HOLD_CAUTIOUS   = 2u,  // Hold angle cautiously without blind swing
    HM_IGNORE          = 3u,  // Actual Bot ignores hitmarker follow-up
};

enum StreakStyle : uint8_t {
    STREAK_BALANCED     = 0u,  // Standard balanced streak usage
    STREAK_HOLDOUT_TRAP = 1u,  // Tuck IMS/Sentry in holdout; Trap Crates in hot enemy lanes
    STREAK_OBJ_SUPPORT  = 2u,  // SAM/Sentry/Vest covering objectives & teammate lanes
    STREAK_FAST_TEMPO   = 3u,  // Prefer instant/fast-strike streaks; avoid 60 s bush-camping drones
};

// IW5 weapType_t / weapClass_t values (verified in botnav_weap_optics.hpp & botnav_gun_reach.hpp)
constexpr int32_t kWeapTypeBullet          = 1;
constexpr int32_t kWeapClassRifle          = 0;
constexpr int32_t kWeapClassSniper         = 1;
constexpr int32_t kWeapClassMg             = 2;
constexpr int32_t kWeapClassSmg            = 3;
constexpr int32_t kWeapClassSpread         = 4;
constexpr int32_t kWeapClassPistol         = 5;
constexpr int32_t kWeapClassItem           = 6;
constexpr int32_t kWeapClassRocketLauncher = 7;
constexpr int32_t kWeapClassThrowingKnife  = 9;
constexpr int32_t kWeapClassNonPlayer      = 10;
constexpr int32_t kWeapClassRiotShield     = 11;

// brain_equip_v1 (404) / brain_profile_v2 (403) equip_mask bit constants
// (synced bit-for-bit with botnav_brain.hpp equipment bitmasks).
// Legacy bits 0..7 unchanged:
constexpr uint32_t kEquipMaskFrag          = 1u << 0;
constexpr uint32_t kEquipMaskFlashStun     = 1u << 1;
constexpr uint32_t kEquipMaskSmoke         = 1u << 2;
constexpr uint32_t kEquipMaskMine          = 1u << 3;
constexpr uint32_t kEquipMaskC4            = 1u << 4;
constexpr uint32_t kEquipMaskTrophy        = 1u << 5;
constexpr uint32_t kEquipMaskTi            = 1u << 6;
constexpr uint32_t kEquipMaskRadar         = 1u << 7;
// Unpacked Utility v2 equipment bits 8..17:
constexpr uint32_t kEquipFragOnly          = 1u << 8;
constexpr uint32_t kEquipSemtex            = 1u << 9;
constexpr uint32_t kEquipKnife             = 1u << 10;
constexpr uint32_t kEquipFlash             = 1u << 11;
constexpr uint32_t kEquipStun              = 1u << 12;
constexpr uint32_t kEquipEmp               = 1u << 13;
constexpr uint32_t kEquipRadarOnly         = 1u << 14;
constexpr uint32_t kEquipScrambler         = 1u << 15;
constexpr uint32_t kEquipClaymore          = 1u << 16;
constexpr uint32_t kEquipBetty             = 1u << 17;
// Script-packed perks & EMP-checked optic bits 18..25 (all < 2^31 safe positive GSC ints):
constexpr uint32_t kPerkBlastShield        = 1u << 18;  // Blast Shield / Pro
constexpr uint32_t kPerkRecon              = 1u << 19;  // Recon / Pro
constexpr uint32_t kPerkStalkerPro         = 1u << 20;  // Stalker Pro
constexpr uint32_t kPerkSitRep             = 1u << 21;  // SitRep / Pro
constexpr uint32_t kPerkQuickdrawPro       = 1u << 22;  // Quickdraw Pro
constexpr uint32_t kPerkDeadSilence        = 1u << 23;  // Dead Silence
constexpr uint32_t kEquipThermalMask       = 1u << 24;  // EMP-checked active thermal optic
constexpr uint32_t kEquipSilenced          = 1u << 25;  // Active silenced weapon

// Legacy brain_equip_v1 packed arg bit constants (matching _bot_episode.gsc:833-836 & botbrain::kEquipThermal)
constexpr uint32_t kBrainPackedHoldingSec  = 1u << 21;  // off main gun
constexpr uint32_t kBrainPackedMainReady   = 1u << 22;  // main gun ready
constexpr uint32_t kBrainPackedHoldClose   = 1u << 23;  // close-range gun in hand
constexpr uint32_t kBrainPackedSkyLmg      = 1u << 24;  // sky gunner LMG ready
constexpr uint32_t kBrainPackedThermal     = 1u << 25;  // legacy packed bit 25 thermal (botbrain::kEquipThermal)

// Native C++ PlayerSnap perk masks (verified in botnav_offhand.hpp:76 & botnav_buddy.hpp:54-55)
constexpr uint32_t kPsPerkQuickdrawPro     = 0x00080000u;  // ps+0x4ec & 0x80000
constexpr uint32_t kPsPerkDeadSilence      = 0x20000000u;  // perks0 & 0x20000000
constexpr uint32_t kPsPerkAssassin         = 0x00000010u;  // perks1 & 0x10

// Weapon / combat threshold constants
constexpr float   kScopedSniperMaxFovDeg   = 25.0f;   // Dragunov / Sniper overlay_reticle && fov <= 25 deg
constexpr float   kSlugShotgunMinRangeU    = 850.0f;  // Spread weapon >= 850 u window reach -> Weapon Lab Slug Rifle
constexpr float   kMinWindowEligibleRangeU = 550.0f;  // Minimum gun_window_range for non-buckshot window use
constexpr float   kHipfireStrideMinCalHip  = 1.6f;    // Weapon Lab cal.hip >= 1.6 enables True Hipfire Stride
constexpr float   kHipfireStrideMaxDistU   = 350.0f;  // True Hipfire Stride engagement envelope
constexpr float   kHybridRedDotMaxDistU    = 550.0f;  // Flip Hybrid sight to Red Dot below 550 u
constexpr float   kHybridAcogMinDistU      = 850.0f;  // Flip Hybrid sight to ACOG above 850 u
constexpr float   kVarZoomStage1MinDistU   = 850.0f;  // VarZoom 25 deg -> 15 deg
constexpr float   kVarZoomStage2MinDistU   = 1650.0f; // VarZoom 15 deg -> 8 deg
constexpr float   kQuickscoperCloseSwapU   = 320.0f;  // Quickscoper refuses close swap <= 320 u while clip_ammo > 0
constexpr float   kCornerRatLongSwapU      = 620.0f;  // Corner Rat refuses shotgun->pistol swap > 620 u + retreats
constexpr int32_t kHeavyBoxReloadMinMs     = 4500;    // Belt-fed LMG box reload threshold
constexpr int32_t kLmgSmokeMinClipAmmo     = 25;      // Heavy LMG smoke suppression min ammo
constexpr int32_t kLmgSmokeMaxSightAgeMs   = 1200;    // Heavy LMG smoke suppression max post-sight window (<= 1.2 s)
constexpr float   kLmgShakeBarMult         = 1.35f;   // LMG sustained suppression shake_bar multiplier
constexpr float   kCookDeltaMinS           = -0.18f;  // Safe bounded frag cook delta floor
constexpr float   kCookDeltaMaxS           = 0.25f;   // Safe bounded frag cook delta ceiling

// =============================================================================
// 2. Shared Math & Difficulty v3.2 curve3 Helpers
// =============================================================================

inline float clampf(float v, float lo, float hi) noexcept {
    if (!(v >= lo)) return lo;
    if (v > hi) return hi;
    return v;
}

inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// Shared difficulty skill-curve helper:
// Piecewise linear through (0, v0) -> (50, v50) -> (100, v100), permanently locking Regular=50 at v50.
inline float curve3(float skill_0_100, float v0, float v50, float v100) noexcept {
    const float s = std::isfinite(skill_0_100) ? clampf(skill_0_100, 0.0f, 100.0f) : 50.0f;
#ifdef ARCHSTYLE_MUTANT_CURVE3_SHIFTS_REGULAR
    (void)v50;
    const float t = s / 100.0f;
    return v0 + (v100 - v0) * t;
#else
    if (s <= 50.0f) {
        const float t = s * 0.02f;  // s / 50.0f
        return v0 + (v50 - v0) * t;
    }
    const float t = (s - 50.0f) * 0.02f;
    return v50 + (v100 - v50) * t;
#endif
}

inline int32_t curve3_i32(float skill_0_100, float v0, float v50, float v100) noexcept {
    return static_cast<int32_t>(std::lround(curve3(skill_0_100, v0, v50, v100)));
}

// Difficulty v3.2 5-Skill + explicit behavioral flags input (mirrors BotSkillProfile).
struct SkillStyleInput {
    float reflexes        = 50.0f;  // 0..100
    float aim             = 50.0f;  // 0..100
    float habits          = 50.0f;  // 0..100
    float game_sense      = 50.0f;  // 0..100
    float steadiness      = 50.0f;  // 0..100
    bool  calm_feet       = false;  // Unc: grounded posture, 0 jump/drop/360/airburst C4, crisp ADS-pie
    bool  never_tilts     = false;  // Unc: Brain "locked in" + Body pressure clamp <= 0.15
    bool  whiskey_sway    = false;  // Unc: gentle first-shot sway + slightly late turn
    bool  unfair_override = false;  // Unfair: arcade off-ladder override
};

constexpr SkillStyleInput skill_preset_rookie() noexcept {
    return SkillStyleInput{20.0f, 15.0f, 12.0f, 10.0f, 20.0f, false, false, false, false};
}
constexpr SkillStyleInput skill_preset_casual() noexcept {
    return SkillStyleInput{35.0f, 32.0f, 30.0f, 25.0f, 35.0f, false, false, false, false};
}
constexpr SkillStyleInput skill_preset_regular() noexcept {
    return SkillStyleInput{50.0f, 50.0f, 50.0f, 50.0f, 50.0f, false, false, false, false};
}
constexpr SkillStyleInput skill_preset_veteran() noexcept {
    return SkillStyleInput{68.0f, 66.0f, 68.0f, 66.0f, 65.0f, false, false, false, false};
}
constexpr SkillStyleInput skill_preset_elite() noexcept {
    return SkillStyleInput{82.0f, 80.0f, 84.0f, 82.0f, 80.0f, false, false, false, false};
}
constexpr SkillStyleInput skill_preset_legend() noexcept {
    return SkillStyleInput{95.0f, 92.0f, 95.0f, 95.0f, 90.0f, false, false, false, false};
}
constexpr SkillStyleInput skill_preset_unc() noexcept {
    return SkillStyleInput{38.0f, 75.0f, 95.0f, 95.0f, 94.0f, true, true, true, false};
}
constexpr SkillStyleInput skill_preset_unfair() noexcept {
    return SkillStyleInput{100.0f, 100.0f, 95.0f, 95.0f, 98.0f, false, false, false, true};
}

// =============================================================================
// 3. Data-Driven Live Kit & Weapon Profile (Zero Hardcoded Weapon Names)
// =============================================================================

enum WeaponRole : uint8_t {
    WEAP_ROLE_UNKNOWN             = 0u,
    WEAP_ROLE_PRIMARY_SMG         = 1u,
    WEAP_ROLE_MACHINE_PISTOL      = 2u,  // IW5 secondary-slot SMG (single MP9/FMG9/G18/Skorpion)
    WEAP_ROLE_HANDGUN_AKIMBO      = 3u,  // Pistol or Akimbo
    WEAP_ROLE_FULL_AUTO_AR        = 4u,  // Full-auto Assault Rifle
    WEAP_ROLE_PRECISION_DMR_BURST = 5u,  // Semi-auto DMR or Burst Rifle (non-scoped)
    WEAP_ROLE_SHOTGUN_BUCKSHOT    = 6u,  // Spread weapon with gun_window_range < 850 u
    WEAP_ROLE_SHOTGUN_SLUG        = 7u,  // Spread weapon with gun_window_range >= 850 u (Weapon Lab Slug!)
    WEAP_ROLE_LMG                 = 8u,  // Light Machine Gun
    WEAP_ROLE_SCOPED_SNIPER       = 9u,  // weap_class==Sniper OR (overlay_reticle!=0 && raw_ads_fov_deg<=25)
    WEAP_ROLE_OFFENSIVE_LAUNCHER  = 10u, // RocketLauncher && !is_stinger (RPG/SMAW/XM25/M320)
    WEAP_ROLE_RIOT_SHIELD         = 11u, // Riot Shield
    WEAP_ROLE_COUNT               = 12u,
};

struct KitPerks {
    bool has_thermal       = false;  // EMP-checked active thermal optic (brain_equip_v1 bit 25)
    bool has_smoke         = false;  // carrying Smoke Grenade (equip_mask bit 2)
    bool has_quickdraw_pro = false;  // C++ ps+0x4ec & 0x80000 OR brain_equip_v1 bit 30
    bool has_stalker_pro   = false;  // brain_equip_v1 bit 28
    bool has_blast_shield  = false;  // brain_equip_v1 bit 26
    bool has_recon         = false;  // brain_equip_v1 bit 27
    bool has_sitrep        = false;  // brain_equip_v1 bit 29
    bool has_dead_silence  = false;  // C++ perks0 & 0x20000000
    bool has_assassin      = false;  // C++ perks1 & 0x10
    bool is_silenced       = false;  // live weapoptics::LiveOpticOut::is_silenced
};

inline KitPerks unpack_kit_perks(uint32_t brain_packed,
                                 uint32_t equip_mask,
                                 uint32_t ps_perks0,
                                 uint32_t ps_perks1,
                                 uint32_t ps_perks_4ec,
                                 bool live_is_silenced) noexcept {
    KitPerks p{};
    p.has_thermal       = ((equip_mask & kEquipThermalMask) != 0u) ||
                          ((brain_packed & kBrainPackedThermal) != 0u);
    p.has_smoke         = (equip_mask & kEquipMaskSmoke) != 0u;
    p.has_blast_shield  = (equip_mask & kPerkBlastShield) != 0u;
    p.has_recon         = (equip_mask & kPerkRecon) != 0u;
    p.has_stalker_pro   = (equip_mask & kPerkStalkerPro) != 0u;
    p.has_sitrep        = (equip_mask & kPerkSitRep) != 0u;
    p.has_quickdraw_pro = ((ps_perks_4ec & kPsPerkQuickdrawPro) != 0u) ||
                          ((equip_mask & kPerkQuickdrawPro) != 0u);
    p.has_dead_silence  = ((ps_perks0 & kPsPerkDeadSilence) != 0u) ||
                          ((equip_mask & kPerkDeadSilence) != 0u);
    p.has_assassin      = (ps_perks1 & kPsPerkAssassin) != 0u;
    p.is_silenced       = live_is_silenced || ((equip_mask & kEquipSilenced) != 0u);
    return p;
}

// Pure POD inputs assembled O(1) from weapoptics::LiveOpticOut + botnav::gunreach +
// Weapon Lab _bot_weapondata.gsc + brain_equip_v1 perks (zero weapon-name string tests!).
struct KitWeaponInput {
    int32_t  weap_type        = kWeapTypeBullet;
    int32_t  weap_class       = kWeapClassRifle;
    bool     is_secondary_slot= false;   // true when held weapon is in secondary slot (e.g. MP9/FMG9/G18)
    bool     is_akimbo        = false;   // true for Akimbo weapons
    bool     can_ads          = true;    // weapoptics::LiveOpticOut::can_ads
    bool     is_full_auto     = true;    // fire mode from WeaponDef
    bool     is_burst         = false;   // burst fire weapon (M16A4/Type 95)
    bool     is_bolt_action   = false;   // pump shotgun or bolt-action sniper
    bool     is_shell_reload  = false;   // shell-by-shell segmented reload
    bool     is_stinger       = false;   // lock-on AA launcher (Stinger/Javelin AA role, non-offensive splash)
    bool     is_proj_gl       = false;   // MW3 wclass==6 projectile GL (M320 / underbarrel GL/GP25/M203; not thrown frag/smoke)
    bool     has_hybrid_optic = false;   // Hybrid sight attachment present
    bool     has_varzoom      = false;   // Variable Zoom scope present
    uint8_t  overlay_reticle  = 0u;      // weapoptics::LiveOpticOut::ads_overlay_reticle
    float    raw_ads_fov_deg  = 50.0f;   // weapoptics::LiveOpticOut::raw_ads_fov_deg (4:3 IW5 FOV)
    float    gun_window_range_u = 1200.0f; // botnav::gunreach actual window reach in game units
    float    cal_hip          = 1.0f;    // Weapon Lab _bot_weapondata.gsc cal.hip multiplier [0.4..2.5]
    float    cal_refill       = 1.0f;    // Weapon Lab _bot_weapondata.gsc cal.refill (>1.0 segmented reload)
    int32_t  empty_reload_ms  = 2400;    // Weapon Lab _bot_weapondata.gsc empty reload time (ms)
    int32_t  clip_size        = 30;      // magazine/belt capacity
    KitPerks perks{};
};

struct KitCombatProfile {
    WeaponRole role                   = WEAP_ROLE_UNKNOWN;
    float      mobility               = 0.72f;  // [0.25..1.00] weapon handling agility
    float      gun_window_range_u     = 0.0f;   // actual data-driven window reach (0 = ineligible)
    bool       window_eligible        = false;  // driven directly by gun_window_range (NO <1100u or SMG ban!)
    bool       can_jump_peek          = true;   // false on LMG, Riot Shield, Launcher, Scoped Sniper
    bool       crouch_plant_bonus     = false;  // true on LMG, Precision DMR, Scoped Sniper, Riot Shield
    bool       hipfire_native_ready   = false;  // true on Akimbo, Buckshot, Machine Pistol, high cal.hip
    bool       hipfire_stride_capable = false;  // True Hipfire Stride (Akimbo / !can_ads / cal.hip >= 1.6)
    bool       peek_pop_tuck_capable  = false;  // Pump Shotgun or Bolt Sniper near cover
    bool       bolt_weave_capable     = false;  // Bolt-action sniper weave between shots
    bool       shell_reload_capable   = false;  // Segmented shell-by-shell top-up & snap-cancel
    bool       heavy_box_reload       = false;  // LMG / >= 4.5 s deep-cover box reload
    bool       lmg_suppression_capable= false;  // LMG && !silenced
    bool       hybrid_optic_capable   = false;  // Hybrid sight flip (Red Dot <550 u, ACOG >850 u)
    bool       varzoom_capable        = false;  // Variable Zoom 25/15/8 deg stepping
    bool       is_scoped_sniper       = false;  // true for Sniper class OR Dragunov (overlay && fov<=25)
    bool       is_cqc_smoke_push_gun  = false;  // Primary SMG, Machine Pistol, Buckshot, Akimbo, Riot Shield
    float      shake_bar_mult         = 1.0f;   // 1.35 on LMG sustained suppression
    KitPerks   perks{};
};

inline KitCombatProfile build_kit_combat_profile(const KitWeaponInput& in) noexcept {
    KitCombatProfile out{};
    out.perks = in.perks;
    const float raw_range = (std::isfinite(in.gun_window_range_u) && in.gun_window_range_u > 0.0f)
        ? in.gun_window_range_u : 0.0f;
    const float fov = (std::isfinite(in.raw_ads_fov_deg) && in.raw_ads_fov_deg > 0.0f)
        ? in.raw_ads_fov_deg : 0.0f;
    const float hip = (std::isfinite(in.cal_hip) && in.cal_hip > 0.0f) ? in.cal_hip : 1.0f;

    // 1. Exact data-driven WeaponRole classification (fixing all 3 MW3 classification bugs).
#ifdef ARCHSTYLE_MUTANT_DRAGUNOV_AS_RIFLE
    (void)fov;
    const bool scoped_by_optic = false;
#else
    const bool scoped_by_optic = (in.overlay_reticle != 0u && fov > 0.0f && fov <= kScopedSniperMaxFovDeg);
#endif

    if (in.weap_class == kWeapClassRiotShield) {
        out.role = WEAP_ROLE_RIOT_SHIELD;
    } else if (in.weap_class == kWeapClassRocketLauncher
#ifndef ARCHSTYLE_MUTANT_PROJ_GL_IGNORES_LAUNCHER
               || in.is_proj_gl
#endif
               ) {
        out.role = in.is_stinger ? WEAP_ROLE_UNKNOWN : WEAP_ROLE_OFFENSIVE_LAUNCHER;
    } else if (in.weap_class == kWeapClassSniper || scoped_by_optic) {
        out.role = WEAP_ROLE_SCOPED_SNIPER;
    } else if (in.weap_class == kWeapClassMg) {
        out.role = WEAP_ROLE_LMG;
    } else if (in.weap_class == kWeapClassSpread) {
#ifdef ARCHSTYLE_MUTANT_SLUG_AS_BUCKSHOT
        out.role = WEAP_ROLE_SHOTGUN_BUCKSHOT;
#else
        out.role = (raw_range >= kSlugShotgunMinRangeU) ? WEAP_ROLE_SHOTGUN_SLUG : WEAP_ROLE_SHOTGUN_BUCKSHOT;
#endif
    } else if (in.is_akimbo || in.weap_class == kWeapClassPistol) {
        out.role = WEAP_ROLE_HANDGUN_AKIMBO;
    } else if (in.weap_class == kWeapClassSmg) {
#ifdef ARCHSTYLE_MUTANT_MACHPISTOL_AS_PRIMARY_SMG
        out.role = WEAP_ROLE_PRIMARY_SMG;
#else
        out.role = in.is_secondary_slot ? WEAP_ROLE_MACHINE_PISTOL : WEAP_ROLE_PRIMARY_SMG;
#endif
    } else if (in.weap_class == kWeapClassRifle) {
        out.role = (in.is_full_auto && !in.is_burst) ? WEAP_ROLE_FULL_AUTO_AR : WEAP_ROLE_PRECISION_DMR_BURST;
    } else {
        out.role = WEAP_ROLE_UNKNOWN;
    }

    // 2. Per-role physical feel & mobility
    out.is_scoped_sniper = (out.role == WEAP_ROLE_SCOPED_SNIPER);
    out.hybrid_optic_capable = in.has_hybrid_optic;
    out.varzoom_capable = in.has_varzoom;
    out.shell_reload_capable = in.is_shell_reload || (std::isfinite(in.cal_refill) && in.cal_refill > 1.05f);
    out.heavy_box_reload = (out.role == WEAP_ROLE_LMG) || (in.empty_reload_ms >= kHeavyBoxReloadMinMs);
    out.lmg_suppression_capable = (out.role == WEAP_ROLE_LMG) && !in.perks.is_silenced;
    out.shake_bar_mult = (out.role == WEAP_ROLE_LMG) ? kLmgShakeBarMult : 1.0f;

    switch (out.role) {
        case WEAP_ROLE_PRIMARY_SMG:
            out.mobility = 0.95f;
            out.can_jump_peek = true;
            out.is_cqc_smoke_push_gun = true;
            break;
        case WEAP_ROLE_MACHINE_PISTOL:
            out.mobility = 1.00f;
            out.can_jump_peek = true;
            out.hipfire_native_ready = true;
            out.is_cqc_smoke_push_gun = true;
            break;
        case WEAP_ROLE_HANDGUN_AKIMBO:
            out.mobility = 1.00f;
            out.can_jump_peek = true;
            out.hipfire_native_ready = in.is_akimbo || !in.can_ads;
            out.is_cqc_smoke_push_gun = in.is_akimbo;
            break;
        case WEAP_ROLE_FULL_AUTO_AR:
            out.mobility = 0.72f;
            out.can_jump_peek = true;
            break;
        case WEAP_ROLE_PRECISION_DMR_BURST:
            out.mobility = 0.68f;
            out.can_jump_peek = in.is_burst;
            out.crouch_plant_bonus = true;
            break;
        case WEAP_ROLE_SHOTGUN_BUCKSHOT:
            out.mobility = 0.92f;
            out.can_jump_peek = true;
            out.hipfire_native_ready = true;
            out.peek_pop_tuck_capable = in.is_bolt_action;
            out.is_cqc_smoke_push_gun = true;
            break;
        case WEAP_ROLE_SHOTGUN_SLUG:
            out.mobility = 0.85f;
            out.can_jump_peek = false;
            out.crouch_plant_bonus = true;
            out.peek_pop_tuck_capable = in.is_bolt_action;
            break;
        case WEAP_ROLE_LMG:
            out.mobility = 0.25f;
            out.can_jump_peek = false;
            out.crouch_plant_bonus = true;
            break;
        case WEAP_ROLE_SCOPED_SNIPER:
            out.mobility = 0.55f;
            out.can_jump_peek = false;
            out.crouch_plant_bonus = true;
            out.peek_pop_tuck_capable = in.is_bolt_action;
            out.bolt_weave_capable = in.is_bolt_action;
            break;
        case WEAP_ROLE_OFFENSIVE_LAUNCHER:
            out.mobility = 0.45f;
            out.can_jump_peek = false;
            break;
        case WEAP_ROLE_RIOT_SHIELD:
            out.mobility = 0.60f;
            out.can_jump_peek = false;
            out.crouch_plant_bonus = true;
            out.is_cqc_smoke_push_gun = true;
            break;
        case WEAP_ROLE_UNKNOWN:
        default:
            out.mobility = 0.72f;
            out.can_jump_peek = false;
            break;
    }

    // 3. True Hipfire Stride (Akimbo / !can_ads / high-hipfire Weapon Lab builds cal.hip >= 1.6)
    const bool hip_stride_role_ok =
        (out.role != WEAP_ROLE_SCOPED_SNIPER &&
         out.role != WEAP_ROLE_OFFENSIVE_LAUNCHER &&
         out.role != WEAP_ROLE_RIOT_SHIELD &&
         out.role != WEAP_ROLE_UNKNOWN);
    out.hipfire_stride_capable =
        hip_stride_role_ok && (in.is_akimbo || !in.can_ads || hip >= kHipfireStrideMinCalHip);
    if (out.hipfire_stride_capable) {
        out.hipfire_native_ready = true;
    }

    // 4. Data-driven window eligibility: uses actual gun_window_range directly (zero <1100 u cutoff or SMG ban!).
    const bool is_bullet_window_role =
        (in.weap_type == 0 || in.weap_type == kWeapTypeBullet) &&
        out.role != WEAP_ROLE_SHOTGUN_BUCKSHOT &&
        out.role != WEAP_ROLE_OFFENSIVE_LAUNCHER &&
        out.role != WEAP_ROLE_RIOT_SHIELD &&
        out.role != WEAP_ROLE_UNKNOWN;

#ifdef ARCHSTYLE_MUTANT_WINDOW_1100_CUTOFF
    out.window_eligible =
        is_bullet_window_role &&
        out.role != WEAP_ROLE_PRIMARY_SMG &&
        out.role != WEAP_ROLE_MACHINE_PISTOL &&
        raw_range >= 1100.0f;
#else
    out.window_eligible = is_bullet_window_role && (raw_range >= kMinWindowEligibleRangeU);
#endif
    out.gun_window_range_u = out.window_eligible ? raw_range : 0.0f;

    return out;
}

// =============================================================================
// 4. 20-Archetype Static Table (6 Sharp Postures + Role Quirks + Mode/Loadout Hooks)
// =============================================================================

struct ArchetypeStyle {
    ArchetypeId       id;
    const char*       key;
    const char*       label;
    CombatPosture     posture;
    bool              floor_exempt;             // true ONLY for Actual Bot
    bool              unc_roster_grounded;      // true for the 9 grounded battledad roles
    bool              gremlin_chaos_native;     // true for ARCH_GREMLIN

    // Fight Legs & In-Fight Stance base traits
    float             step_min_u;
    float             step_max_u;
    float             fight_radius_u;
    int32_t           pause_min_ms;
    int32_t           pause_max_ms;
    float             plant_chance;
    float             reverse_chance;
    float             close_in_bias;            // >0 diagonal close-in; <0 evasive backpedal
    float             jumpshot_chance;          // CQC jump-shot propensity (0 on LMG / Unc)
    float             dropshot_chance;          // CQC drop-shot propensity (0 on LMG / Unc)
    float             crouch_plant_chance;      // Sustained-burst crouch-plant propensity
    bool              allow_bolt_weave;
    bool              allow_peek_pop_tuck;
    bool              allow_hipfire_stride;
    uint8_t           spin_360_pct;             // p.spin (55 Quickscoper, 30 Gremlin, 5 Sniper, 0 others)

    // Tactical Pos, Vantages & Sensory base traits
    int8_t            lean_lowcover;
    int8_t            lean_corners;
    int8_t            lean_covpath;
    int8_t            lean_offangle;
    float             offangle_hold_scale;
    int32_t           vantage_duck_hp;
    int32_t           vantage_duck_hold_ms;
    int32_t           vantage_repeek_ms;
    bool              cqc_interior_vantage_only;
    bool              angle_burn_disciplined;
    bool              quiet_approach_stealth;
    bool              pre_ads_preferred;

    // Smoke Tactics v2 doctrine
    SmokeReactionMode smoke_mode;
    float             smoke_push_propensity;    // base [0..1]
    int32_t           smoke_beat_min_ms;
    int32_t           smoke_beat_max_ms;
    float             overlook_smoke_eagerness; // [0..1]
    bool              allow_lmg_smoke_suppress; // true ONLY for Heavy

    // Offhand & Tactical Utility v2 doctrine
    float             frag_cook_delta_s;        // tighter <0, looser >0 (bounded)
    float             far_wall_bank_weight;     // [0..1]
    float             lethal_flush_cd_mult;     // <1 faster flush
    float             tac_flush_cd_mult;        // <1 faster tac flush
    float             frag_throwback_boldness;  // [0..1], 0.0 = always evade (Coward/Sniper/Camper/Bot)
    bool              cover_first_missile_evade;
    HitmarkerFollowUp hitmarker_play;
    bool              backdoor_mine_ok;
    bool              cover_trophy_ok;
    bool              ti_ambush_ok;
    bool              airburst_c4_ok;
    bool              chase_bait_mine_ok;
    bool              knife_showoff_ok;
    bool              offensive_launcher_eager;

    // Weapon Habits, Swaps & Reloads
    uint8_t           trigger_discipline;       // 0..100 (synced to _bot_personality.gsc p.trigger)
    float             reload_mult;              // synced to _bot_personality.gsc p.reload_mult
    float             semi_mult;                // synced to _bot_personality.gsc p.semi_mult
    bool              keep_sniper_close;        // Quickscoper <= 320 u veto (while clip_ammo > 0)
    bool              refuse_long_shotgun_swap; // Corner Rat > 620 u veto + cover/smoke retreat
    bool              shell_topup_snap_cancel;
    bool              deep_cover_box_reload;
    bool              nervous_early_topup;

    // Mode Strategies, Streaks, AA Draft & Strike Package weights
    bool              dom_greedy_3cap;
    bool              kc_tag_scoop;
    bool              kc_tag_bait;
    bool              infect_fortress;
    bool              infect_kiter;
    StreakStyle       streak_style;
    int8_t            aa_stinger_priority;      // +2 high, +1 normal-high, 0 neutral, -1 exempt
    uint8_t           pkg_assault_w;
    uint8_t           pkg_support_w;
    uint8_t           pkg_specialist_w;
};

constexpr std::array<ArchetypeStyle, ARCH_COUNT> kArchetypeStyles = {{
    // 0: ARCH_RUSHER -- Hyper-Strafe Entry | Smoke PushThrough | Assault 80/15/5 | AA exempt
    {
        ARCH_RUSHER, "rusher", "Rusher", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 95.0f, 110.0f, 0, 70, 0.08f, 0.80f, 0.45f, 0.24f, 0.00f, 0.04f, false, true, true, 0u,
        -10, +20, -10, -15, 0.50f, 40, 900, 900, false, false, false, false,
        SMOKE_PUSH_THROUGH, 0.72f, 600, 900, 0.55f, false,
        -0.05f, 0.35f, 0.90f, 0.85f, 0.55f, false, HM_SWING_PUSH, false, false, false, false, false, false, false,
        20u, 0.55f, 1.00f, false, false, true, false, false,
        true, true, false, false, true, STREAK_FAST_TEMPO, -1, 80u, 15u, 5u,
    },
    // 1: ARCH_CAMPER -- Planted Turret | Smoke RetreatCover | 0 throwback | Holdout traps
    {
        ARCH_CAMPER, "camper", "Camper", POSTURE_PLANTED_TURRET, false, true, false,
        30.0f, 45.0f, 65.0f, 220, 420, 0.85f, 0.45f, -0.10f, 0.00f, 0.00f, 0.72f, false, true, false, 0u,
        +20, +5, +15, +25, 1.50f, 65, 2000, 1500, false, true, true, true,
        SMOKE_RETREAT_COVER, 0.05f, 1200, 2500, 0.25f, false,
        0.05f, 0.20f, 1.15f, 1.15f, 0.00f, true, HM_HOLD_CAUTIOUS, true, false, false, false, true, false, false,
        65u, 1.00f, 1.00f, false, false, false, true, false,
        false, false, true, true, false, STREAK_HOLDOUT_TRAP, 0, 80u, 15u, 5u,
    },
    // 2: ARCH_SNIPER -- Methodical Slicer | Smoke RetreatCover | 0 throwback | Overwatch
    {
        ARCH_SNIPER, "sniper", "Sniper", POSTURE_METHODICAL_SLICER, false, true, false,
        40.0f, 60.0f, 75.0f, 160, 320, 0.65f, 0.55f, -0.15f, 0.00f, 0.00f, 0.65f, false, true, false, 5u,
        +20, +10, +20, +25, 1.40f, 62, 1800, 1400, false, true, true, true,
        SMOKE_RETREAT_COVER, 0.05f, 1200, 2500, 0.30f, false,
        0.05f, 0.15f, 1.15f, 1.10f, 0.00f, true, HM_HOLD_CAUTIOUS, true, false, false, false, false, false, false,
        90u, 0.95f, 1.20f, false, false, false, true, false,
        false, false, true, false, false, STREAK_BALANCED, 0, 80u, 15u, 5u,
    },
    // 3: ARCH_QUICKSCOPER -- Hyper-Strafe Entry | Bolt-weave + 360 (55%) | Close swap veto | Spec 40/5/55 | AA exempt
    {
        ARCH_QUICKSCOPER, "quickscoper", "Quickscoper", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 95.0f, 105.0f, 0, 80, 0.12f, 0.80f, 0.15f, 0.18f, 0.00f, 0.00f, true, true, false, 55u,
        -5, +20, 0, -15, 0.50f, 40, 900, 900, false, true, false, false,
        SMOKE_ROTATE_FAST, 0.25f, 600, 900, 0.35f, false,
        0.00f, 0.25f, 1.10f, 1.00f, 0.45f, false, HM_SWING_PUSH, false, false, false, false, false, true, false,
        75u, 0.95f, 0.40f, true, false, false, false, false,
        false, false, false, false, false, STREAK_FAST_TEMPO, -1, 40u, 5u, 55u,
    },
    // 4: ARCH_DEMOLITIONIST -- Methodical Slicer | Star Explosive Role (-0.15s cook, 1.0 bank, 1.0 throwback)
    {
        ARCH_DEMOLITIONIST, "demolitionist", "Demolition", POSTURE_METHODICAL_SLICER, false, true, false,
        45.0f, 65.0f, 85.0f, 100, 220, 0.35f, 0.65f, 0.10f, 0.00f, 0.00f, 0.25f, false, true, false, 0u,
        +15, +15, +10, +10, 1.00f, 55, 1400, 1200, false, true, false, true,
        SMOKE_HOLD_EDGE, 0.30f, 1600, 2600, 0.65f, false,
        -0.15f, 1.00f, 0.65f, 0.85f, 1.00f, true, HM_LETHAL_FOLLOWUP, false, false, false, true, false, false, true,
        45u, 0.85f, 1.00f, false, false, false, false, false,
        false, false, false, false, false, STREAK_BALANCED, +1, 80u, 15u, 5u,
    },
    // 5: ARCH_RAMBO -- Hyper-Strafe Entry | Smoke PushThrough | AA exempt | Fast tempo
    {
        ARCH_RAMBO, "rambo", "Knife Rambo", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 95.0f, 115.0f, 0, 60, 0.05f, 0.82f, 0.55f, 0.18f, 0.00f, 0.00f, false, true, true, 0u,
        -15, +20, -10, -15, 0.45f, 35, 850, 850, false, false, false, false,
        SMOKE_PUSH_THROUGH, 0.80f, 600, 900, 0.45f, false,
        -0.05f, 0.15f, 0.90f, 0.90f, 0.70f, false, HM_SWING_PUSH, false, false, false, false, false, true, true,
        5u, 0.55f, 1.00f, false, false, true, false, false,
        true, true, false, false, true, STREAK_FAST_TEMPO, -1, 80u, 15u, 5u,
    },
    // 6: ARCH_SWEAT -- Hyper-Strafe Entry + (+15 cp/oa & crisp burn discipline) | Smoke RotateFast | Spec 40/5/55
    {
        ARCH_SWEAT, "sweat", "Sweat", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 95.0f, 105.0f, 0, 70, 0.08f, 0.82f, 0.25f, 0.30f, 0.14f, 0.08f, false, true, true, 0u,
        +10, +20, +15, +15, 0.65f, 45, 1000, 950, false, true, true, true,
        SMOKE_ROTATE_FAST, 0.35f, 600, 900, 0.70f, false,
        -0.10f, 0.65f, 0.80f, 0.75f, 0.75f, false, HM_SWING_PUSH, false, false, false, true, false, false, false,
        85u, 0.60f, 0.50f, false, false, false, false, false,
        true, false, false, false, true, STREAK_FAST_TEMPO, 0, 40u, 5u, 55u,
    },
    // 7: ARCH_ACTUAL_BOT -- Clumsy Statue | FLOOR-EXEMPT (-25 all 4 leans) | 0 throwback | Support 30/60/10
    {
        ARCH_ACTUAL_BOT, "bot", "Actual Bot", POSTURE_CLUMSY_STATUE, true, false, false,
        28.0f, 42.0f, 55.0f, 400, 700, 0.85f, 0.25f, 0.00f, 0.00f, 0.00f, 0.05f, false, false, false, 0u,
        -25, -25, -25, -25, 0.40f, 25, 2200, 2200, false, false, false, false,
        SMOKE_RETREAT_COVER, 0.05f, 1800, 3000, 0.10f, false,
        0.20f, 0.00f, 1.35f, 1.35f, 0.00f, false, HM_IGNORE, false, false, false, false, false, false, false,
        5u, 1.18f, 2.00f, false, false, false, false, true,
        false, false, false, false, false, STREAK_BALANCED, 0, 30u, 60u, 10u,
    },
    // 8: ARCH_TEAMPLAYER -- Methodical Slicer | Smoke HoldEdge | Obj Support | AA Priority +2 | Support 30/60/10
    {
        ARCH_TEAMPLAYER, "teamplayer", "Team Player", POSTURE_METHODICAL_SLICER, false, true, false,
        45.0f, 65.0f, 85.0f, 100, 220, 0.30f, 0.68f, 0.10f, 0.00f, 0.00f, 0.25f, false, true, false, 0u,
        +15, +15, +20, +15, 1.05f, 58, 1500, 1200, false, true, true, true,
        SMOKE_HOLD_EDGE, 0.25f, 1600, 2800, 0.85f, false,
        -0.05f, 0.50f, 0.90f, 0.80f, 0.65f, false, HM_LETHAL_FOLLOWUP, false, true, false, false, false, false, false,
        60u, 1.00f, 1.00f, false, false, false, true, false,
        false, false, false, true, false, STREAK_OBJ_SUPPORT, +2, 30u, 60u, 10u,
    },
    // 9: ARCH_COWARD -- Backpedal Escapee | early 70 HP duck | 0 throwback | zero near-miss crouch flinch
    {
        ARCH_COWARD, "coward", "Coward", POSTURE_BACKPEDAL_ESCAPEE, false, false, false,
        40.0f, 60.0f, 80.0f, 140, 280, 0.45f, 0.60f, -0.45f, 0.00f, 0.00f, 0.20f, false, true, false, 0u,
        +25, +10, +25, +20, 1.25f, 70, 2200, 1700, false, true, true, true,
        SMOKE_RETREAT_COVER, 0.00f, 1000, 2200, 0.55f, false,
        0.10f, 0.10f, 1.20f, 1.15f, 0.00f, true, HM_HOLD_CAUTIOUS, true, false, false, false, true, false, false,
        35u, 1.10f, 1.00f, false, false, false, false, true,
        false, false, false, false, false, STREAK_BALANCED, 0, 30u, 60u, 10u,
    },
    // 10: ARCH_LOUDMOUTH -- Hyper-Strafe Entry | Smoke PushThrough | Assault 80/15/5
    {
        ARCH_LOUDMOUTH, "loudmouth", "Loudmouth", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 92.0f, 105.0f, 20, 90, 0.12f, 0.76f, 0.30f, 0.14f, 0.00f, 0.05f, false, true, true, 0u,
        -10, +20, -10, -15, 0.50f, 40, 950, 950, false, false, false, false,
        SMOKE_PUSH_THROUGH, 0.62f, 600, 900, 0.45f, false,
        0.00f, 0.30f, 0.95f, 0.95f, 0.60f, false, HM_SWING_PUSH, false, false, false, false, false, false, false,
        25u, 0.70f, 1.00f, false, false, false, false, false,
        false, false, false, false, false, STREAK_FAST_TEMPO, 0, 80u, 15u, 5u,
    },
    // 11: ARCH_STREAMER -- Hyper-Strafe Entry | Smoke RotateFast | TI ambush + knife showoff
    {
        ARCH_STREAMER, "streamer", "Streamer", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 95.0f, 108.0f, 0, 80, 0.10f, 0.80f, 0.25f, 0.22f, 0.10f, 0.05f, false, true, true, 0u,
        0, +20, 0, -15, 0.55f, 42, 950, 900, false, true, false, false,
        SMOKE_ROTATE_FAST, 0.35f, 600, 900, 0.50f, false,
        -0.05f, 0.45f, 0.90f, 0.85f, 0.65f, false, HM_SWING_PUSH, false, false, true, false, false, true, false,
        50u, 0.70f, 1.00f, false, false, false, false, false,
        false, false, false, false, false, STREAK_FAST_TEMPO, 0, 80u, 15u, 5u,
    },
    // 12: ARCH_GREMLIN -- Native Chaos Overlay (layers onto effective rolled archetype each life!)
    {
        ARCH_GREMLIN, "gremlin", "Gremlin", POSTURE_HYPER_STRAFE, false, false, true,
        65.0f, 95.0f, 110.0f, 0, 80, 0.10f, 0.82f, 0.25f, 0.20f, 0.00f, 0.05f, false, true, true, 30u,
        -5, +20, -5, -10, 0.55f, 42, 950, 900, false, false, false, false,
        SMOKE_ROTATE_FAST, 0.50f, 600, 900, 0.50f, false,
        -0.05f, 0.55f, 0.85f, 0.85f, 0.85f, false, HM_SWING_PUSH, false, false, true, false, false, true, false,
        40u, 0.60f, 1.00f, false, false, false, false, false,
        false, false, false, false, false, STREAK_FAST_TEMPO, 0, 80u, 15u, 5u,
    },
    // 13: ARCH_RIFLEMAN -- Methodical Slicer | Smoke HoldEdge | Balanced 45/35/20 | AA Priority +1
    {
        ARCH_RIFLEMAN, "rifleman", "Rifleman", POSTURE_METHODICAL_SLICER, false, true, false,
        45.0f, 65.0f, 85.0f, 100, 220, 0.28f, 0.68f, 0.05f, 0.00f, 0.00f, 0.20f, false, true, false, 0u,
        +15, +15, +15, +15, 1.00f, 55, 1450, 1200, false, true, true, true,
        SMOKE_HOLD_EDGE, 0.22f, 1600, 2800, 0.60f, false,
        -0.05f, 0.45f, 0.90f, 0.90f, 0.55f, false, HM_LETHAL_FOLLOWUP, false, false, false, false, false, false, false,
        70u, 1.00f, 1.00f, false, false, false, false, false,
        false, false, false, false, false, STREAK_BALANCED, +1, 45u, 35u, 20u,
    },
    // 14: ARCH_LURKER -- Methodical Slicer | Smoke RotateFast | QuietApproach stealth | 70/5/25
    {
        ARCH_LURKER, "lurker", "Lurker", POSTURE_METHODICAL_SLICER, false, true, false,
        48.0f, 68.0f, 88.0f, 80, 190, 0.22f, 0.72f, 0.05f, 0.00f, 0.10f, 0.18f, false, true, true, 0u,
        +15, +20, +25, +20, 1.10f, 58, 1500, 1200, false, true, true, true,
        SMOKE_ROTATE_FAST, 0.20f, 600, 900, 0.55f, false,
        -0.05f, 0.50f, 0.90f, 0.85f, 0.50f, false, HM_LETHAL_FOLLOWUP, false, false, false, false, true, false, false,
        65u, 0.85f, 1.00f, false, false, false, false, false,
        false, false, false, false, false, STREAK_BALANCED, 0, 70u, 5u, 25u,
    },
    // 15: ARCH_POINTMAN -- Hyper-Strafe Entry | Entry Flash/Stun Specialist (0.70x tac cd) | Smoke PushThrough
    {
        ARCH_POINTMAN, "pointman", "Pointman", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 95.0f, 105.0f, 0, 80, 0.10f, 0.80f, 0.40f, 0.16f, 0.00f, 0.08f, false, true, true, 0u,
        +10, +20, +10, -10, 0.55f, 42, 950, 900, false, true, true, true,
        SMOKE_PUSH_THROUGH, 0.70f, 600, 900, 0.85f, false,
        -0.10f, 0.70f, 0.85f, 0.70f, 0.85f, false, HM_SWING_PUSH, false, true, false, true, false, false, false,
        60u, 0.80f, 1.00f, false, false, true, false, false,
        false, true, false, false, false, STREAK_OBJ_SUPPORT, 0, 80u, 15u, 5u,
    },
    // 16: ARCH_HEAVY -- Planted Turret | Fearless 38 HP duck | Gated LMG smoke-edge suppression | AA Priority +2
    {
        ARCH_HEAVY, "heavy", "Heavy", POSTURE_PLANTED_TURRET, false, true, false,
        30.0f, 45.0f, 65.0f, 200, 380, 0.85f, 0.45f, 0.05f, 0.00f, 0.00f, 0.78f, false, false, false, 0u,
        +20, +5, +10, +15, 1.50f, 38, 1200, 1000, false, false, false, true,
        SMOKE_HOLD_EDGE, 0.15f, 1800, 3000, 0.65f, true,
        0.00f, 0.35f, 0.90f, 0.95f, 0.40f, true, HM_LETHAL_FOLLOWUP, true, true, false, false, false, false, true,
        35u, 0.95f, 1.00f, false, false, false, true, false,
        false, false, false, true, false, STREAK_OBJ_SUPPORT, +2, 30u, 60u, 10u,
    },
    // 17: ARCH_MARKSMAN -- Methodical Slicer | Smoke RetreatCover | Crisp semi & angle-burn discipline
    {
        ARCH_MARKSMAN, "marksman", "Marksman", POSTURE_METHODICAL_SLICER, false, true, false,
        45.0f, 62.0f, 80.0f, 120, 240, 0.45f, 0.65f, -0.05f, 0.00f, 0.00f, 0.55f, false, true, false, 0u,
        +20, +15, +20, +25, 1.30f, 60, 1650, 1300, false, true, true, true,
        SMOKE_RETREAT_COVER, 0.08f, 1200, 2400, 0.50f, false,
        -0.08f, 0.50f, 0.90f, 0.90f, 0.45f, true, HM_LETHAL_FOLLOWUP, true, false, false, false, false, false, false,
        85u, 0.95f, 0.70f, false, false, false, true, false,
        false, false, true, false, false, STREAK_BALANCED, 0, 80u, 15u, 5u,
    },
    // 18: ARCH_RAT -- Corner Ambush | CQC interior only | >620u swap veto+retreat | Shell snap-cancel
    {
        ARCH_RAT, "rat", "Corner Rat", POSTURE_CORNER_AMBUSH, false, true, false,
        24.0f, 38.0f, 50.0f, 180, 360, 0.75f, 0.50f, 0.05f, 0.00f, 0.00f, 0.45f, false, true, true, 0u,
        +20, +10, +20, +25, 1.60f, 60, 1800, 1400, true, true, true, true,
        SMOKE_HOLD_EDGE, 0.18f, 1600, 3000, 0.30f, false,
        0.00f, 0.30f, 1.00f, 1.05f, 0.35f, true, HM_HOLD_CAUTIOUS, true, false, true, false, true, false, false,
        55u, 0.90f, 1.00f, false, true, true, false, false,
        false, false, true, true, false, STREAK_HOLDOUT_TRAP, 0, 45u, 35u, 20u,
    },
    // 19: ARCH_FEMBOY -- Hyper-Strafe Entry | CQC jump/drop-shot + PushThrough | 70/5/25
    {
        ARCH_FEMBOY, "femboy", "Furry Femboy", POSTURE_HYPER_STRAFE, false, false, false,
        65.0f, 95.0f, 110.0f, 0, 70, 0.08f, 0.82f, 0.40f, 0.28f, 0.08f, 0.04f, false, true, true, 0u,
        -5, +20, -5, -15, 0.50f, 40, 900, 900, false, false, false, false,
        SMOKE_PUSH_THROUGH, 0.70f, 600, 900, 0.55f, false,
        -0.08f, 0.45f, 0.85f, 0.80f, 0.65f, false, HM_SWING_PUSH, false, false, false, true, false, true, false,
        55u, 0.65f, 1.00f, false, false, true, false, false,
        true, true, false, false, true, STREAK_FAST_TEMPO, 0, 70u, 5u, 25u,
    },
}};

inline const ArchetypeStyle& archetype_style(uint8_t arch_id) noexcept {
    const uint8_t idx = (arch_id < ARCH_COUNT) ? arch_id : static_cast<uint8_t>(ARCH_RIFLEMAN);
    return kArchetypeStyles[idx];
}

inline ArchetypeId find_archetype_by_key(const char* key) noexcept {
    if (key == nullptr) return ARCH_COUNT;
    for (uint8_t i = 0u; i < ARCH_COUNT; ++i) {
        if (std::strcmp(kArchetypeStyles[i].key, key) == 0) {
            return static_cast<ArchetypeId>(i);
        }
    }
    return ARCH_COUNT;
}

inline const char* posture_name(CombatPosture p) noexcept {
    switch (p) {
        case POSTURE_HYPER_STRAFE:      return "Hyper-Strafe";
        case POSTURE_PLANTED_TURRET:    return "Planted-Turret";
        case POSTURE_METHODICAL_SLICER: return "Methodical-Slicer";
        case POSTURE_CORNER_AMBUSH:     return "Corner-Ambush";
        case POSTURE_BACKPEDAL_ESCAPEE: return "Backpedal-Escapee";
        case POSTURE_CLUMSY_STATUE:     return "Clumsy-Statue";
        default:                        return "Unknown";
    }
}

inline const char* smoke_mode_name(SmokeReactionMode m) noexcept {
    switch (m) {
        case SMOKE_PUSH_THROUGH:  return "PushThrough";
        case SMOKE_ROTATE_FAST:   return "RotateFast";
        case SMOKE_HOLD_EDGE:     return "HoldEdge";
        case SMOKE_RETREAT_COVER: return "RetreatCover";
        default:                  return "Unknown";
    }
}

inline const char* weapon_role_name(WeaponRole r) noexcept {
    switch (r) {
        case WEAP_ROLE_PRIMARY_SMG:         return "PrimarySMG";
        case WEAP_ROLE_MACHINE_PISTOL:      return "MachinePistol";
        case WEAP_ROLE_HANDGUN_AKIMBO:      return "Handgun/Akimbo";
        case WEAP_ROLE_FULL_AUTO_AR:        return "FullAutoAR";
        case WEAP_ROLE_PRECISION_DMR_BURST: return "DMR/Burst";
        case WEAP_ROLE_SHOTGUN_BUCKSHOT:    return "ShotgunBuck";
        case WEAP_ROLE_SHOTGUN_SLUG:        return "ShotgunSlug";
        case WEAP_ROLE_LMG:                 return "LMG";
        case WEAP_ROLE_SCOPED_SNIPER:       return "ScopedSniper";
        case WEAP_ROLE_OFFENSIVE_LAUNCHER:  return "Launcher";
        case WEAP_ROLE_RIOT_SHIELD:         return "RiotShield";
        case WEAP_ROLE_UNKNOWN:
        default:                            return "Unknown";
    }
}

// =============================================================================
// 5. Typed Consumer POD Slices & compose_combat_style()
// =============================================================================

struct FightLegsStyleSlice {
    CombatPosture effective_posture          = POSTURE_METHODICAL_SLICER;
    float         step_min_u                 = 45.0f;
    float         step_max_u                 = 65.0f;
    float         fight_radius_u             = 85.0f;
    int32_t       pause_min_ms               = 100;
    int32_t       pause_max_ms               = 220;
    float         plant_chance               = 0.28f;
    float         reverse_chance             = 0.68f;
    float         close_in_bias              = 0.0f;
    float         ads_strafe_speed_mult      = 1.0f;   // boosted by Stalker Pro
    float         jumpshot_chance            = 0.0f;   // 0 on LMG / Shield / Sniper / Clumsy / Unc
    float         dropshot_chance            = 0.0f;   // 0 on LMG / Shield / Sniper / Clumsy / Unc
    float         crouch_plant_chance        = 0.20f;
    bool          bolt_weave_enabled         = false;
    bool          peek_pop_tuck_enabled      = false;
    bool          hipfire_stride_enabled     = false;
    float         hipfire_stride_max_u       = 0.0f;
    // Combat Movement Tuning Rev 4: in-fight duck & weave (0/off by default -> WaW T4 untouched).
    float         crouch_weave_chance        = 0.0f;
    int16_t       crouch_weave_hold_min_ms   = 320;
    int16_t       crouch_weave_hold_max_ms   = 480;
    int16_t       crouch_weave_delay_ms      = 0;
    uint8_t       crouch_weave_max_dips      = 0u;
    bool          crouch_weave_sync_reversal = false;
};

// Default-neutral combat movement menu tuning (leaves kArchetypeStyles & WaW T4 100% untouched).
struct CombatMoveTuning {
    bool    hungry_jumpshot_boost = false;  // mild base flavor bump for 6 jumpshot-hungry archetypes
    float   jumpshot_scale        = 1.0f;   // 0.0 (off), 0.60 (low), 1.00 (normal), 1.30 (high)
    float   dropshot_scale        = 1.0f;   // 0.0 (off), 0.75 (low), 1.00 (normal), 1.25 (high if jumpshot>=2)
    uint8_t crouch_weave_level    = 0u;     // 0=off, 1=low, 2=normal, 3=high
};

// Sub-linear damped multiplier composition (Lobby Chemistry Rev 2 §3):
// Prevents menu preset * lobby chemistry double-stacking (e.g. Tactical preset * Tactical chemistry).
inline float damped_mult(float menu_mult, float lobby_mult, float lo, float hi) noexcept {
    const float m = std::isfinite(menu_mult) ? menu_mult : 1.0f;
    const float l = std::isfinite(lobby_mult) ? lobby_mult : 1.0f;
    return clampf(1.0f + (m - 1.0f) + 0.60f * (l - 1.0f), lo, hi);
}

// Per-team Lobby Chemistry + Lobby Signature combat-style modifier (d-1221-205737-db2d).
// Pure engine-free POD with strictly neutral defaults (no-op when nullptr or active == false).
struct LobbyStyleMod {
    bool    active                       = false;  // false => strict no-op fast path
    float   crouch_plant_mult            = 1.0f;   // Blitz 0.65, Tac 1.45, PK 0.85, Siege Blz 0.60 / Fort 1.55
    float   crouch_weave_mult            = 1.0f;   // Tac 1.25, PK 1.15, Siege Fort 1.20 (0 when weave off)
    float   jumpshot_scale               = 1.0f;   // Blitz 1.25, Tac 0.55, PK 1.30, Siege Blz 1.20 / Fort 0.45 (total <= 1.35x)
    float   dropshot_scale               = 1.0f;   // Blitz 1.00, Tac 0.75, PK 1.25, Siege Blz 1.00 / Fort 0.70 (total <= 1.35x)
    float   close_in_bias_delta          = 0.0f;   // Blitz +0.20, Tac -0.12, PK +0.15, Siege Blz +0.22 / Fort -0.18
    int32_t vantage_duck_hp_delta        = 0;      // Blitz -10, Tac +10, PK -8, Siege Blz -10 / Fort +12
    float   smoke_push_delta             = 0.0f;   // Blitz +0.20, Tac -0.20, PK +0.15, Siege Blz +0.22 / Fort -0.25 (Sniper/LMG guard kept)
    float   overlook_smoke_mult          = 1.0f;   // Blitz 0.65, Tac 1.50, PK 0.60, Siege Blz 1.10 / Fort 1.45
    int8_t  hitmarker_lean               = 0;      // 0=by arch, +1=favor HM_SWING_PUSH, -1=favor HM_HOLD_CAUTIOUS/HM_LETHAL_FOLLOWUP
    float   quiet_sprint_band_delta_u    = 0.0f;   // QuietApproach sprint-drop band shift (u)
    float   quiet_ads_pie_band_delta_u   = 0.0f;   // QuietApproach doorway ADS-pie slice band shift (u)
    bool    quiet_rifle_teamplayer_enter = false;  // Tactical/Siege Fortress: Rifleman & Teamplayer also quiet-enter
    int8_t  open_field_lean              = 0;      // 0=balanced, +1=prefer Lateral Crouch-Weave, -1=prefer Cover Tuck & Open Prone
    bool    arcade_exempt                = false;  // true => strictly suppress jumpshot/dropshot lobby boosts
};

constexpr CombatMoveTuning make_combat_move_tuning(uint8_t prone_use_level,
                                                   uint8_t jumpshot_use_level,
                                                   uint8_t crouch_weave_level) noexcept {
    CombatMoveTuning t{};
    t.hungry_jumpshot_boost = (jumpshot_use_level > 0u);
    if (jumpshot_use_level == 0u)      t.jumpshot_scale = 0.0f;
    else if (jumpshot_use_level == 1u) t.jumpshot_scale = 0.60f;
    else if (jumpshot_use_level == 2u) t.jumpshot_scale = 1.00f;
    else                               t.jumpshot_scale = 1.30f;

    if (prone_use_level == 0u)      t.dropshot_scale = 0.0f;
    else if (prone_use_level == 1u) t.dropshot_scale = 0.75f;
    else if (prone_use_level == 2u) t.dropshot_scale = 1.00f;
    else {
#ifdef ARCHSTYLE_MUTANT_TACTICAL_INFLATES_DROPSHOT
        t.dropshot_scale = 1.25f;
#else
        t.dropshot_scale = (jumpshot_use_level >= 2u) ? 1.25f : 1.00f;
#endif
    }

    t.crouch_weave_level = (crouch_weave_level > 3u) ? 3u : crouch_weave_level;
    return t;
}

struct TacticalPosStyleSlice {
    int32_t lowcover_0_100            = 50;
    int32_t corners_0_100             = 50;
    int32_t covpath_0_100             = 45;
    int32_t offangle_0_100            = 30;
    float   offangle_hold_scale       = 1.0f;
    int32_t vantage_duck_hp           = 55;
    int32_t vantage_duck_hold_ms      = 1500;
    int32_t vantage_repeek_ms         = 1200;
    float   max_window_range_u        = 0.0f;   // 0 = ineligible; data-driven gun_window_range (Rat capped <= 620 u)
    bool    cqc_interior_vantage_only = false;
    bool    angle_burn_disciplined    = true;
    bool    pre_ads_preferred         = true;
    bool    hipfire_native_ready      = false;
    bool    quiet_approach_stealth    = false;  // expanded + upgraded by Silencer / Dead Silence / Unc
    bool    floor_exempt              = false;  // true ONLY for Actual Bot
};

struct SmokeStyleSlice {
    SmokeReactionMode reaction_mode             = SMOKE_HOLD_EDGE;
    float             push_propensity           = 0.0f;   // [0..1]
    int32_t           lane_beat_min_ms          = 1500;
    int32_t           lane_beat_max_ms          = 3000;
    float             overlook_smoke_eagerness  = 0.50f;
    bool              thermal_smoke_predator    = false;  // EMP-checked has_thermal
    bool              thermal_smoke_ambush      = false;  // EMP-checked has_thermal && has_smoke
    bool              lmg_smoke_suppress_allowed= false;  // Heavy + LMG + !silenced
    bool              respect_human_wingman     = true;   // Hard invariant across all 20 roles & tiers
    bool              hard_cover_invariance     = true;   // Hard invariant across all 20 roles & tiers
};

struct OffhandStyleSlice {
    float             frag_cook_delta_s         = 0.0f;   // bounded [-0.18, +0.25]
    float             far_wall_bank_weight      = 0.45f;  // [0..1]
    float             lethal_flush_cd_mult      = 1.0f;
    float             tac_flush_cd_mult         = 1.0f;
    float             frag_throwback_boldness   = 0.50f;  // 0.0 for Coward/Sniper/Camper/Bot
    bool              cover_first_missile_evade = false;
    float             combat_throw_window_mult  = 1.0f;   // tighter with Quickdraw Pro
    HitmarkerFollowUp hitmarker_play            = HM_LETHAL_FOLLOWUP;
    bool              backdoor_mine_ok          = false;
    bool              cover_trophy_ok           = false;
    bool              ti_ambush_ok              = false;
    bool              airburst_c4_ok            = false;  // 0 on Unc calm_feet
    bool              chase_bait_mine_ok        = false;
    bool              knife_showoff_ok          = false;  // 0 on Unc calm_feet
    bool              sitrep_through_wall_gear  = false;
    bool              blast_shield_obj_hold     = false;
    bool              stalker_mine_confidence   = false;
};

struct BodyStyleSlice {
    uint8_t trigger_discipline                  = 50u;    // 0..100
    float   shake_bar_mult                      = 1.0f;   // LMG 1.35x * discipline/Aim shaping
    float   semi_mult                           = 1.0f;
    float   reload_mult                         = 1.0f;
    int32_t topup_quiet_ms                      = 2800;   // Habits curve3: ~300 Rookie, 2800 Regular, 4200 Legend/Unc
    bool    keep_sniper_close_if_ammo           = false;  // Quickscoper <= 320 u veto while clip_ammo > 0
    bool    refuse_long_shotgun_swap_with_retreat = false;// Corner Rat > 620 u veto + cover/smoke retreat
    bool    shell_topup_snap_cancel             = false;
    bool    deep_cover_box_reload               = false;
    bool    hybrid_flip_enabled                 = false;
    bool    varzoom_step_enabled                = false;
    bool    offensive_launcher_profile          = false;
    bool    riot_shield_crouch_advance          = false;
    uint8_t spin_360_pct                        = 0u;     // 0 on Unc calm_feet
    bool    whiskey_sway                        = false;
};

struct ModeAndLoadoutSlice {
    bool        dom_greedy_3cap         = false;
    bool        kc_tag_scoop            = false;
    bool        kc_tag_bait             = false;
    bool        infect_fortress         = false;
    bool        infect_kiter            = false;
    StreakStyle streak_style            = STREAK_BALANCED;
    int8_t      aa_stinger_priority     = 0;
    uint8_t     pkg_assault_w           = 45u;
    uint8_t     pkg_support_w           = 35u;
    uint8_t     pkg_specialist_w        = 20u;
    bool        cursed_attachment_rolls = false;  // Gremlin Chaos Overlay
};

struct BotCombatStyle {
    ArchetypeId           archetype_id        = ARCH_RIFLEMAN;
    CombatPosture         base_posture        = POSTURE_METHODICAL_SLICER;
    WeaponRole            weapon_role         = WEAP_ROLE_UNKNOWN;
    bool                  gremlin_chaos_active= false;
    bool                  unc_calm_feet_active= false;
    FightLegsStyleSlice   legs{};
    TacticalPosStyleSlice tact{};
    SmokeStyleSlice       smoke{};
    OffhandStyleSlice     offhand{};
    BodyStyleSlice        body{};
    ModeAndLoadoutSlice   mode{};
};

static_assert(std::is_trivially_copyable_v<BotCombatStyle>, "BotCombatStyle must be pure POD");
static_assert(std::is_trivially_copyable_v<KitCombatProfile>, "KitCombatProfile must be pure POD");
static_assert(std::is_trivially_copyable_v<SkillStyleInput>, "SkillStyleInput must be pure POD");
static_assert(std::is_trivially_copyable_v<CombatMoveTuning>, "CombatMoveTuning must be pure POD");
static_assert(std::is_trivially_copyable_v<LobbyStyleMod>, "LobbyStyleMod must be pure POD");

// Compose the full 3-factor combat expression profile O(1) with zero heap allocations.
// Pass is_gremlin_overlay=true when a Gremlin rolled an effective roster archetype via bot_effective_personality().
// Pass default CombatMoveTuning{} and lobby_mod=nullptr for 100% bit-identical legacy / WaW T4 behavior.
inline BotCombatStyle compose_combat_style(uint8_t arch_id,
                                           const KitCombatProfile& kit,
                                           const SkillStyleInput& skill,
                                           bool is_gremlin_overlay = false,
                                           const CombatMoveTuning& tuning = CombatMoveTuning{},
                                           const LobbyStyleMod* lobby_mod = nullptr) noexcept {
    const bool has_lobby_mod = (lobby_mod != nullptr) && lobby_mod->active;
    const ArchetypeStyle& a = archetype_style(arch_id);
    BotCombatStyle out{};
    out.archetype_id = a.id;
    out.base_posture = a.posture;
    out.weapon_role = kit.role;

#ifdef ARCHSTYLE_MUTANT_GREMLIN_DROPS_OVERLAY
    (void)is_gremlin_overlay;
    bool gremlin_active = false;
#else
    const bool gremlin_active = (a.gremlin_chaos_native || is_gremlin_overlay);
#endif
    out.gremlin_chaos_active = gremlin_active;

#ifdef ARCHSTYLE_MUTANT_UNC_ALLOWS_JUMPSHOT_360
    bool calm_feet = false;
#else
    const bool calm_feet = skill.calm_feet;
#endif
    out.unc_calm_feet_active = calm_feet;

    // -------------------------------------------------------------------------
    // A. Fight Legs & In-Fight Stance (clamped additive posture composition)
    // -------------------------------------------------------------------------
    CombatPosture eff_posture = a.posture;
    if (calm_feet && eff_posture == POSTURE_HYPER_STRAFE) {
        eff_posture = POSTURE_METHODICAL_SLICER;
    }
    out.legs.effective_posture = eff_posture;

    const float habits_exec = curve3(skill.habits, 0.35f, 1.00f, 1.20f);
    const float aim_exec    = curve3(skill.aim, 0.45f, 1.00f, 1.15f);

    // Weapon mobility pulls step width modestly without turning into triple-mult mush.
    const float mob_delta = (kit.mobility - 0.72f) * 20.0f;  // [-9.4 .. +5.6 u]
    float s_min = a.step_min_u + mob_delta * 0.6f;
    float s_max = a.step_max_u + mob_delta;
    float rad   = a.fight_radius_u + mob_delta * 0.8f;
    int32_t p_min = a.pause_min_ms;
    int32_t p_max = a.pause_max_ms;
    float plant = a.plant_chance;
    float rev   = a.reverse_chance;
    float close = a.close_in_bias;

    if (kit.role == WEAP_ROLE_LMG) {
        s_min = std::min(s_min, 35.0f);
        s_max = std::min(s_max, 52.0f);
        plant = std::max(plant, 0.72f);
        p_min = std::max(p_min, 160);
        p_max = std::max(p_max, 320);
    } else if (kit.role == WEAP_ROLE_SHOTGUN_BUCKSHOT) {
        close = clampf(close + 0.25f, -0.45f, 0.70f);
    } else if (kit.role == WEAP_ROLE_RIOT_SHIELD) {
        close = clampf(std::max(close, 0.35f), -0.45f, 0.70f);
        plant = std::min(plant, 0.35f);
    }

    if (calm_feet) {
        // Unc: grounded boots-on-ground posture, damped strafe width, controlled cadence
        s_min = clampf(s_min, 36.0f, 52.0f);
        s_max = clampf(s_max, 52.0f, 68.0f);
        rad   = clampf(rad, 65.0f, 85.0f);
        p_min = std::max(p_min, 100);
        p_max = std::max(p_max, 220);
        plant = clampf(std::max(plant, 0.30f), 0.0f, 0.90f);
    }

    // Low Habits rookies plant feet more often and pause slightly longer.
    if (!a.floor_exempt) {
        const float rookie_plant_add = curve3(skill.habits, 0.38f, 0.0f, -0.05f);
        plant = clampf(plant + rookie_plant_add, 0.05f, 0.95f);
        const int32_t rookie_pause_add = curve3_i32(skill.habits, 180.0f, 0.0f, -20.0f);
        p_min = clampi(p_min + rookie_pause_add, 0, 700);
        p_max = clampi(std::max(p_max + rookie_pause_add, p_min + 40), 40, 800);
    }

    if (has_lobby_mod && !a.floor_exempt && std::isfinite(lobby_mod->close_in_bias_delta)) {
        const float cdelta = calm_feet ? (lobby_mod->close_in_bias_delta * 0.5f) : lobby_mod->close_in_bias_delta;
        close = clampf(close + cdelta, -0.55f, 0.70f);
    }

    out.legs.step_min_u     = clampf(s_min, 20.0f, 80.0f);
    out.legs.step_max_u     = clampf(std::max(s_max, out.legs.step_min_u + 12.0f), 32.0f, 105.0f);
    out.legs.fight_radius_u = clampf(rad, 45.0f, 125.0f);
    out.legs.pause_min_ms   = p_min;
    out.legs.pause_max_ms   = p_max;
    out.legs.plant_chance   = plant;
    out.legs.reverse_chance = clampf(rev * clampf(habits_exec, 0.55f, 1.10f), 0.15f, 0.90f);
    out.legs.close_in_bias  = clampf(close, -0.55f, 0.70f);
    out.legs.ads_strafe_speed_mult = kit.perks.has_stalker_pro ? 1.35f : 1.00f;

    const bool can_acrobat =
        !calm_feet &&
        !a.floor_exempt &&
        !(has_lobby_mod && lobby_mod->arcade_exempt) &&
        kit.role != WEAP_ROLE_LMG &&
        kit.role != WEAP_ROLE_RIOT_SHIELD &&
        kit.role != WEAP_ROLE_OFFENSIVE_LAUNCHER;
    const bool jump_gun_ok = kit.can_jump_peek || (a.id == ARCH_QUICKSCOPER && kit.is_scoped_sniper);
    const bool drop_gun_ok = kit.can_jump_peek;
    const float acrobat_skill = curve3(skill.habits, 0.10f, 0.75f, 1.15f);

    float jump_base = a.jumpshot_chance;
    if (tuning.hungry_jumpshot_boost) {
        switch (a.id) {
            case ARCH_SWEAT:       jump_base = 0.38f; break;
            case ARCH_FEMBOY:      jump_base = 0.36f; break;
            case ARCH_RUSHER:      jump_base = 0.32f; break;
            case ARCH_STREAMER:    jump_base = 0.28f; break;
            case ARCH_QUICKSCOPER: jump_base = 0.26f; break;
            case ARCH_GREMLIN:     jump_base = 0.26f; break;
            default: break;
        }
    }
    const float raw_j_scale = clampf(tuning.jumpshot_scale, 0.0f, 2.0f);
    const float j_scale = (raw_j_scale <= 0.0f)
        ? 0.0f
        : (has_lobby_mod ? damped_mult(raw_j_scale, lobby_mod->jumpshot_scale, 0.25f, 1.35f) : raw_j_scale);
    float j_cap = 0.45f;
    if (j_scale <= 0.0f) {
        j_cap = 0.0f;
    } else if (j_scale < 0.80f) {
        j_cap = 0.35f;
    } else if (j_scale > 1.05f) {
        j_cap = 0.58f;
    } else if (tuning.hungry_jumpshot_boost) {
        j_cap = 0.48f;
    }
    out.legs.jumpshot_chance = (can_acrobat && jump_gun_ok && j_scale > 0.0f)
        ? clampf(jump_base * acrobat_skill * j_scale, 0.0f, j_cap)
        : 0.0f;
    if (gremlin_active && can_acrobat && jump_gun_ok && j_scale > 0.0f) {
        const float grem_floor = tuning.hungry_jumpshot_boost ? 0.22f : 0.16f;
        out.legs.jumpshot_chance = std::max(out.legs.jumpshot_chance,
                                            clampf(grem_floor * acrobat_skill * j_scale, 0.0f, j_cap));
    }

    const float raw_d_scale = clampf(tuning.dropshot_scale, 0.0f, 2.0f);
    const float d_scale = (raw_d_scale <= 0.0f)
        ? 0.0f
        : (has_lobby_mod ? damped_mult(raw_d_scale, lobby_mod->dropshot_scale, 0.25f, 1.35f) : raw_d_scale);
    const float d_cap = (d_scale > 1.05f) ? 0.24f : 0.18f;
    out.legs.dropshot_chance = (can_acrobat && drop_gun_ok && d_scale > 0.0f)
        ? clampf(a.dropshot_chance * acrobat_skill * d_scale, 0.0f, d_cap)
        : 0.0f;

    float cplant = a.crouch_plant_chance;
    if (kit.crouch_plant_bonus) cplant = clampf(cplant + 0.20f, 0.0f, 0.90f);
    if (kit.role == WEAP_ROLE_RIOT_SHIELD) cplant = 0.95f;
    if (a.floor_exempt) cplant = a.crouch_plant_chance;
    if (has_lobby_mod && !a.floor_exempt && kit.role != WEAP_ROLE_RIOT_SHIELD &&
        std::isfinite(lobby_mod->crouch_plant_mult)) {
        cplant = clampf(cplant * clampf(lobby_mod->crouch_plant_mult, 0.45f, 1.75f), 0.0f, 0.90f);
    }
    out.legs.crouch_plant_chance = clampf(cplant * clampf(aim_exec, 0.60f, 1.10f), 0.0f, 0.95f);

    // Combat Movement Tuning Rev 4 Section 3.4A: 4-level difficulty-scaled in-fight duck & weave.
    // Default crouch_weave_level == 0 keeps all fields 0/off (100% WaW T4 & legacy bit-identical).
    const bool weave_eligible =
        (tuning.crouch_weave_level > 0u) &&
        !a.floor_exempt &&
        a.id != ARCH_CAMPER &&
        a.id != ARCH_HEAVY &&
        kit.role != WEAP_ROLE_LMG &&
        kit.role != WEAP_ROLE_RIOT_SHIELD &&
        kit.role != WEAP_ROLE_OFFENSIVE_LAUNCHER &&
        (out.legs.crouch_plant_chance < 0.55f);
    if (weave_eligible) {
        const uint8_t wlvl = (tuning.crouch_weave_level > 3u) ? 3u : tuning.crouch_weave_level;
        const float raw_wmult = (wlvl == 1u) ? 0.55f : ((wlvl >= 3u) ? 1.40f : 1.00f);
        const float wmult = has_lobby_mod
            ? damped_mult(raw_wmult, lobby_mod->crouch_weave_mult, 0.40f, 1.55f)
            : raw_wmult;
        const float h = std::isfinite(skill.habits) ? clampf(skill.habits, 0.0f, 100.0f) : 50.0f;
        if (calm_feet) {
            // Unc: calm, deliberate single contact duck (never twitchy; <= 0.10f & max_dips = 1 at ALL levels!).
            const float unc_cap =
#ifdef ARCHSTYLE_MUTANT_WEAVE_UNC_EXCEEDS_010
                0.25f;
#else
                0.10f;
#endif
            out.legs.crouch_weave_chance        = clampf(0.10f * wmult, 0.0f, unc_cap);
            out.legs.crouch_weave_hold_min_ms   = 380;
            out.legs.crouch_weave_hold_max_ms   = 500;
            out.legs.crouch_weave_delay_ms      = 60;
            out.legs.crouch_weave_max_dips      = 1u;
            out.legs.crouch_weave_sync_reversal = false;
        } else if (h > 15.0f) {
            // Piecewise anchors: Rookie(<=15)=0, Casual(30)=0.08, Regular(50)=0.22, Veteran(68)=0.36, Legend(95)=0.52.
            float base_ch = 0.0f;
            if (h <= 30.0f) {
                base_ch = 0.08f * ((h - 15.0f) / 15.0f);
            } else if (h <= 50.0f) {
                base_ch = 0.08f + 0.14f * ((h - 30.0f) / 20.0f);
            } else if (h <= 68.0f) {
                base_ch = 0.22f + 0.14f * ((h - 50.0f) / 18.0f);
            } else {
                base_ch = 0.36f + 0.16f * std::min((h - 68.0f) / 27.0f, 1.15f);
            }
            float delay_f = 0.0f;
            if (h <= 30.0f) {
                delay_f = 220.0f;
            } else if (h <= 50.0f) {
                delay_f = 220.0f - 130.0f * ((h - 30.0f) / 20.0f);
            } else if (h <= 68.0f) {
                delay_f = 90.0f - 50.0f * ((h - 50.0f) / 18.0f);
            } else if (h < 95.0f) {
                delay_f = 40.0f * (1.0f - ((h - 68.0f) / 27.0f));
            }
            const bool is_reg_plus = (h >= 42.0f);
            out.legs.crouch_weave_chance = clampf(base_ch * wmult, 0.0f, 0.68f);
            if (h < 40.0f) {
                out.legs.crouch_weave_hold_min_ms = 420;
                out.legs.crouch_weave_hold_max_ms = 600;
            } else if (h < 60.0f) {
                out.legs.crouch_weave_hold_min_ms = 400;
                out.legs.crouch_weave_hold_max_ms = 560;
            } else {
                out.legs.crouch_weave_hold_min_ms = 300;
                out.legs.crouch_weave_hold_max_ms = 460;
            }
            out.legs.crouch_weave_delay_ms      = static_cast<int16_t>(clampi(static_cast<int32_t>(std::lround(delay_f)), 0, 300));
            out.legs.crouch_weave_max_dips      = (wlvl == 1u || !is_reg_plus) ? 1u : 2u;
            out.legs.crouch_weave_sync_reversal = is_reg_plus;
        }
    }

    out.legs.bolt_weave_enabled     = a.allow_bolt_weave && kit.bolt_weave_capable && !calm_feet;
    out.legs.peek_pop_tuck_enabled  = a.allow_peek_pop_tuck && kit.peek_pop_tuck_capable;
    out.legs.hipfire_stride_enabled = a.allow_hipfire_stride && kit.hipfire_stride_capable && !calm_feet;
    out.legs.hipfire_stride_max_u   = out.legs.hipfire_stride_enabled ? kHipfireStrideMaxDistU : 0.0f;

    // -------------------------------------------------------------------------
    // B. Tactical Positioning, Vantages & Sensory (replacing 0,0,0,0 leans!)
    // -------------------------------------------------------------------------
    const int32_t base_lc = curve3_i32(skill.habits, 12.0f, 50.0f, 92.0f);
    const int32_t base_cn = curve3_i32(skill.habits, 10.0f, 50.0f, 92.0f);
    int32_t base_cp = curve3_i32(skill.game_sense, 5.0f, 45.0f, 92.0f);
    int32_t base_oa = curve3_i32(skill.game_sense, 0.0f, 30.0f, 88.0f);
    if (a.posture == POSTURE_HYPER_STRAFE && !calm_feet) {
        if (base_cp > 50) base_cp = 50;
        if (base_oa > 35) base_oa = 35;
    }

#ifdef ARCHSTYLE_MUTANT_ACTUAL_BOT_FLOOR_CLAMPED
    bool apply_floor_exemption = false;
#else
    const bool apply_floor_exemption = a.floor_exempt;
#endif
    out.tact.floor_exempt = apply_floor_exemption;

    // Tier-envelope floor for normal archetypes (Actual Bot explicitly exempt so it stays comedic on every tier!).
    const int32_t tier_floor = apply_floor_exemption
        ? 0
        : curve3_i32(skill.game_sense, 0.0f, 20.0f, 55.0f);

    const auto apply_lean = [&](int32_t base_v, int8_t lean, int32_t floor_v) noexcept -> int32_t {
        const int32_t raw = base_v + static_cast<int32_t>(lean);
        if (apply_floor_exemption) {
            return clampi(raw, 0, 100);
        }
        return clampi(std::max(raw, floor_v), 0, 100);
    };

    // Unc calm_feet ensures disciplined cover & off-angle play on normal roles (Actual Bot stays exempt!).
    const bool unc_tact_boost = calm_feet && !apply_floor_exemption;
    const int8_t unc_lc_add = unc_tact_boost ? static_cast<int8_t>(std::max<int>(a.lean_lowcover, 10)) : a.lean_lowcover;
    const int8_t unc_cp_add = unc_tact_boost ? static_cast<int8_t>(std::max<int>(a.lean_covpath, 10)) : a.lean_covpath;
    const int8_t unc_oa_add = unc_tact_boost ? static_cast<int8_t>(std::max<int>(a.lean_offangle, 10)) : a.lean_offangle;

    out.tact.lowcover_0_100 = apply_lean(base_lc, unc_lc_add, tier_floor);
    out.tact.corners_0_100  = apply_lean(base_cn, a.lean_corners, tier_floor);
    out.tact.covpath_0_100  = apply_lean(base_cp, unc_cp_add, tier_floor);
    out.tact.offangle_0_100 = apply_lean(base_oa, unc_oa_add, apply_floor_exemption ? 0 : std::max(0, tier_floor - 15));

    out.tact.offangle_hold_scale       = a.offangle_hold_scale;
    int32_t vduck_hp = calm_feet ? std::max(a.vantage_duck_hp, 58) : a.vantage_duck_hp;
    if (has_lobby_mod && !a.floor_exempt && lobby_mod->vantage_duck_hp_delta != 0) {
        vduck_hp = clampi(vduck_hp + lobby_mod->vantage_duck_hp_delta, calm_feet ? 50 : 25, 80);
    }
    out.tact.vantage_duck_hp           = vduck_hp;
    out.tact.vantage_duck_hold_ms      = a.vantage_duck_hold_ms;
    out.tact.vantage_repeek_ms         = a.vantage_repeek_ms;
    out.tact.cqc_interior_vantage_only = a.cqc_interior_vantage_only;
    out.tact.angle_burn_disciplined    = (a.angle_burn_disciplined || calm_feet) && !apply_floor_exemption;
    out.tact.pre_ads_preferred         = a.pre_ads_preferred || calm_feet;
    out.tact.hipfire_native_ready      = kit.hipfire_native_ready;
    out.tact.quiet_approach_stealth    =
        !apply_floor_exemption &&
        (a.quiet_approach_stealth || calm_feet || kit.perks.is_silenced || kit.perks.has_dead_silence);

    if (!kit.window_eligible) {
        out.tact.max_window_range_u = 0.0f;
    } else if (a.cqc_interior_vantage_only) {
        out.tact.max_window_range_u = std::min(kit.gun_window_range_u, kCornerRatLongSwapU);
    } else {
        out.tact.max_window_range_u = kit.gun_window_range_u;
    }

    // -------------------------------------------------------------------------
    // C. Smoke Tactics v2 (unified with Utility v2 Play 3)
    // -------------------------------------------------------------------------
    out.smoke.reaction_mode = a.smoke_mode;
    float push_p = a.smoke_push_propensity;
    if (kit.is_cqc_smoke_push_gun && a.smoke_mode == SMOKE_PUSH_THROUGH) {
        push_p += 0.18f;
    } else if (kit.is_scoped_sniper || kit.role == WEAP_ROLE_LMG) {
        push_p -= 0.30f;
    }
    if (kit.role == WEAP_ROLE_RIOT_SHIELD) {
        push_p = std::max(push_p, 0.85f);
        out.smoke.reaction_mode = SMOKE_PUSH_THROUGH;
    }
    if (calm_feet && out.smoke.reaction_mode == SMOKE_PUSH_THROUGH && kit.role != WEAP_ROLE_RIOT_SHIELD) {
        out.smoke.reaction_mode = SMOKE_HOLD_EDGE;
        push_p *= 0.45f;
    }
    if (gremlin_active) {
        push_p += 0.15f;
    }
    if (has_lobby_mod && !a.floor_exempt && std::isfinite(lobby_mod->smoke_push_delta)) {
        // Guardrail: Scoped Snipers & LMGs keep their -0.30 smoke-push guard (never boosted positive by Blitz!)
        float sd = clampf(lobby_mod->smoke_push_delta, -0.35f, 0.35f);
        if ((kit.is_scoped_sniper || kit.role == WEAP_ROLE_LMG) && sd > 0.0f) {
            sd = 0.0f;
        }
        push_p += sd;
    }
    out.smoke.push_propensity            = clampf(push_p * curve3(skill.habits, 0.70f, 1.00f, 1.08f), 0.0f, 0.95f);
    out.smoke.lane_beat_min_ms           = a.smoke_beat_min_ms;
    out.smoke.lane_beat_max_ms           = a.smoke_beat_max_ms;
    const float ovl_mult = (has_lobby_mod && std::isfinite(lobby_mod->overlook_smoke_mult))
        ? clampf(lobby_mod->overlook_smoke_mult, 0.40f, 1.75f)
        : 1.0f;
    out.smoke.overlook_smoke_eagerness   = clampf(a.overlook_smoke_eagerness * ovl_mult * curve3(skill.game_sense, 0.30f, 1.00f, 1.25f), 0.0f, 1.0f);
    out.smoke.thermal_smoke_predator     = kit.perks.has_thermal;
    out.smoke.thermal_smoke_ambush       = kit.perks.has_thermal && kit.perks.has_smoke;
    out.smoke.lmg_smoke_suppress_allowed = a.allow_lmg_smoke_suppress && kit.lmg_suppression_capable;
    out.smoke.respect_human_wingman      = true;
    out.smoke.hard_cover_invariance      = true;

    // -------------------------------------------------------------------------
    // D. Offhand & Tactical Utility v2 Doctrine
    // -------------------------------------------------------------------------
    float cook_d = a.frag_cook_delta_s;
    if (calm_feet) cook_d = std::min(cook_d, -0.10f);
    if (kit.perks.has_quickdraw_pro) cook_d -= 0.03f;
    out.offhand.frag_cook_delta_s         = clampf(cook_d, kCookDeltaMinS, kCookDeltaMaxS);
    out.offhand.far_wall_bank_weight      = clampf(a.far_wall_bank_weight * curve3(skill.game_sense, 0.25f, 1.00f, 1.15f), 0.0f, 1.0f);
    out.offhand.lethal_flush_cd_mult      = clampf(a.lethal_flush_cd_mult, 0.55f, 1.50f);
    float tac_cd = a.tac_flush_cd_mult;
    if (kit.perks.has_recon) tac_cd *= 0.85f;  // Recon info-stun eagerness
    out.offhand.tac_flush_cd_mult         = clampf(tac_cd, 0.55f, 1.50f);

    float throwback = a.frag_throwback_boldness;
#ifdef ARCHSTYLE_MUTANT_COWARD_THROWS_BACK_FRAG
    throwback = std::max(throwback, 0.50f);
#endif
    if (gremlin_active && throwback < 0.85f) {
        throwback = 0.85f;
    }
    // Note: if base archetype is strictly 0.0 (Coward/Sniper/Camper/Bot) and NOT Gremlin overlay, stays 0.0!
    out.offhand.frag_throwback_boldness   = (throwback <= 0.0f)
        ? 0.0f
        : clampf(throwback * curve3(skill.reflexes, 0.25f, 1.00f, 1.15f), 0.0f, 1.0f);
    out.offhand.cover_first_missile_evade = a.cover_first_missile_evade || calm_feet;
    out.offhand.combat_throw_window_mult  = kit.perks.has_quickdraw_pro ? 0.78f : 1.00f;
    HitmarkerFollowUp hm_play = (calm_feet && a.hitmarker_play == HM_SWING_PUSH)
        ? HM_LETHAL_FOLLOWUP
        : a.hitmarker_play;
    if (has_lobby_mod && hm_play != HM_IGNORE && lobby_mod->hitmarker_lean != 0) {
        if (lobby_mod->hitmarker_lean > 0 && !calm_feet &&
            a.id != ARCH_SNIPER && a.id != ARCH_CAMPER && a.id != ARCH_COWARD) {
            if (hm_play == HM_HOLD_CAUTIOUS) hm_play = HM_LETHAL_FOLLOWUP;
            else if (hm_play == HM_LETHAL_FOLLOWUP) hm_play = HM_SWING_PUSH;
        } else if (lobby_mod->hitmarker_lean < 0) {
            if (hm_play == HM_SWING_PUSH) hm_play = HM_LETHAL_FOLLOWUP;
            else if (hm_play == HM_LETHAL_FOLLOWUP &&
                     (a.id == ARCH_SNIPER || a.id == ARCH_CAMPER || a.id == ARCH_COWARD || a.id == ARCH_RAT)) {
                hm_play = HM_HOLD_CAUTIOUS;
            }
        }
    }
    out.offhand.hitmarker_play            = hm_play;
    out.offhand.backdoor_mine_ok          = a.backdoor_mine_ok || calm_feet;
    out.offhand.cover_trophy_ok           = a.cover_trophy_ok || calm_feet || kit.perks.has_blast_shield;
    out.offhand.ti_ambush_ok              = a.ti_ambush_ok || gremlin_active;
    out.offhand.airburst_c4_ok            = a.airburst_c4_ok && !calm_feet;
    out.offhand.chase_bait_mine_ok        = a.chase_bait_mine_ok;
    out.offhand.knife_showoff_ok          = (a.knife_showoff_ok || gremlin_active) && !calm_feet;
    out.offhand.sitrep_through_wall_gear  = kit.perks.has_sitrep;
    out.offhand.blast_shield_obj_hold     = kit.perks.has_blast_shield;
    out.offhand.stalker_mine_confidence   = kit.perks.has_stalker_pro;

    // -------------------------------------------------------------------------
    // E. Body Planner (Trigger, Swaps, Reloads, Optics, 360 Spins)
    // -------------------------------------------------------------------------
    out.body.trigger_discipline = a.trigger_discipline;
    // Single-owner skill shake_bar lives in botnav_skill_sheet.hpp (v0=1.50f -> v50=1.54f -> v100=2.35f);
    // style contributes only kit (e.g. LMG 1.35x) and archetype trigger discipline [0.75..1.25].
    const float trig_mult = 1.25f - 0.50f * (static_cast<float>(a.trigger_discipline) * 0.01f);  // [0.75..1.25]
    out.body.shake_bar_mult = clampf(kit.shake_bar_mult * trig_mult, 0.55f, 2.40f);
    out.body.semi_mult      = a.semi_mult;
    out.body.reload_mult    = a.reload_mult;

    // Difficulty v3.2 Habits-scaled kTopUpQuietMs (~300 ms Rookie -> 2800 ms Regular -> 4200 ms Legend/Unc)
    float quiet_ms = curve3(skill.habits, 300.0f, 2800.0f, 4200.0f);
    if (a.nervous_early_topup) quiet_ms *= 0.45f;
    out.body.topup_quiet_ms = clampi(static_cast<int32_t>(std::lround(quiet_ms)), 200, 5000);

    out.body.keep_sniper_close_if_ammo             = a.keep_sniper_close && kit.is_scoped_sniper;
    out.body.refuse_long_shotgun_swap_with_retreat = a.refuse_long_shotgun_swap && (kit.role == WEAP_ROLE_SHOTGUN_BUCKSHOT);
    out.body.shell_topup_snap_cancel               = a.shell_topup_snap_cancel && kit.shell_reload_capable;
    out.body.deep_cover_box_reload                 = (a.deep_cover_box_reload || calm_feet) && kit.heavy_box_reload;
    out.body.hybrid_flip_enabled                   = kit.hybrid_optic_capable;
    out.body.varzoom_step_enabled                  = kit.varzoom_capable;
    out.body.offensive_launcher_profile            = (kit.role == WEAP_ROLE_OFFENSIVE_LAUNCHER);
    out.body.riot_shield_crouch_advance            = (kit.role == WEAP_ROLE_RIOT_SHIELD);

    uint8_t spin = a.spin_360_pct;
    if (gremlin_active && spin < 30u) spin = 30u;
    if (calm_feet) spin = 0u;
    out.body.spin_360_pct = spin;
    out.body.whiskey_sway = skill.whiskey_sway;

    // -------------------------------------------------------------------------
    // F. Mode Strategies, Streaks, AA Draft & Loadout Weights
    // -------------------------------------------------------------------------
    out.mode.dom_greedy_3cap         = a.dom_greedy_3cap && !calm_feet;
    out.mode.kc_tag_scoop            = a.kc_tag_scoop;
    out.mode.kc_tag_bait             = a.kc_tag_bait;
    out.mode.infect_fortress         = a.infect_fortress;
    out.mode.infect_kiter            = a.infect_kiter && !calm_feet;
    out.mode.streak_style            = a.streak_style;
    out.mode.aa_stinger_priority     = a.aa_stinger_priority;
    out.mode.pkg_assault_w           = a.pkg_assault_w;
    out.mode.pkg_support_w           = a.pkg_support_w;
    out.mode.pkg_specialist_w        = a.pkg_specialist_w;
    out.mode.cursed_attachment_rolls = gremlin_active;

    return out;
}

// =============================================================================
// 6. Runtime Guardrail & Mechanic Predicates
// =============================================================================

// Window reach check: single float comparison against composed max_window_range_u.
inline bool can_work_window(const TacticalPosStyleSlice& tact, float target_dist_u) noexcept {
    return tact.max_window_range_u > 0.0f &&
           std::isfinite(target_dist_u) &&
           target_dist_u >= 0.0f &&
           target_dist_u <= tact.max_window_range_u;
}

// Hybrid Sight flip: Red Dot indoors/close (<550 u), ACOG down long sightlines (>850 u),
// hysteresis between 550..850 u to prevent rapid toggling.
inline bool desired_hybrid_magnified(float target_dist_u, bool currently_magnified) noexcept {
    if (!std::isfinite(target_dist_u) || target_dist_u < 0.0f) return currently_magnified;
    if (target_dist_u < kHybridRedDotMaxDistU) return false;
    if (target_dist_u > kHybridAcogMinDistU) return true;
    return currently_magnified;
}

// Variable Zoom stepping: 0 = 25 deg, 1 = 15 deg, 2 = 8 deg (with 100 u hysteresis).
inline int8_t desired_varzoom_stage(float target_dist_u, int8_t current_stage) noexcept {
    if (!std::isfinite(target_dist_u) || target_dist_u < 0.0f) return current_stage;
    if (target_dist_u < kVarZoomStage1MinDistU - 100.0f) return 0;
    if (target_dist_u > kVarZoomStage2MinDistU + 100.0f) return 2;
    if (target_dist_u >= kVarZoomStage1MinDistU + 100.0f && target_dist_u <= kVarZoomStage2MinDistU - 100.0f) {
        return 1;
    }
    return (current_stage >= 0 && current_stage <= 2) ? current_stage : 1;
}

// Pump/Bolt Peek-Pop-Tuck & Bolt-Cycle Weave guard (NEVER on empty mag, reload, or sprint-out!).
inline bool can_bolt_weave_or_peek_tuck(bool mechanic_enabled,
                                        int32_t clip_ammo,
                                        bool is_reloading,
                                        bool weapon_ready) noexcept {
    if (!mechanic_enabled) return false;
#ifdef ARCHSTYLE_MUTANT_BOLT_WEAVE_ON_EMPTY_OR_READY
    (void)clip_ammo;
    (void)is_reloading;
    (void)weapon_ready;
    return true;
#else
    return (clip_ammo > 0) && !is_reloading && !weapon_ready;
#endif
}

// Aggressive CQC Smoke Push-Through evaluation with Active Killbox / recent-death anti-lemming guard.
enum SmokePushDecision : uint8_t {
    SMOKE_DECISION_HOLD_OR_RETREAT = 0u,
    SMOKE_DECISION_PUSH_THROUGH    = 1u,
    SMOKE_DECISION_FLASH_OR_FLANK  = 2u,  // Anti-lemming veto fallback
    SMOKE_DECISION_THERMAL_HOLD    = 3u,  // Thermal Predator holds/ambushes through smoke
};

struct SmokePushContext {
    bool  close_threat_or_obj       = false;
    bool  in_active_killbox         = false;
    bool  recent_smoke_exit_death   = false;
    bool  human_wingman_aim_blocked = false;
    float roll_0_1                  = 0.50f;  // deterministic draw [0..1)
};

inline SmokePushDecision evaluate_smoke_push_through(const SmokeStyleSlice& smoke,
                                                     const SmokePushContext& ctx) noexcept {
    if (smoke.thermal_smoke_predator) {
        return SMOKE_DECISION_THERMAL_HOLD;
    }
    if (smoke.reaction_mode != SMOKE_PUSH_THROUGH || !ctx.close_threat_or_obj) {
        return SMOKE_DECISION_HOLD_OR_RETREAT;
    }
    const float roll = std::isfinite(ctx.roll_0_1) ? clampf(ctx.roll_0_1, 0.0f, 1.0f) : 1.0f;
    if (roll >= smoke.push_propensity) {
        return SMOKE_DECISION_HOLD_OR_RETREAT;
    }
#ifndef ARCHSTYLE_MUTANT_PUSH_THROUGH_NO_KILLBOX_VETO
    if (ctx.in_active_killbox || ctx.recent_smoke_exit_death) {
        return SMOKE_DECISION_FLASH_OR_FLANK;
    }
#endif
    return SMOKE_DECISION_PUSH_THROUGH;
}

// Gated Heavy LMG smoke-edge suppression (Pitfall #3 hardened: clip>=25, <=1.2s post-sight, !silenced, !S&D).
struct LmgSmokeSuppressContext {
    int32_t clip_ammo                     = 0;
    int32_t ms_since_saw_enemy_enter_smoke= -1;
    bool    is_silenced                   = false;
    bool    is_sd_mode                    = false;
};

inline bool can_lmg_suppress_smoke_edge(const SmokeStyleSlice& smoke,
                                        const LmgSmokeSuppressContext& ctx) noexcept {
    if (!smoke.lmg_smoke_suppress_allowed) return false;
#ifdef ARCHSTYLE_MUTANT_LMG_SUPPRESS_IGNORES_GATES
    (void)ctx;
    return true;
#else
    return (ctx.clip_ammo >= kLmgSmokeMinClipAmmo) &&
           (ctx.ms_since_saw_enemy_enter_smoke >= 0) &&
           (ctx.ms_since_saw_enemy_enter_smoke <= kLmgSmokeMaxSightAgeMs) &&
           !ctx.is_silenced &&
           !ctx.is_sd_mode;
#endif
}

// Role-Preserving Weapon Swap Vetoes (Quickscoper & Corner Rat).
enum SwapDecision : uint8_t {
    SWAP_ALLOW_NORMAL          = 0u,  // Normal secondary swap rules apply
    SWAP_VETO_KEEP_PRIMARY     = 1u,  // Quickscoper <=320 u with clip_ammo > 0 keeps sniper out
    SWAP_VETO_BREAK_LOS_RETREAT= 2u,  // Corner Rat past shotgun reach refuses pistol poke AND breaks LOS / smokes
};

inline SwapDecision evaluate_role_swap_veto(const BodyStyleSlice& body,
                                            float target_dist_u,
                                            int32_t clip_ammo,
                                            float shotgun_long_swap_u = kCornerRatLongSwapU) noexcept {
    if (!std::isfinite(target_dist_u) || target_dist_u < 0.0f) {
        return SWAP_ALLOW_NORMAL;
    }
    // Quickscoper close-range veto: ONLY while clip_ammo > 0 (empty mag swaps cleanly to sidearm!).
    if (body.keep_sniper_close_if_ammo && target_dist_u <= kQuickscoperCloseSwapU) {
#ifdef ARCHSTYLE_MUTANT_QUICKSCOPER_VETO_EMPTY_MAG
        (void)clip_ammo;
        return SWAP_VETO_KEEP_PRIMARY;
#else
        return (clip_ammo > 0) ? SWAP_VETO_KEEP_PRIMARY : SWAP_ALLOW_NORMAL;
#endif
    }
    // Corner Rat long-range shotgun veto: pair with immediate break-LOS retreat/smoke.
    if (body.refuse_long_shotgun_swap_with_retreat && target_dist_u > shotgun_long_swap_u) {
#ifdef ARCHSTYLE_MUTANT_RAT_NO_RETREAT_ON_VETO
        return SWAP_VETO_KEEP_PRIMARY;
#else
        return SWAP_VETO_BREAK_LOS_RETREAT;
#endif
    }
    return SWAP_ALLOW_NORMAL;
}

}  // namespace botstyle
