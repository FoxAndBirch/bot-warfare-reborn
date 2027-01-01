#pragma once
// Unified bot skill sheet: consolidates all difficulty- and personality-dependent parameters in one place.
//
// Legacy rows preserve exact 32-bit float parity with the original 4-tier numeric skill formulas when
// bots_skill_sheet is enabled, while the 5-skill curve3 ladder (Reflexes, Aim, Habits, Game sense, Steadiness)
// drives the 6 public ladder tiers plus Unc and Unfair. A change takes effect on a bot's next profile or eyes tick.
//
// Each difficulty tier is a named row rather than a bare integer. Legacy rows hold fixed points; curve3 tiers
// derive every consumer scalar smoothly from the five 0..100 skills.
//
// NOT HERE YET: the values from the script. They are its table (_bot_difficulty.gsc), the personalities' factors
// (_bot_personality.gsc) and the moods. They come from the script files through skill_sheet_gen.py (next), so no number
// is copied by hand. The brain gets the level and doesn't use it.
//
// Engine-free, like the other rules. Live tuning: Sheet is plain data that can be changed at any time, and for_each_*
// names every value. Whoever changes a row calls work_out() again for the bots that use it.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace botskill {

constexpr std::size_t kLevels = 4u;
constexpr std::size_t kPersonalities = 20u;    // like kBodyArchetypeCount, in the same order

// What a level gives the plugin today. Each comment says which formula the points come from; t is the body's level
// number / 7, so 1/7, 3/7, 5/7 and 1.
struct LevelRow {
    const char* name = "";
    float share = 0.0f;                // t: how far from the personality's slow end to its quick end (following a strafe)
    float droop_deg = 0.0f;            // how far down it looks while it walks
    float comfort_deg = 0.0f;          // 1.35 - 1.05 t: the first shots' offset, if the aim error setting is 0.05 or less
    float comfort_cap = 0.0f;          // that offset's cap, as a share of the body; below 0: 0.95 + 0.25 x pressure
    float turn_deg_s = 0.0f;           // 210 + 350 t: the turn speed limit
    float own_move_tau_s = 0.0f;       // 0.11 - 0.04 t: how late it counts its own steps in its aim
    float pull_gain = 0.0f;            // 0.68 + 0.30 t: how well it pulls against the recoil
    float pull_delay_s = 0.0f;         // 0.16 - 0.085 t
    float shake_bar = 0.0f;            // 1.05 + 1.15 t: how much shake it takes before it pauses a long burst
    float overshoot = 0.0f;            // 0.12 - 0.04 t: only for the Balanced style
    float aim_error_mult = 0.0f;       // 1.25 - 0.12 x number: times the aim error setting (glue)
    float cook_margin_s = 0.0f;        // 0.85 - 0.07 x number, 0.35 to 0.90 (glue, frags)
    std::int32_t semi_floor_ms = 0;    // 400 - 35 x number, at least 150, before the personality's factor (glue)
    std::int32_t kill_lo_ms = 0;       // how long it takes to see that its target is dead, from ... (eyes)
    std::int32_t kill_hi_ms = 0;       // ... to
    std::int32_t held_corner_pct = 100;     // Faster held-corner reaction chance: Easy 30%, Medium 40%, Hard/Unfair 100%
    std::int32_t held_corner_min_ms = 200;  // floor on the shortened wait (never makes a bot slower)
    // Extended skill dials (0 / 0.0f in legacy rows -> neutral until curve3 ladder is active).
    std::int32_t wait_spread_pct = 0;         // +- typical reaction spread around base wait (Steadiness)
    std::int32_t slow_chance_pct = 0;         // % chance of an occasional slow human wait (Steadiness)
    std::int32_t dist_slow_ms_per_1000u = 0;  // extra notice ms per 1000 u beyond 1000 u (Game sense)
    std::int32_t dist_slow_cap_ms = 0;        // max extra distance notice ms (Game sense)
    std::int32_t head_aim_pct = 0;            // % of engagements preferring j_head first (Aim)
    std::int32_t lower_aim_pct = 0;           // % of engagements preferring j_mainroot first (Aim)
    float miss_side_u = 0.0f;                 // beginner lateral miss beside torso in units (Aim; 0 on Med+)
    std::int32_t miss_walk_ms = 0;            // firing ms over which beginner miss walks onto torso (Aim)
    // Tactical positioning scalars (0..100):
    // Habits drives tact_lowcover + tact_corners; Game sense drives tact_covpath + tact_offangle.
    std::int32_t tact_lowcover = 50;
    std::int32_t tact_corners = 50;
    std::int32_t tact_covpath = 45;
    std::int32_t tact_offangle = 30;
};

// How a personality's flick ends. These are today's five groups.
enum class FlickStyle : std::uint8_t { kBalanced = 0, kSnap = 1, kDeliberate = 2, kClumsy = 3, kClinical = 4 };

// The personality's fixed lines in the body.
struct PersonRow {
    const char* name = "";
    float mouse_sens = 1.0f;
    float lag_quick_s = 0.105f;        // following a strafe: its quick end ...
    float lag_slow_s = 0.135f;         // ... and its slow end
    float follow_speed = 1.0f;         // times the aim spring's speed
    float follow_time = 1.0f;          // times the aim time
    float follow_damping = 0.92f;
    float flick_time = 1.0f;           // times how long a flick takes
    float turn_mult = 0.96f;           // times the turn speed limit
    FlickStyle style = FlickStyle::kBalanced;
    bool no_droop = false;             // looks level on every level
    float droop_least_deg = 0.0f;      // looks at least this far down on every level
    bool drag_scope = false;           // always sweeps its scope onto a target; the others only when nearly on it
    float cross_cone_deg = 1.4f;       // how close that sweep has to be before it fires
    bool pre_ads = false;              // raises its gun at a place where it expects somebody
    bool midair_ads = false;           // raises its gun in a corner jump
};

// One bot's worked-out values. Everything that depends on the level or the personality is in here.
struct Block {
    float mouse_sens = 1.0f;
    float droop_deg = 0.0f;
    float comfort_deg = 0.0f;
    float comfort_cap = 0.0f;
    float lag_s = 0.0f;
    float follow_speed = 1.0f;
    float follow_time = 1.0f;
    float follow_damping = 0.92f;
    float flick_time = 1.0f;
    float turn_deg_s = 0.0f;
    float own_move_tau_s = 0.0f;
    float pull_gain = 0.0f;
    float pull_delay_s = 0.0f;
    float shake_bar = 0.0f;
    float overshoot = 0.0f;
    FlickStyle style = FlickStyle::kBalanced;
    bool drag_scope = false;
    float cross_cone_deg = 1.4f;
    bool pre_ads = false;
    bool midair_ads = false;
    float aim_error_mult = 0.0f;
    float cook_margin_s = 0.0f;
    std::int32_t semi_floor_ms = 0;
    std::int32_t kill_lo_ms = 0;
    std::int32_t kill_hi_ms = 0;
    std::int32_t held_corner_pct = 100;
    std::int32_t held_corner_min_ms = 200;
    std::int32_t wait_spread_pct = 0;
    std::int32_t slow_chance_pct = 0;
    std::int32_t dist_slow_ms_per_1000u = 0;
    std::int32_t dist_slow_cap_ms = 0;
    std::int32_t head_aim_pct = 0;
    std::int32_t lower_aim_pct = 0;
    float miss_side_u = 0.0f;
    std::int32_t miss_walk_ms = 0;
    std::int32_t tact_lowcover = 50;
    std::int32_t tact_corners = 50;
    std::int32_t tact_covpath = 45;
    std::int32_t tact_offangle = 30;
};

// Speed limits, applied last: never under 200 ms at first sight, never under 150 ms on seeing somebody again. Built in
// and OFF until the new levels.
struct Limits {
    bool on = false;
    std::int32_t first_sight_ms = 200;
    std::int32_t seen_again_ms = 150;
};

inline std::int32_t limited_wait_ms(const Limits& limits, std::int32_t wait_ms, bool seen_again) noexcept {
#ifndef SKILL_MUTANT_LIMITS_ALWAYS_ON
    if (!limits.on) return wait_ms;
#endif
    const std::int32_t least = seen_again ? limits.seen_again_ms : limits.first_sight_ms;
    return (wait_ms < least) ? least : wait_ms;
}

// Faster reactions at a held corner:
// Shorter of today's wait and pct% of the bot's own init_react_ms (floored at min_ms). Never makes a bot slower.
// Hard and Unfair (pct >= 100) stay unchanged.
inline std::int32_t held_corner_wait_ms(std::int32_t held_corner_pct, std::int32_t held_corner_min_ms,
                                        std::int32_t today_wait_ms, std::int32_t init_react_ms) noexcept {
    if (held_corner_pct >= 100) return today_wait_ms;
    std::int32_t fast = (init_react_ms * held_corner_pct) / 100;
#ifndef SKILL_MUTANT_HELD_CORNER_NO_FLOOR
    if (fast < held_corner_min_ms) fast = held_corner_min_ms;
#else
    (void)held_corner_min_ms;
#endif
    return (fast < today_wait_ms) ? fast : today_wait_ms;
}

inline std::int32_t held_corner_wait_ms(const Block& b, std::int32_t today_wait_ms,
                                        std::int32_t init_react_ms) noexcept {
    return held_corner_wait_ms(b.held_corner_pct, b.held_corner_min_ms, today_wait_ms, init_react_ms);
}

struct Sheet {
    // Worked out with 32-bit floats from the legacy formulas.
    // checks them against today's code.
    LevelRow levels[kLevels] = {
        {"easy", 0.14285715f, 6.0f, 1.2f, -1.0f, 260.0f, 0.10428572f, 0.7228572f, 0.14785714f, 1.2142856f, 0.114285715f,
         1.13f, 0.78000003f, 365, 300, 420, 30, 200, 0, 0, 0, 0, 0, 0, 0.0f, 0, 15, 10, 0, 0},
        {"medium", 0.42857146f, 0.0f, 0.9f, 0.82f, 360.0f, 0.09285714f, 0.80857146f, 0.123571426f, 1.5428572f,
         0.10285714f, 0.89f, 0.64f, 295, 220, 320, 40, 200, 0, 0, 0, 0, 0, 0, 0.0f, 0, 50, 50, 45, 30},
        {"hard", 0.71428573f, 0.0f, 0.6f, 0.7f, 460.0f, 0.08142857f, 0.89428574f, 0.09928571f, 1.8714285f, 0.09142857f,
         0.65000004f, 0.5f, 225, 220, 320, 100, 200, 0, 0, 0, 0, 0, 0, 0.0f, 0, 70, 68, 68, 60},
        {"unfair", 1.0f, 0.0f, 0.30000007f, 0.58000004f, 560.0f, 0.07f, 0.98f, 0.074999996f, 2.1999998f, 0.08f,
         0.41000003f, 0.36f, 155, 140, 220, 100, 200, 0, 0, 0, 0, 0, 0, 0.0f, 0, 96, 96, 96, 90},
    };

    PersonRow persons[kPersonalities] = {
        // name, mouse, lag quick and slow, follow speed, time and damping, flick time, turn, style, no droop, least
        // droop, drag scope, its cone, pre-ADS, mid-air ADS
        {"rusher", 1.35f, 0.085f, 0.115f, 1.10f, 0.96f, 0.72f, 0.94f, 1.02f, FlickStyle::kSnap, false, 0.0f, false,
         1.4f, false, true},
        {"camper", 0.80f, 0.125f, 0.160f, 0.88f, 1.08f, 1.06f, 1.0f, 0.86f, FlickStyle::kDeliberate, false, 0.0f, false,
         1.4f, true, false},
        {"sniper", 0.75f, 0.125f, 0.160f, 0.88f, 1.08f, 1.06f, 1.0f, 0.86f, FlickStyle::kDeliberate, true, 0.0f, false,
         1.4f, true, false},
        {"quickscoper", 1.20f, 0.085f, 0.115f, 1.10f, 0.96f, 0.72f, 0.88f, 1.12f, FlickStyle::kSnap, true, 0.0f, true,
         1.8f, false, true},
        {"demolitionist", 0.95f},
        {"rambo", 1.40f, 0.075f, 0.105f, 1.15f, 0.93f, 0.78f, 1.0f, 0.96f, FlickStyle::kBalanced, false, 0.0f, false,
         1.4f, false, true},
        {"sweat", 1.05f, 0.062f, 0.084f, 1.20f, 0.92f, 0.98f, 0.88f, 1.12f, FlickStyle::kClinical, true, 0.0f, false,
         1.4f, true, true},
        {"bot", 0.58f, 0.175f, 0.225f, 0.66f, 1.28f, 0.76f, 1.32f, 0.72f, FlickStyle::kClumsy, false, 6.0f, false, 1.4f,
         false, false},
        {"teamplayer", 0.98f, 0.105f, 0.135f, 1.0f, 1.0f, 0.92f, 1.0f, 0.96f, FlickStyle::kBalanced, false, 0.0f, false,
         1.4f, true, false},
        {"coward", 0.85f},
        {"loudmouth", 1.12f, 0.105f, 0.135f, 1.0f, 1.0f, 0.92f, 1.0f, 0.96f, FlickStyle::kBalanced, false, 0.0f, false,
         1.4f, false, true},
        {"streamer", 1.22f, 0.075f, 0.105f, 1.15f, 0.93f, 0.78f, 1.0f, 0.96f, FlickStyle::kBalanced, false, 0.0f, false,
         1.4f, false, true},
        {"gremlin", 1.28f, 0.105f, 0.135f, 1.0f, 1.0f, 0.92f, 1.0f, 0.96f, FlickStyle::kBalanced, false, 0.0f, false,
         1.4f, false, true},
        {"rifleman", 1.00f, 0.105f, 0.135f, 1.0f, 1.0f, 0.92f, 1.0f, 0.96f, FlickStyle::kBalanced, false, 0.0f, false,
         1.4f, true, false},
        {"lurker", 1.15f, 0.078f, 0.105f, 1.12f, 0.95f, 0.96f, 0.94f, 0.96f, FlickStyle::kClinical, true, 0.0f, false,
         1.4f, true, false},
        {"pointman", 1.25f, 0.078f, 0.105f, 1.12f, 0.95f, 0.96f, 0.94f, 0.96f, FlickStyle::kClinical, true, 0.0f, false,
         1.4f, true, true},
        {"heavy", 0.72f, 0.120f, 0.155f, 0.86f, 1.08f, 1.08f, 1.10f, 0.96f, FlickStyle::kDeliberate, false, 0.0f, false,
         1.4f, true, false},
        {"marksman", 0.82f, 0.120f, 0.155f, 0.86f, 1.08f, 1.08f, 1.0f, 0.96f, FlickStyle::kDeliberate, true, 0.0f,
         false, 1.4f, true, false},
        {"rat", 1.05f, 0.095f, 0.128f, 1.02f, 0.98f, 0.96f},
        {"femboy", 1.30f, 0.075f, 0.105f, 1.15f, 0.93f, 0.78f, 0.88f, 0.96f, FlickStyle::kSnap, true, 0.0f, false, 1.4f,
         false, true},
    };

    Limits limits{};
};

// The row with this name, or nullptr. An unknown name is an error for the caller, never some other level.
inline const LevelRow* find_level(const Sheet& sheet, const char* name) noexcept {
    for (const LevelRow& row : sheet.levels) {
        if (name != nullptr && std::strcmp(row.name, name) == 0) return &row;
    }
    return nullptr;
}

inline const PersonRow* find_person(const Sheet& sheet, const char* name) noexcept {
    for (const PersonRow& row : sheet.persons) {
        if (name != nullptr && std::strcmp(row.name, name) == 0) return &row;
    }
    return nullptr;
}

// One level and one personality, worked out in one place.
inline Block work_out(const LevelRow& level, const PersonRow& person) noexcept {
    Block b{};
    b.mouse_sens = person.mouse_sens;
    b.droop_deg = person.no_droop ? 0.0f
                                  : ((level.droop_deg < person.droop_least_deg) ? person.droop_least_deg
                                                                                : level.droop_deg);
    b.comfort_deg = level.comfort_deg;
    b.comfort_cap = level.comfort_cap;
#ifndef SKILL_MUTANT_LAG_IGNORES_THE_LEVEL
    b.lag_s = person.lag_slow_s - (person.lag_slow_s - person.lag_quick_s) * level.share;
#else
    b.lag_s = person.lag_slow_s;
#endif
    b.follow_speed = person.follow_speed;
    b.follow_time = person.follow_time;
    b.follow_damping = person.follow_damping;
    b.flick_time = person.flick_time;
#ifndef SKILL_MUTANT_TURN_IGNORES_THE_PERSONALITY
    b.turn_deg_s = level.turn_deg_s * person.turn_mult;
#else
    b.turn_deg_s = level.turn_deg_s;
#endif
    b.own_move_tau_s = level.own_move_tau_s;
    b.pull_gain = level.pull_gain;
    b.pull_delay_s = level.pull_delay_s;
    b.shake_bar = level.shake_bar;
    b.overshoot = level.overshoot;
    b.style = person.style;
    b.drag_scope = person.drag_scope;
    b.cross_cone_deg = person.cross_cone_deg;
    b.pre_ads = person.pre_ads;
    b.midair_ads = person.midair_ads;
    b.aim_error_mult = level.aim_error_mult;
    b.cook_margin_s = level.cook_margin_s;
    b.semi_floor_ms = level.semi_floor_ms;
    b.kill_lo_ms = level.kill_lo_ms;
    b.kill_hi_ms = level.kill_hi_ms;
    b.held_corner_pct = level.held_corner_pct;
    b.held_corner_min_ms = level.held_corner_min_ms;
    b.wait_spread_pct = level.wait_spread_pct;
    b.slow_chance_pct = level.slow_chance_pct;
    b.dist_slow_ms_per_1000u = level.dist_slow_ms_per_1000u;
    b.dist_slow_cap_ms = level.dist_slow_cap_ms;
    b.head_aim_pct = level.head_aim_pct;
    b.lower_aim_pct = level.lower_aim_pct;
    b.miss_side_u = level.miss_side_u;
    b.miss_walk_ms = level.miss_walk_ms;
    b.tact_lowcover = level.tact_lowcover;
    b.tact_corners = level.tact_corners;
    b.tact_covpath = level.tact_covpath;
    b.tact_offangle = level.tact_offangle;
    return b;
}

// ---- The same small steps as in today's code, with the block instead of the level number and the personality number.
// Each keeps today's order of operations, so that the results are the same bits.

namespace detail {
inline float clampf(float v, float lo, float hi) noexcept { return (v < lo) ? lo : ((v > hi) ? hi : v); }
}  // namespace detail

// comfort_box_radii_deg(). zoom_scale is ads_zoom_sens_scale(fov).
inline void comfort_box_deg(const Block& b, float base_aim_error_deg, float confidence_01, float pressure_01,
                            float dist_u, float zoom_scale, float& out_hy, float& out_hp) noexcept {
    constexpr float kRadToDeg = 180.0f / 3.14159265f;      // fastmove::kRad2Deg, the same expression
    const float base = (base_aim_error_deg > 0.05f) ? base_aim_error_deg : b.comfort_deg;
    const float conf_scale = 1.25f - 0.50f * detail::clampf(confidence_01, 0.0f, 1.0f);
    const float press_scale = 1.0f + 0.35f * detail::clampf(pressure_01, 0.0f, 1.0f);
    const float raw_err = base * conf_scale * press_scale * zoom_scale;
    const float d = (dist_u > 60.0f) ? dist_u : 60.0f;
    const float torso_hy = std::atan2(11.0f, d) * kRadToDeg;
    const float torso_hp = std::atan2(13.5f, d) * kRadToDeg;
    const float cap = (b.comfort_cap >= 0.0f) ? b.comfort_cap
                                              : (0.95f + 0.25f * detail::clampf(pressure_01, 0.0f, 1.0f));
    const float hy_lim = torso_hy * cap;
    const float hp_lim = torso_hp * cap;
    out_hy = detail::clampf((raw_err < hy_lim ? raw_err : hy_lim), 0.04f, 2.5f);
    out_hp = detail::clampf(((raw_err * 0.85f) < hp_lim ? (raw_err * 0.85f) : hp_lim), 0.04f, 2.5f);
}

// Ranged comfort-box helper (spatial close floor + angular long-range precision floor):
// - Keeps Unfair at exact 0.0 deg.
// - Caps zoom_scale aim-error shrinkage at 0.75 ONLY on SMGs / Machine Pistols (ARs, LMGs, DMRs, Snipers get full optic benefit).
// - Beyond 900 u (~23 m), blends smoothly into a skill-scaled angular precision floor (Rookie ~1.30, Regular ~0.85,
//   Veteran ~0.60, Elite ~0.35, Legend ~0.25 deg), scaled by WeaponRole (0.45x Scoped Sniper incl. Dragunov,
//   0.65x DMR/Burst) and tightened 25-30% by planted crouch/prone posture + Steadiness (protects Unc/Marksman/Heavy).
// - Past 1.10x GunReachCache gun_window_range_u, ramps dispersion 1.0x -> 1.85x by 2.0x reach.
inline void comfort_box_deg_v32(const Block& b, float aim_0_100, bool unfair_override, float base_aim_error_deg,
                                float confidence_01, float pressure_01, float dist_u, float zoom_scale,
                                float& out_hy, float& out_hp,
                                std::uint8_t weapon_role = 0u, bool planted_posture = false,
                                float steadiness_0_100 = 50.0f, float gun_window_range_u = 0.0f) noexcept {
    if (unfair_override) {
        out_hy = 0.0f;
        out_hp = 0.0f;
        return;
    }
    constexpr float kRadToDeg = 180.0f / 3.14159265f;
    // WeaponRole values (matching botstyle::WeaponRole without header coupling):
    // 1=PrimarySMG, 2=MachinePistol, 5=DMR/Burst, 9=ScopedSniper
    const bool is_smg_role = (weapon_role == 1u || weapon_role == 2u);
    const bool is_scoped_sniper = (weapon_role == 9u);
    const bool is_dmr_burst = (weapon_role == 5u);
    const float eff_zoom = (is_smg_role && zoom_scale < 0.75f) ? 0.75f : zoom_scale;

    const float base = (base_aim_error_deg > 0.05f) ? base_aim_error_deg : b.comfort_deg;
    const float conf_scale = 1.25f - 0.50f * detail::clampf(confidence_01, 0.0f, 1.0f);
    const float press_scale = 1.0f + 0.35f * detail::clampf(pressure_01, 0.0f, 1.0f);
    const float raw_err = base * conf_scale * press_scale * eff_zoom;
    const float d = (dist_u > 60.0f) ? dist_u : 60.0f;
    const float torso_hy = std::atan2(11.0f, d) * kRadToDeg;
    const float torso_hp = std::atan2(13.5f, d) * kRadToDeg;
    float cap = (b.comfort_cap >= 0.0f) ? b.comfort_cap
                                        : (0.95f + 0.25f * detail::clampf(pressure_01, 0.0f, 1.0f));
#ifndef SKILL_MUTANT_NO_RANGED_CAP_RELAX
    const float range_t = detail::clampf((d - 800.0f) / 600.0f, 0.0f, 1.0f);
    const float s = (aim_0_100 < 0.0f) ? 0.0f : aim_0_100;
    const float extra_cap = detail::clampf(
        (s <= 50.0f) ? (1.40f + (0.90f - 1.40f) * (s * 0.02f))
                     : (0.90f + (0.30f - 0.90f) * ((s - 50.0f) * 0.02f)),
        0.20f, 1.60f);
    cap += range_t * extra_cap;
#else
    (void)aim_0_100;
#endif
    const float hy_lim = torso_hy * cap;
    const float hp_lim = torso_hp * cap;
    float hy = (raw_err < hy_lim) ? raw_err : hy_lim;
    float hp = ((raw_err * 0.85f) < hp_lim) ? (raw_err * 0.85f) : hp_lim;

#if !defined(SKILL_MUTANT_NO_RANGED_CAP_RELAX) && !defined(SKILL_MUTANT_NO_ANGULAR_FLOOR)
    // Honest long-range angular precision floor beyond 900 u (~23 m).
    if (d > 900.0f) {
        const float floor_t = detail::clampf((d - 900.0f) / 900.0f, 0.0f, 1.0f);
        const float sa = (aim_0_100 < 0.0f) ? 0.0f : aim_0_100;
        const float base_floor = detail::clampf(
            (sa <= 50.0f) ? (1.49f + (0.85f - 1.49f) * (sa * 0.02f))
                          : (0.85f + (0.04f - 0.85f) * ((sa - 50.0f) * 0.02f)),
            0.25f, 1.55f);
        float role_mult = 1.0f;
        if (is_scoped_sniper) role_mult = 0.45f;
        else if (is_dmr_burst) role_mult = 0.65f;
        if (planted_posture) {
            const float sst = (steadiness_0_100 < 0.0f) ? 0.0f : steadiness_0_100;
            const float plant_cut = detail::clampf(
                (sst <= 50.0f) ? (0.12f + (0.22f - 0.12f) * (sst * 0.02f))
                               : (0.22f + (0.30f - 0.22f) * ((sst - 50.0f) * 0.02f)),
                0.10f, 0.32f);
            role_mult *= (1.0f - plant_cut);
        }
        const float ang_floor_y = base_floor * role_mult * floor_t;
        const float ang_floor_p = ang_floor_y * 0.85f;
        if (hy < ang_floor_y) hy = ang_floor_y;
        if (hp < ang_floor_p) hp = ang_floor_p;
    }
    if (gun_window_range_u > 100.0f && d > 1.10f * gun_window_range_u) {
        const float over_t = detail::clampf((d / gun_window_range_u - 1.10f) / 0.90f, 0.0f, 1.0f);
        const float reach_mult = 1.0f + 0.85f * over_t;
        hy *= reach_mult;
        hp *= reach_mult;
    }
#else
    (void)is_scoped_sniper;
    (void)is_dmr_burst;
    (void)planted_posture;
    (void)steadiness_0_100;
    (void)gun_window_range_u;
#endif
    out_hy = detail::clampf(hy, 0.04f, 4.5f);
    out_hp = detail::clampf(hp, 0.04f, 4.5f);
}

// compute_pursuit_tuning()
inline void pursuit(const Block& b, float mouse_sens, float pressure_01, float base_speed, float base_aim_time,
                    float& out_lag_s, float& out_speed, float& out_aim_time, float& out_zeta) noexcept {
    const float sens = detail::clampf(mouse_sens, 0.55f, 1.50f);
    const float pres = detail::clampf(pressure_01, 0.0f, 1.0f);
    const float sens_lag = (1.0f - sens) * 0.014f;
    const float raw_lag = b.lag_s + 0.042f * pres + sens_lag;
    out_lag_s = detail::clampf(raw_lag, 0.055f, 0.240f);
    out_speed = detail::clampf(base_speed * b.follow_speed * (0.94f + 0.08f * sens), 1.5f, 7.5f);
    out_aim_time = detail::clampf(base_aim_time * b.follow_time * (1.0f + 0.10f * pres), 0.09f, 0.85f);
    out_zeta = detail::clampf(b.follow_damping - 0.06f * pres, 0.65f, 1.15f);
}

// The turn speed limit in plan_bot(), used while bots_aim_wmax is 0
inline float turn_limit_deg_s(const Block& b, float mouse_sens) noexcept {
    const float sens = detail::clampf(mouse_sens, 0.55f, 1.50f);
    const float sens_w = detail::clampf(0.90f + 0.15f * sens, 0.95f, 1.15f);
    return detail::clampf(b.turn_deg_s * sens_w, 160.0f, 680.0f);
}

// Human v3.2 turn speed limit: caps human tiers at 560 deg/s while Unfair keeps full 680 deg/s.
inline float turn_limit_deg_s_v32(const Block& b, float mouse_sens, bool unfair_override) noexcept {
    const float sens = detail::clampf(mouse_sens, 0.55f, 1.50f);
    const float sens_w = detail::clampf(0.90f + 0.15f * sens, 0.95f, 1.15f);
    return detail::clampf(b.turn_deg_s * sens_w, 120.0f, unfair_override ? 680.0f : 560.0f);
}

// The recoil plan's two values and the burst pause, in plan_bot()
inline float pull_gain(const Block& b, float pressure_01, float confidence_01) noexcept {
    return detail::clampf(b.pull_gain - 0.08f * pressure_01 + 0.04f * confidence_01, 0.62f, 0.98f);
}
inline float pull_delay_s(const Block& b, float pressure_01) noexcept {
    return detail::clampf(b.pull_delay_s + 0.025f * pressure_01, 0.06f, 0.18f);
}
// Recoil control helpers (preserves legacy pull_gain / pull_delay_s bit-for-bit).
inline float pull_gain_v32(const Block& b, float pressure_01, float confidence_01) noexcept {
    return detail::clampf(b.pull_gain - 0.08f * pressure_01 + 0.04f * confidence_01, 0.25f, 0.98f);
}
inline float pull_delay_s_v32(const Block& b, float pressure_01) noexcept {
    return detail::clampf(b.pull_delay_s + 0.025f * pressure_01, 0.06f, 0.24f);
}
inline float shake_bar(const Block& b, float pressure_01, float confidence_01) noexcept {
    return b.shake_bar + 0.30f * confidence_01 - 0.35f * pressure_01;
}

// The overshoot of the Balanced style
inline float balanced_overshoot(const Block& b, float pressure_01) noexcept {
    return detail::clampf(b.overshoot + 0.04f * pressure_01, 0.08f, 0.16f);
}

// ---- Every value with its name, for the printed sheet, live tuning and the tests

template <class Fn> void for_each_level_value(LevelRow& r, Fn&& fn) {
    fn("share", r.share); fn("droop_deg", r.droop_deg); fn("comfort_deg", r.comfort_deg);
    fn("comfort_cap", r.comfort_cap); fn("turn_deg_s", r.turn_deg_s); fn("own_move_tau_s", r.own_move_tau_s);
    fn("pull_gain", r.pull_gain); fn("pull_delay_s", r.pull_delay_s); fn("shake_bar", r.shake_bar);
    fn("overshoot", r.overshoot); fn("aim_error_mult", r.aim_error_mult); fn("cook_margin_s", r.cook_margin_s);
    fn("semi_floor_ms", r.semi_floor_ms); fn("kill_lo_ms", r.kill_lo_ms); fn("kill_hi_ms", r.kill_hi_ms);
    fn("held_corner_pct", r.held_corner_pct); fn("held_corner_min_ms", r.held_corner_min_ms);
    fn("wait_spread_pct", r.wait_spread_pct); fn("slow_chance_pct", r.slow_chance_pct);
    fn("dist_slow_ms_per_1000u", r.dist_slow_ms_per_1000u); fn("dist_slow_cap_ms", r.dist_slow_cap_ms);
    fn("head_aim_pct", r.head_aim_pct); fn("lower_aim_pct", r.lower_aim_pct);
    fn("miss_side_u", r.miss_side_u); fn("miss_walk_ms", r.miss_walk_ms);
    fn("tact_lowcover", r.tact_lowcover); fn("tact_corners", r.tact_corners);
    fn("tact_covpath", r.tact_covpath); fn("tact_offangle", r.tact_offangle);
}

// ---- 5-Skill Curve3 Core: Five skills, shared curve3 (Regular=50 anchored), 6 public ladder tiers + Unc + Unfair,
// BotSkillProfile with explicit flags, soft personality tier-envelope clamps (Actual Bot exempt), yaw-first Ready+Alert,
// whiskey_sway, unc_roster battledad filter, and pure curve3 pull helpers for every consumer.
// Pure engine-free; legacy rows stay untouched.

constexpr std::size_t kPublicLadderCount = 6u;  // rookie, casual, regular, veteran, elite, legend
constexpr std::size_t kStage1Levels = 8u;       // 6 ladder tiers + unc + unfair (audit sheet rows)
constexpr std::size_t kPresetCount = 9u;        // 6 ladder tiers + unc + unfair + aim_only ("Perfect Aim, No Brain")
constexpr std::size_t kActualBotArchetypeId = 7u;

enum class PresetId : std::uint8_t {
    kRookie = 0,
    kCasual = 1,
    kRegular = 2,
    kVeteran = 3,
    kElite = 4,
    kLegend = 5,
    kUnc = 6,
    kUnfair = 7,
    kPerfectAimNoBrain = 8,
};

struct FiveSkills {
    float reflexes = 50.0f;
    float aim = 50.0f;
    float habits = 50.0f;
    float game_sense = 50.0f;
    float steadiness = 50.0f;
};

// Compact per-bot difficulty profile: 5 core 0..100 skills + explicit behavioral flags.
struct BotSkillProfile {
    PresetId preset = PresetId::kRegular;
    float reflexes = 50.0f;
    float aim = 50.0f;
    float habits = 50.0f;
    float game_sense = 50.0f;
    float steadiness = 50.0f;
    bool calm_feet = false;
    bool never_tilts = false;
    bool whiskey_sway = false;
    bool unc_roster = false;
    bool unfair_override = false;

    constexpr FiveSkills five_skills() const noexcept {
        return FiveSkills{reflexes, aim, habits, game_sense, steadiness};
    }
};

struct LadderRow {
    const char* name = "";
    const char* label = "";
    FiveSkills skills{};
    PresetId preset = PresetId::kRegular;
    bool calm_feet = false;
    bool never_tilts = false;
    bool whiskey_sway = false;
    bool unc_roster = false;
    bool unfair_override = false;

    constexpr BotSkillProfile profile() const noexcept {
        return BotSkillProfile{preset, skills.reflexes, skills.aim, skills.habits, skills.game_sense, skills.steadiness,
                               calm_feet, never_tilts, whiskey_sway, unc_roster, unfair_override};
    }
};

// 6 public ladder tiers + Unc + Unfair (anchored on Rookie / Regular / Legend / Unc).
inline constexpr LadderRow kStage1Ladder[kStage1Levels] = {
    {"rookie",  "Rookie",  FiveSkills{ 20.0f,  15.0f, 12.0f, 10.0f, 20.0f}, PresetId::kRookie,  false, false, false, false, false},
    {"casual",  "Casual",  FiveSkills{ 35.0f,  32.0f, 30.0f, 25.0f, 35.0f}, PresetId::kCasual,  false, false, false, false, false},
    {"regular", "Regular", FiveSkills{ 50.0f,  50.0f, 50.0f, 50.0f, 50.0f}, PresetId::kRegular, false, false, false, false, false},
    {"veteran", "Veteran", FiveSkills{ 68.0f,  66.0f, 68.0f, 66.0f, 65.0f}, PresetId::kVeteran, false, false, false, false, false},
    {"elite",   "Elite",   FiveSkills{ 82.0f,  80.0f, 84.0f, 82.0f, 80.0f}, PresetId::kElite,   false, false, false, false, false},
    {"legend",  "Legend",  FiveSkills{ 95.0f,  92.0f, 95.0f, 95.0f, 90.0f}, PresetId::kLegend,  false, false, false, false, false},
    {"unc",     "Unc",     FiveSkills{ 38.0f,  48.0f, 95.0f, 95.0f, 94.0f}, PresetId::kUnc,     true,  true,  true,  true,  false},
    {"unfair",  "Unfair",  FiveSkills{100.0f, 100.0f, 95.0f, 95.0f, 98.0f}, PresetId::kUnfair,  false, false, false, false, true},
};

// Full preset table including "Perfect Aim, No Brain" beside Unfair.
inline constexpr LadderRow kAllPresets[kPresetCount] = {
    kStage1Ladder[0], kStage1Ladder[1], kStage1Ladder[2], kStage1Ladder[3],
    kStage1Ladder[4], kStage1Ladder[5], kStage1Ladder[6], kStage1Ladder[7],
    {"aim_only", "Perfect Aim, No Brain", FiveSkills{95.0f, 100.0f, 10.0f, 10.0f, 90.0f},
     PresetId::kPerfectAimNoBrain, false, false, false, false, false},
};

namespace detail {
inline bool ascii_ieq(const char* a, const char* b) noexcept {
    if (a == nullptr || b == nullptr) return false;
    while (*a != '\0' && *b != '\0') {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + ('a' - 'A'));
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

inline std::int32_t iround(float v) noexcept {
    return static_cast<std::int32_t>(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
}

inline float wrap_deg_180(float deg) noexcept {
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    return deg;
}
}  // namespace detail

inline const LadderRow& preset_row(PresetId id) noexcept {
    const auto idx = static_cast<std::size_t>(id);
    return (idx < kPresetCount) ? kAllPresets[idx] : kAllPresets[static_cast<std::size_t>(PresetId::kRegular)];
}

inline BotSkillProfile profile_for_preset(PresetId id) noexcept {
    return preset_row(id).profile();
}

// Legacy numeric bots_skill 1..4 mapping:
// 1 -> casual, 2 -> regular, 3 -> veteran, 4 -> unfair.
inline constexpr PresetId preset_from_legacy_skill(int bots_skill) noexcept {
    switch (bots_skill) {
        case 1: return PresetId::kCasual;
        case 2: return PresetId::kRegular;
        case 3: return PresetId::kVeteran;
        case 4: return PresetId::kUnfair;
        default: return PresetId::kRegular;
    }
}

inline const LadderRow* find_preset(const char* name) noexcept {
    if (name == nullptr || name[0] == '\0') return nullptr;
    for (const LadderRow& row : kAllPresets) {
        if (detail::ascii_ieq(row.name, name) || detail::ascii_ieq(row.label, name)) return &row;
    }
    // Backwards-compatible aliases from legacy preset naming.
    if (detail::ascii_ieq(name, "easiest")) return &kAllPresets[static_cast<std::size_t>(PresetId::kRookie)];
    if (detail::ascii_ieq(name, "easy")) return &kAllPresets[static_cast<std::size_t>(PresetId::kCasual)];
    if (detail::ascii_ieq(name, "medium")) return &kAllPresets[static_cast<std::size_t>(PresetId::kRegular)];
    if (detail::ascii_ieq(name, "hard")) return &kAllPresets[static_cast<std::size_t>(PresetId::kVeteran)];
    if (detail::ascii_ieq(name, "hardest")) return &kAllPresets[static_cast<std::size_t>(PresetId::kLegend)];
    return nullptr;
}

inline const LadderRow* find_stage1_level(const char* name) noexcept {
    if (name == nullptr || name[0] == '\0') return nullptr;
    for (const LadderRow& row : kStage1Ladder) {
        if (detail::ascii_ieq(row.name, name) || detail::ascii_ieq(row.label, name)) return &row;
    }
    if (detail::ascii_ieq(name, "easiest")) return &kStage1Ladder[0];
    if (detail::ascii_ieq(name, "easy")) return &kStage1Ladder[1];
    if (detail::ascii_ieq(name, "medium")) return &kStage1Ladder[2];
    if (detail::ascii_ieq(name, "hard")) return &kStage1Ladder[3];
    if (detail::ascii_ieq(name, "hardest")) return &kStage1Ladder[5];
    return nullptr;
}

// 3-point piecewise-linear curve through 0, 50 and 100. Regular (50) is permanently locked at v50:
// changing v0 or v100 never shifts Regular.
inline float curve3(float skill, float v0, float v50, float v100) noexcept {
    const float s = (skill < 0.0f) ? 0.0f : skill;
    if (s <= 50.0f) return v0 + (v50 - v0) * (s * 0.02f);
    return v50 + (v100 - v50) * ((s - 50.0f) * 0.02f);
}

// Complete worked-out level values derived strictly from BotSkillProfile / FiveSkills.
// pre_ads_all_arch is intentionally deleted in v3.2: personality pre_ads (with rat/coward fixed) + calm_feet +
// yaw-first Ready/Alert replace the blanket override so Rushers stay fast and mobile at Legend.
struct Stage1LevelOut {
    LevelRow row{};
    BotSkillProfile profile{};
    std::int32_t init_react_ms = 600;
    std::int32_t ready_react_ms = 240;
    float aim_time_s = 0.30f;
    std::int32_t remember_ms = 3000;
    float fov_cos = 0.55f;
    std::int32_t dist_start_u = 3350;
    std::int32_t dist_max_u = 5000;
    std::int32_t shoot_after_ms = 500;
    // Gun-up habit & explicit behavioral flags (no_corner_jump mirrors calm_feet for source compatibility).
    float pre_ads_min_prob = 0.55f;  // lower = raises gun more eagerly on an honest belief/corner cue
    bool calm_feet = false;          // Unc: methodical angle-slicing gun-up near threat zones, zero jump-spam
    bool no_corner_jump = false;     // alias of calm_feet
    bool never_tilts = false;        // Unc: locked-in drives & body pressure clamp <= 0.15
    bool whiskey_sway = false;       // Unc: gentle first-shot sway + slightly late initial turn
    bool unc_roster = false;         // Unc: battledad roster weighting
    bool unfair_override = false;    // Unfair: unclamped path (limits OFF, 0.0 deg aim error, <150 ms wait)
    Limits limits{true, 200, 150};
};

inline float hot_lane_pre_ads_min_prob(float habits, bool pre_ads_preferred) noexcept {
#ifdef SKILL_MUTANT_FLAT_HOT_LANE_PREADS
    (void)habits;
    return pre_ads_preferred ? 0.25f : 0.38f;
#else
    const float base = detail::clampf(curve3(habits, 0.85f, 0.45f, 0.25f), 0.25f, 0.90f);
    return pre_ads_preferred ? detail::clampf(base - 0.10f, 0.25f, 0.85f) : base;
#endif
}

inline Stage1LevelOut eval_profile(const char* name, const BotSkillProfile& prof) noexcept {
    const float r = prof.reflexes;
    const float a = prof.aim;
    const float h = prof.habits;
    const float g = prof.game_sense;
    const float st = prof.steadiness;

    Stage1LevelOut out{};
    out.profile = prof;
    out.row.name = (name != nullptr) ? name : "";
    // Reflexes: 50 ms tick-aligned upper staircase (Regular=50 locked at 580/270 ms & 265 deg/s;
    // Veteran 217 -> 250 ms tick, Elite 176 -> 200 ms tick, Legend 138 -> 150 ms tick even with +wait_spread).
    out.init_react_ms = detail::iround(detail::clampf(curve3(r, 910.0f, 580.0f, 145.0f), 100.0f, 1500.0f));
    out.ready_react_ms = detail::iround(detail::clampf(curve3(r, 415.0f, 270.0f, 123.0f), 123.0f, 800.0f));
    out.row.turn_deg_s = detail::clampf(curve3(r, 150.0f, 265.0f, 520.0f), 120.0f, 560.0f);
    out.row.pull_delay_s = detail::clampf(curve3(r, 0.20f, 0.15f, 0.085f), 0.06f, 0.22f);
    out.row.semi_floor_ms = detail::iround(detail::clampf(curve3(r, 400.0f, 295.0f, 165.0f), 120.0f, 500.0f));
    out.row.kill_lo_ms = detail::iround(detail::clampf(curve3(r, 320.0f, 220.0f, 150.0f), 120.0f, 450.0f));
    out.row.kill_hi_ms = detail::iround(detail::clampf(curve3(r, 440.0f, 320.0f, 230.0f), 180.0f, 600.0f));
#ifdef SKILL_MUTANT_FLAT_SPEED_LIMITS
    const std::int32_t first_floor = (r >= 90.0f) ? 175 : 200;
    const std::int32_t re_floor = 150;
#else
    const std::int32_t first_floor = detail::iround(detail::clampf(curve3(r, 345.0f, 225.0f, 130.0f), 135.0f, 360.0f));
    const std::int32_t re_floor = detail::iround(detail::clampf(curve3(r, 255.0f, 170.0f, 130.0f), 135.0f, 260.0f));
#endif
    out.row.held_corner_min_ms = first_floor;
    const int hc_pct = (out.init_react_ms > 0) ? detail::iround(static_cast<float>(out.ready_react_ms * 100) /
                                                                static_cast<float>(out.init_react_ms))
                                               : 100;
    out.row.held_corner_pct = (hc_pct < 20) ? 20 : ((hc_pct > 100) ? 100 : hc_pct);

    // Aim: tracking share, comfort box, own-move lag, recoil pull, ranged burst shake_bar, overshoot,
    // aim_time, head_aim_pct (<=22% on Legend, never aimbot), lower_aim_pct, opening lock-in whiffs.
    out.aim_time_s = detail::clampf(curve3(a, 0.55f, 0.30f, 0.14f), 0.05f, 1.50f);
    out.row.share = detail::clampf(curve3(a, 0.05f, 0.42857146f, 0.95f), 0.0f, 1.0f);
    out.row.comfort_deg = detail::clampf(curve3(a, 1.35f, 0.90f, 0.22f), 0.15f, 2.0f);
    out.row.comfort_cap = (a < 25.0f) ? -1.0f : detail::clampf(curve3(a, 0.95f, 0.82f, 0.58f), 0.45f, 1.0f);
    out.row.own_move_tau_s = detail::clampf(curve3(a, 0.11f, 0.09285714f, 0.072f), 0.05f, 0.14f);
    out.row.pull_gain = detail::clampf(curve3(a, 0.36f, 0.63f, 0.94f), 0.30f, 0.98f);
#ifndef SKILL_MUTANT_SHAKE_BAR_BACKWARDS
    // Higher Aim tolerates more sight shake before pausing ranged bursts (>22 m);
    // v0=1.50 anchors Rookie (1.51) & Casual (1.53) after removing duplicate aim_shake_scale;
    // Regular=50 locked at v50 (1.54); Veteran 1.80 -> Elite 2.03 -> Legend 2.22; Unfair continuous.
    out.row.shake_bar = detail::clampf(curve3(a, 1.50f, 1.5428572f, 2.35f), 0.90f, 2.60f);
#else
    out.row.shake_bar = detail::clampf(curve3(a, 2.40f, 1.5428572f, 1.05f), 0.80f, 2.60f);
#endif
    out.row.overshoot = detail::clampf(curve3(a, 0.12f, 0.10285714f, 0.082f), 0.06f, 0.16f);
    out.row.aim_error_mult = detail::clampf(curve3(a, 1.25f, 0.89f, 0.45f), 0.25f, 1.50f);
#ifndef SKILL_MUTANT_HEAD_AIM_TOO_HIGH
    // Aim <= 50 -> 0%, Aim 92 (Legend) -> 20% (<= 22%), Aim 95 -> 22% (never aimbot).
    out.row.head_aim_pct = (a <= 50.0f) ? 0 : detail::iround(detail::clampf(curve3(a, 0.0f, 0.0f, 24.0f), 0.0f, 22.0f));
#else
    out.row.head_aim_pct = (a <= 55.0f) ? 0 : detail::iround(detail::clampf((a - 55.0f) * (40.0f / 45.0f), 0.0f, 45.0f));
#endif
    out.row.lower_aim_pct = (a >= 60.0f) ? 0 : detail::iround(detail::clampf(curve3(a, 75.0f, 10.0f, 0.0f), 0.0f, 80.0f));
    // Opening Lock-In Whiffs: kept Rookie->Regular (Regular=50 locked at 14 u / 290 ms), trimmed Veteran,
    // stripped completely on Elite+ (Aim >= 78) and Unfair.
    out.row.miss_side_u = (a >= 78.0f) ? 0.0f : detail::clampf(curve3(a, 29.0f, 14.0f, 0.0f), 0.0f, 32.0f);
    out.row.miss_walk_ms = (a >= 78.0f) ? 0 : detail::iround(detail::clampf(curve3(a, 820.0f, 290.0f, 0.0f), 80.0f, 850.0f));

    // Habits: crosshair droop, after-fire tail, gun-up pre-ADS threshold, tactical low-cover & corners.
    out.row.droop_deg = detail::clampf(curve3(h, 8.0f, 0.0f, 0.0f), 0.0f, 10.0f);
    out.shoot_after_ms = detail::iround(detail::clampf(curve3(h, 800.0f, 500.0f, 200.0f), 100.0f, 2500.0f));
    out.pre_ads_min_prob = detail::clampf(curve3(h, 0.99f, 0.68f, 0.24f), 0.15f, 1.0f);
    out.row.tact_lowcover = detail::iround(detail::clampf(curve3(h, 0.0f, 50.0f, 100.0f), 0.0f, 100.0f));
    out.row.tact_corners = detail::iround(detail::clampf(curve3(h, 0.0f, 50.0f, 100.0f), 0.0f, 100.0f));

    // Game sense: memory, FOV, sight range, distance notice dial, covered paths & off-angles.
    // Aim owns cook_margin_s; Regular=50 stays anchored at 0.64 s.
    out.remember_ms = detail::iround(detail::clampf(curve3(g, 1400.0f, 3000.0f, 6500.0f), 800.0f, 10000.0f));
    out.fov_cos = detail::clampf(curve3(g, 0.65f, 0.55f, 0.42f), 0.25f, 0.85f);
    out.dist_start_u = detail::iround(detail::clampf(curve3(g, 1400.0f, 3350.0f, 9000.0f), 800.0f, 15000.0f));
    out.dist_max_u = detail::iround(detail::clampf(curve3(g, 2800.0f, 5000.0f, 13000.0f), 1500.0f, 20000.0f));
    out.row.cook_margin_s = detail::clampf(curve3(a, 0.85f, 0.64f, 0.38f), 0.35f, 0.90f);
    // Open-lane distance notice tax: tighten Veteran/Elite/Legend when !calm_feet; Unc (calm_feet) stays locked at 140/450 ms.
    const float ds_rate_v100 = prof.calm_feet ? 120.0f : 70.0f;
    const float ds_cap_v100  = prof.calm_feet ? 378.0f : 230.0f;
    out.row.dist_slow_ms_per_1000u = detail::iround(detail::clampf(curve3(g, 482.5f, 320.0f, ds_rate_v100), 0.0f, 520.0f));
    out.row.dist_slow_cap_ms = detail::iround(detail::clampf(curve3(g, 1600.0f, 1100.0f, ds_cap_v100), 0.0f, 1700.0f));
    out.row.tact_covpath = detail::iround(detail::clampf(curve3(g, 0.0f, 45.0f, 100.0f), 0.0f, 100.0f));
    out.row.tact_offangle = detail::iround(detail::clampf(curve3(g, 0.0f, 30.0f, 95.0f), 0.0f, 100.0f));

    // Steadiness: fight-to-fight wait variation & occasional slow wait.
    out.row.wait_spread_pct = detail::iround(detail::clampf(curve3(st, 34.0f, 18.0f, 6.0f), 0.0f, 45.0f));
    out.row.slow_chance_pct = detail::iround(detail::clampf(curve3(st, 20.0f, 14.0f, 6.0f), 0.0f, 35.0f));

    // Explicit behavioral flags from BotSkillProfile.
    out.calm_feet = prof.calm_feet;
    out.no_corner_jump = prof.calm_feet;
    out.never_tilts = prof.never_tilts;
    out.whiskey_sway = prof.whiskey_sway;
    out.unc_roster = prof.unc_roster;
    out.unfair_override = prof.unfair_override;
    out.limits = Limits{true, first_floor, re_floor};

    // Unfair explicit unclamped override path (~150-200 ms first-shot, notice ~50-60 ms,
    // instant hip-to-ADS, 0 overshoot/lift delays, continuous ranged fire, honest FOV/LOS senses).
#ifndef SKILL_MUTANT_UNFAIR_STILL_CLAMPED
    if (prof.unfair_override) {
        out.limits = Limits{false, 200, 150};
        out.init_react_ms = 55;
        out.ready_react_ms = 50;
        out.aim_time_s = 0.05f;
        out.row.share = 1.0f;
        out.row.turn_deg_s = 680.0f;
        out.row.comfort_deg = 0.0f;
        out.row.comfort_cap = 0.0f;
        out.row.aim_error_mult = 0.0f;
        out.row.pull_gain = 0.98f;
        out.row.pull_delay_s = 0.06f;
        out.row.shake_bar = 99.0f;
        out.row.overshoot = 0.0f;
        out.row.semi_floor_ms = 120;
        out.row.kill_lo_ms = 100;
        out.row.kill_hi_ms = 150;
        out.row.held_corner_pct = 100;
        out.row.held_corner_min_ms = 50;
        out.row.wait_spread_pct = 0;
        out.row.slow_chance_pct = 0;
        out.row.dist_slow_ms_per_1000u = 0;
        out.row.dist_slow_cap_ms = 0;
        out.row.head_aim_pct = 35;
        out.row.lower_aim_pct = 0;
        out.row.miss_side_u = 0.0f;
        out.row.miss_walk_ms = 0;
        out.row.cook_margin_s = 0.35f;
    }
#endif
    return out;
}

// Backwards-compatible entry point: matches named preset flags when `name` resolves to a known preset,
// or derives fallback flags for arbitrary custom FiveSkills sliders.
inline Stage1LevelOut eval_five_skills(const char* name, const FiveSkills& sk) noexcept {
    BotSkillProfile prof{};
    prof.reflexes = sk.reflexes;
    prof.aim = sk.aim;
    prof.habits = sk.habits;
    prof.game_sense = sk.game_sense;
    prof.steadiness = sk.steadiness;
    if (const LadderRow* preset = find_preset(name); preset != nullptr) {
        prof.preset = preset->preset;
        prof.calm_feet = preset->calm_feet;
        prof.never_tilts = preset->never_tilts;
        prof.whiskey_sway = preset->whiskey_sway;
        prof.unc_roster = preset->unc_roster;
        prof.unfair_override = preset->unfair_override;
    } else {
        prof.calm_feet = (sk.habits >= 90.0f && sk.reflexes <= 45.0f);
        prof.never_tilts = (sk.steadiness >= 94.0f);
    }
    return eval_profile(name, prof);
}

// ---- v3.2 Core Helpers: rat/coward pre_ads fix, soft personality tier-envelope clamps (Actual Bot exempt),
// whiskey_sway, yaw-first Ready + Alert predicates, and Unc Battledad roster weighting.

inline bool is_actual_bot(const char* person_name) noexcept {
    return person_name != nullptr && detail::ascii_ieq(person_name, "bot");
}

// Rat & coward default pre_ads = true (legacy Sheet::persons stays bit-exact with legacy planner).
inline bool person_pre_ads_v32(const PersonRow& person) noexcept {
    return person.pre_ads || detail::ascii_ieq(person.name, "rat") || detail::ascii_ieq(person.name, "coward");
}

// Soft human tier-envelope bounds for personality combat modifiers.
// Prevents a Rookie Sweat from tracking/flicking like a Legend while keeping full archetype contrast alive.
// Actual Bot ("bot", id 7) is EXPLICITLY EXEMPT from the floor clamp so it stays comedic on every tier.
struct TierEnvelope {
    float lag_min_s = 0.055f;       // fastest tracking lag allowed at this Aim tier (ceiling clamp)
    float lag_max_s = 0.180f;       // slowest tracking lag allowed (floor clamp; Actual Bot exempt)
    float turn_min_deg_s = 160.0f;  // slowest turn speed (floor clamp; Actual Bot exempt)
    float turn_max_deg_s = 680.0f;  // fastest turn speed (ceiling clamp)
    float follow_speed_min = 0.80f; // slowest spring follow (floor clamp; Actual Bot exempt)
    float follow_speed_max = 1.25f; // fastest spring follow (ceiling clamp)
    float flick_time_min = 0.84f;   // snappiest flick multiplier (ceiling clamp)
    float flick_time_max = 1.15f;   // slowest flick multiplier (floor clamp; Actual Bot exempt)
    float react_mult_min = 0.78f;   // fastest reaction multiplier (ceiling clamp)
    float react_mult_max = 1.25f;   // slowest reaction multiplier (floor clamp; Actual Bot exempt)
    float aim_mult_min = 0.78f;     // fastest script aim_time multiplier (ceiling clamp)
    float aim_mult_max = 1.30f;     // slowest script aim_time multiplier (floor clamp; Actual Bot exempt)
};

inline TierEnvelope tier_envelope(const BotSkillProfile& prof, float level_turn_deg_s) noexcept {
    TierEnvelope env{};
    const float a = prof.aim;
    const float r = prof.reflexes;
    env.lag_min_s = detail::clampf(curve3(a, 0.120f, 0.086f, 0.060f), 0.055f, 0.135f);
    env.lag_max_s = detail::clampf(curve3(a, 0.175f, 0.160f, 0.145f), 0.130f, 0.185f);
    const float human_turn_cap = prof.unfair_override ? 680.0f : 560.0f;
    env.turn_min_deg_s = detail::clampf(level_turn_deg_s * 0.82f, 120.0f, human_turn_cap);
    env.turn_max_deg_s = detail::clampf(level_turn_deg_s * 1.14f, 120.0f, human_turn_cap);
    env.follow_speed_min = detail::clampf(curve3(a, 0.82f, 0.84f, 0.86f), 0.75f, 0.95f);
    env.follow_speed_max = detail::clampf(curve3(a, 1.04f, 1.15f, 1.22f), 1.02f, 1.25f);
    env.flick_time_min = detail::clampf(curve3(r, 0.98f, 0.90f, 0.85f), 0.82f, 1.00f);
    env.flick_time_max = detail::clampf(curve3(r, 1.16f, 1.12f, 1.08f), 1.04f, 1.20f);
    env.react_mult_min = detail::clampf(curve3(r, 0.90f, 0.84f, 0.78f), 0.75f, 0.95f);
    env.react_mult_max = detail::clampf(curve3(r, 1.28f, 1.22f, 1.18f), 1.10f, 1.35f);
    env.aim_mult_min = detail::clampf(curve3(a, 0.90f, 0.82f, 0.76f), 0.72f, 0.95f);
    env.aim_mult_max = detail::clampf(curve3(a, 1.32f, 1.24f, 1.18f), 1.10f, 1.40f);
    return env;
}

// Clamps a personality's react_mult to the tier envelope (Actual Bot exempt from slow max; Unfair exempt from fast min).
inline float personality_react_mult(const BotSkillProfile& prof, float level_turn_deg_s,
                                    float raw_react_mult, bool is_actual_bot_person) noexcept {
    float rm = raw_react_mult;
#ifndef SKILL_MUTANT_NO_TIER_ENVELOPE
    const TierEnvelope env = tier_envelope(prof, level_turn_deg_s);
    if (!prof.unfair_override && rm < env.react_mult_min) rm = env.react_mult_min;
    if (!is_actual_bot_person && rm > env.react_mult_max) rm = env.react_mult_max;
#else
    (void)prof;
    (void)level_turn_deg_s;
    (void)is_actual_bot_person;
#endif
    return rm;
}

inline std::int32_t personality_ready_react_ms(const Stage1LevelOut& lv, float raw_react_mult,
                                               bool is_actual_bot_person) noexcept {
#ifdef SKILL_MUTANT_READY_IGNORES_PERSON_REACT
    (void)raw_react_mult;
    (void)is_actual_bot_person;
    return lv.ready_react_ms;
#else
    const float rm = personality_react_mult(lv.profile, lv.row.turn_deg_s, raw_react_mult, is_actual_bot_person);
    return limited_wait_ms(lv.limits, static_cast<std::int32_t>(static_cast<float>(lv.ready_react_ms) * rm), false);
#endif
}

// Builds a full v3.2 Block from BotSkillProfile + PersonRow with rat/coward pre_ads fix, Unc calm_feet,
// Unfair unclamped override, and soft personality tier-envelope clamps (Actual Bot exempt from floor clamp).
inline Block work_out_profile(const Stage1LevelOut& lv, const PersonRow& person) noexcept {
    Block b = work_out(lv.row, person);
    b.pre_ads = person_pre_ads_v32(person);
    if (lv.calm_feet) {
        b.midair_ads = false;
    }
    const bool exempt_floor =
#ifndef SKILL_MUTANT_CLAMPS_ACTUAL_BOT
        is_actual_bot(person.name);
#else
        false;
#endif
#ifndef SKILL_MUTANT_NO_TIER_ENVELOPE
    const TierEnvelope env = tier_envelope(lv.profile, lv.row.turn_deg_s);
    if (!lv.unfair_override) {
        // Ceiling clamp (prevents Rookie Sweat from tracking/snapping like Legend).
        if (b.lag_s < env.lag_min_s) b.lag_s = env.lag_min_s;
        if (b.turn_deg_s > env.turn_max_deg_s) b.turn_deg_s = env.turn_max_deg_s;
        if (b.follow_speed > env.follow_speed_max) b.follow_speed = env.follow_speed_max;
        if (b.flick_time < env.flick_time_min) b.flick_time = env.flick_time_min;
    }
    if (!exempt_floor) {
        // Floor clamp (keeps normal slow archetypes within tier band; Actual Bot stays comedically bad!).
        if (b.lag_s > env.lag_max_s) b.lag_s = env.lag_max_s;
        if (b.turn_deg_s < env.turn_min_deg_s) b.turn_deg_s = env.turn_min_deg_s;
        if (b.follow_speed < env.follow_speed_min) b.follow_speed = env.follow_speed_min;
        if (b.flick_time > env.flick_time_max) b.flick_time = env.flick_time_max;
    }
#else
    (void)exempt_floor;
#endif
    return b;
}

// New v3.2 Unc mechanic: gentle first-shot whiskey sway + slightly late initial turn (zero effect when flag is false).
struct WhiskeySwayOut {
    float yaw_offset_deg = 0.0f;
    float pitch_offset_deg = 0.0f;
    float turn_lag_add_s = 0.0f;
};

inline WhiskeySwayOut eval_whiskey_sway(bool whiskey_sway, std::int32_t engaged_ms, std::uint32_t seed) noexcept {
    WhiskeySwayOut out{};
#ifdef SKILL_MUTANT_NO_WHISKEY_SWAY
    (void)whiskey_sway; (void)engaged_ms; (void)seed;
    return out;
#else
    if (!whiskey_sway) return out;
    out.turn_lag_add_s = 0.035f;  // subtle 35 ms battledad initial wrist inertia
    const float t_ms = detail::clampf(static_cast<float>(engaged_ms), 0.0f, 400.0f);
    const float env = 1.0f - (t_ms / 400.0f);
    if (env <= 0.0f) return out;
    const std::uint32_t h1 = (seed ^ (seed >> 16)) * 0x45d9f3bu;
    const std::uint32_t h2 = (h1 ^ (h1 >> 16)) * 0x45d9f3bu;
    const float sign_y = ((h1 & 1u) != 0u) ? 1.0f : -1.0f;
    const float sign_p = ((h2 & 1u) != 0u) ? 1.0f : -1.0f;
    const float phase = static_cast<float>(h1 & 0xFFu) * (6.2831853f / 255.0f) + (t_ms * 0.009f);
    const float amp_y = 0.45f + 0.30f * (static_cast<float>((h1 >> 8) & 0xFFu) / 255.0f);   // 0.45..0.75 deg
    const float amp_p = 0.18f + 0.17f * (static_cast<float>((h2 >> 8) & 0xFFu) / 255.0f);   // 0.18..0.35 deg
    out.yaw_offset_deg = sign_y * amp_y * env * (0.65f + 0.35f * std::cos(phase));
    out.pitch_offset_deg = sign_p * amp_p * env * (0.60f + 0.40f * std::sin(phase));
    return out;
#endif
}

// Yaw-first Ready + Alert helper predicates:
// Horizontal yaw cone (~24 deg) + generous vertical pitch room (~42 deg) fixes close doorways, stairs, and 2nd-story
// windows. Flanks and quiet feet ALWAYS pay full Surprised wait.
enum class ReadinessState : std::uint8_t {
    kSurprised = 0,
    kAlert = 1,
    kFullReady = 2,
};

constexpr float kReadyMaxYawDeg = 24.0f;
constexpr float kReadyMaxPitchDeg = 42.0f;
constexpr float kReadyMinAdsFrac = 0.80f;

struct ReadyCheckIn {
    bool has_honest_cue = false;      // belief choke, footstep/doorway cue, briefcase/defuse, off-angle, buddy trade
    float focus_yaw_deg = 0.0f;
    float focus_pitch_deg = 0.0f;
    float enemy_yaw_deg = 0.0f;
    float enemy_pitch_deg = 0.0f;
    float ads_frac = 0.0f;
    bool hipfire_steady = false;      // Akimbo / close Shotgun ambush steady on choke
    bool jump_peek_focused = false;   // deliberate mid-air corner jump-peek snapped onto expected focus
    bool raising_or_turning = false;  // turning/raising gun toward fresh honest cue before ADS finishes
    bool calm_feet = false;           // Unc calm_feet flag
};

inline ReadinessState classify_readiness(const ReadyCheckIn& in) noexcept {
    if (!in.has_honest_cue) return ReadinessState::kSurprised;
    const float dyaw = std::fabs(detail::wrap_deg_180(in.enemy_yaw_deg - in.focus_yaw_deg));
    const float dpitch = std::fabs(in.enemy_pitch_deg - in.focus_pitch_deg);
#ifndef SKILL_MUTANT_READY_IGNORES_YAW_FIRST
    if (dyaw > kReadyMaxYawDeg || dpitch > kReadyMaxPitchDeg) return ReadinessState::kSurprised;
#else
    if (std::sqrt(dyaw * dyaw + dpitch * dpitch) > 18.0f) return ReadinessState::kSurprised;
#endif
    const bool gun_ready = (in.ads_frac >= kReadyMinAdsFrac) || in.hipfire_steady ||
                           (in.jump_peek_focused && !in.calm_feet);
    if (gun_ready) return ReadinessState::kFullReady;
    if (in.raising_or_turning) return ReadinessState::kAlert;
    return ReadinessState::kSurprised;
}

inline ReadinessState classify_readiness_pts(float eye_x, float eye_y, float eye_z,
                                             float focus_x, float focus_y, float focus_z,
                                             float enemy_x, float enemy_y, float enemy_z,
                                             bool has_honest_cue, float ads_frac, bool hipfire_steady,
                                             bool jump_peek_focused, bool raising_or_turning,
                                             bool calm_feet = false) noexcept {
    constexpr float kRad2Deg = 180.0f / 3.14159265f;
    const float fdx = focus_x - eye_x, fdy = focus_y - eye_y, fdz = focus_z - eye_z;
    const float edx = enemy_x - eye_x, edy = enemy_y - eye_y, edz = enemy_z - eye_z;
    const float fxy = std::sqrt(fdx * fdx + fdy * fdy);
    const float exy = std::sqrt(edx * edx + edy * edy);
    if (fxy < 1.0f || exy < 1.0f) return ReadinessState::kSurprised;
    ReadyCheckIn in{};
    in.has_honest_cue = has_honest_cue;
    in.focus_yaw_deg = std::atan2(fdy, fdx) * kRad2Deg;
    in.focus_pitch_deg = std::atan2(fdz, fxy) * kRad2Deg;
    in.enemy_yaw_deg = std::atan2(edy, edx) * kRad2Deg;
    in.enemy_pitch_deg = std::atan2(edz, exy) * kRad2Deg;
    in.ads_frac = ads_frac;
    in.hipfire_steady = hipfire_steady;
    in.jump_peek_focused = jump_peek_focused;
    in.raising_or_turning = raising_or_turning;
    in.calm_feet = calm_feet;
    return classify_readiness(in);
}

inline std::int32_t readiness_wait_ms(ReadinessState state, std::int32_t surprised_ms, std::int32_t ready_ms,
                                      const Limits& limits) noexcept {
    std::int32_t base = surprised_ms;
    if (state == ReadinessState::kFullReady) {
        base = ready_ms;
    } else if (state == ReadinessState::kAlert) {
        base = (surprised_ms + ready_ms) / 2;
    }
    return limited_wait_ms(limits, base, false);
}

// Unc Battledad Roster Nudge:
// Grounded dad-loadout roles (Rifleman, Marksman, Heavy, Camper, Sniper, Teamplayer, Demolitionist, Lurker, Rat)
// get heavy weight (4); hyper-zoomer one-offs (Quickscoper, Rambo, Streamer, Gremlin, Femboy) are excluded (0)
// unless a personality is explicitly forced.
inline bool is_unc_battledad_arch(std::size_t archetype_id) noexcept {
    switch (archetype_id) {
        case 1u:   // camper
        case 2u:   // sniper
        case 4u:   // demolitionist
        case 8u:   // teamplayer
        case 13u:  // rifleman
        case 14u:  // lurker
        case 16u:  // heavy
        case 17u:  // marksman
        case 18u:  // rat
            return true;
        default:
            return false;
    }
}

inline bool is_unc_excluded_arch(std::size_t archetype_id) noexcept {
    switch (archetype_id) {
        case 3u:   // quickscoper
        case 5u:   // rambo
        case 11u:  // streamer
        case 12u:  // gremlin
        case 19u:  // femboy
            return true;
        default:
            return false;
    }
}

inline int unc_roster_weight(std::size_t archetype_id, bool unc_roster) noexcept {
    if (archetype_id >= kPersonalities) return 0;
    if (!unc_roster) return 1;
#ifdef SKILL_MUTANT_UNC_ROSTER_ALLOWS_ZOOMERS
    return is_unc_battledad_arch(archetype_id) ? 4 : 1;
#else
    if (is_unc_excluded_arch(archetype_id)) return 0;
    return is_unc_battledad_arch(archetype_id) ? 4 : 1;
#endif
}

// ---- Shared Pure curve3 Consumer Pull Helpers (Regular=50 anchored at v50) ----

// 1. Reload habit: kTopUpQuietMs (botnav_brain.hpp:219). Rookie ~300 ms compulsive post-kill reload -> Regular 2800 ms -> Legend/Unc ~4200 ms.
inline std::int32_t top_up_quiet_ms(float habits) noexcept {
#ifdef SKILL_MUTANT_TOPUP_FLAT
    (void)habits;
    return 3000;
#else
    return detail::iround(detail::clampf(curve3(habits, -480.0f, 2800.0f, 4350.0f), 250.0f, 4500.0f));
#endif
}

// 2. GSC Radar help_dist (UAV awareness: ~500 u Rookie -> 1200 u Regular -> ~2400 u Legend/Unc).
inline std::int32_t radar_help_dist_u(float game_sense) noexcept {
    return detail::iround(detail::clampf(curve3(game_sense, 325.0f, 1200.0f, 2530.0f), 300.0f, 2600.0f));
}

// 3. Noise v2 Real Ears steps_range multiplier (~0.60x Rookie -> 1.00x Regular -> ~1.27x Legend; Unc calm_feet locked at ~1.15x).
inline float ear_steps_range_mult(float game_sense, bool calm_feet = false) noexcept {
    const float v100 = calm_feet ? 1.17f : 1.30f;
    const float hi   = calm_feet ? 1.20f : 1.30f;
    return detail::clampf(curve3(game_sense, 0.50f, 1.00f, v100), 0.50f, hi);
}

// 4. Sky Shadow Map & Sky Shelter helpers.
struct SkySkillParams {
    float notice_delay_s = 3.50f;
    float shelter_willingness_01 = 0.65f;
    float lookahead_3s_weight_01 = 0.35f;
    float roof_pref_weight_01 = 0.60f;
};

inline SkySkillParams sky_skill_params(float game_sense) noexcept {
    SkySkillParams out{};
    out.notice_delay_s = detail::clampf(curve3(game_sense, 6.00f, 3.50f, 1.85f), 1.80f, 6.50f);
    out.shelter_willingness_01 = detail::clampf(curve3(game_sense, 0.10f, 0.65f, 1.00f), 0.05f, 1.00f);
    out.lookahead_3s_weight_01 = detail::clampf(curve3(game_sense, 0.00f, 0.35f, 1.00f), 0.00f, 1.00f);
    out.roof_pref_weight_01 = detail::clampf(curve3(game_sense, 0.15f, 0.60f, 1.00f), 0.10f, 1.00f);
    return out;
}

// 5. S&D 1v1 fake-defuse probability (0% Rookie -> 12% Regular -> ~30% Legend/Unc).
inline std::int32_t sd_fake_defuse_pct(float game_sense) noexcept {
    return detail::iround(detail::clampf(curve3(game_sense, -3.0f, 12.0f, 32.0f), 0.0f, 35.0f));
}

// 6. 1-Slot Killer-Spot Memory TTL & repeat threshold (0 Rookie -> 45 s Regular/Legend/Unc).
struct KillerSpotParams {
    std::int32_t ttl_s = 45;
    std::int32_t deaths_to_trigger = 2;  // 0 = disabled
};

inline KillerSpotParams killer_spot_params(float game_sense) noexcept {
    KillerSpotParams out{};
    // deaths_to_trigger = 2 across ALL difficulties, ttl 0..45 s (never 1-death spawn hijack)
    out.ttl_s = detail::iround(detail::clampf(curve3(game_sense, -10.0f, 30.0f, 45.0f), 0.0f, 45.0f));
    out.deaths_to_trigger = (out.ttl_s <= 0) ? 0 : 2;
    return out;
}

// 7. Killstreak laptop wall-cover & crouch/prone tuck.
struct LaptopCoverParams {
    float seek_wall_01 = 0.70f;
    float crouch_tuck_01 = 0.65f;
    float prone_tuck_01 = 0.25f;
};

inline LaptopCoverParams laptop_cover_params(float habits) noexcept {
    LaptopCoverParams out{};
    out.seek_wall_01 = detail::clampf(curve3(habits, 0.00f, 0.70f, 1.00f), 0.00f, 1.00f);
    out.crouch_tuck_01 = detail::clampf(curve3(habits, 0.00f, 0.65f, 1.00f), 0.00f, 1.00f);
    out.prone_tuck_01 = detail::clampf(curve3(habits, 0.00f, 0.25f, 0.90f), 0.00f, 1.00f);
    return out;
}

// 8. Killstreak remote-ride skill parameters (unified with remote_speed).
struct RideSkillParams {
    std::int32_t notice_ms = 650;
    float max_deg_s = 95.0f;
    float lead_01 = 0.55f;
    float remote_speed = 0.95f;
};

inline RideSkillParams ride_skill_params(float reflexes, float aim, bool unfair_override = false) noexcept {
    RideSkillParams out{};
    if (unfair_override) {
        out.notice_ms = 200;
        out.max_deg_s = 160.0f;
        out.lead_01 = 1.00f;
        out.remote_speed = 1.35f;
        return out;
    }
    const float notice_sk = 0.70f * reflexes + 0.30f * aim;  // blends reflexes + familiarity; 50/50 -> 50 exact!
    out.notice_ms = detail::iround(detail::clampf(curve3(notice_sk, 1150.0f, 650.0f, 320.0f), 250.0f, 1200.0f));
    out.max_deg_s = detail::clampf(curve3(aim, 55.0f, 95.0f, 145.0f), 45.0f, 160.0f);
    out.lead_01 = detail::clampf(curve3(aim, 0.10f, 0.55f, 0.96f), 0.05f, 1.00f);
    out.remote_speed = detail::clampf(curve3(aim, 0.60f, 0.95f, 1.25f), 0.55f, 1.35f);
    return out;
}

// 9. Quiet Approaches (botnav_quiet_approach.hpp: Sprint-Drop, doorway ADS-Pie, S&D crouch).
struct QuietApproachParams {
    float adoption_01 = 0.55f;
    float sprint_drop_dist_u = 320.0f;
    float ads_pie_dist_u = 100.0f;
    std::int32_t sd_crouch_max_ms = 1500;
};

inline QuietApproachParams quiet_approach_params(float habits, bool calm_feet = false) noexcept {
    QuietApproachParams out{};
    // Non-calm_feet tiers plateau at ~0.72 adoption / ~360 u sprint-drop on Legend so upper-tier lobbies
    // stay brisk, while Unc (calm_feet == true) keeps full ~0.95 adoption / ~420 u methodical slicing.
    const float adopt_v100 = calm_feet ? 1.00f : 0.74f;
    const float drop_v100  = calm_feet ? 430.0f : 365.0f;
    out.adoption_01 = detail::clampf(curve3(habits, 0.00f, 0.55f, adopt_v100), 0.00f, 1.00f);
    out.sprint_drop_dist_u = detail::clampf(curve3(habits, 120.0f, 320.0f, drop_v100), 100.0f, 450.0f);
    out.ads_pie_dist_u = detail::clampf(curve3(habits, 0.0f, 100.0f, 155.0f), 0.0f, 160.0f);
    out.sd_crouch_max_ms = detail::iround(detail::clampf(curve3(habits, 0.0f, 1500.0f, 2500.0f), 0.0f, 2500.0f));
    return out;
}

// 10. Native Grenades & Infected Kit (botnav_offhand.hpp).
struct OffhandSkillParams {
    std::int32_t evasion_delay_ms = 400;
    float throwback_rate_01 = 0.40f;
    float cook_margin_s = 0.64f;
    float flush_rate_01 = 0.50f;
    float knife_lead_01 = 0.60f;
};

inline OffhandSkillParams offhand_skill_params(float reflexes, float aim, float game_sense,
                                               bool unfair_override = false) noexcept {
    OffhandSkillParams out{};
    out.evasion_delay_ms = unfair_override ? 100 : detail::iround(detail::clampf(curve3(reflexes, 850.0f, 400.0f, 180.0f), 150.0f, 900.0f));
    out.throwback_rate_01 = unfair_override ? 0.95f : detail::clampf(curve3(reflexes, 0.05f, 0.40f, 0.85f), 0.00f, 0.95f);
    out.cook_margin_s = unfair_override ? 0.35f : detail::clampf(curve3(aim, 0.85f, 0.64f, 0.38f), 0.35f, 0.90f);
    out.flush_rate_01 = detail::clampf(curve3(game_sense, 0.05f, 0.50f, 0.92f), 0.00f, 0.95f);
    out.knife_lead_01 = unfair_override ? 1.00f : detail::clampf(curve3(aim, 0.15f, 0.60f, 0.95f), 0.10f, 1.00f);
    return out;
}

// 11. Event-Driven Buddy Teamwork (botnav_buddy.hpp: 4 s Trade Swing + Objective Overwatch).
struct BuddySkillParams {
    std::int32_t trade_delay_ms = 500;
    float trade_rate_01 = 0.60f;
    float overwatch_rate_01 = 0.55f;
};

inline BuddySkillParams buddy_skill_params(float game_sense, bool calm_feet = false) noexcept {
    BuddySkillParams out{};
    const float delay_v100 = calm_feet ? 180.0f : 120.0f;
    out.trade_delay_ms = detail::iround(detail::clampf(curve3(game_sense, 1100.0f, 500.0f, delay_v100), 150.0f, 1200.0f));
    out.trade_rate_01 = detail::clampf(curve3(game_sense, 0.10f, 0.60f, 0.95f), 0.05f, 1.00f);
    out.overwatch_rate_01 = detail::clampf(curve3(game_sense, 0.10f, 0.55f, 0.95f), 0.05f, 1.00f);
    return out;
}

// 12. Equipment, Mines, C4 & Betty Crouch-Duck (_bot_streaks.gsc / _bot_episode.gsc).
struct EquipmentSkillParams {
    float betty_duck_rate_01 = 0.65f;
    std::int32_t betty_duck_delay_ms = 220;
    float hazard_spot_range_u = 220.0f;
    float equip_deploy_rate_01 = 0.55f;
    std::int32_t c4_detonate_delay_ms = 350;
};

inline EquipmentSkillParams equipment_skill_params(float reflexes, float habits, float game_sense,
                                                   bool unfair_override = false) noexcept {
    EquipmentSkillParams out{};
    const float betty_sk = 0.55f * reflexes + 0.45f * habits;  // Unc anticipation lifts Betty duck cleanly; 50/50 -> 50 exact!
    out.betty_duck_rate_01 = unfair_override ? 1.00f : detail::clampf(curve3(betty_sk, 0.05f, 0.65f, 0.98f), 0.05f, 1.00f);
    out.betty_duck_delay_ms = unfair_override ? 50 : detail::iround(detail::clampf(curve3(betty_sk, 480.0f, 220.0f, 90.0f), 80.0f, 500.0f));
    out.hazard_spot_range_u = detail::clampf(curve3(game_sense, 90.0f, 220.0f, 380.0f), 80.0f, 400.0f);
    out.equip_deploy_rate_01 = detail::clampf(curve3(game_sense, 0.10f, 0.55f, 0.95f), 0.05f, 1.00f);
    out.c4_detonate_delay_ms = unfair_override ? 100 : detail::iround(detail::clampf(curve3(reflexes, 750.0f, 350.0f, 180.0f), 150.0f, 800.0f));
    return out;
}

// 13. Weapon Handling, Secondary Swaps, Riot Shield Crouch-Advance & Underbarrels.
struct WeaponHandlingParams {
    std::int32_t swap_delay_ms = 350;
    float shield_crouch_rate_01 = 0.65f;
    float underbarrel_rate_01 = 0.55f;
};

inline WeaponHandlingParams weapon_handling_params(float habits) noexcept {
    WeaponHandlingParams out{};
    out.swap_delay_ms = detail::iround(detail::clampf(curve3(habits, 950.0f, 350.0f, 100.0f), 80.0f, 1000.0f));
    out.shield_crouch_rate_01 = detail::clampf(curve3(habits, 0.15f, 0.65f, 0.98f), 0.10f, 1.00f);
    out.underbarrel_rate_01 = detail::clampf(curve3(habits, 0.10f, 0.55f, 0.92f), 0.05f, 1.00f);
    return out;
}

// 14. Elevated Vantages, Smoke Tactics, Fight Legs, and Class Changes / Sky Guns.
struct VantageSkillParams {
    float sill_duck_rate_01 = 0.55f;
    float seek_rate_01 = 0.50f;
};
inline VantageSkillParams vantage_skill_params(float habits, float game_sense) noexcept {
    return VantageSkillParams{detail::clampf(curve3(habits, 0.08f, 0.55f, 0.95f), 0.05f, 1.00f),
                              detail::clampf(curve3(game_sense, 0.05f, 0.50f, 0.92f), 0.05f, 1.00f)};
}

struct SmokeSkillParams {
    std::int32_t rear_exit_delay_ms = 450;
    float throw_rate_01 = 0.55f;
};
inline SmokeSkillParams smoke_skill_params(float habits, float game_sense) noexcept {
    return SmokeSkillParams{detail::iround(detail::clampf(curve3(habits, 1100.0f, 450.0f, 150.0f), 120.0f, 1200.0f)),
                            detail::clampf(curve3(game_sense, 0.10f, 0.55f, 0.92f), 0.05f, 1.00f)};
}

struct FightLegsSkillParams {
    float strafe_rate_01 = 0.60f;
    bool allow_jump_spam = true;
};
inline FightLegsSkillParams fight_legs_skill_params(float habits, float aim, bool calm_feet) noexcept {
    const float sk = 0.60f * habits + 0.40f * aim;
    return FightLegsSkillParams{detail::clampf(curve3(sk, 0.12f, 0.60f, 0.95f), 0.08f, 1.00f), !calm_feet};
}

struct RekitSkillParams {
    float counter_rekit_rate_01 = 0.50f;
    float sky_swap_rate_01 = 0.55f;
};
inline RekitSkillParams rekit_skill_params(float game_sense) noexcept {
    return RekitSkillParams{detail::clampf(curve3(game_sense, 0.00f, 0.50f, 0.92f), 0.00f, 0.95f),
                            detail::clampf(curve3(game_sense, 0.10f, 0.55f, 0.95f), 0.05f, 1.00f)};
}

// ---- Human-Fair Senses, Pub-Lobby Comms & Human Gunplay Pure curve3 Helpers ----

inline float pre_ads_min_prob_for(float habits) noexcept {
    return detail::clampf(curve3(habits, 0.99f, 0.68f, 0.24f), 0.15f, 1.0f);
}

// 15. Center-to-edge peripheral notice multiplier at outer FOV edge (1.0x on Unfair; Unc calm_feet locked at 1.52x).
inline float peripheral_edge_mult(float game_sense, bool unfair_override = false, bool calm_feet = false) noexcept {
    if (unfair_override) return 1.0f;
    const float v100 = calm_feet ? 1.45f : 1.15f;
    const float lo   = calm_feet ? 1.0f  : 1.15f;
    return detail::clampf(curve3(game_sense, 2.70f, 2.20f, v100), lo, 3.0f);
}

// 16. Head-only / tiny silhouette notice multiplier beyond 600 u (1.0x on Unfair).
constexpr float kHeadOnlyNoticeMinDistU = 600.0f;
constexpr float kHeadOnlyNoticeMult = 1.60f;
inline float head_only_notice_mult(bool unfair_override = false) noexcept {
    return unfair_override ? 1.0f : kHeadOnlyNoticeMult;
}

// 17. Pure-geometry Horizon Scan cadence (OFF on Rookie & Actual Bot; ~4.5 s Regular; ~2-3.5 s Vet+/Legend/Unc).
struct HorizonScanParams {
    bool enabled = false;
    std::int32_t interval_ms = 0;
    std::int32_t glance_ms = 550;
};
inline HorizonScanParams horizon_scan_params(float game_sense, std::size_t arch_id) noexcept {
    if (game_sense <= 15.0f || arch_id == kActualBotArchetypeId) {
        return HorizonScanParams{false, 0, 0};
    }
    HorizonScanParams out{};
    out.enabled = true;
    out.interval_ms = detail::iround(detail::clampf(curve3(game_sense, 6500.0f, 4500.0f, 1500.0f), 2000.0f, 7000.0f));
    out.glance_ms = detail::iround(detail::clampf(curve3(game_sense, 450.0f, 550.0f, 700.0f), 400.0f, 750.0f));
    return out;
}

// 18. Fair Near-Miss yaw error & distant/silenced single-snap softening (Rookie ~38, Regular 25, Legend/Unc 12, Unfair 10).
struct NearMissSkillParams {
    float yaw_error_deg = 25.0f;
    bool soften_distant_or_silenced = false;
    std::int32_t distant_extra_delay_ms = 0;
    float distant_min_u = 700.0f;
};
inline NearMissSkillParams near_miss_params(float game_sense, bool unfair_override = false) noexcept {
    if (unfair_override) {
        return NearMissSkillParams{10.0f, false, 0, 1e9f};
    }
    NearMissSkillParams out{};
    out.yaw_error_deg = detail::clampf(curve3(game_sense, 41.25f, 25.0f, 10.56f), 10.0f, 45.0f);
    out.soften_distant_or_silenced = (game_sense <= 55.0f);
    out.distant_extra_delay_ms = out.soften_distant_or_silenced
        ? detail::iround(detail::clampf(curve3(game_sense, 380.0f, 220.0f, 0.0f), 0.0f, 450.0f))
        : 0;
    out.distant_min_u = 700.0f;
    return out;
}

// 19. Pub-Lobby Comms & gunfire/skull blur/reach for push_clear & Belief filters.
// callout_ready_level: 0 = no Ready/Alert (Rookie/Casual/Regular), 1 = Alert max (Vet), 2 = Full Ready (Elite/Legend/Unc/Unfair).
struct CommsSkillParams {
    bool allow_team_callouts = true;
    float callout_max_dist_u = 600.0f;
    std::int32_t callout_delay_min_ms = 650;
    std::int32_t callout_delay_max_ms = 1050;
    float callout_blur_min_u = 100.0f;
    float callout_blur_max_u = 160.0f;
    std::uint8_t callout_ready_level = 0u;
    float shot_blur_min_u = 140.0f;
    float shot_blur_max_u = 220.0f;
    float audio_reach_u = 850.0f;
};
inline CommsSkillParams comms_skill_params(float game_sense, bool unfair_override = false,
                                           bool calm_feet = false) noexcept {
    CommsSkillParams out{};
    if (unfair_override) {
        out.allow_team_callouts = true;
        out.callout_max_dist_u = 2500.0f;
        out.callout_delay_min_ms = 150;
        out.callout_delay_max_ms = 250;
        out.callout_blur_min_u = 16.0f;
        out.callout_blur_max_u = 40.0f;
        out.callout_ready_level = 2u;
        out.shot_blur_min_u = 45.0f;
        out.shot_blur_max_u = 75.0f;
        out.audio_reach_u = 1800.0f;
        return out;
    }
    out.allow_team_callouts = (game_sense >= 40.0f);
    out.callout_max_dist_u = out.allow_team_callouts
        ? detail::clampf(curve3(game_sense, 0.0f, 600.0f, 1600.0f), 0.0f, 1600.0f)
        : 0.0f;
    const float delay_min_v100 = calm_feet ? 260.0f : 200.0f;
    out.callout_delay_min_ms = detail::iround(detail::clampf(curve3(game_sense, 1100.0f, 650.0f, delay_min_v100), 150.0f, 1200.0f));
    out.callout_delay_max_ms = detail::iround(detail::clampf(curve3(game_sense, 1600.0f, 1050.0f, 440.0f), 250.0f, 1800.0f));
    out.callout_blur_min_u = detail::clampf(curve3(game_sense, 160.0f, 100.0f, 28.0f), 16.0f, 200.0f);
    out.callout_blur_max_u = detail::clampf(curve3(game_sense, 240.0f, 160.0f, 43.0f), 32.0f, 260.0f);
    out.callout_ready_level = (game_sense >= 80.0f) ? 2u : ((game_sense >= 60.0f) ? 1u : 0u);
    out.shot_blur_min_u = detail::clampf(curve3(game_sense, 220.0f, 140.0f, 45.0f), 40.0f, 260.0f);
    out.shot_blur_max_u = detail::clampf(curve3(game_sense, 320.0f, 220.0f, 75.0f), 70.0f, 360.0f);
    out.audio_reach_u = detail::clampf(curve3(game_sense, 500.0f, 850.0f, 1650.0f), 450.0f, 1800.0f);
    return out;
}

// 20. Moving-target velocity lead scale (~35% Rookie, ~57-58% Unc/Regular, ~75-80% Veteran, ~98% Legend, 100% Unfair).
inline float aim_lead_scale(float aim, bool unfair_override = false) noexcept {
    if (unfair_override) return 1.0f;
    return detail::clampf(curve3(aim, 0.25f, 0.58f, 1.06f), 0.20f, 1.00f);
}

// 21. Universal Eager Trigger (mid-ADS fire via ads_midfire; OFF on Unc calm_feet and Unfair).
struct EagerTriggerParams {
    bool enabled = false;
    float max_dist_u = 920.0f;
    float min_ads_frac = 0.72f;
    float max_cone_deg = 12.0f;
};
inline EagerTriggerParams eager_trigger_params(float habits, float aim, std::size_t arch_id,
                                               bool calm_feet, bool unfair_override = false) noexcept {
    if (calm_feet || unfair_override) {
        return EagerTriggerParams{false, 0.0f, 1.0f, 0.0f};
    }
    const float sk = 0.50f * habits + 0.50f * aim;
    float ads_adj = 0.0f;
    float cone_adj = 0.0f;
    if (arch_id == 0u || arch_id == 5u || arch_id == 6u || arch_id == 10u ||
        arch_id == 11u || arch_id == 12u || arch_id == 15u || arch_id == 19u) {
        ads_adj = -0.07f;
        cone_adj = 1.5f;
    } else if (arch_id == 1u || arch_id == 2u || arch_id == 16u || arch_id == 17u) {
        ads_adj = 0.06f;
        cone_adj = -1.5f;
    }
    EagerTriggerParams out{};
    out.enabled = true;
    out.max_dist_u = detail::clampf(curve3(aim, 820.0f, 920.0f, 980.0f), 750.0f, 1000.0f);
    // Rookie->Regular ramps 0.65->0.72, then Veteran/Elite/Legend draw slightly earlier (0.68/0.64/0.62)
    // with a tighter cone so Regular never fires earlier in ADS than Elite/Legend!
    out.min_ads_frac = detail::clampf(curve3(sk, 0.65f, 0.72f, 0.60f) + ads_adj, 0.55f, 0.85f);
    out.max_cone_deg = detail::clampf(curve3(sk, 14.0f, 12.0f, 10.5f) + cone_adj, 9.0f, 15.0f);
    return out;
}

// 22. Opening Lock-In Whiff probability: Rookie->Regular intact, trimmed on Veteran, 0.0 on Elite+ (Aim >= 78) & Unfair.
// Weighted toward surprise / moving / hard-flick fights; much rarer on Ready held angles.
inline float opening_whiff_prob(float aim, bool is_ready_angle, bool target_moving, bool hard_flick,
                                bool unfair_override = false) noexcept {
    if (unfair_override || aim >= 78.0f) return 0.0f;
    if (aim <= 33.0f) {
        return is_ready_angle ? 0.65f : 1.0f;
    }
    float p = detail::clampf(curve3(aim, 1.0f, 0.78f, -0.60f), 0.0f, 1.0f);
    if (target_moving || hard_flick) p += 0.12f;
    if (is_ready_angle) {
        p *= 0.30f;
    }
    return detail::clampf(p, 0.0f, 1.0f);
}

// 23. Orient-only turn start fraction (legacy) + startled panic ("bad hands") helpers.
inline float orient_turn_frac(float reflexes, bool unfair_override = false) noexcept {
    if (unfair_override) return 0.25f;
    return detail::clampf(curve3(reflexes, 0.78f, 0.75f, 0.47f), 0.45f, 0.80f);
}

struct StartledPanicParams {
    bool         enabled = false;
    float        intensity_01 = 0.0f;         // Rookie / Actual Bot = 1.0, Casual = 0.40
    float        hip_chance_mult = 1.0f;      // Aggressive 1.20, Timid/Campy 0.80
    float        wiper_mult = 1.0f;           // Aggressive 1.15
    bool         undershoot_bias = false;     // Timid/Campy flinch-undershoot tint
    std::int32_t startle_surp_ms = 0;         // Rookie 520 ms, Casual 502 ms
    float        ads_delay_chance = 0.0f;     // Rookie 0.55, Casual 0.37 (tinted)
    std::int32_t ads_delay_min_ms = 0;        // Rookie 240 ms, Casual 170 ms
    std::int32_t ads_delay_max_ms = 0;        // Rookie 360 ms, Casual 260 ms
    float        panic_cone_deg = 0.0f;       // Rookie 32 deg, Casual 25 deg
    float        sniper_hip_chance = 0.0f;    // Rookie 0.30, Casual 0.18 (tinted)
    float        sniper_hip_cone_deg = 0.0f;  // Rookie 28 deg, Casual 22 deg
    float        launcher_hip_chance = 0.0f;  // Rookie 0.15, Casual 0.08 (tinted)
    float        overshoot_min = 0.0f;        // Rookie 0.30, Casual 0.23 (tinted)
    float        overshoot_max = 0.0f;        // Rookie 0.45, Casual 0.33 (tinted)
    float        overshoot_cap_deg = 0.0f;    // Rookie 24 deg, Casual 16 deg
    float        recoil_delay_add_s = 0.0f;   // Rookie +0.30 s, Casual +0.20 s
    float        semi_cd_mult = 1.0f;         // 0.65x during 650 ms panic window (>= 130 ms)
    std::int32_t panic_window_ms = 650;
    std::int32_t recoil_window_ms = 600;
};

inline StartledPanicParams startled_panic_params(float steadiness, float habits, std::size_t arch_id,
                                                 bool calm_feet, bool unfair_override) noexcept {
    (void)habits;
    StartledPanicParams out{};
    const bool is_ab = (arch_id == kActualBotArchetypeId);
    if (unfair_override || calm_feet) return out;
    if (steadiness >= 45.0f && !is_ab) return out;

    const float t = is_ab ? 1.0f : detail::clampf((45.0f - steadiness) / 25.0f, 0.0f, 1.0f);
    out.enabled = true;
    out.intensity_01 = t;

    // Personality tint: aggressive archetypes hip-dump/whip harder; timid/campy lean hesitant.
    const bool agg = (arch_id == 0u || arch_id == 5u || arch_id == 10u ||
                      arch_id == 11u || arch_id == 12u || arch_id == 19u);
    const bool timid = (arch_id == 1u || arch_id == 2u || arch_id == 9u ||
                        arch_id == 16u || arch_id == 17u);
    if (agg) {
        out.hip_chance_mult = 1.20f;
        out.wiper_mult = 1.15f;
    } else if (timid) {
        out.hip_chance_mult = 0.80f;
        out.undershoot_bias = true;
    }

    out.startle_surp_ms = detail::iround(490.0f + 30.0f * t);
    out.ads_delay_chance = detail::clampf((0.25f + 0.30f * t) * out.hip_chance_mult, 0.0f, 0.90f);
    out.ads_delay_min_ms = detail::iround(123.3333f + 116.6667f * t);
    out.ads_delay_max_ms = detail::iround(193.3333f + 166.6667f * t);
    out.panic_cone_deg = 20.3333f + 11.6667f * t;
    out.sniper_hip_chance = detail::clampf((0.10f + 0.20f * t) * out.hip_chance_mult, 0.0f, 0.50f);
    out.sniper_hip_cone_deg = 18.0f + 10.0f * t;
    out.launcher_hip_chance = detail::clampf((0.033333f + 0.116667f * t) * out.hip_chance_mult, 0.0f, 0.30f);
    out.overshoot_min = detail::clampf((0.183333f + 0.116667f * t) * out.wiper_mult, 0.15f, 0.42f);
    out.overshoot_max = detail::clampf((0.25f + 0.20f * t) * out.wiper_mult, 0.20f, 0.45f);
    out.overshoot_cap_deg = 10.6667f + 13.3333f * t;
    out.recoil_delay_add_s = 0.133333f + 0.166667f * t;
    out.semi_cd_mult = 0.65f;
    return out;
}

inline float orient_turn_frac_v2(float reflexes, float steadiness, float habits, std::size_t arch_id,
                                 bool calm_feet, bool unfair_override = false) noexcept {
    if (unfair_override) return 0.25f;
    const StartledPanicParams sp = startled_panic_params(steadiness, habits, arch_id, calm_feet, unfair_override);
    if (sp.enabled) {
        return detail::clampf(0.42f + (1.0f - sp.intensity_01) * 0.14f, 0.40f, 0.60f);
    }
    if (calm_feet) return 0.60f;
    return detail::clampf(curve3(reflexes, 0.60f, 0.58f, 0.45f), 0.45f, 0.62f);
}

// 24. Difficulty-scaled melee lunge reach, recovery, and blind-corner panic hesitation.
struct MeleeSkillParams {
    float        lunge_reach_u = 96.0f;        // ~85 u Rookie/Casual -> ~96 u Regular -> ~108-110 u Legend/Unfair
    float        crouch_prone_reach_u = 60.0f; // short non-lunge guard while crouched/prone
    std::int32_t recovery_ms = 580;            // ~650-800 ms Rookie/Casual -> ~450-500 ms Legend/Unfair
    std::int32_t panic_hesitation_ms = 200;    // ~150-250 ms blind-corner gun-to-knife hesitation (0 ms Unfair)
    float        panic_cone_deg = 14.0f;       // tighter +-14 deg blind-corner panic knife cone
};
inline MeleeSkillParams melee_skill_params(float reflexes, bool unfair_override = false) noexcept {
    MeleeSkillParams out{};
    if (unfair_override) {
        out.lunge_reach_u = 110.0f;
        out.crouch_prone_reach_u = 60.0f;
        out.recovery_ms = 450;
        out.panic_hesitation_ms = 0;
        out.panic_cone_deg = 14.0f;
        return out;
    }
    out.lunge_reach_u = detail::clampf(curve3(reflexes, 82.0f, 96.0f, 109.0f), 80.0f, 110.0f);
    out.crouch_prone_reach_u = 60.0f;
    out.recovery_ms = detail::iround(detail::clampf(curve3(reflexes, 820.0f, 580.0f, 460.0f), 450.0f, 820.0f));
    out.panic_hesitation_ms = detail::iround(detail::clampf(curve3(reflexes, 260.0f, 200.0f, 150.0f), 140.0f, 260.0f));
    out.panic_cone_deg = 14.0f;
    return out;
}

// 25. Game-Sense-scaled stillness concealment, bush-spotting reach & cone narrowing.
struct LongRangeVisionParams {
    float still_near_mult = 1.35f;        // 1000 u still/crouched drag (Regular 1.35 -> Legend ~1.15)
    float still_far_mult = 1.65f;         // 2500 u still/crouched drag (Regular 1.65 -> Legend ~1.30)
    float prone_near_mult = 1.75f;        // 1000 u prone & still drag (Regular 1.75 -> Legend ~1.32)
    float prone_far_mult = 2.20f;         // 2500 u prone & still drag (Regular 2.20 -> Legend ~1.55)
    float slow_walk_mult = 1.15f;         // 40-160 u/s slow walk drag past 1500 u (Regular 1.15 -> Legend ~1.05)
    float degraded_notice_mult = 2.00f;   // foliage degraded notice mult (Rookie-Regular 2.00 -> Legend ~1.55)
    float foliage_block_dist_u = 900.0f;  // first-spot bush concealment reach (Rookie 650, Reg 900, Legend 1575)
    float cone_narrow_start_u = 2600.0f;  // smooth center-cone narrowing start (Rookie 1800, Reg 2600, Legend 3600)
};
inline LongRangeVisionParams long_range_vision_params(float game_sense, bool unfair_override = false) noexcept {
    LongRangeVisionParams out{};
    if (unfair_override) {
        out.still_near_mult = 1.0f;
        out.still_far_mult = 1.0f;
        out.prone_near_mult = 1.0f;
        out.prone_far_mult = 1.0f;
        out.slow_walk_mult = 1.0f;
        out.degraded_notice_mult = 1.0f;
        out.foliage_block_dist_u = 1e9f;
        out.cone_narrow_start_u = 1e9f;
        return out;
    }
    out.still_near_mult = detail::clampf(curve3(game_sense, 1.475f, 1.35f, 1.128f), 1.10f, 1.55f);
    out.still_far_mult = detail::clampf(curve3(game_sense, 1.8375f, 1.65f, 1.261f), 1.25f, 1.95f);
    out.prone_near_mult = detail::clampf(curve3(game_sense, 1.9375f, 1.75f, 1.272f), 1.25f, 2.05f);
    out.prone_far_mult = detail::clampf(curve3(game_sense, 2.45f, 2.20f, 1.478f), 1.45f, 2.60f);
    out.slow_walk_mult = detail::clampf(curve3(game_sense, 1.18f, 1.15f, 1.039f), 1.03f, 1.20f);
    out.degraded_notice_mult = detail::clampf(curve3(game_sense, 2.00f, 2.00f, 1.50f), 1.50f, 2.00f);
    out.foliage_block_dist_u = detail::clampf(curve3(game_sense, 587.5f, 900.0f, 1650.0f), 600.0f, 1700.0f);
    out.cone_narrow_start_u = detail::clampf(curve3(game_sense, 1600.0f, 2600.0f, 3711.1f), 1600.0f, 3800.0f);
    return out;
}

// 26. Skill-scaled active-combat bush scatter & reversal lag while target_degraded.
struct DegradedCombatParams {
    float spread_mult = 1.75f;  // Rookie-Regular 1.75x, Veteran ~1.54x, Elite ~1.35x, Legend 1.25x, Unfair 1.0x
    float lag_mult = 1.40f;     // Rookie-Regular 1.40x, Veteran ~1.29x, Elite ~1.20x, Legend 1.15x, Unfair 1.0x
};
inline DegradedCombatParams degraded_combat_params(float aim, bool unfair_override = false) noexcept {
    if (unfair_override) return DegradedCombatParams{1.0f, 1.0f};
    DegradedCombatParams out{};
    out.spread_mult = detail::clampf(curve3(aim, 1.75f, 1.75f, 1.08f), 1.25f, 1.75f);
    out.lag_mult = detail::clampf(curve3(aim, 1.40f, 1.40f, 1.07f), 1.15f, 1.40f);
    return out;
}

// 27. Habits + WeaponRole ranged burst reset (>22 m).
// Low/mid-Habits (<80) SMGs/Machine Pistols over-spray then take a clumsy 250-380 ms pause;
// Elite & Legend (Habits >= 80) keep crisp 150 ms ranged tap-burst discipline across ARs, LMGs, AND SMGs.
struct RangedBurstParams {
    float shake_mult = 1.0f;
    std::int32_t pause_ms = 150;
};
inline RangedBurstParams ranged_burst_params(float habits, std::uint8_t weapon_role) noexcept {
    const bool is_smg = (weapon_role == 1u || weapon_role == 2u);  // WEAP_ROLE_PRIMARY_SMG / WEAP_ROLE_MACHINE_PISTOL
    if (is_smg && habits < 80.0f) {
        RangedBurstParams out{};
        out.shake_mult = detail::clampf(curve3(habits, 1.55f, 1.35f, 0.80f), 1.00f, 1.60f);
        out.pause_ms = detail::iround(detail::clampf(curve3(habits, 405.0f, 310.0f, 150.0f), 150.0f, 380.0f));
        return out;
    }
    RangedBurstParams out{};
    out.shake_mult = 1.0f;
    out.pause_ms = (habits >= 80.0f)
        ? 150
        : detail::iround(detail::clampf(curve3(habits, 260.0f, 200.0f, 120.0f), 150.0f, 260.0f));
    return out;
}

// Deterministic per-sighting wait multiplier (driven by Steadiness).
// Returns 1.0f when wait_spread_pct <= 0 (legacy default: zero change).
inline float roll_wait_mult(std::int32_t wait_spread_pct, std::int32_t slow_chance_pct, std::uint32_t hash) noexcept {
#ifdef SKILL_MUTANT_NO_WAIT_VARIATION
    (void)wait_spread_pct; (void)slow_chance_pct; (void)hash;
    return 1.0f;
#else
    if (wait_spread_pct <= 0) return 1.0f;
    const float spread = detail::clampf(static_cast<float>(wait_spread_pct) * 0.01f, 0.0f, 0.50f);
    const std::uint32_t h1 = (hash ^ (hash >> 16)) * 0x45d9f3bu;
    const std::uint32_t h2 = (h1 ^ (h1 >> 16)) * 0x45d9f3bu;
    const std::int32_t pct = static_cast<std::int32_t>(h1 % 100u);
    const float u = static_cast<float>(h2 & 0xFFFFu) / 65535.0f;  // [0..1]
    // Median-preserving right-skewed human distribution: 50% <= 1.0, 50% >= 1.0 (with occasional slow tail).
    if (pct < 50) {
        return 1.0f - spread * u;
    }
    const std::int32_t slow = (slow_chance_pct > 45) ? 45 : ((slow_chance_pct < 0) ? 0 : slow_chance_pct);
    if (slow > 0 && pct >= (100 - slow)) {
        // Occasional slow human hesitation (+1.2x..+2.0x spread).
        return 1.0f + spread * (1.20f + 0.80f * u);
    }
    return 1.0f + spread * u;
#endif
}

// Distance notice dial: extra ms added beyond 1000 u (0 at <= 1000 u or when dial is 0).
inline std::int32_t eval_dist_slow_ms(float dist_sq, std::int32_t ms_per_1000u, std::int32_t cap_ms) noexcept {
#ifdef SKILL_MUTANT_NO_DIST_DIAL
    (void)dist_sq; (void)ms_per_1000u; (void)cap_ms;
    return 0;
#else
    if (ms_per_1000u <= 0 || dist_sq <= 1000.0f * 1000.0f) return 0;
    const float over_k = (std::sqrt(dist_sq) - 1000.0f) * 0.001f;
    std::int32_t add = static_cast<std::int32_t>(over_k * static_cast<float>(ms_per_1000u) + 0.5f);
    if (cap_ms > 0 && add > cap_ms) add = cap_ms;
    return (add < 0) ? 0 : add;
#endif
}

// Aim-point dial: fills 3-element preference order of core bones (0=spine, 1=head, 2=lower/root).
// When both head_aim_pct and lower_aim_pct are 0 (legacy default), returns {0, 1, 2} unchanged.
inline void aim_bone_order(std::int32_t head_aim_pct, std::int32_t lower_aim_pct, std::uint32_t hash,
                           int out_order[3]) noexcept {
    out_order[0] = 0; out_order[1] = 1; out_order[2] = 2;
#ifdef SKILL_MUTANT_NO_AIM_POINT_DIAL
    (void)head_aim_pct; (void)lower_aim_pct; (void)hash;
    return;
#else
    if (head_aim_pct <= 0 && lower_aim_pct <= 0) return;
    const std::uint32_t roll = ((hash ^ (hash >> 15)) * 2246822519u) % 100u;
    if (head_aim_pct > 0 && static_cast<std::int32_t>(roll) < head_aim_pct) {
        out_order[0] = 1; out_order[1] = 0; out_order[2] = 2;
    } else if (lower_aim_pct > 0 && static_cast<std::int32_t>(roll) < (head_aim_pct + lower_aim_pct)) {
        out_order[0] = 2; out_order[1] = 0; out_order[2] = 1;
    }
#endif
}

// Human gunplay aim-box & ballistic-flick parameters (behind bots_human_gunplay_v2=1):
// Pure tier-scaled parameters anchored on Regular, scaling smoothly Rookie..Legend + Unc (Unfair exempt).
struct HumanGunplayV2Params {
    bool         active = false;
    float        cqc_lag_max_add_s = 0.0f;       // +45..85 ms extra pursuit lag on Regular at high CQC crossing speed
    float        cqc_bloom_max_deg = 0.0f;       // +0.9..1.4 deg extra tracking looseness on Regular at high crossing speed
    float        flick_vel_track_01 = 1.0f;      // ballistic flick velocity tracking blend (0.45 Reg, 0.65 Vet, 0.85 El/Lg, 1.0 Uf)
    float        cqc_spatial_floor_u = 0.0f;     // 4-5 u spatial aim wander floor <650 u on Regular
    float        long_base_floor_deg = 0.0f;     // 1.55 Rookie, 1.05 Regular, 0.78 Vet, 0.54 Elite, 0.38 Legend, 0.0 Unfair
    float        head_only_aim_mult = 1.0f;      // 1.35x Regular -> 1.15x Legend on head-only cover peek
    float        opening_whiff_min_u = 0.0f;     // floor above 11 u torso half-width (15 u Reg, 13 u Vet, 11.5 u Elite)
    float        hit_bloom_deg = 0.0f;           // post-hit bloom (+0.85 Reg, +0.55 Elite, +0.40 Legend; halved w/ Focus)
    std::int32_t hit_bloom_ms = 0;               // 250-320 ms post-hit bloom window
    float        hasty_turn_bloom_deg = 0.0f;    // universal >25 deg unexpected turn bloom (+0.90 Reg, +0.65 Vet, +0.45 El/Lg)
    std::int32_t hasty_turn_bloom_ms = 0;        // 350-450 ms hasty-turn bloom window
    std::uint8_t flinch_tier_bucket = 1u;        // 0=Rookie/Cas, 1=Regular, 2=Vet/Unc, 3=Elite, 4=Legend
    float        p0_dmg_blur_deg = 0.0f;         // deterministic P0_DAMAGE_TURN yaw blur (+-18 Reg, +-10 Legend, 0 Unfair)
    float        busy_periph_inner_rate = 1.0f;  // partial_seen_ms scale at 15 deg while shooting Target A (0.55 Reg -> 0.78 Leg; Unc 0.65)
    float        busy_periph_edge_rate = 1.0f;   // partial_seen_ms scale at outer edge while shooting Target A (0.20 Reg -> 0.52 Leg; Unc 0.35)
    float        ads_idle_edge_tax = 0.0f;       // unexpected ADS idle off-axis tax past 12 deg (+0.48 Reg -> +0.14 Leg; Unc +0.23)
    std::int32_t active_commit_ms = 650;         // 1v2 active-fire commit window (650 Reg/Unc -> 544 Vet -> 439 Eli -> 353 Leg)
    float        kick_jitter_scale = 0.0f;       // gun-kick burst jitter scale past 8 m (1.0 Reg -> 0.45 Leg)
};

inline HumanGunplayV2Params human_gunplay_v2_params(float aim, float reflexes, float steadiness, float game_sense,
                                                    bool calm_feet, bool unfair_override) noexcept {
    HumanGunplayV2Params out{};
    if (unfair_override) return out;
    out.active = true;
    const float sa = detail::clampf(aim, 0.0f, 100.0f);
    const float sr = detail::clampf(reflexes, 0.0f, 100.0f);
    const float sg = detail::clampf(game_sense, 0.0f, 100.0f);
    (void)steadiness;

    out.cqc_lag_max_add_s   = detail::clampf(curve3(sa, 0.110f, 0.075f, 0.002f), 0.010f, 0.110f);
    out.cqc_bloom_max_deg   = detail::clampf(curve3(sa, 1.75f, 1.20f, 0.05f), 0.18f, 1.75f);
    out.flick_vel_track_01  = detail::clampf(curve3(sa, 0.25f, 0.45f, 0.92f), 0.30f, 0.85f);
    out.cqc_spatial_floor_u = detail::clampf(curve3(sa, 6.0f, 4.5f, 0.4f), 0.9f, 5.8f);
    out.long_base_floor_deg = detail::clampf(curve3(sa, 1.76f, 1.05f, 0.12f), 0.22f, 1.65f);
    out.head_only_aim_mult  = detail::clampf(curve3(sa, 1.45f, 1.35f, 1.12f), 1.15f, 1.45f);
    if (sa < 78.0f) {
        out.opening_whiff_min_u = detail::clampf(curve3(sa, 18.0f, 15.0f, 9.2f), 11.5f, 18.0f);
    } else {
        out.opening_whiff_min_u = 0.0f;
    }
    out.hit_bloom_deg = detail::clampf(curve3(sa, 1.12f, 0.85f, 0.12f), 0.20f, 1.10f);
    out.hit_bloom_ms  = detail::iround(detail::clampf(curve3(sr, 335.0f, 300.0f, 245.0f), 250.0f, 320.0f));
    out.hasty_turn_bloom_deg = detail::clampf(curve3(sa, 1.18f, 0.90f, 0.16f), 0.22f, 1.15f);
    out.hasty_turn_bloom_ms  = detail::iround(detail::clampf(curve3(sr, 465.0f, 420.0f, 345.0f), 350.0f, 450.0f));

    if (calm_feet) {
        out.flinch_tier_bucket = 2u;  // Unc matches Veteran/Unc 0.62x tier
    } else if (sa < 40.0f) {
        out.flinch_tier_bucket = 0u;  // Rookie/Casual
    } else if (sa < 58.0f) {
        out.flinch_tier_bucket = 1u;  // Regular
    } else if (sa < 74.0f) {
        out.flinch_tier_bucket = 2u;  // Veteran
    } else if (sa < 88.0f) {
        out.flinch_tier_bucket = 3u;  // Elite
    } else {
        out.flinch_tier_bucket = 4u;  // Legend
    }

    out.p0_dmg_blur_deg        = detail::clampf(curve3(sg, 22.0f, 18.0f, 9.5f), 10.0f, 22.0f);
    if (calm_feet) {
        out.busy_periph_inner_rate = detail::clampf(curve3(sg, 0.50f, 0.55f, 0.66f), 0.50f, 0.65f);
        out.busy_periph_edge_rate  = detail::clampf(curve3(sg, 0.16f, 0.20f, 0.37f), 0.16f, 0.35f);
        out.ads_idle_edge_tax      = detail::clampf(curve3(sg, 0.55f, 0.48f, 0.20f), 0.22f, 0.55f);
        out.active_commit_ms       = 650;
    } else {
        out.busy_periph_inner_rate = detail::clampf(curve3(sg, 0.50f, 0.55f, 0.80f), 0.50f, 0.80f);
        out.busy_periph_edge_rate  = detail::clampf(curve3(sg, 0.16f, 0.20f, 0.55f), 0.16f, 0.55f);
        out.ads_idle_edge_tax      = detail::clampf(curve3(sg, 0.55f, 0.48f, 0.10f), 0.10f, 0.55f);
        out.active_commit_ms       = detail::iround(detail::clampf(curve3(sg, 650.0f, 650.0f, 320.0f), 320.0f, 650.0f));
    }
    out.kick_jitter_scale      = detail::clampf(curve3(sa, 1.25f, 1.00f, 0.40f), 0.45f, 1.25f);
    return out;
}

// Human gunplay comfort-box v2 (active ONLY when bots_human_gunplay_v2 == 1):
// - Earlier long-range floor 650 u -> 1350 u (+20% growth out to 2200 u) with Regular 1.05 deg / Legend 0.38 deg
// - +25% moving/strafing penalty (bot_speed2d > 80 u/s) beyond 450 u
// - Planted Steadiness tightening capped at 20-25%
// - 4-5 u close-range spatial floor (< 650 u) on Regular
// - 1.35x -> 1.15x head-only cover-peek aim-box multiplier
inline void comfort_box_deg_v2(const Block& b, float aim_0_100, bool unfair_override, float base_aim_error_deg,
                               float confidence_01, float pressure_01, float dist_u, float zoom_scale,
                               float& out_hy, float& out_hp,
                               std::uint8_t weapon_role, bool planted_posture,
                               float steadiness_0_100, float gun_window_range_u,
                               float bot_speed2d_u, bool head_only_peek,
                               const HumanGunplayV2Params& hg) noexcept {
    if (unfair_override) {
        out_hy = 0.0f;
        out_hp = 0.0f;
        return;
    }
    constexpr float kRadToDeg = 180.0f / 3.14159265f;
    const bool is_smg_role = (weapon_role == 1u || weapon_role == 2u);
    const bool is_scoped_sniper = (weapon_role == 9u);
    const bool is_dmr_burst = (weapon_role == 5u);
    const float eff_zoom = (is_smg_role && zoom_scale < 0.75f) ? 0.75f : zoom_scale;

    const float base = (base_aim_error_deg > 0.05f) ? base_aim_error_deg : b.comfort_deg;
    const float conf_scale = 1.25f - 0.50f * detail::clampf(confidence_01, 0.0f, 1.0f);
    const float press_scale = 1.0f + 0.35f * detail::clampf(pressure_01, 0.0f, 1.0f);
    const float raw_err = base * conf_scale * press_scale * eff_zoom;
    const float d = (dist_u > 60.0f) ? dist_u : 60.0f;
    const float torso_hy = std::atan2(11.0f, d) * kRadToDeg;
    const float torso_hp = std::atan2(13.5f, d) * kRadToDeg;
    float cap = (b.comfort_cap >= 0.0f) ? b.comfort_cap
                                        : (0.95f + 0.25f * detail::clampf(pressure_01, 0.0f, 1.0f));
    const float range_t = detail::clampf((d - 650.0f) / 600.0f, 0.0f, 1.0f);
    const float s = (aim_0_100 < 0.0f) ? 0.0f : aim_0_100;
    const float extra_cap = detail::clampf(
        (s <= 50.0f) ? (1.40f + (0.90f - 1.40f) * (s * 0.02f))
                     : (0.90f + (0.30f - 0.90f) * ((s - 50.0f) * 0.02f)),
        0.20f, 1.60f);
    cap += range_t * extra_cap;
    const float hy_lim = torso_hy * cap;
    const float hp_lim = torso_hp * cap;
    float hy = (raw_err < hy_lim) ? raw_err : hy_lim;
    float hp = ((raw_err * 0.85f) < hp_lim) ? (raw_err * 0.85f) : hp_lim;

    float role_mult = 1.0f;
    if (is_scoped_sniper) role_mult = 0.45f;
    else if (is_dmr_burst) role_mult = 0.65f;
    if (planted_posture) {
        const float sst = (steadiness_0_100 < 0.0f) ? 0.0f : steadiness_0_100;
        // Cap crouched/prone planted Steadiness tightening at 20-25%
        const float plant_cut = detail::clampf(
            (sst <= 50.0f) ? (0.12f + (0.20f - 0.12f) * (sst * 0.02f))
                           : (0.20f + (0.25f - 0.20f) * ((sst - 50.0f) * 0.02f)),
            0.10f, 0.25f);
        role_mult *= (1.0f - plant_cut);
    }

    // Close-range spatial floor (< 650 u): ~4-5 u wander on Regular, tighter on Vet-Legend.
    if (d < 650.0f && hg.cqc_spatial_floor_u > 0.1f) {
        const float sp_y = std::atan2(hg.cqc_spatial_floor_u, d) * kRadToDeg * (is_scoped_sniper ? 0.60f : 1.0f);
        const float sp_p = sp_y * 0.85f;
        if (hy < sp_y) hy = sp_y;
        if (hp < sp_p) hp = sp_p;
    }

    // Earlier long-range angular floor 650 u -> 1350 u (+20% growth out to 2200 u).
#ifndef SKILL_MUTANT_V2_LATE_900_FLOOR
    if (d > 650.0f && hg.long_base_floor_deg > 0.01f) {
        const float floor_t = detail::clampf((d - 650.0f) / 700.0f, 0.0f, 1.0f);
        const float far_grow = 1.0f + 0.20f * detail::clampf((d - 1350.0f) / 850.0f, 0.0f, 1.0f);
        const float ang_floor_y = hg.long_base_floor_deg * role_mult * floor_t * far_grow;
        const float ang_floor_p = ang_floor_y * 0.85f;
        if (hy < ang_floor_y) hy = ang_floor_y;
        if (hp < ang_floor_p) hp = ang_floor_p;
    }
#else
    if (d > 900.0f && hg.long_base_floor_deg > 0.01f) {
        const float floor_t = detail::clampf((d - 900.0f) / 900.0f, 0.0f, 1.0f);
        const float ang_floor_y = (hg.long_base_floor_deg * 0.78f) * role_mult * floor_t;
        const float ang_floor_p = ang_floor_y * 0.85f;
        if (hy < ang_floor_y) hy = ang_floor_y;
        if (hp < ang_floor_p) hp = ang_floor_p;
    }
#endif

    // +25% moving/strafing penalty beyond 450 u (bot_speed2d > 80 u/s)
    if (d > 450.0f && bot_speed2d_u > 80.0f) {
        hy *= 1.25f;
        hp *= 1.25f;
    }

    // Head-only cover peek aim-box multiplier (1.35x Regular -> 1.15x Legend)
    if (head_only_peek && hg.head_only_aim_mult > 1.001f) {
        hy *= hg.head_only_aim_mult;
        hp *= hg.head_only_aim_mult;
    }

    if (gun_window_range_u > 100.0f && d > 1.10f * gun_window_range_u) {
        const float over_t = detail::clampf((d / gun_window_range_u - 1.10f) / 0.90f, 0.0f, 1.0f);
        const float reach_mult = 1.0f + 0.85f * over_t;
        hy *= reach_mult;
        hp *= reach_mult;
    }
    out_hy = detail::clampf(hy, 0.04f, 5.5f);
    out_hp = detail::clampf(hp, 0.04f, 4.8f);
}

template <class Fn> void for_each_person_value(PersonRow& r, Fn&& fn) {
    fn("mouse_sens", r.mouse_sens); fn("lag_quick_s", r.lag_quick_s); fn("lag_slow_s", r.lag_slow_s);
    fn("follow_speed", r.follow_speed); fn("follow_time", r.follow_time); fn("follow_damping", r.follow_damping);
    fn("flick_time", r.flick_time); fn("turn_mult", r.turn_mult); fn("style", r.style); fn("no_droop", r.no_droop);
    fn("droop_least_deg", r.droop_least_deg); fn("drag_scope", r.drag_scope);
    fn("cross_cone_deg", r.cross_cone_deg); fn("pre_ads", r.pre_ads); fn("midair_ads", r.midair_ads);
}

}  // namespace botskill
