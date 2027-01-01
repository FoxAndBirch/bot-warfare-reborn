#pragma once
// botnav_tactical_utility.hpp -- Tactical Utility Pure C++20 Core Module
// (26-bit brain_equip_v1 equip_mask matching _bot_episode.gsc).
//
// Pure engine-free C++20, zero Windows/IW5 headers, zero heap allocations on hot path,
// pure LF, MSVC /O2 /W4 /WX /EHsc /std:c++20 and x86 /arch:SSE2 clean, float32 arithmetic.
//
// Gated behind bots_tactical_utility.
// Implements the 4 direct Brain helpers pulling skill curves via curve3:
//   1. on_ordnance_hitmarker() : 3 s window, honest Blast Shield abort, <=2.0 s gun-up slice push,
//                                methodical cooked lethal follow-up, Recon boost, dry-check clear
//   2. pick_objective_utility(): overlook-shifted Smoke (smoke-tactics unified, friendly sniper & Human
//                                Wingman no-smoke-across-aim), hard-cover Trophy drop (NEVER open-ring),
//                                post-plant traps, mode matrix, gun/oic HARD OFF gate
//   3. pick_holdout_gear()     : backdoor Claymore/Betty for Snipers/Campers/Marksmen/Heavies/Unc,
//                                tucked TI 1 zone back, covered Radar, objective/decoy Scrambler
//                                (NEVER at stealth camper's feet!), enemy TI smash/ambush
//   4. pick_combat_utility()   : Rolling Core Buddy Pop-Flash (zero doorway stop, 1.5 s Flash vs 1.0 s Stun,
//                                Hardcore FF veto, Human Wingman Stealth Rule), Killer-Spot window cooks,
//                                SitRep/StalkerPro/QuickdrawPro/Recon/EMP hooks, staggered 100-450 ms
//                                Opening Pre-Nades, Airborne Burst C4 (<400 u, Unc grounded traps only),
//                                Riot Shield counters, >=2.2 s behind-cover chase-bait mines, showoff
//                                Throwing Knives, and untouchable 12 s zone / 4 s team Flash lockouts!

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botutil {

// ---------------------------------------------------------------------------
// Exact 26-bit brain_equip_v1 equip_mask (matches _bot_episode.gsc)
// ---------------------------------------------------------------------------
constexpr uint32_t kEquipLegacyLethal       = 1u << 0;   // 1         Frag | Semtex | Knife
constexpr uint32_t kEquipLegacyTac          = 1u << 1;   // 2         Flash | Stun | EMP
constexpr uint32_t kEquipSmoke              = 1u << 2;   // 4         Smoke grenade
constexpr uint32_t kEquipLegacyMine         = 1u << 3;   // 8         Claymore | Betty
constexpr uint32_t kEquipC4                 = 1u << 4;   // 16        C4
constexpr uint32_t kEquipTrophy             = 1u << 5;   // 32        Trophy System
constexpr uint32_t kEquipTi                 = 1u << 6;   // 64        Tactical Insertion (flare_mp)
constexpr uint32_t kEquipLegacyRadarOrScram = 1u << 7;   // 128       Portable Radar | Scrambler
// Unpacked equipment identity bits (8..17)
constexpr uint32_t kEquipFrag               = 1u << 8;   // 256       Cookable Frag ONLY
constexpr uint32_t kEquipSemtex             = 1u << 9;   // 512       Sticky Semtex
constexpr uint32_t kEquipKnife              = 1u << 10;  // 1024      Throwing Knife
constexpr uint32_t kEquipFlash              = 1u << 11;  // 2048      1.5 s airburst Flashbang
constexpr uint32_t kEquipStun               = 1u << 12;  // 4096      1.0 s ground-impact Concussion
constexpr uint32_t kEquipEmp                = 1u << 13;  // 8192      Situational EMP grenade
constexpr uint32_t kEquipRadar              = 1u << 14;  // 16384     Portable Radar
constexpr uint32_t kEquipScrambler          = 1u << 15;  // 32768     Scrambler
constexpr uint32_t kEquipClaymore           = 1u << 16;  // 65536     Claymore
constexpr uint32_t kEquipBetty              = 1u << 17;  // 131072    Bouncing Betty
// Script perks & optic/muzzle bits (18..25)
constexpr uint32_t kPerkBlastShield         = 1u << 18;  // 262144    Blast Shield / Pro
constexpr uint32_t kPerkRecon               = 1u << 19;  // 524288    Recon / Pro
constexpr uint32_t kPerkStalkerPro          = 1u << 20;  // 1048576   Stalker / Pro (mine delay)
constexpr uint32_t kPerkSitRep              = 1u << 21;  // 2097152   SitRep (through-wall gear)
constexpr uint32_t kPerkQuickdrawPro        = 1u << 22;  // 4194304   Quickdraw / Pro (fast offhand)
constexpr uint32_t kPerkDeadSilence         = 1u << 23;  // 8388608   Dead Silence
constexpr uint32_t kOpticThermal            = 1u << 24;  // 16777216  EMP-checked Thermal optic
constexpr uint32_t kMuzzleSilenced          = 1u << 25;  // 33554432  Silenced current weapon

// Core constants & safety ceilings
constexpr uint8_t  kNoZone                  = 0xFFu;
constexpr uint32_t kHitmarkerWindowMs       = 3000u;     // 3 s honest hitmarker follow-through window
constexpr uint16_t kHitmarkerPushMaxWalkDs  = 20u;       // <= 2.0 s walk reach for aggressive slice push
constexpr uint32_t kZoneFlashLockoutMs      = 12000u;    // UNTOUCHABLE 12 s zone Flash/Stun lockout
constexpr uint32_t kTeamFlashLockoutMs      = 4000u;     // UNTOUCHABLE 4 s team Flash/Stun lockout
constexpr uint32_t kFlashAirburstLeadMs     = 1500u;     // MW3 Flashbang airburst fuse
constexpr uint32_t kStunImpactLeadMs        = 1000u;     // MW3 Concussion impact fuse
constexpr float    kTrophyDomeRangeU        = 240.0f;    // deploy Trophy from hard cover within dome range
constexpr float    kC4AirburstMaxDistU      = 400.0f;    // Airborne Burst C4 max range
constexpr float    kC4SelfBlastSafeMinU     = 170.0f;    // hard self-blast floor for airburst C4
constexpr uint16_t kChaseBaitMinLeadDs      = 22u;       // >= 2.2 s walk-distance lead behind hard cover!
constexpr uint32_t kOpenPreNadeMinStaggerMs = 100u;      // 100-450 ms stagger avoids 1-solve/tick collision
constexpr uint32_t kOpenPreNadeMaxStaggerMs = 450u;
constexpr int32_t  kOpenPreNadeCapModerate  = 1;         // bots_nade_tempo == 1
constexpr int32_t  kOpenPreNadeCapChaotic   = 3;         // bots_nade_tempo == 2
constexpr float    kKnifeShowoffMaxDistU    = 420.0f;

// Unified 20-archetype IDs (0..19)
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

// All 20 stock IW5 modes (matching botmode::ModeId)
enum ModeId : uint8_t {
    MODE_UNKNOWN = 0u,
    MODE_WAR     = 1u,
    MODE_DM      = 2u,
    MODE_CONF    = 3u,
    MODE_DOM     = 4u,
    MODE_SD      = 5u,
    MODE_CTF     = 6u,
    MODE_ONEFLAG = 7u,
    MODE_KOTH    = 8u,
    MODE_SAB     = 9u,
    MODE_DD      = 10u,
    MODE_GRND    = 11u,
    MODE_TDEF    = 12u,
    MODE_GTNW    = 13u,
    MODE_ARENA   = 14u,
    MODE_VIP     = 15u,
    MODE_INFECT  = 16u,
    MODE_GUN     = 17u,
    MODE_OIC     = 18u,
    MODE_JUGG    = 19u,
    MODE_TJUGG   = 20u,
#ifdef BOTNAV_GAME_T4
    MODE_TWAR    = 21u,  // WaW (T4) War (tug-of-war)
#endif
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline float clampf(float v, float lo, float hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline Vec3f lerp3(const Vec3f& a, const Vec3f& b, float t) noexcept {
    const float u = clampf(t, 0.0f, 1.0f);
    return {a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u};
}

// Shared Difficulty v3.2 pull curve: Regular=50 is permanently anchored at v50.
inline float curve3(float skill, float v0, float v50, float v100) noexcept {
    const float s = clampf(skill, 0.0f, 100.0f);
    if (s <= 50.0f) return v0 + (v50 - v0) * (s * 0.02f);
    return v50 + (v100 - v50) * ((s - 50.0f) * 0.02f);
}

struct SkillProfile {
    float reflexes    = 50.0f;
    float aim         = 50.0f;
    float habits      = 50.0f;
    float game_sense  = 50.0f;
    float steadiness  = 50.0f;
    bool  calm_feet   = false;
    bool  never_tilts = false;
    bool  is_unc      = false;
};

inline SkillProfile skill_rookie() noexcept  { return {20.0f, 15.0f, 12.0f, 10.0f, 20.0f, false, false, false}; }
inline SkillProfile skill_regular() noexcept { return {50.0f, 50.0f, 50.0f, 50.0f, 50.0f, false, false, false}; }
inline SkillProfile skill_legend() noexcept  { return {95.0f, 92.0f, 95.0f, 95.0f, 90.0f, false, false, false}; }
inline SkillProfile skill_unc() noexcept     { return {38.0f, 75.0f, 95.0f, 95.0f, 94.0f, true,  true,  true};  }

// Hard-OFF utility gate for Gun Game & One in the Chamber
inline bool utility_mode_allowed(ModeId mode) noexcept {
#ifdef UTIL_MUTANT_ALLOWS_GUN_OIC
    (void)mode;
    return true;
#else
    return mode != MODE_GUN && mode != MODE_OIC && mode != MODE_UNKNOWN;
#endif
}

inline bool is_fixed_spawn_opening_mode(ModeId mode) noexcept {
    return mode == MODE_SD || mode == MODE_DOM || mode == MODE_DD || mode == MODE_SAB || mode == MODE_CTF
#ifdef BOTNAV_GAME_T4
           || mode == MODE_TWAR
#endif
           ;
}

inline bool is_loud_objective_mode(ModeId mode) noexcept {
    return mode == MODE_DOM || mode == MODE_KOTH || mode == MODE_GRND ||
           mode == MODE_SD || mode == MODE_DD || mode == MODE_TDEF || mode == MODE_GTNW
#ifdef BOTNAV_GAME_T4
           || mode == MODE_TWAR
#endif
           ;
}

inline bool is_aggressive_hm_arch(uint8_t a) noexcept {
    return a == ARCH_RUSHER || a == ARCH_SWEAT || a == ARCH_POINTMAN || a == ARCH_STREAMER;
}

inline bool is_methodical_hm_arch(uint8_t a) noexcept {
    return a == ARCH_DEMOLITIONIST || a == ARCH_RIFLEMAN || a == ARCH_TEAMPLAYER ||
           a == ARCH_HEAVY || a == ARCH_MARKSMAN;
}

inline bool is_holdout_mine_arch(uint8_t a, bool is_unc) noexcept {
    if (is_unc) return true;
    return a == ARCH_SNIPER || a == ARCH_CAMPER || a == ARCH_MARKSMAN || a == ARCH_HEAVY ||
           a == ARCH_RAT || a == ARCH_COWARD || a == ARCH_LURKER || a == ARCH_TEAMPLAYER;
}

inline bool is_showoff_knife_arch(uint8_t a) noexcept {
    return a == ARCH_QUICKSCOPER || a == ARCH_STREAMER || a == ARCH_RAMBO || a == ARCH_GREMLIN;
}

inline bool is_ti_ambush_arch(uint8_t a) noexcept {
    return a == ARCH_RAT || a == ARCH_GREMLIN || a == ARCH_STREAMER;
}

// ---------------------------------------------------------------------------
// Untouchable 12 s Zone / 4 s Team Flash & Stun Lockout Tracker (Zero Heap)
// ---------------------------------------------------------------------------
struct FlashLockoutState {
    std::array<uint32_t, 256> zone_last_ms{};
    std::array<uint8_t,  256> zone_has{};
    std::array<uint32_t, 4>   team_last_ms{};
    std::array<uint8_t,  4>   team_has{};

    void reset() noexcept {
        zone_last_ms.fill(0u);
        zone_has.fill(0u);
        team_last_ms.fill(0u);
        team_has.fill(0u);
    }

    bool can_throw(uint8_t target_zone, int32_t team_id, uint32_t now_ms) const noexcept {
#ifdef UTIL_MUTANT_BYPASSES_FLASH_LOCKOUT
        (void)target_zone; (void)team_id; (void)now_ms;
        return true;
#else
        if (target_zone != kNoZone && zone_has[target_zone] != 0u) {
            if ((now_ms - zone_last_ms[target_zone]) < kZoneFlashLockoutMs) {
                return false;
            }
        }
        const size_t t = static_cast<size_t>(team_id & 3);
        if (team_has[t] != 0u) {
            if ((now_ms - team_last_ms[t]) < kTeamFlashLockoutMs) {
                return false;
            }
        }
        return true;
#endif
    }

    void record(uint8_t target_zone, int32_t team_id, uint32_t now_ms) noexcept {
        if (target_zone != kNoZone) {
            zone_last_ms[target_zone] = now_ms;
            zone_has[target_zone] = 1u;
        }
        const size_t t = static_cast<size_t>(team_id & 3);
        team_last_ms[t] = now_ms;
        team_has[t] = 1u;
    }
};

// ---------------------------------------------------------------------------
// MW3 Perk & EMP Utility Hooks
// ---------------------------------------------------------------------------
struct PerkUtilityHooks {
    bool  sitrep_spot_enemy_gear     = false;  // SitRep: honest through-wall enemy Trophy/mine/TI awareness
    bool  stalker_mine_delay_conf    = false;  // Stalker Pro: rushers don't dead-stop on every Claymore
    float offhand_window_mult        = 1.0f;   // Quickdraw Pro: ~0.55x tighter combat throw window
    float recon_info_stun_bonus      = 0.0f;   // Recon: values info stuns / splash checks higher
    bool  emp_visible_turret_only    = false;  // unpacked kEquipEmp: visible Sentry/IMS only, zero wall-EMP
};

inline PerkUtilityHooks eval_perk_hooks(uint32_t equip_mask) noexcept {
    PerkUtilityHooks h{};
    h.sitrep_spot_enemy_gear  = (equip_mask & kPerkSitRep) != 0u;
    h.stalker_mine_delay_conf = (equip_mask & kPerkStalkerPro) != 0u;
    h.offhand_window_mult     = ((equip_mask & kPerkQuickdrawPro) != 0u) ? 0.55f : 1.0f;
    h.recon_info_stun_bonus   = ((equip_mask & kPerkRecon) != 0u) ? 0.35f : 0.0f;
    h.emp_visible_turret_only = (equip_mask & kEquipEmp) != 0u;
    return h;
}

// ---------------------------------------------------------------------------
// Helper 1: on_ordnance_hitmarker() — Play 1 Honest Hitmarker "1-2 Punch"
// ---------------------------------------------------------------------------
enum HitmarkerAction : uint8_t {
    HM_NONE               = 0u,
    HM_DRY_CLEAR          = 1u,  // 0 hitmarkers -> lower room caution & advance cleanly
    HM_ABORT_BLAST_SHIELD = 2u,  // Blast Shield icon flashed -> abort blind rush & save Frag!
    HM_SWING_SLICE_PUSH   = 3u,  // aggressive <=2.0 s reach -> gun-up corner slice push
    HM_LETHAL_FOLLOWUP    = 4u,  // methodical/explosive -> cooked Frag / Semtex / C4 onto hit spot
};

struct HitmarkerInput {
    bool         enabled          = false;
    ModeId       mode             = MODE_DOM;
    uint32_t     equip_mask       = 0u;
    uint8_t      archetype_id     = ARCH_RIFLEMAN;
    SkillProfile skill{};
    bool         got_hitmarker    = false;  // honest hitmarker only (ZERO victim coords!)
    bool         hit_blast_shield = false;  // honest MW3 Blast Shield hitmarker icon
    bool         was_tactical     = true;   // Flash / Stun / EMP splash
    uint32_t     hit_age_ms       = 0u;     // must be <= 3000 ms
    uint16_t     walk_time_ds     = 15u;    // walkable time to hit point X (20 ds = 2.0 s)
    Vec3f        hit_point{};               // where OUR grenade detonated (honest!)
    int8_t       lobby_hitmarker_lean = 0;  // 0=by arch, +1=favor HM_SWING_SLICE_PUSH, -1=favor HM_LETHAL_FOLLOWUP/cautious
    bool         play_nade            = true;  // bots_play_nade (gates Frag/Semtex followup)
    int          mine_tempo           = 2;     // bots_mine_tempo (0=off, 1..3; gates C4 followup)
};

struct HitmarkerOut {
    HitmarkerAction action              = HM_NONE;
    uint32_t        followup_item_bit   = 0u;     // kEquipFrag / kEquipSemtex / kEquipC4
    bool            gun_up_slice        = false;  // never blind sprint!
    bool            cook_frag           = false;
    bool            recon_painted_team  = false;
    float           room_caution_delta  = 0.0f;
    Vec3f           target_pos{};
};

inline HitmarkerOut on_ordnance_hitmarker(const HitmarkerInput& in) noexcept {
    HitmarkerOut out{};
#ifndef UTIL_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    if (!utility_mode_allowed(in.mode)) return out;
    if (in.hit_age_ms > kHitmarkerWindowMs) return out;

    const float iq = curve3(in.skill.game_sense, 0.10f, 0.60f, 0.96f);

    // Dry check (0 hitmarkers): reduce room caution so bot advances cleanly
    if (!in.got_hitmarker) {
        if (iq >= 0.35f) {
            out.action = HM_DRY_CLEAR;
            out.room_caution_delta = -0.25f;
        }
        return out;
    }

    out.target_pos = in.hit_point;
    out.recon_painted_team = (in.equip_mask & kPerkRecon) != 0u;

    // Honest Blast Shield Guardrail: Regular/Legend/Unc see Blast Shield icon & abort blind rush / Frag waste!
#ifndef UTIL_MUTANT_IGNORES_BLAST_SHIELD
    if (in.hit_blast_shield && iq >= 0.30f) {
        out.action = HM_ABORT_BLAST_SHIELD;
        out.gun_up_slice = true;  // hold cover / slice carefully instead of rushing
        return out;
    }
#endif

    // Rookie rarely executes coordinated hitmarker 1-2 follow-ups
    if (iq < 0.30f) {
        return out;
    }

    // Aggressive archetypes (or Blitz/PK +1 lean on non-sniper/camper/coward) within <= 2.0 s walk reach -> gun-up corner slice push!
    const bool close_reach = (in.walk_time_ds <= kHitmarkerPushMaxWalkDs);
    const bool lean_push_ok = (in.lobby_hitmarker_lean > 0) &&
                              (in.archetype_id != ARCH_SNIPER && in.archetype_id != ARCH_CAMPER &&
                               in.archetype_id != ARCH_COWARD && in.archetype_id != ARCH_ACTUAL_BOT);
    const bool lean_cautious = (in.lobby_hitmarker_lean < 0);
    if (!lean_cautious && (is_aggressive_hm_arch(in.archetype_id) || lean_push_ok) && close_reach && !in.skill.calm_feet) {
        out.action = HM_SWING_SLICE_PUSH;
        out.gun_up_slice = true;
        return out;
    }

    // Methodical / explosive archetypes / Unc (or Tactical/Fortress -1 lean or out-of-push-reach) -> Lethal Follow-Up!
    const bool allow_nade_hm = in.play_nade;
    const bool allow_c4_hm   = (in.mine_tempo > 0);
    const uint32_t lethal_bit = (allow_nade_hm && (in.equip_mask & kEquipFrag) != 0u)   ? kEquipFrag
                              : (allow_nade_hm && (in.equip_mask & kEquipSemtex) != 0u) ? kEquipSemtex
                              : (allow_c4_hm   && (in.equip_mask & kEquipC4) != 0u)     ? kEquipC4
                                                                                         : 0u;
    if (lethal_bit != 0u && (lean_cautious || is_methodical_hm_arch(in.archetype_id) || in.skill.is_unc || !close_reach)) {
        out.action = HM_LETHAL_FOLLOWUP;
        out.followup_item_bit = lethal_bit;
        out.cook_frag = (lethal_bit == kEquipFrag) && (curve3(in.skill.aim, 0.10f, 0.65f, 0.95f) >= 0.50f);
        return out;
    }

    // Fallback: close-reach non-methodical bot with no lethal still slices gun-up
    if (close_reach && in.was_tactical) {
        out.action = HM_SWING_SLICE_PUSH;
        out.gun_up_slice = true;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Helper 2: pick_objective_utility() — Play 2 + Play 3 + Mode Matrix
// ---------------------------------------------------------------------------
enum ObjUtilAction : uint8_t {
    OBJ_UTIL_NONE                 = 0u,
    OBJ_UTIL_COVER_TROPHY         = 1u,  // hard-cover Trophy at dome edge (NEVER open flag ring!)
    OBJ_UTIL_OVERLOOK_SMOKE       = 2u,  // smoke shifted toward enemy overlook (unified w/ smoke-v2)
    OBJ_UTIL_SMOKE_THERMAL_AMBUSH = 3u,  // Thermal + Smoke synergy hold through cloud
    OBJ_UTIL_POST_PLANT_TRAP      = 4u,  // C4 / Claymore / Betty guarding bomb / flag / room
    OBJ_UTIL_ANTI_JUGG_ORDNANCE   = 5u,  // Stun / Semtex stick / C4 vs enemy Juggernaut
};

struct ObjectiveUtilInput {
    bool         enabled                      = false;
    ModeId       mode                         = MODE_DOM;
    uint32_t     equip_mask                   = 0u;
    uint8_t      archetype_id                 = ARCH_RIFLEMAN;
    SkillProfile skill{};
    bool         is_kc_dogtag                 = false;  // NO dog-tag smoke/stun spam in KC!
    bool         smoke_tactics_enabled        = true;   // unified bots_smoke_tactics owner
    bool         in_hard_cover                = false;  // REQUIRED for Trophy drop!
    float        dist_to_obj_u                = 150.0f;
    bool         has_enemy_overlook           = false;
    Vec3f        obj_pos{};
    Vec3f        enemy_overlook_pos{};
    bool         friendly_sniper_watching     = false;  // preserve friendly sniper sightlines!
    bool         human_aiming_across_lane     = false;  // Human Wingman no-smoke-across-aim!
    bool         human_stealth_near           = false;  // Human Wingman Stealth Rule!
    bool         is_post_plant_or_defend      = false;
    bool         target_is_enemy_jugg         = false;
    // Lobby Chemistry v2 holdout/trophy priority mult (neutral 1.0f; Blitz 0.50-0.60, Tac/Fortress 1.45-1.60)
    float        lobby_holdout_gear_priority_mult = 1.0f;
    float        gear_priority_roll_01            = 0.0f;  // 0.0f = legacy always-accept; >0 applies probabilistic gating
    // Lobby Chemistry v2 overlook-smoke eagerness mult (neutral 1.0f; Blitz 0.65, PK 0.60, Tac 1.50, Fortress 1.45)
    float        lobby_overlook_smoke_mult        = 1.0f;
    float        overlook_smoke_roll_01           = 0.0f;  // 0.0f = legacy always-accept; >0 applies probabilistic gating
    // Independent tempo controls: mines/C4 decoupled from bots_play_nade!
    bool         play_nade                        = true;
    int32_t      mine_tempo                       = 2;     // 0=off, 1=low, 2=normal, 3=heavy
};

struct ObjectiveUtilOut {
    ObjUtilAction action           = OBJ_UTIL_NONE;
    uint32_t      item_bit         = 0u;
    Vec3f         smoke_target_pos{};
    float         overlook_shift_t = 0.0f;
    float         priority_mult    = 1.0f;
};

inline ObjectiveUtilOut pick_objective_utility(const ObjectiveUtilInput& in) noexcept {
    ObjectiveUtilOut out{};
#ifndef UTIL_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    if (!utility_mode_allowed(in.mode)) return out;
    if (in.mode == MODE_CONF && in.is_kc_dogtag) return out;  // Zero KC dog-tag utility spam

    const float iq = curve3(in.skill.game_sense, 0.15f, 0.62f, 0.96f);

    // 1. Juggernaut / Team Juggernaut anti-Jugg counterplay (Stun -> Semtex -> C4!)
    if ((in.mode == MODE_JUGG || in.mode == MODE_TJUGG) && in.target_is_enemy_jugg) {
        if (in.play_nade && (in.equip_mask & kEquipSemtex) != 0u) {
            out.action = OBJ_UTIL_ANTI_JUGG_ORDNANCE;
            out.item_bit = kEquipSemtex;
            return out;
        }
        if (in.play_nade && (in.equip_mask & kEquipStun) != 0u) {
            out.action = OBJ_UTIL_ANTI_JUGG_ORDNANCE;
            out.item_bit = kEquipStun;
            return out;
        }
        if (in.mine_tempo > 0 && (in.equip_mask & kEquipC4) != 0u) {
            out.action = OBJ_UTIL_ANTI_JUGG_ORDNANCE;
            out.item_bit = kEquipC4;
            return out;
        }
    }

    // 2. Hard-Cover Trophy System (Competence Floor: NEVER drop standing exposed in open flag ring!)
    const float gear_mult = std::isfinite(in.lobby_holdout_gear_priority_mult)
        ? clampf(in.lobby_holdout_gear_priority_mult, 0.25f, 2.0f)
        : 1.0f;
    const bool gear_roll_ok = !(in.gear_priority_roll_01 > 0.0f &&
                                in.gear_priority_roll_01 >= clampf(0.70f * gear_mult, 0.15f, 1.0f));
    const bool wants_trophy_mode = is_loud_objective_mode(in.mode) || in.mode == MODE_TJUGG || in.mode == MODE_INFECT;
    if (wants_trophy_mode && (in.equip_mask & kEquipTrophy) != 0u && in.dist_to_obj_u <= kTrophyDomeRangeU && gear_roll_ok) {
#ifdef UTIL_MUTANT_OPEN_RING_TROPHY
        out.action = OBJ_UTIL_COVER_TROPHY;
        out.item_bit = kEquipTrophy;
        out.priority_mult = gear_mult;
        return out;
#else
        if (in.in_hard_cover) {
            out.action = OBJ_UTIL_COVER_TROPHY;
            out.item_bit = kEquipTrophy;
            out.priority_mult = gear_mult;
            return out;
        }
#endif
    }

    // 3. Overlook-Shifted Smoke & Smoke+Thermal Trap (unified inside smoke-v2!)
    const bool smoke_allowed_human =
#ifdef UTIL_MUTANT_SMOKES_HUMAN_AIM
        true;
#else
        !in.human_aiming_across_lane && !in.human_stealth_near;
#endif
    const float smoke_mult = std::isfinite(in.lobby_overlook_smoke_mult)
        ? clampf(in.lobby_overlook_smoke_mult, 0.25f, 2.0f)
        : 1.0f;
    const bool smoke_roll_ok = !(in.overlook_smoke_roll_01 > 0.0f &&
                                 in.overlook_smoke_roll_01 >= clampf(0.65f * smoke_mult, 0.15f, 1.0f));
    if (in.play_nade && in.smoke_tactics_enabled && (in.equip_mask & kEquipSmoke) != 0u &&
        smoke_allowed_human && !in.friendly_sniper_watching && in.has_enemy_overlook && smoke_roll_ok) {
        const float shift_t = curve3(in.skill.game_sense, 0.0f, 0.55f, 0.72f);
        out.overlook_shift_t = shift_t;
        out.smoke_target_pos = lerp3(in.obj_pos, in.enemy_overlook_pos, shift_t);
        out.item_bit = kEquipSmoke;
        out.priority_mult = smoke_mult;
        if ((in.equip_mask & kOpticThermal) != 0u && iq >= 0.45f) {
            out.action = OBJ_UTIL_SMOKE_THERMAL_AMBUSH;
        } else {
            out.action = OBJ_UTIL_OVERLOOK_SMOKE;
        }
        return out;
    }

    // 4. Post-Plant / Objective Defend Traps (C4 / Claymore / Betty; governed by mine_tempo)
    if (in.mine_tempo > 0 && in.is_post_plant_or_defend && iq >= 0.35f) {
        const uint32_t trap = ((in.equip_mask & kEquipC4) != 0u)       ? kEquipC4
                            : ((in.equip_mask & kEquipClaymore) != 0u) ? kEquipClaymore
                            : ((in.equip_mask & kEquipBetty) != 0u)    ? kEquipBetty
                                                                       : 0u;
        if (trap != 0u) {
            out.action = OBJ_UTIL_POST_PLANT_TRAP;
            out.item_bit = trap;
            return out;
        }
    }

    return out;
}

// ---------------------------------------------------------------------------
// Helper 3: pick_holdout_gear() — Play 2 Smart Deployables (Zero Blind Timers!)
// ---------------------------------------------------------------------------
enum HoldoutGearAction : uint8_t {
    HOLD_NONE                = 0u,
    HOLD_SMASH_ENEMY_TI      = 1u,  // immediate destruction of spotted glowing enemy TI!
    HOLD_ENEMY_TI_AMBUSH_2S  = 2u,  // safe 2 s trap/ambush wait by Rat/Gremlin/Streamer
    HOLD_BACKDOOR_MINE       = 3u,  // Claymore/Betty on holdout stairs/backdoor (Snipers/Campers/Unc!)
    HOLD_TUCKED_TI           = 4u,  // behind cover 1 zone back (never spawn, never open lane!)
    HOLD_COVERED_RADAR       = 5u,  // covered Portable Radar beside contested room/flank
    HOLD_OBJ_OR_DECOY_SCRAM  = 6u,  // Scrambler on loud multi-room objective or adjacent decoy ONLY!
};

struct HoldoutGearInput {
    bool         enabled                 = false;
    ModeId       mode                    = MODE_DOM;
    uint32_t     equip_mask              = 0u;
    uint8_t      archetype_id            = ARCH_SNIPER;
    SkillProfile skill{};
    bool         enemy_visible           = false;
    bool         in_hard_cover           = true;
    // Enemy TI counterplay
    bool         enemy_ti_spotted        = false;
    bool         enemy_ti_safe_ambush    = false;
    // Holdout / placement geometry
    bool         at_backdoor_choke       = false;
    bool         in_spawn_zone           = false;
    bool         one_zone_back_from_fight= false;
    bool         in_enemy_sightline      = false;
    bool         near_contested_flank    = false;
    // Scrambler safety flags
    bool         is_stealth_camper_spot  = false;
    bool         is_adjacent_decoy_room  = false;
    bool         in_loud_multiroom_obj   = false;
    // Lobby Chemistry v2 holdout mine/trophy priority mult (neutral 1.0f; Blitz 0.50-0.60, Tac/Fortress 1.45-1.60)
    float        lobby_holdout_gear_priority_mult = 1.0f;
    float        gear_priority_roll_01            = 0.0f;  // 0.0f = legacy always-accept; >0 applies probabilistic gating
    // Independent mine tempo & IW5 mine_tempo_v2 archetype expansion (false on T4 for bit-invariance)
    int32_t      mine_tempo                       = 2;     // 0=off, 1=low, 2=normal, 3=heavy
    bool         iw5_mine_tempo_v2                = false;
};

struct HoldoutGearOut {
    HoldoutGearAction action        = HOLD_NONE;
    uint32_t          item_bit      = 0u;
    float             priority_mult = 1.0f;
};

inline HoldoutGearOut pick_holdout_gear(const HoldoutGearInput& in) noexcept {
    HoldoutGearOut out{};
#ifndef UTIL_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    if (!utility_mode_allowed(in.mode)) return out;

    const float iq = curve3(in.skill.game_sense, 0.15f, 0.60f, 0.95f);

    // 1. Enemy TI flare counterplay (highest priority! Huge in Infected & HQ/Dom!)
    if (in.enemy_ti_spotted) {
        if (in.mode != MODE_INFECT && in.enemy_ti_safe_ambush &&
            is_ti_ambush_arch(in.archetype_id) && iq >= 0.55f) {
            out.action = HOLD_ENEMY_TI_AMBUSH_2S;
        } else {
            out.action = HOLD_SMASH_ENEMY_TI;
        }
        return out;
    }

    if (in.enemy_visible) return out;

    // 2. Backdoor Claymore / Bouncing Betty (unlocked for Snipers, Campers, Marksmen, Heavies, Unc!)
    const float gear_mult = std::isfinite(in.lobby_holdout_gear_priority_mult)
        ? clampf(in.lobby_holdout_gear_priority_mult, 0.25f, 2.0f)
        : 1.0f;
    const bool gear_roll_ok = !(in.gear_priority_roll_01 > 0.0f &&
                                in.gear_priority_roll_01 >= clampf(0.70f * gear_mult, 0.15f, 1.0f));
    const uint32_t mine_bit = ((in.equip_mask & kEquipClaymore) != 0u) ? kEquipClaymore
                            : ((in.equip_mask & kEquipBetty) != 0u)    ? kEquipBetty
                                                                       : 0u;
    if (in.mine_tempo > 0 && mine_bit != 0u && in.at_backdoor_choke && gear_roll_ok &&
        (in.iw5_mine_tempo_v2 || is_holdout_mine_arch(in.archetype_id, in.skill.is_unc))) {
        out.action = HOLD_BACKDOOR_MINE;
        out.item_bit = mine_bit;
        out.priority_mult = gear_mult;
        return out;
    }

    // 3. Tucked Tactical Insertion (strictly behind solid cover, 1 zone back, NEVER spawn / open lane!)
    if ((in.equip_mask & kEquipTi) != 0u && in.in_hard_cover &&
        !in.in_spawn_zone && in.one_zone_back_from_fight && !in.in_enemy_sightline) {
        out.action = HOLD_TUCKED_TI;
        out.item_bit = kEquipTi;
        return out;
    }

    // 4. Covered Portable Radar beside contested room / objective flank
    if ((in.equip_mask & kEquipRadar) != 0u && in.in_hard_cover && in.near_contested_flank) {
        out.action = HOLD_COVERED_RADAR;
        out.item_bit = kEquipRadar;
        return out;
    }

    // 5. Scrambler — NEVER at a stealth camper's feet! Loud multi-room objective or decoy room ONLY!
    if ((in.equip_mask & kEquipScrambler) != 0u) {
#ifdef UTIL_MUTANT_SCRAMBLER_AT_CAMPER_FEET
        out.action = HOLD_OBJ_OR_DECOY_SCRAM;
        out.item_bit = kEquipScrambler;
        return out;
#else
        if (in.is_stealth_camper_spot && !in.in_loud_multiroom_obj) {
            return out;  // NEVER turn a stealth camper into a 20m static megaphone!
        }
        if ((in.in_loud_multiroom_obj && is_loud_objective_mode(in.mode)) || in.is_adjacent_decoy_room) {
            out.action = HOLD_OBJ_OR_DECOY_SCRAM;
            out.item_bit = kEquipScrambler;
            return out;
        }
#endif
    }

    return out;
}

// ---------------------------------------------------------------------------
// Helper 4: pick_combat_utility() — Plays 4, 5, 6 (Pop-Flash, Cooks, C4, Shield, Bait, Knife)
// ---------------------------------------------------------------------------
enum CombatUtilAction : uint8_t {
    COMBAT_NONE                 = 0u,
    COMBAT_ROLLING_POP_FLASH    = 1u,  // Core zero-stop rolling Buddy pop-flash (1.5s Flash / 1.0s Stun)
    COMBAT_OPENING_PRE_NADE     = 2u,  // staggered 100-450 ms round-start pre-nade (capped 1 / 3)
    COMBAT_KILLER_SPOT_COOK     = 3u,  // cooked window Frag / threaded Semtex on repeat camper
    COMBAT_RIOT_SHIELD_COUNTER  = 4u,  // Semtex stick / Stun+flank / C4-behind Riot Shield
    COMBAT_AIRBURST_C4          = 5u,  // <400 u over-cover airburst C4 (Unc grounded only)
    COMBAT_CHASE_BAIT_MINE      = 6u,  // >=2.2 s behind-cover retreating blind-corner Betty/Claymore
    COMBAT_SHOWOFF_KNIFE        = 7u,  // unpacked Throwing Knife finisher / out-of-ammo panic save
    COMBAT_EMP_VISIBLE_TURRET   = 8u,  // situational unpacked EMP vs visible Sentry/IMS only
};

struct CombatUtilInput {
    bool         enabled                  = false;
    ModeId       mode                     = MODE_DOM;
    int32_t      nade_tempo               = 1;      // 0=off, 1=moderate (cap 1), 2=chaotic (cap 3)
    uint32_t     equip_mask               = 0u;
    uint8_t      archetype_id             = ARCH_SWEAT;
    uint8_t      bot_slot                 = 0u;
    int32_t      bot_team                 = 2;
    uint8_t      target_zone              = 1u;
    uint32_t     now_ms                   = 10000u;
    bool         hardcore                 = false;
    SkillProfile skill{};
    // Human Wingman stealth rule
    bool         human_stealth_near       = false;
    // Rolling Buddy Pop-Flash context
    bool         is_buddy_support         = false;
    bool         entry_approaching_room   = false;
    bool         entry_in_blast_cone      = false;  // checked strictly in Hardcore!
    // Opening Pre-Nade context
    bool         is_opening_round         = false;
    bool         opening_lockout_active   = false;
    int32_t      team_opening_throws_used = 0;
    // Combat target context
    bool         target_has_riot_shield   = false;
    bool         target_is_killer_window  = false;
    bool         target_behind_low_cover  = false;
    float        dist_to_target_u         = 300.0f;
    bool         friendly_in_blast_cone   = false;
    float        airburst_rate_dial       = 1.0f;   // tunable airburst rate dial [0..1]
    // Chase-bait mine context
    bool         retreating_hurt          = false;
    bool         behind_hard_cover        = false;
    uint16_t     chaser_walk_lead_ds      = 0u;     // MUST be >= 22 ds (2.2 s) behind cover!
    // Throwing knife / EMP context
    bool         out_of_ammo              = false;
    bool         target_stunned_or_unaware= false;
    bool         visible_enemy_turret     = false;
    // Lobby Chemistry v2 opening pre-nade cap delta (strictly 0 when nade_tempo == 0 || !play_nade!)
    bool         play_nade                       = true;
    int32_t      lobby_opening_prenade_cap_delta = 0;      // 0=neutral, +1=Blitz/PK/Siege Blitz
    // Independent Mines & C4 tempo (0=off, 1=low, 2=normal, 3=heavy; decoupled from play_nade/nade_tempo!)
    int32_t      mine_tempo                      = 2;
    float        airburst_roll_01                = 0.0f;   // 0.0f = legacy always-accept; >0 applies mine_tempo gating
};

struct CombatUtilOut {
    CombatUtilAction action                  = COMBAT_NONE;
    uint32_t         item_bit                = 0u;
    bool             entry_must_stop_doorway = false;  // ALWAYS false in Core rolling pop-flash!
    uint32_t         fuse_lead_ms            = 0u;     // 1500 ms Flash vs 1000 ms Stun
    uint32_t         stagger_delay_ms        = 0u;     // 100-450 ms opening stagger
    bool             cook_frag               = false;
    bool             alt_detonate_midair     = false;
    bool             quickdraw_fast_window   = false;
};

inline CombatUtilOut pick_combat_utility(const CombatUtilInput& in, FlashLockoutState& lockouts) noexcept {
    CombatUtilOut out{};
#ifndef UTIL_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    if (!utility_mode_allowed(in.mode)) return out;
    const bool nade_ok = (in.nade_tempo > 0 && in.play_nade);
    const bool mine_ok = (in.mine_tempo > 0);
    if (!nade_ok && !mine_ok) return out;

    // Human Wingman Stealth Rule: NEVER throw loud flashes/nades beside a sneaking human!
#ifndef UTIL_MUTANT_BREAKS_HUMAN_STEALTH
    if (in.human_stealth_near) return out;
#endif

    const PerkUtilityHooks perks = eval_perk_hooks(in.equip_mask);
    out.quickdraw_fast_window = (perks.offhand_window_mult < 0.75f);
    const float iq = curve3(in.skill.game_sense, 0.12f, 0.60f, 0.96f);
    const float habits_iq = curve3(in.skill.habits, 0.12f, 0.60f, 0.96f);

    // 1. Situational unpacked EMP vs visible Sentry/IMS ONLY (zero through-wall EMP!)
    if (nade_ok && perks.emp_visible_turret_only && in.visible_enemy_turret) {
        out.action = COMBAT_EMP_VISIBLE_TURRET;
        out.item_bit = kEquipEmp;
        return out;
    }

    // 2. Staggered Opening Pre-Nades (fixed-spawn modes, capped 1 Moderate / 3 Chaotic + lobby delta, 100-450 ms stagger)
    if (nade_ok && in.is_opening_round && is_fixed_spawn_opening_mode(in.mode) && !in.opening_lockout_active) {
        const int32_t base_cap = (in.nade_tempo >= 2) ? kOpenPreNadeCapChaotic : kOpenPreNadeCapModerate;
        const int32_t delta = std::clamp<int32_t>(in.lobby_opening_prenade_cap_delta, -1, 2);
        const int32_t cap = std::max<int32_t>(0, base_cap + delta);
        const uint32_t pre_bit = ((in.equip_mask & kEquipFrag) != 0u)   ? kEquipFrag
                               : ((in.equip_mask & kEquipSemtex) != 0u) ? kEquipSemtex : 0u;
        if (pre_bit != 0u && in.team_opening_throws_used < cap && iq >= 0.45f) {
            out.action = COMBAT_OPENING_PRE_NADE;
            out.item_bit = pre_bit;
            out.stagger_delay_ms = kOpenPreNadeMinStaggerMs +
                ((static_cast<uint32_t>(in.bot_slot) * 53u) %
                 (kOpenPreNadeMaxStaggerMs - kOpenPreNadeMinStaggerMs + 1u));
            return out;
        }
    }

    // 3. Rolling Core Buddy Pop-Flash (zero doorway stop in Core; Hardcore FF cone check; 12s/4s lockout!)
    if (nade_ok && in.is_buddy_support && in.entry_approaching_room && iq >= 0.45f) {
        const uint32_t tac = ((in.equip_mask & kEquipStun) != 0u)  ? kEquipStun
                           : ((in.equip_mask & kEquipFlash) != 0u) ? kEquipFlash : 0u;
        const bool hc_safe = (!in.hardcore) || (!in.entry_in_blast_cone);
        if (tac != 0u && hc_safe && lockouts.can_throw(in.target_zone, in.bot_team, in.now_ms)) {
            out.action = COMBAT_ROLLING_POP_FLASH;
            out.item_bit = tac;
            out.entry_must_stop_doorway = false;  // ZERO 0.4-0.9 s doorway freeze in Core!
            out.fuse_lead_ms = (tac == kEquipFlash) ? kFlashAirburstLeadMs : kStunImpactLeadMs;
            lockouts.record(in.target_zone, in.bot_team, in.now_ms);
            return out;
        }
    }

    // 4. Riot Shield Counters (Semtex stick > Stun+flank [lockout-checked!] > C4/Frag behind shield)
    if (in.target_has_riot_shield) {
        if (nade_ok && (in.equip_mask & kEquipSemtex) != 0u) {
            out.action = COMBAT_RIOT_SHIELD_COUNTER;
            out.item_bit = kEquipSemtex;
            return out;
        }
        if (nade_ok && (in.equip_mask & kEquipStun) != 0u && lockouts.can_throw(in.target_zone, in.bot_team, in.now_ms)) {
            out.action = COMBAT_RIOT_SHIELD_COUNTER;
            out.item_bit = kEquipStun;
            out.fuse_lead_ms = kStunImpactLeadMs;
            lockouts.record(in.target_zone, in.bot_team, in.now_ms);
            return out;
        }
        if (mine_ok && (in.equip_mask & kEquipC4) != 0u && in.dist_to_target_u >= kC4SelfBlastSafeMinU &&
            in.dist_to_target_u < kC4AirburstMaxDistU) {
            out.action = COMBAT_RIOT_SHIELD_COUNTER;
            out.item_bit = kEquipC4;
            out.alt_detonate_midair = !in.skill.calm_feet && !in.skill.is_unc;
            return out;
        }
        if (nade_ok && (in.equip_mask & kEquipFrag) != 0u) {
            out.action = COMBAT_RIOT_SHIELD_COUNTER;
            out.item_bit = kEquipFrag;
            out.cook_frag = (iq >= 0.50f);
            return out;
        }
    }

    // 5. Killer-Spot Cooked Window Frag / Semtex Flush (Veteran / Legend / Unc!)
    if (nade_ok && in.target_is_killer_window && iq >= 0.50f) {
        if ((in.equip_mask & kEquipFrag) != 0u) {
            out.action = COMBAT_KILLER_SPOT_COOK;
            out.item_bit = kEquipFrag;
            out.cook_frag = true;
            return out;
        }
        if ((in.equip_mask & kEquipSemtex) != 0u) {
            out.action = COMBAT_KILLER_SPOT_COOK;
            out.item_bit = kEquipSemtex;
            return out;
        }
    }

    // 6. Airborne Burst C4 (<400 u over cover + alt_detonate; Unc grounded traps ONLY; governed by mine_tempo)
    if (mine_ok && (in.equip_mask & kEquipC4) != 0u && in.target_behind_low_cover &&
        in.dist_to_target_u < kC4AirburstMaxDistU && in.dist_to_target_u >= kC4SelfBlastSafeMinU &&
        !(in.hardcore && in.friendly_in_blast_cone) && in.airburst_rate_dial > 0.0f && habits_iq >= 0.35f) {
        const float tempo_chance = (in.mine_tempo >= 3) ? 1.00f
                                 : (in.mine_tempo == 2) ? 0.75f : 0.45f;
        const bool roll_ok = !(in.airburst_roll_01 > 0.0f &&
                               in.airburst_roll_01 >= clampf(tempo_chance * in.airburst_rate_dial, 0.05f, 1.0f));
#ifdef UTIL_MUTANT_UNC_DOES_JUMP_C4
        const bool unc_ok = true;
#else
        const bool unc_ok = !in.skill.calm_feet && !in.skill.is_unc;
#endif
        if (unc_ok && roll_ok) {
            out.action = COMBAT_AIRBURST_C4;
            out.item_bit = kEquipC4;
            out.alt_detonate_midair = true;
            return out;
        }
    }

    // 7. Safe Chase-Bait Mines (STRICT >= 2.2 s walk-distance lead behind hard cover; governed by mine_tempo!)
    const uint32_t bait_mine = ((in.equip_mask & kEquipBetty) != 0u)    ? kEquipBetty
                             : ((in.equip_mask & kEquipClaymore) != 0u) ? kEquipClaymore : 0u;
    if (mine_ok && bait_mine != 0u && in.retreating_hurt && iq >= 0.45f) {
#ifdef UTIL_MUTANT_UNSAFE_CHASE_BAIT
        out.action = COMBAT_CHASE_BAIT_MINE;
        out.item_bit = bait_mine;
        return out;
#else
        if (in.behind_hard_cover && in.chaser_walk_lead_ds >= kChaseBaitMinLeadDs) {
            out.action = COMBAT_CHASE_BAIT_MINE;
            out.item_bit = bait_mine;
            return out;
        }
#endif
    }

    // 8. Stylish Throwing Knives (unpacked kEquipKnife ONLY; Unc skips trick knives!)
    if (nade_ok && (in.equip_mask & kEquipKnife) != 0u && in.dist_to_target_u <= kKnifeShowoffMaxDistU) {
        if (in.out_of_ammo) {
            out.action = COMBAT_SHOWOFF_KNIFE;
            out.item_bit = kEquipKnife;
            return out;
        }
        if (in.target_stunned_or_unaware && is_showoff_knife_arch(in.archetype_id) &&
            !in.skill.calm_feet && !in.skill.is_unc && habits_iq >= 0.50f) {
            out.action = COMBAT_SHOWOFF_KNIFE;
            out.item_bit = kEquipKnife;
            return out;
        }
    }

    return out;
}

}  // namespace botutil
