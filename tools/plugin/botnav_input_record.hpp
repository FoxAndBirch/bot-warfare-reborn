#pragma once
// Records every input of the brain and the belief, so a program without the game can make the same choices again
// .
// botnav_input_replay.hpp reads these files. No Windows or engine calls, so input_replay.py can test it offline.
//
// RecBrain and RecBelief are BrainEngine and BeliefEngine with the same functions. Each input function writes its
// arguments and then calls the real one (or writes after the call if its answer is recorded too and nothing is asked
// in between). Calls inside the engines are not recorded, because a replay makes them again. Without an open
// recorder, each call only tests a pointer. The live-cover and hold-cover sight checks always go through a small
// function here, so their answers can be recorded.
//
// A recording starts before the belief's on_map_init, with the switches that outlive a map (write_state()). It ends
// at the game's shutdown. It is for the lab: it writes 1 MB blocks on the caller's thread. At kMaxFileBytes it
// writes an END record that says "full" and stops; what it has can still be replayed.
//
// THE FILE. "BNIR", u32 version, then records: u8 type, u16 size, the fields in order, little endian. Before the
// first record of a type there is a SCHEMA record (type 0): the type's number and name, and the name and kind of each
// field. A reader finds types and fields BY NAME, so a newer build can read an older file. Structs are written field
// by field (the fields() functions), never as raw memory. kFieldsComplete stops the build if a struct has a field
// that its list does not.
//
// NOT AN INPUT: const functions. The results of decide_bot, bot_drives and poll_action (with an action, and the first
// one without after that), the route plan after each decision, and a checksum of the belief after each step are
// recorded to compare with. So are the answers of trade_gap_chance and goal_is_urgent, which the spacing gap asks
// for. Its own recorder, RecGap, is in botnav_input_record_gap.hpp. The mover's and the body's are in
// botnav_input_record_body.hpp. They all write into the same file.
#include "botnav_belief.hpp"
#include "botnav_brain.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace botrec {

constexpr std::uint32_t kVersion = 1u;
constexpr std::size_t kBlockBytes = 1u << 20;
constexpr std::uint64_t kMaxFileBytes = 256ull << 20;
constexpr std::size_t kMaxRecordBytes = 65535u;
constexpr std::uint32_t kFullBeliefEvery = 20u;  // belief steps (4 a second) between two full copies

using Bytes = std::vector<std::uint8_t>;

// ------------------------------------------------------------------------------------------------ The messages
// The names in kTypeNames are the file's. Never reuse a name for something else.
enum class Type : std::uint8_t {
    Schema = 0, Begin, End, Switch,
    BrainNew, BrainMap, BrainRound, BrainSpawn, BrainPose, BrainGone, BrainProfile, BrainMatch, BrainClearObj,
    BrainObj, BrainDamage, BrainKill, BrainObjEvent, BrainTick, BrainDecide, BrainClearAction,
    Shot, BrainDecision, BrainRoute, BrainDrives, BrainAction,
    BeliefMap, BeliefTeams, BeliefRound, BeliefStop, BeliefGone, BeliefRoster, BeliefObserver, BeliefObjCtx,
    BeliefObjTeam, BeliefObjAll, BeliefSpawns, BeliefSmoke, BeliefNoSmoke, BeliefPin, BeliefCue, BeliefDeath,
    BeliefRespawn, BeliefFight, BeliefStep, BeliefFull,
    BrainGapChance, BrainUrgent,
    GapStart, GapSeed, GapRoute, GapStep, GapOut, GapClear, GapClearAll, GapCounters,
    MoverMap, MoverRound, MoverSpawn, MoverGone, MoverArmAir, MoverStep, MoverPlan, MoverNext, MoverGlass,
    MoverArm, MoverPoll, MoverAbort, MoverWalkable, MoverOut,
    BodyMap, BodyRound, BodySpawn, BodyGone, BodyProfile, BodyConfig, BodyPlan, BodyFriendly, BodyLauncher, BodyOut,
    LegsStart, LegsSeed, LegsStep, LegsFloor, LegsJoined, LegsOut, LegsClear, LegsClearAll, LegsCounters,
    BrainSky, BrainSkyBot, BrainSkyHit, BrainKitGrudge, BrainSkyDown, BrainSkyPlace,
    BeliefDamage, BeliefClearKillboxes, BrainLivingCfg, BrainBuddyMeta, BeliefThreatCue,
    BrainSkillProfile, BrainPreset, BrainModeCtx, BrainCarrierPing, BrainHumanCtx,
    BrainNadeTempo, BrainUtilCtx, BrainOrdHitmarker, BrainVantageMask, BrainChokeCommit, GapEchelon,
    BrainFloorProject, BrainZoneOfPos, MoverPointStance, MoverAbortLink,
    BrainRouteSpread, BrainPlayObj, BrainClearRoute, BeliefStepSlice, BeliefWriteProb, BrainProneUse, BrainChemistry, BrainHoldPatience, BrainSiegeState,
    BrainClearFireUse, BrainMineTempo, BrainLauncherTempo, BrainSdDefRoundState,
    Count
};
constexpr std::array<const char*, static_cast<std::size_t>(Type::Count)> kTypeNames{
    "schema", "begin", "end", "switch",
    "brain_new", "brain_map", "brain_round", "brain_spawn", "brain_pose", "brain_gone", "brain_profile",
    "brain_match", "brain_clear_obj", "brain_obj", "brain_damage", "brain_kill", "brain_obj_event", "brain_tick",
    "brain_decide", "brain_clear_action",
    "shot", "brain_decision", "brain_route", "brain_drives", "brain_action",
    "belief_map", "belief_teams", "belief_round", "belief_stop", "belief_gone", "belief_roster", "belief_observer",
    "belief_obj_ctx", "belief_obj_team", "belief_obj_all", "belief_spawns", "belief_smoke", "belief_no_smoke",
    "belief_pin", "belief_cue", "belief_death", "belief_respawn", "belief_fight", "belief_step", "belief_full",
    "brain_gap_chance", "brain_urgent",
    "gap_start", "gap_seed", "gap_route", "gap_step", "gap_out", "gap_clear", "gap_clear_all", "gap_counters",
    "mover_map", "mover_round", "mover_spawn", "mover_gone", "mover_arm_air", "mover_step", "mover_plan",
    "mover_next", "mover_glass", "mover_arm", "mover_poll", "mover_abort", "mover_walkable", "mover_out",
    "body_map", "body_round", "body_spawn", "body_gone", "body_profile", "body_config", "body_plan",
    "body_friendly", "body_launcher", "body_out",
    "legs_start", "legs_seed", "legs_step", "legs_floor", "legs_joined", "legs_out", "legs_clear",
    "legs_clear_all", "legs_counters",
    "brain_sky", "brain_sky_bot", "brain_sky_hit", "brain_kit_grudge", "brain_sky_down", "brain_sky_place",
    "belief_damage", "belief_clear_killboxes", "brain_living_cfg", "brain_buddy_meta", "belief_threat_cue",
    "brain_skill_profile", "brain_preset", "brain_mode_ctx", "brain_carrier_ping", "brain_human_ctx",
    "brain_nade_tempo", "brain_util_ctx", "brain_ord_hitmarker", "brain_vantage_mask", "brain_choke_commit",
    "gap_echelon", "brain_floor_project", "brain_zone_of_pos", "mover_point_stance", "mover_abort_link",
    "brain_route_spread", "brain_play_obj", "brain_clear_route", "belief_step_slice", "belief_write_prob",
    "brain_prone_use", "brain_chemistry", "brain_hold_patience", "brain_siege_state",
    "brain_clear_fire_use", "brain_mine_tempo", "brain_launcher_tempo", "brain_sd_def_round_state"};

using BrainVec = botbrain::Vec3f;
using BeliefVec = botnav::belief::Vec3f;

struct Begin { std::string map, btz_sha256, build; std::int32_t fresh_brain = 0; };
struct End { std::string why; std::uint64_t records = 0; };
struct Switch { std::string name; bool on = false; };
struct Empty {};
struct Now { std::int32_t now_ms = 0; };
struct EntNow { std::int32_t ent = -1; std::int32_t now_ms = 0; };
struct Ent { std::int32_t ent = -1; };

struct BrainMap {
    bool graph = false, belief = false, has_gametype = false, has_map = false;
    std::uint64_t seed = 0;
    std::int32_t chem_override = -1;
    std::string gametype, map;
    std::int32_t prev_auto_chem = -1;
    bool unc_lobby = false;
};
struct BrainPose {
    std::int32_t ent = -1, team = 0;
    bool alive = false;
    BrainVec origin{};
    std::uint8_t zone = 0;
};
struct BrainProfile { std::int32_t ent = -1; botbrain::BotProfileIn profile{}; bool reseed = true; };
struct BrainObj { std::uint32_t slot = 0; botbrain::ObjectiveDescriptor desc{}; bool ok = false; };
struct BrainDamage {
    std::int32_t victim = -1, attacker = -1, damage = 0, now_ms = 0;
    float dir_x = 0.0f, dir_y = 0.0f, dir_z = 0.0f;
    bool hit_off_axis = false;
};
struct BrainKill { std::int32_t killer = -1, victim = -1; bool humil = false; std::int32_t now_ms = 0; };
struct BrainObjEvent { std::int32_t ent = -1; bool success = false; float weight = 0.0f; };
struct BrainLivingCfg {
    bool grudge_on = true;
    std::int32_t grudge_max = 2;
    bool hunt_on = true;
    std::int32_t hunt_streak = 5;
    std::int32_t hunt_bots = 2;
};
struct BrainBuddyMeta {
    std::int32_t ent = -1;
    botbrain::BuddySlotMeta meta{};
};
struct BrainSkillProfile {
    std::int32_t ent = -1;
    botskill::BotSkillProfile prof{};
};
struct BrainPreset {
    std::int32_t ent = -1;
    botskill::PresetId preset = botskill::PresetId::kRegular;
};
struct BrainModeCtx {
    std::int32_t ent = -1;
    botbrain::BotModeContext ctx{};
};
struct BrainCarrierPing {
    std::int32_t team = 0;
    botmode::PublicCarrierPing ping{};
};
struct BrainHumanCtx {
    std::int32_t team = 0;
    botmode::HumanContext hc{};
};
struct BrainNadeTempo {
    std::int32_t tempo = 0;
};
struct BrainMineTempo {
    std::int32_t tempo = 0;
};
struct BrainLauncherTempo {
    std::int32_t tempo = 0;
};
struct BrainRouteSpread {
    std::int32_t pct = 50;
};
struct BrainPlayObj {
    std::int32_t mode = 0;
};
struct BrainProneUse {
    std::int32_t level = -1;
};
struct BrainChemistry {
    std::int32_t chem = -1;
};
struct BrainHoldPatience {
    std::int32_t level = -1;
};
struct BrainSiegeState {
    std::uint32_t round_idx = 0u;
    std::int32_t initial_blitz_team = 0;
    bool bound_once = false;
};
struct BrainSdDefRoundState {
    std::uint8_t last_pb_0 = 0u;
    std::uint8_t last_pb_1 = 0u;
    bool has_last_0 = false;
    bool has_last_1 = false;
    std::uint8_t prev_hot_0 = 0u;
    std::uint8_t prev_hot_1 = 0u;
    std::uint8_t last_def_team = 0u;
};
struct BeliefStepSlice {
    std::int32_t now_ms = 0, phase_idx = 0, num_phases = 1;
    bool smoke_callback = false;
    std::uint64_t checksum = 0;
};
struct BeliefWriteProb {
    std::int32_t ctx = 0, ent = -1;
    Bytes dist;
};
struct BrainUtilCtx {
    std::int32_t ent = -1;
    botbrain::BotUtilContext uctx{};
};
struct BrainVantageMask {
    Bytes mask;
};
struct BrainChokeCommit {
    std::int32_t ent = -1;
    botbrain::ChokeReactOut cro{};
    std::int32_t now_ms = 0;
    BrainVec bot_origin{};
    std::uint8_t my_zone = botbrain::kNoZone;
    bool has_split_targets = false;
    BrainVec wide_pos{};
    BrainVec tight_pos{};
};
struct BrainOrdHitmarker {
    std::int32_t ent = -1;
    BrainVec hit_point{};
    bool got_hitmarker = false;
    bool hit_blast_shield = false;
    bool was_tactical = false;
    std::int32_t now_ms = 0;
    botutil::HitmarkerOut out{};
};
struct BrainDecide { std::int32_t ent = -1; botbrain::BotBrainIn in{}; };
// sky: a sky-guns line. Else fire: a low-cover line. Else hold: a hold-cover line, or a retreat line.
// Files from before sky guns have no sky, and no such line.
struct Shot { bool hold = false, fire = false, sky = false; BrainVec from{}, to{}; std::uint8_t answer = 0; };
struct BrainFloorProject { BrainVec in_pt{}; bool ok = false; BrainVec out_pt{}; };
struct BrainZoneOfPos { BrainVec in_pt{}; std::uint8_t zone_id = botbrain::kNoZone; };
struct BrainDecision { std::int32_t ent = -1; botbrain::BrainDecisionOut out{}; };
struct BrainRoute { std::int32_t ent = -1; std::uint8_t role = 0; std::uint64_t checksum = 0; };
struct BrainDrives { std::int32_t ent = -1, now_ms = 0; botbrain::BotDrivesView view{}; };
struct BrainAction { std::int32_t ent = -1; botbrain::BrainActionOut action{}; };
struct BrainGapChance { std::int32_t ent = -1, team = 0; float chance = 0.0f; };
struct BrainUrgent { std::int32_t ent = -1; bool urgent = false; };
// One put_sky() call. ok: its answer. sum: the whole list after it (sky_sum()).
struct BrainSky {
    std::int32_t index = 0, count = 0, now_ms = 0, number = 0;
    botsky::Kind kind = botsky::kNoAircraft;
    std::int32_t ent = -1, team = 0, owner = -1, appeared_ms = 0, left = -1;
    BrainVec pos{}, vel{};
    bool ok = false;
    std::uint64_t sum = 0;
};
static_assert(sizeof(botsky::Craft) == 52u, "a new field of botsky::Craft has to be in BrainSky too");

inline BrainSky sky_of(std::int32_t index, std::int32_t count, const botsky::Craft& c, std::int32_t now_ms) {
    BrainSky m;
    m.index = index;
    m.count = count;
    m.now_ms = now_ms;
    m.number = c.number;
    m.kind = c.kind;
    m.ent = c.ent;
    m.team = c.team;
    m.owner = c.owner;
    m.appeared_ms = c.appeared_ms;
    m.left = c.left;
#ifndef RECORD_MUTANT_SKY_FORGETS_PLACES
    m.pos = BrainVec{c.pos[0], c.pos[1], c.pos[2]};
#endif
    m.vel = BrainVec{c.vel[0], c.vel[1], c.vel[2]};
    return m;
}
inline botsky::Craft craft_of(const BrainSky& m) {
    botsky::Craft c;
    c.number = m.number;
    c.kind = m.kind;
    c.ent = m.ent;
    c.team = m.team;
    c.owner = m.owner;
    c.appeared_ms = m.appeared_ms;
    c.pos = {m.pos.x, m.pos.y, m.pos.z};
    c.vel = {m.vel.x, m.vel.y, m.vel.z};
    c.left = m.left;
    return c;
}
// Everything the aircraft list holds now
inline std::uint64_t sky_sum(const botsky::SkyList& list, std::int32_t now_ms) {
    std::uint64_t h = 1469598103934665603ull;
    const auto add = [&h](std::int32_t v) { h = (h ^ static_cast<std::uint32_t>(v)) * 1099511628211ull; };
    const int n = list.size(now_ms);
    add(n);
    for (int i = 0; i < n; ++i) {
        const botsky::Craft& c = list.at(i);
        for (const int v : {c.number, static_cast<int>(c.kind), c.ent, c.team, c.owner, c.appeared_ms, c.left}) add(v);
        for (const float f : c.pos) add(std::bit_cast<std::int32_t>(f));
        for (const float f : c.vel) add(std::bit_cast<std::int32_t>(f));
    }
    return h;
}
struct BrainSkyBot {
    std::int32_t ent = -1;
    botsky::SkyBotIn bot{};
    std::uint64_t sum = 0;
};
struct BrainSkyHit {
    std::int32_t victim = -1;
    botsky::Kind kind = botsky::kNoAircraft;
    std::int32_t now_ms = 0;
    std::uint64_t sum = 0;
};
struct BrainKitGrudge {
    std::int32_t bot_ent = -1, target_ent = -1;
    float floor_val = 0.0f;
};
struct BrainSkyDown {
    std::int32_t shooter_ent = -1, pilot_ent = -1;
    bool pilot_is_human = false;
    std::int32_t now_ms = 0;
};
// op: 0=drop, 1=forget, 2=spawned, 3=take
struct BrainSkyPlace {
    std::uint8_t op = 0;
    botsky::PlaceAsk ask{};
    bool ok = false;
};
inline std::uint64_t sky_bot_sum(const botbrain::BrainEngine& br, std::int32_t ent) {
    std::uint64_t h = 1469598103934665603ull;
    const auto add = [&h](std::int32_t v) { h = (h ^ static_cast<std::uint32_t>(v)) * 1099511628211ull; };
    const botsky::SkyBotIn s = br.sky_bot(ent);
    for (const int v : {int{s.loaded}, s.spare, int{s.can_lock}, int{s.spawn_perk}, int{s.planting}, int{s.defusing},
                        int{s.last_stand}, int{s.in_streak}, s.updated_ms, br.sky_ground_hit_ms(ent)}) {
        add(v);
    }
    for (int k = static_cast<int>(botsky::kAttackHeli); k <= static_cast<int>(botsky::kReaper); ++k) {
        add(br.sky_air_hit_ms(ent, static_cast<botsky::Kind>(k)));
    }
    return h;
}

struct BeliefMap { bool graph = false, teambased = false, ok = false; };
struct BeliefTeams { bool teambased = false, ok = false; };
struct BeliefRoster { std::int32_t ent = -1, team = 0; bool active = false, alive = false; std::int32_t now_ms = 0; };
struct BeliefObserver {
    std::int32_t ent = -1;
    std::uint8_t zone = 0;
    float yaw = 0.0f, fov = 0.0f;
    bool in_smoke = false, alive = false, flashed = false, thermal = false;
};
struct BeliefObj { std::int32_t key = 0; bool given = false; Bytes zones; };  // key: context or team
struct BeliefSpawns { std::int32_t ctx = 0; bool given = false; Bytes zones; std::int32_t now_ms = 0; bool ok = false; };
struct BeliefSmoke { BeliefVec origin{}; float radius = 0.0f; std::int32_t start_ms = 0, duration_ms = 0; };
struct BeliefPin {
    std::int32_t observer = -1, enemy = -1;
    std::uint8_t zone = 0;
    std::int32_t now_ms = 0;
    bool has_feet = false;
    BeliefVec feet{};
    bool ok = false;
};
struct BeliefCue {
    std::int32_t observer = -1;
    std::uint8_t kind = 0, zone = 0;
    float conf = 0.0f;
    std::int32_t subject = -1, now_ms = 0;
    bool ok = false;
};
struct BeliefThreatCue {
    std::int32_t observer = -1;
    std::uint8_t kind = 0, zone = 0;
    BeliefVec pos{};
    std::int32_t now_ms = 0;
    float conf = 0.0f;
    std::int32_t subject = -1;
    bool ok = false;
};
struct BeliefDeath { std::int32_t victim = -1; std::uint8_t zone = 0; std::int32_t killer = -1, now_ms = 0; };
struct BeliefFight { std::int32_t ctx = 0; std::uint8_t zone = 0; float weight = 0.0f; };
// smoke_callback: step() got one. A replay has none, so it says that its inputs are incomplete.
struct BeliefStep { std::int32_t now_ms = 0; bool smoke_callback = false; std::uint64_t checksum = 0; };
struct BeliefFull { std::int32_t ctx = 0; Bytes expected; };  // expected enemies per area, floats

// ------------------------------------------------------------------------------------------------ Their fields
template <class V> constexpr void fields(V& v, Begin& m) {
    v("map", m.map); v("btz_sha256", m.btz_sha256); v("build", m.build); v("fresh_brain", m.fresh_brain);
}
template <class V> constexpr void fields(V& v, End& m) { v("why", m.why); v("records", m.records); }
template <class V> constexpr void fields(V& v, Switch& m) { v("name", m.name); v("on", m.on); }
template <class V> constexpr void fields(V&, Empty&) {}
template <class V> constexpr void fields(V& v, Now& m) { v("now_ms", m.now_ms); }
template <class V> constexpr void fields(V& v, EntNow& m) { v("ent", m.ent); v("now_ms", m.now_ms); }
template <class V> constexpr void fields(V& v, Ent& m) { v("ent", m.ent); }
template <class V> constexpr void fields(V& v, BrainMap& m) {
    v("graph", m.graph); v("belief", m.belief); v("has_gametype", m.has_gametype); v("has_map", m.has_map);
    v("seed", m.seed); v("chem_override", m.chem_override); v("gametype", m.gametype); v("map", m.map);
    v("prev_auto_chem", m.prev_auto_chem); v("unc_lobby", m.unc_lobby);
}
template <class V> constexpr void fields(V& v, BrainPose& m) {
    v("ent", m.ent); v("team", m.team); v("alive", m.alive); v("origin", m.origin); v("zone", m.zone);
}
template <class V> constexpr void fields(V& v, botbrain::BotProfileIn& m) {
    v("archetype", m.archetype); v("skill_band", m.skill_band); v("equip_mask", m.equip_mask);
    v("streak_ready_mask", m.streak_ready_mask); v("streak_count", m.streak_count);
    v("has_cqc_secondary", m.has_cqc_secondary); v("holding_secondary", m.holding_secondary);
    v("main_gun_ready", m.main_gun_ready); v("holding_close_gun", m.holding_close_gun);
    v("has_aa_launcher", m.has_aa_launcher); v("is_bomb_carrier", m.is_bomb_carrier);
    v("role_override", m.role_override); v("has_sky_lmg", m.has_sky_lmg); v("has_thermal", m.has_thermal);
    v("never_tilts", m.never_tilts);
}
template <class V> constexpr void fields(V& v, BrainProfile& m) {
    v("ent", m.ent); v.part("profile.", m.profile); v("reseed", m.reseed);
}
template <class V> constexpr void fields(V& v, botbrain::MatchStateIn& m) {
    v("now_ms", m.now_ms); v("mode_flags", m.mode_flags); v("score_axis", m.score_axis);
    v("score_allies", m.score_allies); v("score_limit", m.score_limit); v("time_left_ms", m.time_left_ms);
    v("time_limit_ms", m.time_limit_ms); v("round_num", m.round_num); v("alive_axis", m.alive_axis);
    v("alive_allies", m.alive_allies); v("total_axis", m.total_axis); v("total_allies", m.total_allies);
    v("enemy_airstreak_axis", m.enemy_airstreak_axis); v("enemy_airstreak_allies", m.enemy_airstreak_allies);
    v("bomb_left_ms", m.bomb_left_ms);
}
template <class V> constexpr void fields(V& v, botbrain::ObjectiveDescriptor& m) {
    v("kind", m.kind); v("zone_id", m.zone_id); v("deliver_zone", m.deliver_zone); v("owner_team", m.owner_team);
    v("pos", m.pos); v("deliver_pos", m.deliver_pos); v("radius", m.radius); v("progress_01", m.progress_01);
    v("urgency", m.urgency); v("obj_flags", m.obj_flags); v("carrier_ent", m.carrier_ent);
    v("expire_ms", m.expire_ms); v("min_def", m.min_def); v("max_atk", m.max_atk);
}
template <class V> constexpr void fields(V& v, BrainObj& m) {
    v("slot", m.slot); v.part("desc.", m.desc); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, BrainDamage& m) {
    v("victim", m.victim); v("attacker", m.attacker); v("damage", m.damage); v("now_ms", m.now_ms);
    v("dir_x", m.dir_x); v("dir_y", m.dir_y); v("dir_z", m.dir_z); v("hit_off_axis", m.hit_off_axis);
}
template <class V> constexpr void fields(V& v, BrainKill& m) {
    v("killer", m.killer); v("victim", m.victim); v("humil", m.humil); v("now_ms", m.now_ms);
}
template <class V> constexpr void fields(V& v, BrainObjEvent& m) {
    v("ent", m.ent); v("success", m.success); v("weight", m.weight);
}
template <class V> constexpr void fields(V& v, BrainLivingCfg& m) {
    v("grudge_on", m.grudge_on); v("grudge_max", m.grudge_max);
    v("hunt_on", m.hunt_on); v("hunt_streak", m.hunt_streak); v("hunt_bots", m.hunt_bots);
}
template <class V> constexpr void fields(V& v, botbrain::BuddySlotMeta& m) {
    v("is_human", m.is_human); v("is_silenced", m.is_silenced);
    v("perks0", m.perks0); v("perks1", m.perks1);
    v("view_yaw", m.view_yaw); v("speed_xy", m.speed_xy);
    v("is_backing_up", m.is_backing_up); v("in_doorway", m.in_doorway);
    v("loud_pushing", m.loud_pushing);
}
template <class V> constexpr void fields(V& v, BrainBuddyMeta& m) {
    v("ent", m.ent); v.part("meta.", m.meta);
}
template <class V> constexpr void fields(V& v, botskill::BotSkillProfile& m) {
    v("preset", m.preset); v("reflexes", m.reflexes); v("aim", m.aim); v("habits", m.habits);
    v("game_sense", m.game_sense); v("steadiness", m.steadiness); v("calm_feet", m.calm_feet);
    v("never_tilts", m.never_tilts); v("whiskey_sway", m.whiskey_sway);
    v("unc_roster", m.unc_roster); v("unfair_override", m.unfair_override);
}
template <class V> constexpr void fields(V& v, BrainSkillProfile& m) {
    v("ent", m.ent); v.part("prof.", m.prof);
}
template <class V> constexpr void fields(V& v, BrainPreset& m) {
    v("ent", m.ent); v("preset", m.preset);
}
template <class V> constexpr void fields(V& v, botbrain::BotModeContext& m) {
    v("gun_tier", m.gun_tier); v("gun_weapon_class", m.gun_weapon_class);
    v("oic_lives_left", m.oic_lives_left); v("oic_ammo", m.oic_ammo);
    v("is_infected", m.is_infected); v("infect_started", m.infect_started);
    v("infect_final_uav", m.infect_final_uav);
    v("nearest_infected_dist_u", m.nearest_infected_dist_u);
    v("has_safe_ground_retreat", m.has_safe_ground_retreat);
    v("has_live_planted_mine", m.has_live_planted_mine);
}
template <class V> constexpr void fields(V& v, BrainModeCtx& m) {
    v("ent", m.ent); v.part("ctx.", m.ctx);
}
template <class V> constexpr void fields(V& v, botmode::PublicCarrierPing& m) {
    v("has_ping", m.has_ping); v("ping_pos", m.ping_pos); v("ping_age_ms", m.ping_age_ms);
    v("carrier_assassin_pro", m.carrier_assassin_pro); v("enemy_dest_pos", m.enemy_dest_pos);
}
template <class V> constexpr void fields(V& v, BrainCarrierPing& m) {
    v("team", m.team); v.part("ping.", m.ping);
}
template <class V> constexpr void fields(V& v, botmode::HumanContext& m) {
    v("present", m.present); v("alive", m.alive); v("same_team", m.same_team);
    v("killstreak", m.killstreak); v("origin", m.origin);
    v("sprinting_to_pickup", m.sprinting_to_pickup); v("carrying_objective", m.carrying_objective);
    v("in_or_near_drop_zone", m.in_or_near_drop_zone); v("drop_zone_free_crates", m.drop_zone_free_crates);
    v("stealth_loadout", m.stealth_loadout);
}
template <class V> constexpr void fields(V& v, BrainHumanCtx& m) {
    v("team", m.team); v.part("hc.", m.hc);
}
template <class V> constexpr void fields(V& v, BrainNadeTempo& m) {
    v("tempo", m.tempo);
}
template <class V> constexpr void fields(V& v, BrainMineTempo& m) {
    v("tempo", m.tempo);
}
template <class V> constexpr void fields(V& v, BrainLauncherTempo& m) {
    v("tempo", m.tempo);
}
template <class V> constexpr void fields(V& v, botbrain::BotUtilContext& m) {
    v("enemy_ti_spotted", m.enemy_ti_spotted); v("enemy_ti_safe_ambush", m.enemy_ti_safe_ambush);
    v("target_has_riot_shield", m.target_has_riot_shield);
    v("target_behind_low_cover", m.target_behind_low_cover);
    v("visible_enemy_turret", m.visible_enemy_turret);
    v("target_is_enemy_jugg", m.target_is_enemy_jugg);
    v("target_stunned_or_unaware", m.target_stunned_or_unaware);
    v("friendly_in_blast_cone", m.friendly_in_blast_cone);
    v("in_hard_cover", m.in_hard_cover); v("behind_hard_cover", m.behind_hard_cover);
    v("chaser_walk_lead_ds", m.chaser_walk_lead_ds);
    v("dist_to_target_u", m.dist_to_target_u); v("airburst_rate_dial", m.airburst_rate_dial);
    v("has_enemy_pos", m.has_enemy_pos); v("enemy_pos", m.enemy_pos);
}
template <class V> constexpr void fields(V& v, BrainUtilCtx& m) {
    v("ent", m.ent); v.part("uctx.", m.uctx);
}
template <class V> constexpr void fields(V& v, BrainVantageMask& m) {
    v("mask", m.mask);
}
template <class V> constexpr void fields(V& v, BrainFloorProject& m) {
    v("in_pt", m.in_pt); v("ok", m.ok); v("out_pt", m.out_pt);
}
template <class V> constexpr void fields(V& v, BrainZoneOfPos& m) {
    v("in_pt", m.in_pt); v("zone_id", m.zone_id);
}
template <class V> constexpr void fields(V& v, botbrain::ChokeReactOut& m) {
    v("kind", m.kind); v("death_zone", m.death_zone); v("from_zone", m.from_zone);
    v("entry_exit_id", m.entry_exit_id); v("entry_pos", m.entry_pos); v("death_pos", m.death_pos);
    v("hold_ms", m.hold_ms); v("avoid_ms", m.avoid_ms); v("next_cooldown_ms", m.next_cooldown_ms);
    v("partner_ent", m.partner_ent); v("partner_ready", m.partner_ready); v("wants_brake", m.wants_brake);
}
template <class V> constexpr void fields(V& v, BrainChokeCommit& m) {
    v("ent", m.ent); v.part("cro.", m.cro); v("now_ms", m.now_ms);
    v("bot_origin", m.bot_origin); v("my_zone", m.my_zone);
    v("has_split_targets", m.has_split_targets); v("wide_pos", m.wide_pos); v("tight_pos", m.tight_pos);
}
template <class V> constexpr void fields(V& v, botutil::HitmarkerOut& m) {
    v("action", m.action); v("followup_item_bit", m.followup_item_bit);
    v("gun_up_slice", m.gun_up_slice); v("cook_frag", m.cook_frag);
    v("recon_painted_team", m.recon_painted_team);
    v("room_caution_delta", m.room_caution_delta); v("target_pos", m.target_pos);
}
template <class V> constexpr void fields(V& v, BrainOrdHitmarker& m) {
    v("ent", m.ent); v("hit_point", m.hit_point); v("got_hitmarker", m.got_hitmarker);
    v("hit_blast_shield", m.hit_blast_shield); v("was_tactical", m.was_tactical);
    v("now_ms", m.now_ms); v.part("out.", m.out);
}
template <class V> constexpr void fields(V& v, botbrain::BotBrainIn& m) {
    v("now_ms", m.now_ms); v("alive", m.alive); v("remote_or_dead", m.remote_or_dead); v("team", m.team);
    v("origin", m.origin); v("my_zone", m.my_zone); v("health", m.health); v("ammo_frac", m.ammo_frac);
    v("has_blindeye", m.has_blindeye); v("has_assassin", m.has_assassin); v("has_target", m.has_target); v("visible_enemies", m.visible_enemies);
    v("corridor_arrived", m.corridor_arrived); v("corridor_bad_path", m.corridor_bad_path);
    v("is_bomb_carrier", m.is_bomb_carrier); v("holding_secondary", m.holding_secondary);
    v("in_hands_busy", m.in_hands_busy); v("clip_ammo", m.clip_ammo); v("clip_size", m.clip_size);
    v("reserve_ammo", m.reserve_ammo); v("reload_by_shell", m.reload_by_shell); v("reload_ms", m.reload_ms);
    v("is_reloading", m.is_reloading); v("is_sprinting", m.is_sprinting); v("is_riotshield", m.is_riotshield);
    v("vantage_hold_active", m.vantage_hold_active); v("vantage_rotate_now", m.vantage_rotate_now);
    v("gun_window_range", m.gun_window_range); v("tact_offangle_0_100", m.tact_offangle_0_100);
    v("sky_lock_ms", m.sky_lock_ms);
    v("has_ear_cue", m.has_ear_cue); v("ear_cue_pos", m.ear_cue_pos); v("ear_cue_zone", m.ear_cue_zone);
    v("ear_cue_rel", m.ear_cue_rel); v("ear_cue_ms", m.ear_cue_ms);
    v("mate_blocked_behind", m.mate_blocked_behind); v("mate_blocked_at_goal", m.mate_blocked_at_goal);
    v("mate_blocker_ent", m.mate_blocker_ent); v("mate_blocked_ms", m.mate_blocked_ms);
    v("blocking_teammate", m.blocking_teammate); v("blocked_mate_ent", m.blocked_mate_ent);
    v("blocked_mate_pos", m.blocked_mate_pos); v("blocking_mate_ms", m.blocking_mate_ms);
    v("oor_stalk_zone", m.oor_stalk_zone);
    v("on_ladder", m.on_ladder); v("recent_upward_climb", m.recent_upward_climb);
    v("eff_reload_ms", m.eff_reload_ms); v("near_hot_corner", m.near_hot_corner);
    v("mine_ammo", m.mine_ammo);
    v("max_health", m.max_health);
}
template <class V> constexpr void fields(V& v, BrainDecide& m) { v("ent", m.ent); v.part("in.", m.in); }
template <class V> constexpr void fields(V& v, Shot& m) {
    v("hold", m.hold); v("fire", m.fire); v("sky", m.sky); v("from", m.from); v("to", m.to); v("answer", m.answer);
}
template <class V> constexpr void fields(V& v, botbrain::BrainActionOut& m) {
    v("kind", m.kind); v("target_pt", m.target_pt); v("target_ent", m.target_ent); v("param_int", m.param_int);
    v("action_seq", m.action_seq);
}
template <class V> constexpr void fields(V& v, botbrain::BrainDecisionOut& m) {
    v("valid", m.valid); v("intent", m.intent); v("target_zone", m.target_zone); v("goal_active", m.goal_active);
    v("goal_seq", m.goal_seq); v("goal_pos", m.goal_pos); v("goal_radius", m.goal_radius);
    v("stance_pref", m.stance_pref); v("pace_pref", m.pace_pref); v("look_mode", m.look_mode);
    v("look_pt", m.look_pt); v("has_look_pt", m.has_look_pt); v("is_active_play", m.is_active_play);
    v("vantage_assigned", m.vantage_assigned); v("vantage_post_idx", m.vantage_post_idx);
    v("vantage_hold_cap_ms", m.vantage_hold_cap_ms);
    v("in_via_transit", m.in_via_transit); v("in_wave_stage", m.in_wave_stage);
    v("hold_reload_corner", m.hold_reload_corner);
    v.part("action.", m.action);
}
template <class V> constexpr void fields(V& v, BrainDecision& m) { v("ent", m.ent); v.part("out.", m.out); }
template <class V> constexpr void fields(V& v, BrainRoute& m) {
    v("ent", m.ent); v("role", m.role); v("checksum", m.checksum);
}
template <class V> constexpr void fields(V& v, botbrain::BotDrivesView& m) {
    v("confidence", m.confidence); v("hunger", m.hunger); v("pressure", m.pressure);
    v("base_confidence", m.base_confidence); v("base_hunger", m.base_hunger); v("nemesis_ent", m.nemesis_ent);
    v("nemesis_grudge", m.nemesis_grudge); v("angle_burn", m.angle_burn); v("holdout_zone", m.holdout_zone);
    v("bloodlust_active", m.bloodlust_active); v("breach_staging", m.breach_staging); v("archetype", m.archetype);
    v("nemesis_tier", m.nemesis_tier); v("streaker_ent", m.streaker_ent);
    v("mood", m.mood); v("mood_target_ent", m.mood_target_ent); v("never_tilts", m.never_tilts);
}
template <class V> constexpr void fields(V& v, BrainDrives& m) {
    v("ent", m.ent); v("now_ms", m.now_ms); v.part("view.", m.view);
}
template <class V> constexpr void fields(V& v, BrainAction& m) { v("ent", m.ent); v.part("action.", m.action); }
template <class V> constexpr void fields(V& v, BrainGapChance& m) {
    v("ent", m.ent); v("team", m.team); v("chance", m.chance);
}
template <class V> constexpr void fields(V& v, BrainUrgent& m) { v("ent", m.ent); v("urgent", m.urgent); }
template <class V> constexpr void fields(V& v, BrainSky& m) {
    v("index", m.index); v("count", m.count); v("now_ms", m.now_ms); v("number", m.number); v("kind", m.kind);
    v("ent", m.ent); v("team", m.team); v("owner", m.owner); v("appeared_ms", m.appeared_ms); v("left", m.left);
    v("pos", m.pos); v("vel", m.vel); v("ok", m.ok); v("sum", m.sum);
}
template <class V> constexpr void fields(V& v, botsky::SkyBotIn& m) {
    v("loaded", m.loaded); v("spare", m.spare); v("can_lock", m.can_lock); v("spawn_perk", m.spawn_perk);
    v("planting", m.planting); v("defusing", m.defusing); v("last_stand", m.last_stand); v("in_streak", m.in_streak);
    v("updated_ms", m.updated_ms);
}
template <class V> constexpr void fields(V& v, BrainSkyBot& m) {
    v("ent", m.ent); v.part("bot.", m.bot); v("sum", m.sum);
}
template <class V> constexpr void fields(V& v, BrainSkyHit& m) {
    v("victim", m.victim); v("kind", m.kind); v("now_ms", m.now_ms); v("sum", m.sum);
}
template <class V> constexpr void fields(V& v, botsky::PlaceAsk& m) {
    v("bot", m.bot); v("side", m.side); v("aircraft", m.aircraft); v("kind", m.kind); v("mood", m.mood);
    v("gunner", m.gunner); v("team_size", m.team_size); v("respawning", m.respawning); v("now_ms", m.now_ms);
}
template <class V> constexpr void fields(V& v, BrainKitGrudge& m) {
    v("bot_ent", m.bot_ent); v("target_ent", m.target_ent); v("floor_val", m.floor_val);
}
template <class V> constexpr void fields(V& v, BrainSkyDown& m) {
    v("shooter_ent", m.shooter_ent); v("pilot_ent", m.pilot_ent); v("pilot_is_human", m.pilot_is_human);
    v("now_ms", m.now_ms);
}
template <class V> constexpr void fields(V& v, BrainSkyPlace& m) {
    v("op", m.op); v.part("ask.", m.ask); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, BeliefMap& m) {
    v("graph", m.graph); v("teambased", m.teambased); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, BeliefTeams& m) { v("teambased", m.teambased); v("ok", m.ok); }
template <class V> constexpr void fields(V& v, BeliefRoster& m) {
    v("ent", m.ent); v("team", m.team); v("active", m.active); v("alive", m.alive); v("now_ms", m.now_ms);
}
template <class V> constexpr void fields(V& v, BeliefObserver& m) {
    v("ent", m.ent); v("zone", m.zone); v("yaw", m.yaw); v("fov", m.fov); v("in_smoke", m.in_smoke);
    v("alive", m.alive); v("flashed", m.flashed); v("thermal", m.thermal);
}
template <class V> constexpr void fields(V& v, BeliefObj& m) {
    v("key", m.key); v("given", m.given); v("zones", m.zones);
}
template <class V> constexpr void fields(V& v, BeliefSpawns& m) {
    v("ctx", m.ctx); v("given", m.given); v("zones", m.zones); v("now_ms", m.now_ms); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, BeliefSmoke& m) {
    v("origin", m.origin); v("radius", m.radius); v("start_ms", m.start_ms); v("duration_ms", m.duration_ms);
}
template <class V> constexpr void fields(V& v, BeliefPin& m) {
    v("observer", m.observer); v("enemy", m.enemy); v("zone", m.zone); v("now_ms", m.now_ms);
    v("has_feet", m.has_feet); v("feet", m.feet); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, BeliefCue& m) {
    v("observer", m.observer); v("kind", m.kind); v("zone", m.zone); v("conf", m.conf); v("subject", m.subject);
    v("now_ms", m.now_ms); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, BeliefThreatCue& m) {
    v("observer", m.observer); v("kind", m.kind); v("zone", m.zone); v("pos", m.pos); v("now_ms", m.now_ms);
    v("conf", m.conf); v("subject", m.subject); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, BeliefDeath& m) {
    v("victim", m.victim); v("zone", m.zone); v("killer", m.killer); v("now_ms", m.now_ms);
}
template <class V> constexpr void fields(V& v, BeliefFight& m) {
    v("ctx", m.ctx); v("zone", m.zone); v("weight", m.weight);
}
template <class V> constexpr void fields(V& v, BeliefStep& m) {
    v("now_ms", m.now_ms); v("smoke_callback", m.smoke_callback); v("checksum", m.checksum);
}
template <class V> constexpr void fields(V& v, BrainRouteSpread& m) { v("pct", m.pct); }
template <class V> constexpr void fields(V& v, BrainPlayObj& m) { v("mode", m.mode); }
template <class V> constexpr void fields(V& v, BrainProneUse& m) { v("level", m.level); }
template <class V> constexpr void fields(V& v, BrainChemistry& m) { v("chem", m.chem); }
template <class V> constexpr void fields(V& v, BrainHoldPatience& m) { v("level", m.level); }
template <class V> constexpr void fields(V& v, BrainSiegeState& m) {
    v("round_idx", m.round_idx); v("initial_blitz_team", m.initial_blitz_team); v("bound_once", m.bound_once);
}
template <class V> constexpr void fields(V& v, BrainSdDefRoundState& m) {
    v("last_pb_0", m.last_pb_0); v("last_pb_1", m.last_pb_1);
    v("has_last_0", m.has_last_0); v("has_last_1", m.has_last_1);
    v("prev_hot_0", m.prev_hot_0); v("prev_hot_1", m.prev_hot_1);
    v("last_def_team", m.last_def_team);
}
template <class V> constexpr void fields(V& v, BeliefStepSlice& m) {
    v("now_ms", m.now_ms); v("phase_idx", m.phase_idx); v("num_phases", m.num_phases);
    v("smoke_callback", m.smoke_callback); v("checksum", m.checksum);
}
template <class V> constexpr void fields(V& v, BeliefWriteProb& m) {
    v("ctx", m.ctx); v("ent", m.ent); v("dist", m.dist);
}
template <class V> constexpr void fields(V& v, BeliefFull& m) { v("ctx", m.ctx); v("expected", m.expected); }

// Every field of the engines' structs is in its list: the number of fields the compiler can fill in {...} is the
// number the list names. A struct in a struct counts as one field.
// In botrec, not in detail: that is how the compiler finds the lists of headers that come after this one.
struct CountFields {
    std::size_t n = 0;
    template <class T> constexpr void operator()(const char*, T&) { ++n; }
    template <class T> constexpr void part(const char*, T&) { ++n; }
};

namespace detail {

struct AnyField {
    template <class T> constexpr operator T() const noexcept;
};
template <class T, class... A>
constexpr std::size_t member_count() {
    if constexpr (requires { T{A{}..., AnyField{}}; }) {
        return member_count<T, A..., AnyField>();
    } else {
        return sizeof...(A);
    }
}
template <class T>
constexpr std::size_t listed_count() {
    T m{};
    CountFields v{};
    fields(v, m);
    return v.n;
}
template <class T>
constexpr bool complete() { return member_count<T>() == listed_count<T>(); }

}  // namespace detail

constexpr bool kFieldsComplete =
    detail::complete<botbrain::BotProfileIn>() && detail::complete<botbrain::MatchStateIn>() &&
    detail::complete<botbrain::ObjectiveDescriptor>() && detail::complete<botbrain::BotBrainIn>() &&
    detail::complete<botbrain::BrainActionOut>() && detail::complete<botbrain::BrainDecisionOut>() &&
    detail::complete<botbrain::BotDrivesView>() && detail::complete<botsky::SkyBotIn>() &&
    detail::complete<botsky::PlaceAsk>() && detail::complete<botbrain::BuddySlotMeta>() &&
    detail::complete<botskill::BotSkillProfile>() && detail::complete<botbrain::BotModeContext>() &&
    detail::complete<botmode::PublicCarrierPing>() && detail::complete<botmode::HumanContext>() &&
    detail::complete<botbrain::BotUtilContext>() && detail::complete<botutil::HitmarkerOut>();
static_assert(kFieldsComplete, "a brain struct has a field that its fields() list in botnav_input_record.hpp lacks");

// ------------------------------------------------------------------------------------------------ Writing
template <class T>
concept Point = requires(T& t) { t.x; t.y; t.z; };

// A field's kind in the schema: b bool, 1 u8, i i32, u u32, U u64, f float, p three floats, s bytes or text.
template <class T>
constexpr char kind_of() {
    if constexpr (std::is_enum_v<T>) return kind_of<std::underlying_type_t<T>>();
    else if constexpr (std::is_same_v<T, bool>) return 'b';
    else if constexpr (std::is_same_v<T, std::uint8_t>) return '1';
    else if constexpr (std::is_integral_v<T> && sizeof(T) == 2u) return '2';
    else if constexpr (std::is_same_v<T, float>) return 'f';
    else if constexpr (Point<T>) return 'p';
    else if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, Bytes>) return 's';
    else if constexpr (std::is_integral_v<T> && sizeof(T) == 8u) return 'U';
    else if constexpr (std::is_integral_v<T> && sizeof(T) == 4u) return std::is_signed_v<T> ? 'i' : 'u';
    else return '?';
}

inline void put_bytes(Bytes& b, const void* p, std::size_t n) {
    const auto* c = static_cast<const std::uint8_t*>(p);
    b.insert(b.end(), c, c + n);
}
inline void put_text(Bytes& b, const std::string& s) {
    const auto n = static_cast<std::uint8_t>(s.size() < 255u ? s.size() : 255u);
    b.push_back(n);
    put_bytes(b, s.data(), n);
}

struct SchemaFields {
    Bytes& out;
    std::uint8_t n = 0;
    std::string prefix{};
    template <class T> void operator()(const char* name, T&) {
        static_assert(kind_of<T>() != '?');
        put_text(out, prefix + name);
        out.push_back(static_cast<std::uint8_t>(kind_of<T>()));
        ++n;
    }
    template <class T> void part(const char* name, T& m) {
        const std::string old = prefix;
        prefix += name;
        fields(*this, m);
        prefix = old;
    }
};

struct WriteFields {
    Bytes& out;
    template <class T> void operator()(const char*, T& f) {
        if constexpr (std::is_same_v<T, bool>) {
            out.push_back(f ? 1u : 0u);
        } else if constexpr (Point<T>) {
            const float v[3] = {f.x, f.y, f.z};
            put_bytes(out, v, sizeof(v));
        } else if constexpr (kind_of<T>() == 's') {
            const auto n = static_cast<std::uint32_t>(f.size());
            put_bytes(out, &n, sizeof(n));
            put_bytes(out, f.data(), f.size());
#ifdef RECORD_MUTANT_ROUNDS_FLOATS
        } else if constexpr (std::is_same_v<T, float>) {
            const float v = static_cast<float>(static_cast<int>(f * 16.0f)) / 16.0f;
            put_bytes(out, &v, sizeof(v));
#endif
        } else {
            put_bytes(out, &f, sizeof(f));
        }
    }
    template <class T> void part(const char*, T& m) { fields(*this, m); }
};

// Where the bytes go: a file, or memory in the tests. False: it failed.
struct Sink {
    virtual ~Sink() = default;
    virtual bool write(const std::uint8_t* p, std::size_t n) = 0;
};
class FileSink : public Sink {
public:
    explicit FileSink(std::FILE* f) : f_(f) {}
    FileSink(const FileSink&) = delete;
    FileSink& operator=(const FileSink&) = delete;
    ~FileSink() override { if (f_) std::fclose(f_); }
    bool write(const std::uint8_t* p, std::size_t n) override {
        return f_ && std::fwrite(p, 1u, n, f_) == n && std::fflush(f_) == 0;
    }
private:
    std::FILE* f_;
};
class MemorySink : public Sink {
public:
    Bytes data;
    bool write(const std::uint8_t* p, std::size_t n) override {
        put_bytes(data, p, n);
        return true;
    }
};

class Recorder {
public:
    explicit Recorder(Sink& sink, std::uint64_t max_bytes = kMaxFileBytes) : sink_(&sink), max_(max_bytes) {
        buf_.reserve(kBlockBytes + kMaxRecordBytes + 1024u);
        put_bytes(buf_, "BNIR", 4u);
        put_bytes(buf_, &kVersion, sizeof(kVersion));
    }
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    bool on() const noexcept { return open_; }
    bool failed() const noexcept { return failed_; }    // the sink refused some bytes, so the file may be cut off
    bool full() const noexcept { return full_; }        // stopped at the size limit
    std::uint64_t records() const noexcept { return records_; }
    std::uint64_t bytes() const noexcept { return written_ + buf_.size(); }
    std::uint64_t dropped() const noexcept { return dropped_; }  // a record too big for the format

    template <class M> void put(Type type, M m) {
        if (!open_) return;
        if (type != Type::End && bytes() >= max_) {
            full_ = true;
            close("full");
            return;
        }
        const auto t = static_cast<std::size_t>(type);
        if (!schema_[t]) {
            schema_[t] = true;
            Bytes s;
            s.push_back(static_cast<std::uint8_t>(type));
            put_text(s, kTypeNames[t]);
            const std::size_t at = s.size();
            s.push_back(0u);
            SchemaFields v{s};
            fields(v, m);
            s[at] = v.n;
            raw(Type::Schema, s);
        }
        rec_.clear();
        WriteFields w{rec_};
        fields(w, m);
        if (rec_.size() > kMaxRecordBytes) {
            ++dropped_;  // the replay would go wrong from here, so End says so
            return;
        }
        raw(type, rec_);
        if (type != Type::End) ++records_;
        if (buf_.size() >= kBlockBytes) flush();
    }

    void close(const char* why) {
        if (!open_) return;
        put(Type::End, End{dropped_ ? std::string("dropped a record; ") + why : std::string(why), records_});
        flush();
        open_ = false;
    }

private:
    void raw(Type type, const Bytes& body) {
        buf_.push_back(static_cast<std::uint8_t>(type));
        const auto n = static_cast<std::uint16_t>(body.size());
        put_bytes(buf_, &n, sizeof(n));
        put_bytes(buf_, body.data(), body.size());
    }
    void flush() {
        if (buf_.empty()) return;
        if (!sink_->write(buf_.data(), buf_.size())) {
            failed_ = true;
            open_ = false;
        }
        written_ += buf_.size();
        buf_.clear();
    }

    Sink* sink_;
    std::uint64_t max_;
    std::uint64_t written_ = 0, records_ = 0, dropped_ = 0;
    bool open_ = true, failed_ = false, full_ = false;
    std::array<bool, static_cast<std::size_t>(Type::Count)> schema_{};
    Bytes buf_, rec_;
};

// ------------------------------------------------------------------------------------------------ Checksums
inline std::uint64_t mix(std::uint64_t h, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) {
        h ^= (v >> (8 * i)) & 0xFFu;
        h *= 1099511628211ull;
    }
    return h;
}
inline std::uint32_t bits(float f) noexcept {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}
constexpr std::uint64_t kMixStart = 14695981039346656037ull;

inline std::uint64_t route_checksum(const botroute::Plan& p) noexcept {
    std::uint64_t h = kMixStart;
    for (const std::uint32_t v : {std::uint32_t{p.ok}, std::uint32_t{p.steer}, std::uint32_t{p.splits_zones}, p.peers, p.n,
                                  std::uint32_t{p.entry}, std::uint32_t{p.short_entry}, bits(p.short_ds),
                                  bits(p.lane_ds), bits(p.max_ds)}) {
        h = mix(h, v);
    }
    for (std::uint32_t i = 0; i < p.n && i < p.zones.size(); ++i) {
        h = mix(h, p.zones[i]);
        if (i + 1u < p.n) h = mix(h, p.exits[i]);
    }
    return h;
}

inline std::uint64_t belief_checksum(const botnav::belief::BeliefEngine& b) noexcept {
    std::uint64_t h = kMixStart;
    const std::uint32_t z = b.zone_count();
    for (int c = 0; c < b.context_count(); ++c) {
        for (const float* a : {b.expected_array(c), b.killbox_array(c)}) {
            for (std::uint32_t i = 0; a && i < z; ++i) h = mix(h, bits(a[i]));
        }
    }
    return h;
}

// ------------------------------------------------------------------------------------------------ The brain
class RecBrain : public botbrain::BrainEngine {
    using Base = botbrain::BrainEngine;

public:
    RecBrain() = default;
    RecBrain(const RecBrain&) = delete;             // the sight-check callbacks point into this object
    RecBrain& operator=(const RecBrain&) = delete;
    // g_brain = botbrain::BrainEngine{}: a new engine, with every switch off.
    RecBrain& operator=(Base&& b) noexcept {
        Base::operator=(std::move(b));
        fresh_ = true;
        if (on()) rec_->put(Type::BrainNew, Empty{});
        return *this;
    }

    void attach(Recorder* r) noexcept {
        rec_ = r;
        had_action_.fill(false);
    }
    bool fresh() const noexcept { return fresh_; }  // nothing but switches since this engine was made

    // The switches that outlive a map. Call it right after Begin. Add each new switch here too.
    void write_state() {
        if (!on()) return;
        rec_->put(Type::Switch, Switch{"live_cover", live_cover_on()});
        rec_->put(Type::Switch, Switch{"hold_cover", hold_cover_on()});
        rec_->put(Type::Switch, Switch{"fire_spots", fire_spots_on()});
        rec_->put(Type::Switch, Switch{"low_clip_reload", low_clip_reload_on()});
        rec_->put(Type::Switch, Switch{"dynamic_reload", dynamic_reload_on()});
        rec_->put(Type::Switch, Switch{"gun_swap_back", gun_swap_back_on()});
        rec_->put(Type::Switch, Switch{"frag_past_strike", frag_past_strike_on()});
        rec_->put(Type::Switch, Switch{"sky_guns", sky_guns() != 0});
        rec_->put(Type::Switch, Switch{"sky_class", sky_guns() == 2});
        rec_->put(Type::Switch, Switch{"no_empty_goal", no_empty_goal_on()});
        rec_->put(Type::Switch, Switch{"nearest_zone", nearest_zone_on()});
        rec_->put(Type::Switch, Switch{"keep_mine_spot", keep_mine_spot_on()});
        rec_->put(Type::Switch, Switch{"breach_wait", breach_wait_on()});
        rec_->put(Type::Switch, Switch{"hunt_spread", hunt_spread_on()});
        rec_->put(Type::Switch, Switch{"sky_shadow", sky_shadow_on()});
        rec_->put(Type::Switch, Switch{"hearing_v2", hearing_v2_on()});
        rec_->put(Type::Switch, Switch{"living_rework", living_rework_on()});
        rec_->put(Type::Switch, Switch{"buddy_pairs", buddy_pairs_on()});
        rec_->put(Type::Switch, Switch{"buddy_human", buddy_human_on()});
        rec_->put(Type::Switch, Switch{"skill_sheet", skill_sheet_on()});
        rec_->put(Type::Switch, Switch{"mode_strategy", mode_strategy_on()});
        rec_->put(Type::Switch, Switch{"sd_def_offense", sd_def_offense_on()});
        rec_->put(Type::Switch, Switch{"tactical_utility", tactical_utility_on()});
        rec_->put(Type::Switch, Switch{"play_nade", play_nade_on()});
        rec_->put(Type::Switch, Switch{"ambush_prone", ambush_prone_on()});
        rec_->put(Type::Switch, Switch{"foresight", foresight_on()});
        rec_->put(Type::Switch, Switch{"floor_project", floor_project_on()});
        rec_->put(Type::Switch, Switch{"battlefront_v1_core", battlefront_core_on()});
        rec_->put(Type::Switch, Switch{"battlefront_v1_flush", battlefront_flush_on()});
        rec_->put(Type::Switch, Switch{"obj_tactics", obj_tactics_on()});
        rec_->put(Type::Switch, Switch{"obj_tactics_zone", obj_tactics_on() && zone_of_pos_.fn != nullptr});
        rec_->put(Type::Switch, Switch{"chemistry_v2", chemistry_v2_on()});
        rec_->put(Type::Switch, Switch{"unc_lobby", unc_lobby_on()});
        rec_->put(Type::Switch, Switch{"iw5_mine_tempo_v2", iw5_mine_tempo_v2_on()});
    }

    void on_map_init(const botnav::btz::BtzGraph* graph, const botnav::belief::BeliefEngine* belief,
                     std::uint64_t match_seed, int chem_override = -1, const char* gametype = nullptr,
                     const char* mapname = nullptr, int prev_auto_chem = -1, bool unc_lobby = false) noexcept {
        if (on()) {
            rec_->put(Type::BrainMap, BrainMap{graph && graph->loaded(), belief != nullptr, gametype != nullptr,
                                               mapname != nullptr, match_seed, chem_override,
                                               gametype ? gametype : "", mapname ? mapname : "",
                                               prev_auto_chem, unc_lobby});
        }
        fresh_ = false;
        Base::on_map_init(graph, belief, match_seed, chem_override, gametype, mapname, prev_auto_chem, unc_lobby);
    }
    void on_round(std::int32_t now_ms) noexcept {
        if (on()) rec_->put(Type::BrainRound, Now{now_ms});
        fresh_ = false;
        Base::on_round(now_ms);
    }
    void on_player_spawn(int ent, std::int32_t now_ms) noexcept {
        if (on()) rec_->put(Type::BrainSpawn, EntNow{ent, now_ms});
        fresh_ = false;
        Base::on_player_spawn(ent, now_ms);
    }
    void sync_player_pose(int ent, int team, bool alive, botbrain::Vec3f origin, std::uint8_t zone) noexcept {
#ifndef RECORD_MUTANT_SKIPS_POSES
        if (on()) rec_->put(Type::BrainPose, BrainPose{ent, team, alive, origin, zone});
#endif
        fresh_ = false;
        Base::sync_player_pose(ent, team, alive, origin, zone);
    }
    void on_player_disconnect(int ent) noexcept {
        if (on()) rec_->put(Type::BrainGone, Ent{ent});
        fresh_ = false;
        Base::on_player_disconnect(ent);
    }
    void set_profile(int ent, const botbrain::BotProfileIn& prof, bool reseed_archetype = true) noexcept {
        if (on()) rec_->put(Type::BrainProfile, BrainProfile{ent, prof, reseed_archetype});
        fresh_ = false;
        Base::set_profile(ent, prof, reseed_archetype);
    }
    void set_match_state(const botbrain::MatchStateIn& m) noexcept {
        if (on()) rec_->put(Type::BrainMatch, m);
        fresh_ = false;
        Base::set_match_state(m);
    }
    void clear_objectives() noexcept {
        if (on()) rec_->put(Type::BrainClearObj, Empty{});
        fresh_ = false;
        Base::clear_objectives();
    }
    bool set_objective(std::uint32_t slot, const botbrain::ObjectiveDescriptor& desc) noexcept {
        fresh_ = false;
        const bool ok = Base::set_objective(slot, desc);
        if (on()) rec_->put(Type::BrainObj, BrainObj{slot, desc, ok});
        return ok;
    }
    void on_damage_taken(int victim, int attacker, std::int32_t damage, std::int32_t now_ms,
                         const botbrain::Vec3f& vdir = botbrain::Vec3f{0.0f, 0.0f, 0.0f},
                         bool hit_off_axis = false) noexcept {
        if (on()) rec_->put(Type::BrainDamage, BrainDamage{victim, attacker, damage, now_ms, vdir.x, vdir.y, vdir.z, hit_off_axis});
        fresh_ = false;
        Base::on_damage_taken(victim, attacker, damage, now_ms, vdir, hit_off_axis);
    }
    void on_kill_death(int killer, int victim, bool humiliating_or_obj, std::int32_t now_ms) noexcept {
#ifndef RECORD_MUTANT_SKIPS_KILLS
        if (on()) rec_->put(Type::BrainKill, BrainKill{killer, victim, humiliating_or_obj, now_ms});
#endif
        fresh_ = false;
        Base::on_kill_death(killer, victim, humiliating_or_obj, now_ms);
    }
    void on_objective_event(int ent, bool success, float base_weight) noexcept {
        if (on()) rec_->put(Type::BrainObjEvent, BrainObjEvent{ent, success, base_weight});
        fresh_ = false;
        Base::on_objective_event(ent, success, base_weight);
    }
    void tick_team(std::int32_t now_ms) noexcept {
        if (on()) rec_->put(Type::BrainTick, Now{now_ms});
        fresh_ = false;
        Base::tick_team(now_ms);
    }
    botbrain::BrainDecisionOut decide_bot(int ent, const botbrain::BotBrainIn& in) noexcept {
        if (on()) rec_->put(Type::BrainDecide, BrainDecide{ent, in});
        fresh_ = false;
        const botbrain::BrainDecisionOut out = Base::decide_bot(ent, in);
        if (on()) {
            rec_->put(Type::BrainDecision, BrainDecision{ent, out});
            rec_->put(Type::BrainRoute, BrainRoute{ent, static_cast<std::uint8_t>(role_of(ent)),
                                                   route_checksum(route_plan(ent))});
        }
        return out;
    }
    void clear_action(int ent) noexcept {
#ifndef RECORD_MUTANT_SKIPS_CLEAR_ACTION
        if (on()) rec_->put(Type::BrainClearAction, Ent{ent});
#endif
        fresh_ = false;
        Base::clear_action(ent);
    }
    botbrain::BotDrivesView bot_drives(int ent, std::int32_t now_ms) const noexcept {
        const auto view = Base::bot_drives(ent, now_ms);
        if (on()) rec_->put(Type::BrainDrives, BrainDrives{ent, now_ms, view});
        return view;
    }
    botbrain::BrainActionOut poll_action(int ent) const noexcept {
        const auto a = Base::poll_action(ent);
        if (on() && ent >= 0 && ent < static_cast<int>(had_action_.size())) {
            // Also the first answer without an action after one with it, so a lost clear_action is noticed.
            bool& had = had_action_[static_cast<std::size_t>(ent)];
            const bool has = a.kind != botbrain::ACT_NONE;
            if (has || had) rec_->put(Type::BrainAction, BrainAction{ent, a});
            had = has;
        }
        return a;
    }

    // The spacing gap's two questions: not inputs, but its answers depend on them.
    float trade_gap_chance(int ent, int team) const noexcept {
        const float chance = Base::trade_gap_chance(ent, team);
        if (on()) rec_->put(Type::BrainGapChance, BrainGapChance{ent, team, chance});
        return chance;
    }
    bool goal_is_urgent(int ent) const noexcept {
        const bool urgent = Base::goal_is_urgent(ent);
        if (on()) rec_->put(Type::BrainUrgent, BrainUrgent{ent, urgent});
        return urgent;
    }

    void set_live_cover(bool turn_on, botbrain::ShotLineFn fn, void* user = nullptr) noexcept {
        retreat_ = Line{this, fn, user, false, false, false};
        Base::set_live_cover(turn_on, fn ? &RecBrain::ask : nullptr, &retreat_);
        note_switch("live_cover", live_cover_on());
    }
    void set_hold_cover(bool turn_on, botbrain::ShotLineFn fn, void* user = nullptr) noexcept {
        hold_ = Line{this, fn, user, true, false, false};
        Base::set_hold_cover(turn_on, fn ? &RecBrain::ask : nullptr, &hold_);
        note_switch("hold_cover", hold_cover_on());
    }
    void set_fire_spots(bool turn_on, botbrain::ShotLineFn fn, void* user = nullptr,
                        botbrain::BrainEngine::LowCoverPtsFn low_fn = nullptr, void* low_user = nullptr) noexcept {
        fire_ = Line{this, fn, user, false, true, false};
        Base::set_fire_spots(turn_on, fn ? &RecBrain::ask : nullptr, &fire_, low_fn, low_user);
        note_switch("fire_spots", fire_spots_on());
    }
    // Only decide_bot() may call it. A call from anywhere else would not be recorded.
    botbrain::BrainDecisionOut decide_normal(int, const botbrain::BotBrainIn&) = delete;
    // Unit tests only; the glue steps the launcher inside decide_bot().
    botsky::LauncherOut sky_step(int, const botsky::LauncherIn&) = delete;
    void set_low_clip_reload(bool v) noexcept { Base::set_low_clip_reload(v); note_switch("low_clip_reload", v); }
    void set_dynamic_reload(bool v) noexcept { Base::set_dynamic_reload(v); note_switch("dynamic_reload", v); }
    void set_gun_swap_back(bool v) noexcept { Base::set_gun_swap_back(v); note_switch("gun_swap_back", v); }
    void set_frag_past_strike(bool v) noexcept { Base::set_frag_past_strike(v); note_switch("frag_past_strike", v); }
    // 0, 1 or 2, as two switches, because a switch is only on or off.
    void set_sky_guns(int mode, botbrain::ShotLineFn fn = nullptr, void* user = nullptr) noexcept {
        sky_ = Line{this, fn, user, false, false, true};
        Base::set_sky_guns(mode, fn ? &RecBrain::ask : nullptr, &sky_);
        note_switch("sky_guns", sky_guns() != 0);
        note_switch("sky_class", sky_guns() == 2);
    }
    bool put_sky(int index, int count, const botsky::Craft& c, std::int32_t now_ms) noexcept {
        fresh_ = false;
        const bool ok = Base::put_sky(index, count, c, now_ms);
#ifndef RECORD_MUTANT_SKIPS_THE_SKY
        if (on()) {
            BrainSky m = sky_of(index, count, c, now_ms);
            m.ok = ok;
            m.sum = sky_sum(sky_list(), now_ms);
            rec_->put(Type::BrainSky, m);
        }
#endif
        return ok;
    }
    void put_sky_bot(int ent, const botsky::SkyBotIn& s) noexcept {
        fresh_ = false;
        Base::put_sky_bot(ent, s);
#ifndef RECORD_MUTANT_SKIPS_SKY_BOT
        if (on()) rec_->put(Type::BrainSkyBot, BrainSkyBot{ent, s, sky_bot_sum(*this, ent)});
#endif
    }
    void on_sky_hit(int victim, botsky::Kind kind, std::int32_t now_ms) noexcept {
        fresh_ = false;
        Base::on_sky_hit(victim, kind, now_ms);
#ifndef RECORD_MUTANT_SKIPS_SKY_HIT
        if (on()) rec_->put(Type::BrainSkyHit, BrainSkyHit{victim, kind, now_ms, sky_bot_sum(*this, victim)});
#endif
    }
    void on_kit_grudge(int bot_ent, int target_ent, float floor_val) noexcept {
        fresh_ = false;
        Base::on_kit_grudge(bot_ent, target_ent, floor_val);
        if (on()) rec_->put(Type::BrainKitGrudge, BrainKitGrudge{bot_ent, target_ent, floor_val});
    }
    void on_sky_down(int shooter_ent, int pilot_ent, bool pilot_is_human, std::int32_t now_ms) noexcept {
        fresh_ = false;
        Base::on_sky_down(shooter_ent, pilot_ent, pilot_is_human, now_ms);
        if (on()) rec_->put(Type::BrainSkyDown, BrainSkyDown{shooter_ent, pilot_ent, pilot_is_human, now_ms});
    }
    void sky_place_drop(int bot_ent) noexcept {
        fresh_ = false;
        Base::sky_place_drop(bot_ent);
        if (on()) {
            BrainSkyPlace m{};
            m.op = 0u;
            m.ask.bot = bot_ent;
            rec_->put(Type::BrainSkyPlace, m);
        }
    }
    void sky_place_forget(int bot_ent) noexcept {
        fresh_ = false;
        Base::sky_place_forget(bot_ent);
        if (on()) {
            BrainSkyPlace m{};
            m.op = 1u;
            m.ask.bot = bot_ent;
            rec_->put(Type::BrainSkyPlace, m);
        }
    }
    void sky_place_spawned(int bot_ent, std::int32_t now_ms) noexcept {
        fresh_ = false;
        Base::sky_place_spawned(bot_ent, now_ms);
        if (on()) {
            BrainSkyPlace m{};
            m.op = 2u;
            m.ask.bot = bot_ent;
            m.ask.now_ms = now_ms;
            rec_->put(Type::BrainSkyPlace, m);
        }
    }
    bool sky_place_take(const botsky::PlaceAsk& a) noexcept {
        fresh_ = false;
        const bool ok = Base::sky_place_take(a);
        if (on()) rec_->put(Type::BrainSkyPlace, BrainSkyPlace{3u, a, ok});
        return ok;
    }
    void set_no_empty_goal(bool v) noexcept { Base::set_no_empty_goal(v); note_switch("no_empty_goal", v); }
    void set_nearest_zone(bool v) noexcept { Base::set_nearest_zone(v); note_switch("nearest_zone", v); }
    void set_keep_mine_spot(bool v) noexcept { Base::set_keep_mine_spot(v); note_switch("keep_mine_spot", v); }
    void set_breach_wait(bool v) noexcept { Base::set_breach_wait(v); note_switch("breach_wait", v); }
    void set_hunt_spread(bool v) noexcept { Base::set_hunt_spread(v); note_switch("hunt_spread", v); }
    void set_route_spread_pct(int pct) noexcept {
        fresh_ = false;
        Base::set_route_spread_pct(pct);
        if (on()) rec_->put(Type::BrainRouteSpread, BrainRouteSpread{pct});
    }
    void set_battlefront_v1(int mask) noexcept {
        fresh_ = false;
        Base::set_battlefront_v1(mask);
        note_switch("battlefront_v1_core", battlefront_core_on());
        note_switch("battlefront_v1_flush", battlefront_flush_on());
    }
    void set_obj_tactics(bool v, botbrain::BrainEngine::ZoneOfPosFn zfn = nullptr, void* zuser = nullptr) noexcept {
        fresh_ = false;
        zone_of_pos_ = ZoneOfPos{this, zfn, zuser};
        Base::set_obj_tactics(v, zfn ? &RecBrain::ask_zone_of_pos : nullptr, &zone_of_pos_);
        note_switch("obj_tactics", obj_tactics_on());
        note_switch("obj_tactics_zone", obj_tactics_on() && zfn != nullptr);
    }
#ifdef BOTNAV_GAME_T4
    void set_play_obj_mode(int mode) noexcept {
        fresh_ = false;
        Base::set_play_obj_mode(mode);
        if (on()) rec_->put(Type::BrainPlayObj, BrainPlayObj{mode});
    }
    void clear_bot_route(int bot_ent) noexcept {
        fresh_ = false;
        Base::clear_bot_route(bot_ent);
        if (on()) rec_->put(Type::BrainClearRoute, Ent{bot_ent});
    }
#endif
    void set_vantage_dead_end_mask(const std::uint8_t* mask, std::size_t count) noexcept {
        fresh_ = false;
        Base::set_vantage_dead_end_mask(mask, count);
        if (on()) {
            BrainVantageMask m{};
            if (mask && count > 0u) m.mask.assign(mask, mask + count);
            rec_->put(Type::BrainVantageMask, m);
        }
    }
    void set_sky_shadow(bool v, botbrain::ShotLineFn fn = nullptr, void* user = nullptr,
                        const botskyshadow::Bsk1Store* bsk1 = nullptr) noexcept {
        sky_shadow_ = Line{this, fn, user, false, false, true};
        Base::set_sky_shadow(v, fn ? &RecBrain::ask : nullptr, &sky_shadow_, bsk1);
        note_switch("sky_shadow", sky_shadow_on());
    }
    void set_hearing_v2(bool v) noexcept { Base::set_hearing_v2(v); note_switch("hearing_v2", v); }
    void set_living_rework(bool v) noexcept { Base::set_living_rework(v); note_switch("living_rework", v); }
    void set_living_cfg(bool grudge_on, int grudge_max, bool hunt_on, int hunt_streak, int hunt_bots) noexcept {
        Base::set_living_cfg(grudge_on, grudge_max, hunt_on, hunt_streak, hunt_bots);
        if (on()) rec_->put(Type::BrainLivingCfg, BrainLivingCfg{grudge_on, grudge_max, hunt_on, hunt_streak, hunt_bots});
    }
    void set_buddy_pairs(bool v) noexcept { Base::set_buddy_pairs(v); note_switch("buddy_pairs", v); }
    void set_buddy_human(bool v) noexcept { Base::set_buddy_human(v); note_switch("buddy_human", v); }
    void set_buddy_meta(int ent, const botbrain::BuddySlotMeta& meta) noexcept {
        Base::set_buddy_meta(ent, meta);
        if (on()) rec_->put(Type::BrainBuddyMeta, BrainBuddyMeta{ent, meta});
    }
    void set_skill_sheet(bool v) noexcept { Base::set_skill_sheet(v); note_switch("skill_sheet", v); }
    void set_bot_skill_profile(int ent, const botskill::BotSkillProfile& prof) noexcept {
        fresh_ = false;
        Base::set_bot_skill_profile(ent, prof);
        if (on()) rec_->put(Type::BrainSkillProfile, BrainSkillProfile{ent, prof});
    }
    void set_bot_preset(int ent, botskill::PresetId preset) noexcept {
        fresh_ = false;
        Base::set_bot_preset(ent, preset);
        if (on()) rec_->put(Type::BrainPreset, BrainPreset{ent, preset});
    }
    void set_mode_strategy(bool v) noexcept { Base::set_mode_strategy(v); note_switch("mode_strategy", v); }
    void set_sd_def_offense(bool v) noexcept { Base::set_sd_def_offense(v); note_switch("sd_def_offense", v); }
    void restore_round_sd_def_state(std::uint8_t last_pb_0, std::uint8_t last_pb_1,
                                    bool has_last_0, bool has_last_1,
                                    std::uint8_t prev_hot_0, std::uint8_t prev_hot_1,
                                    std::uint8_t last_def_team = 0u) noexcept {
        fresh_ = false;
        Base::restore_round_sd_def_state(last_pb_0, last_pb_1, has_last_0, has_last_1,
                                         prev_hot_0, prev_hot_1, last_def_team);
        if (on()) {
            rec_->put(Type::BrainSdDefRoundState,
                      BrainSdDefRoundState{last_pb_0, last_pb_1, has_last_0, has_last_1,
                                           prev_hot_0, prev_hot_1, last_def_team});
        }
    }
    void set_bot_mode_context(int ent, const botbrain::BotModeContext& ctx) noexcept {
        fresh_ = false;
        Base::set_bot_mode_context(ent, ctx);
        if (on()) rec_->put(Type::BrainModeCtx, BrainModeCtx{ent, ctx});
    }
    void set_public_carrier_ping(int team, const botmode::PublicCarrierPing& ping) noexcept {
        fresh_ = false;
        Base::set_public_carrier_ping(team, ping);
        if (on()) rec_->put(Type::BrainCarrierPing, BrainCarrierPing{team, ping});
    }
    void set_human_context(int team, const botmode::HumanContext& hc) noexcept {
        fresh_ = false;
        Base::set_human_context(team, hc);
        if (on()) rec_->put(Type::BrainHumanCtx, BrainHumanCtx{team, hc});
    }
    void set_tactical_utility(bool v) noexcept { Base::set_tactical_utility(v); note_switch("tactical_utility", v); }
    void set_play_nade(bool v) noexcept { Base::set_play_nade(v); note_switch("play_nade", v); }
    void set_ambush_prone(bool v) noexcept { Base::set_ambush_prone(v); note_switch("ambush_prone", v); }
    void set_prone_use_level(std::int32_t level) noexcept {
        fresh_ = false;
        Base::set_prone_use_level(level);
        if (on()) rec_->put(Type::BrainProneUse, BrainProneUse{level});
    }
    void set_hold_patience_level(std::int32_t level) noexcept {
        fresh_ = false;
        Base::set_hold_patience_level(level);
        if (on()) rec_->put(Type::BrainHoldPatience, BrainHoldPatience{level});
    }
    void set_chemistry_v2(bool v) noexcept { Base::set_chemistry_v2(v); note_switch("chemistry_v2", v); }
    void set_unc_lobby(bool v) noexcept { Base::set_unc_lobby(v); note_switch("unc_lobby", v); }
    void restore_round_siege_state(std::uint32_t round_idx, int initial_siege_blitz_team,
                                   bool siege_side_bound_once) noexcept {
        fresh_ = false;
        Base::restore_round_siege_state(round_idx, initial_siege_blitz_team, siege_side_bound_once);
        if (on()) {
            rec_->put(Type::BrainSiegeState,
                      BrainSiegeState{round_idx, initial_siege_blitz_team, siege_side_bound_once});
        }
    }
    void set_chemistry(int chem_override) noexcept {
        fresh_ = false;
        Base::set_chemistry(chem_override);
        if (on()) rec_->put(Type::BrainChemistry, BrainChemistry{chem_override});
    }
    void set_foresight(bool v) noexcept { Base::set_foresight(v); note_switch("foresight", v); }
    void set_floor_project(botbrain::BrainEngine::FloorProjectFn fn, void* user = nullptr) noexcept {
        floor_proj_ = FloorProj{this, fn, user};
        Base::set_floor_project(fn ? &RecBrain::ask_floor_project : nullptr, &floor_proj_);
        note_switch("floor_project", floor_project_on());
    }
    void set_nade_tempo(int tempo) noexcept {
        fresh_ = false;
        Base::set_nade_tempo(tempo);
        if (on()) rec_->put(Type::BrainNadeTempo, BrainNadeTempo{tempo});
    }
    void clear_fire_use(int bot_ent, std::int32_t now_ms) noexcept {
        fresh_ = false;
        Base::clear_fire_use(bot_ent, now_ms);
        if (on()) rec_->put(Type::BrainClearFireUse, EntNow{bot_ent, now_ms});
    }
    void set_mine_tempo(int tempo) noexcept {
        fresh_ = false;
        Base::set_mine_tempo(tempo);
        if (on()) rec_->put(Type::BrainMineTempo, BrainMineTempo{tempo});
    }
    void set_launcher_tempo(int tempo) noexcept {
        fresh_ = false;
        Base::set_launcher_tempo(tempo);
        if (on()) rec_->put(Type::BrainLauncherTempo, BrainLauncherTempo{tempo});
    }
    void set_iw5_mine_tempo_v2(bool v) noexcept {
        Base::set_iw5_mine_tempo_v2(v);
        note_switch("iw5_mine_tempo_v2", v);
    }
    void set_bot_util_context(int ent, const botbrain::BotUtilContext& uctx) noexcept {
        fresh_ = false;
        Base::set_bot_util_context(ent, uctx);
        if (on()) rec_->put(Type::BrainUtilCtx, BrainUtilCtx{ent, uctx});
    }
    botutil::HitmarkerOut on_ordnance_hitmarker(int ent, const botbrain::Vec3f& hit_point,
                                                bool got_hitmarker, bool hit_blast_shield,
                                                bool was_tactical, std::int32_t now_ms) noexcept {
        fresh_ = false;
        const botutil::HitmarkerOut out =
            Base::on_ordnance_hitmarker(ent, hit_point, got_hitmarker, hit_blast_shield, was_tactical, now_ms);
        if (on()) {
            rec_->put(Type::BrainOrdHitmarker,
                      BrainOrdHitmarker{ent, hit_point, got_hitmarker, hit_blast_shield, was_tactical, now_ms, out});
        }
        return out;
    }
    void commit_choke_react(int bot_ent, const botbrain::ChokeReactOut& cro, std::int32_t now_ms,
                            const botbrain::Vec3f& bot_origin, std::uint8_t my_zone,
                            bool has_split_targets = false,
                            const botbrain::Vec3f& wide_pos = botbrain::Vec3f{},
                            const botbrain::Vec3f& tight_pos = botbrain::Vec3f{}) noexcept {
        fresh_ = false;
        Base::commit_choke_react(bot_ent, cro, now_ms, bot_origin, my_zone, has_split_targets, wide_pos, tight_pos);
        if (on()) {
            rec_->put(Type::BrainChokeCommit,
                      BrainChokeCommit{bot_ent, cro, now_ms, bot_origin, my_zone,
                                       has_split_targets, wide_pos, tight_pos});
        }
    }

private:
    struct Line {
        RecBrain* self = nullptr;
        botbrain::ShotLineFn fn = nullptr;
        void* user = nullptr;
        bool hold = false, fire = false, sky = false;
    };
    struct FloorProj {
        RecBrain* self = nullptr;
        botbrain::BrainEngine::FloorProjectFn fn = nullptr;
        void* user = nullptr;
    };
    struct ZoneOfPos {
        RecBrain* self = nullptr;
        botbrain::BrainEngine::ZoneOfPosFn fn = nullptr;
        void* user = nullptr;
    };
    static bool ask_floor_project(const botbrain::Vec3f& in_pt, botbrain::Vec3f& out_pt, void* user) noexcept {
        const FloorProj& fp = *static_cast<const FloorProj*>(user);
        const bool ok = fp.fn(in_pt, out_pt, fp.user);
        if (fp.self->on()) {
            fp.self->rec_->put(Type::BrainFloorProject, BrainFloorProject{in_pt, ok, ok ? out_pt : BrainVec{}});
        }
        return ok;
    }
    static std::uint8_t ask_zone_of_pos(const botbrain::Vec3f& in_pt, void* user) noexcept {
        const ZoneOfPos& zp = *static_cast<const ZoneOfPos*>(user);
        const std::uint8_t zi = zp.fn(in_pt, zp.user);
        if (zp.self->on()) {
            zp.self->rec_->put(Type::BrainZoneOfPos, BrainZoneOfPos{in_pt, zi});
        }
        return zi;
    }
    static botbrain::ShotLine ask(const botbrain::Vec3f& from, const botbrain::Vec3f& to, void* user) {
        const Line& l = *static_cast<const Line*>(user);
        const botbrain::ShotLine a = l.fn(from, to, l.user);
#ifndef RECORD_MUTANT_SKIPS_SHOTS
#ifndef RECORD_MUTANT_FIRE_LINES_AS_RETREATS
        const bool fire = l.fire;
#else
        const bool fire = false;
#endif
#ifndef RECORD_MUTANT_SKY_LINES_AS_RETREATS
        const bool sky = l.sky;
#else
        const bool sky = false;
#endif
        if (l.self->on()) l.self->rec_->put(Type::Shot, Shot{l.hold, fire, sky, from, to, static_cast<std::uint8_t>(a)});
#endif
        return a;
    }
    bool on() const noexcept { return rec_ && rec_->on(); }
    void note_switch(const char* name, bool v) noexcept {
#ifndef RECORD_MUTANT_SKIPS_SWITCHES
        if (on()) rec_->put(Type::Switch, Switch{name, v});
#else
        (void)name;
        (void)v;
#endif
    }

    Recorder* rec_ = nullptr;
    bool fresh_ = true;
    mutable std::array<bool, botbrain::kMaxBots> had_action_{};  // the last poll_action answer had an action
    Line retreat_{}, hold_{}, fire_{}, sky_{}, sky_shadow_{};
    FloorProj floor_proj_{};
    ZoneOfPos zone_of_pos_{};
};

// ------------------------------------------------------------------------------------------------ The belief
class RecBelief : public botnav::belief::BeliefEngine {
    using Base = botnav::belief::BeliefEngine;

public:
    RecBelief() = default;
    RecBelief(const RecBelief&) = delete;
    RecBelief& operator=(const RecBelief&) = delete;

    void attach(Recorder* r) noexcept {
        rec_ = r;
        steps_ = 0;
    }
    void write_state() {
        if (on()) {
            rec_->put(Type::Switch, Switch{"motion", motion()});
            rec_->put(Type::Switch, Switch{"tact_vantages", tact_vantages()});
        }
    }

    bool on_map_init(const botnav::btz::BtzGraph* graph, bool teambased,
                     const botbtc1::Btc1Store* btc1 = nullptr) {
        const bool ok = Base::on_map_init(graph, teambased, btc1);
        if (on()) rec_->put(Type::BeliefMap, BeliefMap{graph && graph->loaded(), teambased, ok});
        return ok;
    }
    void set_motion(bool v) {
        const bool changed = v != motion();  // the glue calls this every frame
        Base::set_motion(v);
        if (changed && on()) rec_->put(Type::Switch, Switch{"motion", v});
    }
    void set_tact_vantages(bool v) noexcept {
        const bool changed = v != tact_vantages();  // the glue calls this every frame
        Base::set_tact_vantages(v);
        if (changed && on()) rec_->put(Type::Switch, Switch{"tact_vantages", v});
    }
    void on_round() {
        if (on()) rec_->put(Type::BeliefRound, Empty{});
        Base::on_round();
    }
    void on_shutdown() {
        if (on()) rec_->put(Type::BeliefStop, Empty{});
        Base::on_shutdown();
    }
    void on_player_disconnect(int ent) {
        if (on()) rec_->put(Type::BeliefGone, Ent{ent});
        Base::on_player_disconnect(ent);
    }
    bool set_teambased(bool teambased) {
        const bool ok = Base::set_teambased(teambased);
        if (on()) rec_->put(Type::BeliefTeams, BeliefTeams{teambased, ok});
        return ok;
    }
    void set_slot_roster(int ent, int team, bool active, bool alive, std::int32_t now_ms) {
        if (on()) rec_->put(Type::BeliefRoster, BeliefRoster{ent, team, active, alive, now_ms});
        Base::set_slot_roster(ent, team, active, alive, now_ms);
    }
    void set_observer(int ent, std::uint8_t zone, float yaw_deg, float fov_cos, bool in_smoke, bool alive,
                      bool flashed = false, bool thermal_ok = false) {
        if (on()) {
            rec_->put(Type::BeliefObserver,
                      BeliefObserver{ent, zone, yaw_deg, fov_cos, in_smoke, alive, flashed, thermal_ok});
        }
        Base::set_observer(ent, zone, yaw_deg, fov_cos, in_smoke, alive, flashed, thermal_ok);
    }
    void set_objectives_for_context(int ctx, const std::uint8_t* zones, std::size_t count) {
        if (on()) rec_->put(Type::BeliefObjCtx, obj(ctx, zones, count));
        Base::set_objectives_for_context(ctx, zones, count);
    }
    void set_objectives_for_team(int team, const std::uint8_t* zones, std::size_t count) {
        if (on()) rec_->put(Type::BeliefObjTeam, obj(team, zones, count));
        Base::set_objectives_for_team(team, zones, count);
    }
    void set_objectives_all(const std::uint8_t* zones, std::size_t count) {
        if (on()) rec_->put(Type::BeliefObjAll, obj(0, zones, count));
        Base::set_objectives_all(zones, count);
    }
    bool seed_round_spawn_prior(int ctx, const std::uint8_t* zones, std::uint32_t count,
                                std::int32_t now_ms = 0) noexcept {
        const bool ok = Base::seed_round_spawn_prior(ctx, zones, count, now_ms);
        if (on()) {
            rec_->put(Type::BeliefSpawns,
                      BeliefSpawns{ctx, zones != nullptr, zones ? Bytes(zones, zones + count) : Bytes{}, now_ms, ok});
        }
        return ok;
    }
    void add_smoke(const botnav::belief::Vec3f& origin, float radius, std::int32_t start_ms,
                   std::int32_t duration_ms = botnav::belief::kDefaultSmokeDurationMs) {
        if (on()) rec_->put(Type::BeliefSmoke, BeliefSmoke{origin, radius, start_ms, duration_ms});
        Base::add_smoke(origin, radius, start_ms, duration_ms);
    }
    void clear_smokes() {
        if (on()) rec_->put(Type::BeliefNoSmoke, Empty{});
        Base::clear_smokes();
    }
    bool on_sight_pin(int observer, int enemy, std::uint8_t zone, std::int32_t now_ms,
                      const botnav::belief::Vec3f* seen_feet = nullptr,
                      const botnav::belief::Vec3f* seen_vel = nullptr,
                      const botnav::belief::Vec3f* observer_pos = nullptr) {
        const bool ok = Base::on_sight_pin(observer, enemy, zone, now_ms, seen_feet, seen_vel, observer_pos);
#ifndef RECORD_MUTANT_SKIPS_PINS
        if (on()) {
            rec_->put(Type::BeliefPin, BeliefPin{observer, enemy, zone, now_ms, seen_feet != nullptr,
                                                 seen_feet ? *seen_feet : botnav::belief::Vec3f{}, ok});
        }
#endif
        return ok;
    }
    bool on_cue(int observer, botnav::belief::CueKind kind, std::uint8_t zone, float conf_01, int subject,
                std::int32_t now_ms) {
        const bool ok = Base::on_cue(observer, kind, zone, conf_01, subject, now_ms);
        if (on()) {
            rec_->put(Type::BeliefCue,
                      BeliefCue{observer, static_cast<std::uint8_t>(kind), zone, conf_01, subject, now_ms, ok});
        }
        return ok;
    }
    bool record_threat_cue(int observer, botpush::RingCueKind kind, const botnav::belief::Vec3f& true_pos,
                           std::uint8_t true_zone, std::int32_t now_ms, float conf = 0.7f, int subject = -1) {
        const bool ok = Base::record_threat_cue(observer, kind, true_pos, true_zone, now_ms, conf, subject);
        if (on()) {
            rec_->put(Type::BeliefThreatCue,
                      BeliefThreatCue{observer, static_cast<std::uint8_t>(kind), true_zone, true_pos, now_ms, conf,
                                      subject, ok});
        }
        return ok;
    }
    void on_death(int victim, std::uint8_t zone, int killer, std::int32_t now_ms) {
        if (on()) rec_->put(Type::BeliefDeath, BeliefDeath{victim, zone, killer, now_ms});
        Base::on_death(victim, zone, killer, now_ms);
    }
    void on_damage_taken(int victim, std::int32_t now_ms) {
        if (on()) rec_->put(Type::BeliefDamage, EntNow{victim, now_ms});
        Base::on_damage_taken(victim, now_ms);
    }
    void clear_killboxes(int ctx = -1) noexcept {
        if (on()) rec_->put(Type::BeliefClearKillboxes, Ent{ctx});
        Base::clear_killboxes(ctx);
    }
    void on_respawn(int ent, std::int32_t now_ms) {
        if (on()) rec_->put(Type::BeliefRespawn, EntNow{ent, now_ms});
        Base::on_respawn(ent, now_ms);
    }
    void on_fight(int ctx, std::uint8_t zone, float weight) noexcept {
        if (on()) rec_->put(Type::BeliefFight, BeliefFight{ctx, zone, weight});
        Base::on_fight(ctx, zone, weight);
    }
    void step(std::int32_t now_ms, botnav::belief::SmokeBlockedFn smoke_cb = nullptr, void* smoke_user = nullptr) {
        Base::step(now_ms, smoke_cb, smoke_user);
        if (!on()) return;
        rec_->put(Type::BeliefStep, BeliefStep{now_ms, smoke_cb != nullptr, belief_checksum(*this)});
        if (steps_++ % kFullBeliefEvery != 0u) return;
        for (int c = 0; c < context_count(); ++c) {
            const float* e = expected_array(c);
            BeliefFull f{c, Bytes{}};
            if (e) put_bytes(f.expected, e, zone_count() * sizeof(float));
            rec_->put(Type::BeliefFull, std::move(f));
        }
    }
    void step_slice(std::int32_t now_ms, int phase_idx, int num_phases,
                    botnav::belief::SmokeBlockedFn smoke_cb = nullptr, void* smoke_user = nullptr) {
        Base::step_slice(now_ms, phase_idx, num_phases, smoke_cb, smoke_user);
        if (!on()) return;
        rec_->put(Type::BeliefStepSlice,
                  BeliefStepSlice{now_ms, phase_idx, num_phases, smoke_cb != nullptr, belief_checksum(*this)});
    }
    void write_prob_slot(int ctx, int ent, const float* new_dist) noexcept {
        Base::write_prob_slot(ctx, ent, new_dist);
        if (!on()) return;
        BeliefWriteProb m{ctx, ent, Bytes{}};
        if (new_dist && zone_count() > 0u) put_bytes(m.dist, new_dist, zone_count() * sizeof(float));
        rec_->put(Type::BeliefWriteProb, std::move(m));
    }

private:
    static BeliefObj obj(int key, const std::uint8_t* zones, std::size_t count) {
        return BeliefObj{key, zones != nullptr, zones ? Bytes(zones, zones + count) : Bytes{}};
    }
    bool on() const noexcept { return rec_ && rec_->on(); }

    Recorder* rec_ = nullptr;
    std::uint32_t steps_ = 0;
};

}  // namespace botrec
