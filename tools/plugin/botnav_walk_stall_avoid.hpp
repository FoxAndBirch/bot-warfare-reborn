#pragma once
#include "hal/game_traits.hpp"
// Per-bot short-TTL walk-stall portal/area detour avoidance (bots_walk_stall_avoid=0).
// Pure C++20 engine-free header (no Windows or IW5 headers) so botnav_walk_stall_avoid_host.exe
// can verify 100% of logic + negative mutants offline.
//
// Motivation: botnav_corridor.hpp avoids NEXT_LINK on req.stall (1.5 s still), but had zero
// avoidance on NEXT_WALK, causing infinite identical-route replans at navmesh pinches/lips
// (Favela p#352 L=0.0u 25.65s defuse fail, Terminal 8u sliver 161s, Derail 180.8s & 74.8s).
//
// Contract (OFF by default: bots_walk_stall_avoid=0):
// - 4-entry per-bot ring, 20 s TTL, cleared on map-init / round / spawn / death / disconnect.
// - Populated ONLY when req.stall fires on NEXT_WALK with no nearby teammate blocker and while
//   unfrozen, on ground, and not in a fight.
// - Never stores invalid/sentinel portal_idx or out-of-range area ids.
// - Soft finite penalties ONLY (+25 s on stalled walk portal_idx via additive PortalExtra;
//   +12 s on to_area via route_extra when to_area != from_area && to_area != goal_area).
//   Because penalties are finite, 1-exit pockets remain reachable (never false no_route).

#include "botnav_poly.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace botstall {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr std::size_t kRingSize = 4u;
constexpr std::int32_t kTtlMs = 20000;
constexpr std::int32_t kLocalPortalAvoidTtlMs = 12000;  // 12 s solo wrap-wide portal avoid
constexpr std::uint32_t kNoPortal = 0xFFFFFFFFu;
constexpr std::uint32_t kNoArea = 0xFFFFFFFFu;
constexpr double kPortalPenaltyS = 25.0;
constexpr double kAreaPenaltyS = 12.0;
constexpr float kMateSelfDist2DSq = 56.0f * 56.0f;
constexpr float kMateNextDist2DSq = 48.0f * 48.0f;
constexpr float kMateDzMax = 48.0f;

// Strictly separate short 3.5 s temporary teammate-block detour constants (NEVER shares Table's 20 s geometry TTL).
constexpr std::int32_t kMateDetourTtlMs = 3500;
constexpr std::int32_t kSpawnRushGraceMs = 5000;
constexpr double kMatePortalPenaltyS = 18.0;
constexpr double kMateAreaPenaltyS = 10.0;
constexpr float kMateStationarySpeedUps = 65.0f;
constexpr float kMateLandingDist2DSq = 48.0f * 48.0f;
constexpr float kMateLandingDzMax = 48.0f;
constexpr float kWedgedMaxAbsVzUps = 25.0f;  // wedged on slope/crevice, not mid-jump/mid-fall

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct MateSnap {
    int ent = -1;
    Vec3f origin{};
    float speed_2d = 0.0f;
};

struct MateBlockMatch {
    bool found = false;
    int blocker_ent = -1;
    Vec3f blocker_pos{};
    bool at_goal = false;
};

struct Entry {
    std::uint32_t portal_idx = kNoPortal;
    std::uint32_t to_area = kNoArea;
    std::int32_t until_ms = -1;
};

struct Counters {
    std::uint64_t recorded = 0u;
    std::uint64_t recorded_off_ground = 0u;
    std::uint64_t skipped_mate = 0u;
    std::uint64_t skipped_state = 0u;
    std::uint64_t skipped_invalid = 0u;
    std::uint64_t portal_hits = 0u;
    std::uint64_t area_hits = 0u;
};

struct StalledWalkStep {
    bool ok = false;
    std::uint32_t portal_idx = kNoPortal;
    std::uint32_t to_area = kNoArea;
};

inline bool walk_stall_ground_ok(bool on_ground, bool is_stall_replan, float vel_z) noexcept {
    if (on_ground) return true;
#ifndef STALLAVOID_MUTANT_NO_OFFGROUND_WEDGE
    return is_stall_replan && std::fabs(vel_z) <= kWedgedMaxAbsVzUps;
#else
    (void)is_stall_replan;
    (void)vel_z;
    return false;
#endif
}

inline bool has_teammate_blocker(const Vec3f& bot_origin, bool has_next_pt, const Vec3f& next_pt,
                                 const Vec3f* mate_origins, std::size_t mate_count) noexcept {
    if (!mate_origins || mate_count == 0u) return false;
    for (std::size_t i = 0u; i < mate_count; ++i) {
        const Vec3f& m = mate_origins[i];
        const float dz0 = std::fabs(m.z - bot_origin.z);
        if (dz0 <= kMateDzMax) {
            const float dx0 = m.x - bot_origin.x;
            const float dy0 = m.y - bot_origin.y;
            if (dx0 * dx0 + dy0 * dy0 <= kMateSelfDist2DSq) return true;
        }
        if (has_next_pt) {
            const float dz1 = std::fabs(m.z - next_pt.z);
            if (dz1 <= kMateDzMax) {
                const float dx1 = m.x - next_pt.x;
                const float dy1 = m.y - next_pt.y;
                if (dx1 * dx1 + dy1 * dy1 <= kMateNextDist2DSq) return true;
            }
        }
    }
    return false;
}

// hard exemptions: skip during the first 5 s of round-start spawn rush (or prematch),
// and NEVER trigger teammate-detour / occupied-ladder avoidance on Infected survivor fortresses.
inline bool is_mate_detour_exempt(std::int32_t now_ms, std::int32_t round_live_start_ms,
                                  bool is_infect_survivor) noexcept {
#ifndef STALLAVOID_MUTANT_NO_INFECT_FORTRESS_EXEMPT
    if (is_infect_survivor) return true;
#else
    (void)is_infect_survivor;
#endif
#ifndef STALLAVOID_MUTANT_NO_SPAWN_RUSH_EXEMPT
    if (round_live_start_ms < 0 || now_ms < round_live_start_ms ||
        (now_ms - round_live_start_ms) < kSpawnRushGraceMs) {
        return true;
    }
#else
    (void)now_ms;
    (void)round_live_start_ms;
#endif
    return false;
}

// Locate the closest stationary/slow (<20 u/s) teammate blocking the bot, its next walk point,
// or occupying its goal. Returns blocker entity id + whether the blocker is at/near the bot's goal.
inline MateBlockMatch find_stationary_teammate_blocker(const Vec3f& bot_origin,
                                                       bool has_next_pt, const Vec3f& next_pt,
                                                       bool has_goal_pos, const Vec3f& goal_pos,
                                                       float goal_radius,
                                                       const MateSnap* mates,
                                                       std::size_t mate_count) noexcept {
    MateBlockMatch out{};
    if (!mates || mate_count == 0u) return out;
    const float gr = (goal_radius >= 4.0f) ? goal_radius : 4.0f;
    const float goal_block_r = (gr + 40.0f > 72.0f) ? (gr + 40.0f) : 72.0f;
    const float goal_block_r2 = goal_block_r * goal_block_r;
    const float at_goal_r = (gr + 48.0f > 88.0f) ? (gr + 48.0f) : 88.0f;
    const float at_goal_r2 = at_goal_r * at_goal_r;
    const float bot_to_goal_d2 = has_goal_pos
        ? ((bot_origin.x - goal_pos.x) * (bot_origin.x - goal_pos.x) +
           (bot_origin.y - goal_pos.y) * (bot_origin.y - goal_pos.y))
        : 1e12f;
    const bool bot_near_goal = has_goal_pos && (bot_to_goal_d2 <= 140.0f * 140.0f) &&
                               (std::fabs(bot_origin.z - goal_pos.z) <= 64.0f);

    float best_d2 = 1e12f;
    for (std::size_t i = 0u; i < mate_count; ++i) {
        const MateSnap& m = mates[i];
        if (m.speed_2d >= kMateStationarySpeedUps) continue;
        bool hits = false;
        const float dx0 = m.origin.x - bot_origin.x;
        const float dy0 = m.origin.y - bot_origin.y;
        const float d0_sq = dx0 * dx0 + dy0 * dy0;
        if (std::fabs(m.origin.z - bot_origin.z) <= kMateDzMax && d0_sq <= kMateSelfDist2DSq) {
            hits = true;
        }
        if (!hits && has_next_pt && std::fabs(m.origin.z - next_pt.z) <= kMateDzMax) {
            const float dx1 = m.origin.x - next_pt.x;
            const float dy1 = m.origin.y - next_pt.y;
            if (dx1 * dx1 + dy1 * dy1 <= kMateNextDist2DSq) hits = true;
        }
        bool mate_at_goal = false;
        if (has_goal_pos && std::fabs(m.origin.z - goal_pos.z) <= kMateDzMax) {
            const float dxg = m.origin.x - goal_pos.x;
            const float dyg = m.origin.y - goal_pos.y;
            const float dg_sq = dxg * dxg + dyg * dyg;
            if (dg_sq <= at_goal_r2) mate_at_goal = true;
            if (!hits && bot_near_goal && dg_sq <= goal_block_r2) hits = true;
        }
        if (!hits) continue;
        if (d0_sq < best_d2) {
            best_d2 = d0_sq;
            out.found = true;
            out.blocker_ent = m.ent;
            out.blocker_pos = m.origin;
            out.at_goal = mate_at_goal;
        }
    }
    return out;
}

// Detect whether a mantle/ladder landing is occupied by a slow/stationary (<20 u/s) teammate.
inline MateBlockMatch find_occupied_landing_mate(const Vec3f& land_pos,
                                                 const MateSnap* mates,
                                                 std::size_t mate_count) noexcept {
    MateBlockMatch out{};
    if (!mates || mate_count == 0u) return out;
    float best_d2 = kMateLandingDist2DSq + 1.0f;
    for (std::size_t i = 0u; i < mate_count; ++i) {
        const MateSnap& m = mates[i];
        if (m.speed_2d >= kMateStationarySpeedUps) continue;
        if (std::fabs(m.origin.z - land_pos.z) > kMateLandingDzMax) continue;
        const float dx = m.origin.x - land_pos.x;
        const float dy = m.origin.y - land_pos.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= kMateLandingDist2DSq && d2 < best_d2) {
            best_d2 = d2;
            out.found = true;
            out.blocker_ent = m.ent;
            out.blocker_pos = m.origin;
        }
    }
    return out;
}

// Extract the stalled walk portal_idx and its destination area from the active route.
// Returns ok=false if the active target is a link, the route is empty, or no valid walk portal matches.
inline StalledWalkStep extract_stalled_walk_step(const botnav::poly::Planner& poly,
                                                 const botnav::poly::Route& route,
                                                 const botnav::poly::V3& bot_pos) noexcept {
    StalledWalkStep out{};
    if (!route.found || route.cursor >= route.targets.size()) return out;
    const botnav::poly::Target& cur_t = route.targets[route.cursor];
    if (cur_t.link) return out;
    if (cur_t.stretch >= route.steer.size()) return out;
    const botnav::poly::Stretch& st = route.steer[cur_t.stretch];
    if (st.link) return out;

    const std::size_t portal_n = poly.f.portals.size();
    const std::size_t area_n = poly.f.areas.size();
    if (portal_n == 0u || area_n == 0u) return out;

    auto pr = poly.project(bot_pos);
    if (!pr.ok) pr = poly.project(bot_pos, 24.0);
    if (!pr.ok) pr = poly.project_down_fallback(bot_pos, 32.0, 56.0);
    if (pr.ok) {
        // 1) Primary: match the exact walk step leaving the bot's current area in route.path.
        for (const botnav::poly::PathStep& ps : route.path) {
            if (ps.area == pr.area && ps.via == botnav::poly::kViaWalk && ps.idx < portal_n) {
                const std::uint32_t to_a = poly.f.portals[ps.idx].to;
                if (to_a < area_n) {
                    out.ok = true;
                    out.portal_idx = ps.idx;
                    out.to_area = to_a;
                    return out;
                }
            }
        }
    }

    // 2) Fallback: if bot drifted off-route or funnel pulled straight to end of stretch, locate
    //    the nearest walk portal in st.areas within 96 u of bot_pos, else cur_t's steer port or st.areas[0 -> 1].
    if (st.areas.size() >= 2u) {
        double best_d2 = 96.0 * 96.0;
        for (std::size_t i = 1u; i < st.areas.size(); ++i) {
            const std::uint32_t from_a = st.areas[i - 1u];
            const std::uint32_t to_a = st.areas[i];
            for (const botnav::poly::PathStep& ps : route.path) {
                if (ps.area == from_a && ps.via == botnav::poly::kViaWalk && ps.idx < portal_n &&
                    poly.f.portals[ps.idx].to == to_a && to_a < area_n) {
                    const auto& pt = poly.f.portals[ps.idx];
                    const double mx = 0.5 * (pt.p.x + pt.q.x);
                    const double my = 0.5 * (pt.p.y + pt.q.y);
                    const double mz = 0.5 * (pt.p.z + pt.q.z);
                    if (std::fabs(mz - bot_pos.z) > 96.0) continue;
                    const double dx = mx - bot_pos.x;
                    const double dy = my - bot_pos.y;
                    const double d2 = dx * dx + dy * dy;
                    if (d2 <= best_d2) {
                        best_d2 = d2;
                        out.ok = true;
                        out.portal_idx = ps.idx;
                        out.to_area = to_a;
                    }
                }
            }
        }
        if (out.ok) return out;
    }
    if (cur_t.point < st.ports.size() && st.areas.size() >= 2u) {
        const std::size_t port_slot = st.ports[cur_t.point];
        const std::size_t slot = (port_slot >= 1u && port_slot < st.areas.size()) ? port_slot : 1u;
        const std::uint32_t from_a = st.areas[slot - 1u];
        const std::uint32_t to_a = st.areas[slot];
        for (const botnav::poly::PathStep& ps : route.path) {
            if (ps.area == from_a && ps.via == botnav::poly::kViaWalk && ps.idx < portal_n &&
                poly.f.portals[ps.idx].to == to_a && to_a < area_n) {
                out.ok = true;
                out.portal_idx = ps.idx;
                out.to_area = to_a;
                return out;
            }
        }
    }
    return out;
}

// find the walked portal on route closest to a hot doorway entry_pos (<= max_dist_u).
inline StalledWalkStep extract_walk_portal_near_pos(const botnav::poly::Planner& poly,
                                                    const botnav::poly::Route& route,
                                                    const botnav::poly::V3& entry_pos,
                                                    double max_dist_u = 160.0) noexcept {
    StalledWalkStep out{};
    if (!route.found) return out;
    const std::size_t portal_n = poly.f.portals.size();
    const std::size_t area_n = poly.f.areas.size();
    if (portal_n == 0u || area_n == 0u) return out;
    double best_d2 = max_dist_u * max_dist_u;
    for (const botnav::poly::PathStep& ps : route.path) {
        if (ps.via != botnav::poly::kViaWalk || ps.idx >= portal_n) continue;
        const auto& pt = poly.f.portals[ps.idx];
        if (pt.to >= area_n) continue;
        const double mx = 0.5 * (pt.p.x + pt.q.x);
        const double my = 0.5 * (pt.p.y + pt.q.y);
        const double mz = 0.5 * (pt.p.z + pt.q.z);
        if (std::fabs(mz - entry_pos.z) > 96.0) continue;
        const double dx = mx - entry_pos.x;
        const double dy = my - entry_pos.y;
        const double d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            out.ok = true;
            out.portal_idx = ps.idx;
            out.to_area = pt.to;
        }
    }
    return out;
}

class Table {
public:
    void clear_all() noexcept {
        for (auto& slot : slots_) slot.fill(Entry{});
        counters_ = Counters{};
    }

    void clear_bot(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= kMaxBots) return;
#ifndef STALLAVOID_MUTANT_IGNORES_CLEAR
        slots_[static_cast<std::size_t>(bot_ent)].fill(Entry{});
#endif
    }

    const Counters& counters() const noexcept { return counters_; }

    bool record_stall(bool enabled, int bot_ent, std::int32_t now_ms, bool is_walk_target, bool state_ok,
                      bool mate_blocked, std::uint32_t portal_idx, std::uint32_t to_area,
                      std::size_t portal_count, std::size_t area_count, bool off_ground = false) noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots) return false;
        if (!is_walk_target || !state_ok) {
            ++counters_.skipped_state;
            return false;
        }
#ifndef STALLAVOID_MUTANT_IGNORES_MATE_BLOCKER
        if (mate_blocked) {
            ++counters_.skipped_mate;
            return false;
        }
#else
        (void)mate_blocked;
#endif
#ifndef STALLAVOID_MUTANT_STORES_INVALID_PORTAL
        if (portal_idx == kNoPortal || portal_idx >= portal_count ||
            to_area == kNoArea || to_area >= area_count) {
            ++counters_.skipped_invalid;
            return false;
        }
#else
        (void)portal_count;
        (void)area_count;
#endif
        auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        const std::int32_t until = now_ms + kTtlMs;

        // Prune expired and refresh if portal_idx already present.
        std::size_t free_idx = kRingSize;
        std::size_t oldest_idx = 0u;
        std::int32_t oldest_until = ring[0].until_ms;
        for (std::size_t i = 0u; i < kRingSize; ++i) {
            if (ring[i].portal_idx != kNoPortal && ring[i].until_ms <= now_ms) {
                ring[i] = Entry{};
            }
            if (ring[i].portal_idx == portal_idx) {
                ring[i].to_area = to_area;
                ring[i].until_ms = until;
                ++counters_.recorded;
                if (off_ground) ++counters_.recorded_off_ground;
                return true;
            }
            if (ring[i].portal_idx == kNoPortal && free_idx == kRingSize) {
                free_idx = i;
            }
            if (ring[i].until_ms < oldest_until) {
                oldest_until = ring[i].until_ms;
                oldest_idx = i;
            }
        }
        const std::size_t dst = (free_idx < kRingSize) ? free_idx : oldest_idx;
        ring[dst] = Entry{portal_idx, to_area, until};
        ++counters_.recorded;
        if (off_ground) ++counters_.recorded_off_ground;
        return true;
    }

    // 12 s local portal-avoid helper for solo wrap-wide around a hot doorway.
    // Reuses soft finite penalties (never inf!) and per-bot death/spawn/round cleanup.
    bool record_local_portal_avoid(bool enabled, int bot_ent, std::int32_t now_ms,
                                   std::uint32_t portal_idx, std::uint32_t to_area,
                                   std::size_t portal_count, std::size_t area_count,
                                   std::int32_t ttl_ms = kLocalPortalAvoidTtlMs) noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots) return false;
        if (portal_idx == kNoPortal || portal_idx >= portal_count ||
            to_area == kNoArea || to_area >= area_count) {
            ++counters_.skipped_invalid;
            return false;
        }
        const std::int32_t eff_ttl = (ttl_ms > 0) ? ((ttl_ms <= kTtlMs) ? ttl_ms : kTtlMs) : kLocalPortalAvoidTtlMs;
        auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        const std::int32_t until = now_ms + eff_ttl;
        std::size_t free_idx = kRingSize;
        std::size_t oldest_idx = 0u;
        std::int32_t oldest_until = ring[0].until_ms;
        for (std::size_t i = 0u; i < kRingSize; ++i) {
            if (ring[i].portal_idx != kNoPortal && ring[i].until_ms <= now_ms) {
                ring[i] = Entry{};
            }
            if (ring[i].portal_idx == portal_idx) {
                ring[i].to_area = to_area;
                if (until > ring[i].until_ms) ring[i].until_ms = until;
                ++counters_.recorded;
                return true;
            }
            if (ring[i].portal_idx == kNoPortal && free_idx == kRingSize) {
                free_idx = i;
            }
            if (ring[i].until_ms < oldest_until) {
                oldest_until = ring[i].until_ms;
                oldest_idx = i;
            }
        }
        const std::size_t dst = (free_idx < kRingSize) ? free_idx : oldest_idx;
        ring[dst] = Entry{portal_idx, to_area, until};
        ++counters_.recorded;
        return true;
    }

    bool has_active(bool enabled, int bot_ent, std::int32_t now_ms) const noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots) return false;
        const auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        for (const Entry& e : ring) {
            if (e.portal_idx == kNoPortal) continue;
#ifndef STALLAVOID_MUTANT_IGNORES_TTL
            if (now_ms >= e.until_ms) continue;
#else
            (void)now_ms;
#endif
            return true;
        }
        return false;
    }

    std::size_t active_count(bool enabled, int bot_ent, std::int32_t now_ms) const noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots) return 0u;
        std::size_t n = 0u;
        const auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        for (const Entry& e : ring) {
            if (e.portal_idx == kNoPortal) continue;
#ifndef STALLAVOID_MUTANT_IGNORES_TTL
            if (now_ms >= e.until_ms) continue;
#else
            (void)now_ms;
#endif
            ++n;
        }
        return n;
    }

    double portal_extra_s(bool enabled, int bot_ent, std::int32_t now_ms,
                          std::uint32_t portal_idx) const noexcept {
#ifndef STALLAVOID_MUTANT_OFF_CHARGES
        if (!enabled) return 0.0;
#else
        (void)enabled;
#endif
        if (bot_ent < 0 || bot_ent >= kMaxBots || portal_idx == kNoPortal) return 0.0;
        const auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        for (const Entry& e : ring) {
            if (e.portal_idx != portal_idx) continue;
#ifndef STALLAVOID_MUTANT_IGNORES_TTL
            if (now_ms >= e.until_ms) continue;
#else
            (void)now_ms;
#endif
#ifdef STALLAVOID_MUTANT_BARS_WITH_INF
            return std::numeric_limits<double>::infinity();
#else
            return kPortalPenaltyS;
#endif
        }
        return 0.0;
    }

    double area_extra_s(bool enabled, int bot_ent, std::int32_t now_ms, std::uint32_t area,
                        std::uint32_t from_area, std::uint32_t goal_area) const noexcept {
#ifndef STALLAVOID_MUTANT_OFF_CHARGES
        if (!enabled) return 0.0;
#else
        (void)enabled;
#endif
        if (bot_ent < 0 || bot_ent >= kMaxBots || area == kNoArea) return 0.0;
#ifndef STALLAVOID_MUTANT_PENALIZES_FROM_OR_GOAL
        if (area == from_area || area == goal_area) return 0.0;
#else
        (void)from_area;
        (void)goal_area;
#endif
        const auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        for (const Entry& e : ring) {
            if (e.portal_idx == kNoPortal || e.to_area != area) continue;
#ifndef STALLAVOID_MUTANT_IGNORES_TTL
            if (now_ms >= e.until_ms) continue;
#else
            (void)now_ms;
#endif
#ifdef STALLAVOID_MUTANT_BARS_WITH_INF
            return std::numeric_limits<double>::infinity();
#else
            return kAreaPenaltyS;
#endif
        }
        return 0.0;
    }

    void note_portal_hit() noexcept { ++counters_.portal_hits; }
    void note_area_hit() noexcept { ++counters_.area_hits; }

private:
    std::array<std::array<Entry, kRingSize>, kMaxBots> slots_{};
    Counters counters_{};
};

// Strictly separate short 3.5 s temporary teammate-block detour table.
// NEVER writes into Table's 20 s geometry ring; soft finite penalties only; skips spawn-rush & Infect fortresses.
struct MateDetourCounters {
    std::uint64_t recorded = 0u;
    std::uint64_t skipped_exempt = 0u;
    std::uint64_t skipped_state = 0u;
    std::uint64_t skipped_invalid = 0u;
};

class MateDetourTable {
public:
    void clear_all() noexcept {
        for (auto& slot : slots_) slot.fill(Entry{});
        counters_ = MateDetourCounters{};
    }

    void clear_bot(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= kMaxBots) return;
        slots_[static_cast<std::size_t>(bot_ent)].fill(Entry{});
    }

    const MateDetourCounters& counters() const noexcept { return counters_; }

    bool record_mate_detour(bool enabled, int bot_ent, std::int32_t now_ms, bool is_walk_target,
                            bool state_ok, bool mate_blocked, bool exempt,
                            std::uint32_t portal_idx, std::uint32_t to_area,
                            std::size_t portal_count, std::size_t area_count) noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots) return false;
        if (!is_walk_target || !state_ok || !mate_blocked) {
            ++counters_.skipped_state;
            return false;
        }
        if (exempt) {
            ++counters_.skipped_exempt;
            return false;
        }
        if (portal_idx == kNoPortal || portal_idx >= portal_count ||
            to_area == kNoArea || to_area >= area_count) {
            ++counters_.skipped_invalid;
            return false;
        }
        auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
#ifdef STALLAVOID_MUTANT_MATE_USES_20S_TTL
        const std::int32_t until = now_ms + kTtlMs;
#else
        const std::int32_t until = now_ms + kMateDetourTtlMs;
#endif
        std::size_t free_idx = kRingSize;
        std::size_t oldest_idx = 0u;
        std::int32_t oldest_until = ring[0].until_ms;
        for (std::size_t i = 0u; i < kRingSize; ++i) {
            if (ring[i].portal_idx != kNoPortal && ring[i].until_ms <= now_ms) {
                ring[i] = Entry{};
            }
            if (ring[i].portal_idx == portal_idx) {
                ring[i].to_area = to_area;
                ring[i].until_ms = until;
                ++counters_.recorded;
                return true;
            }
            if (ring[i].portal_idx == kNoPortal && free_idx == kRingSize) {
                free_idx = i;
            }
            if (ring[i].until_ms < oldest_until) {
                oldest_until = ring[i].until_ms;
                oldest_idx = i;
            }
        }
        const std::size_t dst = (free_idx < kRingSize) ? free_idx : oldest_idx;
        ring[dst] = Entry{portal_idx, to_area, until};
        ++counters_.recorded;
        return true;
    }

    bool has_active(bool enabled, int bot_ent, std::int32_t now_ms) const noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots) return false;
        const auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        for (const Entry& e : ring) {
            if (e.portal_idx != kNoPortal && now_ms < e.until_ms) return true;
        }
        return false;
    }

    double portal_extra_s(bool enabled, int bot_ent, std::int32_t now_ms,
                          std::uint32_t portal_idx) const noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots || portal_idx == kNoPortal) return 0.0;
        const auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        for (const Entry& e : ring) {
            if (e.portal_idx == portal_idx && now_ms < e.until_ms) return kMatePortalPenaltyS;
        }
        return 0.0;
    }

    double area_extra_s(bool enabled, int bot_ent, std::int32_t now_ms, std::uint32_t area,
                        std::uint32_t from_area, std::uint32_t goal_area) const noexcept {
        if (!enabled || bot_ent < 0 || bot_ent >= kMaxBots || area == kNoArea) return 0.0;
        if (area == from_area || area == goal_area) return 0.0;
        const auto& ring = slots_[static_cast<std::size_t>(bot_ent)];
        for (const Entry& e : ring) {
            if (e.portal_idx != kNoPortal && e.to_area == area && now_ms < e.until_ms) {
                return kMateAreaPenaltyS;
            }
        }
        return 0.0;
    }

private:
    std::array<std::array<Entry, kRingSize>, kMaxBots> slots_{};
    MateDetourCounters counters_{};
};

// Additive PortalExtra composer: adds walk-stall (20 s geometry) and W4 mate-detour (3.5 s teammate)
// portal penalties ON TOP of any base PortalExtra (e.g. bots_tact_corners column occlusion).
struct ComposedPortalCtx {
    botnav::poly::Planner::PortalExtra base{};
    const Table* table = nullptr;
    int bot_ent = -1;
    std::int32_t now_ms = 0;
    bool enabled = false;
    const MateDetourTable* mate_table = nullptr;
    bool mate_enabled = false;
};

inline double composed_portal_extra_fn(std::uint32_t portal_idx, const botnav::poly::V3& node_pt,
                                       bool left_side, void* user) noexcept {
    const auto* c = static_cast<const ComposedPortalCtx*>(user);
    if (!c) return 0.0;
    double total = 0.0;
    if (c->base.fn) {
        const double bx = c->base.fn(portal_idx, node_pt, left_side, c->base.user);
        if (bx > 0.0 && std::isfinite(bx)) total += bx;
    }
    if (c->table) {
        const double sx = c->table->portal_extra_s(c->enabled, c->bot_ent, c->now_ms, portal_idx);
#ifdef STALLAVOID_MUTANT_REPLACES_BASE_PORTAL_EXTRA
        if (sx > 0.0) total = sx;  // broken copy: discards base PortalExtra!
#else
        if (sx > 0.0) total += sx;
#endif
    }
    if (c->mate_table) {
        const double mx = c->mate_table->portal_extra_s(c->mate_enabled, c->bot_ent, c->now_ms, portal_idx);
        if (mx > 0.0) total += mx;
    }
    return total;
}

inline botnav::poly::Planner::PortalExtra make_composed_portal_extra(ComposedPortalCtx& ctx) noexcept {
    botnav::poly::Planner::PortalExtra pe{};
    pe.fn = &composed_portal_extra_fn;
    pe.user = &ctx;
    return pe;
}

}  // namespace botstall
