#pragma once
// botnav_attention.hpp -- Unified Non-Combat Attention & Readiness Focus Table.
// Pure C++20 header (zero Windows or IW5 engine headers) evaluated once per 50 ms body tick.
//
// Strict priority order (first active source wins):
//   P0_DAMAGE_TURN          : Incoming directional combat damage whip (ready_max=2, pre_ads=false, OverrideSoft)
//   P1_EAR_CUE              : Own-ear footstep/gunfire corner hold (ready_max=2, pre_ads=ear_held, OverrideSoft)
//   P2_VANTAGE_SILL         : .btc1 VantageHold window/ledge post  (ready_max=2, pre_ads=true,     OverrideSoft)
//   P3_TACTICAL_HOLD        : OffAngleHold / arrived HOLDOUT / ANTICIPATE / CHOKE_REACT (ready_max=2, pre_ads=true, OverrideSoft)
//   P4_PUSH_CLEAR_CORNER    : Active push_clear corner slice excl. Horizon Scan (ready_max=pc_rmax, pre_ads=pc_held, OverrideSoft)
//   P5_BELIEF_OR_QUIET_PREAIM: belief_preaim (prob>=0.22) or quiet_approach pre-aim (ready_max=(ads>=0.75?2:1), pre_ads=want_pre_ads)
//   P6_BRAIN_TRANSIT_LOOK   : Non-hold Brain look_pt               (ready_max=1, pre_ads=false)
//   P7_HORIZON_SCAN         : Open-ground Horizon Scan glance      (ready_max=0, pre_ads=false; strictly lowest priority)
//
// Every P0..P6 winner with ready_max >= 1 automatically feeds EyesEngine's Ready/Alert focus!

#include <cmath>
#include <cstdint>
#include <cstring>

namespace botattn {

constexpr float kBeliefPreaimMinProb = 0.22f;
constexpr float kBeliefFullReadyAdsFrac = 0.75f;
constexpr std::int32_t kDamageTurnDurationMs = 1600;
constexpr float kDamageTurnLookDistU = 550.0f;
constexpr std::int32_t kDamageAllyGlanceMs = 1200;
constexpr float kDamageAllyGlanceLookDistU = 500.0f;

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct DamageAlert {
    bool active = false;
    int attacker_ent = -1;
    Vec3f look_pt{};
    std::int32_t until_ms = -100000;
};

inline bool is_directional_combat_damage_mod(const char* mod) noexcept {
    if (!mod || mod[0] == '\0') return true;
    return std::strcmp(mod, "MOD_FALLING") != 0 &&
           std::strcmp(mod, "MOD_TRIGGER_HURT") != 0 &&
           std::strcmp(mod, "MOD_SUICIDE") != 0 &&
           std::strcmp(mod, "MOD_CRUSH") != 0;
}

// Compute unit horizontal incoming damage direction (victim -> attacker):
// prefers honest -vDir (matching IW5's red HUD damage arc), falls back to horizontal (attacker - victim).
inline bool compute_damage_turn_dir(const Vec3f& vdir,
                                    bool has_attacker_pos,
                                    const Vec3f& attacker_origin,
                                    const Vec3f& victim_origin,
                                    Vec3f& out_horiz_dir) noexcept {
    float dx = 0.0f;
    float dy = 0.0f;
    if (std::isfinite(vdir.x) && std::isfinite(vdir.y) && (vdir.x * vdir.x + vdir.y * vdir.y > 1e-4f)) {
        dx = -vdir.x;
        dy = -vdir.y;
    } else if (has_attacker_pos &&
               std::isfinite(attacker_origin.x) && std::isfinite(attacker_origin.y) &&
               std::isfinite(victim_origin.x) && std::isfinite(victim_origin.y)) {
        dx = attacker_origin.x - victim_origin.x;
        dy = attacker_origin.y - victim_origin.y;
    }
    const float len2 = dx * dx + dy * dy;
    if (!(len2 > 1e-4f)) return false;
    const float inv = 1.0f / std::sqrt(len2);
    out_horiz_dir = Vec3f{dx * inv, dy * inv, 0.0f};
    return true;
}

// Latch a P0_DAMAGE_TURN alert on directional enemy combat damage (returns false for self/fall/hurt/suicide).
// Optional blur_deg > 0 (bots_human_gunplay_v2): applies a deterministic yaw blur so the initial whip lands in the
// general direction (e.g. +/-15..22 deg Regular, +/-7..10 deg Legend, 0 Unfair) and the bot still locates visually.
inline bool try_latch_damage_alert(DamageAlert& alert,
                                   int victim,
                                   int attacker,
                                   int dmg,
                                   const char* mod,
                                   const Vec3f& vdir,
                                   const Vec3f& victim_eye,
                                   const Vec3f& victim_origin,
                                   bool has_attacker_pos,
                                   const Vec3f& attacker_origin,
                                   std::int32_t now_ms,
                                   float blur_deg = 0.0f) noexcept {
#ifdef ATTN_MUTANT_FALLING_TRIGGERS_P0
    if (dmg <= 0) return false;
    (void)victim;
    (void)attacker;
    (void)mod;
#else
    if (dmg <= 0 || attacker < 0 || attacker == victim) return false;
    if (!is_directional_combat_damage_mod(mod)) return false;
#endif
    Vec3f hdir{};
    if (!compute_damage_turn_dir(vdir, has_attacker_pos, attacker_origin, victim_origin, hdir)) {
        return false;
    }
#ifndef ATTN_MUTANT_P0_ZERO_BLUR
    if (blur_deg > 0.01f && std::isfinite(blur_deg)) {
        const std::uint32_t bucket = static_cast<std::uint32_t>((now_ms > 0 ? now_ms : 0) / 250);
        std::uint32_t h = (static_cast<std::uint32_t>(victim + 17) * 2654435761u) ^
                          (static_cast<std::uint32_t>(attacker + 31) * 2246822519u) ^
                          (bucket * 3266489917u);
        h ^= (h >> 16u);
        h *= 0x7feb352du;
        h ^= (h >> 15u);
        const float sign = (h & 1u) ? 1.0f : -1.0f;
        const float frac = static_cast<float>((h >> 1u) & 0xFFu) * (1.0f / 255.0f);
        const float mag_deg = blur_deg * (0.70f + 0.30f * frac);
        constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
        const float ang = sign * mag_deg * kDegToRad;
        const float c = std::cos(ang);
        const float s = std::sin(ang);
        const float rx = hdir.x * c - hdir.y * s;
        const float ry = hdir.x * s + hdir.y * c;
        hdir.x = rx;
        hdir.y = ry;
    }
#else
    (void)blur_deg;
#endif
    alert.active = true;
    alert.attacker_ent = attacker;
    alert.look_pt = Vec3f{
        victim_eye.x + hdir.x * kDamageTurnLookDistU,
        victim_eye.y + hdir.y * kDamageTurnLookDistU,
        victim_eye.z};
    alert.until_ms = now_ms + kDamageTurnDurationMs;
    return true;
}

enum class Priority : std::uint8_t {
    kNone                  = 0u,
    kP1EarCue              = 1u,
    kP2VantageSill         = 2u,
    kP3TacticalHold        = 3u,
    kP4PushClearCorner     = 4u,
    kP5BeliefOrQuietPreaim = 5u,
    kP6BrainTransitLook    = 6u,
    kP7HorizonScan         = 7u,
    kP0DamageTurn          = 8u,
};

struct FocusIn {
    float ads_frac = 0.0f;

    bool has_p0_damage_turn = false;
    Vec3f p0_pt{};

    bool has_p1_ear = false;
    Vec3f p1_pt{};
    bool p1_pre_ads = false;

    bool has_p2_vantage = false;
    Vec3f p2_pt{};
    bool p2_pre_ads = true;

    bool has_p3_tactical_hold = false;
    Vec3f p3_pt{};
    bool p3_pre_ads = true;

    bool has_p4_push_corner = false;
    Vec3f p4_pt{};
    bool p4_pre_ads = false;
    std::uint8_t p4_ready_max = 2u;

    bool has_p5_belief = false;
    float p5_belief_prob = 0.0f;
    Vec3f p5_belief_pt{};
    bool has_p5_quiet = false;
    Vec3f p5_quiet_pt{};
    bool p5_want_pre_ads = false;

    bool has_p6_brain_transit = false;
    Vec3f p6_pt{};
    bool p6_transit_no_ready = false;  // bots_human_gunplay_v2: P6 transit look grants ready_max=0 (no free Alert!)

    bool has_p7_horizon_scan = false;
    Vec3f p7_pt{};
};

struct FocusOut {
    Priority winner = Priority::kNone;
    bool has_look = false;
    bool override_soft_look = false;
    Vec3f focus_pt{};
    bool pre_ads = false;
    bool has_ready_focus = false;
    std::uint8_t ready_max_level = 0u;
    bool held_corner = false;
};

inline FocusOut select_focus(const FocusIn& in) noexcept {
    FocusOut out{};
    auto commit = [&](Priority pri, const Vec3f& pt, std::uint8_t rmax, bool pre_ads, bool soft_ov) noexcept {
        out.winner = pri;
        out.has_look = true;
        out.override_soft_look = soft_ov;
        out.focus_pt = pt;
        out.pre_ads = pre_ads;
        out.ready_max_level = rmax;
        out.has_ready_focus = (rmax >= 1u);
        out.held_corner = pre_ads && (rmax >= 1u);
#ifdef ATTN_MUTANT_DROPS_P2_P3_READY
        if (pri != Priority::kP1EarCue && pri != Priority::kP4PushClearCorner) {
            out.has_ready_focus = false;
            out.ready_max_level = 0u;
        }
#endif
        return out;
    };

#ifndef ATTN_MUTANT_P0_LOSES_TO_P3_P6
    if (in.has_p0_damage_turn) {
        return commit(Priority::kP0DamageTurn, in.p0_pt, 2u, false, true);
    }
#endif
#ifdef ATTN_MUTANT_P4_BEATS_P1
    if (in.has_p4_push_corner) {
        const std::uint8_t rmax = (in.p4_ready_max <= 2u) ? in.p4_ready_max : 2u;
        return commit(Priority::kP4PushClearCorner, in.p4_pt, rmax, in.p4_pre_ads, true);
    }
#endif
    if (in.has_p1_ear) {
        return commit(Priority::kP1EarCue, in.p1_pt, 2u, in.p1_pre_ads, true);
    }
    if (in.has_p2_vantage) {
        return commit(Priority::kP2VantageSill, in.p2_pt, 2u, in.p2_pre_ads, true);
    }
    if (in.has_p3_tactical_hold) {
        return commit(Priority::kP3TacticalHold, in.p3_pt, 2u, in.p3_pre_ads, true);
    }
    if (in.has_p4_push_corner) {
        const std::uint8_t rmax = (in.p4_ready_max <= 2u) ? in.p4_ready_max : 2u;
        return commit(Priority::kP4PushClearCorner, in.p4_pt, rmax, in.p4_pre_ads, true);
    }
#ifdef ATTN_MUTANT_HORIZON_BEATS_PREAIM
    if (in.has_p7_horizon_scan) {
        return commit(Priority::kP7HorizonScan, in.p7_pt, 0u, false, true);
    }
#endif
    const bool belief_ok = in.has_p5_belief && (in.p5_belief_prob >= kBeliefPreaimMinProb);
    if (belief_ok || in.has_p5_quiet) {
        const Vec3f& pt = belief_ok ? in.p5_belief_pt : in.p5_quiet_pt;
#ifdef ATTN_MUTANT_P5_FULL_READY_HIPFIRE
        const std::uint8_t rmax = 2u;
#else
        const std::uint8_t rmax = (in.ads_frac >= kBeliefFullReadyAdsFrac) ? 2u : 1u;
#endif
#ifdef ATTN_MUTANT_P5_NO_SOFT_OVERRIDE
        return commit(Priority::kP5BeliefOrQuietPreaim, pt, rmax, in.p5_want_pre_ads, false);
#else
        return commit(Priority::kP5BeliefOrQuietPreaim, pt, rmax, in.p5_want_pre_ads, true);
#endif
    }
    if (in.has_p6_brain_transit) {
#ifdef ATTN_MUTANT_P6_GRANTS_ALERT
        const std::uint8_t p6_rmax = 1u;
#else
        const std::uint8_t p6_rmax = in.p6_transit_no_ready ? 0u : 1u;
#endif
        return commit(Priority::kP6BrainTransitLook, in.p6_pt, p6_rmax, false, false);
    }
    if (in.has_p7_horizon_scan) {
#ifdef ATTN_MUTANT_HORIZON_GRANTS_READY
        return commit(Priority::kP7HorizonScan, in.p7_pt, 1u, false, true);
#else
        return commit(Priority::kP7HorizonScan, in.p7_pt, 0u, false, true);
#endif
    }
    return out;
}

}  // namespace botattn
