// botnav_body_glue.cpp -- /EHa engine-memory & SEH glue TU for FastMove/BPR1,
// Native Body/Corridor/Offhand/Ear/QuietApproach/Vantage, and Jump Bench traces.

#include "botnav_plugin_api.hpp"
#include "botnav_skill_script.hpp"
#include "hal/combat_parity.hpp"

namespace botplug {

#include "botnav_fastmove_glue.inl"
#include "botnav_body_glue.inl"
#include "botnav_jump_bench_glue.inl"

}  // namespace botplug
