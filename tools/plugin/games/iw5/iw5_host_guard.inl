// iw5_host_guard.inl -- IW5 dedicated-only HostGuard adapter wrapping botplug::dedicated_hardware_ok.
// Preserves IW5's exact two-maker dedicated hardware & headless-cut proof verbatim.

#include "../../hal/host_guard.hpp"

namespace botnav::hal {

HostGuardVerdict evaluate_host_guard() {
    HostGuardVerdict v;
    std::string failed;
    v.allow_arm = botplug::dedicated_hardware_ok(&failed);
    v.reason = failed.empty() ? "iw5 dedicated hardware ok" : failed;
    return v;
}

}  // namespace botnav::hal
