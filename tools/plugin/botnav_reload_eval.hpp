#pragma once
// botnav_reload_eval.hpp -- Shared pure engine-free C++20 dynamic reload opportunity evaluator.
// Zero Windows/game headers, zero heap allocations, pure LF, MSVC /W4 /WX clean.
//
// Shared by BrainEngine (between-fight / hot-corner reloads) and ReloadCover (mid-fight LOS-break
// proactive cover-tuck reloads). Compares honest Time-to-Contact (ttc_ms) against real
// Sleight-of-Hand-adjusted reload duration (eff_reload_ms) plus skill-scaled safety margin while
// preserving critical-ammo floors (crit_rounds) and all 20 archetype reload personalities.

#include <algorithm>
#include <cstdint>

namespace botrel {

constexpr std::uint8_t kArchCount     = 20u;
constexpr std::uint8_t kArchActualBot = 7u;
constexpr std::uint8_t kArchCoward    = 9u;

enum class ReloadDecision : std::uint8_t {
    kHold             = 0u,  // Keep gun up and pre-aim
    kReloadWalk       = 1u,  // Cold area: drop sprint and top up smoothly in stride
    kReloadHoldCorner = 2u,  // Hot corner ahead: pie-walk / brief edge pause while reloading
    kReloadCoverTuck  = 3u,  // Mid-fight LOS break: tuck behind adjacent cover and pulse reload
};

struct ReloadEvalIn {
    int          clip_ammo = 0;
    int          clip_size = 0;
    int          reserve_ammo = 0;
    std::int32_t eff_reload_ms = 2400;   // SoH-adjusted reload ms (or 2-shell combat top-up for shell shotguns)
    bool         reload_by_shell = false;
    bool         is_lmg = false;
    std::int32_t ttc_ms = 9999;          // Honest estimated Time-to-Contact (ms)
    bool         has_target = false;     // true: mid-fight LOS break (ReloadCover); false: between fights (Brain)
    bool         near_hot_corner = false;
    bool         is_single_life = false;
    bool         lmg_deep_eligible = false;  // Deep-cover box-LMG reload exception
    std::uint8_t archetype_id = 13u;     // Default Rifleman
    bool         use_skill_sheet = false;
    bool         unfair = false;
    float        habits = 50.0f;         // 0..100
    float        game_sense = 50.0f;     // 0..100
    float        reloaditis_roll01 = 1.0f;  // Deterministic [0,1) roll; >= 1.0 disables reloaditis
};

struct ReloadEvalOut {
    ReloadDecision decision = ReloadDecision::kHold;
    int            crit_rounds = 0;
    float          clip_frac = 1.0f;
    float          desire_frac = 0.0f;
    std::int32_t   safety_margin_ms = 0;
    bool           crit_low = false;
    bool           reloaditis_fired = false;
};

namespace detail {

inline float clampf(float v, float lo, float hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline std::int32_t iroundf(float v) noexcept {
    return static_cast<std::int32_t>(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
}

inline float curve3(float sk, float lo, float mid, float hi) noexcept {
    const float s = clampf(sk, 0.0f, 100.0f);
    if (s <= 50.0f) return lo + (mid - lo) * (s * 0.02f);
    return mid + (hi - mid) * ((s - 50.0f) * 0.02f);
}

}  // namespace detail

// Critical-ammo floor: <=6 on 30-rd AR/SMG, <=4 on 20-rd SCAR, <=10 on 100-rd LMG, <=2 on 5-rd sniper, <=1 on 2-rd DB.
inline int crit_rounds_for_clip(int clip_size) noexcept {
    if (clip_size <= 0) return 0;
    const int fifth = (clip_size / 5 > 3) ? (clip_size / 5) : 3;
    const int capped = (fifth < 10) ? fifth : 10;
    const int half = (clip_size / 2 > 1) ? (clip_size / 2) : 1;
    return (capped < half) ? capped : half;
}

// Continuous 20-archetype reload multiplier table (exact parity with _bot_personality.gsc & botnav_brain.hpp).
inline float reload_mult_for_archetype(std::uint8_t archetype_id) noexcept {
    static constexpr float kMult[kArchCount] = {
        0.55f, 1.00f, 0.95f, 0.95f, 0.85f, 0.55f, 0.60f, 1.18f, 1.00f, 1.10f,
        0.70f, 0.70f, 0.60f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f,
    };
    return (archetype_id < kArchCount) ? kMult[archetype_id] : 1.0f;
}

inline bool is_nervous_archetype(std::uint8_t archetype_id) noexcept {
    return archetype_id == kArchCoward || archetype_id == kArchActualBot;
}

// Deterministic [0,1) roll helper for reloaditis / nervous early top-up without mutating caller RNG streams.
inline float reload_roll01(int bot_ent, int clip_ammo, std::int32_t salt_ms) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(bot_ent) * 2654435761u;
    h ^= static_cast<std::uint32_t>(clip_ammo) * 2246822519u;
    h ^= static_cast<std::uint32_t>(salt_ms) * 3266489917u;
    h = (h ^ (h >> 16)) * 0x45d9f3bu;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFu) / 65536.0f;
}

inline ReloadEvalOut eval_reload_opportunity(const ReloadEvalIn& in) noexcept {
    ReloadEvalOut out{};
    if (in.clip_size <= 0 || in.reserve_ammo <= 0 || in.clip_ammo <= 0 || in.clip_ammo >= in.clip_size) {
        return out;
    }

    const int crit_rounds = crit_rounds_for_clip(in.clip_size);
    const bool crit_low = (in.clip_ammo <= crit_rounds);
    const float clip_frac = static_cast<float>(in.clip_ammo) / static_cast<float>(in.clip_size);
    out.crit_rounds = crit_rounds;
    out.crit_low = crit_low;
    out.clip_frac = clip_frac;

    const std::int32_t eff_ms = (in.eff_reload_ms > 0)
        ? in.eff_reload_ms
        : (in.reload_by_shell ? 1200 : 2400);

    // Speed-aware base desire fraction scaled continuously by all 20 archetype personalities.
    float base_desire = 0.62f;
    if (in.reload_by_shell) {
        base_desire = 0.85f;
    } else if (eff_ms >= 3500 || in.is_lmg) {
        base_desire = (in.ttc_ms >= 6500) ? 0.55f : 0.35f;
    } else if (eff_ms <= 1600) {
        base_desire = 0.72f;
    }

    float desire_frac = base_desire * reload_mult_for_archetype(in.archetype_id);
    if (in.ttc_ms >= 5000 || in.is_single_life) {
        const float safe_floor = (eff_ms <= 1600) ? 0.60f : 0.52f;
        if (desire_frac < safe_floor) desire_frac = safe_floor;
    }
    desire_frac = detail::clampf(desire_frac, 0.0f, 0.99f);
    out.desire_frac = desire_frac;

    // Skill-scaled safety margin on top of eff_reload_ms.
    const float sk = detail::clampf(0.55f * in.game_sense + 0.45f * in.habits, 0.0f, 100.0f);
    std::int32_t margin_ms = 600;
    if (in.use_skill_sheet) {
        margin_ms = in.unfair ? 900 : detail::iroundf(detail::curve3(sk, 150.0f, 600.0f, 850.0f));
    }
    const bool nervous = is_nervous_archetype(in.archetype_id);
    if (nervous) {
        margin_ms = margin_ms / 2;
    }
    out.safety_margin_ms = margin_ms;

    // Rookie ~30% "CoD reloaditis" & Coward/Actual Bot nervous early top-up (between fights only).
    float reloaditis_p = 0.0f;
    if (!in.has_target && in.ttc_ms > 0 && clip_frac < 0.75f) {
        if (in.use_skill_sheet && !in.unfair && sk < 35.0f) {
            reloaditis_p = 0.30f * (1.0f - (sk / 35.0f));
        }
        if (nervous && !in.unfair) {
            if (reloaditis_p < 0.25f) reloaditis_p = 0.25f;
        }
    }
    const bool reloaditis_fired = (reloaditis_p > 0.0f && in.reloaditis_roll01 >= 0.0f &&
                                   in.reloaditis_roll01 < reloaditis_p);
    out.reloaditis_fired = reloaditis_fired;

    // Ammo band check: never block critically low ammo or deep-cover LMG eligibility.
    if (!crit_low && !reloaditis_fired && !in.lmg_deep_eligible && clip_frac >= desire_frac) {
        return out;
    }

    const bool time_fits = (in.ttc_ms >= (eff_ms + margin_ms));
    const std::int32_t crit_min_ttc = detail::iroundf(0.70f * static_cast<float>(eff_ms));
    const bool crit_fits = crit_low && (in.ttc_ms >= crit_min_ttc);

    if (in.has_target) {
        if (in.ttc_ms <= 0) return out;
        if (time_fits || crit_fits || in.lmg_deep_eligible) {
            out.decision = ReloadDecision::kReloadCoverTuck;
        }
        return out;
    }

    if (!(time_fits || crit_fits || reloaditis_fired)) {
        return out;
    }
    out.decision = in.near_hot_corner ? ReloadDecision::kReloadHoldCorner : ReloadDecision::kReloadWalk;
    return out;
}

}  // namespace botrel
