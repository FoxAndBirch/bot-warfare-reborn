#pragma once
// game_traits.hpp -- Compile-time GameTraits dispatch header (zero engine VAs, zero virtual vtables).
//
// Builds one DLL pair per game from the exact same shared C++20 source:
//   - Default (or -DBOTNAV_GAME_IW5): Iw5Traits (kMaxClients=18, kEntityNumNone=2047)
//   - -DBOTNAV_GAME_T4:               T4Traits  (kMaxClients=64, kEntityNumNone=1023)

#ifdef BOTNAV_GAME_T4
#include "../games/t4/t4_traits.hpp"
namespace botnav::hal {
using GameTraits = T4Traits;
}  // namespace botnav::hal
#else
#define BOTNAV_HAL_CANONICAL_OFFHAND_STATE_DEFINED 1
#include "../games/iw5/iw5_traits.hpp"
namespace botnav::hal {
using GameTraits = Iw5Traits;
}  // namespace botnav::hal
#endif

namespace botnav::hal {

static_assert(GameTraits::kMaxClients > 0 && GameTraits::kMaxClients <= 64,
              "GameTraits::kMaxClients must fit in a 64-bit client bitmask");
static_assert(GameTraits::kEntityNumNone > 0 && GameTraits::kEntityNumNone < GameTraits::kMaxEntities,
              "GameTraits::kEntityNumNone must be a valid sentinel inside kMaxEntities");

}  // namespace botnav::hal
