#pragma once
// botnav_under_fire.hpp -- Pure engine-free C++20 situational under-fire reaction engine.
// Zero Windows/game headers, zero heap allocations, pure LF, MSVC /W4 /WX clean.
//
// Evaluates real gunfire bullet hits (!ReloadCover active) using strictly honest intel
// (admitted target range or heard gunfire/footstep range, never unadmitted att_pos) and
// normalized health fraction (hp_frac = health / max(1, max_health), Hardcore 30/30 safe)
// to choose between:
//   - kNone             : hard exemptions, out-of-range secondary swap, point-blank (<240 u), or off
//   - kFight            : fair winnable front duel (<=55 deg, in-range, healthy, single threat)
//   - kCompromisedFlush : flank/rear hit (>=65 deg) on hold, Hardcore critical hold, or cover hit >150 ms
//   - kRhythmDuck       : moderate front tag (0.45..0.65 hp_frac) on sill/hold -> 1.0-1.5 s tuck
//   - kRegenHide        : critical front hit (<=0.40 hp_frac or >=0.45 dmg_frac) in Core -> 5.0-5.5 s regen hide
//   - kDuckToCover      : near cover <=100 u on front/side hit (|angle| <= 80 deg) -> return-fire tuck
//   - kSprintToCover    : cover 100..eff_reach OR rear/unseen ambush OR outranged -> Tier-2 hard look + sprint
//   - kEvadeToRetreat   : open ground -> committed 750-1000 ms floor-verified diagonal sprint-weave
//                         (or dual-ray open prone strictly for stationary >=1100 u sniper/LMG)

#include "hal/game_traits.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace botuf {

constexpr std::size_t   kMaxClients            = static_cast<std::size_t>(botnav::hal::GameTraits::kMaxClients);
constexpr std::size_t   kMaxCoverCands         = 6u;
constexpr int           kMaxLosRaysPerDecision = 2;

constexpr std::uint32_t kFmFlagSprint = 0x01u;
constexpr std::uint32_t kFmFlagCrouch = 0x02u;
constexpr std::uint32_t kFmFlagProne  = 0x04u;
constexpr std::uint32_t kFmFlagCombat = 0x08u;

constexpr std::int32_t  kHitWindowMs           = 1200;
constexpr std::int32_t  kMinCommitMs           = 650;
constexpr std::int32_t  kMaxSprintCommitMs     = 1800;
constexpr std::int32_t  kMaxEvadeCommitMs      = 2200;
constexpr std::int32_t  kWeaveTackMinMs        = 750;
constexpr std::int32_t  kWeaveTackSpanMs       = 251;   // [750..1000] ms
constexpr std::int32_t  kAntiYoYoCdMs          = 3500;
constexpr std::int32_t  kCompromisedDelayMs    = 150;
constexpr std::int32_t  kRhythmDuckMinMs       = 1000;
constexpr std::int32_t  kRhythmDuckSpanMs      = 501;   // [1000..1500] ms
constexpr std::int32_t  kRegenHideMinMs        = 5000;
constexpr std::int32_t  kRegenHideSpanMs       = 501;   // [5000..5500] ms
constexpr std::int32_t  kArriveSettleMinMs     = 800;
constexpr std::int32_t  kArriveSettleSpanMs    = 701;   // [800..1500] ms
constexpr std::int32_t  kOpenProneMinMs        = 1100;
constexpr std::int32_t  kOpenProneSpanMs       = 501;   // [1100..1600] ms

constexpr float         kPointBlankDistU       = 240.0f;
constexpr float         kCloseAbortDistU       = 220.0f;
constexpr float         kCloseAudioDistU       = 280.0f;
constexpr float         kUnknownMidFarDistU    = 550.0f;
constexpr float         kFrontFairAngleDeg     = 55.0f;
constexpr float         kHoldFlankAngleDeg     = 65.0f;
constexpr float         kSideDuckMaxAngleDeg   = 80.0f;
constexpr float         kDuckCoverMaxDistU     = 100.0f;
constexpr float         kReachBlitzU           = 150.0f;
constexpr float         kReachBalancedU        = 240.0f;
constexpr float         kReachTacticalU        = 300.0f;
constexpr float         kMinCandDistU          = 18.0f;
constexpr float         kMaxCandDzU            = 36.0f;
constexpr float         kMaxFloorZDeltaU       = 24.0f;
constexpr float         kMaxCoverTowardDot     = 0.25f;
constexpr float         kForwardCrossingDot    = 0.42261826f;  // cos(65 deg)
constexpr float         kTurnaroundCritDistU   = 140.0f;
constexpr float         kArriveCoverDistU      = 24.0f;
constexpr float         kOpenProneMinDistU     = 1100.0f;
constexpr float         kOpenProneRayDistU     = 48.0f;
constexpr float         kWeaveStepU            = 240.0f;
constexpr float         kWeaveAdvanceDistU     = 32.0f;
constexpr float         kPi                    = 3.14159265358979323846f;
constexpr float         kDegToRad              = kPi / 180.0f;
constexpr float         kRadToDeg              = 180.0f / kPi;

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct CoverCand {
    Vec3f pos{};
    bool  from_btc1_occluded = false;  // .btc1 LowCoverSpot with cover_mask_8 matching threat sector
    bool  needs_los_check    = false;  // zone cover_pos or route next_corner_pt requiring !los_clear
};

enum class Mode : std::uint8_t {
    kNone             = 0u,
    kFight            = 1u,
    kCompromisedFlush = 2u,
    kRhythmDuck       = 3u,
    kRegenHide        = 4u,
    kDuckToCover      = 5u,
    kSprintToCover    = 6u,
    kEvadeToRetreat   = 7u,
};

inline bool is_gunfire_bullet_mod(const char* mod) noexcept {
    if (!mod || mod[0] == '\0') return false;
    return std::strcmp(mod, "MOD_PISTOL_BULLET") == 0 ||
           std::strcmp(mod, "MOD_RIFLE_BULLET") == 0 ||
           std::strcmp(mod, "MOD_HEAD_SHOT") == 0 ||
           std::strcmp(mod, "MOD_SHOTGUN") == 0;
}

inline bool is_finite3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float dist2d(const Vec3f& a, const Vec3f& b) noexcept {
    return std::hypot(b.x - a.x, b.y - a.y);
}

inline float compute_hp_frac(std::int32_t health, std::int32_t max_health) noexcept {
#ifdef UF_MUTANT_HARDCORE_RAW_HP_40
    (void)max_health;
    return std::clamp(static_cast<float>(health) * 0.01f, 0.0f, 1.0f);
#else
    const float mh = static_cast<float>((max_health > 0) ? max_health : 100);
    return std::clamp(static_cast<float>(health) / mh, 0.0f, 1.0f);
#endif
}

inline float compute_dmg_frac(std::int32_t dmg, std::int32_t max_health) noexcept {
    const float mh = static_cast<float>((max_health > 0) ? max_health : 100);
    return std::clamp(static_cast<float>(dmg) / mh, 0.0f, 1.0f);
}

inline bool is_aggressive_role(std::uint8_t arch) noexcept {
    // Rusher(0), Knife Rambo(5), Sweat(6), Streamer(11), Pointman(15)
    switch (arch) {
        case 0u: case 5u: case 6u: case 11u: case 15u: return true;
        default: return false;
    }
}

inline bool is_anchor_role(std::uint8_t arch, bool is_sniper_or_lmg) noexcept {
    if (is_sniper_or_lmg) return true;
    // Camper(1), Sniper(2), Coward(9), Lurker(14), Heavy(16), Marksman(17), Corner Rat(18)
    switch (arch) {
        case 1u: case 2u: case 9u: case 14u: case 16u: case 17u: case 18u: return true;
        default: return false;
    }
}

inline float angle_diff_deg(float a_deg, float b_deg) noexcept {
    float d = std::fmod(a_deg - b_deg + 180.0f, 360.0f);
    if (d < 0.0f) d += 360.0f;
    return std::fabs(d - 180.0f);
}

inline std::uint32_t mix_hash(std::uint32_t x) noexcept {
    x ^= x >> 16u;
    x *= 0x45d9f3bu;
    x ^= x >> 16u;
    return x;
}

struct HonestRange {
    bool  known = false;
    float dist_u = kUnknownMidFarDistU;
};

struct UnderFireIn {
    bool         enabled = false;                // bots_under_fire_tactics == 1
    std::int32_t now_ms = 0;
    int          bot_ent = 0;

    // Bot kinematics & health (normalized hp_frac -> Hardcore 30/30 == 1.00f)
    Vec3f        origin{};
    float        view_yaw_deg = 0.0f;
    bool         on_ground = true;
    bool         standing = true;
    std::int32_t health = 100;
    std::int32_t max_health = 100;
    bool         is_hardcore = false;

    // Weapon & ammo (WaW Flamethrower passes flame_out.allow_fire ? 100 : 0)
    std::int32_t clip_ammo = 30;
    std::int32_t clip_size = 30;
    float        good_range_u = 800.0f;
    bool         is_sniper_or_lmg = false;
    bool         prone_use_allowed = false;      // bots_prone_use > 0 && WW2 stance choke allows prone

    // Role, Skill & Lobby Chemistry v2 (reuses shipped LobbyStyleMod fields, zero ABI change)
    std::uint8_t archetype_id = 13u;             // Rifleman default
    int          game_sense_0_100 = 50;
    int          habits_0_100 = 50;
    bool         is_unfair = false;
    std::int8_t  lobby_open_field_lean = 0;      // >0 Blitz, 0 Balanced, <0 Tactical/Fortress
    int          lobby_vantage_duck_hp_delta = 0;// scaled / 100.0f (-10..+12)

    // Real gunfire hit stamp (blurred -vDir; NEVER reads unadmitted att_pos!)
    std::int32_t last_bullet_hit_ms = -100000;
    std::int32_t last_bullet_dmg = 0;
    Vec3f        hit_from_dir{};                 // unit 2D XY vector toward shooter (-vDir)

    // Honest admitted target / ear intel
    bool         target_admitted = false;
    float        target_dist_u = 0.0f;
    Vec3f        target_pt{};
    int          visible_enemies = 0;
    bool         enemy_pushing_close_240u = false;
    bool         has_ear_cue = false;
    float        ear_cue_dist_u = 0.0f;
    bool         has_close_audio_280u = false;

    // Hard exemptions (dry melee Infected, Riot Shield front, Last Stand, Plant/Defuse,
    // Tank Gunner, WaW satchel/bazooka/dog, ReloadCover active, Hazard/Betty/Chest-Water)
    bool         exempt_hard = false;
    bool         pending_secondary_swap = false;      // is_swap_veto_active
    bool         has_longer_reach_secondary = false;  // Overkill / longer secondary swap pending

    // Hold, Objective & Route context
    bool         at_hold_spot = false;                // at_spot / #7 VantageSill / #8 TacticalHold
    bool         has_sill_cover = false;              // .btc1 sill or crouchable hold cover
    bool         near_complete_obj = false;           // progress >= 0.75 / finishing_close_obj / S&D < 15 s
    Vec3f        obj_center{};
    float        obj_radius_u = 96.0f;
    bool         has_route = false;
    Vec3f        route_dir{};                         // unit 2D XY current route direction
    bool         has_retreat_goal = false;
    Vec3f        retreat_goal_pt{};

    // Local cover candidate pool (<= 6 candidates; <= 2 los_clear rays spent per decision)
    std::array<CoverCand, kMaxCoverCands> cands{};
    std::size_t  cand_count = 0u;
};

struct UnderFireOut {
    bool          active = false;
    Mode          mode = Mode::kNone;
    bool          want_committed_escape_sprint = false;  // Shared contract: stance=0, sprint, bypass 6 sprint-killers
    bool          want_tier2_hard_look = false;          // Tier-2 kLookModeOverrideHard (look_mode=2)
    Vec3f         escape_look_pt{};
    bool          want_cover_peek_gaze = false;          // GazeArbiter #6 kUnderFireCoverPeek
    Vec3f         cover_peek_pt{};
    bool          want_step = false;
    Vec3f         step_to{};
    std::uint32_t fm_flags = 0u;
    bool          want_fm_off = false;
    bool          hold_crouch = false;
    bool          hold_prone = false;
    bool          allow_return_fire = true;
    bool          break_hold_spot = false;               // Clears VantageHoldState, AmbushProne, AmbushCrouch, fire_use
    bool          legit_stationary = false;              // Protects stationary hide/duck from WaW 2.2 s unstick
    bool          retreating_low_hp = false;             // Feeds SmokeTactics sctx.retreating_low_hp
    std::int32_t  hold_hide_ms = 0;                      // Recommended hide window for VantageHoldState
    int           los_rays_used = 0;
};

struct UnderFireState {
    Mode         mode = Mode::kNone;
    std::int32_t start_ms = -100000;
    std::int32_t min_until_ms = -100000;
    std::int32_t until_ms = -100000;
    std::int32_t arrived_ms = -100000;
    std::int32_t cooldown_until_ms = -100000;
    std::int32_t last_handled_hit_ms = -100000;
    std::int32_t weave_tack_until_ms = -100000;
    float        weave_dir_x = 0.0f;
    float        weave_dir_y = 0.0f;
    bool         has_threat_dir = false;
    float        threat_dir_x = 0.0f;
    float        threat_dir_y = 0.0f;
    bool         arrived_cover = false;
    bool         open_prone_active = false;
    Vec3f        step_to{};
    Vec3f        threat_eye{};
    std::int32_t regen_start_hp = 0;

    void reset() noexcept {
        mode = Mode::kNone;
        start_ms = -100000;
        min_until_ms = -100000;
        until_ms = -100000;
        arrived_ms = -100000;
        arrived_cover = false;
        open_prone_active = false;
        weave_tack_until_ms = -100000;
        weave_dir_x = 0.0f;
        weave_dir_y = 0.0f;
        has_threat_dir = false;
        threat_dir_x = 0.0f;
        threat_dir_y = 0.0f;
        step_to = Vec3f{};
        threat_eye = Vec3f{};
        regen_start_hp = 0;
    }
};

struct Counters {
    std::uint64_t evaluations = 0u;
    std::uint64_t fight_duels = 0u;
    std::uint64_t compromised_flushes = 0u;
    std::uint64_t rhythm_ducks = 0u;
    std::uint64_t regen_hides = 0u;
    std::uint64_t duck_to_covers = 0u;
    std::uint64_t sprint_to_covers = 0u;
    std::uint64_t evade_retreats = 0u;
    std::uint64_t open_prones = 0u;
    std::uint64_t los_rays_spent = 0u;
};

inline HonestRange resolve_honest_range(const UnderFireIn& in) noexcept {
    HonestRange r{};
    if (in.target_admitted && std::isfinite(in.target_dist_u) && in.target_dist_u > 1.0f) {
        r.known = true;
        r.dist_u = in.target_dist_u;
        return r;
    }
    if (in.has_ear_cue && std::isfinite(in.ear_cue_dist_u) && in.ear_cue_dist_u > 1.0f) {
        r.known = true;
        r.dist_u = in.ear_cue_dist_u;
        return r;
    }
    if (in.has_close_audio_280u) {
        r.known = true;
        r.dist_u = 220.0f;
        return r;
    }
    r.known = false;
    r.dist_u = kUnknownMidFarDistU;
    return r;
}

inline float effective_cover_reach_u(std::int8_t lobby_lean) noexcept {
    if (lobby_lean > 0) return kReachBlitzU;
    if (lobby_lean < 0) return kReachTacticalU;
    return kReachBalancedU;
}

inline float settle_duration_mult(std::int8_t lobby_lean) noexcept {
    if (lobby_lean > 0) return 0.75f;
    if (lobby_lean < 0) return 1.25f;
    return 1.0f;
}

// Compute eye-height Tier-2 look point strictly aligned with escape path (<= 25 deg from travel).
// Preserves stair dz when |step_to.z - origin.z| > 24 u, projects 250 u forward along fallback_dx/dy
// at eye_z whenever flat_dist(origin, step_to) < 16 u (preventing +85 deg shoe-stares), and clamps
// escape pitch strictly to [-22 deg up, +25 deg down].
inline Vec3f make_escape_look_pt(const Vec3f& origin, const Vec3f& step_to, const Vec3f& threat_eye,
                                 float fallback_dx = 0.0f, float fallback_dy = 0.0f,
                                 float eye_z = -1e9f) noexcept {
#ifdef UF_MUTANT_SPRINTS_LOOKING_BACKWARD
    (void)origin;
    (void)step_to;
    (void)fallback_dx;
    (void)fallback_dy;
    (void)eye_z;
    return threat_eye;
#else
    (void)threat_eye;
    const float eff_eye_z = (std::isfinite(eye_z) && eye_z > -1e8f) ? eye_z : (origin.z + 60.0f);
    const float dx = step_to.x - origin.x;
    const float dy = step_to.y - origin.y;
    const float d = std::hypot(dx, dy);
    if (d >= 16.0f && std::isfinite(d)) {
        const float fwd = (std::max)(d, 250.0f);
        const float raw_dz = step_to.z - origin.z;
        float target_dz = 0.0f;
        if (std::isfinite(raw_dz) && std::fabs(raw_dz) > 24.0f) {
            target_dz = (raw_dz / d) * fwd;
        }
        // Clamp escape pitch to [-22 deg up, +25 deg down] (CoD convention: +dz = up, -dz = down)
        const float max_up_dz = fwd * std::tan(22.0f * kDegToRad);
        const float max_down_dz = fwd * std::tan(25.0f * kDegToRad);
        target_dz = std::clamp(target_dz, -max_down_dz, max_up_dz);
        return Vec3f{origin.x + (dx / d) * fwd, origin.y + (dy / d) * fwd, eff_eye_z + target_dz};
    }
#ifdef UF_MUTANT_ESCAPE_SHOE_STARE
    (void)fallback_dx;
    (void)fallback_dy;
    (void)eff_eye_z;
    return Vec3f{step_to.x, step_to.y, origin.z + 56.0f};
#else
    const float fl = std::hypot(fallback_dx, fallback_dy);
    if (fl > 0.01f && std::isfinite(fl)) {
        return Vec3f{origin.x + (fallback_dx / fl) * 250.0f,
                     origin.y + (fallback_dy / fl) * 250.0f,
                     eff_eye_z};
    }
    return Vec3f{origin.x + 250.0f, origin.y, eff_eye_z};
#endif
#endif
}

template <class FloorFn, class JoinedFn, class LosClearFn>
inline UnderFireOut step_under_fire(UnderFireState& st,
                                    const UnderFireIn& in,
                                    FloorFn&& floor_at,
                                    JoinedFn&& joined,
                                    LosClearFn&& los_clear,
                                    Counters& cnt) noexcept {
    UnderFireOut out{};
    if (!in.enabled || !in.on_ground || !is_finite3(in.origin)) {
        st.reset();
        return out;
    }

    const float hp_frac = compute_hp_frac(in.health, in.max_health);
    const float dmg_frac = compute_dmg_frac(in.last_bullet_dmg, in.max_health);
    const HonestRange hr = resolve_honest_range(in);

    // Hard exemptions & active/outranged secondary swap protection immediately clear any active reaction.
    // Only exempt on has_longer_reach_secondary when outranged by an admitted target (> 1.10x good_range_u),
    // so shotgun+pistol & Overkill bots still react when shot from behind/unseen or in-range at low HP.
    const bool swap_exempt =
#ifdef UF_MUTANT_BLOCKS_SECONDARY_SWAP
        false;
#else
        in.pending_secondary_swap ||
        (in.has_longer_reach_secondary && in.target_admitted && hr.known && hr.dist_u > in.good_range_u * 1.10f);
#endif
    if (in.exempt_hard || swap_exempt) {
        st.reset();
        return out;
    }

    // Compute unit 2D vector toward shooter from honest hit_from_dir.
    // During an active escape, prefer the persisted shooter direction over an unrelated forward
    // target_pt spotted while sprinting away — only overwrite st.threat_dir on a fresh hit_from_dir.
    float sx = in.hit_from_dir.x;
    float sy = in.hit_from_dir.y;
    const float hit_dir_len = std::hypot(sx, sy);
    float slen = hit_dir_len;
    if (slen <= 0.05f && st.mode != Mode::kNone && st.has_threat_dir) {
        sx = st.threat_dir_x;
        sy = st.threat_dir_y;
        slen = 1.0f;
    } else if (slen <= 0.05f && in.target_admitted && is_finite3(in.target_pt)) {
        sx = in.target_pt.x - in.origin.x;
        sy = in.target_pt.y - in.origin.y;
        slen = std::hypot(sx, sy);
    }
    const bool has_dir = (slen > 0.05f && std::isfinite(slen));
    if (has_dir) {
        sx /= slen;
        sy /= slen;
        if (st.mode != Mode::kNone && hit_dir_len > 0.05f && std::isfinite(hit_dir_len)) {
            st.has_threat_dir = true;
            st.threat_dir_x = sx;
            st.threat_dir_y = sy;
        }
    }
    auto latch_threat_dir = [&]() noexcept {
        if (has_dir) {
            st.has_threat_dir = true;
            st.threat_dir_x = sx;
            st.threat_dir_y = sy;
        }
    };
    bool target_matches_dir = false;
    if (in.target_admitted && is_finite3(in.target_pt)) {
        if (!has_dir) {
            target_matches_dir = true;
        } else {
            const float tdx = in.target_pt.x - in.origin.x;
            const float tdy = in.target_pt.y - in.origin.y;
            const float td = std::hypot(tdx, tdy);
            if (td > 1.0f && std::isfinite(td) && ((tdx / td) * sx + (tdy / td) * sy) >= 0.7f) {
                target_matches_dir = true;
            }
        }
    }
    const float non_target_dist_u =
        (in.has_ear_cue && std::isfinite(in.ear_cue_dist_u) && in.ear_cue_dist_u > 1.0f)
            ? in.ear_cue_dist_u
            : (in.has_close_audio_280u ? 220.0f : kUnknownMidFarDistU);
    const Vec3f threat_eye = target_matches_dir
        ? Vec3f{in.target_pt.x, in.target_pt.y, in.target_pt.z + 52.0f}
        : (has_dir ? Vec3f{in.origin.x + sx * non_target_dist_u, in.origin.y + sy * non_target_dist_u, in.origin.z + 52.0f}
                   : Vec3f{in.origin.x + 350.0f, in.origin.y, in.origin.z + 52.0f});

    // Helper: pick best verified local cover candidate (<= 2 los_clear rays, standing_floor_at + areas_joined)
    int los_rays = 0;
    auto pick_local_cover = [&](float max_reach_u, bool allow_turnaround, bool restrict_to_obj,
                                Vec3f& best_pos, float& best_dist_u) noexcept -> bool {
        if (!has_dir) return false;
        const std::size_t n = (std::min)(in.cand_count, kMaxCoverCands);
        const float rlen = in.has_route ? std::hypot(in.route_dir.x, in.route_dir.y) : 0.0f;
        const bool valid_route = in.has_route && rlen > 0.05f && std::isfinite(rlen);
        const float rdx = valid_route ? (in.route_dir.x / rlen) : 0.0f;
        const float rdy = valid_route ? (in.route_dir.y / rlen) : 0.0f;

        float best_score = 1e9f;
        bool found = false;
        for (std::size_t i = 0u; i < n; ++i) {
            const CoverCand& c = in.cands[i];
            if (!is_finite3(c.pos)) continue;
            const float d = dist2d(in.origin, c.pos);
            if (d < kMinCandDistU || d > max_reach_u) continue;
            if (std::fabs(c.pos.z - in.origin.z) > kMaxCandDzU) continue;

            if (restrict_to_obj) {
                const float obj_r = (std::max)(in.obj_radius_u, 48.0f);
                if (dist2d(c.pos, in.obj_center) > obj_r) continue;
            }

            const float ux = (c.pos.x - in.origin.x) / d;
            const float uy = (c.pos.y - in.origin.y) / d;
            const float dot_sh = ux * sx + uy * sy;
#ifndef UF_MUTANT_STEPS_TOWARD_SHOOTER
            if (dot_sh > kMaxCoverTowardDot) continue;
#else
            (void)dot_sh;
#endif
            float route_bonus = 0.0f;
            if (valid_route) {
                const float dot_rt = ux * rdx + uy * rdy;
                if (dot_rt >= kForwardCrossingDot) {
                    route_bonus = -45.0f;  // strongly prefer finishing forward/diagonal lane crossing!
                } else if (dot_rt < -0.25f && !allow_turnaround) {
                    continue;              // forbid unforced 180-deg turnaround!
                }
            }

            Vec3f floor_pt{};
            if (!floor_at(c.pos, floor_pt)) continue;
            if (std::fabs(floor_pt.z - in.origin.z) > kMaxFloorZDeltaU) continue;
            if (!joined(in.origin, floor_pt)) continue;

            bool occluded = c.from_btc1_occluded;
            if (!occluded && c.needs_los_check) {
                if (los_rays >= kMaxLosRaysPerDecision) continue;
                ++los_rays;
                ++cnt.los_rays_spent;
                const Vec3f cand_eye{floor_pt.x, floor_pt.y, floor_pt.z + 44.0f};
                occluded = !los_clear(threat_eye, cand_eye);
            }
            if (!occluded) continue;

            const float sc = d + route_bonus + (c.from_btc1_occluded ? -20.0f : 0.0f);
            if (sc < best_score) {
                best_score = sc;
                best_pos = floor_pt;
                best_dist_u = d;
                found = true;
            }
        }
        return found;
    };

    // Helper: pick floor-verified diagonal weave tack (20..30 deg off away/retreat vector)
    auto pick_weave_tack = [&](std::uint32_t h, Vec3f& tack_pos, float& out_dx, float& out_dy) noexcept -> bool {
        float base_x = has_dir ? -sx : -std::cos(in.view_yaw_deg * kDegToRad);
        float base_y = has_dir ? -sy : -std::sin(in.view_yaw_deg * kDegToRad);
        if (in.has_retreat_goal && is_finite3(in.retreat_goal_pt)) {
            const float rx = in.retreat_goal_pt.x - in.origin.x;
            const float ry = in.retreat_goal_pt.y - in.origin.y;
            const float rl = std::hypot(rx, ry);
            if (rl > 24.0f) {
                const float rux = rx / rl;
                const float ruy = ry / rl;
                if (!has_dir || (rux * sx + ruy * sy) <= kMaxCoverTowardDot) {
                    base_x = rux;
                    base_y = ruy;
                }
            }
        }
        const float first_sign = ((h & 0x1u) != 0u) ? 1.0f : -1.0f;
        const float angle_deg = 20.0f + static_cast<float>((h >> 4u) % 11u);  // [20..30] deg
        const float signs[3] = {first_sign, -first_sign, 0.0f};
        for (float sgn : signs) {
            const float rad = (sgn * angle_deg) * kDegToRad;
            const float cs = std::cos(rad);
            const float sn = std::sin(rad);
            const float dx = base_x * cs - base_y * sn;
            const float dy = base_x * sn + base_y * cs;
            if (has_dir && (dx * sx + dy * sy) > kMaxCoverTowardDot) continue;
            Vec3f cand{in.origin.x + dx * kWeaveStepU, in.origin.y + dy * kWeaveStepU, in.origin.z};
            Vec3f fl{};
            if (!floor_at(cand, fl)) continue;
            if (std::fabs(fl.z - in.origin.z) > kMaxFloorZDeltaU) continue;
            if (!joined(in.origin, fl)) continue;
            tack_pos = fl;
            out_dx = dx;
            out_dy = dy;
            return true;
        }
        return false;
    };

    const float eff_reach_u = effective_cover_reach_u(in.lobby_open_field_lean);
    const float settle_mult = settle_duration_mult(in.lobby_open_field_lean);
    const std::uint32_t h_now = mix_hash(
        (static_cast<std::uint32_t>(in.bot_ent + 19) * 2654435761u) ^
        (static_cast<std::uint32_t>(in.last_bullet_hit_ms) * 2246822519u) ^
        static_cast<std::uint32_t>(in.now_ms));

    // Helper: unified compromised-cover / compromised-hold flush (local backup cover -> sprint-weave -> turn & fight)
    auto emit_compromised_flush = [&](bool allow_weave_fallback) noexcept -> UnderFireOut {
        UnderFireOut fo{};
        ++cnt.compromised_flushes;
        fo.active = true;
        fo.mode = Mode::kCompromisedFlush;
        fo.break_hold_spot = true;
        fo.retreating_low_hp = true;
        Vec3f flush_pt{};
        float flush_d = 0.0f;
        if (pick_local_cover(eff_reach_u, true, in.near_complete_obj, flush_pt, flush_d)) {
            st.mode = Mode::kCompromisedFlush;
            latch_threat_dir();
            st.start_ms = in.now_ms;
            st.min_until_ms = in.now_ms + kMinCommitMs;
            st.until_ms = in.now_ms + kMaxSprintCommitMs;
            st.step_to = flush_pt;
            st.threat_eye = threat_eye;
            fo.want_step = true;
            fo.step_to = flush_pt;
            fo.want_committed_escape_sprint = (flush_d > kDuckCoverMaxDistU);
            fo.want_tier2_hard_look = fo.want_committed_escape_sprint;
            fo.escape_look_pt = make_escape_look_pt(in.origin, flush_pt, threat_eye);
            fo.fm_flags = fo.want_committed_escape_sprint ? kFmFlagSprint : kFmFlagCrouch;
            fo.allow_return_fire = !fo.want_committed_escape_sprint;
        } else {
            Vec3f weave_pt{};
            float wdx = 0.0f, wdy = 0.0f;
            if (allow_weave_fallback && !in.near_complete_obj && pick_weave_tack(h_now, weave_pt, wdx, wdy)) {
                st.mode = Mode::kEvadeToRetreat;
                latch_threat_dir();
                st.open_prone_active = false;
                st.start_ms = in.now_ms;
                st.min_until_ms = in.now_ms + kMinCommitMs;
                st.until_ms = in.now_ms + kMaxEvadeCommitMs;
                st.weave_tack_until_ms =
                    in.now_ms + kWeaveTackMinMs + static_cast<std::int32_t>((h_now >> 8u) % kWeaveTackSpanMs);
                st.weave_dir_x = wdx;
                st.weave_dir_y = wdy;
                st.step_to = weave_pt;
                st.threat_eye = threat_eye;
                fo.mode = Mode::kEvadeToRetreat;
                fo.want_step = true;
                fo.step_to = weave_pt;
                fo.want_committed_escape_sprint = true;
                fo.want_tier2_hard_look = true;
                fo.escape_look_pt = make_escape_look_pt(in.origin, weave_pt, threat_eye);
                fo.fm_flags = kFmFlagSprint;
                fo.allow_return_fire = false;
            } else {
                fo.allow_return_fire = true;
            }
        }
        fo.los_rays_used = los_rays;
        return fo;
    };

    // ---- 1. Continue / update an active episode ----
    if (st.mode != Mode::kNone && st.mode != Mode::kFight) {
        // Clock backwards or expired -> finish episode cleanly and arm anti-yo-yo cooldown.
        if (in.now_ms < st.start_ms || in.now_ms >= st.until_ms) {
            st.cooldown_until_ms = in.now_ms + kAntiYoYoCdMs;
            st.reset();
        } else if (in.enemy_pushing_close_240u) {
            // Instant abort to kFight if enemy pushes inside < 240 u!
            st.cooldown_until_ms = in.now_ms + kAntiYoYoCdMs;
            st.reset();
            out.active = false;
            out.mode = Mode::kFight;
            out.allow_return_fire = true;
            out.los_rays_used = los_rays;
            return out;
        } else if (st.mode == Mode::kEvadeToRetreat && st.open_prone_active && !in.prone_use_allowed) {
            // Prone became blocked mid-hold (e.g. Juggernaut kit / bNoProne weapon / foliage / dvar off):
            // cancel open-ground prone cleanly so we never freeze upright with want_fm_off!
            st.cooldown_until_ms = in.now_ms + kAntiYoYoCdMs;
            st.reset();
            out.active = false;
            out.mode = Mode::kFight;
            out.allow_return_fire = true;
            out.los_rays_used = los_rays;
            return out;
        } else if (st.mode == Mode::kRegenHide && in.health > st.regen_start_hp &&
                   (in.now_ms - st.start_ms) >= kRegenHideMinMs) {
            // Regen ticked up after 5.0 s -> ready to re-peek!
            st.cooldown_until_ms = in.now_ms + kAntiYoYoCdMs;
            st.reset();
        } else {
            // Check compromised cover: follow-up hit > 150 ms after arriving behind cover or starting sill hide!
            const bool can_be_compromised =
                st.arrived_cover || st.mode == Mode::kRhythmDuck || st.mode == Mode::kRegenHide;
            const std::int32_t comp_ref_ms = st.arrived_cover ? st.arrived_ms : st.start_ms;
#ifdef UF_MUTANT_IGNORES_COMPROMISED_COVER
            (void)can_be_compromised;
            (void)comp_ref_ms;
            const bool hit_compromised = false;
#else
            const bool hit_compromised =
                can_be_compromised &&
                (in.last_bullet_hit_ms > comp_ref_ms + kCompromisedDelayMs) &&
                (in.last_bullet_hit_ms > st.last_handled_hit_ms) &&
                (in.now_ms - in.last_bullet_hit_ms) <= kHitWindowMs;
#endif
            if (hit_compromised) {
                st.last_handled_hit_ms = in.last_bullet_hit_ms;
                st.reset();
                return emit_compromised_flush(/*allow_weave_fallback=*/true);
            }

            // Transition to arrived settle behind cover once within 24 u
            if ((st.mode == Mode::kDuckToCover || st.mode == Mode::kSprintToCover ||
                 st.mode == Mode::kCompromisedFlush) &&
                !st.arrived_cover && dist2d(in.origin, st.step_to) <= kArriveCoverDistU) {
                st.arrived_cover = true;
                st.arrived_ms = in.now_ms;
                const bool want_regen = !in.is_hardcore && hp_frac <= 0.40f;
                const std::int32_t settle_base = want_regen
                    ? (kRegenHideMinMs + static_cast<std::int32_t>(h_now % kRegenHideSpanMs))
                    : static_cast<std::int32_t>(
                          static_cast<float>(kArriveSettleMinMs + static_cast<std::int32_t>(h_now % kArriveSettleSpanMs)) *
                          settle_mult);
                st.until_ms = in.now_ms + settle_base;
                st.regen_start_hp = in.health;
            }

            // Open-ground evade: opportunistically transition to kSprintToCover if local cover enters reach,
            // and seamlessly extend/advance the weave waypoint before reaching it so sprinting never stalls!
            if (st.mode == Mode::kEvadeToRetreat && !st.open_prone_active) {
                bool grabbed_cover = false;
                if (in.now_ms >= st.min_until_ms) {
                    Vec3f cov_pt{};
                    float cov_d = 0.0f;
                    if (pick_local_cover(eff_reach_u, true, in.near_complete_obj, cov_pt, cov_d)) {
                        st.mode = Mode::kSprintToCover;
                        st.step_to = cov_pt;
                        st.threat_eye = threat_eye;
                        st.until_ms = (std::max)(st.until_ms, in.now_ms + kMinCommitMs);
                        grabbed_cover = true;
                    }
                }
                if (!grabbed_cover) {
                    const bool near_wp = dist2d(in.origin, st.step_to) <= kWeaveAdvanceDistU;
                    if (in.now_ms >= st.weave_tack_until_ms) {
                        // Commit next 750-1000 ms floor-verified diagonal tack
                        Vec3f next_pt{};
                        float ndx = 0.0f, ndy = 0.0f;
                        if (pick_weave_tack(h_now, next_pt, ndx, ndy)) {
                            st.step_to = next_pt;
                            st.weave_dir_x = ndx;
                            st.weave_dir_y = ndy;
                            st.weave_tack_until_ms =
                                in.now_ms + kWeaveTackMinMs + static_cast<std::int32_t>((h_now >> 8u) % kWeaveTackSpanMs);
                        }
                    } else if (near_wp) {
                        // Reached weave waypoint early before 750-1000 ms tack expires: extend along the
                        // SAME committed diagonal heading (zero zigzag vibration), or start next tack if floor ends.
                        bool extended = false;
                        const float wl = std::hypot(st.weave_dir_x, st.weave_dir_y);
                        if (wl > 0.1f && std::isfinite(wl)) {
                            const float wx = st.weave_dir_x / wl;
                            const float wy = st.weave_dir_y / wl;
                            const Vec3f cand{in.origin.x + wx * kWeaveStepU, in.origin.y + wy * kWeaveStepU, in.origin.z};
                            Vec3f fl{};
                            if (floor_at(cand, fl) && std::fabs(fl.z - in.origin.z) <= kMaxFloorZDeltaU &&
                                joined(in.origin, fl)) {
                                st.step_to = fl;
                                extended = true;
                            }
                        }
                        if (!extended) {
                            Vec3f next_pt{};
                            float ndx = 0.0f, ndy = 0.0f;
                            if (pick_weave_tack(h_now, next_pt, ndx, ndy)) {
                                st.step_to = next_pt;
                                st.weave_dir_x = ndx;
                                st.weave_dir_y = ndy;
                                st.weave_tack_until_ms =
                                    in.now_ms + kWeaveTackMinMs + static_cast<std::int32_t>((h_now >> 8u) % kWeaveTackSpanMs);
                            }
                        }
                    }
                }
            }

            // Emit active continuation output
            out.active = true;
            out.mode = st.mode;
            out.los_rays_used = los_rays;
            if (st.mode == Mode::kRhythmDuck || st.mode == Mode::kRegenHide) {
                out.want_fm_off = true;
                out.hold_crouch = true;
                out.allow_return_fire = false;
                out.legit_stationary = true;
                out.want_cover_peek_gaze = true;
                out.cover_peek_pt = st.threat_eye;
                out.hold_hide_ms = (std::max)(0, st.until_ms - in.now_ms);
                return out;
            }
            if (st.arrived_cover) {
                out.want_fm_off = true;
                out.hold_crouch = true;
                out.allow_return_fire = false;
                out.legit_stationary = true;
                out.want_cover_peek_gaze = true;
                out.cover_peek_pt = st.threat_eye;
                return out;
            }
            if (st.mode == Mode::kEvadeToRetreat && st.open_prone_active) {
                out.want_fm_off = true;
                out.hold_prone = true;
                out.allow_return_fire = true;
                out.legit_stationary = true;
                return out;
            }
            out.want_step = true;
            out.step_to = st.step_to;
            if (st.mode == Mode::kDuckToCover) {
                out.fm_flags = kFmFlagCrouch;
                out.allow_return_fire = true;
            } else {
                out.want_committed_escape_sprint = true;
                out.want_tier2_hard_look = true;
                const float v_dx = std::cos(in.view_yaw_deg * kDegToRad);
                const float v_dy = std::sin(in.view_yaw_deg * kDegToRad);
                const bool has_w = std::hypot(st.weave_dir_x, st.weave_dir_y) > 0.1f;
                out.escape_look_pt = make_escape_look_pt(in.origin, st.step_to, st.threat_eye,
                                                         has_w ? st.weave_dir_x : v_dx,
                                                         has_w ? st.weave_dir_y : v_dy,
                                                         in.origin.z + (in.standing ? 60.0f : 40.0f));
                out.fm_flags = kFmFlagSprint;
                out.allow_return_fire = false;
                out.retreating_low_hp = (st.mode == Mode::kEvadeToRetreat || st.mode == Mode::kCompromisedFlush || hp_frac <= 0.55f);
            }
            return out;
        }
    }

    // ---- 2. Evaluate fresh gunfire hit ----
    if (in.last_bullet_hit_ms <= 0 || in.now_ms < in.last_bullet_hit_ms ||
        (in.now_ms - in.last_bullet_hit_ms) > kHitWindowMs) {
        return out;
    }
    if (in.last_bullet_hit_ms <= st.last_handled_hit_ms) {
        return out;
    }
    if (!has_dir) return out;

    // Point-blank (< 240 u admitted or close audio): yield to FightLegs / immediate duel
    if (hr.known && hr.dist_u < kPointBlankDistU) {
        st.last_handled_hit_ms = in.last_bullet_hit_ms;
        out.mode = Mode::kNone;
        out.allow_return_fire = true;
        out.los_rays_used = los_rays;
        return out;
    }

    // Skill-band reaction beat & adoption (Unfair exempt from artificial slowdowns)
    if (!in.is_unfair) {
        const int skill_avg = (std::clamp(in.game_sense_0_100, 0, 100) + std::clamp(in.habits_0_100, 0, 100)) / 2;
        const std::int32_t beat_ms = (skill_avg < 35) ? 150 : ((skill_avg < 65) ? 80 : 0);
        if ((in.now_ms - in.last_bullet_hit_ms) < beat_ms) {
            return out;
        }
    }

    // Anti-yo-yo cooldown (bypassed when critically low <= 0.35f)
    if (in.now_ms < st.cooldown_until_ms && hp_frac > 0.35f) {
        st.last_handled_hit_ms = in.last_bullet_hit_ms;
        out.mode = Mode::kFight;
        out.allow_return_fire = true;
        out.los_rays_used = los_rays;
        return out;
    }

    ++cnt.evaluations;
    st.last_handled_hit_ms = in.last_bullet_hit_ms;

    const float hit_yaw_deg = std::atan2(sy, sx) * kRadToDeg;
    const float hit_angle_deg = angle_diff_deg(hit_yaw_deg, in.view_yaw_deg);
    const bool front_hit = (hit_angle_deg <= kFrontFairAngleDeg);
    const bool flank_hit = (hit_angle_deg >= kHoldFlankAngleDeg);
    const bool rear_hit = (hit_angle_deg >= kSideDuckMaxAngleDeg);

    const bool aggressive = is_aggressive_role(in.archetype_id);
    const bool anchor = is_anchor_role(in.archetype_id, in.is_sniper_or_lmg);
    const float lobby_hp_shift = static_cast<float>(in.lobby_vantage_duck_hp_delta) * 0.01f;
    const float base_disengage_hp = aggressive ? 0.35f : (anchor ? 0.55f : 0.45f);
    const float disengage_hp = std::clamp(base_disengage_hp + lobby_hp_shift, 0.25f, 0.72f);
    const float fight_hp_floor = std::clamp((aggressive ? 0.40f : (anchor ? 0.50f : 0.45f)) + lobby_hp_shift, 0.30f, 0.68f);

    const float good_r = (in.good_range_u > 50.0f) ? in.good_range_u : 800.0f;
    const bool in_weapon_range = hr.dist_u <= (1.30f * good_r);
    const bool low_clip = (in.clip_size > 0 && in.clip_ammo <= (std::max)(1, in.clip_size / 5)) ||
                          (in.clip_size <= 0 && in.clip_ammo <= 0);

    // ---- Outcome 1: Fair / Winnable Front Duel -> kFight ----
#ifdef UF_MUTANT_FLEES_FRONT_FAIR_DUEL
    (void)front_hit;
    (void)fight_hp_floor;
    (void)low_clip;
    const bool fair_duel = false;
#else
    const bool fair_duel =
        !in.at_hold_spot &&
        front_hit &&
        (in.target_admitted || (hr.known && hr.dist_u < 380.0f)) &&
        in_weapon_range &&
        (hp_frac > fight_hp_floor) &&
        (in.visible_enemies <= 1) &&
        !low_clip;
#endif
    if (fair_duel) {
        ++cnt.fight_duels;
        out.active = false;
        out.mode = Mode::kFight;
        out.allow_return_fire = true;
        out.los_rays_used = los_rays;
        return out;
    }

    // ---- Outcome 2: Hold / Window Under Fire (at_hold_spot / #7 / #8) ----
    if (in.at_hold_spot) {
        // 2a: Flank/rear hit (>= 65 deg) -> hold is COMPROMISED!
        // Flush to backup cover; if none in reach, sprint-weave when >= 320 u / unknown, or turn-and-juke if < 320 u.
        if (flank_hit) {
            return emit_compromised_flush(/*allow_weave_fallback=*/(!hr.known || hr.dist_u >= 320.0f));
        }
        // 2c: Front hit, critical HP (<= 0.40f) or heavy sniper chunk (>= 0.45f)
        if (hp_frac <= 0.40f || dmg_frac >= 0.45f) {
            const bool hc_no_regen =
#ifdef UF_MUTANT_IGNORES_HARDCORE_NO_REGEN
                false;
#else
                in.is_hardcore;
#endif
            if (hc_no_regen || !in.has_sill_cover) {
                // Hardcore has no passive regen, and coverless #8 holds cannot hide behind a sill -> flush/rotate!
                return emit_compromised_flush(/*allow_weave_fallback=*/true);
            }
            // Core: 5.0-5.5 s full-regen hide behind sill/cover
            const std::int32_t dur_ms = kRegenHideMinMs + static_cast<std::int32_t>(h_now % kRegenHideSpanMs);
            st.mode = Mode::kRegenHide;
            st.start_ms = in.now_ms;
            st.min_until_ms = in.now_ms + kMinCommitMs;
            st.until_ms = in.now_ms + dur_ms;
            st.threat_eye = threat_eye;
            st.regen_start_hp = in.health;
            ++cnt.regen_hides;
            out.active = true;
            out.mode = Mode::kRegenHide;
            out.want_fm_off = true;
            out.hold_crouch = true;
            out.allow_return_fire = false;
            out.legit_stationary = true;
            out.want_cover_peek_gaze = true;
            out.cover_peek_pt = threat_eye;
            out.hold_hide_ms = dur_ms;
            out.los_rays_used = los_rays;
            return out;
        }
        // 2b: Front hit, moderate tag (0.45..0.65 hp_frac shifted by lobby) -> 1.0-1.5 s rhythm-break tuck
        const float rhythm_hi = std::clamp(0.65f + lobby_hp_shift, 0.50f, 0.78f);
        if (in.has_sill_cover && hp_frac <= rhythm_hi) {
            const std::int32_t raw_dur = kRhythmDuckMinMs + static_cast<std::int32_t>(h_now % kRhythmDuckSpanMs);
            const std::int32_t dur_ms = static_cast<std::int32_t>(static_cast<float>(raw_dur) * settle_mult);
            st.mode = Mode::kRhythmDuck;
            st.start_ms = in.now_ms;
            st.min_until_ms = in.now_ms + kMinCommitMs;
            st.until_ms = in.now_ms + dur_ms;
            st.threat_eye = threat_eye;
            ++cnt.rhythm_ducks;
            out.active = true;
            out.mode = Mode::kRhythmDuck;
            out.want_fm_off = true;
            out.hold_crouch = true;
            out.allow_return_fire = false;
            out.legit_stationary = true;
            out.want_cover_peek_gaze = true;
            out.cover_peek_pt = threat_eye;
            out.hold_hide_ms = dur_ms;
            out.los_rays_used = los_rays;
            return out;
        }
        // Light front scratch (> 0.55..0.65 hp_frac): hold the sill and shoot back!
        ++cnt.fight_duels;
        out.active = false;
        out.mode = Mode::kFight;
        out.allow_return_fire = true;
        out.los_rays_used = los_rays;
        return out;
    }

    // ---- Near-complete objective protection (in-zone cover duck or kFight ONLY, never abandon point!) ----
    const bool restrict_obj =
#ifdef UF_MUTANT_ABANDONS_NEAR_COMPLETE_CAP
        false;
#else
        in.near_complete_obj;
#endif
    if (restrict_obj) {
        Vec3f inzone_pt{};
        float inzone_d = 0.0f;
        if (pick_local_cover(eff_reach_u, true, true, inzone_pt, inzone_d)) {
            st.mode = Mode::kDuckToCover;
            st.start_ms = in.now_ms;
            st.min_until_ms = in.now_ms + kMinCommitMs;
            st.until_ms = in.now_ms + kMaxSprintCommitMs;
            st.step_to = inzone_pt;
            st.threat_eye = threat_eye;
            ++cnt.duck_to_covers;
            out.active = true;
            out.mode = Mode::kDuckToCover;
            out.want_step = true;
            out.step_to = inzone_pt;
            out.fm_flags = kFmFlagCrouch;
            out.allow_return_fire = true;
            out.los_rays_used = los_rays;
            return out;
        }
        ++cnt.fight_duels;
        out.active = false;
        out.mode = Mode::kFight;
        out.allow_return_fire = true;
        out.los_rays_used = los_rays;
        return out;
    }

    // ---- Outcome 3: Near Hard Cover / Mid-Crossing (kDuckToCover vs kSprintToCover) ----
    const bool unseen_or_rear = !in.target_admitted || rear_hit;
    const bool severely_outranged = !in_weapon_range && !in.has_longer_reach_secondary;
    const bool allow_turnaround = unseen_or_rear || severely_outranged || (hp_frac <= 0.40f);
    Vec3f cov_pt{};
    float cov_d = 0.0f;
    const bool has_cover = pick_local_cover(eff_reach_u, allow_turnaround, false, cov_pt, cov_d);
    if (has_cover) {
        // Enforce 140 u turnaround cap when turnaround was permitted solely due to critical HP
        bool turnaround_ok = true;
        if (in.has_route && !unseen_or_rear && !severely_outranged && hp_frac <= 0.40f) {
            const float rl = std::hypot(in.route_dir.x, in.route_dir.y);
            if (rl > 0.05f && cov_d > kTurnaroundCritDistU) {
                const float dot_rt = ((cov_pt.x - in.origin.x) / cov_d) * (in.route_dir.x / rl) +
                                     ((cov_pt.y - in.origin.y) / cov_d) * (in.route_dir.y / rl);
                if (dot_rt < -0.25f) turnaround_ok = false;
            }
        }
        if (turnaround_ok) {
            // 3a: <= 100 u & front/side hit (|angle| <= 80 deg) & not outranged -> kDuckToCover (keep shooting!)
            if (cov_d <= kDuckCoverMaxDistU && !rear_hit && !severely_outranged) {
                st.mode = Mode::kDuckToCover;
                latch_threat_dir();
                st.start_ms = in.now_ms;
                st.min_until_ms = in.now_ms + kMinCommitMs;
                st.until_ms = in.now_ms + kMaxSprintCommitMs;
                st.step_to = cov_pt;
                st.threat_eye = threat_eye;
                ++cnt.duck_to_covers;
                out.active = true;
                out.mode = Mode::kDuckToCover;
                out.want_step = true;
                out.step_to = cov_pt;
                out.fm_flags = kFmFlagCrouch;
                out.allow_return_fire = true;
                out.los_rays_used = los_rays;
                return out;
            }
            // 3b: 100..eff_reach OR rear/unseen ambush OR outranged -> kSprintToCover (Tier-2 hard look!)
            st.mode = Mode::kSprintToCover;
            latch_threat_dir();
            st.start_ms = in.now_ms;
            st.min_until_ms = in.now_ms + kMinCommitMs;
            st.until_ms = in.now_ms + kMaxSprintCommitMs;
            st.step_to = cov_pt;
            st.threat_eye = threat_eye;
            ++cnt.sprint_to_covers;
            out.active = true;
            out.mode = Mode::kSprintToCover;
            out.want_step = true;
            out.step_to = cov_pt;
            out.want_committed_escape_sprint = true;
            out.want_tier2_hard_look = true;
            out.escape_look_pt = make_escape_look_pt(in.origin, cov_pt, threat_eye);
            out.fm_flags = kFmFlagSprint;
            out.allow_return_fire = false;
            out.retreating_low_hp = (hp_frac <= 0.55f);
            out.los_rays_used = los_rays;
            return out;
        }
    }

    // ---- Outcome 4: Caught in Open Ground (No local cover <= eff_reach_u) ----
    // Blitz prefers turn-and-strafe-fight on mid-range rear hits unless critically hurt or severely outranged.
    const bool want_open_evade =
        (hp_frac <= disengage_hp) ||
        severely_outranged ||
        (unseen_or_rear && hr.dist_u >= 350.0f && (in.lobby_open_field_lean <= 0 || hp_frac <= 0.55f));

    if (!want_open_evade) {
        ++cnt.fight_duels;
        out.active = false;
        out.mode = Mode::kFight;
        out.allow_return_fire = true;
        out.los_rays_used = los_rays;
        return out;
    }

    // Dual-ray open prone: strictly ONLY for stationary far >= 1,100 u sniper/LMG when prone_use_allowed!
    const bool eligible_open_prone =
#ifdef UF_MUTANT_FLOPS_PRONE_IN_STREET
        in.standing && in.prone_use_allowed;
#else
        in.is_sniper_or_lmg && in.prone_use_allowed && in.standing && !in.has_route &&
        (hr.dist_u >= kOpenProneMinDistU);
#endif
    if (eligible_open_prone) {
        const float yr = in.view_yaw_deg * kDegToRad;
        const Vec3f back_view{in.origin.x - std::cos(yr) * kOpenProneRayDistU,
                              in.origin.y - std::sin(yr) * kOpenProneRayDistU, in.origin.z};
        const Vec3f back_shot{in.origin.x - sx * kOpenProneRayDistU,
                              in.origin.y - sy * kOpenProneRayDistU, in.origin.z};
        Vec3f fl1{}, fl2{};
        const bool ray1_ok = floor_at(back_view, fl1) && std::fabs(fl1.z - in.origin.z) <= kMaxFloorZDeltaU &&
                             joined(in.origin, fl1);
        const bool ray2_ok = floor_at(back_shot, fl2) && std::fabs(fl2.z - in.origin.z) <= kMaxFloorZDeltaU &&
                             joined(in.origin, fl2);
        if (ray1_ok && ray2_ok) {
            const std::int32_t dur_ms = kOpenProneMinMs + static_cast<std::int32_t>(h_now % kOpenProneSpanMs);
            st.mode = Mode::kEvadeToRetreat;
            st.open_prone_active = true;
            st.start_ms = in.now_ms;
            st.min_until_ms = in.now_ms + kMinCommitMs;
            st.until_ms = in.now_ms + dur_ms;
            st.threat_eye = threat_eye;
            ++cnt.open_prones;
            out.active = true;
            out.mode = Mode::kEvadeToRetreat;
            out.want_fm_off = true;
            out.hold_prone = true;
            out.allow_return_fire = true;
            out.legit_stationary = true;
            out.los_rays_used = los_rays;
            return out;
        }
    }

    // Committed 750-1000 ms floor-verified diagonal sprint-weave toward retreat goal / away from -vDir
    Vec3f weave_pt{};
    float wdx = 0.0f, wdy = 0.0f;
    if (pick_weave_tack(h_now, weave_pt, wdx, wdy)) {
        st.mode = Mode::kEvadeToRetreat;
        latch_threat_dir();
        st.open_prone_active = false;
        st.start_ms = in.now_ms;
        st.min_until_ms = in.now_ms + kMinCommitMs;
        st.until_ms = in.now_ms + kMaxEvadeCommitMs;
        st.weave_tack_until_ms =
            in.now_ms + kWeaveTackMinMs + static_cast<std::int32_t>((h_now >> 8u) % kWeaveTackSpanMs);
        st.weave_dir_x = wdx;
        st.weave_dir_y = wdy;
        st.step_to = weave_pt;
        st.threat_eye = threat_eye;
        ++cnt.evade_retreats;
        out.active = true;
        out.mode = Mode::kEvadeToRetreat;
        out.want_step = true;
        out.step_to = weave_pt;
        out.want_committed_escape_sprint = true;
        out.want_tier2_hard_look = true;
        out.escape_look_pt = make_escape_look_pt(in.origin, weave_pt, threat_eye);
        out.fm_flags = kFmFlagSprint;
        out.allow_return_fire = false;
        out.retreating_low_hp = true;
        out.los_rays_used = los_rays;
        return out;
    }

    // Completely boxed in (no valid floor weave) -> turn & fight!
    ++cnt.fight_duels;
    out.active = false;
    out.mode = Mode::kFight;
    out.allow_return_fire = true;
    out.los_rays_used = los_rays;
    return out;
}

class Table {
public:
    void clear_all() noexcept {
        for (auto& s : slots_) s = UnderFireState{};
    }

    void clear_bot(int bot) noexcept {
        if (bot < 0 || bot >= static_cast<int>(kMaxClients)) return;
        slots_[static_cast<std::size_t>(bot)] = UnderFireState{};
    }

    const UnderFireState& state_of(int bot) const noexcept {
        static const UnderFireState kEmpty{};
        if (bot < 0 || bot >= static_cast<int>(kMaxClients)) return kEmpty;
        return slots_[static_cast<std::size_t>(bot)];
    }

    template <class FloorFn, class JoinedFn, class LosClearFn>
    UnderFireOut step(int bot,
                      const UnderFireIn& in,
                      FloorFn&& floor_at,
                      JoinedFn&& joined,
                      LosClearFn&& los_clear,
                      Counters& cnt) noexcept {
        if (bot < 0 || bot >= static_cast<int>(kMaxClients)) return UnderFireOut{};
        return step_under_fire(slots_[static_cast<std::size_t>(bot)], in, floor_at, joined, los_clear, cnt);
    }

private:
    std::array<UnderFireState, kMaxClients> slots_{};
};

}  // namespace botuf
