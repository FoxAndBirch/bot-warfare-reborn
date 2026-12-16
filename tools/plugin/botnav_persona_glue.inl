// botnav_persona_glue.inl -- Unified C++ Difficulty + Personality + Name-Lean + Mood ops (700..702).
// Shared across IW5 and T4 (zero IW5 VAs, zero GSC var cost, mood strictly read-only = 1.0f aim).

namespace personag {

inline botskill::PersonaManager g_persona{};

}  // namespace personag

bool trace_persona_dispatch(botnav::opcodes::BotOp op) {
    using botnav::opcodes::BotOp;
    switch (op) {
        case BotOp::kPersonaAssignV1: {
            // Args: (op, bot_ent, bot_name, diff_preset, [force_arch], [flags])
            int bot_ent = -1;
            if (!arg_int("persona_assign_v1", 1, &bot_ent)) return true;
            std::string bot_name;
            if (arg_given(2)) (void)trace_str(2, &bot_name);
            int diff_preset = static_cast<int>(botskill::PresetId::kRegular);
            if (arg_given(3)) (void)arg_int("persona_assign_v1", 3, &diff_preset);
            std::string force_arch;
            if (arg_given(4)) (void)trace_str(4, &force_arch);
            int flags_i = 0;
            if (arg_given(5)) (void)arg_int("persona_assign_v1", 5, &flags_i);

            const auto res = personag::g_persona.assign(
                bot_ent, bot_name, diff_preset, force_arch, static_cast<std::uint32_t>(flags_i));
            if (res.ok) {
                trace_body_apply_persona(bot_ent, res.archetype_id, res.effective_arch_id, res.skill_profile);
            }

            Scr_MakeArray();
            Scr_AddInt(static_cast<int>(res.archetype_id));
            Scr_AddArray();
            Scr_AddInt(static_cast<int>(res.preset));
            Scr_AddArray();
            Scr_AddString(res.voice_pool ? res.voice_pool : "rifleman");
            Scr_AddArray();
            Scr_AddInt(static_cast<int>(res.effective_arch_id));
            Scr_AddArray();
            Scr_AddInt(res.ok ? 1 : 0);
            Scr_AddArray();
            return true;
        }
        case BotOp::kPersonaMoodEventV1: {
            // Args: (op, bot_ent, event_kind)
            int bot_ent = -1;
            int ev_kind = 4;
            if (!arg_int("persona_mood_event_v1", 1, &bot_ent)) return true;
            if (arg_given(2)) (void)arg_int("persona_mood_event_v1", 2, &ev_kind);
            const auto mood = personag::g_persona.mood_event(
                bot_ent, static_cast<botskill::MoodEventKind>(ev_kind));
            Scr_AddInt(static_cast<int>(mood));
            return true;
        }
        case BotOp::kPersonaResetMatchV1: {
            // Args: (op, [seed], [streamer_pct], [actualbot_pct])
            int seed = 0;
            int streamer_pct = 50;
            int actualbot_pct = 50;
            if (arg_given(1)) (void)arg_int("persona_reset_match_v1", 1, &seed);
            if (arg_given(2)) (void)arg_int("persona_reset_match_v1", 2, &streamer_pct);
            if (arg_given(3)) (void)arg_int("persona_reset_match_v1", 3, &actualbot_pct);
            personag::g_persona.reset_match(static_cast<std::uint32_t>(seed), streamer_pct, actualbot_pct);
            Scr_AddInt(1);
            return true;
        }
        default:
            return false;
    }
}
