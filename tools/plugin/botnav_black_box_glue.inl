// botnav_black_box_glue.inl -- Live game glue for the diagnostic trace recorder.
// Opens and closes the trace files and writes what the body step passes to it.
// Event semantics live in botnav_black_box_step.hpp.
//
// Included inside botnav_plugin.cpp's anonymous namespace, after the stuck log's glue and BEFORE botnav_body_glue.inl,
// whose body step calls it. No decision reads anything from here. It reads clocks, the eyes' player data, the bot's own
// route slot, its switches and the free disk space. It asks the game for nothing, uses no random number and starts no
// sight or collision check and no route search.
//
// Dvars, read only here, at each map start:
//   bots_debug_trace      (0|1, default 0)
//   bots_debug_trace_dir  (no default: without a folder, nothing is written). The folder must exist, outside the repo.
// Off, there's no file, no table and no buffer: g_rec is empty. One file series for each map start. It ends when the
// game frees its scripts, at the next map start or when the plugin shuts down. Debug-only: writes on the game thread.
//
// The body step has __try blocks, so it can't have objects with a destructor. So its calls only take plain values, and
// the functions that it calls are never inlined.

namespace boxg {

// Every switch that the plugin reads, and the script's bots_skill. Not folders, and nothing for chat.
// black_box_check.py compares this list with the code.
constexpr const char* kSettings[] = {
    "bots_ads_midfire", "bots_aim_burst_cone", "bots_aim_curve", "bots_aim_deadband_deg", "bots_aim_error_blend_ms",
    "bots_aim_error_deg", "bots_aim_lead_ms", "bots_aim_pump_cone", "bots_aim_spring_speed", "bots_aim_wmax",
    "bots_aim_zeta", "bots_ambush_prone", "bots_antics", "bots_antics_grudge", "bots_antics_grudge_max",
    "bots_antics_tbag", "bots_arrival_crouch", "bots_battlefront_v1", "bots_belief_replay", "bots_belief_replay_ctx",
    "bots_brain_chem_v2", "bots_brain_chemistry", "bots_brain_seed", "bots_breach_wait", "bots_buddy_human", "bots_buddy_pairs",
    "bots_class_change", "bots_combat_view_mode", "bots_cover_list_count", "bots_cover_list_hide",
    "bots_cover_list_look", "bots_crouch_weave", "bots_debug_trace", "bots_fast_move", "bots_fight_stance",
    "bots_flash_limit", "bots_foresight", "bots_frag_past_strike", "bots_frame_cost", "bots_gaze_arbiter",
    "bots_gun_swap_back", "bots_hear_close", "bots_hear_look", "bots_hearing", "bots_hearing_v2",
    "bots_hip_step_stride", "bots_hold_cover", "bots_hold_patience", "bots_human_gunplay_v2", "bots_hunt_spread",
    "bots_impromptu_jump", "bots_impromptu_trace_cap", "bots_impromptu_traversal", "bots_input_record",
    "bots_jump_bench", "bots_jumpshot_use", "bots_keep_mine_spot", "bots_launcher_safe", "bots_launcher_settle",
    "bots_launcher_tempo",
    "bots_live_cover", "bots_living_rework", "bots_low_ammo_discipline", "bots_low_clip_reload", "bots_mantle_fix",
    "bots_mine_tempo",
    "bots_mode_strategy", "bots_mover_seed", "bots_nade_tempo", "bots_native_belief", "bots_native_body",
    "bots_native_brain", "bots_native_corridor", "bots_native_offhand", "bots_nav_crouch_cost",
    "bots_nav_glass_live", "bots_nav_late_crouch", "bots_nav_poly_budget_us", "bots_nav_poly_debug",
    "bots_near_miss_look", "bots_nearest_zone", "bots_no_empty_goal", "bots_obj_tactics",
    "bots_offensive_launcher_play", "bots_peek_recent",
    "bots_peek_throw_guard", "bots_play_camp", "bots_play_nade", "bots_pre_ads_move", "bots_prone_use",
    "bots_push_clear",
    "bots_quiet_approach", "bots_recoil_sway", "bots_reload_cover", "bots_reload_cover_v2", "bots_route_spread", "bots_sd_def_offense", "bots_semi_bolt_min", "bots_senses", "bots_senses_gunfire",
    "bots_senses_nearmiss", "bots_senses_silenced", "bots_senses_steps_level", "bots_senses_steps_mask",
    "bots_senses_steps_mask_ms", "bots_senses_steps_quiet", "bots_skill", "bots_skill_sheet", "bots_sky_guns",
    "bots_sky_shadow", "bots_smoke_pb_dist", "bots_social", "bots_social_hunt", "bots_social_hunt_bots",
    "bots_social_hunt_streak", "bots_stuck_log", "bots_tactical_utility", "bots_under_fire_tactics", "bots_veg_gate",
    "bots_viewkick_fix",
};

class FileStore final : public botbox::Store {
public:
    FileStore(std::string dir, std::string name) : dir_(std::move(dir)), name_(std::move(name)) {}
    ~FileStore() override {
        if (f_) std::fclose(f_);
    }
    FileStore(const FileStore&) = delete;
    FileStore& operator=(const FileStore&) = delete;

    bool open_part(unsigned part) override {
        std::array<char, 32> tail{};
        std::snprintf(tail.data(), tail.size(), "-%03u.bbox.jsonl", part);
        f_ = std::fopen((dir_ + "\\" + name_ + tail.data()).c_str(), "wbx");  // never over a file that exists
        if (f_) std::setvbuf(f_, nullptr, _IONBF, 0);  // the writer has its own buffer
        return f_ != nullptr;
    }
    bool write(const char* data, std::size_t size) override {
        return f_ != nullptr && std::fwrite(data, 1u, size, f_) == size;
    }
    bool close_part() override {
        if (!f_) return false;
        const int r = std::fclose(f_);
        f_ = nullptr;
        return r == 0;
    }
    std::optional<std::uint64_t> free_bytes() override {
        ULARGE_INTEGER free{};
        if (!GetDiskFreeSpaceExA(dir_.c_str(), &free, nullptr, nullptr)) return std::nullopt;
        return static_cast<std::uint64_t>(free.QuadPart);
    }

private:
    std::string dir_, name_;
    std::FILE* f_ = nullptr;
};

struct Recording {
    Recording(const std::string& dir, const std::string& name) : store(dir, name), steps(writer) {}
    FileStore store;
    botbox::Writer writer{};
    botbox::Steps steps;
    long long t0 = micros();                 // "us" in the files counts from here
    bool started = false;                    // a game step has begun
    botbox::Time t{};                        // the current one: its number, game time and start
    std::optional<std::int64_t> bots_end{};  // when its last bot step so far ended
    long long rec_us = 0;                    // the recorder's time in it
    std::uint32_t limit_route = 0u, limit_decode = 0u;
    std::array<bool, botbox::kMaxBots> is_bot{};  // it had a body step in this series
    struct Bot {  // of its current life
        std::optional<std::int32_t> saw_ms{}, link_ms{};  // when it last saw an enemy, and when its link began
        std::uint32_t link_kind = 0u;
        std::uint64_t decision_seq = 0u;  // seq of the last "decision" line in this life (for brain goal events)
    };
    std::array<Bot, botbox::kMaxBots> bots{};
    std::array<std::uint32_t, botbox::kMaxBots> brain_decisions{}, brain_numbers{};
    std::optional<std::uint64_t> seed{};
    std::optional<int> chemistry{};
    int prematch_done = -1, game_ended = -1;  // -1: no frame sync yet
};
std::unique_ptr<Recording> g_rec;  // only while bots_debug_trace is on
unsigned g_number = 0u;

bool on() { return g_rec && g_rec->writer.on(); }
bool valid(int bot) { return bot >= 0 && bot < botbox::kMaxBots; }
std::int64_t us_now() { return micros() - g_rec->t0; }
// Outside a step, for example for a death: the current step's number, with the time now.
botbox::Time time_now(int now_ms) { return botbox::Time{g_rec->t.step, now_ms, us_now()}; }

// The recorder's own time. Its calls never contain each other.
class Timer {
public:
    Timer() : start_(micros()) {}
    ~Timer() {
        if (g_rec) g_rec->rec_us += micros() - start_;
    }
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;

private:
    long long start_;
};

// ------------------------------------------------------------------------------------------------ Files
std::string head_members(const std::string& map) {
    botbox::Json j;
    const char* gt = Dvar_GetString("g_gametype", "");
    j.s("map", map);
    botbox::opt_s(j, "gametype", gt ? gt : "");
    // The plugin can't read its own hash or the pack's. Seed and chemistry can still change: see the "lobby" lines.
    j.null("build").null("pack").null("seed").null("chemistry");
    j.i("bots", botbox::kMaxBots).b("jobs", false).i("first_ms", level_time()).i("first_us", 0);
    j.open("settings");
    for (const char* name : kSettings) {
        const char* v = Dvar_GetString(name, "");
        botbox::opt_s(j, name, v ? v : "");
    }
    j.close('}');
    return j.str();
}

void write_phase(int now_ms) {
    Recording& r = *g_rec;
    botbox::Json j;
    j.u("step", r.t.step).i("ms", now_ms).i("us", us_now());
    if (r.prematch_done < 0) {
        j.null("prematch_done").null("game_ended").null("sync_ms");
    } else {
        j.b("prematch_done", r.prematch_done != 0).b("game_ended", r.game_ended != 0).i("sync_ms", now_ms);
    }
    r.writer.put(botbox::Kind::kPhase, j);
}

__declspec(noinline) void close_box(const char* why) {
    if (!g_rec) return;
    Recording& r = *g_rec;
    botbox::Json last;
    if (r.bots_end) {
        last.i("last_work_us", *r.bots_end - r.t.us);
    } else {
        last.null("last_work_us");
    }
    last.i("last_rec_us", r.rec_us);
    r.writer.close(why, level_time(), us_now(), last);
    out_fmt("black_box close why %s state %d parts %u lines %llu steps %u", why, static_cast<int>(r.writer.state()),
            r.writer.part(), static_cast<unsigned long long>(r.writer.all().lines), r.t.step);
    g_rec.reset();
}

__declspec(noinline) void open_box(const std::string& map) {
    const char* want = Dvar_GetString("bots_debug_trace", "0");
    if (!want || std::strcmp(want, "1") != 0) return;
    const char* d = Dvar_GetString("bots_debug_trace_dir", "");
    std::string dir = d ? d : "";
    for (char& c : dir) {
        if (c == '/') c = '\\';
    }
    while (!dir.empty() && dir.back() == '\\') dir.pop_back();
    const DWORD found = dir.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesA(dir.c_str());
    if (found == INVALID_FILE_ATTRIBUTES || (found & FILE_ATTRIBUTE_DIRECTORY) == 0u || !stuckg::plain_map(map)) {
        out_fmt("black_box open map %s on 1 REFUSED: folder [%s]", map.c_str(), dir.c_str());
        return;
    }
    const std::string name = map + "-" + std::to_string(static_cast<unsigned>(GetCurrentProcessId())) + "-" +
                             std::to_string(++g_number);
    g_rec = std::make_unique<Recording>(dir, name);
    if (!g_rec->writer.open(g_rec->store, head_members(map), botbox::rules_members(), 0)) {
        out_fmt("black_box open map %s on 1 FAILED: state %d", map.c_str(), static_cast<int>(g_rec->writer.state()));
        g_rec.reset();
        return;
    }
    write_phase(level_time());
    out_fmt("black_box open map %s on 1 file [%s\\%s-001.bbox.jsonl]", map.c_str(), dir.c_str(), name.c_str());
}

// ------------------------------------------------------------------------------------------------ Game steps
void lobby_if_new(Recording& r, int now_ms) {
    const std::uint64_t seed = trace_brain_match_seed();
    const int chemistry = trace_brain_chemistry();
    if (r.seed == seed && r.chemistry == chemistry) return;
    r.seed = seed;
    r.chemistry = chemistry;
    r.writer.put(botbox::Kind::kLobby,
                 botbox::Json{}.i("ms", now_ms).i("us", us_now()).u("seed", seed).i("chemistry", chemistry));
}

// For the page and the reader only: no bot code may read it. Spectators aren't playing.
void players_line(Recording& r) {
    std::vector<botbox::Player> all;
    for (int ent = 0; ent < botbox::kMaxBots; ++ent) {
        const auto& s = eyesg::g_eyes.snap(ent);
        if (!s.active || s.team < 0 || s.team > 2) continue;
        all.push_back(botbox::Player{ent, s.team, s.alive, r.is_bot[static_cast<std::size_t>(ent)],
                                     botbox::V3{s.origin.x, s.origin.y, s.origin.z},
                                     botbox::V3{s.velocity.x, s.velocity.y, s.velocity.z}, s.health});
    }
    r.writer.put(botbox::Kind::kPlayers, botbox::members(r.t.step, all));
}

// At the start of every bot's body step. from: micros() at its start. The first one of a game step also writes the
// lines of that step. Its times and counts are the last step's.
__declspec(noinline) void bot_step(int bot, int now_ms, long long from) {
    if (!on() || !valid(bot)) return;
    Recording& r = *g_rec;
    r.is_bot[static_cast<std::size_t>(bot)] = true;
    if (r.started && r.t.ms == now_ms) return;
    const std::int64_t us = from - r.t0;
    botbox::StepLine line;
    line.t = botbox::Time{r.t.step + 1u, now_ms, us};
    if (r.started) {
        line.gap_us = us - r.t.us;
        if (r.bots_end) line.work_us = *r.bots_end - r.t.us;
        line.rec_us = r.rec_us;
        line.limit_route = r.limit_route;
        line.limit_decode = r.limit_decode;
    }
    r.started = true;
    r.t = line.t;
    r.bots_end.reset();
    r.rec_us = 0;
    r.limit_route = 0u;
    r.limit_decode = 0u;
    const Timer timer;  // from here on, it's this step's time
    r.writer.begin_step(now_ms, us);
    lobby_if_new(r, now_ms);
    r.writer.put(botbox::Kind::kStep, botbox::members(line));
    players_line(r);
}

// At the end of every bot's body step.
void bot_step_end(int now_ms) {
    if (on() && g_rec->started && g_rec->t.ms == now_ms) g_rec->bots_end = us_now();
}

// From each frame sync of the script.
__declspec(noinline) void phase(bool prematch_done, bool game_ended, int now_ms) {
    if (!on()) return;
    Recording& r = *g_rec;
    if (r.prematch_done == (prematch_done ? 1 : 0) && r.game_ended == (game_ended ? 1 : 0)) return;
    const Timer timer;
    r.prematch_done = prematch_done ? 1 : 0;
    r.game_ended = game_ended ? 1 : 0;
    write_phase(now_ms);
}

// An objective, as the script sent it.
__declspec(noinline) void score(int now_ms, int slot, int kind, int owner, float radius, std::uint32_t flags,
                                const botbox::V3& at) {
    if (!on()) return;
    const Timer timer;
    g_rec->writer.put(botbox::Kind::kScore, botbox::members(botbox::ScoreLine{now_ms, slot, kind, owner, radius, flags, at}));
}

// ------------------------------------------------------------------------------------------------ One bot
// What its route slot holds, without the place on the route that the mover moves on. An empty key: no route of this map.
botbox::Key route_print(int bot) {
    botbox::Key k{};
    if (bot < 0 || bot >= polyg::kSlots) return k;
    const polyg::Slot& ps = polyg::pg_slot[bot];
    if (ps.level != polyg::pg_level || !ps.route.found) return k;
    const botnav::poly::Route& route = ps.route;
    k = {6u, botbox::bits(static_cast<float>(route.length)), botbox::bits(static_cast<float>(route.cost)),
         static_cast<std::uint32_t>(route.steer.size()), static_cast<std::uint32_t>(route.targets.size()),
         static_cast<std::uint32_t>(route.order.size()), route.order.empty() ? 0u : route.order.front(),
         route.order.empty() ? 0u : route.order.back()};
    return k;
}

// Before the mover's step, only for a living bot: a new life if its spawn number has changed.
__declspec(noinline) void life(int bot, int spawn, int team, const botbox::V3& at) {
    if (!on() || !valid(bot)) return;
    const Timer timer;
    if (g_rec->steps.begin(time_now(g_rec->t.ms), bot, spawn, team, at, route_print(bot))) {
        g_rec->bots[static_cast<std::size_t>(bot)] = Recording::Bot{};
    }
}

// A death, and a bot that left (without a killer). Only for a bot that has a life here.
__declspec(noinline) void end_life(int bot, int killer, int now_ms) {
    if (!on() || !valid(bot)) return;
    const Timer timer;
    const auto& s = eyesg::g_eyes.snap(bot);
    g_rec->steps.end_life(time_now(now_ms), bot, killer >= 0 ? std::optional<int>(killer) : std::nullopt,
                          botbox::V3{s.origin.x, s.origin.y, s.origin.z});
}

// A hit on a bot that lives here. The plugin only keeps when it was, and if it came from behind.
__declspec(noinline) void damage(int bot, bool from_rear, int now_ms) {
    if (!on() || g_rec->steps.life(bot) == 0) return;
    const Timer timer;
    g_rec->writer.put(botbox::Kind::kDamage, botbox::Json{}.i("bot", bot).i("life", g_rec->steps.life(bot))
                                                 .i("ms", now_ms).b("from_rear", from_rear));
}

// Right after life() and before goal(): if the brain decided or issued a new goal number on this step, emit a
// "decision" line and link subsequent brain goal events in this life.
__declspec(noinline) void decision(int bot) {
    if (!on() || !valid(bot)) return;
    Recording& rec = *g_rec;
    const int life_n = rec.steps.life(bot);
    if (life_n == 0) return;
    const botbrain::DecisionTrace& dt = trace_brain_decision_trace(bot);
    const std::size_t idx = static_cast<std::size_t>(bot);
    if (dt.decisions == rec.brain_decisions[idx] && dt.numbers == rec.brain_numbers[idx]) return;
    if (dt.decisions == 0u && dt.numbers == 0u) return;
    const Timer timer;
    rec.brain_decisions[idx] = dt.decisions;
    rec.brain_numbers[idx] = dt.numbers;
    const botbrain::DecisionTrace::Pick& p = dt.pick;
    botbox::Json j;
    j.u("step", rec.t.step).i("ms", rec.t.ms).i("us", us_now()).i("bot", bot).i("life", life_n)
        .u("prompts", p.prompts)
        .b("valid", p.valid).b("no_place", p.no_place).b("fallback", p.fallback).b("empty", p.empty)
        .b("must_do", p.must_do).b("urgent", p.urgent).b("locked", p.locked).b("rolled", p.rolled);
    p.zone_given == botbrain::kNoZone ? j.null("zone_given") : j.u("zone_given", p.zone_given);
    p.zone_used == botbrain::kNoZone ? j.null("zone_used") : j.u("zone_used", p.zone_used);
    j.u("candidates", p.candidates).i("intent", static_cast<int>(p.intent));
    p.zone == botbrain::kNoZone ? j.null("zone") : j.u("zone", p.zone);
    if (p.valid) {
        j.f("x", p.pos.x).f("y", p.pos.y).f("z", p.pos.z).f("radius", p.radius)
            .f("score", p.score).f("raw_score", p.raw_score);
        p.has_other ? j.f("best_other", p.best_other) : j.null("best_other");
        j.i("commit_until_ms", p.commit_until_ms);
    } else {
        j.null("x").null("y").null("z").null("radius")
            .null("score").null("raw_score").null("best_other").null("commit_until_ms");
    }
    j.u("number", dt.number).u("number_why", dt.number_why);
    p.rolled ? j.u("rng", p.rng) : j.null("rng");
    const std::uint64_t seq = rec.writer.put(botbox::Kind::kDecision, j);
    if (seq != 0u) rec.bots[idx].decision_seq = seq;
}

// Right before the mover's step: the goal that it gets. who and rule: the last writer, from BodyGoal.
__declspec(noinline) void goal(int bot, const botcorridor::CorridorIn& cin, botbox::Who who, botbox::Rule rule,
                               const botbox::GoalFacts& facts) {
    if (!on()) return;
    const Timer timer;
    std::optional<botbox::Value> now;
    botbox::GoalFacts f = facts;
    if (cin.remote_or_dead) {  // the mover drops any goal
        f.alive = cin.alive;
        f.remote = cin.alive;
        who = botbox::Who::kGame;
        rule = botbox::Rule::kGoalDead;
    } else if (cin.goal_active == 1u) {
        now = botbox::goal_value(cin.goal_seq, botbox::v3(cin.goal_pos), cin.goal_radius);
    }
    const std::uint64_t dec_seq = (who == botbox::Who::kBrain && valid(bot))
                                      ? g_rec->bots[static_cast<std::size_t>(bot)].decision_seq
                                      : 0u;
    g_rec->steps.goal(bot, now, who, botbox::goal_values(rule, f), dec_seq);
}

// Around the route planner, inside the mover's step.
__declspec(noinline) void asked(int bot, const botcorridor::PlanCause& why) {
    if (!on()) return;
    const Timer timer;
    g_rec->steps.asked(bot, why);
}
#ifndef BOTNAV_PLUGIN_API_INCLUDED
// How the route planner ended. searched: it really searched, so the bot's slot holds this answer.
struct PlanEnd {
    botbox::RouteEnd end = botbox::RouteEnd::kNotFound;
    bool searched = false;
};
#endif
__declspec(noinline) void answered(int bot, const PlanEnd& how, long long used_us, long long limit_us) {
    if (!on()) return;
    const Timer timer;
    const botbox::RouteEnd end = how.end;
    botbox::Answer a;
    a.end = end;
    a.used_us = used_us;
    a.limit_us = limit_us;
    a.print = route_print(bot);
    if (end == botbox::RouteEnd::kPutOffTime) ++g_rec->limit_route;
    if (how.searched && bot >= 0 && bot < polyg::kSlots) {
        const botnav::poly::Route& route = polyg::pg_slot[bot].route;
        if (end == botbox::RouteEnd::kFound) {
            a.length = static_cast<float>(route.length);
            a.points = static_cast<std::uint32_t>(route.targets.size());
            const botnav::poly::V3 to = polyg::pg_poly.cell_point(route.to.cell);
            a.route_end = botbox::V3{static_cast<float>(to.x), static_cast<float>(to.y), static_cast<float>(to.z)};
        } else {
            a.why = route.why;
        }
    }
    g_rec->steps.answered(bot, a);
}

// After the mover's step. who: the mover, or fight legs if they replaced its stop.
__declspec(noinline) void order(int bot, const botcorridor::StepTrace& trace, const botcorridor::CorridorOut& out,
                                const botbox::OrderFacts& facts, botbox::Who who) {
    if (!on() || !valid(bot)) return;
    const Timer timer;
    botbox::OrderFacts f = facts;
    f.request = g_rec->steps.request(bot);
    if (f.decode_put_off) ++g_rec->limit_decode;
    g_rec->steps.order(bot, trace, out, f, who);
}

#ifndef BOTNAV_PLUGIN_API_INCLUDED
// What only the body step knows. The rest of the row comes from this step's calls above.
struct RowIn {
    float ads = 0.0f, yaw = 0.0f, pitch = 0.0f;
    std::uint32_t weapon = 0u;
    int weapon_state = 0;                      // the right hand's
    const botcorridor::NextStep* next = nullptr;  // the route's last answer in this step. Null: it wasn't asked
    float top_speed = 0.0f;                    // 0: none was set
    int result = -1;                           // what the mover answered. -1: it wasn't called
    bool stalled = false;
    int target = -1;
    bool throwing = false, remote = false;
    botbox::Row::Keys keys{};                  // read-only client+0x333C snapshot (known=false if unread/faulted)
    botbox::Row::Gaze gaze{};                  // Recorder v2 gaze attribution snapshot
    botbox::Row::Posture posture{};            // Recorder v2 stance/pace/FastMove snapshot
    botbox::Row::Cues cues{};                  // Recorder v2 active perception cues snapshot
};
#endif

// At the end of the mover's part of the step. s: the stuck log's numbers for this step.
__declspec(noinline) void row(int bot, const RowIn& in, const std::optional<int>& intent, const botstuck::Step& s) {
    if (!on() || !valid(bot)) return;
    const Timer timer;
    Recording& rec = *g_rec;
    Recording::Bot& me = rec.bots[static_cast<std::size_t>(bot)];
    botbox::Row r;
    r.pos = botbox::V3{s.pos.x, s.pos.y, s.pos.z};
    r.vel = botbox::V3{s.vel.x, s.vel.y, s.vel.z};
    r.ground = s.on_ground;
    r.pm = s.pm_flags;
    r.health = s.health;
    r.weapon = in.weapon;
    r.weapon_state = in.weapon_state;
    r.ads = in.ads;
    r.yaw = in.yaw;
    r.pitch = in.pitch;
    r.gaze = in.gaze;
    r.posture = in.posture;
    r.cues = in.cues;
    r.want.intent = intent;

    if (in.next) {
        switch (in.next->kind) {
            case botcorridor::NEXT_WALK: r.way.next_kind = "walk"; break;
            case botcorridor::NEXT_LINK: r.way.next_kind = "link"; break;
            case botcorridor::NEXT_DONE: r.way.next_kind = "done"; break;
            case botcorridor::NEXT_OFF_ROUTE: r.way.next_kind = "off_route"; break;
            default: break;
        }
        if (in.next->kind == botcorridor::NEXT_WALK || in.next->kind == botcorridor::NEXT_LINK) {
            r.way.next = botbox::v3(in.next->point);
        }
        if (in.next->kind == botcorridor::NEXT_LINK) r.way.link = in.next->link_id;
    }
    const polyg::Slot* slot = bot < polyg::kSlots ? &polyg::pg_slot[bot] : nullptr;
    if (slot && slot->level == polyg::pg_level && slot->route.found) {
        const float left = botstuck::route_left(slot->route, s.pos);
        if (left >= 0.0f) r.way.left = left;
    }

    if (in.top_speed > 0.0f) r.order.top_speed = in.top_speed;
    if (in.result >= 0) r.order.result = in.result != 0;
    r.order.stalled = in.stalled;
    r.keys = in.keys;

    if (s.sees) me.saw_ms = s.now_ms;
    if (in.target >= 0) r.fight.target = in.target;
    r.fight.sees = s.sees;
    r.fight.last_ms = me.saw_ms;

    if (s.link_kind != me.link_kind) {
        me.link_kind = s.link_kind;
        me.link_ms = s.link_kind != 0u ? std::optional<std::int32_t>(s.now_ms) : std::nullopt;
    }
    r.state.busy = s.busy;
    r.state.wait = s.wait;
    for (std::size_t k = 0; k < botstuck::kPartNames.size(); ++k) {
        if ((s.parts & (1u << k)) != 0u) r.state.parts.push_back(botstuck::kPartNames[k]);
    }
    // The script sends one flag for planting and defusing. The snapshot has one for a remote or a link.
    r.state.remote = in.remote;
    r.state.throwing = in.throwing;
    r.state.link_kind = static_cast<int>(s.link_kind);
    r.state.link_since_ms = me.link_ms;

    // Where the bot in its way really is, to compare with where the mover thought it was: this step's "players" line
    // comes from the same data.
    std::optional<botbox::V3> block_place;
    const int block = rec.steps.block(bot);
    if (valid(block)) {
        const auto& b = eyesg::g_eyes.snap(block);
        if (b.active) block_place = botbox::V3{b.origin.x, b.origin.y, b.origin.z};
    }
    rec.steps.row(bot, std::move(r), block_place, route_print(bot));
}

}  // namespace boxg

// Before trace_body_on_map_init, like the stuck log.
void trace_box_on_map_init(const std::string& map) {
    boxg::close_box("new-map");
    boxg::open_box(map);
}

// After the body's own shutdown.
void trace_box_on_game_shutdown(int free_scripts) {
    if (free_scripts != 0) boxg::close_box("game-shutdown");
}

void trace_box_on_shutdown() { boxg::close_box("plugin-shutdown"); }
