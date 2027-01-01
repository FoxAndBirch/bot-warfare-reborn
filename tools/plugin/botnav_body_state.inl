// botnav_body_glue.inl -- /4B + v3 Step 3/4 + Native Offhands
// Native Body Planner, BotBodyApiV5 & Corridor glue.
//
// Included inside botnav_plugin.cpp's anonymous namespace AFTER botnav_belief_glue.inl
// (botnav_body_planner.hpp, botnav_corridor.hpp, botnav_impromptu_jump.hpp, and
// botnav_offhand.hpp are included at global scope). Zero new engine builtins or adapter
// wrappers: dispatches 4 flat ops over existing botnav_op_v1 / botnav_op_v2:
//   "body_goal_v2"    (bot_ent, goal_active, goal_pos_vec3, goal_radius, urgency_01,
//                      stance_pref, pace_pref, look_mode, look_pt_vec3, fire_policy,
//                      special_flags [, goal_seq])                               -> 1 | 0
//   "body_profile_v2" (bot_ent, skill_band, aim_time, ads_aimspeed_multi,
//                      shoot_after_ms, fov_cos, reaction_ms, burst_flags
//                      [, arch_id_or_str [, semi_mult]])                         -> 1 | 0
//   "body_state_v1"   (bot_ent) -> [ok, goal_status, body_flags, firing_now,
//                                   ads_now, target_ent, aim_err_deg, link_kind]
//   "body_status_v1"  ()        -> diagnostic summary string
//
// Live dvars (refreshed once per 50 ms server frame):
//   bots_native_body      (0|1, default 0) -- Stage 4A 1-frame live kill-switch
//   bots_native_corridor  (0|1, default 0) -- Stage 4B corridor stepper (requires native_body==1 && fast_move==1 && fm_armed)
// bots_native_offhand (0|1, default 1) -- Native Offhands (also respects bots_play_nade)
//   bots_play_nade        (0|1, default 1) -- Menu toggle "Bots can nade" (read natively in C++)
//   bots_hear_look        (0|1, default 0) -- looks toward steps or a heartbeat it noticed itself; 0 only counts
//   bots_near_miss_look   (0|1, default 0) -- looks back along a shot that just missed it; 0 only counts
//   bots_peek_recent      (0|1, default 0) -- a corner jump-peek also counts an enemy seen in the last 3 s, as it was
//                                             meant to; 0 keeps the old test and only counts
//   bots_frame_cost       (0|1, default 0) -- print-only: all of the plugin's bot work, added up for each frame
//                                             (botnav_frame_cost.hpp), in the frame_cost row at the map's end
//   bots_mover_seed       (0|1, default 1) -- when the mover starts to turn a bot's view, it starts from the bot's real
//                                             view, not from an old one. 0 only counts (f536)
//   bots_arrival_crouch   (0|1, default 0) -- walks upright to a crouch goal and crouches once it is there;
//                                             0 only counts
//   bots_peek_throw_guard (0|1, default 0) -- keeps corner peeks and native throws apart; 0 only counts and prints
//
//   bots_flash_limit      (0|1, default 1) -- waits between bots' flashes and stuns; 0 only counts what it would
//                                             refuse
//   bots_nade_tempo       (0|1|2, default 1) -- Track 2D.3 live Frag/Semtex dodge, throwback & flush-cover
// bots_sky_shadow (0|1, default 1) -- Sky Shadow Map (.bsk1 v1) shaded route/cover hook
//   bots_hearing          (0|1|2, default 2) -- Master hearing toggle
// bots_hearing_v2 (0|1, default 1) -- Noise v2 native 5 Hz ear & doorway-smart looks
// bots_quiet_approach (0|1, default 1) -- Noise v2 sprint-drop & ADS-pie corner approaches
//   bots_aim_curve        (0|1, default 1) -- 0 = spring, 1 = Path (b) ABCurves-ProDMP
//   bots_combat_view_mode (0|1|2, default 0) -- 0x4283c0 hipfire spread-decay mode
//   bots_hip_step_stride  (1..17, default 4) -- stride when bots_combat_view_mode == 2
// (Permanent core plumbing always ON in: lost_sight, room_check, view_hold, fight_legs, trade_gap,
//    frozen_clock, mover_memory, drop_fix, block_known, go_around, walk_stall_avoid, viewkick_fix,
//    tact_lowcover, tact_covpath, tact_corners, tact_vantages, smoke_tactics=Full.)

#include "botnav_peek_throw.hpp"  // pure logic, offline-tested by peek_throw_selftest.py; botnav only, not bottickfix
#include "botnav_room_check.hpp"  // pure logic, offline-tested by room_check_selftest.py; botnav only
#include "botnav_arrival_crouch.hpp"  // pure logic, offline-tested by arrival_crouch_selftest.py; botnav only
#include "bot_hold_crouch.hpp"  // the 3 ms part is in bottickfix; offline-tested by hold_crouch_selftest.py
#include "botnav_trade_gap.hpp"  // pure logic, offline-tested by trade_gap_selftest.py; botnav only
#include "botnav_step0_costs.hpp"  // pure logic, offline-tested by step0_costs_selftest.py; print-only, no switch
#include "botnav_lane_stack.hpp"  // pure logic, offline-tested by lane_stack_selftest.py; print-only, no switch
#include "botnav_lost_sight.hpp"  // pure logic, offline-tested by lost_sight_selftest.py; botnav only
#include "botnav_flash_limit.hpp"  // pure logic, offline-tested by flash_limit_selftest.py; botnav only, not bottickfix
#include "botnav_attention.hpp"    // unified P1..P7 non-combat attention & Ready focus table
#include "botnav_echelon.hpp"      // Diagonal Off-Shoulder Echelon Stride (B1 only, 0 raycasts)
#include "botnav_foresight.hpp"    // Stage A: 6-slot LocalThreatSlate + dual-distance route foresight
#include "botnav_gaze_arbiter.hpp" // WS3.2: Two-stage single Gaze Arbiter (shared MW3 + WaW)
#include "botnav_hold_scan.hpp"    // Human Gaze Rev 2 §2.4: Unified Hold Attention Beat state machine (shared MW3 + WaW)
#include "botnav_open_field_duck.hpp"  // open-field far-bullet crouch-tuck, lateral weave & dual-ray prone
#include "botnav_under_fire.hpp"       // situational under-fire reactions, cover-escape & retreat engine
#include "botnav_reload_cover.hpp"     // local mid-fight reload-cover reflex (reload-time & SoH aware)
#include "botnav_tactical_utility.hpp"  // Shared FlashLockoutState (12 s zone / 4 s team lockouts)

// Cross-TU declarations defined by botnav_brain_glue.inl.
bool trace_brain_is_forward_obj_perch(int bot_ent);
bool trace_brain_hold_reload_corner(int bot_ent) noexcept;
bool trace_brain_low_clip_reload_on() noexcept;
botstyle::LobbyStyleMod trace_brain_style_mod_for_team(int team);
std::uint32_t trace_brain_lobby_profile_gen();

namespace bodyg {

static_assert(sizeof(botbody::OffhandCmdAbi) == sizeof(botoffhand::OffhandCmd), "OffhandCmd ABI size mismatch");
static_assert(sizeof(botbody::OffhandExecStateAbi) == sizeof(botoffhand::OffhandExecState), "OffhandExecState ABI size mismatch");
static_assert(offsetof(botbody::OffhandCmdAbi, aim_yaw) == offsetof(botoffhand::OffhandCmd, aim_yaw), "OffhandCmd ABI layout drift");
static_assert(offsetof(botbody::OffhandExecStateAbi, throws_released) == offsetof(botoffhand::OffhandExecState, throws_released), "OffhandExecState ABI layout drift");

constexpr std::uintptr_t kGEntitiesBase    = 0x01A66E28u;
constexpr std::uintptr_t kGEntityStride    = 0x274u;
constexpr int            kMaxWorldEnts     = 2048;
constexpr std::uint32_t  kEntEType         = 0x004u;  // DB3 0x512fa0/0x533bd0: s.eType (4 == ET_MISSILE)
constexpr std::uint32_t  kEntTrType        = 0x00Cu;  // DB3 0x5132e0: s.lerp.pos.trType (0 == TR_STATIONARY)
constexpr std::uint32_t  kEntTrDelta       = 0x024u;  // DB3 0x5132e0: float[3] s.lerp.pos.trDelta (velocity)
constexpr std::uint32_t  kEntWeapon        = 0x0C8u;  // DB3 0x5135e0/0x533bd0: uint32_t s.weapon
constexpr std::uint32_t  kEntInuse         = 0x103u;
constexpr std::uint32_t  kEntOrigin        = 0x138u;  // DB3 0x5132e0: float[3] r.currentOrigin
constexpr std::uint32_t  kEntParent        = 0x150u;  // DB3 0x533b00/0x512fa0: uint16_t parent (1-based EntHandle)
constexpr std::uint32_t  kEntClient        = 0x158u;
constexpr std::uint32_t  kEntNextThink     = 0x198u;  // DB3 0x5134e0/0x533bd0: int32_t nextthink (detonation ms)
constexpr std::uint32_t  kEntHealth        = 0x19Cu;  // matches botnav_eyes_glue.inl:129 (gentity_s::health)
constexpr std::uint32_t  kEntMissileTeam   = 0x1C4u;  // DB3 0x512fa0: int32_t owner team copied at missile spawn
constexpr std::int32_t   kETMissile        = 4;

// DB3-verified playerState_s / gclient_s offsets (native-grenades §1):
constexpr std::uint32_t  kPsPmType         = 0x004u;
constexpr std::uint32_t  kPsPmTime         = 0x008u;  // int32_t pm_time ms (0x416650 / 0x4202d0)
constexpr std::uint32_t  kPsPmFlags        = 0x00Cu;
constexpr std::uint32_t  kPsOtherFlags     = 0x014u;
constexpr std::uint32_t  kPsOrigin         = 0x01Cu;
constexpr std::uint32_t  kPsVelocity       = 0x028u;
constexpr std::uint32_t  kPsGrenadeTimeL   = 0x034u;  // int32_t grenadeTimeLeft ms (State 18 cook)
constexpr std::uint32_t  kPsThrowbackTime  = 0x03Cu;  // int32_t throwBackGrenadeTimeLeft ms
constexpr std::uint32_t  kPsGroundEntity   = 0x06Cu;  // 0x7ff == airborne
constexpr std::uint32_t  kPsJumpTime       = 0x07Cu;  // int32_t jumpTime ms (DB3 pm_check_jump 0x4168d0)
constexpr std::uint32_t  kPsEFlags         = 0x0F8u;
constexpr std::uint32_t  kPsViewAngles     = 0x158u;
constexpr std::uint32_t  kPsViewHeightTgt  = 0x164u;  // int32_t viewHeightTarget (DB3 pm_move_state 0x41d1e0)
constexpr std::uint32_t  kPsViewHeight     = 0x168u;
constexpr std::uint32_t  kPsCursorHintEnt  = 0x1E8u;  // uint32_t cursorHintEntIndex (0x7ff == none)
constexpr std::uint32_t  kPsWeaponTimeR    = 0x240u;
constexpr std::uint32_t  kPsWeaponDelayR   = 0x244u;  // int32_t weaponDelay right (EV_FIRE_OFFHAND at 0 in State 19)
constexpr std::uint32_t  kPsWeaponStateR   = 0x24Cu;
constexpr std::uint32_t  kPsWeaponTimeL    = 0x25Cu;  // hand stride 0x1C
constexpr std::uint32_t  kPsWeaponStateL   = 0x268u;
constexpr std::uint32_t  kPsWeapsEquipped  = 0x274u;  // uint32_t[15] equipped weapon IDs (DB3 0x438500)
constexpr int            kPsWeapSlots      = 15;
constexpr std::uint32_t  kPsOffhandIndex   = 0x364u;  // active offhand weapon id during States 16..21
constexpr std::uint32_t  kPsOffhandPrimary = 0x368u;  // int32_t primary offhandClass enum (DB3 0x42dc10/0x438500)
constexpr std::uint32_t  kPsOffhandSecond  = 0x36Cu;  // int32_t secondary offhandClass enum (DB3 0x42dc10/0x438500)
constexpr std::uint32_t  kPsWeapon         = 0x370u;
constexpr std::uint32_t  kPsWeaponFlags    = 0x374u;  // b0 reload req, b8 akimbo, b15 altMode
constexpr std::uint32_t  kPsAdsFrac        = 0x378u;  // 1.0f == full ADS (0x4283c0)
constexpr std::uint32_t  kPsAimSpreadScale = 0x37Cu;  // 0..255 hipfire spread probe
constexpr std::uint32_t  kPsDualFlag       = 0x390u;  // 0x42a500 fire mask selector
constexpr std::uint32_t  kPsAmmoStockBase  = 0x394u;  // 15 x {uint32 weap, int32 count} (DB3 0x42e9d0/0x42e440)
constexpr int            kPsAmmoStockSlots = 15;
constexpr std::uint32_t  kPsAmmoClipBase   = 0x40Cu;  // 15 x {uint32 weap, int32 right, int32 left}
constexpr int            kPsAmmoClipSlots  = 15;
constexpr std::uint32_t  kPsPerks0         = 0x4ECu;  // uint32_t perks0 (0x80000 = Quickdraw Pro)
constexpr std::uint32_t  kClViewKickScale  = 0x584u;  // float viewKickScale (0.5f w/ Focus, 1.0f normal; DB3 0x4f70b0)
constexpr std::uint32_t  kClRecoilScale    = 0x3300u; // int32_t (active when ps+0x374 & 0x400; DB3 0x438680)
constexpr std::uint32_t  kClSessionState   = 0x330Cu; // 0 == PLAYING
constexpr std::uint32_t  kClConnected      = 0x3338u; // 2 == CONNECTED
constexpr std::uint32_t  kClCmd            = 0x333Cu; // usercmd_s (44 B; +0x04 buttons, +0x1C fwd, +0x1D right)
constexpr std::uint32_t  kClOldCmdButtons  = 0x336Cu; // uint32_t oldcmd.buttons (kOldCmd 0x3368 + 4; 0x400 == jump)
constexpr std::uint32_t  kClTeam           = 0x33D0u;
constexpr std::uint32_t  kClDamageTime     = 0x36BCu; // int32_t damageTime (DB3 0x4f70b0)
constexpr std::uint32_t  kClDamageRoll     = 0x36C0u; // float Focus-scaled damageRoll
constexpr std::uint32_t  kClDamagePitch    = 0x36C4u; // float Focus-scaled damagePitch
constexpr std::uint32_t  kClGunKickAngles  = 0x3704u; // float[2] live server GunKick pitch/yaw (DB3 0x4f7fb0)

// DB3 0x42a500 / 0x4315e0 / 0x436ed0 / 0x42e560 / 0x42dc10 / 0x438500 weapon tables:
#ifndef BOTNAV_PLUGIN_API_INCLUDED
constexpr std::uintptr_t kWeapCompleteDefs = 0x008DF9C0u;
#endif
constexpr std::uintptr_t kWeapDefs         = 0x008DFD88u;
constexpr std::uintptr_t kDvarPerkReloadMultPtr = 0x008DF800u;  // dvar_t* perk_weapReloadMultiplier (float at +0x0C)
constexpr std::uint32_t  kWcdClipSize      = 0x054u;  // int32_t iClipSize (0x438dbd)
constexpr std::uint32_t  kWcdAltWeaponIdx  = 0x078u;  // ((uint32_t*)wcd)[0x1e] alt weapon index for non-iw5_
constexpr std::uint32_t  kWdWeapClass      = 0x030u;  // 0x436ed0: 1=sniper, 4=spread, 7=rocketlauncher
constexpr std::uint32_t  kWdFireType       = 0x03Cu;  // 0x4315e0: 0=FullAuto, 1=Single, 2..4=Burst, 5=DoubleBarrel
constexpr std::uint32_t  kWdOffhandClass   = 0x040u;  // 0x438500: matched against ps+0x368 / ps+0x36c
constexpr std::uint32_t  kWdSharedStockKey = 0x218u;  // 0x42e440: shared reserve ammo key if nonzero
constexpr std::uint32_t  kWdSharedClipKey  = 0x220u;  // 0x42e560: shared clip ammo key if nonzero
constexpr std::uint32_t  kWdPinPullMs      = 0x264u;  // int32_t pin pull / hold time ms (0x42b0e0)
constexpr std::uint32_t  kWdReloadTimeMs   = 0x274u;  // int32_t reloadTime ms (0x4331dc)
constexpr std::uint32_t  kWdReloadEmptyMs  = 0x27Cu;  // int32_t reloadEmptyTime ms (0x433262)
constexpr std::uint32_t  kWdReloadStartMs  = 0x284u;  // int32_t reloadStartTime ms (0x4332dc)
constexpr std::uint32_t  kWdReloadEndMs    = 0x28Cu;  // int32_t reloadEndTime ms (0x43335c)
constexpr std::uint32_t  kWdFuseTimeMs     = 0x2E0u;  // int32_t fuseTime ms
constexpr std::uint32_t  kWdDualReloadMs   = 0x338u;  // int32_t dualReloadTime ms (0x4331c1)
constexpr std::uint32_t  kWdDualEmptyMs    = 0x340u;  // int32_t dualReloadEmptyTime ms (0x433241)
constexpr std::uint32_t  kWdDualStartMs    = 0x348u;  // int32_t dualReloadStartTime ms (0x4332c1)
constexpr std::uint32_t  kWdDualEndMs      = 0x350u;  // int32_t dualReloadEndTime ms (0x433341)
constexpr std::uint32_t  kWdProjSpeedI     = 0x4FCu;  // int32_t (NOT float!) projectileSpeed
constexpr std::uint32_t  kWdProjSpeedUpI   = 0x500u;  // int32_t (NOT float!) projectileSpeedUp
constexpr std::uint32_t  kWdProjSpeedFwdI  = 0x504u;  // int32_t (NOT float!) projectileSpeedForward
constexpr std::uint32_t  kWdAllowFastRel   = 0x76Fu;  // uint8_t bAllowFastReload (0x4320ab)
constexpr std::uint32_t  kWdCookOffHold    = 0x779u;  // uint8_t cookOffHold
constexpr std::uint32_t  kWdSegmentedRel   = 0x785u;  // uint8_t bSegmentedReload (0x431d7d)
constexpr std::uint32_t  kWdNoProne        = 0x786u;  // uint8_t bNoProne (0x430910 / 0x41f160)
constexpr std::uint32_t  kWdDetonateFlag   = 0x78Eu;  // uint8_t C4 detonate flag
constexpr std::uint32_t  kWdSkipState18    = 0x792u;  // uint8_t skip State 18 -> State 19 directly
constexpr std::uint32_t  kWdRequiresGround = 0x793u;  // uint8_t requires on-ground
constexpr std::uint32_t  kWdNonCookCancel  = 0x79Au;  // uint8_t non-cookable cancel on 0x200000

#ifndef BOTNAV_PLUGIN_API_INCLUDED
struct CachedEyes {
    bool has_tick = false;
    std::int32_t tick_ms = -1;
    botnav::eyes::TickResult res{};
};
#endif

struct WeapMetaCache {
    std::uint32_t wid = 0xFFFFFFFFu;
    bool is_alt = false;
    bool valid = false;
    bool is_full_auto = true;
    bool is_burst = false;
    bool is_bolt_action = false;
    bool is_sniper = false;
    bool is_shotgun = false;
    bool is_launcher = false;
    bool is_javelin = false;
    bool is_stinger = false;
    bool is_offensive_launcher = false;
    bool is_arcing_gl = false;
    bool is_xm25 = false;
    std::int32_t proj_speed_i = 0;
    std::int32_t proj_speed_up_i = 0;
    bool is_riotshield = false;
    bool is_jugg_weap = false;
    bool no_prone = false;
    bool is_c4death = false;
    bool is_mg = false;
    bool is_shell_reload = false;
    bool has_hybrid_optic = false;
    bool has_varzoom = false;
    int  weap_class = -1;  // the game's list: 0 rifle, 1 sniper, 2 mg, 3 smg, 4 spread, 5 pistol
    int  clip_size = 0;
    std::int32_t reload_ms = 2400;
    std::int32_t empty_reload_ms = 2600;
    std::int32_t reload_start_ms = 500;
    std::int32_t reload_end_ms = 400;
    std::int32_t dual_reload_ms = 2400;
    std::int32_t dual_empty_reload_ms = 2600;
    std::int32_t dual_reload_start_ms = 500;
    std::int32_t dual_reload_end_ms = 400;
    bool can_fast_reload = true;
    bool segmented_reload = false;
    float cal_hip = 1.0f;
    float cal_reach = 1.0f;
    float cal_range = 1.0f;
    float cal_refill = 1.0f;
    char  name[96] = {};
};

struct EngineSnap {
    bool valid = false;
    bool alive = false;
    bool in_last_stand = false;
    bool remote_or_linked = false;
    std::uintptr_t cl_ptr = 0u;
    int health = 0;
    int team = 0;
    std::int32_t ground_entity = static_cast<std::int32_t>(botbody::kEntityNumNone);
    std::int32_t jump_time_ms = -10000;
    std::int32_t view_height_target = 60;
    bool stance_standing = true;
    bool prev_jump_held = false;
    botbody::Vec3f origin{};
    botbody::Vec3f eye{};
    botbody::Vec3f velocity{};
    botbody::Vec3f viewangles{};
    std::uint32_t pm_flags = 0u;
    std::int32_t pm_time_ms = 0;
    float ads_frac = 0.0f;
    float aim_spread_scale = 0.0f;
    std::uint32_t weapon_id = 0u;
    std::uint32_t weapon_flags = 0u;
    int dual_flag = 0;
    int weapon_time_r = 0;
    int weapon_state_r = 0;
    int weapon_time_l = 0;
    int weapon_state_l = 0;
    int clip_ammo = 1;
    int clip_ammo_r = 1;
    int clip_ammo_l = 1;
    int stock_ammo = 1;
    bool clip_known = false;       // clip scan found a count
    bool stock_known = false;      // stock scan found a count
    bool ammo_known = false;       // both scans found a count. Without it, the two above are a stand-in 1
    std::uint32_t perks0 = 0u;
    float recoil_scale = 1.0f;
    float gun_kick_pitch = 0.0f;
    float gun_kick_yaw = 0.0f;
    float flinch_pitch = 0.0f;
    float flinch_roll = 0.0f;
    std::int32_t flinch_time_ms = 0;
    float flinch_view_kick_scale = 1.0f;
};

struct ActiveImpromptuTrack {
    bool active = false;
    botjump::JumpKind kind = botjump::JUMP_NONE;
    botbody::Vec3f land{};
    botbody::Vec3f corner_pt{};
    float corner_nx = 0.0f;
    float corner_ny = 0.0f;
    std::int32_t start_ms = 0;
    std::int32_t land_ms = -10000;
    std::uint64_t failsafes_before = 0u;
    bool landed_window_open = false;
    bool counted_fall_dmg = false;
};

struct ActiveOffhandTrack {
    bool active = false;
    std::int32_t start_ms = 0;
    std::int32_t fuse_ms = 2000;
    botoffhand::Vec3f det_pos{};
    float blast_radius_u = 256.0f;
    bool is_flash = false;
    // Print-only record of this throw. Only the rows, the counters and, with the
    // guard on, peek_block_counted read these.
    std::uint8_t kind = 0u;        // botoffhand::OffhandKind
    bool cook = false;             // cookOffHold: once held it cannot be put away, so "cancel" means a dump
    std::uint8_t bot_zone = 0xFFu;
    std::uint8_t tgt_zone = 0xFFu;
    std::uint32_t rel0 = 0u;       // offhand_exec.throws_released when it started
    std::uint32_t dump0 = 0u;      // offhand_exec.emergency_dumps when it started
    bool peek_block_counted = false;
    // Flash/stun limit. Token 0 = this throw is not limited.
    std::uint32_t limit_token = 0u;
    std::uint8_t limit_zone = botflash::kNoZone;
    std::uint8_t limit_src = 2u;       // where the zone came from: 0 burst point, 1 target point, 2 none
    botoffhand::Vec3f limit_pt{};      // that point (the burst point when neither has a zone)
    int limit_key = 0;
    bool saw_fire = false;         // a 50 ms step saw weapon state 19: the grenade leaves the hand whatever follows
    bool is_smoke = false;         // OFFHAND_SMOKE: harmless smoke cloud (exempt from g_pending_hazards when bots_smoke_no_hazard=1)
    bool is_throwback = false;     // Track 2D.3 live Frag throwback (no bot-feet pending hazard)
    bool hold_until_release = false;  // Indoor/doorway/close-lethal throw pauses walk-in until release
};

// What a throw's end row needs from a slot (a copy: never written back).
struct OhExecView {
    bool ok = false;
    std::uint32_t rel = 0u;
    std::uint32_t dump = 0u;
    std::uint32_t cancel = 0u;
};

HMODULE g_mod = nullptr;
botbody::BotBodyApiV5* g_api = nullptr;
botbody::BotBodySlot g_local_slots[botbody::kBotBodyMaxSlots] = {};
botrec::RecBody g_planner;    // botbody::BodyPlanner; its calls can be recorded
botrec::RecMover g_corridor;  // botcorridor::CorridorStepper, the same
botjump::ImpromptuJumpEvaluator g_jump;
botoffhand::OffhandSolver g_offhand;
ActiveImpromptuTrack g_jump_track[botbody::kBotBodyMaxSlots] = {};
ActiveOffhandTrack g_offhand_track[botbody::kBotBodyMaxSlots] = {};
botoffhand::PendingOffhandHazard g_pending_hazards[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_offhand_cmd_seq[botbody::kBotBodyMaxSlots] = {};
std::int32_t g_offhand_last_throw_ms[botbody::kBotBodyMaxSlots] = {};
std::int32_t g_offhand_last_lethal_ms[botbody::kBotBodyMaxSlots] = {};
std::int32_t g_offhand_last_tactical_ms[botbody::kBotBodyMaxSlots] = {};
std::int32_t g_offhand_last_self_harm_ms[botbody::kBotBodyMaxSlots] = {};
std::int32_t g_last_dealt_dmg_ms[botbody::kBotBodyMaxSlots] = {};
int          g_last_dealt_dmg_victim[botbody::kBotBodyMaxSlots] = {};

// (Native Grenades, gated by bots_nade_tempo): per-frame ET_MISSILE cache + telemetry.
struct CachedLiveMissile {
    botoffhand::LiveMissileInfo info{};
    int team = 0;
};
std::uint32_t g_nade_tempo = 0u;  // bots_nade_tempo: 0=off, 1=moderate, 2=chaotic MW3
std::uint32_t g_mine_tempo = 2u;  // bots_mine_tempo: 0=off, 1=low, 2=normal, 3=heavy
std::uint32_t g_launcher_tempo = 2u;  // bots_launcher_tempo: 0=off, 1=low, 2=normal, 3=heavy
std::int32_t  g_live_missiles_ms = -1;
std::uint32_t g_live_missile_count = 0u;
std::array<CachedLiveMissile, botoffhand::kMaxLiveMissiles> g_live_missiles{};
int           g_last_evade_threat[botbody::kBotBodyMaxSlots] = {};
std::uint64_t g_t2d_dodge_events = 0u;
std::uint64_t g_t2d_throwbacks = 0u;
std::uint64_t g_t2d_flushes = 0u;
std::int32_t g_jump_fail_backoff_ms[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_last_goal_seq[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_last_mover_goal_seq[botbody::kBotBodyMaxSlots] = {};  // cin.goal_seq from the mover's last step (mover memory, b)
std::uint32_t g_brain_goal_seq[botbody::kBotBodyMaxSlots] = {};       // the goal number that the brain gave last (mover memory, b)
float g_last_eff_fire_range_sq[botbody::kBotBodyMaxSlots] = {};       // Living Bots D1.4: held weapon effective range^2 for Eyes tie-break
std::array<botbrain::TbagState, botbody::kBotBodyMaxSlots> g_tbag{};  // Living Bots: point-blank / S&D final-kill teabag micro-state
std::uint32_t g_glass_pulse_gen[botbody::kBotBodyMaxSlots] = {};
CachedEyes g_eyes_cache[botbody::kBotBodyMaxSlots] = {};
std::uint8_t g_foliage_floor_held[botbody::kBotBodyMaxSlots] = {};
std::int32_t g_foliage_floor_lower_since_ms[botbody::kBotBodyMaxSlots] = {};
botbody::BodyStateOut g_last_state[botbody::kBotBodyMaxSlots] = {};
WeapMetaCache g_weap_cache[botbody::kBotBodyMaxSlots] = {};
botbody::BotProfile g_profiles[botbody::kBotBodyMaxSlots] = {};
bool g_arch_synced[botbody::kBotBodyMaxSlots] = {};
bool g_profile_v2_received[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_weap_seq[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_last_wid[botbody::kBotBodyMaxSlots] = {};
bool g_last_is_alt[botbody::kBotBodyMaxSlots] = {};
bool g_last_reloading[botbody::kBotBodyMaxSlots] = {};
int g_spawn_seq[botbody::kBotBodyMaxSlots] = {};

// Polish A + Step 3 + Native Offhands: match-cumulative executor telemetry preserved across slot_gen resets.
std::uint64_t g_accum_db_holds = 0u;
std::uint64_t g_accum_tier_tot[botbody::VIEW_TIER_COUNT] = {};
std::uint64_t g_accum_pulses_exec = 0u;
std::uint64_t g_accum_melee_exec = 0u;
std::uint64_t g_accum_vk_shots = 0u;
std::uint64_t g_accum_oh_throws = 0u;
std::uint64_t g_accum_oh_dumps = 0u;
std::uint64_t g_accum_oh_s21 = 0u;
std::uint32_t g_accum_slot_gen[botbody::kBotBodyMaxSlots] = {};

int g_cfg_frame_ms = -1;
bool g_native_body_on = false;
bool g_native_corridor_on = false;
bool g_fast_move_on = false;
bool g_nav_crouch_cost_on = true;
bool g_nav_late_crouch_on = true;
bool g_mantle_fix_on = true;
bool g_reload_cover_on = false;
bool g_reload_cover_v2_on = false;
bool g_low_ammo_discipline_on = false;
bool g_under_fire_on = false;
std::array<botuf::UnderFireState, botbody::kBotBodyMaxSlots> g_under_fire{};
botuf::Counters g_under_fire_c{};
std::array<bool, botbody::kBotBodyMaxSlots> g_under_fire_retreating{};
std::array<bool, botbody::kBotBodyMaxSlots> g_vantage_dmg_from_flank{};
std::array<botrc::ReloadCoverState, botbody::kBotBodyMaxSlots> g_reload_cover{};
std::array<bool, botbody::kBotBodyMaxSlots> g_last_rc_want_reload_pulse{};
std::array<bool, botbody::kBotBodyMaxSlots> g_last_hot_room_predraw{};
std::array<bool, botbody::kBotBodyMaxSlots> g_prev_rc_panic_melee{};
std::uint64_t g_rc_tucks = 0u;
std::uint64_t g_rc_backs = 0u;
std::uint64_t g_rc_ducks = 0u;
std::uint64_t g_rc_soh_skips = 0u;
std::uint64_t g_rc_proactive_tucks = 0u;
std::uint64_t g_rc_jukes = 0u;
std::uint64_t g_rc_prones = 0u;
std::uint64_t g_rc_flushes = 0u;
std::uint64_t g_rc_sprint_cancels = 0u;
std::uint64_t g_rc_ammo_cancels = 0u;
std::uint64_t g_rc_panic_melee = 0u;
bool g_impromptu_jump_on = false;
// Corner jump-peeks, "an enemy seen in the last 3 s". The old test subtracts how LONG the enemy has
// been in view (trace_time) from the level time, as if it were a time stamp. So after the first seconds of a map, it
// is almost never true. bots_peek_recent uses how long ago he was last in view (no_trace_time, 0 while he is).
constexpr bool peek_seen_recently(std::int32_t unseen_ms) noexcept { return unseen_ms >= 0 && unseen_ms <= 3000; }
static_assert(peek_seen_recently(0) && peek_seen_recently(3000) && !peek_seen_recently(3001) && !peek_seen_recently(-1));
bool g_peek_recent_on = false;
struct PeekRecent {
    std::uint64_t corners = 0u;   // corners checked
    std::uint64_t old_yes = 0u;   // the old test said yes
    std::uint64_t new_yes = 0u;   // the fixed test said yes
    std::uint64_t differs = 0u;   // they differ, and without a believed threat (0.30) that decides about the peek
};
PeekRecent g_peek_recent{};  // print-only, counted with the switch off too
bool g_impromptu_traversal_on = false;
bool g_native_offhand_on = false;
bool g_native_c4_on = false;
bool g_missile_evasion_on = false;
bool g_friendly_fire_on = false;
bool g_is_hardcore = false;
std::uint32_t g_impromptu_trace_cap = botjump::kDefaultMaxTracesPerFrame;
std::uint32_t g_impromptu_extra_traces = 0u;
std::int32_t g_impromptu_hb_ms = -100000;
std::int32_t g_offhand_hb_ms = -100000;
std::uint64_t g_offhand_self_harm = 0u;
std::uint64_t g_offhand_traces = 0u;
long g_offhand_seh = 0;
long long g_offhand_us_total = 0;
long long g_offhand_us_worst = 0;

// Peek x throw: counters and rows always, the guard only when its dvar is on.
bool g_peek_throw_guard_on = false;
botpxt::Counters g_pxt{};
botpxt::PeekTrack g_peek_track[botbody::kBotBodyMaxSlots] = {};  // restarted by each armed peek
botpxt::HeldThrow<botbrain::BrainActionOut> g_held_throw[botbody::kBotBodyMaxSlots] = {};
constexpr std::uint32_t kOhKinds = 9u;                 // botoffhand::OffhandKind 0..8
std::uint64_t g_oh_start_kind[kOhKinds] = {};          // throws started
std::uint64_t g_oh_thrown_kind[kOhKinds] = {};         // ended with the grenade out of the hand
std::uint64_t g_oh_kept_kind[kOhKinds] = {};           // ended without a throw (cancelled, or never left the gun)
std::uint64_t g_oh_unknown_kind[kOhKinds] = {};        // ended by death, spawn, round, ... before either was seen

// Flash/stun limit.
bool g_flash_limit_on = true;
botflash::State g_flash_limit{};

// Lost sight: permanent core ON in.
static_assert(botlost::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "lost-sight table size");
botlost::Table g_lost;
botlost::Counters g_lost_c{};

// Push Corner Clearing v2.1 (bots_push_clear 0|1, default 0; 0-diff when OFF).
static_assert(botpush::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "push-clear table size");
bool g_push_clear_on = false;
botpush::Table g_push_clear;
botpush::Counters g_push_clear_c{};
bool g_push_clear_pre_ads[botbody::kBotBodyMaxSlots] = {};
bool g_push_clear_has_focus[botbody::kBotBodyMaxSlots] = {};
botbody::Vec3f g_push_clear_focus_pt[botbody::kBotBodyMaxSlots] = {};
std::uint8_t g_push_clear_ready_max[botbody::kBotBodyMaxSlots] = {};

// Difficulty v3.2 + Archetype Style v2.0 per-bot live profile & composed style (gated strictly on bots_skill_sheet == 1).
bool g_skill_sheet_on = false;
bool g_fight_stance_on = false;
bool g_human_gunplay_v2_on = true;
botskill::BotSkillProfile g_skill_v32[botbody::kBotBodyMaxSlots] = {};
bool g_has_v32_preset[botbody::kBotBodyMaxSlots] = {};
bool g_is_gremlin_overlay[botbody::kBotBodyMaxSlots] = {};
botstyle::BotCombatStyle g_style_v2[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_style_v2_wid[botbody::kBotBodyMaxSlots] = {};
bool g_style_v2_alt[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_style_v2_gen[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_style_v2_built_gen[botbody::kBotBodyMaxSlots] = {};
std::uint32_t g_style_v2_built_lobby_gen[botbody::kBotBodyMaxSlots] = {};
int g_style_v2_built_team[botbody::kBotBodyMaxSlots] = {};

// Per-missile first-seen timestamp ring (zero heap) for Difficulty v3.2 evasion_delay_ms curve3.
struct MissileFirstSeen {
    int ent_num = -1;
    std::int32_t first_ms = 0;
};
MissileFirstSeen g_missile_first_seen[botoffhand::kMaxLiveMissiles] = {};

inline std::int32_t missile_age_for_ent(int ent_num, std::int32_t now_ms) noexcept {
    if (ent_num < 0) return 10000;
    int free_i = -1;
    int oldest_i = 0;
    std::int32_t oldest_ms = 0x7FFFFFFF;
    for (int i = 0; i < static_cast<int>(botoffhand::kMaxLiveMissiles); ++i) {
        if (g_missile_first_seen[i].ent_num == ent_num) {
            const std::int32_t age = now_ms - g_missile_first_seen[i].first_ms;
            if (age < 0 || age > 12000) {
                g_missile_first_seen[i].first_ms = now_ms;
                return 0;
            }
            return age;
        }
        if (g_missile_first_seen[i].ent_num < 0 && free_i < 0) free_i = i;
        if (g_missile_first_seen[i].first_ms < oldest_ms) {
            oldest_ms = g_missile_first_seen[i].first_ms;
            oldest_i = i;
        }
    }
    const int slot = (free_i >= 0) ? free_i : oldest_i;
    g_missile_first_seen[slot].ent_num = ent_num;
    g_missile_first_seen[slot].first_ms = now_ms;
    return 0;
}

// Stable deterministic per-event draw in [0, 1) (never noisy per-50ms RNG).
inline float event_roll_01(std::uint32_t a, std::uint32_t b, std::uint32_t c) noexcept {
    std::uint32_t h = (a * 2654435761u) ^ (b * 2246822519u) ^ (c * 3266489917u);
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return static_cast<float>(h & 0xFFFFu) * (1.0f / 65536.0f);
}

// How often teammates take the same way into the same area. Print-only, and always
// counted, so matches with the route split off and on can be compared.
static_assert(botlane::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "lane-stack table size");
botlane::Table g_lane;
botlane::Counters g_lane_c{};

// Room checks: permanent core ON in. It only sets a look:
// never a pace, stance or goal.
botroom::Table g_rooms;
botroom::Counters g_rooms_c{};
static_assert(botroom::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "room-check table size");

// How often a living bot has no view from the body, and how often its view then jumps. Print-only.
// View hold is permanent core ON in.
struct ViewCounts {
    std::uint64_t steps = 0u;      // body steps of such bots
    std::uint64_t none = 0u;       // ... without a body view (VIEW_YIELD_REMOTE)
    std::uint64_t mover = 0u;      // ... of those, the mover turned the view
    std::uint64_t held = 0u;       // the view was held (bots_view_hold)
    std::uint64_t reseeds = 0u;    // ... from the bot's real view
    // From each kind of step (a body view, none, held) to the same bot's next one, 50 ms later: how many, and how often
    // the real view changed by more than 45 degrees.
    std::array<std::uint64_t, 3> pairs{};
    std::array<std::uint64_t, 3> big{};
};
struct ViewTrack {
    std::int32_t ms = -1;
    std::size_t kind = 0u;
    botbody::Vec3f view{};
};
ViewCounts g_view_c{};
ViewTrack g_view_track[botbody::kBotBodyMaxSlots] = {};

void note_view(int bot, const botbody::PlannerIn& in, std::uint32_t tier, bool held, bool reseed, bool mover) {
    ViewTrack& last = g_view_track[bot];
    if (!in.alive || in.goal_active == 2u || (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u) {
        last = ViewTrack{};
        return;
    }
    ViewCounts& c = g_view_c;
    if (last.ms >= 0 && in.now_ms - last.ms == 50) {
        const float turned = std::max(std::fabs(fastmove::angle_clamp_180(in.viewangles.x - last.view.x)),
                                      std::fabs(fastmove::angle_clamp_180(in.viewangles.y - last.view.y)));
        ++c.pairs[last.kind];
        if (turned > 45.0f) ++c.big[last.kind];
    }
    const bool none = tier == botbody::VIEW_YIELD_REMOTE;
    ++c.steps;
    if (none) ++c.none;
    if (none && mover) ++c.mover;
    if (held) ++c.held;
    if (reseed) ++c.reseeds;
    last = ViewTrack{in.now_ms, none ? 1u : held ? 2u : 0u, in.viewangles};
}

long g_seh_faults = 0;

// Where the mover's view starts. bottickfix turns the view in each piece without a
// body view while the mover is on. It starts from the mover's own view. That one isn't updated while the body has the
// view, and after the mover was off, it's the command's angles: probably the bot's stored view (the one from its spawn).
// So on the first such step, the view can jump. With the switch on, that step gives the mover the bot's real view
// (a new seed, without turning speed). bottickfix applies a new seed first, in the next piece in which the mover has
// the view. Off, this only counts, and it doesn't write to the mover.
bool g_mover_seed_on = false;
struct SeedCounts {
    std::uint64_t steps = 0u;     // mover steps: a living bot (not frozen or remote), no body view, the mover turns it
    std::uint64_t first = 0u;     // ... the first in a row, or with the mover's view not started: these get a seed
    std::uint64_t kept = 0u;      // ...... with an old view of its own
    std::uint64_t kept_far = 0u;  // ......... over 45 degrees from the bot's real view
    std::uint64_t fresh = 0u;     // ...... with none: it would start from the command's angles (not readable here)
    std::uint64_t seeds = 0u;     // sent (0 with the switch off)
    std::uint64_t next = 0u;      // first steps with a next step 50 ms later
    std::uint64_t next_big = 0u;  // ... where the real view turned by more than 45 degrees
    std::uint64_t faults = 0u;
};
struct SeedTrack {
    std::int32_t ms = -1;
    bool mover = false;
    bool first = false;
    botbody::Vec3f view{};
};
SeedCounts g_seed_c{};
SeedTrack g_seed_track[botbody::kBotBodyMaxSlots] = {};

float view_apart(const botbody::Vec3f& a, float pitch, float yaw) {
    return std::max(std::fabs(fastmove::angle_clamp_180(pitch - a.x)), std::fabs(fastmove::angle_clamp_180(yaw - a.y)));
}

// Once per body step, after the plan is in its slot. `tier`: the plan's final one, after throws and glass.
void step_mover_seed(int bot, const botbody::PlannerIn& in, std::uint32_t tier, bool mover_turns) {
    SeedTrack& last = g_seed_track[bot];
    if (!in.alive || in.goal_active == 2u || (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u) {
        last = SeedTrack{};
        return;
    }
    SeedCounts& c = g_seed_c;
    const bool follows = last.ms >= 0 && in.now_ms - last.ms == 50;
    if (follows && last.first) {
        ++c.next;
        if (view_apart(last.view, in.viewangles.x, in.viewangles.y) > 45.0f) ++c.next_big;
    }
    SeedTrack now{in.now_ms, mover_turns && tier == botbody::VIEW_YIELD_REMOTE, false, in.viewangles};
    if (now.mover) {
        ++c.steps;
        if (fastmove::FastMoveApiV2* fapi = fmglue::resolve()) {
            __try {
                fastmove::FastMoveSlot& slot = fapi->slots[bot];
                const bool fresh = slot.spring_initialized == 0u;
                if (!follows || !last.mover || fresh) {
                    now.first = true;
                    ++c.first;
                    if (fresh) {
                        ++c.fresh;
                    } else {
                        ++c.kept;
                        if (view_apart(in.viewangles, slot.live_spring.pitch, slot.live_spring.yaw) > 45.0f) ++c.kept_far;
                    }
                    if (g_mover_seed_on) {
                        slot.seed_spring = fastmove::SpringState{fastmove::angle_clamp_180(in.viewangles.x),
                                                                 fastmove::angle_clamp_180(in.viewangles.y), 0.0f, 0.0f};
                        ++slot.spring_seed_seq;
                        ++c.seeds;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                InterlockedIncrement(&g_seh_faults);
                ++c.faults;
            }
        }
    }
    last = now;
}

// Fight legs: permanent core ON in.
botrec::RecLegs g_legs;          // botlegs::Table
botlegs::Counters g_legs_c{};
std::uint64_t g_legs_seed = 0u;  // the brain's match seed that the table has
bool g_legs_seeded = false;
long long g_legs_us = 0;         // with the switch on only
long long g_legs_us_worst = 0;
struct LegsTrack {
    int target_ent = -1;         // the target of the last step, and its spawn number
    int target_seq = 0;
    bool link_next = false;      // the corridor's last answer
    // Fight-Stance Jump Shot & Drop Shot state (reset on map/round/spawn/death/disconnect)
    std::int32_t jumpshot_ms = -100000;
    std::int32_t dropshot_start_ms = -100000;
    std::int32_t dropshot_end_ms = -100000;
    std::int32_t dropshot_cap_ms = 0;
    float dropshot_yaw = 0.0f;
    bool dropshot_active = false;
    bool prev_weave_active = false;
    std::int32_t last_weave_end_ms = -100000;
    // gunfire-only far-hit (>1000 u) stamp & open-field crouch-tuck / weave / dual-ray prone
    botopen::FarBulletHitStamp far_bullet_hit{};
    botopen::OpenFieldState open_field{};
    // real gunfire bullet hit stamp for under-fire engine (blurred -vDir; never unadmitted att_pos)
    std::int32_t uf_bullet_hit_ms = -100000;
    std::int32_t uf_bullet_dmg = 0;
    botuf::Vec3f uf_hit_from_dir{};
};
LegsTrack g_legs_track[botbody::kBotBodyMaxSlots] = {};
std::uint64_t g_legs_jumpshots = 0u;
std::uint64_t g_legs_dropshots = 0u;
std::uint64_t g_legs_stance_combo = 0u;
static_assert(botlegs::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "fight-legs table size");

botlegs::Gun legs_gun(const WeapMetaCache* wm, bool akimbo) {
    if (akimbo) return botlegs::Gun::kAkimbo;
    switch (wm ? wm->weap_class : -1) {
        case 0: return botlegs::Gun::kRifle;
        case 1: return botlegs::Gun::kSniper;
        case 2: return botlegs::Gun::kLmg;
        case 3: return botlegs::Gun::kSmg;
        case 4: return botlegs::Gun::kShotgun;
        case 5: return botlegs::Gun::kPistol;
        default: return botlegs::Gun::kOther;
    }
}

// The floor at p, at most one step above or below it, and only where a standing bot fits.
botlegs::Floor legs_floor_at(const botlegs::V3& p) {
    botlegs::Floor out{};
    if (!polyg::pg_loaded) return out;
    const botnav::poly::Projection pr = polyg::pg_poly.project(botnav::poly::V3{p.x, p.y, p.z});
    if (!pr.ok || pr.area >= polyg::pg_poly.f.areas.size()) return out;
    const botnav::poly::Area& a = polyg::pg_poly.f.areas[pr.area];
    if ((a.flags & botnav::poly::kAreaNoStand) != 0u || a.stance > 1u) return out;
    out.ok = true;
    out.z = static_cast<float>(pr.z);
    out.area = pr.area;
    return out;
}

void log_legs_fight(const botlegs::FightRow& r) {
    out_fmt("fight_legs fight bot %d t %d end_t %d why %u advance_ms %d fight_on_ms %d spot_ms %d moved %.0f "
            "farthest %.0f steps %u arrived %u timed_out %u no_safe %u stalled %u stalled_ads %u stalled_hip %u "
            "stall_push_ms_sum %d stall_push_ms_max %d",
            r.bot, static_cast<int>(r.began_ms), static_cast<int>(r.ended_ms), static_cast<unsigned>(r.end),
            static_cast<int>(r.advance_ms), static_cast<int>(r.fight_on_ms), static_cast<int>(r.spot_ms),
            static_cast<double>(r.moved_u), static_cast<double>(r.farthest_u), r.steps, r.arrived, r.timed_out,
            r.no_safe, r.stalled, r.stalled_ads, r.stalled_hip, static_cast<int>(r.stall_push_ms_sum),
            static_cast<int>(r.stall_push_ms_max));
}

// Spacing on a shared route: permanent core ON in.
botrec::RecGap g_gap;  // botgap::Table
botgap::Counters g_gap_c{};
std::uint64_t g_gap_seed = 0u;  // the brain's match seed that the table has
bool g_gap_seeded = false;
long long g_gap_us = 0;
long long g_gap_us_worst = 0;
std::uint64_t g_gap_may_all = 0u;  // print-only: body steps on a route to a goal...
std::uint64_t g_gap_may_yes = 0u;  // ...and how many of them may_sprint was true in
static_assert(botgap::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "spacing-gap table size");

// How often a bot could compare routes. Print-only.
botcost::RouteOpps g_opps;
botcost::OppCounters g_opps_c{};
static_assert(botcost::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "route-opportunity table size");

// Crouch on arrival. What it would do is counted with the switch off too. The
// crouch button is held through BotBodySlot::hold_crouch_until_ms (bot_hold_crouch.hpp), which needs a
// bottickfix.dll that has it. g_arrive_crouched counts the held steps in which the bot really was crouched.
bool g_arrival_crouch_on = false;
bool g_ambush_prone_on = false;
std::uint8_t g_prone_use_level = 2u;      // bots_prone_use (0..3, default 2)
std::uint8_t g_jumpshot_use_level = 2u;   // bots_jumpshot_use (0..3, default 2)
std::uint8_t g_crouch_weave_level = 2u;   // bots_crouch_weave (0..3, default 2)
bool g_obj_tactics_on = false;

botstyle::CombatMoveTuning current_move_tuning() noexcept {
    return botstyle::make_combat_move_tuning(g_prone_use_level, g_jumpshot_use_level, g_crouch_weave_level);
}
std::array<botattn::ObjSectorSlot, botbody::kBotBodyMaxSlots> g_obj_sector{};
botarrive::Table g_arrive;
botarrive::Counters g_arrive_c{};
botarrive::AmbushCrouchTable g_ambush_crouch;
botarrive::AmbushProneTable g_ambush_prone;
std::array<bool, botbody::kBotBodyMaxSlots> g_has_last_dmg_yaw{};
std::array<float, botbody::kBotBodyMaxSlots> g_last_dmg_yaw_deg{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_last_dmg_yaw_ms{};
std::int32_t g_prone_ray_frame_ms = -1;
int g_prone_rays_used_frame = 0;
std::uint64_t g_arrive_crouched = 0u;
std::uint64_t g_ambush_prone_actual = 0u;
static_assert(botarrive::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "arrival-crouch table size");

// Stage A (bots_foresight, default 0 in C): 6-slot LocalThreatSlate + Dual-Distance Route Foresight.
bool g_foresight_on = false;
botforesight::Table g_foresight;
botforesight::Counters g_foresight_c{};
botutil::FlashLockoutState g_foresight_util_lockouts{};
std::array<botforesight::StepOut, botbody::kBotBodyMaxSlots> g_foresight_out{};
static_assert(botforesight::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "foresight table size");
static_assert(botbody::kAimPlanFlagCloseCombatDmg == botoffhand::kOffhandRecoveryDmgFlag,
              "Offhand recovery damage flag mismatch");

// WS3.2 (bots_gaze_arbiter, default 1): Two-Stage Single Gaze Arbiter (0 = legacy gaze fallback).
bool g_gaze_arbiter_on = true;
std::uint8_t g_pre_ads_move_mode = 2u;    // bots_pre_ads_move: 0=off, 1=corners, 2=normal (default), 3=high
botgaze::Table g_gaze;
botgaze::Counters g_gaze_c{};
bothold::Table g_hold_scan;
bothold::Counters g_hold_scan_c{};
std::array<bool, botbody::kBotBodyMaxSlots> g_prev_offhand_active{};
std::array<float, botbody::kBotBodyMaxSlots> g_prev_offhand_pitch{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_hold_still_since_ms{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_obj_single_lock_since_ms{};
std::array<int, botbody::kBotBodyMaxSlots> g_obj_last_sector_idx{};
struct VantageLaneCache {
    std::int32_t   ms = -100000;
    std::uint32_t  post_idx = 0xFFFFFFFFu;
    std::uint32_t  stance_key = 0u;
    botbody::Vec3f eye{};
    bool           valid = false;
    botbody::Vec3f look_pt{};
};
struct WallVetoCache {
    std::int32_t   ms = -100000;
    std::uint8_t   src = 0u;
    botbody::Vec3f eye{};
    botbody::Vec3f look_pt{};
    bool           wall_clear_80 = true;
};
std::array<VantageLaneCache, botbody::kBotBodyMaxSlots> g_vantage_lane_cache{};
std::array<WallVetoCache, botbody::kBotBodyMaxSlots> g_wall_veto_cache{};
std::array<bool, botbody::kBotBodyMaxSlots> g_last_pc_direct_spot{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_rc_threat_since_ms{};
static_assert(botgaze::kMaxSlots == botbody::kBotBodyMaxSlots, "gaze arbiter slot count");
static_assert(bothold::kMaxBots == botbody::kBotBodyMaxSlots, "hold scan slot count");

botforesight::SkillConfig foresight_skill_for_bot(int bot_ent) {
    if (g_skill_sheet_on && bot_ent >= 0 && bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) {
        const auto bi = static_cast<std::size_t>(bot_ent);
        if (g_has_v32_preset[bi]) {
            const auto& sk = g_skill_v32[bi];
            return botforesight::skill_config_for(sk.game_sense, sk.preset == botskill::PresetId::kUnc);
        }
        if (g_profiles[bi].has_skill_v32) {
            const auto& sk = g_profiles[bi].skill_v32;
            return botforesight::skill_config_for(sk.game_sense, sk.preset == botskill::PresetId::kUnc);
        }
    }
    return botforesight::skill_config_for(50.0f, false);
}

// Zero-raycast walk along polyg::pg_slot[bot_ent].route.targets for 140 u (near) and 300 u (far) horizons.
botforesight::RouteHorizons sample_bot_route_horizons(int bot_ent, const botbody::Vec3f& origin, std::uint8_t my_zone) {
    botforesight::RouteHorizons out{};
    if (!polyg::pg_loaded || bot_ent < 0 || bot_ent >= polyg::kSlots) return out;
    const polyg::Slot& ps = polyg::pg_slot[bot_ent];
    if (ps.level != polyg::pg_level || !ps.route.found || ps.route.cursor >= ps.route.targets.size()) return out;
    std::array<botforesight::V3, 12> wps{};
    std::size_t wp_n = 0u;
    for (std::size_t idx = ps.route.cursor; idx < ps.route.targets.size() && wp_n < wps.size(); ++idx) {
        const botnav::poly::Target& t = ps.route.targets[idx];
        if (t.stretch >= ps.route.steer.size()) break;
        const botnav::poly::Stretch& st = ps.route.steer[t.stretch];
        if (t.link) {
            wps[wp_n++] = botforesight::V3{
                static_cast<float>(st.take.x), static_cast<float>(st.take.y), static_cast<float>(st.take.z)};
            break;  // Don't project across jump/mantle/ladder links
        }
        if (t.point < st.pts.size()) {
            const botnav::poly::V3& p = st.pts[t.point];
            wps[wp_n++] = botforesight::V3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
        }
    }
    if (wp_n == 0u) return out;
    return botforesight::sample_route_horizons(
        botforesight::V3{origin.x, origin.y, origin.z}, my_zone, wps.data(), wp_n,
        [](const botforesight::V3& p) -> std::uint8_t { return beliefg::zone_of_pos(p.x, p.y, p.z); });
}

static_assert(botroom::kNoZone == botnav::belief::kNoZone && botroom::kUnreachable == botnav::btz::kWalkUnreachable &&
              botroom::kWalkLink == botnav::btz::kLinkWalk && botroom::kDoorFlag == botnav::btz::kExitFlagChoke &&
              botroom::kArtificialFlag == botnav::btz::kExitFlagVoronoiCut, "room-check graph constants");
static_assert(botbrain::ARCH_SWEAT == 6 && botbrain::ARCH_TEAMPLAYER == 8 && botbrain::ARCH_RIFLEMAN == 13 &&
              botbrain::ARCH_LURKER == 14 && botbrain::ARCH_POINTMAN == 15 && botbrain::ARCH_MARKSMAN == 17,
              "room-check archetypes");

// The last walk corner route_next gave this bot, and which goal it was for. A link step clears it, because a link's
// take-off or landing is not a corner.
struct NextCorner {
    bool valid = false;
    std::uint32_t level = 0u;
    std::uint32_t goal_seq = 0u;
    botbody::Vec3f point{};
    bool has_beyond = false;
    botbody::Vec3f beyond{};
};
NextCorner g_next_corner[botbody::kBotBodyMaxSlots] = {};
static_assert(botflash::kSlots == static_cast<int>(botbody::kBotBodyMaxSlots), "one reservation per bot slot");
static_assert(botflash::kNoZone == botnav::belief::kNoZone, "the same 'no zone' value");
static_assert(botflash::kKindStun == static_cast<std::uint8_t>(botoffhand::OFFHAND_CONCUSSION) &&
              botflash::kKindFlash == static_cast<std::uint8_t>(botoffhand::OFFHAND_FLASH), "limited kinds");

void note_throw_end(int ent, int now_ms, const ActiveOffhandTrack& tr, const OhExecView& ev, const char* why);
void note_throw_cut(int ent, int now_ms, const char* why);
std::uint64_t g_impromptu_fail = 0u;
std::uint64_t g_impromptu_fall_dmg = 0u;
std::uint64_t g_impromptu_fall_death = 0u;
std::uint64_t g_impromptu_hurt_dmg = 0u;
std::uint64_t g_impromptu_hurt_death = 0u;
std::uint64_t g_impromptu_passive_peeks = 0u;
std::uint64_t g_impromptu_peek_short_land = 0u;
bool g_teambased = true;

// Elevated Window & Ledge Vantages (.btc1 v2) & Tactical Positioning v2: permanent core ON in.
std::array<bottact::VantageHoldState, botbody::kBotBodyMaxSlots> g_vantage_hold{};
std::array<bottact::VantageHoldOut, botbody::kBotBodyMaxSlots> g_vantage_out{};
// unified P0..P7 attention focus, damage flinch-turn, ally-hit/loud-shot glance & OOR latch.
std::array<botattn::FocusOut, botbody::kBotBodyMaxSlots> g_attn_focus{};
// Unextended underlying tactical watch coord preserved across frames (unaffected by <120u->240u sanitization or HoldScan glances).
std::array<bool, botbody::kBotBodyMaxSlots> g_attn_underlying_watch_valid{};
std::array<botbody::Vec3f, botbody::kBotBodyMaxSlots> g_attn_underlying_watch_pt{};

inline bool gaze_preout_has_underlying_hold_pt(const botgaze::PreOut& pre) noexcept {
    return pre.has_underlying_hold_pt || pre.p1_is_hold_glance;
}

inline bool resolve_unext_gaze_watch_pt(const botgaze::PreIn& pin,
                                        const botgaze::PreOut& pout,
                                        botbody::Vec3f& out_pt) noexcept {
    if (gaze_preout_has_underlying_hold_pt(pout) && botgaze::finite3(pout.underlying_hold_pt)) {
        out_pt = botbody::Vec3f{pout.underlying_hold_pt.x, pout.underlying_hold_pt.y, pout.underlying_hold_pt.z};
        return true;
    }
    const botgaze::Proposal* raw_p = nullptr;
    switch (pout.source) {
        case botgaze::GazeSource::kP3TacticalHold:    raw_p = &pin.p3_tactical_hold; break;
        case botgaze::GazeSource::kP5bObjSector:      raw_p = &pin.p5b_obj_sector; break;
        case botgaze::GazeSource::kP5bObjSectorBreak: raw_p = &pin.p5b_obj_break; break;
        case botgaze::GazeSource::kP5BeliefOrQuiet:   raw_p = &pin.p5_belief_quiet; break;
        case botgaze::GazeSource::kP4PushClear:       raw_p = &pin.p4_push_clear; break;
        case botgaze::GazeSource::kLostSightEdge:     raw_p = &pin.lost_sight; break;
        default: break;
    }
    if (raw_p != nullptr && raw_p->valid && botgaze::finite3(raw_p->pt)) {
        out_pt = botbody::Vec3f{raw_p->pt.x, raw_p->pt.y, raw_p->pt.z};
        return true;
    }
    return false;
}
std::array<botattn::DamageAlert, botbody::kBotBodyMaxSlots> g_dmg_alert{};
std::array<botattn::DamageAlert, botbody::kBotBodyMaxSlots> g_ally_dmg_glance{};
struct OorLatchState {
    bool active = false;
    int target_ent = -1;
    std::int32_t until_ms = -100000;
    bool is_shotgun = false;
    bool is_pump_outer = false;
};
std::array<OorLatchState, botbody::kBotBodyMaxSlots> g_oor_state{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_rear_glance_ms{};
std::array<bool, botbody::kBotBodyMaxSlots> g_vantage_took_dmg{};
std::array<bool, botbody::kBotBodyMaxSlots> g_vantage_scored_kill{};
std::array<bool, botbody::kBotBodyMaxSlots> g_vantage_rotate_pending{};
std::array<bool, botbody::kBotBodyMaxSlots> g_vantage_was_duck{};
struct VantageCounters {
    std::uint64_t entries = 0u;
    std::uint64_t ticks_held = 0u;
    std::uint64_t at_spot = 0u;
    std::uint64_t ducks = 0u;
    std::uint64_t fire_gates = 0u;
    std::uint64_t dmg_rotates = 0u;
    std::uint64_t kills = 0u;
    std::uint64_t glass_util_blocks = 0u;
    std::uint64_t glass_stealth = 0u;
};
VantageCounters g_vantage_c{};
bottact::AngleBurnTable g_vantage_burns{};
botnav::gunreach::GunReachCache g_gun_reach_cache{};
std::uint32_t g_gun_reach_epoch = 0u;
std::string g_gun_reach_wd_stamp{};
std::array<float, botbody::kBotBodyMaxSlots> g_bot_gun_window_range{};
bool g_is_sd_gametype = false;
bool g_is_oic_gametype = false;
bool g_is_infect_gametype = false;
bool g_is_jugg_gametype = false;

void update_bot_gun_window_range(int bot_ent, const weapoptics::LiveOpticOut& opt, bool akimbo) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    const std::string cur_wd_stamp = wdglue::g_ok ? wdglue::g_table.stamp : std::string{};
    if (cur_wd_stamp != g_gun_reach_wd_stamp) {
        g_gun_reach_wd_stamp = cur_wd_stamp;
        g_gun_reach_cache.invalidate(++g_gun_reach_epoch);
    }
    weapoptics::LiveOpticOut reach_opt = opt;
    if (akimbo) reach_opt.can_ads = false;
    const botnav::weapondata::Table* wdt = wdglue::g_ok ? &wdglue::g_table : nullptr;
    g_bot_gun_window_range[bot_ent] = g_gun_reach_cache.range_for_optic(wdt, reach_opt);
}
struct TactMidWalkSlot {
    std::uint32_t route_gen = 0u;
    std::int32_t last_replan_ms = -100000;
    std::array<std::uint8_t, bottact::kMidWalkLookaheadZones> zones{};
    std::array<float, bottact::kMidWalkLookaheadZones> baseline_evis{};
    int count = 0;
};
std::array<TactMidWalkSlot, botbody::kBotBodyMaxSlots> g_tact_midwalk{};
std::array<std::uint32_t, botbody::kBotBodyMaxSlots> g_tact_route_gen{};
std::array<bottact::SkillTactDials, botbody::kBotBodyMaxSlots> g_bot_tact_dials{};
std::uint64_t g_tact_covpath_plans = 0u;
std::uint64_t g_tact_covpath_replans = 0u;
botaround::Table g_go_around{};
botaround::Counters g_go_around_c{};
long long g_go_around_us = 0;
long long g_go_around_us_worst = 0;
struct NoFitAvoid {
    std::uint32_t area = 0u;
    std::int32_t until_ms = 0;
    std::int32_t last_retrig_ms = -100000;
};
std::array<NoFitAvoid, botbody::kBotBodyMaxSlots> g_no_fit_avoid{};
std::uint64_t g_no_fit_detours = 0u;
botstall::Table g_walk_stall_avoid{};
std::uint64_t g_walk_stall_detours = 0u;
botstall::MateDetourTable g_mate_detour{};
std::uint64_t g_mate_detour_routes = 0u;
std::int32_t g_round_live_start_ms = -1;
struct MateBlockSlot {
    bool active = false;
    bool at_goal = false;
    bool occupied_landing = false;
    int blocker_ent = -1;
    std::int32_t start_ms = -1;
    std::int32_t last_ms = -100000;
    botbody::Vec3f my_pos{};
};
std::array<MateBlockSlot, botbody::kBotBodyMaxSlots> g_mate_block{};

// Diagonal Off-Shoulder Echelon Stride table & counters
botechelon::Table g_echelon{};
botechelon::Counters g_echelon_c{};

// /: per-team doorway utility saturation tracking
// (per-bot cooldown unified onto BrainEngine::b.choke_react_cd_until_ms via trace_brain_choke_react_ready/commit)
std::int32_t g_choke_team_throw_ms[2] = {-100000, -100000};
std::uint8_t g_choke_team_throw_zone[2] = {botnav::belief::kNoZone, botnav::belief::kNoZone};
std::uint64_t g_choke_utility_throws = 0u;
std::uint64_t g_choke_wraps = 0u;
std::uint64_t g_choke_solver_fallthroughs = 0u;

std::size_t gather_living_mates(int bot_ent, int my_team,
                                std::array<botstall::MateSnap, botstall::kMaxBots>& out) noexcept {
    std::size_t n = 0u;
    if (!g_teambased || my_team == 0) return 0u;
    for (int e = 0; e < botstall::kMaxBots; ++e) {
        if (e == bot_ent) continue;
        const auto& ps_m = eyesg::g_eyes.snap(e);
        if (!ps_m.active || !ps_m.alive || ps_m.team != my_team) continue;
        const float spd = std::sqrt(ps_m.velocity.x * ps_m.velocity.x + ps_m.velocity.y * ps_m.velocity.y);
        out[n++] = botstall::MateSnap{e, botstall::Vec3f{ps_m.origin.x, ps_m.origin.y, ps_m.origin.z}, spd};
    }
    return n;
}
bool g_sky_shadow_on = true;  // Default-ON: Sky Shadow Map (.bsk1 v1) shaded route/portal hook
botskyshadow::BotRouteThreatTable g_sky_route_threats{};
std::uint64_t g_sky_shadow_routes = 0u;

// Noise v2 (bots_hearing_v2=1) & (bots_quiet_approach=1) —
#ifndef BOTNAV_PLUGIN_API_INCLUDED
struct EarInvestigateCue {
    bool valid = false;
    botbody::Vec3f pos{};
    std::uint8_t zone = bothear::kNoZone;
    int rel = 0;
    std::int32_t first_seen_ms = 0;
    std::int32_t last_heard_ms = 0;
    botear::SoundKind kind = botear::SoundKind::kNone;
};
#endif
bool g_hearing_v2_on = false;
bool g_quiet_approach_on = false;
botear::MenuDials g_ear_dials{};
botear::EarSystem g_ear{};
std::uint32_t g_ear_tick_seq = 0u;
std::array<bool, botbody::kBotBodyMaxSlots> g_seen_as_bot{};
std::array<bool, botbody::kBotBodyMaxSlots> g_bot_flashed_last{};
std::array<bool, botbody::kBotBodyMaxSlots> g_ear_held_corner{};
std::array<bool, botbody::kBotBodyMaxSlots> g_ear_has_focus{};
std::array<botbody::Vec3f, botbody::kBotBodyMaxSlots> g_ear_focus_pt{};
std::array<bool, botbody::kBotBodyMaxSlots> g_last_target_visible{};
std::array<bool, botbody::kBotBodyMaxSlots> g_ear_is_gunfire{};
std::array<bool, botbody::kBotBodyMaxSlots> g_ear_is_ally_hit{};
std::array<botbody::Vec3f, botbody::kBotBodyMaxSlots> g_ear_raw_pos{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_last_unsilenced_fire_ms{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_last_ear_cue_ms{};
std::array<EarInvestigateCue, botbody::kBotBodyMaxSlots> g_ear_inv_cue{};
std::bitset<botnav::glass_live::kMaxPieces> g_ear_prev_glass_broken{};
bool g_ear_glass_init = false;
std::uint64_t g_ear_v2_direct_looks = 0u;
std::uint64_t g_ear_v2_cover_edge_looks = 0u;
std::uint64_t g_ear_v2_doorway_looks = 0u;
std::uint64_t g_ear_v2_pre_ads_ticks = 0u;
std::uint64_t g_ear_v2_sprint_drops = 0u;
std::uint64_t g_ear_v2_stale_ls_overrides = 0u;
botquiet::QuietApproachManager g_quiet{};

int read_dvar_int(const char* name, int fallback);

void poll_ear_menu_dials() {
    const bool was_v2 = g_hearing_v2_on;
    const bool was_qa = g_quiet_approach_on;
    g_hearing_v2_on = g_native_body_on && (read_dvar_int("bots_hearing_v2", 1) != 0);
    g_quiet_approach_on = g_native_corridor_on && (read_dvar_int("bots_quiet_approach", 1) != 0);

    botear::MenuDials d{};
    d.senses_on = (read_dvar_int("bots_senses", 1) != 0);
    d.hearing_on = (read_dvar_int("bots_hearing", 2) != 0);
    d.hearing_v2_on = g_hearing_v2_on;
    d.steps_level = read_dvar_int("bots_senses_steps_level", 100);
    d.steps_quiet = read_dvar_int("bots_senses_steps_quiet", 50);
    d.steps_mask = read_dvar_int("bots_senses_steps_mask", 200);
    d.steps_mask_ms = read_dvar_int("bots_senses_steps_mask_ms", 300);
    d.gunfire_range = read_dvar_int("bots_senses_gunfire", 2200);
    d.silenced_range = read_dvar_int("bots_senses_silenced", 800);
    d.nearmiss_range = read_dvar_int("bots_senses_nearmiss", 250);
    g_ear_dials = d;
    beliefg::g_miss.set_miss_radius_u(d.senses_on ? static_cast<float>(d.nearmiss_range) : 0.0f);

    if (was_v2 && !g_hearing_v2_on) {
        g_ear.on_round_reset();
        g_ear_held_corner = {};
        g_ear_has_focus = {};
        g_ear_inv_cue = {};
        g_ear_glass_init = false;
    }
    if (was_qa && !g_quiet_approach_on) {
        g_quiet.on_round_reset();
    }
}

std::array<botear::MoverSnap, botear::kMaxEnts> build_ear_snaps() {
    std::array<botear::MoverSnap, botear::kMaxEnts> snaps{};
    for (int i = 0; i < botear::kMaxEnts; ++i) {
        const auto& es = eyesg::g_eyes.snap(i);
        if (!es.active) continue;
        botear::MoverSnap& ms = snaps[static_cast<std::size_t>(i)];
        ms.alive = es.alive;
        ms.is_bot = g_seen_as_bot[static_cast<std::size_t>(i)] ||
                    (beliefg::g_last_eyes_tick_ms[static_cast<std::size_t>(i)] >= 0);
        ms.remote = eyesg::g_remote_or_linked[i];
        ms.on_ground = eyesg::g_on_ground[i];
        ms.flashed = g_bot_flashed_last[static_cast<std::size_t>(i)];
        ms.team = es.team;
        ms.pm_flags = es.pm_flags;
        ms.perks0 = es.perks0;
        ms.perks1 = es.perks1;
        ms.origin = botear::V3{es.origin.x, es.origin.y, es.origin.z};
        ms.vel = botear::V3{es.velocity.x, es.velocity.y, es.velocity.z};
    }
    return snaps;
}

// Local-only delivery into bothear::Table (ZERO BeliefEngine writes!).
void deliver_ear_cue_v2(const botear::HearCue& hc, std::int32_t now_ms,
                        std::uint8_t fallback_zone = bothear::kNoZone,
                        bool is_ally_hit = false,
                        bool pre_blurred = false,
                        const bothear::V3* raw_pos_override = nullptr,
                        std::uint8_t raw_zone_override = bothear::kNoZone,
                        bool preserve_ally_bearing = false) {
    if (!hc.heard || hc.listener_ent < 0 || hc.listener_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    const bothear::V3 cue_pt{hc.origin.x, hc.origin.y, hc.origin.z};
    const bool has_raw_ov = (raw_pos_override != nullptr) && bothear::finite(*raw_pos_override);
    const bothear::V3 raw = has_raw_ov ? *raw_pos_override : cue_pt;
    std::uint8_t fz = (raw_zone_override != bothear::kNoZone)
                          ? raw_zone_override
                          : beliefg::zone_of_pos(raw.x, raw.y, raw.z);
    if (fz == bothear::kNoZone && fallback_zone != bothear::kNoZone) fz = fallback_zone;
    const bool is_step = botear::is_footstep_or_landing(hc.kind);
    bothear::V3 blurred = cue_pt;
    std::uint8_t bz = has_raw_ov ? beliefg::zone_of_pos(cue_pt.x, cue_pt.y, cue_pt.z) : fz;
    if (bz == bothear::kNoZone) bz = fz;
    if (!pre_blurred) {
        float blur_r = is_step
            ? std::clamp(hc.dist * 0.25f, 36.0f, 120.0f)
            : std::clamp(hc.dist * 0.10f, 12.0f, 64.0f);
        if (hc.kind == botear::SoundKind::kLoudShot && hc.dist <= 650.0f && blur_r > 14.0f) {
            blur_r = 14.0f;
        }
        const std::uint32_t blur_seed = is_step
            ? (g_foresight_on
                   ? g_foresight.footstep_blur_seed(
                         hc.listener_ent, static_cast<std::int16_t>(hc.mover_ent),
                         botforesight::V3{raw.x, raw.y, raw.z}, fz, fz,
                         foresight_skill_for_bot(hc.listener_ent))
                   : static_cast<std::uint32_t>((beliefg::g_hear.cue_first_seen_ms(hc.listener_ent) / 1000) + 1))
            : static_cast<std::uint32_t>(now_ms / 1000);
        std::uint32_t h = 2166136261u;
        h = (h ^ static_cast<std::uint32_t>(hc.listener_ent + 17)) * 16777619u;
        h = (h ^ static_cast<std::uint32_t>(hc.mover_ent + 31)) * 16777619u;
        h = (h ^ static_cast<std::uint32_t>(hc.kind)) * 16777619u;
        h = (h ^ blur_seed) * 16777619u;
        const float ang = static_cast<float>(h & 1023u) * (6.2831853f / 1024.0f);
        const float rad_frac = is_step
            ? (0.45f + 0.55f * (static_cast<float>((h >> 10u) & 255u) / 255.0f))
            : (0.35f + 0.65f * (static_cast<float>((h >> 10u) & 255u) / 255.0f));
        float rad = blur_r * rad_frac;
        blurred = bothear::V3{
            raw.x + std::cos(ang) * rad,
            raw.y + std::sin(ang) * rad,
            raw.z,
        };
        bz = beliefg::zone_of_pos(blurred.x, blurred.y, blurred.z);
        if (is_step && fz != bothear::kNoZone && bz != fz) {
            bool clamped = false;
            for (int tries = 0; tries < 3; ++tries) {
                rad *= 0.5f;
                blurred = bothear::V3{
                    raw.x + std::cos(ang) * rad,
                    raw.y + std::sin(ang) * rad,
                    raw.z,
                };
                bz = beliefg::zone_of_pos(blurred.x, blurred.y, blurred.z);
                if (bz == fz) {
                    clamped = true;
                    break;
                }
            }
            if (!clamped) {
                blurred = raw;
                bz = fz;
            }
        }
    }
    const std::uint8_t auth_z = (fz != bothear::kNoZone) ? fz : bz;
    const float conf = std::clamp(0.45f + 0.0020f * static_cast<float>(hc.rel), 0.45f, 0.90f);

    if (beliefg::g_hear.note_v2(hc.listener_ent, bothear::kKindFootstep, blurred, raw, bz, fz, conf,
                                now_ms, beliefg::g_hear_c, hc.rel)) {
        const auto idx = static_cast<std::size_t>(hc.listener_ent);
        g_last_ear_cue_ms[idx] = now_ms;
        g_ear_is_gunfire[idx] =
            (hc.kind == botear::SoundKind::kLoudShot || hc.kind == botear::SoundKind::kSuppressedShot);
        g_ear_is_ally_hit[idx] = is_ally_hit;
        g_ear_raw_pos[idx] = botbody::Vec3f{raw.x, raw.y, raw.z};
        const bothear::V3 latched = beliefg::g_hear.cue_pos(hc.listener_ent);
        EarInvestigateCue& ic = g_ear_inv_cue[idx];
        ic.valid = true;
        ic.pos = botbody::Vec3f{latched.x, latched.y, latched.z};
        ic.zone = beliefg::g_hear.cue_zone(hc.listener_ent);
        ic.rel = hc.rel;
        ic.first_seen_ms = beliefg::g_hear.cue_first_seen_ms(hc.listener_ent);
        ic.last_heard_ms = beliefg::g_hear.cue_last_heard_ms(hc.listener_ent);
        ic.kind = hc.kind;
    }
    if (g_foresight_on) {
        botforesight::ThreatCueIn fc{};
        fc.kind = (hc.kind == botear::SoundKind::kLoudShot || hc.kind == botear::SoundKind::kSuppressedShot)
                      ? botforesight::ThreatKind::kGunfire
                      : botforesight::ThreatKind::kFootstep;
        fc.pos = (g_human_gunplay_v2_on || is_step)
            ? botforesight::V3{blurred.x, blurred.y, blurred.z}
            : botforesight::V3{hc.origin.x, hc.origin.y, hc.origin.z};
        fc.has_raw_pos = true;
        fc.raw_pos = botforesight::V3{raw.x, raw.y, raw.z};
        fc.subject_ent = static_cast<std::int16_t>(hc.mover_ent);
        fc.zone_id = auth_z;
        fc.portal_zone = (bz != bothear::kNoZone) ? bz : auth_z;
        fc.directed_at_me = is_ally_hit ? (hc.dist <= 450.0f) : (hc.dist <= 350.0f);
        fc.direct_los = false;
        fc.is_ally_hit = is_ally_hit;
        fc.preserve_ally_bearing = preserve_ally_bearing;
        fc.preserve_damage_blur = g_human_gunplay_v2_on;
        fc.audio_rel = static_cast<std::uint16_t>(std::clamp(hc.rel, 0, 1000));
        g_foresight.note_threat(true, hc.listener_ent, fc, now_ms, foresight_skill_for_bot(hc.listener_ent), g_foresight_c);
    }
}

bothear::ResolveOut resolve_audio_look_v2(const botbody::Vec3f& eye, const botbody::Vec3f& origin,
                                          float fwd_yaw_deg, const botbody::Vec3f& spot_feet,
                                          std::uint8_t heard_zone, std::int32_t now_ms) {
    const std::uint8_t bot_zone = beliefg::zone_of_pos(origin.x, origin.y, origin.z);
    const float yaw_rad = fwd_yaw_deg * (3.14159265358979323846f / 180.0f);
    const float fwd_x = std::cos(yaw_rad);
    const float fwd_y = std::sin(yaw_rad);
    const auto full_line_clear = [now_ms](const bothear::V3& a, const bothear::V3& b) -> bool {
        const float fa[3] = {a.x, a.y, a.z};
        const float fb[3] = {b.x, b.y, b.z};
        return trace_sight_line_clear(fa, fb, now_ms);
    };
    const auto exit_slice_fn = [](std::uint8_t z, bothear::PortalExit* out, std::size_t max_n) -> std::size_t {
        if (!btzg::g_btz.loaded() || !out || max_n == 0u) return 0u;
        const auto sl = btzg::g_btz.exit_slice(z);
        const std::size_t n = (sl.second < max_n) ? sl.second : max_n;
        for (std::size_t i = 0u; i < n; ++i) {
            const auto& e = sl.first[i];
            out[i] = bothear::PortalExit{
                e.to_zone,
                bothear::V3{e.center[0], e.center[1], e.center[2]},
                e.travel_ds,
            };
        }
        return n;
    };
    const auto walk_time_fn = [](std::uint8_t a, std::uint8_t b) -> std::uint16_t {
        return btzg::g_btz.loaded() ? btzg::g_btz.walk_time_ds(a, b) : bothear::kWalkUnreachable;
    };
    return bothear::resolve_look_target(
        bothear::V3{eye.x, eye.y, eye.z},
        bothear::V3{origin.x, origin.y, origin.z},
        bothear::V3{spot_feet.x, spot_feet.y, spot_feet.z},
        bot_zone, heard_zone, full_line_clear, exit_slice_fn, walk_time_fn,
        fwd_x, fwd_y);
}

bothear::ResolveOut resolve_close_ally_look_v2(const botbody::Vec3f& eye, const botbody::Vec3f& origin,
                                               float fwd_yaw_deg, const botbody::Vec3f& victim_pos,
                                               std::int32_t now_ms) {
    const std::uint8_t bot_zone = beliefg::zone_of_pos(origin.x, origin.y, origin.z);
    const float yaw_rad = fwd_yaw_deg * (3.14159265358979323846f / 180.0f);
    const float fwd_x = std::cos(yaw_rad);
    const float fwd_y = std::sin(yaw_rad);
    const auto full_line_clear = [now_ms](const bothear::V3& a, const bothear::V3& b) -> bool {
        const float fa[3] = {a.x, a.y, a.z};
        const float fb[3] = {b.x, b.y, b.z};
        return trace_sight_line_clear(fa, fb, now_ms);
    };
    const auto exit_slice_fn = [](std::uint8_t z, bothear::PortalExit* out, std::size_t max_n) -> std::size_t {
        if (!btzg::g_btz.loaded() || !out || max_n == 0u) return 0u;
        const auto sl = btzg::g_btz.exit_slice(z);
        const std::size_t n = (sl.second < max_n) ? sl.second : max_n;
        for (std::size_t i = 0u; i < n; ++i) {
            const auto& e = sl.first[i];
            out[i] = bothear::PortalExit{
                e.to_zone,
                bothear::V3{e.center[0], e.center[1], e.center[2]},
                e.travel_ds,
            };
        }
        return n;
    };
    const auto walk_time_fn = [](std::uint8_t a, std::uint8_t b) -> std::uint16_t {
        return btzg::g_btz.loaded() ? btzg::g_btz.walk_time_ds(a, b) : bothear::kWalkUnreachable;
    };
    return bothear::resolve_close_ally_threat_sightline(
        bothear::V3{eye.x, eye.y, eye.z},
        bothear::V3{origin.x, origin.y, origin.z},
        bothear::V3{victim_pos.x, victim_pos.y, victim_pos.z},
        bot_zone, full_line_clear, exit_slice_fn, walk_time_fn,
        fwd_x, fwd_y);
}

bothear::Table::LookV2Out eval_hear_look_v2(int bot_ent, const bothear::LookIn& hl,
                                            bool lost_sight_active, std::int32_t lost_sight_age_ms,
                                            bool weapon_allows_ads, float fwd_yaw_deg = 0.0f,
                                            bool has_fwd_yaw = false) {
    bothear::Table::LookV2In in2{};
    in2.base = hl;
    in2.bot_zone = beliefg::zone_of_pos(hl.origin.x, hl.origin.y, hl.origin.z);
    in2.lost_sight_active = lost_sight_active;
    in2.lost_sight_age_ms = lost_sight_age_ms;
    in2.weapon_allows_ads = weapon_allows_ads;
    if (has_fwd_yaw) {
        const float yaw_rad = fwd_yaw_deg * (3.14159265358979323846f / 180.0f);
        in2.fwd_x = std::cos(yaw_rad);
        in2.fwd_y = std::sin(yaw_rad);
    }
    const auto full_line_clear = [now_ms = hl.now_ms](const bothear::V3& a, const bothear::V3& b) -> bool {
        const float fa[3] = {a.x, a.y, a.z};
        const float fb[3] = {b.x, b.y, b.z};
        return trace_sight_line_clear(fa, fb, now_ms);
    };
    const auto exit_slice_fn = [](std::uint8_t z, bothear::PortalExit* out, std::size_t max_n) -> std::size_t {
        if (!btzg::g_btz.loaded() || !out || max_n == 0u) return 0u;
        const auto sl = btzg::g_btz.exit_slice(z);
        const std::size_t n = (sl.second < max_n) ? sl.second : max_n;
        for (std::size_t i = 0u; i < n; ++i) {
            const auto& e = sl.first[i];
            out[i] = bothear::PortalExit{
                e.to_zone,
                bothear::V3{e.center[0], e.center[1], e.center[2]},
                e.travel_ds,
            };
        }
        return n;
    };
    const auto walk_time_fn = [](std::uint8_t a, std::uint8_t b) -> std::uint16_t {
        return btzg::g_btz.loaded() ? btzg::g_btz.walk_time_ds(a, b) : bothear::kWalkUnreachable;
    };
    return beliefg::g_hear.want_look_v2(true, bot_ent, in2, full_line_clear, exit_slice_fn, walk_time_fn,
                                        beliefg::g_hear_c);
}

botquiet::StepOut eval_quiet_approach_step(int bot_ent, const botbody::PlannerIn& in,
                                           const botcorridor::CorridorIn& cin,
                                           int my_team, std::uint32_t my_perks0,
                                           bool melee_or_shield, std::int32_t now_ms) {
    botquiet::StepIn qi{};
    qi.enabled = true;
    qi.alive = in.alive;
    qi.is_sd = g_is_sd_gametype;
    qi.is_flanker = (trace_brain_role_of(bot_ent) == 2);
    qi.archetype = g_profiles[bot_ent].archetype_id;
    qi.calm_feet = g_profiles[bot_ent].has_skill_v32 && g_profiles[bot_ent].skill_v32.calm_feet;
    qi.has_dead_silence = (my_perks0 & botear::kPerk0DeadSilence) != 0u;
    qi.weapon_allows_ads = !in.is_shotgun && !in.is_akimbo && !in.is_riotshield &&
                           ((in.fire_policy & botbody::kFirePolicyAllowAds) != 0u);
    qi.gunfire_masking = g_ear.mask_ring().is_masked(
        botear::V3{in.origin.x, in.origin.y, in.origin.z}, now_ms, g_ear_dials);
    qi.now_ms = now_ms;
    if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
        qi.style_enabled = true;
        qi.style = g_style_v2[bot_ent].tact;
        qi.habits_0_100 = g_profiles[bot_ent].skill_v32.habits;
        qi.adoption_roll_0_1 = event_roll_01(
            static_cast<std::uint32_t>(bot_ent), cin.goal_seq, static_cast<std::uint32_t>(g_spawn_seq[bot_ent]));
    }
    const botstyle::LobbyStyleMod lmod_q = trace_brain_style_mod_for_team(my_team);
    if (lmod_q.active) {
        qi.lobby_sprint_band_delta_u = lmod_q.quiet_sprint_band_delta_u;
        qi.lobby_ads_pie_band_delta_u = lmod_q.quiet_ads_pie_band_delta_u;
        qi.lobby_rifle_teamplayer_enter = lmod_q.quiet_rifle_teamplayer_enter;
    }

    // Measure d_door along the corridor path to the entry doorway of the target zone.
    float d_door = botquiet::kNoDoorDist;
    std::uint8_t goal_z = bothear::kNoZone;
    if (polyg::pg_loaded && btzg::g_btz.loaded() && bot_ent >= 0 && bot_ent < polyg::kSlots) {
        const std::uint32_t Z = btzg::g_btz.zone_count();
        const std::uint8_t my_z = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);
        goal_z = beliefg::zone_of_pos(cin.goal_pos.x, cin.goal_pos.y, cin.goal_pos.z);
        const polyg::Slot& ps = polyg::pg_slot[bot_ent];
        if (goal_z < Z && my_z < Z && goal_z != my_z &&
            ps.level == polyg::pg_level && ps.route.found && ps.route.cursor < ps.route.targets.size()) {
            // Find last zone immediately preceding goal_z in ps.route.order.
            std::uint8_t entry_from_z = bothear::kNoZone;
            const auto& ord = ps.route.order;
            for (std::size_t i = 1u; i < ord.size(); ++i) {
                const std::uint8_t za = btzg::g_btz.zone_of_area(ord[i - 1u]);
                const std::uint8_t zb = btzg::g_btz.zone_of_area(ord[i]);
                if (zb == goal_z && za < Z && za != goal_z) {
                    entry_from_z = za;
                    break;
                }
            }
            if (entry_from_z < Z) {
                const auto sl = btzg::g_btz.exit_slice(entry_from_z);
                bool have_door = false;
                botquiet::V3 door_pos{};
                for (std::size_t i = 0u; i < sl.second; ++i) {
                    if (sl.first[i].to_zone == goal_z) {
                        door_pos = botquiet::V3{sl.first[i].center[0], sl.first[i].center[1], sl.first[i].center[2]};
                        have_door = true;
                        break;
                    }
                }
                if (have_door) {
                    std::array<botquiet::V3, 32> wps{};
                    std::size_t n_wps = 0u;
                    for (std::size_t i = ps.route.cursor; i < ps.route.targets.size() && n_wps < wps.size(); ++i) {
                        const auto& tgt = ps.route.targets[i];
                        if (tgt.stretch >= ps.route.steer.size()) continue;
                        const auto& st = ps.route.steer[tgt.stretch];
                        botnav::poly::V3 pt{};
                        if (!tgt.link) {
                            if (tgt.point >= st.pts.size()) continue;
                            pt = st.pts[tgt.point];
                        } else {
                            pt = st.take;
                        }
                        wps[n_wps++] = botquiet::V3{static_cast<float>(pt.x), static_cast<float>(pt.y), static_cast<float>(pt.z)};
                    }
                    if (n_wps > 0u) {
                        d_door = botquiet::compute_corridor_door_dist(
                            botquiet::V3{in.origin.x, in.origin.y, in.origin.z}, wps.data(), n_wps, door_pos);
                    }
                }
            }
        }
    }
    qi.d_door = d_door;

    if (beliefg::g_belief.loaded() && goal_z < beliefg::g_belief.zone_count()) {
        const int bctx = beliefg::g_belief.context_for_ent(bot_ent);
        if (bctx >= 0) {
            qi.target_zone_expected_enemies = beliefg::g_belief.expected_enemies(bctx, goal_z);
        }
    }
    const std::int32_t lcue = g_last_ear_cue_ms[static_cast<std::size_t>(bot_ent)];
    qi.recent_local_cue_age_ms = (lcue > 0 && now_ms >= lcue) ? (now_ms - lcue) : 1000000;

    qi.sd_last_alive = g_is_sd_gametype && (in.alive_allies == 1);
    botbrain::SdQuietState sdq{};
    const bool have_sdq = trace_brain_sd_quiet_state(bot_ent, my_team, &sdq);
    if (have_sdq && g_is_sd_gametype) {
        qi.sd_bomb_planted = sdq.planted;
        qi.sd_bomb_timer_s = sdq.bomb_timer_s;
        qi.sd_clock_left_s = sdq.clock_left_s;
        qi.sd_is_defender = sdq.is_defender;
        qi.sd_is_attacker = sdq.is_attacker;
        qi.sd_def_flanking = sdq.sd_def_flanking;
    }
    qi.has_visible_target = in.has_target && in.target_visible;
    qi.on_ladder = (in.pm_flags & botear::kPmFlagLadder) != 0u;
    const std::uint32_t last_gs = g_last_state[bot_ent].goal_status;
    qi.on_link = (last_gs == botbody::kGoalStatusLinkActive) || in.fm_tail_active ||
                 g_corridor.is_impromptu_air(bot_ent) || g_jump_track[bot_ent].active;
    qi.in_air = !cin.on_ground;
    qi.planting_or_defusing = (in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u;
    qi.urgent_goal = trace_brain_goal_is_urgent(bot_ent);
    qi.carrying_obj = (have_sdq && sdq.carrying_obj) || (qi.urgent_goal && qi.planting_or_defusing);
    qi.melee_or_infected_or_shield = melee_or_shield;

    std::array<botquiet::TeammateSnap, botquiet::kMaxBots> mates{};
    std::size_t n_mates = 0u;
    if (g_teambased && (my_team == 1 || my_team == 2)) {
        for (int e = 0; e < botquiet::kMaxBots; ++e) {
            if (e == bot_ent) continue;
            const auto& ms = eyesg::g_eyes.snap(e);
            if (!ms.active || !ms.alive || ms.team != my_team) continue;
            const float mflat = std::sqrt(ms.velocity.x * ms.velocity.x + ms.velocity.y * ms.velocity.y);
            mates[n_mates++] = botquiet::TeammateSnap{
                true,
                ((ms.pm_flags & botear::kPmFlagSprint) != 0u) || (mflat >= botear::kSprintUps),
                (ms.perks0 & botear::kPerk0DeadSilence) != 0u,
                botquiet::V3{ms.origin.x, ms.origin.y, ms.origin.z},
            };
        }
    }
    qi.loud_teammate_near = botquiet::has_loud_sprinting_teammate(
        botquiet::V3{in.origin.x, in.origin.y, in.origin.z}, mates.data(), n_mates);
    const std::int32_t ldmg = eyesg::g_last_dmg_ms[bot_ent];
    qi.took_damage = (ldmg > 0 && now_ms >= ldmg && (now_ms - ldmg) <= 250);
    const std::int32_t lfire = g_last_unsilenced_fire_ms[static_cast<std::size_t>(bot_ent)];
    qi.fired_unsilenced = (lfire > 0 && now_ms >= lfire && (now_ms - lfire) <= 250);

    return g_quiet.step(bot_ent, qi);
}
// per-bot short-TTL heard S&D briefcase cue (plant/defuse) for smoked-site blind-spray / frag handoff
struct BriefcaseCue {
    bool active = false;
    botbody::Vec3f pos{};
    std::int32_t heard_ms = -100000;
    int kind = 0;  // 1 = plant, 2 = defuse
};
constexpr std::int32_t kBriefcaseCueTtlMs = 2500;
constexpr std::int32_t kBriefcaseFragCdMs = 6000;
std::array<BriefcaseCue, botbody::kBotBodyMaxSlots> g_briefcase_cue{};
std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_briefcase_frag_cd_ms{};
std::uint64_t g_briefcase_cues = 0u;
std::uint64_t g_briefcase_frags = 0u;

// Read-only check against beliefg::g_smokes (never mutates EyesEngine::stats_.smoke_blocks):
// true if target point is inside an active smoke core OR segment eye->pt crosses an active smoke core.
bool point_or_line_in_local_smoke(const botbody::Vec3f& eye, const botbody::Vec3f& pt, std::int32_t now_ms) noexcept {
    if (beliefg::point_in_local_smoke(pt.x, pt.y, pt.z, now_ms)) return true;
    const float abx = pt.x - eye.x;
    const float aby = pt.y - eye.y;
    const float abz = pt.z - eye.z;
    const float ab2 = abx * abx + aby * aby + abz * abz;
    for (const auto& sm : beliefg::g_smokes) {
        if (!sm.active) continue;
        if (now_ms < sm.start_ms || now_ms >= sm.start_ms + sm.duration_ms) continue;
        const float r = sm.radius * 0.78f;
        float t = 0.0f;
        if (ab2 > 1e-4f) {
            t = ((sm.x - eye.x) * abx + (sm.y - eye.y) * aby + (sm.z - eye.z) * abz) / ab2;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
        }
        const float cx = eye.x + abx * t - sm.x;
        const float cy = eye.y + aby * t - sm.y;
        const float cz = eye.z + abz * t - sm.z;
        if (cx * cx + cy * cy + cz * cz <= r * r) return true;
    }
    return false;
}
botcorridor::OrderWhy g_last_corridor_order[botbody::kBotBodyMaxSlots] = {};
std::int32_t g_last_body_goal_ms[botbody::kBotBodyMaxSlots] = {};  // bots call body_goal_v2; people never do
static_assert(botaround::kMaxPlayers == static_cast<int>(botbody::kBotBodyMaxSlots), "go-around table size");
static_assert(botstall::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "walk-stall table size");
std::uint64_t block_mask_for(int bot_ent, int team, const CachedEyes& ec, std::int32_t now_ms) {
    botblock::Players players{};
    for (int e = 0; e < botblock::kMaxPlayers; ++e) {
        const auto& ps = eyesg::g_eyes.snap(e);
        players[static_cast<std::size_t>(e)] = botblock::Player{ps.active && ps.alive, ps.team};
    }
    if (bot_ent >= 0 && bot_ent < botblock::kMaxPlayers) players[static_cast<std::size_t>(bot_ent)].team = team;
    std::array<botblock::Contact, botblock::kMaxPlayers> contacts{};
    std::size_t n = 0u;
    for (int k = 0; ec.has_tick && k < ec.res.count && n < contacts.size(); ++k) {
        const std::uint32_t vf = ec.res.contacts[k].vis_flags;
        contacts[n++] = botblock::Contact{
            ec.res.contacts[k].entnum, (vf & botnav::eyes::kVisVisible) != 0u,
            (vf & botnav::eyes::kVisOrientOnly) != 0u && (vf & botnav::eyes::kVisFireReady) == 0u};  // as for targets
    }
    botblock::In in{};
    in.self = bot_ent;
    in.teambased = g_teambased;
    in.contacts = contacts.data();
    in.contact_n = n;
    in.now_ms = now_ms;
    in.eyes_ms = ec.has_tick ? ec.tick_ms : -1;
    return botblock::mask(true, in, players);
}
bool g_finite_lives = false;
float g_dvar_aim_error_deg = 0.5f;
int g_dvar_aim_error_blend_ms = 200;
int g_dvar_aim_lead_ms = 100;
int g_dvar_bolt_min_ms = 900;
float g_dvar_spring_speed = 4.0f;
float g_dvar_spring_zeta = 0.7f;
float g_dvar_spring_wmax = 0.0f;
float g_dvar_burst_cone = 4.0f;
float g_dvar_pump_cone = 4.0f;

long long g_us_total = 0;
long long g_us_worst = 0;
std::uint64_t g_goal_calls = 0;
std::uint64_t g_profile_calls = 0;
std::uint64_t g_state_calls = 0;
std::uint64_t g_hip_spread_samples = 0;
double g_hip_spread_sum = 0.0;
std::uint64_t g_ads_spread_samples = 0;
double g_ads_spread_sum = 0.0;
bool g_summary_logged = false;

bool api_valid(const botbody::BotBodyApiV5* p) {
    return p != nullptr &&
           p->abi_ver == botbody::kBotBodyAbiVersion &&
           p->struct_size == static_cast<std::uint32_t>(sizeof(botbody::BotBodyApiV5)) &&
           p->slot_size == static_cast<std::uint32_t>(sizeof(botbody::BotBodySlot)) &&
           p->slots != nullptr &&
           p->max_slots == botbody::kBotBodyMaxSlots &&
           p->armed == 1u;
}

bool api_valid_safe(const botbody::BotBodyApiV5* p) {
    if (!p) return false;
    __try {
        return api_valid(p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
}

botbody::BotBodyApiV5* resolve_api_uncached() {
    const HMODULE mod = GetModuleHandleA(botnav::hal::GameTraits::kTickfixDllName);
    if (!mod) {
        g_api = nullptr;
        g_mod = nullptr;
        return nullptr;
    }
    if (g_api != nullptr && g_mod == mod) {
        if (api_valid_safe(g_api)) return g_api;
        g_api = nullptr;
        g_mod = nullptr;
    }
    const auto fn = reinterpret_cast<botbody::get_bot_body_api_fn>(
        GetProcAddress(mod, "bottickfix_get_body_api"));
    if (!fn) return nullptr;
    botbody::BotBodyApiV5* p = fn(botbody::kBotBodyAbiVersion);
    if (!api_valid_safe(p)) return nullptr;
    g_mod = mod;
    g_api = p;
    return g_api;
}

std::int32_t g_api_frame_ms = -100000;
std::int32_t g_dvar_poll_ms = -100000;

// Track 1A.2: resolve bottickfix.dll body API ONCE per 50 ms frame inside frame_sync_v1 (NEVER map-init-only!).
botbody::BotBodyApiV5* resolve_api_for_frame(std::int32_t now_ms) {
    g_api_frame_ms = now_ms;
    return resolve_api_uncached();
}

botbody::BotBodyApiV5* resolve_api() {
    if (!g_ready) return nullptr;
    const std::int32_t now_ms = level_time();
    if (g_api_frame_ms == now_ms) return g_api;
    return resolve_api_for_frame(now_ms);
}

botbody::BotBodySlot* slot_ptr(int bot_ent, bool* out_live_api = nullptr) {
    if (out_live_api) *out_live_api = false;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return nullptr;
    botbody::BotBodyApiV5* api = resolve_api();
    if (api) {
        if (out_live_api) *out_live_api = true;
        return &api->slots[bot_ent];
    }
    return &g_local_slots[bot_ent];
}

void disable_all_live_slots() {
    botbody::BotBodyApiV5* api = resolve_api();
    if (api) {
        __try {
            for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
                api->slots[i].enabled = 0u;
                api->slots[i].offhand_cmd.active = 0u;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&g_seh_faults);
        }
    }
    for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
        g_local_slots[i].enabled = 0u;
        g_local_slots[i].offhand_cmd.active = 0u;
    }
}

int read_dvar_int(const char* name, int fallback);

// The skill sheet (bots_skill_sheet 0|1, off by default). The
// script sends the levels as 1, 3, 5 and 7. Any other number has no row, so that bot keeps today's formulas.
botskill::Sheet g_skill_sheet{};
std::uint64_t g_skill_no_row = 0u;

const botskill::LevelRow* skill_row(std::uint32_t band) {
    if (read_dvar_int("bots_skill_sheet", 0) != 1) return nullptr;
    if (band > 7u || (band & 1u) == 0u) {
        ++g_skill_no_row;
        return nullptr;
    }
    return &g_skill_sheet.levels[band >> 1];
}

// Works out the bot's block. Call it after every change of its level or personality, so also when the brain gives it
// another personality.
botskill::BotSkillProfile resolve_v32_profile(int bot_ent, std::uint32_t band) noexcept {
    if (bot_ent >= 0 && bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots) && g_has_v32_preset[bot_ent]) {
        return g_skill_v32[bot_ent];
    }
    const int legacy_lv = static_cast<int>((band <= 7u ? (band >> 1) : 1u) + 1u);
    return botskill::profile_for_preset(botskill::preset_from_legacy_skill(legacy_lv));
}

botskill::BotSkillProfile active_v32_profile(int bot_ent) noexcept {
    if (bot_ent >= 0 && bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) {
        if (g_has_v32_preset[bot_ent]) return g_skill_v32[bot_ent];
        if (g_profiles[bot_ent].has_skill_v32) return g_profiles[bot_ent].skill_v32;
    }
    return botskill::profile_for_preset(botskill::PresetId::kRegular);
}

botnav::belief::TeammateCalloutFilter make_callout_filter_for_bot(int bot_ent, const botbody::Vec3f& origin,
                                                                  std::int32_t now_ms) noexcept {
    const botskill::BotSkillProfile sk = active_v32_profile(bot_ent);
    return botnav::belief::make_teammate_callout_filter(
        sk, g_skill_sheet_on, bot_ent, botnav::belief::Vec3f{origin.x, origin.y, origin.z}, now_ms);
}

botstyle::SkillStyleInput style_input_from_v32(const botskill::BotSkillProfile& sk) noexcept {
    return botnav::hal::skill_style_input_from_v32(sk);
}

void rebuild_style_v2(int bot_ent, const WeapMetaCache* wm, bool is_akimbo,
                      const weapoptics::LiveOpticOut* opt, std::uint32_t ps_perks0,
                      std::uint32_t ps_perks1, int team_id = 0) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    botstyle::KitWeaponInput kw{};
    if (wm && wm->valid) {
        kw.weap_type = (wm->weap_class == 7 || wm->is_arcing_gl) ? 3 : botstyle::kWeapTypeBullet;
        kw.weap_class = (wm->weap_class >= 0) ? wm->weap_class : botstyle::kWeapClassRifle;
        kw.is_akimbo = is_akimbo;
        kw.is_full_auto = wm->is_full_auto;
        kw.is_burst = wm->is_burst;
        kw.is_bolt_action = wm->is_bolt_action;
        kw.is_shell_reload = wm->is_shell_reload;
        kw.is_stinger = wm->is_stinger || wm->is_javelin;
        kw.is_proj_gl = wm->is_arcing_gl;
        kw.has_hybrid_optic = wm->has_hybrid_optic;
        kw.has_varzoom = wm->has_varzoom;
        kw.cal_hip = wm->cal_hip;
        kw.cal_refill = wm->cal_refill;
        if (g_reload_cover_on) {
            const std::int32_t er = is_akimbo ? wm->dual_empty_reload_ms : wm->empty_reload_ms;
            if (er > 0) kw.empty_reload_ms = er;
        }
    }
    if (opt) {
        kw.can_ads = opt->can_ads;
        kw.overlay_reticle = opt->ads_overlay_reticle;
        kw.raw_ads_fov_deg = opt->raw_ads_fov_deg;
        kw.has_varzoom = kw.has_varzoom || (opt->varzoom_stage >= 0);
        kw.has_hybrid_optic = kw.has_hybrid_optic ||
                              (std::strstr(opt->full_weap_name, "hybrid") != nullptr) ||
                              (std::strstr(opt->full_weap_name, "hamr") != nullptr);
        kw.perks.is_silenced = opt->is_silenced;
        kw.perks.has_thermal = (std::strstr(opt->full_weap_name, "thermal") != nullptr);
    }
    kw.gun_window_range_u = (g_bot_gun_window_range[bot_ent] > 0.0f) ? g_bot_gun_window_range[bot_ent] : 1200.0f;
    kw.perks.has_dead_silence = (ps_perks0 & botstyle::kPsPerkDeadSilence) != 0u;
    kw.perks.has_assassin = (ps_perks1 & botstyle::kPsPerkAssassin) != 0u;

    const botstyle::KitCombatProfile kit = botstyle::build_kit_combat_profile(kw);
    const botstyle::SkillStyleInput sk_in = style_input_from_v32(g_profiles[bot_ent].skill_v32);
    const botstyle::LobbyStyleMod lobby_mod = trace_brain_style_mod_for_team(team_id);
    g_style_v2[bot_ent] = botstyle::compose_combat_style(
        g_profiles[bot_ent].archetype_id, kit, sk_in, g_is_gremlin_overlay[bot_ent],
        current_move_tuning(), lobby_mod.active ? &lobby_mod : nullptr);
    g_profiles[bot_ent].has_style_v2 = true;
    g_profiles[bot_ent].style_v2 = g_style_v2[bot_ent].body;
    g_bot_tact_dials[bot_ent] = bottact::dials_from_style(g_style_v2[bot_ent].tact);
}

void apply_skill_sheet(botbody::BotProfile& prof, bottact::SkillTactDials* out_dials = nullptr,
                       int bot_ent = -1) {
    const std::uint32_t band = prof.skill_band;
    const bool sheet_on = (read_dvar_int("bots_skill_sheet", 0) == 1);
    const bool valid_slot = (bot_ent >= 0 && bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots));

    const int slot_team = (valid_slot && eyesg::g_eyes.snap(bot_ent).active)
        ? eyesg::g_eyes.snap(bot_ent).team : 0;
    const botstyle::LobbyStyleMod slot_lobby_mod =
        valid_slot ? trace_brain_style_mod_for_team(slot_team) : botstyle::LobbyStyleMod{};

    botnav::hal::SkillProfileInput sp_in{};
    sp_in.skill_sheet_enabled = sheet_on;
    sp_in.sheet               = &g_skill_sheet;
    sp_in.skill               = sheet_on ? resolve_v32_profile(bot_ent, band) : botskill::BotSkillProfile{};
    sp_in.archetype_id        = prof.archetype_id;
    sp_in.dvar_aim_error_deg  = g_dvar_aim_error_deg;
    sp_in.is_gremlin_overlay  = valid_slot ? g_is_gremlin_overlay[bot_ent] : false;
    sp_in.compose_style       = valid_slot;
    sp_in.move_tuning         = current_move_tuning();
    sp_in.lobby_style_mod     = (valid_slot && slot_lobby_mod.active) ? &slot_lobby_mod : nullptr;

    botnav::hal::CombatStyleOut dummy_style{};
    botnav::hal::CombatStyleOut& style_dst = valid_slot ? g_style_v2[bot_ent] : dummy_style;
    if (!botnav::hal::apply_skill_profile_v32(sp_in, prof, style_dst)) {
        if (!sheet_on && out_dials) {
            const std::size_t idx = (band <= 7u) ? static_cast<std::size_t>(band >> 1) : 1u;
            const auto& fallback_row = g_skill_sheet.levels[idx < botskill::kLevels ? idx : 1u];
            *out_dials = bottact::dials_from_skill_row(fallback_row);
        }
        return;
    }

    // WS1 #1: Fallback-only aim_time_s / shoot_after_ms before Op 302 stamps GSC values.
    // Never overwrite after Op 302 has run (preserves Gremlin random aim_mult roll, live bots_diff_* tuning,
    // and Heavy >= 950 ms from GSC).
    if (!valid_slot || !g_profile_v2_received[bot_ent]) {
        const botskill::Stage1LevelOut lv =
            botskill::eval_profile(botskill::preset_row(sp_in.skill.preset).name, sp_in.skill);
        prof.aim_time_s = fastmove::clampf(lv.aim_time_s, 0.05f, 1.5f);
        int sa_ms = lv.shoot_after_ms;
        if (prof.archetype_id == static_cast<std::uint8_t>(botbrain::ARCH_HEAVY) && sa_ms < 950) {
            sa_ms = 950;
        }
        prof.shoot_after_ms = (sa_ms < 100) ? 100 : ((sa_ms > 2500) ? 2500 : sa_ms);
    }

    if (valid_slot) {
        const int ear_pct = static_cast<int>(botskill::ear_steps_range_mult(sp_in.skill.game_sense, sp_in.skill.calm_feet) * 100.0f + 0.5f);
        g_ear.set_steps_range(bot_ent, ear_pct);
        ++g_style_v2_gen[bot_ent];
        if (out_dials) *out_dials = bottact::dials_from_style(g_style_v2[bot_ent].tact);
    } else if (out_dials) {
        *out_dials = bottact::dials_from_block(prof.sheet);
    }
}

bottact::SkillTactDials tact_dials_for_bot(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
        return bottact::dials_from_skill_row(g_skill_sheet.levels[1]);
    }
    const auto& prof = g_profiles[bot_ent];
    if (prof.use_sheet) {
        if (prof.has_style_v2) return bottact::dials_from_style(g_style_v2[bot_ent].tact);
        return bottact::dials_from_block(prof.sheet);
    }
    const auto& d = g_bot_tact_dials[bot_ent];
    if (d.lowcover == 0 && d.corners == 0 && d.covpath == 0 && d.offangle == 0) {
        return bottact::dials_from_skill_row(g_skill_sheet.levels[1]);
    }
    return d;
}

bool check_tact_covpath_midwalk_replan(int bot_ent, const botbody::Vec3f& origin,
                                       std::int32_t now_ms, bool urgent_or_fight) {
    if (urgent_or_fight || bot_ent < 0 || bot_ent >= polyg::kSlots) return false;
    if (!polyg::pg_loaded || !btzg::g_btz.loaded() || !beliefg::g_belief.loaded()) return false;
    const polyg::Slot& ps = polyg::pg_slot[bot_ent];
    if (ps.level != polyg::pg_level || !ps.route.found || ps.route.order.empty()) return false;
    const int bctx = beliefg::g_belief.context_for_ent(bot_ent);
    const float* evis = beliefg::g_belief.exposure_array(bctx, now_ms);
    const std::uint32_t Z = beliefg::g_belief.zone_count();
    if (!evis || Z == 0u) return false;

    const std::uint8_t my_z = beliefg::zone_of_pos(origin.x, origin.y, origin.z);
    const auto& ord = ps.route.order;
    std::size_t start_i = 0u;
    if (my_z < Z) {
        for (std::size_t i = 0u; i < ord.size(); ++i) {
            if (btzg::g_btz.zone_of_area(ord[i]) == my_z) { start_i = i; break; }
        }
    }
    std::array<std::uint8_t, bottact::kMidWalkLookaheadZones> next_z{};
    int next_n = 0;
    for (std::size_t i = start_i; i < ord.size() && next_n < bottact::kMidWalkLookaheadZones; ++i) {
        const std::uint8_t z = btzg::g_btz.zone_of_area(ord[i]);
        if (z >= Z) continue;
        bool dup = false;
        for (int k = 0; k < next_n; ++k) {
            if (next_z[static_cast<std::size_t>(k)] == z) { dup = true; break; }
        }
        if (!dup) next_z[static_cast<std::size_t>(next_n++)] = z;
    }
    if (next_n <= 0) return false;

    auto& st = g_tact_midwalk[bot_ent];
    const std::uint32_t rgen = g_tact_route_gen[bot_ent];
    if (st.route_gen != rgen || st.count == 0) {
        st.route_gen = rgen;
        st.last_replan_ms = now_ms;
        st.count = next_n;
        for (int i = 0; i < next_n; ++i) {
            st.zones[static_cast<std::size_t>(i)] = next_z[static_cast<std::size_t>(i)];
            st.baseline_evis[static_cast<std::size_t>(i)] = evis[next_z[static_cast<std::size_t>(i)]];
        }
        return false;
    }
    if ((now_ms - st.last_replan_ms) < bottact::kMidWalkReplanThrottleMs) return false;

    float max_jump = 0.0f;
    for (int i = 0; i < next_n; ++i) {
        const std::uint8_t z = next_z[static_cast<std::size_t>(i)];
        float base = 0.0f;
        bool found = false;
        for (int j = 0; j < st.count; ++j) {
            if (st.zones[static_cast<std::size_t>(j)] == z) {
                base = st.baseline_evis[static_cast<std::size_t>(j)];
                found = true;
                break;
            }
        }
        const float delta = found ? (evis[z] - base) : evis[z];
        if (delta > max_jump) max_jump = delta;
    }
    if (max_jump >= bottact::kMidWalkReplanJump) {
        st.last_replan_ms = now_ms;
        st.count = next_n;
        for (int i = 0; i < next_n; ++i) {
            st.zones[static_cast<std::size_t>(i)] = next_z[static_cast<std::size_t>(i)];
            st.baseline_evis[static_cast<std::size_t>(i)] = evis[next_z[static_cast<std::size_t>(i)]];
        }
        ++g_tact_covpath_replans;
        return true;
    }
    return false;
}

int read_dvar_int(const char* name, int fallback) {
    if (!g_ready) return fallback;
    return fast_dvar_int(name, fallback, level_time());
}

float read_dvar_float(const char* name, float fallback) {
    if (!g_ready) return fallback;
    return fast_dvar_float(name, fallback, level_time());
}

void refresh_frame_config(int now_ms) {
    if (now_ms == g_cfg_frame_ms) return;
    g_cfg_frame_ms = now_ms;
    // Per-50ms-frame budgets MUST reset every frame even when dvars refresh at 4 Hz!
    g_offhand.begin_tick(botoffhand::kDefaultMaxSolvesPerTick);
    g_jump.begin_frame(g_impromptu_traversal_on ? g_impromptu_trace_cap : 0u);
    g_impromptu_extra_traces = 0u;
    // Track 1A.3: refresh dvars at 4 Hz (250 ms) via type-safe 0x5BDCC0 direct pointers.
    if (g_dvar_poll_ms >= 0 && now_ms >= g_dvar_poll_ms && (now_ms - g_dvar_poll_ms) < 250) return;
    g_dvar_poll_ms = now_ms;

    const bool was_on = g_native_body_on;
    const bool was_corr_on = g_native_corridor_on;
    const bool was_oh_on = g_native_offhand_on;
    g_native_body_on = (read_dvar_int("bots_native_body", 0) == 1);
    g_skill_sheet_on = (read_dvar_int("bots_skill_sheet", 0) == 1);
    g_fight_stance_on = g_skill_sheet_on && (read_dvar_int("bots_fight_stance", 0) == 1);
    const bool was_hgv2_on = g_human_gunplay_v2_on;
    g_human_gunplay_v2_on = (read_dvar_int("bots_human_gunplay_v2", 1) != 0);
    if (was_hgv2_on != g_human_gunplay_v2_on) {
        out_fmt("human_gunplay_v2 switch %d", g_human_gunplay_v2_on ? 1 : 0);
    }
    const bool was_push_clear_on = g_push_clear_on;
    g_push_clear_on = g_native_body_on && (read_dvar_int("bots_push_clear", 0) == 1);
    if (was_push_clear_on && !g_push_clear_on) {
        g_push_clear.clear_all();
        for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
            g_push_clear_pre_ads[i] = false;
            g_push_clear_has_focus[i] = false;
            g_push_clear_ready_max[i] = 2u;
        }
    }
    g_fast_move_on = (read_dvar_int("bots_fast_move", 0) == 1);
    g_nav_crouch_cost_on = (read_dvar_int("bots_nav_crouch_cost", 1) != 0);
    g_nav_late_crouch_on = (read_dvar_int("bots_nav_late_crouch", 1) != 0);
    if (polyg::pg_loaded) {
        polyg::pg_poly.set_crouch_cost_enabled(g_nav_crouch_cost_on);
    }
    if (g_fast_move_on && polyg::pg_loaded && !polyg::pg_poly.line_start_enabled()) {
        polyg::pg_poly.set_line_start_enabled(true);
        trace_fastmove_poly_loaded();
    }
    const bool fm_armed = (fmglue::resolve() != nullptr);
    // fail-closed unless native_body==1 && native_corridor==1 && fast_move==1 && fm_armed && poly loaded
    g_native_corridor_on = g_native_body_on &&
                           (read_dvar_int("bots_native_corridor", 0) == 1) &&
                           g_fast_move_on && fm_armed && polyg::pg_loaded;
    g_mantle_fix_on = g_native_corridor_on && (read_dvar_int("bots_mantle_fix", 1) != 0);
    const bool was_rc_on = g_reload_cover_on;
    g_reload_cover_on = g_native_corridor_on && (read_dvar_int("bots_reload_cover", 1) != 0);
    if (was_rc_on != g_reload_cover_on) {
        if (!g_reload_cover_on) {
            g_reload_cover.fill(botrc::ReloadCoverState{});
            g_last_rc_want_reload_pulse.fill(false);
            g_prev_rc_panic_melee.fill(false);
        }
        for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) ++g_style_v2_gen[i];
    }
    const bool was_rc_v2_on = g_reload_cover_v2_on;
    g_reload_cover_v2_on = g_reload_cover_on && (read_dvar_int("bots_reload_cover_v2", 1) != 0);
    if (was_rc_v2_on && !g_reload_cover_v2_on) {
        g_last_rc_want_reload_pulse.fill(false);
        g_prev_rc_panic_melee.fill(false);
    }
    g_low_ammo_discipline_on = g_native_body_on && (read_dvar_int("bots_low_ammo_discipline", 1) != 0);
    const bool was_uf_on = g_under_fire_on;
    g_under_fire_on = g_native_corridor_on && (read_dvar_int("bots_under_fire_tactics", 1) != 0);
    if (was_uf_on && !g_under_fire_on) {
        for (auto& s : g_under_fire) s.reset();
        g_under_fire_retreating.fill(false);
        g_vantage_dmg_from_flank.fill(false);
    }
    // ship 0-trace aggressive combat
    // corner jump-peeks (bots_impromptu_jump default 1) while parking live 0x50cf40 traversal jump-physics
    // behind default-0 bots_impromptu_traversal.
    g_impromptu_jump_on = g_native_corridor_on && (read_dvar_int("bots_impromptu_jump", 1) != 0);
    g_impromptu_traversal_on = g_impromptu_jump_on && (read_dvar_int("bots_impromptu_traversal", 0) != 0);
    // Native Offhands: default 1, respects bots_play_nade menu toggle for grenade throws/throwbacks,
    // while keeping missile evasion active when bots_play_nade=0 and decoupling native OFFHAND_C4
    // throws onto bots_mine_tempo > 0.
    const bool offhand_base_on = g_native_body_on && (read_dvar_int("bots_native_offhand", 1) != 0);
    g_native_offhand_on = offhand_base_on && (read_dvar_int("bots_play_nade", 1) != 0);
    g_missile_evasion_on = offhand_base_on;
    const bool was_pxt_guard_on = g_peek_throw_guard_on;
    g_peek_throw_guard_on = g_impromptu_jump_on && g_native_offhand_on &&
                            (read_dvar_int("bots_peek_throw_guard", 1) != 0);
    if (was_pxt_guard_on && !g_peek_throw_guard_on) {
        for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) botpxt::clear_held(g_held_throw[i], g_pxt);
    }
    g_flash_limit_on = (read_dvar_int("bots_flash_limit", 1) != 0);
    {
        const int nt = read_dvar_int("bots_nade_tempo", 1);
        g_nade_tempo = static_cast<std::uint32_t>(nt < 0 ? 0 : (nt > 2 ? 2 : nt));
        const int mt = read_dvar_int("bots_mine_tempo", 2);
        g_mine_tempo = static_cast<std::uint32_t>(mt < 0 ? 0 : (mt > 3 ? 3 : mt));
        const int lt = read_dvar_int("bots_launcher_tempo", 2);
        g_launcher_tempo = static_cast<std::uint32_t>(lt < 0 ? 0 : (lt > 3 ? 3 : lt));
    }
    g_native_c4_on = offhand_base_on && (g_mine_tempo > 0u);
    poll_ear_menu_dials();
    beliefg::g_hear_look_on = g_native_body_on && (read_dvar_int("bots_hear_look", 0) != 0);
    beliefg::g_hear_close_on = beliefg::g_hear_look_on && (read_dvar_int("bots_hear_close", 0) == 1);
    const bool nm_dvar_on = (read_dvar_int("bots_near_miss_look", 0) != 0);
    const bool nm_v2_bundle = g_hearing_v2_on && g_ear_dials.senses_on && (g_ear_dials.nearmiss_range > 0);
    beliefg::g_near_miss_on = g_native_body_on && (nm_dvar_on || nm_v2_bundle);
    g_peek_recent_on = g_impromptu_jump_on && (read_dvar_int("bots_peek_recent", 1) != 0);
    g_mover_seed_on = g_native_body_on && g_fast_move_on && (read_dvar_int("bots_mover_seed", 1) != 0);
    g_frame_cost_on = (read_dvar_int("bots_frame_cost", 0) == 1);
    const char* gt_v = Dvar_GetString("g_gametype", "");
    g_is_sd_gametype = (gt_v && std::strcmp(gt_v, "sd") == 0);
    g_is_oic_gametype = (gt_v && std::strcmp(gt_v, "oic") == 0);
    g_is_infect_gametype = (gt_v && std::strcmp(gt_v, "infect") == 0);
    g_is_jugg_gametype = (gt_v && (std::strcmp(gt_v, "jugg") == 0 || std::strcmp(gt_v, "tjugg") == 0));
    g_is_hardcore = (read_dvar_int("g_hardcore", 0) != 0) ||
                    (read_dvar_int("scr_hardcore", 0) != 0) ||
                    (read_dvar_int("scr_player_maxhealth", 100) <= 45);
    const bool was_sky_shadow_on = g_sky_shadow_on;
    g_sky_shadow_on = (read_dvar_int("bots_sky_shadow", 1) != 0);
    if (was_sky_shadow_on && !g_sky_shadow_on) g_sky_route_threats.clear_all();
    // It needs the corridor: without it, nothing says that a bot has arrived.
    g_arrival_crouch_on = g_native_corridor_on && (read_dvar_int("bots_arrival_crouch", 0) != 0);
    {
        const auto clamp_u8_3 = [](int v) noexcept -> std::uint8_t {
            return static_cast<std::uint8_t>(v < 0 ? 0 : (v > 3 ? 3 : v));
        };
        const std::uint8_t prev_prone_lvl = g_prone_use_level;
        const std::uint8_t prev_jump_lvl  = g_jumpshot_use_level;
        const std::uint8_t prev_weave_lvl = g_crouch_weave_level;
        g_prone_use_level    = clamp_u8_3(read_dvar_int("bots_prone_use", 2));
        g_jumpshot_use_level = clamp_u8_3(read_dvar_int("bots_jumpshot_use", 2));
        g_crouch_weave_level = clamp_u8_3(read_dvar_int("bots_crouch_weave", 2));
        g_pre_ads_move_mode  = clamp_u8_3(read_dvar_int("bots_pre_ads_move", 2));
        if (prev_prone_lvl != g_prone_use_level ||
            prev_jump_lvl != g_jumpshot_use_level ||
            prev_weave_lvl != g_crouch_weave_level) {
            for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) ++g_style_v2_gen[i];
        }
        const bool was_ambush_prone_on = g_ambush_prone_on;
        g_ambush_prone_on = g_native_corridor_on && (read_dvar_int("bots_ambush_prone", 0) != 0) &&
                            (g_prone_use_level > 0u);
        if ((was_ambush_prone_on && !g_ambush_prone_on) || (prev_prone_lvl > 0u && g_prone_use_level == 0u)) {
            g_ambush_prone.clear_all();
        }
    }
    const bool was_obj_tactics_on = g_obj_tactics_on;
    g_obj_tactics_on = g_native_corridor_on && (read_dvar_int("bots_obj_tactics", 0) != 0);
    if (was_obj_tactics_on && !g_obj_tactics_on) {
        for (auto& sl : g_obj_sector) sl.clear();
    }
    const bool was_fs_on = g_foresight_on;
    g_foresight_on = g_native_body_on && (read_dvar_int("bots_foresight", 0) != 0);
    if (was_fs_on && !g_foresight_on) {
        g_foresight.clear_all();
        g_foresight_out = {};
    }
    const bool was_ga_on = g_gaze_arbiter_on;
    g_gaze_arbiter_on = g_native_body_on && (read_dvar_int("bots_gaze_arbiter", 1) != 0);
    if (was_ga_on && !g_gaze_arbiter_on) {
        g_gaze.clear_all();
    }
    const int cap_raw = read_dvar_int("bots_impromptu_trace_cap", static_cast<int>(botjump::kDefaultMaxTracesPerFrame));
    g_impromptu_trace_cap = static_cast<std::uint32_t>(cap_raw < 0 ? 0 : (cap_raw > 24 ? 24 : cap_raw));
    g_jump.begin_frame(g_impromptu_traversal_on ? g_impromptu_trace_cap : 0u);
    if (was_oh_on && !g_native_offhand_on) {
        botbody::BotBodyApiV5* api = resolve_api();
        if (api) {
            __try {
                for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
                    api->slots[i].offhand_cmd.active = 0u;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                InterlockedIncrement(&g_offhand_seh);
            }
        }
        for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
            note_throw_cut(static_cast<int>(i), now_ms, "native-off");
            g_local_slots[i].offhand_cmd.active = 0u;
            g_offhand_track[i] = ActiveOffhandTrack{};
            g_offhand.on_player_spawn(static_cast<int>(i));
        }
    }
    if (was_corr_on && !g_native_corridor_on) {
        for (int i = 0; i < static_cast<int>(botbody::kBotBodyMaxSlots); ++i) {
            fmglue::bpr_abort_native(i, false);
            fmglue::set_off(i);
        }
        g_corridor.on_round();
    }
    if (was_on && !g_native_body_on) {
        disable_all_live_slots();
    }

    const char* gt = Dvar_GetString("g_gametype", "dom");
    g_teambased = !(gt && (std::strcmp(gt, "dm") == 0 || std::strcmp(gt, "gun") == 0 ||
                           std::strcmp(gt, "oic") == 0));
    g_finite_lives = (gt && (std::strcmp(gt, "sd") == 0 || std::strcmp(gt, "arena") == 0 ||
                             std::strcmp(gt, "oic") == 0));

    botbody::PlannerConfig cfg{};
    const int cm = read_dvar_int("bots_aim_curve", 1);
    cfg.curve_mode = (cm == 0) ? botbody::AIM_CURVE_SPRING : botbody::AIM_CURVE_ABCURVES_PRODMP;
    const int cvm = read_dvar_int("bots_combat_view_mode", 0);
    cfg.combat_view_mode = (cvm == 1) ? botbody::COMBAT_VIEW_50MS_PIECE0_HIP
                                      : ((cvm == 2) ? botbody::COMBAT_VIEW_HIP_STEP_STRIDE
                                                    : botbody::COMBAT_VIEW_3MS_DEADBAND);
    const int stride = read_dvar_int("bots_hip_step_stride", 4);
    cfg.hip_step_stride = static_cast<std::uint32_t>(stride < 1 ? 1 : (stride > 17 ? 17 : stride));
    cfg.settle_deadband_deg = fastmove::clampf(read_dvar_float("bots_aim_deadband_deg", 0.05f), 0.0f, 0.5f);
    cfg.launcher_safe_dist = fastmove::clampf(read_dvar_float("bots_launcher_safe", 230.0f), 0.0f, 1024.0f);
    cfg.launcher_settle_ms = read_dvar_int("bots_launcher_settle", 120);
    cfg.ads_midfire_dist = fastmove::clampf(read_dvar_float("bots_ads_midfire", 0.0f), 0.0f, 2000.0f);
    cfg.sway_scale = fastmove::clampf(read_dvar_float("bots_recoil_sway", 60.0f) * 0.01f, 0.0f, 2.0f);
    g_planner.set_config(cfg);

    g_dvar_aim_error_deg = fastmove::clampf(read_dvar_float("bots_aim_error_deg", 0.5f), 0.0f, 3.0f);
    g_dvar_aim_error_blend_ms = read_dvar_int("bots_aim_error_blend_ms", 200);
    g_dvar_aim_lead_ms = read_dvar_int("bots_aim_lead_ms", 100);
    g_dvar_bolt_min_ms = read_dvar_int("bots_semi_bolt_min", 900);
    g_dvar_spring_speed = fastmove::clampf(read_dvar_float("bots_aim_spring_speed", 4.0f), 0.5f, 8.0f);
    g_dvar_spring_zeta = fastmove::clampf(read_dvar_float("bots_aim_zeta", 0.7f), 0.1f, 2.0f);
    g_dvar_spring_wmax = fastmove::clampf(read_dvar_float("bots_aim_wmax", 0.0f), 0.0f, 2000.0f);
    g_dvar_burst_cone = fastmove::clampf(read_dvar_float("bots_aim_burst_cone", 4.0f), 0.0f, 30.0f);
    g_dvar_pump_cone = fastmove::clampf(read_dvar_float("bots_aim_pump_cone", 4.0f), 0.0f, 30.0f);
}

