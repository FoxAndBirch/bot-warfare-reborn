#pragma once
// botnav_ride_uav.hpp -- Native C++20 Recon Drone flight, aerial .bna polyline navigation,
// 4-band verticality, belief-driven scouting, and fair target-tagging controller.

#include "hal/game_traits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "botnav_belief.hpp"
#include "botnav_brain.hpp"
#include "botnav_btz.hpp"
#include "botnav_poly.hpp"

namespace botrideuav {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

// Solid + vehicle + CONTENTS_PLAYERCLIP (0x10000) collision mask matching Recon Drone physics.
constexpr int kBaseBulletMask = 0x806831;
constexpr int kContentsPlayerClip = 0x10000;
#ifdef RIDE_UAV_MUTANT_NO_PLAYERCLIP_MASK
constexpr int kCollisionMask = kBaseBulletMask;
#else
constexpr int kCollisionMask = kBaseBulletMask | kContentsPlayerClip;
#endif

// Packed input flags bitmask (argument 6 of brain_ride_uav_v1).
constexpr std::uint32_t kFlagFreshSeat    = 1u << 0;
constexpr std::uint32_t kFlagInRange      = 1u << 1;
constexpr std::uint32_t kFlagHasMaxH      = 1u << 2;
constexpr std::uint32_t kFlagHasMaxD      = 1u << 3;
constexpr std::uint32_t kFlagHasPick      = 1u << 4;
constexpr std::uint32_t kFlagLockedTarget = 1u << 5;
constexpr std::uint32_t kFlagPlayMove     = 1u << 6;
constexpr std::uint32_t kFlagPlayFire     = 1u << 7;
constexpr std::uint32_t kFlagHasTaggedVis = 1u << 8;
constexpr std::uint32_t kFlagVisDefusing  = 1u << 9;

// Packed output action flags (element 5 of return array).
constexpr int kActWantTag  = 1 << 0;
constexpr int kActWantExit = 1 << 1;

constexpr std::size_t kMaxBots       = (botnav::hal::GameTraits::kMaxClients > 32)
                                         ? static_cast<std::size_t>(botnav::hal::GameTraits::kMaxClients)
                                         : 32u;
constexpr std::size_t kMaxWaypts     = 64u;
constexpr std::size_t kMaxAvoidLinks = 8u;
constexpr std::size_t kMaxTeammates  = static_cast<std::size_t>(botnav::hal::GameTraits::kMaxClients);

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline Vec3 operator+(const Vec3& a, const Vec3& b) noexcept { return Vec3{a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) noexcept { return Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, float s) noexcept { return Vec3{a.x * s, a.y * s, a.z * s}; }

inline float dist2d_sq(const Vec3& a, const Vec3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

inline float dist2d(const Vec3& a, const Vec3& b) noexcept {
    return std::sqrt(dist2d_sq(a, b));
}

inline float dist3d_sq(const Vec3& a, const Vec3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

inline float dist3d(const Vec3& a, const Vec3& b) noexcept {
    return std::sqrt(dist3d_sq(a, b));
}

inline Vec3 norm2d(const Vec3& d) noexcept {
    const float len = std::hypot(d.x, d.y);
    if (len < 1e-4f) return Vec3{1.0f, 0.0f, 0.0f};
    return Vec3{d.x / len, d.y / len, 0.0f};
}

inline Vec3 rotate2d(const Vec3& d, float deg) noexcept {
    const float r = deg * kDegToRad;
    const float c = std::cos(r);
    const float s = std::sin(r);
    return Vec3{d.x * c - d.y * s, d.x * s + d.y * c, 0.0f};
}

inline float angle_clamp180(float deg) noexcept {
    float a = std::fmod(deg, 360.0f);
    if (a > 180.0f) a -= 360.0f;
    if (a < -180.0f) a += 360.0f;
    return a;
}

// Quake/IW5 pitch/yaw convention: positive pitch looks DOWN, yaw 0 = +X, yaw 90 = +Y.
inline Vec3 vec_to_angles(const Vec3& d) noexcept {
    const float yaw = std::atan2(d.y, d.x) * kRadToDeg;
    const float horiz = std::hypot(d.x, d.y);
    const float pitch = -std::atan2(d.z, horiz) * kRadToDeg;
    return Vec3{angle_clamp180(pitch), angle_clamp180(yaw), 0.0f};
}

inline Vec3 forward_from_angles(float pitch_deg, float yaw_deg) noexcept {
    const float pr = pitch_deg * kDegToRad;
    const float yr = yaw_deg * kDegToRad;
    const float cp = std::cos(pr);
    return Vec3{cp * std::cos(yr), cp * std::sin(yr), -std::sin(pr)};
}

inline float cone_dot(const Vec3& target, const Vec3& origin, float pitch_deg, float yaw_deg) noexcept {
    const Vec3 d = target - origin;
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 1e-4f) return 1.0f;
    const Vec3 fwd = forward_from_angles(pitch_deg, yaw_deg);
    return (d.x * fwd.x + d.y * fwd.y + d.z * fwd.z) / len;
}

inline Vec3 smooth_angles(const Vec3& cur, const Vec3& desired, float max_deg) noexcept {
    const float cap = (max_deg > 0.5f) ? max_deg : 0.5f;
    const float dp = angle_clamp180(desired.x - cur.x);
    const float dy = angle_clamp180(desired.y - cur.y);
    const float sp = (std::max)(-cap, (std::min)(cap, dp * 0.22f));
    const float sy = (std::max)(-cap, (std::min)(cap, dy * 0.22f));
    const float nxt_p = (std::max)(-85.0f, (std::min)(85.0f, angle_clamp180(cur.x + sp)));
    const float nxt_y = angle_clamp180(cur.y + sy);
    return Vec3{nxt_p, nxt_y, 0.0f};
}

inline void world_dir_to_cmd(const Vec3& dir_w, float cam_yaw_deg, float throttle,
                             int* out_fwd, int* out_right) noexcept {
    const float rad = -cam_yaw_deg * kDegToRad;
    const float cosa = std::cos(rad);
    const float sina = std::sin(rad);
    const int fwd = static_cast<int>((dir_w.x * cosa - dir_w.y * sina) * throttle);
    const int right = static_cast<int>(-(dir_w.x * sina + dir_w.y * cosa) * throttle);
    *out_fwd = (std::max)(-127, (std::min)(127, fwd));
    *out_right = (std::max)(-127, (std::min)(127, right));
}

struct TraceHit {
    float fraction = 1.0f;
    bool start_solid = false;
    bool all_solid = false;
};

struct AerialSnap {
    bool ok = false;
    Vec3 pt{};
    std::uint32_t cell = 0u;
    std::uint32_t area = 0u;
};

struct PolyWaypt {
    Vec3 pt{};
    bool is_link = false;
    std::uint32_t link_id = 0u;
    std::uint8_t link_kind = 0u;  // botnav::poly::LinkKind
    Vec3 land{};
};

struct PolyPlanOut {
    bool ok = false;
    bool budgeted_out = false;
    std::uint32_t count = 0u;
    std::array<PolyWaypt, kMaxWaypts> pts{};
};

struct TeammateInfo {
    int ent = -1;
    Vec3 pos{};
    Vec3 fwd{};
    bool is_human = false;
    bool is_fighting = false;
    bool is_carrier = false;
};

struct BriefcaseAlert {
    bool active = false;
    Vec3 pos{};
    int kind = 0;  // 1 = plant, 2 = defuse
    std::int32_t age_ms = 100000;
};

// Dedicated aerial cell-snap over .bna cells: searches within max_xy (default 192 u) in XY for any
// walkable cell at or below pt.z + 24 u (no 18 u foot-step rejection over vehicles or roofs).
inline AerialSnap aerial_snap_cell_from_planner(const botnav::poly::Planner& planner,
                                                const Vec3& pt,
                                                float max_xy = 192.0f) noexcept {
    AerialSnap out{};
    const double cell = static_cast<double>(planner.f.h.cell);
    if (!(cell > 0.0) || planner.f.cells.empty()) return out;

    const std::int32_t cx = static_cast<std::int32_t>(std::nearbyint(static_cast<double>(pt.x) / cell));
    const std::int32_t cy = static_cast<std::int32_t>(std::nearbyint(static_cast<double>(pt.y) / cell));
    const std::int32_t k = static_cast<std::int32_t>(std::ceil(static_cast<double>(max_xy) / cell)) + 1;
    const double r2_max = static_cast<double>(max_xy) * static_cast<double>(max_xy);
    const double z_max = static_cast<double>(pt.z) + 24.0;

    double best_d2 = 1e30;
    double best_z = -1e30;
    const auto& cells = planner.f.cells;
    const auto& areas = planner.f.areas;
    const auto& edges = planner.edges;
    const std::size_t n = cells.size();

    auto search = [&](int pass) noexcept {
        for (std::size_t i = 0u; i < n; ++i) {
            const auto& c = cells[i];
            const std::int32_t dix = c.ix - cx;
            if (dix < -k || dix > k) continue;
            const std::int32_t diy = c.iy - cy;
            if (diy < -k || diy > k) continue;
            if (c.area == botnav::poly::kNoArea || c.area >= areas.size()) continue;
            if (pass <= 1) {
                if (areas[c.area].stance > 1u) continue;
                if (c.area >= edges.size() || edges[c.area].empty()) continue;
                if (pass == 0 && areas[c.area].region != 0u) continue;
            }
            const double cz = static_cast<double>(c.z);
            if (cz > z_max) continue;

            const double wx = static_cast<double>(c.ix) * cell;
            const double wy = static_cast<double>(c.iy) * cell;
            const double dx = wx - static_cast<double>(pt.x);
            const double dy = wy - static_cast<double>(pt.y);
            const double d2 = dx * dx + dy * dy;
            if (d2 > r2_max) continue;

            if (!out.ok || d2 < best_d2 - 1e-3 ||
                (std::fabs(d2 - best_d2) <= 1e-3 && cz > best_z)) {
                out.ok = true;
                out.pt = Vec3{static_cast<float>(wx), static_cast<float>(wy), c.z};
                out.cell = static_cast<std::uint32_t>(i);
                out.area = c.area;
                best_d2 = d2;
                best_z = cz;
            }
        }
    };
    search(0);
    if (!out.ok) search(1);
    if (!out.ok) search(2);
    return out;
}

// Extracts an aerial waypoint polyline from Planner::route_projected() using opts=48 (forbid crouch/prone).
inline bool poly_route_from_planner(botnav::poly::Planner& planner,
                                    const AerialSnap& from,
                                    const AerialSnap& to,
                                    const std::uint32_t* avoid,
                                    std::uint32_t avoid_n,
                                    PolyPlanOut* out) {
    if (!out) return false;
    *out = PolyPlanOut{};
    if (!from.ok || !to.ok) return false;

    botnav::poly::Projection fp{};
    fp.ok = true;
    fp.cell = from.cell;
    fp.area = from.area;
    fp.z = static_cast<double>(from.pt.z);
    fp.dz = 0.0;

    botnav::poly::Projection tp{};
    tp.ok = true;
    tp.cell = to.cell;
    tp.area = to.area;
    tp.z = static_cast<double>(to.pt.z);
    tp.dz = 0.0;

    std::vector<std::uint32_t> av;
    if (avoid && avoid_n > 0u) {
        av.assign(avoid, avoid + avoid_n);
    }

    const botnav::poly::V3 sp{from.pt.x, from.pt.y, from.pt.z};
    const botnav::poly::V3 ep{to.pt.x, to.pt.y, to.pt.z};
    const botnav::poly::Route route = planner.route_projected(sp, fp, ep, tp, av, 48u);
    if (!route.found || route.steer.empty()) return false;

    auto push_wp = [&](const PolyWaypt& w) noexcept {
        if (out->count >= kMaxWaypts) return;
        if (out->count > 0u && !w.is_link && !out->pts[out->count - 1u].is_link) {
            if (dist2d_sq(out->pts[out->count - 1u].pt, w.pt) < 16.0f * 16.0f) return;
        }
        out->pts[out->count++] = w;
    };

    for (std::size_t si = 0u; si < route.steer.size() && out->count < kMaxWaypts; ++si) {
        const auto& st = route.steer[si];
        if (!st.link) {
            const std::size_t start_pi = (si == 0u && st.pts.size() > 1u) ? 1u : 0u;
            for (std::size_t pi = start_pi; pi < st.pts.size() && out->count < kMaxWaypts; ++pi) {
                const auto& p = st.pts[pi];
                push_wp(PolyWaypt{Vec3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)},
                                  false, 0u, 0u, Vec3{}});
            }
        } else {
            std::uint32_t link_id = 0u;
            std::uint8_t link_kind = 0u;
            if (st.pair < planner.pairs.size()) {
                link_id = planner.pairs[st.pair].link;
                if (link_id < planner.f.links.size()) {
                    link_kind = planner.f.links[link_id].kind;
                }
            }
            const Vec3 take{static_cast<float>(st.take.x), static_cast<float>(st.take.y), static_cast<float>(st.take.z)};
            const Vec3 land{static_cast<float>(st.land.x), static_cast<float>(st.land.y), static_cast<float>(st.land.z)};
            push_wp(PolyWaypt{take, true, link_id, link_kind, land});
            push_wp(PolyWaypt{land, false, 0u, 0u, Vec3{}});
        }
    }
    out->ok = (out->count > 0u);
    return out->ok;
}

enum class MissionState : std::uint8_t {
    kActiveContact = 1,
    kUrgentObj     = 2,
    kTeamIntel     = 3,
    kPatrol        = 4,
};

struct RideUavIn {
    int bot_ent = -1;
    int drone_ent = -1;
    Vec3 drone_pos{};
    Vec3 cam_origin{};
    Vec3 cam_angles{};
    std::uint32_t flags = 0u;
    Vec3 pick_pos{};
    int pick_ent = -1;
    std::uint64_t marked_mask = 0ull;
    int damagetaken = 0;
    float max_height = 0.0f;
    float max_dist = 0.0f;
    Vec3 map_center{};
    float sp_max_deg = 22.0f;
    int sp_notice_ms = 650;
};

struct RideUavOut {
    int fwd_cmd = 0;
    int right_cmd = 0;
    int cmd_z = 0;
    float nxt_pitch = 0.0f;
    float nxt_yaw = 0.0f;
    int act_flags = 0;
};

struct RideUavEnv {
    TraceHit (*trace_fn)(const Vec3& a, const Vec3& b, int ignore_ent, int mask, void* user) = nullptr;
    AerialSnap (*snap_fn)(const Vec3& pt, float max_xy, void* user) = nullptr;
    bool (*route_fn)(const AerialSnap& from, const AerialSnap& to,
                     const std::uint32_t* avoid, std::uint32_t avoid_n,
                     PolyPlanOut* out, void* user) = nullptr;
    void* user = nullptr;

    const botnav::btz::BtzGraph* btz = nullptr;
    const botnav::belief::BeliefEngine* belief = nullptr;
    const botnav::belief::TeammateCalloutFilter* callout_filter = nullptr;
    const botbrain::ObjectiveDescriptor* objs = nullptr;
    std::uint32_t obj_count = 0u;
    const botmode::PublicCarrierPing* carrier_ping = nullptr;
    std::int32_t carrier_ping_obj_age_ms = 100000;
    const botmode::HumanContext* human_ctx = nullptr;
    const TeammateInfo* teammates = nullptr;
    std::uint32_t teammate_count = 0u;

    BriefcaseAlert briefcase_alert{};
    Vec3 body_pos{};
    bool body_pos_valid = false;
    int bot_team = 0;  // 0=ffa, 1=axis, 2=allies
    bool teambased = true;
    botmode::ModeId mode_id = botmode::MODE_UNKNOWN;
    int living_teammates = 1;
    int living_enemies = 6;
    int belief_ctx = -1;
    std::int32_t now_ms = 0;
    std::uint32_t flight_seed = 0u;
};

struct DebugInfo {
    MissionState mission = MissionState::kPatrol;
    float floor_z = 0.0f;
    float desired_z = 0.0f;
    float soft_max_z = 1e9f;
    bool ducking = false;
    bool climbing_over = false;
    bool used_shortcut = false;
    bool out_of_range = false;
    bool jam_active = false;
    bool flinch_active = false;
    bool loitering = false;
    bool archway_rejected = false;
    bool replanned_this_tick = false;
    std::uint32_t wp_count = 0u;
    std::uint32_t wp_i = 0u;
    std::uint32_t avoid_count = 0u;
    Vec3 goal{};
    Vec3 steer_pt{};
};

struct RideUavSlot {
    bool active = false;
    Vec3 launch_pos{};
    float soft_max_z = 1e9f;

    // Progress & snag recovery
    Vec3 prog_pos{};
    std::int32_t prog_t = 0;
    std::int32_t snag_until = -100000;
    int snag_yaw_sign = 1;
    int leg_snags = 0;
    bool leg_had_snag = false;
    std::int32_t leg_start_t = 0;

    // Contact, tagging, jammer overwatch, and gunfire flinch
    int tgt_ent = -1;
    std::int32_t tgt_seen_t = 0;
    std::int32_t tag_t = -100000;
    Vec3 last_tgt_pos{};
    std::int32_t last_tgt_t = -100000;
    int jam_ent = -1;
    std::int32_t jam_start_t = -100000;
    Vec3 jam_pos{};
    std::array<std::int32_t, kMaxBots> jam_cd_until{};
    int last_damagetaken = 0;
    std::int32_t flinch_until = -100000;
    int flinch_side = 1;

    // 4-state mission machine with 5 s commit hysteresis
    MissionState mission = MissionState::kPatrol;
    std::int32_t commit_until = -100000;
    Vec3 mission_goal{};
    bool has_mission_goal = false;
    std::uint8_t mission_zone = botnav::btz::kNoZone;
    float mission_sky_exp = 0.5f;

    // Friendly escort duty / cooldown (9 s duty -> 15 s cooldown)
    bool escort_active = false;
    int escort_ent = -1;
    std::int32_t escort_start_t = -100000;
    std::int32_t escort_cd_until = -100000;

    // Patrol & zone visit cooldowns (18 s) + arrival loiter (2.5 s)
    std::array<std::int32_t, botnav::btz::kMaxZones> zone_visit_until{};
    bool loitering = false;
    std::int32_t loiter_until = -100000;
    std::int32_t loiter_start_t = -100000;
    float loiter_base_yaw = 0.0f;
    int patrol_step = 0;

    // Aerial .bna polyline state
    std::array<PolyWaypt, kMaxWaypts> waypts{};
    std::uint32_t wp_count = 0u;
    std::uint32_t wp_i = 0u;
    Vec3 route_goal{};
    std::int32_t last_plan_t = -100000;
    std::array<std::uint32_t, kMaxAvoidLinks> avoid_links{};
    std::uint32_t avoid_n = 0u;
    int fan_side = 1;

    // Archway ducking
    bool ducking = false;
    float duck_z = 0.0f;
    std::int32_t duck_until = -100000;

    // Natural camera glance-holds
    std::int32_t next_glance_t = 0;
    std::int32_t glance_until = -100000;
    float glance_yaw_off = 0.0f;
    int glance_side = 1;
    std::uint32_t rng = 0x9E3779B9u;

    void reset() noexcept {
        *this = RideUavSlot{};
        jam_cd_until.fill(-100000);
        zone_visit_until.fill(-100000);
    }
};

class RideUavController {
public:
    void clear_all() noexcept {
        for (auto& s : slots_) s.reset();
    }

    void clear_bot(int bot_ent) noexcept {
        if (bot_ent >= 0 && bot_ent < static_cast<int>(kMaxBots)) {
            slots_[static_cast<std::size_t>(bot_ent)].reset();
        }
    }

    const RideUavSlot* slot_of(int bot_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(kMaxBots)) return nullptr;
        return &slots_[static_cast<std::size_t>(bot_ent)];
    }

    RideUavOut step(const RideUavIn& in, const RideUavEnv& env, DebugInfo* dbg = nullptr) noexcept {
        RideUavOut out{};
        if (in.bot_ent < 0 || in.bot_ent >= static_cast<int>(kMaxBots)) {
            out.nxt_pitch = in.cam_angles.x;
            out.nxt_yaw = in.cam_angles.y;
            return out;
        }

        auto& slot = slots_[static_cast<std::size_t>(in.bot_ent)];
        const bool fresh_seat = (in.flags & kFlagFreshSeat) != 0u;
        if (fresh_seat || !slot.active) {
            slot.reset();
            slot.active = true;
            slot.launch_pos = in.drone_pos;
            slot.soft_max_z = 1e9f;
            slot.prog_pos = in.drone_pos;
            slot.prog_t = env.now_ms;
            slot.leg_start_t = env.now_ms;
            slot.last_damagetaken = in.damagetaken;
            slot.next_glance_t = env.now_ms + 2200;
            std::uint32_t seed = env.flight_seed ^
                                 (static_cast<std::uint32_t>(in.bot_ent + 1) * 2654435761u) ^
                                 static_cast<std::uint32_t>(env.now_ms);
            if (seed == 0u) seed = 0x9E3779B9u;
            slot.rng = seed;
            if (env.btz && env.btz->loaded()) {
                const std::uint8_t lz = nearest_btz_zone(*env.btz, in.drone_pos);
                if (lz != botnav::btz::kNoZone && lz < botnav::btz::kMaxZones) {
                    slot.zone_visit_until[lz] = env.now_ms + 18000;
                }
            }
        }

        const Vec3 pos = in.drone_pos;
        const bool in_range = (in.flags & kFlagInRange) != 0u;
        const bool has_maxh = (in.flags & kFlagHasMaxH) != 0u;
        const bool has_maxd = (in.flags & kFlagHasMaxD) != 0u;
        const bool has_pick = (in.flags & kFlagHasPick) != 0u;
        const bool locked_target = (in.flags & kFlagLockedTarget) != 0u;
        const bool play_move = (in.flags & kFlagPlayMove) != 0u;
        const bool play_fire = (in.flags & kFlagPlayFire) != 0u;
        const bool has_tagged_vis = (in.flags & kFlagHasTaggedVis) != 0u;

        // 1. Emergency S&D / DD / Sab bomb bailout (never CTF, never body_hurt).
        const bool want_exit = eval_bomb_bailout(in, env);

        // 2. Floor probe & self-learning soft ceiling.
        const float floor_z = probe_floor_z(env, pos, in.drone_ent, slot.launch_pos.z);
        if (!in_range && pos.z > floor_z + 180.0f) {
            slot.soft_max_z = (std::min)(slot.soft_max_z, pos.z - 48.0f);
        }

        // 3. Gunfire flinch / evasion on damagetaken delta.
        if (in.damagetaken > slot.last_damagetaken) {
            slot.flinch_until = env.now_ms + 1200;
            slot.flinch_side = -slot.flinch_side;
            slot.loitering = false;
            if (!has_pick) {
                slot.has_mission_goal = false;
                slot.commit_until = env.now_ms;
                slot.wp_count = 0u;
                slot.wp_i = 0u;
            }
        }
        slot.last_damagetaken = in.damagetaken;
        const bool in_flinch = (env.now_ms < slot.flinch_until);

        // 4. Target tracking, lost-target memory, and Jammer Overwatch state.
        if (has_pick) {
            if (slot.tgt_ent != in.pick_ent) {
                slot.tgt_ent = in.pick_ent;
                slot.tgt_seen_t = env.now_ms;
            }
            slot.last_tgt_pos = in.pick_pos;
            slot.last_tgt_t = env.now_ms;
        } else {
            slot.tgt_ent = -1;
        }

        if (has_tagged_vis && in.pick_ent >= 0 && in.pick_ent < static_cast<int>(kMaxBots)) {
            const std::size_t pe = static_cast<std::size_t>(in.pick_ent);
            if (slot.jam_ent != in.pick_ent) {
                if (env.now_ms >= slot.jam_cd_until[pe]) {
                    slot.jam_ent = in.pick_ent;
                    slot.jam_start_t = env.now_ms;
                    slot.jam_pos = in.pick_pos;
                }
            } else {
                slot.jam_pos = in.pick_pos;
            }
        }
        if (slot.jam_ent >= 0 && slot.jam_ent < static_cast<int>(kMaxBots)) {
            const std::size_t je = static_cast<std::size_t>(slot.jam_ent);
            if (env.now_ms - slot.jam_start_t >= 4500) {
                slot.jam_cd_until[je] = env.now_ms + 15000;
                slot.jam_ent = -1;
            } else if (!has_tagged_vis && (env.now_ms - slot.tag_t > 250)) {
                slot.jam_ent = -1;
            }
        }

        const bool jam_active = !has_pick && slot.jam_ent >= 0 &&
                                (has_tagged_vis || (env.now_ms - slot.tag_t <= 250)) &&
                                (env.now_ms - slot.jam_start_t < 4500);
        const bool lost_peek = !has_pick && !jam_active && (slot.last_tgt_t > 0) &&
                               (env.now_ms >= slot.last_tgt_t) &&
                               (env.now_ms - slot.last_tgt_t <= 2500);

        // 5. 1-second snag detector.
        if (dist3d_sq(pos, slot.prog_pos) >= 14.0f * 14.0f) {
            slot.prog_pos = pos;
            slot.prog_t = env.now_ms;
        } else if (play_move && (env.now_ms - slot.prog_t >= 1000) && (env.now_ms >= slot.snag_until)) {
            slot.snag_until = env.now_ms + 1000;
            slot.snag_yaw_sign = -slot.snag_yaw_sign;
            slot.leg_snags += 1;
            slot.leg_had_snag = true;
            slot.prog_t = env.now_ms;
            if (slot.leg_snags >= 2) {
                if (slot.mission_zone != botnav::btz::kNoZone && slot.mission_zone < botnav::btz::kMaxZones) {
                    slot.zone_visit_until[slot.mission_zone] = env.now_ms + 18000;
                }
                slot.has_mission_goal = false;
                slot.wp_count = 0u;
                slot.wp_i = 0u;
                slot.leg_snags = 0;
            }
        }
        const bool in_snag = (env.now_ms < slot.snag_until);

        // 6. 4-State Mission Selection with 5.0 s commit hysteresis.
        MissionState active_mission = MissionState::kPatrol;
        Vec3 goal = slot.has_mission_goal ? slot.mission_goal : pos;
        bool hold_xy = false;

        if (has_pick || jam_active || lost_peek || in_flinch) {
            active_mission = MissionState::kActiveContact;
            slot.loitering = false;
            if (has_pick) {
                const Vec3 flat = Vec3{pos.x - in.pick_pos.x, pos.y - in.pick_pos.y, 0.0f};
                const float d = dist2d(pos, in.pick_pos);
                if (d > 460.0f || d < 260.0f) {
                    const Vec3 away = (d >= 1.0f) ? norm2d(flat) : Vec3{1.0f, 0.0f, 0.0f};
                    goal = Vec3{in.pick_pos.x + away.x * 360.0f,
                                in.pick_pos.y + away.y * 360.0f,
                                in.pick_pos.z};
                } else {
                    goal = Vec3{pos.x, pos.y, in.pick_pos.z};
                    hold_xy = true;
                }
            } else if (jam_active) {
                const Vec3 flat = Vec3{pos.x - slot.jam_pos.x, pos.y - slot.jam_pos.y, 0.0f};
                const float d = dist2d(pos, slot.jam_pos);
                if (d > 175.0f || d < 120.0f) {
                    const Vec3 away = (d >= 1.0f) ? norm2d(flat) : Vec3{1.0f, 0.0f, 0.0f};
                    goal = Vec3{slot.jam_pos.x + away.x * 148.0f,
                                slot.jam_pos.y + away.y * 148.0f,
                                slot.jam_pos.z};
                } else {
                    goal = Vec3{pos.x, pos.y, slot.jam_pos.z};
                    hold_xy = true;
                }
            } else if (lost_peek) {
                const Vec3 flat = Vec3{pos.x - slot.last_tgt_pos.x, pos.y - slot.last_tgt_pos.y, 0.0f};
                const float d = dist2d(pos, slot.last_tgt_pos);
                if (d > 380.0f || d < 240.0f) {
                    const Vec3 away = (d >= 1.0f) ? norm2d(flat) : Vec3{1.0f, 0.0f, 0.0f};
                    goal = Vec3{slot.last_tgt_pos.x + away.x * 300.0f,
                                slot.last_tgt_pos.y + away.y * 300.0f,
                                slot.last_tgt_pos.z};
                } else {
                    goal = Vec3{pos.x, pos.y, slot.last_tgt_pos.z};
                    hold_xy = true;
                }
            } else {
                // Flinch without visible target: break away laterally.
                const Vec3 fwd_xy = forward_from_angles(0.0f, in.cam_angles.y);
                const Vec3 side_xy = rotate2d(fwd_xy, slot.flinch_side > 0 ? -90.0f : 90.0f);
                goal = Vec3{pos.x + side_xy.x * 220.0f, pos.y + side_xy.y * 220.0f, floor_z};
            }
        } else {
            // Check escort duty cap (9 s duty -> 15 s cooldown).
            if (slot.escort_active && (env.now_ms - slot.escort_start_t >= 9000)) {
                slot.escort_active = false;
                slot.escort_ent = -1;
                slot.escort_cd_until = env.now_ms + 15000;
                slot.has_mission_goal = false;
                slot.commit_until = env.now_ms;
            }

            const bool committed = slot.has_mission_goal &&
                                   (slot.mission == MissionState::kUrgentObj || slot.mission == MissionState::kTeamIntel) &&
                                   (env.now_ms < slot.commit_until);

            if (committed) {
                active_mission = slot.mission;
                if (slot.escort_active) {
                    Vec3 updated{};
                    if (refresh_escort_goal(slot, env, &updated)) {
                        slot.mission_goal = updated;
                    }
                }
                goal = slot.mission_goal;
            } else {
                slot.escort_active = false;
                slot.escort_ent = -1;
                MissionPick mp{};
                if (pick_urgent_objective(env, pos, &mp)) {
                    set_mission(slot, MissionState::kUrgentObj, mp, env.now_ms, 5000);
                } else if (pick_team_intel(slot, in, env, &mp)) {
                    set_mission(slot, MissionState::kTeamIntel, mp, env.now_ms, 5000);
                } else {
                    update_patrol_mission(slot, env, pos, in.cam_angles.y);
                }
                active_mission = slot.mission;
                goal = slot.mission_goal;
                if (slot.loitering) hold_xy = true;
            }
        }

        // 7. Aerial .bna Polyline Navigation & Direct Sky Shortcut.
        Vec3 steer_pt = goal;
        bool used_shortcut = false;
        bool replanned_this_tick = false;
        const bool out_of_range = (!in_range) ||
                                  (has_maxd && dist2d(pos, in.map_center) >= in.max_dist - 120.0f);

        if (out_of_range) {
            steer_pt = slot.launch_pos;
            hold_xy = false;
            slot.loitering = false;
        } else if (!hold_xy && !in_snag && !in_flinch) {
            const float d2g = dist2d(pos, goal);
            bool direct_ok = false;
            if (d2g <= 550.0f && d2g > 36.0f && !slot.leg_had_snag) {
                const Vec3 gdir = norm2d(goal - pos);
                const float sweep_d = (std::min)(d2g, 180.0f);
                if (box_clear(env, pos, pos + gdir * sweep_d, in.drone_ent)) {
                    const TraceHit htr = trace_ray(env, pos, Vec3{goal.x, goal.y, pos.z}, in.drone_ent);
                    if (!htr.start_solid && !htr.all_solid && htr.fraction >= 0.999f) {
                        direct_ok = true;
                    }
                }
            }

            if (direct_ok) {
                steer_pt = goal;
                used_shortcut = true;
            } else if (env.snap_fn && env.route_fn && d2g > 64.0f) {
                auto try_plan = [&](bool force) noexcept {
                    const bool goal_shifted = (dist2d_sq(goal, slot.route_goal) > 180.0f * 180.0f);
                    const bool cd_ok = (env.now_ms - slot.last_plan_t >= 1500);
                    const bool need_plan = force ||
                                           goal_shifted ||
                                           (cd_ok && ((slot.wp_count == 0u) || (slot.wp_i >= slot.wp_count) || (d2g > 220.0f)));
                    if (!need_plan) return;
                    const AerialSnap sf = env.snap_fn(pos, 192.0f, env.user);
                    const AerialSnap st = env.snap_fn(goal, 192.0f, env.user);
                    if (!sf.ok || !st.ok) {
                        slot.last_plan_t = env.now_ms;
                        return;
                    }
                    PolyPlanOut plan{};
                    const bool ok = env.route_fn(sf, st, slot.avoid_links.data(), slot.avoid_n, &plan, env.user);
                    if (ok && plan.ok && plan.count > 0u) {
                        slot.wp_count = (std::min)(plan.count, static_cast<std::uint32_t>(kMaxWaypts));
                        for (std::uint32_t i = 0u; i < slot.wp_count; ++i) {
                            slot.waypts[i] = plan.pts[i];
                        }
                        slot.wp_i = 0u;
                        slot.route_goal = goal;
                        slot.last_plan_t = env.now_ms;
                        replanned_this_tick = true;
                    } else if (!plan.budgeted_out) {
                        slot.last_plan_t = env.now_ms;
                    }
                };

                try_plan(false);

                // Blocked link / kLadder (4) / kCatch (5) check on active or imminent link segment.
                for (int attempt = 0; attempt < 2 && slot.wp_i < slot.wp_count; ++attempt) {
                    bool avoided = false;
                    const std::uint32_t check_hi = (std::min)(slot.wp_count, slot.wp_i + 2u);
                    for (std::uint32_t wi = slot.wp_i; wi < check_hi; ++wi) {
                        const auto& wp = slot.waypts[wi];
                        if (!wp.is_link) continue;
                        if (dist2d(pos, wp.pt) > 280.0f) continue;

                        const bool is_climb_link =
                            (wp.link_kind == botnav::poly::kLadder || wp.link_kind == botnav::poly::kCatch);
                        const float tz = (std::max)(pos.z, wp.pt.z + 64.0f);
                        const float lz = (std::max)(pos.z, wp.land.z + 64.0f);
                        const bool across_clear =
                            box_clear(env, Vec3{wp.pt.x, wp.pt.y, tz}, Vec3{wp.land.x, wp.land.y, lz}, in.drone_ent);
                        bool climb_blocked = false;
                        if (is_climb_link) {
                            const Vec3 top_pt{wp.pt.x, wp.pt.y, (std::max)(pos.z, wp.pt.z + 52.0f)};
                            climb_blocked = !ceiling_clear(env, top_pt, in.drone_ent, 36.0f);
                        }
                        if (!across_clear || climb_blocked) {
                            add_avoid_link(slot, wp.link_id);
                            slot.wp_count = 0u;
                            slot.wp_i = 0u;
                            try_plan(true);
                            avoided = true;
                            break;
                        }
                    }
                    if (!avoided) break;
                }

                // Advance polyline by 2D cylinder (<= 85 u) or past-segment dot projection.
                while (slot.wp_i + 1u < slot.wp_count) {
                    const auto& cur_w = slot.waypts[slot.wp_i];
                    const auto& nxt_w = slot.waypts[slot.wp_i + 1u];
                    if (dist2d_sq(pos, cur_w.pt) <= 85.0f * 85.0f) {
                        ++slot.wp_i;
                        continue;
                    }
                    if (slot.wp_i > 0u) {
                        const auto& prev_w = slot.waypts[slot.wp_i - 1u];
                        const float sx = cur_w.pt.x - prev_w.pt.x;
                        const float sy = cur_w.pt.y - prev_w.pt.y;
                        const float px = pos.x - cur_w.pt.x;
                        const float py = pos.y - cur_w.pt.y;
                        if ((px * sx + py * sy) > 0.0f && dist2d_sq(pos, cur_w.pt) <= 180.0f * 180.0f) {
                            ++slot.wp_i;
                            continue;
                        }
                    }
                    const float nx = nxt_w.pt.x - cur_w.pt.x;
                    const float ny = nxt_w.pt.y - cur_w.pt.y;
                    const float fx = pos.x - cur_w.pt.x;
                    const float fy = pos.y - cur_w.pt.y;
                    if ((fx * nx + fy * ny) > 0.0f && dist2d_sq(pos, nxt_w.pt) < dist2d_sq(cur_w.pt, nxt_w.pt)) {
                        ++slot.wp_i;
                        continue;
                    }
                    break;
                }

                if (slot.wp_i < slot.wp_count) {
                    std::uint32_t target_wi = slot.wp_i;
                    const std::uint32_t look_max = (std::min)(slot.wp_count - 1u, slot.wp_i + 3u);
                    for (std::uint32_t k = look_max; k > slot.wp_i; --k) {
                        bool crosses_link = false;
                        for (std::uint32_t m = slot.wp_i; m <= k; ++m) {
                            if (slot.waypts[m].is_link) {
                                crosses_link = true;
                                break;
                            }
                        }
                        if (crosses_link) continue;
                        const Vec3 cand = slot.waypts[k].pt;
                        const float dc = dist2d(pos, cand);
                        if (dc > 340.0f) continue;
                        if (box_clear(env, pos, Vec3{cand.x, cand.y, pos.z}, in.drone_ent)) {
                            target_wi = k;
                            break;
                        }
                    }
                    steer_pt = slot.waypts[target_wi].pt;
                }
            }
        }

        // 8. 4-Band Verticality, Climb-Over Shortcut, and Actual-Hit-Point Archway Ducking.
        float cur_sky_exp = 0.5f;
        if (env.btz && env.btz->loaded()) {
            const std::uint8_t cz = nearest_btz_zone(*env.btz, pos);
            if (cz != botnav::btz::kNoZone) {
                if (const auto* zd = env.btz->zone(cz)) cur_sky_exp = zd->sky_exposure;
            }
        }
        const float ref_z = (std::max)(floor_z, steer_pt.z);

        float desired_z = ref_z + 190.0f;
#ifdef RIDE_UAV_MUTANT_FIXED_LAUNCH_Z
        desired_z = slot.launch_pos.z + 170.0f;
#else
        if (has_pick) {
            desired_z = in.pick_pos.z + 175.0f;
        } else if (jam_active) {
            desired_z = slot.jam_pos.z + 145.0f;
        } else if (lost_peek) {
            desired_z = slot.last_tgt_pos.z + 175.0f;
        } else if (in_flinch) {
            desired_z = (std::max)(floor_z + 64.0f, pos.z - 90.0f);
        } else if ((slot.loitering || dist2d(pos, goal) <= 320.0f) && cur_sky_exp >= 0.45f) {
            // Band 1: High Open-Sky Overwatch (+270..320 u)
            desired_z = ref_z + 295.0f;
        } else {
            // Band 3: Mid Street Cruise (+175..210 u)
            desired_z = ref_z + (cur_sky_exp >= 0.45f ? 210.0f : 185.0f);
        }
#endif

        Vec3 steer_dir = norm2d(steer_pt - pos);
        const float steer_dist2d = dist2d(pos, steer_pt);
        bool fwd_clear = true;
        bool brake_xy = false;
        bool climbing_over = false;
        bool archway_rejected = false;

        if (!hold_xy && !in_snag && !out_of_range && steer_dist2d > 36.0f) {
            Vec3 hit_pt{};
            fwd_clear = box_clear_hit(env, pos, pos + steer_dir * 96.0f, in.drone_ent, &hit_pt);
            if (!fwd_clear) {
                // Try Band 2: Climb-Over Shortcut (+120 u probe up to ref_z + 340 u) outdoors.
                const float climb_cap = (std::min)(ref_z + 340.0f, slot.soft_max_z);
                const float climb_z = pos.z + 120.0f;
                if (cur_sky_exp >= 0.35f && climb_z <= climb_cap &&
                    (!has_maxh || climb_z <= in.max_height - 64.0f) &&
                    ceiling_clear(env, pos, in.drone_ent, 120.0f) &&
                    box_clear(env, Vec3{pos.x, pos.y, climb_z},
                              Vec3{pos.x + steer_dir.x * 120.0f, pos.y + steer_dir.y * 120.0f, climb_z},
                              in.drone_ent)) {
                    climbing_over = true;
                    slot.ducking = false;
                    desired_z = climb_z;
                    brake_xy = true;
                } else {
                    // Actual-hit-point archway header detection.
                    const Vec3 probe_xy{hit_pt.x + steer_dir.x * 4.0f,
                                        hit_pt.y + steer_dir.y * 4.0f,
                                        pos.z};
                    const float ahead_floor_z = probe_floor_z(env, probe_xy, in.drone_ent, floor_z);
                    const float low_z = ahead_floor_z + 56.0f;
                    const bool low_clear =
                        box_clear(env, Vec3{pos.x, pos.y, low_z},
                                  Vec3{pos.x + steer_dir.x * 96.0f, pos.y + steer_dir.y * 96.0f, low_z},
                                  in.drone_ent);
                    const TraceHit up_tr = trace_ray(env,
                                                     Vec3{probe_xy.x, probe_xy.y, ahead_floor_z + 36.0f},
                                                     Vec3{probe_xy.x, probe_xy.y, ahead_floor_z + 256.0f},
                                                     in.drone_ent);
                    const float lintel_z = (up_tr.start_solid || up_tr.all_solid)
                        ? (ahead_floor_z + 36.0f)
                        : ((up_tr.fraction < 1.0f)
                            ? (ahead_floor_z + 36.0f + up_tr.fraction * 220.0f)
                            : (ahead_floor_z + 256.0f));
                    const float opening_h = lintel_z - ahead_floor_z;
                    if (opening_h < 66.0f) {
                        archway_rejected = true;
                        slot.ducking = false;
                    } else if (low_clear) {
                        slot.ducking = true;
                        slot.duck_z = (std::max)(floor_z + 52.0f, lintel_z - 48.0f);
                        slot.duck_until = env.now_ms + 1500;
                        desired_z = slot.duck_z;
                        brake_xy = !box_clear(env, pos, pos + steer_dir * 72.0f, in.drone_ent);
                    }
                }
            }
        }

        if (slot.ducking) {
            if (env.now_ms >= slot.duck_until) {
                slot.ducking = false;
            } else {
                const bool pass72 = box_clear(env, pos, pos + steer_dir * 72.0f, in.drone_ent);
                desired_z = (std::min)(desired_z, slot.duck_z);
                brake_xy = !pass72;
                const Vec3 ahead_pt = pos + steer_dir * 64.0f;
                if (pass72 && fwd_clear &&
                    ceiling_clear(env, pos, in.drone_ent, 48.0f) &&
                    ceiling_clear(env, ahead_pt, in.drone_ent, 48.0f)) {
                    slot.ducking = false;
                }
            }
        }

        // Ceiling & range-bounds clamps.
        if (has_maxh) {
            desired_z = (std::min)(desired_z, in.max_height - 64.0f);
        }
        if (slot.soft_max_z < 1e8f) {
            desired_z = (std::min)(desired_z, slot.soft_max_z);
        }
        if (out_of_range) {
            desired_z = (std::min)(desired_z, floor_z + 90.0f);
        }

        // 9. Scaled vertical sweeps & movement commands.
        int cmd_z = 0;
        int fwd_cmd = 0;
        int right_cmd = 0;

#ifdef RIDE_UAV_MUTANT_UNSCALED_DOWN_SWEEP
        const float dn_u = 56.0f;
#else
        const float dn_u = (std::max)(12.0f, (std::min)(56.0f, pos.z - floor_z - 32.0f));
#endif
        const float up_u = (std::max)(12.0f, (std::min)(48.0f, desired_z - pos.z));
        const bool down_clear = box_clear(env, pos, Vec3{pos.x, pos.y, pos.z - dn_u}, in.drone_ent);
        const bool ceil0_clear = ceiling_clear(env, pos, in.drone_ent, 0.0f);
        const float z_deadband = slot.ducking ? 4.0f : 24.0f;

        if (play_move) {
            if (in_snag) {
                if (!ceil0_clear && down_clear) cmd_z = -1;
                fwd_cmd = -64;
                right_cmd = slot.snag_yaw_sign * 80;
            } else {
                if (!ceil0_clear) {
                    if (down_clear) cmd_z = -1;
                } else if (out_of_range) {
                    if (down_clear && pos.z > floor_z + 48.0f) cmd_z = -1;
                } else if (desired_z - pos.z > z_deadband && ceiling_clear(env, pos, in.drone_ent, up_u)) {
                    cmd_z = 1;
                } else if (desired_z - pos.z < -z_deadband && down_clear) {
                    cmd_z = -1;
                }

                if (in_flinch && !out_of_range) {
                    fwd_cmd = -32;
                    right_cmd = slot.flinch_side * 118;
                    if (down_clear && pos.z > floor_z + 52.0f) cmd_z = -1;
                } else if (!hold_xy && !brake_xy && steer_dist2d > 36.0f) {
                    Vec3 move_dir = steer_dir;
                    bool can_move = fwd_clear || out_of_range || (slot.ducking && !brake_xy);
                    if (!can_move) {
                        // 5-ray lateral fan (0, +-35, +-70 deg, 120 u) with turn-side hysteresis.
                        const float s = static_cast<float>(slot.fan_side);
                        const float angles[5] = {0.0f, 35.0f * s, -35.0f * s, 70.0f * s, -70.0f * s};
                        for (int ri = 0; ri < 5; ++ri) {
                            const Vec3 cand = rotate2d(steer_dir, angles[ri]);
                            if (box_clear(env, pos, pos + cand * 120.0f, in.drone_ent)) {
                                move_dir = cand;
                                can_move = true;
                                if (ri == 2 || ri == 4) slot.fan_side = -slot.fan_side;
                                break;
                            }
                        }
                    }
                    if (can_move) {
                        const bool slow_mode = (active_mission == MissionState::kActiveContact) || slot.loitering;
                        const float throttle = slow_mode ? 78.0f : 118.0f;
                        world_dir_to_cmd(move_dir, in.cam_angles.y, throttle, &fwd_cmd, &right_cmd);
                    }
                }
            }
        }

        // 10. Natural Camera: corner-lookahead + discrete glance-holds / combat tracking.
        Vec3 des_ang = in.cam_angles;
        if (has_pick) {
            des_ang = vec_to_angles(in.pick_pos - in.cam_origin);
        } else if (jam_active) {
            const Vec3 base = vec_to_angles(slot.jam_pos - in.cam_origin);
            const float osc = 35.0f * std::sin(static_cast<float>(env.now_ms - slot.jam_start_t) * 0.0040f);
            des_ang.x = 35.0f;
            des_ang.y = angle_clamp180(base.y + osc);
        } else if (lost_peek) {
            const Vec3 base = vec_to_angles(slot.last_tgt_pos - in.cam_origin);
            const float osc = 18.0f * std::sin(static_cast<float>(env.now_ms - slot.last_tgt_t) * 0.0045f);
            des_ang.x = (std::max)(8.0f, (std::min)(45.0f, base.x));
            des_ang.y = angle_clamp180(base.y + osc);
        } else if (slot.loitering) {
            const float elapsed_s = static_cast<float>(env.now_ms - slot.loiter_start_t) * 0.001f;
            des_ang.x = 20.0f;
            des_ang.y = angle_clamp180(slot.loiter_base_yaw + elapsed_s * 40.0f);
        } else {
            // Transit flight: look 400-520 u ahead along the polyline, pitched 16-20 deg down,
            // with periodic discrete 25-40 deg side-lane glance-holds (0.8-1.1 s).
            const Vec3 look_pt = compute_lookahead_point(slot, pos, steer_dir, ref_z);
            const Vec3 base = vec_to_angles(look_pt - in.cam_origin);
            des_ang.x = (std::max)(16.0f, (std::min)(20.0f, base.x));
            float yaw = base.y;

            if (env.now_ms >= slot.glance_until && env.now_ms >= slot.next_glance_t) {
                slot.glance_side = -slot.glance_side;
                const float mag = 25.0f + rand01(slot.rng) * 15.0f;
                const std::int32_t hold_ms = 800 + static_cast<std::int32_t>(rand01(slot.rng) * 300.0f);
                const std::int32_t gap_ms = 2600 + static_cast<std::int32_t>(rand01(slot.rng) * 1200.0f);
                slot.glance_yaw_off = mag * static_cast<float>(slot.glance_side);
                slot.glance_until = env.now_ms + hold_ms;
                slot.next_glance_t = slot.glance_until + gap_ms;
            }
            if (env.now_ms < slot.glance_until) {
                yaw = angle_clamp180(yaw + slot.glance_yaw_off);
            }
            des_ang.y = yaw;
        }

        const Vec3 nxt_ang = smooth_angles(in.cam_angles, des_ang, in.sp_max_deg);

        // 11. Fair tag gating: locked_target never bypasses sp_notice_ms.
        int act_flags = 0;
        if (has_pick) {
            const float dot = cone_dot(in.pick_pos, in.cam_origin, nxt_ang.x, nxt_ang.y);
#ifdef RIDE_UAV_MUTANT_LOCKED_BYPASSES_NOTICE
            const bool can_tag = play_fire && (env.now_ms - slot.tag_t >= 400) &&
                                 (locked_target || ((env.now_ms - slot.tgt_seen_t >= in.sp_notice_ms) && dot >= 0.98f));
#else
            const bool can_tag = play_fire && (env.now_ms - slot.tag_t >= 400) &&
                                 (env.now_ms - slot.tgt_seen_t >= in.sp_notice_ms) &&
                                 (locked_target || dot >= 0.98f);
#endif
            if (can_tag) {
                slot.tag_t = env.now_ms;
                act_flags |= kActWantTag;
                if (in.pick_ent >= 0 && in.pick_ent < static_cast<int>(kMaxBots)) {
                    const std::size_t pe = static_cast<std::size_t>(in.pick_ent);
                    if (env.now_ms >= slot.jam_cd_until[pe]) {
                        slot.jam_ent = in.pick_ent;
                        slot.jam_start_t = env.now_ms;
                        slot.jam_pos = in.pick_pos;
                    }
                }
            }
        }
        if (want_exit) {
            act_flags |= kActWantExit;
        }

        out.fwd_cmd = fwd_cmd;
        out.right_cmd = right_cmd;
        out.cmd_z = cmd_z;
        out.nxt_pitch = nxt_ang.x;
        out.nxt_yaw = nxt_ang.y;
        out.act_flags = act_flags;

        if (dbg) {
            dbg->mission = active_mission;
            dbg->floor_z = floor_z;
            dbg->desired_z = desired_z;
            dbg->soft_max_z = slot.soft_max_z;
            dbg->ducking = slot.ducking;
            dbg->climbing_over = climbing_over;
            dbg->used_shortcut = used_shortcut;
            dbg->out_of_range = out_of_range;
            dbg->jam_active = jam_active;
            dbg->flinch_active = in_flinch;
            dbg->loitering = slot.loitering;
            dbg->archway_rejected = archway_rejected;
            dbg->replanned_this_tick = replanned_this_tick;
            dbg->wp_count = slot.wp_count;
            dbg->wp_i = slot.wp_i;
            dbg->avoid_count = slot.avoid_n;
            dbg->goal = goal;
            dbg->steer_pt = steer_pt;
        }
        return out;
    }

private:
    struct MissionPick {
        Vec3 goal{};
        std::uint8_t zone = botnav::btz::kNoZone;
        float sky_exp = 0.5f;
        bool is_escort = false;
        int escort_ent = -1;
    };

    static float rand01(std::uint32_t& state) noexcept {
        std::uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = (x != 0u) ? x : 0x9E3779B9u;
        return static_cast<float>(state & 0xFFFFu) / 65536.0f;
    }

    static TraceHit trace_ray(const RideUavEnv& env, const Vec3& a, const Vec3& b, int drone_ent) noexcept {
        if (!env.trace_fn) return TraceHit{1.0f, false, false};
        return env.trace_fn(a, b, drone_ent, kCollisionMask, env.user);
    }

    static bool box_clear_hit(const RideUavEnv& env, const Vec3& from, const Vec3& to,
                              int drone_ent, Vec3* out_hit_pos) noexcept {
        static constexpr Vec3 kOffsets[6] = {
            {0.0f, 0.0f, -27.0f},
            {0.0f, 0.0f, 9.0f},
            {18.0f, 0.0f, -9.0f},
            {-18.0f, 0.0f, -9.0f},
            {0.0f, 18.0f, -9.0f},
            {0.0f, -18.0f, -9.0f},
        };
        float min_f = 1.0f;
        Vec3 hit_pt = to;
        bool clear = true;
        const Vec3 delta = to - from;
        for (int i = 0; i < 6; ++i) {
            const Vec3 a = from + kOffsets[i];
            const Vec3 b = to + kOffsets[i];
            const TraceHit h = trace_ray(env, a, b, drone_ent);
            if (h.start_solid || h.all_solid) {
                min_f = 0.0f;
                hit_pt = a;
                clear = false;
                break;
            }
            if (h.fraction < min_f) {
                min_f = h.fraction;
                hit_pt = a + delta * h.fraction;
            }
            if (h.fraction < 0.9999f) clear = false;
        }
        if (out_hit_pos) *out_hit_pos = hit_pt;
        return clear;
    }

    static bool box_clear(const RideUavEnv& env, const Vec3& from, const Vec3& to, int drone_ent) noexcept {
        return box_clear_hit(env, from, to, drone_ent, nullptr);
    }

    static bool ceiling_clear(const RideUavEnv& env, const Vec3& pos, int drone_ent, float climb_u) noexcept {
        return box_clear(env, pos, Vec3{pos.x, pos.y, pos.z + climb_u + 36.0f}, drone_ent);
    }

    static float probe_floor_z(const RideUavEnv& env, const Vec3& pt, int drone_ent, float fallback_z) noexcept {
        const TraceHit tr = trace_ray(env, pt, Vec3{pt.x, pt.y, pt.z - 1024.0f}, drone_ent);
        if (!tr.start_solid && !tr.all_solid && tr.fraction < 1.0f) {
            return pt.z - tr.fraction * 1024.0f;
        }
        return fallback_z;
    }

    static std::uint8_t nearest_btz_zone(const botnav::btz::BtzGraph& btz, const Vec3& pt) noexcept {
        const std::uint32_t Z = btz.zone_count();
        std::uint8_t best = botnav::btz::kNoZone;
        float best_d2 = 1e30f;
        for (std::uint32_t zi = 0u; zi < Z; ++zi) {
            const auto* zd = btz.zone(static_cast<std::uint8_t>(zi));
            if (!zd) continue;
            const float dx = zd->center[0] - pt.x;
            const float dy = zd->center[1] - pt.y;
            const float dz = (zd->center[2] - pt.z) * 0.35f;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = static_cast<std::uint8_t>(zi);
            }
        }
        return best;
    }

    static void add_avoid_link(RideUavSlot& slot, std::uint32_t link_id) noexcept {
        for (std::uint32_t i = 0u; i < slot.avoid_n; ++i) {
            if (slot.avoid_links[i] == link_id) return;
        }
        if (slot.avoid_n < kMaxAvoidLinks) {
            slot.avoid_links[slot.avoid_n++] = link_id;
        }
    }

    static void set_mission(RideUavSlot& slot, MissionState st, const MissionPick& mp,
                            std::int32_t now_ms, std::int32_t commit_ms) noexcept {
        const bool goal_changed = !slot.has_mission_goal || (dist2d_sq(slot.mission_goal, mp.goal) > 120.0f * 120.0f);
        slot.mission = st;
        slot.mission_goal = mp.goal;
        slot.mission_zone = mp.zone;
        slot.mission_sky_exp = mp.sky_exp;
        slot.has_mission_goal = true;
        slot.commit_until = now_ms + commit_ms;
        slot.loitering = false;
        if (mp.is_escort) {
            if (!slot.escort_active) slot.escort_start_t = now_ms;
            slot.escort_active = true;
            slot.escort_ent = mp.escort_ent;
        } else {
            slot.escort_active = false;
            slot.escort_ent = -1;
        }
        if (goal_changed) {
            slot.leg_start_t = now_ms;
            slot.leg_snags = 0;
            slot.leg_had_snag = false;
            slot.avoid_n = 0u;
        }
    }

    // S&D / DD / Sab emergency bomb bailout (exact owner_team polarity; never CTF or body_hurt).
    static bool eval_bomb_bailout(const RideUavIn& in, const RideUavEnv& env) noexcept {
        if (env.mode_id != botmode::MODE_SD &&
            env.mode_id != botmode::MODE_DD &&
            env.mode_id != botmode::MODE_SAB) {
            return false;
        }
        if (!env.objs || env.obj_count == 0u || env.bot_team == 0) return false;

        const bool has_vis_defusing = (in.flags & kFlagVisDefusing) != 0u;
        const bool has_any_pick = ((in.flags & kFlagHasPick) != 0u) || ((in.flags & kFlagHasTaggedVis) != 0u);

        for (std::uint32_t i = 0u; i < env.obj_count; ++i) {
            const auto& ob = env.objs[i];
            if (ob.kind != botbrain::OBJ_INTERACT_POINT) continue;
            if ((ob.obj_flags & botbrain::kObjFlagIsDefuse) == 0u) continue;

            const Vec3 ob_pos{ob.pos.x, ob.pos.y, ob.pos.z};
            const bool body_in_reach = env.body_pos_valid && (dist3d(env.body_pos, ob_pos) <= 900.0f);

            // Planted bomb descriptor sets owner_team = defending team that must defuse.
            if (static_cast<int>(ob.owner_team) == env.bot_team) {
                // Enemy planted on our site (public HUD/announcer).
                if (((env.mode_id == botmode::MODE_SD || env.mode_id == botmode::MODE_SAB) &&
                     env.living_teammates <= 2) ||
                    body_in_reach) {
                    return true;
                }
            } else if (ob.owner_team != 0u) {
                // Our team planted; bail only if our body can reach (<= 900 u) AND we fairly observe defuse.
                if (!body_in_reach) continue;

                // 1) Drone's own camera visibly sees enemy defusing on screen.
                if (has_vis_defusing && (!has_any_pick || dist2d(in.pick_pos, ob_pos) <= 250.0f)) {
                    return true;
                }
                // 2) Fresh heard briefcase defuse cue near the bomb.
                if (env.briefcase_alert.active &&
                    env.briefcase_alert.kind == 2 &&
                    env.briefcase_alert.age_ms >= 0 &&
                    env.briefcase_alert.age_ms <= 3000 &&
                    dist3d(env.briefcase_alert.pos, ob_pos) <= 220.0f) {
                    return true;
                }
                // 3) Fresh filtered teammate sighting on the bomb (<= 120 u, <= 3000 ms).
                if (env.belief && env.belief->loaded() && env.belief_ctx >= 0) {
                    for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
                        const auto sq = env.belief->last_sighting(env.belief_ctx, e, env.callout_filter);
                        if (!sq.ok) continue;
                        if (env.now_ms < sq.seen_ms || (env.now_ms - sq.seen_ms) > 3000) continue;
                        const Vec3 feet{sq.feet.x, sq.feet.y, sq.feet.z};
                        if (dist2d(feet, ob_pos) <= 120.0f) return true;
                    }
                }
            }
        }
        return false;
    }

    // State 2: Urgent public objective (planted bomb, contested/active cap, dropped flag/bomb, 5 s carrier ping).
    static bool pick_urgent_objective(const RideUavEnv& env, const Vec3& pos, MissionPick* out) noexcept {
        float best_score = -1.0f;
        bool found = false;

        if (env.objs && env.obj_count > 0u) {
            for (std::uint32_t i = 0u; i < env.obj_count; ++i) {
                const auto& ob = env.objs[i];
                float prio = -1.0f;
                if (ob.kind == botbrain::OBJ_INTERACT_POINT &&
                    (ob.obj_flags & botbrain::kObjFlagIsDefuse) != 0u) {
                    prio = 100.0f;
                } else if (ob.kind == botbrain::OBJ_CAPTURE_ZONE &&
                           (((ob.obj_flags & botbrain::kObjFlagContested) != 0u) ||
                            ob.progress_01 > 0.05f ||
                            ob.urgency >= 0.90f)) {
                    prio = 85.0f + ob.urgency * 10.0f;
                } else if (ob.kind == botbrain::OBJ_COLLECT_ITEM &&
                           (ob.obj_flags & botbrain::kObjFlagEnemyOnly) == 0u &&
                           (((ob.obj_flags & botbrain::kObjFlagDroppedBomb) != 0u) ||
                            ob.urgency >= 0.90f)) {
                    prio = 80.0f + ob.urgency * 10.0f;
                }
                if (prio < 0.0f) continue;

                const Vec3 op{ob.pos.x, ob.pos.y, ob.pos.z};
                const float d = dist2d(pos, op);
                const float sc = prio - d * 0.005f;
                if (!found || sc > best_score) {
                    found = true;
                    best_score = sc;
                    out->goal = op;
                    out->zone = ob.zone_id;
                    out->sky_exp = 0.6f;
                    out->is_escort = false;
                }
            }
        }

        if (env.carrier_ping && env.carrier_ping->has_ping &&
            !env.carrier_ping->carrier_assassin_pro &&
            env.carrier_ping_obj_age_ms >= 0 && env.carrier_ping_obj_age_ms <= 1500) {
            const Vec3 pp{env.carrier_ping->ping_pos.x, env.carrier_ping->ping_pos.y, env.carrier_ping->ping_pos.z};
            const float sc = 82.0f - dist2d(pos, pp) * 0.005f;
            if (!found || sc > best_score) {
                found = true;
                best_score = sc;
                out->goal = pp;
                out->zone = (env.btz && env.btz->loaded()) ? nearest_btz_zone(*env.btz, pp) : botnav::btz::kNoZone;
                out->sky_exp = 0.6f;
                out->is_escort = false;
            }
        }
        return found;
    }

    // State 3: Filtered team sighting -> above-prior belief hotspot -> friendly push / escort.
    static bool pick_team_intel(const RideUavSlot& slot, const RideUavIn& in,
                                const RideUavEnv& env, MissionPick* out) noexcept {
        const Vec3 pos = in.drone_pos;

        // 3a. Filtered team sighting of an unmarked living enemy (age <= 6000 ms).
        if (env.belief && env.belief->loaded() && env.belief_ctx >= 0) {
            bool found_s = false;
            float best_sc = -1e9f;
            for (int e = 0; e < static_cast<int>(kMaxBots); ++e) {
                if ((in.marked_mask & (1ull << static_cast<unsigned>(e))) != 0ull) continue;
                const auto sq = env.belief->last_sighting(env.belief_ctx, e, env.callout_filter);
                if (!sq.ok) continue;
                if (env.now_ms < sq.seen_ms || (env.now_ms - sq.seen_ms) > 6000) continue;
                const Vec3 feet{sq.feet.x, sq.feet.y, sq.feet.z};
                const float age_s = static_cast<float>(env.now_ms - sq.seen_ms) * 0.001f;
                const float sc = 10.0f - age_s - dist2d(pos, feet) * 0.002f;
                if (!found_s || sc > best_sc) {
                    found_s = true;
                    best_sc = sc;
                    out->goal = feet;
                    out->zone = sq.zone_id;
                    out->sky_exp = 0.5f;
                    out->is_escort = false;
                }
            }
            if (found_s) return true;
        }

        // 3b. Above-baseline belief hotspot (excess above exposure_noise_floor + threat_ring + death_heat >= 0.25).
        if (env.belief && env.belief->loaded() && env.btz && env.btz->loaded() && env.belief_ctx >= 0) {
            const std::uint32_t Z = env.btz->zone_count();
            const float noise_floor = botnav::belief::exposure_noise_floor(env.living_enemies);

            std::array<float, botnav::btz::kMaxZones> cue_bonus{};
            const auto& ring = env.belief->threat_ring().cues(env.belief_ctx);
            for (const auto& rc : ring) {
                if (!rc.active || rc.zone_id >= Z || rc.zone_id >= botnav::btz::kMaxZones) continue;
                if (env.now_ms < rc.cue_ms || (env.now_ms - rc.cue_ms) > 6000) continue;
                cue_bonus[rc.zone_id] += 0.35f * rc.conf;
            }

            bool found_b = false;
            float best_sc = 0.0f;
            for (std::uint32_t zi = 0u; zi < Z && zi < botnav::btz::kMaxZones; ++zi) {
                if (env.now_ms < slot.zone_visit_until[zi]) continue;
                const auto* zd = env.btz->zone(static_cast<std::uint8_t>(zi));
                if (!zd) continue;
                const float ez = env.belief->expected_enemies(env.belief_ctx, static_cast<std::uint8_t>(zi));
                const float excess = (std::max)(0.0f, ez - noise_floor);
                const float dh = env.belief->death_heat_at(env.belief_ctx, static_cast<std::uint8_t>(zi));
                const float signal = excess + cue_bonus[zi] + 0.35f * dh;
                if (signal < 0.25f) continue;

                const float sky_w = (zd->sky_exposure >= 0.30f) ? 1.0f : 0.45f;
                const float sc = signal * sky_w;
                if (!found_b || sc > best_sc) {
                    found_b = true;
                    best_sc = sc;
                    out->goal = Vec3{zd->center[0], zd->center[1], zd->center[2]};
                    out->zone = static_cast<std::uint8_t>(zi);
                    out->sky_exp = zd->sky_exposure;
                    out->is_escort = false;
                }
            }
            if (found_b) return true;
        }

        // 3c. Friendly push / human owner / friendly carrier escort (9 s duty / 15 s cooldown).
        if (env.teambased && env.now_ms >= slot.escort_cd_until) {
            bool found_e = false;
            float best_sc = -1e9f;
            Vec3 best_pt{};
            int best_ent = -1;

            if (env.objs && env.obj_count > 0u) {
                for (std::uint32_t i = 0u; i < env.obj_count; ++i) {
                    const auto& ob = env.objs[i];
                    if (ob.kind != botbrain::OBJ_ESCORT_CARRIER) continue;
                    const bool friendly = ((ob.obj_flags & botbrain::kObjFlagFriendlyOnly) != 0u) ||
                                          (env.bot_team != 0 && static_cast<int>(ob.owner_team) == env.bot_team);
                    if (!friendly) continue;
                    const Vec3 cp{ob.pos.x, ob.pos.y, ob.pos.z};
                    Vec3 dir = norm2d(Vec3{ob.deliver_pos.x - cp.x, ob.deliver_pos.y - cp.y, 0.0f});
                    const float sc = 100.0f - dist2d(pos, cp) * 0.01f;
                    if (!found_e || sc > best_sc) {
                        found_e = true;
                        best_sc = sc;
                        best_pt = Vec3{cp.x + dir.x * 300.0f, cp.y + dir.y * 300.0f, cp.z};
                        best_ent = ob.carrier_ent;
                    }
                }
            }

            if (env.teammates && env.teammate_count > 0u) {
                for (std::uint32_t i = 0u; i < env.teammate_count; ++i) {
                    const auto& tm = env.teammates[i];
                    if (!tm.is_human && !tm.is_carrier && !tm.is_fighting) continue;
                    const float prio = tm.is_carrier ? 95.0f : (tm.is_human ? 85.0f : 70.0f);
                    const float sc = prio - dist2d(pos, tm.pos) * 0.01f;
                    if (!found_e || sc > best_sc) {
                        found_e = true;
                        best_sc = sc;
                        const Vec3 dir = norm2d(tm.fwd);
                        best_pt = Vec3{tm.pos.x + dir.x * 300.0f, tm.pos.y + dir.y * 300.0f, tm.pos.z};
                        best_ent = tm.ent;
                    }
                }
            }

            if (!found_e && env.human_ctx && env.human_ctx->present && env.human_ctx->alive &&
                env.human_ctx->same_team && !env.human_ctx->stealth_loadout) {
                const Vec3 hp{env.human_ctx->origin.x, env.human_ctx->origin.y, env.human_ctx->origin.z};
                const Vec3 dir = norm2d(in.map_center - hp);
                found_e = true;
                best_pt = Vec3{hp.x + dir.x * 300.0f, hp.y + dir.y * 300.0f, hp.z};
                best_ent = -1;
            }

            if (found_e) {
                out->goal = best_pt;
                out->zone = (env.btz && env.btz->loaded()) ? nearest_btz_zone(*env.btz, best_pt) : botnav::btz::kNoZone;
                out->sky_exp = 0.55f;
                out->is_escort = true;
                out->escort_ent = best_ent;
                return true;
            }
        }
        return false;
    }

    static bool refresh_escort_goal(const RideUavSlot& slot, const RideUavEnv& env, Vec3* out_goal) noexcept {
        if (slot.escort_ent >= 0 && env.teammates && env.teammate_count > 0u) {
            for (std::uint32_t i = 0u; i < env.teammate_count; ++i) {
                if (env.teammates[i].ent == slot.escort_ent) {
                    const auto& tm = env.teammates[i];
                    const Vec3 dir = norm2d(tm.fwd);
                    *out_goal = Vec3{tm.pos.x + dir.x * 300.0f, tm.pos.y + dir.y * 300.0f, tm.pos.z};
                    return true;
                }
            }
        }
        return false;
    }

    // State 4: Graph-walk open-sky patrol (unvisited .btz zones 600-1200 u, 18 s cooldown, 2.5 s arrival loiter).
    static void update_patrol_mission(RideUavSlot& slot, const RideUavEnv& env,
                                      const Vec3& pos, float cam_yaw) noexcept {
#ifdef RIDE_UAV_MUTANT_LAUNCH_ORBIT
        static constexpr Vec3 kOrbit[4] = {
            {280.0f, 0.0f, 0.0f},
            {0.0f, 280.0f, 0.0f},
            {-280.0f, 0.0f, 0.0f},
            {0.0f, -280.0f, 0.0f},
        };
        Vec3 g = slot.launch_pos + kOrbit[slot.patrol_step & 3];
        if (dist2d_sq(pos, g) <= 64.0f * 64.0f) {
            slot.patrol_step = (slot.patrol_step + 1) & 3;
            g = slot.launch_pos + kOrbit[slot.patrol_step];
        }
        slot.mission = MissionState::kPatrol;
        slot.mission_goal = g;
        slot.has_mission_goal = true;
        slot.loitering = false;
        (void)cam_yaw;
        (void)env;
        return;
#else
        if (slot.mission == MissionState::kPatrol && slot.has_mission_goal) {
            if (slot.loitering) {
                if (env.now_ms < slot.loiter_until) return;
                slot.loitering = false;
                slot.has_mission_goal = false;
            } else if (dist2d_sq(pos, slot.mission_goal) <= 220.0f * 220.0f) {
                if (slot.mission_zone != botnav::btz::kNoZone && slot.mission_zone < botnav::btz::kMaxZones) {
                    slot.zone_visit_until[slot.mission_zone] = env.now_ms + 18000;
                }
                slot.loitering = true;
                slot.loiter_start_t = env.now_ms;
                slot.loiter_until = env.now_ms + 2500;
                slot.loiter_base_yaw = cam_yaw;
                return;
            } else if ((env.now_ms - slot.leg_start_t >= 12000) || (slot.leg_snags >= 2)) {
                if (slot.mission_zone != botnav::btz::kNoZone && slot.mission_zone < botnav::btz::kMaxZones) {
                    slot.zone_visit_until[slot.mission_zone] = env.now_ms + 18000;
                }
                slot.has_mission_goal = false;
            } else {
                return;
            }
        }

        // Collect eligible active non-KC mode objective zones (skipping KC dog tags and own home CTF flag).
        std::array<bool, botnav::btz::kMaxZones> obj_zone_bonus{};
        Vec3 best_obj_pt{};
        bool have_obj_pt = false;
        float best_obj_d = 1e9f;
        if (env.objs && env.obj_count > 0u) {
            for (std::uint32_t i = 0u; i < env.obj_count; ++i) {
                const auto& ob = env.objs[i];
                if (ob.kind == botbrain::OBJ_NONE || ob.kind == botbrain::OBJ_SURVIVE_HUNT) continue;
                if (ob.kind == botbrain::OBJ_COLLECT_ITEM) {
                    // Exclude KC dog tags (flags == 0 && urgency < 0.80) and own home CTF stand.
                    if (ob.obj_flags == 0u && ob.urgency < 0.80f) continue;
                    if ((ob.obj_flags & botbrain::kObjFlagEnemyOnly) != 0u &&
                        env.bot_team != 0 && static_cast<int>(ob.owner_team) == env.bot_team) {
                        continue;
                    }
                }
                if (ob.zone_id != botnav::btz::kNoZone && ob.zone_id < botnav::btz::kMaxZones) {
                    obj_zone_bonus[ob.zone_id] = true;
                }
                const Vec3 op{ob.pos.x, ob.pos.y, ob.pos.z};
                const float d = dist2d(pos, op);
                if (d >= 300.0f && (!have_obj_pt || d < best_obj_d)) {
                    have_obj_pt = true;
                    best_obj_d = d;
                    best_obj_pt = op;
                }
            }
        }

        MissionPick pick{};
        bool found = false;

        if (env.btz && env.btz->loaded()) {
            const std::uint32_t Z = env.btz->zone_count();
            const float* cent = (env.belief && env.belief->loaded()) ? env.belief->centrality_array() : nullptr;

            auto eval_zones = [&](bool enforce_cd) noexcept {
                float best_sc = -1e9f;
                for (std::uint32_t zi = 0u; zi < Z && zi < botnav::btz::kMaxZones; ++zi) {
                    if (enforce_cd && env.now_ms < slot.zone_visit_until[zi]) continue;
                    const auto* zd = env.btz->zone(static_cast<std::uint8_t>(zi));
                    if (!zd) continue;
                    const Vec3 zp{zd->center[0], zd->center[1], zd->center[2]};
                    const float d = dist2d(pos, zp);
                    if (d < 260.0f) continue;

                    float dist_w = 1.0f;
                    if (d < 600.0f) {
                        dist_w = 0.55f + 0.45f * ((d - 260.0f) / 340.0f);
                    } else if (d > 1200.0f) {
                        dist_w = (std::max)(0.25f, 1.0f - (d - 1200.0f) / 2400.0f);
                    }
                    const float c_val = cent ? cent[zi] : 0.5f;
                    const float base = (0.25f + zd->sky_exposure) * (0.35f + c_val) * dist_w;
                    const float obj_b = obj_zone_bonus[zi] ? 0.85f : 0.0f;
                    const float away_launch = (dist2d(zp, slot.launch_pos) > 550.0f) ? 0.35f : 0.0f;
                    const float jitter = rand01(slot.rng) * 0.12f;
                    const float sc = base + obj_b + away_launch + jitter;
                    if (!found || sc > best_sc) {
                        found = true;
                        best_sc = sc;
                        pick.goal = zp;
                        pick.zone = static_cast<std::uint8_t>(zi);
                        pick.sky_exp = zd->sky_exposure;
                    }
                }
            };
            eval_zones(true);
            if (!found) eval_zones(false);
        }

        if (!found) {
            if (have_obj_pt) {
                pick.goal = best_obj_pt;
            } else {
                // Fallback wide patrol circuit away from launch when no .btz is loaded.
                const float ang = static_cast<float>(slot.patrol_step) * 72.0f * kDegToRad;
                slot.patrol_step = (slot.patrol_step + 1) % 5;
                pick.goal = Vec3{slot.launch_pos.x + std::cos(ang) * 820.0f,
                                 slot.launch_pos.y + std::sin(ang) * 820.0f,
                                 slot.launch_pos.z};
            }
            pick.zone = botnav::btz::kNoZone;
            pick.sky_exp = 0.5f;
        }

        set_mission(slot, MissionState::kPatrol, pick, env.now_ms, 0);
        slot.wp_count = 0u;
        slot.wp_i = 0u;
#endif
    }

    static Vec3 compute_lookahead_point(const RideUavSlot& slot, const Vec3& pos,
                                        const Vec3& steer_dir, float ref_z) noexcept {
        constexpr float kLookDist = 460.0f;
        if (slot.wp_count > 0u && slot.wp_i < slot.wp_count) {
            float accum = 0.0f;
            Vec3 prev = pos;
            for (std::uint32_t wi = slot.wp_i; wi < slot.wp_count; ++wi) {
                const Vec3 cur = slot.waypts[wi].pt;
                const float seg = dist2d(prev, cur);
                if (accum + seg >= kLookDist && seg > 1e-3f) {
                    const float t = (kLookDist - accum) / seg;
                    return Vec3{prev.x + (cur.x - prev.x) * t,
                                prev.y + (cur.y - prev.y) * t,
                                ref_z + 24.0f};
                }
                accum += seg;
                prev = cur;
            }
            if (dist2d(pos, prev) >= 120.0f) {
                return Vec3{prev.x, prev.y, ref_z + 24.0f};
            }
        }
        return Vec3{pos.x + steer_dir.x * kLookDist, pos.y + steer_dir.y * kLookDist, ref_z + 24.0f};
    }

    std::array<RideUavSlot, kMaxBots> slots_{};
};

}  // namespace botrideuav
