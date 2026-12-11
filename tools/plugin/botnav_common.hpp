#pragma once
// botnav_common.hpp -- Pure C++20 shared primitives, IW5 engine address/offset constants,
// and canonical 20-archetype IDs shared across botnav.dll translation units.
// Zero Windows/Plutonium/SEH headers; safe to include from /EHsc pure-math TUs.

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

// Verified IW5 dedicated server (iw5mp.exe) base addresses, VM layout, and entity constants.
constexpr std::uintptr_t kPreferredBase   = 0x00400000u;
constexpr std::uintptr_t kLevelTimeAddr   = 0x01C6D980u;
constexpr std::uintptr_t kVmTopAddr       = 0x020B4A90u;
constexpr std::uintptr_t kVmInParamsAddr  = 0x020B4A98u;
constexpr std::uintptr_t kGEntitiesAddr   = 0x01A66E28u;
constexpr std::uint32_t  kGEntityStride   = 0x274u;
constexpr std::uint32_t  kGEntityClient   = 0x158u;
constexpr std::uintptr_t kWeapCompleteAddr = 0x008DF9C0u;
constexpr std::uintptr_t kWeapDefsAddr     = 0x008DFD88u;

constexpr int kMaxClients    = 18;
constexpr int kMaxEntities   = 2048;
constexpr int kEntityNumNone = 2047;  // IW5 GENTITYNUM_BITS=11 -> 0x7FF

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
