// botnav_aux_glue.cpp -- /EHa engine-memory & SEH glue TU for auxiliary subsystems:
// botchat, polygon nav builtins, weapondata, datablock, rng, s5b reaper, s4 store,
// stuck log, black box, input recorder, peekstub, and direct/shadow loadout planner.

#include "botnav_plugin_api.hpp"

namespace botplug {

#include "botnav_botchat_glue.inl"
#include "botnav_poly_glue.inl"
#include "botnav_weapondata_glue.inl"
#include "botnav_datablock_glue.inl"
#include "botnav_rng_glue.inl"
#include "botnav_s5b_glue.inl"
#include "botnav_s4_glue.inl"
#include "botnav_stuck_log_glue.inl"
#include "botnav_black_box_glue.inl"
#define BOTNAV_RECORD_GAP bodyg::g_gap
#define BOTNAV_RECORD_LEGS bodyg::g_legs
#define BOTNAV_RECORD_MOVER bodyg::g_corridor
#define BOTNAV_RECORD_BODY bodyg::g_planner
#include "botnav_record_glue.inl"
#include "botnav_peekstub_glue.inl"

}  // namespace botplug

#define BOTNAV_IN_BOTPLUG_NS 1
#include "botnav_loadout_glue.inl"
