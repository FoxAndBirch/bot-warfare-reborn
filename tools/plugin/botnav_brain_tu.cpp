// botnav_brain_tu.cpp -- /EHsc pure-math TU for BrainEngine::decide_bot, decide_normal,
// and update_route. Zero SEH, zero Windows/Plutonium/engine headers.

#define BOTNAV_USE_SPLIT_TU 1
#define BOTNAV_TU_BRAIN_IMPL 1

#include "botnav_common.hpp"
#include "botnav_brain.hpp"

static_assert(botnav::common::kArchetypeCount == static_cast<std::uint8_t>(botbrain::ARCH_COUNT),
              "botnav_common.hpp ArchetypeId count must match botbrain::ARCH_COUNT");
