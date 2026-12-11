// botnav_black_box_step.hpp -- Per-bot step rule attribution and linking for diagnostic traces.
//
// The glue calls this only while the black box records. It gets plain values: the goal with its setter's name, the
// mover's StepTrace, each route request with its answer, and the order with what the mover answered. It reads
// nothing from the game and changes nothing. No decision reads it.
//
// For each bot's step, in this order: goal(), then asked() and answered() inside the mover's step, then order() and row().
#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "botnav_black_box_rows.hpp"
#include "botnav_corridor.hpp"

namespace botbox {

inline V3 v3(const botcorridor::Vec3f& v) noexcept { return V3{v.x, v.y, v.z}; }

// A value that may not be known or compared. Then it's null.
template <class T> Values& maybe(Values& v, std::string_view key, const std::optional<T>& x) {
    return x ? v.i(key, static_cast<std::int64_t>(*x)) : v.null(key);
}
inline Values& not_negative(Values& v, std::string_view key, std::int32_t x) { return x >= 0 ? v.i(key, x) : v.null(key); }

// ------------------------------------------------------------------------------------------------ Goals
struct GoalFacts {
    std::optional<int> intent{}, zone{};         // the brain's
    std::optional<int> target{}, clip{}, stock{};  // a knife or shield rush
    bool shield = false, alive = true, remote = false;
};
inline Values goal_values(Rule rule, const GoalFacts& f) {
    Values v(rule);
    switch (rule) {
        case Rule::kGoalBrain:
        case Rule::kGoalBrainFallback:
        case Rule::kGoalBrainHold: maybe(v, "intent", f.intent); break;
        case Rule::kGoalBrainEmpty:
            maybe(v, "intent", f.intent);
            maybe(v, "zone", f.zone);
            break;
        case Rule::kGoalRush:
            maybe(v, "target", f.target);
            maybe(v, "clip", f.clip);
            maybe(v, "stock", f.stock);
            v.i("shield", f.shield ? 1 : 0);
            break;
        case Rule::kGoalDead: v.i("alive", f.alive ? 1 : 0).i("remote", f.remote ? 1 : 0); break;
        default: break;
    }
    return v;
}

// The rule for a valid decision of the brain. Reason 0 is only possible with an empty goal (checks 9.8). Reason 8 with the
// default radius is the fallback, and a real hunt has another one (9.7), until the brain says so itself.
inline Rule brain_rule(int intent, bool moves, float radius) noexcept {
    if (intent == 0) return Rule::kGoalBrainEmpty;
    if (!moves) return Rule::kGoalBrainHold;
#ifndef BOX_MUTANT_EVERY_HUNT_IS_REAL
    if (intent == 8 && radius == 32.0f) return Rule::kGoalBrainFallback;
#else
    (void)radius;
#endif
    return Rule::kGoalBrain;
}

// ------------------------------------------------------------------------------------------------ Routes
// Why it asked. of: the event of the request that was put off, 0 if it isn't known.
inline Values request_values(const botcorridor::PlanCause& c, std::uint64_t of) {
    using botcorridor::PlanWhy;
    switch (c.why) {
        case PlanWhy::kLinkFailed: return Values(Rule::kReqLinkFailed).i("link", c.link_id);
        case PlanWhy::kOffRoute: return Values(Rule::kReqOffRoute).i("replans", c.replans).i("free", c.free ? 1 : 0);
        case PlanWhy::kStall: return Values(Rule::kReqStall).i("still_ms", c.still_ms).i("limit_ms", c.limit_ms);
        case PlanWhy::kJam:
            return Values(Rule::kReqJam).i("still_ms", c.still_ms).i("limit_ms", c.limit_ms).i("block", c.block);
        case PlanWhy::kGoalInAir: return Values(Rule::kReqGoalInAir);
        case PlanWhy::kJumpFailsafe: return Values(Rule::kReqJumpFailsafe);
        case PlanWhy::kDeferredAgain: {
            Values v(Rule::kReqDeferredAgain);
            if (of != 0u) return v.i("of", static_cast<std::int64_t>(of));
            return v.null("of");
        }
        case PlanWhy::kNewGoal: return Values(Rule::kReqNewGoal);
        case PlanWhy::kNone:
        case PlanWhy::kCount: break;
    }
    // The mover gives a reason for each request. If it doesn't, the missing value marks the event as wrong.
    return Values(Rule::kReqDeferredAgain);
}

// How the glue's route planner ended.
enum class RouteEnd : std::uint8_t { kFound, kNoFloorStart, kNoFloorGoal, kAirborne, kPutOffTime, kNotFound };
struct Answer {
    RouteEnd end = RouteEnd::kNotFound;
    float length = 0.0f;
    std::uint32_t points = 0u;
    std::optional<V3> route_end{};
    std::int64_t used_us = 0, limit_us = 0;  // kPutOffTime
    std::string_view why{};                  // kNotFound: the search's reason
    Key print{};                             // what the bot's route slot holds after the call: see row()
};
inline bool put_off(RouteEnd e) noexcept { return e == RouteEnd::kAirborne || e == RouteEnd::kPutOffTime; }
inline Values answer_values(const Answer& a) {
    switch (a.end) {
        case RouteEnd::kFound: return Values(Rule::kRouteFound).f("length", a.length).i("points", a.points);
        case RouteEnd::kNoFloorStart: return Values(Rule::kRouteNoFloorStart);
        case RouteEnd::kNoFloorGoal: return Values(Rule::kRouteNoFloorGoal);
        case RouteEnd::kAirborne: return Values(Rule::kRouteAirborne);
        case RouteEnd::kPutOffTime:
            return Values(Rule::kRoutePutOffTime).i("used_us", a.used_us).i("limit_us", a.limit_us);
        case RouteEnd::kNotFound: break;
    }
    Values v(Rule::kRouteNotFound);
    return a.why.empty() ? v.null("why") : v.s("why", a.why);
}

// ------------------------------------------------------------------------------------------------ Orders
struct OrderFacts {
    std::uint32_t goal_active = 0u;
    std::uint32_t request = 0u;       // this bot's last request
    bool fight_step = false;          // fight legs' sidestep replaced the mover's stop
    float bias_x = 0.0f, bias_y = 0.0f;
    bool decode_put_off = false;      // in this step, a stored jump was put off by its time limit
    std::int64_t decode_used_us = 0, decode_limit_us = 0;
};

constexpr std::string_view bad_path_name(botcorridor::BadPathWhy w) noexcept {
    using botcorridor::BadPathWhy;
    switch (w) {
        case BadPathWhy::kNoRoute: return "no_route";
        case BadPathWhy::kOffRoute: return "off_route";
        case BadPathWhy::kStill: return "still";
        case BadPathWhy::kReplansUsed: return "replans_used";
        case BadPathWhy::kNone:
        case BadPathWhy::kCount: break;
    }
    return {};
}

inline Values order_values(const botcorridor::StepTrace& t, const OrderFacts& f) {
    using botcorridor::OrderWhy;
    if (f.fight_step) return Values(Rule::kOrderFightStep);
    const auto arrival = [&t](Rule rule) {
        const botcorridor::ArriveValues& a = t.arrive;
        return Values(rule).f("dist", a.dist).f("dz", a.dz).f("radius", a.radius).f("dz_limit", a.dz_limit)
            .i("ground", a.ground ? 1 : 0).f("speed", a.speed).i("brake_ms", a.brake_ms);
    };
    switch (t.order) {
        case OrderWhy::kNoGoal: return Values(Rule::kOrderNoGoal).i("goal_active", f.goal_active);
        case OrderWhy::kArrived: return arrival(Rule::kOrderArrived);
        case OrderWhy::kBrake: return arrival(Rule::kOrderBrake);
        case OrderWhy::kYieldFight: return Values(Rule::kOrderYieldFight).i("has_target", 1);
        case OrderWhy::kHeldLink: return Values(Rule::kOrderHeldLink).i("link", t.link_id);
        case OrderWhy::kWaitRoute: return Values(Rule::kOrderWaitRoute).i("req", f.request);
        case OrderWhy::kWaitReplanOffRoute:
            return Values(Rule::kOrderWaitReplanOffRoute).i("replans", t.replan.replans).i("limit", botcorridor::kMaxReplans);
        case OrderWhy::kWaitReplanStall:
            return Values(Rule::kOrderWaitReplanStall).i("still_ms", t.replan.still_ms).i("limit_ms", t.replan.limit_ms);
        case OrderWhy::kWaitReplanJam:
            return Values(Rule::kOrderWaitReplanJam).i("still_ms", t.replan.still_ms).i("limit_ms", t.replan.limit_ms)
                .i("block", t.replan.block);
        case OrderWhy::kWaitReplanLink: return Values(Rule::kOrderWaitReplanLink).i("link", t.replan.link_id);
        case OrderWhy::kBadPath: {
            const botcorridor::BadPathValues& b = t.bad_path;
            Values v(Rule::kOrderBadPath);
            const std::string_view why = bad_path_name(b.why);
            why.empty() ? v.null("why") : v.s("why", why);
            not_negative(v, "still_ms", b.still_ms);
            not_negative(v, "still_limit_ms", b.still_limit_ms);
            not_negative(v, "replans", b.replans);
            not_negative(v, "replans_limit", b.replans_limit);
            // Only compared together with the time.
            return b.still_ms >= 0 ? v.i("stall_replan", b.stall_replan ? 1 : 0) : v.null("stall_replan");
        }
        case OrderWhy::kWalk: return Values(Rule::kOrderWalk);
        case OrderWhy::kWalkStraight:
            return Values(Rule::kOrderWalkStraight).f("dist", t.arrive.dist).f("dz", t.arrive.dz).f("radius", t.arrive.radius);
        case OrderWhy::kSidestepBlock: return Values(Rule::kOrderSidestepBlock).i("block", t.block).i("side", t.side);
        case OrderWhy::kBias: return Values(Rule::kOrderBias).f("bias_x", f.bias_x).f("bias_y", f.bias_y);
        case OrderWhy::kLink:
#ifndef BOX_MUTANT_HIDES_THE_DECODE_LIMIT
            if (f.decode_put_off) {
                return Values(Rule::kOrderLinkDecodeLimit).i("link", t.link_id).i("link_kind", t.link_kind)
                    .i("used_us", f.decode_used_us).i("limit_us", f.decode_limit_us);
            }
#endif
            return Values(Rule::kOrderLink).i("link", t.link_id).i("link_kind", t.link_kind).i("phase", t.link_phase);
        case OrderWhy::kProgram: return Values(Rule::kOrderProgram).i("link", t.link_id).i("link_kind", t.link_kind);
        case OrderWhy::kLadder: return Values(Rule::kOrderLadder);
        case OrderWhy::kImpromptuAir:
            return Values(Rule::kOrderImpromptuAir).i("air_ms", t.air_ms).i("limit_ms", botcorridor::kImpromptuAirFailsafeMs);
        case OrderWhy::kNoCase:
        case OrderWhy::kNone:
        case OrderWhy::kCount: break;
    }
    return Values(Rule::kOrderNoCase).i("next_kind", t.next_kind);
}

// ------------------------------------------------------------------------------------------------ A bot's step
// Writes the events of each bot's step, and its row at the end. Only used while the writer is on.
class Steps {
public:
    explicit Steps(Writer& w) : w_(&w) {}

    // Before anything else of this bot's step. spawn: a number that changes at each spawn. True if a new life starts: its
    // "life" line is written here. print: what the bot's route slot holds then, maybe still a route from its last life.
    bool begin(const Time& t, int bot, std::int32_t spawn, int team, const V3& at, const Key& print = {}) {
        if (!valid(bot)) return false;
        Bot& b = me(bot);
        b.t = t;
        b.asked = false;  // also if its last step stopped at a fault before its row
        if (b.life > 0 && b.spawn == spawn) return false;
        const int number = b.life + 1;
        b = Bot{};
        b.t = t;
        b.life = number;
        b.spawn = spawn;
        b.print = print;
        table_.new_life(bot);
        Json j = head(t, bot);
        j.i("team", team);
        w_->put(Kind::kLife, xyz(j, "x", "y", "z", at));
        return true;
    }

    // The goal that the mover gets: none, or its number, place and radius. The setter named the rule and the writer.
    void goal(int bot, const std::optional<Value>& now, Who who, const Values& why, std::uint64_t decision = 0u) {
        if (!valid(bot)) return;
        Bot& b = me(bot);
        b.goal_rule = why.rule();
        b.goal_who = who;
        change(bot, Field::kGoal, b.goal, now, who, why, {}, decision);
    }

    // Inside the mover's step, right before the route planner is called.
    void asked(int bot, const botcorridor::PlanCause& why) {
        if (!valid(bot)) return;
        Bot& b = me(bot);
        ++b.request_number;
        b.asked = true;
        b.plan_rule = request_values(why, b.put_off_request).rule();
        change(bot, Field::kRequest, b.request, request_value(b.request_number), Who::kMover,
               request_values(why, b.put_off_request), {{Field::kGoal, b.goal ? &*b.goal : nullptr}});
    }

    // Right after it: the answer. A found route replaces the current one, and a search without a route ends it. If it
    // was put off, nothing changes, but it's still an event.
    void answered(int bot, const Answer& a) {
        if (!valid(bot)) return;
        Bot& b = me(bot);
        const Values why = answer_values(a);
        std::optional<Value> to = b.route;
        if (a.end == RouteEnd::kFound) {
            ++b.found_number;
            b.route_number = b.found_number;
            b.route_for = b.goal;
            b.route_end = a.route_end;
            to = route_value(b.route_number, b.goal ? b.goal->key[1] : 0u, a.route_end);
        } else if (!put_off(a.end)) {
            b.route_number = 0u;
            b.route_for.reset();
            b.route_end.reset();
            to.reset();
        }
        b.print = a.print;
        b.way_state = a.end == RouteEnd::kFound ? "ok" : put_off(a.end) ? "put_off" : "not_found";
#ifndef BOX_MUTANT_FORGETS_THE_PUT_OFF_REQUEST
        b.put_off_request = put_off(a.end) ? table_.last(bot, Field::kRequest) : 0u;
#endif
        write(bot, Field::kRoute, b.route, to, Who::kMover, why,
              {{Field::kGoal, b.goal ? &*b.goal : nullptr}, {Field::kRequest, b.request ? &*b.request : nullptr}}, 0u);
    }

    // After the mover's step: what it ordered, and why. A change of the order, its status or its rule is an event, and so
    // is giving up or arriving for another goal.
    void order(int bot, const botcorridor::StepTrace& trace, const botcorridor::CorridorOut& out, const OrderFacts& f,
               Who who = Who::kMover) {
        if (!valid(bot)) return;
        Bot& b = me(bot);
        const Values why = order_values(trace, f);
        const bool walks = out.move_action == botcorridor::MOVE_SET_TARGET;
        const std::optional<V3> at = walks ? std::optional<V3>(v3(out.move_target)) : std::nullopt;
        const Value now = order_value(static_cast<int>(out.move_action), static_cast<int>(out.goal_status),
                                      walks ? out.move_flags : 0u, at);
#ifndef BOX_MUTANT_ONLY_A_NEW_TARGET_IS_AN_EVENT
        const bool new_rule = !b.order_rule || *b.order_rule != why.rule();
#else
        const bool new_rule = false;
#endif
        b.order_rule = why.rule();
        // It gives up or arrives once for each goal, and says so in every step until it gets another one. So the same
        // answer for another goal is a new event, even if nothing else in the order has changed. Only a knife rush always
        // has number 0: if it gives up again without a route, it also asked for one in the same step. LIMIT: if a rush
        // arrives again, there's no new event.
        [[maybe_unused]] const bool ends = why.rule() == Rule::kOrderBadPath || why.rule() == Rule::kOrderArrived;
        const std::uint32_t number = b.goal ? b.goal->key[1] : 0u;
#if defined(BOX_MUTANT_TWO_GIVE_UPS_ARE_ONE)
        const bool new_answer = ends && b.asked && number == 0u;
#elif defined(BOX_MUTANT_REPEATS_THE_SAME_ANSWER)
        const bool new_answer = ends;
#elif defined(BOX_MUTANT_A_RUSH_GIVES_UP_ONCE)
        const bool new_answer = ends && number != b.order_goal;
#else
        const bool new_answer = ends && (number != b.order_goal || b.asked);
#endif
        b.order_goal = number;
        // The route that this order used: only if it follows one.
        using botcorridor::OrderWhy;
        const bool on_route = !f.fight_step && (trace.order == OrderWhy::kWalk || trace.order == OrderWhy::kSidestepBlock ||
                                                trace.order == OrderWhy::kBias || trace.order == OrderWhy::kLink ||
                                                trace.order == OrderWhy::kProgram || trace.order == OrderWhy::kHeldLink);
        b.order_route = on_route ? b.route_number : 0u;
        const std::vector<std::pair<Field, const Value*>> used{
            {Field::kGoal, b.goal ? &*b.goal : nullptr}, {Field::kRoute, on_route && b.route ? &*b.route : nullptr}};
        if (new_rule || new_answer) {
            write(bot, Field::kOrder, b.order, now, who, why, used, 0u);
        } else {
            change(bot, Field::kOrder, b.order, now, who, why, used, 0u);
        }
        b.act = static_cast<int>(out.move_action);
        b.status = static_cast<int>(out.goal_status);
        b.order_at = at;
        b.order_flags = walks ? out.move_flags : 0u;
        b.block = trace.block >= 0 ? std::optional<int>(trace.block) : std::nullopt;
        b.block_at = trace.block >= 0 ? std::optional<V3>(v3(trace.block_at)) : std::nullopt;
    }

    // At the end of the bot's step. r has what only the glue knows. The rest is filled in here: the goal, the route and
    // the order, and their events.
    // block_place: where the bot in its way really is, from this step's "players" line.
    // print: what the bot's route slot holds now. If that's not what it held after its last answer, something else
    // changed it (the script's route builtin could), so the route has an unknown writer. Not given: it isn't checked.
    // The cursor, so the next point, isn't part of it: the mover moves that on in each step.
    void row(int bot, Row r, const std::optional<V3>& block_place = std::nullopt,
             const std::optional<Key>& print = std::nullopt) {
        if (!valid(bot)) return;
        Bot& b = me(bot);
#ifndef BOX_MUTANT_TRUSTS_THE_ROUTE_SLOT
        if (print && *print != b.print) {
            b.print = *print;
            b.route_number = 0u;
            b.route_for.reset();
            b.route_end.reset();
            b.route = Value{};
            b.route->json.null("id");
            b.route->key = *print;
            b.route->key[0] = 5u;  // no value of ours has this kind
        }
#else
        (void)print;
#endif
        for (const auto& [field, now] : {std::pair{Field::kGoal, &b.goal}, std::pair{Field::kRequest, &b.request},
                                         std::pair{Field::kRoute, &b.route}, std::pair{Field::kOrder, &b.order}}) {
            note_unknown(*w_, table_, b.t, bot, b.life, field, *now ? &**now : nullptr);
        }
        r.step = b.t.step;
        r.bot = bot;
        r.life = b.life;
        r.want.has = b.goal.has_value();
        r.want.number = b.goal ? b.goal->key[1] : 0u;
        r.want.writer = b.goal_who;
        r.want.rule = b.goal_rule;
        r.want.ev = table_.last(bot, Field::kGoal);
        if (b.goal) {
            r.want.at = place(*b.goal, 2u);
            r.want.radius = std::bit_cast<float>(b.goal->key[5]);
        }
        r.way.route = b.route_number;
        r.way.request = b.request_number;
        r.way.state = b.way_state;
        if (b.route_for) {
            r.way.for_number = b.route_for->key[1];
            r.way.for_at = place(*b.route_for, 2u);
        }
        r.way.end = b.route_end;
        r.way.ev = table_.last(bot, Field::kRoute);
        r.order.act = b.act;
        r.order.status = b.status;
        r.order.rule = b.order_rule;
        r.order.at = b.order_at;
        r.order.flags = b.order_flags;
        r.order.plan_rule = b.asked ? b.plan_rule : std::nullopt;
        if (b.order_route != 0u) r.order.route = b.order_route;
        r.order.block = b.block;
        if (b.block && (!block_place || !(*b.block_at == *block_place))) r.order.block_at = b.block_at;
        r.order.ev = table_.last(bot, Field::kOrder);
        b.asked = false;
        w_->put(Kind::kRow, members(r), bot);
    }

    // The bot died, or left. Its next step starts a new life, even if its spawn number stays the same.
    void end_life(const Time& t, int bot, std::optional<int> killer, const V3& at) {
        if (!valid(bot) || me(bot).life == 0 || me(bot).ended) return;
        Json j = head(t, bot);
        opt(j, "killer", killer);
        w_->put(Kind::kDeath, xyz(j, "x", "y", "z", at));
        me(bot).ended = true;
        me(bot).spawn = kNoSpawn;
    }

    int life(int bot) const { return valid(bot) ? bots_[static_cast<std::size_t>(bot)].life : 0; }
    // The bot in its way in its last order, -1 for none.
    int block(int bot) const { return valid(bot) ? bots_[static_cast<std::size_t>(bot)].block.value_or(-1) : -1; }
    std::uint32_t request(int bot) const { return valid(bot) ? bots_[static_cast<std::size_t>(bot)].request_number : 0u; }
    const Table& table() const noexcept { return table_; }

private:
    static constexpr std::int32_t kNoSpawn = INT32_MIN;
    struct Bot {
        Time t{};
        int life = 0;
        std::int32_t spawn = kNoSpawn;
        bool ended = false;
        std::optional<Value> goal{}, request{}, route{}, order{}, route_for{};
        std::optional<Rule> goal_rule{}, order_rule{}, plan_rule{};
        Who goal_who = Who::kNobody;
        std::uint32_t request_number = 0u, found_number = 0u, route_number = 0u, order_route = 0u;
        std::uint32_t order_goal = 0u;  // the number of the goal at its last order
        std::uint64_t put_off_request = 0u;
        std::string_view way_state = "none";
        std::optional<V3> route_end{}, order_at{}, block_at{};
        std::optional<int> block{};
        std::uint32_t order_flags = 0u;
        int act = 0, status = 0;
        bool asked = false;
        Key print{};
    };

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }
    Bot& me(int bot) { return bots_[static_cast<std::size_t>(bot)]; }
    Json head(const Time& t, int bot) {
        Json j;
        j.u("step", t.step).i("ms", t.ms).i("us", t.us).i("bot", bot).i("life", me(bot).life);
        return j;
    }
    static V3 place(const Value& v, std::size_t from) noexcept {
        return V3{std::bit_cast<float>(v.key[from]), std::bit_cast<float>(v.key[from + 1u]),
                  std::bit_cast<float>(v.key[from + 2u])};
    }

    // An event, even if the value is the same as before.
    void write(int bot, Field f, std::optional<Value>& now, const std::optional<Value>& to, Who who, const Values& why,
               const std::vector<std::pair<Field, const Value*>>& used, std::uint64_t decision) {
        Event e;
        e.t = me(bot).t;
        e.bot = bot;
        e.life = me(bot).life;
        e.field = f;
        const std::optional<Value> before = now;  // a copy: `to` may be `now` itself
        const std::optional<Value> after = to;
        e.before = before ? &*before : nullptr;
        e.after = after ? &*after : nullptr;
        e.writer = who;
        e.values = &why;
        e.decision = decision;
        record(*w_, table_, e, used);
        now = after;
    }
    void change(int bot, Field f, std::optional<Value>& now, const std::optional<Value>& to, Who who, const Values& why,
                const std::vector<std::pair<Field, const Value*>>& used, std::uint64_t decision = 0u) {
        if ((now ? now->key : Key{}) != (to ? to->key : Key{})) write(bot, f, now, to, who, why, used, decision);
    }

    Writer* w_;
    Table table_{};
    std::array<Bot, kMaxBots> bots_{};
};

}  // namespace botbox
