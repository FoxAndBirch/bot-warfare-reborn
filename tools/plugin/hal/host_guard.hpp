#pragma once
// host_guard.hpp -- Compile-time HostGuard contract (IW5 dedicated-only vs T4 offline-LAN/dedicated active host).
//
// Guarantees:
//   - Zero GetCommandLineA() calls in either game.
//   - Unconditional GSC builtin registration in on_startup() (zero engine memory reads there).
//   - Arming/patching happens strictly in on_game_init() and disarms cleanly in on_game_shutdown().

#include <string>

namespace botnav::hal {

struct HostGuardVerdict {
    bool        allow_arm = false;
    std::string reason;
};

HostGuardVerdict evaluate_host_guard();

}  // namespace botnav::hal
