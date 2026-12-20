#pragma once
// botnav_brain.hpp -- Wave 5a Pure Engine-Free C+20 Native Tactical Brain
// (Drives, Personality & Guardrailed Emergence v2 —
//  air-streak shelter tradeoffs, personality weighting, and team momentum).
//
// Zero Windows/IW5 headers, zero heap allocations on hot tick_team() / decide_bot() paths,
// deterministic splitmix64 match-seeded PRNG, pure LF, MSVC /O2 /W4 /WX clean, float32 x87check-clean.
//
// Structural Anti-Cheat Boundary:
//   BrainEngine reads ONLY const BtzGraph*, const BeliefEngine* (admitted sightings, cues, death_heat,
//   per-slot prob[ctx][e][Z]), public HUD MatchStateIn, ObjectiveDescriptor[32], and honest per-bot
//   BotBrainIn. Zero methods accept hidden enemy coordinates!
//
// Live cover (off by default): set_live_cover() takes a trace callback. Its lines start
//   where belief last SAW an enemy (last_sighting) and end at a spot the bot could retreat to. Nothing else goes in.
// Hold cover (off by default, its own switch): set_hold_cover() takes the same callback. A bot
//   holding a site, flag or lane moves to a hidden spot near its post, but only if it still sees what it guards.
// Low-clip reload (off by default): set_low_clip_reload(). The game reloads an empty clip by itself
//   (0x42ced0). This tops up a low one between fights, and keeps the bot from sprinting meanwhile: a sprint cancels it.
// Gun switch-back (off by default): set_gun_swap_back(). A bot on a sidearm, or on the gun it
//   took for a narrow doorway, goes back to its main gun between fights. It also does not swap one close-range gun for
//   another at a doorway.
// Kept airstrike: UAVs are always unblocked (Killstreaks Phase 1A); set_frag_past_strike()
//   (off by default) lets a bot throw a frag while keeping its airstrike.
// Route splitting, attack roles, corner pace, goal-flip fixes, and S&D playtest fixes are permanent core behavior
// (graduated default-ON with dead OFF branches pruned).
// No empty goal (off by default): set_no_empty_goal(). If a bot has no other goal, and its own
//   area is on its bad list, it goes to the nearest other area that isn't. If there's none, it makes no decision, and
//   asks again after 500 ms. Off: its goal is (0, 0, 0).
// Nearest area (off by default): set_nearest_zone(). A bot whose area isn't known decides from
//   the area with the nearest centre. Off: it decides as if it stood in area 0. Areas whose height range holds the bot
//   (48 units either way, the brain's height tolerance at a mine spot) come first, so the nearest centre on another
//   floor isn't taken while one on its own floor is there. If none holds it, every area counts.
// Keep the mine spot (off by default): set_keep_mine_spot(). A bot in its
//   holdout keeps the first spot and direction for its mine, instead of searching again in every decision. It's kept until
//   the mine is placed, the holdout's area or kind changes, it has no mine, it dies or spawns, or a round starts. At the spot, its
//   goal stays the spot until it can place the mine (free hands, and 1.5 s after its last action). Off, it's cover at once, and the
//   spot again over 72 units away. LIMIT: after the first mine in a life, it's as today. It changes no score.
//   NOT DONE: ending it after a bad path, and leaving that spot out for 12 s. That needs the goal number in the mover's
//   answer (2.1 (b)). So it must stay off until then.
// Breach wait (off by default): set_breach_wait(). The wait's clock starts
//   when the bot arrives, and its waiting area stays the same. The walk may take 1.5 times its expected time and 2 s, at
//   most 10 s. A longer walk ends the wait and never makes it push. After arriving, only its push, its time, the end of the
//   danger, a must-do goal, an urgent goal that wins the roll or a bad path end it. A partner has the same target and is
//   waiting there or pushing. If nobody comes, it pushes alone if the area is still dangerous, as today. NOT DONE: the
//   arrival and bad path must be answers for this goal's number (2.1 (b)). So it must stay off until then.
//
// Canonical Team Convention:
//   0 = neutral/none, 1 = axis (team_ctx = 0), 2 = allies (team_ctx = 1).

#include "bot_body_abi.hpp"
#include "botnav_belief.hpp"
#include "botnav_btz.hpp"
#include "botnav_fire_use.hpp"
#include "botnav_opening.hpp"
#include "botnav_route_split.hpp"
#include "botnav_sky.hpp"
#include "botnav_sky_shadow.hpp"
#include "botnav_kit_change.hpp"
#include "botnav_buddy.hpp"
#include "botnav_skill_sheet.hpp"
#include "botnav_mode_strategy.hpp"
#include "botnav_tactical_pos.hpp"
#include "botnav_tactical_utility.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace botbrain {

using Vec3f = botnav::belief::Vec3f;
using BtzGraph = botnav::btz::BtzGraph;
using BeliefEngine = botnav::belief::BeliefEngine;

constexpr uint32_t kMaxBots = botbody::kBotBodyMaxSlots;  // 18
static_assert(kMaxBots == static_cast<uint32_t>(botsky::kMaxBots));
constexpr uint32_t kMaxObjectives = 32u;                  // handles Kill Confirmed tag bursts
constexpr uint32_t kMaxCandidates = 24u;
constexpr uint8_t  kNoZone = botnav::btz::kNoZone;        // 0xFF
constexpr uint16_t kWalkUnreachable = botnav::btz::kWalkUnreachable;

// Canonical IW5 team_id (identical to gclient_s::team & botnav_belief.hpp)
constexpr int kTeamNone   = 0;
constexpr int kTeamAxis   = 1;
constexpr int kTeamAllies = 2;

// Exact 20 archetypes matching botwarfare/src/maps/mp/bots/_bot_personality.gsc (personality-roster-rebalance.md v2.1)
enum ArchetypeId : uint8_t {
    ARCH_RUSHER        = 0,
    ARCH_CAMPER        = 1,
    ARCH_SNIPER        = 2,
    ARCH_QUICKSCOPER   = 3,
    ARCH_DEMOLITIONIST = 4,
    ARCH_RAMBO         = 5,
    ARCH_SWEAT         = 6,
    ARCH_ACTUAL_BOT    = 7,
    ARCH_TEAMPLAYER    = 8,
    ARCH_COWARD        = 9,
    ARCH_LOUDMOUTH     = 10,
    ARCH_STREAMER      = 11,
    ARCH_GREMLIN       = 12,
    ARCH_RIFLEMAN      = 13,
    ARCH_LURKER        = 14,
    ARCH_POINTMAN      = 15,
    ARCH_HEAVY         = 16,
    ARCH_MARKSMAN      = 17,
    ARCH_RAT           = 18,
    ARCH_FEMBOY        = 19,
    ARCH_COUNT         = 20,
};

// Matchmaking-style Lobby Chemistry Envelope (5 modes, mode-/map-aware auto-roll + deterministic override)
enum LobbyChemistry : uint8_t {
    CHEM_BALANCED           = 0,  // grounded balanced cast
    CHEM_TURF_WAR_BLITZ     = 1,  // aggressive push/breach heavy
    CHEM_TACTICAL_CROSSFIRE = 2,  // tactical lanes/overwatch heavy, rare one-offs
    CHEM_POWDER_KEG_RIVALRY = 3,  // chaotic one-offs + high grudge/ripple/temp
    CHEM_SIEGE_CLASH        = 4,  // asymmetric: one team Blitz/Swarm, opposing team Fortress/Tactical (flips on round)
    CHEM_COUNT              = 5,
};

// Guardrail-safe in-team interaction tuning per Lobby Chemistry (personality-roster-rebalance.md §3.3).
// Breach nudge is strictly ADDITIVE (+/-5..6) and Softmax temp stays strictly inside the 0.78 pruning floor!
struct ChemistryTuning {
    float   breach_score_nudge;
    int32_t breach_stage_ms;
    float   hype_mult;
    float   shock_mult;
    float   grudge_mult;
    float   softmax_temp_scale;
};

// ---- Live cover and hold cover ----
// Does something solid stop a shot from a to b? The glue answers with the game's own trace, no bodies.
enum class ShotLine : uint8_t {
    Open    = 0,  // nothing solid in the way. Glass and chain-link fences do not hide a bot, so they are Open.
    Blocked = 1,
    Unknown = 2,  // the line starts inside something solid, or the trace failed
};
using ShotLineFn = ShotLine (*)(const Vec3f& from, const Vec3f& to, void* user);

// What a line is for: could an enemy see this spot (kHide), or could the bot see something from it (kLook)? Both go
// from the one who looks. The callback can read it with line_kind(), so that the hedge and blind list can follow
// another rule for each kind (vegetation & cover checks).
enum class LineKind : uint8_t { kHide = 0, kLook = 1 };

// Lab only: a hiding spot was taken, or kept after a new check (kTaken), or a bot stays at its post because the post is
// hidden already (kPost). Every one of `points` should be hidden from `eye`. Off (null) unless the glue sets it. It
// must not change anything that the brain reads.
enum class SpotAudit : uint8_t { kTaken = 0, kPost = 1 };
constexpr uint32_t kSpotAudits = 2u;
using SpotAuditFn = void (*)(uint32_t use, SpotAudit what, const Vec3f& eye, const Vec3f* points, uint32_t n,
                             void* user);
// Diagnostic cover timer (behind bots_frame_cost 1). Both null when off: zero clock reads.
using CoverNowFn = long long (*)(void* user) noexcept;
using CoverNoteFn = void (*)(uint32_t use, int32_t now_ms, long long us, bool is_search, void* user) noexcept;

constexpr int32_t  kCoverSightingMaxMs = 5000;   // an older sighting says too little about where the enemy is
constexpr int32_t  kCoverKeepMs = 2000;          // a result is reused this long...
constexpr float    kCoverThreatMoved = 96.0f;    // ...unless the enemy was seen this far from where it was checked
constexpr uint16_t kCoverMaxWalkDs = 60u;        // same reach as query_cover's retreat
constexpr float    kCoverMinEnemyDist = 200.0f;  // never hide next to the enemy
constexpr float    kCoverCrowdDist = 48.0f;      // a spot a teammate already took
constexpr float    kCoverEnemyEyeZ = 60.0f;      // standing view height
constexpr float    kCoverHeadZ = 44.0f;          // the crouched bot (its view height is 40)
constexpr float    kCoverChestZ = 28.0f;
constexpr float    kCoverGoalRadius = 16.0f;     // the spot was checked at one point, so stand on it
constexpr uint32_t kCoverMaxPoints = 8u;         // nearest stored cover points first...
constexpr uint32_t kCoverMaxCentres = 4u;        // ...then the nearest area centres: at most 24 traces a search
constexpr uint32_t kCoverFrameTraces = 48u;      // for all bots together in one frame, retreats and holds
constexpr int32_t  kCoverDwellMs = 3000;         // a bot keeps a spot it picked this long, whoever is seen next
constexpr int32_t  kCoverForgetMs = 1500;        // not asked for this long: that retreat or hold is over
constexpr float    kHoldMaxDist = 400.0f;        // a hold spot is at most this far from today's spot...
constexpr uint16_t kHoldMaxWalkDs = 25u;         // ...and this short a walk, there and back
constexpr float    kHoldSameSpot = 24.0f;        // nearer than this, it is today's spot
constexpr float    kHoldEyeZ = 40.0f;            // the crouched holder's view height...
constexpr float    kHoldGuardZ = 60.0f;          // ...must see a standing player's head at the guarded point
constexpr uint32_t kHoldMaxSpots = 7u;           // 3 traces each, and 2 for today's spot: at most 23 a search
constexpr int32_t  kHoldOffMs = 12000;           // after a hold spot it could not reach, today's spot for this long
constexpr int32_t  kBombPeekCadenceMs = 4000;    // S&D planted-bomb cover peek cadence (< 5 s defuse, bots_sd_fix)
constexpr int32_t  kBombPeekWindowMs = 1200;     // S&D planted-bomb peek duration out of cover (bots_sd_fix)
constexpr float    kBombPeekGuardZ = 32.0f;      // crouched defuser torso/head height checked by bomb peek (bots_sd_fix)
constexpr uint16_t kSdOverlookMaxWalkDs = 60u;   // max walk/drop reach from high-ground overlook down to site (bots_sd_fix)
constexpr float    kWatchDangerWarm = 0.08f;     // /4: unclipped top_watcher_zone danger bar (1v1..6v6)
constexpr int32_t  kWatchLaneHoldMs = 5000;      // Pillar 5b: anti-sprinkler holdout lane stickiness timer
constexpr float    kSmokeChokeLocalOverwatch = 0.40f;  // localized single-watcher choke overwatch bar
constexpr float    kSmokeChokeKillboxBar = 0.85f;      // active killbox choke smoke bar
constexpr float    kSmokeChokeMaxWidthU = 180.0f;      // narrow choke threshold (excludes open courtyards)

// ---- Low cover on the way to a goal ----
// The plan's own numbers are in botnav_fire_spot.hpp. These are my starting values, and calibration may change them.
constexpr float    kFireReach = 500.0f;        // a spot is at most this far from the bot...
constexpr uint16_t kFireWalkDs = 25u;          // ...and this short a walk...
constexpr uint16_t kFireDetourDs = 15u;        // ...and the way to the goal's area by way of it is this much longer
constexpr float    kFireMinEnemyDist = 250.0f;
constexpr float    kFireAtSpot = 24.0f;        // arrived, and this near the spot: the mover means the spot
constexpr uint32_t kFireSpareLines = 8u;       // of a frame's 48 lines, kept for live and hold cover (section 4.2)
constexpr float    kFireLookZ = 50.0f;         // it looks this far above the enemy place's feet

// ---- Sky guns (anti-air launcher / LMG targeting) ----
constexpr float    kSkyEyeZ = 60.0f;             // standing eye height for clear line to aircraft
constexpr float    kSkyMinExposure = 0.5f;       // candidate zone sees the sky
constexpr float    kSkyCoverMaxExposure = 0.35f; // cover zone hidden from aircraft
constexpr float    kAttackHeliRangeU = 3700.0f;  // _helicopter.gsc cantarget_turret targeting range
constexpr int32_t  kSkySpotProbeMs = 500;        // throttle per-bot visual spot probes on silent aircraft
constexpr uint16_t kSkyMaxWalkDs = 40u;          // 4 s reach for launcher spot search (botsky::kMaxWalkMs)
constexpr int32_t  kSkyReuseMs = 2000;           // reuse a spot search result up to 2 s
constexpr uint32_t kSkyMaxTrySpots = 2u;         // try at most 2 spots at a time
constexpr float    kSkyAtSpotDist = 64.0f;       // within this of picked spot -> at spot
constexpr uint16_t kSkyGunnerMaxWalkDs = 80u;    // 8 s reach for gunners (plan 3.5)
constexpr int32_t  kSkyGunLostMaxMs = 500;       // 0.5 s blocked-line after-fire tail for gunners

// ---- Low-clip reload ----
constexpr int32_t kTopUpQuietMs = 3000;   // after an enemy was in sight, or a hit
constexpr int32_t kTopUpStartMs = 700;    // a press that has started no reload by then did nothing...
constexpr int32_t kTopUpRetryMs = 10000;  // ...and is not repeated at the same clip for this long

// ---- Gun switch-back ----
constexpr int32_t kSwapBackQuietMs = 3000;  // bots_reflex_swap_back_ms: after an enemy was in sight, or a hit
constexpr int32_t kSwapBackRetryMs = 5000;  // the script's gun flags are up to 1 s old, so do not ask again at once

// ---- Attack roles (route split) ----
constexpr float    kJoinPressMin = 18.0f;      // a flanker's extra score for a fight a teammate presses: 18 to 28
constexpr float    kJoinPressMore = 10.0f;
constexpr uint16_t kPressThrowDs = 30u;        // a presser's flash or stun, this close to the target area...
constexpr float    kPressThrowEnemies = 0.30f; // ...if this many enemies are expected there...
constexpr int32_t  kPressThrowMs = 8000;       // ...and at most this often
constexpr float    kWaitPush = 0.28f;          // expected enemies behind a nearby exit: wait for them...
constexpr float    kWaitGone = 0.15f;          // ...until fewer than this are expected there...
constexpr int32_t  kWaitMinMs = 2500;          // ...or 2.5 to 6 s are over (longer for campers, shorter for the restless)
constexpr int32_t  kWaitMoreMs = 3500;
constexpr int32_t  kWaitAgainMs = 10000;       // then not again for this long

// ---- Corner pace (hot-corner approach) ----
constexpr float kPressSlowU = 120.0f;      // how near the way into a dangerous area a bot slows down
constexpr float kFlankSlowU = 240.0f;
constexpr float kSliceSlowU = 260.0f;      // 260 to 350, more for a bot with composure
constexpr float kSliceSlowMoreU = 90.0f;
constexpr float kSlowKeepU = 60.0f;        // and speeds up again only this much further away

// 5 Generic Spatial Objective Primitives (covering Wave 5a war/dm/conf/dom/sd + all 11 Wave 5b modes)
enum ObjectiveKind : uint8_t {
    OBJ_NONE             = 0,
    OBJ_CAPTURE_ZONE     = 1,  // dom A/B/C, hq/koth hill, grnd, gtnw
    OBJ_INTERACT_POINT   = 2,  // sd/sab/dd bomb plant & defuse, care-package/crates
    OBJ_COLLECT_ITEM     = 3,  // conf dog tags, dropped ctf/tdef flag
    OBJ_ESCORT_CARRIER   = 4,  // ctf/oneflag/tdef carrier, vip, bomb carrier
    OBJ_SURVIVE_HUNT     = 5,  // war, dm, infect, oic, gun, arena
    OBJ_FRONTLINE_ANCHOR = 6,  // WaW twar locked adjacent frontline anchor (NEVER a capture target!)
};

// ObjectiveDescriptor::obj_flags
constexpr uint32_t kObjFlagContested       = 1u << 0;
constexpr uint32_t kObjFlagIsDefuse        = 1u << 1;
constexpr uint32_t kObjFlagRequiresCarrier = 1u << 2;
constexpr uint32_t kObjFlagNoRespawnHolder = 1u << 3;
constexpr uint32_t kObjFlagDefensePost     = 1u << 4;  // S&D site defender / live HQ holder role gate!
constexpr uint32_t kObjFlagEnemyOnly       = 1u << 5;  // Wave 5b: skip own team on OBJ_COLLECT_ITEM (home CTF flag)
constexpr uint32_t kObjFlagFriendlyOnly    = 1u << 6;  // Wave 5b: skip !friendly_car on OBJ_ESCORT_CARRIER (vip/tjugg anti-cheat!)
constexpr uint32_t kObjFlagDroppedBomb     = 1u << 7;  // S&D dropped bomb (bots_sd_fix): distinguishes from KC dog tags
constexpr uint32_t kObjFlagBlitzAxis       = 1u << 8;  // WaW twar: Axis holds active Blitzkrieg momentum surge
constexpr uint32_t kObjFlagBlitzAllies     = 1u << 9;  // WaW twar: Allies holds active Blitzkrieg momentum surge

struct ObjectiveDescriptor {
    ObjectiveKind kind = OBJ_NONE;
    uint8_t       zone_id = kNoZone;
    uint8_t       deliver_zone = kNoZone;
    uint8_t       owner_team = kTeamNone;  // 0=neutral, 1=axis, 2=allies
    Vec3f         pos{};
    Vec3f         deliver_pos{};
    float         radius = 64.0f;
    float         progress_01 = 0.0f;
    float         urgency = 0.5f;          // 0..1
    uint32_t      obj_flags = 0u;
    int32_t       carrier_ent = -1;
    int32_t       expire_ms = 0;           // remaining ms (e.g. bomb fuse / tag timer)
    uint8_t       min_def = 0u;
    uint8_t       max_atk = 4u;
};

// MatchStateIn::mode_flags
constexpr uint32_t kModeFlagTeambased   = 1u << 0;
constexpr uint32_t kModeFlagFiniteLives = 1u << 1;  // S&D / OIC / Arena
constexpr uint32_t kModeFlagFixedSpawns = 1u << 2;  // S&D / CTF / SAB / DD / DOM opening
constexpr uint32_t kModeFlagBombPlanted = 1u << 3;
constexpr uint32_t kModeFlagHardcore    = 1u << 4;  // IW5 g_hardcore != 0 (no teamplayercardsplash announcer)

// Read-only S&D + objective-carrier snapshot for Quiet Approach (pre-plant & post-plant).
struct SdQuietState {
    bool  valid = false;
    bool  planted = false;
    float bomb_timer_s = 45.0f;
    float clock_left_s = 120.0f;
    bool  is_attacker = false;
    bool  is_defender = false;
    bool  carrying_obj = false;
};

struct MatchStateIn {
    int32_t  now_ms = 0;
    uint32_t mode_flags = kModeFlagTeambased;
    int32_t  score_axis = 0;
    int32_t  score_allies = 0;
    int32_t  score_limit = 75;
    int32_t  time_left_ms = 600000;
    int32_t  time_limit_ms = 600000;
    int32_t  round_num = 1;
    int32_t  alive_axis = 0;
    int32_t  alive_allies = 0;
    int32_t  total_axis = 0;
    int32_t  total_allies = 0;
    // Per-team enemy air-streak threat intensity: 0=none, 1=harrier/heli, 2=ac130/reaper/pavelow
    uint8_t  enemy_airstreak_axis = 0u;
    uint8_t  enemy_airstreak_allies = 0u;
    int32_t  bomb_left_ms = 0;
};

// Equipment & streak bitmasks (matched 1:1 with brain_profile_v2 / brain_equip_v1)
constexpr uint32_t kEquipFrag      = 1u << 0;
constexpr uint32_t kEquipFlashStun = 1u << 1;
constexpr uint32_t kEquipSmoke     = 1u << 2;
constexpr uint32_t kEquipMine      = 1u << 3;  // claymore / betty
constexpr uint32_t kEquipC4        = 1u << 4;
constexpr uint32_t kEquipTrophy    = 1u << 5;
constexpr uint32_t kEquipTi        = 1u << 6;
constexpr uint32_t kEquipRadar     = 1u << 7;
constexpr uint32_t kEquipThermal   = 1u << 25;  // Smoke v2 (nav 3314): brain_equip_v1 packed bit 25 active thermal optic

constexpr uint32_t kStreakUav      = 1u << 0;
constexpr uint32_t kStreakAirstrike = 1u << 1;
constexpr uint32_t kStreakChopper  = 1u << 2;
constexpr uint32_t kStreakCarePkg  = 1u << 3;
constexpr uint32_t kStreakSupport  = 1u << 4;

// GSC Effect Sink Actions (polled via brain_action_v1)
enum BrainActionKind : uint8_t {
    ACT_NONE             = 0,
    ACT_THROW_FRAG       = 1,
    ACT_THROW_TACTICAL   = 2,  // param_int: 0=flash/stun, 1=smoke
    ACT_PLACE_MINE       = 3,  // param_int: yaw_deg
    ACT_CALL_STREAK      = 4,  // param_int: streak bit
    ACT_SHOOT_AIRSTREAK  = 5,
    ACT_SWITCH_SECONDARY = 6,
    ACT_INTERACT_USE     = 7,  // param_int: hold_ms (S&D plant/defuse, crate)
    ACT_RELOAD           = 8,
    ACT_SWITCH_PRIMARY   = 9,  // back to the main gun (_bot_episode.gsc picks it)
};

struct BrainActionOut {
    BrainActionKind kind = ACT_NONE;
    Vec3f           target_pt{};
    int32_t         target_ent = -1;
    int32_t         param_int = 0;
    uint32_t        action_seq = 0u;
};

struct BotProfileIn {
    ArchetypeId archetype = ARCH_RUSHER;
    uint8_t     skill_band = 3u;
    uint32_t    equip_mask = 0u;
    uint32_t    streak_ready_mask = 0u;
    int32_t     streak_count = 0;
    bool        has_cqc_secondary = false;
    // Gun switch-back: the gun currently in hand, from script once a second (brain_equip_v1 bits 21 to 23)
    bool        holding_secondary = false;   // a pistol or machine pistol, or the gun it took for a narrow doorway
    bool        main_gun_ready = false;      // the gun to go back to is carried and has ammo
    bool        holding_close_gun = false;   // a pistol, machine pistol or shotgun
    bool        has_aa_launcher = false;
    bool        is_bomb_carrier = false;
    uint8_t     role_override = 0u;  // 0=auto, 1=force_defend_post (e.g. S&D defender)
    // Anti-air LMG: LMG with mag >= 75, loaded, in hands or main gun ready (brain_equip_v1 b24)
    bool        has_sky_lmg = false;
    // Smoke v2 (nav 3314): active thermal optic in hands (brain_equip_v1 packed bit 25)
    bool        has_thermal = false;
    // Living Bots (D2): Unc never_tilts (Steadiness >= 94, botnav_skill_sheet.hpp:491)
    bool        never_tilts = false;
};

// Honest per-bot 50 ms input bundle (ZERO hidden enemy coordinates!)
struct BotBrainIn {
    int32_t  now_ms = 0;
    bool     alive = false;
    bool     remote_or_dead = false;
    int      team = kTeamNone;       // 0=none, 1=axis, 2=allies
    Vec3f    origin{};
    uint8_t  my_zone = kNoZone;
    int32_t  health = 100;
    float    ammo_frac = 1.0f;       // 0..1 current clip fraction
    bool     has_blindeye = false;   // DB3 ps+0x4F0 & 0x20
    bool     has_assassin = false;   // DB3 ps+0x4F0 & 0x10 (specialty_coldblooded: thermal ride immunity)
    bool     has_target = false;     // admitted Eyes live contact
    int32_t  visible_enemies = 0;    // count of admitted Eyes visible enemies
    bool     corridor_arrived = false;
    bool     corridor_bad_path = false;
    bool     is_bomb_carrier = false;
    bool     holding_secondary = false;
    bool     in_hands_busy = false;
    // Low-clip reload: real ammo numbers of the gun in hand (ammo_frac is not a share of the clip).
    // clip_size 0: not known, so no low-clip reload. Akimbo: both clips together, in clip_ammo and clip_size.
    int32_t  clip_ammo = 0;
    int32_t  clip_size = 0;
    int32_t  reserve_ammo = 0;
    bool     reload_by_shell = false;
    int32_t  reload_ms = 0;          // a reload with rounds left in the clip; 0: not known
    bool     is_reloading = false;
    bool     is_sprinting = false;
    bool     is_riotshield = false;  // attack roles: the gun in hand is a riot shield, so the bot presses
    bool     vantage_hold_active = false;  // bots_tact_vantages: TacticalPosManager VantageHoldState active
    bool     vantage_rotate_now = false;   // bots_tact_vantages: post-duck damage-burn rotation trigger
    float    gun_window_range = 1050.0f;   // bots_tact_vantages: GunReachCache range_for_optic() (zero hardcoded guns)
    int32_t  tact_offangle_0_100 = 50;     // bots_tact_vantages: skill_sheet Game-sense dial (0 = basic in-room standing only)
    int32_t  sky_lock_ms = botsky::kDefaultLockWindowMs;  // bots_sky_shadow: actual launcher raise+ADS+lock duration ms
    // Noise v2 Sec 3.5 #4 (bots_hearing_v2=0): personal local-only heard cue from native 5 Hz ear (zero Belief writes)
    bool     has_ear_cue = false;
    Vec3f    ear_cue_pos{};
    uint8_t  ear_cue_zone = kNoZone;
    int32_t  ear_cue_rel = 0;
    int32_t  ear_cue_ms = -100000;
    // Wave B: teammate-blocking signals from CorridorStepper / body_glue (MateBlockSignal)
    bool     mate_blocked_behind = false;
    bool     mate_blocked_at_goal = false;
    int32_t  mate_blocker_ent = -1;
    int32_t  mate_blocked_ms = 0;
    bool     blocking_teammate = false;
    int32_t  blocked_mate_ent = -1;
    Vec3f    blocked_mate_pos{};
    int32_t  blocking_mate_ms = 0;
    // (Option B): out-of-range SMG/shotgun stalker target zone (1 = none).
    int16_t  oor_stalk_zone = -1;
    bool     on_ladder = false;            // (pm_flags & 0x8u) != 0u
    bool     recent_upward_climb = false;  // within 5 s of topping out an upward ladder/catch
#ifdef BRAIN_MUTANT_CHEAT_TRUE_POS_NEMESIS
    // Mutant-only hook: injects forbidden hidden enemy zone to prove anti-cheat mutant is killed!
    uint8_t  mutant_cheat_nemesis_zone = kNoZone;
#endif
};

// Candidate tactical intent kind (for telemetry & emergence verification)
enum IntentKind : uint8_t {
    INTENT_IDLE           = 0,
    INTENT_OBJECTIVE      = 1,
    INTENT_BLOODLUST_PUSH = 2,
    INTENT_HOLDOUT_PRIMARY = 3,
    INTENT_HOLDOUT_ROTATE = 4,
    INTENT_BREACH_STAGE   = 5,
    INTENT_BREACH_PUSH    = 6,
    INTENT_NEMESIS_HUNT   = 7,
    INTENT_BELIEF_HUNT    = 8,
    INTENT_HIGHGROUND     = 9,
    INTENT_COVER_RETREAT  = 10,
    INTENT_STREAK_SHELTER = 11,
    INTENT_STREAK_AA      = 12,
    INTENT_ANTICIPATE     = 13,  // attack roles: waits for an enemy at a nearby exit
    INTENT_STREAK_GUN     = 14,  // sky guns: LMG gunner on bullet-vulnerable aircraft
    INTENT_STREAKER_HUNT  = 15,  // Living Bots (bots_social_hunt): Belief-only hunt on 5+ streaker
    INTENT_BUDDY_COVER    = 16,  // (bots_buddy_pairs): 220-450 u offset objective/loud-push overwatch
    INTENT_BUDDY_TRADE    = 17,  // (bots_buddy_pairs): 4 s Belief-only trade swing (pace=2, gun up)
};

// Living Bots (D2): Strictly Read-Only 7-state Mood label (banter + roster UI only; ZERO aim/peek feedback!)
enum BotMood : uint8_t {
    MOOD_CALM      = 0,
    MOOD_COCKY     = 1,
    MOOD_HOT       = 2,
    MOOD_RATTLED   = 3,
    MOOD_TILTED    = 4,
    MOOD_VENDETTA  = 5,
    MOOD_LOCKED_IN = 6,
};

inline const char* mood_name(BotMood m) noexcept {
    switch (m) {
        case MOOD_COCKY:     return "cocky";
        case MOOD_HOT:       return "hot";
        case MOOD_RATTLED:   return "rattled";
        case MOOD_TILTED:    return "tilted";
        case MOOD_VENDETTA:  return "vendetta";
        case MOOD_LOCKED_IN: return "locked in";
        default:             return "calm";
    }
}

// Living Bots (D4): 16-entry ring buffer drained by botnav_botchat_glue.inl::pulse (zero new builtins!)
enum BrainChatKind : uint8_t {
    CHAT_NONE           = 0,
    CHAT_ESCALATE_ANGRY = 1,
    CHAT_MOOD_HOT       = 2,
    CHAT_MOOD_RATTLED   = 3,
    CHAT_HUNT_START     = 4,
    CHAT_HUNT_STOP      = 5,
    CHAT_TBAG           = 6,
    CHAT_CLUTCH         = 7,
    CHAT_BREACH_PUSH    = 8,
    CHAT_STREAK_CALL    = 9,
    CHAT_BUDDY_COVERED_HUMAN = 10,  // (bots_buddy_pairs): avenger-voiced human trade/save callout
};

// (bots_buddy_pairs): lightweight per-slot human/stealth/velocity metadata (zero wallhack; synced by glue)
struct BuddySlotMeta {
    bool     is_human = false;
    bool     is_silenced = false;
    uint32_t perks0 = 0u;
    uint32_t perks1 = 0u;
    float    view_yaw = 0.0f;
    float    speed_xy = 0.0f;
    bool     is_backing_up = false;
    bool     in_doorway = false;
    bool     loud_pushing = false;
};

// Mode Strategies v2 (bots_mode_strategy) optional per-bot mode context (stored inside BrainEngine, zero ABI impact).
struct BotModeContext {
    uint8_t                 gun_tier = 1u;                       // Gun Game tier 1..18 (18 = Javelin)
    botmode::GunWeaponClass gun_weapon_class = botmode::WEAP_AR;
    int32_t                 oic_lives_left = 3;                  // OIC personal lives (3 -> 2 -> 1)
    int32_t                 oic_ammo = 1;                        // OIC personal bullets in clip
    bool                    is_infected = false;                 // Infected horde vs survivor
    bool                    infect_started = false;              // false during 8 s draft
    bool                    infect_final_uav = false;            // stock Final-Survivor UAV active
    float                   nearest_infected_dist_u = 9999.0f;   // survivor breach distance
    bool                    has_safe_ground_retreat = true;      // false if rooftop edge / drop behind
    bool                    has_live_planted_mine = false;       // (kBrainModeCtxV1 flags & 256u): live claymore/betty in level.mines
};

// Tactical Utility v2.0 (bots_tactical_utility) optional per-bot live combat/holdout context.
struct BotUtilContext {
    bool     enemy_ti_spotted = false;
    bool     enemy_ti_safe_ambush = false;
    bool     target_has_riot_shield = false;
    bool     target_behind_low_cover = false;
    bool     visible_enemy_turret = false;
    bool     target_is_enemy_jugg = false;
    bool     target_stunned_or_unaware = false;
    bool     friendly_in_blast_cone = false;
    bool     in_hard_cover = false;
    bool     behind_hard_cover = false;
    uint16_t chaser_walk_lead_ds = 0u;
    float    dist_to_target_u = 300.0f;
    float    airburst_rate_dial = 1.0f;
};

// Local 4-Way Doorway / Choke React API (pure read-only eval for botnav_body_glue.inl & brain;
// strictly local <= 350 u, 350..4,500 ms death window preserving spray-transfers, zero ABI impact).
enum ChokeReactKind : uint8_t {
    CHOKE_REACT_NONE         = 0u,
    CHOKE_REACT_UTILITY      = 1u,  // body_glue queries offhand solver FIRST; brakes ONLY if solver accepts!
    CHOKE_REACT_DOUBLE_SWING = 2u,  // 1.0-1.5 s short hold behind doorframe until 2nd rusher closes <= 96 u
    CHOKE_REACT_WRAP         = 3u,  // solo flanker/rifleman/Unc: 12 s local portal avoid at entry_pos + Role::kFlank
    CHOKE_REACT_STANDOFF     = 4u,  // heavy/marksman/camper/coward/rat/Unc calm_feet: 3-5 s standoff ADS watching door
};

struct ChokeReactIn {
    int32_t  now_ms                = 0;
    bool     alive                 = false;
    bool     target_visible        = false;  // strictly live LOS target (never stale!)
    bool     has_utility           = false;  // bot carries throwable tactical/frag
    bool     solver_checked        = false;  // true if body_glue already queried offhand solver for this doorway
    bool     solver_accepted_throw = false;  // true ONLY when offhand solver confirmed a valid arc!
    bool     team_throw_saturated  = false;  // true if another teammate is already throwing at this choke
    int32_t  cooldown_until_ms     = 0;      // caller-held per-bot 6 s cooldown timestamp
    Vec3f    origin{};
    uint8_t  my_zone               = kNoZone;
};

struct ChokeReactOut {
    ChokeReactKind kind             = CHOKE_REACT_NONE;
    uint8_t        death_zone       = kNoZone;
    uint8_t        from_zone        = kNoZone;
    uint16_t       entry_exit_id    = botnav::belief::kNoExit;
    Vec3f          entry_pos{};              // BTZ doorway portal pos (for DoorwayOpening / 12 s walk_stall_avoid / look)
    Vec3f          death_pos{};
    int32_t        hold_ms          = 0;     // 1000..1500 ms (double-swing) or 3000..5000 ms (standoff)
    int32_t        avoid_ms         = 0;     // 12000 ms (wrap)
    int32_t        next_cooldown_ms = 0;     // now_ms + 6000 ms when triggered
    int32_t        partner_ent      = -1;    // double-swing partner slot when kind == CHOKE_REACT_DOUBLE_SWING
    bool           partner_ready    = false; // true when partner already <= 96 u -> swing together NOW!
    bool           wants_brake      = false; // true for double-swing/standoff, or utility ONLY when solver_accepted_throw!
};

// (Bug #2 /): differential waist-high cover check for interior corner holdouts.
// Downgrade crouch -> stand ONLY when standing eye (+60 u) IS open to look_pt AND crouched eye (+40 u) IS NOT open.
// When standing eye is ALSO blocked (e.g., look_pt around a doorframe), KEEP crouch!
inline bool should_strip_crouch_for_waist_cover(bool stand_open, bool crouch_open) noexcept {
#ifdef BRAIN_MUTANT_W31_CROUCH_STRIPS_DOORFRAME
    (void)stand_open;
    return !crouch_open;
#else
    return stand_open && !crouch_open;
#endif
}

// Difficulty v3.2 Sec 1 #5: lightweight 1-slot per-bot Killer-Spot Memory (60-90 s TTL; clears instantly when killer dies).
struct KillerSpotMemory {
    int32_t killer_ent = -1;
    uint8_t killer_zone = kNoZone;
    Vec3f   killer_pos{};
    int32_t recorded_ms = -100000;
    int32_t expires_ms = -100000;
    uint8_t repeat_count = 0u;
    bool    active = false;
};

struct BrainChatEvent {
    uint8_t actor_ent = 0u;
    int8_t  subject_ent = -1;
    uint8_t kind = CHAT_NONE;
    uint8_t detail = 0u;
    int32_t ts_ms = 0;
};

constexpr std::size_t kBrainChatQueueCap = 16u;
constexpr int32_t     kMoodMinDwellMs = 10000;       // D2: 10 s minimum dwell prevents threshold chatter
constexpr int32_t     kMoodChatCooldownMs = 45000;   // D4: 45 s per-bot mood chatter cooldown

// Living Bots (D3 Sec 3.4.2): Point-Blank (<= 75 u) / S&D Final-Kill Rare Teabag Pure Core.
// Zero robotic jog-to-corpse: strictly on the spot, full standstill (FM_OFF), 2x 260 ms taps, 1-frame threat abort.
inline int tbag_archetype_weight(ArchetypeId id) noexcept {
    switch (id) {
        case ARCH_FEMBOY:      return 90;
        case ARCH_GREMLIN:     return 85;
        case ARCH_SWEAT:       return 80;
        case ARCH_LOUDMOUTH:   return 80;
        case ARCH_QUICKSCOPER: return 75;
        case ARCH_STREAMER:    return 70;
        case ARCH_RAMBO:       return 50;
        default:               return 0;
    }
}

struct TbagIn {
    bool        enabled = false;
    bool        alive = false;
    bool        on_ground = false;
    bool        prone = false;
    bool        jumping = false;
    bool        mantling = false;
    bool        on_ladder = false;
    bool        hands_busy = false;
    bool        reloading = false;
    bool        has_target = false;
    int32_t     visible_enemies = 0;
    bool        nade_danger = false;
    int32_t     now_ms = 0;
    int32_t     last_damage_ms = -100000;
    ArchetypeId archetype = ARCH_RUSHER;
    Vec3f       bot_pos{};
    // Fresh kill event (< 250 ms old)
    bool        fresh_kill = false;
    int32_t     kill_ms = -100000;
    Vec3f       victim_pos{};
    bool        killed_nemesis = false;
    bool        killed_streaker = false;
    bool        is_sd_final_kill = false;
    float       roll_0_100 = 100.0f;  // deterministic [0, 100) roll for rarity gate
};

struct TbagOut {
    bool  active = false;
    bool  force_fm_off = false;  // full standstill so bottickfix applies hold_crouch_until_ms
    bool  want_crouch = false;   // 260 ms crouch / 260 ms stand x 2 taps
    bool  completed = false;     // rising edge when all 2 taps finish cleanly -> push CHAT_TBAG
    bool  aborted = false;       // rising edge on 1-frame threat abort
    Vec3f look_pt{};
};

struct TbagState {
    bool    active = false;
    int32_t start_ms = 0;
    int32_t last_kill_ms = -100000;
    Vec3f   look_pt{};
};

inline TbagOut eval_tbag_step(TbagState& st, const TbagIn& in) noexcept {
    TbagOut out{};
    const bool threat_now =
        !in.enabled || !in.alive || !in.on_ground || in.prone || in.jumping ||
        in.mantling || in.on_ladder || in.hands_busy || in.reloading ||
        in.has_target || in.visible_enemies > 0 || in.nade_danger ||
        (in.last_damage_ms > 0 && in.now_ms >= in.last_damage_ms && (in.now_ms - in.last_damage_ms) <= 1000);

    if (st.active) {
#ifndef BRAIN_MUTANT_TBAG_NO_THREAT_ABORT
        if (threat_now) {
            st.active = false;
            out.aborted = true;
            return out;
        }
#endif
        const int32_t elapsed = in.now_ms - st.start_ms;
        if (elapsed < 0 || elapsed >= 1040) {
            st.active = false;
            out.completed = (elapsed >= 1040);
            return out;
        }
        out.active = true;
#ifdef BRAIN_MUTANT_TBAG_NO_THREAT_ABORT
        out.force_fm_off = false;
#else
        out.force_fm_off = true;
#endif
        out.want_crouch = (elapsed < 260) || (elapsed >= 520 && elapsed < 780);
        out.look_pt = st.look_pt;
        return out;
    }

    if (threat_now || !in.fresh_kill) return out;
    if (in.kill_ms == st.last_kill_ms) return out;
    if (in.now_ms < in.kill_ms || (in.now_ms - in.kill_ms) > 250) return out;

    const int w = tbag_archetype_weight(in.archetype);
    if (w < 40) return out;

    const float dx = in.bot_pos.x - in.victim_pos.x;
    const float dy = in.bot_pos.y - in.victim_pos.y;
    const float dist2d_sq = dx * dx + dy * dy;
    const bool point_blank = (dist2d_sq <= 75.0f * 75.0f) && (in.killed_nemesis || in.killed_streaker);
    if (!point_blank && !in.is_sd_final_kill) return out;

    const float chance = in.is_sd_final_kill ? 50.0f : (static_cast<float>(w) * 0.30f);
    st.last_kill_ms = in.kill_ms;
    if (in.roll_0_100 >= chance) return out;

    st.active = true;
    st.start_ms = in.now_ms;
    st.look_pt = Vec3f{in.victim_pos.x, in.victim_pos.y, in.victim_pos.z + 18.0f};
    out.active = true;
#ifdef BRAIN_MUTANT_TBAG_NO_THREAT_ABORT
    out.force_fm_off = false;
#else
    out.force_fm_off = true;
#endif
    out.want_crouch = true;
    out.look_pt = st.look_pt;
    return out;
}

// Anti-air target snapshot for BodyPlanner (read-only from BrainEngine).
struct SkyGunTarget {
    bool    active = false;
    int32_t craft_number = 0;       // separate id per aircraft visit (PlannerIn::target_spawn_seq)
    int32_t craft_ent = -1;
    Vec3f   pos{};
    Vec3f   vel{};
    bool    clear_now = false;      // checked live line this step
    int32_t clear_ms = 0;           // how long the line has been clear
    int32_t lost_ms = 0;            // how long the line has been blocked
    Vec3f   last_seen_pos{};        // last point in sight (for <= 500 ms blocked-line tail)
};

struct BrainDecisionOut {
    bool           valid = false;
    IntentKind     intent = INTENT_IDLE;
    uint8_t        target_zone = kNoZone;
    uint32_t       goal_active = 0u;   // 0=hold, 1=move
    uint32_t       goal_seq = 0u;      // high-bit monotonic 0x40000001u+
    Vec3f          goal_pos{};
    float          goal_radius = 32.0f;
    int32_t        stance_pref = 0;    // 0=stand, 1=crouch, 2=prone
    int32_t        pace_pref = 1;      // 0=walk, 1=sprint, 2=careful
    uint32_t       look_mode = botbody::kLookModeAuto;
    Vec3f          look_pt{};
    bool           has_look_pt = false;
    bool           is_active_play = false;  // for anti-snowball telemetry (take/push/breach/hunt vs hold/retreat)
    bool           vantage_assigned = false;   // bots_tact_vantages: goal_pos is a .btc1 v2 VantagePost::stand_pos
    uint32_t       vantage_post_idx = 0u;      // index into Btc1Store::vantages()
    int32_t        vantage_hold_cap_ms = 0;    // 3-4 s sky-perch, 8-12 s walled, or 24 s active objective
    bool           in_via_transit = false;     // Proposal D+ WS1.3: Leg-1 Via-Gate transit (suppresses WaW anchored_objective)
    bool           in_wave_stage = false;      // Proposal D+ WS2.2: 2.5 s contested cover wave-sync staging
    BrainActionOut action{};
};

// Decision reason bitmask (diagnostic trace). More than one can be true.
constexpr uint32_t kPromptFirst = 1u;     // it had no valid last decision
constexpr uint32_t kPromptArrived = 2u;   // it had just arrived
constexpr uint32_t kPromptBadPath = 4u;   // its path had just become bad
constexpr uint32_t kPromptTime = 8u;      // its last decision was at least 500 ms old

// What gave a goal a new number. More than one can be true.
constexpr uint32_t kNumberFirst = 1u;     // there was no valid last decision
constexpr uint32_t kNumberReason = 2u;    // another reason (intent)
constexpr uint32_t kNumberZone = 4u;      // another area
constexpr uint32_t kNumberPlace = 8u;     // its place moved by more than 24 units
constexpr uint32_t kNumberBadPath = 16u;  // the path was bad, also if the goal stayed the same
constexpr uint32_t kNumberSpot = 32u;     // a low cover spot started or ended

// How a bot picked its goal, for the black box only: set_decision_trace() and decision_trace(). Off by default. It
// isn't part of BotState, no decision reads it, and it takes no random roll.
struct DecisionTrace {
    struct Pick {                          // its last new decision
        int32_t    ms = 0;
        uint32_t   prompts = 0u;           // kPrompt...
        bool       valid = false;
        bool       no_place = false;       // nowhere to go, so no decision (with no_empty_goal on)
        bool       fallback = false;       // no other candidate: the centre of the area it decided from, or, with
                                           // no_empty_goal on, of the nearest one that isn't on its bad list
        bool       empty = false;          // not even that one: the goal is (0, 0, 0)
        bool       must_do = false;        // the winner's hard_floor: only such candidates could win
        bool       urgent = false;         // the winner's urgent_interrupt
        bool       locked = false;         // it had to keep its goal, so there was no roll
        bool       rolled = false;
        bool       has_other = false;      // best_other is set
        uint8_t    zone_given = kNoZone;   // what the glue gave. kNoZone: not known
        uint8_t    zone_used = kNoZone;    // what it decided from
        uint8_t    candidates = 0u;        // with the fallback, without the empty one
        IntentKind intent = INTENT_IDLE;   // the brain's own goal. A low cover spot isn't in here.
        uint8_t    zone = kNoZone;
        Vec3f      pos{};
        float      radius = 0.0f;
        float      score = 0.0f;           // what the winner was picked with
        float      raw_score = 0.0f;       // without the bonus for the goal that the bot already had
        float      best_other = 0.0f;      // the best other score, as it was picked with. If there are must-do
                                           // candidates, only they count
        int32_t    commit_until_ms = 0;
        uint64_t   rng = 0u;               // the random state just before the roll, if rolled
    };
    Pick     pick{};
    uint32_t decisions = 0u;               // new decisions since the switch was turned on or the map started
    uint32_t numbers = 0u;                 // new goal numbers since then
    uint32_t number = 0u;                  // the newest one. During a low cover spot, it can be the hidden own goal's
    int32_t  number_ms = 0;
    uint32_t number_why = 0u;              // kNumber... If a step gave two new numbers, it has both reasons
};

struct BotDrivesView {
    float       confidence = 50.0f;
    float       hunger = 50.0f;
    float       pressure = 0.0f;
    float       base_confidence = 50.0f;
    float       base_hunger = 50.0f;
    int32_t     nemesis_ent = -1;
    float       nemesis_grudge = 0.0f;
    float       angle_burn = 0.0f;
    uint8_t     holdout_zone = kNoZone;
    bool        bloodlust_active = false;
    bool        breach_staging = false;
    ArchetypeId archetype = ARCH_RUSHER;
    // Living Bots /C (bots_living_rework=0, default zeroed when OFF)
    uint8_t     nemesis_tier = 0u;
    int32_t     streaker_ent = -1;
    BotMood     mood = MOOD_CALM;
    int32_t     mood_target_ent = -1;
    bool        never_tilts = false;
};

struct TeamMoodView {
    float confidence = 0.0f;  // [-1, +1]: form/momentum -> FIGHT vs DEATH
    float hunger = 0.0f;      // [-1, +1]: score/clock/obj deficit -> PLAN take vs keep
};

constexpr uint32_t kSightRetreat = 0u;       // live cover
constexpr uint32_t kSightHold = 1u;          // hold cover
constexpr uint32_t kSightFire = 2u;          // low cover
constexpr uint32_t kSightSky = 3u;           // sky guns spot & line checks
constexpr uint32_t kSightUses = 4u;
constexpr int32_t  kSightGoneMs = 1500;      // put off, and not asked for again for this long: dropped

// One feature's sight checks and waits. One line can cost several engine traces, which only the glue can count.
struct SightUse {
    uint64_t lines = 0;
    uint64_t done = 0;       // calls that ran to their end (a search, a re-check or both)
    uint64_t put_off = 0;    // calls that could not start or finish, because the frame's 48 lines were used up
    uint64_t dropped = 0;    // put off, then not asked for again in time
    uint64_t wait_ms = 0;    // from the first time a call was put off to its end, all together
    uint64_t worst_ms = 0;
    std::array<uint64_t, 6> waits{};  // done calls by their wait: none, up to 100, 250, 500 and 1000 ms, longer
};

struct BrainStats {
    uint64_t team_ticks = 0;
    uint64_t decisions = 0;
    uint64_t bloodlust_triggers = 0;
    uint64_t bloodlust_pushes = 0;
    uint64_t holdout_rotations = 0;
    uint64_t meatgrinder_boycotts = 0;
    uint64_t breach_pairs = 0;
    uint64_t nemesis_hunts = 0;
    uint64_t nemesis_avoids = 0;
    uint64_t contagion_hypes = 0;
    uint64_t contagion_shocks = 0;
    uint64_t actions_emitted = 0;
    uint64_t shelter_picks = 0;
    uint64_t aa_picks = 0;
    // Sight checks by feature (the kSight numbers), and frames by how many lines they asked for (1 to 48; the
    // newest frame counts once the next one asks). Print-only diagnostic.
    std::array<SightUse, kSightUses> sight{};
    std::array<uint64_t, kCoverFrameTraces + 1u> frame_lines{};
    uint64_t cover_searches = 0;  // live cover searches (a reused result is not one)
    uint64_t cover_found = 0;     // searches that found a hidden spot
    uint64_t cover_traces = 0;    // retreats, holds and low cover together
    uint64_t hold_searches = 0;
    uint64_t hold_found = 0;
    uint64_t top_up_presses = 0;  // low-clip reloads asked for...
    uint64_t top_up_starts = 0;   // ...and seen to start (or to fill the clip)
    uint64_t close_swaps = 0;     // swaps to a close-range gun at a narrow doorway, switch on or off
    uint64_t swap_backs = 0;      // asked to go back to the main gun
    uint64_t close_kept = 0;      // decisions that kept the close-range gun in hand, where the old rule could swap it
    uint64_t route_plans = 0;     // ways planned, with the route-split switch on
    uint64_t route_peers = 0;     // ... with a teammate on the way to the same fight
    uint64_t route_steers = 0;    // ... that are not the shortest way
    uint64_t route_zone_splits = 0;  // ... and enter the target from another area (what the area costs can steer)
    uint64_t role_press = 0;      // roles taken, with the attack-role switch on (one for each way)
    uint64_t role_flank = 0;
    uint64_t role_slice = 0;
    uint64_t role_joins = 0;      // decisions for a fight that a teammate presses and a flanker got extra score for
    uint64_t role_waits = 0;      // anticipate: waits begun
    uint64_t press_throws = 0;    // flashes and stuns asked for by pressers
    uint64_t corner_later = 0;    // decisions where today's rule slows the bot and the corner rule waits for the way in
    uint64_t corner_slows = 0;    // times it slowed down near a way in
    uint64_t uavs_past_strike = 0;   // UAVs asked for while an airstrike is kept, with that switch on
    uint64_t frags_past_strike = 0;  // frags thrown while an airstrike is kept, with that switch on
    uint64_t no_place = 0;           // times a bot had nowhere to go and made no decision, with that switch on
    uint64_t hunt_spread_skips = 0;  // Noise Step 2 (bots_hunt_spread): belief-hunt picks shifted to an uncrowded zone
    uint64_t fake_defuse_taps = 0;   // .3: rare 1v1 S&D fake-defuse tap baits emitted
    uint64_t mate_goal_aborts = 0;   // Wave B: goals aborted due to persistent teammate blocking
    uint64_t camper_vacates = 0;     // Wave B: holding/camping bots that stepped aside for a stalled teammate
    uint64_t foresight_wait_entries = 0;  // Stage B: cut-off waits started by moving-
    uint64_t foresight_wait_ticks = 0;    // Stage B: active anticipate ticks while foresight cut-off wait runs
};

namespace detail {

inline float clampf(float v, float lo, float hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline uint64_t splitmix64(uint64_t& s) noexcept {
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

inline float rand01(uint64_t& s) noexcept {
    return static_cast<float>(splitmix64(s) >> 40) * (1.0f / 16777216.0f);
}

inline float dist2d_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

inline float dist3d_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

inline float yaw_of(float dx, float dy) noexcept {
    return fastmove::angle_clamp_180(std::atan2(dy, dx) * fastmove::kRad2Deg);
}

struct ArchetypeTraits {
    float base_conf;               // 0..100
    float base_hunger;             // 0..100
    float thin_skin;               // 0..1 (from tilt/50)
    float grudge_rate;             // 0..1 (from grudge/50)
    float restless;                // 0..2 (from press/45)
    float chaos;                   // 0..1 (choice temperature lean)
    float composure;               // 0..1 (resists shock ripples)
    float lead;                    // 0..1 (triggers hype ripples)
    float camp_bias;               // 0..1 (holdout affinity)
    float death_avoid;             // 0..1.5 (meatgrinder boycott weight)
    bool  is_momentum;             // Momentum Bloodlust archetype
    bool  is_holdout;              // Territorial Holdout Craft archetype
    bool  is_breacher;             // 2-Bot Breach archetype
    bool  is_cqc_ambush;           // Tight interior choke cover + immediate mine setup (NEVER sniper overlook!)
    bool  prefers_tactical_entry;  // Stun/flash-first ACT_THROW_TACTICAL on contested objective entry
    float stock_weight;            // synced 1:1 with _bot_personality.gsc (§3.2)
};

inline const ArchetypeTraits& traits_of(ArchetypeId id) noexcept {
    static constexpr ArchetypeTraits kTable[ARCH_COUNT] = {
        // baseC, baseH, thin, grdg, restl, chaos, comp, lead, camp, davd, mom,   hold,  brch,  cqcAm, tacEn, wt
        { 58.0f, 70.0f, 0.70f, 0.70f, 1.80f, 0.65f, 0.65f, 0.70f, 0.05f, 0.35f, true,  false, true,  false, true,  11.0f }, //  0 RUSHER
        { 52.0f, 25.0f, 0.30f, 0.40f, 0.25f, 0.20f, 0.70f, 0.15f, 0.95f, 1.45f, false, true,  false, false, false,  9.0f }, //  1 CAMPER
        { 56.0f, 28.0f, 0.30f, 0.45f, 0.20f, 0.18f, 0.80f, 0.20f, 0.85f, 1.40f, false, true,  false, false, false,  8.0f }, //  2 SNIPER
        { 62.0f, 65.0f, 0.55f, 0.55f, 1.40f, 0.55f, 0.60f, 0.55f, 0.15f, 0.50f, true,  false, false, false, false,  5.0f }, //  3 QUICKSCOPER
        { 54.0f, 58.0f, 0.50f, 0.50f, 1.15f, 0.55f, 0.65f, 0.55f, 0.25f, 0.55f, false, false, true,  false, false,  8.0f }, //  4 DEMOLITIONIST
        { 60.0f, 78.0f, 0.80f, 0.80f, 1.90f, 0.85f, 0.55f, 0.60f, 0.00f, 0.20f, true,  false, false, false, false,  5.0f }, //  5 RAMBO
        { 65.0f, 62.0f, 0.65f, 0.65f, 1.45f, 0.30f, 0.75f, 0.80f, 0.20f, 0.70f, true,  false, true,  false, false,  8.0f }, //  6 SWEAT
        { 42.0f, 45.0f, 0.35f, 0.25f, 0.80f, 0.45f, 0.40f, 0.10f, 0.30f, 0.80f, false, false, false, false, false,  4.0f }, //  7 ACTUAL_BOT
        { 54.0f, 48.0f, 0.35f, 0.35f, 0.90f, 0.25f, 0.80f, 0.75f, 0.55f, 0.95f, false, true,  true,  false, false,  9.0f }, //  8 TEAMPLAYER
        { 38.0f, 22.0f, 0.40f, 0.30f, 0.35f, 0.25f, 0.25f, 0.10f, 0.70f, 1.50f, false, true,  false, true,  false,  5.0f }, //  9 COWARD
        { 54.0f, 64.0f, 0.85f, 0.85f, 1.35f, 0.70f, 0.45f, 0.50f, 0.15f, 0.45f, false, false, false, false, false,  5.0f }, // 10 LOUDMOUTH
        { 60.0f, 68.0f, 0.75f, 0.70f, 1.55f, 0.75f, 0.50f, 0.65f, 0.10f, 0.40f, true,  false, false, false, false,  4.0f }, // 11 STREAMER
        { 50.0f, 60.0f, 0.70f, 0.90f, 1.30f, 0.80f, 0.50f, 0.30f, 0.35f, 0.60f, false, false, false, false, false,  5.0f }, // 12 GREMLIN
        { 56.0f, 54.0f, 0.40f, 0.40f, 1.05f, 0.25f, 0.80f, 0.55f, 0.30f, 0.85f, false, false, false, false, false, 15.0f }, // 13 RIFLEMAN
        { 56.0f, 60.0f, 0.30f, 0.55f, 1.35f, 0.35f, 0.75f, 0.25f, 0.15f, 1.35f, true,  false, false, false, false, 11.0f }, // 14 LURKER
        { 60.0f, 58.0f, 0.25f, 0.30f, 1.30f, 0.22f, 0.85f, 0.85f, 0.25f, 0.70f, false, false, true,  false, true,  11.0f }, // 15 POINTMAN
        { 58.0f, 42.0f, 0.30f, 0.35f, 0.65f, 0.20f, 0.85f, 0.45f, 0.70f, 0.85f, false, true,  true,  false, false,  8.0f }, // 16 HEAVY
        { 56.0f, 38.0f, 0.30f, 0.40f, 0.55f, 0.20f, 0.82f, 0.30f, 0.60f, 1.20f, false, true,  false, false, false,  8.0f }, // 17 MARKSMAN
        { 50.0f, 38.0f, 0.45f, 0.50f, 0.40f, 0.35f, 0.60f, 0.10f, 0.90f, 1.15f, false, true,  false, true,  false,  5.0f }, // 18 RAT
        { 64.0f, 68.0f, 0.25f, 0.45f, 1.55f, 0.65f, 0.80f, 0.60f, 0.08f, 0.55f, true,  false, false, false, false,  4.0f }, // 19 FEMBOY
    };
    const uint8_t idx = (static_cast<uint8_t>(id) < ARCH_COUNT) ? static_cast<uint8_t>(id) : 0u;
    return kTable[idx];
}

// _bot_personality.gsc's reload_mult, in ArchetypeId order (brain_selftest.py checks them against the script)
inline float reload_mult_of(ArchetypeId id) noexcept {
    static constexpr float kReloadMult[ARCH_COUNT] = {
        0.55f, 1.00f, 0.95f, 0.95f, 0.85f, 0.55f, 0.60f, 1.18f, 1.00f, 1.10f,
        0.70f, 0.70f, 0.60f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f,
    };
    return (static_cast<uint8_t>(id) < ARCH_COUNT) ? kReloadMult[static_cast<uint8_t>(id)] : 1.0f;
}

// How much a bot minds its teammates' routes (route split), times the lobby's factor. Under 0.35, it
// goes its own way. The plan names Rambo (0.15) and the "Actual Bot" as loners, and the team player, pointman, sweat
// and lurker as the ones who coordinate. 's test used 0.85 to 0.90. The others are my choice.
inline float cohesion_of(ArchetypeId id) noexcept {
    static constexpr float kCohesion[ARCH_COUNT] = {
        0.55f, 0.50f, 0.50f, 0.45f, 0.60f, 0.15f, 0.85f, 0.15f, 1.00f, 0.45f,
        0.45f, 0.45f, 0.40f, 0.85f, 0.90f, 0.85f, 0.75f, 0.75f, 0.45f, 0.50f,
    };
    return (static_cast<uint8_t>(id) < ARCH_COUNT) ? kCohesion[static_cast<uint8_t>(id)] : 0.0f;
}

// Attack-role postures for each personality (route split). kind: who goes first. flank: how much it
// likes to go around ('s test used 0.40 pointman, 0.90 lurker and 0.65 rifleman; the others are my choice).
// waits: the plan's anticipate bots (camper, sniper, rat, marksman, coward).
struct AttackTraits {
    botroute::Kind kind;
    float flank;
    bool waits;
};

inline const AttackTraits& attack_of(ArchetypeId id) noexcept {
    using K = botroute::Kind;
    static constexpr AttackTraits kTable[ARCH_COUNT] = {
        {K::kBreacher, 0.40f, false}, {K::kSupport, 0.15f, true},   {K::kSupport, 0.15f, true},    // RUSHER CAMPER SNIPER
        {K::kFlanker, 0.45f, false},  {K::kBreacher, 0.40f, false}, {K::kBreacher, 0.20f, false},  // QUICKSCOPER DEMOLITIONIST RAMBO
        {K::kFlanker, 0.70f, false},  {K::kSupport, 0.20f, false},  {K::kSupport, 0.45f, false},   // SWEAT ACTUAL_BOT TEAMPLAYER
        {K::kSupport, 0.30f, true},   {K::kBreacher, 0.25f, false}, {K::kFlanker, 0.60f, false},   // COWARD LOUDMOUTH STREAMER
        {K::kFlanker, 0.65f, false},  {K::kSupport, 0.65f, false},  {K::kFlanker, 0.90f, false},   // GREMLIN RIFLEMAN LURKER
        {K::kBreacher, 0.40f, false}, {K::kSupport, 0.30f, false},  {K::kSupport, 0.45f, true},    // POINTMAN HEAVY MARKSMAN
        {K::kSupport, 0.50f, true},   {K::kBreacher, 0.45f, false},                                // RAT FEMBOY
    };
    const uint8_t idx = (static_cast<uint8_t>(id) < ARCH_COUNT) ? static_cast<uint8_t>(id) : 0u;
    return kTable[idx];
}

// The share of the clip below which a bot tops up with nobody around. These are the old levels (weapon_top in
// _bot_weapon.gsc), except that the floor leaves out its rounds-for-a-kill part, which needs the gun
// calibration.
inline float top_up_level(const BotBrainIn& in, ArchetypeId id) noexcept {
    if (in.clip_size <= 0) return 0.0f;
    float level = 0.60f;
    if (in.reload_by_shell) level = 0.85f;
    else if (in.reload_ms > 5000) level = 0.75f;
    level *= reload_mult_of(id);
    float in_fight = 0.10f;  // the level at which the old rule reloaded in a fight; the floor is above it
    if (in.reload_by_shell || (in.reload_ms > 0 && in.reload_ms < 1500)) in_fight = 0.35f;
    else if (in.reload_ms > 4000) in_fight = 0.02f;
    const int32_t floor_n = static_cast<int32_t>(in_fight * static_cast<float>(in.clip_size)) + 2;
    const float floor = static_cast<float>(floor_n) / static_cast<float>(in.clip_size);
    return clampf((level > floor) ? level : floor, 0.0f, 1.0f);
}

inline bool str_ieq(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + ('a' - 'A'));
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

inline int team_to_ctx(int team) noexcept {
    if (team == kTeamAxis) return 0;
    if (team == kTeamAllies) return 1;
    return -1;
}

inline int opposing_team(int team) noexcept {
    if (team == kTeamAxis) return kTeamAllies;
    if (team == kTeamAllies) return kTeamAxis;
    return kTeamNone;
}

}  // namespace detail

// .5: Fall-damage guard (>= 128 u drop). Casual/hurt repositioning never jumps tall drops;
// allowed only when healthy & escaping active danger or committing to an urgent objective.
inline bool allow_vantage_drop_exit(int32_t health, bool has_target, float drop_height_u,
                                    bool urgent_objective) noexcept {
#ifdef BRAIN_MUTANT_VANTAGE_IGNORES_FALL_GUARD
    (void)health;
    (void)has_target;
    (void)drop_height_u;
    (void)urgent_objective;
    return true;
#else
    if (drop_height_u < 128.0f) return true;
    if (urgent_objective && health >= 50) return true;
    return (health >= 85) && has_target;
#endif
}

class BrainEngine {
public:
    BrainEngine() = default;

    static constexpr int32_t  kFakeDefuseMinBombMs   = 18000;  // .3: >= 18 s bomb time to start/tap fake-defuse
    static constexpr int32_t  kFakeDefuseAbortBombMs = 12000;  // <= 12 s aborts bait hold immediately to stick real defuse
    static constexpr int32_t  kFakeDefuseTapHoldMs   = 650;    // ~0.65 s tap triggers MP_bomb_defuse & 10 Hz briefcase audio
    static constexpr int32_t  kFakeDefuseBaitHoldMs  = 3500;   // cover + pre-aim watcher hold through ~0.9 s weapon-raise
    static constexpr uint32_t kFakeDefuseRollPct     = 30u;    // ~25-35% of eligible 1v1s via deterministic match/round/bot hash
    static constexpr float    kFakeDefuseCloseBelief = 0.10f;  // reject close-range enemy belief or recent nearby footsteps
    static constexpr uint16_t kFakeDefuseCloseDs     = 15u;    // ~1.5 s walk (~285-320 u): enemy could rush during weapon-raise
    static constexpr float    kFakeDefuseCloseDistSq = 320.0f * 320.0f;
    // Elevated Window & Ledge Vantages Part B constants (gated behind bots_tact_vantages=0)
    static constexpr uint16_t kSd1v1VantageMaxWalkDs  = 55u;   // <= 5.5 s one-way walk cap on 1v1 Case A2 watcher clear
    static constexpr uint16_t kSdOverwatchVantageDs   = 70u;   // <= 7.0 s walk cap on sniper objective overwatch (2+ alive)
    static constexpr uint16_t kSdOverwatchLastAliveDs = 45u;   // <= 4.5 s walk cap when last alive (hear/contest 5 s defuse)
    static constexpr float    kVantageFallGuardU     = 128.0f; // >= 128 u tall drop height requires healthy/urgent commit
    static constexpr int32_t  kVantageSkyPerchCapMs  = 3500;   // 3-4 s quiet sky-perch scan cap (>= 5 exposed sectors)
    static constexpr int32_t  kVantageObjectiveCapMs = 24000;  // active S&D / contested objective vantage hold cap
    static constexpr int32_t  kVantageBurnMs         = 20000;  // 20 s killcam/damage angle-burn cooldown per stand_pos
    static constexpr float    kVantageBlindBailExp   = 0.12f;  // live blind-side exposure cutoff for >= 4-sector perches
    static constexpr float    kVantageFrontConeCos   = 0.57357644f;  // cos(55 deg)

    // Wave B: dead-end perch cap, persistent teammate-block goal abort, and camper step-aside
    static constexpr float    kDeadEndPerchMaxAreaU2  = 10000.0f;
    static constexpr float    kDeadEndNarrowMaxAreaU2 = 28000.0f;
    static constexpr int32_t  kSpawnRushGraceMs       = 5000;
    static constexpr int32_t  kMateGoalAbortMs        = 600;
    static constexpr int32_t  kMateBehindAbortMs      = 1500;
    static constexpr int32_t  kCamperVacateBlockMs    = 500;
    static constexpr int32_t  kCamperVacateHoldMs     = 4000;
    // Wave B W5: TDM anti-clumping cluster radius & clean TDM run-and-gun constants
    static constexpr uint16_t kTdmHuntClusterDs       = 30u;
    static constexpr float    kTdmZoneOccupancyPen    = 8.0f;
    static constexpr int32_t  kBoredHoldoutTtlMs      = 28000;    // ~25-30 s dedicated holdout boredom cooldown (never bad_zones!)
    static constexpr float    kTdmRearSpanFrac        = 0.38f;    // map-adaptive rear ~35-40% spawn exclusion
    static constexpr float    kTdmIndoorSpanFrac      = 0.48f;    // connected spawn-side indoor building exclusion cap
    static constexpr float    kTdmSubterraneanDropZ   = 90.0f;    // roofed/dark zones >= 90 u below map median Z
    static constexpr float    kTdmActiveLaneCentMin   = 0.22f;    // active/high-traffic lane centrality floor
    static constexpr float    kTdmActiveLaneEmin      = 0.12f;    // or live expected enemy flow on watched lane
    static constexpr float    kTdmLaneSupportEmin     = 0.15f;    // Heavy/Marksman belief-gated lane enemy floor
    static constexpr uint16_t kTdmHoldoutReachDs      = 260u;     // search reach out to mid lanes from large-map spawns
    static constexpr int32_t  kTdmLaneSupportMaxMs    = 5500;     // 5-6 s brief mid-lane post / Marksman anticipate cap
    static constexpr int32_t  kTdmOpportunisticWindowMs = 4500;   // crisp 4.5 s quiet opportunistic window peek cap
    static constexpr float    kVantageGoalRadiusU     = bottact::kVantageArrivalRadiusU;  // 32 u synced w/ VantageHoldState (clears sill standoff)

    // Bind BTZ + Belief and roll deterministic Matchmaking Lobby Chemistry (mode-/map-aware priors or explicit override).
    void on_map_init(const BtzGraph* graph, const BeliefEngine* belief, uint64_t match_seed,
                     int chem_override = -1, const char* gametype = nullptr, const char* mapname = nullptr) noexcept {
        graph_ = graph;
        belief_ = belief;
        match_seed_ = (match_seed != 0ull) ? match_seed : 0x51A6E500D15EA5Eull;
        round_index_ = 0u;
        uint64_t rng = match_seed_;

        auto roll_auto_chemistry = [&](uint64_t& rstate) noexcept -> LobbyChemistry {
            // Mode- & map-aware auto-roll priors (personality-roster-rebalance.md §3.2 + TDM)
            float p_bal = 0.40f, p_blz = 0.15f, p_tac = 0.15f, p_pk = 0.15f;  // remainder = siege (0.15)
            const bool tactical_mode =
                detail::str_ieq(gametype, "sd") || detail::str_ieq(gametype, "sab") ||
                detail::str_ieq(gametype, "ctf") || detail::str_ieq(gametype, "dd");
            const bool ffa_mode =
                detail::str_ieq(gametype, "dm") || detail::str_ieq(gametype, "oic") ||
                detail::str_ieq(gametype, "gun");
            const bool war_mode = detail::str_ieq(gametype, "war");
            const bool arcade_team_or_small =
                detail::str_ieq(gametype, "conf") ||
                detail::str_ieq(mapname, "mp_dome") || detail::str_ieq(mapname, "mp_rust");
            bool no_siege = ffa_mode;
            if (tactical_mode) {
                p_bal = 0.35f; p_blz = 0.15f; p_tac = 0.25f; p_pk = 0.05f;  // siege = 0.20
            } else if (ffa_mode) {
                p_bal = 0.35f; p_blz = 0.25f; p_tac = 0.10f; p_pk = 0.30f;  // siege = 0.00 (no teams)
#ifndef BRAIN_MUTANT_T2_TDM_ROLLS_SIEGE_CLASH
            } else if (war_mode) {
                // TDM (war) checked ABOVE mp_dome/mp_rust so TDM NEVER rolls CHEM_SIEGE_CLASH on any map:
                // 40% Balanced / 25% Tactical Crossfire / 20% Turf-War Blitz / 15% Powder-Keg / 0% Siege Clash.
                p_bal = 0.40f; p_blz = 0.20f; p_tac = 0.25f; p_pk = 0.15f;  // siege = 0.00
                no_siege = true;
#endif
            } else if (arcade_team_or_small) {
                p_bal = 0.35f; p_blz = 0.25f; p_tac = 0.10f; p_pk = 0.20f;  // siege = 0.10
            }
#ifdef BRAIN_MUTANT_T2_TDM_ROLLS_SIEGE_CLASH
            (void)war_mode;
#endif
            const float chem_roll = detail::rand01(rstate);
            if (chem_roll < p_bal)                             return CHEM_BALANCED;
            if (chem_roll < p_bal + p_blz)                     return CHEM_TURF_WAR_BLITZ;
            if (chem_roll < p_bal + p_blz + p_tac)             return CHEM_TACTICAL_CROSSFIRE;
            if (chem_roll < p_bal + p_blz + p_tac + p_pk)      return CHEM_POWDER_KEG_RIVALRY;
            return no_siege ? CHEM_POWDER_KEG_RIVALRY : CHEM_SIEGE_CLASH;
        };

        if (chem_override >= 0 && chem_override < static_cast<int>(CHEM_COUNT)) {
            chemistry_ = static_cast<LobbyChemistry>(chem_override);
            uint64_t auto_rng = match_seed_ ^ 0x4348454Dull;
            auto_chemistry_ = roll_auto_chemistry(auto_rng);
        } else {
            chemistry_ = roll_auto_chemistry(rng);
            auto_chemistry_ = chemistry_;
        }

        // Seed-randomized Blitz side for CHEM_SIEGE_CLASH (flips on round/side swaps in on_round())
        siege_blitz_team_ = (detail::rand01(rng) < 0.5f) ? kTeamAxis : kTeamAllies;

        match_ = MatchStateIn{};
        clear_objectives();
        team_mood_[0] = TeamMoodView{};
        team_mood_[1] = TeamMoodView{};
        team_mom_[0] = 0.0f;
        team_mom_[1] = 0.0f;
        top_meat_zone_[0] = kNoZone;
        top_meat_zone_[1] = kNoZone;
        top_meat_dh_[0] = 0.0f;
        top_meat_dh_[1] = 0.0f;
        dropped_bomb_found_ = {false, false};
        dropped_bomb_zone_ = {kNoZone, kNoZone};
        last_enemy_kill_zone_ = {kNoZone, kNoZone};
        last_enemy_kill_ms_ = {-100000, -100000};
        last_team_tick_ms_ = -10000;
        stats_ = BrainStats{};
        fire_uses_ = botfire::UseCounters{};
        fire_c_ = botfire::Counters{};
        splitter_.clear_all();
        sky_list_.clear();
        sky_places_.clear();
        sky_kills_.fill(SkyKillSlot{});
        decision_traces_.fill(DecisionTrace{});
        chat_head_ = 0u;
        chat_cnt_ = 0u;
        hunt_announced_ent_ = -1;
        hunt_announced_streak_ = 0;
        mode_id_ = botmode::parse_mode_id(gametype);
        buddy_mode_ = parse_buddy_mode(gametype);
        buddy_.on_map_init();
        sync_buddy_config();
        flash_lockouts_.reset();
        team_opening_nades_used_.fill(0);
        ctf_standoff_since_ms_.fill(-1);
        ctf_home_pos_.fill(Vec3f{});
        ctf_home_valid_.fill(false);
        human_ctx_.fill(botmode::HumanContext{});
        carrier_pings_.fill(botmode::PublicCarrierPing{});
        clear_battlefront_team_state();
        vantage_dead_end_mask_.fill(0u);
        vantage_dead_end_count_ = 0u;
        rebuild_dead_end_zone_mask();
        rebuild_tdm_zone_masks();

        for (uint32_t i = 0; i < kMaxBots; ++i) {
            bots_[i] = BotState{};
            bots_[i].rng = match_seed_ ^ (static_cast<uint64_t>(i + 1u) * 0x9E3779B97F4A7C15ull);
            bots_[i].goal_seq = 0x40000000u + (i << 20);  // disjoint high-bit goal_seq
            bots_[i].action_seq = 1u;
            const int init_team = ((i & 1u) == 0u) ? kTeamAxis : kTeamAllies;
            init_bot_temperament(bots_[i], roll_lobby_archetype(bots_[i].rng, init_team));
        }
    }

    // Round transition: preserves Confidence across rounds (alive-time drift only!), flips CHEM_SIEGE_CLASH
    // Blitz/Fortress team assignment on round/side swap, and clears ephemeral holds/breaches/angle burn.
    void on_round(int32_t now_ms) noexcept {
        ++round_index_;
        last_team_tick_ms_ = now_ms;
        drop_routes();
        dropped_bomb_found_ = {false, false};
        dropped_bomb_zone_ = {kNoZone, kNoZone};
        last_enemy_kill_zone_ = {kNoZone, kNoZone};
        last_enemy_kill_ms_ = {-100000, -100000};
        if (chemistry_ == CHEM_SIEGE_CLASH) {
            siege_blitz_team_ = (siege_blitz_team_ == kTeamAxis) ? kTeamAllies : kTeamAxis;
        }
        for (uint32_t i = 0; i < kMaxBots; ++i) {
            auto& b = bots_[i];
            b.clutch_chat_emitted = false;
            b.pressure = 0.0f;
            b.bloodlust_until_ms = 0;
            b.bloodlust_interrupt_armed = false;
            b.angle_burn = 0.0f;
            b.holdout_zone = kNoZone;
            b.holdout_posture = 0u;
            b.holdout_dwell_since_ms = -1;
            b.holdout_mine_planted = false;
            b.holdout_mine_zone = kNoZone;
            b.holdout_kills = 0u;
            b.holdout_revenge_catch_until_ms = 0;
            b.camper_mode_rolled = false;
            b.camper_room_mode = false;
            b.roam_ambush_active = false;
            b.roam_ambush_dur_ms = 0;
            b.roam_ambush_checked_zone = kNoZone;
            b.roam_ambush_cd_until_ms = 0;
            b.mine_walk_active = false;
            b.holdout_ear_snap_active = false;
#ifndef BRAIN_MUTANT_A_ROUND_KEEPS_THE_MINE_SPOT
            b.mine_spot = {};
#endif
            b.spawn_zone = kNoZone;
            b.spawn_ms = now_ms;
            clear_breach(b);
            b.commit_until_ms = 0;
            b.committed_obj_slot = -1;
            b.committed_hunt_ent = -1;
            b.committed_site_lock = false;
            b.committed_hold_on_arrival = false;
            b.was_arrived = false;
            b.was_bad_path = false;
            b.bad_path_backoff_until_ms = 0;
            b.mate_abort_backoff_until_ms = 0;
            b.infect_spot_rot = 0u;
            b.vacate_until_ms = 0;
            b.vacate_zone = kNoZone;
            b.vacate_pos = Vec3f{};
            b.bad_zones.fill(kNoZone);
            b.bad_zone_until_ms.fill(0);
            b.bad_zone_head = 0u;
            b.bored_holdout_zones.fill(kNoZone);
            b.bored_holdout_until_ms.fill(0);
            b.bored_holdout_head = 0u;
            b.last_personal_combat_ms = -100000;
            b.last_clip_ammo = -1;
            b.route_clock_urgent = false;
            b.choke_react_cd_until_ms = 0;
            b.choke_wrap_until_ms = 0;
            b.choke_hold_until_ms = 0;
            b.choke_hold_kind = CHOKE_REACT_NONE;
            b.choke_hold_zone = kNoZone;
            b.choke_partner_ent = -1;
            b.choke_swing_zone = kNoZone;
            b.choke_swing_until_ms = 0;
            b.choke_swing_pos = Vec3f{};
            b.spawn_count = 0u;
            b.opening_goal_zone = kNoZone;
            b.opening_goal_until_ms = 0;
            b.opening_spawn_origin = Vec3f{};
            b.opening_clock_started = false;
            b.opening_move_start_ms = 0;
            b.opening_goal_done = false;
            b.hunt_roll_epoch = 0u;
            b.revenge_cooldown_until_ms = 0;
            b.defuse_cover_wait_until_ms = 0;
            b.opp_window_active = false;
            b.last_hq_unlocked = false;
            b.retreat_memo.valid = false;
            b.hold_memo.valid = false;
            b.hold_goal = false;
            b.hold_off_until_ms = 0;
            b.guarded_obj_zone = kNoZone;
            b.last_hands_busy = false;
            b.bomb_peek_next_ms = 0;
            b.bomb_peek_until_ms = 0;
            b.watched_lane_zone = kNoZone;
            b.watched_lane_until_ms = 0;
            clear_fake_defuse(b);
            clear_vantage_mem(b);
            b.sky_route_threat = botskyshadow::RouteThreat{};
            b.sky_held_hold_idx = 0xFFFFFFFFu;
            b.sky_held_hold_zone = kNoZone;
            b.last_fight_ms = -100000;
            b.top_up_ms = -1;
            b.top_up_off_clip = -1;
            b.swap_back_ms = -100000;
            b.press_throw_ms = -100000;
            b.wait = WaitState{};
            b.door = DoorState{};
            b.fire.clear();
            clear_sky(b);
            b.recent_kills_n = 0;
            b.recent_ally_deaths_n = 0;
            b.last_decision = BrainDecisionOut{};
            b.last_decision_ms = -10000;
            b.pending_action = BrainActionOut{};
            b.killer_spot = KillerSpotMemory{};
            b.mode_ctx.oic_lives_left = 3;
            b.mode_wakeup.reset();
            b.hm_out = botutil::HitmarkerOut{};
            b.hm_ms = -100000;
            b.util_smoke_valid = false;
            b.last_obj_util = botutil::ObjectiveUtilOut{};
            b.last_holdout_util = botutil::HoldoutGearOut{};
            b.last_combat_util = botutil::CombatUtilOut{};
            b.wave_stage_until_ms = 0;
            b.wave_stage_done_until_ms = 0;
            b.wave_stage_obj_slot = -1;
            b.perch_zone = kNoZone;
            b.perch_dwell_since_ms = -1;
            b.counter_flush_slot = -1;
            b.counter_flush_seen_slot = -1;
            b.counter_flush_seen_expire_ms = 0;
            b.personal_space_yielded = false;
            b.ear_inv_cleared_cue_ms = -1;
        }
        sky_places_.clear();
        sky_kills_.fill(SkyKillSlot{});
        buddy_.on_round();
        flash_lockouts_.reset();
        team_opening_nades_used_.fill(0);
        ctf_standoff_since_ms_.fill(-1);
        ctf_home_pos_.fill(Vec3f{});
        ctf_home_valid_.fill(false);
        clear_battlefront_team_state();
    }

    void on_player_spawn(int bot_ent, int32_t now_ms) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        drop_route(bot_ent);
        b.alive = true;
        b.pressure = 0.0f;
        b.bloodlust_until_ms = 0;
        b.bloodlust_interrupt_armed = false;
        b.angle_burn = 0.0f;
        b.holdout_zone = kNoZone;
        b.holdout_posture = 0u;
        b.holdout_dwell_since_ms = -1;
        b.holdout_mine_planted = false;
        b.holdout_mine_zone = kNoZone;
        b.holdout_kills = 0u;
        b.holdout_revenge_catch_until_ms = 0;
        b.camper_mode_rolled = false;
        b.camper_room_mode = false;
        b.roam_ambush_active = false;
        b.roam_ambush_dur_ms = 0;
        b.roam_ambush_checked_zone = kNoZone;
        b.roam_ambush_cd_until_ms = 0;
        b.mine_walk_active = false;
        b.mine_near_since_ms = -1;
        b.holdout_ear_snap_active = false;
#ifndef BRAIN_MUTANT_A_SPAWN_KEEPS_THE_MINE_SPOT
        b.mine_spot = {};
#endif
        b.spawn_zone = kNoZone;
        b.spawn_ms = now_ms;
        clear_breach(b);
        b.commit_until_ms = 0;
        b.committed_obj_slot = -1;
        b.committed_hunt_ent = -1;
        b.committed_site_lock = false;
        b.committed_hold_on_arrival = false;
        b.was_arrived = false;
        b.wave_stage_until_ms = 0;
        b.wave_stage_done_until_ms = 0;
        b.wave_stage_obj_slot = -1;
        b.perch_zone = kNoZone;
        b.perch_dwell_since_ms = -1;
        b.counter_flush_slot = -1;
        b.counter_flush_seen_slot = -1;
        b.counter_flush_seen_expire_ms = 0;
        b.personal_space_yielded = false;
        b.ear_inv_cleared_cue_ms = -1;
        b.was_bad_path = false;
        b.bad_path_backoff_until_ms = 0;
        b.mate_abort_backoff_until_ms = 0;
        b.infect_spot_rot = 0u;
        b.vacate_until_ms = 0;
        b.vacate_zone = kNoZone;
        b.vacate_pos = Vec3f{};
        b.bad_zones.fill(kNoZone);
        b.bad_zone_until_ms.fill(0);
        b.bad_zone_head = 0u;
        b.bored_holdout_zones.fill(kNoZone);
        b.bored_holdout_until_ms.fill(0);
        b.bored_holdout_head = 0u;
        b.last_personal_combat_ms = -100000;
        b.last_clip_ammo = -1;
        b.route_clock_urgent = false;
        b.choke_react_cd_until_ms = 0;
        b.choke_wrap_until_ms = 0;
        b.choke_hold_until_ms = 0;
        b.choke_hold_kind = CHOKE_REACT_NONE;
        b.choke_hold_zone = kNoZone;
        b.choke_partner_ent = -1;
        b.choke_swing_zone = kNoZone;
        b.obj_peeling = false;
        b.obj_peel_until_ms = 0;
        b.obj_peel_slot = -1;
        b.obj_spot_valid = false;
        b.obj_spot_has_cover = false;
        b.obj_spot_slot = -1;
        b.obj_spot_zone = kNoZone;
        b.obj_spot_last_shift_ms = -100000;
        b.last_obj_cap_rank = 0;
        ++b.spawn_seq;
        b.choke_swing_until_ms = 0;
        b.choke_swing_pos = Vec3f{};
        ++b.spawn_count;
        ++b.hunt_roll_epoch;
        b.opening_goal_zone = kNoZone;
        b.opening_goal_until_ms = 0;
        b.opening_spawn_origin = Vec3f{};
        b.opening_clock_started = false;
        b.opening_move_start_ms = 0;
        b.opening_goal_done = false;
        b.defuse_cover_wait_until_ms = 0;
        b.opp_window_active = false;
        b.last_hq_unlocked = false;
        b.retreat_memo.valid = false;
        b.hold_memo.valid = false;
        b.hold_goal = false;
        b.hold_off_until_ms = 0;
        b.guarded_obj_zone = kNoZone;
        b.last_hands_busy = false;
        b.bomb_peek_next_ms = 0;
        b.bomb_peek_until_ms = 0;
        b.watched_lane_zone = kNoZone;
        b.watched_lane_until_ms = 0;
        clear_fake_defuse(b);
        clear_vantage_mem(b);
        clear_ear_inv(b);
        b.last_fight_ms = -100000;
        b.top_up_ms = -1;
        b.top_up_off_clip = -1;
        b.swap_back_ms = -100000;
        b.press_throw_ms = -100000;
        b.wait = WaitState{};
        b.door = DoorState{};
        b.fire.clear();
        clear_sky(b);
        sky_places_.drop(bot_ent);
        b.last_contact_ms = now_ms;
        b.last_decision = BrainDecisionOut{};
        b.last_decision_ms = -10000;
        b.last_action_ms = now_ms - 10000;
        b.pending_action = BrainActionOut{};
        b.hm_out = botutil::HitmarkerOut{};
        b.hm_ms = -100000;
        b.util_smoke_valid = false;
        b.last_obj_util = botutil::ObjectiveUtilOut{};
        b.last_holdout_util = botutil::HoldoutGearOut{};
        b.last_combat_util = botutil::CombatUtilOut{};
        if (buddy_active_flag()) {
            buddy_.on_player_spawn(bot_ent, buddy_now_u(now_ms));
        }
    }

    // Sync live pose for all 18 slots (including human players!) so human kills/deaths
    // trigger teammate Local Contagion Hype/Shock Ripples & team_mom_ cleanly.
    void sync_player_pose(int ent, int team, bool alive, Vec3f origin, uint8_t zone_id) noexcept {
        if (ent < 0 || ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(ent)];
#ifndef BRAIN_MUTANT_GRUDGE_LEAKS_DISCONNECT
        if (b.active && b.team != kTeamNone && team != kTeamNone && b.team != team &&
            (match_.mode_flags & kModeFlagTeambased) != 0u) {
            clear_same_team_grudges(ent, team);
            if (buddy_active_flag()) {
                buddy_.on_team_swap(ent, buddy_now_u(last_team_tick_ms_));
            }
        }
#endif
        b.active = true;
        b.team = team;
        b.alive = alive;
        b.origin = origin;
        b.my_zone = zone_id;
        if (!alive && b.route.ok) drop_route(ent);  // a dead bot may not get another decision
        if (!alive) {
            b.guarded_obj_zone = kNoZone;
            b.last_hands_busy = false;
            b.bomb_peek_next_ms = 0;
            b.bomb_peek_until_ms = 0;
            b.watched_lane_zone = kNoZone;
            b.watched_lane_until_ms = 0;
            clear_fake_defuse(b);
            clear_vantage_mem(b);
            b.sky_route_threat = botskyshadow::RouteThreat{};
            b.sky_held_hold_idx = 0xFFFFFFFFu;
            b.sky_held_hold_zone = kNoZone;
        }
#ifndef BRAIN_MUTANT_A_DEATH_KEEPS_THE_MINE_SPOT
        if (!alive) b.mine_spot = {};
#endif
    }

    void on_player_disconnect(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        b.active = false;
        b.alive = false;
#ifndef BRAIN_MUTANT_GRUDGE_LEAKS_DISCONNECT
        // Living Bots D1.1 (deduplicated with Track 2A.3): zero all grudge/streak/temperament state on disconnect!
        b.grudge.fill(0.0f);
        b.last_killer_ent = -1;
        b.last_death_ms = -100000;
        b.killstreak = 0;
        b.deathstreak = 0;
        b.temperament_init = false;
        b.nem_ent = -1;
        b.nem_tier = 0u;
        b.grudge_hunt_allowed = false;
        b.grudge_escalated_emitted = false;
        b.grudge_escalated_target = -1;
        b.streaker_target_ent = -1;
        b.mood = MOOD_CALM;
        b.mood_since_ms = 0;
        b.mood_target_ent = -1;
        b.mood_chat_ms = -100000;
        b.hot_mood_emitted_streak = 0;
        b.clutch_chat_emitted = false;
        b.last_kill_ms = -100000;
        b.last_kill_victim = -1;
        for (int o = 0; o < static_cast<int>(kMaxBots); ++o) {
            if (o == bot_ent) continue;
            auto& ob = bots_[static_cast<std::size_t>(o)];
            ob.grudge[static_cast<std::size_t>(bot_ent)] = 0.0f;
            if (ob.last_killer_ent == bot_ent) ob.last_killer_ent = -1;
            if (ob.nem_ent == bot_ent) { ob.nem_ent = -1; ob.nem_tier = 0u; ob.grudge_hunt_allowed = false; }
            if (ob.mood_target_ent == bot_ent) ob.mood_target_ent = -1;
            if (ob.streaker_target_ent == bot_ent) ob.streaker_target_ent = -1;
        }
#endif
        b.guarded_obj_zone = kNoZone;
        b.committed_hunt_ent = -1;
        b.bloodlust_until_ms = 0;
        b.bloodlust_interrupt_armed = false;
        b.last_hands_busy = false;
        b.bomb_peek_next_ms = 0;
        b.bomb_peek_until_ms = 0;
        b.watched_lane_zone = kNoZone;
        b.watched_lane_until_ms = 0;
        clear_fake_defuse(b);
        clear_vantage_mem(b);
        clear_ear_inv(b);
        b.pending_action = BrainActionOut{};
        b.last_decision = BrainDecisionOut{};
        b.fire.clear();
        clear_sky(b);
        sky_places_.forget(bot_ent);
        drop_route(bot_ent);
        b.buddy_meta = BuddySlotMeta{};
        b.skill_prof = botskill::profile_for_preset(botskill::PresetId::kRegular);
        b.skill_prof_explicit = false;
        b.killer_spot = KillerSpotMemory{};
        for (int o = 0; o < static_cast<int>(kMaxBots); ++o) {
            if (o != bot_ent && bots_[static_cast<std::size_t>(o)].killer_spot.killer_ent == bot_ent) {
                bots_[static_cast<std::size_t>(o)].killer_spot = KillerSpotMemory{};
            }
        }
        b.mode_ctx = BotModeContext{};
        b.mode_wakeup.reset();
        b.util_ctx = BotUtilContext{};
        b.hm_out = botutil::HitmarkerOut{};
        b.hm_ms = -100000;
        b.util_smoke_valid = false;
        if (buddy_active_flag()) {
            buddy_.on_player_disconnect(bot_ent, buddy_now_u(last_team_tick_ms_));
        }
    }

    // Set bot profile & archetype (drawn once per bot; refreshes equipment/streaks cleanly).
    void set_profile(int bot_ent, const BotProfileIn& prof, bool reseed_archetype = true) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        b.active = true;
        const bool arch_changed = (!b.temperament_init) || (reseed_archetype && b.prof.archetype != prof.archetype);
        b.prof = prof;
        if (arch_changed) {
            init_bot_temperament(b, prof.archetype);
            b.camper_mode_rolled = false;
            b.camper_room_mode = false;
            b.roam_ambush_active = false;
            b.roam_ambush_dur_ms = 0;
            b.roam_ambush_checked_zone = kNoZone;
            b.roam_ambush_cd_until_ms = 0;
        }
    }

    void set_match_state(const MatchStateIn& m) noexcept {
        match_ = m;
        if (buddy_active_flag()) sync_buddy_config();
    }

    // Live cover switch (retreats). Off by default, and off without a callback. Kept across maps and rounds.
    void set_live_cover(bool on, ShotLineFn fn, void* user = nullptr) noexcept {
        retreat_line_ = on ? fn : nullptr;
        retreat_user_ = user;
    }
    bool live_cover_on() const noexcept { return retreat_line_ != nullptr; }

    // Hold cover switch (bots holding a site, flag or lane). Separate from set_live_cover; use the same callback.
    void set_hold_cover(bool on, ShotLineFn fn, void* user = nullptr) noexcept {
        hold_line_ = on ? fn : nullptr;
        hold_user_ = user;
    }
    bool hold_cover_on() const noexcept { return hold_line_ != nullptr; }

    // Low cover (permanent tact_lowcover; legacy bots_fire_spots dvar retired).
    // Requires a trace callback (ShotLineFn) to run; optional low_fn feeds verified .btc1 low-cover spots ahead of
    // legacy zd->cover_pos fallback (null = graceful fallback when no .btc1 is loaded). Kept across maps and rounds.
    using LowCoverPtsFn = std::size_t (*)(
        int bot_ent, uint8_t my_zone, const Vec3f& bot_pos, const botfire::Enemy& enemy,
        std::array<botfire::V3, botfire::kMaxPoints>& out_pts, void* user) noexcept;
    void set_fire_spots(bool on, ShotLineFn fn, void* user = nullptr,
                        LowCoverPtsFn low_fn = nullptr, void* low_user = nullptr) noexcept {
        fire_line_ = on ? fn : nullptr;
        fire_user_ = user;
        btc1_low_cover_fn_ = on ? low_fn : nullptr;
        btc1_low_cover_user_ = low_user;
        if (fire_line_ == nullptr) {
            for (auto& b : bots_) b.fire.clear();
        }
    }
    bool fire_spots_on() const noexcept { return fire_line_ != nullptr; }
    LowCoverPtsFn btc1_low_cover_fn() const noexcept { return btc1_low_cover_fn_; }

    LineKind line_kind() const noexcept { return line_kind_; }  // of the line that is being asked
    int line_ignore_ent() const noexcept { return line_ignore_ent_; }  // entity to ignore during ask_sky_line (-1 = none)
    void set_spot_audit(SpotAuditFn fn, void* user = nullptr) noexcept {
        audit_ = fn;
        audit_user_ = user;
    }
    bool spot_audit_on() const noexcept { return audit_ != nullptr; }

    // Lab-only timer around cover searches and hold guard rechecks (behind bots_frame_cost 1). Kept across maps and
    // rounds. Off when either callback is null: zero clock reads, changes no decision.
    void set_cover_timer(CoverNowFn now_fn, CoverNoteFn note_fn, void* user = nullptr) noexcept {
        const bool ok = (now_fn != nullptr && note_fn != nullptr);
        cover_now_ = ok ? now_fn : nullptr;
        cover_note_ = ok ? note_fn : nullptr;
        cover_time_user_ = ok ? user : nullptr;
    }
    bool cover_timer_on() const noexcept { return cover_now_ != nullptr; }

    // Read-only, for the rows and the stuck log. No decision outside the low-cover code uses them.
    const botfire::Use& fire_use(int bot_ent) const noexcept {
        static const botfire::Use none{};
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots))
            ? bots_[static_cast<std::size_t>(bot_ent)].fire : none;
    }
    const botfire::UseCounters& fire_uses() const noexcept { return fire_uses_; }
    const botfire::Counters& fire_counts() const noexcept { return fire_c_; }

    // Low-clip reload switch. Off by default. It also needs BotBrainIn::clip_size. Kept across maps and rounds.
    void set_low_clip_reload(bool on) noexcept { low_clip_reload_ = on; }
    bool low_clip_reload_on() const noexcept { return low_clip_reload_; }

    // Gun switch-back switch. Off by default. It also needs the script's gun flags. Kept across maps and rounds.
    void set_gun_swap_back(bool on) noexcept { gun_swap_back_ = on; }
    bool gun_swap_back_on() const noexcept { return gun_swap_back_; }

    // Kept-airstrike switch for frags (off by default). UAVs are always unblocked (Killstreaks Phase 1A).
    void set_frag_past_strike(bool on) noexcept { frag_past_strike_ = on; }
    bool frag_past_strike_on() const noexcept { return frag_past_strike_; }

    // Sky guns (bots_sky_guns: 0 off, 1 guns, 2 guns and anti-air class). Anything else is
    // off, which is the default. Kept across maps and rounds. Pass the shared live-cover trace callback for Steps 4-6
    // (launcher action target/group, shots from a post, pick_spot + 48-a-frame sky sight checks).
    void set_sky_guns(int mode, ShotLineFn fn = nullptr, void* user = nullptr) noexcept {
        sky_guns_ = (mode == 1 || mode == 2) ? mode : 0;
        sky_line_ = (sky_guns_ != 0) ? fn : nullptr;
        sky_user_ = (sky_guns_ != 0 && fn) ? user : nullptr;
        if (sky_guns_ == 0) {
            for (auto& b : bots_) clear_sky(b);
            sky_places_.clear();
        }
    }
    int sky_guns() const noexcept { return sky_guns_; }
    bool sky_line_on() const noexcept { return sky_line_ != nullptr; }

    // The aircraft that are up, on both sides (brain_sky_v2; SkyList::put() says how a list is sent). It's kept with the
    // switch off too, because other work will share it. A new map clears it.
    bool put_sky(int index, int count, const botsky::Craft& c, int32_t now_ms) noexcept {
        std::array<int, botsky::SkyList::kMax> prev{};
        int prev_n = 0;
        if (count == 0 || index + 1 == count) {
            const int n = sky_list_.size(now_ms);
            for (int i = 0; i < n && prev_n < botsky::SkyList::kMax; ++i) {
                prev[static_cast<std::size_t>(prev_n++)] = sky_list_.at(i).number;
            }
        }
        const bool ok = sky_list_.put(index, count, c, now_ms);
        if (ok && prev_n > 0) {
            const int cur_n = sky_list_.size(now_ms);
            for (int i = 0; i < prev_n; ++i) {
                const int num = prev[static_cast<std::size_t>(i)];
                bool still = false;
                for (int j = 0; j < cur_n; ++j) {
                    if (sky_list_.at(j).number == num) { still = true; break; }
                }
                if (!still) sky_places_.gone(num);
            }
        }
        return ok;
    }
    const botsky::SkyList& sky_list() const noexcept { return sky_list_; }
    SkyGunTarget sky_gun_target(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return SkyGunTarget{};
        return bots_[static_cast<std::size_t>(bot_ent)].sky_gun;
    }
    bool sky_gunner_has_place(int bot_ent, int aircraft) const noexcept {
        return sky_places_.has(bot_ent, aircraft);
    }
    const botsky::Places& sky_places() const noexcept { return sky_places_; }
    void sky_place_drop(int bot_ent) noexcept { sky_places_.drop(bot_ent); }
    void sky_place_forget(int bot_ent) noexcept { sky_places_.forget(bot_ent); }
    void sky_place_spawned(int bot_ent, int32_t now_ms) noexcept { sky_places_.spawned(bot_ent, now_ms); }
    bool sky_place_take(const botsky::PlaceAsk& a) noexcept { return sky_places_.take(a); }

    // Confirmed player-caused class change raises grudge >= floor_val (60), never lowers.
    void on_kit_grudge(int bot_ent, int target_ent, float floor_val) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        if (target_ent < 0 || target_ent >= static_cast<int>(kMaxBots) || target_ent == bot_ent) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        b.grudge[static_cast<std::size_t>(target_ent)] =
            detail::clampf(botkit::apply_confirmed_grudge(b.grudge[static_cast<std::size_t>(target_ent)], floor_val), 0.0f, 100.0f);
    }

    // Shooting down an enemy aircraft rewards confidence (+14), triggers a hype
    // ripple for nearby teammates, and gives a bot pilot +20 grudge against the shooter.
    void on_sky_down(int shooter_ent, int pilot_ent, bool pilot_is_human, int32_t now_ms) noexcept {
        if (shooter_ent >= 0 && shooter_ent < static_cast<int>(kMaxBots)) {
            on_objective_event(shooter_ent, true, 14.0f);
            broadcast_hype_ripple(shooter_ent, now_ms);
        }
        if (!pilot_is_human && pilot_ent >= 0 && pilot_ent < static_cast<int>(kMaxBots) &&
            shooter_ent >= 0 && shooter_ent < static_cast<int>(kMaxBots) && pilot_ent != shooter_ent) {
            auto& p = bots_[static_cast<std::size_t>(pilot_ent)];
            p.grudge[static_cast<std::size_t>(shooter_ent)] =
                detail::clampf(p.grudge[static_cast<std::size_t>(shooter_ent)] + botkit::kPilotShotDownGrudgeBonus, 0.0f, 100.0f);
        }
    }
    botsky::Answer sky_mood_for(int team, int aircraft) const noexcept {
        const int side = ((match_.mode_flags & kModeFlagTeambased) != 0u)
                             ? ((team == kTeamAxis || team == kTeamAllies) ? team : 0)
                             : 0;
        return botsky::roll(match_seed_, side, aircraft);
    }
    int sky_kills_for(int team, int aircraft) const noexcept {
        const int side = ((match_.mode_flags & kModeFlagTeambased) != 0u)
                             ? ((team == kTeamAxis || team == kTeamAllies) ? team : 0)
                             : 0;
        for (const auto& k : sky_kills_) {
            if (k.aircraft == aircraft) return k.kills[static_cast<std::size_t>(side)];
        }
        return 0;
    }

    // Anti-air launcher state: one botsky::Launcher per bot. Its try is cleared on death, spawn,
    // disconnect, a new round and a new map. With the switch off, it does nothing and keeps no try. Nothing calls this
    // yet: the glue's body step will, with the inputs that LauncherIn lists.
    botsky::LauncherOut sky_step(int bot_ent, const botsky::LauncherIn& in) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return botsky::LauncherOut{};
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
#ifndef BRAIN_MUTANT_SKY_STEPS_WITH_THE_SWITCH_OFF
        if (sky_guns_ == 0 || !b.active || !b.alive) {
            b.sky.clear();
            return botsky::LauncherOut{};
        }
#endif
        return b.sky.step(in);
    }
    // How boldly this bot takes a launcher shot (botsky::group_of): its archetype's death_avoid and camp_bias, and its
    // confidence now against its normal. LauncherIn::group, read when a try starts.
    botsky::Group sky_group(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return botsky::Group::Middle;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
#ifdef BRAIN_MUTANT_SKY_GROUP_IGNORES_TRAITS
        return botsky::group_of(0.5f, 0.5f, b.confidence - b.base_conf);
#else
        const auto& tr = detail::traits_of(b.prof.archetype);
        return botsky::group_of(tr.death_avoid, tr.camp_bias, b.confidence - b.base_conf);
#endif
    }
    bool sky_trying(int bot_ent) const noexcept {
        return bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots) && bots_[static_cast<std::size_t>(bot_ent)].sky.trying();
    }
    void put_sky_bot(int bot_ent, const botsky::SkyBotIn& s) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        bots_[static_cast<std::size_t>(bot_ent)].sky_bot = s;
    }
    void on_sky_hit(int victim, botsky::Kind kind, int32_t now_ms) noexcept {
        if (victim < 0 || victim >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(victim)];
        if (botsky::is_aircraft(kind)) {
            b.sky_air_hit_ms[static_cast<std::size_t>(kind)] = now_ms;
        } else {
            b.sky_ground_hit_ms = now_ms;
        }
    }
    botsky::SkyBotIn sky_bot(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return botsky::SkyBotIn{};
        return bots_[static_cast<std::size_t>(bot_ent)].sky_bot;
    }
    int32_t sky_ground_hit_ms(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return botsky::kNever;
        return bots_[static_cast<std::size_t>(bot_ent)].sky_ground_hit_ms;
    }
    int32_t sky_air_hit_ms(int bot_ent, botsky::Kind kind) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots) || !botsky::is_aircraft(kind)) return botsky::kNever;
        return bots_[static_cast<std::size_t>(bot_ent)].sky_air_hit_ms[static_cast<std::size_t>(kind)];
    }
    botsky::LauncherOut sky_out(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return botsky::LauncherOut{};
        return bots_[static_cast<std::size_t>(bot_ent)].sky_out;
    }
    int32_t sky_target_ent(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return -1;
        return bots_[static_cast<std::size_t>(bot_ent)].sky_target_ent;
    }
    const botsky::Craft* sky_pick_craft(int bot_ent, int team, const Vec3f& origin, int32_t now_ms) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return nullptr;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        const bool teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        const int keep = b.sky.trying() ? b.sky.aircraft() : 0;
        return botsky::pick_craft(sky_list_, now_ms, keep, teambased, team, bot_ent, {origin.x, origin.y, origin.z});
    }
    botsky::LauncherIn sky_build_in(int bot_ent, const BotBrainIn& in, const BrainDecisionOut& out,
                                    const botsky::Craft& craft, bool clear_now, int32_t view_ms) const noexcept {
        botsky::LauncherIn lin{};
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return lin;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        lin.now_ms = in.now_ms;
        lin.aircraft = craft.number;
        lin.kind = craft.kind;
        lin.enemy = botsky::is_enemy(craft, (match_.mode_flags & kModeFlagTeambased) != 0u, in.team, bot_ent);
        const float skill01 = sky_notice_skill01(b);
        // When bots_sky_shadow is ON: respect Hardcore silence, AH-6 silence, visual spot, and air fire.
        // When OFF: preserve legacy public_call=true behavior for 100% bit-identical parity.
        lin.noticed_ms = sky_shadow_ ? sky_craft_noticed_ms(b, craft)
                                     : botsky::noticed_at(true, craft.appeared_ms, botsky::kNever, skill01);
        bool carrying_obj = in.is_bomb_carrier || b.prof.is_bomb_carrier;
        for (uint32_t j = 0; !carrying_obj && j < obj_count_; ++j) {
            if (objectives_[j].kind != OBJ_NONE && objectives_[j].kind != OBJ_FRONTLINE_ANCHOR &&
                objectives_[j].carrier_ent == bot_ent) carrying_obj = true;
        }
        lin.bot.carrying = carrying_obj;
        lin.bot.planting = b.sky_bot.planting;
        lin.bot.defusing = b.sky_bot.defusing;
        lin.bot.last_stand = b.sky_bot.last_stand;
        lin.bot.in_streak = b.sky_bot.in_streak;
        lin.bot.at_post = sky_at_post(b, in, out);
        lin.bot.sees_enemy = in.visible_enemies > 0 || in.has_target;
        lin.bot.health = in.health;
        lin.bot.ground_hit_ms = b.sky_ground_hit_ms;
        lin.goal_action = out.action.kind != ACT_NONE && out.action.kind != ACT_SHOOT_AIRSTREAK;
        lin.loaded = b.sky_bot.loaded;
        lin.spare = b.sky_bot.spare;
        lin.can_lock = botsky::sky_bot_can_lock(b.sky_bot, in.now_ms);
        lin.clear_now = clear_now;
        lin.view_ms = view_ms;
        lin.group = sky_group(bot_ent);
        lin.blind_eye = botsky::BlindEye{in.has_blindeye, b.sky_bot.spawn_perk};
        lin.air_hit_ms = botsky::is_aircraft(craft.kind)
                             ? b.sky_air_hit_ms[static_cast<std::size_t>(craft.kind)]
                             : botsky::kNever;
        return lin;
    }

    // No-empty-goal switch. Off by default. Kept across maps and rounds.
    void set_no_empty_goal(bool on) noexcept {
        no_empty_goal_ = on;
        if (!on) {
            for (auto& b : bots_) b.no_place = false;
        }
    }
    bool no_empty_goal_on() const noexcept { return no_empty_goal_; }

    // Nearest-area switch. Off by default. Kept across maps and rounds.
    void set_nearest_zone(bool on) noexcept { nearest_zone_ = on; }
    bool nearest_zone_on() const noexcept { return nearest_zone_; }

    // Mine spot switch. Off by default. Kept across maps and rounds. Off forgets every kept spot.
    void set_keep_mine_spot(bool on) noexcept {
        keep_mine_spot_ = on;
        if (!on) {
            for (auto& b : bots_) b.mine_spot = {};
        }
    }
    bool keep_mine_spot_on() const noexcept { return keep_mine_spot_; }

    // Breach wait switch (2.4). Off by default. Turning it on or off ends every running wait.
    void set_breach_wait(bool on) noexcept {
#ifdef BRAIN_MUTANT_BREACH_WAIT_SWITCH_IGNORED
        on = false;  // 2.4's code taken out
#endif
        if (on != breach_wait_) {
            for (auto& b : bots_) clear_breach(b);
        }
        breach_wait_ = on;
    }
    bool breach_wait_on() const noexcept { return breach_wait_; }

    // Noise Step 2: team-mode cap on simultaneous belief-hunt
    // teammates per zone (N=3 non-TDM; TDM team-size-aware 1 on 4v4 / 2 on 6v6+ cluster-aware).
    void set_hunt_spread(bool on) noexcept { hunt_spread_ = on; }
    bool hunt_spread_on() const noexcept { return hunt_spread_; }

    // Tunable 0%-100% Route & Flank Spread (bots_route_spread; default 50 = exact MW3 parity).
    // Immediately clears claims and drops all cached BotState::route plans when changed mid-match.
    void set_route_spread_pct(int pct) noexcept {
        const int clamped = (pct < 0) ? 50 : ((pct > 100) ? 100 : pct);
        if (clamped == route_spread_pct_) return;
        route_spread_pct_ = clamped;
        splitter_.clear_all();
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            drop_route(i);
            bots_[static_cast<std::size_t>(i)].route_spread_dirty = true;
        }
    }
    int route_spread_pct() const noexcept { return route_spread_pct_; }

    // Proposal D+ (bots_battlefront_v1): 2-bit bitmask (0=v1.0.11 legacy, 1=Core Anti-DHL/Battlefront/Overwatch,
    // 2=Fair Counter-Perch Flush, 3=both). Default member init is 0 (OFF) for bit-identical .bnir off replay!
    void set_battlefront_v1(int mask) noexcept {
        const int clamped = (mask < 0) ? 0 : ((mask > 3) ? 3 : mask);
        if (clamped == battlefront_v1_mask_) return;
        battlefront_v1_mask_ = clamped;
        splitter_.clear_all();
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            drop_route(i);
            bots_[static_cast<std::size_t>(i)].route_spread_dirty = true;
        }
    }
    int battlefront_v1() const noexcept { return battlefront_v1_mask_; }
    bool battlefront_core_on() const noexcept { return (battlefront_v1_mask_ & 1) != 0; }
    bool battlefront_flush_on() const noexcept { return (battlefront_v1_mask_ & 2) != 0; }

    // Tactical Objective Capture Behavior (bots_obj_tactics): Workstreams 1-3 (trigger-safe in-zone cover/spread,
    // arrival-only tactical crouch/prone, cached sector scan, anti-thrash imminent-danger peel-off).
    // C++ member default is STRICTLY false so offline .bnir replays stay 100% bit-identical!
    using ZoneOfPosFn = uint8_t (*)(const Vec3f& pt, void* user) noexcept;
    void set_obj_tactics(bool on, ZoneOfPosFn zfn = nullptr, void* zuser = nullptr) noexcept {
        obj_tactics_ = on;
        zone_of_pos_fn_ = on ? zfn : nullptr;
        zone_of_pos_user_ = on ? zuser : nullptr;
    }
    bool obj_tactics_on() const noexcept { return obj_tactics_; }
    bool frontline_dir_xy(int team, float& out_x, float& out_y) const noexcept {
        const int tctx = detail::team_to_ctx(team);
        if (tctx < 0 || !frontline_dir_valid_[static_cast<std::size_t>(tctx)]) return false;
        out_x = frontline_dir_xy_[static_cast<std::size_t>(tctx)].x;
        out_y = frontline_dir_xy_[static_cast<std::size_t>(tctx)].y;
        return true;
    }
    int last_obj_cap_rank(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return 0;
        return bots_[static_cast<std::size_t>(bot_ent)].last_obj_cap_rank;
    }
#ifdef BOTNAV_GAME_T4
    // WaW (T4) Unified Brain Objectives: bots_play_obj (0=Normal, 1=High, 2=Slayer; preserves hard_floor),
    // public route-claim clear (tank/vehicle entry & Op 903 override), and stagger-safe spread-dirty check.
    void set_play_obj_mode(int mode) noexcept {
        play_obj_mode_ = (mode >= 0 && mode <= 2) ? mode : 0;
    }
    int play_obj_mode() const noexcept { return play_obj_mode_; }
    void clear_bot_route(int bot_ent) noexcept { drop_route(bot_ent); }
    bool is_route_spread_dirty(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) &&
               bots_[static_cast<std::size_t>(bot_ent)].route_spread_dirty;
    }
#endif

    // Wave B: optional per-VantagePost BNA polygon dead-end mask injected at map init from glue
    // (rejects tiny single-entry dead-end mantle perches like Dome area 603 inside multi-area zones).
    void set_vantage_dead_end_mask(const uint8_t* mask, std::size_t count) noexcept {
        vantage_dead_end_mask_.fill(0u);
        vantage_dead_end_count_ = 0u;
        if (!mask || count == 0u) return;
        const std::size_t n = (count < vantage_dead_end_mask_.size()) ? count : vantage_dead_end_mask_.size();
        for (std::size_t i = 0u; i < n; ++i) vantage_dead_end_mask_[i] = mask[i] ? 1u : 0u;
        vantage_dead_end_count_ = n;
    }

    // Sky Shadow Map prep &:
    // Hardcore/AH-6 no-telepathy notice, 3,700 u Attack Heli range, 5 s spawn Blind Eye fix,
    // shelter roof stability, Assassin thermal-ride immunity, .bsk1 shaded holds/scramble/anti-clump,
    // [arrival, arrival+lock] AA Clear Sight spots, and per-bot RouteThreat. Off by default.
    void set_sky_shadow(bool on, ShotLineFn fn = nullptr, void* user = nullptr,
                        const botskyshadow::Bsk1Store* bsk1 = nullptr) noexcept {
        sky_shadow_ = on;
        sky_shadow_line_ = on ? fn : nullptr;
        sky_shadow_user_ = (on && fn) ? user : nullptr;
        bsk1_ = (on && bsk1 && bsk1->loaded()) ? bsk1 : nullptr;
        if (!on) {
            for (auto& b : bots_) {
                b.sky_seen = {};
                b.sky_spot_probe_ms = -10000;
                b.sky_route_threat = botskyshadow::RouteThreat{};
                b.sky_held_hold_idx = 0xFFFFFFFFu;
                b.sky_held_hold_zone = kNoZone;
            }
        }
    }
    bool sky_shadow_on() const noexcept { return sky_shadow_; }
    bool sky_shadow_line_on() const noexcept { return sky_shadow_line_ != nullptr; }
    const botskyshadow::Bsk1Store* sky_shadow_bsk1() const noexcept { return bsk1_; }
    bool sky_route_threat(int bot_ent, botskyshadow::RouteThreat& out) const noexcept {
        out = botskyshadow::RouteThreat{};
        if (!sky_shadow_ || bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& rt = bots_[static_cast<std::size_t>(bot_ent)].sky_route_threat;
        if (!rt.active) return false;
        out = rt;
        return true;
    }

    // Noise v2 Sec 3.5 #4: personal local-investigate goal candidate
    // toward latched heard cues (zero BeliefEngine writes; bit-identical OFF).
    void set_hearing_v2(bool on) noexcept {
        hearing_v2_ = on;
        if (!on) {
            for (auto& b : bots_) clear_ear_inv(b);
        }
    }
    bool hearing_v2_on() const noexcept { return hearing_v2_; }

    // Living Bots:
    void set_living_rework(bool on) noexcept {
        living_rework_ = on;
        if (!on) {
            chat_head_ = 0u;
            chat_cnt_ = 0u;
            hunt_announced_ent_ = -1;
            hunt_announced_streak_ = 0;
            for (auto& b : bots_) {
                b.nem_ent = -1;
                b.nem_tier = 0u;
                b.grudge_hunt_allowed = false;
                b.streaker_target_ent = -1;
                b.mood = MOOD_CALM;
                b.mood_target_ent = -1;
            }
        }
    }
    bool living_rework_on() const noexcept { return living_rework_; }

    void set_living_cfg(bool grudge_on, int grudge_max, bool hunt_on, int hunt_streak, int hunt_bots) noexcept {
        grudge_on_ = grudge_on;
        grudge_max_ = (grudge_max < 1) ? 1 : (grudge_max > 3 ? 3 : grudge_max);
        hunt_on_ = hunt_on;
        hunt_streak_ = (hunt_streak < 3) ? 3 : (hunt_streak > 15 ? 15 : hunt_streak);
        hunt_bots_ = (hunt_bots < 1) ? 1 : (hunt_bots > 3 ? 3 : hunt_bots);
    }

    // Event-Driven Buddy Teamwork
    void set_buddy_pairs(bool on) noexcept {
        buddy_pairs_ = on;
        if (!on) buddy_.on_round();
        sync_buddy_config();
    }
    bool buddy_pairs_on() const noexcept { return buddy_pairs_; }

    void set_buddy_human(bool on) noexcept {
        buddy_human_ = on;
        sync_buddy_config();
    }
    bool buddy_human_on() const noexcept { return buddy_human_; }

    void set_buddy_meta(int ent, const BuddySlotMeta& meta) noexcept {
        if (ent < 0 || ent >= static_cast<int>(kMaxBots)) return;
        bots_[static_cast<std::size_t>(ent)].buddy_meta = meta;
    }

    const botbuddy::BuddyLink& buddy_link(int ent) const noexcept { return buddy_.link_of(ent); }
    const botbuddy::BuddyStats& buddy_stats() const noexcept { return buddy_.stats(); }
    botbuddy::ModeKind buddy_mode() const noexcept { return buddy_mode_; }
    bool buddy_should_pause_route_split(int ent, int32_t now_ms) const noexcept {
        if (!buddy_active_flag()) return false;
        return buddy_.should_pause_route_split(ent, buddy_now_u(now_ms));
    }
    botbuddy::PersonalSpaceOut buddy_personal_space(int ent) const noexcept {
        botbuddy::PersonalSpaceOut out{};
        if (!buddy_active_flag() || ent < 0 || ent >= static_cast<int>(kMaxBots)) return out;
        const auto& link = buddy_.link_of(ent);
        if (link.buddy_role != botbuddy::ROLE_WINGMAN && link.buddy_role != botbuddy::ROLE_OVERWATCH) return out;
        if (link.buddy_ent < 0 || link.buddy_ent >= static_cast<int>(kMaxBots)) return out;
        const auto& wb = bots_[static_cast<std::size_t>(ent)];
        const auto& lb = bots_[static_cast<std::size_t>(link.buddy_ent)];
        if (!wb.active || !wb.alive || !lb.active || !lb.alive || wb.team != lb.team) return out;
        return botbuddy::compute_personal_space_yield(make_buddy_snap(ent, wb), make_buddy_snap(link.buddy_ent, lb));
    }

    // ---- Beat 1: Difficulty v3.2 (bots_skill_sheet=0), Mode Strategies v2 (bots_mode_strategy=0),
    //      and Tactical Utility v2.0 (bots_tactical_utility=0) switches, setters, and inspectors ----
    void set_skill_sheet(bool on) noexcept {
        skill_sheet_ = on;
        if (!on) {
            for (auto& b : bots_) b.killer_spot = KillerSpotMemory{};
        }
    }
    bool skill_sheet_on() const noexcept { return skill_sheet_; }

    void set_bot_skill_profile(int bot_ent, const botskill::BotSkillProfile& prof) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        b.skill_prof = prof;
        b.skill_prof_explicit = true;
    }
    void set_bot_preset(int bot_ent, botskill::PresetId preset) noexcept {
        set_bot_skill_profile(bot_ent, botskill::profile_for_preset(preset));
    }
    botskill::BotSkillProfile bot_skill_profile(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) {
            return botskill::profile_for_preset(botskill::PresetId::kRegular);
        }
        return effective_skill_profile(bots_[static_cast<std::size_t>(bot_ent)]);
    }

    bool killer_spot_active(int bot_ent, int32_t now_ms, uint8_t* out_zone = nullptr,
                            Vec3f* out_pos = nullptr, int32_t* out_killer = nullptr) const noexcept {
        if (!skill_sheet_ || bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& ks = bots_[static_cast<std::size_t>(bot_ent)].killer_spot;
        if (!ks.active || ks.killer_zone == kNoZone || now_ms >= ks.expires_ms) return false;
        if (out_zone) *out_zone = ks.killer_zone;
        if (out_pos) *out_pos = ks.killer_pos;
        if (out_killer) *out_killer = ks.killer_ent;
        return true;
    }

    void set_mode_strategy(bool on) noexcept {
        mode_strategy_ = on;
        if (!on) {
            for (auto& b : bots_) {
                b.mode_wakeup.reset();
                b.last_wake_bits = botmode::WAKE_NONE;
            }
        }
    }
    bool mode_strategy_on() const noexcept { return mode_strategy_; }
    botmode::ModeId mode_id() const noexcept { return mode_id_; }

    void set_bot_mode_context(int bot_ent, const BotModeContext& ctx) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        bots_[static_cast<std::size_t>(bot_ent)].mode_ctx = ctx;
    }
    void set_public_carrier_ping(int team, const botmode::PublicCarrierPing& ping) noexcept {
        const int idx = detail::team_to_ctx(team);
        if (idx >= 0 && idx < 2) carrier_pings_[static_cast<std::size_t>(idx)] = ping;
    }
    void set_human_context(int team, const botmode::HumanContext& hc) noexcept {
        const int idx = detail::team_to_ctx(team);
        if (idx >= 0 && idx < 2) human_ctx_[static_cast<std::size_t>(idx)] = hc;
    }

    botmode::TempoOut last_mode_tempo(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_tempo : botmode::TempoOut{};
    }
    uint32_t last_wakeup_bits(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_wake_bits : botmode::WAKE_NONE;
    }
    botmode::DomOut last_dom_out(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_dom : botmode::DomOut{};
    }
    botmode::CarrierOut last_carrier_out(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_carrier : botmode::CarrierOut{};
    }
    botmode::HillOut last_hill_out(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_hill : botmode::HillOut{};
    }
    botmode::MultiSiteOut last_multisite_out(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_multisite : botmode::MultiSiteOut{};
    }
    botmode::GunOicOut last_gun_oic_out(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_gun_oic : botmode::GunOicOut{};
    }
    botmode::InfectedOut last_infected_out(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_infected : botmode::InfectedOut{};
    }

    void set_tactical_utility(bool on) noexcept {
        tactical_utility_ = on;
        if (!on) {
            flash_lockouts_.reset();
            team_opening_nades_used_.fill(0);
            for (auto& b : bots_) {
                b.hm_out = botutil::HitmarkerOut{};
                b.hm_ms = -100000;
                b.util_smoke_valid = false;
                b.last_obj_util = botutil::ObjectiveUtilOut{};
                b.last_holdout_util = botutil::HoldoutGearOut{};
                b.last_combat_util = botutil::CombatUtilOut{};
            }
        }
    }
    bool tactical_utility_on() const noexcept { return tactical_utility_; }
    void set_nade_tempo(int tempo) noexcept { nade_tempo_ = (tempo < 0) ? 0 : (tempo > 2 ? 2 : tempo); }
    int nade_tempo() const noexcept { return nade_tempo_; }
    void set_play_nade(bool on) noexcept {
        play_nade_ = on;
        if (!on) {
            for (auto& b : bots_) {
                if (b.pending_action.kind == ACT_THROW_FRAG ||
                    b.pending_action.kind == ACT_THROW_TACTICAL ||
                    b.pending_action.kind == ACT_PLACE_MINE) {
                    b.pending_action = BrainActionOut{};
                }
                b.util_smoke_valid = false;
            }
        }
    }
    bool play_nade_on() const noexcept { return play_nade_; }
    void set_ambush_prone(bool on) noexcept { ambush_prone_ = on; }
    bool ambush_prone_on() const noexcept { return ambush_prone_; }
    void set_foresight(bool on) noexcept { foresight_on_ = on; }
    bool foresight_on() const noexcept { return foresight_on_; }
    // Floor validation/projection callback for buddy_personal_space() yield_pos (prevents off-mesh wall goals!).
    using FloorProjectFn = bool (*)(const Vec3f& in_pt, Vec3f& out_pt, void* user) noexcept;
    void set_floor_project(FloorProjectFn fn, void* user = nullptr) noexcept {
        floor_project_ = fn;
        floor_project_user_ = user;
    }
    bool floor_project_on() const noexcept { return floor_project_ != nullptr; }
    bool bot_mine_walk_pending(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        return bots_[static_cast<std::size_t>(bot_ent)].mine_walk_active;
    }
    bool bot_holdout_ear_snap_active(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        return bots_[static_cast<std::size_t>(bot_ent)].holdout_ear_snap_active;
    }
    // (Infected Mode Fix): instant 20 Hz infected hunter check for brain_glue (apply_tact_offangle).
    bool is_infected_hunter_bot(int bot_ent) const noexcept {
        if (mode_id_ != botmode::MODE_INFECT || bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        return (b.team == kTeamAxis) || b.mode_ctx.is_infected;
    }
    bool bot_camper_room_mode(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        return bots_[static_cast<std::size_t>(bot_ent)].camper_room_mode;
    }

    void set_bot_util_context(int bot_ent, const BotUtilContext& uctx) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& bs = bots_[static_cast<std::size_t>(bot_ent)];
        bs.util_ctx = uctx;
        bs.util_ctx_touched = true;
    }

    // Tactical Utility v2.0 Play 1: Public Hitmarker 1-2 Punch entry point (ev_damage_v2 forwards here).
    botutil::HitmarkerOut on_ordnance_hitmarker(int bot_ent, const Vec3f& hit_point,
                                                bool got_hitmarker, bool hit_blast_shield,
                                                bool was_tactical, int32_t now_ms) noexcept {
        botutil::HitmarkerOut out{};
        if (!tactical_utility_ || !play_nade_ || bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return out;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        botutil::HitmarkerInput hi{};
        hi.enabled = tactical_utility_;
        hi.mode = static_cast<botutil::ModeId>(mode_id_);
        hi.equip_mask = b.prof.equip_mask;
        hi.archetype_id = static_cast<uint8_t>(b.prof.archetype);
        hi.skill = to_util_skill(effective_skill_profile(b));
        hi.got_hitmarker = got_hitmarker;
        hi.hit_blast_shield = hit_blast_shield;
        hi.was_tactical = was_tactical;
        hi.hit_age_ms = 0u;
        hi.hit_point = botutil::Vec3f{hit_point.x, hit_point.y, hit_point.z};
        uint16_t walk_ds = 15u;
        if (graph_ && graph_->loaded() && b.my_zone < graph_->zone_count()) {
            const float d2 = std::sqrt(detail::dist2d_sq(b.origin, hit_point));
            walk_ds = static_cast<uint16_t>(detail::clampf(d2 / 22.0f, 1.0f, 250.0f));
        }
        hi.walk_time_ds = walk_ds;
        out = botutil::on_ordnance_hitmarker(hi);
        b.hm_out = out;
        b.hm_ms = now_ms;
        if (got_hitmarker) b.last_personal_combat_ms = now_ms;
        return out;
    }

    bool query_utility_smoke_target(int bot_ent, Vec3f* out_pos) const noexcept {
        if (!tactical_utility_ || bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (!b.util_smoke_valid) return false;
        if (out_pos) *out_pos = b.util_smoke_target;
        return true;
    }
    botutil::HitmarkerOut last_hitmarker_out(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].hm_out : botutil::HitmarkerOut{};
    }
    botutil::ObjectiveUtilOut last_objective_utility(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_obj_util : botutil::ObjectiveUtilOut{};
    }
    botutil::HoldoutGearOut last_holdout_utility(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_holdout_util : botutil::HoldoutGearOut{};
    }
    botutil::CombatUtilOut last_combat_utility(int bot_ent) const noexcept {
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) ? bots_[static_cast<std::size_t>(bot_ent)].last_combat_util : botutil::CombatUtilOut{};
    }

    // D4 Read-only telemetry/chat ring buffer (mutable queue so draining never mutates Brain decision state).
    bool has_chat_events() const noexcept { return chat_cnt_ > 0u; }
    std::size_t drain_chat_events(BrainChatEvent* out, std::size_t cap) const noexcept {
        std::size_t n = 0u;
        while (chat_cnt_ > 0u && n < cap) {
            if (out != nullptr) out[n] = chat_q_[chat_head_];
            chat_head_ = (chat_head_ + 1u) % kBrainChatQueueCap;
            --chat_cnt_;
            ++n;
        }
        return n;
    }
    void push_chat_event_external(uint8_t actor_ent, int8_t subject_ent, BrainChatKind kind,
                                  uint8_t detail, int32_t now_ms) const noexcept {
        if (!living_active_flag()) return;
        push_chat_event(actor_ent, subject_ent, kind, detail, now_ms);
    }
    // Read-only last-kill snapshot for Point-Blank / S&D Final-Kill Teabag.
    bool last_kill_info(int bot_ent, int32_t* out_ms, Vec3f* out_victim_pos,
                        bool* out_nem, bool* out_streaker, bool* out_sd_final) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (b.last_kill_ms <= 0 || b.last_kill_victim < 0) return false;
        if (out_ms) *out_ms = b.last_kill_ms;
        if (out_victim_pos) *out_victim_pos = b.last_kill_victim_pos;
        if (out_nem) *out_nem = b.last_kill_was_nem;
        if (out_streaker) *out_streaker = b.last_kill_was_streaker;
        if (out_sd_final) *out_sd_final = b.last_kill_was_sd_final;
        return true;
    }

    // Read-only S&D bomb state query (for Quiet Approach's < 18 s post-plant defuse sprint guard).
    bool sd_bomb_state(int bot_ent, bool* out_planted, float* out_timer_s, bool* out_is_defender) const noexcept {
        if (out_planted) *out_planted = false;
        if (out_timer_s) *out_timer_s = 0.0f;
        if (out_is_defender) *out_is_defender = false;
        const bool planted = (match_.mode_flags & kModeFlagBombPlanted) != 0u;
        if (out_planted) *out_planted = planted;
        if (out_timer_s) {
            *out_timer_s = (match_.bomb_left_ms > 0) ? (static_cast<float>(match_.bomb_left_ms) * 0.001f) : 0.0f;
        }
        if (out_is_defender && bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) {
            const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
            bool def = (b.prof.role_override == 1u);
            if (!def && planted && b.team != kTeamNone) {
                for (uint32_t j = 0u; j < obj_count_; ++j) {
                    const auto& ob = objectives_[j];
                    if (ob.kind == OBJ_INTERACT_POINT && (ob.obj_flags & kObjFlagIsDefuse) != 0u &&
                        (ob.owner_team == kTeamNone || ob.owner_team == b.team)) {
                        def = true;
                        break;
                    }
                }
            }
            *out_is_defender = def;
        }
        return planted;
    }

    // Read-only S&D + carrier query for Quiet Approach (works pre-plant AND post-plant!).
    SdQuietState sd_quiet_state(int bot_ent, int fallback_team = 0) const noexcept {
        SdQuietState out{};
        out.valid = true;
        out.planted = (match_.mode_flags & kModeFlagBombPlanted) != 0u;
        out.bomb_timer_s = (match_.bomb_left_ms > 0)
                               ? (static_cast<float>(match_.bomb_left_ms) * 0.001f)
                               : (out.planted ? 0.0f : 45.0f);
        out.clock_left_s = (match_.time_limit_ms > 0)
                               ? ((match_.time_left_ms > 0) ? (static_cast<float>(match_.time_left_ms) * 0.001f) : 0.0f)
                               : 120.0f;
        if (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) {
            const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
            const uint8_t team = (b.team != kTeamNone)
                                     ? static_cast<uint8_t>(b.team)
                                     : ((fallback_team == 1 || fallback_team == 2)
                                            ? static_cast<uint8_t>(fallback_team)
                                            : static_cast<uint8_t>(kTeamNone));
            out.carrying_obj = b.prof.is_bomb_carrier;
            bool def = (b.prof.role_override == 1u);
            bool atk = b.prof.is_bomb_carrier;
            for (uint32_t j = 0u; j < obj_count_; ++j) {
                const auto& ob = objectives_[j];
                if (ob.kind == OBJ_NONE || ob.kind == OBJ_FRONTLINE_ANCHOR) continue;
                if (ob.carrier_ent == bot_ent) out.carrying_obj = true;
                if (team != kTeamNone && ob.kind == OBJ_INTERACT_POINT) {
                    if ((ob.obj_flags & kObjFlagDefensePost) != 0u && ob.owner_team == team) {
                        def = true;
                    }
                    if ((ob.obj_flags & kObjFlagIsDefuse) != 0u &&
                        (ob.owner_team == kTeamNone || ob.owner_team == team)) {
                        def = true;
                    }
                    if ((ob.obj_flags & kObjFlagRequiresCarrier) != 0u &&
                        (ob.owner_team == kTeamNone || ob.owner_team == team)) {
                        atk = true;
                    }
                }
            }
            if (def) {
                out.is_defender = true;
                out.is_attacker = false;
            } else if (atk || team == kTeamAxis || team == kTeamAllies) {
                out.is_attacker = true;
                out.is_defender = false;
            }
        }
        return out;
    }

    // Diagnostic decision trace of how each bot picks its goal. Off by default. Turning it on or off
    // starts the records again. Read-only: no decision uses them.
    void set_decision_trace(bool on) noexcept {
        if (on != decision_trace_) decision_traces_.fill(DecisionTrace{});
        decision_trace_ = on;
    }
    bool decision_trace_on() const noexcept { return decision_trace_; }
    const DecisionTrace& decision_trace(int bot_ent) const noexcept {
        static const DecisionTrace kEmpty{};
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots))
            ? decision_traces_[static_cast<std::size_t>(bot_ent)] : kEmpty;
    }

    // For spacing on a shared route (botnav_trade_gap.hpp). Read-only: no decision uses them.
    // A bot's chance of using it (A2): its cohesion x its lobby's coord_mult, 0 to 1
    float trade_gap_chance(int bot_ent, int team) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots) || (team != kTeamAxis && team != kTeamAllies)) return 0.0f;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        return detail::clampf(detail::cohesion_of(b.prof.archetype) * botroute::coord_mult(route_lobby(team)), 0.0f, 1.0f);
    }

    // true hard-clock / hard-floor urgency for cov_active, route_split, and trade_gap
    // (decoupled from urgent_interrupt so Buddy Trade Swings, killer-spot hunts, and fresh HQ spawns keep full
    // cover-routing and flank detours ON!).
    bool goal_is_urgent(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        return b.last_decision.valid && b.route_clock_urgent;
    }

    // Explicit alias for botnav_body_glue.inl
    bool route_clock_urgent(int bot_ent) const noexcept {
        return goal_is_urgent(bot_ent);
    }

    // Unified cooldown check on BrainEngine (never burns cooldown on Pass 1 solver check).
    bool choke_react_ready(int bot_ent, int32_t now_ms) const noexcept {
        if (!graph_ || !belief_ || !graph_->loaded() || !belief_->loaded()) return false;
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (!b.active || !b.alive || b.route_clock_urgent) return false;
        if ((match_.mode_flags & kModeFlagTeambased) == 0u) return false;
        return now_ms >= b.choke_react_cd_until_ms;
    }

    // Pure const Local 4-Way Doorway / Choke React evaluator.
    // Strictly local (<= 350 u), 350..4,500 ms death window preserving spray-transfers, unified 6 s per-bot
    // cooldown on BrainEngine (std::max(in.cooldown_until_ms, b.choke_react_cd_until_ms)), Game Sense curve.
    // Pass 1 (!in.solver_checked) NEVER burns cooldown (out.next_cooldown_ms = 0). Pass 2 evaluates
    // DOUBLE_SWING BEFORE Unc STANDOFF across broadened archetypes + active BuddyLink + human teammates,
    // with 650-1050 ms sync hold and < 120 u instant release.
    ChokeReactOut eval_choke_react(int bot_ent, const ChokeReactIn& in) const noexcept {
        ChokeReactOut out{};
        if (!graph_ || !belief_ || !graph_->loaded() || !belief_->loaded()) return out;
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots) || !in.alive) return out;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (!b.active || in.target_visible || b.route_clock_urgent) return out;
        if ((match_.mode_flags & kModeFlagTeambased) == 0u) return out;
        const int32_t eff_cd = (in.cooldown_until_ms > b.choke_react_cd_until_ms)
            ? in.cooldown_until_ms : b.choke_react_cd_until_ms;
        if (in.now_ms < eff_cd) return out;
        if (!b.last_decision.valid || !b.last_decision.is_active_play) return out;
        const int ctx = belief_->context_for_ent(bot_ent);
        if (ctx < 0) return out;

        botnav::belief::RecentDeath rds[botnav::belief::kRecentDeathRingSize]{};
        const std::size_t n_rd = belief_->collect_recent_deaths(ctx, rds, botnav::belief::kRecentDeathRingSize);
        if (n_rd == 0u) return out;

        const uint32_t Z = graph_->zone_count();
        const botnav::belief::RecentDeath* picked = nullptr;
        for (std::size_t i = 0u; i < n_rd; ++i) {
            const auto& rd = rds[i];
            if (rd.death_zone >= Z) continue;
            const int32_t age_ms = in.now_ms - rd.ms;
#ifdef BRAIN_MUTANT_T3_CHOKE_IGNORES_SPRAY_WINDOW
            if (age_ms < 0 || age_ms > 4500) continue;
#else
            if (age_ms < 350 || age_ms > 4500) continue;  // preserve 350-500 ms spray-transfer window!
#endif
            if (in.my_zone == rd.death_zone) continue;    // already inside death room — fight, don't brake!
            const Vec3f ep{rd.entry_pos.x, rd.entry_pos.y, rd.entry_pos.z};
            if (detail::dist2d_sq(in.origin, ep) > 350.0f * 350.0f) continue;
            if (std::fabs(in.origin.z - ep.z) > 128.0f) continue;

            // Verify doorway lies ahead along bot's upcoming path / goal
            const bool on_path =
                (b.last_decision.target_zone == rd.death_zone) ||
                (b.route.ok && b.route.on_lane(rd.death_zone)) ||
                (rd.from_zone < Z && rd.from_zone == in.my_zone);
            const float gx = b.last_decision.goal_pos.x - in.origin.x;
            const float gy = b.last_decision.goal_pos.y - in.origin.y;
            const float ex = ep.x - in.origin.x;
            const float ey = ep.y - in.origin.y;
            const bool ahead_dot = (gx * ex + gy * ey) > 0.0f;
            if (!on_path && !ahead_dot) continue;
            picked = &rd;
            break;
        }
        if (!picked) return out;

        // Game Sense probability curve: ~20% Rookie (10) / ~65% Regular (50) / ~93% Vet/Legend/Unc (85-95)
        const auto bsp = effective_skill_profile(b);
        const float gs = skill_sheet_ ? bsp.game_sense : 65.0f;
        const float prob = botmode::curve3(gs, 0.20f, 0.65f, 0.93f);
        uint64_t h = match_seed_ ^ (static_cast<uint64_t>(bot_ent + 1) * 0x9E3779B97F4A7C15ull) ^
                     (static_cast<uint64_t>(static_cast<uint32_t>(picked->ms)) * 0xBF58476D1CE4E5B9ull) ^
                     (static_cast<uint64_t>(picked->death_zone) << 17);
        const float roll = detail::rand01(h);
        if (roll > prob) return out;

        out.death_zone = picked->death_zone;
        out.from_zone = picked->from_zone;
        out.entry_exit_id = picked->entry_exit_id;
        out.entry_pos = Vec3f{picked->entry_pos.x, picked->entry_pos.y, picked->entry_pos.z};
        out.death_pos = Vec3f{picked->pos.x, picked->pos.y, picked->pos.z};
        out.next_cooldown_ms = in.now_ms + 6000;

        // (1) Solver-confirmed utility throw FIRST: body_glue ONLY brakes if offhand solver accepts arc!
        if (in.has_utility && !in.team_throw_saturated) {
            if (!in.solver_checked) {
                out.kind = CHOKE_REACT_UTILITY;
                out.wants_brake = false;  // query solver before braking (zero doorway stutter!)
#ifndef BRAIN_MUTANT_W2_CHOKE_BURNS_CD_PASS1
                out.next_cooldown_ms = 0;  // NEVER burn cooldown on Pass 1 check!
#endif
                return out;
            }
            if (in.solver_accepted_throw) {
                out.kind = CHOKE_REACT_UTILITY;
                out.wants_brake = true;
                return out;
            }
            // Solver rejected arc -> fall straight through to (2)/(3)/(4) with zero stutter!
        }

        const ArchetypeId aid = b.prof.archetype;
        auto is_aggro_swing = [](ArchetypeId id) noexcept {
#ifdef BRAIN_MUTANT_W2_CHOKE_OLD_DOUBLE_SWING
            return id == ARCH_RUSHER || id == ARCH_POINTMAN || id == ARCH_SWEAT ||
                   id == ARCH_RIFLEMAN || id == ARCH_FEMBOY;
#else
            return id == ARCH_RUSHER || id == ARCH_POINTMAN || id == ARCH_SWEAT ||
                   id == ARCH_RIFLEMAN || id == ARCH_FEMBOY ||
                   id == ARCH_TEAMPLAYER || id == ARCH_DEMOLITIONIST || id == ARCH_HEAVY ||
                   id == ARCH_LURKER || id == ARCH_LOUDMOUTH || id == ARCH_STREAMER ||
                   id == ARCH_GREMLIN;
#endif
        };
        auto is_standoff_arch = [&](ArchetypeId id) noexcept {
            if (id == ARCH_HEAVY || id == ARCH_MARKSMAN || id == ARCH_CAMPER ||
                id == ARCH_COWARD || id == ARCH_RAT) return true;
            // Unc calm_feet standoff option when not a dedicated flanker
            if (b.prof.never_tilts && gs >= 85.0f &&
                id != ARCH_LURKER && id != ARCH_RUSHER && id != ARCH_SWEAT) return true;
            return false;
        };

        const uint32_t now_u = buddy_now_u(in.now_ms);
        const auto& blink = buddy_.link_of(bot_ent);
        const int active_buddy_ent = (buddy_active_flag() && blink.buddy_role != botbuddy::ROLE_NONE &&
                                      now_u < blink.buddy_until_ms)
                                         ? static_cast<int>(blink.buddy_ent) : -1;

        // (2): Hold & Double-Swing BEFORE Unc STANDOFF!
        // Includes Teamplayer/Demolitionist/Heavy/Lurker/Loudmouth/Streamer/Gremlin + active BuddyLink pairs
        // + human teammates within walk_time_ds <= 18 & |dz| <= 72 u, 650-1050 ms pause, < 120 u release.
        if (is_aggro_swing(aid) || active_buddy_ent >= 0) {
            int best_partner = -1;
            float best_d2 = 1e9f;
            for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
                if (oe == bot_ent) continue;
                const auto& o = bots_[static_cast<std::size_t>(oe)];
                if (!o.active || !o.alive || o.team != b.team) continue;
                if (o.my_zone == picked->death_zone) continue;
                const bool is_buddy = (oe == active_buddy_ent);
#ifdef BRAIN_MUTANT_W2_CHOKE_OLD_DOUBLE_SWING
                if (!is_aggro_swing(o.prof.archetype)) continue;
                const float d2 = detail::dist2d_sq(in.origin, o.origin);
                if (d2 > 200.0f * 200.0f || std::fabs(in.origin.z - o.origin.z) > 96.0f) continue;
#else
                if (!is_buddy && !o.buddy_meta.is_human && !is_aggro_swing(o.prof.archetype)) continue;
                if (std::fabs(in.origin.z - o.origin.z) > 72.0f) continue;
                const float d2 = detail::dist2d_sq(in.origin, o.origin);
                bool close_ok = false;
                if (in.my_zone < Z && o.my_zone < Z) {
                    const uint16_t wdo = (in.my_zone == o.my_zone) ? 0u : graph_->walk_time_ds(in.my_zone, o.my_zone);
                    close_ok = (wdo != kWalkUnreachable && wdo <= 18u && d2 <= 420.0f * 420.0f);
                } else {
                    close_ok = (d2 <= 260.0f * 260.0f);
                }
                if (!close_ok) continue;
#endif
                if (best_partner < 0 || is_buddy || d2 < best_d2) {
                    best_d2 = d2;
                    best_partner = oe;
                    if (is_buddy) break;
                }
            }
            if (best_partner >= 0) {
                out.kind = CHOKE_REACT_DOUBLE_SWING;
                out.partner_ent = best_partner;
#ifdef BRAIN_MUTANT_W2_CHOKE_OLD_DOUBLE_SWING
                out.partner_ready = (best_d2 <= 96.0f * 96.0f);
                out.hold_ms = 1000 + static_cast<int32_t>(detail::rand01(h) * 500.0f);  // 1.0..1.5 s
#else
                out.partner_ready = (best_d2 < 120.0f * 120.0f);
                out.hold_ms = 650 + static_cast<int32_t>(detail::rand01(h) * 400.0f);  // 650..1050 ms
#endif
                out.wants_brake = !out.partner_ready;
                return out;
            }
        }

        // (4) Standoff Hold & Bait (3-5 s): Heavy / Marksman / Camper / Coward / Corner Rat / Unc calm_feet
        if (is_standoff_arch(aid)) {
            out.kind = CHOKE_REACT_STANDOFF;
            out.hold_ms = 3000 + static_cast<int32_t>(detail::rand01(h) * 2000.0f);  // 3.0..5.0 s
            out.wants_brake = true;
            return out;
        }

        // (3) Solo Wrap Wide: 12 s local portal avoid at entry_pos + force_replan_free + Role::kFlank
        out.kind = CHOKE_REACT_WRAP;
        out.avoid_ms = 12000;
        out.wants_brake = false;
        return out;
    }

    // Unified Choke-React commit mutator (called by body_glue via trace_brain_commit_choke_react
    // AND internally by decide_bot). Commits cooldown on BrainEngine ONLY on accepted utility throws or
    // Pass 2 DOUBLE_SWING/STANDOFF/WRAP, and stores navmesh-safe Wide+Tight room targets for double swings!
    void commit_choke_react(int bot_ent, const ChokeReactOut& cro, int32_t now_ms,
                            const Vec3f& bot_origin, uint8_t my_zone,
                            bool has_split_targets = false,
                            const Vec3f& wide_pos = Vec3f{},
                            const Vec3f& tight_pos = Vec3f{}) noexcept {
        if (!graph_ || !graph_->loaded()) return;
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        if (cro.kind == CHOKE_REACT_NONE) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (!b.active) return;

        const uint32_t Z = graph_->zone_count();
        const int32_t cd_ms = (cro.next_cooldown_ms > now_ms) ? cro.next_cooldown_ms : (now_ms + 6000);

        if (cro.kind == CHOKE_REACT_UTILITY) {
            if (cro.wants_brake) {
                b.choke_react_cd_until_ms = cd_ms;
            }
            return;
        }

        if (cro.kind == CHOKE_REACT_DOUBLE_SWING) {
            b.choke_react_cd_until_ms = cd_ms;
            Vec3f my_swing{};
            Vec3f partner_swing{};
            bool swing_ok = false;
            if (cro.death_zone < Z) {
                const auto* hz = graph_->zone(cro.death_zone);
                const Vec3f center{hz->center[0], hz->center[1], hz->center[2]};
                if (has_split_targets && detail::dist2d_sq(wide_pos, tight_pos) >= 28.0f * 28.0f) {
                    my_swing = wide_pos;
                    partner_swing = tight_pos;
                } else if (hz->cover_count >= 2u) {
                    const Vec3f c0{hz->cover_pos[0][0], hz->cover_pos[0][1], hz->cover_pos[0][2]};
                    const Vec3f c1{hz->cover_pos[1][0], hz->cover_pos[1][1], hz->cover_pos[1][2]};
                    if (detail::dist2d_sq(c0, c1) >= 28.0f * 28.0f) {
                        my_swing = c0;
                        partner_swing = c1;
                    } else {
                        my_swing = center;
                        partner_swing = center;
                    }
                } else {
                    my_swing = center;
                    partner_swing = center;
                }
                swing_ok = true;
            }
            if (swing_ok) {
                b.choke_swing_zone = cro.death_zone;
                b.choke_swing_pos = my_swing;
                b.choke_swing_until_ms = now_ms + (cro.partner_ready ? 2500 : (cro.hold_ms + 2500));
                if (cro.partner_ent >= 0 && cro.partner_ent < static_cast<int>(kMaxBots)) {
                    auto& po = bots_[static_cast<std::size_t>(cro.partner_ent)];
                    if (po.active && po.alive && po.team == b.team && !po.buddy_meta.is_human) {
                        po.choke_swing_zone = cro.death_zone;
                        po.choke_swing_pos = partner_swing;
                        po.choke_swing_until_ms = b.choke_swing_until_ms;
                    }
                }
            }
            if (!cro.partner_ready) {
                b.choke_hold_kind = CHOKE_REACT_DOUBLE_SWING;
                b.choke_hold_until_ms = now_ms + cro.hold_ms;
                b.choke_hold_pos = bot_origin;
                b.choke_hold_look = Vec3f{cro.entry_pos.x, cro.entry_pos.y, cro.entry_pos.z + 48.0f};
                b.choke_hold_zone = my_zone;
                b.choke_partner_ent = cro.partner_ent;
            } else {
                b.choke_hold_kind = CHOKE_REACT_NONE;
                b.choke_hold_until_ms = 0;
                b.choke_partner_ent = -1;
            }
            return;
        }

        if (cro.kind == CHOKE_REACT_STANDOFF) {
            b.choke_hold_kind = CHOKE_REACT_STANDOFF;
            b.choke_hold_until_ms = now_ms + cro.hold_ms;
            b.choke_hold_pos = bot_origin;
            b.choke_hold_look = Vec3f{cro.entry_pos.x, cro.entry_pos.y, cro.entry_pos.z + 48.0f};
            b.choke_hold_zone = my_zone;
            b.choke_partner_ent = -1;
            b.choke_react_cd_until_ms = cd_ms;
            return;
        }

        if (cro.kind == CHOKE_REACT_WRAP) {
            b.choke_wrap_until_ms = now_ms + cro.avoid_ms;
            b.choke_react_cd_until_ms = cd_ms;
        }
    }

    // kNone without a way, or with the switch off. kAnticipate while the bot waits.
    botroute::Role role_of(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return botroute::Role::kNone;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (b.last_decision.valid && b.last_decision.intent == INTENT_ANTICIPATE) return botroute::Role::kAnticipate;
        return b.role;
    }

    // The bot's way. Follow it only if steer is set and the goal is in its last area (botroute::area_extra_s).
    const botroute::Plan& route_plan(int bot_ent) const noexcept {
        static const botroute::Plan none{};
        return (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots))
            ? bots_[static_cast<std::size_t>(bot_ent)].route : none;
    }

    // The lobby's number for this team's route splitting (a siege lobby has a blitz and a fortress side)
    botroute::Lobby route_lobby(int team) const noexcept {
        switch (chemistry_) {
            case CHEM_TURF_WAR_BLITZ:     return botroute::Lobby::kBlitz;
            case CHEM_TACTICAL_CROSSFIRE: return botroute::Lobby::kCrossfire;
            case CHEM_POWDER_KEG_RIVALRY: return botroute::Lobby::kPowderKeg;
            case CHEM_SIEGE_CLASH:
                return team == siege_blitz_team_ ? botroute::Lobby::kSiegeBlitz : botroute::Lobby::kSiegeFortress;
            default:                      return botroute::Lobby::kBalanced;
        }
    }

    void clear_objectives() noexcept {
        for (uint32_t i = 0; i < kMaxObjectives; ++i) objectives_[i] = ObjectiveDescriptor{};
        obj_count_ = 0u;
    }

    bool set_objective(uint32_t slot, const ObjectiveDescriptor& desc) noexcept {
        if (slot >= kMaxObjectives) return false;
        objectives_[slot] = desc;
        if (mode_id_ == botmode::MODE_CTF && desc.owner_team != kTeamNone) {
            const int tc = detail::team_to_ctx(desc.owner_team);
            if (tc >= 0) {
                const auto u = static_cast<std::size_t>(tc);
                if ((desc.kind == OBJ_INTERACT_POINT && (desc.obj_flags & kObjFlagDefensePost) != 0u) ||
                    (desc.kind == OBJ_COLLECT_ITEM && (desc.obj_flags & kObjFlagEnemyOnly) != 0u)) {
                    ctf_home_pos_[u] = desc.pos;
                    ctf_home_valid_[u] = true;
                } else if (desc.kind == OBJ_ESCORT_CARRIER &&
                           (desc.deliver_zone != kNoZone ||
                            desc.deliver_pos.x != 0.0f || desc.deliver_pos.y != 0.0f || desc.deliver_pos.z != 0.0f)) {
                    ctf_home_pos_[u] = desc.deliver_pos;
                    ctf_home_valid_[u] = true;
                }
            }
        }
        uint32_t cnt = 0u;
        for (uint32_t i = 0; i < kMaxObjectives; ++i) {
            if (objectives_[i].kind != OBJ_NONE) cnt = i + 1u;
        }
        obj_count_ = cnt;
        battlefront_objs_dirty_ = true;
        return true;
    }

    // ---- Event Feeders (honest events only; connected natively in botnav_brain_glue.inl) ----

    void on_damage_taken(int victim_ent, int attacker_ent, int32_t damage, int32_t now_ms,
                         const Vec3f& vdir = Vec3f{0.0f, 0.0f, 0.0f}) noexcept {
        if (victim_ent < 0 || victim_ent >= static_cast<int>(kMaxBots)) return;
        auto& v = bots_[static_cast<std::size_t>(victim_ent)];
        const float dmg_f = detail::clampf(static_cast<float>(damage) * 0.45f, 6.0f, 45.0f);
        v.pressure = detail::clampf(v.pressure + dmg_f, 0.0f, 100.0f);
        v.last_contact_ms = now_ms;
        v.last_personal_combat_ms = now_ms;
        v.last_fight_ms = now_ms;
        v.last_damage_ms = now_ms;
        // Survived exchange on a holdout burns the overlook slightly too
        if (v.holdout_zone != kNoZone && v.my_zone == v.holdout_zone) {
            v.angle_burn = detail::clampf(v.angle_burn + 18.0f, 0.0f, 100.0f);
        }
        // Moment #2: 4 s Belief-only Trade Swing on heavy damage (>= 45)!
        if (buddy_active_flag() && graph_ != nullptr && damage >= botbuddy::kHeavyDamageMin) {
            sync_buddy_config();
            std::array<botbuddy::SlotSnap, botbuddy::kMaxSlots> snaps{};
            build_buddy_snaps(snaps, now_ms);
            const auto gcb = build_buddy_graph();
            buddy_.on_teammate_down_or_heavy_hit(
                victim_ent, attacker_ent, damage, false, buddy_now_u(now_ms),
                snaps.data(), botbuddy::kMaxSlots, gcb);
        }
        // Proposal D+ WS3.2: Fair admitted-intel Counter-Perch OverwatchThreat (NEVER reads unseen enemy!)
        record_overwatch_threat(victim_ent, attacker_ent, /*is_kill=*/false, now_ms, vdir);
    }

    // Honest kill/death event: updates Confidence via Surprise Rule, Hunger/Bloodlust, Grudge,
    // Holdout angle_burn, and Local Contagion Ripples.
    void on_kill_death(int killer_ent, int victim_ent, bool humiliating_or_obj, int32_t now_ms) noexcept {
        const float grav_base = compute_event_gravity(16.0f);

        const bool living_on = living_active_flag();
        const bool is_teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        int32_t victim_prev_streak = 0;
        if (victim_ent >= 0 && victim_ent < static_cast<int>(kMaxBots)) {
            victim_prev_streak = bots_[static_cast<std::size_t>(victim_ent)].killstreak;
        }

        // 1. Killer side
        if (killer_ent >= 0 && killer_ent < static_cast<int>(kMaxBots) && killer_ent != victim_ent) {
            auto& k = bots_[static_cast<std::size_t>(killer_ent)];
            const auto& tr = detail::traits_of(k.prof.archetype);
            const float expected = compute_honest_expected(killer_ent);
            const float dc = grav_base * (1.0f - expected);
            k.confidence = detail::clampf(k.confidence + dc, 0.0f, 100.0f);
            k.last_contact_ms = now_ms;
            k.last_personal_combat_ms = now_ms;
            k.killstreak += 1;
            k.deathstreak = 0;

            // Relieve grudge on revenge kill (capture last-kill snapshot for Point-Blank Teabag)
            bool was_nem_kill = false;
            bool was_streaker_kill = false;
            bool was_sd_final = false;
            if (victim_ent >= 0 && victim_ent < static_cast<int>(kMaxBots)) {
                const auto& vic = bots_[static_cast<std::size_t>(victim_ent)];
                const bool enemy_kill = !is_teambased || (k.team != kTeamNone && vic.team != k.team);
                if (enemy_kill) {
                    was_nem_kill = (k.grudge[static_cast<std::size_t>(victim_ent)] >= 40.0f);
                    was_streaker_kill = (victim_prev_streak >= hunt_streak_);
                    if ((match_.mode_flags & kModeFlagFiniteLives) != 0u && is_teambased) {
                        const int opp_alive = (k.team == kTeamAxis) ? match_.alive_allies : match_.alive_axis;
                        if (opp_alive <= 1) was_sd_final = true;
                    }
                    k.last_kill_ms = now_ms;
                    k.last_kill_victim = victim_ent;
                    k.last_kill_victim_pos = vic.origin;
                    k.last_kill_was_nem = was_nem_kill;
                    k.last_kill_was_streaker = was_streaker_kill;
                    k.last_kill_was_sd_final = was_sd_final;
                    if (living_on && hunt_on_ && was_streaker_kill) {
                        push_chat_event(static_cast<uint8_t>(killer_ent), static_cast<int8_t>(victim_ent),
                                        CHAT_HUNT_STOP, static_cast<uint8_t>(victim_prev_streak < 255 ? victim_prev_streak : 255),
                                        now_ms);
                        if (hunt_announced_ent_ == victim_ent) {
                            hunt_announced_ent_ = -1;
                            hunt_announced_streak_ = 0;
                        }
                    }
                }
                k.grudge[static_cast<std::size_t>(victim_ent)] =
                    detail::clampf(k.grudge[static_cast<std::size_t>(victim_ent)] - 60.0f, 0.0f, 100.0f);
                if (was_nem_kill && k.grudge[static_cast<std::size_t>(victim_ent)] < 40.0f &&
                    k.grudge_escalated_target == victim_ent) {
                    k.grudge_escalated_emitted = false;
                    k.grudge_escalated_target = -1;
                }
            }

            // Archetype-split kill response:
            // when a roaming Lurker gets Kill #1 inside its active room ambush,
            // stay disciplined for the opposite-corner safe_cov1 revenge-catch instead of bloodlust-rushing out!
            if (tr.is_momentum && !k.roam_ambush_active) {
                // Momentum Bloodlust: 10-12 s +Hunger heat-check surge!
                k.bloodlust_until_ms = now_ms + 11000;
                k.bloodlust_interrupt_armed = true;
                k.hunger = detail::clampf(k.hunger + 16.0f, 0.0f, 100.0f);
                ++stats_.bloodlust_triggers;
            } else {
                // Normal kill sates hunger
                k.hunger = detail::clampf(k.hunger - 10.0f, 0.0f, 100.0f);
            }

            // Territorial Holdout Craft: kills from holdout_zone burn the angle
            // for ALL active holdout/roam-ambush bots (no tr.is_holdout gate so Lurker/Demo/Gremlin room ambushers
            // also accumulate Kill #1 +45 angle_burn -> safe_cov1 opposite-corner 15 s revenge-catch -> rotate after Kill #2).
            const bool k_holdout_intent =
                k.last_decision.valid &&
                (k.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                 k.last_decision.intent == INTENT_HOLDOUT_ROTATE);
#ifdef BRAIN_MUTANT_W3_C099_ROAM_NO_BURN
            const bool holdout_kill_eligible =
                tr.is_holdout && k.holdout_zone != kNoZone &&
                (k.my_zone == k.holdout_zone || k.my_zone == kNoZone);
            (void)k_holdout_intent;
#else
            const bool holdout_kill_eligible =
                k.holdout_zone != kNoZone &&
                (k.my_zone == k.holdout_zone || k.my_zone == kNoZone || k_holdout_intent);
#endif
            if (holdout_kill_eligible) {
                const bool repeat_victim = (victim_ent >= 0 && victim_ent == k.last_holdout_victim);
                const float burn_add = repeat_victim ? 60.0f : 45.0f;
                k.angle_burn = detail::clampf(k.angle_burn + burn_add, 0.0f, 100.0f);
                k.last_holdout_victim = victim_ent;
                if (k.holdout_kills < 255u) ++k.holdout_kills;
                if (is_respawn_combat_mode() && k.holdout_kills == 1u) {
                    k.holdout_revenge_catch_until_ms = now_ms + 15000;
                }
            }

            // Team momentum bump + honest 1-bit S&D dropped-bomb discovery on carrier kill
            const int kctx = detail::team_to_ctx(k.team);
            if (kctx >= 0) {
                team_mom_[kctx] = detail::clampf(team_mom_[kctx] + 0.14f, -1.0f, 1.0f);
                if (victim_ent >= 0 && victim_ent < static_cast<int>(kMaxBots)) {
                    const auto& vic = bots_[static_cast<std::size_t>(victim_ent)];
                    if (vic.team != k.team) {
                        if (vic.my_zone != kNoZone) {
                            last_enemy_kill_zone_[static_cast<std::size_t>(kctx)] = vic.my_zone;
                            last_enemy_kill_ms_[static_cast<std::size_t>(kctx)] = now_ms;
                        }
                        if (vic.prof.is_bomb_carrier) {
                            dropped_bomb_found_[static_cast<std::size_t>(kctx)] = true;
                        }
                    }
                }
            }

            // Local Contagion Ripple (multi-kill >= 2 in 6 s or high-lead surge within 700 u)
            if (now_ms - k.recent_kill_ms <= 6000) {
                ++k.recent_kills_n;
            } else {
                k.recent_kills_n = 1;
            }
            k.recent_kill_ms = now_ms;
            if (k.recent_kills_n >= 2 || tr.lead >= 0.70f) {
                broadcast_hype_ripple(killer_ent, now_ms);
            }
        }

        // 2. Victim side
        if (victim_ent >= 0 && victim_ent < static_cast<int>(kMaxBots)) {
            auto& v = bots_[static_cast<std::size_t>(victim_ent)];
            // Bug #6 (ALWAYS-ON): OIC personal 3-life scarcity tracks this bot's own remaining lives before shock!
            if (mode_id_ == botmode::MODE_OIC && v.mode_ctx.oic_lives_left > 0) {
                v.mode_ctx.oic_lives_left -= 1;
            }
            const float vic_grav = (mode_id_ == botmode::MODE_OIC)
                ? compute_event_gravity(16.0f, victim_ent)
                : grav_base;
            const float expected = compute_honest_expected(victim_ent);
#ifdef BRAIN_MUTANT_ONE_DEATH_RATTLES_TDM
            // Negative mutant: ignores Universal Leverage / Surprise rule -> 1 TDM death drops C by 35!
            const float dc = -35.0f;
            (void)expected;
            (void)vic_grav;
#else
            float dc = vic_grav * (0.0f - expected);
#ifndef BRAIN_MUTANT_UNC_TILTS
            if (living_on && v.prof.never_tilts) dc *= 0.50f;
#endif
#endif
            v.confidence = detail::clampf(v.confidence + dc, 0.0f, 100.0f);
            v.alive = false;
            v.opening_goal_zone = kNoZone;
            v.opening_goal_until_ms = 0;
            v.opening_goal_done = false;
            v.choke_swing_zone = kNoZone;
            v.choke_swing_until_ms = 0;
            v.opp_window_active = false;
            v.last_hq_unlocked = false;
            // Attribute aircraft kills for Shrug mood (if a live enemy aircraft hit victim within 500 ms).
            if (sky_guns_ != 0) {
                const bool teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
                const int n_air = sky_list_.size(now_ms);
                for (int i = 0; i < n_air; ++i) {
                    const auto& ac = sky_list_.at(i);
                    if (!botsky::is_aircraft(ac.kind) || !botsky::is_enemy(ac, teambased, v.team, victim_ent)) continue;
                    const int32_t hms = v.sky_air_hit_ms[static_cast<std::size_t>(ac.kind)];
                    if (hms != botsky::kNever && now_ms >= hms && (now_ms - hms) <= 500) {
                        const int side = teambased ? ((v.team == kTeamAxis || v.team == kTeamAllies) ? v.team : 0) : 0;
                        note_sky_kill(side, ac.number);
                        break;
                    }
                }
            }
#ifndef BRAIN_MUTANT_SKY_TRY_OUTLIVES_DEATH
            clear_sky(v);                  // anti-air try ends on death
#endif
            sky_places_.drop(victim_ent);
            v.killstreak = 0;
            v.deathstreak += 1;
            v.bloodlust_until_ms = 0;
            v.bloodlust_interrupt_armed = false;
            // Difficulty v3.2 Sec 1 #5: Killer-Spot Memory clears IMMEDIATELY when that killer dies in the killfeed!
#ifndef BRAIN_MUTANT_KILLER_SPOT_SURVIVES_KILLER_DEATH
            for (int o = 0; o < static_cast<int>(kMaxBots); ++o) {
                auto& ob = bots_[static_cast<std::size_t>(o)];
                if (ob.killer_spot.killer_ent == victim_ent) {
                    ob.killer_spot = KillerSpotMemory{};
                }
            }
#endif

            // Hunger + personal Grudge scaled by thin_skin & grudge_rate
            const bool repeat_killer = (killer_ent >= 0 && killer_ent == v.last_killer_ent &&
                                        (now_ms - v.last_death_ms) <= 90000);
#ifndef BRAIN_MUTANT_UNC_TILTS
            const bool suppress_tilt_hunger = living_on && v.prof.never_tilts;
#else
            const bool suppress_tilt_hunger = false;
#endif
            if (!suppress_tilt_hunger) {
                const float h_add = (repeat_killer ? 15.0f : 8.0f) * v.thin_skin;
                v.hunger = detail::clampf(v.hunger + h_add, 0.0f, 100.0f);
            }
            if (killer_ent >= 0 && killer_ent < static_cast<int>(kMaxBots) && killer_ent != victim_ent) {
                const auto& ks = bots_[static_cast<std::size_t>(killer_ent)];
#ifndef BRAIN_MUTANT_GRUDGE_LEAKS_DISCONNECT
                // Living Bots D1.1: skip friendly-fire kills in team modes!
                const bool friendly_fire = is_teambased && (v.team != kTeamNone) && (ks.team == v.team);
#else
                const bool friendly_fire = false;
#endif
                if (!friendly_fire) {
                    float g_add = (repeat_killer ? 28.0f : 18.0f) * v.grudge_rate;
                    if (humiliating_or_obj) g_add *= 1.5f;
                    g_add *= tuning_for_team(v.team).grudge_mult;
                    v.grudge[static_cast<std::size_t>(killer_ent)] =
                        detail::clampf(v.grudge[static_cast<std::size_t>(killer_ent)] + g_add, 0.0f, 100.0f);
                    v.last_killer_ent = killer_ent;
                    // Difficulty v3.2 Sec 1 #5: 1-slot 60-90 s Killer-Spot Memory (honest killcam zone/pos, scaled by Game sense).
                    if (skill_sheet_) {
                        const auto sp = effective_skill_profile(v);
                        const auto kp = botskill::killer_spot_params(sp.game_sense);
                        if (kp.ttl_s > 0 && ks.my_zone != kNoZone) {
                            const bool same_spot = (v.killer_spot.killer_ent == killer_ent &&
                                                    v.killer_spot.killer_zone == ks.my_zone &&
                                                    now_ms < v.killer_spot.expires_ms);
                            v.killer_spot.killer_ent = killer_ent;
                            v.killer_spot.killer_zone = ks.my_zone;
                            v.killer_spot.killer_pos = ks.origin;
                            v.killer_spot.recorded_ms = now_ms;
                            v.killer_spot.expires_ms = now_ms + kp.ttl_s * 1000;
                            v.killer_spot.repeat_count = same_spot
                                ? static_cast<uint8_t>((v.killer_spot.repeat_count < 250u) ? (v.killer_spot.repeat_count + 1u) : 250u)
                                : 1u;
                            v.killer_spot.active = (static_cast<int32_t>(v.killer_spot.repeat_count) >= kp.deaths_to_trigger);
                        }
                    }
                }
            }
            v.last_death_ms = now_ms;

            const int vctx = detail::team_to_ctx(v.team);
            if (vctx >= 0) team_mom_[vctx] = detail::clampf(team_mom_[vctx] - 0.14f, -1.0f, 1.0f);

            // Broadcast shock ripple to nearby living teammates (<= 700 u or same zone)
            broadcast_death_shock(victim_ent, now_ms);
            // Proposal D+ WS3.2: Clear threats owned by dead shooter; record fair admitted-intel threat on victim's team
            clear_overwatch_threats_for_shooter(victim_ent);
            record_overwatch_threat(victim_ent, killer_ent, /*is_kill=*/true, now_ms);
        }

        // Moment #2: avenger trade completion (KC tag window + human-only banter) & teammate death trade trigger!
        if (buddy_active_flag() && graph_ != nullptr) {
            sync_buddy_config();
            const uint32_t now_u = buddy_now_u(now_ms);
            if (killer_ent >= 0 && killer_ent < static_cast<int>(kMaxBots) &&
                victim_ent >= 0 && victim_ent < static_cast<int>(kMaxBots) && killer_ent != victim_ent) {
                const auto& kbot = bots_[static_cast<std::size_t>(killer_ent)];
                const auto& vbot = bots_[static_cast<std::size_t>(victim_ent)];
                const bool enemy_kill = !is_teambased || (kbot.team != kTeamNone && vbot.team != kbot.team);
                const auto& kl = buddy_.link_of(killer_ent);
                if (enemy_kill && kl.buddy_role != botbuddy::ROLE_NONE &&
                    kl.buddy_reason == botbuddy::REASON_TRADE_SWING &&
                    kl.buddy_ent >= 0 && kl.buddy_ent < static_cast<int>(kMaxBots) &&
                    (kl.buddy_trade_killer == victim_ent || kl.buddy_trade_killer < 0)) {
                    const bool saved_human = bots_[static_cast<std::size_t>(kl.buddy_ent)].buddy_meta.is_human;
                    const float roll = detail::rand01(bots_[static_cast<std::size_t>(killer_ent)].rng);
                    const auto bev = buddy_.on_trade_kill_completed(
                        killer_ent, static_cast<int32_t>(kl.buddy_ent), saved_human,
                        botbuddy::Vec3f{vbot.origin.x, vbot.origin.y, vbot.origin.z},
                        vbot.my_zone, now_u, roll);
                    if (bev.emit && bev.kind == botbuddy::BANTER_BUDDY_COVERED_HUMAN && bev.human_ent >= 0) {
                        push_chat_event(static_cast<uint8_t>(killer_ent), static_cast<int8_t>(bev.human_ent),
                                        CHAT_BUDDY_COVERED_HUMAN, 0u, now_ms);
                    }
                }
            }
            if (victim_ent >= 0 && victim_ent < static_cast<int>(kMaxBots)) {
                std::array<botbuddy::SlotSnap, botbuddy::kMaxSlots> snaps{};
                build_buddy_snaps(snaps);
                const auto gcb = build_buddy_graph();
                buddy_.on_teammate_down_or_heavy_hit(
                    victim_ent, killer_ent, 100, true, now_u,
                    snaps.data(), botbuddy::kMaxSlots, gcb);
            }
        }
    }

    // Objective completion / clutch round event (moderate/heavy Surprise-scaled Confidence lift)
    void on_objective_event(int bot_ent, bool success, float base_weight) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        const float grav = compute_event_gravity(base_weight);
        const float expected = compute_honest_expected(bot_ent);
        const float dc = grav * ((success ? 1.0f : 0.0f) - expected);
        b.confidence = detail::clampf(b.confidence + dc, 0.0f, 100.0f);
    }

    // ---- 4 Hz Team & Drive Decay Tick (aligned with BeliefEngine::step) ----
    void tick_team(int32_t now_ms) noexcept {
        if (last_team_tick_ms_ >= 0 && (now_ms - last_team_tick_ms_) < 200) return;
        const float dt_s = (last_team_tick_ms_ >= 0)
            ? detail::clampf(static_cast<float>(now_ms - last_team_tick_ms_) * 0.001f, 0.05f, 1.0f)
            : 0.25f;
        last_team_tick_ms_ = now_ms;
        ++stats_.team_ticks;

        // 1. Decay per-bot drives (Confidence drifts on ALIVE time only!), Pressure, Grudges, Angle Burn
        float team_c_sum[2] = {0.0f, 0.0f};
        int   team_c_cnt[2] = {0, 0};

        for (uint32_t i = 0; i < kMaxBots; ++i) {
            auto& b = bots_[i];
            if (!b.active) continue;

            // Slow grudge decay
            for (uint32_t e = 0; e < kMaxBots; ++e) {
                if (b.grudge[e] > 0.0f) {
                    b.grudge[e] = detail::clampf(b.grudge[e] - 0.12f * dt_s, 0.0f, 100.0f);
                }
            }

            if (!b.alive) continue;

            // Exponential confidence drift on ALIVE time only (~100 s half-life * recovery)
            const float c_rate = (1.0f / 150.0f) * b.recovery;
            b.confidence += (b.base_conf - b.confidence) * (c_rate * dt_s);

            // Fast pressure decay (~4 s)
            b.pressure = detail::clampf(b.pressure - 12.0f * dt_s, 0.0f, 100.0f);

            // Hunger: quiet build (gated off while holding an objective defense post)
            const bool on_defense_post = is_on_objective_post(b);
            if ((now_ms - b.last_contact_ms) >= 20000) {
#ifdef BRAIN_MUTANT_SD_DEFENDER_ABANDONS_POST
                // Negative mutant: ignores objective role gate -> bored S&D defender builds Hunger & leaves!
                b.hunger = detail::clampf(b.hunger + 3.0f * dt_s, 0.0f, 100.0f);
                (void)on_defense_post;
#else
                if (!on_defense_post) {
                    b.hunger = detail::clampf(b.hunger + 0.5f * b.restless * dt_s, 0.0f, 100.0f);
                }
#endif
            }
            if (b.pressure > 60.0f) {
                b.hunger = detail::clampf(b.hunger - 1.5f * dt_s, 0.0f, 100.0f);
            } else if (now_ms >= b.bloodlust_until_ms) {
                if (!on_defense_post || b.hunger > b.base_hunger) {
                    b.hunger += (b.base_hunger - b.hunger) * (0.04f * dt_s);
                }
            }

            // Angle burn decays cleanly over ~15 s when approaches are quiet/clear
            // (paused during 's 15 s Kill #1 opposite-corner revenge-catch window so safe_cov1 holds steady).
            if (b.angle_burn > 0.0f && (now_ms - b.last_contact_ms) >= 5000 &&
                now_ms >= b.holdout_revenge_catch_until_ms) {
                b.angle_burn = detail::clampf(b.angle_burn - 3.5f * dt_s, 0.0f, 100.0f);
            }

            // Expire stale breach staging
            if (breach_stale(b, now_ms)) clear_breach(b);

            const int ctx = detail::team_to_ctx(b.team);
            if (ctx >= 0) {
                team_c_sum[ctx] += detail::clampf((b.confidence - b.base_conf) * (1.0f / 30.0f), -1.0f, 1.0f);
                ++team_c_cnt[ctx];
            }
        }

        // 2. 2-Axis Team Mood (TeamConfidence vs TeamHunger — Anti-Snowball!)
        const float time_prog = (match_.time_limit_ms > 0)
            ? detail::clampf(1.0f - static_cast<float>(match_.time_left_ms) / static_cast<float>(match_.time_limit_ms), 0.0f, 1.0f)
            : 0.5f;
        const float slim = (match_.score_limit > 0) ? static_cast<float>(match_.score_limit) : 75.0f;

        for (int ctx = 0; ctx < 2; ++ctx) {
            team_mom_[ctx] *= (1.0f - 0.03f * dt_s);
            const float form = (team_c_cnt[ctx] > 0) ? (team_c_sum[ctx] / static_cast<float>(team_c_cnt[ctx])) : 0.0f;
            const int my_sc = (ctx == 0) ? match_.score_axis : match_.score_allies;
            const int opp_sc = (ctx == 0) ? match_.score_allies : match_.score_axis;
            const float deficit = detail::clampf(static_cast<float>(opp_sc - my_sc) / (slim * 0.40f), -1.0f, 1.0f);

            // Count objective deficit (e.g. Domination flags held)
            int my_objs = 0, opp_objs = 0;
            const int my_team = (ctx == 0) ? kTeamAxis : kTeamAllies;
            for (uint32_t j = 0; j < obj_count_; ++j) {
                if (objectives_[j].kind == OBJ_CAPTURE_ZONE) {
                    if (objectives_[j].owner_team == my_team) ++my_objs;
                    else if (objectives_[j].owner_team != kTeamNone) ++opp_objs;
                }
            }
            const float obj_def = (my_objs + opp_objs > 0)
                ? detail::clampf(static_cast<float>(opp_objs - my_objs) / static_cast<float>(my_objs + opp_objs), -1.0f, 1.0f)
                : 0.0f;

            const float tc = detail::clampf(0.65f * form + 0.35f * team_mom_[ctx], -1.0f, 1.0f);
#ifdef BRAIN_MUTANT_TRAILING_TEAM_TURTLES
            // Negative mutant: collapses 2-axis Team Mood into 1 signed axis (losing team turns passive!)
            const float th = tc;
            (void)time_prog;
            (void)deficit;
            (void)obj_def;
#else
            // TeamHunger rises sharply when trailing in score/flags (especially as clock advances!)
            const float th = detail::clampf(deficit * (0.55f + 0.45f * time_prog) + 0.45f * obj_def, -1.0f, 1.0f);
#endif
            team_mood_[ctx].confidence = tc;
            team_mood_[ctx].hunger = th;
        }

        // 3. Pre-scan hottest Active Killbox zone once per team (teambased only — avoids 17 x Z per-bot scans!)
        // .4: lower respawn breach trigger to 1.6 so a 2-kill streak triggers coordinated breaches/flanks!
        sync_dropped_bomb_flag(now_ms);
        top_meat_zone_[0] = kNoZone;
        top_meat_zone_[1] = kNoZone;
        top_meat_dh_[0] = 0.0f;
        top_meat_dh_[1] = 0.0f;
        if ((match_.mode_flags & kModeFlagTeambased) != 0u &&
            graph_ && graph_->loaded() && belief_ && belief_->loaded()) {
            const uint32_t Z = graph_->zone_count();
            const float meat_bar = ((match_.mode_flags & kModeFlagFiniteLives) != 0u) ? 1.2f : 1.6f;
            for (int ctx = 0; ctx < 2; ++ctx) {
                float best_sc = 0.0f;
                float best_dh = 0.0f;
                uint8_t best_z = kNoZone;
                for (uint32_t z = 0; z < Z; ++z) {
                    const uint8_t zu = static_cast<uint8_t>(z);
                    const float dh = belief_->killbox_at(ctx, zu);
                    const float ez = belief_->expected_enemies(ctx, zu);
                    const bool is_hot_corner = (dh >= meat_bar) || (ez >= 0.45f && dh >= 0.6f);
                    if (!is_hot_corner) continue;
                    const float sc = dh + 0.8f * ez;
                    if (sc > best_sc) {
                        best_sc = sc;
                        best_dh = dh;
                        best_z = zu;
                    }
                }
                top_meat_zone_[ctx] = best_z;
                top_meat_dh_[ctx] = (best_z < Z) ? best_dh : 0.0f;
            }
        }

        // 4. Living Bots (4 Hz): D1 Grudge Cap & Tiers, Hunt-the-Streaker, D2 Read-Only BotMood.
        if (living_active_flag()) {
            tick_living_bots(now_ms);
        }
        // 5.: Event-Driven Buddy Teamwork (4 Hz Objective Overwatch, Human Loud Push, TTL breakoff).
        if (buddy_active_flag() && graph_ != nullptr) {
            tick_buddy(now_ms);
        }
        // 6. Proposal D+ Battlefront (4 Hz): en-route capper counts, mid-match en_front_zone, OverwatchThreat expiry.
        if (battlefront_core_on() || battlefront_flush_on()) {
            tick_battlefront_state(now_ms);
        }
    }

    // A bot's decision for this body step. With low cover off, it is decide_normal() and nothing else.
    //
    // With low cover on, decide_normal() still picks the bot's own goal, and its random numbers, its goal commitment
    // and its action don't depend on the spot. While the bot uses a spot, it gets the spot as its goal instead, with a
    // new goal number at each switch. The mover's arrived and bad-path answers then are about the spot, so
    // decide_normal() doesn't see them.
    BrainDecisionOut decide_bot(int bot_ent, const BotBrainIn& in) noexcept;

    // ---- Main Per-Bot Tactical Decision (2 Hz steady + instant event trigger, ZERO heap allocs) ----
    // Without low cover. Call decide_bot() instead.
    BrainDecisionOut decide_normal(int bot_ent, const BotBrainIn& in) noexcept;

    // & 4.1 public helpers (used by brain & botnav_brain_glue.inl smoke gating):
    // True if any living friendly sniper/marksman overwatch teammate is covering target_zone (skip auto-smoking it!).
    bool has_friendly_overwatch_covering(int team, uint8_t target_zone, int exclude_ent) const noexcept {
        if (team == kTeamNone || !graph_ || target_zone >= graph_->zone_count()) return false;
        const uint32_t Z = graph_->zone_count();
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            const bool is_long_ov = (o.prof.archetype == ARCH_SNIPER || o.prof.archetype == ARCH_MARKSMAN);
            if (!is_long_ov) continue;
            const bool guarding_it = o.last_decision.valid &&
                (o.guarded_obj_zone == target_zone || o.last_decision.target_zone == target_zone);
            const bool sees_it = (o.my_zone < Z) &&
                (o.my_zone == target_zone || graph_->threat_vis_frac(o.my_zone, target_zone) > 0.0f);
            if (guarding_it || (sees_it && o.last_decision.valid && o.last_decision.intent == INTENT_OBJECTIVE)) {
                return true;
            }
        }
        return false;
    }

    // localized choke smoke check: requires either an Active Killbox in nz OR a narrow choke exit
    // with strong localized single-watcher overwatch (top_contrib >= 0.40) — NEVER fires on diffuse courtyard E_vis!
    bool smoke_choke_warranted(int ctx, uint8_t from_z, const botnav::btz::BtzExitDisk& ex) const noexcept {
        if (!graph_ || !belief_ || ctx < 0 || from_z >= graph_->zone_count()) return false;
        const uint8_t nz = ex.to_zone;
        if (nz >= graph_->zone_count() || nz == from_z) return false;
        if (belief_->killbox_at(ctx, nz) >= kSmokeChokeKillboxBar) return true;
#ifdef BRAIN_MUTANT_COURTYARD_SPAWN_SMOKE_SPAM
        return belief_->zone_exposure(ctx, nz, 0) >= 0.35f;
#else
        const bool is_choke = ((ex.flags & botnav::btz::kExitFlagChoke) != 0u) ||
                              (ex.width_u > 1.0f && ex.width_u <= kSmokeChokeMaxWidthU);
        if (!is_choke) return false;
        const auto wq = belief_->top_watcher_zone(ctx, nz);
        return wq.ok && (wq.top_contrib >= kSmokeChokeLocalOverwatch);
#endif
    }

    bool dropped_bomb_found(int team) const noexcept {
        const int tctx = detail::team_to_ctx(team);
        return (tctx >= 0) ? dropped_bomb_found_[static_cast<std::size_t>(tctx)] : false;
    }

    // ---- Read-only Inspection & Lobby Chemistry Sync API ----
    // Live mid-match chemistry override (0..CHEM_COUNT-1, or <0 to restore map auto-rolled chemistry).
    // Refreshes route claims cleanly when chemistry changes; no-op when unchanged.
    void set_chemistry(int chem_override) noexcept {
        const LobbyChemistry next = (chem_override >= 0 && chem_override < static_cast<int>(CHEM_COUNT))
            ? static_cast<LobbyChemistry>(chem_override)
            : auto_chemistry_;
        if (next == chemistry_) return;
        chemistry_ = next;
        drop_routes();
    }

    LobbyChemistry chemistry() const noexcept { return chemistry_; }
    int siege_blitz_team() const noexcept { return siege_blitz_team_; }
    const BrainStats& stats() const noexcept { return stats_; }

    // Guardrail-safe in-team interaction tuning for active Lobby Chemistry & team (§3.3).
    // In CHEM_SIEGE_CLASH, the Blitz side uses CHEM_TURF_WAR_BLITZ tuning and the Fortress side uses CHEM_TACTICAL_CROSSFIRE.
    ChemistryTuning tuning_for_team(int team_id = kTeamNone) const noexcept {
        static constexpr ChemistryTuning kBalanced  {  0.0f, 3500, 1.00f, 1.00f, 1.00f, 1.00f };
        static constexpr ChemistryTuning kBlitz     {  6.0f, 2400, 1.35f, 0.90f, 1.00f, 1.05f };
        static constexpr ChemistryTuning kTactical  {  5.0f, 4400, 1.00f, 0.75f, 0.80f, 0.80f };
        static constexpr ChemistryTuning kPowderKeg { -5.0f, 2200, 1.25f, 1.25f, 1.35f, 1.20f };
        switch (chemistry_) {
            case CHEM_TURF_WAR_BLITZ:     return kBlitz;
            case CHEM_TACTICAL_CROSSFIRE: return kTactical;
            case CHEM_POWDER_KEG_RIVALRY: return kPowderKeg;
            case CHEM_SIEGE_CLASH:
                if (team_id == siege_blitz_team_) return kBlitz;
                if (team_id == kTeamAxis || team_id == kTeamAllies) return kTactical;
                return kBalanced;
            default:                      return kBalanced;
        }
    }

    // Exact _bot_personality.gsc archetype id string ("rusher" .. "femboy"; #7 is "bot").
    static const char* archetype_id_str(ArchetypeId id) noexcept {
        static constexpr const char* kNames[ARCH_COUNT] = {
            "rusher", "camper", "sniper", "quickscoper", "demolitionist",
            "rambo", "sweat", "bot", "teamplayer", "coward",
            "loudmouth", "streamer", "gremlin", "rifleman", "lurker",
            "pointman", "heavy", "marksman", "rat", "femboy",
        };
        const uint8_t idx = (static_cast<uint8_t>(id) < ARCH_COUNT) ? static_cast<uint8_t>(id) : 0u;
        return kNames[idx];
    }

    // Single source of truth for Lobby Chemistry archetype weight multipliers (§3.2).
    // Exposed so _bot_personality.gsc can apply the same skew BEFORE weapon/equipment selection!
    // Keeps default team_id = kTeamNone for backward compatibility; in CHEM_SIEGE_CLASH returns
    // team-specific Blitz vs Fortress multiplier (or midpoint when team_id == kTeamNone).
    float chemistry_weight_mult(ArchetypeId id, int team_id = kTeamNone) const noexcept {
        // Columns: { BALANCED, BLITZ, TACTICAL, POWDER_KEG, SIEGE_BLITZ, SIEGE_FORTRESS }
        static constexpr float kMults[ARCH_COUNT][6] = {
            { 1.0f, 2.0f, 0.80f, 2.00f, 2.20f, 0.40f }, //  0 RUSHER
            { 1.0f, 0.5f, 1.80f, 0.55f, 0.35f, 2.20f }, //  1 CAMPER
            { 1.0f, 0.5f, 1.80f, 0.55f, 0.35f, 2.20f }, //  2 SNIPER
            { 1.0f, 1.0f, 0.30f, 2.50f, 0.60f, 0.60f }, //  3 QUICKSCOPER
            { 1.0f, 2.0f, 1.00f, 1.20f, 2.00f, 0.80f }, //  4 DEMOLITIONIST
            { 1.0f, 1.8f, 0.30f, 2.50f, 1.20f, 0.30f }, //  5 RAMBO
            { 1.0f, 2.0f, 0.80f, 2.20f, 1.80f, 0.60f }, //  6 SWEAT
            { 1.0f, 0.5f, 0.30f, 2.00f, 0.40f, 0.40f }, //  7 ACTUAL_BOT ("bot")
            { 1.0f, 1.0f, 2.00f, 0.55f, 1.00f, 1.80f }, //  8 TEAMPLAYER
            { 1.0f, 0.5f, 0.30f, 2.20f, 0.30f, 0.80f }, //  9 COWARD
            { 1.0f, 1.0f, 0.30f, 2.50f, 0.60f, 0.60f }, // 10 LOUDMOUTH
            { 1.0f, 1.0f, 0.30f, 2.20f, 0.50f, 0.50f }, // 11 STREAMER
            { 1.0f, 1.0f, 0.30f, 2.50f, 0.50f, 0.50f }, // 12 GREMLIN
            { 1.0f, 1.0f, 2.00f, 0.55f, 1.20f, 1.40f }, // 13 RIFLEMAN
            { 1.0f, 1.8f, 2.00f, 0.85f, 2.00f, 0.60f }, // 14 LURKER
            { 1.0f, 2.0f, 2.00f, 0.55f, 2.20f, 0.80f }, // 15 POINTMAN
            { 1.0f, 0.8f, 2.00f, 0.55f, 0.50f, 2.40f }, // 16 HEAVY
            { 1.0f, 0.7f, 2.00f, 0.55f, 0.50f, 2.20f }, // 17 MARKSMAN
            { 1.0f, 0.7f, 0.70f, 2.00f, 0.35f, 1.80f }, // 18 RAT
            { 1.0f, 1.5f, 0.30f, 2.20f, 1.20f, 0.40f }, // 19 FEMBOY
        };
        const uint8_t idx = (static_cast<uint8_t>(id) < ARCH_COUNT) ? static_cast<uint8_t>(id) : 0u;
        if (chemistry_ == CHEM_SIEGE_CLASH) {
            if (team_id == siege_blitz_team_) return kMults[idx][4];
            if (team_id == kTeamAxis || team_id == kTeamAllies) return kMults[idx][5];
            return 0.5f * (kMults[idx][4] + kMults[idx][5]);
        }
        const uint8_t col = (static_cast<uint8_t>(chemistry_) < 4u) ? static_cast<uint8_t>(chemistry_) : 0u;
        return kMults[idx][col];
    }

    // Lobby-Chemistry-skewed archetype pre-rolled at on_map_init for slot bot_ent.
    ArchetypeId recommended_archetype(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return ARCH_RUSHER;
        return bots_[static_cast<std::size_t>(bot_ent)].prof.archetype;
    }

    const char* recommended_archetype_str(int bot_ent) const noexcept {
        return archetype_id_str(recommended_archetype(bot_ent));
    }

    TeamMoodView team_mood(int team_id) const noexcept {
        const int ctx = detail::team_to_ctx(team_id);
        return (ctx >= 0) ? team_mood_[ctx] : TeamMoodView{};
    }

    // read-only walk-graph & echelon/choke getters (strictly const; zero ABI/replay impact).
    uint8_t map_mid_zone() const noexcept { return map_mid_zone_; }
    uint16_t map_backbone_diam() const noexcept { return map_backbone_diam_; }
    bool zone_is_subterranean(uint8_t z) const noexcept {
        return (graph_ && z < graph_->zone_count()) ? (subterranean_zone_mask_[z] != 0u) : false;
    }
    uint8_t bot_opening_goal(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return kNoZone;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        return b.opening_goal_done ? kNoZone : b.opening_goal_zone;
    }
    bool bot_choke_swing_target(int bot_ent, int32_t now_ms, uint8_t* out_zone, Vec3f* out_pos) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots) || !graph_) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (b.choke_swing_zone >= graph_->zone_count() || now_ms >= b.choke_swing_until_ms) return false;
        if (out_zone) *out_zone = b.choke_swing_zone;
        if (out_pos) *out_pos = b.choke_swing_pos;
        return true;
    }
    bool bot_echelon_info(int bot_ent, int32_t now_ms, bool* out_is_wingman, float* out_cohesion_mult) const noexcept {
        if (out_is_wingman) *out_is_wingman = false;
        if (out_cohesion_mult) *out_cohesion_mult = 0.0f;
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (!b.active || !b.alive) return false;
        if (out_is_wingman) {
            const auto& link = buddy_.link_of(bot_ent);
            const uint32_t now_u = buddy_now_u(now_ms);
            *out_is_wingman = buddy_active_flag() &&
                              (link.buddy_role == botbuddy::ROLE_WINGMAN) &&
                              (link.buddy_reason == botbuddy::REASON_LANE_PAIR ||
                               link.buddy_reason == botbuddy::REASON_OBJ_COVER ||
                               link.buddy_reason == botbuddy::REASON_HUMAN_LOUD_PUSH) &&
                              (now_u < link.buddy_until_ms);
        }
        if (out_cohesion_mult) {
            *out_cohesion_mult = detail::cohesion_of(b.prof.archetype) * botroute::coord_mult(route_lobby(b.team));
        }
        return true;
    }
    bool bot_is_objective_pinned(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (!b.active || !b.alive || !b.was_arrived) return false;
        if (!b.last_decision.valid || b.last_decision.intent != INTENT_OBJECTIVE) return false;
        return b.committed_site_lock || b.committed_hold_on_arrival ||
               b.guarded_obj_zone != kNoZone || !b.last_decision.is_active_play;
    }
    // cleanup: carrier-only (2D flank transit retired; zero signature churn on cross-TU API).
    bool bot_in_flank_or_carrier(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (b.prof.is_bomb_carrier) return true;
        for (uint32_t j = 0u; j < obj_count_; ++j) {
            if (objectives_[j].kind == OBJ_ESCORT_CARRIER && objectives_[j].carrier_ent == bot_ent) {
                return true;
            }
        }
        return false;
    }
    bool bot_infected_ti_held(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots) || !graph_ || !belief_) return false;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        const uint32_t Z = graph_->zone_count();
        if (mode_id_ != botmode::MODE_INFECT || !(b.team == kTeamAxis || b.mode_ctx.is_infected) || b.my_zone >= Z) return false;
        const int ctx = belief_->context_for_ent(bot_ent);
        if (ctx < 0) return false;
        uint8_t best_hz = kNoZone;
        float best_e = 0.0f;
        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const float ez = belief_->expected_enemies(ctx, static_cast<uint8_t>(zi));
            if (ez > best_e) { best_e = ez; best_hz = static_cast<uint8_t>(zi); }
        }
        if (best_hz >= Z || best_e < 0.35f) return false;
        const uint16_t wd = graph_->walk_time_ds(b.my_zone, best_hz);
        return wd != kWalkUnreachable && wd > 45u;
    }
    friend struct BrainHostTestAccess;

    BotDrivesView bot_drives(int bot_ent, int32_t now_ms) const noexcept {
        BotDrivesView v{};
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return v;
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        v.confidence = b.confidence;
        v.hunger = b.hunger;
        v.pressure = b.pressure;
        v.base_confidence = b.base_conf;
        v.base_hunger = b.base_hunger;
        v.angle_burn = b.angle_burn;
        v.holdout_zone = b.holdout_zone;
        v.bloodlust_active = (now_ms < b.bloodlust_until_ms);
        v.breach_staging = (b.breach_target_zone != kNoZone);
        v.archetype = b.prof.archetype;
        const bool is_teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        const bool living_on = living_active_flag();
        if (living_on) {
            v.mood = b.mood;
            v.mood_target_ent = b.mood_target_ent;
            v.never_tilts = b.prof.never_tilts;
            v.streaker_ent = hunt_on_ ? b.streaker_target_ent : -1;
            if (grudge_on_ && b.grudge_hunt_allowed && b.nem_ent >= 0 && b.nem_ent < static_cast<int>(kMaxBots)) {
                const auto& ns = bots_[static_cast<std::size_t>(b.nem_ent)];
                if (ns.active && (!is_teambased || ns.team == kTeamNone || ns.team != b.team) &&
                    b.grudge[static_cast<std::size_t>(b.nem_ent)] >= 40.0f) {
                    v.nemesis_ent = b.nem_ent;
                    v.nemesis_grudge = b.grudge[static_cast<std::size_t>(b.nem_ent)];
                    v.nemesis_tier = b.nem_tier;
                }
            }
        } else {
            for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
                if (e == bot_ent) continue;
                const auto& ns = bots_[static_cast<std::size_t>(e)];
                if (is_teambased && ns.active && ns.team != kTeamNone && ns.team == b.team) continue;
                if (b.grudge[static_cast<std::size_t>(e)] >= 35.0f &&
                    b.grudge[static_cast<std::size_t>(e)] > v.nemesis_grudge) {
                    v.nemesis_grudge = b.grudge[static_cast<std::size_t>(e)];
                    v.nemesis_ent = e;
                }
            }
        }
        return v;
    }

    BrainActionOut poll_action(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return BrainActionOut{};
        return bots_[static_cast<std::size_t>(bot_ent)].pending_action;
    }

    void clear_action(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        bots_[static_cast<std::size_t>(bot_ent)].pending_action = BrainActionOut{};
    }

    // Deterministic matchmaking-weighted archetype draw under active Lobby Chemistry
    ArchetypeId roll_lobby_archetype(uint64_t& rng, int team_id = kTeamNone) const noexcept {
        float w[ARCH_COUNT]{};
        float sum = 0.0f;
        for (uint8_t i = 0; i < ARCH_COUNT; ++i) {
            const auto id = static_cast<ArchetypeId>(i);
            const float wi = detail::traits_of(id).stock_weight * chemistry_weight_mult(id, team_id);
            w[i] = wi;
            sum += wi;
        }
        float pick = detail::rand01(rng) * sum;
        for (uint8_t i = 0; i < ARCH_COUNT; ++i) {
            pick -= w[i];
            if (pick <= 0.0f) return static_cast<ArchetypeId>(i);
        }
        return ARCH_RUSHER;
    }

private:
    // Route-split anticipate: wait for an enemy at a nearby exit
    struct WaitState {
        bool    on = false;
        bool    counted = false;
        bool    from_foresight = false;  // Stage B: driven by moving-
        uint8_t zone = kNoZone;          // where the enemies are expected
        uint8_t from = kNoZone;          // where the bot waits
        float   push = 0.0f;
        int32_t until_ms = 0;
        int32_t next_ms = -100000;       // no new wait before this time
        Vec3f   pos{};
        Vec3f   look{};
    };

    // Route-split corner pace: approach into a dangerous area where the bot slows down
    struct DoorState {
        bool  on = false;
        bool  slow = false;
        Vec3f p0{};
        Vec3f p1{};
        float at = 0.0f;
    };

    struct BotState {
        bool             active = false;
        bool             alive = false;
        bool             temperament_init = false;
        int              team = kTeamNone;
        Vec3f            origin{};
        uint8_t          my_zone = kNoZone;
        BotProfileIn     prof{};
        uint64_t         rng = 1ull;
        botfire::Use     fire{};               // active low-cover spot, if any
        botsky::Launcher sky{};                // active anti-air try at one aircraft (sky_step)
        botsky::SkyBotIn sky_bot{};            // per-bot sky facts from brain_sky_bot_v1
        botsky::LauncherOut sky_out{};         // last body-step launcher answer
        int32_t          sky_target_ent = -1;  // aircraft entity while sky.trying()
        int32_t          sky_ground_hit_ms = botsky::kNever;
        std::array<int32_t, 9> sky_air_hit_ms{botsky::kNever, botsky::kNever, botsky::kNever,
                                              botsky::kNever, botsky::kNever, botsky::kNever,
                                              botsky::kNever, botsky::kNever, botsky::kNever};
        uint32_t         fire_seq = 0u;        // the spot's goal number
        int32_t          fire_step_ms = 0;     // its last step, with the switch on

        // 3 Drives + seeded temperament + Grudge[18]
        float            confidence = 50.0f;
        float            hunger = 50.0f;
        float            pressure = 0.0f;
        float            base_conf = 50.0f;
        float            base_hunger = 50.0f;
        float            thin_skin = 0.5f;
        float            grudge_rate = 0.5f;
        float            recovery = 1.0f;
        float            restless = 1.0f;
        std::array<float, kMaxBots> grudge{};

        int32_t          killstreak = 0;
        int32_t          deathstreak = 0;
        int32_t          last_contact_ms = 0;
        int32_t          last_personal_combat_ms = -100000;  // personal sight/shots/damage ONLY (never reset by hype ripple!)
        int32_t          last_clip_ammo = -1;
        int32_t          last_killer_ent = -1;
        int32_t          last_death_ms = -100000;
        int32_t          known_local_enemies = 0;

        // Emergence state: Bloodlust, Holdout Craft, 2-Bot Breach, Contagion
        int32_t          bloodlust_until_ms = 0;
        bool             bloodlust_interrupt_armed = false;
        uint8_t          holdout_zone = kNoZone;
        uint8_t          holdout_posture = 0u;
        int32_t          holdout_dwell_since_ms = -1;
        bool             holdout_mine_planted = false;
        uint8_t          holdout_mine_zone = kNoZone;  // room where mine was planted (no cross-room patience bleed!)
        uint8_t          holdout_kills = 0u;           // Kill #1 -> safe_cov1 15 s catch, Kill #2 -> rotate out
        int32_t          holdout_revenge_catch_until_ms = 0;
        bool             camper_mode_rolled = false;   // 50/50 Window vs Fortified-Room ARCH_CAMPER
        bool             camper_room_mode = false;
        bool             roam_ambush_active = false;   // roaming Lurker / mine-carrying Demo/Gremlin 16-22 s room ambush
        int32_t          roam_ambush_dur_ms = 0;
        uint8_t          roam_ambush_checked_zone = kNoZone;
        int32_t          roam_ambush_cd_until_ms = 0;
        bool             mine_walk_active = false;     // walking to mine spot (bypass apply_tact_offangle)
        int32_t          mine_near_since_ms = -1;      // .1c: stall clock within <=96 u of mpt (>6 s -> skip mine)
        bool             holdout_ear_snap_active = false; // footstep look_pt snap active (bypass apply_tact_offangle)
        botnav::belief::MineQuery mine_spot{};         // kept with bots_keep_mine_spot; not ok: none
        uint8_t          mine_spot_holdout = kNoZone;  // the holdout area it's for
        bool             mine_spot_rotate = false;     // and the kind of holdout
        uint8_t          spawn_zone = kNoZone;
        int32_t          spawn_ms = 0;
        float            angle_burn = 0.0f;
        int32_t          last_holdout_victim = -1;

        uint8_t          breach_target_zone = kNoZone;
        uint8_t          breach_stage_zone = kNoZone;
        int32_t          breach_until_ms = 0;
        bool             breach_committed = false;
        uint8_t          breach_role = 0u;  // 0=entry_stand, 1=entry_crouch_or_cover, 2=sniper_overwatch
        bool             breach_arrived = false;  // [2.4] in its waiting area: its clock runs
        int32_t          breach_walk_by_ms = 0;   // [2.4] its walk there has to end by then

        // Goal commitment hysteresis, S&D site lock & arrival edge-trigger
        int32_t          commit_until_ms = 0;
        int16_t          committed_obj_slot = -1;
        int32_t          committed_hunt_ent = -1;
        bool             committed_site_lock = false;
        bool             committed_hold_on_arrival = false;
        bool             was_arrived = false;

        int32_t          recent_kill_ms = -100000;
        int32_t          recent_kills_n = 0;
        int32_t          recent_ally_death_ms = -100000;
        int32_t          recent_ally_deaths_n = 0;

        static constexpr uint32_t kBadZoneSlots = 4u;
        std::array<uint8_t, kBadZoneSlots> bad_zones{kNoZone, kNoZone, kNoZone, kNoZone};
        std::array<int32_t, kBadZoneSlots> bad_zone_until_ms{};
        uint32_t         bad_zone_head = 0u;
        static constexpr uint32_t kBoredHoldoutSlots = 4u;
        std::array<uint8_t, kBoredHoldoutSlots> bored_holdout_zones{kNoZone, kNoZone, kNoZone, kNoZone};
        std::array<int32_t, kBoredHoldoutSlots> bored_holdout_until_ms{};
        uint32_t         bored_holdout_head = 0u;
        bool             was_bad_path = false;
        bool             no_place = false;  // nowhere to go at the last try, with no_empty_goal_ on
        int32_t          bad_path_backoff_until_ms = 0;
        uint8_t          cached_hg_zone = kNoZone;
        uint8_t          cached_hg_from_z = kNoZone;
        Vec3f            cached_hg_pt{};
        int32_t          cached_hg_ms = -10000;

        botroute::Plan   route{};                  // claimed route-split path
        bool             route_avoided_fall_dmg = false;
        bool             route_spread_dirty = false;
        botroute::Role   role = botroute::Role::kNone;  // attack roles: for this way
        uint8_t          via_zone = kNoZone;           // Proposal D+: Leg-1 Via-Gate target zone
        uint16_t         via_exit = botroute::kNoExit; // Proposal D+: Leg-1 outgoing portal exit ID
        Vec3f            via_pos{};                    // Proposal D+: Leg-1 projected standable waypoint
        bool             via_passed = true;            // Proposal D+: true when Leg 1 finished or inactive
        bool             via_owned_last_tick = false;  // Proposal D+: true if Leg 1 owned mover goal last tick
        uint8_t          via_final_zone = kNoZone;     // Proposal D+: final target_zone this Via-Gate serves
        int32_t          last_damage_ms = -100000;     // last on_damage_taken timestamp (close-combat Leg-1 wakeup)
        int32_t          wave_stage_until_ms = 0;      // Proposal D+ WS2.2: 2.5 s contested wave-sync cover hold end
        int32_t          wave_stage_done_until_ms = 0; // Proposal D+ WS2.2: cooldown after wave-sync push
        int16_t          wave_stage_obj_slot = -1;
        uint8_t          perch_zone = kNoZone;         // Proposal D+ WS3.1: active Green->Red approach-denial perch
        int32_t          perch_dwell_since_ms = -1;    // Proposal D+ WS3.1: quiet dwell clock on Green perch
        int8_t           counter_flush_slot = -1;      // Proposal D+ WS3.2: active OverwatchThreat slot being flushed
        int8_t           counter_flush_seen_slot = -1; // WS5.3 Bug 2A: one-shot urgent_interrupt latch per threat slot
        int32_t          counter_flush_seen_expire_ms = 0;
        bool             personal_space_yielded = false; // WS5.3 Bug 2C: true when ps.must_yield owns out.goal_pos this tick
        int32_t          press_throw_ms = -100000;
        WaitState        wait{};
        DoorState        door{};
        bool             goal_urgent = false;        // of the last decision (commit-break / sky_at_post)
        bool             route_clock_urgent = false; // true hard-clock urgency ONLY (bomb <20s, carrier, hard survival)
        int32_t          choke_react_cd_until_ms = 0;
        int32_t          choke_wrap_until_ms = 0;
        int32_t          choke_hold_until_ms = 0;
        ChokeReactKind   choke_hold_kind = CHOKE_REACT_NONE;
        Vec3f            choke_hold_pos{};
        Vec3f            choke_hold_look{};
        uint8_t          choke_hold_zone = kNoZone;
        int32_t          choke_partner_ent = -1;
        uint8_t          choke_swing_zone = kNoZone;   // navmesh-safe Wide/Tight room swing target
        int32_t          choke_swing_until_ms = 0;
        Vec3f            choke_swing_pos{};
        uint32_t         spawn_count = 0u;             // deterministic per-life rotation hash
        uint8_t          opening_goal_zone = kNoZone;  // Rule 1: pure 3D walk-graph opening spread (zero blinders)
        int32_t          opening_goal_until_ms = 0;
        Vec3f            opening_spawn_origin{};       // prematch freeze guard (start 14 s clock after >32 u move)
        bool             opening_clock_started = false;
        int32_t          opening_move_start_ms = 0;
        bool             opening_goal_done = false;
        uint32_t         hunt_roll_epoch = 0u;         // epoch-stable seed preventing 500 ms query_hunt flicker
        int32_t          revenge_cooldown_until_ms = 0;// shared 60 s per-bot active revenge cooldown
        int32_t          defuse_cover_wait_until_ms = 0; // up to 3 s 2v1 open-bomb defuse cover wait
        bool             opp_window_active = false;    // brief 4.5 s opportunistic window peek (team cap <= 2)
        bool             last_hq_unlocked = false;   // detects HQ pre-unlock -> live unlock flip

        // Live/hold cover: what the last search found, for a retreat and for a hold
        struct CoverMemo {
            bool    valid = false;
            uint8_t zone = kNoZone;   // kNoZone: no hidden spot was found
            Vec3f   pt{};
            Vec3f   threat{};         // where the enemy had been seen when it was checked
            int32_t ms = 0;           // last checked
            int32_t picked_ms = 0;    // this spot was picked
            int32_t used_ms = 0;      // last asked for
            Vec3f   base{};           // hold only: today's spot...
            Vec3f   guard{};          // ...and the point the bot guards
        };
        // Low-clip reload: pending reload request
        int32_t          last_fight_ms = -100000;  // an enemy in sight, or a hit
        int32_t          top_up_ms = -1;           // when it pressed (-1: no reload of this kind is on its way)
        int32_t          top_up_clip = 0;          // the clip then
        bool             top_up_seen = false;      // the reload was seen running
        int32_t          top_up_off_clip = -1;     // a press at this clip started nothing...
        int32_t          top_up_off_until_ms = 0;  // ...so none is repeated before this time
        int32_t          swap_back_ms = -100000;   // when it last asked to switch back to its main gun

        struct SightWait {
            int32_t since_ms = -1;    // put off since, or -1
            int32_t last_ms = -1;     // last put off
        };
        std::array<SightWait, kSightUses> sight_wait{};  // for the sight counts only
        CoverMemo        retreat_memo{};
        CoverMemo        hold_memo{};
        bool             hold_goal = false;  // the last goal was a hold spot
        int32_t          hold_off_until_ms = 0;
        uint8_t          guarded_obj_zone = kNoZone;  // S&D (bots_sd_fix): objective zone guarded from target_zone
        bool             last_hands_busy = false;     // S&D (bots_sd_fix): latest in.in_hands_busy for defuser handoff
        int32_t          bomb_peek_next_ms = 0;       // S&D (bots_sd_fix): next ~4 s planted-bomb cover peek
        int32_t          bomb_peek_until_ms = 0;      // S&D (bots_sd_fix): active planted-bomb peek window end
        uint8_t          watched_lane_zone = kNoZone; // Pillar 5b: anti-sprinkler sticky holdout watched lane
        int32_t          watched_lane_until_ms = 0;   // Pillar 5b: stickiness dwell deadline before switching
        uint8_t          fake_defuse_stage = 0u;      // .3: 0=idle, 1=approaching, 2=tapping/holding cover, 3=done this round
        int32_t          fake_defuse_tap_ms = -100000;
        int32_t          fake_defuse_hold_until_ms = 0;
        uint8_t          fake_defuse_watch_zone = kNoZone;
        Vec3f            fake_defuse_watch_pt{};
        Vec3f            fake_defuse_cover_pt{};
        // Part B: per-bot vantage angle-burn memory (mirrors TacticalPosManager AngleBurnTable)
        std::array<Vec3f, 4>   vantage_burn_pos{};
        std::array<int32_t, 4> vantage_burn_until_ms{};
        uint8_t                vantage_burn_head = 0u;
        uint32_t               last_vantage_idx = 0xFFFFFFFFu;
        Vec3f                  last_vantage_pos{};
        // Wave B: teammate-block goal-abort backoff & camper step-aside state
        int32_t                mate_abort_backoff_until_ms = 0;
        uint8_t                infect_spot_rot = 0u;
        int32_t                vacate_until_ms = 0;
        uint8_t                vacate_zone = kNoZone;
        Vec3f                  vacate_pos{};
        struct SkyViewMemo {
            bool     valid = false;
            int32_t  aircraft = 0;
            int32_t  ms = -10000;
            bool     clear_now = false;
            bool     has_spot = false;
            uint8_t  spot_zone = kNoZone;
            Vec3f    spot_pos{};
            int32_t  spot_walk_ms = botsky::kNever;
            bool     has_cover = false;
            uint8_t  cover_zone = kNoZone;
            Vec3f    cover_pos{};
            int32_t  cover_ms = botsky::kNever;
            Vec3f    checked_origin{};
        };
        SkyViewMemo      sky_view{};
        struct SkySeenSlot {
            int     aircraft = 0;
            int32_t first_seen_ms = botsky::kNever;
        };
        std::array<SkySeenSlot, botsky::SkyList::kMax> sky_seen{};
        int32_t          sky_spot_probe_ms = -10000;
        botskyshadow::RouteThreat sky_route_threat{};
        uint32_t         sky_held_hold_idx = 0xFFFFFFFFu;
        uint8_t          sky_held_hold_zone = kNoZone;
        bool             ear_inv_active = false;
        bool             ear_inv_committed = false;
        int32_t          ear_inv_committed_ms = -10000;
        int32_t          ear_inv_cue_ms = -1;
        int32_t          ear_inv_cleared_cue_ms = -1;
        Vec3f            ear_inv_pos{};
        uint8_t          ear_inv_zone = kNoZone;
        int32_t          ear_inv_until_ms = 0;
        int32_t          ear_inv_rel = 0;
        // Living Bots state (active when bots_living_rework=1)
        int32_t          nem_ent = -1;
        uint8_t          nem_tier = 0u;
        bool             grudge_hunt_allowed = false;
        bool             grudge_escalated_emitted = false;
        int32_t          grudge_escalated_target = -1;
        int32_t          streaker_target_ent = -1;
        BotMood          mood = MOOD_CALM;
        int32_t          mood_since_ms = 0;
        // Workstreams 1-3 (bots_obj_tactics=0): trigger-safe in-zone spot persistence & anti-thrash peel latch
        bool             obj_peeling = false;
        int32_t          obj_peel_until_ms = 0;
        int16_t          obj_peel_slot = -1;
        bool             obj_spot_valid = false;
        bool             obj_spot_has_cover = false;
        Vec3f            obj_spot_pos{};
        int16_t          obj_spot_slot = -1;
        uint8_t          obj_spot_zone = kNoZone;
        int32_t          obj_spot_last_shift_ms = -100000;
        int              last_obj_cap_rank = 0;
        uint32_t         spawn_seq = 0u;
        int32_t          mood_target_ent = -1;
        int32_t          mood_chat_ms = -100000;
        int32_t          hot_mood_emitted_streak = 0;
        bool             clutch_chat_emitted = false;
        int32_t          last_kill_ms = -100000;
        int32_t          last_kill_victim = -1;
        Vec3f            last_kill_victim_pos{};
        bool             last_kill_was_nem = false;
        bool             last_kill_was_streaker = false;
        bool             last_kill_was_sd_final = false;
        Vec3f            sky_target_pos{};
        int32_t          sky_stepped_ms = -10000;
        bool             sky_goal_active = false;
        uint8_t          sky_goal_zone = kNoZone;
        Vec3f            sky_goal_pos{};
        int32_t          sky_goal_stance = 0;
        uint32_t         sky_seq = 0u;
        SkyGunTarget     sky_gun{};
        int32_t          sky_gun_last_ms = -10000;
        bool             sky_gun_had_seen = false;

        BuddySlotMeta    buddy_meta{};
        // Beat 1: Difficulty v3.2 per-bot profile + 1-slot Killer-Spot Memory
        botskill::BotSkillProfile skill_prof = botskill::profile_for_preset(botskill::PresetId::kRegular);
        bool                      skill_prof_explicit = false;
        KillerSpotMemory          killer_spot{};
        // Beat 1: Mode Strategies v2 runtime context, WakeupTracker & read-only last outputs
        BotModeContext            mode_ctx{};
        botmode::WakeupTracker    mode_wakeup{};
        uint32_t                  last_wake_bits = botmode::WAKE_NONE;
        botmode::TempoOut         last_tempo{};
        botmode::DomOut           last_dom{};
        botmode::CarrierOut       last_carrier{};
        botmode::HillOut          last_hill{};
        botmode::MultiSiteOut     last_multisite{};
        botmode::GunOicOut        last_gun_oic{};
        botmode::InfectedOut      last_infected{};
        // Beat 1: Tactical Utility v2.0 Hitmarker 1-2 Punch + direct Brain helper outputs
        BotUtilContext            util_ctx{};
        bool                      util_ctx_touched = false;
        botutil::HitmarkerOut     hm_out{};
        int32_t                   hm_ms = -100000;
        bool                      util_smoke_valid = false;
        Vec3f                     util_smoke_target{};
        botutil::ObjectiveUtilOut last_obj_util{};
        botutil::HoldoutGearOut   last_holdout_util{};
        botutil::CombatUtilOut    last_combat_util{};
        uint32_t         goal_seq = 0x40000000u;
        uint32_t         action_seq = 0u;
        int32_t          last_decision_ms = -10000;
        int32_t          last_action_ms = -10000;
        BrainDecisionOut last_decision{};
        BrainActionOut   pending_action{};
    };

    bool sky_at_post(const BotState& b, const BotBrainIn& in, const BrainDecisionOut& out) const noexcept {
        if (b.prof.role_override == 1u || b.committed_site_lock || b.goal_urgent || b.hold_goal) return true;
        if (out.intent == INTENT_OBJECTIVE) {
            if (!out.is_active_play) return true;
            if (b.committed_hold_on_arrival && (in.corridor_arrived || in.my_zone == out.target_zone)) return true;
        }
        return false;
    }

    static void clear_ear_inv(BotState& b) noexcept {
        b.ear_inv_active = false;
        b.ear_inv_committed = false;
        b.ear_inv_committed_ms = -10000;
        b.ear_inv_cue_ms = -1;
        b.ear_inv_pos = Vec3f{};
        b.ear_inv_zone = kNoZone;
        b.ear_inv_until_ms = 0;
        b.ear_inv_rel = 0;
    }

    static void clear_sky(BotState& b) noexcept {
        b.sky.clear();
        b.sky_bot = botsky::SkyBotIn{};
        b.sky_out = botsky::LauncherOut{};
        b.sky_target_ent = -1;
        b.sky_target_pos = Vec3f{};
        b.sky_view = BotState::SkyViewMemo{};
        b.sky_seen = {};
        b.sky_spot_probe_ms = -10000;
        b.sky_route_threat = botskyshadow::RouteThreat{};
        b.sky_held_hold_idx = 0xFFFFFFFFu;
        b.sky_held_hold_zone = kNoZone;
        b.wave_stage_until_ms = 0;
        b.wave_stage_done_until_ms = 0;
        b.wave_stage_obj_slot = -1;
        b.perch_zone = kNoZone;
        b.perch_dwell_since_ms = -1;
        b.counter_flush_slot = -1;
        b.counter_flush_seen_slot = -1;
        b.counter_flush_seen_expire_ms = 0;
        b.personal_space_yielded = false;
        b.sky_goal_active = false;
        b.sky_goal_zone = kNoZone;
        b.sky_goal_pos = Vec3f{};
        b.sky_goal_stance = 0;
        b.sky_seq = 0u;
        b.sky_gun = SkyGunTarget{};
        b.sky_gun_last_ms = -10000;
        b.sky_gun_had_seen = false;
        b.sight_wait[kSightSky] = {};
#ifndef BRAIN_MUTANT_SKY_KEEP_STALE_HIT
        b.sky_ground_hit_ms = botsky::kNever;
        b.sky_air_hit_ms.fill(botsky::kNever);
#endif
    }

    bool sky_budget(int bot_ent, const BotState& b, int32_t now_ms, uint32_t need) noexcept {
#ifdef BRAIN_MUTANT_SKY_IGNORES_FRAME_CAP
        (void)bot_ent;
        (void)b;
        (void)need;
        cover_budget(now_ms, 0u);
        return true;
#else
        const auto& my_w = b.sight_wait[kSightSky];
        const bool i_wait = my_w.since_ms >= 0 && (now_ms - my_w.last_ms) <= kSightGoneMs;
        uint32_t ahead = 0u;
        for (int j = 0; j < static_cast<int>(kMaxBots); ++j) {
            if (j == bot_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(j)];
            if (!o.active || !o.alive || o.sky_stepped_ms == now_ms) continue;
            const auto& ow = o.sight_wait[kSightSky];
            if (ow.since_ms < 0 || (now_ms - ow.last_ms) > kSightGoneMs) continue;
            if (!i_wait || ow.since_ms < my_w.since_ms || (ow.since_ms == my_w.since_ms && j < bot_ent)) {
                ++ahead;
            }
        }
        const uint32_t reserve = ahead * 3u;
        return cover_budget(now_ms, need + reserve);
#endif
    }

    ShotLineFn active_sky_line() const noexcept {
        return sky_line_ ? sky_line_ : sky_shadow_line_;
    }
    void* active_sky_user() const noexcept {
        return sky_line_ ? sky_user_ : sky_shadow_user_;
    }

    static uint8_t sky_craft_threat_level(botsky::Kind k) noexcept {
        if (k == botsky::kAc130 || k == botsky::kReaper ||
            k == botsky::kPaveLow || k == botsky::kGunnerOsprey) {
            return 2u;
        }
        return botsky::is_aircraft(k) ? 1u : 0u;
    }

    static bool attack_heli_out_of_range(const botsky::Craft& c, const Vec3f& origin) noexcept {
#ifdef BRAIN_MUTANT_SKY_SHADOW_HELI_OVER_3700
        (void)c;
        (void)origin;
        return false;
#else
        if (c.kind != botsky::kAttackHeli) return false;
        const Vec3f cpos{c.pos[0], c.pos[1], c.pos[2]};
        return detail::dist3d_sq(origin, cpos) > (kAttackHeliRangeU * kAttackHeliRangeU);
#endif
    }

    bool sky_has_public_call(botsky::Kind k) const noexcept {
        if (!sky_shadow_) return true;
#ifndef BRAIN_MUTANT_SKY_SHADOW_HARDCORE_CHEAT
        if ((match_.mode_flags & kModeFlagHardcore) != 0u) return false;
#endif
#ifndef BRAIN_MUTANT_SKY_SHADOW_AH6_CHEAT
        if (k == botsky::kAh6) return false;  // AH-6 Overwatch plays only to owner's team
#else
        (void)k;
#endif
        return true;
    }

    static int32_t sky_first_seen_ms(const BotState& b, int aircraft) noexcept {
        if (aircraft <= 0) return botsky::kNever;
        for (const auto& s : b.sky_seen) {
            if (s.aircraft == aircraft) return s.first_seen_ms;
        }
        return botsky::kNever;
    }

    static void note_sky_seen(BotState& b, int aircraft, int32_t now_ms) noexcept {
        if (aircraft <= 0) return;
        for (const auto& s : b.sky_seen) {
            if (s.aircraft == aircraft) return;  // keep earliest visual spot time
        }
        for (auto& s : b.sky_seen) {
            if (s.aircraft == 0) {
                s.aircraft = aircraft;
                s.first_seen_ms = now_ms;
                return;
            }
        }
        std::size_t oldest = 0u;
        for (std::size_t i = 1u; i < b.sky_seen.size(); ++i) {
            if (b.sky_seen[i].first_seen_ms < b.sky_seen[oldest].first_seen_ms) oldest = i;
        }
        b.sky_seen[oldest] = BotState::SkySeenSlot{aircraft, now_ms};
    }

    static bool sky_bot_hit_by(const BotState& b, const botsky::Craft& craft) noexcept {
        if (!botsky::is_aircraft(craft.kind)) return false;
        const int32_t hms = b.sky_air_hit_ms[static_cast<std::size_t>(craft.kind)];
        return hms != botsky::kNever && hms >= craft.appeared_ms;
    }

    botskill::BotSkillProfile effective_skill_profile(const BotState& b) const noexcept {
        if (b.skill_prof_explicit) return b.skill_prof;
        if (b.prof.never_tilts && b.prof.skill_band <= 4u) {
            return botskill::profile_for_preset(botskill::PresetId::kUnc);
        }
        switch (b.prof.skill_band) {
            case 0u:
            case 1u: return botskill::profile_for_preset(botskill::PresetId::kRookie);
            case 2u: return botskill::profile_for_preset(botskill::PresetId::kCasual);
            case 3u: return botskill::profile_for_preset(botskill::PresetId::kRegular);
            case 4u: return botskill::profile_for_preset(botskill::PresetId::kVeteran);
            case 5u: return botskill::profile_for_preset(botskill::PresetId::kElite);
            case 6u: return botskill::profile_for_preset(botskill::PresetId::kLegend);
            default: return botskill::profile_for_preset(botskill::PresetId::kUnfair);
        }
    }

    static botmode::SkillProfile to_mode_skill(const botskill::BotSkillProfile& p) noexcept {
        return botmode::SkillProfile{p.reflexes, p.aim, p.habits, p.game_sense, p.steadiness,
                                     p.calm_feet, p.never_tilts, p.preset == botskill::PresetId::kUnc};
    }

    static botutil::SkillProfile to_util_skill(const botskill::BotSkillProfile& p) noexcept {
        return botutil::SkillProfile{p.reflexes, p.aim, p.habits, p.game_sense, p.steadiness,
                                     p.calm_feet, p.never_tilts, p.preset == botskill::PresetId::kUnc};
    }

    float sky_notice_skill01(const BotState& b) const noexcept {
#ifndef BRAIN_MUTANT_V32_SKY_NOTICE_IGNORES_SHEET
        if (skill_sheet_) {
            const float delay_s = botskill::sky_skill_params(effective_skill_profile(b).game_sense).notice_delay_s;
            return detail::clampf((6.0f - delay_s) * 0.25f, 0.0f, 1.0f);
        }
#endif
        return detail::clampf(static_cast<float>(b.prof.skill_band) / 7.0f, 0.0f, 1.0f);
    }

    int32_t sky_craft_noticed_ms(const BotState& b, const botsky::Craft& craft) const noexcept {
        const float skill01 = sky_notice_skill01(b);
        if (!sky_shadow_) {
            return botsky::noticed_at(true, craft.appeared_ms, botsky::kNever, skill01);
        }
        const bool pub = sky_has_public_call(craft.kind);
        const int32_t seen_ms = sky_first_seen_ms(b, craft.number);
        int32_t n_ms = botsky::noticed_at(pub, craft.appeared_ms, seen_ms, skill01);
        if (sky_bot_hit_by(b, craft)) {
            const int32_t hms = b.sky_air_hit_ms[static_cast<std::size_t>(craft.kind)];
            if (n_ms == botsky::kNever || hms < n_ms) n_ms = hms;
        }
        return n_ms;
    }

    void sky_probe_silent_crafts(int bot_ent, BotState& b, const BotBrainIn& in, uint8_t mz) noexcept {
        if (!sky_shadow_ || active_sky_line() == nullptr) return;
        const int n = sky_list_.size(in.now_ms);
        if (n <= 0) return;
        if (in.now_ms - b.sky_spot_probe_ms < kSkySpotProbeMs) return;
        const auto* mzd = (graph_ && mz < graph_->zone_count()) ? graph_->zone(mz) : nullptr;
        if (!mzd) return;
        const bool has_bsk1 = (bsk1_ != nullptr && bsk1_->loaded());
        if (!has_bsk1 && mzd->sky_exposure <= 0.05f) return;
        const bool teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        for (int i = 0; i < n; ++i) {
            const botsky::Craft& c = sky_list_.at(i);
            if (!botsky::is_enemy(c, teambased, in.team, bot_ent)) continue;
            if (sky_has_public_call(c.kind)) continue;
            if (sky_first_seen_ms(b, c.number) != botsky::kNever) continue;
            if (sky_bot_hit_by(b, c)) continue;
            const Vec3f cpos{c.pos[0], c.pos[1], c.pos[2]};
            // directional.bsk1 Clear Sight check before spending a live engine trace.
#ifndef BRAIN_MUTANT_SKY_SHADOW_SILENT_IGNORES_BSK1_DIR
            if (has_bsk1) {
                const auto slice = bsk1_->zone_holds(mz);
                if (!slice.empty()) {
                    const botskyshadow::Vec3f air_pt{cpos.x, cpos.y, cpos.z};
                    bool any_near = false;
                    bool any_clear = false;
                    for (const auto& h : slice) {
                        const Vec3f hp{h.pos.x, h.pos.y, h.pos.z};
                        if (detail::dist3d_sq(in.origin, hp) <= 256.0f * 256.0f) {
                            any_near = true;
                            if (bsk1_->hold_clear_sight(h, botskyshadow::dir_from_points(h.pos, air_pt))) {
                                any_clear = true;
                                break;
                            }
                        }
                    }
                    if (any_near && !any_clear) continue;
                } else if (mzd->sky_exposure <= 0.05f) {
                    continue;
                }
            }
#endif
            if (!sky_budget(bot_ent, b, in.now_ms, 1u)) return;
            b.sky_spot_probe_ms = in.now_ms;
            if (ask_sky_line(in.origin, cpos, c.ent)) {
                note_sky_seen(b, c.number, in.now_ms);
            }
            return;
        }
    }

    // .2: pick from top 3-5 good.bsk1 solid-shaded holds with Hard 3s look-ahead,
    // AC-130/Reaper roof preference, and soft ~200 u teammate anti-clump spread.
    bool sky_pick_shaded_hold(int bot_ent, const BotState& b, const BotBrainIn& in, uint8_t mz,
                              const botsky::Craft& craft, bool heavy_explosive,
                              uint8_t& out_zone, Vec3f& out_pos, uint32_t& out_idx, float& out_rad) const noexcept {
        if (!bsk1_ || !bsk1_->loaded() || !graph_ || !graph_->loaded()) return false;
        const uint32_t Z = graph_->zone_count();
        const botskyshadow::Vec3f air_now{craft.pos[0], craft.pos[1], craft.pos[2]};
        const auto p3 = botsky::predict_craft_pos(craft, 3.0f);
        const botskyshadow::Vec3f air_3s{p3[0], p3[1], p3[2]};
        const bool is_hard = (b.prof.skill_band >= 5u);
        const float lookahead_w = skill_sheet_
            ? botskill::sky_skill_params(effective_skill_profile(b).game_sense).lookahead_3s_weight_01
            : (is_hard ? 1.0f : 0.0f);
        const float roof_w = skill_sheet_
            ? botskill::sky_skill_params(effective_skill_profile(b).game_sense).roof_pref_weight_01
            : 1.0f;
        const auto* base_ptr = bsk1_->holds().data();

        struct HoldCand {
            float    score = -1e30f;
            uint8_t  zone = kNoZone;
            Vec3f    pos{};
            uint32_t idx = 0xFFFFFFFFu;
            float    rad = 32.0f;
        };
        constexpr uint32_t kMaxTop = 4u;
        std::array<HoldCand, kMaxTop> top{};
        uint32_t n_top = 0u;
        auto push_hold = [&](const HoldCand& hc) noexcept {
            for (uint32_t i = 0u; i < n_top; ++i) {
                if (detail::dist2d_sq(top[i].pos, hc.pos) < 48.0f * 48.0f) {
                    if (hc.score > top[i].score) top[i] = hc;
                    return;
                }
            }
            if (n_top < kMaxTop) {
                top[n_top++] = hc;
            } else {
                uint32_t worst = 0u;
                for (uint32_t i = 1u; i < kMaxTop; ++i) {
                    if (top[i].score < top[worst].score) worst = i;
                }
                if (hc.score > top[worst].score) top[worst] = hc;
            }
        };

        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (is_bad_zone(b, z, in.now_ms)) continue;
            const uint16_t wds = graph_->walk_time_ds(mz, z);
            if (wds == kWalkUnreachable || wds > 60u) continue;
            const auto slice = bsk1_->zone_holds(z);
            if (slice.empty()) continue;
            for (const auto& h : slice) {
                if (!bsk1_->hold_solid_shaded(h, botskyshadow::dir_from_points(h.pos, air_now))) continue;
                float sc = 100.0f - 0.45f * static_cast<float>(wds);
#ifndef BRAIN_MUTANT_SKY_SHADOW_HARD_NO_3S_LOOKAHEAD
                if (lookahead_w > 0.0f) {
                    if (bsk1_->hold_solid_shaded(h, botskyshadow::dir_from_points(h.pos, air_3s))) {
                        sc += 40.0f * lookahead_w;
                    } else {
                        sc -= 35.0f * lookahead_w;
                    }
                }
#else
                (void)lookahead_w;
                (void)is_hard;
                (void)air_3s;
#endif
#ifndef BRAIN_MUTANT_SKY_SHADOW_AC130_NO_ROOF_PREF
                if (heavy_explosive) {
                    sc += (bsk1_->hold_has_roof(h) ? 35.0f : -20.0f) * roof_w;
                }
#else
                (void)roof_w;
#endif
                const Vec3f hp{h.pos.x, h.pos.y, h.pos.z};
#ifndef BRAIN_MUTANT_SKY_SHADOW_CLUMPS_DOORWAY
                for (int ti = 0; ti < static_cast<int>(kMaxBots); ++ti) {
                    if (ti == bot_ent) continue;
                    const auto& o = bots_[static_cast<std::size_t>(ti)];
                    if (!o.active || !o.alive || o.team != in.team) continue;
                    float d2 = detail::dist2d_sq(hp, o.origin);
                    if (o.last_decision.valid && o.last_decision.intent == INTENT_STREAK_SHELTER) {
                        const float gd2 = detail::dist2d_sq(hp, o.last_decision.goal_pos);
                        if (gd2 < d2) d2 = gd2;
                    }
                    if (d2 < 200.0f * 200.0f) {
                        const float frac = 1.0f - (std::sqrt(d2) / 200.0f);
                        sc -= (heavy_explosive ? 55.0f : 35.0f) * (0.4f + 0.6f * frac);
                    }
                }
#endif
                const uint32_t hi = static_cast<uint32_t>(&h - base_ptr);
                push_hold(HoldCand{sc, z, hp, hi, (h.inset_dist_u > 0.0f) ? 24.0f : 32.0f});
            }
        }
        if (n_top == 0u) return false;
        // Sort descending by score, then pick deterministically among good holds within 12 pts of top[0].
        for (uint32_t i = 0u; i < n_top; ++i) {
            for (uint32_t j = i + 1u; j < n_top; ++j) {
                if (top[j].score > top[i].score) std::swap(top[i], top[j]);
            }
        }
        uint32_t n_good = 1u;
        while (n_good < n_top && top[n_good].score >= top[0].score - 12.0f) ++n_good;
        const uint64_t hkey = botsky::mix(match_seed_ ^ (static_cast<uint64_t>(bot_ent + 1) * 0x9E3779B97F4A7C15ull) ^
                                          static_cast<uint64_t>(craft.number));
        const auto& pick = top[static_cast<std::size_t>(hkey % n_good)];
        out_zone = pick.zone;
        out_pos = pick.pos;
        out_idx = pick.idx;
        out_rad = pick.rad;
        return true;
    }

    bool ask_sky_line(const Vec3f& feet, const Vec3f& craft_pos, int craft_ent) noexcept {
#ifdef BRAIN_MUTANT_SKY_LINE_NO_IGNORE
        (void)craft_ent;
        line_ignore_ent_ = -1;
#else
        line_ignore_ent_ = craft_ent;
#endif
        const bool ok = ask_line(kSightSky, LineKind::kLook, active_sky_line(), active_sky_user(),
                                 Vec3f{feet.x, feet.y, feet.z + kSkyEyeZ}, craft_pos) == ShotLine::Open;
        line_ignore_ent_ = -1;
        return ok;
    }

    // Nearest zone/hold hidden from the sky, reachable from from_z.
    // Under bots_sky_shadow + .bsk1 + air_pos: picks nearest Solid Sky Mask shaded hold (never leaves!).
    // Otherwise falls back to pure BTZ scan (sky_exposure < 0.35, 0 traces).
    bool sky_nearest_cover(const BotState& b, uint8_t from_z, int32_t now_ms, uint8_t& out_z, Vec3f& out_pos,
                           int32_t& out_ms, const botskyshadow::Vec3f* air_pos = nullptr) const noexcept {
        const uint32_t Z = graph_->zone_count();
        if (from_z >= Z) return false;
        if (sky_shadow_ && bsk1_ != nullptr && bsk1_->loaded() && air_pos != nullptr) {
            uint16_t best_ds = kWalkUnreachable;
            uint8_t best_z = kNoZone;
            Vec3f best_pos{};
            for (uint32_t zi = 0; zi < Z; ++zi) {
                const uint8_t z = static_cast<uint8_t>(zi);
                if (is_bad_zone(b, z, now_ms)) continue;
                const uint16_t ds = graph_->walk_time_ds(from_z, z);
                if (ds == kWalkUnreachable || ds >= best_ds) continue;
                const auto slice = bsk1_->zone_holds(z);
                for (const auto& h : slice) {
                    const auto bin = botskyshadow::dir_from_points(h.pos, *air_pos);
#ifdef BRAIN_MUTANT_SKY_SHADOW_RELOAD_USES_LEAF
                    const bool ok = !bsk1_->hold_clear_sight(h, bin);
#else
                    const bool ok = bsk1_->hold_solid_shaded(h, bin);
#endif
                    if (ok) {
                        best_ds = ds;
                        best_z = z;
                        best_pos = Vec3f{h.pos.x, h.pos.y, h.pos.z};
                        break;
                    }
                }
            }
            if (best_z < Z) {
                out_z = best_z;
                out_pos = best_pos;
                out_ms = static_cast<int32_t>(best_ds) * 100;
                return true;
            }
        }
        uint16_t best_ds = kWalkUnreachable;
        uint8_t best_z = kNoZone;
        for (uint32_t zi = 0; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (is_bad_zone(b, z, now_ms)) continue;
            const auto* zd = graph_->zone(z);
            if (zd->sky_exposure >= kSkyCoverMaxExposure) continue;
            const uint16_t ds = graph_->walk_time_ds(from_z, z);
            if (ds == kWalkUnreachable) continue;
            if (ds < best_ds) {
                best_ds = ds;
                best_z = z;
            }
        }
        if (best_z >= Z) return false;
        const auto* zd = graph_->zone(best_z);
        out_z = best_z;
        if (zd->cover_count > 0u) {
            out_pos = Vec3f{zd->cover_pos[0][0], zd->cover_pos[0][1], zd->cover_pos[0][2]};
        } else {
            out_pos = Vec3f{zd->center[0], zd->center[1], zd->center[2]};
        }
        out_ms = static_cast<int32_t>(best_ds) * 100;
        return true;
    }

    void sky_eval_view(int bot_ent, BotState& b, const BotBrainIn& in, const botsky::Craft& craft, bool at_post,
                       bool& out_clear_now, int32_t& out_view_ms) noexcept {
        out_clear_now = false;
        out_view_ms = botsky::kNever;
        if (sky_line_ == nullptr) return;

        const uint32_t Z = graph_->zone_count();
        const uint8_t mz = (in.my_zone < Z) ? in.my_zone : 0u;
        const Vec3f craft_pos{craft.pos[0], craft.pos[1], craft.pos[2]};
        const bool same_craft = b.sky_view.valid && b.sky_view.aircraft == craft.number;
        const bool memo_fresh = same_craft && (in.now_ms - b.sky_view.ms) < kSkyReuseMs;
        const bool moved_far = !same_craft || detail::dist3d_sq(in.origin, b.sky_view.checked_origin) > 48.0f * 48.0f;
        const bool ready_to_fire = b.sky_bot.loaded && !in.in_hands_busy && (in.now_ms - b.last_action_ms) >= 1500;

        auto ensure_cover = [&](uint8_t ref_z) noexcept {
            uint8_t cz = kNoZone;
            Vec3f cpos{};
            int32_t cms = botsky::kNever;
            const botskyshadow::Vec3f air_ref{craft.pos[0], craft.pos[1], craft.pos[2]};
            if (sky_nearest_cover(b, ref_z, in.now_ms, cz, cpos, cms, &air_ref)) {
                b.sky_view.has_cover = true;
                b.sky_view.cover_zone = cz;
                b.sky_view.cover_pos = cpos;
                b.sky_view.cover_ms = cms;
            } else {
                b.sky_view.has_cover = false;
                b.sky_view.cover_zone = kNoZone;
                b.sky_view.cover_ms = botsky::kNever;
            }
        };

        SightAsk ask{*this, b, kSightSky, in.now_ms};

        if (at_post) {
            const bool need_check = !memo_fresh || moved_far || (ready_to_fire && b.sky_view.ms != in.now_ms);
            if (!need_check) {
                out_clear_now = b.sky_view.clear_now;
                return;
            }
            if (!sky_budget(bot_ent, b, in.now_ms, 1u)) {
                ask.put_off = true;
                return;
            }
            ask.ran = true;
            const bool cl = ask_sky_line(in.origin, craft_pos, craft.ent);
            if (cl) note_sky_seen(b, craft.number, in.now_ms);
            b.sky_view.valid = true;
            b.sky_view.aircraft = craft.number;
            b.sky_view.ms = in.now_ms;
            b.sky_view.clear_now = cl;
            b.sky_view.checked_origin = in.origin;
            out_clear_now = cl;
            return;
        }

        const bool at_picked_spot =
            same_craft &&
            (b.sky_view.clear_now ||
             (b.sky_view.has_spot &&
              detail::dist2d_sq(in.origin, b.sky_view.spot_pos) <= kSkyAtSpotDist * kSkyAtSpotDist));
        bool already_checked_here = false;
        if (at_picked_spot) {
            const bool need_recheck = !memo_fresh || moved_far || (ready_to_fire && b.sky_view.ms != in.now_ms);
            if (!need_recheck) {
                out_clear_now = b.sky_view.clear_now;
                out_view_ms = b.sky_view.has_spot ? b.sky_view.spot_walk_ms : botsky::kNever;
                return;
            }
            if (!sky_budget(bot_ent, b, in.now_ms, 1u)) {
                ask.put_off = true;
                return;
            }
            ask.ran = true;
            already_checked_here = true;
            const bool cl = ask_sky_line(in.origin, craft_pos, craft.ent);
            b.sky_view.valid = true;
            b.sky_view.aircraft = craft.number;
            b.sky_view.ms = in.now_ms;
            b.sky_view.clear_now = cl;
            b.sky_view.checked_origin = in.origin;
            if (cl) {
                note_sky_seen(b, craft.number, in.now_ms);
                b.sky_view.has_spot = true;
                b.sky_view.spot_zone = mz;
                b.sky_view.spot_pos = in.origin;
                b.sky_view.spot_walk_ms = 0;
                if (!b.sky_view.has_cover) ensure_cover(mz);
                out_clear_now = true;
                out_view_ms = 0;
                return;
            }
        } else if (memo_fresh && (b.sky_view.has_spot || !moved_far)) {
            out_clear_now = false;
            if (b.sky_view.has_spot && b.sky_view.spot_zone < Z) {
                const uint16_t ds = graph_->walk_time_ds(mz, b.sky_view.spot_zone);
                out_view_ms = (ds != kWalkUnreachable) ? static_cast<int32_t>(ds) * 100 : botsky::kNever;
            }
            return;
        }

        // Full spot search: check current spot (if not just checked) + try at most kSkyMaxTrySpots (2) spots.
        const uint32_t need = already_checked_here ? kSkyMaxTrySpots : (1u + kSkyMaxTrySpots);
        if (!sky_budget(bot_ent, b, in.now_ms, need)) {
            ask.put_off = true;
            return;
        }
        ask.ran = true;
        if (!already_checked_here) {
            const bool cl = ask_sky_line(in.origin, craft_pos, craft.ent);
            b.sky_view.valid = true;
            b.sky_view.aircraft = craft.number;
            b.sky_view.ms = in.now_ms;
            b.sky_view.clear_now = cl;
            b.sky_view.checked_origin = in.origin;
            if (cl) {
                note_sky_seen(b, craft.number, in.now_ms);
                b.sky_view.has_spot = true;
                b.sky_view.spot_zone = mz;
                b.sky_view.spot_pos = in.origin;
                b.sky_view.spot_walk_ms = 0;
                ensure_cover(mz);
                out_clear_now = true;
                out_view_ms = 0;
                return;
            }
        }

        const int ctx = belief_->context_for_ent(bot_ent);
        const botsky::Group grp = b.sky.trying() ? b.sky.group() : sky_group(bot_ent);
        const bool prot = botsky::protects(botsky::BlindEye{in.has_blindeye, b.sky_bot.spawn_perk}, craft.kind);
        const bool open = prot || grp == botsky::Group::Bold;
        const int32_t cover_limit = (grp == botsky::Group::Careful) ? botsky::kCarefulCoverMs : botsky::kMiddleCoverMs;
#ifdef BRAIN_MUTANT_SKY_WALKS_OVER_4S
        const uint16_t max_walk_ds = 80u;
#else
        const uint16_t max_walk_ds = kSkyMaxWalkDs;
#endif

        struct SkyCand {
            float   rank = 1e30f;
            uint8_t zone = kNoZone;
            Vec3f   pos{};
            int32_t walk_ms = botsky::kNever;
            uint8_t cov_zone = kNoZone;
            Vec3f   cov_pos{};
            int32_t cov_ms = botsky::kNever;
            float   exposure = 1.0f;
        };
        std::array<SkyCand, kSkyMaxTrySpots> top{};
        uint32_t n_top = 0u;
        auto push_top = [&](const SkyCand& sc) noexcept {
            for (uint32_t i = 0; i < n_top; ++i) {
                if (detail::dist3d_sq(top[i].pos, sc.pos) < 32.0f * 32.0f) {
                    if (sc.rank < top[i].rank) top[i] = sc;
                    return;
                }
            }
            if (n_top < kSkyMaxTrySpots) {
                top[n_top++] = sc;
            } else {
                uint32_t worst = 0u;
                for (uint32_t i = 1u; i < kSkyMaxTrySpots; ++i) {
                    if (top[i].rank > top[worst].rank) worst = i;
                }
                if (sc.rank < top[worst].rank) top[worst] = sc;
            }
        };

        // .4: when bots_sky_shadow &&.bsk1 loaded, prefer curated holds whose
        // Clear Sight Mask (foliage included!) stays clear across [arrival_time, arrival_time + actual_lock_time].
        if (sky_shadow_ && bsk1_ != nullptr && bsk1_->loaded()) {
            const float lock_s = static_cast<float>(
                in.sky_lock_ms > 0 ? in.sky_lock_ms : botsky::kDefaultLockWindowMs) * 0.001f;
            for (uint32_t zi = 0; zi < Z; ++zi) {
                const uint8_t z = static_cast<uint8_t>(zi);
                if (is_bad_zone(b, z, in.now_ms)) continue;
                const uint16_t wds = graph_->walk_time_ds(mz, z);
                if (wds == kWalkUnreachable || wds > max_walk_ds) continue;
                const auto slice = bsk1_->zone_holds(z);
                if (slice.empty()) continue;
                const int32_t walk_ms = static_cast<int32_t>(wds) * 100;
                const float walk_s = static_cast<float>(wds) * 0.1f;
                const auto p_arr = botsky::predict_craft_pos(craft, walk_s);
                const auto p_lock = botsky::predict_craft_pos(craft, walk_s + lock_s);
                const botskyshadow::Vec3f air_arr{p_arr[0], p_arr[1], p_arr[2]};
                const botskyshadow::Vec3f air_lock{p_lock[0], p_lock[1], p_lock[2]};
                const float enemy_exp = (ctx >= 0) ? belief_->expected_enemies(ctx, z) : 0.0f;
                uint8_t cz = kNoZone;
                Vec3f cpos{};
                int32_t cms = botsky::kNever;
                sky_nearest_cover(b, z, in.now_ms, cz, cpos, cms, &air_lock);
                const bool cov_ok = open || (cms != botsky::kNever && cms <= cover_limit);
                const float rank = static_cast<float>(walk_ms) + 2500.0f * enemy_exp + (cov_ok ? 0.0f : 6000.0f);
                const auto* zd = graph_->zone(z);
                const float expo = zd->sky_exposure + enemy_exp;
                for (const auto& h : slice) {
                    const Vec3f pt{h.pos.x, h.pos.y, h.pos.z};
                    if (detail::dist3d_sq(pt, in.origin) < 32.0f * 32.0f) continue;
#ifdef BRAIN_MUTANT_SKY_SHADOW_AA_IGNORES_LOCK_WINDOW
                    const botskyshadow::Vec3f air_now{craft.pos[0], craft.pos[1], craft.pos[2]};
                    const bool clear_win = bsk1_->hold_clear_sight(h, botskyshadow::dir_from_points(h.pos, air_now));
#else
                    const bool clear_win = bsk1_->hold_clear_sight_window(h, air_arr, air_lock);
#endif
                    if (!clear_win) continue;
                    push_top(SkyCand{rank, z, pt, walk_ms, cz, cpos, cms, expo});
                }
            }
        }
        if (n_top == 0u) {
            for (uint32_t zi = 0; zi < Z; ++zi) {
                const uint8_t z = static_cast<uint8_t>(zi);
                if (is_bad_zone(b, z, in.now_ms)) continue;
                const auto* zd = graph_->zone(z);
                if (zd->sky_exposure < kSkyMinExposure) continue;
                const uint16_t wds = graph_->walk_time_ds(mz, z);
                if (wds == kWalkUnreachable || wds > max_walk_ds) continue;
                const int32_t walk_ms = static_cast<int32_t>(wds) * 100;
                const float enemy_exp = (ctx >= 0) ? belief_->expected_enemies(ctx, z) : 0.0f;
                uint8_t cz = kNoZone;
                Vec3f cpos{};
                int32_t cms = botsky::kNever;
                const botskyshadow::Vec3f air_ref{craft.pos[0], craft.pos[1], craft.pos[2]};
                sky_nearest_cover(b, z, in.now_ms, cz, cpos, cms, sky_shadow_ ? &air_ref : nullptr);
                const bool cov_ok = open || (cms != botsky::kNever && cms <= cover_limit);
                const float rank = static_cast<float>(walk_ms) + 2500.0f * enemy_exp + (cov_ok ? 0.0f : 6000.0f);
                const float expo = zd->sky_exposure + enemy_exp;

                auto consider = [&](const float* p) noexcept {
                    const Vec3f pt{p[0], p[1], p[2]};
                    if (detail::dist3d_sq(pt, in.origin) < 32.0f * 32.0f) return;
                    push_top(SkyCand{rank, z, pt, walk_ms, cz, cpos, cms, expo});
                };
                consider(zd->center);
                if ((zd->flags & botnav::btz::kZoneFlagHasOverlook) != 0u) consider(zd->overlook);
                for (uint32_t k = 0; k < zd->cover_count && k < 2u; ++k) consider(zd->cover_pos[k]);
            }
        }

        std::array<botsky::Spot, kSkyMaxTrySpots> spots{};
        int tried = 0;
        for (uint32_t i = 0; i < n_top; ++i) {
            const bool cl = ask_sky_line(top[i].pos, craft_pos, craft.ent);
            spots[static_cast<std::size_t>(tried)] = botsky::Spot{
#ifdef BRAIN_MUTANT_SKY_WALKS_OVER_4S
                top[i].walk_ms > botsky::kMaxWalkMs ? botsky::kMaxWalkMs : top[i].walk_ms,
#else
                top[i].walk_ms,
#endif
                top[i].cov_ms, top[i].exposure, cl};
            ++tried;
        }
        const int pick = botsky::pick_spot(spots, tried, grp, prot);
        b.sky_view.valid = true;
        b.sky_view.aircraft = craft.number;
        b.sky_view.ms = in.now_ms;
        b.sky_view.clear_now = false;
        b.sky_view.checked_origin = in.origin;
        if (pick >= 0) {
            const auto& chosen = top[static_cast<std::size_t>(pick)];
            b.sky_view.has_spot = true;
            b.sky_view.spot_zone = chosen.zone;
            b.sky_view.spot_pos = chosen.pos;
            b.sky_view.spot_walk_ms =
#ifdef BRAIN_MUTANT_SKY_WALKS_OVER_4S
                chosen.walk_ms > botsky::kMaxWalkMs ? botsky::kMaxWalkMs : chosen.walk_ms;
#else
                chosen.walk_ms;
#endif
            b.sky_view.has_cover = (chosen.cov_zone != kNoZone);
            b.sky_view.cover_zone = chosen.cov_zone;
            b.sky_view.cover_pos = chosen.cov_pos;
            b.sky_view.cover_ms = chosen.cov_ms;
            out_view_ms = b.sky_view.spot_walk_ms;
        } else {
            b.sky_view.has_spot = false;
            b.sky_view.spot_zone = kNoZone;
            b.sky_view.spot_walk_ms = botsky::kNever;
            ensure_cover(mz);
        }
    }

    void note_sky_kill(int side, int aircraft) noexcept {
        if (aircraft <= 0 || side < 0 || side >= 3) return;
        for (auto& s : sky_kills_) {
            if (s.aircraft == aircraft) { ++s.kills[static_cast<std::size_t>(side)]; return; }
        }
        for (auto& s : sky_kills_) {
            if (s.aircraft == 0) {
                s.aircraft = aircraft;
                s.kills.fill(0);
                s.kills[static_cast<std::size_t>(side)] = 1;
                return;
            }
        }
        sky_kills_[0].aircraft = aircraft;
        sky_kills_[0].kills.fill(0);
        sky_kills_[0].kills[static_cast<std::size_t>(side)] = 1;
    }

    botsky::BotState sky_bot_state(int bot_ent, const BotState& b, const BotBrainIn& in,
                                   const BrainDecisionOut& out) const noexcept {
        botsky::BotState bs{};
        bool carrying_obj = in.is_bomb_carrier || b.prof.is_bomb_carrier;
        for (uint32_t j = 0; !carrying_obj && j < obj_count_; ++j) {
            if (objectives_[j].kind != OBJ_NONE && objectives_[j].kind != OBJ_FRONTLINE_ANCHOR &&
                objectives_[j].carrier_ent == bot_ent) carrying_obj = true;
        }
        bs.carrying = carrying_obj;
        bs.planting = b.sky_bot.planting;
        bs.defusing = b.sky_bot.defusing;
        bs.last_stand = b.sky_bot.last_stand;
        bs.in_streak = b.sky_bot.in_streak;
        bs.at_post = sky_at_post(b, in, out);
        bs.sees_enemy = in.visible_enemies > 0 || in.has_target;
        bs.health = in.health;
        bs.ground_hit_ms = b.sky_ground_hit_ms;
        return bs;
    }

    botsky::GunnerIn sky_gunner_in(const BotState& b, const BotBrainIn& in, uint8_t mz,
                                   const botsky::Craft& craft) const noexcept {
        botsky::GunnerIn g{};
        const bool teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        g.kind = craft.kind;
        g.enemy = botsky::is_enemy(craft, teambased, in.team, -1);
        g.magazine = b.prof.has_sky_lmg ? botsky::kMinMagazine : 0;
        const bool lmg_loaded = b.prof.has_sky_lmg &&
            (b.prof.holding_secondary ? b.prof.main_gun_ready : (in.clip_size <= 0 || in.clip_ammo > 0));
        g.loaded = lmg_loaded;
        g.gun_ready = lmg_loaded && (!b.prof.holding_secondary || b.prof.main_gun_ready);
        const Vec3f cpos{craft.pos[0], craft.pos[1], craft.pos[2]};
        g.distance = std::sqrt(detail::dist3d_sq(in.origin, cpos));
        g.blind_eye = botsky::BlindEye{in.has_blindeye, b.sky_bot.spawn_perk};
        const auto* zd = (graph_ && mz < graph_->zone_count()) ? graph_->zone(mz) : nullptr;
        g.by_cover = zd != nullptr && (zd->cover_count > 0u || zd->sky_exposure < kSkyCoverMaxExposure);
        g.hurt_by_it = botsky::is_aircraft(craft.kind) &&
                       b.sky_air_hit_ms[static_cast<std::size_t>(craft.kind)] >= craft.appeared_ms;
        return g;
    }

    const botsky::Craft* sky_pick_gunner_craft(int bot_ent, int team, const Vec3f& origin,
                                               int32_t now_ms) const noexcept {
        const bool teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        const int n = sky_list_.size(now_ms);
        const float max_d2 = botsky::kGunnerRange * botsky::kGunnerRange;
        const botsky::Craft* best = nullptr;
        float best_d2 = max_d2 + 1.0f;
        for (int i = 0; i < n; ++i) {
            const botsky::Craft& c = sky_list_.at(i);
            if (!botsky::bullets_hurt(c.kind) || !botsky::is_enemy(c, teambased, team, bot_ent)) continue;
            if (sky_shadow_ && bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) {
                const int32_t n_ms = sky_craft_noticed_ms(bots_[static_cast<std::size_t>(bot_ent)], c);
                if (n_ms == botsky::kNever || now_ms < n_ms) continue;
            }
            const Vec3f cpos{c.pos[0], c.pos[1], c.pos[2]};
            const float d2 = detail::dist3d_sq(origin, cpos);
            if (d2 > max_d2) continue;
            const auto mood = sky_mood_for(team, c.number);
            const int age = now_ms - c.appeared_ms;
            if (!botsky::started(mood, age, sky_kills_for(team, c.number))) continue;
            if (sky_places_.has(bot_ent, c.number)) return &c;
            if (!best || d2 < best_d2 || (d2 == best_d2 && c.number < best->number)) {
                best = &c;
                best_d2 = d2;
            }
        }
        return best;
    }

    void sky_pick_gunner_zone(int bot_ent, const BotState& b, uint8_t mz, int ctx, int32_t now_ms,
                              const botsky::Craft& craft, uint8_t& out_z, Vec3f& out_pos) const noexcept {
        (void)bot_ent;
        const uint32_t Z = graph_->zone_count();
        const Vec3f cpos{craft.pos[0], craft.pos[1], craft.pos[2]};
        const float max_d2 = botsky::kGunnerRange * botsky::kGunnerRange;
        float best_rank = 1e30f;
        uint8_t best_z = mz;
        Vec3f best_pos = b.origin;
        for (uint32_t zi = 0; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (is_bad_zone(b, z, now_ms)) continue;
            const auto* zd = graph_->zone(z);
            if (zd->sky_exposure < kSkyMinExposure) continue;
            const uint16_t wds = graph_->walk_time_ds(mz, z);
            if (wds == kWalkUnreachable || wds > kSkyGunnerMaxWalkDs) continue;
            const Vec3f pt{zd->center[0], zd->center[1], zd->center[2]};
            if (detail::dist3d_sq(pt, cpos) > max_d2) continue;
            const float enemy_exp = (ctx >= 0) ? belief_->expected_enemies(ctx, z) : 0.0f;
            const float rank = static_cast<float>(wds) * 100.0f + 2500.0f * enemy_exp;
            if (rank < best_rank) {
                best_rank = rank;
                best_z = z;
                best_pos = pt;
            }
        }
        out_z = best_z;
        out_pos = best_pos;
    }

    void step_sky_gunner(int bot_ent, const BotBrainIn& in, const BrainDecisionOut& out) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (sky_guns_ == 0 || !in.alive || in.remote_or_dead || !out.valid || out.intent != INTENT_STREAK_GUN ||
            !b.prof.has_sky_lmg || !graph_ || !graph_->loaded() || !belief_ || !belief_->loaded()) {
            sky_places_.drop(bot_ent);
            b.sky_gun = SkyGunTarget{};
            b.sky_gun_had_seen = false;
            return;
        }
        const uint32_t Z = graph_->zone_count();
        const uint8_t mz = (in.my_zone < Z) ? in.my_zone : 0u;
        const botsky::Craft* gc = sky_pick_gunner_craft(bot_ent, in.team, in.origin, in.now_ms);
        const botsky::BotState gbs = sky_bot_state(bot_ent, b, in, out);
#ifdef BRAIN_MUTANT_SKY_GUN_IGNORES_POST
        const bool g_free = botsky::is_free(gbs, in.now_ms, false);
#else
        const bool g_free = botsky::is_free(gbs, in.now_ms, true);
#endif
        if (!gc || !g_free || !botsky::gunner_can(sky_gunner_in(b, in, mz, *gc))) {
            sky_places_.drop(bot_ent);
            b.sky_gun = SkyGunTarget{};
            b.sky_gun_had_seen = false;
            return;
        }
#ifndef BRAIN_MUTANT_SKY_GUN_NO_PLACES
        if (!sky_places_.has(bot_ent, gc->number)) {
            b.sky_gun = SkyGunTarget{};
            b.sky_gun_had_seen = false;
            return;
        }
#endif
        if (b.prof.holding_secondary) {
            b.sky_gun.active = false;
            return;
        }
        if (b.sky_gun.craft_number != gc->number) {
            b.sky_gun = SkyGunTarget{};
            b.sky_gun.craft_number = gc->number;
            b.sky_gun_had_seen = false;
            b.sky_gun_last_ms = in.now_ms;
        }
        const int32_t raw_dt = in.now_ms - b.sky_gun_last_ms;
        const int32_t dt = (raw_dt > 0 && raw_dt <= 250) ? raw_dt : 50;
        b.sky_gun_last_ms = in.now_ms;

        if (sky_line_ == nullptr) return;
        const Vec3f gc_pos{gc->pos[0], gc->pos[1], gc->pos[2]};
        const Vec3f gc_vel{gc->vel[0], gc->vel[1], gc->vel[2]};

        SightAsk ask{*this, b, kSightSky, in.now_ms};
        if (!sky_budget(bot_ent, b, in.now_ms, 1u)) {
            ask.put_off = true;
            return;
        }
        ask.ran = true;
        const bool cl = ask_sky_line(in.origin, gc_pos, gc->ent);
        if (cl) {
            note_sky_seen(b, gc->number, in.now_ms);
            b.sky_gun.active = true;
            b.sky_gun.craft_number = gc->number;
            b.sky_gun.craft_ent = gc->ent;
            b.sky_gun.pos = gc_pos;
            b.sky_gun.vel = gc_vel;
            b.sky_gun.clear_now = true;
            b.sky_gun.clear_ms += dt;
            b.sky_gun.lost_ms = 0;
            b.sky_gun.last_seen_pos = gc_pos;
            b.sky_gun_had_seen = true;
            sky_places_.tick(bot_ent, true, in.now_ms);
        } else {
            sky_places_.tick(bot_ent, false, in.now_ms);
            if (b.sky_gun_had_seen) {
                b.sky_gun.clear_now = false;
                b.sky_gun.clear_ms = 0;
                b.sky_gun.lost_ms += dt;
                b.sky_gun.pos = b.sky_gun.last_seen_pos;
                b.sky_gun.vel = Vec3f{};
#ifdef BRAIN_MUTANT_SKY_GUN_LOST_FOREVER
                b.sky_gun.active = true;
#else
                if (b.sky_gun.lost_ms > kSkyGunLostMaxMs) {
                    b.sky_gun.active = false;
                    b.sky_gun_had_seen = false;
                } else {
                    b.sky_gun.active = true;
                }
#endif
            } else {
                b.sky_gun.active = false;
            }
        }
#ifndef BRAIN_MUTANT_SKY_GUN_NO_PLACES
        if (!sky_places_.has(bot_ent, gc->number)) {
            b.sky_gun = SkyGunTarget{};
            b.sky_gun_had_seen = false;
        }
#endif
    }

    void eval_sky_launcher(int bot_ent, const BotBrainIn& in, const BrainDecisionOut& out, bool goal_action) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        b.sky_stepped_ms = in.now_ms;
        if (sky_guns_ == 0 || !in.alive || in.remote_or_dead || !graph_ || !graph_->loaded() || !belief_ ||
            !belief_->loaded()) {
            b.sky.clear();
            b.sky_out = botsky::LauncherOut{};
            b.sky_target_ent = -1;
            b.sky_target_pos = Vec3f{};
            b.sight_wait[kSightSky] = {};
            return;
        }
        // Sky-class v5 dual-weapon priority (plan 3.5, botkit::sky_class_gun): against bullet-vulnerable aircraft,
        // LMG goes first while loaded, clear line, within 4500 u and holding a gunner place; otherwise Stinger runs
        // straight away without emptying/reloading the LMG first, and never switches mid-burst or mid-lock.
        if (b.prof.has_sky_lmg && b.prof.has_aa_launcher) {
            const botsky::Craft* gc = sky_pick_gunner_craft(bot_ent, in.team, in.origin, in.now_ms);
            const botsky::Craft* lc = gc ? gc : sky_pick_craft(bot_ent, in.team, in.origin, in.now_ms);
            const bool lmg_loaded = b.prof.holding_secondary ? b.prof.main_gun_ready : (in.clip_size <= 0 || in.clip_ammo > 0);
            const bool gunner_place = gc != nullptr && sky_places_.has(bot_ent, gc->number);
            const float dist = gc ? std::sqrt(detail::dist3d_sq(in.origin, Vec3f{gc->pos[0], gc->pos[1], gc->pos[2]})) : 1e9f;
            const bool clear_lmg = b.sky_gun.active && b.sky_gun.clear_now && gc != nullptr && b.sky_gun.craft_number == gc->number;
            const bool in_lmg_burst = clear_lmg && !b.prof.holding_secondary && lmg_loaded;
            const bool in_stinger_lock = b.sky.trying() && b.sky_out.what == botsky::Do::Shoot;
            botkit::GunIn kgin{};
            kgin.kind = lc ? lc->kind : botsky::kNoAircraft;
            kgin.lmg_loaded = lmg_loaded;
            kgin.clear_line = clear_lmg;
            kgin.distance = dist;
            kgin.gunner_place = gunner_place;
            kgin.now = in_stinger_lock ? botkit::Gun::Launcher : botkit::Gun::Lmg;
            kgin.in_burst_or_lock = in_lmg_burst || in_stinger_lock;
            if (botkit::sky_class_gun(kgin) == botkit::Gun::Lmg) {
                b.sky.clear();
                b.sky_out = botsky::LauncherOut{};
                b.sky_target_ent = -1;
                b.sky_target_pos = Vec3f{};
                return;
            }
        } else if (b.sky_gun.active && b.sky_gun.clear_now) {
            b.sky.clear();
            b.sky_out = botsky::LauncherOut{};
            b.sky_target_ent = -1;
            b.sky_target_pos = Vec3f{};
            return;
        }
#ifdef BRAIN_MUTANT_SKY_ONLY_AT_DECISIONS
        if (b.last_decision_ms != in.now_ms) return;
#endif
        const botsky::Craft* craft = sky_pick_craft(bot_ent, in.team, in.origin, in.now_ms);
        if (!craft) {
            b.sky.clear();
            b.sky_out = botsky::LauncherOut{};
            b.sky_target_ent = -1;
            b.sky_target_pos = Vec3f{};
            b.sight_wait[kSightSky] = {};
            return;
        }

        if (sky_shadow_) {
            const uint8_t mz_eval = (in.my_zone < graph_->zone_count()) ? in.my_zone : 0u;
            sky_probe_silent_crafts(bot_ent, b, in, mz_eval);
        }
        botsky::LauncherIn lin = sky_build_in(bot_ent, in, out, *craft, false, botsky::kNever);
#ifndef BRAIN_MUTANT_SKY_SHOT_BEFORE_GOAL
        lin.goal_action = goal_action;
#else
        (void)goal_action;
        lin.goal_action = false;
#endif
        const bool eligible =
            sky_line_ != nullptr && lin.enemy && lin.noticed_ms != botsky::kNever && in.now_ms >= lin.noticed_ms &&
            botsky::is_free(lin.bot, in.now_ms, false) && !lin.goal_action && lin.can_lock &&
            (lin.loaded || lin.spare > 0);
        if (eligible) {
            sky_eval_view(bot_ent, b, in, *craft, lin.bot.at_post, lin.clear_now, lin.view_ms);
        } else {
            b.sight_wait[kSightSky] = {};
        }

        b.sky_out = b.sky.step(lin);
        b.sky_target_ent = b.sky.trying() ? craft->ent : -1;
        b.sky_target_pos = b.sky.trying() ? Vec3f{craft->pos[0], craft->pos[1], craft->pos[2]} : Vec3f{};
    }

    void apply_sky_goal(BotState& b, const BotBrainIn& in, BrainDecisionOut& out) noexcept {
        bool now_sky_goal = false;
        uint8_t want_z = kNoZone;
        Vec3f want_pos{};
        int32_t want_stance = 0;

        if (sky_guns_ != 0 && sky_line_ != nullptr && out.valid && b.sky.trying() &&
            b.sky_out.what != botsky::Do::Nothing) {
#ifdef BRAIN_MUTANT_SKY_POST_MOVES_GUARD
            const bool at_post = false;
#else
            const bool at_post = sky_at_post(b, in, out);
#endif
            if (!at_post) {
                if (b.sky_out.what == botsky::Do::Move && b.sky_view.has_spot) {
                    now_sky_goal = true;
                    want_z = b.sky_view.spot_zone;
                    want_pos = b.sky_view.spot_pos;
                    want_stance = 0;
                } else if ((b.sky_out.what == botsky::Do::Cover ||
                            (b.sky_out.what == botsky::Do::Reload && b.sky_out.reload_in_cover)) &&
                           b.sky_view.has_cover) {
                    now_sky_goal = true;
                    want_z = b.sky_view.cover_zone;
                    want_pos = b.sky_view.cover_pos;
                    want_stance = 1;
                } else if (b.sky_out.what == botsky::Do::Shoot || b.sky_out.what == botsky::Do::Reload) {
                    now_sky_goal = true;
                    want_z = b.sky_view.has_spot ? b.sky_view.spot_zone : in.my_zone;
                    want_pos = b.sky_view.has_spot ? b.sky_view.spot_pos : in.origin;
                    want_stance = 0;
                }
            }
        }

        const bool changed = (now_sky_goal != b.sky_goal_active) ||
                             (now_sky_goal && detail::dist3d_sq(want_pos, b.sky_goal_pos) > 24.0f * 24.0f);
        if (changed) {
            ++b.goal_seq;
            if (b.goal_seq < 0x40000001u) b.goal_seq = 0x40000001u;
            if (now_sky_goal) {
                b.sky_seq = b.goal_seq;
            } else if (out.valid) {
                b.last_decision.goal_seq = b.goal_seq;
                out.goal_seq = b.goal_seq;
            }
        }
        b.sky_goal_active = now_sky_goal;
        b.sky_goal_zone = want_z;
        b.sky_goal_pos = want_pos;
        b.sky_goal_stance = want_stance;

        if (now_sky_goal) {
            if (fire_line_ != nullptr && b.fire.active()) {
                b.fire.stop(botfire::End::kUrgent, in.now_ms, fire_uses_);
            }
            out.goal_active = 1u;
            out.goal_seq = b.sky_seq;
            out.target_zone = b.sky_goal_zone;
            out.goal_pos = b.sky_goal_pos;
            out.goal_radius = 48.0f;
            out.stance_pref = b.sky_goal_stance;
            const bool sprint_reload_cover =
                sky_shadow_ && b.sky_out.what == botsky::Do::Reload && b.sky_out.reload_in_cover &&
                b.sky_view.has_cover && detail::dist2d_sq(in.origin, b.sky_view.cover_pos) > 48.0f * 48.0f;
            out.pace_pref = (b.sky_out.what == botsky::Do::Cover || sprint_reload_cover) ? 1 : 0;
        }
    }

    void step_sky_launcher(int bot_ent, const BotBrainIn& in, BrainDecisionOut& out) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        if (b.sky_stepped_ms != in.now_ms) {
            eval_sky_launcher(bot_ent, in, out, false);
            if (sky_guns_ != 0 && sky_line_ != nullptr && b.sky_out.what == botsky::Do::Shoot &&
                out.action.kind == ACT_NONE && !in.in_hands_busy && (in.now_ms - b.last_action_ms) >= 1500) {
                ++b.action_seq;
                out.action.kind = ACT_SHOOT_AIRSTREAK;
                out.action.target_pt = b.sky_target_pos;
#ifndef BRAIN_MUTANT_SKY_ACTION_DROPS_TARGET
                out.action.target_ent = b.sky_target_ent;
                out.action.param_int = static_cast<int32_t>(b.sky_out.group);
#else
                out.action.target_ent = -1;
                out.action.param_int = 0;
#endif
                out.action.action_seq = b.action_seq;
                b.pending_action = out.action;
                b.last_action_ms = in.now_ms;
                ++stats_.actions_emitted;
            }
        }
        apply_sky_goal(b, in, out);
    }

    static void record_bad_zone(BotState& b, uint8_t z, int32_t now_ms) noexcept {
        for (uint32_t k = 0u; k < BotState::kBadZoneSlots; ++k) {
            if (b.bad_zones[k] == z) {
                b.bad_zone_until_ms[k] = now_ms + 12000;
                return;
            }
        }
        b.bad_zones[b.bad_zone_head] = z;
        b.bad_zone_until_ms[b.bad_zone_head] = now_ms + 12000;
        b.bad_zone_head = (b.bad_zone_head + 1u) % BotState::kBadZoneSlots;
    }

    static bool is_bad_zone(const BotState& b, uint8_t z, int32_t now_ms) noexcept {
        for (uint32_t k = 0u; k < BotState::kBadZoneSlots; ++k) {
            if (b.bad_zones[k] == z && now_ms < b.bad_zone_until_ms[k]) {
                return true;
            }
        }
        return false;
    }

    static void record_bored_holdout_zone(BotState& b, uint8_t z, int32_t now_ms) noexcept {
        if (z == kNoZone) return;
        for (uint32_t k = 0u; k < BotState::kBoredHoldoutSlots; ++k) {
            if (b.bored_holdout_zones[k] == z) {
                b.bored_holdout_until_ms[k] = now_ms + kBoredHoldoutTtlMs;
                return;
            }
        }
        b.bored_holdout_zones[b.bored_holdout_head] = z;
        b.bored_holdout_until_ms[b.bored_holdout_head] = now_ms + kBoredHoldoutTtlMs;
        b.bored_holdout_head = (b.bored_holdout_head + 1u) % BotState::kBoredHoldoutSlots;
    }

    static bool is_bored_holdout_zone(const BotState& b, uint8_t z, int32_t now_ms) noexcept {
        if (z == kNoZone) return false;
        for (uint32_t k = 0u; k < BotState::kBoredHoldoutSlots; ++k) {
            if (b.bored_holdout_zones[k] == z && now_ms < b.bored_holdout_until_ms[k]) {
                return true;
            }
        }
        return false;
    }

    // Low-clip reload: is a requested reload pending or running? A fight ends this.
    bool top_up_running(BotState& b, const BotBrainIn& in) noexcept {
        if (b.top_up_ms < 0) return false;
        if (b.last_fight_ms > b.top_up_ms) {
            b.top_up_ms = -1;
            return false;
        }
        if (!b.top_up_seen && (in.is_reloading || in.clip_ammo > b.top_up_clip)) {
            b.top_up_seen = true;
            ++stats_.top_up_starts;
        }
        if (in.is_reloading) return true;
        if (!b.top_up_seen) {
            if ((in.now_ms - b.top_up_ms) < kTopUpStartMs) return true;
            b.top_up_off_clip = b.top_up_clip;
            b.top_up_off_until_ms = in.now_ms + kTopUpRetryMs;
        }
        b.top_up_ms = -1;
        return false;
    }

    // Low-clip reload: low clip with spare ammo, not mid-sprint, nobody in sight and no hit for quiet_ms.
    // Difficulty v3.2 Sec 5.1 #5: scales kTopUpQuietMs via Habits curve3 (~300 ms Rookie -> 2800 ms Regular -> ~4200 ms Legend/Unc).
    bool top_up_wanted(const BotState& b, const BotBrainIn& in) const noexcept {
        if (!low_clip_reload_ || in.clip_size <= 0 || in.reserve_ammo <= 0 || in.clip_ammo <= 0 ||
            in.is_reloading || in.is_sprinting || in.in_hands_busy) return false;
        if (in.clip_ammo == b.top_up_off_clip && in.now_ms < b.top_up_off_until_ms) return false;
#ifndef BRAIN_MUTANT_TOP_UP_IN_FIGHT
#ifndef BRAIN_MUTANT_V32_TOPUP_IGNORES_SHEET
        const int32_t quiet_ms = skill_sheet_ ? botskill::top_up_quiet_ms(effective_skill_profile(b).habits)
                                              : kTopUpQuietMs;
#else
        const int32_t quiet_ms = kTopUpQuietMs;
#endif
        if (in.has_target || in.visible_enemies > 0 || (in.now_ms - b.last_fight_ms) < quiet_ms) return false;
#endif
        return static_cast<float>(in.clip_ammo) / static_cast<float>(in.clip_size) <
               detail::top_up_level(in, b.prof.archetype);
    }

    void clear_via_gate(BotState& b) noexcept {
        b.via_zone = kNoZone;
        b.via_exit = botroute::kNoExit;
        b.via_pos = Vec3f{};
        b.via_passed = true;
        b.via_owned_last_tick = false;
        b.via_final_zone = kNoZone;
    }

    void drop_route(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return;
        auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        b.route = botroute::Plan{};
        b.route_avoided_fall_dmg = false;
        b.route_spread_dirty = false;
        b.role = botroute::Role::kNone;
        clear_via_gate(b);
        splitter_.clear(bot_ent);
    }

    void drop_routes() noexcept {
        for (auto& b : bots_) {
            b.route = botroute::Plan{};
            b.route_avoided_fall_dmg = false;
            b.route_spread_dirty = false;
            b.role = botroute::Role::kNone;
            clear_via_gate(b);
        }
        splitter_.clear_all();
    }

    bool is_single_life_mode() const noexcept {
        return (mode_id_ == botmode::MODE_SD || mode_id_ == botmode::MODE_OIC ||
                ((match_.mode_flags & kModeFlagFiniteLives) != 0u));
    }

    bool is_non_respawn_protected(const BotState& b, const BotBrainIn& in) const noexcept {
        if (is_single_life_mode()) return true;
        if (mode_id_ == botmode::MODE_INFECT && !(in.team == kTeamAxis || b.mode_ctx.is_infected)) return true;
        if (mode_id_ == botmode::MODE_KOTH && in.team != kTeamNone) {
            bool team_owns_hq = false;
            for (uint32_t oi = 0u; oi < obj_count_; ++oi) {
                const auto& ob = objectives_[oi];
                if (ob.kind == OBJ_CAPTURE_ZONE && ob.owner_team == in.team &&
                    (ob.obj_flags & kObjFlagNoRespawnHolder) != 0u) {
                    team_owns_hq = true;
                    break;
                }
            }
            if (team_owns_hq) {
                int alive_mates = 0;
                for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
                    const auto& o = bots_[static_cast<std::size_t>(i)];
                    if (o.active && o.alive && o.team == in.team) ++alive_mates;
                }
                const int tctx = detail::team_to_ctx(in.team);
                if (tctx >= 0) {
                    const auto& hc = human_ctx_[static_cast<std::size_t>(tctx)];
                    if (hc.present && hc.alive && hc.same_team) ++alive_mates;
                }
                if (alive_mates <= 2) return true;
            }
        }
        return false;
    }

    void init_via_gate_from_route(BotState& b, uint8_t final_tz) noexcept {
        b.via_zone = kNoZone;
        b.via_exit = botroute::kNoExit;
        b.via_pos = Vec3f{};
        b.via_passed = true;
        b.via_final_zone = kNoZone;
        if (!battlefront_core_on() || !graph_ || !graph_->loaded() || !b.route.ok || !b.route.steer ||
            b.route.via_zone == kNoZone || b.route.via_zone >= graph_->zone_count() ||
            b.route.via_zone == final_tz) {
            return;
        }
        const auto* vzd = graph_->zone(b.route.via_zone);
        if (!vzd) return;
        Vec3f raw_pt{vzd->center[0], vzd->center[1], vzd->center[2]};
        bool got_portal = false;
        if (b.route.via_exit != botroute::kNoExit) {
            const auto ex = graph_->exit_slice(b.route.via_zone);
            if (b.route.via_exit >= vzd->exit_start &&
                static_cast<std::size_t>(b.route.via_exit - vzd->exit_start) < ex.second) {
                const auto& e = ex.first[b.route.via_exit - vzd->exit_start];
                if (e.link_kind == botnav::btz::kLinkWalk) {
                    raw_pt = Vec3f{e.center[0], e.center[1], e.center[2]};
                } else {
                    raw_pt = Vec3f{e.p0[0], e.p0[1], e.p0[2]};
                }
                got_portal = true;
            }
        }
        Vec3f proj_pt = raw_pt;
        if (floor_project_ != nullptr) {
            if (!floor_project_(raw_pt, proj_pt, floor_project_user_)) {
                if (got_portal) {
                    const Vec3f zc{vzd->center[0], vzd->center[1], vzd->center[2]};
                    if (!floor_project_(zc, proj_pt, floor_project_user_)) {
                        return;
                    }
                } else {
                    return;
                }
            }
        }
        b.via_zone = b.route.via_zone;
        b.via_exit = b.route.via_exit;
        b.via_pos = proj_pt;
        b.via_passed = false;
        b.via_final_zone = final_tz;
    }

    void apply_via_gate_post(int bot_ent, BotState& b, const BotBrainIn& in, bool was_via_goal,
                             BrainDecisionOut& out) noexcept {
        b.via_owned_last_tick = false;
        out.in_via_transit = false;
        if (!battlefront_core_on() || !out.valid || out.goal_active == 0u || !in.alive || in.remote_or_dead ||
            b.personal_space_yielded) {
            return;
        }
        if (b.via_passed || b.via_zone == kNoZone || b.via_zone >= graph_->zone_count()) {
            return;
        }
        if (out.target_zone != b.via_final_zone || out.in_wave_stage ||
            out.intent == INTENT_COVER_RETREAT || out.intent == INTENT_STREAK_SHELTER) {
            b.via_passed = true;
            return;
        }
        const bool stride_reached =
            (in.my_zone == b.via_zone) ||
            (detail::dist2d_sq(in.origin, b.via_pos) <= 210.0f * 210.0f) ||
            (was_via_goal && in.corridor_arrived);
        const bool took_recent_hit =
            (in.now_ms >= b.last_damage_ms && (in.now_ms - b.last_damage_ms) <= 1500);
        bool close_enemy = false;
        if ((in.has_target || in.visible_enemies > 0) && belief_ != nullptr) {
            const int ctx = belief_->context_for_ent(bot_ent);
            if (ctx >= 0) {
                for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
                    const auto sq = belief_->last_sighting(ctx, e);
                    if (!sq.ok) continue;
                    if (in.now_ms >= sq.seen_ms && (in.now_ms - sq.seen_ms) <= 400) {
                        const Vec3f ef{sq.feet.x, sq.feet.y, sq.feet.z};
                        if (detail::dist2d_sq(in.origin, ef) < 500.0f * 500.0f) {
                            close_enemy = true;
                            break;
                        }
                    }
                }
            }
        }
        if (stride_reached || b.route_clock_urgent || took_recent_hit || close_enemy) {
            b.via_passed = true;
            return;
        }
        // Leg 1 active: override ONLY mover goal_pos/radius/seq/vantage/in_via_transit;
        // keep out.target_zone and b.last_decision.target_zone 100% invariant (== final_target_zone)!
        out.goal_active = 1u;
        out.goal_pos = b.via_pos;
        out.goal_radius = 96.0f;
        out.stance_pref = 0;  // Stand up during Leg-1 Via-Gate travel (never crouch/prone-crawl across the map!)
        out.goal_seq = 0x20000000u | (out.goal_seq & 0x0FFFFFFFu);
        out.vantage_assigned = false;
        out.in_via_transit = true;
        b.via_owned_last_tick = true;
    }

    // For the fallback, with no_empty_goal_ on: the other area with the shortest walk that isn't on the bot's bad list.
    // kNoZone: there's none. By the stored walk times, so an area that can't be walked to doesn't count.
    uint8_t nearest_free_zone(const BotState& b, uint8_t mz, int32_t now_ms) const noexcept {
        uint8_t best = kNoZone;
        uint16_t best_wd = kWalkUnreachable;
        for (uint32_t z = 0; z < graph_->zone_count(); ++z) {
            const uint8_t zu = static_cast<uint8_t>(z);
            if (zu == mz) continue;
#ifdef BRAIN_MUTANT_FALLBACK_TAKES_A_BAD_AREA
            (void)b;
            (void)now_ms;
#else
            if (is_bad_zone(b, zu, now_ms)) continue;
#endif
            const uint16_t wd = graph_->walk_time_ds(mz, zu);
            if (wd < best_wd) {
                best_wd = wd;
                best = zu;
            }
        }
        return best;
    }

    // For the black box only. A decision and a low cover spot can each give a new number in the same step.
    void trace_number(int bot_ent, uint32_t number, int32_t now_ms, uint32_t why) noexcept {
        if (!decision_trace_) return;
        DecisionTrace& t = decision_traces_[static_cast<std::size_t>(bot_ent)];
        t.number_why = (t.numbers != 0u && t.number_ms == now_ms) ? (t.number_why | why) : why;
        ++t.numbers;
        t.number = number;
        t.number_ms = now_ms;
    }

    // The area a bot decides from. The glue keeps its last known one and clears it at a spawn, a death, a new round and
    // a new map. So it's only unknown until the next one is found. Until then, the bot still needs a goal: if it stood
    // still off the navmesh, its area would never be found.
    static constexpr float kSameFloorU = 48.0f;  // as at the mine spot
    uint8_t start_zone(const BotBrainIn& in) const noexcept {
        const uint32_t zones = graph_->zone_count();
        if (in.my_zone < zones) return in.my_zone;
        uint8_t best = 0u;
#ifndef BRAIN_MUTANT_UNKNOWN_ZONE_IS_0
        if (nearest_zone_) {
            float best_d2 = 1e30f;
#ifdef BRAIN_MUTANT_NEAREST_ZONE_IGNORES_THE_FLOOR
            int pass = 1;
#else
            int pass = 0;  // 0: only areas whose height range holds the bot; 1: all of them
#endif
            for (; pass < 2 && best_d2 >= 1e30f; ++pass) {
                for (uint32_t z = 0; z < zones; ++z) {
                    const auto* zd = graph_->zone(static_cast<uint8_t>(z));
                    if (pass == 0 && (in.origin.z < zd->bounds_min[2] - kSameFloorU || in.origin.z > zd->bounds_max[2] + kSameFloorU)) {
                        continue;
                    }
                    const float d2 = detail::dist3d_sq(Vec3f{zd->center[0], zd->center[1], zd->center[2]}, in.origin);
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        best = static_cast<uint8_t>(z);
                    }
                }
            }
        }
#endif
        return best;
    }

    // Without route splitting, the cohesion is 0: the plan is the shortest way and never steers.
    botroute::Request route_request(int bot_ent, const BotState& b, const BotBrainIn& in, uint8_t mz,
                                    uint8_t target) const noexcept {
        botroute::Request r{};
        r.bot = bot_ent;
        r.team = in.team;
        r.teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        r.start = mz;
        r.target = target;
        bool pause_split = false;
#ifndef BRAIN_MUTANT_BUDDY_NO_ROUTE_SPLIT_PAUSE
        if (buddy_active_flag()) {
            pause_split = buddy_.should_pause_route_split(bot_ent, buddy_now_u(in.now_ms));
        }
#endif
        r.cohesion = !pause_split ? detail::cohesion_of(b.prof.archetype) : 0.0f;
        r.coord = botroute::coord_mult(route_lobby(in.team));
        // per-life, per-epoch seed so solo & FFA bots vary corridors across lives/epochs without 500 ms flicker
        r.seed = match_seed_ ^ (static_cast<uint64_t>(b.spawn_count) * 0x9E3779B97F4A7C15ull) ^
                 (static_cast<uint64_t>(b.hunt_roll_epoch) * 0xBF58476D1CE4E5B9ull);
        r.penalize_unneeded_climbs = true;
        r.avoid_fall_dmg = (in.health < 85 || in.recent_upward_climb);
        r.spread_pct = route_spread_pct_;
        r.now_ms = in.now_ms;
        return r;
    }

    // ---- Low cover on the way to a goal ----
    // FAIRNESS: enemy places come only from botfire::enemy_place(), so only from the belief. Never use
    // bots_ for an enemy here. It is used for this bot and its teammates only.

    // Slice and anticipate bots.
    static bool slices_or_waits(const BotState& b, const BrainDecisionOut& normal) noexcept {
        if (normal.intent == INTENT_ANTICIPATE) return true;
        return b.role == botroute::Role::kSlice;
    }

    // Has a teammate this spot, or is one standing there?
    bool fire_spot_taken(int bot_ent, int team, const Vec3f& pt) const noexcept {
        if (team == kTeamNone) return false;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (i == bot_ent || !o.active || !o.alive || o.team != team) continue;
            const botfire::V3& s = o.fire.spot();
            const float r2 = kCoverCrowdDist * kCoverCrowdDist;
            if (o.fire.active() && detail::dist3d_sq(Vec3f{s.x, s.y, s.z}, pt) <= r2) return true;
            if (detail::dist3d_sq(o.origin, pt) <= r2) return true;
        }
        return false;
    }

    // After the bot's own goal is decided: search for a spot, set off, or see whether to stay. was_on: at the start of
    // this step, it had a spot, so the mover's answers in `in` are about that spot.
    void decide_fire_spot(int bot_ent, BotState& b, const BotBrainIn& in, const BrainDecisionOut& normal,
                          bool was_on) noexcept {
        const uint32_t Z = graph_->zone_count();
        const uint8_t mz = start_zone(in);
        const int ctx = belief_->context_for_ent(bot_ent);
        const uint8_t target = normal.target_zone;
        const bool waits = normal.intent == INTENT_ANTICIPATE;

        botfire::DecideIn d{};
        d.now_ms = in.now_ms;
        d.urgent = b.goal_urgent || in.is_riotshield || in.is_bomb_carrier;
        d.goal = (static_cast<uint32_t>(normal.intent) + 1u) * 256u + target;
        d.bad_path = was_on && in.corridor_bad_path;
        d.seed = static_cast<uint32_t>(match_seed_) * 31u + static_cast<uint32_t>(bot_ent);
        const bool on_its_way = normal.is_active_play && target < Z && target != mz && !in.corridor_arrived &&
                                !in.corridor_bad_path;
#ifndef BRAIN_MUTANT_FIRE_SPOT_IN_A_FIGHT
        const bool calm = !in.has_target && in.visible_enemies == 0;
#else
        const bool calm = true;
#endif
#ifndef BRAIN_MUTANT_EVERY_BOT_TAKES_LOW_COVER
        const bool role = slices_or_waits(b, normal);
#else
        const bool role = true;
#endif
        d.may = !was_on && ctx >= 0 && normal.goal_active == 1u && !b.hold_goal && (waits || on_its_way) && calm && role;
        if (!was_on && !d.may && !b.fire.searching()) return;

        const botfire::V3 me{in.origin.x, in.origin.y, in.origin.z};
        const auto opening = [this](int area, int own, botfire::V3& out) noexcept {
            return botopening::opening_of(*graph_, static_cast<uint8_t>(area), static_cast<uint8_t>(own), out);
        };
#ifndef BRAIN_MUTANT_FIRE_SPOT_READS_LIVE_PLACES
        const botfire::Enemy enemy = botfire::enemy_place(*belief_, ctx, static_cast<int>(kMaxBots), static_cast<int>(Z),
                                                         mz, me, in.now_ms, opening);
#else
        // Negative mutant: uses where an enemy really is!
        botfire::Enemy enemy = botfire::enemy_place(*belief_, ctx, static_cast<int>(kMaxBots), static_cast<int>(Z), mz, me,
                                                    in.now_ms, opening);
        for (const auto& o : bots_) {
            if (enemy.source != botfire::Source::kNone && o.active && o.alive && o.team != in.team) {
                enemy.feet = botfire::V3{o.origin.x, o.origin.y, o.origin.z};
            }
        }
#endif

        const auto points = [&](const botfire::Enemy& en, std::array<botfire::V3, botfire::kMaxPoints>& pts) noexcept {
            const Vec3f threat{en.feet.x, en.feet.y, en.feet.z};
            if (btc1_low_cover_fn_ != nullptr) {
                std::array<botfire::V3, botfire::kMaxPoints> raw{};
                const std::size_t raw_n = btc1_low_cover_fn_(bot_ent, mz, in.origin, en, raw, btc1_low_cover_user_);
                std::size_t kept = 0u;
                for (std::size_t i = 0u; i < raw_n && kept < botfire::kMaxPoints; ++i) {
                    const Vec3f pt{raw[i].x, raw[i].y, raw[i].z};
                    if (detail::dist3d_sq(pt, threat) < kFireMinEnemyDist * kFireMinEnemyDist) continue;
#ifndef BRAIN_MUTANT_FIRE_SPOTS_CROWD
                    if (fire_spot_taken(bot_ent, in.team, pt)) continue;
#endif
                    pts[kept++] = raw[i];
                }
                if (kept > 0u) return kept;
            }
            const uint16_t direct = (!waits && target < Z) ? graph_->walk_time_ds(mz, target) : kWalkUnreachable;
            std::array<CoverSpot, botfire::kMaxPoints> list{};
            uint32_t n = 0u;
            for (uint32_t zi = 0; zi < Z; ++zi) {
                const uint8_t z = static_cast<uint8_t>(zi);
                const uint16_t wd = graph_->walk_time_ds(mz, z);
                if (wd == kWalkUnreachable || wd > kFireWalkDs || is_bad_zone(b, z, in.now_ms)) continue;
                if (direct != kWalkUnreachable) {
                    const uint16_t rest = graph_->walk_time_ds(z, target);
#ifndef BRAIN_MUTANT_FIRE_SPOT_ANY_DETOUR
                    if (rest == kWalkUnreachable || wd + rest > direct + kFireDetourDs) continue;
#else
                    (void)rest;
#endif
                }
                const auto* zd = graph_->zone(z);
                const auto consider = [&](const float* p) noexcept {
                    const Vec3f pt{p[0], p[1], p[2]};
                    const float d2 = detail::dist3d_sq(pt, in.origin);
                    if (d2 > kFireReach * kFireReach ||
                        detail::dist3d_sq(pt, threat) < kFireMinEnemyDist * kFireMinEnemyDist) return;
#ifndef BRAIN_MUTANT_FIRE_SPOTS_CROWD
                    if (fire_spot_taken(bot_ent, in.team, pt)) return;
#endif
                    insert_spot(list.data(), static_cast<uint32_t>(list.size()), n, CoverSpot{d2, z, pt});
                };
                for (uint32_t k = 0; k < zd->cover_count && k < 2u; ++k) consider(zd->cover_pos[k]);
                consider(zd->center);
            }
            for (uint32_t i = 0; i < n; ++i) pts[i] = botfire::V3{list[i].pt.x, list[i].pt.y, list[i].pt.z};
            return static_cast<std::size_t>(n);
        };
        // The stored points are on the floor, and the mover stops within kSpotRadius of its goal.
        const auto settle = [](const botfire::V3& p, botfire::V3& out) noexcept {
            out = p;
            return true;
        };
#ifndef BRAIN_MUTANT_FIRE_SPOTS_TAKE_ALL_LINES
        const auto room = [&](uint32_t n) noexcept { return cover_budget(in.now_ms, n + kFireSpareLines); };
#else
        const auto room = [&](uint32_t n) noexcept { return cover_budget(in.now_ms, n); };
#endif
        const auto line = [&](botfire::LineKind kind, const botfire::V3& from, const botfire::V3& to) noexcept {
            const LineKind k = (kind == botfire::LineKind::kLook) ? LineKind::kLook : LineKind::kHide;
            switch (ask_line(kSightFire, k, fire_line_, fire_user_, Vec3f{from.x, from.y, from.z},
                             Vec3f{to.x, to.y, to.z})) {
                case ShotLine::Open: return botfire::Line::kOpen;
                case ShotLine::Blocked: return botfire::Line::kBlocked;
                case ShotLine::Unknown: break;
            }
            return botfire::Line::kUnknown;
        };

        SightAsk ask{*this, b, kSightFire, in.now_ms};
        const uint64_t lines = fire_c_.lines, put_off = fire_c_.waits;
        const uint32_t spots_before = b.fire.number();
        b.fire.decide(d, enemy, points, settle, room, line, fire_uses_, fire_c_);
        if (audit_ != nullptr && b.fire.number() != spots_before) {
            // Its head, chest and pelvis. Not its shoulders: only one of them has to be hidden.
            const botfire::V3& s = b.fire.spot();
            const botfire::V3& e = b.fire.enemy().feet;
            const Vec3f pts[3] = {Vec3f{s.x, s.y, s.z + botfire::kCrouchHeadZ},
                                  Vec3f{s.x, s.y, s.z + botfire::kCrouchChestZ},
                                  Vec3f{s.x, s.y, s.z + botfire::kCrouchPelvisZ}};
            audit_(kSightFire, SpotAudit::kTaken, Vec3f{e.x, e.y, e.z + botfire::kStandEyeZ}, pts, 3u, audit_user_);
        }
        ask.put_off = fire_c_.waits != put_off;
        ask.ran = fire_c_.lines != lines;
    }

    // Corner pace: how near the way in this bot slows down. 0: today's rule.
    static float corner_slow_at(const BotState& b) noexcept {
        switch (b.role) {
            case botroute::Role::kPress: return kPressSlowU;
            case botroute::Role::kFlank: return kFlankSlowU;
            case botroute::Role::kSlice:
                return kSliceSlowU + kSliceSlowMoreU * detail::clampf(detail::traits_of(b.prof.archetype).composure, 0.0f, 1.0f);
            default: return 0.0f;
        }
    }

    // The area after mz on a steered way, or kNoZone
    static uint8_t next_on_way(const BotState& b, uint8_t mz) noexcept {
        if (!b.route.steer) return kNoZone;
        for (uint32_t i = 0; i + 1u < b.route.n; ++i) {
            if (b.route.zones[i] == mz) return b.route.zones[i + 1u];
        }
        return kNoZone;
    }

    static float dist_to_segment(const Vec3f& p, const Vec3f& a, const Vec3f& b) noexcept {
        const Vec3f ab{b.x - a.x, b.y - a.y, b.z - a.z};
        const float len2 = ab.x * ab.x + ab.y * ab.y + ab.z * ab.z;
        float t = 0.0f;
        if (len2 > 1e-6f) {
            t = detail::clampf(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y + (p.z - a.z) * ab.z) / len2, 0.0f, 1.0f);
        }
        return std::sqrt(detail::dist3d_sq(p, Vec3f{a.x + ab.x * t, a.y + ab.y * t, a.z + ab.z * t}));
    }

    // Corner pace, on every step: the brain decides only every 500 ms, and a sprinting bot covers about 140 u in that.
    int32_t door_pace(BotState& b, const BotBrainIn& in, int32_t pace) noexcept {
        if (!b.door.on || pace != 1) return pace;
        const float limit = b.door.at + (b.door.slow ? kSlowKeepU : 0.0f);
        if (dist_to_segment(in.origin, b.door.p0, b.door.p1) > limit) {
            b.door.slow = false;
            return pace;
        }
        if (!b.door.slow) ++stats_.corner_slows;
        b.door.slow = true;
        return 2;
    }

    static constexpr float   kForesightProjWeight  = 0.60f;  // Stage B: <=0.65 blend weight on moving-
    static constexpr int32_t kForesightCutoffMaxMs = 3000;   // Stage B: <=3.0 s cap for Option A cut-off waits

    // Stage B skill-scaled hop horizon (Off Rookie-Casual / 1-hop Regular-Hardened / 1-2 hop Veteran-Elite-Unc)
    int foresight_max_hops(const BotState& b) const noexcept {
        if (!foresight_on_) return 0;
#ifdef BRAIN_MUTANT_W4_ROOKIE_PROJECTS_2HOP
        (void)b;
        return 2;
#else
        const auto bsp = effective_skill_profile(b);
        if (bsp.preset == botskill::PresetId::kUnc || bsp.game_sense >= 65.0f) return 2;
        if (bsp.game_sense >= 35.0f) return 1;
        return 0;
#endif
    }

    struct InfectCandOut {
        IntentKind intent = INTENT_IDLE;
        uint8_t    zone_id = kNoZone;
        Vec3f      pos{};
        float      radius = 32.0f;
        float      score = 0.0f;
        bool       hard_floor = false;
        int32_t    pace = 1;
        int32_t    stance = 0;
        bool       hold_on_arrival = false;
        bool       urgent_interrupt = false;
        bool       is_active = false;
        bool       has_look = false;
        Vec3f      look_pt{};
    };

    // Primitive 8: Infected 8 s draft, hazard-safe spaced fortresses, safe-ground kiting & smart horde swarm.
    // Kept noinline so non-Infected modes (TDM/DOM/S&D/HQ) pay zero register-pressure or I-cache cost in decide_normal()!
#if defined(_MSC_VER)
    __declspec(noinline)
#endif
    bool eval_infected_mode(int bot_ent, BotState& b, const BotBrainIn& in, uint8_t mz, uint32_t Z, int ctx,
                            const botmode::SkillProfile& msk, bool is_infected_hunter,
                            bool mode_wakeup_urgent, uint8_t infect_hotspot_z,
                            InfectCandOut& out_c) noexcept {
        std::array<botmode::FortressCandidate, 8> forts{};
        std::array<float, 8> fort_sc{};
        size_t n_forts = 0u;
#ifdef BRAIN_MUTANT_W1_INFECT_FORTRESS_TRUNC8
        for (uint32_t zi = 0u; zi < Z && n_forts < forts.size(); ++zi) {
#else
        for (uint32_t zi = 0u; zi < Z; ++zi) {
#endif
            const auto* zd = graph_->zone(static_cast<uint8_t>(zi));
            if (graph_->walk_time_ds(mz, static_cast<uint8_t>(zi)) == kWalkUnreachable) continue;
#ifndef BRAIN_MUTANT_INFECT_ALLOWS_HAZARD_FORTRESS
            // Reject any fortress candidate whose center overlaps a lethal OOB/cliff hazard!
            if (graph_->capsule_hits_hazard(
                    botnav::btz::Vec3f{zd->center[0], zd->center[1], zd->center[2]}, 96.0f, 70.0f)) {
                continue;
            }
#endif
            const auto exs = graph_->exit_slice(static_cast<uint8_t>(zi));
            const float choke_sc = (exs.second <= 2u) ? 0.90f : ((exs.second <= 4u) ? 0.55f : 0.25f);
            const float sight_u = 350.0f + 160.0f * static_cast<float>(zd->cover_count > 0u ? 1 : 0) +
                                  (zd->walkable_area >= 32000.0f ? 220.0f : 0.0f);
            const float pre_sc = 0.45f * choke_sc + 0.001f * sight_u + 0.00001f * zd->walkable_area;
            const botmode::FortressCandidate cand{
                static_cast<uint8_t>(zi), zd->walkable_area, sight_u, choke_sc,
                count_team_zone(in.team, static_cast<uint8_t>(zi), bot_ent),
            };
            if (n_forts < forts.size()) {
                forts[n_forts] = cand;
                fort_sc[n_forts] = pre_sc;
                ++n_forts;
            } else {
                size_t worst_i = 0u;
                for (size_t fi = 1u; fi < forts.size(); ++fi) {
                    if (fort_sc[fi] < fort_sc[worst_i]) worst_i = fi;
                }
                if (pre_sc > fort_sc[worst_i]) {
                    forts[worst_i] = cand;
                    fort_sc[worst_i] = pre_sc;
                }
            }
        }
        float nearest_inf_u = b.mode_ctx.nearest_infected_dist_u;
        bool have_nearest_inf_pos = false;
        Vec3f nearest_inf_pos{};
        if (!is_infected_hunter && belief_ && ctx >= 0) {
            for (int j = 0; j < static_cast<int>(kMaxBots); ++j) {
                if (j == bot_ent) continue;
                const auto& jb = bots_[static_cast<std::size_t>(j)];
                const bool is_inf_enemy = jb.mode_ctx.is_infected || (jb.team == kTeamAxis) ||
                    (jb.active && jb.alive && jb.team != kTeamNone && jb.team != in.team);
                if (!is_inf_enemy) continue;
                const auto sq = belief_->last_sighting(ctx, j);
                if (!sq.ok || in.now_ms < sq.seen_ms || (in.now_ms - sq.seen_ms) > 1500) continue;
                const Vec3f ip{sq.feet.x, sq.feet.y, sq.feet.z};
                const float d = std::sqrt(detail::dist3d_sq(in.origin, ip));
                if (d < nearest_inf_u) {
                    nearest_inf_u = d;
                    nearest_inf_pos = ip;
                    have_nearest_inf_pos = true;
                }
            }
        }
        int32_t settled_rank = -1;
        if (!is_infected_hunter && mz < Z) {
            int32_t rnk = 0;
            for (int j = 0; j < bot_ent && j < static_cast<int>(kMaxBots); ++j) {
                const auto& jb = bots_[static_cast<std::size_t>(j)];
                if (!jb.active || !jb.alive || jb.team != in.team) continue;
                if (jb.team == kTeamAxis || jb.mode_ctx.is_infected) continue;
                if (jb.my_zone == mz) ++rnk;
            }
            settled_rank = rnk;
        }
        const bool infect_started_now = b.mode_ctx.infect_started || is_infected_hunter;
        botmode::InfectedInput iin{};
        iin.enabled = true;
        iin.phase = !infect_started_now ? botmode::INFECT_PRE_DRAFT
                  : (b.mode_ctx.infect_final_uav ? botmode::INFECT_LAST_MAN_UAV : botmode::INFECT_MAIN_SIEGE);
        iin.is_infected = is_infected_hunter;
        iin.archetype_id = static_cast<uint8_t>(b.prof.archetype);
        iin.skill = msk;
        iin.nearest_infected_dist_u = nearest_inf_u;
#ifdef BRAIN_MUTANT_W1_INFECT_IGNORES_WALK_DEG
        iin.has_safe_ground_retreat = b.mode_ctx.has_safe_ground_retreat;
#else
        iin.has_safe_ground_retreat = b.mode_ctx.has_safe_ground_retreat && (walk_deg_[mz] >= 2u);
#endif
        iin.preset_has_mine = (b.prof.equip_mask & kEquipMine) != 0u;
        iin.fortresses = forts.data();
        iin.fortress_count = n_forts;
        iin.bot_slot = static_cast<uint8_t>(bot_ent >= 0 ? bot_ent : 0);
        iin.my_zone = mz;
        iin.settled_zone_rank = settled_rank;
        const auto iout = botmode::eval_infected(iin);
        b.last_infected = iout;

        if ((iout.action == botmode::INFECT_DRAFT_RALLY || iout.action == botmode::INFECT_SURVIVOR_FORTRESS_HOLD) &&
            iout.fortress_zone < Z) {
            const auto* fz = graph_->zone(iout.fortress_zone);
            // Spread defenders >= 120 u apart across distinct cover_pos/overlook/center/perimeter
            // spots validated with floor_project_ & !capsule_hits_hazard(pos, 48, 70), using 88 u arrival radius!
            Vec3f spread_pts[12]{};
            size_t n_pts = 0u;
            auto try_add_pt = [&](const Vec3f& raw) noexcept {
                if (n_pts >= 12u) return;
                Vec3f valid_pt = raw;
                if (floor_project_ != nullptr) {
                    if (!floor_project_(raw, valid_pt, floor_project_user_)) return;
                }
                if (graph_->capsule_hits_hazard(
                        botnav::btz::Vec3f{valid_pt.x, valid_pt.y, valid_pt.z}, 48.0f, 70.0f)) {
                    return;
                }
                for (size_t pi = 0u; pi < n_pts; ++pi) {
                    if (detail::dist2d_sq(spread_pts[pi], valid_pt) < 100.0f * 100.0f) return;
                }
                spread_pts[n_pts++] = valid_pt;
            };
            for (uint32_t ci = 0u; ci < fz->cover_count && ci < 2u; ++ci) {
                try_add_pt(Vec3f{fz->cover_pos[ci][0], fz->cover_pos[ci][1], fz->cover_pos[ci][2]});
            }
            if ((fz->flags & botnav::btz::kZoneFlagHasOverlook) != 0u) {
                try_add_pt(Vec3f{fz->overlook[0], fz->overlook[1], fz->overlook[2]});
            }
            const Vec3f fctr{fz->center[0], fz->center[1], fz->center[2]};
            try_add_pt(fctr);
            const float bx_lo = std::min(fctr.x, fz->bounds_min[0] + 24.0f);
            const float bx_hi = std::max(fctr.x, fz->bounds_max[0] - 24.0f);
            const float by_lo = std::min(fctr.y, fz->bounds_min[1] + 24.0f);
            const float by_hi = std::max(fctr.y, fz->bounds_max[1] - 24.0f);
            const auto fex = graph_->exit_slice(iout.fortress_zone);
            for (std::size_t ei = 0u; ei < fex.second && n_pts < 12u; ++ei) {
                if (fex.first[ei].link_kind != botnav::btz::kLinkWalk) continue;
                const float dx = fex.first[ei].center[0] - fctr.x;
                const float dy = fex.first[ei].center[1] - fctr.y;
                const float len = std::sqrt(dx * dx + dy * dy);
                if (len > 40.0f) {
                    const float ux = dx / len, uy = dy / len;
                    const float step = std::min(140.0f, len * 0.65f);
                    Vec3f p_fwd{
                        detail::clampf(fctr.x + ux * step, bx_lo, bx_hi),
                        detail::clampf(fctr.y + uy * step, by_lo, by_hi),
                        fctr.z};
                    try_add_pt(p_fwd);
                    Vec3f p_lat1{
                        detail::clampf(fctr.x - uy * 130.0f, bx_lo, bx_hi),
                        detail::clampf(fctr.y + ux * 130.0f, by_lo, by_hi),
                        fctr.z};
                    try_add_pt(p_lat1);
                    Vec3f p_lat2{
                        detail::clampf(fctr.x + uy * 130.0f, bx_lo, bx_hi),
                        detail::clampf(fctr.y - ux * 130.0f, by_lo, by_hi),
                        fctr.z};
                    try_add_pt(p_lat2);
                }
            }
            Vec3f chosen_pos = fctr;
            if (n_pts > 0u) {
                constexpr float kMinSpreadSq = 120.0f * 120.0f;
                const bool avoid_blocked_spot =
                    (b.infect_spot_rot > 0u) && b.last_decision.valid &&
                    (b.last_decision.target_zone == iout.fortress_zone);
                const size_t start_idx =
                    (static_cast<size_t>(bot_ent >= 0 ? bot_ent : 0) + static_cast<size_t>(b.infect_spot_rot)) % n_pts;
                bool found_spaced = false;
                float best_min_d2 = -1.0f;
                for (size_t off = 0u; off < n_pts; ++off) {
                    const Vec3f& cand_pt = spread_pts[(start_idx + off) % n_pts];
                    float min_mate_d2 = 1e12f;
                    if (avoid_blocked_spot) {
                        const float prev_d2 = detail::dist2d_sq(cand_pt, b.last_decision.goal_pos);
                        if (prev_d2 < min_mate_d2) min_mate_d2 = prev_d2;
                    }
                    for (int j = 0; j < static_cast<int>(kMaxBots); ++j) {
                        if (j == bot_ent) continue;
                        const auto& jb = bots_[static_cast<std::size_t>(j)];
                        if (!jb.active || !jb.alive || jb.team != in.team) continue;
                        if (jb.team == kTeamAxis || jb.mode_ctx.is_infected) continue;
                        const bool mate_in_fort = (jb.my_zone == iout.fortress_zone) ||
                            (jb.last_decision.valid && jb.last_decision.target_zone == iout.fortress_zone);
                        if (!mate_in_fort) continue;
                        const Vec3f mpos = (jb.my_zone == iout.fortress_zone) ? jb.origin : jb.last_decision.goal_pos;
                        const float md2 = detail::dist2d_sq(cand_pt, mpos);
                        if (md2 < min_mate_d2) min_mate_d2 = md2;
                    }
                    if (min_mate_d2 >= kMinSpreadSq) {
                        chosen_pos = cand_pt;
                        found_spaced = true;
                        break;
                    }
                    if (min_mate_d2 > best_min_d2) {
                        best_min_d2 = min_mate_d2;
                        chosen_pos = cand_pt;
                    }
                }
                (void)found_spaced;
            }
            out_c = InfectCandOut{};
            out_c.intent = INTENT_OBJECTIVE;
            out_c.zone_id = iout.fortress_zone;
            out_c.pos = chosen_pos;
            out_c.radius = 88.0f;
            out_c.score = 90.0f;
            out_c.hard_floor = true;
            out_c.pace = (iout.action == botmode::INFECT_DRAFT_RALLY) ? 1 : 2;
            out_c.stance = (iout.action == botmode::INFECT_SURVIVOR_FORTRESS_HOLD) ? 1 : 0;
            out_c.hold_on_arrival = (iout.action == botmode::INFECT_SURVIVOR_FORTRESS_HOLD);
            out_c.urgent_interrupt = mode_wakeup_urgent;
            out_c.is_active = (iout.action == botmode::INFECT_DRAFT_RALLY);
            if (fex.second > 0u) {
                const size_t look_ex = static_cast<size_t>(bot_ent >= 0 ? bot_ent : 0) % fex.second;
                out_c.has_look = true;
                out_c.look_pt = Vec3f{fex.first[look_ex].center[0], fex.first[look_ex].center[1],
                                      fex.first[look_ex].center[2] + 48.0f};
            }
            return true;
        }
        if (iout.action == botmode::INFECT_SURVIVOR_KITE_BACKPEDAL) {
            const auto kex = graph_->exit_slice(mz);
            uint8_t best_kz = kNoZone;
            float best_ksc = -1e9f;
            const float cur_inf_d2 = have_nearest_inf_pos ? detail::dist2d_sq(in.origin, nearest_inf_pos) : 0.0f;
            for (std::size_t ei = 0u; ei < kex.second; ++ei) {
                if (kex.first[ei].link_kind != botnav::btz::kLinkWalk) continue;
                const uint8_t nz = kex.first[ei].to_zone;
                if (nz >= Z || nz == mz || is_bad_zone(b, nz, in.now_ms)) continue;
                const auto* nzd = graph_->zone(nz);
                const Vec3f npt{nzd->center[0], nzd->center[1], nzd->center[2]};
                if (graph_->capsule_hits_hazard(botnav::btz::Vec3f{npt.x, npt.y, npt.z}, 96.0f, 70.0f)) continue;
                float ksc = 0.0f;
                if (have_nearest_inf_pos) {
                    const float nd2 = detail::dist2d_sq(npt, nearest_inf_pos);
                    if (nd2 <= cur_inf_d2) continue;
                    ksc = std::sqrt(nd2) * 0.01f;
                }
                if (ctx >= 0) {
                    ksc -= 3.0f * belief_->expected_enemies(ctx, nz);
                }
                if (ksc > best_ksc) {
                    best_ksc = ksc;
                    best_kz = nz;
                }
            }
            out_c = InfectCandOut{};
            out_c.intent = INTENT_OBJECTIVE;
            out_c.score = 96.0f;
            out_c.hard_floor = true;
            if (best_kz < Z) {
                const auto* kzd = graph_->zone(best_kz);
                out_c.zone_id = best_kz;
                out_c.pos = Vec3f{kzd->center[0], kzd->center[1], kzd->center[2]};
                out_c.radius = 64.0f;
                out_c.pace = 1;
                out_c.stance = 0;
                out_c.urgent_interrupt = true;
                out_c.is_active = true;
            } else {
                out_c.zone_id = mz;
                out_c.pos = in.origin;
                out_c.radius = 32.0f;
                out_c.pace = 2;
                out_c.is_active = false;
            }
            return true;
        }
        if (iout.action == botmode::INFECT_SURVIVOR_STAND_FIGHT) {
            out_c = InfectCandOut{};
            out_c.intent = INTENT_OBJECTIVE;
            out_c.zone_id = mz;
            out_c.pos = in.origin;
            out_c.radius = 32.0f;
            out_c.score = 96.0f;
            out_c.hard_floor = true;
            out_c.pace = 2;
            out_c.is_active = false;
            return true;
        }
        if (iout.action == botmode::INFECT_HORDE_LMS_SWARM && infect_hotspot_z < Z) {
            const auto* hzd = graph_->zone(infect_hotspot_z);
            out_c = InfectCandOut{};
            out_c.intent = INTENT_BELIEF_HUNT;
            out_c.zone_id = infect_hotspot_z;
            out_c.pos = Vec3f{hzd->center[0], hzd->center[1], hzd->center[2]};
            out_c.radius = 56.0f;
            out_c.stance = 0;
            out_c.pace = 1;
            out_c.score = 94.0f;
            out_c.hard_floor = true;
            out_c.urgent_interrupt = (!b.last_decision.valid || b.last_decision.target_zone != infect_hotspot_z);
            out_c.is_active = true;
            return true;
        }
        return false;
    }

    // Evaluate Domination 2-cap strategy with bot-only home-flag distance ranking.
#if defined(_MSC_VER)
    __declspec(noinline)
#endif
    void eval_dom_strategy(int bot_ent, BotState& b, const BotBrainIn& in, uint8_t mz, int ctx, uint32_t Z,
                           const botmode::SkillProfile& msk, const botmode::TempoOut& mode_tempo,
                           const botmode::HumanContext& human_ctx,
                           std::array<int32_t, 3>& dom_flag_slots, int& dom_flag_count,
                           uint8_t& dom_home_dist_rank, botmode::DomOut& dom_out) const noexcept {
        botmode::DomInput din{};
        din.enabled = true;
        din.bot_team = in.team;
        din.archetype_id = static_cast<uint8_t>(b.prof.archetype);
        din.skill = msk;
        din.tempo = mode_tempo;
        din.chemistry = static_cast<botmode::LobbyChemistry>(chemistry_);
        din.human = human_ctx;
        din.greedy_roll_01 = static_cast<float>(((match_seed_ ^ (static_cast<uint64_t>(bot_ent + 1) * 2654435761ull) ^
                                                  static_cast<uint64_t>(in.now_ms / 10000)) & 0xFFu)) / 255.0f;
        int dom_owned = 0;
        int dom_home_idx = -1;
        uint16_t dom_home_wd = kWalkUnreachable;
        for (uint32_t j = 0; j < obj_count_ && dom_flag_count < 3; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind != OBJ_CAPTURE_ZONE) continue;
            const uint8_t oz = (ob.zone_id < Z) ? ob.zone_id : mz;
            dom_flag_slots[static_cast<std::size_t>(dom_flag_count)] = static_cast<int32_t>(j);
            auto& fl = din.flags[static_cast<std::size_t>(dom_flag_count)];
            fl.zone = oz;
            fl.owner_team = ob.owner_team;
            fl.walk_ds = graph_->walk_time_ds(mz, oz);
            fl.contested = (ob.obj_flags & kObjFlagContested) != 0u;
            fl.in_killbox = (ctx >= 0 && oz < Z && belief_->killbox_at(ctx, oz) >= 2.0f);
            if (ob.owner_team == in.team && in.team != kTeamNone) {
                ++dom_owned;
            } else if (dom_home_idx < 0 || fl.walk_ds < dom_home_wd) {
                dom_home_idx = dom_flag_count;
                dom_home_wd = fl.walk_ds;
            }
            ++dom_flag_count;
        }
        uint8_t dom_bot_rank = 0u;
        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
            if (ai == bot_ent) continue;
            const auto& ao = bots_[static_cast<std::size_t>(ai)];
            if (!ao.active || !ao.alive || (in.team != kTeamNone && ao.team != in.team)) continue;
#ifndef BRAIN_MUTANT_DOM_RANK_COUNTS_HUMAN
            if (ao.buddy_meta.is_human) continue;
#endif
            if (ai < bot_ent) ++dom_bot_rank;
        }
        dom_home_dist_rank = dom_bot_rank;
        if (dom_owned == 0 && dom_home_idx >= 0 && dom_home_wd != kWalkUnreachable) {
            const auto& home_ob = objectives_[static_cast<std::size_t>(dom_flag_slots[static_cast<std::size_t>(dom_home_idx)])];
            const uint8_t dom_home_oz = din.flags[static_cast<std::size_t>(dom_home_idx)].zone;
            const float my_home_d2 = detail::dist2d_sq(in.origin, home_ob.pos);
            uint8_t dr = 0u;
            for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                if (ai == bot_ent) continue;
                const auto& ao = bots_[static_cast<std::size_t>(ai)];
                if (!ao.active || !ao.alive || (in.team != kTeamNone && ao.team != in.team)) continue;
#ifndef BRAIN_MUTANT_DOM_RANK_COUNTS_HUMAN
                if (ao.buddy_meta.is_human) continue;
#endif
                const uint16_t owd = (ao.my_zone < Z) ? graph_->walk_time_ds(ao.my_zone, dom_home_oz) : kWalkUnreachable;
                const float od2 = detail::dist2d_sq(ao.origin, home_ob.pos);
                if (owd < dom_home_wd ||
                    (owd == dom_home_wd && (od2 < my_home_d2 || (od2 == my_home_d2 && ai < bot_ent)))) {
                    ++dr;
                }
            }
            dom_home_dist_rank = dr;
        }
        din.team_rank = dom_home_dist_rank;
        if (dom_flag_count >= 2) {
            dom_out = botmode::eval_domination_2cap(din);
            b.last_dom = dom_out;
        }
    }

    // Count living teammates (including a friendly human) physically inside an objective's exact capture circle.
#if defined(_MSC_VER)
    __declspec(noinline)
#endif
    int count_capture_circle(int bot_ent, int team, const ObjectiveDescriptor& ob) const noexcept {
        if (team == kTeamNone) return 0;
        int phys_on = 0;
        const float cap_r = (ob.radius >= 16.0f) ? ob.radius : 64.0f;
        const float cap_r2 = cap_r * cap_r;
        bool human_slot_counted = false;
        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
            if (ai == bot_ent) continue;
            const auto& ao = bots_[static_cast<std::size_t>(ai)];
            if (!ao.active || !ao.alive || ao.team != team) continue;
            if (detail::dist2d_sq(ao.origin, ob.pos) <= cap_r2 &&
                std::fabs(ao.origin.z - ob.pos.z) <= 64.0f) {
                ++phys_on;
                if (ao.buddy_meta.is_human) human_slot_counted = true;
            }
        }
        const int tctx = detail::team_to_ctx(team);
        if (!human_slot_counted && tctx >= 0) {
            const auto& hc = human_ctx_[static_cast<std::size_t>(tctx)];
            if (hc.present && hc.alive && hc.same_team) {
                const Vec3f hp{hc.origin.x, hc.origin.y, hc.origin.z};
                if (detail::dist2d_sq(hp, ob.pos) <= cap_r2 &&
                    std::fabs(hp.z - ob.pos.z) <= 64.0f) {
                    ++phys_on;
                }
            }
        }
        return phys_on;
    }

    // Workstream 3 (bots_obj_tactics): Simultaneous-peel-safe count of living teammates (including a friendly human)
    // physically inside ob.radius (|dz| <= 64 u) who are still holding INTENT_OBJECTIVE on obj_slot and NOT peeling!
    int count_active_unpeeled_mates_on_obj(int bot_ent, int team, uint32_t obj_slot,
                                           const ObjectiveDescriptor& ob) const noexcept {
        if (team == kTeamNone) return 0;
        int active_anchors = 0;
        const float cap_r = (ob.radius >= 8.0f) ? ob.radius : 64.0f;
        const float cap_r2 = cap_r * cap_r;
        bool human_slot_counted = false;
        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
            if (ai == bot_ent) continue;
            const auto& ao = bots_[static_cast<std::size_t>(ai)];
            if (!ao.active || !ao.alive || ao.team != team) continue;
            if (detail::dist2d_sq(ao.origin, ob.pos) > cap_r2 ||
                std::fabs(ao.origin.z - ob.pos.z) > 64.0f) {
                continue;
            }
            if (ao.buddy_meta.is_human) {
                ++active_anchors;
                human_slot_counted = true;
                continue;
            }
            if (!ao.obj_peeling && ao.last_decision.valid &&
                ao.last_decision.intent == INTENT_OBJECTIVE &&
                ao.committed_obj_slot == static_cast<int16_t>(obj_slot)) {
                ++active_anchors;
            }
        }
        const int tctx = detail::team_to_ctx(team);
        if (!human_slot_counted && tctx >= 0) {
            const auto& hc = human_ctx_[static_cast<std::size_t>(tctx)];
            if (hc.present && hc.alive && hc.same_team) {
                const Vec3f hp{hc.origin.x, hc.origin.y, hc.origin.z};
                if (detail::dist2d_sq(hp, ob.pos) <= cap_r2 &&
                    std::fabs(hp.z - ob.pos.z) <= 64.0f) {
                    ++active_anchors;
                }
            }
        }
        return active_anchors;
    }

    // Workstream 1 (bots_obj_tactics): Trigger-safe in-zone cover & spread picker.
    // Enforces strict arrival-envelope invariant: dist2d(out_pos, ob.pos) + out_radius <= ob.radius - 12.0f
    // with out_radius in [18.0f, 44.0f], same-zone + unobstructed floor/LOS chord wall guard, Priority 1 cover
    // (.btc1 LowCoverSpot / OffAngleSpot / .btz cover_pos) before Priority 2 angular spread fallback.
    void pick_capture_zone_spot(int bot_ent, BotState& b, const BotBrainIn& in, uint32_t obj_slot,
                                const ObjectiveDescriptor& ob, uint8_t oz, int ctx, int cap_rank,
                                Vec3f& out_pos, float& out_radius, bool& out_has_cover) const noexcept {
        const float ob_r = (ob.radius >= 8.0f) ? ob.radius : 64.0f;
        const float min_mate_sep = (mode_id_ == botmode::MODE_GRND) ? 96.0f : 64.0f;
        const float min_mate_sep2 = min_mate_sep * min_mate_sep;
        const float max_off = ob_r - 30.0f;
        out_pos = ob.pos;
        out_has_cover = false;

        auto finalize_envelope = [&](Vec3f& p, float& r) noexcept {
            const float d_off = std::sqrt(detail::dist2d_sq(p, ob.pos));
            const float avail = ob_r - 12.0f - d_off;
            if (avail < 18.0f) {
                p = ob.pos;
                r = detail::clampf(ob_r - 12.0f, 18.0f, 44.0f);
            } else {
                r = detail::clampf(avail, 18.0f, 44.0f);
            }
        };

        if (!graph_ || !graph_->loaded() || oz >= graph_->zone_count() || ob_r < 48.0f || max_off <= 0.0f) {
            finalize_envelope(out_pos, out_radius);
            return;
        }

        // Resolve LOS callback if any sight callback is wired (retreat_line_ / hold_line_ / sky_line_ / sky_shadow_line_)
        ShotLineFn chord_fn = retreat_line_ ? retreat_line_
                            : (hold_line_ ? hold_line_
                            : (sky_line_ ? sky_line_ : sky_shadow_line_));
        void* chord_user = retreat_line_ ? retreat_user_
                         : (hold_line_ ? hold_user_
                         : (sky_line_ ? sky_user_ : sky_shadow_user_));

        auto spot_valid = [&](const Vec3f& raw, Vec3f& valid_pt) noexcept -> bool {
            valid_pt = raw;
            if (floor_project_ != nullptr) {
                if (!floor_project_(raw, valid_pt, floor_project_user_)) return false;
            }
            if (std::fabs(valid_pt.z - ob.pos.z) > 48.0f) return false;
            const float d2 = detail::dist2d_sq(valid_pt, ob.pos);
            if (d2 > max_off * max_off) return false;
            if (graph_->capsule_hits_hazard(botnav::btz::Vec3f{valid_pt.x, valid_pt.y, valid_pt.z}, 15.0f, 70.0f)) return false;
            if (zone_of_pos_fn_ != nullptr) {
                if (zone_of_pos_fn_(valid_pt, zone_of_pos_user_) != oz) return false;
            }
            // Floor chord guard (t=0.35, 0.65) + LOS chord guard: prevents projecting through a wall behind a
            // wall-backed HQ radio or across a solid interior partition!
            if (d2 > 24.0f * 24.0f) {
                if (floor_project_ != nullptr) {
                    const float ts[2] = {0.35f, 0.65f};
                    for (float t : ts) {
                        const Vec3f mid{
                            ob.pos.x + (valid_pt.x - ob.pos.x) * t,
                            ob.pos.y + (valid_pt.y - ob.pos.y) * t,
                            ob.pos.z + (valid_pt.z - ob.pos.z) * t};
                        Vec3f mp{};
                        if (!floor_project_(mid, mp, floor_project_user_)) return false;
                        if (std::fabs(mp.z - ob.pos.z) > 40.0f) return false;
                        if (zone_of_pos_fn_ != nullptr && zone_of_pos_fn_(mp, zone_of_pos_user_) != oz) return false;
                    }
                }
                if (chord_fn != nullptr) {
                    const Vec3f a{ob.pos.x, ob.pos.y, ob.pos.z + 36.0f};
                    const Vec3f bpt{valid_pt.x, valid_pt.y, valid_pt.z + 36.0f};
                    if (chord_fn(a, bpt, chord_user) != ShotLine::Open) return false;
                }
            }
            return true;
        };

        auto is_crowded = [&](const Vec3f& pt, float sep2) noexcept -> bool {
            if (in.team == kTeamNone) return false;
            for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                if (ai == bot_ent) continue;
                const auto& ao = bots_[static_cast<std::size_t>(ai)];
                if (!ao.active || !ao.alive || ao.team != in.team) continue;
                if (detail::dist2d_sq(ao.origin, pt) < sep2 && std::fabs(ao.origin.z - pt.z) <= 64.0f) {
                    return true;
                }
                if (ao.last_decision.valid && ao.last_decision.intent == INTENT_OBJECTIVE &&
                    ao.committed_obj_slot == static_cast<int16_t>(obj_slot) &&
                    detail::dist2d_sq(ao.last_decision.goal_pos, pt) < sep2 &&
                    std::fabs(ao.last_decision.goal_pos.z - pt.z) <= 64.0f) {
                    return true;
                }
            }
            return false;
        };

        // Keep existing valid in-zone cover spot (NO blind 8-14 s sprint timer!):
        // shift only on recent damage, <64 u crowding, objective move, bad path, or uncovered open-ground spot.
        const bool took_recent_dmg =
            (b.last_damage_ms > 0 && in.now_ms >= b.last_damage_ms &&
             (in.now_ms - b.last_damage_ms) <= 1500 && b.obj_spot_last_shift_ms < b.last_damage_ms);
        if (b.obj_spot_valid && b.obj_spot_slot == static_cast<int16_t>(obj_slot) &&
            b.obj_spot_zone == oz && !in.corridor_bad_path && !took_recent_dmg) {
            Vec3f keep_pt{};
            const float keep_sep2 = b.obj_spot_has_cover ? (48.0f * 48.0f) : (64.0f * 64.0f);
            if (spot_valid(b.obj_spot_pos, keep_pt) && !is_crowded(keep_pt, keep_sep2)) {
                out_pos = keep_pt;
                out_has_cover = b.obj_spot_has_cover;
                finalize_envelope(out_pos, out_radius);
                return;
            }
        }

        // Honest threat direction (for preferring cover that blocks the frontline/enemy approach)
        Vec3f threat_pt = ob.pos;
        bool has_threat_dir = false;
        {
            const int tctx = detail::team_to_ctx(in.team);
            if (tctx >= 0 && frontline_dir_valid_[static_cast<std::size_t>(tctx)]) {
                const float fx = frontline_dir_xy_[static_cast<std::size_t>(tctx)].x;
                const float fy = frontline_dir_xy_[static_cast<std::size_t>(tctx)].y;
                if (fx * fx + fy * fy > 0.01f) {
                    threat_pt = Vec3f{ob.pos.x + fx * 300.0f, ob.pos.y + fy * 300.0f, ob.pos.z};
                    has_threat_dir = true;
                }
            }
            if (!has_threat_dir && ctx >= 0 && belief_) {
                const auto exs = graph_->exit_slice(oz);
                float best_ev = -1.0f;
                for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                    const auto& ex = exs.first[ei];
                    if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= graph_->zone_count()) continue;
                    const float ev = belief_->expected_enemies(ctx, ex.to_zone);
                    if (ev > best_ev) {
                        best_ev = ev;
                        threat_pt = Vec3f{ex.center[0], ex.center[1], ex.center[2]};
                        has_threat_dir = true;
                    }
                }
            }
        }

        // Priority 1: Verified cover inside ob.radius - 30.0f (.btc1 LowCoverSpot, OffAngleSpot, .btz cover_pos)
        bool found_cover = false;
        float best_cov_sc = -1e9f;
        Vec3f best_cov_pt = ob.pos;
        auto consider_cover = [&](const Vec3f& raw, float bonus) noexcept {
            Vec3f vp{};
            if (!spot_valid(raw, vp)) return;
            const bool cr = is_crowded(vp, min_mate_sep2);
            const float d_ob = std::sqrt(detail::dist2d_sq(vp, ob.pos));
            const float spread_b = (mode_id_ == botmode::MODE_GRND) ? (d_ob * 0.015f) : (d_ob * 0.008f);
            const uint32_t h = static_cast<uint32_t>(bot_ent * 131 + cap_rank * 53 + static_cast<int>(vp.x) * 7) & 0xFFu;
            const float jitter = static_cast<float>(h) * 0.004f;
            const float sc = (cr ? -15.0f : 10.0f) + bonus + spread_b + jitter;
            if (!found_cover || sc > best_cov_sc) {
                found_cover = true;
                best_cov_sc = sc;
                best_cov_pt = vp;
            }
        };

        const auto* btc1 = belief_ ? belief_->btc1() : nullptr;
        if (btc1 && btc1->loaded()) {
            const std::size_t n_lc = btc1->zone_low_cover_count(static_cast<uint16_t>(oz));
            const auto* lcs = btc1->zone_low_cover_data(static_cast<uint16_t>(oz));
            for (std::size_t i = 0u; i < n_lc; ++i) {
                const auto& lc = lcs[i];
                float bonus = 4.0f;
                if (has_threat_dir) {
                    const uint8_t sec = botbtc1::dir_sector_8(
                        botbtc1::Vec3f{lc.pos.x, lc.pos.y, lc.pos.z},
                        botbtc1::Vec3f{threat_pt.x, threat_pt.y, threat_pt.z});
                    const uint8_t bit = static_cast<uint8_t>(1u << sec);
                    if ((lc.cover_mask_8 & bit) != 0u && (lc.shoot_mask_8 & bit) != 0u) bonus += 6.0f;
                    else if ((lc.cover_mask_8 & bit) != 0u) bonus += 2.5f;
                }
                if ((lc.flags & botbtc1::kLowFlagExplosiveHazard) != 0u) bonus -= 4.0f;
                consider_cover(Vec3f{lc.pos.x, lc.pos.y, lc.pos.z}, bonus);
            }
            const std::size_t n_oa = btc1->zone_off_angle_count(static_cast<uint16_t>(oz));
            const auto* oas = btc1->zone_off_angle_data(static_cast<uint16_t>(oz));
            for (std::size_t i = 0u; i < n_oa; ++i) {
                const auto& oa = oas[i];
                consider_cover(Vec3f{oa.pos.x, oa.pos.y, oa.pos.z}, 3.0f + static_cast<float>(oa.score_u8) * 0.01f);
            }
        }
        const auto* zd = graph_->zone(oz);
        if (zd) {
            for (uint32_t ci = 0u; ci < zd->cover_count && ci < 2u; ++ci) {
                consider_cover(Vec3f{zd->cover_pos[ci][0], zd->cover_pos[ci][1], zd->cover_pos[ci][2]}, 2.0f);
            }
        }

        if (found_cover && best_cov_sc > 0.0f) {
            out_pos = best_cov_pt;
            out_has_cover = true;
            finalize_envelope(out_pos, out_radius);
            b.obj_spot_valid = true;
            b.obj_spot_has_cover = true;
            b.obj_spot_pos = out_pos;
            b.obj_spot_slot = static_cast<int16_t>(obj_slot);
            b.obj_spot_zone = oz;
            if (took_recent_dmg) b.obj_spot_last_shift_ms = in.now_ms;
            return;
        }

        // Priority 2: Floor-projected angular spread fallback (dist2d <= min(frac*ob_r, ob_r - 30.0f))
        const uint32_t seed_idx = static_cast<uint32_t>(
            (cap_rank >= 0 ? cap_rank : 0) * 3 + bot_ent + static_cast<int>(obj_slot) * 5 +
            static_cast<int>(b.spawn_seq) + (took_recent_dmg ? 2 : 0));
        const float frac = (mode_id_ == botmode::MODE_GRND)
            ? (0.42f + 0.13f * static_cast<float>((seed_idx & 3u)) * 0.333f)
            : (0.35f + 0.15f * static_cast<float>((seed_idx & 3u)) * 0.333f);
        const float target_r = std::min(ob_r * frac, max_off);
        bool found_ang = false;
        float best_ang_sc = -1e9f;
        Vec3f best_ang_pt = ob.pos;
        constexpr float kTwoPi = 6.283185307f;
        for (uint32_t k = 0u; k < 8u; ++k) {
            const float ang = kTwoPi * static_cast<float>((seed_idx + k) & 7u) * 0.125f;
            const Vec3f cand{
                ob.pos.x + std::cos(ang) * target_r,
                ob.pos.y + std::sin(ang) * target_r,
                ob.pos.z};
            Vec3f vp{};
            if (!spot_valid(cand, vp)) continue;
            const bool cr = is_crowded(vp, min_mate_sep2);
            const float sc = (cr ? -10.0f : 10.0f) - static_cast<float>(k) * 0.25f;
            if (!found_ang || sc > best_ang_sc) {
                found_ang = true;
                best_ang_sc = sc;
                best_ang_pt = vp;
            }
        }
        if (found_ang) {
            out_pos = best_ang_pt;
            out_has_cover = false;
        } else if (found_cover) {
            out_pos = best_cov_pt;
            out_has_cover = true;
        } else {
            out_pos = ob.pos;
            out_has_cover = false;
        }
        finalize_envelope(out_pos, out_radius);
        b.obj_spot_valid = true;
        b.obj_spot_has_cover = out_has_cover;
        b.obj_spot_pos = out_pos;
        b.obj_spot_slot = static_cast<int16_t>(obj_slot);
        b.obj_spot_zone = oz;
        if (took_recent_dmg) b.obj_spot_last_shift_ms = in.now_ms;
    }

    // Workstream 1/2: Seed an initial >= 260 u look point along the primary real approach exit (or frontline)
    // so AmbushProneTable has a valid watch vector on tick 1 without needing any per-tick traces.
    bool pick_capture_zone_initial_look(uint8_t oz, int team, int ctx, const Vec3f& from_pos,
                                        Vec3f& out_look) const noexcept {
        if (!graph_ || !graph_->loaded() || oz >= graph_->zone_count()) return false;
        const auto exs = graph_->exit_slice(oz);
        float best_sc = -1e9f;
        bool found = false;
        Vec3f best_dir{1.0f, 0.0f, 0.0f};
        float flx = 0.0f, fly = 0.0f;
        const bool has_fl = frontline_dir_xy(team, flx, fly);
        for (int pass = 0; pass < 2 && !found; ++pass) {
            for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                const auto& ex = exs.first[ei];
                if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= graph_->zone_count()) continue;
                if (pass == 0 && (ex.flags & (botnav::btz::kExitFlagVoronoiCut | botnav::btz::kExitFlagVisCut)) != 0u) {
                    continue;
                }
                const float dx = ex.center[0] - from_pos.x;
                const float dy = ex.center[1] - from_pos.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < 16.0f) continue;
                const float inv = 1.0f / std::sqrt(d2);
                const float ux = dx * inv, uy = dy * inv;
                const float ev = (ctx >= 0 && belief_) ? belief_->expected_enemies(ctx, ex.to_zone) : 0.0f;
                const float fl_dot = has_fl ? (ux * flx + uy * fly) : 0.0f;
                const float sc = ev * 2.0f + 0.35f * fl_dot + 0.001f * std::sqrt(d2);
                if (!found || sc > best_sc) {
                    found = true;
                    best_sc = sc;
                    best_dir = Vec3f{ux, uy, 0.0f};
                }
            }
        }
        if (!found && has_fl && (flx * flx + fly * fly > 0.01f)) {
            const float inv = 1.0f / std::sqrt(flx * flx + fly * fly);
            best_dir = Vec3f{flx * inv, fly * inv, 0.0f};
            found = true;
        }
        if (!found) return false;
        out_look = Vec3f{
            from_pos.x + best_dir.x * 280.0f,
            from_pos.y + best_dir.y * 280.0f,
            from_pos.z + 48.0f};
        return true;
    }

    // Count living teammates physically inside a Domination flag's capture circle.
#if defined(_MSC_VER)
    __declspec(noinline)
#endif
    int count_dom_capture_circle(int bot_ent, int team, const ObjectiveDescriptor& ob) const noexcept {
        if (team == kTeamNone) return 0;
        int phys_on = 0;
        const float cap_r = std::max(ob.radius, 96.0f);
        const float cap_r2 = cap_r * cap_r;
        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
            if (ai == bot_ent) continue;
            const auto& ao = bots_[static_cast<std::size_t>(ai)];
            if (!ao.active || !ao.alive || ao.team != team) continue;
            if (detail::dist2d_sq(ao.origin, ob.pos) <= cap_r2 &&
                std::fabs(ao.origin.z - ob.pos.z) <= 72.0f) {
                ++phys_on;
            }
        }
        return phys_on;
    }

    // Apply Domination priority floors and home-flag capture duty inside the objective loop.
#if defined(_MSC_VER)
    __declspec(noinline)
#endif
    void apply_dom_capture_score(int bot_ent, int team, const ObjectiveDescriptor& ob, int dom_fi,
                                 const botmode::DomOut& dom_out, bool ours, bool contested, bool boyc,
                                 bool is_dom_home_capper, bool is_holdout, bool dom_critical_retreat,
                                 bool dom_heavy_air_outdoors, int eff_team_on,
                                 float& base, float& radius,
                                 bool& dom_home_cap_duty, bool& dom_neutral_target_duty) const noexcept {
        (void)bot_ent;
        (void)team;
        if (dom_fi < 0) return;
        if (dom_out.action == botmode::DOM_DEFEND_OWNED_TWO && !ours) {
            base += 55.0f * dom_out.third_cap_penalty;
        } else if (dom_fi == dom_out.target_flag_idx) {
#ifdef BRAIN_MUTANT_DOM_NO_DIST_FLOOR
            base += 26.0f;
            (void)ob;
            (void)contested;
            (void)boyc;
            (void)is_dom_home_capper;
            (void)is_holdout;
            (void)dom_critical_retreat;
            (void)dom_heavy_air_outdoors;
            (void)eff_team_on;
            (void)radius;
            (void)dom_home_cap_duty;
            (void)dom_neutral_target_duty;
#else
            const bool not_full = (eff_team_on < static_cast<int>(ob.max_atk));
            if (is_dom_home_capper && not_full && !boyc) {
                if (!dom_critical_retreat && !dom_heavy_air_outdoors) {
                    base = std::max(base + 26.0f, 92.0f);
                    if (!contested && base > 93.5f) base = 93.5f;
                    radius = std::min(radius, 64.0f);
                    dom_home_cap_duty = true;
                } else {
                    base += 26.0f;
                    if (dom_critical_retreat && base > 88.5f) base = 88.5f;
                }
            } else if (!is_holdout &&
                       (dom_out.action == botmode::DOM_CONTEST_SECOND_FLAG ||
                        dom_out.action == botmode::DOM_BACKCAP_TRAP_BREAK ||
                        dom_out.action == botmode::DOM_PUSH_THIRD_FLAG ||
                        dom_out.action == botmode::DOM_CAP_NEAREST_UNOWNED) &&
                       not_full && !boyc) {
                const float floor_v = (ob.owner_team == kTeamNone) ? 88.0f : 84.0f;
                base = std::max(base + 26.0f, floor_v);
                if (!contested && base > 91.0f) base = 91.0f;
                if (dom_critical_retreat && base > 88.5f) base = 88.5f;
                if (ob.owner_team == kTeamNone && !dom_critical_retreat && !dom_heavy_air_outdoors) {
                    dom_neutral_target_duty = true;
                }
            } else {
                base += 26.0f;
                if (dom_critical_retreat && base > 88.5f) base = 88.5f;
            }
#endif
        }
    }

    // Apply situational CTF dropped-flag return, free adjacent enemy CTF flag grab,
    // Team Defender foot-flag touch, and critical-retreat Softmax clamp inside OBJ_COLLECT_ITEM.
#if defined(_MSC_VER)
    __declspec(noinline)
#endif
    void apply_ctf_tdef_flag_priority(int bot_ent, const BotState& b, const BotBrainIn& in,
                                      uint8_t mz, uint8_t oz, uint16_t wd, uint32_t obj_slot,
                                      const ObjectiveDescriptor& ob, uint32_t Z, int tctx,
                                      bool deny, bool is_bot_carrier,
                                      bool own_flag_dropped_clutch_nearby, bool sd_shelter_pushed,
                                      float raw_base, float hunger_mult,
                                      float& score, bool& hard_floor, bool& urgent_interrupt,
                                      bool& route_clock_urgent, int32_t& pace) const noexcept {
        const float my_d2 = detail::dist2d_sq(in.origin, ob.pos);
        const float flag_dist_u = std::sqrt(my_d2);
        const float flag_dz_u = std::fabs(in.origin.z - ob.pos.z);
        const bool same_floor_1step = (flag_dist_u <= 150.0f && flag_dz_u <= 72.0f && wd <= 12u);

        uint64_t carrier_mask = 0ull;
        for (uint32_t cj = 0u; cj < obj_count_; ++cj) {
            const auto& cob = objectives_[cj];
            if (cob.kind == OBJ_ESCORT_CARRIER && cob.carrier_ent >= 0 &&
                cob.carrier_ent < static_cast<int>(kMaxBots)) {
                carrier_mask |= (1ull << static_cast<uint32_t>(cob.carrier_ent));
            }
        }

        int closer_bot_allies = 0;
        if (in.team != kTeamNone) {
            for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                if (ai == bot_ent) continue;
                if ((carrier_mask & (1ull << static_cast<uint32_t>(ai))) != 0ull) continue;
                const auto& ao = bots_[static_cast<std::size_t>(ai)];
                if (!ao.active || !ao.alive || ao.buddy_meta.is_human || ao.team != in.team || ao.my_zone >= Z) {
                    continue;
                }
                if (ao.last_decision.valid &&
                    (ao.last_decision.intent == INTENT_COVER_RETREAT ||
                     ao.last_decision.intent == INTENT_STREAK_SHELTER)) {
                    continue;
                }
                const uint16_t owd = graph_->walk_time_ds(ao.my_zone, oz);
                if (owd == kWalkUnreachable) continue;
                const float od2 = detail::dist2d_sq(ao.origin, ob.pos);
                if (owd < wd || (owd == wd && (od2 < my_d2 || (od2 == my_d2 && ai < bot_ent)))) {
                    ++closer_bot_allies;
                }
            }
        }

        const bool ctf_critical_retreat = (in.health <= 40 && b.pressure >= 65.0f);
        const bool ctf_heavy_air_outdoors =
            sd_shelter_pushed &&
            (graph_->zone(mz)->sky_exposure > kSkyCoverMaxExposure ||
             graph_->zone(oz)->sky_exposure > kSkyCoverMaxExposure);
        const bool safety_allows_clutch = same_floor_1step || (!ctf_critical_retreat && !ctf_heavy_air_outdoors);
        const bool was_targeting_this_obj =
            b.last_decision.valid && b.last_decision.intent == INTENT_OBJECTIVE &&
            b.committed_obj_slot == static_cast<int32_t>(obj_slot) &&
            b.last_decision.target_zone == oz;

        if (mode_id_ == botmode::MODE_CTF && deny) {
#ifndef BRAIN_MUTANT_CTF_DROPPED_RETURN_FLAT
            const int enemy_tctx = (tctx >= 0) ? (1 - tctx) : -1;
            const bool in_enemy_cap_danger =
                (enemy_tctx >= 0 && ctf_home_valid_[static_cast<std::size_t>(enemy_tctx)] &&
                 detail::dist2d_sq(ob.pos, ctf_home_pos_[static_cast<std::size_t>(enemy_tctx)]) <= 600.0f * 600.0f);
            const bool tier2 = in_enemy_cap_danger && flag_dist_u <= 750.0f && wd <= 45u && closer_bot_allies < 2;
            const bool tier1 = flag_dist_u <= 400.0f && (flag_dz_u <= 128.0f || wd <= 15u) && wd <= 25u &&
                               (closer_bot_allies == 0 || same_floor_1step);
            if (!is_bot_carrier && safety_allows_clutch && (tier2 || tier1)) {
                if (tier2) {
                    score = std::max(score, 114.0f);
                    route_clock_urgent = true;
                }
                if (tier1) {
                    score = std::max(score, 108.0f);
                }
                hard_floor = true;
                urgent_interrupt = !was_targeting_this_obj;
                pace = 1;
            } else if (in_enemy_cap_danger && closer_bot_allies < 2 &&
                       !is_bot_carrier && !ctf_critical_retreat &&
                       !(flag_dist_u <= 750.0f && wd <= 45u)) {
                float adj_base = raw_base + 12.0f;
                if (!in.has_target && adj_base < 12.0f) adj_base = 12.0f;
                score = adj_base * hunger_mult;
            }
#endif
        } else if (mode_id_ == botmode::MODE_CTF && !deny) {
#ifndef BRAIN_MUTANT_CTF_CLOSE_ENEMY_TDEF_FLAT
            if (!is_bot_carrier && !own_flag_dropped_clutch_nearby &&
                !ctf_critical_retreat && !ctf_heavy_air_outdoors &&
                flag_dist_u <= 200.0f && flag_dz_u <= 72.0f && wd <= 15u &&
                (closer_bot_allies == 0 || same_floor_1step)) {
                score = std::max(score, 104.0f);
                hard_floor = true;
                urgent_interrupt = !was_targeting_this_obj;
                pace = 1;
            }
#endif
        } else if (mode_id_ == botmode::MODE_TDEF && !deny) {
#ifndef BRAIN_MUTANT_CTF_CLOSE_ENEMY_TDEF_FLAT
            if (!is_bot_carrier && !ctf_critical_retreat && !ctf_heavy_air_outdoors &&
                flag_dist_u <= 250.0f && flag_dz_u <= 72.0f && wd <= 18u &&
                (closer_bot_allies == 0 || same_floor_1step)) {
                score = std::max(score, 106.0f);
                hard_floor = true;
                urgent_interrupt = !was_targeting_this_obj;
                pace = 1;
            }
#endif
        }

        if (ctf_critical_retreat && !(deny && same_floor_1step)) {
            score = std::min(score, 85.0f);
        }
        (void)tctx;
        (void)own_flag_dropped_clutch_nearby;
        (void)safety_allows_clutch;
        (void)was_targeting_this_obj;
        (void)raw_base;
        (void)hunger_mult;
        (void)hard_floor;
        (void)urgent_interrupt;
        (void)route_clock_urgent;
        (void)pace;
    }

    // Attack roles, anticipate: should this bot wait where it is now? It starts if enemies are expected behind a walk
    // exit of its area and more than in its own. With bots_foresight=1 (Stage B), blends confirmed moving-track
    // 1-2 hop projections (never stationary campers!) into both entry and continuation while keeping here = E_now(mz).
#if defined(_MSC_VER)
    __declspec(noinline)
#endif
    bool update_wait(int bot_ent, BotState& b, const BotBrainIn& in, uint8_t mz, int ctx,
                     bool may_base, bool may_foresight, int fs_hops,
                     int32_t max_wait_ms = 0) noexcept {
        WaitState& w = b.wait;
        const bool allow_proj = may_foresight && (fs_hops > 0);
        const auto callout_filter = allow_proj
            ? botnav::belief::make_teammate_callout_filter(
                  effective_skill_profile(b), skill_sheet_, bot_ent,
                  botnav::belief::Vec3f{in.origin.x, in.origin.y, in.origin.z}, in.now_ms)
            : botnav::belief::TeammateCalloutFilter{};
        if (w.on) {
            const bool may_keep = w.from_foresight ? (may_base || may_foresight) : may_base;
            const bool calm_keep = may_keep && ctx >= 0 && !in.has_target && in.visible_enemies == 0 &&
                                   in.health > 55 && b.pressure < 65.0f;
            const float e_now = (ctx >= 0) ? belief_->expected_enemies(ctx, w.zone) : 0.0f;
#ifdef BRAIN_MUTANT_W4_CONT_DROPS_PROJ
            const float proj = 0.0f;
#else
            const float proj = (ctx >= 0 && allow_proj)
                ? belief_->projected_moving_arrival(ctx, w.zone, in.now_ms, fs_hops, &callout_filter)
                : 0.0f;
#endif
            w.push = e_now + kForesightProjWeight * proj;
#ifdef BRAIN_MUTANT_WAITS_FOREVER
            const bool time_left = true;
#else
            const bool time_left = in.now_ms < w.until_ms;
#endif
            if (calm_keep && time_left && w.from == mz && w.push >= kWaitGone) return true;
            w = WaitState{};
            w.next_ms = in.now_ms + kWaitAgainMs;
            return false;
        }
        const bool calm = (may_base || may_foresight) && ctx >= 0 && !in.has_target && in.visible_enemies == 0 &&
                          in.health > 55 && b.pressure < 65.0f;
        if (!calm || in.now_ms < w.next_ms) return false;

        const float here = belief_->expected_enemies(ctx, mz);
        float best = kWaitPush;
        const botnav::btz::BtzExitDisk* door = nullptr;
        bool door_from_foresight = false;
        bool door_cutoff_cap = false;
        const auto ex = graph_->exit_slice(mz);
        for (std::size_t k = 0; k < ex.second; ++k) {
            if (ex.first[k].link_kind != botnav::btz::kLinkWalk || ex.first[k].to_zone >= graph_->zone_count()) continue;
            const uint8_t tz = ex.first[k].to_zone;
            const float e_now = belief_->expected_enemies(ctx, tz);
            const float proj = allow_proj
                ? belief_->projected_moving_arrival(ctx, tz, in.now_ms, fs_hops, &callout_filter)
                : 0.0f;
            const float eff = e_now + kForesightProjWeight * proj;
            if (!may_base && proj < kWaitPush) continue;
            if (eff >= best && eff > here) {
                best = eff;
                door = &ex.first[k];
                door_from_foresight = allow_proj && (proj > 0.0f) && (!may_base || e_now < kWaitPush || proj >= kWaitPush);
                door_cutoff_cap = !may_base || (door_from_foresight && e_now < kWaitPush);
            }
        }
        if (door == nullptr) return false;
        const auto& tr = detail::traits_of(b.prof.archetype);
        const float patience = detail::clampf(tr.camp_bias / (tr.camp_bias + 0.5f * tr.restless + 0.01f), 0.0f, 1.0f);
        int32_t dur_ms = kWaitMinMs + static_cast<int32_t>(static_cast<float>(kWaitMoreMs) * patience);
        if (max_wait_ms > 0 && dur_ms > max_wait_ms) dur_ms = max_wait_ms;
        if (door_cutoff_cap && dur_ms > kForesightCutoffMaxMs) dur_ms = kForesightCutoffMaxMs;
        const int32_t next_ms = w.next_ms;
        w = WaitState{};
        w.next_ms = next_ms;
        w.on = true;
        w.from_foresight = door_from_foresight;
        w.zone = door->to_zone;
        w.from = mz;
        w.push = best;
        w.until_ms = in.now_ms + dur_ms;
        w.pos = in.origin;
        w.look = Vec3f{door->center[0], door->center[1], door->center[2] + 50.0f};
        return true;
    }

    // Route split: plan and claim this bot's path to an active goal in another area. It keeps its way
    // while the target area stays the same, it is still on it, and its path works: later claims do not turn it around.
    void update_route(int bot_ent, BotState& b, const BotBrainIn& in, const BrainDecisionOut& out, uint8_t mz, int ctx,
                      bool urgent, bool force_flank = false,
                      bool is_escaping_carrier = false, bool allow_via_arm = true) noexcept;

    // Gun switch-back: sidearm (or doorway gun) in hand and main gun ready, with nobody in sight, and
    // no enemy seen and no hit for kSwapBackQuietMs. As in the old rule, the "Actual Bot" never thinks of it.
    bool swap_back_wanted(const BotState& b, const BotBrainIn& in) const noexcept {
        if (!gun_swap_back_ || !b.prof.holding_secondary || !b.prof.main_gun_ready || in.in_hands_busy ||
            b.prof.archetype == ARCH_ACTUAL_BOT || (in.now_ms - b.swap_back_ms) < kSwapBackRetryMs) return false;
#ifndef BRAIN_MUTANT_SWAP_BACK_IN_FIGHT
        if (in.has_target || in.visible_enemies > 0 || (in.now_ms - b.last_fight_ms) < kSwapBackQuietMs) return false;
#endif
        return true;
    }

    // Live cover: the enemy seen most recently by this bot (or an in-range, delayed teammate callout
    // permitted by the bot's skill tier). Own eyes stay instant & exact; distant teammate pins never sneak through.
    bool last_seen_enemy(int bot_ent, const BotState& b, int ctx, const BotBrainIn& in, Vec3f& out_feet) const noexcept {
        const auto filter = botnav::belief::make_teammate_callout_filter(
            effective_skill_profile(b), skill_sheet_, bot_ent,
            botnav::belief::Vec3f{in.origin.x, in.origin.y, in.origin.z}, in.now_ms);
        int32_t newest = -1;
        for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
            const auto q = belief_->last_sighting(ctx, e, &filter);
            if (q.ok && q.seen_ms <= in.now_ms && (in.now_ms - q.seen_ms) <= kCoverSightingMaxMs && q.seen_ms > newest) {
                newest = q.seen_ms;
            }
        }
        if (newest < 0) return false;
        float best = 1e30f;
        for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
            const auto q = belief_->last_sighting(ctx, e, &filter);
            if (!q.ok || q.seen_ms > newest || (newest - q.seen_ms) > 1000 ||
                (in.now_ms - q.seen_ms) > kCoverSightingMaxMs) continue;
            const float d = detail::dist3d_sq(q.feet, in.origin);
            if (d < best) {
                best = d;
                out_feet = q.feet;
            }
        }
        return best < 1e30f;
    }

    // Counts one call of a cover search when it ends, for the sight counts only
    struct SightAsk {
        BrainEngine& e;
        BotState& b;
        uint32_t use = kSightRetreat;
        int32_t now_ms = 0;
        bool ran = false;
        bool put_off = false;
        ~SightAsk() {
            if (put_off) e.note_put_off(b, use, now_ms);
            else if (ran) e.note_sight_done(b, use, now_ms);
        }
    };

    // Lab-only timer guard around a cover search or hold guard recheck. Off: two null checks, zero clock reads.
    struct CoverSpan {
        const BrainEngine& e;
        uint32_t use;
        int32_t now_ms;
        bool is_search;
        long long t0;
        CoverSpan(const BrainEngine& eng, uint32_t u, int32_t ms, bool s) noexcept
            : e(eng), use(u), now_ms(ms), is_search(s),
              t0(eng.cover_now_ ? eng.cover_now_(eng.cover_time_user_) : 0) {}
        ~CoverSpan() {
            if (e.cover_now_) {
                e.cover_note_(use, now_ms, e.cover_now_(e.cover_time_user_) - t0, is_search, e.cover_time_user_);
            }
        }
        CoverSpan(const CoverSpan&) = delete;
        CoverSpan& operator=(const CoverSpan&) = delete;
    };

    void note_put_off(BotState& b, uint32_t use, int32_t now_ms) noexcept {
#ifdef BRAIN_MUTANT_PUT_OFF_COUNTS_AS_DONE
        note_sight_done(b, use, now_ms);
#else
        auto& w = b.sight_wait[use];
        auto& u = stats_.sight[use];
        ++u.put_off;
        if (w.since_ms >= 0 && now_ms - w.last_ms > kSightGoneMs) {
            ++u.dropped;
            w.since_ms = -1;
        }
        if (w.since_ms < 0) w.since_ms = now_ms;
        w.last_ms = now_ms;
#endif
    }

    void note_sight_done(BotState& b, uint32_t use, int32_t now_ms) noexcept {
        auto& w = b.sight_wait[use];
        auto& u = stats_.sight[use];
        uint64_t ms = 0u;
        if (w.since_ms >= 0) {
            if (now_ms - w.last_ms > kSightGoneMs) ++u.dropped;
            else if (now_ms > w.since_ms) ms = static_cast<uint64_t>(now_ms - w.since_ms);
        }
        w = {};
        ++u.done;
        u.wait_ms += ms;
        if (ms > u.worst_ms) u.worst_ms = ms;
        ++u.waits[ms == 0u ? 0u : ms <= 100u ? 1u : ms <= 250u ? 2u : ms <= 500u ? 3u : ms <= 1000u ? 4u : 5u];
    }

    ShotLine ask_line(uint32_t use, LineKind kind, ShotLineFn fn, void* user, const Vec3f& from,
                      const Vec3f& to) noexcept {
        line_kind_ = kind;
        ++cover_frame_traces_;
        ++stats_.cover_traces;
        ++stats_.sight[use].lines;
        return fn(from, to, user);
    }

    // Is there room for `need` more traces in this frame?
    bool cover_budget(int32_t now_ms, uint32_t need) noexcept {
        if (now_ms != cover_frame_ms_) {
            if (cover_frame_traces_ > 0u) {
                ++stats_.frame_lines[cover_frame_traces_ < kCoverFrameTraces ? cover_frame_traces_ : kCoverFrameTraces];
            }
            cover_frame_ms_ = now_ms;
            cover_frame_traces_ = 0u;
        }
#ifdef BRAIN_MUTANT_COVER_NO_FRAME_CAP
        (void)need;
        return true;
#else
        return cover_frame_traces_ + need <= kCoverFrameTraces;
#endif
    }

    // Blocked only if the crouched chest AND the head are hidden from a standing enemy at threat.
    ShotLine spot_line(uint32_t use, ShotLineFn fn, void* user, const Vec3f& threat, const Vec3f& pt) noexcept {
        const Vec3f eye{threat.x, threat.y, threat.z + kCoverEnemyEyeZ};
        const ShotLine chest = ask_line(use, LineKind::kHide, fn, user, eye, Vec3f{pt.x, pt.y, pt.z + kCoverChestZ});
#ifdef BRAIN_MUTANT_COVER_CHEST_ONLY
        // Negative mutant: takes a spot that leaves the head in view!
        return chest;
#else
        if (chest != ShotLine::Blocked) return chest;
        return ask_line(use, LineKind::kHide, fn, user, eye, Vec3f{pt.x, pt.y, pt.z + kCoverHeadZ});
#endif
    }

    // Lab only: tells the audit which lines spot_line() needed for this spot.
    void audit_spot(uint32_t use, SpotAudit what, const Vec3f& threat, const Vec3f& pt) noexcept {
        if (audit_ == nullptr) return;
        const Vec3f pts[2] = {Vec3f{pt.x, pt.y, pt.z + kCoverChestZ}, Vec3f{pt.x, pt.y, pt.z + kCoverHeadZ}};
        audit_(use, what, Vec3f{threat.x, threat.y, threat.z + kCoverEnemyEyeZ}, pts, 2u, audit_user_);
    }

    // Does a crouched bot at pt see the point it guards? An Unknown line (an eye inside something) is a no.
    bool sees_guard(const Vec3f& pt, const Vec3f& guard) noexcept {
#ifdef BRAIN_MUTANT_HOLD_IGNORES_VIEW
        // Negative mutant: hides a guard where it cannot see its post!
        (void)pt;
        (void)guard;
        return true;
#else
#ifndef BRAIN_MUTANT_GUARD_LINE_COUNTS_AS_HIDING
        constexpr LineKind kind = LineKind::kLook;
#else
        constexpr LineKind kind = LineKind::kHide;
#endif
        return ask_line(kSightHold, kind, hold_line_, hold_user_, Vec3f{pt.x, pt.y, pt.z + kHoldEyeZ},
                        Vec3f{guard.x, guard.y, guard.z + kHoldGuardZ}) == ShotLine::Open;
#endif
    }

    // sync honest 1-bit per-team dropped-bomb discovery flag with active objective slots.
    // Clears automatically when the dropped bomb is picked up or re-dropped in a different zone; sets if a defender
    // killed an enemy in oz within 3 s (carrier drop lag).
    void sync_dropped_bomb_flag(int32_t now_ms) noexcept {
        std::array<uint8_t, 2> cur_z{kNoZone, kNoZone};
        for (uint32_t j = 0; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind == OBJ_COLLECT_ITEM && ((ob.obj_flags & kObjFlagDroppedBomb) != 0u)) {
                const int dctx = detail::team_to_ctx(ob.owner_team);
                if (dctx >= 0 && graph_ && ob.zone_id < graph_->zone_count()) {
                    cur_z[static_cast<std::size_t>(dctx)] = ob.zone_id;
                }
            }
        }
        for (std::size_t c = 0; c < 2u; ++c) {
            if (cur_z[c] == kNoZone) {
                dropped_bomb_found_[c] = false;
                dropped_bomb_zone_[c] = kNoZone;
            } else {
                if (dropped_bomb_zone_[c] != kNoZone && dropped_bomb_zone_[c] != cur_z[c]) {
                    dropped_bomb_found_[c] = false;
                }
                dropped_bomb_zone_[c] = cur_z[c];
                if (last_enemy_kill_zone_[c] == cur_z[c] &&
                    now_ms >= last_enemy_kill_ms_[c] && (now_ms - last_enemy_kill_ms_[c]) <= 3000) {
                    dropped_bomb_found_[c] = true;
                }
            }
        }
    }

    // Pillar 5b: anti-sprinkler holdout lane selector (expected_enemies + static zone_centrality, zero fight_heat).
    // Holds the currently watched lane for kWatchLaneHoldMs (5 s) after visual clearing unless a strong fresh cue
    // (>= 0.35 expected enemies and >1.45x score) appears on another lane.
    bool pick_watched_lane(BotState& b, int ctx, uint8_t hz, int32_t now_ms, Vec3f& out_pt) const noexcept {
        const uint32_t Z = graph_->zone_count();
        float best = 1e-4f;
        uint8_t best_z = kNoZone;
        float cur_score = 0.0f;
        const bool cur_valid = (b.watched_lane_zone < Z && b.watched_lane_zone != hz &&
                                graph_->threat_vis_frac(hz, b.watched_lane_zone) > 0.0f);
        for (uint32_t t = 0; t < Z; ++t) {
            const uint8_t tz = static_cast<uint8_t>(t);
            if (tz == hz) continue;
            const float vis = graph_->threat_vis_frac(hz, tz);
            if (vis <= 0.0f) continue;
            const float hot = belief_->expected_enemies(ctx, tz) + 0.15f * belief_->zone_centrality(tz);
            const float v = hot * vis;
            if (cur_valid && tz == b.watched_lane_zone) cur_score = v;
            if (v > best) {
                best = v;
                best_z = tz;
            }
        }
        if (best_z >= Z) return false;
#ifndef BRAIN_MUTANT_HOLDOUT_SPRINKLER_SPINS
        if (cur_valid && now_ms < b.watched_lane_until_ms && best_z != b.watched_lane_zone) {
            const bool strong_fresh_cue =
                (belief_->expected_enemies(ctx, best_z) >= 0.35f) && (best > cur_score * 1.45f);
            if (!strong_fresh_cue) {
                best_z = b.watched_lane_zone;
            }
        }
        if (best_z != b.watched_lane_zone || now_ms >= b.watched_lane_until_ms) {
            b.watched_lane_zone = best_z;
            b.watched_lane_until_ms = now_ms + kWatchLaneHoldMs;
        }
#else
        (void)now_ms;
        (void)cur_score;
        (void)cur_valid;
        b.watched_lane_zone = best_z;
#endif
        const auto* zd = graph_->zone(best_z);
        out_pt = Vec3f{zd->center[0], zd->center[1], zd->center[2]};
        return true;
    }

    // Pillar 5b: holdout doorway/choke selector (expected_enemies + static centrality + choke floor + stickiness).
    void pick_holdout_entry_exit(BotState& b, int ctx, uint8_t hz, int32_t now_ms,
                                 const Vec3f& fallback_pt, Vec3f& out_pt, float& out_width) const noexcept {
        out_pt = fallback_pt;
        out_width = 140.0f;
        const auto ex_slice = graph_->exit_slice(hz);
        float best_in = -1.0f;
        uint8_t best_z = kNoZone;
        Vec3f best_pt = fallback_pt;
        float best_w = 140.0f;
        float cur_in = -1.0f;
        Vec3f cur_pt = fallback_pt;
        float cur_w = 140.0f;
        bool cur_found = false;
        for (std::size_t ei = 0; ei < ex_slice.second; ++ei) {
            const auto& ex = ex_slice.first[ei];
#ifndef BRAIN_MUTANT_HOLDOUT_NONWALK_OR_ZERO_COVER
            if (ex.link_kind != botnav::btz::kLinkWalk) continue;
#endif
            const float choke_floor = ((ex.flags & botnav::btz::kExitFlagChoke) != 0u) ? 0.06f : 0.02f;
            const float inc = belief_->expected_enemies(ctx, ex.to_zone) +
                              0.20f * belief_->zone_centrality(ex.to_zone) + choke_floor;
            if (ex.to_zone == b.watched_lane_zone) {
                cur_found = true;
                cur_in = inc;
                cur_pt = Vec3f{ex.center[0], ex.center[1], ex.center[2]};
                cur_w = ex.width_u;
            }
            if (inc > best_in) {
                best_in = inc;
                best_z = ex.to_zone;
                best_pt = Vec3f{ex.center[0], ex.center[1], ex.center[2]};
                best_w = ex.width_u;
            }
        }
        if (best_z == kNoZone) return;
#ifndef BRAIN_MUTANT_HOLDOUT_SPRINKLER_SPINS
        if (cur_found && now_ms < b.watched_lane_until_ms && best_z != b.watched_lane_zone) {
            const bool strong_fresh_cue =
                (belief_->expected_enemies(ctx, best_z) >= 0.35f) && (best_in > cur_in * 1.45f);
            if (!strong_fresh_cue) {
                out_pt = cur_pt;
                out_width = cur_w;
                return;
            }
        }
        if (best_z != b.watched_lane_zone || now_ms >= b.watched_lane_until_ms) {
            b.watched_lane_zone = best_z;
            b.watched_lane_until_ms = now_ms + kWatchLaneHoldMs;
        }
#else
        (void)now_ms;
        (void)cur_found;
        (void)cur_in;
        (void)cur_pt;
        (void)cur_w;
        b.watched_lane_zone = best_z;
#endif
        out_pt = best_pt;
        out_width = best_w;
    }

    struct CoverSpot {
        float   key = 0.0f;
        uint8_t z = kNoZone;
        Vec3f   pt{};
    };

    // Keep the cap spots with the smallest keys, in order.
    static void insert_spot(CoverSpot* list, uint32_t cap, uint32_t& n, const CoverSpot& s) noexcept {
        if (n == cap) {
            if (s.key >= list[cap - 1u].key) return;
        } else {
            ++n;
        }
        uint32_t i = n - 1u;
        for (; i > 0u && list[i - 1u].key > s.key; --i) list[i] = list[i - 1u];
        list[i] = s;
    }

    static void remember(BotState::CoverMemo& m, uint8_t z, const Vec3f& pt, const Vec3f& threat,
                         int32_t now_ms) noexcept {
        if (!m.valid || m.zone != z || detail::dist3d_sq(m.pt, pt) > 1.0f) m.picked_ms = now_ms;
        m.valid = true;
        m.zone = z;
        m.pt = pt;
        m.threat = threat;
        m.ms = now_ms;
    }

    // Live cover: nearest spot hidden from where the enemy was last seen. False falls back to query_cover.
    bool pick_live_cover(int bot_ent, BotState& b, const BotBrainIn& in, uint8_t mz, int ctx,
                         uint8_t& out_z, Vec3f& out_pt) noexcept {
        if (!retreat_line_ || ctx < 0) return false;
        const uint32_t Z = graph_->zone_count();
        auto& m = b.retreat_memo;
        if ((in.now_ms - m.used_ms) > kCoverForgetMs) m.valid = false;
        m.used_ms = in.now_ms;
        const uint16_t wd_spot = (m.valid && m.zone < Z) ? graph_->walk_time_ds(mz, m.zone) : kWalkUnreachable;
        const bool have = wd_spot <= kCoverMaxWalkDs && !is_bad_zone(b, m.zone, in.now_ms);
        auto keep = [&]() noexcept {
            if (!have) return false;
            out_z = m.zone;
            out_pt = m.pt;
            return true;
        };
        auto found = [&](uint8_t z, const Vec3f& pt, const Vec3f& threat) noexcept {
            remember(m, z, pt, threat, in.now_ms);
            audit_spot(kSightRetreat, SpotAudit::kTaken, threat, pt);
            ++stats_.cover_found;
            out_z = z;
            out_pt = pt;
            return true;
        };

        if (have && (in.now_ms - m.picked_ms) < kCoverDwellMs) return keep();  // no turning back on the way
        Vec3f threat{};
        if (!last_seen_enemy(bot_ent, b, ctx, in, threat)) return keep();  // nobody seen lately: stay hidden
#ifndef BRAIN_MUTANT_COVER_NO_CACHE
        const bool same_threat = detail::dist3d_sq(m.threat, threat) <= kCoverThreatMoved * kCoverThreatMoved;
        if (m.valid && same_threat && (in.now_ms - m.ms) < kCoverKeepMs && (have || m.zone == kNoZone)) return keep();
#endif
        SightAsk ask{*this, b, kSightRetreat, in.now_ms};
        if (!cover_budget(in.now_ms, 2u)) {
            ask.put_off = true;
            return keep();  // it asks again at its next decision
        }
        ask.ran = true;
        CoverSpan cover_timer{*this, kSightRetreat, in.now_ms, true};
        ++stats_.cover_searches;

        // The spot it has, if the enemy still cannot see it
        const float min_d2 = kCoverMinEnemyDist * kCoverMinEnemyDist;
        if (have && detail::dist3d_sq(m.pt, threat) >= min_d2) {
            const ShotLine s = spot_line(kSightRetreat, retreat_line_, retreat_user_, threat, m.pt);
            if (s == ShotLine::Unknown) return keep();  // this sighting says nothing about the spot
            if (s == ShotLine::Blocked) return found(m.zone, m.pt, threat);
        }

        std::array<CoverSpot, kCoverMaxPoints> points{};
        std::array<CoverSpot, kCoverMaxCentres> centres{};
        uint32_t n_points = 0u, n_centres = 0u;
        for (uint32_t zi = 0; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            const uint16_t wd = graph_->walk_time_ds(mz, z);
            if (wd == kWalkUnreachable || wd > kCoverMaxWalkDs || is_bad_zone(b, z, in.now_ms)) continue;
            const auto* zd = graph_->zone(z);
            auto consider = [&](const float* p, bool centre) noexcept {
                const Vec3f pt{p[0], p[1], p[2]};
                if (detail::dist3d_sq(pt, threat) < min_d2) return;
                // Straight distance, plus some of the walk between the zones so that walls and floors count
                const float key = std::sqrt(detail::dist3d_sq(pt, in.origin)) + 8.0f * static_cast<float>(wd);
                if (centre) insert_spot(centres.data(), kCoverMaxCentres, n_centres, CoverSpot{key, z, pt});
                else        insert_spot(points.data(), kCoverMaxPoints, n_points, CoverSpot{key, z, pt});
            };
            for (uint32_t k = 0; k < zd->cover_count && k < 2u; ++k) consider(zd->cover_pos[k], false);
            consider(zd->center, true);
        }

        for (int pass = 0; pass < 2; ++pass) {
            const CoverSpot* list = (pass == 0) ? points.data() : centres.data();
            const uint32_t n = (pass == 0) ? n_points : n_centres;
            for (uint32_t i = 0; i < n; ++i) {
                if (count_team_near_pos(in.team, list[i].pt, kCoverCrowdDist, kNoZone, false, bot_ent) > 0) continue;
                if (!cover_budget(in.now_ms, 2u)) {
                    ask.put_off = true;
                    return false;  // not remembered: it asks again
                }
                const ShotLine s = spot_line(kSightRetreat, retreat_line_, retreat_user_, threat, list[i].pt);
                if (s == ShotLine::Unknown) {
                    remember(m, kNoZone, Vec3f{}, threat, in.now_ms);
                    return false;
                }
                if (s == ShotLine::Blocked) return found(list[i].z, list[i].pt, threat);
            }
        }
        remember(m, kNoZone, Vec3f{}, threat, in.now_ms);
        return false;
    }

    // Hold cover: for a bot holding base to watch guard, the spot nearest base hidden from where the
    // enemy was last seen and still sees guard. False: keep base. It never starts a move in a fight.
    bool pick_hold_cover(int bot_ent, BotState& b, const BotBrainIn& in, uint8_t mz, int ctx, uint8_t base_z,
                         const Vec3f& base, const Vec3f& guard, Vec3f& out_pt) noexcept {
        const uint32_t Z = graph_->zone_count();
        if (!hold_line_ || ctx < 0 || base_z >= Z || in.now_ms < b.hold_off_until_ms) return false;
        auto& m = b.hold_memo;
        if ((in.now_ms - m.used_ms) > kCoverForgetMs ||
            detail::dist3d_sq(m.base, base) > kHoldSameSpot * kHoldSameSpot) m.valid = false;  // another post
        m.used_ms = in.now_ms;
        m.base = base;
        const bool have = m.valid && m.zone < Z && graph_->walk_time_ds(mz, m.zone) != kWalkUnreachable;
        auto keep = [&]() noexcept {
            if (have) out_pt = m.pt;
            return have;
        };
        auto found = [&](uint8_t z, const Vec3f& pt, const Vec3f& threat) noexcept {
            remember(m, z, pt, threat, in.now_ms);
            m.guard = guard;
            audit_spot(kSightHold, SpotAudit::kTaken, threat, pt);
            ++stats_.hold_found;
            out_pt = pt;
            return true;
        };
        auto none = [&](const Vec3f& threat) noexcept {
            if (have) b.hold_off_until_ms = in.now_ms + kCoverDwellMs;  // back at its post: stay there a while too
            remember(m, kNoZone, Vec3f{}, threat, in.now_ms);
            m.guard = guard;
            return false;
        };

        SightAsk ask{*this, b, kSightHold, in.now_ms};
        const float moved2 = kCoverThreatMoved * kCoverThreatMoved;
        if (have && detail::dist3d_sq(m.guard, guard) > moved2) {
            // It guards another point now. A spot that does not see it is no use.
            if (!cover_budget(in.now_ms, 1u)) {
                ask.put_off = true;
                return keep();
            }
            ask.ran = true;
            bool guard_seen = false;
            {
                CoverSpan guard_timer{*this, kSightHold, in.now_ms, false};
                guard_seen = sees_guard(m.pt, guard);
            }
            if (!guard_seen) {
                m.valid = false;
                b.hold_off_until_ms = in.now_ms + kCoverDwellMs;
                return false;
            }
            m.guard = guard;
        }
        if (in.has_target) return keep();
        if (have && (in.now_ms - m.picked_ms) < kCoverDwellMs) return keep();
        Vec3f threat{};
        if (!last_seen_enemy(bot_ent, b, ctx, in, threat)) return keep();
        if (m.valid && detail::dist3d_sq(m.threat, threat) <= moved2 && detail::dist3d_sq(m.guard, guard) <= moved2 &&
            (in.now_ms - m.ms) < kCoverKeepMs) return keep();
        if (!cover_budget(in.now_ms, 3u)) {
            ask.put_off = true;
            return keep();
        }
        ask.ran = true;
        CoverSpan cover_timer{*this, kSightHold, in.now_ms, true};
        ++stats_.hold_searches;

        const float min_d2 = kCoverMinEnemyDist * kCoverMinEnemyDist;
        if (have && detail::dist3d_sq(m.pt, threat) >= min_d2) {
            const ShotLine s = spot_line(kSightHold, hold_line_, hold_user_, threat, m.pt);
            if (s == ShotLine::Unknown) return keep();
            if (s == ShotLine::Blocked && sees_guard(m.pt, guard)) return found(m.zone, m.pt, threat);
        }
        // Today's spot is already hidden: nothing to gain
        if (!cover_budget(in.now_ms, 2u)) {
            ask.put_off = true;
            return false;
        }
        const ShotLine at_post = spot_line(kSightHold, hold_line_, hold_user_, threat, base);
#ifndef BRAIN_MUTANT_AUDIT_MISSES_THE_POST
        if (at_post == ShotLine::Blocked) audit_spot(kSightHold, SpotAudit::kPost, threat, base);
#endif
        if (at_post != ShotLine::Open) return none(threat);

        std::array<CoverSpot, kHoldMaxSpots> spots{};
        uint32_t n = 0u;
        for (uint32_t zi = 0; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (graph_->walk_time_ds(base_z, z) > kHoldMaxWalkDs || graph_->walk_time_ds(z, base_z) > kHoldMaxWalkDs ||
                graph_->walk_time_ds(mz, z) == kWalkUnreachable || is_bad_zone(b, z, in.now_ms)) continue;
            const auto* zd = graph_->zone(z);
            auto consider = [&](const float* p) noexcept {
                const Vec3f pt{p[0], p[1], p[2]};
                const float d2 = detail::dist3d_sq(pt, base);
                if (d2 < kHoldSameSpot * kHoldSameSpot || d2 > kHoldMaxDist * kHoldMaxDist ||
                    detail::dist3d_sq(pt, threat) < min_d2) return;
                insert_spot(spots.data(), kHoldMaxSpots, n, CoverSpot{d2, z, pt});
            };
            for (uint32_t k = 0; k < zd->cover_count && k < 2u; ++k) consider(zd->cover_pos[k]);
            consider(zd->center);
        }
        for (uint32_t i = 0; i < n; ++i) {
            if (count_team_near_pos(in.team, spots[i].pt, kCoverCrowdDist, kNoZone, false, bot_ent) > 0) continue;
            if (!cover_budget(in.now_ms, 3u)) {
                ask.put_off = true;
                return false;  // not remembered: it asks again
            }
            const ShotLine s = spot_line(kSightHold, hold_line_, hold_user_, threat, spots[i].pt);
            if (s == ShotLine::Unknown) return none(threat);
            if (s == ShotLine::Blocked && sees_guard(spots[i].pt, guard)) {
                return found(spots[i].z, spots[i].pt, threat);
            }
        }
        return none(threat);
    }

    void init_bot_temperament(BotState& b, ArchetypeId arch) noexcept {
        b.prof.archetype = arch;
        const auto& tr = detail::traits_of(arch);
        // Seeded temperament drawn ONCE per bot connection (drive-dimensions-design §4.5)
        b.base_conf = detail::clampf(tr.base_conf + (detail::rand01(b.rng) * 20.0f - 10.0f), 25.0f, 75.0f);
        b.base_hunger = detail::clampf(tr.base_hunger + (detail::rand01(b.rng) * 20.0f - 10.0f), 15.0f, 85.0f);
        b.thin_skin = detail::clampf(tr.thin_skin * (0.80f + 0.40f * detail::rand01(b.rng)), 0.15f, 1.25f);
        b.grudge_rate = detail::clampf(tr.grudge_rate * (0.80f + 0.40f * detail::rand01(b.rng)), 0.15f, 1.30f);
        b.recovery = 0.70f + 0.60f * detail::rand01(b.rng);
        b.restless = detail::clampf(tr.restless * (0.80f + 0.40f * detail::rand01(b.rng)), 0.15f, 2.20f);
        // Opening offsets (seeded variety across matches)
        b.confidence = detail::clampf(b.base_conf + (detail::rand01(b.rng) * 12.0f - 6.0f), 15.0f, 85.0f);
        b.hunger = detail::clampf(b.base_hunger + (detail::rand01(b.rng) * 12.0f - 6.0f), 10.0f, 90.0f);
        b.pressure = 0.0f;
#ifndef BRAIN_MUTANT_GRUDGE_LEAKS_DISCONNECT
        b.grudge.fill(0.0f);
#endif
        b.temperament_init = true;
    }

    // Universal Leverage: LifeScarcity * WinSwingLeverage (replaces 16-mode Gravity table!)
    float compute_life_scarcity(int team, int bot_ent = -1) const noexcept {
        // Bug #6 (ALWAYS-ON): OIC personal 3-life scarcity (3 -> 2 -> 1), never team alive_axis/total_axis!
        if (mode_id_ == botmode::MODE_OIC) {
#ifndef BRAIN_MUTANT_WAVE0_OIC_TEAM_SCARCITY
            int32_t lives = 3;
            if (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) {
                lives = bots_[static_cast<std::size_t>(bot_ent)].mode_ctx.oic_lives_left;
            }
            if (lives <= 1) return 3.6f;
            if (lives == 2) return 2.2f;
            return 1.3f;
#else
            (void)bot_ent;
#endif
        }
        if ((match_.mode_flags & kModeFlagFiniteLives) != 0u) {
            const int alive = (team == kTeamAxis) ? match_.alive_axis : match_.alive_allies;
            const int total = (team == kTeamAxis) ? match_.total_axis : match_.total_allies;
            const float alive_frac = (total > 0) ? detail::clampf(static_cast<float>(alive) / static_cast<float>(total), 0.0f, 1.0f) : 1.0f;
            return 2.2f + 1.8f * (1.0f - alive_frac);  // 2.2 full team -> 4.0 last alive 1vX
        }
        // Check if this team currently holds a no-respawn objective (e.g. live Headquarters)
        for (uint32_t j = 0; j < obj_count_; ++j) {
            if ((objectives_[j].obj_flags & kObjFlagNoRespawnHolder) != 0u &&
                objectives_[j].owner_team == team && team != kTeamNone) {
                return 1.6f;
            }
        }
        return 1.0f;
    }

    float compute_event_gravity(float base_weight, int bot_ent = -1) const noexcept {
        const float time_urg = (match_.time_limit_ms > 0)
            ? detail::clampf(1.0f - static_cast<float>(match_.time_left_ms) / static_cast<float>(match_.time_limit_ms), 0.0f, 1.0f)
            : 0.3f;
        const float slim = (match_.score_limit > 0) ? static_cast<float>(match_.score_limit) : 75.0f;
        const bool is_team = (match_.mode_flags & kModeFlagTeambased) != 0u;
        const float close_sc = (is_team || mode_id_ != botmode::MODE_OIC)
            ? (1.0f - detail::clampf(std::fabs(static_cast<float>(match_.score_axis - match_.score_allies)) / (slim * 0.5f), 0.0f, 1.0f))
            : 0.0f;
        const float obj_dec = ((match_.mode_flags & kModeFlagBombPlanted) != 0u) ? 1.0f : 0.0f;
        const float mx = (time_urg > close_sc ? time_urg : close_sc);
        const float win_swing = detail::clampf(0.75f + 0.90f * (mx > obj_dec ? mx : obj_dec), 0.75f, 2.0f);
        const float ls = (mode_id_ == botmode::MODE_OIC && bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots))
            ? compute_life_scarcity(kTeamNone, bot_ent)
            : (((match_.mode_flags & kModeFlagFiniteLives) != 0u) ? 2.2f : 1.0f);
        return detail::clampf(base_weight * ls * win_swing, 8.0f, 65.0f);
    }

    // Honest Expected win odds e = q / (q + (1 - q) * r), using ONLY admitted eyes/belief + public HUD alive counts!
    float compute_honest_expected(int bot_ent) const noexcept {
        const auto& b = bots_[static_cast<std::size_t>(bot_ent)];
        const float q = detail::clampf(b.confidence * 0.01f, 0.05f, 0.95f);
        float enemies = static_cast<float>(b.known_local_enemies > 0 ? b.known_local_enemies : 1);
        float mates = 1.0f;

        if ((match_.mode_flags & kModeFlagFiniteLives) != 0u) {
            const int my_a = (b.team == kTeamAxis) ? match_.alive_axis : match_.alive_allies;
            const int op_a = (b.team == kTeamAxis) ? match_.alive_allies : match_.alive_axis;
            if (my_a == 1 && op_a > 1) {
                enemies = static_cast<float>(op_a);
                mates = 1.0f;
            }
        } else {
            // Count nearby living teammates within 700 u
            for (int j = 0; j < static_cast<int>(kMaxBots); ++j) {
                if (j == bot_ent) continue;
                const auto& o = bots_[static_cast<std::size_t>(j)];
                if (o.active && o.alive && o.team == b.team && b.team != kTeamNone &&
                    detail::dist3d_sq(b.origin, o.origin) <= 700.0f * 700.0f) {
                    mates += 1.0f;
                }
            }
        }
        const float r = detail::clampf(enemies / (mates > 1.0f ? mates : 1.0f), 0.25f, 6.0f);
        return q / (q + (1.0f - q) * r);
    }

    bool is_on_objective_post(const BotState& b) const noexcept {
        if (b.prof.role_override == 1u) return true;
        if (b.last_decision.valid && b.last_decision.intent == INTENT_OBJECTIVE && !b.last_decision.is_active_play) {
            if ((match_.mode_flags & kModeFlagFiniteLives) != 0u) return true;
            for (uint32_t j = 0; j < obj_count_; ++j) {
                if ((objectives_[j].obj_flags & (kObjFlagDefensePost | kObjFlagNoRespawnHolder)) != 0u &&
                    objectives_[j].zone_id == b.last_decision.target_zone) {
                    return true;
                }
            }
        }
        return false;
    }

    // 2.3 + Pillar 5b + (Bug #1): where a holdout bot puts its mine.
    // Strictly restricted to hz's own room exits (local_zone_only = true) so holdout bots never walk
    // 600-1400 u to another room's doorway. Includes a pure-geometry Claymore floor fallback so a camper
    // who visually cleared a quiet leaf doorway (E[to_z] == 0 and centrality == 0) still plants on its tightest choke exit!
    botnav::belief::MineQuery query_mine_with_floor(int bot_ent, uint8_t hz) const noexcept {
#ifdef BRAIN_MUTANT_W31_MINE_CROSS_ROOM
        botnav::belief::MineQuery mq = belief_->query_mine(bot_ent, hz, 0.0f, 650.0f, false);
#else
        botnav::belief::MineQuery mq = belief_->query_mine(bot_ent, hz, 0.0f, 650.0f, /*local_zone_only=*/true);
#endif
#ifndef BRAIN_MUTANT_CLAYMORE_NO_GEOMETRY_FLOOR
        if (!mq.ok && graph_ && hz < graph_->zone_count()) {
            const auto* hzd = graph_->zone(hz);
            const auto ex_slice = graph_->exit_slice(hz);
            float best_sc = 0.0f;
            for (std::size_t ei = 0; ei < ex_slice.second; ++ei) {
                const auto& ex = ex_slice.first[ei];
                if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= graph_->zone_count()) continue;
                const float choke_b = ((ex.flags & botnav::btz::kExitFlagChoke) != 0u) ? 1.50f : 1.0f;
                const float width_b = (ex.width_u > 1.0f && ex.width_u <= 140.0f) ? 1.25f : 0.90f;
                const float cent_b = 0.05f + 0.20f * belief_->zone_centrality(ex.to_zone);
                const float sc = (0.25f + 0.75f * hzd->chokiness) * choke_b * width_b * cent_b;
                if (sc > best_sc) {
                    best_sc = sc;
                    mq.ok = true;
                    mq.zone_id = hz;
                    mq.place_pt = Vec3f{ex.center[0], ex.center[1], ex.center[2]};
                    const float dx = ex.center[0] - hzd->center[0];
                    const float dy = ex.center[1] - hzd->center[1];
                    const float len = std::sqrt(dx * dx + dy * dy);
                    mq.face_dir = (len > 1e-3f) ? Vec3f{dx / len, dy / len, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f};
                    mq.score = sc;
                }
            }
        }
#endif
        return mq;
    }

    bool mine_spot_latched() const noexcept {
#ifdef BRAIN_MUTANT_W31_MINE_SPOT_NO_LATCH
        return keep_mine_spot_;
#else
        return keep_mine_spot_ || is_respawn_combat_mode();
#endif
    }

    botnav::belief::MineQuery mine_spot(int bot_ent, BotState& b, bool rotate) noexcept {
        if (!mine_spot_latched()) return query_mine_with_floor(bot_ent, b.holdout_zone);
        bool keep = b.mine_spot.ok && b.mine_spot_holdout == b.holdout_zone;
#ifndef BRAIN_MUTANT_THE_MINE_SPOT_IGNORES_THE_KIND
        keep = keep && b.mine_spot_rotate == rotate;
#endif
#ifdef BRAIN_MUTANT_THE_MINE_SPOT_MOVES
        (void)keep;
#else
        if (keep) return b.mine_spot;
#endif
        b.mine_spot = query_mine_with_floor(bot_ent, b.holdout_zone);
        b.mine_spot_holdout = b.holdout_zone;
        b.mine_spot_rotate = rotate;
        return b.mine_spot;
    }

    static constexpr int32_t kActionWaitMs = 1500;  // after an action, before the next one (using an object: 300)

    // 2.3: it can't place its mine yet. With the switch off, it never waits. Once it has placed one in this life, it doesn't
    // wait either: the game script only says after up to a second that the mine is gone.
    bool mine_must_wait(const BotState& b, const BotBrainIn& in) const noexcept {
        bool wait = in.in_hands_busy;
#ifndef BRAIN_MUTANT_THE_MINE_ONLY_WAITS_FOR_HANDS
        wait = wait || (in.now_ms - b.last_action_ms) < kActionWaitMs;
#endif
#ifndef BRAIN_MUTANT_THE_MINE_WAITS_AFTER_PLACING
        wait = wait && !b.holdout_mine_planted;
#endif
#ifndef BRAIN_MUTANT_THE_MINE_WAITS_WHEN_OFF
        wait = wait && keep_mine_spot_;
#endif
#ifdef BRAIN_MUTANT_THE_MINE_DOES_NOT_WAIT
        (void)wait;
        return false;
#else
        return wait;
#endif
    }

    // [2.4] Every breach target and clock is cleared here.
    static void clear_breach(BotState& b) noexcept {
        b.breach_target_zone = kNoZone;
        b.breach_stage_zone = kNoZone;
        b.breach_until_ms = 0;
        b.breach_committed = false;
        b.breach_role = 0u;
        b.breach_arrived = false;
        b.breach_walk_by_ms = 0;
    }

    // [2.4] The team's clean-up: a breach target that nobody uses any more. With the switch on, it knows the walk's limit
    // and the clock that starts on arrival, and a push is only ended by its own decisions. Off: as today.
    bool breach_stale(const BotState& b, int32_t now_ms) const noexcept {
        if (b.breach_target_zone == kNoZone) return false;
#ifndef BRAIN_MUTANT_THE_CLEAN_UP_USES_THE_OLD_CLOCK
        if (breach_wait_) {
            if (b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_PUSH) return false;
            return now_ms > (b.breach_arrived ? b.breach_until_ms : b.breach_walk_by_ms) + 4000;
        }
#endif
        if (b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_PUSH) return false;
        return now_ms > b.breach_until_ms + 4000;
    }

    // [2.4] A new wait: its clock starts on arrival. The walk may take 1.5 times its expected time and 2 s, at most 10 s.
    static constexpr int32_t kBreachWalkMaxMs = 10000;
    void start_breach_walk(BotState& b, uint8_t from, int32_t now_ms) const noexcept {
#ifdef BRAIN_MUTANT_THE_CLOCK_STARTS_AT_THE_PICK
        (void)from;
        b.breach_arrived = true;  // the clock from the pick, as today
        b.breach_walk_by_ms = now_ms;
#else
        b.breach_arrived = false;
        b.breach_until_ms = 0;
        const int32_t walk_ms =
            static_cast<int32_t>(from < graph_->zone_count() ? graph_->walk_time_ds(from, b.breach_stage_zone) : kWalkUnreachable) * 100;
#ifdef BRAIN_MUTANT_THE_WALK_HAS_NO_LIMIT
        b.breach_walk_by_ms = now_ms + 1000000 + walk_ms;
#else
        const int32_t limit = walk_ms + walk_ms / 2 + 2000;
        b.breach_walk_by_ms = now_ms + (limit < kBreachWalkMaxMs ? limit : kBreachWalkMaxMs);
#endif
#endif
    }

    // [2.4] A wait's time only counts once it has arrived, or while it's already pushing. Off: always.
    bool breach_time_counts(const BotState& b) const noexcept {
#ifdef BRAIN_MUTANT_THE_WALK_PUSHES
        (void)b;
        return true;
#else
#ifdef BRAIN_MUTANT_NEVER_PUSHES_ALONE
        return !breach_wait_ || (b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_PUSH);
#else
        return !breach_wait_ || b.breach_arrived || (b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_PUSH);
#endif
#endif
    }

    // [2.4] A breach target is still dangerous: as the search for one decides.
    bool meat_danger(int ctx, uint8_t z, float meat_bar) const noexcept {
        const float dh = belief_->killbox_at(ctx, z);
        return dh >= meat_bar || (belief_->expected_enemies(ctx, z) >= 0.45f && dh >= 0.6f);
    }

    // Hysteresis floor for an already-committed breach push (lower than entry bar).
    bool meat_warm(int ctx, uint8_t z) const noexcept {
        return belief_->killbox_at(ctx, z) >= 0.4f || belief_->expected_enemies(ctx, z) >= 0.25f;
    }

    // [2.4] A partner has the same target and is staging or pushing; a teammate merely passing through stage_z isn't one.
    bool breach_partner(const BotState& o, uint8_t meat_z, uint8_t stage_z) const noexcept {
#ifndef BRAIN_MUTANT_PASSERS_BY_ARE_PARTNERS
        (void)stage_z;
        if (o.breach_target_zone != meat_z || !o.last_decision.valid) return false;
#ifdef BRAIN_MUTANT_WAITING_PARTNERS_DO_NOT_COUNT
        return o.last_decision.intent == INTENT_BREACH_PUSH;
#else
        return o.last_decision.intent == INTENT_BREACH_PUSH ||
               (o.last_decision.intent == INTENT_BREACH_STAGE && (!breach_wait_ || o.breach_arrived));
#endif
#else
        return o.breach_target_zone == meat_z || o.my_zone == stage_z;
#endif
    }

    int count_team_zone(int team, uint8_t zone_id, int exclude_ent) const noexcept {
        if (team == kTeamNone) return 0;
        int cnt = 0;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            if (o.my_zone == zone_id || (o.last_decision.valid && o.last_decision.target_zone == zone_id)) {
                ++cnt;
            }
        }
        return cnt;
    }

    // Count living teammates occupying, targeting, OR guarding obj_zone_id from an adjacent ambush/overlook zone
    // (h-1203-055559-bdb6: keeps single-guard cap tied to oz even when the guard stands in gz != oz).
    int count_team_guarding_zone(int team, uint8_t obj_zone_id, int exclude_ent) const noexcept {
        if (team == kTeamNone) return 0;
        int cnt = 0;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            if (o.my_zone == obj_zone_id ||
                (o.last_decision.valid &&
                 (o.last_decision.target_zone == obj_zone_id || o.guarded_obj_zone == obj_zone_id))) {
                ++cnt;
            }
        }
        return cnt;
    }

    static bool is_overwatch_archetype(ArchetypeId id) noexcept {
        const auto& tr = detail::traits_of(id);
        if (tr.is_cqc_ambush) return false;  // RAT/COWARD hold tight interior chokes, never sniper balconies
        return (id == ARCH_SNIPER || id == ARCH_MARKSMAN || id == ARCH_CAMPER ||
                id == ARCH_HEAVY || id == ARCH_TEAMPLAYER);
    }

    // Count living teammates already occupying or targeting within rad_u of pt (or claiming holdout zone_id).
    int count_team_near_pos(int team, const Vec3f& pt, float rad_u, uint8_t zone_id, bool check_holdout, int exclude_ent) const noexcept {
        if (team == kTeamNone) return 0;
        const float r2 = rad_u * rad_u;
        int cnt = 0;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            const bool goal_near =
                o.last_decision.valid &&
                (detail::dist2d_sq(o.last_decision.goal_pos, pt) <= r2) &&
                (std::fabs(o.last_decision.goal_pos.z - pt.z) <= 80.0f);
            const bool pos_near =
                o.last_decision.valid &&
                (detail::dist2d_sq(o.origin, pt) <= r2) &&
                (std::fabs(o.origin.z - pt.z) <= 80.0f) &&
                (o.last_decision.intent == INTENT_HIGHGROUND ||
                 o.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                 o.last_decision.intent == INTENT_HOLDOUT_ROTATE ||
                 o.last_decision.vantage_assigned);
            const bool same_hold =
                check_holdout && (zone_id != kNoZone) &&
                (o.holdout_zone == zone_id) &&
                o.last_decision.valid &&
                (o.last_decision.intent == INTENT_HOLDOUT_PRIMARY || o.last_decision.intent == INTENT_HOLDOUT_ROTATE);
            if (goal_near || pos_near || same_hold) {
                ++cnt;
            }
        }
        return cnt;
    }

    int count_team_intent(int team, IntentKind ik, int exclude_ent) const noexcept {
        if (team == kTeamNone) return 0;
        int cnt = 0;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (o.active && o.alive && o.team == team && o.last_decision.valid && o.last_decision.intent == ik) {
                ++cnt;
            }
        }
        return cnt;
    }

    // Live team dedicated stationary holdout count & cap.
    // Excludes transient 4.5 s opp_window peekers (already capped <2) and transient 5.5 s Heavy/Marksman
    // lane-support posts so they never lock out or evict dedicated room/vantage ambushers!
    int count_team_stationary_holdouts(int team, int exclude_ent) const noexcept {
        if (team == kTeamNone) return 0;
        int cnt = 0;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team || !o.last_decision.valid) continue;
#ifndef BRAIN_MUTANT_W31_TRANSIENT_EVICTS_HOLDOUT
            if (o.opp_window_active) continue;
            if (is_respawn_combat_mode() && is_tdm_lane_support_arch(o.prof.archetype)) continue;
#endif
            if (o.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                o.last_decision.intent == INTENT_HOLDOUT_ROTATE) {
                ++cnt;
            }
        }
        return cnt;
    }

    LobbyChemistry effective_team_chem(int team) const noexcept {
        if (chemistry_ == CHEM_SIEGE_CLASH) {
            if (team == siege_blitz_team_) return CHEM_TURF_WAR_BLITZ;
            if (team == kTeamAxis || team == kTeamAllies) return CHEM_TACTICAL_CROSSFIRE;
            return CHEM_BALANCED;
        }
        return chemistry_;
    }

    int team_stationary_holdout_cap(int team) const noexcept {
        // (Bug #3): team-size scaling for 9v9 lobbies (<=6: 2 Bal/Tac, 1 Blitz/PK; >=7: 3 Bal/Tac, 2 Blitz/PK).
        int team_sz = (team == kTeamAxis) ? match_.total_axis
                    : ((team == kTeamAllies) ? match_.total_allies : 0);
        if (team_sz <= 0 && team != kTeamNone) {
            for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
                const auto& o = bots_[static_cast<std::size_t>(oe)];
                if (o.active && o.team == team) ++team_sz;
            }
        }
        bool large_team = false;
#ifndef BRAIN_MUTANT_W31_NO_9V9_CAP_SCALE
        large_team = (team_sz >= 7);
#else
        (void)team_sz;
#endif
        const LobbyChemistry ec = effective_team_chem(team);
        if (ec == CHEM_TURF_WAR_BLITZ || ec == CHEM_POWDER_KEG_RIVALRY) {
            return large_team ? 2 : 1;
        }
        return large_team ? 3 : 2;
    }

    bool is_same_or_adjacent_zone(uint8_t a, uint8_t b_z) const noexcept {
        if (!graph_ || a >= graph_->zone_count() || b_z >= graph_->zone_count()) return false;
        if (a == b_z) return true;
        const auto exs = graph_->exit_slice(a);
        for (std::size_t i = 0u; i < exs.second; ++i) {
            if (exs.first[i].to_zone == b_z) return true;
        }
        return false;
    }

    bool camper_uses_room_mode(BotState& b, int bot_ent) const noexcept {
        if (b.prof.archetype != ARCH_CAMPER) return false;
        if (!b.camper_mode_rolled) {
            const bool has_fortify_gear =
                (b.prof.equip_mask & (kEquipMine | kEquipRadar |
                                      botutil::kEquipRadar | botutil::kEquipScrambler |
                                      botutil::kEquipClaymore | botutil::kEquipBetty)) != 0u;
            const float p_room = has_fortify_gear ? 0.70f : 0.45f;
            uint64_t s = match_seed_ ^
                         (static_cast<uint64_t>(bot_ent + 1) * 0x9E3779B97F4A7C15ull) ^
                         (static_cast<uint64_t>(b.spawn_count + 1u) * 0xBF58476D1CE4E5B9ull) ^
                         0xC4A9E2F101234567ull;
            b.camper_room_mode = (detail::rand01(s) < p_room);
            b.camper_mode_rolled = true;
        }
        return b.camper_room_mode;
    }

    // Wave B: Precompute BTZ zone-level tiny dead-end mantle/drop perch mask ONCE per map load (O(E)).
    void rebuild_dead_end_zone_mask() noexcept {
        dead_end_zone_mask_.fill(0u);
        if (!graph_ || !graph_->loaded()) return;
        const uint32_t Z = graph_->zone_count();
        if (Z == 0u || Z > 255u) return;
        std::array<uint8_t, 256> has_walk_in{};
        std::array<uint8_t, 256> has_mantle_in{};
        std::array<uint16_t, 256> distinct_in{};
        for (uint32_t u = 0u; u < Z; ++u) {
            const auto exs = graph_->exit_slice(static_cast<uint8_t>(u));
            std::array<uint8_t, 256> seen_to{};
            for (std::size_t i = 0u; i < exs.second; ++i) {
                const uint8_t v = exs.first[i].to_zone;
                if (v >= Z || v == u) continue;
                const uint8_t k = exs.first[i].link_kind;
                if (k == botnav::btz::kLinkWalk) has_walk_in[v] = 1u;
                else if (k == botnav::btz::kLinkMantle || k == botnav::btz::kLinkDrop ||
                         k == botnav::btz::kLinkJump || k == botnav::btz::kLinkRunJump ||
                         k == botnav::btz::kLinkLadder) {
                    has_mantle_in[v] = 1u;
                }
                if (seen_to[v] == 0u) {
                    seen_to[v] = 1u;
                    ++distinct_in[v];
                }
            }
        }
        for (uint32_t z = 0u; z < Z; ++z) {
            const auto* zd = graph_->zone(static_cast<uint8_t>(z));
            if (!zd) continue;
            if (has_walk_in[z] != 0u) continue;  // walkable normal room/platform
            bool has_walk_out = false;
            bool has_drop_out = false;
            const auto exs = graph_->exit_slice(static_cast<uint8_t>(z));
            for (std::size_t i = 0u; i < exs.second; ++i) {
                const uint8_t k = exs.first[i].link_kind;
                if (k == botnav::btz::kLinkWalk) has_walk_out = true;
                else if (k == botnav::btz::kLinkDrop || k == botnav::btz::kLinkRunOff ||
                         k == botnav::btz::kLinkMantle) {
                    has_drop_out = true;
                }
            }
            if (has_mantle_in[z] == 0u && !has_drop_out) continue;
            uint8_t bits = 0u;
            if (zd->walkable_area < kDeadEndPerchMaxAreaU2 && (distinct_in[z] <= 1u || !has_walk_out)) {
                bits |= 0x1u;
            }
            if (zd->walkable_area < kDeadEndNarrowMaxAreaU2 && !has_walk_out) {
                bits |= 0x2u;
            }
            dead_end_zone_mask_[z] = bits;
        }
    }

    bool is_dead_end_perch_zone(uint8_t z, bool narrow_ledge, bool has_sill) const noexcept {
#ifdef BRAIN_MUTANT_W4_ALLOWS_DEAD_END_PERCH
        (void)z; (void)narrow_ledge; (void)has_sill;
        return false;
#else
        if (has_sill || !graph_ || z >= graph_->zone_count()) return false;
        const uint8_t m = dead_end_zone_mask_[z];
        return ((m & 0x1u) != 0u) || (narrow_ledge && ((m & 0x2u) != 0u));
#endif
    }

    bool is_dead_end_vantage(std::size_t post_idx, uint8_t cand_z, const botbtc1::VantagePost& post) const noexcept {
#ifdef BRAIN_MUTANT_W4_ALLOWS_DEAD_END_PERCH
        (void)post_idx; (void)cand_z; (void)post;
        return false;
#else
        if (post_idx < vantage_dead_end_count_ && vantage_dead_end_mask_[post_idx] != 0u) return true;
        const bool narrow_drop = post.is_narrow_ledge() && ((post.flags & botbtc1::kVantageFlagHasDrop) != 0u);
        return is_dead_end_perch_zone(cand_z, narrow_drop, post.has_sill_cover());
#endif
    }

    // Wave B: Hard exemptions for camper step-aside / vacate and teammate-block goal abort:
    // NEVER vacate on Infected survivor fortresses (infect survivors) or active objective holds!
    bool is_camper_vacate_exempt(const BotState& b, uint8_t mz) const noexcept {
#ifdef BRAIN_MUTANT_W4_VACATES_EXEMPT_HOLD
        (void)b; (void)mz;
        return false;
#else
        if (mode_id_ == botmode::MODE_INFECT && !(b.team == kTeamAxis || b.mode_ctx.is_infected)) return true;
        if (b.committed_site_lock || b.committed_hold_on_arrival || b.prof.role_override == 1u) return true;
        if (b.last_decision.valid && b.last_decision.intent == INTENT_OBJECTIVE) return true;
        if (b.guarded_obj_zone != kNoZone &&
            (mz == b.guarded_obj_zone ||
             (b.last_decision.valid && b.last_decision.target_zone == b.guarded_obj_zone))) {
            return true;
        }
        return false;
#endif
    }

    // Wave B: Pick an adjacent vacate destination away from a stalled teammate trying to pass.
    bool pick_vacate_spot(const BotState& b, const BotBrainIn& in, uint8_t mz,
                          uint8_t& out_z, Vec3f& out_pos) const noexcept {
        if (!graph_ || mz >= graph_->zone_count()) return false;
        const uint32_t Z = graph_->zone_count();
        const auto exs = graph_->exit_slice(mz);
        uint8_t best_z = kNoZone;
        float best_sc = -1e9f;
        for (int pass = 0; pass < 2 && best_z >= Z; ++pass) {
            for (std::size_t i = 0u; i < exs.second; ++i) {
                const auto& ex = exs.first[i];
                if (pass == 0 && ex.link_kind != botnav::btz::kLinkWalk) continue;
                const uint8_t nz = ex.to_zone;
                if (nz >= Z || nz == mz) continue;
                if (is_bad_zone(b, nz, in.now_ms) || is_dead_end_perch_zone(nz, false, false)) continue;
                const auto* nzd = graph_->zone(nz);
                if (!nzd) continue;
                const Vec3f nc{nzd->center[0], nzd->center[1], nzd->center[2]};
                const float d_mate = std::sqrt(detail::dist2d_sq(nc, in.blocked_mate_pos));
                const float d_self = std::sqrt(detail::dist2d_sq(nc, in.origin));
                const float sc = d_mate + 0.35f * d_self - static_cast<float>(ex.travel_ds) * 4.0f;
                if (sc > best_sc) {
                    best_sc = sc;
                    best_z = nz;
                }
            }
        }
        if (best_z >= Z) {
            best_z = nearest_free_zone(b, mz, in.now_ms);
        }
        if (best_z >= Z || best_z == mz) return false;
        const auto* zd = graph_->zone(best_z);
        if (!zd) return false;
        out_z = best_z;
        out_pos = Vec3f{zd->center[0], zd->center[1], zd->center[2]};
        return true;
    }

    // Wave B W5: Team-size-aware TDM hunt cap (1/zone on 4v4, 2/zone on 6v6+).
    int tdm_hunt_cap(int team) const noexcept {
        int team_sz = (team == kTeamAxis) ? match_.total_axis
                    : ((team == kTeamAllies) ? match_.total_allies : 0);
        if (team_sz <= 0 && team != kTeamNone) {
            for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
                const auto& o = bots_[static_cast<std::size_t>(oe)];
                if (o.active && o.team == team) ++team_sz;
            }
        }
        return (team_sz > 0 && team_sz <= 4) ? 1 : 2;
    }

    // Wave B W5: Cluster-aware teammate hunter count (same zone or adjacent cluster within cluster_ds).
    int count_team_hunt_cluster(int team, uint8_t target_z, uint16_t cluster_ds,
                                int exclude_ent, uint16_t my_wd, bool nearer_only) const noexcept {
        if (!graph_ || team == kTeamNone || target_z >= graph_->zone_count()) return 0;
        const uint32_t Z = graph_->zone_count();
        int cnt = 0;
        for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
            if (oe == exclude_ent) continue;
            const BotState& o = bots_[static_cast<std::size_t>(oe)];
            if (!o.active || !o.alive || o.team != team) continue;
            if (!o.last_decision.valid) continue;
            const IntentKind ik = o.last_decision.intent;
            if (ik != INTENT_BELIEF_HUNT && ik != INTENT_NEMESIS_HUNT &&
                ik != INTENT_STREAKER_HUNT && ik != INTENT_BLOODLUST_PUSH) {
                continue;
            }
            const uint8_t oz = o.last_decision.target_zone;
            if (oz >= Z) continue;
            const bool in_cluster = (oz == target_z) ||
                (cluster_ds > 0u && graph_->walk_time_ds(oz, target_z) <= cluster_ds);
            if (!in_cluster) continue;
            if (nearer_only) {
                const uint16_t owd = (o.my_zone < Z) ? graph_->walk_time_ds(o.my_zone, target_z) : kWalkUnreachable;
                if (!(owd < my_wd || (owd == my_wd && oe < exclude_ent))) continue;
            }
            ++cnt;
        }
        return cnt;
    }

    // 3.5: Cross-mode flank classifiers across all 20 stock IW5 modes.
    // is_respawn_combat_mode: TDM (war), KC (conf), FFA (dm) ONLY (TDM rules & windows).
    bool is_respawn_combat_mode() const noexcept {
        return mode_id_ == botmode::MODE_WAR ||
               mode_id_ == botmode::MODE_CONF ||
               mode_id_ == botmode::MODE_DM;
    }

    bool has_active_spatial_objective() const noexcept {
        for (uint32_t j = 0u; j < obj_count_; ++j) {
            if (objectives_[j].kind != OBJ_NONE && objectives_[j].kind != OBJ_SURVIVE_HUNT &&
                objectives_[j].kind != OBJ_FRONTLINE_ANCHOR) {
                return true;
            }
        }
        return false;
    }

    // Modes eligible for Pure 3D Walk-Graph Opening Spread (no 2D coordinate lanes, zero blinders).
    bool is_opening_spread_mode() const noexcept {
        if (mode_id_ == botmode::MODE_WAR || mode_id_ == botmode::MODE_CONF ||
            mode_id_ == botmode::MODE_DM || mode_id_ == botmode::MODE_GUN ||
            mode_id_ == botmode::MODE_OIC) {
            return true;
        }
        if ((mode_id_ == botmode::MODE_ARENA || mode_id_ == botmode::MODE_KOTH) && !has_active_spatial_objective()) {
            return true;
        }
        return false;
    }

    // downhill-building guard: a roofed zone whose walk exit opens flush (|dz| <= 48 u) onto an outdoor
    // zone (sky_exposure >= 0.35) is a ground-floor building on a sloped map, NOT a sunken dead basement!
    bool has_flush_outdoor_exit(uint8_t z) const noexcept {
        if (!graph_ || z >= graph_->zone_count()) return false;
        const auto* zd = graph_->zone(z);
        if (!zd) return false;
        const uint32_t Z = graph_->zone_count();
        const auto exs = graph_->exit_slice(z);
        for (std::size_t ei = 0u; ei < exs.second; ++ei) {
            const auto& ex = exs.first[ei];
            if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= Z || ex.to_zone == z) continue;
            const auto* nzd = graph_->zone(ex.to_zone);
            if (nzd && nzd->sky_exposure >= 0.35f &&
                std::fabs(zd->center[2] - nzd->center[2]) <= 48.0f) {
                return true;
            }
        }
        return false;
    }

    bool is_enclosed_multi_door(uint8_t z) const noexcept {
        if (!graph_ || z >= graph_->zone_count()) return false;
        const auto* zd = graph_->zone(z);
        return zd && zd->sky_exposure <= 0.05f && walk_deg_[z] >= 2u;
    }

    static bool is_tdm_opportunistic_peeker(ArchetypeId id) noexcept {
        // Keeps ARCH_QUICKSCOPER mobile run-and-gun!
        return id == ARCH_RIFLEMAN   ||
               id == ARCH_TEAMPLAYER ||
               id == ARCH_SWEAT      ||
               id == ARCH_POINTMAN;
    }

    int count_team_opp_peekers(int team, int exclude_ent) const noexcept {
        if (team == kTeamNone) return 0;
        int cnt = 0;
        for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
            if (oe == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(oe)];
            if (o.active && o.alive && o.team == team && o.opp_window_active) ++cnt;
        }
        return cnt;
    }

    static bool is_tdm_lane_support_arch(ArchetypeId id) noexcept {
        return id == ARCH_HEAVY || id == ARCH_MARKSMAN;
    }

    static int32_t tdm_holdout_quiet_timeout_ms(ArchetypeId id) noexcept {
        switch (id) {
            case ARCH_CAMPER:
            case ARCH_SNIPER:
                return 24000;  // 24 s (lifted from 17 s) on power lane / fortified room
            case ARCH_RAT:
            case ARCH_COWARD:
                return 20000;  // 20 s (lifted from 12 s) tight interior room/choke ambush
            case ARCH_HEAVY:
            case ARCH_MARKSMAN:
                return kTdmLaneSupportMaxMs;  // 5.5 s: brief belief-gated mid-lane post
            default:
                return 20000;  // 20 s fallback for flank room ambushers
        }
    }

    // Precompute pure 3D walk-graph topology metadata (indoor, subterranean with downhill
    // ground-floor guard, walk degree, closeness center, and graph diameter) ONCE per map load (O(Z^2), <0.1 ms).
    void rebuild_tdm_zone_masks() noexcept {
        subterranean_zone_mask_.fill(0u);
        indoor_zone_mask_.fill(0u);
        walk_deg_.fill(0u);
        map_center_xy_ = Vec3f{};
        map_mid_zone_ = kNoZone;
        map_backbone_diam_ = 0u;
        map_median_z_ = 0.0f;
        map_max_wd_ = 0u;
        if (!graph_ || !graph_->loaded()) return;
        const uint32_t Z = graph_->zone_count();
        if (Z == 0u || Z > 255u) return;

        std::array<float, 256> zs{};
        double sum_w = 0.0, sum_x = 0.0, sum_y = 0.0;
        for (uint32_t z = 0u; z < Z; ++z) {
            const uint8_t zu = static_cast<uint8_t>(z);
            const auto* zd = graph_->zone(zu);
            zs[z] = zd ? zd->center[2] : 0.0f;
            if (zd) {
                const double w = (zd->walkable_area > 1.0f) ? static_cast<double>(zd->walkable_area) : 1.0;
                sum_w += w;
                sum_x += w * static_cast<double>(zd->center[0]);
                sum_y += w * static_cast<double>(zd->center[1]);
                if (((zd->flags & botnav::btz::kZoneFlagHasRoof) != 0u) && zd->sky_exposure < 0.35f) {
                    indoor_zone_mask_[z] = 1u;
                }
            }
            // Distinct kLinkWalk neighbor degree (deduped across parallel exits)
            std::array<uint8_t, 256> seen_nb{};
            uint8_t deg = 0u;
            const auto exs = graph_->exit_slice(zu);
            for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                const auto& ex = exs.first[ei];
                if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= Z || ex.to_zone == zu) continue;
                if (seen_nb[ex.to_zone] == 0u) {
                    seen_nb[ex.to_zone] = 1u;
                    if (deg < 255u) ++deg;
                }
            }
            walk_deg_[z] = deg;
            for (uint32_t z2 = z + 1u; z2 < Z; ++z2) {
                const uint16_t wd = graph_->walk_time_ds(zu, static_cast<uint8_t>(z2));
                if (wd != kWalkUnreachable && wd > map_max_wd_) map_max_wd_ = wd;
            }
        }
        if (sum_w > 0.0) {
            map_center_xy_.x = static_cast<float>(sum_x / sum_w);
            map_center_xy_.y = static_cast<float>(sum_y / sum_w);
        }
        std::sort(zs.begin(), zs.begin() + static_cast<std::ptrdiff_t>(Z));
        map_median_z_ = zs[Z / 2u];
        if (Z >= 4u) {
            const float sub_cut_z = map_median_z_ - kTdmSubterraneanDropZ;
            for (uint32_t z = 0u; z < Z; ++z) {
                const uint8_t zu = static_cast<uint8_t>(z);
                const auto* zd = graph_->zone(zu);
                if (!zd) continue;
                const bool dark_or_roofed = ((zd->flags & botnav::btz::kZoneFlagHasRoof) != 0u) || (zd->sky_exposure < 0.15f);
#ifdef BRAIN_MUTANT_W2_SUBTERRANEAN_BLOCKS_GROUND_FLOOR
                if (dark_or_roofed && zd->center[2] < sub_cut_z) {
                    subterranean_zone_mask_[z] = 1u;
                }
#else
                if (dark_or_roofed && zd->center[2] < sub_cut_z && !has_flush_outdoor_exit(zu)) {
                    subterranean_zone_mask_[z] = 1u;
                }
#endif
            }
        }

        // Highest closeness-centrality zone: argmin mean(walk_time_ds(z, z2)) among max-reachability zones.
        uint32_t best_reach = 0u;
        double best_mean_wd = 1e30;
        for (uint32_t z = 0u; z < Z; ++z) {
            uint32_t reach = 0u;
            double sum_wd = 0.0;
            for (uint32_t z2 = 0u; z2 < Z; ++z2) {
                if (z2 == z) continue;
                const uint16_t wd = graph_->walk_time_ds(static_cast<uint8_t>(z), static_cast<uint8_t>(z2));
                if (wd != kWalkUnreachable) {
                    ++reach;
                    sum_wd += static_cast<double>(wd);
                }
            }
            if (reach == 0u) continue;
            const double mean_wd = sum_wd / static_cast<double>(reach);
            if (reach > best_reach || (reach == best_reach && mean_wd < best_mean_wd)) {
                best_reach = reach;
                best_mean_wd = mean_wd;
                map_mid_zone_ = static_cast<uint8_t>(z);
            }
        }
        if (map_mid_zone_ >= Z) map_mid_zone_ = 0u;

        // Walk-graph diameter among walk_deg >= 2 (fallback all if < 4).
        std::array<uint8_t, 256> in_pool{};
        uint32_t pool_n = 0u;
        for (uint32_t z = 0u; z < Z; ++z) {
            if (walk_deg_[z] >= 2u) {
                in_pool[z] = 1u;
                ++pool_n;
            }
        }
        if (pool_n < 4u) {
            for (uint32_t z = 0u; z < Z; ++z) in_pool[z] = 1u;
        }
        uint16_t diam = 0u;
        for (uint32_t a = 0u; a < Z; ++a) {
            if (in_pool[a] == 0u) continue;
            for (uint32_t b = a + 1u; b < Z; ++b) {
                if (in_pool[b] == 0u) continue;
                const uint16_t wd = graph_->walk_time_ds(static_cast<uint8_t>(a), static_cast<uint8_t>(b));
                if (wd != kWalkUnreachable && wd > diam) {
                    diam = wd;
                }
            }
        }
        map_backbone_diam_ = diam;
    }

    // Map-adaptive per-bot spawn-exclusion mask (own spawn_zone + connected spawn-side indoor building
    // + rear ~38% of spawn-to-far-side walk span). Clears Highrise Spawn A office (24 zones) & Wasteland corners
    // while keeping mid power lanes open on tiny maps like mp_rust.
    void build_tdm_spawn_excl_mask(const BotState& b, std::array<uint8_t, 256>& out_mask) const noexcept {
        out_mask.fill(0u);
        if (!graph_ || !graph_->loaded()) return;
        const uint32_t Z = graph_->zone_count();
        if (b.spawn_zone >= Z) return;
        out_mask[b.spawn_zone] = 1u;
        if (Z < 4u) return;

        uint16_t max_wd = 0u;
        for (uint32_t z = 0u; z < Z; ++z) {
            const uint16_t wd = graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(z));
            if (wd != kWalkUnreachable && wd > max_wd) max_wd = wd;
        }
        if (max_wd == 0u) return;

        const uint16_t rear_cut = static_cast<uint16_t>(static_cast<float>(max_wd) * kTdmRearSpanFrac);
        const uint16_t indoor_cut = static_cast<uint16_t>(static_cast<float>(max_wd) * kTdmIndoorSpanFrac);
        for (uint32_t z = 0u; z < Z; ++z) {
            const uint16_t wd = graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(z));
            if (wd != kWalkUnreachable && wd <= rear_cut) {
                out_mask[z] = 1u;
            }
        }
        if (indoor_zone_mask_[b.spawn_zone] != 0u) {
            std::array<uint8_t, 256> seen{};
            std::array<uint8_t, 256> q{};
            uint32_t qh = 0u, qt = 0u;
            seen[b.spawn_zone] = 1u;
            q[qt++] = b.spawn_zone;
            while (qh < qt) {
                const uint8_t u = q[qh++];
                const auto exs = graph_->exit_slice(u);
                for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                    const uint8_t v = exs.first[ei].to_zone;
                    if (v >= Z || seen[v] != 0u || indoor_zone_mask_[v] == 0u) continue;
                    const uint16_t wd = graph_->walk_time_ds(b.spawn_zone, v);
                    if (wd == kWalkUnreachable || wd > indoor_cut) continue;
                    seen[v] = 1u;
                    out_mask[v] = 1u;
                    q[qt++] = v;
                }
            }
        }
    }

    // ---- Proposal D+ Battlefront Helpers (WS2, WS3, WS4) ----

    void clear_battlefront_team_state() noexcept {
        for (int t = 0; t < 2; ++t) {
            committed_cappers_[static_cast<std::size_t>(t)].fill(0u);
            human_on_obj_[static_cast<std::size_t>(t)].fill(false);
            en_front_zone_[static_cast<std::size_t>(t)] = kNoZone;
            frontline_dir_xy_[static_cast<std::size_t>(t)] = Vec3f{};
            frontline_dir_valid_[static_cast<std::size_t>(t)] = false;
            overwatch_threats_[static_cast<std::size_t>(t)].fill(OverwatchThreat{});
            green_vis_cache_[static_cast<std::size_t>(t)] = GreenVisCache{};
        }
        battlefront_objs_dirty_ = true;
    }

    void clear_overwatch_threats_for_shooter(int dead_ent) noexcept {
        if (dead_ent < 0) return;
        for (int t = 0; t < 2; ++t) {
            auto& arr = overwatch_threats_[static_cast<std::size_t>(t)];
            for (auto& th : arr) {
                if (th.active && th.shooter_ent == dead_ent) {
                    th = OverwatchThreat{};
                }
            }
        }
    }

    // WS3.2: 100% Fair Admitted-Intel Counter-Perch OverwatchThreat recorder.
    // STRICT ANTI-CHEAT: NEVER reads bots_[attacker_ent].origin / my_zone / dwell / holdout or KillerSpotMemory!
    // Resolves admitted_shooter_z ONLY from (1) BeliefEngine::last_sighting <= 3.5 s, or
    // (2) BeliefEngine::find_recent_heard_shot <= 2.0 s (unsuppressed only, exact subject OR vDir dot >= 0.50!).
    // Rejects world/fall damage (attacker_ent < 0) and friendly fire.
    void record_overwatch_threat(int victim_ent, int attacker_ent, bool is_kill, int32_t now_ms,
                                 const Vec3f& vdir = Vec3f{0.0f, 0.0f, 0.0f}) noexcept {
        if (!battlefront_flush_on() || !graph_ || !graph_->loaded() || !belief_ || !belief_->loaded()) return;
        if (victim_ent < 0 || victim_ent >= static_cast<int>(kMaxBots)) return;
        if (attacker_ent < 0 || attacker_ent == victim_ent) return;  // reject world/fall damage & self-damage
        const auto& v = bots_[static_cast<std::size_t>(victim_ent)];
        if (!v.active || v.team == kTeamNone) return;
        if (attacker_ent < static_cast<int>(kMaxBots)) {
            const auto& atk = bots_[static_cast<std::size_t>(attacker_ent)];
            if (atk.active && atk.team == v.team) return;  // reject friendly fire
        }
        const uint32_t Z = graph_->zone_count();
        if (v.my_zone >= Z) return;
        const int v_tctx = detail::team_to_ctx(v.team);
        if (v_tctx < 0) return;

        uint8_t admitted_z = kNoZone;
        Vec3f admitted_pos{};
        bool resolved = false;

        // Source 1: Fresh admitted team sighting (<= 3.5 s)
        if (attacker_ent >= 0 && attacker_ent < static_cast<int>(kMaxBots)) {
            const auto sq = belief_->last_sighting(v_tctx, attacker_ent);
            if (sq.ok && sq.zone_id < Z && now_ms >= sq.seen_ms && (now_ms - sq.seen_ms) <= 3500) {
                const Vec3f sf{sq.feet.x, sq.feet.y, sq.feet.z};
                if (detail::dist2d_sq(sf, v.origin) >= 260.0f * 260.0f) {
                    admitted_z = sq.zone_id;
                    admitted_pos = sf;
                    resolved = true;
                }
            }
        }
        // Source 2: Fresh unsuppressed HeardShot cue (<= 2.0 s, exact subject OR vDir-consistent dot >= 0.50!)
        if (!resolved) {
            uint8_t hs_z = kNoZone;
            const botnav::belief::Vec3f v_orig{v.origin.x, v.origin.y, v.origin.z};
            const botnav::belief::Vec3f v_dir{vdir.x, vdir.y, vdir.z};
            if (belief_->find_recent_heard_shot(v_tctx, now_ms, 2000, attacker_ent, hs_z, v_orig, v_dir) &&
                hs_z < Z) {
                const auto* hzd = graph_->zone(hs_z);
                if (hzd) {
                    const Vec3f hc{hzd->center[0], hzd->center[1], hzd->center[2]};
                    if (detail::dist2d_sq(hc, v.origin) >= 260.0f * 260.0f) {
                        admitted_z = hs_z;
                        admitted_pos = hc;
                        resolved = true;
                    }
                }
            }
        }
        if (!resolved || admitted_z >= Z || admitted_z == v.my_zone) return;

        const auto* szd = graph_->zone(admitted_z);
        if (!szd) return;
        const bool elevated =
            ((admitted_pos.z - v.origin.z) >= 40.0f) ||
            ((szd->flags & (botnav::btz::kZoneFlagHasOverlook | botnav::btz::kZoneFlagElevatedDeck)) != 0u);

        auto& slots = overwatch_threats_[static_cast<std::size_t>(v_tctx)];
        int match_idx = -1;
        int free_idx = -1;
        int oldest_idx = 0;
        int32_t oldest_exp = 0x7fffffff;
        for (int s = 0; s < static_cast<int>(kOverwatchThreatSlots); ++s) {
            const auto& th = slots[static_cast<std::size_t>(s)];
            if (th.admitted_shooter_z == admitted_z &&
                (th.active || (th.last_kill_ms >= 0 && now_ms >= th.last_kill_ms && (now_ms - th.last_kill_ms) <= 18000))) {
                match_idx = s;
                break;
            }
            if (!th.active && free_idx < 0 &&
                !(th.last_kill_ms >= 0 && now_ms >= th.last_kill_ms && (now_ms - th.last_kill_ms) <= 18000)) {
                free_idx = s;
            }
            if (th.expire_ms < oldest_exp) {
                oldest_exp = th.expire_ms;
                oldest_idx = s;
            }
        }
        const int idx = (match_idx >= 0) ? match_idx : ((free_idx >= 0) ? free_idx : oldest_idx);
        auto& dst = slots[static_cast<std::size_t>(idx)];
        uint8_t kcnt = 0u;
        if (match_idx >= 0 && dst.last_kill_ms >= 0 && now_ms >= dst.last_kill_ms &&
            (now_ms - dst.last_kill_ms) <= 18000) {
            kcnt = dst.kills_from_z;
        }
        if (is_kill && kcnt < 250u) ++kcnt;
        if (!elevated && kcnt < 2u) {
            // Track 1st kill from flat zone silently so a 2nd admitted kill within 18 s triggers flush.
            if (is_kill) {
                dst.active = false;
                dst.admitted_shooter_z = admitted_z;
                dst.pinned_red_z = v.my_zone;
                dst.shooter_ent = attacker_ent;
                dst.last_kill_ms = now_ms;
                dst.kills_from_z = kcnt;
                dst.expire_ms = now_ms + 18000;
            }
            return;
        }
        dst.active = true;
        dst.admitted_shooter_z = admitted_z;
        dst.pinned_red_z = v.my_zone;
        dst.shooter_ent = attacker_ent;
        dst.expire_ms = now_ms + 14000;
        if (is_kill) dst.last_kill_ms = now_ms;
        dst.kills_from_z = kcnt;
    }

    static bool is_team_twar_blitzkrieg(int team, const ObjectiveDescriptor& ob) noexcept {
        if (team == kTeamAxis) return (ob.obj_flags & kObjFlagBlitzAxis) != 0u;
        if (team == kTeamAllies) return (ob.obj_flags & kObjFlagBlitzAllies) != 0u;
        return false;
    }

    bool is_respawn_objective_mode() const noexcept {
        return (mode_id_ == botmode::MODE_DOM || mode_id_ == botmode::MODE_KOTH ||
                mode_id_ == botmode::MODE_GRND || mode_id_ == botmode::MODE_DD ||
                mode_id_ == botmode::MODE_SAB || mode_id_ == botmode::MODE_CTF ||
                mode_id_ == botmode::MODE_ONEFLAG || mode_id_ == botmode::MODE_GTNW ||
                mode_id_ == botmode::MODE_TDEF || mode_id_ == botmode::MODE_JUGG ||
                mode_id_ == botmode::MODE_TJUGG
#ifdef BOTNAV_GAME_T4
                || mode_id_ == botmode::MODE_TWAR
#endif
               );
    }

    void tick_battlefront_state(int32_t now_ms) const noexcept {
        if (!graph_ || !graph_->loaded() || !belief_ || !belief_->loaded()) return;
        const uint32_t Z = graph_->zone_count();
        if (Z == 0u) return;

        // 1. Committed cappers (en-route + on-flag) & human Slot #1 per objective
        auto& cc_mut = const_cast<std::array<std::array<uint8_t, kMaxObjectives>, 2>&>(committed_cappers_);
        auto& ho_mut = const_cast<std::array<std::array<bool, kMaxObjectives>, 2>&>(human_on_obj_);
        auto& ef_mut = const_cast<std::array<uint8_t, 2>&>(en_front_zone_);
        auto& fd_mut = const_cast<std::array<Vec3f, 2>&>(frontline_dir_xy_);
        auto& fv_mut = const_cast<std::array<bool, 2>&>(frontline_dir_valid_);
        auto& ow_mut = const_cast<std::array<std::array<OverwatchThreat, kOverwatchThreatSlots>, 2>&>(overwatch_threats_);
        battlefront_objs_dirty_ = false;

        for (int tctx = 0; tctx < 2; ++tctx) {
            const int my_team = (tctx == 0) ? kTeamAxis : kTeamAllies;
            const int en_team = (tctx == 0) ? kTeamAllies : kTeamAxis;
            cc_mut[static_cast<std::size_t>(tctx)].fill(0u);
            ho_mut[static_cast<std::size_t>(tctx)].fill(false);

            const auto& hc = human_ctx_[static_cast<std::size_t>(tctx)];
            const bool hc_live = hc.present && hc.alive && hc.same_team;
            const Vec3f hc_pos{hc.origin.x, hc.origin.y, hc.origin.z};

            for (uint32_t j = 0u; j < obj_count_ && j < kMaxObjectives; ++j) {
                const auto& ob = objectives_[j];
                if (ob.kind == OBJ_NONE || ob.kind == OBJ_SURVIVE_HUNT || ob.kind == OBJ_FRONTLINE_ANCHOR) continue;
                uint8_t cnt = 0u;
                if (hc_live && detail::dist2d_sq(hc_pos, ob.pos) <= 320.0f * 320.0f) {
                    ho_mut[static_cast<std::size_t>(tctx)][j] = true;
                    ++cnt;
                }
                const float ring_r = std::max(ob.radius, 96.0f);
                const float ring_r2 = ring_r * ring_r;
                for (uint32_t i = 0u; i < kMaxBots; ++i) {
                    const auto& bo = bots_[i];
                    if (!bo.active || !bo.alive || bo.team != my_team) continue;
                    const bool phys_on = (detail::dist2d_sq(bo.origin, ob.pos) <= ring_r2 &&
                                          std::fabs(bo.origin.z - ob.pos.z) <= 64.0f);
                    if (is_stuck_capper_for_slot(bo, ob.zone_id, phys_on, now_ms)) continue;
                    const bool en_route = bo.last_decision.valid &&
                                          bo.last_decision.intent == INTENT_OBJECTIVE &&
                                          bo.last_decision.is_active_play &&
                                          (bo.committed_obj_slot == static_cast<int16_t>(j) ||
                                           (ob.zone_id < Z && bo.last_decision.target_zone == ob.zone_id));
                    if (phys_on || en_route) {
                        if (cnt < 250u) ++cnt;
                    }
                }
                cc_mut[static_cast<std::size_t>(tctx)][j] = cnt;
            }

            // 2. Mid-match en_front_zone & frontline vector (WS2.3 + WS4.1 2-pass twar + Flag 1/5 boundary math)
            uint8_t efz = kNoZone;
            Vec3f fdir{};
            bool fdir_ok = false;

            // Priority 1: OBJ_FRONTLINE_ANCHOR (WaW 2-pass twar)
            int active_cap_idx = -1;
            int friendly_adj_idx = -1;
            int enemy_adj_idx = -1;
            for (uint32_t j = 0u; j < obj_count_; ++j) {
                const auto& ob = objectives_[j];
                if (ob.kind == OBJ_CAPTURE_ZONE && active_cap_idx < 0) {
                    active_cap_idx = static_cast<int>(j);
                } else if (ob.kind == OBJ_FRONTLINE_ANCHOR) {
                    if (ob.owner_team == my_team && friendly_adj_idx < 0) friendly_adj_idx = static_cast<int>(j);
                    else if (ob.owner_team == en_team && enemy_adj_idx < 0) enemy_adj_idx = static_cast<int>(j);
                }
            }
            if (friendly_adj_idx >= 0 && enemy_adj_idx >= 0) {
                const auto& fa = objectives_[static_cast<std::size_t>(friendly_adj_idx)];
                const auto& ea = objectives_[static_cast<std::size_t>(enemy_adj_idx)];
                const float dx = ea.pos.x - fa.pos.x;
                const float dy = ea.pos.y - fa.pos.y;
                const float len = std::sqrt(dx * dx + dy * dy);
                if (len > 1.0f) {
                    fdir = Vec3f{dx / len, dy / len, 0.0f};
                    fdir_ok = true;
                }
                if (ea.zone_id < Z) efz = ea.zone_id;
            } else if (active_cap_idx >= 0 && (friendly_adj_idx >= 0 || enemy_adj_idx >= 0)) {
                // Boundary Flag 1 or Flag 5 single-anchor math: owner == enemy ? (adj - active) : (active - adj)
                const auto& ac = objectives_[static_cast<std::size_t>(active_cap_idx)];
                if (enemy_adj_idx >= 0) {
                    const auto& ea = objectives_[static_cast<std::size_t>(enemy_adj_idx)];
                    const float dx = ea.pos.x - ac.pos.x;
                    const float dy = ea.pos.y - ac.pos.y;
                    const float len = std::sqrt(dx * dx + dy * dy);
                    if (len > 1.0f) {
                        fdir = Vec3f{dx / len, dy / len, 0.0f};
                        fdir_ok = true;
                    }
                    if (ea.zone_id < Z) efz = ea.zone_id;
                } else {
                    const auto& fa = objectives_[static_cast<std::size_t>(friendly_adj_idx)];
                    const float dx = ac.pos.x - fa.pos.x;
                    const float dy = ac.pos.y - fa.pos.y;
                    const float len = std::sqrt(dx * dx + dy * dy);
                    if (len > 1.0f) {
                        fdir = Vec3f{dx / len, dy / len, 0.0f};
                        fdir_ok = true;
                        // Pick reachable zone furthest along +fdir from active flag
                        float best_proj = 100.0f;
                        for (uint32_t zi = 0u; zi < Z; ++zi) {
                            const auto* zd = graph_->zone(static_cast<uint8_t>(zi));
                            if (!zd) continue;
                            const float proj = (zd->center[0] - ac.pos.x) * fdir.x + (zd->center[1] - ac.pos.y) * fdir.y;
                            if (proj > best_proj) {
                                best_proj = proj;
                                efz = static_cast<uint8_t>(zi);
                            }
                        }
                    }
                }
            }

            // Priority 2: Enemy-owned OBJ_CAPTURE_ZONE / enemy OBJ_INTERACT_POINT
            // For single-zone modes (MODE_KOTH or <=1 OBJ_CAPTURE_ZONE), skip setting efz = ob.zone_id
            // here so Priority 3 (expected_enemies medoid) supplies the real enemy front direction instead
            // of collapsing en_front == oz (falling back to ob.zone_id only when belief is 0).
            uint8_t single_cap_fallback_efz = kNoZone;
            Vec3f single_cap_fallback_pos{};
            Vec3f prio2_my_ref = map_center_xy_;
            if (efz >= Z) {
                int cap_zone_cnt = 0;
                for (uint32_t j = 0u; j < obj_count_; ++j) {
                    const auto& ob = objectives_[j];
                    if (ob.kind == OBJ_CAPTURE_ZONE && ob.zone_id < Z) {
                        ++cap_zone_cnt;
                        if (ob.owner_team == my_team) prio2_my_ref = ob.pos;
                    }
                }
                for (uint32_t j = 0u; j < obj_count_; ++j) {
                    const auto& ob = objectives_[j];
                    if ((ob.kind == OBJ_CAPTURE_ZONE || ob.kind == OBJ_INTERACT_POINT) &&
                        ob.owner_team == en_team && ob.zone_id < Z) {
                        if (ob.kind == OBJ_CAPTURE_ZONE &&
                            (mode_id_ == botmode::MODE_KOTH || cap_zone_cnt <= 1)) {
                            if (single_cap_fallback_efz >= Z) {
                                single_cap_fallback_efz = ob.zone_id;
                                single_cap_fallback_pos = ob.pos;
                            }
                            continue;
                        }
                        efz = ob.zone_id;
                        const float dx = ob.pos.x - prio2_my_ref.x;
                        const float dy = ob.pos.y - prio2_my_ref.y;
                        const float len = std::sqrt(dx * dx + dy * dy);
                        if (len > 1.0f) {
                            fdir = Vec3f{dx / len, dy / len, 0.0f};
                            fdir_ok = true;
                        }
                        break;
                    }
                }
            }

            // Priority 3: Fallback expected_enemies-weighted zone medoid (adapts cleanly on spawn flip!)
            if (efz >= Z) {
                float best_score = 0.05f;
                for (uint32_t zi = 0u; zi < Z; ++zi) {
                    const uint8_t zu = static_cast<uint8_t>(zi);
                    float e_sum = belief_->expected_enemies(tctx, zu);
                    if (e_sum <= 0.01f) continue;
                    const auto exs = graph_->exit_slice(zu);
                    for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                        const uint8_t nb = exs.first[ei].to_zone;
                        if (nb < Z) e_sum += 0.35f * belief_->expected_enemies(tctx, nb);
                    }
                    if (e_sum > best_score) {
                        best_score = e_sum;
                        efz = zu;
                    }
                }
                if (efz < Z && !fdir_ok) {
                    const auto* ezd = graph_->zone(efz);
                    if (ezd) {
                        const float dx = ezd->center[0] - map_center_xy_.x;
                        const float dy = ezd->center[1] - map_center_xy_.y;
                        const float len = std::sqrt(dx * dx + dy * dy);
                        if (len > 1.0f) {
                            fdir = Vec3f{dx / len, dy / len, 0.0f};
                            fdir_ok = true;
                        }
                    }
                }
            }
            if (efz >= Z && single_cap_fallback_efz < Z) {
                efz = single_cap_fallback_efz;
                if (!fdir_ok) {
                    const float dx = single_cap_fallback_pos.x - prio2_my_ref.x;
                    const float dy = single_cap_fallback_pos.y - prio2_my_ref.y;
                    const float len = std::sqrt(dx * dx + dy * dy);
                    if (len > 1.0f) {
                        fdir = Vec3f{dx / len, dy / len, 0.0f};
                        fdir_ok = true;
                    }
                }
            }
            ef_mut[static_cast<std::size_t>(tctx)] = efz;
            fd_mut[static_cast<std::size_t>(tctx)] = fdir;
            fv_mut[static_cast<std::size_t>(tctx)] = fdir_ok;

            // 3. Expire OverwatchThreats & clear on friendly arrival with 0 visible enemies
            auto& slots = ow_mut[static_cast<std::size_t>(tctx)];
            for (auto& th : slots) {
                if (!th.active) continue;
                if (now_ms >= th.expire_ms || th.admitted_shooter_z >= Z) {
                    th = OverwatchThreat{};
                    continue;
                }
                for (uint32_t i = 0u; i < kMaxBots; ++i) {
                    const auto& bo = bots_[i];
                    if (bo.active && bo.alive && bo.team == my_team &&
                        bo.my_zone == th.admitted_shooter_z && bo.known_local_enemies == 0) {
                        th = OverwatchThreat{};
                        break;
                    }
                }
            }
        }
    }

    // WS2.3: Rear-site-safe objective spawn exclusion:
    // min(0.22f * max_wd, 0.65f * walk_time_ds(spawn_z, nearest_defended_obj_z)) — bans ONLY rear spawn closet
    // behind any defended objective so Demolition/Sabotage/CTF/Dom/War rear sites stay 100% defensible!
    void build_obj_spawn_excl_mask(const BotState& b, int team, std::array<uint8_t, 256>& out_mask) const noexcept {
        out_mask.fill(0u);
        if (!graph_ || !graph_->loaded()) return;
        const uint32_t Z = graph_->zone_count();
        if (b.spawn_zone >= Z || Z < 4u) return;

        uint16_t max_wd = 0u;
        for (uint32_t z = 0u; z < Z; ++z) {
            const uint16_t wd = graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(z));
            if (wd != kWalkUnreachable && wd > max_wd) max_wd = wd;
        }
        if (max_wd == 0u) return;

        uint16_t nearest_def_wd = kWalkUnreachable;
        for (uint32_t j = 0u; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind == OBJ_NONE || ob.kind == OBJ_SURVIVE_HUNT || ob.kind == OBJ_FRONTLINE_ANCHOR) continue;
            if (ob.zone_id >= Z) continue;
            const bool is_defended =
                (ob.kind == OBJ_CAPTURE_ZONE && ob.owner_team == team) ||
                (ob.kind == OBJ_INTERACT_POINT && (ob.owner_team == team || ob.owner_team == kTeamNone) &&
                 ((ob.obj_flags & (kObjFlagDefensePost | kObjFlagIsDefuse)) != 0u)) ||
                (ob.kind == OBJ_COLLECT_ITEM && mode_id_ == botmode::MODE_CTF && ob.owner_team == team);
            if (!is_defended) continue;
            const uint16_t d = graph_->walk_time_ds(b.spawn_zone, ob.zone_id);
            if (d < nearest_def_wd) nearest_def_wd = d;
        }
        float cut_f = 0.22f * static_cast<float>(max_wd);
        if (nearest_def_wd < kWalkUnreachable) {
            const float site_cap = 0.65f * static_cast<float>(nearest_def_wd);
            if (site_cap < cut_f) cut_f = site_cap;
        }
        const uint16_t rear_cut = static_cast<uint16_t>(cut_f);
        if (rear_cut < 6u) return;  // spawn sits right on top of a defended site -> exclude nothing!
        out_mask[b.spawn_zone] = 1u;
        for (uint32_t z = 0u; z < Z; ++z) {
            const uint16_t wd = graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(z));
            if (wd != kWalkUnreachable && wd <= rear_cut) {
                out_mask[z] = 1u;
            }
        }
        // Never exclude any zone that IS a defended objective itself
        for (uint32_t j = 0u; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.zone_id < Z && ob.kind != OBJ_NONE && ob.kind != OBJ_SURVIVE_HUNT && ob.kind != OBJ_FRONTLINE_ANCHOR) {
                out_mask[ob.zone_id] = 0u;
            }
        }
    }

    // WS2-2B: Skip stalled/blocked non-on-point teammates so they never steal an objective capper slot.
    bool is_stuck_capper_for_slot(const BotState& ao, uint8_t oz, bool a_phys_on, int32_t now_ms) const noexcept {
#ifdef BRAIN_MUTANT_KOTH_STUCK_STEALS_SLOT
        (void)ao; (void)oz; (void)a_phys_on; (void)now_ms;
        return false;
#else
        return !a_phys_on &&
               (ao.was_bad_path || ao.bad_path_backoff_until_ms > now_ms ||
                (oz < kNoZone && is_bad_zone(ao, oz, now_ms)));
#endif
    }

    // WS2-2E: Enemy-held HQ holdout/highground range skip mask (> 1650 u from HQ).
    // Returns true if mask was populated; skips filtering (returns false) if 0 zones exist within 1650 u.
    bool build_koth_enemy_hq_range_skip(int my_team, std::array<uint8_t, 256>& out_skip) const noexcept {
        out_skip.fill(0u);
        if (!battlefront_core_on() || mode_id_ != botmode::MODE_KOTH || !graph_ || !graph_->loaded()) return false;
        const uint32_t Z = graph_->zone_count();
        const ObjectiveDescriptor* en_hq = nullptr;
        for (uint32_t j = 0u; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind == OBJ_CAPTURE_ZONE && ob.owner_team != kTeamNone &&
                my_team != kTeamNone && ob.owner_team != my_team) {
                en_hq = &ob;
                break;
            }
        }
        if (!en_hq) return false;
        constexpr float kMaxD2 = 1650.0f * 1650.0f;
        int near_cnt = 0;
        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const auto* zd = graph_->zone(static_cast<uint8_t>(zi));
            if (!zd) continue;
            const Vec3f zc{zd->center[0], zd->center[1], zd->center[2]};
            if (detail::dist2d_sq(zc, en_hq->pos) <= kMaxD2) {
                ++near_cnt;
            } else {
                out_skip[zi] = 1u;
            }
        }
        if (near_cnt == 0) {
            out_skip.fill(0u);
            return false;
        }
        return true;
    }

    // WS2.1: Mode-accurate en-route + on-flag capper limit
    int mode_eff_cap_limit(const ObjectiveDescriptor& ob, int team_size, bool is_dom_home_capper,
                           int dom_owned_count, bool contested, bool is_hq_pre_unlock,
                           int my_team = kTeamNone) const noexcept {
        if (is_hq_pre_unlock) return 0;
#ifdef BOTNAV_GAME_T4
        if (mode_id_ == botmode::MODE_TWAR) {
            if (ob.expire_ms > 2800 && !contested) return 0;  // Stage Ring-2 perches / Ring-3 cutoffs while War flag is locked > 2.8 s!
            return 3;  // War: 3 pole cappers (even during Blitzkrieg; surplus becomes forward screeners!)
        }
#endif
        if (mode_id_ == botmode::MODE_DOM) {
            if (dom_owned_count >= 2 && ob.owner_team != kTeamNone && !contested) return 0;  // 0 flagpole campers when safely holding >= 2; step on if contested!
            if (is_dom_home_capper) return 2;
            return (contested && team_size >= 7) ? 3 : 2;
        }
        if (mode_id_ == botmode::MODE_GRND) {
            return (team_size >= 7) ? 5 : 4;  // Preserve Drop Zone uncapped +20 pts/sec/player & crate pickups!
        }
        if (mode_id_ == botmode::MODE_KOTH) {
            const bool enemy_owned = (ob.owner_team != kTeamNone && my_team != kTeamNone && ob.owner_team != my_team);
            return botmode::koth_cap_limit(enemy_owned, team_size, battlefront_core_on());
        }
        if (mode_id_ == botmode::MODE_GTNW) {
            return 4;
        }
        if (mode_id_ == botmode::MODE_SAB || mode_id_ == botmode::MODE_CTF || mode_id_ == botmode::MODE_ONEFLAG) {
            return 2;
        }
        if (mode_id_ == botmode::MODE_DD) {
            int alive_sites = 0;
            for (uint32_t j = 0u; j < obj_count_; ++j) {
                if (objectives_[j].kind == OBJ_INTERACT_POINT &&
                    (objectives_[j].obj_flags & (kObjFlagDefensePost | kObjFlagIsDefuse)) == 0u) {
                    ++alive_sites;
                }
            }
            return (alive_sites <= 1 && team_size >= 6) ? 3 : 2;
        }
        return (ob.max_atk > 0u) ? static_cast<int>(ob.max_atk) : 2;
    }

    // WS2.1 & WS2.2: Compute bot's distance/capper rank on objective j, human Slot #1 / lead check,
    // trailing capper presence (for 2.5 s contested wave-sync), and empty-hill step-in info.
    int compute_bot_cap_rank(int bot_ent, const BotBrainIn& in, uint32_t obj_slot,
                             const ObjectiveDescriptor& ob, uint8_t oz, uint16_t my_wd,
                             int eff_cap_limit,
                             bool& out_human_leads, bool& out_human_slot1,
                             bool& out_has_trailing_capper, int& out_team_phys_on,
                             bool& out_reserved_capper_near) const noexcept {
        out_human_leads = false;
        out_human_slot1 = false;
        out_has_trailing_capper = false;
        out_team_phys_on = 0;
        out_reserved_capper_near = false;
        if (!graph_ || !graph_->loaded() || in.team == kTeamNone) return 0;
        const uint32_t Z = graph_->zone_count();
        const int tctx = detail::team_to_ctx(in.team);
        const float cap_r = (ob.radius >= 16.0f) ? ob.radius : 96.0f;
        const float cap_r2 = cap_r * cap_r;
        const float my_d2 = detail::dist2d_sq(in.origin, ob.pos);

        int rank = 0;
        bool hc_human_active = false;
        if (tctx >= 0) {
            const auto& hc = human_ctx_[static_cast<std::size_t>(tctx)];
            if (hc.present && hc.alive && hc.same_team) {
                hc_human_active = true;
                const Vec3f hp{hc.origin.x, hc.origin.y, hc.origin.z};
                const float hd2 = detail::dist2d_sq(hp, ob.pos);
                if (hd2 <= cap_r2 && std::fabs(hp.z - ob.pos.z) <= 64.0f) {
                    ++out_team_phys_on;
                    out_human_leads = true;
                    out_human_slot1 = true;
                    out_reserved_capper_near = true;
                    ++rank;
                } else if (hd2 <= 320.0f * 320.0f) {
                    out_human_slot1 = true;
                    ++rank;
                    if (hd2 <= my_d2) out_human_leads = true;
                    else if (hd2 <= (std::sqrt(my_d2) + 650.0f) * (std::sqrt(my_d2) + 650.0f)) {
                        out_has_trailing_capper = true;
                    }
                } else if (hd2 < my_d2 && hd2 <= 750.0f * 750.0f) {
                    out_human_leads = true;
                } else if (hd2 > my_d2 + 180.0f * 180.0f && hd2 <= 1050.0f * 1050.0f) {
                    out_has_trailing_capper = true;
                }
            }
        }

        // Rank living non-retreating teammates by (phys_on first, then walk_time_ds to oz, then ent id)
        const bool my_phys_on = (my_d2 <= cap_r2 && std::fabs(in.origin.z - ob.pos.z) <= 64.0f);
        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
            if (ai == bot_ent) continue;
            const auto& ao = bots_[static_cast<std::size_t>(ai)];
            if (!ao.active || !ao.alive || ao.team != in.team || ao.my_zone >= Z) continue;
            if (ao.buddy_meta.is_human) {
                if (!hc_human_active) {
                    const float hd2 = detail::dist2d_sq(ao.origin, ob.pos);
                    if (hd2 <= cap_r2 && std::fabs(ao.origin.z - ob.pos.z) <= 64.0f) {
                        ++out_team_phys_on;
                        out_human_leads = true;
                        out_human_slot1 = true;
                        out_reserved_capper_near = true;
                        ++rank;
                    }
                }
                continue;
            }
            if (ao.last_decision.valid &&
                (ao.last_decision.intent == INTENT_COVER_RETREAT ||
                 ao.last_decision.intent == INTENT_STREAK_SHELTER)) {
                continue;
            }
            const float ad2 = detail::dist2d_sq(ao.origin, ob.pos);
            const bool a_phys_on = (ad2 <= cap_r2 && std::fabs(ao.origin.z - ob.pos.z) <= 64.0f);
            if (a_phys_on) {
                ++out_team_phys_on;
                out_reserved_capper_near = true;
            }
            if (is_stuck_capper_for_slot(ao, oz, a_phys_on, in.now_ms)) continue;
            // In multi-flag Domination and multi-site Demolition, don't count teammates committed to
            // or guarding a DIFFERENT site/flag so Site A planters never starve Site B!
            if ((mode_id_ == botmode::MODE_DOM || mode_id_ == botmode::MODE_DD) && !a_phys_on) {
                const bool committed_other_obj = ao.last_decision.valid &&
                    ao.last_decision.intent == INTENT_OBJECTIVE &&
                    ao.committed_obj_slot >= 0 && ao.committed_obj_slot != static_cast<int16_t>(obj_slot);
                const bool guarding_other_site = (mode_id_ == botmode::MODE_DD) &&
                    (ao.guarded_obj_zone < Z && ao.guarded_obj_zone != oz);
                if (committed_other_obj || guarding_other_site) {
                    continue;
                }
            }
            const uint16_t awd = graph_->walk_time_ds(ao.my_zone, oz);
            if (awd == kWalkUnreachable) continue;
            const bool a_ahead = (a_phys_on && !my_phys_on) ||
                                 (a_phys_on == my_phys_on &&
                                  (awd < my_wd || (awd == my_wd && (ad2 < my_d2 - 1.0f || (std::fabs(ad2 - my_d2) <= 1.0f && ai < bot_ent)))));
            if (a_ahead) {
                ++rank;
#ifdef BRAIN_MUTANT_KOTH_EMPTY_RESCUE_SELF_BLOCKED
                if (awd <= 40u) out_reserved_capper_near = true;
#else
                const bool a_actively_capping_this =
                    ao.last_decision.valid &&
                    ao.last_decision.intent == INTENT_OBJECTIVE &&
                    ao.committed_obj_slot == static_cast<int16_t>(obj_slot);
                if (a_actively_capping_this && awd <= 40u) out_reserved_capper_near = true;
#endif
            } else if (awd >= my_wd + 10u && awd <= my_wd + 35u) {
                out_has_trailing_capper = true;
            }
        }
#ifdef BRAIN_MUTANT_KOTH_EMPTY_RESCUE_SELF_BLOCKED
        if (rank < eff_cap_limit && my_wd <= 40u) out_reserved_capper_near = true;
#else
        (void)eff_cap_limit;
#endif
        return rank;
    }

    // WS3.1: Two-hop Violet -> Red -> Green Approach-Denial Overwatch Scorer.
    // Emits INTENT_HIGHGROUND / INTENT_HOLDOUT_PRIMARY (NEVER INTENT_OBJECTIVE -> WaW FightLegs free!).
    // Zero walk_time_ds(gz, oz) leash; deep indoor tunnels walk out to <= 95 ds for exterior Red gates.
    struct ApproachPerchOut {
        bool     ok = false;
        uint8_t  green_zone = kNoZone;
        uint8_t  top_red_zone = kNoZone;
        Vec3f    pos{};
        Vec3f    look_pt{};
        float    radius = 48.0f;
        int32_t  stance = 0;
        bool     vantage_assigned = false;
        uint32_t vantage_post_idx = 0u;
        int32_t  hold_cap_ms = 17000;
        float    score = 0.0f;
    };

    ApproachPerchOut pick_approach_denial_perch(
        int bot_ent, const BotState& b, const BotBrainIn& in, uint8_t mz, int ctx,
        uint8_t oz, const Vec3f& ob_pos, uint8_t en_front,
        const std::array<uint8_t, 256>& spawn_excl, bool team_active_on_obj) const noexcept {
        ApproachPerchOut out{};
        if (!graph_ || !graph_->loaded() || !belief_ || !belief_->loaded() || ctx < 0) return out;
        const uint32_t Z = graph_->zone_count();
        if (oz >= Z || mz >= Z) return out;

        // Step 1: Use per-team 4 Hz cached Green->Red visibility table (rebuilt ONCE per team per 250 ms
        // instead of repeating O(Z * n_red) for all 32 teammates on 64-player Seelow!).
        const int g_tctx = (in.team == kTeamAxis) ? 0 : ((in.team == kTeamAllies) ? 1 : -1);
        GreenVisCache local_gvc{};
        GreenVisCache& gvc = (g_tctx >= 0) ? green_vis_cache_[static_cast<std::size_t>(g_tctx)] : local_gvc;
        const bool need_rebuild = (g_tctx < 0) || (gvc.oz != oz) || (gvc.en_front != en_front) ||
                                  (in.now_ms < gvc.built_ms) || ((in.now_ms - gvc.built_ms) >= 250);
        if (need_rebuild) {
            gvc.oz = oz;
            gvc.en_front = en_front;
            gvc.built_ms = in.now_ms;
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                gvc.sum_vis[zi] = 0.0f;
                gvc.top_red[zi] = kNoZone;
            }
            float red_w[256];
            for (uint32_t zi = 0u; zi < Z; ++zi) red_w[zi] = 0.0f;
            const uint16_t wd_eo = (en_front < Z && en_front != oz) ? graph_->walk_time_ds(en_front, oz) : kWalkUnreachable;

            auto fill_red_ring = [&](uint16_t max_wd_ro, float max_d2d, bool exterior_only) -> int {
                int cnt = 0;
                for (uint32_t zi = 0u; zi < Z; ++zi) {
                    if (zi == oz || red_w[zi] > 0.0f) continue;
                    const uint8_t rz = static_cast<uint8_t>(zi);
                    if (exterior_only && indoor_zone_mask_[rz] != 0u && walk_deg_[rz] < 3u) continue;
                    const uint16_t wd_ro = graph_->walk_time_ds(rz, oz);
                    if (wd_ro == kWalkUnreachable || wd_ro < 8u || wd_ro > max_wd_ro) continue;
                    const auto* rzd = graph_->zone(rz);
                    if (!rzd) continue;
                    const Vec3f rc{rzd->center[0], rzd->center[1], rzd->center[2]};
                    const float d2 = detail::dist2d_sq(rc, ob_pos);
                    if (d2 < 150.0f * 150.0f || d2 > max_d2d * max_d2d) continue;
                    float flux = 0.50f;
                    if (en_front < Z && wd_eo != kWalkUnreachable && wd_eo > 0u) {
                        const uint16_t wd_er = graph_->walk_time_ds(en_front, rz);
                        if (wd_er != kWalkUnreachable) {
                            const float slack = static_cast<float>(static_cast<int>(wd_er) + static_cast<int>(wd_ro)) /
                                                static_cast<float>(wd_eo);
                            if (slack <= 1.25f) {
                                const float excess = (slack > 1.0f) ? (slack - 1.0f) : 0.0f;
                                flux = 1.0f - 0.50f * (excess / 0.25f);
                            } else if (slack <= 1.55f) {
                                flux = 0.30f;
                            } else {
                                flux = 0.05f;
                            }
                        }
                    }
                    const float ee = belief_->expected_enemies(ctx, rz);
                    const float cent = belief_->zone_centrality(rz);
                    red_w[rz] = 0.40f + 0.60f * flux * (0.50f + cent) +
                                0.45f * std::sqrt(ee > 0.0f ? ee : 0.0f);
                    ++cnt;
                }
                return cnt;
            };

            int n_red = fill_red_ring(68u, 880.0f, false);
            int n_ext_red = 0;
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                if (red_w[zi] > 0.0f && indoor_zone_mask_[zi] == 0u) ++n_ext_red;
            }
            if (indoor_zone_mask_[oz] != 0u && n_ext_red < 2) {
                n_red += fill_red_ring(95u, 1200.0f, true);
            }
            if (n_red > 0) {
                uint8_t red_list[256];
                uint32_t red_cnt = 0u;
                for (uint32_t rzi = 0u; rzi < Z; ++rzi) {
                    if (red_w[rzi] > 0.0f) red_list[red_cnt++] = static_cast<uint8_t>(rzi);
                }
                constexpr float kCacheVisMaxD2 = 1750.0f * 1750.0f;
                for (uint32_t zi = 0u; zi < Z; ++zi) {
                    if (zi == oz) continue;
                    const uint8_t gz = static_cast<uint8_t>(zi);
                    const auto* gzd = graph_->zone(gz);
                    if (!gzd) continue;
                    const Vec3f gc{gzd->center[0], gzd->center[1], gzd->center[2]};
                    const float d2_obj = detail::dist2d_sq(gc, ob_pos);
                    if (d2_obj < 280.0f * 280.0f || d2_obj > 1650.0f * 1650.0f) continue;
                    float sum_vis = 0.0f;
                    float best_red_c = 0.0f;
                    uint8_t top_rz = kNoZone;
                    for (uint32_t ri = 0u; ri < red_cnt; ++ri) {
                        const uint8_t rz = red_list[ri];
                        if (rz == gz) continue;
                        const float tv = graph_->threat_vis_frac(gz, rz);
                        if (tv < 0.20f) continue;
                        const auto* rzd = graph_->zone(rz);
                        if (!rzd) continue;
                        const Vec3f rc{rzd->center[0], rzd->center[1], rzd->center[2]};
                        if (detail::dist2d_sq(gc, rc) > kCacheVisMaxD2) continue;
                        const float contrib = tv * red_w[rz];
                        sum_vis += contrib;
                        if (contrib > best_red_c) {
                            best_red_c = contrib;
                            top_rz = rz;
                        }
                    }
                    gvc.sum_vis[gz] = sum_vis;
                    gvc.top_red[gz] = top_rz;
                }
            }
        }

        // Collect active teammate perch centers for >= 300 u spacing
        Vec3f peer_perches[kMaxBots];
        int n_peers = 0;
        if (in.team != kTeamNone) {
            for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
                if (oe == bot_ent) continue;
                const auto& o = bots_[static_cast<std::size_t>(oe)];
                if (!o.active || !o.alive || o.team != in.team) continue;
                if (o.last_decision.valid &&
                    (o.last_decision.intent == INTENT_HIGHGROUND ||
                     o.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                     (o.last_decision.intent == INTENT_OBJECTIVE && o.guarded_obj_zone == oz &&
                      o.last_decision.target_zone != oz))) {
                    const uint8_t pz = (o.last_decision.intent == INTENT_OBJECTIVE)
                        ? o.last_decision.target_zone
                        : ((o.perch_zone < Z) ? o.perch_zone : o.last_decision.target_zone);
                    const auto* pzd = (pz < Z) ? graph_->zone(pz) : nullptr;
                    peer_perches[n_peers++] = pzd
                        ? Vec3f{pzd->center[0], pzd->center[1], pzd->center[2]}
                        : o.last_decision.goal_pos;
                }
            }
        }

        // Step 2: Fast O(Z) shortlist of top 4 Green perches using cached sum_vis / top_red!
        const float gun_range = (in.gun_window_range > 1.0f) ? in.gun_window_range : 1050.0f;
        const float max_vis_dist = std::max(gun_range * 1.25f, 950.0f);
        const float max_vis_d2 = max_vis_dist * max_vis_dist;
        const bool vantages_on = belief_->vantages_active();
        struct GreenShort {
            uint8_t gz = kNoZone;
            uint8_t top_rz = kNoZone;
            uint16_t wd_me = 0u;
            float base_sc = -1e9f;
        };
        GreenShort top4[4]{};
        int top4_n = 0;

        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const uint8_t gz = static_cast<uint8_t>(zi);
            const float sum_vis = gvc.sum_vis[gz];
            const uint8_t top_rz = gvc.top_red[gz];
            if (sum_vis < 0.16f || top_rz >= Z) continue;
            if (gz == oz || spawn_excl[gz] != 0u) continue;
            if (is_bad_zone(b, gz, in.now_ms) || is_bored_holdout_zone(b, gz, in.now_ms)) continue;
            const uint16_t wd_me = (gz == mz) ? 0u : graph_->walk_time_ds(mz, gz);
            if (wd_me == kWalkUnreachable) continue;
            const auto* gzd = graph_->zone(gz);
            const auto* trzd = graph_->zone(top_rz);
            if (!gzd || !trzd) continue;
            const Vec3f gc{gzd->center[0], gzd->center[1], gzd->center[2]};
            const Vec3f trc{trzd->center[0], trzd->center[1], trzd->center[2]};
            if (detail::dist2d_sq(gc, trc) > max_vis_d2) continue;

            bool too_close_peer = false;
            for (int pi = 0; pi < n_peers; ++pi) {
                if (detail::dist2d_sq(gc, peer_perches[pi]) < 300.0f * 300.0f) {
                    too_close_peer = true;
                    break;
                }
            }
            if (too_close_peer) continue;

            const bool elev = (gzd->center[2] > trzd->center[2] + 40.0f);
            const bool has_ov = ((gzd->flags & (botnav::btz::kZoneFlagHasOverlook | botnav::btz::kZoneFlagElevatedDeck)) != 0u);
            const bool has_btc1 = vantages_on && belief_->btc1()->zone_vantage_count(static_cast<uint16_t>(gz)) > 0u;
            const uint32_t h = (static_cast<uint32_t>(bot_ent) * 2654435761u) ^ (static_cast<uint32_t>(gz) * 40503u);
            float base_sc = sum_vis * 2.2f + (elev ? 0.85f : 0.0f) + (has_ov ? 0.55f : 0.0f) +
                            (has_btc1 ? 0.70f : 0.0f) + static_cast<float>((h >> 24) & 31u) * 0.008f;
            base_sc /= (1.0f + 0.008f * static_cast<float>(wd_me));

            if (top4_n < 4) {
                top4[top4_n++] = GreenShort{gz, top_rz, wd_me, base_sc};
            } else {
                int wi = 0;
                for (int k = 1; k < 4; ++k) {
                    if (top4[k].base_sc < top4[wi].base_sc) wi = k;
                }
                if (base_sc > top4[wi].base_sc) {
                    top4[wi] = GreenShort{gz, top_rz, wd_me, base_sc};
                }
            }
        }

        float best_sc = -1e9f;
        for (int ci = 0; ci < top4_n; ++ci) {
            const uint8_t gz = top4[ci].gz;
            const uint8_t top_rz = top4[ci].top_rz;
            const auto* gzd = graph_->zone(gz);
            const auto* trzd = graph_->zone(top_rz);
            if (!gzd) continue;
            const Vec3f gc{gzd->center[0], gzd->center[1], gzd->center[2]};
            VantagePick vp{};
            if (vantages_on && belief_->btc1()->zone_vantage_count(static_cast<uint16_t>(gz)) > 0u) {
                vp = pick_vantage_post_in_zone(bot_ent, b, in, ctx, gz, top_rz, b.hunger, true);
            }
            const float sc = top4[ci].base_sc +
                             (vp.ok ? (0.40f + detail::clampf(vp.score * 0.25f, 0.0f, 0.60f)) : 0.0f);
            if (sc > best_sc) {
                if (vp.ok) {
                    best_sc = sc;
                    out.ok = true;
                    out.green_zone = gz;
                    out.top_red_zone = top_rz;
                    out.hold_cap_ms = team_active_on_obj ? 29000 : 17000;
                    out.pos = vp.stand_pos;
                    out.look_pt = vp.look_pt;
                    out.radius = kVantageGoalRadiusU;
                    out.stance = vp.crouch_shoot ? 1 : 0;
                    out.vantage_assigned = true;
                    out.vantage_post_idx = vp.post_idx;
                    out.score = 78.0f + detail::clampf(sc * 3.5f, 0.0f, 10.0f);
                } else {
                    Vec3f chosen_pt = gc;
                    bool pt_ok = true;
                    if (floor_project_ != nullptr) {
                        pt_ok = false;
                        if ((gzd->flags & botnav::btz::kZoneFlagHasOverlook) != 0u &&
                            std::isfinite(gzd->overlook[0]) && std::isfinite(gzd->overlook[1]) &&
                            floor_project_(Vec3f{gzd->overlook[0], gzd->overlook[1], gzd->overlook[2]},
                                           chosen_pt, floor_project_user_)) {
                            pt_ok = true;
                        } else if (gzd->cover_count > 0u &&
                                   floor_project_(Vec3f{gzd->cover_pos[0][0], gzd->cover_pos[0][1], gzd->cover_pos[0][2]},
                                                  chosen_pt, floor_project_user_)) {
                            pt_ok = true;
                        } else if (floor_project_(gc, chosen_pt, floor_project_user_)) {
                            pt_ok = true;
                        }
                    } else if ((gzd->flags & botnav::btz::kZoneFlagHasOverlook) != 0u &&
                               std::isfinite(gzd->overlook[0]) && std::isfinite(gzd->overlook[1])) {
                        chosen_pt = Vec3f{gzd->overlook[0], gzd->overlook[1], gzd->overlook[2]};
                    } else if (gzd->cover_count > 0u) {
                        chosen_pt = Vec3f{gzd->cover_pos[0][0], gzd->cover_pos[0][1], gzd->cover_pos[0][2]};
                    }
                    if (!pt_ok) continue;
                    best_sc = sc;
                    out.ok = true;
                    out.green_zone = gz;
                    out.top_red_zone = top_rz;
                    out.hold_cap_ms = team_active_on_obj ? 29000 : 17000;
                    out.pos = chosen_pt;
                    out.look_pt = trzd ? Vec3f{trzd->center[0], trzd->center[1], trzd->center[2] + 44.0f}
                                       : Vec3f{ob_pos.x, ob_pos.y, ob_pos.z + 44.0f};
                    out.radius = 48.0f;
                    out.stance = (gzd->cover_count > 0u) ? 1 : 0;
                    out.vantage_assigned = false;
                    out.vantage_post_idx = 0u;
                    out.score = 78.0f + detail::clampf(sc * 3.5f, 0.0f, 10.0f);
                }
            }
        }
        return out;
    }

    // WS2.3 & WS4.1: Non-carrier Frontline Geodesic Cutoff + Outer-Wing Flank Prober (INTENT_BELIEF_HUNT).
    struct FrontlineCutOut {
        bool    ok = false;
        bool    is_flank_probe = false;
        uint8_t zone_id = kNoZone;
        Vec3f   pos{};
        float   score = 0.0f;
    };

    FrontlineCutOut eval_frontline_cutoff_or_flank(
        int bot_ent, const BotState& b, const BotBrainIn& in, uint8_t mz, int ctx,
        uint8_t oz, const Vec3f& ob_pos, uint8_t en_front,
        const Vec3f& fdir, bool fdir_ok,
        const std::array<uint8_t, 256>& spawn_excl,
        uint8_t dom_third_flag_z, bool dom_flip_guard,
        bool want_flank_probe, bool blitz_forward_screen) const noexcept {
        FrontlineCutOut out{};
        if (!graph_ || !graph_->loaded() || !belief_ || !belief_->loaded() || ctx < 0) return out;
        const uint32_t Z = graph_->zone_count();
        if (mz >= Z) return out;

        const uint16_t dom_guard_wd = (dom_flip_guard && dom_third_flag_z < Z && map_max_wd_ > 0u)
            ? static_cast<uint16_t>(0.30f * static_cast<float>(map_max_wd_))
            : 0u;

        auto violates_dom_guard = [&](uint8_t z) noexcept -> bool {
            if (!dom_flip_guard || dom_third_flag_z >= Z) return false;
            if (z == dom_third_flag_z) return true;
            const uint16_t d = graph_->walk_time_ds(z, dom_third_flag_z);
            return (d != kWalkUnreachable && d <= dom_guard_wd);
        };

        // Pre-index living teammates once (O(kMaxBots)) instead of O(Z * kMaxBots) inside loops!
        uint8_t mate_z_occ[256]{};
        Vec3f mate_pts[kMaxBots];
        int mate_n = 0;
        if (in.team != kTeamNone) {
            for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
                if (oe == bot_ent) continue;
                const auto& o = bots_[static_cast<std::size_t>(oe)];
                if (!o.active || !o.alive || o.team != in.team) continue;
                if (o.my_zone < Z && mate_z_occ[o.my_zone] < 250u) ++mate_z_occ[o.my_zone];
                if (o.last_decision.valid && o.last_decision.target_zone < Z && mate_z_occ[o.last_decision.target_zone] < 250u) {
                    ++mate_z_occ[o.last_decision.target_zone];
                }
                mate_pts[mate_n++] = o.origin;
            }
        }
        auto near_mate_cnt = [&](const Vec3f& pt, uint8_t z, float r2) noexcept -> int {
            int cnt = static_cast<int>(mate_z_occ[z]);
            for (int mi = 0; mi < mate_n; ++mi) {
                if (detail::dist2d_sq(pt, mate_pts[mi]) <= r2) ++cnt;
            }
            return cnt;
        };

        if (want_flank_probe) {
            // Outer-Wing Flank Prober: lateral_offset >= 450 u, friendly presence == 0, zone_unseen_age_ms >= 12000
            Vec3f a_pt = (b.spawn_zone < Z && graph_->zone(b.spawn_zone))
                ? Vec3f{graph_->zone(b.spawn_zone)->center[0], graph_->zone(b.spawn_zone)->center[1], 0.0f}
                : map_center_xy_;
            Vec3f b_pt = (en_front < Z && graph_->zone(en_front))
                ? Vec3f{graph_->zone(en_front)->center[0], graph_->zone(en_front)->center[1], 0.0f}
                : ob_pos;
            const float cx = b_pt.x - a_pt.x;
            const float cy = b_pt.y - a_pt.y;
            const float clen = std::sqrt(cx * cx + cy * cy);
            const uint16_t wd_sp_oz = (mode_id_ == botmode::MODE_KOTH && oz < Z && b.spawn_zone < Z)
                ? graph_->walk_time_ds(b.spawn_zone, oz) : kWalkUnreachable;
            const uint16_t wd_mz_oz = (mode_id_ == botmode::MODE_KOTH && oz < Z)
                ? graph_->walk_time_ds(mz, oz) : kWalkUnreachable;
            float best_sc = -1e9f;
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint8_t lz = static_cast<uint8_t>(zi);
                if (lz == mz || lz == oz || spawn_excl[lz] != 0u || mate_z_occ[lz] != 0u) continue;
                if (violates_dom_guard(lz) || is_bad_zone(b, lz, in.now_ms)) continue;
                if (walk_deg_[lz] < 2u) continue;  // bridge/wing connector, never 1-door closet
                const int32_t unseen_ms = belief_->zone_unseen_age_ms(ctx, lz, in.now_ms);
                if (unseen_ms < 12000) continue;
                const uint16_t wd_me = graph_->walk_time_ds(mz, lz);
                if (wd_me == kWalkUnreachable) continue;
                float koth_fwd_bonus = 0.0f;
                if (mode_id_ == botmode::MODE_KOTH && oz < Z) {
                    const uint16_t wd_lz_oz = graph_->walk_time_ds(lz, oz);
                    if (wd_lz_oz != kWalkUnreachable) {
#ifndef BRAIN_MUTANT_KOTH_BACKCORNER_FLANK
                        // Reject ONLY backwards dead corners behind own spawn (preserves all wide lateral/deep flanks!).
                        const bool behind_spawn =
                            (wd_sp_oz != kWalkUnreachable &&
                             static_cast<int>(wd_lz_oz) > static_cast<int>(wd_sp_oz) + 15);
                        const bool behind_me =
                            (wd_mz_oz != kWalkUnreachable &&
                             static_cast<int>(wd_lz_oz) > static_cast<int>(wd_mz_oz) + 15);
                        if (behind_spawn && behind_me) continue;
#else
                        (void)wd_sp_oz;
#endif
                        if (wd_mz_oz != kWalkUnreachable && wd_lz_oz < wd_mz_oz) {
                            koth_fwd_bonus = detail::clampf(
                                static_cast<float>(wd_mz_oz - wd_lz_oz) * (0.45f / 40.0f), 0.0f, 0.45f);
                        }
                    }
                }
                const auto* lzd = graph_->zone(lz);
                if (!lzd) continue;
                const Vec3f lc{lzd->center[0], lzd->center[1], lzd->center[2]};
                float lat = 0.0f;
                if (clen > 1.0f) {
                    lat = std::fabs((lc.x - a_pt.x) * cy - (lc.y - a_pt.y) * cx) / clen;
                } else {
                    lat = std::sqrt(detail::dist2d_sq(lc, ob_pos));
                }
                if (lat < 450.0f) continue;
                const float age_fac = detail::clampf(static_cast<float>(unseen_ms) * (1.0f / 30000.0f), 0.4f, 1.5f);
                const float lat_fac = detail::clampf(lat * (1.0f / 900.0f), 0.5f, 1.4f);
                const uint32_t h = (static_cast<uint32_t>(bot_ent) * 2654435761u) ^ (static_cast<uint32_t>(lz) * 40503u);
                const float sc = (age_fac * 1.4f + lat_fac + 0.5f * belief_->zone_centrality(lz) +
                                  koth_fwd_bonus + static_cast<float>((h >> 24) & 31u) * 0.01f) /
                                 (1.0f + 0.008f * static_cast<float>(wd_me));
                if (sc <= best_sc) continue;
                // Friendly presence == 0 (physical within 300 u)
                if (near_mate_cnt(lc, lz, 300.0f * 300.0f) > 0) continue;
                Vec3f proj_lc = lc;
                if (floor_project_ != nullptr && !floor_project_(lc, proj_lc, floor_project_user_)) {
                    if (!(lzd->cover_count > 0u &&
                          floor_project_(Vec3f{lzd->cover_pos[0][0], lzd->cover_pos[0][1], lzd->cover_pos[0][2]},
                                         proj_lc, floor_project_user_))) {
                        continue;
                    }
                }
                best_sc = sc;
                out.ok = true;
                out.is_flank_probe = true;
                out.zone_id = lz;
                out.pos = proj_lc;
                out.score = 77.0f + detail::clampf(sc * 2.5f, 0.0f, 5.0f);
            }
            if (out.ok) return out;
        }

        // Geodesic Frontline Corridor Cutoff (O(1) Brandes centrality + walk_time_ds slack <= 1.25x)
        if (oz >= Z) return out;
        const uint16_t base_wd = (en_front < Z && en_front != oz) ? graph_->walk_time_ds(en_front, oz) : kWalkUnreachable;
        float best_sc = -1e9f;
        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const uint8_t cz = static_cast<uint8_t>(zi);
            if (cz == oz || spawn_excl[cz] != 0u) continue;
            if (violates_dom_guard(cz) || is_bad_zone(b, cz, in.now_ms)) continue;
            const uint16_t wd_me = (cz == mz) ? 0u : graph_->walk_time_ds(mz, cz);
            if (wd_me == kWalkUnreachable) continue;
            const auto* czd = graph_->zone(cz);
            if (!czd) continue;
            const Vec3f cc{czd->center[0], czd->center[1], czd->center[2]};
            if (detail::dist2d_sq(cc, ob_pos) < 480.0f * 480.0f) continue;

            if (blitz_forward_screen && fdir_ok) {
                // WS4.1 WaW Blitzkrieg Surge: push +2 Ring-2 screeners 400..800 u forward toward enemy's next flag!
                const float fwd = (cc.x - ob_pos.x) * fdir.x + (cc.y - ob_pos.y) * fdir.y;
                if (fwd < 400.0f || fwd > 950.0f) continue;
                const float peer_pen = static_cast<float>(mate_z_occ[cz]) * 0.65f;
                const float sc = (1.10f + 0.80f * belief_->zone_centrality(cz) +
                                  0.40f * belief_->expected_enemies(ctx, cz) - peer_pen) /
                                 (1.0f + 0.008f * static_cast<float>(wd_me));
                if (sc <= best_sc) continue;
                Vec3f proj_cc = cc;
                if (floor_project_ != nullptr && !floor_project_(cc, proj_cc, floor_project_user_)) {
                    if (!(czd->cover_count > 0u &&
                          floor_project_(Vec3f{czd->cover_pos[0][0], czd->cover_pos[0][1], czd->cover_pos[0][2]},
                                         proj_cc, floor_project_user_))) {
                        continue;
                    }
                }
                best_sc = sc;
                out.ok = true;
                out.is_flank_probe = false;
                out.zone_id = cz;
                out.pos = proj_cc;
                out.score = 81.0f + detail::clampf(sc * 2.5f, 0.0f, 5.0f);
                continue;
            }

            if (en_front < Z && base_wd != kWalkUnreachable && base_wd >= 12u) {
                const uint16_t wd_ef = graph_->walk_time_ds(en_front, cz);
                const uint16_t wd_co = graph_->walk_time_ds(cz, oz);
                if (wd_ef == kWalkUnreachable || wd_co == kWalkUnreachable) continue;
                if (wd_co < 12u || wd_ef < 8u) continue;
                if (static_cast<float>(static_cast<int>(wd_ef) + static_cast<int>(wd_co)) > 1.25f * static_cast<float>(base_wd)) continue;
            } else {
                const uint16_t wd_co = graph_->walk_time_ds(cz, oz);
                if (wd_co == kWalkUnreachable || wd_co < 15u || wd_co > 95u) continue;
            }

            const float peer_pen = static_cast<float>(mate_z_occ[cz]) * 0.60f;
            const uint32_t h = (static_cast<uint32_t>(bot_ent) * 2654435761u) ^ (static_cast<uint32_t>(cz) * 40503u);
            const float sc = (0.60f + 0.80f * belief_->zone_centrality(cz) +
                              0.45f * belief_->expected_enemies(ctx, cz) - peer_pen +
                              static_cast<float>((h >> 24) & 31u) * 0.01f) /
                             (1.0f + 0.008f * static_cast<float>(wd_me));
            if (sc <= best_sc) continue;
            Vec3f proj_cc = cc;
            if (floor_project_ != nullptr && !floor_project_(cc, proj_cc, floor_project_user_)) {
                if (!(czd->cover_count > 0u &&
                      floor_project_(Vec3f{czd->cover_pos[0][0], czd->cover_pos[0][1], czd->cover_pos[0][2]},
                                     proj_cc, floor_project_user_))) {
                    continue;
                }
            }
            best_sc = sc;
            out.ok = true;
            out.is_flank_probe = false;
            out.zone_id = cz;
            out.pos = proj_cc;
            out.score = 78.0f + detail::clampf(sc * 2.8f, 0.0f, 6.0f);
        }
        return out;
    }

    int count_team_counter_flushers(int team, int8_t slot, int exclude_ent) const noexcept {
        if (team == kTeamNone || slot < 0) return 0;
        int cnt = 0;
        for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
            if (oe == exclude_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(oe)];
            if (o.active && o.alive && o.team == team && o.counter_flush_slot == slot) ++cnt;
        }
        return cnt;
    }

    // Full-3D forward multi-door room eligibility for CQC ambushers (room-mode Camper, Rat, Coward,
    // roaming Lurker / mine-carrying Demolitionist/Gremlin). Admits indoor or >=2-cover multi-door rooms
    // across the full 3D graph (zero 2D strip restriction), rescuing downhill ground-floor buildings while
    // rejecting true underground tunnels and 1-door closets/dead-end perches.
    bool is_cqc_ambush_room_eligible(uint8_t z) const noexcept {
        if (!graph_ || z >= graph_->zone_count()) return false;
        const auto* zd = graph_->zone(z);
        if (!zd) return false;
        if (subterranean_zone_mask_[z] != 0u && !has_flush_outdoor_exit(z)) return false;
        if (indoor_zone_mask_[z] == 0u && zd->cover_count < 2u) return false;
#ifndef BRAIN_MUTANT_W3_ALLOWS_ONE_DOOR_CLOSET
        if (walk_deg_[z] < 2u || is_dead_end_perch_zone(z, false, false)) return false;
#else
        if (is_dead_end_perch_zone(z, false, false)) return false;
#endif
        return true;
    }

    // Require TDM holdout zones to watch an active/high-traffic lane (never blind back-alley hedges!).
    // For is_cqc_ambush, enforce full-3D multi-door room eligibility first (admits central rooms like Arkaden Mall/Burger Town).
    bool is_active_tdm_holdout_lane(uint8_t z, int ctx, bool is_cqc_ambush) const noexcept {
        if (!graph_ || !belief_ || z >= graph_->zone_count()) return false;
        if (is_cqc_ambush && !is_cqc_ambush_room_eligible(z)) return false;
        const uint32_t Z = graph_->zone_count();
        const bool vant_on = belief_->vantages_active();
        for (uint32_t tz = 0u; tz < Z; ++tz) {
            if (tz == z) continue;
            float vis = graph_->threat_vis_frac(z, static_cast<uint8_t>(tz));
            if (vant_on) {
                const float wv = belief_->btc1()->max_window_vis(static_cast<uint16_t>(z), static_cast<uint16_t>(tz));
                if (wv > vis) vis = wv;
            }
            if (vis < 0.15f) continue;
            if (belief_->zone_centrality(static_cast<uint8_t>(tz)) >= kTdmActiveLaneCentMin) return true;
            if (ctx >= 0 && belief_->expected_enemies(ctx, static_cast<uint8_t>(tz)) >= kTdmActiveLaneEmin) return true;
        }
        if (is_cqc_ambush) {
            const auto exs = graph_->exit_slice(z);
            bool watches_active_exit = false;
            for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                const auto& ex = exs.first[ei];
                if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= Z || ex.to_zone == z) continue;
                if (belief_->zone_centrality(ex.to_zone) >= kTdmActiveLaneCentMin ||
                    (ctx >= 0 && belief_->expected_enemies(ctx, ex.to_zone) >= kTdmActiveLaneEmin)) {
                    watches_active_exit = true;
                }
            }
            if (watches_active_exit) {
                return true;
            }
        }
        return false;
    }

    // Honest belief/gunfire gate for Heavy & Marksman 5-6 s mid-lane posts (never holds empty rooms).
    bool has_tdm_lane_enemy_signal(uint8_t z, int ctx, const BotState& b, const BotBrainIn& in) const noexcept {
        if (!graph_ || !belief_ || z >= graph_->zone_count()) return false;
        if (in.has_ear_cue && (in.now_ms - in.ear_cue_ms) <= 3500) return true;
        if ((in.now_ms - b.last_personal_combat_ms) <= 4000) return true;
        if (ctx < 0) return false;
        const uint32_t Z = graph_->zone_count();
        const bool vant_on = belief_->vantages_active();
        for (uint32_t tz = 0u; tz < Z; ++tz) {
            if (tz == z) continue;
            float vis = graph_->threat_vis_frac(z, static_cast<uint8_t>(tz));
            if (vant_on) {
                const float wv = belief_->btc1()->max_window_vis(static_cast<uint16_t>(z), static_cast<uint16_t>(tz));
                if (wv > vis) vis = wv;
            }
            if (vis >= 0.12f && belief_->expected_enemies(ctx, static_cast<uint8_t>(tz)) >= kTdmLaneSupportEmin) {
                return true;
            }
        }
        const auto exs = graph_->exit_slice(z);
        for (std::size_t ei = 0u; ei < exs.second; ++ei) {
            const uint8_t tz = exs.first[ei].to_zone;
            if (tz < Z && tz != z && belief_->expected_enemies(ctx, tz) >= kTdmLaneSupportEmin) {
                return true;
            }
        }
        return false;
    }

    // 3.5.1: Forward-Sightline Bunker Exemption.
    // Enclosed indoor roofed sill window (pie >= 160) with a strictly forward high-traffic sightline:
    // vis >= 0.50, (cent >= 0.30 || E >= 0.15), AND wd(spawn_z, tz) > wd(spawn_z, z) + 20 ds (looks outward, never into spawn!).
    bool zone_has_mid_sill_window(uint8_t spawn_z, uint8_t z, int ctx) const noexcept {
        if (!belief_ || !graph_ || !belief_->vantages_active() || z >= graph_->zone_count()) return false;
        if (indoor_zone_mask_[z] == 0u || graph_->zone(z)->sky_exposure > 0.35f) return false;
        const auto* btc1 = belief_->btc1();
        const std::size_t vn = btc1->zone_vantage_count(static_cast<uint16_t>(z));
        if (vn == 0u) return false;
        const auto* vp = btc1->zone_vantage_data(static_cast<uint16_t>(z));
        if (!vp) return false;
        const uint32_t Z = graph_->zone_count();
        const uint16_t wd_sp_z = (spawn_z < Z)
            ? ((spawn_z == z) ? 0u : graph_->walk_time_ds(spawn_z, z))
            : kWalkUnreachable;
        if (wd_sp_z == kWalkUnreachable) return false;
        const uint16_t req_flags = botbtc1::kVantageFlagRoofShelter | botbtc1::kVantageFlagSillCover;
        for (std::size_t vi = 0u; vi < vn; ++vi) {
            const auto& post = vp[vi];
            if ((post.flags & req_flags) != req_flags) continue;
            if (post.pie_score_u8 < 160u) continue;
            const auto* tgts = btc1->vantage_targets(post);
            if (!tgts) continue;
            for (uint16_t k = 0u; k < post.vis_count; ++k) {
                if (tgts[k].vis_frac < 0.50f) continue;
                const uint16_t tz16 = tgts[k].target_zone;
                if (tz16 >= Z || tz16 == z) continue;
                const uint8_t tz = static_cast<uint8_t>(tz16);
                const bool high_traffic =
                    (belief_->zone_centrality(tz) >= 0.30f) ||
                    (ctx >= 0 && belief_->expected_enemies(ctx, tz) >= 0.15f);
                if (!high_traffic) continue;
                const uint16_t wd_sp_tz = (spawn_z == tz) ? 0u : graph_->walk_time_ds(spawn_z, tz);
                if (wd_sp_tz != kWalkUnreachable && wd_sp_tz > static_cast<uint16_t>(wd_sp_z + 20u)) {
                    return true;
                }
            }
        }
        return false;
    }

    void build_tdm_holdout_skip_mask(const BotState& b, int ctx, int32_t now_ms, bool is_cqc_ambush,
                                     const std::array<uint8_t, 256>& spawn_excl,
                                     std::array<uint8_t, 256>& out_skip) const noexcept {
        out_skip.fill(0u);
        if (!graph_ || !graph_->loaded()) return;
        const uint32_t Z = graph_->zone_count();
#ifndef BRAIN_MUTANT_T2_TDM_NO_SPAWN_EXCLUSION
        const bool allow_edge_sill =
            (b.prof.archetype == ARCH_SNIPER || b.prof.archetype == ARCH_CAMPER || b.prof.archetype == ARCH_MARKSMAN ||
             is_tdm_opportunistic_peeker(b.prof.archetype));
#ifdef BRAIN_MUTANT_REV35_NO_BUNKER_EXEMPT
        uint16_t spawn_max_wd = 0u;
        if (allow_edge_sill && b.spawn_zone < Z) {
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint16_t wd = graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(zi));
                if (wd != kWalkUnreachable && wd > spawn_max_wd) spawn_max_wd = wd;
            }
        }
        const uint16_t edge_sill_min_wd = static_cast<uint16_t>(0.22f * static_cast<float>(spawn_max_wd));
#else
        const uint16_t edge_sill_min_wd = 8u;
#endif
#endif
        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (is_bored_holdout_zone(b, z, now_ms) || is_bad_zone(b, z, now_ms)) {
                out_skip[z] = 1u;
                continue;
            }
#ifndef BRAIN_MUTANT_T2_TDM_NO_SPAWN_EXCLUSION
            if (spawn_excl[z] != 0u) {
                bool admit_sill = false;
                if (!is_cqc_ambush && allow_edge_sill && b.spawn_zone < Z && z != b.spawn_zone) {
                    const uint16_t wd_sp = graph_->walk_time_ds(b.spawn_zone, z);
                    if (wd_sp != kWalkUnreachable && wd_sp >= edge_sill_min_wd &&
                        zone_has_mid_sill_window(b.spawn_zone, z, ctx)) {
                        admit_sill = true;
                    }
                }
                if (!admit_sill) {
                    out_skip[z] = 1u;
                    continue;
                }
            }
            if (!is_cqc_ambush && subterranean_zone_mask_[z] != 0u) {
                out_skip[z] = 1u;
                continue;
            }
            if (is_cqc_ambush && !is_cqc_ambush_room_eligible(z)) {
                out_skip[z] = 1u;
                continue;
            }
            if (!is_active_tdm_holdout_lane(z, ctx, is_cqc_ambush)) {
                out_skip[z] = 1u;
                continue;
            }
#else
            (void)spawn_excl;
            (void)ctx;
            (void)is_cqc_ambush;
#endif
        }
    }

    // Component 3: Unified per-zone teammate crowding array for BeliefEngine::query_hunt.
    // Counts each living teammate ONCE per cluster if physically in the cluster (<= 30 ds, excluding my_z so
    // spawn clusters don't discount spawn) OR currently targeting that cluster (last_decision.target_zone <= 30 ds).
    void build_tdm_ally_cluster_counts(int team, int exclude_ent, uint8_t my_z,
                                       std::array<uint8_t, 256>& out_counts) const noexcept {
        out_counts.fill(0u);
        if (!graph_ || !graph_->loaded() || team == kTeamNone) return;
        const uint32_t Z = graph_->zone_count();
        for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
            if (oe == exclude_ent) continue;
            const BotState& o = bots_[static_cast<std::size_t>(oe)];
            if (!o.active || !o.alive || o.team != team) continue;
            const bool has_phys = (o.my_zone < Z && o.my_zone != my_z);
            const uint8_t otz = (o.last_decision.valid && o.last_decision.target_zone < Z)
                ? o.last_decision.target_zone : kNoZone;
            if (!has_phys && otz >= Z) continue;
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint8_t z = static_cast<uint8_t>(zi);
                const bool phys_in = has_phys &&
                    (o.my_zone == z || graph_->walk_time_ds(o.my_zone, z) <= kTdmHuntClusterDs);
                const bool tgt_in = (otz < Z) &&
                    (otz == z || graph_->walk_time_ds(otz, z) <= kTdmHuntClusterDs);
                if (phys_in || tgt_in) {
                    if (out_counts[z] < 255u) ++out_counts[z];
                }
            }
        }
    }

    // Rule 1: Pure 3D Walk-Graph Opening Spread (replaces the ~450-line 2D (x,y) lane slicer!).
    // Picks a mid-band 3D walk-graph opening destination maximizing minimum walk_time_ds to teammates' active
    // opening goals (so stacked multi-floor maps like Arkaden/Terminal split cleanly across upper & lower floors).
    // Paired ROLE_WINGMAN inherits Leader.opening_goal_zone so pairs roll out together!
    void pick_3d_opening_spread(int bot_ent, BotState& b, const BotBrainIn& in, int ctx) noexcept {
        b.opening_goal_zone = kNoZone;
        b.opening_goal_until_ms = 0;
        b.opening_goal_done = true;
        if (!graph_ || !graph_->loaded() || b.spawn_zone >= graph_->zone_count()) return;
        const uint32_t Z = graph_->zone_count();
        if (Z < 3u) return;

        // If already paired as a REASON_LANE_PAIR Wingman at spawn, inherit Leader's opening_goal_zone directly!
        if (buddy_active_flag()) {
            const auto& blink = buddy_.link_of(bot_ent);
            if (blink.buddy_role == botbuddy::ROLE_WINGMAN &&
                blink.buddy_reason == botbuddy::REASON_LANE_PAIR &&
                buddy_now_u(in.now_ms) < blink.buddy_until_ms &&
                blink.buddy_ent >= 0 && blink.buddy_ent < static_cast<int>(kMaxBots)) {
                const auto& lb = bots_[static_cast<std::size_t>(blink.buddy_ent)];
                if (lb.active && lb.alive && lb.team == in.team &&
                    !lb.opening_goal_done && lb.opening_goal_zone < Z) {
                    b.opening_goal_zone = lb.opening_goal_zone;
                    b.opening_goal_until_ms = lb.opening_goal_until_ms;
                    b.opening_spawn_origin = in.origin;
                    b.opening_clock_started = lb.opening_clock_started;
                    b.opening_move_start_ms = lb.opening_move_start_ms;
                    b.opening_goal_done = false;
                    return;
                }
            }
        }

        const uint8_t spawn_z = b.spawn_zone;
        std::array<uint8_t, 256> sp_excl{};
        build_tdm_spawn_excl_mask(b, sp_excl);

        uint16_t max_wd = 0u;
        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const uint16_t wd = graph_->walk_time_ds(spawn_z, static_cast<uint8_t>(zi));
            if (wd != kWalkUnreachable && wd > max_wd) max_wd = wd;
        }
        if (max_wd < 12u) return;

        // Gather active opening goals of living teammates (pure 3D graph repulsion — zero (x,y) projection!)
        std::array<uint8_t, kMaxBots> peer_goals{};
        std::size_t peer_n = 0u;
        const bool is_teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        if (is_teambased && in.team != kTeamNone) {
            for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
                if (oe == bot_ent) continue;
                const auto& o = bots_[static_cast<std::size_t>(oe)];
                if (!o.active || !o.alive || o.team != in.team) continue;
                if (!o.opening_goal_done && o.opening_goal_zone < Z) {
                    peer_goals[peer_n++] = o.opening_goal_zone;
                }
            }
        }

        auto det_jitter = [&](uint8_t z) noexcept -> float {
            uint32_t h = static_cast<uint32_t>(match_seed_) ^
                         (static_cast<uint32_t>(bot_ent + 1) * 2654435761u) ^
                         (b.spawn_count * 2246822519u) ^
                         (static_cast<uint32_t>(z) * 3266489917u);
            h ^= (h >> 16);
            h *= 0x7feb352du;
            h ^= (h >> 15);
            return static_cast<float>(h & 1023u) * (1.0f / 1024.0f);
        };

        const uint16_t band_lo[2] = {
            static_cast<uint16_t>(std::max(10.0f, 0.25f * static_cast<float>(max_wd))),
            static_cast<uint16_t>(std::max(8.0f, 0.15f * static_cast<float>(max_wd)))
        };
        const uint16_t band_hi[2] = {
            static_cast<uint16_t>(std::max(25.0f, 0.65f * static_cast<float>(max_wd))),
            static_cast<uint16_t>(std::max(30.0f, 0.80f * static_cast<float>(max_wd)))
        };
        const float ideal_wd = 0.45f * static_cast<float>(max_wd);
        const float max_wd_den = std::max(1.0f, static_cast<float>(max_wd));

        uint8_t best_z = kNoZone;
        float best_sc = -1e9f;
        for (int pass = 0; pass < 2 && best_z >= Z; ++pass) {
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint8_t z = static_cast<uint8_t>(zi);
                if (z == spawn_z || is_bad_zone(b, z, in.now_ms)) continue;
                if (pass == 0 && sp_excl[z] != 0u) continue;
                if (walk_deg_[z] < 2u || is_dead_end_perch_zone(z, false, false)) continue;
                if (subterranean_zone_mask_[z] != 0u && b.prof.archetype != ARCH_LURKER) continue;
                const uint16_t wd = graph_->walk_time_ds(spawn_z, z);
                if (wd == kWalkUnreachable || wd < band_lo[pass] || wd > band_hi[pass]) continue;

                float sc = -0.60f * (std::fabs(static_cast<float>(wd) - ideal_wd) / max_wd_den) +
                           0.10f * static_cast<float>(std::min<uint8_t>(walk_deg_[z], 4u)) +
                           (is_enclosed_multi_door(z) ? 0.35f : 0.0f) +
                           0.25f * det_jitter(z);
                if (ctx >= 0 && belief_) {
                    sc -= 0.80f * belief_->killbox_at(ctx, z);
                }
#ifndef BRAIN_MUTANT_W2_OPENING_NO_3D_REPULSION
                if (peer_n > 0u) {
                    uint16_t min_pwd = kWalkUnreachable;
                    for (std::size_t pi = 0u; pi < peer_n; ++pi) {
                        const uint16_t pwd = (z == peer_goals[pi]) ? 0u : graph_->walk_time_ds(z, peer_goals[pi]);
                        if (pwd < min_pwd) min_pwd = pwd;
                    }
                    const float rep = (min_pwd == kWalkUnreachable)
                        ? 120.0f : std::min(120.0f, static_cast<float>(min_pwd));
                    sc += 0.045f * rep;  // up to +5.4 for distinct 3D corridors/floors!
                }
#endif
                if (sc > best_sc) {
                    best_sc = sc;
                    best_z = z;
                }
            }
        }
        if (best_z < Z) {
            b.opening_goal_zone = best_z;
            b.opening_spawn_origin = in.origin;
            b.opening_move_start_ms = in.now_ms;
#ifdef BRAIN_MUTANT_PREMATCH_BURNS_OPENING
            b.opening_clock_started = true;
            b.opening_goal_until_ms = in.now_ms + 14000;
#else
            // Component 4: fallback ceiling +30 s while frozen in prematch; lock real 14 s countdown on >32 u move!
            b.opening_clock_started = false;
            b.opening_goal_until_ms = in.now_ms + 30000;
#endif
            b.opening_goal_done = false;
        }
    }

    // Wave B W5: Lightweight per-zone/cluster teammate occupancy counter (for TDM lane spreading).
    int count_team_cluster_occupancy(int team, uint8_t target_z, uint16_t cluster_ds, int exclude_ent) const noexcept {
        if (!graph_ || team == kTeamNone || target_z >= graph_->zone_count()) return 0;
        const uint32_t Z = graph_->zone_count();
        int cnt = 0;
        for (int oe = 0; oe < static_cast<int>(kMaxBots); ++oe) {
            if (oe == exclude_ent) continue;
            const BotState& o = bots_[static_cast<std::size_t>(oe)];
            if (!o.active || !o.alive || o.team != team) continue;
            const bool here = (o.my_zone < Z) &&
                (o.my_zone == target_z || (cluster_ds > 0u && graph_->walk_time_ds(o.my_zone, target_z) <= cluster_ds));
            const bool heading = o.last_decision.valid && o.last_decision.target_zone < Z &&
                (o.last_decision.target_zone == target_z ||
                 (cluster_ds > 0u && graph_->walk_time_ds(o.last_decision.target_zone, target_z) <= cluster_ds));
            if (here || heading) ++cnt;
        }
        return cnt;
    }

    bool has_breach_partner(int bot_ent, int team, uint8_t meat_z, uint8_t stage_z) const noexcept {
        if (team == kTeamNone) return false;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == bot_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            if (breach_partner(o, meat_z, stage_z)) return true;
        }
        return false;
    }

    bool has_non_sniper_breach_partner(int bot_ent, int team, uint8_t meat_z, uint8_t stage_z) const noexcept {
        if (team == kTeamNone) return false;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == bot_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            if (o.prof.archetype == ARCH_SNIPER) continue;
            if (breach_partner(o, meat_z, stage_z)) return true;
        }
        return false;
    }

    // Designated defuser: closest living non-sniper teammate to oz (lowest walk_time_ds, tie-broken by ent).
    // Falls back to Sniper ONLY if no living non-sniper teammate exists!
    // Under sd_fix_, ready teammates strictly outrank hands-busy / bad-path / unreachable teammates so a busy/stuck
    // defuser never stalls a ready teammate from stepping in.
    static void clear_fake_defuse(BotState& b) noexcept {
        b.fake_defuse_stage = 0u;
        b.fake_defuse_tap_ms = -100000;
        b.fake_defuse_hold_until_ms = 0;
        b.fake_defuse_watch_zone = kNoZone;
        b.fake_defuse_watch_pt = Vec3f{};
        b.fake_defuse_cover_pt = Vec3f{};
    }

    bool is_fake_defuse_personality(const BotState& b) const noexcept {
#ifdef BRAIN_MUTANT_FAKE_DEFUSE_ALLOWS_RUSHER_EASY
        (void)b;
        return true;
#else
        if (!skill_sheet_) {
            if (b.prof.skill_band < 3u) return false;  // NEVER Rookie / Easy (base <= 1 -> skill_band 0..1)
        } else {
            if (botskill::sd_fake_defuse_pct(effective_skill_profile(b).game_sense) <= 0) return false;
        }
        return b.prof.archetype == ARCH_SWEAT ||
               b.prof.archetype == ARCH_RIFLEMAN ||
               b.prof.archetype == ARCH_LURKER;
#endif
    }

    bool rolls_fake_defuse(int bot_ent) const noexcept {
        // Pure deterministic hash of (match_seed_, round_index_, bot_ent) — zero side-effect on b.rng!
        uint64_t x = match_seed_ ^
                     (static_cast<uint64_t>(round_index_ + 1u) * 0x9E3779B97F4A7C15ull) ^
                     (static_cast<uint64_t>(bot_ent + 1) * 0xBF58476D1CE4E5B9ull) ^
                     0xFA4EDEF05E11D3A7ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        x = x ^ (x >> 31);
        uint32_t pct = kFakeDefuseRollPct;
        if (skill_sheet_ && bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) {
            const int32_t v32_pct = botskill::sd_fake_defuse_pct(
                effective_skill_profile(bots_[static_cast<std::size_t>(bot_ent)]).game_sense);
            pct = (v32_pct > 0) ? static_cast<uint32_t>(v32_pct) : 0u;
        }
        return (x % 100u) < pct;
    }

    bool has_close_enemy_near_bomb(int ctx, uint8_t oz, const Vec3f& bomb_pos,
                                   const botnav::belief::WatcherQuery& wq) const noexcept {
#ifdef BRAIN_MUTANT_FAKE_DEFUSE_IGNORES_CLOSE_ENEMY
        (void)ctx;
        (void)oz;
        (void)bomb_pos;
        (void)wq;
        return false;
#else
        if (!graph_ || !belief_ || ctx < 0 || oz >= graph_->zone_count()) return true;
        const uint32_t Z = graph_->zone_count();
        if (wq.ok && wq.watcher_zone < Z) {
            const auto* wzd = graph_->zone(wq.watcher_zone);
            const Vec3f wc{wzd->center[0], wzd->center[1], wzd->center[2]};
            if (graph_->walk_time_ds(oz, wq.watcher_zone) <= kFakeDefuseCloseDs ||
                detail::dist2d_sq(wc, bomb_pos) <= kFakeDefuseCloseDistSq) {
                return true;
            }
        }
        float close_mass = 0.0f;
        for (uint32_t z = 0; z < Z; ++z) {
            const uint8_t zu = static_cast<uint8_t>(z);
            const auto* zd = graph_->zone(zu);
            const Vec3f zc{zd->center[0], zd->center[1], zd->center[2]};
            if (zu == oz ||
                graph_->walk_time_ds(oz, zu) <= kFakeDefuseCloseDs ||
                detail::dist2d_sq(zc, bomb_pos) <= kFakeDefuseCloseDistSq) {
                close_mass += belief_->expected_enemies(ctx, zu);
                if (close_mass >= kFakeDefuseCloseBelief) return true;
            }
        }
        return false;
#endif
    }

    Vec3f pick_fake_defuse_cover_pt(uint8_t oz, const Vec3f& bomb_pos, const Vec3f& watch_pt) const noexcept {
        // Tuck behind bomb crate (52 u away from watcher) or tight in-zone cover within 160 u of bomb!
        const float dx = bomb_pos.x - watch_pt.x;
        const float dy = bomb_pos.y - watch_pt.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        Vec3f best = (len > 1e-3f)
            ? Vec3f{bomb_pos.x + (dx / len) * 52.0f, bomb_pos.y + (dy / len) * 52.0f, bomb_pos.z}
            : Vec3f{bomb_pos.x + 52.0f, bomb_pos.y, bomb_pos.z};
        if (graph_ && oz < graph_->zone_count()) {
            const auto* zd = graph_->zone(oz);
            best.x = detail::clampf(best.x, zd->bounds_min[0] + 18.0f, zd->bounds_max[0] - 18.0f);
            best.y = detail::clampf(best.y, zd->bounds_min[1] + 18.0f, zd->bounds_max[1] - 18.0f);
            float best_wd2 = detail::dist2d_sq(best, watch_pt);
            for (uint8_t ci = 0u; ci < zd->cover_count && ci < 4u; ++ci) {
                const Vec3f cp{zd->cover_pos[ci][0], zd->cover_pos[ci][1], zd->cover_pos[ci][2]};
                if (detail::dist2d_sq(cp, bomb_pos) > 160.0f * 160.0f) continue;
                if (std::fabs(cp.z - bomb_pos.z) > 48.0f) continue;
                const float wd2 = detail::dist2d_sq(cp, watch_pt);
                if (wd2 > best_wd2 + 16.0f * 16.0f) {
                    best_wd2 = wd2;
                    best = cp;
                }
            }
        }
        return best;
    }

    bool is_designated_defuser(int bot_ent, int team, uint8_t my_z, uint8_t oz,
                               int32_t now_ms = 0, bool my_hands_busy = false) const noexcept {
        if (team == kTeamNone || !graph_ || oz >= graph_->zone_count()) return true;
        const auto& me = bots_[static_cast<std::size_t>(bot_ent)];
        const uint16_t my_wd = (my_z < graph_->zone_count()) ? graph_->walk_time_ds(my_z, oz) : kWalkUnreachable;
        auto tier_of = [&](const BotState& s, uint16_t wd, bool hands_busy) noexcept -> int {
            int t = (s.prof.archetype == ARCH_SNIPER) ? 1 : 0;
#ifndef BRAIN_MUTANT_SD_BUSY_DEFUSER_BLOCKS_TEAM
            const bool blocked = hands_busy || s.was_bad_path || is_bad_zone(s, oz, now_ms) ||
                                 (wd == kWalkUnreachable);
            if (blocked) t += 2;
#else
            (void)wd;
            (void)hands_busy;
            (void)now_ms;
#endif
            return t;
        };
        const int my_tier = tier_of(me, my_wd, my_hands_busy);
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == bot_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            const uint16_t o_wd = (o.my_zone < graph_->zone_count()) ? graph_->walk_time_ds(o.my_zone, oz) : kWalkUnreachable;
            const int o_tier = tier_of(o, o_wd, o.last_hands_busy);
            if (o_tier < my_tier) return false;
            if (o_tier > my_tier) continue;
            if (o_wd < my_wd || (o_wd == my_wd && i < bot_ent)) return false;
        }
        return true;
    }

    struct VantagePick {
        bool     ok = false;
        uint32_t post_idx = 0u;
        uint8_t  zone_id = kNoZone;
        uint8_t  watch_zone = kNoZone;
        float    vis_frac = 0.0f;
        Vec3f    stand_pos{};
        Vec3f    look_pt{};
        int32_t  hold_cap_ms = 0;
        bool     crouch_shoot = false;
        float    score = -1e9f;
    };

    static void clear_vantage_mem(BotState& b) noexcept {
        b.vantage_burn_pos = {};
        b.vantage_burn_until_ms = {};
        b.vantage_burn_head = 0u;
        b.last_vantage_idx = 0xFFFFFFFFu;
        b.last_vantage_pos = Vec3f{};
    }

    static void record_vantage_burn(BotState& b, const Vec3f& pos, int32_t now_ms) noexcept {
        const std::size_t idx = static_cast<std::size_t>(b.vantage_burn_head & 3u);
        b.vantage_burn_pos[idx] = pos;
        b.vantage_burn_until_ms[idx] = now_ms + kVantageBurnMs;
        b.vantage_burn_head = static_cast<uint8_t>((b.vantage_burn_head + 1u) & 3u);
    }

    static bool is_vantage_burned(const BotState& b, const Vec3f& pos, int32_t now_ms) noexcept {
        for (std::size_t i = 0; i < 4u; ++i) {
            if (b.vantage_burn_until_ms[i] > now_ms &&
                detail::dist2d_sq(b.vantage_burn_pos[i], pos) <= 72.0f * 72.0f) {
                return true;
            }
        }
        return false;
    }

    float compute_vantage_blind_exposure(int ctx, uint8_t cand_z, const botbtc1::VantagePost& post,
                                         const Vec3f& watch_pt) const noexcept {
#ifdef BRAIN_MUTANT_VANTAGE_IGNORES_BLIND_SIDE
        (void)ctx;
        (void)cand_z;
        (void)post;
        (void)watch_pt;
        return 0.0f;
#else
        if (!belief_ || !graph_ || ctx < 0 || cand_z >= graph_->zone_count()) return 0.0f;
        const botnav::belief::Vec3f sp{post.stand_pos.x, post.stand_pos.y, post.stand_pos.z};
        const botnav::belief::Vec3f wp{watch_pt.x, watch_pt.y, watch_pt.z};
        // 1) Incoming enemy .btc1 v2 upstairs windows outside our 55-deg front cone!
        float blind = belief_->incoming_window_exposure(ctx, cand_z, true, sp, wp, kVantageFrontConeCos);
        // 2) Incoming .btz threat_vis from other zones outside our 55-deg front cone!
        const float fx = watch_pt.x - post.stand_pos.x;
        const float fy = watch_pt.y - post.stand_pos.y;
        const float flen = std::sqrt(fx * fx + fy * fy);
        if (flen > 1e-3f) {
            const float fnx = fx / flen;
            const float fny = fy / flen;
            const uint32_t Z = graph_->zone_count();
            for (uint32_t ez = 0; ez < Z; ++ez) {
                if (ez == cand_z) continue;
                const float e = belief_->expected_enemies(ctx, static_cast<uint8_t>(ez));
                if (e <= 1e-4f) continue;
                const float tv = graph_->threat_vis_frac(static_cast<uint8_t>(ez), cand_z);
                if (tv <= 0.0f) continue;
                const auto* ezd = graph_->zone(static_cast<uint8_t>(ez));
                const float dx = ezd->center[0] - post.stand_pos.x;
                const float dy = ezd->center[1] - post.stand_pos.y;
                const float dlen = std::sqrt(dx * dx + dy * dy);
                if (dlen > 1e-3f) {
                    const float c = (dx * fnx + dy * fny) / dlen;
                    if (c >= kVantageFrontConeCos) continue;
                }
                blind += e * tv;
            }
        }
        return blind;
#endif
    }

    VantagePick pick_vantage_post_in_zone(int bot_ent, const BotState& b, const BotBrainIn& in, int ctx,
                                          uint8_t cand_z, uint8_t forced_target_z, float eff_h,
                                          bool is_objective_duty) const noexcept {
        VantagePick best{};
        if (!belief_ || !graph_ || !belief_->vantages_active() || ctx < 0 || cand_z >= graph_->zone_count()) {
            return best;
        }
        const auto* btc1 = belief_->btc1();
        const std::size_t vn = btc1->zone_vantage_count(static_cast<uint16_t>(cand_z));
        if (vn == 0u) return best;
        const auto* vp = btc1->zone_vantage_data(static_cast<uint16_t>(cand_z));
        if (!vp) return best;
        const std::size_t base_idx = static_cast<std::size_t>(vp - btc1->vantages().data());

        // Skill-sheet seam (.6): basic window-standing ALWAYS ON inside current room (or assigned objective),
        // even at tact_offangle == 0; proactive remote seeking gated on tact_offangle > 0.
        const bool in_this_room = (cand_z == in.my_zone);
#ifdef BRAIN_MUTANT_VANTAGE_EASY_SKIP_IN_ROOM
        if (in.tact_offangle_0_100 <= 0) return best;
#else
        if (in.tact_offangle_0_100 <= 0 && !in_this_room && forced_target_z >= graph_->zone_count()) {
            return best;
        }
#endif
        const float off_w = in_this_room
            ? 1.0f
            : (0.25f + 0.75f * detail::clampf(static_cast<float>(in.tact_offangle_0_100) * 0.01f, 0.0f, 1.0f));

        // Two crisp drive knobs (.1): Boldness + Patience (with scoped-sniper / high camp_bias anchor!)
        const auto& tr = detail::traits_of(b.prof.archetype);
        const bool full_hp = (in.health >= 85);
        const float boldness = detail::clampf((b.confidence - b.pressure) * 0.01f, -1.0f, 1.0f);
        const bool sniper_anchored = (b.prof.archetype == ARCH_SNIPER || b.prof.archetype == ARCH_MARKSMAN ||
                                      tr.camp_bias >= 0.80f);
        const float h_for_pat = sniper_anchored
            ? ((eff_h < b.base_hunger + 6.0f) ? eff_h : (b.base_hunger + 6.0f))
            : eff_h;
        const float patience = detail::clampf((tr.camp_bias * 100.0f - h_for_pat) * 0.01f, -1.0f, 1.0f);

        const float gun_range = (in.gun_window_range > 1.0f) ? in.gun_window_range : 1050.0f;
        const uint32_t Z = graph_->zone_count();
        const int32_t time_bucket = (in.now_ms >= 0) ? (in.now_ms / 15000) : 0;

        for (std::size_t vi = 0u; vi < vn; ++vi) {
            const auto& post = vp[vi];
            if (is_dead_end_vantage(base_idx + vi, cand_z, post)) continue;
            const Vec3f sp{post.stand_pos.x, post.stand_pos.y, post.stand_pos.z};
            if (is_vantage_burned(b, sp, in.now_ms)) continue;
#ifndef BRAIN_MUTANT_W4_VANTAGE_CROWD_CAP_2
            // Wave B: perch/vantage cap = 1 — skip a vantage post already held/targeted by a teammate so
            // a second bot cleanly picks Window #2 instead of colliding on Window #1!
            if (in.team != kTeamNone && count_team_near_pos(in.team, sp, 96.0f, kNoZone, false, bot_ent) >= 1) {
                continue;
            }
#endif
            // Fall-damage guard (>= 128 u drop): skip tall-drop perches for hurt/casual non-objective stops.
            if ((post.flags & botbtc1::kVantageFlagHasDrop) != 0u &&
                !allow_vantage_drop_exit(in.health, in.has_target, post.drop_height_u, is_objective_duty)) {
                continue;
            }
            const auto* tgts = btc1->vantage_targets(post);
            if (!tgts || post.vis_count == 0u) continue;

            // Item 2A (Catches 2.2 & 2.3) +.2:
            // Enclosed indoor roofed sill windows (sky <= 0.35 + Roof + Sill) are NOT open-sky cranes/gazebos;
            // also widen gun reach ceiling from 1.10x to 1.25x for pie >= 160 & gun_range >= 700 u (silenced AR/SMG).
#ifdef BRAIN_MUTANT_REV22_INDOOR_SILL_FISHBOWL_BAN
            const bool is_enclosed_sill_window = false;
#else
            const bool is_enclosed_sill_window =
                (cand_z < Z) && (indoor_zone_mask_[cand_z] != 0u) &&
                (graph_->zone(cand_z)->sky_exposure <= 0.35f) &&
                ((post.flags & botbtc1::kVantageFlagRoofShelter) != 0u) &&
                ((post.flags & botbtc1::kVantageFlagSillCover) != 0u);
#endif

            // Evaluate BEST single target lane (NEVER sum over all targets — anti-fishbowl rule!)
            float best_lane = -1.0f;
            uint8_t best_tz = kNoZone;
            float best_vis = 0.0f;
            Vec3f best_look{};
            for (uint16_t k = 0u; k < post.vis_count; ++k) {
                const uint16_t tz16 = tgts[k].target_zone;
                if (tz16 >= Z || tz16 == cand_z) continue;
                const uint8_t tz = static_cast<uint8_t>(tz16);
                if (forced_target_z < Z && tz != forced_target_z) continue;
                const auto* tzd = graph_->zone(tz);
                const Vec3f tc{tzd->center[0], tzd->center[1], tzd->center[2]};
                const float dist_u = std::sqrt(detail::dist2d_sq(sp, tc));
#ifndef BRAIN_MUTANT_VANTAGE_IGNORES_GUN_REACH
                // Data-driven held-gun reach fit (zero hardcoded weapon names!):
#ifdef BRAIN_MUTANT_REV35_NO_SILENCED_REACH
                const float reach_mult = 1.10f;
#else
                const float reach_mult =
                    (is_enclosed_sill_window && post.pie_score_u8 >= 160u && gun_range >= 700.0f) ? 1.25f : 1.10f;
#endif
                if (dist_u > gun_range * reach_mult) continue;
                float fit = 1.0f;
                if (gun_range <= 550.0f) {
                    fit = (dist_u <= gun_range * 0.85f) ? 1.15f : 0.85f;
                } else if (gun_range >= 1400.0f && dist_u >= 450.0f) {
                    fit = 1.15f;
                }
#else
                (void)dist_u;
                (void)gun_range;
                const float fit = 1.0f;
#endif
                const float hot = (forced_target_z < Z)
                    ? 1.0f
                    : (belief_->expected_enemies(ctx, tz) + 0.15f * belief_->zone_centrality(tz));
                const float lane = tgts[k].vis_frac * (hot + 0.04f) * fit;
                if (lane > best_lane) {
                    best_lane = lane;
                    best_tz = tz;
                    best_vis = tgts[k].vis_frac;
                    best_look = Vec3f{tc.x, tc.y, tc.z + 50.0f};
                }
            }
            if (best_tz >= Z) continue;

            const int exp_sec = post.exposed_sector_count();
            float blind_exp = 0.0f;
            if (is_enclosed_sill_window) {
                const float fx = best_look.x - post.stand_pos.x;
                const float fy = best_look.y - post.stand_pos.y;
                const float flen = std::sqrt(fx * fx + fy * fy);
                const float fnx = (flen > 1e-3f) ? (fx / flen) : 1.0f;
                const float fny = (flen > 1e-3f) ? (fy / flen) : 0.0f;
                bool local_rear_hot = false;
                for (uint32_t ez = 0u; ez < Z; ++ez) {
                    if (ez == cand_z) continue;
                    const float e = belief_->expected_enemies(ctx, static_cast<uint8_t>(ez));
                    if (e < 0.35f) continue;
                    const auto* ezd = graph_->zone(static_cast<uint8_t>(ez));
                    const float dx = ezd->center[0] - post.stand_pos.x;
                    const float dy = ezd->center[1] - post.stand_pos.y;
                    const float dlen = std::sqrt(dx * dx + dy * dy);
                    if (dlen > 1e-3f) {
                        const float c = (dx * fnx + dy * fny) / dlen;
                        if (c >= kVantageFrontConeCos) continue;
                    }
                    const uint16_t wd_ez = graph_->walk_time_ds(cand_z, static_cast<uint8_t>(ez));
                    const bool adj_rear = (wd_ez != kWalkUnreachable && wd_ez <= 25u);
                    const bool outdoor_cross = (indoor_zone_mask_[ez] == 0u) &&
                        (graph_->threat_vis_frac(static_cast<uint8_t>(ez), cand_z) >= 0.20f);
                    if (adj_rear || outdoor_cross) {
                        local_rear_hot = true;
                        break;
                    }
                }
                if (local_rear_hot) continue;
            } else {
                blind_exp = compute_vantage_blind_exposure(ctx, cand_z, post, best_look);
            }
#ifndef BRAIN_MUTANT_VANTAGE_PICKS_EXPOSED_CRANE
            // Anti-suicide fishbowl gate: exposed balconies/cranes/gazebos (>= 4 open sectors) require clear flanks + Boldness + full HP!
            if (!is_enclosed_sill_window && exp_sec >= 4) {
                if (blind_exp >= kVantageBlindBailExp) continue;
                if (!is_objective_duty && (!full_hp || boldness < 0.20f)) continue;
            }
            const int eff_exp_sec = is_enclosed_sill_window ? std::min(exp_sec, 3) : exp_sec;
            const float pie_01 = static_cast<float>(post.pie_score_u8) * (1.0f / 255.0f);
            const float protect_bonus = 0.40f * pie_01 - 0.14f * static_cast<float>(eff_exp_sec);
#else
            (void)full_hp;
            (void)boldness;
            const float protect_bonus = 0.08f * static_cast<float>(exp_sec);
#endif
            // Twin-window variety: mild deterministic jitter across posts & 15 s buckets
            const uint32_t h = (static_cast<uint32_t>(bot_ent + 1) * 2654435761u) ^
                               (static_cast<uint32_t>(base_idx + vi + 1u) * 2246822519u) ^
                               (static_cast<uint32_t>(time_bucket) * 3266489917u);
            const float jitter = static_cast<float>(h & 63u) * 0.0005f;
            const float sc = (best_lane * 1.40f + protect_bonus - 2.20f * blind_exp) * off_w + jitter;
            if (sc > best.score) {
                best.ok = true;
                best.post_idx = static_cast<uint32_t>(base_idx + vi);
                best.zone_id = cand_z;
                best.watch_zone = best_tz;
                best.vis_frac = best_vis;
                best.stand_pos = sp;
                best.look_pt = best_look;
                best.crouch_shoot = post.can_crouch_shoot();
                // Quiet sky-perch cap (3-4 s when >= 5 exposed sectors) vs walled patience cap
                // (3-12 s default; lifts Camper/Sniper walled window cap 12 s -> 22 s) vs objective (24 s)
                int32_t cap = static_cast<int32_t>(7500.0f + 4500.0f * patience);
                if (cap < 3000) cap = 3000;
                if (cap > 12000) cap = 12000;
                if (b.prof.archetype == ARCH_CAMPER || b.prof.archetype == ARCH_SNIPER) {
                    int32_t cs_cap = static_cast<int32_t>(14000.0f + 8000.0f * patience);
                    if (cs_cap < 12000) cs_cap = 12000;
                    if (cs_cap > 22000) cs_cap = 22000;
                    cap = cs_cap;
                }
                if (is_objective_duty) cap = kVantageObjectiveCapMs;
#ifndef BRAIN_MUTANT_VANTAGE_NO_SKY_PERCH_CAP
                if (exp_sec >= 5 && !is_objective_duty && !is_enclosed_sill_window) cap = kVantageSkyPerchCapMs;
#endif
                best.hold_cap_ms = cap;
                best.score = sc;
            }
        }
        return best;
    }

    // Universal 3D graph room picker for TDM CQC ambushers
    // (room-mode Camper, Corner Rat, Coward). Strongly prefers genuinely enclosed/roofed indoor 2-4 door
    // rooms over wide-open outdoor streets (keeping outdoor cover only as fallback on pure-outdoor maps),
    // scores incoming approach pressure with max_adj_e (matching roam_ambush_room_live_and_central),
    // penalizes high e_self (enemies already inside), wide-open walk_deg>=5 hubs, dead spawn-side edge rooms,
    // and hot meatgrinders (killbox/attrition).
    uint8_t pick_tdm_cqc_ambush_room(int bot_ent, const BotState& b, const BotBrainIn& in,
                                     uint8_t mz, int ctx, uint16_t max_wd,
                                     const uint8_t* skip_mask, std::size_t skip_len) const noexcept {
        if (!graph_ || !belief_ || ctx < 0 || mz >= graph_->zone_count()) return kNoZone;
        const uint32_t Z = graph_->zone_count();
        uint16_t max_sp_wd = 0u;
        if (b.spawn_zone < Z) {
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint16_t wd = (zi == b.spawn_zone) ? 0u : graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(zi));
                if (wd != kWalkUnreachable && wd > max_sp_wd) max_sp_wd = wd;
            }
        }
        float best_sc = -1.0f;
        uint8_t best_z = kNoZone;
        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (skip_mask && z < skip_len && skip_mask[z] != 0u) continue;
            if (!is_cqc_ambush_room_eligible(z)) continue;
            if (is_bad_zone(b, z, in.now_ms)) continue;
            const uint16_t wd_my = (z == mz) ? 0u : graph_->walk_time_ds(mz, z);
            if (wd_my == kWalkUnreachable || wd_my > max_wd) continue;
            const auto* zd = graph_->zone(z);
            const Vec3f zc{zd->center[0], zd->center[1], zd->center[2]};
            if (in.team != kTeamNone && count_team_near_pos(in.team, zc, 140.0f, z, true, bot_ent) >= 1) {
                continue;
            }
            const float cent_z = belief_->zone_centrality(z);
            const float e_self = belief_->expected_enemies(ctx, z);
            float max_adj_e = 0.0f;
            float adj_e_sum = 0.0f;
            float max_adj_cent = 0.0f;
            const auto exs = graph_->exit_slice(z);
            for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                const auto& ex = exs.first[ei];
                if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= Z || ex.to_zone == z) continue;
                const float ae = belief_->expected_enemies(ctx, ex.to_zone);
                if (ae > max_adj_e) max_adj_e = ae;
                adj_e_sum += ae;
                const float ac = belief_->zone_centrality(ex.to_zone);
                if (ac > max_adj_cent) max_adj_cent = ac;
            }
            const float traffic = 0.55f * cent_z + 0.45f * max_adj_cent;
            float sp_frac = 0.50f;
            if (b.spawn_zone < Z && max_sp_wd > 0u) {
                const uint16_t wd_sp = (z == b.spawn_zone) ? 0u : graph_->walk_time_ds(b.spawn_zone, z);
                if (wd_sp != kWalkUnreachable) {
                    sp_frac = static_cast<float>(wd_sp) / static_cast<float>(max_sp_wd);
                }
            }
#ifdef BRAIN_MUTANT_W31_CQC_PICKS_OUTDOOR_STREET
            // Negative mutant: weak +0.20 indoor bonus, sums all neighbors, rewards e_self -> picks outdoor street hubs!
            const float room_q = 1.0f +
                ((indoor_zone_mask_[z] != 0u) ? 0.20f : 0.0f) +
                ((zd->cover_count >= 2u) ? 0.15f : 0.0f) +
                ((walk_deg_[z] >= 3u) ? 0.10f : 0.0f);
            const float approach_sig = std::min(e_self + adj_e_sum, 1.5f);
            const float self_occ_pen = 0.0f;
#else
            (void)adj_e_sum;
            const bool is_indoor = (indoor_zone_mask_[z] != 0u);
            const float sky = detail::clampf(zd->sky_exposure, 0.0f, 1.0f);
            float encl_mult = 0.25f * (1.15f - 0.70f * sky);  // outdoor fallback only when no indoor rooms exist
            if (is_indoor && sky <= 0.35f) {
                encl_mult = 1.65f * (1.0f - 0.40f * sky);     // genuinely enclosed/roofed indoor ambush room
            } else if (is_indoor || sky <= 0.55f) {
                encl_mult = 0.85f;                            // semi-covered porch / partial roof
            }
            const uint8_t wdeg = walk_deg_[z];
            const float door_mult = (wdeg == 3u) ? 1.20f
                                  : ((wdeg == 2u || wdeg == 4u) ? 1.12f
                                  : ((wdeg == 5u) ? 0.85f : 0.60f));
            const float room_q = encl_mult * door_mult * (1.0f + ((zd->cover_count >= 2u) ? 0.15f : 0.0f));
            const float approach_sig = std::min(max_adj_e, 1.2f);
            const float self_occ_pen = 1.25f * e_self;        // penalize rooms where enemies are ALREADY inside!
#endif
            float sc = (0.35f + 1.40f * traffic + 1.60f * approach_sig) * room_q;
#ifndef BRAIN_MUTANT_W31B_HOLDOUT_OVER_TRAVELS
            // .1b: Mid-map sweet spot [0.35, 0.68]; penalize BOTH own-spawn back-edge AND deep enemy half (>0.72)
            // + stronger travel distance weight so bots arrive alive in central/2F rooms (800-1,600 u) in 6-9 s!
            if (sp_frac > 0.80f) {
                sc *= 0.12f;
            } else if (sp_frac > 0.72f) {
                sc *= 0.25f;
            } else if ((sp_frac < 0.44f || traffic < 0.35f) && max_adj_e < 0.08f) {
                sc *= 0.22f;  // dead outskirt / spawn-adjacent edge room with no nearby enemies
            } else if (sp_frac >= 0.35f && sp_frac <= 0.68f) {
                sc *= 1.35f;  // mid-map / central building band where fights actually rotate
            }
            const float travel_w = 0.010f;
            const float dist_u = std::sqrt(detail::dist2d_sq(in.origin, zc));
            const float dist_pen = 0.0006f * dist_u;
#else
            if ((sp_frac >= 0.46f && sp_frac <= 0.78f) || traffic >= 0.50f) {
                sc *= 1.35f;
            } else if ((sp_frac < 0.48f || traffic < 0.35f) && max_adj_e < 0.08f) {
                sc *= 0.22f;
            }
            const float travel_w = 0.004f;
            const float dist_pen = 0.0f;
#endif
            const float kb = belief_->killbox_at(ctx, z);
            const float att = belief_->attrition_at(ctx, z);
            sc /= (1.0f + self_occ_pen + 0.60f * kb + 0.40f * att + travel_w * static_cast<float>(wd_my) + dist_pen);
            uint64_t h = match_seed_ ^
                         (static_cast<uint64_t>(bot_ent + 1) * 0x9E3779B97F4A7C15ull) ^
                         (static_cast<uint64_t>(z + 1) * 0xBF58476D1CE4E5B9ull) ^
                         (static_cast<uint64_t>(b.spawn_count + 1u) * 0x94D049BB133111EBull);
            sc *= (0.94f + 0.12f * detail::rand01(h));
            if (sc > best_sc) {
                best_sc = sc;
                best_z = z;
            }
        }
        return best_z;
    }

    // (Blocker #6a): Check whether mz is past own spawn edge with live nearby enemy signal
    // so roaming Lurker/Demo/Gremlin don't burn their ambush + 25 s cooldown on the first dead edge room!
    bool roam_ambush_room_live_and_central(const BotState& b, const BotBrainIn& in,
                                           uint8_t mz, int ctx) const noexcept {
        if (!graph_ || !belief_ || ctx < 0 || mz >= graph_->zone_count()) return false;
        const uint32_t Z = graph_->zone_count();
        float max_adj_e = 0.0f;
        const auto exs = graph_->exit_slice(mz);
        for (std::size_t ei = 0u; ei < exs.second; ++ei) {
            const auto& ex = exs.first[ei];
            if (ex.link_kind != botnav::btz::kLinkWalk || ex.to_zone >= Z || ex.to_zone == mz) continue;
            const float ae = belief_->expected_enemies(ctx, ex.to_zone);
            if (ae > max_adj_e) max_adj_e = ae;
        }
        const float e_local = belief_->expected_enemies(ctx, mz);
        const bool recent_near_ear =
            in.has_ear_cue && in.now_ms >= in.ear_cue_ms && (in.now_ms - in.ear_cue_ms) <= 4500 &&
            in.ear_cue_zone < Z &&
            (in.ear_cue_zone == mz || graph_->walk_time_ds(mz, in.ear_cue_zone) <= 35u);
        const bool has_live_signal = ((e_local + max_adj_e) >= 0.12f) || recent_near_ear;
        if (!has_live_signal) return false;

        if (b.spawn_zone < Z) {
            uint16_t max_sp_wd = 0u;
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint16_t wd = (zi == b.spawn_zone) ? 0u : graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(zi));
                if (wd != kWalkUnreachable && wd > max_sp_wd) max_sp_wd = wd;
            }
            const uint16_t wd_sp = (mz == b.spawn_zone) ? 0u : graph_->walk_time_ds(b.spawn_zone, mz);
            const bool deep_enough =
                (max_sp_wd == 0u) ||
                (wd_sp != kWalkUnreachable && static_cast<float>(wd_sp) >= 0.46f * static_cast<float>(max_sp_wd)) ||
                (belief_->zone_centrality(mz) >= 0.40f);
            if (!deep_enough) return false;
        }
        return true;
    }

    VantagePick pick_holdout_zone_vantage(int bot_ent, const BotState& b, const BotBrainIn& in,
                                          uint8_t mz, int ctx, float eff_h, bool is_objective_duty,
                                          const uint8_t* skip_mask = nullptr, std::size_t skip_len = 0u,
                                          uint16_t max_wd_override = 0u) const noexcept {
        VantagePick best{};
        if (!belief_ || !graph_ || !belief_->vantages_active() || ctx < 0 || mz >= graph_->zone_count()) {
            return best;
        }
        const auto* btc1 = belief_->btc1();
        const uint32_t Z = graph_->zone_count();
        uint16_t max_sp_wd = 0u;
        if (is_respawn_combat_mode() && !is_objective_duty && b.spawn_zone < Z) {
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint16_t spw = (zi == b.spawn_zone) ? 0u : graph_->walk_time_ds(b.spawn_zone, static_cast<uint8_t>(zi));
                if (spw != kWalkUnreachable && spw > max_sp_wd) max_sp_wd = spw;
            }
        }
        const uint16_t max_wd = (in.tact_offangle_0_100 > 0)
            ? ((max_wd_override > 0u) ? max_wd_override : 90u)
            : 0u;
        for (uint32_t zi = 0; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (skip_mask && z < skip_len && skip_mask[z] != 0u) continue;
            if (btc1->zone_vantage_count(static_cast<uint16_t>(z)) == 0u) continue;
            const uint16_t wd = (z == mz) ? 0u : graph_->walk_time_ds(mz, z);
            if (wd == kWalkUnreachable || wd > max_wd) continue;
            if (is_bad_zone(b, z, in.now_ms)) continue;
            VantagePick vp = pick_vantage_post_in_zone(bot_ent, b, in, ctx, z, kNoZone, eff_h, is_objective_duty);
            if (!vp.ok) continue;
            const float travel_pen = 1.0f + 0.012f * static_cast<float>(wd);
            float adj_sc = vp.score / travel_pen;
#ifndef BRAIN_MUTANT_W31B_HOLDOUT_OVER_TRAVELS
            if (max_sp_wd > 0u) {
                const uint16_t wd_sp = (z == b.spawn_zone) ? 0u : graph_->walk_time_ds(b.spawn_zone, z);
                if (wd_sp != kWalkUnreachable) {
                    const float sp_frac = static_cast<float>(wd_sp) / static_cast<float>(max_sp_wd);
                    if (sp_frac > 0.80f) adj_sc *= 0.18f;
                    else if (sp_frac > 0.72f) adj_sc *= 0.35f;
                    else if (sp_frac >= 0.35f && sp_frac <= 0.68f) adj_sc *= 1.18f;
                }
            }
#endif
            if (adj_sc > best.score) {
                vp.score = adj_sc;
                best = vp;
            }
        }
        return best;
    }

    // .4 (pure 3D): Brief 4.5 s Opportunistic Window Peeks for Rifleman / Team Player / Sweat / Pointman
    // (Quickscoper stays mobile!). Zero-starvation: admits Hot (pie>=170, vis>=0.50, E>=0.15||contact) OR
    // Premier (pie>=185, vis>=0.50, cent>=0.45) enclosed roofed sill windows within <= 45 ds, team cap <= 2.
    bool pick_tdm_opportunistic_window(int bot_ent, const BotState& b, const BotBrainIn& in,
                                       uint8_t mz, int ctx,
                                       const std::array<uint8_t, 256>& hold_skip,
                                       VantagePick& out_vp, bool& out_premier) const noexcept {
        out_vp = VantagePick{};
        out_premier = false;
#ifdef BRAIN_MUTANT_REV35_NO_OPP_PEEKS
        (void)bot_ent; (void)b; (void)in; (void)mz; (void)ctx; (void)hold_skip;
        return false;
#else
        if (!belief_ || !graph_ || !belief_->vantages_active() || ctx < 0 || mz >= graph_->zone_count()) {
            return false;
        }
#ifndef BRAIN_MUTANT_REV35_QUICKSCOPER_PEEKS
        if (!is_tdm_opportunistic_peeker(b.prof.archetype)) return false;
#else
        if (!is_tdm_opportunistic_peeker(b.prof.archetype) && b.prof.archetype != ARCH_QUICKSCOPER) return false;
#endif
        if (in.team != kTeamNone && count_team_opp_peekers(in.team, bot_ent) >= 2) return false;

        const auto* btc1 = belief_->btc1();
        const uint32_t Z = graph_->zone_count();
        const float gun_range = (in.gun_window_range > 1.0f) ? in.gun_window_range : 1050.0f;
        const bool recent_contact =
            (in.has_ear_cue && in.now_ms >= in.ear_cue_ms && (in.now_ms - in.ear_cue_ms) <= 4000) ||
            ((in.now_ms - b.last_personal_combat_ms) <= 4000);
        const uint16_t req_flags = botbtc1::kVantageFlagRoofShelter | botbtc1::kVantageFlagSillCover;

        float best_sc = -1e9f;
        bool best_premier = false;
        VantagePick best{};

        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const uint8_t z = static_cast<uint8_t>(zi);
            if (hold_skip[z] != 0u || is_bad_zone(b, z, in.now_ms)) continue;
            if (indoor_zone_mask_[z] == 0u || graph_->zone(z)->sky_exposure > 0.35f) continue;
            const std::size_t vn = btc1->zone_vantage_count(static_cast<uint16_t>(z));
            if (vn == 0u) continue;
            const uint16_t wd = (z == mz) ? 0u : graph_->walk_time_ds(mz, z);
            if (wd == kWalkUnreachable || wd > 45u) continue;
            if (in.tact_offangle_0_100 <= 0 && z != mz) continue;

            const auto* vp = btc1->zone_vantage_data(static_cast<uint16_t>(z));
            if (!vp) continue;
            const std::size_t base_idx = static_cast<std::size_t>(vp - btc1->vantages().data());

            for (std::size_t vi = 0u; vi < vn; ++vi) {
                const auto& post = vp[vi];
                if ((post.flags & req_flags) != req_flags) continue;
                if (post.pie_score_u8 < 170u) continue;
                if (is_dead_end_vantage(base_idx + vi, z, post)) continue;
                const Vec3f sp{post.stand_pos.x, post.stand_pos.y, post.stand_pos.z};
                if (is_vantage_burned(b, sp, in.now_ms)) continue;
                if (in.team != kTeamNone && count_team_near_pos(in.team, sp, 96.0f, kNoZone, false, bot_ent) >= 1) {
                    continue;
                }
                const auto* tgts = btc1->vantage_targets(post);
                if (!tgts || post.vis_count == 0u) continue;

                float best_lane = -1.0f;
                uint8_t best_tz = kNoZone;
                float best_vis = 0.0f;
                Vec3f best_look{};
                bool post_is_premier = false;
                for (uint16_t k = 0u; k < post.vis_count; ++k) {
                    if (tgts[k].vis_frac < 0.50f) continue;
                    const uint16_t tz16 = tgts[k].target_zone;
                    if (tz16 >= Z || tz16 == z) continue;
                    const uint8_t tz = static_cast<uint8_t>(tz16);
                    const auto* tzd = graph_->zone(tz);
                    const Vec3f tc{tzd->center[0], tzd->center[1], tzd->center[2]};
                    const float dist_u = std::sqrt(detail::dist2d_sq(sp, tc));
#ifdef BRAIN_MUTANT_REV35_NO_SILENCED_REACH
                    const float reach_mult = 1.10f;
#else
                    const float reach_mult = (gun_range >= 700.0f) ? 1.25f : 1.10f;
#endif
                    if (dist_u > gun_range * reach_mult) continue;
                    const float ez = belief_->expected_enemies(ctx, tz);
                    const float cent = belief_->zone_centrality(tz);
                    const bool hot_ok = (ez >= 0.15f) || recent_contact;
                    const bool prem_ok = (post.pie_score_u8 >= 185u) && (cent >= 0.45f);
                    if (!hot_ok && !prem_ok) continue;
                    const float lane = tgts[k].vis_frac * (ez + 0.35f * cent + 0.08f);
                    if (lane > best_lane) {
                        best_lane = lane;
                        best_tz = tz;
                        best_vis = tgts[k].vis_frac;
                        best_look = Vec3f{tc.x, tc.y, tc.z + 50.0f};
                        post_is_premier = prem_ok;
                    }
                }
                if (best_tz >= Z) continue;

                // Local rear flank safety check (same as pick_vantage_post_in_zone)
                const float fx = best_look.x - post.stand_pos.x;
                const float fy = best_look.y - post.stand_pos.y;
                const float flen = std::sqrt(fx * fx + fy * fy);
                const float fnx = (flen > 1e-3f) ? (fx / flen) : 1.0f;
                const float fny = (flen > 1e-3f) ? (fy / flen) : 0.0f;
                bool local_rear_hot = false;
                for (uint32_t ez_i = 0u; ez_i < Z; ++ez_i) {
                    if (ez_i == z) continue;
                    const float e = belief_->expected_enemies(ctx, static_cast<uint8_t>(ez_i));
                    if (e < 0.35f) continue;
                    const auto* ezd = graph_->zone(static_cast<uint8_t>(ez_i));
                    const float dx = ezd->center[0] - post.stand_pos.x;
                    const float dy = ezd->center[1] - post.stand_pos.y;
                    const float dlen = std::sqrt(dx * dx + dy * dy);
                    if (dlen > 1e-3f && ((dx * fnx + dy * fny) / dlen) >= kVantageFrontConeCos) continue;
                    const uint16_t wd_ez = graph_->walk_time_ds(z, static_cast<uint8_t>(ez_i));
                    const bool adj_rear = (wd_ez != kWalkUnreachable && wd_ez <= 25u);
                    const bool outdoor_cross = (indoor_zone_mask_[ez_i] == 0u) &&
                        (graph_->threat_vis_frac(static_cast<uint8_t>(ez_i), z) >= 0.20f);
                    if (adj_rear || outdoor_cross) {
                        local_rear_hot = true;
                        break;
                    }
                }
                if (local_rear_hot) continue;

                const float pie_01 = static_cast<float>(post.pie_score_u8) * (1.0f / 255.0f);
                const float sc = (best_lane * 1.40f + 0.35f * pie_01) /
                                 (1.0f + 0.015f * static_cast<float>(wd));
                if (sc > best_sc) {
                    best_sc = sc;
                    best.ok = true;
                    best.post_idx = static_cast<uint32_t>(base_idx + vi);
                    best.zone_id = z;
                    best.watch_zone = best_tz;
                    best.vis_frac = best_vis;
                    best.stand_pos = sp;
                    best.look_pt = best_look;
                    best.crouch_shoot = post.can_crouch_shoot();
                    best.hold_cap_ms = kTdmOpportunisticWindowMs;
                    best.score = sc;
                    best_premier = post_is_premier && (wd <= 35u);
                }
            }
        }
        if (!best.ok) return false;
        out_vp = best;
        out_premier = best_premier;
        return true;
#endif
    }

    bool is_vantage_zone_still_safe(const BotState& b, const BotBrainIn& in, int ctx,
                                    uint8_t z, float eff_h) const noexcept {
        if (!belief_ || !belief_->vantages_active() || z >= graph_->zone_count()) return true;
        if (belief_->btc1()->zone_vantage_count(static_cast<uint16_t>(z)) == 0u) return true;
        return pick_vantage_post_in_zone(0, b, in, ctx, z, kNoZone, eff_h, false).ok;
    }

    // Spread teammates across DISTINCT adjacent approach/cover/overlook zones around oz.
    // Off (sd_fix_==false): 1-hop exit_slice(oz) (bit-identical legacy parity).
    // On  (sd_fix_==true):  scans all BTZ zones z != oz with sightline onto oz (threat_vis_frac(z, oz) > 0) within
    // short walk/drop reach (walk_time_ds(z, oz) <= kSdOverlookMaxWalkDs, naturally including one-way window drops!),
    // rewarding high ground (center.z > ob_pos_z + 60 u) & HasOverlook for overwatch/support roles while floor pushers
    // prefer ground lanes. When bots_tact_vantages is ON, replaces the temporary wdrop band-aid with .btc1 v2 vantages!
    bool pick_spread_perimeter_zone(uint8_t oz, int team, int exclude_ent, uint8_t my_z,
                                    int bot_ent, bool prefer_cover,
                                    uint8_t& out_z, Vec3f& out_pos,
                                    bool prefer_highground = false,
                                    float ob_pos_z = 0.0f,
                                    bool require_sightline = false,
                                    int32_t now_ms = 0,
                                    bool* out_vantage_ok = nullptr,
                                    uint32_t* out_vantage_idx = nullptr,
                                    int32_t* out_vantage_hold_cap = nullptr,
                                    bool* out_vantage_crouch_shoot = nullptr,
                                    float gun_window_range = 1050.0f,
                                    int32_t tact_offangle_0_100 = 50,
                                    int32_t health = 100,
                                    bool is_objective_duty = false,
                                    bool is_last_alive = false) const noexcept {
        if (out_vantage_ok) *out_vantage_ok = false;
        if (out_vantage_idx) *out_vantage_idx = 0u;
        if (out_vantage_hold_cap) *out_vantage_hold_cap = 0;
        if (out_vantage_crouch_shoot) *out_vantage_crouch_shoot = false;
        if (!graph_ || oz >= graph_->zone_count()) return false;
        const uint32_t Z = graph_->zone_count();
        const bool vantages_on = belief_ && belief_->vantages_active();
        uint8_t best_z = kNoZone;
        int32_t best_cost = 0x7FFFFFFF;
#ifndef BRAIN_MUTANT_SD_PERIMETER_NO_HIGHGROUND
        {
            const auto& me = bots_[static_cast<std::size_t>(bot_ent)];
            const int ctx = belief_ ? belief_->context_for_ent(bot_ent) : -1;
            const float ref_z = ob_pos_z;
            const botnav::btz::BtzExitDisk* best_wdrop = nullptr;
            VantagePick best_vp{};
            float best_vis = 0.0f;
            BotBrainIn tmp_in{};
            tmp_in.now_ms = now_ms;
            tmp_in.my_zone = my_z;
            tmp_in.health = health;
            tmp_in.gun_window_range = gun_window_range;
            tmp_in.tact_offangle_0_100 = tact_offangle_0_100;
            for (uint32_t zi = 0; zi < Z; ++zi) {
                const uint8_t az = static_cast<uint8_t>(zi);
                if (az == oz) continue;
                const auto* azd = graph_->zone(az);
                const float vis = graph_->threat_vis_frac(az, oz);
                const bool is_hg = (azd->center[2] > ref_z + 60.0f);
                // When bots_tact_vantages is ON: use honest .btc1 v2 Vantage Posts & drop the temporary wdrop band-aid!
                // When bots_tact_vantages is OFF: keep wdrop intact for 100% bit-identical baseline parity.
                const botnav::btz::BtzExitDisk* wdrop = nullptr;
                VantagePick vp{};
                if (vantages_on && ctx >= 0) {
                    vp = pick_vantage_post_in_zone(bot_ent, me, tmp_in, ctx, az, oz, me.hunger, is_objective_duty);
                } else if (is_hg) {
                    const auto az_ex = graph_->exit_slice(az);
                    for (std::size_t ei = 0; ei < az_ex.second; ++ei) {
                        const auto& ex = az_ex.first[ei];
                        if (ex.to_zone == oz &&
                            (ex.link_kind == botnav::btz::kLinkDrop ||
                             ex.link_kind == botnav::btz::kLinkPane ||
                             ex.link_kind == botnav::btz::kLinkRunOff)) {
                            wdrop = &ex;
                            break;
                        }
                    }
                }
                if (vis <= 0.0f && wdrop == nullptr && !vp.ok) continue;
                const uint16_t wd_oz = graph_->walk_time_ds(az, oz);
#ifdef BRAIN_MUTANT_SD_OVERWATCH_115DS_LAZY_SPAWN
                (void)is_last_alive;
                const uint16_t max_wd_oz = (vantages_on && vp.ok && prefer_highground)
                    ? 115u : kSdOverlookMaxWalkDs;
#elif defined(BRAIN_MUTANT_SD_OVERWATCH_1VX_NO_45DS_CAP)
                (void)is_last_alive;
                const uint16_t max_wd_oz = (vantages_on && vp.ok && prefer_highground)
                    ? kSdOverwatchVantageDs : kSdOverlookMaxWalkDs;
#else
                const uint16_t max_wd_oz = is_last_alive
                    ? kSdOverwatchLastAliveDs
                    : ((vantages_on && vp.ok && prefer_highground)
                           ? kSdOverwatchVantageDs : kSdOverlookMaxWalkDs);
#endif
                if (wd_oz == kWalkUnreachable || wd_oz > max_wd_oz) continue;
                const uint16_t wd_me = (my_z < Z) ? graph_->walk_time_ds(my_z, az) : 0u;
                if (wd_me == kWalkUnreachable) continue;
                if (is_bad_zone(me, az, now_ms)) continue;
                float eff_vis = vis;
                if (wdrop != nullptr && eff_vis < 0.35f) eff_vis = 0.35f;
                if (vp.ok && vp.vis_frac > eff_vis) eff_vis = vp.vis_frac;
#ifndef BRAIN_MUTANT_SD_OVERWATCH_SLIVER_ROOFTOP
                if (wd_oz > 40u && vantages_on && vp.ok && eff_vis < 0.40f) continue;
#endif
                const int cnt = count_team_zone(team, az, exclude_ent);
                const uint32_t h = (static_cast<uint32_t>(bot_ent) * 2654435761u) ^ (static_cast<uint32_t>(az) * 40503u);
#ifdef BRAIN_MUTANT_SD_OVERWATCH_115DS_LAZY_SPAWN
                const int32_t wd_me_term = (wd_me < 250u) ? static_cast<int32_t>(wd_me) : 250;
                const int32_t wd_oz_term = static_cast<int32_t>(wd_oz) / 2;
#else
                const int32_t wd_me_term = is_objective_duty
                    ? (((wd_me < 250u) ? static_cast<int32_t>(wd_me) : 250) / 3)
                    : ((wd_me < 250u) ? static_cast<int32_t>(wd_me) : 250);
                const int32_t wd_oz_term = is_objective_duty
                    ? (static_cast<int32_t>(wd_oz) * 2)
                    : (static_cast<int32_t>(wd_oz) / 2);
#endif
                const int32_t cov_pen = (prefer_cover && azd->cover_count == 0u && !vp.ok) ? 40 : 0;
                const int32_t vis_bonus = static_cast<int32_t>(eff_vis * 45.0f);
                const bool has_ov = ((azd->flags & botnav::btz::kZoneFlagHasOverlook) != 0u);
                int32_t elev_term = 0;
                if (prefer_highground) {
                    if (is_hg) elev_term -= 110;
                    if (has_ov) elev_term -= 35;
                    if (wdrop != nullptr) elev_term -= 25;
                    if (vp.ok) elev_term -= 45 + static_cast<int32_t>(detail::clampf(vp.score * 25.0f, -20.0f, 40.0f));
                } else {
                    if (is_hg) elev_term += 65;
                    if (vp.ok && !is_hg) elev_term -= 20;
                }
                const int32_t cost = cnt * 1000 + wd_me_term + wd_oz_term + cov_pen - vis_bonus + elev_term +
                                     static_cast<int32_t>((h >> 16) & 15u);
                if (cost < best_cost) {
                    best_cost = cost;
                    best_z = az;
                    best_wdrop = wdrop;
                    best_vp = vp;
                    best_vis = vis;
                }
            }
            if (best_z < Z) {
                const auto* azd = graph_->zone(best_z);
                out_z = best_z;
                if (vantages_on && best_vp.ok) {
                    out_pos = best_vp.stand_pos;
                    if (out_vantage_ok) *out_vantage_ok = true;
                    if (out_vantage_idx) *out_vantage_idx = best_vp.post_idx;
                    if (out_vantage_hold_cap) *out_vantage_hold_cap = best_vp.hold_cap_ms;
                    if (out_vantage_crouch_shoot) *out_vantage_crouch_shoot = best_vp.crouch_shoot;
                } else if (best_wdrop != nullptr && best_vis <= 0.0f) {
                    // Stand inside the upstairs room ~32 u back from the window sill p0 so the bot overlooks oz
                    // cleanly through the window instead of staring at a back interior wall!
                    const float dx = azd->center[0] - best_wdrop->p0[0];
                    const float dy = azd->center[1] - best_wdrop->p0[1];
                    const float len = std::sqrt(dx * dx + dy * dy);
                    const float step = (len > 32.0f) ? (32.0f / len) : 0.0f;
                    out_pos = Vec3f{
                        best_wdrop->p0[0] + dx * step,
                        best_wdrop->p0[1] + dy * step,
                        azd->center[2]
                    };
                } else if (prefer_cover && azd->cover_count > 0u) {
                    out_pos = Vec3f{azd->cover_pos[0][0], azd->cover_pos[0][1], azd->cover_pos[0][2]};
                } else if (prefer_highground && ((azd->flags & botnav::btz::kZoneFlagHasOverlook) != 0u)) {
                    out_pos = Vec3f{azd->overlook[0], azd->overlook[1], azd->overlook[2]};
                } else {
                    out_pos = Vec3f{azd->center[0], azd->center[1], azd->center[2]};
                }
                return true;
            }
            if (require_sightline) return false;
        }
#else
        (void)prefer_highground;
        (void)ob_pos_z;
        (void)require_sightline;
        (void)now_ms;
        (void)vantages_on;
        (void)gun_window_range;
        (void)tact_offangle_0_100;
        (void)health;
        (void)is_objective_duty;
        (void)is_last_alive;
#endif
        const auto ex_slice = graph_->exit_slice(oz);
        for (int pass = 0; pass < 2 && best_z == kNoZone; ++pass) {
            const bool walk_only = (pass == 0);
            for (std::size_t ei = 0; ei < ex_slice.second; ++ei) {
                const auto& ex = ex_slice.first[ei];
                if (walk_only && ex.link_kind != botnav::btz::kLinkWalk) continue;
                const uint8_t az = ex.to_zone;
                if (az >= Z || az == oz) continue;
                const uint16_t wd = (my_z < Z) ? graph_->walk_time_ds(my_z, az) : 0u;
                if (wd == kWalkUnreachable) continue;
                const auto* azd = graph_->zone(az);
                const int cnt = count_team_zone(team, az, exclude_ent);
                const uint32_t h = (static_cast<uint32_t>(bot_ent) * 2654435761u) ^ (static_cast<uint32_t>(az) * 40503u);
                const int32_t wd_term = (wd < 250u) ? static_cast<int32_t>(wd) : 250;
                const int32_t cov_pen = (prefer_cover && azd->cover_count == 0u) ? 40 : 0;
                const int32_t cost = cnt * 1000 + wd_term + cov_pen + static_cast<int32_t>((h >> 16) & 15u);
                if (cost < best_cost) {
                    best_cost = cost;
                    best_z = az;
                }
            }
        }
        if (best_z >= Z) return false;
        const auto* azd = graph_->zone(best_z);
        out_z = best_z;
        if (prefer_cover && azd->cover_count > 0u) {
            out_pos = Vec3f{azd->cover_pos[0][0], azd->cover_pos[0][1], azd->cover_pos[0][2]};
        } else {
            out_pos = Vec3f{azd->center[0], azd->center[1], azd->center[2]};
        }
        return true;
    }

    int count_lower_breach_partners(int bot_ent, int team, uint8_t meat_z, uint8_t stage_z) const noexcept {
        if (team == kTeamNone) return 0;
        int rank = 0;
        for (int i = 0; i < bot_ent && i < static_cast<int>(kMaxBots); ++i) {
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team) continue;
            if (breach_partner(o, meat_z, stage_z)) {
                ++rank;
            }
        }
        return rank;
    }

    int team_alive_count(int bot_ent, int team, bool self_alive) const noexcept {
        if (team == kTeamNone) return self_alive ? 1 : 0;
        const int m = (team == kTeamAxis) ? match_.alive_axis
                    : (team == kTeamAllies) ? match_.alive_allies : 0;
        if (m > 0) return m;
        int cnt = self_alive ? 1 : 0;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == bot_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (o.active && o.alive && o.team == team) ++cnt;
        }
        return cnt;
    }

    bool has_living_teammate(int bot_ent, int team, bool self_alive) const noexcept {
        return team_alive_count(bot_ent, team, self_alive) > 1;
    }

    bool has_nearby_ally(int bot_ent, int team, uint8_t ref_zone, uint16_t max_walk_ds) const noexcept {
        if (team == kTeamNone || !graph_ || ref_zone >= graph_->zone_count()) return false;
        const uint32_t Z = graph_->zone_count();
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == bot_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team || o.my_zone >= Z) continue;
            if (graph_->walk_time_ds(o.my_zone, ref_zone) <= max_walk_ds) return true;
        }
        return false;
    }

    void broadcast_hype_ripple(int source_ent, int32_t now_ms) noexcept {
        const auto& src = bots_[static_cast<std::size_t>(source_ent)];
        if (src.team == kTeamNone) return;
        const float hype_mult = tuning_for_team(src.team).hype_mult;
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == source_ent) continue;
            auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != src.team) continue;
            const bool is_near = (src.my_zone != kNoZone && o.my_zone == src.my_zone) ||
                                 (detail::dist3d_sq(src.origin, o.origin) <= 700.0f * 700.0f);
            if (is_near) {
                o.hunger = detail::clampf(o.hunger + 12.0f * hype_mult, 0.0f, 100.0f);
                o.confidence = detail::clampf(o.confidence + 6.0f * hype_mult, 0.0f, 100.0f);
                o.last_contact_ms = now_ms;
                ++stats_.contagion_hypes;
            }
        }
    }

    void broadcast_death_shock(int victim_ent, int32_t now_ms) noexcept {
        const auto& vic = bots_[static_cast<std::size_t>(victim_ent)];
        if (vic.team == kTeamNone) return;
        const float shock_mult = tuning_for_team(vic.team).shock_mult;
        const bool living_on = living_active_flag();
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == victim_ent) continue;
            auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != vic.team) continue;
#ifndef BRAIN_MUTANT_UNC_TILTS
            if (living_on && o.prof.never_tilts) continue;
#else
            (void)living_on;
#endif
            const bool is_near = (vic.my_zone != kNoZone && o.my_zone == vic.my_zone) ||
                                 (detail::dist3d_sq(vic.origin, o.origin) <= 700.0f * 700.0f);
            if (is_near) {
                if (now_ms - o.recent_ally_death_ms <= 6000) {
                    ++o.recent_ally_deaths_n;
                } else {
                    o.recent_ally_deaths_n = 1;
                }
                o.recent_ally_death_ms = now_ms;
                const float comp = detail::traits_of(o.prof.archetype).composure;
                o.pressure = detail::clampf(o.pressure + 14.0f * shock_mult, 0.0f, 100.0f);
                if (o.recent_ally_deaths_n >= 2) {
                    o.pressure = detail::clampf(o.pressure + 20.0f * shock_mult, 0.0f, 100.0f);
                    o.confidence = detail::clampf(o.confidence - 8.0f * shock_mult * (1.0f - comp), 0.0f, 100.0f);
                    ++stats_.contagion_shocks;
                }
            }
        }
    }

    bool living_active_flag() const noexcept {
#ifdef BRAIN_MUTANT_LIVING_SWITCH_IGNORED
        return true;
#else
        return living_rework_;
#endif
    }

    bool buddy_active_flag() const noexcept {
#ifdef BRAIN_MUTANT_BUDDY_SWITCH_IGNORED
        return true;
#else
        return buddy_pairs_;
#endif
    }

    static uint32_t buddy_now_u(int32_t now_ms) noexcept {
        return (now_ms > 0) ? static_cast<uint32_t>(now_ms) : 0u;
    }

    static botbuddy::ModeKind parse_buddy_mode(const char* gt) noexcept {
        if (!gt || gt[0] == '\0') return botbuddy::MODE_TDM;
#ifdef BOTNAV_GAME_T4
        if (detail::str_ieq(gt, "war") || detail::str_ieq(gt, "tdm")) return botbuddy::MODE_TDM;
#else
        if (detail::str_ieq(gt, "war"))    return botbuddy::MODE_TDM;
#endif
        if (detail::str_ieq(gt, "conf"))   return botbuddy::MODE_KC;
        if (detail::str_ieq(gt, "dom"))    return botbuddy::MODE_DOM;
        if (detail::str_ieq(gt, "koth"))   return botbuddy::MODE_HQ;
        if (detail::str_ieq(gt, "grnd"))   return botbuddy::MODE_DZ;
        if (detail::str_ieq(gt, "sd"))     return botbuddy::MODE_SD;
        if (detail::str_ieq(gt, "sab"))    return botbuddy::MODE_SAB;
        if (detail::str_ieq(gt, "dd"))     return botbuddy::MODE_DEM;
        if (detail::str_ieq(gt, "ctf") || detail::str_ieq(gt, "ctfpro") || detail::str_ieq(gt, "oneflag")) return botbuddy::MODE_CTF;
        if (detail::str_ieq(gt, "dm"))     return botbuddy::MODE_FFA;
        if (detail::str_ieq(gt, "jugg"))   return botbuddy::MODE_FFA;  // Bug #7: FFA Juggernaut NEVER pairs Buddies!
        if (detail::str_ieq(gt, "gun"))    return botbuddy::MODE_GUNGAME;
        if (detail::str_ieq(gt, "oic"))    return botbuddy::MODE_OIC;
        if (detail::str_ieq(gt, "infect")) return botbuddy::MODE_INFECT;
#ifdef BOTNAV_GAME_T4
        if (detail::str_ieq(gt, "twar"))   return botbuddy::MODE_TWAR;
#endif
        return botbuddy::MODE_TDM;
    }

    void sync_buddy_config() noexcept {
        botbuddy::BuddyConfig cfg{};
        cfg.buddy_pairs_enabled = buddy_active_flag();
        cfg.buddy_human_enabled = buddy_human_;
        // Bug #7: IW5 sets level.teambased=1 in FFA Juggernaut (jugg); exclude FFA scoring modes!
        cfg.is_teambased = ((match_.mode_flags & kModeFlagTeambased) != 0u) &&
                           !botmode::is_ffa_scoring_mode(mode_id_);
        cfg.mode = buddy_mode_;
        // wire Difficulty v3.2 skill scaling & pure 3D REASON_LANE_PAIR cap
        cfg.skill_scaling_enabled = skill_sheet_;
        cfg.lane_pair_cap = (cfg.buddy_pairs_enabled && cfg.is_teambased)
            ? ((chemistry_ == CHEM_TACTICAL_CROSSFIRE || chemistry_ == CHEM_SIEGE_CLASH) ? 2 : 1)
            : 0;
        buddy_.set_config(cfg);
    }

    // Bug #1: detects whether this team's own CTF flag is currently home (zero wallhack; reads public objectives).
    bool ctf_own_flag_home(int team) const noexcept {
        if (mode_id_ == botmode::MODE_ONEFLAG || team == kTeamNone) return true;
        for (uint32_t j = 0; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind == OBJ_COLLECT_ITEM && ob.owner_team == team &&
                (ob.obj_flags & kObjFlagEnemyOnly) == 0u) {
                return false;  // our flag is dropped away from home
            }
            if (ob.kind == OBJ_ESCORT_CARRIER && ob.owner_team != team && ob.owner_team != kTeamNone) {
                return false;  // enemy carrier is holding our flag
            }
        }
        return true;
    }

    // Builds HumanContext for Mode Strategies & Tactical Utility from explicit setter or synced BuddySlotMeta human slots.
    botmode::HumanContext build_human_context(int team, const Vec3f& bot_pos) const noexcept {
        const int idx = detail::team_to_ctx(team);
        if (idx >= 0 && idx < 2 && human_ctx_[static_cast<std::size_t>(idx)].present) {
            return human_ctx_[static_cast<std::size_t>(idx)];
        }
        botmode::HumanContext hc{};
        for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
            const auto& hb = bots_[static_cast<std::size_t>(e)];
            if (!hb.active || !hb.alive || !hb.buddy_meta.is_human) continue;
            if (team != kTeamNone && hb.team != team) continue;
            hc.present = true;
            hc.alive = true;
            hc.same_team = true;
            hc.killstreak = hb.killstreak;
            hc.origin = botmode::Vec3f{hb.origin.x, hb.origin.y, hb.origin.z};
            hc.stealth_loadout = hb.buddy_meta.is_silenced || ((hb.buddy_meta.perks0 & 0x100u) != 0u);
            (void)bot_pos;
            break;
        }
        return hc;
    }

    bool has_human_stealth_near(int team, const Vec3f& bot_pos) const noexcept {
        const auto hc = build_human_context(team, bot_pos);
        if (!hc.present || !hc.alive || !hc.same_team || !hc.stealth_loadout) return false;
        const Vec3f hp{hc.origin.x, hc.origin.y, hc.origin.z};
        return detail::dist2d_sq(bot_pos, hp) <= 450.0f * 450.0f;
    }

    botbuddy::GraphCallbacks build_buddy_graph() const noexcept {
        botbuddy::GraphCallbacks gcb{};
        gcb.user = const_cast<BtzGraph*>(graph_);
        gcb.walk_time_ds = [](uint8_t a, uint8_t b, void* u) -> uint16_t {
            const auto* g = static_cast<const BtzGraph*>(u);
            return (g && g->loaded()) ? g->walk_time_ds(a, b) : botbuddy::kWalkUnreachable;
        };
        return gcb;
    }

    botbuddy::SlotSnap make_buddy_snap(int ent, const BotState& b, int32_t now_ms = 0) const noexcept {
        botbuddy::SlotSnap s{};
        s.ent = ent;
        s.active = b.active;
        s.alive = b.alive;
        s.is_human = b.buddy_meta.is_human;
        s.team = b.team;
        s.archetype_id = static_cast<uint8_t>(b.prof.archetype);
        s.zone = b.my_zone;
        s.origin = {b.origin.x, b.origin.y, b.origin.z};
        s.view_yaw = b.buddy_meta.view_yaw;
        s.is_sniper = (b.prof.archetype == ARCH_SNIPER || b.prof.archetype == ARCH_MARKSMAN);
        s.perks0 = b.buddy_meta.perks0;
        s.perks1 = b.buddy_meta.perks1;
        s.is_silenced = b.buddy_meta.is_silenced;
        s.is_stopped = (b.buddy_meta.speed_xy < 20.0f);
        s.is_backing_up = b.buddy_meta.is_backing_up;
        s.in_doorway = b.buddy_meta.in_doorway;
        s.loud_pushing = b.buddy_meta.loud_pushing;
        // Difficulty v3.2 skill scaling + pure 3D REASON_LANE_PAIR heading/entry/retreat fields
        const auto bsp = effective_skill_profile(b);
        s.game_sense_0_100 = bsp.game_sense;
        const uint32_t bucket2s = (now_ms > 0) ? static_cast<uint32_t>(now_ms / 2000) : 0u;
        uint64_t bh = match_seed_ ^ (static_cast<uint64_t>(ent + 1) * 0x9E3779B97F4A7C15ull) ^
                      (static_cast<uint64_t>(bucket2s) * 0xBF58476D1CE4E5B9ull);
        s.buddy_roll_0_1 = detail::rand01(bh);
        const uint32_t Z = graph_ ? graph_->zone_count() : 0u;
        if (b.last_decision.valid && b.last_decision.target_zone < Z) {
            s.target_zone = b.last_decision.target_zone;
        } else if (!b.opening_goal_done && b.opening_goal_zone < Z) {
            s.target_zone = b.opening_goal_zone;
        }
        const auto& at = detail::attack_of(b.prof.archetype);
        const float kind_e = (at.kind == botroute::Kind::kBreacher) ? 2.0f
                           : ((at.kind == botroute::Kind::kFlanker) ? 1.2f : 0.6f);
        s.entry_score = kind_e + 0.01f * bsp.game_sense;
        s.stationary_hold = b.last_decision.valid &&
                            (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                             b.last_decision.intent == INTENT_HOLDOUT_ROTATE ||
                             b.last_decision.intent == INTENT_ANTICIPATE ||
                             b.committed_site_lock || b.committed_hold_on_arrival);
        s.retreating = b.last_decision.valid &&
                       (b.last_decision.intent == INTENT_COVER_RETREAT ||
                        b.last_decision.intent == INTENT_STREAK_SHELTER);

        // Objective detection (zero extra GSC hooks: derived directly from live objectives_ & active play!)
        if (b.active && b.alive && graph_ != nullptr) {
            for (uint32_t j = 0u; j < obj_count_; ++j) {
                const auto& ob = objectives_[j];
                if (ob.kind == OBJ_NONE || ob.kind == OBJ_FRONTLINE_ANCHOR) continue;
                bool active_obj = false;
                if (ob.kind == OBJ_CAPTURE_ZONE) {
                    active_obj = (ob.owner_team != b.team || ob.owner_team == kTeamNone);
                } else if (ob.kind == OBJ_INTERACT_POINT) {
                    const bool is_def_post = (ob.obj_flags & kObjFlagDefensePost) != 0u;
                    const bool is_defuse = (ob.obj_flags & kObjFlagIsDefuse) != 0u;
                    const bool is_plant = (ob.obj_flags & kObjFlagRequiresCarrier) != 0u;
                    if (!is_def_post && (is_defuse || is_plant)) {
                        active_obj = (ob.owner_team == kTeamNone || ob.owner_team == b.team);
                    }
                } else if (ob.kind == OBJ_ESCORT_CARRIER && ob.carrier_ent == ent) {
                    active_obj = true;
                }
                if (!active_obj) continue;
                const float r = (ob.radius >= 32.0f) ? (ob.radius + 24.0f) : 96.0f;
                const bool near_pt = (detail::dist2d_sq(b.origin, ob.pos) <= r * r &&
                                      std::fabs(b.origin.z - ob.pos.z) <= botbuddy::kMaxFloorDeltaZ);
                if (near_pt || (ob.kind == OBJ_ESCORT_CARRIER && ob.carrier_ent == ent)) {
                    s.doing_objective = true;
                    s.obj_zone = (ob.zone_id < Z) ? ob.zone_id : b.my_zone;
                    break;
                }
            }
        }
        return s;
    }

    void build_buddy_snaps(std::array<botbuddy::SlotSnap, botbuddy::kMaxSlots>& out, int32_t now_ms = 0) const noexcept {
        for (uint32_t i = 0u; i < botbuddy::kMaxSlots; ++i) {
            out[i] = make_buddy_snap(static_cast<int>(i), bots_[i], now_ms);
        }
    }

    void tick_buddy(int32_t now_ms) noexcept {
        sync_buddy_config();
        std::array<botbuddy::SlotSnap, botbuddy::kMaxSlots> snaps{};
        build_buddy_snaps(snaps, now_ms);
        const auto gcb = build_buddy_graph();
        buddy_.tick_team(buddy_now_u(now_ms), snaps.data(), botbuddy::kMaxSlots, gcb);
    }

    uint8_t compute_buddy_breach_role(int bot_ent, int team, uint8_t meat_z, uint8_t stage_z) const noexcept {
        if (team == kTeamNone || bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return 0u;
        const auto make_bc = [&](int ent) noexcept -> botbuddy::BreachCandidate {
            const auto& sb = bots_[static_cast<std::size_t>(ent)];
            const auto& tr = detail::traits_of(sb.prof.archetype);
            botbuddy::BreachCandidate bc{};
            bc.ent = ent;
            bc.is_sniper = (sb.prof.archetype == ARCH_SNIPER);
            bc.is_breacher = tr.is_breacher;
            bc.lead = tr.lead;
            bc.base_hunger = tr.base_hunger;
            return bc;
        };
        const auto me = make_bc(bot_ent);
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            if (i == bot_ent) continue;
            const auto& o = bots_[static_cast<std::size_t>(i)];
            if (!o.active || !o.alive || o.team != team || o.prof.archetype == ARCH_SNIPER) continue;
            if (!breach_partner(o, meat_z, stage_z)) continue;
            const auto res = botbuddy::assign_breach_roles(me, make_bc(i));
            if (res.pointman_ent == i) return 1u;  // partner has higher archetype entry_score -> I take COVER
        }
        return 0u;  // I have highest archetype entry_score -> POINTMAN
    }

    void push_chat_event(uint8_t actor_ent, int8_t subject_ent, BrainChatKind kind,
                         uint8_t detail, int32_t now_ms) const noexcept {
        if (kind == CHAT_NONE) return;
        const std::size_t idx = (chat_head_ + chat_cnt_) % kBrainChatQueueCap;
        chat_q_[idx] = BrainChatEvent{actor_ent, subject_ent, static_cast<uint8_t>(kind), detail, now_ms};
        if (chat_cnt_ < kBrainChatQueueCap) {
            ++chat_cnt_;
        } else {
            chat_head_ = (chat_head_ + 1u) % kBrainChatQueueCap;
        }
    }

    void clear_same_team_grudges(int ent, int new_team) noexcept {
        if (ent < 0 || ent >= static_cast<int>(kMaxBots) || new_team == kTeamNone) return;
        auto& b = bots_[static_cast<std::size_t>(ent)];
        for (int o = 0; o < static_cast<int>(kMaxBots); ++o) {
            if (o == ent) continue;
            auto& ob = bots_[static_cast<std::size_t>(o)];
            if (ob.team == new_team) {
                b.grudge[static_cast<std::size_t>(o)] = 0.0f;
                ob.grudge[static_cast<std::size_t>(ent)] = 0.0f;
                if (b.last_killer_ent == o) b.last_killer_ent = -1;
                if (ob.last_killer_ent == ent) ob.last_killer_ent = -1;
                if (b.nem_ent == o) { b.nem_ent = -1; b.nem_tier = 0u; b.grudge_hunt_allowed = false; }
                if (ob.nem_ent == ent) { ob.nem_ent = -1; ob.nem_tier = 0u; ob.grudge_hunt_allowed = false; }
                if (b.mood_target_ent == o) b.mood_target_ent = -1;
                if (ob.mood_target_ent == ent) ob.mood_target_ent = -1;
            }
        }
    }

    void tick_living_bots(int32_t now_ms) noexcept {
        const bool is_teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
        const bool is_finite = (match_.mode_flags & kModeFlagFiniteLives) != 0u;

        // ---- 1. D1 Team-Wide Grudge Cap (grudge_max_, default 2) & Tier 1/2 Escalation ----
        for (uint32_t i = 0; i < kMaxBots; ++i) {
            bots_[i].grudge_hunt_allowed = false;
            bots_[i].nem_ent = -1;
            bots_[i].nem_tier = 0u;
        }
        if (grudge_on_) {
            // Find each bot's strongest eligible active enemy grudge >= 40.0f
            std::array<int, kMaxBots> best_t{};
            std::array<float, kMaxBots> best_g{};
            best_t.fill(-1);
            best_g.fill(0.0f);
            for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
                const auto& b = bots_[static_cast<std::size_t>(i)];
                if (!b.active) continue;
                for (int t = 0; t < static_cast<int>(kMaxBots); ++t) {
                    if (t == i) continue;
                    const auto& ts = bots_[static_cast<std::size_t>(t)];
                    if (!ts.active) continue;
                    if (is_teambased && b.team != kTeamNone && ts.team == b.team) continue;
                    const float gv = b.grudge[static_cast<std::size_t>(t)];
                    if (gv >= 40.0f && gv > best_g[static_cast<std::size_t>(i)]) {
                        best_g[static_cast<std::size_t>(i)] = gv;
                        best_t[static_cast<std::size_t>(i)] = t;
                    }
                }
            }
            for (int t = 0; t < static_cast<int>(kMaxBots); ++t) {
                if (!bots_[static_cast<std::size_t>(t)].active) continue;
                std::array<int, kMaxBots> hunters{};
                int nh = 0;
                for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
                    if (best_t[static_cast<std::size_t>(i)] == t) {
                        hunters[static_cast<std::size_t>(nh++)] = i;
                    }
                }
                // Insertion sort descending by grudge[t] (tie-break lower slot index)
                for (int a = 1; a < nh; ++a) {
                    const int key = hunters[static_cast<std::size_t>(a)];
                    const float kg = best_g[static_cast<std::size_t>(key)];
                    int j = a - 1;
                    while (j >= 0 && (best_g[static_cast<std::size_t>(hunters[static_cast<std::size_t>(j)])] < kg ||
                                      (best_g[static_cast<std::size_t>(hunters[static_cast<std::size_t>(j)])] == kg &&
                                       hunters[static_cast<std::size_t>(j)] > key))) {
                        hunters[static_cast<std::size_t>(j + 1)] = hunters[static_cast<std::size_t>(j)];
                        --j;
                    }
                    hunters[static_cast<std::size_t>(j + 1)] = key;
                }
#ifdef BRAIN_MUTANT_GRUDGE_CAP_IGNORED
                const int cap = nh;
#else
                const int cap = (nh < grudge_max_) ? nh : grudge_max_;
#endif
                for (int k = 0; k < cap; ++k) {
                    const int bi = hunters[static_cast<std::size_t>(k)];
                    auto& b = bots_[static_cast<std::size_t>(bi)];
                    const float gv = best_g[static_cast<std::size_t>(bi)];
                    b.grudge_hunt_allowed = true;
                    b.nem_ent = t;
                    b.nem_tier = (gv >= 75.0f) ? 2u : 1u;
                    if (b.nem_tier == 2u && (!b.grudge_escalated_emitted || b.grudge_escalated_target != t)) {
                        b.grudge_escalated_emitted = true;
                        b.grudge_escalated_target = t;
                        push_chat_event(static_cast<uint8_t>(bi), static_cast<int8_t>(t),
                                        CHAT_ESCALATE_ANGRY, 0u, now_ms);
                    }
                }
            }
        }

        // ---- 2.: Hunt-the-Streaker (bots_social_hunt, cap hunt_bots_=2) ----
        for (uint32_t i = 0; i < kMaxBots; ++i) bots_[i].streaker_target_ent = -1;
        if (hunt_on_) {
            // Evaluate opposing streaker per side (in FFA, single pass side=0)
            const int n_sides = is_teambased ? 2 : 1;
            for (int side = 0; side < n_sides; ++side) {
                const int hunt_team = is_teambased ? (side == 0 ? kTeamAxis : kTeamAllies) : kTeamNone;
                int top_s = -1;
                int32_t top_ks = hunt_streak_ - 1;
                for (int s = 0; s < static_cast<int>(kMaxBots); ++s) {
                    const auto& ss = bots_[static_cast<std::size_t>(s)];
                    if (!ss.active || !ss.alive) continue;
                    if (is_teambased && ss.team == hunt_team) continue;
                    if (ss.killstreak > top_ks) {
                        top_ks = ss.killstreak;
                        top_s = s;
                    }
                }
                if (top_s < 0) continue;
                std::array<int, kMaxBots> cands{};
                std::array<int, kMaxBots> prio{};
                int nc = 0;
                for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
                    if (i == top_s) continue;
                    const auto& b = bots_[static_cast<std::size_t>(i)];
                    if (!b.active || !b.alive) continue;
                    if (is_teambased && b.team != hunt_team) continue;
                    if (is_finite && (b.committed_site_lock || b.prof.is_bomb_carrier || b.prof.role_override == 1u)) {
                        continue;
                    }
                    const auto aid = b.prof.archetype;
                    const auto& tr = detail::traits_of(aid);
                    int sc = 50;
                    if (aid == ARCH_CAMPER || aid == ARCH_SNIPER || aid == ARCH_COWARD) sc -= 35;
                    else if (tr.is_holdout) sc -= 20;
                    else if (aid == ARCH_RUSHER || aid == ARCH_SWEAT || aid == ARCH_RAMBO || aid == ARCH_POINTMAN) sc += 25;
                    cands[static_cast<std::size_t>(nc)] = i;
                    prio[static_cast<std::size_t>(nc)] = sc;
                    ++nc;
                }
                for (int a = 1; a < nc; ++a) {
                    const int ki = cands[static_cast<std::size_t>(a)];
                    const int kp = prio[static_cast<std::size_t>(a)];
                    int j = a - 1;
                    while (j >= 0 && (prio[static_cast<std::size_t>(j)] < kp ||
                                      (prio[static_cast<std::size_t>(j)] == kp &&
                                       cands[static_cast<std::size_t>(j)] > ki))) {
                        cands[static_cast<std::size_t>(j + 1)] = cands[static_cast<std::size_t>(j)];
                        prio[static_cast<std::size_t>(j + 1)] = prio[static_cast<std::size_t>(j)];
                        --j;
                    }
                    cands[static_cast<std::size_t>(j + 1)] = ki;
                    prio[static_cast<std::size_t>(j + 1)] = kp;
                }
                const int cap = (nc < hunt_bots_) ? nc : hunt_bots_;
                for (int k = 0; k < cap; ++k) {
                    const int bi = cands[static_cast<std::size_t>(k)];
                    bots_[static_cast<std::size_t>(bi)].streaker_target_ent = top_s;
                    if (k == 0 && (hunt_announced_ent_ != top_s || top_ks >= hunt_announced_streak_ + 5)) {
                        hunt_announced_ent_ = top_s;
                        hunt_announced_streak_ = top_ks;
                        push_chat_event(static_cast<uint8_t>(bi), static_cast<int8_t>(top_s),
                                        CHAT_HUNT_START, static_cast<uint8_t>(top_ks < 255 ? top_ks : 255), now_ms);
                    }
                }
            }
        }

        // ---- 3. D2 Strictly Read-Only 7-State BotMood (10 s dwell + entry/exit deadbands) ----
        auto mood_prio = [](BotMood m) noexcept -> int {
            switch (m) {
                case MOOD_LOCKED_IN: return 6;
                case MOOD_VENDETTA:  return 5;
                case MOOD_HOT:       return 4;
                case MOOD_TILTED:    return 3;
                case MOOD_RATTLED:   return 2;
                case MOOD_COCKY:     return 1;
                default:             return 0;
            }
        };
        for (int i = 0; i < static_cast<int>(kMaxBots); ++i) {
            auto& b = bots_[static_cast<std::size_t>(i)];
            if (!b.active) continue;
#ifdef BRAIN_MUTANT_UNC_TILTS
            const bool never_tilts = false;
#else
            const bool never_tilts = b.prof.never_tilts;
#endif
            const int my_alive = is_teambased
                ? ((b.team == kTeamAxis) ? match_.alive_axis : ((b.team == kTeamAllies) ? match_.alive_allies : 0))
                : 0;
            const int opp_alive = is_teambased
                ? ((b.team == kTeamAxis) ? match_.alive_allies : ((b.team == kTeamAllies) ? match_.alive_axis : 0))
                : 0;
            const bool in_1vn_clutch = is_finite && is_teambased && b.alive && my_alive == 1 && opp_alive >= 1;
            if (in_1vn_clutch && !b.clutch_chat_emitted) {
                b.clutch_chat_emitted = true;
                push_chat_event(static_cast<uint8_t>(i), -1, CHAT_CLUTCH,
                                static_cast<uint8_t>(opp_alive < 255 ? opp_alive : 255), now_ms);
            }
            const bool bloodlust_live = b.alive && (now_ms < b.bloodlust_until_ms);
            const bool vendetta_entry = grudge_on_ && b.grudge_hunt_allowed && b.nem_ent >= 0 &&
                                        b.grudge[static_cast<std::size_t>(b.nem_ent)] >= 65.0f;
            const bool vendetta_keep  = grudge_on_ && b.grudge_hunt_allowed && b.nem_ent >= 0 &&
                                        b.grudge[static_cast<std::size_t>(b.nem_ent)] >= 40.0f;
            const bool locked_entry   = (never_tilts && (b.killstreak >= 2 || b.confidence >= b.base_conf + 10.0f || in_1vn_clutch)) ||
                                        (!never_tilts && in_1vn_clutch);
            const bool locked_keep    = in_1vn_clutch || (never_tilts && (b.killstreak >= 2 || b.confidence >= b.base_conf + 3.0f));
            const bool hot_entry      = bloodlust_live || (b.alive && b.confidence >= b.base_conf + 18.0f && b.killstreak >= 3);
            const bool hot_keep       = bloodlust_live || (b.alive && b.confidence >= b.base_conf + 8.0f);
            const bool tilted_entry   = !never_tilts && b.deathstreak >= 3 &&
                                        (b.hunger >= b.base_hunger + 10.0f || b.thin_skin >= 0.55f) &&
                                        b.confidence <= b.base_conf - 10.0f;
            const bool tilted_keep    = !never_tilts && b.deathstreak > 0 && b.confidence <= b.base_conf - 4.0f;
            const bool rattled_entry  = !never_tilts && (b.pressure >= 65.0f || b.deathstreak >= 3) &&
                                        b.confidence <= b.base_conf - 12.0f && !tilted_entry;
            const bool rattled_keep   = !never_tilts && (b.pressure >= 30.0f || b.confidence <= b.base_conf - 4.0f);
            const bool cocky_entry    = b.confidence >= b.base_conf + 12.0f && b.pressure < 25.0f;
            const bool cocky_keep     = b.confidence >= b.base_conf + 5.0f && b.pressure < 50.0f;

            BotMood want = MOOD_CALM;
            int want_tgt = -1;
            if (locked_entry)        { want = MOOD_LOCKED_IN; }
            else if (vendetta_entry) { want = MOOD_VENDETTA; want_tgt = b.nem_ent; }
            else if (hot_entry)      { want = MOOD_HOT; }
            else if (tilted_entry)   { want = MOOD_TILTED; }
            else if (rattled_entry)  { want = MOOD_RATTLED; }
            else if (cocky_entry)    { want = MOOD_COCKY; }

            const BotMood cur = b.mood;
            BotMood next = cur;
            int next_tgt = (cur == MOOD_VENDETTA) ? b.nem_ent : -1;
#ifdef BRAIN_MUTANT_MOOD_FLICKERS_NO_DWELL
            // Negative mutant: zero dwell and zero exit deadbands -> flickers immediately on boundary noise!
            next = want;
            next_tgt = want_tgt;
            (void)mood_prio;
            (void)locked_keep; (void)vendetta_keep; (void)hot_keep;
            (void)tilted_keep; (void)rattled_keep; (void)cocky_keep;
#else
            const bool hard_invalid =
                (cur == MOOD_HOT && !b.alive) ||
                (cur == MOOD_VENDETTA && !vendetta_keep) ||
                (cur == MOOD_TILTED && (never_tilts || b.deathstreak == 0)) ||
                (cur == MOOD_RATTLED && never_tilts) ||
                (cur == MOOD_LOCKED_IN && !locked_keep && !never_tilts);
            const bool dwell_done = (cur == MOOD_CALM) || (now_ms - b.mood_since_ms >= kMoodMinDwellMs);

            if (want != cur && mood_prio(want) > mood_prio(cur)) {
                // Strictly higher-priority mood may preempt immediately
                next = want;
                next_tgt = want_tgt;
            } else if (hard_invalid) {
                next = want;
                next_tgt = want_tgt;
            } else if (dwell_done && cur != MOOD_CALM) {
                bool still_valid = false;
                switch (cur) {
                    case MOOD_LOCKED_IN: still_valid = locked_keep; break;
                    case MOOD_VENDETTA:  still_valid = vendetta_keep; break;
                    case MOOD_HOT:       still_valid = hot_keep; break;
                    case MOOD_TILTED:    still_valid = tilted_keep; break;
                    case MOOD_RATTLED:   still_valid = rattled_keep; break;
                    case MOOD_COCKY:     still_valid = cocky_keep; break;
                    default:             still_valid = false; break;
                }
                if (!still_valid) {
                    next = want;
                    next_tgt = want_tgt;
                }
            }
#endif
            if (next != cur) {
                b.mood = next;
                b.mood_since_ms = now_ms;
                b.mood_target_ent = next_tgt;
                if ((now_ms - b.mood_chat_ms) >= kMoodChatCooldownMs) {
                    if (next == MOOD_HOT && b.hot_mood_emitted_streak != b.killstreak) {
                        b.hot_mood_emitted_streak = b.killstreak;
                        b.mood_chat_ms = now_ms;
                        push_chat_event(static_cast<uint8_t>(i), -1, CHAT_MOOD_HOT, 0u, now_ms);
                    } else if (next == MOOD_TILTED || next == MOOD_RATTLED) {
                        b.mood_chat_ms = now_ms;
                        push_chat_event(static_cast<uint8_t>(i), -1, CHAT_MOOD_RATTLED, 0u, now_ms);
                    }
                }
            } else if (cur == MOOD_VENDETTA) {
                b.mood_target_ent = b.nem_ent;
            }
        }
    }

    const BtzGraph*     graph_ = nullptr;
    const BeliefEngine* belief_ = nullptr;
    uint64_t            match_seed_ = 1ull;
    uint32_t            round_index_ = 0u;
    LobbyChemistry      chemistry_ = CHEM_BALANCED;
    LobbyChemistry      auto_chemistry_ = CHEM_BALANCED;
    int                 siege_blitz_team_ = kTeamAxis;
    MatchStateIn        match_{};
    std::array<ObjectiveDescriptor, kMaxObjectives> objectives_{};
    uint32_t            obj_count_ = 0u;
    TeamMoodView        team_mood_[2]{};
    float               team_mom_[2]{};
    uint8_t             top_meat_zone_[2] = {kNoZone, kNoZone};
    float               top_meat_dh_[2]{};
    std::array<bool, 2> dropped_bomb_found_{false, false};
    std::array<uint8_t, 2> dropped_bomb_zone_{kNoZone, kNoZone};
    std::array<uint8_t, 2> last_enemy_kill_zone_{kNoZone, kNoZone};
    std::array<int32_t, 2> last_enemy_kill_ms_{-100000, -100000};
    int32_t             last_team_tick_ms_ = -10000;
    std::array<BotState, kMaxBots> bots_{};
    BrainStats          stats_{};
    ShotLineFn          retreat_line_ = nullptr;  // live cover: null = off
    void*               retreat_user_ = nullptr;
    ShotLineFn          hold_line_ = nullptr;     // hold cover: null = off
    void*               hold_user_ = nullptr;
    ShotLineFn          fire_line_ = nullptr;     // low cover: null = off
    void*               fire_user_ = nullptr;
    LowCoverPtsFn       btc1_low_cover_fn_ = nullptr;  // Tactical v2.btc1 candidate provider: null = off
    void*               btc1_low_cover_user_ = nullptr;
    ShotLineFn          sky_line_ = nullptr;      // sky guns spot/line checks: null = off
    void*               sky_user_ = nullptr;
    ShotLineFn          sky_shadow_line_ = nullptr;  // bots_sky_shadow silent-craft visual spot checks: null = off
    void*               sky_shadow_user_ = nullptr;
    const botskyshadow::Bsk1Store* bsk1_ = nullptr;  // bots_sky_shadow Phase 2B .bsk1 sky-dome store: null = off
    LineKind            line_kind_ = LineKind::kHide;
    int                 line_ignore_ent_ = -1;
    SpotAuditFn         audit_ = nullptr;         // lab only: null = off
    void*               audit_user_ = nullptr;
    CoverNowFn          cover_now_ = nullptr;     // lab only: null = off
    CoverNoteFn         cover_note_ = nullptr;
    void*               cover_time_user_ = nullptr;
    botfire::UseCounters fire_uses_{};
    botfire::Counters   fire_c_{};
    bool                low_clip_reload_ = false;
    bool                gun_swap_back_ = false;
    bool                frag_past_strike_ = false;
    struct SkyKillSlot {
        int aircraft = 0;
        std::array<int, 3> kills{};
    };
    int                 sky_guns_ = 0;
    botsky::SkyList     sky_list_{};
    botsky::Places      sky_places_{};
    std::array<SkyKillSlot, botsky::SkyList::kMax> sky_kills_{};
    bool                no_empty_goal_ = false;
    bool                nearest_zone_ = false;
    bool                keep_mine_spot_ = false;
    bool                breach_wait_ = false;
    bool                hunt_spread_ = false;
    int                 route_spread_pct_ = 50;
#ifdef BOTNAV_GAME_T4
    int                 play_obj_mode_ = 0;  // 0=Normal, 1=High, 2=Slayer
#endif
    std::array<uint8_t, 256> dead_end_zone_mask_{};
    float               map_median_z_ = 0.0f;
    uint16_t            map_max_wd_ = 0u;
    std::array<uint8_t, 256> subterranean_zone_mask_{};
    std::array<uint8_t, 256> indoor_zone_mask_{};
    // Pure 3D walk-graph topology metadata (computed ONCE per map in rebuild_tdm_zone_masks)
    std::array<uint8_t, 256> walk_deg_{};
    Vec3f               map_center_xy_{};
    uint8_t             map_mid_zone_ = kNoZone;
    uint16_t            map_backbone_diam_ = 0u;
    std::array<uint8_t, 2048> vantage_dead_end_mask_{};
    std::size_t         vantage_dead_end_count_ = 0u;
    bool                sky_shadow_ = false;
    bool                hearing_v2_ = false;
    bool                living_rework_ = false;
    bool                buddy_pairs_ = false;
    bool                buddy_human_ = true;
    botbuddy::ModeKind  buddy_mode_ = botbuddy::MODE_TDM;
    botbuddy::BuddyManager buddy_{};
    // Beat 1: Difficulty v3.2 + Mode Strategies v2 + Tactical Utility v2.0 (all OFF by default except bugfixes!)
    bool                skill_sheet_ = false;
    bool                mode_strategy_ = false;
    bool                tactical_utility_ = false;
    int32_t             nade_tempo_ = 1;
    bool                play_nade_ = true;
    bool                ambush_prone_ = false;  // bots_ambush_prone (0 by default -> NEVER emits stance_pref=2)
    bool                foresight_on_ = false;  // Stage B: bots_foresight (0 by default -> 100% bit-identical OFF)
    struct OverwatchThreat {
        bool     active = false;
        uint8_t  admitted_shooter_z = kNoZone;
        uint8_t  pinned_red_z = kNoZone;
        int32_t  shooter_ent = -1;
        int32_t  expire_ms = 0;
        int32_t  last_kill_ms = -100000;
        uint8_t  kills_from_z = 0u;
    };
    static constexpr uint32_t kOverwatchThreatSlots = 6u;
    std::array<std::array<uint8_t, kMaxObjectives>, 2> committed_cappers_{};
    std::array<std::array<bool, kMaxObjectives>, 2>    human_on_obj_{};
    std::array<uint8_t, 2> en_front_zone_{kNoZone, kNoZone};
    std::array<Vec3f, 2>   frontline_dir_xy_{};
    std::array<bool, 2>    frontline_dir_valid_{false, false};
    std::array<std::array<OverwatchThreat, kOverwatchThreatSlots>, 2> overwatch_threats_{};
    // Per-team cached Green->Red visibility sums (rebuilt on demand when (oz, en_front, now_ms) changes)
    struct GreenVisCache {
        uint8_t oz = kNoZone;
        uint8_t en_front = kNoZone;
        int32_t built_ms = -100000;
        std::array<float, 256> sum_vis{};
        std::array<uint8_t, 256> top_red{};
    };
    mutable std::array<GreenVisCache, 2> green_vis_cache_{};
    mutable bool           battlefront_objs_dirty_ = true;
    int                 battlefront_v1_mask_ = 0;  // Proposal D+: bots_battlefront_v1 (0=OFF default for .bnir replay!)
    bool                obj_tactics_ = false;      // Workstreams 1-3: bots_obj_tactics (STRICTLY false default for .bnir replay!)
    ZoneOfPosFn         zone_of_pos_fn_ = nullptr;
    void*               zone_of_pos_user_ = nullptr;
    FloorProjectFn      floor_project_ = nullptr;
    void*               floor_project_user_ = nullptr;
    botmode::ModeId     mode_id_ = botmode::MODE_UNKNOWN;
    std::array<int32_t, 2> ctf_standoff_since_ms_{-1, -1};
    std::array<Vec3f, 2> ctf_home_pos_{};
    std::array<bool, 2> ctf_home_valid_{false, false};
    std::array<botmode::HumanContext, 2> human_ctx_{};
    std::array<botmode::PublicCarrierPing, 2> carrier_pings_{};
    botutil::FlashLockoutState flash_lockouts_{};
    std::array<int32_t, 2> team_opening_nades_used_{0, 0};
    bool                grudge_on_ = true;
    int                 grudge_max_ = 1;  // Component 5: cap active grudge hunters to 1/team
    bool                hunt_on_ = true;
    int                 hunt_streak_ = 5;
    int                 hunt_bots_ = 2;
    int                 hunt_announced_ent_ = -1;
    int32_t             hunt_announced_streak_ = 0;
    mutable std::array<BrainChatEvent, kBrainChatQueueCap> chat_q_{};
    mutable std::size_t chat_head_ = 0u;
    mutable std::size_t chat_cnt_ = 0u;
    bool                decision_trace_ = false;
    std::array<DecisionTrace, kMaxBots> decision_traces_{};  // for the black box only: no decision reads it
    botroute::Splitter  splitter_{};
    int32_t             cover_frame_ms_ = -1;
    uint32_t            cover_frame_traces_ = 0u;
};

#if !defined(BOTNAV_USE_SPLIT_TU) || defined(BOTNAV_TU_BRAIN_IMPL)
#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
BrainDecisionOut BrainEngine::decide_bot(int bot_ent, const BotBrainIn& in) noexcept {
    const auto finish = [&](BrainDecisionOut out) noexcept {
        step_sky_gunner(bot_ent, in, out);
        step_sky_launcher(bot_ent, in, out);
        return out;
    };
    if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots) || !graph_ ||
        !graph_->loaded() || !belief_ || !belief_->loaded()) {
        return finish(decide_normal(bot_ent, in));
    }
    auto& b = bots_[static_cast<std::size_t>(bot_ent)];
    const bool was_sky_goal = b.sky_goal_active;
    const bool was_via_goal = b.via_owned_last_tick;
    if (was_sky_goal && in.corridor_bad_path) {
        if (b.sky_goal_zone < graph_->zone_count()) record_bad_zone(b, b.sky_goal_zone, in.now_ms);
        b.sky_view.valid = false;
    }
    if (was_via_goal && in.corridor_bad_path) {
        // Leg-1 BadPath: latch via_passed immediately WITHOUT blacklisting final_target_zone!
        b.via_passed = true;
        b.via_zone = kNoZone;
        b.via_owned_last_tick = false;
    }
    if (fire_line_ == nullptr) {
        BotBrainIn own = in;
        if (was_sky_goal || was_via_goal) {
            own.corridor_arrived = false;
            own.corridor_bad_path = false;
        }
        BrainDecisionOut out = decide_normal(bot_ent, own);
        apply_via_gate_post(bot_ent, b, in, was_via_goal, out);
        return finish(out);
    }
    const bool was_on = b.fire.active();
    if (!in.alive || in.remote_or_dead) {
        b.fire.stop(in.alive ? botfire::End::kUrgent : botfire::End::kDead, in.now_ms, fire_uses_);
        b.fire.clear();
        clear_via_gate(b);
        return finish(decide_normal(bot_ent, in));
    }

    botfire::Phase phase = botfire::Phase::kAway;
    if (was_on) {
        const botfire::V3& s = b.fire.spot();
        botfire::PostIn p{};
        p.now_ms = in.now_ms;
        p.alive = true;
        p.at_spot = in.corridor_arrived && std::fabs(in.origin.z - s.z) <= 48.0f &&
                    detail::dist2d_sq(in.origin, Vec3f{s.x, s.y, s.z}) <= kFireAtSpot * kFireAtSpot;
        p.sees_enemy = in.visible_enemies > 0;
        p.target_dead = b.recent_kill_ms > b.fire_step_ms;
        p.must_reload = in.is_reloading || (in.clip_size > 0 && in.clip_ammo <= 0);
        p.protected_action = in.is_riotshield || b.goal_urgent;
        p.health = in.health;
        phase = b.fire.step(p, fire_uses_, fire_c_);
    }
    b.fire_step_ms = in.now_ms;

    BotBrainIn own = in;
#ifndef BRAIN_MUTANT_SPOT_COUNTS_AS_THE_GOAL
    if (was_on || was_sky_goal || was_via_goal) {
        own.corridor_arrived = false;
        own.corridor_bad_path = false;
    }
#endif
    BrainDecisionOut out = decide_normal(bot_ent, own);
    if (out.valid && b.last_decision_ms == in.now_ms) decide_fire_spot(bot_ent, b, in, out, was_on);

    if (b.fire.active() != was_on) {
        // Off to the spot, or back to its own goal: a new number for the mover
        ++b.goal_seq;
        if (b.goal_seq < 0x40000001u) b.goal_seq = 0x40000001u;
        trace_number(bot_ent, b.goal_seq, in.now_ms, kNumberSpot);
        if (b.fire.active()) {
            b.fire_seq = b.goal_seq;
        } else {
            b.last_decision.goal_seq = b.goal_seq;
            out.goal_seq = b.goal_seq;
        }
    }
    if (!b.fire.active() || !out.valid) {
        apply_via_gate_post(bot_ent, b, in, was_via_goal, out);
        return finish(out);
    }
    b.via_owned_last_tick = false;
    out.in_via_transit = false;

    const botfire::V3& s = b.fire.spot();
    out.goal_active = 1u;
    out.goal_seq = b.fire_seq;
    out.goal_pos = Vec3f{s.x, s.y, s.z};
    out.goal_radius = botfire::kSpotRadius;
    // Arrived and hidden: crouched. Up, and on the way: standing.
    out.stance_pref = (phase == botfire::Phase::kHidden) ? 1 : 0;
    if (b.fire.arrived()) {
        const botfire::V3& e = b.fire.enemy().feet;
        out.look_mode = botbody::kLookModeOverrideSoft;
        out.look_pt = Vec3f{e.x, e.y, e.z + kFireLookZ};
        out.has_look_pt = true;
    }
    return finish(out);
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
BrainDecisionOut BrainEngine::decide_normal(int bot_ent, const BotBrainIn& in) noexcept {
    BrainDecisionOut out{};
    if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return out;
    auto& b = bots_[static_cast<std::size_t>(bot_ent)];
    b.active = true;
    b.alive = in.alive;
    b.team = in.team;
    b.origin = in.origin;
    b.my_zone = in.my_zone;
    b.last_hands_busy = in.in_hands_busy;

    if (!in.alive || in.remote_or_dead || !graph_ || !graph_->loaded() || !belief_ || !belief_->loaded()) {
        b.was_arrived = false;
        b.was_bad_path = false;
        b.no_place = false;
        b.guarded_obj_zone = kNoZone;
        b.last_hands_busy = false;
        b.bomb_peek_next_ms = 0;
        b.bomb_peek_until_ms = 0;
        b.watched_lane_zone = kNoZone;
        b.watched_lane_until_ms = 0;
        clear_fake_defuse(b);
        clear_vantage_mem(b);
        b.sky_route_threat = botskyshadow::RouteThreat{};
        b.sky_held_hold_idx = 0xFFFFFFFFu;
        b.sky_held_hold_zone = kNoZone;
        b.wave_stage_until_ms = 0;
        b.wave_stage_done_until_ms = 0;
        b.wave_stage_obj_slot = -1;
        b.perch_zone = kNoZone;
        b.perch_dwell_since_ms = -1;
        b.counter_flush_slot = -1;
        b.counter_flush_seen_slot = -1;
        b.counter_flush_seen_expire_ms = 0;
        b.personal_space_yielded = false;
        b.ear_inv_cleared_cue_ms = -1;
#ifndef BRAIN_MUTANT_A_DEATH_KEEPS_THE_MINE_SPOT
        if (!in.alive) b.mine_spot = {};
#endif
        b.last_decision = out;
        b.last_clip_ammo = -1;
#ifndef BRAIN_MUTANT_DEAD_BOTS_KEEP_THEIR_ROUTE
        drop_route(bot_ent);
#endif
        return out;
    }

    // Update live contact/pressure from admitted Eyes
    if (in.has_target) {
        b.last_contact_ms = in.now_ms;
        b.pressure = detail::clampf(b.pressure + 6.0f, 0.0f, 100.0f);
        b.known_local_enemies = (in.visible_enemies > 0) ? in.visible_enemies : 1;
    } else {
        b.known_local_enemies = 0;
    }
    if (in.has_target || in.visible_enemies > 0) {
        b.last_fight_ms = in.now_ms;
        b.last_personal_combat_ms = in.now_ms;
    } else if (in.clip_size > 0 && b.last_clip_ammo >= 0 && in.clip_ammo < b.last_clip_ammo) {
        b.last_personal_combat_ms = in.now_ms;
    }
    b.last_clip_ammo = (in.clip_size > 0) ? in.clip_ammo : -1;

    // 4-slot bad_zones ring buffer (12 s TTL) + edge-triggered/backoff bad_path rethink
    // (breaks 20 Hz bad_path ping-pong on unreachable objectives/positions!).
    const bool newly_bad_path = in.corridor_bad_path && !b.was_bad_path;
    b.was_bad_path = in.corridor_bad_path;
    if (in.corridor_bad_path && b.mine_walk_active) {
        b.mine_spot = {};
        b.mine_spot_holdout = kNoZone;
#ifndef BRAIN_MUTANT_W31_MINE_BAD_PATH_LOOPS
        // Unreachable doorway mine spot -> skip mine setup for this holdout
        // without granting +14 s live-mine patience (holdout_mine_zone stays kNoZone!).
        b.holdout_mine_planted = true;
        b.holdout_mine_zone = kNoZone;
        b.mine_walk_active = false;
#endif
    } else if (in.corridor_bad_path && b.hold_goal) {
        // Hold cover: the path to its hold spot failed, not the path to its post; revert to post center
        b.hold_memo.valid = false;
        b.hold_off_until_ms = in.now_ms + kHoldOffMs;
    } else if (in.corridor_bad_path && b.last_decision.valid &&
               b.last_decision.target_zone < graph_->zone_count()) {
        record_bad_zone(b, b.last_decision.target_zone, in.now_ms);
    }

    // Edge-triggered arrival rethink (never 20 Hz level-triggered while standing on goal!)
    const bool newly_arrived = in.corridor_arrived && !b.was_arrived;
    b.was_arrived = in.corridor_arrived;
    // [2.4] The wait's clock starts when it arrives. That arrival has to be for this goal (2.1 (b)).
    if (breach_wait_ && in.corridor_arrived && !b.breach_arrived && b.breach_target_zone != kNoZone &&
        b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_STAGE) {
        b.breach_arrived = true;
#ifdef BRAIN_MUTANT_THE_WAIT_HAS_NO_END
        b.breach_until_ms = in.now_ms + 1000000;
#else
        b.breach_until_ms = in.now_ms + tuning_for_team(in.team).breach_stage_ms;
#endif
    }

#ifdef BRAIN_MUTANT_BAD_PATH_20HZ_PINGPONG
    // Negative mutant: level-triggered 20 Hz corridor_bad_path rethink!
    (void)newly_bad_path;
    const bool allow_bad_path_rethink = in.corridor_bad_path;
#else
    const bool allow_bad_path_rethink =
        newly_bad_path &&
        (in.now_ms >= b.bad_path_backoff_until_ms) &&
        ((in.now_ms - b.last_decision_ms) >= 500);
#endif

#ifndef BRAIN_MUTANT_NO_PLACE_ASKS_EVERY_STEP
    // It had nowhere to go (only with no_empty_goal_ on), so its last decision isn't valid. Without this, it would
    // ask again on every step.
    if (b.no_place && (in.now_ms - b.last_decision_ms) < 500) return out;
#endif

    const bool vantages_on = belief_->vantages_active();
    if (vantages_on && in.vantage_rotate_now && b.last_vantage_idx != 0xFFFFFFFFu) {
        record_vantage_burn(b, b.last_vantage_pos, in.now_ms);
    }

    // Wave B: Persistent teammate-block goal abort + camper step-aside / vacate (with hard exemptions!)
    bool allow_mate_rethink = false;
    {
        const uint8_t cur_z = start_zone(in);
        const bool exempt_hold = is_camper_vacate_exempt(b, cur_z);
#ifndef BRAIN_MUTANT_W4_NO_MATE_GOAL_ABORT
        const bool infect_moving_survivor =
            (mode_id_ == botmode::MODE_INFECT) &&
            !(in.team == kTeamAxis || b.mode_ctx.is_infected) &&
            !in.corridor_arrived &&
            b.last_decision.valid && b.last_decision.goal_active != 0u;
        const bool past_spawn_grace = (in.now_ms - b.spawn_ms) >= kSpawnRushGraceMs;
        const bool mate_goal_stuck =
            past_spawn_grace &&
            b.last_decision.valid &&
            (!exempt_hold || infect_moving_survivor) &&
            ((in.mate_blocked_at_goal && in.mate_blocked_ms >= kMateGoalAbortMs) ||
             (in.mate_blocked_behind && in.mate_blocked_ms >= kMateBehindAbortMs));
        if (mate_goal_stuck && in.now_ms >= b.mate_abort_backoff_until_ms) {
            if (infect_moving_survivor) {
                ++b.infect_spot_rot;
            } else if (b.last_decision.target_zone < graph_->zone_count()) {
                record_bad_zone(b, b.last_decision.target_zone, in.now_ms);
            }
            if (b.last_decision.vantage_assigned) {
                record_vantage_burn(b, b.last_decision.goal_pos, in.now_ms);
            }
            if (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                b.last_decision.intent == INTENT_HOLDOUT_ROTATE) {
                b.holdout_zone = kNoZone;
            }
            b.commit_until_ms = in.now_ms;
            b.mate_abort_backoff_until_ms = in.now_ms + 1500;
            ++stats_.mate_goal_aborts;
            allow_mate_rethink = true;
        }
#endif
#ifndef BRAIN_MUTANT_W4_NO_CAMPER_VACATE
        const bool is_holding_intent =
            in.vantage_hold_active ||
            in.corridor_arrived ||
            !b.last_decision.valid ||
            b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
            b.last_decision.intent == INTENT_HOLDOUT_ROTATE ||
            b.last_decision.intent == INTENT_HIGHGROUND ||
            b.last_decision.intent == INTENT_ANTICIPATE ||
            b.last_decision.intent == INTENT_BUDDY_COVER ||
            b.last_decision.intent == INTENT_IDLE;
        const bool camper_must_vacate =
            in.blocking_teammate &&
            in.blocking_mate_ms >= kCamperVacateBlockMs &&
            !in.has_target && in.visible_enemies == 0 &&
            is_holding_intent &&
            !exempt_hold;
        if (camper_must_vacate && in.now_ms >= b.vacate_until_ms) {
            uint8_t vz = kNoZone;
            Vec3f vpos{};
            if (pick_vacate_spot(b, in, cur_z, vz, vpos)) {
                if (b.last_vantage_idx != 0xFFFFFFFFu) {
                    record_vantage_burn(b, b.last_vantage_pos, in.now_ms);
                }
                record_vantage_burn(b, in.origin, in.now_ms);
                b.holdout_zone = kNoZone;
                b.commit_until_ms = in.now_ms;
                b.vacate_until_ms = in.now_ms + kCamperVacateHoldMs;
                b.vacate_zone = vz;
                b.vacate_pos = vpos;
                ++stats_.camper_vacates;
                allow_mate_rethink = true;
            }
        }
#endif
    }

    // Fast-path throttle: re-evaluate at 500 ms unless rising-edge arrival or backed-off bad_path
#ifdef BRAIN_MUTANT_ARRIVAL_DROPS_DOM_CAP
    (void)newly_arrived;
    const bool urgent_rethink =
        !b.last_decision.valid ||
        b.route_spread_dirty ||
        in.corridor_arrived ||
        allow_bad_path_rethink ||
        allow_mate_rethink ||
        (vantages_on && in.vantage_rotate_now) ||
        (in.now_ms - b.last_decision_ms) >= 500;
#else
    const bool buddy_trade_wake =
        buddy_active_flag() &&
        buddy_.link_of(bot_ent).buddy_reason == botbuddy::REASON_TRADE_SWING &&
        (!b.last_decision.valid || b.last_decision.intent != INTENT_BUDDY_TRADE);
    const bool urgent_rethink =
        !b.last_decision.valid ||
        b.route_spread_dirty ||
        newly_arrived ||
        allow_bad_path_rethink ||
        allow_mate_rethink ||
        buddy_trade_wake ||
        (vantages_on && in.vantage_rotate_now) ||
        (in.now_ms - b.last_decision_ms) >= 500;
#endif
    if (!urgent_rethink) {
        out = b.last_decision;
        out.action = BrainActionOut{};  // never re-emit already-dispatched action on cached tick
#ifndef BRAIN_MUTANT_SLOWS_ONLY_AT_DECISIONS
        out.pace_pref = door_pace(b, in, out.pace_pref);
#endif
        return out;
    }
    if (in.corridor_bad_path) {
        b.bad_path_backoff_until_ms = in.now_ms + 1000;
    }

    // For the black box only: nothing below reads it, except to fill it in.
    DecisionTrace* const dt = decision_trace_ ? &decision_traces_[static_cast<std::size_t>(bot_ent)] : nullptr;
    if (dt != nullptr) {
        ++dt->decisions;
        dt->pick = DecisionTrace::Pick{};
        dt->pick.ms = in.now_ms;
        if (!b.last_decision.valid) dt->pick.prompts |= kPromptFirst;
        if (newly_arrived) dt->pick.prompts |= kPromptArrived;
        if (allow_bad_path_rethink) dt->pick.prompts |= kPromptBadPath;
        if ((in.now_ms - b.last_decision_ms) >= 500) dt->pick.prompts |= kPromptTime;
#ifdef BRAIN_MUTANT_TRACE_TAKES_A_ROLL
        (void)detail::rand01(b.rng);
#endif
    }

    ++stats_.decisions;
    b.last_decision_ms = in.now_ms;
    b.no_place = false;

    const uint32_t Z = graph_->zone_count();
    const uint8_t mz = start_zone(in);
    if (dt != nullptr) {
        dt->pick.zone_given = in.my_zone;
        dt->pick.zone_used = mz;
    }
    const int ctx = belief_->context_for_ent(bot_ent);
    if (b.spawn_zone == kNoZone) {
        b.spawn_zone = mz;
        if (b.spawn_ms == 0) b.spawn_ms = in.now_ms;
    }
    // Component 3: advance hunt_roll_epoch ONLY on arrival, bad path, intent switch, or commit expiry (zero 500 ms flicker!)
    if (in.corridor_arrived || in.corridor_bad_path ||
        (b.last_decision.valid && b.last_decision.intent != INTENT_BELIEF_HUNT) ||
        in.now_ms >= b.commit_until_ms) {
        ++b.hunt_roll_epoch;
    }
    // Rule 1 + Component 4: Pure 3D Walk-Graph Opening Spread + prematch freeze guard!
    if (is_opening_spread_mode() && !b.opening_goal_done && b.opening_goal_zone >= Z && b.spawn_zone < Z) {
        pick_3d_opening_spread(bot_ent, b, in, ctx);
    }
    if (!b.opening_goal_done && b.opening_goal_zone < Z) {
        if (!is_opening_spread_mode()) {
            b.opening_goal_zone = kNoZone;
            b.opening_goal_done = true;
        } else {
            if (!b.opening_clock_started) {
                const bool moved_from_spawn = detail::dist2d_sq(in.origin, b.opening_spawn_origin) > 32.0f * 32.0f;
                const bool match_clock_running = (match_.time_limit_ms > 0 && match_.time_left_ms > 0 &&
                                                  match_.time_left_ms < match_.time_limit_ms);
                if (moved_from_spawn || match_clock_running) {
                    b.opening_clock_started = true;
                    b.opening_move_start_ms = in.now_ms;
                    b.opening_goal_until_ms = in.now_ms + 14000;
                }
            }
            const uint16_t wd_og = (mz == b.opening_goal_zone) ? 0u : graph_->walk_time_ds(mz, b.opening_goal_zone);
            const bool arrived_og = (mz == b.opening_goal_zone) || (wd_og != kWalkUnreachable && wd_og <= 10u);
            const bool bad_og = in.corridor_bad_path && b.last_decision.valid &&
                                (b.last_decision.target_zone == b.opening_goal_zone);
            if (arrived_og || in.has_target || in.visible_enemies > 0 ||
                in.now_ms >= b.opening_goal_until_ms || bad_og ||
                is_bad_zone(b, b.opening_goal_zone, in.now_ms)) {
                b.opening_goal_zone = kNoZone;
                b.opening_goal_until_ms = 0;
                b.opening_goal_done = true;
            }
        }
    }
    const int tctx = detail::team_to_ctx(in.team);
    const TeamMoodView tm = (tctx >= 0) ? team_mood_[tctx] : TeamMoodView{};
    const auto& tr = detail::traits_of(b.prof.archetype);

    // (Infected Mode Fix): Instant 20 Hz Axis-team detection eliminates 1 s GSC sync lag when
    // First Infected flips in-place; 2-tier split lets loaded First Infected keep gun-up corners & cover-retreat
    // while dry melee Infected sprint relentlessly!
#ifdef BRAIN_MUTANT_INFECT_NO_20HZ_HUNTER
    const bool is_infected_hunter = (mode_id_ == botmode::MODE_INFECT && in.team == -99);
    const bool is_dry_infected = is_infected_hunter;
#else
    const bool is_infected_hunter =
        (mode_id_ == botmode::MODE_INFECT) && (in.team == kTeamAxis || b.mode_ctx.is_infected);
    const bool is_dry_infected =
        is_infected_hunter && !in.is_reloading &&
        ((in.clip_size > 0 && in.clip_ammo <= 0 && in.reserve_ammo <= 0) ||
         (in.clip_size == 0 && in.ammo_frac <= 0.0f));
#endif

    // Effective drives (including active Bloodlust surge & local contagion ripples)
    if (in.now_ms >= b.bloodlust_until_ms) {
        b.bloodlust_interrupt_armed = false;
    }
    const bool bloodlust_on = (in.now_ms < b.bloodlust_until_ms) && (b.pressure < 70.0f) && (in.ammo_frac >= 0.25f);
    const float eff_h = detail::clampf(b.hunger + (bloodlust_on ? 24.0f : 0.0f), 0.0f, 100.0f);
    const float c_norm = detail::clampf((b.confidence - b.base_conf) * (1.0f / 40.0f), -1.0f, 1.0f);
    const float h_norm = detail::clampf((eff_h - b.base_hunger) * (1.0f / 40.0f), -1.0f, 1.0f);
    const float p_norm = detail::clampf(b.pressure * 0.01f, 0.0f, 1.0f);
    const float life_scarcity = compute_life_scarcity(in.team, bot_ent);
    const float max_stakes = (mode_id_ == botmode::MODE_OIC) ? 3.6f : 2.2f;
    const float stakes = detail::clampf(life_scarcity, 1.0f, max_stakes);
    const botskill::BotSkillProfile bsp = effective_skill_profile(b);

    // Component 5: expire stale 1-slot Killer-Spot Memory cleanly; split 1-death passive local caution
    // (<= 35 ds) from repeat >= 2 active cross-map flush (gated on opening_goal_done + 60 s per-bot cooldown)!
    if ((b.killer_spot.active || b.killer_spot.repeat_count > 0u) &&
        (!skill_sheet_ || in.now_ms >= b.killer_spot.expires_ms || b.killer_spot.killer_zone >= Z)) {
        b.killer_spot = KillerSpotMemory{};
    }
    const bool ks_active = skill_sheet_ && b.killer_spot.active && b.killer_spot.killer_zone < Z;
    const bool ks_passive_local = skill_sheet_ && b.killer_spot.killer_ent >= 0 &&
                                  b.killer_spot.repeat_count >= 1u && b.killer_spot.killer_zone < Z &&
                                  graph_->walk_time_ds(mz, b.killer_spot.killer_zone) <= 35u;
    const bool continuing_revenge = b.last_decision.valid && b.last_decision.intent == INTENT_NEMESIS_HUNT &&
                                    in.now_ms < b.commit_until_ms;
    const bool revenge_cd_ok = continuing_revenge || (in.now_ms >= b.revenge_cooldown_until_ms);
    const bool rollout_allows_revenge = !is_opening_spread_mode() || b.opening_goal_done;

    // Beat 1: Mode Strategies v2 (bots_mode_strategy=1) 2-Gear Tempo, WakeupTracker & Human Context
    b.util_smoke_valid = false;
    b.last_obj_util = botutil::ObjectiveUtilOut{};
    b.last_holdout_util = botutil::HoldoutGearOut{};
    b.last_combat_util = botutil::CombatUtilOut{};
    const botmode::HumanContext human_ctx = build_human_context(in.team, in.origin);
    const bool human_stealth_near = has_human_stealth_near(in.team, in.origin);
    uint8_t team_rank = 0u;
    uint8_t team_size = 1u;
    for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
        if (ai == bot_ent) continue;
        const auto& ao = bots_[static_cast<std::size_t>(ai)];
        if (!ao.active || !ao.alive || (in.team != kTeamNone && ao.team != in.team)) continue;
        ++team_size;
        if (ai < bot_ent) ++team_rank;
    }
    botmode::TempoOut mode_tempo{};
    uint32_t mode_wake_bits = botmode::WAKE_NONE;
    if (mode_strategy_) {
        botmode::MatchClock mc{};
        mc.enabled = true;
        mc.mode = mode_id_;
        mc.elapsed_ms = (match_.time_limit_ms > match_.time_left_ms)
            ? static_cast<uint32_t>(match_.time_limit_ms - match_.time_left_ms) : 0u;
        mc.remaining_ms = (match_.time_left_ms > 0) ? static_cast<uint32_t>(match_.time_left_ms) : 0u;
        mc.own_score = (in.team == kTeamAllies) ? match_.score_allies : match_.score_axis;
        mc.enemy_score = (in.team == kTeamAllies) ? match_.score_axis : match_.score_allies;
        mc.score_limit = match_.score_limit;
        mc.in_overtime = false;
        mc.disable_spawning = (mode_id_ == botmode::MODE_SAB) && ((match_.mode_flags & kModeFlagFiniteLives) != 0u);
        mc.hardcore = (match_.mode_flags & kModeFlagHardcore) != 0u;
        mc.chemistry = static_cast<botmode::LobbyChemistry>(chemistry_);
        mode_tempo = botmode::compute_tempo(mc);
        b.last_tempo = mode_tempo;

        botmode::ModePublicSnap snap{};
        snap.mode = mode_id_;
        snap.ctf_own_flag_home = ctf_own_flag_home(in.team);
        snap.oic_ammo = b.mode_ctx.oic_ammo;
        snap.infect_started = b.mode_ctx.infect_started;
        snap.infect_final_uav = b.mode_ctx.infect_final_uav;
        uint8_t dom_mask = 0u;
        int dom_idx = 0;
        int bomb_idx = 0;
        for (uint32_t j = 0; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind == OBJ_CAPTURE_ZONE) {
                if (mode_id_ == botmode::MODE_DOM && dom_idx < 3) {
                    if (ob.owner_team == in.team && in.team != kTeamNone) dom_mask |= static_cast<uint8_t>(1u << dom_idx);
                    ++dom_idx;
                } else if (mode_id_ == botmode::MODE_KOTH || mode_id_ == botmode::MODE_GRND ||
                           mode_id_ == botmode::MODE_GTNW || mode_id_ == botmode::MODE_ARENA
#ifdef BOTNAV_GAME_T4
                           || mode_id_ == botmode::MODE_TWAR
#endif
                          ) {
                    snap.active_hill_zone = ob.zone_id;
                }
            } else if (ob.kind == OBJ_ESCORT_CARRIER && ob.carrier_ent == bot_ent) {
                snap.ctf_carrying_flag = true;
            } else if (ob.kind == OBJ_INTERACT_POINT && (ob.obj_flags & kObjFlagIsDefuse) != 0u) {
                if (bomb_idx == 0) snap.bomb_a_planted = true;
                else snap.bomb_b_planted = true;
                ++bomb_idx;
            }
        }
        snap.dom_owned_mask = dom_mask;
        mode_wake_bits = b.mode_wakeup.update(true, snap);
        b.last_wake_bits = mode_wake_bits;
    } else {
        b.last_tempo = botmode::TempoOut{};
        b.last_wake_bits = botmode::WAKE_NONE;
    }
    const bool mode_wakeup_urgent = mode_strategy_ && (mode_wake_bits != botmode::WAKE_NONE);

    // Outcome value deltas (drive-dimensions-design §5 + 2-axis Team Mood + Mode Tempo)
    const float tempo_agg = mode_strategy_ ? mode_tempo.aggression_mult : 1.0f;
    const float fight_stakes = (mode_id_ == botmode::MODE_OIC && stakes > 2.2f) ? 1.4f : stakes;
    const float d_fight = (0.50f * c_norm + 0.50f * h_norm + 0.35f * p_norm + 0.25f * (fight_stakes - 1.0f) + 0.25f * tm.confidence) * tempo_agg;
    const float d_death = -0.50f * c_norm + 0.55f * p_norm + 0.30f * (stakes - 1.0f) - 0.25f * tm.confidence;
    const float d_plan  = -0.30f * h_norm + 0.55f * tm.hunger;

    // Air-streak intensity against this bot's team (or FFA max)
    const bool is_teambased = (match_.mode_flags & kModeFlagTeambased) != 0u;
    const uint8_t air_threat = is_teambased
        ? ((in.team == kTeamAxis) ? match_.enemy_airstreak_axis
                                  : ((in.team == kTeamAllies) ? match_.enemy_airstreak_allies : 0u))
        : ((match_.enemy_airstreak_axis >= match_.enemy_airstreak_allies)
               ? match_.enemy_airstreak_axis
               : match_.enemy_airstreak_allies);

    // Sky Shadow Map prep & 2B (bots_sky_shadow=0, bit-identical OFF):
    // Compute honest per-bot air awareness, perk-filtered threat, and primary threatening craft.
    uint8_t noticed_air_threat = air_threat;
    uint8_t personal_air_threat = air_threat;
    const botsky::Craft* primary_air_craft = nullptr;
    if (sky_shadow_) {
        sky_probe_silent_crafts(bot_ent, b, in, mz);
        const int sn = sky_list_.size(in.now_ms);
#ifdef BRAIN_MUTANT_SKY_SHADOW_SPAWN_BLINDEYE_LEAKS
        const bool true_blindeye = in.has_blindeye;
#else
        const bool true_blindeye = botsky::BlindEye{in.has_blindeye, b.sky_bot.spawn_perk}.perk();
#endif
        if (sn > 0) {
            noticed_air_threat = 0u;
            personal_air_threat = 0u;
            float best_craft_d2 = 1e30f;
            for (int si = 0; si < sn; ++si) {
                const botsky::Craft& sc = sky_list_.at(si);
                if (!botsky::is_enemy(sc, is_teambased, in.team, bot_ent)) continue;
                const int32_t n_ms = sky_craft_noticed_ms(b, sc);
                if (n_ms == botsky::kNever || in.now_ms < n_ms) continue;
                const uint8_t lvl = sky_craft_threat_level(sc.kind);
                if (lvl > noticed_air_threat) noticed_air_threat = lvl;
                if (attack_heli_out_of_range(sc, in.origin)) continue;
                if (botsky::game_aims(sc.kind)) {
                    if (true_blindeye) continue;  // True Blind Eye only; never 5 s spawn_perk or Assassin
                } else {
#ifndef BRAIN_MUTANT_SKY_SHADOW_ASSASSIN_HIDES_THERMAL
                    if (in.has_assassin) continue;  // Assassin completely ignores player/bot-flown thermal rides
#endif
                }
                const Vec3f sc_pos{sc.pos[0], sc.pos[1], sc.pos[2]};
                const float sc_d2 = detail::dist3d_sq(in.origin, sc_pos);
                if (lvl > personal_air_threat ||
                    (lvl == personal_air_threat && sc_d2 < best_craft_d2)) {
                    personal_air_threat = lvl;
                    primary_air_craft = &sc;
                    best_craft_d2 = sc_d2;
                }
            }
        } else {
            // Fallback when sky_list_ is empty: still exclude 5 s spawn Blind Eye from masking threat.
            if (true_blindeye) personal_air_threat = 0u;
        }
    }
    const float sky_pen = sky_shadow_
        ? ((personal_air_threat > 0u && life_scarcity < 1.5f)
               ? (22.0f * static_cast<float>(personal_air_threat))
               : 0.0f)
        : ((air_threat > 0u && !in.has_blindeye && life_scarcity < 1.5f)
               ? (22.0f * static_cast<float>(air_threat))
               : 0.0f);

    // Find personal nemesis (Living Bots D1: active enemy check, team-wide grudge_max cap when living_rework ON)
    const bool living_on = living_active_flag();
    int nem_ent = -1;
    float nem_grudge = 0.0f;
    uint8_t nem_tier = 0u;
    if (living_on) {
        if (grudge_on_ && b.grudge_hunt_allowed && b.nem_ent >= 0 && b.nem_ent < static_cast<int>(kMaxBots)) {
            const auto& ns = bots_[static_cast<std::size_t>(b.nem_ent)];
            const bool enemy_ok = ns.active && (!is_teambased || ns.team == kTeamNone || ns.team != in.team);
            const float gval = b.grudge[static_cast<std::size_t>(b.nem_ent)];
            if (enemy_ok && gval >= 40.0f) {
                nem_ent = b.nem_ent;
                nem_grudge = gval;
                nem_tier = (gval >= 75.0f) ? 2u : 1u;
            }
        }
    } else {
        for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
            if (e == bot_ent) continue;
            const auto& ns = bots_[static_cast<std::size_t>(e)];
            if (is_teambased && ns.active && ns.team != kTeamNone && ns.team == in.team) continue;
            if (b.grudge[static_cast<std::size_t>(e)] >= 35.0f &&
                b.grudge[static_cast<std::size_t>(e)] > nem_grudge) {
                nem_grudge = b.grudge[static_cast<std::size_t>(e)];
                nem_ent = e;
            }
        }
    }
    // Component 5: raise active nem_seek grudge threshold from 40 -> 70 (~3 kills by same enemy)
    // across ALL difficulties while keeping nem_avoid at 40 for cautious avoidance!
    const bool nem_seek = (nem_ent >= 0 && nem_grudge >= 70.0f &&
                           (living_on || eff_h >= b.base_hunger + 8.0f || b.thin_skin >= 0.55f));
    const bool nem_avoid = (nem_ent >= 0 && nem_grudge >= 40.0f && !nem_seek && b.confidence < b.base_conf - 6.0f);
    const int streaker_ent = (living_on && hunt_on_) ? b.streaker_target_ent : -1;

    // Build candidate list (zero heap allocations: fixed stack array!)
    struct Cand {
        IntentKind      intent = INTENT_IDLE;
        uint8_t         zone_id = kNoZone;
        Vec3f           pos{};
        float           radius = 32.0f;
        int32_t         stance = 0;  // 0=stand, 1=crouch, 2=prone
        int32_t         pace = 1;    // 0=walk, 1=sprint, 2=careful
        float           score = 0.0f;
        bool            hard_floor = false;
        bool            is_active = false;
        bool            urgent_interrupt = false;  // shelter/AA/live-defuse interrupts commit window
        bool            is_site_lock = false;      // S&D carrier plant / defender post site lock
        bool            hold_on_arrival = false;   // hold goal through arrival (DOM cap / def post / holdout)
        int16_t         obj_slot = -1;
        int32_t         hunt_ent = -1;
        uint8_t         breach_hot_z = kNoZone;
        uint8_t         breach_stage_z = kNoZone;
        uint8_t         breach_role = 0u;
        BrainActionKind act_kind = ACT_NONE;
        Vec3f           act_pt{};
        int32_t         act_param = 0;
        bool            has_look = false;
        Vec3f           look_pt{};
        bool            wants_close_gun = false;   // holds a narrow doorway (prefers close-range gun)
        bool            close_kept = false;        // ... and keeps the close-range gun in its hands
        bool            joins_press = false;       // attack roles: extra score for a fight a teammate presses
        bool            has_guard = false;         // holds pos to watch guard_pt (hold cover)
        Vec3f           guard_pt{};
        uint8_t         guarded_obj_zone = kNoZone;  // S&D (bots_sd_fix, h-1203-055559-bdb6): objective zone guarded from zone_id
        bool            is_planted_bomb_guard = false;  // S&D (bots_sd_fix): attacker guarding planted bomb (~4 s peek)
        bool            is_fake_defuse_tap = false;     // .3: brief 650 ms 1v1 fake-defuse tap bait
        uint8_t         fake_watch_zone = kNoZone;
        Vec3f           fake_cover_pt{};
        bool            vantage_assigned = false;       // /4:.btc1 v2 VantagePost
        uint32_t        vantage_post_idx = 0u;
        int32_t         vantage_hold_cap_ms = 0;
        uint32_t        sky_hold_idx = 0xFFFFFFFFu;     // Sky Shadow:.bsk1 curated hold index
        bool            is_ear_investigate = false;     // Noise v2 Sec 3.5 #4: personal local-investigate candidate
        bool            route_clock_urgent = false;     // true hard-clock urgency ONLY (bomb <20s, carrier, survival)
        bool            is_opp_window = false;          // brief 4.5 s opportunistic window peek
        bool            is_mine_walk = false;           // walking to doorway mine placement point
        bool            ear_snap_look = false;          // snapped look_pt onto adjacent heard footsteps
        bool            in_wave_stage = false;          // Proposal D+ WS2.2: 2.5 s contested wave-sync cover hold
        bool            is_approach_perch = false;      // Proposal D+ WS3.1: Green->Red approach-denial perch
        int8_t          counter_flush_slot = -1;        // Proposal D+ WS3.2: active OverwatchThreat slot being flushed
    };

    std::array<Cand, kMaxCandidates> cands{};
    uint32_t n_cands = 0u;
    // Track strongest boycotted candidate ONCE per decide_bot() (guarantees boyc <= decs!)
    bool    any_boycott_seen = false;
    float   max_boycotted_raw = -1e9f;
    uint8_t max_boycotted_z = kNoZone;
    auto note_boycott = [&](uint8_t z, float raw_score) {
        any_boycott_seen = true;
        if (raw_score > max_boycotted_raw) {
            max_boycotted_raw = raw_score;
            max_boycotted_z = z;
        }
    };
    auto push_cand = [&](const Cand& c) {
#ifdef BRAIN_MUTANT_BAD_PATH_20HZ_PINGPONG
        // Negative mutant: single-slot bad_zone lets 2 unreachable zones ping-pong!
        if (c.zone_id < Z && c.zone_id == b.bad_zones[0] && in.now_ms < b.bad_zone_until_ms[0] && !c.hard_floor) {
            return;
        }
#else
        if (c.zone_id < Z && is_bad_zone(b, c.zone_id, in.now_ms) && !c.hard_floor) {
            return;
        }
#endif
        if (n_cands < kMaxCandidates) {
            cands[n_cands++] = c;
        } else {
            uint32_t min_i = 0u;
            for (uint32_t k = 1; k < kMaxCandidates; ++k) {
                if (cands[k].score < cands[min_i].score) min_i = k;
            }
            if (c.score > cands[min_i].score) cands[min_i] = c;
        }
    };

    // Helper: Zone meatgrinder penalty & nemesis spatial adjustment (100% honest Belief!)
    auto zone_modifiers = [&](uint8_t z, bool allow_boycott, bool& out_boycotted, bool is_objective = false) -> float {
        out_boycotted = false;
        if (z >= Z || ctx < 0) return 0.0f;
        float adj = 0.0f;
        const auto* zd = graph_->zone(z);
        if (sky_pen > 0.0f) {
            float eff_pen = sky_pen * zd->sky_exposure;
            if (sky_shadow_) {
                // Sky Shadow.2: use actual.bsk1 shade around objective/zone and cap on objectives
                // so an aircraft nudges angles without ever shutting off a flag.
                if (bsk1_ != nullptr && bsk1_->loaded() && primary_air_craft != nullptr) {
                    const botskyshadow::Vec3f air_now{
                        primary_air_craft->pos[0], primary_air_craft->pos[1], primary_air_craft->pos[2]};
                    const auto slice = bsk1_->zone_holds(z);
                    bool has_zone_shade = false;
                    for (const auto& hs : slice) {
                        if (bsk1_->hold_solid_shaded(hs, botskyshadow::dir_from_points(hs.pos, air_now))) {
                            has_zone_shade = true;
                            break;
                        }
                    }
                    if (has_zone_shade) eff_pen *= 0.40f;
                }
                if (is_objective && eff_pen > 18.0f) eff_pen = 18.0f;
            }
            adj -= eff_pen;
        }

        // Active Killbox avoidance (.4: fun-first balance):
        // - Finite lives (S&D): full avoidance above 1.2 so teammates flank/breach instead of feeding single-file.
        // - Respawn modes (TDM/Dom/KC): reserve heavy passive boycotts for cautious/sniper archetypes (death_avoid >= 1.15);
        //   dial down passive boycott for fighters (higher 3.2 bar, 0.45x weight) so Active Killbox drives breaches/flanks!
        const float dh = belief_->killbox_at(ctx, z);
        const bool is_finite = (match_.mode_flags & kModeFlagFiniteLives) != 0u;
#ifdef BRAIN_MUTANT_KILLBOX_BOYCOTTS_FIGHTERS
        const float meat_dh_bar = is_finite ? 1.2f : 2.2f;
        const float boycott_scale = 1.0f;
#else
        const bool cautious_archetype = (tr.death_avoid >= 1.15f);
        const float meat_dh_bar = is_finite ? 1.2f : (cautious_archetype ? 2.0f : 3.2f);
        const float boycott_scale = (is_finite || cautious_archetype) ? 1.0f : 0.45f;
#endif
#ifndef BRAIN_MUTANT_NO_MEATGRINDER_BOYCOTT
        if (allow_boycott && dh >= meat_dh_bar) {
            const float pen = (35.0f * (dh < 4.0f ? dh : 4.0f)) * tr.death_avoid * boycott_scale * (1.15f - 0.35f * h_norm);
            if (pen > 15.0f) {
                adj -= pen;
                out_boycotted = true;
            }
        }
#else
        (void)allow_boycott;
        (void)dh;
        (void)meat_dh_bar;
        (void)boycott_scale;
#endif
        // Spatial Nemesis Seek / Avoid via per-slot prob[ctx][nem_ent][z]
        if (nem_ent >= 0) {
#ifdef BRAIN_MUTANT_CHEAT_TRUE_POS_NEMESIS
            // Negative mutant: cheats by reading hidden enemy zone directly instead of slot_prob_at!
            const float p_nem = (in.mutant_cheat_nemesis_zone == z) ? 1.0f : 0.0f;
#else
            const float p_nem = belief_->slot_prob_at(ctx, nem_ent, z);
#endif
            if (nem_seek && p_nem > 0.08f)  adj += 32.0f * p_nem;
            if (nem_avoid && p_nem > 0.08f) adj -= 28.0f * p_nem;
        }
        // Living Bots (bots_social_hunt): Belief-only streaker zone pull (26 * p_str, >0.08 floor)
        if (streaker_ent >= 0 && streaker_ent < static_cast<int>(kMaxBots)) {
            const float p_str = belief_->slot_prob_at(ctx, streaker_ent, z);
            if (p_str > 0.08f) adj += 26.0f * p_str;
        }
        return adj;
    };

    // ---- A. Air-Streak Tradeoff ----
    bool sd_shelter_pushed = false;
    const uint8_t section_a_threat = is_dry_infected ? 0u : (sky_shadow_ ? noticed_air_threat : air_threat);
    if (section_a_threat > 0u) {
        // 1) Anti-Air responder (Stinger / non-EMP'd Javelin, cap 2 teammates on AA; no cap with sky guns on)
#ifdef BRAIN_MUTANT_SKY_GUNS_KEEP_THE_LIMIT
        const bool aa_limit = true;
#elif defined(BRAIN_MUTANT_SKY_GUNS_SWITCH_IGNORED)
        const bool aa_limit = false;
#else
        const bool aa_limit = sky_guns_ == 0;
#endif
        if (b.prof.has_aa_launcher && !(sky_guns_ != 0 && sky_line_ != nullptr) &&
            (!aa_limit || count_team_intent(in.team, INTENT_STREAK_AA, bot_ent) < 2)) {
            Cand c{};
            c.intent = INTENT_STREAK_AA;
            c.zone_id = mz;
            c.pos = in.origin;
            c.radius = 64.0f;
            c.pace = 0;
            c.score = 88.0f + 6.0f * static_cast<float>(section_a_threat);
            c.is_active = true;
            c.urgent_interrupt = true;
            c.act_kind = ACT_SHOOT_AIRSTREAK;
            push_cand(c);
        }

        // 1b) Sky gunner (Step 7: LMG mag >= 75, bullet-vulnerable aircraft, mood started, Places seat limit).
        //     hard_floor stays false so objective locks & hard floors ALWAYS beat INTENT_STREAK_GUN!
        if (sky_guns_ != 0 && b.prof.has_sky_lmg) {
            if (const botsky::Craft* gc = sky_pick_gunner_craft(bot_ent, in.team, in.origin, in.now_ms)) {
                botsky::BotState gbs = sky_bot_state(bot_ent, b, in, BrainDecisionOut{});
                gbs.at_post = (b.prof.role_override == 1u || b.committed_site_lock || b.hold_goal);
#ifdef BRAIN_MUTANT_SKY_GUN_IGNORES_POST
                const bool g_free = botsky::is_free(gbs, in.now_ms, false);
#else
                const bool g_free = botsky::is_free(gbs, in.now_ms, true);
#endif
                const botsky::GunnerIn gin = sky_gunner_in(b, in, mz, *gc);
                if (g_free && botsky::gunner_can(gin)) {
                    const int side = is_teambased ? ((in.team == kTeamAxis || in.team == kTeamAllies) ? in.team : 0) : 0;
                    const int tsz = (in.team == kTeamAxis) ? match_.total_axis
                                  : ((in.team == kTeamAllies) ? match_.total_allies : 1);
                    botsky::PlaceAsk pask{};
                    pask.bot = bot_ent;
                    pask.side = side;
                    pask.aircraft = gc->number;
                    pask.kind = gc->kind;
                    pask.mood = sky_mood_for(in.team, gc->number).mood;
                    pask.gunner = true;
                    pask.team_size = tsz > 0 ? tsz : 1;
                    pask.respawning = false;
                    pask.now_ms = in.now_ms;
#ifdef BRAIN_MUTANT_SKY_GUN_NO_PLACES
                    const bool has_place = true;
                    (void)pask;
#else
                    const bool has_place = sky_places_.take(pask);
#endif
                    if (has_place) {
                        uint8_t gun_z = mz;
                        Vec3f gun_pos = in.origin;
                        if (!(b.sky_gun.active && b.sky_gun.clear_now && b.sky_gun.craft_number == gc->number)) {
                            sky_pick_gunner_zone(bot_ent, b, mz, ctx, in.now_ms, *gc, gun_z, gun_pos);
                        }
                        Cand c{};
                        c.intent = INTENT_STREAK_GUN;
                        c.zone_id = gun_z;
                        c.pos = gun_pos;
                        c.radius = 64.0f;
                        c.pace = (gun_z == mz) ? 0 : 1;
                        c.score = 88.0f + 6.0f * static_cast<float>(air_threat > 0u ? air_threat : 1u);
                        c.is_active = true;
                        c.urgent_interrupt = false;
                        if (b.prof.holding_secondary && b.prof.main_gun_ready) {
                            c.act_kind = ACT_SWITCH_PRIMARY;
                        }
                        push_cand(c);
                    }
                }
            }
        }

        // 2) Indoor Shelter / .bsk1 Shaded Hold (SKIPPED for Blind Eye! Personality & skill scaled under bots_sky_shadow)
        const bool heavy_explosive = (primary_air_craft != nullptr) &&
            (primary_air_craft->kind == botsky::kAc130 || primary_air_craft->kind == botsky::kReaper);
#ifdef BRAIN_MUTANT_BLIND_EYE_HIDES_IN_CLOSET
        const bool allow_shelter = true;
        const float shelter_base = 96.0f;
#else
        const uint8_t sh_threat = sky_shadow_ ? personal_air_threat : air_threat;
        const botsky::Group sh_grp = sky_group(bot_ent);
        const bool hurt_by_air = (primary_air_craft != nullptr) && sky_bot_hit_by(b, *primary_air_craft);
        const bool is_finite_lives = (match_.mode_flags & kModeFlagFiniteLives) != 0u;
        const bool high_life_value = (life_scarcity >= 1.5f) || (b.killstreak >= 4);
        bool policy_ok = true;
        float sky_shelter_scale = 1.0f;
        if (sky_shadow_) {
            if (primary_air_craft != nullptr) {
                if (skill_sheet_) {
                    const float sw = botskill::sky_skill_params(bsp.game_sense).shelter_willingness_01;
                    sky_shelter_scale = 0.75f + 0.35f * sw;
                    if (sw < 0.30f) {
                        policy_ok = hurt_by_air || high_life_value || is_finite_lives;
                    } else {
                        const int eff_band = 2 + static_cast<int>(sw * 5.0f + 0.5f);
                        policy_ok = botsky::should_shelter(sh_grp, eff_band, b.killstreak,
                                                           is_finite_lives, hurt_by_air, heavy_explosive);
                    }
                } else {
                    policy_ok = botsky::should_shelter(sh_grp, static_cast<int>(b.prof.skill_band), b.killstreak,
                                                       is_finite_lives, hurt_by_air, heavy_explosive);
                }
            } else {
                policy_ok = high_life_value || (sh_grp == botsky::Group::Careful && sh_threat >= 2u);
            }
        }
        const bool allow_shelter = sky_shadow_
            ? (sh_threat > 0u && !b.prof.has_aa_launcher && policy_ok)
            : (!in.has_blindeye && !b.prof.has_aa_launcher);
        const float shelter_base = ((high_life_value || (sky_shadow_ && (hurt_by_air || (sh_grp == botsky::Group::Careful && heavy_explosive))))
            ? (sky_shadow_ && heavy_explosive ? (84.0f + 10.0f * static_cast<float>(sh_threat))
                                              : (76.0f + 8.0f * static_cast<float>(sh_threat)))
            : 48.0f) * sky_shelter_scale;
#endif
        if (allow_shelter) {
            bool emitted_bsk1_hold = false;
            if (sky_shadow_ && bsk1_ != nullptr && bsk1_->loaded() && primary_air_craft != nullptr) {
                const botskyshadow::Vec3f air_now{
                    primary_air_craft->pos[0], primary_air_craft->pos[1], primary_air_craft->pos[2]};
                const bool quiet_here = !in.has_target && in.visible_enemies == 0;
                // Medium/Hard: if already holding a valid .bsk1 shaded hold that is STILL shaded against air_now, stay put!
                if (quiet_here && b.last_decision.valid && b.last_decision.intent == INTENT_STREAK_SHELTER &&
                    b.sky_held_hold_zone == mz && b.sky_held_hold_idx < bsk1_->holds().size()) {
                    const auto& hh = bsk1_->holds()[b.sky_held_hold_idx];
                    if (bsk1_->hold_solid_shaded(hh, botskyshadow::dir_from_points(hh.pos, air_now))) {
                        Cand c{};
                        c.intent = INTENT_STREAK_SHELTER;
                        c.zone_id = mz;
                        c.pos = Vec3f{hh.pos.x, hh.pos.y, hh.pos.z};
                        c.radius = (hh.inset_dist_u > 0.0f) ? 24.0f : 32.0f;
                        c.stance = 1;
                        c.pace = 0;
                        c.score = shelter_base;
                        c.is_active = false;
                        c.urgent_interrupt = false;
                        c.hold_on_arrival = true;
                        c.sky_hold_idx = b.sky_held_hold_idx;
                        push_cand(c);
                        sd_shelter_pushed = true;
                        emitted_bsk1_hold = true;
                    }
                }
                if (!emitted_bsk1_hold && quiet_here) {
                    uint8_t hz = kNoZone;
                    Vec3f hpos{};
                    uint32_t hidx = 0xFFFFFFFFu;
                    float hrad = 32.0f;
                    if (sky_pick_shaded_hold(bot_ent, b, in, mz, *primary_air_craft, heavy_explosive,
                                             hz, hpos, hidx, hrad)) {
                        const bool at_hold = (mz == hz) && (detail::dist2d_sq(in.origin, hpos) <= 48.0f * 48.0f);
                        Cand c{};
                        c.intent = INTENT_STREAK_SHELTER;
                        c.zone_id = hz;
                        c.pos = hpos;
                        c.radius = hrad;
                        c.stance = 1;
                        c.pace = at_hold ? 0 : 1;  // Visible initial scramble: sprint hard from open ground!
                        c.score = shelter_base;
                        c.is_active = false;
                        c.urgent_interrupt = !at_hold;
                        c.hold_on_arrival = true;
                        c.sky_hold_idx = hidx;
                        push_cand(c);
                        sd_shelter_pushed = true;
                        emitted_bsk1_hold = true;
                    }
                }
            }
            if (!emitted_bsk1_hold) {
                const auto sh = belief_->query_streak_shelter(bot_ent, mz, 80u);
#ifndef BRAIN_MUTANT_SKY_SHADOW_SHELTER_PINGPONG
                const bool under_roof_now = graph_->zone(mz)->sky_exposure <= kSkyCoverMaxExposure;
                const bool was_sheltering = b.last_decision.valid && b.last_decision.intent == INTENT_STREAK_SHELTER;
                const bool hold_shelter = sky_shadow_ && under_roof_now &&
                                          (was_sheltering || (sh.ok && sh.zone_id == mz)) &&
                                          !in.has_target && in.visible_enemies == 0;
                if (hold_shelter) {
                    const auto* mzd = graph_->zone(mz);
                    Vec3f hold_pos{mzd->center[0], mzd->center[1], mzd->center[2]};
                    if (was_sheltering && b.last_decision.target_zone == mz) {
                        hold_pos = b.last_decision.goal_pos;
                    } else if (sh.ok && sh.zone_id == mz) {
                        hold_pos = Vec3f{sh.shelter_pt.x, sh.shelter_pt.y, sh.shelter_pt.z};
                    } else if (mzd->cover_count > 0u) {
                        hold_pos = Vec3f{mzd->cover_pos[0][0], mzd->cover_pos[0][1], mzd->cover_pos[0][2]};
                    }
                    Cand c{};
                    c.intent = INTENT_STREAK_SHELTER;
                    c.zone_id = mz;
                    c.pos = hold_pos;
                    c.radius = 48.0f;
                    c.stance = 1;
                    c.pace = 0;
                    c.score = shelter_base;
                    c.is_active = false;
                    c.urgent_interrupt = false;
                    c.hold_on_arrival = true;
                    push_cand(c);
                    sd_shelter_pushed = true;
                } else
#endif
                if (sh.ok && sh.walk_ds > 0u) {
                    const int crowd = count_team_zone(in.team, sh.zone_id, bot_ent);
                    if (crowd < 2) {
                        Cand c{};
                        c.intent = INTENT_STREAK_SHELTER;
                        c.zone_id = sh.zone_id;
                        c.pos = Vec3f{sh.shelter_pt.x, sh.shelter_pt.y, sh.shelter_pt.z};
                        c.radius = (crowd >= 1) ? 96.0f : 48.0f;
                        c.stance = 1;
                        c.pace = 1;
                        const float sd_out_boost = (is_finite_lives && graph_->zone(mz)->sky_exposure >= 0.5f) ? 18.0f : 0.0f;
                    c.score = shelter_base * (0.4f + 0.6f * graph_->zone(mz)->sky_exposure) + sd_out_boost;
                        c.is_active = false;
                        c.urgent_interrupt = true;
                        c.hold_on_arrival = sky_shadow_;
                        push_cand(c);
                        sd_shelter_pushed = true;
                    }
                }
            }
        }
    }

    const auto ct = tuning_for_team(in.team);

    // ---- B. Five Generic Spatial Objective Primitives (Fixes + Mode Strategies v2 + Tactical Utility v2.0) ----
    sync_dropped_bomb_flag(in.now_ms);
    bool has_team_attack_plant_obj = false;
    bool suppress_solo_rush_mode = false;   // Bugs #3/#4: TDef/Jugg carrier fortress hold & HQ no-respawn lock!
    const bool is_dd_mode = (mode_id_ == botmode::MODE_DD);
    const bool is_sab_mode = (mode_id_ == botmode::MODE_SAB);
    const bool is_tdef_mode = (mode_id_ == botmode::MODE_TDEF);
    const bool is_hold_carrier_mode = (is_tdef_mode || mode_id_ == botmode::MODE_JUGG || mode_id_ == botmode::MODE_TJUGG);
    const bool is_ctf_mode = (mode_id_ == botmode::MODE_CTF || mode_id_ == botmode::MODE_ONEFLAG);
    const bool own_flag_home_now = ctf_own_flag_home(in.team);

    // Mode Strategies v2 Waves 1-3: pre-compute Domination 2-Cap, Multi-Site (S&D/DD), Hill (HQ/DZ) & Carrier Survival
    std::array<int32_t, 3> dom_flag_slots{-1, -1, -1};
    int dom_flag_count = 0;
    botmode::DomOut dom_out{};
    uint8_t dom_home_dist_rank = team_rank;
    botmode::MultiSiteOut ms_out{};
    botmode::HillOut hill_out{};
    botmode::CarrierOut car_out{};
    std::array<int32_t, 2> site_obj_slots{-1, -1};
    uint8_t hq_dist_rank = team_rank;
    bool hq_just_unlocked = false;
    if (mode_id_ == botmode::MODE_KOTH
#ifdef BOTNAV_GAME_T4
        || mode_id_ == botmode::MODE_TWAR
#endif
       ) {
        for (uint32_t j = 0; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind != OBJ_CAPTURE_ZONE) continue;
            const uint8_t hq_oz = (ob.zone_id < Z) ? ob.zone_id : mz;
            const bool pre_u = (ob.owner_team == kTeamNone && ob.urgency < 0.75f);
            const bool now_u = !pre_u;
            if (!b.last_hq_unlocked && now_u && b.last_decision.valid) {
                hq_just_unlocked = true;
            }
            b.last_hq_unlocked = now_u;
#ifndef BRAIN_MUTANT_REV22_HQ_SLOT_RANK
            uint8_t dr = 0u;
            const uint16_t my_hq_wd = graph_->walk_time_ds(mz, hq_oz);
            const float hq_cap_r = (ob.radius >= 16.0f) ? ob.radius : 96.0f;
            const float hq_cap_r2 = hq_cap_r * hq_cap_r;
            const float my_hq_d2 = detail::dist2d_sq(in.origin, ob.pos);
            const bool my_hq_phys = (my_hq_d2 <= hq_cap_r2 && std::fabs(in.origin.z - ob.pos.z) <= 64.0f);
            for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                if (ai == bot_ent) continue;
                const auto& ao = bots_[static_cast<std::size_t>(ai)];
                if (!ao.active || !ao.alive || (in.team != kTeamNone && ao.team != in.team)) continue;
#ifndef BRAIN_MUTANT_KOTH_RANK_DESYNC
                if (ao.buddy_meta.is_human) continue;
                if (ao.last_decision.valid &&
                    (ao.last_decision.intent == INTENT_COVER_RETREAT ||
                     ao.last_decision.intent == INTENT_STREAK_SHELTER)) {
                    continue;
                }
                const float ad2 = detail::dist2d_sq(ao.origin, ob.pos);
                const bool a_phys = (ad2 <= hq_cap_r2 && std::fabs(ao.origin.z - ob.pos.z) <= 64.0f);
                if (battlefront_core_on() && is_stuck_capper_for_slot(ao, hq_oz, a_phys, in.now_ms)) continue;
                const uint16_t owd = (ao.my_zone < Z) ? graph_->walk_time_ds(ao.my_zone, hq_oz) : kWalkUnreachable;
                if (owd == kWalkUnreachable) continue;
                const bool a_ahead = (a_phys && !my_hq_phys) ||
                                     (a_phys == my_hq_phys &&
                                      (owd < my_hq_wd || (owd == my_hq_wd &&
                                       (ad2 < my_hq_d2 - 1.0f || (std::fabs(ad2 - my_hq_d2) <= 1.0f && ai < bot_ent)))));
                if (a_ahead) ++dr;
#else
                (void)my_hq_phys;
                (void)hq_cap_r2;
                (void)my_hq_d2;
                const uint16_t owd = (ao.my_zone < Z) ? graph_->walk_time_ds(ao.my_zone, hq_oz) : kWalkUnreachable;
                if (owd < my_hq_wd || (owd == my_hq_wd && ai < bot_ent)) ++dr;
#endif
            }
            hq_dist_rank = dr;
#else
            (void)hq_oz;
#endif
            break;
        }
    }

    if (mode_strategy_) {
        const botmode::SkillProfile msk = to_mode_skill(bsp);
        if (mode_id_ == botmode::MODE_DOM) {
            eval_dom_strategy(bot_ent, b, in, mz, ctx, Z, msk, mode_tempo, human_ctx,
                              dom_flag_slots, dom_flag_count, dom_home_dist_rank, dom_out);
        } else if (mode_id_ == botmode::MODE_SD || mode_id_ == botmode::MODE_DD) {
            botmode::MultiSiteInput min{};
            min.enabled = true;
            min.mode = mode_id_;
            min.team_rank = team_rank;
            min.team_size = team_size;
            min.archetype_id = static_cast<uint8_t>(b.prof.archetype);
            min.round_seed = round_index_ + static_cast<uint32_t>(match_seed_ & 0xFFFFu);
            min.skill = msk;
            min.tempo = mode_tempo;
            min.site_a_alive = false;
            min.site_b_alive = false;
            int sidx = 0;
            bool saw_atk = false, saw_def = false;
            for (uint32_t j = 0; j < obj_count_; ++j) {
                const auto& ob = objectives_[j];
                if (ob.kind != OBJ_INTERACT_POINT) continue;
                const bool is_def = (ob.obj_flags & kObjFlagIsDefuse) != 0u;
                const bool is_dp = (ob.obj_flags & kObjFlagDefensePost) != 0u;
                const bool team_ok = (ob.owner_team == kTeamNone || ob.owner_team == in.team);
                if (is_def && team_ok) saw_def = true;
                else if (is_def && !team_ok) saw_atk = true;
                else if (is_dp && team_ok) saw_def = true;
                else if (!is_def && !is_dp && team_ok) saw_atk = true;
                if ((is_def || (!is_dp && team_ok) || (is_dp && team_ok)) && sidx < 2) {
                    site_obj_slots[static_cast<std::size_t>(sidx)] = static_cast<int32_t>(j);
                    const uint8_t oz = (ob.zone_id < Z) ? ob.zone_id : mz;
                    const float ev = (ctx >= 0 && oz < Z) ? detail::clampf(belief_->expected_enemies(ctx, oz), 0.0f, 1.0f) : 0.0f;
                    const float tm_s = static_cast<float>((ob.expire_ms > 0) ? ob.expire_ms : match_.bomb_left_ms) * 0.001f;
                    if (sidx == 0) {
                        min.site_a_alive = true;
                        min.site_a_planted = is_def;
                        min.site_a_timer_s = is_def ? tm_s : 0.0f;
                        min.belief_evidence_a = ev;
                    } else {
                        min.site_b_alive = true;
                        min.site_b_planted = is_def;
                        min.site_b_timer_s = is_def ? tm_s : 0.0f;
                        min.belief_evidence_b = ev;
                    }
                    ++sidx;
                }
            }
            min.is_attacker = saw_atk && !saw_def;
            ms_out = botmode::eval_multisite_split(min);
            b.last_multisite = ms_out;
        } else if (mode_id_ == botmode::MODE_KOTH || mode_id_ == botmode::MODE_GRND
#ifdef BOTNAV_GAME_T4
                   || mode_id_ == botmode::MODE_TWAR
#endif
                  ) {
            botmode::HillInput hin{};
            hin.enabled = true;
            hin.mode = mode_id_;
            hin.alive_teammates = team_alive_count(bot_ent, in.team, in.alive);
            hin.team_rank = (mode_id_ == botmode::MODE_KOTH
#ifdef BOTNAV_GAME_T4
                             || mode_id_ == botmode::MODE_TWAR
#endif
                            ) ? hq_dist_rank : team_rank;
            hin.archetype_id = static_cast<uint8_t>(b.prof.archetype);
            hin.skill = msk;
            hin.human = human_ctx;
            hin.battlefront_v1 = battlefront_core_on();
            for (uint32_t j = 0; j < obj_count_; ++j) {
                const auto& ob = objectives_[j];
                if (ob.kind != OBJ_CAPTURE_ZONE) continue;
                hin.team_holds_hill = (ob.owner_team == in.team && in.team != kTeamNone);
                hin.enemy_holds_hill = (ob.owner_team != kTeamNone && ob.owner_team != in.team);
                hin.can_respawn = !((ob.obj_flags & kObjFlagNoRespawnHolder) != 0u && hin.team_holds_hill);
                if (ob.expire_ms > 0) hin.hill_rem_ms = static_cast<uint32_t>(ob.expire_ms);
                break;
            }
            hill_out = botmode::eval_hill_control(hin);
            b.last_hill = hill_out;
            if (hill_out.suppress_hunt || hill_out.suppress_bloodlust) suppress_solo_rush_mode = true;
        }
        if (is_ctf_mode || is_sab_mode || is_hold_carrier_mode) {
            botmode::CarrierInput cin{};
            cin.enabled = true;
            cin.mode = mode_id_;
            cin.own_flag_home = own_flag_home_now;
            cin.defender_rank = team_rank;
            cin.skill = msk;
            cin.human = human_ctx;
            for (uint32_t j = 0; j < obj_count_; ++j) {
                const auto& ob = objectives_[j];
                if (ob.kind == OBJ_ESCORT_CARRIER && ob.owner_team == in.team && in.team != kTeamNone) {
                    cin.friendly_has_carrier = true;
                    if (ob.carrier_ent == bot_ent) cin.is_carrier = true;
                } else if (ob.kind == OBJ_COLLECT_ITEM &&
                           !((ob.obj_flags & kObjFlagEnemyOnly) != 0u && ob.owner_team == in.team) &&
                           !(mode_id_ == botmode::MODE_CTF && in.team != kTeamNone && ob.owner_team == in.team)) {
                    cin.pickup_available = true;
                    cin.bot_dist_to_pickup_u = std::sqrt(detail::dist2d_sq(in.origin, ob.pos));
                    if (human_ctx.present) {
                        const Vec3f hp{human_ctx.origin.x, human_ctx.origin.y, human_ctx.origin.z};
                        cin.human_dist_to_pickup_u = std::sqrt(detail::dist2d_sq(hp, ob.pos));
                    }
                }
            }
            if (is_ctf_mode && tctx >= 0) {
                if (cin.friendly_has_carrier && !own_flag_home_now) {
                    if (ctf_standoff_since_ms_[static_cast<std::size_t>(tctx)] < 0) {
                        ctf_standoff_since_ms_[static_cast<std::size_t>(tctx)] = in.now_ms;
                    }
                    const int32_t el = in.now_ms - ctf_standoff_since_ms_[static_cast<std::size_t>(tctx)];
                    cin.standoff_elapsed_ms = (el > 0) ? static_cast<uint32_t>(el) : 0u;
                } else {
                    ctf_standoff_since_ms_[static_cast<std::size_t>(tctx)] = -1;
                }
            }
            car_out = botmode::eval_carrier_survival(cin);
            b.last_carrier = car_out;
            if (car_out.suppress_solo_rush) suppress_solo_rush_mode = true;
        }
    }

    bool is_bot_carrier = in.is_bomb_carrier || b.prof.is_bomb_carrier;
    for (uint32_t j = 0u; j < obj_count_; ++j) {
        if (objectives_[j].kind == OBJ_ESCORT_CARRIER && objectives_[j].carrier_ent == bot_ent) {
            is_bot_carrier = true;
        }
    }
    uint8_t infect_hotspot_z = kNoZone;
    if (is_infected_hunter && ctx >= 0) {
        float best_ie = 0.0f;
        for (uint32_t zi = 0u; zi < Z; ++zi) {
            const float ez = belief_->expected_enemies(ctx, static_cast<uint8_t>(zi));
            if (ez > best_ie) { best_ie = ez; infect_hotspot_z = static_cast<uint8_t>(zi); }
        }
        if (best_ie < 0.35f) infect_hotspot_z = kNoZone;
    }
#ifdef BOTNAV_GAME_T4
    auto push_obj_cand = [&](const Cand& oc, bool = false) noexcept {
        if (play_obj_mode_ == 0 || oc.hard_floor) {
            push_cand(oc);
            return;
        }
        Cand adj = oc;
        if (play_obj_mode_ == 1) {
            adj.score = adj.score * 1.18f + 4.0f;
        } else if (play_obj_mode_ == 2) {
            adj.score *= 0.62f;
        }
        push_cand(adj);
    };
#else
    auto push_obj_cand = [&](const Cand& oc, bool = false) noexcept { push_cand(oc); };
#endif
    const bool dom_critical_retreat = !is_dry_infected && (in.health <= 40 && b.pressure >= 65.0f);
    const bool dom_heavy_air_outdoors = ((sky_shadow_ ? personal_air_threat : air_threat) >= 2u) && (sky_pen > 0.0f);
    bool dom_home_cap_duty = false;
    bool dom_neutral_target_duty = false;
    bool active_neutral_obj_duty = false;
    bool dd_reserved_planter_any = false;
    bool obj_peel_bypass = false;
    uint8_t obj_peel_intercept_z = kNoZone;
    if (!obj_tactics_) {
        b.obj_peeling = false;
        b.obj_peel_slot = -1;
    }
    bool own_flag_dropped_clutch_nearby = false;
    if (mode_id_ == botmode::MODE_CTF && !is_bot_carrier && in.team != kTeamNone) {
        for (uint32_t j = 0; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind == OBJ_COLLECT_ITEM && ob.owner_team == in.team &&
                (ob.obj_flags & kObjFlagEnemyOnly) == 0u) {
                const uint8_t ooz = (ob.zone_id < Z) ? ob.zone_id : mz;
                const uint16_t owd = graph_->walk_time_ds(mz, ooz);
                if (owd != kWalkUnreachable && owd <= 45u &&
                    detail::dist2d_sq(in.origin, ob.pos) <= 750.0f * 750.0f) {
                    own_flag_dropped_clutch_nearby = true;
                    break;
                }
            }
        }
    }

    if ((battlefront_core_on() || battlefront_flush_on()) && battlefront_objs_dirty_) {
        tick_battlefront_state(in.now_ms);
    }
    const bool bf_obj_on = battlefront_core_on() && is_respawn_objective_mode() && !is_non_respawn_protected(b, in);
    const float bf_bot_iq = botmode::curve3(skill_sheet_ ? bsp.game_sense : 60.0f, 0.15f, 0.60f, 0.95f);
    const bool bf_rookie_slip = (bf_bot_iq < 0.25f) &&
                                (((static_cast<uint32_t>(bot_ent) * 37u + b.spawn_count * 17u) % 100u) < 35u);
    int bf_dom_owned_count = 0;
    uint8_t bf_dom_third_flag_z = kNoZone;
    if (mode_id_ == botmode::MODE_DOM) {
        for (uint32_t j = 0u; j < obj_count_; ++j) {
            const auto& dob = objectives_[j];
            if (dob.kind != OBJ_CAPTURE_ZONE) continue;
            if (dob.owner_team == in.team && in.team != kTeamNone) ++bf_dom_owned_count;
            else if (dob.zone_id < Z) bf_dom_third_flag_z = dob.zone_id;
        }
    }
    bool bf_reserved_any_cap = false;

    for (uint32_t j = 0; j < obj_count_; ++j) {
        const auto& ob = objectives_[j];
        if (ob.kind == OBJ_NONE || ob.kind == OBJ_SURVIVE_HUNT || ob.kind == OBJ_FRONTLINE_ANCHOR) continue;
        const uint8_t oz = (ob.zone_id < Z) ? ob.zone_id : mz;
        const uint16_t wd = graph_->walk_time_ds(mz, oz);
        if (wd == kWalkUnreachable) continue;
        const float dist_fac = 1.0f / (1.0f + 0.014f * static_cast<float>(wd));

        Cand c{};
        c.intent = INTENT_OBJECTIVE;
        c.zone_id = oz;
        c.pos = ob.pos;
        c.obj_slot = static_cast<int16_t>(j);
        // Respect tight S&D bomb radii down to 16 u AND wide koth/dom/grnd capture radii up to 128 u
        c.radius = (ob.radius >= 16.0f) ? detail::clampf(ob.radius, 16.0f, 128.0f) : 32.0f;

        if (ob.kind == OBJ_CAPTURE_ZONE) {
            const bool ours = (ob.owner_team == in.team && in.team != kTeamNone);
            const bool contested = (ob.obj_flags & kObjFlagContested) != 0u;
            const bool hq_no_respawn = ours && ((ob.obj_flags & kObjFlagNoRespawnHolder) != 0u);
#ifdef BRAIN_MUTANT_REV22_HQ_PREUNLOCK_FREEZES_CRATE
            const bool hq_pre_unlock = false;
#else
            const bool hq_pre_unlock = ((mode_id_ == botmode::MODE_KOTH
#ifdef BOTNAV_GAME_T4
                                         || mode_id_ == botmode::MODE_TWAR
#endif
                                        ) && ob.owner_team == kTeamNone && !contested && ob.urgency < 0.75f);
#endif
            const bool koth_enemy_held = (ob.owner_team != kTeamNone && !ours);
            const uint8_t koth_buddy_cap = bf_obj_on
                ? static_cast<uint8_t>(botmode::koth_cap_limit(koth_enemy_held, static_cast<int>(team_size), true))
                : 3u;
            const bool koth_capper_buddy_exempt =
#ifdef BRAIN_MUTANT_REV22_HQ_BUDDY_SKIPS_CAPPER
                false;
#else
                ((mode_id_ == botmode::MODE_KOTH && !hq_pre_unlock && !ours && hq_dist_rank < koth_buddy_cap)
#ifdef BOTNAV_GAME_T4
                 || (mode_id_ == botmode::MODE_TWAR && !hq_pre_unlock && !ours &&
                     hq_dist_rank < ((ob.max_atk > 3u) ? ob.max_atk : static_cast<uint8_t>(3u)))
#endif
                );
#endif
            int dom_fi = -1;
            if (mode_strategy_ && mode_id_ == botmode::MODE_DOM && dom_out.action != botmode::DOM_NONE) {
                for (int k = 0; k < dom_flag_count; ++k) {
                    if (dom_flag_slots[static_cast<std::size_t>(k)] == static_cast<int32_t>(j)) {
                        dom_fi = k;
                        break;
                    }
                }
            }
            const bool is_dom_home_capper =
                mode_strategy_ && mode_id_ == botmode::MODE_DOM &&
                dom_out.action == botmode::DOM_CAP_NEAREST_UNOWNED &&
                dom_fi >= 0 && dom_fi == dom_out.target_flag_idx &&
                dom_home_dist_rank < 2u;
            if (buddy_active_flag() && !koth_capper_buddy_exempt) {
                const auto& bl = buddy_.link_of(bot_ent);
                if ((bl.buddy_role == botbuddy::ROLE_WINGMAN || bl.buddy_role == botbuddy::ROLE_OVERWATCH) &&
                    bl.buddy_reason == botbuddy::REASON_OBJ_COVER &&
                    buddy_now_u(in.now_ms) < bl.buddy_until_ms &&
                    bl.buddy_ent >= 0 && bl.buddy_ent < static_cast<int>(kMaxBots) &&
                    bots_[static_cast<std::size_t>(bl.buddy_ent)].my_zone == oz) {
#ifndef BRAIN_MUTANT_DOM_HOME_CAP_HIJACKED
                    const bool neutral_cap_bot_exempt =
                        (is_dom_home_capper ||
                         ((mode_id_ == botmode::MODE_GTNW || mode_id_ == botmode::MODE_ARENA) &&
                          count_capture_circle(bot_ent, in.team, ob) < static_cast<int>(ob.max_atk))) &&
                        ob.owner_team == kTeamNone &&
                        !bots_[static_cast<std::size_t>(bl.buddy_ent)].buddy_meta.is_human;
#else
                    const bool neutral_cap_bot_exempt = false;
#endif
                    if (!neutral_cap_bot_exempt) {
                        continue;  // hold 220-450 u offset cover instead of stacking on leader's cap
                    }
                }
            }
            const int team_on = count_team_zone(in.team, oz, bot_ent);

            // Tactical Utility v2.0 Helper 2: pick_objective_utility() (overlook-shifted Smoke + Hard-Cover Trophy).
            if (tactical_utility_ && play_nade_ && botutil::utility_mode_allowed(static_cast<botutil::ModeId>(mode_id_)) &&
                !in.in_hands_busy && wd <= 45u) {
                const auto ovw = (ctx >= 0) ? belief_->top_watcher_zone(ctx, oz) : botnav::belief::WatcherQuery{};
                botutil::ObjectiveUtilInput oui{};
                oui.enabled = true;
                oui.mode = static_cast<botutil::ModeId>(mode_id_);
                oui.equip_mask = b.prof.equip_mask;
                oui.archetype_id = static_cast<uint8_t>(b.prof.archetype);
                oui.skill = to_util_skill(bsp);
                oui.smoke_tactics_enabled = true;
                oui.in_hard_cover = b.util_ctx.in_hard_cover || (graph_->zone(mz)->cover_count > 0u && mz != oz);
                oui.dist_to_obj_u = std::sqrt(detail::dist2d_sq(in.origin, ob.pos));
                oui.has_enemy_overlook = ovw.ok && (ovw.watch_danger >= kWatchDangerWarm);
                oui.obj_pos = botutil::Vec3f{ob.pos.x, ob.pos.y, ob.pos.z};
                oui.enemy_overlook_pos = botutil::Vec3f{ovw.look_pt.x, ovw.look_pt.y, ovw.look_pt.z};
                oui.friendly_sniper_watching = has_friendly_overwatch_covering(in.team, oz, bot_ent);
                oui.human_aiming_across_lane = human_ctx.present && human_ctx.alive && human_ctx.same_team &&
                                               detail::dist2d_sq(Vec3f{human_ctx.origin.x, human_ctx.origin.y, human_ctx.origin.z}, ob.pos) <= 450.0f * 450.0f &&
                                               human_ctx.stealth_loadout;
                oui.human_stealth_near = human_stealth_near;
                oui.is_post_plant_or_defend = ours;
                const auto ouo = botutil::pick_objective_utility(oui);
                if (ouo.action != botutil::OBJ_UTIL_NONE) {
                    b.last_obj_util = ouo;
                    if (ouo.action == botutil::OBJ_UTIL_OVERLOOK_SMOKE || ouo.action == botutil::OBJ_UTIL_SMOKE_THERMAL_AMBUSH) {
                        b.util_smoke_valid = true;
                        b.util_smoke_target = Vec3f{ouo.smoke_target_pos.x, ouo.smoke_target_pos.y, ouo.smoke_target_pos.z};
                        c.act_kind = ACT_THROW_TACTICAL;
                        c.act_pt = b.util_smoke_target;
                        c.act_param = 1;
                    } else if (ouo.action == botutil::OBJ_UTIL_COVER_TROPHY) {
                        c.act_kind = ACT_PLACE_MINE;
                        c.act_pt = in.origin;
                        c.act_param = 0;
                    }
                }
            }

            // (Catch 3.1): Pre-unlock HQ / locked WaW War countdown staging.
            // When bf_obj_on is active, skip legacy INTENT_OBJECTIVE perimeter so Ring-2 pick_approach_denial_perch
            // (HIGHGROUND / HOLDOUT_PRIMARY) & Ring-3 cutoffs stage teammates cleanly!
#ifdef BOTNAV_GAME_T4
            const bool twar_locked_stage = (mode_id_ == botmode::MODE_TWAR && !contested && ob.expire_ms > 2800);
#else
            const bool twar_locked_stage = false;
#endif
            if (bf_obj_on && (hq_pre_unlock || twar_locked_stage)) {
                continue;
            }
            if (hq_pre_unlock) {
                uint8_t gz = oz;
                Vec3f gpt = ob.pos;
                bool v_ok = false, v_crouch = false;
                uint32_t v_idx = 0u;
                int32_t v_cap = 0;
                const bool got_stage = pick_spread_perimeter_zone(
                    oz, in.team, bot_ent, mz, bot_ent, true, gz, gpt,
                    is_overwatch_archetype(b.prof.archetype), ob.pos.z, true, in.now_ms,
                    &v_ok, &v_idx, &v_cap, &v_crouch,
                    in.gun_window_range, in.tact_offangle_0_100, in.health, true);
                c.zone_id = gz;
                c.pos = gpt;
                c.radius = v_ok ? kVantageGoalRadiusU : (got_stage ? 64.0f : 96.0f);
                c.score = 76.0f;
                c.urgent_interrupt = mode_wakeup_urgent;
                c.stance = v_ok ? (v_crouch ? 1 : 0) : 0;
                c.pace = 1;
                c.is_active = false;
                c.has_guard = true;
                c.guard_pt = ob.pos;
                c.guarded_obj_zone = oz;
                if (v_ok) {
                    c.vantage_assigned = true;
                    c.vantage_post_idx = v_idx;
                    c.vantage_hold_cap_ms = v_cap;
                    c.has_look = true;
                    c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                }
                push_obj_cand(c);
                continue;
            }

            // Bug #4 (ALWAYS-ON) + Opinion 2: HQ no-respawn defenders lock perimeter cover/windows!
            // WS2-2F: When > 3 alive defenders & uncontested under bf_obj_on, cap tight interior anchors to closest 3
            // (hq_dist_rank < 3) and spread remaining defenders onto exterior Green->Red approach-denial perches.
            if (hq_no_respawn) {
#ifndef BRAIN_MUTANT_WAVE0_HQ_DEFENDER_WANDERS
                suppress_solo_rush_mode = true;
#ifndef BRAIN_MUTANT_KOTH_DEFENDERS_CRAM_BUNKER
                const int hq_alive_mates = team_alive_count(bot_ent, in.team, in.alive);
                const bool hq_fwd_spread =
                    (bf_obj_on && mode_id_ == botmode::MODE_KOTH && hq_alive_mates > 3 &&
                     !contested && hq_dist_rank >= 3u);
                if (hq_fwd_spread && ctx >= 0) {
                    std::array<uint8_t, 256> hq_def_spawn_excl{};
                    build_obj_spawn_excl_mask(b, in.team, hq_def_spawn_excl);
                    const uint8_t en_front = (tctx >= 0) ? en_front_zone_[static_cast<std::size_t>(tctx)] : kNoZone;
                    const auto perch = pick_approach_denial_perch(
                        bot_ent, b, in, mz, ctx, oz, ob.pos, en_front, hq_def_spawn_excl, true);
                    if (perch.ok && perch.green_zone < Z) {
                        c.zone_id = perch.green_zone;
                        c.pos = perch.pos;
                        c.radius = perch.radius;
                        c.score = 90.0f;
                        c.hard_floor = true;
                        c.urgent_interrupt = mode_wakeup_urgent;
                        c.stance = perch.stance;
                        c.pace = 2;
                        c.is_active = false;
                        c.has_guard = true;
                        c.guard_pt = ob.pos;
                        c.guarded_obj_zone = oz;
                        c.has_look = true;
                        c.look_pt = perch.look_pt;
                        if (perch.vantage_assigned) {
                            c.vantage_assigned = true;
                            c.vantage_post_idx = perch.vantage_post_idx;
                            c.vantage_hold_cap_ms = perch.hold_cap_ms;
                        }
                        push_obj_cand(c);
                        continue;
                    }
                }
#endif
                uint8_t gz = oz;
                Vec3f gpt = ob.pos;
                bool v_ok = false, v_crouch = false;
                uint32_t v_idx = 0u;
                int32_t v_cap = 0;
                const bool got_perim = pick_spread_perimeter_zone(
                    oz, in.team, bot_ent, mz, bot_ent, true, gz, gpt,
                    is_overwatch_archetype(b.prof.archetype), ob.pos.z, true, in.now_ms,
                    &v_ok, &v_idx, &v_cap, &v_crouch,
                    in.gun_window_range, in.tact_offangle_0_100, in.health, true);
                c.zone_id = gz;
                c.pos = gpt;
                c.radius = v_ok ? kVantageGoalRadiusU : (got_perim ? 48.0f : 96.0f);
                c.score = contested ? 96.0f : 90.0f;
                c.hard_floor = true;
                c.urgent_interrupt = contested || mode_wakeup_urgent;
                c.stance = v_ok ? (v_crouch ? 1 : 0) : 1;
                c.pace = 2;
                c.is_active = false;
                c.has_guard = true;
                c.guard_pt = ob.pos;
                c.guarded_obj_zone = oz;
                if (v_ok) {
                    c.vantage_assigned = true;
                    c.vantage_post_idx = v_idx;
                    c.vantage_hold_cap_ms = v_cap;
                    c.has_look = true;
                    c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                }
                push_obj_cand(c);
                continue;
#endif
            }

            if (!ours || contested) {
                // Proposal D+ WS2.1 & WS2.2: Mode-accurate en-route + on-flag capper reservation (human = Slot #1)
                // and contested-only, human-first 2.5 s cover wave-sync!
                int bf_cap_limit = 99;
                int bf_cap_rank = 0;
                bool bf_human_leads = false;
                bool bf_human_slot1 = false;
                bool bf_has_trailing = false;
                int bf_phys_on = 0;
                bool bf_reserved_near = false;
                bool bf_is_reserved_capper = true;
                const bool koth_crit_ret_pre = (in.health <= 40 && b.pressure >= 65.0f);
                const bool koth_air_out_pre =
                    sd_shelter_pushed &&
                    (graph_->zone(mz)->sky_exposure > kSkyCoverMaxExposure ||
                     graph_->zone(oz)->sky_exposure > kSkyCoverMaxExposure);
                const float my_cap_r_pre = (ob.radius >= 16.0f) ? ob.radius : 96.0f;
                const bool my_phys_on_pre =
                    (detail::dist2d_sq(in.origin, ob.pos) <= my_cap_r_pre * my_cap_r_pre &&
                     std::fabs(in.origin.z - ob.pos.z) <= 64.0f);
#ifdef BRAIN_MUTANT_KOTH_STUCK_STEALS_SLOT
                (void)my_phys_on_pre;
                const bool self_bad_zone_yield = false;
#else
                const bool self_bad_zone_yield =
                    (bf_obj_on && !my_phys_on_pre && is_bad_zone(b, oz, in.now_ms));
#endif
                if (bf_obj_on) {
                    bf_cap_limit = mode_eff_cap_limit(ob, static_cast<int>(team_size), is_dom_home_capper,
                                                      bf_dom_owned_count, contested, hq_pre_unlock, in.team);
                    bf_cap_rank = compute_bot_cap_rank(bot_ent, in, j, ob, oz, wd, bf_cap_limit,
                                                       bf_human_leads, bf_human_slot1, bf_has_trailing,
                                                       bf_phys_on, bf_reserved_near);
                    const int eff_limit_for_bot = (bf_bot_iq < 0.25f) ? (bf_cap_limit + 1) : bf_cap_limit;
                    // WS2-2C: For enemy-held HQ on large maps, extend en-route capper hysteresis past 4.5 s
                    // while still actively en route (never arrived/bad_path/retreating/peeling) using bf_cap_limit.
                    const bool koth_en_route_hold =
                        (mode_id_ == botmode::MODE_KOTH && ob.owner_team != kTeamNone && !ours) &&
                        !in.corridor_arrived && !in.corridor_bad_path &&
                        !koth_crit_ret_pre && !koth_air_out_pre && !b.obj_peeling &&
                        (bf_cap_rank <= bf_cap_limit);
                    // Cap-rank hysteresis for an already-committed active capper inside
                    // commit_until_ms so rank-edge oscillation never shatters the 4.5 s lock into OBJ<->PERCH ping-pong.
                    const bool already_committed_capper =
                        b.last_decision.valid &&
                        b.last_decision.intent == INTENT_OBJECTIVE &&
                        b.committed_obj_slot == static_cast<int16_t>(j) &&
                        (in.now_ms < b.commit_until_ms || koth_en_route_hold) &&
                        !in.corridor_bad_path;
                    const int team_cappers_on_slot =
                        (tctx >= 0 && j < kMaxObjectives)
                            ? static_cast<int>(committed_cappers_[static_cast<std::size_t>(tctx)][j])
                            : 0;
                    const bool keep_committed_capper =
                        already_committed_capper && (bf_cap_limit > 0) &&
                        (team_cappers_on_slot <= bf_cap_limit + 1);
                    bf_is_reserved_capper =
                        (bf_cap_limit > 0) &&
                        (bf_cap_rank < eff_limit_for_bot || bf_rookie_slip || keep_committed_capper);
                    if (self_bad_zone_yield) {
                        bf_is_reserved_capper = false;
                    }
                    if (mode_id_ == botmode::MODE_KOTH && koth_crit_ret_pre) {
                        bf_is_reserved_capper = false;
                    }
                    if (bf_is_reserved_capper) bf_reserved_any_cap = true;
                }
                // Active take / contest: boosted strongly by TeamHunger (anti-snowball)
                float obj_dist = dist_fac;
#ifndef BRAIN_MUTANT_DOM_NO_DIST_FLOOR
                if (mode_strategy_ && mode_id_ == botmode::MODE_DOM &&
                    (is_dom_home_capper || !tr.is_holdout) &&
                    !(dom_out.action == botmode::DOM_DEFEND_OWNED_TWO && !ours)) {
                    obj_dist = 0.70f + 0.30f * dist_fac;
                }
#endif
                if (mode_id_ == botmode::MODE_GTNW || mode_id_ == botmode::MODE_ARENA) {
                    obj_dist = 0.70f + 0.30f * dist_fac;
                }
                float base = (contested ? 78.0f : 68.0f) * (0.65f + 0.35f * ob.urgency) * obj_dist;
                const float team_drive = detail::clampf(1.0f + 0.45f * d_plan + 0.20f * d_fight - 0.15f * d_death, 0.55f, 1.85f);
                base *= team_drive;
                const int eff_team_on = (is_dom_home_capper
#ifdef BOTNAV_GAME_T4
                                         || mode_id_ == botmode::MODE_TWAR
#endif
                                        )
                    ? count_dom_capture_circle(bot_ent, in.team, ob)
                    : ((mode_id_ == botmode::MODE_KOTH || mode_id_ == botmode::MODE_GTNW || mode_id_ == botmode::MODE_ARENA)
                           ? count_capture_circle(bot_ent, in.team, ob)
                           : team_on);
                if (eff_team_on >= static_cast<int>(ob.max_atk)) {
                    float spread = 0.55f;
                    if constexpr (kMaxBots > 18) {
                        const int overflow = eff_team_on - static_cast<int>(ob.max_atk);
                        // Spec 3 Pillar F: progressive decay for large-lobby overflow (6..32 bots on
                        // single-flag WAR/HQ) so excess teammates spread onto flank/cutoff BTZ zones.
                        if (overflow > 1) {
                            spread = 0.55f / (1.0f + 0.35f * static_cast<float>(overflow - 1));
                        }
                    }
                    base *= spread;
                }
                const float raw_base = base;
                bool boyc = false;
                base += zone_modifiers(oz, !contested, boyc, true);
                if (boyc) note_boycott(oz, raw_base);
                // Mode Strategies: Dynamic Nearest-2-Cap Domination & HQ Flood / Drop Zone Outer Slayer
                if (mode_strategy_ && mode_id_ == botmode::MODE_DOM && dom_out.action != botmode::DOM_NONE) {
                    if (!bf_obj_on || bf_is_reserved_capper) {
                        apply_dom_capture_score(bot_ent, in.team, ob, dom_fi, dom_out, ours, contested, boyc,
                                                is_dom_home_capper, tr.is_holdout, dom_critical_retreat,
                                                dom_heavy_air_outdoors, eff_team_on,
                                                base, c.radius, dom_home_cap_duty, dom_neutral_target_duty);
                        if (dom_home_cap_duty) active_neutral_obj_duty = true;
                    } else {
                        // Non-capper in Battlefront Domination: yield flagpole to Ring-2/Ring-3 roles!
                        base *= 0.45f;
                    }
                } else if (mode_id_ == botmode::MODE_GTNW || mode_id_ == botmode::MODE_ARENA) {
                    const bool ga_critical_retreat =
                        (in.health <= 40 && b.pressure >= 65.0f) ||
                        ((match_.mode_flags & kModeFlagFiniteLives) != 0u && in.health < 45);
                    const bool ga_heavy_air_outdoors =
                        sd_shelter_pushed &&
                        (graph_->zone(mz)->sky_exposure > kSkyCoverMaxExposure ||
                         graph_->zone(oz)->sky_exposure > kSkyCoverMaxExposure);
                    // Living non-retreating bot distance rank (excluding humans)
                    int ga_cap_rank = 0;
                    const float ga_my_d2 = detail::dist2d_sq(in.origin, ob.pos);
                    for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                        if (ai == bot_ent) continue;
                        const auto& ao = bots_[static_cast<std::size_t>(ai)];
                        if (!ao.active || !ao.alive || ao.team != in.team || ao.my_zone >= Z || ao.buddy_meta.is_human) continue;
                        if (ao.last_decision.valid &&
                            (ao.last_decision.intent == INTENT_COVER_RETREAT ||
                             ao.last_decision.intent == INTENT_STREAK_SHELTER)) {
                            continue;
                        }
                        const uint16_t awd = graph_->walk_time_ds(ao.my_zone, oz);
                        if (awd == kWalkUnreachable) continue;
                        const float ad2 = detail::dist2d_sq(ao.origin, ob.pos);
                        if (awd < wd || (awd == wd && (ad2 < ga_my_d2 - 1.0f || (std::fabs(ad2 - ga_my_d2) <= 1.0f && ai < bot_ent)))) {
                            ++ga_cap_rank;
                        }
                    }
                    const int ga_team_phys_on = eff_team_on;
                    const bool ga_not_full = (eff_team_on < static_cast<int>(ob.max_atk)) && !boyc;
                    if (mode_id_ == botmode::MODE_GTNW) {
                        const bool gtnw_reserved = bf_obj_on
                            ? (bf_is_reserved_capper || (ga_team_phys_on == 0 && ga_cap_rank < 2))
                            : (ga_cap_rank < 4);
                        if (gtnw_reserved && ga_not_full) {
                            if (bf_obj_on) bf_reserved_any_cap = true;
                            if (!ga_critical_retreat && !ga_heavy_air_outdoors) {
                                base = std::max(base, 88.0f);
                                if (!contested && base > 92.0f) base = 92.0f;
                                active_neutral_obj_duty = true;
                            } else {
                                base = std::min(base, ga_heavy_air_outdoors ? 70.0f : 85.0f);
                            }
                        } else if (bf_obj_on && !gtnw_reserved) {
                            base *= 0.45f;
                        }
                    } else {
                        // MODE_ARENA (1-life finite lives)
                        const bool arena_reserved = (ga_cap_rank < 2);
                        if (arena_reserved && ga_not_full) {
                            if (!ga_critical_retreat && !ga_heavy_air_outdoors) {
                                base = std::max(base, 86.0f);
                                if (!contested && base > 90.0f) base = 90.0f;
                                active_neutral_obj_duty = true;
                            } else {
                                base = std::min(base, ga_heavy_air_outdoors ? 70.0f : 85.0f);
                            }
                        }
                    }
                } else if (mode_strategy_ && (mode_id_ == botmode::MODE_KOTH || mode_id_ == botmode::MODE_GRND
#ifdef BOTNAV_GAME_T4
                                              || mode_id_ == botmode::MODE_TWAR
#endif
                                             )) {
#ifdef BOTNAV_GAME_T4
                    const bool is_koth_or_twar = (mode_id_ == botmode::MODE_KOTH || mode_id_ == botmode::MODE_TWAR);
                    const bool twar_blitz_team = (mode_id_ == botmode::MODE_TWAR && is_team_twar_blitzkrieg(in.team, ob));
                    const bool twar_blitz_capper = bf_obj_on
                        ? (twar_blitz_team && !hq_pre_unlock && bf_is_reserved_capper)
                        : (mode_id_ == botmode::MODE_TWAR && !hq_pre_unlock && ob.urgency >= 0.95f &&
                           hq_dist_rank < ((ob.max_atk > 3u) ? ob.max_atk : static_cast<uint8_t>(3u)));
#else
                    const bool is_koth_or_twar = (mode_id_ == botmode::MODE_KOTH);
                    const bool twar_blitz_capper = false;
#endif
#ifdef BRAIN_MUTANT_T3_KOTH_ORBITS_EMPTY_HQ
                    const bool koth_empty_step_in = false;
#elif defined(BRAIN_MUTANT_REV22_HQ_STEPIN_ZONE_ONLY)
                    int team_phys_on = 0;
                    if (is_koth_or_twar && !hq_pre_unlock && !ours && in.team != kTeamNone) {
                        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                            if (ai == bot_ent) continue;
                            const auto& ao = bots_[static_cast<std::size_t>(ai)];
                            if (ao.active && ao.alive && ao.team == in.team && ao.my_zone == oz) {
                                ++team_phys_on;
                            }
                        }
                    }
                    const bool koth_empty_step_in =
                        (is_koth_or_twar && !hq_pre_unlock && !ours && team_phys_on == 0);
#else
                    int team_phys_on = 0;
                    int nearer_slayers = 0;
                    const bool exclude_legacy_top3 = (!bf_obj_on && hill_out.action == botmode::HILL_OUTER_SLAYER);
                    if (is_koth_or_twar && !hq_pre_unlock && !ours && in.team != kTeamNone &&
                        (!exclude_legacy_top3 || wd <= 60u)) {
                        const float cap_r = (ob.radius >= 16.0f) ? ob.radius : 96.0f;
                        const float cap_r2 = cap_r * cap_r;
                        const float my_ob_d2 = detail::dist2d_sq(in.origin, ob.pos);
                        // In legacy (!bf_obj_on) mode, exclude the top-3 HILL_ANCHOR_INSIDE bots so nearest 2
                        // nearby (<= 60 ds) outer slayers step into an empty HQ; in bf_obj_on mode, rank all living
                        // non-retreating bots globally so strictly nearest 2 rescue cross-map without piling extra bodies.
                        struct RankKey { uint16_t wd; float d2; int id; };
                        RankKey top3[3] = {
                            {kWalkUnreachable, 1e30f, 0x7fffffff},
                            {kWalkUnreachable, 1e30f, 0x7fffffff},
                            {kWalkUnreachable, 1e30f, 0x7fffffff},
                        };
                        if (exclude_legacy_top3) {
                            for (int bi = 0; bi < static_cast<int>(kMaxBots); ++bi) {
                                const auto& bo = bots_[static_cast<std::size_t>(bi)];
                                if (!bo.active || !bo.alive || bo.team != in.team || bo.buddy_meta.is_human) continue;
                                if (bo.last_decision.valid &&
                                    (bo.last_decision.intent == INTENT_COVER_RETREAT ||
                                     bo.last_decision.intent == INTENT_STREAK_SHELTER)) {
                                    continue;
                                }
                                const uint16_t bwd = (bo.my_zone < Z) ? graph_->walk_time_ds(bo.my_zone, oz) : kWalkUnreachable;
                                if (bwd == kWalkUnreachable) continue;
                                const float bd2 = detail::dist2d_sq(bo.origin, ob.pos);
                                const RankKey rk{bwd, bd2, bi};
                                for (int s = 0; s < 3; ++s) {
                                    const bool better = (rk.wd < top3[s].wd) ||
                                        (rk.wd == top3[s].wd &&
                                         (rk.d2 < top3[s].d2 - 1.0f ||
                                          (std::fabs(rk.d2 - top3[s].d2) <= 1.0f && rk.id < top3[s].id)));
                                    if (better) {
                                        for (int t = 2; t > s; --t) top3[t] = top3[t - 1];
                                        top3[s] = rk;
                                        break;
                                    }
                                }
                            }
                        }
                        bool human_slot_counted = false;
                        // Global rescue across all reachable zones under bf_obj_on (wd < kWalkUnreachable; no 60 ds cap!);
                        // legacy !bf_obj_on outer slayers keep <= 60 ds cap so cross-map slayers split off-hill cleanly.
                        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                            if (ai == bot_ent) continue;
                            const auto& ao = bots_[static_cast<std::size_t>(ai)];
                            if (!ao.active || !ao.alive || ao.team != in.team) continue;
                            const float ad2 = detail::dist2d_sq(ao.origin, ob.pos);
                            const bool a_phys_on = (ad2 <= cap_r2 && std::fabs(ao.origin.z - ob.pos.z) <= 64.0f);
                            if (a_phys_on) {
                                ++team_phys_on;
                                if (ao.buddy_meta.is_human) human_slot_counted = true;
                            }
                            if (ao.buddy_meta.is_human) continue;
                            if (bf_obj_on && is_stuck_capper_for_slot(ao, oz, a_phys_on, in.now_ms)) continue;
                            if (ao.my_zone < Z) {
                                if (ao.last_decision.valid &&
                                    (ao.last_decision.intent == INTENT_COVER_RETREAT ||
                                     ao.last_decision.intent == INTENT_STREAK_SHELTER)) {
                                    continue;
                                }
                                if (exclude_legacy_top3 &&
                                    (ai == top3[0].id || ai == top3[1].id || ai == top3[2].id)) {
                                    continue;
                                }
                                const uint16_t awd = graph_->walk_time_ds(ao.my_zone, oz);
                                if (awd == kWalkUnreachable) continue;
                                if (exclude_legacy_top3 && awd > 60u) continue;
                                if (awd < wd || (awd == wd &&
                                    (ad2 < my_ob_d2 - 1.0f || (std::fabs(ad2 - my_ob_d2) <= 1.0f && ai < bot_ent)))) {
                                    ++nearer_slayers;
                                }
                            }
                        }
                        if (!human_slot_counted && tctx >= 0) {
                            const auto& hc = human_ctx_[static_cast<std::size_t>(tctx)];
                            if (hc.present && hc.alive && hc.same_team) {
                                const Vec3f hp{hc.origin.x, hc.origin.y, hc.origin.z};
                                if (detail::dist2d_sq(hp, ob.pos) <= cap_r2 &&
                                    std::fabs(hp.z - ob.pos.z) <= 64.0f) {
                                    ++team_phys_on;
                                }
                            }
                        }
                    }
                    const bool koth_empty_step_in =
                        (is_koth_or_twar && !hq_pre_unlock && !ours &&
                         (!exclude_legacy_top3 || wd <= 60u) &&
                         team_phys_on == 0 && nearer_slayers < 2 &&
                         (!bf_obj_on || !bf_reserved_near) &&
                         !self_bad_zone_yield &&
                         !(bf_obj_on && koth_crit_ret_pre));
#endif
                    const bool koth_critical_retreat = koth_crit_ret_pre;
                    const bool koth_heavy_air_outdoors = koth_air_out_pre;
                    const bool koth_designated_capper =
                        (mode_id_ == botmode::MODE_KOTH && !hq_pre_unlock && !ours) &&
                        (bf_obj_on
#ifdef BRAIN_MUTANT_KOTH_RANK_DESYNC
                             ? ((bf_is_reserved_capper && hill_out.action != botmode::HILL_OUTER_SLAYER) || koth_empty_step_in)
#else
                             ? (bf_is_reserved_capper || koth_empty_step_in)
#endif
                             : (hill_out.action == botmode::HILL_ANCHOR_INSIDE ||
                                hill_out.action == botmode::HILL_FLOOD_BREACH ||
                                koth_empty_step_in));
                    if (koth_empty_step_in && bf_obj_on) {
                        bf_reserved_any_cap = true;
                    }
                    if (bf_obj_on && !bf_is_reserved_capper && !koth_empty_step_in) {
                        // Battlefront WS2.1: non-cappers skip unconditional flagpole rush floors & let Ring-2/3 win!
                        base *= 0.45f;
                    } else if (koth_designated_capper) {
                        if (!koth_critical_retreat && !koth_heavy_air_outdoors) {
                            base = std::max(base + 24.0f, 92.0f);
                            if (!contested && base > 93.5f) base = 93.5f;
                            c.radius = 56.0f;
#ifdef BRAIN_MUTANT_KOTH_ENEMY_HQ_PERCH_LOCKS
                            if (ob.owner_team == kTeamNone) active_neutral_obj_duty = true;
#else
                            active_neutral_obj_duty = true;
#endif
                        } else {
                            base += 24.0f;
                            const float crit_cap = bf_obj_on ? 82.0f : 88.5f;
                            if (koth_critical_retreat && base > crit_cap) base = crit_cap;
                            if (koth_heavy_air_outdoors && base > 70.0f) base = 70.0f;
                        }
                    } else if (hill_out.action == botmode::HILL_FLOOD_BREACH) {
                        if (is_koth_or_twar) {
                            if (base < 68.0f) base = 68.0f;
                            base += 24.0f;
                            c.radius = 56.0f;
                        } else {
                            base += 18.0f;
                        }
                    } else if ((hill_out.action == botmode::HILL_ANCHOR_INSIDE || twar_blitz_capper) &&
                               (is_koth_or_twar || mode_id_ == botmode::MODE_GRND)) {
#ifndef BRAIN_MUTANT_T3_KOTH_NO_ANCHOR_CAP_BOOST
                        // Live HQ / War cappers decisively beat footsteps/Bloodlust/blind hunt (92 priority) & step inside 56 u!
                        if (is_koth_or_twar) {
                            if (base < 68.0f) base = 68.0f;
                            base += twar_blitz_capper ? 28.0f : 24.0f;
                            c.radius = 56.0f;
                        } else if (bf_obj_on && bf_is_reserved_capper) {
                            // Give far-spawning Drop Zone (MODE_GRND) reserved scorers the same
                            // >= 92 floor as KOTH/TWAR so they decisively beat 78-88 approach-denial perches!
                            if (base < 68.0f) base = 68.0f;
                            base += 24.0f;
                        } else {
                            base += 22.0f;
                        }
#endif
                    } else if (hill_out.action == botmode::HILL_OUTER_SLAYER && koth_empty_step_in) {
                        // Nobody inside the capture circle yet and this outer slayer is among nearest 2: step inside!
                        if (base < 68.0f) base = 68.0f;
                        base += 24.0f;
                        c.radius = 56.0f;
#ifdef BRAIN_MUTANT_T3_KOTH_NO_OUTER_SLAYER
                    } else if (hill_out.action == botmode::HILL_OUTER_SLAYER && mode_id_ == botmode::MODE_GRND) {
#else
                    } else if (hill_out.action == botmode::HILL_OUTER_SLAYER &&
                               (is_koth_or_twar || mode_id_ == botmode::MODE_GRND)) {
#endif
                        if (bf_obj_on) {
                            // Handled by Green->Red pick_approach_denial_perch & eval_frontline_cutoff_or_flank!
                            base *= 0.45f;
                        } else {
                            uint8_t gz = oz;
                            Vec3f gpt = ob.pos;
                            const bool is_hq = is_koth_or_twar;
                            const bool prefer_hg = is_hq && is_overwatch_archetype(b.prof.archetype);
                            bool v_ok = false, v_crouch = false;
                            uint32_t v_idx = 0u;
                            int32_t v_cap = 0;
                            if (pick_spread_perimeter_zone(oz, in.team, bot_ent, mz, bot_ent, is_hq, gz, gpt,
                                                           prefer_hg, ob.pos.z, is_hq, in.now_ms,
                                                           is_hq ? &v_ok : nullptr,
                                                           is_hq ? &v_idx : nullptr,
                                                           is_hq ? &v_cap : nullptr,
                                                           is_hq ? &v_crouch : nullptr,
                                                           in.gun_window_range, in.tact_offangle_0_100, in.health, is_hq)) {
                                c.zone_id = gz;
                                c.pos = gpt;
                                c.radius = (is_hq && v_ok) ? kVantageGoalRadiusU : 64.0f;
                                if (is_hq) {
                                    // Single-HQ cross-map distance shouldn't drop HQ perimeter duty below blind zero-enemy roaming.
                                    if (base < 54.0f) base = 54.0f;
                                    base += 18.0f;
                                    c.has_guard = true;
                                    c.guard_pt = ob.pos;
                                    c.guarded_obj_zone = oz;
                                    if (v_ok) {
                                        base += 8.0f;  // match HOLDOUT vantage bonus so Snipers/Marksmen take HQ windows!
                                        c.vantage_assigned = true;
                                        c.vantage_post_idx = v_idx;
                                        c.vantage_hold_cap_ms = v_cap;
                                        c.stance = v_crouch ? 1 : 0;
                                        c.has_look = true;
                                        c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                                    }
                                }
                            }
                        }
                    }
                } else if (bf_obj_on && !bf_is_reserved_capper) {
                    base *= 0.45f;
                }
                c.score = base;
                c.is_active = true;
                c.urgent_interrupt = mode_wakeup_urgent || hq_just_unlocked;
                c.hold_on_arrival = true;  // hold DOM flag through arrival until captured!
                c.pace = (tm.confidence < -0.25f || b.confidence < b.base_conf - 15.0f) ? 2 : 1;
                // Arena (1-life): careful gun-up approach near the flag while enemies remain alive
                // (placed strictly AFTER confidence-based c.pace so it is never overwritten back to 1!).
                if (mode_id_ == botmode::MODE_ARENA && wd <= 35u) {
                    const int opp_team = (in.team == kTeamAxis) ? kTeamAllies
                                       : ((in.team == kTeamAllies) ? kTeamAxis : kTeamNone);
                    if (opp_team != kTeamNone && team_alive_count(-1, opp_team, false) > 0) {
                        c.pace = 2;
                    }
                }

                // WS2.2: Contested-Only, Human-First 2.5 s Cover Wave-Sync (War / Dom / HQ)!
                if (bf_obj_on && bf_is_reserved_capper && mode_id_ != botmode::MODE_GRND &&
                    !is_team_twar_blitzkrieg(in.team, ob)) {
                    const bool obj_hot_or_contested =
                        contested ||
                        (ctx >= 0 && (belief_->expected_enemies(ctx, oz) >= 0.30f ||
                                      belief_->killbox_at(ctx, oz) >= 0.70f));
                    const float d2_ob = detail::dist2d_sq(in.origin, ob.pos);
                    const bool in_stage_band = (d2_ob >= 180.0f * 180.0f && d2_ob <= 380.0f * 380.0f);
                    if (bf_human_leads || bf_phys_on > 0 || !obj_hot_or_contested || in.has_target) {
                        if (b.wave_stage_until_ms > in.now_ms && b.wave_stage_obj_slot == static_cast<int16_t>(j)) {
                            b.wave_stage_until_ms = 0;
                            b.wave_stage_done_until_ms = in.now_ms + 6000;
                        }
                    } else if (bf_cap_rank == 0 && bf_has_trailing && in_stage_band &&
                               in.now_ms >= b.wave_stage_done_until_ms) {
                        if (b.wave_stage_obj_slot != static_cast<int16_t>(j) || b.wave_stage_until_ms <= 0) {
                            b.wave_stage_obj_slot = static_cast<int16_t>(j);
                            b.wave_stage_until_ms = in.now_ms + 2500;
                        }
                        if (in.now_ms < b.wave_stage_until_ms) {
                            Vec3f stage_pt = in.origin;
                            const auto* mzd = graph_->zone(mz);
                            if (mzd && mzd->cover_count > 0u) {
                                const Vec3f cp{mzd->cover_pos[0][0], mzd->cover_pos[0][1], mzd->cover_pos[0][2]};
                                const float cd2 = detail::dist2d_sq(cp, ob.pos);
                                if (cd2 >= 180.0f * 180.0f && cd2 <= 420.0f * 420.0f) {
                                    stage_pt = cp;
                                }
                            }
                            c.zone_id = mz;
                            c.pos = stage_pt;
                            c.radius = 48.0f;
                            c.stance = 1;
                            c.pace = 2;
                            c.in_wave_stage = true;
                            c.hold_on_arrival = false;
                            c.has_look = true;
                            c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                        } else {
                            b.wave_stage_until_ms = 0;
                            b.wave_stage_done_until_ms = in.now_ms + 6000;
                        }
                    }
                }
                // Pointman / Rusher stun-first tactical entry into contested or hot capture zone (§3.1)
                if (c.act_kind == ACT_NONE && tr.prefers_tactical_entry && !in.has_target && wd <= 35u &&
                    (contested || (ctx >= 0 && belief_->expected_enemies(ctx, oz) >= 0.30f))) {
                    if ((b.prof.equip_mask & kEquipFlashStun) != 0u) {
                        c.act_kind = ACT_THROW_TACTICAL;
                        c.act_pt = ob.pos;
                        c.act_param = 0;
                    } else if ((b.prof.equip_mask & kEquipSmoke) != 0u &&
                               !has_friendly_overwatch_covering(in.team, oz, bot_ent)) {
                        c.act_kind = ACT_THROW_TACTICAL;
                        c.act_pt = ob.pos;
                        c.act_param = 1;
                    }
                }

                // Workstreams 1 & 3 (bots_obj_tactics): Trigger-safe in-zone cover/spread, arrival-only tactical
                // crouch/prone, initial approach look, and simultaneous-peel-safe imminent-danger peel-off!
                if (obj_tactics_ && !c.in_wave_stage && c.zone_id == oz) {
                    const int cap_rank_eff = bf_obj_on ? bf_cap_rank : static_cast<int>(hq_dist_rank);
                    b.last_obj_cap_rank = cap_rank_eff;

                    // Workstream 1: Trigger-safe cover/spread spot + strict arrival-envelope invariant
                    // (strictly AFTER mode scoring so c.radius = 56.0f can never break the envelope!).
                    bool spot_has_cover = false;
                    pick_capture_zone_spot(bot_ent, b, in, j, ob, oz, ctx, cap_rank_eff,
                                           c.pos, c.radius, spot_has_cover);

                    // Arrival-only tactical stance (multi-game WaW safe: transit stays c.stance = 0 unconditionally!)
                    if (!in.corridor_arrived) {
                        c.stance = 0;
                    } else if (mz == oz) {
                        const ArchetypeId aid = b.prof.archetype;
                        const bool is_shotgun_or_cqc =
                            (b.mode_ctx.gun_weapon_class == botmode::WEAP_SHOTGUN) || in.reload_by_shell;
                        const bool prone_arch_ok =
                            (aid == ARCH_TEAMPLAYER || aid == ARCH_CAMPER || aid == ARCH_SNIPER ||
                             aid == ARCH_MARKSMAN || aid == ARCH_RAT || aid == ARCH_HEAVY ||
                             aid == ARCH_RIFLEMAN || aid == ARCH_SWEAT);
                        const bool stand_arch =
                            (aid == ARCH_RUSHER || aid == ARCH_RAMBO || aid == ARCH_GREMLIN);
                        const uint32_t sroll = (static_cast<uint32_t>(bot_ent) * 73u +
                                                static_cast<uint32_t>(j) * 31u +
                                                b.spawn_seq * 17u) % 100u;
                        const bool open_sky = (graph_->zone(oz)->sky_exposure >= 0.35f);
                        const uint32_t prone_pct = open_sky ? 35u : 20u;
                        if (in.is_riotshield || b.prof.skill_band == 0u || (stand_arch && sroll < 35u)) {
                            c.stance = 0;  // ~15-20% stand minority (Rookies, Riot Shield, aggressive Rushers)
                        } else if (ambush_prone_ && prone_arch_ok && !is_shotgun_or_cqc &&
                                   !b.prof.holding_close_gun && !spot_has_cover && sroll < prone_pct) {
                            c.stance = 2;  // Prone on exposed open ground for fitting archetypes
                        } else {
                            c.stance = 1;  // Default tactical crouch behind cover/crates
                        }
                    }

                    // Seed an initial cleared >=260 u look point along the primary approach sector
                    // so AmbushProneTable has a valid watch vector on tick 1.
                    if (!c.has_look) {
                        Vec3f init_look{};
                        if (pick_capture_zone_initial_look(oz, in.team, ctx, c.pos, init_look)) {
                            c.has_look = true;
                            c.look_pt = init_look;
                        }
                    }

                    // Workstream 3: Simultaneous-peel-safe imminent-danger peel-off (NEVER on contested,
                    // NEVER last anchor, NEVER at progress_01 >= 0.55f!).
                    const int active_unpeeled = count_active_unpeeled_mates_on_obj(bot_ent, in.team, j, ob);
                    const int min_anchors = (mode_id_ == botmode::MODE_GRND)
                        ? ((team_size <= 4u) ? 1 : 2)
                        : 1;
                    const bool finish_cap_guard = (!ours && !contested && ob.progress_01 >= 0.55f);
                    const bool can_peel_guard = (active_unpeeled >= min_anchors) && !finish_cap_guard && !contested;

                    // Strictly external approaching threats (NEVER contested!)
                    bool danger_ear = false;
                    if (b.ear_inv_active && in.now_ms < b.ear_inv_until_ms &&
                        detail::dist2d_sq(in.origin, b.ear_inv_pos) <= 480.0f * 480.0f) {
                        danger_ear = true;
                    } else if (in.has_ear_cue && in.now_ms >= in.ear_cue_ms &&
                               (in.now_ms - in.ear_cue_ms) <= 4000 &&
                               detail::dist2d_sq(in.origin, in.ear_cue_pos) <= 480.0f * 480.0f) {
                        danger_ear = true;
                    }
                    uint8_t danger_adj_z = kNoZone;
                    if (ctx >= 0) {
                        float best_adj_e = 0.449f;
                        for (uint32_t ezi = 0u; ezi < Z; ++ezi) {
                            const uint8_t ez = static_cast<uint8_t>(ezi);
                            if (ez == oz) continue;
                            const uint16_t ewd = graph_->walk_time_ds(oz, ez);
                            if (ewd == kWalkUnreachable || ewd > 22u) continue;
                            const float ee = belief_->expected_enemies(ctx, ez);
                            if (ee >= 0.45f && ee > best_adj_e) {
                                best_adj_e = ee;
                                danger_adj_z = ez;
                            }
                        }
                    }
                    const bool danger_trade_or_hit =
                        (b.pressure >= 45.0f) ||
                        (buddy_active_flag() && buddy_.link_of(bot_ent).buddy_reason == botbuddy::REASON_TRADE_SWING);
                    const bool obj_imminent_danger = danger_ear || (danger_adj_z < Z) || danger_trade_or_hit;

                    const bool surplus_eligible = (mode_id_ == botmode::MODE_GRND)
                        ? (cap_rank_eff >= 2 || tr.is_momentum || tr.is_breacher ||
                           detail::attack_of(b.prof.archetype).kind == botroute::Kind::kFlanker)
                        : (cap_rank_eff >= 1);
                    const float ob_r_eff = (ob.radius >= 8.0f) ? ob.radius : 64.0f;
                    const float dist2_ob = detail::dist2d_sq(in.origin, ob.pos);
                    const bool near_or_on_point =
                        in.corridor_arrived || (dist2_ob <= (ob_r_eff + 64.0f) * (ob_r_eff + 64.0f));

                    if (b.obj_peeling && b.obj_peel_slot == static_cast<int16_t>(j)) {
                        const bool keep_peel =
                            (in.now_ms < b.obj_peel_until_ms) && can_peel_guard && obj_imminent_danger &&
                            (dist2_ob <= 550.0f * 550.0f);
                        if (!keep_peel) {
                            b.obj_peeling = false;
                            b.obj_peel_slot = -1;
                            b.obj_peel_until_ms = 0;
                        }
                    } else if (!b.obj_peeling && can_peel_guard && obj_imminent_danger &&
                               surplus_eligible && near_or_on_point) {
                        b.obj_peeling = true;
                        b.obj_peel_slot = static_cast<int16_t>(j);
                        b.obj_peel_until_ms = in.now_ms + 4500 +
                            static_cast<int32_t>((static_cast<uint32_t>(bot_ent) * 313u + j * 197u) % 1500u);
                    }

                    if (b.obj_peeling && b.obj_peel_slot == static_cast<int16_t>(j)) {
                        c.score *= 0.55f;
                        c.hold_on_arrival = false;
                        obj_peel_bypass = true;
                        active_neutral_obj_duty = false;
                        if (danger_adj_z < Z) obj_peel_intercept_z = danger_adj_z;
                    }
                }
                push_obj_cand(c);
            } else {
                // Defend owned zone: favored by TeamConfidence calm + holdout archetypes (+ Dom Nearest-2-Cap Lock!)
                float base = 52.0f * (0.6f + 0.4f * tr.camp_bias) * dist_fac;
                base *= detail::clampf(1.0f - 0.45f * tm.hunger + 0.20f * (1.0f - h_norm), 0.40f, 1.55f);
                if (team_on >= static_cast<int>(ob.min_def) + 1) base *= 0.50f;
                if (bf_obj_on && mode_id_ == botmode::MODE_DOM && bf_dom_owned_count >= 2) {
                    // Proposal D+ WS2.1: 0 flagpole campers when holding >= 2 flags (hold Green->Red perches & cutoffs!)
                    base *= 0.35f;
                } else if (mode_strategy_ && mode_id_ == botmode::MODE_DOM && dom_out.action == botmode::DOM_DEFEND_OWNED_TWO) {
                    int fi = -1;
                    for (int k = 0; k < dom_flag_count; ++k) {
                        if (dom_flag_slots[static_cast<std::size_t>(k)] == static_cast<int32_t>(j)) fi = k;
                    }
                    if (fi == dom_out.target_flag_idx) {
                        base += dom_out.human_streak_lock ? 34.0f : 22.0f;
                    }
                }
                c.score = base;
                c.stance = 1;
                c.pace = 0;
                c.is_active = false;
                c.has_guard = true;
                c.guard_pt = ob.pos;
                push_obj_cand(c);
            }
        } else if (ob.kind == OBJ_INTERACT_POINT) {
            const bool is_defuse = (ob.obj_flags & kObjFlagIsDefuse) != 0u;
            const bool is_def_post = (ob.obj_flags & kObjFlagDefensePost) != 0u;
            const bool need_car = (ob.obj_flags & kObjFlagRequiresCarrier) != 0u;
            const bool team_ok = (ob.owner_team == kTeamNone || ob.owner_team == in.team);
            // Keep tight c.radius (e.g. 20 u) for CorridorStepper walk-in, but offer
            // ACT_INTERACT_USE within interact_r = max(c.radius, 64 u) because solid S&D bomb crates stop
            // a grounded 15 u player capsule at ~30-40 u from curorigin (GSC istouching(trig) gates latch!).
            const float interact_r = (c.radius > 64.0f) ? c.radius : 64.0f;
            const bool in_interact_reach =
                (detail::dist2d_sq(in.origin, ob.pos) <= interact_r * interact_r) &&
                (std::fabs(in.origin.z - ob.pos.z) <= 56.0f);
            // Never lock weapons with +activate while actively fighting a visible enemy!
#ifdef BRAIN_MUTANT_INTERACT_UNDER_FIRE
            const bool safe_to_interact = in_interact_reach;
#else
            const bool safe_to_interact = in_interact_reach && !in.has_target;
#endif

            if (is_defuse) {
                if (team_ok) {
#ifdef BRAIN_MUTANT_DEFUSE_ALL_BEELINE
                    // Negative mutant: every defender blindly sprints straight onto ob.pos regardless of timer/enemies!
                    c.score = (98.0f + 20.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                    c.hard_floor = true;
                    c.urgent_interrupt = true;
                    c.is_active = true;
                    c.pace = 1;
                    if (safe_to_interact) {
                        c.act_kind = ACT_INTERACT_USE;
                        c.act_pt = ob.pos;
                        c.act_param = 5200;
                    }
                    push_cand(c);
#else
                    // Tactical Multi-Angle Post-Plant Bomb Retake & Outward Cover (.1):
                    // Zero fight_heat! Uses live countdown + expected_enemies(oz) + unclipped top_watcher_zone(oz).
                    const int32_t bomb_left_ms = (ob.expire_ms > 0) ? ob.expire_ms : match_.bomb_left_ms;
                    const int32_t opp_alive = (in.team == kTeamAxis) ? match_.alive_allies
                                            : ((in.team == kTeamAllies) ? match_.alive_axis : 1);
                    const int32_t opp_total = (in.team == kTeamAxis) ? match_.total_allies
                                            : ((in.team == kTeamAllies) ? match_.total_axis : 1);
                    const bool no_enemies_alive = (opp_total > 0 && opp_alive == 0);
                    const bool must_stick_now = (bomb_left_ms <= 14000) || no_enemies_alive;
                    const bool site_empty = no_enemies_alive ||
                        (ctx >= 0 &&
                         belief_->expected_enemies(ctx, oz) < 0.25f &&
                         !in.has_target);
                    const auto wq = (ctx >= 0 && !no_enemies_alive)
                        ? belief_->top_watcher_zone(ctx, oz)
                        : botnav::belief::WatcherQuery{};
                    const bool angle_warm = !no_enemies_alive && wq.ok && (wq.watch_danger >= kWatchDangerWarm);
                    const int my_alive = team_alive_count(bot_ent, in.team, in.alive);
                    const bool have_cover_mates = (my_alive >= 2);
                    const bool is_sniper = (b.prof.archetype == ARCH_SNIPER);
                    const bool is_overwatch = is_overwatch_archetype(b.prof.archetype);
                    const bool designated_defuser = is_designated_defuser(
                        bot_ent, in.team, mz, oz, in.now_ms, in.in_hands_busy);
                    const bool friendly_overwatch = has_friendly_overwatch_covering(in.team, oz, bot_ent);

                    // (.3): Rare (~30%), personality-gated, once-per-round 1v1 fake-defuse
                    // tap bait. Only Sweat / Rifleman / Lurker at Normal+ skill (skill_band >= 3), strict 1v1,
                    // >= 18 s bomb time, empty site, warm watcher, and NO close-range belief or recent footsteps.
                    const bool is_1v1 = (my_alive == 1) && !no_enemies_alive && (opp_total > 0 && opp_alive == 1);
                    const bool timer_ok_fake =
#ifdef BRAIN_MUTANT_FAKE_DEFUSE_IGNORES_TIMER
                        true;
#else
                        (bomb_left_ms >= kFakeDefuseMinBombMs);
#endif
                    const bool fake_eligible =
                        is_1v1 &&
                        is_fake_defuse_personality(b) &&
                        ((b.prof.equip_mask & kEquipSmoke) == 0u) &&
                        timer_ok_fake &&
                        site_empty && !in.has_target && (in.visible_enemies == 0) &&
                        ((in.now_ms - b.last_contact_ms) >= 2500) &&
                        angle_warm && wq.watcher_zone < Z && wq.watcher_zone != oz &&
                        !has_close_enemy_near_bomb(ctx, oz, ob.pos, wq) &&
                        rolls_fake_defuse(bot_ent);

                    bool handled_fake_defuse = false;
                    if (b.fake_defuse_stage == 2u) {
                        // Active tap / weapon-raise cover & pre-aim hold: ends on kill, <=12 s emergency, or 3.5 s hold expiry.
                        const bool hold_done =
                            no_enemies_alive ||
                            (bomb_left_ms <= kFakeDefuseAbortBombMs) ||
                            (in.now_ms >= b.fake_defuse_hold_until_ms);
                        if (hold_done) {
#ifdef BRAIN_MUTANT_FAKE_DEFUSE_LOOPS_TAPS
                            b.fake_defuse_stage = 0u;  // Negative mutant: loops fake taps instead of capping at 1/round!
#else
                            b.fake_defuse_stage = 3u;  // Hard once-per-round cap: commit to real defuse now!
#endif
                        } else {
                            handled_fake_defuse = true;
                            const bool still_tapping = (in.now_ms < b.fake_defuse_tap_ms + kFakeDefuseTapHoldMs);
                            c.zone_id = oz;
                            c.pos = still_tapping ? ob.pos : b.fake_defuse_cover_pt;
                            c.radius = still_tapping ? 24.0f : 28.0f;
                            c.score = (104.0f + 16.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                            c.hard_floor = true;
                            c.urgent_interrupt = true;
                            c.is_active = false;
                            c.stance = 1;  // crouch behind bomb crate / tight cover through weapon-raise!
                            c.pace = 2;    // careful, gun UP!
#ifndef BRAIN_MUTANT_FAKE_DEFUSE_NO_WATCHER_PREAIM
                            c.has_look = true;
                            c.look_pt = b.fake_defuse_watch_pt;
                            if (!still_tapping) {
                                c.has_guard = true;
                                c.guard_pt = Vec3f{b.fake_defuse_watch_pt.x, b.fake_defuse_watch_pt.y,
                                                   b.fake_defuse_watch_pt.z - 50.0f};
                            }
#endif
                            push_cand(c);
                        }
                    }
                    if (!handled_fake_defuse && (b.fake_defuse_stage == 0u || b.fake_defuse_stage == 1u)) {
                        if (fake_eligible) {
                            handled_fake_defuse = true;
                            c.zone_id = oz;
                            c.pos = ob.pos;
                            c.radius = 24.0f;
                            c.score = (102.0f + 20.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                            c.hard_floor = true;
                            c.urgent_interrupt = true;
                            c.is_active = true;
                            c.pace = 2;
                            c.stance = in_interact_reach ? 1 : 0;
                            c.has_look = true;
                            c.look_pt = wq.look_pt;
                            if (in_interact_reach && safe_to_interact && !in.in_hands_busy) {
                                c.act_kind = ACT_INTERACT_USE;
                                c.act_pt = ob.pos;
                                c.act_param = kFakeDefuseTapHoldMs;  // brief ~650 ms briefcase tap!
                                c.is_fake_defuse_tap = true;
                                c.fake_watch_zone = wq.watcher_zone;
                                c.fake_cover_pt = pick_fake_defuse_cover_pt(oz, ob.pos, wq.look_pt);
                            } else {
                                b.fake_defuse_stage = 1u;  // walking carefully onto bomb to tap
                            }
                            push_cand(c);
                        } else if (b.fake_defuse_stage == 1u) {
                            b.fake_defuse_stage = 0u;  // conditions changed (timer/footstep/enemy) -> cancel tap
                        }
                    }

                    if (handled_fake_defuse) {
                        // Fake-defuse tap/hold candidate already pushed above!
                    } else if (in_interact_reach && safe_to_interact && (!is_sniper || designated_defuser)) {
                        // Already right on an empty/safe bomb: grab defuse immediately!
                        c.score = (98.0f + 20.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                        c.hard_floor = true;
                        c.urgent_interrupt = true;
                        c.is_active = true;
                        c.pace = must_stick_now ? 1 : 2;
                        c.act_kind = ACT_INTERACT_USE;
                        c.act_pt = ob.pos;
                        c.act_param = 5200;
                        push_cand(c);
                    } else if (!must_stick_now && !site_empty) {
                        // Case A — Plenty of time (>14 s) & enemy ON site: collapse from DISTINCT doorways/overlooks gun-UP!
                        uint8_t az = oz;
                        Vec3f apt = ob.pos;
                        const bool got_angle = pick_spread_perimeter_zone(
                            oz, in.team, bot_ent, mz, bot_ent, is_overwatch, az, apt,
                            is_overwatch, ob.pos.z, false, in.now_ms,
                            nullptr, nullptr, nullptr, nullptr,
                            in.gun_window_range, in.tact_offangle_0_100, in.health, false, !have_cover_mates);
                        c.zone_id = az;
                        c.pos = apt;
                        c.radius = got_angle ? (is_overwatch ? 40.0f : 56.0f) : c.radius;
                        c.score = (92.0f + 12.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                        c.hard_floor = true;
                        c.urgent_interrupt = true;
                        c.is_active = true;
                        c.pace = 2;  // careful walk, gun UP!
                        c.stance = is_overwatch ? 1 : 0;
                        c.has_look = true;
                        c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                        c.guarded_obj_zone = oz;
                        if (wd <= 35u) {
                            if ((b.prof.equip_mask & kEquipFlashStun) != 0u) {
                                c.act_kind = ACT_THROW_TACTICAL;
                                c.act_pt = ob.pos;
                                c.act_param = 0;
                            } else if ((b.prof.equip_mask & kEquipSmoke) != 0u && !friendly_overwatch) {
                                c.act_kind = ACT_THROW_TACTICAL;
                                c.act_pt = ob.pos;
                                c.act_param = 1;
                            } else if ((b.prof.equip_mask & kEquipFrag) != 0u && !is_sniper) {
                                c.act_kind = ACT_THROW_FRAG;
                                c.act_pt = ob.pos;
                            }
                        }
                        push_cand(c);
                    } else if (!must_stick_now && site_empty && !have_cover_mates && angle_warm &&
#ifndef BRAIN_MUTANT_FAKE_DEFUSE_NO_REAL_COMMIT
                               (b.fake_defuse_stage != 3u) &&
#endif
                               !((b.prof.equip_mask & kEquipSmoke) != 0u && !is_sniper) &&
                               wq.watcher_zone < Z &&
                               graph_->walk_time_ds(mz, wq.watcher_zone) != kWalkUnreachable &&
#ifdef BRAIN_MUTANT_VANTAGE_NO_1V1_WALK_CAP
                               true
#else
                               (!vantages_on || graph_->walk_time_ds(mz, wq.watcher_zone) <= kSd1v1VantageMaxWalkDs)
#endif
#ifdef BRAIN_MUTANT_SD_1V1_IGNORES_WATCHER
                               && false
#endif
                    ) {
                        // Case A2 (.1 1v1 Clutch): site empty, >14 s left, no smoke, and an uncleared angle
                        // watches the bomb -> clear top_watcher_zone first, then stick once clear or <=14 s!
                        const auto* wzd = graph_->zone(wq.watcher_zone);
                        c.zone_id = wq.watcher_zone;
                        c.pos = Vec3f{wzd->center[0], wzd->center[1], wzd->center[2]};
                        c.radius = 56.0f;
                        c.score = (94.0f + 12.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                        c.hard_floor = true;
                        c.urgent_interrupt = true;
                        c.is_active = true;
                        c.pace = 2;  // careful walk, gun UP!
                        c.stance = 0;
                        c.has_look = true;
                        c.look_pt = wq.look_pt;
                        if (graph_->walk_time_ds(mz, wq.watcher_zone) <= 35u) {
                            if ((b.prof.equip_mask & kEquipFlashStun) != 0u) {
                                c.act_kind = ACT_THROW_TACTICAL;
                                c.act_pt = c.pos;
                                c.act_param = 0;
                            } else if ((b.prof.equip_mask & kEquipFrag) != 0u && !is_sniper) {
                                c.act_kind = ACT_THROW_FRAG;
                                c.act_pt = c.pos;
                            }
                        }
                        push_cand(c);
                    } else if (designated_defuser) {
                        // Component 4: S&D 2v1 open-bomb defuse cover wait (up to 3 s when >22 s left,
                        // angle_warm, no smoke/overwatch, and no covering teammate within <= 35 ds of site yet!).
                        bool wait_for_defuse_cover = false;
                        if (have_cover_mates && !must_stick_now && bomb_left_ms > 22000 && angle_warm &&
                            !friendly_overwatch && !safe_to_interact &&
                            !((b.prof.equip_mask & kEquipSmoke) != 0u && !is_sniper)) {
                            bool mate_near_site = false;
                            for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                                if (ai == bot_ent) continue;
                                const auto& ao = bots_[static_cast<std::size_t>(ai)];
                                if (!ao.active || !ao.alive || ao.team != in.team || ao.my_zone >= Z) continue;
                                const uint16_t awd = (ao.my_zone == oz) ? 0u : graph_->walk_time_ds(ao.my_zone, oz);
                                if (awd != kWalkUnreachable && awd <= 35u) {
                                    mate_near_site = true;
                                    break;
                                }
                            }
                            if (!mate_near_site) {
                                if (b.defuse_cover_wait_until_ms == 0) {
                                    b.defuse_cover_wait_until_ms = in.now_ms + 3000;
                                }
                                if (in.now_ms < b.defuse_cover_wait_until_ms) {
                                    wait_for_defuse_cover = true;
                                }
                            }
                        }
                        if (wait_for_defuse_cover) {
                            uint8_t az = oz;
                            Vec3f apt = ob.pos;
                            if (pick_spread_perimeter_zone(
                                    oz, in.team, bot_ent, mz, bot_ent, true, az, apt,
                                    false, ob.pos.z, false, in.now_ms)) {
                                c.zone_id = az;
                                c.pos = apt;
                                c.radius = 48.0f;
                            }
                            c.score = (96.0f + 16.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                            c.hard_floor = true;
                            c.urgent_interrupt = true;
                            c.is_active = false;
                            c.pace = 2;
                            c.stance = 1;
                            if (wq.ok) {
                                c.has_look = true;
                                c.look_pt = wq.look_pt;
                            }
                            push_cand(c);
                        } else {
                            // Case B (Designated Defuser) — 0 enemies, site empty & clear, 2+ alive with cover, smoke-defuse, or <=14 s: stick direct defuse!
                            const float dd_timer_boost = (is_dd_mode && bomb_left_ms > 0)
                                ? detail::clampf(22.0f * (1.0f - static_cast<float>(bomb_left_ms) / 45000.0f), 0.0f, 22.0f)
                                : 0.0f;
                            c.score = (98.0f + 20.0f * ob.urgency + dd_timer_boost) * (0.75f + 0.25f * dist_fac);
                            c.hard_floor = true;
                            c.urgent_interrupt = true;
                            c.is_active = true;
                            c.pace = must_stick_now ? 1 : 2;
                            if (vantages_on && angle_warm && wq.ok && !safe_to_interact) {
                                c.has_look = true;
                                c.look_pt = wq.look_pt;
                            }
                            if (safe_to_interact) {
                                c.act_kind = ACT_INTERACT_USE;
                                c.act_pt = ob.pos;
                                c.act_param = 5200;
                            } else if (angle_warm && !no_enemies_alive &&
                                       (b.prof.equip_mask & kEquipSmoke) != 0u && !is_sniper &&
                                       wd <= 35u &&
#ifdef BRAIN_MUTANT_SNIPER_OVERWATCH_GETS_SMOKED
                                       true
#else
                                       !friendly_overwatch
#endif
                            ) {
                                c.act_kind = ACT_THROW_TACTICAL;
                                c.act_pt = ob.pos;
                                c.act_param = 1;
                            }
                            push_cand(c);
                        }
                    } else {
                        // Case B (Covering Teammates / Snipers) — Guard perimeter around defuser & aim OUTWARD at
                        // top_watcher_zone (.1: NEVER stare inward at the back of the defuser's head!).
                        uint8_t az = oz;
                        Vec3f apt = ob.pos;
                        const bool want_hg = is_overwatch || !tr.is_cqc_ambush;
                        bool v_ok = false, v_crouch = false;
                        uint32_t v_idx = 0u;
                        int32_t v_cap = 0;
                        const bool got_guard = pick_spread_perimeter_zone(
                            oz, in.team, bot_ent, mz, bot_ent, true, az, apt,
                            want_hg, ob.pos.z, true, in.now_ms,
                            &v_ok, &v_idx, &v_cap, &v_crouch,
                            in.gun_window_range, in.tact_offangle_0_100, in.health, true);
                        c.zone_id = az;
                        c.pos = apt;
                        c.radius = v_ok ? kVantageGoalRadiusU : (got_guard ? 48.0f : 96.0f);
                        c.score = (90.0f + 12.0f * ob.urgency) * (0.75f + 0.25f * dist_fac);
                        c.hard_floor = true;
                        c.urgent_interrupt = true;
                        c.is_active = true;
                        c.pace = 2;
                        c.stance = v_ok ? (v_crouch ? 1 : 0) : 1;
                        if (v_ok) {
                            c.vantage_assigned = true;
                            c.vantage_post_idx = v_idx;
                            c.vantage_hold_cap_ms = v_cap;
                        }
                        c.has_look = true;
                        c.has_guard = true;
#ifndef BRAIN_MUTANT_SD_COVER_STARES_AT_BOMB
                        if (wq.ok && wq.watch_danger >= 1e-4f) {
                            c.look_pt = wq.look_pt;
                            c.guard_pt = Vec3f{wq.look_pt.x, wq.look_pt.y, wq.look_pt.z - 50.0f};
                        } else
#endif
                        {
                            c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                            c.guard_pt = ob.pos;
                        }
                        c.guarded_obj_zone = oz;
                        push_cand(c);
                    }
#endif
                } else {
                    // Planting team guards their planted bomb from spread adjacent cover/vantage zones
                    // (never +activate / never defuse own bomb!)
                    uint8_t gz = oz;
                    Vec3f gpt = ob.pos;
                    const bool is_overwatch = is_overwatch_archetype(b.prof.archetype);
                    const int my_alive = team_alive_count(bot_ent, in.team, in.alive);
                    bool v_ok = false, v_crouch = false;
                    uint32_t v_idx = 0u;
                    int32_t v_cap = 0;
                    const bool got_post = pick_spread_perimeter_zone(
                        oz, in.team, bot_ent, mz, bot_ent, true, gz, gpt,
                        is_overwatch, ob.pos.z, true, in.now_ms,
                        &v_ok, &v_idx, &v_cap, &v_crouch,
                        in.gun_window_range, in.tact_offangle_0_100, in.health, true,
                        my_alive <= 1);
                    c.zone_id = gz;
                    c.pos = gpt;
                    c.radius = v_ok ? kVantageGoalRadiusU : (got_post ? 48.0f : 96.0f);
                    c.score = (78.0f + 12.0f * ob.urgency) * (0.70f + 0.30f * dist_fac);
                    bool commit_guard = false;
#ifndef BRAIN_MUTANT_SD_PLANT_GUARD_ABANDONS_BOMB
#ifdef BRAIN_MUTANT_SD_PLANT_GUARD_WAITS_22S
                    const int32_t bomb_left_ms = (ob.expire_ms > 0) ? ob.expire_ms : match_.bomb_left_ms;
                    commit_guard = (my_alive <= 1) || (bomb_left_ms > 0 && bomb_left_ms <= 22000);
#else
                    // Live playtest fix: once our bomb IS planted, immediately commit
                    // holdout/sniper teammates to overwatch the site instead of waiting 23 s in spawn.
                    // Bug #5 (ALWAYS-ON): Demolition (dd) decouples from S&D hard_floor paralysis!
                    commit_guard = !is_dd_mode;
#endif
#endif
                    c.guarded_obj_zone = oz;
                    c.is_planted_bomb_guard = true;
                    // S&D survival fix: allow < 45 HP cover retreat & active heli shelter under S&D hard_floor!
                    const bool sd_surv_override =
#ifdef BRAIN_MUTANT_SD_HARD_FLOOR_BLOCKS_SURVIVAL
                        false;
#else
                        (in.health < 45) || sd_shelter_pushed;
#endif
                    c.hard_floor = commit_guard && !sd_surv_override;
                    c.is_site_lock = commit_guard;
                    c.stance = v_ok ? (v_crouch ? 1 : 0) : 1;
                    c.pace = 2;
                    c.is_active = false;
                    c.has_look = true;
                    c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                    c.has_guard = true;
                    c.guard_pt = ob.pos;
                    if (v_ok) {
                        c.vantage_assigned = true;
                        c.vantage_post_idx = v_idx;
                        c.vantage_hold_cap_ms = v_cap;
                    }
                    push_cand(c);
                }
            } else if (is_def_post) {
                if (!team_ok) continue;  // Attackers skip defenders' S&D post
                // Site defender post: respects post-anchor & site-lock hysteresis (and CTF defender saturation).
                int ctf_def_on = 0;
                const int ctf_def_cap = (ob.min_def > 0u) ? static_cast<int>(ob.min_def) : 2;
                if (is_ctf_mode && in.team != kTeamNone) {
                    for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                        if (ai == bot_ent) continue;
                        const auto& ao = bots_[static_cast<std::size_t>(ai)];
                        if (ao.active && ao.alive && ao.team == in.team &&
                            ao.last_decision.valid && ao.last_decision.intent == INTENT_OBJECTIVE &&
                            !ao.last_decision.is_active_play &&
                            (ao.last_decision.target_zone == oz || ao.guarded_obj_zone == oz)) {
                            ++ctf_def_on;
                        }
                    }
                }
                const bool ctf_natural_def = is_ctf_mode && (b.prof.role_override == 1u || tr.camp_bias >= 0.55f);
                const float stay_bonus =
                    (b.prof.role_override == 1u || (match_.mode_flags & kModeFlagFiniteLives) != 0u || ctf_natural_def)
                        ? 74.0f
                        : 56.0f;
                float def_sc = stay_bonus * (0.7f + 0.3f * dist_fac);
                if (is_ctf_mode) {
                    if (ctf_def_on >= ctf_def_cap) {
                        // Saturate CTF home flag once min_def defenders already hold home so teammates attack!
                        def_sc *= 0.45f;
                    } else if (ctf_def_on == 0 && def_sc < 71.0f) {
                        // Guarantee at least 1 home flag defender even on an all-attacker roster.
                        def_sc = 71.0f;
                    }
                }
                // Mode Strategies Waves 1-3: S&D/DD defender honest Belief flex rotation & site split!
                if (mode_strategy_ && (mode_id_ == botmode::MODE_SD || mode_id_ == botmode::MODE_DD) &&
                    ms_out.assigned_lane != botmode::LANE_NONE) {
                    const bool is_site_a = (site_obj_slots[0] == static_cast<int32_t>(j));
                    const bool is_site_b = (site_obj_slots[1] == static_cast<int32_t>(j));
                    const bool matches = (is_site_a && ms_out.assigned_lane == botmode::LANE_SITE_A) ||
                                         (is_site_b && ms_out.assigned_lane == botmode::LANE_SITE_B);
                    if (matches) def_sc += ms_out.defender_flex_rotate ? 24.0f : 14.0f;
                    else if (is_site_a || is_site_b) def_sc -= 10.0f;
                }
                c.score = def_sc;
                // S&D survival fix: allow < 45 HP cover retreat & active heli shelter under S&D hard_floor!
                const bool sd_def_surv_override =
#ifdef BRAIN_MUTANT_SD_HARD_FLOOR_BLOCKS_SURVIVAL
                    false;
#else
                    (in.health < 45) || sd_shelter_pushed;
#endif
                c.hard_floor = ((match_.mode_flags & kModeFlagFiniteLives) != 0u &&
                                !((match_.mode_flags & kModeFlagBombPlanted) != 0u)) &&
                               !sd_def_surv_override;
                c.is_site_lock = is_ctf_mode ? (ctf_def_on < ctf_def_cap) : true;
                c.urgent_interrupt = mode_wakeup_urgent;
                {
                    const bool is_overwatch = is_overwatch_archetype(b.prof.archetype);
                    const bool already_on_oz =
                        b.committed_site_lock && b.last_decision.valid && b.last_decision.target_zone == oz;
                    bool ally_targeting_oz = false;
                    if (!is_overwatch && !already_on_oz && in.team != kTeamNone) {
                        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                            if (ai == bot_ent) continue;
                            const auto& ao = bots_[static_cast<std::size_t>(ai)];
                            if (ao.active && ao.alive && ao.team == in.team &&
                                ao.last_decision.valid && ao.last_decision.target_zone == oz) {
                                ally_targeting_oz = true;
                                break;
                            }
                        }
                    }
                    if (is_overwatch || ally_targeting_oz) {
                        uint8_t gz = oz;
                        Vec3f gpt = ob.pos;
                        bool v_ok = false, v_crouch = false;
                        uint32_t v_idx = 0u;
                        int32_t v_cap = 0;
                        const bool def_last_alive = (team_alive_count(bot_ent, in.team, in.alive) <= 1);
                        if (pick_spread_perimeter_zone(
                                oz, in.team, bot_ent, mz, bot_ent, true, gz, gpt,
                                is_overwatch, ob.pos.z, true, in.now_ms,
                                &v_ok, &v_idx, &v_cap, &v_crouch,
                                in.gun_window_range, in.tact_offangle_0_100, in.health, true,
                                def_last_alive)) {
                            c.zone_id = gz;
                            c.pos = gpt;
                            c.radius = v_ok ? kVantageGoalRadiusU : 48.0f;
                            c.has_look = true;
                            c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                            if (v_ok) {
                                c.vantage_assigned = true;
                                c.vantage_post_idx = v_idx;
                                c.vantage_hold_cap_ms = v_cap;
                                c.stance = v_crouch ? 1 : 0;
                            }
                        }
                    }
                    c.guarded_obj_zone = oz;
                }
                bool def_far = false;
#ifndef BRAIN_MUTANT_SD_DEF_SNEAKS_FROM_SPAWN
                def_far = (detail::dist2d_sq(in.origin, c.pos) > 380.0f * 380.0f);
#endif
                // S&D window posture fix: preserve standing.btc1 window stance instead of forcing crouch!
#ifdef BRAIN_MUTANT_SD_WINDOW_FORCES_CROUCH
                c.stance = def_far ? 0 : 1;
#else
                if (!c.vantage_assigned) {
                    c.stance = def_far ? 0 : 1;
                } else if (def_far) {
                    c.stance = 0;
                }
#endif
                c.pace = def_far ? 1 : 2;
                c.is_active = false;
                c.has_guard = true;
                c.guard_pt = ob.pos;
                push_obj_cand(c);
            } else {
                if (!team_ok) continue;  // Defenders skip attacker plant points
                if (need_car) has_team_attack_plant_obj = true;
                if (need_car && !in.is_bomb_carrier && !b.prof.is_bomb_carrier) {
                    // Escort carrier or cover site rather than trying to plant without bomb.
                    // Stand off at r=128 u so non-carriers don't body-block/bad_path on solid bomb crate!
#ifndef BRAIN_MUTANT_SD_ESCORT_CRATE_COLLIDE
                    c.radius = 128.0f;
#endif
#ifdef BRAIN_MUTANT_SPAWN_HIGHGROUND_CROWD_PILEUP
                    // Negative mutant: weak cross-map escort score (~34) loses to spawn crouch!
                    c.score = 62.0f * dist_fac;
#else
                    // Playtest feel fix: non-carrier S&D attackers advance out of spawn!
                    c.score = 74.0f * (0.72f + 0.28f * dist_fac);
#endif
                    c.is_active = true;
                    push_obj_cand(c);
                } else {
                    // Plant bomb / capture care package (site-locked for bomb carrier so A/B never flip-flops!)
                    const bool is_carrier = in.is_bomb_carrier || b.prof.is_bomb_carrier;
                    // Evaluate Demolition reserved planter status & keep_committed_capper hysteresis BEFORE base_sc!
                    bool dd_is_reserved_planter = true;
                    if (is_dd_mode) {
                        if (bf_obj_on) {
                            const int dd_cap = mode_eff_cap_limit(ob, static_cast<int>(team_size), false, 0, false, false);
                            bool hl = false, hs1 = false, htr = false, rnear = false;
                            int p_on = 0;
                            const int dd_rank = compute_bot_cap_rank(bot_ent, in, j, ob, oz, wd, dd_cap,
                                                                     hl, hs1, htr, p_on, rnear);
                            const int dd_lim = (bf_bot_iq < 0.25f) ? (dd_cap + 1) : dd_cap;
                            const bool dd_already_committed =
                                b.last_decision.valid &&
                                b.last_decision.intent == INTENT_OBJECTIVE &&
                                b.committed_obj_slot == static_cast<int16_t>(j) &&
                                in.now_ms < b.commit_until_ms &&
                                !in.corridor_bad_path;
                            const int dd_team_on_slot =
                                (tctx >= 0 && j < kMaxObjectives)
                                    ? static_cast<int>(committed_cappers_[static_cast<std::size_t>(tctx)][j])
                                    : 0;
                            const bool dd_keep_committed =
                                dd_already_committed && (dd_cap > 0) && (dd_team_on_slot <= dd_cap + 1);
                            dd_is_reserved_planter = (dd_cap > 0) &&
                                (dd_rank < dd_lim || bf_rookie_slip || dd_keep_committed);
                            if (dd_is_reserved_planter) bf_reserved_any_cap = true;
                        }
                        if (dd_is_reserved_planter) dd_reserved_planter_any = true;
                    }
                    const float plant_dist = (is_dd_mode && dd_is_reserved_planter)
                        ? (0.70f + 0.30f * dist_fac) : dist_fac;
                    float base_sc = (82.0f + 12.0f * ob.urgency) * plant_dist *
                                    detail::clampf(1.0f + 0.30f * d_plan, 0.7f, 1.5f);
                    int carrier_pace = 1;
                    if (is_carrier) {
                        // Live playtest fix: bomb carrier jogs with escort (pace=0, gun ready)
                        // when 2+ alive with >35 s left and no ally is already on/near the site (<=35 ds),
                        // and mildly prefers the site living teammates are already pushing (+10%/ally, cap +30%).
                        const int my_alive = team_alive_count(bot_ent, in.team, in.alive);
                        bool ally_near_site = false;
                        int allies_pushing_oz = 0;
                        if (in.team != kTeamNone) {
                            for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                                if (ai == bot_ent) continue;
                                const auto& ao = bots_[static_cast<std::size_t>(ai)];
                                if (!ao.active || !ao.alive || ao.team != in.team) continue;
                                const bool near_oz = (ao.my_zone < Z) &&
                                    (graph_->walk_time_ds(ao.my_zone, oz) <= 35u);
                                if (near_oz) ally_near_site = true;
                                const bool targeting_oz = ao.last_decision.valid &&
                                    (ao.last_decision.target_zone == oz ||
                                     (ao.last_decision.target_zone < Z &&
                                      graph_->walk_time_ds(ao.last_decision.target_zone, oz) <= 25u));
                                if (near_oz || targeting_oz) ++allies_pushing_oz;
                            }
                        }
#ifndef BRAIN_MUTANT_SD_CARRIER_IGNORES_TEAM_SITE
                        if (allies_pushing_oz > 0) {
                            const int capped = (allies_pushing_oz > 3) ? 3 : allies_pushing_oz;
                            base_sc *= (1.0f + 0.10f * static_cast<float>(capped));
                        }
#else
                        (void)allies_pushing_oz;
#endif
#ifndef BRAIN_MUTANT_SD_CARRIER_SOLO_SPRINTS
                        // Bug #2 (ALWAYS-ON): Sabotage & Demolition carriers sprint (pace=1); S&D carrier jogs with escort!
                        const bool plenty_clock = (match_.time_left_ms == 0 || match_.time_left_ms > 35000);
                        if (!is_sab_mode && !is_dd_mode && my_alive >= 2 && plenty_clock && !ally_near_site) {
                            carrier_pace = 0;
                        }
#else
                        (void)my_alive;
                        (void)ally_near_site;
#endif
                    }
                    // Mode Strategies Waves 1-3: S&D/DD attacker split-lane playbook bias
                    if (mode_strategy_ && (mode_id_ == botmode::MODE_SD || mode_id_ == botmode::MODE_DD) &&
                        ms_out.assigned_lane != botmode::LANE_NONE) {
                        const bool is_site_a = (site_obj_slots[0] == static_cast<int32_t>(j));
                        const bool is_site_b = (site_obj_slots[1] == static_cast<int32_t>(j));
                        if ((is_site_a && ms_out.assigned_lane == botmode::LANE_SITE_A) ||
                            (is_site_b && ms_out.assigned_lane == botmode::LANE_SITE_B)) {
                            base_sc += 16.0f;
                        } else if (ms_out.assigned_lane == botmode::LANE_MID_FLANK) {
                            base_sc -= 8.0f;
                        }
                    }
                    if (is_dd_mode) {
                        const bool dd_critical_retreat = (in.health <= 40 && b.pressure >= 65.0f);
                        const bool dd_heavy_air_outdoors =
                            sd_shelter_pushed &&
                            (graph_->zone(mz)->sky_exposure > kSkyCoverMaxExposure ||
                             graph_->zone(oz)->sky_exposure > kSkyCoverMaxExposure);
                        if (bf_obj_on && !dd_is_reserved_planter) {
                            base_sc *= 0.45f;
                        } else if (ob.owner_team == kTeamNone && dd_is_reserved_planter) {
                            // Neutral Demolition Overtime bomb site: bounded floor [88..92] + active_neutral_obj_duty
                            // when safe; clamped <= 85 under critical retreat or outdoor heavy air!
                            if (!dd_critical_retreat && !dd_heavy_air_outdoors) {
                                base_sc = std::max(base_sc, 88.0f);
                                if (base_sc > 92.0f) base_sc = 92.0f;
                                active_neutral_obj_duty = true;
                            } else {
                                base_sc = std::min(base_sc, dd_heavy_air_outdoors ? 70.0f : 85.0f);
                            }
                        }
                    }
                    c.score = base_sc;
                    // Bug #5 (ALWAYS-ON): strip Demolition (dd) hard_floor / is_site_lock paralysis off general attackers!
#ifdef BRAIN_MUTANT_WAVE0_DEMO_SITE_LOCK
                    c.hard_floor = is_carrier;
                    c.is_site_lock = c.hard_floor;
#else
                    c.hard_floor = is_carrier && !is_dd_mode;
                    c.is_site_lock = c.hard_floor;
#endif
                    c.urgent_interrupt = mode_wakeup_urgent;
                    c.is_active = true;
                    c.pace = carrier_pace;
                    if (safe_to_interact) {
                        c.act_kind = ACT_INTERACT_USE;
                        c.act_pt = ob.pos;
                        c.act_param = 5200;
                    }
                    push_obj_cand(c, is_carrier);
                }
            }
        } else if (ob.kind == OBJ_COLLECT_ITEM) {
            // Dog tags physically drop where players died; cap meatgrinder caution to <= 14
            // so a nearby dog tag NEVER flips negative when !in.has_target (and never inflates boyc > decs!).
            const bool deny = (ob.owner_team == in.team && in.team != kTeamNone);
            // Wave 5b: home CTF flag emits kObjFlagEnemyOnly so defenders don't stand on own flagpole!
            if (deny && ((ob.obj_flags & kObjFlagEnemyOnly) != 0u)) continue;
#ifndef BRAIN_MUTANT_SD_DROPPED_BOMB_IGNORED
            if ((ob.obj_flags & kObjFlagDroppedBomb) != 0u) {
                if (!deny) {
                    const int my_alive = team_alive_count(bot_ent, in.team, in.alive);
                    const bool last_or_urgent =
                        (my_alive <= 1) || (match_.time_left_ms > 0 && match_.time_left_ms <= 45000);
                    float base = (last_or_urgent ? 96.0f : 86.0f) * (0.75f + 0.25f * dist_fac);
                    if (!last_or_urgent && oz < Z && ctx >= 0) {
                        const float dh = belief_->killbox_at(ctx, oz);
                        if (dh >= 2.2f) {
                            base -= detail::clampf(dh * 2.0f * tr.death_avoid, 0.0f, 8.0f);
                        }
                    }
                    c.score = base;
                    c.hard_floor = last_or_urgent || (count_team_zone(in.team, oz, bot_ent) == 0);
                    c.is_active = true;
                    c.pace = 1;
                    push_obj_cand(c, wd <= 25u || last_or_urgent);
                    continue;
                } else {
                    const bool def_far = detail::dist2d_sq(in.origin, ob.pos) > 380.0f * 380.0f;
                    const bool same_zone_near = (in.my_zone == oz) && !def_far;
                    if (same_zone_near && tctx >= 0) {
                        dropped_bomb_found_[static_cast<std::size_t>(tctx)] = true;
                    }
                    const bool was_guarding_oz =
                        b.last_decision.valid && b.last_decision.intent == INTENT_OBJECTIVE &&
                        (b.last_decision.target_zone == oz || b.guarded_obj_zone == oz);
                    // honest 1-bit per-team round flag (zero fight_heat!). Set on carrier kill
                    // or defender passing near/seeing the dropped bomb; clears on pickup or round reset.
                    const bool flag_found = (tctx >= 0) && dropped_bomb_found_[static_cast<std::size_t>(tctx)];
#ifdef BRAIN_MUTANT_SD_DROPPED_BOMB_FORGOTTEN
                    const bool team_aware_bomb = same_zone_near;
                    (void)flag_found;
#else
                    const bool team_aware_bomb = same_zone_near || flag_found || was_guarding_oz;
#endif
#ifndef BRAIN_MUTANT_SD_DEF_CHEATS_UNSEEN_BOMB
                    // Zero-cheat: MW3 S&D gives only attackers a dropped-bomb HUD icon; defenders require honest
                    // carrier-kill discovery or direct defender proximity before guarding it.
                    if (!team_aware_bomb) continue;
#else
                    (void)team_aware_bomb;
#endif
                    const float dh = (oz < Z && ctx >= 0) ? belief_->killbox_at(ctx, oz) : 0.0f;
#ifdef BRAIN_MUTANT_SD_GUARD_COUNTS_STANDING_ZONE
                    const int team_guarding = count_team_zone(in.team, oz, bot_ent);
#else
                    const int team_guarding = count_team_guarding_zone(in.team, oz, bot_ent);
#endif
                    const bool need_guard = (team_guarding == 0) && (dh < 2.2f);
                    uint8_t gz = oz;
                    Vec3f gpt = ob.pos;
                    bool got_ambush = false;
#ifndef BRAIN_MUTANT_SD_DROPPED_BOMB_STANDS_ON_BOMB
                    got_ambush = pick_spread_perimeter_zone(
                        oz, in.team, bot_ent, mz, bot_ent, true, gz, gpt,
                        is_overwatch_archetype(b.prof.archetype), ob.pos.z, true, in.now_ms);
#endif
                    const uint16_t gz_wd = (gz < Z) ? graph_->walk_time_ds(mz, gz) : wd;
                    const float gz_dist_fac = (gz_wd < kWalkUnreachable)
                        ? (1.0f / (1.0f + 0.014f * static_cast<float>(gz_wd)))
                        : dist_fac;
                    float base = need_guard
                        ? (98.0f + 4.0f * gz_dist_fac)
                        : (68.0f * (0.7f + 0.3f * gz_dist_fac));
                    bool dummy_boyc = false;
                    base += zone_modifiers(gz, false, dummy_boyc, true);
                    if (dh >= 2.2f) {
                        base -= detail::clampf(dh * 3.0f * tr.death_avoid, 0.0f, 14.0f);
                    }
                    if (!in.has_target && base < 12.0f) base = 12.0f;
                    const bool amb_far = detail::dist2d_sq(in.origin, gpt) > 380.0f * 380.0f;
                    c.zone_id = gz;
                    c.pos = gpt;
                    c.radius = got_ambush ? 48.0f : 96.0f;
                    c.guarded_obj_zone = oz;
                    c.score = need_guard ? base : (base * detail::clampf(1.0f + 0.35f * tm.hunger, 0.7f, 1.5f));
                    c.hard_floor = need_guard;
                    c.is_site_lock = need_guard;
                    c.urgent_interrupt = need_guard && b.committed_site_lock && !was_guarding_oz;
                    c.is_active = false;
                    c.stance = amb_far ? 0 : 1;
                    c.pace = amb_far ? 1 : 2;
                    c.has_guard = true;
                    c.guard_pt = ob.pos;
                    c.has_look = true;
                    c.look_pt = Vec3f{ob.pos.x, ob.pos.y, ob.pos.z + 40.0f};
                    push_cand(c);
                    continue;
                }
            }
#endif
            // Mode Strategies Waves 1-3: yield flag/bomb pickup to nearby sprinting human teammate!
            if (mode_strategy_ && car_out.action == botmode::CARRIER_YIELD_TO_HUMAN &&
                (is_ctf_mode || is_sab_mode || is_tdef_mode) && !deny) {
                continue;
            }
            // Cross-map CTF/Sabotage/TDEF pickups use a distance floor (0.72 + 0.28*dist_fac) so enemy
            // flags and neutral bombs across ~3000 u beat own-flag home defense; Kill Confirmed stays untouched!
            const bool is_mode_pickup = (is_ctf_mode || is_sab_mode || is_tdef_mode);
            float base = 0.0f;
#ifndef BRAIN_MUTANT_CTF_COLLECT_BARE_DIST
            if (is_mode_pickup) {
                const float obj_dist = 0.72f + 0.28f * dist_fac;
                base = (deny ? 94.0f : 88.0f) * (0.7f + 0.3f * ob.urgency) * obj_dist;
                if ((is_ctf_mode || is_sab_mode) && !deny) {
                    if (b.prof.role_override == 1u || tr.camp_bias >= 0.55f) {
                        base -= 10.0f;  // natural defenders lean home unless home defense is already saturated
                    }
                    if (bf_obj_on) {
                        const int pull_cap = mode_eff_cap_limit(ob, static_cast<int>(team_size), false, 0, false, false);
                        bool hl = false, hs1 = false, htr = false, rnear = false;
                        int p_on = 0;
                        const int pull_rank = compute_bot_cap_rank(bot_ent, in, j, ob, oz, wd, pull_cap,
                                                                   hl, hs1, htr, p_on, rnear);
                        const int pull_lim = (bf_bot_iq < 0.25f) ? (pull_cap + 1) : pull_cap;
                        if (pull_rank < pull_lim || bf_rookie_slip) {
                            bf_reserved_any_cap = true;
                        } else {
                            base *= 0.45f;  // Proposal D+ WS2.1: cap Sab/CTF pullers to 2 (1 carrier + 1 close escort)
                        }
                    } else if (ob.max_atk > 0u && in.team != kTeamNone) {
                        int ctf_atk_on = 0;
                        for (int ai = 0; ai < static_cast<int>(kMaxBots); ++ai) {
                            if (ai == bot_ent) continue;
                            const auto& ao = bots_[static_cast<std::size_t>(ai)];
                            if (ao.active && ao.alive && ao.team == in.team &&
                                ao.last_decision.valid && ao.last_decision.intent == INTENT_OBJECTIVE &&
                                ao.last_decision.is_active_play && ao.last_decision.target_zone == oz) {
                                ++ctf_atk_on;
                            }
                        }
                        if (ctf_atk_on >= static_cast<int>(ob.max_atk)) {
                            base *= 0.82f;
                        }
                    }
                }
            } else {
                base = (deny ? 64.0f : 72.0f) * (0.7f + 0.3f * ob.urgency) * dist_fac;
            }
#else
            (void)is_mode_pickup;
            base = (deny ? 64.0f : 72.0f) * (0.7f + 0.3f * ob.urgency) * dist_fac;
#endif
            bool dummy_boyc = false;
            base += zone_modifiers(oz, false, dummy_boyc, true);
            if (oz < Z && ctx >= 0) {
                const float dh = belief_->killbox_at(ctx, oz);
                if (dh >= 2.2f) {
                    const float light_pen = detail::clampf(dh * 3.0f * tr.death_avoid, 0.0f, 14.0f);
                    base -= light_pen;
                }
            }
            const float raw_collect_base = base;
            if (!in.has_target && base < 12.0f) base = 12.0f;
            const float collect_hunger_mult = detail::clampf(1.0f + 0.35f * tm.hunger, 0.7f, 1.5f);
            c.score = base * collect_hunger_mult;
            c.is_active = true;
            c.pace = 1;
            if (mode_id_ == botmode::MODE_CTF || mode_id_ == botmode::MODE_TDEF) {
                apply_ctf_tdef_flag_priority(bot_ent, b, in, mz, oz, wd, j, ob, Z, tctx, deny,
                                             is_bot_carrier, own_flag_dropped_clutch_nearby,
                                             sd_shelter_pushed, raw_collect_base, collect_hunger_mult,
                                             c.score, c.hard_floor, c.urgent_interrupt,
                                             c.route_clock_urgent, c.pace);
            }
            // Mode Strategies Waves 1-3: Kill Confirmed smart tag value (<=120 u close floor, >250 u clear/bait!)
            if (mode_strategy_ && mode_id_ == botmode::MODE_CONF) {
                int32_t cluster = 1;
                for (uint32_t j2 = 0; j2 < obj_count_; ++j2) {
                    if (j2 == j || objectives_[j2].kind != OBJ_COLLECT_ITEM) continue;
                    if (detail::dist2d_sq(ob.pos, objectives_[j2].pos) <= 200.0f * 200.0f) ++cluster;
                }
                botmode::TagInput tin{};
                tin.enabled = true;
                tin.is_friendly_blue_tag = deny;
                tin.dist_2d_u = std::sqrt(detail::dist2d_sq(in.origin, ob.pos));
                tin.delta_z_u = ob.pos.z - in.origin.z;
                tin.enemy_visible_on_screen = in.has_target || (in.visible_enemies > 0);
#ifdef BRAIN_MUTANT_MIDWALK_MAGNETS
                tin.in_hot_killbox = (oz < Z && ctx >= 0 && belief_->killbox_at(ctx, oz) >= 2.0f);
#else
                tin.in_hot_killbox = (oz < Z && ctx >= 0 &&
                    (belief_->killbox_at(ctx, oz) >= 2.0f || belief_->attrition_at(ctx, oz) >= 1.5f));
#endif
                tin.tag_age_ms = (ob.expire_ms > 0 && ob.expire_ms < 25000) ? static_cast<uint32_t>(25000 - ob.expire_ms) : 4000u;
                tin.cluster_count = cluster;
                tin.archetype_id = static_cast<uint8_t>(b.prof.archetype);
                tin.skill = to_mode_skill(bsp);
                tin.tempo = mode_tempo;
                const auto tout = botmode::eval_tag_value(tin);
                if (tout.action == botmode::TAG_INSTANT_CLOSE_PICKUP) {
                    c.score = 96.0f;
                    c.hard_floor = true;
                    c.urgent_interrupt = true;
                    c.pace = 1;
                } else if (tout.action == botmode::TAG_PRIORITY_BLUE_DENY) {
                    c.score = 86.0f;
                } else if (tout.action == botmode::TAG_BAIT_FROM_COVER) {
                    uint8_t gz = oz;
                    Vec3f gpt = ob.pos;
                    if (pick_spread_perimeter_zone(oz, in.team, bot_ent, mz, bot_ent, true, gz, gpt, true, ob.pos.z, true, in.now_ms)) {
                        c.zone_id = gz;
                        c.pos = gpt;
                        c.radius = 48.0f;
                    }
                    c.score = tout.priority_score;
                    c.is_active = false;
                    c.stance = 1;
                    c.pace = 2;
                    c.has_guard = true;
                    c.guard_pt = ob.pos;
                } else if (tout.action == botmode::TAG_CLEAR_FIRST) {
                    c.score = tout.priority_score;
                    c.pace = 2;
                }
            }
            // Moment #2 (KC): post-trade immediate tag pickup boost (<= 220 u, !has_target)
            if (buddy_active_flag()) {
                const auto& blink = buddy_.link_of(bot_ent);
                botbuddy::KcTagCandidate ktag{};
                ktag.pos = {ob.pos.x, ob.pos.y, ob.pos.z};
                ktag.is_enemy_tag = !deny;
                const auto kcb = botbuddy::compute_kc_post_trade_boost(
                    buddy_.config(), blink, buddy_now_u(in.now_ms),
                    in.has_target || (in.visible_enemies > 0), ktag);
                if (kcb.boost_active) {
                    c.score += kcb.score_boost;
                }
            }
            push_obj_cand(c, c.urgent_interrupt);
        } else if (ob.kind == OBJ_ESCORT_CARRIER) {
            const bool friendly_car = (ob.owner_team == in.team && in.team != kTeamNone);
            const bool is_me = (ob.carrier_ent == bot_ent);
#ifndef BRAIN_MUTANT_FRIENDLY_ONLY_LEAKS_ENEMY_VIP
            // NEVER leak hidden enemy VIP/Juggernaut coordinates to opponents!
            if (!friendly_car && ((ob.obj_flags & kObjFlagFriendlyOnly) != 0u)) continue;
#endif
            if (is_me) {
                if (is_hold_carrier_mode) {
                    // Bug #3 (ALWAYS-ON): Team Defender / Juggernaut carrier holds defensible indoor/cover fortress (NEVER suicide-rushes)!
#ifndef BRAIN_MUTANT_WAVE0_TDEF_CARRIER_RUSHES
                    suppress_solo_rush_mode = true;
                    uint8_t fz = mz;
                    Vec3f fpos = in.origin;
                    const auto sh = belief_->query_streak_shelter(bot_ent, mz, 45u);
                    if (sh.ok && sh.zone_id < Z) {
                        fz = sh.zone_id;
                        fpos = Vec3f{sh.shelter_pt.x, sh.shelter_pt.y, sh.shelter_pt.z};
                    } else if (graph_->zone(mz)->cover_count > 0u) {
                        fpos = Vec3f{graph_->zone(mz)->cover_pos[0][0], graph_->zone(mz)->cover_pos[0][1], graph_->zone(mz)->cover_pos[0][2]};
                    }
                    c.zone_id = fz;
                    c.pos = fpos;
                    c.radius = 48.0f;
                    c.score = 92.0f;
                    c.hard_floor = true;
                    c.is_active = false;
                    c.stance = 1;
                    c.pace = 2;
                    c.hold_on_arrival = true;
                    push_cand(c);
#endif
                } else if (ob.deliver_zone < Z) {
                    if (is_ctf_mode && !own_flag_home_now) {
                        // Bug #1 (ALWAYS-ON): CTF standoff — own flag missing! Tuck into near-base cover instead of standing on empty pad!
#ifndef BRAIN_MUTANT_WAVE0_CTF_EMPTY_PAD_STATUE
                        suppress_solo_rush_mode = true;
                        uint8_t hz = ob.deliver_zone;
                        Vec3f hpt = ob.deliver_pos;
                        bool got_cov = pick_spread_perimeter_zone(
                            ob.deliver_zone, in.team, bot_ent, mz, bot_ent, true, hz, hpt,
                            true, ob.deliver_pos.z, true, in.now_ms);
                        if (!got_cov && graph_->zone(ob.deliver_zone)->cover_count > 0u) {
                            const auto* dz = graph_->zone(ob.deliver_zone);
                            hpt = Vec3f{dz->cover_pos[0][0], dz->cover_pos[0][1], dz->cover_pos[0][2]};
                        }
                        c.zone_id = hz;
                        c.pos = hpt;
                        c.radius = 48.0f;
                        c.score = 100.0f;
                        c.hard_floor = true;
                        c.urgent_interrupt = mode_wakeup_urgent;
                        c.is_active = false;
                        c.stance = 1;
                        c.pace = 2;
                        c.has_guard = true;
                        c.guard_pt = ob.deliver_pos;
                        push_cand(c);
#else
                        c.zone_id = ob.deliver_zone;
                        c.pos = ob.deliver_pos;
                        c.score = 105.0f;
                        c.hard_floor = true;
                        c.is_active = true;
                        c.pace = 1;
                        push_cand(c);
#endif
                    } else {
                        c.zone_id = ob.deliver_zone;
                        c.pos = ob.deliver_pos;
                        c.score = 105.0f;
                        c.hard_floor = true;
                        c.urgent_interrupt = mode_wakeup_urgent;
                        c.is_active = true;
                        c.pace = 1;
                        push_cand(c);
                    }
                }
            } else {
                float esc_sc = (friendly_car ? 70.0f : 78.0f) * dist_fac;
                if (mode_strategy_) {
                    if (!friendly_car && car_out.action == botmode::CARRIER_RECOVER_OWN_FLAG) {
                        esc_sc += 24.0f;  // 30 s CTF standoff recovery escalation!
                        c.route_clock_urgent = true;
                    } else if (friendly_car && car_out.action == botmode::CARRIER_ESCORT_AHEAD && ob.deliver_zone < Z) {
                        // Clear ahead of friendly delivery carrier toward delivery pad
                        c.pos = Vec3f{0.5f * (ob.pos.x + ob.deliver_pos.x),
                                      0.5f * (ob.pos.y + ob.deliver_pos.y),
                                      0.5f * (ob.pos.z + ob.deliver_pos.z)};
                        esc_sc += 12.0f;
                    }
                }
                if (!friendly_car && ob.urgency >= 0.85f) c.route_clock_urgent = true;
                c.score = esc_sc;
                c.urgent_interrupt = mode_wakeup_urgent;
                c.is_active = true;
                c.pace = 1;
                push_obj_cand(c);
            }
        }
    }

    // ---- B2. Mode Strategies v2 Waves 1-3: Honest 5 s Ping Cut-Off Intercept, Gun Game/OIC & Infected ----
    if (mode_strategy_) {
        const botmode::SkillProfile msk = to_mode_skill(bsp);
        // Primitive 3: Honest 5 s stale-ping cut-off intercept (CTF/Sab/TDef; zero wallhack!)
        // WS2.3 bugfix: scan ALL zi < Z (never stop at zi == 8!) and keep the best 8 chokes between ping & dest.
        if (tctx >= 0 && (is_ctf_mode || is_sab_mode || is_hold_carrier_mode) &&
            carrier_pings_[static_cast<std::size_t>(tctx)].has_ping) {
            const auto& ping = carrier_pings_[static_cast<std::size_t>(tctx)];
            std::array<botmode::ChokeCandidate, 8> chokes{};
            std::array<float, 8> choke_scores{};
            size_t n_chokes = 0u;
            const Vec3f pp{ping.ping_pos.x, ping.ping_pos.y, ping.ping_pos.z};
            const Vec3f dp{ping.enemy_dest_pos.x, ping.enemy_dest_pos.y, ping.enemy_dest_pos.z};
            const float ping_to_dest = std::sqrt(detail::dist2d_sq(pp, dp));
            for (uint32_t zi = 0u; zi < Z; ++zi) {
                const uint8_t zu = static_cast<uint8_t>(zi);
                const auto* zd = graph_->zone(zu);
                if (!zd || graph_->walk_time_ds(mz, zu) == kWalkUnreachable) continue;
                const Vec3f zp{zd->center[0], zd->center[1], zd->center[2]};
                const float d_dest = std::sqrt(detail::dist2d_sq(zp, dp));
                const float d_ping = std::sqrt(detail::dist2d_sq(zp, pp));
                if (d_dest >= ping_to_dest && n_chokes >= chokes.size()) continue;
                const float d_bot = std::sqrt(detail::dist2d_sq(in.origin, zp));
                const float csc = (d_dest < ping_to_dest ? 1000.0f : 0.0f) + (d_ping - d_bot) - 0.25f * d_dest;
                const botmode::ChokeCandidate cand{zu, botmode::Vec3f{zp.x, zp.y, zp.z}, d_dest, d_ping};
                if (n_chokes < chokes.size()) {
                    chokes[n_chokes] = cand;
                    choke_scores[n_chokes] = csc;
                    ++n_chokes;
                } else {
                    size_t worst_i = 0u;
                    for (size_t k = 1u; k < chokes.size(); ++k) {
                        if (choke_scores[k] < choke_scores[worst_i]) worst_i = k;
                    }
                    if (csc > choke_scores[worst_i]) {
                        chokes[worst_i] = cand;
                        choke_scores[worst_i] = csc;
                    }
                }
            }
            botmode::InterceptInput iin{};
            iin.enabled = true;
            iin.bot_pos = botmode::Vec3f{in.origin.x, in.origin.y, in.origin.z};
            iin.ping = ping;
            iin.skill = msk;
            iin.chokes = chokes.data();
            iin.choke_count = n_chokes;
            iin.cutoff_roll01 = 0.25f;
            const auto iout = botmode::eval_cutoff_intercept(iin);
            if (iout.action != botmode::INTERCEPT_NONE) {
                const uint8_t iz = (iout.target_zone < Z) ? iout.target_zone : mz;
                Cand ic{};
                ic.intent = INTENT_OBJECTIVE;
                ic.zone_id = iz;
                ic.pos = Vec3f{iout.target_pos.x, iout.target_pos.y, iout.target_pos.z};
                ic.radius = 64.0f;
                ic.score = (iout.action == botmode::INTERCEPT_CUTOFF_CHOKE) ? 88.0f : 80.0f;
                ic.pace = 1;
                ic.is_active = true;
                push_obj_cand(ic);
            }
        }
        // Primitive 7: Gun Game (weapon-tier + Tier 18 Javelin outdoor ground-lock ADS) & OIC 2-state flip
        if (mode_id_ == botmode::MODE_GUN || mode_id_ == botmode::MODE_OIC) {
            botmode::GunOicInput gin{};
            gin.enabled = true;
            gin.mode = mode_id_;
            gin.archetype_id = static_cast<uint8_t>(b.prof.archetype);
            gin.skill = msk;
            gin.gun_tier = b.mode_ctx.gun_tier;
            gin.weapon_class = b.mode_ctx.gun_weapon_class;
            gin.has_open_sky = (graph_->zone(mz)->sky_exposure >= 0.55f);
            gin.dist_to_target_u = b.util_ctx_touched
                ? b.util_ctx.dist_to_target_u
                : (in.has_target ? 600.0f : -1.0f);
            gin.oic_lives_left = b.mode_ctx.oic_lives_left;
            gin.oic_ammo = b.mode_ctx.oic_ammo;
            const auto gout = botmode::eval_gun_and_oic(gin);
            b.last_gun_oic = gout;
            if (gout.posture == botmode::POSTURE_GG_JAVELIN_SEEK_SKY) {
                uint8_t sky_z = kNoZone;
                uint16_t best_wd = kWalkUnreachable;
                for (uint32_t zi = 0u; zi < Z; ++zi) {
                    if (graph_->zone(static_cast<uint8_t>(zi))->sky_exposure < 0.65f) continue;
                    const uint16_t wd = graph_->walk_time_ds(mz, static_cast<uint8_t>(zi));
                    if (wd < best_wd) { best_wd = wd; sky_z = static_cast<uint8_t>(zi); }
                }
                if (sky_z < Z) {
                    const auto* sz = graph_->zone(sky_z);
                    Cand jc{};
                    jc.intent = INTENT_OBJECTIVE;
                    jc.zone_id = sky_z;
                    jc.pos = Vec3f{sz->center[0], sz->center[1], sz->center[2]};
                    jc.radius = 64.0f;
                    jc.score = 95.0f;
                    jc.hard_floor = true;
                    jc.pace = 1;
                    jc.is_active = true;
                    push_cand(jc);
                }
            } else if (gout.posture == botmode::POSTURE_GG_JAVELIN_LOCK_ADS) {
                Cand jc{};
                jc.intent = INTENT_OBJECTIVE;
                jc.zone_id = mz;
                jc.pos = in.origin;
                jc.radius = 48.0f;
                jc.score = 88.0f;
                jc.pace = 2;
                jc.stance = 0;
                jc.is_active = false;
                jc.hold_on_arrival = true;
                push_cand(jc);
            } else if (gout.posture == botmode::POSTURE_OIC_EMPTY_KNIFE_RUSH) {
                uint8_t tight_z = mz;
                uint16_t best_wd = kWalkUnreachable;
                for (uint32_t zi = 0u; zi < Z; ++zi) {
                    if (graph_->zone(static_cast<uint8_t>(zi))->sky_exposure > 0.35f) continue;
                    const uint16_t wd = graph_->walk_time_ds(mz, static_cast<uint8_t>(zi));
                    if (wd > 0u && wd < best_wd) { best_wd = wd; tight_z = static_cast<uint8_t>(zi); }
                }
                const auto* tz = graph_->zone(tight_z);
                Cand oc{};
                oc.intent = INTENT_BELIEF_HUNT;
                oc.zone_id = tight_z;
                oc.pos = Vec3f{tz->center[0], tz->center[1], tz->center[2]};
                oc.radius = 48.0f;
                oc.score = 92.0f;
                oc.pace = 1;
                oc.urgent_interrupt = mode_wakeup_urgent;
                oc.is_active = true;
                push_cand(oc);
            }
        }
        // Primitive 8: Infected 8 s draft, hazard-safe spaced fortresses, safe-ground kiting & smart horde swarm
        if (mode_id_ == botmode::MODE_INFECT) {
            InfectCandOut ic{};
            if (eval_infected_mode(bot_ent, b, in, mz, Z, ctx, msk, is_infected_hunter,
                                   mode_wakeup_urgent, infect_hotspot_z, ic)) {
                Cand fc{};
                fc.intent = ic.intent;
                fc.zone_id = ic.zone_id;
                fc.pos = ic.pos;
                fc.radius = ic.radius;
                fc.score = ic.score;
                fc.hard_floor = ic.hard_floor;
                fc.pace = ic.pace;
                fc.stance = ic.stance;
                fc.hold_on_arrival = ic.hold_on_arrival;
                fc.urgent_interrupt = ic.urgent_interrupt;
                fc.is_active = ic.is_active;
                fc.has_look = ic.has_look;
                fc.look_pt = ic.look_pt;
                push_cand(fc);
            }
        }
    }

    // ---- B3. Tactical Utility v2.0 Play 1: Honest Hitmarker 1-2 Punch (within 3 s window) ----
    if (tactical_utility_ && b.hm_out.action != botutil::HM_NONE &&
        in.now_ms >= b.hm_ms && (in.now_ms - b.hm_ms) <= static_cast<int32_t>(botutil::kHitmarkerWindowMs)) {
        if (b.hm_out.action == botutil::HM_SWING_SLICE_PUSH) {
            Cand hc{};
            hc.intent = INTENT_BREACH_PUSH;
            hc.zone_id = mz;
            hc.pos = Vec3f{b.hm_out.target_pos.x, b.hm_out.target_pos.y, b.hm_out.target_pos.z};
            hc.radius = 48.0f;
            hc.score = 92.0f;
            hc.pace = 2;  // gun-up corner slice push (NEVER blind sprint!)
            hc.urgent_interrupt = true;
            hc.is_active = true;
            hc.has_look = true;
            hc.look_pt = Vec3f{hc.pos.x, hc.pos.y, hc.pos.z + 44.0f};
            push_cand(hc);
        } else if (b.hm_out.action == botutil::HM_LETHAL_FOLLOWUP && !in.in_hands_busy) {
            Cand hc{};
            hc.intent = INTENT_BREACH_PUSH;
            hc.zone_id = mz;
            hc.pos = in.origin;
            hc.radius = 48.0f;
            hc.score = 90.0f;
            hc.pace = 2;
            hc.is_active = true;
            hc.act_kind = ACT_THROW_FRAG;
            hc.act_pt = Vec3f{b.hm_out.target_pos.x, b.hm_out.target_pos.y, b.hm_out.target_pos.z};
            push_cand(hc);
        }
    }

    // ---- B4. Component 5: Rare Active Killer-Spot Flush (repeat >= 2 + post-rollout + 60 s cooldown) ----
    // 1-death passive local caution stays inside cui.target_is_killer_window (<= 35 ds); active cross-map flush
    // fires ONLY after 2+ repeat same-zone deaths once opening_goal_done and off 60 s per-bot revenge cooldown!
#ifdef BRAIN_MUTANT_ONE_DEATH_REVENGE_HIJACKS_SPAWN
    const bool emit_ks_revenge = skill_sheet_ && b.killer_spot.repeat_count >= 1u &&
                                 b.killer_spot.killer_zone < Z && in.now_ms < b.killer_spot.expires_ms;
    (void)rollout_allows_revenge;
    (void)revenge_cd_ok;
#else
    const bool emit_ks_revenge = ks_active && rollout_allows_revenge && revenge_cd_ok && !is_dry_infected;
#endif
    if (emit_ks_revenge && graph_->walk_time_ds(mz, b.killer_spot.killer_zone) != kWalkUnreachable) {
        const auto* kzd = graph_->zone(b.killer_spot.killer_zone);
        Cand kc{};
        kc.intent = INTENT_NEMESIS_HUNT;
        kc.zone_id = b.killer_spot.killer_zone;
        kc.hunt_ent = b.killer_spot.killer_ent;
        kc.pos = Vec3f{kzd->center[0], kzd->center[1], kzd->center[2]};
        kc.radius = 56.0f;
        kc.pace = 2;  // careful gun-up approach toward repeat camper's window/corner
        kc.score = 72.0f;
        kc.is_active = true;
        kc.has_look = true;
        kc.look_pt = Vec3f{b.killer_spot.killer_pos.x, b.killer_spot.killer_pos.y, b.killer_spot.killer_pos.z + 48.0f};
        push_cand(kc);
    }

    // Component 3 & 4: Compute shared spawn exclusion, unified teammate crowding, & epoch-stable hunt_seed
    // BEFORE Section C (Bloodlust) so Bloodlust's fallback query_hunt() uses the exact same spread as Section G!
    const bool respawn_combat = is_respawn_combat_mode();
    std::array<uint8_t, 256> tdm_spawn_excl{};
    if (respawn_combat) {
        build_tdm_spawn_excl_mask(b, tdm_spawn_excl);
    } else if (bf_obj_on) {
        // Proposal D+ WS2.3: Rear-site-safe objective spawn exclusion (bans ONLY rear spawn closet behind defended sites!)
        build_obj_spawn_excl_mask(b, in.team, tdm_spawn_excl);
    }

    // ---- B5. Proposal D+ Battlefront Roles: Green->Red Approach-Denial Overwatch (WS3.1),
    //          Geodesic Frontline Cutoffs + Outer-Wing Flank Probers (WS2.3/WS4.1),
    //          and Fair Admitted-Intel Counter-Perch Flush (WS3.2) ----
    if (bf_obj_on && ctx >= 0 && !is_bot_carrier && !suppress_solo_rush_mode) {
        // Pick primary frontline objective for Ring-2 Green->Red Overwatch & Ring-3 Cutoffs
        int prim_slot = -1;
        bool prim_team_active = false;
        bool prim_twar_blitz = false;
        for (uint32_t j = 0u; j < obj_count_; ++j) {
            const auto& ob = objectives_[j];
            if (ob.kind == OBJ_NONE || ob.kind == OBJ_SURVIVE_HUNT || ob.kind == OBJ_FRONTLINE_ANCHOR) continue;
            if (ob.kind == OBJ_CAPTURE_ZONE) {
                const bool ours = (ob.owner_team == in.team && in.team != kTeamNone);
                const bool cont = (ob.obj_flags & kObjFlagContested) != 0u;
                if (mode_id_ == botmode::MODE_DOM && dom_out.action == botmode::DOM_DEFEND_OWNED_TWO) {
                    int fi = -1;
                    for (int k = 0; k < dom_flag_count; ++k) {
                        if (dom_flag_slots[static_cast<std::size_t>(k)] == static_cast<int32_t>(j)) fi = k;
                    }
                    if (fi == dom_out.target_flag_idx) {
                        prim_slot = static_cast<int>(j);
                        prim_team_active = ours;
                        break;
                    }
                }
                if (prim_slot < 0 || cont || !ours) {
                    prim_slot = static_cast<int>(j);
                    prim_team_active = ours || cont ||
                        (tctx >= 0 && committed_cappers_[static_cast<std::size_t>(tctx)][j] > 0u);
                    if (is_team_twar_blitzkrieg(in.team, ob)) prim_twar_blitz = true;
                    if (cont) break;
                }
            } else if (ob.kind == OBJ_ESCORT_CARRIER && is_hold_carrier_mode && ob.owner_team == in.team) {
                prim_slot = static_cast<int>(j);
                prim_team_active = true;
                break;
            } else if (prim_slot < 0 && (ob.kind == OBJ_INTERACT_POINT || ob.kind == OBJ_COLLECT_ITEM)) {
                prim_slot = static_cast<int>(j);
                prim_team_active = (ob.owner_team == in.team);
            }
        }
        if (prim_slot >= 0) {
            const auto& pob = objectives_[static_cast<std::size_t>(prim_slot)];
            const uint8_t poz = (pob.zone_id < Z) ? pob.zone_id : mz;
            const uint8_t en_front = (tctx >= 0) ? en_front_zone_[static_cast<std::size_t>(tctx)] : kNoZone;
            const Vec3f fdir = (tctx >= 0) ? frontline_dir_xy_[static_cast<std::size_t>(tctx)] : Vec3f{};
            const bool fdir_ok = (tctx >= 0) ? frontline_dir_valid_[static_cast<std::size_t>(tctx)] : false;

            // Quiet-perch dwell rotation (28-30 s while team owns/caps Violet, 16-18 s otherwise!)
            const bool on_perch_now =
                b.perch_zone < Z && mz == b.perch_zone && b.last_decision.valid &&
                (b.last_decision.intent == INTENT_HIGHGROUND || b.last_decision.intent == INTENT_HOLDOUT_PRIMARY);
            if (on_perch_now) {
                if (b.perch_dwell_since_ms < 0) b.perch_dwell_since_ms = in.now_ms;
                const int32_t quiet_since = (b.last_personal_combat_ms > b.perch_dwell_since_ms)
                    ? b.last_personal_combat_ms : b.perch_dwell_since_ms;
                const int32_t perch_cap_ms = prim_team_active ? 29000 : 17000;
                if (!in.has_target && (in.now_ms - quiet_since) >= perch_cap_ms) {
                    record_bored_holdout_zone(b, b.perch_zone, in.now_ms);
                    b.perch_zone = kNoZone;
                    b.perch_dwell_since_ms = -1;
                }
            } else if (!b.last_decision.valid ||
                       (b.last_decision.intent != INTENT_HIGHGROUND &&
                        b.last_decision.intent != INTENT_HOLDOUT_PRIMARY)) {
                b.perch_dwell_since_ms = -1;
            }

            if (!bf_reserved_any_cap) {
                // Scale Ring-3 cutoff/flank share with bots_route_spread (20% at 10% -> 38% at 50% -> 55% at 100%;
                // 60%+ in 18v18-32v32 WaW lobbies).
                float ring3_share = 0.38f;
                if (route_spread_pct_ <= 10) {
                    ring3_share = 0.20f;
                } else if (route_spread_pct_ <= 50) {
                    ring3_share = 0.20f + 0.18f * (static_cast<float>(route_spread_pct_ - 10) / 40.0f);
                } else {
                    ring3_share = 0.38f + 0.17f * (static_cast<float>(route_spread_pct_ - 50) / 50.0f);
                }
                if (team_size >= 14u && ring3_share < 0.60f) ring3_share = 0.60f;
                const int ring3_slots = std::max(1, static_cast<int>(std::lround(static_cast<float>(team_size) * ring3_share)));
                const bool is_aggr_flank = (b.prof.archetype == ARCH_RUSHER || b.prof.archetype == ARCH_LURKER ||
                                            b.prof.archetype == ARCH_SWEAT || b.prof.archetype == ARCH_POINTMAN);
                const bool is_perch_arch = tr.is_holdout || is_overwatch_archetype(b.prof.archetype);
                const bool dom_flip_guard = (mode_id_ == botmode::MODE_DOM && bf_dom_owned_count >= 2 &&
                                             dom_out.third_cap_penalty < -0.5f);
                // WaW Blitzkrieg Surge (WS4.1): +2 Ring-2 screeners surge 400..800 u forward toward enemy's next flag!
                const bool blitz_fwd_screener = prim_twar_blitz && (team_rank >= 3u && team_rank < 5u);
                const bool assigned_ring3 = blitz_fwd_screener ||
                    (!is_perch_arch && (is_aggr_flank || static_cast<int>(team_rank) >= static_cast<int>(team_size) - ring3_slots));
                const bool want_flank_probe = !blitz_fwd_screener &&
                    ((b.prof.archetype == ARCH_LURKER || b.prof.archetype == ARCH_SWEAT) || ((team_rank & 1u) == 1u));

                bool emitted_bf_role = false;
                if (!assigned_ring3) {
                    const auto perch = pick_approach_denial_perch(
                        bot_ent, b, in, mz, ctx, poz, pob.pos, en_front, tdm_spawn_excl, prim_team_active);
                    if (perch.ok && perch.green_zone < Z) {
                        Cand pc{};
                        // Emit INTENT_HOLDOUT_PRIMARY / INTENT_HIGHGROUND (NEVER INTENT_OBJECTIVE -> WaW FightLegs free!)
                        pc.intent = is_perch_arch ? INTENT_HOLDOUT_PRIMARY : INTENT_HIGHGROUND;
                        pc.zone_id = perch.green_zone;
                        pc.pos = perch.pos;
                        pc.radius = perch.radius;
                        pc.stance = perch.stance;
                        pc.pace = (mz != perch.green_zone && detail::dist2d_sq(in.origin, perch.pos) > 450.0f * 450.0f) ? 1 : 2;
                        pc.score = perch.score;
                        pc.is_active = false;
                        pc.has_look = true;
                        pc.look_pt = perch.look_pt;
                        pc.vantage_assigned = perch.vantage_assigned;
                        pc.vantage_post_idx = perch.vantage_post_idx;
                        pc.vantage_hold_cap_ms = perch.hold_cap_ms;
                        pc.is_approach_perch = true;
                        push_cand(pc);
                        emitted_bf_role = true;
                    }
                }
                if (!emitted_bf_role) {
                    const auto cut = eval_frontline_cutoff_or_flank(
                        bot_ent, b, in, mz, ctx, poz, pob.pos, en_front, fdir, fdir_ok,
                        tdm_spawn_excl, bf_dom_third_flag_z, dom_flip_guard,
                        want_flank_probe, blitz_fwd_screener);
                    if (cut.ok && cut.zone_id < Z) {
                        Cand cc{};
                        // Emitted as INTENT_BELIEF_HUNT so WaW FightLegs combat strafing stays 100% free!
                        cc.intent = INTENT_BELIEF_HUNT;
                        cc.zone_id = cut.zone_id;
                        cc.pos = cut.pos;
                        cc.radius = 56.0f;
                        cc.stance = 0;
                        cc.pace = 1;
                        cc.score = cut.score;
                        cc.is_active = true;
                        push_cand(cc);
                        emitted_bf_role = true;
                    }
                }
                if (!emitted_bf_role && assigned_ring3) {
                    // Fallback to Green->Red perch if no cutoff/flank zone matched
                    const auto perch = pick_approach_denial_perch(
                        bot_ent, b, in, mz, ctx, poz, pob.pos, en_front, tdm_spawn_excl, prim_team_active);
                    if (perch.ok && perch.green_zone < Z) {
                        Cand pc{};
                        pc.intent = INTENT_HIGHGROUND;
                        pc.zone_id = perch.green_zone;
                        pc.pos = perch.pos;
                        pc.radius = perch.radius;
                        pc.stance = perch.stance;
                        pc.pace = (mz != perch.green_zone && detail::dist2d_sq(in.origin, perch.pos) > 450.0f * 450.0f) ? 1 : 2;
                        pc.score = perch.score - 2.0f;
                        pc.is_active = false;
                        pc.has_look = true;
                        pc.look_pt = perch.look_pt;
                        pc.vantage_assigned = perch.vantage_assigned;
                        pc.vantage_post_idx = perch.vantage_post_idx;
                        pc.vantage_hold_cap_ms = perch.hold_cap_ms;
                        pc.is_approach_perch = true;
                        push_cand(pc);
                    }
                }
            }

            // Preserve committed Proposal D+ dynamic perch (INTENT_HOLDOUT_PRIMARY /
            // INTENT_HIGHGROUND) while in-transit inside commit_until_ms OR while arrived and holding the perch
            // (until the 29 s / 17 s dwell timer marks it bored or the objective moves), AND preserve committed
            // Ring-3 INTENT_BELIEF_HUNT flank/cutoff zones inside commit_until_ms so cur_idx matches cleanly!
            // Suppress BOTH Ring-2 perch and Ring-3 cutoff re-emission whenever bf_reserved_any_cap is true so
            // pre-unlock countdown perches/cutoffs never lock designated cappers/breachers off unlocked objectives!
#ifdef BRAIN_MUTANT_KOTH_PREUNLOCK_PERCH_STICKS
            const bool allow_bf_reemit = true;
#elif defined(BRAIN_MUTANT_KOTH_ENEMY_HQ_PERCH_LOCKS)
            const bool allow_bf_reemit =
                !bf_reserved_any_cap ||
                (mode_id_ == botmode::MODE_KOTH && pob.owner_team != kTeamNone && pob.owner_team != in.team);
#else
            const bool allow_bf_reemit =
                !bf_reserved_any_cap ||
                (!active_neutral_obj_duty && !hq_just_unlocked && !mode_wakeup_urgent &&
                 in.now_ms < b.commit_until_ms && !in.corridor_arrived);
#endif
            if (allow_bf_reemit && b.last_decision.valid && !in.corridor_bad_path && b.last_decision.target_zone < Z) {
                const uint8_t prev_z = b.last_decision.target_zone;
                const IntentKind prev_it = b.last_decision.intent;
                const bool prev_is_perch = (prev_it == INTENT_HOLDOUT_PRIMARY || prev_it == INTENT_HIGHGROUND);
                const bool in_commit_win = (in.now_ms < b.commit_until_ms);
                const bool hold_arrived_perch =
                    prev_is_perch && on_perch_now && (b.perch_zone == prev_z) &&
                    !is_bored_holdout_zone(b, prev_z, in.now_ms);
                if (prev_is_perch && ((in_commit_win && !in.corridor_arrived) || hold_arrived_perch) &&
                    !is_bad_zone(b, prev_z, in.now_ms) && !is_bored_holdout_zone(b, prev_z, in.now_ms) &&
                    graph_->walk_time_ds(mz, prev_z) != kWalkUnreachable) {
                    // If holding an arrived perch past commit_until_ms, verify it still overlooks the active battlefront
                    // (e.g. drop immediately if HQ rotated or War flag moved away).
                    bool perch_still_relevant = true;
                    if (!in_commit_win && hold_arrived_perch) {
                        const int g_tctx = (in.team == kTeamAxis) ? 0 : ((in.team == kTeamAllies) ? 1 : -1);
                        if (g_tctx >= 0) {
                            const auto& gvc = green_vis_cache_[static_cast<std::size_t>(g_tctx)];
                            if (gvc.oz == poz && gvc.sum_vis[prev_z] < 0.10f) {
                                perch_still_relevant = false;
                            }
                        }
                    }
                    bool dup = false;
                    for (uint32_t ck = 0u; ck < n_cands; ++ck) {
                        if (cands[ck].intent == prev_it && cands[ck].zone_id == prev_z) {
                            dup = true;
                            break;
                        }
                    }
                    if (perch_still_relevant && !dup) {
                        Cand pc{};
                        pc.intent = prev_it;
                        pc.zone_id = prev_z;
                        pc.pos = b.last_decision.goal_pos;
                        pc.radius = (b.last_decision.goal_radius >= 16.0f) ? b.last_decision.goal_radius : 48.0f;
                        pc.stance = b.last_decision.stance_pref;
                        pc.pace = (mz != prev_z && detail::dist2d_sq(in.origin, pc.pos) > 450.0f * 450.0f) ? 1 : 2;
                        pc.score = 78.0f;
                        pc.is_active = false;
                        pc.has_look = b.last_decision.has_look_pt;
                        pc.look_pt = b.last_decision.look_pt;
                        pc.vantage_assigned = b.last_decision.vantage_assigned;
                        pc.vantage_post_idx = b.last_decision.vantage_post_idx;
                        pc.vantage_hold_cap_ms = b.last_decision.vantage_hold_cap_ms;
                        pc.is_approach_perch = true;
                        push_cand(pc);
                    }
                } else if (prev_it == INTENT_BELIEF_HUNT && !b.ear_inv_committed &&
                           in_commit_win && !in.corridor_arrived && prev_z != mz &&
                           !is_bad_zone(b, prev_z, in.now_ms) &&
                           graph_->walk_time_ds(mz, prev_z) != kWalkUnreachable) {
                    bool dup = false;
                    for (uint32_t ck = 0u; ck < n_cands; ++ck) {
                        if (cands[ck].intent == INTENT_BELIEF_HUNT && cands[ck].zone_id == prev_z) {
                            dup = true;
                            break;
                        }
                    }
                    if (!dup) {
                        Cand cc{};
                        cc.intent = INTENT_BELIEF_HUNT;
                        cc.zone_id = prev_z;
                        cc.pos = b.last_decision.goal_pos;
                        cc.radius = 56.0f;
                        cc.stance = 0;
                        cc.pace = 1;
                        cc.score = 72.0f;
                        cc.is_active = true;
                        push_cand(cc);
                    }
                }
            }
        }
    } else if (battlefront_core_on() && respawn_combat && ctx >= 0 && !is_infected_hunter) {
        // Mild Outer-Wing Dead-Zone Curiosity in TDM / KC / FFA (breaks zero-belief dead wings without hijacking fights!)
        const bool is_probe_arch = (b.prof.archetype == ARCH_LURKER || b.prof.archetype == ARCH_RUSHER ||
                                    b.prof.archetype == ARCH_SWEAT || b.prof.archetype == ARCH_POINTMAN);
        if (is_probe_arch && (team_rank % 4u == 0u)) {
            const uint8_t en_front = (tctx >= 0) ? en_front_zone_[static_cast<std::size_t>(tctx)] : kNoZone;
            const auto probe = eval_frontline_cutoff_or_flank(
                bot_ent, b, in, mz, ctx, kNoZone, map_center_xy_, en_front, Vec3f{}, false,
                tdm_spawn_excl, kNoZone, false, /*want_flank_probe=*/true, false);
            if (probe.ok && probe.zone_id < Z) {
                Cand pc{};
                pc.intent = INTENT_BELIEF_HUNT;
                pc.zone_id = probe.zone_id;
                pc.pos = probe.pos;
                pc.radius = 56.0f;
                pc.stance = 0;
                pc.pace = 1;
                pc.score = 66.0f;
                pc.is_active = true;
                push_cand(pc);
            }
        }
    }

    // WS3.2: Fair Admitted-Intel Counter-Perch Flush (shared across Objective modes AND TDM / KC / FFA!)
    if (battlefront_flush_on() && tctx >= 0 && ctx >= 0 && !is_non_respawn_protected(b, in) &&
        !is_bot_carrier && !suppress_solo_rush_mode &&
        (b.prof.archetype == ARCH_RUSHER || b.prof.archetype == ARCH_LURKER ||
         b.prof.archetype == ARCH_SWEAT || b.prof.archetype == ARCH_POINTMAN)) {
        const auto& slots = overwatch_threats_[static_cast<std::size_t>(tctx)];
        // WS5.3 Bug 2A: Reset seen-slot latch cleanly once that threat slot expires or is reused.
        if (b.counter_flush_seen_slot >= 0) {
            const uint32_t ss = static_cast<uint32_t>(b.counter_flush_seen_slot);
            if (ss >= kOverwatchThreatSlots || !slots[ss].active || in.now_ms >= slots[ss].expire_ms ||
                slots[ss].expire_ms != b.counter_flush_seen_expire_ms) {
                b.counter_flush_seen_slot = -1;
                b.counter_flush_seen_expire_ms = 0;
            }
        }
        int8_t best_slot = -1;
        uint8_t best_sz = kNoZone;
        float best_sc = 0.0f;
        for (uint32_t s = 0u; s < kOverwatchThreatSlots; ++s) {
            const auto& th = slots[s];
            if (!th.active || in.now_ms >= th.expire_ms || th.admitted_shooter_z >= Z) continue;
            if (th.admitted_shooter_z == mz || is_bad_zone(b, th.admitted_shooter_z, in.now_ms)) continue;
            const uint16_t wd_s = graph_->walk_time_ds(mz, th.admitted_shooter_z);
            if (wd_s == kWalkUnreachable) continue;
            if (count_team_counter_flushers(in.team, static_cast<int8_t>(s), bot_ent) >= 2) continue;
            const float sc = (88.0f + (th.kills_from_z >= 2u ? 4.0f : 0.0f)) -
                             detail::clampf(static_cast<float>(wd_s) * 0.02f, 0.0f, 2.0f);
            if (sc > best_sc) {
                best_sc = sc;
                best_slot = static_cast<int8_t>(s);
                best_sz = th.admitted_shooter_z;
            }
        }
        if (best_slot >= 0 && best_sz < Z) {
            const auto* szd = graph_->zone(best_sz);
            if (szd) {
                const int32_t slot_exp = slots[static_cast<std::size_t>(best_slot)].expire_ms;
                const bool fresh_flush_slot =
                    (b.counter_flush_slot != best_slot) &&
                    (b.counter_flush_seen_slot != best_slot || b.counter_flush_seen_expire_ms != slot_exp);
                Cand fc{};
                fc.intent = INTENT_BELIEF_HUNT;
                fc.zone_id = best_sz;
                fc.pos = Vec3f{szd->center[0], szd->center[1], szd->center[2]};
                fc.radius = 56.0f;
                fc.stance = 0;
                fc.pace = 1;
                fc.score = detail::clampf(best_sc, 86.0f, 92.0f);
                // WS5.3 Bug 2A: Fire urgent_interrupt at most once per threat slot and NEVER against active ear_inv!
                fc.urgent_interrupt = fresh_flush_slot && !b.ear_inv_committed;
                if (fc.urgent_interrupt) {
                    b.counter_flush_seen_slot = best_slot;
                    b.counter_flush_seen_expire_ms = slot_exp;
                }
                fc.is_active = true;
                fc.counter_flush_slot = best_slot;
                push_cand(fc);
            }
        }
    }
    std::array<uint8_t, 256> tdm_ally_cluster{};
    const uint8_t* ally_cluster_ptr = nullptr;
    std::size_t ally_cluster_len = 0u;
    if ((hunt_spread_ || respawn_combat || is_infected_hunter) && is_teambased) {
        build_tdm_ally_cluster_counts(in.team, bot_ent, mz, tdm_ally_cluster);
        ally_cluster_ptr = tdm_ally_cluster.data();
        ally_cluster_len = Z;
    }
    const uint8_t* hunt_sp_excl = (respawn_combat || bf_obj_on) ? tdm_spawn_excl.data() : nullptr;
    const std::size_t hunt_sp_len = (respawn_combat || bf_obj_on) ? static_cast<std::size_t>(Z) : 0u;
    const uint64_t hunt_seed_w21 = (hunt_spread_ || is_infected_hunter)
        ? ((match_seed_ ^ (static_cast<uint64_t>(bot_ent + 1) * 0x9E3779B97F4A7C15ull) ^
            (static_cast<uint64_t>(b.spawn_count) * 0xBF58476D1CE4E5B9ull) ^
            (static_cast<uint64_t>(b.hunt_roll_epoch) * 0x94D049BB133111EBull)) | 1ull)
        : 0ull;

    // ---- C. Emergence #1: Momentum Bloodlust (Aggressive Archetypes Post-Kill Heat Check) ----
    // Zero fight_heat! Checks adjacent rooms above a belief floor; if empty, falls back to query_hunt() instead of
    // lunging into neighbor #0 (empty closet). Suppressed for TDef/Jugg carrier & HQ no-respawn holders!
    const float gs_w2 = skill_sheet_ ? bsp.game_sense : 60.0f;
    float w2_kb_damp = is_infected_hunter ? 0.0f : botmode::curve3(gs_w2, 0.15f, 0.65f, 1.15f);
    const float infect_hot_converge_e = is_infected_hunter ? 0.35f : 0.0f;
    if ((b.prof.archetype == ARCH_RAMBO || b.prof.archetype == ARCH_LOUDMOUTH) &&
        b.confidence < b.base_conf - 8.0f) {
        w2_kb_damp *= 0.35f;
    }
    if (bloodlust_on && !suppress_solo_rush_mode && ctx >= 0) {
        constexpr float kBloodlustAdjMin = 0.05f;
        const auto ex_slice = graph_->exit_slice(mz);
        uint8_t best_adj = kNoZone;
        float best_ez = kBloodlustAdjMin;
        for (std::size_t ei = 0; ei < ex_slice.second; ++ei) {
            const uint8_t nz = ex_slice.first[ei].to_zone;
            if (nz >= Z) continue;
            const float ez = belief_->expected_enemies(ctx, nz);
            if (ez > best_ez) {
                best_ez = ez;
                best_adj = nz;
            }
        }
#ifdef BRAIN_MUTANT_BLOODLUST_NO_HUNT_FALLBACK
        if (best_adj >= Z && ex_slice.second > 0u && ex_slice.first[0].to_zone < Z) {
            best_adj = ex_slice.first[0].to_zone;
            best_ez = 0.0f;
        }
#else
        if (best_adj >= Z) {
#ifdef BRAIN_MUTANT_MIDWALK_MAGNETS
            const auto hq = belief_->query_hunt(bot_ent, mz, nullptr, 0u, nullptr, 0u, nullptr, 0u, nullptr,
                                                w2_kb_damp);
#else
            const auto hq = belief_->query_hunt(bot_ent, mz, nullptr, 0u, ally_cluster_ptr, ally_cluster_len,
                                                nullptr, 0u, nullptr, w2_kb_damp, hunt_sp_excl, hunt_sp_len,
                                                hunt_seed_w21, infect_hot_converge_e);
#endif
            if (hq.ok && hq.zone_id < Z && hq.zone_id != mz && hq.expected_enemies > 1e-4f) {
                best_adj = hq.zone_id;
                best_ez = hq.expected_enemies;
            }
        }
#endif
        if (best_adj < Z) {
            const auto* az = graph_->zone(best_adj);
            Cand c{};
            c.intent = INTENT_BLOODLUST_PUSH;
            c.zone_id = best_adj;
            c.pos = Vec3f{az->center[0], az->center[1], az->center[2]};
            c.radius = 48.0f;
            c.pace = 1;
            c.score = 78.0f + 22.0f * (best_ez < 1.5f ? best_ez : 1.5f);
            c.is_active = true;
            push_cand(c);
        }
    }

    // ---- D. Emergence #2: Territorial Holdout Craft (Defensive Archetypes + Room Ambushes + angle_burn) ----
#ifndef BRAIN_MUTANT_THE_MINE_SPOT_OUTLIVES_THE_MINE
    if ((b.prof.equip_mask & kEquipMine) == 0u) b.mine_spot = {};  // clear cached mine spot if mine is gone
#endif
    bool holdout_just_expired = false;
    uint8_t expired_holdout_zone = kNoZone;
    bool holdout_emitted = false;
    bool holdout_rollout_shield = false;
    const bool is_lane_support = respawn_combat && is_tdm_lane_support_arch(b.prof.archetype);
    const bool has_mine_gear =
        (b.prof.equip_mask & (kEquipMine | botutil::kEquipClaymore | botutil::kEquipBetty)) != 0u;
    const bool is_roam_ambush_arch = respawn_combat &&
        (b.prof.archetype == ARCH_LURKER ||
         ((b.prof.archetype == ARCH_DEMOLITIONIST || b.prof.archetype == ARCH_GREMLIN) && has_mine_gear));
    const int holdout_team_cap = (respawn_combat && is_teambased && in.team != kTeamNone)
        ? team_stationary_holdout_cap(in.team)
        : ((bf_obj_on && is_teambased && in.team != kTeamNone)
               ? std::clamp(team_stationary_holdout_cap(in.team), 2, 3)
               : 99);
#ifdef BRAIN_MUTANT_W3_NO_HOLDOUT_TEAM_CAP
    const bool holdout_cap_hit = false;
    (void)holdout_team_cap;
#else
    const bool holdout_cap_hit = ((respawn_combat || bf_obj_on) && is_teambased && in.team != kTeamNone) &&
        (count_team_stationary_holdouts(in.team, bot_ent) >= holdout_team_cap);
#endif

    // Defer non-combat holdout eviction while climbing a ladder so bots finish topping out cleanly.
    bool urgent_obj_for_ladder = false;
    for (uint32_t k = 0u; k < n_cands; ++k) {
        if (cands[k].intent == INTENT_OBJECTIVE && (cands[k].hard_floor || cands[k].urgent_interrupt)) {
            urgent_obj_for_ladder = true;
            break;
        }
    }
#ifdef BRAIN_MUTANT_LADDER_EVICTS_HOLDOUT
    bool defer_ladder_holdout_evict = false;
    (void)urgent_obj_for_ladder;
#else
    const bool defer_ladder_holdout_evict =
        in.on_ladder && !in.has_target && in.visible_enemies == 0 && !urgent_obj_for_ladder &&
        b.holdout_zone < Z && b.last_decision.valid &&
        (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
         b.last_decision.intent == INTENT_HOLDOUT_ROTATE);
#endif

    // Roaming ARCH_LURKER (after opening_goal_zone done) or mine-carrying Demolitionist/Gremlin
    // rolls once per eligible forward multi-door room entry (35% Balanced/PK, 45% Tactical, 15% Blitz,
    // subject to live team holdout cap) for a 16-22 s room ambush before resuming roam.
    if (is_roam_ambush_arch && ctx >= 0) {
        if (b.roam_ambush_active) {
            bool evict_roam_cap = false;
#ifdef BRAIN_MUTANT_W31_TRANSIENT_EVICTS_HOLDOUT
            evict_roam_cap = holdout_cap_hit;
#endif
            if (!defer_ladder_holdout_evict &&
                (b.holdout_zone >= Z || tdm_spawn_excl[b.holdout_zone] != 0u ||
                 is_bored_holdout_zone(b, b.holdout_zone, in.now_ms) || evict_roam_cap)) {
                b.roam_ambush_active = false;
                b.roam_ambush_dur_ms = 0;
            }
        } else {
            if (mz != b.roam_ambush_checked_zone) {
                b.roam_ambush_checked_zone = kNoZone;
            }
            const bool rollout_ready = (b.prof.archetype != ARCH_LURKER) || b.opening_goal_done;
#ifdef BRAIN_MUTANT_W31_ROAM_AMBUSH_EDGE
            const bool room_live_central = true;
#else
            const bool room_live_central = roam_ambush_room_live_and_central(b, in, mz, ctx);
#endif
            if (rollout_ready && !in.has_target && in.visible_enemies == 0 &&
                in.now_ms >= b.roam_ambush_cd_until_ms && !holdout_cap_hit &&
                mz < Z && mz != b.roam_ambush_checked_zone &&
                tdm_spawn_excl[mz] == 0u && !is_bored_holdout_zone(b, mz, in.now_ms) &&
                is_active_tdm_holdout_lane(mz, ctx, /*is_cqc_ambush=*/true) &&
                room_live_central) {
                const auto* mzd = graph_->zone(mz);
                const Vec3f mz_ctr{mzd->center[0], mzd->center[1], mzd->center[2]};
                if (count_team_near_pos(in.team, mz_ctr, 140.0f, mz, true, bot_ent) == 0) {
                    b.roam_ambush_checked_zone = mz;
                    const LobbyChemistry ec = effective_team_chem(in.team);
                    const float p_ambush = (ec == CHEM_TACTICAL_CROSSFIRE) ? 0.45f
                                         : ((ec == CHEM_TURF_WAR_BLITZ) ? 0.15f : 0.35f);
                    if (detail::rand01(b.rng) < p_ambush) {
                        b.roam_ambush_active = true;
                        b.holdout_zone = mz;
                        b.holdout_dwell_since_ms = -1;
                        b.holdout_kills = 0u;
                        b.holdout_revenge_catch_until_ms = 0;
                        b.angle_burn = 0.0f;
                        b.roam_ambush_dur_ms = 16000 + static_cast<int32_t>(detail::rand01(b.rng) * 6000.0f);
                    }
                }
            }
        }
    } else if (b.roam_ambush_active) {
        b.roam_ambush_active = false;
        b.roam_ambush_dur_ms = 0;
    }

    const bool camper_room = respawn_combat && camper_uses_room_mode(b, bot_ent);
    const bool bot_cqc_ambush = tr.is_cqc_ambush || camper_room || b.roam_ambush_active;
    const float eff_camp_bias = b.roam_ambush_active ? std::max(tr.camp_bias, 0.85f) : tr.camp_bias;
    const bool is_dedicated_holdout_arch =
        (b.prof.archetype == ARCH_CAMPER || b.prof.archetype == ARCH_RAT ||
         b.prof.archetype == ARCH_COWARD || b.prof.archetype == ARCH_SNIPER);
    bool already_holding_dedicated = false;
#ifndef BRAIN_MUTANT_W31_TRANSIENT_EVICTS_HOLDOUT
    already_holding_dedicated =
        (b.roam_ambush_active && b.holdout_zone < Z) ||
        (is_dedicated_holdout_arch && b.holdout_zone < Z && b.last_decision.valid &&
         (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
          b.last_decision.intent == INTENT_HOLDOUT_ROTATE));
#else
    (void)is_dedicated_holdout_arch;
#endif
    const bool allow_holdout_mode = !is_infected_hunter && (defer_ladder_holdout_evict || (!(respawn_combat || bf_obj_on)
        ? tr.is_holdout
        : ((!holdout_cap_hit || already_holding_dedicated) &&
           ((tr.is_holdout && b.prof.archetype != ARCH_TEAMPLAYER &&
             (!is_lane_support || tdm_spawn_excl[mz] == 0u)) ||
            b.roam_ambush_active))));

    auto clear_holdout_state = [&](uint8_t old_z, bool mark_bored) noexcept {
        if (mark_bored && old_z < Z) {
            record_bored_holdout_zone(b, old_z, in.now_ms);
        }
        b.holdout_zone = kNoZone;
        b.holdout_dwell_since_ms = -1;
        b.holdout_mine_planted = false;
        b.holdout_mine_zone = kNoZone;
        b.mine_spot = {};
        b.mine_spot_holdout = kNoZone;
        b.mine_near_since_ms = -1;
        b.holdout_kills = 0u;
        b.holdout_revenge_catch_until_ms = 0;
        b.angle_burn = 0.0f;
        b.commit_until_ms = 0;
        if (b.roam_ambush_active) {
            b.roam_ambush_active = false;
            b.roam_ambush_dur_ms = 0;
            b.roam_ambush_cd_until_ms = in.now_ms + 25000;
        }
    };

    // .1b + 3.1c + Pigeon hotfix: Sprint (pace=1) in transit whenever not yet in target zone AND >450 u away
    // (shared by INTENT_HOLDOUT_PRIMARY/ROTATE and INTENT_HIGHGROUND .btc1 vantage candidates!), dropping to
    // careful gun-up (pace=2) <=450 u or inside!
    auto apply_holdout_approach_pace = [&](Cand& c) noexcept {
#ifndef BRAIN_MUTANT_W31B_HOLDOUT_CRAWLS_CROSSMAP
        if (c.pace == 2 && c.zone_id < Z &&
            mz != c.zone_id &&
            detail::dist2d_sq(in.origin, c.pos) > 450.0f * 450.0f) {
            c.pace = 1;
        }
#else
        (void)c;
#endif
    };

    if (allow_holdout_mode && ctx >= 0) {
        // Respawn-combat & Battlefront-objective quiet holdout timeout + Kill #1 15 s revenge-catch / Kill #2 rotate-out!
        if (respawn_combat || bf_obj_on) {
            const bool was_holdout_intent =
                b.last_decision.valid &&
                (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                 b.last_decision.intent == INTENT_HOLDOUT_ROTATE);
            // Kill #2 at holdout_zone OR 15 s post-Kill #1 revenge-catch timeout rotates out of the room!
            if (b.holdout_zone < Z && !in.has_target && !defer_ladder_holdout_evict &&
                (b.holdout_kills >= 2u ||
                 (b.holdout_kills >= 1u && b.holdout_revenge_catch_until_ms > 0 &&
                  in.now_ms >= b.holdout_revenge_catch_until_ms))) {
                expired_holdout_zone = b.holdout_zone;
                holdout_just_expired = true;
                b.opening_goal_done = true;
                b.opening_goal_zone = kNoZone;
                clear_holdout_state(expired_holdout_zone, true);
            }
            const bool at_holdout_post =
                !holdout_just_expired &&
                was_holdout_intent &&
                (b.holdout_zone < Z) &&
                (b.last_decision.target_zone == b.holdout_zone) &&
                (mz == b.holdout_zone) &&
                (in.corridor_arrived || detail::dist2d_sq(in.origin, b.last_decision.goal_pos) <= 96.0f * 96.0f);
            if (at_holdout_post) {
                if (b.holdout_dwell_since_ms < 0) {
                    b.holdout_dwell_since_ms = in.now_ms;
                }
#ifdef BRAIN_MUTANT_T2_HYPE_RESETS_HOLDOUT_CLOCK
                const int32_t combat_clock_ms = b.last_contact_ms;
#else
                const int32_t combat_clock_ms = b.last_personal_combat_ms;
#endif
                const int32_t quiet_since = (combat_clock_ms > b.holdout_dwell_since_ms)
                    ? combat_clock_ms : b.holdout_dwell_since_ms;
                int32_t timeout_ms = (b.roam_ambush_active && b.roam_ambush_dur_ms > 0)
                    ? b.roam_ambush_dur_ms
                    : tdm_holdout_quiet_timeout_ms(b.prof.archetype);
#ifndef BRAIN_MUTANT_W3_NO_LIVE_MINE_PATIENCE
#if defined(BRAIN_MUTANT_W3_C099_MINE_BLEEDS_ROOM)
                const bool live_mine_here = b.mode_ctx.has_live_planted_mine;
#else
                const bool live_mine_here =
                    b.holdout_mine_planted &&
                    (b.holdout_mine_zone == b.holdout_zone) &&
                    b.mode_ctx.has_live_planted_mine;
#endif
                if (live_mine_here && !is_lane_support) {
                    timeout_ms += 14000;
                }
#endif
                if (!in.has_target && !defer_ladder_holdout_evict && (in.now_ms - quiet_since) >= timeout_ms) {
                    expired_holdout_zone = b.holdout_zone;
                    holdout_just_expired = true;
                    b.opening_goal_done = true;
                    b.opening_goal_zone = kNoZone;
#ifdef BRAIN_MUTANT_T2_BORED_USES_BAD_ZONES
                    record_bad_zone(b, expired_holdout_zone, in.now_ms);
#else
                    clear_holdout_state(expired_holdout_zone, true);
#endif
                }
            } else if (!was_holdout_intent && !holdout_just_expired) {
                b.holdout_dwell_since_ms = -1;
            }
        }

        // If roaming ambush just expired, stop emitting holdout so bot resumes roaming immediately!
        if (is_roam_ambush_arch && !b.roam_ambush_active) {
            goto end_holdout_section;
        }

        {
        std::array<uint8_t, 256> tdm_holdout_skip{};
        const uint8_t* hold_skip_ptr = nullptr;
        std::size_t hold_skip_len = 0u;
        uint16_t hold_search_wd = 90u;
        if (respawn_combat || bf_obj_on) {
            build_tdm_holdout_skip_mask(b, ctx, in.now_ms, bot_cqc_ambush, tdm_spawn_excl, tdm_holdout_skip);
            if (bf_obj_on && mode_id_ == botmode::MODE_KOTH) {
                std::array<uint8_t, 256> koth_en_hq_skip{};
                if (build_koth_enemy_hq_range_skip(in.team, koth_en_hq_skip)) {
                    for (uint32_t zi = 0u; zi < Z; ++zi) {
                        if (koth_en_hq_skip[zi] != 0u) tdm_holdout_skip[zi] = 1u;
                    }
                }
            }
            hold_skip_ptr = tdm_holdout_skip.data();
            hold_skip_len = Z;
            hold_search_wd = kTdmHoldoutReachDs;
            if (b.holdout_zone < Z && !defer_ladder_holdout_evict && tdm_holdout_skip[b.holdout_zone] != 0u) {
                clear_holdout_state(b.holdout_zone, false);
            }
        }

        const uint8_t prev_holdout_z = b.holdout_zone;
        // Claim a strong Holdout Zone if none claimed yet (pick_holdout_zone checks.btc1 v2 vantages!)
        VantagePick hold_vp{};
        if (vantages_on && !bot_cqc_ambush) {
            hold_vp = pick_holdout_zone_vantage(bot_ent, b, in, mz, ctx, eff_h, false,
                                                hold_skip_ptr, hold_skip_len,
                                                (respawn_combat || bf_obj_on) ? hold_search_wd : 0u);
            if (hold_vp.ok && hold_vp.zone_id < Z) {
                if (defer_ladder_holdout_evict && b.holdout_zone < Z) {
                    if (hold_vp.zone_id != b.holdout_zone) {
                        const auto same_vp = pick_vantage_post_in_zone(
                            bot_ent, b, in, ctx, b.holdout_zone, kNoZone, eff_h, false);
                        hold_vp = same_vp;
                    }
                } else if (b.holdout_zone >= Z || in.vantage_rotate_now ||
                           !is_vantage_zone_still_safe(b, in, ctx, b.holdout_zone, eff_h)) {
                    b.holdout_zone = hold_vp.zone_id;
                } else if (hold_vp.zone_id != b.holdout_zone) {
                    // Prefer a valid vantage post inside the already-claimed holdout_zone first!
                    const auto same_vp = pick_vantage_post_in_zone(
                        bot_ent, b, in, ctx, b.holdout_zone, kNoZone, eff_h, false);
                    if (same_vp.ok) hold_vp = same_vp;
                    else b.holdout_zone = hold_vp.zone_id;
                }
            }
        }
        if (b.holdout_zone >= Z) {
#ifdef BRAIN_MUTANT_KOTH_HOLDOUT_MZ_FALLBACK
            const bool holdout_no_mz_fallback = respawn_combat;
#else
            const bool holdout_no_mz_fallback = (respawn_combat || bf_obj_on);
#endif
#ifndef BRAIN_MUTANT_RAT_CAMPS_SNIPER_OVERLOOK
            if (bot_cqc_ambush) {
#ifndef BRAIN_MUTANT_W31_HOLDOUT_PICK_EDGE
                if (respawn_combat) {
                    b.holdout_zone = pick_tdm_cqc_ambush_room(
                        bot_ent, b, in, mz, ctx, hold_search_wd, hold_skip_ptr, hold_skip_len);
                } else
#endif
                {
                    const auto cv = belief_->query_cover(bot_ent, mz, hold_search_wd, hold_skip_ptr, hold_skip_len);
                    const bool cv_ok = cv.ok && cv.zone_id < Z && !is_dead_end_perch_zone(cv.zone_id, false, false);
                    b.holdout_zone = cv_ok ? cv.zone_id : (holdout_no_mz_fallback ? kNoZone : mz);
                }
            } else
#endif
            {
                const auto hg = belief_->query_highground(bot_ent, mz, hold_search_wd, hold_skip_ptr, hold_skip_len);
                const bool hg_ok = hg.ok && hg.zone_id < Z && !is_dead_end_perch_zone(hg.zone_id, false, false);
                b.holdout_zone = hg_ok ? hg.zone_id : (holdout_no_mz_fallback ? kNoZone : mz);
            }
        }
        if (!hold_vp.ok && b.holdout_zone < Z && is_dead_end_perch_zone(b.holdout_zone, false, false)) {
#ifdef BRAIN_MUTANT_KOTH_HOLDOUT_MZ_FALLBACK
            b.holdout_zone = respawn_combat ? kNoZone : mz;
#else
            b.holdout_zone = (respawn_combat || bf_obj_on) ? kNoZone : mz;
#endif
        }
        // if holdout_zone switched to a new room, clear old room's mine/kill state!
        if (b.holdout_zone != prev_holdout_z) {
            if (b.holdout_mine_zone != b.holdout_zone) {
                b.holdout_mine_planted = false;
                b.holdout_mine_zone = kNoZone;
            }
            b.mine_near_since_ms = -1;
            b.holdout_kills = 0u;
            b.holdout_revenge_catch_until_ms = 0;
        }
        // Heavy & Marksman brief 5-6 s mid-lane posts ONLY when honest belief/gunfire indicates enemies ahead!
        if (is_lane_support && b.holdout_zone < Z && !defer_ladder_holdout_evict &&
            !has_tdm_lane_enemy_signal(b.holdout_zone, ctx, b, in)) {
            clear_holdout_state(b.holdout_zone, false);
        }

        // .1c: If a bot stalls within <=96 u of its mine spot for >6000 ms (combat/blocked doorway),
        // skip mine setup (no false +14 s live-mine patience!) so it moves straight to its vantage/corner.
        auto check_mine_stall_timeout = [&](const Vec3f& mpt) noexcept -> bool {
            const bool within_96 =
                (detail::dist2d_sq(in.origin, mpt) <= 96.0f * 96.0f) &&
                (std::fabs(in.origin.z - mpt.z) <= 56.0f);
            if (!within_96) {
                b.mine_near_since_ms = -1;
                return false;
            }
            if (b.mine_near_since_ms < 0) {
                b.mine_near_since_ms = in.now_ms;
                return false;
            }
            if ((in.now_ms - b.mine_near_since_ms) > 6000) {
                b.holdout_mine_planted = true;
                b.holdout_mine_zone = kNoZone;
                b.mine_spot = {};
                b.mine_spot_holdout = kNoZone;
                b.mine_walk_active = false;
                b.mine_near_since_ms = -1;
                return true;
            }
            return false;
        };

        // helper: snap holdout look_pt onto adjacent/same-zone heard footsteps (FullReady via P3_TACTICAL_HOLD!)
        auto apply_holdout_ear_snap = [&](Cand& c) noexcept {
#ifndef BRAIN_MUTANT_W3_NO_EAR_DISCIPLINE
            if (in.has_target || in.visible_enemies > 0 || c.vantage_assigned || c.is_mine_walk || c.act_kind == ACT_PLACE_MINE) {
                return;
            }
            bool have_cue = false;
            Vec3f cue_pos{};
            uint8_t cue_z = kNoZone;
            if (in.has_ear_cue && in.now_ms >= in.ear_cue_ms && (in.now_ms - in.ear_cue_ms) <= 3500) {
                have_cue = true;
                cue_pos = in.ear_cue_pos;
                cue_z = (in.ear_cue_zone < Z) ? in.ear_cue_zone : mz;
            } else if (b.ear_inv_active && in.now_ms < b.ear_inv_until_ms) {
                have_cue = true;
                cue_pos = b.ear_inv_pos;
                cue_z = (b.ear_inv_zone < Z) ? b.ear_inv_zone : mz;
            }
            if (!have_cue || cue_z >= Z || !is_same_or_adjacent_zone(b.holdout_zone, cue_z)) return;
            if (detail::dist2d_sq(in.origin, cue_pos) > 900.0f * 900.0f) return;
            if (cue_z == b.holdout_zone) {
                c.has_look = true;
                c.look_pt = Vec3f{cue_pos.x, cue_pos.y, cue_pos.z + 44.0f};
                c.ear_snap_look = true;
            } else {
                const auto exs = graph_->exit_slice(b.holdout_zone);
                bool found_ex = false;
                for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                    if (exs.first[ei].to_zone == cue_z && exs.first[ei].link_kind == botnav::btz::kLinkWalk) {
                        c.has_look = true;
                        c.look_pt = Vec3f{exs.first[ei].center[0], exs.first[ei].center[1], exs.first[ei].center[2] + 50.0f};
                        c.ear_snap_look = true;
                        found_ex = true;
                        break;
                    }
                }
                if (!found_ex) {
                    c.has_look = true;
                    c.look_pt = Vec3f{cue_pos.x, cue_pos.y, cue_pos.z + 44.0f};
                    c.ear_snap_look = true;
                }
            }
#else
            (void)c;
#endif
        };

        // helper: opt-in bots_ambush_prone (0 by default -> NEVER emit stance_pref=2!)
        auto apply_ambush_prone_stance = [&](Cand& c) noexcept {
#ifdef BRAIN_MUTANT_W3_PRONE_LEAKS_WHEN_OFF
            if (!c.vantage_assigned && !c.is_mine_walk && c.act_kind != ACT_PLACE_MINE && c.has_look) {
                c.stance = 2;
            }
#else
            if (ambush_prone_ && !c.vantage_assigned && !c.is_mine_walk && c.act_kind != ACT_PLACE_MINE &&
                c.has_look && detail::dist2d_sq(c.pos, c.look_pt) >= 220.0f * 220.0f) {
                c.stance = 2;
            }
#endif
        };

        if (b.holdout_zone < Z) {
        const auto* hz = graph_->zone(b.holdout_zone);
        const bool revenge_catch_active =
            (b.holdout_kills == 1u && b.holdout_revenge_catch_until_ms > 0 &&
             in.now_ms < b.holdout_revenge_catch_until_ms);
        const bool burn_rotate = ((b.angle_burn >= 40.0f || revenge_catch_active) &&
                                  (b.confidence >= b.base_conf - 10.0f || revenge_catch_active)) &&
            (!respawn_combat ||
             (!holdout_just_expired && !is_bored_holdout_zone(b, b.holdout_zone, in.now_ms) && !is_lane_support));
#ifdef BRAIN_MUTANT_DEFENDER_NEVER_ROTATES
        const bool do_rotate = false;
        (void)burn_rotate;
#else
        const bool do_rotate = burn_rotate;
#endif
        if (do_rotate) {
            // Working the Holdout: rotate off burned primary overlook / shift to opposite corner safe_cov1 on Kill #1!
            // Guard cover_count == 0 (fallback to zone center) & filter non-walk exits!
            const auto ex_slice = graph_->exit_slice(b.holdout_zone);
#ifdef BRAIN_MUTANT_HOLDOUT_NONWALK_OR_ZERO_COVER
            const Vec3f safe_cov0{hz->cover_pos[0][0], hz->cover_pos[0][1], hz->cover_pos[0][2]};
#else
            const Vec3f safe_cov0 = (hz->cover_count > 0u)
                ? Vec3f{hz->cover_pos[0][0], hz->cover_pos[0][1], hz->cover_pos[0][2]}
                : Vec3f{hz->center[0], hz->center[1], hz->center[2]};
#endif
#ifdef BRAIN_MUTANT_W3_NO_KILL1_SAFE_COV1
            const Vec3f safe_cov1 = safe_cov0;
#else
            const Vec3f safe_cov1 = (hz->cover_count > 1u)
                ? Vec3f{hz->cover_pos[1][0], hz->cover_pos[1][1], hz->cover_pos[1][2]}
                : safe_cov0;
#endif
            Vec3f entry_pt = safe_cov0;
            float entry_width = 140.0f;
            pick_holdout_entry_exit(b, ctx, b.holdout_zone, in.now_ms, safe_cov0, entry_pt, entry_width);

            Cand c{};
            c.intent = INTENT_HOLDOUT_ROTATE;
            c.zone_id = b.holdout_zone;
            c.radius = 40.0f;
            c.stance = 1;
            c.pace = 2;
            c.is_active = false;
            c.has_look = true;
            c.look_pt = Vec3f{entry_pt.x, entry_pt.y, entry_pt.z + 50.0f};
            c.score = 72.0f + 16.0f * eff_camp_bias;

            // Pick craft mode: (b) Entry Trap + Cross-Angle if carrying unplanted mine, (c) Early Timing Peek if confident+hungry (non-CQC/unmined), else (a) Opposite-Corner safe_cov1
            if (play_nade_ && has_mine_gear && !(b.holdout_mine_planted && (respawn_combat || revenge_catch_active))) {
                const auto mq = mine_spot(bot_ent, b, true);
                const Vec3f cross_cov = safe_cov1;
                if (mq.ok) {
                    if (respawn_combat || bot_cqc_ambush) {
                        c.score = std::max(c.score, 78.0f + 5.0f * eff_camp_bias) + 12.0f;
                    }
                    const Vec3f mpt{mq.place_pt.x, mq.place_pt.y, mq.place_pt.z};
                    const bool at_mine_spot =
                        (detail::dist2d_sq(in.origin, mpt) <= 72.0f * 72.0f) &&
                        (std::fabs(in.origin.z - mpt.z) <= 48.0f);
                    if (at_mine_spot && !mine_must_wait(b, in)) {
                        // At doorway feet -> deploy claymore/betty and step to cross-angle cover
                        c.pos = cross_cov;
                        c.act_kind = ACT_PLACE_MINE;
                        c.act_pt = mpt;
                        c.act_param = static_cast<int32_t>(detail::yaw_of(mq.face_dir.x, mq.face_dir.y));
                    } else {
                        // Walk to doorway placement point first before deploying!
                        c.pos = mpt;
                        c.radius = 40.0f;
                        c.stance = 0;
                        c.is_mine_walk = true;
                    }
                } else {
                    c.pos = cross_cov;
                }
            } else if (!bot_cqc_ambush && !b.holdout_mine_planted && !revenge_catch_active &&
                       b.confidence >= b.base_conf + 6.0f && eff_h >= b.base_hunger + 5.0f) {
                // (c) Aggressive early timing peek at the entry choke
                c.pos = entry_pt;
                c.stance = 0;
                c.pace = 0;
                c.is_active = true;
            } else {
                // (a) Opposite-corner safe_cov1 revenge-catch + CQC secondary swap hint if tight doorway
                c.pos = safe_cov1;
                c.has_guard = true;
                c.guard_pt = entry_pt;
                // Gun switch-back: with the switch on, a close-range gun in hand stays: a bot with two of
                // them would swap them again and again.
                c.wants_close_gun = entry_width <= 120.0f;
                if (c.wants_close_gun && b.prof.has_cqc_secondary && !in.holding_secondary) {
#ifndef BRAIN_MUTANT_SWAPS_CLOSE_FOR_CLOSE
                    c.close_kept = gun_swap_back_ && (b.prof.holding_secondary || b.prof.holding_close_gun);
#endif
                    if (!c.close_kept) c.act_kind = ACT_SWITCH_SECONDARY;
                }
            }
            apply_holdout_ear_snap(c);
            apply_ambush_prone_stance(c);
            apply_holdout_approach_pace(c);
            push_cand(c);
            holdout_emitted = true;
        } else {
            // Primary holdout overlook / fortified interior room
            // Playtest feel fix: idle-dwell boredom + S&D attacker opening-push spawn
            // suppression + teammate crowd spread (prevents yellow-car spawn crouch pileup!).
            float idle_pen = 0.0f;
            if (!respawn_combat) {
                if (b.last_decision.valid && b.last_decision.intent == INTENT_HOLDOUT_PRIMARY) {
                    if (b.holdout_dwell_since_ms < 0 || in.has_target || (in.now_ms - b.last_contact_ms) < 6000) {
                        b.holdout_dwell_since_ms = in.now_ms;
                    } else if ((in.now_ms - b.holdout_dwell_since_ms) > 12000) {
                        b.angle_burn = detail::clampf(b.angle_burn + 25.0f, 0.0f, 100.0f);
                        idle_pen = 18.0f;
                        b.holdout_dwell_since_ms = in.now_ms;
                    }
                } else {
                    b.holdout_dwell_since_ms = -1;
                }
            }

            const Vec3f ov_pt{hz->overlook[0], hz->overlook[1], hz->overlook[2]};
            const Vec3f safe_cov0 = (hz->cover_count > 0u)
                ? Vec3f{hz->cover_pos[0][0], hz->cover_pos[0][1], hz->cover_pos[0][2]}
                : Vec3f{hz->center[0], hz->center[1], hz->center[2]};
#ifdef BRAIN_MUTANT_RAT_CAMPS_SNIPER_OVERLOOK
            const bool use_cqc_ambush = false;
#else
            const bool use_cqc_ambush = bot_cqc_ambush;
#endif
            const Vec3f hold_anchor = use_cqc_ambush ? safe_cov0 : ov_pt;
#ifdef BRAIN_MUTANT_SPAWN_HIGHGROUND_CROWD_PILEUP
            // Negative mutant: ignores S&D attacker spawn holdout suppression & teammate crowd spread!
            (void)has_team_attack_plant_obj;
            bool suppress_spawn_hold = false;
            int hold_crowd = 0;
#else
            const bool sd_attacker_early =
                ((match_.mode_flags & kModeFlagFiniteLives) != 0u) &&
                has_team_attack_plant_obj &&
                ((in.now_ms - b.spawn_ms) < 15000);
            const bool hold_near_spawn =
                (b.spawn_zone < Z) &&
                (b.holdout_zone == b.spawn_zone || graph_->walk_time_ds(b.spawn_zone, b.holdout_zone) <= 12u);
            const bool suppress_spawn_hold = sd_attacker_early && hold_near_spawn;
            const int hold_crowd = count_team_near_pos(in.team, hold_anchor, 140.0f, b.holdout_zone, true, bot_ent);
#endif
#ifdef BRAIN_MUTANT_W4_VANTAGE_CROWD_CAP_2
            const int hold_crowd_cap = 2;
#else
            const int hold_crowd_cap = 1;
#endif
            if (!suppress_spawn_hold && (hold_crowd < hold_crowd_cap || defer_ladder_holdout_evict) &&
                (hold_vp.ok || !is_dead_end_perch_zone(b.holdout_zone, false, false))) {
                Cand c{};
                c.intent = INTENT_HOLDOUT_PRIMARY;
                c.zone_id = b.holdout_zone;
                c.pos = hold_anchor;
                c.radius = 48.0f;
                c.stance = 1;
                c.pace = 2;
                const float hold_crowd_pen = defer_ladder_holdout_evict ? 0.0f : (45.0f * static_cast<float>(hold_crowd));
                c.score = (56.0f + 20.0f * eff_camp_bias) * detail::clampf(1.0f - 0.35f * h_norm, 0.55f, 1.35f)
                          - idle_pen - hold_crowd_pen
                          - (sky_shadow_ ? sky_pen * hz->sky_exposure : 0.0f);
                if (b.roam_ambush_active && c.score < 76.0f) {
                    c.score = 76.0f;
                }
                c.is_active = false;
                if (use_cqc_ambush) {
                    // CQC Ambush (Rat / Coward / Room-mode Camper / Roaming Lurker & Mine-Trickster):
                    // interior choke cover facing hottest walk exit + prioritized doorway mine setup!
#ifndef BRAIN_MUTANT_W31C_SPAWN_HOLDOUT_HIJACKED
                    // .1c (h-1208-150435-5828): Give dedicated respawn-combat CQC ambush rooms +8.0f parity with
                    // .btc1 vantages so room-mode Camper/Rat/Coward match window Camper/Sniper without touching obj modes!
                    if (respawn_combat && !b.roam_ambush_active) {
                        c.score += 8.0f;
                    }
#endif
                    Vec3f entry_pt = safe_cov0;
                    float entry_w = 140.0f;
                    pick_holdout_entry_exit(b, ctx, b.holdout_zone, in.now_ms, safe_cov0, entry_pt, entry_w);
                    (void)entry_w;
                    c.has_look = true;
                    c.look_pt = Vec3f{entry_pt.x, entry_pt.y, entry_pt.z + 50.0f};
                    c.has_guard = true;
                    c.guard_pt = entry_pt;
                    if (play_nade_ && has_mine_gear && !b.holdout_mine_planted) {
                        const auto mq = mine_spot(bot_ent, b, false);
                        if (mq.ok) {
                            const Vec3f mpt{mq.place_pt.x, mq.place_pt.y, mq.place_pt.z};
                            if (!check_mine_stall_timeout(mpt)) {
#ifdef BRAIN_MUTANT_W31C_MINE_WALK_FROM_SPAWN
                                const bool near_mine_room = true;
#else
                                // .1c: Only detour to mine doorway once near/in the room (<=450 u or inside)
                                // and out of live sightline, so bots sprint straight to their room from spawn!
                                const bool near_mine_room =
                                    (mz == b.holdout_zone || detail::dist2d_sq(in.origin, mpt) <= 450.0f * 450.0f) &&
                                    !in.has_target;
#endif
                                if (near_mine_room) {
                                    // boost mine-setup walk score (~78-83, +12 pre-plant = 90-95) so mine lands first!
                                    c.score = std::max(c.score, 78.0f + 5.0f * eff_camp_bias) + 12.0f;
                                    c.has_guard = false;  // the mine first, then the spot
                                    const bool at_mine_spot =
                                        (detail::dist2d_sq(in.origin, mpt) <= 72.0f * 72.0f) &&
                                        (std::fabs(in.origin.z - mpt.z) <= 48.0f);
                                    if (at_mine_spot && !mine_must_wait(b, in)) {
                                        c.pos = safe_cov0;
                                        c.act_kind = ACT_PLACE_MINE;
                                        c.act_pt = mpt;
                                        c.act_param = static_cast<int32_t>(detail::yaw_of(mq.face_dir.x, mq.face_dir.y));
                                    } else {
                                        c.pos = mpt;
                                        c.radius = 40.0f;
                                        c.stance = 0;
                                        c.is_mine_walk = true;
                                    }
                                }
                            }
                        }
                    }
                } else {
                    if (vantages_on && hold_vp.ok && hold_vp.zone_id == b.holdout_zone) {
                        // /4: execute holdout window/ledge through TacticalPosManager!
                        c.pos = hold_vp.stand_pos;
                        c.radius = kVantageGoalRadiusU;
                        c.stance = hold_vp.crouch_shoot ? 1 : 0;
                        c.pace = 2;
                        c.score += 8.0f;
                        c.has_look = true;
                        c.look_pt = hold_vp.look_pt;
                        c.vantage_assigned = true;
                        c.vantage_post_idx = hold_vp.post_idx;
                        int32_t vcap = (is_lane_support && hold_vp.hold_cap_ms > kTdmLaneSupportMaxMs)
                            ? kTdmLaneSupportMaxMs : hold_vp.hold_cap_ms;
                        if (b.holdout_mine_planted && b.holdout_mine_zone == b.holdout_zone &&
                            b.mode_ctx.has_live_planted_mine && !is_lane_support &&
                            vcap > kVantageSkyPerchCapMs) {
                            vcap += 14000;
                        }
                        c.vantage_hold_cap_ms = vcap;
                    } else {
                        Vec3f watch_pt{};
                        if (pick_watched_lane(b, ctx, b.holdout_zone, in.now_ms, watch_pt)) {
                            c.has_look = true;
                            c.look_pt = Vec3f{watch_pt.x, watch_pt.y, watch_pt.z + 50.0f};
                            if (hold_line_) {
                                c.has_guard = true;
                                c.guard_pt = watch_pt;
                            }
                        }
                    }
                    // Tactical Utility v2.0 Helper 3: pick_holdout_gear() unlocks backdoor Claymores/Betties for
                    // Snipers/Campers/Marksmen/Heavies/Unc + tucked TI, covered Radar, decoy/obj Scrambler, enemy TI smash!
                    // Infected zombies hold TI until wd <= 45 ds from honest E >= 0.40 survivor hotspot!
                    const bool inf_ti_hold_here =
                        (mode_id_ == botmode::MODE_INFECT && b.mode_ctx.is_infected &&
                         infect_hotspot_z < Z &&
                         graph_->walk_time_ds(mz, infect_hotspot_z) > 45u);
                    if (!b.holdout_mine_planted && has_mine_gear && b.mine_spot.ok) {
                        const Vec3f stalled_mpt{b.mine_spot.place_pt.x, b.mine_spot.place_pt.y, b.mine_spot.place_pt.z};
                        (void)check_mine_stall_timeout(stalled_mpt);
                    }
                    if (tactical_utility_ && play_nade_ && botutil::utility_mode_allowed(static_cast<botutil::ModeId>(mode_id_)) &&
                        !b.holdout_mine_planted && !in.in_hands_busy) {
                        botutil::HoldoutGearInput hgi{};
                        hgi.enabled = true;
                        hgi.mode = static_cast<botutil::ModeId>(mode_id_);
                        hgi.equip_mask = inf_ti_hold_here ? (b.prof.equip_mask & ~kEquipTi) : b.prof.equip_mask;
                        hgi.archetype_id = static_cast<uint8_t>(b.prof.archetype);
                        hgi.skill = to_util_skill(bsp);
                        hgi.enemy_visible = in.has_target || (in.visible_enemies > 0);
                        hgi.in_hard_cover = b.util_ctx.in_hard_cover || (hz->cover_count > 0u);
                        hgi.enemy_ti_spotted = b.util_ctx.enemy_ti_spotted;
                        hgi.enemy_ti_safe_ambush = b.util_ctx.enemy_ti_safe_ambush;
                        const auto mq_back = mine_spot(bot_ent, b, false);
                        const Vec3f mpt_back = mq_back.ok
                            ? Vec3f{mq_back.place_pt.x, mq_back.place_pt.y, mq_back.place_pt.z}
                            : Vec3f{hz->center[0], hz->center[1], hz->center[2]};
                        const bool back_stalled = mq_back.ok && check_mine_stall_timeout(mpt_back);
#ifdef BRAIN_MUTANT_W31C_MINE_WALK_FROM_SPAWN
                        hgi.at_backdoor_choke = mq_back.ok || (mz == b.holdout_zone);
                        (void)back_stalled;
#else
                        // .1c: Only trigger HOLD_BACKDOOR_MINE once actually near/in the holdout room
                        // (<=450 u of mpt or mz==holdout_zone, and no live target) so Snipers/Campers keep
                        // c.vantage_assigned=true during transit from spawn!
                        hgi.at_backdoor_choke =
                            !back_stalled && !in.has_target &&
                            (mz == b.holdout_zone ||
                             (mq_back.ok && detail::dist2d_sq(in.origin, mpt_back) <= 450.0f * 450.0f));
#endif
                        hgi.in_spawn_zone = (b.spawn_zone == mz);
                        hgi.one_zone_back_from_fight = (b.spawn_zone != mz) && (hz->cover_count > 0u);
                        hgi.in_enemy_sightline = in.has_target;
                        hgi.near_contested_flank = (ctx >= 0 && belief_->expected_enemies(ctx, b.holdout_zone) >= 0.15f);
                        hgi.is_stealth_camper_spot = (b.prof.archetype == ARCH_CAMPER || b.prof.archetype == ARCH_SNIPER ||
                                                      b.prof.archetype == ARCH_RAT || b.prof.archetype == ARCH_LURKER);
                        const auto hgo = botutil::pick_holdout_gear(hgi);
                        b.last_holdout_util = hgo;
                        if (hgo.action == botutil::HOLD_BACKDOOR_MINE) {
                            if (mq_back.ok) {
                                c.score = std::max(c.score, 78.0f + 5.0f * eff_camp_bias) + 12.0f;
                                const Vec3f mpt{mq_back.place_pt.x, mq_back.place_pt.y, mq_back.place_pt.z};
                                const bool at_m = (detail::dist2d_sq(in.origin, mpt) <= 72.0f * 72.0f) &&
                                                  (std::fabs(in.origin.z - mpt.z) <= 48.0f);
                                if (at_m && !mine_must_wait(b, in)) {
                                    c.act_kind = ACT_PLACE_MINE;
                                    c.act_pt = mpt;
                                    c.act_param = static_cast<int32_t>(detail::yaw_of(mq_back.face_dir.x, mq_back.face_dir.y));
                                } else {
                                    c.pos = mpt;
                                    c.radius = 40.0f;
                                    c.stance = 0;
                                    c.is_mine_walk = true;
#ifndef BRAIN_MUTANT_W31_MINE_WALK_LEAKS_VANTAGE
                                    // Never start window VantageHoldState while walking to doorway mine!
                                    c.vantage_assigned = false;
                                    c.vantage_post_idx = 0u;
                                    c.vantage_hold_cap_ms = 0;
#endif
                                }
                            }
                        } else if (hgo.action == botutil::HOLD_TUCKED_TI || hgo.action == botutil::HOLD_COVERED_RADAR ||
                                   hgo.action == botutil::HOLD_OBJ_OR_DECOY_SCRAM) {
                            c.act_kind = ACT_PLACE_MINE;
                            c.act_pt = in.origin;
                            c.act_param = 0;
                        }
                    }
                }
                // Apply walk/hold commitment protection ONLY once already
                // committed to an active holdout/vantage walk or arrived (or active roam_ambush) — NEVER on fresh
                // uncommitted entry (so camp_bias & hunger govern entry and Heavy/Marksman vantages don't outscore CQC rooms!).
#ifndef BRAIN_MUTANT_W31_HOLDOUT_LOW_SCORE
                {
                    const bool committed_holdout_walk_or_hold =
                        respawn_combat &&
                        (b.roam_ambush_active ||
                         (b.last_decision.valid &&
                          (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                           b.last_decision.intent == INTENT_HOLDOUT_ROTATE) &&
                          b.last_decision.target_zone == c.zone_id));
                    if (committed_holdout_walk_or_hold && hold_crowd == 0 && idle_pen <= 0.0f && sky_pen <= 0.0f &&
                        c.score < 76.0f) {
                        c.score = 76.0f;
                    }
                }
#endif
                apply_holdout_ear_snap(c);
                apply_ambush_prone_stance(c);
                apply_holdout_approach_pace(c);
                push_cand(c);
                holdout_emitted = true;
#ifndef BRAIN_MUTANT_W31C_SPAWN_HOLDOUT_HIJACKED
                holdout_rollout_shield = !is_lane_support && !b.opp_window_active && !b.roam_ambush_active;
#endif
            }
        }
        }  // if (b.holdout_zone < Z)
        }
    end_holdout_section:;
    } else if (!is_infected_hunter && (is_opening_spread_mode() || bf_obj_on) && vantages_on && ctx >= 0 && !holdout_cap_hit &&
               b.last_gun_oic.posture == botmode::POSTURE_NONE) {
        // .4: Brief 4.5 s opportunistic window peeks for Rifleman / Team Player / Sweat / Pointman
        // (Quickscoper stays mobile!). Uses the exact same personal-combat quiet timeout into bored_holdout_zones (28 s),
        // extending naturally while actively shooting enemies outside!
        const bool opp_arch =
#ifdef BRAIN_MUTANT_REV35_QUICKSCOPER_PEEKS
            is_tdm_opportunistic_peeker(b.prof.archetype) || b.prof.archetype == ARCH_QUICKSCOPER;
#else
            is_tdm_opportunistic_peeker(b.prof.archetype);
#endif
        if (opp_arch) {
            const bool was_opp_hold = b.opp_window_active && b.last_decision.valid &&
                b.last_decision.intent == INTENT_HOLDOUT_PRIMARY;
            const bool at_opp_post = was_opp_hold && (b.holdout_zone < Z) &&
                (b.last_decision.target_zone == b.holdout_zone) && (mz == b.holdout_zone) &&
                (in.corridor_arrived || detail::dist2d_sq(in.origin, b.last_decision.goal_pos) <= 96.0f * 96.0f);
            if (at_opp_post) {
                if (b.holdout_dwell_since_ms < 0) b.holdout_dwell_since_ms = in.now_ms;
                const int32_t quiet_since = (b.last_personal_combat_ms > b.holdout_dwell_since_ms)
                    ? b.last_personal_combat_ms : b.holdout_dwell_since_ms;
                if (!in.has_target && (in.now_ms - quiet_since) >= kTdmOpportunisticWindowMs) {
                    expired_holdout_zone = b.holdout_zone;
                    holdout_just_expired = true;
                    record_bored_holdout_zone(b, expired_holdout_zone, in.now_ms);
                    b.holdout_zone = kNoZone;
                    b.holdout_dwell_since_ms = -1;
                    b.opp_window_active = false;
                    b.commit_until_ms = 0;
                }
            } else if (!was_opp_hold) {
                b.holdout_dwell_since_ms = -1;
            }

            if (was_opp_hold || (!in.has_target && in.visible_enemies == 0)) {
                std::array<uint8_t, 256> opp_skip{};
                build_tdm_holdout_skip_mask(b, ctx, in.now_ms, false, tdm_spawn_excl, opp_skip);
                VantagePick opp_vp{};
                bool opp_premier = false;
                if (pick_tdm_opportunistic_window(bot_ent, b, in, mz, ctx, opp_skip, opp_vp, opp_premier)) {
                    if (b.holdout_zone != opp_vp.zone_id) {
                        b.holdout_zone = opp_vp.zone_id;
                        b.holdout_dwell_since_ms = -1;
                    }
                    Cand c{};
                    c.intent = INTENT_HOLDOUT_PRIMARY;
                    c.zone_id = opp_vp.zone_id;
                    c.pos = opp_vp.stand_pos;
                    c.radius = kVantageGoalRadiusU;
                    c.stance = opp_vp.crouch_shoot ? 1 : 0;
                    c.pace = 2;
                    c.score = opp_premier ? 84.0f : 75.0f;
#ifndef BRAIN_MUTANT_W31_HOLDOUT_LOW_SCORE
                    if (was_opp_hold && b.last_decision.target_zone == opp_vp.zone_id && c.score < 76.0f) {
                        c.score = 76.0f;
                    }
#endif
                    c.is_active = false;
                    c.has_look = true;
                    c.look_pt = opp_vp.look_pt;
                    c.vantage_assigned = true;
                    c.vantage_post_idx = opp_vp.post_idx;
                    c.vantage_hold_cap_ms = kTdmOpportunisticWindowMs;
                    c.is_opp_window = true;
#ifndef BRAIN_MUTANT_W31B_HOLDOUT_CRAWLS_CROSSMAP
                    if (mz != c.zone_id &&
                        detail::dist2d_sq(in.origin, c.pos) > 450.0f * 450.0f) {
                        c.pace = 1;
                    }
#endif
                    push_cand(c);
                }
            }
        }
    }

    // [2.4] Its wait, on the way or there. A walk that takes too long ends it.
    const bool breach_waiting = breach_wait_ && b.breach_target_zone < Z && b.breach_stage_zone < Z &&
                                b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_STAGE;
    const bool breach_walk_over = breach_waiting && !b.breach_arrived && in.now_ms > b.breach_walk_by_ms;
    // Active committed breach push (stays sticky until arrival, bad path, window end, or cool-off).
    const bool breach_pushing = b.breach_target_zone < Z && b.breach_stage_zone < Z &&
                                b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_PUSH &&
                                !in.corridor_arrived && !in.corridor_bad_path && in.now_ms < b.commit_until_ms;

    // Wave B: Active camper step-aside / vacate candidate (lets a stalled teammate pass cleanly;
    // hard-exempt on Infected survivor fortresses and active objective holds).
    if (in.now_ms < b.vacate_until_ms && b.vacate_zone < Z && !in.has_target && !is_camper_vacate_exempt(b, mz)) {
        if (detail::dist2d_sq(in.origin, b.vacate_pos) <= 64.0f * 64.0f) {
            b.vacate_until_ms = in.now_ms;
        } else {
            Cand c{};
            c.intent = INTENT_BELIEF_HUNT;
            c.zone_id = b.vacate_zone;
            c.pos = b.vacate_pos;
            c.radius = 48.0f;
            c.stance = 0;
            c.pace = 1;
            c.score = 92.0f;
            c.is_active = true;
            push_cand(c);
        }
    }

    const bool is_tdm = (mode_id_ == botmode::MODE_WAR);
    const int tdm_cap = is_tdm ? tdm_hunt_cap(in.team) : 3;

    // ---- E. Emergence #3: Zone Meatgrinder / Hot-Corner Team Push + Sniper Overwatch ----
    // Wave B W5: Disabled in TDM (MODE_WAR) to eliminate team bunker/meatgrinder dogpiles;
    // kept intact for objective modes (S&D/Dom/HQ/Demo/CTF).
    {
        const bool is_sniper = (b.prof.archetype == ARCH_SNIPER);
#ifdef BRAIN_MUTANT_W5_TDM_ALLOWS_BREACH
        const bool allow_mode_breach = true;
#else
        const bool allow_mode_breach = !is_tdm && !is_infected_hunter;
#endif
        if (allow_mode_breach && is_teambased && tctx >= 0 && ctx >= 0 &&
            (is_sniper || tr.is_breacher || eff_h >= 42.0f || (breach_waiting && b.breach_arrived) || breach_pushing)) {
            const bool is_finite = (match_.mode_flags & kModeFlagFiniteLives) != 0u;
            const float meat_bar = is_finite ? 1.2f : 1.6f;
            uint8_t hot_meat_z = kNoZone;
            uint8_t kept_stage = kNoZone;
#ifndef BRAIN_MUTANT_GOAL_FLIPS_DROPS_PUSH_TARGET
            const bool keep_push_target =
                breach_pushing && ctx < 2 &&
                graph_->walk_time_ds(mz, b.breach_target_zone) <= 65u &&
                meat_warm(ctx, b.breach_target_zone);
#else
            const bool keep_push_target = false;
#endif
            if (keep_push_target) {
                // Keep committed breach_target_zone & latched stage_z while warm and reachable.
                hot_meat_z = b.breach_target_zone;
                kept_stage = b.breach_stage_zone;
            } else if (breach_waiting && !breach_walk_over && ctx < 2 && meat_danger(ctx, b.breach_target_zone, meat_bar)) {
                // [2.4] The same target and waiting area, while the target is still dangerous
                hot_meat_z = b.breach_target_zone;
                kept_stage = b.breach_stage_zone;
            } else if (ctx < 2 && top_meat_zone_[ctx] < Z &&
                graph_->walk_time_ds(mz, top_meat_zone_[ctx]) <= 65u) {
                hot_meat_z = top_meat_zone_[ctx];
            } else if (ctx < 2) {
                // Fallback scan using consistent meat_bar OR live enemy + Active Killbox!
                float best_sc = 0.0f;
                for (uint32_t z = 0; z < Z; ++z) {
                    const uint8_t zu = static_cast<uint8_t>(z);
                    if (graph_->walk_time_ds(mz, zu) > 65u) continue;
                    const float dh = belief_->killbox_at(ctx, zu);
                    const float ez = belief_->expected_enemies(ctx, zu);
                    if (dh >= meat_bar || (ez >= 0.45f && dh >= 0.6f)) {
                        const float sc = dh + 0.8f * ez;
                        if (sc > best_sc) {
                            best_sc = sc;
                            hot_meat_z = zu;
                        }
                    }
                }
            }
            if (hot_meat_z < Z) {
                const float fun_breach_boost = (!is_finite && mz != hot_meat_z) ? 6.0f : 0.0f;
                // Find safe adjacent staging zone S (killbox_at < 1.2, closest walkable to bot)
                uint8_t stage_z = kept_stage;
                uint16_t best_wd = kWalkUnreachable;
                const auto ex_slice = graph_->exit_slice(hot_meat_z);
                for (std::size_t ei = 0; ei < ex_slice.second && kept_stage >= Z; ++ei) {
                    const uint8_t az = ex_slice.first[ei].to_zone;
                    if (az >= Z || belief_->killbox_at(ctx, az) >= 1.2f) continue;
                    const uint16_t wd = graph_->walk_time_ds(mz, az);
                    if (wd < best_wd) {
                        best_wd = wd;
                        stage_z = az;
                    }
                }
                if (stage_z < Z) {
                    const bool non_sniper_partner = has_non_sniper_breach_partner(bot_ent, in.team, hot_meat_z, stage_z);
                    const bool partner_ready = is_sniper
                        ? non_sniper_partner
                        : has_breach_partner(bot_ent, in.team, hot_meat_z, stage_z);

                    if (is_sniper) {
                        // Snipers NEVER stage solo and NEVER walk into hot_meat_z:
                        // join ONLY as back-line Overwatch Support in stage_z when a non-sniper teammate breaches!
                        if (non_sniper_partner || keep_push_target) {
                            const auto* target_zd = graph_->zone(hot_meat_z);
                            const auto* szd = graph_->zone(stage_z);
                            const Vec3f hot_center{target_zd->center[0], target_zd->center[1], target_zd->center[2]};
                            Cand c{};
                            c.intent = INTENT_BREACH_PUSH;
                            c.zone_id = stage_z;
                            c.pos = (szd->cover_count > 0u)
                                ? Vec3f{szd->cover_pos[0][0], szd->cover_pos[0][1], szd->cover_pos[0][2]}
                                : Vec3f{szd->center[0], szd->center[1], szd->center[2]};
                            c.radius = 40.0f;
                            c.stance = 1;
                            c.pace = 2;
                            c.score = 88.0f + fun_breach_boost + ct.breach_score_nudge;
                            c.is_active = false;
                            c.has_look = true;
                            c.look_pt = Vec3f{hot_center.x, hot_center.y, hot_center.z + 50.0f};
                            c.breach_hot_z = hot_meat_z;
                            c.breach_stage_z = stage_z;
                            c.breach_role = 2u;  // sniper overwatch
                            if ((b.prof.equip_mask & kEquipFlashStun) != 0u) {
                                c.act_kind = ACT_THROW_TACTICAL;
                                c.act_pt = hot_center;
                                c.act_param = 0;
                            } else if ((b.prof.equip_mask & kEquipSmoke) != 0u) {
                                c.act_kind = ACT_THROW_TACTICAL;
                                c.act_pt = hot_center;
                                c.act_param = 1;
                            }
                            push_cand(c);
                        }
                    } else if (partner_ready || (b.breach_target_zone == hot_meat_z && in.now_ms >= b.breach_until_ms &&
                                                 breach_time_counts(b))) {
                        // Synchronized multi-height team push: utility into hot corner, gun UP (pace=2), latched roles!
                        const auto* target_zd = graph_->zone(hot_meat_z);
                        const auto* szd = graph_->zone(stage_z);
                        const Vec3f hot_center{target_zd->center[0], target_zd->center[1], target_zd->center[2]};
                        // Latch breach_role while active on same hot_meat_z so a lower-slot death doesn't flip Entry B mid-commit!
                        const bool keep_latched_role =
                            b.last_decision.valid &&
                            b.last_decision.intent == INTENT_BREACH_PUSH &&
                            b.breach_target_zone == hot_meat_z;
                        uint8_t role = 0u;
                        if (keep_latched_role) {
                            role = b.breach_role;
                        } else if (partner_ready) {
                            if (buddy_active_flag()) {
#ifdef BRAIN_MUTANT_BUDDY_BREACH_SLOT_ORDER
                                const int partner_rank = count_lower_breach_partners(bot_ent, in.team, hot_meat_z, stage_z);
                                role = ((partner_rank & 1) == 1) ? 1u : 0u;
#else
                                role = compute_buddy_breach_role(bot_ent, in.team, hot_meat_z, stage_z);
#endif
                            } else {
                                const int partner_rank = count_lower_breach_partners(bot_ent, in.team, hot_meat_z, stage_z);
                                role = ((partner_rank & 1) == 1) ? 1u : 0u;
                            }
                        }
                        const bool is_support_role = (role == 1u);

                        Cand c{};
                        c.intent = INTENT_BREACH_PUSH;
                        c.zone_id = hot_meat_z;
                        c.pos = hot_center;
                        c.radius = 48.0f;
                        c.stance = 0;
                        c.pace = 2;  // careful walk, gun UP & pre-ADS ready (NEVER blind sprint!)
                        c.score = 84.0f + 10.0f * (partner_ready ? 1.0f : 0.2f) + fun_breach_boost + ct.breach_score_nudge;
                        c.is_active = true;
                        c.breach_hot_z = hot_meat_z;
                        c.breach_stage_z = stage_z;
                        c.breach_role = role;

                        if (is_support_role) {
                            // Entry bot B: crouching push OR cover/railing overwatch from stage_z while Entry A swings!
                            c.stance = 1;
                            if (szd->cover_count > 0u) {
                                c.zone_id = stage_z;
                                c.pos = Vec3f{szd->cover_pos[0][0], szd->cover_pos[0][1], szd->cover_pos[0][2]};
                                c.radius = 40.0f;
                                c.has_look = true;
                                c.look_pt = Vec3f{hot_center.x, hot_center.y, hot_center.z + 50.0f};
                            }
                        }

                        if ((b.prof.equip_mask & kEquipFlashStun) != 0u) {
                            c.act_kind = ACT_THROW_TACTICAL;
                            c.act_pt = hot_center;
                            c.act_param = 0;
                        } else if ((b.prof.equip_mask & kEquipSmoke) != 0u) {
                            c.act_kind = ACT_THROW_TACTICAL;
                            c.act_pt = hot_center;
                            c.act_param = 1;
                        } else if ((b.prof.equip_mask & kEquipFrag) != 0u) {
                            c.act_kind = ACT_THROW_FRAG;
                            c.act_pt = hot_center;
                        }
                        push_cand(c);
                    } else if (!(breach_walk_over && hot_meat_z == b.breach_target_zone)) {
#ifndef BRAIN_MUTANT_SD_1V1_WAITS_FOR_PARTNER
                        const bool is_finite_lives = (match_.mode_flags & kModeFlagFiniteLives) != 0u;
                        const bool can_stage_partner = !is_finite_lives || has_living_teammate(bot_ent, in.team, in.alive);
#else
                        const bool can_stage_partner = true;
#endif
                        if (can_stage_partner) {
                            // 5 s in safe adjacent zone waiting for a partner.
                            // Do NOT mutate b.breach_target_zone until INTENT_BREACH_STAGE wins!
                            const auto* szd = graph_->zone(stage_z);
                            const bool ally_near = has_nearby_ally(bot_ent, in.team, stage_z, 45u);
                            Cand c{};
                            c.intent = INTENT_BREACH_STAGE;
                            c.zone_id = stage_z;
                            c.pos = Vec3f{szd->center[0], szd->center[1], szd->center[2]};
                            c.radius = 56.0f;
                            c.stance = 1;
                            c.pace = 2;
                            c.score = (ally_near ? 75.0f : 68.0f) + 8.0f * h_norm + fun_breach_boost + ct.breach_score_nudge;
                            c.is_active = true;
                            c.breach_hot_z = hot_meat_z;
                            c.breach_stage_z = stage_z;
                            push_cand(c);
                        }
                    }
                }
            }
        }
    }

    // ---- F. Emergence #4: Spatial Nemesis Hunt (Hotheads Reading slot_prob_at) ----
    // Component 5: gated on opening_goal_done & shared 60 s per-bot revenge_cooldown_until_ms!
    if (nem_seek && ctx >= 0 && rollout_allows_revenge && revenge_cd_ok) {
        uint8_t best_nz = kNoZone;
        float best_np = 0.08f;
        float max_np = 0.0f;
        for (uint32_t z = 0; z < Z; ++z) {
#ifdef BRAIN_MUTANT_CHEAT_TRUE_POS_NEMESIS
            const float p = (in.mutant_cheat_nemesis_zone == static_cast<uint8_t>(z)) ? 1.0f : 0.0f;
#else
            const float p = belief_->slot_prob_at(ctx, nem_ent, static_cast<uint8_t>(z));
#endif
            if (graph_->walk_time_ds(mz, static_cast<uint8_t>(z)) != kWalkUnreachable) {
                if (p > max_np) max_np = p;
                if (p > best_np) {
                    best_np = p;
                    best_nz = static_cast<uint8_t>(z);
                }
            }
        }
        const bool grudge_defers_to_ks = ks_active && nem_ent == b.killer_spot.killer_ent &&
                                         best_nz == b.killer_spot.killer_zone;
        if (best_nz < Z && !grudge_defers_to_ks) {
            float nem_crowd_pen = 0.0f;
            bool nem_skip_crowd = false;
#ifndef BRAIN_MUTANT_W5_TDM_UNCAPPED_EAR_NEMESIS
            if (is_tdm && is_teambased) {
                const uint16_t my_nwd = graph_->walk_time_ds(mz, best_nz);
                const int nem_nearer = count_team_hunt_cluster(in.team, best_nz, kTdmHuntClusterDs, bot_ent, my_nwd, true);
                if (nem_nearer >= tdm_cap + 1) {
                    nem_skip_crowd = true;
                } else if (nem_nearer >= tdm_cap) {
                    nem_crowd_pen = 26.0f * static_cast<float>(nem_nearer - tdm_cap + 1);
                }
            }
#endif
            if (!nem_skip_crowd) {
                const auto* nzd = graph_->zone(best_nz);
                Cand c{};
                c.intent = INTENT_NEMESIS_HUNT;
                c.zone_id = best_nz;
                c.pos = Vec3f{nzd->center[0], nzd->center[1], nzd->center[2]};
                c.radius = 56.0f;
                c.pace = 1;
                c.hunt_ent = nem_ent;
                c.score = 64.0f + 36.0f * best_np + 0.15f * nem_grudge - nem_crowd_pen;
                c.is_active = true;
                // Living Bots D1 Tier 2 (>=75 grudge): opportunistic tactical/frag flush toward believed nemesis zone
                // when occluded (<= 35 ds away; zero suicide knife-charges!).
                if (living_on && nem_tier >= 2u && !in.has_target && !in.in_hands_busy &&
                    best_np >= 0.25f && best_nz != mz && graph_->walk_time_ds(mz, best_nz) <= 35u) {
                    if ((b.prof.equip_mask & kEquipFlashStun) != 0u) {
                        c.act_kind = ACT_THROW_TACTICAL;
                        c.act_pt = c.pos;
                        c.act_param = 0;
                    } else if ((b.prof.equip_mask & kEquipFrag) != 0u && tr.camp_bias < 0.7f) {
                        c.act_kind = ACT_THROW_FRAG;
                        c.act_pt = c.pos;
                    }
                }
                push_cand(c);
            }
        }
#ifndef BRAIN_MUTANT_HUNT_NO_RELATIVE_COMMIT
        // Preserve committed nemesis zone across minor belief jitter while dropping immediately on fresh sightings.
        if (in.now_ms < b.commit_until_ms && !in.corridor_arrived && !in.corridor_bad_path &&
            b.last_decision.valid && b.last_decision.intent == INTENT_NEMESIS_HUNT &&
            b.committed_hunt_ent == nem_ent &&
            b.last_decision.target_zone < Z && b.last_decision.target_zone != mz) {
            const uint8_t prev_z = b.last_decision.target_zone;
            bool dup = false;
            for (uint32_t ck = 0u; ck < n_cands; ++ck) {
                if (cands[ck].intent == INTENT_NEMESIS_HUNT && cands[ck].zone_id == prev_z) {
                    dup = true;
                    break;
                }
            }
            if (!dup && !is_bad_zone(b, prev_z, in.now_ms) &&
                graph_->walk_time_ds(mz, prev_z) != kWalkUnreachable) {
#ifdef BRAIN_MUTANT_CHEAT_TRUE_POS_NEMESIS
                const float prev_p = (in.mutant_cheat_nemesis_zone == prev_z) ? 1.0f : 0.0f;
#else
                const float prev_p = belief_->slot_prob_at(ctx, nem_ent, prev_z);
#endif
                if (prev_p >= 0.06f && prev_p >= 0.35f * max_np && (max_np - prev_p) < 0.35f) {
                    float prev_crowd_pen = 0.0f;
                    bool prev_skip_crowd = false;
#ifndef BRAIN_MUTANT_W5_TDM_UNCAPPED_EAR_NEMESIS
                    if (is_tdm && is_teambased) {
                        const uint16_t my_pwd = graph_->walk_time_ds(mz, prev_z);
                        const int prev_nearer = count_team_hunt_cluster(in.team, prev_z, kTdmHuntClusterDs, bot_ent, my_pwd, true);
                        if (prev_nearer >= tdm_cap + 1) {
                            prev_skip_crowd = true;
                        } else if (prev_nearer >= tdm_cap) {
                            prev_crowd_pen = 26.0f * static_cast<float>(prev_nearer - tdm_cap + 1);
                        }
                    }
#endif
                    if (!prev_skip_crowd) {
                        const auto* pzd = graph_->zone(prev_z);
                        Cand pc{};
                        pc.intent = INTENT_NEMESIS_HUNT;
                        pc.zone_id = prev_z;
                        pc.pos = Vec3f{pzd->center[0], pzd->center[1], pzd->center[2]};
                        pc.radius = 56.0f;
                        pc.pace = 1;
                        pc.hunt_ent = nem_ent;
                        pc.score = 64.0f + 36.0f * prev_p + 0.15f * nem_grudge - prev_crowd_pen;
                        pc.is_active = true;
                        push_cand(pc);
                    }
                }
            }
        }
#else
        (void)max_np;
#endif
    }

    // ---- F2. Living Bots: Hunt-the-Streaker (Strictly Belief-Only, >0.08 floor, below objectives/retreat) ----
    if (streaker_ent >= 0 && streaker_ent < static_cast<int>(kMaxBots) && ctx >= 0 &&
        streaker_ent != nem_ent) {
        uint8_t best_sz = kNoZone;
        float best_sp = 0.08f;
        float max_sp = 0.0f;
#ifdef BRAIN_MUTANT_STREAKER_HUNT_CHEATS
        // Negative mutant: cheats by reading true streaker my_zone even when Belief slot_prob_at == 0!
        const uint8_t cheat_sz = bots_[static_cast<std::size_t>(streaker_ent)].my_zone;
        if (cheat_sz < Z && graph_->walk_time_ds(mz, cheat_sz) != kWalkUnreachable) {
            best_sz = cheat_sz;
            best_sp = 1.0f;
            max_sp = 1.0f;
        }
#else
        for (uint32_t z = 0; z < Z; ++z) {
            const float p = belief_->slot_prob_at(ctx, streaker_ent, static_cast<uint8_t>(z));
            if (graph_->walk_time_ds(mz, static_cast<uint8_t>(z)) != kWalkUnreachable) {
                if (p > max_sp) max_sp = p;
                if (p > best_sp) {
                    best_sp = p;
                    best_sz = static_cast<uint8_t>(z);
                }
            }
        }
#endif
        if (best_sz < Z) {
            const auto* szd = graph_->zone(best_sz);
            Cand c{};
            c.intent = INTENT_STREAKER_HUNT;
            c.zone_id = best_sz;
            c.pos = Vec3f{szd->center[0], szd->center[1], szd->center[2]};
            c.radius = 56.0f;
            c.pace = 1;
            c.hunt_ent = streaker_ent;
            c.score = 62.0f + 34.0f * best_sp;
            c.is_active = true;
            push_cand(c);
        }
#ifndef BRAIN_MUTANT_HUNT_NO_RELATIVE_COMMIT
        if (in.now_ms < b.commit_until_ms && !in.corridor_arrived && !in.corridor_bad_path &&
            b.last_decision.valid && b.last_decision.intent == INTENT_STREAKER_HUNT &&
            b.committed_hunt_ent == streaker_ent &&
            b.last_decision.target_zone < Z && b.last_decision.target_zone != mz) {
            const uint8_t prev_z = b.last_decision.target_zone;
            bool dup = false;
            for (uint32_t ck = 0u; ck < n_cands; ++ck) {
                if (cands[ck].intent == INTENT_STREAKER_HUNT && cands[ck].zone_id == prev_z) {
                    dup = true;
                    break;
                }
            }
            if (!dup && !is_bad_zone(b, prev_z, in.now_ms) &&
                graph_->walk_time_ds(mz, prev_z) != kWalkUnreachable) {
#ifdef BRAIN_MUTANT_STREAKER_HUNT_CHEATS
                const float prev_p = (bots_[static_cast<std::size_t>(streaker_ent)].my_zone == prev_z) ? 1.0f : 0.0f;
#else
                const float prev_p = belief_->slot_prob_at(ctx, streaker_ent, prev_z);
#endif
                if (prev_p >= 0.06f && prev_p >= 0.35f * max_sp && (max_sp - prev_p) < 0.35f) {
                    const auto* pzd = graph_->zone(prev_z);
                    Cand pc{};
                    pc.intent = INTENT_STREAKER_HUNT;
                    pc.zone_id = prev_z;
                    pc.pos = Vec3f{pzd->center[0], pzd->center[1], pzd->center[2]};
                    pc.radius = 56.0f;
                    pc.pace = 1;
                    pc.hunt_ent = streaker_ent;
                    pc.score = 62.0f + 34.0f * prev_p;
                    pc.is_active = true;
                    push_cand(pc);
                }
            }
        }
#else
        (void)max_sp;
#endif
    }

    // ---- G. General Belief Hunt, Noise v2 Local-Investigate, Highground & Cover Retreat ----
    bool has_ear_inv_cand = false;
    bool ear_inv_at_feet = false;
#ifdef BRAIN_MUTANT_EAR_INV_SWITCH_IGNORED
    const bool ear_inv_enabled = true;
#else
    const bool ear_inv_enabled = hearing_v2_;
#endif
    if (ear_inv_enabled) {
        // Expire or clear latched local-investigate goal on target, arrival, or 4.0 s timeout.
        const bool ear_arrived_clear =
            b.ear_inv_active && in.corridor_arrived &&
            detail::dist2d_sq(in.origin, b.ear_inv_pos) <= 80.0f * 80.0f;
        if (in.has_target || in.visible_enemies > 0 ||
            (b.ear_inv_active && in.now_ms >= b.ear_inv_until_ms) ||
            ear_arrived_clear) {
            if (ear_arrived_clear && b.ear_inv_cue_ms >= 0) {
                b.ear_inv_cleared_cue_ms = b.ear_inv_cue_ms;
            }
            clear_ear_inv(b);
        }
        // Refresh / latch fresh heard cue (valid 4.0 s; ignore shifts <= 120 u and hold committed ear_inv
        // through a 1.5 s footstep-drift debounce to prevent 500 ms corridor replan spam).
        if (!in.has_target && in.visible_enemies == 0 && in.has_ear_cue &&
            in.ear_cue_ms != b.ear_inv_cleared_cue_ms &&
            in.now_ms >= in.ear_cue_ms && (in.now_ms - in.ear_cue_ms) <= 4000) {
            const uint8_t cue_z = (in.ear_cue_zone < Z) ? in.ear_cue_zone : mz;
#ifndef BRAIN_MUTANT_EAR_INV_IGNORES_120U_LATCH
            const bool within_latch = b.ear_inv_active &&
                (detail::dist2d_sq(in.ear_cue_pos, b.ear_inv_pos) <= 120.0f * 120.0f ||
                 (b.ear_inv_committed && (in.now_ms - b.ear_inv_committed_ms) < 1500));
#else
            const bool within_latch = false;
#endif
            if (within_latch) {
                b.ear_inv_until_ms = in.ear_cue_ms + 4000;
                b.ear_inv_cue_ms = in.ear_cue_ms;
                if (in.ear_cue_rel > b.ear_inv_rel) b.ear_inv_rel = in.ear_cue_rel;
            } else {
                b.ear_inv_active = true;
                b.ear_inv_pos = in.ear_cue_pos;
                b.ear_inv_zone = cue_z;
                b.ear_inv_until_ms = in.ear_cue_ms + 4000;
                b.ear_inv_cue_ms = in.ear_cue_ms;
                b.ear_inv_rel = in.ear_cue_rel;
                b.ear_inv_committed = false;
                b.ear_inv_committed_ms = -10000;
            }
        }
    }
    bool ear_close_urgent = false;
    if (ear_inv_enabled) {
        if (b.ear_inv_active && in.now_ms < b.ear_inv_until_ms &&
            !in.has_target && in.visible_enemies == 0 &&
            b.breach_target_zone == kNoZone && !b.committed_site_lock &&
            (obj_peel_bypass || !(in.corridor_arrived && b.committed_hold_on_arrival)) &&
            !in.is_bomb_carrier && !b.prof.is_bomb_carrier) {
            const ArchetypeId aid = b.prof.archetype;
            const bool is_holder = (aid == ARCH_CAMPER || aid == ARCH_SNIPER || aid == ARCH_RAT ||
                                    aid == ARCH_LURKER || aid == ARCH_COWARD || b.roam_ambush_active);
            const bool is_close_roam_holder = (aid == ARCH_LURKER || aid == ARCH_RAT || aid == ARCH_CAMPER);
            const bool is_aggressor = (aid == ARCH_RUSHER || aid == ARCH_SWEAT ||
                                       aid == ARCH_RAMBO || aid == ARCH_POINTMAN);
            const bool on_idle_patrol = (!b.last_decision.valid ||
                                         b.last_decision.intent == INTENT_IDLE ||
                                         b.last_decision.intent == INTENT_BELIEF_HUNT ||
                                         b.last_decision.intent == INTENT_HIGHGROUND);
            const bool on_holdout_post = b.last_decision.valid &&
                (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                 b.last_decision.intent == INTENT_HOLDOUT_ROTATE);
            const bool guarding_obj = (b.prof.role_override == 1u) || (b.guarded_obj_zone != kNoZone) ||
                                      (b.last_decision.valid && b.last_decision.intent == INTENT_OBJECTIVE &&
                                       !b.last_decision.is_active_play);
            const int32_t ear_rel = (in.has_ear_cue && in.ear_cue_rel > b.ear_inv_rel)
                ? in.ear_cue_rel : b.ear_inv_rel;
#ifdef BRAIN_MUTANT_W11B_EAR_NO_CLOSE_OVERRIDE
            ear_close_urgent = false;
#else
            ear_close_urgent = (ear_rel >= 135);
#endif
            const bool arrived_stationary_holder =
                is_holder && in.corridor_arrived && (b.committed_hold_on_arrival || on_holdout_post);
#ifdef BRAIN_MUTANT_EAR_INV_HOLDERS_INVESTIGATE
            (void)is_holder;
            (void)is_close_roam_holder;
            (void)arrived_stationary_holder;
            (void)guarding_obj;
            (void)on_holdout_post;
            const bool role_eligible = true;
#else
            const bool role_eligible =
                obj_peel_bypass ||
                (!guarding_obj &&
                 (!is_holder || (ear_close_urgent && is_close_roam_holder && !arrived_stationary_holder)));
#endif
            if (role_eligible) {
#ifdef BRAIN_MUTANT_EAR_INV_BALANCED_TOO_FAR
                (void)is_aggressor;
                (void)on_idle_patrol;
                const float max_inv_dist = ear_close_urgent ? 720.0f : 550.0f;
#else
                const float max_inv_dist = ear_close_urgent
                    ? 720.0f
                    : ((is_aggressor || on_idle_patrol) ? 550.0f : 350.0f);
#endif
                const uint8_t iz = (b.ear_inv_zone < Z) ? b.ear_inv_zone : mz;
                const float d2 = detail::dist2d_sq(in.origin, b.ear_inv_pos);
                bool ear_crowded_tdm = false;
#ifndef BRAIN_MUTANT_W5_TDM_UNCAPPED_EAR_NEMESIS
                if (is_tdm && is_teambased) {
                    const uint16_t my_ewd = graph_->walk_time_ds(mz, iz);
                    const int ear_nearer = count_team_hunt_cluster(in.team, iz, kTdmHuntClusterDs, bot_ent, my_ewd, true);
                    if (ear_nearer >= tdm_cap) ear_crowded_tdm = true;
                }
#endif
                // Component 4 + Ear Discipline: reject cross-floor/wall (>25 ds) pulls on
                // steered routes, high-attrition teammate fights, AND >1-zone pulls on holdouts!
                bool ear_magnet_blocked = false;
#ifndef BRAIN_MUTANT_W3_NO_EAR_DISCIPLINE
                if (on_holdout_post && !is_same_or_adjacent_zone(mz, iz)) {
                    ear_magnet_blocked = true;
                }
#endif
#ifndef BRAIN_MUTANT_MIDWALK_MAGNETS
                const uint16_t ear_wd = (mz == iz) ? 0u : graph_->walk_time_ds(mz, iz);
                if (b.route.ok && b.route.steer && in.now_ms < b.commit_until_ms &&
                    ear_wd != kWalkUnreachable && ear_wd > 25u) {
                    ear_magnet_blocked = true;
                }
                if (!ear_magnet_blocked && ctx >= 0 && belief_->attrition_at(ctx, iz) >= 1.5f &&
                    count_team_cluster_occupancy(in.team, iz, kTdmHuntClusterDs, bot_ent) >= 1) {
                    ear_magnet_blocked = true;
                }
#endif
                if (!ear_crowded_tdm && !ear_magnet_blocked && d2 <= max_inv_dist * max_inv_dist &&
                    graph_->walk_time_ds(mz, iz) != kWalkUnreachable) {
                    uint8_t dest_z = iz;
                    Vec3f dest_pos = b.ear_inv_pos;
                    bool dest_active = true;
                    // Rule 4: Mask-free ear_inv exposure clamp — never blind-step onto an exposed
                    // killbox plaza (kb >= 1.2 AND higher watch_exposure or sky_exposure than mz); pie from
                    // mz (if LOS >= 0.12) or route to the nearest cold doorway/overlook <= 30 ds with LOS >= 0.15!
#ifndef BRAIN_MUTANT_W2_EAR_INV_STEPS_INTO_KILLBOX
                    if (!is_infected_hunter && iz != mz && ctx >= 0) {
                        const float iz_kb = belief_->killbox_at(ctx, iz);
                        const float iz_evis = belief_->zone_exposure(ctx, iz, in.now_ms);
                        const float mz_evis = belief_->zone_exposure(ctx, mz, in.now_ms);
                        const float iz_sky = graph_->zone(iz)->sky_exposure;
                        const float mz_sky = graph_->zone(mz)->sky_exposure;
                        if (iz_kb >= 1.2f && ((iz_evis > mz_evis + 0.15f) || (iz_sky > mz_sky + 0.25f))) {
                            if (graph_->threat_vis_frac(mz, iz) >= 0.12f) {
                                dest_z = mz;
                                dest_pos = in.origin;
                                dest_active = false;
                            } else {
                                uint8_t best_nb = kNoZone;
                                uint16_t best_nwd = kWalkUnreachable;
                                for (uint32_t zi = 0u; zi < Z; ++zi) {
                                    const uint8_t nb = static_cast<uint8_t>(zi);
                                    if (nb == iz || is_bad_zone(b, nb, in.now_ms)) continue;
                                    const uint16_t nwd = (nb == mz) ? 0u : graph_->walk_time_ds(mz, nb);
                                    if (nwd == kWalkUnreachable || nwd > 30u) continue;
                                    if (belief_->killbox_at(ctx, nb) >= 0.8f) continue;
                                    if (graph_->threat_vis_frac(nb, iz) < 0.15f) continue;
                                    if (nwd < best_nwd) {
                                        best_nwd = nwd;
                                        best_nb = nb;
                                    }
                                }
                                if (best_nb < Z) {
                                    const auto* nzd = graph_->zone(best_nb);
                                    dest_z = best_nb;
                                    dest_pos = (nzd->cover_count > 0u)
                                        ? Vec3f{nzd->cover_pos[0][0], nzd->cover_pos[0][1], nzd->cover_pos[0][2]}
                                        : Vec3f{nzd->center[0], nzd->center[1], nzd->center[2]};
                                    dest_active = (best_nb != mz);
                                }
                            }
                        }
                    }
#endif
                    Cand c{};
                    c.intent = INTENT_BELIEF_HUNT;
                    c.zone_id = dest_z;
                    c.pos = dest_pos;
                    c.radius = 48.0f;
                    c.stance = 0;
                    c.pace = is_dry_infected ? 1 : 2;  // dry zombies sprint; loaded bots approach gun-up
                    c.score = (ear_close_urgent ? 94.0f : 88.0f) +
                              detail::clampf(static_cast<float>(ear_rel - 100) * 0.04f, 0.0f, 6.0f);
                    c.is_active = dest_active;
                    c.has_look = true;
                    c.look_pt = Vec3f{b.ear_inv_pos.x, b.ear_inv_pos.y, b.ear_inv_pos.z + 44.0f};
                    c.is_ear_investigate = true;
                    push_cand(c);
                    has_ear_inv_cand = true;
                    ear_inv_at_feet = (dest_z == mz && detail::dist2d_sq(in.origin, dest_pos) <= 128.0f * 128.0f);
                }
            }
        }
    }
    {
        // Component 3: Single unified Sublinear Top-6 Softmax query_hunt with unified crowding & epoch seed
        // (replaces the redundant ~68-line hunt_spread_ second-pass retry loop cleanly!).
        auto hq = belief_->query_hunt(bot_ent, mz, nullptr, 0u, ally_cluster_ptr, ally_cluster_len,
                                      nullptr, 0u, nullptr, w2_kb_damp, hunt_sp_excl, hunt_sp_len,
                                      hunt_seed_w21, infect_hot_converge_e);
        // (Option B, lane-free): Out-of-range SMG/shotgun stalker cover-advance into <= 1.0x gun_window_range!
        if (!is_dry_infected && in.oor_stalk_zone >= 0 && static_cast<uint32_t>(in.oor_stalk_zone) < Z) {
            const uint8_t stalk_tz = static_cast<uint8_t>(in.oor_stalk_zone);
            if (stalk_tz != mz) {
                const float gun_r = (in.gun_window_range > 100.0f) ? in.gun_window_range : 650.0f;
                const float gun_r2 = gun_r * gun_r;
                const auto* tzd = graph_->zone(stalk_tz);
                uint8_t best_sz = kNoZone;
                float best_sc = -1e9f;
                for (uint32_t zi = 0u; zi < Z; ++zi) {
                    const uint8_t zu = static_cast<uint8_t>(zi);
                    if (zu == mz) continue;
                    const uint16_t wd_my = graph_->walk_time_ds(mz, zu);
                    if (wd_my == kWalkUnreachable) continue;
                    const auto* zd = graph_->zone(zu);
                    const float dx = zd->center[0] - tzd->center[0];
                    const float dy = zd->center[1] - tzd->center[1];
                    if (dx * dx + dy * dy > gun_r2) continue;
                    float sc = 0.0f;
                    if (zd->cover_count > 0u) {
                        sc += 2.5f + 0.3f * static_cast<float>(zd->cover_count > 4u ? 4u : zd->cover_count);
                    }
                    if (indoor_zone_mask_[zi] != 0u) sc += 1.5f;
                    sc += (1.0f - zd->sky_exposure) * 1.0f;
                    if (zu != stalk_tz) sc += 1.2f;
                    sc -= 0.04f * static_cast<float>(wd_my);
                    if (ctx >= 0) sc -= 2.0f * belief_->killbox_at(ctx, zu);
                    if (sc > best_sc) {
                        best_sc = sc;
                        best_sz = zu;
                    }
                }
#ifndef BRAIN_MUTANT_W1_OOR_STALK_IGNORED
                if (best_sz < Z) {
                    const auto* bzd = graph_->zone(best_sz);
                    const Vec3f bpt = (best_sz != stalk_tz && bzd->cover_count > 0u)
                        ? Vec3f{bzd->cover_pos[0][0], bzd->cover_pos[0][1], bzd->cover_pos[0][2]}
                        : Vec3f{bzd->center[0], bzd->center[1], bzd->center[2]};
                    Cand sc{};
                    sc.intent = INTENT_BELIEF_HUNT;
                    sc.zone_id = best_sz;
                    sc.pos = bpt;
                    sc.radius = 56.0f;
                    sc.stance = 0;
                    sc.pace = 1;
                    sc.score = 84.0f;
                    sc.urgent_interrupt = in.corridor_arrived;
                    sc.is_active = true;
                    push_cand(sc);
                }
#endif
            }
        }
        // Rule 1: Pure 3D Walk-Graph Opening Spread candidate (score = 68.0f, ZERO blinders —
        // real hot fights, close gunfire, buddy trades, and objectives naturally override it!).
        if (!b.opening_goal_done && b.opening_goal_zone < Z && !holdout_emitted) {
            const auto* ogd = graph_->zone(b.opening_goal_zone);
            Cand oc{};
            oc.intent = INTENT_BELIEF_HUNT;
            oc.zone_id = b.opening_goal_zone;
            oc.pos = Vec3f{ogd->center[0], ogd->center[1], ogd->center[2]};
            oc.radius = 56.0f;
            oc.pace = 1;
            oc.score = 68.0f;
            oc.is_active = true;
            push_cand(oc);
        }
        // Component 4: 8 s far-gunfire rollout shield (suppress hq when walk_ds > 35 ds in first 8 s
        // after movement starts; close fights <= 35 ds, live sight, and objectives still break immediately!).
        const bool in_opening_8s = !b.opening_clock_started || (in.now_ms - b.opening_move_start_ms) < 8000;
#ifdef BRAIN_MUTANT_FAR_GUNFIRE_BREAKS_ROLLOUT
        (void)in_opening_8s;
        const bool suppress_cold_hq_for_opening =
            !b.opening_goal_done && b.opening_goal_zone < Z && (!holdout_emitted || holdout_rollout_shield) &&
            hq.ok && hq.expected_enemies < 0.35f;
#else
        const bool suppress_cold_hq_for_opening =
            !b.opening_goal_done && b.opening_goal_zone < Z && (!holdout_emitted || holdout_rollout_shield) &&
            hq.ok && (hq.expected_enemies < 0.35f || (in_opening_8s && hq.walk_ds > 35u));
#endif
        if (hq.ok && hq.zone_id < Z && !suppress_cold_hq_for_opening) {
            bool boyc = false;
            float sc = (54.0f + 16.0f * (hq.expected_enemies < 1.5f ? hq.expected_enemies : 1.5f))
                     * detail::clampf(1.0f + 0.35f * d_fight - 0.25f * d_death + 0.25f * tm.hunger, 0.50f, 1.80f);
            const float raw_sc = sc;
            // Component 3: no meatgrinder boycotts on respawn TDM or Infected hunters!
            sc += zone_modifiers(hq.zone_id, !is_tdm && !is_infected_hunter, boyc);
            if (boyc && !is_infected_hunter) note_boycott(hq.zone_id, raw_sc);
#ifndef BRAIN_MUTANT_NO_MEATGRINDER_BOYCOTT
            else if (!is_infected_hunter && hq.surrounded_hot &&
                     (tr.death_avoid >= 1.15f || ((match_.mode_flags & kModeFlagFiniteLives) != 0u))) {
                note_boycott(kNoZone, raw_sc);
            }
#endif
            Cand c{};
            c.intent = INTENT_BELIEF_HUNT;
            c.zone_id = hq.zone_id;
            c.pos = Vec3f{hq.center_pt.x, hq.center_pt.y, hq.center_pt.z};
            c.radius = 56.0f;
            c.stance = 0;
            c.pace = is_dry_infected ? 1 : ((b.confidence < b.base_conf - 15.0f || tm.confidence < -0.25f) ? 2 : 1);
            c.score = sc;
            c.is_active = true;
            push_cand(c);
        }

        // / nav-a0b3 fix (500 ms query_hunt Goal-Flip Fix):
        // Top-6 Softmax can return a different zone_id every 500 ms as belief weights decay slightly.
        // While inside the 4.5 s commit_until_ms lock on a non-ear BELIEF_HUNT target that is still viable,
        // preserve b.last_decision.target_zone as a candidate so cur_idx matches and commit_until_ms actually
        // holds until expiry, arrival, bad path, or higher-priority urgent/ear/bloodlust/fresh-sighting interrupt!
#ifndef BRAIN_MUTANT_W3_HUNT_FLIP_BYPASSES_COMMIT
        if (hunt_spread_ && ctx >= 0 && in.now_ms < b.commit_until_ms && !in.corridor_arrived && !in.corridor_bad_path &&
            b.last_decision.valid && b.last_decision.intent == INTENT_BELIEF_HUNT && !b.ear_inv_committed &&
            b.last_decision.target_zone < Z && b.last_decision.target_zone != mz) {
            const uint8_t cz = b.last_decision.target_zone;
            const bool dup_hq = hq.ok && !suppress_cold_hq_for_opening && hq.zone_id == cz;
            const bool dup_og = !b.opening_goal_done && b.opening_goal_zone == cz && !holdout_emitted;
            const bool sp_ok = !(respawn_combat || bf_obj_on) || tdm_spawn_excl[cz] == 0u;
            if (!dup_hq && !dup_og && sp_ok && !is_bad_zone(b, cz, in.now_ms) &&
                graph_->walk_time_ds(mz, cz) != kWalkUnreachable) {
                const float cz_e = belief_->expected_enemies(ctx, cz);
                const float hq_e = (hq.ok && !suppress_cold_hq_for_opening) ? hq.expected_enemies : 0.0f;
                const uint8_t cz_ally = (ally_cluster_ptr && cz < ally_cluster_len) ? ally_cluster_ptr[cz] : 0u;
                // Keep committed zone when it still holds meaningful belief (>= 0.12 or >= 0.25x hq or diffuse map)
                // and is not newly overcrowded; still yield immediately when a brand-new live sighting dominates a cold zone!
                const bool still_viable = (hq_e <= 0.15f) || (cz_e >= 0.12f) || (cz_e >= 0.25f * hq_e);
                if (still_viable && cz_ally <= 2u) {
                    const auto* czd = graph_->zone(cz);
                    bool boyc = false;
                    float sc = (54.0f + 16.0f * (cz_e < 1.5f ? cz_e : 1.5f))
                             * detail::clampf(1.0f + 0.35f * d_fight - 0.25f * d_death + 0.25f * tm.hunger, 0.50f, 1.80f);
                    sc += zone_modifiers(cz, !is_tdm && !is_infected_hunter, boyc);
                    Cand cc{};
                    cc.intent = INTENT_BELIEF_HUNT;
                    cc.zone_id = cz;
                    cc.pos = Vec3f{czd->center[0], czd->center[1], czd->center[2]};
                    cc.radius = 56.0f;
                    cc.stance = 0;
                    cc.pace = is_dry_infected ? 1 : ((b.confidence < b.base_conf - 15.0f || tm.confidence < -0.25f) ? 2 : 1);
                    cc.score = sc;
                    cc.is_active = true;
                    push_cand(cc);
                }
            }
        }
#endif

        // Alternate safe lane / highground candidate (gives boycotting bots a concrete flanking route!)
        // Holdout archetypes already evaluate their claimed holdout_zone in Section D; cache 2 s for others.
        // Playtest feel fix: aggressive/non-camp archetypes (camp_bias < 0.35: Rusher/Rambo/Sweat/...)
        // NEVER spontaneously crouch on spawn highground unless boycotting a meatgrinder or under heavy fire,
        // and teammate crowd spread prevents multi-bot overlook pileups!
        const bool in_vantage_room = vantages_on && ctx >= 0 &&
            belief_->btc1()->zone_vantage_count(static_cast<uint16_t>(mz)) > 0u;
#ifdef BRAIN_MUTANT_T2_TDM_ALLOWS_HIGHGROUND
        const bool block_hg_respawn = false;
#else
        // Turn INTENT_HIGHGROUND completely OFF in TDM / KC / FFA (war / conf / dm)!
        // Defensive archetypes use HOLDOUT; all other bots roam via BELIEF_HUNT & combat fire_spot/vantages.
        const bool block_hg_respawn = respawn_combat;
#endif
#ifdef BRAIN_MUTANT_SPAWN_HIGHGROUND_CROWD_PILEUP
        (void)in_vantage_room;
        const bool allow_hg_cand = !block_hg_respawn && !is_infected_hunter && !tr.is_holdout;
#else
        const bool allow_hg_cand = !block_hg_respawn && !is_infected_hunter && !tr.is_holdout &&
            (tr.camp_bias >= 0.35f || any_boycott_seen || b.pressure >= 55.0f || in_vantage_room);
#endif
        if (allow_hg_cand) {
            std::array<uint8_t, 256> koth_hg_skip{};
            const bool has_koth_hg_skip =
                (bf_obj_on && mode_id_ == botmode::MODE_KOTH) &&
                build_koth_enemy_hq_range_skip(in.team, koth_hg_skip);
            const uint8_t* hg_skip_ptr = has_koth_hg_skip ? koth_hg_skip.data() : nullptr;
            const std::size_t hg_skip_len = has_koth_hg_skip ? Z : 0u;
            VantagePick hg_vp{};
            if (vantages_on && ctx >= 0) {
                hg_vp = pick_holdout_zone_vantage(bot_ent, b, in, mz, ctx, eff_h, false,
                                                  hg_skip_ptr, hg_skip_len);
            }
            if (hg_vp.ok && hg_vp.zone_id < Z) {
                const int hg_crowd = count_team_near_pos(in.team, hg_vp.stand_pos, 120.0f, hg_vp.zone_id, false, bot_ent);
#ifdef BRAIN_MUTANT_W4_VANTAGE_CROWD_CAP_2
                const int hg_crowd_cap = 2;
#else
                const int hg_crowd_cap = 1;
#endif
                if (hg_crowd < hg_crowd_cap) {
                    bool boyc = false;
                    float sc = (58.0f + (hg_vp.zone_id == mz ? 10.0f : 0.0f)) *
                               detail::clampf(1.0f - 0.15f * h_norm + 0.25f * tr.camp_bias, 0.65f, 1.40f);
                    sc += zone_modifiers(hg_vp.zone_id, true, boyc);
                    sc -= 45.0f * static_cast<float>(hg_crowd);
                    Cand c{};
                    c.intent = INTENT_HIGHGROUND;
                    c.zone_id = hg_vp.zone_id;
                    c.pos = hg_vp.stand_pos;
                    c.radius = kVantageGoalRadiusU;
                    c.stance = hg_vp.crouch_shoot ? 1 : 0;
                    c.pace = 2;
                    apply_holdout_approach_pace(c);
                    c.score = sc;
                    c.is_active = false;
                    c.has_look = true;
                    c.look_pt = hg_vp.look_pt;
                    c.vantage_assigned = true;
                    c.vantage_post_idx = hg_vp.post_idx;
                    c.vantage_hold_cap_ms = hg_vp.hold_cap_ms;
                    push_cand(c);
                }
            } else {
                const bool cached_hg_masked =
                    has_koth_hg_skip && b.cached_hg_zone < Z && koth_hg_skip[b.cached_hg_zone] != 0u;
                if (cached_hg_masked || b.cached_hg_zone >= Z || b.cached_hg_from_z != mz || (in.now_ms - b.cached_hg_ms) >= 2000) {
                    const auto hg = belief_->query_highground(bot_ent, mz, 90u, hg_skip_ptr, hg_skip_len);
                    if (hg.ok && hg.zone_id < Z && !is_dead_end_perch_zone(hg.zone_id, false, false)) {
                        b.cached_hg_zone = hg.zone_id;
                        b.cached_hg_pt = Vec3f{hg.overlook_pt.x, hg.overlook_pt.y, hg.overlook_pt.z};
                    } else {
                        b.cached_hg_zone = kNoZone;
                    }
                    b.cached_hg_from_z = mz;
                    b.cached_hg_ms = in.now_ms;
                }
                if (b.cached_hg_zone < Z && !is_dead_end_perch_zone(b.cached_hg_zone, false, false)) {
#ifdef BRAIN_MUTANT_SPAWN_HIGHGROUND_CROWD_PILEUP
                    int hg_crowd = 0;
#else
                    const int hg_crowd = count_team_near_pos(in.team, b.cached_hg_pt, 140.0f, b.cached_hg_zone, false, bot_ent);
#endif
#ifdef BRAIN_MUTANT_W4_VANTAGE_CROWD_CAP_2
                    const int hg_crowd_cap = 2;
#else
                    const int hg_crowd_cap = 1;
#endif
                    if (hg_crowd < hg_crowd_cap) {
                        bool boyc = false;
                        float sc = 56.0f * detail::clampf(1.0f - 0.15f * h_norm + 0.25f * tr.camp_bias, 0.65f, 1.40f);
                        sc += zone_modifiers(b.cached_hg_zone, true, boyc);
                        sc -= 45.0f * static_cast<float>(hg_crowd);
                        Cand c{};
                        c.intent = INTENT_HIGHGROUND;
                        c.zone_id = b.cached_hg_zone;
                        c.pos = b.cached_hg_pt;
                        c.radius = 48.0f;
                        c.stance = 1;
                        c.pace = 0;
                        c.score = sc;
                        c.is_active = false;
                        push_cand(c);
                    }
                }
            }
        }

        // Cover retreat when badly hurt or under heavy pressure (dry melee Infected NEVER retreat!)
        if (!is_dry_infected && (in.health <= 55 || b.pressure >= 65.0f)) {
            const auto cov = belief_->query_cover(bot_ent, mz, 60u);
            if (cov.ok && cov.zone_id < Z) {
                Cand c{};
                c.intent = INTENT_COVER_RETREAT;
                c.zone_id = cov.zone_id;
                c.pos = Vec3f{cov.cover_pt.x, cov.cover_pt.y, cov.cover_pt.z};
                c.radius = 40.0f;
                c.stance = 1;
                c.pace = 1;
                uint8_t live_z = kNoZone;
                Vec3f live_pt{};
                if (pick_live_cover(bot_ent, b, in, mz, ctx, live_z, live_pt)) {
                    c.zone_id = live_z;
                    c.pos = live_pt;
                    c.radius = kCoverGoalRadius;
                }
                const bool sd_low_hp_retreat =
#ifdef BRAIN_MUTANT_SD_HARD_FLOOR_BLOCKS_SURVIVAL
                    false;
#else
                    ((match_.mode_flags & kModeFlagFiniteLives) != 0u) && (in.health < 45);
#endif
                const bool critical_retreat = (in.health <= 40 && b.pressure >= 65.0f) || sd_low_hp_retreat;
                c.score = 62.0f + 30.0f * p_norm + (in.health <= 40 ? 18.0f : 0.0f) +
                          (critical_retreat ? 12.0f : 0.0f) + (sd_low_hp_retreat ? 18.0f : 0.0f);
                // Critical-health retreat under heavy fire (or < 45 HP S&D) breaks the 4.5 s goal commitment lock!
                c.urgent_interrupt = critical_retreat;
                c.is_active = false;
                if (in.ammo_frac < 0.45f) c.act_kind = ACT_RELOAD;
                push_cand(c);
            }
        }
    }

    // Workstream 3: When a latched peeler triggered on an adjacent-zone enemy spike (no ear_inv candidate),
    // emit a crisp external intercept INTENT_BELIEF_HUNT candidate so the peeler pushes the approaching threat!
    if (obj_peel_bypass && !has_ear_inv_cand && obj_peel_intercept_z < Z &&
        !is_bad_zone(b, obj_peel_intercept_z, in.now_ms) &&
        graph_->walk_time_ds(mz, obj_peel_intercept_z) != kWalkUnreachable) {
        const auto* iz_d = graph_->zone(obj_peel_intercept_z);
        Cand pc{};
        pc.intent = INTENT_BELIEF_HUNT;
        pc.zone_id = obj_peel_intercept_z;
        pc.pos = Vec3f{iz_d->center[0], iz_d->center[1], iz_d->center[2]};
        pc.radius = 56.0f;
        pc.stance = 0;
        pc.pace = 1;
        pc.score = 84.0f;
        pc.is_active = true;
        push_cand(pc);
    }

    // ---- G2. Attack roles (route split, permanent core) ----
    {
        // A flanker would rather join a fight a teammate presses (the plan's +18 to +28) in objective modes.
        // Wave B W5: Disabled in TDM (MODE_WAR) to stop flanker dogpiling, replaced with a lightweight per-zone
        // teammate occupancy penalty that naturally spreads roamers across uncrowded lanes.
        const auto& at = detail::attack_of(b.prof.archetype);
        const float w = detail::cohesion_of(b.prof.archetype) * botroute::coord_mult(route_lobby(in.team));
#ifdef BRAIN_MUTANT_W5_TDM_KEEPS_JOIN_PRESS
        const bool allow_join_press = true;
#else
        const bool allow_join_press = !is_tdm;
#endif
#ifdef BRAIN_MUTANT_SD_HARD_FLOOR_BLOCKS_SURVIVAL
        bool g2_sd_low_hp_retreat = false;
#else
        const bool g2_sd_low_hp_retreat =
            ((match_.mode_flags & kModeFlagFiniteLives) != 0u) && (in.health < 45);
#endif
        const bool g2_critical_retreat = (in.health <= 40 && b.pressure >= 65.0f) || g2_sd_low_hp_retreat;
        if (allow_join_press && !g2_critical_retreat && at.kind == botroute::Kind::kFlanker && !in.is_riotshield &&
            w >= botroute::kMinPeerWeight) {
            for (uint32_t k = 0; k < n_cands; ++k) {
                Cand& c = cands[k];
                if (!c.is_active || c.hard_floor || c.zone_id >= Z || c.zone_id == mz) continue;
#ifndef BRAIN_MUTANT_DOM_HOME_CAP_HIJACKED
                if ((active_neutral_obj_duty || dom_neutral_target_duty || dd_reserved_planter_any) &&
                    c.intent != INTENT_OBJECTIVE) continue;
#endif
                if (splitter_.fight(*graph_, route_request(bot_ent, b, in, mz, c.zone_id)).press == 0u) continue;
                const float more = (w - botroute::kMinPeerWeight) / (1.0f - botroute::kMinPeerWeight);
                c.score += kJoinPressMin + kJoinPressMore * detail::clampf(more, 0.0f, 1.0f);
                c.joins_press = true;
            }
        }
#ifdef BRAIN_MUTANT_T2_HUNT_PENALIZES_SCORE
        else if (is_tdm && is_teambased) {
            // Negative mutant: Wave B's post-score -8*occ deduction on BELIEF_HUNT pushes hunt below camping!
            for (uint32_t k = 0; k < n_cands; ++k) {
                Cand& c = cands[k];
                if (!c.is_active || c.hard_floor || c.zone_id >= Z) continue;
                const int occ = count_team_cluster_occupancy(in.team, c.zone_id, kTdmHuntClusterDs, bot_ent);
                if (occ > 0) {
                    const int capped = (occ > 4) ? 4 : occ;
                    c.score -= kTdmZoneOccupancyPen * static_cast<float>(capped);
                }
            }
        }
#endif
        bool busy = false;  // urgent, must-do, team-breach, or mine-placement holdout goals come before waiting
        bool on_room_vantage = (vantages_on && in.vantage_hold_active);
        for (uint32_t k = 0; k < n_cands; ++k) {
            const bool placing_mine = (cands[k].act_kind == ACT_PLACE_MINE) || cands[k].is_mine_walk ||
                (((cands[k].intent == INTENT_HOLDOUT_PRIMARY && !b.holdout_mine_planted) ||
                  cands[k].intent == INTENT_HOLDOUT_ROTATE) &&
                 (b.prof.equip_mask & kEquipMine) != 0u);
            const bool shifting_revenge_corner =
                (cands[k].intent == INTENT_HOLDOUT_ROTATE) &&
                (b.holdout_kills == 1u && b.holdout_revenge_catch_until_ms > 0 &&
                 in.now_ms < b.holdout_revenge_catch_until_ms);
            busy = busy || cands[k].hard_floor || cands[k].urgent_interrupt ||
                   cands[k].intent == INTENT_BREACH_PUSH || placing_mine || shifting_revenge_corner;
            if (cands[k].vantage_assigned && cands[k].zone_id == mz) {
                on_room_vantage = true;  // h-1206-124948-1e0e: don't yank sniper off a safe in-room window to stare at a wall!
            }
        }
        const bool base_waits = at.waits ||
                                (at.kind == botroute::Kind::kSupport &&
                                 route_lobby(in.team) == botroute::Lobby::kSiegeFortress);
        const int fs_hops = foresight_max_hops(b);
        const bool arch_pure_aggressor =
            (b.prof.archetype == ARCH_RUSHER || b.prof.archetype == ARCH_RAMBO ||
             b.prof.archetype == ARCH_GREMLIN || b.prof.archetype == ARCH_ACTUAL_BOT);
        const bool opening_rollout_block =
            respawn_combat && !b.opening_goal_done && (b.opening_goal_zone < Z);
#ifdef BRAIN_MUTANT_W4_OPTION_A_IGNORES_ROLLOUT_OR_URGENT
        (void)opening_rollout_block;
        const bool option_a_guard_ok = true;
#else
        // Never stall urgent bomb defusers/carriers or TDM/KC/FFA opening rollouts for cut-off waits!
        const bool option_a_guard_ok = !b.route_clock_urgent && !opening_rollout_block;
#endif
        const bool foresight_cutoff_ok =
            (fs_hops > 0) && !arch_pure_aggressor && option_a_guard_ok &&
            (base_waits || b.prof.archetype == ARCH_LURKER ||
             (fs_hops >= 2 && (at.kind == botroute::Kind::kFlanker || at.kind == botroute::Kind::kSupport)));
        const bool wait_spawn_blocked = respawn_combat && (tdm_spawn_excl[mz] != 0u);
        const bool wait_common_ok =
            !is_infected_hunter && !wait_spawn_blocked && !busy && !bloodlust_on && !on_room_vantage && !is_on_objective_post(b);
        const int32_t wait_cap_ms = (respawn_combat && is_lane_support) ? kTdmLaneSupportMaxMs : 0;
        if (update_wait(bot_ent, b, in, mz, ctx,
                        base_waits && wait_common_ok,
                        foresight_cutoff_ok && wait_common_ok,
                        fs_hops, wait_cap_ms)) {
            Cand c{};
            c.intent = INTENT_ANTICIPATE;
            c.zone_id = mz;
            c.pos = b.wait.pos;
            c.radius = 48.0f;
            c.stance = tr.is_cqc_ambush ? 1 : 0;
            c.pace = 0;
            c.score = 66.0f + 24.0f * detail::clampf(b.wait.push, 0.0f, 1.0f) + 10.0f * tr.camp_bias;
            c.is_active = false;
            c.has_look = true;
            c.look_pt = b.wait.look;
            push_cand(c);
        }

        // Mind Half: Local 4-Way Choke React (unified cooldown + Wide/Tight swing).
        // Never interrupts hard_floor, live LOS fight, or route_clock_urgent!
        if (!is_infected_hunter && !busy && !in.has_target && in.visible_enemies == 0 && !b.route_clock_urgent && is_teambased) {
            if (b.choke_hold_kind != CHOKE_REACT_NONE) {
                bool keep_hold = (in.now_ms < b.choke_hold_until_ms) && (mz == b.choke_hold_zone);
                if (keep_hold && b.choke_hold_kind == CHOKE_REACT_DOUBLE_SWING &&
                    b.choke_partner_ent >= 0 && b.choke_partner_ent < static_cast<int>(kMaxBots)) {
                    const auto& po = bots_[static_cast<std::size_t>(b.choke_partner_ent)];
                    if (!po.active || !po.alive || detail::dist2d_sq(in.origin, po.origin) < 120.0f * 120.0f) {
                        keep_hold = false;  // partner closed < 120 u -> swing together NOW!
                    }
                }
                if (!keep_hold) {
                    b.choke_hold_kind = CHOKE_REACT_NONE;
                    b.choke_hold_until_ms = 0;
                    b.choke_partner_ent = -1;
                }
            }
            if (b.choke_hold_kind == CHOKE_REACT_NONE && in.now_ms >= b.choke_react_cd_until_ms) {
                ChokeReactIn cri{};
                cri.now_ms = in.now_ms;
                cri.alive = in.alive;
                cri.target_visible = in.has_target || (in.visible_enemies > 0);
                cri.has_utility = false;  // body_glue handles solver-confirmed utility first at 20 Hz
                cri.solver_checked = true;
                cri.solver_accepted_throw = false;
                cri.cooldown_until_ms = 0;  // BrainEngine enforces unified b.choke_react_cd_until_ms
                cri.origin = in.origin;
                cri.my_zone = mz;
                const ChokeReactOut cro = eval_choke_react(bot_ent, cri);
                if (cro.kind != CHOKE_REACT_NONE) {
                    commit_choke_react(bot_ent, cro, in.now_ms, in.origin, mz);
                }
            }
            if (b.choke_hold_kind == CHOKE_REACT_DOUBLE_SWING || b.choke_hold_kind == CHOKE_REACT_STANDOFF) {
                Cand c{};
                c.intent = INTENT_ANTICIPATE;
                c.zone_id = mz;
                c.pos = b.choke_hold_pos;
                c.radius = 40.0f;
                c.stance = (b.choke_hold_kind == CHOKE_REACT_STANDOFF) ? 1 : 0;
                c.pace = 2;
                c.score = 88.0f;
                c.is_active = false;
                c.has_look = true;
                c.look_pt = b.choke_hold_look;
                push_cand(c);
            } else if (b.choke_swing_zone < Z && in.now_ms < b.choke_swing_until_ms &&
                       mz != b.choke_swing_zone && !is_bad_zone(b, b.choke_swing_zone, in.now_ms)) {
                Cand c{};
                c.intent = INTENT_BREACH_PUSH;
                c.zone_id = b.choke_swing_zone;
                c.pos = b.choke_swing_pos;
                c.radius = 44.0f;
                c.stance = 0;
                c.pace = 2;  // gun-up Wide/Tight double-swing room entry
                c.score = 90.0f;
                c.is_active = true;
                c.urgent_interrupt = true;
                push_cand(c);
            }
        }
    }

    // ---- G2.: Event-Driven Buddy Moments (#1 Obj Overwatch, #2 4s Trade Swing, #3 Pure 3D Lane Pair) ----
    if (buddy_active_flag() && !is_infected_hunter) {
        const uint32_t now_u = buddy_now_u(in.now_ms);
        const auto& blink = buddy_.link_of(bot_ent);

        // Moment #2: 4-Second Belief-Only Trade Swing (score ~84, pace=2 gun-up, zero wallhack!)
        // (Bug #4): Never let INTENT_BUDDY_TRADE (urg=1, sc=84) yank defensive holdout archetypes
        // (Camper/Rat/Coward/Sniper) or arrived room ambushers out of an active HOLDOUT / ANTICIPATE ambush!
        bool trade_blocked_by_holdout = false;
#ifndef BRAIN_MUTANT_W31_TRADE_YANKS_HOLDOUT
        {
            const bool is_defensive_holder =
                (b.prof.archetype == ARCH_CAMPER || b.prof.archetype == ARCH_RAT ||
                 b.prof.archetype == ARCH_COWARD || b.prof.archetype == ARCH_SNIPER);
            const bool last_was_ambush =
                b.last_decision.valid &&
                (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
                 b.last_decision.intent == INTENT_HOLDOUT_ROTATE ||
                 b.last_decision.intent == INTENT_ANTICIPATE);
            bool has_anticipate_cand = false;
            for (uint32_t k = 0u; k < n_cands; ++k) {
                if (cands[k].intent == INTENT_ANTICIPATE) {
                    has_anticipate_cand = true;
                    break;
                }
            }
            const bool active_ambush = holdout_emitted || last_was_ambush || has_anticipate_cand;
            const bool arrived_ambusher =
                (b.roam_ambush_active && ((b.holdout_zone < Z && mz == b.holdout_zone) || in.corridor_arrived)) ||
                (last_was_ambush && (in.corridor_arrived || (b.holdout_zone < Z && mz == b.holdout_zone)));
            trade_blocked_by_holdout =
                (is_defensive_holder && active_ambush) || arrived_ambusher;
        }
#endif
        if (!trade_blocked_by_holdout &&
            blink.buddy_reason == botbuddy::REASON_TRADE_SWING && now_u < blink.buddy_until_ms) {
            struct BuddyBeliefCtx {
                const BeliefEngine* bel;
                int ctx;
                uint32_t Z;
            };
            BuddyBeliefCtx bctx{belief_, ctx, Z};
            botbuddy::BeliefCallbacks bcb{};
            bcb.user = &bctx;
            bcb.best_killer_zone = [](int32_t /*obs*/, int32_t killer_ent, float* out_prob, void* u) -> uint8_t {
                const auto* bc = static_cast<const BuddyBeliefCtx*>(u);
                if (out_prob) *out_prob = 0.0f;
                if (!bc || !bc->bel || bc->ctx < 0 || killer_ent < 0) return botbuddy::kNoZone;
                uint8_t best_z = botbuddy::kNoZone;
                float best_p = 0.0f;
                for (uint32_t zi = 0u; zi < bc->Z; ++zi) {
                    const float p = bc->bel->slot_prob_at(bc->ctx, killer_ent, static_cast<uint8_t>(zi));
                    if (p > best_p) {
                        best_p = p;
                        best_z = static_cast<uint8_t>(zi);
                    }
                }
                if (best_p <= 0.08f) return botbuddy::kNoZone;
                if (out_prob) *out_prob = best_p;
                return best_z;
            };
            const auto ts = buddy_.query_trade_swing(bot_ent, now_u, bcb);
#ifdef BRAIN_MUTANT_MIDWALK_MAGNETS
            const bool trade_attrition_blocked = false;
#else
            const bool trade_attrition_blocked =
                (ts.active && ts.target_zone < Z && ctx >= 0 && belief_->attrition_at(ctx, ts.target_zone) >= 2.0f);
#endif
            if (ts.active && ts.target_zone < Z && !trade_attrition_blocked &&
                !is_bad_zone(b, ts.target_zone, in.now_ms)) {
                const auto* tzd = graph_->zone(ts.target_zone);
                Cand c{};
                c.intent = INTENT_BUDDY_TRADE;
                c.zone_id = ts.target_zone;
                c.pos = Vec3f{tzd->center[0], tzd->center[1], tzd->center[2]};
                c.radius = 48.0f;
                c.stance = 0;
                c.pace = static_cast<int32_t>(ts.pace);  // pace = 2 (careful gun-up swing)
                c.score = ts.intent_score;               // ~84.0f
                c.is_active = true;
                c.urgent_interrupt = true;
                // Keep passive roam/holdout/generic belief-hunt from stealing an active 4 s gun-up trade swing!
                for (uint32_t k = 0u; k < n_cands; ++k) {
                    const IntentKind ik = cands[k].intent;
                    if (ik == INTENT_BELIEF_HUNT || ik == INTENT_HOLDOUT_PRIMARY ||
                        ik == INTENT_HOLDOUT_ROTATE || ik == INTENT_HIGHGROUND || ik == INTENT_IDLE) {
                        cands[k].score *= 0.70f;
                    }
                }
                push_cand(c);
            }
        }

        // Objective / Loud-Human Offset Cover Overwatch (220-450 u offset, score ~74-82, never stacked)
        if ((blink.buddy_role == botbuddy::ROLE_WINGMAN || blink.buddy_role == botbuddy::ROLE_OVERWATCH) &&
            (blink.buddy_reason == botbuddy::REASON_OBJ_COVER || blink.buddy_reason == botbuddy::REASON_HUMAN_LOUD_PUSH) &&
            now_u < blink.buddy_until_ms &&
            blink.buddy_ent >= 0 && blink.buddy_ent < static_cast<int>(kMaxBots)) {
            const auto& lb = bots_[static_cast<std::size_t>(blink.buddy_ent)];
#ifndef BRAIN_MUTANT_DOM_HOME_CAP_HIJACKED
            const bool neutral_obj_skip_cover = active_neutral_obj_duty && !lb.buddy_meta.is_human;
#else
            const bool neutral_obj_skip_cover = false;
#endif
            if (!neutral_obj_skip_cover && lb.active && lb.alive && lb.team == in.team && lb.my_zone < Z) {
                const auto wing_snap = make_buddy_snap(bot_ent, b, in.now_ms);
                const auto lead_snap = make_buddy_snap(blink.buddy_ent, lb, in.now_ms);
                const auto gcb = build_buddy_graph();
                std::array<botbuddy::CoverNodeCandidate, 24u> cov_cands{};
                std::array<Vec3f, 24u> cov_looks{};
                uint32_t cov_n = 0u;
                const float min_dist_sq = botbuddy::kObjCoverMinDistU * botbuddy::kObjCoverMinDistU;
                const float max_dist_sq = botbuddy::kObjCoverMaxDistU * botbuddy::kObjCoverMaxDistU;
                for (uint32_t zi = 0u; zi < Z && cov_n < cov_cands.size(); ++zi) {
                    const uint8_t zu = static_cast<uint8_t>(zi);
                    if (is_bad_zone(b, zu, in.now_ms)) continue;
                    if (graph_->walk_time_ds(lb.my_zone, zu) > botbuddy::kMaxWalkTimeDs) continue;
                    if (graph_->walk_time_ds(mz, zu) > botbuddy::kMaxWalkTimeDs) continue;
                    const auto* zd = graph_->zone(zu);
                    // Find highest-threat doorway exiting this zone for overwatch sightline
                    float best_ex_p = (ctx >= 0) ? belief_->expected_enemies(ctx, zu) : 0.0f;
                    Vec3f best_look{lb.origin.x, lb.origin.y, lb.origin.z + 44.0f};
                    bool watches_door = false;
                    const auto exs = graph_->exit_slice(zu);
                    for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                        const uint8_t ez = exs.first[ei].to_zone;
                        if (ez >= Z) continue;
                        const float ep = (ctx >= 0) ? belief_->expected_enemies(ctx, ez) : 0.0f;
                        if (ep > best_ex_p || !watches_door) {
                            best_ex_p = ep;
                            best_look = Vec3f{exs.first[ei].center[0], exs.first[ei].center[1], exs.first[ei].center[2] + 40.0f};
                            watches_door = true;
                        }
                    }
                    const float prob_clamped = detail::clampf(best_ex_p, 0.0f, 1.0f);
                    auto push_cov = [&](const Vec3f& pt, bool has_cov) noexcept {
                        if (cov_n >= cov_cands.size() || !has_cov) return;
                        if (std::fabs(pt.z - lb.origin.z) > botbuddy::kMaxFloorDeltaZ) return;
                        if (std::fabs(pt.z - in.origin.z) > botbuddy::kMaxFloorDeltaZ) return;
                        const float d2 = detail::dist2d_sq(pt, lb.origin);
                        if (d2 < min_dist_sq || d2 > max_dist_sq) return;
                        botbuddy::CoverNodeCandidate cn{};
                        cn.zone = zu;
                        cn.pos = {pt.x, pt.y, pt.z};
                        cn.threat_approach_prob = prob_clamped;
                        cn.watches_danger_doorway = watches_door;
                        cn.is_ranged_sightline = (d2 >= 280.0f * 280.0f);
                        cn.has_cover = true;
                        cov_cands[cov_n] = cn;
                        cov_looks[cov_n] = best_look;
                        ++cov_n;
                    };
                    for (uint32_t ci = 0u; ci < zd->cover_count; ++ci) {
                        push_cov(Vec3f{zd->cover_pos[ci][0], zd->cover_pos[ci][1], zd->cover_pos[ci][2]}, true);
                    }
                }
                const auto cov = botbuddy::select_overwatch_cover_node(
                    wing_snap, lead_snap, static_cast<botbuddy::BuddyRole>(blink.buddy_role),
                    cov_cands.data(), cov_n, gcb);
                if (cov.found && cov.best_index >= 0 && static_cast<uint32_t>(cov.best_index) < cov_n) {
                    Cand c{};
                    c.intent = INTENT_BUDDY_COVER;
                    c.zone_id = cov.zone;
                    c.pos = Vec3f{cov.pos.x, cov.pos.y, cov.pos.z};
                    c.radius = 40.0f;
                    c.stance = 1;
                    c.pace = 2;
                    c.score = cov.intent_score;  // ~74..82
                    c.is_active = false;
                    c.has_look = true;
                    c.look_pt = cov_looks[static_cast<uint32_t>(cov.best_index)];
                    c.has_guard = true;
                    c.guard_pt = lb.origin;
                    // Keep passive roam/holdout from pulling a paired wingman off its 220-450 u overwatch post!
                    for (uint32_t k = 0u; k < n_cands; ++k) {
                        const IntentKind ik = cands[k].intent;
                        if (ik == INTENT_HOLDOUT_PRIMARY || ik == INTENT_HOLDOUT_ROTATE ||
                            ik == INTENT_HIGHGROUND || ik == INTENT_BELIEF_HUNT || ik == INTENT_IDLE) {
                            cands[k].score *= 0.70f;
                        }
                    }
                    push_cand(c);
                }
            }
        }

        // Pure 3D REASON_LANE_PAIR Wingman follow (90-160 u offset, inherits Leader's opening_goal_zone)
        if (
#ifndef BRAIN_MUTANT_DOM_HOME_CAP_HIJACKED
            !active_neutral_obj_duty &&
#endif
            blink.buddy_role == botbuddy::ROLE_WINGMAN &&
            blink.buddy_reason == botbuddy::REASON_LANE_PAIR &&
            now_u < blink.buddy_until_ms &&
            blink.buddy_ent >= 0 && blink.buddy_ent < static_cast<int>(kMaxBots)) {
            const auto& lb = bots_[static_cast<std::size_t>(blink.buddy_ent)];
            if (lb.active && lb.alive && lb.team == in.team) {
                if (!lb.opening_goal_done && lb.opening_goal_zone < Z && b.opening_goal_zone != lb.opening_goal_zone) {
                    b.opening_goal_zone = lb.opening_goal_zone;
                    b.opening_goal_until_ms = lb.opening_goal_until_ms;
                    b.opening_goal_done = false;
                }
                const uint8_t ltz = (lb.last_decision.valid && lb.last_decision.target_zone < Z)
                    ? lb.last_decision.target_zone
                    : ((!lb.opening_goal_done && lb.opening_goal_zone < Z) ? lb.opening_goal_zone : kNoZone);
                if (ltz < Z && !is_bad_zone(b, ltz, in.now_ms) &&
                    graph_->walk_time_ds(mz, ltz) != kWalkUnreachable) {
                    const auto* lzd = graph_->zone(ltz);
                    Vec3f wpt{lzd->center[0], lzd->center[1], lzd->center[2]};
                    const Vec3f lref = lb.last_decision.valid ? lb.last_decision.goal_pos : wpt;
                    for (uint32_t ci = 0u; ci < lzd->cover_count; ++ci) {
                        const Vec3f cp{lzd->cover_pos[ci][0], lzd->cover_pos[ci][1], lzd->cover_pos[ci][2]};
                        const float d2 = detail::dist2d_sq(cp, lref);
                        if (d2 >= 90.0f * 90.0f && d2 <= 220.0f * 220.0f) {
                            wpt = cp;
                            break;
                        }
                    }
                    Cand c{};
                    c.intent = INTENT_BELIEF_HUNT;
                    c.zone_id = ltz;
                    c.pos = wpt;
                    c.radius = 56.0f;
                    c.stance = 0;
                    c.pace = 1;
                    c.score = 76.0f;
                    c.is_active = true;
                    push_cand(c);
                }
            }
        }
    }

#ifndef BRAIN_MUTANT_DOM_HOME_CAP_HIJACKED
    // Scale down passive/roam candidates while on active neutral/unowned objective capture duty.
    if (active_neutral_obj_duty
#ifdef BRAIN_MUTANT_KOTH_PREUNLOCK_PERCH_STICKS
        && mode_id_ != botmode::MODE_KOTH
#endif
       ) {
        for (uint32_t k = 0u; k < n_cands; ++k) {
            const IntentKind ik = cands[k].intent;
            if (ik == INTENT_HOLDOUT_PRIMARY || ik == INTENT_HOLDOUT_ROTATE ||
                ik == INTENT_HIGHGROUND || ik == INTENT_ANTICIPATE || ik == INTENT_IDLE ||
                (ik == INTENT_BELIEF_HUNT && !cands[k].is_ear_investigate)) {
                cands[k].score *= 0.70f;
            }
        }
    } else if (dom_neutral_target_duty) {
        // Keep blind spawn-prior belief hunt from stealing uncaptured neutral Domination flags.
        for (uint32_t k = 0u; k < n_cands; ++k) {
            if (cands[k].intent == INTENT_BELIEF_HUNT && !cands[k].is_ear_investigate) {
                cands[k].score *= 0.75f;
            }
        }
    }
#else
    (void)dom_home_cap_duty;
    (void)dom_neutral_target_duty;
    (void)active_neutral_obj_duty;
    (void)dd_reserved_planter_any;
#endif

    // ---- H. Emergence #6: Guardrailed Choice Temperature (Prune < 78% + Seeded Softmax) ----
    if (n_cands == 0u) {
        // The fallback: the centre of its own area. With no_empty_goal_ on and that area on its bad list, it's the
        // nearest other one that isn't. If the way there fails, that area goes on the bad list too, and the next
        // decision takes the next one.
        uint8_t fallback_z = mz;
#ifndef BRAIN_MUTANT_EMPTY_GOAL
        if (no_empty_goal_ && is_bad_zone(b, mz, in.now_ms)) fallback_z = nearest_free_zone(b, mz, in.now_ms);
#endif
        if (fallback_z < Z) {
            const auto* fzd = graph_->zone(fallback_z);
            Cand c{};
            c.intent = INTENT_BELIEF_HUNT;
            c.zone_id = fallback_z;
            c.pos = Vec3f{fzd->center[0], fzd->center[1], fzd->center[2]};
            c.score = 10.0f;
            c.is_active = true;
            push_cand(c);
        }
        if (dt != nullptr) {
            dt->pick.fallback = n_cands != 0u;
            dt->pick.empty = n_cands == 0u && !no_empty_goal_;
            dt->pick.no_place = n_cands == 0u && no_empty_goal_;
        }
    }
#ifndef BRAIN_MUTANT_EMPTY_GOAL
    if (n_cands == 0u && no_empty_goal_) {
        // Its own area is on its bad list, and so is every other one it can walk to, if there are any. Without this,
        // cands[0] would win. It's empty: no area, and the place (0, 0, 0). Now there's no decision, no action and
        // no random roll. The bad list has room for 4 areas and lets go of each one 12 s after its last bad path, and
        // an invalid decision never adds one.
        ++stats_.no_place;
        b.no_place = true;
        b.last_decision = out;  // not valid
        b.hold_goal = false;
        b.goal_urgent = false;
        b.route_clock_urgent = false;
        b.guarded_obj_zone = kNoZone;
        b.bomb_peek_next_ms = 0;
        b.bomb_peek_until_ms = 0;
        b.door = DoorState{};
        clear_breach(b);
        drop_route(bot_ent);
        return out;
    }
#endif

    // Find top score & check strict hard objective floor (2-pass: hard_floor pool first!)
    bool any_hard_floor = false;
    bool any_urgent_interrupt = false;
    for (uint32_t k = 0; k < n_cands; ++k) {
        if (cands[k].hard_floor) any_hard_floor = true;
        if (cands[k].urgent_interrupt) any_urgent_interrupt = true;
    }

    // Goal Commitment Hysteresis: locate candidate matching current committed goal.
    // Keep hysteresis active through arrival for hold-to-complete / stationary intents (DOM cap, holdout, highground, S&D site lock).
    constexpr uint32_t kNoCand = 0xFFFFFFFFu;
    uint32_t cur_idx = kNoCand;
    const bool drop_expired_holdout_sticky =
        holdout_just_expired ||
        (respawn_combat && b.last_decision.valid &&
         (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY || b.last_decision.intent == INTENT_HOLDOUT_ROTATE) &&
         (b.last_decision.target_zone == expired_holdout_zone ||
          is_bored_holdout_zone(b, b.last_decision.target_zone, in.now_ms)));
#ifdef BRAIN_MUTANT_ARRIVAL_DROPS_DOM_CAP
    const bool keep_commit_on_arrival = false;
#elif defined(BRAIN_MUTANT_SPAWN_HIGHGROUND_CROWD_PILEUP)
    // Negative mutant: keeps INTENT_HIGHGROUND glued on arrival!
    const bool keep_commit_on_arrival =
        b.committed_hold_on_arrival || b.committed_site_lock ||
        b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
        b.last_decision.intent == INTENT_HOLDOUT_ROTATE ||
        b.last_decision.intent == INTENT_HIGHGROUND;
#else
    // Playtest feel fix: INTENT_HIGHGROUND is a transient vantage, NOT a permanent crouch trap!
    const bool keep_commit_on_arrival =
        b.committed_hold_on_arrival || b.committed_site_lock ||
        (!drop_expired_holdout_sticky &&
         (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY ||
          b.last_decision.intent == INTENT_HOLDOUT_ROTATE));
#endif
    if (b.last_decision.valid && !drop_expired_holdout_sticky && (!in.corridor_arrived || keep_commit_on_arrival) && !in.corridor_bad_path) {
        for (uint32_t k = 0; k < n_cands; ++k) {
            if (any_hard_floor && !cands[k].hard_floor) continue;
            const bool hunt_ent_ok =
                (b.last_decision.intent != INTENT_NEMESIS_HUNT && b.last_decision.intent != INTENT_STREAKER_HUNT) ||
                b.committed_hunt_ent < 0 || cands[k].hunt_ent == b.committed_hunt_ent;
            const bool match_obj = (b.committed_obj_slot >= 0)
                ? (cands[k].obj_slot == b.committed_obj_slot &&
                   cands[k].intent == b.last_decision.intent &&
                   cands[k].zone_id == b.last_decision.target_zone)
                : (cands[k].intent == b.last_decision.intent &&
                   cands[k].zone_id == b.last_decision.target_zone &&
                   hunt_ent_ok &&
                   (!ear_inv_enabled || cands[k].is_ear_investigate == b.ear_inv_committed));
            if (match_obj) {
                // If a hold-to-complete objective (e.g. DOM cap) just completed while arrived, release lock!
                if (in.corridor_arrived && b.committed_hold_on_arrival && !b.committed_site_lock &&
                    !cands[k].hold_on_arrival) {
                    break;
                }
                cur_idx = k;
                break;
            }
        }
    }

    // For the black box: its score before the bonus below
    const float cur_before = (cur_idx != kNoCand) ? cands[cur_idx].score : 0.0f;

#ifdef BRAIN_MUTANT_BLOODLUST_REBREAKS_EVERY_TICK
    bool finishing_close_obj = false;
    bool suppress_bloodlust_on_finish = finishing_close_obj;
#else
    const bool finishing_close_obj =
        (!obj_peel_bypass &&
         cur_idx != kNoCand &&
         cands[cur_idx].intent == INTENT_OBJECTIVE &&
         cands[cur_idx].is_active &&
         detail::dist2d_sq(in.origin, cands[cur_idx].pos) <= 400.0f * 400.0f &&
         std::fabs(in.origin.z - cands[cur_idx].pos.z) <= 128.0f);
    const bool suppress_bloodlust_on_finish = finishing_close_obj;
#endif

    float best_raw_other = -1e9f;
    bool has_bloodlust_cand = false;
    bool breach_fresh = false;
    for (uint32_t k = 0; k < n_cands; ++k) {
        if (any_hard_floor && !cands[k].hard_floor) continue;
        if (suppress_bloodlust_on_finish && cands[k].intent == INTENT_BLOODLUST_PUSH) continue;
        if (k != cur_idx && cands[k].score > best_raw_other) {
            best_raw_other = cands[k].score;
        }
        if (cands[k].intent == INTENT_BLOODLUST_PUSH) {
            has_bloodlust_cand = true;
        }
#ifdef BRAIN_MUTANT_GOAL_FLIPS_BREAKS_COMMIT_LOCK
        if (cands[k].intent == INTENT_BREACH_PUSH && b.last_decision.intent != INTENT_BREACH_PUSH) {
            breach_fresh = true;
        }
#endif
    }
#ifdef BRAIN_MUTANT_BLOODLUST_REBREAKS_EVERY_TICK
    const bool bloodlust_fresh =
        has_bloodlust_cand && b.last_decision.intent != INTENT_BLOODLUST_PUSH;
#else
    const bool bloodlust_fresh =
        b.bloodlust_interrupt_armed && has_bloodlust_cand &&
        !any_hard_floor && !finishing_close_obj && !in.in_hands_busy &&
        b.last_decision.intent != INTENT_BLOODLUST_PUSH;
#endif

    bool locked_to_current = false;
#if !defined(BRAIN_MUTANT_SOFTMAX_PICKS_TRASH) && !defined(BRAIN_MUTANT_GOAL_THRASH_NO_HYSTERESIS)
    if (cur_idx != kNoCand && !any_urgent_interrupt) {
        const float cur_raw = cands[cur_idx].score;
        const bool shelter_hold_lock =
            sky_shadow_ && cands[cur_idx].intent == INTENT_STREAK_SHELTER &&
            cands[cur_idx].hold_on_arrival && cands[cur_idx].zone_id == mz &&
            !(best_raw_other > cur_raw * 1.40f);
#ifdef BRAIN_MUTANT_EAR_INV_NO_HYSTERESIS_BYPASS
        const bool ear_breaks_idle = false;
        (void)ear_close_urgent;
        (void)ear_inv_at_feet;
#else
        const bool ear_breaks_close_nemesis =
            ear_close_urgent &&
            b.last_decision.valid && b.last_decision.intent == INTENT_NEMESIS_HUNT &&
            !in.has_target && in.visible_enemies == 0 &&
            detail::dist2d_sq(in.origin, b.last_decision.goal_pos) > 800.0f * 800.0f;
#ifdef BRAIN_MUTANT_W3_NO_EAR_DISCIPLINE
        const bool ear_within_1_zone = true;
#else
        const bool ear_within_1_zone =
            b.ear_inv_active && is_same_or_adjacent_zone(mz, (b.ear_inv_zone < Z) ? b.ear_inv_zone : mz);
#endif
        const bool ear_breaks_close_roam_hold =
            ear_close_urgent && !in.corridor_arrived && ear_within_1_zone &&
            b.last_decision.valid &&
            (b.last_decision.intent == INTENT_HOLDOUT_PRIMARY || b.last_decision.intent == INTENT_HOLDOUT_ROTATE);
        const bool ear_breaks_idle =
            ear_inv_enabled && has_ear_inv_cand && !b.ear_inv_committed &&
            b.counter_flush_slot < 0 && !ear_inv_at_feet &&
            (obj_peel_bypass ||
             !b.last_decision.valid ||
             b.last_decision.intent == INTENT_IDLE ||
             b.last_decision.intent == INTENT_BELIEF_HUNT ||
             b.last_decision.intent == INTENT_HIGHGROUND ||
             (ear_close_urgent && b.last_decision.intent == INTENT_ANTICIPATE) ||
             ear_breaks_close_nemesis ||
             ear_breaks_close_roam_hold);
#endif
        bool opp_win_breaks_roam = false;
        if ((cands[cur_idx].intent == INTENT_BELIEF_HUNT && !b.ear_inv_committed) ||
            cands[cur_idx].intent == INTENT_IDLE) {
            for (uint32_t k = 0; k < n_cands; ++k) {
                if ((cands[k].is_opp_window || cands[k].intent == INTENT_STREAK_GUN ||
                     (cands[k].intent == INTENT_ANTICIPATE && b.wait.on && b.wait.from_foresight)) &&
                    cands[k].score > cur_raw) {
                    opp_win_breaks_roam = true;
                    break;
                }
            }
        }
        bool neutral_obj_breaks_roam = false;
#ifndef BRAIN_MUTANT_DOM_HOME_CAP_HIJACKED
        if (active_neutral_obj_duty
#ifdef BRAIN_MUTANT_KOTH_PREUNLOCK_PERCH_STICKS
            && mode_id_ != botmode::MODE_KOTH
#endif
           ) {
            const IntentKind cik = cands[cur_idx].intent;
            neutral_obj_breaks_roam =
                (cik == INTENT_HOLDOUT_PRIMARY || cik == INTENT_HOLDOUT_ROTATE ||
                 cik == INTENT_HIGHGROUND || cik == INTENT_ANTICIPATE || cik == INTENT_IDLE ||
                 (cik == INTENT_BELIEF_HUNT && !b.ear_inv_committed));
        }
#endif
        const bool fresh_ear_inv = ear_inv_enabled && has_ear_inv_cand && !b.ear_inv_committed &&
                                   !cands[cur_idx].hard_floor && !cands[cur_idx].urgent_interrupt;
        if (b.committed_site_lock ||
            shelter_hold_lock ||
            (finishing_close_obj && !fresh_ear_inv && !(best_raw_other > cur_raw * 1.40f)) ||
            (!obj_peel_bypass && in.corridor_arrived && b.committed_hold_on_arrival && cands[cur_idx].hold_on_arrival &&
             (!sky_shadow_ || cands[cur_idx].intent != INTENT_STREAK_SHELTER))) {
            // S&D bomb carrier / defender site lock, imminent active objective finish (<=400 u),
            // standing on uncaptured/contested DOM flag, OR holding shelter!
            locked_to_current = true;
        } else if (!obj_peel_bypass && in.now_ms < b.commit_until_ms && !bloodlust_fresh && !breach_fresh && !ear_breaks_idle &&
                   !opp_win_breaks_roam && !neutral_obj_breaks_roam &&
                   !(best_raw_other > cur_raw * 1.40f)) {
            // 4.5 s commitment window: hold current goal unless interrupted by urgent/overwhelming (>1.40x)!
            locked_to_current = true;
        } else if (ear_breaks_idle || opp_win_breaks_roam || neutral_obj_breaks_roam || obj_peel_bypass) {
            // Fresh nearby heard footstep, opportunistic window, active neutral objective duty, or latched peel-off supersedes cleanly.
            cands[cur_idx].score = cur_raw * 0.72f;
        } else if (!bloodlust_fresh && !breach_fresh && !opp_win_breaks_roam && !neutral_obj_breaks_roam &&
                   !fresh_ear_inv) {
            // Post-window stickiness bonus so symmetric equal-score goals don't coin-flip on Softmax!
            cands[cur_idx].score = cur_raw * 1.22f + 12.0f;
        }
    }
#else
    (void)best_raw_other;
    (void)finishing_close_obj;
    (void)bloodlust_fresh;
    (void)breach_fresh;
    (void)ear_inv_allowed_in_flank;
    (void)ear_close_urgent;
    (void)ear_inv_at_feet;
#endif

    float best_score = -1e9f;
    uint32_t best_idx = 0u;
    for (uint32_t k = 0; k < n_cands; ++k) {
        if (any_hard_floor && !cands[k].hard_floor) continue;
        if (suppress_bloodlust_on_finish && cands[k].intent == INTENT_BLOODLUST_PUSH) continue;
        if (cands[k].score > best_score) {
            best_score = cands[k].score;
            best_idx = k;
        }
    }

    uint32_t chosen_idx = best_idx;
#ifdef BRAIN_MUTANT_SOFTMAX_PICKS_TRASH
    // Negative mutant: disables 78% guardrail & hard objective floor -> picks lowest-score trash!
    uint32_t worst_idx = 0u;
    for (uint32_t k = 1; k < n_cands; ++k) {
        if (cands[k].score < cands[worst_idx].score) worst_idx = k;
    }
    chosen_idx = worst_idx;
    (void)any_hard_floor;
    (void)locked_to_current;
#else
    if (locked_to_current) {
        chosen_idx = cur_idx;
    } else {
        const float floor_cut = best_score * 0.78f;
        const float raw_temp = detail::clampf(0.08f + 0.22f * (eff_h * 0.01f) + 0.10f * tr.chaos, 0.08f, 0.42f);
        const float temp = detail::clampf(raw_temp * ct.softmax_temp_scale, 0.06f, 0.45f);
        const float inv_t = 1.0f / (temp * (best_score > 10.0f ? best_score : 10.0f));

        float weights[kMaxCandidates]{};
        float wsum = 0.0f;
        for (uint32_t k = 0; k < n_cands; ++k) {
            if (any_hard_floor && !cands[k].hard_floor) continue;
            if (suppress_bloodlust_on_finish && cands[k].intent == INTENT_BLOODLUST_PUSH) continue;
            if (cands[k].score < floor_cut) continue;
            const float w = std::exp((cands[k].score - best_score) * inv_t);
            weights[k] = w;
            wsum += w;
        }
        if (wsum > 1e-6f) {
            if (dt != nullptr) {
                dt->pick.rolled = true;
                dt->pick.rng = b.rng;
            }
            float pick = detail::rand01(b.rng) * wsum;
            for (uint32_t k = 0; k < n_cands; ++k) {
                if (weights[k] <= 0.0f) continue;
                pick -= weights[k];
                if (pick <= 0.0f) {
                    chosen_idx = k;
                    break;
                }
            }
        }
    }
#endif
#ifndef BRAIN_MUTANT_ANOTHER_GOAL_ENDS_THE_WAIT
    // [2.4] After arriving, until its time is up, only its push, a must-do goal, an urgent goal that wins the roll, a bad
    // path or the end of the danger can end its wait.
    if (breach_waiting && b.breach_arrived && in.now_ms < b.breach_until_ms && !any_hard_floor && !in.corridor_bad_path &&
        !cands[chosen_idx].urgent_interrupt) {
        uint32_t own = kNoCand;
        for (uint32_t k = 0; k < n_cands; ++k) {
            const bool own_goal = (cands[k].intent == INTENT_BREACH_STAGE || cands[k].intent == INTENT_BREACH_PUSH) &&
                                  cands[k].breach_hot_z == b.breach_target_zone;
            if (own_goal && (own == kNoCand || cands[k].intent == INTENT_BREACH_PUSH)) own = k;
        }
        if (own != kNoCand) {
            chosen_idx = own;
            locked_to_current = true;
        }
    }
#endif

    const auto& win = cands[chosen_idx];
    if (bloodlust_fresh || win.intent == INTENT_BLOODLUST_PUSH || in.now_ms >= b.bloodlust_until_ms) {
        b.bloodlust_interrupt_armed = false;
    }
    if (dt != nullptr) {
        DecisionTrace::Pick& t = dt->pick;
        t.valid = true;
        t.candidates = static_cast<uint8_t>(n_cands);
        t.must_do = win.hard_floor;
        t.urgent = win.urgent_interrupt;
        t.locked = locked_to_current;
        t.intent = win.intent;
        t.zone = win.zone_id;
        t.score = win.score;
#ifdef BRAIN_MUTANT_TRACE_RAW_SCORE_HAS_THE_BONUS
        t.raw_score = win.score;
        (void)cur_before;
#else
        t.raw_score = (chosen_idx == cur_idx) ? cur_before : win.score;
#endif
        for (uint32_t k = 0; k < n_cands; ++k) {
            if (k == chosen_idx || (any_hard_floor && !cands[k].hard_floor)) continue;
            if (!t.has_other || cands[k].score > t.best_other) t.best_other = cands[k].score;
            t.has_other = true;
        }
    }
    // Increment meatgrinder_boycotts at most ONCE per decide_bot() when a viable
    // boycotted candidate was actually displaced by the boycott penalty (guarantees boyc <= decs!).
    if (any_boycott_seen && max_boycotted_z != win.zone_id && max_boycotted_raw >= win.score * 0.85f) {
        ++stats_.meatgrinder_boycotts;
    }
    // Mutate breach_target_zone ONLY AFTER INTENT_BREACH_STAGE/PUSH actually wins!
    if (win.intent == INTENT_BREACH_STAGE) {
        const bool new_wait = b.breach_target_zone != win.breach_hot_z ||
                              (breach_wait_ && !(b.last_decision.valid && b.last_decision.intent == INTENT_BREACH_STAGE));
        if (new_wait) {
            b.breach_target_zone = win.breach_hot_z;
            b.breach_stage_zone = win.breach_stage_z;
            b.breach_until_ms = in.now_ms + ct.breach_stage_ms;
            if (breach_wait_) start_breach_walk(b, mz, in.now_ms);
        }
        b.breach_role = 0u;
    } else if (win.intent == INTENT_BREACH_PUSH) {
        if (living_on && (!b.last_decision.valid || b.last_decision.intent != INTENT_BREACH_PUSH)) {
            push_chat_event(static_cast<uint8_t>(bot_ent), -1, CHAT_BREACH_PUSH, 0u, in.now_ms);
        }
        b.breach_target_zone = win.breach_hot_z;
        b.breach_stage_zone = win.breach_stage_z;
        b.breach_role = win.breach_role;
#ifndef BRAIN_MUTANT_GOAL_FLIPS_KEEPS_STAGE_CLOCK
        // Clear leftover staging deadline so partner flicker cannot yank pusher back to stage.
        b.breach_until_ms = 0;
        b.breach_arrived = false;
        b.breach_walk_by_ms = 0;
#endif
    } else {
        clear_breach(b);
    }

    out.valid = true;
    out.intent = win.intent;
    out.target_zone = win.zone_id;
    out.goal_active = 1u;
    out.goal_pos = win.pos;
    out.goal_radius = win.radius;
    b.guarded_obj_zone = win.guarded_obj_zone;

    // S&D (bots_sd_fix): periodic ~4 s bomb-check peek when guarding a planted bomb from cover without LOS!
    // [hint:h-1203-071118-6f1d]: gate strictly on having reached the guard post, and peek locally (stand up at
    // win.pos on high-ground perches or when tucked in hold_cover, or <=64 u local same-floor step) so rotating
    // bots never detour mid-walk and overwatch snipers never walk off a one-way window/balcony drop!
    const bool was_hold_goal = b.hold_goal;
    bool bomb_peeking = false;
    if (win.is_planted_bomb_guard) {
#ifndef BRAIN_MUTANT_SD_PLANT_GUARD_NO_PEEK
        const bool at_guard_post =
            (mz == win.zone_id) ||
            (detail::dist2d_sq(in.origin, win.pos) <= 128.0f * 128.0f &&
             std::fabs(in.origin.z - win.pos.z) <= 56.0f);
        if (in.has_target || !at_guard_post) {
            b.bomb_peek_until_ms = 0;
            b.bomb_peek_next_ms = in.now_ms + kBombPeekCadenceMs;
        } else {
            if (b.bomb_peek_next_ms <= 0) {
                b.bomb_peek_next_ms = in.now_ms + kBombPeekCadenceMs;
            }
            if (in.now_ms < b.bomb_peek_until_ms) {
                bomb_peeking = true;
            } else if (in.now_ms >= b.bomb_peek_next_ms) {
                bool los_to_bomb = false;
                bool checked_los = true;
                if (hold_line_ != nullptr) {
                    SightAsk ask{*this, b, kSightHold, in.now_ms};
                    if (cover_budget(in.now_ms, 1u)) {
                        ask.ran = true;
                        los_to_bomb = (ask_line(kSightHold, LineKind::kLook, hold_line_, hold_user_,
                                                Vec3f{in.origin.x, in.origin.y, in.origin.z + kHoldEyeZ},
                                                Vec3f{win.guard_pt.x, win.guard_pt.y, win.guard_pt.z + kBombPeekGuardZ}) == ShotLine::Open);
                    } else {
                        ask.put_off = true;
                        checked_los = false;  // budget full this frame: retry next decision without forcing peek
                    }
                } else {
                    // Offline/no-trace mode: peek periodically while holding cover away from the planted bomb.
                    los_to_bomb = !(was_hold_goal ||
                                    (in.my_zone == win.zone_id &&
                                     detail::dist2d_sq(in.origin, win.guard_pt) > 96.0f * 96.0f));
                }
                if (checked_los) {
                    if (!los_to_bomb) {
                        b.bomb_peek_until_ms = in.now_ms + kBombPeekWindowMs;
                        b.bomb_peek_next_ms = b.bomb_peek_until_ms + kBombPeekCadenceMs;
                        bomb_peeking = true;
                    } else {
                        b.bomb_peek_next_ms = in.now_ms + kBombPeekCadenceMs;
                    }
                }
            }
        }
#endif
    } else {
        b.bomb_peek_next_ms = 0;
        b.bomb_peek_until_ms = 0;
    }

    // Hold cover: the same post, from behind cover. target_zone stays the post's, so the spread
    // between teammates, the site locks and the goal commitment work as before.
    b.hold_goal = false;
    if (bomb_peeking) {
        const bool elevated_perch = (win.pos.z > win.guard_pt.z + 48.0f);
        if (was_hold_goal || elevated_perch) {
            // Step back out of hold_cover onto win.pos, or stand up right on the high-ground window/balcony
            // perch without ever walking off a one-way drop!
            out.goal_pos = win.pos;
            out.goal_radius = win.radius;
        } else {
            // Same-floor local peek step (<= 64 u toward bomb on same Z) to clear local wall/corner cover.
            const float dx = win.guard_pt.x - win.pos.x;
            const float dy = win.guard_pt.y - win.pos.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            const float step = (len > 64.0f) ? (64.0f / len) : 1.0f;
            out.goal_pos = Vec3f{win.pos.x + dx * step, win.pos.y + dy * step, win.pos.z};
            out.goal_radius = 48.0f;
        }
    } else if (win.has_guard
#ifndef BRAIN_MUTANT_VANTAGE_HOLD_COVER_YANKS
               && !win.vantage_assigned && !(vantages_on && in.vantage_hold_active)
#endif
    ) {
        Vec3f hold_pt{};
        if (pick_hold_cover(bot_ent, b, in, mz, ctx, win.zone_id, win.pos, win.guard_pt, hold_pt)) {
            out.goal_pos = hold_pt;
            out.goal_radius = kCoverGoalRadius;
            b.hold_goal = true;
        }
    }
    out.stance_pref = bomb_peeking ? 0 : win.stance;
#ifndef BRAIN_MUTANT_W3_PRONE_LEAKS_WHEN_OFF
    if (!ambush_prone_ && out.stance_pref == 2) out.stance_pref = 1;
#endif
    out.pace_pref = bomb_peeking ? 2 : win.pace;
    // Bug #6 (ALWAYS-ON): OIC final personal life (1/3 left) forces cautious gun-up movement even when bots_mode_strategy=0!
    if (mode_id_ == botmode::MODE_OIC && life_scarcity >= 3.0f && win.intent != INTENT_STREAK_SHELTER) {
        out.pace_pref = 2;
    }
    // nav-a0b3 fix: Personal Space (180 u human / 140 u bot) & instant doorway/backing-up yield!
    // Never interrupt an active 4 s trade swing or killbox breach push with peaceful bubble-yield!
    // Validate/project yield_pos onto standable floor (falling back cleanly to valid out.goal_pos if off-mesh
    // so buddy yielding NEVER emits a wall-goal or triggers record_bad_zone() cascades!).
    bool personal_space_yielded = false;
    if (buddy_active_flag() && !is_infected_hunter && !win.hard_floor && !bomb_peeking &&
        win.intent != INTENT_BUDDY_TRADE && win.intent != INTENT_BREACH_PUSH
#ifndef BRAIN_MUTANT_DOM_HOME_CAP_HIJACKED
        && !(win.intent == INTENT_OBJECTIVE && win.hold_on_arrival)
#endif
    ) {
        const auto ps = buddy_personal_space(bot_ent);
        const bool in_open_via_transit =
            battlefront_core_on() && !b.via_passed && b.via_zone < Z &&
            b.via_final_zone == out.target_zone && !out.in_wave_stage &&
            out.intent != INTENT_COVER_RETREAT && out.intent != INTENT_STREAK_SHELTER;
        if (ps.must_yield && (!in_open_via_transit || ps.doorway_yield)) {
            const Vec3f raw_y{ps.yield_pos.x, ps.yield_pos.y, ps.yield_pos.z};
            Vec3f valid_y = raw_y;
            bool yield_ok = true;
#ifndef BRAIN_MUTANT_W3_YIELD_WALL_GOAL
            if (floor_project_ != nullptr) {
                yield_ok = floor_project_(raw_y, valid_y, floor_project_user_);
            }
#endif
            if (yield_ok) {
                out.goal_pos = valid_y;
                out.goal_radius = 24.0f;
                out.pace_pref = 0;
                personal_space_yielded = true;
            }
        }
    }
    b.personal_space_yielded = personal_space_yielded;
    out.is_active_play = win.is_active;
    out.in_wave_stage = win.in_wave_stage;
    out.vantage_assigned = win.vantage_assigned;
    out.vantage_post_idx = win.vantage_post_idx;
    out.vantage_hold_cap_ms = win.vantage_hold_cap_ms;
    b.counter_flush_slot = win.counter_flush_slot;
    if (win.is_approach_perch) {
        if (b.perch_zone != win.zone_id) {
            b.perch_zone = win.zone_id;
            b.perch_dwell_since_ms = -1;
        }
    } else if (b.perch_zone != win.zone_id) {
        b.perch_zone = kNoZone;
        b.perch_dwell_since_ms = -1;
    }
    if (win.vantage_assigned) {
        b.last_vantage_idx = win.vantage_post_idx;
        b.last_vantage_pos = win.pos;
    } else if (vantages_on) {
        b.last_vantage_idx = 0xFFFFFFFFu;
    }

    b.goal_urgent = win.urgent_interrupt || win.hard_floor || bomb_peeking;
    // Component 1 + Proposal D+ WS2.3: decouple commit-breaking urgent_interrupt from true hard-clock urgency!
    // Fix S&D unplanted, DefensePost opening rollout, & dropped-bomb expire_ms == 0 suicide-lane bug!
    bool is_bomb_with_plenty_time = false;
    bool bf_relax_respawn_clock = false;
    if (win.intent == INTENT_OBJECTIVE && win.obj_slot >= 0 && static_cast<uint32_t>(win.obj_slot) < obj_count_) {
        const auto& wob = objectives_[static_cast<std::size_t>(win.obj_slot)];
        const bool round_clock_plenty = (match_.time_left_ms == 0 || match_.time_left_ms > 25000);
        if (wob.kind == OBJ_INTERACT_POINT &&
            ((wob.obj_flags & (kObjFlagIsDefuse | kObjFlagRequiresCarrier | kObjFlagDefensePost)) != 0u)) {
            if (wob.expire_ms > 20000) {
                is_bomb_with_plenty_time = true;
            }
#ifndef BRAIN_MUTANT_SD_UNPLANTED_EXPIRE0_URGENT
            else if (wob.expire_ms == 0 && round_clock_plenty) {
                is_bomb_with_plenty_time = true;
            }
#else
            (void)round_clock_plenty;
#endif
        }
#ifndef BRAIN_MUTANT_SD_UNPLANTED_EXPIRE0_URGENT
        else if (wob.kind == OBJ_COLLECT_ITEM && ((wob.obj_flags & kObjFlagDroppedBomb) != 0u) &&
                 round_clock_plenty) {
            is_bomb_with_plenty_time = true;
        }
#endif
        // WS2.3: stop forcing urgency = 1.0 on respawn CTF escorts/chasers and KOTH holders unless
        // time_left < 25 s or enemy capture progress >= 0.80f with 0 defenders near point!
        if (battlefront_core_on() && round_clock_plenty && !is_bot_carrier) {
            if (mode_id_ == botmode::MODE_CTF && wob.kind == OBJ_ESCORT_CARRIER) {
                bf_relax_respawn_clock = true;
            } else if (mode_id_ == botmode::MODE_KOTH && wob.kind == OBJ_CAPTURE_ZONE) {
                bool def_phys_near = false;
                const int koth_tctx = detail::team_to_ctx(in.team);
                if (koth_tctx >= 0 && static_cast<uint32_t>(win.obj_slot) < kMaxObjectives &&
                    human_on_obj_[static_cast<std::size_t>(koth_tctx)][static_cast<std::size_t>(win.obj_slot)]) {
                    def_phys_near = true;
                }
                if (!def_phys_near && in.team != kTeamNone) {
                    for (uint32_t ti = 0u; ti < kMaxBots; ++ti) {
                        const auto& o = bots_[ti];
                        if (!o.active || !o.alive || o.team != in.team) continue;
                        if (detail::dist2d_sq(o.origin, wob.pos) <= 320.0f * 320.0f &&
                            std::fabs(o.origin.z - wob.pos.z) <= 96.0f) {
                            def_phys_near = true;
                            break;
                        }
                    }
                }
                const bool crit_cap = ((wob.obj_flags & kObjFlagContested) != 0u) && (wob.progress_01 >= 0.80f) &&
                                      !def_phys_near;
                if (!crit_cap) bf_relax_respawn_clock = true;
            }
        }
    }
#ifdef BRAIN_MUTANT_T3_URGENT_COUPLES_ROUTE_CLOCK
    b.route_clock_urgent = b.goal_urgent;
    (void)is_bomb_with_plenty_time;
    (void)bf_relax_respawn_clock;
#else
    b.route_clock_urgent =
        bomb_peeking ||
        (win.route_clock_urgent && !bf_relax_respawn_clock) ||
        (win.hard_floor && !is_bomb_with_plenty_time && !bf_relax_respawn_clock);
#endif
    b.opp_window_active = win.is_opp_window;
    b.mine_walk_active = win.is_mine_walk;
    b.holdout_ear_snap_active = win.ear_snap_look;
    if (ear_inv_enabled) {
        const bool was_ear = b.ear_inv_committed;
        b.ear_inv_committed = win.is_ear_investigate;
        if (win.is_ear_investigate) {
            if (!was_ear || b.ear_inv_committed_ms < 0) b.ear_inv_committed_ms = in.now_ms;
        } else {
            b.ear_inv_committed_ms = -10000;
        }
    }
    if (sky_shadow_) {
        if (win.intent == INTENT_STREAK_SHELTER && win.sky_hold_idx != 0xFFFFFFFFu) {
            b.sky_held_hold_idx = win.sky_hold_idx;
            b.sky_held_hold_zone = win.zone_id;
        } else {
            b.sky_held_hold_idx = 0xFFFFFFFFu;
            b.sky_held_hold_zone = kNoZone;
        }
#ifdef BRAIN_MUTANT_SKY_SHADOW_ROUTE_ON_HARD_FLOOR
        const bool allow_route_shade = (primary_air_craft != nullptr);
#else
        const bool allow_route_shade = (primary_air_craft != nullptr) && !win.hard_floor;
#endif
        if (allow_route_shade) {
            const auto rw = botsky::route_shade_for(sky_group(bot_ent));
            b.sky_route_threat.active = true;
            b.sky_route_threat.air_pos = botskyshadow::Vec3f{
                primary_air_craft->pos[0], primary_air_craft->pos[1], primary_air_craft->pos[2]};
            b.sky_route_threat.sunlit_area_s = rw.area_s;
            b.sky_route_threat.sunlit_portal_s = rw.portal_s;
        } else {
            b.sky_route_threat = botskyshadow::RouteThreat{};
        }
    }

    // Before the hot-corner rule, which uses the role
    const bool force_flank_route =
#ifdef BRAIN_MUTANT_T3_KS_TRADE_NO_FLANK
        (in.now_ms < b.choke_wrap_until_ms);
#else
        (out.intent == INTENT_NEMESIS_HUNT && ks_active) ||
        (out.intent == INTENT_BUDDY_TRADE) ||
        (in.now_ms < b.choke_wrap_until_ms);
#endif
    // Compute same_goal BEFORE update_route() so Leg-1 Via-Gate is ONLY armed
    // when minting a NEW goal (never re-armed mid-stride on an on_lane(mz) replan of an already-running goal!).
    const bool same_goal = b.last_decision.valid &&
                           !b.route_spread_dirty &&
                           b.last_decision.intent == out.intent &&
                           b.last_decision.target_zone == out.target_zone &&
                           detail::dist3d_sq(b.last_decision.goal_pos, out.goal_pos) <= 24.0f * 24.0f;
    const bool allow_via_arm = !(same_goal && !in.corridor_bad_path);
    const bool is_escaping_carrier = (is_ctf_mode || is_sab_mode) && is_bot_carrier &&
                                     (!mode_strategy_ || car_out.covered_route_bias >= 0.40f);
    update_route(bot_ent, b, in, out, mz, ctx, b.route_clock_urgent, force_flank_route,
                 is_escaping_carrier, allow_via_arm);
    DoorState door{};

#ifndef BRAIN_MUTANT_SPRINT_INTO_HOT_CORNER
    // Playtest feel fix: Tactical Hot-Corner Approach!
    // Never sprint blind (gun down) into a doorway / adjacent zone with live enemy belief or recent deaths!
    // Dry melee Infected bypass hot-corner sprint-drop to charge relentlessly!
    if (!is_dry_infected && ctx >= 0 && out.pace_pref == 1 &&
        out.intent != INTENT_STREAK_SHELTER && out.intent != INTENT_COVER_RETREAT) {
        auto zone_is_hot = [&](uint8_t z) noexcept -> bool {
            if (z >= Z) return false;
            return (belief_->expected_enemies(ctx, z) >= 0.35f) ||
                   (belief_->killbox_at(ctx, z) >= 0.85f);
        };
        bool hot_ahead = false;
        const uint16_t wd_goal = (out.target_zone < Z) ? graph_->walk_time_ds(mz, out.target_zone) : kWalkUnreachable;
        if (out.target_zone < Z && wd_goal <= 30u && zone_is_hot(out.target_zone)) {
            hot_ahead = true;
        }
        if (!hot_ahead) {
            const auto ex_slice = graph_->exit_slice(mz);
            for (std::size_t ei = 0; ei < ex_slice.second; ++ei) {
                const uint8_t nz = ex_slice.first[ei].to_zone;
                if (nz >= Z) continue;
                const bool on_path = (nz == out.target_zone) ||
                    (out.target_zone < Z && wd_goal < kWalkUnreachable &&
                     graph_->walk_time_ds(nz, out.target_zone) < wd_goal);
                if (on_path && zone_is_hot(nz)) {
                    hot_ahead = true;
                    break;
                }
            }
        }
        if (!hot_ahead && belief_->killbox_at(ctx, mz) >= 0.85f) {
            hot_ahead = true;
        }
        const float slow_at = corner_slow_at(b);
        if (hot_ahead && slow_at > 0.0f) {
            // A presser also sprints through its own area when that is hot.
            const bool hot_here = b.role != botroute::Role::kPress &&
                (belief_->killbox_at(ctx, mz) >= 0.85f);
            if (!hot_here) {
                hot_ahead = false;
                const uint8_t next = next_on_way(b, mz);
                const auto ex_slice = graph_->exit_slice(mz);
                float best = 1e30f;
                for (std::size_t ei = 0; ei < ex_slice.second; ++ei) {
                    const auto& ex = ex_slice.first[ei];
                    if (ex.to_zone >= Z || !zone_is_hot(ex.to_zone)) continue;
                    const bool on_path = (next != kNoZone) ? ex.to_zone == next
                        : (ex.to_zone == out.target_zone ||
                           (wd_goal < kWalkUnreachable &&
                            graph_->walk_time_ds(ex.to_zone, out.target_zone) < wd_goal));
                    if (!on_path) continue;
                    const Vec3f p0{ex.p0[0], ex.p0[1], ex.p0[2]}, p1{ex.p1[0], ex.p1[1], ex.p1[2]};
                    const float d = dist_to_segment(in.origin, p0, p1);
                    if (d < best) {
                        best = d;
                        door.on = true;
                        door.p0 = p0;
                        door.p1 = p1;
                        door.at = slow_at;
                    }
                }
                // Already slow near the same way in: stay slow
                door.slow = door.on && b.door.on && b.door.slow &&
                            detail::dist3d_sq(door.p0, b.door.p0) < 1.0f && detail::dist3d_sq(door.p1, b.door.p1) < 1.0f;
                if (!door.on || best > slow_at) ++stats_.corner_later;
            }
        }
        if (hot_ahead) {
            out.pace_pref = 2;  // careful walk, gun UP!
        }
    }
#endif
    b.door = door;
    if (win.has_look) {
        out.look_mode = botbody::kLookModeOverrideSoft;
        out.look_pt = win.look_pt;
        out.has_look_pt = true;
    }

    // Mint monotonic high-bit goal_seq only when goal (intent/zone/pos) actually changes
    // or when a mid-match bots_route_spread change invalidated the cached corridor!
    if (same_goal && !in.corridor_bad_path) {
        out.goal_seq = b.last_decision.goal_seq;
        b.committed_hold_on_arrival = win.hold_on_arrival;
        b.committed_hunt_ent =
            (out.intent == INTENT_NEMESIS_HUNT || out.intent == INTENT_STREAKER_HUNT) ? win.hunt_ent : -1;
    } else {
        b.route_spread_dirty = false;
        ++b.goal_seq;
        if (b.goal_seq < 0x40000001u) b.goal_seq = 0x40000001u;
        out.goal_seq = b.goal_seq;
        b.commit_until_ms = in.now_ms + 4500;
        b.committed_obj_slot = win.obj_slot;
        b.committed_hunt_ent =
            (out.intent == INTENT_NEMESIS_HUNT || out.intent == INTENT_STREAKER_HUNT) ? win.hunt_ent : -1;
        b.committed_site_lock = win.is_site_lock;
        b.committed_hold_on_arrival = win.hold_on_arrival;
        if (dt != nullptr) {
            const BrainDecisionOut& old = b.last_decision;
            uint32_t why = in.corridor_bad_path ? kNumberBadPath : 0u;
            if (!old.valid) {
                why |= kNumberFirst;
            } else {
                if (old.intent != out.intent) why |= kNumberReason;
                if (old.target_zone != out.target_zone) why |= kNumberZone;
                if (detail::dist3d_sq(old.goal_pos, out.goal_pos) > 24.0f * 24.0f) why |= kNumberPlace;
            }
            trace_number(bot_ent, out.goal_seq, in.now_ms, why);
        }
    }
    if (dt != nullptr) {
        dt->pick.pos = out.goal_pos;  // after hold cover
        dt->pick.radius = out.goal_radius;
        dt->pick.commit_until_ms = b.commit_until_ms;
    }
    if (win.joins_press) ++stats_.role_joins;
    if (out.intent == INTENT_ANTICIPATE && b.wait.on) {
        if (!b.wait.counted) {
            b.wait.counted = true;
            ++stats_.role_waits;
            if (b.wait.from_foresight) ++stats_.foresight_wait_entries;
        }
        if (b.wait.from_foresight) ++stats_.foresight_wait_ticks;
    }

    // Emit optional tactical effect-sink action (airstrike/grenade/mine/interact/AA/swap)
    BrainActionKind act_k = win.act_kind;
    Vec3f act_pt = win.act_pt;
    int32_t act_ent = -1;
    int32_t act_param = win.act_param;
#ifdef BRAIN_MUTANT_PLAY_NADE_OFF_LEAKS_ACTION
    const bool nade_ok = true;
#else
    const bool nade_ok = play_nade_;
    if (!nade_ok && (act_k == ACT_THROW_FRAG || act_k == ACT_THROW_TACTICAL || act_k == ACT_PLACE_MINE)) {
        act_k = ACT_NONE;
        act_pt = Vec3f{};
        act_param = 0;
    }
#endif

    // Infected covered-TI tuck-drop on the FINAL winning push decision
    // (INTENT_BELIEF_HUNT || INTENT_OBJECTIVE) so ear_inv & LMS_SWARM never starve TI drops near loud fortresses!
    if (is_infected_hunter && act_k == ACT_NONE &&
        (out.intent == INTENT_BELIEF_HUNT || out.intent == INTENT_OBJECTIVE) &&
        tactical_utility_ && nade_ok && !in.in_hands_busy && !in.has_target &&
        (b.prof.equip_mask & kEquipTi) != 0u && !b.holdout_mine_planted &&
        graph_->zone(mz)->cover_count > 0u && infect_hotspot_z < Z) {
        const uint16_t wd_fort = graph_->walk_time_ds(mz, infect_hotspot_z);
        if (wd_fort != kWalkUnreachable && wd_fort <= 45u) {
            act_k = ACT_PLACE_MINE;
            act_pt = in.origin;
            act_param = 0;
        }
    }

    if (act_k == ACT_SHOOT_AIRSTREAK && sky_guns_ != 0) {
#ifndef BRAIN_MUTANT_SKY_ACTION_DROPS_TARGET
        if (const botsky::Craft* c = sky_pick_craft(bot_ent, in.team, in.origin, in.now_ms)) {
            act_ent = c->ent;
            act_pt = Vec3f{c->pos[0], c->pos[1], c->pos[2]};
        }
        act_param = static_cast<int32_t>(sky_group(bot_ent));
#endif
    }

    // Anti-air priority: goal's own action goes first; launcher shot goes before side actions
    // (flash/stun, swap-back, top-up reload, streaks, frags).
    if (sky_guns_ != 0 && sky_line_ != nullptr) {
        const bool goal_act = (act_k != ACT_NONE && act_k != ACT_SHOOT_AIRSTREAK);
        eval_sky_launcher(bot_ent, in, out, goal_act);
        if (b.sky_out.what == botsky::Do::Shoot &&
#ifndef BRAIN_MUTANT_SKY_SHOT_BEFORE_GOAL
            act_k == ACT_NONE
#else
            true
#endif
        ) {
            act_k = ACT_SHOOT_AIRSTREAK;
            act_pt = b.sky_target_pos;
#ifndef BRAIN_MUTANT_SKY_ACTION_DROPS_TARGET
            act_ent = b.sky_target_ent;
            act_param = static_cast<int32_t>(b.sky_out.group);
#else
            act_ent = -1;
            act_param = 0;
#endif
        }
    }

    // Tactical Utility v2.0 Helper 4: pick_combat_utility() (Rolling Core Buddy Pop-Flash, Killer-Spot cooked window
    // flushes, staggered opening pre-nades, Airborne Burst C4 [Unc grounded only], Riot Shield counters,
    // >=2.2 s safe chase-bait mines, showoff Knives, visible-turret EMP; gun/oic HARD OFF & 12 s / 4 s flash lockouts!).
    if (tactical_utility_ && nade_ok && act_k == ACT_NONE && !in.in_hands_busy &&
        botutil::utility_mode_allowed(static_cast<botutil::ModeId>(mode_id_)) &&
        (in.now_ms - b.last_action_ms) >= kActionWaitMs) {
        const auto& blink = buddy_.link_of(bot_ent);
        const bool is_buddy_sup = buddy_active_flag() &&
                                  (blink.buddy_role == botbuddy::ROLE_WINGMAN || blink.buddy_role == botbuddy::ROLE_OVERWATCH) &&
                                  blink.buddy_ent >= 0 && blink.buddy_ent < static_cast<int>(kMaxBots);
        const bool entry_push = is_buddy_sup && (out.target_zone < Z) &&
                                (ctx >= 0 && belief_->expected_enemies(ctx, out.target_zone) >= 0.25f);
        const int32_t elapsed_ms = (match_.time_limit_ms > match_.time_left_ms) ? (match_.time_limit_ms - match_.time_left_ms) : 0;
        const bool opening_win = (elapsed_ms >= 0 && elapsed_ms <= 12000) && ((match_.mode_flags & kModeFlagFixedSpawns) != 0u);
        botutil::CombatUtilInput cui{};
        cui.enabled = true;
        cui.mode = static_cast<botutil::ModeId>(mode_id_);
        cui.nade_tempo = nade_tempo_;
        cui.equip_mask = b.prof.equip_mask;
        cui.archetype_id = static_cast<uint8_t>(b.prof.archetype);
        cui.bot_slot = static_cast<uint8_t>(bot_ent);
        cui.bot_team = in.team;
        cui.target_zone = ((ks_active || ks_passive_local) ? b.killer_spot.killer_zone : out.target_zone);
        cui.now_ms = (in.now_ms > 0) ? static_cast<uint32_t>(in.now_ms) : 0u;
        cui.hardcore = (match_.mode_flags & kModeFlagHardcore) != 0u;
        cui.skill = to_util_skill(bsp);
        cui.human_stealth_near = human_stealth_near;
        cui.is_buddy_support = is_buddy_sup;
        cui.entry_approaching_room = entry_push;
        cui.entry_in_blast_cone = b.util_ctx.friendly_in_blast_cone;
        cui.is_opening_round = opening_win;
        cui.opening_lockout_active = false;
        cui.team_opening_throws_used = (tctx >= 0 && tctx < 2) ? team_opening_nades_used_[static_cast<std::size_t>(tctx)] : 0;
        cui.target_has_riot_shield = b.util_ctx.target_has_riot_shield;
        cui.target_is_killer_window = (ks_active && (graph_->walk_time_ds(mz, b.killer_spot.killer_zone) <= 45u)) ||
                                      ks_passive_local;
        cui.target_behind_low_cover = b.util_ctx.target_behind_low_cover;
        cui.dist_to_target_u = (b.util_ctx.dist_to_target_u >= 0.0f) ? b.util_ctx.dist_to_target_u : 9999.0f;
        cui.friendly_in_blast_cone = b.util_ctx.friendly_in_blast_cone;
        cui.airburst_rate_dial = b.util_ctx.airburst_rate_dial;
        cui.retreating_hurt = (in.health > 0 && in.health <= 45) || (out.intent == INTENT_COVER_RETREAT);
        cui.behind_hard_cover = b.util_ctx.behind_hard_cover;
        cui.chaser_walk_lead_ds = b.util_ctx.chaser_walk_lead_ds;
        cui.out_of_ammo = (in.clip_ammo == 0 && in.reserve_ammo == 0 && in.clip_size > 0);
        cui.target_stunned_or_unaware = b.util_ctx.target_stunned_or_unaware;
        cui.visible_enemy_turret = b.util_ctx.visible_enemy_turret;
        const auto cuo = botutil::pick_combat_utility(cui, flash_lockouts_);
        b.last_combat_util = cuo;
        if (cuo.action != botutil::COMBAT_NONE) {
            const Vec3f c_pt = (cuo.action == botutil::COMBAT_KILLER_SPOT_COOK && (ks_active || ks_passive_local))
                ? b.killer_spot.killer_pos
                : out.goal_pos;
            if (cuo.action == botutil::COMBAT_ROLLING_POP_FLASH || cuo.action == botutil::COMBAT_EMP_VISIBLE_TURRET ||
                (cuo.action == botutil::COMBAT_RIOT_SHIELD_COUNTER && cuo.item_bit == botutil::kEquipStun)) {
                act_k = ACT_THROW_TACTICAL;
                act_pt = c_pt;
                act_param = 0;
            } else if (cuo.action == botutil::COMBAT_CHASE_BAIT_MINE) {
                act_k = ACT_PLACE_MINE;
                act_pt = in.origin;
                act_param = 0;
            } else {
                act_k = ACT_THROW_FRAG;
                act_pt = c_pt;
                act_param = cuo.cook_frag ? 1 : (cuo.alt_detonate_midair ? 2 : 0);
                if (cuo.action == botutil::COMBAT_OPENING_PRE_NADE && tctx >= 0 && tctx < 2) {
                    ++team_opening_nades_used_[static_cast<std::size_t>(tctx)];
                }
            }
        }
    }

    // Attack roles: a presser's flash or stun, just before it goes in (the plan's press posture)
    bool press_throw = false;
    if (nade_ok && act_k == ACT_NONE && b.role == botroute::Role::kPress && !in.has_target && !in.in_hands_busy && ctx >= 0 &&
        (b.prof.equip_mask & kEquipFlashStun) != 0u && (in.now_ms - b.press_throw_ms) >= kPressThrowMs &&
        out.target_zone < Z && out.target_zone != mz &&
#ifndef BRAIN_MUTANT_PRESS_THROWS_FROM_ANYWHERE
        graph_->walk_time_ds(mz, out.target_zone) <= kPressThrowDs &&
#endif
        belief_->expected_enemies(ctx, out.target_zone) >= kPressThrowEnemies) {
        act_k = ACT_THROW_TACTICAL;
        act_pt = out.goal_pos;
        act_param = 0;
        press_throw = true;
    }

    // Low-clip reload: top up a low clip between fights, before a streak or a frag, and do nothing else on the side
    // while that reload runs (the goal's own action still goes first).
    // Before that, switch back to its main gun: it need not reload the sidearm first.
    const bool topping_up = top_up_running(b, in);
    const bool may_tidy = act_k == ACT_NONE && !topping_up && !win.urgent_interrupt;
    const bool want_swap_back = may_tidy && !win.wants_close_gun && !b.sky.trying() && swap_back_wanted(b, in);
    const bool want_top_up = may_tidy && !want_swap_back && !b.sky.trying() && top_up_wanted(b, in);
    if (want_swap_back) act_k = ACT_SWITCH_PRIMARY;
    if (want_top_up) act_k = ACT_RELOAD;

    bool past_strike = false;
    if (act_k == ACT_NONE && !topping_up && !in.in_hands_busy && !in.has_target &&
        (in.now_ms - b.last_action_ms) >= 3000) {
        // Opportunistic honest streak / frag check via Belief sureness bars!
        if ((b.prof.streak_ready_mask & kStreakAirstrike) != 0u) {
            const auto sq = belief_->query_airstrike(bot_ent, 500.0f);
            if (sq.ok) {
                act_k = ACT_CALL_STREAK;
                act_pt = Vec3f{sq.target_pt.x, sq.target_pt.y, sq.target_pt.z};
                act_param = static_cast<int32_t>(kStreakAirstrike);
            }
        }
        // Killstreaks Phase 1A: a kept airstrike never blocks calling a UAV (bots_uav_past_strike retired).
        const bool has_strike = (b.prof.streak_ready_mask & kStreakAirstrike) != 0u;
        const bool kept = has_strike && act_k == ACT_NONE;
#ifdef BRAIN_MUTANT_KEPT_AIRSTRIKE_BLOCKS_UAV
        const bool may_uav = !has_strike;
#else
        const bool may_uav = !has_strike || kept;
#endif
#ifdef BRAIN_MUTANT_FRAG_SWITCH_IGNORED
        const bool may_frag = !has_strike || kept;
#else
        const bool may_frag = !has_strike || (kept && frag_past_strike_);
#endif
        if (may_uav && (b.prof.streak_ready_mask & kStreakUav) != 0u) {
            act_k = ACT_CALL_STREAK;
            act_param = static_cast<int32_t>(kStreakUav);
            past_strike = kept;
        } else if (nade_ok && may_frag && (b.prof.equip_mask & kEquipFrag) != 0u && tr.camp_bias < 0.7f) {
            const auto gq = belief_->query_grenade(bot_ent, mz, 256.0f, 336.0f, 1100.0f);
            if (gq.ok) {
                act_k = ACT_THROW_FRAG;
                act_pt = Vec3f{gq.target_pt.x, gq.target_pt.y, gq.target_pt.z};
                past_strike = kept;
            }
        }
    }

    const int32_t act_cd_ms = (act_k == ACT_INTERACT_USE) ? 300 : kActionWaitMs;
    if (act_k != ACT_NONE && !in.in_hands_busy && (in.now_ms - b.last_action_ms) >= act_cd_ms) {
        ++b.action_seq;
        out.action.kind = act_k;
        out.action.target_pt = act_pt;
        out.action.target_ent = act_ent;
        out.action.param_int = act_param;
        out.action.action_seq = b.action_seq;
        b.pending_action = out.action;
        b.last_action_ms = in.now_ms;
        if (living_on && act_k == ACT_CALL_STREAK) {
            push_chat_event(static_cast<uint8_t>(bot_ent), -1, CHAT_STREAK_CALL,
                            static_cast<uint8_t>(act_param & 0xFF), in.now_ms);
        }
        if (act_k == ACT_INTERACT_USE && win.is_fake_defuse_tap) {
            b.fake_defuse_stage = 2u;
            b.fake_defuse_tap_ms = in.now_ms;
            b.fake_defuse_hold_until_ms = in.now_ms + kFakeDefuseTapHoldMs + kFakeDefuseBaitHoldMs;
            b.fake_defuse_watch_zone = win.fake_watch_zone;
            b.fake_defuse_watch_pt = win.look_pt;
            b.fake_defuse_cover_pt = win.fake_cover_pt;
            ++stats_.fake_defuse_taps;
        }
        if (act_k == ACT_PLACE_MINE) {
            b.holdout_mine_planted = true;
            b.holdout_mine_zone = b.holdout_zone;
            b.mine_near_since_ms = -1;
#ifndef BRAIN_MUTANT_A_PLACED_MINE_KEEPS_THE_MINE_SPOT
            b.mine_spot = {};
#endif
        }
        if (press_throw) {
            b.press_throw_ms = in.now_ms;
            ++stats_.press_throws;
        }
        if (past_strike) ++(act_k == ACT_THROW_FRAG ? stats_.frags_past_strike : stats_.uavs_past_strike);
        if (act_k == ACT_SWITCH_SECONDARY) ++stats_.close_swaps;
        if (want_swap_back) {
            b.swap_back_ms = in.now_ms;
            ++stats_.swap_backs;
        }
        if (want_top_up) {
            b.top_up_ms = in.now_ms;
            b.top_up_clip = in.clip_ammo;
            b.top_up_seen = false;
            ++stats_.top_up_presses;
        }
        ++stats_.actions_emitted;
    }
#ifndef BRAIN_MUTANT_TOP_UP_SPRINTS
    if (b.top_up_ms >= 0 && out.pace_pref == 1) out.pace_pref = 0;  // a sprint cancels the reload (0x42ba50)
#endif

    if (win.close_kept) ++stats_.close_kept;

    // Update telemetry counters
    switch (win.intent) {
        case INTENT_BLOODLUST_PUSH: ++stats_.bloodlust_pushes; break;
        case INTENT_HOLDOUT_ROTATE: ++stats_.holdout_rotations; break;
        case INTENT_BREACH_PUSH:
            // Count actual fresh breach pushes (intent/target transitions), not every 500 ms tick!
            if (!same_goal || !b.last_decision.valid || b.last_decision.intent != INTENT_BREACH_PUSH) {
                ++stats_.breach_pairs;
            }
            break;
        case INTENT_NEMESIS_HUNT:
            ++stats_.nemesis_hunts;
            // Component 5: stamp shared 60 s per-bot revenge cooldown on fresh INTENT_NEMESIS_HUNT entry!
            if (!b.last_decision.valid || b.last_decision.intent != INTENT_NEMESIS_HUNT) {
                b.revenge_cooldown_until_ms = in.now_ms + 60000;
            }
            break;
        case INTENT_STREAK_SHELTER: ++stats_.shelter_picks; break;
        case INTENT_STREAK_AA:      ++stats_.aa_picks; break;
        default: break;
    }
    if (nem_avoid) ++stats_.nemesis_avoids;

    b.last_decision = out;
    out.pace_pref = door_pace(b, in, out.pace_pref);  // not kept in last_decision: it is worked out on every step
    return out;
}

#if !defined(BOTNAV_USE_SPLIT_TU)
inline
#endif
void BrainEngine::update_route(int bot_ent, BotState& b, const BotBrainIn& in, const BrainDecisionOut& out, uint8_t mz, int ctx,
                  bool urgent, bool force_flank, bool is_escaping_carrier, bool allow_via_arm) noexcept {
    const uint32_t Z = graph_->zone_count();
    // Component 1: route ALL traveling bots (including Snipers/Holdouts/S&D Defenders/
    // Dom Guards/Infected Survivors), while keeping emergency survival scrambles (INTENT_COVER_RETREAT &
    // INTENT_STREAK_SHELTER) on direct immediate shortest path!
#ifdef BRAIN_MUTANT_PASSIVE_SKIPS_ROUTER
    if (!out.is_active_play || out.target_zone >= Z || out.target_zone == mz || in.corridor_arrived) {
        drop_route(bot_ent);
        return;
    }
#else
    if (out.intent == INTENT_COVER_RETREAT || out.intent == INTENT_STREAK_SHELTER ||
        out.target_zone >= Z || out.target_zone == mz || in.corridor_arrived) {
        drop_route(bot_ent);
        return;
    }
#endif
    botroute::Request r = route_request(bot_ent, b, in, mz, out.target_zone);
    r.urgency = urgent ? 1.0f : 0.3f;
    const auto& at = detail::attack_of(b.prof.archetype);
    r.kind = in.is_riotshield ? botroute::Kind::kBreacher : at.kind;

    // preserve Buddy REASON_LANE_PAIR Wingman cohesion=0 & variety_temp=0 and inherit Leader's corridor!
    bool is_lane_wingman = false;
    int lane_leader_ent = -1;
    if (buddy_active_flag()) {
        const auto& blink = buddy_.link_of(bot_ent);
        if (blink.buddy_role == botbuddy::ROLE_WINGMAN &&
            blink.buddy_reason == botbuddy::REASON_LANE_PAIR &&
            buddy_now_u(in.now_ms) < blink.buddy_until_ms &&
            blink.buddy_ent >= 0 && blink.buddy_ent < static_cast<int>(kMaxBots)) {
            is_lane_wingman = true;
            lane_leader_ent = blink.buddy_ent;
        }
    }

#ifdef BRAIN_MUTANT_ROUTE_NO_FALL_DMG_REFRESH
    const bool fall_dmg_escalated = false;
#else
    const bool fall_dmg_escalated = (r.avoid_fall_dmg && !b.route_avoided_fall_dmg);
#endif
    const bool keeps = b.route.ok && b.route.zones[b.route.n - 1u] == out.target_zone && b.route.on_lane(mz) &&
                       !fall_dmg_escalated &&
                       (!force_flank || urgent || b.role == botroute::Role::kFlank);
#ifdef BRAIN_MUTANT_REPLANS_EVERY_DECISION
    const bool plan_now = true;
    (void)keeps;
#else
    const bool plan_now = !keeps;
#endif
    if (in.corridor_bad_path) {
        b.route.steer = false;  // the way did not work: the shortest one until the next goal
        clear_via_gate(b);
    } else if (plan_now) {
        if (is_lane_wingman && lane_leader_ent >= 0) {
            const auto& lb = bots_[static_cast<std::size_t>(lane_leader_ent)];
            if (lb.active && lb.alive && lb.team == in.team && lb.route.ok &&
                lb.route.zones[lb.route.n - 1u] == out.target_zone && lb.route.on_lane(mz) &&
                (!r.avoid_fall_dmg || lb.route_avoided_fall_dmg)) {
                b.route = lb.route;
                b.route_avoided_fall_dmg = lb.route_avoided_fall_dmg;
                b.role = lb.role;
                r.role = b.role;
                if (allow_via_arm) {
                    init_via_gate_from_route(b, out.target_zone);
                }
                splitter_.claim(r, b.route);
                return;
            }
        }
        const auto lobby = route_lobby(in.team);
        const auto sc = botroute::spread_config(route_spread_pct_);
        if (force_flank && !urgent && sc.enabled) {
            b.role = botroute::Role::kFlank;
        } else {
            b.role = botroute::choose_role(r.kind, splitter_.fight(*graph_, r),
                                           detail::cohesion_of(b.prof.archetype) * r.coord,
                                           at.flank * botroute::flank_bias(lobby),
                                           route_spread_pct_, r.urgency);
        }
        switch (b.role) {
            case botroute::Role::kPress: ++stats_.role_press; break;
            case botroute::Role::kFlank: ++stats_.role_flank; break;
            case botroute::Role::kSlice: ++stats_.role_slice; break;
            default: break;
        }
        r.role = b.role;
        // Component 1: deterministic K=4 corridor variety temperature
        // (0.0 urgent/paired-wingman/0%-off, 0.45 TDM/KC/FFA/Infect roam, 0.30 non-urgent objectives/S&D >25 s).
        const bool is_roam_mode =
            (mode_id_ == botmode::MODE_WAR || mode_id_ == botmode::MODE_CONF || mode_id_ == botmode::MODE_DM ||
             mode_id_ == botmode::MODE_GUN || mode_id_ == botmode::MODE_OIC || mode_id_ == botmode::MODE_JUGG ||
             mode_id_ == botmode::MODE_INFECT || mode_id_ == botmode::MODE_UNKNOWN);
        const bool pause_split_now =
            (r.cohesion == 0.0f) && buddy_active_flag() &&
            buddy_.should_pause_route_split(bot_ent, buddy_now_u(in.now_ms));
        r.anti_dhl = battlefront_core_on() && sc.enabled && (r.urgency < 0.85f) &&
                     !is_lane_wingman && !pause_split_now && !is_non_respawn_protected(b, in);
        if (!sc.enabled || urgent || is_lane_wingman || pause_split_now) {
            r.variety_temp = 0.0f;
        } else {
            const float base_temp = is_roam_mode ? 0.45f : 0.30f;
            r.variety_temp = (route_spread_pct_ == 50)
                ? base_temp
                : detail::clampf(base_temp * sc.variety_scale + sc.variety_bonus, 0.0f, 0.90f);
        }
        // Rule 3 + Component 2: feed raw zone killbox heat, Game-Sense zone_death_weight,
        // 25 s corridor attrition memory, and 4 Hz cached belief watch_exposure across ALL modes!
        const auto bsp = effective_skill_profile(b);
        const float gs = skill_sheet_ ? bsp.game_sense : 60.0f;
        const bool tilted_hothead = (b.prof.archetype == ARCH_RAMBO || b.prof.archetype == ARCH_LOUDMOUTH) &&
                                    b.confidence < b.base_conf - 8.0f;
        r.death_heat = (ctx >= 0) ? belief_->killbox_array(ctx) : nullptr;
        float zone_w = botmode::curve3(gs, 0.45f, 1.15f, 1.85f);
        if (tilted_hothead) zone_w *= 0.35f;
        r.zone_death_weight = zone_w;
        r.watch_exposure = (ctx >= 0) ? belief_->exposure_array(ctx, in.now_ms) : nullptr;
        r.attrition_heat = (ctx >= 0) ? belief_->attrition_array(ctx) : nullptr;
        float att_w = botmode::curve3(gs, 0.25f, 0.55f, 0.90f);
        if (tilted_hothead) att_w *= 0.50f;
        r.attrition_weight = att_w;

        // per-BTZ-exit Entry-Doorway Killbox heat scaled by Game Sense
        float exit_heat[botroute::kMaxExits];
        const std::size_t E = std::min(belief_->exit_count(), static_cast<std::size_t>(botroute::kMaxExits));
        if (ctx >= 0 && E > 0u) {
            for (std::size_t ei = 0u; ei < E; ++ei) {
                exit_heat[ei] = belief_->exit_killbox_at(ctx, static_cast<std::uint16_t>(ei));
            }
            float exit_w = botmode::curve3(gs, 0.8f, 3.0f, 6.5f);
            if (gs >= 85.0f) exit_w = std::max(exit_w, 7.2f);  // Unc/Legend burns Front Door on 1 death!
            if (tilted_hothead) exit_w *= 0.35f;
            r.exit_death_heat = exit_heat;
            r.exit_death_len = E;
            r.exit_death_weight = exit_w;
        }
        // Pure 3D indoor-tunnel routing discount (-0.15f on enclosed multi-door corridors) for escaping carriers
        // and non-urgent Role::kFlank wraps > 25 ds (ZERO 2D |rn| coordinate bans!),
        // PLUS WS3.2 Fair Counter-Perch pinned-entrance reroute (+2.8f on pinned_red_z, +1.4f on 1-hop neighbors!).
        std::array<float, botroute::kMaxZones> extra_z{};
        bool any_extra_z = false;
        const uint16_t wd_to_goal = graph_->walk_time_ds(mz, out.target_zone);
        const bool indoor_discount_ok =
            is_escaping_carrier ||
            (!urgent && b.role == botroute::Role::kFlank && wd_to_goal != kWalkUnreachable && wd_to_goal > 25u);
        if (indoor_discount_ok) {
            std::array<uint8_t, 256> sp_excl{};
            build_tdm_spawn_excl_mask(b, sp_excl);
            if (is_escaping_carrier) {
                r.urgency = 0.60f;  // give escaping carriers detour slack to skirt hot/watched plazas via tunnels
            }
            for (uint32_t z = 0u; z < Z; ++z) {
                if (z == mz || z == out.target_zone) continue;
                const uint8_t zu = static_cast<uint8_t>(z);
                if (sp_excl[z] == 0u && is_enclosed_multi_door(zu)) {
                    extra_z[z] = -0.15f;
                    any_extra_z = true;
                }
            }
        }
        if (battlefront_flush_on() && in.team != kTeamNone) {
            const int ow_tctx = detail::team_to_ctx(in.team);
            if (ow_tctx >= 0) {
                const auto& slots = overwatch_threats_[static_cast<std::size_t>(ow_tctx)];
                for (const auto& th : slots) {
                    if (!th.active || in.now_ms >= th.expire_ms || th.pinned_red_z >= Z) continue;
                    const uint8_t prz = th.pinned_red_z;
                    if (prz != mz && prz != out.target_zone) {
                        extra_z[prz] += 2.8f;
                        any_extra_z = true;
                    }
                    const auto exs = graph_->exit_slice(prz);
                    for (std::size_t ei = 0u; ei < exs.second; ++ei) {
                        const uint8_t nb = exs.first[ei].to_zone;
                        if (nb < Z && nb != mz && nb != out.target_zone && nb != prz) {
                            extra_z[nb] += 1.4f;
                            any_extra_z = true;
                        }
                    }
                }
            }
        }
        if (any_extra_z) {
            r.extra_zone_cost = extra_z.data();
        }
        b.route = splitter_.plan(*graph_, r);
        b.route_avoided_fall_dmg = r.avoid_fall_dmg;
        if (allow_via_arm) {
            init_via_gate_from_route(b, out.target_zone);
        }
        r.death_heat = nullptr;
        r.watch_exposure = nullptr;
        r.zone_death_weight = 0.0f;
        r.attrition_heat = nullptr;
        r.attrition_weight = 0.0f;
        r.variety_temp = 0.0f;
        r.exit_death_heat = nullptr;
        r.exit_death_len = 0u;
        r.exit_death_weight = 0.0f;
        r.extra_zone_cost = nullptr;
        r.exposure_mask = nullptr;
        ++stats_.route_plans;
        if (b.route.peers > 0u) ++stats_.route_peers;
        if (b.route.steer) ++stats_.route_steers;
        if (b.route.splits_zones) ++stats_.route_zone_splits;
    }
    r.role = b.role;
    splitter_.claim(r, b.route);  // also keeps the claim fresh
}

#endif  // !BOTNAV_USE_SPLIT_TU || BOTNAV_TU_BRAIN_IMPL

}  // namespace botbrain
