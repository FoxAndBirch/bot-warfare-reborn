// botnav_poly_glue.inl -- the eight polygon navigation builtins (API, API v2a; memory
// handoffs/polygon-api-draft-.md). Included into botnav_plugin.cpp's anonymous namespace, after the
// argument helpers; it adds three things there: this include, botnav_poly_register(gsc) beside the other
// registrations, and botnav_poly_level_start() at the top of cb_game_init. Everything about areas and routes is in
// botnav_poly.hpp, which botnav_host.exe runs offline.
//
// RULES (the plugin's, kept here):
//   * Every name is registered unconditionally. Not ready, no file for this map, or a wrong shape: the builtin
//     returns undefined, and botnav_poly_why() says why.
//   * A wrong argument shape returns undefined and is counted (bad_args), never a script error.
//   * Answers are integer-indexed arrays; no field names, so nothing enters the canonical string buffer.
//   * Routes are held HERE, one slot per client entity, stamped with the level they were planned on.
//
// Step (a): Q1 project, Q2 route, Q3 next, Q10 identity (botnav_poly_get "identity"), why; Q4 dist and Q8 / Q9
// (botnav_poly_get "area" / "link"). Step (b), reference planner: Q2 and Q4 opts and avoid, Q5 / Q6
// botnav_poly_near, Q7 botnav_poly_get "out" / "in", Q12 botnav_poly_cost. Q13 (planner.shape):
// botnav_poly_shape, a route's turn points or areas with per-call area costs, for any thread; Q12 at eight layers.

// Scr_AddFloat, read out of iw5mp.exe: the stock cos builtin's handler 0x51C420 calls Scr_GetFloat
// 0x56A190, then cos, then pushes its float result through 0x56AA70, whose body is Scr_AddInt's (0x56AA20) with a float
// load and value type 5 (float) where Scr_AddInt writes 6. Guarded in kEngine like every other address used here.
#ifndef BOTNAV_PLUGIN_API_INCLUDED
const auto Scr_AddFloat = reinterpret_cast<void(__cdecl*)(float)>(0x0056AA70);
#endif

// level.time (ms), for the plan budget's frame: the stock gettime builtin at 0x517E00 is mov eax, [0x1C6D980]; push eax;
// call Scr_AddInt (read by disassembly). Its handler's bytes are
// a kEngine guard row, so a different image never reaches this read.
int level_time() { return *reinterpret_cast<const volatile int*>(0x01C6D980); }

namespace polyg {

#ifndef BOTNAV_PLUGIN_API_INCLUDED
constexpr int kSlots = botnav::hal::GameTraits::kMaxClients;           // client entity numbers (IW5 has at most 18 clients); a bot is a client
#endif
constexpr int kLogCalls = 32;        // the first calls of each level each write a line

#ifndef BOTNAV_PLUGIN_API_INCLUDED
struct Slot {
    std::uint32_t level = 0;         // the level it was planned on; any other level reads it as empty
    botnav::poly::Route route;
};
#endif

botnav::poly::Planner pg_poly;
bool pg_loaded = false;
std::string pg_map;
std::string pg_why = "not loaded";
std::uint32_t pg_level = 0;
Slot pg_slot[kSlots];
long pg_calls = 0, pg_refused = 0, pg_routes = 0, pg_routes_found = 0;
bool pg_debug = false;          // bots_nav_poly_debug at the level's start: print every Q3 move-on
botnav::poly::PlanBudget pg_budget;
bool pg_budget_user_override = false;
void pg_set_scale_lod_budget(bool lod_active) {
    if (pg_budget_user_override) return;
    pg_budget.budget_us = lod_active ? 3000 : 10000;
}
long long pg_route_us = 0, pg_route_worst = 0;
long pg_shapes = 0, pg_shapes_found = 0;   // Q13 searches made (after the arguments held) and routes found
long long pg_shape_us = 0, pg_shape_worst = 0;
std::vector<std::uint32_t> pg_v2_ex;       // (navmesh v2): cached L2 link ids for lab bots_nav_v2_exercise

void say(const char* fn, long long us) {
    if (pg_calls <= kLogCalls)
        out_fmt("poly call %s %s us %lld", fn, pg_why.empty() ? "ok" : ("why " + pg_why).c_str(), us);
}

// The common head of every builtin: counts the call and says whether there is anything to answer from.
bool live(const char* fn) {
    ++pg_calls;
    if (!pg_loaded) { pg_why = "not loaded"; ++pg_refused; say(fn, 0); return false; }
    return true;
}

void refuse(const char* fn, const std::string& why) {
    pg_why = why;
    ++pg_refused;
    say(fn, 0);
}

botnav::poly::V3 v3(const Vec3& v) { return botnav::poly::V3{v.x, v.y, v.z}; }

void add_v3(const botnav::poly::V3& p) {
    const float v[3] = {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
    Scr_AddVector(v);
}

void item_int(int v) { Scr_AddInt(v); Scr_AddArray(); }
void item_float(double v) { Scr_AddFloat(static_cast<float>(v)); Scr_AddArray(); }
void item_vec(const botnav::poly::V3& p) { add_v3(p); Scr_AddArray(); }
void item_str(const std::string& s) { Scr_AddString(s.c_str()); Scr_AddArray(); }

// "12,57,103": up to 8 link ids, each a link of this file.
bool parse_avoid(const std::string& s, std::vector<std::uint32_t>* out, std::string* why) {
    out->clear();
    std::size_t i = 0;
    while (i < s.size()) {
        std::size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        const std::string tok = s.substr(i, j - i);
        if (tok.empty() || tok.size() > 9 || tok.find_first_not_of("0123456789") != std::string::npos) {
            *why = "bad avoided link";
            return false;
        }
        const unsigned long id = std::strtoul(tok.c_str(), nullptr, 10);
        if (id >= pg_poly.f.links.size()) { *why = "bad avoided link"; return false; }
        if (out->size() == 8) { *why = "too many avoided links"; return false; }
        out->push_back(static_cast<std::uint32_t>(id));
        i = j + 1;
    }
    return true;
}

// Each search-asking call first says which frame it is: a new frame forgets Q4's tree (draft 2a: kept until the next
// frame or a different from-point) and prints the frame that ended if it deferred anything.
void budget_tick() {
    botnav::poly::PlanBudget::Ended e{};
    const std::int64_t now = level_time();
    if (now != pg_budget.frame) pg_poly.forget_tree();
    if (pg_budget.tick(now, &e))
        out_fmt("poly defer frame %lld: plans %d us %lld deferred %d (budget %lld us)", static_cast<long long>(e.frame),
                e.plans, e.used_us, e.deferred, pg_budget.budget_us);
}

// A plan refused for the budget. The frame's FIRST refusal prints at once (a summary printed only at
// the next frame's first search-asking call was never printed when none came), with what the frame had spent.
void budget_refuse(const char* fn) {
    pg_budget.defer();
    if (pg_budget.deferred == 1)
        out_fmt("poly defer frame %lld: budget spent after plans %d us %lld (budget %lld us); refusing until the next frame",
                static_cast<long long>(pg_budget.frame), pg_budget.plans, pg_budget.used_us, pg_budget.budget_us);
    refuse(fn, "plan budget");
}

// A string argument read WHOLE, up to cap characters: a longer one is refused (*too_long), never cut. arg_str cuts at
// 256, which suits avoid (8 ids) and nothing longer: Q13's extra may carry 64 entries.
bool arg_str_whole(const char* fn, unsigned i, std::string* out, std::size_t cap, bool* too_long) {
    *too_long = false;
    if (i >= nparams() || arg_type(i) != kTypeString) { bad_args(fn, i); return false; }
    const char* str = Scr_GetString(i);
    if (!str) { bad_args(fn, i); return false; }
    const std::size_t n = strnlen(str, cap + 1);
    if (n > cap) { *too_long = true; return false; }
    out->assign(str, n);
    return true;
}

// The calling entity's slot, or nullptr (refused) when it is not a client.
Slot* slot_of(const char* fn, plutonium::sdk::types::entref ref) {
    if (ref.classnum != 0 || ref.entnum >= kSlots) { refuse(fn, "not a client"); return nullptr; }
    return &pg_slot[ref.entnum];
}

}  // namespace polyg

// At the top of each level (cb_game_init): forget the last map's file and every held route, then load
// botnav\<mapname>.bna beside the DLL if there is one. Its own map name must be this map's.
void botnav_poly_level_start() {
    using namespace polyg;
    if (pg_level != 0 && pg_budget.deferred > 0)
        out_fmt("poly defer frame %lld: plans %d us %lld deferred %d (budget %lld us) [at the level's end]",
                static_cast<long long>(pg_budget.frame), pg_budget.plans, pg_budget.used_us, pg_budget.deferred,
                pg_budget.budget_us);
    if (pg_level != 0) {
        out_fmt("poly level %u ended: calls %ld refused %ld routes %ld found %ld us %lld worst %lld deferred %lld in %lld frames",
                pg_level, pg_calls, pg_refused, pg_routes, pg_routes_found, pg_route_us, pg_route_worst,
                pg_budget.total_deferred, pg_budget.frames_deferring);
        // its own line: the probe checker reads the line above's last "worst" as Q2's
        out_fmt("poly level %u steps: fallbacks %ld (step_push calls the cells could not judge; the pre-pin-15 rule decided)",
                pg_level, pg_poly.step_fallbacks());
        out_fmt("poly level %u shapes: searches %ld found %ld us %lld worst %lld", pg_level, pg_shapes, pg_shapes_found,
                pg_shape_us, pg_shape_worst);
    }
    ++pg_level;
    pg_calls = pg_refused = pg_routes = pg_routes_found = 0;
    pg_budget = botnav::poly::PlanBudget{};
    pg_budget_user_override = false;
    if constexpr (botnav::hal::GameTraits::kMaxClients > 18) {
        pg_budget.budget_us = 3000;
    }
    pg_route_us = pg_route_worst = 0;
    pg_shapes = pg_shapes_found = 0;
    pg_shape_us = pg_shape_worst = 0;
    pg_poly = botnav::poly::Planner();
    pg_loaded = false;
    pg_v2_ex.clear();
    trace_fastmove_poly_clear();
    {
        const char* d = Dvar_GetString("bots_nav_poly_debug", "");
        pg_debug = d && d[0] && std::strcmp(d, "0") != 0;
        // the plan budget's control: a test can set it low to exercise defers. Unset or out of
        // 100..100000 us: 10 ms budget ceiling.
        const char* bu = Dvar_GetString("bots_nav_poly_budget_us", "");
        const long v = bu && bu[0] ? std::strtol(bu, nullptr, 10) : 0;
        if (v >= 100 && v <= 100000) {
            pg_budget.budget_us = v;
            pg_budget_user_override = true;
        }
        const char* fm_d = Dvar_GetString("bots_fast_move", "0");
        const bool want_ls = (fm_d && std::strcmp(fm_d, "1") == 0);
        pg_poly.set_line_start_enabled(want_ls);
    }
    pg_why = "not loaded";
    const char* m = Dvar_GetString("mapname", "");
    pg_map = m ? m : "";
    if (!safe_name(pg_map)) { out_fmt("poly map [%.80s]: not a plain name, no file looked for", pg_map.c_str()); return; }
    const botnav::poly::MapDataDir& mdd = resolve_map_data_dir(pg_map);
    const std::string path = mdd.dir + pg_map + ".bna";
    if (!mdd.found_bna || GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        out_fmt("poly map %s: no file [%s]", pg_map.c_str(), path.c_str());
        return;
    }
    out_memory("before the polygon file");
    std::string err;
    const long long t0 = micros();
    // a v5 file is read under g_gametype's active mask (its GAMETYPES row); a gametype it does not list refuses
    const char* gt_raw = Dvar_GetString("g_gametype", "");
    const std::string gt = gt_raw ? gt_raw : "";
    if (!pg_poly.load_for(path, gt, &err, mdd.is_usermap)) {
        out_fmt("poly map %s: REFUSED [%s]: %s", pg_map.c_str(), path.c_str(), err.c_str());
        pg_poly = botnav::poly::Planner();
        return;
    }
    if (pg_poly.f.h.map != pg_map) {
        out_fmt("poly map %s: REFUSED, the file says it is for [%s]", pg_map.c_str(), pg_poly.f.h.map.c_str());
        pg_poly = botnav::poly::Planner();
        return;
    }
    pg_loaded = true;
    pg_why.clear();
    out_fmt("poly map %s: loaded [%s] us %lld budget %lld us debug %d %s", pg_map.c_str(), path.c_str(), micros() - t0,
            pg_budget.budget_us, pg_debug ? 1 : 0, pg_poly.identity().c_str());
    if (pg_poly.f.has_bnm1)
        out_fmt("poly map %s: bnm1 loaded rows %u", pg_map.c_str(), pg_poly.f.bnm1_rows);
    else if (pg_poly.f.bnm1_degraded)
        out_fmt("poly map %s: bnm1 warning (%s); filtered %u kCatch link(s), keeping .bna active",
                pg_map.c_str(), pg_poly.f.bnm1_warn.c_str(), pg_poly.filtered_kcatch_links());
    out_memory("after the polygon file");
    if (pg_poly.line_start_enabled()) trace_fastmove_poly_loaded();
}

// Q1: botnav_poly_project( pos, radius ) -> [ area, point, cell ]
void PLUTONIUM_CALLBACK fn_poly_project() {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("project")) return;
    Vec3 p;
    float radius = 0.0f;
    if (!arg_vec("poly_project", 0, &p)) { refuse("project", "bad arguments"); return; }
    if (arg_given(1) && !arg_num("poly_project", 1, &radius)) { refuse("project", "bad arguments"); return; }
    const botnav::poly::Projection pr = pg_poly.project(v3(p), radius);
    if (!pr.ok) { refuse("project", "off floor"); return; }
    pg_why.clear();
    Scr_MakeArray();
    item_int(static_cast<int>(pr.area));
    item_vec(pg_poly.cell_point(pr.cell));
    item_int(static_cast<int>(pr.cell));
    say("project", 0);
}

// Q2: self botnav_poly_route( from, to, opts, avoid ) -> [ cost_s, length_u, links ]; the route stays in self's slot
void PLUTONIUM_CALLBACK meth_poly_route(plutonium::sdk::types::entref ref) {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("route")) return;
    Slot* s = slot_of("route", ref);
    if (!s) return;
    Vec3 from, to;
    int opts = 0;
    std::string avoid_s;
    if (!arg_vec("poly_route", 0, &from) || !arg_vec("poly_route", 1, &to)) { refuse("route", "bad arguments"); return; }
    if (arg_given(2) && !arg_int("poly_route", 2, &opts)) { refuse("route", "bad arguments"); return; }
    if (arg_given(3) && !arg_str("poly_route", 3, &avoid_s)) { refuse("route", "bad arguments"); return; }
    // opts (planner.py): bits 0-3 and 16-19 the Q12 layers, 4 / 5 forbid crouch-only / prone-only
    // areas, 8-15 the largest link damage (0: 99). Any other bit is a wrong shape.
    if (opts < 0 || (static_cast<std::uint32_t>(opts) & ~botnav::poly::kOptsValid)) { refuse("route", "bad arguments"); return; }
    std::vector<std::uint32_t> avoid;
    std::string why;
    if (!parse_avoid(avoid_s, &avoid, &why)) { refuse("route", why); return; }
    budget_tick();
    if (!pg_budget.allow()) { budget_refuse("route"); return; }
    const long long t0 = micros();
    botnav::poly::SpeedCap cap;
    double cw = 0.0, cs = 0.0;
    if (read_client_speed_cap(ref.entnum, &cw, &cs)) {
        cap.max_walk = cw;
        cap.max_sprint = cs;
    }
    s->route = pg_poly.route(v3(from), v3(to), avoid, static_cast<std::uint32_t>(opts), cap);
    s->level = pg_level;
    const long long us = micros() - t0;
    frame_cost_add(us);
    pg_budget.spent(us);
    ++pg_routes;
    pg_route_us += us;
    if (us > pg_route_worst) pg_route_worst = us;
    if (!s->route.found) { pg_why = s->route.why; ++pg_refused; say("route", us); return; }
    ++pg_routes_found;
    pg_why.clear();
    int links = 0;
    for (const auto& st : s->route.steer) links += st.link ? 1 : 0;
    Scr_MakeArray();
    item_float(s->route.cost);
    item_float(s->route.plan_length);   // the plan's length, the same quantity Q4 answers
    item_int(links);
    say("route", us);
}

// Q3: self botnav_poly_next( pos, vel, ahead ) -> [ 0 ] | [ 1, point, area, stance ] |
//     [ 2, link, kind, takeoff, yaw, speed, speed_lo, speed_hi, runup, press_in, landing, stance, record ]
//     and, when ahead > 0, one more element: an array of up to `ahead` (<= 8) next points
void PLUTONIUM_CALLBACK meth_poly_next(plutonium::sdk::types::entref ref) {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("next")) return;
    Slot* s = slot_of("next", ref);
    if (!s) return;
    Vec3 pos{}, vel{};
    int ahead = 0;
    bool have_vel = false;
    if (!arg_vec("poly_next", 0, &pos)) { refuse("next", "bad arguments"); return; }
    if (arg_given(1)) { if (!arg_vec("poly_next", 1, &vel)) { refuse("next", "bad arguments"); return; } have_vel = true; }
    if (arg_given(2) && !arg_int("poly_next", 2, &ahead)) { refuse("next", "bad arguments"); return; }
    if (ahead < 0) ahead = 0;
    if (ahead > 8) ahead = 8;
    if (s->level != pg_level || !s->route.found) { refuse("next", "no route held"); return; }
    const botnav::poly::V3 v = v3(vel);
    const botnav::poly::Next n = pg_poly.route_next(s->route, v3(pos), have_vel ? &v : nullptr);
    // each move-on, its rule and the body's distance to the point it left (16 u / 48 u tuned by rule)
    if (pg_debug)
        for (const auto& a : n.advances)
            out_fmt("poly next ent %u t %d target %u %s rule %s dist %.1f dz %.1f", static_cast<unsigned>(ref.entnum),
                    level_time(), static_cast<unsigned>(a.target), a.link ? "link" : "walk",
                    botnav::poly::rule_name(a.rule), a.dist, a.dz);
    if (pg_debug && n.kind == botnav::poly::Next::kNone && n.why == "off route")
        out_fmt("poly next ent %u t %d off route at (%.0f,%.0f,%.0f)", static_cast<unsigned>(ref.entnum), level_time(),
                static_cast<double>(pos.x), static_cast<double>(pos.y), static_cast<double>(pos.z));
    if (n.kind == botnav::poly::Next::kNone) { refuse("next", n.why); return; }
    pg_why.clear();
    Scr_MakeArray();
    if (n.kind == botnav::poly::Next::kDone) {
        item_int(0);
    } else if (n.kind == botnav::poly::Next::kWalk) {
        item_int(1); item_vec(n.point); item_int(static_cast<int>(n.area)); item_int(n.stance);
    } else {
        item_int(2); item_int(static_cast<int>(n.link)); item_int(n.link_kind); item_vec(n.point);
        item_float(n.yaw); item_float(n.speed); item_float(n.speed_lo); item_float(n.speed_hi);
        item_float(n.runup); item_float(n.press_in); item_vec(n.land); item_int(n.stance);
        item_int(static_cast<int>(n.record));
    }
    if (ahead > 0) {
        Scr_MakeArray();
        for (const auto& p : pg_poly.ahead(s->route, static_cast<std::size_t>(ahead))) item_vec(p);
        Scr_AddArray();
    }
    say("next", 0);
}

// Q7-Q10: botnav_poly_get( what, id ). Step (a) answers "identity":
//     [ map, version, bake12, areas, portals, links, cells ]
void PLUTONIUM_CALLBACK fn_poly_get() {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("get")) return;
    std::string what;
    if (!arg_str("poly_get", 0, &what)) { refuse("get", "bad arguments"); return; }
    if (what == "area" || what == "link") {
        // Q8 / Q9: plain rows of the file (no reference planner needed)
        int id = -1;
        if (!arg_int("poly_get", 1, &id) || id < 0) { refuse("get", "bad arguments"); return; }
        if (what == "area") {
            botnav::poly::Planner::AreaInfo a;
            if (!pg_poly.area_info(static_cast<std::uint32_t>(id), &a)) { refuse("get", "unknown area"); return; }
            pg_why.clear();
            Scr_MakeArray();
            item_int(static_cast<int>(a.region)); item_int(static_cast<int>(a.stance));
            item_int(static_cast<int>(a.flags)); item_int(static_cast<int>(a.cells)); item_vec(a.rep);
            Scr_MakeArray();
            for (const auto& c : a.corners) item_vec(botnav::poly::V3{c.first, c.second, 0.0});
            Scr_AddArray();
        } else {
            const botnav::poly::Link* L = pg_poly.link_info(static_cast<std::uint32_t>(id));
            if (!L) { refuse("get", "unknown link"); return; }
            pg_why.clear();
            Scr_MakeArray();
            item_int(L->kind); item_vec(L->take[0]); item_vec(L->take[1]); item_vec(L->land[0]); item_vec(L->land[1]);
            item_float(L->vmin); item_float(L->vmax); item_float(L->heading); item_int(L->dmin); item_int(L->dmax);
            item_float(L->time_s); item_int(L->source); item_int(L->source == 1 ? static_cast<int>(L->record) : -1);
        }
        say("get", 0);
        return;
    }
    if (what == "link_meta") {
        // (navmesh v2): Option (B) BNM1 row [ meta_flags, targetCenter, ladderFaceNormal, catchZ, topLand ]
        int id = -1;
        if (!arg_int("poly_get", 1, &id) || id < 0) { refuse("get", "bad arguments"); return; }
        const botnav::poly::LinkMeta* M = pg_poly.link_meta_info(static_cast<std::uint32_t>(id));
        if (!M) { refuse("get", "unknown link"); return; }
        pg_why.clear();
        Scr_MakeArray();
        item_int(static_cast<int>(M->meta_flags));
        item_vec(botnav::poly::V3{M->target_x, M->target_y, 0.0});
        item_vec(botnav::poly::V3{M->norm_x, M->norm_y, 0.0});
        item_float(M->catch_z);
        item_vec(botnav::poly::V3{M->top_x, M->top_y, 0.0});
        say("get", 0);
        return;
    }
    if (what == "in" || what == "out") {
        // Q7 (planner.ports): [ more, [ other_area, p, q, one_way ] ... ], at most 16 rows in portal-table order; more
        // is 1 when the area has more than 16. "in" is the true in-degree.
        int id = -1;
        if (!arg_int("poly_get", 1, &id) || id < 0) { refuse("get", "bad arguments"); return; }
        std::vector<botnav::poly::Planner::PortRow> rows;
        bool more = false;
        if (!pg_poly.ports(what == "out", static_cast<std::uint32_t>(id), &rows, &more)) { refuse("get", "unknown area"); return; }
        pg_why.clear();
        Scr_MakeArray();
        item_int(more ? 1 : 0);
        for (const auto& row : rows) {
            Scr_MakeArray();
            item_int(static_cast<int>(row.other)); item_vec(row.p); item_vec(row.q); item_int(row.one_way);
            Scr_AddArray();
        }
        say("get", 0);
        return;
    }
    if (what != "identity") {
        refuse("get", "bad arguments");
        return;
    }
    pg_why.clear();
    const auto& h = pg_poly.f.h;
    Scr_MakeArray();
    item_str(h.map);
    item_int(static_cast<int>(h.version));
    item_str(botnav::poly::hex(h.bake, 6));
    item_int(static_cast<int>(h.counts[0]));
    item_int(static_cast<int>(h.counts[2]));
    item_int(static_cast<int>(h.counts[3]));
    item_int(static_cast<int>(h.counts[5]));
    say("get", 0);
}

// Q4: botnav_poly_dist( from, to, opts ) -> [ cost_s, length_u ] (draft 2a: one target a call). A from-point whose
// tree this frame already holds answers from it (microseconds, no budget); a new one builds a tree within the plan budget.
// A tree costs 4-5 ms at the median and up to 9.2 ms on Highrise, nearly the 10 ms frame budget: a reader
// wanting several from-points in one frame gets one tree a frame and the rest refused "plan budget". Ask every target
// from one point together, or accept a frame's latency per from-point.
void PLUTONIUM_CALLBACK fn_poly_dist() {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("dist")) return;
    Vec3 from, to;
    int opts = 0;
    if (!arg_vec("poly_dist", 0, &from) || !arg_vec("poly_dist", 1, &to)) { refuse("dist", "bad arguments"); return; }
    std::string avoid_s;
    if (arg_given(2) && !arg_int("poly_dist", 2, &opts)) { refuse("dist", "bad arguments"); return; }
    if (arg_given(3) && !arg_str("poly_dist", 3, &avoid_s)) { refuse("dist", "bad arguments"); return; }
    if (opts < 0 || (static_cast<std::uint32_t>(opts) & ~botnav::poly::kOptsValid)) { refuse("dist", "bad arguments"); return; }
    std::vector<std::uint32_t> avoid;
    std::string why;
    if (!parse_avoid(avoid_s, &avoid, &why)) { refuse("dist", why); return; }
    budget_tick();
    const botnav::poly::V3 a = v3(from), b = v3(to);
    const std::uint32_t o = static_cast<std::uint32_t>(opts);
    botnav::poly::Planner::Dist d;
    if (pg_poly.has_tree_for(a, o, avoid)) {
        d = pg_poly.distance(a, b, o, avoid);
    } else {
        if (!pg_budget.allow()) { budget_refuse("dist"); return; }
        const long long t0 = micros();
        d = pg_poly.distance(a, b, o, avoid);
        const long long us = micros() - t0;
        frame_cost_add(us);
        pg_budget.spent(us);
    }
    if (!d.ok) { refuse("dist", d.why); return; }
    pg_why.clear();
    Scr_MakeArray();
    item_float(d.cost);
    item_float(d.length);
    say("dist", 0);
}
// Q5: botnav_poly_near( pos, rmin, rmax, filter, seed ) -> up to 16 [ area, point ] (ascending by distance), or with
// a seed ONE [ area, point ] (planner.near). filter bits 0-3 the support classes (0: any), bit 8 plan
// distance in place of walk cost; bits 4-5 are not read yet; any other bit is a tag no file carries. Building the tree
// counts against the plan budget, as Q4's does.
void PLUTONIUM_CALLBACK fn_poly_near() {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("near")) return;
    Vec3 pos;
    float rmin = 0.0f, rmax = 0.0f;
    int filt = 0, seed = 0;
    if (!arg_vec("poly_near", 0, &pos) || !arg_num("poly_near", 1, &rmin) || !arg_num("poly_near", 2, &rmax)) {
        refuse("near", "bad arguments"); return;
    }
    if (arg_given(3) && !arg_int("poly_near", 3, &filt)) { refuse("near", "bad arguments"); return; }
    const bool seeded = arg_given(4);
    if (seeded && !arg_int("poly_near", 4, &seed)) { refuse("near", "bad arguments"); return; }
    if (filt < 0 || (filt & ~0x13F)) { refuse("near", "tag not in this file"); return; }
    budget_tick();
    const botnav::poly::V3 a = v3(pos);
    const bool kept = pg_poly.has_tree_for(a, 0, {}, botnav::poly::Planner::near_bound(static_cast<double>(rmax),
                                                                                        static_cast<std::uint32_t>(filt)));
    if (!kept && !pg_budget.allow()) { budget_refuse("near"); return; }
    const long long t0 = micros();
    const botnav::poly::Planner::Near r = pg_poly.nearby(a, static_cast<double>(rmin), static_cast<double>(rmax),
                                                       static_cast<std::uint32_t>(filt), seeded, static_cast<std::uint32_t>(seed));
    if (r.built || g_frame_cost_on) {
        const long long us = micros() - t0;
        frame_cost_add(us);
        if (r.built) pg_budget.spent(us);
    }
    if (!r.ok) { refuse("near", r.why); return; }
    pg_why.clear();
    Scr_MakeArray();
    if (seeded) {
        item_int(static_cast<int>(r.rows[0].area));
        item_vec(r.rows[0].point);
    } else {
        for (const auto& row : r.rows) {
            Scr_MakeArray();
            item_int(static_cast<int>(row.area));
            item_vec(row.point);
            Scr_AddArray();
        }
    }
    say("near", 0);
}

// Q12: botnav_poly_cost( layer, area, value ) -> 1: seconds added on ENTERING area on layer 0-7, read by Q2/Q4/Q13
// only when their opts name the layer (layers 0-3 opts bits 0-3, layers 4-7 bits 16-19); botnav_poly_cost( layer )
// clears the layer (planner.cost).
void PLUTONIUM_CALLBACK fn_poly_cost() {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("cost")) return;
    int layer = -1, area = -1;
    float value = 0.0f;
    if (!arg_int("poly_cost", 0, &layer)) { refuse("cost", "bad arguments"); return; }
    if (arg_given(1)) {
        if (!arg_int("poly_cost", 1, &area) || area < 0 || !arg_num("poly_cost", 2, &value)) { refuse("cost", "bad arguments"); return; }
    }
    std::string why;
    if (!pg_poly.set_cost(layer, area, static_cast<double>(value), &why)) { refuse("cost", why); return; }
    pg_why.clear();
    Scr_AddInt(1);
    say("cost", 0);
}

// Q13: botnav_poly_shape( from, to, opts, avoid, extra, mode ) -> [ cost_s, length_u, n, item0, ... ]: mode 0 the
// turn points, mode 1 the area ids, the first min(n, 64); mode 2 [ cost_s, length_u, n_points, n_areas, <= 32 points,
// <= 32 areas ]. cost and length are the whole route's, as Q2's. A FUNCTION: no slot, nothing kept, so a level thread
// may ask (planner.shape). extra is "area:seconds|x,..." (<= 64), added on entering for
// this call only; it is copied, never interned, and the answer holds numbers and vectors only, so nothing a call builds
// outlives it. One A* from Q2's plan budget, refused "plan budget" past it; a caller whose route was cut (n > 64) asks
// again from its last point.
void PLUTONIUM_CALLBACK fn_poly_shape() {
    if (!g_ready) return;
    using namespace polyg;
    if (!live("shape")) return;
    Vec3 from, to;
    int opts = 0, mode = 0;
    std::string avoid_s, extra_s;
    bool too_long = false;
    if (!arg_vec("poly_shape", 0, &from) || !arg_vec("poly_shape", 1, &to)) { refuse("shape", "bad arguments"); return; }
    if (arg_given(2) && !arg_int("poly_shape", 2, &opts)) { refuse("shape", "bad arguments"); return; }
    if (arg_given(3) && !arg_str("poly_shape", 3, &avoid_s)) { refuse("shape", "bad arguments"); return; }
    if (arg_given(4) && !arg_str_whole("poly_shape", 4, &extra_s, botnav::poly::kExtraChars, &too_long) && !too_long) {
        refuse("shape", "bad arguments"); return;
    }
    if (arg_given(5) && !arg_int("poly_shape", 5, &mode)) { refuse("shape", "bad arguments"); return; }
    // the reference's order: mode and opts, then avoid, then extra, then the route
    if (mode < 0 || mode > 2 || opts < 0 || (static_cast<std::uint32_t>(opts) & ~botnav::poly::kOptsValid)) {
        refuse("shape", "bad arguments"); return;
    }
    std::vector<std::uint32_t> avoid;
    std::string why;
    if (!parse_avoid(avoid_s, &avoid, &why)) { refuse("shape", why); return; }
    if (too_long) { refuse("shape", "bad extra"); return; }      // longer than kExtraChars: refused whole, never cut
    std::vector<std::pair<std::uint32_t, double>> extra;
    if (!pg_poly.parse_extra(extra_s, &extra, &why)) { refuse("shape", why); return; }
    budget_tick();
    if (!pg_budget.allow()) { budget_refuse("shape"); return; }
    const long long t0 = micros();
    const botnav::poly::Planner::Shape sh = pg_poly.shape(v3(from), v3(to), static_cast<std::uint32_t>(opts), avoid, extra);
    const long long us = micros() - t0;
    frame_cost_add(us);
    pg_budget.spent(us);
    ++pg_shapes;
    pg_shape_us += us;
    if (us > pg_shape_worst) pg_shape_worst = us;
    if (!sh.ok) { pg_why = sh.why; ++pg_refused; say("shape", us); return; }
    ++pg_shapes_found;
    pg_why.clear();
    Scr_MakeArray();
    item_float(sh.cost);
    item_float(sh.length);
    if (mode != 1) item_int(static_cast<int>(sh.pts.size()));
    if (mode != 0) item_int(static_cast<int>(sh.areas.size()));
    for (std::size_t i = 0; i < sh.pts_back(mode); ++i) item_vec(sh.pts[i]);
    for (std::size_t i = 0; i < sh.areas_back(mode); ++i) item_int(static_cast<int>(sh.areas[i]));
    say("shape", us);
}

// botnav_poly_why(): the last refusal's reason, or "" after a success. Not counted as a call.
void PLUTONIUM_CALLBACK fn_poly_why() {
    if (!g_ready) return;
    Scr_AddString(polyg::pg_why.c_str());
}

// C+ hygiene: botnav_poly_bind had zero GSC callers; keep the
// method registered unconditionally to preserve Plutonium builtin ABI / kRegistered.
void PLUTONIUM_CALLBACK meth_poly_bind(plutonium::sdk::types::entref) {
    if (!g_ready) return;
    polyg::refuse("bind", "removed");
}

// (navmesh v2): zero-adapter-churn botnav_op_v1 bridge (botnav_adapter.gsc untouched).
// - poly_link_meta_v1(id): returns [meta_flags, (tx,ty,0), (nx,ny,0), catch_z, (topx,topy,0)] or 0 on bad id/unloaded.
// - poly_v2_pick_v1(seq): lab-only round-robin L2 target picker (kCatch 3x weighted) returning [take, land, id, kind, meta] or 0.
bool trace_poly_dispatch(const std::string& op) {
    if (op.size() < 5 || std::memcmp(op.data(), "poly_", 5) != 0) return false;
    using namespace polyg;
    if (op == "poly_link_meta_v1") {
        int id = -1;
        if (!pg_loaded || nparams() < 2 || arg_type(1) != kTypeInt || (id = Scr_GetInt(1)) < 0) {
            Scr_AddInt(0);
            return true;
        }
        const botnav::poly::LinkMeta* M = pg_poly.link_meta_info(static_cast<std::uint32_t>(id));
        if (!M) {
            Scr_AddInt(0);
            return true;
        }
        Scr_MakeArray();
        item_int(static_cast<int>(M->meta_flags));
        item_vec(botnav::poly::V3{M->target_x, M->target_y, 0.0});
        item_vec(botnav::poly::V3{M->norm_x, M->norm_y, 0.0});
        item_float(M->catch_z);
        item_vec(botnav::poly::V3{M->top_x, M->top_y, 0.0});
        return true;
    }
    if (op == "poly_v2_pick_v1") {
        if (!pg_loaded) { Scr_AddInt(0); return true; }
        if (pg_v2_ex.empty()) {
            const auto& links = pg_poly.f.links;
            for (std::uint32_t i = 0; i < links.size(); ++i) {
                if (links[i].source != 2) continue;
                if (links[i].kind == botnav::poly::kCatch) {
                    for (int rep = 0; rep < 6; ++rep) pg_v2_ex.push_back(i);
                } else if (links[i].kind == botnav::poly::kJump || links[i].kind == botnav::poly::kRunJump) {
                    pg_v2_ex.push_back(i);
                }
            }
        }
        if (pg_v2_ex.empty()) { Scr_AddInt(0); return true; }
        int seq = 0;
        if (nparams() >= 2 && arg_type(1) == kTypeInt) seq = Scr_GetInt(1);
        const std::size_t slot = static_cast<std::size_t>(seq < 0 ? 0 : seq) % pg_v2_ex.size();
        const std::uint32_t lid = pg_v2_ex[slot];
        const botnav::poly::Link& L = pg_poly.f.links[lid];
        const botnav::poly::LinkMeta* M = pg_poly.link_meta_info(lid);
        Scr_MakeArray();
        item_vec(L.take[0]);
        item_vec(L.land[0]);
        item_int(static_cast<int>(lid));
        item_int(static_cast<int>(L.kind));
        item_int(M ? static_cast<int>(M->meta_flags) : 0);
        return true;
    }
    return false;
}

// Every name, unconditionally. kRegistered counts these as botnav::poly::kBuiltins; a count that moved here without
// that constant is said in the console, so the "N register calls made" line is never silently wrong.
void botnav_poly_register(plutonium::sdk::interfaces::gsc* gsc) {
    int n = 0;
    gsc->register_function("botnav_poly_project", fn_poly_project); ++n;
    gsc->register_method("botnav_poly_route", meth_poly_route); ++n;
    gsc->register_method("botnav_poly_next", meth_poly_next); ++n;
    gsc->register_function("botnav_poly_dist", fn_poly_dist); ++n;
    gsc->register_function("botnav_poly_near", fn_poly_near); ++n;
    gsc->register_function("botnav_poly_get", fn_poly_get); ++n;
    gsc->register_function("botnav_poly_cost", fn_poly_cost); ++n;
    gsc->register_function("botnav_poly_why", fn_poly_why); ++n;
    gsc->register_method("botnav_poly_bind", meth_poly_bind); ++n;
    gsc->register_function("botnav_poly_shape", fn_poly_shape); ++n;
    if (n != botnav::poly::kBuiltins)
        log_info("poly: " + std::to_string(n) + " register calls, but kBuiltins says " + std::to_string(botnav::poly::kBuiltins));
}
