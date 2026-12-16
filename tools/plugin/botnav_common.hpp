#pragma once
// botnav_common.hpp -- Pure C++20 shared primitives, IW5 engine address/offset constants,
// and canonical 20-archetype IDs shared across botnav.dll translation units.
// Zero Windows/Plutonium/SEH headers; safe to include from /EHsc pure-math TUs.

#include "hal/game_traits.hpp"
#ifndef BOTNAV_GAME_T4
#include "games/iw5/iw5_offsets.hpp"
#endif

#include <cmath>
#include <cstdint>

namespace botnav::common {

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline float dist_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

inline float dist_2d_sq(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

inline float dot(const Vec3f& a, const Vec3f& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

#ifndef BOTNAV_GAME_T4
// Legacy IW5 address aliases (canonical definitions live in games/iw5/iw5_offsets.hpp).
constexpr std::uintptr_t kPreferredBase    = botnav::iw5::kPreferredBase;
constexpr std::uintptr_t kLevelTimeAddr    = botnav::iw5::kLevelTimeAddr;
constexpr std::uintptr_t kVmTopAddr        = botnav::iw5::kVmTopAddr;
constexpr std::uintptr_t kVmInParamsAddr   = botnav::iw5::kVmInParamsAddr;
constexpr std::uintptr_t kGEntitiesAddr    = botnav::iw5::kGEntitiesAddr;
constexpr std::uint32_t  kGEntityStride    = botnav::iw5::kGEntityStride;
constexpr std::uint32_t  kGEntityClient    = botnav::iw5::kGEntityClient;
constexpr std::uintptr_t kWeapCompleteAddr = botnav::iw5::kWeapCompleteAddr;
constexpr std::uintptr_t kWeapDefsAddr     = botnav::iw5::kWeapDefsAddr;
#else
constexpr std::uintptr_t kPreferredBase    = t4::kPreferredBase;
#endif

constexpr int kMaxClients    = botnav::hal::GameTraits::kMaxClients;
constexpr int kMaxEntities   = botnav::hal::GameTraits::kMaxEntities;
constexpr int kEntityNumNone = botnav::hal::GameTraits::kEntityNumNone;

// Script VM stack value types (Scr_Get* handlers in iw5mp.exe).
enum VmValueType : std::uint32_t {
    kTypeString = 2u,
    kTypeVector = 4u,
    kTypeFloat  = 5u,
    kTypeInt    = 6u,
};

// Canonical 20 bot archetypes (parity with _bot_personality.gsc and botbrain::ArchetypeId).
enum class ArchetypeId : std::uint8_t {
    Rusher        = 0,
    Camper        = 1,
    Sniper        = 2,
    Quickscoper   = 3,
    Demolitionist = 4,
    Rambo         = 5,
    Sweat         = 6,
    ActualBot     = 7,
    Teamplayer    = 8,
    Coward        = 9,
    Loudmouth     = 10,
    Streamer      = 11,
    Gremlin       = 12,
    Rifleman      = 13,
    Lurker        = 14,
    Pointman      = 15,
    Heavy         = 16,
    Marksman      = 17,
    Rat           = 18,
    Femboy        = 19,
    Count         = 20,
};

constexpr std::uint8_t kArchetypeCount = static_cast<std::uint8_t>(ArchetypeId::Count);

}  // namespace botnav::common
