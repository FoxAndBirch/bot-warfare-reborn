// botnav_black_box_rows.hpp -- Diagnostic trace record builders for game steps, players, rows, and events.
//
// Plain data in, the members of one line out. Nothing here reads the game. A value that isn't known is empty here and
// null in the file, never 0 or an empty text.
#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "botnav_black_box.hpp"
#include "botnav_black_box_rules.hpp"

namespace botbox {

struct V3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool operator==(const V3&) const = default;
};

// Helpers: one member each, and null if there's no value.
template <class T> Json& opt(Json& j, std::string_view key, const std::optional<T>& v) {
    return v ? j.i(key, static_cast<std::int64_t>(*v)) : j.null(key);
}
inline Json& opt_f(Json& j, std::string_view key, const std::optional<float>& v) { return v ? j.f(key, *v) : j.null(key); }
inline Json& opt_s(Json& j, std::string_view key, std::string_view v) { return v.empty() ? j.null(key) : j.s(key, v); }
inline Json& xyz(Json& j, std::string_view kx, std::string_view ky, std::string_view kz, const std::optional<V3>& v) {
    if (!v) return j.null(kx).null(ky).null(kz);
    return j.f(kx, v->x).f(ky, v->y).f(kz, v->z);
}
// An event's number. 0 means that there's none, so it's null.
inline Json& event(Json& j, std::string_view key, std::uint64_t seq) { return seq != 0u ? j.u(key, seq) : j.null(key); }

struct Time {
    std::uint32_t step = 0u;
    std::int32_t ms = 0;
    std::int64_t us = 0;
};

// Before a game step's players, events and rows. The times and counts are the step's before this one.
struct StepLine {
    Time t{};
    std::optional<std::int64_t> gap_us{}, work_us{}, rec_us{};
    std::uint32_t limit_route = 0u, limit_decode = 0u;
};
inline Json members(const StepLine& s) {
    Json j;
    j.u("step", s.t.step).i("ms", s.t.ms).i("us", s.t.us);
    opt(j, "gap_us", s.gap_us);
    opt(j, "work_us", s.work_us);
    opt(j, "rec_us", s.rec_us);
    j.u("limit_route", s.limit_route).u("limit_decode", s.limit_decode);
    return j;
}

// For the reader and the page only. No bot code may read it.
struct Player {
    int ent = -1;
    int team = 0;
    bool alive = false, bot = false;
    V3 pos{}, vel{};
    int health = 0;
};
inline Json members(std::uint32_t step, const std::vector<Player>& players) {
    Json j;
    j.u("step", step).list("p");
    for (const Player& p : players) {
        j.open_item('[').item(p.ent).item(p.team).item(p.alive ? 1 : 0).item(p.bot ? 1 : 0);
        for (const float v : {p.pos.x, p.pos.y, p.pos.z, p.vel.x, p.vel.y, p.vel.z}) j.item_f(v);
        j.item(p.health).close(']');
    }
    j.close(']');
    return j;
}

enum class Who : std::uint8_t { kNobody, kBrain, kScript, kPlant, kHazard, kRush, kMover, kFightLegs, kFastMove, kGame, kCount };
constexpr std::array<std::string_view, static_cast<std::size_t>(Who::kCount)> kWriterNames{
    "nobody", "brain", "script", "plant", "hazard", "rush", "mover", "fight_legs", "fastmove", "game"};
constexpr std::string_view writer_name(Who w) noexcept { return kWriterNames[static_cast<std::size_t>(w)]; }

// An objective, as the script sends it (the same fields as the stuck log's "obj").
struct ScoreLine {
    std::int32_t ms = 0;
    int slot = 0, kind = 0, owner = 0;
    float radius = 0.0f;
    std::uint32_t flags = 0u;
    V3 at{};
};
inline Json members(const ScoreLine& s) {
    Json j;
    j.i("ms", s.ms).i("slot", s.slot).i("kind", s.kind).i("owner", s.owner).f("radius", s.radius).u("flags", s.flags);
    return xyz(j, "x", "y", "z", s.at);
}

// One body step of one living bot, after the mover's step.
struct Row {
    std::uint32_t step = 0u;
    int bot = -1, life = 0;

    V3 pos{}, vel{};
    bool ground = false;
    std::uint32_t pm = 0u;
    int health = 0;
    std::uint32_t weapon = 0u;
    int weapon_state = 0;
    float ads = 0.0f, yaw = 0.0f, pitch = 0.0f;

    struct Want {
        bool has = false;
        std::uint32_t number = 0u;  // "seq" in the file: the goal's own number
        std::optional<V3> at{};
        std::optional<float> radius{};
        Who writer = Who::kNobody;
        std::optional<Rule> rule{};
        std::optional<int> intent{};
        std::string_view job{};     // only a job that the code really has
        std::optional<std::int32_t> job_since_ms{}, job_until_ms{};
        std::uint64_t ev = 0u;
    } want{};

    struct Way {
        std::uint32_t route = 0u, request = 0u;
        std::string_view state = "none";  // none, ok, not_found, put_off
        std::optional<std::uint32_t> for_number{};
        std::optional<V3> for_at{}, end{}, next{};
        std::optional<float> left{};
        std::string_view next_kind{};     // walk, link, done, off_route
        std::optional<std::uint32_t> link{};
        std::uint64_t ev = 0u;
    } way{};

    struct Order {
        int act = 0, status = 0;
        std::optional<Rule> rule{};
        std::optional<V3> at{};
        std::uint32_t flags = 0u;
        std::optional<float> top_speed{};
        std::optional<bool> result{};     // what the mover answered
        std::optional<Rule> plan_rule{};  // why it asked for a route in this step
        std::optional<std::uint32_t> route{};  // the number of the route that this step's order used, none without one
        bool stalled = false;
        std::optional<int> block{};       // the bot that the mover found in its way
        std::optional<V3> block_at{};     // where the mover thought it was, if that isn't its place in "players"
        std::uint64_t ev = 0u;
    } order{};

    struct Keys {
        bool known = false;
        int forward = 0, right = 0;
        std::uint32_t buttons = 0u;
    } keys{};

    struct Fight {
        std::optional<int> target{};
        bool sees = false;
        std::optional<std::int32_t> last_ms{};
    } fight{};

    struct Facts {
        std::uint32_t busy = 0u, wait = 0u;
        std::vector<std::string_view> parts{};
        std::optional<bool> plant{}, defuse{}, remote{}, linked{};
        bool throwing = false;
        int link_kind = 0;
        std::optional<std::int32_t> link_since_ms{};
    } state{};

    // Recorder v2 X-Ray fields (zero heap allocations, default-initialized for backward compat).
    struct Gaze {
        std::optional<int> tier{};          // BodyPlanner aim_plan.view_tier
        std::optional<int> mode{};          // in.look_mode
        std::string_view src{};             // winning GazeSource name (gaze_src_name)
        std::optional<int> attn_p{};        // AttentionFocus::Priority
        bool pre_ads = false;
        bool rear_cap = false;
        std::optional<int> lost_hold_ms{};  // final in.lost_hold_ms
        std::optional<V3> look{};           // final look_pt -> lx, ly, lz
    } gaze{};

    struct Posture {
        std::optional<int> stance_in{};     // kStanceNames (0=stand, 1=crouch, 2=prone)
        std::optional<int> stance_eff{};    // kStanceNames
        bool hold_crouch = false;
        bool hold_prone = false;
        std::string_view stance_src{};
        std::optional<int> pace_in{};       // kPaceNames (0=walk, 1=sprint, 2=careful)
        std::optional<int> pace_eff{};      // kPaceNames
        std::string_view pace_src{};
        std::string_view fm_src{};          // final post-tbag FastMove owner (fm_src_name)
        std::optional<int> fm_act{};        // kActNames (0=stand, 1=walk, 2=program)
    } posture{};

    struct Cues {
        std::optional<int> lost_kind{};     // botlost::Kind
        std::optional<int> ear_kind{};      // bothear cue kind
        bool nm = false;                    // near-miss active
        std::optional<int> fs_ch{};         // botforesight::AttnChannel
        std::optional<float> fs_score{};    // botforesight primary threat score
        bool fs_pause = false;              // botforesight pause active
        bool dmg_alert = false;             // damage alert active
    } cues{};
};

inline Json members(const Row& r) {
    const auto rule = [](Json& j, std::string_view key, const std::optional<Rule>& v) {
        return v ? j.s(key, info(*v).id) : j.null(key);
    };
    Json j;
    j.u("step", r.step).i("bot", r.bot).i("life", r.life);
    xyz(j, "x", "y", "z", r.pos);
    xyz(j, "vx", "vy", "vz", r.vel);
    j.b("ground", r.ground).u("pm", r.pm).i("hp", r.health).u("weapon", r.weapon).i("wstate", r.weapon_state);
    j.f("ads", r.ads).f("yaw", r.yaw).f("pitch", r.pitch);

    j.open("want").b("has", r.want.has).u("seq", r.want.number);
    xyz(j, "x", "y", "z", r.want.at);
    opt_f(j, "r", r.want.radius);
    j.s("writer", writer_name(r.want.writer));
    rule(j, "rule", r.want.rule);
    opt(j, "intent", r.want.intent);
    opt_s(j, "job", r.want.job);
    opt(j, "job_since_ms", r.want.job_since_ms);
    opt(j, "job_until_ms", r.want.job_until_ms);
    event(j, "ev", r.want.ev).close('}');

    j.open("way").u("route", r.way.route).u("req", r.way.request).s("state", r.way.state);
    opt(j, "for_seq", r.way.for_number);
    xyz(j, "for_x", "for_y", "for_z", r.way.for_at);
    xyz(j, "end_x", "end_y", "end_z", r.way.end);
    opt_f(j, "left", r.way.left);
    xyz(j, "nx", "ny", "nz", r.way.next);
    opt_s(j, "nkind", r.way.next_kind);
    opt(j, "link", r.way.link);
    event(j, "ev", r.way.ev).close('}');

    j.open("order").i("act", r.order.act).i("status", r.order.status);
    rule(j, "rule", r.order.rule);
    xyz(j, "x", "y", "z", r.order.at);
    j.u("flags", r.order.flags);
    opt_f(j, "top", r.order.top_speed);
    opt(j, "result", r.order.result);
    rule(j, "plan_rule", r.order.plan_rule);
    opt(j, "route", r.order.route);
    j.b("stall", r.order.stalled);
    opt(j, "block", r.order.block);
    if (r.order.block_at) xyz(j, "block_x", "block_y", "block_z", r.order.block_at);
    event(j, "ev", r.order.ev).close('}');

    j.open("keys").b("known", r.keys.known);
#ifdef BOX_MUTANT_UNKNOWN_KEYS_AS_ZERO
    j.i("fwd", r.keys.forward).i("right", r.keys.right).u("buttons", r.keys.buttons);
#else
    if (r.keys.known) {
        j.i("fwd", r.keys.forward).i("right", r.keys.right).u("buttons", r.keys.buttons);
    } else {
        j.null("fwd").null("right").null("buttons");
    }
#endif
    j.close('}');

    j.open("fight");
    opt(j, "target", r.fight.target);
    j.b("sees", r.fight.sees);
    opt(j, "last_ms", r.fight.last_ms).close('}');

    j.open("state").u("busy", r.state.busy).u("wait", r.state.wait).list("parts");
    for (const std::string_view p : r.state.parts) j.item_s(p);
    j.close(']');
    opt(j, "plant", r.state.plant);
    opt(j, "defuse", r.state.defuse);
    j.b("throw", r.state.throwing);
    opt(j, "remote", r.state.remote);
    opt(j, "linked", r.state.linked);
    j.i("link_kind", r.state.link_kind);
    opt(j, "link_since_ms", r.state.link_since_ms).close('}');

    j.open("gaze");
    opt(j, "tier", r.gaze.tier);
    opt(j, "mode", r.gaze.mode);
    opt_s(j, "src", r.gaze.src);
    opt(j, "attn_p", r.gaze.attn_p);
    j.b("pre_ads", r.gaze.pre_ads).b("rear_cap", r.gaze.rear_cap);
    opt(j, "lost_hold_ms", r.gaze.lost_hold_ms);
    xyz(j, "lx", "ly", "lz", r.gaze.look).close('}');

    j.open("posture");
    opt(j, "stance_in", r.posture.stance_in);
    opt(j, "stance_eff", r.posture.stance_eff);
    j.b("hold_crouch", r.posture.hold_crouch).b("hold_prone", r.posture.hold_prone);
    opt_s(j, "stance_src", r.posture.stance_src);
    opt(j, "pace_in", r.posture.pace_in);
    opt(j, "pace_eff", r.posture.pace_eff);
    opt_s(j, "pace_src", r.posture.pace_src);
    opt_s(j, "fm_src", r.posture.fm_src);
    opt(j, "fm_act", r.posture.fm_act).close('}');

    j.open("cues");
    opt(j, "lost_kind", r.cues.lost_kind);
    opt(j, "ear_kind", r.cues.ear_kind);
    j.b("nm", r.cues.nm);
    opt(j, "fs_ch", r.cues.fs_ch);
    opt_f(j, "fs_score", r.cues.fs_score);
    j.b("fs_pause", r.cues.fs_pause).b("dmg_alert", r.cues.dmg_alert).close('}');
    return j;
}

// A value as an event saves it: its members for the file, and its bits for the table.
struct Value {
    Json json{};
    Key key{};
};

constexpr std::uint32_t bits(float v) noexcept { return std::bit_cast<std::uint32_t>(v); }

// number 0 is a knife rush: the place tells those apart. The first bits say which kind of value it is, so that no goal
// looks like "nothing" (an empty key).
inline Value goal_value(std::uint32_t number, const V3& at, float radius) {
    Value v;
    v.json.u("seq", number).f("x", at.x).f("y", at.y).f("z", at.z).f("r", radius);
#ifdef BOX_MUTANT_TWO_RUSHES_ARE_THE_SAME
    v.key = {1u, number, 0u, 0u, 0u, bits(radius)};
#else
    v.key = {1u, number, bits(at.x), bits(at.y), bits(at.z), bits(radius)};
#endif
    return v;
}
inline Value request_value(std::uint32_t request) {
    Value v;
    v.json.u("req", request);
    v.key = {2u, request};
    return v;
}
// end and for_number: where it ends, and the goal it's for. Null for a route without them.
inline Value route_value(std::uint32_t route, std::uint32_t for_number, const std::optional<V3>& end) {
    Value v;
    v.json.u("id", route).u("for_seq", for_number);
    xyz(v.json, "end_x", "end_y", "end_z", end);
    v.key = {3u, route};
    return v;
}
// The same order in the next step has the same target, so it's no new event while it walks to the same point.
inline Value order_value(int act, int status, std::uint32_t flags, const std::optional<V3>& at) {
    Value v;
    v.json.i("act", act).i("status", status).u("flags", flags);
    xyz(v.json, "x", "y", "z", at);
    v.key = {4u, static_cast<std::uint32_t>(act), static_cast<std::uint32_t>(status), flags};
    if (at) {
        v.key[4] = bits(at->x);
        v.key[5] = bits(at->y);
        v.key[6] = bits(at->z);
        v.key[7] = 1u;
    }
    return v;
}

// A value that a decision used, and the event that wrote it. ev 0: not known from here, so the reader looks for an
// earlier event with this value, or says that the link is unclear.
struct Used {
    Field field = Field::kGoal;
    std::uint64_t ev = 0u;
    Json json{};
};

struct Event {
    Time t{};
    int bot = -1, life = 0;
    Field field = Field::kGoal;
    const Value* before = nullptr;  // null: nothing before
    const Value* after = nullptr;   // null: nothing now
    std::uint64_t prev = 0u;        // the last event of this field in this life
    std::uint64_t decision = 0u;    // only for a goal: the brain's "decision" line that it came from
    Who writer = Who::kNobody;
    const Values* values = nullptr;
    std::vector<Used> used{};
};

inline Json members(const Event& e) {
    Json j;
    j.u("step", e.t.step).i("ms", e.t.ms).i("us", e.t.us).i("bot", e.bot).i("life", e.life);
    j.s("field", kFieldNames[static_cast<std::size_t>(e.field)]);
    j.object("old", e.before ? &e.before->json : nullptr).object("new", e.after ? &e.after->json : nullptr);
    event(j, "prev", e.prev);
    if (e.field == Field::kGoal) event(j, "decision", e.decision);
    j.s("writer", writer_name(e.writer));
    if (e.values) {
        j.s("rule", info(e.values->rule()).id).object("values", &e.values->json());
    } else {
        j.null("rule").null("values");
    }
    // The reader refuses a file with an event whose rule or values aren't the ones from the list.
    if (!e.values || !e.values->ok()) j.b("wrong", true);
    j.open("used");
    for (const Used& u : e.used) {
        Json one;
        event(one, "ev", u.ev);
        one.object("value", &u.json);
        j.object(kFieldNames[static_cast<std::size_t>(u.field)], &one);
    }
    j.close('}');
    return j;
}

// Writes an event and remembers it, as one step, so that neither can be forgotten. Returns its number, or 0.
// used: the fields whose values this decision really used, and those values. It looks up the events that wrote them.
inline std::uint64_t record(Writer& w, Table& table, Event e, const std::vector<std::pair<Field, const Value*>>& used = {}) {
    if (!w.on()) return 0u;
    for (const auto& [field, value] : used) {
        if (value) e.used.push_back(Used{field, table.wrote_it(e.bot, field, value->key), value->json});
    }
    e.prev = table.last(e.bot, e.field);
    const std::uint64_t seq = w.put(Kind::kEvent, members(e));
#ifndef BOX_MUTANT_FORGETS_THE_EVENT
    table.wrote(e.bot, e.field, e.after ? e.after->key : Key{}, seq);
#endif
    return seq;
}

// Before a bot's row: if this field's value has no event, this writes an "unknown" line and remembers it, so it's
// reported only once. Returns true if it did.
inline bool note_unknown(Writer& w, Table& table, const Time& t, int bot, int life, Field field, const Value* now) {
    const Key key = now ? now->key : Key{};
    if (!w.on() || !table.unknown(bot, field, key)) return false;
    Json j;
    j.u("step", t.step).i("ms", t.ms).i("us", t.us).i("bot", bot).i("life", life);
    j.s("field", kFieldNames[static_cast<std::size_t>(field)]);
    event(j, "prev", table.last(bot, field)).object("after", now ? &now->json : nullptr);
    table.wrote(bot, field, key, w.put(Kind::kUnknown, j));
    return true;
}

}  // namespace botbox
