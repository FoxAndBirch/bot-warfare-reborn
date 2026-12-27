// botnav_brain_glue.cpp -- /EHa engine-memory & SEH glue TU for Native Enemy-Belief
// and Native Tactical Brain / Kit / Smoke / Offangle routers.

#include "botnav_plugin_api.hpp"
#include "hal/brain_parity.hpp"

namespace botplug {

#include "botnav_belief_glue.inl"
#include "botnav_brain_glue.inl"

// Tactical Utility Play 1: forward ev_damage_v2 / flash_hit ordnance hitmarkers directly into BrainEngine.
void on_ordnance_hitmarker_hook(int attacker_ent, int victim_ent, const char* weapon, bool hit_blast_shield,
                                std::int32_t now_ms) {
    if (!weapon || !weapon[0] || attacker_ent < 0 || attacker_ent >= static_cast<int>(botbrain::kMaxBots)) return;
    if (victim_ent == attacker_ent) return;
    const bool is_tac = (std::strstr(weapon, "flash") != nullptr) ||
                        (std::strstr(weapon, "concussion") != nullptr) ||
                        (std::strstr(weapon, "stun") != nullptr) ||
                        (std::strstr(weapon, "emp_grenade") != nullptr);
    const bool is_lethal = !is_tac && ((std::strstr(weapon, "frag") != nullptr) ||
                                       (std::strstr(weapon, "semtex") != nullptr) ||
                                       (std::strstr(weapon, "c4") != nullptr));
    if (!is_tac && !is_lethal) return;

    const auto& as = eyesg::g_eyes.snap(attacker_ent);
    if (!as.active) return;
    if (victim_ent >= 0 && victim_ent < botnav::eyes::kMaxEnts) {
        const bool teambased = beliefg::g_belief.loaded()
            ? beliefg::g_belief.teambased()
            : ((braing::g_match.mode_flags & botbrain::kModeFlagTeambased) != 0u);
        const auto& vs = eyesg::g_eyes.snap(victim_ent);
        if (teambased && vs.active && as.team != 0 && vs.team == as.team) return;
    }

    // Honest hit direction only: project from the attacker's own facing without reading victim coordinates.
    const float yaw_rad = as.viewangles.y * 0.01745329252f;
    const botbrain::Vec3f hit_pt{as.origin.x + std::cos(yaw_rad) * 320.0f,
                                 as.origin.y + std::sin(yaw_rad) * 320.0f,
                                 as.origin.z};
    braing::g_brain.on_ordnance_hitmarker(attacker_ent, hit_pt, true, hit_blast_shield, is_tac, now_ms);
}

// Difficulty v3.2: forward kBodySkillProfileV1 (307) live BotSkillProfile directly into BrainEngine.
void on_bot_skill_profile_hook(int bot_ent, const botskill::BotSkillProfile& prof) {
    braing::g_brain.set_bot_skill_profile(bot_ent, prof);
}

botskill::BotSkillProfile trace_brain_skill_profile(int bot_ent, bool* out_sheet_on) {
    if (out_sheet_on) *out_sheet_on = braing::g_brain.skill_sheet_on();
    return braing::g_brain.bot_skill_profile(bot_ent);
}

}  // namespace botplug
