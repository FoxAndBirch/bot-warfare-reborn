#pragma once
#include "hal/game_traits.hpp"
// After an enemy ducks out of sight, a bot watches the edge it would come back from, not the wall.
//
// Pure engine-free logic. Once a target is out of sight:
//   0 to 1200 ms     the planner aims at the point where it was last seen (no_trace_look_ms);
//   up to 4000 ms    the target still counts (remember_ms), so the corridor does not move the bot (FM_OFF) and gives
//                    no look, and the belief and hearing looks stay off. Unless the brain or a script sets a look,
//                    the body writes no view (VIEW_YIELD_REMOTE). Then the bot turns to its stored view, probably
//                    the one from its spawn; with bots_view_hold, it keeps its view.
// With the switch on, from 400 ms after the last sight until the target is forgotten:
//   look   at the edge (find_edge below). Every look point is in clear view of the bot's eye. No edge: no look from
//          here, and today's looks apply;
//   move   free_move: the corridor walks on. careful (the enemy was last seen within 450 units): no sprint, weapon up.
// In the first 400 ms nothing changes.
//
// NO HIDDEN POSITIONS. The only enemy position here is the one the eyes saved when this bot last saw the target, with
// its velocity then (Contact last_seen_pos and last_seen_vel). There is no input for where the enemy is now.
//
// The switch is bots_lost_sight, off by default. Off: no sight checks, no look and no movement change. The steps the
// rule would apply to are counted either way, so runs with it on and off can be compared.
//
// WIRING (in botnav_body_glue.inl). Call step once per body step, after the brain's look and the
// plant/defuse block, and before the corridor step:
//   clear(eye, pt)    nothing solid on the WHOLE line. Not is_look_clear_of_wall, which checks only the first 120 units.
//   corner, beyond    the last NextStep from query_next (a walk step's point and look_ahead), with the same level and
//                     goal_seq. A link's take or land is not a corner.
//   hands_free        no HoldFireHands, no plant or defuse, no native throw.
//   look_free         no script set a look. A look the brain set at this step may be replaced.
//   out.look          set look_mode = OverrideSoft, look_pt, has_look_pt = true, and PlannerIn.lost_hold_ms = kHoldMs.
//                     That ends the planner's aim at the last point at 400 ms instead of no_trace_look_ms, but not
//                     before its after-fire ends.
//   out.free_move     CorridorIn.has_target = false. Nothing else that reads has_target changes.
//   out.careful       pace_pref = 2 if it was 1 (sprint).
// Call clear(bot) in the slot resets (death, spawn, disconnect), and clear_all() at a round or map change.
#include "botnav_edge_resolve.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botlost {

// The same size as botbody::kBotBodyMaxSlots; the glue asserts it.
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;

constexpr std::int32_t kHoldMs = 400;          // a human's hold on the spot where it vanished
constexpr std::int32_t kRememberMs = 4000;     // the eyes' remember_ms
constexpr float kCarefulU = 450.0f;            // flat, to the last seen spot
constexpr float kTooCloseU = 64.0f;            // flat; closer than this there is no edge to watch
constexpr float kChestZ = 50.0f;               // above the feet
constexpr float kHeadZ = 62.0f;
constexpr float kMovingUps = 40.0f;            // flat or sideways speed that counts as a direction
constexpr float kPathS = 0.8f;                 // how far along its last direction the edge is looked for
constexpr float kPathMaxU = 220.0f;
constexpr int kPathHalvings = 3;               // 220 units to about 28
constexpr float kCornerMinU = 24.0f;           // the bot's next path corner, from its eye
constexpr float kCornerMaxU = 350.0f;
constexpr float kCornerCos = 0.5f;             // within 60 degrees of the last seen spot
constexpr float kCornerOutU = 16.0f;           // past the corner, into the open side
constexpr float kSideStepDeg = 18.0f;          // first gap check, then twice as far
constexpr int kSideHalvings = 2;               // 18 degrees to 4.5
constexpr int kMaxRays = 7;                    // the most one search can take
constexpr std::int32_t kSearchMs = 500;        // a new search needs this long ...
constexpr float kSearchMoveU = 48.0f;          // ... and this much movement, flat

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline float flat_dist(const V3& a, const V3& b) noexcept {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
}

// Where the bot looks. kSpot: the last seen spot, in view with no edge on its way. kPath: the last spot in view along
// its last direction. kTop: above low cover. kCorner: just past the next corner of the bot's own path. kSide: the
// nearest gap beside what hides it.
enum class Kind : std::uint32_t { kNone = 0u, kSpot = 1u, kPath = 2u, kTop = 3u, kCorner = 4u, kSide = 5u };
constexpr std::size_t kKinds = 6u;

struct EdgeIn {
    V3 eye{};
    V3 bot_vel{};
    V3 last_seen{};                // its feet when this bot last saw it
    V3 last_vel{};                 // its velocity then
    bool has_corner = false;
    V3 corner{};                   // the bot's next path corner, on the floor
    bool has_beyond = false;
    V3 beyond{};                   // the path point after it
};

struct Edge {
    Kind kind = Kind::kNone;
    V3 pt{};
    int rays = 0;
};

// Delegates directly to shared botedge::find_revealing_edge (zero duplicated geometry, zero 4.0 s seam jump).
// clear(from, to): nothing solid on the whole line. The point returned was checked clear, except for kNone.
template <class ClearFn>
inline Edge find_edge(const EdgeIn& in, ClearFn&& clear_line) {
    botedge::EdgeIn ein{};
    ein.eye = botedge::V3{in.eye.x, in.eye.y, in.eye.z};
    ein.bot_vel = botedge::V3{in.bot_vel.x, in.bot_vel.y, in.bot_vel.z};
    ein.cue_feet = botedge::V3{in.last_seen.x, in.last_seen.y, in.last_seen.z};
    ein.cue_vel = botedge::V3{in.last_vel.x, in.last_vel.y, in.last_vel.z};
    ein.allow_vanish_vel = true;
    ein.has_corner = in.has_corner;
    ein.corner = botedge::V3{in.corner.x, in.corner.y, in.corner.z};
    ein.has_beyond = in.has_beyond;
    ein.beyond = botedge::V3{in.beyond.x, in.beyond.y, in.beyond.z};
    ein.corner_offset_toward_cue = false;
#ifndef LOST_MUTANT_NO_CLOSE_LIMIT
    ein.too_close_u = kTooCloseU;
#else
    ein.too_close_u = 1.0f;
#endif
#ifndef LOST_MUTANT_ANY_CORNER
    ein.corner_cos_min = kCornerCos;
    ein.corner_max_u = kCornerMaxU;
#else
    ein.corner_cos_min = -1.0f;
    ein.corner_max_u = 1e9f;
#endif

    botedge::Options opt{};
#ifdef LOST_MUTANT_NO_PATH
    opt.enable_vanish = false;
#endif
#ifdef LOST_MUTANT_AIMS_PAST_THE_EDGE
    opt.vanish_return_hi = true;
#endif
#ifdef LOST_MUTANT_NO_TOP
    opt.enable_cover_top = false;
#endif
#ifdef LOST_MUTANT_NO_CORNER
    opt.enable_corner = false;
#endif
#ifdef LOST_MUTANT_CORNER_UNCHECKED
    opt.verify_corner_clear = false;
#endif
#ifdef LOST_MUTANT_WRONG_SIDE
    opt.invert_side = true;
#endif
#ifdef LOST_MUTANT_NO_SIDE_HALVING
    opt.enable_side_halving = false;
#endif

    const botedge::EdgeOut eo = botedge::find_revealing_edge(
        ein,
        [&](const botedge::V3& a, const botedge::V3& b) {
            return static_cast<bool>(clear_line(V3{a.x, a.y, a.z}, V3{b.x, b.y, b.z}));
        },
        opt);

    Edge out{};
    out.pt = V3{eo.pt.x, eo.pt.y, eo.pt.z};
    out.rays = eo.rays;
    switch (eo.kind) {
        case botedge::Kind::kDirectSpot: out.kind = Kind::kSpot; break;
        case botedge::Kind::kVanishEdge: out.kind = Kind::kPath; break;
        case botedge::Kind::kCoverTop:   out.kind = Kind::kTop; break;
        case botedge::Kind::kPathCorner: out.kind = Kind::kCorner; break;
        case botedge::Kind::kPortal:     out.kind = Kind::kCorner; break;
        case botedge::Kind::kSideEdge:   out.kind = Kind::kSide; break;
        case botedge::Kind::kNone:
        default:                         out.kind = Kind::kNone; break;
    }
    return out;
}

// What the body knows about the bot at this step.
struct StepIn {
    std::int32_t now_ms = 0;
    bool alive = false;
    bool remote = false;
    bool flashed = false;
    bool kill_tail = false;
    bool melee_rush = false;
    bool hands_free = false;
    bool look_free = false;
    bool has_target = false;           // PlannerIn has_target
    bool visible = false;              // PlannerIn target_visible
    bool orient_only = false;          // PlannerIn target_orient_only
    int target_ent = -1;
    std::int32_t target_seq = 0;       // PlannerIn target_spawn_seq
    std::int32_t no_trace_ms = 0;      // PlannerIn target_no_trace_ms
    std::int32_t remember_ms_override = 0;  // bots_foresight: 0 -> default kRememberMs (4000 ms), else 8000-10000 ms
    bool allow_orient_only = false;         // bots_foresight: capture orient_only doorway glimpses
    V3 origin{};
    EdgeIn edge{};
};

struct StepOut {
    bool look = false;
    V3 look_pt{};
    Kind kind = Kind::kNone;
    bool free_move = false;
    bool careful = false;
};

struct Counters {
    // Body steps (50 ms each), with the switch on or off.
    std::uint64_t steps = 0u;          // the rule applied
    std::uint64_t busy = 0u;           // it would have, but the bot was flashed, rushing, in a kill tail, or its hands busy
    std::uint64_t losses = 0u;         // lost targets with at least one such step
    // With the switch on only.
    std::uint64_t look_taken = 0u;     // a script's look was kept instead
    std::uint64_t searches = 0u;
    std::uint64_t rays = 0u;           // every sight check, searches and re-checks
    std::uint64_t kept = 0u;           // a new search found nothing, and the old point was still in view
    std::array<std::uint64_t, kKinds> found{};    // searches by result
    std::array<std::uint64_t, kKinds> looks{};    // steps by look; kNone: no look from here
    std::uint64_t free_moves = 0u;
    std::uint64_t carefuls = 0u;
};

class Table {
public:
    // Call once per body step, with the switch on or off.
    template <class ClearFn>
    StepOut step(bool on, int bot, const StepIn& in, ClearFn&& clear_line, Counters& c) {
        StepOut out{};
        if (!valid(bot)) return out;
        Slot& q = slots_[static_cast<std::size_t>(bot)];
        if (!in.alive || in.remote || !in.has_target || (in.orient_only && !in.allow_orient_only) ||
#ifndef LOST_MUTANT_WHILE_VISIBLE
            in.visible ||
#endif
            in.target_ent < 0) {
            q = Slot{};
            return out;
        }
#ifndef LOST_MUTANT_KEEPS_OLD_TARGET
        if (q.live && (q.ent != in.target_ent || q.seq != in.target_seq || in.now_ms < q.last_ms)) q = Slot{};
#endif
#ifndef LOST_MUTANT_NO_HOLD
        if (in.no_trace_ms <= kHoldMs) {
            q = Slot{};            // a new loss, or seen again since: the old edge is not used
            return out;
        }
#else
        if (in.no_trace_ms <= 0) {
            q = Slot{};
            return out;
        }
#endif
#ifndef LOST_MUTANT_NO_END
        const std::int32_t rem_limit = (in.remember_ms_override > 0) ? in.remember_ms_override : kRememberMs;
        if (in.no_trace_ms > rem_limit) {
            q = Slot{};
            return out;
        }
#endif
        if (!finite(in.origin) || !finite(in.edge.eye) || !finite(in.edge.last_seen)) {
            q = Slot{};
            return out;
        }
        if (!q.live) {
            q.live = true;
            q.ent = in.target_ent;
            q.seq = in.target_seq;
        }
        q.last_ms = in.now_ms;
#ifndef LOST_MUTANT_IGNORES_BUSY
        if (in.flashed || in.kill_tail || in.melee_rush || !in.hands_free) {
            ++c.busy;
            return out;
        }
#endif
        ++c.steps;
        if (!q.counted) {
            q.counted = true;
            ++c.losses;
        }
#ifndef LOST_MUTANT_SWITCH_IGNORED
        if (!on) return out;
#else
        (void)on;
#endif
#ifndef LOST_MUTANT_NO_MOVE
        out.free_move = true;
        ++c.free_moves;
#endif
#ifndef LOST_MUTANT_NEVER_CAREFUL
        if (flat_dist(in.origin, in.edge.last_seen) <= kCarefulU) {
            out.careful = true;
            ++c.carefuls;
        }
#endif
#ifndef LOST_MUTANT_OVERRIDES_SCRIPT_LOOK
        if (!in.look_free) {
            ++c.look_taken;
            return out;
        }
#endif
#ifndef LOST_MUTANT_SEARCHES_EVERY_STEP
        const bool due = !q.searched || (in.now_ms - q.search_ms >= kSearchMs &&
                                         flat_dist(in.origin, q.search_at) >= kSearchMoveU);
#else
        const bool due = true;
#endif
        if (due) {
            const Edge e = find_edge(in.edge, clear_line);
            ++c.searches;
            c.rays += static_cast<std::uint64_t>(e.rays);
            ++c.found[static_cast<std::size_t>(e.kind)];
            q.searched = true;
            q.search_ms = in.now_ms;
            q.search_at = in.origin;
            if (e.kind != Kind::kNone) {
                q.kind = e.kind;
                q.pt = e.pt;
            } else if (q.kind != Kind::kNone) {
#ifndef LOST_MUTANT_KEEPS_A_HIDDEN_POINT
                ++c.rays;
                if (clear_line(in.edge.eye, q.pt)) {
                    ++c.kept;
                } else {
                    q.kind = Kind::kNone;
                }
#else
                ++c.kept;
#endif
            }
        }
        ++c.looks[static_cast<std::size_t>(q.kind)];
        if (q.kind != Kind::kNone) {
            out.look = true;
            out.look_pt = q.pt;
            out.kind = q.kind;
        }
        return out;
    }

    // Death, spawn and disconnect of one bot.
    void clear(int bot) noexcept {
        if (valid(bot)) slots_[static_cast<std::size_t>(bot)] = Slot{};
    }

    // A round change or a map change.
    void clear_all() noexcept {
#ifndef LOST_MUTANT_ROUND_KEEPS_EDGES
        for (auto& q : slots_) q = Slot{};
#endif
    }

private:
    struct Slot {
        bool live = false;
        bool counted = false;
        bool searched = false;
        int ent = -1;
        std::int32_t seq = 0;
        std::int32_t last_ms = 0;
        std::int32_t search_ms = 0;
        V3 search_at{};
        Kind kind = Kind::kNone;
        V3 pt{};
    };

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }

    std::array<Slot, static_cast<std::size_t>(kMaxBots)> slots_{};
};

}  // namespace botlost
