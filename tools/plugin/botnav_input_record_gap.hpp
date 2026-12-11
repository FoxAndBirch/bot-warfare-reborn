#pragma once
// The spacing gap (botnav_trade_gap.hpp) in the input recorder (for Step 1 of
// ). RecGap is botgap::Table with the same functions. It writes each call into
// the same file as botnav_input_record.hpp, whose rules hold here too.
//
// Recorded: seed, set_route with all its points, step with the switch's value and its In, clear and clear_all, in
// order. To compare: each step's Out, and the Counters. The caller owns the Counters and may reset them between two
// calls. RecGap notices that and records the new values, so the replay starts from them too.
//
// The table lives longer than a map. write_state() records the seed, and whether the table is still empty. If it
// isn't, a replay is only exact after the next clear_all, and says so if a route, a step or a clear comes before it.
#include "botnav_input_record.hpp"
#include "botnav_trade_gap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace botrec {

constexpr std::uint32_t kGapCountersEvery = 200u;  // steps between two copies of the counters

struct GapStart { bool empty = false; std::uint64_t seed = 0; };
struct GapSeed { std::uint64_t seed = 0; };
struct GapRoute { std::int32_t bot = -1; Bytes points; std::int32_t now_ms = 0; };  // x, y, z floats
struct GapStep { bool on = false; std::int32_t bot = -1; botgap::In in{}; };
struct GapOut { std::int32_t bot = -1; botgap::Out out{}; };
struct GapClear { std::int32_t bot = -1, now_ms = 0; };
struct GapEchelon { std::int32_t bot = -1; bool on = false; };
struct GapCounters { bool set = false; botgap::Counters c{}; };  // set: the caller changed them, else to compare

template <class V> constexpr void fields(V& v, GapStart& m) { v("empty", m.empty); v("seed", m.seed); }
template <class V> constexpr void fields(V& v, GapSeed& m) { v("seed", m.seed); }
template <class V> constexpr void fields(V& v, GapRoute& m) {
    v("bot", m.bot); v("points", m.points); v("now_ms", m.now_ms);
}
template <class V> constexpr void fields(V& v, botgap::In& m) {
    v("now_ms", m.now_ms); v("alive", m.alive); v("teambased", m.teambased); v("team", m.team); v("pos", m.pos);
    v("speed", m.speed); v("moving", m.moving); v("walking", m.walking); v("sees_enemy", m.sees_enemy);
    v("urgent", m.urgent); v("health", m.health); v("run_speed", m.run_speed); v("sprint_speed", m.sprint_speed);
    v("would_sprint", m.would_sprint); v("may_sprint", m.may_sprint); v("chance", m.chance);
}
template <class V> constexpr void fields(V& v, GapStep& m) { v("on", m.on); v("bot", m.bot); v.part("in.", m.in); }
template <class V> constexpr void fields(V& v, botgap::Out& m) {
    v("slow", m.slow); v("speed", m.speed); v("sprint", m.sprint);
}
template <class V> constexpr void fields(V& v, GapOut& m) { v("bot", m.bot); v.part("out.", m.out); }
template <class V> constexpr void fields(V& v, GapClear& m) { v("bot", m.bot); v("now_ms", m.now_ms); }
template <class V> constexpr void fields(V& v, GapEchelon& m) { v("bot", m.bot); v("on", m.on); }
template <class V> constexpr void fields(V& v, std::array<std::uint64_t, botgap::kEnds>& m) {
    static_assert(botgap::kEnds == 6u, "a new way for an approach to end: add its count here");
    v("seen", m[0]); v("hit", m[1]); v("urgent", m[2]); v("gone", m[3]); v("stuck", m[4]); v("route", m[5]);
}
template <class V> constexpr void fields(V& v, botgap::Counters& m) {
    v("approaches", m.approaches); v("allowed", m.allowed); v("swaps", m.swaps); v.part("ended.", m.ended);
    v("steps", m.steps); v("stacked", m.stacked); v("band", m.band); v("other_steps", m.other_steps);
    v("other_stacked", m.other_stacked); v("slowed", m.slowed); v("spent", m.spent); v("lost_ms", m.lost_ms);
    v("worst_ms", m.worst_ms); v("sprinted", m.sprinted);
}
template <class V> constexpr void fields(V& v, GapCounters& m) { v("set", m.set); v.part("c.", m.c); }

static_assert(detail::complete<botgap::In>() && detail::complete<botgap::Out>() &&
                  detail::complete<botgap::Counters>(),
              "a botgap struct has a field that its fields() list in botnav_input_record_gap.hpp lacks");

// For a step that isn't timed.
struct NoClock {
    void start() noexcept {}
    template <class PlanFn> void planned(const botgap::Plan&, PlanFn&&) noexcept {}
    void stop() noexcept {}
};

class RecGap : public botgap::Table {
    using Base = botgap::Table;

public:
    RecGap() = default;

    void attach(Recorder* r) noexcept {
        rec_ = r;
        known_ = false;
        steps_ = 0;
    }
    // Right after Begin.
    void write_state() {
        if (on()) rec_->put(Type::GapStart, GapStart{empty_, seed_copy_});
    }
    // Right before the recorder is closed: the last counters, to compare.
    void finish() {
        if (on() && known_) rec_->put(Type::GapCounters, GapCounters{false, last_});
    }

    void seed(std::uint64_t s) noexcept {
        seed_copy_ = s;
        if (on()) rec_->put(Type::GapSeed, GapSeed{s});
        Base::seed(s);
    }
    void set_route(int bot, const botgap::V3* pts, std::size_t count, std::int32_t now_ms,
                   botgap::Counters& c) noexcept {
        before(c);
#ifndef RECORD_MUTANT_SKIPS_GAP_ROUTES
        if (on()) {
            GapRoute m{bot, Bytes{}, now_ms};
            for (std::size_t i = 0; pts && i < count; ++i) {
                const float p[3] = {pts[i].x, pts[i].y, pts[i].z};
                put_bytes(m.points, p, sizeof(p));
            }
            rec_->put(Type::GapRoute, std::move(m));
        }
#endif
        Base::set_route(bot, pts, count, now_ms, c);
        after(c);
    }
    botgap::Out step(bool switch_on, int bot, const botgap::In& in, botgap::Counters& c) noexcept {
        NoClock none;
        return step(switch_on, bot, in, c, none);
    }
    // The same. The clock runs only during the rule's own call, so none of the recorder's work is in it. planned() comes
    // between its two parts, plan() and apply(). Its function plans again, from another input into another Plan, and
    // changes nothing.
    template <class Clock>
    botgap::Out step(bool switch_on, int bot, const botgap::In& in, botgap::Counters& c, Clock& clock) noexcept {
        before(c);
#ifndef RECORD_MUTANT_FORGETS_MAY_SPRINT
        if (on()) rec_->put(Type::GapStep, GapStep{switch_on, bot, in});
#else
        GapStep wrong{switch_on, bot, in};
        wrong.in.may_sprint = false;
        if (on()) rec_->put(Type::GapStep, wrong);
#endif
        botgap::Out out{};
        clock.start();
        if constexpr (std::is_same_v<Clock, NoClock>) {
            out = Base::step(switch_on, bot, in, c);
        } else {
            Base::plan(switch_on, bot, in, c, timed_);
            clock.planned(timed_, [&](const botgap::In& again, botgap::Plan& other) {
                Base::plan(switch_on, bot, again, c, other);
            });
            Base::apply(timed_, c);
            out = timed_.out;
        }
        clock.stop();
        after(c);
        if (on()) {
            rec_->put(Type::GapOut, GapOut{bot, out});
            if (++steps_ % kGapCountersEvery == 0u) rec_->put(Type::GapCounters, GapCounters{false, c});
        }
        return out;
    }
    bool recording() const noexcept { return on(); }
    // Only step() may use them, or a step would be missing in the file.
    void plan(bool, int, const botgap::In&, const botgap::Counters&, botgap::Plan&) const = delete;
    void apply(const botgap::Plan&, botgap::Counters&) = delete;
    void clear(int bot, std::int32_t now_ms, botgap::Counters& c) noexcept {
        before(c);
#ifndef RECORD_MUTANT_SKIPS_GAP_CLEARS
        if (on()) rec_->put(Type::GapClear, GapClear{bot, now_ms});
#endif
        Base::clear(bot, now_ms, c);
        after(c);
    }
    void set_echelon_offset(int bot, bool ech_on) noexcept {
        if (on()) rec_->put(Type::GapEchelon, GapEchelon{bot, ech_on});
        Base::set_echelon_offset(bot, ech_on);
    }
    void clear_all() noexcept {
        if (on()) rec_->put(Type::GapClearAll, Empty{});
        Base::clear_all();
        empty_ = true;
    }

private:
    static Bytes bytes(botgap::Counters c) {
        Bytes b;
        WriteFields w{b};
        fields(w, c);
        return b;
    }
    // The caller's counters aren't what the last call left: it reset them, or these are the first ones.
    void before(const botgap::Counters& c) {
        empty_ = false;
        if (!on()) return;
#ifndef RECORD_MUTANT_MISSES_COUNTER_RESETS
        if (known_ && bytes(c) == bytes(last_)) return;
#else
        if (known_) return;
#endif
        rec_->put(Type::GapCounters, GapCounters{true, c});
    }
    void after(const botgap::Counters& c) {
        if (!on()) return;
        known_ = true;
        last_ = c;
    }
    bool on() const noexcept { return rec_ && rec_->on(); }

    Recorder* rec_ = nullptr;
    bool empty_ = true;  // nothing since it was made or cleared, except seeds
    std::uint64_t seed_copy_ = 0;
    bool known_ = false;
    std::uint32_t steps_ = 0;
    botgap::Counters last_{};
    botgap::Plan timed_{};  // the scratch space of a timed step
};

}  // namespace botrec
