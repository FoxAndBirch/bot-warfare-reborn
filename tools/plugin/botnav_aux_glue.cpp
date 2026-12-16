// botnav_aux_glue.cpp -- /EHa engine-memory & SEH glue TU for auxiliary subsystems:
// poly nav builtins, weapondata, datablock, s4 store, stuck log, black box, input recorder,
// loadout planner, plus game-specific VM/OS glue isolated under games/{iw5,t4}/.

#include "botnav_plugin_api.hpp"
#include "botnav_skill_script.hpp"

namespace botplug {

#ifndef BOTNAV_GAME_T4
#include "games/iw5/iw5_aux_glue.inl"
#endif

#include "botnav_poly_glue.inl"
#include "botnav_persona_glue.inl"
#include "botnav_weapondata_glue.inl"
#include "botnav_datablock_glue.inl"
#include "botnav_s4_glue.inl"
#include "botnav_stuck_log_glue.inl"
#include "botnav_black_box_glue.inl"
#define BOTNAV_RECORD_GAP bodyg::g_gap
#define BOTNAV_RECORD_LEGS bodyg::g_legs
#define BOTNAV_RECORD_MOVER bodyg::g_corridor
#define BOTNAV_RECORD_BODY bodyg::g_planner
#include "botnav_record_glue.inl"

}  // namespace botplug

#define BOTNAV_IN_BOTPLUG_NS 1
#include "botnav_loadout_glue.inl"
