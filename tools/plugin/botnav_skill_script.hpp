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

#include "hal/game_traits.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cctype>
#include <string>
#include <string_view>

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

// Archetype roll metadata generated alongside kPersonScripts (zero duplicate table header).
struct PersonMeta {
    const char* name;
    const char* title;
    float weight;
    float talk;
    const char* voice_pool;
    std::uint8_t unique_cap;  // 1 = max_alive == 1 wildcard/cameo, 0 = unlimited
    std::uint8_t adapts;      // 0..100 willingness to counter-switch loadouts (_bot_personality.gsc)
};

// Name-lean / name-deny row generated straight from _bot_personality.gsc::build_name_leans().
struct NameLeanRow {
    const char* frag;
    const char* ids_csv;
    float factor;
    bool is_deny;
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
    out.steps_range_mult = ear_steps_range_mult(prof.game_sense, prof.calm_feet);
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

// ---- Stage 2 Unified C++ Persona + Difficulty + Name-Lean + Read-Only Mood Engine ----
// Reuses kPersonScripts + kPersonMeta + kNameLeans directly (zero duplicate tables, zero GSC var cost).
// Aim invariant: mood is strictly read-only for banter/telemetry (mood aim scaling stays 1.0f permanently).

constexpr std::size_t kArchetypeCount = sizeof(kPersonScripts) / sizeof(kPersonScripts[0]);
constexpr int kPersonaMaxClients = botnav::hal::GameTraits::kMaxClients;

constexpr std::uint32_t kPersonaFlagDisableNameLeans   = 1u << 0;
constexpr std::uint32_t kPersonaFlagUncRoster          = 1u << 1;
constexpr std::uint32_t kPersonaFlagDisableFemboy      = 1u << 2;
constexpr std::uint32_t kPersonaFlagPreserveIfAssigned = 1u << 3;

inline constexpr bool is_ascii_alpha_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// Boundary-aware matcher for short femboy fragments ("fox", "cat", "nya") matching bwded_botnames.hpp:
// avoids false positives on ordinary/WW2 handles (Hellcat, Wildcat, Tomcat, Catapult, Foxhole,
// Foxtrot, Foxhound, Tanya, Anya) while preserving all intended femboy handles.
inline bool match_short_femboy_frag(std::string_view low, std::string_view frag) noexcept {
    const std::size_t flen = frag.size();
    std::size_t pos = 0u;
    while ((pos = low.find(frag, pos)) != std::string_view::npos) {
        const bool left_ok = (pos == 0u) || !is_ascii_alpha_char(low[pos - 1u]);
        if (left_ok) {
            if (frag == "nya") return true;
            const std::size_t end = pos + flen;
            const bool right_end = (end >= low.size()) || !is_ascii_alpha_char(low[end]);
            if (right_end) return true;
            const std::string_view tail = low.substr(end);
            if (tail.starts_with("boy") || tail.starts_with("girl")) return true;
            if (frag == "cat" && (tail[0] == 's' || tail[0] == 'z') &&
                (tail.size() == 1u || !is_ascii_alpha_char(tail[1]))) {
                return true;
            }
            if (frag == "fox") {
                if (tail[0] == 'y' && (tail.size() == 1u || !is_ascii_alpha_char(tail[1]))) return true;
                if ((tail.starts_with("ie") || tail.starts_with("es")) &&
                    (tail.size() == 2u || !is_ascii_alpha_char(tail[2]))) {
                    return true;
                }
            }
        }
        pos += 1u;
    }
    return false;
}

// Canonical MW3 _bot_personality.gsc roster predicates (shared by MW3 & WaW).
inline bool is_femboy_name(std::string_view bot_name) noexcept {
    if (bot_name.empty()) return false;
    char low[64]{};
    const std::size_t n = (bot_name.size() < 63u) ? bot_name.size() : 63u;
    for (std::size_t i = 0u; i < n; ++i) {
        low[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(bot_name[i])));
    }
    const std::string_view s(low, n);
    if (s.find("uwu") != std::string_view::npos ||
        s.find("owo") != std::string_view::npos ||
        s.find("_boy") != std::string_view::npos ||
        s.find("nasenbluten") != std::string_view::npos) {
        return true;
    }
    return match_short_femboy_frag(s, "fox") ||
           match_short_femboy_frag(s, "cat") ||
           match_short_femboy_frag(s, "nya");
}

inline constexpr bool is_tdm_hard_camper(std::size_t arch_id) noexcept {
    // camper (1), sniper (2), coward (9), rat (18)
    return arch_id == 1u || arch_id == 2u || arch_id == 9u || arch_id == 18u;
}

inline constexpr bool is_cameo_archetype(std::size_t arch_id) noexcept {
    // bot (7), streamer (11), femboy (19): strictly <= 1 at ALL lobby sizes & chemistries.
    return arch_id == 7u || arch_id == 11u || arch_id == 19u;
}

// Non-cameo wildcards eligible for +1 Heavy Theme cap lift (d-1221-205737-db2d):
// quickscoper(3), rambo(5), coward(9), loudmouth(10), gremlin(12), rat(18).
// Cameos (bot=7, streamer=11, femboy=19) are STRICTLY NEVER lifted!
inline constexpr std::uint32_t kThemeLiftableWildcardMask =
    (1u << 3u) | (1u << 5u) | (1u << 9u) | (1u << 10u) | (1u << 12u) | (1u << 18u);

inline constexpr bool persona_is_unc_battledad(std::size_t arch_id) noexcept {
    // Exact parity with _bot_personality.gsc::bot_is_unc_battledad()
    switch (arch_id) {
        case 1u:   // camper
        case 2u:   // sniper
        case 4u:   // demolitionist
        case 8u:   // teamplayer
        case 13u:  // rifleman
        case 14u:  // lurker
        case 15u:  // pointman
        case 16u:  // heavy
        case 17u:  // marksman
        case 18u:  // rat
            return true;
        default:
            return false;
    }
}

inline constexpr bool persona_is_unc_excluded(std::size_t arch_id) noexcept {
    // Exact parity with _bot_personality.gsc::bot_is_unc_excluded()
    switch (arch_id) {
        case 3u:   // quickscoper
        case 5u:   // rambo
        case 6u:   // sweat
        case 7u:   // bot
        case 11u:  // streamer
        case 12u:  // gremlin
        case 19u:  // femboy
            return true;
        default:
            return false;
    }
}

inline constexpr int persona_unc_roster_weight(std::size_t arch_id, bool unc_roster) noexcept {
    if (arch_id >= kArchetypeCount) return 0;
    if (!unc_roster) return 1;
    if (persona_is_unc_excluded(arch_id)) return 0;
    return persona_is_unc_battledad(arch_id) ? 4 : 1;
}

inline constexpr bool in_persona_pool(int persona_pool_mode, std::size_t arch_id) noexcept {
    if (arch_id >= kArchetypeCount) return false;
    switch (persona_pool_mode) {
        case 1:  // Balanced
            return arch_id == 13u || arch_id == 8u || arch_id == 15u || arch_id == 16u;
        case 2:  // Aggressive
            return arch_id == 0u || arch_id == 15u || arch_id == 6u || arch_id == 4u || arch_id == 5u;
        case 3:  // Tactical
            return arch_id == 14u || arch_id == 17u || arch_id == 2u || arch_id == 8u || arch_id == 1u;
        case 4:  // Off (uniform Rifleman)
            return arch_id == 13u;
        default: // 0=Full Mix, 5=All Same (uses force_arch)
            return true;
    }
}

inline constexpr std::uint32_t effective_unique_cap(std::size_t arch_id, int team_size, int chemistry_id,
                                                    std::uint32_t theme_lifted_mask = 0u) noexcept {
    if (arch_id >= kArchetypeCount) return 0u;
    const std::uint32_t base = kPersonMeta[arch_id].unique_cap;
    if (base == 0u) return 0u;
    if (is_cameo_archetype(arch_id)) return 1u;  // NEVER lift streamer(11), bot(7), or femboy(19)!
    std::uint32_t cap = (team_size > 9) ? 2u : 1u;
    if (chemistry_id == 3) {  // CHEM_POWDER_KEG_RIVALRY
        cap *= 2u;            // 1 -> 2 on <=9v9, 2 -> 4 on >9v9
    }
    if ((theme_lifted_mask & kThemeLiftableWildcardMask & (1u << static_cast<unsigned>(arch_id))) != 0u) {
        cap += 1u;            // +1 Heavy Theme cap lift on non-cameo wildcards only
    }
    return cap;
}

inline constexpr std::uint32_t tdm_hard_camper_cap(int team_size, int override_cap = 0) noexcept {
    if (override_cap > 0) {
        if (override_cap < 1) return 1u;
        if (override_cap > 3) return 3u;
        return static_cast<std::uint32_t>(override_cap);
    }
    if (team_size > 9) {
        const std::uint32_t scaled = static_cast<std::uint32_t>(team_size / 4);
        return (scaled > 2u) ? scaled : 2u;
    }
    return 2u;
}

enum class MoodId : std::int32_t {
    kNeutral = 0,
    kHot     = 1,
    kTilted  = 2,
    kCocky   = 3,
    kRattled = 4,
};

enum class MoodEventKind : std::int32_t {
    kKill    = 0,
    kDeath   = 1,
    kStreak  = 2,
    kRevenge = 3,
    kReset   = 4,
};

inline int find_archetype_by_name(std::string_view name) noexcept {
    if (name.empty()) return -1;
    std::string low;
    low.reserve(name.size());
    for (unsigned char c : name) low.push_back(static_cast<char>(std::tolower(c)));
    if (low == "actualbot" || low == "actual_bot") low = "bot";
    for (std::size_t i = 0u; i < kArchetypeCount; ++i) {
        if (low == kPersonScripts[i].name) return static_cast<int>(i);
    }
    return -1;
}

inline PresetId sanitize_preset_id(int raw_preset) noexcept {
    if (raw_preset < 0 || raw_preset >= static_cast<int>(kPresetCount)) {
        return PresetId::kRegular;
    }
    return static_cast<PresetId>(raw_preset);
}

// Exact float32 parity with _bot_personality.gsc::bot_name_multi_table() & botnav::s2::name_leans_mult().
inline std::array<float, kArchetypeCount> eval_name_leans(std::string_view bot_name, bool enabled) noexcept {
    std::array<float, kArchetypeCount> mult{};
    mult.fill(1.0f);
    if (!enabled || bot_name.empty()) return mult;

    std::string low;
    low.reserve(bot_name.size());
    for (unsigned char c : bot_name) low.push_back(static_cast<char>(std::tolower(c)));

    for (std::size_t r = 0u; r < kNameLeanCount; ++r) {
        const NameLeanRow& row = kNameLeans[r];
        if (!row.frag || !*row.frag || !row.ids_csv) continue;
        const std::string_view fv(row.frag);
        if (fv == "fox" || fv == "cat" || fv == "nya") {
            if (!match_short_femboy_frag(low, fv)) continue;
        } else if (low.find(row.frag) == std::string::npos) {
            continue;
        }

        const std::string_view csv(row.ids_csv);
        std::size_t pos = 0u;
        while (pos < csv.size()) {
            const std::size_t comma = csv.find(',', pos);
            const std::string_view tok = (comma == std::string_view::npos)
                                             ? csv.substr(pos)
                                             : csv.substr(pos, comma - pos);
            const int idx = find_archetype_by_name(tok);
            if (idx >= 0) {
                const auto u = static_cast<std::size_t>(idx);
                if (row.is_deny) {
                    mult[u] = 0.0f;
                } else if (mult[u] > 0.0f) {
                    mult[u] = static_cast<float>(mult[u] * row.factor);
                }
            }
            if (comma == std::string_view::npos) break;
            pos = comma + 1u;
        }
    }
    return mult;
}

struct PersonaAssignIn {
    int slot = -1;
    std::string_view bot_name{};
    int diff_preset = static_cast<int>(PresetId::kRegular);
    std::string_view force_arch{};
    std::uint32_t flags = 0u;
    int team_id = 0;                       // 0 = none/FFA, 1 = axis, 2 = allies
    int team_size = 0;                     // 0 = default 6v6/9v9; >9 scales caps proportionally (20-32p WaW)
    bool is_tdm_mode = false;              // war / tdm hard-camper cap
    int chemistry_id = 0;                  // 0..4 (3 = CHEM_POWDER_KEG_RIVALRY)
    const float* chem_mults_20 = nullptr;  // optional 20-float array from BrainEngine::chemistry_weight_mult
    int persona_pool_mode = 0;             // 0=Full Mix, 1=Balanced, 2=Aggressive, 3=Tactical, 4=Off, 5=All Same
    int tdm_camper_cap = 0;                // 0 = proportional default; 1/2/3 = explicit team TDM hard-camper cap override
    std::uint32_t theme_lifted_mask = 0u;  // +1 unique_cap lift on non-cameo wildcards ONLY (NEVER streamer/bot/femboy)
};

struct PersonaSlotState {
    bool assigned = false;
    bool forced = false;
    std::uint8_t archetype_id = 13u;         // Rifleman default
    std::uint8_t effective_arch_id = 13u;    // Gremlin rolls a real non-Gremlin archetype per life
    PresetId preset = PresetId::kRegular;
    MoodId mood = MoodId::kNeutral;
    std::int32_t kill_streak = 0;
    std::int32_t death_streak = 0;
    std::uint32_t life_rolls = 0u;
    int team_id = 0;                         // 0=none/FFA, 1=axis, 2=allies
    int persona_pool_mode = 0;
    std::uint32_t last_flags = 0u;
    int last_chemistry_id = 0;
    int last_tdm_camper_cap = 0;
    std::uint32_t last_theme_lifted_mask = 0u;
    bool has_chem_mults = false;
    std::array<float, kArchetypeCount> last_chem_mults{};
    char bot_name[64] = {};
    BotSkillProfile skill_profile{};
    ScriptV32Block evaluated{};
};

struct PersonaAssignOut {
    bool ok = false;
    std::uint8_t archetype_id = 13u;
    std::uint8_t effective_arch_id = 13u;
    PresetId preset = PresetId::kRegular;
    const char* voice_pool = "rifleman";
    BotSkillProfile skill_profile{};
    ScriptV32Block evaluated{};
};

class PersonaManager {
public:
    // Legacy 4-arg MW3 overload: delegates with 0 extra next_u32() draws (femboy_pct = 100 or 0 short-circuits),
    // preserving exact MW3 PRNG stream bit-identity and is_femboy_name() gating.
    void reset_match(std::uint32_t seed = 0x5A17C0DEu, int streamer_pct = 50, int actualbot_pct = 50,
                     bool allow_femboy = true) noexcept {
        reset_match_impl(seed, streamer_pct, actualbot_pct, allow_femboy ? 100 : 0,
                         /*require_femboy_name=*/true, /*allow_femboy_hard=*/allow_femboy);
    }

    // 5-arg overload (WaW & percentage-rolled Femboy cameos): separates random cameo coin (coin_femboy_) from
    // hard ban (allow_femboy_hard_ / kPersonaFlagDisableFemboy) so explicit force_arch="femboy" stays deterministic
    // even when femboy_pct == 0 or the random coin missed. Short-circuits <=0 / >=100 with 0 extra PRNG draws.
    void reset_match(std::uint32_t seed, int streamer_pct, int actualbot_pct, int femboy_pct,
                     bool require_femboy_name = true) noexcept {
        reset_match_impl(seed, streamer_pct, actualbot_pct, femboy_pct,
                         require_femboy_name, /*allow_femboy_hard=*/true);
    }

    // Backward-compatible thin wrapper for existing callers (untouched botnav_t4_plugin.cpp / tests).
    PersonaAssignOut assign(int slot, std::string_view bot_name, int diff_preset,
                            std::string_view force_arch, std::uint32_t flags) noexcept {
        PersonaAssignIn in{};
        in.slot = slot;
        in.bot_name = bot_name;
        in.diff_preset = diff_preset;
        in.force_arch = force_arch;
        in.flags = flags;
        return assign(in);
    }

    PersonaAssignOut assign(const PersonaAssignIn& in) noexcept {
        PersonaAssignOut out{};
        out.preset = sanitize_preset_id(in.diff_preset);
        out.skill_profile = profile_for_preset(out.preset);
        if ((in.flags & kPersonaFlagUncRoster) != 0u) {
            out.skill_profile.unc_roster = true;
        }

        if (in.slot < 0 || in.slot >= kPersonaMaxClients) {
            // Known-bad slot: return safe Rifleman default with ok=false and zero UB.
            out.ok = false;
            out.archetype_id = 13u;
            out.effective_arch_id = 13u;
            out.voice_pool = kPersonMeta[13].voice_pool;
            out.evaluated = script_values_v32(out.skill_profile, 13u);
            return out;
        }

        auto& st = slots_[static_cast<std::size_t>(in.slot)];
        const bool hard_ban_femboy = !allow_femboy_hard_ || ((in.flags & kPersonaFlagDisableFemboy) != 0u);
        const int sanitized_team = (in.team_id == 1 || in.team_id == 2) ? in.team_id : 0;

        int forced_picked = -1;
        if (!in.force_arch.empty()) {
            forced_picked = find_archetype_by_name(in.force_arch);
            if (hard_ban_femboy && forced_picked == 19) forced_picked = 13;  // Remap femboy -> rifleman only on hard ban
        }

        // Round-2+ hydrate-without-reroll (kPersonaFlagPreserveIfAssigned):
        // Preserve existing assignment verbatim when same bot_name (or generic bot<digits> hydrating
        // to/from its real WW2 name) and no diff/pool/force/unc change; if team changed on TDM,
        // still enforce_team_cap() cleanly.
        const std::string_view prev_name(st.bot_name);
        const bool prev_generic = is_generic_bot_name(prev_name);
        const bool in_generic = is_generic_bot_name(in.bot_name);
        const bool name_compatible =
            slot_name_matches(st.bot_name, in.bot_name) ||
            (prev_generic && !in.bot_name.empty()) ||
            (in_generic && !prev_generic);
        if ((in.flags & kPersonaFlagPreserveIfAssigned) != 0u && st.assigned &&
            name_compatible &&
            st.preset == out.preset &&
            st.persona_pool_mode == in.persona_pool_mode &&
            st.skill_profile.unc_roster == out.skill_profile.unc_roster &&
            !(hard_ban_femboy && st.archetype_id == 19u)) {
            const bool force_matches =
                in.force_arch.empty()
                    ? true
                    : (forced_picked >= 0 && st.forced && st.archetype_id == static_cast<std::uint8_t>(forced_picked));
            if (force_matches) {
                if (prev_generic && !in_generic) {
                    store_slot_name(st.bot_name, in.bot_name);
                }
                st.last_chemistry_id = in.chemistry_id;
                st.last_tdm_camper_cap = in.tdm_camper_cap;
                st.last_theme_lifted_mask = in.theme_lifted_mask;
                st.last_flags = in.flags & ~kPersonaFlagPreserveIfAssigned;
                if (in.chem_mults_20 != nullptr) {
                    st.has_chem_mults = true;
                    for (std::size_t i = 0u; i < kArchetypeCount; ++i) st.last_chem_mults[i] = in.chem_mults_20[i];
                }
                if (sanitized_team != st.team_id) {
                    (void)enforce_team_cap(in.slot, sanitized_team, in.team_size, in.is_tdm_mode, in.tdm_camper_cap);
                }
                out.ok = true;
                out.archetype_id = st.archetype_id;
                out.effective_arch_id = st.effective_arch_id;
                out.preset = st.preset;
                out.voice_pool = kPersonMeta[st.archetype_id].voice_pool;
                out.skill_profile = st.skill_profile;
                out.evaluated = st.evaluated;
                return out;
            }
        }

        if (st.assigned && st.archetype_id < kArchetypeCount && arch_counts_[st.archetype_id] > 0u) {
            --arch_counts_[st.archetype_id];
        }

        const bool is_forced = (forced_picked >= 0);
        int picked = forced_picked;
        if (picked < 0) {
            const bool use_leans = ((in.flags & kPersonaFlagDisableNameLeans) == 0u) && !in.bot_name.empty();
            const auto mults = eval_name_leans(in.bot_name, use_leans);
            const std::uint32_t tdm_cap = tdm_hard_camper_cap(in.team_size, in.tdm_camper_cap);
            const bool tdm_cap_hit = in.is_tdm_mode && (sanitized_team == 1 || sanitized_team == 2) &&
                                     (team_hard_camper_count(sanitized_team, in.slot) >= tdm_cap);

            std::array<float, kArchetypeCount> weights{};
            float total = 0.0f;
            const bool femboy_name_ok = is_femboy_name(in.bot_name);
            // Deterministically bind a non-Unc femboy-named bot onto ARCH_FEMBOY (19) when the
            // single match femboy coin hit and no femboy is assigned yet, so effective match rate
            // matches bots_personality_femboy (default 10%) instead of diluting to ~2% against 18 other roles.
            if (use_leans && coin_femboy_ && !hard_ban_femboy && !out.skill_profile.unc_roster &&
                femboy_name_ok && arch_counts_[19] == 0u && in_persona_pool(in.persona_pool_mode, 19u)) {
                picked = 19;
            }
            if (picked < 0) for (std::size_t i = 0u; i < kArchetypeCount; ++i) {
                if (i == 19u && (hard_ban_femboy || !coin_femboy_ || (require_femboy_name_ && !femboy_name_ok))) {
                    continue;
                }
                if (!in_persona_pool(in.persona_pool_mode, i)) continue;
                // Actual Bot skill cap: block auto-roll when preset > Regular (> 2); explicit force_arch bypasses.
                if (i == 7u && static_cast<int>(out.preset) > static_cast<int>(PresetId::kRegular)) continue;
                // Match-level cameo coin gates
                if (i == 11u && !allow_streamer_) continue;
                if (i == 7u && !allow_actualbot_) continue;
                // Wildcard & cameo unique caps (proportional >9v9 + Powder-Keg 2x + Heavy Theme +1 lift for non-cameos)
                const std::uint32_t ucap = effective_unique_cap(i, in.team_size, in.chemistry_id, in.theme_lifted_mask);
                if (ucap > 0u && arch_counts_[i] >= ucap) continue;
                // TDM per-team hard-camper cap
                if (tdm_cap_hit && is_tdm_hard_camper(i)) continue;
                // Per-bot Unc roster filter (4x battledad, 0x zoomer/bot/sweat)
                const int unc_w = persona_unc_roster_weight(i, out.skill_profile.unc_roster);
                if (unc_w <= 0) continue;

                float w = kPersonMeta[i].weight * mults[i] * static_cast<float>(unc_w);
                if (i == 19u && !require_femboy_name_ && coin_femboy_ && arch_counts_[19] == 0u) {
                    w *= 6.0f;
                }
                if (in.chem_mults_20 != nullptr && in.chem_mults_20[i] > 0.0f) {
                    w *= in.chem_mults_20[i];
                }
                if (w <= 0.0f) continue;
                weights[i] = w;
                total += w;
            }
            if (total > 0.0f) {
                const float r = next_unit_f() * total;
                float acc = 0.0f;
                for (std::size_t i = 0u; i < kArchetypeCount; ++i) {
                    if (weights[i] <= 0.0f) continue;
                    acc += weights[i];
                    if (r <= acc) {
                        picked = static_cast<int>(i);
                        break;
                    }
                }
            }
            if (picked < 0) {
                // Safe pool-aware fallback if every weighted candidate was denied
                for (std::size_t i = 0u; i < kArchetypeCount; ++i) {
                    if (i == 19u && (hard_ban_femboy || !coin_femboy_ || (require_femboy_name_ && !femboy_name_ok))) {
                        continue;
                    }
                    if (!in_persona_pool(in.persona_pool_mode, i)) continue;
                    if (tdm_cap_hit && is_tdm_hard_camper(i)) continue;
                    if (persona_unc_roster_weight(i, out.skill_profile.unc_roster) <= 0) continue;
                    picked = static_cast<int>(i);
                    break;
                }
                if (picked < 0) picked = 13;  // Rifleman safe fallback
            }
        }

        const auto arch_u = static_cast<std::uint8_t>(picked);
        ++arch_counts_[arch_u];

        st.assigned = true;
        st.forced = is_forced;
        st.archetype_id = arch_u;
        st.preset = out.preset;
        st.mood = MoodId::kNeutral;
        st.kill_streak = 0;
        st.death_streak = 0;
        st.team_id = sanitized_team;
        st.persona_pool_mode = in.persona_pool_mode;
        st.last_flags = in.flags & ~kPersonaFlagPreserveIfAssigned;
        st.last_chemistry_id = in.chemistry_id;
        st.last_tdm_camper_cap = in.tdm_camper_cap;
        st.last_theme_lifted_mask = in.theme_lifted_mask;
        st.has_chem_mults = (in.chem_mults_20 != nullptr);
        if (in.chem_mults_20 != nullptr) {
            for (std::size_t i = 0u; i < kArchetypeCount; ++i) st.last_chem_mults[i] = in.chem_mults_20[i];
        } else {
            st.last_chem_mults.fill(0.0f);
        }
        store_slot_name(st.bot_name, in.bot_name);
        st.skill_profile = out.skill_profile;

        // Native Gremlin (id 12) rolls a real non-Gremlin, non-ActualBot roster archetype for this life.
        const bool no_femboy_gremlin = hard_ban_femboy || !coin_femboy_;
        const std::uint8_t eff_u = (arch_u == 12u)
                                       ? roll_gremlin_effective_arch(in.slot, sanitized_team, in.team_size,
                                                                     in.is_tdm_mode, no_femboy_gremlin,
                                                                     st.skill_profile.unc_roster, in.tdm_camper_cap)
                                       : arch_u;
        st.effective_arch_id = eff_u;
        ++st.life_rolls;
        st.evaluated = script_values_v32(st.skill_profile, eff_u);

        out.ok = true;
        out.archetype_id = arch_u;
        out.effective_arch_id = eff_u;
        out.voice_pool = kPersonMeta[arch_u].voice_pool;
        out.evaluated = st.evaluated;
        return out;
    }

    // Re-roll Gremlin's effective archetype on respawn (excludes gremlin=12, bot=7, disabled femboy=19,
    // Unc-excluded ids when Unc, and TDM hard-campers when team is already at cap).
    std::uint8_t reroll_gremlin_life(int slot, int team_id, int team_size, bool is_tdm_mode,
                                     int tdm_camper_cap_override = -1) noexcept {
        if (slot < 0 || slot >= kPersonaMaxClients) return 13u;
        auto& st = slots_[static_cast<std::size_t>(slot)];
        if (!st.assigned) return 13u;
        if (team_id == 1 || team_id == 2) {
            st.team_id = team_id;
        }
        if (st.archetype_id != 12u) return st.effective_arch_id;

        const bool no_femboy_gremlin = !allow_femboy_hard_ || !coin_femboy_ || ((st.last_flags & kPersonaFlagDisableFemboy) != 0u);
        const int eff_tdm_cap = (tdm_camper_cap_override >= 0) ? tdm_camper_cap_override : st.last_tdm_camper_cap;
        const std::uint8_t eff_u = roll_gremlin_effective_arch(
            slot, st.team_id, team_size, is_tdm_mode, no_femboy_gremlin, st.skill_profile.unc_roster, eff_tdm_cap);
        st.effective_arch_id = eff_u;
        ++st.life_rolls;
        st.evaluated = script_values_v32(st.skill_profile, eff_u);
        return eff_u;
    }

    // Enforce TDM per-team hard-camper cap on mid-match team swaps. Returns true if archetype changed.
    bool enforce_team_cap(int slot, int new_team_id, int team_size, bool is_tdm_mode,
                          int tdm_camper_cap_override = -1) noexcept {
        if (slot < 0 || slot >= kPersonaMaxClients) return false;
        auto& st = slots_[static_cast<std::size_t>(slot)];
        if (!st.assigned) return false;
        const int sanitized_team = (new_team_id == 1 || new_team_id == 2) ? new_team_id : 0;
        st.team_id = sanitized_team;

        if (!is_tdm_mode || (sanitized_team != 1 && sanitized_team != 2) || st.forced) {
            return false;
        }
        const int eff_tdm_cap = (tdm_camper_cap_override >= 0) ? tdm_camper_cap_override : st.last_tdm_camper_cap;
        const std::uint32_t tdm_cap = tdm_hard_camper_cap(team_size, eff_tdm_cap);
        if (st.archetype_id == 12u) {
            if (is_tdm_hard_camper(st.effective_arch_id) &&
                team_hard_camper_count(sanitized_team, slot) >= tdm_cap) {
                (void)reroll_gremlin_life(slot, sanitized_team, team_size, true, eff_tdm_cap);
                return true;
            }
            return false;
        }
        if (!is_tdm_hard_camper(st.archetype_id)) return false;
        if (team_hard_camper_count(sanitized_team, slot) < tdm_cap) return false;

        PersonaAssignIn re{};
        re.slot = slot;
        re.bot_name = std::string_view(st.bot_name);
        re.diff_preset = static_cast<int>(st.preset);
        re.flags = st.last_flags & ~kPersonaFlagPreserveIfAssigned;
        re.team_id = sanitized_team;
        re.team_size = team_size;
        re.is_tdm_mode = true;
        re.chemistry_id = st.last_chemistry_id;
        re.chem_mults_20 = st.has_chem_mults ? st.last_chem_mults.data() : nullptr;
        re.persona_pool_mode = st.persona_pool_mode;
        re.tdm_camper_cap = eff_tdm_cap;
        re.theme_lifted_mask = st.last_theme_lifted_mask;
        const std::uint8_t prev = st.archetype_id;
        const auto res = assign(re);
        return res.ok && res.archetype_id != prev;
    }

    // Release a disconnected slot so wildcard caps and TDM camper counts never leak.
    void release_slot(int slot) noexcept {
        if (slot < 0 || slot >= kPersonaMaxClients) return;
        auto& st = slots_[static_cast<std::size_t>(slot)];
        if (st.assigned && st.archetype_id < kArchetypeCount && arch_counts_[st.archetype_id] > 0u) {
            --arch_counts_[st.archetype_id];
        }
        st = PersonaSlotState{};
    }

    std::uint32_t team_hard_camper_count(int team_id, int skip_slot = -1) const noexcept {
        if (team_id != 1 && team_id != 2) return 0u;
        std::uint32_t n = 0u;
        for (int s = 0; s < kPersonaMaxClients; ++s) {
            if (s == skip_slot) continue;
            const auto& st = slots_[static_cast<std::size_t>(s)];
            if (!st.assigned || st.team_id != team_id) continue;
            const std::size_t check_id = (st.archetype_id == 12u)
                                             ? static_cast<std::size_t>(st.effective_arch_id)
                                             : static_cast<std::size_t>(st.archetype_id);
            if (is_tdm_hard_camper(check_id)) ++n;
        }
        return n;
    }

    // Read-only mood transition (for banter/HUD telemetry; NEVER modifies skill/aim values!).
    MoodId mood_event(int slot, MoodEventKind ev) noexcept {
        if (slot < 0 || slot >= kPersonaMaxClients) return MoodId::kNeutral;
        auto& st = slots_[static_cast<std::size_t>(slot)];
        if (!st.assigned) return MoodId::kNeutral;
        if (st.skill_profile.never_tilts) {
            st.mood = MoodId::kNeutral;
            return st.mood;
        }
        switch (ev) {
            case MoodEventKind::kKill:
                st.death_streak = 0;
                ++st.kill_streak;
                if (st.kill_streak >= 4) st.mood = MoodId::kCocky;
                else if (st.kill_streak >= 2) st.mood = MoodId::kHot;
                else st.mood = MoodId::kNeutral;
                break;
            case MoodEventKind::kDeath:
                st.kill_streak = 0;
                ++st.death_streak;
                if (st.death_streak >= 4) st.mood = MoodId::kTilted;
                else if (st.death_streak >= 2) st.mood = MoodId::kRattled;
                else st.mood = MoodId::kNeutral;
                break;
            case MoodEventKind::kStreak:
                st.death_streak = 0;
                st.mood = MoodId::kCocky;
                break;
            case MoodEventKind::kRevenge:
                st.death_streak = 0;
                st.mood = MoodId::kHot;
                break;
            case MoodEventKind::kReset:
            default:
                st.kill_streak = 0;
                st.death_streak = 0;
                st.mood = MoodId::kNeutral;
                break;
        }
        return st.mood;
    }

    const PersonaSlotState* slot_state(int slot) const noexcept {
        if (slot < 0 || slot >= kPersonaMaxClients) return nullptr;
        return &slots_[static_cast<std::size_t>(slot)];
    }

    std::uint32_t archetype_count(std::size_t arch_id) const noexcept {
        return (arch_id < kArchetypeCount) ? arch_counts_[arch_id] : 0u;
    }

private:
    static void store_slot_name(char (&dst)[64], std::string_view src) noexcept {
        const std::size_t n = (src.size() < 63u) ? src.size() : 63u;
        if (n > 0u) std::memcpy(dst, src.data(), n);
        dst[n] = '\0';
    }

    static bool slot_name_matches(const char (&dst)[64], std::string_view src) noexcept {
        const std::size_t n = (src.size() < 63u) ? src.size() : 63u;
        return std::string_view(dst) == src.substr(0u, n);
    }

    static bool is_generic_bot_name(std::string_view name) noexcept {
        // Matches _bot_names.gsc::is_generic_bot_name(): empty or "bot<digits>" (case-insensitive)
        if (name.empty()) return true;
        if (name.size() < 4u) return false;
        if (std::tolower(static_cast<unsigned char>(name[0])) != 'b' ||
            std::tolower(static_cast<unsigned char>(name[1])) != 'o' ||
            std::tolower(static_cast<unsigned char>(name[2])) != 't') {
            return false;
        }
        for (std::size_t i = 3u; i < name.size(); ++i) {
            const unsigned char ch = static_cast<unsigned char>(name[i]);
            if (ch < '0' || ch > '9') return false;
        }
        return true;
    }

    std::uint8_t roll_gremlin_effective_arch(int slot, int team_id, int team_size, bool is_tdm_mode,
                                             bool no_femboy, bool unc_roster,
                                             int tdm_camper_cap_override = 0) noexcept {
        const bool tdm_cap_hit = is_tdm_mode && (team_id == 1 || team_id == 2) &&
                                 (team_hard_camper_count(team_id, slot) >= tdm_hard_camper_cap(team_size, tdm_camper_cap_override));
        std::uint8_t pool[kArchetypeCount]{};
        std::size_t n = 0u;
        for (std::size_t i = 0u; i < kArchetypeCount; ++i) {
            if (i == 12u || i == 7u) continue;  // Never Gremlin (12) or Actual Bot (7) per MW3 _bot_personality.gsc
            if (no_femboy && i == 19u) continue;
            if (unc_roster && persona_is_unc_excluded(i)) continue;
            if (tdm_cap_hit && is_tdm_hard_camper(i)) continue;
            pool[n++] = static_cast<std::uint8_t>(i);
        }
        if (n == 0u) return 0u;  // Rusher fallback (matches MW3 _bot_personality.gsc:1809)
        return pool[next_u32() % static_cast<std::uint32_t>(n)];
    }

    std::uint32_t next_u32() noexcept {
        std::uint32_t x = rng_;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        rng_ = (x != 0u) ? x : 0x5A17C0DEu;
        return rng_;
    }

    float next_unit_f() noexcept {
        return static_cast<float>(next_u32() & 0x00FFFFFFu) * (1.0f / 16777216.0f);
    }

    void reset_match_impl(std::uint32_t seed, int streamer_pct, int actualbot_pct, int femboy_pct,
                          bool require_femboy_name, bool allow_femboy_hard) noexcept {
        rng_ = (seed != 0u) ? seed : 0x5A17C0DEu;
        slots_.fill(PersonaSlotState{});
        arch_counts_.fill(0u);
        allow_streamer_ = (streamer_pct > 0) && (static_cast<int>(next_u32() % 100u) < streamer_pct);
        allow_actualbot_ = (actualbot_pct > 0) && (static_cast<int>(next_u32() % 100u) < actualbot_pct);
        allow_femboy_hard_ = allow_femboy_hard;
        require_femboy_name_ = require_femboy_name;
        if (femboy_pct <= 0) {
            coin_femboy_ = false;
        } else if (femboy_pct >= 100) {
            coin_femboy_ = true;
        } else {
            coin_femboy_ = (static_cast<int>(next_u32() % 100u) < femboy_pct);
        }
    }

    std::uint32_t rng_ = 0x5A17C0DEu;
    bool allow_streamer_ = true;
    bool allow_actualbot_ = true;
    bool allow_femboy_hard_ = true;
    bool coin_femboy_ = true;
    bool require_femboy_name_ = true;
    std::array<PersonaSlotState, static_cast<std::size_t>(kPersonaMaxClients)> slots_{};
    std::array<std::uint32_t, kArchetypeCount> arch_counts_{};
};

}  // namespace botskill
