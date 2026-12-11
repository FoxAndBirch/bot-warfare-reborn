// botnav_body_tu.cpp -- /EHsc pure-math TU for BodyPlanner::plan_bot, CorridorStepper::step_bot,
// and OffhandSolver::solve_throw.
// Zero SEH, zero Windows/Plutonium/engine headers.

#define BOTNAV_USE_SPLIT_TU 1
#define BOTNAV_TU_BODY_IMPL 1

#include "botnav_common.hpp"
#include "botnav_body_planner.hpp"
#include "botnav_corridor.hpp"
#include "botnav_offhand.hpp"
