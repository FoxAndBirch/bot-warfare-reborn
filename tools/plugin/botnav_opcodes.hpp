// botnav_opcodes.hpp -- Phase 1C Part A integer opcodes for botnav_op_v1 / botnav_op_v2.
//
// Zero new GSC builtins, zero poolgate cost: botnav_flood_next(op, ...) accepts EITHER an integer
// BotOp (arg_type(0) == kTypeInt -> O(1) switch dispatch, 0 std::string allocations) OR the legacy
// string name (arg_type(0) == kTypeString -> single table lookup -> same BotOp enum value).
//
// Fixed subsystem blocks (never renumber shipped values):
//   100..199 : Eyes & lifecycle events (botnav_eyes_glue.inl)
//   200..299 : Factored Native Belief  (botnav_belief_glue.inl)
//   300..399 : Body, Corridor & Ear    (botnav_body_glue.inl)
//   400..499 : Native Brain & Kit      (botnav_brain_glue.inl)
//   500..599 : FastMove bridge         (botnav_fastmove_glue.inl)
//   600..699 : Aux / init / loadout    (S4, S5b, datablock, weapondata, loadout, botchat, poly, sidecars, rng)
#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace botnav::opcodes {

enum class Subsystem : int {
    kInvalid = 0,
    kEyes,
    kBelief,
    kBody,
    kBrain,
    kFastMove,
    kS4,
    kS5b,
    kDatablock,
    kWeapondata,
    kLoadout,
    kBotchat,
    kPoly,
    kBtz,
    kBtc1,
    kBsk1,
    kRng,
    kPersona,
};

enum class BotOp : int {
    kInvalid = 0,

    // 100..199: Eyes & lifecycle events
    kFrameSyncV1              = 100,
    kEvRoundV1                = 101,
    kEvSpawnV1                = 102,
    kEvDamageV2               = 103,
    kEvDeathV2                = 104,
    kEvSmokeV1                = 105,
    kEyesFireV1               = 106,
    kEyesClearV1              = 107,
    kEyesRayV2                = 108,
    kEyesTickV2               = 109,
    kEyesStatusV1             = 110,

    // 200..299: Factored Native Belief
    kBeliefStatusV1           = 200,
    kBeliefCueV2              = 201,
    kBeliefObjV2              = 202,
    kBeliefSightingV1         = 203,
    kBeliefHeatV1             = 204,
    kBeliefClearKillboxesV1   = 205,

    // 300..399: Body, Corridor & Ear
    kBodyGoalV2               = 300,
    kBodyStateV1              = 301,
    kBodyProfileV2            = 302,
    kBodyStatusV1             = 303,
    kBodyBriefcaseCueV1       = 304,
    kEarBlastV1               = 305,
    kEarStepsRangeV1          = 306,
    // Difficulty v3.2 per-bot preset/5-skill + Archetype v2.0 style sync:
    // args: (bot_ent, preset_id, reflexes, aim, habits, game_sense, steadiness, flags)
    kBodySkillProfileV1       = 307,

    // 400..499: Native Brain & Kit
    kBrainModeV2              = 400,
    kBrainObjV2               = 401,
    kBrainSpawnPriorV2        = 402,
    kBrainProfileV2           = 403,
    kBrainEquipV1             = 404,
    kBrainChemV1              = 405,
    kBrainActionV1            = 406,
    kBrainSkyV2               = 407,
    kBrainSkyBotV1            = 408,
    kBrainSkyHitV1            = 409,
    kBrainSkyDownV1           = 410,
    kBrainLivingSyncV1        = 411,
    kBrainStatusV1            = 412,
    kBrainCoverLineV1         = 413,
    kBrainSpottingLineV1      = 414,
    kBrainListLineV1          = 415,
    kBrainTimingV1            = 416,
    kBrainLabV1               = 417,
    // Mode Strategies v2 + Tactical Utility v2.0 live per-bot & per-team telemetry:
    kBrainModeCtxV1           = 418,
    kBrainHumanCtxV1          = 419,
    kKitBagV1                 = 420,
    kKitDeathV1               = 421,
    kKitRefusedV1             = 422,
    kKitAskV1                 = 423,
    kKitSpawnedV1             = 424,
    kBrainRideUavV1           = 425,

    // 500..599: FastMove bridge
    kFmOffV1                  = 500,
    kFmPathV1                 = 501,
    kFmLinkV1                 = 502,
    kFmAimV1                  = 503,
    kFmSeedV1                 = 504,
    kFmStatsV1                = 505,
    kFmPolyLineV1             = 506,
    kFmProgArmV1              = 507,
    kFmProgPollV1             = 508,
    kFmProgAbortV1            = 509,

    // 600..621: S4 per-bot state store
    kS4PingV1                 = 600,
    kS4TokAllocV1             = 601,
    kS4DelivStageV2           = 602,
    kS4DelivBaseV2            = 603,
    kS4DelivDynV2             = 604,
    kS4DelivCmpV1             = 605,
    kS4DelivCommitV1          = 606,
    kS4IdentSetV2             = 607,
    kS4IdentGetV1             = 608,
    kS4SnapClearV1            = 609,
    kS4SnapSetV1              = 610,
    kS4SnapCommitV1           = 611,
    kS4SnapHasV1              = 612,
    kS4SnapAllV1              = 613,
    kS4KitSaveWV2             = 614,
    kS4KitSavePV2             = 615,
    kS4KitRevV1               = 616,
    kS4KitDropV1              = 617,
    kS4KitClearFromV1         = 618,
    kS4KitGetV1               = 619,
    kS4SbSetV2                = 620,
    kS4SbGetV1                = 621,
    kS4BotSetClantagV1        = 622,

    // 625..628: S5b reaper
    kS5bInitV1                = 625,
    kS5bReapV1                = 626,
    kS5bTiInitV1              = 627,
    kS5bTiDedupV1             = 628,

    // 630..643: Datablock
    kDatablockOpenV1          = 630,
    kDatablockRowsV1          = 631,
    kDatablockKitJobV1        = 632,
    kDatablockDiffMetaV1      = 633,
    kDatablockDiffGetV1       = 634,
    kDatablockDiffSectionV1   = 635,
    kDatablockNameMultV1      = 636,
    kDatablockWtypeResetV1    = 637,
    kDatablockWtypeSetV1      = 638,
    kDatablockWtypeGetV1      = 639,
    kDatablockKitCharV1       = 640,
    kDatablockPersonaIdsV1    = 641,
    kDatablockPersonaExistsV1 = 642,
    kDatablockPersonaGetV1    = 643,

    // 645..650: Weapondata
    kWeapondataOpenV1         = 645,
    kWeapondataRowsV1         = 646,
    kWeapondataAttsV1         = 647,
    kWeapondataExclV1         = 648,
    kWeapondataKickV1         = 649,
    kWeapondataTimesV1        = 650,

    // 655..675: Loadout (direct wdglue + legacy shadow)
    kLoadoutLiveV1            = 655,
    kLoadoutPlanDirectV1      = 656,
    kLoadoutSeedResetV1       = 657,
    kLoadoutSeedGunV1         = 658,
    kLoadoutSeedCompatibleV1  = 659,
    kLoadoutSeedStreakV1      = 660,
    kLoadoutSeedCommitV1      = 661,
    kLoadoutShadowKitReceiptV1 = 662,
    kLoadoutShadowScalarV1    = 663,
    kLoadoutClassTieShadowV1  = 664,
    kLoadoutShadowBegin       = 665,
    kLoadoutShadowText        = 666,
    kLoadoutShadowNumbers     = 667,
    kLoadoutShadowPool        = 668,
    kLoadoutShadowForce       = 669,
    kLoadoutShadowGun         = 670,
    kLoadoutShadowStreak      = 671,
    kLoadoutShadowCompatible  = 672,
    kLoadoutShadowIntent      = 673,
    kLoadoutShadowRecord      = 674,
    kLoadoutShadowSolve       = 675,

    // 680..685: Botchat
    kBotchatSessionV1         = 680,
    kBotchatCountV1           = 681,
    kBotchatLineV1            = 682,
    kBotchatPickV1            = 683,
    kBotchatOpenV1            = 684,
    kBotchatStatusV1          = 685,

    // 686..687: Poly BNM1
    kPolyLinkMetaV1           = 686,
    kPolyV2PickV1             = 687,

    // 690..692: Sidecar status
    kBtzStatusV1              = 690,
    kBtc1StatusV1             = 691,
    kBsk1StatusV1             = 692,

    // 695: Lab-only RNG twin
    kRngV1                    = 695,

    // 700..709: Unified C++ Difficulty + Personality + Name-Lean + Mood engine (Spec 2 Stage 2)
    kPersonaAssignV1          = 700,
    kPersonaMoodEventV1       = 701,
    kPersonaResetMatchV1      = 702,
};

struct OpEntry {
    BotOp op;
    Subsystem sub;
    std::string_view name;
};

// Single source of truth for every opcode's numeric ID, subsystem, and canonical string name.
inline constexpr auto kOpTable = std::to_array<OpEntry>({
    // 100..199: Eyes & events
    {BotOp::kFrameSyncV1,              Subsystem::kEyes,       "frame_sync_v1"},
    {BotOp::kEvRoundV1,                Subsystem::kEyes,       "ev_round_v1"},
    {BotOp::kEvSpawnV1,                Subsystem::kEyes,       "ev_spawn_v1"},
    {BotOp::kEvDamageV2,               Subsystem::kEyes,       "ev_damage_v2"},
    {BotOp::kEvDeathV2,                Subsystem::kEyes,       "ev_death_v2"},
    {BotOp::kEvSmokeV1,                Subsystem::kEyes,       "ev_smoke_v1"},
    {BotOp::kEyesFireV1,               Subsystem::kEyes,       "eyes_fire_v1"},
    {BotOp::kEyesClearV1,              Subsystem::kEyes,       "eyes_clear_v1"},
    {BotOp::kEyesRayV2,                Subsystem::kEyes,       "eyes_ray_v2"},
    {BotOp::kEyesTickV2,               Subsystem::kEyes,       "eyes_tick_v2"},
    {BotOp::kEyesStatusV1,             Subsystem::kEyes,       "eyes_status_v1"},

    // 200..299: Belief
    {BotOp::kBeliefStatusV1,           Subsystem::kBelief,     "belief_status_v1"},
    {BotOp::kBeliefCueV2,              Subsystem::kBelief,     "belief_cue_v2"},
    {BotOp::kBeliefObjV2,              Subsystem::kBelief,     "belief_obj_v2"},
    {BotOp::kBeliefSightingV1,         Subsystem::kBelief,     "belief_sighting_v1"},
    {BotOp::kBeliefHeatV1,             Subsystem::kBelief,     "belief_heat_v1"},
    {BotOp::kBeliefClearKillboxesV1,   Subsystem::kBelief,     "belief_clear_killboxes_v1"},

    // 300..399: Body, Corridor & Ear
    {BotOp::kBodyGoalV2,               Subsystem::kBody,       "body_goal_v2"},
    {BotOp::kBodyStateV1,              Subsystem::kBody,       "body_state_v1"},
    {BotOp::kBodyProfileV2,            Subsystem::kBody,       "body_profile_v2"},
    {BotOp::kBodyStatusV1,             Subsystem::kBody,       "body_status_v1"},
    {BotOp::kBodyBriefcaseCueV1,       Subsystem::kBody,       "body_briefcase_cue_v1"},
    {BotOp::kEarBlastV1,               Subsystem::kBody,       "ear_blast_v1"},
    {BotOp::kEarStepsRangeV1,          Subsystem::kBody,       "ear_steps_range_v1"},
    {BotOp::kBodySkillProfileV1,       Subsystem::kBody,       "body_skill_profile_v1"},

    // 400..499: Brain & Kit
    {BotOp::kBrainModeV2,              Subsystem::kBrain,      "brain_mode_v2"},
    {BotOp::kBrainObjV2,               Subsystem::kBrain,      "brain_obj_v2"},
    {BotOp::kBrainSpawnPriorV2,        Subsystem::kBrain,      "brain_spawn_prior_v2"},
    {BotOp::kBrainProfileV2,           Subsystem::kBrain,      "brain_profile_v2"},
    {BotOp::kBrainEquipV1,             Subsystem::kBrain,      "brain_equip_v1"},
    {BotOp::kBrainChemV1,              Subsystem::kBrain,      "brain_chem_v1"},
    {BotOp::kBrainActionV1,            Subsystem::kBrain,      "brain_action_v1"},
    {BotOp::kBrainSkyV2,               Subsystem::kBrain,      "brain_sky_v2"},
    {BotOp::kBrainSkyBotV1,            Subsystem::kBrain,      "brain_sky_bot_v1"},
    {BotOp::kBrainSkyHitV1,            Subsystem::kBrain,      "brain_sky_hit_v1"},
    {BotOp::kBrainSkyDownV1,           Subsystem::kBrain,      "brain_sky_down_v1"},
    {BotOp::kBrainLivingSyncV1,        Subsystem::kBrain,      "brain_living_sync_v1"},
    {BotOp::kBrainStatusV1,            Subsystem::kBrain,      "brain_status_v1"},
    {BotOp::kBrainCoverLineV1,         Subsystem::kBrain,      "brain_cover_line_v1"},
    {BotOp::kBrainSpottingLineV1,      Subsystem::kBrain,      "brain_spotting_line_v1"},
    {BotOp::kBrainListLineV1,          Subsystem::kBrain,      "brain_list_line_v1"},
    {BotOp::kBrainTimingV1,            Subsystem::kBrain,      "brain_timing_v1"},
    {BotOp::kBrainLabV1,               Subsystem::kBrain,      "brain_lab_v1"},
    {BotOp::kBrainModeCtxV1,           Subsystem::kBrain,      "brain_mode_ctx_v1"},
    {BotOp::kBrainHumanCtxV1,          Subsystem::kBrain,      "brain_human_ctx_v1"},
    {BotOp::kKitBagV1,                 Subsystem::kBrain,      "kit_bag_v1"},
    {BotOp::kKitDeathV1,               Subsystem::kBrain,      "kit_death_v1"},
    {BotOp::kKitRefusedV1,             Subsystem::kBrain,      "kit_refused_v1"},
    {BotOp::kKitAskV1,                 Subsystem::kBrain,      "kit_ask_v1"},
    {BotOp::kKitSpawnedV1,             Subsystem::kBrain,      "kit_spawned_v1"},
    {BotOp::kBrainRideUavV1,           Subsystem::kBrain,      "brain_ride_uav_v1"},

    // 500..599: FastMove
    {BotOp::kFmOffV1,                  Subsystem::kFastMove,   "fm_off_v1"},
    {BotOp::kFmPathV1,                 Subsystem::kFastMove,   "fm_path_v1"},
    {BotOp::kFmLinkV1,                 Subsystem::kFastMove,   "fm_link_v1"},
    {BotOp::kFmAimV1,                  Subsystem::kFastMove,   "fm_aim_v1"},
    {BotOp::kFmSeedV1,                 Subsystem::kFastMove,   "fm_seed_v1"},
    {BotOp::kFmStatsV1,                Subsystem::kFastMove,   "fm_stats_v1"},
    {BotOp::kFmPolyLineV1,             Subsystem::kFastMove,   "fm_poly_line_v1"},
    {BotOp::kFmProgArmV1,              Subsystem::kFastMove,   "fm_prog_arm_v1"},
    {BotOp::kFmProgPollV1,             Subsystem::kFastMove,   "fm_prog_poll_v1"},
    {BotOp::kFmProgAbortV1,            Subsystem::kFastMove,   "fm_prog_abort_v1"},

    // 600..622: S4
    {BotOp::kS4PingV1,                 Subsystem::kS4,         "s4_ping_v1"},
    {BotOp::kS4TokAllocV1,             Subsystem::kS4,         "s4_tok_alloc_v1"},
    {BotOp::kS4DelivStageV2,           Subsystem::kS4,         "s4_deliv_stage_v2"},
    {BotOp::kS4DelivBaseV2,            Subsystem::kS4,         "s4_deliv_base_v2"},
    {BotOp::kS4DelivDynV2,             Subsystem::kS4,         "s4_deliv_dyn_v2"},
    {BotOp::kS4DelivCmpV1,             Subsystem::kS4,         "s4_deliv_cmp_v1"},
    {BotOp::kS4DelivCommitV1,          Subsystem::kS4,         "s4_deliv_commit_v1"},
    {BotOp::kS4IdentSetV2,             Subsystem::kS4,         "s4_ident_set_v2"},
    {BotOp::kS4IdentGetV1,             Subsystem::kS4,         "s4_ident_get_v1"},
    {BotOp::kS4SnapClearV1,            Subsystem::kS4,         "s4_snap_clear_v1"},
    {BotOp::kS4SnapSetV1,              Subsystem::kS4,         "s4_snap_set_v1"},
    {BotOp::kS4SnapCommitV1,           Subsystem::kS4,         "s4_snap_commit_v1"},
    {BotOp::kS4SnapHasV1,              Subsystem::kS4,         "s4_snap_has_v1"},
    {BotOp::kS4SnapAllV1,              Subsystem::kS4,         "s4_snap_all_v1"},
    {BotOp::kS4KitSaveWV2,             Subsystem::kS4,         "s4_kit_save_w_v2"},
    {BotOp::kS4KitSavePV2,             Subsystem::kS4,         "s4_kit_save_p_v2"},
    {BotOp::kS4KitRevV1,               Subsystem::kS4,         "s4_kit_rev_v1"},
    {BotOp::kS4KitDropV1,              Subsystem::kS4,         "s4_kit_drop_v1"},
    {BotOp::kS4KitClearFromV1,         Subsystem::kS4,         "s4_kit_clear_from_v1"},
    {BotOp::kS4KitGetV1,               Subsystem::kS4,         "s4_kit_get_v1"},
    {BotOp::kS4SbSetV2,                Subsystem::kS4,         "s4_sb_set_v2"},
    {BotOp::kS4SbGetV1,                Subsystem::kS4,         "s4_sb_get_v1"},
    {BotOp::kS4BotSetClantagV1,        Subsystem::kS4,         "bot_set_clantag_v1"},

    // 625..628: S5b
    {BotOp::kS5bInitV1,                Subsystem::kS5b,        "s5b_init_v1"},
    {BotOp::kS5bReapV1,                Subsystem::kS5b,        "s5b_reap_v1"},
    {BotOp::kS5bTiInitV1,              Subsystem::kS5b,        "s5b_ti_init_v1"},
    {BotOp::kS5bTiDedupV1,             Subsystem::kS5b,        "s5b_ti_dedup_v1"},

    // 630..643: Datablock
    {BotOp::kDatablockOpenV1,          Subsystem::kDatablock,  "datablock_open_v1"},
    {BotOp::kDatablockRowsV1,          Subsystem::kDatablock,  "datablock_rows_v1"},
    {BotOp::kDatablockKitJobV1,        Subsystem::kDatablock,  "datablock_kit_job_v1"},
    {BotOp::kDatablockDiffMetaV1,      Subsystem::kDatablock,  "datablock_diff_meta_v1"},
    {BotOp::kDatablockDiffGetV1,       Subsystem::kDatablock,  "datablock_diff_get_v1"},
    {BotOp::kDatablockDiffSectionV1,   Subsystem::kDatablock,  "datablock_diff_section_v1"},
    {BotOp::kDatablockNameMultV1,      Subsystem::kDatablock,  "datablock_name_mult_v1"},
    {BotOp::kDatablockWtypeResetV1,    Subsystem::kDatablock,  "datablock_wtype_reset_v1"},
    {BotOp::kDatablockWtypeSetV1,      Subsystem::kDatablock,  "datablock_wtype_set_v1"},
    {BotOp::kDatablockWtypeGetV1,      Subsystem::kDatablock,  "datablock_wtype_get_v1"},
    {BotOp::kDatablockKitCharV1,       Subsystem::kDatablock,  "datablock_kit_char_v1"},
    {BotOp::kDatablockPersonaIdsV1,    Subsystem::kDatablock,  "datablock_persona_ids_v1"},
    {BotOp::kDatablockPersonaExistsV1, Subsystem::kDatablock,  "datablock_persona_exists_v1"},
    {BotOp::kDatablockPersonaGetV1,    Subsystem::kDatablock,  "datablock_persona_get_v1"},

    // 645..650: Weapondata
    {BotOp::kWeapondataOpenV1,         Subsystem::kWeapondata, "weapondata_open_v1"},
    {BotOp::kWeapondataRowsV1,         Subsystem::kWeapondata, "weapondata_rows_v1"},
    {BotOp::kWeapondataAttsV1,         Subsystem::kWeapondata, "weapondata_atts_v1"},
    {BotOp::kWeapondataExclV1,         Subsystem::kWeapondata, "weapondata_excl_v1"},
    {BotOp::kWeapondataKickV1,         Subsystem::kWeapondata, "weapondata_kick_v1"},
    {BotOp::kWeapondataTimesV1,        Subsystem::kWeapondata, "weapondata_times_v1"},

    // 655..675: Loadout
    {BotOp::kLoadoutLiveV1,            Subsystem::kLoadout,    "loadout_live_v1"},
    {BotOp::kLoadoutPlanDirectV1,      Subsystem::kLoadout,    "loadout_plan_direct_v1"},
    {BotOp::kLoadoutSeedResetV1,       Subsystem::kLoadout,    "loadout_seed_reset_v1"},
    {BotOp::kLoadoutSeedGunV1,         Subsystem::kLoadout,    "loadout_seed_gun_v1"},
    {BotOp::kLoadoutSeedCompatibleV1,  Subsystem::kLoadout,    "loadout_seed_compatible_v1"},
    {BotOp::kLoadoutSeedStreakV1,      Subsystem::kLoadout,    "loadout_seed_streak_v1"},
    {BotOp::kLoadoutSeedCommitV1,      Subsystem::kLoadout,    "loadout_seed_commit_v1"},
    {BotOp::kLoadoutShadowKitReceiptV1, Subsystem::kLoadout,   "loadout_shadow_kit_receipt_v1"},
    {BotOp::kLoadoutShadowScalarV1,    Subsystem::kLoadout,    "loadout_shadow_scalar_v1"},
    {BotOp::kLoadoutClassTieShadowV1,  Subsystem::kLoadout,    "loadout_class_tie_shadow_v1"},
    {BotOp::kLoadoutShadowBegin,       Subsystem::kLoadout,    "loadout_shadow_v1_begin"},
    {BotOp::kLoadoutShadowText,        Subsystem::kLoadout,    "loadout_shadow_v1_text"},
    {BotOp::kLoadoutShadowNumbers,     Subsystem::kLoadout,    "loadout_shadow_v1_numbers"},
    {BotOp::kLoadoutShadowPool,        Subsystem::kLoadout,    "loadout_shadow_v1_pool"},
    {BotOp::kLoadoutShadowForce,       Subsystem::kLoadout,    "loadout_shadow_v1_force"},
    {BotOp::kLoadoutShadowGun,         Subsystem::kLoadout,    "loadout_shadow_v1_gun"},
    {BotOp::kLoadoutShadowStreak,      Subsystem::kLoadout,    "loadout_shadow_v1_streak"},
    {BotOp::kLoadoutShadowCompatible,  Subsystem::kLoadout,    "loadout_shadow_v1_compatible"},
    {BotOp::kLoadoutShadowIntent,      Subsystem::kLoadout,    "loadout_shadow_v1_intent"},
    {BotOp::kLoadoutShadowRecord,      Subsystem::kLoadout,    "loadout_shadow_v1_record"},
    {BotOp::kLoadoutShadowSolve,       Subsystem::kLoadout,    "loadout_shadow_v1_solve"},

    // 680..685: Botchat
    {BotOp::kBotchatSessionV1,         Subsystem::kBotchat,    "botchat_session_v1"},
    {BotOp::kBotchatCountV1,           Subsystem::kBotchat,    "botchat_count_v1"},
    {BotOp::kBotchatLineV1,            Subsystem::kBotchat,    "botchat_line_v1"},
    {BotOp::kBotchatPickV1,            Subsystem::kBotchat,    "botchat_pick_v1"},
    {BotOp::kBotchatOpenV1,            Subsystem::kBotchat,    "botchat_open_v1"},
    {BotOp::kBotchatStatusV1,          Subsystem::kBotchat,    "botchat_status_v1"},

    // 686..687: Poly BNM1
    {BotOp::kPolyLinkMetaV1,           Subsystem::kPoly,       "poly_link_meta_v1"},
    {BotOp::kPolyV2PickV1,             Subsystem::kPoly,       "poly_v2_pick_v1"},

    // 690..692: Sidecar status
    {BotOp::kBtzStatusV1,              Subsystem::kBtz,        "btz_status_v1"},
    {BotOp::kBtc1StatusV1,             Subsystem::kBtc1,       "btc1_status_v1"},
    {BotOp::kBsk1StatusV1,             Subsystem::kBsk1,       "bsk1_status_v1"},

    // 695: Lab-only RNG twin
    {BotOp::kRngV1,                    Subsystem::kRng,        "rng_v1"},

    // 700..702: Unified C++ Persona + Difficulty
    {BotOp::kPersonaAssignV1,          Subsystem::kPersona,    "persona_assign_v1"},
    {BotOp::kPersonaMoodEventV1,       Subsystem::kPersona,    "persona_mood_event_v1"},
    {BotOp::kPersonaResetMatchV1,      Subsystem::kPersona,    "persona_reset_match_v1"},
});

namespace detail {

constexpr int kMinOpId = 100;
constexpr int kMaxOpId = 709;
constexpr std::size_t kLutSize = static_cast<std::size_t>(kMaxOpId - kMinOpId + 1);

struct LutSlot {
    BotOp op = BotOp::kInvalid;
    Subsystem sub = Subsystem::kInvalid;
    std::string_view name{};
};

constexpr std::array<LutSlot, kLutSize> build_lut() noexcept {
    std::array<LutSlot, kLutSize> lut{};
    for (const auto& e : kOpTable) {
        const int id = static_cast<int>(e.op);
        if (id >= kMinOpId && id <= kMaxOpId) {
            lut[static_cast<std::size_t>(id - kMinOpId)] = LutSlot{e.op, e.sub, e.name};
        }
    }
    return lut;
}

inline constexpr auto kIdLut = build_lut();

}  // namespace detail

// O(1) bounds-checked integer -> BotOp lookup (zero branches beyond range check).
constexpr BotOp from_int(int raw) noexcept {
    if (raw < detail::kMinOpId || raw > detail::kMaxOpId) return BotOp::kInvalid;
    return detail::kIdLut[static_cast<std::size_t>(raw - detail::kMinOpId)].op;
}

// O(1) BotOp -> Subsystem lookup.
constexpr Subsystem subsystem_of(BotOp op) noexcept {
    const int raw = static_cast<int>(op);
    if (raw < detail::kMinOpId || raw > detail::kMaxOpId) return Subsystem::kInvalid;
    return detail::kIdLut[static_cast<std::size_t>(raw - detail::kMinOpId)].sub;
}

// O(1) BotOp -> canonical string name lookup.
constexpr std::string_view to_string(BotOp op) noexcept {
    const int raw = static_cast<int>(op);
    if (raw < detail::kMinOpId || raw > detail::kMaxOpId) return {};
    return detail::kIdLut[static_cast<std::size_t>(raw - detail::kMinOpId)].name;
}

// String -> BotOp lookup (zero heap allocations; used for legacy string-name callers).
constexpr BotOp from_string(std::string_view name) noexcept {
    if (name.empty()) return BotOp::kInvalid;
    for (const auto& e : kOpTable) {
        if (e.name == name) return e.op;
    }
    return BotOp::kInvalid;
}

}  // namespace botnav::opcodes
