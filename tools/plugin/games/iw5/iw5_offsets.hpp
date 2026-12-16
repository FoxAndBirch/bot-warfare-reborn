#pragma once
// iw5_offsets.hpp -- Verified IW5 dedicated server (iw5mp.exe DB3) engine addresses and struct offsets.
//
// Zero Windows/Plutonium/SEH headers; safe to include from pure-math /EHsc TUs and offline hosts.
// Shared core headers must NEVER hardcode these addresses directly -- use hal/game_traits.hpp
// and hal/engine_hal.hpp instead.

#include <cstdint>

namespace botnav::iw5 {

// ------------------------------------------------------------------ core image & VM addresses
constexpr std::uintptr_t kPreferredBase    = 0x00400000u;
constexpr std::uintptr_t kLevelTimeAddr    = 0x01C6D980u;
constexpr std::uintptr_t kVmTopAddr        = 0x020B4A90u;
constexpr std::uintptr_t kVmInParamsAddr   = 0x020B4A98u;
constexpr std::uintptr_t kGEntitiesAddr    = 0x01A66E28u;
constexpr std::uint32_t  kGEntityStride    = 0x274u;
constexpr std::uint32_t  kGEntityClient    = 0x158u;
constexpr std::uintptr_t kWeapCompleteAddr = 0x008DF9C0u;
constexpr std::uintptr_t kWeapDefsAddr     = 0x008DFD88u;

// ------------------------------------------------------------------ Script VM / Dvar / Movement VAs
constexpr std::uintptr_t kFnScrGetInt       = 0x0056A010u;
constexpr std::uintptr_t kFnScrGetFloat     = 0x0056A190u;
constexpr std::uintptr_t kFnScrGetString    = 0x0056A3D0u;
constexpr std::uintptr_t kFnScrGetVector    = 0x0056A4D0u;
constexpr std::uintptr_t kFnScrAddInt       = 0x0056AA20u;
constexpr std::uintptr_t kFnScrAddFloat     = 0x0056AA70u;
constexpr std::uintptr_t kFnScrAddString    = 0x0056AC00u;
constexpr std::uintptr_t kFnScrAddVector    = 0x0056AD20u;
constexpr std::uintptr_t kFnScrMakeArray    = 0x0056ADE0u;
constexpr std::uintptr_t kFnScrAddArray     = 0x0056AE30u;
constexpr std::uintptr_t kFnDvarFindVar     = 0x005BDCC0u;
constexpr std::uintptr_t kFnDvarGetString   = 0x005BDE50u;
constexpr std::uintptr_t kFnWeaponMoveScale = 0x004321F0u;
constexpr std::uintptr_t kFnPMSprintTimeMax = 0x0041BA70u;

// ------------------------------------------------------------------ bottickfix IW5 hook & client/ps offsets
constexpr std::uintptr_t kTickfixCallSite    = 0x004F97C9u;
constexpr std::uintptr_t kTickfixThink       = 0x004F90B0u;
constexpr std::uintptr_t kClientCountAddr    = 0x04B5CF8Cu;
constexpr std::uintptr_t kClientsAddr        = 0x04B5CF90u;
constexpr std::uint32_t  kClientSize         = 0x78698u;
constexpr std::uint32_t  kClState            = 0x0u;
constexpr std::uint32_t  kClKind             = 0x28u;
constexpr std::uint32_t  kClEntity           = 0x21428u;

constexpr std::uint32_t  kPsTime             = 0x000u;
constexpr std::uint32_t  kPsPmType           = 0x004u;
constexpr std::uint32_t  kPsFlags            = 0x00Cu;
constexpr std::uint32_t  kPsOtherFlags       = 0x014u;
constexpr std::uint32_t  kPsOrigin           = 0x01Cu;
constexpr std::uint32_t  kPsVelocity         = 0x028u;
constexpr std::uint32_t  kPsGrenadeTimeLeft  = 0x034u;
constexpr std::uint32_t  kPsThrowbackTime    = 0x03Cu;
constexpr std::uint32_t  kPsDeltaAngles      = 0x060u;
constexpr std::uint32_t  kPsGround           = 0x06Cu;
constexpr std::uint32_t  kPsEFlags           = 0x0F8u;
constexpr std::uint32_t  kPsEventSeq         = 0x0FCu;
constexpr std::uint32_t  kPsEvents           = 0x100u;
constexpr std::uint32_t  kPsNumber           = 0x150u;
constexpr std::uint32_t  kPsViewAngles       = 0x158u;
constexpr std::uint32_t  kPsCursorHintEnt    = 0x1E8u;
constexpr std::uint32_t  kPsMoveScale        = 0x228u;
constexpr std::uint32_t  kPsWeapTimeR        = 0x240u;
constexpr std::uint32_t  kPsWeapDelayR       = 0x244u;
constexpr std::uint32_t  kPsWeapStateR       = 0x24Cu;
constexpr std::uint32_t  kPsWeapTimeL        = 0x25Cu;
constexpr std::uint32_t  kPsWeapStateL       = 0x268u;
constexpr std::uint32_t  kPsWeapFlags        = 0x374u;
constexpr std::uint32_t  kPsAdsFrac          = 0x378u;
constexpr std::uint32_t  kPsPerks0           = 0x4ECu;
constexpr std::uint32_t  kPsPerks1           = 0x4F0u;
constexpr std::uint32_t  kCmdOffset          = 0x333Cu;
constexpr std::uint32_t  kOldCmdOffset       = 0x3368u;

}  // namespace botnav::iw5
