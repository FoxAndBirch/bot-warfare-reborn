#pragma once
// iw5_traits.hpp -- Compile-time GameTraits for Call of Duty: Modern Warfare 3 (Plutonium IW5).
//
// Zero Windows/Plutonium/SEH headers; safe to include from pure-math /EHsc TUs and offline hosts.
// Preserves exact IW5 ABI (kMaxClients=18, kEntityNumNone=2047, 44-byte usercmd_s, 44-byte trace_t).

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace botnav::hal {

enum class CanonicalOffhandState : std::uint8_t {
    kNone     = 0u,
    kInit     = 1u,
    kPrepare  = 2u,
    kHold     = 3u,
    kFire     = 4u,
    kDetonate = 5u,
    kEnd      = 6u,
};

struct Iw5Traits {
    static constexpr const char* kGameTag           = "iw5";
    static constexpr const char* kTickfixDllName    = "bottickfix.dll";
    static constexpr int         kMaxClients        = 18;
    static constexpr int         kMaxEntities       = 2048;
    static constexpr int         kEntityNumNone     = 2047;  // IW5 GENTITYNUM_BITS=11 (0x7FF)
    static constexpr std::size_t kTraceBytes        = 44u;
    static constexpr bool        kHasLiveGlass      = true;
    static constexpr bool        kHasAkimbo         = true;
    static constexpr bool        kHasPeekStub       = true;
    static constexpr float       kBoltJumpShotScale = 1.0f;

    struct Buttons {
        static constexpr std::uint32_t kAttack        = 0x00000001u;
        static constexpr std::uint32_t kSprint        = 0x00000002u;
        static constexpr std::uint32_t kMelee         = 0x00000004u;
        static constexpr std::uint32_t kActivate      = 0x00000008u;
        static constexpr std::uint32_t kReload        = 0x00000010u;
        static constexpr std::uint32_t kUseReload     = 0x00000020u;
        static constexpr std::uint32_t kProne         = 0x00000100u;
        static constexpr std::uint32_t kCrouch        = 0x00000200u;
        static constexpr std::uint32_t kJump          = 0x00000400u;
        static constexpr std::uint32_t kAds           = 0x00000800u;
        static constexpr std::uint32_t kHoldBreath    = 0x00002000u;
        static constexpr std::uint32_t kFrag          = 0x00004000u;
        static constexpr std::uint32_t kSmoke         = 0x00008000u;
        static constexpr std::uint32_t kDualLeft      = 0x00080000u;  // IW5 akimbo left / swapped fire
        static constexpr std::uint32_t kOffhandCancel = 0x00200000u;  // IW5 non-cook cancel in State 18
        static constexpr std::uint32_t kTankGas       = 0x00000000u;  // Unused on IW5
        static constexpr std::uint32_t kTankReverse   = 0x00000000u;
        static constexpr std::uint32_t kTankHandbrake = 0x00000000u;

        static constexpr std::uint32_t kInfantryMoveMask    = kSprint | kProne | kCrouch | kJump;
        static constexpr std::uint32_t kInfantryCombatMask  = kAttack | kMelee | kAds | kHoldBreath | kDualLeft;
        static constexpr std::uint32_t kInfantryOffhandMask = kFrag | kSmoke | kOffhandCancel;
    };

    struct PmFlags {
        static constexpr std::uint32_t kProne       = 0x00000001u;
        static constexpr std::uint32_t kCrouch      = 0x00000002u;
        static constexpr std::uint32_t kMantle      = 0x00000004u;
        static constexpr std::uint32_t kLadder      = 0x00000008u;
        static constexpr std::uint32_t kAdsWalk     = 0x00000040u;  // IW5 PMF_ADS_WALK (cleared by Stalker)
        static constexpr std::uint32_t kHardLanding = 0x00002000u;  // IW5 PMF_TIME_HARDLANDING
        static constexpr std::uint32_t kSprinting   = 0x00004000u;  // DB3 ps+0x0c & 0x4000
    };

    // Verified from iw5mp.exe (0x42ba50, 0x42cb90): weaponstate_t reload range 8..12.
    struct ReloadStates {
        static constexpr int kReloading      = 8;
        static constexpr int kReloadingInt   = 9;
        static constexpr int kReloadStart    = 10;
        static constexpr int kReloadStartInt = 11;
        static constexpr int kReloadEnd      = 12;
    };

    struct EarPerks {
        static constexpr std::uint32_t kDeadSilence = 0x20000000u;  // perks0 & 0x20000000 (specialty_quieter)
        static constexpr std::uint32_t kSitrepPro   = 0x00000080u;  // perks1 & 0x80 (specialty_selectivehearing)
        static constexpr std::uint32_t kAssassin    = 0x00000010u;  // perks1 & 0x10 (specialty_coldblooded)
    };

    struct OffhandMasks {
        static constexpr std::uint32_t kPsEFlagsBlock    = 0x00203800u;  // ps+0xf8 & 0x203800
        static constexpr std::uint32_t kPsWeapFlagsBlock = 0x00001080u;  // ps+0x374 & 0x1080
        static constexpr std::uint32_t kFlightTraceMask  = 0x02806091u;  // 0x512fa0 ent+0x18c
        static constexpr std::uint32_t kPerkQuickdrawPro = 0x00080000u;  // ps+0x4ec & 0x80000
    };

    // Typed per-field accessors for IW5 44-byte usercmd_s (zero raw bytes[0x...] indexing in shared core).
    struct UserCmd {
        static constexpr std::size_t kSize               = 44u;
        static constexpr std::size_t kOffServerTime      = 0x00u;
        static constexpr std::size_t kOffButtons         = 0x04u;
        static constexpr std::size_t kOffAngles          = 0x08u;
        static constexpr std::size_t kOffWeapon          = 0x14u;
        static constexpr std::size_t kOffOffhand         = 0x18u;
        static constexpr std::size_t kOffForwardMove     = 0x1Cu;
        static constexpr std::size_t kOffRightMove       = 0x1Du;
        static constexpr std::size_t kOffMeleeChargeEnt  = 0x20u;
        static constexpr std::size_t kOffMeleeChargeDist = 0x22u;

        static inline std::int32_t read_server_time(const unsigned char* cmd) noexcept {
            std::int32_t v = 0;
            std::memcpy(&v, cmd + kOffServerTime, sizeof(v));
            return v;
        }
        static inline void write_server_time(unsigned char* cmd, std::int32_t v) noexcept {
            std::memcpy(cmd + kOffServerTime, &v, sizeof(v));
        }
        static inline std::uint32_t read_buttons(const unsigned char* cmd) noexcept {
            std::uint32_t v = 0u;
            std::memcpy(&v, cmd + kOffButtons, sizeof(v));
            return v;
        }
        static inline void write_buttons(unsigned char* cmd, std::uint32_t v) noexcept {
            std::memcpy(cmd + kOffButtons, &v, sizeof(v));
        }
        static inline void read_angles(const unsigned char* cmd, std::int32_t out[3]) noexcept {
            std::memcpy(out, cmd + kOffAngles, 12u);
        }
        static inline void write_angles(unsigned char* cmd, std::int32_t pitch, std::int32_t yaw) noexcept {
            std::memcpy(cmd + kOffAngles, &pitch, 4u);
            std::memcpy(cmd + kOffAngles + 4u, &yaw, 4u);
        }
        static inline void read_move(const unsigned char* cmd, std::int8_t* fwd, std::int8_t* right) noexcept {
            if (fwd) *fwd = static_cast<std::int8_t>(cmd[kOffForwardMove]);
            if (right) *right = static_cast<std::int8_t>(cmd[kOffRightMove]);
        }
        static inline void write_move(unsigned char* cmd, std::int8_t fwd, std::int8_t right) noexcept {
            cmd[kOffForwardMove] = static_cast<unsigned char>(fwd);
            cmd[kOffRightMove] = static_cast<unsigned char>(right);
        }
        static inline void write_melee_charge(unsigned char* cmd, std::uint16_t ent,
                                              std::uint8_t dist, float /*yaw_deg*/ = 0.0f) noexcept {
            std::memcpy(cmd + kOffMeleeChargeEnt, &ent, sizeof(ent));
            cmd[kOffMeleeChargeDist] = dist;
        }
        static inline void clear_melee_charge(unsigned char* cmd) noexcept {
            const std::uint16_t none = static_cast<std::uint16_t>(kEntityNumNone);
            std::memcpy(cmd + kOffMeleeChargeEnt, &none, sizeof(none));
            cmd[kOffMeleeChargeDist] = 0u;
        }
    };

    static constexpr bool is_dead_or_spectator_pm(std::int32_t pm_type) noexcept {
        return pm_type >= 8;  // IW5: PM_DEAD / PM_SPECTATOR / PM_INTERMISSION
    }

    static constexpr bool is_last_stand_pm(std::int32_t pm_type) noexcept {
        return pm_type == 7;
    }

    static constexpr bool is_vehicle_linked_pm(std::int32_t pm_type) noexcept {
        return pm_type == 1 || pm_type == 9;
    }

    static constexpr bool is_fire_weapon_event(std::int32_t ev) noexcept {
        return ev >= 42 && ev <= 45;  // DB3 0x42ac40 EV_FIRE_WEAPON*
    }

    static constexpr CanonicalOffhandState map_offhand_state(std::int32_t raw_weap_state) noexcept {
        switch (raw_weap_state) {
            case 16: return CanonicalOffhandState::kInit;
            case 17: return CanonicalOffhandState::kPrepare;
            case 18: return CanonicalOffhandState::kHold;
            case 19: return CanonicalOffhandState::kFire;
            case 20: return CanonicalOffhandState::kDetonate;
            case 21: return CanonicalOffhandState::kEnd;
            default: return CanonicalOffhandState::kNone;
        }
    }
};

}  // namespace botnav::hal
