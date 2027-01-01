#pragma once
// A bot looks back along the line of a shot that just missed it.
//
// Pure engine-free logic. The glue calls on_shot() for each bullet
// fired, want_look() once per body step (before botnav_hear_look.hpp's), and clear() or clear_all() where it clears
// the heard steps. bottickfix.dll does not include it.
//
// Matches legacy _bot_senses.gsc near-miss behavior with default thresholds:
// an enemy's shot within hearing (2200 units, 2860 for loud guns, 800 silenced), at most one per shooter every 150 ms,
// that passes within 150 units of the point 40 above the bot's feet, 64 to 4000 units along the line. The line is the
// shooter's view direction, so weapon spread is left out. A shot that hits the bot counts too. New: a trace along the
// line, because a shot that hits a wall first never passed the bot.
//
// What the bot learns is one DIRECTION: back along the line, with a random error. The table keeps nothing else of the
// shot: not the shooter's position, distance, area or number. Belief gets nothing from here. (The old look aimed at
// the shooter's exact eye.)
//
// After its reaction time the bot looks that way for at most 2 s, once per near miss. Further near misses in that time
// change nothing, so a burst neither restarts the reaction nor sharpens the direction. botnav_hear_look.hpp's
// look_mode() decides: standing still or moving that way, it looks; otherwise it glances for 0.6 s, at most once in
// 3 s (also over several near misses) and never while sprinting. It never overrides a target, a kill-tail look, a look
// set by a script or the brain, or busy hands. There is no break for cover.
//
// The switch is off by default. With it off, on_shot() only counts shots and near misses (before the wall check): it
// traces nothing and keeps nothing, and want_look() never looks.
#include "botnav_hear_look.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstdint>

namespace botmiss {

using bothear::LookIn;
using bothear::Mode;
using bothear::V3;

constexpr int kMaxBots = bothear::kMaxBots;

constexpr float kMissU = 260.0f;            // bots_senses_nearmiss (~6.6 m)
constexpr float kAlongMinU = 64.0f;
constexpr float kAlongMaxU = 4000.0f;
constexpr float kEarZ = 40.0f;              // above the feet
constexpr float kHearU = 2200.0f;           // bots_senses_gunfire
constexpr float kHearLoudU = 2860.0f;       // x 1.3: MG, sniper, shotgun
constexpr float kHearSilencedU = 800.0f;    // bots_senses_silenced (muzzle sound)
constexpr float kWhizSilencedU = 2000.0f;   // supersonic crack / wall snap (~50 m)
constexpr std::int32_t kShotEveryMs = 150;  // per shooter
constexpr std::uint32_t kFrameTraces = 8u;  // for all shots in one frame together

constexpr std::int32_t kReactMinMs = 150;   // the old harm_floor, where it was set
constexpr std::int32_t kReactMaxMs = 1000;
constexpr std::int32_t kLifeMs = 2000;      // after the reaction
constexpr std::int32_t kFreshWhizHoldMs = 2200;  // Full hold turn on fresh bullet whiz even while sprinting
constexpr float kYawErrorDeg = 10.0f;
constexpr float kPitchErrorDeg = 5.0f;
constexpr float kMaxPitchDeg = 30.0f;       // never up at the sky or down at its feet
constexpr float kLookU = 500.0f;            // how far off the look point is, whatever the shooter's distance

constexpr float kDegToRad = 3.14159265f / 180.0f;

inline float hear_range(bool silenced, bool loud) noexcept {
    return silenced ? kHearSilencedU : (loud ? kHearLoudU : kHearU);
}

inline float hear_range(bool silenced, bool loud, float gunfire_u, float silenced_u) noexcept {
    if (silenced) {
        return (std::isfinite(silenced_u) && silenced_u > 0.0f) ? silenced_u : 0.0f;
    }
    const float base = (std::isfinite(gunfire_u) && gunfire_u > 0.0f) ? gunfire_u : 0.0f;
    return loud ? (base * 1.3f) : base;
}

// Bullet-whiz detection range (supersonic crack / wall snap, decoupled from suppressed muzzle audio).
inline float whiz_range(bool silenced, bool loud, float gunfire_u) noexcept {
    const float base = (std::isfinite(gunfire_u) && gunfire_u > 0.0f) ? gunfire_u : 0.0f;
    if (base <= 0.0f) return 0.0f;
    if (silenced) return (base < kWhizSilencedU) ? base : kWhizSilencedU;
    return loud ? (base * 1.3f) : base;
}

// Monotonic directional uncertainty for near-miss looks:
// distant scaling (1.20x, cap 45 deg) applies equally to loud & silenced first,
// then silenced multiplier (1.15x, cap 50 deg, non-Unfair) applies on top so
// silenced_yaw_err >= loud_yaw_err across every tier and distance.
inline float compute_near_miss_yaw_err(float base_yaw_err,
                                       bool soften_distant,
                                       bool distant,
                                       bool silenced,
                                       bool unfair) noexcept {
    float err = base_yaw_err;
    if (soften_distant && distant) {
        err *= 1.20f;
        if (err > 45.0f) err = 45.0f;
    }
    if (silenced && !unfair) {
        err *= 1.15f;
        if (err > 50.0f) err = 50.0f;
    }
    return err;
}

inline float compute_burst_yaw_err(float base_yaw_err,
                                   float game_sense,
                                   bool soften_distant,
                                   bool distant,
                                   bool silenced,
                                   bool unfair) noexcept {
    float err = compute_near_miss_yaw_err(base_yaw_err, soften_distant, distant, silenced, unfair) * 0.5f;
    if (silenced && !unfair) {
        if (game_sense <= 30.0f && err < 20.0f) {
            err = 20.0f;
        } else if (game_sense <= 55.0f && err < 14.0f) {
            err = 14.0f;
        }
    }
    return err;
}

// The unit direction of view angles (pitch down is positive, as in the game)
inline V3 forward_of(float pitch_deg, float yaw_deg) noexcept {
    const float p = pitch_deg * kDegToRad;
    const float y = yaw_deg * kDegToRad;
    return V3{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

struct Shot {
    int shooter = -1;
    int team = 0;              // 1 axis, 2 allies
    bool teambased = true;
    V3 eye{};
    V3 dir{};                  // forward_of() the shooter's view angles
    float hear_u = 0.0f;       // hear_range()
    std::int32_t now_ms = 0;
    bool silenced = false;     // true when shooter fired a suppressed weapon
};

// A bot that could be missed. listens: a living native bot, not in a remote.
struct Ear {
    bool listens = false;
    int team = 0;
    V3 origin{};
    std::int32_t react_ms = 250;   // the bot's own init_react_ms, so difficulty scales it
    float game_sense = 50.0f;      // 0..100 (used when skill_sheet_on == true)
    bool skill_sheet_on = false;   // false = legacy kYawErrorDeg (10 deg), no softening
    bool unfair_override = false;  // true = Unfair (10 deg, no softening)
};

struct Counters {
    std::uint64_t shots = 0u;        // shots tested, switch on or off
    std::uint64_t near_misses = 0u;  // shot and bot pairs, switch on or off, before the wall check
    // Only with the switch on. Every near miss then ends as one of the next four.
    std::uint64_t held = 0u;         // the bot was still reacting to an earlier one
    std::uint64_t capped = 0u;       // no trace left in this frame
    std::uint64_t walled = 0u;       // a wall stopped the shot first, or the trace failed
    std::uint64_t cues = 0u;         // the bot noticed it
    std::uint64_t traces = 0u;
    // Body steps (50 ms each) in which the rule said to look
    std::uint64_t busy_target = 0u;  // but the bot had a target
    std::uint64_t busy_tail = 0u;    // ... or a kill-tail look
    std::uint64_t busy_look = 0u;    // ... or look_free was false: a script's or the brain's look, or busy hands
    std::uint64_t wall = 0u;         // ... or a wall is close in the way
    std::array<std::uint64_t, bothear::kModes> sent{};
    std::uint64_t looks = 0u;        // cues with at least one sent step
};

class Table {
public:
    explicit Table(std::uint64_t seed = 0x6E6561726D697373ull) noexcept : rng_(seed) {}

    // Live menu dial override (bots_senses_nearmiss; 0 disables near-miss snaps). Default remains kMissU (MW3-identical).
    void set_miss_radius_u(float u) noexcept {
        if (!std::isfinite(u) || u <= 0.0f) {
            miss_u_ = 0.0f;
        } else {
            miss_u_ = (u > 500.0f) ? 500.0f : u;
        }
    }
    float miss_radius_u() const noexcept { return miss_u_; }

    // One bullet was fired. line_clear(a, b): nothing solid from a to b. It must answer false if the trace fails or
    // starts inside something solid. Returns how many bots noticed a near miss.
    template <class ClearFn>
    int on_shot(bool on, const Shot& s, const std::array<Ear, static_cast<std::size_t>(kMaxBots)>& ears,
                ClearFn&& line_clear, Counters& c) {
        if (!(miss_u_ > 0.0f)) return 0;
        if (!valid(s.shooter) || !bothear::finite(s.eye) || !bothear::finite(s.dir) || !std::isfinite(s.hear_u)) {
            return 0;
        }
        const float len2 = dot(s.dir, s.dir);
        if (!(len2 > 0.98f && len2 < 1.02f)) return 0;
#ifndef NEARMISS_MUTANT_NO_SHOT_LIMIT
        LastShot& last = last_shot_[static_cast<std::size_t>(s.shooter)];
        // Not after the clock has gone back: then the last shot is from before a map change.
        if (last.set && s.now_ms >= last.t_ms && s.now_ms - last.t_ms < kShotEveryMs) return 0;
        last.set = true;
        last.t_ms = s.now_ms;
#endif
        ++c.shots;
        if (s.now_ms != frame_ms_) {
            frame_ms_ = s.now_ms;
            frame_traces_ = 0u;
        }

        int noticed = 0;
        for (int bot = 0; bot < kMaxBots; ++bot) {
            const Ear& e = ears[static_cast<std::size_t>(bot)];
            if (bot == s.shooter || !e.listens || !bothear::finite(e.origin)) continue;
#ifndef NEARMISS_MUTANT_TEAMMATES_COUNT
            if (s.teambased && ((s.team != 1 && s.team != 2) || (e.team != 1 && e.team != 2) || e.team == s.team)) {
                continue;
            }
#endif
            const V3 ear{e.origin.x, e.origin.y, e.origin.z + kEarZ};
            const V3 v{ear.x - s.eye.x, ear.y - s.eye.y, ear.z - s.eye.z};
#ifndef NEARMISS_MUTANT_NO_HEARING_RANGE
            if (dot(v, v) > s.hear_u * s.hear_u) continue;
#endif
            const float along = dot(v, s.dir);
#ifdef NEARMISS_MUTANT_BEHIND_COUNTS
            if (along > kAlongMaxU) continue;
#else
            if (along < kAlongMinU || along > kAlongMaxU) continue;
#endif
            const V3 at{s.eye.x + s.dir.x * along, s.eye.y + s.dir.y * along, s.eye.z + s.dir.z * along};
            const V3 off{at.x - ear.x, at.y - ear.y, at.z - ear.z};
            if (dot(off, off) >= miss_u_ * miss_u_) continue;
            ++c.near_misses;
            if (!on) continue;

            Cue& q = cues_[static_cast<std::size_t>(bot)];
#ifndef NEARMISS_MUTANT_BURST_RESTARTS
            if (q.live && s.now_ms >= q.t_ms && s.now_ms < q.end_ms) {
                // Sustained burst sharpens incoming direction & extends end_ms
                // without restarting q.ready_ms or burning extra wall traces!
                float burst_yaw_err = kYawErrorDeg * 0.5f;
                if (e.skill_sheet_on) {
                    const botskill::NearMissSkillParams nm = botskill::near_miss_params(e.game_sense, e.unfair_override);
                    const bool distant = dot(v, v) >= nm.distant_min_u * nm.distant_min_u;
                    burst_yaw_err = compute_burst_yaw_err(
                        nm.yaw_error_deg, e.game_sense, nm.soften_distant_or_silenced,
                        distant, s.silenced, e.unfair_override);
                }
                const V3 refine = back_along(s.dir, burst_yaw_err);
                const V3 sum{q.dir.x + refine.x, q.dir.y + refine.y, q.dir.z + refine.z};
                const float sl2 = dot(sum, sum);
                if (sl2 > 1e-4f) {
                    const float inv = 1.0f / std::sqrt(sl2);
                    q.dir = V3{sum.x * inv, sum.y * inv, sum.z * inv};
                }
                q.last_shot_ms = s.now_ms;
                const std::int32_t ext_end = s.now_ms + kLifeMs;
                if (ext_end > q.end_ms) q.end_ms = ext_end;
                ++c.held;
                continue;
            }
#endif
#ifndef NEARMISS_MUTANT_NO_TRACE_CAP
            if (frame_traces_ >= kFrameTraces) {
                ++c.capped;
                continue;
            }
#endif
#ifndef NEARMISS_MUTANT_NO_WALL_CHECK
            ++frame_traces_;
            ++c.traces;
            if (!line_clear(s.eye, at)) {
                ++c.walled;
                continue;
            }
#else
            (void)line_clear;
#endif
            // Skill-scaled yaw uncertainty & distant single-shot softening (bots_skill_sheet == 1).
            float yaw_err_deg = kYawErrorDeg;
            std::int32_t extra_delay_ms = 0;
            if (e.skill_sheet_on) {
                const botskill::NearMissSkillParams nm = botskill::near_miss_params(e.game_sense, e.unfair_override);
                const float dist_sq = dot(v, v);
                const bool distant = dist_sq >= nm.distant_min_u * nm.distant_min_u;
                yaw_err_deg = compute_near_miss_yaw_err(
                    nm.yaw_error_deg, nm.soften_distant_or_silenced, distant, s.silenced, e.unfair_override);
                if (nm.soften_distant_or_silenced && distant) {
                    const float raw_extra = botskill::curve3(e.game_sense, 260.0f, 150.0f, 0.0f);
                    const float clamped_extra = (raw_extra < 0.0f) ? 0.0f : ((raw_extra > 260.0f) ? 260.0f : raw_extra);
                    const std::int32_t max_extra = static_cast<std::int32_t>(std::lround(clamped_extra));
                    extra_delay_ms = (nm.distant_extra_delay_ms < max_extra) ? nm.distant_extra_delay_ms : max_extra;
                    // On Rookie/Casual (game_sense <= 30), a single lone DISTANT silenced whiff (>= 700 u)
                    // only primes awareness; a follow-up shot within 1500 ms triggers the turn.
                    // Close silenced shots (< 700 u) trigger on the first shot.
                    if (s.silenced && e.game_sense <= 30.0f) {
                        SoftWarn& sw = soft_warn_[static_cast<std::size_t>(bot)];
                        const bool repeat_soon = sw.set && s.now_ms >= sw.t_ms && (s.now_ms - sw.t_ms) <= 1500;
                        sw.set = true;
                        sw.t_ms = s.now_ms;
                        if (!repeat_soon) {
                            ++c.held;
                            continue;
                        }
                    }
                }
            }
            q = Cue{};
            q.live = true;
            q.t_ms = s.now_ms;
            q.last_shot_ms = s.now_ms;
#ifndef NEARMISS_MUTANT_NO_REACTION
            const std::int32_t base_react = e.react_ms < kReactMinMs ? kReactMinMs
                                            : (e.react_ms > kReactMaxMs ? kReactMaxMs : e.react_ms);
            const std::int32_t react = base_react + extra_delay_ms;
#else
            const std::int32_t react = 0;
            (void)extra_delay_ms;
#endif
            q.ready_ms = s.now_ms + react;
            q.end_ms = q.ready_ms + kLifeMs;
            q.dir = back_along(s.dir, yaw_err_deg);
#ifdef NEARMISS_MUTANT_EXACT_POSITION
            q.eye = s.eye;
#endif
            ++c.cues;
            ++noticed;
        }
        return noticed;
    }

    // Whether this bot looks toward its near miss at this step, and where. clear_of_wall(point) is asked last. Call it
    // once per body step, after the brain has chosen its look. If it answers true, a heard step must not look.
    template <class ClearFn>
    bool want_look(bool on, int bot, const LookIn& in, ClearFn&& clear_of_wall, V3* out, Counters& c) {
        if (!valid(bot)) return false;
        Cue& q = cues_[static_cast<std::size_t>(bot)];
        if (!q.live) return false;
#ifndef NEARMISS_MUTANT_SWITCH_IGNORED
        if (!on) {
            q = Cue{};
            return false;
        }
#else
        (void)on;
#endif
#ifndef NEARMISS_MUTANT_DEATH_KEEPS_IT
        if (!in.alive) {
            clear(bot);
            return false;
        }
#else
        if (!in.alive) return false;
#endif
        if (in.now_ms < q.t_ms) {  // the clock has gone back: a map change
            clear(bot);
            return false;
        }
#ifndef NEARMISS_MUTANT_NO_LIFE_LIMIT
        if (in.now_ms >= q.end_ms) {
            q = Cue{};
            return false;
        }
#endif
        if (in.now_ms < q.ready_ms) return false;

        const bool looks = look_now(bot, q, in, clear_of_wall, out, c);
#ifndef NEARMISS_MUTANT_LOOKS_TWICE
        // Do NOT self-delete a fresh bullet whiz (<=2.2 s) on transient non-combat interruption;
        // still clear once a live combat target takes over or once the fresh-whiz window expires.
        const bool fresh_whiz = (in.now_ms >= q.last_shot_ms) && ((in.now_ms - q.last_shot_ms) <= kFreshWhizHoldMs);
        if (!looks && q.looked && (in.has_target || !fresh_whiz)) q = Cue{};
#endif
        return looks;
    }

    // Death, spawn and disconnect of one bot.
    void clear(int bot) noexcept {
        if (!valid(bot)) return;
        cues_[static_cast<std::size_t>(bot)] = Cue{};
        last_glance_[static_cast<std::size_t>(bot)] = Glance{};
        last_shot_[static_cast<std::size_t>(bot)] = LastShot{};
        soft_warn_[static_cast<std::size_t>(bot)] = SoftWarn{};
    }

    // A round change or a map change.
    void clear_all() noexcept {
        for (int bot = 0; bot < kMaxBots; ++bot) clear(bot);
        frame_ms_ = -1;
        frame_traces_ = 0u;
    }

    bool has_cue(int bot) const noexcept {
        return valid(bot) && cues_[static_cast<std::size_t>(bot)].live;
    }

private:
    struct Cue {
        bool live = false;
        bool looked = false;
        V3 dir{};                    // from the bot, already with its error
        std::int32_t t_ms = 0;       // the first shot
        std::int32_t last_shot_ms = 0;  // most recent burst shot
        std::int32_t ready_ms = 0;   // the reaction is over
        std::int32_t end_ms = 0;
#ifdef NEARMISS_MUTANT_EXACT_POSITION
        V3 eye{};
#endif
    };
    struct Glance {
        bool set = false;
        std::int32_t t_ms = 0;       // when its 0.6 s started
    };
    struct LastShot {
        bool set = false;
        std::int32_t t_ms = 0;
    };
    struct SoftWarn {
        bool set = false;
        std::int32_t t_ms = 0;
    };

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }

    static float dot(const V3& a, const V3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }

    template <class ClearFn>
    bool look_now(int bot, Cue& q, const LookIn& in, ClearFn&& clear_of_wall, V3* out, Counters& c) {
        if (in.remote || !bothear::finite(in.origin) || !bothear::finite(in.vel) || !bothear::finite(in.eye)) {
            return false;
        }
        Glance& g = last_glance_[static_cast<std::size_t>(bot)];
        std::int32_t since = q.ready_ms;
        if (g.set && in.now_ms >= g.t_ms && q.ready_ms - g.t_ms < bothear::kGlanceEveryMs) since = g.t_ms;
        const V3 at{in.origin.x + q.dir.x * kLookU, in.origin.y + q.dir.y * kLookU, in.origin.z};
        const bool fresh_whiz = (in.now_ms >= q.last_shot_ms) && ((in.now_ms - q.last_shot_ms) <= kFreshWhizHoldMs);
#ifdef NEARMISS_MUTANT_SPRINT_IGNORES_WHIZ
        (void)fresh_whiz;
        const Mode m = bothear::look_mode(at, since, in.origin, in.vel, in.sprinting, in.now_ms);
#else
        // Treat fresh bullet whizzes (<= 2.2 s) as a full Mode::kHold turn even while
        // moving or sprinting (body glue simultaneously drops sprint to pace_pref=2).
        const Mode m = fresh_whiz
                           ? Mode::kHold
                           : bothear::look_mode(at, since, in.origin, in.vel, in.sprinting, in.now_ms);
#endif
        if (m == Mode::kPath) return false;
#ifndef NEARMISS_MUTANT_OVERRIDES_TARGET
        if (in.has_target) {
            ++c.busy_target;
            return false;
        }
#endif
#ifndef NEARMISS_MUTANT_OVERRIDES_KILL_TAIL
        if (in.kill_tail) {
            ++c.busy_tail;
            return false;
        }
#endif
#ifndef NEARMISS_MUTANT_OVERRIDES_BRAIN_LOOK
        if (!in.look_free) {
            ++c.busy_look;
            return false;
        }
#endif
#ifdef NEARMISS_MUTANT_EXACT_POSITION
        const V3 pt = q.eye;
#else
        const V3 pt{in.eye.x + q.dir.x * kLookU, in.eye.y + q.dir.y * kLookU, in.eye.z + q.dir.z * kLookU};
#endif
#ifndef NEARMISS_MUTANT_LOOKS_INTO_WALLS
        if (!clear_of_wall(pt)) {
            ++c.wall;
            return false;
        }
#else
        (void)clear_of_wall;
#endif
        if (m == Mode::kGlance) {
            g.set = true;
            g.t_ms = since + ((in.now_ms - since) / bothear::kGlanceEveryMs) * bothear::kGlanceEveryMs;
        }
        ++c.sent[static_cast<std::size_t>(m)];
        if (!q.looked) {
            q.looked = true;
            ++c.looks;
        }
        *out = pt;
        return true;
    }

    // -1 to 1
    float random11() noexcept {
        std::uint64_t z = (rng_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<float>(z >> 40) * (2.0f / 16777216.0f) - 1.0f;
    }

    V3 back_along(const V3& dir, float yaw_error_deg = kYawErrorDeg) noexcept {
        const float flat = std::sqrt(dir.x * dir.x + dir.y * dir.y);
        float yaw = std::atan2(-dir.y, -dir.x) / kDegToRad;
        float pitch = std::atan2(dir.z, flat) / kDegToRad;  // the shot goes up: look down its line
#ifndef NEARMISS_MUTANT_NO_ERROR
        yaw += yaw_error_deg * random11();
        pitch += kPitchErrorDeg * random11();
#else
        (void)yaw_error_deg;
#endif
        if (pitch > kMaxPitchDeg) pitch = kMaxPitchDeg;
        if (pitch < -kMaxPitchDeg) pitch = -kMaxPitchDeg;
        return forward_of(pitch, yaw);
    }

    std::array<Cue, static_cast<std::size_t>(kMaxBots)> cues_{};
    std::array<Glance, static_cast<std::size_t>(kMaxBots)> last_glance_{};
    std::array<LastShot, static_cast<std::size_t>(kMaxBots)> last_shot_{};
    std::array<SoftWarn, static_cast<std::size_t>(kMaxBots)> soft_warn_{};
    std::uint64_t rng_;
    float miss_u_ = kMissU;
    std::int32_t frame_ms_ = -1;
    std::uint32_t frame_traces_ = 0u;
};

}  // namespace botmiss
