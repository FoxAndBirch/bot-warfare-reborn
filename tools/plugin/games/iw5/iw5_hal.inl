// iw5_hal.inl -- IW5 concrete implementations of botnav::hal::* static EngineHAL functions.
// Included once in botnav_plugin.cpp (compiled with /EHa under default --game iw5).

#include "iw5_offsets.hpp"
#include "../../hal/engine_hal.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

namespace botnav::hal {

std::string canonical_weapon_key(std::string_view raw_name) {
    std::string s;
    s.reserve(raw_name.size());
    for (unsigned char c : raw_name) {
        s.push_back(static_cast<char>(std::tolower(c)));
    }
    if (s.rfind("iw5_", 0u) == 0u) {
        s.erase(0u, 4u);
    }
    return s;
}

OrdnanceClass classify_ordnance(std::string_view raw_name) noexcept {
    if (raw_name == "frag_grenade_mp" || raw_name == "frag_grenade_short_mp") return OrdnanceClass::kFrag;
    if (raw_name == "semtex_mp") return OrdnanceClass::kSticky;
    if (raw_name == "c4_mp") return OrdnanceClass::kSatchel;
    if (raw_name == "claymore_mp" || raw_name == "bouncingbetty_mp") return OrdnanceClass::kMine;
    if (raw_name == "flash_grenade_mp") return OrdnanceClass::kFlash;
    if (raw_name == "concussion_grenade_mp") return OrdnanceClass::kConcussion;
    if (raw_name == "smoke_grenade_mp") return OrdnanceClass::kSmoke;
    if (raw_name == "emp_grenade_mp") return OrdnanceClass::kEmp;
    if (raw_name == "throwingknife_mp") return OrdnanceClass::kThrowingKnife;
    return OrdnanceClass::kNone;
}

std::uint32_t scr_num_params() noexcept {
    return *reinterpret_cast<const std::uint32_t*>(botnav::iw5::kVmInParamsAddr);
}

std::uint32_t scr_arg_type(std::uint32_t index) noexcept {
    struct RawVmValue { std::uint32_t raw; std::uint32_t type; };
    const auto* top = *reinterpret_cast<const RawVmValue* const*>(botnav::iw5::kVmTopAddr);
    return (top - index)->type;
}

bool capsule_trace(const float start[3], const float end[3],
                   const float mins[3], const float maxs[3],
                   int pass_entity_num, std::uint32_t content_mask,
                   TraceResult* out) noexcept {
    if (!start || !end || !mins || !maxs || !out) return false;
    using Iw5CapsuleFn = void(__cdecl*)(void*, const float*, const float*, const float*, int, int);
    const auto fn = reinterpret_cast<Iw5CapsuleFn>(0x0050CF40u);
    const float bounds24[6] = {
        0.5f * (mins[0] + maxs[0]),
        0.5f * (mins[1] + maxs[1]),
        0.5f * (mins[2] + maxs[2]),
        0.5f * (maxs[0] - mins[0]),
        0.5f * (maxs[1] - mins[1]),
        0.5f * (maxs[2] - mins[2]),
    };
    unsigned char raw[44] = {};
    __try {
        fn(raw, start, end, bounds24, pass_entity_num, static_cast<int>(content_mask));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    std::memcpy(&out->fraction, raw + 0x00u, 4u);
    std::memcpy(out->normal, raw + 0x04u, 12u);
    std::memcpy(&out->surface_flags, raw + 0x10u, 4u);
    std::memcpy(&out->contents, raw + 0x14u, 4u);
    std::memcpy(&out->hit_id, raw + 0x20u, 2u);
    out->allsolid   = raw[0x28u] != 0u;
    out->startsolid = raw[0x29u] != 0u;
    return true;
}

bool fs_read_file(const char* rel_path, std::string* out_bytes) {
    if (!rel_path || !*rel_path || !out_bytes) return false;
    std::ifstream f(rel_path, std::ios::binary);
    if (!f) return false;
    out_bytes->assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

}  // namespace botnav::hal
