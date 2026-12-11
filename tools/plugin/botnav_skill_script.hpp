#pragma once
// The skill sheet's second half,: the numbers that today come from the script, for every level and personality
// .
//
// botnav_skill_script.inl holds them. skill_sheet_gen.py copies it from _bot_difficulty.gsc and _bot_personality.gsc, so
// no number is copied by hand. script_values() does what bot_apply_personality() (_bot_personality.gsc) does, in the same
// order and with 32-bit floats, and cuts numbers off where the script uses int(). NOTHING USES THIS FILE YET: the
// script still does this itself.
//
// Moods are strictly read-only (Living Bots / Difficulty Redesign v3.1 Ruling 6): mood_factor and
// kMoodFactors are removed and script_values() uses mood = 1.0f. NOT HERE: what the plugin makes of
// these values, such as the script's body_push_profile() and eyes_tick_native(), and everything else that reads the
// level's table.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "botnav_skill_sheet.hpp"

namespace botskill {

// One cell of the script's table. `whole` is true for a number without a decimal point in the script, which makes it an
// integer there. `text` is set for a list (the aim bones), else nullptr.
struct ScriptValue {
    const char* key;
    float number;
    bool whole;
    const char* text;
};

// What a personality puts on top of a level. A behaviour below 0 leaves the level's alone.
struct PersonScript {
    const char* name;
    float aim_mult, react_mult, offset_mult, dist_mult, remember_mult, semi_mult, fov_add;
    float strafe, nade, sprint, camp, follow, crouch, jump;
    float quickscope;
};

#include "botnav_skill_script.inl"

constexpr std::size_t kBehaviours = 7u;        // strafe, nade, sprint, camp, follow, crouch, jump

// What a bot has after bot_apply_personality()
struct ScriptBlock {
    float aim_time_s = 0.0f;
    std::int32_t init_react_ms = 0;
    std::int32_t reaction_ms = 0;              // dead today: it doesn't change the first shot (the plan's review)
    float aim_offset = 0.0f;
    float semi_time_s = 0.0f;
    std::int32_t dist_start_u = 0;
    std::int32_t dist_max_u = 0;
    std::int32_t remember_ms = 0;
    std::int32_t no_trace_look_ms = 0;
    float fov_cos = 0.0f;
    float behaviours[kBehaviours] = {};
    float quickscope = 0.0f;
    bool complete = false;                     // every value was found
};

// The Gremlin's rolls for this life, which replace its row's own values. Fields as in kGremlinRolls.
struct GremlinLife {
    float aim_mult = 1.0f, dist_mult = 1.0f;
    float sprint = -1.0f, camp = -1.0f, jump = -1.0f, strafe = -1.0f, nade = -1.0f;
};

namespace detail {

template <std::size_t N>
const ScriptValue* find_value(const ScriptValue (&row)[N], const char* key) noexcept {
    for (const ScriptValue& cell : row) {
        if (std::strcmp(cell.key, key) == 0) return &cell;
    }
    return nullptr;
}

}  // namespace detail

// `level` is the row in botnav_skill_sheet.hpp's order, `person` too. Mood aim scaling is retired (1.0f);
// Gremlin now rolls a real roster archetype each life via bot_effective_personality().
inline ScriptBlock script_values(std::size_t level, std::size_t person, float mood = 1.0f, const GremlinLife* gremlin = nullptr) noexcept {
    ScriptBlock out{};
    if (level >= sizeof(kLevels_skill) / sizeof(kLevels_skill[0]) ||
        person >= sizeof(kPersonScripts) / sizeof(kPersonScripts[0])) {
        return out;
    }
    const PersonScript& p = kPersonScripts[person];
    const auto& skill = kLevels_skill[level];
    const auto& behavior = kLevels_behavior[level];
    bool all = true;
    // It fills in a variable instead of returning a number. In 32-bit code, the compiler can use a returned number with
    // more than 32 bits in the next step, and the result then differs from the script's by one step.
    const auto take = [&](const char* key, float& to) {
        const ScriptValue* cell = detail::find_value(skill, key);
        if (cell == nullptr || cell->text != nullptr) {
            all = false;
        } else {
            to = cell->number;
        }
    };
    float aim_time = 0.0f, init_react = 0.0f, reaction = 0.0f, aim_offset = 0.0f, semi_time = 0.0f;
    float dist_start = 0.0f, dist_max = 0.0f, remember = 0.0f, no_trace_look = 0.0f, fov_base = 0.0f;
    take("aim_time", aim_time);
    take("init_react_time", init_react);
    take("reaction_time", reaction);
    take("aim_offset_amount", aim_offset);
    take("semi_time", semi_time);
    take("dist_start", dist_start);
    take("dist_max", dist_max);
    take("remember_time", remember);
    take("no_trace_look_time", no_trace_look);
    take("fov", fov_base);
    float aim_mult = p.aim_mult;
    float dist_mult = p.dist_mult;
    float own[kBehaviours] = {p.strafe, p.nade, p.sprint, p.camp, p.follow, p.crouch, p.jump};
    if (gremlin != nullptr && std::strcmp(p.name, "gremlin") == 0) {
        aim_mult = gremlin->aim_mult;
        dist_mult = gremlin->dist_mult;
        own[0] = gremlin->strafe;
        own[1] = gremlin->nade;
        own[2] = gremlin->sprint;
        own[3] = gremlin->camp;
        own[6] = gremlin->jump;
    }

    // The same order as in the script. Each step is its own 32-bit float. The script's int() cuts off towards 0.
    const float aim_1 = aim_time * aim_mult;
    out.aim_time_s = aim_1 * mood;
    if (out.aim_time_s < 0.02f) out.aim_time_s = 0.02f;
    const float init_1 = init_react * p.react_mult;
    const float init_2 = init_1 * mood;
    out.init_react_ms = static_cast<std::int32_t>(init_2);
    const float reaction_1 = reaction * p.react_mult;
    const float reaction_2 = reaction_1 * mood;
    out.reaction_ms = static_cast<std::int32_t>(reaction_2);
    out.aim_offset = aim_offset * p.offset_mult;
    out.semi_time_s = semi_time * p.semi_mult;
    if (out.semi_time_s < 0.05f) out.semi_time_s = 0.05f;
#ifndef SKILL_MUTANT_DISTANCE_IGNORES_THE_PERSONALITY
    const float start_1 = dist_start * dist_mult;
    const float max_1 = dist_max * dist_mult;
#else
    (void)dist_mult;
    const float start_1 = dist_start;
    const float max_1 = dist_max;
#endif
    out.dist_start_u = static_cast<std::int32_t>(start_1);
    out.dist_max_u = static_cast<std::int32_t>(max_1);
    const float remember_1 = remember * p.remember_mult;
    const float look_1 = no_trace_look * p.remember_mult;
    out.remember_ms = static_cast<std::int32_t>(remember_1);
    out.no_trace_look_ms = static_cast<std::int32_t>(look_1);
    const float fov = fov_base + p.fov_add;
    out.fov_cos = (fov < -1.0f) ? -1.0f : ((fov > 0.95f) ? 0.95f : fov);

    const char* const names[kBehaviours] = {"strafe", "nade", "sprint", "camp", "follow", "crouch", "jump"};
    for (std::size_t k = 0; k < kBehaviours; ++k) {
        const ScriptValue* cell = detail::find_value(behavior, names[k]);
        if (cell == nullptr) all = false;
        out.behaviours[k] = (own[k] >= 0.0f) ? own[k] : ((cell != nullptr) ? cell->number : 0.0f);
    }
    out.quickscope = p.quickscope;
    out.complete = all;
    return out;
}

// ---- v3.2 GSC-to-DLL Bridge:
// Composes a per-bot BotSkillProfile (from preset ID or custom 5-skill sliders) with personality multipliers
// (mood strictly read-only = 1.0f; Native Gremlin already rolls a real roster archetype each life), soft tier-envelope
// clamps (Actual Bot exempt from floor clamp), and continuous bridge outputs (help_dist, steps_range, ride/laptop/equip/weap).
struct ScriptV32Block {
    PresetId preset = PresetId::kRegular;
    ScriptBlock script{};
    std::int32_t ready_react_ms = 240;
    std::int32_t help_dist_u = 1200;
    float steps_range_mult = 1.0f;
    RideSkillParams ride{};
    LaptopCoverParams laptop{};
    EquipmentSkillParams equip{};
    WeaponHandlingParams weap{};
    bool calm_feet = false;
    bool never_tilts = false;
    bool whiskey_sway = false;
    bool unc_roster = false;
    bool unfair_override = false;
};

inline ScriptV32Block script_values_v32(const BotSkillProfile& prof, std::size_t person,
                                        const GremlinLife* gremlin = nullptr) noexcept {
    ScriptV32Block out{};
    out.preset = prof.preset;
    if (person >= sizeof(kPersonScripts) / sizeof(kPersonScripts[0])) {
        return out;
    }
    const LadderRow& pr = preset_row(prof.preset);
    const Stage1LevelOut lv = eval_profile(pr.name, prof);
    const PersonScript& p = kPersonScripts[person];
    const bool exempt_floor = is_actual_bot(p.name);
    const TierEnvelope env = tier_envelope(prof, lv.row.turn_deg_s);

    float aim_mult = p.aim_mult;
    float react_mult = p.react_mult;
    float dist_mult = p.dist_mult;
    float own[kBehaviours] = {p.strafe, p.nade, p.sprint, p.camp, p.follow, p.crouch, p.jump};
    if (gremlin != nullptr && std::strcmp(p.name, "gremlin") == 0) {
        aim_mult = gremlin->aim_mult;
        dist_mult = gremlin->dist_mult;
        own[0] = gremlin->strafe;
        own[1] = gremlin->nade;
        own[2] = gremlin->sprint;
        own[3] = gremlin->camp;
        own[6] = gremlin->jump;
    }

    if (!prof.unfair_override) {
        if (aim_mult < env.aim_mult_min) aim_mult = env.aim_mult_min;
    }
    if (!exempt_floor) {
        if (aim_mult > env.aim_mult_max) aim_mult = env.aim_mult_max;
    }
    react_mult = personality_react_mult(prof, lv.row.turn_deg_s, react_mult, exempt_floor);

    // Mood aim scaling is permanently retired (mood = 1.0f).
    out.script.aim_time_s = lv.aim_time_s * aim_mult;
    if (out.script.aim_time_s < 0.02f) out.script.aim_time_s = 0.02f;
    out.script.init_react_ms = limited_wait_ms(
        lv.limits, static_cast<std::int32_t>(static_cast<float>(lv.init_react_ms) * react_mult), false);
    out.ready_react_ms = personality_ready_react_ms(lv, p.react_mult, exempt_floor);
    out.script.reaction_ms = out.script.init_react_ms;
    out.script.aim_offset = lv.row.comfort_deg * p.offset_mult;
    out.script.semi_time_s = (static_cast<float>(lv.row.semi_floor_ms) * 0.001f) * p.semi_mult;
    if (out.script.semi_time_s < 0.05f) out.script.semi_time_s = 0.05f;
    out.script.dist_start_u = static_cast<std::int32_t>(static_cast<float>(lv.dist_start_u) * dist_mult);
    out.script.dist_max_u = static_cast<std::int32_t>(static_cast<float>(lv.dist_max_u) * dist_mult);
    out.script.remember_ms = static_cast<std::int32_t>(static_cast<float>(lv.remember_ms) * p.remember_mult);
    out.script.no_trace_look_ms = static_cast<std::int32_t>(static_cast<float>(lv.remember_ms) * 0.65f * p.remember_mult);
    const float fov = lv.fov_cos + p.fov_add;
    out.script.fov_cos = (fov < -1.0f) ? -1.0f : ((fov > 0.95f) ? 0.95f : fov);

    // Base behaviours smoothly scaled from Habits/Game sense (v50 = Regular medium baseline), overridden by personality.
    const float def_beh[kBehaviours] = {
        detail::clampf(curve3(prof.habits, 0.25f, 0.50f, 0.85f), 0.10f, 0.95f),      // strafe
        detail::clampf(curve3(prof.game_sense, 0.15f, 0.45f, 0.80f), 0.05f, 0.90f),  // nade
        prof.calm_feet ? 0.35f : detail::clampf(curve3(prof.habits, 0.35f, 0.55f, 0.75f), 0.20f, 0.90f),  // sprint
        detail::clampf(curve3(prof.game_sense, 0.15f, 0.30f, 0.45f), 0.05f, 0.70f),  // camp
        detail::clampf(curve3(prof.game_sense, 0.20f, 0.50f, 0.75f), 0.10f, 0.90f),  // follow
        detail::clampf(curve3(prof.habits, 0.15f, 0.40f, 0.70f), 0.05f, 0.85f),      // crouch
        prof.calm_feet ? 0.0f : detail::clampf(curve3(prof.habits, 0.05f, 0.25f, 0.55f), 0.00f, 0.80f),   // jump
    };
    for (std::size_t k = 0; k < kBehaviours; ++k) {
        out.script.behaviours[k] = (own[k] >= 0.0f) ? own[k] : def_beh[k];
    }
    if (prof.calm_feet) {
        out.script.behaviours[6] = 0.0f;  // Unc: zero jump-spam
    }
    out.script.quickscope = p.quickscope;
    out.script.complete = true;

    out.help_dist_u = radar_help_dist_u(prof.game_sense);
    out.steps_range_mult = ear_steps_range_mult(prof.game_sense);
    out.ride = ride_skill_params(prof.reflexes, prof.aim, prof.unfair_override);
    out.laptop = laptop_cover_params(prof.habits);
    out.equip = equipment_skill_params(prof.reflexes, prof.habits, prof.game_sense, prof.unfair_override);
    out.weap = weapon_handling_params(prof.habits);
    out.calm_feet = prof.calm_feet;
    out.never_tilts = prof.never_tilts;
    out.whiskey_sway = prof.whiskey_sway;
    out.unc_roster = prof.unc_roster;
    out.unfair_override = prof.unfair_override;
    return out;
}

// Live Ready reaction helper matching script_values_v32() 1:1 by archetype_id (0..19).
inline std::int32_t live_ready_react_ms_for_arch(const Stage1LevelOut& lv, std::uint8_t archetype_id) noexcept {
    constexpr std::size_t kN = sizeof(kPersonScripts) / sizeof(kPersonScripts[0]);
    if (static_cast<std::size_t>(archetype_id) >= kN) return lv.ready_react_ms;
    const PersonScript& p = kPersonScripts[archetype_id];
    return personality_ready_react_ms(lv, p.react_mult, is_actual_bot(p.name));
}

// Live startled-panic Surprised cap scaled by clamped personality react_mult (0 = OFF for Regular+/Unc/OIC).
inline std::int32_t live_startle_panic_surp_ms_for_arch(const Stage1LevelOut& lv, std::uint8_t archetype_id,
                                                        bool oic_one_shot) noexcept {
    if (oic_one_shot) return 0;
    const StartledPanicParams sp = startled_panic_params(
        lv.profile.steadiness, lv.profile.habits, archetype_id, lv.calm_feet, lv.unfair_override);
    if (!sp.enabled || sp.startle_surp_ms <= 0) return 0;
    constexpr std::size_t kN = sizeof(kPersonScripts) / sizeof(kPersonScripts[0]);
    if (static_cast<std::size_t>(archetype_id) >= kN) {
        return limited_wait_ms(lv.limits, sp.startle_surp_ms, false);
    }
    const PersonScript& p = kPersonScripts[archetype_id];
    const float rm = personality_react_mult(lv.profile, lv.row.turn_deg_s, p.react_mult, is_actual_bot(p.name));
    return limited_wait_ms(lv.limits, static_cast<std::int32_t>(static_cast<float>(sp.startle_surp_ms) * rm), false);
}

// Legacy numeric bots_skill 1..4 compatibility bridge for agentlab (1->casual, 2->regular, 3->veteran, 4->unfair).
inline ScriptV32Block script_values_legacy_skill(int bots_skill, std::size_t person,
                                                 const GremlinLife* gremlin = nullptr) noexcept {
    return script_values_v32(profile_for_preset(preset_from_legacy_skill(bots_skill)), person, gremlin);
}

}  // namespace botskill
