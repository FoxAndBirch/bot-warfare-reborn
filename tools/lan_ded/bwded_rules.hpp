// Per-level match rules switcher for the LAN dedicated server when switching modes mid-session.
// Compiled into bwded.dll (on the LAN match's own server only) and bwded_shim_host.exe (its tests).
//
// A session starts through the lobby's recipe (dsr), and a subsequent level loaded without a recipe
// would otherwise keep the lobby's rules (e.g. Domination after Search and Destroy inheriting 1 life
// and score limit 1). At every level start before scripts run (on_game_init), rules follow the mode:
//   - the lobby's own mode: restores the lobby's saved rules from the first level;
//   - another mode: loads that mode's stock rules via the engine (0x6bab40 copies the full recipe,
//     classes included, so no lobby rule leaks across);
//   - a mode with no stock rules file: keeps the lobby's rules and logs why.
// The buffer is the one MatchRules_GetState (0x6b8f40) returns. Version and CRC-32 checksum are
// resealed just as the engine does after loading stock rules (0x6bbe60); 0x6bbee0 is never called
// because it also overwrites g_gametype. Verified against the IW5 binary on S&D -> Domination
// transitions (restores score limit 200 and unlimited lives instead of 1/1).
#pragma once

#include "bwded_shim_logic.hpp"

#include <cstring>

namespace bwded {

inline constexpr uintptr_t kFnRecipeLoadStock = 0x006BAB40;   // (buffer, mode): 1, or 0 and the buffer untouched
inline constexpr uintptr_t kFnDdlGetDef = 0x005B9D10;         // (name, bytes available) -> def, its size at +0x30
inline constexpr uintptr_t kFnDdlWriteVersion = 0x005B8840;   // (def, {buffer, bytes available})
inline constexpr uintptr_t kFnCrc32 = 0x00610180;             // (bytes, size, 0)

inline constexpr size_t kRecipeStateBytes = 0xC00;
inline constexpr size_t kRecipeChecksumAt = 0xC04;
inline constexpr size_t kRecipeBytes = 0xC08;                 // the state up to and with its checksum

// Checked in the server process at its first level start, before anything here is called.
inline constexpr std::array<CodeSiteExpect, 6> kRulesCodeSites = {{
    {kFnDvarGetVariantString, "Dvar_GetVariantString", {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8, 0x76, 0xfe}},
    {kFnMatchRulesGetState,   "MatchRules_GetState",   {0xa1, 0x44, 0x25, 0x06, 0x01, 0x53, 0x33, 0xdb}},
    {kFnRecipeLoadStock,      "Recipe_LoadStock",      {0x83, 0x3d, 0xb0, 0xbe, 0xc0, 0x06, 0x00, 0x56}},
    {kFnDdlGetDef,            "DDL_GetDef",            {0x56, 0x57, 0x8b, 0x7c, 0x24, 0x0c, 0x57, 0xe8}},
    {kFnDdlWriteVersion,      "DDL_WriteVersion",      {0x8b, 0x4c, 0x24, 0x04, 0x8b, 0x44, 0x24, 0x08}},
    {kFnCrc32,                "CRC32",                 {0x8b, 0x54, 0x24, 0x04, 0x8b, 0x4c, 0x24, 0x08}},
}};

// What 0x6b8f40() returns, as far as it is used here: [1] is what isusingmatchrulesdata reads.
struct RulesBlock {
    uint32_t made;
    uint32_t active;
    uint8_t* buffer;
};

struct RulesEngine {
    std::function<RulesBlock*()> block;
    std::function<bool(uint8_t* buffer, const char* mode)> load_stock;
    std::function<void(uint8_t* buffer)> seal;                // the version and the checksum
};

class LevelRules {
public:
    // At a level start, before its scripts run. Returns a line for the log, or "" for a restart of the same level.
    std::string on_level(const RulesEngine& engine, const std::string& mode, bool restart) {
        if (restart) return {};
        const std::string who = "rules for " + mode + ": ";
        if (!is_safe_gametype(mode)) return "rules: the level's mode could not be read; nothing changed";
        RulesBlock* block = engine.block();
        if (!block || !block->buffer || block->active == 0) return who + "no recipe is active; nothing changed";
        uint8_t* buffer = block->buffer;
        if (lobby_mode_.empty()) {
            lobby_mode_ = mode;
            lobby_.assign(buffer, buffer + kRecipeBytes);
            return who + "the lobby's own, saved at the first level";
        }
        if (mode == lobby_mode_) {
            std::memcpy(buffer, lobby_.data(), kRecipeBytes);
            return who + "the lobby's own, put back";
        }
        if (mode_has_stock_rules(mode) && engine.load_stock(buffer, mode.c_str())) {
            engine.seal(buffer);
            return who + "the mode's stock rules";
        }
        std::memcpy(buffer, lobby_.data(), kRecipeBytes);
        return who + (mode_has_stock_rules(mode) ? "ITS STOCK RULES DID NOT LOAD" : "it has no stock rules file") +
               "; the rules of the lobby's " + lobby_mode_ + " stay";
    }

private:
    std::string lobby_mode_;
    std::vector<uint8_t> lobby_;
};

}  // namespace bwded
