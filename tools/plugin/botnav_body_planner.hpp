#pragma once
#ifndef BOTNAV_BODY_PLANNER_HPP_GUARD
#define BOTNAV_BODY_PLANNER_HPP_GUARD
// botnav_body_planner.hpp -- Stage 4A 50 ms pure engine-free C++20 Unified Body Planner
// .
//
// Runs once per 50 ms server frame in botnav.dll (zero Windows/IW5 headers, zero heap allocs
// in the hot plan_bot() path, pure LF, MSVC /O2 /W4 /WX clean).
//
// Reads Eyes admitted target/kill_tail, Belief pre-aim, Weapon Lab calibration
// & native recoil offsets, and flat GSC body_goal_v2 / body_profile_v2 inputs; runs 50 ms
// friendly-fire & launcher-safety callbacks (ZERO traces at 3 ms!); writes compact POD
// AimCurvePlan + CombatBtnCmd into BotBodySlot for 3 ms execution by botnav_aim_curve.hpp.
//
// Enforced invariants:
//   - 5-tier view priority: REMOTE_YIELD > HARD_MOVEMENT_LOCK (ladder-catch/FM_TAIL/mantle)
//     > HANDS_HARD_OVERRIDE (look_mode==2) > COMBAT_AIM > NONCOMBAT_LOOK.
//   - Frozen-3D kill_confirm_delay point never references respawned victim coordinates.
//   - Monotonic pulse_gen enforces human semi_floor_ms / bolt_min_ms cadence (no 6 ms macro-gun).
//   - kCombatBtnMask released whenever is_using_remote || hold_fire_hands || tier != COMBAT_AIM.
//   - melee_lunge_ent defaults to kEntityNumNone (0x7ff) to prevent DB3 0x421750 entity-0 lunges.

#include "bot_body_abi.hpp"
#include "botnav_aim_curve.hpp"
#include "botnav_archetype_style.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace botbody {

// Unified 20-archetype count matching botbrain::ARCH_COUNT (0..19, personality-roster-rebalance.md v2.1)
constexpr uint8_t kBodyArchetypeCount = 20u;

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct BotProfile {
    uint32_t skill_band = 3u;           // 0..7
    float    aim_time_s = 0.25f;        // difficulty aim_time (s)
    float    ads_aimspeed_multi = 0.2f; // slow aim slightly while ADS
    int32_t  shoot_after_ms = 650;      // fire tail after losing LOS on live target
    float    fov_cos = 0.5f;
    int32_t  reaction_ms = 220;         // base reaction_time (ms)
    uint32_t burst_flags = 0u;
    int32_t  semi_floor_ms = 250;       // human semi-auto floor (240 rpm @ skill 4)
    int32_t  bolt_min_ms = 900;         // bots_semi_bolt_min (900 ms conservative bolt bound)
    int32_t  aim_lead_ms = 100;         // bots_aim_lead_ms cap
    float    aim_error_deg = 0.5f;      // bots_aim_error_deg * aim_error/100
    int32_t  aim_error_blend_ms = 200;  // bots_aim_error_blend_ms
    int32_t  no_trace_look_ms = 1200;   // keep looking at last seen point
    int32_t  no_trace_ads_ms = 750;     // keep ADS after losing LOS
    int32_t  look_turn_ms = 200;        // non-combat look turn time
    float    knife_dist_sq = 128.0f * 128.0f;
    float    spring_speed = 4.0f;       // bots_aim_spring_speed
    float    spring_zeta = 0.7f;        // bots_aim_zeta
    float    spring_wmax = 0.0f;        // bots_aim_wmax (0 = uncapped)
    float    burst_cone_deg = 4.0f;     // bots_aim_burst_cone
    float    pump_cone_deg = 4.0f;      // bots_aim_pump_cone
    // v3 Step 1 expressive aim parameters (backward-compatible defaults for abi_ver=3 callers)
    float    mouse_sens = 1.0f;         // [0.55..1.50] unified swipe reach (95*sens) & wrist/arm feel
    uint8_t  archetype_id = 0u;         // 0..19 matching botbrain::ArchetypeId (0=rusher..19=femboy)
    float    pressure_01 = 0.0f;        // [0..1] agitation/startle widening overshoot or hesitant tuck
    float    confidence_01 = 0.5f;      // [0..1] tightens/loosens per-engagement Target Comfort Box
    // The skill sheet (bots_skill_sheet, off by default). With use_sheet, the planner takes
    // what depends on the level or the personality from `sheet`, not from skill_band and archetype_id.
    bool     use_sheet = false;
    botskill::Block sheet{};
    // Difficulty v3.2 profile (active when use_sheet && has_skill_v32)
    bool                     has_skill_v32 = false;
    botskill::BotSkillProfile skill_v32{};
    // Archetype & Weapon Expression v2.0 Body slice (active when use_sheet && has_style_v2)
    bool                     has_style_v2 = false;
    botstyle::BodyStyleSlice style_v2{};
};

struct PlannerConfig {
    uint32_t curve_mode = AIM_CURVE_ABCURVES_PRODMP;       // bots_aim_curve 0|1
    uint32_t combat_view_mode = COMBAT_VIEW_3MS_DEADBAND;  // bots_combat_view_mode 0|1|2
    uint32_t hip_step_stride = 4u;                         // non-ADS stride when mode==2
    float    settle_deadband_deg = 0.05f;                  // 0x4283c0 non-ADS settle hold
    float    noads_dist = 200.0f;                          // level.bots_noadsdistance (_bot.gsc:58 / botcal.py)
    float    max_shotgun_dist = 620.0f;                    // level.bots_maxshotgundistance (_bot.gsc:64 / botcal.py)
    float    max_akimbo_dist = 800.0f;                     // level.bots_maxakimbodistance
    float    launcher_safe_dist = 230.0f;                  // bots_launcher_safe (H-025)
    int32_t  launcher_settle_ms = 120;                     // bots_launcher_settle
    float    ads_midfire_dist = 0.0f;                      // bots_ads_midfire (0 = off)
    float    sway_scale = 0.6f;                            // bots_recoil_sway * 0.01
};

// v3 Step 2/4: optional Brain drive snapshot (has_brain_drives=false -> local combat fallbacks).
struct DriveSnapshot {
    bool     has_brain_drives = false;
    float    bloodlust = 0.0f;     // [0..1] post-kill momentum / chain aggression
    float    pressure = 0.0f;      // [0..1] incoming fire / low HP / rear-angle agitation
    float    leverage = 0.0f;      // [0..1] finite-lives clutch / high-stakes discipline
    float    confidence_01 = 0.5f; // [0..1] live Brain confidence / 100 (Step 4!)
    float    hunger_01 = 0.5f;     // [0..1] live Brain hunger / 100 (Step 4!)
    bool     never_tilts = false;  // Living Bots D2: Unc Steadiness >= 94 clamps pressure jitter
};

// Flat 50 ms input bundle assembled in botnav_body_glue.inl (or offline host tests)
constexpr uint32_t kAimPlanFlagCloseCombatDmg = 1u << 29;  // WS2.4: matches botoffhand::kOffhandRecoveryDmgFlag

struct PlannerIn {
    int32_t  now_ms = 0;
    bool     alive = false;
    bool     teambased = true;
    Vec3f    origin{};
    Vec3f    eye{};
    Vec3f    velocity{};
    Vec3f    viewangles{};             // live ps+0x158 (pitch, yaw, roll)
    uint32_t pm_flags = 0u;            // 0x1 prone, 0x2 crouch, 0x4 mantle, 0x8 ladder, 0x4000 sprint
    float    ads_frac = 0.0f;          // ps+0x378 [0..1]
    int32_t  clip_ammo = 30;
    bool     is_reloading = false;
    bool     weapon_ready = true;      // ps+0x240 == 0 && ps+0x24c == 0 (prevents dropped 3ms bolt/burst pulses)
    bool     has_steady_aim = false;   // specialty_bulletaccuracy -> hip2 * 1.4

    // Held weapon properties & native Weapon Lab calibration
    bool     is_full_auto = true;
    bool     is_burst = false;
    bool     is_bolt_action = false;
    bool     is_akimbo = false;
    bool     is_sniper = false;
    bool     is_shotgun = false;
    bool     is_launcher = false;
    bool     is_riotshield = false;
    uint32_t fire_btn_mask = kCombatBtnAttack;  // 0x1, 0x80000, or 0x80001 from 0x42a500
    float    cal_hip = 1.0f;
    float    cal_reach = 1.0f;
    float    cal_range = 1.0f;
    float    recoil_pitch_off = 0.0f;  // deg from native botnav_recoil_model.hpp
    float    recoil_yaw_off = 0.0f;    // deg
    bool     recoil_hold_fire = false; // from botnav::recoil::rc_hold

    // Flat GSC body_goal_v2 seam
    uint32_t goal_active = 0u;
    uint32_t look_mode = kLookModeAuto;
    Vec3f    look_pt{};
    bool     has_look_pt = false;
    uint32_t fire_policy = kFirePolicyAllowFire | kFirePolicyAllowAds | kFirePolicyAllowMelee | kFirePolicyAllowHoldBreath;
    uint32_t special_flags = 0u;

    // Movement / aerial view locks (from FastMove / BNM1)
    bool     ladder_catch_active = false;
    float    ladder_lock_pitch = 0.0f;
    float    ladder_lock_yaw = 0.0f;
    bool     fm_tail_active = false;
    //  Without a look point, keep the view (bots_view_hold). The glue only sets it while nothing else
    // turns the view, so not while the mover does. false (the default): VIEW_YIELD_REMOTE, as before.
    bool     hold_view = false;
    bool     has_corridor_look = false;
    Vec3f    corridor_look_pt{};

    // Native Eyes admitted target & frozen-3D kill_tail
    bool     has_target = false;
    bool     target_visible = false;
    int32_t  target_ent = -1;
    int32_t  target_spawn_seq = 0;
    Vec3f    target_pt{};              // G_DObjGetWorldTagPos bone
    Vec3f    target_vel{};
    float    target_dist_sq = 0.0f;
    int32_t  target_trace_ms = 0;
    int32_t  target_no_trace_ms = 0;
    // The lost-sight edge look (botnav_lost_sight.hpp): once the target has been out of
    // sight this long, the aim at its last point ends, so a soft look can take over. It can only end sooner than
    // no_trace_look_ms, and never during after-fire. -1 (the default): no_trace_look_ms alone, as before.
    int32_t  lost_hold_ms = -1;
    bool     target_degraded = false;
    bool     allow_melee_lunge = false;

    bool     kill_tail_active = false;
    Vec3f    kill_tail_pt{};           // frozen-3D point (ZERO entnum!)
    int32_t  kill_tail_until_ms = 0;

    // Native Belief pre-aim (optional)
    bool     has_belief_preaim = false;
    Vec3f    belief_preaim_pt{};

    // v3 Step 2 optics, orient/fire split, belief pre-ADS & local drive inputs
    bool          has_scope_overlay = false;
    float         ads_zoom_fov_deg = 0.0f;
    bool          target_orient_only = false;
    bool          target_fire_ready = false;
    float         belief_preaim_prob = 0.0f;         // [0..1] clamp(PreaimQuery::expected_enemies, 0, 1)
    float         post_kill_recoil_pull_deg = 0.0f;  // 0.0f = calm confirm hold on flat/single-shot
    DriveSnapshot drives{};
    int32_t       health = 100;
    int32_t       alive_allies = 0;
    int32_t       alive_enemies = 0;
    bool          finite_lives = false;
    int32_t       took_damage_ms = -100000;
    bool          damage_from_rear = false;

    // v3 Step 3 live weapon recoil / GunKick / Focus flinch (BotBodyApiV4)
    bool     recoil_v4_enabled = false;
    uint32_t weapon_seq = 0u;
    float    vk_hip_pitch_min = 0.0f;
    float    vk_hip_pitch_max = 0.0f;
    float    vk_hip_yaw_min = 0.0f;
    float    vk_hip_yaw_max = 0.0f;
    float    vk_ads_pitch_min = 0.0f;
    float    vk_ads_pitch_max = 0.0f;
    float    vk_ads_yaw_min = 0.0f;
    float    vk_ads_yaw_max = 0.0f;
    float    vk_hip_center_speed = 1200.0f;
    float    vk_ads_center_speed = 1500.0f;
    float    recoil_scale = 1.0f;
    float    clarity_mult = 1.0f;   // Iron 1.00, RDS/Holo 0.55, ACOG/HAMR 1.25, Silencer 0.80
    float    fire_time_s = 0.085f;  // 0x432db0 iFireTime * 0.001f
    float    gun_kick_pitch = 0.0f;
    float    gun_kick_yaw = 0.0f;
    float    flinch_pitch = 0.0f;
    float    flinch_roll = 0.0f;
    int32_t  flinch_time_ms = 0;

    // Impromptu Jump-Arc: mid-air ADS corner jump-peek request (0-trace, aggressive archetypes only;
    // IW5 0x42c6a0 removes airborne spread at ads_frac == 1.0). Default false preserves all existing callers!
    bool     impromptu_midair_ads = false;

    //  Step 7: air target mode (copied PlannerIn from sky gunner). Clears aim memory on
    // switch or new aircraft visit id (target_spawn_seq), skips long-range burst reset & recoil_hold_fire (air_dump),
    // requires <= 3 deg aim on first shot, and keeps recoil/ADS/aim error/FF check ON.
    bool     is_air = false;

    // Tactical Positioning v2 (bots_tact_offangle): locked Ready pre-ADS while holding an off-angle.
    bool     offangle_pre_ads = false;

    // smoke-site blind-spray on fresh heard S&D briefcase cue (default false = 0 diff)
    bool     smoke_spray_req = false;
    Vec3f    smoke_spray_pt{};

    // range-based secondary swaps & Riot Shield posture.
    // All default to false so existing callers & input_replay remain 100% backward-compatible!
    bool     is_javelin = false;           // Javelin lock-on launcher (cannot fire close -> swap <= 450 u)
    bool     has_viable_secondary = false; // Secondary exists with ammo (>0) and viable weapon class
    bool     sniper_in_cover = false;      // Sniper holds cover/nest (do not swap on 250-320 u peek)
    bool     target_reloading = false;     // Visible enemy is actively reloading / vulnerable
    bool     target_firing_at_me = false;  // Visible enemy actively engaging bot (Riot Shield crouch-advance)

    // Archetype & Weapon Expression v2.0 weapon/optics/reload/spin inputs (default false/0 = 0-diff OFF)
    bool     is_shell_reload = false;       // Segmented shell-by-shell shotgun reload
    bool     is_lmg = false;                // Belt-fed LMG (shake_bar * 1.35 + deep-cover box reload)
    bool     is_offensive_launcher = false; // RPG/SMAW/XM25/M320 anti-cover/splash (not Stinger/Javelin)
    bool     is_arcing_gl = false;          // Arcing grenade launcher (M320 / underbarrel GL/GP25/M203; ballistic arc + skip -18 u >450 u)
    bool     is_xm25 = false;               // XM25 airburst GL (0 ms settle, flat direct aim, hip/mid-ADS <=650 u, 11 deg cone <=700 u)
    float    proj_speed_ups = 0.0f;         // Live WeaponDef+0x4fc projectileSpeed u/s (0 -> IW5 GL default 1600)
    float    proj_speed_up_ups = 0.0f;      // Live WeaponDef+0x500 projectileSpeedUp u/s (0 -> IW5 GL default 120)
    bool     has_hybrid_optic = false;      // Hybrid Sight attachment equipped
    bool     hybrid_magnified = false;      // Current Hybrid state (false=Red Dot, true=ACOG)
    bool     has_varzoom = false;           // Variable Zoom sniper scope equipped
    int32_t  varzoom_stage = 0;             // Current VarZoom stage (0=25 deg, 1=15 deg, 2=8 deg)
    bool     target_unaware = false;        // Enemy not facing bot (eligible for p.spin 360 flair)
    bool     in_hard_cover = false;         // Bot currently tucked behind hard cover (LMG deep-cover reload)

    // Wave A W1 + W2 (default false = 0 effect in non-OIC / legacy callers)
    bool     oic_one_shot = false;          // One in the Chamber 1-shot discipline
    bool     melee_prepared = false;        // Prepared Joust (OIC dry / Infected / Riot Shield / sound-held corner)

    // Wasteland Pillars 3-4: GunReachCache reach, WeaponRole, longer-reach secondary & objective pin
    float    gun_window_range_u = 0.0f;      // GunReachCache reach u (0 = legacy / unknown)
    uint8_t  weapon_role = 0u;               // botstyle::WeaponRole (0=unknown, 1=SMG, 2=MP, 5=DMR, 9=Sniper...)
    bool     secondary_longer_reach = false; // viable secondary carries meaningfully higher reach than held gun
    bool     objective_pinned = false;       // actively defending/planting/defusing objective (never mute fire!)
    bool     oor_hold_fire_stalk = false;    // Option B: hold fire & ADS while stalking closer into gun range

    // Believable Shooting (behind OFF-by-default switch bots_human_gunplay_v2; all default to 0-diff OFF!)
    bool     human_gunplay_v2 = false;       // master OFF-by-default switch (false -> 100% bit-identical legacy)
    int32_t  target_bone_idx = 0;            // 0=j_spineupper, 1=j_head, 2=j_mainroot
    bool     target_head_only_peek = false;  // true when only j_head is visible over cover (j_spineupper blocked)
    bool     target_is_prone = false;        // true when target pm_flags & PMF_PRONE
    bool     target_is_crouched = false;     // true when target pm_flags & PMF_CROUCHED (halves sternum drop)
    bool     target_lower_body_clear = true; // true when mid-torso sill trace is unobstructed (blocks cover-lip drop!)
    float    flinch_view_kick_scale = 1.0f;  // engine gclient+0x584 (0.5f with Focus proficiency, 1.0f normal)
    float    ambush_initial_err_deg = 0.0f;  // one-shot hit-time ambush turn angle (>25 deg)
    float    ambush_initial_dir_yaw = 0.0f;  // signed hit-time yaw delta toward attacker
    bool     mantle_look_active = false;     // non-combat mantle facing priority (below live combat, above Tier-4/lost-sight)
    bool     is_c4death = false;             // Dead Man's Hand detonator (c4death_mp: clip=0, 400 u omnidirectional blast)
    bool     c4death_ally_in_blast = false;  // Hardcore FF-on: living teammate within 400 u of in.origin
    bool     gaze_urgent_break = false;      // GazeArbiter WS3.2: immediately break Tier-4 fixation on fresh urgent cue / switch

    // Dynamic Reloading & Low-Ammo Trigger Discipline (all default-safe = 0-diff OFF)
    int32_t  clip_size = 0;                       // live weapon max clip size (0 = unknown)
    int32_t  stock_ammo = -1;                     // live reserve stock ammo (-1 = unknown, 0 = last mag)
    int32_t  akimbo_max_hand_ammo = 0;            // max(clip_ammo_r, clip_ammo_l) when is_akimbo
    bool     target_hit_recently = false;         // dealt damage to target_ent within 500 ms (kill-finish momentum)
    bool     low_ammo_discipline_enabled = false; // master OFF-by-default switch (bots_low_ammo_discipline)
    bool     dry_swap_enabled = false;            // SWAP_PRIMARY_DRY gate (infantry true, vehicle turret false)
    bool     suppress_ads_for_sprint_cancel = false; // strips ADS & attack while 3 ms sprint-cancel pulse runs
    bool     force_ads_to_fire = false;           // T4 bazooka_mp adsFire=1: force ADS & require ads_frac>=0.999f (false=0-diff MW3)
    bool     small_point_target = false;          // Precision tiny point target (Bouncing Betty / Satchel): 0 whiff/comfort/spin/sternum, tight cone
    // Human Gaze & Natural Looking-Around (Rev 2 §2.3, §2.4, §3.3; all default-safe for T4 & legacy callers)
    bool     gaze_arbiter_active = false;         // true when bots_gaze_arbiter==1 (disables legacy look_mode==0 Belief takeover)
    bool     gaze_smooth_sweep = false;           // hold_scan beat transition (4-12 deg): mint gentle 0.35-0.55 s Tier-4 sweep
    uint8_t  pre_ads_move_mode = 2u;              // bots_pre_ads_move: 0=off, 1=corners, 2=normal (default), 3=high
    bool     moving_preads_latched = false;       // shared hysteretic moving latch (enter >=55 u/s, exit <=30 u/s, false arrived)

#ifdef BODY_MUTANT_KILLTAIL_SNAPPED_TO_RESPAWN
    // Mutant-only hook: simulates reading a respawned entity's new origin during kill_tail!
    bool     mutant_has_respawned_pos = false;
    Vec3f    mutant_respawned_pos{};
#endif
};

// 50 ms safety trace callbacks (ZERO traces ever called at 3 ms!)
struct SafetyCallbacks {
    // Returns true if a friendly player intersects the muzzle line eye -> end_pt
    bool (*friendly_in_line)(const Vec3f& eye, const Vec3f& end_pt, int bot_ent, void* user) = nullptr;
    // Returns distance from eye to first world impact along eye -> target_pt (for launcher blast guard)
    float (*launcher_hit_dist)(const Vec3f& eye, const Vec3f& target_pt, int bot_ent, void* user) = nullptr;
    void* user = nullptr;
};

// explicit secondary-swap reason codes & thresholds.
enum SecondarySwapReason : uint8_t {
    SWAP_NONE                = 0u,
    SWAP_SNIPER_CLOSE_RUSH   = 1u,  // Sniper rushed in close open combat (<= 320 u)
    SWAP_JAVELIN_CLOSE_RUSH  = 2u,  // Javelin caught in close combat (<= 450 u)
    SWAP_SHOTGUN_OUT_OF_RNG  = 3u,  // Shotgun caught > 620 u (or > effective reach) with clear sight
    SWAP_SHIELD_ENEMY_RELOAD = 4u,  // Riot Shield punishing visibly reloading / vulnerable enemy
    SWAP_LMG_EMPTY_RUSH      = 5u,  // Heavy LMG caught empty/low in CQC rush instead of 5 s box reload
    SWAP_LAUNCHER_CLOSE_RUSH = 6u,  // Offensive launcher caught inside launcher_safe_dist -> swap to gun
    SWAP_SHORT_GUN_OUT_OF_RNG = 7u, // Wasteland: short-range gun past 1.35x reach -> longer secondary
    SWAP_LAST_STAND_UNUSABLE = 8u,  // Final Stand downed with Riot Shield, non-gun launcher, or empty primary
    SWAP_PRIMARY_DRY         = 9u,  // Dry primary (clip==0) at <= 420 u with loaded viable secondary
};

constexpr float kSniperCloseRushDistU  = 320.0f;
constexpr float kJavelinCloseRushDistU = 450.0f;
constexpr float kShotgunSwapDistU      = 620.0f;
constexpr float kShieldCrouchMaxDistU  = 950.0f;
constexpr float kPrimaryDrySwapDistU   = 420.0f;

// Pure gun-dependent last-rounds threshold evaluator (Part B trigger discipline).
struct LowAmmoEval {
    bool    active = false;
    int32_t threshold = 0;
    bool    hipfire_only = false;  // true for Akimbo & buckshot shotguns (hipfire cone only)
};

inline LowAmmoEval eval_low_ammo_threshold(
    int32_t clip_ammo, int32_t clip_size, int32_t stock_ammo, int32_t akimbo_max_hand_ammo,
    uint8_t weapon_role, bool is_full_auto, bool is_burst, bool is_akimbo,
    bool is_sniper, bool is_shotgun, bool is_lmg,
    bool is_air, bool is_launcher, bool is_riotshield, bool is_c4death, bool oic_one_shot) noexcept {
    LowAmmoEval out{};
    if (is_air || is_launcher || is_riotshield || is_c4death || oic_one_shot ||
        clip_ammo <= 0 || clip_size <= 0) {
        return out;
    }

    auto clamp_i32 = [](int32_t v, int32_t lo, int32_t hi) noexcept -> int32_t {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    };

    int32_t thresh = 0;
    if (weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_SCOPED_SNIPER) || is_sniper) {
        thresh = 1;
    } else if (weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_SHOTGUN_BUCKSHOT) ||
               weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_SHOTGUN_SLUG) ||
               is_shotgun) {
        thresh = (is_full_auto && clip_size >= 8)
            ? 3
            : std::min<int32_t>(2, std::max<int32_t>(1, clip_size / 2));
        out.hipfire_only = (weapon_role != static_cast<uint8_t>(botstyle::WEAP_ROLE_SHOTGUN_SLUG));
    } else if (is_akimbo) {
        thresh = clamp_i32(clip_size / 5, 4, 8);
        out.hipfire_only = true;
    } else if (is_burst) {
        thresh = std::min<int32_t>(6, std::max<int32_t>(1, clip_size / 2));
    } else if (weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_PRIMARY_SMG) ||
               weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_MACHINE_PISTOL)) {
        thresh = clamp_i32(clip_size / 5, 5, 8);
    } else if (weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_FULL_AUTO_AR) ||
               weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_LMG) ||
               is_lmg || (is_full_auto && clip_size >= 20)) {
        thresh = clamp_i32(clip_size / 5, 4, 8);
    } else if (weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_PRECISION_DMR_BURST) ||
               weapon_role == static_cast<uint8_t>(botstyle::WEAP_ROLE_HANDGUN_AKIMBO) ||
               (!is_full_auto && clip_size <= 20)) {
        thresh = clamp_i32(clip_size / 4, 2, 4);
    } else {
        thresh = is_full_auto ? clamp_i32(clip_size / 5, 4, 8)
                              : clamp_i32(clip_size / 4, 2, 4);
    }

    // Last-mag escalation (stock_ammo == 0): +1 (<20) or +2 (>=20), capped at clip_size / 3.
    if (stock_ammo == 0) {
        const int32_t add = (clip_size < 20) ? 1 : 2;
        const int32_t cap = std::max<int32_t>(1, clip_size / 3);
        if (thresh < cap) {
            thresh = std::min<int32_t>(thresh + add, cap);
        }
    }

    out.threshold = thresh;
    if (is_akimbo) {
        int32_t hand_thresh = clamp_i32((clip_size / 2) / 3, 2, 4);
        if (stock_ammo == 0) {
            const int32_t hand_cap = std::max<int32_t>(2, (clip_size / 2) / 2);
            if (hand_thresh < hand_cap) {
                hand_thresh = std::min<int32_t>(hand_thresh + 1, hand_cap);
            }
        }
        out.active = (clip_ammo <= thresh) && (akimbo_max_hand_ammo <= hand_thresh);
    } else {
        out.active = (clip_ammo <= thresh);
    }
    return out;
}

// (native-grenades Opinion 3): exact BodyPlanner last-seen snapshot for Flush-Cover.
struct LastSeenHint {
    bool    valid = false;
    int32_t target_ent = -1;
    int32_t target_spawn_seq = 0;
    int32_t last_seen_ms = -100000;
    Vec3f   last_seen_pos{};
};

// explicit out-of-range action split (separates shotgun close/cover from SMG OOR mute).
enum OorAction : uint8_t {
    OOR_NONE                   = 0u,
    OOR_SHOTGUN_CLOSE_OR_COVER = 1u,  // Shotgun >620 u veto: always close distance or duck into cover
    OOR_SHORT_GUN_MUTE         = 2u,  // Short-range SMG/MP >1.35x (hysteresis -> <=1.08x) unengaged OOR
};

// Flat readout for body_state_v1 (aligned)
struct BodyStateOut {
    bool     ok = false;
    uint32_t goal_status = kGoalStatusIdle;
    uint32_t body_flags = 0u;
    bool     firing_now = false;
    bool     ads_now = false;
    bool     pre_ads_want = false;  // Tier 4 Belief Pre-ADS request (consumed in Step 3 BotBodyApiV4)
    int32_t  target_ent = -1;
    float    aim_err_deg = 0.0f;
    uint32_t link_kind = 0u;
    bool     want_secondary_swap = false;  // Track 2D.2: glue fires weapon swap cleanly
    uint8_t  swap_reason = SWAP_NONE;      // SecondarySwapReason (0..9)
    bool     swap_cond_pending = false;    // true while want_secondary_swap || swap_cond_since_ms >= 0
    bool     want_crouch_advance = false;  // Track 2D.2: Riot Shield crouch-advance under fire to cover feet
    // Archetype & Weapon Expression v2.0 action outputs (all false/0 when OFF)
    bool     want_break_los_retreat = false; // Corner Rat >620 u shotgun veto or unengaged short-gun OOR
    uint8_t  oor_action = OOR_NONE;          // explicit OOR_SHOTGUN_CLOSE_OR_COVER vs OOR_SHORT_GUN_MUTE
    bool     want_reload_cancel = false;     // Shell-by-shell shotgun snap-cancel on live contact
    bool     want_deep_cover_reload = false; // Heavy LMG deep-cover duck before 5 s box reload
    bool     want_hybrid_flip = false;       // Request Hybrid Sight flip (<550 u Red Dot, >850 u ACOG)
    bool     want_hybrid_magnified = false;  // Target Hybrid state when want_hybrid_flip is true
    bool     want_varzoom_step = false;      // Request Variable Zoom step (25/15/8 deg by distance)
    int32_t  target_varzoom_stage = 0;       // Target VarZoom stage (0..2)
    bool     want_underbarrel_switch = false;// Track 2D.2 Habits-scaled underbarrel switch readiness
    bool     spin_360_active = false;        // Quickscoper/Gremlin restored p.spin 360 flair active
};

struct PlannerStats {
    uint64_t plans = 0;
    uint64_t ff_blocks = 0;
    uint64_t launcher_blocks = 0;
    uint64_t semi_pulses = 0;
    uint64_t melee_pulses = 0;
    uint64_t remote_yields = 0;
    uint64_t hard_locks = 0;
    uint64_t kill_tail_plans = 0;
    uint64_t view_holds = 0;     // plans that kept the view without a look point (hold_view)
    uint64_t view_reseeds = 0;   // ... and started from the bot's real view
    uint64_t smoke_spray_plans = 0;  // blind-spray burst steps through smoke on heard briefcase cue
    uint64_t swap_requests = 0;      // Track 2D.2 secondary swap requests emitted
    uint64_t swap_primary_dry = 0;   // WS2a/2b dry-primary SWAP_PRIMARY_DRY requests emitted
    uint64_t la_disciplined_ticks = 0; // WS2a/2b ticks with Part B low-ammo trigger discipline active
    uint64_t la_antifreeze_releases = 0; // WS2a/2b 180 ms under-fire anti-freeze relaxations
    uint64_t shield_crouch_advances = 0;  // Track 2D.2 Riot Shield crouch-advance steps
};

namespace planner_detail {

inline Vec3f v3_sub(const Vec3f& a, const Vec3f& b) noexcept {
    return Vec3f{a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vec3f v3_add(const Vec3f& a, const Vec3f& b) noexcept {
    return Vec3f{a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vec3f v3_scale(const Vec3f& a, float s) noexcept {
    return Vec3f{a.x * s, a.y * s, a.z * s};
}
inline float v3_dot(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline float v3_len_sq(const Vec3f& a) noexcept { return v3_dot(a, a); }

inline Vec3f angles_to_forward(float pitch_deg, float yaw_deg) noexcept {
    const float sp = std::sin(pitch_deg * fastmove::kDeg2Rad);
    const float cp = std::cos(pitch_deg * fastmove::kDeg2Rad);
    const float sy = std::sin(yaw_deg * fastmove::kDeg2Rad);
    const float cy = std::cos(yaw_deg * fastmove::kDeg2Rad);
    return Vec3f{cp * cy, cp * sy, -sp};
}

// Exact IW5 vectortoangles: pitch > 0 looks down (-Z), yaw CCW from +X
inline void vec_to_angles(const Vec3f& d, float& out_pitch, float& out_yaw) noexcept {
    const float xy = std::sqrt(d.x * d.x + d.y * d.y);
    if (xy < 1e-5f && std::fabs(d.z) < 1e-5f) {
        out_pitch = 0.0f;
        out_yaw = 0.0f;
        return;
    }
    out_yaw = fastmove::angle_clamp_180(std::atan2(d.y, d.x) * fastmove::kRad2Deg);
    out_pitch = detail::clamp_pitch(-std::atan2(d.z, xy) * fastmove::kRad2Deg);
}

inline float cone_dot_angles(const Vec3f& target, const Vec3f& eye, float pitch_deg, float yaw_deg) noexcept {
    const Vec3f d = v3_sub(target, eye);
    const float ls = v3_len_sq(d);
    if (!(ls > 1e-6f)) return 1.0f;
    const Vec3f fwd = angles_to_forward(pitch_deg, yaw_deg);
    return v3_dot(d, fwd) / std::sqrt(ls);
}

constexpr float kLauncherGravityUps2     = 800.0f;

inline float angles_dot(float p1_deg, float y1_deg, float p2_deg, float y2_deg) noexcept {
    const Vec3f a = angles_to_forward(p1_deg, y1_deg);
    const Vec3f b = angles_to_forward(p2_deg, y2_deg);
    return v3_dot(a, b);
}

// Effective launcher self-blast safe distance:
// - 210 u for arcing GL / XM25 (capped from cfg), 230 u default for RPG/SMAW.
// - Hardcore (FF ON, 30 HP): enforce >= 260 u margin so bots never self-kill on close splash.
inline float effective_launcher_safe_dist(const PlannerConfig& cfg, const PlannerIn& in) noexcept {
    if (!(cfg.launcher_safe_dist > 0.0f)) return 0.0f;
    float safe_d = cfg.launcher_safe_dist;
    if (in.is_arcing_gl || in.is_xm25) {
        if (safe_d > 210.0f) safe_d = 210.0f;
    }
    if ((in.special_flags & (kSpecialFlagFriendlyFireOn | kSpecialFlagHardcore)) != 0u) {
        if (safe_d < 260.0f) safe_d = 260.0f;
    }
    return safe_d;
}

// Solve exact IW5 low-arc ballistic launch pitch (negative = up) for arcing grenade launchers
// under v0 = fwd(theta) * projSpeed + (0, 0, projSpeedUp) and g = 800 u/s^2.
// Strictly gated on proj_speed_ups > 1.0f so non-IW5 callers (e.g. WaW rifle grenades with
// proj_speed_ups == 0) never silently inherit MW3 GL physics.
inline bool solve_gl_ballistic_pitch(const Vec3f& eye, const Vec3f& aim_pt,
                                     float proj_speed_ups, float proj_speed_up_ups,
                                     float& out_iw5_pitch_deg) noexcept {
    if (!(proj_speed_ups > 1.0f)) return false;
    const float dx = aim_pt.x - eye.x;
    const float dy = aim_pt.y - eye.y;
    const float dz = aim_pt.z - eye.z;
    const float R = std::sqrt(dx * dx + dy * dy);
    if (!(R >= 16.0f)) return false;
    const float S = proj_speed_ups;
    const float U = proj_speed_up_ups;
    const float g = kLauncherGravityUps2;
    auto eval_z_err = [&](float theta_deg) noexcept -> float {
        const float th = theta_deg * fastmove::kDeg2Rad;
        const float cs = std::cos(th);
        const float sn = std::sin(th);
        if (!(cs > 0.1f)) return -1e9f;
        const float t = R / (S * cs);
        return (S * sn + U) * t - 0.5f * g * t * t - dz;
    };
    float lo = -65.0f;
    float hi = 42.0f;
    if (eval_z_err(hi) < 0.0f) {
        out_iw5_pitch_deg = -hi;
        return true;
    }
    if (eval_z_err(lo) > 0.0f) return false;
    for (int it = 0; it < 16; ++it) {
        const float mid = 0.5f * (lo + hi);
        if (eval_z_err(mid) < 0.0f) lo = mid;
        else hi = mid;
    }
    out_iw5_pitch_deg = detail::clamp_pitch(-0.5f * (lo + hi));
    return true;
}

// Compute barrel-ray self-blast probe endpoint along live muzzle vector (or lifted initial launch
// tangent fwd * projSpeed + (0, 0, projSpeedUp) for arcing GLs with live projSpeed > 1.0f so
// ceilings/headers are caught without affecting callers that leave proj_speed_ups == 0).
inline Vec3f launcher_muzzle_probe_end(const Vec3f& eye, float fire_view_p, float fire_view_y,
                                       bool is_arcing_gl, float proj_speed_ups,
                                       float proj_speed_up_ups, float probe_dist_u) noexcept {
    Vec3f dir = angles_to_forward(fire_view_p, fire_view_y);
    if (is_arcing_gl && proj_speed_ups > 1.0f) {
        const float S = proj_speed_ups;
        const float U = proj_speed_up_ups;
        Vec3f v{dir.x * S, dir.y * S, dir.z * S + U};
        const float vl = std::sqrt(v3_len_sq(v));
        if (vl > 1e-3f) {
            dir = Vec3f{v.x / vl, v.y / vl, v.z / vl};
        }
    }
    return Vec3f{eye.x + dir.x * probe_dist_u, eye.y + dir.y * probe_dist_u, eye.z + dir.z * probe_dist_u};
}

// Compute instantaneous angular velocity (deg/s) of a moving target relative to observer eye
inline void compute_target_ang_vel(const Vec3f& eye, const Vec3f& my_vel,
                                   const Vec3f& tgt_pt, const Vec3f& tgt_vel,
                                   float& out_vp, float& out_vy) noexcept {
    const Vec3f r = v3_sub(tgt_pt, eye);
    const Vec3f rv = v3_sub(tgt_vel, my_vel);
    const float rxy2 = r.x * r.x + r.y * r.y;
    const float r2 = rxy2 + r.z * r.z;
    if (r2 < 100.0f || rxy2 < 25.0f) {
        out_vp = 0.0f;
        out_vy = 0.0f;
        return;
    }
    // d(yaw)/dt = (rx*rvy - ry*rvx) / rxy2
    const float vy_rad = (r.x * rv.y - r.y * rv.x) / rxy2;
    const float rxy = std::sqrt(rxy2);
    const float drxy = (r.x * rv.x + r.y * rv.y) / rxy;
    // pitch = -atan2(rz, rxy) -> d(pitch)/dt = -(rxy*rvz - rz*drxy) / r2
    const float vp_rad = -(rxy * rv.z - r.z * drxy) / r2;
    out_vy = fastmove::clampf(vy_rad * fastmove::kRad2Deg, -360.0f, 360.0f);
    out_vp = fastmove::clampf(vp_rad * fastmove::kRad2Deg, -240.0f, 240.0f);
}

inline uint32_t xorshift32(uint32_t& s) noexcept {
    uint32_t x = (s != 0u) ? s : 0xA5A55A5Au;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s = x;
    return x;
}

inline float rand_unit(uint32_t& s) noexcept {
    return static_cast<float>(xorshift32(s) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

// v3 Step 1: 4 killcam-proof expressions + mouse_sens + per-engagement Target Comfort Box.
// Must be latched ONCE per plan_seq (never re-rolled every 50 ms!).
enum AimExpressionKind : uint8_t {
    EXPR_LOCK_IN       = 0u,
    EXPR_OVERSHOOT     = 1u,
    EXPR_UNDERSHOOT    = 2u,
    EXPR_MOUSEPAD_LIFT = 3u,
};

// True IW5 ADS magnification sensitivity multiplier: tan(fov/2) / tan(40 deg) clamped [0.10, 1.0].
// ~1.0 hipfire (80 deg), ~0.62 RDS (55 deg), ~0.157 sniper (15 deg), 0.10 varzoom (8 deg).
inline float ads_zoom_sens_scale(float fov_deg) noexcept {
    const float f = fastmove::clampf(fov_deg, 4.0f, 110.0f);
    const float num = std::tan(f * 0.5f * fastmove::kDeg2Rad);
    constexpr float kTan40 = 0.83909963f;  // tan(40 deg)
    return fastmove::clampf(num / kTan40, 0.10f, 1.0f);
}

// Unified 20-archetype default mouse_sens [0.55..1.50], indexed 1:1 with botbrain::ArchetypeId (0..19).
inline float archetype_default_mouse_sens(uint8_t archetype_id) noexcept {
    static constexpr float kSens[kBodyArchetypeCount] = {
        1.35f,  //  0 rusher
        0.80f,  //  1 camper
        0.75f,  //  2 sniper
        1.20f,  //  3 quickscoper
        0.95f,  //  4 demolitionist
        1.40f,  //  5 rambo
        1.05f,  //  6 sweat
        0.58f,  //  7 actual_bot ("bot")
        0.98f,  //  8 teamplayer
        0.85f,  //  9 coward
        1.12f,  // 10 loudmouth
        1.22f,  // 11 streamer
        1.28f,  // 12 gremlin
        1.00f,  // 13 rifleman
        1.15f,  // 14 lurker
        1.25f,  // 15 pointman
        0.72f,  // 16 heavy
        0.82f,  // 17 marksman
        1.05f,  // 18 rat
        1.30f,  // 19 femboy
    };
    return (archetype_id < kBodyArchetypeCount) ? kSens[archetype_id] : 1.00f;
}

// Archetype + skill non-combat crosshair floor droop (deg; +pitch looks down in IW5).
// High-skill (>=3) / disciplined/cracked archetypes (Sniper/Quickscoper/Sweat/Lurker/Pointman/Marksman/Femboy)
// hold 0.0 deg chest/head level; low-skill (0..2) / Actual Bot droop +4.0..+8.0 deg downward while patrolling corridors.
inline float tier4_crosshair_droop_deg(uint32_t skill_band, uint8_t archetype_id) noexcept {
    if (archetype_id == 2u || archetype_id == 3u || archetype_id == 6u ||
        archetype_id == 14u || archetype_id == 15u || archetype_id == 17u ||
        archetype_id == 19u) {
        return 0.0f;
    }
    float droop = 0.0f;
    if (skill_band == 0u) droop = 8.0f;
    else if (skill_band == 1u) droop = 6.0f;
    else if (skill_band == 2u) droop = 4.0f;
    if (archetype_id == 7u && droop < 6.0f) droop = 6.0f;
    return droop;
}

// Range- & ADS-zoom-aware Target Comfort Box half-extents:
// Scales error by ADS zoom magnification AND caps against physical human torso size at dist_u
// so scoped snipers & rifles at 1900-2800 u lock cleanly ON the upper torso (never legs or empty air!).
inline void comfort_box_radii_deg(uint32_t skill_band, float base_aim_error_deg,
                                  float confidence_01, float pressure_01,
                                  float dist_u, float fov_deg,
                                  float& out_hy, float& out_hp) noexcept {
    const float skill_t = fastmove::clampf(static_cast<float>(skill_band) * (1.0f / 7.0f), 0.0f, 1.0f);
    const float base = (base_aim_error_deg > 0.05f) ? base_aim_error_deg : (1.35f - 1.05f * skill_t);
    const float conf_scale = 1.25f - 0.50f * fastmove::clampf(confidence_01, 0.0f, 1.0f);
    const float press_scale = 1.0f + 0.35f * fastmove::clampf(pressure_01, 0.0f, 1.0f);
    const float zoom_scale = ads_zoom_sens_scale(fov_deg);
    const float raw_err = base * conf_scale * press_scale * zoom_scale;

    const float d = (dist_u > 60.0f) ? dist_u : 60.0f;
    const float torso_hy = std::atan2(11.0f, d) * fastmove::kRad2Deg;
    const float torso_hp = std::atan2(13.5f, d) * fastmove::kRad2Deg;
    const float cap_mult = (skill_band >= 2u)
        ? fastmove::clampf(0.88f - 0.06f * static_cast<float>(skill_band - 2u), 0.55f, 0.88f)
        : (0.95f + 0.25f * fastmove::clampf(pressure_01, 0.0f, 1.0f));

    const float hy_lim = torso_hy * cap_mult;
    const float hp_lim = torso_hp * cap_mult;
    out_hy = fastmove::clampf((raw_err < hy_lim ? raw_err : hy_lim), 0.04f, 2.5f);
    out_hp = fastmove::clampf(((raw_err * 0.85f) < hp_lim ? (raw_err * 0.85f) : hp_lim), 0.04f, 2.5f);
}

inline float comfort_box_radius_deg(uint32_t skill_band, float base_aim_error_deg,
                                    float confidence_01, float pressure_01,
                                    float dist_u = 500.0f, float fov_deg = 80.0f) noexcept {
    float hy = 0.5f, hp = 0.4f;
    comfort_box_radii_deg(skill_band, base_aim_error_deg, confidence_01, pressure_01, dist_u, fov_deg, hy, hp);
    return hy;
}

// Archetype + mouse_sens + pressure pursuit differentiation (bounded by Difficulty):
// Produces unmistakably distinct strafe-reversal tracking curves across Sweat / Rusher / Camper / Actual Bot!
inline void compute_pursuit_tuning(uint32_t skill_band, uint8_t archetype_id,
                                   float mouse_sens, float pressure_01,
                                   float base_speed, float base_aim_time,
                                   float& out_rev_lag_s, float& out_speed,
                                   float& out_aim_time, float& out_zeta) noexcept {
    const float skill_t = fastmove::clampf(static_cast<float>(skill_band) * (1.0f / 7.0f), 0.0f, 1.0f);
    const float sens = fastmove::clampf(mouse_sens, 0.55f, 1.50f);
    const float pres = fastmove::clampf(pressure_01, 0.0f, 1.0f);

    float lag_lo = 0.105f, lag_hi = 0.135f;
    float spd_m = 1.00f, t_m = 1.00f, zeta = 0.92f;
    if (archetype_id == 6u) {
        // Sweat: crisp 65-85 ms tight clinical catch
        lag_lo = 0.062f; lag_hi = 0.084f; spd_m = 1.20f; t_m = 0.92f; zeta = 0.98f;
    } else if (archetype_id == 0u || archetype_id == 3u) {
        // Rusher / Quickscoper: snappy 85-115 ms slightly underdamped whip overshoot on reversal
        lag_lo = 0.085f; lag_hi = 0.115f; spd_m = 1.10f; t_m = 0.96f; zeta = 0.72f;
    } else if (archetype_id == 14u || archetype_id == 15u) {
        // Lurker / Pointman: disciplined crisp entry/flank catch
        lag_lo = 0.078f; lag_hi = 0.105f; spd_m = 1.12f; t_m = 0.95f; zeta = 0.96f;
    } else if (archetype_id == 19u || archetype_id == 5u || archetype_id == 11u) {
        // Femboy / Rambo / Streamer: cracked high-tempo snappy whip tracking
        lag_lo = 0.075f; lag_hi = 0.105f; spd_m = 1.15f; t_m = 0.93f; zeta = 0.78f;
    } else if (archetype_id == 1u || archetype_id == 2u) {
        // Camper / Sniper: methodical 125-160 ms softer damped catch
        lag_lo = 0.125f; lag_hi = 0.160f; spd_m = 0.88f; t_m = 1.08f; zeta = 1.06f;
    } else if (archetype_id == 16u || archetype_id == 17u) {
        // Heavy / Marksman: anchored steady lane tracking
        lag_lo = 0.120f; lag_hi = 0.155f; spd_m = 0.86f; t_m = 1.08f; zeta = 1.08f;
    } else if (archetype_id == 18u) {
        // Corner Rat: tight CQC ambush hold
        lag_lo = 0.095f; lag_hi = 0.128f; spd_m = 1.02f; t_m = 0.98f; zeta = 0.96f;
    } else if (archetype_id == 7u) {
        // Actual Bot: clumsy 175-225 ms delayed drift-past + sluggish swing-back
        lag_lo = 0.175f; lag_hi = 0.225f; spd_m = 0.66f; t_m = 1.28f; zeta = 0.76f;
    }

    const float sens_lag = (1.0f - sens) * 0.014f;
    const float raw_lag = (lag_hi - (lag_hi - lag_lo) * skill_t) + 0.042f * pres + sens_lag;
    out_rev_lag_s = fastmove::clampf(raw_lag, 0.055f, 0.240f);
    out_speed = fastmove::clampf(base_speed * spd_m * (0.94f + 0.08f * sens), 1.5f, 7.5f);
    out_aim_time = fastmove::clampf(base_aim_time * t_m * (1.0f + 0.10f * pres), 0.09f, 0.85f);
    out_zeta = fastmove::clampf(zeta - 0.06f * pres, 0.65f, 1.15f);
}

inline AimExpressionKind compute_abcurve_params_v3(
    uint32_t skill_band, float eff_aim_time_s, float err_deg, float dist_sq,
    float mouse_sens, uint8_t archetype_id, float pressure_01, float confidence_01,
    float base_aim_error_deg, uint32_t& rng,
    float& out_dur_s, float& out_kappa, float& out_overshoot, float& out_rev_lag_s,
    uint32_t& out_flags, float& out_comfort_p, float& out_comfort_y,
    float fov_deg = 80.0f) noexcept {
    const float sens = fastmove::clampf(mouse_sens, 0.55f, 1.50f);
    const float pres = fastmove::clampf(pressure_01, 0.0f, 1.0f);
    const float skill_t = fastmove::clampf(static_cast<float>(skill_band) * (1.0f / 7.0f), 0.0f, 1.0f);
    const float zoom_scale = ads_zoom_sens_scale(fov_deg);
    const float dist_u = (dist_sq > 1.0f) ? std::sqrt(dist_sq) : 500.0f;

    // Screen-space apparent turn angle (so a 3.4 deg flick inside an 8 deg VarZoom scope = 34 deg screen-space!)
    const float eff_err_deg = err_deg / zoom_scale;

    // Fitts's law in screen-space scaled mildly by mouse_sens + archetype tempo (Actual Bot visibly sluggish!)
    const float id = std::log2(1.0f + (eff_err_deg > 0.0f ? eff_err_deg : 0.0f) * (1.0f / 6.0f));
    const float sens_time_scale = fastmove::clampf(1.12f - 0.16f * sens, 0.85f, 1.06f);
    float arch_dur_scale = 1.00f;
    if (archetype_id == 6u || archetype_id == 3u || archetype_id == 19u) {
        arch_dur_scale = 0.88f;  // Sweat / Quickscoper / Femboy: crisp/snappy
    } else if (archetype_id == 0u || archetype_id == 14u || archetype_id == 15u) {
        arch_dur_scale = 0.94f;  // Rusher / Lurker / Pointman: snappy
    } else if (archetype_id == 16u) {
        arch_dur_scale = 1.10f;  // Heavy: weighty LMG sweep
    } else if (archetype_id == 7u) {
        arch_dur_scale = 1.32f;  // Actual Bot: sluggish arm
    }
    out_dur_s = fastmove::clampf(eff_aim_time_s * sens_time_scale * arch_dur_scale * (0.35f + 0.28f * id), 0.09f, 0.55f);

    // Deterministic-per-flick wrist arc bow kappa (vertical pitch-bow strictly capped <= 3.5 deg in executor)
    const float sign = (rand_unit(rng) < 0.5f) ? -1.0f : 1.0f;
    out_kappa = sign * (0.025f + 0.045f * rand_unit(rng)) * (0.80f + 0.25f * sens);
    out_kappa = fastmove::clampf(out_kappa, -0.08f, 0.08f);

    // Archetype- & pressure-differentiated pursuit reversal lag [0.055..0.240] s
    float dummy_spd = 4.0f, dummy_t = eff_aim_time_s, dummy_z = 0.92f;
    compute_pursuit_tuning(skill_band, archetype_id, sens, pres, 4.0f, eff_aim_time_s,
                           out_rev_lag_s, dummy_spd, dummy_t, dummy_z);

    // Pack mouse_sens & point-blank urgency (< 160 u) into ABI-v3 safe plan_flags bits
    out_flags = pack_mouse_sens_flag(sens) | kAimPlanFlagMousepadLift;
    const bool pb_urg = (dist_sq > 0.0f && dist_sq < 160.0f * 160.0f);
    if (pb_urg) out_flags |= kAimPlanFlagPointBlankUrg;

    float swipe_max = 95.0f * sens;
    if (pb_urg && swipe_max < 110.0f) swipe_max = 110.0f;

    // Per-engagement range + zoom-aware Target Comfort Box offset (locks cleanly ON torso even at 2800 u!)
    float c_hy = 0.5f, c_hp = 0.4f;
    comfort_box_radii_deg(skill_band, base_aim_error_deg, confidence_01, pres, dist_u, fov_deg, c_hy, c_hp);
    const float c_ang = rand_unit(rng) * (2.0f * kAimPi);
    const float c_r = std::sqrt(rand_unit(rng));
    out_comfort_p = std::cos(c_ang) * (c_r * c_hp);
    out_comfort_y = std::sin(c_ang) * (c_r * c_hy);

    // Choose killcam-proof expression from archetype + pressure + screen-space apparent turn angle
    const float expr_roll = rand_unit(rng);
    AimExpressionKind expr = EXPR_LOCK_IN;

    // Archetype tendencies (0..19 matching botbrain::ArchetypeId)
    if (archetype_id == 0u || archetype_id == 3u || archetype_id == 19u) {
        // Rusher / Quickscoper / Femboy: aggressive overshoot + snap-back (widened by pressure)
        if (eff_err_deg >= 14.0f && (expr_roll < (0.78f + 0.18f * pres))) {
            expr = EXPR_OVERSHOOT;
            out_overshoot = fastmove::clampf(0.095f + 0.045f * pres + 0.025f * rand_unit(rng), 0.08f, 0.16f);
        } else {
            expr = EXPR_LOCK_IN;
            out_overshoot = 0.0f;
        }
    } else if (archetype_id == 1u || archetype_id == 2u || archetype_id == 16u || archetype_id == 17u) {
        // Camper / Sniper / Heavy / Marksman: deliberate undershoot + 65-95 ms sight-check micro-tuck (or startled overshoot)
        if (pres >= 0.70f && expr_roll < 0.55f && eff_err_deg >= 18.0f) {
            expr = EXPR_OVERSHOOT;
            out_overshoot = fastmove::clampf(0.10f + 0.05f * rand_unit(rng), 0.08f, 0.16f);
        } else if (eff_err_deg >= 10.0f && expr_roll < 0.85f) {
            expr = EXPR_UNDERSHOOT;
            out_overshoot = -fastmove::clampf(0.11f + 0.04f * rand_unit(rng) + 0.02f * pres, 0.10f, 0.16f);
            // Playtest feel fix: Camper/Sniper check-glide stays brisk without out-flicking Sweats!
            out_dur_s = fastmove::clampf(out_dur_s * 0.95f, 0.095f, 0.50f);
        } else {
            expr = EXPR_LOCK_IN;
            out_overshoot = 0.0f;
        }
    } else if (archetype_id == 7u) {
        // Actual Bot: clumsy wide overshoot or hesitant undershoot
        if (eff_err_deg >= 12.0f) {
            if (expr_roll < 0.50f + 0.25f * pres) {
                expr = EXPR_OVERSHOOT;
                out_overshoot = fastmove::clampf(0.12f + 0.04f * rand_unit(rng), 0.10f, 0.16f);
            } else {
                expr = EXPR_UNDERSHOOT;
                out_overshoot = -fastmove::clampf(0.12f + 0.04f * rand_unit(rng), 0.10f, 0.16f);
            }
        } else {
            expr = EXPR_LOCK_IN;
            out_overshoot = 0.0f;
        }
    } else if (archetype_id == 6u || archetype_id == 14u || archetype_id == 15u) {
        // Sweat / Lurker / Pointman: clinical Crisp Lock-In onto tight Comfort Box (only slight overshoot under high pressure)
        if (pres >= 0.65f && eff_err_deg >= 25.0f && expr_roll < 0.45f) {
            expr = EXPR_OVERSHOOT;
            out_overshoot = fastmove::clampf(0.08f + 0.03f * rand_unit(rng), 0.08f, 0.12f);
        } else {
            expr = EXPR_LOCK_IN;
            out_overshoot = 0.0f;
        }
    } else {
        // Default / balanced archetypes
        const float ov_prob = 0.45f + 0.30f * pres;
        if (eff_err_deg >= 14.0f && expr_roll < ov_prob) {
            expr = EXPR_OVERSHOOT;
            out_overshoot = fastmove::clampf((0.12f - 0.04f * skill_t) + 0.04f * pres, 0.08f, 0.16f);
        } else if (eff_err_deg >= 14.0f && expr_roll < ov_prob + 0.25f) {
            expr = EXPR_UNDERSHOOT;
            out_overshoot = -fastmove::clampf(0.11f + 0.04f * rand_unit(rng), 0.10f, 0.16f);
        } else {
            expr = EXPR_LOCK_IN;
            out_overshoot = 0.0f;
        }
    }

    if (err_deg > swipe_max + 4.0f) {
        expr = EXPR_MOUSEPAD_LIFT;
    }
    return expr;
}

// compute_abcurve_params_v3() with the skill sheet's block. It does the same steps in the same order, so today's
// numbers give the same bits, and the random numbers are drawn in the same order. skill_sheet_selftest.py compares them.
inline AimExpressionKind compute_abcurve_params_block(
    const botskill::Block& b, float eff_aim_time_s, float err_deg, float dist_sq,
    float mouse_sens, float pressure_01, float confidence_01,
    float base_aim_error_deg, uint32_t& rng,
    float& out_dur_s, float& out_kappa, float& out_overshoot, float& out_rev_lag_s,
    uint32_t& out_flags, float& out_comfort_p, float& out_comfort_y,
    float fov_deg = 80.0f, bool use_v32_comfort = false, float aim_0_100 = 50.0f,
    bool unfair_override = false, uint8_t weapon_role = 0u, bool planted_posture = false,
    float steadiness_0_100 = 50.0f, float gun_window_range_u = 0.0f) noexcept {
    const float sens = fastmove::clampf(mouse_sens, 0.55f, 1.50f);
    const float pres = fastmove::clampf(pressure_01, 0.0f, 1.0f);
    const float zoom_scale = ads_zoom_sens_scale(fov_deg);
    const float dist_u = (dist_sq > 1.0f) ? std::sqrt(dist_sq) : 500.0f;
    const float eff_err_deg = err_deg / zoom_scale;
    const float id = std::log2(1.0f + (eff_err_deg > 0.0f ? eff_err_deg : 0.0f) * (1.0f / 6.0f));
    if (unfair_override) {
        // Wave A W6 Unfair teeth: 0 overshoot, 0 undershoot, 0 mousepad lift delay, crisp short flick (~50-140 ms).
        out_dur_s = fastmove::clampf(eff_aim_time_s * (0.35f + 0.20f * id), 0.05f, 0.14f);
        out_kappa = 0.0f;
        out_overshoot = 0.0f;
        out_rev_lag_s = 0.03f;
        out_flags = pack_mouse_sens_flag(sens);
        if (dist_sq > 0.0f && dist_sq < 160.0f * 160.0f) out_flags |= kAimPlanFlagPointBlankUrg;
        out_comfort_p = 0.0f;
        out_comfort_y = 0.0f;
        return EXPR_LOCK_IN;
    }
    const float sens_time_scale = fastmove::clampf(1.12f - 0.16f * sens, 0.85f, 1.06f);
#ifndef SKILL_MUTANT_FLICK_IGNORES_THE_PERSONALITY
    const float flick_time = b.flick_time;
#else
    const float flick_time = 1.0f;
#endif
    out_dur_s = fastmove::clampf(eff_aim_time_s * sens_time_scale * flick_time * (0.35f + 0.28f * id), 0.09f, 0.55f);

    const float sign = (rand_unit(rng) < 0.5f) ? -1.0f : 1.0f;
    out_kappa = sign * (0.025f + 0.045f * rand_unit(rng)) * (0.80f + 0.25f * sens);
    out_kappa = fastmove::clampf(out_kappa, -0.08f, 0.08f);

    float dummy_spd = 4.0f, dummy_t = eff_aim_time_s, dummy_z = 0.92f;
    botskill::pursuit(b, sens, pres, 4.0f, eff_aim_time_s, out_rev_lag_s, dummy_spd, dummy_t, dummy_z);

    out_flags = pack_mouse_sens_flag(sens) | kAimPlanFlagMousepadLift;
    const bool pb_urg = (dist_sq > 0.0f && dist_sq < 160.0f * 160.0f);
    if (pb_urg) out_flags |= kAimPlanFlagPointBlankUrg;
    float swipe_max = 95.0f * sens;
    if (pb_urg && swipe_max < 110.0f) swipe_max = 110.0f;

    float c_hy = 0.5f, c_hp = 0.4f;
    if (use_v32_comfort) {
        botskill::comfort_box_deg_v32(b, aim_0_100, unfair_override, base_aim_error_deg, confidence_01, pres, dist_u,
                                      zoom_scale, c_hy, c_hp, weapon_role, planted_posture, steadiness_0_100,
                                      gun_window_range_u);
    } else {
        botskill::comfort_box_deg(b, base_aim_error_deg, confidence_01, pres, dist_u, zoom_scale, c_hy, c_hp);
    }
    const float c_ang = rand_unit(rng) * (2.0f * kAimPi);
    const float c_r = std::sqrt(rand_unit(rng));
    out_comfort_p = std::cos(c_ang) * (c_r * c_hp);
    out_comfort_y = std::sin(c_ang) * (c_r * c_hy);

    const float roll = rand_unit(rng);
    AimExpressionKind expr = EXPR_LOCK_IN;
    float overshoot = 0.0f;                    // EXPR_LOCK_IN
    switch (b.style) {
        case botskill::FlickStyle::kSnap:
            if (eff_err_deg >= 14.0f && (roll < (0.78f + 0.18f * pres))) {
                expr = EXPR_OVERSHOOT;
                overshoot = fastmove::clampf(0.095f + 0.045f * pres + 0.025f * rand_unit(rng), 0.08f, 0.16f);
            }
            break;
        case botskill::FlickStyle::kDeliberate:
            if (pres >= 0.70f && roll < 0.55f && eff_err_deg >= 18.0f) {
                expr = EXPR_OVERSHOOT;
                overshoot = fastmove::clampf(0.10f + 0.05f * rand_unit(rng), 0.08f, 0.16f);
            } else if (eff_err_deg >= 10.0f && roll < 0.85f) {
                expr = EXPR_UNDERSHOOT;
                overshoot = -fastmove::clampf(0.11f + 0.04f * rand_unit(rng) + 0.02f * pres, 0.10f, 0.16f);
                out_dur_s = fastmove::clampf(out_dur_s * 0.95f, 0.095f, 0.50f);
            }
            break;
        case botskill::FlickStyle::kClumsy:
            if (eff_err_deg >= 12.0f) {
                if (roll < 0.50f + 0.25f * pres) {
                    expr = EXPR_OVERSHOOT;
                    overshoot = fastmove::clampf(0.12f + 0.04f * rand_unit(rng), 0.10f, 0.16f);
                } else {
                    expr = EXPR_UNDERSHOOT;
                    overshoot = -fastmove::clampf(0.12f + 0.04f * rand_unit(rng), 0.10f, 0.16f);
                }
            }
            break;
        case botskill::FlickStyle::kClinical:
            if (pres >= 0.65f && eff_err_deg >= 25.0f && roll < 0.45f) {
                expr = EXPR_OVERSHOOT;
                overshoot = fastmove::clampf(0.08f + 0.03f * rand_unit(rng), 0.08f, 0.12f);
            }
            break;
        case botskill::FlickStyle::kBalanced: {
            const float ov_prob = 0.45f + 0.30f * pres;
            if (eff_err_deg >= 14.0f && roll < ov_prob) {
                expr = EXPR_OVERSHOOT;
                overshoot = botskill::balanced_overshoot(b, pres);
            } else if (eff_err_deg >= 14.0f && roll < ov_prob + 0.25f) {
                expr = EXPR_UNDERSHOOT;
                overshoot = -fastmove::clampf(0.11f + 0.04f * rand_unit(rng), 0.10f, 0.16f);
            }
            break;
        }
    }
    out_overshoot = overshoot;
    if (err_deg > swipe_max + 4.0f) expr = EXPR_MOUSEPAD_LIFT;
    return expr;
}

// One flick of this bot: from its block with the skill sheet on, else today's function
inline void roll_flick(const BotProfile& prof, float eff_aim_time_s, float err_deg, float dist_sq, float pressure_01,
                       float confidence_01, uint32_t& rng, float& out_dur_s, float& out_kappa, float& out_overshoot,
                       float& out_rev_lag_s, uint32_t& out_flags, float& out_comfort_p, float& out_comfort_y,
                       float fov_deg, uint8_t weapon_role = 0u, bool planted_posture = false,
                       float gun_window_range_u = 0.0f) noexcept {
    if (prof.use_sheet) {
        (void)compute_abcurve_params_block(
            prof.sheet, eff_aim_time_s, err_deg, dist_sq, prof.mouse_sens, pressure_01, confidence_01,
            prof.aim_error_deg, rng, out_dur_s, out_kappa, out_overshoot, out_rev_lag_s, out_flags, out_comfort_p,
            out_comfort_y, fov_deg, prof.has_skill_v32, prof.skill_v32.aim, prof.skill_v32.unfair_override,
            weapon_role, planted_posture, prof.skill_v32.steadiness, gun_window_range_u);
        return;
    }
    (void)compute_abcurve_params_v3(
        prof.skill_band, eff_aim_time_s, err_deg, dist_sq, prof.mouse_sens, prof.archetype_id, pressure_01,
        confidence_01, prof.aim_error_deg, rng, out_dur_s, out_kappa, out_overshoot, out_rev_lag_s, out_flags,
        out_comfort_p, out_comfort_y, fov_deg);
}

// Legacy wrapper retained for callers expecting the 4-output signature
inline void compute_abcurve_params(uint32_t skill_band, float eff_aim_time_s, float err_deg,
                                   uint32_t& rng, float& out_dur_s, float& out_kappa,
                                   float& out_overshoot, float& out_rev_lag_s) noexcept {
    uint32_t flags = 0u;
    float cp = 0.0f, cy = 0.0f;
    (void)compute_abcurve_params_v3(
        skill_band, eff_aim_time_s, err_deg, 500.0f * 500.0f, 1.0f, 0u, 0.0f, 0.5f, 0.5f,
        rng, out_dur_s, out_kappa, out_overshoot, out_rev_lag_s, flags, cp, cy);
}

}  // namespace planner_detail

class BodyPlanner {
public:
    BodyPlanner() { on_map_init(); }

    void on_map_init() noexcept {
        for (uint32_t i = 0; i < kBotBodyMaxSlots; ++i) {
            slots_[i] = SlotState{};
            slots_[i].rng_state = 0x9E3779B9u ^ (i * 2654435761u + 17u);
        }
        stats_ = PlannerStats{};
    }

    void on_round() noexcept {
        for (uint32_t i = 0; i < kBotBodyMaxSlots; ++i) {
            const BotProfile kept = slots_[i].profile;
            const uint32_t next_gen = slots_[i].slot_gen + 1u;
            slots_[i] = SlotState{};
            slots_[i].profile = kept;
            slots_[i].slot_gen = next_gen;
            slots_[i].rng_state = 0x9E3779B9u ^ (i * 2654435761u + next_gen * 131u);
        }
    }

    void on_player_spawn(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) return;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        const BotProfile kept = s.profile;
        const uint32_t next_gen = s.slot_gen + 1u;
        s = SlotState{};
        s.profile = kept;
        s.slot_gen = next_gen;
        s.rng_state = 0x51A6E401u ^ (static_cast<uint32_t>(bot_ent) * 2654435761u + next_gen * 977u);
    }

    void on_player_disconnect(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) return;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        const uint32_t next_gen = s.slot_gen + 1u;
        s = SlotState{};
        s.slot_gen = next_gen;
    }

    void set_profile(int bot_ent, const BotProfile& prof) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) return;
        slots_[static_cast<std::size_t>(bot_ent)].profile = prof;
    }

    void set_config(const PlannerConfig& cfg) noexcept { cfg_ = cfg; }
    const PlannerConfig& config() const noexcept { return cfg_; }
    const PlannerStats& stats() const noexcept { return stats_; }

    // (native-grenades Opinion 3): exact last-seen combat target snapshot for Flush-Cover.
    LastSeenHint last_seen_hint(int bot_ent) const noexcept {
        LastSeenHint h{};
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) return h;
        const auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        h.valid = s.last_seen_valid;
        h.target_ent = s.last_seen_ent;
        h.target_spawn_seq = s.last_seen_spawn_seq;
        h.last_seen_ms = s.last_seen_ms;
        h.last_seen_pos = s.last_seen_pos;
        return h;
    }

    // Post-Kill Movement Calm & kill_tail Multi-Target Priority (Rev 2) — Single Source of Truth helpers.
    bool will_hold_firing_kill_tail(int bot_ent, int32_t now_ms,
                                    bool kill_tail_active, int32_t kill_tail_until_ms,
                                    bool flashed, bool oic_one_shot, bool is_c4death,
                                    bool is_riotshield, int32_t clip_ammo,
                                    bool is_reloading,
                                    bool low_ammo_active = false) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) return false;
        if (flashed || oic_one_shot || is_c4death || is_riotshield || clip_ammo <= 0 || is_reloading) {
            return false;
        }
        const auto& s = slots_[static_cast<std::size_t>(bot_ent)];
#ifdef BODY_MUTANT_LOW_AMMO_KILLTAIL_DESYNC
        (void)low_ammo_active;
        const int32_t eff_until = kill_tail_until_ms;
#else
        const bool eff_low_ammo = low_ammo_active || s.last_low_ammo_active;
        const int32_t eff_until = effective_kill_tail_until_ms(s, kill_tail_until_ms, eff_low_ammo);
#endif
        if (!kill_tail_active || now_ms >= eff_until) return false;
        const auto& prof = s.profile;
        const bool unfair_v32 = prof.use_sheet && prof.has_skill_v32 && prof.skill_v32.unfair_override;
        if (unfair_v32) return false;
        const bool kt_was_firing_pre = !s.had_live_vis_for_kill || s.last_live_firing;
        return kt_was_firing_pre;
    }

    bool is_post_kill_window(int bot_ent, int32_t now_ms) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) return false;
        const auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        return s.kill_tail_latched || (s.post_kill_dip_active && now_ms < s.post_kill_dip_until_ms);
    }

    // Read-only check for GazeArbiter / body_step: true when bot has not yet spent its 1-shot
    // offensive-launcher corner-splash against target_ent since last sight loss.
    bool launcher_corner_splash_armed(int bot_ent, int target_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots) || target_ent < 0) return false;
        return slots_[static_cast<std::size_t>(bot_ent)].launcher_corner_shot_ent != target_ent;
    }

    void clear_post_kill_state(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) return;
        auto& s = slots_[static_cast<std::size_t>(bot_ent)];
        s.kill_tail_latched = false;
        s.post_kill_dip_active = false;
        reset_kill_tail_continuity(s);
    }

    // Main 50 ms planner entry: updates BotBodySlot POD for 3 ms bottickfix.dll execution.
    BodyStateOut plan_bot(int bot_ent, const PlannerIn& in,
                          const SafetyCallbacks& cb, BotBodySlot& out_slot) noexcept;

private:
    struct SlotState {
        BotProfile profile{};
        uint32_t   slot_gen = 1u;
        uint32_t   plan_seq = 1u;
        uint32_t   pulse_gen = 0u;
        uint32_t   last_view_tier = VIEW_YIELD_REMOTE;
        int32_t    last_plan_ms = -100000;
        int32_t    last_target_ent = -1;
        int32_t    last_target_spawn_seq = 0;
        int32_t    semi_next_ms = 0;
        int32_t    melee_next_ms = 0;
        int32_t    melee_panic_since_ms = -1;
        bool       after_valid = false;
        Vec3f      after_point{};
        int32_t    after_ent = -1;         // whose point and time these are
        int32_t    after_spawn_seq = 0;
        int32_t    after_until_ms = 0;
        bool       ads_seen = false;
        bool       prev_pre_ads = false;        // prior-tick pre-ADS latch for orient_only retention
        bool       oor_short_latched = false;   // 1.35x -> 1.08x SMG/MP OOR hysteresis latch
        int32_t    oor_latch_ent = -1;
        int32_t    oor_latch_until_ms = -100000;
        bool       unscoping_to_turn = false;
        int32_t    last_kill_ms = -100000;
        float      effective_bloodlust = 0.0f;
        float      effective_pressure = 0.0f;
        float      effective_leverage = 0.0f;
        bool       tier4_saccade_valid = false;
        float      tier4_hold_pitch = 0.0f;
        float      tier4_hold_yaw = 0.0f;
        int32_t    tier4_next_saccade_ms = 0;
        int32_t    tier4_last_update_ms = -10000;
        bool       kill_tail_latched = false;
        Vec3f      kill_tail_frozen_pt{};
        int32_t    kill_tail_start_ms = 0;
        int32_t    kill_tail_until_ms = 0;
        bool       last_low_ammo_active = false;
        int32_t    low_ammo_hold_ms = 0;
        bool       had_live_vis_for_kill = false;
        bool       last_live_firing = false;
        bool       last_live_want_ads = false;
        bool       last_live_fire_midfire_ok = false;
        float      last_live_fire_cone_req = 0.99f;
        bool       has_last_live_aim_pt = false;
        Vec3f      last_live_aim_pt{};
        float      last_live_comfort_p = 0.0f;
        float      last_live_comfort_y = 0.0f;
        bool       post_kill_dip_active = false;
        Vec3f      post_kill_dip_pt{};
        int32_t    post_kill_dip_until_ms = 0;
        uint32_t   latched_curve_seq = 0u;
        float      latched_flick_dur_s = 0.22f;
        float      latched_arc_kappa = 0.0f;
        float      latched_overshoot_frac = 0.0f;
        float      latched_rev_lag_s = 0.09f;
        uint32_t   latched_curve_flags = 0u;
        float      latched_comfort_p = 0.0f;
        float      latched_comfort_y = 0.0f;
        int32_t    comfort_drift_ms = -100000;
        float      latched_miss_p = 0.0f;
        float      latched_miss_y = 0.0f;
        int32_t    miss_walk_elapsed_ms = 0;
        int32_t    launcher_still_since_ms = -1;
        int32_t    launcher_safe_cache_ms = -1;
        bool       launcher_safe_ok = true;
        int32_t    launcher_corner_shot_ent = -1;
        Vec3f      filtered_vel{};
        int32_t    burst_reset_until_ms = 0;
        float      latched_post_kill_pull_deg = 0.0f;
        bool       last_is_air = false;
        int32_t    last_air_id = 0;
        bool       air_firing = false;
        int32_t    smoke_spray_end_ms = 0;
        int32_t    smoke_spray_cd_ms = 0;
        Vec3f      smoke_spray_latched_pt{};
        bool       last_seen_valid = false;
        int32_t    last_seen_ent = -1;
        int32_t    last_seen_spawn_seq = 0;
        int32_t    last_seen_ms = -100000;
        Vec3f      last_seen_pos{};
        int32_t    engage_start_ms = -100000;
        int32_t    swap_cond_since_ms = -1;
        int32_t    last_hybrid_flip_ms = -100000;
        int32_t    last_varzoom_step_ms = -100000;
        int32_t    spin_360_start_ms = -100000;
        int32_t    spin_360_until_ms = -100000;
        float      spin_360_dir = 1.0f;
        // Beginner "Bad Hands" Panic state (clocked strictly from first fire-ready frame!)
        int32_t    panic_fire_start_ms = -1;
        float      orient_initial_err_deg = 0.0f;
        float      orient_initial_dir_yaw = 1.0f;
        bool       panic_active = false;
        bool       panic_flail_active = false;
        int32_t    panic_ads_delay_ms = 0;
        float      panic_recoil_delay_add_s = 0.0f;
        float      panic_cone_deg = 0.0f;
        float      panic_sniper_cone_deg = 0.0f;
        float      panic_semi_cd_mult = 1.0f;
        int32_t    panic_window_ms = 650;
        int32_t    panic_recoil_window_ms = 600;
        bool       panic_sniper_hip = false;
        bool       panic_launcher_hip = false;
        bool       panic_shot_fired = false;
        // Believable Shooting: universal Eyes-First Crosshair-Second hasty-turn bloom state
        int32_t    hasty_turn_bloom_start_ms = -100000;
        float      hasty_turn_bloom_deg = 0.0f;
        int32_t    hasty_turn_bloom_dur_ms = 0;
        // Polish #1: instant-seeded unit-vector LPF for fluid killcam dynamic aim bloom
        bool       bloom_uv_active = false;
        int32_t    bloom_uv_next_ms = -100000;
        float      bloom_uv_p = 0.0f;
        float      bloom_uv_y = 0.0f;
        float      bloom_tgt_p = 0.0f;
        float      bloom_tgt_y = 0.0f;
        int32_t    last_sg_fire_ms = -100000;
        int32_t    last_sg_fire_ent = -1;
        bool       moving_preads_latched = false;
        uint32_t   rng_state = 0x9E3779B9u;
    };

    static int32_t effective_kill_tail_until_ms(const SlotState& s,
                                                int32_t in_until_ms,
                                                bool low_ammo_active) noexcept {
        if (!low_ammo_active || !s.kill_tail_latched) return in_until_ms;
        const int32_t cap = s.kill_tail_start_ms + 140;
        return (cap < in_until_ms) ? cap : in_until_ms;
    }

    static bool low_ammo_engaged_for_seq(const LowAmmoEval& la, uint8_t arch_id,
                                         uint32_t seq, int bot_ent) noexcept {
        if (!la.active) return false;
        const bool loose_arch = (arch_id == 0u || arch_id == 5u || arch_id == 10u || arch_id == 12u);
        if (!loose_arch) return true;
        std::uint32_t lh = (seq * 2654435761u) ^
                           (static_cast<std::uint32_t>(bot_ent) * 2246822519u) ^ 0x4C4F5741u;
        lh = (lh ^ (lh >> 16)) * 0x45d9f3bu;
        const float u = static_cast<float>((lh >> 8) & 0xFFFFu) / 65535.0f;
        return u < 0.65f;
    }

    static void reset_kill_tail_continuity(SlotState& s) noexcept {
        s.had_live_vis_for_kill = false;
        s.last_live_firing = false;
        s.last_live_want_ads = false;
        s.last_live_fire_midfire_ok = false;
        s.last_live_fire_cone_req = 0.99f;
        s.has_last_live_aim_pt = false;
        s.last_live_aim_pt = Vec3f{};
        s.last_live_comfort_p = 0.0f;
        s.last_live_comfort_y = 0.0f;
    }

    static void reset_panic_state(SlotState& s) noexcept {
        s.panic_fire_start_ms = -1;
        s.orient_initial_err_deg = 0.0f;
        s.orient_initial_dir_yaw = 1.0f;
        s.panic_active = false;
        s.panic_flail_active = false;
        s.panic_ads_delay_ms = 0;
        s.panic_recoil_delay_add_s = 0.0f;
        s.panic_cone_deg = 0.0f;
        s.panic_sniper_cone_deg = 0.0f;
        s.panic_semi_cd_mult = 1.0f;
        s.panic_window_ms = 650;
        s.panic_recoil_window_ms = 600;
        s.panic_sniper_hip = false;
        s.panic_launcher_hip = false;
        s.panic_shot_fired = false;
        s.hasty_turn_bloom_start_ms = -100000;
        s.hasty_turn_bloom_deg = 0.0f;
        s.hasty_turn_bloom_dur_ms = 0;
        s.bloom_uv_active = false;
        s.bloom_uv_next_ms = -100000;
        s.bloom_uv_p = 0.0f;
        s.bloom_uv_y = 0.0f;
        s.bloom_tgt_p = 0.0f;
        s.bloom_tgt_y = 0.0f;
    }

    static void update_local_drives(SlotState& s, const BotProfile& prof, const PlannerIn& in) noexcept {
        const bool never_tilts =
            in.drives.never_tilts || (prof.use_sheet && prof.has_skill_v32 && prof.skill_v32.never_tilts);
        if (in.drives.has_brain_drives) {
            s.effective_bloodlust = fastmove::clampf(in.drives.bloodlust, 0.0f, 1.0f);
            float ep = fastmove::clampf(
                in.drives.pressure > prof.pressure_01 ? in.drives.pressure : prof.pressure_01, 0.0f, 1.0f);
            if (never_tilts && ep > 0.15f) ep = 0.15f;
            s.effective_pressure = ep;
            s.effective_leverage = fastmove::clampf(in.drives.leverage, 0.0f, 1.0f);
            return;
        }
        // Local Bloodlust fallback: decays linearly over 4.0 s after a kill
        float bl = 0.0f;
        if (in.now_ms >= s.last_kill_ms && (in.now_ms - s.last_kill_ms) < 4000) {
            bl = 1.0f - static_cast<float>(in.now_ms - s.last_kill_ms) * (1.0f / 4000.0f);
        }
        // Local Pressure fallback: recent hit + rear-angle shock + low HP
        float pr = prof.pressure_01;
        if (in.now_ms >= in.took_damage_ms && (in.now_ms - in.took_damage_ms) <= 1500) {
            const float hit_t = 1.0f - static_cast<float>(in.now_ms - in.took_damage_ms) * (1.0f / 1500.0f);
            pr += 0.45f * hit_t + (in.damage_from_rear ? 0.30f : 0.0f);
        }
        if (in.health > 0 && in.health < 60) {
            pr += static_cast<float>(60 - in.health) * (0.45f / 60.0f);
        }
        if (never_tilts && pr > 0.15f) pr = 0.15f;
        // Local Clutch Leverage fallback: finite-lives (S&D) outnumbered / 1vN
        float lv = 0.0f;
        if (in.finite_lives && in.alive_allies > 0 && in.alive_enemies > 0) {
            if (in.alive_allies == 1) lv = 0.85f;
            else if (in.alive_allies < in.alive_enemies) lv = 0.50f;
            else lv = 0.20f;
        }
        s.effective_bloodlust = fastmove::clampf(bl, 0.0f, 1.0f);
        s.effective_pressure = fastmove::clampf(pr, 0.0f, 1.0f);
        s.effective_leverage = fastmove::clampf(lv, 0.0f, 1.0f);
    }

    PlannerConfig cfg_{};
    std::array<SlotState, kBotBodyMaxSlots> slots_{};
    PlannerStats stats_{};
};

#if !defined(BOTNAV_USE_SPLIT_TU) || defined(BOTNAV_TU_BODY_IMPL)
#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
BodyStateOut BodyPlanner::plan_bot(int bot_ent, const PlannerIn& in,
                      const SafetyCallbacks& cb, BotBodySlot& out_slot) noexcept {
    BodyStateOut state_out{};
    if (bot_ent < 0 || bot_ent >= static_cast<int>(kBotBodyMaxSlots)) {
        return state_out;
    }
    ++stats_.plans;
    auto& s = slots_[static_cast<std::size_t>(bot_ent)];
    const BotProfile& prof = s.profile;
    const int32_t last_plan_ms = s.last_plan_ms;
    s.last_plan_ms = in.now_ms;

    out_slot.enabled = 1u;
    out_slot.slot_gen = s.slot_gen;

    AimCurvePlan plan{};
    init_default_plan(plan);
    plan.curve_mode = cfg_.curve_mode;
    plan.combat_view_mode = cfg_.combat_view_mode;
    plan.hip_step_stride = (cfg_.hip_step_stride >= 1u) ? cfg_.hip_step_stride : 4u;
    plan.settle_deadband_deg = cfg_.settle_deadband_deg;
    plan.skill_band = prof.skill_band;
    float default_wmax = prof.spring_wmax;
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
    // Playtest feel fix: enforce human skill- & archetype-banded angular velocity ceiling
    // whenever spring_wmax defaults to 0.0f (prevents 500-1200+ deg/s inhuman flick snaps!).
    if (default_wmax <= 0.0f && prof.use_sheet) {
        default_wmax = prof.has_skill_v32
            ? botskill::turn_limit_deg_s_v32(prof.sheet, prof.mouse_sens, prof.skill_v32.unfair_override)
            : botskill::turn_limit_deg_s(prof.sheet, prof.mouse_sens);
    } else if (default_wmax <= 0.0f) {
        const float sk_t = fastmove::clampf(static_cast<float>(prof.skill_band) * (1.0f / 7.0f), 0.0f, 1.0f);
        const float sens_c = fastmove::clampf(prof.mouse_sens, 0.55f, 1.50f);
        float arch_w = 0.96f;
        if (prof.archetype_id == 1u || prof.archetype_id == 2u)      arch_w = 0.86f;  // Camper / Sniper
        else if (prof.archetype_id == 7u)                            arch_w = 0.72f;  // Actual Bot
        else if (prof.archetype_id == 0u)                            arch_w = 1.02f;  // Rusher
        else if (prof.archetype_id == 6u || prof.archetype_id == 3u) arch_w = 1.12f;  // Sweat / Quickscoper
        const float sens_w = fastmove::clampf(0.90f + 0.15f * sens_c, 0.95f, 1.15f);
        default_wmax = fastmove::clampf((210.0f + 350.0f * sk_t) * arch_w * sens_w, 160.0f, 680.0f);
    }
#endif
    plan.spring_params = {prof.spring_speed, prof.aim_time_s, prof.spring_zeta, default_wmax};

    CombatBtnCmd bcmd{};
    init_default_btn_cmd(bcmd);
    bcmd.fire_btn_mask = (in.fire_btn_mask != 0u) ? (in.fire_btn_mask & kCombatBtnMask) : kCombatBtnAttack;
    bcmd.melee_lunge_ent = kEntityNumNone;
    bcmd.pulse_gen = s.pulse_gen;

    state_out.ok = true;
    state_out.aim_err_deg = out_slot.aim_state.last_aim_err_deg;
    if (out_slot.btn_state.melee_active_pieces > 0u) {
        state_out.body_flags |= kBodyFlagMeleeActive;
    }

    // ---- Tier 0: Remote seat / dead / prematch frozen -> FAIL-OPEN YIELD
    const bool is_remote = (in.special_flags & kSpecialFlagUsingRemote) != 0u;
#ifndef BODY_MUTANT_REMOTE_SEAT_STOLEN
    if (!in.alive || is_remote || in.goal_active == 2u) {
        plan.view_tier = VIEW_YIELD_REMOTE;
        bcmd.combat_btn_active = 0u;
        s.unscoping_to_turn = false;  // reset on Tier 3 exit
        s.tier4_saccade_valid = false;
        s.air_firing = false;
        s.smoke_spray_end_ms = 0;
        s.last_low_ammo_active = false;
        s.low_ammo_hold_ms = 0;
        s.swap_cond_since_ms = -1;
        s.launcher_corner_shot_ent = -1;
        s.moving_preads_latched = false;
        clear_post_kill_state(bot_ent);
        s.last_view_tier = VIEW_YIELD_REMOTE;
        if (is_remote) ++stats_.remote_yields;
        out_slot.aim_plan = plan;
        out_slot.btn_cmd = bcmd;
        return state_out;
    }
#else
    (void)is_remote;
#endif

    // ---- Tier 1: Hard Movement Lock (FLAG_LADDER_CATCH, FM_TAIL, mantle/ladder pm_flags & 0xC)
    const bool on_mantle = (in.pm_flags & 0x4u) != 0u;
    const bool on_ladder = (in.pm_flags & 0x8u) != 0u;
    const bool hard_move_lock = in.ladder_catch_active || in.fm_tail_active || on_mantle || on_ladder;
#ifndef BODY_MUTANT_COMBAT_BREAKS_LADDER_CATCH
    if (hard_move_lock) {
        plan.view_tier = VIEW_HARD_MOVEMENT_LOCK;
        if (in.ladder_catch_active) {
            plan.hard_snap = 1u;
            plan.plan_flags |= kAimPlanFlagHardSnap1Tick;
            plan.hard_lock_pitch = detail::clamp_pitch(in.ladder_lock_pitch);
            plan.hard_lock_yaw = fastmove::angle_clamp_180(in.ladder_lock_yaw);
            state_out.body_flags |= kBodyFlagLadderCatchLock;
        }
        if (on_mantle) state_out.body_flags |= kBodyFlagMantleLock;
        bcmd.combat_btn_active = 0u;
        s.unscoping_to_turn = false;  // reset on Tier 3 exit
        s.tier4_saccade_valid = false;
        s.air_firing = false;
        s.smoke_spray_end_ms = 0;
        s.last_low_ammo_active = false;
        s.low_ammo_hold_ms = 0;
        s.swap_cond_since_ms = -1;
        clear_post_kill_state(bot_ent);
        s.last_view_tier = VIEW_HARD_MOVEMENT_LOCK;
        ++stats_.hard_locks;
        state_out.goal_status = kGoalStatusLinkActive;
        out_slot.aim_plan = plan;
        out_slot.btn_cmd = bcmd;
        return state_out;
    }
#else
    (void)hard_move_lock;
#endif

    // ---- Tier 2: GSC HANDS Hard Aim Override (look_mode == 2: grenade/C4/mine/crate/glass)
    const bool hold_fire_hands = (in.fire_policy & kFirePolicyHoldFireHands) != 0u;
    if (in.look_mode == kLookModeOverrideHard && in.has_look_pt) {
        float hp = 0.0f, hy = 0.0f;
        planner_detail::vec_to_angles(planner_detail::v3_sub(in.look_pt, in.eye), hp, hy);
        if (s.last_view_tier != VIEW_HANDS_HARD_OVERRIDE) {
            ++s.plan_seq;
        }
        plan.view_tier = VIEW_HANDS_HARD_OVERRIDE;
        plan.plan_seq = s.plan_seq;
        plan.target_pitch = hp;
        plan.target_yaw = hy;
        plan.flick_dur_s = fastmove::clampf(static_cast<float>(prof.look_turn_ms) * 0.001f, 0.09f, 0.35f);
        plan.overshoot_frac = 0.0f;
        plan.arc_kappa = 0.0f;
        bcmd.combat_btn_active = 0u;  // HANDS owns trigger/melee!
        // WS1b: Expose live visible ground enemy through state_out.target_ent ONLY when GSC HANDS owns the
        // Tier-2 override (hold_fire_hands), never during C++ escape sprints, flash whiteout, air, or mantle stalk.
        const bool flashed_t2 = (in.special_flags & kSpecialFlagFlashed) != 0u;
        if (hold_fire_hands && !flashed_t2 && in.has_target && in.target_visible &&
            !in.is_air && !(in.mantle_look_active && in.oor_hold_fire_stalk)) {
            state_out.target_ent = in.target_ent;
        }
        s.unscoping_to_turn = false;  // reset on Tier 3 exit
        s.tier4_saccade_valid = false;
        s.air_firing = false;
        s.smoke_spray_end_ms = 0;
        s.last_low_ammo_active = false;
        s.low_ammo_hold_ms = 0;
        s.swap_cond_since_ms = -1;
        clear_post_kill_state(bot_ent);
        s.last_view_tier = VIEW_HANDS_HARD_OVERRIDE;
        out_slot.aim_plan = plan;
        out_slot.btn_cmd = bcmd;
        return state_out;
    }

    // ---- Tier 3: Combat Aim (admitted visible target, shoot_after tail, or frozen-3D kill_tail)
    //  Step 7: clear aim memory whenever is_air changes or a new aircraft visit starts,
    // even if the new target is not visible. Prevents aiming or firing at a stale sky after_point!
    const bool air_changed = (in.is_air != s.last_is_air) ||
                             (in.is_air && in.target_spawn_seq != s.last_air_id);
    if (air_changed) {
#ifndef BODY_MUTANT_AIR_KEEPS_AFTER_POINT
        s.after_valid = false;
        s.after_point = Vec3f{};
        s.after_ent = -1;
        s.after_spawn_seq = 0;
        s.after_until_ms = 0;
        s.last_seen_valid = false;
        s.last_seen_ent = -1;
        s.last_seen_spawn_seq = 0;
        s.ads_seen = false;
        s.last_target_ent = -1;
        s.last_target_spawn_seq = 0;
        s.unscoping_to_turn = false;
        s.burst_reset_until_ms = 0;
        s.air_firing = false;
        clear_post_kill_state(bot_ent);
        ++s.plan_seq;
#endif
        s.last_is_air = in.is_air;
        s.last_air_id = in.is_air ? in.target_spawn_seq : 0;
    }
    if (!in.is_air || !in.has_target || in.clip_ammo <= 0 || in.is_reloading) {
        s.air_firing = false;
    }

    const bool flashed = (in.special_flags & kSpecialFlagFlashed) != 0u;
    const bool stunned = (in.special_flags & kSpecialFlagStunnedShocked) != 0u;
    const bool last_stand = (in.special_flags & kSpecialFlagLastStand) != 0u;
    const bool prone = (in.pm_flags & 0x1u) != 0u;
    const bool crouch = (in.pm_flags & 0x2u) != 0u;

    // Low-ammo trigger discipline evaluation (OFF-by-default switch; zero comfort-box buff).
#ifdef BODY_MUTANT_LOW_AMMO_OFF_PARITY
    const bool la_switch_on = true;
#else
    const bool la_switch_on = in.low_ammo_discipline_enabled;
#endif
    const LowAmmoEval la_eval = la_switch_on
        ? eval_low_ammo_threshold(
              in.clip_ammo, in.clip_size, in.stock_ammo, in.akimbo_max_hand_ammo,
              in.weapon_role, in.is_full_auto, in.is_burst, in.is_akimbo,
              in.is_sniper, in.is_shotgun, in.is_lmg,
              in.is_air, in.is_launcher, in.is_riotshield, in.is_c4death, in.oic_one_shot)
        : LowAmmoEval{};
    const bool la_kt_active =
        low_ammo_engaged_for_seq(la_eval, prof.archetype_id, s.plan_seq, bot_ent) ||
        (la_switch_on && s.last_low_ammo_active && la_eval.active);
    const int32_t eff_kt_until_ms = effective_kill_tail_until_ms(s, in.kill_tail_until_ms, la_kt_active);

    // Frozen-3D kill_tail check (never touches respawned victim coordinates!; strictly OFF in OIC W2 and c4death)
    const bool kt_live = !flashed && !in.oic_one_shot && !in.is_c4death && in.kill_tail_active &&
                         (in.now_ms < eff_kt_until_ms) && (in.clip_ammo > 0) && !in.is_riotshield;
#ifdef BODY_MUTANT_MANTLE_OVERRIDDEN_BY_LOST_SIGHT
    const bool target_vis_live = !flashed && in.has_target && in.target_visible;
#else
    const bool target_vis_live = !flashed && in.has_target && in.target_visible &&
                                 !(in.mantle_look_active && in.oor_hold_fire_stalk);
#endif
    // After-fire and its point only count for the enemy at whom the bot fired, and only in that life. Before, it
    // turned back to the enemy before this one, and even fired there (step 1).
#if defined(BODY_MUTANT_AFTER_FIRE_AT_THE_LAST_ENEMY)
    const bool after_own = s.after_valid;
#elif defined(BODY_MUTANT_AFTER_FIRE_AT_A_NEW_LIFE)
    const bool after_own = s.after_valid && s.after_ent == in.target_ent;
#else
    const bool after_own = s.after_valid && s.after_ent == in.target_ent &&
                           s.after_spawn_seq == in.target_spawn_seq;
#endif
    const float eff_la_safe = planner_detail::effective_launcher_safe_dist(cfg_, in);
    const float la_lost_d2 = planner_detail::v3_len_sq(planner_detail::v3_sub(in.target_pt, in.eye));
    const bool launcher_corner_splash_ok =
        !flashed && !in.mantle_look_active && !hold_fire_hands &&
        in.is_offensive_launcher && !in.is_javelin && !in.is_air && !in.is_c4death &&
        (in.clip_ammo > 0) && !in.is_reloading &&
        in.has_target && !in.target_visible &&
        (in.target_no_trace_ms > 0) && (in.target_no_trace_ms <= 1200) &&
        (in.target_ent >= 0) && (s.launcher_corner_shot_ent != in.target_ent) &&
        (la_lost_d2 >= eff_la_safe * eff_la_safe) &&
        (la_lost_d2 <= 1100.0f * 1100.0f);
    const int32_t eff_lost_hold_ms = launcher_corner_splash_ok
        ? ((in.lost_hold_ms >= 0 && in.lost_hold_ms > 1200) ? in.lost_hold_ms : 1200)
        : in.lost_hold_ms;
    const int32_t eff_no_trace_look_ms = (launcher_corner_splash_ok && prof.no_trace_look_ms < 1200)
        ? 1200
        : prof.no_trace_look_ms;
#ifdef BODY_MUTANT_LOST_HOLD_IGNORED
    (void)eff_lost_hold_ms;
    const bool lost_hold_over = false;
#elif defined(BODY_MUTANT_LOST_HOLD_CUTS_AFTER_FIRE)
    const bool lost_hold_over = eff_lost_hold_ms >= 0 && in.target_no_trace_ms > eff_lost_hold_ms;
#else
    const bool lost_hold_over = eff_lost_hold_ms >= 0 && in.target_no_trace_ms > eff_lost_hold_ms &&
                                !(after_own && in.now_ms < s.after_until_ms);
#endif
#ifdef BODY_MUTANT_MANTLE_OVERRIDDEN_BY_LOST_SIGHT
    const bool target_lost_look = !flashed && in.has_target && !in.target_visible &&
                                  (in.target_no_trace_ms > 0) &&
                                  (in.target_no_trace_ms <= eff_no_trace_look_ms) && !lost_hold_over;
#else
    const bool target_lost_look = !flashed && !in.mantle_look_active && in.has_target && !in.target_visible &&
                                  (in.target_no_trace_ms > 0) &&
                                  (in.target_no_trace_ms <= eff_no_trace_look_ms) && !lost_hold_over;
#endif

    // v3 Step 1: 150-200 ms Post-Kill Settle Dip (trigger up, subtle downward mouse relax!)
    // Catch #3: unconditionally clear kill_tail_latched when !kt_live so it never leaks across target_lost_look.
    if (!kt_live && s.kill_tail_latched) {
        s.kill_tail_latched = false;
        reset_kill_tail_continuity(s);
        if (!target_vis_live && !target_lost_look && !flashed && !in.mantle_look_active) {
            s.post_kill_dip_active = true;
            s.post_kill_dip_pt = s.kill_tail_frozen_pt;
            s.post_kill_dip_until_ms = in.now_ms + 175;
            ++s.plan_seq;
        }
    }
    const bool post_kill_dip_live = !flashed && !in.mantle_look_active && !target_vis_live && !target_lost_look &&
                                    !kt_live && s.post_kill_dip_active && (in.now_ms < s.post_kill_dip_until_ms);
    if (target_vis_live || target_lost_look || kt_live || !post_kill_dip_live) {
        if (!post_kill_dip_live) s.post_kill_dip_active = false;
    }

    // v3 Step 2/4: compute effective Drives (Step 4 Brain snapshot OR Step 2 local combat fallbacks)
    if (kt_live && !s.kill_tail_latched) {
        s.last_kill_ms = in.now_ms;
        // Latch active 3 ms ViewKick pull-down before it decays so post-kill confirm beat is naturally proportional!
        if (in.recoil_v4_enabled && out_slot.recoil_state.comp_pitch > 0.05f) {
            s.latched_post_kill_pull_deg = fastmove::clampf(out_slot.recoil_state.comp_pitch * 0.25f, 0.0f, 1.8f);
        } else {
            s.latched_post_kill_pull_deg = 0.0f;
        }
    }
    update_local_drives(s, prof, in);
    const float eff_bloodlust = s.effective_bloodlust;
    const float eff_pressure = s.effective_pressure;
    const float eff_leverage = s.effective_leverage;
    const float base_conf = in.drives.has_brain_drives
        ? fastmove::clampf(in.drives.confidence_01, 0.05f, 1.0f)
        : prof.confidence_01;
    const float eff_conf = fastmove::clampf(
        base_conf + 0.20f * eff_bloodlust - 0.15f * eff_pressure + 0.10f * eff_leverage,
        0.05f, 1.0f);
    const float live_fov_deg =
        (in.ads_zoom_fov_deg > 0.0f && in.ads_frac >= 0.5f)
            ? in.ads_zoom_fov_deg
            : ((in.ads_frac >= 0.5f)
                   ? ((in.is_sniper || in.has_scope_overlay) ? 15.0f : 55.0f)
                   : 80.0f);
    const float live_zoom_scale = planner_detail::ads_zoom_sens_scale(live_fov_deg);
    const float skill_t = fastmove::clampf(static_cast<float>(prof.skill_band) * (1.0f / 7.0f), 0.0f, 1.0f);

    // Own-strafe velocity lag (70-110 ms LPF on in.velocity so sudden counter-strafes don't get robotic 0-ms lead cancel!)
    const float strafe_tau = 0.11f - 0.04f * skill_t;
    const float own_tau = prof.use_sheet ? prof.sheet.own_move_tau_s : strafe_tau;
    const float strafe_a = fastmove::clampf(0.05f / (own_tau + 0.05f), 0.0f, 1.0f);
    s.filtered_vel.x += (in.velocity.x - s.filtered_vel.x) * strafe_a;
    s.filtered_vel.y += (in.velocity.y - s.filtered_vel.y) * strafe_a;
    s.filtered_vel.z += (in.velocity.z - s.filtered_vel.z) * strafe_a;

    const bool unfair_v32 = prof.use_sheet && prof.has_skill_v32 && prof.skill_v32.unfair_override;
    const bool kt_was_firing_pre = !s.had_live_vis_for_kill || s.last_live_firing;
#ifdef BODY_MUTANT_TARGET_VIS_OVERRIDES_KILLTAIL
    (void)kt_was_firing_pre;
    const bool kt_holds_over_vis = false;
#else
    const bool kt_holds_over_vis = kt_live && !in.is_reloading && kt_was_firing_pre && !unfair_v32;
#endif
    const bool eff_vis_live = target_vis_live && !kt_holds_over_vis;
    const bool planted_posture = (prone || crouch) && (planner_detail::v3_len_sq(in.velocity) < 25.0f * 25.0f);
    const float in_tgt_dist_u = (in.target_dist_sq > 1.0f) ? std::sqrt(in.target_dist_sq) : 0.0f;

    // Populate BotBodyApiV4 RecoilPlan (written at 50 ms, consumed at 3 ms by botnav_aim_curve.hpp)
    {
        RecoilPlan rp{};
        init_default_recoil_plan(rp);
        rp.enabled = in.recoil_v4_enabled ? 1u : 0u;
        rp.weapon_seq = in.weapon_seq;
        rp.hip_pitch_min = in.vk_hip_pitch_min;
        rp.hip_pitch_max = in.vk_hip_pitch_max;
        rp.hip_yaw_min = in.vk_hip_yaw_min;
        rp.hip_yaw_max = in.vk_hip_yaw_max;
        rp.ads_pitch_min = in.vk_ads_pitch_min;
        rp.ads_pitch_max = in.vk_ads_pitch_max;
        rp.ads_yaw_min = in.vk_ads_yaw_min;
        rp.ads_yaw_max = in.vk_ads_yaw_max;
        rp.hip_center_speed = (in.vk_hip_center_speed > 10.0f) ? in.vk_hip_center_speed : 1200.0f;
        rp.ads_center_speed = (in.vk_ads_center_speed > 10.0f) ? in.vk_ads_center_speed : 1500.0f;
        rp.recoil_scale = (in.recoil_scale > 0.0f) ? in.recoil_scale : 1.0f;
        rp.zoom_scale = live_zoom_scale;
        rp.clarity_mult = fastmove::clampf(in.clarity_mult, 0.35f, 1.50f);
        rp.fire_time_s = fastmove::clampf(in.fire_time_s, 0.03f, 2.5f);
#ifdef BODY_MUTANT_WEAK_RECOIL_PULLDOWN
        rp.pull_gain = fastmove::clampf(0.28f + 0.56f * skill_t - 0.14f * eff_pressure + 0.08f * eff_conf, 0.25f, 0.92f);
#else
        // Playtest feel fix: human spray control pull_gain (Easy ~0.72, Med ~0.83-0.85, Hard ~0.92, Insane 0.98)
        rp.pull_gain = fastmove::clampf(0.68f + 0.30f * skill_t - 0.08f * eff_pressure + 0.04f * eff_conf, 0.62f, 0.98f);
#endif
        rp.pull_delay_s = fastmove::clampf(0.16f - 0.085f * skill_t + 0.025f * eff_pressure, 0.06f, 0.18f);
        if (prof.use_sheet) {
            if (prof.has_skill_v32) {
                rp.pull_gain = botskill::pull_gain_v32(prof.sheet, eff_pressure, eff_conf);
                rp.pull_delay_s = botskill::pull_delay_s_v32(prof.sheet, eff_pressure);
                if (unfair_v32 && rp.enabled != 0u) {
                    rp.enabled |= kRecoilPlanFlagUnfairYaw;
                }
                // Wasteland: 0.85x magnified-optic full-auto vertical pull penalty (ACOG/HAMR <= 42 deg).
                if (!unfair_v32 && in.is_full_auto && !in.is_sniper && in.ads_frac >= 0.5f &&
                    live_fov_deg > 0.0f && live_fov_deg <= 42.0f) {
                    rp.pull_gain *= 0.85f;
                }
                // Wasteland: trim vertical pull_gain up to 15% past 1.10x..2.0x GunReachCache reach.
                if (!unfair_v32 && in.has_target && !kt_holds_over_vis && in.gun_window_range_u > 100.0f &&
                    in_tgt_dist_u > 1.10f * in.gun_window_range_u) {
                    const float over_t = fastmove::clampf(
                        (in_tgt_dist_u / in.gun_window_range_u - 1.10f) / 0.90f, 0.0f, 1.0f);
                    rp.pull_gain *= (1.0f - 0.15f * over_t);
                }
            } else {
                rp.pull_gain = botskill::pull_gain(prof.sheet, eff_pressure, eff_conf);
                rp.pull_delay_s = botskill::pull_delay_s(prof.sheet, eff_pressure);
            }
        }
        rp.gun_kick_pitch = in.gun_kick_pitch;
        rp.gun_kick_yaw = in.gun_kick_yaw;
        rp.flinch_pitch = in.flinch_pitch;
        rp.flinch_roll = in.flinch_roll;
        rp.flinch_time_ms = in.flinch_time_ms;
        rp.rng_seed = s.rng_state;
        // Believable Shooting Pillars 2 & 3: enable zero-ABI kRecoilPlanFlagFlinchV2 + tier bucket + Focus flag
        // when bots_human_gunplay_v2 == 1 (Unfair stays legacy!).
        if (in.human_gunplay_v2 && !unfair_v32 && rp.enabled != 0u) {
            const botskill::HumanGunplayV2Params hg_rp = prof.has_skill_v32
                ? botskill::human_gunplay_v2_params(
                      prof.skill_v32.aim, prof.skill_v32.reflexes, prof.skill_v32.steadiness,
                      prof.skill_v32.game_sense, prof.skill_v32.calm_feet, false)
                : botskill::human_gunplay_v2_params(50.0f, 50.0f, 50.0f, 50.0f, false, false);
            rp.enabled |= kRecoilPlanFlagFlinchV2 |
                          ((static_cast<uint32_t>(hg_rp.flinch_tier_bucket) & 0x7u) << kRecoilPlanFlinchTierShift);
            if (in.flinch_view_kick_scale > 0.01f && in.flinch_view_kick_scale <= 0.75f) {
                rp.enabled |= kRecoilPlanFlagFocusHalf;
            }
        }
        out_slot.recoil_plan = rp;
    }

    if (target_vis_live || target_lost_look || kt_live || post_kill_dip_live) {
        s.smoke_spray_end_ms = 0;
        plan.view_tier = VIEW_COMBAT_AIM;
        s.tier4_saccade_valid = false;
        if (live_fov_deg <= 30.0f || in.has_scope_overlay || in.is_sniper) {
            plan.plan_flags |= kAimPlanFlagScopedOptic;
        }

        // Effective aim time (stunned/shocked slows to 1.0 s; ADS slows by ads_aimspeed_multi except Unfair)
        float eff_aim_t = stunned ? 1.0f : prof.aim_time_s;
        if (!unfair_v32) {
            eff_aim_t *= (1.0f + prof.ads_aimspeed_multi * in.ads_frac);
        }
        plan.spring_params.aim_time = fastmove::clampf(eff_aim_t, 0.05f, 1.5f);

        Vec3f aim_pt{};
        Vec3f aim_vel{};
        float dist_sq = 0.0f;
        bool allow_tail_fire = false;
        bool gl_ballistic_used = false;
        float gl_ballistic_tp = 0.0f;
        float gl_ballistic_ty = 0.0f;

        if (post_kill_dip_live) {
            // 175 ms Post-Kill Confirm Beat:
            // Keep Tier 3 active with trigger UP and 0.0 deg calm confirm hold on flat/single-shot kills,
            // OR proportional recoil x fire-rate x zoom_scale pull-down from live 3 ms ViewKick comp_pitch!
            float tp = 0.0f, ty = 0.0f;
            planner_detail::vec_to_angles(planner_detail::v3_sub(s.post_kill_dip_pt, in.eye), tp, ty);
            float pull_deg = (in.post_kill_recoil_pull_deg > 0.0f)
                ? in.post_kill_recoil_pull_deg
                : s.latched_post_kill_pull_deg;
            pull_deg = fastmove::clampf(pull_deg, 0.0f, 2.5f);
#ifdef BODY_MUTANT_FLAT_GUN_POST_KILL_DIVE
            // Mutant M8: reintroduces bogus hardcoded +2.2 deg floor plunge on flat/single-shot kills!
            pull_deg = 2.2f;
#elif defined(BODY_MUTANT_POSTKILL_PULL_IGNORES_GUN)
            // Mutant M12: applies constant +1.1 deg pull-down regardless of gun/RPM/comp_pitch!
            pull_deg = 1.1f;
#endif
            plan.plan_seq = s.plan_seq;
            plan.target_pitch = detail::clamp_pitch(tp + pull_deg);
            plan.target_yaw = fastmove::angle_clamp_180(ty);
            plan.target_vel_pitch = 0.0f;
            plan.target_vel_yaw = 0.0f;
            plan.flick_dur_s = 0.175f;
            plan.overshoot_frac = 0.0f;
            plan.arc_kappa = 0.0f;
            plan.plan_flags |= kAimPlanFlagPostKillDip | pack_mouse_sens_flag(prof.mouse_sens);
            bcmd.combat_btn_active = 0u;  // trigger strictly UP during post-kill confirm beat!
            s.unscoping_to_turn = false;
            s.last_view_tier = VIEW_COMBAT_AIM;
            out_slot.aim_plan = plan;
            out_slot.btn_cmd = bcmd;
            return state_out;
        }

        bool kt_was_firing = false;
        if (eff_vis_live) {
            s.kill_tail_latched = false;
            s.post_kill_dip_active = false;
            // Cap velocity lead per _bot_aim.gsc:398-410, 2184-2208 (uses 70-110 ms LPF own-strafe vel!),
            // scaled smoothly by Aim skill when v3.2 skill sheet is active (100% on Unfair).
            float lead_s = fastmove::clampf(static_cast<float>(prof.aim_lead_ms) * 0.001f, 0.0f, 0.25f);
            if (prof.use_sheet && prof.has_skill_v32) {
                lead_s *= botskill::aim_lead_scale(prof.skill_v32.aim, prof.skill_v32.unfair_override);
            }
            const Vec3f pred_eye = planner_detail::v3_add(in.eye, planner_detail::v3_scale(s.filtered_vel, lead_s));
            aim_pt = planner_detail::v3_add(in.target_pt, planner_detail::v3_scale(in.target_vel, lead_s));
            aim_vel = in.target_vel;
            dist_sq = (in.target_dist_sq > 0.0f)
                          ? in.target_dist_sq
                          : planner_detail::v3_len_sq(planner_detail::v3_sub(aim_pt, pred_eye));

            // Detect new target / respawn / tier transition -> bump plan_seq for fresh flick
            if (s.last_view_tier != VIEW_COMBAT_AIM ||
                s.last_target_ent != in.target_ent ||
                s.last_target_spawn_seq != in.target_spawn_seq) {
                ++s.plan_seq;
                s.last_target_ent = in.target_ent;
                s.last_target_spawn_seq = in.target_spawn_seq;
                s.ads_seen = false;
                s.unscoping_to_turn = false;  // reset on target change
                s.melee_panic_since_ms = -1;
                reset_panic_state(s);
                reset_kill_tail_continuity(s);
            }
            state_out.target_ent = in.target_ent;
            if (!in.is_air) {
                s.last_seen_valid = true;
                s.last_seen_ent = in.target_ent;
                s.last_seen_spawn_seq = in.target_spawn_seq;
                s.last_seen_ms = in.now_ms;
                s.last_seen_pos = in.target_pt;
            }

            // Reset 1-shot corner-splash latch when target reappears or changes
            s.launcher_corner_shot_ent = -1;

            // Weapon-distinct offensive launcher aiming:
            // - XM25 (is_xm25): flat center-mass / cover-edge direct aim (never -18 u floor drop).
            // - Arcing GLs (is_arcing_gl): skip -18 u drop past 450 u and solve true ballistic pitch
            //   under v0 = fwd * projSpeed + (0, 0, projSpeedUp), g = 800 u/s^2.
            // - Shoulder rockets (RPG/SMAW): -18 u floor/wall splash aim >= 350 u.
#ifdef BODY_MUTANT_ARCING_GL_AIMS_DOWN_FAR
            const bool arcing_gl_drop_skip = false;
            const bool arcing_gl_ballistic_on = false;
#else
            const bool arcing_gl_drop_skip = in.is_arcing_gl && (dist_sq > 450.0f * 450.0f);
            const bool arcing_gl_ballistic_on = in.is_arcing_gl && (in.proj_speed_ups > 1.0f);
#endif
            if (in.is_offensive_launcher && !in.is_javelin && !in.is_xm25 &&
                dist_sq >= 350.0f * 350.0f && !arcing_gl_drop_skip) {
                aim_pt.z -= 18.0f;
            }
            // Believable Shooting #1: Mid-chest (sternum) aim (~5 u below high collarbone j_spineupper)
            // when clear upper torso is visible (skip head-only peek, prone target, intentional head-aim, snipers, launchers, Unfair).
            const botskill::HumanGunplayV2Params hg_v2 = (in.human_gunplay_v2 && !unfair_v32)
                ? (prof.has_skill_v32
                    ? botskill::human_gunplay_v2_params(
                          prof.skill_v32.aim, prof.skill_v32.reflexes, prof.skill_v32.steadiness,
                          prof.skill_v32.game_sense, prof.skill_v32.calm_feet, false)
                    : botskill::human_gunplay_v2_params(50.0f, 50.0f, 50.0f, 50.0f, false, false))
                : botskill::HumanGunplayV2Params{};
#ifndef BODY_MUTANT_STERNUM_SHIFT_DISABLED
            // Gate sternum drop on lower-body/pelvis clearance so bots never
            // shoot a window sill / waist-high cover lip, and halve the drop on crouched targets!
            if (hg_v2.active && !in.is_air && !in.is_launcher && !in.is_sniper && !in.small_point_target &&
                in.target_bone_idx == 0 && !in.target_head_only_peek && !in.target_is_prone &&
                in.target_lower_body_clear) {
                aim_pt.z -= in.target_is_crouched ? 2.5f : 5.0f;
            }
#endif
            // WS1 #4: Exposed intentional kBoneHead aim shifts down -2.5 u to chin/neck junction
            // (real target_head_only_peek cover peeks, snipers, launchers, and air targets stay 100% untouched!).
            const bool exposed_head_aim = !in.is_air && !in.is_launcher && !in.is_sniper &&
                                          (in.target_bone_idx == 1) && !in.target_head_only_peek;
#ifdef BODY_MUTANT_HEAD_AIM_SHIFTS_UP
            if (exposed_head_aim) {
                aim_pt.z += 2.5f;
            }
#else
            if (exposed_head_aim) {
                aim_pt.z -= 2.5f;
            }
#endif
            s.had_live_vis_for_kill = true;
            s.has_last_live_aim_pt = true;
            s.last_live_aim_pt = aim_pt;

            float tp = 0.0f, ty = 0.0f;
            planner_detail::vec_to_angles(planner_detail::v3_sub(aim_pt, pred_eye), tp, ty);
            if (arcing_gl_ballistic_on) {
                float gl_p = tp;
                if (planner_detail::solve_gl_ballistic_pitch(
                        pred_eye, aim_pt, in.proj_speed_ups, in.proj_speed_up_ups, gl_p)) {
                    tp = gl_p;
                    gl_ballistic_used = true;
                    gl_ballistic_tp = tp;
                    gl_ballistic_ty = ty;
                }
            }

            // Compute & LATCH ABCurves-ProDMP v3 parameters + Target Comfort Box strictly ONCE per plan_seq!
            // (Fixes Bug #3: never re-rolls RNG every 50 ms!)
            const float cur_p_0 = out_slot.aim_state.initialized ? out_slot.aim_state.live_view.pitch : in.viewangles.x;
            const float cur_y_0 = out_slot.aim_state.initialized ? out_slot.aim_state.live_view.yaw : in.viewangles.y;
            const float ep0 = fastmove::angle_clamp_180(tp - cur_p_0);
            const float ey0 = fastmove::angle_clamp_180(ty - cur_y_0);
            const float err0 = std::sqrt(ep0 * ep0 + ey0 * ey0);
#ifdef BODY_MUTANT_CURVE_RNG_REROLL_50MS
            const bool need_roll = true;
#else
            const bool need_roll = (s.latched_curve_seq != s.plan_seq);
#endif
            if (need_roll) {
                s.engage_start_ms = in.now_ms;
                s.comfort_drift_ms = in.now_ms;
                s.latched_curve_seq = s.plan_seq;
                planner_detail::roll_flick(
                    prof, eff_aim_t, err0, dist_sq, eff_pressure, eff_conf, s.rng_state,
                    s.latched_flick_dur_s, s.latched_arc_kappa, s.latched_overshoot_frac,
                    s.latched_rev_lag_s, s.latched_curve_flags, s.latched_comfort_p, s.latched_comfort_y,
                    live_fov_deg, in.weapon_role, planted_posture, in.gun_window_range_u);
                if (in.small_point_target) {
                    s.latched_comfort_p = 0.0f;
                    s.latched_comfort_y = 0.0f;
                } else if (hg_v2.active && !in.is_launcher && prof.use_sheet && prof.has_skill_v32 && prof.aim_error_deg > 0.0f) {
                    // re-sample initial comfort box using comfort_box_deg_v2 (earlier floor, spatial floor, moving, head-only).
                    float c_hy = 0.5f, c_hp = 0.4f;
                    const float d_u = (dist_sq > 1.0f) ? std::sqrt(dist_sq) : 500.0f;
                    const float zoom_scale = planner_detail::ads_zoom_sens_scale(live_fov_deg);
                    const float bot_spd2d = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
                    botskill::comfort_box_deg_v2(prof.sheet, prof.skill_v32.aim, false, prof.aim_error_deg,
                                                 eff_conf, eff_pressure, d_u, zoom_scale, c_hy, c_hp,
                                                 in.weapon_role, planted_posture, prof.skill_v32.steadiness,
                                                 in.gun_window_range_u, bot_spd2d, in.target_head_only_peek, hg_v2);
#ifndef BODY_MUTANT_HEAD_AIM_NO_COMFORT_TIGHTEN
                    if (exposed_head_aim) {
                        c_hy *= 0.70f;
                        c_hp *= 0.70f;
                    }
#endif
                    std::uint32_t ih = (s.plan_seq * 2654435761u) ^ (static_cast<std::uint32_t>(bot_ent) * 2246822519u) ^ 0x1B873593u;
                    ih = (ih ^ (ih >> 16)) * 0x45d9f3bu;
                    const float iang = static_cast<float>(ih & 0xFFFFu) * (2.0f * kAimPi / 65536.0f);
                    const float irad = std::sqrt(static_cast<float>((ih >> 16) & 0xFFFFu) / 65535.0f);
                    s.latched_comfort_p = std::cos(iang) * (irad * c_hp);
                    s.latched_comfort_y = std::sin(iang) * (irad * c_hy);
                } else {
#ifndef BODY_MUTANT_HEAD_AIM_NO_COMFORT_TIGHTEN
                    if (exposed_head_aim) {
                        s.latched_comfort_p *= 0.70f;
                        s.latched_comfort_y *= 0.70f;
                    }
#endif
                }
                // Restored p.spin 360 flair (Quickscoper/Gremlin on unaware targets; 0% on Unc calm_feet)
                const bool calm_feet_spin = prof.has_skill_v32 && prof.skill_v32.calm_feet;
                if (prof.use_sheet && prof.has_style_v2 && prof.style_v2.spin_360_pct > 0u &&
                    !calm_feet_spin && !last_stand && !in.is_c4death && !in.small_point_target &&
                    in.target_unaware && !in.is_air &&
                    dist_sq >= 180.0f * 180.0f && in.clip_ammo > 0) {
                    std::uint32_t sh = (s.plan_seq * 2654435761u) ^
                                       (static_cast<std::uint32_t>(in.target_ent) * 2246822519u) ^
                                       (static_cast<std::uint32_t>(bot_ent) * 668265263u);
                    sh = (sh ^ (sh >> 16)) * 0x45d9f3bu;
                    if ((sh % 100u) < static_cast<std::uint32_t>(prof.style_v2.spin_360_pct)) {
                        s.spin_360_start_ms = in.now_ms;
                        s.spin_360_until_ms = in.now_ms + 300;
                        s.spin_360_dir = ((sh & 0x100u) != 0u) ? 1.0f : -1.0f;
                    } else {
                        s.spin_360_until_ms = -100000;
                    }
                } else {
                    s.spin_360_until_ms = -100000;
                }
                // Universal Opening Lock-In Whiffs: first rounds beside the torso that walk in over miss_walk_ms.
                // Uses an independent hash so s.rng_state stays bit-identical when miss_side_u == 0.
                if (!in.small_point_target && prof.use_sheet && prof.sheet.miss_side_u > 0.0f && prof.sheet.miss_walk_ms > 0) {
                    std::uint32_t mh = (s.plan_seq * 2654435761u) ^
                                       (static_cast<std::uint32_t>(in.target_ent) * 2246822519u) ^
                                       (static_cast<std::uint32_t>(in.target_spawn_seq) * 3266489917u) ^
                                       (static_cast<std::uint32_t>(prof.archetype_id) * 668265263u);
                    mh = (mh ^ (mh >> 16)) * 0x45d9f3bu;
                    bool apply_whiff = true;
                    float oic_side_scale = 1.0f;
                    if (prof.has_skill_v32) {
                        const bool target_moving = planner_detail::v3_len_sq(in.target_vel) > (90.0f * 90.0f);
                        const float eff_turn_err0 =
                            (hg_v2.active && in.ambush_initial_err_deg > err0) ? in.ambush_initial_err_deg : err0;
                        const bool hard_flick = (eff_turn_err0 > 25.0f);
                        const bool is_ready_angle = (in.ads_frac >= 0.80f) && (eff_turn_err0 <= 12.0f);
                        float whiff_p = botskill::opening_whiff_prob(
                            prof.skill_v32.aim, is_ready_angle, target_moving, hard_flick,
                            prof.skill_v32.unfair_override);
                        if (in.oic_one_shot && prof.skill_v32.aim >= 75.0f) {
                            // W2 OIC: trim Elite opening whiffs further (Legend/Unfair already 0.0).
                            whiff_p *= 0.45f;
                            oic_side_scale = 0.60f;
                        }
                        const std::uint32_t mp = (mh ^ 0xA5A5A5A5u) * 0x27d4eb2du;
                        const float u_prob = static_cast<float>((mp >> 16) & 0xFFFFu) / 65535.0f;
                        apply_whiff = (u_prob < whiff_p);
                    }
                    if (apply_whiff) {
                        const float side_sign = (mh & 1u) ? 1.0f : -1.0f;
                        const float u1 = static_cast<float>((mh >> 1) & 0x7FFFu) / 32767.0f;
                        const float u2 = static_cast<float>((mh >> 16) & 0xFFFFu) / 65535.0f;
                        float side_u = prof.sheet.miss_side_u * oic_side_scale * (0.75f + 0.50f * u1);
                        if (hg_v2.active && !in.oic_one_shot && hg_v2.opening_whiff_min_u > 0.0f &&
                            side_u < hg_v2.opening_whiff_min_u) {
                            // #4: floor opening-whiff offset cleanly above 11 u torso half-width!
                            side_u = hg_v2.opening_whiff_min_u * (1.0f + 0.20f * u1);
                        }
                        const float vert_u = (u2 - 0.5f) * 14.0f;
                        const float d_u = (dist_sq > 3600.0f) ? std::sqrt(dist_sq) : 60.0f;
                        s.latched_miss_y = fastmove::clampf(
                            side_sign * std::atan2(side_u, d_u) * fastmove::kRad2Deg, -6.0f, 6.0f);
                        s.latched_miss_p = fastmove::clampf(
                            std::atan2(vert_u, d_u) * fastmove::kRad2Deg, -3.0f, 3.0f);
                        s.miss_walk_elapsed_ms = 0;
                    } else {
                        s.latched_miss_y = 0.0f;
                        s.latched_miss_p = 0.0f;
                        s.miss_walk_elapsed_ms = 0;
                    }
                } else {
                    s.latched_miss_y = 0.0f;
                    s.latched_miss_p = 0.0f;
                    s.miss_walk_elapsed_ms = 0;
                }
            }

            // Beginner "Bad Hands" Panic (Rookie, Casual & Actual Bot):
            // Track initial orient angle during orient_only with panic timers OFF, then latch on the FIRST
            // fire-ready frame so Windshield-Wiper, Delayed ADS, and Recoil Climb execute while firing!
            {
                const bool vis_orient_only = in.target_orient_only && !in.target_fire_ready;
                if (vis_orient_only) {
                    if (err0 > s.orient_initial_err_deg) {
                        s.orient_initial_err_deg = err0;
                        s.orient_initial_dir_yaw = (ey0 < 0.0f) ? -1.0f : 1.0f;
                    }
                }
#ifdef BODY_MUTANT_SILENT_FLAIL_ON_ORIENT
                const bool try_latch_panic = (s.panic_fire_start_ms < 0);
#else
                const bool try_latch_panic = (!vis_orient_only && s.panic_fire_start_ms < 0);
#endif
                if (try_latch_panic) {
                    s.panic_fire_start_ms = in.now_ms;
                    const botskill::StartledPanicParams sp = (prof.use_sheet && prof.has_skill_v32)
                        ? botskill::startled_panic_params(
                              prof.skill_v32.steadiness, prof.skill_v32.habits, prof.archetype_id,
                              prof.skill_v32.calm_feet, prof.skill_v32.unfair_override)
                        : botskill::StartledPanicParams{};
                    float peak_err0 = (s.orient_initial_err_deg > err0) ? s.orient_initial_err_deg : err0;
                    if (hg_v2.active && in.ambush_initial_err_deg > peak_err0) {
                        peak_err0 = in.ambush_initial_err_deg;
                    }
                    const bool is_ready_angle = (in.ads_frac >= 0.80f) && (peak_err0 <= 12.0f);
                    if (sp.enabled && !is_ready_angle && !in.oic_one_shot && !in.is_riotshield && !in.is_air && !in.small_point_target) {
                        s.panic_active = true;
                        s.panic_recoil_delay_add_s = sp.recoil_delay_add_s;
                        s.panic_cone_deg = sp.panic_cone_deg;
                        s.panic_sniper_cone_deg = sp.sniper_hip_cone_deg;
                        s.panic_semi_cd_mult = sp.semi_cd_mult;
                        s.panic_window_ms = sp.panic_window_ms;
                        s.panic_recoil_window_ms = sp.recoil_window_ms;

                        std::uint32_t ph = (s.plan_seq * 2654435761u) ^
                                           (static_cast<std::uint32_t>(in.target_ent) * 2246822519u) ^
                                           (static_cast<std::uint32_t>(in.target_spawn_seq) * 3266489917u) ^
                                           (static_cast<std::uint32_t>(bot_ent) * 668265263u) ^ 0x51A7E1Du;
                        auto next_u = [&]() noexcept -> float {
                            ph = (ph ^ (ph >> 16)) * 0x45d9f3bu;
                            ph = (ph ^ (ph >> 16)) * 0x45d9f3bu;
                            return static_cast<float>((ph >> 8) & 0xFFFFFFu) * (1.0f / 16777215.0f);
                        };
                        if (next_u() < sp.ads_delay_chance) {
                            const float u_d = next_u();
                            s.panic_ads_delay_ms = sp.ads_delay_min_ms +
                                static_cast<int32_t>(static_cast<float>(sp.ads_delay_max_ms - sp.ads_delay_min_ms) * u_d + 0.5f);
                        } else {
                            s.panic_ads_delay_ms = 0;
                        }
                        s.panic_sniper_hip = in.is_sniper && (next_u() < sp.sniper_hip_chance);
#ifdef BODY_MUTANT_PANIC_LAUNCHER_ALLOWS_JAVELIN
                        const bool dumb_fire_ok = in.is_launcher;
#else
                        const bool dumb_fire_ok = in.is_offensive_launcher && !in.is_javelin;
#endif
                        s.panic_launcher_hip = dumb_fire_ok && (next_u() < sp.launcher_hip_chance);

                        if (peak_err0 > 15.0f) {
                            ++s.plan_seq;
                            s.latched_curve_seq = s.plan_seq;
                            s.panic_flail_active = true;
                            const float u_ov = next_u();
                            float ov = sp.overshoot_min + (sp.overshoot_max - sp.overshoot_min) * u_ov;
                            if (sp.undershoot_bias && next_u() < 0.35f) {
                                ov = -0.22f;
                            }
                            s.latched_overshoot_frac = ov;
                            const float ksign = (next_u() < 0.5f) ? -1.0f : 1.0f;
                            s.latched_arc_kappa = fastmove::clampf(
                                ksign * (0.09f + 0.06f * next_u()) * sp.wiper_mult, -0.16f, 0.16f);
                            const float orig_dir = (s.orient_initial_err_deg > err0)
                                ? s.orient_initial_dir_yaw
                                : ((ey0 < 0.0f) ? -1.0f : 1.0f);
                            s.latched_curve_flags =
                                (s.latched_curve_flags & ~(kAimPlanFlagPanicFlail | kAimPlanFlagPanicDirNeg |
                                                           kAimPlanPanicMinErrMask | kAimPlanFlagPanicCap16)) |
                                pack_panic_flail_flags(peak_err0, orig_dir, sp.overshoot_cap_deg);
                            s.latched_miss_y = 0.0f;
                            s.latched_miss_p = 0.0f;
                        }
                    }
                    // Believable Shooting #3: Universal "Eyes First, Crosshair Second" on ANY unexpected
                    // wide turn (>25 deg) for Regular..Legend + Unc (both mid-duel switches & roaming ambushes; Unfair exempt).
#ifndef BODY_MUTANT_NO_HASTY_TURN_BLOOM
                    if (hg_v2.active && !is_ready_angle && !in.oic_one_shot && !in.is_riotshield && !in.is_air &&
                        !in.small_point_target && peak_err0 > 25.0f) {
                        s.hasty_turn_bloom_start_ms = in.now_ms;
                        s.hasty_turn_bloom_deg = hg_v2.hasty_turn_bloom_deg;
                        s.hasty_turn_bloom_dur_ms = hg_v2.hasty_turn_bloom_ms;
                        // Allow opening-whiff roll on unexpected >25 deg turns (if not already whiffing or panic-flailing)
                        if (!s.panic_flail_active && !in.is_launcher && prof.use_sheet && prof.has_skill_v32 &&
                            hg_v2.opening_whiff_min_u > 0.0f && s.latched_miss_y == 0.0f && s.latched_miss_p == 0.0f) {
                            std::uint32_t wh = (s.plan_seq * 2246822519u) ^
                                               (static_cast<std::uint32_t>(in.target_ent) * 3266489917u) ^
                                               (static_cast<std::uint32_t>(in.now_ms) * 668265263u);
                            wh = (wh ^ (wh >> 16)) * 0x45d9f3bu;
                            const float u_p = static_cast<float>((wh >> 16) & 0xFFFFu) / 65535.0f;
                            const float w_prob = botskill::opening_whiff_prob(
                                prof.skill_v32.aim, false, false, true, false);
                            if (u_p < w_prob) {
                                const float side_s = (wh & 1u) ? 1.0f : -1.0f;
                                const float u1 = static_cast<float>((wh >> 1) & 0x7FFFu) / 32767.0f;
                                const float side_u = hg_v2.opening_whiff_min_u * (1.0f + 0.25f * u1);
                                const float d_u = (dist_sq > 3600.0f) ? std::sqrt(dist_sq) : 60.0f;
                                s.latched_miss_y = fastmove::clampf(
                                    side_s * std::atan2(side_u, d_u) * fastmove::kRad2Deg, -6.0f, 6.0f);
                                s.miss_walk_elapsed_ms = 0;
                            }
                        }
                        // on unexpected >45 deg turns where P0/orient already turned partway (err0 < 18 deg),
                        // arm crisp kAimPlanFlagHastyOvershoot ONLY when camera has NOT already crossed past target!
                        float orig_dir_yaw = (ey0 < 0.0f) ? -1.0f : 1.0f;
                        if (in.ambush_initial_err_deg >= s.orient_initial_err_deg &&
                            in.ambush_initial_err_deg > err0 && std::fabs(in.ambush_initial_dir_yaw) > 1e-3f) {
                            orig_dir_yaw = (in.ambush_initial_dir_yaw < 0.0f) ? -1.0f : 1.0f;
                        } else if (s.orient_initial_err_deg > err0) {
                            orig_dir_yaw = s.orient_initial_dir_yaw;
                        }
                        if (!s.panic_flail_active && peak_err0 > 45.0f && err0 < 18.0f &&
                            (ey0 * orig_dir_yaw > -1.0f)) {
                            const float sa = prof.has_skill_v32 ? fastmove::clampf(prof.skill_v32.aim, 0.0f, 100.0f) : 50.0f;
                            const float base_ov = (sa <= 50.0f)
                                ? (6.5f - 1.5f * (sa * 0.02f))
                                : (5.0f - 2.4f * ((sa - 50.0f) * 0.02f));
                            const float ang_t = fastmove::clampf((peak_err0 - 45.0f) / 135.0f, 0.0f, 1.0f);
                            const float ov_deg = fastmove::clampf(base_ov * (0.85f + 0.35f * ang_t), 2.0f, 7.25f);
                            ++s.plan_seq;
                            s.latched_curve_seq = s.plan_seq;
                            s.latched_curve_flags =
                                (s.latched_curve_flags & ~(kAimPlanFlagPanicFlail | kAimPlanFlagHastyOvershoot |
                                                           kAimPlanFlagPanicDirNeg | kAimPlanPanicMinErrMask |
                                                           kAimPlanFlagPanicCap16)) |
                                pack_hasty_overshoot_flags(ov_deg, orig_dir_yaw);
                        }
                    }
#endif
                }
                const int32_t panic_el = (s.panic_active && s.panic_fire_start_ms >= 0)
                    ? (in.now_ms - s.panic_fire_start_ms)
                    : 100000;
                if (s.panic_active && panic_el >= 0 && panic_el < s.panic_recoil_window_ms &&
                    out_slot.recoil_plan.enabled != 0u) {
                    out_slot.recoil_plan.pull_delay_s = fastmove::clampf(
                        out_slot.recoil_plan.pull_delay_s + s.panic_recoil_delay_add_s, 0.04f, 0.60f);
                    out_slot.recoil_plan.pull_gain *= 0.50f;
                }
            }

            // Wasteland: active-combat bush scatter & wander while target_degraded (Thermal/Unfair exempt).
            const bool degraded_combat = in.target_degraded && !unfair_v32 &&
                                         ((in.special_flags & kSpecialFlagThermalSmoke) == 0u);
            const botskill::DegradedCombatParams dcp = degraded_combat
                ? botskill::degraded_combat_params(prof.has_skill_v32 ? prof.skill_v32.aim : 50.0f, unfair_v32)
                : botskill::DegradedCombatParams{1.0f, 1.0f};
            // Gentle ~0.4 s comfort-box re-drift during sustained fire (~0.3 s active wander when target_degraded).
            const int32_t drift_cadence_ms = degraded_combat ? 300 : 400;
            if (!in.small_point_target && !in.is_launcher && prof.use_sheet && prof.has_skill_v32 && !prof.skill_v32.unfair_override &&
                prof.aim_error_deg > 0.0f && (in.now_ms - s.comfort_drift_ms) >= drift_cadence_ms &&
                (degraded_combat || (in.now_ms - s.engage_start_ms) >= 400)) {
                s.comfort_drift_ms = in.now_ms;
                float c_hy = 0.5f, c_hp = 0.4f;
                const float d_u = (dist_sq > 1.0f) ? std::sqrt(dist_sq) : 500.0f;
                const float zoom_scale = planner_detail::ads_zoom_sens_scale(live_fov_deg);
                if (hg_v2.active) {
                    const float bot_spd2d = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
                    botskill::comfort_box_deg_v2(prof.sheet, prof.skill_v32.aim, false, prof.aim_error_deg,
                                                 eff_conf, eff_pressure, d_u, zoom_scale, c_hy, c_hp,
                                                 in.weapon_role, planted_posture, prof.skill_v32.steadiness,
                                                 in.gun_window_range_u, bot_spd2d, in.target_head_only_peek, hg_v2);
                } else {
                    botskill::comfort_box_deg_v32(prof.sheet, prof.skill_v32.aim, false, prof.aim_error_deg,
                                                  eff_conf, eff_pressure, d_u, zoom_scale, c_hy, c_hp,
                                                  in.weapon_role, planted_posture, prof.skill_v32.steadiness,
                                                  in.gun_window_range_u);
                }
#ifndef BODY_MUTANT_HEAD_AIM_NO_COMFORT_TIGHTEN
                if (exposed_head_aim) {
                    c_hy *= 0.70f;
                    c_hp *= 0.70f;
                }
#endif
                std::uint32_t dh = (s.plan_seq * 2654435761u) ^
                                   (static_cast<std::uint32_t>(in.now_ms / drift_cadence_ms) * 2246822519u) ^
                                   (static_cast<std::uint32_t>(bot_ent) * 3266489917u);
                dh = (dh ^ (dh >> 16)) * 0x45d9f3bu;
                const float ang = static_cast<float>(dh & 0xFFFFu) * (2.0f * kAimPi / 65536.0f);
                const float rad = std::sqrt(static_cast<float>((dh >> 16) & 0xFFFFu) / 65535.0f);
                const float np = std::cos(ang) * (rad * c_hp);
                const float ny = std::sin(ang) * (rad * c_hy);
#ifndef BODY_MUTANT_COMFORT_DRIFT_COLLAPSES
                if (hg_v2.active) {
                    // #2: variance-preserving AR(1) drift (sqrt(1 - 0.45^2) = 0.893), clamped to ellipse!
                    float dp = 0.45f * s.latched_comfort_p + 0.893f * np;
                    float dy = 0.45f * s.latched_comfort_y + 0.893f * ny;
                    const float inv_hp = (c_hp > 1e-4f) ? (1.0f / c_hp) : 1.0f;
                    const float inv_hy = (c_hy > 1e-4f) ? (1.0f / c_hy) : 1.0f;
                    const float ell = (dp * inv_hp) * (dp * inv_hp) + (dy * inv_hy) * (dy * inv_hy);
                    if (ell > 1.0f) {
                        const float sc = 1.0f / std::sqrt(ell);
                        dp *= sc;
                        dy *= sc;
                    }
                    s.latched_comfort_p = dp;
                    s.latched_comfort_y = dy;
                } else
#endif
                {
                    s.latched_comfort_p = 0.45f * s.latched_comfort_p + 0.55f * np;
                    s.latched_comfort_y = 0.45f * s.latched_comfort_y + 0.55f * ny;
                }
            }

            // Apply per-engagement Target Comfort Box (widened by skill-scaled dcp.spread_mult while target_degraded)
            if (!in.small_point_target && !in.is_launcher && prof.aim_error_deg > 0.0f) {
#ifdef BODY_MUTANT_DEGRADED_IGNORES_SCATTER
                const float deg_sc = 1.0f;
#else
                const float deg_sc = dcp.spread_mult;
#endif
                s.last_live_comfort_p = s.latched_comfort_p * deg_sc;
                s.last_live_comfort_y = s.latched_comfort_y * deg_sc;
#ifdef BODY_MUTANT_LOW_AMMO_BUFFS_COMFORT
                if (la_eval.active) {
                    s.last_live_comfort_p *= 0.45f;
                    s.last_live_comfort_y *= 0.45f;
                }
#endif
                tp = detail::clamp_pitch(tp + s.last_live_comfort_p);
                ty = fastmove::angle_clamp_180(ty + s.last_live_comfort_y);
            } else {
                s.last_live_comfort_p = 0.0f;
                s.last_live_comfort_y = 0.0f;
            }
            // Apply beginner miss offset (walks linearly to 0 over miss_walk_ms while firing).
            if (!in.small_point_target && !in.is_launcher && prof.use_sheet && prof.sheet.miss_side_u > 0.0f && prof.sheet.miss_walk_ms > 0) {
#ifndef SKILL_MUTANT_NO_BEGINNER_MISS
                const float walk_t = fastmove::clampf(
                    static_cast<float>(s.miss_walk_elapsed_ms) / static_cast<float>(prof.sheet.miss_walk_ms),
                    0.0f, 1.0f);
                const float rem = 1.0f - walk_t;
                tp = detail::clamp_pitch(tp + s.latched_miss_p * rem);
                ty = fastmove::angle_clamp_180(ty + s.latched_miss_y * rem);
#endif
            }

            // Difficulty v3.2 Unc whiskey_sway: gentle first-shot pitch/yaw sway + subtle turn inertia
            const bool whiskey_on = prof.use_sheet &&
                ((prof.has_skill_v32 && prof.skill_v32.whiskey_sway) ||
                 (prof.has_style_v2 && prof.style_v2.whiskey_sway));
            if (!in.small_point_target && !in.is_launcher && whiskey_on) {
                const std::uint32_t wseed = (s.plan_seq * 2654435761u) ^
                                            (static_cast<std::uint32_t>(bot_ent) * 2246822519u);
                const botskill::WhiskeySwayOut ws =
                    botskill::eval_whiskey_sway(true, in.now_ms - s.engage_start_ms, wseed);
                tp = detail::clamp_pitch(tp + ws.pitch_offset_deg);
                ty = fastmove::angle_clamp_180(ty + ws.yaw_offset_deg);
            }

            // Active p.spin 360 flair sweep (cancels instantly if bot takes damage, target turns, or small_point_target)
            if (in.now_ms < s.spin_360_until_ms) {
                if (in.small_point_target || in.took_damage_ms >= s.spin_360_start_ms ||
                    (!in.target_unaware && (in.now_ms - s.spin_360_start_ms) >= 100)) {
                    s.spin_360_until_ms = -100000;
                } else {
                    const float prog = fastmove::clampf(
                        static_cast<float>(in.now_ms - s.spin_360_start_ms) * (1.0f / 300.0f), 0.0f, 1.0f);
                    ty = fastmove::angle_clamp_180(ty + s.spin_360_dir * 360.0f * (1.0f - prog));
                    state_out.spin_360_active = true;
                }
            }

            // Add native recoil offset (botnav_recoil_model.hpp)
            tp = detail::clamp_pitch(tp + in.recoil_pitch_off);
            ty = fastmove::angle_clamp_180(ty + in.recoil_yaw_off);
            planner_detail::compute_target_ang_vel(
                in.eye, s.filtered_vel, in.target_pt, aim_vel,
                plan.target_vel_pitch, plan.target_vel_yaw);

            // Polish #3: local cqc_ang_vel (1.00x target_vel, 0.55x self_vel) strictly for <650 u CQC lag/bloom
            // (NEVER mutates plan.target_vel_pitch/yaw so 3 ms pursuit lead stays 100% accurate at all ranges!).
            float cqc_ang_vel_local = std::hypot(plan.target_vel_pitch, plan.target_vel_yaw);
            if (hg_v2.active && !in.is_air && dist_sq < 650.0f * 650.0f) {
                const Vec3f scaled_self{
                    s.filtered_vel.x * 0.55f, s.filtered_vel.y * 0.55f, s.filtered_vel.z * 0.55f};
                float cvp = 0.0f, cvy = 0.0f;
                planner_detail::compute_target_ang_vel(in.eye, scaled_self, in.target_pt, aim_vel, cvp, cvy);
                cqc_ang_vel_local = std::hypot(cvp, cvy);
            }

            // Believable Shooting + Polish #1 dynamic aim offsets (behind bots_human_gunplay_v2=1, Unfair exempt):
            // (a) #1 CQC (0-16 m) crossing-speed tracking looseness (0 deg/s standing still -> 0 tax!)
            // (b) #2 gun-kick-scaled burst jitter past 8 m (>320 u) from real IW5/Weapon Lab kick
            // (c) #3 post-hit aim bloom (250-320 ms after real bullet damage, halved with Focus)
            // (d) #3 universal >25 deg hasty-turn bloom (350-450 ms)
            // Combined in quadrature + instant-seeded unit-vector LPF (~140 ms update, tau ~85 ms, ~1.22x RMS comp).
            if (hg_v2.active && !in.is_air && !in.is_launcher && !in.small_point_target) {
                float b_cqc = 0.0f;
                float b_kick = 0.0f;
                float b_hit = 0.0f;
                float b_hasty = 0.0f;
                // (a) CQC crossing-speed tracking looseness (< 650 u)
#ifndef BODY_MUTANT_CQC_CROSSING_NO_TAX
                if (dist_sq < 650.0f * 650.0f) {
                    const float cross_t = fastmove::clampf((cqc_ang_vel_local - 8.0f) / 72.0f, 0.0f, 1.0f);
                    b_cqc = hg_v2.cqc_bloom_max_deg * cross_t;
                }
#endif
                // (b) Gun-kick-scaled burst jitter past 8 m (320 u) while actively firing sustained rounds.
                // Use full vertical kick span (ads_pitch_max - ads_pitch_min)
                // + mean climb so bouncy rifles (AK-47 -30..60 span 90, CM901 -60..65 span 125) diverge strongly
                // from smooth lasers (ACR 32..34 span 2) even when max looks close to M4 (57).
                if (dist_sq > 320.0f * 320.0f && !in.is_sniper && in.recoil_v4_enabled &&
                    std::fabs(out_slot.recoil_state.vk_pitch) > 0.15f) {
                    const float cs = (in.vk_ads_center_speed > 250.0f) ? in.vk_ads_center_speed : 1500.0f;
                    const float p_bounce = std::fabs(in.vk_ads_pitch_max - in.vk_ads_pitch_min);
                    const float p_mean = std::fabs(0.5f * (in.vk_ads_pitch_max + in.vk_ads_pitch_min));
                    const float p_metric = p_bounce + 0.5f * p_mean;
                    const float y_bounce = std::fabs(in.vk_ads_yaw_max - in.vk_ads_yaw_min);
                    const float y_mean = std::fabs(0.5f * (in.vk_ads_yaw_max + in.vk_ads_yaw_min));
                    const float y_metric = y_bounce + 0.5f * y_mean;
                    const float kick_idx = fastmove::clampf((p_metric * 0.40f + y_metric * 0.65f) / cs, 0.0f, 0.16f);
                    const float dist_k = fastmove::clampf((std::sqrt(dist_sq) - 320.0f) / 700.0f, 0.25f, 1.0f);
                    b_kick = fastmove::clampf(kick_idx * 8.0f * hg_v2.kick_jitter_scale * dist_k, 0.0f, 0.90f);
                }
                // (c) #3: 250-320 ms post-hit aim bloom strictly on real bullet damage (halved w/ Focus)
                if (hg_v2.hit_bloom_ms > 0 && in.now_ms >= in.took_damage_ms) {
                    const int32_t hit_el = in.now_ms - in.took_damage_ms;
                    if (hit_el < hg_v2.hit_bloom_ms) {
                        const float rem_t = 1.0f - static_cast<float>(hit_el) / static_cast<float>(hg_v2.hit_bloom_ms);
                        const float focus_m = (in.flinch_view_kick_scale > 0.01f && in.flinch_view_kick_scale <= 0.75f)
                            ? 0.5f : 1.0f;
                        b_hit = hg_v2.hit_bloom_deg * focus_m * rem_t;
                    }
                }
                // (d) #3: 350-450 ms universal hasty-turn aim bloom on unexpected >25 deg turns
                if (s.hasty_turn_bloom_dur_ms > 0 && in.now_ms >= s.hasty_turn_bloom_start_ms) {
                    const int32_t ht_el = in.now_ms - s.hasty_turn_bloom_start_ms;
                    if (ht_el < s.hasty_turn_bloom_dur_ms) {
                        const float rem_t = 1.0f - static_cast<float>(ht_el) / static_cast<float>(s.hasty_turn_bloom_dur_ms);
                        b_hasty = s.hasty_turn_bloom_deg * rem_t;
                    }
                }
                const float extra_bloom_deg =
                    std::sqrt(b_cqc * b_cqc + b_kick * b_kick + b_hit * b_hit + b_hasty * b_hasty);
                if (extra_bloom_deg > 0.01f) {
                    auto sample_uv = [&](int32_t step_ms, float& op, float& oy) noexcept {
                        std::uint32_t bh = (s.plan_seq * 2654435761u) ^
                                           (static_cast<std::uint32_t>(step_ms / 140) * 2246822519u) ^
                                           (static_cast<std::uint32_t>(bot_ent) * 3266489917u) ^ 0x9E3779B1u;
                        bh = (bh ^ (bh >> 16)) * 0x45d9f3bu;
                        const float bang = static_cast<float>(bh & 0xFFFFu) * (2.0f * kAimPi / 65536.0f);
                        const float brad = 0.60f + 0.40f * (static_cast<float>((bh >> 16) & 0xFFFFu) / 65535.0f);
                        op = std::sin(bang) * brad;
                        oy = std::cos(bang) * brad;
                    };
#ifdef BODY_MUTANT_BLOOM_HARD_STEP_150MS
                    float sp = 0.0f, sy = 0.0f;
                    sample_uv(in.now_ms, sp, sy);
                    tp = detail::clamp_pitch(tp + sp * (extra_bloom_deg * 0.70f));
                    ty = fastmove::angle_clamp_180(ty + sy * extra_bloom_deg);
#else
                    if (!s.bloom_uv_active) {
                        // Instant seed on 0 -> >0.01 activation so 250-320 ms hit/hasty bloom keeps full frame-1 punch!
                        sample_uv(in.now_ms, s.bloom_tgt_p, s.bloom_tgt_y);
                        s.bloom_uv_p = s.bloom_tgt_p;
                        s.bloom_uv_y = s.bloom_tgt_y;
                        s.bloom_uv_next_ms = in.now_ms + 140;
                        s.bloom_uv_active = true;
                    } else {
                        if (in.now_ms >= s.bloom_uv_next_ms || (s.bloom_uv_next_ms - in.now_ms) > 500) {
                            sample_uv(in.now_ms, s.bloom_tgt_p, s.bloom_tgt_y);
                            s.bloom_uv_next_ms = in.now_ms + 140;
                        }
                        constexpr float kBloomAlpha = 0.050f / (0.085f + 0.050f);  // dt=50 ms, tau=85 ms
                        s.bloom_uv_p += (s.bloom_tgt_p - s.bloom_uv_p) * kBloomAlpha;
                        s.bloom_uv_y += (s.bloom_tgt_y - s.bloom_uv_y) * kBloomAlpha;
                    }
                    const float uv_mag = std::hypot(s.bloom_uv_p, s.bloom_uv_y);
                    const float rms_sc = (uv_mag > 1e-4f && uv_mag * 1.22f > 1.15f) ? (1.15f / uv_mag) : 1.22f;
                    tp = detail::clamp_pitch(tp + s.bloom_uv_p * rms_sc * (extra_bloom_deg * 0.70f));
                    ty = fastmove::angle_clamp_180(ty + s.bloom_uv_y * rms_sc * extra_bloom_deg);
#endif
                } else {
                    s.bloom_uv_active = false;
                    s.bloom_uv_p = 0.0f;
                    s.bloom_uv_y = 0.0f;
                }
            } else {
                s.bloom_uv_active = false;
                s.bloom_uv_p = 0.0f;
                s.bloom_uv_y = 0.0f;
            }
            plan.target_pitch = tp;
            plan.target_yaw = ty;
        } else if (kt_live) {
            // Frozen-3D kill_confirm_delay point (structurally ZERO entnum chase!)
            if (!s.kill_tail_latched) {
                s.kill_tail_latched = true;
                s.kill_tail_start_ms = in.now_ms;
                s.kill_tail_frozen_pt = s.has_last_live_aim_pt ? s.last_live_aim_pt : in.kill_tail_pt;
                s.kill_tail_until_ms = effective_kill_tail_until_ms(s, in.kill_tail_until_ms, la_kt_active);
            } else {
                s.kill_tail_until_ms = effective_kill_tail_until_ms(s, in.kill_tail_until_ms, la_kt_active);
            }
            aim_pt = s.kill_tail_frozen_pt;
#ifdef BODY_MUTANT_KILLTAIL_SNAPPED_TO_RESPAWN
            // Negative mutant: chases respawned entity origin across the map!
            if (in.mutant_has_respawned_pos) {
                aim_pt = in.mutant_respawned_pos;
            }
#endif
            dist_sq = planner_detail::v3_len_sq(planner_detail::v3_sub(aim_pt, in.eye));
            float tp = 0.0f, ty = 0.0f;
            planner_detail::vec_to_angles(planner_detail::v3_sub(aim_pt, in.eye), tp, ty);
            plan.target_pitch = detail::clamp_pitch(
                tp + (s.has_last_live_aim_pt ? s.last_live_comfort_p : 0.0f) + in.recoil_pitch_off);
            plan.target_yaw = fastmove::angle_clamp_180(
                ty + (s.has_last_live_aim_pt ? s.last_live_comfort_y : 0.0f) + in.recoil_yaw_off);
            plan.target_vel_pitch = 0.0f;
            plan.target_vel_yaw = 0.0f;
            bcmd.kill_tail_until_ms = s.kill_tail_until_ms;
            state_out.body_flags |= kBodyFlagKillTailActive;
            kt_was_firing = !s.had_live_vis_for_kill || s.last_live_firing;
            allow_tail_fire = kt_was_firing;
            ++stats_.kill_tail_plans;
        } else {
            // Lost target: hold frozen after_point through no_trace_look_ms / shoot_after_ms, but only if the bot
            // fired at this enemy. If not, the last point at which it aimed at him.
            if (in.target_ent != s.launcher_corner_shot_ent && s.launcher_corner_shot_ent >= 0) {
                s.launcher_corner_shot_ent = -1;
            }
            aim_pt = (launcher_corner_splash_ok || !after_own) ? in.target_pt : s.after_point;
            dist_sq = planner_detail::v3_len_sq(planner_detail::v3_sub(aim_pt, in.eye));
            if (launcher_corner_splash_ok) {
#ifdef BODY_MUTANT_ARCING_GL_AIMS_DOWN_FAR
                const bool corner_gl_drop_skip = false;
                const bool corner_gl_ballistic_on = false;
#else
                const bool corner_gl_drop_skip = in.is_arcing_gl && (dist_sq > 450.0f * 450.0f);
                const bool corner_gl_ballistic_on = in.is_arcing_gl && (in.proj_speed_ups > 1.0f);
#endif
                if (!in.is_xm25 && dist_sq >= 350.0f * 350.0f && !corner_gl_drop_skip) {
                    aim_pt.z -= 18.0f;
                }
                float tp = 0.0f, ty = 0.0f;
                planner_detail::vec_to_angles(planner_detail::v3_sub(aim_pt, in.eye), tp, ty);
                if (corner_gl_ballistic_on) {
                    float gl_p = tp;
                    if (planner_detail::solve_gl_ballistic_pitch(
                            in.eye, aim_pt, in.proj_speed_ups, in.proj_speed_up_ups, gl_p)) {
                        tp = gl_p;
                        gl_ballistic_used = true;
                        gl_ballistic_tp = tp;
                        gl_ballistic_ty = ty;
                    }
                }
                plan.target_pitch = detail::clamp_pitch(tp + in.recoil_pitch_off);
                plan.target_yaw = fastmove::angle_clamp_180(ty + in.recoil_yaw_off);
                allow_tail_fire = true;
            } else {
                float tp = 0.0f, ty = 0.0f;
                planner_detail::vec_to_angles(planner_detail::v3_sub(aim_pt, in.eye), tp, ty);
                plan.target_pitch = detail::clamp_pitch(tp + in.recoil_pitch_off);
                plan.target_yaw = fastmove::angle_clamp_180(ty + in.recoil_yaw_off);
                allow_tail_fire = !in.oic_one_shot && !in.is_c4death && !la_kt_active &&
                                  after_own && (in.now_ms < s.after_until_ms);
            }
        }

        // Apply latched ABCurves-ProDMP v3 parameters (guaranteed deterministic for this plan_seq!)
        const float cur_p = out_slot.aim_state.initialized ? out_slot.aim_state.live_view.pitch : in.viewangles.x;
        const float cur_y = out_slot.aim_state.initialized ? out_slot.aim_state.live_view.yaw : in.viewangles.y;
        const float ep_live = fastmove::angle_clamp_180(plan.target_pitch - cur_p);
        const float ey_live = fastmove::angle_clamp_180(plan.target_yaw - cur_y);
        const float err_live_deg = std::sqrt(ep_live * ep_live + ey_live * ey_live);
        if (s.latched_curve_seq != s.plan_seq) {
            s.latched_curve_seq = s.plan_seq;
            planner_detail::roll_flick(
                prof, eff_aim_t, err_live_deg, dist_sq, eff_pressure, eff_conf, s.rng_state,
                s.latched_flick_dur_s, s.latched_arc_kappa, s.latched_overshoot_frac,
                s.latched_rev_lag_s, s.latched_curve_flags, s.latched_comfort_p, s.latched_comfort_y,
                live_fov_deg, in.weapon_role, planted_posture, in.gun_window_range_u);
            if (in.small_point_target) {
                s.latched_comfort_p = 0.0f;
                s.latched_comfort_y = 0.0f;
            }
        }
        plan.flick_dur_s = s.latched_flick_dur_s;
        plan.arc_kappa = s.latched_arc_kappa;
        plan.overshoot_frac = s.latched_overshoot_frac;
        plan.reversal_lag_s = s.latched_rev_lag_s;
        plan.plan_flags |= s.latched_curve_flags;
        if (in.human_gunplay_v2 && !unfair_v32 && eff_vis_live) {
            const botskill::HumanGunplayV2Params hg_fv = prof.has_skill_v32
                ? botskill::human_gunplay_v2_params(
                      prof.skill_v32.aim, prof.skill_v32.reflexes, prof.skill_v32.steadiness,
                      prof.skill_v32.game_sense, prof.skill_v32.calm_feet, false)
                : botskill::human_gunplay_v2_params(50.0f, 50.0f, 50.0f, 50.0f, false, false);
            plan.plan_flags = (plan.plan_flags & ~kAimPlanFlickVelMask) |
                              pack_flick_vel_track_flag(hg_fv.flick_vel_track_01);
        }
        plan.plan_seq = s.plan_seq;
        if (plan.curve_mode == AIM_CURVE_ABCURVES_PRODMP) {
            float p_lag = s.latched_rev_lag_s;
            if (prof.use_sheet) {
                botskill::pursuit(
                    prof.sheet, prof.mouse_sens, eff_pressure, prof.spring_speed, eff_aim_t,
                    p_lag, plan.spring_params.speed, plan.spring_params.aim_time, plan.spring_params.zeta);
            } else {
                planner_detail::compute_pursuit_tuning(
                    prof.skill_band, prof.archetype_id, prof.mouse_sens, eff_pressure,
                    prof.spring_speed, eff_aim_t,
                    p_lag, plan.spring_params.speed, plan.spring_params.aim_time, plan.spring_params.zeta);
            }
            if (prof.use_sheet && ((prof.has_skill_v32 && prof.skill_v32.whiskey_sway) ||
                                   (prof.has_style_v2 && prof.style_v2.whiskey_sway))) {
                p_lag += botskill::eval_whiskey_sway(true, 0, 0u).turn_lag_add_s;
            }
            if (eff_vis_live && in.target_degraded && !unfair_v32 &&
                ((in.special_flags & kSpecialFlagThermalSmoke) == 0u)) {
                const auto dcp_lag = botskill::degraded_combat_params(
                    prof.has_skill_v32 ? prof.skill_v32.aim : 50.0f, unfair_v32);
                p_lag *= dcp_lag.lag_mult;
            }
#ifndef BODY_MUTANT_CQC_CROSSING_NO_TAX
            // Believable Shooting #1 + Polish #3: CQC (0-16 m) crossing-speed pursuit reversal lag tax
            // using local 1.00x target_vel + 0.55x self_vel (never mutating plan.target_vel_pitch/yaw)!
            if (in.human_gunplay_v2 && !unfair_v32 && eff_vis_live && !in.is_air &&
                dist_sq < 650.0f * 650.0f) {
                const botskill::HumanGunplayV2Params hg_l = prof.has_skill_v32
                    ? botskill::human_gunplay_v2_params(
                          prof.skill_v32.aim, prof.skill_v32.reflexes, prof.skill_v32.steadiness,
                          prof.skill_v32.game_sense, prof.skill_v32.calm_feet, false)
                    : botskill::human_gunplay_v2_params(50.0f, 50.0f, 50.0f, 50.0f, false, false);
                const Vec3f scaled_self{
                    s.filtered_vel.x * 0.55f, s.filtered_vel.y * 0.55f, s.filtered_vel.z * 0.55f};
                float cvp = 0.0f, cvy = 0.0f;
                planner_detail::compute_target_ang_vel(in.eye, scaled_self, in.target_pt, in.target_vel, cvp, cvy);
                const float ang_vel = std::hypot(cvp, cvy);
                const float cross_t = fastmove::clampf((ang_vel - 8.0f) / 72.0f, 0.0f, 1.0f);
                p_lag += hg_l.cqc_lag_max_add_s * cross_t;
            }
#endif
            if (eff_vis_live && s.panic_flail_active && ((plan.plan_flags & kAimPlanFlagPanicFlail) != 0u)) {
                plan.spring_params.zeta = fastmove::clampf(plan.spring_params.zeta * 0.68f, 0.50f, 0.70f);
            }
            plan.reversal_lag_s = p_lag;
        }
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
        // Playtest feel fix: concussion/stun ALWAYS caps wmax & flick_dur_s IMMEDIATELY,
        // even mid-engagement when latched_curve_seq == plan_seq!
        if (stunned) {
            if (plan.spring_params.wmax <= 0.0f || plan.spring_params.wmax > 65.0f) {
                plan.spring_params.wmax = 65.0f;
            }
            if (plan.flick_dur_s < 0.75f) {
                plan.flick_dur_s = 0.75f;
            }
        }
#endif

        // Slow elliptical hand sway scaled by ADS / stance / moving / hip quality (_bot_recoil.gsc:973-1026)
        float sway_deg = cfg_.sway_scale * 0.5f;  // 0.5 deg * bots_recoil_sway%
        if (in.ads_frac > 0.9f) {
            sway_deg *= 0.5f;
        } else if (in.cal_hip > 0.05f) {
            sway_deg /= in.cal_hip;
        }
        if (prone) sway_deg *= 0.6f;
        else if (crouch) sway_deg *= 0.8f;
        const float v2 = planner_detail::v3_len_sq(in.velocity);
        if (v2 > 40.0f * 40.0f) sway_deg *= 1.4f;
        sway_deg = fastmove::clampf(sway_deg, 0.0f, 1.5f);
        plan.sway_amp_p = sway_deg * 0.6f;
        plan.sway_amp_y = sway_deg;
        plan.sway_freq_hz = 0.85f;

        const bool orient_only_t3 = eff_vis_live && in.target_orient_only && !in.target_fire_ready;
        const int32_t panic_elapsed_ms = (s.panic_active && s.panic_fire_start_ms >= 0)
            ? (in.now_ms - s.panic_fire_start_ms)
            : 100000;
        const bool panic_in_window = eff_vis_live && !orient_only_t3 && s.panic_active &&
                                     (panic_elapsed_ms >= 0 && panic_elapsed_ms < s.panic_window_ms);
#ifdef BODY_MUTANT_PANIC_LAUNCHER_ALLOWS_JAVELIN
        const bool panic_launcher_bypass = panic_in_window && s.panic_launcher_hip && !s.panic_shot_fired &&
                                           in.is_launcher;
#else
        const bool panic_launcher_bypass = panic_in_window && s.panic_launcher_hip && !s.panic_shot_fired &&
                                           in.is_offensive_launcher && !in.is_javelin;
#endif

        // Launcher stillness settle tracking:
        // - Arcing GLs & XM25: 0 ms stillness settle (never lock movement or withhold fire while moving!).
        // - Shoulder rockets (RPG/SMAW): 120 ms default settle at < 80 u/s (v2 < 6400).
        bool launcher_settling = false;
        const bool no_settle_launcher = in.is_arcing_gl || in.is_xm25;
        if (in.is_launcher && !no_settle_launcher) {
            if (s.launcher_still_since_ms < 0 || v2 >= 6400.0f) {
                s.launcher_still_since_ms = in.now_ms;
            }
            if (!panic_launcher_bypass && cfg_.launcher_settle_ms > 0 &&
                (in.now_ms - s.launcher_still_since_ms) < cfg_.launcher_settle_ms) {
                launcher_settling = true;
                plan.plan_flags |= kAimPlanFlagLauncherSettleLock;
                plan.sway_amp_p = 0.0f;
                plan.sway_amp_y = 0.0f;
            }
        } else {
            s.launcher_still_since_ms = -1;
        }

        // ---- Combat Buttons Decision (yielded completely when hold_fire_hands == 1)
        bool live_midfire_allow = false;
        float live_cone_req = 0.99f;
        bool live_can_fire = false;
        if (!hold_fire_hands) {
            bcmd.combat_btn_active = 1u;
            if (in.is_c4death) {
                bcmd.fire_btn_mask = kCombatBtnAttack;
            }
            const bool can_ads_weap = !in.is_shotgun && !in.is_akimbo && !in.is_riotshield && !in.is_c4death &&
                                      ((in.fire_policy & kFirePolicyAllowAds) != 0u);
            float hip2 = (cfg_.noads_dist * in.cal_hip) * (cfg_.noads_dist * in.cal_hip);
            if (in.has_steady_aim) hip2 *= 1.4f;
            if (in.oic_one_shot) hip2 = 100.0f * 100.0f;  // W2 OIC: require ADS past <100 u barrel-stuff
            const bool off_non_jav = in.is_offensive_launcher && !in.is_javelin;
            if (off_non_jav) {
                // Offensive launchers/GLs/XM25 hipfire freely inside 380 u (mid-ADS beyond).
                if (hip2 < 380.0f * 380.0f) hip2 = 380.0f * 380.0f;
            }
            // orient_only strictly suppresses initiating ADS, fire, AND melee until full notice admission
            // (keep half-raised sights up when ads_frac >= 0.25 or prev_pre_ads was active!).
            const bool orient_only = orient_only_t3;
            const bool panic_multi_bullet = panic_in_window && !in.is_air && !in.is_sniper && !in.is_launcher &&
                                            !in.is_shotgun && !in.is_riotshield && !in.oic_one_shot &&
                                            (dist_sq < 866.0f * 866.0f);
            const bool panic_sniper_noscope = panic_in_window && !in.is_air && in.is_sniper && !in.oic_one_shot &&
                                              s.panic_sniper_hip && !s.panic_shot_fired &&
                                              (dist_sq < 600.0f * 600.0f);
            bool want_ads = false;
            if (eff_vis_live) {
#ifdef BODY_MUTANT_ORIENT_DROPS_MID_ADS
                const bool keep_held_ads = (in.ads_frac >= 0.80f);
#else
                const bool keep_held_ads = (in.ads_frac >= 0.25f) || s.prev_pre_ads;
#endif
                const bool force_midair_ads = in.impromptu_midair_ads && !orient_only;
                const bool force_ads_launcher = in.force_ads_to_fire && can_ads_weap;
                want_ads = ((!orient_only || keep_held_ads) && can_ads_weap && (dist_sq >= hip2)) ||
                           (force_midair_ads && can_ads_weap) ||
                           (!orient_only && force_ads_launcher);
                if (panic_multi_bullet && s.panic_ads_delay_ms > 0 && panic_elapsed_ms < s.panic_ads_delay_ms) {
                    want_ads = false;
                }
                if (panic_sniper_noscope || (panic_launcher_bypass && !force_ads_launcher)) {
                    want_ads = false;
                }
                s.last_live_want_ads = want_ads;
                if (want_ads) s.ads_seen = true;
                if (!orient_only || !want_ads) s.prev_pre_ads = false;
            } else if (kt_live) {
                want_ads = can_ads_weap && (s.had_live_vis_for_kill ? s.last_live_want_ads : s.ads_seen);
                s.prev_pre_ads = false;
            } else if (launcher_corner_splash_ok) {
                // Force ADS past hipfire range during corner-splash so bots never hipfire an RPG at long range
                // even when s.ads_seen == false or target_no_trace_ms > no_trace_ads_ms!
                const float corner_hip_u = (in.is_arcing_gl || in.is_xm25) ? 650.0f : 380.0f;
                want_ads = can_ads_weap && (dist_sq >= corner_hip_u * corner_hip_u);
                s.prev_pre_ads = false;
            } else {
                want_ads = can_ads_weap && s.ads_seen && (in.target_no_trace_ms <= prof.no_trace_ads_ms);
                s.prev_pre_ads = false;
            }

            // v3 Step 2: Scoped Unscope-to-Turn (>18 deg off-axis OR >=350 ms lost sight -> drop ADS,
            // 4 deg hysteresis -> re-ADS once <=14 deg; reset on spawn / Tier 3 exit / target change).
            const bool scoped_weapon = in.has_scope_overlay || in.is_sniper;
            if (scoped_weapon) {
                if ((eff_vis_live && err_live_deg > 18.0f) ||
                    (!eff_vis_live && !kt_live && in.target_no_trace_ms >= 350)) {
                    s.unscoping_to_turn = true;
                } else if (s.unscoping_to_turn && eff_vis_live && err_live_deg <= 14.0f) {
                    s.unscoping_to_turn = false;
                }
#ifndef BODY_MUTANT_SCOPED_NEVER_UNSCOPES_ON_FLANK
                if (s.unscoping_to_turn) {
                    want_ads = false;
                }
#endif
            } else {
                s.unscoping_to_turn = false;
            }

            if (want_ads) {
#ifndef BODY_MUTANT_SPRINT_CANCEL_KEEPS_ADS
                if (!in.suppress_ads_for_sprint_cancel)
#endif
                {
                    bcmd.hold_mask |= kCombatBtnAds;
                    state_out.ads_now = true;
                }
            }
            if (want_ads && eff_vis_live && in.ads_frac >= 1.0f && in.is_sniper &&
                ((in.fire_policy & kFirePolicyAllowHoldBreath) != 0u)) {
#ifndef BODY_MUTANT_SPRINT_CANCEL_KEEPS_ADS
                if (!in.suppress_ads_for_sprint_cancel)
#endif
                bcmd.hold_mask |= kCombatBtnHoldBreath;
            }

            // Instantaneous aim cone dot against authoritative viewangles when prone / Last Stand
            // (or when live_view diverges >3 deg from engine viewangles due to prone clamp).
#ifdef BODY_MUTANT_PRONE_DOT_USES_UNCLAMPED_VIEW
            const float fire_view_p = cur_p;
            const float fire_view_y = cur_y;
#else
            const bool use_engine_fire_view =
                prone || last_stand ||
                (std::fabs(fastmove::angle_clamp_180(cur_y - in.viewangles.y)) > 3.0f);
            const float fire_view_p = use_engine_fire_view ? in.viewangles.x : cur_p;
            const float fire_view_y = use_engine_fire_view ? in.viewangles.y : cur_y;
#endif
            const float dot = gl_ballistic_used
                ? planner_detail::angles_dot(gl_ballistic_tp, gl_ballistic_ty, fire_view_p, fire_view_y)
                : planner_detail::cone_dot_angles(aim_pt, in.eye, fire_view_p, fire_view_y);
#ifdef BODY_MUTANT_DOUBLE_TAX_1000MS
            // Mutant M6: ignores target_fire_ready (Eyes already paid notice floor) -> double reaction_ms tax!
            const bool reaction_ok = eff_vis_live ? (!orient_only && (in.target_trace_ms > prof.reaction_ms)) : allow_tail_fire;
#else
            const bool reaction_ok = eff_vis_live
                ? (!orient_only && (in.target_fire_ready || (in.target_trace_ms > prof.reaction_ms)))
                : allow_tail_fire;
#endif

            // Combat melee (0x4) check — Wave A:
            // - Prone ~60 u short non-lunge guard (always writes 0x7ff / dist 0); crouched lunges allowed per IW5 0x410150.
            // - v3.2 difficulty-scaled lunge reach (~85 u Rookie -> ~110 u Legend/Unfair) & recovery (~800 -> ~450 ms).
            // - Prepared Joust (OIC dry / Infected / Riot Shield / sound-held corner / >0.8 s charge):
            //   0 extra hesitation + 1-2 frame (75 ms) closing-speed lead.
            // - Blind-Corner Panic Knife (<0.6 s in sight, holding loaded gun, not prepared):
            //   ~150-250 ms skill-scaled hesitation (0 ms Unfair) + tighter +-14 deg cone.
            bool did_melee = false;
            {
                const bool use_v32_melee = prof.use_sheet && prof.has_skill_v32;
                const botskill::MeleeSkillParams mp = use_v32_melee
                    ? botskill::melee_skill_params(prof.skill_v32.reflexes, prof.skill_v32.unfair_override)
                    : botskill::MeleeSkillParams{};
                const float base_knife_u = (prof.knife_dist_sq > 0.0f) ? std::sqrt(prof.knife_dist_sq) : 128.0f;
                float melee_reach_u = use_v32_melee ? mp.lunge_reach_u : base_knife_u;
                if (prone) {
                    melee_reach_u = (melee_reach_u < mp.crouch_prone_reach_u) ? melee_reach_u : mp.crouch_prone_reach_u;
                }
                const float melee_dist_u = std::sqrt(dist_sq > 0.0f ? dist_sq : 0.0f);
                const int32_t seen_dur_ms = (s.engage_start_ms > -100000) ? (in.now_ms - s.engage_start_ms) : 0;
                const bool prepared_joust = !use_v32_melee || in.melee_prepared || in.offangle_pre_ads ||
                                            (in.clip_ammo <= 0) || in.is_riotshield ||
                                            (in.target_trace_ms > 800) || (seen_dur_ms > 800);
                const bool blind_corner_panic = use_v32_melee && !prepared_joust &&
                                                (in.target_trace_ms < 600) && (seen_dur_ms < 600);
                const float dx_melee = in.target_pt.x - in.eye.x;
                const float dy_melee = in.target_pt.y - in.eye.y;
                const float melee_dist_2d_u = std::sqrt(dx_melee * dx_melee + dy_melee * dy_melee);
                float eff_melee_dist_u = melee_dist_u;
                if (use_v32_melee && prepared_joust && !prone && eff_vis_live && !in.is_air) {
                    // 1-2 frame (75 ms) closing-speed lead for Prepared Joust (clamped <= 32 u so reach stays honest)
                    if (melee_dist_2d_u > 1.0f) {
                        const float rel_vx = in.velocity.x - in.target_vel.x;
                        const float rel_vy = in.velocity.y - in.target_vel.y;
                        const float closing = (rel_vx * dx_melee + rel_vy * dy_melee) / melee_dist_2d_u;
                        if (closing > 0.0f) {
                            const float lead_u = fastmove::clampf(closing * 0.075f, 0.0f, 32.0f);
                            eff_melee_dist_u = (melee_dist_u > lead_u) ? (melee_dist_u - lead_u) : 0.0f;
                        }
                    }
                }
                const bool in_melee_reach = (eff_melee_dist_u <= melee_reach_u);
                if (!in.is_air && eff_vis_live && !orient_only && in_melee_reach) {
                    if (s.melee_panic_since_ms < 0) s.melee_panic_since_ms = in.now_ms;
                } else {
                    s.melee_panic_since_ms = -1;
                }
                const float melee_cone_req = blind_corner_panic
                    ? std::cos(mp.panic_cone_deg * fastmove::kDeg2Rad)
                    : 0.90f;
                const bool panic_ready = !blind_corner_panic || mp.panic_hesitation_ms <= 0 ||
                                         (s.melee_panic_since_ms >= 0 &&
                                          (in.now_ms - s.melee_panic_since_ms) >= mp.panic_hesitation_ms);
                if (!in.is_air && !last_stand && !in.is_c4death && eff_vis_live && !orient_only && reaction_ok &&
                    ((in.fire_policy & kFirePolicyAllowMelee) != 0u) &&
                    dot > melee_cone_req && in_melee_reach && panic_ready && in.now_ms >= s.melee_next_ms) {
                    ++s.pulse_gen;
                    bcmd.pulse_gen = s.pulse_gen;
                    bcmd.pulse_mask = kCombatBtnMelee;
                    const bool can_lunge = in.allow_melee_lunge && !prone &&
                                           in.target_ent >= 0 &&
                                           in.target_ent < static_cast<int32_t>(kBotBodyMaxSlots) &&
                                           in.target_ent != bot_ent;
                    bcmd.melee_lunge_ent = can_lunge ? static_cast<uint32_t>(in.target_ent) : kEntityNumNone;
                    bcmd.melee_charge_dist = can_lunge
                        ? static_cast<uint32_t>(botbody::encode_melee_charge_dist(melee_dist_2d_u))
                        : 0u;
                    s.melee_next_ms = in.now_ms + (use_v32_melee ? mp.recovery_ms : 1000);
                    state_out.body_flags |= kBodyFlagMeleeActive;
                    ++stats_.melee_pulses;
                    did_melee = true;
                }
            }

            // Archetype v2.0: Shell-by-shell snap-cancel & LMG deep-cover reload
            const bool shell_snap_cancel =
                prof.use_sheet && prof.has_style_v2 && prof.style_v2.shell_topup_snap_cancel &&
                in.is_shell_reload && in.is_reloading && eff_vis_live && (in.clip_ammo > 0);
            if (shell_snap_cancel) {
                state_out.want_reload_cancel = true;
            }
            if (prof.use_sheet && prof.has_style_v2 && prof.style_v2.deep_cover_box_reload &&
                in.is_lmg && (in.clip_ammo <= 12 || in.is_reloading) && !in.in_hard_cover) {
                state_out.want_deep_cover_reload = true;
            }

            // Archetype v2.0: Hybrid Sight (<550 u Red Dot / >850 u ACOG) & Variable Zoom (25/15/8 deg)
            const float target_dist_u = std::sqrt(dist_sq > 0.0f ? dist_sq : 0.0f);
            if (prof.use_sheet && prof.has_style_v2 && eff_vis_live) {
                if (prof.style_v2.hybrid_flip_enabled && in.has_hybrid_optic &&
                    (in.now_ms - s.last_hybrid_flip_ms) >= 1000) {
                    const bool want_mag = botstyle::desired_hybrid_magnified(target_dist_u, in.hybrid_magnified);
                    if (want_mag != in.hybrid_magnified) {
                        state_out.want_hybrid_flip = true;
                        state_out.want_hybrid_magnified = want_mag;
                        s.last_hybrid_flip_ms = in.now_ms;
                    }
                }
                if (prof.style_v2.varzoom_step_enabled && in.has_varzoom &&
                    (in.now_ms - s.last_varzoom_step_ms) >= 800) {
                    const int32_t want_vz = static_cast<int32_t>(
                        botstyle::desired_varzoom_stage(target_dist_u, static_cast<int8_t>(in.varzoom_stage)));
                    if (want_vz != in.varzoom_stage) {
                        state_out.want_varzoom_step = true;
                        state_out.target_varzoom_stage = want_vz;
                        s.last_varzoom_step_ms = in.now_ms;
                    }
                }
            }

            // Hold fire during active 360 spin sweep until final 10% completion
            const bool spin_hold_fire = state_out.spin_360_active &&
                                        ((in.now_ms - s.spin_360_start_ms) < 270);

            // Gunfire / Dead Man's Hand detonation gate
            bool can_fire = false;
            if (in.is_c4death) {
                can_fire = !did_melee && !orient_only && !spin_hold_fire && reaction_ok &&
                           eff_vis_live && ((in.fire_policy & kFirePolicyAllowFire) != 0u);
                if (can_fire) {
                    // True 3D blast sphere from in.origin (stock radiusdamage(self.origin, 400, 100, 100, self),
                    // detonateDelay = 230 ms).
                    const float c4_dx = in.target_pt.x - in.origin.x;
                    const float c4_dy = in.target_pt.y - in.origin.y;
                    const float c4_dz = in.target_pt.z - in.origin.z;
                    const float c4_dist_now = std::sqrt(c4_dx * c4_dx + c4_dy * c4_dy + c4_dz * c4_dz);
                    const float c4_px = (in.target_pt.x + in.target_vel.x * 0.23f) - in.origin.x;
                    const float c4_py = (in.target_pt.y + in.target_vel.y * 0.23f) - in.origin.y;
                    const float c4_pz = (in.target_pt.z + in.target_vel.z * 0.23f) - in.origin.z;
                    const float c4_dist_pred = std::sqrt(c4_px * c4_px + c4_py * c4_py + c4_pz * c4_pz);
                    const bool c4_under_fire = in.target_firing_at_me ||
                        (in.now_ms >= in.took_damage_ms && (in.now_ms - in.took_damage_ms) <= 500);
                    bool c4_in_blast = false;
                    if (in.target_head_only_peek && (in.target_pt.z > in.origin.z + 36.0f)) {
                        c4_in_blast = (c4_dist_now <= 240.0f);
                    } else if (c4_dist_now <= 250.0f) {
                        c4_in_blast = true;
                    } else if (c4_dist_now <= 360.0f) {
                        c4_in_blast = (c4_dist_pred <= 350.0f) || (c4_under_fire && c4_dist_pred <= 375.0f);
                    }
                    if (!c4_in_blast) can_fire = false;
                }
            } else {
                can_fire = !did_melee && !orient_only && !spin_hold_fire && reaction_ok &&
                           ((in.fire_policy & kFirePolicyAllowFire) != 0u) &&
                           (in.clip_ammo > 0) && (!in.is_reloading || shell_snap_cancel) && !in.is_riotshield;
                if (can_fire) {
                    // Range gate (_bot_trigger.gsc:88-97)
                    if (in.is_shotgun) {
                        const float r = cfg_.max_shotgun_dist * in.cal_reach;
                        if (dist_sq > r * r) can_fire = false;
                    } else if (in.is_akimbo) {
                        const float r = cfg_.max_akimbo_dist * in.cal_range;
                        if (dist_sq > r * r) can_fire = false;
                    }
                }
            }

            // v3.2 Habits curve3 + Archetype v2.0 hardened swap vetoes.
            // 100% backward-compatible: swaps require has_viable_secondary=true (default false).
            {
#ifdef BODY_MUTANT_SWAP_WITHOUT_SECONDARY
                const bool secondary_ok = !in.is_air && eff_vis_live;
#else
                const bool secondary_ok = !in.is_air && eff_vis_live && in.has_viable_secondary;
#endif
                const float sg_role_lim = in.is_shotgun
                    ? (cfg_.max_shotgun_dist * in.cal_reach)
                    : botstyle::kCornerRatLongSwapU;
                const botstyle::SwapDecision role_veto = (prof.use_sheet && prof.has_style_v2)
                    ? botstyle::evaluate_role_swap_veto(prof.style_v2, target_dist_u, in.clip_ammo, sg_role_lim)
                    : botstyle::SWAP_ALLOW_NORMAL;
                if (role_veto == botstyle::SWAP_VETO_BREAK_LOS_RETREAT && eff_vis_live && in.is_shotgun) {
                    state_out.want_break_los_retreat = true;
                    state_out.oor_action = OOR_SHOTGUN_CLOSE_OR_COVER;
                }

                uint8_t cand_swap = SWAP_NONE;
#ifndef BODY_MUTANT_SNIPER_NO_CLOSE_SWAP
                if (secondary_ok && !did_melee && !in.is_riotshield) {
                    if (in.is_javelin && dist_sq <= (kJavelinCloseRushDistU * kJavelinCloseRushDistU)) {
                        cand_swap = SWAP_JAVELIN_CLOSE_RUSH;
                    } else if (
#ifdef BODY_MUTANT_LAUNCHER_SWAP_REQUIRES_SHEET
                               prof.use_sheet && prof.has_style_v2 && prof.style_v2.offensive_launcher_profile &&
#endif
                               in.is_offensive_launcher && !in.is_javelin &&
                               eff_la_safe > 0.0f &&
                               dist_sq <= (eff_la_safe * eff_la_safe)) {
                        cand_swap = SWAP_LAUNCHER_CLOSE_RUSH;
                    } else if (in.is_sniper && !in.sniper_in_cover &&
                               dist_sq <= (kSniperCloseRushDistU * kSniperCloseRushDistU) &&
                               role_veto != botstyle::SWAP_VETO_KEEP_PRIMARY) {
                        cand_swap = SWAP_SNIPER_CLOSE_RUSH;
                    } else if (prof.use_sheet && prof.has_style_v2 && prof.style_v2.deep_cover_box_reload &&
                               in.is_lmg && in.clip_ammo <= 5 && dist_sq <= (400.0f * 400.0f)) {
                        cand_swap = SWAP_LMG_EMPTY_RUSH;
                    }
                }
#endif
                bool sg_midburst_grace = false;
#ifndef BODY_MUTANT_SHOTGUN_SILENT_REFUSE
                if (cand_swap == SWAP_NONE && in.is_shotgun && secondary_ok &&
                    !in.target_degraded && !did_melee &&
                    role_veto != botstyle::SWAP_VETO_BREAK_LOS_RETREAT) {
                    const float r_eff = cfg_.max_shotgun_dist * in.cal_reach;
#ifdef BODY_MUTANT_SHOTGUN_CLAMP_620
                    const float r_swap = (r_eff < kShotgunSwapDistU) ? r_eff : kShotgunSwapDistU;
#else
                    const float r_swap = (in.is_bolt_action && !in.in_hard_cover) ? (0.80f * r_eff) : r_eff;
#endif
                    if (dist_sq > (r_swap * r_swap)) {
                        cand_swap = SWAP_SHOTGUN_OUT_OF_RNG;
                        const int32_t grace_ref_ms = (s.swap_cond_since_ms >= 0) ? s.swap_cond_since_ms : in.now_ms;
                        if (!in.is_bolt_action && in.clip_ammo > 0 &&
                            in.target_ent == s.last_sg_fire_ent &&
                            grace_ref_ms >= s.last_sg_fire_ms &&
                            (grace_ref_ms - s.last_sg_fire_ms) <= 350 &&
                            target_dist_u <= 1.08f * r_eff) {
                            sg_midburst_grace = true;
                        }
                    }
                }
#endif
                if (in.is_riotshield && !last_stand && eff_vis_live && !in.is_air) {
#ifndef BODY_MUTANT_SHIELD_NO_RELOAD_SWAP
                    if (cand_swap == SWAP_NONE && secondary_ok && in.target_reloading &&
                        !did_melee && dist_sq > prof.knife_dist_sq) {
                        cand_swap = SWAP_SHIELD_ENEMY_RELOAD;
                    }
#endif
                }
                // Wasteland: short-range gun past 1.35x GunReachCache reach -> swap to longer secondary!
                const bool short_gun_far =
                    eff_vis_live && !in.is_air && !unfair_v32 && !in.is_sniper && !in.is_launcher &&
                    !in.is_riotshield && !in.is_shotgun &&
                    in.gun_window_range_u > 100.0f && in.gun_window_range_u < 1500.0f &&
                    target_dist_u > 1.35f * in.gun_window_range_u;
                if (cand_swap == SWAP_NONE && last_stand && !in.is_c4death && secondary_ok && !did_melee &&
                    (in.is_riotshield || (in.is_launcher && !in.is_offensive_launcher) ||
                     (in.clip_ammo <= 0 && !in.is_reloading))) {
                    cand_swap = SWAP_LAST_STAND_UNUSABLE;
                }
                if (cand_swap == SWAP_NONE && short_gun_far && secondary_ok && in.secondary_longer_reach && !did_melee) {
                    cand_swap = SWAP_SHORT_GUN_OUT_OF_RNG;
                }
#ifndef BODY_MUTANT_SWAP_DRY_DISABLED
                if (cand_swap == SWAP_NONE && in.dry_swap_enabled && secondary_ok && !did_melee &&
                    !last_stand && !in.is_riotshield && !in.is_launcher && !in.is_sniper && !in.is_c4death &&
                    in.clip_ammo <= 0 && dist_sq <= (kPrimaryDrySwapDistU * kPrimaryDrySwapDistU) &&
                    role_veto != botstyle::SWAP_VETO_KEEP_PRIMARY) {
                    float dry_swap_prob = 0.70f;
                    if (prof.use_sheet && prof.has_skill_v32) {
                        dry_swap_prob = prof.skill_v32.unfair_override
                            ? 0.95f
                            : botskill::curve3(prof.skill_v32.habits, 0.35f, 0.70f, 0.92f);
                    } else {
                        const float sk_h = fastmove::clampf(
                            static_cast<float>(prof.skill_band) * (100.0f / 7.0f), 0.0f, 100.0f);
                        dry_swap_prob = botskill::curve3(sk_h, 0.35f, 0.70f, 0.92f);
                    }
                    std::uint32_t dsh = (s.plan_seq * 2654435761u) ^
                                        (static_cast<std::uint32_t>(in.target_ent) * 2246822519u) ^
                                        (static_cast<std::uint32_t>(bot_ent) * 668265263u) ^ 0xD245A91Bu;
                    dsh = (dsh ^ (dsh >> 16)) * 0x45d9f3bu;
                    const float u_ds = static_cast<float>((dsh >> 8) & 0xFFFFu) / 65535.0f;
                    if (u_ds < dry_swap_prob) {
                        cand_swap = SWAP_PRIMARY_DRY;
                    }
                }
#endif

                // Difficulty v3.2 Track 2D.2 Habits curve3 (swap_delay_ms, shield_crouch_rate_01, underbarrel_rate_01)
                const bool use_v32_habits = prof.use_sheet && prof.has_skill_v32;
                const botskill::WeaponHandlingParams wh = use_v32_habits
                    ? botskill::weapon_handling_params(prof.skill_v32.habits)
                    : botskill::WeaponHandlingParams{0, 1.0f, 0.0f};
                const int32_t eff_swap_delay_ms = (cand_swap == SWAP_LAST_STAND_UNUSABLE)
                    ? 0
                    : ((use_v32_habits ? wh.swap_delay_ms : 0) + (sg_midburst_grace ? 350 : 0));
                if (cand_swap != SWAP_NONE) {
                    if (s.swap_cond_since_ms < 0) s.swap_cond_since_ms = in.now_ms;
                    if ((!use_v32_habits && !sg_midburst_grace) ||
                        (in.now_ms - s.swap_cond_since_ms) >= eff_swap_delay_ms) {
                        state_out.want_secondary_swap = true;
                        state_out.swap_reason = cand_swap;
                    }
                } else {
                    s.swap_cond_since_ms = -1;
                }
                state_out.swap_cond_pending = state_out.want_secondary_swap || (s.swap_cond_since_ms >= 0);

                if (in.is_riotshield && !last_stand && eff_vis_live && !in.is_air) {
#ifndef BODY_MUTANT_SHIELD_NO_CROUCH_ADVANCE
                    const bool took_recent_hit = (in.now_ms >= in.took_damage_ms) &&
                                                 ((in.now_ms - in.took_damage_ms) <= 1500);
                    const bool under_fire = in.target_firing_at_me || took_recent_hit || (eff_pressure >= 0.35f);
                    bool shield_habit_ok = true;
                    if (use_v32_habits) {
                        std::uint32_t rh = (s.plan_seq * 2654435761u) ^
                                           (static_cast<std::uint32_t>(bot_ent) * 2246822519u);
                        rh = (rh ^ (rh >> 16)) * 0x45d9f3bu;
                        const float u = static_cast<float>(rh & 0xFFFFu) / 65535.0f;
                        shield_habit_ok = (u < wh.shield_crouch_rate_01);
                    }
                    if (!state_out.want_secondary_swap && !did_melee && under_fire && shield_habit_ok &&
                        dist_sq <= (kShieldCrouchMaxDistU * kShieldCrouchMaxDistU)) {
                        state_out.want_crouch_advance = true;
                        ++stats_.shield_crouch_advances;
                    }
#endif
                }
                if (use_v32_habits && !last_stand && !in.is_c4death && eff_vis_live && !in.is_air && !did_melee &&
                    !state_out.want_secondary_swap &&
                    dist_sq >= (180.0f * 180.0f) && dist_sq <= (950.0f * 950.0f)) {
                    std::uint32_t uh = (s.plan_seq * 3266489917u) ^
                                       (static_cast<std::uint32_t>(bot_ent) * 668265263u);
                    uh = (uh ^ (uh >> 16)) * 0x45d9f3bu;
                    const float u = static_cast<float>(uh & 0xFFFFu) / 65535.0f;
                    state_out.want_underbarrel_switch = (u < wh.underbarrel_rate_01);
                }
                if (state_out.want_secondary_swap) {
                    ++stats_.swap_requests;
                    if (state_out.swap_reason == SWAP_PRIMARY_DRY) ++stats_.swap_primary_dry;
                }
                // Wasteland: Smart out-of-range action with 1.35x -> 1.08x hysteresis latch
                // (2200 ms TTL, instant 1-frame clear on engaged_or_pinned; zero pacifist mannequins!).
                const bool short_gun_class =
                    eff_vis_live && !in.is_air && !unfair_v32 && !in.is_sniper && !in.is_launcher &&
                    !in.is_riotshield && !in.is_shotgun &&
                    in.gun_window_range_u > 100.0f && in.gun_window_range_u < 1500.0f;
                const bool oor_latch_live =
                    s.oor_short_latched && (s.oor_latch_ent == in.target_ent) && (in.now_ms <= s.oor_latch_until_ms);
#ifdef BODY_MUTANT_OOR_NO_HYSTERESIS
                (void)short_gun_class;
                (void)oor_latch_live;
                const bool short_gun_oor = short_gun_far;
#else
                const bool short_gun_oor =
                    short_gun_far || (short_gun_class && oor_latch_live &&
                                      (target_dist_u > 1.08f * in.gun_window_range_u));
#endif
                const bool took_recent_hit_r = (in.now_ms >= in.took_damage_ms) &&
                                               ((in.now_ms - in.took_damage_ms) <= 1500);
#ifdef BODY_MUTANT_SHORT_GUN_MUTES_UNDER_FIRE
                (void)took_recent_hit_r;
                const bool engaged_or_pinned = false;
#else
                const bool engaged_or_pinned = took_recent_hit_r || in.target_firing_at_me ||
                                               !in.target_unaware || in.objective_pinned || last_stand;
#endif
                if (engaged_or_pinned || !short_gun_oor || state_out.want_secondary_swap) {
                    s.oor_short_latched = false;
                    s.oor_latch_ent = -1;
                    s.oor_latch_until_ms = -100000;
                } else if (short_gun_oor && !state_out.want_secondary_swap) {
                    s.oor_short_latched = true;
                    s.oor_latch_ent = in.target_ent;
                    s.oor_latch_until_ms = in.now_ms + 2200;
                    state_out.want_break_los_retreat = true;
                    state_out.oor_action = OOR_SHORT_GUN_MUTE;
                    can_fire = false;
                    want_ads = false;
                    bcmd.hold_mask &= ~(kCombatBtnAds | kCombatBtnHoldBreath);
                    state_out.ads_now = false;
                }
                if (in.oor_hold_fire_stalk && !engaged_or_pinned) {
                    can_fire = false;
                    want_ads = false;
                    bcmd.hold_mask &= ~(kCombatBtnAds | kCombatBtnHoldBreath);
                    state_out.ads_now = false;
                }
            }

            // Step 3: Perceptual sight_shake (GunKick + Focus flinch + 0.5*ViewKick) x Attachment Clarity
            // #3: when bots_human_gunplay_v2 == 1, stop RDS/Holo clarity_mult (0.55x) from halving damage flinch!
            const float eff_clarity = fastmove::clampf(in.clarity_mult, 0.35f, 1.50f);
            const float legacy_sight_shake =
                (std::fabs(in.gun_kick_pitch) + std::fabs(in.gun_kick_yaw) +
                 std::fabs(out_slot.recoil_state.flinch_off_p) + 0.5f * std::fabs(out_slot.recoil_state.vk_pitch)) *
                eff_clarity;
            const float sight_shake = in.human_gunplay_v2
                ? ((std::fabs(in.gun_kick_pitch) + std::fabs(in.gun_kick_yaw) +
                    0.5f * std::fabs(out_slot.recoil_state.vk_pitch)) * eff_clarity +
                   std::fabs(out_slot.recoil_state.flinch_off_p))
                : legacy_sight_shake;
            // Low-ammo pure trigger discipline state (zero comfort-box buff; synced kill_tail; 180 ms anti-freeze)
            const bool low_ammo_active =
                low_ammo_engaged_for_seq(la_eval, prof.archetype_id, s.plan_seq, bot_ent);
            s.last_low_ammo_active = low_ammo_active;
            const bool la_arch_loose = (prof.archetype_id == 0u || prof.archetype_id == 5u ||
                                        prof.archetype_id == 10u || prof.archetype_id == 12u);
            const bool la_under_fire = (in.now_ms >= in.took_damage_ms) &&
                                       ((in.now_ms - in.took_damage_ms) <= 350);
#ifdef BODY_MUTANT_LOW_AMMO_NO_ANTIFREEZE
            const bool la_anti_freeze = false;
#else
            const bool la_anti_freeze = low_ammo_active && eff_vis_live && la_under_fire &&
                                        (dist_sq < 450.0f * 450.0f) && (s.low_ammo_hold_ms >= 180);
#endif
            const bool la_strict = low_ammo_active && !la_anti_freeze;
            if (la_strict) ++stats_.la_disciplined_ticks;
            if (la_anti_freeze) ++stats_.la_antifreeze_releases;
            const float sk_la = (prof.use_sheet && prof.has_skill_v32)
                ? (prof.skill_v32.unfair_override
                       ? 100.0f
                       : (0.5f * prof.skill_v32.habits + 0.5f * prof.skill_v32.aim))
                : fastmove::clampf(static_cast<float>(prof.skill_band) * (100.0f / 7.0f), 0.0f, 100.0f);
            bool la_suppressed_fire = false;

            const bool ranged_burst_zone = (dist_sq > 866.0f * 866.0f);  // > 22 m
            const bool cqc_panic_spray = !la_strict && eff_vis_live && in.is_full_auto && !in.is_sniper &&
                                         !in.is_launcher && !in.is_shotgun &&
                                         (dist_sq < 787.0f * 787.0f) && (eff_pressure >= 0.45f);  // < 20 m

            // Step 3: 3 ms Drag-Scope cross-gate (kCombatFlagFireOnCross) for scoped snipers sweeping onto target
            const bool drag_scope_arm = can_fire && eff_vis_live && in.is_sniper && want_ads &&
                                        ((prof.use_sheet && prof.sheet.drag_scope) || (!prof.use_sheet &&
                                         (prof.archetype_id == 3u)) || (in.ads_frac >= 0.80f && err_live_deg <= 8.0f && err_live_deg > 1.2f));
            if (drag_scope_arm) {
                bcmd.combat_flags |= kCombatFlagFireOnCross;
                bcmd.cross_cone_deg = (prof.archetype_id == 3u) ? 1.8f : 1.4f;
                if (prof.use_sheet) bcmd.cross_cone_deg = prof.sheet.cross_cone_deg;
            }

            bool eager_midfire = false;
            float eager_cone_deg = 0.0f;
            const bool barrel_stuff = (dist_sq < 100.0f * 100.0f);
            const bool multi_bullet_ok = !in.is_air && !in.is_sniper && !in.is_launcher && !in.is_shotgun && !in.is_riotshield;
            // Wave A W6: Startled Hip-into-ADS firing while raising sights (want_ads && ads_frac < 0.85, 0% ADS gate
            // at ~19 deg cone for multi-bullet weapons, excluding snipers/launchers/OIC past barrel-stuff <100 u).
            // Covers both <260 u (LMGs/burst/pistols with hip_dist <= 254 u) and each gun's immediate hip-to-ADS
            // transition band (hip_dist .. min(hip_dist + 100 u, 450 u)) so ARs/SMGs don't freeze past hip_dist,
            // while pure close hipfire (!want_ads) keeps its crisp stock cone.
            const float hip_dist_u = std::sqrt(hip2 > 0.0f ? hip2 : 0.0f);
            const float hip_into_ads_max_u = fastmove::clampf(
                (hip_dist_u + 100.0f > 260.0f) ? (hip_dist_u + 100.0f) : 260.0f, 260.0f, 450.0f);
            const bool raw_cqc_hip_into_ads = prof.use_sheet && prof.has_skill_v32 && eff_vis_live &&
                                              multi_bullet_ok && want_ads &&
                                              (in.oic_one_shot ? barrel_stuff
                                                               : (dist_sq < hip_into_ads_max_u * hip_into_ads_max_u));
            const float la_hip_ads_lim_u = la_under_fire ? 320.0f : 240.0f;
            const bool cqc_hip_into_ads = raw_cqc_hip_into_ads &&
                                          (!la_strict || (dist_sq <= la_hip_ads_lim_u * la_hip_ads_lim_u));
            const bool eff_panic_multi_bullet = panic_multi_bullet &&
                                                (!la_strict || (dist_sq <= 160.0f * 160.0f));
            const bool unfair_instant_ads = unfair_v32 && eff_vis_live && multi_bullet_ok && want_ads &&
                                            (!in.oic_one_shot || barrel_stuff);
            if (can_fire) {
                // Fire gate (_bot_recoil.gsc:1380-1452) + Universal Eager Trigger (OFF in OIC W2, OFF on Unc/Unfair)
                bool raw_eager_midfire = false;
                if (eff_vis_live && multi_bullet_ok && !in.oic_one_shot &&
                    want_ads && prof.use_sheet && prof.has_skill_v32) {
                    const botskill::EagerTriggerParams et = botskill::eager_trigger_params(
                        prof.skill_v32.habits, prof.skill_v32.aim, prof.archetype_id,
                        prof.skill_v32.calm_feet, prof.skill_v32.unfair_override);
                    if (et.enabled && in.ads_frac >= et.min_ads_frac && in.ads_frac < 1.0f &&
                        dist_sq < et.max_dist_u * et.max_dist_u) {
                        raw_eager_midfire = true;
#ifdef BODY_MUTANT_LOW_AMMO_EAGER_STUCK_240
                        const float la_eager_max_u = 240.0f;
#else
                        const float la_eager_max_u = 450.0f;
#endif
                        if (!la_strict || dist_sq <= la_eager_max_u * la_eager_max_u) {
                            eager_midfire = true;
                            eager_cone_deg = et.max_cone_deg;
                        }
                    }
                }
                const bool ads_midfire_ok = (cfg_.ads_midfire_dist > 0.0f) && !in.is_sniper && !in.is_launcher &&
                                            !in.is_shotgun &&
                                            (dist_sq < cfg_.ads_midfire_dist * cfg_.ads_midfire_dist);
                live_midfire_allow = (ads_midfire_ok || cqc_hip_into_ads || unfair_instant_ads ||
                                      eager_midfire || eff_panic_multi_bullet) &&
                                     !in.is_sniper && !in.is_launcher;
#ifndef BODY_MUTANT_KILLTAIL_DROPS_MIDFIRE
                const bool kt_carry_midfire = kt_live && kt_was_firing && s.last_live_fire_midfire_ok &&
                                              !in.oic_one_shot && !in.is_sniper && !in.is_launcher;
#else
                const bool kt_carry_midfire = false;
#endif
                const bool launcher_midfire_ok =
                    off_non_jav &&
                    ((in.is_arcing_gl || in.is_xm25)
                         ? (dist_sq <= 650.0f * 650.0f)
                         : (dist_sq <= 480.0f * 480.0f && in.ads_frac >= 0.40f));
                const bool midfire_ok = in.oic_one_shot
                    ? cqc_hip_into_ads
                    : (cqc_hip_into_ads || unfair_instant_ads || eager_midfire ||
                       eff_panic_multi_bullet || panic_sniper_noscope || panic_launcher_bypass ||
                       ads_midfire_ok || kt_carry_midfire || launcher_midfire_ok);
                const bool force_ads_fire_req = in.force_ads_to_fire && can_ads_weap;
                const bool gate_ok = force_ads_fire_req
                    ? (want_ads && in.ads_frac >= 0.999f)
                    : (!want_ads || (in.ads_frac >= 1.0f) || last_stand || prone || midfire_ok || drag_scope_arm);
                if (!gate_ok) {
                    if (la_strict) {
                        const bool stock_midfire_ok = in.oic_one_shot
                            ? raw_cqc_hip_into_ads
                            : (raw_cqc_hip_into_ads || unfair_instant_ads || raw_eager_midfire ||
                               panic_multi_bullet || panic_sniper_noscope || panic_launcher_bypass ||
                               ads_midfire_ok || kt_carry_midfire);
                        if (stock_midfire_ok) la_suppressed_fire = true;
                    }
                    can_fire = false;
                }
            }
            bool bloodlust_spray_active = false;
            if (can_fire) {
                // Cone requirement (_bot_aim.gsc:2230-2268) + OIC W2 tight cone + Bad Hands panic cones
                float cone_req = 0.99f;  // 8.11 deg stock
                const bool panic_shotgun_wide = panic_in_window && !in.is_air && !in.oic_one_shot &&
                                                in.is_shotgun && (dist_sq < 866.0f * 866.0f) &&
                                                (!la_strict || dist_sq <= 160.0f * 160.0f);
                if (in.is_air) {
#ifndef BODY_MUTANT_AIR_FIRST_SHOT_WIDE
                    if (!s.air_firing) cone_req = std::cos(3.0f * fastmove::kDeg2Rad);
#endif
                } else if (in.small_point_target && !in.is_shotgun) {
                    // Precision point targets (Bouncing Betty / Satchel): tight 2.5 deg cone, zero hipfire/bloodlust spray!
                    cone_req = std::cos(2.5f * fastmove::kDeg2Rad);
                } else if (in.oic_one_shot && !barrel_stuff) {
                    // W2 OIC: tighter firing cone on Veteran+ (Aim >= 62 or Unfair)
                    const bool oic_vet_plus = (prof.has_skill_v32 && (prof.skill_v32.aim >= 62.0f || prof.skill_v32.unfair_override)) ||
                                              (!prof.has_skill_v32 && prof.use_sheet && prof.sheet.comfort_deg <= 0.75f);
                    if (oic_vet_plus) cone_req = std::cos(4.0f * fastmove::kDeg2Rad);
                } else if (in.oic_one_shot && barrel_stuff) {
                    cone_req = std::cos(12.0f * fastmove::kDeg2Rad);
                } else if (panic_launcher_bypass && s.panic_cone_deg > 8.11f) {
                    cone_req = std::cos(s.panic_cone_deg * fastmove::kDeg2Rad);
                } else if (in.is_arcing_gl) {
                    const float gl_cone_deg = (dist_sq <= 700.0f * 700.0f) ? 12.0f : 8.5f;
                    cone_req = std::cos(gl_cone_deg * fastmove::kDeg2Rad);
                } else if (in.is_xm25) {
                    const float xm_cone_deg = (dist_sq <= 700.0f * 700.0f) ? 11.0f : 8.5f;
                    cone_req = std::cos(xm_cone_deg * fastmove::kDeg2Rad);
                } else if (off_non_jav) {
                    const float rk_cone_deg = (dist_sq <= 650.0f * 650.0f) ? 11.0f : 8.5f;
                    cone_req = std::cos(rk_cone_deg * fastmove::kDeg2Rad);
                } else if (panic_sniper_noscope && s.panic_sniper_cone_deg > 8.11f) {
                    cone_req = std::cos(s.panic_sniper_cone_deg * fastmove::kDeg2Rad);
                } else if (panic_shotgun_wide && s.panic_cone_deg > 8.11f) {
                    cone_req = std::cos(s.panic_cone_deg * fastmove::kDeg2Rad);
                } else if (eff_panic_multi_bullet && s.panic_cone_deg > 8.11f) {
                    cone_req = std::cos(s.panic_cone_deg * fastmove::kDeg2Rad);
                } else if (in.is_burst && prof.burst_cone_deg > 0.0f) {
                    cone_req = std::cos(prof.burst_cone_deg * fastmove::kDeg2Rad);
                } else if (in.is_shotgun && in.is_bolt_action && prof.pump_cone_deg > 0.0f) {
                    cone_req = std::cos(prof.pump_cone_deg * fastmove::kDeg2Rad);
                } else if (drag_scope_arm) {
                    cone_req = std::cos(8.5f * fastmove::kDeg2Rad);  // 3 ms cross-gate enforces exact cross_cone_deg + full_ads!
                } else if (!la_strict && eff_vis_live && in.is_full_auto && !in.is_sniper && !in.is_launcher &&
                           !in.is_shotgun && eff_bloodlust >= 0.35f) {
                    // Bloodlust multi-kill spray-transfer widens firing cone up to 28 deg (FF check stays ON!)
                    const float bl_t = fastmove::clampf((eff_bloodlust - 0.35f) / 0.35f, 0.0f, 1.0f);
                    const float cone_deg = 8.11f + (28.0f - 8.11f) * bl_t;
                    cone_req = std::cos(cone_deg * fastmove::kDeg2Rad);
                    bloodlust_spray_active = true;
                } else if (cqc_hip_into_ads && in.ads_frac < 0.85f) {
                    // W6: startled Hip-into-ADS firing inside ~260 u (~19 deg cone while sights raise)
                    cone_req = std::cos(19.0f * fastmove::kDeg2Rad);
                } else if (cqc_panic_spray) {
                    // Emergent CQC Panic Spray (< 20 m under pressure): holds continuous spray (FF guard stays ON!)
                    cone_req = std::cos(16.0f * fastmove::kDeg2Rad);
                } else if (eager_midfire && eager_cone_deg > 8.11f) {
                    cone_req = std::cos(eager_cone_deg * fastmove::kDeg2Rad);
                }
                const float pre_la_cone_req = cone_req;
#ifdef BODY_MUTANT_LOW_AMMO_CLAMPS_DRAGSCOPE
                const bool la_allow_cone_clamp = la_strict && eff_vis_live;
#else
                const bool la_allow_cone_clamp = la_strict && eff_vis_live && !drag_scope_arm;
#endif
                if (la_allow_cone_clamp) {
#ifdef BODY_MUTANT_LOW_AMMO_AKIMBO_TIGHT_ADS
                    const bool la_hip_exempt = false;
#else
                    const bool la_hip_exempt = la_eval.hipfire_only;
#endif
                    float tgt_cone_deg = la_hip_exempt
                        ? (7.0f - 1.0f * fastmove::clampf(sk_la * 0.01f, 0.0f, 1.0f))
                        : botskill::curve3(sk_la, 6.5f, 4.5f, 2.8f);
#ifndef BODY_MUTANT_LOW_AMMO_CQC_CHOKES_ELITE
                    // WS1 #5: On actively visible CQC/mid targets (< 700 u), never shrink low-ammo cone below Regular 4.5 deg.
                    if (!la_hip_exempt && (dist_sq < 700.0f * 700.0f) && (tgt_cone_deg < 4.5f)) {
                        tgt_cone_deg = 4.5f;
                    }
#endif
                    if (la_arch_loose) tgt_cone_deg += 1.0f;
                    if (in.target_hit_recently) tgt_cone_deg += 1.5f;
                    tgt_cone_deg = fastmove::clampf(tgt_cone_deg, 2.5f, 8.11f);
                    const float blend_t = fastmove::clampf((target_dist_u - 120.0f) * (1.0f / 140.0f), 0.0f, 1.0f);
                    const float eff_la_cone_deg = 8.11f + (tgt_cone_deg - 8.11f) * blend_t;
                    const float la_cone_cos = std::cos(eff_la_cone_deg * fastmove::kDeg2Rad);
                    if (la_cone_cos > cone_req) cone_req = la_cone_cos;
                }
#ifndef BODY_MUTANT_KILLTAIL_SNAPS_CONE
                if (kt_live && kt_was_firing) {
                    if (s.last_live_fire_cone_req < cone_req) {
                        cone_req = s.last_live_fire_cone_req;
                    }
                    if (in.is_full_auto && !in.is_sniper && !in.is_launcher && !in.is_shotgun && !in.oic_one_shot) {
                        const float kt_auto_cone = std::cos(14.0f * fastmove::kDeg2Rad);
                        if (kt_auto_cone < cone_req) cone_req = kt_auto_cone;
                    }
                }
#endif
                live_cone_req = cone_req;
                if (!in.is_c4death && dot <= cone_req) {
                    if (la_strict && (dot > pre_la_cone_req)) {
                        la_suppressed_fire = true;
                    }
                    can_fire = false;
                }
            }
            if (la_suppressed_fire) {
                const int32_t dt_hold = (last_plan_ms > -100000 && in.now_ms > last_plan_ms &&
                                         (in.now_ms - last_plan_ms) <= 200)
                    ? (in.now_ms - last_plan_ms)
                    : 50;
                s.low_ammo_hold_ms += dt_hold;
                if (s.low_ammo_hold_ms > 2000) s.low_ammo_hold_ms = 2000;
            } else if (!low_ammo_active || !eff_vis_live || (!la_anti_freeze && can_fire)) {
                s.low_ammo_hold_ms = 0;
            }
#ifdef BODY_MUTANT_AIR_DUMP_IGNORED
            const bool air_dump = false;
#else
            const bool air_dump = in.is_air;
#endif
            const bool la_burst_zone = la_strict && !in.target_hit_recently && eff_vis_live &&
                                       in.is_full_auto && !in.is_sniper && !in.is_launcher &&
                                       ((dist_sq > 472.0f * 472.0f && in.target_trace_ms <= 350) ||
                                        (dist_sq >= 650.0f * 650.0f));
            if (can_fire && !air_dump && !unfair_v32 && (ranged_burst_zone || la_burst_zone) &&
                in.is_full_auto && !in.is_sniper && !in.is_launcher &&
                !cqc_panic_spray && in.recoil_v4_enabled) {
                // Ranged Sight-Reset Bursts (> 22 m): Wasteland scales shake tolerance & pause
                // by Habits + WeaponRole (low/mid-Habits SMGs over-spray then 250-380 ms pause; Elite/Legend keep 150 ms).
                const float shake_bar = 1.05f + 1.15f * skill_t + 0.30f * eff_conf - 0.35f * eff_pressure;
                float bar = prof.use_sheet ? botskill::shake_bar(prof.sheet, eff_pressure, eff_conf) : shake_bar;
                int32_t burst_pause_ms = 150;
                if (prof.use_sheet && prof.has_style_v2) {
                    bar *= prof.style_v2.shake_bar_mult;
                } else if (prof.use_sheet && in.is_lmg) {
                    bar *= botstyle::kLmgShakeBarMult;
                }
                if (prof.use_sheet && prof.has_skill_v32) {
                    const botskill::RangedBurstParams rbp =
                        botskill::ranged_burst_params(prof.skill_v32.habits, in.weapon_role);
                    bar *= rbp.shake_mult;
                    burst_pause_ms = rbp.pause_ms;
                }
                if (la_burst_zone || (la_strict && !in.target_hit_recently && ranged_burst_zone)) {
                    bar *= 0.70f;
                }
                if (!kt_live && sight_shake > bar && in.now_ms >= s.burst_reset_until_ms) {
                    s.burst_reset_until_ms = in.now_ms + burst_pause_ms;
                }
                if (in.now_ms < s.burst_reset_until_ms) {
                    can_fire = false;
                }
            } else if (cqc_panic_spray || air_dump) {
                s.burst_reset_until_ms = 0;
            }
            if (can_fire && !in.is_c4death && ((!air_dump && in.recoil_hold_fire) || launcher_settling)) {
                can_fire = false;
            }

            // 50 ms Hardened Barrel-Ray Launcher Self-Blast Guard (H-025 + WS1C, ZERO traces at 3 ms!)
            // - Core floor: 210 u GL/XM25, 230 u RPG/SMAW; Hardcore FF ON: >= 260 u margin.
            // - Bypasses 200 ms cache when moving (v2 > 400) or off-axis (cone_err > 4 deg).
            // - Traces live muzzle vector (or GL launch tangent) out to eff_la_safe + 40 u via CONTENTS_CLIPMISSILE.
#ifndef BODY_MUTANT_LAUNCHER_SELF_BLAST
            if (can_fire && (in.is_launcher || in.is_offensive_launcher || in.is_arcing_gl) &&
                !in.is_c4death && !(panic_launcher_bypass && !in.force_ads_to_fire) &&
                eff_la_safe > 0.0f && cb.launcher_hit_dist) {
                const bool bypass_la_cache =
                    (s.launcher_safe_cache_ms < 0) ||
                    ((in.now_ms - s.launcher_safe_cache_ms) > 200) ||
                    (v2 > 400.0f) ||
                    (dot < std::cos(4.0f * fastmove::kDeg2Rad));
                if (bypass_la_cache) {
                    s.launcher_safe_cache_ms = in.now_ms;
                    const Vec3f probe_end = planner_detail::launcher_muzzle_probe_end(
                        in.eye, fire_view_p, fire_view_y, in.is_arcing_gl,
                        in.proj_speed_ups, in.proj_speed_up_ups, eff_la_safe + 40.0f);
                    const float hit_d = cb.launcher_hit_dist(in.eye, probe_end, bot_ent, cb.user);
                    s.launcher_safe_ok = (hit_d >= eff_la_safe);
                }
                if (!s.launcher_safe_ok) {
                    can_fire = false;
                    ++stats_.launcher_blocks;
                }
            }
#endif

            // 50 ms Friendly-Fire guard (ZERO traces at 3 ms!):
            // - For c4death_mp (omnidirectional 400 u sphere): skip forward bullet ray in Core,
            //   and block on 360-deg 400 u teammate proximity when Hardcore FF is ON.
            // - For guns/launchers: forward muzzle-line trace using fire_view_p/y (never bypassed!).
#ifndef BODY_MUTANT_FF_SHOOTS_TEAMMATE
            if (can_fire && in.is_c4death) {
                if (((in.special_flags & kSpecialFlagFriendlyFireOn) != 0u) && in.c4death_ally_in_blast) {
                    can_fire = false;
                    bcmd.ff_blocked = 1u;
                    ++stats_.ff_blocks;
                }
            }
            bool check_ff = can_fire && !in.is_c4death && in.teambased && (cb.friendly_in_line != nullptr);
#ifdef BODY_MUTANT_BLOODLUST_FF_BYPASS
            // Mutant M7: mistakenly skips FF check during Bloodlust spray-transfer!
            if (bloodlust_spray_active) check_ff = false;
#else
            (void)bloodlust_spray_active;
#endif
#ifdef BODY_MUTANT_CQC_PANIC_FF_BYPASS
            // Mutant M14: mistakenly skips FF check during CQC Panic Spray!
            if (cqc_panic_spray) check_ff = false;
#else
            (void)cqc_panic_spray;
#endif
            if (check_ff) {
                const float d = std::sqrt(dist_sq > 1.0f ? dist_sq : 1.0f);
                const Vec3f fwd = planner_detail::angles_to_forward(fire_view_p, fire_view_y);
                const Vec3f end_pt = planner_detail::v3_add(in.eye, planner_detail::v3_scale(fwd, d));
                if (cb.friendly_in_line(in.eye, end_pt, bot_ent, cb.user)) {
                    can_fire = false;
                    bcmd.ff_blocked = 1u;
                    ++stats_.ff_blocks;
                }
            }
#else
            (void)bloodlust_spray_active;
            (void)cqc_panic_spray;
#endif

            live_can_fire = can_fire;
#ifndef BODY_MUTANT_SPRINT_CANCEL_KEEPS_ADS
            if (in.suppress_ads_for_sprint_cancel) {
                can_fire = false;
                live_can_fire = false;
            }
#endif
            if (can_fire) {
                if (in.is_c4death) {
                    bcmd.hold_mask |= kCombatBtnAttack;
                    state_out.firing_now = true;
                } else if (in.is_full_auto) {
                    bcmd.hold_mask |= bcmd.fire_btn_mask;
                    if (in.is_akimbo) bcmd.hold_mask |= kCombatBtnDualLeft;
                    state_out.firing_now = true;
                } else {
                    // Semi-auto / burst / bolt-action: human cadence via monotonic pulse_gen (!)
                    int32_t cd_ms = (prof.semi_floor_ms > 50) ? prof.semi_floor_ms : 50;
                    const bool panic_semi_mash = !la_strict && panic_in_window && !in.is_bolt_action && !in.is_sniper &&
                                                 !in.is_launcher && !in.is_shotgun && !in.oic_one_shot &&
                                                 (dist_sq < 866.0f * 866.0f);
                    if (in.is_bolt_action && prof.bolt_min_ms > cd_ms) {
                        cd_ms = prof.bolt_min_ms;
                    } else if (!in.is_bolt_action && in.recoil_v4_enabled) {
                        // Step 3 semi-auto pacing: -18% tap jitter + frantic mash / CQC double-tap + ranged settle tap
                        const float jitter = 0.82f + 0.36f * planner_detail::rand_unit(s.rng_state);
                        float f_cd = static_cast<float>(cd_ms) * jitter;
                        if (panic_semi_mash) {
                            f_cd *= s.panic_semi_cd_mult;
                        } else if (!la_strict && !in.oic_one_shot && dist_sq < 472.0f * 472.0f && eff_pressure >= 0.40f) {
                            f_cd *= 0.82f;  // < 12 m CQC panic double-tap
                        } else if (dist_sq > 984.0f * 984.0f && sight_shake > 0.60f) {
                            f_cd *= 1.25f;  // > 25 m ranged sight-settle tap
                        }
                        if (prof.use_sheet && prof.has_style_v2 && prof.style_v2.semi_mult > 0.0f) {
                            f_cd *= prof.style_v2.semi_mult;
                        }
                        const float floor_cd = panic_semi_mash ? 130.0f : 120.0f;
                        if (f_cd < floor_cd) f_cd = floor_cd;
                        cd_ms = static_cast<int32_t>(f_cd + 0.5f);
                    } else if (panic_semi_mash) {
                        float f_cd = static_cast<float>(cd_ms) * s.panic_semi_cd_mult;
                        if (f_cd < 130.0f) f_cd = 130.0f;
                        cd_ms = static_cast<int32_t>(f_cd + 0.5f);
                    }
                    if (la_strict && !in.target_hit_recently && !in.is_sniper && !in.is_launcher &&
                        !in.oic_one_shot && (!in.is_bolt_action || in.is_shotgun) &&
                        sk_la >= 45.0f && dist_sq > 180.0f * 180.0f) {
                        const float settle_m = 1.15f + 0.05f * fastmove::clampf((sk_la - 45.0f) / 55.0f, 0.0f, 1.0f);
                        cd_ms = static_cast<int32_t>(static_cast<float>(cd_ms) * settle_m + 0.5f);
                    }
                    if (in.oic_one_shot) {
                        // W2 OIC: enforce 350-450 ms confirm beat so bots with 2+ bullets never double-tap blindly
                        const float r_sk = prof.has_skill_v32 ? prof.skill_v32.reflexes : 50.0f;
                        const int32_t oic_confirm_ms = unfair_v32
                            ? 350
                            : botskill::detail::iround(botskill::detail::clampf(
                                  botskill::curve3(r_sk, 450.0f, 400.0f, 350.0f), 350.0f, 450.0f));
                        if (cd_ms < oic_confirm_ms) cd_ms = oic_confirm_ms;
                    }
#ifdef BODY_MUTANT_SEMI_BOLT_SPAM
                    // Negative mutant: ignores human semi_floor / bolt_min_ms cooldown!
                    cd_ms = 0;
#endif
                    if (in.weapon_ready && in.now_ms >= s.semi_next_ms) {
                        ++s.pulse_gen;
                        bcmd.pulse_gen = s.pulse_gen;
                        bcmd.pulse_mask |= bcmd.fire_btn_mask;
                        if (in.is_akimbo) bcmd.pulse_mask |= kCombatBtnDualLeft;
                        s.semi_next_ms = in.now_ms + cd_ms;
                        state_out.firing_now = true;
                        ++stats_.semi_pulses;
                    }
                }

                // Latch 1-shot offensive launcher corner-splash so only 1 splash shot fires per sight loss!
                if (launcher_corner_splash_ok && state_out.firing_now) {
                    s.launcher_corner_shot_ent = in.target_ent;
                }
                // Latch frozen shoot_after_point on genuine visible gunfire acceptance
                if (eff_vis_live && state_out.firing_now && !in.is_c4death) {
                    s.after_valid = true;
                    s.after_point = in.target_pt;
                    s.after_ent = in.target_ent;
                    s.after_spawn_seq = in.target_spawn_seq;
                    s.after_until_ms = in.now_ms + (prof.shoot_after_ms > 0 ? prof.shoot_after_ms : 0);
                    if (in.is_shotgun) {
                        s.last_sg_fire_ms = in.now_ms;
                        s.last_sg_fire_ent = in.target_ent;
                    }
                    if (in.is_air) s.air_firing = true;
                    if (s.panic_active) {
                        s.panic_shot_fired = true;
                        s.panic_launcher_hip = false;
                        s.panic_sniper_hip = false;
                    }
                    if (prof.use_sheet && prof.sheet.miss_walk_ms > 0 &&
                        s.miss_walk_elapsed_ms < prof.sheet.miss_walk_ms) {
                        s.miss_walk_elapsed_ms += 50;
                    }
                }
            }
        }
        if (eff_vis_live) {
            if (state_out.firing_now) {
                s.last_live_firing = true;
                s.last_live_fire_midfire_ok = live_midfire_allow;
                s.last_live_fire_cone_req = live_cone_req;
            } else if (in.is_full_auto || !live_can_fire || (in.weapon_ready && in.now_ms >= s.semi_next_ms)) {
                s.last_live_firing = false;
                s.last_live_fire_midfire_ok = false;
                s.last_live_fire_cone_req = 0.99f;
            }
        } else if (!kt_live && target_lost_look && !state_out.firing_now &&
                   (in.is_full_auto || !allow_tail_fire || !live_can_fire ||
                    (in.weapon_ready && in.now_ms >= s.semi_next_ms))) {
            s.last_live_firing = false;
            s.last_live_fire_midfire_ok = false;
            s.last_live_fire_cone_req = 0.99f;
            s.has_last_live_aim_pt = false;
            s.last_live_comfort_p = 0.0f;
            s.last_live_comfort_y = 0.0f;
        }

        if (in.now_ms >= in.took_damage_ms && (in.now_ms - in.took_damage_ms) <= 500) {
            plan.plan_flags |= kAimPlanFlagCloseCombatDmg;
        }
#ifndef BODY_MUTANT_SPRINT_CANCEL_KEEPS_ADS
        if (in.suppress_ads_for_sprint_cancel) {
            bcmd.hold_mask &= ~(kCombatBtnAds | kCombatBtnHoldBreath | kCombatBtnAttack | kCombatBtnDualLeft);
            bcmd.pulse_mask &= ~(kCombatBtnAttack | kCombatBtnDualLeft);
            bcmd.pre_ads_active = 0u;
            state_out.ads_now = false;
            state_out.firing_now = false;
            state_out.pre_ads_want = false;
        }
#endif
        s.last_view_tier = VIEW_COMBAT_AIM;
        out_slot.aim_plan = plan;
        out_slot.btn_cmd = bcmd;
        return state_out;
    }

    // ---- Tier 3B: Smoke-Site Blind-Spray on fresh heard S&D briefcase cue
    // Strictly below real visible targets/kill-tails; respects FF check, ammo (>2), non-sniper/launcher, and burst cooldown.
    {
#ifdef BODY_MUTANT_SMOKE_SPRAY_IGNORES_AMMO
        const bool ss_ammo_ok = true;
#else
        const bool ss_ammo_ok = (in.clip_ammo > 2) && !in.is_reloading && !la_eval.active;
#endif
        const bool ss_eligible =
            !flashed && !in.mantle_look_active && !hold_fire_hands && ss_ammo_ok &&
            ((in.fire_policy & kFirePolicyAllowFire) != 0u) &&
            ((in.special_flags & kSpecialFlagPlantDefuse) == 0u) &&
            !in.is_riotshield && !in.is_launcher && !in.is_sniper && !in.is_bolt_action;
#ifdef BODY_MUTANT_SMOKE_SPRAY_NO_COOLDOWN
        const bool ss_cd_ok = true;
#else
        const bool ss_cd_ok = (in.now_ms >= s.smoke_spray_cd_ms);
#endif
        if (!ss_eligible || !in.smoke_spray_req) {
            s.smoke_spray_end_ms = 0;
        } else if (in.now_ms >= s.smoke_spray_end_ms && ss_cd_ok) {
            const float jx = (planner_detail::rand_unit(s.rng_state) * 2.0f - 1.0f) * 10.0f;
            const float jy = (planner_detail::rand_unit(s.rng_state) * 2.0f - 1.0f) * 10.0f;
            const float jz = (planner_detail::rand_unit(s.rng_state) * 2.0f - 1.0f) * 3.0f;
            s.smoke_spray_latched_pt = Vec3f{
                in.smoke_spray_pt.x + jx,
                in.smoke_spray_pt.y + jy,
                in.smoke_spray_pt.z + jz};
            s.smoke_spray_end_ms = in.now_ms + 550;
            s.smoke_spray_cd_ms = in.now_ms + 2500;
            ++s.plan_seq;
        }
        if (ss_eligible && in.smoke_spray_req && in.now_ms < s.smoke_spray_end_ms) {
            const Vec3f aim_pt = s.smoke_spray_latched_pt;
            float tp = 0.0f, ty = 0.0f;
            planner_detail::vec_to_angles(planner_detail::v3_sub(aim_pt, in.eye), tp, ty);
            plan.view_tier = VIEW_COMBAT_AIM;
            plan.plan_seq = s.plan_seq;
            plan.target_pitch = detail::clamp_pitch(tp + in.recoil_pitch_off);
            plan.target_yaw = fastmove::angle_clamp_180(ty + in.recoil_yaw_off);
            plan.target_vel_pitch = 0.0f;
            plan.target_vel_yaw = 0.0f;
            plan.flick_dur_s = fastmove::clampf(prof.aim_time_s, 0.12f, 0.35f);
            plan.overshoot_frac = 0.0f;
            plan.arc_kappa = 0.0f;
            plan.plan_flags |= pack_mouse_sens_flag(prof.mouse_sens);

            bcmd.combat_btn_active = 1u;
            const float cur_p = out_slot.aim_state.initialized ? out_slot.aim_state.live_view.pitch : in.viewangles.x;
            const float cur_y = out_slot.aim_state.initialized ? out_slot.aim_state.live_view.yaw : in.viewangles.y;
            const float dot = planner_detail::cone_dot_angles(aim_pt, in.eye, cur_p, cur_y);
            bool can_fire = (dot > 0.99f) && !in.recoil_hold_fire;
#if !defined(BODY_MUTANT_FF_SHOOTS_TEAMMATE) && !defined(BODY_MUTANT_SMOKE_SPRAY_FF_BYPASS)
            if (can_fire && in.teambased && cb.friendly_in_line != nullptr) {
                const float dist_sq = planner_detail::v3_len_sq(planner_detail::v3_sub(aim_pt, in.eye));
                const float d = std::sqrt(dist_sq > 1.0f ? dist_sq : 1.0f);
                const Vec3f fwd = planner_detail::angles_to_forward(cur_p, cur_y);
                const Vec3f end_pt = planner_detail::v3_add(in.eye, planner_detail::v3_scale(fwd, d));
                if (cb.friendly_in_line(in.eye, end_pt, bot_ent, cb.user)) {
                    can_fire = false;
                    bcmd.ff_blocked = 1u;
                    ++stats_.ff_blocks;
                }
            }
#endif
            if (can_fire) {
                if (in.is_full_auto) {
                    bcmd.hold_mask |= bcmd.fire_btn_mask;
                    if (in.is_akimbo) bcmd.hold_mask |= kCombatBtnDualLeft;
                    state_out.firing_now = true;
                } else {
                    const int32_t cd_ms = (prof.semi_floor_ms > 50) ? prof.semi_floor_ms : 50;
                    if (in.weapon_ready && in.now_ms >= s.semi_next_ms) {
                        ++s.pulse_gen;
                        bcmd.pulse_gen = s.pulse_gen;
                        bcmd.pulse_mask |= bcmd.fire_btn_mask;
                        if (in.is_akimbo) bcmd.pulse_mask |= kCombatBtnDualLeft;
                        s.semi_next_ms = in.now_ms + cd_ms;
                        state_out.firing_now = true;
                        ++stats_.semi_pulses;
                    }
                }
            }
            ++stats_.smoke_spray_plans;
            s.tier4_saccade_valid = false;
            s.last_view_tier = VIEW_COMBAT_AIM;
#ifndef BODY_MUTANT_SPRINT_CANCEL_KEEPS_ADS
            if (in.suppress_ads_for_sprint_cancel) {
                bcmd.hold_mask &= ~(kCombatBtnAds | kCombatBtnHoldBreath | kCombatBtnAttack | kCombatBtnDualLeft);
                bcmd.pulse_mask &= ~(kCombatBtnAttack | kCombatBtnDualLeft);
                bcmd.pre_ads_active = 0u;
                state_out.ads_now = false;
                state_out.firing_now = false;
                state_out.pre_ads_want = false;
            }
#endif
            out_slot.aim_plan = plan;
            out_slot.btn_cmd = bcmd;
            return state_out;
        }
    }

    // ---- Tier 4: Non-Combat Look (soft cue > corridor-first when moving > Belief pre-aim)
    s.kill_tail_latched = false;
    s.after_valid = false;
    s.last_target_ent = -1;
    s.unscoping_to_turn = false;  // reset on Tier 3 exit
    s.air_firing = false;
    s.last_low_ammo_active = false;
    s.low_ammo_hold_ms = 0;
    s.swap_cond_since_ms = -1;
    reset_panic_state(s);
    reset_kill_tail_continuity(s);
    bcmd.combat_btn_active = 0u;

    const float speed2d = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
    const bool moving_any = (speed2d > 35.0f);  // covers careful pace=2 walking AND sprint !
    const bool sprinting = (in.pm_flags & botnav::hal::GameTraits::PmFlags::kSprinting) != 0u;
    if (!in.goal_active || speed2d <= 30.0f) {
        s.moving_preads_latched = false;
    } else if (speed2d >= 55.0f) {
        s.moving_preads_latched = true;
    }

#ifdef BODY_MUTANT_LOOK_MODE0_RESURRECTS_BELIEF
    const bool allow_internal_belief = true;
#else
    const bool allow_internal_belief = !in.gaze_arbiter_active;
#endif
    const bool mantle_look = in.mantle_look_active && in.has_corridor_look;
    bool have_look = false;
    bool is_soft_override = false;
    bool using_belief_preaim = false;
    Vec3f look_target{};
#ifdef BODY_MUTANT_MANTLE_OVERRIDDEN_BY_BELIEF
    if (in.look_mode == kLookModeOverrideSoft && in.has_look_pt) {
#else
    if (mantle_look) {
        have_look = true;
        look_target = in.corridor_look_pt;
    } else if (in.look_mode == kLookModeOverrideSoft && in.has_look_pt) {
#endif
        have_look = true;
        is_soft_override = true;
        look_target = in.look_pt;
    } else if (in.has_corridor_look && moving_any) {
        // Corridor-first while moving (careful walk OR sprint): follow corner-slicing lookahead;
        // slice a belief doorway when high-threat (>=0.30) and within preaim_cone (+/-85 careful, +/-55 sprint),
        // unless GazeArbiter owns look_mode==0 selection (preventing vetoed Belief resurrection).
        have_look = true;
        look_target = in.corridor_look_pt;
        if (allow_internal_belief && in.has_belief_preaim && in.belief_preaim_prob >= 0.30f) {
            float cp = 0.0f, cy = 0.0f, bp = 0.0f, by = 0.0f;
            planner_detail::vec_to_angles(planner_detail::v3_sub(in.corridor_look_pt, in.eye), cp, cy);
            planner_detail::vec_to_angles(planner_detail::v3_sub(in.belief_preaim_pt, in.eye), bp, by);
#ifdef BODY_MUTANT_BELIEF_PREAIM_STAYS_85
            const float preaim_cone = sprinting ? 55.0f : 85.0f;
#else
            const float preaim_cone = sprinting
                ? 55.0f
                : ((in.belief_preaim_prob >= 0.45f) ? 105.0f : 85.0f);
#endif
            if (std::fabs(fastmove::angle_clamp_180(by - cy)) <= preaim_cone) {
                look_target = in.belief_preaim_pt;
                using_belief_preaim = true;
            }
        }
    } else if (allow_internal_belief && in.has_belief_preaim) {
        have_look = true;
        using_belief_preaim = true;
        look_target = in.belief_preaim_pt;
    } else if (in.has_corridor_look) {
        have_look = true;
        look_target = in.corridor_look_pt;
    }

    // Step 3 BotBodyApiV4 + playtest feel fixes + bots_pre_ads_move (0=off, 1=corners, 2=normal, 3=high):
    // Gate Tier 4 Belief Pre-ADS to tactical/disciplined archetypes (Camper/Sniper/Sweat/Teamplayer/
    // Rifleman/Lurker/Pointman/Heavy/Marksman), non-sprinting careful approach (<210 u/s),
    // prob >= 0.45, and within <=85 deg of look direction!
    const bool tactical_preads_arch =
        (prof.archetype_id == 1u || prof.archetype_id == 2u ||
         prof.archetype_id == 6u || prof.archetype_id == 8u ||
         prof.archetype_id == 13u || prof.archetype_id == 14u ||
         prof.archetype_id == 15u || prof.archetype_id == 16u ||
         prof.archetype_id == 17u);
    const bool pre_ads_bot = prof.use_sheet ? prof.sheet.pre_ads : tactical_preads_arch;
    const float pre_ads_prob_min = (prof.use_sheet && prof.has_skill_v32)
        ? botskill::pre_ads_min_prob_for(prof.skill_v32.habits)
        : 0.45f;
    const bool eff_moving_preads = in.gaze_arbiter_active
        ? in.moving_preads_latched
        : (in.moving_preads_latched || s.moving_preads_latched);
#ifdef BODY_MUTANT_PREADS_MOVE0_LEAKS_BELIEF
    (void)eff_moving_preads;
    const bool belief_preads_move_ok = true;
    const float eff_pre_ads_prob_min = pre_ads_prob_min;
#else
    bool belief_preads_move_ok = true;
    float eff_pre_ads_prob_min = pre_ads_prob_min;
    if (eff_moving_preads && in.pre_ads_move_mode != 2u) {
        if (in.pre_ads_move_mode == 0u) {
            belief_preads_move_ok = false;
        } else if (in.pre_ads_move_mode == 1u) {
            const float bdx = in.belief_preaim_pt.x - in.eye.x;
            const float bdy = in.belief_preaim_pt.y - in.eye.y;
            const bool close_350 = (bdx * bdx + bdy * bdy) <= (350.0f * 350.0f);
            belief_preads_move_ok = close_350 || (in.belief_preaim_prob >= 0.55f);
        } else if (eff_pre_ads_prob_min > 0.30f) {
            eff_pre_ads_prob_min = 0.30f;
        }
    }
#endif
    if (!flashed && !in.mantle_look_active && !hold_fire_hands && pre_ads_bot && !sprinting && speed2d < 210.0f &&
        belief_preads_move_ok &&
        in.has_belief_preaim && in.belief_preaim_prob >= eff_pre_ads_prob_min &&
        !in.is_shotgun && !in.is_akimbo && !in.is_riotshield &&
        ((in.fire_policy & kFirePolicyAllowAds) != 0u)) {
        float bp = 0.0f, by = 0.0f;
        planner_detail::vec_to_angles(planner_detail::v3_sub(in.belief_preaim_pt, in.eye), bp, by);
        const float ref_yaw = s.tier4_saccade_valid ? s.tier4_hold_yaw : in.viewangles.y;
        if (std::fabs(fastmove::angle_clamp_180(by - ref_yaw)) <= 85.0f) {
            state_out.pre_ads_want = true;
            bcmd.pre_ads_active = 1u;
        }
    }
    if (!state_out.pre_ads_want && in.offangle_pre_ads && !in.mantle_look_active &&
        !flashed && !hold_fire_hands && !sprinting && speed2d < 210.0f &&
        !in.is_shotgun && !in.is_akimbo && !in.is_riotshield &&
        ((in.fire_policy & kFirePolicyAllowAds) != 0u)) {
        state_out.pre_ads_want = true;
        bcmd.pre_ads_active = 1u;
    }
#ifndef BODY_MUTANT_MIDAIR_PEEK_NO_ADS
    // Impromptu Jump-Arc: mid-air ADS on aggressive sprint-jump
    // corner peeks ("cameraing", IW5 0x42c6a0 removes airborne spread at ads_frac == 1.0).
    // Defense-in-depth archetype whitelist (rusher/quickscoper/rambo/sweat/loudmouth/streamer/gremlin/pointman/femboy; 0% camper/sniper/bot!).
    const bool jump_peek_arch =
        (prof.archetype_id == 0u || prof.archetype_id == 3u || prof.archetype_id == 5u ||
         prof.archetype_id == 6u || prof.archetype_id == 10u || prof.archetype_id == 11u ||
         prof.archetype_id == 12u || prof.archetype_id == 15u || prof.archetype_id == 19u);
    const bool calm_feet_ads = prof.use_sheet && prof.has_skill_v32 && prof.skill_v32.calm_feet;
    const bool midair_ads_bot = (prof.use_sheet ? prof.sheet.midair_ads : jump_peek_arch) && !calm_feet_ads;
    if (!state_out.pre_ads_want && in.impromptu_midair_ads && !in.mantle_look_active && midair_ads_bot &&
        !flashed && !hold_fire_hands && !sprinting &&
        !in.is_shotgun && !in.is_akimbo && !in.is_riotshield &&
        ((in.fire_policy & kFirePolicyAllowAds) != 0u)) {
        state_out.pre_ads_want = true;
        bcmd.pre_ads_active = 1u;
    }
#endif
    s.prev_pre_ads = state_out.pre_ads_want;

    if (have_look) {
        float lp = 0.0f, ly = 0.0f;
        planner_detail::vec_to_angles(planner_detail::v3_sub(look_target, in.eye), lp, ly);
        // WS2.2 descending-stair natural pitch: follow downward corridor waypoints up to +22 deg.
        if (!is_soft_override && !mantle_look && !using_belief_preaim && lp > 22.0f) {
            lp = 22.0f;
        }
        // Archetype/skill crosshair placement height (0 deg high-skill/Sweat/Sniper vs +4..+8 deg low-skill/Actual Bot)
        if (!is_soft_override && !mantle_look) {
            lp = detail::clamp_pitch(lp + (prof.use_sheet
                ? prof.sheet.droop_deg
                : planner_detail::tier4_crosshair_droop_deg(prof.skill_band, prof.archetype_id)));
        }
#ifndef BODY_MUTANT_TIER4_UNCLAMPED_SKY_PITCH
        if (!mantle_look) {
            lp = fastmove::clampf(lp, -28.0f, 32.0f);
        }
#endif

        // gameplay fix #1: Break synchronized 4 Hz Belief-clear metronome PERMANENTLY!
        // - NEVER allow belief_preaim flips to bypass fixation hold via sharp_corner!
        // - Independent per-bot calm holds: 1100-2300 ms when holding/belief_preaim, 350-650 ms when running corridor.
        // - 14 deg deadband prevents micro-reflicking on small drift; smooth 260-480 ms turn with 0 overshoot!
        const bool entering_tier4 = (s.last_view_tier != VIEW_NONCOMBAT_LOOK) || !s.tier4_saccade_valid;
        const float dy_t4 = std::fabs(fastmove::angle_clamp_180(ly - s.tier4_hold_yaw));
        const float dp_t4 = std::fabs(fastmove::angle_clamp_180(lp - s.tier4_hold_pitch));
        const bool timer_due = (in.now_ms >= s.tier4_next_saccade_ms);
        const bool above_deadband = (dy_t4 >= 14.0f) || (dp_t4 >= 10.0f);
        bool steep_pitch_recover = false;

#ifdef BODY_MUTANT_TIER4_SPLINE_GLIDE
        // Mutant M9: continuously updates Tier 4 look target every 50 ms (robotic spline glide!)
        (void)entering_tier4;
        (void)timer_due;
        (void)above_deadband;
        (void)using_belief_preaim;
        const bool do_update = true;
        const bool bump_seq = true;
#elif defined(BODY_MUTANT_TIER4_BELIEF_OSCILLATES)
        // Mutant M16: lets belief_preaim bypass fixation timer via sharp_corner (>40 deg) -> 250 ms metronome!
        const bool sharp_corner = (dy_t4 > 40.0f) || (dp_t4 > 25.0f);
        (void)above_deadband;
        (void)using_belief_preaim;
        const bool do_update = entering_tier4 || is_soft_override || sharp_corner || timer_due;
        const bool bump_seq = do_update;
#elif defined(BODY_MUTANT_CORNER_FREEZE_WALKING)
        // Negative mutant: refuses sharp_corner while walking -> freezes on old gaze around a 60 deg corner!
        (void)using_belief_preaim;
        const bool do_update = entering_tier4 || (timer_due && above_deadband);
        const bool bump_seq = do_update;
#else
        // Playtest feel fix:
        // - Stationary/holding (!moving_any): keep calm 1100-2300 ms independent holds (metronome lock intact!).
        // - Moving (moving_any): responsive 28 deg corridor corner break (180-320 ms hold) + 45 deg moving-belief
        //   turn after >= 350 ms so rounding corners feels crisp and never freezes on an old gaze!
        const bool sharp_corner = !using_belief_preaim && moving_any && ((dy_t4 > 28.0f) || (dp_t4 > 22.0f));
        const bool moving_belief_turn = using_belief_preaim && moving_any &&
                                        (dy_t4 > 45.0f) && ((in.now_ms - s.tier4_last_update_ms) >= 350);
#ifdef BODY_MUTANT_SMOOTH_SWEEP_SWALLOWED
        const bool smooth_sweep_due = false;
#else
        const bool smooth_sweep_due = in.gaze_smooth_sweep && ((dy_t4 >= 1.5f) || (dp_t4 >= 1.0f));
#endif
        const bool steep_hold_pitch =
            s.tier4_saccade_valid && (s.tier4_hold_pitch < -14.0f || s.tier4_hold_pitch > 16.0f);
        const bool steep_view_pitch =
            (in.viewangles.x < -14.0f || in.viewangles.x > 16.0f) &&
            (!s.tier4_saccade_valid || (in.now_ms - s.tier4_last_update_ms) >= 350);
        steep_pitch_recover = !mantle_look && lp >= -12.0f && lp <= 15.0f &&
                              (steep_hold_pitch || steep_view_pitch) &&
                              (std::fabs(lp - in.viewangles.x) >= 6.0f);
        bool do_update = false;
        bool bump_seq = false;
        if (mantle_look) {
            do_update = entering_tier4 || (dy_t4 >= 6.0f) || (dp_t4 >= 8.0f);
            // Never bump plan_seq on pitch-only dp_t4 so vertical jump rise never restarts ABCurve mid-air.
            bump_seq = entering_tier4 || (dy_t4 >= 12.0f);
#ifdef GAZE_MUTANT_NO_URGENT_BREAK
        } else if (entering_tier4 || sharp_corner || moving_belief_turn) {
#else
        } else if (entering_tier4 || in.gaze_urgent_break || sharp_corner || moving_belief_turn) {
#endif
            do_update = true;
            bump_seq = true;
        } else if (steep_pitch_recover) {
            do_update = true;
            bump_seq = true;
        } else if (smooth_sweep_due) {
            // Human Gaze Rev 2 §2.4: hold_scan beat transition (4-12 deg) bypasses 14 deg deadband cleanly!
            do_update = true;
            bump_seq = true;
        } else if (is_soft_override) {
            if (above_deadband) {
                do_update = true;
                bump_seq = (dy_t4 >= 18.0f || dp_t4 >= 12.0f);
            } else if (timer_due) {
                do_update = true;
                bump_seq = false;
            }
        } else if (timer_due) {
            if (above_deadband) {
                do_update = true;
                // Smooth corridor bends (<18 deg) while moving pursue gently without restarting a ballistic flick!
                bump_seq = using_belief_preaim || !moving_any || (dy_t4 >= 18.0f) || (dp_t4 >= 12.0f);
            } else {
                // Inside 14 deg deadband: refresh calm fixation timer without minting a new flick!
                const bool calm_hold = using_belief_preaim || !moving_any;
                const uint32_t base_ms = calm_hold ? 1100u : 180u;
                const uint32_t span_ms = calm_hold ? 1200u : 140u;
                const int32_t hold_ms = static_cast<int32_t>(
                    base_ms + (planner_detail::xorshift32(s.rng_state) % (span_ms + 1u)));
                s.tier4_next_saccade_ms = in.now_ms + hold_ms;
            }
        }
#endif
        if (do_update) {
            s.tier4_saccade_valid = true;
            s.tier4_hold_pitch = lp;
            s.tier4_hold_yaw = ly;
            s.tier4_last_update_ms = in.now_ms;
#ifdef BODY_MUTANT_TIER4_BELIEF_OSCILLATES
            const int32_t hold_ms = 250;
#elif defined(BODY_MUTANT_CORNER_FREEZE_WALKING)
            const int32_t hold_ms = 1400;
#else
            const bool calm_hold = using_belief_preaim || !moving_any;
            const uint32_t base_ms = calm_hold ? 1100u : 180u;
            const uint32_t span_ms = calm_hold ? 1200u : 140u;
            const int32_t hold_ms = static_cast<int32_t>(
                base_ms + (planner_detail::xorshift32(s.rng_state) % (span_ms + 1u)));
#endif
            s.tier4_next_saccade_ms = in.now_ms + hold_ms;
            if (bump_seq) {
                ++s.plan_seq;
            }
        }
        plan.view_tier = VIEW_NONCOMBAT_LOOK;
        plan.plan_seq = s.plan_seq;
        plan.target_pitch = s.tier4_hold_pitch;
        plan.target_yaw = s.tier4_hold_yaw;
        plan.flick_dur_s = mantle_look
            ? fastmove::clampf(static_cast<float>(prof.look_turn_ms) * 0.001f, 0.12f, 0.22f)
            : (steep_pitch_recover
                   ? fastmove::clampf(static_cast<float>(prof.look_turn_ms) * 0.001f, 0.22f, 0.32f)
                   : (in.gaze_smooth_sweep
                          ? fastmove::clampf(static_cast<float>(prof.look_turn_ms) * 0.0014f, 0.35f, 0.55f)
                          : (moving_any
                                 ? fastmove::clampf(static_cast<float>(prof.look_turn_ms) * 0.001f, 0.18f, 0.36f)
                                 : fastmove::clampf(static_cast<float>(prof.look_turn_ms) * 0.001f, 0.26f, 0.48f))));
        plan.overshoot_frac = 0.0f;
        plan.arc_kappa = 0.0f;
        plan.spring_params.aim_time = plan.flick_dur_s;
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
        if (stunned) {
            if (plan.spring_params.wmax <= 0.0f || plan.spring_params.wmax > 65.0f) {
                plan.spring_params.wmax = 65.0f;
            }
            if (plan.flick_dur_s < 0.75f) {
                plan.flick_dur_s = 0.75f;
            }
        }
#endif
        s.last_view_tier = VIEW_NONCOMBAT_LOOK;
#ifdef BODY_MUTANT_VIEW_HOLD_IGNORED
    } else if (in.hold_view && in.now_ms < -1) {
#elif defined(BODY_MUTANT_VIEW_HOLD_OVER_THE_MOVER)
    } else if (in.now_ms > -1) {
#else
    } else if (in.hold_view) {
#endif
        //  No look point. VIEW_YIELD_REMOTE writes no angles, so the bot would look in its stored
        // direction instead, probably the one from its spawn. It keeps its view: it goes on to where the last
        // plan looked, if that plan is recent and the body wrote its view. Otherwise it stays at its real view,
        // and the snap also resets the executor's own idea of the view, which can be old then.
        // As without the hold, it presses no buttons, and the next look is new.
        const AimCurvePlan prev = out_slot.aim_plan;
        const bool go_on = in.now_ms >= last_plan_ms && in.now_ms - last_plan_ms <= 100 &&
                           prev.view_tier == s.last_view_tier &&
                           (prev.view_tier == VIEW_COMBAT_AIM || prev.view_tier == VIEW_NONCOMBAT_LOOK ||
                            prev.view_tier == VIEW_HANDS_HARD_OVERRIDE);
        plan.view_tier = VIEW_NONCOMBAT_LOOK;
        plan.plan_seq = s.plan_seq;
#ifdef BODY_MUTANT_VIEW_HOLD_DRIFTS
        plan.target_pitch = detail::clamp_pitch(in.viewangles.x);
        plan.target_yaw = fastmove::angle_clamp_180(in.viewangles.y);
#else
        plan.target_pitch = detail::clamp_pitch(go_on ? prev.target_pitch : in.viewangles.x);
        plan.target_yaw = fastmove::angle_clamp_180(go_on ? prev.target_yaw : in.viewangles.y);
#endif
        plan.flick_dur_s = fastmove::clampf(static_cast<float>(prof.look_turn_ms) * 0.001f, 0.26f, 0.48f);
        plan.overshoot_frac = 0.0f;
        plan.arc_kappa = 0.0f;
        plan.spring_params.aim_time = plan.flick_dur_s;
#ifndef BODY_MUTANT_UNCAPPED_FLICK_SNAP
        if (stunned && (plan.spring_params.wmax <= 0.0f || plan.spring_params.wmax > 65.0f)) {
            plan.spring_params.wmax = 65.0f;  // as for a look
        }
#endif
#ifndef BODY_MUTANT_VIEW_HOLD_PRESSES_AIM
        bcmd.pre_ads_active = 0u;
#endif
#ifndef BODY_MUTANT_VIEW_HOLD_DELAYS_THE_NEXT_LOOK
        s.tier4_saccade_valid = false;
#endif
#ifndef BODY_MUTANT_VIEW_HOLD_WITHOUT_RESEED
        if (!go_on) {
            plan.hard_snap = 1u;
            plan.plan_flags |= kAimPlanFlagHardSnap1Tick;
            plan.hard_lock_pitch = plan.target_pitch;
            plan.hard_lock_yaw = plan.target_yaw;
            ++stats_.view_reseeds;
        }
#endif
        s.last_view_tier = VIEW_NONCOMBAT_LOOK;
        ++stats_.view_holds;
    } else {
        s.tier4_saccade_valid = false;
        plan.view_tier = VIEW_YIELD_REMOTE;
        s.last_view_tier = VIEW_YIELD_REMOTE;
    }

    if (in.now_ms >= in.took_damage_ms && (in.now_ms - in.took_damage_ms) <= 500) {
        plan.plan_flags |= kAimPlanFlagCloseCombatDmg;
    }
#ifndef BODY_MUTANT_SPRINT_CANCEL_KEEPS_ADS
    if (in.suppress_ads_for_sprint_cancel) {
        bcmd.hold_mask &= ~(kCombatBtnAds | kCombatBtnHoldBreath | kCombatBtnAttack | kCombatBtnDualLeft);
        bcmd.pulse_mask &= ~(kCombatBtnAttack | kCombatBtnDualLeft);
        bcmd.pre_ads_active = 0u;
        state_out.ads_now = false;
        state_out.firing_now = false;
        state_out.pre_ads_want = false;
    }
#endif
    out_slot.aim_plan = plan;
    out_slot.btn_cmd = bcmd;
    return state_out;
}

#endif  // !BOTNAV_USE_SPLIT_TU || BOTNAV_TU_BODY_IMPL

// Infected Mode Body Seam:
// Pure C++20 helpers shared 1:1 between botnav_body_glue.inl and botnav_body_host.cpp (0 ABI/struct changes).
struct DryMeleeIn {
    bool    snap_ok = false;
    bool    is_reloading = false;
    bool    clip_known = false;
    bool    stock_known = false;
    int32_t clip_ammo = 1;
    int32_t stock_ammo = 1;
    bool    is_infect_gametype = false;
    int32_t team = 0;  // 1 = Axis (Infected), 2 = Allies (Survivor)
};

inline bool eval_dry_melee_charger(const DryMeleeIn& d) noexcept {
    if (d.is_reloading || !d.snap_ok) return false;
#ifdef BODY_MUTANT_DRY_MELEE_IGNORES_CLIP_KNOWN
    // Mutant: collapses clip_known && stock_known into old !ammo_known -> wrongly flags First Infected last mag as dry!
    const bool ammo_known = d.clip_known && d.stock_known;
    const bool dry_known = (d.clip_ammo <= 0 && d.stock_ammo <= 0);
    const bool dry_infect = d.is_infect_gametype && (d.team == 1) && !ammo_known;
    return dry_known || dry_infect;
#else
    const bool dry_known = d.clip_known && (d.clip_ammo <= 0) && (!d.stock_known || d.stock_ammo <= 0);
    const bool dry_infect_unknown =
        d.is_infect_gametype && (d.team == 1) && !d.clip_known && (!d.stock_known || d.stock_ammo <= 0);
    return dry_known || dry_infect_unknown;
#endif
}

// Keep Brain's `is_dry_infected` 1:1 with Body's `dry_melee_charger`.
inline float eval_brain_ammo_frac(bool snap_ok, bool dry_melee_charger, bool clip_known, int32_t clip_ammo,
                                  bool stock_known, int32_t stock_ammo, bool is_bolt_or_shotgun) noexcept {
    if (!snap_ok) return 1.0f;
#ifdef BODY_MUTANT_DRY_AMMO_FRAC_STANDIN
    (void)dry_melee_charger;
    (void)clip_known;
    (void)stock_known;
    (void)stock_ammo;
    if (clip_ammo <= 0) return 0.0f;
#else
    if (dry_melee_charger) return 0.0f;
    if (clip_known && clip_ammo <= 0) {
        return (stock_known && stock_ammo > 0) ? 0.05f : 0.0f;
    }
#endif
    if (is_bolt_or_shotgun) return (clip_ammo >= 2) ? 1.0f : 0.5f;
    if (clip_ammo <= 3) return 0.20f;
    if (clip_ammo < 8) return static_cast<float>(clip_ammo) * 0.125f;
    return 1.0f;
}

struct BodyChargeGateIn {
    bool dry_melee_charger = false;
    bool has_target = false;
    bool target_orient_only = false;
    bool is_riotshield = false;
    bool plant_defuse = false;
    bool is_shotgun = false;
    bool is_akimbo = false;
    bool policy_allow_ads = true;
    int  pace_pref = 1;
    bool jumper_hot_corner_sprint = false;
    bool lost_careful = false;
    bool push_clear_careful = false;
    bool hot_belief_pre_ads = false;
    bool near_miss_drop_sprint = false;
    bool foresight_on = false;
    bool foresight_drop_sprint = false;
    bool ear_v2_sprint_drop = false;
    bool evading_missile = false;
    bool stuck_hazard = false;
    bool fs_sandwich_isolate = false;
    bool fs_readiness_pause = false;
    bool post_kill_no_sprint = false;
};

struct BodyChargeGateOut {
    bool melee_rush = false;
    bool melee_charge = false;
    bool oor_allowed = true;
    bool weap_allows_ads = false;
    bool allow_quiet_approach = true;
    bool ear_v2_dropped_sprint = false;
    bool foresight_door_pause = false;
    int  pace_pref = 1;
};

inline BodyChargeGateOut eval_body_charge_gates(const BodyChargeGateIn& g) noexcept {
    BodyChargeGateOut out{};
    out.melee_rush = g.has_target && !g.target_orient_only &&
                     (g.dry_melee_charger || g.is_riotshield) && !g.plant_defuse;
    out.melee_charge = g.dry_melee_charger || out.melee_rush;
#ifdef BODY_MUTANT_DRY_CHARGER_OOR_OR_PREADS
    out.oor_allowed = true;
    out.weap_allows_ads = !g.is_shotgun && !g.is_akimbo && !g.is_riotshield && g.policy_allow_ads;
#else
    out.oor_allowed = !g.dry_melee_charger;
    out.weap_allows_ads = !g.dry_melee_charger && !g.is_shotgun && !g.is_akimbo && !g.is_riotshield &&
                          g.policy_allow_ads;
#endif
#ifdef BODY_MUTANT_DRY_CHARGER_DROPS_SPRINT
    const bool bypass_sprint = out.melee_rush;
#else
    const bool bypass_sprint = out.melee_charge;
#endif
    out.allow_quiet_approach = !bypass_sprint;
    int pace = g.pace_pref;
    if (g.lost_careful && !bypass_sprint && !g.jumper_hot_corner_sprint && pace == 1) pace = 2;
    if (g.push_clear_careful && !bypass_sprint && pace == 1) pace = 2;
    if (g.hot_belief_pre_ads && !bypass_sprint && !g.jumper_hot_corner_sprint && pace == 1) pace = 2;
    if (g.near_miss_drop_sprint && !bypass_sprint && pace == 1) pace = 2;
    if (g.foresight_on && g.foresight_drop_sprint && !bypass_sprint && pace == 1) pace = 2;
    if (g.ear_v2_sprint_drop && !bypass_sprint && !g.jumper_hot_corner_sprint && pace == 1) {
        pace = 2;
        out.ear_v2_dropped_sprint = true;
    }
#ifndef BODY_MUTANT_POSTKILL_ALLOWS_SPRINT
    if (g.post_kill_no_sprint && !bypass_sprint && !g.evading_missile && !g.stuck_hazard && pace == 1) {
        pace = 2;
    }
#endif
    out.pace_pref = pace;
    out.foresight_door_pause = g.foresight_on && !g.evading_missile && !g.stuck_hazard && !bypass_sprint &&
                               (g.fs_sandwich_isolate || g.fs_readiness_pause);
    return out;
}

// Re-enable forward blocked_behind_mate detection for moving/approaching Infected survivors
// while keeping arrived Infected survivor fortress holders exempt from vacating (and keeping fortress detour exemptions).
struct InfectMateBlockPolicy {
    bool allow_forward_scan_and_signal = false;
    bool allow_reverse_vacate_signal = false;
    bool mate_detour_exempt = false;
};

inline InfectMateBlockPolicy eval_infect_mate_block_policy(bool spawn_rush_exempt,
                                                           bool is_infect_survivor,
                                                           bool arrived) noexcept {
    InfectMateBlockPolicy out{};
    out.mate_detour_exempt = spawn_rush_exempt || is_infect_survivor;
    out.allow_reverse_vacate_signal = !spawn_rush_exempt && !is_infect_survivor;
#ifdef BODY_MUTANT_INFECT_SURV_NO_FORWARD_MATE_BLOCK
    out.allow_forward_scan_and_signal = !spawn_rush_exempt && !is_infect_survivor && !arrived;
#else
    out.allow_forward_scan_and_signal = !spawn_rush_exempt && !arrived;
#endif
    return out;
}

// End-of-pipe continuous rear-glance cap while marching in transit (>220 u from goal).
// Caps continuous >105 deg rear soft-look or stale lost-target aim at 1400 ms so no look
// producer can cause multi-second backwards walking into uncleared spaces.
struct RearGlanceIn {
    bool     moving_in_transit = false;
    bool     has_corridor_look = false;
    bool     kill_tail_active = false;
    bool     exempt = false;
    float    goal_dist_2d = 0.0f;
    Vec3f    origin{};
    Vec3f    corridor_look_pt{};
    uint32_t look_mode = kLookModeAuto;
    Vec3f    look_pt{};
    bool     has_target = false;
    bool     target_visible = false;
    bool     tier3_lost_look_active = false;
    Vec3f    target_pt{};
};

struct RearGlanceOut {
    bool demote_look = false;
    bool clear_pre_ads = false;
    bool expire_lost_hold = false;
};

inline RearGlanceOut step_rear_glance_cap(int32_t& glance_ms, const RearGlanceIn& r, int32_t dt_ms = 50) noexcept {
    RearGlanceOut out{};
    if (!r.has_corridor_look || !r.moving_in_transit || r.goal_dist_2d <= 220.0f ||
        r.kill_tail_active || r.exempt || (r.has_target && r.target_visible)) {
        glance_ms = 0;
        return out;
    }
    const float cdx = r.corridor_look_pt.x - r.origin.x;
    const float cdy = r.corridor_look_pt.y - r.origin.y;
    const float clen = std::sqrt(cdx * cdx + cdy * cdy);
    if (clen <= 1.0f) {
        glance_ms = 0;
        return out;
    }
    const float cx = cdx / clen;
    const float cy = cdy / clen;
#ifdef BODY_MUTANT_REAR_GLANCE_RAW_LOST
    const bool stale_lost = (r.has_target && !r.target_visible);
#else
    const bool stale_lost = (r.has_target && !r.target_visible && r.tier3_lost_look_active);
#endif
    bool rear_target = false;
    if (stale_lost) {
        const float tdx = r.target_pt.x - r.origin.x;
        const float tdy = r.target_pt.y - r.origin.y;
        const float tlen = std::sqrt(tdx * tdx + tdy * tdy);
        if (tlen > 1.0f && ((tdx * cx + tdy * cy) / tlen) < -0.2588f) {
            rear_target = true;
        }
    }
    bool rear_soft = false;
    if (r.look_mode == kLookModeOverrideSoft) {
        const float ldx = r.look_pt.x - r.origin.x;
        const float ldy = r.look_pt.y - r.origin.y;
        const float llen = std::sqrt(ldx * ldx + ldy * ldy);
        if (llen > 1.0f && ((ldx * cx + ldy * cy) / llen) < -0.2588f) {
            rear_soft = true;
        }
    }
    // Tier 3 lost-target look takes priority over Tier 4 soft look; only judge the active look source.
    const bool looking_rear = stale_lost ? rear_target : rear_soft;
    if (!looking_rear) {
        glance_ms = 0;
        return out;
    }
    glance_ms += (dt_ms > 0) ? dt_ms : 50;
    if (glance_ms > 1400) {
        if (rear_soft) out.demote_look = true;
        out.clear_pre_ads = true;
        if (rear_target) out.expire_lost_hold = true;
    }
    return out;
}

// Offensive grenade launchers:
// Detect projectile grenade launchers filed under MW3 weaponClass == 6 (grenade) — M320 & underbarrel GL/GP25/M203 —
// while strictly excluding thrown grenades & equipment (frag/semtex/flash/smoke/concussion/c4).
inline bool is_projectile_gl_weapon(int wclass, const char* name) noexcept {
    if (wclass != 6 || name == nullptr || name[0] == '\0') return false;
#ifdef BODY_MUTANT_PROJ_GL_MISSES_M320
    (void)name;
    return false;
#else
    if (std::strstr(name, "frag") != nullptr || std::strstr(name, "semtex") != nullptr ||
        std::strstr(name, "flash") != nullptr || std::strstr(name, "smoke") != nullptr ||
        std::strstr(name, "concussion") != nullptr || std::strstr(name, "c4") != nullptr ||
        std::strstr(name, "claymore") != nullptr || std::strstr(name, "betty") != nullptr ||
        std::strstr(name, "trophy") != nullptr || std::strstr(name, "throwingknife") != nullptr) {
        return false;
    }
    return (std::strstr(name, "m320") != nullptr || std::strstr(name, "_gl") != nullptr ||
            std::strstr(name, "_gp25") != nullptr || std::strstr(name, "m203") != nullptr);
#endif
}

}  // namespace botbody
#endif  // BOTNAV_BODY_PLANNER_HPP_GUARD
