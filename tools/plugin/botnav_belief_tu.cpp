// botnav_belief_tu.cpp -- /EHsc pure-math TU for factored native enemy-belief inference
// (BeliefEngine map init, cue ingestion, stepping, preaim/highground/airstrike/watcher queries,
// centrality, exit flow, and keep-mask builder).
// Zero SEH, zero Windows/Plutonium/engine headers.

#define BOTNAV_USE_SPLIT_TU 1
#define BOTNAV_TU_BELIEF_IMPL 1

#include "botnav_common.hpp"
#include "botnav_belief.hpp"
