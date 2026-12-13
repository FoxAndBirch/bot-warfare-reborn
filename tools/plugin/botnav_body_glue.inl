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
#include "botnav_open_field_duck.hpp"  // open-field far-bullet crouch-tuck, lateral weave & dual-ray prone
#include "botnav_reload_cover.hpp"     // local mid-fight reload-cover reflex (reload-time & SoH aware)
#include "botnav_tactical_utility.hpp"  // Shared FlashLockoutState (12 s zone / 4 s team lockouts)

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
    bool is_riotshield = false;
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
botbody::BodyStateOut g_last_state[botbody::kBotBodyMaxSlots] = {};
WeapMetaCache g_weap_cache[botbody::kBotBodyMaxSlots] = {};
botbody::BotProfile g_profiles[botbody::kBotBodyMaxSlots] = {};
bool g_arch_synced[botbody::kBotBodyMaxSlots] = {};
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
std::array<botrc::ReloadCoverState, botbody::kBotBodyMaxSlots> g_reload_cover{};
std::uint64_t g_rc_tucks = 0u;
std::uint64_t g_rc_backs = 0u;
std::uint64_t g_rc_ducks = 0u;
std::uint64_t g_rc_soh_skips = 0u;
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
bool g_missile_evasion_on = false;
bool g_friendly_fire_on = false;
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
constexpr std::uint32_t kOhKinds = 8u;                 // botoffhand::OffhandKind 0..7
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
    // gunfire-only far-hit (>1000 u) stamp & open-field crouch-tuck / weave / dual-ray prone
    botopen::FarBulletHitStamp far_bullet_hit{};
    botopen::OpenFieldState open_field{};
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
static_assert(botarrive::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "arrival-crouch table size");

// Stage A (bots_foresight, default 0 in C): 6-slot LocalThreatSlate + Dual-Distance Route Foresight.
bool g_foresight_on = false;
botforesight::Table g_foresight;
botforesight::Counters g_foresight_c{};
botutil::FlashLockoutState g_foresight_util_lockouts{};
std::array<botforesight::StepOut, botbody::kBotBodyMaxSlots> g_foresight_out{};
static_assert(botforesight::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "foresight table size");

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
    d.nearmiss_range = read_dvar_int("bots_senses_nearmiss", 150);
    g_ear_dials = d;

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
                        std::uint8_t fallback_zone = bothear::kNoZone) {
    if (!hc.heard || hc.listener_ent < 0 || hc.listener_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    const bothear::V3 raw{hc.origin.x, hc.origin.y, hc.origin.z};
    std::uint8_t fz = beliefg::zone_of_pos(raw.x, raw.y, raw.z);
    if (fz == bothear::kNoZone && fallback_zone != bothear::kNoZone) fz = fallback_zone;
    const bool is_step = botear::is_footstep_or_landing(hc.kind);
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
    bothear::V3 blurred{
        raw.x + std::cos(ang) * rad,
        raw.y + std::sin(ang) * rad,
        raw.z,
    };
    std::uint8_t bz = beliefg::zone_of_pos(blurred.x, blurred.y, blurred.z);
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
    const std::uint8_t auth_z = (fz != bothear::kNoZone) ? fz : bz;
    const float conf = std::clamp(0.45f + 0.0020f * static_cast<float>(hc.rel), 0.45f, 0.90f);

    if (beliefg::g_hear.note_v2(hc.listener_ent, bothear::kKindFootstep, blurred, raw, bz, fz, conf,
                                now_ms, beliefg::g_hear_c, hc.rel)) {
        const auto idx = static_cast<std::size_t>(hc.listener_ent);
        g_last_ear_cue_ms[idx] = now_ms;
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
        fc.directed_at_me = (hc.dist <= 350.0f);
        fc.direct_los = false;
        fc.preserve_damage_blur = g_human_gunplay_v2_on;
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
std::uint32_t block_mask_for(int bot_ent, int team, const CachedEyes& ec, std::int32_t now_ms) {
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
    const HMODULE mod = GetModuleHandleA("bottickfix.dll");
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
    botstyle::SkillStyleInput s{};
    s.reflexes = sk.reflexes;
    s.aim = sk.aim;
    s.habits = sk.habits;
    s.game_sense = sk.game_sense;
    s.steadiness = sk.steadiness;
    s.calm_feet = sk.calm_feet;
    s.never_tilts = sk.never_tilts;
    s.whiskey_sway = sk.whiskey_sway;
    s.unfair_override = sk.unfair_override;
    return s;
}

void rebuild_style_v2(int bot_ent, const WeapMetaCache* wm, bool is_akimbo,
                      const weapoptics::LiveOpticOut* opt, std::uint32_t ps_perks0,
                      std::uint32_t ps_perks1) {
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
    g_style_v2[bot_ent] = botstyle::compose_combat_style(
        g_profiles[bot_ent].archetype_id, kit, sk_in, g_is_gremlin_overlay[bot_ent]);
    g_profiles[bot_ent].has_style_v2 = true;
    g_profiles[bot_ent].style_v2 = g_style_v2[bot_ent].body;
    g_bot_tact_dials[bot_ent] = bottact::dials_from_style(g_style_v2[bot_ent].tact);
}

void apply_skill_sheet(botbody::BotProfile& prof, bottact::SkillTactDials* out_dials = nullptr,
                       int bot_ent = -1) {
    const std::uint32_t band = prof.skill_band;
    const bool sheet_on = (read_dvar_int("bots_skill_sheet", 0) == 1);
    if (!sheet_on) {
        prof.use_sheet = false;
        prof.has_skill_v32 = false;
        prof.has_style_v2 = false;
        prof.sheet = botskill::Block{};
        if (out_dials) {
            const std::size_t idx = (band <= 7u) ? static_cast<std::size_t>(band >> 1) : 1u;
            const auto& fallback_row = g_skill_sheet.levels[idx < botskill::kLevels ? idx : 1u];
            *out_dials = bottact::dials_from_skill_row(fallback_row);
        }
        return;
    }
    const bool valid_arch = prof.archetype_id < botskill::kPersonalities;
    if (!valid_arch) {
        prof.use_sheet = false;
        prof.has_skill_v32 = false;
        prof.has_style_v2 = false;
        prof.sheet = botskill::Block{};
        return;
    }
    const botskill::BotSkillProfile sk = resolve_v32_profile(bot_ent, band);
    const botskill::Stage1LevelOut lv = botskill::eval_profile(botskill::preset_row(sk.preset).name, sk);
    prof.use_sheet = true;
    prof.has_skill_v32 = true;
    prof.skill_v32 = sk;
    prof.sheet = botskill::work_out_profile(lv, g_skill_sheet.persons[prof.archetype_id]);
    prof.mouse_sens = prof.sheet.mouse_sens;
    prof.semi_floor_ms = prof.sheet.semi_floor_ms;
    // When bots_skill_sheet == 1, let skill-sheet comfort_deg drive per-tier spread (Unfair stays 0.0 deg;
    // setting bots_aim_error_deg == 0 still disables spread cleanly).
    prof.aim_error_deg = (g_dvar_aim_error_deg <= 0.0f) ? 0.0f : prof.sheet.comfort_deg;
    if (prof.aim_error_deg < 0.0f) prof.aim_error_deg = 0.0f;
    if (bot_ent >= 0 && bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) {
        const int ear_pct = static_cast<int>(botskill::ear_steps_range_mult(sk.game_sense) * 100.0f + 0.5f);
        g_ear.set_steps_range(bot_ent, ear_pct);
        ++g_style_v2_gen[bot_ent];
        botstyle::KitWeaponInput default_kw{};
        const botstyle::KitCombatProfile kit = botstyle::build_kit_combat_profile(default_kw);
        g_style_v2[bot_ent] = botstyle::compose_combat_style(
            prof.archetype_id, kit, style_input_from_v32(sk), g_is_gremlin_overlay[bot_ent]);
        prof.has_style_v2 = true;
        prof.style_v2 = g_style_v2[bot_ent].body;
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
        if (!g_reload_cover_on) g_reload_cover.fill(botrc::ReloadCoverState{});
        for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) ++g_style_v2_gen[i];
    }
    // ship 0-trace aggressive combat
    // corner jump-peeks (bots_impromptu_jump default 1) while parking live 0x50cf40 traversal jump-physics
    // behind default-0 bots_impromptu_traversal.
    g_impromptu_jump_on = g_native_corridor_on && (read_dvar_int("bots_impromptu_jump", 1) != 0);
    g_impromptu_traversal_on = g_impromptu_jump_on && (read_dvar_int("bots_impromptu_traversal", 0) != 0);
    // Native Offhands: default 1, respects bots_play_nade menu toggle for throws/throwbacks,
    // while keeping missile evasion active so bots still dodge a human player's grenades when bots_play_nade=0.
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
    }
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
    const bool was_sky_shadow_on = g_sky_shadow_on;
    g_sky_shadow_on = (read_dvar_int("bots_sky_shadow", 1) != 0);
    if (was_sky_shadow_on && !g_sky_shadow_on) g_sky_route_threats.clear_all();
    // It needs the corridor: without it, nothing says that a bot has arrived.
    g_arrival_crouch_on = g_native_corridor_on && (read_dvar_int("bots_arrival_crouch", 0) != 0);
    g_ambush_prone_on = g_native_corridor_on && (read_dvar_int("bots_ambush_prone", 0) != 0);
    const bool was_fs_on = g_foresight_on;
    g_foresight_on = g_native_body_on && (read_dvar_int("bots_foresight", 0) != 0);
    if (was_fs_on && !g_foresight_on) {
        g_foresight.clear_all();
        g_foresight_out = {};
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
                           std::strcmp(gt, "oic") == 0 || std::strcmp(gt, "jugg") == 0));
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
    cfg.launcher_safe_dist = fastmove::clampf(read_dvar_float("bots_launcher_safe", 256.0f), 0.0f, 1024.0f);
    cfg.launcher_settle_ms = read_dvar_int("bots_launcher_settle", 350);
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

bool seh_read_client_keys(std::uintptr_t cl, botbox::Row::Keys* out) {
    static_assert(std::is_trivially_destructible_v<botbox::Row::Keys>, "SEH helper requires POD keys");
    *out = botbox::Row::Keys{};
    if (!cl) return false;
    __try {
        const auto* cmd = reinterpret_cast<const unsigned char*>(cl + kClCmd);
        out->buttons = *reinterpret_cast<const std::uint32_t*>(cmd + 0x04u);
        out->forward = static_cast<int>(static_cast<std::int8_t>(cmd[0x1Cu]));
        out->right = static_cast<int>(static_cast<std::int8_t>(cmd[0x1Du]));
        out->known = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out = botbox::Row::Keys{};
        return false;
    }
}

bool seh_read_engine_snap(int entnum, EngineSnap* out) {
    *out = EngineSnap{};
    if (entnum < 0 || entnum >= static_cast<int>(botbody::kBotBodyMaxSlots)) return false;
    __try {
        const std::uintptr_t ent = kGEntitiesBase + static_cast<std::uintptr_t>(entnum) * kGEntityStride;
        if (*reinterpret_cast<const std::uint8_t*>(ent + kEntInuse) == 0u) return false;
        const std::uint32_t cl32 = *reinterpret_cast<const std::uint32_t*>(ent + kEntClient);
        if (!cl32) return false;
        const std::uintptr_t cl = static_cast<std::uintptr_t>(cl32);

        const int sess = *reinterpret_cast<const int*>(cl + kClSessionState);
        const int conn = *reinterpret_cast<const int*>(cl + kClConnected);
        const int pm_type = *reinterpret_cast<const int*>(cl + kPsPmType);
        const int health = *reinterpret_cast<const int*>(ent + kEntHealth);
        const std::uint32_t other_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsOtherFlags);
        const std::uint32_t eflags = *reinterpret_cast<const std::uint32_t*>(cl + kPsEFlags);

        out->valid = true;
        out->cl_ptr = cl;
        out->alive = (sess == 0 && conn == 2 && pm_type < 8 && health > 0);
        out->in_last_stand = (pm_type == 7);
        out->remote_or_linked = (pm_type >= 8) || ((other_flags & 0x4u) != 0u) || ((eflags & 0x3800u) != 0u);
        out->health = health;
        out->team = *reinterpret_cast<const int*>(cl + kClTeam);
        out->ground_entity = *reinterpret_cast<const std::int32_t*>(cl + kPsGroundEntity);
        out->jump_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsJumpTime);
        out->view_height_target = *reinterpret_cast<const std::int32_t*>(cl + kPsViewHeightTgt);
        out->stance_standing = (out->view_height_target != 0x16 &&
                                out->view_height_target != 0x28 &&
                                out->view_height_target != 0x0b);
        const std::uint32_t old_btns = *reinterpret_cast<const std::uint32_t*>(cl + kClOldCmdButtons);
        out->prev_jump_held = ((old_btns & 0x400u) != 0u);

        out->origin.x = *reinterpret_cast<const float*>(cl + kPsOrigin);
        out->origin.y = *reinterpret_cast<const float*>(cl + kPsOrigin + 4u);
        out->origin.z = *reinterpret_cast<const float*>(cl + kPsOrigin + 8u);
        out->velocity.x = *reinterpret_cast<const float*>(cl + kPsVelocity);
        out->velocity.y = *reinterpret_cast<const float*>(cl + kPsVelocity + 4u);
        out->velocity.z = *reinterpret_cast<const float*>(cl + kPsVelocity + 8u);
        out->viewangles.x = *reinterpret_cast<const float*>(cl + kPsViewAngles);
        out->viewangles.y = *reinterpret_cast<const float*>(cl + kPsViewAngles + 4u);
        out->viewangles.z = *reinterpret_cast<const float*>(cl + kPsViewAngles + 8u);

        const float vh = *reinterpret_cast<const float*>(cl + kPsViewHeight);
        out->eye = botbody::Vec3f{out->origin.x, out->origin.y, out->origin.z + (vh > 5.0f ? vh : 60.0f)};

        out->pm_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsPmFlags);
        out->pm_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsPmTime);
        out->ads_frac = *reinterpret_cast<const float*>(cl + kPsAdsFrac);
        out->aim_spread_scale = *reinterpret_cast<const float*>(cl + kPsAimSpreadScale);
        out->weapon_id = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeapon);
        out->weapon_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeaponFlags);
        out->dual_flag = *reinterpret_cast<const int*>(cl + kPsDualFlag);
        out->weapon_time_r = *reinterpret_cast<const int*>(cl + kPsWeaponTimeR);
        out->weapon_state_r = *reinterpret_cast<const int*>(cl + kPsWeaponStateR);
        out->weapon_time_l = *reinterpret_cast<const int*>(cl + kPsWeaponTimeL);
        out->weapon_state_l = *reinterpret_cast<const int*>(cl + kPsWeaponStateL);

        // DB3 0x42e560 / 0x42e8b0 / 0x42e9d0 clip ammo scan (15 slots at ps+0x40c, 12 bytes/slot)
        // Prefer exact primary_key (wd+0x220 if nonzero, else weapon_id | 0x1000000 when is_alt, else weapon_id),
        // then exact weapon_id (hybrid optics share primary ammo), then wid_lo fallback.
        const std::uint32_t wid_lo = out->weapon_id & 0xFFu;
        int clip = -1;
        int stock = -1;
        if (wid_lo != 0u) {
            const bool is_alt = (out->weapon_flags & 0x8000u) != 0u;
            const bool akimbo_flag = (out->weapon_flags & 0x100u) != 0u;
            std::uint32_t eff_idx = wid_lo;
            if (is_alt) {
                const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + wid_lo * 4u);
                if (wcd_ptr) {
                    const char* nm = *reinterpret_cast<const char* const*>(wcd_ptr);
                    if (!nm || !(nm[0] == 'i' && nm[1] == 'w' && nm[2] == '5' && nm[3] == '_')) {
                        const std::uint32_t alt_w = *reinterpret_cast<const std::uint32_t*>(wcd_ptr + kWcdAltWeaponIdx);
                        if ((alt_w & 0xFFu) != 0u) eff_idx = alt_w & 0xFFu;
                    }
                }
            }
            std::uint32_t shared_key = 0u;
            std::uint32_t shared_stock_key = 0u;
            const auto wd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + eff_idx * 4u);
            if (wd_ptr) {
                shared_key = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedClipKey);
                shared_stock_key = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedStockKey);
            }
            const std::uint32_t primary_key =
                (shared_key != 0u) ? shared_key : (is_alt ? (out->weapon_id | 0x1000000u) : out->weapon_id);
            const std::uint32_t primary_stock_key =
                (shared_stock_key != 0u) ? shared_stock_key : (is_alt ? (out->weapon_id | 0x1000000u) : out->weapon_id);
            int clip_exact_primary = -1;
            int clip_exact_primary_r = 1;
            int clip_exact_primary_l = 1;
            int clip_exact_wid = -1;
            int clip_exact_wid_r = 1;
            int clip_exact_wid_l = 1;
            int clip_lo_fallback = -1;
            int clip_lo_fallback_r = 1;
            int clip_lo_fallback_l = 1;
            for (int k = 0; k < kPsAmmoClipSlots; ++k) {
                const std::uintptr_t row = cl + kPsAmmoClipBase + static_cast<std::uintptr_t>(k) * 12u;
                const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                if (rw == 0u) continue;
                const int r_cnt = *reinterpret_cast<const int*>(row + 4u);
                const int l_cnt = *reinterpret_cast<const int*>(row + 8u);
                const int val = akimbo_flag ? ((r_cnt > 0 ? r_cnt : 0) + (l_cnt > 0 ? l_cnt : 0)) : r_cnt;
                if (rw == primary_key) {
                    clip_exact_primary = val;
                    clip_exact_primary_r = (r_cnt > 0) ? r_cnt : 0;
                    clip_exact_primary_l = (l_cnt > 0) ? l_cnt : 0;
                    break;
                }
                if (clip_exact_wid < 0 && rw == out->weapon_id) {
                    clip_exact_wid = val;
                    clip_exact_wid_r = (r_cnt > 0) ? r_cnt : 0;
                    clip_exact_wid_l = (l_cnt > 0) ? l_cnt : 0;
                }
                if (clip_lo_fallback < 0 && (rw & 0xFFu) == wid_lo) {
                    clip_lo_fallback = val;
                    clip_lo_fallback_r = (r_cnt > 0) ? r_cnt : 0;
                    clip_lo_fallback_l = (l_cnt > 0) ? l_cnt : 0;
                }
            }
            if (clip_exact_primary >= 0) {
                clip = clip_exact_primary;
                out->clip_ammo_r = clip_exact_primary_r;
                out->clip_ammo_l = clip_exact_primary_l;
            } else if (clip_exact_wid >= 0) {
                clip = clip_exact_wid;
                out->clip_ammo_r = clip_exact_wid_r;
                out->clip_ammo_l = clip_exact_wid_l;
            } else if (clip_lo_fallback >= 0) {
                clip = clip_lo_fallback;
                out->clip_ammo_r = clip_lo_fallback_r;
                out->clip_ammo_l = clip_lo_fallback_l;
            }

            // DB3 0x42e9d0 / 0x42e440 reserve stock ammo scan (15 slots at ps+0x394, 8 bytes/slot)
            int stock_exact_primary = -1;
            int stock_exact_wid = -1;
            int stock_lo_fallback = -1;
            for (int k = 0; k < kPsAmmoStockSlots; ++k) {
                const std::uintptr_t row = cl + kPsAmmoStockBase + static_cast<std::uintptr_t>(k) * 8u;
                const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                if (rw == 0u) continue;
                const int cnt = *reinterpret_cast<const int*>(row + 4u);
                if (rw == primary_stock_key) {
                    stock_exact_primary = cnt;
                    break;
                }
                if (stock_exact_wid < 0 && rw == out->weapon_id) {
                    stock_exact_wid = cnt;
                }
                if (stock_lo_fallback < 0 && (rw & 0xFFu) == wid_lo) {
                    stock_lo_fallback = cnt;
                }
            }
            stock = (stock_exact_primary >= 0) ? stock_exact_primary
                                               : ((stock_exact_wid >= 0) ? stock_exact_wid : stock_lo_fallback);
        }
        out->clip_ammo = (clip >= 0) ? clip : 1;
        if (clip < 0) {
            out->clip_ammo_r = 1;
            out->clip_ammo_l = 1;
        }
        out->stock_ammo = (stock >= 0) ? stock : 1;
        out->clip_known = (clip >= 0);
        out->stock_known = (stock >= 0);
        out->ammo_known = (out->clip_known && out->stock_known);
        out->perks0 = *reinterpret_cast<const std::uint32_t*>(cl + kPsPerks0);

        // v3 Step 3: live Kick/prone recoilScale, server GunKick & Focus-scaled damage flinch
        if ((out->weapon_flags & 0x400u) != 0u) {
            const float rs = static_cast<float>(*reinterpret_cast<const std::int32_t*>(cl + kClRecoilScale)) * 0.01f;
            out->recoil_scale = (rs >= 0.1f && rs <= 3.0f && rs == rs) ? rs : 1.0f;
        } else {
            out->recoil_scale = 1.0f;
        }
        const float gkp = *reinterpret_cast<const float*>(cl + kClGunKickAngles);
        const float gky = *reinterpret_cast<const float*>(cl + kClGunKickAngles + 4u);
        out->gun_kick_pitch = (gkp == gkp && gkp > -45.0f && gkp < 45.0f) ? gkp : 0.0f;
        out->gun_kick_yaw = (gky == gky && gky > -45.0f && gky < 45.0f) ? gky : 0.0f;
        out->flinch_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kClDamageTime);
        const float fr = *reinterpret_cast<const float*>(cl + kClDamageRoll);
        const float fp = *reinterpret_cast<const float*>(cl + kClDamagePitch);
        out->flinch_roll = (fr == fr && fr > -90.0f && fr < 90.0f) ? fr : 0.0f;
        out->flinch_pitch = (fp == fp && fp > -90.0f && fp < 90.0f) ? fp : 0.0f;
        const float vks = *reinterpret_cast<const float*>(cl + kClViewKickScale);
        out->flinch_view_kick_scale = (vks == vks && vks >= 0.1f && vks <= 2.0f) ? vks : 1.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out = EngineSnap{};
        return false;
    }
}

struct WeapReloadPod {
    int clip_size = 0;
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
};

float seh_read_perk_reload_mult() {
    float mult = 0.5f;
    __try {
        const auto dvar_ptr = *reinterpret_cast<const std::uintptr_t*>(kDvarPerkReloadMultPtr);
        if (dvar_ptr) {
            const float v = *reinterpret_cast<const float*>(dvar_ptr + 0x0Cu);
            if (v == v && v >= 0.05f && v <= 1.0f) mult = v;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
    }
    return mult;
}

bool seh_read_weapon_def(std::uint32_t weapon_id, bool is_alt, int* out_firetype, int* out_wclass,
                         char out_name[96], WeapReloadPod* out_rel = nullptr) {
    *out_firetype = 0;
    *out_wclass = 0;
    out_name[0] = '\0';
    if (out_rel) *out_rel = WeapReloadPod{};
    const std::uint32_t idx = weapon_id & 0xFFu;
    if (idx == 0u) return false;
    __try {
        std::uint32_t eff_idx = idx;
        const auto base_wcd = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + idx * 4u);
        if (is_alt && base_wcd) {
            const char* bnm = *reinterpret_cast<const char* const*>(base_wcd);
            if (!bnm || !(bnm[0] == 'i' && bnm[1] == 'w' && bnm[2] == '5' && bnm[3] == '_')) {
                const std::uint32_t alt_w = *reinterpret_cast<const std::uint32_t*>(base_wcd + kWcdAltWeaponIdx);
                if ((alt_w & 0xFFu) != 0u) eff_idx = alt_w & 0xFFu;
            }
        }
        const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + eff_idx * 4u);
        const auto wd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + eff_idx * 4u);
        if (!wd_ptr) return false;
        *out_firetype = *reinterpret_cast<const int*>(wd_ptr + kWdFireType);
        *out_wclass = *reinterpret_cast<const int*>(wd_ptr + kWdWeapClass);
        if (out_rel) {
            auto clamp_ms = [](std::int32_t v, std::int32_t fb) -> std::int32_t {
                return (v > 0 && v <= 30000) ? v : fb;
            };
            const std::int32_t r_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadTimeMs), 2400);
            const std::int32_t re_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadEmptyMs), r_ms);
            const std::int32_t rs_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadStartMs), 500);
            const std::int32_t rnd_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadEndMs), 400);
            out_rel->reload_ms = r_ms;
            out_rel->empty_reload_ms = re_ms;
            out_rel->reload_start_ms = rs_ms;
            out_rel->reload_end_ms = rnd_ms;
            out_rel->dual_reload_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualReloadMs), r_ms);
            out_rel->dual_empty_reload_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualEmptyMs), re_ms);
            out_rel->dual_reload_start_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualStartMs), rs_ms);
            out_rel->dual_reload_end_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualEndMs), rnd_ms);
            out_rel->can_fast_reload = (*reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdAllowFastRel) != 0u);
            out_rel->segmented_reload = (*reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdSegmentedRel) != 0u);
            if (wcd_ptr) {
                const int cs = *reinterpret_cast<const std::int32_t*>(wcd_ptr + kWcdClipSize);
                if (cs > 0 && cs <= 500) out_rel->clip_size = cs;
            }
        }
        if (wcd_ptr) {
            const char* nm = *reinterpret_cast<const char* const*>(wcd_ptr);
            if (nm) {
                for (int i = 0; i < 95 && nm[i]; ++i) out_name[i] = nm[i];
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
}

float wd_num_f(const botnav::weapondata::Num& n) {
    return n.integer ? static_cast<float>(n.i) : n.f;
}

const WeapMetaCache& resolve_weap_meta(int bot_ent, std::uint32_t weapon_id, bool is_alt) {
    auto& c = g_weap_cache[bot_ent];
    if (c.valid && c.wid == weapon_id && c.is_alt == is_alt) return c;
    c = WeapMetaCache{};
    c.wid = weapon_id;
    c.is_alt = is_alt;
    c.valid = true;

    int firetype = 0, wclass = 0;
    char name[96] = {};
    WeapReloadPod rpod{};
    if (seh_read_weapon_def(weapon_id, is_alt, &firetype, &wclass, name, &rpod)) {
        c.clip_size = rpod.clip_size;
        c.reload_ms = rpod.reload_ms;
        c.empty_reload_ms = rpod.empty_reload_ms;
        c.reload_start_ms = rpod.reload_start_ms;
        c.reload_end_ms = rpod.reload_end_ms;
        c.dual_reload_ms = rpod.dual_reload_ms;
        c.dual_empty_reload_ms = rpod.dual_empty_reload_ms;
        c.dual_reload_start_ms = rpod.dual_reload_start_ms;
        c.dual_reload_end_ms = rpod.dual_reload_end_ms;
        c.can_fast_reload = rpod.can_fast_reload;
        c.segmented_reload = rpod.segmented_reload;
        c.is_full_auto = (firetype == 0);
        c.is_burst = (firetype >= 2 && firetype <= 4);
        c.is_sniper = (wclass == 1);
        c.is_mg = (wclass == 2);
        c.weap_class = wclass;
        c.is_shotgun = (wclass == 4);
        const bool is_proj_gl = botbody::is_projectile_gl_weapon(wclass, name);
        c.is_launcher = (wclass == 7) || is_proj_gl;
        c.is_javelin = (std::strstr(name, "javelin") != nullptr);
        c.is_stinger = (std::strstr(name, "stinger") != nullptr);
        c.is_offensive_launcher = c.is_launcher && !c.is_javelin && !c.is_stinger;
        c.is_arcing_gl = is_proj_gl;
        if (is_proj_gl) c.is_full_auto = false;
        c.is_riotshield = (std::strstr(name, "riotshield") != nullptr);
        c.is_c4death = (std::strstr(name, "c4death") != nullptr);
        c.has_hybrid_optic = (std::strstr(name, "hybrid") != nullptr);
        c.has_varzoom = (std::strstr(name, "vzscope") != nullptr || std::strstr(name, "varzoom") != nullptr);
        std::memcpy(c.name, name, sizeof(c.name));
        const bool pump_or_bolt_name =
            (std::strstr(name, "msr") != nullptr || std::strstr(name, "l96") != nullptr ||
             std::strstr(name, "spas12") != nullptr || std::strstr(name, "1887") != nullptr ||
             std::strstr(name, "ksg") != nullptr || std::strstr(name, "ks23") != nullptr);
        c.is_shell_reload = c.is_shotgun && (std::strstr(name, "spas12") != nullptr ||
                                             std::strstr(name, "1887") != nullptr ||
                                             std::strstr(name, "ksg") != nullptr ||
                                             std::strstr(name, "ks23") != nullptr ||
                                             std::strstr(name, "striker") != nullptr);
        c.is_bolt_action = (firetype == 1 && (pump_or_bolt_name || (c.is_sniper && std::strstr(name, "barrett") == nullptr &&
                            std::strstr(name, "dragunov") == nullptr && std::strstr(name, "rsass") == nullptr &&
                            std::strstr(name, "as50") == nullptr)));

        // Lookup Weapon Lab calibration row (bot_cal_row: [0]=range, [1]=hip, ..., [8]=reach, [9..15]=recoil curve)
        if (wdglue::g_ok && name[0]) {
            for (const auto& row : wdglue::g_table.rows) {
                if (!row.name.empty() && std::strstr(name, row.name.c_str()) != nullptr && row.v.size() >= 9u) {
                    const float rg = wd_num_f(row.v[0]);
                    const float hp = wd_num_f(row.v[1]);
                    const float rc = wd_num_f(row.v[8]);
                    if (rg > 0.05f && rg < 10.0f) c.cal_range = rg;
                    if (hp > 0.05f && hp < 10.0f) c.cal_hip = hp;
                    if (rc > 0.05f && rc < 10.0f) c.cal_reach = rc;
                    if (row.v.size() >= 7u) {
                        const float rf = wd_num_f(row.v[6]);
                        if (rf > 0.05f && rf < 10.0f) c.cal_refill = rf;
                    }
                    break;
                }
            }
        }
    }
    return c;
}

// SEH helper: checks if the bot carries any viable non-offhand combat secondary
// (rifle/sniper/mg/smg/shotgun/pistol; excludes launchers/riotshields/offhands/items) with clip + stock > 0,
// and optionally checks whether any viable secondary has meaningfully longer GunReachCache reach (> cur_reach_u + 150 u).
bool seh_has_viable_secondary(std::uintptr_t cl, std::uint32_t cur_wid,
                              float cur_reach_u = 0.0f, bool* out_longer_reach = nullptr) {
    if (out_longer_reach) *out_longer_reach = false;
    if (!g_ready || !cl) return false;
    const std::uint32_t cur_idx = cur_wid & 0xFFu;
    std::uint32_t sec_wids[4] = {};
    int sec_count = 0;
    __try {
        for (int i = 0; i < kPsWeapSlots; ++i) {
            const std::uint32_t wid = *reinterpret_cast<const std::uint32_t*>(
                cl + kPsWeapsEquipped + static_cast<std::uintptr_t>(i) * 4u);
            const std::uint32_t idx = wid & 0xFFu;
            if (idx == 0u || idx == cur_idx) continue;
            const auto wd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + idx * 4u);
            if (!wd_ptr) continue;
            if (*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdOffhandClass) != 0) continue;
            const int wclass = *reinterpret_cast<const int*>(wd_ptr + kWdWeapClass);
            // 0=rifle, 1=sniper, 2=mg, 3=smg, 4=spread, 5=pistol (excludes 6=grenade, 7=rocketlauncher, 8=turret, 9=non-player, 10=item/riotshield)
            if (wclass < 0 || wclass > 5) continue;
            const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + idx * 4u);
            if (wcd_ptr) {
                const char* nm = *reinterpret_cast<const char* const*>(wcd_ptr);
                if (nm && std::strstr(nm, "riotshield") != nullptr) continue;
            }
            const std::uint32_t sk_clip = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedClipKey);
            const std::uint32_t sk_stock = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedStockKey);
            const std::uint32_t clip_key = (sk_clip != 0u) ? sk_clip : wid;
            const std::uint32_t stock_key = (sk_stock != 0u) ? sk_stock : wid;
            bool has_ammo = false;
            int total_ammo = 0;
            for (int k = 0; k < kPsAmmoClipSlots; ++k) {
                const std::uintptr_t row = cl + kPsAmmoClipBase + static_cast<std::uintptr_t>(k) * 12u;
                const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                if (rw == 0u) continue;
                if (rw == clip_key || rw == wid || (rw & 0xFFu) == idx) {
                    const int r_cnt = *reinterpret_cast<const int*>(row + 4u);
                    const int l_cnt = *reinterpret_cast<const int*>(row + 8u);
                    if (r_cnt > 0) total_ammo += r_cnt;
                    if (l_cnt > 0) total_ammo += l_cnt;
                    if (rw == clip_key) break;
                }
            }
            if (total_ammo > 0) {
                has_ammo = true;
            } else {
                for (int k = 0; k < kPsAmmoStockSlots; ++k) {
                    const std::uintptr_t row = cl + kPsAmmoStockBase + static_cast<std::uintptr_t>(k) * 8u;
                    const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                    if (rw == 0u) continue;
                    if (rw == stock_key || rw == wid || (rw & 0xFFu) == idx) {
                        const int cnt = *reinterpret_cast<const int*>(row + 4u);
                        if (cnt > 0) { has_ammo = true; break; }
                        if (rw == stock_key) break;
                    }
                }
            }
            if (has_ammo) {
                if (!out_longer_reach) return true;
                if (sec_count < 4) sec_wids[sec_count++] = wid;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
    if (sec_count <= 0) return false;
    if (out_longer_reach && cur_reach_u > 100.0f) {
        const botnav::weapondata::Table* wdt = wdglue::g_ok ? &wdglue::g_table : nullptr;
        for (int k = 0; k < sec_count; ++k) {
            const auto sec_opt = weapoptics::resolve_live(cl, sec_wids[k], false, &g_seh_faults, false);
            const float sec_reach = g_gun_reach_cache.range_for_optic(wdt, sec_opt);
            if (sec_reach > cur_reach_u + 150.0f) {
                *out_longer_reach = true;
                break;
            }
        }
    }
    return true;
}

// Track 2D.2 SEH helper: reads visible target's reloading & firing-at-me combat state from playerState_s.
void seh_read_target_combat_state(int target_ent, const botbody::Vec3f& bot_eye, int now_ms,
                                  bool* out_reloading, bool* out_firing_at_me) {
    *out_reloading = false;
    *out_firing_at_me = false;
    if (!g_ready || target_ent < 0 || target_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    __try {
        const std::uintptr_t ent = kGEntitiesBase + static_cast<std::uintptr_t>(target_ent) * kGEntityStride;
        if (*reinterpret_cast<const std::uint8_t*>(ent + kEntInuse) == 0u) return;
        const std::uint32_t cl32 = *reinterpret_cast<const std::uint32_t*>(ent + kEntClient);
        if (!cl32) return;
        const std::uintptr_t cl = static_cast<std::uintptr_t>(cl32);

        const int ws_r = *reinterpret_cast<const int*>(cl + kPsWeaponStateR);
        const int ws_l = *reinterpret_cast<const int*>(cl + kPsWeaponStateL);
        const std::uint32_t wflags = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeaponFlags);
        const std::uint32_t eflags = *reinterpret_cast<const std::uint32_t*>(cl + kPsEFlags);

        *out_reloading = (ws_r >= 7 && ws_r <= 12) || (ws_l >= 7 && ws_l <= 12) || ((wflags & 0x1u) != 0u);

        const bool recent_fire = (ws_r == 5 || ws_l == 5 || ((eflags & 0x40u) != 0u) ||
                                  (now_ms >= g_last_unsilenced_fire_ms[target_ent] &&
                                   (now_ms - g_last_unsilenced_fire_ms[target_ent]) <= 350));
        if (recent_fire) {
            const float tx = *reinterpret_cast<const float*>(cl + kPsOrigin);
            const float ty = *reinterpret_cast<const float*>(cl + kPsOrigin + 4u);
            const float tz = *reinterpret_cast<const float*>(cl + kPsOrigin + 8u);
            const float tvh = *reinterpret_cast<const float*>(cl + kPsViewHeight);
            const float tp = *reinterpret_cast<const float*>(cl + kPsViewAngles) * fastmove::kDeg2Rad;
            const float tyaw = *reinterpret_cast<const float*>(cl + kPsViewAngles + 4u) * fastmove::kDeg2Rad;
            const float cp = std::cosf(tp);
            const float fx = cp * std::cosf(tyaw);
            const float fy = cp * std::sinf(tyaw);
            const float fz = -std::sinf(tp);
            const float dx = bot_eye.x - tx;
            const float dy = bot_eye.y - ty;
            const float dz = bot_eye.z - (tz + (tvh > 5.0f ? tvh : 60.0f));
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > 1.0f) {
                const float inv_d = 1.0f / std::sqrtf(d2);
                const float aim_dot = (dx * fx + dy * fy + dz * fz) * inv_d;
                if (aim_dot >= 0.80f) {
                    *out_firing_at_me = true;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out_reloading = false;
        *out_firing_at_me = false;
    }
}

// 50 ms Friendly-Fire check (zero traces at 3 ms!): geometric capsule test against live teammates
bool cb_friendly_in_line(const botbody::Vec3f& eye, const botbody::Vec3f& end_pt,
                         int bot_ent, void* user) {
    (void)user;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return false;
    const auto& self_snap = eyesg::g_eyes.snap(bot_ent);
    if (!self_snap.active || self_snap.team == 0) return false;

    const float dx = end_pt.x - eye.x;
    const float dy = end_pt.y - eye.y;
    const float dz = end_pt.z - eye.z;
    const float seg_len_sq = dx * dx + dy * dy + dz * dz;
    if (!(seg_len_sq > 1.0f)) return false;
    const float inv_len_sq = 1.0f / seg_len_sq;

    constexpr float kFriendlyRadiusSq = 18.0f * 18.0f;
    for (int i = 0; i < static_cast<int>(botbody::kBotBodyMaxSlots); ++i) {
        if (i == bot_ent) continue;
        const auto& tm = eyesg::g_eyes.snap(i);
        if (!tm.active || !tm.alive || tm.team != self_snap.team) continue;
        // Project teammate torso midpoint onto muzzle segment (0 < t < 1)
        const float tx = tm.origin.x;
        const float ty = tm.origin.y;
        const float tz = tm.origin.z + 36.0f;
        const float t = ((tx - eye.x) * dx + (ty - eye.y) * dy + (tz - eye.z) * dz) * inv_len_sq;
        if (t <= 0.02f || t >= 0.98f) continue;
        const float px = eye.x + dx * t;
        const float py = eye.y + dy * t;
        const float pz = eye.z + dz * t;
        const float dxy_sq = (px - tx) * (px - tx) + (py - ty) * (py - ty);
        if (dxy_sq <= kFriendlyRadiusSq && pz >= tm.origin.z - 4.0f && pz <= tm.origin.z + 72.0f) {
            return true;
        }
    }
    return false;
}

// 50 ms Launcher self-blast guard (200 ms throttled inside BodyPlanner, zero traces at 3 ms!)
float cb_launcher_hit_dist(const botbody::Vec3f& eye, const botbody::Vec3f& target_pt,
                           int bot_ent, void* user) {
    (void)user;
    const float dx = target_pt.x - eye.x;
    const float dy = target_pt.y - eye.y;
    const float dz = target_pt.z - eye.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(dist > 1.0f)) return 0.0f;
    const Vec3 a{eye.x, eye.y, eye.z};
    const Vec3 b{target_pt.x, target_pt.y, target_pt.z};
    const sightg::Bullet tr = sightg::bullet(a, b, bot_ent, sightg::kBulletMask);
    return tr.fraction * dist;
}

// Anti-wall-stare clearance check: requires >= 85% clear sightline up to 120 u
// in front of eye so Tier 4 belief_preaim & Brain soft overrides never stare straight into walls.
bool is_look_clear_of_wall(const botbody::Vec3f& eye, const botbody::Vec3f& cand, int bot_ent) {
    const float dx = cand.x - eye.x;
    const float dy = cand.y - eye.y;
    const float dz = cand.z - eye.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(dist >= 24.0f)) return false;
    const float probe_dist = (dist < 120.0f) ? dist : 120.0f;
    const float inv = probe_dist / dist;
    const Vec3 a{eye.x, eye.y, eye.z};
    const Vec3 b{eye.x + dx * inv, eye.y + dy * inv, eye.z + dz * inv};
    const sightg::Bullet tr = sightg::bullet(a, b, bot_ent, sightg::kBulletMask);
    if (tr.surface && std::strcmp(tr.surface, "fault") == 0) return false;
    return tr.fraction >= 0.85f;
}

// Polish A + Step 3 + Native Offhands: accumulate live executor telemetry before slot_gen reset.
void accum_slot_telemetry(int ent) {
    if (ent < 0 || ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    botbody::BotBodySlot* sl = slot_ptr(ent);
    if (!sl) return;
    __try {
        const std::uint32_t agen = sl->applied_slot_gen;
        if (agen != 0u && agen != g_accum_slot_gen[ent]) {
            g_accum_db_holds += sl->aim_state.deadband_holds;
            for (std::uint32_t t = 0; t < botbody::VIEW_TIER_COUNT; ++t) {
                g_accum_tier_tot[t] += sl->aim_state.view_tier_counts[t];
            }
            g_accum_pulses_exec += sl->btn_state.pulses_fired;
            g_accum_melee_exec += sl->btn_state.melee_pulses_fired;
            g_accum_vk_shots += sl->recoil_state.total_shots_fired;
            g_accum_oh_throws += sl->offhand_exec.throws_released;
            g_accum_oh_dumps += sl->offhand_exec.emergency_dumps;
            g_accum_oh_s21 += sl->offhand_exec.state21_blocks;
            g_accum_slot_gen[ent] = agen;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
    }
}

void read_total_exec_telemetry(std::uint64_t* out_db, std::uint64_t out_tiers[botbody::VIEW_TIER_COUNT],
                               std::uint64_t* out_epulse, std::uint64_t* out_emelee,
                               std::uint64_t* out_vk_shots) {
    *out_db = g_accum_db_holds;
    for (std::uint32_t t = 0; t < botbody::VIEW_TIER_COUNT; ++t) out_tiers[t] = g_accum_tier_tot[t];
    *out_epulse = g_accum_pulses_exec;
    *out_emelee = g_accum_melee_exec;
    *out_vk_shots = g_accum_vk_shots;
    botbody::BotBodyApiV5* api = resolve_api();
    const botbody::BotBodySlot* arr = api ? api->slots : g_local_slots;
    if (arr) {
        __try {
            for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
                const std::uint32_t agen = arr[i].applied_slot_gen;
                if (agen != 0u && agen != g_accum_slot_gen[i]) {
                    *out_db += arr[i].aim_state.deadband_holds;
                    for (std::uint32_t t = 0; t < botbody::VIEW_TIER_COUNT; ++t) {
                        out_tiers[t] += arr[i].aim_state.view_tier_counts[t];
                    }
                    *out_epulse += arr[i].btn_state.pulses_fired;
                    *out_emelee += arr[i].btn_state.melee_pulses_fired;
                    *out_vk_shots += arr[i].recoil_state.total_shots_fired;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&g_seh_faults);
        }
    }
}

void read_total_offhand_exec_telemetry(std::uint64_t* out_throws, std::uint64_t* out_dumps,
                                       std::uint64_t* out_s21) {
    *out_throws = g_accum_oh_throws;
    *out_dumps = g_accum_oh_dumps;
    *out_s21 = g_accum_oh_s21;
    botbody::BotBodyApiV5* api = resolve_api();
    const botbody::BotBodySlot* arr = api ? api->slots : g_local_slots;
    if (arr) {
        __try {
            for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
                const std::uint32_t agen = arr[i].applied_slot_gen;
                if (agen != 0u && agen != g_accum_slot_gen[i]) {
                    *out_throws += arr[i].offhand_exec.throws_released;
                    *out_dumps += arr[i].offhand_exec.emergency_dumps;
                    *out_s21 += arr[i].offhand_exec.state21_blocks;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&g_offhand_seh);
        }
    }
}

// ------------------------------------------------ Stage 4B Native Corridor Callbacks
struct CorridorCallCtx {
    int now_ms = 0;
    int health = 100;
    int team = 0;
    bool on_ground = true;
    bool on_ladder = false;
    bool wedged_off_ground = false;
    bool mate_detour_exempt = false;
    int occupied_land_mate_ent = -1;
    botbody::Vec3f occupied_land_pos{};
    std::uint32_t goal_seq = 0u;   // the goal this corridor step is for
    bool in_fight = false;         // it has a target. Only the route-opportunity count uses this
    // Only for the black box. While it's off, nothing writes these, and end stays null.
    bool box = false, stuck = false;        // it records this step, and the stuck log does
    boxg::PlanEnd* end = nullptr;           // how the route planner ended
    bool decode_put_off = false;            // a stored jump was put off by its time limit, and...
    std::int64_t decode_us = 0;             // ...how much of that time was used up
    bool has_next = false;                  // the route's last answer in this step
    botcorridor::NextStep next{};
};

botcorridor::RoutePlanResult cb_corridor_plan_route(
    int bot_ent, const botcorridor::Vec3f& start, const botcorridor::Vec3f& goal,
    const std::uint32_t* avoid_links, std::uint32_t avoid_count,
    std::int32_t health, void* user) {
    botcorridor::RoutePlanResult res{};
    if (!polyg::pg_loaded || bot_ent < 0 || bot_ent >= polyg::kSlots) return res;
    const auto* ctx = static_cast<const CorridorCallCtx*>(user);
    const bool on_ground = ctx ? ctx->on_ground : true;
    const bool on_ladder = ctx ? ctx->on_ladder : false;
    const bool wedged_off_ground = ctx ? ctx->wedged_off_ground : false;
    const auto ended = [ctx](botbox::RouteEnd how, bool searched = false) {
        if (ctx && ctx->end) *ctx->end = boxg::PlanEnd{how, searched};
    };

    // Project start onto floor (24 u default, matching _bot_nav_poly.gsc:219; defer while airborne)
    botnav::poly::Projection pf = polyg::pg_poly.project(
        botnav::poly::V3{start.x, start.y, start.z}, 24.0);
    if (!pf.ok) {
        if (!on_ground && !on_ladder && !wedged_off_ground) {
            ended(botbox::RouteEnd::kAirborne);
            res.deferred = true;
            return res;
        }
        pf = polyg::pg_poly.project(botnav::poly::V3{start.x, start.y, start.z}, 48.0);
        if (!pf.ok && (on_ground || wedged_off_ground)) {
            // Multi-story-safe downward-only fallback snap (0 < pos.z - c.z <= 56 u, r <= 32 u):
            // rescues bots standing on +34 u Care Package crates / dynamic props or wedged on steep slopes.
            pf = polyg::pg_poly.project_down_fallback(botnav::poly::V3{start.x, start.y, start.z}, 32.0, 56.0);
        }
        if (!pf.ok) {
            ended(botbox::RouteEnd::kNoFloorStart);
            return res;
        }
    }

    // Project goal onto floor (matching _bot_nav_poly.gsc goal_floor: dz 0, 24, 48, 72, 96 u;
    //  retry r=64.0 across kGoalDrops for tall/offset triggers like HQ radio boxes).
    botnav::poly::Projection pg{};
    constexpr float kGoalDrops[5] = {0.0f, 24.0f, 48.0f, 72.0f, 96.0f};
    for (int i = 0; i < 5; ++i) {
        pg = polyg::pg_poly.project(
            botnav::poly::V3{goal.x, goal.y, goal.z - kGoalDrops[i]}, 24.0);
        if (pg.ok) break;
    }
    if (!pg.ok) {
        for (int i = 0; i < 5; ++i) {
            pg = polyg::pg_poly.project(
                botnav::poly::V3{goal.x, goal.y, goal.z - kGoalDrops[i]}, 64.0);
            if (pg.ok) break;
        }
        if (!pg.ok) {
            ended(botbox::RouteEnd::kNoFloorGoal);
            return res;
        }
    }

    polyg::budget_tick();
    if (!polyg::pg_budget.allow()) {
        ended(botbox::RouteEnd::kPutOffTime);
        polyg::pg_budget.defer();
        res.deferred = true;
        return res;
    }

    // R8 Fix 2 (_bot_nav_poly.gsc:283-288): health-15 HP safety cap (255 -> strictly 0 HP) + forbid prone-only (32)
    int cap = static_cast<int>(health) - 15;
    if (cap <= 0) cap = 255;
    else if (cap > 99) cap = 99;
    const std::uint32_t opts = (static_cast<std::uint32_t>(cap) << 8) | 32u;

    std::vector<std::uint32_t> avoid;
    if (avoid_links && avoid_count > 0u) {
        const std::size_t nlinks = polyg::pg_poly.f.links.size();
        const std::uint32_t cnt = (avoid_count > 8u) ? 8u : avoid_count;
        avoid.reserve(cnt);
        for (std::uint32_t i = 0; i < cnt; ++i) {
            if (avoid_links[i] < nlinks) avoid.push_back(avoid_links[i]);
        }
    }

    botnav::poly::SpeedCap scap{};
    double cw = 0.0, cs = 0.0;
    if (read_client_speed_cap(bot_ent, &cw, &cs)) {
        scap.max_walk = cw;
        scap.max_sprint = cs;
    }

    const long long t0 = micros();
    polyg::Slot& ps = polyg::pg_slot[bot_ent];
    const botnav::poly::V3 from_pt = polyg::pg_poly.cell_point(pf.cell);
    const botnav::poly::V3 to_pt = polyg::pg_poly.cell_point(pg.cell);
    // Route split: area costs steer this bot onto its own way. They never bar an
    // area, so every goal stays reachable. Only for the goal the plan ends at: a goal the body set itself (a melee
    // rush, say) keeps today's route.
    const botroute::Plan& plan = trace_brain_route_plan(bot_ent);
    const bool split = plan.steer && plan.n >= 1u && trace_brain_is_active() &&
                       beliefg::zone_of_pos(goal.x, goal.y, goal.z) == plan.zones[plan.n - 1u];
    const std::int32_t nf_now = level_time();
    const bool nf_avoid = (g_no_fit_avoid[bot_ent].until_ms > nf_now) &&
                          (g_no_fit_avoid[bot_ent].area != pf.area) &&
                          (g_no_fit_avoid[bot_ent].area != pg.area);
    const std::uint32_t nf_area = g_no_fit_avoid[bot_ent].area;
    const bool ws_active = g_walk_stall_avoid.has_active(true, bot_ent, nf_now);
    const bool md_active = g_mate_detour.has_active(true, bot_ent, nf_now);
    botskyshadow::RouteThreat sky_threat{};
    const bool sky_route_active = g_sky_shadow_on && bsk1g::g_bsk1.loaded() &&
                                  g_sky_route_threats.active_for(bot_ent, nf_now, sky_threat);
    // Tactical Positioning v2 (permanent core ON): single-pass admissible belief-exposure penalty
    // composed additively with route_split & go_around no_fit detour (zero runtime traces).
    const int cov_bctx = (beliefg::g_belief.loaded() && btzg::g_btz.loaded())
                             ? beliefg::g_belief.context_for_ent(bot_ent)
                             : -1;
    const float* cov_evis = (cov_bctx >= 0) ? beliefg::g_belief.exposure_array(cov_bctx, nf_now) : nullptr;
    const std::uint32_t cov_z_cnt = cov_evis ? beliefg::g_belief.zone_count() : 0u;
    const bool cov_urgent = (ctx && ctx->in_fight) || trace_brain_goal_is_urgent(bot_ent);
    const bottact::CovRole cov_role = static_cast<bottact::CovRole>(trace_brain_role_of(bot_ent));
    const bottact::SkillTactDials tact_dials = tact_dials_for_bot(bot_ent);
    const int cov_skill = cov_evis ? tact_dials.covpath : 0;
    const bool cov_active = (cov_evis != nullptr) && (cov_z_cnt > 0u) && !cov_urgent && (cov_skill > 0);

    // Tactical Positioning v2 (permanent core ON): occluded-side column routing + static Pass-2 L-corner swings.
    struct CornerPortalCtx {
        const botbtc1::Btc1Store* btc1 = nullptr;
        botnav::poly::V3 threat{};
        double exposed_s = 0.0;
    } corner_pctx{};
    botnav::poly::Planner::PortalExtra corner_pextra{};
    botnav::poly::Planner::CornerSwingSpec corner_swing{};
    if (!cov_urgent && cov_bctx >= 0 && tact_dials.corners > 0) {
        // Fair threat point T: fresh admitted sighting (<= 5 s) OR top believed enemy zone opening (within 1000 u).
        bool have_t = false;
        botnav::poly::V3 t_pt{};
        std::array<botcovroute::Sighting, botnav::belief::kMaxEnts> csights{};
        std::size_t csn = 0u;
        const auto cov_filter = make_callout_filter_for_bot(
            bot_ent,
            botbody::Vec3f{static_cast<float>(from_pt.x), static_cast<float>(from_pt.y), static_cast<float>(from_pt.z)},
            nf_now);
        for (int e = 0; e < botnav::belief::kMaxEnts; ++e) {
            const auto sq = beliefg::g_belief.last_sighting(cov_bctx, e, &cov_filter);
            if (!sq.ok) continue;
            csights[csn++] = botcovroute::Sighting{true, botnav::poly::V3{sq.feet.x, sq.feet.y, sq.feet.z}, sq.seen_ms};
        }
        botnav::poly::V3 t_eye{};
        if (botcovroute::pick_fresh_threat_eye(from_pt, to_pt, nf_now, csights.data(), csn, t_eye)) {
            const double d2s = (t_eye.x - from_pt.x) * (t_eye.x - from_pt.x) + (t_eye.y - from_pt.y) * (t_eye.y - from_pt.y);
            const double d2g = (t_eye.x - to_pt.x) * (t_eye.x - to_pt.x) + (t_eye.y - to_pt.y) * (t_eye.y - to_pt.y);
            if (d2s <= 1200.0 * 1200.0 || d2g <= 1200.0 * 1200.0) {
                t_pt = t_eye;
                have_t = true;
            }
        }
        if (!have_t) {
            const std::uint32_t Z = btzg::g_btz.zone_count();
            const std::uint8_t my_z = btzg::g_btz.zone_of_area(pf.area);
            float best_e = 0.25f;
            std::uint8_t best_tz = botnav::belief::kNoZone;
            for (std::uint32_t zi = 0u; zi < Z; ++zi) {
                if (zi == my_z) continue;
                const float ez = beliefg::g_belief.expected_enemies(cov_bctx, static_cast<std::uint8_t>(zi));
                if (ez <= best_e) continue;
                const auto* zd = btzg::g_btz.zone(static_cast<std::uint8_t>(zi));
                if (!zd) continue;
                const double dx = static_cast<double>(zd->center[0]) - from_pt.x;
                const double dy = static_cast<double>(zd->center[1]) - from_pt.y;
                if (dx * dx + dy * dy <= 1000.0 * 1000.0) {
                    best_e = ez;
                    best_tz = static_cast<std::uint8_t>(zi);
                }
            }
            if (best_tz < Z) {
                botfire::V3 op{};
                if (my_z < Z && botopening::opening_of(btzg::g_btz, best_tz, my_z, op)) {
                    t_pt = botnav::poly::V3{op.x, op.y, op.z};
                    have_t = true;
                } else if (const auto* zd = btzg::g_btz.zone(best_tz)) {
                    t_pt = botnav::poly::V3{zd->center[0], zd->center[1], zd->center[2]};
                    have_t = true;
                }
            }
        }
        if (have_t) {
            const double sk_w = static_cast<double>(std::clamp(tact_dials.corners, 0, 100)) * 0.01;
            const double role_scale = (cov_role == bottact::CovRole::kPress) ? 0.65 : 1.0;
            if (btc1g::g_btc1.loaded() && !btc1g::g_btc1.portal_masks().empty()) {
                corner_pctx.btc1 = &btc1g::g_btc1;
                corner_pctx.threat = t_pt;
                // Gentle column-side tie-break (~0.15-0.30 s at high skill; cov_extra_s handles open-field exposure).
                corner_pctx.exposed_s = (0.15 + 0.15 * sk_w) * sk_w * role_scale;
                corner_pextra.user = &corner_pctx;
                corner_pextra.fn = [](std::uint32_t portal_idx, const botnav::poly::V3& node_pt,
                                      bool left_side, void* user) noexcept -> double {
                    const auto* pc = static_cast<const CornerPortalCtx*>(user);
                    if (!pc || !pc->btc1 || !(pc->exposed_s > 0.0)) return 0.0;
                    // Fast-skip open-field (zero_both) and symmetric (ml == mr) portals in O(1) with 0 atan2:
                    // avoids flat per-portal subdivision blowup on 38k-portal maps like mp_derail.
                    const botbtc1::PortalMask pm = pc->btc1->portal_mask(portal_idx);
                    if (pm.mask_left_16 == pm.mask_right_16) return 0.0;
                    const double dx = pc->threat.x - node_pt.x;
                    const double dy = pc->threat.y - node_pt.y;
                    if (dx * dx + dy * dy > 500.0 * 500.0) return 0.0;
                    const std::uint8_t sec = botnav::poly::Planner::dir_sector_16(node_pt, pc->threat);
                    const std::uint16_t mask = static_cast<std::uint16_t>(1u << sec);
                    const bool this_sheltered = ((left_side ? pm.mask_left_16 : pm.mask_right_16) & mask) != 0u;
                    const bool other_sheltered = ((left_side ? pm.mask_right_16 : pm.mask_left_16) & mask) != 0u;
                    return (!this_sheltered && other_sheltered) ? pc->exposed_s : 0.0;
                };
            }
            const double d_start = std::hypot(t_pt.x - from_pt.x, t_pt.y - from_pt.y);
            const double d_goal = std::hypot(t_pt.x - to_pt.x, t_pt.y - to_pt.y);
            const bool retreating = (d_goal > d_start + 120.0);
            corner_swing.mode = retreating ? botnav::poly::Planner::CornerSwingMode::kHugNarrow
                                           : botnav::poly::Planner::CornerSwingMode::kSwingWide;
            corner_swing.has_threat = true;
            corner_swing.threat = t_pt;
            corner_swing.threat_max_dist = 1200.0;
            corner_swing.swing_u = 28.0 + 28.0 * sk_w;
        }
    }

    botstall::ComposedPortalCtx ws_pctx{corner_pextra, &g_walk_stall_avoid, bot_ent, nf_now, ws_active,
                                        &g_mate_detour, md_active};
    const botnav::poly::Planner::PortalExtra ws_pextra =
        (ws_active || md_active) ? botstall::make_composed_portal_extra(ws_pctx) : corner_pextra;
    botskyshadow::SkyPortalCtx sky_pctx{ws_pextra, &bsk1g::g_bsk1, sky_threat, true};
    const botnav::poly::Planner::PortalExtra sky_pextra =
        sky_route_active ? botskyshadow::make_sky_portal_extra(sky_pctx) : ws_pextra;

    // (Entry-Doorway Killboxes + Hot-Window kMantle) & (Teammate kMantle Claim)
    const bool route_urgent = trace_brain_goal_is_urgent(bot_ent);
    const botskill::BotSkillProfile r_sk = active_v32_profile(bot_ent);
    const double gs01 = r_sk.unfair_override
                            ? 1.0
                            : std::clamp(static_cast<double>(r_sk.game_sense) * 0.01, 0.0, 1.0);

    std::array<botnav::belief::EntryKillbox, botnav::belief::kMaxEntryKillboxes> kb_buf{};
    std::size_t kb_n = 0u;
    if (!route_urgent && cov_bctx >= 0 && beliefg::g_belief.loaded()) {
        kb_n = beliefg::g_belief.collect_active_entry_killboxes(cov_bctx, kb_buf.data(), kb_buf.size());
    }

    struct KillboxPortalCtx {
        botnav::poly::Planner::PortalExtra base{};
        const botnav::poly::Planner* poly = nullptr;
        const botnav::belief::EntryKillbox* kbs = nullptr;
        std::size_t kb_n = 0u;
        double gs_scale_s = 0.0;
    } kb_pctx{sky_pextra, &polyg::pg_poly, kb_buf.data(), kb_n, 3.0 + 4.0 * gs01};
    botnav::poly::Planner::PortalExtra final_pextra = sky_pextra;
    if (kb_n > 0u) {
        final_pextra.user = &kb_pctx;
        final_pextra.fn = [](std::uint32_t portal_idx, const botnav::poly::V3& node_pt,
                             bool left_side, void* user) noexcept -> double {
            const auto* c = static_cast<const KillboxPortalCtx*>(user);
            double ex = (c && c->base.fn) ? c->base.fn(portal_idx, node_pt, left_side, c->base.user) : 0.0;
            if (!c || !c->poly || !c->kbs || c->kb_n == 0u) return ex;
            botnav::poly::V3 mp = node_pt;
            if (portal_idx < c->poly->f.portals.size()) {
                const auto& pt = c->poly->f.portals[portal_idx];
                mp = botnav::poly::V3{0.5 * (pt.p.x + pt.q.x), 0.5 * (pt.p.y + pt.q.y), 0.5 * (pt.p.z + pt.q.z)};
            }
            double max_kb_pen = 0.0;
            for (std::size_t i = 0u; i < c->kb_n; ++i) {
                const auto& kb = c->kbs[i];
                if (std::fabs(mp.z - static_cast<double>(kb.portal_pos.z)) > 96.0) continue;
                const double dx = mp.x - static_cast<double>(kb.portal_pos.x);
                const double dy = mp.y - static_cast<double>(kb.portal_pos.y);
                if (dx * dx + dy * dy <= 120.0 * 120.0) {
                    const double w = std::clamp(static_cast<double>(kb.weight), 0.5, 1.5);
                    const double pen = std::clamp(c->gs_scale_s * w, 2.5, 8.0);
                    if (pen > max_kb_pen) max_kb_pen = pen;
                }
            }
            return ex + max_kb_pen;
        };
    }

    // Collect living teammates' active or next-planned kMantle link IDs (route-time claim)
    std::array<std::uint32_t, botbody::kBotBodyMaxSlots * 3u> mate_mantles{};
    std::size_t n_mate_mantles = 0u;
    if (g_teambased && bot_ent >= 0 && bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) {
        const auto& my_es = eyesg::g_eyes.snap(bot_ent);
        const int my_team = my_es.active ? my_es.team : 0;
        if (my_team != 0) {
            for (int o = 0; o < static_cast<int>(botbody::kBotBodyMaxSlots); ++o) {
                if (o == bot_ent) continue;
                const auto& oes = eyesg::g_eyes.snap(o);
                if (!oes.active || !oes.alive || oes.team != my_team) continue;
                const polyg::Slot& ops = polyg::pg_slot[o];
                if (ops.level != polyg::pg_level || !ops.route.found) continue;
                const std::size_t lim = (std::min)(ops.route.targets.size(), ops.route.cursor + 3u);
                for (std::size_t ti = ops.route.cursor; ti < lim; ++ti) {
                    const auto& t = ops.route.targets[ti];
                    if (!t.link || t.stretch >= ops.route.steer.size()) continue;
                    const auto& st = ops.route.steer[t.stretch];
                    if (st.pair >= polyg::pg_poly.pairs.size()) continue;
                    const std::uint32_t lid = polyg::pg_poly.pairs[st.pair].link;
                    if (lid < polyg::pg_poly.f.links.size() &&
                        polyg::pg_poly.f.links[lid].kind == botnav::poly::kMantle) {
                        bool dup = false;
                        for (std::size_t k = 0u; k < n_mate_mantles; ++k) {
                            if (mate_mantles[k] == lid) { dup = true; break; }
                        }
                        if (!dup && n_mate_mantles < mate_mantles.size()) {
                            mate_mantles[n_mate_mantles++] = lid;
                        }
                    }
                }
            }
        }
    }

    // Smooth fall-damage + post-upward-climb cost, hot-window kMantle penalty, and teammate kMantle claim.
    struct RouteLinkCtx {
        const botnav::poly::Planner* poly = nullptr;
        int health = 100;
        bool recent_upward_climb = false;
        bool in_fight = false;
        bool hot_window_on = false;
        double hot_window_pen = 0.0;
        int bctx = -1;
        const float* cov_evis = nullptr;
        std::uint32_t cov_z_cnt = 0u;
        const botnav::belief::EntryKillbox* kbs = nullptr;
        std::size_t kb_n = 0u;
        const std::uint32_t* mate_links = nullptr;
        std::size_t n_mate_links = 0u;
    } link_ctx{};
    link_ctx.poly = &polyg::pg_poly;
    link_ctx.health = health;
    link_ctx.recent_upward_climb = g_corridor.recent_upward_climb(bot_ent, nf_now);
    link_ctx.in_fight = ctx ? ctx->in_fight : false;
    link_ctx.hot_window_on = !route_urgent && cov_bctx >= 0 && btzg::g_btz.loaded() && beliefg::g_belief.loaded();
    link_ctx.hot_window_pen = (r_sk.game_sense >= 40.0f || r_sk.unfair_override)
                                  ? std::max(2.5, 4.5 + 3.0 * gs01)
                                  : (2.5 + 2.0 * gs01);
    link_ctx.bctx = cov_bctx;
    link_ctx.cov_evis = cov_evis;
    link_ctx.cov_z_cnt = cov_z_cnt;
    link_ctx.kbs = kb_buf.data();
    link_ctx.kb_n = kb_n;
    link_ctx.mate_links = mate_mantles.data();
    link_ctx.n_mate_links = n_mate_mantles;

    botnav::poly::Planner::LinkExtra final_lextra{};
    final_lextra.user = &link_ctx;
    final_lextra.fn = [](std::uint32_t link_idx, std::uint8_t link_kind,
                         std::uint32_t to_area, void* user) noexcept -> double {
        const auto* c = static_cast<const RouteLinkCtx*>(user);
        if (!c) return 0.0;
        double pen = 0.0;
        if (c->poly && link_idx < c->poly->f.links.size()) {
            const int dmax = static_cast<int>(c->poly->f.links[link_idx].dmax);
            if (dmax > 0) {
                pen += botnav::poly::fall_damage_link_extra_s(dmax, c->health, c->recent_upward_climb, c->in_fight);
            }
        }
        if (link_kind != botnav::poly::kMantle) return pen;
        if (c->n_mate_links > 0u && c->mate_links) {
            for (std::size_t i = 0u; i < c->n_mate_links; ++i) {
                if (c->mate_links[i] == link_idx) {
                    pen += 6.0;
                    break;
                }
            }
        }
        if (c->hot_window_on) {
            const std::uint8_t tz = btzg::g_btz.zone_of_area(to_area);
            bool hot = false;
            if (tz != botnav::belief::kNoZone) {
                for (std::size_t i = 0u; i < c->kb_n; ++i) {
                    if (c->kbs[i].to_zone == tz) { hot = true; break; }
                }
                if (!hot && c->cov_evis && tz < c->cov_z_cnt && c->cov_evis[tz] >= 0.35f) {
                    hot = true;
                }
                if (!hot && beliefg::g_belief.expected_enemies(c->bctx, tz) >= 0.35f) {
                    hot = true;
                }
            }
            if (hot) pen += c->hot_window_pen;
        }
        return pen;
    };

    std::array<std::uint8_t, botnav::belief::kMaxZones> tdm_ov_mask{};
    const bool tdm_ov_active = cov_active && (cov_z_cnt <= tdm_ov_mask.size()) &&
                               trace_brain_tdm_outdoor_overlook_mask(cov_bctx, nf_now, tdm_ov_mask.data(), cov_z_cnt);

    if (split || nf_avoid || cov_active || ws_active || md_active || sky_route_active) {
        const long long tr = micros();
        ps.route = polyg::pg_poly.route_extra_projected(from_pt, pf, to_pt, pg, avoid, opts, scap, [&](std::uint32_t area) {
            const double cs_area = (split || cov_active) ? botcovroute::cross_s(polyg::pg_poly, area) : 1.0;
            double extra = split ? botroute::area_extra_s(btzg::g_btz, plan, area, cs_area) : 0.0;
            if (nf_avoid && area == nf_area) extra += 12.0;
            if (cov_active) {
                const std::uint8_t az = btzg::g_btz.zone_of_area(area);
                if (az < cov_z_cnt) {
                    const float eff_evis = bottact::effective_cov_evis(
                        cov_evis[az], tdm_ov_active, tdm_ov_mask[az] != 0u);
                    extra += bottact::cov_extra_s(true, cov_role, false, cov_skill, eff_evis, cs_area);
                }
            }
            if (ws_active) {
                extra += g_walk_stall_avoid.area_extra_s(true, bot_ent, nf_now, area, pf.area, pg.area);
            }
            if (md_active) {
                extra += g_mate_detour.area_extra_s(true, bot_ent, nf_now, area, pf.area, pg.area);
            }
            if (sky_route_active) {
                const botskyshadow::Vec3f ac = botskyshadow::area_rep_point(polyg::pg_poly, area);
                extra += botskyshadow::sky_area_extra_s(bsk1g::g_bsk1, true, sky_threat, area, ac, pf.area, pg.area);
            }
            return extra;
        }, final_pextra, corner_swing, final_lextra, /*preserve_soft_on_fallback=*/true);
        if (split) trace_brain_note_route(ps.route.found, micros() - tr);
        if (nf_avoid && ps.route.found) ++g_no_fit_detours;
        if (cov_active && ps.route.found) ++g_tact_covpath_plans;
        if (ws_active && ps.route.found) ++g_walk_stall_detours;
        if (md_active && ps.route.found) ++g_mate_detour_routes;
        if (sky_route_active && ps.route.found) ++g_sky_shadow_routes;
    } else if (final_pextra.fn != nullptr || final_lextra.fn != nullptr ||
               corner_swing.mode != botnav::poly::Planner::CornerSwingMode::kOff) {
        ps.route = polyg::pg_poly.route_projected(from_pt, pf, to_pt, pg, avoid, opts, scap,
                                                  final_pextra, corner_swing, final_lextra,
                                                  /*preserve_soft_on_fallback=*/true);
    } else {
        ps.route = polyg::pg_poly.route_projected(from_pt, pf, to_pt, pg, avoid, opts, scap);
    }
    if (ps.route.found) ++g_tact_route_gen[bot_ent];
    ps.level = polyg::pg_level;
    const long long us = micros() - t0;
    polyg::pg_budget.spent(us);
    ++polyg::pg_routes;
    polyg::pg_route_us += us;
    if (us > polyg::pg_route_worst) polyg::pg_route_worst = us;
    ended(ps.route.found ? botbox::RouteEnd::kFound : botbox::RouteEnd::kNotFound, true);
    if (ps.route.found) {
        ++polyg::pg_routes_found;
        res.found = true;
        // The spacing gap follows the points the bot will walk, in order. For a link: where it takes off, then where
        // it lands. It keeps the first kMaxPts. No route search is added.
        {
            static std::array<botgap::V3, botgap::kMaxPts> pts;  // the game's thread only
            std::size_t n = 0u;
            const auto add = [&n](const botnav::poly::V3& p) {
                if (n < pts.size()) {
                    pts[n++] = botgap::V3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
                }
            };
            for (const botnav::poly::Stretch& st : ps.route.steer) {
                if (st.link) {
                    add(st.take);
                    add(st.land);
                } else {
                    for (const botnav::poly::V3& p : st.pts) add(p);
                }
                if (n == pts.size()) break;
            }
            g_gap.set_route(bot_ent, pts.data(), n, level_time(), g_gap_c);
        }
        {   // Print-only: could this bot compare routes now? Read-only.
            const int bctx = beliefg::g_belief.context_for_ent(bot_ent);
            const float* expected = beliefg::g_belief.expected_array(bctx);
            bool believed = false;
            for (std::uint32_t z = 0u; expected && z < beliefg::g_belief.zone_count() && !believed; ++z) {
                believed = expected[z] >= botcost::kOppMinExpected;
            }
            g_opps.note(bot_ent, level_time(), ps.route.length, ctx && ctx->in_fight, believed, g_opps_c);
        }
        // The way this route really enters its goal's area. Not from route.path: a line edge is one step there, so
        // the areas it crosses are missing. route.order lists every area, and the goal's is last.
        if (btzg::g_btz.loaded()) {
            const std::uint8_t goal_zone = btzg::g_btz.zone_of_area(pg.area);
            const std::vector<std::uint32_t>& order = ps.route.order;
            const std::uint8_t from_zone = botlane::entry_area(order.size(), goal_zone, [&](std::size_t i) {
                return btzg::g_btz.zone_of_area(order[i]);
            });
            g_lane.note_route(bot_ent, eyesg::g_eyes.snap(bot_ent).team, beliefg::g_belief.teambased(), goal_zone,
                              from_zone, level_time(), g_lane_c);
        }
    }
    return res;
}

botcorridor::NextStep cb_corridor_query_next(
    int bot_ent, const botcorridor::Vec3f& pos, const botcorridor::Vec3f& vel, void* user) {
    const auto* qctx = static_cast<const CorridorCallCtx*>(user);
    botcorridor::NextStep ns{};
    if (!polyg::pg_loaded || bot_ent < 0 || bot_ent >= polyg::kSlots) return ns;
    NextCorner* nc = (bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) ? &g_next_corner[bot_ent] : nullptr;
    if (nc) *nc = NextCorner{};
    polyg::Slot& ps = polyg::pg_slot[bot_ent];
    if (ps.level != polyg::pg_level || !ps.route.found) {
        ns.kind = botcorridor::NEXT_OFF_ROUTE;
        return ns;
    }
    const botnav::poly::V3 pv{pos.x, pos.y, pos.z};
    const botnav::poly::V3 vv{vel.x, vel.y, vel.z};
    const botnav::poly::Next n = polyg::pg_poly.route_next(ps.route, pv, &vv);
    if (n.kind == botnav::poly::Next::kDone) {
        ns.kind = botcorridor::NEXT_DONE;
    } else if (n.kind == botnav::poly::Next::kWalk) {
        ns.kind = botcorridor::NEXT_WALK;
        ns.point = botcorridor::Vec3f{static_cast<float>(n.point.x), static_cast<float>(n.point.y),
                                      static_cast<float>(n.point.z)};
        ns.area_stance = n.stance;
        // Corner-slicing lookahead: zero-alloc peek of ps.route.targets[cursor + 1].
        // if targets[cursor + 1] is a short (<64 u flat) stair-landing kink and cursor + 2 exists,
        // peek targets[cursor + 2] so bots naturally sweep into the room at the top of the stairs!
        auto resolve_target_pt = [&](std::size_t idx, botnav::poly::V3& out_pt) -> bool {
            if (idx >= ps.route.targets.size()) return false;
            const botnav::poly::Target& t = ps.route.targets[idx];
            if (t.stretch >= ps.route.steer.size()) return false;
            const botnav::poly::Stretch& st = ps.route.steer[t.stretch];
            if (t.link) {
                const double dx = st.take.x - n.point.x;
                const double dy = st.take.y - n.point.y;
                out_pt = ((dx * dx + dy * dy) < 64.0) ? st.land : st.take;
                return true;
            }
            if (t.point < st.pts.size()) {
                out_pt = st.pts[t.point];
                return true;
            }
            return false;
        };
        if (ps.route.cursor + 1u < ps.route.targets.size()) {
            botnav::poly::V3 la{};
            if (resolve_target_pt(ps.route.cursor + 1u, la)) {
                const bool kink_not_link = !ps.route.targets[ps.route.cursor + 1u].link;
                const double kdx = la.x - n.point.x;
                const double kdy = la.y - n.point.y;
                const double kdz = std::fabs(la.z - n.point.z);
                if (kink_not_link && (kdx * kdx + kdy * kdy) < (64.0 * 64.0) && kdz <= 24.0 &&
                    ps.route.cursor + 2u < ps.route.targets.size()) {
                    botnav::poly::V3 la2{};
                    if (resolve_target_pt(ps.route.cursor + 2u, la2)) {
                        la = la2;
                    }
                }
                ns.has_look_ahead = true;
                ns.look_ahead = botcorridor::Vec3f{
                    static_cast<float>(la.x), static_cast<float>(la.y), static_cast<float>(la.z)};
            }
        }
        if (nc) {  // a real walk corner, never a link's
            nc->valid = true;
            nc->level = polyg::pg_level;
            nc->goal_seq = qctx ? qctx->goal_seq : 0u;
            nc->point = botbody::Vec3f{ns.point.x, ns.point.y, ns.point.z};
            nc->has_beyond = ns.has_look_ahead;
            nc->beyond = botbody::Vec3f{ns.look_ahead.x, ns.look_ahead.y, ns.look_ahead.z};
        }
    } else if (n.kind == botnav::poly::Next::kLink) {
        // Impromptu Jump-Arc: keep upstream
        // 32..72 u (from st.take = 48..88 u from wall) LINK_MANTLE approach in NEXT_WALK (PHASE_NONE)
        // so try_evaluate_impromptu_jump can hurdle dz <= +38 u barriers with weapon up before
        // CorridorStepper latches PHASE_APPROACH / kBodyFlagMantleLock. Falls back to NEXT_LINK at d2 <= 30 u!
        if (g_impromptu_traversal_on && n.link_kind == botnav::poly::kMantle) {
            const float ldx = static_cast<float>(n.point.x) - pos.x;
            const float ldy = static_cast<float>(n.point.y) - pos.y;
            const float ld2 = std::sqrt(ldx * ldx + ldy * ldy);
            const float ldz = static_cast<float>(n.land.z - n.point.z);
            const botnav::poly::Link* ml = polyg::pg_poly.link_info(n.link);
            const bool long_bpr_line = (ml != nullptr && ml->line_rule != 0u && ml->line_lf > 40.0f);
            if (!long_bpr_line && ldz <= botjump::kMaxHurdleDz && ld2 > 30.0f) {
                ns.kind = botcorridor::NEXT_WALK;
                ns.point = botcorridor::Vec3f{static_cast<float>(n.point.x), static_cast<float>(n.point.y),
                                              static_cast<float>(n.point.z)};
                ns.area_stance = n.stance;
                ns.has_look_ahead = true;
                ns.look_ahead = botcorridor::Vec3f{static_cast<float>(n.land.x), static_cast<float>(n.land.y),
                                                   static_cast<float>(n.land.z)};
                return ns;
            }
        }
        // R8b Fix 2 (Trap #1): if health dropped since route plan so this drop/jump would exceed
        // health-15 safety cap, force a clean replan with fresh HP instead of stepping off a lethal ledge!
        const auto* ctx = static_cast<const CorridorCallCtx*>(user);
        if (ctx && (n.link_kind == 1 || n.link_kind == 6 || n.link_kind == 7 || n.link_kind == 8)) {
            if (const botnav::poly::Link* L = polyg::pg_poly.link_info(n.link)) {
                const int safe_cap = (ctx->health > 15) ? (ctx->health - 15) : 0;
                if (static_cast<int>(L->dmax) > safe_cap) {
                    ns.kind = botcorridor::NEXT_OFF_ROUTE;
                    return ns;
                }
            }
        }
        ns.kind = botcorridor::NEXT_LINK;
        ns.point = botcorridor::Vec3f{static_cast<float>(n.point.x), static_cast<float>(n.point.y),
                                      static_cast<float>(n.point.z)};
        ns.land = botcorridor::Vec3f{static_cast<float>(n.land.x), static_cast<float>(n.land.y),
                                     static_cast<float>(n.land.z)};
        ns.area_stance = n.stance;
        ns.link_id = n.link;
        ns.link_kind = static_cast<std::uint32_t>(n.link_kind);
        ns.yaw = static_cast<float>(n.yaw);
        ns.vmin = static_cast<float>(n.speed_lo);
        ns.vmax = static_cast<float>(n.speed_hi);
        ns.runup = static_cast<float>(n.runup);
        if (const botnav::poly::LinkMeta* M = polyg::pg_poly.link_meta_info(n.link)) {
            ns.has_meta = true;
            ns.meta_flags = M->meta_flags;
            ns.norm_x = static_cast<float>(M->norm_x);
            ns.norm_y = static_cast<float>(M->norm_y);
            ns.top_x = static_cast<float>(M->top_x);
            ns.top_y = static_cast<float>(M->top_y);
            ns.catch_z = static_cast<float>(M->catch_z);
        }
        // Check if a mantle/ladder landing is occupied by a slow/stationary teammate (skipped when exempt!).
        auto* mctx = static_cast<CorridorCallCtx*>(user);
        if (mctx && !mctx->mate_detour_exempt && mctx->team != 0 &&
            (ns.link_kind == botcorridor::LINK_MANTLE ||
             ns.link_kind == botcorridor::LINK_LADDER ||
             ns.link_kind == botcorridor::LINK_CATCH)) {
            std::array<botstall::MateSnap, botstall::kMaxBots> mates{};
            const std::size_t mate_n = gather_living_mates(bot_ent, mctx->team, mates);
            const botstall::Vec3f land_v{ns.land.x, ns.land.y, ns.land.z};
            const botstall::MateBlockMatch lm = botstall::find_occupied_landing_mate(land_v, mates.data(), mate_n);
            if (lm.found) {
                ns.landing_mate_blocked = true;
                mctx->occupied_land_mate_ent = lm.blocker_ent;
                mctx->occupied_land_pos = botbody::Vec3f{ns.land.x, ns.land.y, ns.land.z};
            }
        }
    } else {
        ns.kind = botcorridor::NEXT_OFF_ROUTE;
    }
    return ns;
}

bool cb_corridor_is_glass_broken(
    std::uint32_t link_id, const botcorridor::Vec3f& take, const botcorridor::Vec3f& land, void* user) {
    (void)user;
    // Fast exact O(1) live IW5 glass table read (0x505560, cached 50 ms) using v2 .bna Link::piece!
    if (polyg::pg_loaded) {
        if (const botnav::poly::Link* L = polyg::pg_poly.link_info(link_id)) {
            const auto& g = glass_now();
            if (g.known && L->piece < g.count && L->piece < botnav::glass_live::kMaxPieces) {
                return g.broken.test(static_cast<std::size_t>(L->piece));
            }
        }
    }
    // Fallback when live glass table unavailable: extend 4 u portal edge +/-24 u along crossing axis
    const float dx = land.x - take.x;
    const float dy = land.y - take.y;
    const float dlen = std::sqrt(dx * dx + dy * dy);
    const float ex = (dlen > 0.1f) ? (dx / dlen) * 24.0f : 0.0f;
    const float ey = (dlen > 0.1f) ? (dy / dlen) * 24.0f : 0.0f;
    const sightg::Bullet b1 = sightg::bullet(
        Vec3{take.x - ex, take.y - ey, take.z + 42.0f}, Vec3{land.x + ex, land.y + ey, land.z + 42.0f},
        sightg::kNoEntity, sightg::kBulletMask);
    if (b1.surface && std::strcmp(b1.surface, "fault") == 0) return true;
    if (b1.fraction < 0.99f && b1.surface && std::strcmp(b1.surface, "glass") == 0) return false;
    const sightg::Bullet b2 = sightg::bullet(
        Vec3{take.x - ex, take.y - ey, take.z + 24.0f}, Vec3{land.x + ex, land.y + ey, land.z + 24.0f},
        sightg::kNoEntity, sightg::kBulletMask);
    if (b2.surface && std::strcmp(b2.surface, "fault") == 0) return true;
    if (b2.fraction < 0.99f && b2.surface && std::strcmp(b2.surface, "glass") == 0) return false;
    return true;
}

bool cb_corridor_bpr_try_arm(int bot_ent, std::uint32_t link_id, std::int32_t health, void* user) {
    auto* ctx = static_cast<CorridorCallCtx*>(user);
    const int now_ms = ctx ? ctx->now_ms : level_time();
    const int armed = fmglue::bpr_arm_native(bot_ent, link_id, static_cast<int>(health), now_ms);
    if (armed < 0 && ctx && ctx->box) {
        ctx->decode_put_off = true;
        ctx->decode_us = fmglue::g_decode_spent_us;
    }
    return armed == 1;
}

// The stuck log's wrappers, used only while it is on. They give the real answer back unchanged.
botcorridor::RoutePlanResult cb_corridor_plan_route_logged(
    int bot_ent, const botcorridor::Vec3f& start, const botcorridor::Vec3f& goal,
    const std::uint32_t* avoid_links, std::uint32_t avoid_count,
    std::int32_t health, void* user) {
    const botcorridor::RoutePlanResult res =
        cb_corridor_plan_route(bot_ent, start, goal, avoid_links, avoid_count, health, user);
    const stuckg::Timer timer;
    const auto* ctx = static_cast<const CorridorCallCtx*>(user);
    const botstuck::Plan answer = res.deferred ? botstuck::Plan::kPutOff
                                  : res.found  ? botstuck::Plan::kFound
                                               : botstuck::Plan::kNotFound;
    // Read only if it was found, so bot_ent is a real slot.
    const botnav::poly::Route* route = res.found ? &polyg::pg_slot[bot_ent].route : nullptr;
    const auto v3 = [](const auto& p) {
        return botstuck::V3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
    };
    stuckg::g_log.plan(bot_ent, ctx ? ctx->goal_seq : 0u, answer, v3(start), v3(goal),
                       route ? static_cast<float>(route->length) : 0.0f, [&](auto&& add) {
                           for (const botnav::poly::Stretch& st : route->steer) {
                               if (st.link) {
                                   add(v3(st.take), true);
                                   add(v3(st.land), true);
                               } else {
                                   for (const botnav::poly::V3& p : st.pts) add(v3(p), false);
                               }
                           }
                       });
    return res;
}

botcorridor::NextStep cb_corridor_query_next_logged(
    int bot_ent, const botcorridor::Vec3f& pos, const botcorridor::Vec3f& vel, void* user) {
    const botcorridor::NextStep ns = cb_corridor_query_next(bot_ent, pos, vel, user);
    stuckg::g_log.next(bot_ent, ns.kind == botcorridor::NEXT_OFF_ROUTE || ns.kind == botcorridor::NEXT_NONE,
                       ns.kind == botcorridor::NEXT_LINK ? static_cast<std::int64_t>(ns.link_id) : -1);
    return ns;
}

// The black box's wrappers, used only while it records. They give the real answer back
// unchanged, and go through the stuck log's if that's on too. The mover gives its reason before it asks.
botcorridor::RoutePlanResult cb_corridor_plan_route_boxed(
    int bot_ent, const botcorridor::Vec3f& start, const botcorridor::Vec3f& goal,
    const std::uint32_t* avoid_links, std::uint32_t avoid_count,
    std::int32_t health, void* user) {
    auto* ctx = static_cast<CorridorCallCtx*>(user);
    boxg::asked(bot_ent, g_corridor.trace(bot_ent).plan);
    boxg::PlanEnd how{};
    ctx->end = &how;
    const botcorridor::RoutePlanResult res = (ctx->stuck ? cb_corridor_plan_route_logged : cb_corridor_plan_route)(
        bot_ent, start, goal, avoid_links, avoid_count, health, user);
    ctx->end = nullptr;
    boxg::answered(bot_ent, how, polyg::pg_budget.used_us, polyg::pg_budget.budget_us);
    return res;
}

botcorridor::NextStep cb_corridor_query_next_boxed(
    int bot_ent, const botcorridor::Vec3f& pos, const botcorridor::Vec3f& vel, void* user) {
    auto* ctx = static_cast<CorridorCallCtx*>(user);
    ctx->next = (ctx->stuck ? cb_corridor_query_next_logged : cb_corridor_query_next)(bot_ent, pos, vel, user);
    ctx->has_next = true;
    return ctx->next;
}

botcorridor::BprPollResult cb_corridor_bpr_poll(int bot_ent, void* user) {
    const auto* ctx = static_cast<const CorridorCallCtx*>(user);
    const int now_ms = ctx ? ctx->now_ms : level_time();
    const int r = fmglue::bpr_poll_native(bot_ent, now_ms);
    if (r == 0) return botcorridor::BPR_IDLE;
    if (r == 1) return botcorridor::BPR_APPROACH;
    if (r == 2) return botcorridor::BPR_TAIL;
    if (r == 3) return botcorridor::BPR_DONE_OK;
    return botcorridor::BPR_FAILED;
}

void cb_corridor_bpr_abort(int bot_ent, const char* why, void* user) {
    (void)user;
    const bool is_combat = (why != nullptr && std::strcmp(why, "aborted_combat") == 0);
    fmglue::bpr_abort_native(bot_ent, is_combat);
}

// Navmesh walkability guard for stair-safe +/-22 u lateral sidestep
bool cb_corridor_is_point_walkable(const botcorridor::Vec3f& pt, void* user) {
    (void)user;
    if (!polyg::pg_loaded) return false;
    return polyg::pg_poly.project(botnav::poly::V3{pt.x, pt.y, pt.z}, 16.0).ok;
}

// O(1) navmesh point-stance lookup (0 raycasts) for late_crouch & link_stance_fix
std::int32_t cb_corridor_query_point_stance(const botcorridor::Vec3f& pt, void* user) {
    (void)user;
    if (!polyg::pg_loaded) return 1;
    const botnav::poly::Projection pr = polyg::pg_poly.project(botnav::poly::V3{pt.x, pt.y, pt.z});
    if (!pr.ok || pr.area >= polyg::pg_poly.f.areas.size()) return 1;
    return botnav::poly::Planner::stance_of(polyg::pg_poly.f.areas[pr.area].stance);
}

// ------------------------------------------------ Impromptu Jump-Arc Glue
struct JumpCbCtx {
    int bot_ent = 0;
    float ground_ref_z = 0.0f;
    float max_ground_z = 0.0f;
};

// Computes inward walkable clearance (u) around (x,y,z) on .bna navmesh.
// Fast path: convex polygon edge distance >= 16 u; otherwise verifies 8 compass points at r=16 u
// so interior two-way polygon seams don't false-reject while roof edges/walls/rails strictly reject.
float nav_landing_inside_by(const botnav::poly::Projection& pr, float x, float y) {
    if (!pr.ok || !polyg::pg_loaded || pr.area >= polyg::pg_poly.f.areas.size()) return 0.0f;
    const botnav::poly::AreaFile& af = polyg::pg_poly.f;
    const botnav::poly::Area& a = af.areas[pr.area];
    if ((a.flags & botnav::poly::kAreaNoStand) != 0u || a.stance > 1u) return 0.0f;

    float min_d = 1e6f;
    for (std::uint32_t i = 0; i < a.nv; ++i) {
        const std::uint32_t j = a.first + i;
        const std::uint32_t k = a.first + ((i + 1u) % a.nv);
        const float ex = static_cast<float>(af.vx[k] - af.vx[j]);
        const float ey = static_cast<float>(af.vy[k] - af.vy[j]);
        const float len = std::sqrt(ex * ex + ey * ey);
        if (len < 1e-4f) continue;
        const float sd = (ex * (y - static_cast<float>(af.vy[j])) - ey * (x - static_cast<float>(af.vx[j]))) / len;
        if (sd < min_d) min_d = sd;
    }
    if (min_d < 0.0f) return 0.0f;
    if (min_d >= botjump::kMinInsideByU) return min_d;

    static constexpr float kRingX[8] = {16.0f, 11.3137f, 0.0f, -11.3137f, -16.0f, -11.3137f, 0.0f, 11.3137f};
    static constexpr float kRingY[8] = {0.0f, 11.3137f, 16.0f, 11.3137f, 0.0f, -11.3137f, -16.0f, -11.3137f};
    for (int i = 0; i < 8; ++i) {
        const botnav::poly::Projection rp = polyg::pg_poly.project(
            botnav::poly::V3{static_cast<double>(x + kRingX[i]), static_cast<double>(y + kRingY[i]), pr.z});
        if (!rp.ok || rp.area >= af.areas.size()) return min_d;
        if (std::fabs(rp.z - pr.z) > 12.0) return min_d;
        const botnav::poly::Area& ra = af.areas[rp.area];
        if ((ra.flags & botnav::poly::kAreaNoStand) != 0u || ra.stance > 1u) return min_d;
    }
    return botjump::kMinInsideByU + 0.5f;
}

bool cb_jump_capsule_clear(const botjump::Vec3f& a, const botjump::Vec3f& b, void* user) {
    const auto* ctx = static_cast<const JumpCbCtx*>(user);
    const int pass_ent = ctx ? ctx->bot_ent : 0x7ff;
    const float pa[3] = {a.x, a.y, a.z};
    const float pb[3] = {b.x, b.y, b.z};
    return trace_jump_capsule_clear(pa, pb, pass_ent);
}

// botnav_impromptu_jump.hpp passes arc.knots[2] (apex height takeoff.z + 45.88 u)
// into is_point_walkable(). Project at ground height min(takeoff.z, land.z) (and mid/max if sloped) so
// solid flat roofs don't false-reject while Highrise Area 593->597 void still returns false -> column_hits_hazard.
bool cb_jump_is_point_walkable(const botjump::Vec3f& pt, void* user) {
    if (!polyg::pg_loaded) return false;
    const auto* ctx = static_cast<const JumpCbCtx*>(user);
    const float ref_z = ctx ? ctx->ground_ref_z : pt.z;
    if (polyg::pg_poly.project(botnav::poly::V3{pt.x, pt.y, ref_z}, 16.0).ok) return true;
    if (ctx && (ctx->max_ground_z - ctx->ground_ref_z) > 16.0f) {
        const float mid_z = 0.5f * (ctx->ground_ref_z + ctx->max_ground_z);
        if (polyg::pg_poly.project(botnav::poly::V3{pt.x, pt.y, mid_z}, 16.0).ok) return true;
        if (polyg::pg_poly.project(botnav::poly::V3{pt.x, pt.y, ctx->max_ground_z}, 16.0).ok) return true;
    }
    return false;
}

bool cb_jump_probe_floor_z(const botjump::Vec3f& pt, float max_drop_u, float& out_floor_z, void* user) {
    if (g_jump.frame_traces_used() + g_impromptu_extra_traces >= g_impromptu_trace_cap) return false;
    ++g_impromptu_extra_traces;
    const auto* ctx = static_cast<const JumpCbCtx*>(user);
    const int pass_ent = ctx ? ctx->bot_ent : 0x7ff;
    const float p[3] = {pt.x, pt.y, pt.z};
    return trace_jump_probe_floor_z(p, max_drop_u, pass_ent, &out_floor_z);
}

bool read_route_target(const botnav::poly::Route& r, std::size_t idx,
                       botbody::Vec3f* out_pt, bool* out_is_link,
                       std::uint32_t* out_link_id, botbody::Vec3f* out_land) {
    if (idx >= r.targets.size()) return false;
    const botnav::poly::Target& t = r.targets[idx];
    if (t.stretch >= r.steer.size()) return false;
    const botnav::poly::Stretch& st = r.steer[t.stretch];
    if (t.link) {
        *out_is_link = true;
        *out_pt = botbody::Vec3f{static_cast<float>(st.take.x), static_cast<float>(st.take.y),
                                 static_cast<float>(st.take.z)};
        *out_land = botbody::Vec3f{static_cast<float>(st.land.x), static_cast<float>(st.land.y),
                                   static_cast<float>(st.land.z)};
        *out_link_id = (st.pair < polyg::pg_poly.pairs.size()) ? polyg::pg_poly.pairs[st.pair].link : 0xFFFFFFFFu;
        return true;
    }
    if (t.point >= st.pts.size()) return false;
    *out_is_link = false;
    *out_link_id = 0xFFFFFFFFu;
    const botnav::poly::V3& v = st.pts[t.point];
    *out_pt = botbody::Vec3f{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
    *out_land = *out_pt;
    return true;
}

void log_impromptu_report(const char* tag, const char* why) {
    const auto& jst = g_jump.stats();
    const auto& cst = g_corridor.stats();
    out_fmt("impromptu %s why %s enabled %d trav %d cap %u "
            "impromptu_peek %llu impromptu_hurdle %llu impromptu_bend %llu impromptu_rail %llu "
            "impromptu_hurt_rej %llu void_rej %llu impromptu_slope_rej %llu budget_rej %llu "
            "impromptu_fail %llu impromptu_fall_dmg %llu fall_death %llu hurt_dmg %llu hurt_death %llu "
            "passive_peeks %llu peek_short_land %llu impromptu_traces %llu impromptu_traces_p99 %.1f impromptu_seh %ld "
            "evals %llu/%llu/%llu/%llu corr_ok %llu corr_fs %llu "
            "rej_ch %llu/%llu/%llu/%llu ss %llu ts %llu kin %llu cd %llu ib %llu sb %llu rb %llu pa %llu pc %llu",
            tag ? tag : "summary",
            why ? why : "-",
            g_impromptu_jump_on ? 1 : 0,
            g_impromptu_traversal_on ? 1 : 0,
            static_cast<unsigned>(g_impromptu_trace_cap),
            static_cast<unsigned long long>(jst.accept_peek),
            static_cast<unsigned long long>(jst.accept_hurdle),
            static_cast<unsigned long long>(jst.accept_bend),
            static_cast<unsigned long long>(jst.accept_rail),
            static_cast<unsigned long long>(jst.rej_trigger_hurt),
            static_cast<unsigned long long>(jst.rej_void_drop),
            static_cast<unsigned long long>(jst.rej_slope),
            static_cast<unsigned long long>(jst.rej_trace_budget),
            static_cast<unsigned long long>(g_impromptu_fail),
            static_cast<unsigned long long>(g_impromptu_fall_dmg),
            static_cast<unsigned long long>(g_impromptu_fall_death),
            static_cast<unsigned long long>(g_impromptu_hurt_dmg),
            static_cast<unsigned long long>(g_impromptu_hurt_death),
            static_cast<unsigned long long>(g_impromptu_passive_peeks),
            static_cast<unsigned long long>(g_impromptu_peek_short_land),
            static_cast<unsigned long long>(trace_jump_live_count()),
            trace_jump_live_p99_us(),
            trace_jump_seh_faults(),
            static_cast<unsigned long long>(jst.eval_peek),
            static_cast<unsigned long long>(jst.eval_hurdle),
            static_cast<unsigned long long>(jst.eval_bend),
            static_cast<unsigned long long>(jst.eval_rail),
            static_cast<unsigned long long>(cst.impromptu_ok),
            static_cast<unsigned long long>(cst.impromptu_failsafes),
            static_cast<unsigned long long>(jst.rej_chord[0]),
            static_cast<unsigned long long>(jst.rej_chord[1]),
            static_cast<unsigned long long>(jst.rej_chord[2]),
            static_cast<unsigned long long>(jst.rej_chord[3]),
            static_cast<unsigned long long>(trace_jump_live_startsolid()),
            static_cast<unsigned long long>(jst.rej_time_save),
            static_cast<unsigned long long>(jst.rej_kinematic),
            static_cast<unsigned long long>(jst.rej_cd),
            static_cast<unsigned long long>(jst.rej_inside),
            static_cast<unsigned long long>(jst.rej_setback),
            static_cast<unsigned long long>(jst.rej_rail_blk),
            static_cast<unsigned long long>(jst.rej_peek_arch),
            static_cast<unsigned long long>(jst.rej_peek_ctx));
}

// ---- Peek x throw rows. They print inputs only and change no decision.
// ps+0x5c is the speed the walk scale starts from (Plutonium fills it from a dvar, which fits g_speed) and ps+0x228
// the script's speed scale; 0x422120 multiplies both.
bool seh_read_move_fields(std::uintptr_t cl, int* out_speed, float* out_scale) {
    *out_speed = -1;
    *out_scale = -1.0f;
    if (!cl) return false;
    __try {
        *out_speed = *reinterpret_cast<const int*>(cl + 0x5Cu);
        *out_scale = *reinterpret_cast<const float*>(cl + 0x228u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_offhand_seh);
        return false;
    }
}

bool in_corner_peek_air(int ent) {
    return g_corridor.is_impromptu_air(ent) && g_jump_track[ent].active &&
           g_jump_track[ent].kind == botjump::JUMP_COMBAT_PEEK;
}

OhExecView exec_view(const botbody::BotBodySlot& slot) {
    OhExecView v{};
    v.ok = true;
    v.rel = slot.offhand_exec.throws_released;
    v.dump = slot.offhand_exec.emergency_dumps;
    v.cancel = slot.offhand_cmd.cancel_requested;
    return v;
}

bool seh_read_exec_view(const botbody::BotBodySlot* sl, OhExecView* out) {
    if (!sl) return false;
    __try {
        out->rel = sl->offhand_exec.throws_released;
        out->dump = sl->offhand_exec.emergency_dumps;
        out->cancel = sl->offhand_cmd.cancel_requested;
        out->ok = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_offhand_seh);
        return false;
    }
}

// After the corridor's step. launched = the corridor sent the jump key. pk_air says whether the bot left the ground.
void note_peek_started(int ent, int now_ms, const EngineSnap& snap, bool launched) {
    const ActiveOffhandTrack& tr = g_offhand_track[ent];
    const std::uint32_t ws = static_cast<std::uint32_t>(snap.weapon_state_r);
    botpxt::note_peek_start(launched, tr.active, ws, g_peek_track[ent], g_pxt);
    int speed = -1;
    float scale = -1.0f;
    seh_read_move_fields(snap.cl_ptr, &speed, &scale);
    const float v_horiz = std::sqrt(snap.velocity.x * snap.velocity.x + snap.velocity.y * snap.velocity.y);
    out_fmt("pk_start t %d bot %d launched %d team %d ws %u throw %d kind %u throw_age %d v %.0f gs %d sc %.3f wid %u guard %d",
            now_ms, ent, launched ? 1 : 0, snap.team, ws, tr.active ? 1 : 0,
            tr.active ? static_cast<unsigned>(tr.kind) : 0u, tr.active ? (now_ms - tr.start_ms) : -1,
            v_horiz, speed, scale, snap.weapon_id, g_peek_throw_guard_on ? 1 : 0);
}

// Once per peek, on the first 50 ms step that sees the bot off the ground. start is its pk_start row's t.
void note_peek_airborne(int ent, int now_ms, int start_ms) {
    out_fmt("pk_air t %d bot %d start %d in_throw %d", now_ms, ent, start_ms, g_peek_track[ent].in_throw ? 1 : 0);
}

// When a peek's jump track ends. jumped 0 = never seen off the ground (a blocked takeoff, for one). air 1 = the track
// ended while the bot was off the ground. throw says whether a throw was running then, not that it was the cause.
// Death, spawn, round and disconnect clear the track without this row.
void note_peek_ended(int ent, int now_ms, int start_ms, bool on_ground) {
    const ActiveOffhandTrack& tr = g_offhand_track[ent];
    out_fmt("pk_end t %d bot %d start %d jumped %d in_throw %d air %d throw %d", now_ms, ent, start_ms,
            g_peek_track[ent].left_ground ? 1 : 0, g_peek_track[ent].in_throw ? 1 : 0, on_ground ? 0 : 1,
            tr.active ? 1 : 0);
}

// After the throw's track is filled in. air/peek are the bot's state when the throw started.
void note_throw_started(int ent, int now_ms, const EngineSnap& snap, const botoffhand::OffhandPlayerState& ps,
                        const botoffhand::OffhandWeaponDef& def, bool in_peek) {
    const ActiveOffhandTrack& tr = g_offhand_track[ent];
    const std::uint32_t k = (tr.kind < kOhKinds) ? tr.kind : 0u;
    ++g_oh_start_kind[k];
    botpxt::note_throw_start(in_peek, g_pxt);
    int speed = -1;
    float scale = -1.0f;
    seh_read_move_fields(snap.cl_ptr, &speed, &scale);
    const float v = std::sqrt(snap.velocity.x * snap.velocity.x + snap.velocity.y * snap.velocity.y);
    out_fmt("oh_start t %d bot %d team %d kind %u wd793 %u bz %u tz %u ws %u air %d peek %d peek_age %d "
            "v %.0f gs %d sc %.3f wid %u guard %d",
            now_ms, ent, snap.team, k, static_cast<unsigned>(def.requires_on_ground),
            static_cast<unsigned>(tr.bot_zone), static_cast<unsigned>(tr.tgt_zone), ps.weapon_state,
            ps.on_ground ? 0 : 1, in_peek ? 1 : 0, in_peek ? (now_ms - g_jump_track[ent].start_ms) : -1,
            v, speed, scale, snap.weapon_id, g_peek_throw_guard_on ? 1 : 0);
}

// One row and one counter per ended throw. "thrown" needs either the executor's own release count to have gone up,
// or the glue's end test without a cancel (a cooking frag cannot be put away, so its cancel is a dump).
// The executor can miss its count when the glue ends the throw first, so the row prints both.
void note_throw_end(int ent, int now_ms, const ActiveOffhandTrack& tr, const OhExecView& ev, const char* why) {
    if (!tr.active) return;
    const std::uint32_t k = (tr.kind < kOhKinds) ? tr.kind : 0u;
    const int rel = !ev.ok ? -1 : (ev.rel > tr.rel0 ? 1 : (ev.rel == tr.rel0 ? 0 : -1));
    const int dump = !ev.ok ? -1 : (ev.dump > tr.dump0 ? 1 : (ev.dump == tr.dump0 ? 0 : -1));
    const bool ended = std::strcmp(why, "released") == 0 || std::strcmp(why, "done") == 0 ||
                       std::strcmp(why, "update") == 0;
    const bool stale = std::strcmp(why, "stale") == 0;
    const char* result = "unknown";
    if (rel == 1 || (ended && (ev.cancel == 0u || tr.cook))) {
        ++g_oh_thrown_kind[k];
        result = "thrown";
    } else if (ended || stale) {
        ++g_oh_kept_kind[k];
        result = "kept";
    } else {
        ++g_oh_unknown_kind[k];
    }
    out_fmt("oh_end t %d bot %d kind %u bz %u tz %u age %d result %s why %s exec_rel %d dump %d cancel %u",
            now_ms, ent, k, static_cast<unsigned>(tr.bot_zone), static_cast<unsigned>(tr.tgt_zone),
            (now_ms >= 0) ? (now_ms - tr.start_ms) : -1, result, why, rel, dump, ev.cancel);
    if (tr.limit_token != 0u) {
        // Only a throw that was kept and never reached state 19 gives its place back. Anything else is a release.
        const bool back = botflash::gives_back(std::strcmp(result, "kept") == 0, tr.saw_fire);
        const int t = (now_ms >= 0) ? now_ms : level_time();
        if (botflash::end(g_flash_limit, ent, tr.limit_token, back, t)) {
            out_fmt("fl_end t %d bot %d kind %u tz %u key %d result %s why %s saw_fire %d "
                    "zsrc %u px %.0f py %.0f pz %.0f",
                    t, ent, k, static_cast<unsigned>(tr.limit_zone), tr.limit_key, back ? "back" : "release",
                    why, tr.saw_fire ? 1 : 0, static_cast<unsigned>(tr.limit_src),
                    tr.limit_pt.x, tr.limit_pt.y, tr.limit_pt.z);
        }
    }
}

// For a throw cut off from outside the 50 ms step (death, spawn, round, disconnect, native throws off). Reads the
// live slot; changes nothing. now_ms -1 = the caller has no time.
void note_throw_cut(int ent, int now_ms, const char* why) {
    if (ent < 0 || ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    if (!g_offhand_track[ent].active) return;
    OhExecView ev{};
    seh_read_exec_view(slot_ptr(ent), &ev);
    note_throw_end(ent, now_ms, g_offhand_track[ent], ev, why);
}

bool try_evaluate_impromptu_jump(int bot_ent, std::int32_t now_ms, const EngineSnap& snap,
                                 const botbody::PlannerIn& in, const botcorridor::CorridorIn& cin) {
    if (!g_impromptu_jump_on || !polyg::pg_loaded) return false;
    if (bot_ent < 0 || bot_ent >= polyg::kSlots) return false;
    if (!snap.valid || !snap.alive || !cin.on_ground || cin.remote_or_dead || cin.goal_active != 1u) return false;
    if (cin.fm_tail_active || cin.hold_fire_hands) return false;
    if ((in.special_flags & (botbody::kSpecialFlagPlantDefuse | botbody::kSpecialFlagUsingRemote)) != 0u) return false;
    if ((snap.pm_flags & (0x40000u | 0x400u | 0x1u | 0x2u | 0x4u | 0x8u)) != 0u) return false;
    if (!snap.stance_standing || snap.prev_jump_held) return false;
    if ((now_ms - snap.jump_time_ms) <= botjump::kJumpPrecondCooldownMs) return false;

    const polyg::Slot& ps = polyg::pg_slot[bot_ent];
    if (ps.level != polyg::pg_level || !ps.route.found || ps.route.cursor >= ps.route.targets.size()) return false;

    const botnav::poly::Projection cur_pr = polyg::pg_poly.project(
        botnav::poly::V3{snap.origin.x, snap.origin.y, snap.origin.z}, 16.0);
    if (!cur_pr.ok || cur_pr.area >= polyg::pg_poly.f.areas.size()) return false;
    const botnav::poly::Area& cur_a = polyg::pg_poly.f.areas[cur_pr.area];

    botjump::JumpPrecondIn pre{};
    pre.now_ms = now_ms;
    pre.on_ground = cin.on_ground;
    pre.prev_jump_held = snap.prev_jump_held;
    pre.last_jump_ms = snap.jump_time_ms;
    pre.pm_flags = snap.pm_flags;
    pre.standing_stance = snap.stance_standing;
    pre.area_no_stand = ((cur_a.flags & botnav::poly::kAreaNoStand) != 0u) || (cur_a.stance > 1u);
    const float g2 = cur_a.pa * cur_a.pa + cur_a.pb * cur_a.pb;
    pre.area_slope = std::sqrt(g2);
    pre.ground_normal_z = 1.0f / std::sqrt(g2 + 1.0f);

    const botnav::btz::BtzGraph* btz_ptr = btzg::g_btz.loaded() ? &btzg::g_btz : nullptr;
    const float v_horiz = std::sqrt(snap.velocity.x * snap.velocity.x + snap.velocity.y * snap.velocity.y);
    const std::size_t cur_idx = ps.route.cursor;

    botbody::Vec3f cur_pt{}, cur_land{};
    bool cur_is_link = false;
    std::uint32_t cur_link_id = 0xFFFFFFFFu;
    if (!read_route_target(ps.route, cur_idx, &cur_pt, &cur_is_link, &cur_link_id, &cur_land)) return false;

    auto commit_decision = [&](const botjump::JumpDecision& dec) -> bool {
        if (!dec.accepted) return false;
        if (!g_corridor.arm_impromptu_air(bot_ent, dec.land, now_ms, dec.want_sprint, dec.want_midair_ads)) {
            return false;
        }
        auto& tr = g_jump_track[bot_ent];
        tr.active = true;
        tr.kind = dec.kind;
        tr.land = dec.land;
        tr.start_ms = now_ms;
        tr.land_ms = -10000;
        tr.failsafes_before = g_corridor.stats().impromptu_failsafes;
        tr.landed_window_open = false;
        tr.counted_fall_dmg = false;
        return true;
    };

    // ---- 1. 0-Trace Combat Sprint-Jump -> Mid-Air ADS Corner Peek ("cameraing")
    const float min_peek_spd = (std::max)(145.0f, 0.85f * cin.max_walk_speed);
    if (!cur_is_link && v_horiz >= min_peek_spd && (cur_idx + 1u) < ps.route.targets.size()) {
        botbody::Vec3f nxt_pt{}, nxt_land{};
        bool nxt_is_link = false;
        std::uint32_t nxt_link_id = 0xFFFFFFFFu;
        if (read_route_target(ps.route, cur_idx + 1u, &nxt_pt, &nxt_is_link, &nxt_link_id, &nxt_land)) {
            const float dx1 = cur_pt.x - snap.origin.x;
            const float dy1 = cur_pt.y - snap.origin.y;
            const float d1 = std::sqrt(dx1 * dx1 + dy1 * dy1);
            const float dx2 = nxt_pt.x - cur_pt.x;
            const float dy2 = nxt_pt.y - cur_pt.y;
            const float d2 = std::sqrt(dx2 * dx2 + dy2 * dy2);
            if (d1 >= 24.0f && d1 <= 96.0f && d2 >= 32.0f) {
                const float inv1 = 1.0f / d1;
                const float inv2 = 1.0f / d2;
                const float turn_cos = (dx1 * inv1) * (dx2 * inv2) + (dy1 * inv1) * (dy2 * inv2);
                if (turn_cos < 0.90f) {
                    // Check hot-corner context (Belief threat, recent enemy seen, or fresh push_clear cue)
                    bool seen_old = in.has_target && ((now_ms - in.target_trace_ms) <= 3000);  // see g_peek_recent_on
                    bool seen_new = in.has_target && peek_seen_recently(in.target_no_trace_ms);
                    const auto& ec = g_eyes_cache[bot_ent];
                    if (ec.has_tick && (now_ms - ec.tick_ms) <= 250) {
                        for (int k = 0; k < ec.res.count; ++k) {
                            seen_old = seen_old || (now_ms - ec.res.contacts[k].trace_time) <= 3000;
                            seen_new = seen_new || peek_seen_recently(ec.res.contacts[k].no_trace_time);
                        }
                    }
                    const bool push_hot = g_push_clear_has_focus[bot_ent];
                    const bool recent_seen = (g_peek_recent_on ? seen_new : seen_old) || push_hot;
                    ++g_peek_recent.corners;
                    if (seen_old) ++g_peek_recent.old_yes;
                    if (seen_new) ++g_peek_recent.new_yes;
                    bool differs_counted = false;
                    float threat_p = in.belief_preaim_prob;
                    if (beliefg::ready_for_ops()) {
                        const int ctx = beliefg::g_belief.context_for_ent(bot_ent);
                        const std::uint8_t az = beliefg::zone_of_pos(nxt_pt.x, nxt_pt.y, nxt_pt.z);
                        if (az < beliefg::g_belief.zone_count()) {
                            const float ez = beliefg::g_belief.expected_enemies(ctx, az);
                            if (ez > threat_p) threat_p = ez;
                        }
                    }
                    // Propose corner-clearing landing 48..96 u past corner & query post-corner Belief preaim
                    // BEFORE the threat_p >= 0.20f gate. Continue on geometric rejections so walking ARs fall through.
                    float bx = 0.30f * (dx1 * inv1) + 0.70f * (dx2 * inv2);
                    float by = 0.30f * (dy1 * inv1) + 0.70f * (dy2 * inv2);
                    const float blen = std::sqrt(bx * bx + by * by);
                    if (blen > 0.1f) {
                        bx /= blen;
                        by /= blen;
                        static constexpr float kSteps[3] = {96.0f, 64.0f, 48.0f};
                        const float corner_nx = dx1 * inv1;
                        const float corner_ny = dy1 * inv1;
                        for (int si = 0; si < 3; ++si) {
                            const float lx = cur_pt.x + bx * kSteps[si];
                            const float ly = cur_pt.y + by * kSteps[si];
                            // Stage B fix (peek_short_land == 0): candidate MUST clear >= 24 u past corner_pt plane!
                            const float corner_past = (lx - cur_pt.x) * corner_nx + (ly - cur_pt.y) * corner_ny;
                            if (corner_past < 24.0f) continue;
                            const botnav::poly::Projection lp = polyg::pg_poly.project(
                                botnav::poly::V3{lx, ly, cur_pt.z}, 16.0);
                            if (!lp.ok) continue;
                            const float ib = nav_landing_inside_by(lp, lx, ly);
                            const float cand_dz = static_cast<float>(lp.z) - snap.origin.z;
                            const float min_ib = (std::fabs(cand_dz) <= 12.0f)
                                                     ? botjump::kMinCombatPeekFlatInsideByU
                                                     : botjump::kMinInsideByU;
                            if (ib < min_ib) continue;

                            float cand_threat = threat_p;
                            if (beliefg::ready_for_ops()) {
                                const std::uint8_t lz = beliefg::zone_of_pos(lx, ly, static_cast<float>(lp.z));
                                if (lz < beliefg::g_belief.zone_count()) {
                                    const auto peek_filter = make_callout_filter_for_bot(bot_ent, snap.origin, now_ms);
                                    const auto pq = beliefg::g_belief.query_preaim(bot_ent, lz, now_ms, &peek_filter);
                                    if (pq.ok && pq.expected_enemies > cand_threat) cand_threat = pq.expected_enemies;
                                }
                            }
                            if (seen_old != seen_new && cand_threat < 0.20f && !differs_counted) {
                                ++g_peek_recent.differs;
                                differs_counted = true;
                            }
                            if (!recent_seen && cand_threat < 0.20f) continue;

                            const float ldx = lx - snap.origin.x;
                            const float ldy = ly - snap.origin.y;
                            const float ldist = std::sqrt(ldx * ldx + ldy * ldy);
                            const float v_along_land =
                                (ldist > 1.0f) ? ((snap.velocity.x * ldx + snap.velocity.y * ldy) / ldist) : 0.0f;

                            botjump::CombatPeekIn pin{};
                            pin.pre = pre;
                            pin.archetype_id = g_profiles[bot_ent].archetype_id;
                            pin.origin = snap.origin;
                            pin.landing = botbody::Vec3f{lx, ly, static_cast<float>(lp.z)};
                            pin.horiz_speed_ups = v_horiz;
                            pin.min_horiz_speed_ups = min_peek_spd;
                            pin.corner_dist_u = d1;
                            pin.corner_past_u = corner_past;
                            pin.v_along_land_ups = (v_along_land > 0.0f) ? v_along_land : 0.0f;
                            pin.threat_prob = fastmove::clampf(cand_threat, 0.0f, 1.0f);
                            pin.enemy_recently_seen = recent_seen;
                            pin.landing_walkable = true;
                            pin.landing_inside_by = ib;
                            pin.bloodlust_01 = in.drives.bloodlust;
                            pin.is_scoped_sniper = in.is_sniper && (pin.archetype_id != botjump::kArchQuickscoper);
                            pin.is_launcher = in.is_launcher;
                            if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                                pin.style_enabled = true;
                                pin.style = g_style_v2[bot_ent].legs;
                                pin.habits_0_100 = g_profiles[bot_ent].skill_v32.habits;
                            }

                            if (botpxt::refuse_peek(g_peek_throw_guard_on, g_offhand_track[bot_ent].active,
                                                    static_cast<std::uint32_t>(snap.weapon_state_r),
                                                    g_offhand_track[bot_ent].peek_block_counted, g_pxt)) {
                                break;  // guard on only: refuse_peek always says false while it is off
                            }
                            const botjump::JumpDecision dec =
                                g_jump.evaluate_combat_corner_peek(bot_ent, pin, btz_ptr);
                            if (dec.accepted) {
                                if (!botjump::is_combat_jump_peek_archetype(pin.archetype_id)) {
                                    ++g_impromptu_passive_peeks;
                                }
                                if (commit_decision(dec)) {
                                    g_jump_track[bot_ent].corner_pt = cur_pt;
                                    g_jump_track[bot_ent].corner_nx = dx1 * inv1;
                                    g_jump_track[bot_ent].corner_ny = dy1 * inv1;
                                    return true;
                                }
                                break;
                            }
                            // Continue to shorter step on geometric failures; break on non-geometric gates.
                            if (dec.reject == botjump::REJ_KINEMATICS_UNREACHABLE ||
                                dec.reject == botjump::REJ_HEIGHT_EXCEEDED ||
                                dec.reject == botjump::REJ_DROP_EXCEEDED ||
                                dec.reject == botjump::REJ_INSIDE_MARGIN ||
                                dec.reject == botjump::REJ_TRIGGER_HURT) {
                                continue;
                            }
                            break;
                        }
                    }
                }
            }
        }
    }

    // Live 0x50cf40 traversal jump-physics (hurdles/bends/rail-drops) is parked behind
    // default-0 bots_impromptu_traversal so 0 runtime 0x50cf40 traces execute in shipping sessions while
    // keeping all traversal code intact for future revisit.
    if (!g_impromptu_traversal_on) return false;

    // IW5 air friction = 0 (0x41d7b0): jumping launches along current velocity! Require projected velocity
    // along takeoff->land >= 120 u/s with lateral misalignment <= 0.35 (~19 deg) and cap horizontal speed
    // at min(max_sprint, v_along + 25 u/s) (IMPROMPTU-JUMP-ARC-CONCEPT.md:74).
    auto vel_aligned_for_jump = [&](const botbody::Vec3f& land_pt, float* out_max_h) -> bool {
        const float dx = land_pt.x - snap.origin.x;
        const float dy = land_pt.y - snap.origin.y;
        const float d2 = std::sqrt(dx * dx + dy * dy);
        if (!(d2 > 1.0f)) return false;
        const float ux = dx / d2;
        const float uy = dy / d2;
        const float v_along = snap.velocity.x * ux + snap.velocity.y * uy;
        const float v_perp = std::fabs(snap.velocity.x * (-uy) + snap.velocity.y * ux);
        if (v_along < 120.0f || v_perp > 0.35f * v_along) return false;
        const float cap = v_along + 25.0f;
        *out_max_h = (cap < cin.max_sprint_speed) ? cap : cin.max_sprint_speed;
        return true;
    };

    // ---- 2. Upstream 32..72 u (from st.take = 48..88 u from wall) LINK_MANTLE Hurdle (dz <= +38 u)
    if (g_jump.frame_traces_used() + g_impromptu_extra_traces + 4u <= g_impromptu_trace_cap) {
        for (std::size_t k = cur_idx; k <= cur_idx + 3u && k < ps.route.targets.size(); ++k) {
            botbody::Vec3f pt{}, land{};
            bool is_link = false;
            std::uint32_t lid = 0xFFFFFFFFu;
            if (!read_route_target(ps.route, k, &pt, &is_link, &lid, &land)) break;
            if (!is_link) continue;
            const botnav::poly::Link* L = polyg::pg_poly.link_info(lid);
            if (!L) break;
            if (L->kind == botnav::poly::kPane) continue;  // broken window before windowsill mantle
            if (L->kind != botnav::poly::kMantle) break;

            const float bdx = pt.x - snap.origin.x;
            const float bdy = pt.y - snap.origin.y;
            const float bdist = std::sqrt(bdx * bdx + bdy * bdy);
            const float dz = land.z - snap.origin.z;
            if (bdist >= botjump::kHurdleMinSetbackU && bdist <= botjump::kHurdleMaxSetbackU &&
                dz <= botjump::kMaxHurdleDz && dz >= -botjump::kMaxDropDz) {
                // Find interior landing point at st.land (nudged 0..36 u past lip along take->land;
                // Terminal .bna census: 0/222 raw, 80/222 at <=20 u, 100/222 at <=36 u).
                float mdx = land.x - pt.x;
                float mdy = land.y - pt.y;
                const float mlen = std::sqrt(mdx * mdx + mdy * mdy);
                if (mlen > 1.0f) { mdx /= mlen; mdy /= mlen; }
                static constexpr float kNudges[5] = {0.0f, 12.0f, 20.0f, 28.0f, 36.0f};
                botbody::Vec3f best_land = land;
                float best_ib = 0.0f;
                for (int ni = 0; ni < 5; ++ni) {
                    const float lx = land.x + mdx * kNudges[ni];
                    const float ly = land.y + mdy * kNudges[ni];
                    const botnav::poly::Projection lp = polyg::pg_poly.project(
                        botnav::poly::V3{lx, ly, land.z}, 16.0);
                    if (!lp.ok) continue;
                    const float ib = nav_landing_inside_by(lp, lx, ly);
                    if (ib > best_ib) {
                        best_ib = ib;
                        best_land = botbody::Vec3f{lx, ly, static_cast<float>(lp.z)};
                        if (best_ib >= botjump::kMinInsideByU) break;
                    }
                }
                // Narrow waist-high planter/counter fallback: check vaulting cleanly over to targets[k + 1]
                if (best_ib < botjump::kMinInsideByU && (k + 1u) < ps.route.targets.size()) {
                    botbody::Vec3f npt{}, nland{};
                    bool nis_link = false;
                    std::uint32_t nlid = 0xFFFFFFFFu;
                    if (read_route_target(ps.route, k + 1u, &npt, &nis_link, &nlid, &nland)) {
                        const botbody::Vec3f far_pt = nis_link ? nland : npt;
                        const float fdx = far_pt.x - snap.origin.x;
                        const float fdy = far_pt.y - snap.origin.y;
                        const float fd2 = std::sqrt(fdx * fdx + fdy * fdy);
                        const float fdz = far_pt.z - snap.origin.z;
                        if (fd2 >= 48.0f && fd2 <= 215.0f && fdz <= botjump::kMaxHurdleDz &&
                            fdz >= -botjump::kMaxDropDz) {
                            const botnav::poly::Projection lp = polyg::pg_poly.project(
                                botnav::poly::V3{far_pt.x, far_pt.y, far_pt.z}, 16.0);
                            if (lp.ok) {
                                const float ib = nav_landing_inside_by(lp, far_pt.x, far_pt.y);
                                if (ib >= botjump::kMinInsideByU) {
                                    best_ib = ib;
                                    best_land = botbody::Vec3f{far_pt.x, far_pt.y, static_cast<float>(lp.z)};
                                }
                            }
                        }
                    }
                }
                float max_h_spd = 0.0f;
                if (best_ib >= botjump::kMinInsideByU && vel_aligned_for_jump(best_land, &max_h_spd)) {
                    JumpCbCtx jctx{};
                    jctx.bot_ent = bot_ent;
                    jctx.ground_ref_z = (snap.origin.z < best_land.z) ? snap.origin.z : best_land.z;
                    jctx.max_ground_z = (snap.origin.z > best_land.z) ? snap.origin.z : best_land.z;
                    botjump::JumpQueryCallbacks jcb{};
                    jcb.capsule_trace_clear = cb_jump_capsule_clear;
                    jcb.is_point_walkable = cb_jump_is_point_walkable;
                    jcb.probe_floor_z = cb_jump_probe_floor_z;
                    jcb.user = &jctx;

                    botjump::TraversalJumpIn tin{};
                    tin.pre = pre;
                    tin.kind = botjump::JUMP_HURDLE;
                    tin.takeoff = snap.origin;
                    tin.land = best_land;
                    tin.max_horiz_speed = max_h_spd;
                    tin.walk_detour_u = 0.0f;
                    tin.walk_speed_ups = cin.max_walk_speed;
                    tin.landing_inside_by = best_ib;
                    tin.barrier_dist_u = bdist;
                    tin.bypass_time_savings = true;

                    const botjump::JumpDecision dec =
                        g_jump.evaluate_traversal_jump(bot_ent, tin, btz_ptr, jcb);
                    if (commit_decision(dec)) return true;
                }
            }
            break;
        }
    }

    // ---- 3 & 4. Corridor-Bend Shortcut (JUMP_BEND) & Sparse Waist-Rail Vault-Drop (JUMP_RAIL_DROP)
    if (!in.has_target && !cur_is_link && now_ms >= g_jump_fail_backoff_ms[bot_ent] &&
        g_jump.frame_traces_used() + g_impromptu_extra_traces + 4u <= g_impromptu_trace_cap) {
        float walk_acc = 0.0f;
        botbody::Vec3f prev_p = snap.origin;
        bool has_cand = false;
        botbody::Vec3f cand_land{};
        float cand_walk_detour = 0.0f;
        float cand_ib = 0.0f;
        float cand_gain = 0.0f;
        float cand_max_h = 0.0f;
        bool cand_is_rail = false;

        auto consider_bend_pt = [&](const botbody::Vec3f& tgt, float wdist) {
            const float dx = tgt.x - snap.origin.x;
            const float dy = tgt.y - snap.origin.y;
            const float d2 = std::sqrt(dx * dx + dy * dy);
            const float dz = tgt.z - snap.origin.z;
            if (d2 < 72.0f || d2 > 215.0f) return;
            if (dz > botjump::kMaxHurdleDz || dz < -botjump::kMaxDropDz) return;
            if (wdist < 288.0f || wdist <= d2 + 100.0f) return;

            float max_h = 0.0f;
            if (!vel_aligned_for_jump(tgt, &max_h)) return;

            const float gain = wdist - d2;
            if (has_cand && gain <= cand_gain) return;

            const botnav::poly::Projection lp = polyg::pg_poly.project(
                botnav::poly::V3{tgt.x, tgt.y, tgt.z}, 16.0);
            if (!lp.ok) return;
            const float ib = nav_landing_inside_by(lp, tgt.x, tgt.y);
            if (ib < botjump::kMinInsideByU) return;

            has_cand = true;
            cand_land = botbody::Vec3f{tgt.x, tgt.y, static_cast<float>(lp.z)};
            cand_walk_detour = wdist;
            cand_ib = ib;
            cand_gain = gain;
            cand_max_h = max_h;
            cand_is_rail = (cand_land.z - snap.origin.z) < -botjump::kRailDropMinDz;
        };

        for (std::size_t k = cur_idx; k <= cur_idx + 6u && k < ps.route.targets.size(); ++k) {
            botbody::Vec3f pt{}, land{};
            bool is_link = false;
            std::uint32_t lid = 0xFFFFFFFFu;
            if (!read_route_target(ps.route, k, &pt, &is_link, &lid, &land)) break;

            const botbody::Vec3f seg_start = prev_p;
            const float walk_before = walk_acc;
            const float sx = pt.x - seg_start.x;
            const float sy = pt.y - seg_start.y;
            const float seg_len = std::sqrt(sx * sx + sy * sy);
            walk_acc += seg_len;

            if (is_link) {
                const botnav::poly::Link* L = polyg::pg_poly.link_info(lid);
                if (!L || L->kind == botnav::poly::kLadder || L->kind == botnav::poly::kPane ||
                    L->kind == botnav::poly::kCatch) {
                    break;
                }
                const float lx = land.x - pt.x;
                const float ly = land.y - pt.y;
                walk_acc += std::sqrt(lx * lx + ly * ly);
                prev_p = land;
            } else {
                prev_p = pt;
            }

            if (k == cur_idx) continue;  // skip immediate straight waypoint

            // Sample midpoint (s = 0.5) on long > 96 u walk segments so Terminal concourse/counter bends register cleanly
            if (!is_link && seg_len > 96.0f) {
                const botbody::Vec3f mid_pt{
                    0.5f * (seg_start.x + pt.x),
                    0.5f * (seg_start.y + pt.y),
                    0.5f * (seg_start.z + pt.z)};
                consider_bend_pt(mid_pt, walk_before + 0.5f * seg_len);
            }
            consider_bend_pt(is_link ? land : pt, walk_acc);
        }

        if (has_cand) {
            float blocker_h = 0.0f;
            if (cand_is_rail) {
                if (g_jump.frame_traces_used() + g_impromptu_extra_traces + 5u > g_impromptu_trace_cap) {
                    return false;
                }
                ++g_impromptu_extra_traces;
                const float p0[3] = {snap.origin.x, snap.origin.y, snap.origin.z};
                const float p1[3] = {cand_land.x, cand_land.y, cand_land.z};
                if (!trace_jump_probe_rail_blocker(p0, p1, bot_ent, &blocker_h)) {
                    g_jump_fail_backoff_ms[bot_ent] = now_ms + 400;
                    return false;  // Open ledge (no > 18 u rail blocker) walks off penalty-free
                }
            }
            JumpCbCtx jctx{};
            jctx.bot_ent = bot_ent;
            jctx.ground_ref_z = (snap.origin.z < cand_land.z) ? snap.origin.z : cand_land.z;
            jctx.max_ground_z = (snap.origin.z > cand_land.z) ? snap.origin.z : cand_land.z;
            botjump::JumpQueryCallbacks jcb{};
            jcb.capsule_trace_clear = cb_jump_capsule_clear;
            jcb.is_point_walkable = cb_jump_is_point_walkable;
            jcb.probe_floor_z = cb_jump_probe_floor_z;
            jcb.user = &jctx;

            botjump::TraversalJumpIn tin{};
            tin.pre = pre;
            tin.kind = cand_is_rail ? botjump::JUMP_RAIL_DROP : botjump::JUMP_BEND;
            tin.takeoff = snap.origin;
            tin.land = cand_land;
            tin.max_horiz_speed = cand_max_h;
            tin.walk_detour_u = cand_walk_detour;
            tin.walk_speed_ups = cin.max_walk_speed;
            tin.landing_inside_by = cand_ib;
            tin.rail_blocker_height_u = blocker_h;
            tin.bypass_time_savings = false;

            const botjump::JumpDecision dec =
                g_jump.evaluate_traversal_jump(bot_ent, tin, btz_ptr, jcb);
            if (commit_decision(dec)) return true;
            if (dec.reject == botjump::REJ_CHORD_BLOCKED ||
                dec.reject == botjump::REJ_TRIGGER_HURT ||
                dec.reject == botjump::REJ_VOID_DROP) {
                g_jump_fail_backoff_ms[bot_ent] = now_ms + 400;
            }
        }
    }

    return false;
}

// ------------------------------------------------ Native Offhands
bool seh_read_offhand_ps(std::uintptr_t cl, botoffhand::OffhandPlayerState* out) {
    *out = botoffhand::OffhandPlayerState{};
    if (!cl) return false;
    __try {
        out->weapon_state = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeaponStateR);
        out->weapon_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsWeaponTimeR);
        out->weapon_delay_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsWeaponDelayR);
        out->grenade_time_left_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsGrenadeTimeL);
        out->pm_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsPmFlags);
        out->ps_f8_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsEFlags);
        out->ps_374_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeaponFlags);
        out->perks_4ec = *reinterpret_cast<const std::uint32_t*>(cl + kPsPerks0);
        out->throwback_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsThrowbackTime);
        out->cursor_hint_ent = *reinterpret_cast<const std::uint32_t*>(cl + kPsCursorHintEnt);
        out->on_ground = (*reinterpret_cast<const std::int32_t*>(cl + kPsGroundEntity) !=
                          static_cast<std::int32_t>(botbody::kEntityNumNone));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_offhand_seh);
        *out = botoffhand::OffhandPlayerState{};
        return false;
    }
}

// Strict Stage-1 whitelist: ONLY Frag, Semtex, Concussion, Flash, Smoke, EMP.
// Explicitly returns OFFHAND_NONE for throwingknife_mp (hold)
// and ALL deployable mines/gear (claymore, bouncingbetty, c4, trophy, scrambler, radar, flare/TI).
botoffhand::OffhandWeaponDef classify_native_offhand_name(const char* name, bool is_secondary) {
    if (!name || !name[0]) return botoffhand::OffhandWeaponDef{};
    if (std::strcmp(name, "frag_grenade_mp") == 0 ||
        std::strcmp(name, "frag_grenade_short_mp") == 0) {
        auto d = botoffhand::make_iw5_frag_def();
        d.is_secondary_slot = is_secondary ? 1u : 0u;
        return d;
    }
    if (std::strcmp(name, "semtex_mp") == 0) {
        auto d = botoffhand::make_iw5_semtex_def();
        d.is_secondary_slot = is_secondary ? 1u : 0u;
        return d;
    }
    if (std::strcmp(name, "concussion_grenade_mp") == 0) {
        auto d = botoffhand::make_iw5_concussion_def();
        d.is_secondary_slot = is_secondary ? 1u : 0u;
        return d;
    }
    if (std::strcmp(name, "flash_grenade_mp") == 0) {
        auto d = botoffhand::make_iw5_flash_def();
        d.is_secondary_slot = is_secondary ? 1u : 0u;
        return d;
    }
    if (std::strcmp(name, "smoke_grenade_mp") == 0) {
        auto d = botoffhand::make_iw5_smoke_def();
        d.is_secondary_slot = is_secondary ? 1u : 0u;
        return d;
    }
    if (std::strcmp(name, "emp_grenade_mp") == 0) {
        auto d = botoffhand::make_iw5_emp_def();
        d.is_secondary_slot = is_secondary ? 1u : 0u;
        return d;
    }
    return botoffhand::OffhandWeaponDef{};
}

// DB3-verified 0x42dc10 / 0x438500 / 0x41cd50 SEH offhand weapon & WeaponDef resolver:
// ps+0x368 (primary) / ps+0x36c (secondary) store offhandClass enums; scan ps+0x274[15] for
// WeaponDef+0x40 == offhandClass with clip ammo > 0 in ps+0x40c, then read int32 +0x4fc/+0x500/+0x504!
bool seh_resolve_bot_offhand(std::uintptr_t cl, bool want_secondary,
                             botoffhand::OffhandWeaponDef* out_def,
                             int* out_ammo) {
    *out_def = botoffhand::OffhandWeaponDef{};
    *out_ammo = 0;
    if (!cl) return false;
    __try {
        const std::int32_t oh_class = *reinterpret_cast<const std::int32_t*>(
            cl + (want_secondary ? kPsOffhandSecond : kPsOffhandPrimary));
        if (oh_class <= 0) return false;

        for (int i = 0; i < kPsWeapSlots; ++i) {
            const std::uint32_t wid = *reinterpret_cast<const std::uint32_t*>(
                cl + kPsWeapsEquipped + static_cast<std::uintptr_t>(i) * 4u);
            const std::uint32_t idx = wid & 0xFFu;
            if (idx == 0u) continue;
            const auto wd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + idx * 4u);
            if (!wd_ptr) continue;
            if (*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdOffhandClass) != oh_class) continue;

            // Check live clip ammo in ps+0x40c (DB3 0x41cd50 / 0x42e560)
            const std::uint32_t shared_key = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedClipKey);
            const std::uint32_t key = (shared_key != 0u) ? shared_key : wid;
            int ammo = 0;
            for (int k = 0; k < kPsAmmoClipSlots; ++k) {
                const std::uintptr_t row = cl + kPsAmmoClipBase + static_cast<std::uintptr_t>(k) * 12u;
                const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                if (rw == key) {
                    ammo = *reinterpret_cast<const int*>(row + 4u);
                    break;
                }
                if (ammo == 0 && (rw & 0xFFu) == idx) {
                    ammo = *reinterpret_cast<const int*>(row + 4u);
                }
            }
            if (ammo <= 0) continue;

            const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + idx * 4u);
            const char* nm = wcd_ptr ? *reinterpret_cast<const char* const*>(wcd_ptr) : nullptr;
            char name_buf[96] = {};
            if (nm) {
                std::size_t n = 0u;
                while (n + 1u < sizeof(name_buf) && nm[n] != '\0') {
                    name_buf[n] = nm[n];
                    ++n;
                }
                name_buf[n] = '\0';
            }

            botoffhand::OffhandWeaponDef def = classify_native_offhand_name(name_buf, want_secondary);
            if (def.kind == botoffhand::OFFHAND_NONE) {
                // Deployable mine/gear or throwingknife_mp -> keep OFFHAND_NONE (strict gate!)
                return false;
            }

            // Overlay DB3-verified live WeaponDef int32 speeds (+0x4fc/+0x500/+0x504 -- NOT float!),
            // fuse/pin_pull ms (+0x2e0/+0x264), and uint8 flags (+0x779/+0x792/+0x793/+0x79a).
            const std::int32_t ps_i = *reinterpret_cast<const std::int32_t*>(wd_ptr + kWdProjSpeedI);
            const std::int32_t psu_i = *reinterpret_cast<const std::int32_t*>(wd_ptr + kWdProjSpeedUpI);
            const std::int32_t psf_i = *reinterpret_cast<const std::int32_t*>(wd_ptr + kWdProjSpeedFwdI);
            const std::int32_t fuse_i = *reinterpret_cast<const std::int32_t*>(wd_ptr + kWdFuseTimeMs);
            const std::int32_t pull_i = *reinterpret_cast<const std::int32_t*>(wd_ptr + kWdPinPullMs);
            if (ps_i > 50 && ps_i < 5000) def.projectile_speed_i = ps_i;
            if (psu_i >= -500 && psu_i <= 1000) def.projectile_speed_up_i = psu_i;
            if (psf_i >= -500 && psf_i <= 1000) def.projectile_speed_fwd_i = psf_i;
            if (fuse_i > 100 && fuse_i <= 15000) def.fuse_time_ms = fuse_i;
            if (pull_i >= 0 && pull_i <= 3000) def.pin_pull_ms = pull_i;
            def.cook_off_hold = *reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdCookOffHold) ? 1u : 0u;
            def.skip_state18_hold = *reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdSkipState18) ? 1u : 0u;
            def.requires_on_ground = *reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdRequiresGround) ? 1u : 0u;
            def.non_cook_cancel = *reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdNonCookCancel) ? 1u : 0u;
            def.is_secondary_slot = want_secondary ? 1u : 0u;

            *out_def = def;
            *out_ammo = ammo;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_offhand_seh);
        *out_def = botoffhand::OffhandWeaponDef{};
        *out_ammo = 0;
        return false;
    }
}

struct OffhandTraceCtx {
    int bot_ent = 0x7ff;
    int bot_team = 0;
    bool teambased = true;
};

// POD-only SEH wrapper around 0x50cfb0 (zero-extent point trace, mask 0x02806091)
bool seh_offhand_trace_raw(unsigned char raw[128], const float a[3], const float b[3],
                           int pass_ent, std::uint32_t mask, bool* out_is_glass) {
    *out_is_glass = false;
    __try {
        sightg::kBulletTrace(raw, a, b, pass_ent, static_cast<int>(mask), 0);
        std::uint32_t sflags = 0u;
        std::memcpy(&sflags, raw + 0x10, 4);
        const char* sname = sightg::kSurfaceName(static_cast<int>((sflags >> 20) & 0x1fu));
        if (sname && std::strcmp(sname, "glass") == 0) {
            *out_is_glass = true;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_offhand_seh);
        return false;
    }
}

botoffhand::PointTraceHit cb_offhand_point_trace(const botoffhand::Vec3f& a, const botoffhand::Vec3f& b,
                                                 std::uint32_t mask, void* user) {
    botoffhand::PointTraceHit out{};
    const auto* ctx = static_cast<const OffhandTraceCtx*>(user);
    const int pass_ent = ctx ? ctx->bot_ent : 0x7ff;
    alignas(16) unsigned char raw[128] = {};
    const float fa[3] = {a.x, a.y, a.z};
    const float fb[3] = {b.x, b.y, b.z};
    bool is_glass = false;
    ++g_offhand_traces;
    if (!seh_offhand_trace_raw(raw, fa, fb, pass_ent, mask, &is_glass)) {
        // Fail closed on SEH fault!
        out.hit = true;
        out.startsolid = true;
        out.fraction = 0.0f;
        out.pos = a;
        return out;
    }
    float frac = 1.0f;
    float norm[3] = {0.0f, 0.0f, 1.0f};
    std::uint32_t contents = 0u;
    std::int32_t hit_type = 0;
    std::uint16_t hit_id = 0x7ffu;
    std::memcpy(&frac, raw + 0x00, 4);
    std::memcpy(norm, raw + 0x04, 12);
    std::memcpy(&contents, raw + 0x14, 4);
    std::memcpy(&hit_type, raw + 0x1c, 4);
    std::memcpy(&hit_id, raw + 0x20, 2);
    const bool allsolid = (raw[0x28] != 0u);
    const bool startsolid = (raw[0x29] != 0u);

    out.startsolid = allsolid || startsolid;
    out.fraction = out.startsolid ? 0.0f : fastmove::clampf(frac, 0.0f, 1.0f);
    out.hit = out.startsolid || (out.fraction < 1.0f);
    out.pos = botoffhand::Vec3f{
        a.x + (b.x - a.x) * out.fraction,
        a.y + (b.y - a.y) * out.fraction,
        a.z + (b.z - a.z) * out.fraction,
    };
    out.normal = botoffhand::Vec3f{norm[0], norm[1], norm[2]};
    out.contents = contents;
    out.hit_glass = out.hit && is_glass;
    out.hit_clipmissile = out.hit && ((contents & 0x80u) != 0u);
    if (out.hit && hit_type == 1 && ctx && ctx->teambased &&
        hit_id < botbody::kBotBodyMaxSlots && static_cast<int>(hit_id) != pass_ent) {
        const auto& es = eyesg::g_eyes.snap(static_cast<int>(hit_id));
        if (es.active && es.alive && es.team == ctx->bot_team) {
            out.hit_friendly_body = true;
        }
    }
    return out;
}

// helper: zone lookup callback for evaluate_flush_cover (12 s zone lockout).
std::uint8_t cb_offhand_zone_of_point(const botoffhand::Vec3f& pt, void* user) {
    (void)user;
    return beliefg::zone_of_pos(pt.x, pt.y, pt.z);
}

// Track 2D.3 helper: .bna walkability + hard-ledge guard for evaluate_missile_evasion().
bool cb_evasion_walkable(const botoffhand::Vec3f& from, const botoffhand::Vec3f& to, void* user) {
    if (polyg::pg_loaded) {
        const botlegs::Floor fl = legs_floor_at(botlegs::V3{to.x, to.y, to.z});
        if (!fl.ok) return false;
        if ((from.z - fl.z) > botoffhand::kMaxSafeDropU) return false;
        return true;
    }
    const botoffhand::Vec3f top{to.x, to.y, to.z + 36.0f};
    const botoffhand::Vec3f bot{to.x, to.y, to.z - botoffhand::kMaxSafeDropU};
    const botoffhand::PointTraceHit fh =
        cb_offhand_point_trace(top, bot, botoffhand::kBlastLosTraceMask, user);
    return fh.hit && !fh.startsolid;
}

// Track 2D.3 once-per-50ms-frame SEH scan of live Frag / Semtex ET_MISSILE entities (DB3 0x512fa0/0x5132e0/0x533bd0).
// Dormant (0 overhead) when bots_native_offhand == 0 or bots_nade_tempo == 0.
void scan_live_missiles_50ms(std::int32_t now_ms) {
    if (!g_ready || (!g_native_offhand_on && !g_missile_evasion_on) || g_nade_tempo == 0u) {
        g_live_missile_count = 0u;
        g_live_missiles_ms = now_ms;
        return;
    }
    if (g_live_missiles_ms == now_ms) return;
    g_live_missiles_ms = now_ms;
    g_live_missile_count = 0u;
    std::uint32_t count = 0u;
    __try {
        for (int entnum = static_cast<int>(botbody::kBotBodyMaxSlots); entnum < kMaxWorldEnts; ++entnum) {
            const std::uintptr_t ent = kGEntitiesBase + static_cast<std::uintptr_t>(entnum) * kGEntityStride;
            if (*reinterpret_cast<const std::uint8_t*>(ent + kEntInuse) == 0u) continue;
            if (*reinterpret_cast<const std::int32_t*>(ent + kEntEType) != kETMissile) continue;
            const std::int32_t nextthink = *reinterpret_cast<const std::int32_t*>(ent + kEntNextThink);
            const std::int32_t fuse_left = nextthink - now_ms;
            if (fuse_left <= 0 || fuse_left > 15000) continue;

            const std::uint32_t wid = *reinterpret_cast<const std::uint32_t*>(ent + kEntWeapon);
            const std::uint32_t idx = wid & 0xFFu;
            if (idx == 0u) continue;
            const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + idx * 4u);
            const char* nm = wcd_ptr ? *reinterpret_cast<const char* const*>(wcd_ptr) : nullptr;
            if (!nm) continue;
            char name_buf[64] = {};
            std::size_t n = 0u;
            while (n + 1u < sizeof(name_buf) && nm[n] != '\0') {
                name_buf[n] = nm[n];
                ++n;
            }
            name_buf[n] = '\0';
            const botoffhand::OffhandWeaponDef def = classify_native_offhand_name(name_buf, false);
            if (def.kind != botoffhand::OFFHAND_FRAG && def.kind != botoffhand::OFFHAND_SEMTEX) continue;

            CachedLiveMissile& cm = g_live_missiles[count];
            cm = CachedLiveMissile{};
            cm.info.ent_num = entnum;
            const std::uint16_t parent_raw = *reinterpret_cast<const std::uint16_t*>(ent + kEntParent);
            cm.info.owner_ent = (parent_raw > 0u) ? (static_cast<int>(parent_raw) - 1) : -1;
            cm.info.kind = def.kind;
            cm.info.pos.x = *reinterpret_cast<const float*>(ent + kEntOrigin);
            cm.info.pos.y = *reinterpret_cast<const float*>(ent + kEntOrigin + 4u);
            cm.info.pos.z = *reinterpret_cast<const float*>(ent + kEntOrigin + 8u);
            cm.info.vel.x = *reinterpret_cast<const float*>(ent + kEntTrDelta);
            cm.info.vel.y = *reinterpret_cast<const float*>(ent + kEntTrDelta + 4u);
            cm.info.vel.z = *reinterpret_cast<const float*>(ent + kEntTrDelta + 8u);
            cm.info.blast_radius_u = (def.blast_radius_u > 32.0f) ? def.blast_radius_u : 256.0f;
            cm.info.fuse_left_ms = fuse_left;
            const std::int32_t tr_type = *reinterpret_cast<const std::int32_t*>(ent + kEntTrType);
            const float v2 = cm.info.vel.x * cm.info.vel.x + cm.info.vel.y * cm.info.vel.y + cm.info.vel.z * cm.info.vel.z;
            cm.info.stuck = (def.kind == botoffhand::OFFHAND_SEMTEX) && (tr_type == 0 || v2 < 4.0f);
            cm.team = *reinterpret_cast<const std::int32_t*>(ent + kEntMissileTeam);
            ++count;
            if (count >= botoffhand::kMaxLiveMissiles) break;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_offhand_seh);
    }
    g_live_missile_count = count;
}

void fill_offhand_allies(int bot_ent, int bot_team, botoffhand::Vec3f* out_allies, std::uint32_t* out_count) {
    std::uint32_t n = 0u;
    if (g_teambased && (bot_team == 1 || bot_team == 2)) {
        for (int si = 0; si < botnav::eyes::kMaxEnts && n < botoffhand::kMaxAlliesCheck; ++si) {
            if (si == bot_ent) continue;
            const auto& psn = eyesg::g_eyes.snap(si);
            if (!psn.active || !psn.alive || psn.team != bot_team) continue;
            out_allies[n++] = botoffhand::Vec3f{psn.origin.x, psn.origin.y, psn.origin.z + 36.0f};
        }
    }
    *out_count = n;
}

void populate_btz_doorway_and_sky(int bot_ent, const botoffhand::Vec3f& eye,
                                  const botoffhand::Vec3f& target,
                                  botoffhand::OffhandSolveIn& sin) {
    sin.sky_exposure = 0.5f;
    sin.doorway = botoffhand::DoorwayOpening{};
    if (!btzg::g_btz.loaded()) return;

    const std::uint8_t bz = beliefg::observer_zone_of_ent(bot_ent);
    if (const auto* zd = btzg::g_btz.zone(bz)) {
        sin.sky_exposure = zd->sky_exposure;
    }

    const float tdx = target.x - eye.x;
    const float tdy = target.y - eye.y;
    const float tdist = std::sqrtf(tdx * tdx + tdy * tdy);
    if (tdist < 96.0f) return;
    const float dir_x = tdx / tdist;
    const float dir_y = tdy / tdist;

    const std::uint8_t tz = beliefg::zone_of_pos(target.x, target.y, target.z);
    const std::uint8_t check_zones[2] = {bz, tz};
    float best_score = 1e9f;
    for (int zi = 0; zi < 2; ++zi) {
        if (zi == 1 && check_zones[1] == check_zones[0]) continue;
        const auto sl = btzg::g_btz.exit_slice(check_zones[zi]);
        for (std::size_t ei = 0; ei < sl.second; ++ei) {
            const auto& ex = sl.first[ei];
            // Skip synthetic Voronoi/Vis cuts — only thread real doorways!
            if ((ex.flags & (botnav::btz::kExitFlagVoronoiCut | botnav::btz::kExitFlagVisCut)) != 0u) continue;
            if (ex.width_u < 16.0f) continue;
            const float ex_dx = ex.center[0] - eye.x;
            const float ex_dy = ex.center[1] - eye.y;
            const float along = ex_dx * dir_x + ex_dy * dir_y;
            if (along < 40.0f || along > tdist - 24.0f) continue;
            const float lat = std::fabsf(ex_dx * (-dir_y) + ex_dy * dir_x);
            if (lat > 96.0f) continue;
            const float score = lat + 0.15f * std::fabsf(along - 0.5f * tdist);
            if (score < best_score) {
                best_score = score;
                sin.doorway.valid = true;
                sin.doorway.floor_center = botoffhand::Vec3f{ex.center[0], ex.center[1], ex.center[2]};
                sin.doorway.interior_floor = botoffhand::Vec3f{
                    ex.center[0] + dir_x * 56.0f,
                    ex.center[1] + dir_y * 56.0f,
                    ex.center[2],
                };
                sin.doorway.exit_flags = ex.flags;
            }
        }
    }
}

// populate 1-2 inner-doorframe wall-bank candidates when direct line
// to target center is wall-blocked (for Frag, Flash, Concussion — NEVER Semtex/Smoke!).
void populate_offhand_doorframe_banks(const botoffhand::Vec3f& eye_v,
                                      botoffhand::OffhandSolveIn& sin,
                                      OffhandTraceCtx& tctx) {
    sin.far_wall_count = 0u;
    if (!botoffhand::can_use_wall_bank(sin.def)) return;
    const float dx = sin.target.x - eye_v.x;
    const float dy = sin.target.y - eye_v.y;
    const float d2 = std::sqrtf(dx * dx + dy * dy);
    if (d2 < 140.0f) return;
    const float inv = 1.0f / d2;

    auto push_bank = [&](const botoffhand::PointTraceHit& bh, float in_x, float in_y) {
        if (sin.far_wall_count >= botoffhand::kMaxFarWallBanks) return;
        if (!bh.hit || bh.startsolid || bh.hit_glass || bh.hit_clipmissile) return;
        if (std::fabsf(bh.normal.z) >= 0.35f) return;
        const float face = bh.normal.x * (-in_x) + bh.normal.y * (-in_y);
        if (face <= 0.25f) return;
        sin.far_wall_banks[sin.far_wall_count].wall_pos = bh.pos;
        sin.far_wall_banks[sin.far_wall_count].wall_normal = bh.normal;
        ++sin.far_wall_count;
    };

    // Quick direct-line wall-block check before spending doorway bank probes
    const botoffhand::Vec3f tgt_mid{sin.target.x, sin.target.y, sin.target.z + 36.0f};
    const botoffhand::PointTraceHit dh =
        cb_offhand_point_trace(eye_v, tgt_mid, botoffhand::kFlightTraceMask, &tctx);
    const bool direct_blocked = dh.hit && !dh.startsolid && !dh.hit_glass;

    if (direct_blocked && sin.doorway.valid) {
        const float ddx = sin.doorway.floor_center.x - eye_v.x;
        const float ddy = sin.doorway.floor_center.y - eye_v.y;
        const float dd2 = std::sqrtf(ddx * ddx + ddy * ddy);
        if (dd2 >= 48.0f) {
            const float dinv = 1.0f / dd2;
            const float ux = ddx * dinv;
            const float uy = ddy * dinv;
            const botoffhand::Vec3f door_mid{
                sin.doorway.floor_center.x, sin.doorway.floor_center.y, sin.doorway.floor_center.z + 44.0f};
            // Probe 1: inner far wall straight through doorway opening
            const botoffhand::Vec3f far_end{
                door_mid.x + ux * 220.0f, door_mid.y + uy * 220.0f, door_mid.z};
            push_bank(cb_offhand_point_trace(door_mid, far_end, botoffhand::kFlightTraceMask, &tctx), ux, uy);

            // Probe 2: inner side doorframe wall on opposite side of target so bounce deflects toward target
            const float cross_z = ux * (sin.target.y - door_mid.y) - uy * (sin.target.x - door_mid.x);
            const float side_s = (cross_z >= 0.0f) ? -1.0f : 1.0f;
            const float px = -uy * side_s;
            const float py = ux * side_s;
            const float bx = ux * 0.7071f + px * 0.7071f;
            const float by = uy * 0.7071f + py * 0.7071f;
            const botoffhand::Vec3f side_end{
                door_mid.x + bx * 180.0f, door_mid.y + by * 180.0f, door_mid.z};
            push_bank(cb_offhand_point_trace(door_mid, side_end, botoffhand::kFlightTraceMask, &tctx), bx, by);
        }
    }

    // Legacy Opinion 2 far-wall fallback for Frag when doorway probes found nothing
    if (sin.far_wall_count == 0u && sin.def.kind == botoffhand::OFFHAND_FRAG && d2 >= 180.0f) {
        const botoffhand::Vec3f probe_a{sin.target.x, sin.target.y, sin.target.z + 36.0f};
        const botoffhand::Vec3f probe_b{
            sin.target.x + dx * inv * 220.0f,
            sin.target.y + dy * inv * 220.0f,
            sin.target.z + 36.0f,
        };
        push_bank(cb_offhand_point_trace(probe_a, probe_b, botoffhand::kFlightTraceMask, &tctx), dx * inv, dy * inv);
    }
}

bool check_pending_offhand_hold(int bot_ent, const botbody::Vec3f& origin, int now_ms, bool ff_on) {
    const botoffhand::Vec3f bp{origin.x, origin.y, origin.z + 36.0f};
    for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
        const auto& h = g_pending_hazards[i];
        if (h.thrower_ent < 0 || now_ms >= h.expires_ms) continue;
        if (botoffhand::should_hold_for_pending_hazard(bot_ent, bp, h, now_ms, ff_on)) {
            return true;
        }
    }
    return false;
}

void log_peek_throw_report(const char* tag, const char* why) {
    std::uint64_t held_now = 0u;
    std::uint64_t throws_now = 0u;
    for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
        if (g_held_throw[i].active) ++held_now;
        if (g_offhand_track[i].active) ++throws_now;
    }
    const auto u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    // corr_ok is the corridor's own count of landings after being in the air, for every kind of impromptu jump.
    out_fmt("pxt %s why %s guard %d imp %d oh %d peek_launched %llu peek_dropped %llu "
            "peek_jumped %llu peek_in_throw_jumped %llu corr_ok %llu "
            "peek_in_throw %llu peek_in_ws %llu throw_in_peek %llu "
            "blocked_peek %llu blocked_peek_throws %llu blocked_throw %llu "
            "held_used %llu held_expired %llu held_cleared %llu held_now %llu balanced %d",
            tag ? tag : "summary", why ? why : "-", g_peek_throw_guard_on ? 1 : 0,
            g_impromptu_jump_on ? 1 : 0, g_native_offhand_on ? 1 : 0,
            u(g_pxt.peek_launched), u(g_pxt.peek_dropped),
            u(g_pxt.peek_jumped), u(g_pxt.peek_in_throw_jumped), u(g_corridor.stats().impromptu_ok),
            u(g_pxt.peek_in_throw), u(g_pxt.peek_in_ws), u(g_pxt.throw_in_peek),
            u(g_pxt.blocked_peek), u(g_pxt.blocked_peek_throws), u(g_pxt.blocked_throw),
            u(g_pxt.held_used), u(g_pxt.held_expired), u(g_pxt.held_cleared), u(held_now),
            botpxt::held_balances(g_pxt, held_now) ? 1 : 0);
    const auto row = [&](const char* what, const std::uint64_t (&a)[kOhKinds]) {
        out_fmt("oh_kinds %s why %s %s none %llu frag %llu semtex %llu stun %llu flash %llu smoke %llu emp %llu "
                "throwback %llu", tag ? tag : "summary", why ? why : "-", what,
                u(a[0]), u(a[1]), u(a[2]), u(a[3]), u(a[4]), u(a[5]), u(a[6]), u(a[7]));
    };
    row("started", g_oh_start_kind);
    row("thrown", g_oh_thrown_kind);
    row("kept", g_oh_kept_kind);
    row("unknown", g_oh_unknown_kind);
    // All kinds together: started = thrown + kept + unknown + running. A map end or reset leaves running throws here.
    out_fmt("oh_kinds %s why %s running %llu", tag ? tag : "summary", why ? why : "-", u(throws_now));
}

void log_flash_limit_report(const char* tag, const char* why) {
    const auto u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    const botflash::Counters& c = g_flash_limit.c;
    out_fmt("flash_limit %s why %s on %d started %llu released %llu cancelled %llu superseded %llu cleared %llu "
            "expired %llu open %llu refused %llu refused_zone %llu refused_team %llu "
            "would %llu would_zone %llu would_team %llu balanced %d",
            tag ? tag : "summary", why ? why : "-", g_flash_limit_on ? 1 : 0,
            u(c.started), u(c.released), u(c.cancelled), u(c.superseded), u(c.cleared),
            u(c.expired), u(botflash::open_count(g_flash_limit)), u(c.refused), u(c.refused_zone),
            u(c.refused_team), u(c.would), u(c.would_zone), u(c.would_team),
            botflash::balances(g_flash_limit) ? 1 : 0);
}

void flash_limit_new_round() {
    botflash::new_round(g_flash_limit);
    out_fmt("fl_round t %d", level_time());
}

// steps and losses count with the switch off too. f* = searches by result, l* = steps by look.
void log_lost_sight_report(const char* tag, const char* why) {
    const auto u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    const botlost::Counters& c = g_lost_c;
    out_fmt("lost_sight %s why %s on %d steps %llu busy %llu losses %llu look_taken %llu searches %llu rays %llu "
            "kept %llu fnone %llu fspot %llu fpath %llu ftop %llu fcorner %llu fside %llu "
            "lnone %llu lspot %llu lpath %llu ltop %llu lcorner %llu lside %llu free_moves %llu carefuls %llu",
            tag ? tag : "summary", why ? why : "-", g_native_body_on ? 1 : 0, u(c.steps), u(c.busy), u(c.losses),
            u(c.look_taken), u(c.searches), u(c.rays), u(c.kept), u(c.found[0]), u(c.found[1]), u(c.found[2]),
            u(c.found[3]), u(c.found[4]), u(c.found[5]), u(c.looks[0]), u(c.looks[1]), u(c.looks[2]),
            u(c.looks[3]), u(c.looks[4]), u(c.looks[5]), u(c.free_moves), u(c.carefuls));
}

void log_offhand_report(const char* tag, const char* why) {
    log_peek_throw_report(tag, why);
    log_flash_limit_report(tag, why);
    log_lost_sight_report(tag, why);
    out_fmt("lane_stack %s why %s lanes %llu pairs %llu stacked %llu", tag ? tag : "summary", why ? why : "-",
            static_cast<unsigned long long>(g_lane_c.lanes), static_cast<unsigned long long>(g_lane_c.pairs),
            static_cast<unsigned long long>(g_lane_c.stacked));
    out_fmt("room_check %s why %s on %d could %llu safe %llu cut_busy %llu cut_turn %llu started %llu sent %llu "
            "wall %llu", tag ? tag : "summary", why ? why : "-", g_native_body_on ? 1 : 0,
            static_cast<unsigned long long>(g_rooms_c.could), static_cast<unsigned long long>(g_rooms_c.safe),
            static_cast<unsigned long long>(g_rooms_c.cut_busy), static_cast<unsigned long long>(g_rooms_c.cut_turn),
            static_cast<unsigned long long>(g_rooms_c.started), static_cast<unsigned long long>(g_rooms_c.sent),
            static_cast<unsigned long long>(g_rooms_c.wall));
    out_fmt("arrival_crouch %s why %s on %d walk %llu could %llu end_target %llu end_busy %llu end_goal %llu "
            "end_other %llu started %llu held %llu crouched %llu", tag ? tag : "summary", why ? why : "-",
            g_arrival_crouch_on ? 1 : 0, static_cast<unsigned long long>(g_arrive_c.walk),
            static_cast<unsigned long long>(g_arrive_c.could),
            static_cast<unsigned long long>(g_arrive_c.end_target),
            static_cast<unsigned long long>(g_arrive_c.end_busy),
            static_cast<unsigned long long>(g_arrive_c.end_goal),
            static_cast<unsigned long long>(g_arrive_c.end_other),
            static_cast<unsigned long long>(g_arrive_c.started), static_cast<unsigned long long>(g_arrive_c.held),
            static_cast<unsigned long long>(g_arrive_crouched));
    out_fmt("human_gunplay_v2 %s why %s on %d", tag ? tag : "summary", why ? why : "-",
            g_human_gunplay_v2_on ? 1 : 0);
    out_fmt("foresight %s why %s on %d slates %llu merges %llu evicts %llu transfers %llu sprint_drops %llu "
            "sandwiches %llu trades %llu pre_ads %llu readiness_pauses %llu util_reqs %llu clears %llu buddy_disc %llu",
            tag ? tag : "summary", why ? why : "-", g_foresight_on ? 1 : 0,
            static_cast<unsigned long long>(g_foresight_c.cues_added),
            static_cast<unsigned long long>(g_foresight_c.cues_merged),
            static_cast<unsigned long long>(g_foresight_c.cues_evicted),
            static_cast<unsigned long long>(g_foresight_c.post_kill_transfers),
            static_cast<unsigned long long>(g_foresight_c.sprint_drops),
            static_cast<unsigned long long>(g_foresight_c.sandwich_isolates),
            static_cast<unsigned long long>(g_foresight_c.sandwich_trades),
            static_cast<unsigned long long>(g_foresight_c.near_pre_ads),
            static_cast<unsigned long long>(g_foresight_c.readiness_pauses),
            static_cast<unsigned long long>(g_foresight_c.util_requests),
            static_cast<unsigned long long>(g_foresight_c.spot_clears),
            static_cast<unsigned long long>(g_foresight_c.buddy_discounts));
    const auto vc = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    out_fmt("view_hold %s why %s on %d steps %llu none %llu mover %llu held %llu reseeds %llu view_pairs %llu "
            "view_big %llu none_pairs %llu none_big %llu held_pairs %llu held_big %llu",
            tag ? tag : "summary", why ? why : "-", g_native_body_on ? 1 : 0, vc(g_view_c.steps), vc(g_view_c.none),
            vc(g_view_c.mover), vc(g_view_c.held), vc(g_view_c.reseeds), vc(g_view_c.pairs[0]), vc(g_view_c.big[0]),
            vc(g_view_c.pairs[1]), vc(g_view_c.big[1]), vc(g_view_c.pairs[2]), vc(g_view_c.big[2]));
    out_fmt("mover_seed %s why %s on %d steps %llu first %llu kept %llu kept_far %llu fresh %llu seeds %llu "
            "next %llu next_big %llu faults %llu",
            tag ? tag : "summary", why ? why : "-", g_mover_seed_on ? 1 : 0, vc(g_seed_c.steps), vc(g_seed_c.first),
            vc(g_seed_c.kept), vc(g_seed_c.kept_far), vc(g_seed_c.fresh), vc(g_seed_c.seeds), vc(g_seed_c.next),
            vc(g_seed_c.next_big), vc(g_seed_c.faults));
    out_fmt("peek_recent %s why %s on %d corners %llu old_yes %llu new_yes %llu differs %llu",
            tag ? tag : "summary", why ? why : "-", g_peek_recent_on ? 1 : 0,
            static_cast<unsigned long long>(g_peek_recent.corners),
            static_cast<unsigned long long>(g_peek_recent.old_yes),
            static_cast<unsigned long long>(g_peek_recent.new_yes),
            static_cast<unsigned long long>(g_peek_recent.differs));
    out_fmt("route_opps %s why %s alive_steps %llu routes %llu too_short %llu in_fight %llu no_info %llu "
            "too_soon %llu opportunities %llu", tag ? tag : "summary", why ? why : "-",
            static_cast<unsigned long long>(g_opps_c.alive_steps), static_cast<unsigned long long>(g_opps_c.routes),
            static_cast<unsigned long long>(g_opps_c.too_short), static_cast<unsigned long long>(g_opps_c.in_fight),
            static_cast<unsigned long long>(g_opps_c.no_info), static_cast<unsigned long long>(g_opps_c.too_soon),
            static_cast<unsigned long long>(g_opps_c.opportunities));
    const auto lc = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    out_fmt("fight_legs %s why %s on %d fights %llu not_mine %llu advance %llu step %llu hold %llu changes %llu "
            "early %llu steps %llu short_steps %llu no_safe %llu biased %llu floors %llu worst_floors %llu us %lld "
            "worst_us %lld stalled %llu stalled_ads %llu stalled_hip %llu jumpshots %llu dropshots %llu stance_combo %llu",
            tag ? tag : "summary", why ? why : "-", g_native_corridor_on ? 1 : 0, lc(g_legs_c.fights),
            lc(g_legs_c.answers[0]), lc(g_legs_c.answers[1]), lc(g_legs_c.answers[2]), lc(g_legs_c.answers[3]),
            lc(g_legs_c.changes), lc(g_legs_c.early), lc(g_legs_c.steps), lc(g_legs_c.short_steps),
            lc(g_legs_c.no_safe), lc(g_legs_c.biased), lc(g_legs_c.floors), lc(g_legs_c.worst_floors), g_legs_us,
            g_legs_us_worst, lc(g_legs_c.stalled), lc(g_legs_c.stalled_ads), lc(g_legs_c.stalled_hip),
            lc(g_legs_jumpshots), lc(g_legs_dropshots), lc(g_legs_stance_combo));
    out_fmt("trade_gap %s why %s on %d approaches %llu allowed %llu swaps %llu seen %llu hit %llu urgent %llu "
            "gone %llu stuck %llu route %llu steps %llu stacked %llu band %llu other_steps %llu other_stacked %llu "
            "slowed %llu spent %llu lost_ms %.0f worst_ms %.0f sprinted %llu us %lld worst_us %lld "
            "may_yes %llu may_all %llu",
            tag ? tag : "summary", why ? why : "-", g_native_corridor_on ? 1 : 0,
            static_cast<unsigned long long>(g_gap_c.approaches), static_cast<unsigned long long>(g_gap_c.allowed),
            static_cast<unsigned long long>(g_gap_c.swaps), static_cast<unsigned long long>(g_gap_c.ended[0]),
            static_cast<unsigned long long>(g_gap_c.ended[1]), static_cast<unsigned long long>(g_gap_c.ended[2]),
            static_cast<unsigned long long>(g_gap_c.ended[3]), static_cast<unsigned long long>(g_gap_c.ended[4]),
            static_cast<unsigned long long>(g_gap_c.ended[5]), static_cast<unsigned long long>(g_gap_c.steps),
            static_cast<unsigned long long>(g_gap_c.stacked), static_cast<unsigned long long>(g_gap_c.band),
            static_cast<unsigned long long>(g_gap_c.other_steps),
            static_cast<unsigned long long>(g_gap_c.other_stacked), static_cast<unsigned long long>(g_gap_c.slowed),
            static_cast<unsigned long long>(g_gap_c.spent), std::ceil(static_cast<double>(g_gap_c.lost_ms)),
            std::ceil(static_cast<double>(g_gap_c.worst_ms)), static_cast<unsigned long long>(g_gap_c.sprinted),
            g_gap_us, g_gap_us_worst, static_cast<unsigned long long>(g_gap_may_yes),
            static_cast<unsigned long long>(g_gap_may_all));
    const auto& st = g_offhand.stats();
    std::uint64_t exec_throws = 0u, exec_dumps = 0u, exec_s21 = 0u;
    read_total_offhand_exec_telemetry(&exec_throws, &exec_dumps, &exec_s21);
    botbody::BotBodyApiV5* api = resolve_api();
    //  Report single-edge 3ms exec_dumps separately from 50ms solver_dumps (zero double-count!).
    out_fmt("offhand %s why %s on %d api %d "
            "offhand_solves %llu offhand_accepted %llu offhand_throws %llu "
            "offhand_cancels %llu offhand_dumps %llu solver_dumps %llu offhand_state21_blocks %llu "
            "offhand_self_harm %llu offhand_seh %ld offhand_traces %llu offhand_us_worst %lld "
            "rej_budg %llu rej_pre %llu rej_sh %llu rej_sf %llu rej_ff %llu "
            "rej_gl %llu rej_cm %llu rej_fb %llu rej_fuse %llu rej_blk %llu banks %llu",
            tag ? tag : "summary", why ? why : "-",
            g_native_offhand_on ? 1 : 0, api ? 1 : 0,
            static_cast<unsigned long long>(st.solves_requested),
            static_cast<unsigned long long>(st.solves_accepted),
            static_cast<unsigned long long>(exec_throws),
            static_cast<unsigned long long>(st.cancels_issued),
            static_cast<unsigned long long>(exec_dumps),
            static_cast<unsigned long long>(st.emergency_dumps_issued),
            static_cast<unsigned long long>(exec_s21),
            static_cast<unsigned long long>(g_offhand_self_harm),
            g_offhand_seh,
            static_cast<unsigned long long>(g_offhand_traces),
            g_offhand_us_worst,
            static_cast<unsigned long long>(st.solves_rej_budget),
            static_cast<unsigned long long>(st.solves_rej_precond),
            static_cast<unsigned long long>(st.solves_rej_self_harm),
            static_cast<unsigned long long>(st.solves_rej_self_flash),
            static_cast<unsigned long long>(st.solves_rej_ff),
            static_cast<unsigned long long>(st.solves_rej_glass),
            static_cast<unsigned long long>(st.solves_rej_clipmissile),
            static_cast<unsigned long long>(st.solves_rej_friendly_body),
            static_cast<unsigned long long>(st.solves_rej_fuse),
            static_cast<unsigned long long>(st.solves_rej_blocked),
            static_cast<unsigned long long>(st.wall_bank_attempts));
}

void step_native_offhand_50ms(int bot_ent, int now_ms, bool snap_ok, const EngineSnap& snap,
                              const botbody::PlannerIn& in, botbody::BotBodySlot& tmp_slot,
                              bool want_throwback = false,
                              const botoffhand::ThrowbackOut* tb_out = nullptr,
                              bool evading_missile = false,
                              bool suppress_new_offhand = false) {
    if (!g_native_offhand_on || !snap_ok || !snap.alive ||
        ((in.special_flags &
          (botbody::kSpecialFlagUsingRemote | botbody::kSpecialFlagPlantDefuse | botbody::kSpecialFlagLastStand)) !=
         0u)) {
        note_throw_end(bot_ent, now_ms, g_offhand_track[bot_ent], exec_view(tmp_slot), "stopped");
        if (g_peek_throw_guard_on) botpxt::clear_held(g_held_throw[bot_ent], g_pxt);
        tmp_slot.offhand_cmd.active = 0u;
        g_offhand_track[bot_ent].active = false;
        return;
    }

    const long long t0 = micros();
    botoffhand::OffhandPlayerState oh_ps{};
    if (!seh_read_offhand_ps(snap.cl_ptr, &oh_ps)) {
        note_throw_end(bot_ent, now_ms, g_offhand_track[bot_ent], exec_view(tmp_slot), "read-fault");
        tmp_slot.offhand_cmd.active = 0u;
        g_offhand_track[bot_ent].active = false;
        return;
    }

    OffhandTraceCtx tctx{};
    tctx.bot_ent = bot_ent;
    tctx.bot_team = snap.team;
    tctx.teambased = g_teambased;
    botoffhand::OffhandTraceCallbacks tcb{};
    tcb.point_trace = cb_offhand_point_trace;
    tcb.user = &tctx;

    const bool ff_on = ((in.special_flags & botbody::kSpecialFlagFriendlyFireOn) != 0u);
    g_friendly_fire_on = ff_on;
    const botoffhand::Vec3f eye_v{in.eye.x, in.eye.y, in.eye.z};
    const botoffhand::Vec3f vel_v{in.velocity.x, in.velocity.y, in.velocity.z};

    // Rows are printed after the timing below, so writing them does not count as solver time.
    const char* end_why = nullptr;
    ActiveOffhandTrack end_tr{};
    OhExecView end_ev{};
    bool throw_started = false;
    bool started_in_peek = false;
    botoffhand::OffhandWeaponDef started_def{};
    bool fl_asked = false;
    botflash::Decision fl_dec{};
    botflash::ZonePick fl_pick{};
    botoffhand::Vec3f fl_pt{};
    int fl_key = 0;
    unsigned fl_kind = 0u;

    // 1) Active throw management: 50 ms locked-anchor re-aim, close-enemy cancel/dump, release completion!
    if (tmp_slot.offhand_cmd.active != 0u) {
        auto& tr = g_offhand_track[bot_ent];
        // Before the end checks below, so the step that ends the throw is covered too.
        if (tr.active && oh_ps.weapon_state == botoffhand::kWeapStateOffhandFire) tr.saw_fire = true;
        const bool exec_adopted = (tmp_slot.offhand_exec.applied_cmd_seq == tmp_slot.offhand_cmd.cmd_seq);
        //  Never clear cmd.active while still in States 16/17/18: a State-16/17 cancel sets
        // view_released=1 early to prevent Step-7 re-init, so cmd.active MUST stay 1 holding slot_btn|0x200000
        // until 0x42da90 consumes the cancel in State 18 and enters State 21 (or State 0).
        const bool in_pre_release_state =
            (oh_ps.weapon_state >= botoffhand::kWeapStateOffhandInit &&
             oh_ps.weapon_state <= botoffhand::kWeapStateOffhandHold);
        const bool released_3ms =
            exec_adopted && (tmp_slot.offhand_exec.view_released != 0u) && !in_pre_release_state;
        const bool done_state =
            (oh_ps.weapon_state == botoffhand::kWeapStateOffhandEnd) ||
            (oh_ps.weapon_state == botoffhand::kWeapStateOffhandFire && oh_ps.weapon_delay_ms <= 0);
        const bool stale_init = (tr.active && (now_ms - tr.start_ms) > 1200 && oh_ps.weapon_state < 16u);
        if (released_3ms || done_state || stale_init) {
            end_why = released_3ms ? "released" : (done_state ? "done" : "stale");
            end_tr = tr;
            end_ev = exec_view(tmp_slot);
            if ((released_3ms || done_state) && tr.active && tmp_slot.offhand_cmd.cancel_requested == 0u) {
                g_offhand_last_throw_ms[bot_ent] = now_ms;
                if (!tr.is_throwback) {
                    if (tr.kind == static_cast<std::uint8_t>(botoffhand::OFFHAND_FRAG) ||
                        tr.kind == static_cast<std::uint8_t>(botoffhand::OFFHAND_SEMTEX)) {
                        g_offhand_last_lethal_ms[bot_ent] = now_ms;
                    } else if (tr.kind != 0u) {
                        g_offhand_last_tactical_ms[bot_ent] = now_ms;
                    }
                    if (!tr.is_smoke) {
                        auto& haz = g_pending_hazards[bot_ent];
                        haz.thrower_ent = bot_ent;
                        haz.det_pos = tr.det_pos;
                        haz.blast_radius_u = tr.blast_radius_u;
                        haz.is_flash = tr.is_flash;
                        haz.expires_ms = now_ms + ((tr.fuse_ms > 400) ? tr.fuse_ms : 1500);
                    }
                }
            } else if (!tr.is_throwback && !tr.is_smoke) {
                // Cancelled or stale-aborted throw -> clear any pin-pull pending hazard!
                g_pending_hazards[bot_ent].thrower_ent = -1;
            }
            tmp_slot.offhand_cmd.active = 0u;
            tr.active = false;
            g_offhand.on_player_spawn(bot_ent);
        } else if (tmp_slot.offhand_cmd.cancel_requested == 0u) {
            botoffhand::OffhandCmd oh_cmd{};
            std::memcpy(&oh_cmd, &tmp_slot.offhand_cmd, sizeof(oh_cmd));
            const bool close_enemy =
                in.has_target && in.target_visible &&
                ((!in.target_orient_only && in.target_dist_sq < (700.0f * 700.0f)) ||
                 (in.target_orient_only && in.target_dist_sq < (400.0f * 400.0f)));
            botoffhand::Vec3f allies[botoffhand::kMaxAlliesCheck]{};
            std::uint32_t ally_n = 0u;
            fill_offhand_allies(bot_ent, snap.team, allies, &ally_n);

            g_offhand.update_active_throw_50ms(bot_ent, eye_v, vel_v, oh_ps,
                                               close_enemy, ff_on, allies, ally_n, tcb, oh_cmd);
            std::memcpy(&tmp_slot.offhand_cmd, &oh_cmd, sizeof(oh_cmd));
            if (oh_cmd.cancel_requested != 0u && oh_cmd.cook_off_hold == 0u) {
                // Non-cook cancel latched -> clear pin-pull pending hazard immediately!
                if (!tr.is_smoke) {
                    g_pending_hazards[bot_ent].thrower_ent = -1;
                }
            }
            if (oh_cmd.active == 0u) {
                end_why = "update";
                end_tr = tr;
                end_ev = exec_view(tmp_slot);
                if (tr.active && oh_cmd.cancel_requested == 0u) {
                    g_offhand_last_throw_ms[bot_ent] = now_ms;
                    if (!tr.is_throwback) {
                        if (tr.kind == static_cast<std::uint8_t>(botoffhand::OFFHAND_FRAG) ||
                            tr.kind == static_cast<std::uint8_t>(botoffhand::OFFHAND_SEMTEX)) {
                            g_offhand_last_lethal_ms[bot_ent] = now_ms;
                        } else if (tr.kind != 0u) {
                            g_offhand_last_tactical_ms[bot_ent] = now_ms;
                        }
                        if (!tr.is_smoke) {
                            auto& haz = g_pending_hazards[bot_ent];
                            haz.thrower_ent = bot_ent;
                            haz.det_pos = tr.det_pos;
                            haz.blast_radius_u = tr.blast_radius_u;
                            haz.is_flash = tr.is_flash;
                            haz.expires_ms = now_ms + ((tr.fuse_ms > 400) ? tr.fuse_ms : 1500);
                        }
                    }
                } else if (!tr.is_throwback && !tr.is_smoke) {
                    g_pending_hazards[bot_ent].thrower_ent = -1;
                }
                tr.active = false;
            }
        }
    } else {
        if (g_offhand_track[bot_ent].active) {
            end_why = "no-cmd";
            end_tr = g_offhand_track[bot_ent];
            end_ev = exec_view(tmp_slot);
        }
        g_offhand_track[bot_ent].active = false;
        if (!suppress_new_offhand) {
        // Track 2D.3 Priority 1: Live Frag throwback via ps+0x3c / cursor_hint_ent (Semtex strictly dodge-only!).
        if (g_nade_tempo > 0u && want_throwback && tb_out != nullptr && tb_out->should_throwback) {
            if (++g_offhand_cmd_seq[bot_ent] == 0u) g_offhand_cmd_seq[bot_ent] = 1u;
            botoffhand::OffhandCmd oh_cmd{};
            botoffhand::start_throwback_cmd(*tb_out, g_offhand_cmd_seq[bot_ent], oh_cmd);
            std::memcpy(&tmp_slot.offhand_cmd, &oh_cmd, sizeof(oh_cmd));
            auto& tr = g_offhand_track[bot_ent];
            tr = ActiveOffhandTrack{};
            tr.active = true;
            tr.start_ms = now_ms;
            tr.fuse_ms = tb_out->fuse_left_ms;
            tr.blast_radius_u = 256.0f;
            tr.is_flash = false;
            tr.is_smoke = false;
            tr.is_throwback = true;
            tr.kind = static_cast<std::uint8_t>(botoffhand::OFFHAND_FRAG);
            tr.saw_fire = false;
            g_offhand_last_throw_ms[bot_ent] = now_ms;
            ++g_t2d_throwbacks;
            throw_started = true;
            started_in_peek = false;
            started_def = botoffhand::make_iw5_frag_def();
        } else {
        // 2) Poll Brain directly for ACT_THROW_FRAG (1) or ACT_THROW_TACTICAL (2) — never touches ACT_PLACE_MINE (3)!
        // take_throw is exactly that poll while bots_peek_throw_guard is 0.
        botbrain::BrainActionOut act{};
        const bool in_peek = in_corner_peek_air(bot_ent);
        bool got_throw_act = botpxt::take_throw(g_peek_throw_guard_on, in_peek, now_ms, g_held_throw[bot_ent], g_pxt,
                                                [bot_ent](botbrain::BrainActionOut* out) {
                                                    return trace_brain_consume_offhand_action(bot_ent, out);
                                                },
                                                &act);
        bool from_briefcase_frag = false;
        if (!got_throw_act && !in.has_target && !in.kill_tail_active && !in_peek &&
            (in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u &&
            now_ms >= g_briefcase_frag_cd_ms[bot_ent]) {
            const BriefcaseCue& bc = g_briefcase_cue[bot_ent];
            if (bc.active && now_ms >= bc.heard_ms && (now_ms - bc.heard_ms) <= kBriefcaseCueTtlMs) {
                const float dx = bc.pos.x - eye_v.x;
                const float dy = bc.pos.y - eye_v.y;
                const float dz = bc.pos.z - eye_v.z;
                const float d2 = dx * dx + dy * dy + dz * dz;
                const botbody::Vec3f eye_b{eye_v.x, eye_v.y, eye_v.z};
                const botbody::Vec3f tgt_b{bc.pos.x, bc.pos.y, bc.pos.z + 28.0f};
                if (d2 >= 240.0f * 240.0f && d2 <= 950.0f * 950.0f &&
                    point_or_line_in_local_smoke(eye_b, tgt_b, now_ms)) {
                    act.kind = botbrain::ACT_THROW_FRAG;
                    act.target_pt = botbrain::Vec3f{bc.pos.x, bc.pos.y, bc.pos.z};
                    got_throw_act = true;
                    from_briefcase_frag = true;
                }
            }
        }
        if (got_throw_act && g_vantage_out[bot_ent].block_close_utility) {
            // (h-1203-103942-03da): never bounce frag/flash/semtex off intact breakable glass within 40 u!
            got_throw_act = false;
            ++g_vantage_c.glass_util_blocks;
        }
        if (got_throw_act) {
            const bool want_secondary = (act.kind == botbrain::ACT_THROW_TACTICAL);
            botoffhand::OffhandWeaponDef def{};
            int ammo = 0;
            if (seh_resolve_bot_offhand(snap.cl_ptr, want_secondary, &def, &ammo) && ammo > 0 &&
                def.kind != botoffhand::OFFHAND_NONE &&
                (!from_briefcase_frag || def.kind == botoffhand::OFFHAND_FRAG || def.kind == botoffhand::OFFHAND_SEMTEX)) {
                botoffhand::OffhandSolveIn sin{};
                sin.def = def;
                sin.ps = oh_ps;
                sin.eye = eye_v;
                sin.vel = vel_v;
                sin.target = botoffhand::Vec3f{act.target_pt.x, act.target_pt.y, act.target_pt.z};
                const float sb = static_cast<float>(g_profiles[bot_ent].skill_band);
                sin.skill_cook_margin_s = fastmove::clampf(0.85f - 0.07f * sb, 0.35f, 0.90f);
                if (g_profiles[bot_ent].use_sheet) sin.skill_cook_margin_s = g_profiles[bot_ent].sheet.cook_margin_s;
                if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                    sin.style_enabled = true;
                    sin.style = g_style_v2[bot_ent].offhand;
                    sin.aim_0_100 = g_profiles[bot_ent].skill_v32.aim;
                    sin.unfair_override = g_profiles[bot_ent].skill_v32.unfair_override;
                }
                sin.friendly_fire_on = ff_on;
                fill_offhand_allies(bot_ent, snap.team, sin.allies, &sin.ally_count);
                populate_btz_doorway_and_sky(bot_ent, eye_v, sin.target, sin);

                // Opinion 2: inner-doorframe wall-bank probes (Frag, Flash, Concussion)
                if (botoffhand::can_use_wall_bank(def) &&
                    g_offhand.tick_solves_used() < botoffhand::kDefaultMaxSolvesPerTick &&
                    botoffhand::can_initiate_offhand(oh_ps, def)) {
                    populate_offhand_doorframe_banks(eye_v, sin, tctx);
                }

                const botoffhand::OffhandSolveOut sol = g_offhand.solve_throw(bot_ent, sin, tcb);
                // Flash/stun limit: a refused request is dropped here, before anything starts.
                if (sol.accepted && botflash::is_limited_kind(static_cast<std::uint8_t>(def.kind))) {
                    fl_asked = true;
                    fl_kind = static_cast<unsigned>(def.kind);
                    // The burst point can be in the air, with no zone. Then the target point's zone is used.
                    const std::uint8_t burst_zone =
                        beliefg::zone_of_pos(sol.det_pos.x, sol.det_pos.y, sol.det_pos.z);
                    const std::uint8_t target_zone = (burst_zone != botflash::kNoZone)
                        ? botflash::kNoZone
                        : beliefg::zone_of_pos(sin.target.x, sin.target.y, sin.target.z);
                    fl_pick = botflash::pick_zone(burst_zone, target_zone);
                    fl_pt = (fl_pick.src == 1u) ? sin.target : sol.det_pos;
                    fl_key = botflash::team_key(g_teambased, snap.team, bot_ent);
                    fl_dec = botflash::try_start(g_flash_limit, g_flash_limit_on, bot_ent, fl_pick.zone, fl_key,
                                                 now_ms);
                }
                if (sol.accepted && (!fl_asked || fl_dec.allow)) {
                    if (++g_offhand_cmd_seq[bot_ent] == 0u) g_offhand_cmd_seq[bot_ent] = 1u;
                    botoffhand::OffhandCmd oh_cmd{};
                    g_offhand.start_active_throw(bot_ent, def, sol, g_offhand_cmd_seq[bot_ent], oh_cmd);
                    std::memcpy(&tmp_slot.offhand_cmd, &oh_cmd, sizeof(oh_cmd));
                    auto& tr = g_offhand_track[bot_ent];
                    tr.active = true;
                    tr.start_ms = now_ms;
                    tr.fuse_ms = def.fuse_time_ms;
                    tr.det_pos = sol.det_pos;
                    tr.blast_radius_u = def.blast_radius_u;
                    tr.is_flash = (def.is_flash != 0u);
                    tr.limit_token = fl_dec.token;  // 0 when this kind is not limited
                    tr.limit_zone = fl_pick.zone;
                    tr.limit_src = fl_pick.src;
                    tr.limit_pt = fl_pt;
                    tr.limit_key = fl_key;
                    tr.saw_fire = false;
                    tr.is_smoke = (def.kind == botoffhand::OFFHAND_SMOKE);
                    tr.is_throwback = false;
                    g_offhand_last_throw_ms[bot_ent] = now_ms;
                    if (want_secondary) g_offhand_last_tactical_ms[bot_ent] = now_ms;
                    else g_offhand_last_lethal_ms[bot_ent] = now_ms;
                    //  Arm thrower pending hazard immediately on start_active_throw so walking
                    // forward during the 300-350 ms pin-pull cannot walk into own flash/concussion blast!
                    if (!tr.is_smoke) {
                        auto& haz = g_pending_hazards[bot_ent];
                        haz.thrower_ent = bot_ent;
                        haz.det_pos = sol.det_pos;
                        haz.blast_radius_u = def.blast_radius_u;
                        haz.is_flash = (def.is_flash != 0u);
                        haz.expires_ms = now_ms + def.pin_pull_ms + ((def.fuse_time_ms > 400) ? def.fuse_time_ms : 1500);
                    }
                    throw_started = true;
                    started_in_peek = in_peek;
                    started_def = def;
                    if (from_briefcase_frag) {
                        g_briefcase_frag_cd_ms[bot_ent] = now_ms + kBriefcaseFragCdMs;
                        ++g_briefcase_frags;
                    }
                }
            }
        }
        // /: Solver-Gated Local 4-Way Choke React (unified onto BrainEngine!)
        // Pass 1 queries BrainEngine::eval_choke_react(); never burns cooldown on Pass 1. If CHOKE_REACT_UTILITY,
        // queries OffhandSolver FIRST; if accepted, commits utility cooldown into BrainEngine; if rejected (!choke_solved),
        // Pass 2 evaluates DOUBLE_SWING / STANDOFF / WRAP and commits directly into BrainEngine via trace_brain_commit_choke_react!
        if (!throw_started && snap_ok && snap.alive && !in.target_visible && !in_peek && !evading_missile &&
            !in.is_air && !g_vantage_out[bot_ent].block_close_utility && trace_brain_is_active() &&
            g_teambased && trace_brain_choke_react_ready(bot_ent, now_ms)) {
            botoffhand::OffhandWeaponDef tac_def{}, leth_def{};
            int tac_ammo = 0, leth_ammo = 0;
            const bool has_tac = seh_resolve_bot_offhand(snap.cl_ptr, true, &tac_def, &tac_ammo) && tac_ammo > 0 &&
                                 (tac_def.kind == botoffhand::OFFHAND_FLASH || tac_def.kind == botoffhand::OFFHAND_CONCUSSION) &&
                                 botoffhand::can_initiate_offhand(oh_ps, tac_def);
            const bool has_leth = seh_resolve_bot_offhand(snap.cl_ptr, false, &leth_def, &leth_ammo) && leth_ammo > 0 &&
                                  (leth_def.kind == botoffhand::OFFHAND_FRAG || leth_def.kind == botoffhand::OFFHAND_SEMTEX) &&
                                  botoffhand::can_initiate_offhand(oh_ps, leth_def);
            const int team_idx = (snap.team == 1) ? 0 : ((snap.team == 2) ? 1 : -1);
            botbrain::ChokeReactIn cri{};
            cri.now_ms = now_ms;
            cri.alive = true;
            cri.target_visible = in.has_target && in.target_visible;
            cri.has_utility = has_tac || has_leth;
            cri.solver_checked = false;
            cri.solver_accepted_throw = false;
            cri.team_throw_saturated =
                (team_idx >= 0) && ((now_ms - g_choke_team_throw_ms[team_idx]) <= 2500);
            cri.cooldown_until_ms = 0;  // BrainEngine::eval_choke_react enforces unified b.choke_react_cd_until_ms
            cri.origin = botbrain::Vec3f{in.origin.x, in.origin.y, in.origin.z};
            cri.my_zone = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);

            botbrain::ChokeReactOut cro = trace_brain_eval_choke_react(bot_ent, cri);
            if (cro.kind == botbrain::CHOKE_REACT_UTILITY) {
                bool choke_solved = false;
                // Try Flash/Concussion first (doorway breach), then Frag/Semtex
                for (int pass = 0; pass < 2 && !choke_solved; ++pass) {
                    const bool want_sec = (pass == 0);
                    if (want_sec && !has_tac) continue;
                    if (!want_sec && !has_leth) continue;
                    if (g_offhand.tick_solves_used() >= botoffhand::kDefaultMaxSolvesPerTick) break;
                    const botoffhand::OffhandWeaponDef& cdef = want_sec ? tac_def : leth_def;

                    botoffhand::OffhandSolveIn sin{};
                    sin.def = cdef;
                    sin.ps = oh_ps;
                    sin.eye = eye_v;
                    sin.vel = vel_v;
                    sin.target = botoffhand::Vec3f{cro.death_pos.x, cro.death_pos.y, cro.death_pos.z};
                    const float sb = static_cast<float>(g_profiles[bot_ent].skill_band);
                    sin.skill_cook_margin_s = fastmove::clampf(0.85f - 0.07f * sb, 0.35f, 0.90f);
                    if (g_profiles[bot_ent].use_sheet) sin.skill_cook_margin_s = g_profiles[bot_ent].sheet.cook_margin_s;
                    if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                        sin.style_enabled = true;
                        sin.style = g_style_v2[bot_ent].offhand;
                        sin.aim_0_100 = g_profiles[bot_ent].skill_v32.aim;
                        sin.unfair_override = g_profiles[bot_ent].skill_v32.unfair_override;
                    }
                    sin.friendly_fire_on = ff_on;
                    fill_offhand_allies(bot_ent, snap.team, sin.allies, &sin.ally_count);
                    populate_btz_doorway_and_sky(bot_ent, eye_v, sin.target, sin);
                    if (!sin.doorway.valid) {
                        const float ddx = cro.death_pos.x - cro.entry_pos.x;
                        const float ddy = cro.death_pos.y - cro.entry_pos.y;
                        const float ddl = std::sqrtf(ddx * ddx + ddy * ddy);
                        if (ddl > 1.0f) {
                            sin.doorway.valid = true;
                            sin.doorway.floor_center = botoffhand::Vec3f{cro.entry_pos.x, cro.entry_pos.y, cro.entry_pos.z};
                            sin.doorway.interior_floor = botoffhand::Vec3f{
                                cro.entry_pos.x + (ddx / ddl) * 56.0f,
                                cro.entry_pos.y + (ddy / ddl) * 56.0f,
                                cro.entry_pos.z,
                            };
                            sin.doorway.exit_flags = 0u;
                        }
                    }
                    populate_offhand_doorframe_banks(eye_v, sin, tctx);

                    const botoffhand::OffhandSolveOut sol = g_offhand.solve_throw(bot_ent, sin, tcb);
                    if (sol.accepted && botflash::is_limited_kind(static_cast<std::uint8_t>(cdef.kind))) {
                        fl_asked = true;
                        fl_kind = static_cast<unsigned>(cdef.kind);
                        const std::uint8_t burst_zone =
                            beliefg::zone_of_pos(sol.det_pos.x, sol.det_pos.y, sol.det_pos.z);
                        const std::uint8_t target_zone = (burst_zone != botflash::kNoZone)
                            ? botflash::kNoZone
                            : beliefg::zone_of_pos(sin.target.x, sin.target.y, sin.target.z);
                        fl_pick = botflash::pick_zone(burst_zone, target_zone);
                        fl_pt = (fl_pick.src == 1u) ? sin.target : sol.det_pos;
                        fl_key = botflash::team_key(g_teambased, snap.team, bot_ent);
                        fl_dec = botflash::try_start(g_flash_limit, g_flash_limit_on, bot_ent, fl_pick.zone, fl_key, now_ms);
                    }
                    if (sol.accepted && (!fl_asked || fl_dec.allow)) {
                        if (++g_offhand_cmd_seq[bot_ent] == 0u) g_offhand_cmd_seq[bot_ent] = 1u;
                        botoffhand::OffhandCmd oh_cmd{};
                        g_offhand.start_active_throw(bot_ent, cdef, sol, g_offhand_cmd_seq[bot_ent], oh_cmd);
                        std::memcpy(&tmp_slot.offhand_cmd, &oh_cmd, sizeof(oh_cmd));
                        auto& tr = g_offhand_track[bot_ent];
                        tr.active = true;
                        tr.start_ms = now_ms;
                        tr.fuse_ms = cdef.fuse_time_ms;
                        tr.det_pos = sol.det_pos;
                        tr.blast_radius_u = cdef.blast_radius_u;
                        tr.is_flash = (cdef.is_flash != 0u);
                        tr.limit_token = fl_dec.token;
                        tr.limit_zone = fl_pick.zone;
                        tr.limit_src = fl_pick.src;
                        tr.limit_pt = fl_pt;
                        tr.limit_key = fl_key;
                        tr.saw_fire = false;
                        tr.is_smoke = false;
                        tr.is_throwback = false;
                        g_offhand_last_throw_ms[bot_ent] = now_ms;
                        if (want_sec) g_offhand_last_tactical_ms[bot_ent] = now_ms;
                        else g_offhand_last_lethal_ms[bot_ent] = now_ms;
                        auto& haz = g_pending_hazards[bot_ent];
                        haz.thrower_ent = bot_ent;
                        haz.det_pos = sol.det_pos;
                        haz.blast_radius_u = cdef.blast_radius_u;
                        haz.is_flash = (cdef.is_flash != 0u);
                        haz.expires_ms = now_ms + cdef.pin_pull_ms + ((cdef.fuse_time_ms > 400) ? cdef.fuse_time_ms : 1500);
                        throw_started = true;
                        started_in_peek = false;
                        started_def = cdef;
                        choke_solved = true;
                        trace_brain_commit_choke_react(bot_ent, cro, now_ms, in.origin, cri.my_zone);
                        if (team_idx >= 0) {
                            g_choke_team_throw_ms[team_idx] = now_ms;
                            g_choke_team_throw_zone[team_idx] = cro.death_zone;
                        }
                        ++g_choke_utility_throws;
                    }
                }
                if (!choke_solved) {
                    // Solver rejected all arcs -> Pass 2 falls straight through with ZERO brake/stutter!
                    cri.solver_checked = true;
                    cri.solver_accepted_throw = false;
                    cro = trace_brain_eval_choke_react(bot_ent, cri);
                    ++g_choke_solver_fallthroughs;
                }
            }
            if (!throw_started &&
                (cro.kind == botbrain::CHOKE_REACT_DOUBLE_SWING ||
                 cro.kind == botbrain::CHOKE_REACT_STANDOFF ||
                 cro.kind == botbrain::CHOKE_REACT_WRAP)) {
                trace_brain_commit_choke_react(bot_ent, cro, now_ms, in.origin, cri.my_zone);
            }
            if (!throw_started && cro.kind == botbrain::CHOKE_REACT_WRAP && polyg::pg_loaded) {
                polyg::Slot& wps = polyg::pg_slot[bot_ent];
                if (wps.level == polyg::pg_level && wps.route.found) {
                    const botstall::StalledWalkStep sw = botstall::extract_walk_portal_near_pos(
                        polyg::pg_poly, wps.route,
                        botnav::poly::V3{cro.entry_pos.x, cro.entry_pos.y, cro.entry_pos.z}, 160.0);
                    if (sw.ok) {
                        g_walk_stall_avoid.record_local_portal_avoid(
                            true, bot_ent, now_ms, sw.portal_idx, sw.to_area,
                            polyg::pg_poly.f.portals.size(), polyg::pg_poly.f.areas.size());
                        wps.route.found = false;  // Force clean replan around the hot doorway!
                        ++g_choke_wraps;
                    }
                }
            }
        }

        // Stage A (bots_foresight=1): Selective 140 u vanished-room doorway utility (25-35% on Demo/Pointman/Unc),
        // strictly routed through botnav_tactical_utility.hpp FlashLockoutState (12 s zone / 4 s team) + OffhandSolver!
        if (!throw_started && g_foresight_on && g_nade_tempo > 0u && !in.has_target && !in.kill_tail_active &&
            !in_peek && !evading_missile && !in.is_air && !g_vantage_out[bot_ent].block_close_utility &&
            !g_is_oic_gametype && !g_is_infect_gametype && g_foresight_out[bot_ent].want_selective_util) {
            const auto& fso = g_foresight_out[bot_ent];
            const std::uint8_t u_zone = fso.util_target_zone;
            const std::uint32_t now_u = (now_ms > 0) ? static_cast<std::uint32_t>(now_ms) : 0u;
            const bool lock_ok = g_foresight_util_lockouts.can_throw(u_zone, snap.team, now_u);
            if (lock_ok && g_offhand.tick_solves_used() < botoffhand::kDefaultMaxSolvesPerTick) {
                for (int pass = 0; pass < 2 && !throw_started; ++pass) {
                    const bool want_sec = (pass == 0);
                    botoffhand::OffhandWeaponDef udef{};
                    int uammo = 0;
                    if (!seh_resolve_bot_offhand(snap.cl_ptr, want_sec, &udef, &uammo) || uammo <= 0) continue;
                    if (want_sec && udef.kind != botoffhand::OFFHAND_FLASH && udef.kind != botoffhand::OFFHAND_CONCUSSION) continue;
                    if (!want_sec && udef.kind != botoffhand::OFFHAND_FRAG && udef.kind != botoffhand::OFFHAND_SEMTEX) continue;
                    if (!botoffhand::can_initiate_offhand(oh_ps, udef)) continue;
                    if (want_sec && (now_ms - g_offhand_last_tactical_ms[bot_ent]) < 4000) continue;
                    if (!want_sec && (now_ms - g_offhand_last_lethal_ms[bot_ent]) < 4000) continue;

                    botoffhand::OffhandSolveIn usin{};
                    usin.def = udef;
                    usin.ps = oh_ps;
                    usin.eye = eye_v;
                    usin.vel = vel_v;
                    usin.target = botoffhand::Vec3f{fso.util_target_pt.x, fso.util_target_pt.y, fso.util_target_pt.z};
                    const float sb = static_cast<float>(g_profiles[bot_ent].skill_band);
                    usin.skill_cook_margin_s = fastmove::clampf(0.85f - 0.07f * sb, 0.35f, 0.90f);
                    if (g_profiles[bot_ent].use_sheet) usin.skill_cook_margin_s = g_profiles[bot_ent].sheet.cook_margin_s;
                    if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                        usin.style_enabled = true;
                        usin.style = g_style_v2[bot_ent].offhand;
                        usin.aim_0_100 = g_profiles[bot_ent].skill_v32.aim;
                        usin.unfair_override = g_profiles[bot_ent].skill_v32.unfair_override;
                    }
                    usin.friendly_fire_on = ff_on;
                    fill_offhand_allies(bot_ent, snap.team, usin.allies, &usin.ally_count);
                    populate_btz_doorway_and_sky(bot_ent, eye_v, usin.target, usin);
                    populate_offhand_doorframe_banks(eye_v, usin, tctx);

                    const botoffhand::OffhandSolveOut usol = g_offhand.solve_throw(bot_ent, usin, tcb);
                    if (usol.accepted && botflash::is_limited_kind(static_cast<std::uint8_t>(udef.kind))) {
                        fl_asked = true;
                        fl_kind = static_cast<unsigned>(udef.kind);
                        const std::uint8_t bz = beliefg::zone_of_pos(usol.det_pos.x, usol.det_pos.y, usol.det_pos.z);
                        const std::uint8_t tz = (bz != botflash::kNoZone) ? botflash::kNoZone : u_zone;
                        fl_pick = botflash::pick_zone(bz, tz);
                        fl_pt = (fl_pick.src == 1u) ? usin.target : usol.det_pos;
                        fl_key = botflash::team_key(g_teambased, snap.team, bot_ent);
                        fl_dec = botflash::try_start(g_flash_limit, g_flash_limit_on, bot_ent, fl_pick.zone, fl_key, now_ms);
                    }
                    if (usol.accepted && (!fl_asked || fl_dec.allow)) {
                        if (++g_offhand_cmd_seq[bot_ent] == 0u) g_offhand_cmd_seq[bot_ent] = 1u;
                        botoffhand::OffhandCmd oh_cmd{};
                        g_offhand.start_active_throw(bot_ent, udef, usol, g_offhand_cmd_seq[bot_ent], oh_cmd);
                        std::memcpy(&tmp_slot.offhand_cmd, &oh_cmd, sizeof(oh_cmd));
                        auto& tr = g_offhand_track[bot_ent];
                        tr.active = true;
                        tr.start_ms = now_ms;
                        tr.fuse_ms = udef.fuse_time_ms;
                        tr.det_pos = usol.det_pos;
                        tr.blast_radius_u = udef.blast_radius_u;
                        tr.is_flash = (udef.is_flash != 0u);
                        tr.limit_token = fl_dec.token;
                        tr.limit_zone = fl_pick.zone;
                        tr.limit_src = fl_pick.src;
                        tr.limit_pt = fl_pt;
                        tr.limit_key = fl_key;
                        tr.saw_fire = false;
                        tr.is_smoke = false;
                        tr.is_throwback = false;
                        g_offhand_last_throw_ms[bot_ent] = now_ms;
                        if (want_sec) {
                            g_offhand_last_tactical_ms[bot_ent] = now_ms;
                            g_foresight_util_lockouts.record(u_zone, snap.team, now_u);
                        } else {
                            g_offhand_last_lethal_ms[bot_ent] = now_ms;
                        }
                        auto& haz = g_pending_hazards[bot_ent];
                        haz.thrower_ent = bot_ent;
                        haz.det_pos = usol.det_pos;
                        haz.blast_radius_u = udef.blast_radius_u;
                        haz.is_flash = (udef.is_flash != 0u);
                        haz.expires_ms = now_ms + udef.pin_pull_ms + ((udef.fuse_time_ms > 400) ? udef.fuse_time_ms : 1500);
                        throw_started = true;
                        started_in_peek = false;
                        started_def = udef;
                    }
                }
            }
        }

        // Track 2D.3 Priority 3: Flush-Cover Trigger (Opinion 3 #1 priority, gated by bots_nade_tempo > 0).
        // Uses BodyPlanner::last_seen_hint + target_no_trace_ms + recent hitmarker + self-harm veto + lockouts.
        if (!throw_started && g_nade_tempo > 0u && !in_peek && !evading_missile && !in.is_air &&
            !g_vantage_out[bot_ent].block_close_utility) {
            const botbody::LastSeenHint lsh = g_planner.last_seen_hint(bot_ent);
            if (lsh.valid && lsh.target_ent >= 0 && lsh.target_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) {
                const auto& tes = eyesg::g_eyes.snap(lsh.target_ent);
                const bool tgt_alive_same = tes.active && tes.alive && (g_spawn_seq[lsh.target_ent] == lsh.target_spawn_seq);
                if (tgt_alive_same) {
                    const bool same_cur_tgt = in.has_target && (in.target_ent == lsh.target_ent);
                    const bool tgt_vis = same_cur_tgt && in.target_visible;
                    const std::int32_t no_trace_ms =
                        same_cur_tgt ? in.target_no_trace_ms
                                     : ((now_ms >= lsh.last_seen_ms) ? (now_ms - lsh.last_seen_ms) : -1);
                    const std::int32_t dmg_hit_ms =
                        (g_last_dealt_dmg_victim[bot_ent] == lsh.target_ent) ? g_last_dealt_dmg_ms[bot_ent] : -100000;
                    const botoffhand::Vec3f ls_v{lsh.last_seen_pos.x, lsh.last_seen_pos.y, lsh.last_seen_pos.z};
                    const std::uint8_t ls_zone = beliefg::zone_of_pos(ls_v.x, ls_v.y, ls_v.z);

                    // Try lethal (Frag / Semtex) first, then tactical (Flash / Concussion; never Smoke/EMP for flush).
                    for (int pass = 0; pass < 2 && !throw_started; ++pass) {
                        const bool want_sec = (pass == 1);
                        botoffhand::OffhandWeaponDef fdef{};
                        int fammo = 0;
                        if (!seh_resolve_bot_offhand(snap.cl_ptr, want_sec, &fdef, &fammo) || fammo <= 0) continue;
                        if (!want_sec) {
                            if (fdef.kind != botoffhand::OFFHAND_FRAG && fdef.kind != botoffhand::OFFHAND_SEMTEX) continue;
                        } else {
                            if (fdef.kind != botoffhand::OFFHAND_FLASH && fdef.kind != botoffhand::OFFHAND_CONCUSSION) continue;
                        }
                        botoffhand::FlushCoverIn fin{};
                        fin.now_ms = now_ms;
                        fin.nade_tempo = g_nade_tempo;
                        fin.has_last_seen = true;
                        fin.target_visible = tgt_vis;
                        fin.last_seen_pos = ls_v;
                        fin.target_no_trace_ms = no_trace_ms;
                        fin.last_damage_hit_ms = dmg_hit_ms;
                        fin.last_lethal_throw_ms = g_offhand_last_lethal_ms[bot_ent];
                        fin.last_tactical_throw_ms = g_offhand_last_tactical_ms[bot_ent];
                        fin.solve_in.def = fdef;
                        fin.solve_in.ps = oh_ps;
                        fin.solve_in.eye = eye_v;
                        fin.solve_in.vel = vel_v;
                        fin.solve_in.target = ls_v;
                        const float sb = static_cast<float>(g_profiles[bot_ent].skill_band);
                        fin.solve_in.skill_cook_margin_s = fastmove::clampf(0.85f - 0.07f * sb, 0.35f, 0.90f);
                        if (g_profiles[bot_ent].use_sheet) fin.solve_in.skill_cook_margin_s = g_profiles[bot_ent].sheet.cook_margin_s;
                        if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                            fin.style_enabled = true;
                            fin.style = g_style_v2[bot_ent].offhand;
                            fin.game_sense_0_100 = g_profiles[bot_ent].skill_v32.game_sense;
                            fin.roll_0_1 = event_roll_01(
                                static_cast<std::uint32_t>(bot_ent),
                                static_cast<std::uint32_t>(lsh.target_ent),
                                static_cast<std::uint32_t>(lsh.last_seen_ms / 1000));
                            fin.solve_in.style_enabled = true;
                            fin.solve_in.style = g_style_v2[bot_ent].offhand;
                            fin.solve_in.aim_0_100 = g_profiles[bot_ent].skill_v32.aim;
                            fin.solve_in.unfair_override = g_profiles[bot_ent].skill_v32.unfair_override;
                        }
                        fin.solve_in.friendly_fire_on = ff_on;
                        fill_offhand_allies(bot_ent, snap.team, fin.solve_in.allies, &fin.solve_in.ally_count);
                        populate_btz_doorway_and_sky(bot_ent, eye_v, ls_v, fin.solve_in);
                        if (botoffhand::can_use_wall_bank(fdef) &&
                            g_offhand.tick_solves_used() < botoffhand::kDefaultMaxSolvesPerTick &&
                            botoffhand::can_initiate_offhand(oh_ps, fdef)) {
                            populate_offhand_doorframe_banks(eye_v, fin.solve_in, tctx);
                        }
                        fin.flash_limit_on = g_flash_limit_on;
                        fin.teambased = g_teambased;
                        fin.team = snap.team;
                        fin.target_zone = ls_zone;
                        fin.zone_of_point = cb_offhand_zone_of_point;
                        fin.zone_user = nullptr;

                        const botoffhand::FlushCoverOut fout =
                            botoffhand::evaluate_flush_cover(bot_ent, fin, g_offhand, tcb, &g_flash_limit);
                        if (!fout.accepted && (fout.flash_zone_blocked || fout.flash_team_blocked)) {
                            fl_asked = true;
                            fl_kind = static_cast<unsigned>(fdef.kind);
                            fl_pick.zone = fout.flash_zone;
                            fl_pick.src = 0u;
                            fl_pt = fout.solve.det_pos;
                            fl_key = botflash::team_key(g_teambased, snap.team, bot_ent);
                            fl_dec.allow = false;
                            fl_dec.zone_blocked = fout.flash_zone_blocked;
                            fl_dec.team_blocked = fout.flash_team_blocked;
                            continue;
                        }
                        if (fout.accepted) {
                            if (++g_offhand_cmd_seq[bot_ent] == 0u) g_offhand_cmd_seq[bot_ent] = 1u;
                            botoffhand::OffhandCmd oh_cmd{};
                            g_offhand.start_active_throw(bot_ent, fdef, fout.solve, g_offhand_cmd_seq[bot_ent], oh_cmd);
                            std::memcpy(&tmp_slot.offhand_cmd, &oh_cmd, sizeof(oh_cmd));
                            auto& tr = g_offhand_track[bot_ent];
                            tr.active = true;
                            tr.start_ms = now_ms;
                            tr.fuse_ms = fdef.fuse_time_ms;
                            tr.det_pos = fout.solve.det_pos;
                            tr.blast_radius_u = fdef.blast_radius_u;
                            tr.is_flash = (fdef.is_flash != 0u);
                            tr.limit_token = fout.flash_token;
                            tr.limit_zone = fout.flash_zone;
                            tr.limit_src = 0u;
                            tr.limit_pt = fout.solve.det_pos;
                            tr.limit_key = botflash::team_key(g_teambased, snap.team, bot_ent);
                            tr.saw_fire = false;
                            tr.is_smoke = false;
                            tr.is_throwback = false;
                            g_offhand_last_throw_ms[bot_ent] = now_ms;
                            if (want_sec) g_offhand_last_tactical_ms[bot_ent] = now_ms;
                            else g_offhand_last_lethal_ms[bot_ent] = now_ms;
                            auto& haz = g_pending_hazards[bot_ent];
                            haz.thrower_ent = bot_ent;
                            haz.det_pos = fout.solve.det_pos;
                            haz.blast_radius_u = fdef.blast_radius_u;
                            haz.is_flash = (fdef.is_flash != 0u);
                            haz.expires_ms = now_ms + fdef.pin_pull_ms + ((fdef.fuse_time_ms > 400) ? fdef.fuse_time_ms : 1500);
                            throw_started = true;
                            started_in_peek = false;
                            started_def = fdef;
                            ++g_t2d_flushes;
                        }
                    }
                }
            }
        }
        }  // end else (non-throwback)
        }  // end if (!suppress_new_offhand)
    }

    const long long us = micros() - t0;
    g_offhand_us_total += us;
    if (us > g_offhand_us_worst) g_offhand_us_worst = us;

    if (end_why) note_throw_end(bot_ent, now_ms, end_tr, end_ev, end_why);
    if (fl_asked && (fl_dec.zone_blocked || fl_dec.team_blocked)) {
        // dropped 0 = the limit is off and the throw went ahead.
        out_fmt("fl_refuse t %d bot %d kind %u tz %u key %d zone %d team %d dropped %d "
                "zsrc %u px %.0f py %.0f pz %.0f",
                now_ms, bot_ent, fl_kind, static_cast<unsigned>(fl_pick.zone), fl_key,
                fl_dec.zone_blocked ? 1 : 0, fl_dec.team_blocked ? 1 : 0, fl_dec.allow ? 0 : 1,
                static_cast<unsigned>(fl_pick.src), fl_pt.x, fl_pt.y, fl_pt.z);
    }
    if (throw_started) {
        ActiveOffhandTrack& tr = g_offhand_track[bot_ent];
        tr.kind = static_cast<std::uint8_t>(started_def.kind);
        tr.cook = (started_def.cook_off_hold != 0u);
        tr.bot_zone = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);
        tr.tgt_zone = beliefg::zone_of_pos(tr.det_pos.x, tr.det_pos.y, tr.det_pos.z);
        tr.rel0 = tmp_slot.offhand_exec.throws_released;
        tr.dump0 = tmp_slot.offhand_exec.emergency_dumps;
        tr.peek_block_counted = false;
        note_throw_started(bot_ent, now_ms, snap, oh_ps, started_def, started_in_peek);
    }
}

void log_summary(const char* why) {
    if (g_summary_logged) return;
    g_summary_logged = true;
    const auto& st = g_planner.stats();
    std::uint64_t db_holds = 0u;
    std::uint64_t tier_tot[botbody::VIEW_TIER_COUNT] = {};
    std::uint64_t pulses_exec = 0u;
    std::uint64_t melee_exec = 0u;
    std::uint64_t vk_shots = 0u;
    read_total_exec_telemetry(&db_holds, tier_tot, &pulses_exec, &melee_exec, &vk_shots);
    botbody::BotBodyApiV5* api = resolve_api();
    const double hip_avg = g_hip_spread_samples ? (g_hip_spread_sum / static_cast<double>(g_hip_spread_samples)) : 0.0;
    const double ads_avg = g_ads_spread_samples ? (g_ads_spread_sum / static_cast<double>(g_ads_spread_samples)) : 0.0;
    out_fmt("body summary why %s enabled %d api %d curve %u cvm %u goals %llu profs %llu states %llu "
            "plans %llu ff_blk %llu l_blk %llu semi %llu melee %llu ryield %llu hlock %llu ktail %llu "
            "db_holds %llu epulse %llu emelee %llu vkshots %llu tiers %llu/%llu/%llu/%llu/%llu "
            "hip_spr %.2f(%llu) ads_spr %.2f(%llu) seh %ld us %lld worst %lld",
            why ? why : "-", g_native_body_on ? 1 : 0, api ? 1 : 0,
            g_planner.config().curve_mode, g_planner.config().combat_view_mode,
            static_cast<unsigned long long>(g_goal_calls),
            static_cast<unsigned long long>(g_profile_calls),
            static_cast<unsigned long long>(g_state_calls),
            static_cast<unsigned long long>(st.plans),
            static_cast<unsigned long long>(st.ff_blocks),
            static_cast<unsigned long long>(st.launcher_blocks),
            static_cast<unsigned long long>(st.semi_pulses),
            static_cast<unsigned long long>(st.melee_pulses),
            static_cast<unsigned long long>(st.remote_yields),
            static_cast<unsigned long long>(st.hard_locks),
            static_cast<unsigned long long>(st.kill_tail_plans),
            static_cast<unsigned long long>(db_holds),
            static_cast<unsigned long long>(pulses_exec),
            static_cast<unsigned long long>(melee_exec),
            static_cast<unsigned long long>(vk_shots),
            static_cast<unsigned long long>(tier_tot[0]),
            static_cast<unsigned long long>(tier_tot[1]),
            static_cast<unsigned long long>(tier_tot[2]),
            static_cast<unsigned long long>(tier_tot[3]),
            static_cast<unsigned long long>(tier_tot[4]),
            hip_avg, static_cast<unsigned long long>(g_hip_spread_samples),
            ads_avg, static_cast<unsigned long long>(g_ads_spread_samples),
            g_seh_faults, g_us_total, g_us_worst);
    const auto& cst = g_corridor.stats();
    out_fmt("corridor summary why %s enabled %d fm %d poly %d steps %llu plans %llu defers %llu "
            "arrivals %llu bad_paths %llu bpr %llu/%llu/%llu proc %llu/%llu/%llu glass %llu "
            "avoid %llu syield %llu stuck_rp %llu cap_fb %ld",
            why ? why : "-", g_native_corridor_on ? 1 : 0, g_fast_move_on ? 1 : 0, polyg::pg_loaded ? 1 : 0,
            static_cast<unsigned long long>(cst.steps),
            static_cast<unsigned long long>(cst.plans),
            static_cast<unsigned long long>(cst.defers),
            static_cast<unsigned long long>(cst.arrivals),
            static_cast<unsigned long long>(cst.bad_paths),
            static_cast<unsigned long long>(cst.bpr_arms),
            static_cast<unsigned long long>(cst.bpr_ok),
            static_cast<unsigned long long>(cst.bpr_fails),
            static_cast<unsigned long long>(cst.proc_links),
            static_cast<unsigned long long>(cst.proc_ok),
            static_cast<unsigned long long>(cst.proc_fails),
            static_cast<unsigned long long>(cst.glass_melees),
            static_cast<unsigned long long>(cst.avoid_adds),
            static_cast<unsigned long long>(cst.strafe_yields),
            static_cast<unsigned long long>(cst.stuck_replans),
            polyg::pg_poly.route_cap_fallbacks);
    // mover_memory: permanent core ON in.
    out_fmt("mover_memory summary why %s on %d waits %llu wait_links %llu wait_ms %llu wait_worst_ms %llu back %llu "
            "back_ms %llu retries %llu forgot %llu",
            why ? why : "-", g_native_corridor_on ? 1 : 0, static_cast<unsigned long long>(cst.goal_waits),
            static_cast<unsigned long long>(cst.goal_wait_links), static_cast<unsigned long long>(cst.goal_wait_ms),
            static_cast<unsigned long long>(cst.goal_wait_worst_ms), static_cast<unsigned long long>(cst.goal_wait_back),
            static_cast<unsigned long long>(cst.goal_wait_back_ms),
            static_cast<unsigned long long>(cst.retries_without_older), static_cast<unsigned long long>(cst.forgot_older));
    if (g_native_corridor_on || g_go_around_c.started > 0u || g_go_around_c.waits > 0u || g_go_around_c.no_fit > 0u) {
        const auto ga_u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
        out_fmt("go_around summary why %s on %d started %llu done %llu gone %llu late %llu came %llu fight %llu "
                "busy %llu goal %llu crossed %llu no_fit %llu detours %llu waits %llu paused %llu floors %llu worst_floors %llu "
                "us %lld worst_us %lld",
                why ? why : "-", g_native_corridor_on ? 1 : 0, ga_u(g_go_around_c.started),
                ga_u(g_go_around_c.ends[0]), ga_u(g_go_around_c.ends[1]), ga_u(g_go_around_c.ends[2]),
                ga_u(g_go_around_c.ends[3]), ga_u(g_go_around_c.ends[4]), ga_u(g_go_around_c.ends[5]),
                ga_u(g_go_around_c.ends[6]), ga_u(g_go_around_c.crossed), ga_u(g_go_around_c.no_fit),
                ga_u(g_no_fit_detours),
                ga_u(g_go_around_c.waits), ga_u(g_go_around_c.paused_waits), ga_u(g_go_around_c.floors),
                ga_u(g_go_around_c.worst_floors), g_go_around_us, g_go_around_us_worst);
    }
    {
        const auto& wsc = g_walk_stall_avoid.counters();
        if (g_native_corridor_on || wsc.recorded > 0u || g_walk_stall_detours > 0u) {
            const auto ws_u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
            out_fmt("walk_stall_avoid summary why %s on %d recorded %llu detours %llu skip_mate %llu skip_state %llu skip_invalid %llu off_gnd %llu",
                    why ? why : "-", g_native_corridor_on ? 1 : 0, ws_u(wsc.recorded), ws_u(g_walk_stall_detours),
                    ws_u(wsc.skipped_mate), ws_u(wsc.skipped_state), ws_u(wsc.skipped_invalid),
                    ws_u(wsc.recorded_off_ground));
        }
    }
    if (g_briefcase_cues > 0u || g_briefcase_frags > 0u || st.smoke_spray_plans > 0u) {
        out_fmt("briefcase_audio summary why %s cues %llu frags %llu smoke_spray_plans %llu",
                why ? why : "-",
                static_cast<unsigned long long>(g_briefcase_cues),
                static_cast<unsigned long long>(g_briefcase_frags),
                static_cast<unsigned long long>(st.smoke_spray_plans));
    }
    if (g_vantage_c.entries > 0u || g_vantage_c.ticks_held > 0u || btc1g::g_btc1.loaded()) {
        const auto tv_u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
        out_fmt("tact_vantages summary why %s on 1 entries %llu ticks_held %llu at_spot %llu ducks %llu "
                "fire_gates %llu dmg_rotates %llu kills %llu glass_util_blocks %llu glass_stealth %llu",
                why ? why : "-", tv_u(g_vantage_c.entries), tv_u(g_vantage_c.ticks_held),
                tv_u(g_vantage_c.at_spot), tv_u(g_vantage_c.ducks), tv_u(g_vantage_c.fire_gates),
                tv_u(g_vantage_c.dmg_rotates), tv_u(g_vantage_c.kills), tv_u(g_vantage_c.glass_util_blocks),
                tv_u(g_vantage_c.glass_stealth));
    }
    if (g_sky_shadow_on || g_sky_shadow_routes > 0u) {
        out_fmt("sky_shadow summary why %s on %d loaded %d routes %llu",
                why ? why : "-", g_sky_shadow_on ? 1 : 0, bsk1g::g_bsk1.loaded() ? 1 : 0,
                static_cast<unsigned long long>(g_sky_shadow_routes));
    }
    {
        const auto& ec = g_ear.counters();
        if (g_hearing_v2_on || ec.scans > 0u || ec.blasts > 0u || ec.cues_emitted > 0u) {
            const auto eu = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
            out_fmt("hearing_v2 summary why %s on %d scans %llu cues %llu lands %llu heavy_lands %llu "
                    "shots %llu blasts %llu supp %llu glass %llu direct %llu edge %llu door %llu "
                    "pre_ads %llu sprint_drops %llu stale_ls_ov %llu",
                    why ? why : "-", g_hearing_v2_on ? 1 : 0, eu(ec.scans), eu(ec.cues_emitted),
                    eu(ec.land_latches), eu(ec.heavy_land_latches), eu(ec.loud_shots), eu(ec.blasts),
                    eu(ec.suppressed_events), eu(ec.glass_events), eu(g_ear_v2_direct_looks),
                    eu(g_ear_v2_cover_edge_looks), eu(g_ear_v2_doorway_looks),
                    eu(g_ear_v2_pre_ads_ticks), eu(g_ear_v2_sprint_drops), eu(g_ear_v2_stale_ls_overrides));
        }
    }
    {
        const auto& qc = g_quiet.counters();
        if (g_quiet_approach_on || qc.approach_ticks > 0u || qc.slice_ticks > 0u) {
            const auto qu = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
            out_fmt("quiet_approach summary why %s on %d approach %llu crouch %llu slice %llu cancels %llu",
                    why ? why : "-", g_quiet_approach_on ? 1 : 0, qu(qc.approach_ticks),
                    qu(qc.crouch_ticks), qu(qc.slice_ticks), qu(qc.cancels));
        }
    }
    if (g_push_clear_on || g_push_clear_c.would_apply > 0u || g_push_clear_c.active_steps > 0u) {
        const auto pu = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
        out_fmt("push_clear summary why %s on %d active %llu searches %llu rays %llu path_corner %llu "
                "vanish_edge %llu side_edge %llu portal %llu direct_spot %llu cleared %llu pre_ads %llu",
                why ? why : "-", g_push_clear_on ? 1 : 0,
                pu(g_push_clear_c.active_steps), pu(g_push_clear_c.searches), pu(g_push_clear_c.rays),
                pu(g_push_clear_c.looks[static_cast<std::size_t>(botedge::Kind::kPathCorner)]),
                pu(g_push_clear_c.looks[static_cast<std::size_t>(botedge::Kind::kVanishEdge)]),
                pu(g_push_clear_c.looks[static_cast<std::size_t>(botedge::Kind::kSideEdge)]),
                pu(g_push_clear_c.looks[static_cast<std::size_t>(botedge::Kind::kPortal)]),
                pu(g_push_clear_c.looks[static_cast<std::size_t>(botedge::Kind::kDirectSpot)]),
                pu(g_push_clear_c.cleared), pu(g_push_clear_c.pre_ads_steps));
    }
    if (g_reload_cover_on || g_rc_tucks > 0u || g_rc_backs > 0u || g_rc_ducks > 0u || g_rc_soh_skips > 0u) {
        out_fmt("reload_cover summary why %s on %d tucks %llu backs %llu ducks %llu soh_skips %llu",
                why ? why : "-", g_reload_cover_on ? 1 : 0,
                static_cast<unsigned long long>(g_rc_tucks),
                static_cast<unsigned long long>(g_rc_backs),
                static_cast<unsigned long long>(g_rc_ducks),
                static_cast<unsigned long long>(g_rc_soh_skips));
    }
    log_impromptu_report("summary", why);
    log_offhand_report("summary", why);
    if (g_nade_tempo > 0u || st.swap_requests > 0u || st.shield_crouch_advances > 0u ||
        g_t2d_dodge_events > 0u || g_t2d_throwbacks > 0u || g_t2d_flushes > 0u) {
        out_fmt("track2d_body summary why %s tempo %u swaps %llu shield_crouch %llu dodge %llu throwback %llu flush %llu",
                why ? why : "-", static_cast<unsigned>(g_nade_tempo),
                static_cast<unsigned long long>(st.swap_requests),
                static_cast<unsigned long long>(st.shield_crouch_advances),
                static_cast<unsigned long long>(g_t2d_dodge_events),
                static_cast<unsigned long long>(g_t2d_throwbacks),
                static_cast<unsigned long long>(g_t2d_flushes));
    }
    g_frame_cost.close();
    if (g_frame_cost_on || g_frame_cost.frames > 0u) {
        const auto fc = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
        out_fmt("frame_cost summary why %s on %d frames %llu over_1000 %llu over_3000 %llu total_us %lld "
                "worst_us %lld worst_t %d odd_steps %llu",
                why ? why : "-", g_frame_cost_on ? 1 : 0, fc(g_frame_cost.frames), fc(g_frame_cost.over_soft),
                fc(g_frame_cost.over_hard), g_frame_cost.total_us, g_frame_cost.worst_us, g_frame_cost.worst_ms,
                fc(g_frame_cost.odd_steps));
    }
    flush_out();
}

void reset_all(const char* why, bool log_first) {
    if (log_first && (g_goal_calls > 0 || g_profile_calls > 0)) {
        log_summary(why);
    }
    if (g_native_corridor_on) {
        for (int i = 0; i < static_cast<int>(botbody::kBotBodyMaxSlots); ++i) {
            fmglue::bpr_abort_native(i, false);
            fmglue::set_off(i);
        }
    }
    disable_all_live_slots();
    g_planner.on_map_init();
    g_corridor.on_map_init();
    g_jump.on_map_init();
    g_offhand.on_map_init();
    trace_jump_live_reset();
    for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
        g_eyes_cache[i] = CachedEyes{};
        g_last_state[i] = botbody::BodyStateOut{};
        g_weap_cache[i] = WeapMetaCache{};
        g_vantage_hold[i].reset();
        g_vantage_out[i] = bottact::VantageHoldOut{};
        g_attn_focus[i] = botattn::FocusOut{};
        g_dmg_alert[i] = botattn::DamageAlert{};
        g_ally_dmg_glance[i] = botattn::DamageAlert{};
        g_oor_state[i] = OorLatchState{};
        g_rear_glance_ms[i] = 0;
        g_vantage_took_dmg[i] = false;
        g_vantage_scored_kill[i] = false;
        g_vantage_rotate_pending[i] = false;
        g_vantage_was_duck[i] = false;
        g_bot_gun_window_range[i] = 0.0f;
        g_profiles[i] = botbody::BotProfile{};
        g_arch_synced[i] = false;
        g_skill_v32[i] = botskill::BotSkillProfile{};
        g_has_v32_preset[i] = false;
        g_is_gremlin_overlay[i] = false;
        g_style_v2[i] = botstyle::BotCombatStyle{};
        g_style_v2_wid[i] = 0u;
        g_style_v2_alt[i] = false;
        g_style_v2_gen[i] = 0u;
        g_style_v2_built_gen[i] = 0u;
        g_push_clear_pre_ads[i] = false;
        g_push_clear_has_focus[i] = false;
        g_push_clear_focus_pt[i] = botbody::Vec3f{};
        g_push_clear_ready_max[i] = 2u;
        g_jump_track[i] = ActiveImpromptuTrack{};
        g_offhand_track[i] = ActiveOffhandTrack{};
        g_pending_hazards[i] = botoffhand::PendingOffhandHazard{};
        g_offhand_cmd_seq[i] = 0u;
        g_offhand_last_throw_ms[i] = -100000;
        g_offhand_last_lethal_ms[i] = -100000;
        g_offhand_last_tactical_ms[i] = -100000;
        g_offhand_last_self_harm_ms[i] = -100000;
        g_last_dealt_dmg_ms[i] = -100000;
        g_last_dealt_dmg_victim[i] = -1;
        g_last_evade_threat[i] = -1;
        g_jump_fail_backoff_ms[i] = 0;
        g_last_goal_seq[i] = 0u;
        g_last_mover_goal_seq[i] = 0u;
        g_brain_goal_seq[i] = 0u;
        g_last_eff_fire_range_sq[i] = 3500.0f * 3500.0f;
        g_tbag[i] = botbrain::TbagState{};
        g_last_corridor_order[i] = botcorridor::OrderWhy::kNone;
        g_last_body_goal_ms[i] = -10000;
        g_weap_seq[i] = 1u;
        g_last_wid[i] = 0u;
        g_last_is_alt[i] = false;
        g_last_reloading[i] = false;
        g_spawn_seq[i] = 0;
        g_accum_slot_gen[i] = 0xFFFFFFFFu;
        g_glass_pulse_gen[i] = 0x80000000u;
        std::memset(&g_local_slots[i], 0, sizeof(g_local_slots[i]));
    }
    g_accum_db_holds = 0u;
    for (std::uint32_t t = 0; t < botbody::VIEW_TIER_COUNT; ++t) g_accum_tier_tot[t] = 0u;
    g_accum_pulses_exec = 0u;
    g_accum_melee_exec = 0u;
    g_accum_vk_shots = 0u;
    g_accum_oh_throws = 0u;
    g_accum_oh_dumps = 0u;
    g_vantage_c = VantageCounters{};
    g_accum_oh_s21 = 0u;
    g_native_corridor_on = false;
    g_fast_move_on = false;
    g_impromptu_jump_on = false;
    g_impromptu_traversal_on = false;
    g_native_offhand_on = false;
    g_missile_evasion_on = false;
    g_peek_throw_guard_on = false;
    g_pxt = botpxt::Counters{};
    g_flash_limit_on = true;
    g_flash_limit = botflash::State{};
    g_nade_tempo = 1u;
    g_live_missiles_ms = -1;
    g_live_missile_count = 0u;
    g_t2d_dodge_events = 0u;
    g_t2d_throwbacks = 0u;
    g_t2d_flushes = 0u;
    g_lost.clear_all();
    g_lost_c = botlost::Counters{};
    g_lane.clear_all();
    g_lane_c = botlane::Counters{};
    g_rooms.clear_all();
    g_rooms_c = botroom::Counters{};
    g_push_clear.clear_all();
    g_push_clear_c = botpush::Counters{};
    for (std::size_t mi = 0u; mi < botoffhand::kMaxLiveMissiles; ++mi) {
        g_missile_first_seen[mi] = MissileFirstSeen{};
    }
    g_opps.clear_all();  // after the old map's last row
    g_opps_c = botcost::OppCounters{};
    g_peek_recent = PeekRecent{};
    g_peek_recent_on = false;
    g_view_c = ViewCounts{};  // after the old map's last row
    for (auto& t : g_view_track) t = ViewTrack{};
    g_mover_seed_on = false;
    g_seed_c = SeedCounts{};
    for (auto& t : g_seed_track) t = SeedTrack{};
    g_legs.clear_all();  // after the old map's last row
    g_legs_c = botlegs::Counters{};
    g_legs_seeded = false;
    g_legs_us = 0;
    g_legs_us_worst = 0;
    for (auto& t : g_legs_track) t = LegsTrack{};
    g_legs_jumpshots = 0u;
    g_legs_dropshots = 0u;
    g_legs_stance_combo = 0u;
    g_gap.clear_all();  // after the old map's last row
    g_gap_c = botgap::Counters{};
    g_gap_seeded = false;
    g_gap_us = 0;
    g_gap_us_worst = 0;
    g_frame_cost = botframe::Counter{};  // after the old map's last row
    g_frame_cost_on = false;
    g_gap_may_all = g_gap_may_yes = 0u;
    g_go_around.clear_all();
    g_go_around_c = botaround::Counters{};
    g_go_around_us = 0;
    g_go_around_us_worst = 0;
    g_echelon.clear_all();
    g_echelon_c = botechelon::Counters{};
    g_no_fit_avoid = {};
    g_no_fit_detours = 0u;
    g_walk_stall_avoid.clear_all();
    g_walk_stall_detours = 0u;
    g_mate_detour.clear_all();
    g_mate_detour_routes = 0u;
    g_round_live_start_ms = -1;
    g_mate_block = {};
    g_choke_team_throw_ms[0] = g_choke_team_throw_ms[1] = -100000;
    g_choke_team_throw_zone[0] = g_choke_team_throw_zone[1] = botnav::belief::kNoZone;
    g_choke_utility_throws = 0u;
    g_choke_wraps = 0u;
    g_choke_solver_fallthroughs = 0u;
    g_api_frame_ms = -100000;
    g_dvar_poll_ms = -100000;
    g_sky_shadow_on = true;
    g_sky_route_threats.clear_all();
    g_sky_shadow_routes = 0u;
    g_hearing_v2_on = false;
    g_quiet_approach_on = false;
    g_ear_dials = botear::MenuDials{};
    g_ear.on_map_reset();
    g_ear_tick_seq = 0u;
    g_seen_as_bot = {};
    g_bot_flashed_last = {};
    g_ear_held_corner = {};
    g_ear_has_focus = {};
    g_last_unsilenced_fire_ms.fill(-100000);
    g_last_ear_cue_ms.fill(-100000);
    g_ear_inv_cue = {};
    g_ear_prev_glass_broken.reset();
    g_ear_glass_init = false;
    g_ear_v2_direct_looks = 0u;
    g_ear_v2_cover_edge_looks = 0u;
    g_ear_v2_doorway_looks = 0u;
    g_ear_v2_pre_ads_ticks = 0u;
    g_ear_v2_sprint_drops = 0u;
    g_ear_v2_stale_ls_overrides = 0u;
    g_quiet.on_map_reset();
    g_briefcase_cue = {};
    g_briefcase_frag_cd_ms = {};
    g_briefcase_cues = 0u;
    g_briefcase_frags = 0u;
    g_tact_midwalk = {};
    g_tact_route_gen = {};
    g_bot_tact_dials = {};
    g_tact_covpath_plans = 0u;
    g_tact_covpath_replans = 0u;
    g_arrive.clear_all(g_arrive_c);  // after the old map's last row
    g_arrive_c = botarrive::Counters{};
    g_ambush_crouch.clear_all();
    g_ambush_prone.clear_all();
    g_has_last_dmg_yaw.fill(false);
    g_last_dmg_yaw_deg.fill(0.0f);
    g_last_dmg_yaw_ms.fill(-100000);
    g_prone_ray_frame_ms = -1;
    g_prone_rays_used_frame = 0;
    g_arrive_crouched = 0u;
    g_arrival_crouch_on = false;
    g_ambush_prone_on = false;
    g_foresight.clear_all();
    g_foresight_c = botforesight::Counters{};
    g_foresight_util_lockouts.reset();
    g_foresight_out = {};
    g_foresight_on = false;
    g_reload_cover.fill(botrc::ReloadCoverState{});
    g_reload_cover_on = false;
    g_rc_tucks = 0u;
    g_rc_backs = 0u;
    g_rc_ducks = 0u;
    g_rc_soh_skips = 0u;
    for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) g_next_corner[i] = NextCorner{};
    for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
        g_peek_track[i] = botpxt::PeekTrack{};
        g_held_throw[i] = botpxt::HeldThrow<botbrain::BrainActionOut>{};
    }
    for (std::uint32_t k = 0; k < kOhKinds; ++k) {
        g_oh_start_kind[k] = 0u;
        g_oh_thrown_kind[k] = 0u;
        g_oh_kept_kind[k] = 0u;
        g_oh_unknown_kind[k] = 0u;
    }
    g_friendly_fire_on = false;
    g_impromptu_extra_traces = 0u;
    g_impromptu_hb_ms = -100000;
    g_offhand_hb_ms = -100000;
    g_offhand_self_harm = 0u;
    g_offhand_traces = 0u;
    g_offhand_seh = 0;
    g_offhand_us_total = 0;
    g_offhand_us_worst = 0;
    g_impromptu_fail = 0u;
    g_impromptu_fall_dmg = 0u;
    g_impromptu_fall_death = 0u;
    g_impromptu_hurt_dmg = 0u;
    g_impromptu_hurt_death = 0u;
    g_impromptu_passive_peeks = 0u;
    g_impromptu_peek_short_land = 0u;
    g_cfg_frame_ms = -1;
    g_us_total = 0;
    g_us_worst = 0;
    g_goal_calls = 0;
    g_profile_calls = 0;
    g_state_calls = 0;
    g_hip_spread_samples = 0;
    g_hip_spread_sum = 0.0;
    g_ads_spread_samples = 0;
    g_ads_spread_sum = 0.0;
    g_summary_logged = false;
}

}  // namespace bodyg

// ------------------------------------------------  -> automatic feeds
void trace_skill_sheet_fill_eyes(botnav::eyes::TickParams& p) {
    if (bodyg::read_dvar_int("bots_skill_sheet", 0) != 1) return;
    const std::int32_t band = p.skill_band;
    const bool valid_bot = p.bot_ent >= 0 && p.bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots);
    botskill::BotSkillProfile sk{};
    if (valid_bot && bodyg::g_has_v32_preset[static_cast<std::size_t>(p.bot_ent)]) {
        sk = bodyg::g_skill_v32[static_cast<std::size_t>(p.bot_ent)];
    } else if (band >= 1 && band <= static_cast<std::int32_t>(botskill::kLevels)) {
        sk = botskill::profile_for_preset(botskill::preset_from_legacy_skill(band));
    } else {
        ++bodyg::g_skill_no_row;
        return;
    }
    const botskill::Stage1LevelOut lv = botskill::eval_profile(botskill::preset_row(sk.preset).name, sk);
    p.use_sheet = true;
    p.kill_lo_ms = lv.row.kill_lo_ms;
    p.kill_hi_ms = lv.row.kill_hi_ms;
    p.held_corner_pct = lv.row.held_corner_pct;
    p.held_corner_min_ms = lv.row.held_corner_min_ms;
    p.wait_spread_pct = lv.row.wait_spread_pct;
    p.slow_chance_pct = lv.row.slow_chance_pct;
    p.dist_slow_ms_per_1000u = lv.row.dist_slow_ms_per_1000u;
    p.dist_slow_cap_ms = lv.row.dist_slow_cap_ms;
    p.head_aim_pct = lv.row.head_aim_pct;
    p.lower_aim_pct = lv.row.lower_aim_pct;
    const bool arch_known = valid_bot && bodyg::g_arch_synced[static_cast<std::size_t>(p.bot_ent)];
    const std::uint8_t aid = arch_known ? bodyg::g_profiles[static_cast<std::size_t>(p.bot_ent)].archetype_id : 13u;
    p.ready_rule_on = true;
    p.ready_react_ms = arch_known ? botskill::live_ready_react_ms_for_arch(lv, aid) : lv.ready_react_ms;
    p.startle_panic_surp_ms = botskill::live_startle_panic_surp_ms_for_arch(lv, aid, bodyg::g_is_oic_gametype);
    p.ready_calm_feet = lv.calm_feet;
    p.unfair_override = lv.unfair_override;
    p.speed_limits = lv.limits;
    p.peripheral_edge_mult = botskill::peripheral_edge_mult(sk.game_sense, lv.unfair_override);
    p.head_only_notice_mult = botskill::head_only_notice_mult(lv.unfair_override);
    p.orient_turn_frac = botskill::orient_turn_frac_v2(
        sk.reflexes, sk.steadiness, sk.habits, aid, lv.calm_feet, lv.unfair_override);
    p.long_range_vision_on = true;
    p.vision_game_sense = sk.game_sense;
    p.ready_max_level = 2u;
    const bool hgv2_on = (bodyg::read_dvar_int("bots_human_gunplay_v2", 1) != 0);
    p.human_gunplay_v2 = hgv2_on;
    if (hgv2_on && !lv.unfair_override) {
        const auto hg = botskill::human_gunplay_v2_params(
            sk.aim, sk.reflexes, sk.steadiness, sk.game_sense, lv.calm_feet, lv.unfair_override);
        p.v2_busy_inner_rate = hg.busy_periph_inner_rate;
        p.v2_busy_edge_rate = hg.busy_periph_edge_rate;
        p.v2_ads_idle_edge_tax = hg.ads_idle_edge_tax;
    }
    if (valid_bot) {
        const auto bi = static_cast<std::size_t>(p.bot_ent);
        // unified P1..P7 AttentionFocus table automatically feeds Ready/Alert focus for every P1..P6 winner
        // (and never for P7 Horizon Scan). Vision baselines (init_react_ms/fov_cos/dist/remember) stay GSC-authored.
        const auto& af = bodyg::g_attn_focus[bi];
        if (af.held_corner) {
            p.held_corner = true;
            p.ready_raising_or_turning = true;
        }
        if (af.has_ready_focus &&
            !(hgv2_on && af.winner == botattn::Priority::kP0DamageTurn)) {
            p.has_ready_focus = true;
            p.ready_focus_pt = botnav::eyes::Vec3f{af.focus_pt.x, af.focus_pt.y, af.focus_pt.z};
            p.ready_max_level = af.ready_max_level;
        }
        if (bodyg::g_profiles[bi].has_style_v2) {
            p.ready_hipfire_steady = bodyg::g_style_v2[bi].tact.hipfire_native_ready;
        }
        if (bodyg::g_jump_track[bi].active &&
            bodyg::g_jump_track[bi].kind == botjump::JUMP_COMBAT_PEEK) {
            p.ready_jump_peek_focused = true;
        }
        if (hgv2_on) {
            p.bot_actively_firing = bodyg::g_last_state[bi].firing_now;
            int nc = 0;
            const bool dmg_ambush = bodyg::g_dmg_alert[bi].active;
            const std::int32_t dmg_hit_ms = bodyg::g_dmg_alert[bi].until_ms - botattn::kDamageTurnDurationMs;
            const bool ear_from_ambush = dmg_ambush &&
                (!bodyg::g_ear_inv_cue[bi].valid ||
                 bodyg::g_ear_inv_cue[bi].first_seen_ms >= dmg_hit_ms - 100);
            if (bodyg::g_ear_has_focus[bi] && !ear_from_ambush) {
                const auto& ep = bodyg::g_ear_focus_pt[bi];
                p.cue_pts[nc++] = botnav::eyes::Vec3f{ep.x, ep.y, ep.z};
            }
            if (bodyg::g_foresight_on &&
                bodyg::g_foresight_out[bi].attn_channel != botforesight::AttnChannel::kNone &&
                bodyg::g_foresight_out[bi].attn_channel != botforesight::AttnChannel::kP0Damage &&
                !(dmg_ambush && bodyg::g_foresight_out[bi].attn_channel == botforesight::AttnChannel::kP1Ear && ear_from_ambush) &&
                nc < 4) {
                const auto& fp = bodyg::g_foresight_out[bi].focus_pt;
                p.cue_pts[nc++] = botnav::eyes::Vec3f{fp.x, fp.y, fp.z};
            }
            p.cue_count = nc;
        }
    }
}

void trace_body_on_eyes_tick(int bot_ent, std::int32_t now_ms, const botnav::eyes::TickResult& res) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    auto& c = bodyg::g_eyes_cache[bot_ent];
    c.has_tick = res.ok;
    c.tick_ms = now_ms;
    c.res = res;
}

bool trace_body_native_offhand_active() {
    return bodyg::g_native_offhand_on;
}

void trace_body_on_spawn(int ent, std::int32_t now_ms) {
    (void)now_ms;
    if (ent < 0 || ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    bodyg::accum_slot_telemetry(ent);
    if (bodyg::g_native_corridor_on) {
        fmglue::bpr_abort_native(ent, false);
        fmglue::set_off(ent);
    }
    ++bodyg::g_spawn_seq[ent];
    if (++bodyg::g_weap_seq[ent] == 0u) bodyg::g_weap_seq[ent] = 1u;
    bodyg::g_last_wid[ent] = 0u;
    bodyg::g_last_is_alt[ent] = false;
    bodyg::g_last_reloading[ent] = false;
    bodyg::g_planner.on_player_spawn(ent);
    bodyg::g_corridor.on_player_spawn(ent);
    bodyg::g_jump.on_player_spawn(ent);
    bodyg::g_offhand.on_player_spawn(ent);
    bodyg::g_jump_track[ent] = bodyg::ActiveImpromptuTrack{};
    bodyg::note_throw_cut(ent, now_ms, "spawn");
    bodyg::g_lost.clear(ent);
    bodyg::g_push_clear.clear_bot(ent);
    bodyg::g_push_clear_pre_ads[ent] = false;
    bodyg::g_push_clear_has_focus[ent] = false;
    bodyg::g_push_clear_ready_max[ent] = 2u;
    bodyg::g_lane.clear(ent);
    bodyg::g_rooms.clear(ent);
    bodyg::g_arrive.clear(ent, bodyg::g_arrive_c);
    bodyg::g_ambush_crouch.clear(ent);
    bodyg::g_ambush_prone.clear(ent);
    bodyg::g_has_last_dmg_yaw[ent] = false;
    bodyg::g_last_dmg_yaw_deg[ent] = 0.0f;
    bodyg::g_last_dmg_yaw_ms[ent] = -100000;
    bodyg::g_foresight.clear(ent);
    bodyg::g_foresight_out[ent] = botforesight::StepOut{};
    bodyg::g_reload_cover[ent] = botrc::ReloadCoverState{};
    bodyg::g_gap.clear(ent, level_time(), bodyg::g_gap_c);
    bodyg::g_legs.clear(ent);
    bodyg::g_legs_track[ent] = bodyg::LegsTrack{};
    bodyg::g_go_around.clear(ent);
    bodyg::g_echelon.clear(ent);
    bodyg::g_no_fit_avoid[ent] = bodyg::NoFitAvoid{};
    bodyg::g_walk_stall_avoid.clear_bot(ent);
    bodyg::g_mate_detour.clear_bot(ent);
    bodyg::g_mate_block[ent] = bodyg::MateBlockSlot{};
    bodyg::g_sky_route_threats.clear_bot(ent);
    bodyg::g_ear.on_spawn(ent);
    bodyg::g_quiet.on_spawn(ent);
    bodyg::g_bot_flashed_last[ent] = false;
    bodyg::g_ear_held_corner[ent] = false;
    bodyg::g_ear_has_focus[ent] = false;
    bodyg::g_last_unsilenced_fire_ms[ent] = -100000;
    bodyg::g_last_ear_cue_ms[ent] = -100000;
    bodyg::g_ear_inv_cue[ent] = bodyg::EarInvestigateCue{};
    bodyg::g_briefcase_cue[ent] = bodyg::BriefcaseCue{};
    bodyg::g_briefcase_frag_cd_ms[ent] = 0;
    bodyg::g_tact_midwalk[ent] = bodyg::TactMidWalkSlot{};
    bodyg::g_last_corridor_order[ent] = botcorridor::OrderWhy::kNone;
    if (bodyg::g_peek_throw_guard_on) botpxt::clear_held(bodyg::g_held_throw[ent], bodyg::g_pxt);
    bodyg::g_offhand_track[ent] = bodyg::ActiveOffhandTrack{};
    bodyg::g_last_dealt_dmg_ms[ent] = -100000;
    bodyg::g_last_dealt_dmg_victim[ent] = -1;
    bodyg::g_last_evade_threat[ent] = -1;
    bodyg::g_jump_fail_backoff_ms[ent] = 0;
    bodyg::g_last_goal_seq[ent] = 0u;
    bodyg::g_last_mover_goal_seq[ent] = 0u;
    bodyg::g_brain_goal_seq[ent] = 0u;
    bodyg::g_tbag[ent] = botbrain::TbagState{};
    bodyg::g_go_around.clear(ent);
    bodyg::g_last_corridor_order[ent] = botcorridor::OrderWhy::kNone;
    bodyg::g_last_body_goal_ms[ent] = -10000;
    bodyg::g_eyes_cache[ent] = bodyg::CachedEyes{};
    bodyg::g_last_state[ent] = botbody::BodyStateOut{};
    bodyg::g_weap_cache[ent] = bodyg::WeapMetaCache{};
    bodyg::g_vantage_hold[ent].reset();
    bodyg::g_vantage_out[ent] = bottact::VantageHoldOut{};
    bodyg::g_attn_focus[ent] = botattn::FocusOut{};
    bodyg::g_dmg_alert[ent] = botattn::DamageAlert{};
    bodyg::g_ally_dmg_glance[ent] = botattn::DamageAlert{};
    bodyg::g_oor_state[ent] = bodyg::OorLatchState{};
    bodyg::g_rear_glance_ms[ent] = 0;
    bodyg::g_vantage_took_dmg[ent] = false;
    bodyg::g_vantage_scored_kill[ent] = false;
    bodyg::g_vantage_rotate_pending[ent] = false;
    bodyg::g_bot_gun_window_range[ent] = 0.0f;
    if (botbody::BotBodySlot* sl = bodyg::slot_ptr(ent)) {
        __try {
            sl->offhand_cmd.active = 0u;
            sl->hold_crouch_until_ms = 0u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&bodyg::g_offhand_seh);
        }
    }
}

void trace_body_on_damage(int victim, int attacker, int dmg, const std::string& mod,
                          const botnav::eyes::Vec3f& hit_dir, std::int32_t now_ms) {
    if (victim < 0 || victim >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    if (dmg > 0) {
        if (attacker >= 0 && attacker < static_cast<int>(botbody::kBotBodyMaxSlots) && attacker != victim) {
            bodyg::g_last_dealt_dmg_ms[attacker] = now_ms;
            bodyg::g_last_dealt_dmg_victim[attacker] = victim;
        }
        boxg::damage(victim, eyesg::g_last_dmg_rear[victim], now_ms);
        if (bodyg::g_vantage_hold[victim].active && bodyg::g_vantage_hold[victim].arrived) {
            bodyg::g_vantage_took_dmg[victim] = true;
        }
        // directional P0_DAMAGE_TURN flinch-orient for victim
        // and 1200 ms adjacent-teammate-hit glance for unengaged allies within 650 u.
        const auto& vs = eyesg::g_eyes.snap(victim);
        const bool has_att =
            (attacker >= 0 && attacker < static_cast<int>(botnav::eyes::kMaxEnts) &&
             eyesg::g_eyes.snap(attacker).active);
        const auto& as = has_att ? eyesg::g_eyes.snap(attacker) : vs;
        const bool enemy_hit =
            !bodyg::g_teambased || !has_att || (vs.team == 0) || (as.team == 0) || (vs.team != as.team);
        if (vs.active && enemy_hit) {
            const botattn::Vec3f vdir{hit_dir.x, hit_dir.y, hit_dir.z};
            const botattn::Vec3f veye{vs.eye.x, vs.eye.y, vs.eye.z};
            const botattn::Vec3f vorg{vs.origin.x, vs.origin.y, vs.origin.z};
            const botattn::Vec3f aorg{as.origin.x, as.origin.y, as.origin.z};
            // gunfire-only far-hit stamp (rejects fall/splash/melee; never triggers on near-misses)
            (void)botopen::note_far_bullet_damage(
                bodyg::g_legs_track[victim].far_bullet_hit, mod.c_str(),
                vorg.x, vorg.y, has_att, aorg.x, aorg.y, attacker, now_ms);
            float p0_blur = 0.0f;
            const bool att_unadmitted = !eyesg::g_eyes.is_target_admitted(victim, attacker);
            if (bodyg::g_human_gunplay_v2_on) {
                const auto sk_v = bodyg::active_v32_profile(victim);
                const auto hg_v = botskill::human_gunplay_v2_params(
                    sk_v.aim, sk_v.reflexes, sk_v.steadiness, sk_v.game_sense, sk_v.calm_feet, sk_v.unfair_override);
                p0_blur = hg_v.p0_dmg_blur_deg;
            }
            if (botattn::try_latch_damage_alert(
                    bodyg::g_dmg_alert[victim], victim, attacker, dmg, mod.c_str(),
                    vdir, veye, vorg, has_att, aorg, now_ms, p0_blur)) {
                botattn::Vec3f hdir{};
                if (botattn::compute_damage_turn_dir(vdir, has_att, aorg, vorg, hdir)) {
                    bodyg::g_has_last_dmg_yaw[victim] = true;
                    bodyg::g_last_dmg_yaw_deg[victim] = std::atan2(hdir.y, hdir.x) * 57.2957795f;
                    bodyg::g_last_dmg_yaw_ms[victim] = now_ms;
                    if (bodyg::g_foresight_on) {
                        botforesight::ThreatCueIn dc{};
                        dc.kind = botforesight::ThreatKind::kDamage;
                        if (bodyg::g_human_gunplay_v2_on && p0_blur > 0.0f && att_unadmitted &&
                            bodyg::g_dmg_alert[victim].active) {
                            // project kDamage dc.pos along blurred look_pt direction at attacker dist!
                            const float bx = bodyg::g_dmg_alert[victim].look_pt.x - veye.x;
                            const float by = bodyg::g_dmg_alert[victim].look_pt.y - veye.y;
                            const float bl = std::hypot(bx, by);
                            const float att_d = has_att ? std::hypot(aorg.x - vorg.x, aorg.y - vorg.y) : 450.0f;
                            const float proj_d = (att_d > 10.0f) ? att_d : 450.0f;
                            if (bl > 1e-3f) {
                                dc.pos = botforesight::V3{
                                    vorg.x + (bx / bl) * proj_d,
                                    vorg.y + (by / bl) * proj_d,
                                    has_att ? aorg.z : vorg.z};
                            } else {
                                dc.pos = botforesight::V3{
                                    vorg.x + hdir.x * proj_d, vorg.y + hdir.y * proj_d,
                                    has_att ? aorg.z : vorg.z};
                            }
                        } else {
                            dc.pos = has_att ? botforesight::V3{aorg.x, aorg.y, aorg.z}
                                             : botforesight::V3{vorg.x + hdir.x * 450.0f, vorg.y + hdir.y * 450.0f, vorg.z};
                        }
                        dc.subject_ent = static_cast<std::int16_t>(attacker);
                        dc.zone_id = beliefg::zone_of_pos(dc.pos.x, dc.pos.y, dc.pos.z);
                        dc.directed_at_me = true;
                        dc.direct_los = true;
                        dc.preserve_damage_blur = bodyg::g_human_gunplay_v2_on;
                        bodyg::g_foresight.note_threat(
                            true, victim, dc, now_ms, bodyg::foresight_skill_for_bot(victim), bodyg::g_foresight_c);
                    }
                    if (bodyg::g_teambased && vs.team != 0) {
                    const botattn::Vec3f glance_pt{
                        vs.eye.x + hdir.x * botattn::kDamageAllyGlanceLookDistU,
                        vs.eye.y + hdir.y * botattn::kDamageAllyGlanceLookDistU,
                        vs.eye.z};
                    for (int ally = 0; ally < static_cast<int>(botbody::kBotBodyMaxSlots); ++ally) {
                        if (ally == victim || ally == attacker) continue;
                        if (!bodyg::g_seen_as_bot[static_cast<std::size_t>(ally)]) continue;
                        const auto& als = eyesg::g_eyes.snap(ally);
                        if (!als.active || !als.alive || eyesg::g_remote_or_linked[ally]) continue;
                        if (als.team != vs.team) continue;
                        if (bodyg::g_last_state[ally].target_ent >= 0) continue;  // already engaged
                        const float dx = als.origin.x - vs.origin.x;
                        const float dy = als.origin.y - vs.origin.y;
                        const float dz = als.origin.z - vs.origin.z;
                        const float d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 > 650.0f * 650.0f) continue;
                        bool aware = (d2 <= 280.0f * 280.0f);
                        if (!aware) {
                            const float fa[3] = {als.eye.x, als.eye.y, als.eye.z};
                            const float fb[3] = {vs.eye.x, vs.eye.y, vs.eye.z};
                            aware = trace_sight_line_clear(fa, fb, now_ms);
                        }
                        if (!aware) continue;
                        const std::uint8_t victim_zone = beliefg::zone_of_pos(vs.origin.x, vs.origin.y, vs.origin.z);
                        if (bodyg::g_hearing_v2_on) {
                            botear::HearCue ahc{};
                            ahc.heard = true;
                            ahc.listener_ent = ally;
                            ahc.mover_ent = attacker;
                            ahc.kind = botear::SoundKind::kLoudShot;
                            ahc.origin = botear::V3{glance_pt.x, glance_pt.y, vs.origin.z};
                            ahc.dist = std::sqrt(d2);
                            ahc.eff_range = 650.0f;
                            ahc.rel = 180;
                            ahc.heard_ms = now_ms;
                            bodyg::deliver_ear_cue_v2(ahc, now_ms, victim_zone);
                        }
                        bodyg::g_ally_dmg_glance[ally] = botattn::DamageAlert{
                            true, attacker, glance_pt, now_ms + botattn::kDamageAllyGlanceMs};
                        if (!bodyg::g_hearing_v2_on && bodyg::g_foresight_on) {
                            botforesight::ThreatCueIn ac{};
                            ac.kind = botforesight::ThreatKind::kGunfire;
                            ac.pos = botforesight::V3{glance_pt.x, glance_pt.y, vs.origin.z};
                            ac.subject_ent = static_cast<std::int16_t>(attacker);
                            ac.zone_id = beliefg::zone_of_pos(ac.pos.x, ac.pos.y, ac.pos.z);
                            if (ac.zone_id == botforesight::kNoZone) ac.zone_id = victim_zone;
                            ac.directed_at_me = (d2 <= (200.0f * 200.0f));  // dropped/hit teammate < 5 m
                            ac.direct_los = false;
                            bodyg::g_foresight.note_threat(
                                true, ally, ac, now_ms, bodyg::foresight_skill_for_bot(ally), bodyg::g_foresight_c);
                        }
                    }
                    }
                }
            }
        }
    }
    if (attacker == victim && dmg > 0 &&
        (now_ms - bodyg::g_offhand_last_throw_ms[victim]) <= 6000 &&
        bodyg::g_offhand_last_self_harm_ms[victim] != now_ms &&
        (mod == "MOD_GRENADE" || mod == "MOD_GRENADE_SPLASH" || mod == "MOD_SUICIDE")) {
        ++bodyg::g_offhand_self_harm;
        bodyg::g_offhand_last_self_harm_ms[victim] = now_ms;
    }
    auto& tr = bodyg::g_jump_track[victim];
    const bool in_window = tr.active || (tr.landed_window_open && (now_ms - tr.land_ms) <= 300);
    if (!in_window) return;
    if (mod == "MOD_FALLING" && !tr.counted_fall_dmg) {
        ++bodyg::g_impromptu_fall_dmg;
        tr.counted_fall_dmg = true;
    } else if (mod == "MOD_TRIGGER_HURT") {
        ++bodyg::g_impromptu_hurt_dmg;
    }
}

void trace_body_on_death(int victim, int attacker, const std::string& mod, std::int32_t now_ms) {
    if (victim < 0 || victim >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    bodyg::g_vantage_hold[victim].reset();
    bodyg::g_vantage_out[victim] = bottact::VantageHoldOut{};
    bodyg::g_attn_focus[victim] = botattn::FocusOut{};
    bodyg::g_dmg_alert[victim] = botattn::DamageAlert{};
    bodyg::g_ally_dmg_glance[victim] = botattn::DamageAlert{};
    bodyg::g_oor_state[victim] = bodyg::OorLatchState{};
    bodyg::g_rear_glance_ms[victim] = 0;
    bodyg::g_vantage_took_dmg[victim] = false;
    bodyg::g_vantage_scored_kill[victim] = false;
    bodyg::g_vantage_rotate_pending[victim] = false;
    if (attacker >= 0 && attacker < static_cast<int>(botbody::kBotBodyMaxSlots) && attacker != victim &&
        bodyg::g_vantage_hold[attacker].active && bodyg::g_vantage_hold[attacker].arrived) {
        bodyg::g_vantage_scored_kill[attacker] = true;
        ++bodyg::g_vantage_c.kills;
    }
    stuckg::g_log.death(victim, attacker, now_ms);
    boxg::end_life(victim, attacker, now_ms);
    if (attacker == victim &&
        (now_ms - bodyg::g_offhand_last_throw_ms[victim]) <= 6000 &&
        bodyg::g_offhand_last_self_harm_ms[victim] != now_ms &&
        (mod == "MOD_GRENADE" || mod == "MOD_GRENADE_SPLASH" || mod == "MOD_SUICIDE")) {
        ++bodyg::g_offhand_self_harm;
        bodyg::g_offhand_last_self_harm_ms[victim] = now_ms;
    }
    auto& tr = bodyg::g_jump_track[victim];
    const bool in_window = tr.active || (tr.landed_window_open && (now_ms - tr.land_ms) <= 300);
    if (in_window) {
        if (mod == "MOD_FALLING") {
            ++bodyg::g_impromptu_fall_death;
            if (!tr.counted_fall_dmg) {
                ++bodyg::g_impromptu_fall_dmg;
                tr.counted_fall_dmg = true;
            }
        } else if (mod == "MOD_TRIGGER_HURT") {
            ++bodyg::g_impromptu_hurt_death;
        }
    }
    tr = bodyg::ActiveImpromptuTrack{};
    bodyg::note_throw_cut(victim, now_ms, "death");
    bodyg::g_lost.clear(victim);
    bodyg::g_lane.clear(victim);
    bodyg::g_rooms.clear(victim);
    bodyg::g_arrive.clear(victim, bodyg::g_arrive_c);
    bodyg::g_ambush_crouch.clear(victim);
    bodyg::g_ambush_prone.clear(victim);
    bodyg::g_has_last_dmg_yaw[victim] = false;
    bodyg::g_last_dmg_yaw_deg[victim] = 0.0f;
    bodyg::g_last_dmg_yaw_ms[victim] = -100000;
    bodyg::g_foresight.clear(victim);
    bodyg::g_foresight_out[victim] = botforesight::StepOut{};
    bodyg::g_reload_cover[victim] = botrc::ReloadCoverState{};
    if (bodyg::g_foresight_on) {
        const auto& vs_d = eyesg::g_eyes.snap(victim);
        const botforesight::V3 vpos{vs_d.origin.x, vs_d.origin.y, vs_d.origin.z};
        for (int b = 0; b < static_cast<int>(botbody::kBotBodyMaxSlots); ++b) {
            if (b == victim || !bodyg::g_seen_as_bot[static_cast<std::size_t>(b)]) continue;
            const auto& bs_d = eyesg::g_eyes.snap(b);
            if (!bs_d.active || !bs_d.alive) continue;
            if (bodyg::g_teambased && bs_d.team != 0 && vs_d.team == bs_d.team) continue;
            std::array<botforesight::AllyInfo, botbody::kBotBodyMaxSlots> allies{};
            std::size_t an = 0u;
            if (bodyg::g_teambased && bs_d.team != 0) {
                for (int a = 0; a < static_cast<int>(botbody::kBotBodyMaxSlots); ++a) {
                    if (a == b || a == victim) continue;
                    const auto& as_d = eyesg::g_eyes.snap(a);
                    if (!as_d.active || !as_d.alive || as_d.team != bs_d.team) continue;
                    const float ayr = as_d.viewangles.y * 0.01745329252f;
                    allies[an++] = botforesight::AllyInfo{
                        botforesight::V3{as_d.origin.x, as_d.origin.y, as_d.origin.z},
                        std::cos(ayr), std::sin(ayr),
                        bodyg::g_last_state[a].target_ent >= 0,
                    };
                }
            }
            bodyg::g_foresight.on_enemy_death(
                true, b, victim, vpos, allies.data(), an, bodyg::foresight_skill_for_bot(b), bodyg::g_foresight_c,
                botforesight::V3{bs_d.origin.x, bs_d.origin.y, bs_d.origin.z}, true);
        }
    }
    bodyg::g_gap.clear(victim, level_time(), bodyg::g_gap_c);
    bodyg::g_legs.clear(victim);
    bodyg::g_legs_track[victim] = bodyg::LegsTrack{};
    bodyg::g_go_around.clear(victim);
    bodyg::g_echelon.clear(victim);
    bodyg::g_no_fit_avoid[victim] = bodyg::NoFitAvoid{};
    bodyg::g_walk_stall_avoid.clear_bot(victim);
    bodyg::g_mate_detour.clear_bot(victim);
    bodyg::g_mate_block[victim] = bodyg::MateBlockSlot{};
    bodyg::g_sky_route_threats.clear_bot(victim);
    bodyg::g_ear.on_death(victim);
    bodyg::g_quiet.on_death(victim);
    bodyg::g_bot_flashed_last[victim] = false;
    bodyg::g_ear_held_corner[victim] = false;
    bodyg::g_ear_has_focus[victim] = false;
    bodyg::g_last_unsilenced_fire_ms[victim] = -100000;
    bodyg::g_last_ear_cue_ms[victim] = -100000;
    bodyg::g_ear_inv_cue[victim] = bodyg::EarInvestigateCue{};
    bodyg::g_briefcase_cue[victim] = bodyg::BriefcaseCue{};
    bodyg::g_briefcase_frag_cd_ms[victim] = 0;
    bodyg::g_tact_midwalk[victim] = bodyg::TactMidWalkSlot{};
    bodyg::g_last_corridor_order[victim] = botcorridor::OrderWhy::kNone;
    if (bodyg::g_peek_throw_guard_on) botpxt::clear_held(bodyg::g_held_throw[victim], bodyg::g_pxt);
    bodyg::g_offhand_track[victim] = bodyg::ActiveOffhandTrack{};
    bodyg::g_last_dealt_dmg_ms[victim] = -100000;
    bodyg::g_last_dealt_dmg_victim[victim] = -1;
    bodyg::g_last_evade_threat[victim] = -1;
    bodyg::g_jump_fail_backoff_ms[victim] = 0;
    if (bodyg::g_native_corridor_on) {
        fmglue::bpr_abort_native(victim, false);
        fmglue::set_off(victim);
    }
    bodyg::g_corridor.on_player_spawn(victim);
    bodyg::g_jump.on_player_spawn(victim);
    bodyg::g_offhand.on_player_spawn(victim);
    bodyg::g_eyes_cache[victim] = bodyg::CachedEyes{};
    for (int b = 0; b < static_cast<int>(botbody::kBotBodyMaxSlots); ++b) {
        if (bodyg::g_eyes_cache[b].has_tick && bodyg::g_eyes_cache[b].res.best_ent == victim) {
            bodyg::g_eyes_cache[b].res.best_ent = -1;
        }
    }
    if (botbody::BotBodySlot* sl = bodyg::slot_ptr(victim)) {
        __try {
            sl->aim_plan.view_tier = botbody::VIEW_YIELD_REMOTE;
            sl->btn_cmd.combat_btn_active = 0u;
            sl->offhand_cmd.active = 0u;
            sl->hold_crouch_until_ms = 0u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&bodyg::g_seh_faults);
        }
    }
}

void trace_body_on_round(int kind) {
    (void)kind;
    for (int i = 0; i < static_cast<int>(botbody::kBotBodyMaxSlots); ++i) {
        bodyg::accum_slot_telemetry(i);
        if (bodyg::g_native_corridor_on) {
            fmglue::bpr_abort_native(i, false);
            fmglue::set_off(i);
        }
    }
    bodyg::g_planner.on_round();
    bodyg::g_corridor.on_round();
    for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
        bodyg::g_jump.on_player_spawn(static_cast<int>(i));
        bodyg::g_offhand.on_player_spawn(static_cast<int>(i));
        bodyg::g_jump_track[i] = bodyg::ActiveImpromptuTrack{};
        bodyg::note_throw_cut(static_cast<int>(i), -1, "round");
        if (bodyg::g_peek_throw_guard_on) botpxt::clear_held(bodyg::g_held_throw[i], bodyg::g_pxt);
        bodyg::g_offhand_track[i] = bodyg::ActiveOffhandTrack{};
        bodyg::g_pending_hazards[i] = botoffhand::PendingOffhandHazard{};
        bodyg::g_offhand_last_lethal_ms[i] = -100000;
        bodyg::g_offhand_last_tactical_ms[i] = -100000;
        bodyg::g_last_dealt_dmg_ms[i] = -100000;
        bodyg::g_last_dealt_dmg_victim[i] = -1;
        bodyg::g_last_evade_threat[i] = -1;
        bodyg::g_jump_fail_backoff_ms[i] = 0;
        bodyg::g_last_goal_seq[i] = 0u;
        bodyg::g_last_mover_goal_seq[i] = 0u;
        bodyg::g_brain_goal_seq[i] = 0u;
        bodyg::g_last_corridor_order[i] = botcorridor::OrderWhy::kNone;
        bodyg::g_last_body_goal_ms[i] = -10000;
        bodyg::g_eyes_cache[i] = bodyg::CachedEyes{};
        bodyg::g_last_state[i] = botbody::BodyStateOut{};
        if (++bodyg::g_weap_seq[i] == 0u) bodyg::g_weap_seq[i] = 1u;
        bodyg::g_last_wid[i] = 0u;
        bodyg::g_last_is_alt[i] = false;
        bodyg::g_last_reloading[i] = false;
        if (botbody::BotBodySlot* sl = bodyg::slot_ptr(static_cast<int>(i))) {
            __try {
                sl->offhand_cmd.active = 0u;
                sl->hold_crouch_until_ms = 0u;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                InterlockedIncrement(&bodyg::g_offhand_seh);
            }
        }
    }
    bodyg::flash_limit_new_round();
    bodyg::g_lost.clear_all();
    bodyg::g_lane.clear_all();
    bodyg::g_rooms.clear_all();
    bodyg::g_arrive.clear_all(bodyg::g_arrive_c);
    bodyg::g_ambush_crouch.clear_all();
    bodyg::g_ambush_prone.clear_all();
    bodyg::g_has_last_dmg_yaw.fill(false);
    bodyg::g_last_dmg_yaw_deg.fill(0.0f);
    bodyg::g_last_dmg_yaw_ms.fill(-100000);
    bodyg::g_prone_ray_frame_ms = -1;
    bodyg::g_prone_rays_used_frame = 0;
    bodyg::g_foresight.clear_all();
    bodyg::g_foresight_util_lockouts.reset();
    bodyg::g_foresight_out = {};
    bodyg::g_reload_cover.fill(botrc::ReloadCoverState{});
    bodyg::g_gap.clear_all();
    bodyg::g_legs.clear_all();
    for (auto& t : bodyg::g_legs_track) t = bodyg::LegsTrack{};
    bodyg::g_go_around.clear_all();
    bodyg::g_echelon.clear_all();
    bodyg::g_echelon_c = botechelon::Counters{};
    bodyg::g_no_fit_avoid = {};
    bodyg::g_walk_stall_avoid.clear_all();
    bodyg::g_mate_detour.clear_all();
    bodyg::g_round_live_start_ms = -1;
    bodyg::g_mate_block = {};
    bodyg::g_choke_team_throw_ms[0] = bodyg::g_choke_team_throw_ms[1] = -100000;
    bodyg::g_choke_team_throw_zone[0] = bodyg::g_choke_team_throw_zone[1] = botnav::belief::kNoZone;
    bodyg::g_sky_route_threats.clear_all();
    bodyg::g_ear.on_round_reset();
    bodyg::g_quiet.on_round_reset();
    bodyg::g_push_clear.clear_all();
    for (std::uint32_t i = 0u; i < botbody::kBotBodyMaxSlots; ++i) {
        bodyg::g_push_clear_pre_ads[i] = false;
        bodyg::g_push_clear_has_focus[i] = false;
        bodyg::g_push_clear_ready_max[i] = 2u;
    }
    for (std::size_t mi = 0u; mi < botoffhand::kMaxLiveMissiles; ++mi) {
        bodyg::g_missile_first_seen[mi] = bodyg::MissileFirstSeen{};
    }
    bodyg::g_bot_flashed_last = {};
    bodyg::g_ear_held_corner = {};
    bodyg::g_ear_has_focus = {};
    bodyg::g_last_unsilenced_fire_ms.fill(-100000);
    bodyg::g_last_ear_cue_ms.fill(-100000);
    bodyg::g_ear_inv_cue = {};
    bodyg::g_ear_glass_init = false;
    bodyg::g_briefcase_cue = {};
    bodyg::g_briefcase_frag_cd_ms = {};
    bodyg::g_tact_midwalk = {};
    bodyg::g_tact_route_gen = {};
    for (auto& vh : bodyg::g_vantage_hold) vh.reset();
    bodyg::g_vantage_out = {};
    bodyg::g_attn_focus = {};
    bodyg::g_dmg_alert = {};
    bodyg::g_ally_dmg_glance = {};
    bodyg::g_oor_state = {};
    bodyg::g_rear_glance_ms = {};
    bodyg::g_vantage_took_dmg = {};
    bodyg::g_vantage_scored_kill = {};
    bodyg::g_vantage_rotate_pending = {};
    bodyg::g_vantage_burns.clear_all();
}

bottact::SkillTactDials trace_body_tact_dials(int bot_ent) {
    return bodyg::tact_dials_for_bot(bot_ent);
}

bool trace_body_tact_vantages_on() {
    return true;
}

bool trace_body_vantage_active(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
        return false;
    }
    return bottact::vantage_hold_yields_competitors(bodyg::g_vantage_hold[bot_ent]);
}

const bottact::VantageHoldState* trace_body_vantage_state(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return nullptr;
    return &bodyg::g_vantage_hold[bot_ent];
}

const bottact::VantageHoldOut* trace_body_vantage_out(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return nullptr;
    return &bodyg::g_vantage_out[bot_ent];
}

void trace_body_vantage_begin(int bot_ent, std::uint32_t post_idx, const botbtc1::VantagePost& post,
                              std::int32_t now_ms, std::int32_t hold_cap_ms,
                              float arrival_radius_u) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    bottact::begin_vantage_hold(bodyg::g_vantage_hold[bot_ent], post_idx, post, now_ms, hold_cap_ms, arrival_radius_u);
    bodyg::g_vantage_took_dmg[bot_ent] = false;
    bodyg::g_vantage_scored_kill[bot_ent] = false;
    bodyg::g_vantage_rotate_pending[bot_ent] = false;
    bodyg::g_vantage_was_duck[bot_ent] = false;
    ++bodyg::g_vantage_c.entries;
}

void trace_body_vantage_clear(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    bodyg::g_vantage_hold[bot_ent].reset();
    bodyg::g_vantage_out[bot_ent] = bottact::VantageHoldOut{};
    bodyg::g_vantage_took_dmg[bot_ent] = false;
    bodyg::g_vantage_scored_kill[bot_ent] = false;
    bodyg::g_vantage_rotate_pending[bot_ent] = false;
}

bool trace_body_vantage_consume_rotate(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
        return false;
    }
    const bool r = bodyg::g_vantage_rotate_pending[bot_ent];
    bodyg::g_vantage_rotate_pending[bot_ent] = false;
    return r;
}

bool trace_body_vantage_is_burned(int bot_ent, const botbtc1::Vec3f& pos, std::int32_t now_ms) {
    return bodyg::g_vantage_burns.is_burned(bot_ent, pos, now_ms);
}

float trace_body_gun_window_range(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return 0.0f;
    return bodyg::g_bot_gun_window_range[bot_ent];
}

bool trace_body_sky_shadow_on() {
    return bodyg::g_sky_shadow_on;
}

void trace_body_set_sky_route_threat(int bot_ent, const botskyshadow::RouteThreat& threat,
                                     std::int32_t now_ms,
                                     std::int32_t ttl_ms) {
    if (!bodyg::g_sky_shadow_on) {
        bodyg::g_sky_route_threats.clear_bot(bot_ent);
        return;
    }
    bodyg::g_sky_route_threats.set(bot_ent, threat, now_ms, ttl_ms);
}

void trace_body_clear_sky_route_threat(int bot_ent) {
    bodyg::g_sky_route_threats.clear_bot(bot_ent);
}

// Read-only local-investigate cue getter for the brain layer (Noise v2 Sec 3.5; zero BeliefEngine writes).
bool trace_body_ear_investigate_cue(int bot_ent, bodyg::EarInvestigateCue* out) {
    if (!bodyg::g_hearing_v2_on || !out || bot_ent < 0 ||
        bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
        return false;
    }
    const auto& ic = bodyg::g_ear_inv_cue[static_cast<std::size_t>(bot_ent)];
    if (!ic.valid || !beliefg::g_hear.has_cue(bot_ent)) return false;
    *out = ic;
    return true;
}

float trace_body_eff_fire_range_sq(int bot_ent) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
        return 3500.0f * 3500.0f;
    }
    const float r2 = bodyg::g_last_eff_fire_range_sq[bot_ent];
    return (r2 > 1.0f) ? r2 : (3500.0f * 3500.0f);
}

// Read-only Track 2D.2 secondary-swap query for cross-module callers.
bool trace_body_secondary_swap(int bot_ent, std::uint8_t* out_reason) {
    if (out_reason) *out_reason = botbody::SWAP_NONE;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return false;
    const auto& st = bodyg::g_last_state[bot_ent];
    if (!st.want_secondary_swap) return false;
    if (out_reason) *out_reason = st.swap_reason;
    return true;
}

// Read-only post-upward-climb guard query (true for 5 s after completing an upward ladder/catch climb).
bool trace_body_recent_upward_climb(int bot_ent, std::int32_t now_ms) {
    return bodyg::g_corridor.recent_upward_climb(bot_ent, now_ms);
}

// Read-only S&D/DD/Sab heard briefcase audio cue getter (plant=1, defuse=2).
bool trace_body_briefcase_cue(int bot_ent, std::int32_t now_ms, botbody::Vec3f* out_pos,
                              int* out_kind, std::int32_t* out_heard_ms) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return false;
    const auto& bc = bodyg::g_briefcase_cue[static_cast<std::size_t>(bot_ent)];
    if (!bc.active || now_ms < bc.heard_ms || (now_ms - bc.heard_ms) > 3000) return false;
    if (out_pos) *out_pos = bc.pos;
    if (out_kind) *out_kind = bc.kind;
    if (out_heard_ms) *out_heard_ms = bc.heard_ms;
    return true;
}

// Read-only teammate-blocked-at-goal / blocked-behind-teammate + reverse camper-blocking-teammate signal.
bool trace_body_mate_block_signal(int bot_ent, bodyg::MateBlockSignal* out) {
    if (!out) return false;
    *out = bodyg::MateBlockSignal{};
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return false;
    const std::int32_t now_ms = level_time();
    const auto& self_snap = eyesg::g_eyes.snap(bot_ent);
    const bool is_infect_survivor = bodyg::g_is_infect_gametype && self_snap.active && (self_snap.team == 2);
    const bool spawn_rush_exempt = botstall::is_mate_detour_exempt(now_ms, bodyg::g_round_live_start_ms, false);
    const bool self_arrived = (bodyg::g_last_state[bot_ent].goal_status == botbody::kGoalStatusArrived);
    const botbody::InfectMateBlockPolicy mbp =
        botbody::eval_infect_mate_block_policy(spawn_rush_exempt, is_infect_survivor, self_arrived);
    if (!mbp.allow_forward_scan_and_signal && !mbp.allow_reverse_vacate_signal) {
        return false;
    }

    // 1) Forward signal: am I stalled behind a stationary teammate / blocked at my goal?
    // (enabled for moving/approaching Infected survivors so stair/catwalk jams re-pick a spot.)
    if (mbp.allow_forward_scan_and_signal) {
        const auto& mb = bodyg::g_mate_block[static_cast<std::size_t>(bot_ent)];
        if (mb.active && mb.blocker_ent >= 0 && mb.blocker_ent < static_cast<int>(botbody::kBotBodyMaxSlots) &&
            now_ms >= mb.last_ms && (now_ms - mb.last_ms) <= 600) {
            const auto& bsnap = eyesg::g_eyes.snap(mb.blocker_ent);
            if (bsnap.active && bsnap.alive) {
                const std::int32_t elapsed = (now_ms > mb.start_ms) ? (now_ms - mb.start_ms) : 0;
                out->blocker_ent = mb.blocker_ent;
                out->blocked_ms = elapsed;
                out->blocked_at_goal = mb.at_goal && (mb.occupied_landing || elapsed >= 500);
                out->blocked_behind_mate = (elapsed >= botcorridor::kStuckReplanMs) || out->blocked_at_goal;
            }
        }
    }

    // 2) Reverse signal: is another living teammate stalled behind ME (camper step-aside)?
    // (Infected survivor fortress holders stay exempt from vacating!)
    if (mbp.allow_reverse_vacate_signal) {
        std::int32_t best_ms = -1;
        for (int other = 0; other < static_cast<int>(botbody::kBotBodyMaxSlots); ++other) {
            if (other == bot_ent) continue;
            const auto& om = bodyg::g_mate_block[static_cast<std::size_t>(other)];
            if (!om.active || om.blocker_ent != bot_ent) continue;
            if (now_ms < om.last_ms || (now_ms - om.last_ms) > 600) continue;
            const auto& osnap = eyesg::g_eyes.snap(other);
            if (!osnap.active || !osnap.alive) continue;
            const std::int32_t o_elapsed = (now_ms > om.start_ms) ? (now_ms - om.start_ms) : 0;
            if ((o_elapsed >= botcorridor::kStuckReplanMs || om.occupied_landing) && o_elapsed > best_ms) {
                best_ms = o_elapsed;
                out->blocking_teammate = true;
                out->blocked_mate_ent = other;
                out->blocking_mate_ms = o_elapsed;
                out->blocked_mate_pos = om.my_pos;
            }
        }
    }
    return out->blocked_behind_mate || out->blocked_at_goal || out->blocking_teammate;
}

// 20 Hz frame_sync hook (Noise v2 Sec 3.1 & 3.2): landing latches, live window glass breaks,
// and staggered 5 Hz native ear scan. Dormant (immediate return) when both v2 switches are OFF.
void trace_body_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags) {
    using namespace bodyg;
    if ((sync_flags & botnav::eyes::kSyncPrematchDone) == 0u) {
        g_round_live_start_ms = -1;
    } else if (g_round_live_start_ms < 0) {
        g_round_live_start_ms = now_ms;
    }
    // Track 1A.2: refresh bottickfix.dll body API once per 50 ms frame (even when Noise v2 is OFF).
    resolve_api_for_frame(now_ms);
    // Track 2D.3: scan live Frag/Semtex ET_MISSILE entities once per 50 ms frame (0 overhead when bots_nade_tempo == 0).
    scan_live_missiles_50ms(now_ms);
    if (!g_hearing_v2_on && !g_quiet_approach_on) return;
    poll_ear_menu_dials();
    if (!g_ear_dials.active()) return;

    const auto snaps = build_ear_snaps();
    for (int i = 0; i < botear::kMaxEnts; ++i) {
        g_ear.sync_player(i, snaps[static_cast<std::size_t>(i)], now_ms);
    }

    // 20 Hz window glass break detection via botnav::glass_live (emits local kGlassBreak cues).
    if (polyg::pg_loaded && glass_live_on()) {
        const auto& g = glass_now();
        if (g.known) {
            if (!g_ear_glass_init) {
                g_ear_prev_glass_broken = g.broken;
                g_ear_glass_init = true;
            } else {
                const auto newly = g.broken & ~g_ear_prev_glass_broken;
                if (newly.any()) {
                    const std::uint32_t lim = (g.count < botnav::glass_live::kMaxPieces)
                                                  ? g.count
                                                  : static_cast<std::uint32_t>(botnav::glass_live::kMaxPieces);
                    std::array<botear::HearCue, botear::kMaxEnts> gcues{};
                    for (std::uint32_t p = 0u; p < lim; ++p) {
                        if (!newly.test(p)) continue;
                        for (const auto& L : polyg::pg_poly.f.links) {
                            if (L.kind != botnav::poly::kPane || L.piece != p) continue;
                            const botear::V3 gpos{
                                static_cast<float>(0.5 * (L.take[0].x + L.land[0].x)),
                                static_cast<float>(0.5 * (L.take[0].y + L.land[0].y)),
                                static_cast<float>(0.5 * (L.take[0].z + L.land[0].z)),
                            };
                            int breaker = -1;
                            int breaker_team = 0;
                            float best_d2 = 128.0f * 128.0f;
                            for (int i = 0; i < botear::kMaxEnts; ++i) {
                                const auto& ms = snaps[static_cast<std::size_t>(i)];
                                if (!ms.alive) continue;
                                const float dx = ms.origin.x - gpos.x;
                                const float dy = ms.origin.y - gpos.y;
                                const float dz = ms.origin.z - gpos.z;
                                const float d2 = dx * dx + dy * dy + dz * dz;
                                if (d2 < best_d2) {
                                    best_d2 = d2;
                                    breaker = i;
                                    breaker_team = ms.team;
                                }
                            }
                            const int n = g_ear.note_glass_break(
                                breaker, breaker_team, gpos, snaps, now_ms, g_teambased, g_ear_dials, gcues);
                            for (int k = 0; k < n; ++k) deliver_ear_cue_v2(gcues[static_cast<std::size_t>(k)], now_ms);
                            break;
                        }
                    }
                }
                g_ear_prev_glass_broken = g.broken;
            }
        }
    }

    // Staggered 5 Hz native ear scan (every 4th 50 ms tick per living bot).
    ++g_ear_tick_seq;
    for (int i = 0; i < botear::kMaxEnts; ++i) {
        const auto& ms = snaps[static_cast<std::size_t>(i)];
        if (!ms.alive || !ms.is_bot || ms.remote) continue;
        if (!botear::EarSystem::should_scan_bot(i, g_ear_tick_seq)) continue;
        const botear::HearCue hc = g_ear.scan_listener(i, snaps, now_ms, g_teambased, g_ear_dials);
        if (hc.heard) deliver_ear_cue_v2(hc, now_ms);
    }
}

// Raw gunfire hook called BEFORE trace_belief_on_fire (Noise v2 Sec 3.1 & 3.2):
// emits local unsuppressed gunfire glance cues within ~1550 u (under BOTH bots_hearing_v2=1 and 0!),
// pushes ALL loud non-silenced shots into NoiseMaskRing, and emits close suppressed cues.
void trace_body_on_fire(int shooter, std::int32_t now_ms) {
    using namespace bodyg;
    if (!g_native_body_on && !g_hearing_v2_on && !g_quiet_approach_on) return;
    if (shooter < 0 || shooter >= botear::kMaxEnts) return;
    const auto& sh = eyesg::g_eyes.snap(shooter);
    if (!sh.active || !sh.alive || eyesg::g_remote_or_linked[shooter]) return;
    if ((sh.weapon_id & 0xFFu) == 0u) return;

    const bool is_alt = (sh.weap_flags & 0x8000u) != 0u;
    const auto opt = weapoptics::resolve_live(0u, sh.weapon_id, is_alt, &eyesg::g_seh_faults);
    if (opt.weap_name[0] == '\0') return;
    const bool loud_bullet = (opt.weap_type == 1);
    const bool loud_proj = (opt.weap_type == 3 && opt.weap_class != 6);
    if (!loud_bullet && !loud_proj) return;

    const botear::V3 orig{sh.origin.x, sh.origin.y, sh.origin.z};
    if (!opt.is_silenced) {
        g_last_unsilenced_fire_ms[static_cast<std::size_t>(shooter)] = now_ms;
        if (g_ear_dials.senses_on && g_ear_dials.hearing_on) {
            const auto snaps = build_ear_snaps();
            std::array<botear::HearCue, botear::kMaxEnts> lcues{};
            const int n = g_ear.note_loud_shot_cues(
                shooter, sh.team, orig, snaps, now_ms, g_teambased, g_ear_dials, lcues);
            for (int k = 0; k < n; ++k) {
                const auto& hc = lcues[static_cast<std::size_t>(k)];
                if (g_hearing_v2_on) {
                    deliver_ear_cue_v2(hc, now_ms);
                } else {
                    if (beliefg::g_hear_look_on) {
                        beliefg::g_hear.note(hc.listener_ent, bothear::kKindFootstep,
                                             bothear::V3{hc.origin.x, hc.origin.y, hc.origin.z},
                                             0.75f, now_ms, beliefg::g_hear_c, hc.rel);
                    }
                    g_ally_dmg_glance[hc.listener_ent] = botattn::DamageAlert{
                        true, shooter,
                        botattn::Vec3f{hc.origin.x, hc.origin.y, hc.origin.z + 44.0f},
                        now_ms + botattn::kDamageAllyGlanceMs};
                    if (g_foresight_on) {
                        botforesight::ThreatCueIn gc{};
                        gc.kind = botforesight::ThreatKind::kGunfire;
                        gc.pos = botforesight::V3{hc.origin.x, hc.origin.y, hc.origin.z};
                        gc.subject_ent = static_cast<std::int16_t>(shooter);
                        gc.zone_id = beliefg::zone_of_pos(gc.pos.x, gc.pos.y, gc.pos.z);
                        gc.directed_at_me = (hc.dist <= 350.0f);
                        gc.direct_los = false;
                        g_foresight.note_threat(
                            true, hc.listener_ent, gc, now_ms, foresight_skill_for_bot(hc.listener_ent), g_foresight_c);
                    }
                }
            }
        }
        g_ear.note_loud_shot(orig, now_ms, false);
    } else if (loud_bullet && g_ear_dials.active()) {
        const auto snaps = build_ear_snaps();
        std::array<botear::HearCue, botear::kMaxEnts> scues{};
        const int n = g_ear.note_suppressed_shot(
            shooter, sh.team, orig, snaps, now_ms, g_teambased, g_ear_dials, scues);
        for (int k = 0; k < n; ++k) deliver_ear_cue_v2(scues[static_cast<std::size_t>(k)], now_ms);
    }
}

void trace_body_on_player_reset(unsigned int client_num) {
    if (client_num >= botbody::kBotBodyMaxSlots) return;
    const int ent = static_cast<int>(client_num);
    stuckg::g_log.leave(ent, level_time());
    boxg::end_life(ent, -1, level_time());
    bodyg::accum_slot_telemetry(ent);
    if (bodyg::g_native_corridor_on) {
        fmglue::bpr_abort_native(ent, false);
        fmglue::set_off(ent);
    }
    ++bodyg::g_spawn_seq[ent];
    if (++bodyg::g_weap_seq[ent] == 0u) bodyg::g_weap_seq[ent] = 1u;
    bodyg::g_last_wid[ent] = 0u;
    bodyg::g_last_is_alt[ent] = false;
    bodyg::g_last_reloading[ent] = false;
    bodyg::g_profiles[ent] = botbody::BotProfile{};
    bodyg::g_arch_synced[ent] = false;
    bodyg::g_skill_v32[ent] = botskill::BotSkillProfile{};
    bodyg::g_has_v32_preset[ent] = false;
    bodyg::g_is_gremlin_overlay[ent] = false;
    bodyg::g_style_v2[ent] = botstyle::BotCombatStyle{};
    bodyg::g_style_v2_wid[ent] = 0u;
    bodyg::g_style_v2_alt[ent] = false;
    bodyg::g_style_v2_gen[ent] = 0u;
    bodyg::g_style_v2_built_gen[ent] = 0u;
    bodyg::g_planner.on_player_disconnect(ent);
    bodyg::g_corridor.on_player_disconnect(ent);
    bodyg::g_jump.on_player_spawn(ent);
    bodyg::g_offhand.on_player_spawn(ent);
    bodyg::g_jump_track[ent] = bodyg::ActiveImpromptuTrack{};
    bodyg::note_throw_cut(ent, -1, "disconnect");
    bodyg::g_lost.clear(ent);
    bodyg::g_push_clear.clear_bot(ent);
    bodyg::g_push_clear_pre_ads[ent] = false;
    bodyg::g_push_clear_has_focus[ent] = false;
    bodyg::g_push_clear_ready_max[ent] = 2u;
    bodyg::g_lane.clear(ent);
    bodyg::g_rooms.clear(ent);
    bodyg::g_arrive.clear(ent, bodyg::g_arrive_c);
    bodyg::g_ambush_crouch.clear(ent);
    bodyg::g_ambush_prone.clear(ent);
    bodyg::g_has_last_dmg_yaw[ent] = false;
    bodyg::g_last_dmg_yaw_deg[ent] = 0.0f;
    bodyg::g_last_dmg_yaw_ms[ent] = -100000;
    bodyg::g_foresight.clear(ent);
    bodyg::g_foresight_out[ent] = botforesight::StepOut{};
    bodyg::g_reload_cover[ent] = botrc::ReloadCoverState{};
    bodyg::g_gap.clear(ent, level_time(), bodyg::g_gap_c);
    bodyg::g_legs.clear(ent);
    bodyg::g_legs_track[ent] = bodyg::LegsTrack{};
    bodyg::g_go_around.clear(ent);
    bodyg::g_echelon.clear(ent);
    bodyg::g_no_fit_avoid[ent] = bodyg::NoFitAvoid{};
    bodyg::g_walk_stall_avoid.clear_bot(ent);
    bodyg::g_mate_detour.clear_bot(ent);
    bodyg::g_mate_block[ent] = bodyg::MateBlockSlot{};
    bodyg::g_sky_route_threats.clear_bot(ent);
    bodyg::g_bot_flashed_last[ent] = false;
    bodyg::g_ear_held_corner[ent] = false;
    bodyg::g_ear_has_focus[ent] = false;
    bodyg::g_last_unsilenced_fire_ms[ent] = -100000;
    bodyg::g_last_ear_cue_ms[ent] = -100000;
    bodyg::g_ear_inv_cue[ent] = bodyg::EarInvestigateCue{};
    bodyg::g_briefcase_cue[ent] = bodyg::BriefcaseCue{};
    bodyg::g_briefcase_frag_cd_ms[ent] = 0;
    bodyg::g_tact_midwalk[ent] = bodyg::TactMidWalkSlot{};
    bodyg::g_bot_tact_dials[ent] = bottact::SkillTactDials{};
    bodyg::g_seen_as_bot[ent] = false;
    bodyg::g_ear.on_disconnect(ent);
    bodyg::g_quiet.on_disconnect(ent);
    bodyg::g_last_corridor_order[ent] = botcorridor::OrderWhy::kNone;
    if (bodyg::g_peek_throw_guard_on) botpxt::clear_held(bodyg::g_held_throw[ent], bodyg::g_pxt);
    bodyg::g_offhand_track[ent] = bodyg::ActiveOffhandTrack{};
    bodyg::g_pending_hazards[ent] = botoffhand::PendingOffhandHazard{};
    bodyg::g_jump_fail_backoff_ms[ent] = 0;
    bodyg::g_last_goal_seq[ent] = 0u;
    bodyg::g_last_mover_goal_seq[ent] = 0u;
    bodyg::g_brain_goal_seq[ent] = 0u;
    bodyg::g_tbag[ent] = botbrain::TbagState{};
    bodyg::g_go_around.clear(ent);
    bodyg::g_last_corridor_order[ent] = botcorridor::OrderWhy::kNone;
    bodyg::g_last_body_goal_ms[ent] = -10000;
    bodyg::g_eyes_cache[ent] = bodyg::CachedEyes{};
    bodyg::g_last_state[ent] = botbody::BodyStateOut{};
    bodyg::g_weap_cache[ent] = bodyg::WeapMetaCache{};
    bodyg::g_vantage_hold[ent].reset();
    bodyg::g_vantage_out[ent] = bottact::VantageHoldOut{};
    bodyg::g_attn_focus[ent] = botattn::FocusOut{};
    bodyg::g_dmg_alert[ent] = botattn::DamageAlert{};
    bodyg::g_ally_dmg_glance[ent] = botattn::DamageAlert{};
    bodyg::g_oor_state[ent] = bodyg::OorLatchState{};
    bodyg::g_rear_glance_ms[ent] = 0;
    bodyg::g_vantage_took_dmg[ent] = false;
    bodyg::g_vantage_scored_kill[ent] = false;
    bodyg::g_vantage_rotate_pending[ent] = false;
    bodyg::g_bot_gun_window_range[ent] = 0.0f;
    if (botbody::BotBodySlot* sl = bodyg::slot_ptr(ent)) {
        __try {
            sl->enabled = 0u;
            sl->offhand_cmd.active = 0u;
            sl->hold_crouch_until_ms = 0u;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&bodyg::g_seh_faults);
        }
    }
}

void trace_body_on_map_init(const std::string& map) {
    (void)map;
    bodyg::reset_all("map-init", true);
}

void trace_body_on_game_shutdown(int free_scripts) {
    bodyg::reset_all(free_scripts ? "game-shutdown-free" : "game-shutdown", true);
}

void trace_body_on_shutdown() {
    bodyg::reset_all("plugin-shutdown", true);
    bodyg::g_api = nullptr;
    bodyg::g_mod = nullptr;
}

// ------------------------------------------------ Flat GSC Router (4 ops)
bool trace_body_dispatch(botnav::opcodes::BotOp op) {
    using namespace bodyg;
    using botnav::opcodes::BotOp;

    if (op == BotOp::kEarBlastV1) {
        // (op, pos_vec3) -> 1|0 (Noise v2 Sec 3.1 explosion masking feed into NoiseMaskRing)
        Vec3 pos{};
        if (!arg_vec("ear_blast_v1", 1, &pos) ||
            !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) {
            Scr_AddInt(0);
            return true;
        }
        g_ear.note_blast(botear::V3{pos.x, pos.y, pos.z}, level_time());
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEarStepsRangeV1) {
        // (op, bot_ent, pct) -> 1|0 (Noise v2 Sec 3.1 per-bot difficulty steps_range scalar)
        const int bot_ent = eyesg::opt_int(1, -1);
        const int pct = eyesg::opt_int(2, 100);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
            Scr_AddInt(0);
            return true;
        }
        g_seen_as_bot[static_cast<std::size_t>(bot_ent)] = true;
        g_ear.set_steps_range(bot_ent, pct);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBodyBriefcaseCueV1) {
        // (op, bot_ent, pos_vec3, kind_1_plant_2_defuse) -> 1|0
        const int bot_ent = eyesg::opt_int(1, -1);
        Vec3 pos{};
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots) ||
            !arg_vec("body_briefcase_cue_v1", 2, &pos) ||
            !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) {
            Scr_AddInt(0);
            return true;
        }
        const int kind = eyesg::opt_int(3, 2);
        auto& bc = g_briefcase_cue[bot_ent];
        bc.active = true;
        bc.pos = botbody::Vec3f{pos.x, pos.y, pos.z};
        bc.heard_ms = level_time();
        bc.kind = (kind == 1) ? 1 : 2;
        ++g_briefcase_cues;
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBodySkillProfileV1) {
        // (op=307, bot_ent, preset_id_or_name
        //  [, reflexes, aim, habits, game_sense, steadiness [, flags_mask [, is_gremlin_overlay]]]) -> 1|0
        const int bot_ent = eyesg::opt_int(1, -1);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
            Scr_AddInt(0);
            return true;
        }
        refresh_frame_config(level_time());
        botskill::PresetId pid = botskill::PresetId::kRegular;
        if (arg_given(2)) {
            const unsigned at = arg_type(2);
            if (at == kTypeInt) {
                const int pv = Scr_GetInt(2);
                if (pv >= 0 && pv < static_cast<int>(botskill::kPresetCount)) {
                    pid = static_cast<botskill::PresetId>(pv);
                }
            } else if (at == kTypeString) {
                const char* ps = Scr_GetString(2);
                if (const botskill::LadderRow* lr = botskill::find_preset(ps)) {
                    pid = lr->preset;
                }
            }
        }
        botskill::BotSkillProfile sk = botskill::profile_for_preset(pid);
        if (arg_given(3)) sk.reflexes   = fastmove::clampf(eyesg::opt_flt(3, sk.reflexes),   0.0f, 100.0f);
        if (arg_given(4)) sk.aim        = fastmove::clampf(eyesg::opt_flt(4, sk.aim),        0.0f, 100.0f);
        if (arg_given(5)) sk.habits     = fastmove::clampf(eyesg::opt_flt(5, sk.habits),     0.0f, 100.0f);
        if (arg_given(6)) sk.game_sense = fastmove::clampf(eyesg::opt_flt(6, sk.game_sense), 0.0f, 100.0f);
        if (arg_given(7)) sk.steadiness = fastmove::clampf(eyesg::opt_flt(7, sk.steadiness), 0.0f, 100.0f);
        if (arg_given(8)) {
            const auto fmask = static_cast<std::uint32_t>(eyesg::opt_int(8, 0));
            sk.calm_feet       = (fmask & 1u) != 0u;
            sk.never_tilts     = (fmask & 2u) != 0u;
            sk.whiskey_sway    = (fmask & 4u) != 0u;
            sk.unc_roster      = (fmask & 8u) != 0u;
            sk.unfair_override = (fmask & 16u) != 0u;
        }
        if (arg_given(9)) {
            g_is_gremlin_overlay[bot_ent] = (eyesg::opt_int(9, 0) != 0);
        }
        g_skill_v32[bot_ent] = sk;
        g_has_v32_preset[bot_ent] = true;
        on_bot_skill_profile_hook(bot_ent, sk);
        apply_skill_sheet(g_profiles[bot_ent], &g_bot_tact_dials[bot_ent], bot_ent);
        g_planner.set_profile(bot_ent, g_profiles[bot_ent]);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBodyProfileV2) {
        // (op, bot_ent, skill_band, aim_time, ads_aimspeed_multi, shoot_after_ms,
        //  fov_cos, reaction_ms, burst_flags [, arch_id_or_str [, semi_mult]])
        ++g_profile_calls;
        const int bot_ent = eyesg::opt_int(1, -1);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
            Scr_AddInt(0);
            return true;
        }
        refresh_frame_config(level_time());
        botbody::BotProfile prof{};
        const int sb = eyesg::opt_int(2, 3);
        prof.skill_band = static_cast<std::uint32_t>(sb < 0 ? 0 : (sb > 7 ? 7 : sb));
        prof.aim_time_s = fastmove::clampf(eyesg::opt_flt(3, 0.25f), 0.05f, 1.5f);
        prof.ads_aimspeed_multi = fastmove::clampf(eyesg::opt_flt(4, 0.2f), 0.0f, 1.5f);
        const int sa_ms = eyesg::opt_int(5, 650);
        prof.shoot_after_ms = (sa_ms < 100) ? 100 : ((sa_ms > 2500) ? 2500 : sa_ms);
        prof.fov_cos = fastmove::clampf(eyesg::opt_flt(6, 0.5f), -1.0f, 1.0f);
        prof.reaction_ms = eyesg::opt_int(7, 220);
        prof.burst_flags = static_cast<std::uint32_t>(eyesg::opt_int(8, 0));

        // Skill-scaled semi-auto human floor (400 ms @ skill 0 -> 150 ms @ skill 7),
        // scaled by optional arg 10 semi_mult (marksman 0.70, quickscoper 0.40, clamped >= 100 ms).
        prof.semi_floor_ms = 400 - static_cast<int>(prof.skill_band) * 35;
        if (prof.semi_floor_ms < 150) prof.semi_floor_ms = 150;
        const botskill::LevelRow* row = skill_row(prof.skill_band);
        if (row != nullptr) prof.semi_floor_ms = row->semi_floor_ms;
        if (arg_given(10)) {
            const float sm = fastmove::clampf(eyesg::opt_flt(10, 1.0f), 0.35f, 2.0f);
            const int scaled = static_cast<int>(static_cast<float>(prof.semi_floor_ms) * sm + 0.5f);
            prof.semi_floor_ms = (scaled < 100) ? 100 : ((scaled > 1200) ? 1200 : scaled);
        }
        prof.bolt_min_ms = g_dvar_bolt_min_ms;
        prof.aim_lead_ms = g_dvar_aim_lead_ms;
        prof.aim_error_deg = g_dvar_aim_error_deg * (1.25f - 0.12f * static_cast<float>(prof.skill_band));
        if (row != nullptr) prof.aim_error_deg = g_dvar_aim_error_deg * row->aim_error_mult;
        if (prof.aim_error_deg < 0.0f) prof.aim_error_deg = 0.0f;
        prof.aim_error_blend_ms = g_dvar_aim_error_blend_ms;
        prof.spring_speed = g_dvar_spring_speed;
        prof.spring_zeta = g_dvar_spring_zeta;
        prof.spring_wmax = g_dvar_spring_wmax;
        prof.burst_cone_deg = g_dvar_burst_cone;
        prof.pump_cone_deg = g_dvar_pump_cone;

        // Optional arg 9: unified 20-archetype ID (0..19) or string ("rusher".."femboy", "actual_bot").
        bool parsed_arch = false;
        std::uint8_t aid = 0u;
        if (arg_given(9)) {
            const unsigned at = arg_type(9);
            if (at == kTypeInt) {
                const int av = Scr_GetInt(9);
                if (av >= 0 && av < static_cast<int>(botbrain::ARCH_COUNT)) {
                    aid = static_cast<std::uint8_t>(av);
                    parsed_arch = true;
                }
            } else if (at == kTypeString) {
                const char* as = Scr_GetString(9);
                if (as && as[0]) {
                    if (std::strcmp(as, "actual_bot") == 0) {
                        aid = static_cast<std::uint8_t>(botbrain::ARCH_ACTUAL_BOT);
                        parsed_arch = true;
                    } else {
                        for (std::uint8_t i = 0; i < botbrain::ARCH_COUNT; ++i) {
                            const auto id = static_cast<botbrain::ArchetypeId>(i);
                            if (std::strcmp(as, botbrain::BrainEngine::archetype_id_str(id)) == 0) {
                                aid = i;
                                parsed_arch = true;
                                break;
                            }
                        }
                    }
                }
            }
        }
        if (parsed_arch) {
            prof.archetype_id = aid;
            prof.mouse_sens = botbody::planner_detail::archetype_default_mouse_sens(aid);
            g_arch_synced[bot_ent] = true;
        } else if (g_arch_synced[bot_ent]) {
            prof.archetype_id = g_profiles[bot_ent].archetype_id;
            prof.mouse_sens = g_profiles[bot_ent].mouse_sens;
        }
        apply_skill_sheet(prof, &g_bot_tact_dials[bot_ent], bot_ent);
        if (prof.use_sheet && arg_given(10)) {
            const float sm = fastmove::clampf(eyesg::opt_flt(10, 1.0f), 0.35f, 2.0f);
            const int scaled = static_cast<int>(static_cast<float>(prof.semi_floor_ms) * sm + 0.5f);
            prof.semi_floor_ms = (scaled < 100) ? 100 : ((scaled > 1200) ? 1200 : scaled);
        }
        g_profiles[bot_ent] = prof;
        g_planner.set_profile(bot_ent, prof);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBodyGoalV2) {
        // (op, bot_ent, goal_active, goal_pos_vec3, goal_radius, urgency_01,
        //  stance_pref, pace_pref, look_mode, look_pt_vec3, fire_policy, special_flags [, goal_seq])
        ++g_goal_calls;
        const int bot_ent = eyesg::opt_int(1, -1);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) {
            Scr_AddInt(0);
            return true;
        }
        const int now_ms = level_time();
        g_last_body_goal_ms[bot_ent] = now_ms;
        refresh_frame_config(now_ms);
        bool live_api = false;
        botbody::BotBodySlot* sl = slot_ptr(bot_ent, &live_api);
        if (!sl) {
            Scr_AddInt(0);
            return true;
        }
        if (!g_native_body_on) {
            __try { sl->enabled = 0u; } __except (EXCEPTION_EXECUTE_HANDLER) { InterlockedIncrement(&g_seh_faults); }
            g_last_state[bot_ent] = botbody::BodyStateOut{};
            g_last_mover_goal_seq[bot_ent] = 0u;
            g_last_corridor_order[bot_ent] = botcorridor::OrderWhy::kNone;
            g_arrive.clear(bot_ent, g_arrive_c);  // no step runs, so it holds nothing
            g_ambush_crouch.clear(bot_ent);
            g_ambush_prone.clear(bot_ent);
            g_foresight.clear(bot_ent);
            g_foresight_out[bot_ent] = botforesight::StepOut{};
            Scr_AddInt(0);
            return true;
        }

        const long long t0 = micros();
        boxg::bot_step(bot_ent, now_ms, t0);
        EngineSnap snap{};
        const bool snap_ok = seh_read_engine_snap(bot_ent, &snap);

        botbody::PlannerIn in{};
        in.now_ms = now_ms;
        in.teambased = g_teambased;
        // Only its functions change the goal (botnav_body_goal.hpp). These names only read it.
        botbox::BodyGoal<Vec3> goal(in.goal_active);
        const Vec3& goal_pos = goal.pos();
        const bool& has_goal_pos = goal.has_pos();
        const float& goal_radius = goal.radius();
        const std::uint32_t& goal_seq = goal.number();
        Vec3 script_pos{};
        const bool script_has_pos =
            arg_given(3) && arg_type(3) == kTypeVector && arg_vec("body_goal_v2", 3, &script_pos);
        const int script_goal_mode = eyesg::opt_int(2, 0);
        goal.script(script_goal_mode > 0 ? 1u : 0u, script_has_pos, script_pos,
                    fastmove::clampf(eyesg::opt_flt(4, 32.0f), 4.0f, 512.0f),
                    static_cast<std::uint32_t>(eyesg::opt_int(12, 0)));
        const float urgency_01 = fastmove::clampf(eyesg::opt_flt(5, 0.5f), 0.0f, 1.0f);
        int stance_pref = eyesg::opt_int(6, 0);
        int pace_pref = eyesg::opt_int(7, 1);
        in.look_mode = static_cast<std::uint32_t>(eyesg::opt_int(8, 0));
        const bool script_look = in.look_mode != botbody::kLookModeAuto;  // before the brain can set one
        Vec3 look_v{};
        if (arg_given(9) && arg_type(9) == kTypeVector && arg_vec("body_goal_v2", 9, &look_v)) {
            in.look_pt = botbody::Vec3f{look_v.x, look_v.y, look_v.z};
            in.has_look_pt = true;
        }
        in.fire_policy = static_cast<std::uint32_t>(
            eyesg::opt_int(10, static_cast<int>(botbody::kFirePolicyAllowFire | botbody::kFirePolicyAllowAds |
                                                botbody::kFirePolicyAllowMelee | botbody::kFirePolicyAllowHoldBreath)));
        in.special_flags = static_cast<std::uint32_t>(eyesg::opt_int(11, 0));

        const WeapMetaCache* wm_ptr = nullptr;
        std::int8_t live_varzoom_stage = -1;
        if (snap_ok) {
            in.alive = snap.alive;
            in.origin = snap.origin;
            // Prefer exact eye_origin_bob when fresh
            const auto& es = eyesg::g_eyes.snap(bot_ent);
            if (es.active && es.alive) {
                in.eye = botbody::Vec3f{es.eye.x, es.eye.y, es.eye.z};
            } else {
                in.eye = snap.eye;
            }
            in.velocity = snap.velocity;
            in.viewangles = snap.viewangles;
            in.pm_flags = snap.pm_flags;
            in.ads_frac = snap.ads_frac;
            in.clip_ammo = snap.clip_ammo;
            in.health = snap.health;
            if (snap.remote_or_linked) {
                in.special_flags |= botbody::kSpecialFlagUsingRemote;
            }
            if (snap.in_last_stand) {
                in.special_flags |= botbody::kSpecialFlagLastStand;
            }

            const bool is_alt = (snap.weapon_flags & 0x8000u) != 0u;
            const WeapMetaCache& wm = resolve_weap_meta(bot_ent, snap.weapon_id, is_alt);
            wm_ptr = &wm;
            // DB3 0x42d130 / 0x42a5c0 canonical akimbo bit (never use WeaponDef+0x78e which is C4 bDetonate!)
            const bool akimbo = (snap.weapon_flags & 0x100u) != 0u;
            // DB3 ps+0x240/+0x24c weaponTime/weaponState (weapon_ready pulse gate!)
            const bool reloading_r = (snap.weapon_state_r >= 7 && snap.weapon_state_r <= 12) ||
                                     ((snap.weapon_flags & 0x1u) != 0u);
            const bool ready_r = (snap.weapon_time_r <= 0 && snap.weapon_state_r == 0);
            const bool ready_l = (snap.weapon_time_l <= 0 && snap.weapon_state_l == 0);
            in.is_reloading = reloading_r;
            in.weapon_ready = akimbo ? (ready_r || ready_l) : ready_r;

            // Track 1A.7: reuse frame_sync_v1's cached weapoptics when weapon_id & is_alt match (0 duplicate SEH reads!).
            const bool opt_cached = eyesg::g_frame_optics_valid[bot_ent] &&
                                    eyesg::g_frame_optics_wid[bot_ent] == snap.weapon_id &&
                                    eyesg::g_frame_optics_alt[bot_ent] == is_alt;
            const weapoptics::LiveOpticOut opt = opt_cached
                                                     ? eyesg::g_frame_optics[bot_ent]
                                                     : weapoptics::resolve_live(snap.cl_ptr, snap.weapon_id, is_alt, &g_seh_faults, true);
            live_varzoom_stage = opt.varzoom_stage;
            update_bot_gun_window_range(bot_ent, opt, akimbo);
            if (g_skill_sheet_on) {
                if (!g_profiles[bot_ent].has_style_v2 ||
                    g_style_v2_wid[bot_ent] != snap.weapon_id ||
                    g_style_v2_alt[bot_ent] != is_alt ||
                    g_style_v2_built_gen[bot_ent] != g_style_v2_gen[bot_ent]) {
                    if (!g_profiles[bot_ent].use_sheet) {
                        apply_skill_sheet(g_profiles[bot_ent], &g_bot_tact_dials[bot_ent], bot_ent);
                    }
                    rebuild_style_v2(bot_ent, &wm, akimbo, &opt,
                                     es.active ? es.perks0 : 0u, es.active ? es.perks1 : 0u);
                    g_style_v2_wid[bot_ent] = snap.weapon_id;
                    g_style_v2_alt[bot_ent] = is_alt;
                    g_style_v2_built_gen[bot_ent] = g_style_v2_gen[bot_ent];
                    g_planner.set_profile(bot_ent, g_profiles[bot_ent]);
                }
            }
            if (es.active && es.alive && es.weapon_id == snap.weapon_id &&
                ((es.weap_flags & 0x8000u) != 0u) == is_alt) {
                in.has_scope_overlay = (es.ads_overlay_reticle != 0u);
                in.ads_zoom_fov_deg = es.ads_zoom_fov_deg;
            } else {
                in.has_scope_overlay = (opt.ads_overlay_reticle != 0u);
                in.ads_zoom_fov_deg = opt.ads_zoom_fov_deg;
            }
            if (g_weap_seq[bot_ent] == 0u) g_weap_seq[bot_ent] = 1u;
            if (snap.weapon_id != g_last_wid[bot_ent] ||
                is_alt != g_last_is_alt[bot_ent] ||
                (g_last_reloading[bot_ent] && !reloading_r)) {
                if (++g_weap_seq[bot_ent] == 0u) g_weap_seq[bot_ent] = 1u;
            }
            g_last_wid[bot_ent] = snap.weapon_id;
            g_last_is_alt[bot_ent] = is_alt;
            g_last_reloading[bot_ent] = reloading_r;

            const int ft_ms = akimbo ? opt.fire_time_akimbo_ms : opt.fire_time_ms;
            in.recoil_v4_enabled = true;
            in.weapon_seq = g_weap_seq[bot_ent];
            in.vk_hip_pitch_min = opt.hip_pitch_min;
            in.vk_hip_pitch_max = opt.hip_pitch_max;
            in.vk_hip_yaw_min = opt.hip_yaw_min;
            in.vk_hip_yaw_max = opt.hip_yaw_max;
            in.vk_ads_pitch_min = opt.ads_pitch_min;
            in.vk_ads_pitch_max = opt.ads_pitch_max;
            in.vk_ads_yaw_min = opt.ads_yaw_min;
            in.vk_ads_yaw_max = opt.ads_yaw_max;
            in.vk_hip_center_speed = opt.hip_center_speed;
            in.vk_ads_center_speed = opt.ads_center_speed;
            in.recoil_scale = snap.recoil_scale;
            in.clarity_mult = opt.clarity_mult;
            in.fire_time_s = static_cast<float>(ft_ms > 0 ? ft_ms : 85) * 0.001f;
            in.gun_kick_pitch = snap.gun_kick_pitch;
            in.gun_kick_yaw = snap.gun_kick_yaw;
            in.flinch_pitch = snap.flinch_pitch;
            in.flinch_roll = snap.flinch_roll;
            in.flinch_time_ms = snap.flinch_time_ms;
            in.flinch_view_kick_scale = snap.flinch_view_kick_scale;
            in.human_gunplay_v2 = g_human_gunplay_v2_on;
            if (opt.recoil_newly_logged) {
                out_fmt("recoil weap wid %08x alt %d weap %s vk %.2f/%.2f cs %.0f/%.0f ft %d cl %.2f",
                        snap.weapon_id, is_alt ? 1 : 0, opt.weap_name[0] ? opt.weap_name : "-",
                        opt.ads_pitch_min, opt.ads_pitch_max,
                        opt.hip_center_speed, opt.ads_center_speed,
                        ft_ms, opt.clarity_mult);
            }
            in.post_kill_recoil_pull_deg = 0.0f;  // BodyPlanner latches live 3ms comp_pitch automatically
            in.drives = botbody::DriveSnapshot{}; // Upgraded below by Step 4 Brain drives when active

            int al_allies = 0, al_enemies = 0;
            bool c4_ally_blast = false;
            const bool check_c4_ff = wm.is_c4death && g_teambased &&
                                     ((in.special_flags & botbody::kSpecialFlagFriendlyFireOn) != 0u);
            for (int si = 0; si < botnav::eyes::kMaxEnts; ++si) {
                const auto& psn = eyesg::g_eyes.snap(si);
                if (!psn.active || !psn.alive) continue;
                if (g_teambased) {
                    if (psn.team == snap.team) {
                        ++al_allies;
                        if (check_c4_ff && si != bot_ent) {
                            const float adx = psn.origin.x - in.origin.x;
                            const float ady = psn.origin.y - in.origin.y;
                            const float adz = psn.origin.z - in.origin.z;
                            if (adx * adx + ady * ady + adz * adz <= 400.0f * 400.0f) {
                                c4_ally_blast = true;
                            }
                        }
                    } else if (psn.team == 1 || psn.team == 2) ++al_enemies;
                } else {
                    if (si == bot_ent) ++al_allies;
                    else ++al_enemies;
                }
            }
            in.alive_allies = al_allies;
            in.alive_enemies = al_enemies;
            in.c4death_ally_in_blast = c4_ally_blast;
            in.finite_lives = g_finite_lives;
            in.took_damage_ms = eyesg::g_last_dmg_ms[bot_ent];
            in.damage_from_rear = eyesg::g_last_dmg_rear[bot_ent];
            in.is_full_auto = wm.is_full_auto;
            in.is_burst = wm.is_burst;
            in.is_bolt_action = wm.is_bolt_action;
            in.is_akimbo = akimbo;
            in.is_sniper = wm.is_sniper;
            in.is_shotgun = wm.is_shotgun;
            in.is_launcher = wm.is_launcher;
            in.is_riotshield = wm.is_riotshield;
            in.is_c4death = wm.is_c4death;
            {
                // Feed GunReachCache gun_window_range_u into eff_fire_range (clamping non-slug shotguns to cal_reach).
                const float gwr = g_bot_gun_window_range[bot_ent];
                const float sg_eff = g_planner.config().max_shotgun_dist * wm.cal_reach;
                float eff_r = (gwr > 100.0f) ? gwr : (wm.is_shotgun ? sg_eff : (akimbo ? 800.0f : 3500.0f));
                if (wm.is_shotgun && eff_r > sg_eff &&
                    (!g_profiles[bot_ent].has_style_v2 || g_style_v2[bot_ent].weapon_role != botstyle::WEAP_ROLE_SHOTGUN_SLUG)) {
                    eff_r = sg_eff;
                }
                g_last_eff_fire_range_sq[bot_ent] = eff_r * eff_r;
            }
            in.cal_hip = wm.cal_hip;
            in.cal_reach = wm.cal_reach;
            in.cal_range = wm.cal_range;

            // DB3 0x42a500 fire button mask (PM_Weapon_CheckDetonate 0x42b5f0 hardcodes kCombatBtnAttack for c4death)
            if (wm.is_c4death) {
                in.fire_btn_mask = botbody::kCombatBtnAttack;
            } else if (akimbo) {
                in.fire_btn_mask = botbody::kCombatBtnAttack | botbody::kCombatBtnDualLeft;
            } else if (snap.dual_flag == 1) {
                in.fire_btn_mask = botbody::kCombatBtnDualLeft;
            } else {
                in.fire_btn_mask = botbody::kCombatBtnAttack;
            }
        }
        const bool last_stand_now = (in.special_flags & botbody::kSpecialFlagLastStand) != 0u;

        // Infected Mode:
        // Derive dry_melee_charger near the top of body_goal_v2 using separate clip_known / stock_known
        // so First Infected on its last magazine (clip_known && clip_ammo>0, !stock_known) stays gun-up
        // while empty USP .45 (0/0 or -1/-1) is strictly treated as a relentless dry melee charger.
        botbody::DryMeleeIn dry_in{};
        dry_in.snap_ok = snap_ok;
        dry_in.is_reloading = in.is_reloading;
        dry_in.clip_known = snap_ok && snap.clip_known;
        dry_in.stock_known = snap_ok && snap.stock_known;
        dry_in.clip_ammo = in.clip_ammo;
        dry_in.stock_ammo = snap_ok ? snap.stock_ammo : 1;
        dry_in.is_infect_gametype = g_is_infect_gametype;
        dry_in.team = snap_ok ? snap.team : 0;
        const bool dry_melee_charger = !in.is_c4death && botbody::eval_dry_melee_charger(dry_in);

        // Check FastMoveApiV2 active FM_TAIL so Tier 1 hard lock never breaks a live BPR1 tail!
        if (fastmove::FastMoveApiV2* fapi = fmglue::resolve()) {
            __try {
                const auto& fsl = fapi->slots[bot_ent];
                in.fm_tail_active =
                    (fsl.mode == fastmove::FM_TAIL) ||
                    (fsl.mode == fastmove::FM_APPROACH_B && fsl.handed_off_tail != 0u);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                InterlockedIncrement(&g_seh_faults);
            }
        }

        // Feed Native Eyes admitted target & authoritative frozen-3D kill_tail
        const auto kt_q = eyesg::g_eyes.query_kill_tail(bot_ent, in.clip_ammo <= 0, now_ms);
        if (kt_q.active && kt_q.remaining_ms > 0) {
            in.kill_tail_active = true;
            in.kill_tail_pt = botbody::Vec3f{kt_q.point.x, kt_q.point.y, kt_q.point.z};
            in.kill_tail_until_ms = now_ms + kt_q.remaining_ms;
        }
        const auto& ec = g_eyes_cache[bot_ent];
        botbody::Vec3f target_floor_pt{};
        bool has_target_floor_pt = false;
        if (ec.has_tick && (now_ms - ec.tick_ms) <= 250) {
            if (ec.res.best_ent >= 0) {
                for (int k = 0; k < ec.res.count; ++k) {
                    const auto& ct = ec.res.contacts[k];
                    if (ct.entnum == ec.res.best_ent &&
                        ct.entnum >= 0 && ct.entnum < botnav::eyes::kMaxEnts &&
                        eyesg::g_eyes.snap(ct.entnum).alive) {
                        in.has_target = true;
                        in.target_ent = ct.entnum;
                        in.target_spawn_seq = (ct.entnum >= 0 && ct.entnum < static_cast<int>(botbody::kBotBodyMaxSlots))
                                                  ? g_spawn_seq[ct.entnum]
                                                  : 0;
                        in.target_visible = (ct.vis_flags & botnav::eyes::kVisVisible) != 0u;
                        in.target_degraded = (ct.vis_flags & botnav::eyes::kVisDegraded) != 0u;
                        in.target_orient_only = ((ct.vis_flags & botnav::eyes::kVisOrientOnly) != 0u &&
                                                 (ct.vis_flags & botnav::eyes::kVisFireReady) == 0u);
                        in.target_fire_ready = (ct.vis_flags & botnav::eyes::kVisFireReady) != 0u;
                        // For a lost enemy, this is the last point at which the bot aimed at him. The eyes set it
                        // together with last_seen_pos, and only while they see him. Before, it was last_seen_pos:
                        // his feet, so the aim dropped to the floor (step 1).
                        in.target_pt = botbody::Vec3f{ct.point.x, ct.point.y, ct.point.z};
                        target_floor_pt = botbody::Vec3f{ct.last_seen_pos.x, ct.last_seen_pos.y, ct.last_seen_pos.z};
                        has_target_floor_pt = true;
                        in.target_vel = botbody::Vec3f{ct.last_seen_vel.x, ct.last_seen_vel.y, ct.last_seen_vel.z};
                        in.target_dist_sq = ct.dist_sq;
                        in.target_trace_ms = ct.trace_time;
                        in.target_no_trace_ms = ct.no_trace_time;
                        in.target_bone_idx = ct.bone_idx;
                        in.target_head_only_peek = (ct.vis_flags & botnav::eyes::kVisHeadOnlyPeek) != 0u;
                        in.target_lower_body_clear = (ct.vis_flags & botnav::eyes::kVisLowerBodyClear) != 0u;
                        in.target_is_prone =
                            (ct.entnum >= 0 && ct.entnum < botnav::eyes::kMaxEnts)
                                ? ((eyesg::g_eyes.snap(ct.entnum).pm_flags & 0x1u) != 0u)
                                : false;
                        in.target_is_crouched =
                            (ct.entnum >= 0 && ct.entnum < botnav::eyes::kMaxEnts)
                                ? ((eyesg::g_eyes.snap(ct.entnum).pm_flags & 0x2u) != 0u)
                                : false;
                        if (g_human_gunplay_v2_on && in.target_visible && ct.entnum >= 0) {
                            (void)eyesg::g_eyes.query_ambush_turn(
                                bot_ent, ct.entnum, now_ms, in.ambush_initial_err_deg, in.ambush_initial_dir_yaw);
                        }
                        // Wave A: enable melee lunge strictly for live visible enemy players (never glass/air/self).
                        in.allow_melee_lunge = in.target_visible &&
                                               ct.entnum >= 0 &&
                                               ct.entnum < static_cast<int>(botbody::kBotBodyMaxSlots) &&
                                               ct.entnum != bot_ent;
                        break;
                    }
                }
            }
        }

        // Trap C: Top-of-tick pre-Brain/pre-Corridor/pre-Planner OOR evaluation.
        // Evaluated BEFORE Brain, FightLegs, Corridor, and BodyPlanner so ignored enemies never hijack aim or movement,
        // and free-roaming SMG/shotgun stalkers immediately push cover-to-cover into effective range.
        bool oor_hold_fire_stalk = false;
        std::int16_t oor_stalk_zone = -1;
        {
            OorLatchState& oos = g_oor_state[bot_ent];
            const bool unfair_bot = g_profiles[bot_ent].has_skill_v32 && g_profiles[bot_ent].skill_v32.unfair_override;
            const bool oor_elig =
                g_skill_sheet_on && snap_ok && snap.alive && !unfair_bot && !dry_melee_charger &&
                in.has_target && in.target_visible && !in.is_air && !in.kill_tail_active &&
                in.target_ent >= 0 && in.target_ent < static_cast<int>(botbody::kBotBodyMaxSlots);
            if (!oor_elig) {
                oos = OorLatchState{};
            } else {
                const float tgt_dist_u = std::sqrt(in.target_dist_sq > 0.0f ? in.target_dist_sq : 0.0f);
                const float gwr = g_bot_gun_window_range[bot_ent];
                const float sg_r_eff = g_planner.config().max_shotgun_dist * in.cal_reach;
                const bool is_shotgun_oor =
                    in.is_shotgun && g_profiles[bot_ent].has_style_v2 &&
                    botstyle::evaluate_role_swap_veto(g_style_v2[bot_ent].body, tgt_dist_u, in.clip_ammo, sg_r_eff) ==
                        botstyle::SWAP_VETO_BREAK_LOS_RETREAT;
                const bool pump_latch_live =
                    oos.active && oos.is_pump_outer && oos.target_ent == in.target_ent && now_ms <= oos.until_ms;
                const bool is_pump_outer =
                    in.is_shotgun && in.is_bolt_action && !is_shotgun_oor &&
                    ((tgt_dist_u > 0.58f * sg_r_eff) || (pump_latch_live && tgt_dist_u > 0.50f * sg_r_eff));
                const bool short_class =
                    !in.is_sniper && !in.is_launcher && !in.is_shotgun && !in.is_riotshield &&
                    gwr > 100.0f && gwr < 1500.0f;
                const bool latch_live =
                    oos.active && !oos.is_shotgun && !oos.is_pump_outer &&
                    oos.target_ent == in.target_ent && now_ms <= oos.until_ms;
                const bool is_short_oor =
                    short_class &&
                    ((tgt_dist_u > 1.35f * gwr) || (latch_live && tgt_dist_u > 1.08f * gwr));

                bool sec_longer = false;
                if (is_short_oor) {
                    (void)seh_has_viable_secondary(snap.cl_ptr, snap.weapon_id, gwr, &sec_longer);
                }

                bool tgt_reloading = false;
                bool tgt_firing = false;
                bool tgt_unaware = false;
                seh_read_target_combat_state(in.target_ent, in.eye, now_ms, &tgt_reloading, &tgt_firing);
                {
                    const auto& tes = eyesg::g_eyes.snap(in.target_ent);
                    if (tes.active && tes.alive) {
                        const float dx = in.origin.x - tes.origin.x;
                        const float dy = in.origin.y - tes.origin.y;
                        const float d2 = dx * dx + dy * dy;
                        if (d2 > 1.0f) {
                            const float inv = 1.0f / std::sqrt(d2);
                            const float yaw_r = tes.viewangles.y * 0.01745329252f;
                            const float dot = (dx * inv) * std::cos(yaw_r) + (dy * inv) * std::sin(yaw_r);
                            tgt_unaware = (dot < 0.35f);
                        }
                    }
                }
                const bool took_recent_hit = (now_ms >= in.took_damage_ms) && ((now_ms - in.took_damage_ms) <= 1500);
                const bool last_stand_now = (in.special_flags & botbody::kSpecialFlagLastStand) != 0u;
                const bool obj_pinned_now =
                    ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) ||
                    trace_brain_is_objective_pinned(bot_ent);
                const bool engaged_or_pinned =
                    took_recent_hit || tgt_firing || !tgt_unaware || obj_pinned_now || last_stand_now;

                if (engaged_or_pinned || (!is_shotgun_oor && !is_pump_outer && (!is_short_oor || sec_longer))) {
                    oos = OorLatchState{};
                } else {
                    oos.active = true;
                    oos.target_ent = in.target_ent;
                    oos.until_ms = now_ms + 2200;
                    oos.is_shotgun = is_shotgun_oor;
                    oos.is_pump_outer = is_pump_outer;

                    // Check if any OTHER closer/engaged enemy contact is visible before Option A ignore.
                    bool other_close_contact = false;
                    const float close_lim = is_shotgun_oor ? sg_r_eff : (is_pump_outer ? (0.58f * sg_r_eff) : (1.08f * gwr));
                    const float close_lim_sq = close_lim * close_lim;
                    if (ec.has_tick && (now_ms - ec.tick_ms) <= 250) {
                        for (int k = 0; k < ec.res.count; ++k) {
                            const auto& ct = ec.res.contacts[k];
                            if (ct.entnum == in.target_ent) continue;
                            if ((ct.vis_flags & botnav::eyes::kVisVisible) != 0u && ct.dist_sq <= close_lim_sq) {
                                other_close_contact = true;
                                break;
                            }
                        }
                    }

                    const auto arch_id = static_cast<botbrain::ArchetypeId>(g_profiles[bot_ent].archetype_id);
                    const bool ignore_arch =
                        (arch_id == botbrain::ARCH_LURKER || arch_id == botbrain::ARCH_RAT ||
                         arch_id == botbrain::ARCH_COWARD || arch_id == botbrain::ARCH_CAMPER);
                    const bool in_flank_or_carrier = trace_brain_in_flank_or_carrier(bot_ent);
                    const bool option_a_ignore =
                        !is_shotgun_oor && !other_close_contact && (in_flank_or_carrier || ignore_arch);

                    if (option_a_ignore) {
                        // Option A: Ignore & break sightline -- clear target before Brain/FightLegs/Corridor/Planner!
                        in.has_target = false;
                        in.target_ent = -1;
                        in.target_visible = false;
                        in.target_orient_only = false;
                        in.target_fire_ready = false;
                        in.allow_melee_lunge = false;
                    } else {
                        // Option B: Hold fire & ADS while Brain stalks cover-to-cover into effective range.
                        oor_hold_fire_stalk = true;
                        if (has_target_floor_pt && beliefg::ready_for_ops()) {
                            const std::uint8_t sz =
                                beliefg::zone_of_pos(target_floor_pt.x, target_floor_pt.y, target_floor_pt.z);
                            if (sz < beliefg::g_belief.zone_count()) {
                                oor_stalk_zone = static_cast<std::int16_t>(sz);
                            }
                        }
                    }
                }
            }
        }

        int stuck_intent = 0;       // the brain's reason, and...
        bool stuck_hazard = false;  // ...held for a hazard: for the stuck log, and fight legs use both
        int brain_nem_ent = -1;
        std::uint8_t brain_nem_tier = 0u;
        botbrain::ArchetypeId brain_arch = botbrain::ARCH_RUSHER;
        bool brain_has_look = false;
        bool brain_is_tactical_hold = false;
        botbody::Vec3f brain_look_pt{};
        bool brain_corr_arrived = (g_last_state[bot_ent].goal_status == botbody::kGoalStatusArrived);
        const float transit_spd2d = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
        // Native Tactical Brain -> Corridor -> Body direct C++ bridge.
        // When bots_native_brain == 1, Brain overrides tactical goal/stance/pace/soft-look using disjoint high-bit
        // goal_seq (>= 0x40000001u) while preserving all GSC safety/hands bits in fire_policy & special_flags.
        if (g_native_corridor_on && trace_brain_is_active()) {
            int vis_enemies = 0;
            if (ec.has_tick && (now_ms - ec.tick_ms) <= 250) {
                for (int k = 0; k < ec.res.count; ++k) {
                    const std::uint32_t vf = ec.res.contacts[k].vis_flags;
                    if ((vf & botnav::eyes::kVisVisible) != 0u &&
                        !((vf & botnav::eyes::kVisOrientOnly) != 0u && (vf & botnav::eyes::kVisFireReady) == 0u)) {
                        ++vis_enemies;
                    }
                }
            }
            const auto& es = eyesg::g_eyes.snap(bot_ent);
            const bool has_blindeye = es.active && es.has_blindeye;
            const bool has_assassin = es.active && es.has_coldblooded;
            const bool remote_or_dead = !in.alive || last_stand_now ||
                                        ((in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u);
            const bool in_hands_busy = ((in.fire_policy & botbody::kFirePolicyHoldFireHands) != 0u) ||
                                       ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u);
            // mover_memory (permanent core ON in): the mover's last answer only counts for the goal number
            // that the brain gave it, also its low-cover spot's own number.
            const bool for_brain = !g_native_corridor_on ||
                                   (g_brain_goal_seq[bot_ent] != 0u &&
                                    g_last_mover_goal_seq[bot_ent] == g_brain_goal_seq[bot_ent]);
            const bool corr_arrived = for_brain && (g_last_state[bot_ent].goal_status == botbody::kGoalStatusArrived);
            brain_corr_arrived = corr_arrived;
            const bool corr_bad = for_brain && (g_last_state[bot_ent].goal_status == botbody::kGoalStatusBadPath);
            const float ammo_frac = botbody::eval_brain_ammo_frac(
                snap_ok, dry_melee_charger, snap_ok && snap.clip_known, snap.clip_ammo,
                snap_ok && snap.stock_known, snap.stock_ammo,
                wm_ptr && (wm_ptr->is_bolt_action || wm_ptr->is_shotgun));
            botbrain::BrainDecisionOut bdec{};
            botbrain::BotDrivesView bdrv{};
            // For the low-clip reload. Nothing here calls the engine.
            BrainGunIn gun{};
            if (snap_ok) {
                gun.known = snap.ammo_known;
                gun.ps = snap.cl_ptr;
                gun.weapon_id = snap.weapon_id;
                gun.weapon_flags = snap.weapon_flags;
                gun.dual_flag = snap.dual_flag;
                gun.pm_flags = snap.pm_flags;
                gun.clip_ammo = snap.clip_ammo;
                gun.stock_ammo = snap.stock_ammo;
                gun.is_reloading = in.is_reloading;
                gun.is_riotshield = in.is_riotshield;
            }
            if (trace_brain_decide_for_body(
                    bot_ent, now_ms, in.alive, remote_or_dead, snap_ok ? snap.team : 0,
                    in.origin, snap_ok ? snap.health : 100, ammo_frac, has_blindeye, has_assassin,
                    (in.has_target && !in.target_orient_only), vis_enemies, corr_arrived, corr_bad, in_hands_busy,
                    &bdec, &bdrv, snap_ok ? &gun : nullptr, oor_stalk_zone) &&
                bdec.valid) {
                stuck_intent = static_cast<int>(bdec.intent);
                // its number is high-bit monotonic, >= 0x40000001u
                // Killstreaks Phase 1B seam: script_goal_mode == 2 lets GSC steer Care Package /
                // Vest / airdrop-flare / Sentry walks while no live target is active (0 diff when mode != 2).
                if (!(script_goal_mode == 2 && script_has_pos && !in.has_target)) {
                    goal.brain(bdec.goal_active, Vec3{bdec.goal_pos.x, bdec.goal_pos.y, bdec.goal_pos.z},
                               fastmove::clampf(bdec.goal_radius, 4.0f, 512.0f), bdec.goal_seq, stuck_intent,
                               bdec.target_zone != botbrain::kNoZone ? static_cast<int>(bdec.target_zone) : -1);
                    g_brain_goal_seq[bot_ent] = bdec.goal_seq;
                }
                stance_pref = bdec.stance_pref;
                pace_pref = bdec.pace_pref;
                if (bdec.has_look_pt && in.look_mode == botbody::kLookModeAuto) {
                    const botbody::Vec3f cand_look{bdec.look_pt.x, bdec.look_pt.y, bdec.look_pt.z};
                    if (bdec.look_mode != botbody::kLookModeOverrideSoft ||
                        is_look_clear_of_wall(in.eye, cand_look, bot_ent)) {
                        const bool hold_intent =
                            (bdec.intent == botbrain::INTENT_HOLDOUT_PRIMARY ||
                             bdec.intent == botbrain::INTENT_HOLDOUT_ROTATE ||
                             bdec.intent == botbrain::INTENT_ANTICIPATE);
                        brain_is_tactical_hold = hold_intent && (corr_arrived || bdec.goal_active == 0u);
                        brain_has_look = true;
                        brain_look_pt = cand_look;
                        const float gdx = bdec.goal_pos.x - in.origin.x;
                        const float gdy = bdec.goal_pos.y - in.origin.y;
                        const float gd2 = gdx * gdx + gdy * gdy;
                        bool allow_direct_look =
                            brain_is_tactical_hold || corr_arrived || bdec.goal_active == 0u || gd2 <= (220.0f * 220.0f);
                        if (!allow_direct_look) {
                            float tx = 0.0f, ty = 0.0f;
                            if (transit_spd2d >= 45.0f) {
                                tx = in.velocity.x / transit_spd2d;
                                ty = in.velocity.y / transit_spd2d;
                            } else if (gd2 > 1.0f) {
                                const float gl = std::sqrt(gd2);
                                tx = gdx / gl;
                                ty = gdy / gl;
                            }
                            const float ldx = cand_look.x - in.origin.x;
                            const float ldy = cand_look.y - in.origin.y;
                            const float ll = std::sqrt(ldx * ldx + ldy * ldy);
                            if (ll <= 1.0f || (tx == 0.0f && ty == 0.0f) || ((ldx * tx + ldy * ty) / ll) >= -0.087f) {
                                allow_direct_look = true;
                            }
                        }
                        if (allow_direct_look) {
                            in.look_mode = bdec.look_mode;
                            in.look_pt = cand_look;
                            in.has_look_pt = true;
                        }
                    }
                }
                // v3 Step 4: unify live Brain drives + archetype/mouse_sens
                in.drives.has_brain_drives = true;
                in.drives.confidence_01 = fastmove::clampf(bdrv.confidence * 0.01f, 0.0f, 1.0f);
                in.drives.hunger_01 = fastmove::clampf(bdrv.hunger * 0.01f, 0.0f, 1.0f);
                in.drives.pressure = fastmove::clampf(bdrv.pressure * 0.01f, 0.0f, 1.0f);
                in.drives.bloodlust = bdrv.bloodlust_active ? 1.0f : 0.0f;
                in.drives.never_tilts = bdrv.never_tilts;
                brain_nem_ent = bdrv.nemesis_ent;
                brain_nem_tier = bdrv.nemesis_tier;
                brain_arch = bdrv.archetype;
                if (in.finite_lives && in.alive_allies > 0 && in.alive_enemies > 0) {
                    in.drives.leverage = (in.alive_allies == 1)
                                             ? 0.85f
                                             : ((in.alive_allies < in.alive_enemies) ? 0.50f : 0.20f);
                } else {
                    in.drives.leverage = 0.0f;
                }
                const std::uint8_t aid = static_cast<std::uint8_t>(bdrv.archetype);
                if (!g_arch_synced[bot_ent] || g_profiles[bot_ent].archetype_id != aid) {
                    g_profiles[bot_ent].archetype_id = aid;
                    g_profiles[bot_ent].mouse_sens = botbody::planner_detail::archetype_default_mouse_sens(aid);
                    g_arch_synced[bot_ent] = true;
                    apply_skill_sheet(g_profiles[bot_ent], &g_bot_tact_dials[bot_ent], bot_ent);
                    g_planner.set_profile(bot_ent, g_profiles[bot_ent]);
                }
            }
        }

        // Authoritative transit state (evaluated after Native Brain updates in.goal_active and brain_corr_arrived).
        const bool moving_in_transit = !brain_corr_arrived && (in.goal_active == 1u) && (transit_spd2d >= 45.0f);
        float transit_dir_x = 0.0f;
        float transit_dir_y = 0.0f;
        bool has_transit_dir = false;
        if (transit_spd2d >= 45.0f) {
            transit_dir_x = in.velocity.x / transit_spd2d;
            transit_dir_y = in.velocity.y / transit_spd2d;
            has_transit_dir = true;
        }

        // Feed Belief pre-aim when not in combat (anti-wall-stare gated and forward-cone filtered while in transit).
        if (!in.has_target && !in.kill_tail_active && beliefg::ready_for_ops()) {
            const std::uint8_t mz = beliefg::observer_zone_of_ent(bot_ent);
            if (mz < beliefg::g_belief.zone_count()) {
                const auto preaim_filter = make_callout_filter_for_bot(bot_ent, in.origin, now_ms);
                const botnav::belief::Vec3f obs_pt{in.origin.x, in.origin.y, in.origin.z};
                const botnav::belief::Vec3f tdir_v{transit_dir_x, transit_dir_y, 0.0f};
                const auto pq = (moving_in_transit && has_transit_dir)
                    ? beliefg::g_belief.query_preaim(bot_ent, mz, now_ms, &preaim_filter, &obs_pt, &tdir_v, -0.1736f)
                    : beliefg::g_belief.query_preaim(bot_ent, mz, now_ms, &preaim_filter, &obs_pt);
                if (pq.ok) {
                    const botbody::Vec3f cand_preaim{pq.aim_pt.x, pq.aim_pt.y, pq.aim_pt.z};
                    if (is_look_clear_of_wall(in.eye, cand_preaim, bot_ent)) {
                        in.has_belief_preaim = true;
                        in.belief_preaim_pt = cand_preaim;
                        in.belief_preaim_prob = fastmove::clampf(pq.expected_enemies, 0.0f, 1.0f);
                    }
                }
            }
        }

        bool off_pre_ads = false;
        bool off_suppress_look = false;
        bool off_grass_crouch = false;
        trace_brain_offangle_state(bot_ent, &off_pre_ads, &off_suppress_look, &off_grass_crouch);

        // Look toward steps or a heartbeat this bot noticed itself (Fix 1). After the
        // script's look and the brain's on purpose: it takes only a look nobody else set. No look with a target,
        // a kill tail, busy hands, a plant or defuse, or a native throw. A failed snapshot is skipped, so it
        // cannot read as a death and clear the cue.
        bothear::LookIn hl_saved{};
        bool hl_saved_valid = false;
        bool ear_v1_or_nm_took_look = false;
        bool near_miss_drop_sprint = false;
        const bool weap_allows_ads_now = !dry_melee_charger && !in.is_shotgun && !in.is_akimbo && !in.is_riotshield &&
                                         !in.is_c4death &&
                                         ((in.fire_policy & botbody::kFirePolicyAllowAds) != 0u);
        if (snap_ok) {
            g_seen_as_bot[bot_ent] = true;
            g_bot_flashed_last[bot_ent] = (in.special_flags & botbody::kSpecialFlagFlashed) != 0u;
            static_assert(bothear::kMaxBots == static_cast<int>(botbody::kBotBodyMaxSlots), "hear-look table size");
            bothear::LookIn hl{};
            hl.alive = in.alive;
            hl.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
            hl.has_target = in.has_target;
            hl.kill_tail = in.kill_tail_active;
            const bool hands_free = (in.fire_policy & botbody::kFirePolicyHoldFireHands) == 0u &&
                                    (in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u &&
                                    !g_offhand_track[bot_ent].active;
            hl.look_free = in.look_mode == botbody::kLookModeAuto && hands_free;
            hl.sprinting = (in.pm_flags & 0x4000u) != 0u;
            hl.archetype = g_profiles[bot_ent].archetype_id;
            hl.origin = bothear::V3{in.origin.x, in.origin.y, in.origin.z};
            hl.vel = bothear::V3{in.velocity.x, in.velocity.y, in.velocity.z};
            hl.eye = bothear::V3{in.eye.x, in.eye.y, in.eye.z};
            hl.now_ms = now_ms;
            if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                hl.style_enabled = true;
                hl.style = g_style_v2[bot_ent].tact;
                hl.game_sense_0_100 = g_profiles[bot_ent].skill_v32.game_sense;
            }
            const auto clear_of_wall = [&](const bothear::V3& p) {
                return is_look_clear_of_wall(in.eye, botbody::Vec3f{p.x, p.y, p.z}, bot_ent);
            };
            // allow near-miss bullet whiz glances to override passive Brain transit looks
            // (never script_look, tactical holds, off-angle pre-ADS, or busy hands).
            const bool brain_passive_look =
                !script_look && hands_free && !brain_is_tactical_hold && !off_pre_ads &&
                (in.look_mode != botbody::kLookModeAuto);
            bothear::LookIn hl_nm = hl;
            hl_nm.look_free = hl.look_free || brain_passive_look;
            // A near miss comes first. If it takes the look, a heard step cannot.
            bothear::V3 hl_pt{};
            bool near_miss_took_look = false;
            if (beliefg::g_miss.want_look(beliefg::g_near_miss_on, bot_ent, hl_nm, clear_of_wall, &hl_pt,
                                          beliefg::g_miss_c)) {
                in.look_mode = botbody::kLookModeOverrideSoft;
                in.look_pt = botbody::Vec3f{hl_pt.x, hl_pt.y, hl_pt.z};
                in.has_look_pt = true;
                hl.look_free = false;
                near_miss_took_look = true;
                near_miss_drop_sprint = true;
                ear_v1_or_nm_took_look = true;
                // .1b W1.1b-1: feed g_ear_inv_cue + ThreatCueRing so Brain & P1 treat bullet whiz as live combat threat!
                const float ndx = hl_pt.x - in.eye.x;
                const float ndy = hl_pt.y - in.eye.y;
                const float nd2 = ndx * ndx + ndy * ndy;
                botbody::Vec3f nm_pos{hl_pt.x, hl_pt.y, in.origin.z};
                if (nd2 > 1.0f) {
                    const float inv = 450.0f / std::sqrt(nd2);
                    nm_pos = botbody::Vec3f{in.origin.x + ndx * inv, in.origin.y + ndy * inv, in.origin.z};
                }
                const std::uint8_t nm_z = beliefg::zone_of_pos(nm_pos.x, nm_pos.y, nm_pos.z);
                EarInvestigateCue& ic = g_ear_inv_cue[static_cast<std::size_t>(bot_ent)];
                ic.valid = true;
                ic.pos = nm_pos;
                ic.zone = nm_z;
                ic.rel = 180;
                if (ic.first_seen_ms <= 0 || (now_ms - ic.last_heard_ms) > 3000) ic.first_seen_ms = now_ms;
                ic.last_heard_ms = now_ms;
                ic.kind = botear::SoundKind::kLoudShot;
                if (beliefg::ready_for_ops()) {
                    (void)beliefg::g_belief.record_threat_cue(
                        bot_ent, botpush::RingCueKind::kLoudShot,
                        botnav::belief::Vec3f{nm_pos.x, nm_pos.y, nm_pos.z}, nm_z, now_ms, 0.85f, -1);
                }
                if (g_foresight_on) {
                    botforesight::ThreatCueIn wc{};
                    wc.kind = botforesight::ThreatKind::kWhiz;
                    wc.pos = botforesight::V3{nm_pos.x, nm_pos.y, nm_pos.z};
                    wc.zone_id = nm_z;
                    wc.directed_at_me = true;
                    wc.direct_los = true;
                    g_foresight.note_threat(
                        true, bot_ent, wc, now_ms, foresight_skill_for_bot(bot_ent), g_foresight_c);
                }
            }
            // Seam #2: bots_hear_close may only override a brain-held look (never script_look, near-miss, or busy hands).
            hl.brain_look_only = !script_look && !near_miss_took_look && hands_free &&
                                 (in.look_mode != botbody::kLookModeAuto);
            hl_saved = hl;
            hl_saved_valid = !near_miss_took_look;
            if (!g_hearing_v2_on) {
                if (beliefg::g_hear.want_look(beliefg::g_hear_look_on, bot_ent, hl, clear_of_wall, &hl_pt,
                                              beliefg::g_hear_c, beliefg::g_hear_close_on)) {
                    in.look_mode = botbody::kLookModeOverrideSoft;
                    in.look_pt = botbody::Vec3f{hl_pt.x, hl_pt.y, hl_pt.z};
                    in.has_look_pt = true;
                    ear_v1_or_nm_took_look = true;
                }
            }
        }

        //  Hold corridor dead-still (MOVE_FM_OFF) during S&D plant/defuse so bot brakes to vel^2<=1!
        if ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) {
            goal.stand(botbox::Who::kPlant, botbox::Rule::kGoalPlant);
        }
        // Native Offhands: Core (FF=0) thrower-only / Hardcore (FF!=0) team-wide pending hazard hold;
        // also walk (pace_pref=0) while an offhand throw is active so sprint clears cleanly for 0x42dc10!
        if (g_native_offhand_on && snap_ok && snap.alive) {
            const bool ff_now = ((in.special_flags & botbody::kSpecialFlagFriendlyFireOn) != 0u);
            if (check_pending_offhand_hold(bot_ent, in.origin, now_ms, ff_now)) {
                stuck_hazard = true;
                goal.stand(botbox::Who::kHazard, botbox::Rule::kGoalHazard);
            }
            if (g_offhand_track[bot_ent].active) {
                pace_pref = 0;
            }
        }

        // Wave 5b + Infected: melee-only Infected / dry OIC / riotshield
        // sprint directly toward admitted target floor position; reloading gunfighters NEVER melee-rush!
        const bool melee_rush = !last_stand_now && in.has_target && !in.target_orient_only &&
                                (dry_melee_charger || in.is_riotshield) &&
                                ((in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u);
        const bool melee_charge = dry_melee_charger || melee_rush;

        // Watch the edge a lost enemy would come back from. After the brain's look,
        // which it may replace, and never over a script's. A failed snapshot is skipped, so it can't read as a death.
        botlost::StepOut lost{};
        if (snap_ok) {
            botlost::StepIn ls{};
            ls.now_ms = now_ms;
            ls.alive = in.alive;
            ls.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
            ls.flashed = (in.special_flags & botbody::kSpecialFlagFlashed) != 0u;
            ls.kill_tail = in.kill_tail_active;
            ls.melee_rush = melee_charge;
            ls.hands_free = (in.fire_policy & botbody::kFirePolicyHoldFireHands) == 0u &&
                            (in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u &&
                            !g_offhand_track[bot_ent].active;
            ls.look_free = !script_look;
            ls.has_target = in.has_target && has_target_floor_pt;
            ls.visible = in.target_visible;
            ls.orient_only = in.target_orient_only;
            ls.target_ent = in.target_ent;
            ls.target_seq = in.target_spawn_seq;
            ls.no_trace_ms = in.target_no_trace_ms;
            if (g_foresight_on) {
                ls.remember_ms_override = botforesight::kTtlHighPriorityMs;
                ls.allow_orient_only = true;
            }
            ls.origin = botlost::V3{in.origin.x, in.origin.y, in.origin.z};
            ls.edge.eye = botlost::V3{in.eye.x, in.eye.y, in.eye.z};
            ls.edge.bot_vel = botlost::V3{in.velocity.x, in.velocity.y, in.velocity.z};
            ls.edge.last_seen = botlost::V3{target_floor_pt.x, target_floor_pt.y, target_floor_pt.z};
            ls.edge.last_vel = botlost::V3{in.target_vel.x, in.target_vel.y, in.target_vel.z};
            const NextCorner& nc = g_next_corner[bot_ent];
            if (nc.valid && nc.level == polyg::pg_level && nc.goal_seq == goal_seq) {
                ls.edge.has_corner = true;
                ls.edge.corner = botlost::V3{nc.point.x, nc.point.y, nc.point.z};
                ls.edge.has_beyond = nc.has_beyond;
                ls.edge.beyond = botlost::V3{nc.beyond.x, nc.beyond.y, nc.beyond.z};
            }
            // The WHOLE line, unlike is_look_clear_of_wall (its first 120 units only).
            lost = g_lost.step(true, bot_ent, ls,
                               [](const botlost::V3& a, const botlost::V3& c) {
                                   const float fa[3] = {a.x, a.y, a.z};
                                   const float fc[3] = {c.x, c.y, c.z};
                                   return trace_shot_line_clear(fa, fc);
                               },
                               g_lost_c);
            if (lost.look) {
                bool suppress_rear_lost = false;
                if (moving_in_transit && has_transit_dir &&
                    stuck_intent != static_cast<int>(botbrain::INTENT_COVER_RETREAT)) {
                    const float ldx = lost.look_pt.x - in.origin.x;
                    const float ldy = lost.look_pt.y - in.origin.y;
                    const float ld = std::sqrt(ldx * ldx + ldy * ldy);
                    if (ld > 1.0f && ((ldx * transit_dir_x + ldy * transit_dir_y) / ld) < -0.1736f &&
                        (in.target_no_trace_ms > 1500 || ld > 500.0f)) {
                        suppress_rear_lost = true;
                    }
                }
                if (!suppress_rear_lost) {
                    in.look_mode = botbody::kLookModeOverrideSoft;
                    in.look_pt = botbody::Vec3f{lost.look_pt.x, lost.look_pt.y, lost.look_pt.z};
                    in.has_look_pt = true;
                    in.lost_hold_ms = botlost::kHoldMs;  // ends the planner's aim at the last point at 400 ms
                }
            }
            // Capture freshly vanished doorway & orient_only glimpses into LocalThreatSlate once on sight loss.
            if (g_foresight_on && in.has_target && has_target_floor_pt &&
                (in.target_orient_only || (!in.target_visible && in.target_no_trace_ms <= 100))) {
                botforesight::ThreatCueIn vc{};
                vc.kind = botforesight::ThreatKind::kVanished;
                vc.pos = botforesight::V3{target_floor_pt.x, target_floor_pt.y, target_floor_pt.z};
                vc.vel_x = in.target_vel.x;
                vc.vel_y = in.target_vel.y;
                vc.subject_ent = static_cast<std::int16_t>(in.target_ent);
                vc.zone_id = beliefg::zone_of_pos(vc.pos.x, vc.pos.y, vc.pos.z);
                vc.directed_at_me = true;
                vc.direct_los = (lost.kind == botlost::Kind::kSpot) || in.target_orient_only;
                vc.orient_glimpse = in.target_orient_only;
                g_foresight.note_threat(
                    true, bot_ent, vc, now_ms, foresight_skill_for_bot(bot_ent), g_foresight_c);
            }
        }

        // Noise v2 Sec 3.4 & 3.5 (bots_hearing_v2=0): doorway-smart full-segment look,
        // stale lost_sight (>800 ms) override on loud close turn, sprint-drop, and holder pre-ADS + held_corner.
        bool ear_v2_sprint_drop = false;
        bool ear_v2_pre_ads = false;
        bool ear_v2_took_look = false;
        if (g_hearing_v2_on && snap_ok && hl_saved_valid) {
            const bothear::Table::LookV2Out hl_v2 =
                eval_hear_look_v2(bot_ent, hl_saved, lost.look && !in.target_visible, in.target_no_trace_ms,
                                  weap_allows_ads_now, in.viewangles.y, true);
            ear_v2_sprint_drop = !melee_charge && hl_v2.want_sprint_drop;
            ear_v2_pre_ads = !melee_charge && weap_allows_ads_now && hl_v2.want_pre_ads;
            g_ear_held_corner[bot_ent] = ear_v2_pre_ads;
            g_ear_has_focus[bot_ent] = false;
            if (hl_v2.look) {
                ear_v2_took_look = true;
                in.look_mode = botbody::kLookModeOverrideSoft;
                in.look_pt = botbody::Vec3f{hl_v2.target.x, hl_v2.target.y, hl_v2.target.z};
                in.has_look_pt = true;
                g_ear_has_focus[bot_ent] = true;
                g_ear_focus_pt[bot_ent] = in.look_pt;
                if (lost.look) ++g_ear_v2_stale_ls_overrides;
                if (hl_v2.resolve_kind == bothear::ResolveKind::kDoorway) ++g_ear_v2_doorway_looks;
                else if (hl_v2.resolve_kind == bothear::ResolveKind::kCoverEdge) ++g_ear_v2_cover_edge_looks;
                else if (hl_v2.resolve_kind == bothear::ResolveKind::kDirect) ++g_ear_v2_direct_looks;
            }
        } else {
            g_ear_held_corner[bot_ent] = false;
            g_ear_has_focus[bot_ent] = false;
        }

        // Elevated Window & Ledge Vantages (.btc1 v2, permanent core ON): step VantageHoldState
        // BEFORE unified AttentionFocus (P2_VANTAGE_SILL) and push_clear, independent of fight_legs & arrival_crouch.
        if (last_stand_now) {
            g_vantage_hold[bot_ent].reset();
            g_vantage_out[bot_ent] = bottact::VantageHoldOut{};
        } else if (snap_ok && g_vantage_hold[bot_ent].active) {
            bottact::VantageHoldStepIn vin{};
            vin.bot_idx = bot_ent;
            vin.now_ms = now_ms;
            vin.bot_pos = botbtc1::Vec3f{in.origin.x, in.origin.y, in.origin.z};
            vin.view_height_u = snap.eye.z - snap.origin.z;
            vin.hp = snap.health;
            vin.reloading = in.is_reloading;
            vin.took_damage_here = g_vantage_took_dmg[bot_ent];
            vin.scored_kill_here = g_vantage_scored_kill[bot_ent];
            vin.is_sd = g_is_sd_gametype;
            vin.enemy_spotted = in.has_target;
            vin.tact_lowcover_0_100 = tact_dials_for_bot(bot_ent).lowcover;
            if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                vin.style_enabled = true;
                vin.style = g_style_v2[bot_ent].tact;
                vin.habits_0_100 = g_profiles[bot_ent].skill_v32.habits;
                vin.game_sense_0_100 = g_profiles[bot_ent].skill_v32.game_sense;
            }
            g_vantage_took_dmg[bot_ent] = false;
            g_vantage_scored_kill[bot_ent] = false;
            g_vantage_out[bot_ent] = bottact::step_vantage_hold(
                true, g_vantage_hold[bot_ent], vin, g_vantage_burns);
            const auto& vo = g_vantage_out[bot_ent];
            if (vo.active && vo.arrived) ++g_vantage_c.ticks_held;
            if (vo.at_spot_for_fight_legs) ++g_vantage_c.at_spot;
            if (vo.hold_crouch && !g_vantage_was_duck[bot_ent]) ++g_vantage_c.ducks;
            g_vantage_was_duck[bot_ent] = vo.hold_crouch;
            if (vo.active && vo.arrived && !vo.fire_allowed) ++g_vantage_c.fire_gates;
            if (vo.hold_glass_stealth) ++g_vantage_c.glass_stealth;
            if (vo.rotate_ready_now) {
                g_vantage_rotate_pending[bot_ent] = true;
                ++g_vantage_c.dmg_rotates;
            }
        } else {
            g_vantage_out[bot_ent] = bottact::VantageHoldOut{};
            g_vantage_was_duck[bot_ent] = false;
        }
        // Only arrived vantage holds own P2_VANTAGE_SILL pre-ADS/camera lock, cover flags, and Foresight/stance clamps;
        // bots walking in transit to a distant window sprint and fight normally!
        const bool vantage_arrived_hold = bottact::vantage_hold_is_arrived(g_vantage_out[bot_ent]);

        // Push Corner Clearing v2.1 (bots_push_clear == 1, default 0; 0-diff when OFF):
        // P4 corner slice is strictly separated from P7 open-ground Horizon Scan!
        botpush::StepOut push_clear_out{};
        botpush::StepOut horizon_scan_out{};
        g_push_clear_pre_ads[bot_ent] = false;
        g_push_clear_has_focus[bot_ent] = false;
        g_push_clear_ready_max[bot_ent] = 2u;
        botpush::StepIn pi_saved{};
        bool pi_saved_ok = false;
        std::array<botpush::HorizonOverlook, 8> pc_ov_saved{};
        std::size_t pc_ov_saved_n = 0u;
        if (g_push_clear_on && snap_ok && beliefg::ready_for_ops()) {
            const int pctx = beliefg::g_belief.context_for_ent(bot_ent);
            if (pctx >= 0) {
                botpush::StepIn pi{};
                pi.now_ms = now_ms;
                pi.teambased = g_teambased;
                pi.team_ctx = pctx;
                pi.one_life_mode = in.finite_lives;
                pi.alive = in.alive;
                pi.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
                pi.flashed = (in.special_flags & botbody::kSpecialFlagFlashed) != 0u;
                pi.kill_tail = in.kill_tail_active;
                pi.melee_rush = melee_charge;
                pi.hands_free = (in.fire_policy & botbody::kFirePolicyHoldFireHands) == 0u &&
                                (in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u &&
                                !g_offhand_track[bot_ent].active;
                pi.on_ladder = (in.pm_flags & 0x8u) != 0u;
                pi.mantling = (in.pm_flags & 0x4u) != 0u;
                pi.has_visible_target = in.has_target && in.target_visible;
                pi.lost_sight_active = lost.look;
                pi.ear_active = ear_v1_or_nm_took_look || ear_v2_took_look;
                pi.off_suppress_look = off_suppress_look;
                // .1b W1.1b-2: unblock P4 push_clear from passive P6 Brain transit gaze (yield only to
                // script_look, P1 ear/whiz, or P3 tactical hold!).
                pi.look_mode = (!script_look && !brain_is_tactical_hold && !off_pre_ads &&
                                !ear_v1_or_nm_took_look && !ear_v2_took_look)
                                   ? botbody::kLookModeAuto
                                   : in.look_mode;
                pi.sprinting = (in.pm_flags & 0x4000u) != 0u;
                pi.weapon_can_ads = weap_allows_ads_now;
                pi.tact_corners = tact_dials_for_bot(bot_ent).corners;
                pi.archetype = g_profiles[bot_ent].archetype_id;
                pi.origin = botedge::V3{in.origin.x, in.origin.y, in.origin.z};
                pi.eye = botedge::V3{in.eye.x, in.eye.y, in.eye.z};
                {
                    constexpr float kDeg2Rad = 0.01745329252f;
                    const float cp = std::cos(in.viewangles.x * kDeg2Rad);
                    const float sp = -std::sin(in.viewangles.x * kDeg2Rad);
                    const float cy = std::cos(in.viewangles.y * kDeg2Rad);
                    const float sy = std::sin(in.viewangles.y * kDeg2Rad);
                    pi.eye_fwd = botedge::V3{cp * cy, cp * sy, sp};
                }
                pi.bot_vel = botedge::V3{in.velocity.x, in.velocity.y, in.velocity.z};

                const NextCorner& nc = g_next_corner[bot_ent];
                if (nc.valid && nc.level == polyg::pg_level && nc.goal_seq == goal_seq) {
                    pi.has_corner = true;
                    pi.corner = botedge::V3{nc.point.x, nc.point.y, nc.point.z};
                    pi.has_beyond = nc.has_beyond;
                    pi.beyond = botedge::V3{nc.beyond.x, nc.beyond.y, nc.beyond.z};
                }
                // populate real pi.on_stairs from vertical velocity, navmesh corner |dz| > 16 u,
                // or recent stair climb right before the top landing!
                {
                    const bool corner_stair_dz =
                        pi.has_corner && (std::fabs(pi.corner.z - pi.origin.z) > botpush::kStairDzU);
                    const bool beyond_stair_dz =
                        pi.has_beyond && pi.has_corner &&
                        (std::fabs(pi.beyond.z - pi.corner.z) > botpush::kStairDzU);
                    bool recent_stair_climb = false;
                    if (polyg::pg_loaded && bot_ent >= 0 && bot_ent < polyg::kSlots) {
                        const polyg::Slot& sps = polyg::pg_slot[bot_ent];
                        if (sps.level == polyg::pg_level && sps.route.found && sps.route.cursor > 0u &&
                            sps.route.cursor < sps.route.targets.size()) {
                            const auto& prevT = sps.route.targets[sps.route.cursor - 1u];
                            if (!prevT.link && prevT.stretch < sps.route.steer.size()) {
                                const auto& prevSt = sps.route.steer[prevT.stretch];
                                if (prevT.point < prevSt.pts.size()) {
                                    const auto& pp = prevSt.pts[prevT.point];
                                    const float pdx = static_cast<float>(pp.x) - in.origin.x;
                                    const float pdy = static_cast<float>(pp.y) - in.origin.y;
                                    if ((pdx * pdx + pdy * pdy) <= 96.0f * 96.0f &&
                                        std::fabs(static_cast<float>(pp.z) - in.origin.z) > botpush::kStairDzU) {
                                        recent_stair_climb = true;
                                    }
                                }
                            }
                        }
                    }
                    pi.on_stairs = (std::fabs(in.velocity.z) > botpush::kStairDzU) ||
                                   corner_stair_dz || beyond_stair_dz || recent_stair_climb;
                }
                const std::uint32_t Z = beliefg::g_belief.zone_count();
                const std::uint8_t my_z = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);
                const std::uint8_t last_z = beliefg::g_last_obs_zone[static_cast<std::size_t>(bot_ent)];
                pi.my_zone = (my_z < Z) ? my_z : ((last_z < Z) ? last_z : botpush::kNoZone);
                if (has_goal_pos) {
                    const std::uint8_t gz = beliefg::zone_of_pos(goal_pos.x, goal_pos.y, goal_pos.z);
                    if (gz < Z) pi.goal_zone = gz;
                }
                if (polyg::pg_loaded && btzg::g_btz.loaded() && bot_ent >= 0 && bot_ent < polyg::kSlots) {
                    const polyg::Slot& ps = polyg::pg_slot[bot_ent];
                    if (ps.level == polyg::pg_level && ps.route.found && !ps.route.order.empty()) {
                        for (std::size_t oi = 0u; oi < ps.route.order.size() && pi.route_zone_count < botpush::kMaxRouteZones; ++oi) {
                            const std::uint8_t rz = btzg::g_btz.zone_of_area(ps.route.order[oi]);
                            if (rz >= Z) continue;
                            bool dup = false;
                            for (std::size_t k = 0u; k < pi.route_zone_count; ++k) {
                                if (pi.route_zones[k] == rz) { dup = true; break; }
                            }
                            if (!dup) pi.route_zones[pi.route_zone_count++] = rz;
                        }
                    }
                }
                std::array<botpush::SightingCue, botpush::kMaxBots> pc_sightings{};
                pi.sighting_count = beliefg::g_belief.collect_push_sightings(
                    bot_ent, pc_sightings.data(), pc_sightings.size());
                pi.sightings = pc_sightings.data();

                std::array<botedge::PortalExit, 16> pc_portals{};
                std::uint8_t portal_cue_z = pi.goal_zone;
                if (portal_cue_z == botpush::kNoZone && pi.sighting_count > 0u) {
                    portal_cue_z = pc_sightings[0].zone_id;
                }
                if (pi.my_zone < Z && portal_cue_z < Z && pi.my_zone != portal_cue_z) {
                    pi.portal_count = beliefg::g_belief.collect_walkable_portals(
                        pi.my_zone, portal_cue_z, pc_portals.data(), pc_portals.size());
                    pi.portals = pc_portals.data();
                }

                std::array<botnav::belief::StaticOverlook, 8> raw_ov{};
                if (g_skill_sheet_on) {
                    const botskill::BotSkillProfile pc_sk = active_v32_profile(bot_ent);
                    pi.skill_sheet_on = true;
                    pi.game_sense = pc_sk.game_sense;
                    pi.unfair_override = pc_sk.unfair_override;
                    if (pi.my_zone < Z) {
                        const std::size_t nov = beliefg::g_belief.collect_static_overlooks(
                            pi.my_zone, raw_ov.data(), raw_ov.size(), 0.25f);
                        for (std::size_t oi = 0u; oi < nov; ++oi) {
                            pc_ov_saved[oi] = botpush::HorizonOverlook{
                                botedge::V3{raw_ov[oi].aim_pt.x, raw_ov[oi].aim_pt.y, raw_ov[oi].aim_pt.z},
                                raw_ov[oi].from_zone,
                                raw_ov[oi].vis_frac,
                                raw_ov[oi].from_vantage,
                            };
                        }
                        pc_ov_saved_n = nov;
                        pi.horizon_overlooks = pc_ov_saved.data();
                        pi.horizon_overlook_count = pc_ov_saved_n;
                    }
                }
                pi.allow_horizon_scan = false;  // P4 corner slice ONLY; P7 Horizon Scan runs strictly after P1..P6!

                const auto pc_clear = [now_ms](const botedge::V3& a, const botedge::V3& b) -> bool {
                    const float fa[3] = {a.x, a.y, a.z};
                    const float fb[3] = {b.x, b.y, b.z};
                    return trace_sight_line_clear(fa, fb, now_ms);
                };
                const auto pc_expected = [](int ctx, std::uint8_t z) -> float {
                    return beliefg::g_belief.expected_enemies_at(ctx, z);
                };
                push_clear_out = g_push_clear.step(
                    true, bot_ent, pi, &beliefg::g_belief.threat_ring(), pc_clear, pc_expected, g_push_clear_c);
                g_push_clear_ready_max[bot_ent] = push_clear_out.ready_max_level;
                if (push_clear_out.look && !push_clear_out.horizon_scan) {
                    g_push_clear_has_focus[bot_ent] = true;
                    g_push_clear_focus_pt[bot_ent] = botbody::Vec3f{
                        push_clear_out.look_pt.x, push_clear_out.look_pt.y, push_clear_out.look_pt.z};
                }
                g_push_clear_pre_ads[bot_ent] = push_clear_out.pre_ads;
                pi_saved = pi;
                pi_saved.portals = nullptr;
                pi_saved.portal_count = 0u;
                pi_saved.sightings = nullptr;
                pi_saved.sighting_count = 0u;
                pi_saved.horizon_overlooks = pc_ov_saved.data();
                pi_saved.horizon_overlook_count = pc_ov_saved_n;
                pi_saved_ok = true;
            }
        }

        // Stage A (bots_foresight=1): Evaluate 6-slot LocalThreatSlate + Dual-Distance 300 u / 140 u Foresight
        // BEFORE AttentionFocus so slate feeds existing P0/P1/P4 cleanly (0 parallel camera arbiter, 0 new raycasts!).
        botforesight::StepOut fs_out{};
        if (g_foresight_on && snap_ok && in.alive) {
            botforesight::StepIn fsi{};
            fsi.now_ms = now_ms;
            fsi.alive = in.alive;
            fsi.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
            fsi.has_target = in.has_target;
            fsi.target_visible = in.target_visible;
            fsi.target_ent = in.target_ent;
            fsi.target_no_trace_ms = in.target_no_trace_ms;
            fsi.kill_tail_active = in.kill_tail_active;
            fsi.evading_hazard = stuck_hazard;
            fsi.vantage_active = vantage_arrived_hold;
            fsi.melee_rush = melee_charge;
            fsi.plant_defuse = (in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u;
            const bool on_gnd_now = (snap.ground_entity != static_cast<std::int32_t>(botbody::kEntityNumNone));
            const bool link_act_now = (g_last_state[bot_ent].goal_status == botbody::kGoalStatusLinkActive);
            fsi.pause_exempt = !on_gnd_now || ((in.pm_flags & 0xCu) != 0u) || link_act_now ||
                               trace_brain_goal_is_urgent(bot_ent);
            fsi.weapon_allows_ads = weap_allows_ads_now;
            fsi.is_reloading = in.is_reloading;
            fsi.is_sniper = in.is_sniper;
            fsi.is_shotgun = in.is_shotgun;
            fsi.is_launcher = in.is_launcher;
            fsi.is_riotshield = in.is_riotshield;
            fsi.clip_ammo = in.clip_ammo;
            fsi.stock_ammo = snap.stock_ammo;
            fsi.health = snap.health;
            fsi.took_recent_hit_250ms = (now_ms >= in.took_damage_ms) && ((now_ms - in.took_damage_ms) <= 250);
            fsi.is_sd_mode = g_is_sd_gametype;
            fsi.outnumbered = (in.alive_allies > 0 && in.alive_enemies > in.alive_allies);
            fsi.archetype_id = g_profiles[bot_ent].archetype_id;
            if (g_skill_sheet_on && g_has_v32_preset[static_cast<std::size_t>(bot_ent)]) {
                const auto& sk = g_skill_v32[static_cast<std::size_t>(bot_ent)];
                fsi.game_sense = sk.game_sense;
                fsi.is_unc = (sk.preset == botskill::PresetId::kUnc);
            } else if (g_skill_sheet_on && g_profiles[bot_ent].has_skill_v32) {
                const auto& sk = g_profiles[bot_ent].skill_v32;
                fsi.game_sense = sk.game_sense;
                fsi.is_unc = (sk.preset == botskill::PresetId::kUnc);
            } else {
                fsi.game_sense = 50.0f;
                fsi.is_unc = false;
            }
            fsi.origin = botforesight::V3{in.origin.x, in.origin.y, in.origin.z};
            fsi.eye = botforesight::V3{in.eye.x, in.eye.y, in.eye.z};
            const float eyr = in.viewangles.y * 0.01745329252f;
            fsi.eye_fwd_x = std::cos(eyr);
            fsi.eye_fwd_y = std::sin(eyr);
            const botbody::Vec3f efwd3 = botbody::planner_detail::angles_to_forward(in.viewangles.x, in.viewangles.y);
            fsi.eye_fwd3_x = efwd3.x;
            fsi.eye_fwd3_y = efwd3.y;
            fsi.eye_fwd3_z = efwd3.z;
            const bool unfair_fs =
                g_profiles[bot_ent].has_skill_v32 && g_profiles[bot_ent].skill_v32.unfair_override;
            fsi.front_cone_gate_on = g_human_gunplay_v2_on && !unfair_fs;
            fsi.my_zone = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);

            std::array<botforesight::AllyInfo, botbody::kBotBodyMaxSlots> fs_allies{};
            std::size_t fs_ally_n = 0u;
            if (g_teambased && snap.team != 0) {
                for (int a = 0; a < static_cast<int>(botbody::kBotBodyMaxSlots); ++a) {
                    if (a == bot_ent) continue;
                    const auto& as = eyesg::g_eyes.snap(a);
                    if (!as.active || !as.alive || as.team != snap.team) continue;
                    const float ayr = as.viewangles.y * 0.01745329252f;
                    fs_allies[fs_ally_n++] = botforesight::AllyInfo{
                        botforesight::V3{as.origin.x, as.origin.y, as.origin.z},
                        std::cos(ayr), std::sin(ayr),
                        g_last_state[a].target_ent >= 0,
                    };
                }
            }
            fsi.allies = fs_allies.data();
            fsi.ally_count = fs_ally_n;
            fsi.horizons = sample_bot_route_horizons(bot_ent, in.origin, fsi.my_zone);
            // Reuse push_clear's direct-spot visibility confirmation (0 extra engine traces!)
            fsi.direct_spot_clear = (push_clear_out.kind == botedge::Kind::kDirectSpot);
            fsi.moving_in_transit = moving_in_transit;
            fsi.vel_x = in.velocity.x;
            fsi.vel_y = in.velocity.y;

            auto fs_walk_ds = [](std::uint8_t a, std::uint8_t b) -> std::uint16_t {
                return btzg::g_btz.loaded() ? btzg::g_btz.walk_time_ds(a, b) : botforesight::kWalkUnreachable;
            };
            auto fs_vis_frac = [](std::uint8_t a, std::uint8_t b) -> float {
                return btzg::g_btz.loaded() ? btzg::g_btz.threat_vis_frac(a, b) : 0.0f;
            };
            fs_out = g_foresight.step(true, bot_ent, fsi, fs_walk_ds, fs_vis_frac, g_foresight_c);
            g_foresight_out[bot_ent] = fs_out;

            // Human 120-180 ms (Vet/Elite/Unc) or ~240 ms (Reg) post-kill confirm when Threat #2 score >= 65
            if (fs_out.compress_kill_tail && in.kill_tail_active) {
                const bool v2_kt_gate = g_human_gunplay_v2_on && !unfair_fs;
                float kt_threat_dot = v2_kt_gate ? -1.0f : 1.0f;
                if (v2_kt_gate && fs_out.has_compress_threat_pt) {
                    const botnav::eyes::Vec3f me_eye{in.eye.x, in.eye.y, in.eye.z};
                    const botnav::eyes::Vec3f me_ang{in.viewangles.x, in.viewangles.y, in.viewangles.z};
                    const botnav::eyes::Vec3f fpt{
                        fs_out.compress_threat_pt.x, fs_out.compress_threat_pt.y, fs_out.compress_threat_pt.z};
                    kt_threat_dot = botnav::eyes::cone_dot(fpt, me_eye, me_ang);
                }
                if (eyesg::g_eyes.compress_kill_tail_for_threat(
                        bot_ent, fs_out.kill_tail_confirm_ms, now_ms, kt_threat_dot, v2_kt_gate)) {
                    const auto kt_q2 = eyesg::g_eyes.query_kill_tail(bot_ent, in.clip_ammo <= 0, now_ms);
                    if (!kt_q2.active || kt_q2.remaining_ms <= 0) {
                        in.kill_tail_active = false;
                    } else {
                        in.kill_tail_until_ms = now_ms + kt_q2.remaining_ms;
                    }
                }
            }
        } else {
            g_foresight_out[bot_ent] = botforesight::StepOut{};
        }

        // Evaluate unified P0..P7 AttentionFocus table.
        // P0_DAMAGE_TURN > P1_EAR_CUE > P2_VANTAGE_SILL > P3_TACTICAL_HOLD > P4_PUSH_CLEAR_CORNER > P5_BELIEF_OR_QUIET > P6_BRAIN_TRANSIT > P7_HORIZON_SCAN.
        if (g_dmg_alert[bot_ent].active &&
            (now_ms >= g_dmg_alert[bot_ent].until_ms ||
             (g_dmg_alert[bot_ent].until_ms - now_ms) > botattn::kDamageTurnDurationMs + 5000)) {
            g_dmg_alert[bot_ent] = botattn::DamageAlert{};
        }
        if (in.has_target) {
            if (!g_foresight_on) {
                g_dmg_alert[bot_ent] = botattn::DamageAlert{};
                g_ally_dmg_glance[bot_ent] = botattn::DamageAlert{};
            } else if (g_dmg_alert[bot_ent].active && in.target_visible &&
                       in.target_ent == g_dmg_alert[bot_ent].attacker_ent) {
                // clear g_dmg_alert once attacker is visually spotted even when foresight is ON!
                g_dmg_alert[bot_ent] = botattn::DamageAlert{};
            }
        } else {
            if (g_ally_dmg_glance[bot_ent].active &&
                (now_ms >= g_ally_dmg_glance[bot_ent].until_ms ||
                 (g_ally_dmg_glance[bot_ent].until_ms - now_ms) > botattn::kDamageAllyGlanceMs + 5000)) {
                g_ally_dmg_glance[bot_ent] = botattn::DamageAlert{};
            }
        }
        bool hot_belief_pre_ads = false;
        botattn::FocusIn attn_in{};
        if (snap_ok && in.alive && ((!in.has_target && !in.kill_tail_active) || (g_foresight_on && fs_out.override_lost_look))) {
            const bool attn_hands_free =
                (in.fire_policy & botbody::kFirePolicyHoldFireHands) == 0u &&
                (in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u &&
                (in.special_flags & botbody::kSpecialFlagUsingRemote) == 0u &&
                !g_offhand_track[bot_ent].active;
            attn_in.ads_frac = in.ads_frac;
            attn_in.p6_transit_no_ready = g_human_gunplay_v2_on;
            if (g_foresight_on && fs_out.attn_channel != botforesight::AttnChannel::kNone &&
                attn_hands_free && !script_look && (!lost.look || fs_out.override_lost_look)) {
                const botattn::Vec3f fs_pt{fs_out.focus_pt.x, fs_out.focus_pt.y, fs_out.focus_pt.z};
                if (fs_out.attn_channel == botforesight::AttnChannel::kP0Damage) {
                    attn_in.has_p0_damage_turn = true;
                    // prefer blurred g_dmg_alert.look_pt while live so foresight never unblurs P0!
                    attn_in.p0_pt = (g_human_gunplay_v2_on && g_dmg_alert[bot_ent].active)
                        ? g_dmg_alert[bot_ent].look_pt
                        : fs_pt;
                } else if (fs_out.attn_channel == botforesight::AttnChannel::kP1Ear) {
                    if (fs_out.focus_kind == botforesight::ThreatKind::kWhiz) {
                        attn_in.has_p1_ear = true;
                        attn_in.p1_pt = fs_pt;
                        attn_in.p1_pre_ads = fs_out.want_pre_ads;
                    } else {
                        const botbody::Vec3f spot_feet{
                            fs_out.focus_pt.x, fs_out.focus_pt.y, fs_out.focus_pt.z - 44.0f};
                        const bothear::ResolveOut r = resolve_audio_look_v2(
                            in.eye, in.origin, in.viewangles.y, spot_feet, fs_out.focus_zone, now_ms);
                        if (r.ok) {
                            attn_in.has_p1_ear = true;
                            attn_in.p1_pt = botattn::Vec3f{r.target.x, r.target.y, r.target.z};
                            const bool corner_or_door = (r.kind == bothear::ResolveKind::kDoorway) ||
                                                        (r.kind == bothear::ResolveKind::kCoverEdge);
                            attn_in.p1_pre_ads = fs_out.want_pre_ads && corner_or_door;
                            g_foresight_out[bot_ent].focus_pt =
                                botforesight::V3{r.target.x, r.target.y, r.target.z};
                            g_foresight_out[bot_ent].want_pre_ads = attn_in.p1_pre_ads;
                        } else if (fs_out.near_pre_ads && fs_out.has_near_doorframe_pt &&
                                   is_look_clear_of_wall(
                                       in.eye,
                                       botbody::Vec3f{fs_out.near_doorframe_pt.x,
                                                      fs_out.near_doorframe_pt.y,
                                                      fs_out.near_doorframe_pt.z},
                                       bot_ent)) {
                            attn_in.has_p4_push_corner = true;
                            attn_in.p4_pt = botattn::Vec3f{
                                fs_out.near_doorframe_pt.x,
                                fs_out.near_doorframe_pt.y,
                                fs_out.near_doorframe_pt.z};
                            attn_in.p4_pre_ads = weap_allows_ads_now;
                            attn_in.p4_ready_max = 2u;
                            g_foresight_out[bot_ent].attn_channel = botforesight::AttnChannel::kP4Corner;
                            g_foresight_out[bot_ent].focus_pt = fs_out.near_doorframe_pt;
                            g_foresight_out[bot_ent].want_pre_ads = weap_allows_ads_now;
                        } else {
                            g_foresight_out[bot_ent].attn_channel = botforesight::AttnChannel::kNone;
                            g_foresight_out[bot_ent].want_pre_ads = false;
                        }
                    }
                } else if (fs_out.attn_channel == botforesight::AttnChannel::kP4Corner) {
                    attn_in.has_p4_push_corner = true;
                    attn_in.p4_pt = fs_pt;
                    attn_in.p4_pre_ads = fs_out.want_pre_ads;
                    attn_in.p4_ready_max = 2u;
                }
            }
            if (!attn_in.has_p0_damage_turn && g_dmg_alert[bot_ent].active && attn_hands_free && !script_look && !lost.look) {
                attn_in.has_p0_damage_turn = true;
                attn_in.p0_pt = g_dmg_alert[bot_ent].look_pt;
            }
            if (!attn_in.has_p1_ear) {
            if (g_hearing_v2_on && g_ear_has_focus[bot_ent]) {
                attn_in.has_p1_ear = true;
                attn_in.p1_pt = botattn::Vec3f{g_ear_focus_pt[bot_ent].x, g_ear_focus_pt[bot_ent].y, g_ear_focus_pt[bot_ent].z};
                attn_in.p1_pre_ads = g_ear_held_corner[bot_ent];
            } else if (ear_v1_or_nm_took_look && in.has_look_pt) {
                attn_in.has_p1_ear = true;
                attn_in.p1_pt = botattn::Vec3f{in.look_pt.x, in.look_pt.y, in.look_pt.z};
                attn_in.p1_pre_ads = near_miss_drop_sprint && weap_allows_ads_now;
            } else if (g_ally_dmg_glance[bot_ent].active && attn_hands_free && !script_look && !lost.look) {
                const auto& ag = g_ally_dmg_glance[bot_ent].look_pt;
                if (is_look_clear_of_wall(in.eye, botbody::Vec3f{ag.x, ag.y, ag.z}, bot_ent)) {
                    attn_in.has_p1_ear = true;
                    attn_in.p1_pt = ag;
                    attn_in.p1_pre_ads = false;
                }
            }
            }
            if (vantage_arrived_hold && g_vantage_hold[bot_ent].active) {
                const auto& vp = g_vantage_hold[bot_ent].window_aim_pos;
                attn_in.has_p2_vantage = true;
                attn_in.p2_pt = botattn::Vec3f{vp.x, vp.y, vp.z};
                attn_in.p2_pre_ads = weap_allows_ads_now && !g_vantage_out[bot_ent].hold_crouch;
            }
            if ((off_pre_ads || brain_is_tactical_hold) && brain_has_look) {
                attn_in.has_p3_tactical_hold = true;
                attn_in.p3_pt = botattn::Vec3f{brain_look_pt.x, brain_look_pt.y, brain_look_pt.z};
                attn_in.p3_pre_ads = weap_allows_ads_now;
            }
            if (!attn_in.has_p4_push_corner && push_clear_out.look && !push_clear_out.horizon_scan) {
                attn_in.has_p4_push_corner = true;
                attn_in.p4_pt = botattn::Vec3f{push_clear_out.look_pt.x, push_clear_out.look_pt.y, push_clear_out.look_pt.z};
                attn_in.p4_pre_ads = weap_allows_ads_now && push_clear_out.pre_ads;
                attn_in.p4_ready_max = push_clear_out.ready_max_level;
            }
            if (in.has_belief_preaim && in.belief_preaim_prob >= botattn::kBeliefPreaimMinProb) {
                attn_in.has_p5_belief = true;
                attn_in.p5_belief_prob = in.belief_preaim_prob;
                attn_in.p5_belief_pt = botattn::Vec3f{in.belief_preaim_pt.x, in.belief_preaim_pt.y, in.belief_preaim_pt.z};
                // .1b W1.1b-2 + Reaction-Time Polish v2.2: Habits-scaled hot-lane Pre-ADS threshold!
                const float pre_ads_thresh = g_skill_sheet_on
                    ? botskill::hot_lane_pre_ads_min_prob(
                          active_v32_profile(bot_ent).habits,
                          g_profiles[bot_ent].has_style_v2 && g_style_v2[bot_ent].tact.pre_ads_preferred)
                    : 0.38f;
                bool near_corner_500 = false;
                const NextCorner& bnc = g_next_corner[bot_ent];
                if (bnc.valid && bnc.level == polyg::pg_level && bnc.goal_seq == goal_seq) {
                    const float cdx = bnc.point.x - in.origin.x;
                    const float cdy = bnc.point.y - in.origin.y;
                    near_corner_500 = (cdx * cdx + cdy * cdy) <= (500.0f * 500.0f);
                }
                if (weap_allows_ads_now && !melee_charge && in.belief_preaim_prob >= pre_ads_thresh &&
                    (near_corner_500 || pace_pref != 1)) {
                    hot_belief_pre_ads = true;
                    attn_in.p5_want_pre_ads = true;
                }
            }
            if (brain_has_look && !brain_is_tactical_hold && !off_pre_ads) {
                attn_in.has_p6_brain_transit = true;
                attn_in.p6_pt = botattn::Vec3f{brain_look_pt.x, brain_look_pt.y, brain_look_pt.z};
            }
            const bool any_p0_to_p6 =
                attn_in.has_p0_damage_turn ||
                attn_in.has_p1_ear || attn_in.has_p2_vantage || attn_in.has_p3_tactical_hold ||
                attn_in.has_p4_push_corner || attn_in.has_p5_belief || attn_in.has_p6_brain_transit;
            if (!any_p0_to_p6 && pi_saved_ok && !script_look && !lost.look && in.look_mode == botbody::kLookModeAuto) {
                const auto hs_clear = [now_ms](const botedge::V3& a, const botedge::V3& b) -> bool {
                    const float fa[3] = {a.x, a.y, a.z};
                    const float fb[3] = {b.x, b.y, b.z};
                    return trace_sight_line_clear(fa, fb, now_ms);
                };
                horizon_scan_out = g_push_clear.step_horizon_scan(true, bot_ent, pi_saved, hs_clear, g_push_clear_c);
                if (horizon_scan_out.look) {
                    attn_in.has_p7_horizon_scan = true;
                    attn_in.p7_pt = botattn::Vec3f{
                        horizon_scan_out.look_pt.x, horizon_scan_out.look_pt.y, horizon_scan_out.look_pt.z};
                }
            }
            g_attn_focus[bot_ent] = botattn::select_focus(attn_in);
            const auto& af = g_attn_focus[bot_ent];
            if (af.override_soft_look && af.has_look && !script_look &&
                (!lost.look || (g_foresight_on && fs_out.override_lost_look))) {
                in.look_mode = botbody::kLookModeOverrideSoft;
                in.look_pt = botbody::Vec3f{af.focus_pt.x, af.focus_pt.y, af.focus_pt.z};
                in.has_look_pt = true;
            }
        } else {
            g_attn_focus[bot_ent] = botattn::FocusOut{};
        }

        // Glance through a doorway it passes. After every other look (the script's, the
        // brain's, and the near-miss, hear and lost-sight looks) and before the corridor. It only sets a look.
        if (snap_ok && !off_suppress_look && beliefg::ready_for_ops()) {
            const int rctx = beliefg::g_belief.context_for_ent(bot_ent);
            if (rctx >= 0) {
                // Where the belief glue last placed each teammate, so there is no navmesh lookup for them. It is
                // cleared at spawn and death. A teammate without one is left out, so fewer rooms count as safe.
                std::array<std::uint8_t, static_cast<std::size_t>(botroom::kMaxBots)> mates{};
                std::size_t mate_n = 0u;
                for (int e = 0; e < botroom::kMaxBots; ++e) {
                    const auto& ms = eyesg::g_eyes.snap(e);
                    if (e == bot_ent || !ms.active || !ms.alive || beliefg::g_belief.context_for_ent(e) != rctx) {
                        continue;
                    }
                    const std::uint8_t mz = beliefg::g_last_obs_zone[static_cast<std::size_t>(e)];
                    if (mz < beliefg::g_belief.zone_count()) mates[mate_n++] = mz;
                }
                botroom::World w{};
                w.expected = beliefg::g_belief.expected_array(rctx);
                w.zones = beliefg::g_belief.zone_count();
                w.mates = mates.data();
                w.mate_count = mate_n;
                botroom::In ri{};
                ri.alive = in.alive;
                ri.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
                ri.has_target = in.has_target;
                ri.kill_tail = in.kill_tail_active;
                ri.strong_look = in.has_belief_preaim && in.belief_preaim_prob >= 0.30f;
                ri.look_free = in.look_mode == botbody::kLookModeAuto &&
                               (in.fire_policy & botbody::kFirePolicyHoldFireHands) == 0u &&
                               (in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u &&
                               !g_offhand_track[bot_ent].active;
                ri.sprinting = (in.pm_flags & 0x4000u) != 0u;
                ri.archetype = g_profiles[bot_ent].archetype_id;
                // Like observer_zone_of_ent(), but read-only. That one also refreshes g_last_obs_zone, which the belief
                // falls back to, so with the native brain off it would change the belief even with this switch off.
                const std::uint8_t zone_here = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);
                const std::uint8_t zone_last = beliefg::g_last_obs_zone[static_cast<std::size_t>(bot_ent)];
                ri.my_zone = (zone_here < w.zones) ? zone_here : ((zone_last < w.zones) ? zone_last : botroom::kNoZone);
                ri.origin = botroom::V3{in.origin.x, in.origin.y, in.origin.z};
                ri.vel = botroom::V3{in.velocity.x, in.velocity.y, in.velocity.z};
                ri.now_ms = now_ms;
                if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                    ri.style_enabled = true;
                    ri.style = g_style_v2[bot_ent].tact;
                    ri.habits_0_100 = g_profiles[bot_ent].skill_v32.habits;
                }
                const auto room_clear_of_wall = [&](const botroom::V3& p) {
                    return is_look_clear_of_wall(in.eye, botbody::Vec3f{p.x, p.y, p.z}, bot_ent);
                };
                botroom::V3 rp{};
                if (g_rooms.step(true, bot_ent, ri, btzg::g_btz, w, room_clear_of_wall, &rp, g_rooms_c)) {
                    in.look_mode = botbody::kLookModeOverrideSoft;
                    in.look_pt = botbody::Vec3f{rp.x, rp.y, rp.z};
                    in.has_look_pt = true;
                }
            }
        }

        // (VantageHoldState was already stepped above before AttentionFocus P2_VANTAGE_SILL.)

        // (Native Grenades, gated by bots_nade_tempo > 0):
        // Pre-evaluate live Frag throwback (ps+0x3c / cursor_hint_ent) and Frag/Semtex evasion before movement!
        bool want_throwback = false;
        botoffhand::ThrowbackOut tb_out{};
        bool evading_missile = false;
        botoffhand::MissileEvasionOut ev_out{};
        if ((g_native_offhand_on || g_missile_evasion_on) && g_nade_tempo > 0u && snap_ok && snap.alive &&
            ((in.special_flags &
              (botbody::kSpecialFlagUsingRemote | botbody::kSpecialFlagPlantDefuse | botbody::kSpecialFlagLastStand)) ==
             0u) &&
            !g_offhand_track[bot_ent].active) {
            if (g_live_missiles_ms != now_ms) {
                scan_live_missiles_50ms(now_ms);
            }
            if (g_live_missile_count > 0u) {
                const bool ff_on = ((in.special_flags & botbody::kSpecialFlagFriendlyFireOn) != 0u);
                OffhandTraceCtx mtctx{};
                mtctx.bot_ent = bot_ent;
                mtctx.bot_team = snap.team;
                mtctx.teambased = g_teambased;
                botoffhand::OffhandTraceCallbacks mtcb{};
                mtcb.point_trace = cb_offhand_point_trace;
                mtcb.user = &mtctx;

                // 1) Check Frag throwback first when bots_play_nade is ON and cursor_hint_ent signals live grenade.
                botoffhand::OffhandPlayerState tb_ps{};
                if (g_native_offhand_on && seh_read_offhand_ps(snap.cl_ptr, &tb_ps) &&
                    botoffhand::is_throwback_ready(tb_ps)) {
                    for (std::uint32_t mi = 0u; mi < g_live_missile_count; ++mi) {
                        const auto& cm = g_live_missiles[mi];
                        if (cm.info.ent_num != static_cast<int>(tb_ps.cursor_hint_ent)) continue;
                        botoffhand::ThrowbackIn tbin{};
                        tbin.bot_ent = bot_ent;
                        tbin.origin = botoffhand::Vec3f{in.origin.x, in.origin.y, in.origin.z};
                        tbin.eye = botoffhand::Vec3f{in.eye.x, in.eye.y, in.eye.z};
                        tbin.view_yaw = in.viewangles.y;
                        tbin.ps = tb_ps;
                        tbin.missile = cm.info;
                        tbin.missile.is_friendly = (g_teambased && cm.team > 0 && cm.team == snap.team);
                        if (in.has_target && !in.is_air) {
                            tbin.has_return_target = true;
                            tbin.return_target = botoffhand::Vec3f{in.target_pt.x, in.target_pt.y, in.target_pt.z};
                        }
                        tbin.friendly_fire_on = ff_on;
                        fill_offhand_allies(bot_ent, snap.team, tbin.allies, &tbin.ally_count);
                        if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                            tbin.style_enabled = true;
                            tbin.style = g_style_v2[bot_ent].offhand;
                            tbin.reflexes_0_100 = g_profiles[bot_ent].skill_v32.reflexes;
                            tbin.unfair_override = g_profiles[bot_ent].skill_v32.unfair_override;
                            tbin.roll_0_1 = event_roll_01(
                                static_cast<std::uint32_t>(bot_ent),
                                static_cast<std::uint32_t>(cm.info.ent_num),
                                static_cast<std::uint32_t>(g_spawn_seq[bot_ent]));
                        }
                        tb_out = botoffhand::evaluate_throwback(tbin, mtcb);
                        if (tb_out.should_throwback) {
                            want_throwback = true;
                        }
                        break;
                    }
                }

                // 2) If not throwing back, evaluate live Frag/Semtex evasion (runs even when bots_play_nade=0).
                if (g_missile_evasion_on && !want_throwback && ((in.pm_flags & 0xCu) == 0u) &&
                    snap.ground_entity != static_cast<std::int32_t>(botbody::kEntityNumNone)) {
                    botoffhand::LiveMissileInfo bot_missiles[botoffhand::kMaxLiveMissiles]{};
                    std::int32_t max_missile_age = 0;
                    for (std::uint32_t mi = 0u; mi < g_live_missile_count; ++mi) {
                        bot_missiles[mi] = g_live_missiles[mi].info;
                        bot_missiles[mi].is_friendly =
                            (g_teambased && g_live_missiles[mi].team > 0 && g_live_missiles[mi].team == snap.team);
                        const std::int32_t age = missile_age_for_ent(bot_missiles[mi].ent_num, now_ms);
                        if (age > max_missile_age) max_missile_age = age;
                    }
                    botoffhand::MissileEvasionIn evin{};
                    evin.bot_ent = bot_ent;
                    evin.origin = botoffhand::Vec3f{in.origin.x, in.origin.y, in.origin.z};
                    evin.eye = botoffhand::Vec3f{in.eye.x, in.eye.y, in.eye.z};
                    evin.view_pitch = in.viewangles.x;
                    evin.view_yaw = in.viewangles.y;
                    evin.friendly_fire_on = ff_on;
                    evin.missile_count = g_live_missile_count;
                    evin.missiles = bot_missiles;
                    if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                        evin.style_enabled = true;
                        evin.style = g_style_v2[bot_ent].offhand;
                        evin.reflexes_0_100 = g_profiles[bot_ent].skill_v32.reflexes;
                        evin.unfair_override = g_profiles[bot_ent].skill_v32.unfair_override;
                        evin.missile_age_ms = max_missile_age;
                    }
                    botoffhand::EvasionCallbacks ev_cb{};
                    ev_cb.is_walkable = cb_evasion_walkable;
                    ev_cb.user = &mtctx;
                    ev_out = botoffhand::evaluate_missile_evasion(evin, mtcb, ev_cb);
                    if (ev_out.should_evade && ev_out.found_safe_escape) {
                        evading_missile = true;
                        if (ev_out.threat_ent != g_last_evade_threat[bot_ent]) {
                            ++g_t2d_dodge_events;
                            g_last_evade_threat[bot_ent] = ev_out.threat_ent;
                        }
                    }
                }
            }
        }
        if (!evading_missile) {
            g_last_evade_threat[bot_ent] = -1;
        }

        // Native Corridor -> FastMoveSlot Stepper (strictly gated by g_native_corridor_on)
        bool corridor_ran = false;
        bool rc_active_now = false;
        bool quiet_pre_ads_out = false;
        std::uint32_t mover_goal_seq = 0u;  // cin.goal_seq that the mover ran on in this step (0 for a knife rush)
        botcorridor::OrderWhy corridor_order = botcorridor::OrderWhy::kNone;
        bool hold_crouch = false;  // crouch on arrival / crouch-plant asks for the crouch button
        bool hold_prone = false;   // fight-stance dropshot / open-field prone asks for standstill prone
        bool legs_at_spot = false;
        bool legs_near_cover_corner = false;
        bool link_active_now = false;
        bool corridor_crouch_busy = false;
        botcorridor::CorridorOut co{};
        if (g_native_corridor_on) {
            corridor_ran = true;
            botcorridor::CorridorIn cin{};
            cin.now_ms = now_ms;
            cin.alive = in.alive;
            cin.remote_or_dead = !in.alive || last_stand_now ||
                                 ((in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u);
            cin.corridor_enabled = g_native_corridor_on;
            goal.to_mover(cin, in.origin);
            cin.urgency_01 = urgency_01;
            cin.stance_pref = botarrive::walk_stance(g_arrival_crouch_on, stance_pref, g_ambush_prone_on);
            cin.pace_pref = pace_pref;
            cin.origin = in.origin;
            cin.velocity = in.velocity;
            cin.viewangles = in.viewangles;
            cin.pm_flags = in.pm_flags;
            cin.pm_time_ms = snap_ok ? snap.pm_time_ms : 0;
            cin.mantle_fix = g_mantle_fix_on;
            cin.hold_frozen_clock = true;
            cin.mover_memory = true;
            cin.drop_fix = true;
            cin.late_crouch = g_nav_late_crouch_on;
            cin.link_stance_fix = g_nav_late_crouch_on;
            // Not without a snapshot: then its team isn't known. It stays everybody, as before.
            if (snap_ok) cin.block_mask = block_mask_for(bot_ent, snap.team, ec, now_ms);
            cin.on_ground = snap_ok ? (snap.ground_entity != static_cast<std::int32_t>(botbody::kEntityNumNone)) : true;
            double cw = 190.0, cs = 285.0;
            if (read_client_speed_cap(bot_ent, &cw, &cs)) {
                cin.max_walk_speed = static_cast<float>(cw);
                cin.max_sprint_speed = static_cast<float>(cs);
            }
            cin.health = snap_ok ? snap.health : 100;
            cin.has_target = in.has_target && !lost.free_move && !oor_hold_fire_stalk;  // lost target or OOR stalk keeps moving
            cin.target_visible = in.has_target && in.target_visible && !oor_hold_fire_stalk;  // live LOS only
            cin.hold_fire_hands = ((in.fire_policy & botbody::kFirePolicyHoldFireHands) != 0u) ||
                                  (g_mantle_fix_on && g_offhand_track[bot_ent].active);
            cin.fm_tail_active = in.fm_tail_active;
            if (melee_rush) {
                cin.combat_strafe_yield = false;
                // Goal number 0: CorridorStepper tracks a moving target via >24 u replan
                goal.rush(cin, has_target_floor_pt ? target_floor_pt : in.target_pt, in.target_ent, in.clip_ammo,
                          snap_ok ? snap.stock_ammo : -1, in.is_riotshield);
                if (in.is_riotshield && g_last_state[bot_ent].want_crouch_advance) {
                    // Track 2D.2: Riot Shield crouch-advance under fire to cover feet!
                    cin.stance_pref = 1;  // crouch
                    cin.pace_pref = 0;    // walk (no sprint)
                } else {
                    cin.stance_pref = 0;  // stand
                    cin.pace_pref = 1;    // 1 = sprint (botnav_corridor.hpp:146)
                }
            } else {
                cin.combat_strafe_yield = true;
            }
            // Protect jump-peeker sprint near hot corners from ALL 4 sprint-killers
            // (brain_corner slow, lost.careful, ear_v2_sprint_drop, quiet_approach) when cooldown is ready.
            bool jumper_hot_corner_sprint = false;
            if (g_impromptu_jump_on && snap_ok && !in.has_target && !melee_charge && cin.goal_active == 1u &&
                !g_offhand_track[bot_ent].active && !in.is_riotshield && !in.is_launcher &&
                botpush::is_jump_peeker(g_profiles[bot_ent].archetype_id) &&
                g_jump.combat_peek_ready(bot_ent, now_ms)) {
                const bool style_ok = !(g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) ||
                                      (g_style_v2[bot_ent].legs.jumpshot_chance > 0.0f &&
                                       !g_style_v2[bot_ent].unc_calm_feet_active);
                const NextCorner& pnc = g_next_corner[bot_ent];
                if (style_ok && pnc.valid && pnc.level == polyg::pg_level && pnc.goal_seq == cin.goal_seq) {
                    const float cdx = pnc.point.x - in.origin.x;
                    const float cdy = pnc.point.y - in.origin.y;
                    const float d1_sq = cdx * cdx + cdy * cdy;
                    const bool hot_c = (in.belief_preaim_prob >= 0.20f) || push_clear_out.look ||
                                       g_push_clear_has_focus[bot_ent];
                    if (d1_sq <= 140.0f * 140.0f && hot_c) {
                        jumper_hot_corner_sprint = true;
                        if (cin.pace_pref == 2 && cin.stance_pref == 0) cin.pace_pref = 1;  // undo brain_corner slow
                    }
                }
            }
            // Infected: bypass ALL 6 pre-sight Body sprint-killers, quiet_approach, and Foresight
            // doorway pauses whenever (dry_melee_charger || melee_rush), even before spotting a survivor!
            botbody::BodyChargeGateIn cg_in{};
            cg_in.dry_melee_charger = dry_melee_charger;
            cg_in.has_target = in.has_target;
            cg_in.target_orient_only = in.target_orient_only;
            cg_in.is_riotshield = in.is_riotshield;
            cg_in.plant_defuse = (in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u;
            cg_in.is_shotgun = in.is_shotgun;
            cg_in.is_akimbo = in.is_akimbo;
            cg_in.policy_allow_ads = (in.fire_policy & botbody::kFirePolicyAllowAds) != 0u;
            cg_in.pace_pref = cin.pace_pref;
            cg_in.jumper_hot_corner_sprint = jumper_hot_corner_sprint;
            cg_in.lost_careful = lost.careful;
            cg_in.push_clear_careful = push_clear_out.careful;
            cg_in.hot_belief_pre_ads = hot_belief_pre_ads;
            cg_in.near_miss_drop_sprint = near_miss_drop_sprint;
            cg_in.foresight_on = g_foresight_on;
            cg_in.foresight_drop_sprint = fs_out.drop_sprint;
            cg_in.ear_v2_sprint_drop = ear_v2_sprint_drop;
            cg_in.evading_missile = evading_missile;
            cg_in.stuck_hazard = stuck_hazard;
            cg_in.fs_sandwich_isolate = fs_out.sandwich_isolate;
            cg_in.fs_readiness_pause = fs_out.readiness_pause;
            const botbody::BodyChargeGateOut cg_out = botbody::eval_body_charge_gates(cg_in);
            cin.pace_pref = cg_out.pace_pref;
            if (cg_out.ear_v2_dropped_sprint) {
                ++g_ear_v2_sprint_drops;
            }
            // Noise v2 (bots_quiet_approach=0): Sprint-Drop + ADS-Pie / S&D crouch-creep
            // applied STRICTLY AFTER botarrive::walk_stance() so bots_arrival_crouch never erases it!
            if (g_quiet_approach_on && snap_ok && cg_out.allow_quiet_approach) {
                const auto& qes = eyesg::g_eyes.snap(bot_ent);
                const botquiet::StepOut qout = eval_quiet_approach_step(
                    bot_ent, in, cin, snap.team, qes.active ? qes.perks0 : 0u,
                    in.is_riotshield || dry_melee_charger, now_ms);
                if (qout.active) {
                    const bool drop_sp = qout.drop_sprint && !jumper_hot_corner_sprint;
                    cin.pace_pref = botquiet::apply_pace(cin.pace_pref, drop_sp);
                    cin.stance_pref = botquiet::apply_after_walk_stance(cin.stance_pref, qout.stance);
                    quiet_pre_ads_out = qout.want_pre_ads;
                    if (quiet_pre_ads_out && !in.has_target && !in.kill_tail_active) {
                        attn_in.has_p5_quiet = true;
                        attn_in.p5_want_pre_ads = true;
                        const NextCorner& qnc = g_next_corner[bot_ent];
                        if (in.has_belief_preaim) {
                            attn_in.p5_quiet_pt = botattn::Vec3f{
                                in.belief_preaim_pt.x, in.belief_preaim_pt.y, in.belief_preaim_pt.z};
                        } else if (qnc.valid && qnc.level == polyg::pg_level && qnc.goal_seq == goal_seq) {
                            attn_in.p5_quiet_pt = botattn::Vec3f{qnc.point.x, qnc.point.y, qnc.point.z + 50.0f};
                        } else if (in.has_look_pt) {
                            attn_in.p5_quiet_pt = botattn::Vec3f{in.look_pt.x, in.look_pt.y, in.look_pt.z};
                        }
                        g_attn_focus[bot_ent] = botattn::select_focus(attn_in);
                        const auto& af_q = g_attn_focus[bot_ent];
                        if (af_q.override_soft_look && af_q.has_look && !script_look && !lost.look) {
                            in.look_mode = botbody::kLookModeOverrideSoft;
                            in.look_pt = botbody::Vec3f{af_q.focus_pt.x, af_q.focus_pt.y, af_q.focus_pt.z};
                            in.has_look_pt = true;
                        }
                    }
                }
            }

            // Pre-FightLegs ambush crouch persistence & standstill prone wake-up / at_spot evaluation.
            const bool ambush_hold_intent =
                (stuck_intent == static_cast<int>(botbrain::INTENT_HOLDOUT_PRIMARY) ||
                 stuck_intent == static_cast<int>(botbrain::INTENT_HOLDOUT_ROTATE) ||
                 stuck_intent == static_cast<int>(botbrain::INTENT_ANTICIPATE));
            float ambush_enemy_dist_u = 9999.0f;
            bool ambush_has_enemy_yaw = false;
            float ambush_enemy_yaw_deg = 0.0f;
            if (in.has_target) {
                if (has_target_floor_pt) {
                    const float tdx = target_floor_pt.x - in.origin.x;
                    const float tdy = target_floor_pt.y - in.origin.y;
                    const float td = std::sqrt(tdx * tdx + tdy * tdy);
                    ambush_enemy_dist_u = td;
                    if (td > 1.0f) {
                        ambush_has_enemy_yaw = true;
                        ambush_enemy_yaw_deg = std::atan2(tdy, tdx) * 57.2957795f;
                    }
                } else {
                    ambush_enemy_dist_u = std::sqrt(in.target_dist_sq > 0.0f ? in.target_dist_sq : 0.0f);
                }
            }
            const bool ambush_eyes_fresh = ec.has_tick && (now_ms - ec.tick_ms) <= 250;
            if (ambush_eyes_fresh) {
                const bool prone_hold_ref = g_ambush_prone.is_holding(bot_ent);
                const float ref_yaw = prone_hold_ref ? g_ambush_prone.watch_yaw_deg(bot_ent) : in.viewangles.y;
                float best_off_arc = ambush_has_enemy_yaw
                                         ? std::fabs(botarrive::wrap_angle_deg_180(ambush_enemy_yaw_deg - ref_yaw))
                                         : -1.0f;
                for (int k = 0; k < ec.res.count; ++k) {
                    const auto& ct = ec.res.contacts[k];
                    if ((ct.vis_flags & botnav::eyes::kVisVisible) == 0u) continue;
                    const float cdx = ct.last_seen_pos.x - in.origin.x;
                    const float cdy = ct.last_seen_pos.y - in.origin.y;
                    const float cd = std::sqrt(cdx * cdx + cdy * cdy);
                    if (cd < ambush_enemy_dist_u) ambush_enemy_dist_u = cd;
                    if (prone_hold_ref && cd > 1.0f) {
                        const float cyaw = std::atan2(cdy, cdx) * 57.2957795f;
                        const float coff = std::fabs(botarrive::wrap_angle_deg_180(cyaw - ref_yaw));
                        if (coff > best_off_arc) {
                            best_off_arc = coff;
                            ambush_has_enemy_yaw = true;
                            ambush_enemy_yaw_deg = cyaw;
                        }
                    }
                }
            }
            const bool ambush_has_watch = brain_has_look || in.has_look_pt;
            const botbody::Vec3f ambush_watch_pt = brain_has_look ? brain_look_pt : in.look_pt;
            float ambush_watch_dist_2d = 0.0f;
            float ambush_watch_yaw_deg = in.viewangles.y;
            if (ambush_has_watch) {
                const float wdx = ambush_watch_pt.x - in.origin.x;
                const float wdy = ambush_watch_pt.y - in.origin.y;
                ambush_watch_dist_2d = std::sqrt(wdx * wdx + wdy * wdy);
                if (ambush_watch_dist_2d > 1.0f) {
                    ambush_watch_yaw_deg = std::atan2(wdy, wdx) * 57.2957795f;
                }
            }
            bool ambush_prone_holding = false;
            bool ambush_crouch_keep_combat = false;
            {
                const std::uint32_t last_gs = g_last_state[bot_ent].goal_status;
                const bool arrived_prev =
                    (last_gs == botbody::kGoalStatusArrived) && (g_last_mover_goal_seq[bot_ent] == cin.goal_seq);
                const auto& prog_pre = fmglue::g_prog[bot_ent];
                const bool prog_live_pre = prog_pre.active && (now_ms - prog_pre.last_poll_ms) <= 500;
                const bool pre_busy = last_gs == botbody::kGoalStatusLinkActive || in.fm_tail_active ||
                                      prog_live_pre || ((in.pm_flags & 0xCu) != 0u) ||
                                      g_corridor.is_impromptu_air(bot_ent) || g_jump_track[bot_ent].active ||
                                      ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u);
                if (g_ambush_prone_on) {
                    botarrive::AmbushProneIn pi_pre{};
                    pi_pre.now_ms = now_ms;
                    pi_pre.alive = in.alive;
                    pi_pre.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
                    pi_pre.on_ground = cin.on_ground;
                    pi_pre.busy = pre_busy;
                    pi_pre.evading_hazard = evading_missile || stuck_hazard;
                    pi_pre.vantage_active = vantage_arrived_hold;
                    pi_pre.arrived = arrived_prev;
                    pi_pre.walking = false;
                    pi_pre.goal_stance = stance_pref;
                    pi_pre.goal_seq = cin.goal_seq;
                    pi_pre.has_watch = ambush_has_watch && (ambush_watch_dist_2d > 1.0f);
                    pi_pre.watch_dist_2d = ambush_watch_dist_2d;
                    pi_pre.watch_yaw_deg = ambush_watch_yaw_deg;
                    pi_pre.has_target = in.has_target;
                    pi_pre.target_visible = in.target_visible;
                    pi_pre.target_no_trace_ms = in.target_no_trace_ms;
                    pi_pre.nearest_enemy_dist_u = ambush_enemy_dist_u;
                    pi_pre.has_enemy_yaw = ambush_has_enemy_yaw;
                    pi_pre.enemy_yaw_deg = ambush_enemy_yaw_deg;
                    pi_pre.has_incoming_hit = g_has_last_dmg_yaw[bot_ent];
                    pi_pre.incoming_hit_ms = g_last_dmg_yaw_ms[bot_ent];
                    pi_pre.incoming_hit_yaw_deg = g_last_dmg_yaw_deg[bot_ent];
                    ambush_prone_holding = g_ambush_prone.check_pre_fight(g_ambush_prone_on, bot_ent, pi_pre);
                }
                const bool prone_downgraded_pre =
                    g_ambush_prone_on && (stance_pref == botarrive::kProne) &&
                    g_ambush_prone.is_downgraded(bot_ent, cin.goal_seq);
                const std::int32_t eff_stance_pre = prone_downgraded_pre ? botarrive::kCrouch : stance_pref;
                const bool crouch_keep_on = g_arrival_crouch_on || prone_downgraded_pre;
                botarrive::AmbushCrouchIn ac_pre{};
                ac_pre.now_ms = now_ms;
                ac_pre.alive = in.alive;
                ac_pre.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
                ac_pre.on_ground = cin.on_ground;
                ac_pre.busy = pre_busy;
                ac_pre.evading_hazard = evading_missile || stuck_hazard;
                ac_pre.vantage_active = vantage_arrived_hold;
                ac_pre.hold_intent = ambush_hold_intent;
                ac_pre.arrived = arrived_prev;
                ac_pre.goal_stance = eff_stance_pre;
                ac_pre.goal_seq = cin.goal_seq;
                ac_pre.has_target = in.has_target;
                ac_pre.enemy_dist_u = ambush_enemy_dist_u;
                ambush_crouch_keep_combat = g_ambush_crouch.eval(crouch_keep_on, bot_ent, ac_pre);
            }

            // Fight legs (permanent core ON): before the spacing rule, which needs
            // the final pace, and before the mover's step. A failed snapshot is skipped.
            botlegs::Out legs{};
            bool legs_arrived = false;
            if (snap_ok) {
                const long long legs_from = micros();
                botlegs::In li{};
                li.now_ms = now_ms;
                std::array<botlegs::V3, botlegs::kMaxBots> legs_mates{};
                LegsTrack& lt = g_legs_track[bot_ent];
                {
                    const std::uint64_t legs_seed = trace_brain_match_seed();
                    if (!g_legs_seeded || legs_seed != g_legs_seed) {
                        g_legs.seed(legs_seed);
                        g_legs_seed = legs_seed;
                        g_legs_seeded = true;
                    }
                    const std::uint32_t last = g_last_state[bot_ent].goal_status;  // the last step's
                    const bool arrived = last == botbody::kGoalStatusArrived;
                    li.alive = in.alive;
                    // A frozen bot (goal_active 2) too: no step may replace that stop, so a fight ends.
                    li.remote = cin.remote_or_dead || in.goal_active == 2u;
                    // What it never takes over. The stored program as in arrival crouch, read-only.
                    // exempt fight_legs' own 800 ms jump-shot air arc from !on_ground kProtLink!
                    const bool fight_jump_air = (now_ms >= lt.jumpshot_ms) && ((now_ms - lt.jumpshot_ms) <= 800);
                    const auto& prog = fmglue::g_prog[bot_ent];
                    if (last == botbody::kGoalStatusLinkActive || in.fm_tail_active ||
                        (prog.active && now_ms - prog.last_poll_ms <= 500) || g_corridor.is_impromptu_air(bot_ent) ||
                        g_jump_track[bot_ent].active || (!cin.on_ground && !fight_jump_air)) {
                        li.protected_bits |= botlegs::kProtLink;
                    }
                    // Instant stand-up aborts for active dropshot BEFORE fight_legs steps.
                    if (lt.dropshot_active) {
                        bool abort_drop = !g_fight_stance_on || !in.alive || evading_missile || !cin.on_ground ||
                                          ((in.pm_flags & (0x4u | 0x8u)) != 0u) ||
                                          (now_ms < lt.dropshot_start_ms) ||
                                          ((now_ms - lt.dropshot_start_ms) >= lt.dropshot_cap_ms) ||
                                          !in.has_target || (!in.target_visible && in.target_no_trace_ms > 350);
                        if (!abort_drop && has_target_floor_pt) {
                            const float tdx = target_floor_pt.x - in.origin.x;
                            const float tdy = target_floor_pt.y - in.origin.y;
                            const float td = std::sqrt(tdx * tdx + tdy * tdy);
                            if (td < 110.0f) {
                                abort_drop = true;
                            } else if (td > 1.0f) {
                                const float tyaw = std::atan2(tdy, tdx) * 57.2957795f;
                                if (std::fabs(fastmove::angle_clamp_180(tyaw - lt.dropshot_yaw)) > 65.0f) {
                                    abort_drop = true;
                                }
                            }
                        }
                        if (abort_drop) {
                            lt.dropshot_active = false;
                            lt.dropshot_end_ms = now_ms;
                        }
                    }
                    li.dropshot_active = lt.dropshot_active;
                    {
                        const bool is_off_la_live = wm_ptr ? wm_ptr->is_offensive_launcher : false;
                        const float la_safe = g_planner.config().launcher_safe_dist;
                        const bool la_vis_live = in.has_target && in.target_visible && !in.is_air;
                        const float la_dist_sq = (in.target_dist_sq > 0.0f)
                            ? in.target_dist_sq
                            : (has_target_floor_pt
                                ? ((target_floor_pt.x - in.origin.x) * (target_floor_pt.x - in.origin.x) +
                                   (target_floor_pt.y - in.origin.y) * (target_floor_pt.y - in.origin.y))
                                : 0.0f);
                        li.hold_launcher_settle = is_off_la_live && (in.clip_ammo > 0) && la_vis_live &&
                                                  !evading_missile && (la_dist_sq >= la_safe * la_safe);
                    }
                    if ((in.pm_flags & 0x8u) != 0u) li.protected_bits |= botlegs::kProtLadder;
                    if ((in.pm_flags & 0x4u) != 0u) li.protected_bits |= botlegs::kProtMantle;
                    if (melee_charge) li.protected_bits |= botlegs::kProtKnife;
                    if (in.is_riotshield) li.protected_bits |= botlegs::kProtShield;
                    if ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) {
                        li.protected_bits |= botlegs::kProtPlant;
                    }
                    // Also a bot that has to stand still near a pending grenade (goal_active 0 above): no step towards it.
                    if (g_offhand_track[bot_ent].active || cin.hold_fire_hands || stuck_hazard || evading_missile) {
                        li.protected_bits |= botlegs::kProtThrow;
                    }

                    // The target and where this bot's own eyes last saw it. Never where an enemy is now.
                    // Option B: while stalking an OOR target, let Corridor push cover-to-cover instead of sidestepping.
                    li.has_target = in.has_target && has_target_floor_pt && !oor_hold_fire_stalk;
                    li.visible = in.target_visible;
                    li.target_ent = in.target_ent;
                    li.no_trace_ms = in.target_no_trace_ms;
                    li.seen_at = botlegs::V3{target_floor_pt.x, target_floor_pt.y, target_floor_pt.z};
                    // Only for the target it already had: everybody can see a death in the kill feed. It also counts if
                    // the bot didn't see it (LIMIT).
                    if (lt.target_ent >= 0 && lt.target_ent < botlegs::kMaxBots) {
                        const auto& es = eyesg::g_eyes.snap(lt.target_ent);
                        li.enemy_died = !es.active || !es.alive || g_spawn_seq[lt.target_ent] != lt.target_seq;
                    }
                    lt.target_ent = li.has_target ? in.target_ent : -1;
                    lt.target_seq = in.target_spawn_seq;

                    li.origin = botlegs::V3{in.origin.x, in.origin.y, in.origin.z};
                    li.hit_ms = eyesg::g_last_dmg_ms[bot_ent];
                    const botlegs::Gun gun = legs_gun(wm_ptr, in.is_akimbo);
                    li.good_range_u = botlegs::good_range(gun);
                    // Only for a step's time limit. cin's walk speed already has the gun in it. 0.8 for sideways and 0.4
                    // less at full aim are rough (LIMIT): a lower speed only gives a step more time.
                    li.side_speed_u = cin.max_walk_speed * 0.8f * (1.0f - 0.4f * fastmove::clampf(in.ads_frac, 0.0f, 1.0f));
                    // ADS/stance-normalized stall brake inputs.
                    li.walk_speed_u = cin.max_walk_speed;
                    li.ads_frac = in.ads_frac;
                    li.stance = ((in.pm_flags & 0x1u) != 0u) ? 2u : (((in.pm_flags & 0x2u) != 0u) ? 1u : 0u);
                    li.gun = gun;

                    std::uint32_t spot_n = 0u;
                    bool fs_arrived_lc = false;
                    botfire::Phase fs_phase_lc = botfire::Phase::kAway;
                    const bool fs_active_lc = trace_brain_fire_spot_state(bot_ent, &fs_arrived_lc, &fs_phase_lc);
                    li.at_spot = arrived && trace_brain_fire_spot(bot_ent, &spot_n);  // hold cover has no reader yet
                    if (fs_active_lc) {
                        const float lc_vh = snap.eye.z - snap.origin.z;
                        const auto lc_ex = bottact::eval_low_cover_exec(
                            true, fs_active_lc, arrived || fs_arrived_lc, fs_phase_lc, lc_vh, now_ms);
                        if (lc_ex.at_spot_for_fight_legs) li.at_spot = true;
                    }
                    if (g_vantage_out[bot_ent].at_spot_for_fight_legs) {
                        li.at_spot = true;
                    }
                    // keep Corner Rat tucked low during opening 2.2 s crouched ambush (>= 110 u),
                    // and keep active standstill prone ambush pinned at_spot UNCONDITIONALLY (no 1.8 s timer!).
                    if (ambush_crouch_keep_combat || ambush_prone_holding) {
                        li.at_spot = true;
                    }
                    li.goal_open = cin.goal_active == 1u && !arrived;
                    li.urgent = li.goal_open && trace_brain_goal_is_urgent(bot_ent);
                    li.pushing = stuck_intent == static_cast<int>(botbrain::INTENT_BLOODLUST_PUSH) ||
                                 stuck_intent == static_cast<int>(botbrain::INTENT_BREACH_PUSH) ||
                                 (brain_nem_tier >= 2u && in.has_target && in.target_ent == brain_nem_ent);
                    li.path_failed = last == botbody::kGoalStatusBadPath;
                    li.link_next = lt.link_next;
                    const NextCorner& nc = g_next_corner[bot_ent];
                    if (nc.valid && nc.level == polyg::pg_level && nc.goal_seq == goal_seq) {
                        li.has_route = true;
                        li.route_to = botlegs::V3{nc.point.x, nc.point.y, nc.point.z};
                    }
                    // At any goal it has reached: the corridor says "arrived" until there is a new one.
                    // So over several fights, it could drift away from it.
                    if (arrived && cin.goal_active == 1u) {
                        li.anchored = true;
                        li.anchor = botlegs::V3{cin.goal_pos.x, cin.goal_pos.y, cin.goal_pos.z};
                        li.anchor_u = std::max(64.0f, cin.goal_radius);
                    }
                    if (g_teambased) {
                        for (int e = 0; e < botlegs::kMaxBots; ++e) {
                            const auto& ms = eyesg::g_eyes.snap(e);
                            if (e == bot_ent || !ms.active || !ms.alive || ms.team != snap.team) continue;
                            legs_mates[li.mate_n++] = botlegs::V3{ms.origin.x, ms.origin.y, ms.origin.z};
                        }
                        li.mates = legs_mates.data();
                    }
                    if (g_skill_sheet_on && g_profiles[bot_ent].has_style_v2) {
                        li.style_enabled = true;
                        li.style = g_style_v2[bot_ent].legs;
                        li.fight_stance_enabled = g_fight_stance_on;
                        li.stance_ready = in.has_target && in.target_visible && !in.target_orient_only;
                        li.clip_ammo = in.clip_ammo;
                        li.is_reloading = in.is_reloading;
                        li.weapon_ready = in.weapon_ready;
                        li.near_cover_corner = vantage_arrived_hold || li.at_spot;
                        li.has_cover_tuck = li.anchored;
                        li.cover_tuck_pos = li.anchor;
                        // Detect nearby cover corners (0..120 u, 0 raycasts) for pump cover hold and peek-a-boo.
                        // Runs regardless of weapon_ready so chambered and tucked pump bots both preserve near_cover_corner.
                        if (li.style.peek_pop_tuck_enabled && in.has_target) {
                            const float cur_tuck_d = li.has_cover_tuck
                                ? botlegs::flat_dist(li.origin, li.cover_tuck_pos)
                                : 0.0f;
                            if (!li.near_cover_corner || !li.has_cover_tuck || cur_tuck_d > 120.0f) {
                                const botbody::Vec3f enemy_ref = has_target_floor_pt ? target_floor_pt : in.target_pt;
                                botlegs::V3 cands[3]{};
                                std::size_t cand_n = 0u;
                                if (btzg::g_btz.loaded()) {
                                    const std::uint8_t my_z = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);
                                    if (const auto* zd = btzg::g_btz.zone(my_z)) {
                                        const int nc_z = (zd->cover_count <= 2u) ? static_cast<int>(zd->cover_count) : 2;
                                        for (int ci = 0; ci < nc_z && cand_n < 3u; ++ci) {
                                            cands[cand_n++] = botlegs::V3{
                                                zd->cover_pos[ci][0], zd->cover_pos[ci][1], zd->cover_pos[ci][2]};
                                        }
                                    }
                                }
                                const NextCorner& nc_t = g_next_corner[bot_ent];
                                if (nc_t.valid && nc_t.level == polyg::pg_level && nc_t.goal_seq == goal_seq &&
                                    cand_n < 3u) {
                                    cands[cand_n++] = botlegs::V3{nc_t.point.x, nc_t.point.y, nc_t.point.z};
                                }
                                const botlegs::CoverTuckPick pick = botlegs::pick_cover_tuck_candidate(
                                    li.origin, botlegs::V3{enemy_ref.x, enemy_ref.y, enemy_ref.z}, cands, cand_n, 120.0f);
                                if (pick.found) {
                                    li.near_cover_corner = true;
                                    li.has_cover_tuck = true;
                                    li.cover_tuck_pos = pick.pos;
                                }
                            }
                        }
                        li.firing_sustained = g_last_state[bot_ent].firing_now && in.target_trace_ms >= 350;
                    }
                    legs_at_spot = li.at_spot;
                    legs_near_cover_corner = li.near_cover_corner;
                    legs_arrived = arrived;
                }
                legs = g_legs.step(true, bot_ent, li, legs_floor_at,
                                   [](std::uint32_t a, std::uint32_t b) { return polyg::pg_poly.joined(a, b); }, g_legs_c);
                const long long legs_us = micros() - legs_from;
                g_legs_us += legs_us;
                if (legs_us > g_legs_us_worst) g_legs_us_worst = legs_us;
                botlegs::FightRow row{};
                if (g_legs.take_row(bot_ent, &row)) log_legs_fight(row);

                cin.replan_free = legs.gave_back;
                if (legs.no_sprint && cin.pace_pref == 1) cin.pace_pref = 2;
                if (legs.choice == botlegs::Choice::kAdvance) {
                    cin.combat_strafe_yield = false;  // it walks on
                    cin.bias = botcorridor::Vec3f{legs.bias.x, legs.bias.y, 0.0f};
                    cin.hold_links = !li.urgent;
                }
            }

            const bool is_infect_survivor = g_is_infect_gametype && snap_ok && (snap.team == 2);
            const bool spawn_rush_exempt = botstall::is_mate_detour_exempt(now_ms, g_round_live_start_ms, false);
            const bool mate_detour_exempt = botstall::is_mate_detour_exempt(now_ms, g_round_live_start_ms, is_infect_survivor);
            cin.mate_detour_exempt = mate_detour_exempt;

            // Go around a player in the way (permanent core ON): after fight legs
            // and before spacing and the mover's step.
            botaround::Out ga{};
            bool echelon_relax_gap = false;
            const bool foresight_door_pause = cg_out.foresight_door_pause;
            if (snap_ok) {
                const long long ga_from = micros();
                botaround::In gai{};
                std::array<botaround::Player, botaround::kMaxPlayers> ga_players{};
                {
                    gai.now_ms = now_ms;
                    gai.alive = in.alive;
                    gai.teambased = g_teambased;
                    gai.team = snap.team;
                    gai.origin = botlegs::V3{in.origin.x, in.origin.y, in.origin.z};
                    gai.ups = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
                    gai.has_vel = true;
                    gai.vx = in.velocity.x;
                    gai.vy = in.velocity.y;
                    const botcorridor::OrderWhy prev_ord = g_last_corridor_order[bot_ent];
                    gai.walk_ordered = (prev_ord == botcorridor::OrderWhy::kWalk ||
                                        prev_ord == botcorridor::OrderWhy::kWalkStraight ||
                                        prev_ord == botcorridor::OrderWhy::kSidestepBlock ||
                                        prev_ord == botcorridor::OrderWhy::kBias);
                    const std::uint32_t last = g_last_state[bot_ent].goal_status;
                    const auto& prog = fmglue::g_prog[bot_ent];
                    const bool prog_live = prog.active && now_ms - prog.last_poll_ms <= 500;
                    if (cin.has_target) gai.busy |= botaround::kFight;
                    if (legs.choice != botlegs::Choice::kNotMine) gai.busy |= botaround::kFightLegs;
                    if (last == botbody::kGoalStatusLinkActive || in.fm_tail_active || prog_live ||
                        g_corridor.is_impromptu_air(bot_ent) || g_jump_track[bot_ent].active || !cin.on_ground ||
                        (in.pm_flags & 0xCu) != 0u) {
                        gai.busy |= botaround::kLink;
                    }
                    if ((in.pm_flags & botcorridor::kPmFrozen) != 0u || in.goal_active == 2u) {
                        gai.busy |= botaround::kFrozen;
                    }
                    if (stuck_hazard || cin.goal_active != 1u) gai.busy |= botaround::kHeld;
                    if (g_offhand_track[bot_ent].active || cin.hold_fire_hands) gai.busy |= botaround::kThrow;
                    if ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) gai.busy |= botaround::kPlant;
                    if (prev_ord == botcorridor::OrderWhy::kBrake) gai.busy |= botaround::kBrake;
                    if (prev_ord == botcorridor::OrderWhy::kWaitRoute) gai.busy |= botaround::kPutOff;

                    const NextCorner& nc = g_next_corner[bot_ent];
                    if (nc.valid && nc.level == polyg::pg_level && nc.goal_seq == cin.goal_seq) {
                        gai.has_next = true;
                        gai.next = botlegs::V3{nc.point.x, nc.point.y, nc.point.z};
                        if (nc.has_beyond) {
                            gai.has_after = true;
                            gai.after = botlegs::V3{nc.beyond.x, nc.beyond.y, nc.beyond.z};
                        }
                    }
                    gai.goal = botlegs::V3{cin.goal_pos.x, cin.goal_pos.y, cin.goal_pos.z};
                    gai.goal_radius = cin.goal_radius;
                    gai.walk_ups = cin.max_walk_speed;

                    const bool eyes_fresh = ec.has_tick && (now_ms - ec.tick_ms) <= 250;
                    for (int e = 0; e < botaround::kMaxPlayers; ++e) {
                        if (e == bot_ent) continue;
                        const auto& ps = eyesg::g_eyes.snap(e);
                        if (!ps.active || !ps.alive) continue;
                        botaround::Player p{};
                        p.ent = e;
                        p.team = ps.team;
                        p.alive = true;
                        p.bot = (g_last_body_goal_ms[e] >= 0 && (now_ms - g_last_body_goal_ms[e]) <= 500);
                        const bool mate = g_teambased && snap.team != 0 && ps.team == snap.team;
                        if (mate) {
                            p.mate_at = botlegs::V3{ps.origin.x, ps.origin.y, ps.origin.z};
                            p.mate_ups = std::sqrt(ps.velocity.x * ps.velocity.x + ps.velocity.y * ps.velocity.y);
                            p.mate_vx = ps.velocity.x;
                            p.mate_vy = ps.velocity.y;
                        } else if (eyes_fresh) {
                            for (int k = 0; k < ec.res.count; ++k) {
                                const auto& ct = ec.res.contacts[k];
                                if (ct.entnum != e) continue;
                                const std::uint32_t vf = ct.vis_flags;
                                const bool vis = (vf & botnav::eyes::kVisVisible) != 0u &&
                                                 !((vf & botnav::eyes::kVisOrientOnly) != 0u &&
                                                   (vf & botnav::eyes::kVisFireReady) == 0u);
                                if (vis) {
                                    p.seen = true;
                                    p.seen_at = botlegs::V3{ct.last_seen_pos.x, ct.last_seen_pos.y, ct.last_seen_pos.z};
                                    p.seen_ups = std::sqrt(ct.last_seen_vel.x * ct.last_seen_vel.x +
                                                           ct.last_seen_vel.y * ct.last_seen_vel.y);
                                    p.seen_vx = ct.last_seen_vel.x;
                                    p.seen_vy = ct.last_seen_vel.y;
                                }
                                break;
                            }
                        }
                        ga_players[gai.player_n++] = p;
                    }
                    gai.players = ga_players.data();
                }
                ga = g_go_around.step(true, bot_ent, gai, legs_floor_at,
                                      [](std::uint32_t a, std::uint32_t b) { return polyg::pg_poly.joined(a, b); },
                                      g_go_around_c);
                // Proactive pre-contact teammate bend (full walk/sprint pace, no stop-and-go).
                const botaround::BendOut bend = g_go_around.proactive_bend(
                    true, bot_ent, ga.act, gai, legs_floor_at,
                    [](std::uint32_t a, std::uint32_t b) { return polyg::pg_poly.joined(a, b); });
                if (bend.active) {
                    cin.has_avoid_bend = true;
                    cin.avoid_bend_pt = botcorridor::Vec3f{bend.pt.x, bend.pt.y, bend.pt.z};
                    cin.avoid_bend_keep_route = bend.keep_route;
                }
                // Diagonal Off-Shoulder Echelon Stride (B1 only; 0 engine raycasts).
                {
                    bool is_wing = false;
                    float coh_mult = 1.0f;
                    trace_brain_echelon_info(bot_ent, now_ms, &is_wing, &coh_mult);
                    botechelon::Meta em{};
                    em.match_seed = trace_brain_match_seed();
                    em.habits_0_100 = (g_skill_sheet_on && g_profiles[bot_ent].use_sheet)
                                          ? g_profiles[bot_ent].skill_v32.habits
                                          : 50.0f;
                    em.cohesion_mult = coh_mult;
                    em.is_buddy_wingman = is_wing;
                    const botechelon::Out ech = g_echelon.step(
                        true, bot_ent, bend.active, ga.act, gai, em, legs_floor_at,
                        [](std::uint32_t a, std::uint32_t b) { return polyg::pg_poly.joined(a, b); },
                        g_echelon_c);
                    if (ech.active) {
                        cin.has_avoid_bend = true;
                        cin.avoid_bend_pt = botcorridor::Vec3f{ech.pt.x, ech.pt.y, ech.pt.z};
                        cin.avoid_bend_keep_route = ech.keep_route;
                        echelon_relax_gap = ech.relax_trade_gap;
                    }
                }
                const long long ga_us = micros() - ga_from;
                g_go_around_us += ga_us;
                if (ga_us > g_go_around_us_worst) g_go_around_us_worst = ga_us;
                if (ga.no_fit && polyg::pg_loaded) {
                    const auto pb = polyg::pg_poly.project(
                        botnav::poly::V3{ga.no_fit_at.x, ga.no_fit_at.y, ga.no_fit_at.z}, 24.0);
                    const auto pf = polyg::pg_poly.project(
                        botnav::poly::V3{in.origin.x, in.origin.y, in.origin.z}, 24.0);
                    if (pb.ok) {
                        const bool is_fresh = (g_no_fit_avoid[bot_ent].until_ms <= now_ms) ||
                                              (g_no_fit_avoid[bot_ent].area != pb.area);
                        // Same-area no_fit records a 3.5 s outgoing portal avoid in g_mate_detour!
                        if (pf.ok && pb.area == pf.area && !mate_detour_exempt &&
                            bot_ent >= 0 && bot_ent < polyg::kSlots) {
                            const auto sw = botstall::extract_stalled_walk_step(
                                polyg::pg_poly, polyg::pg_slot[bot_ent].route,
                                botnav::poly::V3{in.origin.x, in.origin.y, in.origin.z});
                            if (sw.ok) {
                                g_mate_detour.record_mate_detour(
                                    true, bot_ent, now_ms, true, true, true, mate_detour_exempt,
                                    sw.portal_idx, sw.to_area,
                                    polyg::pg_poly.f.portals.size(), polyg::pg_poly.f.areas.size());
                            }
                        }
                        const std::int32_t retrig_ms = is_fresh ? now_ms : g_no_fit_avoid[bot_ent].last_retrig_ms;
                        g_no_fit_avoid[bot_ent] = NoFitAvoid{pb.area, now_ms + 4000, retrig_ms};
                        if (is_fresh) cin.force_replan_free = true;
                    }
                }
                if (check_tact_covpath_midwalk_replan(bot_ent, in.origin, now_ms,
                                                      in.has_target || melee_charge || trace_brain_goal_is_urgent(bot_ent))) {
                    cin.force_replan_free = true;
                }
                cin.go_around_on = true;
                cin.go_around_walk = (ga.act == botaround::Act::kWalk);
                cin.go_around_no_fit = ga.no_fit || g_go_around.in_no_fit(bot_ent, now_ms);
                cin.pause_stuck_clock = ga.pause_clock || foresight_door_pause;
                if (ga.gave_back) cin.replan_free = true;
            }

            // Local mid-fight reload-cover reflex (bots_reload_cover, default 0): runs BEFORE g_corridor.step_bot
            // so pause_stuck_clock, 1-tick replan_free on exit, and gi.may_sprint protect reload movement cleanly.
            botrc::ReloadCoverOut rc_out{};
            bool rc_reloading_blocked = false;
            bool rc_shell_snap_cancel = false;
            if (g_reload_cover_on && snap_ok) {
                botrc::ReloadCoverIn rci{};
                rci.enabled = true;
                rci.now_ms = now_ms;
                rci.bot_ent = bot_ent;
                rci.archetype_id = g_profiles[bot_ent].archetype_id;
                rci.use_skill_sheet = g_skill_sheet_on && g_profiles[bot_ent].use_sheet;
                if (rci.use_skill_sheet && g_profiles[bot_ent].has_skill_v32) {
                    rci.unfair = g_profiles[bot_ent].skill_v32.unfair_override;
                    rci.habits = g_profiles[bot_ent].skill_v32.habits;
                    rci.game_sense = g_profiles[bot_ent].skill_v32.game_sense;
                }
                rci.walk_speed_u = cin.max_walk_speed;
                rci.origin = botrc::Vec3f{in.origin.x, in.origin.y, in.origin.z};
                rci.on_ground = cin.on_ground;
                rci.anchored = legs_arrived && cin.goal_active == 1u;

                const auto& prog_rc = fmglue::g_prog[bot_ent];
                const bool prog_rc_live = prog_rc.active && (now_ms - prog_rc.last_poll_ms) <= 500;
                const bool rc_link_busy =
                    (g_last_state[bot_ent].goal_status == botbody::kGoalStatusLinkActive) ||
                    in.fm_tail_active || prog_rc_live ||
                    g_corridor.is_impromptu_air(bot_ent) || g_jump_track[bot_ent].active ||
                    !cin.on_ground || ((in.pm_flags & 0xCu) != 0u);
                const float tgt_d_rc = (in.has_target && in.target_dist_sq > 0.0f)
                    ? std::sqrt(in.target_dist_sq) : 9999.0f;
                rci.pending_swap.want_secondary_swap = g_last_state[bot_ent].want_secondary_swap;
                rci.pending_swap.weapon_state_r = snap.weapon_state_r;
                rci.pending_swap.clip_ammo = snap.clip_ammo;
                rci.pending_swap.has_target = in.has_target;
                rci.pending_swap.target_visible = in.target_visible;
                rci.pending_swap.target_dist_u = tgt_d_rc;
                if (!last_stand_now && !in.is_c4death && snap.clip_ammo <= 0 && in.has_target && in.target_visible &&
                    tgt_d_rc <= botrc::kPendingSwapMaxDistU) {
                    rci.pending_swap.has_viable_secondary =
                        seh_has_viable_secondary(snap.cl_ptr, snap.weapon_id, g_bot_gun_window_range[bot_ent]);
                }
                const auto& lt_pre = g_legs_track[bot_ent];
                rci.hard_veto =
                    !in.alive || last_stand_now || ((in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u) ||
                    (in.goal_active == 2u) || rc_link_busy || evading_missile || stuck_hazard ||
                    ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) ||
                    g_offhand_track[bot_ent].active || in.is_riotshield ||
                    trace_brain_goal_is_urgent(bot_ent) || vantage_arrived_hold || legs_at_spot ||
                    lt_pre.dropshot_active || (lt_pre.open_field.mode != botopen::OpenFieldMode::kNone) ||
                    ((in.pm_flags & 0x1u) != 0u);

                if (in.has_target && in.target_visible) {
                    const botbody::Vec3f tp = has_target_floor_pt ? target_floor_pt : in.target_pt;
                    rci.has_threat = true;
                    rci.has_threat_origin_3d = true;
                    rci.threat_origin = botrc::Vec3f{tp.x, tp.y, tp.z};
                } else if (in.has_target && in.target_no_trace_ms > 0 && in.target_no_trace_ms <= 2500) {
                    const botbody::Vec3f tp = has_target_floor_pt ? target_floor_pt : in.target_pt;
                    rci.has_threat = true;
                    rci.has_threat_origin_3d = true;
                    rci.threat_origin = botrc::Vec3f{tp.x, tp.y, tp.z};
                } else if (g_has_last_dmg_yaw[bot_ent] &&
                           (now_ms - g_last_dmg_yaw_ms[bot_ent]) >= 0 &&
                           (now_ms - g_last_dmg_yaw_ms[bot_ent]) <= 2000) {
                    rci.has_threat = true;
                    rci.has_threat_origin_3d = false;
                    rci.threat_yaw_deg = g_last_dmg_yaw_deg[bot_ent];
                }

                rci.rt.weapon_state_r = snap.weapon_state_r;
                rci.rt.weapon_state_l = snap.weapon_state_l;
                rci.rt.weapon_time_r = snap.weapon_time_r;
                rci.rt.weapon_time_l = snap.weapon_time_l;
                rci.rt.weapon_flags = snap.weapon_flags;
                rci.rt.is_akimbo = in.is_akimbo;
                rci.rt.is_shell_reload = (wm_ptr && wm_ptr->valid)
                    ? (wm_ptr->segmented_reload || wm_ptr->is_shell_reload) : in.is_shell_reload;
                rci.rt.can_shell_snap_cancel =
                    g_profiles[bot_ent].use_sheet && g_profiles[bot_ent].has_style_v2 &&
                    g_profiles[bot_ent].style_v2.shell_topup_snap_cancel;
                rci.rt.target_visible = in.has_target && in.target_visible;
                rci.rt.clip_ammo = snap.clip_ammo;
                rci.rt.clip_ammo_r = snap.clip_ammo_r;
                rci.rt.clip_ammo_l = snap.clip_ammo_l;
                rci.rt.clip_size = (wm_ptr && wm_ptr->valid) ? wm_ptr->clip_size : 0;
                rci.rt.stock_ammo = snap.stock_ammo;
                if (wm_ptr && wm_ptr->valid) {
                    rci.rt.reload_ms = wm_ptr->reload_ms;
                    rci.rt.empty_reload_ms = wm_ptr->empty_reload_ms;
                    rci.rt.reload_start_ms = wm_ptr->reload_start_ms;
                    rci.rt.reload_end_ms = wm_ptr->reload_end_ms;
                    rci.rt.dual_reload_ms = wm_ptr->dual_reload_ms;
                    rci.rt.dual_empty_reload_ms = wm_ptr->dual_empty_reload_ms;
                    rci.rt.dual_reload_start_ms = wm_ptr->dual_reload_start_ms;
                    rci.rt.dual_reload_end_ms = wm_ptr->dual_reload_end_ms;
                    rci.rt.can_fast_reload = wm_ptr->can_fast_reload;
                }
                rci.rt.has_soh = (snap.perks0 & 0x2u) != 0u;
                rci.rt.perk_weap_reload_mult = seh_read_perk_reload_mult();

                std::array<botrc::CoverCand, botrc::kMaxCoverCands> rc_cands{};
                std::size_t rc_cand_n = 0u;
                std::array<botrc::Vec3f, botrc::kMaxMates> rc_mates{};
                std::size_t rc_mate_n = 0u;

                if (rci.has_threat && !rci.hard_veto && !botrc::is_pending_secondary_swap_veto(rci.pending_swap) &&
                    !rci.anchored && g_reload_cover[bot_ent].mode == botrc::ReloadCoverMode::kNone) {
                    const std::uint8_t my_z = beliefg::zone_of_pos(in.origin.x, in.origin.y, in.origin.z);
                    if (btc1g::g_btc1.loaded() && my_z != botnav::btz::kNoZone) {
                        const std::size_t lc_n = btc1g::g_btc1.zone_low_cover_count(my_z);
                        const botbtc1::LowCoverSpot* lc_d = btc1g::g_btc1.zone_low_cover_data(my_z);
                        if (lc_d && lc_n > 0u) {
                            int best_i[2] = {-1, -1};
                            float best_d[2] = {1e9f, 1e9f};
                            const float yaw_r = rci.threat_yaw_deg * 0.01745329252f;
                            const std::uint8_t yaw_sec_bit = botrc::sector_bit_8(std::cos(yaw_r), std::sin(yaw_r));
                            for (std::size_t li_idx = 0u; li_idx < lc_n; ++li_idx) {
                                const auto& sp = lc_d[li_idx];
                                if (std::fabs(sp.pos.z - in.origin.z) > botrc::kMaxCandDzU) continue;
                                const float sdx = sp.pos.x - in.origin.x;
                                const float sdy = sp.pos.y - in.origin.y;
                                const float sd = std::sqrt(sdx * sdx + sdy * sdy);
                                if (sd < botrc::kMinCandDistU || sd > 240.0f) continue;
                                const std::uint8_t sec_bit = rci.has_threat_origin_3d
                                    ? botrc::sector_bit_8(rci.threat_origin.x - sp.pos.x, rci.threat_origin.y - sp.pos.y)
                                    : yaw_sec_bit;
                                if ((sp.cover_mask_8 & sec_bit) == 0u) continue;
                                if (sd < best_d[0]) {
                                    best_d[1] = best_d[0];
                                    best_i[1] = best_i[0];
                                    best_d[0] = sd;
                                    best_i[0] = static_cast<int>(li_idx);
                                } else if (sd < best_d[1]) {
                                    best_d[1] = sd;
                                    best_i[1] = static_cast<int>(li_idx);
                                }
                            }
                            for (int bi = 0; bi < 2; ++bi) {
                                if (best_i[bi] >= 0 && rc_cand_n < botrc::kMaxCoverCands) {
                                    const auto& sp = lc_d[static_cast<std::size_t>(best_i[bi])];
                                    rc_cands[rc_cand_n++] = botrc::CoverCand{
                                        botrc::Vec3f{sp.pos.x, sp.pos.y, sp.pos.z}, true, false};
                                }
                            }
                        }
                    }
                    if (rci.has_threat_origin_3d) {
                        if (btzg::g_btz.loaded() && my_z != botnav::btz::kNoZone) {
                            if (const auto* zd = btzg::g_btz.zone(my_z)) {
                                const int nc_z = (zd->cover_count <= 2u) ? static_cast<int>(zd->cover_count) : 2;
                                for (int ci = 0; ci < nc_z && rc_cand_n < botrc::kMaxCoverCands; ++ci) {
                                    rc_cands[rc_cand_n++] = botrc::CoverCand{
                                        botrc::Vec3f{zd->cover_pos[ci][0], zd->cover_pos[ci][1], zd->cover_pos[ci][2]},
                                        false, true};
                                }
                            }
                        }
                        const NextCorner& nc_rc = g_next_corner[bot_ent];
                        if (nc_rc.valid && nc_rc.level == polyg::pg_level && nc_rc.goal_seq == goal_seq &&
                            rc_cand_n < botrc::kMaxCoverCands) {
                            rc_cands[rc_cand_n++] = botrc::CoverCand{
                                botrc::Vec3f{nc_rc.point.x, nc_rc.point.y, nc_rc.point.z}, false, true};
                        }
                    }
                    if (g_teambased) {
                        for (int e = 0; e < static_cast<int>(botrc::kMaxMates); ++e) {
                            if (e == bot_ent) continue;
                            const auto& ms = eyesg::g_eyes.snap(e);
                            if (!ms.active || !ms.alive || ms.team != snap.team) continue;
                            rc_mates[rc_mate_n++] = botrc::Vec3f{ms.origin.x, ms.origin.y, ms.origin.z};
                        }
                    }
                }
                rci.cands = rc_cands.data();
                rci.cand_count = rc_cand_n;
                rci.mates = rc_mates.data();
                rci.mate_count = rc_mate_n;

                auto check_nav_floor_ray_z = [&](float dir_x, float dir_y, float step_u, float max_u,
                                                 float* out_z) -> bool {
                    if (!polyg::pg_loaded) return false;
                    const botlegs::Floor f0 = legs_floor_at(botlegs::V3{in.origin.x, in.origin.y, in.origin.z});
                    if (!f0.ok) return false;
                    botlegs::Floor prev = f0;
                    for (float d = step_u; d <= max_u + 0.01f; d += step_u) {
                        const botlegs::Floor fn = legs_floor_at(
                            botlegs::V3{in.origin.x + dir_x * d, in.origin.y + dir_y * d, prev.z});
                        if (!fn.ok || std::fabs(fn.z - prev.z) > botlegs::kRiseU) return false;
                        if (fn.area != prev.area && !polyg::pg_poly.joined(prev.area, fn.area)) return false;
                        prev = fn;
                    }
                    if (out_z) *out_z = prev.z;
                    return true;
                };
                auto check_rc_los_clear = [&](const botrc::Vec3f& a, const botrc::Vec3f& b) -> bool {
                    const float fa[3] = {a.x, a.y, a.z};
                    const float fb[3] = {b.x, b.y, b.z};
                    return trace_sight_line_clear(fa, fb, now_ms);
                };

                rc_out = botrc::step_reload_cover(g_reload_cover[bot_ent], rci,
                                                  check_nav_floor_ray_z, check_rc_los_clear);
                rc_reloading_blocked = rc_out.reloading_blocked;
                rc_shell_snap_cancel = rc_out.shell_snap_cancel_yield;
                if (rc_out.counted_tuck) ++g_rc_tucks;
                if (rc_out.counted_back) ++g_rc_backs;
                if (rc_out.counted_duck) ++g_rc_ducks;
                if (rc_out.soh_skipped) ++g_rc_soh_skips;
                if (rc_out.active) {
                    rc_active_now = true;
                    cin.pause_stuck_clock = true;
                    cin.combat_strafe_yield = true;
                    cin.bias = botcorridor::Vec3f{};
                    cin.hold_links = true;
                    cin.go_around_walk = true;
                    if (cin.pace_pref == 1) cin.pace_pref = 2;
                }
                if (rc_out.replan_free_on_exit) {
                    cin.replan_free = true;
                }
            }

            // Spacing on a shared route (permanent core ON): after the pace is final,
            // before the mover's step. A failed snapshot is skipped.
            botgap::Out gap{};
            if (snap_ok) {
                const std::uint64_t seed = trace_brain_match_seed();
                if (!g_gap_seeded || seed != g_gap_seed) {
                    g_gap.seed(seed);
                    g_gap_seed = seed;
                    g_gap_seeded = true;
                }
                const std::uint32_t last = g_last_state[bot_ent].goal_status;  // the last step's
                const bool plant = (in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u;
                const float gdx = cin.goal_pos.x - in.origin.x;
                const float gdy = cin.goal_pos.y - in.origin.y;
                const bool far_off = gdx * gdx + gdy * gdy > 96.0f * 96.0f;    // the mover's own limit for a sprint
                const bool stand = cin.stance_pref == 0;
                botgap::In gi{};
                gi.now_ms = now_ms;
                gi.alive = in.alive;
                gi.teambased = beliefg::g_belief.teambased();
                gi.team = eyesg::g_eyes.snap(bot_ent).team;
                gi.pos = botgap::V3{in.origin.x, in.origin.y, in.origin.z};
                gi.speed = std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
                gi.moving = cin.goal_active == 1u &&
                            (last == botbody::kGoalStatusMoving || last == botbody::kGoalStatusLinkActive);
                gi.walking = gi.moving && last == botbody::kGoalStatusMoving && cin.on_ground &&
                             (in.pm_flags & 0xCu) == 0u && !in.fm_tail_active && !plant;  // no mantle, ladder or program
                gi.sees_enemy = in.has_target && in.target_visible;
                gi.urgent = melee_charge || trace_brain_goal_is_urgent(bot_ent);
                gi.health = snap.health;
                gi.run_speed = cin.max_walk_speed;
                gi.sprint_speed = cin.max_sprint_speed;
                gi.would_sprint = stand && cin.pace_pref == 1 && far_off && !cin.has_target;
                const auto attn_w = g_attn_focus[bot_ent].winner;
                const bool hot_attn_no_sprint =
                    !melee_charge &&
                    (attn_w == botattn::Priority::kP0DamageTurn ||
                     attn_w == botattn::Priority::kP1EarCue ||
                     attn_w == botattn::Priority::kP2VantageSill ||
                     attn_w == botattn::Priority::kP3TacticalHold ||
                     attn_w == botattn::Priority::kP4PushClearCorner ||
                     attn_w == botattn::Priority::kP5BeliefOrQuietPreaim);
                const bool want_pre_ads_now =
                    !melee_charge && weap_allows_ads_now &&
                    (g_attn_focus[bot_ent].pre_ads || off_pre_ads || (!g_foresight_on && ear_v2_pre_ads) ||
                     quiet_pre_ads_out || push_clear_out.pre_ads);
                gi.may_sprint = stand && (cin.pace_pref == 0 || cin.pace_pref == 1) && far_off && !plant &&
                                !in.has_target && !cin.has_target && !in.is_reloading && !cin.hold_fire_hands &&
                                !(g_reload_cover_on && (rc_reloading_blocked || rc_out.active)) &&
                                !g_offhand_track[bot_ent].active &&
                                !want_pre_ads_now && !hot_attn_no_sprint &&
                                !(g_foresight_on && !melee_charge && (fs_out.drop_sprint || foresight_door_pause)) &&
                                !(!melee_charge && in.has_belief_preaim && in.belief_preaim_prob >= 0.26f);
                gi.chance = trace_brain_trade_gap_chance(bot_ent, gi.team);
                g_gap.set_echelon_offset(bot_ent, echelon_relax_gap);
                if (gi.moving) {
                    ++g_gap_may_all;
                    if (gi.may_sprint) ++g_gap_may_yes;
                }
                const long long tg = micros();
                gap = g_gap.step(true, bot_ent, gi, g_gap_c);
                const long long gap_us = micros() - tg;
                if (ga.act == botaround::Act::kNone) {
                    if (gap.sprint) cin.pace_pref = 1;
                    if (gap.slow && cin.pace_pref == 1) cin.pace_pref = 0;
                }
                g_gap_us += gap_us;
                if (gap_us > g_gap_us_worst) g_gap_us_worst = gap_us;
            }

            CorridorCallCtx cctx{};
            cctx.now_ms = now_ms;
            cctx.health = cin.health;
            cctx.team = snap_ok ? snap.team : 0;
            cctx.on_ground = cin.on_ground;
            cctx.on_ladder = (cin.pm_flags & 0x8u) != 0u;
            cctx.wedged_off_ground =
                !cin.on_ground && std::fabs(cin.velocity.z) <= botstall::kWedgedMaxAbsVzUps &&
                g_corridor.stuck_elapsed_ms(bot_ent, now_ms) >= botcorridor::kOffGroundWedgeReplanMs &&
                !g_corridor.is_impromptu_air(bot_ent);
            cctx.mate_detour_exempt = mate_detour_exempt;
            cctx.goal_seq = cin.goal_seq;
            cctx.in_fight = in.has_target;
            if (in.alive) ++g_opps_c.alive_steps;

            botcorridor::CorridorCallbacks ccb{};
            // The stuck log. A failed snapshot is skipped, so it can't read as a death.
            const bool stuck_on = stuckg::g_log.on() && snap_ok;
            ccb.plan_route = stuck_on ? cb_corridor_plan_route_logged : cb_corridor_plan_route;
            ccb.query_next = stuck_on ? cb_corridor_query_next_logged : cb_corridor_query_next;
            // The bot black box: only for living bots, and never without a snapshot.
            const bool box_on = boxg::on() && snap_ok && in.alive;
            if (box_on) {
                cctx.box = true;
                cctx.stuck = stuck_on;
                ccb.plan_route = cb_corridor_plan_route_boxed;
                ccb.query_next = cb_corridor_query_next_boxed;
            }
            ccb.is_glass_broken = cb_corridor_is_glass_broken;
            ccb.bpr_try_arm = cb_corridor_bpr_try_arm;
            ccb.bpr_poll = cb_corridor_bpr_poll;
            ccb.bpr_abort = cb_corridor_bpr_abort;
            ccb.is_point_walkable = cb_corridor_is_point_walkable;
            ccb.query_point_stance = cb_corridor_query_point_stance;
            ccb.user = &cctx;

            botstuck::Counts stuck_before{};
            if (stuck_on) {
                const long long t_stuck = micros();
                stuckg::g_log.lobby(now_ms, trace_brain_chemistry(), trace_brain_match_seed());
                stuckg::g_log.begin_step(bot_ent, now_ms, g_spawn_seq[bot_ent], in.alive, snap.team,
                                         botstuck::V3{in.origin.x, in.origin.y, in.origin.z});
                stuck_before = botstuck::counts_of(g_corridor.stats());
                stuckg::add_time(micros() - t_stuck);
            }

            // Impromptu Jump-Arc: evaluate & arm PHASE_IMPROMPTU_AIR
            // BEFORE CorridorStepper so frame 1 launches cleanly with weapon up (and never collides with goal_seq reset).
            const bool was_imp_air = g_corridor.is_impromptu_air(bot_ent);
            if (!was_imp_air && g_impromptu_jump_on && !melee_charge &&
                !(g_reload_cover_on && (rc_reloading_blocked || rc_out.active)) &&
                g_last_goal_seq[bot_ent] == goal_seq &&
                g_last_state[bot_ent].goal_status == botbody::kGoalStatusMoving) {
                try_evaluate_impromptu_jump(bot_ent, now_ms, snap, in, cin);
            }

            if (box_on) {
                boxg::life(bot_ent, g_spawn_seq[bot_ent], snap.team, botbox::V3{in.origin.x, in.origin.y, in.origin.z});
                boxg::decision(bot_ent);
                boxg::goal(bot_ent, cin, goal.who(), goal.rule(), goal.facts());
            }
            co = g_corridor.step_bot(bot_ent, cin, ccb);
            mover_goal_seq = cin.goal_seq;
            corridor_order = g_corridor.trace(bot_ent).order;
            {
                const auto& nc = g_next_corner[bot_ent];
                const bool is_walk_step = nc.valid && nc.level == polyg::pg_level && nc.goal_seq == cin.goal_seq;
                const bool base_state_ok = snap_ok && in.alive && !last_stand_now && !in.has_target && !cin.has_target && !cin.hold_links &&
                                           !melee_rush &&
                                           (in.pm_flags & (botcorridor::kPmFrozen | 0xCu)) == 0u &&
                                           in.goal_active == 1u &&
                                           (in.special_flags & botbody::kSpecialFlagPlantDefuse) == 0u;
                const bool state_ok = base_state_ok && cin.on_ground;
                const std::int32_t stuck_ms = g_corridor.stuck_elapsed_ms(bot_ent, now_ms);
                const botbody::InfectMateBlockPolicy mbp_step = botbody::eval_infect_mate_block_policy(
                    spawn_rush_exempt, is_infect_survivor, co.goal_status == botbody::kGoalStatusArrived);
                const bool need_mate_scan =
                    (corridor_order == botcorridor::OrderWhy::kWaitReplanStall) ||
                    (mbp_step.allow_forward_scan_and_signal && state_ok &&
                     (cctx.occupied_land_mate_ent >= 0 || stuck_ms >= 500 ||
                      corridor_order == botcorridor::OrderWhy::kWaitReplanJam));
                std::array<botstall::MateSnap, botstall::kMaxBots> mates{};
                std::size_t mate_n = 0u;
                if (need_mate_scan && g_teambased && snap_ok && snap.team != 0) {
                    mate_n = gather_living_mates(bot_ent, snap.team, mates);
                }
                const botstall::Vec3f bot_o{in.origin.x, in.origin.y, in.origin.z};
                const botstall::Vec3f nxt_o{nc.point.x, nc.point.y, nc.point.z};
                const botstall::Vec3f goal_o{cin.goal_pos.x, cin.goal_pos.y, cin.goal_pos.z};

                // Update per-slot teammate-block signal for Brain (including moving Infected
                // survivors jammed on stairs/catwalks, while arrived holders & spawn-rush remain cleared).
                if (!mbp_step.allow_forward_scan_and_signal || !state_ok) {
                    g_mate_block[bot_ent] = MateBlockSlot{};
                } else if (ga.goal_occupied && ga.goal_occupied_ent >= 0) {
                    // immediate tight-goal occupied handoff before stuck_ms >= 500 gate!
                    auto& mb = g_mate_block[bot_ent];
                    if (!mb.active || mb.blocker_ent != ga.goal_occupied_ent || (now_ms - mb.last_ms) > 600) {
                        mb.start_ms = now_ms - botaround::kStillMs;
                    }
                    mb.active = true;
                    mb.at_goal = true;
                    mb.occupied_landing = false;
                    mb.blocker_ent = ga.goal_occupied_ent;
                    mb.last_ms = now_ms;
                    mb.my_pos = in.origin;
                } else if (cctx.occupied_land_mate_ent >= 0) {
                    const float ldx = cctx.occupied_land_pos.x - cin.goal_pos.x;
                    const float ldy = cctx.occupied_land_pos.y - cin.goal_pos.y;
                    const float ldz = std::fabs(cctx.occupied_land_pos.z - cin.goal_pos.z);
                    const float lr = (cin.goal_radius + 64.0f > 96.0f) ? (cin.goal_radius + 64.0f) : 96.0f;
                    const bool land_at_goal = (ldx * ldx + ldy * ldy <= lr * lr) && (ldz <= 64.0f);
                    auto& mb = g_mate_block[bot_ent];
                    if (!mb.active || mb.blocker_ent != cctx.occupied_land_mate_ent || (now_ms - mb.last_ms) > 600) {
                        mb.start_ms = now_ms;
                    }
                    mb.active = true;
                    mb.at_goal = land_at_goal;
                    mb.occupied_landing = true;
                    mb.blocker_ent = cctx.occupied_land_mate_ent;
                    mb.last_ms = now_ms;
                    mb.my_pos = in.origin;
                } else if (need_mate_scan && mate_n > 0u) {
                    const botstall::MateBlockMatch mm = botstall::find_stationary_teammate_blocker(
                        bot_o, is_walk_step, nxt_o, true, goal_o, cin.goal_radius, mates.data(), mate_n);
                    if (mm.found && mm.blocker_ent >= 0) {
                        auto& mb = g_mate_block[bot_ent];
                        if (!mb.active || mb.blocker_ent != mm.blocker_ent || (now_ms - mb.last_ms) > 600) {
                            const std::int32_t seed_ms =
                                (corridor_order == botcorridor::OrderWhy::kWaitReplanStall)
                                    ? botcorridor::kStuckReplanMs
                                    : stuck_ms;
                            mb.start_ms = now_ms - seed_ms;
                        }
                        mb.active = true;
                        mb.at_goal = mm.at_goal;
                        mb.occupied_landing = false;
                        mb.blocker_ent = mm.blocker_ent;
                        mb.last_ms = now_ms;
                        mb.my_pos = in.origin;
                    } else if (stuck_ms < 250) {
                        g_mate_block[bot_ent] = MateBlockSlot{};
                    }
                } else if (stuck_ms < 250) {
                    g_mate_block[bot_ent] = MateBlockSlot{};
                }

                // Walk-Stall (20 s geometry table) + W4 strictly separate Mate-Detour (3.5 s teammate table)
                if (corridor_order == botcorridor::OrderWhy::kWaitReplanStall &&
                    polyg::pg_loaded && bot_ent >= 0 && bot_ent < polyg::kSlots) {
                    std::array<botstall::Vec3f, botstall::kMaxBots> mate_pts{};
                    for (std::size_t mi = 0u; mi < mate_n; ++mi) mate_pts[mi] = mates[mi].origin;
                    const bool mate_blocked = botstall::has_teammate_blocker(
                        bot_o, is_walk_step, nxt_o, mate_pts.data(), mate_n);
                    const botstall::StalledWalkStep sw =
                        is_walk_step
                            ? botstall::extract_stalled_walk_step(
                                  polyg::pg_poly, polyg::pg_slot[bot_ent].route,
                                  botnav::poly::V3{in.origin.x, in.origin.y, in.origin.z})
                            : botstall::StalledWalkStep{};
                    const bool ws_ground_ok = botstall::walk_stall_ground_ok(cin.on_ground, true, cin.velocity.z);
                    const bool ws_state_ok = base_state_ok && ws_ground_ok &&
                                             !co.impromptu_air_active && !g_corridor.is_impromptu_air(bot_ent);
                    g_walk_stall_avoid.record_stall(true, bot_ent, now_ms, is_walk_step && sw.ok, ws_state_ok,
                                                    mate_blocked, sw.portal_idx, sw.to_area,
                                                    polyg::pg_poly.f.portals.size(), polyg::pg_poly.f.areas.size(),
                                                    !cin.on_ground);
                    if (mate_blocked && !mate_detour_exempt) {
                        const botstall::MateBlockMatch sm = botstall::find_stationary_teammate_blocker(
                            bot_o, is_walk_step, nxt_o, true, goal_o, cin.goal_radius, mates.data(), mate_n);
                        if (sm.found) {
                            g_mate_detour.record_mate_detour(
                                true, bot_ent, now_ms, is_walk_step && sw.ok, state_ok, true,
                                mate_detour_exempt, sw.portal_idx, sw.to_area,
                                polyg::pg_poly.f.portals.size(), polyg::pg_poly.f.areas.size());
                        }
                    }
                }
            }
            g_legs_track[bot_ent].link_next = co.link_next;
            link_active_now = (co.goal_status == botbody::kGoalStatusLinkActive);
            if (co.goal_status == botbody::kGoalStatusArrived) g_lane.clear(bot_ent);
            g_last_goal_seq[bot_ent] = goal_seq;

            // Print-only, before the block below ends the jump track.
            const bool peek_track = g_jump_track[bot_ent].active &&
                                    g_jump_track[bot_ent].kind == botjump::JUMP_COMBAT_PEEK;
            if (peek_track && !was_imp_air && g_jump_track[bot_ent].start_ms == now_ms) {
                note_peek_started(bot_ent, now_ms, snap, co.impromptu_air_active);
            } else if (peek_track) {
                if (botpxt::note_peek_step(cin.on_ground, g_peek_track[bot_ent], g_pxt)) {
                    note_peek_airborne(bot_ent, now_ms, g_jump_track[bot_ent].start_ms);
                }
                if (!co.impromptu_air_active && !g_corridor.is_impromptu_air(bot_ent)) {
                    note_peek_ended(bot_ent, now_ms, g_jump_track[bot_ent].start_ms, cin.on_ground);
                }
            }

            // Track touchdown / failsafe / barrier-clip fail & open 300 ms authoritative fall-damage window
            if (g_jump_track[bot_ent].active && !co.impromptu_air_active &&
                !g_corridor.is_impromptu_air(bot_ent)) {
                auto& tr = g_jump_track[bot_ent];
                tr.active = false;
                tr.land_ms = now_ms;
                tr.landed_window_open = true;
                const bool hit_fs = (g_corridor.stats().impromptu_failsafes > tr.failsafes_before);
                bool clipped = false;
                if (tr.kind == botjump::JUMP_COMBAT_PEEK) {
                    const float past_corner =
                        (in.origin.x - tr.corner_pt.x) * tr.corner_nx +
                        (in.origin.y - tr.corner_pt.y) * tr.corner_ny;
                    if (past_corner < 0.0f) {
                        ++g_impromptu_peek_short_land;
                    }
                } else if (tr.kind == botjump::JUMP_HURDLE || tr.kind == botjump::JUMP_BEND ||
                    tr.kind == botjump::JUMP_RAIL_DROP) {
                    const float ldx = in.origin.x - tr.land.x;
                    const float ldy = in.origin.y - tr.land.y;
                    const float ldz = std::fabs(in.origin.z - tr.land.z);
                    if ((ldx * ldx + ldy * ldy) > 56.0f * 56.0f || ldz > 28.0f) {
                        clipped = true;
                    }
                }
                if (hit_fs || clipped) {
                    ++g_impromptu_fail;
                }
            }
            if (g_jump_track[bot_ent].landed_window_open && (now_ms - g_jump_track[bot_ent].land_ms) > 300) {
                g_jump_track[bot_ent].landed_window_open = false;
            }
            in.impromptu_midair_ads = co.impromptu_want_midair_ads;

            if (g_impromptu_jump_on && (now_ms - g_impromptu_hb_ms) >= 20000) {
                g_impromptu_hb_ms = now_ms;
                log_impromptu_report("hb", "periodic");
            }

            // Fight-Stance Jump Shot & Signature Drop Shot execution.
            bool trigger_fight_jumpshot = false;
            LegsTrack& lt_exec = g_legs_track[bot_ent];
            const auto& prog_exec = fmglue::g_prog[bot_ent];
            const bool prog_live_exec = prog_exec.active && (now_ms - prog_exec.last_poll_ms) <= 500;
            const bool stance_busy = co.goal_status == botbody::kGoalStatusLinkActive ||
                                     co.move_action == botcorridor::MOVE_BPR_HOLD || in.fm_tail_active ||
                                     prog_live_exec || ((in.pm_flags & 0xCu) != 0u) ||
                                     co.impromptu_air_active || g_corridor.is_impromptu_air(bot_ent) ||
                                     g_jump_track[bot_ent].active ||
                                     ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) ||
                                     g_offhand_track[bot_ent].active || cin.hold_fire_hands;
            const bool target_live_vis = in.has_target && in.target_visible && !in.target_orient_only && has_target_floor_pt;
            float tgt_dist_2d = 9999.0f;
            float aim_err_yaw_deg = 180.0f;
            if (target_live_vis) {
                const float tdx = target_floor_pt.x - in.origin.x;
                const float tdy = target_floor_pt.y - in.origin.y;
                tgt_dist_2d = std::sqrt(tdx * tdx + tdy * tdy);
                if (tgt_dist_2d > 1.0f) {
                    const float tyaw = std::atan2(tdy, tdx) * 57.2957795f;
                    aim_err_yaw_deg = std::fabs(fastmove::angle_clamp_180(tyaw - in.viewangles.y));
                }
            }
            auto check_nav_floor_ray = [&](float dir_x, float dir_y, float step_u, float max_u) -> bool {
                if (!polyg::pg_loaded) return false;
                const botlegs::Floor f0 = legs_floor_at(botlegs::V3{in.origin.x, in.origin.y, in.origin.z});
                if (!f0.ok) return false;
                botlegs::Floor prev = f0;
                for (float d = step_u; d <= max_u + 0.01f; d += step_u) {
                    const botlegs::Floor fn = legs_floor_at(
                        botlegs::V3{in.origin.x + dir_x * d, in.origin.y + dir_y * d, prev.z});
                    if (!fn.ok || std::fabs(fn.z - prev.z) > botlegs::kRiseU) return false;
                    if (fn.area != prev.area && !polyg::pg_poly.joined(prev.area, fn.area)) return false;
                    prev = fn;
                }
                return true;
            };

            // A sidestep only replaces the corridor's stop. With a link, a jump or a program, the corridor goes first.
            const bool legs_step = !evading_missile && !rc_out.active && ga.act == botaround::Act::kNone &&
                                   legs.choice == botlegs::Choice::kStep &&
                                   co.move_action == botcorridor::MOVE_FM_OFF && !lt_exec.dropshot_active;

            // 2.2: Fight-Stance Jump Shot (lateral/diagonal only, <= 480 u, <= 45 deg, physics floor ray, DB3 preconds;
            // never jump off window sills while VantageHold is active!).
            bool synth_jump_target = false;
            Vec3 synth_jump_pt{};
            if (g_fight_stance_on && legs.fight_stance == botlegs::FightStance::kJumpShot &&
                !(g_reload_cover_on && rc_reloading_blocked && !rc_shell_snap_cancel) &&
                !vantage_arrived_hold &&
                botarrive::fight_stance_allowed(ambush_crouch_keep_combat, ambush_prone_holding) &&
                !lt_exec.dropshot_active && !stance_busy && !evading_missile && ga.act == botaround::Act::kNone &&
                target_live_vis && tgt_dist_2d <= 480.0f && aim_err_yaw_deg <= 45.0f &&
                cin.on_ground && snap_ok && snap.stance_standing && !snap.prev_jump_held &&
                (now_ms - snap.jump_time_ms) > botjump::kJumpPrecondCooldownMs &&
                ((in.pm_flags & (0x1u | 0x2u | 0x4u | 0x8u | 0x400u | 0x40000u)) == 0u) &&
                (now_ms - lt_exec.jumpshot_ms) >= 2500 && (now_ms - lt_exec.dropshot_end_ms) >= 1500 &&
                polyg::pg_loaded) {
                const botnav::poly::Projection pr = polyg::pg_poly.project(
                    botnav::poly::V3{in.origin.x, in.origin.y, in.origin.z}, 16.0);
                if (pr.ok && pr.area < polyg::pg_poly.f.areas.size()) {
                    const auto& ar = polyg::pg_poly.f.areas[pr.area];
                    const bool area_stand = ((ar.flags & botnav::poly::kAreaNoStand) == 0u) && (ar.stance <= 1u);
                    const float slope = std::sqrt(ar.pa * ar.pa + ar.pb * ar.pb);
                    if (area_stand && slope <= botjump::kMaxSlope) {
                        const float v_horiz_cur =
                            std::sqrt(in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y);
                        const float jump_ray_u = fastmove::clampf(v_horiz_cur * 0.75f + 16.0f, 64.0f, 96.0f);
                        const bool diag_adv = (legs.choice == botlegs::Choice::kAdvance &&
                                               co.move_action == botcorridor::MOVE_SET_TARGET &&
                                               (legs.bias.x * legs.bias.x + legs.bias.y * legs.bias.y) > 1.0f);
                        if (legs_step || diag_adv) {
                            const float jx = (legs_step ? legs.step_to.x : co.move_target.x) - in.origin.x;
                            const float jy = (legs_step ? legs.step_to.y : co.move_target.y) - in.origin.y;
                            const float jlen = std::sqrt(jx * jx + jy * jy);
                            if (jlen > 4.0f && check_nav_floor_ray(jx / jlen, jy / jlen, 16.0f, jump_ray_u)) {
                                trigger_fight_jumpshot = true;
                            }
                        } else if (tgt_dist_2d > 4.0f) {
                            // Synthesize a clean perpendicular lateral jump step during kHold / straight kAdvance
                            const float tdx = (target_floor_pt.x - in.origin.x) / tgt_dist_2d;
                            const float tdy = (target_floor_pt.y - in.origin.y) / tgt_dist_2d;
                            const float first_s = (((bot_ent ^ (now_ms >> 7)) & 1) != 0) ? 1.0f : -1.0f;
                            for (const float sgn : {first_s, -first_s}) {
                                const float lx = -tdy * sgn;
                                const float ly = tdx * sgn;
                                if (check_nav_floor_ray(lx, ly, 16.0f, jump_ray_u)) {
                                    synth_jump_target = true;
                                    synth_jump_pt = Vec3{in.origin.x + lx * 64.0f, in.origin.y + ly * 64.0f, in.origin.z};
                                    trigger_fight_jumpshot = true;
                                    break;
                                }
                            }
                        }
                        if (trigger_fight_jumpshot) {
                            if ((now_ms - lt_exec.dropshot_end_ms) < 1500) ++g_legs_stance_combo;
                            lt_exec.jumpshot_ms = now_ms;
                            ++g_legs_jumpshots;
                        }
                    }
                }
            }
            const bool fight_jump_air_now = (now_ms >= lt_exec.jumpshot_ms) && ((now_ms - lt_exec.jumpshot_ms) <= 800);
            if (fight_jump_air_now && (!cin.on_ground || trigger_fight_jumpshot) &&
                !in.is_shotgun && !in.is_akimbo && !in.is_riotshield) {
                in.impromptu_midair_ads = true;
            }

            // 2.3: Fight-Stance Drop Shot (140..540 u, <= 38 deg, 48 u rear floor check, 1000..1300 ms max hold;
            // never drop prone behind solid window sills while VantageHold is active!).
            if (!lt_exec.dropshot_active && !trigger_fight_jumpshot && !fight_jump_air_now &&
                !(g_reload_cover_on && rc_reloading_blocked && !rc_shell_snap_cancel) &&
                !vantage_arrived_hold &&
                botarrive::fight_stance_allowed(ambush_crouch_keep_combat, ambush_prone_holding) &&
                g_fight_stance_on && legs.fight_stance == botlegs::FightStance::kDropShot &&
                !stance_busy && !evading_missile && ga.act == botaround::Act::kNone &&
                cin.on_ground && ((in.pm_flags & (0x4u | 0x8u)) == 0u) &&
                target_live_vis && tgt_dist_2d >= 140.0f && tgt_dist_2d <= 540.0f && aim_err_yaw_deg <= 38.0f &&
                (now_ms - lt_exec.dropshot_end_ms) >= 5000 && (now_ms - lt_exec.jumpshot_ms) >= 1500) {
                const float yaw_r = in.viewangles.y * 0.01745329252f;
                const float back_x = -std::cos(yaw_r);
                const float back_y = -std::sin(yaw_r);
                if (check_nav_floor_ray(back_x, back_y, 16.0f, 48.0f)) {
                    if ((now_ms - lt_exec.jumpshot_ms) < 1500) ++g_legs_stance_combo;
                    lt_exec.dropshot_active = true;
                    lt_exec.dropshot_start_ms = now_ms;
                    lt_exec.dropshot_yaw = in.viewangles.y;
                    const std::uint32_t rh = static_cast<std::uint32_t>(now_ms ^ (bot_ent * 2654435761u));
                    lt_exec.dropshot_cap_ms = 1000 + static_cast<std::int32_t>(rh % 301u);
                    ++g_legs_dropshots;
                }
            }

            // Mover-level open-field far-bullet (>1000 u) crouch-tuck, lateral crouch-weave & dual-ray prone.
            // Works BOTH before and after in.has_target admission, strictly on real gunfire bullet hits (Unfair exempt)!
            botopen::OpenFieldOut of_out{};
            if (snap_ok) {
                const bool unfair_of =
                    g_profiles[bot_ent].has_skill_v32 && g_profiles[bot_ent].skill_v32.unfair_override;
                bool close_enemy_400 = (in.has_target && in.target_dist_sq > 0.0f && in.target_dist_sq < 400.0f * 400.0f);
                if (!close_enemy_400 && ec.has_tick && (now_ms - ec.tick_ms) <= 250) {
                    for (int ck = 0; ck < ec.res.count; ++ck) {
                        const auto& ect = ec.res.contacts[ck];
                        if ((ect.vis_flags & (botnav::eyes::kVisVisible | botnav::eyes::kVisFireReady)) != 0u &&
                            ect.dist_sq < 400.0f * 400.0f) {
                            close_enemy_400 = true;
                            break;
                        }
                    }
                }
                botopen::OpenFieldIn of_in{};
                of_in.enabled = g_human_gunplay_v2_on && !unfair_of && in.alive && !last_stand_now;
                of_in.now_ms = now_ms;
                of_in.bot_ent = bot_ent;
                of_in.origin_x = in.origin.x;
                of_in.origin_y = in.origin.y;
                of_in.origin_z = in.origin.z;
                of_in.view_yaw_deg = in.viewangles.y;
                of_in.on_ground = cin.on_ground && ((in.pm_flags & (0x4u | 0x8u)) == 0u);
                of_in.standing = ((in.pm_flags & 0x3u) == 0u);
                of_in.blocked =
                    last_stand_now || vantage_arrived_hold || legs_at_spot || evading_missile || stuck_hazard ||
                    g_offhand_track[bot_ent].active ||
                    ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) ||
                    in.is_riotshield || trace_brain_goal_is_urgent(bot_ent) || stance_busy ||
                    lt_exec.dropshot_active || trigger_fight_jumpshot || fight_jump_air_now;
                of_in.has_close_enemy_400u = close_enemy_400;
                const float gwr_of = g_bot_gun_window_range[bot_ent];
                of_in.outranged_short_or_high_kick =
                    (gwr_of > 100.0f && lt_exec.far_bullet_hit.dist_u > gwr_of) || in.is_shotgun || in.is_akimbo;
                of_in.stamp = lt_exec.far_bullet_hit;
                if (legs_arrived && cin.goal_active == 1u) {
                    of_in.has_anchor_cand = true;
                    of_in.anchor_x = cin.goal_pos.x;
                    of_in.anchor_y = cin.goal_pos.y;
                    of_in.anchor_z = cin.goal_pos.z;
                }
                const NextCorner& nc_of = g_next_corner[bot_ent];
                if (nc_of.valid && nc_of.level == polyg::pg_level && nc_of.goal_seq == goal_seq) {
                    of_in.has_route_cand = true;
                    of_in.route_x = nc_of.point.x;
                    of_in.route_y = nc_of.point.y;
                    of_in.route_z = nc_of.point.z;
                }
                of_out = botopen::step_open_field_reaction(lt_exec.open_field, of_in, check_nav_floor_ray);
            }

            int answer = -1;  // the mover's, only for the black box
            bool link_hold_crouch = false;
            const bool link_owns_legs = g_mantle_fix_on && link_active_now;
            if (evading_missile) {
                if (link_owns_legs) {
                    if (fmglue::g_prog[bot_ent].active) {
                        fmglue::bpr_abort_native(bot_ent, false);
                    }
                    g_corridor.abort_active_link(bot_ent);
                    link_active_now = false;
                    co.mantle_look_active = false;
                    co.hard_lock_view = false;
                    co.has_corridor_look = false;
                    co.want_glass_melee = false;
                    co.body_flags = 0u;
                    co.goal_status = botbody::kGoalStatusMoving;
                }
                const std::uint32_t ev_flags = ev_out.want_sprint ? botcorridor::kFmFlagSprint : 0u;
                answer = fmglue::set_target(bot_ent, Vec3{ev_out.flee_pos.x, ev_out.flee_pos.y, ev_out.flee_pos.z},
                                            ev_flags);
            } else if (!link_owns_legs && (lt_exec.dropshot_active || of_out.want_fm_off)) {
                answer = fmglue::set_off(bot_ent);
            } else if (!link_owns_legs && of_out.want_crouch_step) {
                const std::uint32_t of_flags =
                    (of_out.fm_flags & ~botcorridor::kFmFlagSprint) | botcorridor::kFmFlagCrouch;
                answer = fmglue::set_target(bot_ent, Vec3{of_out.step_to_x, of_out.step_to_y, of_out.step_to_z},
                                            of_flags);
            } else if (!link_owns_legs && rc_out.want_fm_off) {
                answer = fmglue::set_off(bot_ent);
            } else if (!link_owns_legs && rc_out.want_step) {
                const std::uint32_t rc_flags =
                    (rc_out.fm_flags | botcorridor::kFmFlagCombat) & ~botcorridor::kFmFlagSprint;
                answer = fmglue::set_target(bot_ent, Vec3{rc_out.step_to.x, rc_out.step_to.y, rc_out.step_to.z},
                                            rc_flags);
            } else if (!link_owns_legs && synth_jump_target) {
                answer = fmglue::set_target(bot_ent, synth_jump_pt, botcorridor::kFmFlagJump);
            } else if (!link_owns_legs && ga.act == botaround::Act::kWalk) {
                const std::uint32_t stance = botcorridor::detail::stance_to_fm_flags(
                    botcorridor::detail::resolve_effective_stance(1, cin.stance_pref));
                answer = fmglue::set_target(bot_ent, Vec3{ga.to.x, ga.to.y, ga.to.z}, stance);
            } else if (!link_owns_legs &&
                       (ga.act == botaround::Act::kHold ||
                        (foresight_door_pause && !stance_busy && co.move_action == botcorridor::MOVE_SET_TARGET))) {
                answer = fmglue::set_off(bot_ent);
            } else if (!link_owns_legs && legs_step) {
                std::uint32_t stance = botcorridor::detail::stance_to_fm_flags(
                    botcorridor::detail::resolve_effective_stance(1, cin.stance_pref));
                if (trigger_fight_jumpshot) {
                    stance = (stance & ~(botcorridor::kFmFlagCrouch | botcorridor::kFmFlagProne |
                                         botcorridor::kFmFlagSprint)) |
                             botcorridor::kFmFlagJump;
                } else if (g_fight_stance_on && legs.fight_stance == botlegs::FightStance::kCrouchPlant) {
                    stance = (stance & ~botcorridor::kFmFlagSprint) | botcorridor::kFmFlagCrouch;
                }
                answer = fmglue::set_target(bot_ent, Vec3{legs.step_to.x, legs.step_to.y, legs.step_to.z}, stance);
            } else if (co.move_action == botcorridor::MOVE_FM_OFF) {
                answer = fmglue::set_off(bot_ent);
                if (g_nav_late_crouch_on && (co.move_flags & botcorridor::kFmFlagCrouch) != 0u) {
                    link_hold_crouch = true;
                }
            } else if (co.move_action == botcorridor::MOVE_SET_TARGET) {
                std::uint32_t mflags = co.move_flags;
                if (trigger_fight_jumpshot) {
                    mflags = (mflags & ~(botcorridor::kFmFlagCrouch | botcorridor::kFmFlagProne |
                                         botcorridor::kFmFlagSprint)) |
                             botcorridor::kFmFlagJump;
                }
                answer = fmglue::set_target(bot_ent, Vec3{co.move_target.x, co.move_target.y, co.move_target.z},
                                            mflags, gap.slow ? gap.speed : 0.0f);
            }
            if (box_on) {
                botbox::OrderFacts of{};
                of.goal_active = cin.goal_active;
                of.fight_step = legs_step;
                of.bias_x = cin.bias.x;
                of.bias_y = cin.bias.y;
                of.decode_put_off = cctx.decode_put_off;
                of.decode_used_us = cctx.decode_us;
                of.decode_limit_us = fmglue::kDecodeBudgetUs;
                boxg::order(bot_ent, g_corridor.trace(bot_ent), co, of,
                            legs_step ? botbox::Who::kFightLegs : botbox::Who::kMover);
            }
            // Refresh fm_tail_active in case BPR1 armed/finished during step_bot
            if (fastmove::FastMoveApiV2* fapi = fmglue::resolve()) {
                __try {
                    const auto& fsl = fapi->slots[bot_ent];
                    in.fm_tail_active =
                        (fsl.mode == fastmove::FM_TAIL) ||
                        (fsl.mode == fastmove::FM_APPROACH_B && fsl.handed_off_tail != 0u);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    InterlockedIncrement(&g_seh_faults);
                }
            }
            // Crouch on arrival: after the mover's step, and after fm_tail_active is read again above.
            {
                botarrive::In ai{};
                ai.alive = in.alive;
                ai.remote = last_stand_now || ((in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u);
                ai.walking = (ga.act == botaround::Act::kWalk) ||
                             (ga.act == botaround::Act::kNone &&
                              (co.move_action == botcorridor::MOVE_SET_TARGET || legs_step));
                ai.arrived = co.goal_status == botbody::kGoalStatusArrived;
                ai.on_ground = cin.on_ground;
                ai.has_target = cin.has_target;  // the mover's: lost sight can clear it before in.has_target
                // Like fmglue::prog_still_live(), but read-only: that one also drops a program that is no longer
                // polled, so it would change something even with this switch off.
                const auto& prog = fmglue::g_prog[bot_ent];
                const bool prog_live = prog.active && now_ms - prog.last_poll_ms <= 500;
                ai.busy = co.goal_status == botbody::kGoalStatusLinkActive ||
                          co.move_action == botcorridor::MOVE_BPR_HOLD || in.fm_tail_active ||
                          prog_live || (in.pm_flags & 0xCu) != 0u ||  // mantle, ladder
                          co.impromptu_air_active || g_corridor.is_impromptu_air(bot_ent) ||
                          g_jump_track[bot_ent].active ||
                          (in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u;
                corridor_crouch_busy = ai.busy;

                // OFF-by-default standstill prone ambush (dual-gate.bna leg-room + 2 budgeted sight rays)
                bool prone_downgraded = false;
                if (g_ambush_prone_on) {
                    if (now_ms != g_prone_ray_frame_ms) {
                        g_prone_ray_frame_ms = now_ms;
                        g_prone_rays_used_frame = 0;
                    }
                    botarrive::AmbushProneIn pi_post{};
                    pi_post.now_ms = now_ms;
                    pi_post.alive = ai.alive;
                    pi_post.remote = ai.remote;
                    pi_post.on_ground = ai.on_ground;
                    pi_post.busy = ai.busy;
                    pi_post.evading_hazard = evading_missile || stuck_hazard;
                    pi_post.vantage_active = vantage_arrived_hold;
                    pi_post.arrived = ai.arrived;
                    pi_post.walking = ai.walking;
                    pi_post.goal_stance = stance_pref;
                    pi_post.goal_seq = cin.goal_seq;
                    pi_post.has_watch = ambush_has_watch && (ambush_watch_dist_2d > 1.0f);
                    pi_post.watch_dist_2d = ambush_watch_dist_2d;
                    pi_post.watch_yaw_deg = ambush_watch_yaw_deg;
                    pi_post.has_target = in.has_target;
                    pi_post.target_visible = in.target_visible;
                    pi_post.target_no_trace_ms = in.target_no_trace_ms;
                    pi_post.nearest_enemy_dist_u = ambush_enemy_dist_u;
                    pi_post.has_enemy_yaw = ambush_has_enemy_yaw;
                    pi_post.enemy_yaw_deg = ambush_enemy_yaw_deg;
                    pi_post.has_incoming_hit = g_has_last_dmg_yaw[bot_ent];
                    pi_post.incoming_hit_ms = g_last_dmg_yaw_ms[bot_ent];
                    pi_post.incoming_hit_yaw_deg = g_last_dmg_yaw_deg[bot_ent];

                    auto prone_leg_room = [&](float wyaw) -> bool {
                        if (!polyg::pg_loaded) return false;
                        auto sample_floor = [](float x, float y, float z) -> botarrive::FloorSample {
                            const botlegs::Floor f = legs_floor_at(botlegs::V3{x, y, z});
                            return botarrive::FloorSample{f.ok, f.z, f.area};
                        };
                        auto areas_joined = [](std::uint32_t a, std::uint32_t b) -> bool {
                            return polyg::pg_poly.joined(a, b);
                        };
                        return botarrive::check_prone_leg_room(
                            in.origin.x, in.origin.y, in.origin.z, wyaw, sample_floor, areas_joined);
                    };
                    auto prone_can_spend = [](int need) -> bool {
                        return (g_prone_rays_used_frame + need) <= botarrive::kProneRayBudgetPerFrame;
                    };
                    float watch_floor_z = ambush_watch_pt.z - 48.0f;
                    bool watch_floor_resolved = false;
                    auto prone_sight_ray = [&](float target_height_u) -> bool {
                        if (!watch_floor_resolved) {
                            watch_floor_resolved = true;
                            if (polyg::pg_loaded) {
                                const botnav::poly::Projection wpr = polyg::pg_poly.project(
                                    botnav::poly::V3{ambush_watch_pt.x, ambush_watch_pt.y, ambush_watch_pt.z - 48.0f},
                                    64.0);
                                if (wpr.ok) watch_floor_z = static_cast<float>(wpr.z);
                            }
                        }
                        ++g_prone_rays_used_frame;
                        const float fa[3] = {in.origin.x, in.origin.y, in.origin.z + botarrive::kProneEyeHeightU};
                        const float fb[3] = {ambush_watch_pt.x, ambush_watch_pt.y, watch_floor_z + target_height_u};
                        return trace_sight_line_clear(fa, fb, now_ms);
                    };
                    const botarrive::AmbushProneOut po = g_ambush_prone.step(
                        g_ambush_prone_on, bot_ent, pi_post, prone_leg_room, prone_sight_ray, prone_can_spend);
                    ambush_prone_holding = po.hold_prone;
                    prone_downgraded = po.downgraded_to_crouch;
                } else {
                    ambush_prone_holding = false;
                    g_ambush_prone.clear(bot_ent);
                }

                const std::int32_t eff_goal_stance = prone_downgraded ? botarrive::kCrouch : stance_pref;
                const bool crouch_hold_on = g_arrival_crouch_on || (g_ambush_prone_on && prone_downgraded);
                {
                    botarrive::AmbushCrouchIn ac_post{};
                    ac_post.now_ms = now_ms;
                    ac_post.alive = ai.alive;
                    ac_post.remote = ai.remote;
                    ac_post.on_ground = ai.on_ground;
                    ac_post.busy = ai.busy;
                    ac_post.evading_hazard = evading_missile || stuck_hazard;
                    ac_post.vantage_active = vantage_arrived_hold;
                    ac_post.hold_intent = ambush_hold_intent;
                    ac_post.arrived = ai.arrived && !ai.walking;
                    ac_post.goal_stance = eff_goal_stance;
                    ac_post.goal_seq = cin.goal_seq;
                    ac_post.has_target = in.has_target;
                    ac_post.enemy_dist_u = ambush_enemy_dist_u;
                    ambush_crouch_keep_combat = g_ambush_crouch.eval(crouch_hold_on, bot_ent, ac_post);
                }
                ai.goal_stance = eff_goal_stance;  // the goal's own (or crouch downgrade), not cin.stance_pref
                ai.goal_seq = cin.goal_seq;
                ai.keep_in_combat = ambush_crouch_keep_combat;
                hold_crouch = g_arrive.hold(crouch_hold_on, bot_ent, ai, g_arrive_c);
                {
                    bool fs_arr = false;
                    botfire::Phase fs_ph = botfire::Phase::kAway;
                    if (trace_brain_fire_spot_state(bot_ent, &fs_arr, &fs_ph)) {
                        const float lc_vh = snap.eye.z - snap.origin.z;
                        const auto lc_ex = bottact::eval_low_cover_exec(
                            true, true, ai.arrived || fs_arr, fs_ph, lc_vh, now_ms);
                        if (lc_ex.hold_crouch && !ai.busy) hold_crouch = true;
                    }
                }
                if (off_grass_crouch && ai.arrived && !in.has_target && !ai.busy) {
                    hold_crouch = true;
                }
                if (g_vantage_out[bot_ent].hold_crouch && !ai.busy) {
                    hold_crouch = true;
                }
                if (g_fight_stance_on && legs.fight_stance == botlegs::FightStance::kCrouchPlant &&
                    !ai.busy && !ambush_prone_holding) {
                    hold_crouch = true;
                }
                if (ambush_prone_holding && !ai.busy && !evading_missile) {
                    hold_crouch = false;
                    hold_prone = true;
                }
                if (lt_exec.dropshot_active && !ai.busy && !evading_missile) {
                    hold_crouch = false;
                    hold_prone = true;
                }
                if (of_out.hold_prone && !ai.busy && !evading_missile) {
                    hold_crouch = false;
                    hold_prone = true;
                } else if (of_out.want_crouch_step && !ai.busy && !evading_missile) {
                    hold_crouch = true;
                } else if (rc_out.hold_crouch && !ai.busy && !evading_missile && !lt_exec.dropshot_active) {
                    hold_crouch = true;
                }
                if (link_hold_crouch && !evading_missile) {
                    hold_crouch = true;
                }
                if (trigger_fight_jumpshot || (fight_jump_air_now && (!g_reload_cover_on || !cin.on_ground))) {
                    hold_crouch = false;
                    hold_prone = false;
                }
                if (evading_missile) {
                    hold_crouch = false;  // Never stay crouched on top of a live grenade!
                    hold_prone = false;
                }
                // Living Bots (bots_living_rework=1 & bots_antics_tbag=1): Point-Blank / S&D Final-Kill Teabag.
                // Applied STRICTLY AFTER bots_arrival_crouch & mover step: forces full standstill (FM_OFF),
                // 2x 260 ms taps via hold_crouch_until_ms, and instant 1-frame threat abort.
                if (trace_brain_tbag_on() || g_tbag[bot_ent].active) {
                    botbrain::TbagIn tbin{};
                    tbin.enabled = trace_brain_tbag_on();
                    tbin.alive = in.alive && !last_stand_now;
                    tbin.on_ground = cin.on_ground;
                    tbin.prone = (in.pm_flags & 0x1u) != 0u;
                    tbin.jumping = (in.pm_flags & 0x400u) != 0u;
                    tbin.mantling = (in.pm_flags & 0x4u) != 0u;
                    tbin.on_ladder = (in.pm_flags & 0x8u) != 0u;
                    tbin.hands_busy = ai.busy || ((in.fire_policy & botbody::kFirePolicyHoldFireHands) != 0u);
                    tbin.reloading = in.is_reloading;
                    tbin.has_target = in.has_target;
                    tbin.visible_enemies = (in.has_target && in.target_visible) ? 1 : 0;
                    tbin.nade_danger = evading_missile || stuck_hazard;
                    tbin.now_ms = now_ms;
                    tbin.last_damage_ms = in.took_damage_ms;
                    tbin.archetype = brain_arch;
                    tbin.bot_pos = botbrain::Vec3f{in.origin.x, in.origin.y, in.origin.z};
                    int kms = -100000;
                    botbrain::Vec3f kvpos{};
                    bool knem = false, kstr = false, ksd = false;
                    if (trace_brain_last_kill_info(bot_ent, &kms, &kvpos, &knem, &kstr, &ksd)) {
                        tbin.fresh_kill = true;
                        tbin.kill_ms = kms;
                        tbin.victim_pos = kvpos;
                        tbin.killed_nemesis = knem;
                        tbin.killed_streaker = kstr;
                        tbin.is_sd_final_kill = ksd;
                    }
                    const std::uint32_t h = (static_cast<std::uint32_t>(kms) ^ (static_cast<std::uint32_t>(bot_ent) * 2654435761u)) * 2246822519u;
                    tbin.roll_0_100 = static_cast<float>(h % 10000u) * 0.01f;
                    const botbrain::TbagOut tb = botbrain::eval_tbag_step(g_tbag[bot_ent], tbin);
                    if (tb.active) {
                        if (tb.force_fm_off) fmglue::set_off(bot_ent);
                        hold_crouch = tb.want_crouch;
                        if (!in.has_target && in.look_mode == botbody::kLookModeAuto) {
                            in.look_mode = botbody::kLookModeOverrideSoft;
                            in.look_pt = botbody::Vec3f{tb.look_pt.x, tb.look_pt.y, tb.look_pt.z};
                            in.has_look_pt = true;
                        }
                    } else if (tb.aborted) {
                        hold_crouch = false;
                    } else if (tb.completed) {
                        hold_crouch = false;
                        trace_brain_push_chat_event(bot_ent, -1, botbrain::CHAT_TBAG, 0u, now_ms);
                    }
                }
                if (hold_crouch && (in.pm_flags & 0x2u) != 0u) ++g_arrive_crouched;  // really crouched
            }
            if (stuck_on || box_on) {
                const long long t_stuck = micros();
                botstuck::Step ss{};
                ss.now_ms = now_ms;
                ss.role = g_profiles[bot_ent].archetype_id;
                ss.pos = botstuck::V3{in.origin.x, in.origin.y, in.origin.z};
                ss.vel = botstuck::V3{in.velocity.x, in.velocity.y, in.velocity.z};
                ss.goal = !last_stand_now && (cin.goal_active == 1u);
                ss.src = melee_rush                  ? botstuck::Source::kRush
                         : cin.goal_active != 1u     ? botstuck::Source::kNobody
                         : goal_seq >= 0x40000001u   ? botstuck::Source::kBrain
                                                     : botstuck::Source::kScript;
                ss.intent = stuck_intent;
                ss.seq = cin.goal_seq;
                ss.goal_pos = botstuck::V3{cin.goal_pos.x, cin.goal_pos.y, cin.goal_pos.z};
                ss.radius = cin.goal_radius;
                // No wired part tells the log which goals it changes. 0 only if none of them can.
                ss.goal_parts =
                    (ss.src == botstuck::Source::kBrain && trace_brain_can_change_goals()) ? -1 : 0;
                ss.stance = stance_pref;
                ss.pace = cin.pace_pref;
                ss.status = co.goal_status;
                ss.act = static_cast<std::uint32_t>(co.move_action);
                ss.link_kind = co.link_kind;
                ss.target = in.has_target;
                ss.sees = in.has_target && in.target_visible;
                if (co.goal_status == botbody::kGoalStatusLinkActive) ss.busy |= botstuck::kBusyLink;
                if (co.move_action == botcorridor::MOVE_BPR_HOLD || in.fm_tail_active) {
                    ss.busy |= botstuck::kBusyProgram;
                }
                if ((in.pm_flags & 0x8u) != 0u) ss.busy |= botstuck::kBusyLadder;
                if ((in.pm_flags & 0x4u) != 0u) ss.busy |= botstuck::kBusyMantle;
                if (co.impromptu_air_active || g_corridor.is_impromptu_air(bot_ent)) ss.busy |= botstuck::kBusyJump;
                if ((in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) ss.busy |= botstuck::kBusyPlant;
                if (last_stand_now || (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u) ss.busy |= botstuck::kBusyRemote;
                if (stuck_hazard) ss.wait |= botstuck::kWaitHazard;
                if (g_offhand_track[bot_ent].active) ss.wait |= botstuck::kWaitThrow;
                if (hold_crouch) ss.wait |= botstuck::kWaitCrouch;
                const std::uint32_t approach = g_gap.approach(bot_ent);  // read-only
                if (gap.slow) ss.parts |= 1u << botstuck::kGapSlow;
                if (gap.sprint) ss.parts |= 1u << botstuck::kGapSprint;
                if (legs.choice != botlegs::Choice::kNotMine) ss.parts |= 1u << botstuck::kFightLegs;
                ss.part_n[botstuck::kGapSlow] = approach;
                ss.part_n[botstuck::kGapSprint] = approach;
                // Low cover acts while the bot has a spot, also in a knife rush (viewer 32ce). The spot is the mover's
                // goal only while the goal is the brain's, so only then does it have the goal bit.
                std::uint32_t fire_n = 0u;
                if (trace_brain_fire_spot(bot_ent, &fire_n)) {
                    ss.parts |= 1u << botstuck::kLowCover;
                    ss.part_n[botstuck::kLowCover] = fire_n;
                    if (ss.src == botstuck::Source::kBrain) ss.goal_parts = 1 << botstuck::kLowCover;
                }
                ss.health = snap.health;
                ss.on_ground = cin.on_ground;
                ss.pm_flags = in.pm_flags;
                ss.run_speed = cin.max_walk_speed;
                if (stuck_on) {
                    ++stuckg::g_steps;
                    ss.before = stuck_before;
                    ss.after = botstuck::counts_of(g_corridor.stats());
                    const polyg::Slot& ps = polyg::pg_slot[bot_ent];
                    stuckg::g_log.end_step(bot_ent, ss, [&] {
                        return ps.level == polyg::pg_level ? botstuck::route_left(ps.route, in.origin) : -1.0f;
                    });
                    stuckg::add_time(micros() - t_stuck);
                }
                if (box_on) {
                    boxg::RowIn ri{};
                    ri.ads = snap.ads_frac;
                    ri.yaw = in.viewangles.y;
                    ri.weapon = snap.weapon_id;
                    ri.weapon_state = snap.weapon_state_r;
                    ri.next = cctx.has_next ? &cctx.next : nullptr;
                    ri.top_speed = ga.act == botaround::Act::kNone && !legs_step &&
                                           co.move_action == botcorridor::MOVE_SET_TARGET && gap.slow
                                       ? gap.speed
                                       : 0.0f;
                    ri.result = answer;
                    ri.stalled = g_corridor.is_stalled(bot_ent);
                    ri.target = in.has_target ? in.target_ent : -1;
                    ri.throwing = g_offhand_track[bot_ent].active;
                    ri.remote = (in.special_flags & botbody::kSpecialFlagUsingRemote) != 0u;
                    seh_read_client_keys(snap.cl_ptr, &ri.keys);
                    // Only a goal of the brain has its reason.
                    boxg::row(bot_ent, ri, goal.who() == botbox::Who::kBrain ? goal.facts().intent : std::optional<int>{},
                              ss);
                }
            }
            if (co.hard_lock_view) {
                in.ladder_catch_active = true;
                in.ladder_lock_pitch = co.hard_lock_pitch;
                in.ladder_lock_yaw = co.hard_lock_yaw;
            }
            if (co.has_corridor_look) {
                in.has_corridor_look = true;
                in.corridor_look_pt = co.corridor_look_pt;
            }
            if (co.mantle_look_active) {
                in.mantle_look_active = true;
            }
            if (rc_out.active && rc_out.want_threat_look && (!in.has_target || !in.target_visible) &&
                !script_look && in.look_mode != botbody::kLookModeOverrideHard) {
                const auto rc_aw = g_attn_focus[bot_ent].winner;
                const bool high_threat_focus =
                    (rc_aw == botattn::Priority::kP0DamageTurn || rc_aw == botattn::Priority::kP1EarCue);
                if (!high_threat_focus) {
                    in.look_mode = botbody::kLookModeOverrideSoft;
                    in.look_pt = botbody::Vec3f{rc_out.threat_look_pt.x, rc_out.threat_look_pt.y, rc_out.threat_look_pt.z};
                    in.has_look_pt = true;
                }
            }
        } else if (in.goal_active == 1u && has_goal_pos) {
            // Stage 4A fallback corridor look when bots_native_corridor == 0
            const float gx = goal_pos.x - in.origin.x;
            const float gy = goal_pos.y - in.origin.y;
            if (gx * gx + gy * gy > 48.0f * 48.0f) {
                in.has_corridor_look = true;
                in.corridor_look_pt = botbody::Vec3f{goal_pos.x, goal_pos.y, goal_pos.z + 50.0f};
            }
        }

        if (!corridor_ran) {
            g_arrive.clear(bot_ent, g_arrive_c);  // no step, so nothing to hold
            g_ambush_crouch.clear(bot_ent);
            g_ambush_prone.clear(bot_ent);
            if (evading_missile && g_fast_move_on) {
                const std::uint32_t ev_flags = ev_out.want_sprint ? botcorridor::kFmFlagSprint : 0u;
                fmglue::set_target(bot_ent, Vec3{ev_out.flee_pos.x, ev_out.flee_pos.y, ev_out.flee_pos.z}, ev_flags);
            }
        }

        botbody::SafetyCallbacks cb{};
        cb.friendly_in_line = cb_friendly_in_line;
        cb.launcher_hit_dist = cb_launcher_hit_dist;
        cb.user = nullptr;

        botbody::BotBodySlot tmp_slot{};
        __try {
            tmp_slot = *sl;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&g_seh_faults);
            Scr_AddInt(0);
            return true;
        }

        // While it's on, the mover turns the view in each piece without a body view, unless combat owns the view
        // . Read-only.
        bool mover_turns = false;
        if (fastmove::FastMoveApiV2* fapi = g_fast_move_on ? fmglue::resolve() : nullptr) {
            __try {
                const auto& fsl = fapi->slots[bot_ent];
                mover_turns = fsl.mode != fastmove::FM_OFF && fsl.combat_aim_active == 0u;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                InterlockedIncrement(&g_seh_faults);
            }
        }
        in.hold_view = !mover_turns || rc_active_now;
        const std::uint64_t holds = g_planner.stats().view_holds;
        const std::uint64_t reseeds = g_planner.stats().view_reseeds;

        //  Step 7: make a copy of PlannerIn for the sky gunner target so the corridor,
        // brain, view-hold logger and native offhand/grenade solver keep the original `in` untouched.
        botbody::PlannerIn plan_in = in;
        plan_in.oic_one_shot = g_is_oic_gametype;
        plan_in.melee_prepared = melee_charge || (g_is_infect_gametype && snap_ok && snap.team == 1) ||
                                 g_ear_held_corner[bot_ent] || off_pre_ads;
        const bool dmg_turn_won = (g_attn_focus[bot_ent].winner == botattn::Priority::kP0DamageTurn);
        plan_in.offangle_pre_ads = !in.mantle_look_active && !dmg_turn_won && !melee_charge && weap_allows_ads_now &&
            (g_attn_focus[bot_ent].pre_ads || off_pre_ads || (!g_foresight_on && ear_v2_pre_ads) ||
             quiet_pre_ads_out || push_clear_out.pre_ads);
        // End-of-pipe continuous rear-glance cap while marching in transit (>220 u from goal).
        {
            const float gdx = goal_pos.x - in.origin.x;
            const float gdy = goal_pos.y - in.origin.y;
            botbody::RearGlanceIn rg_in{};
            rg_in.moving_in_transit = moving_in_transit;
            rg_in.has_corridor_look = in.has_corridor_look;
            rg_in.kill_tail_active = in.kill_tail_active;
            rg_in.exempt = dmg_turn_won || script_look || vantage_arrived_hold || brain_is_tactical_hold ||
                           off_pre_ads || want_throwback || g_tbag[bot_ent].active || rc_active_now ||
                           stuck_intent == static_cast<int>(botbrain::INTENT_COVER_RETREAT);
            rg_in.goal_dist_2d = has_goal_pos ? std::sqrt(gdx * gdx + gdy * gdy) : 0.0f;
            rg_in.origin = in.origin;
            rg_in.corridor_look_pt = in.corridor_look_pt;
            rg_in.look_mode = plan_in.look_mode;
            rg_in.look_pt = plan_in.look_pt;
            rg_in.has_target = plan_in.has_target;
            rg_in.target_visible = plan_in.target_visible;
            const bool rg_flashed = ((plan_in.special_flags & botbody::kSpecialFlagFlashed) != 0u);
            const std::int32_t rg_no_trace_lim = g_profiles[bot_ent].no_trace_look_ms;
            const bool rg_lost_hold_over =
                (plan_in.lost_hold_ms >= 0) && (plan_in.target_no_trace_ms > plan_in.lost_hold_ms);
            rg_in.tier3_lost_look_active = !rg_flashed && plan_in.has_target && !plan_in.target_visible &&
                                           (plan_in.target_no_trace_ms > 0) &&
                                           (plan_in.target_no_trace_ms <= rg_no_trace_lim) &&
                                           !rg_lost_hold_over;
            rg_in.target_pt = plan_in.target_pt;
            const botbody::RearGlanceOut rg_out =
                botbody::step_rear_glance_cap(g_rear_glance_ms[bot_ent], rg_in, 50);
            if (rg_out.demote_look) plan_in.look_mode = botbody::kLookModeAuto;
            if (rg_out.clear_pre_ads) plan_in.offangle_pre_ads = false;
            if (rg_out.expire_lost_hold) plan_in.lost_hold_ms = 0;
        }
        if (dry_melee_charger) {
            // Never raise ADS or dry-click an empty pistol (incl. Tier 4 belief pre-ADS & combat ADS); keep melee intact!
            plan_in.fire_policy &= ~(botbody::kFirePolicyAllowAds | botbody::kFirePolicyAllowFire);
        }
        plan_in.oor_hold_fire_stalk = oor_hold_fire_stalk;
        if (ear_v2_pre_ads) ++g_ear_v2_pre_ads_ticks;
        // Tactical Positioning v2 (permanent core ON): gate firing on rising kHidden->kUp until view_height >= 53 u
        // (skipped in Last Stand where PM_LASTSTAND locks eye height at 22 u!).
        if (snap_ok && !last_stand_now) {
            bool fs_arr = false;
            botfire::Phase fs_ph = botfire::Phase::kAway;
            if (trace_brain_fire_spot_state(bot_ent, &fs_arr, &fs_ph)) {
                const bool at_low = fs_arr || (corridor_ran && co.goal_status == botbody::kGoalStatusArrived);
                const float lc_vh = snap.eye.z - snap.origin.z;
                const auto lc_ex = bottact::eval_low_cover_exec(true, true, at_low, fs_ph, lc_vh, now_ms);
                if (!lc_ex.fire_allowed) {
                    plan_in.fire_policy &= ~botbody::kFirePolicyAllowFire;
                }
            }
        }
        if (!last_stand_now && vantage_arrived_hold &&
            (!g_vantage_out[bot_ent].fire_allowed || g_vantage_out[bot_ent].hold_glass_stealth)) {
            plan_in.fire_policy &= ~botbody::kFirePolicyAllowFire;
            if (g_vantage_out[bot_ent].hold_glass_stealth) plan_in.allow_melee_lunge = false;
        }
        if (!in.has_target && !in.kill_tail_active && !plan_in.mantle_look_active &&
            (in.fire_policy & botbody::kFirePolicyHoldFireHands) == 0u &&
            in.look_mode != botbody::kLookModeOverrideHard &&
            !in.is_launcher && !in.is_riotshield) {
            botbrain::SkyGunTarget sky_t{};
            if (trace_brain_sky_gun_target(bot_ent, &sky_t) && sky_t.active) {
                plan_in.is_air = true;
                plan_in.has_target = true;
                plan_in.target_ent = -1;
                plan_in.target_spawn_seq = sky_t.craft_number;
                plan_in.target_visible = sky_t.clear_now;
                plan_in.target_fire_ready = false;
                plan_in.target_orient_only = false;
                plan_in.allow_melee_lunge = false;
                plan_in.target_pt = sky_t.clear_now
                    ? botbody::Vec3f{sky_t.pos.x, sky_t.pos.y, sky_t.pos.z}
                    : botbody::Vec3f{sky_t.last_seen_pos.x, sky_t.last_seen_pos.y, sky_t.last_seen_pos.z};
                plan_in.target_vel = sky_t.clear_now
                    ? botbody::Vec3f{sky_t.vel.x, sky_t.vel.y, sky_t.vel.z}
                    : botbody::Vec3f{0.0f, 0.0f, 0.0f};
                const float sdx = plan_in.target_pt.x - plan_in.eye.x;
                const float sdy = plan_in.target_pt.y - plan_in.eye.y;
                const float sdz = plan_in.target_pt.z - plan_in.eye.z;
                plan_in.target_dist_sq = sdx * sdx + sdy * sdy + sdz * sdz;
                plan_in.target_trace_ms = sky_t.clear_now ? sky_t.clear_ms : 0;
                plan_in.target_no_trace_ms = sky_t.clear_now ? 0 : sky_t.lost_ms;
            }
        }
        if (!plan_in.has_target && !plan_in.kill_tail_active && !plan_in.is_air && !plan_in.mantle_look_active &&
            !g_vantage_out[bot_ent].hold_glass_stealth &&
            (plan_in.fire_policy & botbody::kFirePolicyHoldFireHands) == 0u &&
            plan_in.look_mode != botbody::kLookModeOverrideHard &&
            !g_offhand_track[bot_ent].active) {
            const BriefcaseCue& bc = g_briefcase_cue[bot_ent];
            if (bc.active && now_ms >= bc.heard_ms && (now_ms - bc.heard_ms) <= kBriefcaseCueTtlMs) {
                const botbody::Vec3f spray_pt{bc.pos.x, bc.pos.y, bc.pos.z + 28.0f};
                const float dx = spray_pt.x - plan_in.eye.x;
                const float dy = spray_pt.y - plan_in.eye.y;
                const float dz = spray_pt.z - plan_in.eye.z;
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= 25.0f * 25.0f && d2 <= 900.0f * 900.0f &&
                    point_or_line_in_local_smoke(plan_in.eye, spray_pt, now_ms)) {
                    const float fa[3] = {plan_in.eye.x, plan_in.eye.y, plan_in.eye.z};
                    const float fb[3] = {spray_pt.x, spray_pt.y, spray_pt.z};
                    if (trace_shot_line_clear(fa, fb)) {
                        plan_in.smoke_spray_req = true;
                        plan_in.smoke_spray_pt = spray_pt;
                    }
                }
            }
        }
        // Pillars 3-4 + Offensive Launchers:
        // Populate is_offensive_launcher / is_arcing_gl / is_lmg BEFORE seh_has_viable_secondary() (ungated from skill_sheet!).
        plan_in.is_javelin = wm_ptr ? wm_ptr->is_javelin : false;
        plan_in.is_offensive_launcher = wm_ptr ? wm_ptr->is_offensive_launcher : false;
        plan_in.is_arcing_gl = wm_ptr ? wm_ptr->is_arcing_gl : false;
        plan_in.is_lmg = wm_ptr ? wm_ptr->is_mg : false;
        plan_in.gun_window_range_u = g_bot_gun_window_range[bot_ent];
        if (g_profiles[bot_ent].has_style_v2) {
            plan_in.weapon_role = static_cast<std::uint8_t>(g_style_v2[bot_ent].weapon_role);
        } else if (plan_in.is_sniper) {
            plan_in.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_SCOPED_SNIPER);
        } else if (plan_in.is_burst) {
            plan_in.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_PRECISION_DMR_BURST);
        } else if (wm_ptr && wm_ptr->is_mg) {
            plan_in.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_LMG);
        } else if (plan_in.is_shotgun) {
            plan_in.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_SHOTGUN_BUCKSHOT);
        }
        plan_in.objective_pinned =
            ((plan_in.special_flags & botbody::kSpecialFlagPlantDefuse) != 0u) ||
            trace_brain_is_objective_pinned(bot_ent);
        if (snap_ok && snap.alive && plan_in.has_target && plan_in.target_visible && !plan_in.is_air) {
            const bool short_far_check =
                !plan_in.is_sniper && !plan_in.is_launcher && !plan_in.is_shotgun && !plan_in.is_riotshield &&
                plan_in.gun_window_range_u > 100.0f && plan_in.gun_window_range_u < 1500.0f &&
                plan_in.target_dist_sq > (1.35f * plan_in.gun_window_range_u) * (1.35f * plan_in.gun_window_range_u);
            const bool last_stand_needs_gun = last_stand_now && !plan_in.is_c4death &&
                (plan_in.is_riotshield || plan_in.is_launcher || (plan_in.clip_ammo <= 0 && !plan_in.is_reloading));
            if (!plan_in.is_c4death &&
                (plan_in.is_sniper || plan_in.is_javelin || plan_in.is_offensive_launcher ||
                 plan_in.is_lmg || plan_in.is_shotgun || plan_in.is_riotshield || short_far_check ||
                 last_stand_needs_gun)) {
                plan_in.has_viable_secondary = seh_has_viable_secondary(
                    snap.cl_ptr, snap.weapon_id, plan_in.gun_window_range_u,
                    short_far_check ? &plan_in.secondary_longer_reach : nullptr);
            }
            if (plan_in.is_sniper) {
                bool fs_arr_s = false;
                botfire::Phase fs_ph_s = botfire::Phase::kAway;
                const bool fs_s_ok = trace_brain_fire_spot_state(bot_ent, &fs_arr_s, &fs_ph_s);
                const float hv2 = in.velocity.x * in.velocity.x + in.velocity.y * in.velocity.y;
                plan_in.sniper_in_cover =
                    vantage_arrived_hold ||
                    (fs_s_ok && fs_arr_s) ||
                    (corridor_ran && co.goal_status == botbody::kGoalStatusArrived && (stance_pref >= 1 || hold_crouch)) ||
                    (((in.pm_flags & 0x3u) != 0u) && hv2 < 900.0f);
            }
            if (plan_in.target_ent >= 0 && plan_in.target_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) {
                seh_read_target_combat_state(plan_in.target_ent, plan_in.eye, now_ms,
                                             &plan_in.target_reloading, &plan_in.target_firing_at_me);
                if (g_skill_sheet_on) {
                    const auto& tes = eyesg::g_eyes.snap(plan_in.target_ent);
                    if (tes.active && tes.alive) {
                        const float dx = plan_in.origin.x - tes.origin.x;
                        const float dy = plan_in.origin.y - tes.origin.y;
                        const float d2 = dx * dx + dy * dy;
                        if (d2 > 1.0f) {
                            const float inv = 1.0f / std::sqrt(d2);
                            const float yaw_r = tes.viewangles.y * 0.01745329252f;
                            const float dot = (dx * inv) * std::cos(yaw_r) + (dy * inv) * std::sin(yaw_r);
                            plan_in.target_unaware = (dot < 0.35f);
                        }
                    }
                }
            }
        }
        if (g_skill_sheet_on) {
            plan_in.is_shell_reload = wm_ptr ? wm_ptr->is_shell_reload : false;
            plan_in.has_hybrid_optic = wm_ptr ? wm_ptr->has_hybrid_optic : false;
            plan_in.hybrid_magnified = wm_ptr ? wm_ptr->is_alt : false;
            plan_in.has_varzoom = (live_varzoom_stage >= 0) || (wm_ptr ? wm_ptr->has_varzoom : false);
            plan_in.varzoom_stage = (live_varzoom_stage >= 0) ? static_cast<std::int32_t>(live_varzoom_stage) : 0;
            plan_in.in_hard_cover = plan_in.sniper_in_cover || vantage_arrived_hold || hold_crouch || hold_prone ||
                                    legs_at_spot || legs_near_cover_corner;
        }
        botbody::BodyStateOut st_out = g_planner.plan_bot(bot_ent, plan_in, cb, tmp_slot);
        // consume one-shot hit-time ambush turn once first fire-ready VIEW_COMBAT_AIM tick executes!
        if (g_human_gunplay_v2_on && plan_in.has_target && plan_in.target_visible &&
            !plan_in.target_orient_only && tmp_slot.aim_plan.view_tier == botbody::VIEW_COMBAT_AIM &&
            plan_in.target_ent >= 0) {
            eyesg::g_eyes.consume_ambush_turn(bot_ent, plan_in.target_ent);
        }
        if (st_out.want_crouch_advance && !corridor_crouch_busy && !evading_missile) {
            // Track 2D.2: hold crouch immediately so Riot Shield protects feet under fire!
            hold_crouch = true;
        }
        if ((tmp_slot.recoil_plan.enabled & botbody::kRecoilPlanFlagEnabled) != 0u) {
            if (!g_human_gunplay_v2_on || read_dvar_int("bots_viewkick_fix", 1) != 0) {
                tmp_slot.recoil_plan.enabled |= botbody::kRecoilPlanFlagPauseDecayFix;
            }
        }
        note_view(bot_ent, in, tmp_slot.aim_plan.view_tier, g_planner.stats().view_holds != holds,
                  g_planner.stats().view_reseeds != reseeds, mover_turns);

        // Native Offhands:
        // 50 ms ballistic solver, locked-anchor moving re-aim, State-18 cook, throwback & flush-cover!
        step_native_offhand_50ms(bot_ent, now_ms, snap_ok, snap, in, tmp_slot,
                                 want_throwback, &tb_out, evading_missile,
                                 g_mantle_fix_on && link_active_now);
        if (g_native_offhand_on && (now_ms - g_offhand_hb_ms) >= 20000) {
            g_offhand_hb_ms = now_ms;
            log_offhand_report("hb", "periodic");
        }

        // breakable glass melee override (VIEW_COMBAT_AIM + kCombatBtnMelee + 0x7ff)
        // Uses high-bit glass pulse_gen (0x80000001+) so it never collides with g_planner's 1..N pulse_gen!
        if (corridor_ran) {
            if (co.want_glass_melee) {
                if ((g_glass_pulse_gen[bot_ent] & 0x80000000u) == 0u) {
                    g_glass_pulse_gen[bot_ent] = 0x80000000u;
                }
                botcorridor::apply_glass_melee_override(co, in.eye, tmp_slot, g_glass_pulse_gen[bot_ent]);
                tmp_slot.btn_cmd.melee_charge_dist = 0u;
            }
            st_out.goal_status = co.goal_status;
            st_out.body_flags |= co.body_flags;
            st_out.link_kind = co.link_kind;
        }

        // Keep Eyes kill_confirm_delay armed ONLY when C+ body fires on a fire-ready target
        // (never arm on_fire/kill_tail during kVisOrientOnly).
        if (st_out.firing_now && in.target_ent >= 0 && !in.target_orient_only) {
            eyesg::g_eyes.on_fire(bot_ent, in.target_ent, now_ms);
        }

        // Write ONLY planner-owned fields (enabled, slot_gen, aim_plan, btn_cmd, recoil_plan, offhand_cmd) into live slot
        // (NEVER overwrite aim_state, btn_state, recoil_state, or offhand_exec — owned exclusively by 3 ms bottickfix.dll!)
        __try {
            sl->enabled = tmp_slot.enabled;
            sl->slot_gen = tmp_slot.slot_gen;
            sl->aim_plan = tmp_slot.aim_plan;
            sl->btn_cmd = tmp_slot.btn_cmd;
            sl->recoil_plan = tmp_slot.recoil_plan;
            sl->offhand_cmd = tmp_slot.offhand_cmd;
            sl->hold_crouch_until_ms = last_stand_now ? 0u : holdcrouch::until_ms(hold_crouch, hold_prone, now_ms);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&g_seh_faults);
            Scr_AddInt(0);
            return true;
        }
        step_mover_seed(bot_ent, in, tmp_slot.aim_plan.view_tier, mover_turns);

        // Record live aimSpreadScale (ps+0x37c) telemetry probe during combat for Stage 4A A/B
        if (snap_ok && snap.alive && tmp_slot.aim_plan.view_tier == botbody::VIEW_COMBAT_AIM) {
            if (snap.ads_frac >= 1.0f) {
                ++g_ads_spread_samples;
                g_ads_spread_sum += static_cast<double>(snap.aim_spread_scale);
            } else {
                ++g_hip_spread_samples;
                g_hip_spread_sum += static_cast<double>(snap.aim_spread_scale);
            }
        }

        g_last_state[bot_ent] = st_out;
        g_last_mover_goal_seq[bot_ent] = mover_goal_seq;
        g_last_corridor_order[bot_ent] = corridor_order;
        boxg::bot_step_end(now_ms);
        const long long us = micros() - t0;
        frame_cost_add(us);
        g_us_total += us;
        if (us > g_us_worst) g_us_worst = us;

        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBodyStateV1) {
        // (op, bot_ent) -> [ok, goal_status, body_flags, firing_now, ads_now, target_ent, aim_err_deg, link_kind]
        ++g_state_calls;
        const int bot_ent = eyesg::opt_int(1, -1);
        botbody::BodyStateOut st{};
        if (bot_ent >= 0 && bot_ent < static_cast<int>(botbody::kBotBodyMaxSlots)) {
            st = g_last_state[bot_ent];
            if (botbody::BotBodySlot* sl = slot_ptr(bot_ent)) {
                __try {
                    st.aim_err_deg = sl->aim_state.last_aim_err_deg;
                    if (sl->btn_state.melee_active_pieces > 0u) {
                        st.body_flags |= botbody::kBodyFlagMeleeActive;
                    }
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    InterlockedIncrement(&g_seh_faults);
                }
            }
        }
        Scr_MakeArray();
        Scr_AddInt(st.ok ? 1 : 0);                      Scr_AddArray();  // [0] ok
        Scr_AddInt(static_cast<int>(st.goal_status));   Scr_AddArray();  // [1] goal_status
        Scr_AddInt(static_cast<int>(st.body_flags));    Scr_AddArray();  // [2] body_flags (b3 = c++_melee_active)
        Scr_AddInt(st.firing_now ? 1 : 0);              Scr_AddArray();  // [3] firing_now
        Scr_AddInt(st.ads_now ? 1 : 0);                 Scr_AddArray();  // [4] ads_now
        Scr_AddInt(st.target_ent);                      Scr_AddArray();  // [5] target_ent
        Scr_AddFloat(st.aim_err_deg);                   Scr_AddArray();  // [6] aim_err_deg
        Scr_AddInt(static_cast<int>(st.link_kind));     Scr_AddArray();  // [7] link_kind
        Scr_AddInt(st.want_secondary_swap ? 1 : 0);     Scr_AddArray();  // [8] Track 2D.2 want_secondary_swap
        Scr_AddInt(static_cast<int>(st.swap_reason));   Scr_AddArray();  // [9] Track 2D.2 swap_reason (0..4)
        return true;
    }

    if (op == BotOp::kBodyStatusV1) {
        const auto& st = g_planner.stats();
        botbody::BotBodyApiV5* api = resolve_api();
        std::uint64_t db_holds = 0u;
        std::uint64_t tier_tot[botbody::VIEW_TIER_COUNT] = {};
        std::uint64_t pulses_exec = 0u;
        std::uint64_t melee_exec = 0u;
        std::uint64_t vk_shots = 0u;
        read_total_exec_telemetry(&db_holds, tier_tot, &pulses_exec, &melee_exec, &vk_shots);
        std::uint64_t oh_throws = 0u, oh_dumps = 0u, oh_s21 = 0u;
        read_total_offhand_exec_telemetry(&oh_throws, &oh_dumps, &oh_s21);
        const auto& ost = g_offhand.stats();
        const auto& cst = g_corridor.stats();
        const auto& jst = g_jump.stats();
        const double hip_avg = g_hip_spread_samples ? (g_hip_spread_sum / static_cast<double>(g_hip_spread_samples)) : 0.0;
        char buf[768];
        std::snprintf(buf, sizeof(buf),
                      "on %d api %d corr %d fm %d imp %d trav %d oh %d curve %u cvm %u plans %llu ff %llu lblk %llu semi %llu melee %llu "
                      "ryield %llu hlock %llu ktail %llu db %llu vkshots %llu "
                      "csteps %llu carr %llu cbad %llu cbpr %llu/%llu cproc %llu/%llu cglass %llu "
                      "ijump %llu/%llu/%llu/%llu ihurt %llu ifail %llu ifall %llu itr %llu "
                      "ohs %llu/%llu/%llu/%llu/%llu/%llu/%llu "
                      "hip_spr %.2f(%llu) seh %ld us %lld worst %lld",
                      g_native_body_on ? 1 : 0, api ? 1 : 0,
                      g_native_corridor_on ? 1 : 0, g_fast_move_on ? 1 : 0,
                      g_impromptu_jump_on ? 1 : 0, g_impromptu_traversal_on ? 1 : 0,
                      g_native_offhand_on ? 1 : 0,
                      g_planner.config().curve_mode, g_planner.config().combat_view_mode,
                      static_cast<unsigned long long>(st.plans),
                      static_cast<unsigned long long>(st.ff_blocks),
                      static_cast<unsigned long long>(st.launcher_blocks),
                      static_cast<unsigned long long>(st.semi_pulses),
                      static_cast<unsigned long long>(st.melee_pulses),
                      static_cast<unsigned long long>(st.remote_yields),
                      static_cast<unsigned long long>(st.hard_locks),
                      static_cast<unsigned long long>(st.kill_tail_plans),
                      static_cast<unsigned long long>(db_holds),
                      static_cast<unsigned long long>(vk_shots),
                      static_cast<unsigned long long>(cst.steps),
                      static_cast<unsigned long long>(cst.arrivals),
                      static_cast<unsigned long long>(cst.bad_paths),
                      static_cast<unsigned long long>(cst.bpr_arms),
                      static_cast<unsigned long long>(cst.bpr_ok),
                      static_cast<unsigned long long>(cst.proc_links),
                      static_cast<unsigned long long>(cst.proc_ok),
                      static_cast<unsigned long long>(cst.glass_melees),
                      static_cast<unsigned long long>(jst.accept_peek),
                      static_cast<unsigned long long>(jst.accept_hurdle),
                      static_cast<unsigned long long>(jst.accept_bend),
                      static_cast<unsigned long long>(jst.accept_rail),
                      static_cast<unsigned long long>(jst.rej_trigger_hurt),
                      static_cast<unsigned long long>(g_impromptu_fail),
                      static_cast<unsigned long long>(g_impromptu_fall_dmg),
                      static_cast<unsigned long long>(trace_jump_live_count()),
                      static_cast<unsigned long long>(ost.solves_requested),
                      static_cast<unsigned long long>(ost.solves_accepted),
                      static_cast<unsigned long long>(oh_throws),
                      static_cast<unsigned long long>(ost.cancels_issued),
                      static_cast<unsigned long long>(oh_dumps),
                      static_cast<unsigned long long>(oh_s21),
                      static_cast<unsigned long long>(g_offhand_self_harm),
                      hip_avg, static_cast<unsigned long long>(g_hip_spread_samples),
                      g_seh_faults, g_us_total, g_us_worst);
        Scr_AddString(buf);
        return true;
    }

    return false;
}
