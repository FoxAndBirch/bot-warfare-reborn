/* Canonical boot settings. The literal scalar stream is consumed synchronously
   by the generic binder and tools/dvars.py; each declaration names its native
   value type, phase and current owner. No metadata rows or arrays are retained.
   Metadata never clamps a host value or grants an actor purpose/input. */
config_entry( name, value, value_type, phase, owner, migration, context )
{
    if ( migration == "legacy_snapshot" ) config_legacy_snapshot( context );
    config_default( name, value, migration, context );
    if ( migration == "fill_mode" )
    {
        config_fill_migrate( name );
    }
    if ( migration == "legacy_values" ) config_legacy_values( context );
}

/* Emit only the requested phase; each declaration is applied before the next. */
config_schema( phase, context )
{
    if ( phase == "gate" )
    {
        config_entry( "bots_main", true, "bool", "gate", "_bot", "none", context );
    }
    if ( phase == "route" )
    {
        config_entry( "bots_foot_step_units", 24, "int", "route", "_bot_episode", "none", context );
        config_entry( "bots_dials_debug", 0, "int", "route", "_bot_episode", "none", context );
        config_entry( "bots_log_mirror", 0, "int", "route", "_bot_utility", "none", context );
    }
    if ( phase == "boot" )
    {
        config_entry( "bots_main_GUIDs", "", "string", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_main_debug", 0, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_main_firstIsHost", false, "bool", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_main_waitForHostTime", 10.0, "float", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_wait_human_start", -1, "int", "boot", "_bot_nextmatch", "none", context );
        config_entry( "bots_wait_human_timeout", 0, "int", "boot", "_bot_nextmatch", "none", context );
        config_entry( "bots_match_start_time", -1, "int", "boot", "_bot_nextmatch", "none", context );
        config_entry( "bots_main_kickBotsAtEnd", false, "bool", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_manage_add", 0, "int", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_manage_fill", 0, "int", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_manage_fill_spec", true, "bool", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_manage_fill_mode", 0, "int", "boot", "_bot_lobby", "fill_mode", context );
        config_entry( "bots_manage_fill_kick", false, "bool", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_manage_fill_watchplayers", false, "bool", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_team", "autoassign", "string", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_team_amount", 0, "int", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_team_force", false, "bool", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_team_mode", 0, "int", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_team_human_bias", true, "bool", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_team_lives_hold", true, "bool", "boot", "_bot", "none", context );
        config_entry( "bots_team_keep_restart", true, "bool", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_class_repick_hold", true, "bool", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_team_debug", 0, "int", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_skill", "regular", "string", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_skill_own_team", "same", "string", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_skill_mix", "4,5,4,1", "string", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_skill_mix_axis", "", "string", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_skill_mix_allies", "", "string", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_skill_mix_sel", 1, "int", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_skill_min", 1, "int", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_skill_max", 0, "int", "boot", "_bot_lobby", "none", context );
        config_entry( "bots_diff_live", 1, "int", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_diff_reset", 0, "int", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_skill_sheet", 1, "int", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_skill_unc_cameo", 50, "int", "boot", "_bot_difficulty", "none", context );
        config_entry( "bots_lobby_init_skill", "", "string", "boot", "_bot_identity", "none", context );
        config_entry( "bots_lobby_init_unc", "", "string", "boot", "_bot_identity", "none", context );
        config_entry( "bots_lobby_tiers_stale", 0, "int", "boot", "_bot_identity", "none", context );
        config_entry( "bots_loadout_force_secondary", "", "string", "boot", "_bot_personality", "none", context );
        config_entry( "bots_loadout_force_lethal", "", "string", "boot", "_bot_personality", "none", context );
        config_entry( "bots_loadout_debug", 0, "int", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_equip_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_obj_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_obj_hq_hold_max", 600, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_obj_tdef_run", 1000, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_obj_tdef_threat", 800, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_equip_loadout", 1, "int", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_equip_model", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_equip_hold_dot", 70, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_equip_pickup_dist", 600, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_equip_pickup_settle", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_c4_selfsafe", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_c4_safe_dist", 256, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_c4_shoot_mindist", 300, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_loadout_force_primary", "", "string", "boot", "_menu", "none", context );
        config_entry( "bots_loadout_force_tactical", "", "string", "boot", "_bot_personality", "none", context );
        config_entry( "bots_loadout_reasonable", false, "bool", "boot", "_bot_config", "legacy_snapshot", context );
        config_entry( "bots_loadout_allow_op", true, "bool", "boot", "_bot_config", "legacy_values", context );
        config_entry( "bots_loadout_riot_shields", true, "bool", "boot", "_bot_loadout", "legacy_shield", context );
        config_entry( "bots_loadout_offensive_launchers", true, "bool", "boot", "_bot_loadout", "legacy_op", context );
        config_entry( "bots_loadout_weapon_tubes", true, "bool", "boot", "_bot_loadout", "legacy_op", context );
        config_entry( "bots_loadout_stealth_perks", true, "bool", "boot", "_bot_loadout", "legacy_op", context );
        config_entry( "bots_loadout_deathstreaks", 1, "int", "boot", "_bot_loadout", "legacy_op", context );
        config_entry( "bots_loadout_alt_streaks", true, "bool", "boot", "_bot_loadout", "legacy_op", context );
        config_entry( "bots_loadout_mines", true, "bool", "boot", "_bot_loadout", "none", context );
        // Class roles: 1 builds the frozen class set at connect (custom1 general, custom2..9 the jobs of
        // _bot_kitjobs, custom10..13 variations), and nothing rewrites a class afterwards. 0 uses five classes.
        config_entry( "bots_loadout_roles", 0, "int", "boot", "_bot_loadout", "none", context );
        // Dynamic class changes: 1 enables favorites and situational class switches.
        config_entry( "bots_class_change", 1, "int", "boot", "_bot_loadout", "none", context );
        // Print-only telemetry (class-changes-and-sky-guns 4): 1 logs skyrow, kitask and kitheld fields. 0 ships.
        config_entry( "bots_class_change_debug", 0, "int", "boot", "_bot_loadout", "none", context );
        // How strongly a sight-line taste (the sniper types, the long job) leans to a gun's zoom, percent: at 100 a
        // 15-degree scope is drawn 3.3x as often as an iron sight among equally fit guns; 0 ignores zoom; at most 400.
        config_entry( "bots_loadout_zoom_lean", 100, "int", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_loadout_rank", -3, "int", "boot", "_bot_identity", "none", context );
        config_entry( "bots_loadout_rank_spread", 8, "int", "boot", "_bot_identity", "none", context );
        config_entry( "bots_loadout_prestige", -2, "int", "boot", "_bot_identity", "none", context );
        config_entry( "bots_play_move", true, "bool", "boot", "_bot_streaks", "none", context );
        config_entry( "bots_play_knife", true, "bool", "boot", "_bot_episode", "none", context );
        // TEST ONLY: meleecyc prints when a fight owns a melee lease while the hands switch, reload or cancel.
        config_entry( "bots_meleecyc_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_play_fire", true, "bool", "boot", "_bot_episode", "none", context );
        config_entry( "bots_play_nade", true, "bool", "boot", "_bot_episode", "none", context );
        config_entry( "bots_play_rocket", true, "bool", "boot", "_bot_episode", "none", context );
        config_entry( "bots_offensive_launcher_play", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_launcher_tempo", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_mine_tempo", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_sky_uav", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_nade_probe", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_throw_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_nade_selfsee_hud", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_nade_mate_mild", 50, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_guard", 1, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_self_maxdmg", 50, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_self_maxeffect", 200, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_bank_wide", 1, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_turnaway", 1, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_nade_safe", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_nade_safe_margin", 128, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_cook_margin", 500, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_safe_debug", 0, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_avoid", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_contact_memory_ms", 12000, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_contact_gone_ms", 150, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_contact_reroll_ms", 3000, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_contact_respond", 1, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_contact_preaim", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_contact_approach_dot", 50, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_contact_glance_every_ms", 3000, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_contact_glance_ms", 600, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_contact_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_look_ladder", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_look_intel_ms", 6000, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_look_intel_dist", 2000, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_look_exit_ms", 1000, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_look_side", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_look_killer", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_notice", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_notice_near", 280, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_notice_near_dot", 42, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_notice_react_pct", 72, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_sight_wait_model", 2, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_sight_wait_debug", 0, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_sight_wait_max", 1.2, "float", "boot", "_bot_internal", "none", context );
        config_entry( "bots_sight_wait_degrees", 30, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_sight_wait_ms", 1000, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_sight_points_probe", 0, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_notice_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_renotice_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_renotice", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_renotice_body_u", 48, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_renotice_stream", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_nade_vanish", 1, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_nade_vanish_lead", 220, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_nade_follow", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_nade_follow_push", 150, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_follow_hit", 300, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_gamble", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_nade_vanish_minlead", 110, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_nade_predict", 1, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_nade_bounceguard", 1, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_nade_bodies", 1, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_nade_bank_ms", 500, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_nade_vanish_tries", 3, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_lost_respond", 1, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_lost_cooldown", 6000, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_lost_bail_hp", 45, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_lost_bail_dry", 20, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_lost_bail_hops", 3, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_lost_bail_ms", 5000, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_cover_graph", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_cover_bail_min", 300, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_cover_debug", 0, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_path_debug", 0, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_path_density_probe", 0, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_path_units", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_path_badlink", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_path_badlink_secs", 60, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_path_badlink_pen", 5, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_path_badlink_cap", 20, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_path_floor", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_path_floor_dz", 48, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_goal_debug", 0, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_claim_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_supply_debug", 0, "int", "boot", "_bot_script", "none", context );
        config_entry( "bots_goal_clear_own", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_threat_debug", 0, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_intel_lob_vis", 0, "int", "boot", "_bot_utility", "none", context );
        config_entry( "bots_smoke_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_smoke_tactics", 2, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_smoke_pb_dist", 100, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_remote_debug", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_veg_gate", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_native_eyes", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_native_eyes_killtail", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_native_belief", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_native_body", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_aim_curve", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_combat_view_mode", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_hip_step_stride", 4, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_native_corridor", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_native_brain", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_brain_chemistry", -1, "int", "boot", "_bot_personality", "none", context );
        config_entry( "bots_personality_femboy", 10, "int", "boot", "_bot_personality", "none", context );
        config_entry( "bots_fast_move", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_sky_guns", 2, "int", "boot", "_bot_modes", "none", context );
        config_entry( "bots_sky_shadow", 1, "int", "boot", "_bot_modes", "none", context );
        config_entry( "bots_reflex_knife_delay", 220, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_senses_handover", 0, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_senses_hit_arc", 60, "int", "boot", "_bot_script", "none", context );
        config_entry( "bots_senses_remote_blind", 0, "int", "boot", "_bot_minimap", "none", context );
        config_entry( "bots_hearing", 2, "int", "boot", "_bot_minimap", "none", context );
        config_entry( "bots_hearing_v2", 1, "int", "boot", "_bot_minimap", "none", context );
        config_entry( "bots_quiet_approach", 1, "int", "boot", "_bot_minimap", "none", context );
        config_entry( "bots_living_rework", 1, "int", "boot", "_bot_episode", "none", context );
        // Team coordination defaults (keep experimental switches and bots_antics_envy OFF by default).
        config_entry( "bots_trade_gap", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_route_split", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_attack_roles", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_corner_pace", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_lost_sight", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_belief_motion", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_room_check", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_view_hold", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_mover_memory", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_block_known", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_go_around", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_frozen_clock", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_goal_flips", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_drop_fix", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_fight_legs", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_walk_stall_avoid", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_viewkick_fix", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_sd_fix", 1, "int", "boot", "_bot_modes", "none", context );
        config_entry( "bots_sd_def_offense", 1, "int", "boot", "_bot_modes", "none", context );
        config_entry( "bots_tact_lowcover", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_tact_covpath", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_tact_corners", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_tact_offangle", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_tact_vantages", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_nade_tempo", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_rides", 1, "int", "boot", "_bot_streaks", "none", context );
        config_entry( "bots_gun_swap_back", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_low_clip_reload", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_arrival_crouch", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_ambush_prone", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_prone_use", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_jumpshot_use", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_crouch_weave", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_hold_patience", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_pre_ads_move", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_foresight", 1, "int", "boot", "_bot_episode", "none", context );
        // Mode strategies, tactical utility, corner clearing, and team-size-aware hunt spread enabled by default.
        config_entry( "bots_mode_strategy", 1, "int", "boot", "_bot_modes", "none", context );
        config_entry( "bots_tactical_utility", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_push_clear", 1, "int", "boot", "_bot_script", "none", context );
        config_entry( "bots_hunt_spread", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_social", 1, "int", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_social_counter", 1, "int", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_social_counter_deaths", 6, "int", "boot", "_bot_loadout", "none", context );
        config_entry( "bots_aim_bone_trace", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_aim_substeps", 4, "int", "boot", "_menu", "none", context );
        config_entry( "bots_antics", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_antics_envy", false, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_antics_envy_deaths", 3, "int", "boot", "_menu", "none", context );
        config_entry( "bots_antics_grudge", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_antics_grudge_max", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_antics_tbag", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_fight_stance", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_ks_debug", 0, "int", "boot", "_menu", "none", context );
        config_entry( "bots_ks_model", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_ks_rekit", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_move", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_move_dance", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_move_press", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_move_relook", 6, "int", "boot", "_menu", "none", context );
        config_entry( "bots_move_reroll", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_move_speed", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_path_links", 1, "int", "boot", "_menu", "none", context );
        config_entry( "bots_recoil", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_burst", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_range", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_scale", 100, "int", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_semi", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_semi_class", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_semi_gain", 100, "int", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_semi_raw", 0, "int", "boot", "_menu", "none", context );
        config_entry( "bots_recoil_sway", 60, "int", "boot", "_menu", "none", context );
        config_entry( "bots_reflex", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_reflex_cone", 100, "int", "boot", "_menu", "none", context );
        config_entry( "bots_reflex_knife", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_reflex_knife_pct", 25, "int", "boot", "_menu", "none", context );
        config_entry( "bots_reflex_swap", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_reflex_swap_gain", 250, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_senses_cover", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_senses_gunfire", 2200, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses_investigate", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_senses_nearmiss", 250, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses_react_wait", 0, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses_silenced", 800, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses_steps_level", 100, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses_steps_mask", 200, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses_steps_mask_ms", 300, "int", "boot", "_menu", "none", context );
        config_entry( "bots_senses_steps_quiet", 50, "int", "boot", "_menu", "none", context );
        config_entry( "bots_buddy_human", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_buddy_pairs", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_social_hunt", true, "bool", "boot", "_menu", "none", context );
        config_entry( "bots_social_hunt_bots", 2, "int", "boot", "_menu", "none", context );
        config_entry( "bots_social_hunt_streak", 5, "int", "boot", "_menu", "none", context );
        config_entry( "bots_route_spread", 50, "int", "boot", "_menu", "none", context );
        config_entry( "bots_battlefront_v1", 3, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_obj_tactics", 1, "int", "boot", "_bot_episode", "none", context );
        config_entry( "bots_remote_cold_speed", 60, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_remote_cold_shot_ms", 500, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_remote_cold_notice_ms", 1000, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_remote_cold_lose_ms", 1500, "int", "boot", "_bot_internal", "none", context );
        config_entry( "bots_remote_pred_choose_ms", 1500, "int", "boot", "_bot_streaks", "none", context );
        config_entry( "bots_remote_pred_cluster_u", 400, "int", "boot", "_bot_streaks", "none", context );
        config_entry( "bots_ks_roundend_pct", 60, "int", "boot", "_bot_script", "none", context );
    }
    if ( phase == "crates" )
    {
        config_entry( "bots_choose_crate", 1, "int", "crates", "_bot_script", "none", context );
        config_entry( "bots_choose_turret", 1, "int", "crates", "_bot_episode", "none", context );
    }
    if ( phase == "equipment" )
    {
        config_entry( "bots_choose_equip", 1, "int", "equipment", "_bot_episode", "none", context );
        config_entry( "bots_equip_mine_spot", 0, "int", "equipment", "_bot_episode", "none", context );
    }
    if ( phase == "final" )
    {
        config_entry( "bots_lost_exits", 1, "int", "final", "_bot_internal", "none", context );
        config_entry( "bots_lost_exits_max", 6, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_predict_move", 1, "int", "final", "_bot_internal", "none", context );
        config_entry( "bots_predict_learn", 1, "int", "final", "_bot_utility", "none", context );
        config_entry( "bots_predict_hit_r", 200, "int", "final", "_bot_utility", "none", context );
        config_entry( "bots_predict_min_n", 4, "int", "final", "_bot_utility", "none", context );
        config_entry( "bots_predict_trust_pct", 50, "int", "final", "_bot_utility", "none", context );
        config_entry( "bots_intel_walk", 1, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_intel_walk_scale", 100, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_intel_revenge_conf", 50, "int", "final", "_bot_script", "none", context );
        config_entry( "bots_killcam_cue", 0, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_killcam_debug", 0, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_lost_debug", 0, "int", "final", "_bot_internal", "none", context );
        config_entry( "bots_predict_hops", 1, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_predict_minspeed", 60, "int", "final", "_bot_utility", "none", context );
        config_entry( "bots_predict_use", 0, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_predict_delay", 2000, "int", "final", "_bot_utility", "none", context );
        config_entry( "bots_predict_debug", 0, "int", "final", "_bot_utility", "none", context );
        config_entry( "bots_intel_jump_delay", 120, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_intel_hunch", 100, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_intel_lethal_conf", 70, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_intel_cooldown", 8000, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_intel_debug", 0, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_rocket_flight_debug", 0, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_launcher_settle", 120, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_launcher_settle_near", 800, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_launcher_settle_far", 1400, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_launcher_safe", 230, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_rocket_ring_radius", 4, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_launcher_splash", 0, "int", "final", "_bot_internal", "none", context );
        config_entry( "bots_launcher_splash_gain", 10, "int", "final", "_bot_internal", "none", context );
        config_entry( "bots_launcher_splash_debug", 0, "int", "final", "_bot_internal", "none", context );
        config_entry( "bots_launcher_lost", 1, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_play_rocket_min", 800, "int", "final", "_bot_episode", "none", context );
        config_entry( "bots_play_take_carepackages", true, "bool", "final", "_bot_script", "none", context );
        config_entry( "bots_play_obj", true, "bool", "final", "_menu", "none", context );
        config_entry( "bots_play_camp", true, "bool", "final", "_menu", "none", context );
        config_entry( "bots_play_jumpdrop", true, "bool", "final", "_bot_episode", "none", context );
        config_entry( "bots_play_target_other", true, "bool", "final", "_menu", "none", context );
        config_entry( "bots_play_killstreak", true, "bool", "final", "_bot_script", "none", context );
        config_entry( "bots_play_ads", true, "bool", "final", "_bot_episode", "none", context );
        config_entry( "bots_play_aim", true, "bool", "final", "_bot_episode", "none", context );
        config_entry( "bots_tactical_bundle", 1, "int", "final", "_bot_bundle", "none", context );
    }
}

/* Missing means the same empty dvar string as before, including explicit "". */
config_default( name, value, migration, context )
{
    if ( getdvar( name ) != "" ) return;
    setdvar( name, value );
    if ( migration == "legacy_shield" && ( context.had_op || context.had_reasonable ) )
        setdvar( name, context.op && !context.reasonable );
    else if ( migration == "legacy_op" && context.had_op )
        setdvar( name, context.op );
}

/* Snapshot explicit legacy presence BEFORE the two missing defaults are bound. */
config_legacy_snapshot( context )
{
    context.had_reasonable = getdvar( "bots_loadout_reasonable" ) != "";
    context.had_op = getdvar( "bots_loadout_allow_op" ) != "";
}

config_legacy_values( context )
{
    context.op = getdvarint( "bots_loadout_allow_op" );
    context.reasonable = getdvarint( "bots_loadout_reasonable" );
}

/* Historical configuration numbering, not a new fill policy or value clamp. */
config_fill_migrate( name )
{
    mode = getdvarint( name );
    if ( mode == 2 ) setdvar( name, 0 );
    else if ( mode == 3 ) setdvar( name, 1 );
    else if ( mode == 5 ) setdvar( name, 4 );
}

/* False only when the staged table's stub (datablock-v1) could not read it from botnav.dll: the source table
   returns nothing, which is true. _bot.gsc's init does not start the bots on false. */
config_bind( phase )
{
    context = spawnstruct();
    ok = config_schema( phase, context );
    return !isdefined( ok ) || ok;
}
