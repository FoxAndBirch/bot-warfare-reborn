// botnav_stuck_log.hpp -- writes down where bots are and what they are doing, four times a second, so a scorer can find
// the stuck ones. bots_stuck_log, off by default.
//
// It only reads. Every value is passed in by value or const, and it keeps only its own state. It uses no random number,
// asks for no route or sight check, and runs no new part's code. Nothing reads its state back, so it can't change a
// bot. What each field means: format specification Wiring: wiring.md beside it.
//
// The game calls, all on its own thread (cheap when no log is open):
//   open(sink, ...), close(why)     at a map start, and when it ends
//   begin_step(...)                 right before the mover's step
//   plan(...), next(...)            inside it, from thin wrappers around the mover's two route callbacks
//   end_step(step, left)            right after it. left() is called only when a sample is due
//   death(...), leave(...)          when a bot dies, or leaves the match
//   objs_clear(), obj(...)          when the script sends the objective list
// One text line per record. The first word is the type, and the "columns" lines at the top name its fields.
#pragma once
#include "hal/game_traits.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace botstuck {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr std::int32_t kSampleMs = 250;
constexpr std::uint64_t kMaxBytes = 64ull * 1024ull * 1024ull;
constexpr std::size_t kMaxPoints = 96;
constexpr int kMaxObjs = 32;
constexpr std::size_t kFlushAt = 32u * 1024u;

struct V3 { float x = 0.0f, y = 0.0f, z = 0.0f; };

// Why a bot is busy. Ladder, mantle and remote come from the game's player state. Plant or defuse is the script's
// isplanting and isdefusing. The other three are the mover's own word.
enum Busy : std::uint32_t {
    kBusyLink = 1u, kBusyProgram = 2u, kBusyLadder = 4u, kBusyMantle = 8u, kBusyJump = 16u, kBusyPlant = 32u,
    kBusyRemote = 64u
};
// Why it stands still or slows down, by code that was there before the new parts.
enum Wait : std::uint32_t {
    kWaitHazard = 1u, kWaitFight = 2u, kWaitRoute = 4u, kWaitBrake = 8u, kWaitThrow = 16u, kWaitCrouch = 32u
};
// New parts, as bits of Step::parts, in this order.
enum PartId : std::uint32_t { kGapSlow, kGapSprint, kLowCover, kFightLegs, kCoverRoute, kEdgeCover, kOtherSide, kParts };
constexpr std::array<const char*, kParts> kPartNames{"gap_slow",    "gap_sprint", "low_cover", "fight_legs",
                                                     "cover_route", "edge_cover", "other_side"};
enum class Plan : std::uint8_t { kNone = 0, kFound = 1, kNotFound = 2, kPutOff = 3 };
enum class Source : std::uint8_t { kNobody = 0, kScript = 1, kBrain = 2, kRush = 3 };
// Why the mover's bad_paths went up.
enum class BadPath : std::uint8_t { kNone = 0, kNoRoute = 1, kOffRoute = 2, kStill = 3 };

enum class Type : std::uint8_t {
    kBegin, kLobby, kSample, kPlan, kRoute, kPoint, kMover, kPart, kLife, kDeath, kLeave, kObj, kEnd, kCount
};
constexpr std::size_t kTypes = static_cast<std::size_t>(Type::kCount);
struct TypeInfo { const char* name; const char* columns; };
constexpr std::array<TypeInfo, kTypes> kInfo{{
    {"begin", "version map gametype now sample_ms build"},
    {"lobby", "now chemistry seed"},
    {"sample",
     "now ent life team role x y z vx vy goal src intent seq gx gy gz rad gpart stance pace status act route plan left tgt see "
     "seen busy busyany wait parts hp ground pm run steps"},
    {"plan", "now ent life seq result x y z gx gy gz"},
    {"route", "now ent life route length points"},
    {"point", "ent route index link x y z"},
    {"mover",
     "now ent life x y z kind link why plans defers arrivals badpath stuckrp linkarm linkok linkfail proc procok "
     "procfail jump jumpok jumpfail yields"},
    {"part", "now ent life name on n"},
    {"life", "now ent life team x y z"},
    {"death", "now ent life killer x y z"},
    {"leave", "now ent life"},
    {"obj", "now slot kind owner radius flags x y z"},
    {"end", "why now lines begin lobby sample plan route point mover part life death leave obj dropped"},
}};

// The mover's own totals. All but plans, defers and yields get a line when they go up.
struct Counts {
    std::uint64_t plans = 0, defers = 0, arrivals = 0, bad_paths = 0, stuck_replans = 0, bpr_arms = 0, bpr_ok = 0,
                  bpr_fails = 0, proc_links = 0, proc_ok = 0, proc_fails = 0, jumps = 0, jumps_ok = 0, jumps_failed = 0,
                  yields = 0;
};
template <class Stats> Counts counts_of(const Stats& s) noexcept {
    return {s.plans,      s.defers,     s.arrivals,         s.bad_paths,    s.stuck_replans,
            s.bpr_arms,   s.bpr_ok,     s.bpr_fails,        s.proc_links,   s.proc_ok,
            s.proc_fails, s.impromptu_jumps, s.impromptu_ok, s.impromptu_failsafes, s.strafe_yields};
}

// How far a bot at pos still has to walk on its route: from here to the target it is walking to, and on through the rest
// of the route's own points. A link counts from its take-off to its landing. -1 if there is no route.
template <class Route, class Pos> float route_left(const Route& r, const Pos& pos) noexcept {
    if (!r.found) return -1.0f;
    double sum = 0.0, x = pos.x, y = pos.y;
    const auto go = [&](const auto& p) {
        const double dx = p.x - x, dy = p.y - y;
        sum += std::sqrt(dx * dx + dy * dy);
        x = p.x;
        y = p.y;
    };
    for (std::size_t i = r.cursor; i < r.targets.size(); ++i) {
        const auto& t = r.targets[i];
        if (t.stretch >= r.steer.size()) break;
        const auto& st = r.steer[t.stretch];
        if (t.link) {
            go(st.take);
#ifndef STUCK_MUTANT_FORGETS_THE_LANDING
            go(st.land);
#endif
        } else if (t.point < st.pts.size()) {
            go(st.pts[t.point]);
        }
    }
    return static_cast<float>(sum);
}

// One body step of one bot, right after the mover's step.
struct Step {
    std::int32_t now_ms = 0;
    std::int32_t role = -1;
    V3 pos{}, vel{};
    bool goal = false;
    Source src = Source::kNobody;
    int intent = 0;
    std::uint32_t seq = 0;
    V3 goal_pos{};
    float radius = 0.0f;
    std::int32_t goal_parts = -1;              // the new parts that set or changed this goal or its radius. -1: can't tell
    int stance = 0, pace = 0;
    std::uint32_t status = 0, act = 0, link_kind = 0;
    bool target = false, sees = false;        // sees: it sees a living enemy now
    std::uint32_t busy = 0, wait = 0;
    std::uint32_t parts = 0;                   // the new parts that change its movement in this step
    std::array<std::uint32_t, kParts> part_n{};  // the use's or approach's number, 0 if the part has none
    int health = 0;
    bool on_ground = true;
    std::uint32_t pm_flags = 0;
    float run_speed = 0.0f;
    Counts before{}, after{};                  // the mover's totals before and after this step
};

class Sink {
public:
    virtual ~Sink() = default;
    virtual bool write(const char* data, std::size_t size) = 0;
};

class FileSink final : public Sink {
public:
    explicit FileSink(std::FILE* f) : f_(f) {}
    ~FileSink() override { if (f_) std::fclose(f_); }
    FileSink(const FileSink&) = delete;
    FileSink& operator=(const FileSink&) = delete;
    bool write(const char* data, std::size_t size) override {
        return f_ && std::fwrite(data, 1, size, f_) == size && std::fflush(f_) == 0;
    }

private:
    std::FILE* f_;
};

class Log {
public:
    bool on() const noexcept { return sink_ != nullptr; }
    bool full() const noexcept { return full_; }
    std::uint64_t asked(Type t) const noexcept { return asked_[static_cast<std::size_t>(t)]; }
    std::uint64_t lines() const noexcept { return lines_; }
    std::uint64_t dropped() const noexcept {
        std::uint64_t all = 0;
        for (const std::uint64_t n : asked_) all += n;
        return all - lines_;
    }

    void open(Sink& sink, const char* map, const char* gametype, const char* build, std::int32_t now_ms,
              std::uint64_t max_bytes = kMaxBytes) {
        *this = Log{};
        sink_ = &sink;
        max_bytes_ = max_bytes;
        for (const TypeInfo& t : kInfo) buf_ += std::string("columns ") + t.name + " " + t.columns + "\n";
        Line l(Type::kBegin);
        l.i(1).s(map).s(gametype).i(now_ms).i(kSampleMs).s(build);
        put(l);
    }

    void close(const char* why, std::int32_t now_ms) {
        if (!sink_) return;
        for (int e = 0; e < kMaxBots; ++e) end_parts(e, now_ms);
        const std::uint64_t lost = dropped();  // this line can't be counted in itself
        Line l(Type::kEnd);
        l.s(why).i(now_ms).u(lines_);
        for (std::size_t t = 0; t + 1 < kTypes; ++t) l.u(asked_[t]);
        l.u(lost);
        ++asked_[static_cast<std::size_t>(Type::kEnd)];
        if (append(l, true)) ++lines_;
        flush();
        sink_ = nullptr;
    }

    // The lobby's chemistry and seed. The script can change them after the map start, so they have their own line.
    void lobby(std::int32_t now_ms, int chemistry, std::uint64_t seed) {
        if (!sink_ || (has_lobby_ && chemistry == chemistry_ && seed == seed_)) return;
        has_lobby_ = true;
        chemistry_ = chemistry;
        seed_ = seed;
        Line l(Type::kLobby);
        l.i(now_ms).i(chemistry).u(seed);
        put(l);
    }

    // spawn: a number that changes at each spawn of this bot.
    void begin_step(int ent, std::int32_t now_ms, std::int32_t spawn, bool alive, int team, const V3& pos) {
        if (!valid(ent)) return;
        end_objs(now_ms);
        Bot& b = bots_[idx(ent)];
        b.now_ms = now_ms;
        b.asked = Plan::kNone;
        b.off_route = false;
        b.pos = pos;
        b.team = team;
#ifdef STUCK_MUTANT_LOGS_THE_DEAD
        alive = true;
#endif
        if (!alive) {
            if (b.alive) end_life(ent, now_ms);  // it died without a death() call
            return;
        }
        if (b.alive && b.spawn == spawn) return;
        if (b.alive) end_life(ent, now_ms);
        const std::int32_t life = b.life + 1;
        const std::uint32_t route = b.route;
        const std::array<std::uint32_t, kParts> uses = b.uses;
        b = Bot{};
        b.life = life;
        b.route = route;
        b.uses = uses;
        b.alive = true;
        b.spawn = spawn;
        b.now_ms = now_ms;
        b.pos = pos;
        b.team = team;
        Line l(Type::kLife);
        l.i(now_ms).i(ent).i(b.life).i(team).v(pos);
        put(l);
    }

    // A route request and its answer. If it found one: the planner's length, and the points in the order the bot walks
    // them. each(add) calls add(point, is_link) for each one, take-off and landing for a link.
    template <class Each>
    void plan(int ent, std::uint32_t seq, Plan result, const V3& from, const V3& goal, float length, Each&& each) {
        if (!valid(ent)) return;
        Bot& b = bots_[idx(ent)];
        b.asked = result;
        b.plan = result;
        Line l(Type::kPlan);
        l.i(b.now_ms).i(ent).i(b.life).u(seq).u(static_cast<std::uint64_t>(result)).v(from).v(goal);
        put(l);
        if (result != Plan::kFound) return;
        ++b.route;
        std::size_t n = 0;
        std::array<std::pair<V3, bool>, kMaxPoints> pts;
        each([&](const V3& p, bool link) {
            if (n < pts.size()) pts[n++] = {p, link};
        });
        Line r(Type::kRoute);
        r.i(b.now_ms).i(ent).i(b.life).u(b.route).f(length).u(n);
        put(r);
        for (std::size_t i = 0; i < n; ++i) {
            Line p(Type::kPoint);
            p.i(ent).u(b.route).u(i).i(pts[i].second ? 1 : 0).v(pts[i].first);
            put(p);
        }
    }

    // What the mover was told to walk to next. off_route: there was nothing on its route. link: the link's number, or -1.
    void next(int ent, bool off_route, std::int64_t link) noexcept {
        if (!valid(ent)) return;
        bots_[idx(ent)].off_route = off_route;
        if (link >= 0) bots_[idx(ent)].link = link;
    }

    template <class Left> void end_step(int ent, const Step& s, Left&& left) {
        if (!valid(ent)) return;
        Bot& b = bots_[idx(ent)];
        if (!b.alive) return;
        std::uint32_t wait = s.wait;
        if (s.after.yields > s.before.yields) wait |= kWaitFight;
        if (s.after.defers > s.before.defers) wait |= kWaitRoute;
        if (s.status == 1u && s.act == 0u && s.goal && inside(s)) wait |= kWaitBrake;
        if (s.sees) b.seen_ms = s.now_ms;
        b.busy_any |= s.busy;
        b.wait |= wait;
        b.parts_any |= s.parts;
        ++b.steps;
        mover(ent, b, s);
        parts(ent, b, s);

        const std::int32_t slot = s.now_ms / kSampleMs;
#ifndef STUCK_MUTANT_SAMPLES_EVERY_STEP
        if (b.sampled && slot == b.slot) return;
#endif
        b.sampled = true;
        b.slot = slot;
        Line l(Type::kSample);
        l.i(s.now_ms).i(ent).i(b.life).i(b.team).i(s.role).v(s.pos).f(s.vel.x).f(s.vel.y);
        l.i(s.goal ? 1 : 0).u(static_cast<std::uint64_t>(s.src)).i(s.src == Source::kBrain ? s.intent : 0).u(s.seq);
        l.v(s.goal_pos).f(s.radius).i(s.goal_parts).i(s.stance).i(s.pace).u(s.status).u(s.act);
        l.u(b.route).u(static_cast<std::uint64_t>(b.plan)).f(b.plan == Plan::kFound ? left() : -1.0f);
        l.i(s.target ? 1 : 0).i(s.sees ? 1 : 0).i(b.seen_ms);
        l.u(s.busy).u(b.busy_any).u(b.wait).u(b.parts_any);
        l.i(s.health).i(s.on_ground ? 1 : 0).u(s.pm_flags).f(s.run_speed).u(b.steps);
        put(l);
#ifndef STUCK_MUTANT_KEEPS_THE_OLD_BITS
        b.busy_any = b.wait = b.parts_any = 0u;
#endif
        b.steps = 0u;
    }

    void death(int ent, int killer, std::int32_t now_ms) {
        if (!valid(ent) || !bots_[idx(ent)].alive) return;
        Bot& b = bots_[idx(ent)];
        end_parts(ent, now_ms);
        Line l(Type::kDeath);
        l.i(now_ms).i(ent).i(b.life).i(killer >= 0 && killer < 64 ? killer : -1).v(b.pos);
        put(l);
        b.alive = false;
    }

    void leave(int ent, std::int32_t now_ms) {
        if (!valid(ent) || !bots_[idx(ent)].alive) return;
        end_life(ent, now_ms);
    }

    void objs_clear() noexcept {
        if (!sink_) return;
        ++gen_;
        objs_open_ = true;
    }

    void obj(int slot, std::int32_t now_ms, int kind, int owner, float radius, std::uint32_t flags, const V3& pos) {
        if (!sink_ || slot < 0 || slot >= kMaxObjs) return;
        Obj& o = objs_[static_cast<std::size_t>(slot)];
        const bool same = o.live && o.kind == kind && o.owner == owner && o.radius == radius && o.flags == flags &&
                          o.pos.x == pos.x && o.pos.y == pos.y && o.pos.z == pos.z;
        o = Obj{true, gen_, kind, owner, radius, flags, pos};
        if (!same) put_obj(slot, now_ms);
    }

private:
    struct Bot {
        bool alive = false, sampled = false, off_route = false;
        std::int32_t life = 0, spawn = 0, now_ms = 0, slot = 0, seen_ms = -1;
        int team = 0;
        V3 pos{};
        std::uint32_t route = 0;
        Plan plan = Plan::kNone;      // the last route request's answer...
        Plan asked = Plan::kNone;     // ...and this step's
        std::int64_t link = -1;
        std::uint32_t busy_any = 0, wait = 0, parts_any = 0, steps = 0;
        std::uint32_t parts_on = 0;
        std::array<std::uint32_t, kParts> part_n{}, uses{};
    };
    struct Obj {
        bool live = false;
        std::uint32_t gen = 0;
        int kind = 0, owner = 0;
        float radius = 0.0f;
        std::uint32_t flags = 0;
        V3 pos{};
    };

    // One line. Fields are separated by one space. A field that would not fit, or a float that is not a number, is "-".
    class Line {
    public:
        explicit Line(Type t) : type(t) { raw(kInfo[static_cast<std::size_t>(t)].name); }
        // to_chars and not snprintf: a sample has about 40 numbers, and snprintf took most of its time.
        Line& i(std::int64_t v) {
            char one[24];
            return word(one, std::to_chars(one, one + sizeof(one), v).ptr);
        }
        Line& u(std::uint64_t v) {
            char one[24];
            return word(one, std::to_chars(one, one + sizeof(one), v).ptr);
        }
        Line& f(float v) {
            if (!std::isfinite(v)) return s("-");
            char one[64];  // the largest float has 39 digits before the point
            return word(one, std::to_chars(one, one + sizeof(one), v, std::chars_format::fixed, 1).ptr);
        }
        Line& v(const V3& p) { return f(p.x).f(p.y).f(p.z); }
        Line& s(const char* t) {
            char one[64];
            std::size_t n = 0;
            for (; t && *t && n < sizeof(one); ++t) {
                const char c = *t;
                one[n++] = (c > ' ' && c < 0x7F) ? c : '_';  // one word, so the line keeps its columns
            }
            if (n == 0u) one[n++] = '-';
            return word(one, one + n);
        }
        const char* data() const noexcept { return text_; }
        std::size_t size() const noexcept { return size_; }
        Type type;

    private:
        Line& word(const char* from, const char* to) noexcept {
            if (size_ + 1u + static_cast<std::size_t>(to - from) <= sizeof(text_)) {
                text_[size_++] = ' ';
                for (; from != to; ++from) text_[size_++] = *from;
            }
            return *this;
        }
        void raw(const char* t) noexcept {
            for (; *t && size_ < sizeof(text_); ++t) text_[size_++] = *t;
        }
        char text_[1024];  // only the first size_ bytes are used
        std::size_t size_ = 0;
    };

    static constexpr std::size_t idx(int ent) noexcept { return static_cast<std::size_t>(ent); }
    bool valid(int ent) const noexcept { return sink_ && ent >= 0 && ent < kMaxBots; }

    static bool inside(const Step& s) noexcept {
        const float dx = s.pos.x - s.goal_pos.x, dy = s.pos.y - s.goal_pos.y;
        const float r = std::max(s.radius, 4.0f);  // the mover's own smallest radius
        return dx * dx + dy * dy <= r * r;
    }

    void mover(int ent, Bot& b, const Step& s) {
        const Counts &p = s.before, &q = s.after;
        const bool rose = q.arrivals > p.arrivals || q.bad_paths > p.bad_paths || q.stuck_replans > p.stuck_replans ||
                          q.bpr_arms > p.bpr_arms || q.bpr_ok > p.bpr_ok || q.bpr_fails > p.bpr_fails ||
                          q.proc_links > p.proc_links || q.proc_ok > p.proc_ok || q.proc_fails > p.proc_fails ||
                          q.jumps > p.jumps || q.jumps_ok > p.jumps_ok || q.jumps_failed > p.jumps_failed;
        if (!rose) return;
        BadPath why = BadPath::kNone;
        if (q.bad_paths > p.bad_paths) {
#ifndef STUCK_MUTANT_BLAMES_THE_ROUTE
            why = b.asked == Plan::kNotFound ? BadPath::kNoRoute : b.off_route ? BadPath::kOffRoute : BadPath::kStill;
#else
            why = BadPath::kNoRoute;
#endif
        }
        Line l(Type::kMover);
        l.i(s.now_ms).i(ent).i(b.life).v(s.pos).u(s.link_kind).i(b.link).u(static_cast<std::uint64_t>(why));
        const auto up = [&l](std::uint64_t x, std::uint64_t y) { l.i(static_cast<std::int64_t>(y - x)); };
        up(p.plans, q.plans);
        up(p.defers, q.defers);
        up(p.arrivals, q.arrivals);
        up(p.bad_paths, q.bad_paths);
        up(p.stuck_replans, q.stuck_replans);
        up(p.bpr_arms, q.bpr_arms);
        up(p.bpr_ok, q.bpr_ok);
        up(p.bpr_fails, q.bpr_fails);
        up(p.proc_links, q.proc_links);
        up(p.proc_ok, q.proc_ok);
        up(p.proc_fails, q.proc_fails);
        up(p.jumps, q.jumps);
        up(p.jumps_ok, q.jumps_ok);
        up(p.jumps_failed, q.jumps_failed);
        up(p.yields, q.yields);
        put(l);
    }

    void put_part(int ent, Bot& b, std::uint32_t k, bool on, std::int32_t now_ms) {
        Line l(Type::kPart);
        l.i(now_ms).i(ent).i(b.life).s(kPartNames[k]).i(on ? 1 : 0).u(b.part_n[k]);
        put(l);
    }

    // One line when a part starts or stops, and both when its use's number changes.
    void parts(int ent, Bot& b, const Step& s) {
        for (std::uint32_t k = 0; k < kParts; ++k) {
            const std::uint32_t bit = 1u << k;
            const bool now = (s.parts & bit) != 0u, was = (b.parts_on & bit) != 0u;
            const std::uint32_t n = s.part_n[k];
#ifndef STUCK_MUTANT_JOINS_TWO_APPROACHES
            const bool other = now && was && n != 0u && n != b.part_n[k];
#else
            const bool other = false;
#endif
            if (now == was && !other) continue;
            if (was) put_part(ent, b, k, false, s.now_ms);
            b.parts_on &= ~bit;
            if (!now) continue;
            b.parts_on |= bit;
            b.part_n[k] = n != 0u ? n : ++b.uses[k];
            put_part(ent, b, k, true, s.now_ms);
        }
    }

    void end_parts(int ent, std::int32_t now_ms) {
        Bot& b = bots_[idx(ent)];
        for (std::uint32_t k = 0; k < kParts; ++k) {
            if (b.parts_on & (1u << k)) put_part(ent, b, k, false, now_ms);
        }
        b.parts_on = 0u;
    }

    // Its life ended without a death: a team change, a new round, or it left the match.
    void end_life(int ent, std::int32_t now_ms) {
        Bot& b = bots_[idx(ent)];
        end_parts(ent, now_ms);
        Line l(Type::kLeave);
        l.i(now_ms).i(ent).i(b.life);
        put(l);
        b.alive = false;
    }

    void put_obj(int slot, std::int32_t now_ms) {
        const Obj& o = objs_[static_cast<std::size_t>(slot)];
        Line l(Type::kObj);
        l.i(now_ms).i(slot).i(o.live ? o.kind : 0).i(o.owner).f(o.radius).u(o.flags).v(o.pos);
        put(l);
    }

    // The script clears the list and sends all of it again, in one go. What it didn't send again is gone (kind 0).
    void end_objs(std::int32_t now_ms) {
        if (!objs_open_) return;
        objs_open_ = false;
        for (int i = 0; i < kMaxObjs; ++i) {
            Obj& o = objs_[static_cast<std::size_t>(i)];
            if (!o.live || o.gen == gen_) continue;
            o.live = false;
#ifndef STUCK_MUTANT_KEEPS_OLD_OBJECTIVES
            put_obj(i, now_ms);
#else
            (void)now_ms;
#endif
        }
    }

    // Counted as asked before anything can go wrong with it, so every lost line shows.
    void put(const Line& l) {
#ifndef STUCK_MUTANT_COUNTS_ONLY_WHAT_IT_WROTE
        ++asked_[static_cast<std::size_t>(l.type)];
#endif
        if (append(l, false)) {
            ++lines_;
#ifdef STUCK_MUTANT_COUNTS_ONLY_WHAT_IT_WROTE
            ++asked_[static_cast<std::size_t>(l.type)];
#endif
        }
        if (buf_.size() >= kFlushAt) flush();
    }

    // The end line always fits, because it says what was lost.
    bool append(const Line& l, bool last) {
        if (failed_) return false;
        if (!last && (full_ || bytes_ + buf_.size() + l.size() + 1u > max_bytes_)) {
            full_ = true;
            return false;
        }
        buf_.append(l.data(), l.size());
        buf_ += '\n';
        return true;
    }

    void flush() {
        if (!sink_ || buf_.empty() || failed_) return;
        if (!sink_->write(buf_.data(), buf_.size())) failed_ = true;
        bytes_ += buf_.size();
        buf_.clear();
    }

    Sink* sink_ = nullptr;
    std::string buf_;
    std::uint64_t bytes_ = 0, max_bytes_ = kMaxBytes, lines_ = 0;
    bool full_ = false, failed_ = false;
    std::array<std::uint64_t, kTypes> asked_{};
    std::array<Bot, kMaxBots> bots_{};
    std::array<Obj, kMaxObjs> objs_{};
    std::uint32_t gen_ = 0;
    bool objs_open_ = false;
    bool has_lobby_ = false;
    int chemistry_ = -1;
    std::uint64_t seed_ = 0;
};

}  // namespace botstuck
