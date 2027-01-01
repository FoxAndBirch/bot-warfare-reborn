#pragma once
// Part 2 of the input recorder: the mover (CorridorStepper) and the body (BodyPlanner)
// (for Step 3 of). It writes into the same file as
// botnav_input_record.hpp, whose rules hold here too: every input in order, field by field with names, and
// kBodyFieldsComplete stops the build if a struct has a field that its list lacks.
//
// Both engines ask the caller questions through callbacks (routes, the next step, glass, jump programs, walkable
// points, teammates in the line of fire, how far a launcher shot gets). Each question and its answer is recorded
// right after the call that asked it. Without an open recorder, the callbacks are passed on unchanged.
//
// THE BODY'S SLOT. plan_bot reads and writes the slot it shares with the tick DLL, which changes it between calls.
// So the whole slot is recorded before each call. Only the 4-byte words that changed since this bot's last record
// are written (slot_delta). Its layout is fixed by the size checks in bot_body_abi.hpp, and the file names its
// version and size. The result is a checksum of the slot after the call, with the fields that help most if it differs.
#include "botnav_body_planner.hpp"
#include "botnav_corridor.hpp"
#include "botnav_input_record.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <utility>

namespace botrec {

using BodyVec = botbody::Vec3f;

static_assert(std::is_trivially_copyable_v<botbody::BotBodySlot> && sizeof(botbody::BotBodySlot) % 4u == 0u);
constexpr std::size_t kSlotWords = sizeof(botbody::BotBodySlot) / 4u;
using SlotWords = std::array<std::uint32_t, kSlotWords>;

// ------------------------------------------------------------------------------------------------ The messages
struct MoverArmAir {
    std::int32_t ent = -1;
    BodyVec land{};
    std::int32_t now_ms = 0;
    bool sprint = false, ads = false, ok = false;
};
// callbacks: which ones the caller gave, as bits in the order of CorridorCallbacks.
struct MoverStep { std::int32_t ent = -1; std::uint32_t callbacks = 0; botcorridor::CorridorIn in{}; };
struct MoverPlan {
    std::int32_t ent = -1;
    BodyVec start{}, goal{};
    Bytes avoid;  // link ids, u32
    std::int32_t health = 0;
    bool found = false, deferred = false;
};
struct MoverNext { std::int32_t ent = -1; BodyVec pos{}, vel{}; botcorridor::NextStep step{}; };
struct MoverGlass { std::uint32_t link = 0; BodyVec take{}, land{}; bool broken = false; };
struct MoverArm { std::int32_t ent = -1; std::uint32_t link = 0; std::int32_t health = 0; bool ok = false; };
struct MoverPoll { std::int32_t ent = -1; std::uint32_t result = 0; };
struct MoverAbort { std::int32_t ent = -1; std::string why; };
struct MoverWalkable { BodyVec at{}; bool yes = false; };
struct MoverPointStance { BodyVec at{}; std::int32_t stance = 1; };
struct MoverOut { std::int32_t ent = -1; botcorridor::CorridorOut out{}; };

struct BodyProfile { std::int32_t ent = -1; botbody::BotProfile profile{}; };
struct BodyPlan {
    std::int32_t ent = -1;
    bool friendly = false, launcher = false;  // which callbacks the caller gave
    std::uint32_t abi = 0, slot_size = 0;
    botbody::PlannerIn in{};
    Bytes slot_delta;
};
struct BodyFriendly { std::int32_t ent = -1; BodyVec eye{}, end{}; bool hit = false; };
struct BodyLauncher { std::int32_t ent = -1; BodyVec eye{}, target{}; float dist = 0.0f; };
struct BodyOut {
    std::int32_t ent = -1;
    botbody::BodyStateOut out{};
    std::uint32_t view_tier = 0, hold_mask = 0, pulse_mask = 0, pulse_gen = 0;
    float target_pitch = 0.0f, target_yaw = 0.0f;
    std::uint64_t slot_checksum = 0;
};

// ------------------------------------------------------------------------------------------------ Their fields
template <class V> constexpr void fields(V& v, MoverArmAir& m) {
    v("ent", m.ent); v("land", m.land); v("now_ms", m.now_ms); v("sprint", m.sprint); v("ads", m.ads); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, botcorridor::CorridorIn& m) {
    v("now_ms", m.now_ms); v("alive", m.alive); v("remote_or_dead", m.remote_or_dead);
    v("corridor_enabled", m.corridor_enabled); v("goal_active", m.goal_active); v("goal_seq", m.goal_seq);
    v("goal_pos", m.goal_pos); v("goal_radius", m.goal_radius); v("urgency_01", m.urgency_01);
    v("stance_pref", m.stance_pref); v("pace_pref", m.pace_pref); v("origin", m.origin); v("velocity", m.velocity);
    v("viewangles", m.viewangles); v("pm_flags", m.pm_flags); v("on_ground", m.on_ground);
    v("max_walk_speed", m.max_walk_speed); v("max_sprint_speed", m.max_sprint_speed); v("health", m.health);
    v("has_target", m.has_target); v("hold_fire_hands", m.hold_fire_hands); v("fm_tail_active", m.fm_tail_active);
    v("combat_strafe_yield", m.combat_strafe_yield); v("kill_tail_yield", m.kill_tail_yield);
    v("hold_links", m.hold_links); v("bias", m.bias);
    v("replan_free", m.replan_free); v("hold_frozen_clock", m.hold_frozen_clock);
    v("block_mask", m.block_mask); v("mover_memory", m.mover_memory);
    v("go_around_on", m.go_around_on); v("pause_stuck_clock", m.pause_stuck_clock);
    v("go_around_walk", m.go_around_walk); v("drop_fix", m.drop_fix);
    v("force_replan_free", m.force_replan_free); v("mate_detour_exempt", m.mate_detour_exempt);
    v("target_visible", m.target_visible); v("go_around_no_fit", m.go_around_no_fit);
    v("has_avoid_bend", m.has_avoid_bend); v("avoid_bend_pt", m.avoid_bend_pt);
    v("avoid_bend_keep_route", m.avoid_bend_keep_route);
    v("late_crouch", m.late_crouch); v("link_stance_fix", m.link_stance_fix);
    v("pm_time_ms", m.pm_time_ms); v("mantle_fix", m.mantle_fix);
    v("eye_offset_z", m.eye_offset_z);
}
template <class V> constexpr void fields(V& v, MoverStep& m) {
    v("ent", m.ent); v("callbacks", m.callbacks); v.part("in.", m.in);
}
template <class V> constexpr void fields(V& v, MoverPlan& m) {
    v("ent", m.ent); v("start", m.start); v("goal", m.goal); v("avoid", m.avoid); v("health", m.health);
    v("found", m.found); v("deferred", m.deferred);
}
template <class V> constexpr void fields(V& v, botcorridor::NextStep& m) {
    v("kind", m.kind); v("point", m.point); v("land", m.land); v("area_stance", m.area_stance);
    v("link_id", m.link_id); v("link_kind", m.link_kind); v("yaw", m.yaw); v("vmin", m.vmin); v("vmax", m.vmax);
    v("runup", m.runup); v("has_meta", m.has_meta); v("meta_flags", m.meta_flags); v("norm_x", m.norm_x);
    v("norm_y", m.norm_y); v("top_x", m.top_x); v("top_y", m.top_y); v("catch_z", m.catch_z);
    v("has_look_ahead", m.has_look_ahead); v("look_ahead", m.look_ahead);
    v("landing_mate_blocked", m.landing_mate_blocked);
}
template <class V> constexpr void fields(V& v, MoverNext& m) {
    v("ent", m.ent); v("pos", m.pos); v("vel", m.vel); v.part("step.", m.step);
}
template <class V> constexpr void fields(V& v, MoverGlass& m) {
    v("link", m.link); v("take", m.take); v("land", m.land); v("broken", m.broken);
}
template <class V> constexpr void fields(V& v, MoverArm& m) {
    v("ent", m.ent); v("link", m.link); v("health", m.health); v("ok", m.ok);
}
template <class V> constexpr void fields(V& v, MoverPoll& m) { v("ent", m.ent); v("result", m.result); }
template <class V> constexpr void fields(V& v, MoverAbort& m) { v("ent", m.ent); v("why", m.why); }
template <class V> constexpr void fields(V& v, MoverWalkable& m) { v("at", m.at); v("yes", m.yes); }
template <class V> constexpr void fields(V& v, MoverPointStance& m) { v("at", m.at); v("stance", m.stance); }
template <class V> constexpr void fields(V& v, botcorridor::CorridorOut& m) {
    v("goal_status", m.goal_status); v("body_flags", m.body_flags); v("link_kind", m.link_kind);
    v("step_kind", m.step_kind); v("move_action", m.move_action); v("move_target", m.move_target);
    v("move_flags", m.move_flags); v("hard_lock_view", m.hard_lock_view); v("hard_lock_pitch", m.hard_lock_pitch);
    v("hard_lock_yaw", m.hard_lock_yaw); v("want_glass_melee", m.want_glass_melee); v("glass_aim_pt", m.glass_aim_pt);
    v("has_corridor_look", m.has_corridor_look); v("corridor_look_pt", m.corridor_look_pt);
    v("mantle_look_active", m.mantle_look_active);
    v("impromptu_air_active", m.impromptu_air_active);
    v("impromptu_want_midair_ads", m.impromptu_want_midair_ads); v("link_next", m.link_next);
}
template <class V> constexpr void fields(V& v, MoverOut& m) { v("ent", m.ent); v.part("out.", m.out); }

template <class V> constexpr void fields(V& v, botskill::Block& m) {
    v("mouse_sens", m.mouse_sens); v("droop_deg", m.droop_deg); v("comfort_deg", m.comfort_deg);
    v("comfort_cap", m.comfort_cap); v("lag_s", m.lag_s); v("follow_speed", m.follow_speed);
    v("follow_time", m.follow_time); v("follow_damping", m.follow_damping); v("flick_time", m.flick_time);
    v("turn_deg_s", m.turn_deg_s); v("own_move_tau_s", m.own_move_tau_s); v("pull_gain", m.pull_gain);
    v("pull_delay_s", m.pull_delay_s); v("shake_bar", m.shake_bar); v("overshoot", m.overshoot); v("style", m.style);
    v("drag_scope", m.drag_scope); v("cross_cone_deg", m.cross_cone_deg); v("pre_ads", m.pre_ads);
    v("midair_ads", m.midair_ads); v("aim_error_mult", m.aim_error_mult); v("cook_margin_s", m.cook_margin_s);
    v("semi_floor_ms", m.semi_floor_ms); v("kill_lo_ms", m.kill_lo_ms); v("kill_hi_ms", m.kill_hi_ms);
    v("held_corner_pct", m.held_corner_pct); v("held_corner_min_ms", m.held_corner_min_ms);
    v("wait_spread_pct", m.wait_spread_pct); v("slow_chance_pct", m.slow_chance_pct);
    v("dist_slow_ms_per_1000u", m.dist_slow_ms_per_1000u); v("dist_slow_cap_ms", m.dist_slow_cap_ms);
    v("head_aim_pct", m.head_aim_pct); v("lower_aim_pct", m.lower_aim_pct);
    v("miss_side_u", m.miss_side_u); v("miss_walk_ms", m.miss_walk_ms);
    v("tact_lowcover", m.tact_lowcover); v("tact_corners", m.tact_corners);
    v("tact_covpath", m.tact_covpath); v("tact_offangle", m.tact_offangle);
}
template <class V> constexpr void fields(V& v, botstyle::BodyStyleSlice& m) {
    v("trigger_discipline", m.trigger_discipline); v("shake_bar_mult", m.shake_bar_mult);
    v("semi_mult", m.semi_mult); v("reload_mult", m.reload_mult); v("topup_quiet_ms", m.topup_quiet_ms);
    v("keep_sniper_close_if_ammo", m.keep_sniper_close_if_ammo);
    v("refuse_long_shotgun_swap_with_retreat", m.refuse_long_shotgun_swap_with_retreat);
    v("shell_topup_snap_cancel", m.shell_topup_snap_cancel);
    v("deep_cover_box_reload", m.deep_cover_box_reload);
    v("hybrid_flip_enabled", m.hybrid_flip_enabled); v("varzoom_step_enabled", m.varzoom_step_enabled);
    v("offensive_launcher_profile", m.offensive_launcher_profile);
    v("riot_shield_crouch_advance", m.riot_shield_crouch_advance);
    v("spin_360_pct", m.spin_360_pct); v("whiskey_sway", m.whiskey_sway);
}
template <class V> constexpr void fields(V& v, botbody::BotProfile& m) {
    v("skill_band", m.skill_band); v("aim_time_s", m.aim_time_s); v("ads_aimspeed_multi", m.ads_aimspeed_multi);
    v("shoot_after_ms", m.shoot_after_ms); v("fov_cos", m.fov_cos); v("reaction_ms", m.reaction_ms);
    v("burst_flags", m.burst_flags); v("semi_floor_ms", m.semi_floor_ms); v("bolt_min_ms", m.bolt_min_ms);
    v("aim_lead_ms", m.aim_lead_ms); v("aim_error_deg", m.aim_error_deg);
    v("aim_error_blend_ms", m.aim_error_blend_ms); v("no_trace_look_ms", m.no_trace_look_ms);
    v("no_trace_ads_ms", m.no_trace_ads_ms); v("look_turn_ms", m.look_turn_ms); v("knife_dist_sq", m.knife_dist_sq);
    v("spring_speed", m.spring_speed); v("spring_zeta", m.spring_zeta); v("spring_wmax", m.spring_wmax);
    v("burst_cone_deg", m.burst_cone_deg); v("pump_cone_deg", m.pump_cone_deg); v("mouse_sens", m.mouse_sens);
    v("archetype_id", m.archetype_id); v("pressure_01", m.pressure_01); v("confidence_01", m.confidence_01);
    v("use_sheet", m.use_sheet); v.part("sheet.", m.sheet);
    v("has_skill_v32", m.has_skill_v32); v.part("skill_v32.", m.skill_v32);
    v("has_style_v2", m.has_style_v2); v.part("style_v2.", m.style_v2);
}
template <class V> constexpr void fields(V& v, BodyProfile& m) { v("ent", m.ent); v.part("profile.", m.profile); }
template <class V> constexpr void fields(V& v, botbody::PlannerConfig& m) {
    v("curve_mode", m.curve_mode); v("combat_view_mode", m.combat_view_mode); v("hip_step_stride", m.hip_step_stride);
    v("settle_deadband_deg", m.settle_deadband_deg); v("noads_dist", m.noads_dist);
    v("max_shotgun_dist", m.max_shotgun_dist); v("max_akimbo_dist", m.max_akimbo_dist);
    v("launcher_safe_dist", m.launcher_safe_dist); v("launcher_settle_ms", m.launcher_settle_ms);
    v("ads_midfire_dist", m.ads_midfire_dist); v("sway_scale", m.sway_scale);
}
template <class V> constexpr void fields(V& v, botbody::DriveSnapshot& m) {
    v("has_brain_drives", m.has_brain_drives); v("bloodlust", m.bloodlust); v("pressure", m.pressure);
    v("leverage", m.leverage); v("confidence_01", m.confidence_01); v("hunger_01", m.hunger_01);
    v("never_tilts", m.never_tilts);
}
template <class V> constexpr void fields(V& v, botbody::PlannerIn& m) {
    v("now_ms", m.now_ms); v("alive", m.alive); v("teambased", m.teambased); v("origin", m.origin); v("eye", m.eye);
    v("velocity", m.velocity); v("viewangles", m.viewangles); v("pm_flags", m.pm_flags); v("ads_frac", m.ads_frac);
    v("clip_ammo", m.clip_ammo); v("is_reloading", m.is_reloading); v("weapon_ready", m.weapon_ready);
    v("has_steady_aim", m.has_steady_aim);
    v("is_full_auto", m.is_full_auto); v("is_burst", m.is_burst); v("is_bolt_action", m.is_bolt_action);
    v("is_akimbo", m.is_akimbo); v("is_sniper", m.is_sniper); v("is_shotgun", m.is_shotgun);
    v("is_launcher", m.is_launcher); v("is_riotshield", m.is_riotshield); v("fire_btn_mask", m.fire_btn_mask);
    v("cal_hip", m.cal_hip); v("cal_reach", m.cal_reach); v("cal_range", m.cal_range);
    v("recoil_pitch_off", m.recoil_pitch_off); v("recoil_yaw_off", m.recoil_yaw_off);
    v("recoil_hold_fire", m.recoil_hold_fire);
    v("goal_active", m.goal_active); v("look_mode", m.look_mode); v("look_pt", m.look_pt);
    v("has_look_pt", m.has_look_pt); v("fire_policy", m.fire_policy); v("special_flags", m.special_flags);
    v("ladder_catch_active", m.ladder_catch_active); v("ladder_lock_pitch", m.ladder_lock_pitch);
    v("ladder_lock_yaw", m.ladder_lock_yaw); v("fm_tail_active", m.fm_tail_active);
    v("has_corridor_look", m.has_corridor_look); v("corridor_look_pt", m.corridor_look_pt);
    v("has_target", m.has_target); v("target_visible", m.target_visible); v("target_ent", m.target_ent);
    v("target_spawn_seq", m.target_spawn_seq); v("target_pt", m.target_pt); v("target_vel", m.target_vel);
    v("target_dist_sq", m.target_dist_sq); v("target_trace_ms", m.target_trace_ms);
    v("target_no_trace_ms", m.target_no_trace_ms); v("lost_hold_ms", m.lost_hold_ms);
    v("target_degraded", m.target_degraded); v("allow_melee_lunge", m.allow_melee_lunge);
    v("kill_tail_active", m.kill_tail_active); v("kill_tail_pt", m.kill_tail_pt);
    v("kill_tail_until_ms", m.kill_tail_until_ms);
    v("has_belief_preaim", m.has_belief_preaim); v("belief_preaim_pt", m.belief_preaim_pt);
    v("has_scope_overlay", m.has_scope_overlay); v("ads_zoom_fov_deg", m.ads_zoom_fov_deg);
    v("target_orient_only", m.target_orient_only); v("target_fire_ready", m.target_fire_ready);
    v("belief_preaim_prob", m.belief_preaim_prob); v("post_kill_recoil_pull_deg", m.post_kill_recoil_pull_deg);
    v.part("drives.", m.drives);
    v("health", m.health); v("alive_allies", m.alive_allies); v("alive_enemies", m.alive_enemies);
    v("finite_lives", m.finite_lives); v("took_damage_ms", m.took_damage_ms);
    v("damage_from_rear", m.damage_from_rear);
    v("recoil_v4_enabled", m.recoil_v4_enabled); v("weapon_seq", m.weapon_seq);
    v("vk_hip_pitch_min", m.vk_hip_pitch_min); v("vk_hip_pitch_max", m.vk_hip_pitch_max);
    v("vk_hip_yaw_min", m.vk_hip_yaw_min); v("vk_hip_yaw_max", m.vk_hip_yaw_max);
    v("vk_ads_pitch_min", m.vk_ads_pitch_min); v("vk_ads_pitch_max", m.vk_ads_pitch_max);
    v("vk_ads_yaw_min", m.vk_ads_yaw_min); v("vk_ads_yaw_max", m.vk_ads_yaw_max);
    v("vk_hip_center_speed", m.vk_hip_center_speed); v("vk_ads_center_speed", m.vk_ads_center_speed);
    v("recoil_scale", m.recoil_scale); v("clarity_mult", m.clarity_mult); v("fire_time_s", m.fire_time_s);
    v("gun_kick_pitch", m.gun_kick_pitch); v("gun_kick_yaw", m.gun_kick_yaw); v("flinch_pitch", m.flinch_pitch);
    v("flinch_roll", m.flinch_roll); v("flinch_time_ms", m.flinch_time_ms);
    v("impromptu_midair_ads", m.impromptu_midair_ads); v("hold_view", m.hold_view); v("is_air", m.is_air);
    v("offangle_pre_ads", m.offangle_pre_ads); v("smoke_spray_req", m.smoke_spray_req);
    v("smoke_spray_pt", m.smoke_spray_pt);
    v("is_javelin", m.is_javelin); v("has_viable_secondary", m.has_viable_secondary);
    v("sniper_in_cover", m.sniper_in_cover); v("target_reloading", m.target_reloading);
    v("target_firing_at_me", m.target_firing_at_me);
    v("is_shell_reload", m.is_shell_reload); v("is_lmg", m.is_lmg);
    v("is_offensive_launcher", m.is_offensive_launcher); v("is_arcing_gl", m.is_arcing_gl);
    v("is_xm25", m.is_xm25); v("proj_speed_ups", m.proj_speed_ups); v("proj_speed_up_ups", m.proj_speed_up_ups);
    v("has_hybrid_optic", m.has_hybrid_optic); v("hybrid_magnified", m.hybrid_magnified);
    v("has_varzoom", m.has_varzoom); v("varzoom_stage", m.varzoom_stage);
    v("target_unaware", m.target_unaware); v("in_hard_cover", m.in_hard_cover);
    v("oic_one_shot", m.oic_one_shot); v("melee_prepared", m.melee_prepared);
    v("gun_window_range_u", m.gun_window_range_u); v("weapon_role", m.weapon_role);
    v("secondary_longer_reach", m.secondary_longer_reach); v("objective_pinned", m.objective_pinned);
    v("oor_hold_fire_stalk", m.oor_hold_fire_stalk);
    v("human_gunplay_v2", m.human_gunplay_v2);
    v("target_bone_idx", m.target_bone_idx);
    v("target_head_only_peek", m.target_head_only_peek);
    v("target_is_prone", m.target_is_prone);
    v("target_is_crouched", m.target_is_crouched);
    v("target_lower_body_clear", m.target_lower_body_clear);
    v("flinch_view_kick_scale", m.flinch_view_kick_scale);
    v("ambush_initial_err_deg", m.ambush_initial_err_deg);
    v("ambush_initial_dir_yaw", m.ambush_initial_dir_yaw);
    v("mantle_look_active", m.mantle_look_active);
    v("is_c4death", m.is_c4death);
    v("c4death_ally_in_blast", m.c4death_ally_in_blast);
    v("gaze_urgent_break", m.gaze_urgent_break);
    v("clip_size", m.clip_size);
    v("stock_ammo", m.stock_ammo);
    v("akimbo_max_hand_ammo", m.akimbo_max_hand_ammo);
    v("target_hit_recently", m.target_hit_recently);
    v("low_ammo_discipline_enabled", m.low_ammo_discipline_enabled);
    v("dry_swap_enabled", m.dry_swap_enabled);
    v("suppress_ads_for_sprint_cancel", m.suppress_ads_for_sprint_cancel);
    v("force_ads_to_fire", m.force_ads_to_fire);
    v("small_point_target", m.small_point_target);
    v("gaze_arbiter_active", m.gaze_arbiter_active);
    v("gaze_smooth_sweep", m.gaze_smooth_sweep);
    v("pre_ads_move_mode", m.pre_ads_move_mode);
    v("moving_preads_latched", m.moving_preads_latched);
}
template <class V> constexpr void fields(V& v, BodyPlan& m) {
    v("ent", m.ent); v("friendly", m.friendly); v("launcher", m.launcher); v("abi", m.abi);
    v("slot_size", m.slot_size); v.part("in.", m.in); v("slot_delta", m.slot_delta);
}
template <class V> constexpr void fields(V& v, BodyFriendly& m) {
    v("ent", m.ent); v("eye", m.eye); v("end", m.end); v("hit", m.hit);
}
template <class V> constexpr void fields(V& v, BodyLauncher& m) {
    v("ent", m.ent); v("eye", m.eye); v("target", m.target); v("dist", m.dist);
}
template <class V> constexpr void fields(V& v, botbody::BodyStateOut& m) {
    v("ok", m.ok); v("goal_status", m.goal_status); v("body_flags", m.body_flags); v("firing_now", m.firing_now);
    v("ads_now", m.ads_now); v("pre_ads_want", m.pre_ads_want); v("target_ent", m.target_ent);
    v("aim_err_deg", m.aim_err_deg); v("link_kind", m.link_kind);
    v("want_secondary_swap", m.want_secondary_swap); v("swap_reason", m.swap_reason);
    v("swap_cond_pending", m.swap_cond_pending);
    v("want_crouch_advance", m.want_crouch_advance);
    v("want_break_los_retreat", m.want_break_los_retreat); v("oor_action", m.oor_action);
    v("want_reload_cancel", m.want_reload_cancel);
    v("want_deep_cover_reload", m.want_deep_cover_reload);
    v("want_hybrid_flip", m.want_hybrid_flip); v("want_hybrid_magnified", m.want_hybrid_magnified);
    v("want_varzoom_step", m.want_varzoom_step); v("target_varzoom_stage", m.target_varzoom_stage);
    v("want_underbarrel_switch", m.want_underbarrel_switch); v("spin_360_active", m.spin_360_active);
}
template <class V> constexpr void fields(V& v, BodyOut& m) {
    v("ent", m.ent); v.part("out.", m.out); v("view_tier", m.view_tier); v("hold_mask", m.hold_mask);
    v("pulse_mask", m.pulse_mask); v("pulse_gen", m.pulse_gen); v("target_pitch", m.target_pitch);
    v("target_yaw", m.target_yaw); v("slot_checksum", m.slot_checksum);
}

constexpr bool kBodyFieldsComplete =
    detail::complete<botcorridor::CorridorIn>() && detail::complete<botcorridor::NextStep>() &&
    detail::complete<botcorridor::CorridorOut>() && detail::complete<botbody::BotProfile>() &&
    detail::complete<botskill::Block>() && detail::complete<botskill::BotSkillProfile>() &&
    detail::complete<botstyle::BodyStyleSlice>() &&
    detail::complete<botbody::PlannerConfig>() && detail::complete<botbody::DriveSnapshot>() &&
    detail::complete<botbody::PlannerIn>() && detail::complete<botbody::BodyStateOut>();
static_assert(kBodyFieldsComplete, "a mover or body struct has a field that its fields() list lacks");
static_assert(detail::member_count<botcorridor::CorridorCallbacks>() == 9u &&
                  detail::member_count<botbody::SafetyCallbacks>() == 3u,
              "a new callback: record its questions and answers in RecMover or RecBody, and replay them");

// ------------------------------------------------------------------------------------------------ The slot
inline SlotWords slot_words(const botbody::BotBodySlot& s) noexcept {
    SlotWords w{};
    std::memcpy(w.data(), &s, sizeof(s));
    return w;
}
// A bit for each word that changed, then those words. `last` becomes `now`.
inline Bytes slot_delta(SlotWords& last, const SlotWords& now) {
    Bytes out((kSlotWords + 7u) / 8u, 0u);
    for (std::size_t i = 0; i < kSlotWords; ++i) {
        if (last[i] == now[i]) continue;
        out[i / 8u] = static_cast<std::uint8_t>(out[i / 8u] | (1u << (i % 8u)));
        put_bytes(out, &now[i], sizeof(now[i]));
    }
#ifndef RECORD_MUTANT_SLOT_DELTA_FORGETS
    last = now;
#endif
    return out;
}
// The other way round. False: the delta does not fit this build's slot.
inline bool apply_slot_delta(SlotWords& last, const Bytes& d) noexcept {
    std::size_t at = (kSlotWords + 7u) / 8u;
    if (d.size() < at) return false;
    for (std::size_t i = 0; i < kSlotWords; ++i) {
        if ((d[i / 8u] & (1u << (i % 8u))) == 0u) continue;
        if (d.size() - at < 4u) return false;
        std::memcpy(&last[i], d.data() + at, 4u);
        at += 4u;
    }
    return at == d.size();
}
inline BodyOut body_out(int ent, const botbody::BodyStateOut& out, const botbody::BotBodySlot& slot) noexcept {
    std::uint64_t h = kMixStart;
    for (const std::uint32_t w : slot_words(slot)) h = mix(h, w);
    return BodyOut{ent, out, slot.aim_plan.view_tier, slot.btn_cmd.hold_mask, slot.btn_cmd.pulse_mask,
                   slot.btn_cmd.pulse_gen, slot.aim_plan.target_pitch, slot.aim_plan.target_yaw, h};
}

// ------------------------------------------------------------------------------------------------ The mover
class RecMover : public botcorridor::CorridorStepper {
    using Base = botcorridor::CorridorStepper;
    using Calls = botcorridor::CorridorCallbacks;

public:
    void attach(Recorder* r) noexcept { rec_ = r; }

    void on_map_init() noexcept {
        if (on()) rec_->put(Type::MoverMap, Empty{});
        Base::on_map_init();
    }
    void on_round() noexcept {
        if (on()) rec_->put(Type::MoverRound, Empty{});
        Base::on_round();
    }
    void on_player_spawn(int ent) noexcept {
#ifndef RECORD_MUTANT_SKIPS_MOVER_SPAWN
        if (on()) rec_->put(Type::MoverSpawn, Ent{ent});
#endif
        Base::on_player_spawn(ent);
    }
    void on_player_disconnect(int ent) noexcept {
        if (on()) rec_->put(Type::MoverGone, Ent{ent});
        Base::on_player_disconnect(ent);
    }
    void abort_active_link(int ent) noexcept {
        if (on()) rec_->put(Type::MoverAbortLink, Ent{ent});
        Base::abort_active_link(ent);
    }
    bool arm_impromptu_air(int ent, const BodyVec& land, std::int32_t now_ms, bool want_sprint = true,
                           bool want_midair_ads = false) noexcept {
        const bool ok = Base::arm_impromptu_air(ent, land, now_ms, want_sprint, want_midair_ads);
        if (on()) rec_->put(Type::MoverArmAir, MoverArmAir{ent, land, now_ms, want_sprint, want_midair_ads, ok});
        return ok;
    }
    botcorridor::CorridorOut step_bot(int ent, const botcorridor::CorridorIn& in, const Calls& cb) noexcept {
        if (!on()) return Base::step_bot(ent, in, cb);
        rec_->put(Type::MoverStep, MoverStep{ent, given(cb), in});
        Asked asked{rec_, &cb};
        const auto out = Base::step_bot(ent, in, wrap(cb, &asked));
        rec_->put(Type::MoverOut, MoverOut{ent, out});
        return out;
    }

    // Which callbacks are set, as bits in the order of CorridorCallbacks.
    static std::uint32_t given(const Calls& cb) noexcept {
        return (cb.plan_route ? 1u : 0u) | (cb.query_next ? 2u : 0u) | (cb.is_glass_broken ? 4u : 0u) |
               (cb.bpr_try_arm ? 8u : 0u) | (cb.bpr_poll ? 16u : 0u) | (cb.bpr_abort ? 32u : 0u) |
               (cb.is_point_walkable ? 64u : 0u) | (cb.query_point_stance ? 128u : 0u);
    }

private:
    struct Asked { Recorder* rec; const Calls* real; };
    static const Asked& asked(void* user) noexcept { return *static_cast<const Asked*>(user); }

    static Calls wrap(const Calls& cb, Asked* a) noexcept {
        Calls w{};
        w.user = a;
        if (cb.plan_route) {
            w.plan_route = [](int ent, const BodyVec& start, const BodyVec& goal, const std::uint32_t* avoid,
                              std::uint32_t n, std::int32_t health, void* u) -> botcorridor::RoutePlanResult {
                const Asked& q = asked(u);
                const auto r = q.real->plan_route(ent, start, goal, avoid, n, health, q.real->user);
                MoverPlan m{ent, start, goal, Bytes{}, health, r.found, r.deferred};
                if (avoid && n > 0u) put_bytes(m.avoid, avoid, n * sizeof(*avoid));
                q.rec->put(Type::MoverPlan, std::move(m));
                return r;
            };
        }
        if (cb.query_next) {
            w.query_next = [](int ent, const BodyVec& pos, const BodyVec& vel, void* u) -> botcorridor::NextStep {
                const Asked& q = asked(u);
                const auto r = q.real->query_next(ent, pos, vel, q.real->user);
#ifndef RECORD_MUTANT_SKIPS_NEXT_STEPS
                q.rec->put(Type::MoverNext, MoverNext{ent, pos, vel, r});
#endif
                return r;
            };
        }
        if (cb.is_glass_broken) {
            w.is_glass_broken = [](std::uint32_t link, const BodyVec& take, const BodyVec& land, void* u) -> bool {
                const Asked& q = asked(u);
                const bool r = q.real->is_glass_broken(link, take, land, q.real->user);
                q.rec->put(Type::MoverGlass, MoverGlass{link, take, land, r});
                return r;
            };
        }
        if (cb.bpr_try_arm) {
            w.bpr_try_arm = [](int ent, std::uint32_t link, std::int32_t health, void* u) -> bool {
                const Asked& q = asked(u);
                const bool r = q.real->bpr_try_arm(ent, link, health, q.real->user);
                q.rec->put(Type::MoverArm, MoverArm{ent, link, health, r});
                return r;
            };
        }
        if (cb.bpr_poll) {
            w.bpr_poll = [](int ent, void* u) -> botcorridor::BprPollResult {
                const Asked& q = asked(u);
                const auto r = q.real->bpr_poll(ent, q.real->user);
                q.rec->put(Type::MoverPoll, MoverPoll{ent, static_cast<std::uint32_t>(r)});
                return r;
            };
        }
        if (cb.bpr_abort) {
            w.bpr_abort = [](int ent, const char* why, void* u) {
                const Asked& q = asked(u);
                q.real->bpr_abort(ent, why, q.real->user);
                q.rec->put(Type::MoverAbort, MoverAbort{ent, why ? why : ""});
            };
        }
        if (cb.is_point_walkable) {
            w.is_point_walkable = [](const BodyVec& at, void* u) -> bool {
                const Asked& q = asked(u);
                const bool r = q.real->is_point_walkable(at, q.real->user);
                q.rec->put(Type::MoverWalkable, MoverWalkable{at, r});
                return r;
            };
        }
        if (cb.query_point_stance) {
            w.query_point_stance = [](const BodyVec& at, void* u) -> std::int32_t {
                const Asked& q = asked(u);
                const std::int32_t r = q.real->query_point_stance(at, q.real->user);
                q.rec->put(Type::MoverPointStance, MoverPointStance{at, r});
                return r;
            };
        }
        return w;
    }
    bool on() const noexcept { return rec_ && rec_->on(); }

    Recorder* rec_ = nullptr;
};

// ------------------------------------------------------------------------------------------------ The body
class RecBody : public botbody::BodyPlanner {
    using Base = botbody::BodyPlanner;
    using Calls = botbody::SafetyCallbacks;

public:
    void attach(Recorder* r) noexcept {
        rec_ = r;
        last_config_.clear();
        for (auto& b : last_profile_) b.clear();
        for (auto& w : last_slot_) w.fill(0u);
    }
    // The config outlives a map.
    void write_state() { put_config(config()); }

    void on_map_init() noexcept {
        if (on()) rec_->put(Type::BodyMap, Empty{});
        for (auto& b : last_profile_) b.clear();
        Base::on_map_init();
    }
    void on_round() noexcept {
        if (on()) rec_->put(Type::BodyRound, Empty{});
        Base::on_round();
    }
    void on_player_spawn(int ent) noexcept {
        if (on()) rec_->put(Type::BodySpawn, Ent{ent});
        Base::on_player_spawn(ent);
    }
    void on_player_disconnect(int ent) noexcept {
        if (on()) rec_->put(Type::BodyGone, Ent{ent});
        if (valid(ent)) last_profile_[static_cast<std::size_t>(ent)].clear();
        Base::on_player_disconnect(ent);
    }
    // WaW T4 preemption helper (MW3 clears post-kill state exclusively inside recorded plan_bot() exits).
    void clear_post_kill_state(int ent) noexcept {
        Base::clear_post_kill_state(ent);
    }
    // The glue sets both of these often, mostly to the same values. Only a change is written.
    void set_profile(int ent, const botbody::BotProfile& p) noexcept {
        if (on() && valid(ent)) {
            Bytes b;
            WriteFields w{b};
            botbody::BotProfile copy = p;
            fields(w, copy);
            auto& last = last_profile_[static_cast<std::size_t>(ent)];
            if (b != last) {
                last = b;
                rec_->put(Type::BodyProfile, BodyProfile{ent, p});
            }
        }
        Base::set_profile(ent, p);
    }
    void set_config(const botbody::PlannerConfig& cfg) noexcept {
        put_config(cfg);
        Base::set_config(cfg);
    }
    botbody::BodyStateOut plan_bot(int ent, const botbody::PlannerIn& in, const Calls& cb,
                                   botbody::BotBodySlot& slot) noexcept {
        if (!on() || !valid(ent)) return Base::plan_bot(ent, in, cb, slot);
        rec_->put(Type::BodyPlan,
                  BodyPlan{ent, cb.friendly_in_line != nullptr, cb.launcher_hit_dist != nullptr,
                           botbody::kBotBodyAbiVersion, static_cast<std::uint32_t>(sizeof(slot)), in,
                           slot_delta(last_slot_[static_cast<std::size_t>(ent)], slot_words(slot))});
        Asked asked{rec_, &cb};
        Calls w{};
        w.user = &asked;
        if (cb.friendly_in_line) w.friendly_in_line = &RecBody::friendly;
        if (cb.launcher_hit_dist) w.launcher_hit_dist = &RecBody::launcher;
        const auto out = Base::plan_bot(ent, in, w, slot);
        rec_->put(Type::BodyOut, body_out(ent, out, slot));
        return out;
    }

private:
    struct Asked { Recorder* rec; const Calls* real; };
    static bool friendly(const BodyVec& eye, const BodyVec& end, int ent, void* user) {
        const Asked& q = *static_cast<const Asked*>(user);
        const bool r = q.real->friendly_in_line(eye, end, ent, q.real->user);
#ifndef RECORD_MUTANT_SKIPS_FRIENDLY_LINES
        q.rec->put(Type::BodyFriendly, BodyFriendly{ent, eye, end, r});
#endif
        return r;
    }
    static float launcher(const BodyVec& eye, const BodyVec& target, int ent, void* user) {
        const Asked& q = *static_cast<const Asked*>(user);
        const float r = q.real->launcher_hit_dist(eye, target, ent, q.real->user);
        q.rec->put(Type::BodyLauncher, BodyLauncher{ent, eye, target, r});
        return r;
    }
    void put_config(botbody::PlannerConfig cfg) {
        if (!on()) return;
        Bytes b;
        WriteFields w{b};
        fields(w, cfg);
        if (b == last_config_) return;
        last_config_ = b;
        rec_->put(Type::BodyConfig, cfg);
    }
    static bool valid(int ent) noexcept { return ent >= 0 && ent < static_cast<int>(botbody::kBotBodyMaxSlots); }
    bool on() const noexcept { return rec_ && rec_->on(); }

    Recorder* rec_ = nullptr;
    Bytes last_config_;
    std::array<Bytes, botbody::kBotBodyMaxSlots> last_profile_{};
    std::array<SlotWords, botbody::kBotBodyMaxSlots> last_slot_{};
};

}  // namespace botrec
