#pragma once
#include "hal/game_traits.hpp"
// botnav_quiet_approach.hpp -- Pure engine-free C++20 Quiet Corner Approaches
// (gated behind bots_quiet_approach).
//
// Zero Windows, IW5 engine, or BeliefEngine headers. Designed to be applied AFTER
// botarrive::walk_stance() in botnav_body_glue.inl so bots_arrival_crouch never erases
// quiet-approach crouch or doorway stand-up.
//
// Design summary:
//   - Measures d_door along the corridor path to the entry doorway of the target zone
//     (NEVER 3D straight-line through floors, NEVER deep inside target room center).
//   - Respawn modes: Sprint-Drop (pace 1->2) in (150..420 u] + Stand-Up ADS-Pie in (40..150 u].
//     Exception: Corner Rat(18) / Lurker(14) without Dead Silence may crouch <= 2.5 s in (150..420 u]
//     ONLY while gunfire actively masks the transition.
//   - Search & Destroy: Dead Silence bots stay upright & drop sprint (1->2); non-DS bots
//     crouch-walk <= 2.5 s in (150..420 u], then stand up for ADS-Pie in (40..150 u].
//   - Instant cancel on sight, damage, unsilenced fire, or traversal link.

#include "botnav_archetype_style.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botquiet {

constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;

// Doorway distance bands along corridor path (u).
constexpr float kDoorOuterU = 420.0f;
constexpr float kDoorSliceU = 150.0f;
constexpr float kDoorInnerU = 40.0f;
constexpr float kNoDoorDist = -1.0f;

// Timers & thresholds.
constexpr std::int32_t kMaxCrouchMs        = 2500;
constexpr float kLoudMateDistU             = 350.0f;
constexpr float kSdPostPlantUrgentSec      = 18.0f;
constexpr float kSdAttackerMinClockSec     = 30.0f;
constexpr float kBelievedEnemyThresh       = 0.35f;
constexpr std::int32_t kRecentCueMaxAgeMs  = 10000;
constexpr float kDoorMatchHorizTolU        = 96.0f;
constexpr float kDoorMatchVertTolU         = 64.0f;

// Stance encoding matching botnav_body_glue.inl / botnav_corridor.hpp (0=stand, 1=crouch, 2=prone).
constexpr int kStanceStand  = 0;
constexpr int kStanceCrouch = 1;

// Archetype ids (matches botbrain::ArchetypeId).
constexpr std::uint8_t kArchTeamplayer = 8u;
constexpr std::uint8_t kArchCoward     = 9u;
constexpr std::uint8_t kArchRifleman   = 13u;
constexpr std::uint8_t kArchLurker     = 14u;
constexpr std::uint8_t kArchCornerRat  = 18u;

inline bool is_stealth_archetype(std::uint8_t arch) noexcept {
    return arch == kArchCoward || arch == kArchLurker || arch == kArchCornerRat;
}

inline bool is_masked_crouch_archetype(std::uint8_t arch) noexcept {
    return arch == kArchLurker || arch == kArchCornerRat;
}

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline float dist_2d(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

inline float dist_3d(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Compute corridor-path distance from origin to the target zone's entry doorway (door_pos).
// Rejects floor mismatches (|dz| > 64 u) and doorways not along the corridor (returns kNoDoorDist).
inline float compute_corridor_door_dist(const V3& origin,
                                        const V3* waypoints,
                                        std::size_t wp_count,
                                        const V3& door_pos) noexcept {
    if (!finite(origin) || !finite(door_pos) || !waypoints || wp_count == 0u) return kNoDoorDist;
#ifdef QUIET_MUTANT_USE_3D_STRAIGHT_DIST
    return dist_3d(origin, door_pos);
#else
    float best_dist = kNoDoorDist;
    float best_match_err = 1e30f;
    float accum = 0.0f;
    V3 prev = origin;
    for (std::size_t i = 0u; i < wp_count; ++i) {
        const V3& wp = waypoints[i];
        if (!finite(wp)) return kNoDoorDist;
        const float seg_len = dist_3d(prev, wp);
        // Check closest point on segment [prev, wp] to door_pos.
        const float dx = wp.x - prev.x;
        const float dy = wp.y - prev.y;
        const float dz = wp.z - prev.z;
        const float seg_sq = dx * dx + dy * dy + dz * dz;
        float t = 0.0f;
        if (seg_sq > 1e-6f) {
            t = ((door_pos.x - prev.x) * dx + (door_pos.y - prev.y) * dy + (door_pos.z - prev.z) * dz) / seg_sq;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
        }
        const V3 proj{prev.x + dx * t, prev.y + dy * t, prev.z + dz * t};
        const float h_err = dist_2d(proj, door_pos);
        const float z_err = std::fabs(proj.z - door_pos.z);
        if (h_err <= kDoorMatchHorizTolU && z_err <= kDoorMatchVertTolU && h_err < best_match_err) {
            best_match_err = h_err;
            best_dist = accum + seg_len * t;
        }
        accum += seg_len;
        prev = wp;
    }
    return best_dist;
#endif
}

struct TeammateSnap {
    bool alive = false;
    bool sprinting = false;
    bool has_dead_silence = false;
    V3 origin{};
};

// Check whether any loud (non-Dead-Silence) teammate is sprinting within 350 u.
inline bool has_loud_sprinting_teammate(const V3& my_origin,
                                        const TeammateSnap* mates,
                                        std::size_t n_mates) noexcept {
#ifdef QUIET_MUTANT_IGNORE_LOUD_TEAMMATE
    (void)my_origin;
    (void)mates;
    (void)n_mates;
    return false;
#else
    if (!finite(my_origin) || !mates || n_mates == 0u) return false;
    const float r2 = kLoudMateDistU * kLoudMateDistU;
    for (std::size_t i = 0u; i < n_mates; ++i) {
        const TeammateSnap& m = mates[i];
        if (!m.alive || !m.sprinting || m.has_dead_silence || !finite(m.origin)) continue;
        const float dx = m.origin.x - my_origin.x;
        const float dy = m.origin.y - my_origin.y;
        const float dz = m.origin.z - my_origin.z;
        if (dx * dx + dy * dy + dz * dz <= r2) return true;
    }
    return false;
#endif
}

enum class Phase : std::uint8_t {
    kNone         = 0u,
    kApproach     = 1u,  // 150 < d_door <= 420 u: sprint-drop (or <=2.5 s crouch in S&D / masked Lurker)
    kDoorwaySlice = 2u,  // 40 < d_door <= 150 u: stand up + ADS-pie (pace 2)
};

enum class StanceAction : std::uint8_t {
    kKeep   = 0u,
    kStand  = 1u,
    kCrouch = 2u,
};

// Stance ordering: apply AFTER botarrive::walk_stance() so bots_arrival_crouch never erases it!
inline int apply_after_walk_stance(int arrival_walk_stance, StanceAction action) noexcept {
#ifdef QUIET_MUTANT_WALK_STANCE_ERASES_QUIET
    (void)action;
    return arrival_walk_stance;
#else
    if (action == StanceAction::kCrouch) return kStanceCrouch;
    if (action == StanceAction::kStand) return kStanceStand;
    return arrival_walk_stance;
#endif
}

// Pace rewrite: drop sprint (1 -> 2), never modify walk (0) or careful (2).
inline int apply_pace(int pace_pref, bool drop_sprint) noexcept {
    if (!drop_sprint) return pace_pref;
    return (pace_pref == 1) ? 2 : pace_pref;
}

struct StepIn {
    bool enabled = false;                   // bots_quiet_approach == 1 (OFF by default)
    bool alive = false;
    bool is_sd = false;                     // Search & Destroy mode
    bool is_flanker = false;                // bots_attack_roles flanker
    std::uint8_t archetype = 13u;           // botbrain::ArchetypeId
    bool has_dead_silence = false;
    bool weapon_allows_ads = true;          // false for shotguns/akimbo/hipfire-only
    bool gunfire_masking = false;           // nearby gunfire/explosion masking active
    float d_door = kNoDoorDist;             // corridor path distance to entry doorway of target zone

    // Threat / enemy belief on target zone
    float target_zone_expected_enemies = 0.0f;
    std::int32_t recent_local_cue_age_ms = 1000000;

    // S&D role & timers
    bool sd_is_attacker = false;
    bool sd_is_defender = false;
    bool sd_def_flanking = false;           // Dynamic S&D defending-team lurk/wrap/probe quiet flank
    bool sd_last_alive = false;
    bool sd_bomb_planted = false;
    float sd_bomb_timer_s = 45.0f;
    float sd_clock_left_s = 120.0f;

    // Hard exclusions & instant cancels
    bool has_visible_target = false;
    bool on_ladder = false;
    bool on_link = false;
    bool in_air = false;
    bool carrying_obj = false;              // bomb / flag carrier
    bool planting_or_defusing = false;
    bool urgent_goal = false;
    bool melee_or_infected_or_shield = false;
    bool loud_teammate_near = false;        // from has_loud_sprinting_teammate()
    bool took_damage = false;
    bool fired_unsilenced = false;

    std::int32_t now_ms = 0;

    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool style_enabled = false;
    botstyle::TacticalPosStyleSlice style{};
    float habits_0_100 = 50.0f;
    bool calm_feet = false;
    float adoption_roll_0_1 = 0.0f;

    // Lobby Chemistry v2 doorway band & eligibility bias (neutral defaults = 0/false; strictly 0 when !enabled!)
    float lobby_sprint_band_delta_u      = 0.0f;   // shifts outer sprint-drop distance (clamped [max(180,slice+40), 560])
    float lobby_ads_pie_band_delta_u     = 0.0f;   // shifts doorway ADS-pie slice distance (clamped [80, 240])
    bool  lobby_rifle_teamplayer_enter   = false;  // Tactical/Siege Fortress: Rifleman & Teamplayer also quiet-enter
};

struct StepOut {
    bool active = false;
    Phase phase = Phase::kNone;
    bool drop_sprint = false;               // rewrite pace_pref 1 -> 2
    StanceAction stance = StanceAction::kKeep;
    bool want_pre_ads = false;              // true in doorway slice (40..150 u] if weapon allows ADS
};

struct BotQuietState {
    bool crouching = false;
    std::int32_t crouch_start_ms = 0;
    std::int32_t crouch_used_ms = 0;        // accumulated crouch time in current approach (capped at 2500 ms)

    void reset() noexcept {
        *this = BotQuietState{};
    }
};

struct QuietCounters {
    std::uint64_t approach_ticks = 0u;
    std::uint64_t crouch_ticks = 0u;
    std::uint64_t slice_ticks = 0u;
    std::uint64_t cancels = 0u;
};

class QuietApproachManager {
public:
    static bool valid(int bot) noexcept {
        return bot >= 0 && bot < kMaxBots;
    }

    void on_map_reset() noexcept {
        for (auto& s : states_) s.reset();
        counters_ = QuietCounters{};
    }

    void on_round_reset() noexcept {
        for (auto& s : states_) s.reset();
    }

    void on_death(int bot) noexcept {
        if (valid(bot)) states_[static_cast<std::size_t>(bot)].reset();
    }

    void on_spawn(int bot) noexcept {
        if (valid(bot)) states_[static_cast<std::size_t>(bot)].reset();
    }

    void on_disconnect(int bot) noexcept {
        if (valid(bot)) states_[static_cast<std::size_t>(bot)].reset();
    }

    const BotQuietState& state(int bot) const noexcept {
        return states_[static_cast<std::size_t>(bot)];
    }

    const QuietCounters& counters() const noexcept {
        return counters_;
    }

    StepOut step(int bot, const StepIn& in) noexcept {
        StepOut out{};
        if (!valid(bot)) return out;
        BotQuietState& st = states_[static_cast<std::size_t>(bot)];

#ifndef QUIET_MUTANT_IGNORE_SWITCH
        if (!in.enabled) {
            st.reset();
            return out;
        }
#endif
        if (!in.alive) {
            st.reset();
            return out;
        }

        // Instant cancels (sight, damage, unsilenced fire, traversal link).
        const bool instant_cancel =
#ifdef QUIET_MUTANT_NO_INSTANT_CANCEL
            false;
#else
            in.has_visible_target || in.took_damage || in.fired_unsilenced || in.on_link;
#endif
        if (instant_cancel) {
            if (st.crouching || st.crouch_used_ms > 0) ++counters_.cancels;
            st.reset();
            return out;
        }

        // Hard exclusions.
        if (in.on_ladder || in.in_air || in.carrying_obj || in.planting_or_defusing || in.urgent_goal) {
            st.reset();
            return out;
        }
#ifndef QUIET_MUTANT_ALLOW_MELEE_SHIELD
        if (in.melee_or_infected_or_shield) {
            st.reset();
            return out;
        }
#endif
        if (in.loud_teammate_near) {
            st.reset();
            return out;
        }
#ifndef QUIET_MUTANT_IGNORE_SD_BOMB_TIMER
        if (in.is_sd && in.sd_bomb_planted && in.sd_is_defender && in.sd_bomb_timer_s < kSdPostPlantUrgentSec) {
            st.reset();
            return out;
        }
#endif

        // Difficulty v3.2 curve3 doorway bands, crouch cap, and adoption rate (when style_enabled).
        float door_outer_u = kDoorOuterU;
        float door_slice_u = kDoorSliceU;
        std::int32_t max_crouch_ms = kMaxCrouchMs;
        if (in.style_enabled) {
#ifndef QUIET_MUTANT_IGNORES_HABITS_CURVE3
            const botskill::QuietApproachParams qa = botskill::quiet_approach_params(in.habits_0_100, in.calm_feet);
            float eff_adopt = qa.adoption_01;
#ifndef QUIET_MUTANT_SD_DEF_FLANK_NO_ADOPT_FLOOR
            if (in.is_sd && in.sd_def_flanking) {
                const float sd_floor = botskill::curve3(in.habits_0_100, 0.25f, 0.82f, 0.95f);
                if (sd_floor > eff_adopt) eff_adopt = sd_floor;
            }
#endif
            if (std::isfinite(in.adoption_roll_0_1) && in.adoption_roll_0_1 >= eff_adopt) {
                st.reset();
                return out;
            }
            door_outer_u = qa.sprint_drop_dist_u;
            door_slice_u = qa.ads_pie_dist_u;
            max_crouch_ms = qa.sd_crouch_max_ms;
#endif
        }
        // Lobby Chemistry v2 band deltas (strictly unreachable when !in.enabled).
        if (std::isfinite(in.lobby_ads_pie_band_delta_u) && in.lobby_ads_pie_band_delta_u != 0.0f) {
            door_slice_u += in.lobby_ads_pie_band_delta_u;
            if (door_slice_u < 80.0f) door_slice_u = 80.0f;
            else if (door_slice_u > 240.0f) door_slice_u = 240.0f;
        }
        if (std::isfinite(in.lobby_sprint_band_delta_u) && in.lobby_sprint_band_delta_u != 0.0f) {
            door_outer_u += in.lobby_sprint_band_delta_u;
            const float min_outer = (door_slice_u + 40.0f > 180.0f) ? (door_slice_u + 40.0f) : 180.0f;
            if (door_outer_u < min_outer) door_outer_u = min_outer;
            else if (door_outer_u > 560.0f) door_outer_u = 560.0f;
        }

        // Eligibility (archetype & posture rules).
        const bool believed_enemy =
            (in.target_zone_expected_enemies >= kBelievedEnemyThresh) ||
            (in.recent_local_cue_age_ms >= 0 && in.recent_local_cue_age_ms <= kRecentCueMaxAgeMs);
        bool arch_stealth = is_stealth_archetype(in.archetype);
        if (in.style_enabled) {
#ifndef QUIET_MUTANT_IGNORES_STYLE_STEALTH
            arch_stealth = in.style.quiet_approach_stealth;
            if (in.style.floor_exempt) {
                st.reset();
                return out;
            }
#endif
        }
        if (in.lobby_rifle_teamplayer_enter &&
            (in.archetype == kArchRifleman || in.archetype == kArchTeamplayer)) {
            arch_stealth = true;
        }
        const bool stealth_eligible =
            (arch_stealth || in.has_dead_silence) && believed_enemy;
        const bool sd_eligible =
            in.is_sd && ((in.sd_is_attacker && !in.carrying_obj) || in.sd_last_alive || in.sd_def_flanking) &&
            (in.sd_clock_left_s >= kSdAttackerMinClockSec);
        if (!in.is_flanker && !stealth_eligible && !sd_eligible) {
            st.reset();
            return out;
        }

        // Check doorway distance bands along corridor path.
        if (!std::isfinite(in.d_door) || in.d_door <= kDoorInnerU || in.d_door > door_outer_u) {
            st.reset();
            return out;
        }

        // Final doorway slice (40 < d_door <= door_slice_u): ALWAYS stand up + drop sprint + ADS-pie!
        if (door_slice_u > kDoorInnerU && in.d_door <= door_slice_u) {
            st.crouching = false;
            out.active = true;
            out.phase = Phase::kDoorwaySlice;
            out.drop_sprint = true;
#ifdef QUIET_MUTANT_CROUCH_THROUGH_DOORWAY
            out.stance = StanceAction::kCrouch;
#else
            out.stance = StanceAction::kStand;
#endif
            const bool hip_native = in.style_enabled && in.style.hipfire_native_ready;
            out.want_pre_ads = in.weapon_allows_ads && !hip_native;
            ++counters_.slice_ticks;
            return out;
        }

        // Approach stretch (150 < d_door <= 420 u).
        out.active = true;
        out.phase = Phase::kApproach;
        out.drop_sprint = true;
        ++counters_.approach_ticks;

        bool wants_crouch = false;
        if (in.is_sd) {
            // S&D: Dead Silence stays upright (fast & silent); non-DS crouch-walks up to 2.5 s.
#ifdef QUIET_MUTANT_DS_CROUCHES_IN_SD
            wants_crouch = true;
#else
            wants_crouch = !in.has_dead_silence;
#endif
        } else {
            // Respawn: upright Sprint-Drop; Corner Rat / Lurker without DS may crouch ONLY when gunfire masks!
#ifdef QUIET_MUTANT_RESPAWN_ALWAYS_CROUCHES
            wants_crouch = !in.has_dead_silence;
#else
            wants_crouch = is_masked_crouch_archetype(in.archetype) && !in.has_dead_silence && in.gunfire_masking;
#endif
        }

        if (wants_crouch && max_crouch_ms > 0) {
            if (!st.crouching) {
                st.crouching = true;
                st.crouch_start_ms = in.now_ms;
            }
            const std::int32_t elapsed =
                (in.now_ms >= st.crouch_start_ms) ? (in.now_ms - st.crouch_start_ms) : 0;
            const std::int32_t total_ms = st.crouch_used_ms + elapsed;
#ifdef QUIET_MUTANT_NO_CROUCH_CAP
            const bool under_cap = true;
            (void)total_ms;
#else
            const bool under_cap = (total_ms < max_crouch_ms);
#endif
            if (under_cap) {
                out.stance = StanceAction::kCrouch;
                ++counters_.crouch_ticks;
            } else {
                // Cap reached -> stand back up while keeping sprint dropped.
                st.crouch_used_ms = max_crouch_ms;
                st.crouching = false;
                out.stance = StanceAction::kStand;
            }
        } else {
            if (st.crouching) {
                if (in.now_ms >= st.crouch_start_ms) {
                    st.crouch_used_ms += (in.now_ms - st.crouch_start_ms);
                }
                st.crouching = false;
            }
            out.stance = StanceAction::kKeep;
        }
        return out;
    }

private:
    std::array<BotQuietState, static_cast<std::size_t>(kMaxBots)> states_{};
    QuietCounters counters_{};
};

}  // namespace botquiet
