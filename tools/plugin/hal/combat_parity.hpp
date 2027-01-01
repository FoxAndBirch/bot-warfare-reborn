#pragma once
// combat_parity.hpp -- Shared GameTraits-parameterized C++20 combat, spotting, skill,
// recoil, kill-tail, and ambush parity core for MW3 (IW5), WaW (T4), and future CoD ports.
//
// Pure engine-free C++20: zero Windows headers, zero engine pointers or raw VAs.
// Compiled identically into botnav.dll (MW3), botnav_t4.dll (WaW), and offline host tests.
//
// Canonical 5-function surface:
//   1. hal::fill_eyes_tick_params()         -- EyesEngine::TickParams (skill sheet, v2, attention, cues)
//   2. hal::apply_skill_profile_v32()       -- curve3 eval_profile + work_out_profile + ArchetypeStyle
//   3. hal::populate_combat_planner_in()    -- PlannerIn combat/recoil/optics/flinch/target/kill-tail/ambush
//   4. hal::commit_body_slot_planner_fields() -- planner-only writeback (never clobbers 3 ms exec state)
//   5. hal::finalize_eyes_after_body_step() -- eyes.on_fire + eyes.consume_ambush_turn

#include "game_traits.hpp"

#include "../botnav_eyes.hpp"
#include "../botnav_skill_script.hpp"
#include "../botnav_archetype_style.hpp"
#include "../botnav_body_planner.hpp"
#include "../botnav_attention.hpp"

#include <algorithm>
#include <cstdint>

namespace botnav::hal {

using CombatStyleOut = botstyle::BotCombatStyle;
using StyleFilterFn  = void (*)(CombatStyleOut& style, void* user) noexcept;

inline botstyle::SkillStyleInput skill_style_input_from_v32(const botskill::BotSkillProfile& sk) noexcept {
    botstyle::SkillStyleInput s{};
    s.reflexes        = sk.reflexes;
    s.aim             = sk.aim;
    s.habits          = sk.habits;
    s.game_sense      = sk.game_sense;
    s.steadiness      = sk.steadiness;
    s.calm_feet       = sk.calm_feet;
    s.never_tilts     = sk.never_tilts;
    s.whiskey_sway    = sk.whiskey_sway;
    s.unfair_override = sk.unfair_override;
    return s;
}

// ============================================================================
// 1. Canonical EyesEngine::TickParams Populator
// ============================================================================

struct EyesTickInput {
    bool                      skill_sheet_enabled    = true;
    bool                      has_skill_profile      = false;
    botskill::BotSkillProfile skill{};
    std::int32_t              legacy_skill_band      = 0;       // 1..kLevels fallback when !has_skill_profile
    bool                      arch_known             = false;
    std::uint8_t              arch_id                = 13u;     // sentinel when !arch_known
    bool                      is_oic_gametype        = false;
    bool                      human_gunplay_v2       = true;

    // Optional vision baselines (false on MW3 where GSC supplies baselines; true on WaW & future ports).
    // When true: uses vision_script_override if set, else script_values_v32(sk, arch_id).script if arch_known,
    // else Stage1LevelOut (lv) baselines directly.
    bool                         apply_vision_baselines = false;
    const botskill::ScriptBlock* vision_script_override = nullptr;

    // Optional live bot readiness / AttentionFocus / cues (applied when has_bot_context == true).
    bool                      has_bot_context        = false;
    botattn::FocusOut         attention_focus{};
    bool                      has_style_v2           = false;
    bool                      hipfire_native_ready   = false;
    bool                      jump_peek_focused      = false;
    bool                      bot_actively_firing    = false;
    int                       cue_count              = 0;
    botnav::eyes::Vec3f       cue_pts[4]{};
};

// Returns false ONLY when skill_sheet_enabled == true and neither has_skill_profile nor a valid
// legacy_skill_band (1..kLevels) was supplied (allowing callers to track missing-row diagnostics).
inline bool fill_eyes_tick_params(const EyesTickInput& in, botnav::eyes::TickParams& p) noexcept {
    if (!in.skill_sheet_enabled) return true;

    botskill::BotSkillProfile sk{};
    if (in.has_skill_profile) {
        sk = in.skill;
    } else if (in.legacy_skill_band >= 1 &&
               in.legacy_skill_band <= static_cast<std::int32_t>(botskill::kLevels)) {
        sk = botskill::profile_for_preset(botskill::preset_from_legacy_skill(in.legacy_skill_band));
    } else {
        return false;
    }

    const botskill::Stage1LevelOut lv =
        botskill::eval_profile(botskill::preset_row(sk.preset).name, sk);

    p.use_sheet              = true;
    p.kill_lo_ms             = lv.row.kill_lo_ms;
    p.kill_hi_ms             = lv.row.kill_hi_ms;
    p.held_corner_pct        = lv.row.held_corner_pct;
    p.held_corner_min_ms     = lv.row.held_corner_min_ms;
    p.wait_spread_pct        = lv.row.wait_spread_pct;
    p.slow_chance_pct        = lv.row.slow_chance_pct;
    p.dist_slow_ms_per_1000u = lv.row.dist_slow_ms_per_1000u;
    p.dist_slow_cap_ms       = lv.row.dist_slow_cap_ms;
    p.head_aim_pct           = lv.row.head_aim_pct;
    p.lower_aim_pct          = lv.row.lower_aim_pct;

    p.ready_rule_on          = true;
    p.ready_react_ms         = in.arch_known
                                   ? botskill::live_ready_react_ms_for_arch(lv, in.arch_id)
                                   : lv.ready_react_ms;
    p.startle_panic_surp_ms  = botskill::live_startle_panic_surp_ms_for_arch(lv, in.arch_id, in.is_oic_gametype);
    p.ready_calm_feet        = lv.calm_feet;
    p.unfair_override        = lv.unfair_override;
    p.speed_limits           = lv.limits;
    p.peripheral_edge_mult   = botskill::peripheral_edge_mult(sk.game_sense, lv.unfair_override, lv.calm_feet);
    p.head_only_notice_mult  = botskill::head_only_notice_mult(lv.unfair_override);
    p.orient_turn_frac       = botskill::orient_turn_frac_v2(
        sk.reflexes, sk.steadiness, sk.habits, in.arch_id, lv.calm_feet, lv.unfair_override);
    p.long_range_vision_on   = true;
    p.vision_game_sense      = sk.game_sense;
    p.ready_max_level        = 2u;
    p.human_gunplay_v2       = in.human_gunplay_v2;

    if (in.human_gunplay_v2 && !lv.unfair_override) {
        const auto hg = botskill::human_gunplay_v2_params(
            sk.aim, sk.reflexes, sk.steadiness, sk.game_sense, lv.calm_feet, lv.unfair_override);
        p.v2_busy_inner_rate   = hg.busy_periph_inner_rate;
        p.v2_busy_edge_rate    = hg.busy_periph_edge_rate;
        p.v2_ads_idle_edge_tax = hg.ads_idle_edge_tax;
        p.v2_commit_ms         = hg.active_commit_ms;
    }

    if (in.apply_vision_baselines) {
        if (in.vision_script_override != nullptr) {
            p.fov_cos       = in.vision_script_override->fov_cos;
            p.init_react_ms = in.vision_script_override->init_react_ms;
            p.dist_start    = static_cast<float>(in.vision_script_override->dist_start_u);
            p.dist_max      = static_cast<float>(in.vision_script_override->dist_max_u);
            p.remember_ms   = in.vision_script_override->remember_ms;
        } else if (in.arch_known && in.arch_id < botskill::kPersonalities) {
            const auto sv = botskill::script_values_v32(sk, static_cast<std::size_t>(in.arch_id));
            p.fov_cos       = sv.script.fov_cos;
            p.init_react_ms = sv.script.init_react_ms;
            p.dist_start    = static_cast<float>(sv.script.dist_start_u);
            p.dist_max      = static_cast<float>(sv.script.dist_max_u);
            p.remember_ms   = sv.script.remember_ms;
        } else {
            p.fov_cos       = lv.fov_cos;
            p.init_react_ms = lv.init_react_ms;
            p.dist_start    = static_cast<float>(lv.dist_start_u);
            p.dist_max      = static_cast<float>(lv.dist_max_u);
            p.remember_ms   = lv.remember_ms;
        }
    }

    if (in.has_bot_context) {
        const auto& af = in.attention_focus;
        if (af.held_corner) {
            p.held_corner              = true;
            p.ready_raising_or_turning = true;
        }
        if (af.has_ready_focus &&
            !(in.human_gunplay_v2 && af.winner == botattn::Priority::kP0DamageTurn)) {
            p.has_ready_focus = true;
            p.ready_focus_pt  = botnav::eyes::Vec3f{af.focus_pt.x, af.focus_pt.y, af.focus_pt.z};
            p.ready_max_level = af.ready_max_level;
        }
        if (in.has_style_v2) {
            p.ready_hipfire_steady = in.hipfire_native_ready;
        }
        if (in.jump_peek_focused) {
            p.ready_jump_peek_focused = true;
        }
        if (in.human_gunplay_v2) {
            p.bot_actively_firing = in.bot_actively_firing;
            const int nc = std::clamp(in.cue_count, 0, 4);
            for (int ci = 0; ci < nc; ++ci) {
                p.cue_pts[ci] = in.cue_pts[ci];
            }
            p.cue_count = nc;
        }
    }
    return true;
}

// ============================================================================
// 2. Canonical Curve3 Skill Profile & ArchetypeStyle v2.0 Builder
// ============================================================================

struct SkillProfileInput {
    bool                      skill_sheet_enabled = true;
    const botskill::Sheet*    sheet               = nullptr;
    botskill::BotSkillProfile skill{};
    std::uint8_t              archetype_id        = 0u;
    float                     dvar_aim_error_deg  = 0.5f;   // 0.0f disables spread cleanly even when sheet is ON
    bool                      is_gremlin_overlay  = false;
    bool                      compose_style       = true;   // true for live bot slots; false skips style composition
    botstyle::KitWeaponInput       kit_weapon{};
    botstyle::CombatMoveTuning     move_tuning{};                // default-neutral -> 100% WaW T4 bit-identical
    const botstyle::LobbyStyleMod* lobby_style_mod     = nullptr; // optional per-team Lobby Chemistry style mod (default nullptr = no-op)
    StyleFilterFn                  style_filter        = nullptr; // optional per-game clamp hook (e.g. WaW WW2 clamps; runs AFTER lobby_style_mod!)
    void*                          style_filter_user   = nullptr;
};

// Returns true when skill_sheet_enabled && valid sheet/archetype applied to prof.
inline bool apply_skill_profile_v32(
    const SkillProfileInput& in,
    botbody::BotProfile& prof,
    CombatStyleOut& out_style) noexcept {
    if (!in.skill_sheet_enabled || in.sheet == nullptr || in.archetype_id >= botskill::kPersonalities) {
        prof.use_sheet     = false;
        prof.has_skill_v32 = false;
        prof.has_style_v2  = false;
        prof.sheet         = botskill::Block{};
        return false;
    }

    const botskill::Stage1LevelOut lv =
        botskill::eval_profile(botskill::preset_row(in.skill.preset).name, in.skill);

    prof.use_sheet     = true;
    prof.has_skill_v32 = true;
    prof.skill_v32     = in.skill;
    prof.sheet         = botskill::work_out_profile(lv, in.sheet->persons[in.archetype_id]);
    prof.mouse_sens    = prof.sheet.mouse_sens;
    prof.semi_floor_ms = prof.sheet.semi_floor_ms;
    prof.aim_error_deg = (in.dvar_aim_error_deg <= 0.0f) ? 0.0f : prof.sheet.comfort_deg;
    if (prof.aim_error_deg < 0.0f) prof.aim_error_deg = 0.0f;

    if (in.compose_style) {
        const botstyle::KitCombatProfile kit = botstyle::build_kit_combat_profile(in.kit_weapon);
        out_style = botstyle::compose_combat_style(
            in.archetype_id, kit, skill_style_input_from_v32(in.skill),
            in.is_gremlin_overlay, in.move_tuning, in.lobby_style_mod);
        if (in.style_filter != nullptr) {
            in.style_filter(out_style, in.style_filter_user);
        }
        prof.has_style_v2 = true;
        prof.style_v2     = out_style.body;
    }
    return true;
}

// ============================================================================
// 3. Canonical Combat PlannerIn Populator (Infantry + Tank Cupola Gunners)
// ============================================================================

struct CombatPlannerInput {
    // Recoil, WeaponDef ViewKick, optics & clarity
    bool                     apply_weapon_recoil       = true;
    bool                     recoil_v4_enabled         = true;
    std::uint32_t            weapon_seq                = 1u;
    float                    vk_hip_pitch_min          = 0.0f;
    float                    vk_hip_pitch_max          = 0.0f;
    float                    vk_hip_yaw_min            = 0.0f;
    float                    vk_hip_yaw_max            = 0.0f;
    float                    vk_ads_pitch_min          = 0.0f;
    float                    vk_ads_pitch_max          = 0.0f;
    float                    vk_ads_yaw_min            = 0.0f;
    float                    vk_ads_yaw_max            = 0.0f;
    float                    vk_hip_center_speed       = 1200.0f;
    float                    vk_ads_center_speed       = 1500.0f;
    float                    recoil_scale              = 1.0f;
    float                    clarity_mult              = 1.0f;
    float                    fire_time_s               = 0.085f;
    bool                     has_scope_overlay         = false;
    float                    ads_zoom_fov_deg          = 50.0f;
    float                    gun_kick_pitch            = 0.0f;
    float                    gun_kick_yaw              = 0.0f;
    float                    flinch_pitch              = 0.0f;
    float                    flinch_roll               = 0.0f;
    std::int32_t             flinch_time_ms            = 0;
    float                    flinch_view_kick_scale    = 1.0f;
    bool                     human_gunplay_v2          = true;
    float                    post_kill_recoil_pull_deg = 0.0f;

    // Tactical drives, gun window & weapon role
    bool                     apply_drives              = false;
    botbody::DriveSnapshot   drives{};
    bool                     apply_gun_window_role     = false;
    float                    gun_window_range_u        = 0.0f;
    bool                     has_style_v2              = false;
    std::uint8_t             style_weapon_role         = 0u;

    // Authoritative Eyes kill-tail
    bool                     apply_kill_tail           = false;
    bool                     kill_tail_active          = false;
    botbody::Vec3f           kill_tail_pt{};
    std::int32_t             kill_tail_until_ms        = 0;

    // Target posture, bone, fire-ready, spawn-seq & hit-time ambush turn
    bool                     apply_target              = false;
    bool                     has_target                = false;
    int                      target_ent                = -1;
    std::int32_t             target_spawn_seq          = 0;
    bool                     target_visible            = false;
    bool                     target_degraded           = false;
    bool                     target_orient_only        = false;
    bool                     target_fire_ready         = false;
    botbody::Vec3f           target_pt{};
    botbody::Vec3f           target_vel{};
    float                    target_dist_sq            = 0.0f;
    std::int32_t             target_trace_ms           = 0;
    std::int32_t             target_no_trace_ms        = 0;
    std::int32_t             target_bone_idx           = 0;
    bool                     target_head_only_peek     = false;
    bool                     target_lower_body_clear   = false;
    bool                     target_is_prone           = false;
    bool                     target_is_crouched        = false;
    float                    ambush_initial_err_deg    = 0.0f;
    float                    ambush_initial_dir_yaw    = 0.0f;
    bool                     allow_melee_lunge         = false;
    bool                     small_point_target        = false;

    // Low-ammo trigger discipline, dry-primary swap & sprint-cancel ADS suppression (default false = 0-diff)
    bool                     apply_reload_discipline        = false;
    std::int32_t             clip_size                      = 0;
    std::int32_t             stock_ammo                     = -1;
    std::int32_t             akimbo_max_hand_ammo           = 0;
    bool                     target_hit_recently            = false;
    bool                     low_ammo_discipline_enabled    = false;
    bool                     dry_swap_enabled               = false;
    bool                     suppress_ads_for_sprint_cancel = false;
};

// Populate CombatPlannerInput's target + ambush fields directly from an Eyes ContactOut
// and target pm_flags (using GameTraits::PmFlags::kProne / kCrouch).
inline void fill_combat_target_from_contact(
    const botnav::eyes::ContactOut& ct,
    std::int32_t target_spawn_seq,
    std::uint32_t target_pm_flags,
    bool allow_melee_lunge,
    bool human_gunplay_v2,
    const botnav::eyes::EyesEngine* eyes,
    int bot_ent,
    std::int32_t now_ms,
    CombatPlannerInput& out) noexcept {
    out.apply_target            = true;
    out.has_target              = true;
    out.target_ent              = ct.entnum;
    out.target_spawn_seq        = target_spawn_seq;
    out.target_visible          = (ct.vis_flags & botnav::eyes::kVisVisible) != 0u;
    out.target_degraded         = (ct.vis_flags & botnav::eyes::kVisDegraded) != 0u;
    out.target_orient_only      = ((ct.vis_flags & botnav::eyes::kVisOrientOnly) != 0u) &&
                                  ((ct.vis_flags & botnav::eyes::kVisFireReady) == 0u);
    out.target_fire_ready       = (ct.vis_flags & botnav::eyes::kVisFireReady) != 0u;
    out.target_pt               = botbody::Vec3f{ct.point.x, ct.point.y, ct.point.z};
    out.target_vel              = botbody::Vec3f{ct.last_seen_vel.x, ct.last_seen_vel.y, ct.last_seen_vel.z};
    out.target_dist_sq          = ct.dist_sq;
    out.target_trace_ms         = ct.trace_time;
    out.target_no_trace_ms      = ct.no_trace_time;
    out.target_bone_idx         = ct.bone_idx;
    out.target_head_only_peek   = (ct.vis_flags & botnav::eyes::kVisHeadOnlyPeek) != 0u;
    out.target_lower_body_clear = (ct.vis_flags & botnav::eyes::kVisLowerBodyClear) != 0u;
    out.target_is_prone         = (target_pm_flags & GameTraits::PmFlags::kProne) != 0u;
    out.target_is_crouched      = (target_pm_flags & GameTraits::PmFlags::kCrouch) != 0u;
    out.allow_melee_lunge       = allow_melee_lunge;
    out.ambush_initial_err_deg  = 0.0f;
    out.ambush_initial_dir_yaw  = 0.0f;
    if (human_gunplay_v2 && out.target_visible && eyes != nullptr &&
        bot_ent >= 0 && bot_ent < GameTraits::kMaxClients && ct.entnum >= 0) {
        (void)eyes->query_ambush_turn(
            bot_ent, ct.entnum, now_ms, out.ambush_initial_err_deg, out.ambush_initial_dir_yaw);
    }
}

inline void populate_combat_planner_in(const CombatPlannerInput& in, botbody::PlannerIn& out) noexcept {
    if (in.apply_weapon_recoil) {
        out.recoil_v4_enabled         = in.recoil_v4_enabled;
        out.weapon_seq                = in.weapon_seq;
        out.vk_hip_pitch_min          = in.vk_hip_pitch_min;
        out.vk_hip_pitch_max          = in.vk_hip_pitch_max;
        out.vk_hip_yaw_min            = in.vk_hip_yaw_min;
        out.vk_hip_yaw_max            = in.vk_hip_yaw_max;
        out.vk_ads_pitch_min          = in.vk_ads_pitch_min;
        out.vk_ads_pitch_max          = in.vk_ads_pitch_max;
        out.vk_ads_yaw_min            = in.vk_ads_yaw_min;
        out.vk_ads_yaw_max            = in.vk_ads_yaw_max;
        out.vk_hip_center_speed       = in.vk_hip_center_speed;
        out.vk_ads_center_speed       = in.vk_ads_center_speed;
        out.recoil_scale              = in.recoil_scale;
        out.clarity_mult              = in.clarity_mult;
        out.fire_time_s               = in.fire_time_s;
        out.has_scope_overlay         = in.has_scope_overlay;
        out.ads_zoom_fov_deg          = in.ads_zoom_fov_deg;
        out.gun_kick_pitch            = in.gun_kick_pitch;
        out.gun_kick_yaw              = in.gun_kick_yaw;
        out.flinch_pitch              = in.flinch_pitch;
        out.flinch_roll               = in.flinch_roll;
        out.flinch_time_ms            = in.flinch_time_ms;
        out.flinch_view_kick_scale    = in.flinch_view_kick_scale;
        out.human_gunplay_v2          = in.human_gunplay_v2;
        out.post_kill_recoil_pull_deg = in.post_kill_recoil_pull_deg;
    }

    if (in.apply_drives) {
        out.drives = in.drives;
    }

    if (in.apply_gun_window_role) {
        out.gun_window_range_u = in.gun_window_range_u;
        if (in.has_style_v2) {
            out.weapon_role = in.style_weapon_role;
        } else if (out.is_sniper) {
            out.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_SCOPED_SNIPER);
        } else if (out.is_burst) {
            out.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_PRECISION_DMR_BURST);
        } else if (out.is_lmg) {
            out.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_LMG);
        } else if (out.is_shotgun) {
            out.weapon_role = static_cast<std::uint8_t>(botstyle::WEAP_ROLE_SHOTGUN_BUCKSHOT);
        }
    }

    if (in.apply_kill_tail) {
        out.kill_tail_active   = in.kill_tail_active;
        out.kill_tail_pt       = in.kill_tail_pt;
        out.kill_tail_until_ms = in.kill_tail_until_ms;
    }

    if (in.apply_target) {
        out.has_target              = in.has_target;
        out.target_ent              = in.target_ent;
        out.target_spawn_seq        = in.target_spawn_seq;
        out.target_visible          = in.target_visible;
        out.target_degraded         = in.target_degraded;
        out.target_orient_only      = in.target_orient_only;
        out.target_fire_ready       = in.target_fire_ready;
        out.target_pt               = in.target_pt;
        out.target_vel              = in.target_vel;
        out.target_dist_sq          = in.target_dist_sq;
        out.target_trace_ms         = in.target_trace_ms;
        out.target_no_trace_ms      = in.target_no_trace_ms;
        out.target_bone_idx         = in.target_bone_idx;
        out.target_head_only_peek   = in.target_head_only_peek;
        out.target_lower_body_clear = in.target_lower_body_clear;
        out.target_is_prone         = in.target_is_prone;
        out.target_is_crouched      = in.target_is_crouched;
        out.ambush_initial_err_deg  = in.ambush_initial_err_deg;
        out.ambush_initial_dir_yaw  = in.ambush_initial_dir_yaw;
        out.allow_melee_lunge       = in.allow_melee_lunge;
        out.small_point_target      = in.small_point_target;
    }

    if (in.apply_reload_discipline) {
        out.clip_size                      = in.clip_size;
        out.stock_ammo                     = in.stock_ammo;
        out.akimbo_max_hand_ammo           = in.akimbo_max_hand_ammo;
        out.target_hit_recently            = in.target_hit_recently;
        out.low_ammo_discipline_enabled    = in.low_ammo_discipline_enabled;
        out.dry_swap_enabled               = in.dry_swap_enabled;
        out.suppress_ads_for_sprint_cancel = in.suppress_ads_for_sprint_cancel;
    }
}

// ============================================================================
// 4. Canonical Planner-Only BotBodySlot Writeback (Never Clobbers 3 ms State!)
// ============================================================================

inline void commit_body_slot_planner_fields(
    const botbody::BotBodySlot& tmp_slot,
    botbody::BotBodySlot& live_slot,
    bool viewkick_fix,
    std::uint32_t hold_crouch_word) noexcept {
    botbody::RecoilPlan rp = tmp_slot.recoil_plan;
    if (viewkick_fix && (rp.enabled & botbody::kRecoilPlanFlagEnabled) != 0u) {
        rp.enabled |= botbody::kRecoilPlanFlagPauseDecayFix;
    }
    // Copy ONLY planner-owned fields; aim_state, btn_state, recoil_state, and offhand_exec
    // belong exclusively to the 3 ms tickfix DLL!
    live_slot.enabled              = tmp_slot.enabled;
    live_slot.slot_gen             = tmp_slot.slot_gen;
    live_slot.aim_plan             = tmp_slot.aim_plan;
    live_slot.btn_cmd              = tmp_slot.btn_cmd;
    live_slot.recoil_plan          = rp;
    live_slot.offhand_cmd          = tmp_slot.offhand_cmd;
    live_slot.hold_crouch_until_ms = hold_crouch_word;
}

// ============================================================================
// 5. Canonical Post-Body-Step Eyes Sync (Kill-Tail Arming + Ambush Consume)
// ============================================================================

inline void finalize_eyes_after_body_step(
    botnav::eyes::EyesEngine& eyes,
    int slot,
    int firing_target_ent,
    int consumed_ambush_target_ent,
    std::int32_t now_ms) noexcept {
    if (slot < 0 || slot >= GameTraits::kMaxClients) return;
    if (consumed_ambush_target_ent >= 0) {
        eyes.consume_ambush_turn(slot, consumed_ambush_target_ent);
    }
    if (firing_target_ent >= 0) {
        eyes.on_fire(slot, firing_target_ent, now_ms);
    }
}

}  // namespace botnav::hal
