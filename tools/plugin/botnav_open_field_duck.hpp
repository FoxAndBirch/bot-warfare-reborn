#pragma once
// botnav_open_field_duck.hpp -- Believable Shooting:
// Pure engine-free open-field under-fire crouch-tuck, lateral crouch-weave, and dual-ray open-field prone (>1000 u).
// Zero Windows/IW5 headers, zero heap allocations, pure LF, MSVC /W4 /WX.
//
// Strictly gated on real gunfire bullet hits ONLY (MOD_PISTOL_BULLET / MOD_RIFLE_BULLET / MOD_HEAD_SHOT / MOD_SHOTGUN):
//   - ZERO near-miss triggers, ZERO fall/splash/melee triggers, Unfair exempt!
//   - Works BOTH before and after in.has_target admission (preempts MOVE_SET_TARGET at mover level).
//   - Passes kFmFlagCrouch (clearing kFmFlagSprint) directly into FastMove so crouch-stepping actually crouches!

#include <cmath>
#include <cstdint>
#include <cstring>

namespace botopen {

constexpr std::uint32_t kFmFlagSprint = 1u << 0;  // matches botcorridor::kFmFlagSprint
constexpr std::uint32_t kFmFlagCrouch = 1u << 1;  // matches botcorridor::kFmFlagCrouch

constexpr std::int32_t kFarHitWindowMs    = 1200;
constexpr float        kFarHitMinDistU    = 1000.0f;
constexpr float        kCoverTuckMinDistU = 24.0f;
constexpr float        kCoverTuckMaxDistU = 240.0f;
constexpr float        kCoverTuckMaxDot   = 0.20f;   // lateral or away only — never step forward into shooter!
constexpr float        kWeaveMaxAbsDot    = 0.35f;   // lateral crouch-weave perpendicular to shooter
constexpr float        kProneRayDistU     = 48.0f;   // dual-ray floor check (-view_fwd AND -to_shooter)
constexpr std::int32_t kOpenRollCooldownMs = 5500;

inline bool is_gunfire_bullet_mod(const char* mod) noexcept {
    if (!mod || mod[0] == '\0') return false;
    return std::strcmp(mod, "MOD_PISTOL_BULLET") == 0 ||
           std::strcmp(mod, "MOD_RIFLE_BULLET") == 0 ||
           std::strcmp(mod, "MOD_HEAD_SHOT") == 0 ||
           std::strcmp(mod, "MOD_SHOTGUN") == 0;
}

// True when a weapon name identifies a Juggernaut kit weapon (e.g. iw5_m60jugg_mp, iw5_mp412jugg_mp,
// iw5_usp45jugg_mp, iw5_riotshieldjugg_mp) whose carrier runs allowprone(false) in stock _juggernaut.gsc.
inline bool is_jugg_weapon_name(const char* name) noexcept {
    if (!name || name[0] == '\0') return false;
    return std::strstr(name, "jugg_mp") != nullptr;
}

struct FarBulletHitStamp {
    std::int32_t hit_ms = -100000;
    int          attacker_ent = -1;
    float        dist_u = 0.0f;
    float        to_shooter_x = 0.0f;
    float        to_shooter_y = 0.0f;
};

// Stamp real gunfire bullet damage only (rejects MOD_FALLING, MOD_GRENADE_SPLASH, MOD_MELEE, etc.).
inline bool note_far_bullet_damage(FarBulletHitStamp& stamp,
                                   const char* mod,
                                   float victim_x, float victim_y,
                                   bool has_attacker_pos,
                                   float att_x, float att_y,
                                   int attacker_ent,
                                   std::int32_t now_ms) noexcept {
#ifndef BODY_MUTANT_DUCK_ACCEPTS_NON_GUNFIRE
    if (!is_gunfire_bullet_mod(mod)) return false;
#else
    (void)mod;
#endif
    if (!has_attacker_pos || attacker_ent < 0) return false;
    const float dx = att_x - victim_x;
    const float dy = att_y - victim_y;
    const float d = std::hypot(dx, dy);
    if (!(d > 1.0f) || !std::isfinite(d)) return false;
    stamp.hit_ms = now_ms;
    stamp.attacker_ent = attacker_ent;
    stamp.dist_u = d;
    stamp.to_shooter_x = dx / d;
    stamp.to_shooter_y = dy / d;
    return true;
}

enum class OpenFieldMode : std::uint8_t {
    kNone         = 0u,
    kCoverTuck    = 1u,
    kOpenProne    = 2u,
    kLateralWeave = 3u,
};

struct OpenFieldState {
    OpenFieldMode mode = OpenFieldMode::kNone;
    std::int32_t  start_ms = -100000;
    std::int32_t  until_ms = -100000;
    std::int32_t  last_open_roll_ms = -100000;
    float         step_to_x = 0.0f;
    float         step_to_y = 0.0f;
    float         step_to_z = 0.0f;
};

struct OpenFieldIn {
    bool              enabled = false;  // bots_human_gunplay_v2==1 && !unfair
    std::int32_t      now_ms = 0;
    int               bot_ent = 0;
    float             origin_x = 0.0f;
    float             origin_y = 0.0f;
    float             origin_z = 0.0f;
    float             view_yaw_deg = 0.0f;
    bool              on_ground = true;
    bool              standing = true;  // (pm_flags & 0x3u) == 0u
    bool              blocked = false;  // vantage, at_spot, missile, hazard, offhand, plant, shield, urgent, stance_busy
    bool              has_close_enemy_400u = false;
    bool              outranged_short_or_high_kick = false;
    FarBulletHitStamp stamp{};
    bool              has_anchor_cand = false;
    float             anchor_x = 0.0f;
    float             anchor_y = 0.0f;
    float             anchor_z = 0.0f;
    bool              has_route_cand = false;
    float             route_x = 0.0f;
    float             route_y = 0.0f;
    float             route_z = 0.0f;
    // Lobby Chemistry v2 under-fire lean (0=balanced default, +1=prefer Lateral Crouch-Weave [Blitz],
    // -1=prefer Cover Tuck & Open Prone [Tactical/Siege Fortress]). Strictly ignored when !enabled!
    std::int8_t       lobby_open_field_lean = 0;
    // False when prone is blocked by the engine/kit (e.g. Juggernaut allowprone(false), bNoProne weapon, bots_prone_use=0).
    // Falls back cleanly to Lateral Crouch-Weave instead of emitting kOpenProne + fm_off!
    bool              allow_prone = true;
};

struct OpenFieldOut {
    bool          active = false;
    OpenFieldMode mode = OpenFieldMode::kNone;
    bool          want_fm_off = false;
    bool          hold_prone = false;
    bool          want_crouch_step = false;
    std::uint32_t fm_flags = 0u;
    float         step_to_x = 0.0f;
    float         step_to_y = 0.0f;
    float         step_to_z = 0.0f;
};

template <class FloorRayFn>
inline OpenFieldOut step_open_field_reaction(OpenFieldState& st,
                                             const OpenFieldIn& in,
                                             FloorRayFn&& check_floor_ray) noexcept {
    OpenFieldOut out{};
    if (!in.enabled || !in.on_ground || in.blocked || in.has_close_enemy_400u) {
        st.mode = OpenFieldMode::kNone;
        return out;
    }

    // 1. Continue active reaction until timer expires or crouch step arrives
    if (st.mode != OpenFieldMode::kNone) {
        bool done = (in.now_ms < st.start_ms) || (in.now_ms >= st.until_ms) ||
                    (st.mode == OpenFieldMode::kOpenProne && !in.allow_prone);
        if (!done && (st.mode == OpenFieldMode::kCoverTuck || st.mode == OpenFieldMode::kLateralWeave)) {
            const float rem = std::hypot(st.step_to_x - in.origin_x, st.step_to_y - in.origin_y);
            if (rem <= 16.0f) done = true;
        }
        if (done) {
            st.mode = OpenFieldMode::kNone;
        } else {
            out.active = true;
            out.mode = st.mode;
            if (st.mode == OpenFieldMode::kOpenProne) {
                out.want_fm_off = true;
                out.hold_prone = true;
            } else {
                out.want_crouch_step = true;
                out.fm_flags = kFmFlagCrouch;
                out.step_to_x = st.step_to_x;
                out.step_to_y = st.step_to_y;
                out.step_to_z = st.step_to_z;
            }
            return out;
        }
    }

    // 2. Fresh trigger: strictly standing, real gunfire hit <= 1200 ms ago from > 1000 u!
    if (!in.standing) return out;
    if (in.stamp.hit_ms <= 0 || in.now_ms < in.stamp.hit_ms ||
        (in.now_ms - in.stamp.hit_ms) > kFarHitWindowMs) {
        return out;
    }
    if (!(in.stamp.dist_u > kFarHitMinDistU)) return out;
    const float sx = in.stamp.to_shooter_x;
    const float sy = in.stamp.to_shooter_y;
    if (!(sx * sx + sy * sy > 0.25f)) return out;

    // Branch A: Safe nearby cover/corner crouch-tuck (<= 240 u base; tightened to 140 u for Blitz weave lean,
    // widened to 280 u for Tactical/Fortress cover-tuck lean; dot(step_dir, to_shooter) <= 0.20, walkable)
    const float eff_tuck_max_u = (in.lobby_open_field_lean > 0)
        ? 140.0f
        : ((in.lobby_open_field_lean < 0) ? (kCoverTuckMaxDistU + 40.0f) : kCoverTuckMaxDistU);
    auto try_tuck = [&](bool has_c, float cx, float cy, float cz) noexcept -> bool {
        if (!has_c) return false;
        const float dx = cx - in.origin_x;
        const float dy = cy - in.origin_y;
        const float d = std::hypot(dx, dy);
        if (d < kCoverTuckMinDistU || d > eff_tuck_max_u) return false;
        const float ux = dx / d;
        const float uy = dy / d;
        const float dot_sh = ux * sx + uy * sy;
#ifndef BODY_MUTANT_DUCK_STEPS_FORWARD
        if (dot_sh > kCoverTuckMaxDot) return false;
#else
        (void)dot_sh;
#endif
        const float step_u = (d > 100.0f) ? 100.0f : d;
        if (!check_floor_ray(ux, uy, 16.0f, step_u)) return false;
        st.mode = OpenFieldMode::kCoverTuck;
        st.start_ms = in.now_ms;
        st.until_ms = in.now_ms + 750;
        st.step_to_x = in.origin_x + ux * step_u;
        st.step_to_y = in.origin_y + uy * step_u;
        st.step_to_z = cz;
        out.active = true;
        out.mode = OpenFieldMode::kCoverTuck;
        out.want_crouch_step = true;
        out.fm_flags = kFmFlagCrouch;
        out.step_to_x = st.step_to_x;
        out.step_to_y = st.step_to_y;
        out.step_to_z = st.step_to_z;
        return true;
    };
    if (try_tuck(in.has_anchor_cand, in.anchor_x, in.anchor_y, in.anchor_z)) return out;
    if (try_tuck(in.has_route_cand, in.route_x, in.route_y, in.route_z)) return out;

    // Branch B: Caught truly out in the open (>1000 u, no safe tuck <=240 u, >= 5.5 s cooldown)
    if (in.now_ms >= st.last_open_roll_ms && (in.now_ms - st.last_open_roll_ms) < kOpenRollCooldownMs) {
        return out;
    }
    st.last_open_roll_ms = in.now_ms;

    std::uint32_t h = (static_cast<std::uint32_t>(in.bot_ent + 13) * 2654435761u) ^
                      (static_cast<std::uint32_t>(in.stamp.hit_ms) * 2246822519u) ^
                      (static_cast<std::uint32_t>(in.stamp.attacker_ent + 7) * 3266489917u);
    h = (h ^ (h >> 16u)) * 0x45d9f3bu;
    h = (h ^ (h >> 16u));
    const float u_roll = static_cast<float>(h & 0xFFFFu) * (1.0f / 65535.0f);
    float prone_prob = in.outranged_short_or_high_kick ? 0.50f : 0.35f;
    if (in.lobby_open_field_lean > 0) {
        prone_prob = (prone_prob > 0.30f) ? (prone_prob - 0.25f) : 0.05f;
    } else if (in.lobby_open_field_lean < 0) {
        prone_prob = (prone_prob < 0.60f) ? (prone_prob + 0.25f) : 0.85f;
    }

    // Open-Field Hit-the-Dirt Prone (~35% base / ~50% outranged): dual-ray 48 u clearance along -view_fwd AND -to_shooter!
    if (in.allow_prone && u_roll < prone_prob) {
        constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
        const float yr = in.view_yaw_deg * kDegToRad;
        const float back_view_x = -std::cos(yr);
        const float back_view_y = -std::sin(yr);
        const bool ray_view_ok = check_floor_ray(back_view_x, back_view_y, 16.0f, kProneRayDistU);
#ifdef BODY_MUTANT_OPEN_PRONE_SINGLE_RAY
        const bool ray_shooter_ok = true;
#else
        const bool ray_shooter_ok = check_floor_ray(-sx, -sy, 16.0f, kProneRayDistU);
#endif
        if (ray_view_ok && ray_shooter_ok) {
            const std::int32_t dur_ms = 1100 + static_cast<std::int32_t>((h >> 16u) % 501u);
            st.mode = OpenFieldMode::kOpenProne;
            st.start_ms = in.now_ms;
            st.until_ms = in.now_ms + dur_ms;
            out.active = true;
            out.mode = OpenFieldMode::kOpenProne;
            out.want_fm_off = true;
            out.hold_prone = true;
            return out;
        }
    }

    // Lateral Crouch-Weave (remaining ~50-65% or fallback when dual-ray prone floor check fails):
    // 650-950 ms perpendicular crouch-step (|dot| <= 0.35, verified walkable floor)
    const float first_s = ((h & 0x10000u) != 0u) ? 1.0f : -1.0f;
    for (const float sgn : {first_s, -first_s}) {
        const float lx = -sy * sgn;
        const float ly = sx * sgn;
        if (std::fabs(lx * sx + ly * sy) <= kWeaveMaxAbsDot && check_floor_ray(lx, ly, 16.0f, 84.0f)) {
            const std::int32_t dur_ms = 650 + static_cast<std::int32_t>((h >> 17u) % 301u);
            st.mode = OpenFieldMode::kLateralWeave;
            st.start_ms = in.now_ms;
            st.until_ms = in.now_ms + dur_ms;
            st.step_to_x = in.origin_x + lx * 80.0f;
            st.step_to_y = in.origin_y + ly * 80.0f;
            st.step_to_z = in.origin_z;
            out.active = true;
            out.mode = OpenFieldMode::kLateralWeave;
            out.want_crouch_step = true;
            out.fm_flags = kFmFlagCrouch;
            out.step_to_x = st.step_to_x;
            out.step_to_y = st.step_to_y;
            out.step_to_z = st.step_to_z;
            return out;
        }
    }

    return out;
}

}  // namespace botopen
