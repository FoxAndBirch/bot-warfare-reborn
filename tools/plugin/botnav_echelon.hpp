#pragma once
// Diagonal Off-Shoulder Echelon Stride (pure header, zero engine raycasts).
//
// When a bot walks behind a moving teammate (bot or human) in an open corridor (>= 72 u wide),
// it offsets smoothly onto an off-shoulder diagonal line (54 u preferred, 38 u fallback) using
// ONLY .bna floor_at + joined probes (0 engine raycasts), cutting single-file friendly-fire columns
// while yielding cleanly to narrow halls (< 72 u), oncoming players, and proactive_bend / go_around.
//
// Wired in botnav_body_glue.inl right after proactive_bend.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "botnav_go_around.hpp"

namespace botechelon {

using botaround::Act;
using botaround::Dir;
using botaround::In;
using botaround::Known;
using botaround::KnownList;
using botaround::kMaxPlayers;
using botlegs::finite;
using botlegs::flat_dist;
using botlegs::Floor;
using botlegs::V3;

constexpr float kFlatZMaxU = 16.0f;
constexpr float kAlongMinU = 72.0f;
constexpr float kAlongMaxU = 260.0f;
constexpr float kLatchAlongMinU = 64.0f;
constexpr float kLatchAlongMaxU = 280.0f;
constexpr float kHeightMaxU = 48.0f;
constexpr float kLeaderMinUps = 45.0f;
constexpr float kVelDotMin = 0.55f;
constexpr float kLatEnterMaxU = 42.0f;
constexpr float kLatLatchMaxU = 76.0f;
constexpr float kProbeWideU = 54.0f;
constexpr float kProbeMedU = 38.0f;
constexpr float kClearU = 32.0f;
constexpr float kTurnCrossMin = 0.22f;
constexpr float kOncomingDot = -40.0f;
constexpr float kOncomingAheadMaxU = 140.0f;
constexpr float kOncomingLatMaxU = 48.0f;
constexpr float kFwdMinU = 48.0f;
constexpr float kFwdMaxU = 110.0f;
constexpr float kAheadFloorPadU = 16.0f;
constexpr float kRoundingU = 0.01f;
constexpr std::int32_t kEpochMs = 8000;
constexpr std::int32_t kFailHoldMs = 250;
constexpr std::int32_t kNever = (std::numeric_limits<std::int32_t>::min)();

// Trade-gap relaxation when laterally offset in echelon (>= 38 u).
constexpr float kTradeGapRelaxSlowU = 85.0f;
constexpr float kTradeGapRelaxMinOffsetU = 38.0f;

struct Meta {
    std::uint64_t match_seed = 0u;
    float habits_0_100 = 50.0f;
    float cohesion_mult = 1.0f;
    bool is_buddy_wingman = false;
};

struct Out {
    bool active = false;
    V3 pt{};
    bool keep_route = true;
    int leader_ent = -1;
    float side = 0.0f;              // +1 left, -1 right
    float lateral_offset_u = 0.0f;  // probed shoulder width (54 or 38 u)
    bool relax_trade_gap = false;   // true when laterally offset >= 38 u
};

struct Counters {
    std::uint64_t active_steps = 0u;
    std::uint64_t starts = 0u;
    std::uint64_t narrow_skips = 0u;
    std::uint64_t oncoming_yields = 0u;
    std::uint64_t turn_outside_picks = 0u;
};

namespace detail {

inline float clamp01(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    if (v >= 1.0f) return 1.0f;
    return v;
}

inline float deterministic_roll(std::uint64_t seed, int bot_ent, int leader_ent, std::uint32_t epoch) noexcept {
    std::uint64_t x = seed ^
                      (static_cast<std::uint64_t>(static_cast<std::uint32_t>(bot_ent + 17)) * 0x9E3779B97F4A7C15ull) ^
                      (static_cast<std::uint64_t>(static_cast<std::uint32_t>(leader_ent + 53)) * 0xBF58476D1CE4E5B9ull) ^
                      (static_cast<std::uint64_t>(epoch + 1u) * 0x94D049BB133111EBull);
    x ^= (x >> 30);
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= (x >> 27);
    x *= 0x94D049BB133111EBull;
    x ^= (x >> 31);
    return static_cast<float>(x >> 40) * (1.0f / 16777216.0f);
}

inline bool same_height(const V3& p, const V3& a, const V3& b) noexcept {
    const float lo = (std::min)(a.z, b.z) - botaround::kBodyU;
    const float hi = (std::max)(a.z, b.z) + botaround::kBodyU;
    return p.z >= lo && p.z <= hi;
}

inline float line_dist(const V3& p, const V3& a, const V3& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float d2 = dx * dx + dy * dy;
    if (!(d2 > 1e-6f)) return flat_dist(p, a);
    const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / d2, 0.0f, 1.0f);
    return flat_dist(p, V3{a.x + dx * t, a.y + dy * t, a.z});
}

}  // namespace detail

class Table {
public:
    void clear(int ent) noexcept {
        if (!botaround::valid(ent)) return;
        slots_[static_cast<std::size_t>(ent)] = Slot{};
    }

    void clear_all() noexcept { slots_.fill(Slot{}); }

    template <class FloorFn, class JoinedFn>
    Out step(bool on, int ent, bool bend_active, Act ga_act, const In& in, const Meta& meta,
             FloorFn&& floor_at, JoinedFn&& joined, Counters& c) {
        if (!botaround::valid(ent)) return Out{};
        Slot& s = slots_[static_cast<std::size_t>(ent)];
        auto reset_slot = [&]() noexcept {
            s.leader_ent = -1;
            s.side = 0.0f;
            s.fail_since_ms = kNever;
            s.last_ok_ms = kNever;
        };

#ifdef ECHELON_MUTANT_OVERRIDES_BEND
        (void)bend_active;
        const bool blocked_by_bend = false;
#else
        const bool blocked_by_bend = bend_active;
#endif
        if (!on || blocked_by_bend || ga_act != Act::kNone || !in.alive || !finite(in.origin) ||
            in.busy != 0u || !in.walk_ordered || !in.has_next || !finite(in.next)) {
            reset_slot();
            return Out{};
        }

        if (std::fabs(in.next.z - in.origin.z) > kFlatZMaxU) {
            reset_slot();
            return Out{};
        }

        const float ndx = in.next.x - in.origin.x;
        const float ndy = in.next.y - in.origin.y;
        const float nlen = std::sqrt(ndx * ndx + ndy * ndy);
        if (!(nlen >= 1.0f)) {
            reset_slot();
            return Out{};
        }
        const Dir dir{ndx / nlen, ndy / nlen, true};
        const float nx = -dir.y;  // left
        const float ny = dir.x;

        const KnownList known = botaround::know(ent, in);

        // Yield cleanly if any known player is oncoming ahead in the lane.
#ifndef ECHELON_MUTANT_IGNORES_ONCOMING
        for (std::size_t k = 0u; k < known.n; ++k) {
            const Known& q = known.all[k];
            if (std::fabs(q.at.z - in.origin.z) > kHeightMaxU) continue;
            const float dx = q.at.x - in.origin.x;
            const float dy = q.at.y - in.origin.y;
            const float along = dx * dir.x + dy * dir.y;
            if (along < 0.0f || along > kOncomingAheadMaxU) continue;
            const float lat = dx * nx + dy * ny;
            if (std::fabs(lat) >= kOncomingLatMaxU) continue;
            const float v_along = q.vx * dir.x + q.vy * dir.y;
            if (v_along < kOncomingDot) {
                ++c.oncoming_yields;
                reset_slot();
                return Out{};
            }
        }
#endif

        // Find nearest eligible moving teammate ahead (bot or human).
        const Known* leader = nullptr;
        float leader_along = 0.0f;
        float leader_lat = 0.0f;
        for (std::size_t k = 0u; k < known.n; ++k) {
            const Known& q = known.all[k];
            if (!q.mate) continue;
            if (std::fabs(q.at.z - in.origin.z) > kHeightMaxU) continue;
            if (!(q.ups >= kLeaderMinUps)) continue;
            const float v_dot = (q.vx * dir.x + q.vy * dir.y) / q.ups;
            if (v_dot < kVelDotMin) continue;

            const float dx = q.at.x - in.origin.x;
            const float dy = q.at.y - in.origin.y;
            const float along = dx * dir.x + dy * dir.y;
            const float lat = dx * nx + dy * ny;
            const bool is_latched = (s.leader_ent == q.ent);
            const float min_a = is_latched ? kLatchAlongMinU : kAlongMinU;
            const float max_a = is_latched ? kLatchAlongMaxU : kAlongMaxU;
            const float max_l = is_latched ? kLatLatchMaxU : kLatEnterMaxU;
            if (along < min_a || along > max_a) continue;
            if (std::fabs(lat) >= max_l) continue;

            if (leader == nullptr || along < leader_along || (along == leader_along && q.ent < leader->ent)) {
                leader = &q;
                leader_along = along;
                leader_lat = lat;
            }
        }
        if (leader == nullptr) {
            reset_slot();
            return Out{};
        }

        // Deterministic 8 s epoch adoption roll.
        const std::uint32_t epoch = static_cast<std::uint32_t>(in.now_ms >= 0 ? (in.now_ms / kEpochMs) : 0);
        const float habits_01 = detail::clamp01(meta.habits_0_100 * 0.01f);
        const float coh = (std::isfinite(meta.cohesion_mult) && meta.cohesion_mult > 0.0f) ? meta.cohesion_mult : 0.0f;
        float adopt_p = detail::clamp01((0.25f + 0.55f * habits_01) * coh);
#ifndef ECHELON_MUTANT_BUDDY_NOT_100PCT
        if (meta.is_buddy_wingman || (!leader->bot && meta.habits_0_100 >= 45.0f)) {
            adopt_p = 1.0f;
        }
#endif
        const float roll = detail::deterministic_roll(meta.match_seed, ent, leader->ent, epoch);
        if (!(roll < adopt_p)) {
            reset_slot();
            return Out{};
        }

        // Outside-shoulder bias for upcoming turn when gai.has_after.
        float turn_side = 0.0f;
        if (in.has_after && finite(in.after) && std::fabs(in.after.z - in.next.z) <= 24.0f) {
            const float adx = in.after.x - in.next.x;
            const float ady = in.after.y - in.next.y;
            const float alen = std::sqrt(adx * adx + ady * ady);
            if (alen >= 16.0f) {
                const float d2x = adx / alen;
                const float d2y = ady / alen;
                const float cross_z = dir.x * d2y - dir.y * d2x;
                if (std::fabs(cross_z) >= kTurnCrossMin) {
#ifdef ECHELON_MUTANT_IGNORES_TURN_OUTSIDE
                    // Buggy mutant: chooses INSIDE shoulder instead of outside shoulder!
                    turn_side = (cross_z > 0.0f) ? 1.0f : -1.0f;
#else
                    // Left turn (cross_z > 0) -> outside shoulder is right (-1); right turn -> left (+1).
                    turn_side = (cross_z > 0.0f) ? -1.0f : 1.0f;
#endif
                }
            }
        }

        // Choose preferred side:
        // 1) Active latch on same leader (unless an upcoming turn strongly prefers the outside shoulder and we're starting/idle)
        // 2) Upcoming turn outside shoulder (|cross_z| >= 0.22)
        // 3) Existing lateral offset side (bot relative to leader: lat_me = -leader_lat)
        // 4) Slot parity
        const bool same_leader = (s.leader_ent == leader->ent && s.side != 0.0f);
        float pref_side = 0.0f;
        bool picked_from_turn = false;
        if (same_leader) {
            pref_side = s.side;
        } else if (turn_side != 0.0f) {
            pref_side = turn_side;
            picked_from_turn = true;
        } else if (std::fabs(leader_lat) >= 8.0f) {
            pref_side = (-leader_lat >= 0.0f) ? 1.0f : -1.0f;
        } else {
            pref_side = ((ent & 1) != 0) ? 1.0f : -1.0f;
        }

        // Segment & forward-pad floor check (0 engine raycasts: floor_at + joined + 32 u clearance only).
        auto probe_side = [&](float side, float& out_w, V3& out_pt) -> bool {
            const float fwd_cap = (std::max)(kFwdMinU, (std::min)(nlen - 16.0f, kFwdMaxU));
            const float fwd = std::clamp(leader_along * 0.65f, kFwdMinU, fwd_cap);
            const Floor start_fl = floor_at(in.origin);
            if (!start_fl.ok) return false;
            V3 a = in.origin;
            a.z = start_fl.z;

            constexpr float kWidths[2] = {kProbeWideU, kProbeMedU};
            for (float w : kWidths) {
                // Target stays parallel at `side * w` from leader's centerline!
                const float target_lat = leader_lat + side * w;
                V3 cand{in.origin.x + dir.x * fwd + nx * target_lat,
                        in.origin.y + dir.y * fwd + ny * target_lat,
                        start_fl.z};
                if (!finite(cand)) continue;
                const float len = flat_dist(a, cand);
                if (len < kRoundingU) continue;

                bool ok = true;
#ifndef ECHELON_MUTANT_SKIPS_FLOOR_CHECK
                const float sdx = (cand.x - a.x) / len;
                const float sdy = (cand.y - a.y) / len;
                Floor here = start_fl;
                float u = 0.0f;
                while (u < len) {
                    u = (std::min)(u + botlegs::kFloorEveryU, len);
                    const V3 p{a.x + sdx * u, a.y + sdy * u, here.z};
                    const Floor nf = floor_at(p);
                    if (!nf.ok || std::fabs(nf.z - here.z) > botlegs::kRiseU ||
                        (nf.area != here.area && !joined(here.area, nf.area))) {
                        ok = false;
                        break;
                    }
                    here = nf;
                }
                if (ok) {
                    // Also check 16 u forward pad along dir from cand so we don't steer directly into a wall corner.
                    const V3 pad{cand.x + dir.x * kAheadFloorPadU, cand.y + dir.y * kAheadFloorPadU, here.z};
                    const Floor pf = floor_at(pad);
                    if (!pf.ok || std::fabs(pf.z - here.z) > botlegs::kRiseU ||
                        (pf.area != here.area && !joined(here.area, pf.area))) {
                        ok = false;
                    }
                }
                if (ok) cand.z = here.z;
#else
                (void)joined;
#endif
                if (!ok) continue;

                // Keep >= 32 u clear of every other known player (and never clip through leader).
                for (std::size_t k = 0u; k < known.n; ++k) {
                    const Known& other = known.all[k];
                    if (!detail::same_height(other.at, a, cand)) continue;
                    if (detail::line_dist(other.at, a, cand) < kClearU - kRoundingU) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) continue;

                out_w = w;
                out_pt = cand;
                return true;
            }
            return false;
        };

        float chosen_side = pref_side;
        float chosen_w = 0.0f;
        V3 chosen_pt{};
        bool found = probe_side(pref_side, chosen_w, chosen_pt);

        if (!found) {
            // Anti-jitter 250 ms floor-fail hold: when already latched to pref_side, do NOT whipsaw to
            // the opposite side on a brief (< 250 ms) pillar/wall bump!
            bool hold_no_flip = false;
#ifndef ECHELON_MUTANT_ZERO_HOLD_JITTER
            if (same_leader) {
                if (s.fail_since_ms == kNever || in.now_ms < s.fail_since_ms) {
                    s.fail_since_ms = in.now_ms;
                }
                if ((in.now_ms - s.fail_since_ms) < kFailHoldMs) {
                    hold_no_flip = true;
                }
            }
#endif
            if (hold_no_flip) {
                return Out{};
            }
            const float alt_side = -pref_side;
            if (probe_side(alt_side, chosen_w, chosen_pt)) {
                chosen_side = alt_side;
                found = true;
                picked_from_turn = false;
            }
        }

        if (!found) {
            ++c.narrow_skips;
            if (!same_leader) reset_slot();
            return Out{};
        }

        const bool fresh_start = !same_leader || (s.side != chosen_side);
        s.leader_ent = leader->ent;
        s.side = chosen_side;
        s.fail_since_ms = kNever;
        s.last_ok_ms = in.now_ms;
        if (fresh_start) ++c.starts;
        if (picked_from_turn && fresh_start) ++c.turn_outside_picks;
        ++c.active_steps;

        Out out{};
        out.active = true;
        out.pt = chosen_pt;
        out.keep_route = true;
        out.leader_ent = leader->ent;
        out.side = chosen_side;
        out.lateral_offset_u = chosen_w;
        out.relax_trade_gap = (chosen_w >= kTradeGapRelaxMinOffsetU);
        return out;
    }

private:
    struct Slot {
        int leader_ent = -1;
        float side = 0.0f;
        std::int32_t fail_since_ms = kNever;
        std::int32_t last_ok_ms = kNever;
    };
    std::array<Slot, static_cast<std::size_t>(kMaxPlayers)> slots_{};
};

}  // namespace botechelon
