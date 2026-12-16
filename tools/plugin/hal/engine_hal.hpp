#pragma once
// engine_hal.hpp -- Static compile-time EngineHAL contract (zero virtual vtables, SEH-safe).
//
// Shared core code calls botnav::hal::* functions instead of dereferencing IW5/T4 engine
// addresses directly. Concrete implementations live in games/iw5/iw5_hal.inl and games/t4/t4_hal.inl.

#include "game_traits.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace botnav::hal {

struct TraceResult {
    float         fraction     = 1.0f;
    float         normal[3]    = {0.0f, 0.0f, 1.0f};
    std::uint32_t surface_flags = 0u;
    std::uint32_t contents     = 0u;
    std::uint16_t hit_id       = static_cast<std::uint16_t>(GameTraits::kEntityNumNone);
    bool          allsolid     = false;
    bool          startsolid   = false;
};

enum class OrdnanceClass : std::uint8_t {
    kNone        = 0u,
    kFrag        = 1u,
    kSticky      = 2u,  // Semtex (IW5) / Sticky (T4)
    kSatchel     = 3u,  // C4 (IW5) / Satchel Charge (T4)
    kMine        = 4u,  // Claymore / Bouncing Betty
    kFlash       = 5u,
    kConcussion  = 6u,  // Stun / Tabun
    kSmoke       = 7u,
    kEmp         = 8u,
    kMolotov     = 9u,
    kThrowingKnife = 10u,
    kSignalFlare = 11u,
};

// Canonical weapon key normalization:
//   - IW5: strips leading "iw5_" / attachment suffixes as needed by IW5 weapondata tables
//   - T4:  exact full asset name (zero '_' splitting so gl_*, m2_flamethrower_mp, kar98k_scoped_mp stay distinct)
std::string canonical_weapon_key(std::string_view raw_name);

// Per-game ordnance classification (replaces hardcoded "semtex"/"emp_grenade" strings in shared glue).
OrdnanceClass classify_ordnance(std::string_view raw_name) noexcept;

// Per-game Script VM parameter introspection (replaces direct kVmTop / kVmInParams derefs in shared glue).
std::uint32_t scr_num_params() noexcept;
std::uint32_t scr_arg_type(std::uint32_t index) noexcept;

// Per-game capsule trace wrapper (abstracts IW5 6-arg Bounds vs T4 9-arg mins/maxs/end + 52-byte trace_t).
bool capsule_trace(const float start[3], const float end[3],
                   const float mins[3], const float maxs[3],
                   int pass_entity_num, std::uint32_t content_mask,
                   TraceResult* out) noexcept;

// Per-game filesystem file reader (abstracts IW5/T4 FS_ReadFile / loose raw disk read).
bool fs_read_file(const char* rel_path, std::string* out_bytes);

}  // namespace botnav::hal
