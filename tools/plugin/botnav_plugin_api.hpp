#pragma once
// botnav_plugin_api.hpp -- Shared cross-TU declarations for the 5 /EHa engine-memory & SEH glue
// translation units of botnav.dll:
//   1. botnav_plugin.cpp      (Plutonium entry, VM plumbing, dvar cache, log buffer, dispatch)
//   2. botnav_eyes_glue.cpp   (Sight traces, Native Eyes, BTZ1, BTC1, BSK1)
//   3. botnav_body_glue.cpp   (FastMove/BPR1, Body/Corridor/Offhand/Ear/Quiet/Vantage, Jump Bench)
//   4. botnav_brain_glue.cpp  (Belief, Brain/Kit/Smoke/Offangle)
//   5. botnav_aux_glue.cpp    (Botchat, Poly, Weapondata, Datablock, RNG, S5b, S4, StuckLog, BlackBox, Record, PeekStub, Loadout)

#define BOTNAV_PLUGIN_API_INCLUDED 1

#include <plutonium_sdk.hpp>

#define NOMINMAX
#include <windows.h>
#ifdef near
#undef near
#endif
#ifdef small
#undef small  // rpcndr.h makes it char, and botnav_trade_gap.hpp has a member with that name
#endif
#include <intrin.h>  // __rdtsc
#include <psapi.h>   // K32GetProcessMemoryInfo
#include <array>
#include <bitset>
#include <chrono>
#include <climits>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "hal/engine_hal.hpp"
#include "hal/host_guard.hpp"
#include "botnav_common.hpp"
#include "botnav_core.hpp"
#include "botnav_opcodes.hpp"
#include "botnav_archetype_style.hpp"
#include "botnav_push_clear.hpp"
#include "botnav_offload_weapondata.hpp"
#include "botnav_gun_reach.hpp"
#include "botnav_offload_datablock.hpp"
#include "botnav_s2_tables.hpp"
#include "botnav_glass_live.hpp"
#include "botnav_mtpool.hpp"
#include "botnav_tickfix_gate.hpp"
#include "iw5_trace_digest.hpp"
#include "botnav_botchat.hpp"
#include "botnav_poly.hpp"
#include "fast_move_abi.hpp"
#include "botnav_program_store.hpp"
#include "botnav_s5b_reaper.hpp"
#include "botnav_s4_store.hpp"
#include "botnav_eyes.hpp"
#include "botnav_weap_optics.hpp"
#include "botnav_btz.hpp"
#include "botnav_btc1.hpp"
#include "botnav_sky_shadow.hpp"
#include "botnav_ear.hpp"
#include "botnav_quiet_approach.hpp"
#include "botnav_tactical_pos.hpp"
#include "botnav_belief.hpp"
#include "botnav_hear_look.hpp"
#include "botnav_near_miss.hpp"
#include "botnav_body_planner.hpp"
#include "botnav_corridor.hpp"
#include "botnav_impromptu_jump.hpp"
#include "botnav_offhand.hpp"
#include "botnav_peek_throw.hpp"
#include "botnav_room_check.hpp"
#include "botnav_arrival_crouch.hpp"
#include "bot_hold_crouch.hpp"
#include "botnav_trade_gap.hpp"
#include "botnav_step0_costs.hpp"
#include "botnav_lane_stack.hpp"
#include "botnav_lost_sight.hpp"
#include "botnav_flash_limit.hpp"
#include "botnav_brain.hpp"
#include "botnav_ride_uav.hpp"
#include "botnav_smoke_tactics.hpp"
#include "botnav_cover_time.hpp"
#include "botnav_retreat_track.hpp"
#include "botnav_spot_line.hpp"
#include "botnav_input_record.hpp"
#include "botnav_input_record_gap.hpp"
#include "botnav_input_record_legs.hpp"
#include "botnav_input_record_body.hpp"
#include "botnav_frame_cost.hpp"
#include "botnav_body_goal.hpp"
#include "botnav_block_mask.hpp"
#include "botnav_go_around.hpp"
#include "botnav_walk_stall_avoid.hpp"
#include "botnav_cover_route.hpp"
#include "botnav_stuck_log.hpp"
#include "botnav_black_box.hpp"
#include "botnav_black_box_step.hpp"

namespace botskill {
struct BotSkillProfile;
}  // namespace botskill

namespace botplug {

using botnav::Vec3;

constexpr std::uintptr_t kPreferredBase = botnav::common::kPreferredBase;
constexpr std::uintptr_t kVmTop         = botnav::common::kVmTopAddr;
constexpr std::uintptr_t kVmInParams    = botnav::common::kVmInParamsAddr;
enum : std::uint32_t {
    kTypeString = botnav::common::kTypeString,
    kTypeVector = botnav::common::kTypeVector,
    kTypeFloat  = botnav::common::kTypeFloat,
    kTypeInt    = botnav::common::kTypeInt,
};

constexpr int kRegistered = 16 + botnav::poly::kBuiltins + 3;
struct vm_value { std::uint32_t raw; std::uint32_t type; };

#ifndef BOTNAV_GAME_T4
// IW5 engine entrypoints sourced from games/iw5/iw5_offsets.hpp (verified by kEngine[] guards).
inline const auto Scr_GetInt       = reinterpret_cast<int(__cdecl*)(unsigned)>(botnav::iw5::kFnScrGetInt);
inline const auto Scr_GetFloat     = reinterpret_cast<float(__cdecl*)(unsigned)>(botnav::iw5::kFnScrGetFloat);
inline const auto Scr_GetVector    = reinterpret_cast<void(__cdecl*)(unsigned, float*)>(botnav::iw5::kFnScrGetVector);
inline const auto Scr_AddInt       = reinterpret_cast<void(__cdecl*)(int)>(botnav::iw5::kFnScrAddInt);
inline const auto Scr_AddFloat     = reinterpret_cast<void(__cdecl*)(float)>(botnav::iw5::kFnScrAddFloat);
inline const auto Scr_AddString    = reinterpret_cast<void(__cdecl*)(const char*)>(botnav::iw5::kFnScrAddString);
inline const auto Scr_AddVector    = reinterpret_cast<void(__cdecl*)(const float*)>(botnav::iw5::kFnScrAddVector);
inline const auto Scr_MakeArray    = reinterpret_cast<void(__cdecl*)()>(botnav::iw5::kFnScrMakeArray);
inline const auto Scr_AddArray     = reinterpret_cast<void(__cdecl*)()>(botnav::iw5::kFnScrAddArray);
inline const auto Dvar_GetString   = reinterpret_cast<const char*(__cdecl*)(const char*, const char*)>(botnav::iw5::kFnDvarGetString);
inline const auto Dvar_FindVar     = reinterpret_cast<const void*(__cdecl*)(const char*)>(botnav::iw5::kFnDvarFindVar);
inline const auto Scr_GetString    = reinterpret_cast<const char*(__cdecl*)(unsigned)>(botnav::iw5::kFnScrGetString);
inline const auto Weapon_MoveScale = reinterpret_cast<void(__cdecl*)(std::uint32_t, std::uint32_t, float*, float*)>(botnav::iw5::kFnWeaponMoveScale);
inline const auto PM_SprintTimeMax = reinterpret_cast<int(__cdecl*)(const void*)>(botnav::iw5::kFnPMSprintTimeMax);
#endif

// Core plugin globals & plumbing (defined in botnav_plugin.cpp).
extern plutonium::sdk::iinterface* g_iface;
extern HMODULE g_module;
extern bool g_armed;
extern bool g_served;
extern bool g_ready;
extern LARGE_INTEGER g_qpf;
extern long g_bad_args;
extern bool g_scripts_started;
extern DWORD g_game_thread;
extern std::uint64_t g_map_generation;
extern bool g_frame_cost_on;
extern botframe::Counter g_frame_cost;

long long micros();
void log_info(const std::string& m);
void fast_dvar_reset() noexcept;
int fast_dvar_int(const char* name, int fallback, std::int32_t now_ms);
float fast_dvar_float(const char* name, float fallback, std::int32_t now_ms);
void flush_out();
void out_line(const std::string& s);
void out_fmt(const char* fmt, ...);
void out_memory(const char* tag);
std::string dll_dir();
bool safe_name(const std::string& s);
const botnav::poly::MapDataDir& resolve_map_data_dir(const std::string& mapname);
const botnav::poly::MapDataDir& map_data_dir_for(const std::string& mapname);
int net_port();
std::string dedicated_evidence();
bool read_bytes(std::uintptr_t a, unsigned char* out, std::size_t n);
bool read_client_speed_cap(std::uint32_t entnum, double* out_walk, double* out_sprint);
unsigned nparams();
std::uint32_t arg_type(unsigned i);
bool arg_given(unsigned i);
void bad_args(const char* fn, unsigned i);
bool arg_num(const char* fn, unsigned i, float* out);
bool arg_int(const char* fn, unsigned i, int* out);
bool arg_vec(const char* fn, unsigned i, Vec3* out);
const char* arg_cstr(const char* fn, unsigned i, std::size_t* out_len = nullptr);
bool arg_str(const char* fn, unsigned i, std::string* out);
void add_vec(const Vec3& p);
bool trace_str(unsigned i, std::string* out);
bool glass_engine_read(std::uint32_t a, void* out, std::size_t n);
const botnav::glass_live::State& glass_now();
bool glass_live_on();
void frame_cost_add(long long us);

// Poly glue (defined in botnav_aux_glue.cpp).
int level_time();
void botnav_poly_level_start();
void botnav_poly_register(plutonium::sdk::interfaces::gsc* gsc);
bool trace_poly_dispatch(const std::string& op);
namespace polyg {
constexpr int kSlots = botnav::hal::GameTraits::kMaxClients;
struct Slot {
    std::uint32_t level = 0;
    botnav::poly::Route route;
};
extern botnav::poly::Planner pg_poly;
extern bool pg_loaded;
extern std::string pg_map;
extern std::uint32_t pg_level;
extern Slot pg_slot[kSlots];
extern long pg_routes;
extern long pg_routes_found;
extern botnav::poly::PlanBudget pg_budget;
extern long long pg_route_us;
extern long long pg_route_worst;
void budget_tick();
}  // namespace polyg

// Weapondata / Datablock / S4 / S5b / RNG / Botchat / Loadout / Peekstub (defined in botnav_aux_glue.cpp).
namespace wdglue {
extern ::botnav::weapondata::Table g_table;
extern bool g_ok;
}  // namespace wdglue

namespace dbglue {
extern ::botnav::s2::WeaponTypesStore g_weapon_types;
extern std::uint64_t g_weapon_types_gen;
void reset_s2_runtime_stores();
bool kit_receipt_enabled();
const std::array<unsigned, 9>& kit_receipt_counts();
bool persona_voice(const std::string& id, std::string* pool_out, float* talk_out);
}  // namespace dbglue

bool s4glue_kit_receipt(std::uint32_t tok, bool* out_has_snap, std::uint32_t* out_mask);
void cb_s4_player_reset(unsigned int client_num);
void trace_s4_on_map_init(const std::string& mapname);
void trace_s4_on_game_shutdown(int free_scripts);
void trace_s4_on_plugin_shutdown();
bool trace_s4_dispatch(const std::string& op);

void trace_s5b_reset(const char* why);
bool trace_s5b_dispatch(const std::string& op);

namespace chatglue {
int draw(int max);
}  // namespace chatglue

bool trace_botchat_dispatch(const std::string& op);
bool trace_weapondata_dispatch(const std::string& op);
bool trace_datablock_dispatch(const std::string& op);
bool trace_rng_dispatch(const std::string& op);
void trace_loadout_on_map_init();
bool trace_loadout_dispatch_op(botnav::opcodes::BotOp op);
bool trace_loadout_dispatch(const std::string& op);
void PLUTONIUM_CALLBACK cb_peekstub_frame_game();

// Stuck log & Black box (defined in botnav_aux_glue.cpp).
namespace stuckg {
extern botstuck::Log g_log;
extern std::uint64_t g_steps;
void add_time(long long us);
class Timer {
public:
    Timer() : start_(micros()) {}
    ~Timer() { add_time(micros() - start_); }
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
private:
    long long start_;
};
bool plain_map(const std::string& map);
}  // namespace stuckg
void trace_stuck_on_map_init(const std::string& map);
void trace_stuck_on_game_shutdown(int free_scripts);
void trace_stuck_on_shutdown();

namespace boxg {
struct PlanEnd {
    botbox::RouteEnd end = botbox::RouteEnd::kNotFound;
    bool searched = false;
};
struct RowIn {
    float ads = 0.0f, yaw = 0.0f, pitch = 0.0f;
    std::uint32_t weapon = 0u;
    int weapon_state = 0;
    const botcorridor::NextStep* next = nullptr;
    float top_speed = 0.0f;
    int result = -1;
    bool stalled = false;
    int target = -1;
    bool throwing = false, remote = false;
    botbox::Row::Keys keys{};
    botbox::Row::Gaze gaze{};
    botbox::Row::Posture posture{};
    botbox::Row::Cues cues{};
};
bool on();
__declspec(noinline) void bot_step(int bot, int now_ms, long long from);
void bot_step_end(int now_ms);
__declspec(noinline) void phase(bool prematch_done, bool game_ended, int now_ms);
__declspec(noinline) void score(int now_ms, int slot, int kind, int owner, float radius, std::uint32_t flags,
                                const botbox::V3& at);
__declspec(noinline) void life(int bot, int spawn, int team, const botbox::V3& at);
__declspec(noinline) void end_life(int bot, int killer, int now_ms);
__declspec(noinline) void damage(int bot, bool from_rear, int now_ms);
__declspec(noinline) void decision(int bot);
__declspec(noinline) void goal(int bot, const botcorridor::CorridorIn& cin, botbox::Who who, botbox::Rule rule,
                               const botbox::GoalFacts& facts);
__declspec(noinline) void asked(int bot, const botcorridor::PlanCause& why);
__declspec(noinline) void answered(int bot, const PlanEnd& how, long long used_us, long long limit_us);
__declspec(noinline) void order(int bot, const botcorridor::StepTrace& trace, const botcorridor::CorridorOut& out,
                                const botbox::OrderFacts& facts, botbox::Who who);
__declspec(noinline) void row(int bot, const RowIn& in, const std::optional<int>& intent, const botstuck::Step& s);
}  // namespace boxg
void trace_box_on_map_init(const std::string& map);
void trace_box_on_game_shutdown(int free_scripts);
void trace_box_on_shutdown();

void trace_record_on_map_init(const std::string& map);
void trace_record_on_game_shutdown(int free_scripts);
void trace_record_on_shutdown();

// Sight, Eyes, BTZ1, BTC1, BSK1 (defined in botnav_eyes_glue.cpp).
namespace sightg {
inline const auto kSightTrace  = reinterpret_cast<void(__cdecl*)(int*, const float*, const float*, int, int, int)>(0x0050D080);
inline const auto kBulletTrace = reinterpret_cast<void(__cdecl*)(void*, const float*, const float*, int, int, int)>(0x0050CFB0);
inline const auto kSurfaceName = reinterpret_cast<const char*(__cdecl*)(int)>(0x005C4750);
constexpr int kNoEntity = botnav::common::kEntityNumNone;
constexpr int kSightMask = 0x801803;
constexpr int kBulletMask = 0x806831;
constexpr int kContentsFoliage = 0x2;
constexpr int kContentsGlass = 0x10;
constexpr std::uint32_t kVisualSolidBits = 0x801001u;
constexpr int kSightNoFoliageMask = kSightMask & ~kContentsFoliage;
constexpr int kFoliageProbeMask = 0x800000 | kContentsFoliage;
constexpr int kBulletFoliageMask = kBulletMask | kContentsFoliage;
constexpr int kSeeMask = kBulletMask & ~0x2000;
constexpr int kSkipContents = 0x30000;
constexpr int kMaxSkips = 8;
struct Bullet {
    float fraction = 1.0f;
    float normal[3] = {0.0f, 0.0f, 0.0f};
    std::uint32_t sflags = 0, contents = 0;
    std::int32_t hit_type = 0;
    std::uint16_t hit_id = 0;
    bool all_solid = false;
    bool start_solid = false;
    const char* surface = "";
};
extern long s_seh_faults;
extern std::uint64_t s_engine_traces;
bool seh_bullet_trace(unsigned char raw[128], const float a[3], const float b[3], int ignore, int mask,
                      const char** out_surface);
Bullet bullet(const Vec3& a, const Vec3& b, int ignore, int mask);
Bullet bullet_skip_from_first(const Bullet& first, const Vec3& a, const Vec3& b, int ignore, int mask, int skip,
                              std::uint32_t* out_skipped_contents = nullptr);
Bullet bullet_skip(const Vec3& a, const Vec3& b, int ignore, int mask, int skip,
                   std::uint32_t* out_skipped_contents = nullptr);
bool sight(const Vec3& a, const Vec3& b, int ignore, int mask);
bool sight_checked(const Vec3& a, const Vec3& b, int ignore, int mask, bool* out_fault);
bool is_glass_hit(const Bullet& t);
bool clear(const Bullet& t);
}  // namespace sightg
void botnav_sight_level_start();
void botnav_sight_register(plutonium::sdk::interfaces::gsc* gsc);

namespace eyesg {
extern botnav::eyes::EyesEngine g_eyes;
extern std::int32_t g_last_dmg_ms[botnav::eyes::kMaxEnts];
extern bool g_last_dmg_rear[botnav::eyes::kMaxEnts];
extern bool g_remote_or_linked[botnav::eyes::kMaxEnts];
extern bool g_on_ground[botnav::eyes::kMaxEnts];
extern weapoptics::LiveOpticOut g_frame_optics[botnav::eyes::kMaxEnts];
extern std::uint32_t g_frame_optics_wid[botnav::eyes::kMaxEnts];
extern bool g_frame_optics_alt[botnav::eyes::kMaxEnts];
extern bool g_frame_optics_valid[botnav::eyes::kMaxEnts];
extern long g_seh_faults;
botnav::eyes::RayQuality cb_engine_ray(const botnav::eyes::Vec3f& a, const botnav::eyes::Vec3f& b,
                                       int ignore_ent, void* user);
int opt_int(unsigned idx, int def);
float opt_flt(unsigned idx, float def);
}  // namespace eyesg
void trace_eyes_on_map_init(const std::string& mapname);
void trace_eyes_on_player_reset(unsigned int client_num);
void trace_eyes_on_game_shutdown(int free_scripts);
void trace_eyes_on_shutdown();
bool trace_eyes_dispatch(botnav::opcodes::BotOp op);

namespace btzg {
extern botnav::btz::BtzGraph g_btz;
extern bool g_btz_bna_matched;
extern std::string g_btz_sha256;
}  // namespace btzg
void trace_btz_on_map_init(const std::string& mapname);
void trace_btz_on_game_shutdown(int free_scripts);
void trace_btz_on_shutdown();
bool trace_btz_dispatch(const std::string& op);

namespace btc1g {
extern botbtc1::Btc1Store g_btc1;
extern bool g_btc1_matched;
extern std::string g_btc1_path;
}  // namespace btc1g
void trace_btc1_on_map_init(const std::string& mapname);
void trace_btc1_on_game_shutdown(int free_scripts);
void trace_btc1_on_shutdown();
bool trace_btc1_dispatch(const std::string& op);

namespace bsk1g {
extern botskyshadow::Bsk1Store g_bsk1;
extern bool g_bsk1_matched;
extern std::string g_bsk1_path;
}  // namespace bsk1g
void trace_bsk1_on_map_init(const std::string& mapname);
void trace_bsk1_on_game_shutdown(int free_scripts);
void trace_bsk1_on_shutdown();
bool trace_bsk1_dispatch(const std::string& op);

// FastMove, Body, Jump Bench (defined in botnav_body_glue.cpp).
namespace fmglue {
fastmove::FastMoveApiV2* resolve_for_frame(std::int32_t now_ms);
}  // namespace fmglue
void trace_fastmove_poly_clear();
void trace_fastmove_poly_loaded();
void trace_fastmove_reset(const char* why);
bool trace_fastmove_dispatch(botnav::opcodes::BotOp op);

namespace bodyg {
constexpr std::uintptr_t kWeapCompleteDefs = botnav::common::kWeapCompleteAddr;
struct CachedEyes {
    bool has_tick = false;
    std::int32_t tick_ms = -1;
    botnav::eyes::TickResult res{};
};
struct EarInvestigateCue {
    bool valid = false;
    botbody::Vec3f pos{};
    std::uint8_t zone = bothear::kNoZone;
    int rel = 0;
    std::int32_t first_seen_ms = 0;
    std::int32_t last_heard_ms = 0;
    botear::SoundKind kind = botear::SoundKind::kNone;
};
// Teammate-blocked-at-goal / blocked-behind-teammate + reverse camper-blocking-teammate signal.
struct MateBlockSignal {
    bool blocked_behind_mate = false;
    bool blocked_at_goal = false;
    int blocker_ent = -1;
    std::int32_t blocked_ms = 0;
    bool blocking_teammate = false;
    int blocked_mate_ent = -1;
    std::int32_t blocking_mate_ms = 0;
    botbody::Vec3f blocked_mate_pos{};
};
extern botrec::RecBody g_planner;
extern botrec::RecMover g_corridor;
extern botrec::RecLegs g_legs;
extern botrec::RecGap g_gap;
extern CachedEyes g_eyes_cache[botbody::kBotBodyMaxSlots];
extern bool g_native_body_on;
extern bool g_native_corridor_on;
extern long g_seh_faults;
extern std::array<bool, botbody::kBotBodyMaxSlots> g_seen_as_bot;
extern std::array<std::int32_t, botbody::kBotBodyMaxSlots> g_last_unsilenced_fire_ms;
int read_dvar_int(const char* name, int fallback);
void refresh_frame_config(int now_ms);
}  // namespace bodyg

void trace_skill_sheet_fill_eyes(botnav::eyes::TickParams& p);
void trace_body_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags);
void trace_body_on_fire(int shooter, std::int32_t now_ms);
void trace_body_on_eyes_tick(int bot_ent, std::int32_t now_ms, const botnav::eyes::TickResult& res);
void trace_body_on_spawn(int ent, std::int32_t now_ms);
void trace_body_on_damage(int victim, int attacker, int dmg, const std::string& mod,
                          const botnav::eyes::Vec3f& hit_dir, std::int32_t now_ms);
void trace_body_on_death(int victim, int attacker, const std::string& mod, std::int32_t now_ms);
void trace_body_on_round(int kind);
void trace_body_on_player_reset(unsigned int client_num);
void trace_body_on_map_init(const std::string& map);
void trace_body_on_game_shutdown(int free_scripts);
void trace_body_on_shutdown();
void trace_body_apply_persona(int bot_ent, std::uint8_t arch_id, std::uint8_t eff_arch_id,
                              const botskill::BotSkillProfile& sk);
bool trace_body_dispatch(botnav::opcodes::BotOp op);
bool trace_body_native_offhand_active();
bool trace_body_tact_vantages_on();
bool trace_body_vantage_active(int bot_ent);
const bottact::VantageHoldState* trace_body_vantage_state(int bot_ent);
const bottact::VantageHoldOut* trace_body_vantage_out(int bot_ent);
void trace_body_vantage_begin(int bot_ent, std::uint32_t post_idx, const botbtc1::VantagePost& post,
                              std::int32_t now_ms, std::int32_t hold_cap_ms,
                              float arrival_radius_u = bottact::kVantageArrivalRadiusU);
void trace_body_vantage_sync_cap(int bot_ent, std::int32_t now_ms, std::int32_t remaining_cap_ms);
void trace_body_vantage_clear(int bot_ent);
bool trace_body_vantage_consume_rotate(int bot_ent);
bool trace_body_vantage_is_burned(int bot_ent, const botbtc1::Vec3f& pos, std::int32_t now_ms);
float trace_body_gun_window_range(int bot_ent);
bool trace_body_sky_shadow_on();
void trace_body_set_sky_route_threat(int bot_ent, const botskyshadow::RouteThreat& threat,
                                     std::int32_t now_ms,
                                     std::int32_t ttl_ms = botskyshadow::kRouteThreatTtlMs);
void trace_body_clear_sky_route_threat(int bot_ent);
bool trace_body_ear_investigate_cue(int bot_ent, bodyg::EarInvestigateCue* out);
bool trace_body_mate_block_signal(int bot_ent, bodyg::MateBlockSignal* out);
bool trace_body_recent_upward_climb(int bot_ent, std::int32_t now_ms);
bool trace_body_briefcase_cue(int bot_ent, std::int32_t now_ms, botbody::Vec3f* out_pos,
                              int* out_kind, std::int32_t* out_heard_ms);
float trace_body_eff_fire_range_sq(int bot_ent);
bool trace_body_secondary_swap(int bot_ent, std::uint8_t* out_reason);
bottact::SkillTactDials trace_body_tact_dials(int bot_ent);
bool trace_body_tact_style(int bot_ent, botstyle::TacticalPosStyleSlice* out);
bool trace_body_under_fire_retreating(int bot_ent);

void trace_jump_bench_on_map_init(const std::string& map);
void trace_jump_bench_on_game_shutdown(int free_scripts);
void trace_jump_bench_on_shutdown();
void trace_jump_bench_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags);
bool trace_jump_capsule_clear(const float a[3], const float b[3], int pass_ent);
bool trace_jump_probe_floor_z(const float pt[3], float max_drop_u, int pass_ent, float* out_floor_z);
bool trace_jump_probe_rail_blocker(const float takeoff[3], const float land[3], int pass_ent, float* out_blocker_h);
double trace_jump_live_p99_us();
std::uint64_t trace_jump_live_count();
std::uint64_t trace_jump_live_startsolid();
long trace_jump_seh_faults();
void trace_jump_live_reset();

// Belief & Brain (defined in botnav_brain_glue.cpp).
namespace beliefg {
struct LocalSmoke {
    bool active = false;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float radius = 255.0f;
    std::int32_t start_ms = 0;
    std::int32_t duration_ms = botnav::belief::kDefaultSmokeDurationMs;
};
extern botrec::RecBelief g_belief;
extern std::array<std::int32_t, botnav::belief::kMaxEnts> g_last_eyes_tick_ms;
extern std::array<std::uint8_t, botnav::belief::kMaxEnts> g_last_obs_zone;
extern std::array<LocalSmoke, botnav::belief::kMaxSmokes> g_smokes;
extern bothear::Table g_hear;
extern bothear::Counters g_hear_c;
extern bool g_hear_look_on;
extern bool g_hear_close_on;
extern botmiss::Table g_miss;
extern botmiss::Counters g_miss_c;
extern bool g_near_miss_on;
bool ready_for_ops();
std::uint8_t zone_of_pos(float x, float y, float z);
std::uint8_t observer_zone_of_ent(int ent);
bool point_in_local_smoke(float x, float y, float z, std::int32_t now_ms);
}  // namespace beliefg

void trace_belief_on_map_init(const std::string& mapname);
void trace_belief_on_round(int kind);
void trace_belief_on_player_reset(unsigned int client_num);
void trace_belief_on_game_shutdown(int free_scripts);
void trace_belief_on_shutdown();
void trace_belief_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags);
void trace_belief_on_eyes_tick(int bot_ent, float fov_cos, std::uint32_t tick_flags,
                               std::int32_t now_ms, const botnav::eyes::TickResult& res);
void trace_belief_on_spawn(int ent, std::int32_t now_ms);
void trace_belief_on_damage(int victim, std::int32_t now_ms);
void trace_belief_on_death(int victim, int attacker, std::int32_t now_ms);
void trace_belief_on_smoke(const botnav::eyes::Vec3f& origin, std::int32_t start_ms, float radius,
                           std::int32_t duration_ms = botnav::belief::kDefaultSmokeDurationMs);
void trace_belief_on_fire(int shooter, std::int32_t now_ms);
void trace_near_miss_set_react(int bot_ent, std::int32_t react_ms);
void trace_near_miss_on_fire(int shooter, std::int32_t now_ms);
bool trace_belief_dispatch(botnav::opcodes::BotOp op);

namespace braing {
extern botrec::RecBrain g_brain;
}  // namespace braing

struct BrainGunIn {
    bool known = false;
    std::uintptr_t ps = 0u;
    std::uint32_t weapon_id = 0u;
    std::uint32_t weapon_flags = 0u;
    int dual_flag = 0;
    std::uint32_t pm_flags = 0u;
    int clip_ammo = 0;
    int stock_ammo = 0;
    bool is_reloading = false;
    bool is_riotshield = false;
};

void trace_brain_on_map_init(const std::string& map);
void trace_brain_on_smoke(const botnav::eyes::Vec3f& origin, std::int32_t start_ms, float radius);
void trace_brain_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags);
void trace_brain_on_round(int kind);
void trace_brain_on_spawn(int ent, std::int32_t now_ms);
void trace_brain_on_damage(int victim, int attacker, int dmg, std::int32_t now_ms,
                           const botnav::eyes::Vec3f& vdir = botnav::eyes::Vec3f{0.0f, 0.0f, 0.0f},
                           bool hit_off_axis = false);
void on_ordnance_hitmarker_hook(int attacker_ent, int victim_ent, const char* weapon, bool hit_blast_shield,
                                std::int32_t now_ms);
void on_bot_skill_profile_hook(int bot_ent, const botskill::BotSkillProfile& prof);
botskill::BotSkillProfile trace_brain_skill_profile(int bot_ent, bool* out_sheet_on = nullptr);
void trace_brain_on_death(int victim, int attacker, const std::string& mod, const std::string& weap,
                          std::int32_t now_ms);
void trace_brain_on_player_reset(unsigned int client_num);
void trace_brain_on_game_shutdown(int free_scripts);
void trace_brain_on_shutdown();
bool trace_brain_dispatch(botnav::opcodes::BotOp op);
bool trace_shot_line_clear(const float a[3], const float b[3]);
bool trace_sight_line_clear(const float a[3], const float b[3], std::int32_t now_ms);
bool trace_brain_is_objective_pinned(int bot_ent);
bool trace_brain_near_complete_obj(int bot_ent, botbody::Vec3f* out_center = nullptr, float* out_radius = nullptr);
bool trace_brain_near_hot_obj(int bot_ent, const botbody::Vec3f& origin, float max_dist_u);
void trace_brain_clear_fire_use(int bot_ent, std::int32_t now_ms) noexcept;
bool trace_brain_in_flank_or_carrier(int bot_ent);
bool trace_brain_echelon_info(int bot_ent, std::int32_t now_ms, bool* out_is_wingman, float* out_cohesion_mult);
bool trace_brain_choke_react_ready(int bot_ent, std::int32_t now_ms);
void trace_brain_commit_choke_react(int bot_ent, const botbrain::ChokeReactOut& cro, std::int32_t now_ms,
                                    const botbody::Vec3f& bot_origin, std::uint8_t my_zone);
namespace braing {
using botplug::trace_sight_line_clear;
using botplug::trace_brain_is_objective_pinned;
using botplug::trace_brain_in_flank_or_carrier;
using botplug::trace_brain_echelon_info;
using botplug::trace_brain_choke_react_ready;
using botplug::trace_brain_commit_choke_react;
}  // namespace braing
int trace_brain_chemistry();
bool trace_brain_can_change_goals();
bool trace_brain_fire_spot(int bot_ent, std::uint32_t* number);
bool trace_brain_fire_spot_state(int bot_ent, bool* out_arrived, botfire::Phase* out_phase);
bool trace_brain_offangle_state(int bot_ent, bool* out_pre_ads, bool* out_suppress_look_side, bool* out_grass_crouch);
bool trace_brain_is_active();
bool trace_brain_consume_offhand_action(int bot_ent, botbrain::BrainActionOut* out_act);
bool trace_brain_decide_for_body(
    int bot_ent, int now_ms, bool alive, bool remote_or_dead, int team,
    const botbody::Vec3f& origin, int health, float ammo_frac,
    bool has_blindeye, bool has_assassin, bool has_target, int visible_enemies,
    bool corridor_arrived, bool corridor_bad_path, bool in_hands_busy,
    botbrain::BrainDecisionOut* out_dec,
    botbrain::BotDrivesView* out_drives = nullptr,
    const BrainGunIn* gun = nullptr,
    std::int16_t oor_stalk_zone = -1);
const botroute::Plan& trace_brain_route_plan(int bot_ent);
bool trace_brain_tdm_outdoor_overlook_mask(int cov_bctx, std::int32_t now_ms,
                                           std::uint8_t* out_mask, std::uint32_t zone_count);
void trace_brain_note_route(bool found, long long us);
std::uint64_t trace_brain_match_seed();
float trace_brain_trade_gap_chance(int bot_ent, int team);
bool trace_brain_goal_is_urgent(int bot_ent);
bool trace_brain_is_jugg_carrier(int bot_ent) noexcept;
bool trace_brain_top_up_pending(int bot_ent) noexcept;
int trace_brain_role_of(int bot_ent);
botbrain::ChokeReactOut trace_brain_eval_choke_react(int bot_ent, const botbrain::ChokeReactIn& in);
bool trace_brain_sky_gun_target(int bot_ent, botbrain::SkyGunTarget* out);
bool trace_brain_sd_bomb_state(int bot_ent, bool* out_planted, float* out_timer_s, bool* out_is_defender);
bool trace_brain_sd_quiet_state(int bot_ent, int team, botbrain::SdQuietState* out);
bool trace_brain_living_rework_on();
bool trace_brain_buddy_yield(int bot_ent, botbuddy::PersonalSpaceOut* out);
bool trace_brain_tbag_on();
void trace_brain_eyes_priority(int bot_ent, int now_ms, int* out_nem_ent, std::uint8_t* out_nem_tier,
                               int* out_streaker_ent);
bool trace_brain_has_chat_events();
std::size_t trace_brain_drain_chat_events(botbrain::BrainChatEvent* out, std::size_t cap);
void trace_brain_push_chat_event(int actor_ent, int subject_ent, botbrain::BrainChatKind kind,
                                 std::uint8_t detail, int now_ms);
bool trace_brain_last_kill_info(int bot_ent, int* out_ms, botbrain::Vec3f* out_victim_pos,
                                bool* out_nem, bool* out_streaker, bool* out_sd_final);
const botbrain::DecisionTrace& trace_brain_decision_trace(int bot_ent);

}  // namespace botplug
