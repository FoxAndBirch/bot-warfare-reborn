#pragma once
// Fight legs (botnav_fight_legs.hpp) in the input recorder.
// RecLegs is botlegs::Table with the same functions. It writes each call into the same file as
// botnav_input_record.hpp, whose rules hold here too. It's built like RecGap (botnav_input_record_gap.hpp).
//
// Recorded: seed, step with the switch's value and its In (the lanes and teammates too), clear and clear_all, in order.
// Each step is followed by the floor questions and the joined questions it asked, with their answers, because a replay
// has no navmesh. To compare: each step's Out, and the Counters. The caller owns the Counters and may reset them
// between two calls. RecLegs notices that and records the new values, so the replay starts from them too.
//
// A bot can only be in a fight if its last step was on and nothing has cleared it since. Otherwise, a step with the
// switch off and a clear do nothing, so they aren't recorded. So while the switch stays off, the only record is
// LegsStart. take_row() isn't recorded either: it only gives the log a row, once, and changes no answer.
//
// The table lives longer than a map. write_state() records the seed and two things about the table. If bots may be
// in a fight, a replay is only exact after the next clear_all. If fights were counted since the last seed (the random
// numbers depend on that count, and only seed() resets it), it's only exact after the next seed. The replay reports
// each step that comes before that.
#include "botnav_fight_legs.hpp"
#include "botnav_input_record.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace botrec {

constexpr std::uint32_t kLegsCountersEvery = 200u;  // recorded steps between two copies of the counters

struct LegsStart { bool no_fights = false, no_counts = false; std::uint64_t seed = 0; };
struct LegsSeed { std::uint64_t seed = 0; };
struct LegsStep {
    bool on = false;
    std::int32_t bot = -1;
    botlegs::In in{};             // its pointers and counts are never used here: they're in the next two
    Bytes lanes;                  // six floats each: a, then b
    Bytes mates;                  // three floats each
};
struct LegsFloor { botlegs::V3 at{}; bool ok = false; float z = 0.0f; std::uint32_t area = 0; };
struct LegsJoined { std::uint32_t a = 0, b = 0; bool yes = false; };
struct LegsOut { std::int32_t bot = -1; botlegs::Out out{}; };
struct LegsClear { std::int32_t bot = -1; };
struct LegsCounters { bool set = false; botlegs::Counters c{}; };  // set: the caller changed them, else to compare

template <class V> constexpr void fields(V& v, LegsStart& m) {
    v("no_fights", m.no_fights); v("no_counts", m.no_counts); v("seed", m.seed);
}
template <class V> constexpr void fields(V& v, LegsSeed& m) { v("seed", m.seed); }
template <class V> constexpr void fields(V& v, botstyle::FightLegsStyleSlice& m) {
    v("effective_posture", m.effective_posture); v("step_min_u", m.step_min_u); v("step_max_u", m.step_max_u);
    v("fight_radius_u", m.fight_radius_u); v("pause_min_ms", m.pause_min_ms); v("pause_max_ms", m.pause_max_ms);
    v("plant_chance", m.plant_chance); v("reverse_chance", m.reverse_chance); v("close_in_bias", m.close_in_bias);
    v("ads_strafe_speed_mult", m.ads_strafe_speed_mult); v("jumpshot_chance", m.jumpshot_chance);
    v("dropshot_chance", m.dropshot_chance); v("crouch_plant_chance", m.crouch_plant_chance);
    v("bolt_weave_enabled", m.bolt_weave_enabled); v("peek_pop_tuck_enabled", m.peek_pop_tuck_enabled);
    v("hipfire_stride_enabled", m.hipfire_stride_enabled); v("hipfire_stride_max_u", m.hipfire_stride_max_u);
    v("crouch_weave_chance", m.crouch_weave_chance); v("crouch_weave_hold_min_ms", m.crouch_weave_hold_min_ms);
    v("crouch_weave_hold_max_ms", m.crouch_weave_hold_max_ms); v("crouch_weave_delay_ms", m.crouch_weave_delay_ms);
    v("crouch_weave_max_dips", m.crouch_weave_max_dips); v("crouch_weave_sync_reversal", m.crouch_weave_sync_reversal);
}
// Without lanes, lane_n, mates and mate_n.
template <class V> constexpr void fields(V& v, botlegs::In& m) {
    v("now_ms", m.now_ms); v("alive", m.alive); v("remote", m.remote); v("protected_bits", m.protected_bits);
    v("has_target", m.has_target); v("visible", m.visible); v("target_ent", m.target_ent);
    v("no_trace_ms", m.no_trace_ms); v("seen_at", m.seen_at); v("enemy_died", m.enemy_died); v("origin", m.origin);
    v("hit_ms", m.hit_ms); v("good_range_u", m.good_range_u); v("side_speed_u", m.side_speed_u);
    v("at_spot", m.at_spot); v("urgent", m.urgent); v("pushing", m.pushing); v("goal_open", m.goal_open);
    v("path_failed", m.path_failed); v("link_next", m.link_next); v("has_route", m.has_route);
    v("route_to", m.route_to); v("anchored", m.anchored); v("anchor", m.anchor); v("anchor_u", m.anchor_u);
    v("walk_speed_u", m.walk_speed_u); v("ads_frac", m.ads_frac); v("stance", m.stance); v("gun", m.gun);
    v("stall_brake", m.stall_brake);
    v("style_enabled", m.style_enabled); v.part("style.", m.style);
    v("fight_stance_enabled", m.fight_stance_enabled); v("clip_ammo", m.clip_ammo);
    v("is_reloading", m.is_reloading); v("weapon_ready", m.weapon_ready);
    v("near_cover_corner", m.near_cover_corner); v("has_cover_tuck", m.has_cover_tuck);
    v("cover_tuck_pos", m.cover_tuck_pos); v("firing_sustained", m.firing_sustained);
    v("dropshot_active", m.dropshot_active); v("stance_ready", m.stance_ready);
    v("hold_launcher_settle", m.hold_launcher_settle);
    v("cover_duck_active", m.cover_duck_active);
    v("crouch_weave_enabled", m.crouch_weave_enabled);
    v("jumpshot_active", m.jumpshot_active);
    v("retreating_to_cover", m.retreating_to_cover);
}
template <class V> constexpr void fields(V& v, LegsStep& m) {
    v("on", m.on); v("bot", m.bot); v.part("in.", m.in); v("lanes", m.lanes); v("mates", m.mates);
}
template <class V> constexpr void fields(V& v, LegsFloor& m) {
    v("at", m.at); v("ok", m.ok); v("z", m.z); v("area", m.area);
}
template <class V> constexpr void fields(V& v, LegsJoined& m) { v("a", m.a); v("b", m.b); v("yes", m.yes); }
template <class V> constexpr void fields(V& v, botlegs::Out& m) {
    v("choice", m.choice); v("corridor_walks", m.corridor_walks); v("no_sprint", m.no_sprint);
    v("step_to", m.step_to); v("bias", m.bias); v("gave_back", m.gave_back);
    v("fight_stance", m.fight_stance); v("peek_pop_tuck_active", m.peek_pop_tuck_active);
    v("bolt_weave_active", m.bolt_weave_active); v("hipfire_stride_active", m.hipfire_stride_active);
    v("crouch_weave_active", m.crouch_weave_active);
}
template <class V> constexpr void fields(V& v, LegsOut& m) { v("bot", m.bot); v.part("out.", m.out); }
template <class V> constexpr void fields(V& v, LegsClear& m) { v("bot", m.bot); }
template <class V> constexpr void fields(V& v, std::array<std::uint64_t, botlegs::kChoices>& m) {
    static_assert(botlegs::kChoices == 4u, "a new answer of fight legs: add its count here");
    v("not_mine", m[0]); v("advance", m[1]); v("step", m[2]); v("hold", m[3]);
}
template <class V> constexpr void fields(V& v, botlegs::Counters& m) {
    v("fights", m.fights); v.part("answers.", m.answers); v("changes", m.changes); v("early", m.early);
    v("steps", m.steps); v("short_steps", m.short_steps); v("no_safe", m.no_safe); v("biased", m.biased);
    v("floors", m.floors); v("worst_floors", m.worst_floors);
    v("stalled", m.stalled); v("stalled_ads", m.stalled_ads); v("stalled_hip", m.stalled_hip);
}
template <class V> constexpr void fields(V& v, LegsCounters& m) { v("set", m.set); v.part("c.", m.c); }

static_assert(detail::complete<botstyle::FightLegsStyleSlice>() && detail::complete<botlegs::Out>() &&
                  detail::complete<botlegs::Counters>(),
              "a botlegs struct has a field that its fields() list in botnav_input_record_legs.hpp lacks");
static_assert(detail::member_count<botlegs::In>() == 51u && detail::listed_count<botlegs::In>() == 47u,
              "botlegs::In has a new member: add it to fields(), or write it as bytes like the lanes and teammates");

class RecLegs : public botlegs::Table {
    using Base = botlegs::Table;

public:
    RecLegs() = default;

    void attach(Recorder* r) noexcept {
        rec_ = r;
        known_ = false;
        steps_ = 0;
    }
    // Right after Begin.
    void write_state() {
        if (on()) rec_->put(Type::LegsStart, LegsStart{no_fights_, no_counts_, seed_copy_});
    }
    // Right before the recorder is closed: the last counters, to compare.
    void finish() {
        if (on() && known_) rec_->put(Type::LegsCounters, LegsCounters{false, last_});
    }

    void seed(std::uint64_t s) noexcept {
        seed_copy_ = s;
        if (on()) rec_->put(Type::LegsSeed, LegsSeed{s});
        Base::seed(s);
        no_counts_ = true;
    }
    template <class FloorFn, class JoinedFn>
    botlegs::Out step(bool switch_on, int bot, const botlegs::In& in, FloorFn&& floor_at, JoinedFn&& joined,
                      botlegs::Counters& c) {
        if (!is_bot(bot)) return Base::step(switch_on, bot, in, floor_at, joined, c);  // it does nothing
        bool& was_on = was_on_[static_cast<std::size_t>(bot)];
#ifndef RECORD_MUTANT_SKIPS_THE_LEGS_LAST_STEP
        const bool matters = switch_on || was_on;
#else
        const bool matters = switch_on;
#endif
        was_on = switch_on;
        if (switch_on) no_fights_ = no_counts_ = false;
        if (!matters || !on()) return Base::step(switch_on, bot, in, floor_at, joined, c);

        before(c);
        LegsStep m{switch_on, bot, in, Bytes{}, Bytes{}};
        m.in.lanes = nullptr;
        m.in.lane_n = 0u;
        m.in.mates = nullptr;
        m.in.mate_n = 0u;
        for (std::size_t k = 0u; in.lanes && k < in.lane_n; ++k) {
            const botlegs::Lane& l = in.lanes[k];
            const float p[6] = {l.a.x, l.a.y, l.a.z, l.b.x, l.b.y, l.b.z};
            put_bytes(m.lanes, p, sizeof(p));
        }
#ifndef RECORD_MUTANT_FORGETS_LEGS_MATES
        for (std::size_t k = 0u; in.mates && k < in.mate_n; ++k) {
            const float p[3] = {in.mates[k].x, in.mates[k].y, in.mates[k].z};
            put_bytes(m.mates, p, sizeof(p));
        }
#endif
        rec_->put(Type::LegsStep, std::move(m));
        const auto ask_floor = [&](const botlegs::V3& at) {
            const botlegs::Floor f = floor_at(at);
#ifndef RECORD_MUTANT_SKIPS_LEGS_FLOORS
            rec_->put(Type::LegsFloor, LegsFloor{at, f.ok, f.z, f.area});
#endif
            return f;
        };
        const auto ask_joined = [&](std::uint32_t a, std::uint32_t b) {
            const bool yes = joined(a, b);
            rec_->put(Type::LegsJoined, LegsJoined{a, b, yes});
            return yes;
        };
        const botlegs::Out out = Base::step(switch_on, bot, in, ask_floor, ask_joined, c);
        after(c);
        rec_->put(Type::LegsOut, LegsOut{bot, out});
        if (++steps_ % kLegsCountersEvery == 0u) rec_->put(Type::LegsCounters, LegsCounters{false, c});
        return out;
    }
    void clear(int bot) noexcept {
#ifndef RECORD_MUTANT_SKIPS_LEGS_CLEARS
        if (on() && is_bot(bot) && was_on_[static_cast<std::size_t>(bot)]) rec_->put(Type::LegsClear, LegsClear{bot});
#endif
        if (is_bot(bot)) was_on_[static_cast<std::size_t>(bot)] = false;
        Base::clear(bot);
    }
    void clear_all() noexcept {
        if (on() && !no_fights_) rec_->put(Type::LegsClearAll, Empty{});
        Base::clear_all();
        was_on_.fill(false);
        no_fights_ = true;
    }

private:
    static bool is_bot(int bot) noexcept { return bot >= 0 && bot < botlegs::kMaxBots; }
    static Bytes bytes(botlegs::Counters c) {
        Bytes b;
        WriteFields w{b};
        fields(w, c);
        return b;
    }
    // The caller's counters aren't what the last recorded step left: it reset them, or these are the first ones.
    void before(const botlegs::Counters& c) {
        if (known_ && bytes(c) == bytes(last_)) return;
        rec_->put(Type::LegsCounters, LegsCounters{true, c});
    }
    void after(const botlegs::Counters& c) {
        known_ = true;
        last_ = c;
    }
    bool on() const noexcept { return rec_ && rec_->on(); }

    Recorder* rec_ = nullptr;
    bool no_fights_ = true;  // no step with the switch on since it was made or clear_all
    bool no_counts_ = true;  // no step with the switch on since it was made or seeded
    std::uint64_t seed_copy_ = 0;
    std::array<bool, static_cast<std::size_t>(botlegs::kMaxBots)> was_on_{};  // the last step since a clear
    bool known_ = false;
    std::uint32_t steps_ = 0;
    botlegs::Counters last_{};
};

}  // namespace botrec
