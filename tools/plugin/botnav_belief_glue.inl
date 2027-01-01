// botnav_belief_glue.inl -- Factored Native Enemy-Belief live IW5 glue.
// Included inside botnav_plugin.cpp's anonymous namespace AFTER botnav_btz_glue.inl
// (botnav_belief.hpp is included at global scope).
//
// Canonical flat GSC op seam (zero adapter edits).
// Dispatches 9 flat ops over existing botnav_op_v1 / botnav_op_v2 (zero adapter edits).
//
// Mandatory Anti-Cheat & Safety Invariants:
//   1. ONLY living bots that actively ticked eyes_tick_v2 recently (<= 150 ms) feed Bayes
//      sight-clearing via set_observer(..., alive=true). Non-pinning human teammates and
//      remote-seat bots NEVER act as anti-radar sight-clearers.
//   2. on_sight_pin receives ONLY admitted visible contacts (c.vis_flags & kVisVisible)
//      using c.last_seen_pos -- NEVER raw snaps_[enemy].origin.
//   3. on_respawn NEVER reads hidden enemy spawn coordinates; FFA death_heat/fight_heat stay
//      strictly isolated to victim/killer contexts.
//   4. last_obs_zone[ent] caches ONLY active observer/caller projections and is cleared on
//      spawn, death, connect/disconnect, round restart, and map init (zero cross-life leak).
//   5. Live smoke checks mirror ev_smoke_v1 locally so EyesEngine::stats().smoke_blocks is
//      never polluted by Belief clearing checks.
//   6. Optional btz-belief-replay-v1 JSON capture is OFF by default (bots_belief_replay 0);
//      true_enemies ground truth is read ONLY by the outer replay logger, NEVER passed into
//      BeliefEngine.

#include "botnav_hear_look.hpp"  // pure logic; botnav only, not bottickfix
#include "botnav_near_miss.hpp"  // pure logic; botnav only

namespace beliefg {

constexpr std::int32_t kStepCadenceMs = 250;         // 4 Hz update cadence
constexpr int          kStaggerPhases = 5;           // 5-tick staggered slice at 20 Hz for >18p lobbies
constexpr std::int32_t kObsEyesFreshMs = 150;        // observer must have ticked eyes_tick_v2 within 150 ms
constexpr std::size_t  kMaxReplayFrames = 2400u;     // 10 min @ 4 Hz (keeps JSON well under 32 MB cap)
constexpr std::size_t  kMaxPendingEvents = 32u;

botrec::RecBelief g_belief;
bool g_enabled = true;
std::string g_map;
bool g_round_restart_pending = false;  // Preserves S&D corridor_attrition_ across map_restart(1)
bool g_log_post_prior_att = false;     // Emits 1-line post-prior carryover status once in Round 2+
std::uint32_t g_sync_flags = 0u;
std::int32_t g_last_step_ms = -1;
std::int32_t g_last_slice_ms = -1;
int g_step_phase = 0;
std::uint32_t g_replay_seq = 0u;

std::array<std::int32_t, botnav::belief::kMaxEnts> g_last_eyes_tick_ms{};
std::array<std::int32_t, botnav::belief::kMaxEnts> g_last_fire_cue_ms{};
std::array<std::uint8_t, botnav::belief::kMaxEnts> g_last_obs_zone{};
std::array<float, botnav::belief::kMaxEnts> g_bot_fov_cos{};
std::array<bool, botnav::belief::kMaxEnts> g_bot_flashed{};
std::array<bool, botnav::belief::kMaxEnts> g_bot_thermal{};

#ifndef BOTNAV_PLUGIN_API_INCLUDED
struct LocalSmoke {
    bool active = false;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float radius = 255.0f;
    std::int32_t start_ms = 0;
    std::int32_t duration_ms = botnav::belief::kDefaultSmokeDurationMs;
};
#endif
std::array<LocalSmoke, botnav::belief::kMaxSmokes> g_smokes{};

// Each bot's own latest footstep or heartbeat cue (Fix 1). belief_cue_v2 fills it, the
// body looks at it. Kept and counted always; bots_hear_look (0|1, default 0) only decides whether a look is sent.
static_assert(bothear::kMaxBots == botnav::belief::kMaxEnts, "hear-look table size");
static_assert(bothear::kKindFootstep == static_cast<int>(botnav::belief::CueKind::Footstep) &&
              bothear::kKindHeartbeat == static_cast<int>(botnav::belief::CueKind::Heartbeat),
              "hear-look cue kinds");
bothear::Table g_hear;
bothear::Counters g_hear_c{};
// Set by the body's refresh_frame_config before each look. The body's reset must not clear it: at shutdown that
// runs before the summary below, which would then say on 0.
bool g_hear_look_on = false;
bool g_hear_close_on = false;  // Close-hearing gating (bots_hear_close, default 0; requires bots_hear_look)

// Shots that just missed a bot (near-miss reaction). Shots and near misses are always counted, but only
// bots_near_miss_look (0|1, default 0) makes it trace, keep anything or look. The body sets the switch, and its
// reset must not clear it either (see g_hear_look_on).
static_assert(botmiss::kMaxBots <= botnav::belief::kMaxEnts && botmiss::kMaxBots <= botnav::eyes::kMaxEnts,
              "near-miss table size");
constexpr std::int32_t kMissEarFreshMs = 250;  // only bots with an eyes tick this recent can notice one
botmiss::Table g_miss;
botmiss::Counters g_miss_c{};
bool g_near_miss_on = false;
std::int32_t g_miss_react_ms[botmiss::kMaxBots] = {};  // 0 = none seen yet: 250 ms
long long g_miss_us = 0;
long long g_miss_worst = 0;

std::uint64_t g_queries = 0;
std::uint64_t g_cue_ops = 0;
long long g_us_total = 0;
long long g_us_worst = 0;

// --------------------------------------------------------------- Optional Live Replay Capture (default OFF)
struct ReplayObs {
    int ent = -1;
    std::uint8_t zone = botnav::belief::kNoZone;
    float yaw_deg = 0.0f;
    float fov_cos = 0.5f;
    float pos[3] = {0.0f, 0.0f, 0.0f};
};

struct ReplayPin {
    int ent = -1;
    std::uint8_t zone = botnav::belief::kNoZone;
    float pos[3] = {0.0f, 0.0f, 0.0f};
};

struct ReplayCue {
    std::uint8_t kind = 0u;
    std::uint8_t zone = botnav::belief::kNoZone;
    int ent = -1;
    float strength = 0.0f;
    float pos[3] = {0.0f, 0.0f, 0.0f};
};

struct ReplayTruth {
    int ent = -1;
    std::uint8_t zone = botnav::belief::kNoZone;
    float pos[3] = {0.0f, 0.0f, 0.0f};
};

struct ReplayFrame {
    std::int32_t t_ms = 0;
    int ctx = 0;
    std::vector<float> E;
    std::vector<float> E_vis;
    std::vector<float> death_heat;
    int living_enemies = 0;
    float evis_floor = 0.0f;
    std::vector<ReplayObs> observers;
    std::vector<ReplayPin> pins;
    std::vector<ReplayCue> cues;
    std::vector<ReplayTruth> truth;
    int preaim_oz = -1;
    int preaim_tz = -1;
    float preaim_sc = 0.0f;
    int nade_z = -1;
    float nade_sc = 0.0f;
    bool nade_pass = false;
    int streak_z = -1;
    float streak_sc = 0.0f;
    bool streak_pass = false;
};

std::vector<ReplayFrame> g_replay_frames;
std::vector<ReplayPin> g_pending_pins;
std::vector<ReplayCue> g_pending_cues;
std::string g_replay_map;
std::string g_replay_sha;
std::uint32_t g_replay_Z = 0u;
bool g_replay_teambased = true;
int g_replay_ctx = -1;

// --------------------------------------------------------------- Helpers
void reset_slot_cache(int ent) {
    if (ent < 0 || ent >= botnav::belief::kMaxEnts) return;
    const auto i = static_cast<std::size_t>(ent);
    g_last_eyes_tick_ms[i] = -100000;
    g_last_fire_cue_ms[i] = -100000;
    g_last_obs_zone[i] = botnav::belief::kNoZone;
    g_bot_fov_cos[i] = 0.5f;
    g_bot_flashed[i] = false;
    g_bot_thermal[i] = false;
    g_hear.clear(ent, g_hear_c);  // death, spawn and disconnect
    g_miss.clear(ent);
}

void reset_all_slot_caches() {
    g_hear.clear_all(g_hear_c);   // round, map change and shutdown
    g_miss.clear_all();
    for (int i = 0; i < botnav::belief::kMaxEnts; ++i) reset_slot_cache(i);
    for (auto& s : g_smokes) s = LocalSmoke{};
    g_last_step_ms = -1;
    g_last_slice_ms = -1;
    g_step_phase = 0;
    g_pending_pins.clear();
    g_pending_cues.clear();
}

bool poll_enabled_dvar() {
    return fast_dvar_int("bots_native_belief", 1, level_time()) != 0;
}

bool poll_push_clear_dvar() {
    return fast_dvar_int("bots_push_clear", 0, level_time()) != 0;
}

bool is_human_slot(int ent) {
    return ent >= 0 && ent < botnav::belief::kMaxEnts &&
           g_last_eyes_tick_ms[static_cast<std::size_t>(ent)] < 0;
}

bool poll_replay_dvar() {
    return fast_dvar_int("bots_belief_replay", 0, level_time()) != 0;
}

int poll_replay_ctx_override() {
    const int val = fast_dvar_int("bots_belief_replay_ctx", -1, level_time());
    if (val < 0 || val >= botnav::belief::kMaxContexts) return -1;
    return val;
}

bool ready_for_ops() {
    return g_enabled && g_belief.loaded() && btzg::g_btz.loaded() && polyg::pg_loaded;
}

std::uint8_t zone_of_pos(float x, float y, float z) {
    if (!polyg::pg_loaded || !btzg::g_btz.loaded()) return botnav::belief::kNoZone;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return botnav::belief::kNoZone;
    const botnav::poly::Projection pr = polyg::pg_poly.project(botnav::poly::V3{x, y, z}, 48.0);
    if (!pr.ok) return botnav::belief::kNoZone;
    const std::uint8_t zi = btzg::g_btz.zone_of_area(pr.area);
    return (zi < btzg::g_btz.zone_count()) ? zi : botnav::belief::kNoZone;
}

std::uint8_t observer_zone_of_ent(int ent) {
    if (ent < 0 || ent >= botnav::belief::kMaxEnts) return botnav::belief::kNoZone;
    const auto& snap = eyesg::g_eyes.snap(ent);
    if (!snap.active || !snap.alive) return botnav::belief::kNoZone;
    const std::uint8_t zi = zone_of_pos(snap.origin.x, snap.origin.y, snap.origin.z);
    if (zi < g_belief.zone_count()) {
        g_last_obs_zone[static_cast<std::size_t>(ent)] = zi;
        return zi;
    }
    const std::uint8_t cached = g_last_obs_zone[static_cast<std::size_t>(ent)];
    return (cached < g_belief.zone_count()) ? cached : botnav::belief::kNoZone;
}

bool point_in_local_smoke(float x, float y, float z, std::int32_t now_ms) {
    for (const auto& sm : g_smokes) {
        if (!sm.active) continue;
        if (now_ms < sm.start_ms || now_ms >= sm.start_ms + sm.duration_ms) continue;
        const float r = sm.radius * 0.85f;
        const float dx = x - sm.x;
        const float dy = y - sm.y;
        const float dz = z - sm.z;
        if (dx * dx + dy * dy + dz * dz <= r * r) return true;
    }
    return false;
}

bool segment_blocked_by_local_smoke(const botnav::eyes::Vec3f& a, const botnav::eyes::Vec3f& b, std::int32_t now_ms) {
    for (const auto& sm : g_smokes) {
        if (!sm.active) continue;
        if (now_ms < sm.start_ms || now_ms >= sm.start_ms + sm.duration_ms) continue;
        const float r = sm.radius * 0.85f;
        const botnav::eyes::Vec3f c{sm.x, sm.y, sm.z};
        if (botnav::eyes::dist_sq_point_segment(c, a, b) <= r * r) return true;
    }
    return false;
}

// Push Corner Clear (gated on bots_push_clear > 0 & teambased):
// Lightweight 4 Hz native C++ center-cone spotting for living human teammates (<= 2 rays/tick worst-case,
// ~20 deg half-angle ADS / ~14 deg hip, <= 1600 u, smoke-checked). Emits normal honest teammate pins
// (has_pin_vel = false) so friendly bots receive the exact same 250..450 ms comms delay + +-40 u blur.
void run_human_center_cone_callouts(std::int32_t now_ms) {
    if (!poll_push_clear_dvar() || !g_belief.teambased()) return;
    constexpr float kMaxRangeSq = 1600.0f * 1600.0f;
    constexpr float kAdsCos = 0.93969262f;   // cos(20 deg)
    constexpr float kHipCos = 0.97029573f;   // cos(14 deg)

    int rays_used = 0;
    for (int h = 0; h < botnav::belief::kMaxEnts && rays_used < 2; ++h) {
        if (!is_human_slot(h) || eyesg::g_remote_or_linked[h]) continue;
        const auto& hs = eyesg::g_eyes.snap(h);
        if (!hs.active || !hs.alive || (hs.team != 1 && hs.team != 2)) continue;

        const float min_cos = (hs.ads_frac >= 0.5f) ? kAdsCos : kHipCos;
        const botnav::eyes::Vec3f fwd = botnav::eyes::angles_to_forward(hs.viewangles);

        // Pick up to 2 best in-cone enemy candidates by center alignment.
        int cand_e[2] = {-1, -1};
        float cand_dot[2] = {-2.0f, -2.0f};
        for (int e = 0; e < botnav::belief::kMaxEnts; ++e) {
            if (e == h) continue;
            const auto& es = eyesg::g_eyes.snap(e);
            if (!es.active || !es.alive || (es.team != 1 && es.team != 2) || es.team == hs.team) continue;
            const botnav::eyes::Vec3f chest{es.origin.x, es.origin.y, es.origin.z + 48.0f};
            if (botnav::eyes::v3_dist_sq(hs.eye, chest) > kMaxRangeSq) continue;
            const float d = botnav::eyes::cone_dot_fwd(chest, hs.eye, fwd);
            if (d < min_cos) continue;
            if (d > cand_dot[0]) {
                cand_e[1] = cand_e[0];
                cand_dot[1] = cand_dot[0];
                cand_e[0] = e;
                cand_dot[0] = d;
            } else if (d > cand_dot[1]) {
                cand_e[1] = e;
                cand_dot[1] = d;
            }
        }

        const float h_eye[3] = {hs.eye.x, hs.eye.y, hs.eye.z};
        for (int k = 0; k < 2 && rays_used < 2; ++k) {
            const int e = cand_e[k];
            if (e < 0) continue;
            const auto& es = eyesg::g_eyes.snap(e);
            const botnav::eyes::Vec3f chest{es.origin.x, es.origin.y, es.origin.z + 48.0f};
            if (segment_blocked_by_local_smoke(hs.eye, chest, now_ms)) continue;
            ++rays_used;
            const float e_chest[3] = {chest.x, chest.y, chest.z};
            if (!trace_sight_line_clear(h_eye, e_chest, now_ms)) continue;
            const std::uint8_t oz = zone_of_pos(es.origin.x, es.origin.y, es.origin.z);
            if (oz >= g_belief.zone_count()) continue;
            const botnav::belief::Vec3f feet{es.origin.x, es.origin.y, es.origin.z};
            const botnav::belief::Vec3f obs_pos{hs.origin.x, hs.origin.y, hs.origin.z};
            (void)g_belief.on_sight_pin(h, e, oz, now_ms, &feet, nullptr, &obs_pos);
        }
    }
}

void push_fail_tuple() {
    Scr_MakeArray();
    Scr_AddInt(0);
    Scr_AddArray();
}

void add_bv3(const botnav::belief::Vec3f& p) {
    const float v[3] = {p.x, p.y, p.z};
    Scr_AddVector(v);
}

const char* cue_kind_name(std::uint8_t k) {
    switch (k) {
        case 0u: return "heard_shot";
        case 1u: return "footstep";
        case 2u: return "radar_uav";
        case 3u: return "teammate_death";
        case 4u: return "damage_dir";
        case 5u: return "heartbeat";
        default: return "cue";
    }
}

void ensure_dir_chain(const std::string& dir) {
    if (dir.empty()) return;
    std::string cur;
    cur.reserve(dir.size());
    for (std::size_t i = 0; i < dir.size(); ++i) {
        char c = dir[i];
        if (c == '/') c = '\\';
        cur.push_back(c);
        if (c == '\\' && cur.size() > 3u) {
            CreateDirectoryA(cur.c_str(), nullptr);
        }
    }
    if (cur.size() > 3u) CreateDirectoryA(cur.c_str(), nullptr);
}

void flush_replay_json(const char* why) {
    if (g_replay_frames.empty() || !safe_name(g_replay_map) || g_replay_sha.size() != 64u || g_replay_Z == 0u) {
        g_replay_frames.clear();
        g_pending_pins.clear();
        g_pending_cues.clear();
        return;
    }

    std::string dir;
    const char* dvar_dir = Dvar_GetString("bots_belief_replay_dir", "");
    if (dvar_dir && dvar_dir[0] != '\0') {
        dir = dvar_dir;
    } else {
        char env_buf[MAX_PATH] = {};
        const DWORD n = GetEnvironmentVariableA("BOTS_BELIEF_REPLAY_DIR", env_buf, MAX_PATH);
        if (n > 0u && n < MAX_PATH) dir.assign(env_buf, n);
    }
    if (dir.empty()) {
        g_replay_frames.clear();
        g_pending_pins.clear();
        g_pending_cues.clear();
        return;
    }
    for (char& c : dir) {
        if (c == '/') c = '\\';
    }
    while (!dir.empty() && dir.back() == '\\') dir.pop_back();
    ensure_dir_chain(dir);

    auto make_path = [&](const std::string& base_dir) {
        char fn[160];
        std::snprintf(fn, sizeof(fn), "%s-live-%u-r%u.belief.json",
                      g_replay_map.c_str(),
                      static_cast<unsigned>(GetCurrentProcessId()),
                      static_cast<unsigned>(g_replay_seq));
        if (base_dir.empty()) return std::string(fn);
        if (base_dir.back() == '\\' || base_dir.back() == '/') return base_dir + fn;
        return base_dir + "\\" + fn;
    };

    ++g_replay_seq;
    std::string path = make_path(dir);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        out_fmt("belief replay FAILED to open [%s] why %s", path.c_str(), why ? why : "-");
        g_replay_frames.clear();
        g_pending_pins.clear();
        g_pending_cues.clear();
        return;
    }

    auto fmt_f = [](float v, int prec) -> std::string {
        if (!std::isfinite(v) || v < 0.0f) v = 0.0f;
        char b[32];
        std::snprintf(b, sizeof(b), prec == 1 ? "%.1f" : (prec == 3 ? "%.3f" : "%.4f"), static_cast<double>(v));
        return std::string(b);
    };
    auto fmt_coord = [](float v) -> std::string {
        if (!std::isfinite(v)) v = 0.0f;
        char b[32];
        std::snprintf(b, sizeof(b), "%.1f", static_cast<double>(v));
        return std::string(b);
    };
    auto fmt_cos = [](float v) -> std::string {
        if (!std::isfinite(v)) v = 0.5f;
        if (v < -1.0f) v = -1.0f;
        if (v > 1.0f) v = 1.0f;
        char b[32];
        std::snprintf(b, sizeof(b), "%.3f", static_cast<double>(v));
        return std::string(b);
    };

    out << "{\"schema\":\"btz-belief-replay-v1\""
        << ",\"map\":\"" << g_replay_map << "\""
        << ",\"btz_sha256\":\"" << g_replay_sha << "\""
        << ",\"Z\":" << g_replay_Z
        << ",\"step_ms\":" << kStepCadenceMs
        << ",\"teambased\":" << (g_replay_teambased ? "true" : "false")
        << ",\"title\":\"Live IW5 " << g_replay_map << " (pid " << static_cast<unsigned>(GetCurrentProcessId())
        << ", " << (why ? why : "run") << ")\""
        << ",\"summary\":{\"frames\":" << g_replay_frames.size()
        << ",\"ctx\":" << g_replay_ctx << ",\"motion\":" << (g_belief.motion() ? 1 : 0) << "}"
        << ",\"frames\":[";

    for (std::size_t fi = 0; fi < g_replay_frames.size(); ++fi) {
        const auto& fr = g_replay_frames[fi];
        if (fi > 0u) out << ",";
        out << "{\"t_ms\":" << fr.t_ms << ",\"ctx\":" << fr.ctx << ",\"E\":[";
        for (std::size_t z = 0; z < fr.E.size(); ++z) {
            if (z > 0u) out << ",";
            out << fmt_f(fr.E[z], 4);
        }
        out << "],\"E_vis\":[";
        for (std::size_t z = 0; z < fr.E_vis.size(); ++z) {
            if (z > 0u) out << ",";
            out << fmt_f(fr.E_vis[z], 4);
        }
        out << "],\"killbox\":[";
        for (std::size_t z = 0; z < fr.death_heat.size(); ++z) {
            if (z > 0u) out << ",";
            out << fmt_f(fr.death_heat[z], 4);
        }
        out << "],\"death_heat\":[";
        for (std::size_t z = 0; z < fr.death_heat.size(); ++z) {
            if (z > 0u) out << ",";
            out << fmt_f(fr.death_heat[z], 4);
        }
        out << "],\"living_enemies\":" << fr.living_enemies
            << ",\"evis_floor\":" << fmt_f(fr.evis_floor, 4);

        if (!fr.observers.empty()) {
            out << ",\"observers\":[";
            for (std::size_t i = 0; i < fr.observers.size(); ++i) {
                const auto& ob = fr.observers[i];
                if (i > 0u) out << ",";
                out << "{\"ent\":" << ob.ent << ",\"zone\":" << static_cast<unsigned>(ob.zone)
                    << ",\"yaw_deg\":" << fmt_coord(ob.yaw_deg)
                    << ",\"fov_cos\":" << fmt_cos(ob.fov_cos)
                    << ",\"pos\":[" << fmt_coord(ob.pos[0]) << "," << fmt_coord(ob.pos[1]) << "," << fmt_coord(ob.pos[2]) << "]}";
            }
            out << "]";
        }
        if (!fr.pins.empty()) {
            out << ",\"pins\":[";
            for (std::size_t i = 0; i < fr.pins.size(); ++i) {
                const auto& pn = fr.pins[i];
                if (i > 0u) out << ",";
                out << "{\"ent\":" << pn.ent << ",\"zone\":" << static_cast<unsigned>(pn.zone)
                    << ",\"pos\":[" << fmt_coord(pn.pos[0]) << "," << fmt_coord(pn.pos[1]) << "," << fmt_coord(pn.pos[2]) << "]}";
            }
            out << "]";
        }
        if (!fr.cues.empty()) {
            out << ",\"cues\":[";
            for (std::size_t i = 0; i < fr.cues.size(); ++i) {
                const auto& cu = fr.cues[i];
                if (i > 0u) out << ",";
                out << "{\"kind\":\"" << cue_kind_name(cu.kind) << "\",\"zone\":" << static_cast<unsigned>(cu.zone)
                    << ",\"strength\":" << fmt_f(cu.strength, 3);
                if (cu.ent >= 0) out << ",\"ent\":" << cu.ent;
                out << ",\"pos\":[" << fmt_coord(cu.pos[0]) << "," << fmt_coord(cu.pos[1]) << "," << fmt_coord(cu.pos[2]) << "]}";
            }
            out << "]";
        }
        if (!fr.truth.empty()) {
            out << ",\"true_enemies\":[";
            for (std::size_t i = 0; i < fr.truth.size(); ++i) {
                const auto& tr = fr.truth[i];
                if (i > 0u) out << ",";
                out << "{\"ent\":" << tr.ent << ",\"zone\":" << static_cast<unsigned>(tr.zone)
                    << ",\"alive\":true,\"pos\":[" << fmt_coord(tr.pos[0]) << "," << fmt_coord(tr.pos[1]) << "," << fmt_coord(tr.pos[2]) << "]}";
            }
            out << "]";
        }
        if (fr.preaim_oz >= 0 && fr.preaim_tz >= 0) {
            out << ",\"preaim_best\":{\"observer_zone\":" << fr.preaim_oz
                << ",\"target_zone\":" << fr.preaim_tz
                << ",\"score\":" << fmt_f(fr.preaim_sc, 3) << "}";
        }
        if (fr.nade_z >= 0) {
            out << ",\"grenade_best\":{\"zone\":" << fr.nade_z
                << ",\"score\":" << fmt_f(fr.nade_sc, 3)
                << ",\"pass\":" << (fr.nade_pass ? "true" : "false") << "}";
        }
        if (fr.streak_z >= 0) {
            out << ",\"airstrike_best\":{\"zone\":" << fr.streak_z
                << ",\"score\":" << fmt_f(fr.streak_sc, 3)
                << ",\"pass\":" << (fr.streak_pass ? "true" : "false") << "}";
        }
        out << "}";
    }
    out << "]}\n";
    const std::streamoff written = static_cast<std::streamoff>(out.tellp());
    out.close();

    out_fmt("belief replay saved [%s] frames %zu bytes %lld why %s",
            path.c_str(), g_replay_frames.size(),
            static_cast<long long>(written > 0 ? written : 0),
            why ? why : "-");
    g_replay_frames.clear();
    g_pending_pins.clear();
    g_pending_cues.clear();
}

void capture_replay_frame(std::int32_t now_ms) {
    if (!g_belief.loaded() || btzg::g_btz_sha256.size() != 64u) return;
    if (g_replay_frames.size() >= kMaxReplayFrames) return;

    const int nctx = g_belief.context_count();
    int ctx = poll_replay_ctx_override();
    if (ctx < 0 || ctx >= nctx) {
        if (g_replay_ctx >= 0 && g_replay_ctx < nctx) {
            ctx = g_replay_ctx;
        } else if (g_belief.teambased()) {
            // Default to allies (1) if allies has an active bot, else axis (0).
            ctx = 1;
            bool has_allies = false;
            for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
                const auto& s = eyesg::g_eyes.snap(i);
                if (s.active && s.alive && s.team == botnav::belief::kTeamAllies &&
                    g_last_eyes_tick_ms[static_cast<std::size_t>(i)] >= 0 &&
                    (now_ms - g_last_eyes_tick_ms[static_cast<std::size_t>(i)]) <= kObsEyesFreshMs) {
                    has_allies = true;
                    break;
                }
            }
            if (!has_allies) ctx = 0;
        } else {
            ctx = 0;
            for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
                const auto& s = eyesg::g_eyes.snap(i);
                if (s.active && s.alive &&
                    g_last_eyes_tick_ms[static_cast<std::size_t>(i)] >= 0 &&
                    (now_ms - g_last_eyes_tick_ms[static_cast<std::size_t>(i)]) <= kObsEyesFreshMs) {
                    ctx = i;
                    break;
                }
            }
        }
    }
    if (ctx < 0 || ctx >= nctx) return;

    const std::uint32_t Z = g_belief.zone_count();
    const float* earr = g_belief.expected_array(ctx);
    const float* evarr = g_belief.exposure_array(ctx, now_ms);
    const float* darr = g_belief.killbox_array(ctx);
    if (!earr || !evarr || !darr) return;

    if (g_replay_frames.empty()) {
        g_replay_map = g_map;
        g_replay_sha = btzg::g_btz_sha256;
        g_replay_Z = Z;
        g_replay_teambased = g_belief.teambased();
        g_replay_ctx = ctx;
    }

    ReplayFrame fr{};
    fr.t_ms = now_ms;
    fr.ctx = ctx;
    fr.E.assign(earr, earr + Z);
    fr.E_vis.assign(evarr, evarr + Z);
    fr.death_heat.assign(darr, darr + Z);
    fr.living_enemies = g_belief.living_enemies_for_context(ctx);
    fr.evis_floor = botnav::belief::exposure_noise_floor(fr.living_enemies);

    int rep_bot = -1;
    std::uint8_t rep_zone = botnav::belief::kNoZone;
    for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
        const auto& s = eyesg::g_eyes.snap(i);
        if (!s.active || !s.alive) continue;
        const int ictx = g_belief.context_for_ent(i);
        if (ictx == ctx) {
            const bool fresh_bot = (g_last_eyes_tick_ms[static_cast<std::size_t>(i)] >= 0) &&
                                   ((now_ms - g_last_eyes_tick_ms[static_cast<std::size_t>(i)]) <= kObsEyesFreshMs);
            if (!fresh_bot) continue;
            const std::uint8_t oz = observer_zone_of_ent(i);
            if (oz < Z) {
                ReplayObs ob{};
                ob.ent = i;
                ob.zone = oz;
                ob.yaw_deg = s.viewangles.y;
                ob.fov_cos = g_bot_fov_cos[static_cast<std::size_t>(i)];
                ob.pos[0] = s.origin.x; ob.pos[1] = s.origin.y; ob.pos[2] = s.origin.z;
                fr.observers.push_back(ob);
                if (rep_bot < 0) { rep_bot = i; rep_zone = oz; }
            }
        } else if (ictx >= 0 && s.team != botnav::belief::kTeamSpectator) {
            // Replay-only ground truth overlay (NEVER passed into BeliefEngine!).
            const std::uint8_t tz = zone_of_pos(s.origin.x, s.origin.y, s.origin.z);
            if (tz < Z) {
                ReplayTruth tr{};
                tr.ent = i;
                tr.zone = tz;
                tr.pos[0] = s.origin.x; tr.pos[1] = s.origin.y; tr.pos[2] = s.origin.z;
                fr.truth.push_back(tr);
            }
        }
    }

    fr.pins = std::move(g_pending_pins);
    fr.cues = std::move(g_pending_cues);
    g_pending_pins.clear();
    g_pending_cues.clear();

    if (rep_bot >= 0 && rep_zone < Z) {
        const auto pq = g_belief.query_preaim(rep_bot, rep_zone);
        if (pq.ok) {
            fr.preaim_oz = static_cast<int>(rep_zone);
            fr.preaim_tz = static_cast<int>(pq.zone_id);
            fr.preaim_sc = pq.threat_score;
        }
        const auto gq = g_belief.query_grenade(rep_bot, botnav::belief::kNoZone,
                                               botnav::belief::kDefaultBlastRadius, 0.0f, 1e9f);
        if (gq.zone_id < Z) {
            fr.nade_z = static_cast<int>(gq.zone_id);
            fr.nade_sc = gq.expected_in_blast;
            fr.nade_pass = gq.ok;
        }
    }
    const auto aq = g_belief.query_airstrike_ctx(ctx, botnav::belief::kDefaultStrikeRadius);
    if (aq.zone_id < Z) {
        fr.streak_z = static_cast<int>(aq.zone_id);
        fr.streak_sc = aq.expected_exposed;
        fr.streak_pass = aq.ok;
    }

    g_replay_frames.push_back(std::move(fr));
}

}  // namespace beliefg

void emit_belief_summary(const char* why) {
    using namespace beliefg;
    const auto& st = g_belief.stats();
    out_fmt("belief summary why %s enabled %d loaded %d zones %u ctx %d teambased %d "
            "steps %llu pins %llu cues %llu deaths %llu respawns %llu clears %llu "
            "queries %llu us_total %lld us_worst %lld",
            why ? why : "-",
            g_enabled ? 1 : 0,
            g_belief.loaded() ? 1 : 0,
            st.zone_count,
            st.active_contexts,
            st.teambased ? 1 : 0,
            static_cast<unsigned long long>(st.steps),
            static_cast<unsigned long long>(st.pins),
            static_cast<unsigned long long>(st.cues),
            static_cast<unsigned long long>(st.deaths),
            static_cast<unsigned long long>(st.respawns),
            static_cast<unsigned long long>(st.clears_applied),
            static_cast<unsigned long long>(g_queries),
            static_cast<long long>(g_us_total),
            static_cast<long long>(g_us_worst));
    // Since the map loaded. The h/n/g counts are body steps that hold, near or glance.
    const auto u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    const auto& h = g_hear_c;
    out_fmt("hear look summary why %s on %d noted %llu weaker %llu cleared %llu cues_could %llu "
            "could h %llu n %llu g %llu busy target %llu tail %llu look %llu "
            "cues_sent %llu sent h %llu n %llu g %llu wall %llu",
            why ? why : "-", g_hear_look_on ? 1 : 0, u(h.noted), u(h.weaker), u(h.cleared), u(h.cues_could),
            u(h.could[1]), u(h.could[2]), u(h.could[3]), u(h.busy_target), u(h.busy_tail), u(h.busy_look),
            u(h.cues_sent), u(h.sent[1]), u(h.sent[2]), u(h.sent[3]), u(h.wall));
    out_fmt("hear_close summary why %s on %d could_g %llu could_t %llu glances %llu turns %llu "
            "sent_g %llu sent_t %llu wall %llu",
            why ? why : "-", g_hear_close_on ? 1 : 0, u(h.close_could_glance), u(h.close_could_turn),
            u(h.close_glances), u(h.close_turns), u(h.close_sent_glance), u(h.close_sent_turn), u(h.close_wall));
    // us and worst: the whole shot handler, with the weapon lookup and the traces.
    const auto& m = g_miss_c;
    out_fmt("near_miss summary why %s on %d shots %llu near_misses %llu held %llu capped %llu walled %llu "
            "cues %llu traces %llu looks %llu sent_h %llu sent_n %llu sent_g %llu busy_target %llu busy_tail %llu "
            "busy_look %llu wall %llu us %lld worst %lld",
            why ? why : "-", g_near_miss_on ? 1 : 0, u(m.shots), u(m.near_misses), u(m.held), u(m.capped),
            u(m.walled), u(m.cues), u(m.traces), u(m.looks), u(m.sent[1]), u(m.sent[2]), u(m.sent[3]),
            u(m.busy_target), u(m.busy_tail), u(m.busy_look), u(m.wall), g_miss_us, g_miss_worst);
    out_fmt("belief motion summary why %s on %d", why ? why : "-", g_belief.motion() ? 1 : 0);
}

void emit_attrition_carryover_log(const char* phase, const std::string& mapname) {
    using namespace beliefg;
    if (!g_belief.loaded() || !g_belief.teambased()) return;
    const std::uint32_t Z = g_belief.zone_count();
    unsigned nz[2] = {0u, 0u};
    float mx[2] = {0.0f, 0.0f};
    for (int ctx = 0; ctx < 2; ++ctx) {
        for (std::uint32_t z = 0u; z < Z; ++z) {
            const float a = g_belief.attrition_at(ctx, static_cast<std::uint8_t>(z));
            if (a > 0.001f) {
                ++nz[ctx];
                if (a > mx[ctx]) mx[ctx] = a;
            }
        }
    }
    out_fmt("belief attrition_carryover: %s map %s c0 %u/%.2f c1 %u/%.2f",
            phase ? phase : "-", mapname.empty() ? "-" : mapname.c_str(),
            nz[0], static_cast<double>(mx[0]), nz[1], static_cast<double>(mx[1]));
}

void trace_belief_on_map_init(const std::string& mapname) {
    using namespace beliefg;
    flush_replay_json("map-init");
    if (g_belief.loaded() || g_queries > 0u) emit_belief_summary("map-init");

    // In live IW5 S&D map_restart(1), trace_belief_on_game_shutdown(0) -> on_round()
    // is immediately followed by trace_belief_on_map_init(same_map). Skip on_shutdown() in that exact
    // same-map round-restart path so corridor_attrition_ & prev_spawn_centroid_ survive into Round 2's
    // seed_round_spawn_prior(); real map changes or free_scripts != 0 still wipe cleanly via on_shutdown()!
    const bool keep_round_att = g_round_restart_pending && !g_map.empty() && g_map == mapname;
    g_round_restart_pending = false;
    g_log_post_prior_att = false;
    if (!keep_round_att) {
        g_belief.on_shutdown();
    }
    reset_all_slot_caches();
    g_map = mapname;
    g_sync_flags = 0u;
    g_queries = 0u;
    g_cue_ops = 0u;
    g_hear_c = bothear::Counters{};
    g_miss_c = botmiss::Counters{};
    g_miss_us = 0;
    g_miss_worst = 0;
    g_us_total = 0;
    g_us_worst = 0;
    g_replay_ctx = -1;
    g_enabled = poll_enabled_dvar();

    if (!btzg::g_btz.loaded()) {
        out_fmt("belief %s: idle (no paired .btz loaded) enabled %d", mapname.c_str(), g_enabled ? 1 : 0);
        return;
    }
    const botbtc1::Btc1Store* btc1_ptr = btc1g::g_btc1.loaded() ? &btc1g::g_btc1 : nullptr;
    if (g_belief.on_map_init(&btzg::g_btz, true, btc1_ptr)) {
        g_belief.set_motion(true);
        g_belief.set_tact_vantages(true);
        out_fmt("belief %s: ready zones %u btz_sha %.12s enabled %d vantages %zu",
                mapname.c_str(), g_belief.zone_count(),
                btzg::g_btz_sha256.empty() ? "-" : btzg::g_btz_sha256.c_str(),
                g_enabled ? 1 : 0,
                btc1_ptr ? btc1_ptr->vantages().size() : 0u);
        if (keep_round_att) {
            emit_attrition_carryover_log("restored", mapname);
            g_log_post_prior_att = true;
        }
    } else {
        out_fmt("belief %s: REFUSED (BeliefEngine::on_map_init failed)", mapname.c_str());
    }
}

void trace_belief_on_round(int /*kind*/) {
    using namespace beliefg;
    flush_replay_json("round");
    reset_all_slot_caches();
    g_belief.on_round();
}

void trace_belief_on_player_reset(unsigned int client_num) {
    using namespace beliefg;
    if (client_num < static_cast<unsigned int>(botnav::belief::kMaxEnts)) {
        const int ent = static_cast<int>(client_num);
        reset_slot_cache(ent);
        g_belief.on_player_disconnect(ent);
    }
}

void trace_belief_on_game_shutdown(int free_scripts) {
    using namespace beliefg;
    if (free_scripts == 0) {
        flush_replay_json("round-restart");
        emit_belief_summary("round-restart");
        emit_attrition_carryover_log("saved", g_map);
        reset_all_slot_caches();
        g_round_restart_pending = true;
        g_log_post_prior_att = false;
        g_belief.on_round();
    } else {
        g_round_restart_pending = false;
        g_log_post_prior_att = false;
        flush_replay_json("game-shutdown");
        emit_belief_summary("game-shutdown");
        g_belief.on_shutdown();
        reset_all_slot_caches();
    }
}

void trace_belief_on_shutdown() {
    using namespace beliefg;
    g_round_restart_pending = false;
    g_log_post_prior_att = false;
    flush_replay_json("plugin-shutdown");
    if (g_belief.loaded() || g_belief.stats().steps > 0u || g_queries > 0u) {
        emit_belief_summary("plugin-shutdown");
    }
    g_belief.on_shutdown();
    reset_all_slot_caches();
}

// --------------------------------------------------------------- Automatic Eyes -> Belief Feeds
void trace_belief_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags) {
    using namespace beliefg;
    g_sync_flags = sync_flags;
    const bool want = poll_enabled_dvar();
    g_enabled = want;
    g_belief.set_motion(true);  // Permanent core ON
    g_belief.set_tact_vantages(true);  // Permanent core ON
    if (!g_enabled || !btzg::g_btz.loaded() || !polyg::pg_loaded) return;

    const bool teambased = (sync_flags & botnav::eyes::kSyncTeamBased) != 0u;
    if (!g_belief.loaded()) {
        if (!g_belief.on_map_init(&btzg::g_btz, teambased)) return;
        reset_all_slot_caches();
    } else if (g_belief.teambased() != teambased) {
        g_belief.set_teambased(teambased);
        reset_all_slot_caches();
    }

    const long long t0 = micros();

    // 1. Update public scoreboard roster ONLY (active, team, alive -- NEVER enemy position or zone!).
    for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
        const auto& snap = eyesg::g_eyes.snap(i);
        g_belief.set_slot_roster(i, snap.team, snap.active, snap.alive, now_ms);
    }

    // 2. Step at 4 Hz (250 ms) while prematch_done && !game_ended.
    const bool prematch_done = (sync_flags & botnav::eyes::kSyncPrematchDone) != 0u;
    const bool game_ended = (sync_flags & botnav::eyes::kSyncGameEnded) != 0u;
    if (g_log_post_prior_att && prematch_done && !game_ended) {
        g_log_post_prior_att = false;
        emit_attrition_carryover_log("active", g_map);
    }
    if constexpr (botnav::hal::GameTraits::kMaxClients > 18) {
        if (prematch_done && !game_ended && (g_last_slice_ms < 0 || now_ms != g_last_slice_ms)) {
            if (g_last_slice_ms < 0 || now_ms < g_last_slice_ms) g_step_phase = 0;
            const int phase = g_step_phase;
            g_step_phase = (g_step_phase + 1) % kStaggerPhases;
            g_last_slice_ms = now_ms;

            // Phase-filtered observer projection (Spec 3 Pillar A.2):
            // Team mode projects only the active team on its phase (0=Axis, 2=Allies);
            // FFA projects only the ~12-13 contexts matching (i % 5 == phase).
            const bool active_phase = !teambased || (phase == 0) || (phase == (kStaggerPhases / 2));
            if (active_phase) {
                const int target_ctx = teambased ? ((phase == 0) ? 0 : 1) : -1;
                for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
                    if (teambased) {
                        if (g_belief.context_for_ent(i) != target_ctx) continue;
                    } else {
                        if ((i % kStaggerPhases) != phase) continue;
                    }
                    const auto& snap = eyesg::g_eyes.snap(i);
                    const auto idx = static_cast<std::size_t>(i);
                    const bool fresh_bot = snap.active && snap.alive &&
                                           (g_last_eyes_tick_ms[idx] >= 0) &&
                                           (now_ms >= g_last_eyes_tick_ms[idx]) &&
                                           ((now_ms - g_last_eyes_tick_ms[idx]) <= kObsEyesFreshMs);
                    if (fresh_bot) {
                        const std::uint8_t oz = observer_zone_of_ent(i);
                        if (oz < g_belief.zone_count()) {
                            const bool in_smk = point_in_local_smoke(snap.eye.x, snap.eye.y, snap.eye.z, now_ms);
                            g_belief.set_observer(i, oz, snap.viewangles.y, g_bot_fov_cos[idx],
                                                  in_smk, true, g_bot_flashed[idx], g_bot_thermal[idx]);
                            continue;
                        }
                    }
                    g_belief.set_observer(i, botnav::belief::kNoZone, 0.0f, 0.35f, false, false, false, false);
                }
                g_belief.step_slice(now_ms, phase, kStaggerPhases, nullptr, nullptr);
            }
            if (phase == 0) {
                run_human_center_cone_callouts(now_ms);
                g_last_step_ms = now_ms;
                if (poll_replay_dvar()) {
                    capture_replay_frame(now_ms);
                }
            }
        }
    } else if (prematch_done && !game_ended &&
               (g_last_step_ms < 0 || now_ms < g_last_step_ms || (now_ms - g_last_step_ms) >= kStepCadenceMs)) {
        // Feed ONLY living observers that actively ticked eyes_tick_v2 recently:
        // non-pinning humans & remote-seat bots are set alive=false so they never act as anti-radar.
        for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
            const auto& snap = eyesg::g_eyes.snap(i);
            const auto idx = static_cast<std::size_t>(i);
            const bool fresh_bot = snap.active && snap.alive &&
                                   (g_last_eyes_tick_ms[idx] >= 0) &&
                                   (now_ms >= g_last_eyes_tick_ms[idx]) &&
                                   ((now_ms - g_last_eyes_tick_ms[idx]) <= kObsEyesFreshMs);
            if (fresh_bot) {
                const std::uint8_t oz = observer_zone_of_ent(i);
                if (oz < g_belief.zone_count()) {
                    const bool in_smk = point_in_local_smoke(snap.eye.x, snap.eye.y, snap.eye.z, now_ms);
                    g_belief.set_observer(i, oz, snap.viewangles.y, g_bot_fov_cos[idx],
                                          in_smk, true, g_bot_flashed[idx], g_bot_thermal[idx]);
                    continue;
                }
            }
            g_belief.set_observer(i, botnav::belief::kNoZone, 0.0f, 0.35f, false, false, false, false);
        }

        // Internal smoke plumes are already synced via ev_smoke_v1 (zero pollution of Eyes stats).
        g_belief.step(now_ms, nullptr, nullptr);
        // Push Corner Clear: 4 Hz native center-cone sight callout for living human teammates.
        run_human_center_cone_callouts(now_ms);
        g_last_step_ms = now_ms;

        if (poll_replay_dvar()) {
            capture_replay_frame(now_ms);
        }
    }

    const long long us = micros() - t0;
    g_us_total += us;
    if (us > g_us_worst) g_us_worst = us;
    frame_cost_add(us);
}

void trace_belief_on_eyes_tick(int bot_ent, float fov_cos, std::uint32_t tick_flags,
                               std::int32_t now_ms, const botnav::eyes::TickResult& res) {
    using namespace beliefg;
    if (bot_ent < 0 || bot_ent >= botnav::belief::kMaxEnts) return;
    const auto idx = static_cast<std::size_t>(bot_ent);
    g_last_eyes_tick_ms[idx] = now_ms;
    g_bot_fov_cos[idx] = std::isfinite(fov_cos) ? fov_cos : 0.5f;
    g_bot_flashed[idx] = (tick_flags & botnav::eyes::kTickFlashed) != 0u;
    g_bot_thermal[idx] = (tick_flags & botnav::eyes::kTickThermalOk) != 0u;

    if (!ready_for_ops() || !res.ok) return;

    // Cache calling bot's own observer zone while alive on ground.
    (void)observer_zone_of_ent(bot_ent);

    // Forward ONLY admitted visible contacts (using admitted last_seen_pos).
    const bool record_replay = poll_replay_dvar();
    const int bot_ctx = g_belief.context_for_ent(bot_ent);
    const auto& obs_snap = eyesg::g_eyes.snap(bot_ent);
    const botnav::belief::Vec3f obs_pos{obs_snap.origin.x, obs_snap.origin.y, obs_snap.origin.z};
    const botnav::belief::Vec3f* obs_pos_ptr = obs_snap.active ? &obs_pos : nullptr;
    for (int k = 0; k < res.count; ++k) {
        const auto& c = res.contacts[k];
        if ((c.vis_flags & botnav::eyes::kVisVisible) == 0u) continue;
        // Do not broadcast team Belief pins in FFA
        // during kVisOrientOnly before full notice floor_ms completes (kVisFireReady).
        if ((c.vis_flags & botnav::eyes::kVisOrientOnly) != 0u &&
            (c.vis_flags & botnav::eyes::kVisFireReady) == 0u) {
            continue;
        }
        const std::uint8_t oz = zone_of_pos(c.last_seen_pos.x, c.last_seen_pos.y, c.last_seen_pos.z);
        if (oz >= g_belief.zone_count()) continue;
        // The seen feet position, for live cover. Without it, the brain would use the
        // zone's centre, which can be hundreds of units away. Also forward frozen velocity (own eyes only).
        const botnav::belief::Vec3f feet{c.last_seen_pos.x, c.last_seen_pos.y, c.last_seen_pos.z};
        const botnav::belief::Vec3f vel{c.last_seen_vel.x, c.last_seen_vel.y, c.last_seen_vel.z};
        if (g_belief.on_sight_pin(bot_ent, c.entnum, oz, now_ms, &feet, &vel, obs_pos_ptr) && record_replay &&
            g_pending_pins.size() < kMaxPendingEvents &&
            (g_replay_ctx < 0 || bot_ctx == g_replay_ctx)) {
            ReplayPin pn{};
            pn.ent = c.entnum;
            pn.zone = oz;
            pn.pos[0] = c.last_seen_pos.x; pn.pos[1] = c.last_seen_pos.y; pn.pos[2] = c.last_seen_pos.z;
            g_pending_pins.push_back(pn);
        }
    }
}

void trace_belief_on_spawn(int ent, std::int32_t now_ms) {
    using namespace beliefg;
    reset_slot_cache(ent);
    if (!ready_for_ops()) return;
    g_belief.on_respawn(ent, now_ms);
}

void trace_belief_on_damage(int victim, std::int32_t now_ms) {
    using namespace beliefg;
    if (!ready_for_ops() || victim < 0 || victim >= botnav::belief::kMaxEnts) return;
    g_belief.on_damage_taken(victim, now_ms);
}

void trace_belief_on_death(int victim, int attacker, std::int32_t now_ms) {
    using namespace beliefg;
    std::uint8_t death_zone = botnav::belief::kNoZone;
    if (ready_for_ops() && victim >= 0 && victim < botnav::belief::kMaxEnts) {
        const auto& vs = eyesg::g_eyes.snap(victim);
        if (vs.active) {
            death_zone = zone_of_pos(vs.origin.x, vs.origin.y, vs.origin.z);
            // Push Corner Clear: human death skull enters the fallen human's team ThreatCueRing
            // so nearby friendly bots swing & clear the corner to trade their teammate!
            if (poll_push_clear_dvar() && g_belief.teambased() && is_human_slot(victim) &&
                death_zone < g_belief.zone_count()) {
                const botnav::belief::Vec3f dpos{vs.origin.x, vs.origin.y, vs.origin.z};
                (void)g_belief.record_threat_cue(victim, botpush::RingCueKind::kBuddyDeath, dpos,
                                                 death_zone, now_ms, 0.75f, -1);
            }
        }
        g_belief.on_death(victim, death_zone, attacker, now_ms);
    }
    reset_slot_cache(victim);
}

void trace_belief_on_smoke(const botnav::eyes::Vec3f& origin, std::int32_t start_ms, float radius,
                           std::int32_t duration_ms) {
    using namespace beliefg;
    if (!std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z) || !(radius > 0.0f)) return;
    if (duration_ms <= 0) duration_ms = botnav::belief::kDefaultSmokeDurationMs;
    int slot = -1;
    std::int32_t earliest_end = 0x7FFFFFFF;
    int earliest_i = 0;
    for (int i = 0; i < botnav::belief::kMaxSmokes; ++i) {
        const auto idx = static_cast<std::size_t>(i);
        const auto& sm = g_smokes[idx];
        const std::int32_t sm_end = sm.start_ms + sm.duration_ms;
        if (!sm.active || start_ms >= sm_end || start_ms + 5000 < sm.start_ms) { slot = i; break; }
        if (sm_end < earliest_end) { earliest_end = sm_end; earliest_i = i; }
    }
    if (slot < 0) slot = earliest_i;
    g_smokes[static_cast<std::size_t>(slot)] = LocalSmoke{
        true, origin.x, origin.y, origin.z, radius, start_ms, duration_ms
    };
    g_belief.add_smoke(botnav::belief::Vec3f{origin.x, origin.y, origin.z},
                       radius, start_ms, duration_ms);
}

// Native gunshot audio Belief feeder.
// Replaces deleted legacy _bot_senses.gsc belief_cue(0) with an honest, zero-leak C++ feeder:
//   - Excludes silenced weapons, melee/knives, grenades, riotshield, items, and remote-linked seats.
//   - Always passes subj = -1 (NEVER leaks shooter entnum on audio cues).
//   - Only fires when a living opposing bot (active eyes_tick_v2) is within hearing range
//     (2200 u standard, 2860 u loud sniper/LMG/shotgun/launcher); emits ONCE per opposing team
//     context in teambased modes, or once per hearing bot in FFA; 350 ms per-shooter throttle.
// Each bot's own reaction time, from its eyes tick. Difficulty already scales it.
void trace_near_miss_set_react(int bot_ent, std::int32_t react_ms) {
    if (bot_ent >= 0 && bot_ent < botmiss::kMaxBots) beliefg::g_miss_react_ms[bot_ent] = react_ms;
}

// One bullet was fired (near-miss check): did it just miss a bot? Unlike the belief cue below, silenced
// shots count and the 350 ms limit does not apply, because the header has its own. Player and bot shots both
// count. Without belief there is no reliable team mode, so nothing is counted.
void near_miss_shot(int shooter, std::int32_t now_ms) {
    using namespace beliefg;
    if (bodyg::read_dvar_int("bots_senses", 1) == 0) return;
    const int nearmiss_range = bodyg::read_dvar_int("bots_senses_nearmiss", 250);
    if (nearmiss_range <= 0) return;
    const int gunfire_range = bodyg::read_dvar_int("bots_senses_gunfire", 2200);
    g_miss.set_miss_radius_u(static_cast<float>(nearmiss_range));
    const auto& sh = eyesg::g_eyes.snap(shooter);
    if (!sh.active || !sh.alive || eyesg::g_remote_or_linked[shooter] || (sh.weapon_id & 0xFFu) == 0u) return;
    const bool is_alt = (sh.weap_flags & 0x8000u) != 0u;
    const auto opt = weapoptics::resolve_live(0u, sh.weapon_id, is_alt, &eyesg::g_seh_faults);
    if (opt.weap_name[0] == '\0' || opt.weap_type != 1) return;  // bullets only
    botmiss::Shot s{};
    s.shooter = shooter;
    s.team = sh.team;
    s.teambased = g_belief.teambased();
    s.eye = botmiss::V3{sh.eye.x, sh.eye.y, sh.eye.z};
    s.dir = botmiss::forward_of(sh.viewangles.x, sh.viewangles.y);
    s.hear_u = botmiss::whiz_range(opt.is_silenced,
                                   opt.weap_class == 1 || opt.weap_class == 2 || opt.weap_class == 4,
                                   static_cast<float>(gunfire_range));
    s.now_ms = now_ms;
    [](auto& shot, bool sil) {
        if constexpr (requires { shot.silenced; }) shot.silenced = sil;
    }(s, opt.is_silenced);
    std::array<botmiss::Ear, static_cast<std::size_t>(botmiss::kMaxBots)> ears{};
    for (int i = 0; i < botmiss::kMaxBots; ++i) {
        const auto& p = eyesg::g_eyes.snap(i);
        auto& e = ears[static_cast<std::size_t>(i)];
        const std::int32_t tick = g_last_eyes_tick_ms[static_cast<std::size_t>(i)];
        e.listens = p.active && p.alive && !eyesg::g_remote_or_linked[i] && tick >= 0 && now_ms >= tick &&
                    now_ms - tick <= kMissEarFreshMs;
        e.team = p.team;
        e.origin = botmiss::V3{p.origin.x, p.origin.y, p.origin.z};
        if (g_miss_react_ms[i] > 0) e.react_ms = g_miss_react_ms[i];
        bool sheet_on = false;
        const botskill::BotSkillProfile prof = trace_brain_skill_profile(i, &sheet_on);
        [](auto& ear, float gs, bool on, bool unfair) {
            if constexpr (requires { ear.game_sense; ear.skill_sheet_on; ear.unfair_override; }) {
                ear.game_sense = gs;
                ear.skill_sheet_on = on;
                ear.unfair_override = unfair;
            }
        }(e, prof.game_sense, sheet_on, prof.unfair_override);
    }
    (void)g_miss.on_shot(g_near_miss_on, s, ears,
                         [](const botmiss::V3& a, const botmiss::V3& b) {
                             const float fa[3] = {a.x, a.y, a.z};
                             const float fb[3] = {b.x, b.y, b.z};
                             return trace_shot_line_clear(fa, fb);
                         },
                         g_miss_c);
}

void trace_near_miss_on_fire(int shooter, std::int32_t now_ms) {
    if (shooter < 0 || shooter >= botmiss::kMaxBots || !beliefg::ready_for_ops()) return;
    const long long t0 = micros();
    near_miss_shot(shooter, now_ms);
    const long long us = micros() - t0;
    frame_cost_add(us);
    beliefg::g_miss_us += us;
    if (us > beliefg::g_miss_worst) beliefg::g_miss_worst = us;
}

void trace_belief_on_fire(int shooter, std::int32_t now_ms) {
    using namespace beliefg;
    if (!ready_for_ops()) return;
    if (shooter < 0 || shooter >= botnav::belief::kMaxEnts) return;
    const auto sidx = static_cast<std::size_t>(shooter);
    constexpr std::int32_t kFireCueCooldownMs = 350;
    if (g_last_fire_cue_ms[sidx] >= 0 && now_ms >= g_last_fire_cue_ms[sidx] &&
        (now_ms - g_last_fire_cue_ms[sidx]) < kFireCueCooldownMs) {
        return;
    }

    const auto& sh = eyesg::g_eyes.snap(shooter);
    if (!sh.active || !sh.alive || eyesg::g_remote_or_linked[shooter]) return;
    if ((sh.weapon_id & 0xFFu) == 0u) return;

    const bool is_alt = (sh.weap_flags & 0x8000u) != 0u;
    const auto opt = weapoptics::resolve_live(0u, sh.weapon_id, is_alt, &eyesg::g_seh_faults);
    if (opt.weap_name[0] == '\0' || opt.is_silenced) return;
    const bool loud_bullet = (opt.weap_type == 1);
    const bool loud_proj = (opt.weap_type == 3 && opt.weap_class != 6);
    if (!loud_bullet && !loud_proj) return;

    const float hear_r = (opt.weap_class == 1 || opt.weap_class == 2 || opt.weap_class == 4 || loud_proj)
                             ? 2860.0f
                             : 2200.0f;
    const float hear_r2 = hear_r * hear_r;

    const std::uint8_t sz = zone_of_pos(sh.origin.x, sh.origin.y, sh.origin.z);
    if (sz >= g_belief.zone_count()) return;

    const auto dist_conf = [hear_r](float d2) -> float {
        const float d = std::sqrt(d2 > 0.0f ? d2 : 0.0f);
        float c = 0.80f - 0.45f * (d / hear_r);
        if (c < 0.35f) c = 0.35f;
        if (c > 0.80f) c = 0.80f;
        return c;
    };

    const long long t0 = micros();
    const bool record_replay = poll_replay_dvar();
    bool any_ok = false;

    if (g_belief.teambased()) {
        if (sh.team != 1 && sh.team != 2) return;
        int best_obs = -1;
        float best_d2 = hear_r2;
        std::array<float, botnav::belief::kMaxEnts> heard_d2{};
        heard_d2.fill(-1.0f);
        for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
            if (i == shooter || g_last_eyes_tick_ms[static_cast<std::size_t>(i)] < 0) continue;
            const auto& sn = eyesg::g_eyes.snap(i);
            if (!sn.active || !sn.alive) continue;
            if ((sn.team != 1 && sn.team != 2) || sn.team == sh.team) continue;
            const float dx = sn.origin.x - sh.origin.x;
            const float dy = sn.origin.y - sh.origin.y;
            const float dz = sn.origin.z - sh.origin.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= hear_r2) {
                heard_d2[static_cast<std::size_t>(i)] = d2;
                if (d2 <= best_d2) {
                    best_d2 = d2;
                    best_obs = i;
                }
            }
        }
        if (best_obs >= 0) {
            const float conf = dist_conf(best_d2);
            if (g_belief.on_cue(best_obs, botnav::belief::CueKind::HeardShot, sz, conf, -1, now_ms)) {
                const botnav::belief::Vec3f spos{sh.origin.x, sh.origin.y, sh.origin.z};
                // Credit ALL living opposing bots within earshot with exact (x,y,z) shooter coords
                // and personal hearing stamps (calling best_obs last preserves max conf on the deduped ring slot).
                for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
                    if (i == best_obs) continue;
                    const float d2_i = heard_d2[static_cast<std::size_t>(i)];
                    if (d2_i < 0.0f) continue;
                    (void)g_belief.record_threat_cue(i, botpush::RingCueKind::kLoudShot, spos,
                                                     sz, now_ms, dist_conf(d2_i), shooter);
                }
                (void)g_belief.record_threat_cue(best_obs, botpush::RingCueKind::kLoudShot, spos,
                                                 sz, now_ms, conf, shooter);
                any_ok = true;
                ++g_cue_ops;
                if (record_replay && g_pending_cues.size() < kMaxPendingEvents) {
                    const int octx = g_belief.context_for_ent(best_obs);
                    if (g_replay_ctx < 0 || octx == g_replay_ctx) {
                        ReplayCue cu{};
                        cu.kind = static_cast<std::uint8_t>(botnav::belief::CueKind::HeardShot);
                        cu.zone = sz;
                        cu.ent = -1;
                        cu.strength = conf;
                        cu.pos[0] = sh.origin.x; cu.pos[1] = sh.origin.y; cu.pos[2] = sh.origin.z;
                        g_pending_cues.push_back(cu);
                    }
                }
            }
        }
    } else {
        for (int i = 0; i < botnav::belief::kMaxEnts; ++i) {
            if (i == shooter || g_last_eyes_tick_ms[static_cast<std::size_t>(i)] < 0) continue;
            const auto& sn = eyesg::g_eyes.snap(i);
            if (!sn.active || !sn.alive) continue;
            const float dx = sn.origin.x - sh.origin.x;
            const float dy = sn.origin.y - sh.origin.y;
            const float dz = sn.origin.z - sh.origin.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > hear_r2) continue;
            const float conf = dist_conf(d2);
            if (g_belief.on_cue(i, botnav::belief::CueKind::HeardShot, sz, conf, -1, now_ms)) {
                const botnav::belief::Vec3f spos{sh.origin.x, sh.origin.y, sh.origin.z};
                (void)g_belief.record_threat_cue(i, botpush::RingCueKind::kLoudShot, spos,
                                                 sz, now_ms, conf, shooter);
                any_ok = true;
                ++g_cue_ops;
                if (record_replay && g_pending_cues.size() < kMaxPendingEvents) {
                    const int octx = g_belief.context_for_ent(i);
                    if (g_replay_ctx < 0 || octx == g_replay_ctx) {
                        ReplayCue cu{};
                        cu.kind = static_cast<std::uint8_t>(botnav::belief::CueKind::HeardShot);
                        cu.zone = sz;
                        cu.ent = -1;
                        cu.strength = conf;
                        cu.pos[0] = sh.origin.x; cu.pos[1] = sh.origin.y; cu.pos[2] = sh.origin.z;
                        g_pending_cues.push_back(cu);
                    }
                }
            }
        }
    }

    if (any_ok) {
        g_last_fire_cue_ms[sidx] = now_ms;
    }
    const long long us = micros() - t0;
    g_us_total += us;
    if (us > g_us_worst) g_us_worst = us;
    frame_cost_add(us);
}

// --------------------------------------------------------------- Flat GSC Op Router (9 ops)
bool trace_belief_dispatch(botnav::opcodes::BotOp op) {
    using namespace beliefg;
    using botnav::opcodes::BotOp;

    if (op == BotOp::kBeliefStatusV1) {
        const auto& st = g_belief.stats();
        char buf[320];
        std::snprintf(buf, sizeof(buf),
                      "enabled %d loaded %d zones %u ctx %d tb %d btz_sha %.12s "
                      "steps %llu pins %llu cues %llu deaths %llu resp %llu clears %llu "
                      "queries %llu us %lld worst %lld replay %zu",
                      g_enabled ? 1 : 0,
                      g_belief.loaded() ? 1 : 0,
                      st.zone_count,
                      st.active_contexts,
                      st.teambased ? 1 : 0,
                      btzg::g_btz_sha256.empty() ? "-" : btzg::g_btz_sha256.c_str(),
                      static_cast<unsigned long long>(st.steps),
                      static_cast<unsigned long long>(st.pins),
                      static_cast<unsigned long long>(st.cues),
                      static_cast<unsigned long long>(st.deaths),
                      static_cast<unsigned long long>(st.respawns),
                      static_cast<unsigned long long>(st.clears_applied),
                      static_cast<unsigned long long>(g_queries),
                      static_cast<long long>(g_us_total),
                      static_cast<long long>(g_us_worst),
                      g_replay_frames.size());
        Scr_AddString(buf);
        return true;
    }

    if (op == BotOp::kBeliefCueV2) {
        // (op, observer_ent, cue_kind, pos_vec3, conf_01 [, subject_ent_or_neg1]) -> 1|0
        if (!ready_for_ops()) { Scr_AddInt(0); return true; }
        const int obs_ent = eyesg::opt_int(1, -1);
        const int kind_i = eyesg::opt_int(2, -1);
        Vec3 pos{};
        if (obs_ent < 0 || obs_ent >= botnav::belief::kMaxEnts || kind_i < 0 || kind_i > 5 ||
            !arg_vec("belief_cue_v2", 3, &pos)) {
            Scr_AddInt(0);
            return true;
        }
        const float conf = eyesg::opt_flt(4, 0.7f);
        const int subj = eyesg::opt_int(5, -1);
        const int rel = eyesg::opt_int(6, 0);  // Optional footstep loudness x 100 / listener level
        // Before the zone test: the look needs only the place.
        g_hear.note(obs_ent, kind_i, bothear::V3{pos.x, pos.y, pos.z}, conf, level_time(), g_hear_c, rel);
        // Heartbeat Sensor (cue 5) is strictly
        // local to the holder's wrist screen — NEVER broadcast into shared team BeliefEngine!
        if (kind_i == bothear::kKindHeartbeat) {
            Scr_AddInt(1);
            return true;
        }
        const std::uint8_t zi = zone_of_pos(pos.x, pos.y, pos.z);
        if (zi >= g_belief.zone_count()) {
            Scr_AddInt(0);
            return true;
        }
        const long long t0 = micros();
        const std::int32_t now_ms = level_time();
        const botnav::belief::Vec3f bpos{pos.x, pos.y, pos.z};
        bool ok = false;
        // Push Corner Clear: promote attributed human bullet-damage callout
        // directly to on_sight_pin (has_pin_vel = false) so friendly bots clear the corner with comms delay + blur.
        if (poll_push_clear_dvar() && g_belief.teambased() && kind_i == 2 &&
            subj >= 0 && subj < botnav::belief::kMaxEnts && is_human_slot(obs_ent)) {
            const auto& hsnap = eyesg::g_eyes.snap(obs_ent);
            const botnav::belief::Vec3f hpos{hsnap.origin.x, hsnap.origin.y, hsnap.origin.z};
            ok = g_belief.on_sight_pin(obs_ent, subj, zi, now_ms, &bpos, nullptr, hsnap.active ? &hpos : nullptr);
        } else {
            ok = g_belief.on_cue(
                obs_ent, static_cast<botnav::belief::CueKind>(kind_i), zi, conf, subj, now_ms);
            if (ok) {
                if (kind_i == 2) {
                    (void)g_belief.record_threat_cue(obs_ent, botpush::RingCueKind::kRadarUav, bpos, zi, now_ms, conf, subj);
                } else if (kind_i == 3) {
                    (void)g_belief.record_threat_cue(obs_ent, botpush::RingCueKind::kBuddyDeath, bpos, zi, now_ms, conf, subj);
                } else if (kind_i == 4) {
                    (void)g_belief.record_threat_cue(obs_ent, botpush::RingCueKind::kHurtDir, bpos, zi, now_ms, conf, subj);
                }
            }
        }
        const long long us = micros() - t0;
        g_us_total += us;
        if (us > g_us_worst) g_us_worst = us;
        frame_cost_add(us);
        ++g_cue_ops;

        if (ok && poll_replay_dvar() && g_pending_cues.size() < kMaxPendingEvents) {
            const int octx = g_belief.context_for_ent(obs_ent);
            if (g_replay_ctx < 0 || octx == g_replay_ctx) {
                ReplayCue cu{};
                cu.kind = static_cast<std::uint8_t>(kind_i);
                cu.zone = zi;
                cu.ent = subj;
                cu.strength = conf;
                cu.pos[0] = pos.x; cu.pos[1] = pos.y; cu.pos[2] = pos.z;
                g_pending_cues.push_back(cu);
            }
        }
        Scr_AddInt(ok ? 1 : 0);
        return true;
    }

    if (op == BotOp::kBeliefObjV2) {
        // (op, team_id [, pos0, pos1, pos2, ...]) -> 1|0
        if (!ready_for_ops()) { Scr_AddInt(0); return true; }
        const int team_id = eyesg::opt_int(1, 0);
        std::array<std::uint8_t, botnav::belief::kMaxObjectives> zones{};
        std::size_t n = 0u;
        const unsigned np = nparams();
        for (unsigned i = 2u; i < np && n < botnav::belief::kMaxObjectives; ++i) {
            if (!arg_given(i) || arg_type(i) != kTypeVector) continue;
            Vec3 p{};
            if (!arg_vec("belief_obj_v2", i, &p)) continue;
            std::uint8_t zi = zone_of_pos(p.x, p.y, p.z);
            if (zi >= g_belief.zone_count() && polyg::pg_loaded && btzg::g_btz.loaded() &&
                std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
                const botnav::poly::Projection pr =
                    polyg::pg_poly.project_down_fallback(botnav::poly::V3{p.x, p.y, p.z}, 48.0, 64.0);
                if (pr.ok) {
                    const std::uint8_t fzi = btzg::g_btz.zone_of_area(pr.area);
                    if (fzi < g_belief.zone_count()) zi = fzi;
                }
            }
            if (zi >= g_belief.zone_count()) continue;
            bool dup = false;
            for (std::size_t j = 0; j < n; ++j) {
                if (zones[j] == zi) { dup = true; break; }
            }
            if (!dup) zones[n++] = zi;
        }
        g_belief.set_objectives_for_team(team_id, n > 0u ? zones.data() : nullptr, n);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBeliefSightingV1) {
        // (op, bot_ent, enemy_ent) -> [ok, zone_id, seen_ms, x, y, z], always six values: where and when this bot's
        // side last saw that living enemy. It is the stored sighting (last_sighting), never where he is now. x, y, z
        // is where he was seen (his feet), or the zone's centre if that wasn't stored. [0, -1, 0, 0, 0, 0] if there
        // is none. Read-only, uncounted, for offline tests checking stored belief state.
        const int bot_ent = eyesg::opt_int(1, -1);
        const int enemy_ent = eyesg::opt_int(2, -1);
        botnav::belief::SightingQuery q{};
        if (ready_for_ops()) {
            const int ctx = g_belief.context_for_ent(bot_ent);
            if (ctx >= 0) q = g_belief.last_sighting(ctx, enemy_ent);
        }
        Scr_MakeArray();
        Scr_AddInt(q.ok ? 1 : 0);                              Scr_AddArray();
        Scr_AddInt(q.ok ? static_cast<int>(q.zone_id) : -1);   Scr_AddArray();
        Scr_AddInt(q.ok ? q.seen_ms : 0);                      Scr_AddArray();
        Scr_AddFloat(q.ok ? q.feet.x : 0.0f);                  Scr_AddArray();
        Scr_AddFloat(q.ok ? q.feet.y : 0.0f);                  Scr_AddArray();
        Scr_AddFloat(q.ok ? q.feet.z : 0.0f);                  Scr_AddArray();
        return true;
    }

    if (op == BotOp::kBeliefHeatV1) {
        // (op, bot_ent, pos_vec3_or_zone_id) -> [ok, zone_id, expected_enemies, death_heat, fight_heat]
        ++g_queries;
        if (!ready_for_ops()) { push_fail_tuple(); return true; }
        const int bot_ent = eyesg::opt_int(1, -1);
        std::uint8_t zi = botnav::belief::kNoZone;
        if (arg_given(2) && arg_type(2) == kTypeVector) {
            Vec3 p{};
            if (arg_vec("belief_heat_v1", 2, &p)) zi = zone_of_pos(p.x, p.y, p.z);
        } else if (arg_given(2) && (arg_type(2) == kTypeInt || arg_type(2) == kTypeFloat)) {
            const int z_in = eyesg::opt_int(2, -1);
            if (z_in >= 0 && z_in < static_cast<int>(g_belief.zone_count())) {
                zi = static_cast<std::uint8_t>(z_in);
            }
        } else {
            zi = observer_zone_of_ent(bot_ent);
        }
        if (zi >= g_belief.zone_count()) { push_fail_tuple(); return true; }
        const auto q = g_belief.query_heat(bot_ent, zi);
        if (!q.ok) { push_fail_tuple(); return true; }
        Scr_MakeArray();
        Scr_AddInt(1);                               Scr_AddArray();
        Scr_AddInt(static_cast<int>(q.zone_id));     Scr_AddArray();
        Scr_AddFloat(q.expected_enemies);            Scr_AddArray();
        Scr_AddFloat(q.death_heat);                  Scr_AddArray();
        Scr_AddFloat(q.fight_heat);                  Scr_AddArray();
        return true;
    }

    if (op == BotOp::kBeliefClearKillboxesV1) {
        // (op [, team_id: 0=all, 1=axis, 2=allies]) -> 1 | 0
        if (!ready_for_ops()) { Scr_AddInt(0); return true; }
        const int team_id = eyesg::opt_int(1, 0);
        if (team_id == 0 || !g_belief.teambased()) {
            g_belief.clear_killboxes(-1);
        } else {
            const int ctx = g_belief.context_for_team(team_id);
            if (ctx >= 0) g_belief.clear_killboxes(ctx);
        }
        Scr_AddInt(1);
        return true;
    }

    return false;
}
