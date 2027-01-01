// Shared pure-C++ Lobby Chemistry + Spotlight Signature + Archetype Cast roller.
// Mirrors tools/plugin/botnav_brain.hpp (Lobby Chemistry Rev 2 §4.5 priors, no-repeat,
// 3-Tier Spotlight Cast, kMultsV2, TDM camper caps) and _bot_personality.gsc (20 archetypes,
// base weights, name leans/denies, max_alive caps, Unc exclusions, Actual Bot preset_id <= 2,
// and 1-to-1 femboy binding).
//
// Zero Windows headers; safe to compile in both bwded.dll / bwded_shim_host and botnav.dll.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace botlobby {

inline constexpr uint8_t kChemBalanced          = 0u;
inline constexpr uint8_t kChemTurfWarBlitz      = 1u;
inline constexpr uint8_t kChemTacticalCrossfire = 2u;
inline constexpr uint8_t kChemPowderKegRivalry  = 3u;
inline constexpr uint8_t kChemSiegeClash        = 4u;
inline constexpr uint8_t kChemCount             = 5u;

inline constexpr uint8_t kArchRusher        = 0u;
inline constexpr uint8_t kArchCamper        = 1u;
inline constexpr uint8_t kArchSniper        = 2u;
inline constexpr uint8_t kArchQuickscoper   = 3u;
inline constexpr uint8_t kArchDemolitionist = 4u;
inline constexpr uint8_t kArchRambo         = 5u;
inline constexpr uint8_t kArchSweat         = 6u;
inline constexpr uint8_t kArchActualBot     = 7u;
inline constexpr uint8_t kArchTeamPlayer    = 8u;
inline constexpr uint8_t kArchCoward        = 9u;
inline constexpr uint8_t kArchLoudmouth     = 10u;
inline constexpr uint8_t kArchStreamer      = 11u;
inline constexpr uint8_t kArchGremlin       = 12u;
inline constexpr uint8_t kArchRifleman      = 13u;
inline constexpr uint8_t kArchLurker        = 14u;
inline constexpr uint8_t kArchPointman      = 15u;
inline constexpr uint8_t kArchHeavy         = 16u;
inline constexpr uint8_t kArchMarksman      = 17u;
inline constexpr uint8_t kArchRat           = 18u;
inline constexpr uint8_t kArchFemboy        = 19u;
inline constexpr uint8_t kArchCount         = 20u;

inline constexpr uint8_t kTempoSlow         = 0u;
inline constexpr uint8_t kTempoNormal       = 1u;
inline constexpr uint8_t kTempoFast         = 2u;

inline constexpr uint8_t kPostureMobile     = 0u;
inline constexpr uint8_t kPostureBalanced   = 1u;
inline constexpr uint8_t kPostureEntrenched = 2u;

inline constexpr uint8_t kAsymMirrored      = 0u;
inline constexpr uint8_t kAsymSplitStyle    = 1u;

inline constexpr uint8_t kSpotlightStandard = 0u;
inline constexpr uint8_t kSpotlightModerate = 1u;
inline constexpr uint8_t kSpotlightHeavy    = 2u;

inline constexpr uint8_t kThemeNone         = 0u;
inline constexpr uint8_t kThemeSmgFlank     = 1u;
inline constexpr uint8_t kThemeSniperLane   = 2u;
inline constexpr uint8_t kThemeHeavyLock    = 3u;
inline constexpr uint8_t kThemeBreachStorm  = 4u;
inline constexpr uint8_t kThemeSweatySlayer = 5u;
inline constexpr uint8_t kThemeWildcard     = 6u;

inline constexpr uint8_t kHeatLockedIn      = 0u;
inline constexpr uint8_t kHeatNormal        = 1u;
inline constexpr uint8_t kHeatHeated        = 2u;

// Non-cameo wildcard archetypes eligible for Heavy Theme +1 max_alive lift (excludes Streamer/ActualBot/Femboy).
inline constexpr uint32_t kThemeLiftableWildcardMask =
    (1u << kArchQuickscoper) | (1u << kArchRambo) | (1u << kArchCoward) |
    (1u << kArchLoudmouth) | (1u << kArchGremlin) | (1u << kArchRat);

struct ArchetypeMeta {
    uint8_t id;
    const char* key;
    const char* title;
    int base_weight;
    int max_alive;
    bool is_hard_camper;
    bool is_unc_excluded;
    bool is_unc_battledad;
    bool is_cameo;
};

inline constexpr ArchetypeMeta kArchetypes[kArchCount] = {
    {kArchRusher,        "rusher",        "Rusher",       11, 0, false, false, false, false},
    {kArchCamper,        "camper",        "Camper",        9, 0, true,  false, true,  false},
    {kArchSniper,        "sniper",        "Sniper",        8, 0, true,  false, true,  false},
    {kArchQuickscoper,   "quickscoper",   "Quickscoper",   5, 1, false, true,  false, false},
    {kArchDemolitionist, "demolitionist", "Demolition",    8, 0, false, false, true,  false},
    {kArchRambo,         "rambo",         "Knife Rambo",   5, 1, false, true,  false, false},
    {kArchSweat,         "sweat",         "Sweat",         8, 0, false, true,  false, false},
    {kArchActualBot,     "bot",           "Actual Bot",    4, 1, false, true,  false, true},
    {kArchTeamPlayer,    "teamplayer",    "Team Player",   9, 0, false, false, true,  false},
    {kArchCoward,        "coward",        "Coward",        5, 1, true,  false, false, false},
    {kArchLoudmouth,     "loudmouth",     "Loudmouth",     5, 1, false, false, false, false},
    {kArchStreamer,      "streamer",      "Streamer",      4, 1, false, true,  false, true},
    {kArchGremlin,       "gremlin",       "Gremlin",       5, 1, false, true,  false, false},
    {kArchRifleman,      "rifleman",      "Rifleman",     15, 0, false, false, true,  false},
    {kArchLurker,        "lurker",        "Lurker",       11, 0, false, false, true,  false},
    {kArchPointman,      "pointman",      "Pointman",     11, 0, false, false, true,  false},
    {kArchHeavy,         "heavy",         "Heavy",         8, 0, false, false, true,  false},
    {kArchMarksman,      "marksman",      "Marksman",      8, 0, false, false, true,  false},
    {kArchRat,           "rat",           "Corner Rat",    5, 1, true,  false, true,  false},
    {kArchFemboy,        "femboy",        "Furry Femboy",  4, 1, false, true,  false, true},
};

inline bool ieq(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

inline std::string to_lower_ascii(std::string_view s) {
    std::string out(s.size(), '\0');
    for (size_t i = 0; i < s.size(); ++i) {
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
    }
    return out;
}

inline const char* lobby_chem_label(int chem_id) noexcept {
    switch (chem_id) {
        case kChemBalanced:          return "Balanced";
        case kChemTurfWarBlitz:      return "Turf War Blitz";
        case kChemTacticalCrossfire: return "Tactical Crossfire";
        case kChemPowderKegRivalry:  return "Powder-Keg Rivalry";
        case kChemSiegeClash:        return "Siege Clash";
        default:                     return "Balanced";
    }
}

inline int find_archetype_index(std::string_view key) noexcept {
    for (uint8_t i = 0; i < kArchCount; ++i) {
        if (ieq(key, kArchetypes[i].key)) return static_cast<int>(i);
    }
    return -1;
}

inline const char* archetype_title_from_key(std::string_view key) noexcept {
    const int idx = find_archetype_index(key);
    return (idx >= 0) ? kArchetypes[idx].title : "";
}

// Exact match to botnav_brain.hpp::detail::splitmix64 / rand01.
inline uint64_t splitmix64(uint64_t& s) noexcept {
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

inline float rand01(uint64_t& s) noexcept {
    return static_cast<float>(splitmix64(s) >> 40) * (1.0f / 16777216.0f);
}

struct ModeMapFlags {
    bool is_small_map   = false;
    bool is_ffa         = false;
    bool is_side_swap   = false;
    bool is_tactical    = false;
    bool is_respawn_obj = false;
    bool is_infect      = false;
    bool is_tdm         = false;
    bool is_kc          = false;
};

// Exact match to botnav_brain.hpp::on_map_init lines 1313-1328.
inline ModeMapFlags classify_mode_map(std::string_view mapname, std::string_view gametype) noexcept {
    ModeMapFlags f{};
    f.is_small_map = ieq(mapname, "mp_dome") || ieq(mapname, "mp_rust");
    f.is_ffa = ieq(gametype, "dm") || ieq(gametype, "oic") ||
               ieq(gametype, "gun") || ieq(gametype, "jugg");
    f.is_side_swap = ieq(gametype, "sd") || ieq(gametype, "dd") || ieq(gametype, "oneflag");
    f.is_tactical = ieq(gametype, "sd") || ieq(gametype, "sab") ||
                    ieq(gametype, "ctf") || ieq(gametype, "ctfpro") ||
                    ieq(gametype, "oneflag") || ieq(gametype, "dd");
    f.is_respawn_obj = ieq(gametype, "dom") || ieq(gametype, "koth") ||
                       ieq(gametype, "grnd") || ieq(gametype, "twar") ||
                       ieq(gametype, "tdef") || ieq(gametype, "gtnw");
    f.is_infect = ieq(gametype, "infect");
    f.is_tdm = ieq(gametype, "war") || ieq(gametype, "tdm");
    f.is_kc = ieq(gametype, "conf");
    return f;
}

// Exact match to botnav_brain.hpp::roll_auto_chemistry_from_state (lines 9188-9248).
inline uint8_t roll_auto_chemistry(uint64_t& rstate, const ModeMapFlags& f,
                                   int prev_auto_chem, bool unc_lobby) noexcept {
    float w[kChemCount] = {0.40f, 0.15f, 0.15f, 0.15f, 0.15f};
    if (unc_lobby) {
        w[0] = 0.0f; w[1] = 0.0f; w[2] = 1.0f; w[3] = 0.0f; w[4] = 0.0f;
        if (f.is_ffa || f.is_infect || f.is_kc) {
            w[2] = 1.00f; w[4] = 0.00f;
        } else if (f.is_tdm) {
            w[2] = 0.85f; w[4] = 0.15f;
        } else {
            w[2] = 0.70f; w[4] = 0.30f;
        }
    } else if (f.is_ffa) {
        w[0] = 0.30f; w[1] = 0.25f; w[2] = 0.15f; w[3] = 0.30f; w[4] = 0.00f;
    } else if (f.is_infect) {
        w[0] = 0.40f; w[1] = 0.30f; w[2] = 0.15f; w[3] = 0.15f; w[4] = 0.00f;
    } else if (f.is_tactical) {
        w[0] = 0.25f; w[1] = 0.20f; w[2] = 0.25f; w[3] = 0.05f; w[4] = 0.25f;
    } else if (f.is_small_map || f.is_kc) {
        w[0] = 0.25f; w[1] = 0.25f; w[2] = 0.10f; w[3] = 0.25f; w[4] = 0.15f;
    } else if (f.is_respawn_obj) {
        w[0] = 0.20f; w[1] = 0.20f; w[2] = 0.20f; w[3] = 0.20f; w[4] = 0.20f;
    } else if (f.is_tdm) {
        w[0] = 0.25f; w[1] = 0.20f; w[2] = 0.20f; w[3] = 0.20f; w[4] = 0.15f;
    }

    if (prev_auto_chem >= 0 && prev_auto_chem < static_cast<int>(kChemCount)) {
        int eligible = 0;
        for (int ci = 0; ci < static_cast<int>(kChemCount); ++ci) {
            if (w[ci] > 0.0f) ++eligible;
        }
        if (eligible >= 3) {
            w[prev_auto_chem] = 0.0f;
        } else if (eligible == 2 && w[prev_auto_chem] < 0.50f) {
            w[prev_auto_chem] = 0.0f;
        }
    }

    float sum = 0.0f;
    for (int ci = 0; ci < static_cast<int>(kChemCount); ++ci) sum += w[ci];
    if (sum <= 0.0f) return kChemBalanced;
    const float chem_roll = rand01(rstate) * sum;
    float acc = 0.0f;
    for (int ci = 0; ci < static_cast<int>(kChemCount); ++ci) {
        if (w[ci] <= 0.0f) continue;
        acc += w[ci];
        if (chem_roll < acc) return static_cast<uint8_t>(ci);
    }
    for (int ci = static_cast<int>(kChemCount) - 1; ci >= 0; --ci) {
        if (w[ci] > 0.0f) return static_cast<uint8_t>(ci);
    }
    return kChemBalanced;
}

struct LobbySignature {
    uint8_t  tempo             = kTempoNormal;
    uint8_t  posture           = kPostureBalanced;
    uint8_t  team_asym         = kAsymMirrored;
    uint8_t  split_aggro_team  = 0u;
    uint8_t  spotlight_tier    = kSpotlightStandard;
    uint8_t  theme_id          = kThemeNone;
    uint8_t  social_heat       = kHeatNormal;
    uint32_t spotlight_mask    = 0u;
    float    spotlight_mult    = 1.0f;
    uint32_t theme_lifted_mask = 0u;
};

inline uint32_t theme_archetype_mask(uint8_t theme, bool unc_lobby) noexcept {
    switch (theme) {
        case kThemeSmgFlank:
            return (1u << kArchRusher) | (1u << kArchLurker) | (1u << kArchPointman);
        case kThemeSniperLane:
            return (1u << kArchSniper) | (1u << kArchMarksman) |
                   (unc_lobby ? (1u << kArchHeavy) : (1u << kArchQuickscoper));
        case kThemeHeavyLock:
            return (1u << kArchHeavy) | (1u << kArchCamper) | (1u << kArchTeamPlayer);
        case kThemeBreachStorm:
            return (1u << kArchDemolitionist) | (1u << kArchPointman) |
                   (unc_lobby ? (1u << kArchHeavy) : (1u << kArchRambo));
        case kThemeSweatySlayer:
            return (1u << kArchSweat) | (1u << kArchRusher) | (1u << kArchLurker);
        case kThemeWildcard:
            return (1u << kArchLoudmouth) | (1u << kArchGremlin) | (1u << kArchRat) |
                   (1u << kArchQuickscoper);
        default:
            return 0u;
    }
}

// Exact bit-for-bit match to botnav_brain.hpp::roll_lobby_signature() (lines 9535-9635).
inline LobbySignature roll_lobby_signature(uint64_t match_seed, uint8_t chem_id,
                                           const ModeMapFlags& f, bool unc_lobby) noexcept {
    LobbySignature sig{};
    const uint64_t eff_seed = (match_seed != 0ull) ? match_seed : 0x51A6E500D15EA5Eull;
    uint64_t rng = eff_seed ^ 0x517CC1B727220A95ull ^
                   (static_cast<uint64_t>(chem_id) * 0x9E3779B97F4A7C15ull);
    if (rng == 0ull) rng = 0xD1B54A32D192ED03ull;
    auto next_u32 = [&]() noexcept -> uint32_t {
        rng ^= rng >> 12;
        rng ^= rng << 25;
        rng ^= rng >> 27;
        return static_cast<uint32_t>((rng * 0x2545F4914F6CDD1Dull) >> 32);
    };

    const uint32_t rt = next_u32() % 100u;
    sig.tempo = (rt < 33u) ? kTempoSlow : ((rt < 67u) ? kTempoNormal : kTempoFast);

    const uint32_t rp = next_u32() % 100u;
    sig.posture = (rp < 33u) ? kPostureMobile : ((rp < 67u) ? kPostureBalanced : kPostureEntrenched);

    const uint32_t ra = next_u32();
    if (f.is_ffa || f.is_infect || chem_id == kChemSiegeClash) {
        sig.team_asym = kAsymMirrored;
        sig.split_aggro_team = 0u;
    } else {
        sig.team_asym = ((ra & 1u) != 0u) ? kAsymSplitStyle : kAsymMirrored;
        sig.split_aggro_team = static_cast<uint8_t>((ra >> 1) & 1u);
    }

    const uint32_t rs = next_u32() % 100u;
    if (rs < 45u) {
        sig.spotlight_tier = kSpotlightStandard;
        sig.theme_id = kThemeNone;
        sig.spotlight_mask = 0u;
        sig.spotlight_mult = 1.0f;
        sig.theme_lifted_mask = 0u;
    } else {
        uint8_t pool[5]{};
        uint32_t pn = 0u;
        switch (chem_id) {
            case kChemBalanced:
                pool[pn++] = kThemeSmgFlank;
                pool[pn++] = kThemeSniperLane;
                pool[pn++] = kThemeHeavyLock;
                pool[pn++] = kThemeBreachStorm;
                if (!unc_lobby) pool[pn++] = kThemeSweatySlayer;
                break;
            case kChemTurfWarBlitz:
                pool[pn++] = kThemeSmgFlank;
                pool[pn++] = kThemeBreachStorm;
                if (!unc_lobby) pool[pn++] = kThemeSweatySlayer;
                break;
            case kChemTacticalCrossfire:
            case kChemSiegeClash:
                pool[pn++] = kThemeSniperLane;
                pool[pn++] = kThemeHeavyLock;
                break;
            case kChemPowderKegRivalry:
                pool[pn++] = kThemeBreachStorm;
                if (unc_lobby) {
                    pool[pn++] = kThemeHeavyLock;
                } else {
                    pool[pn++] = kThemeSweatySlayer;
                    pool[pn++] = kThemeWildcard;
                }
                break;
            default:
                pool[pn++] = kThemeSmgFlank;
                break;
        }
        const uint8_t chosen = pool[next_u32() % pn];
        const uint32_t full_mask = theme_archetype_mask(chosen, unc_lobby);
        sig.theme_id = chosen;
        if (rs < 80u) {
            sig.spotlight_tier = kSpotlightModerate;
            sig.spotlight_mult = 2.2f;
            sig.theme_lifted_mask = 0u;
            uint8_t bits[kArchCount]{};
            uint32_t bn = 0u;
            for (uint8_t bi = 0u; bi < kArchCount; ++bi) {
                if ((full_mask & (1u << bi)) != 0u) bits[bn++] = bi;
            }
            if (bn > 0u) {
                const uint32_t first = next_u32() % bn;
                uint32_t sm = (1u << bits[first]);
                if (bn >= 2u && ((next_u32() & 1u) != 0u)) {
                    const uint32_t second = (first + 1u + (next_u32() % (bn - 1u))) % bn;
                    sm |= (1u << bits[second]);
                }
                sig.spotlight_mask = sm;
            }
        } else {
            sig.spotlight_tier = kSpotlightHeavy;
            sig.spotlight_mask = full_mask;
            sig.spotlight_mult = 3.5f + 0.5f * (static_cast<float>(next_u32() & 0xFFFFu) / 65535.0f);
            sig.theme_lifted_mask = full_mask & kThemeLiftableWildcardMask;
        }
    }

    const uint32_t rh = next_u32() % 100u;
    sig.social_heat = (rh < 33u) ? kHeatLockedIn : ((rh < 67u) ? kHeatNormal : kHeatHeated);
    return sig;
}

// Exact match to botnav_brain.hpp::chemistry_weight_mult (lines 4104-4172).
// team_ctx: 0 (axis), 1 (allies), or -1 (unassigned / lobby average).
inline float chemistry_weight_mult(uint8_t arch_idx, uint8_t chem_id, const LobbySignature& sig,
                                   const ModeMapFlags& f, int team_ctx = -1,
                                   uint8_t siege_blitz_ctx = 0u) noexcept {
    if (arch_idx >= kArchCount) return 1.0f;
    static constexpr float kMultsV2[kArchCount][6] = {
        { 1.0f, 2.50f, 0.55f, 1.70f, 2.60f, 0.30f }, //  0 RUSHER
        { 1.0f, 0.25f, 2.20f, 0.45f, 0.20f, 2.60f }, //  1 CAMPER
        { 1.0f, 0.30f, 2.20f, 0.45f, 0.25f, 2.50f }, //  2 SNIPER
        { 1.0f, 0.80f, 0.15f, 3.00f, 0.45f, 0.40f }, //  3 QUICKSCOPER
        { 1.0f, 2.30f, 1.00f, 1.35f, 2.40f, 0.70f }, //  4 DEMOLITIONIST
        { 1.0f, 1.70f, 0.15f, 3.00f, 1.30f, 0.25f }, //  5 RAMBO
        { 1.0f, 2.40f, 0.55f, 2.00f, 2.20f, 0.45f }, //  6 SWEAT
        { 1.0f, 0.40f, 0.15f, 2.80f, 0.30f, 0.30f }, //  7 ACTUAL_BOT
        { 1.0f, 0.90f, 2.20f, 0.50f, 0.95f, 2.10f }, //  8 TEAMPLAYER
        { 1.0f, 0.30f, 0.20f, 2.80f, 0.25f, 0.65f }, //  9 COWARD
        { 1.0f, 0.90f, 0.15f, 3.10f, 0.50f, 0.45f }, // 10 LOUDMOUTH
        { 1.0f, 0.90f, 0.15f, 2.80f, 0.45f, 0.40f }, // 11 STREAMER
        { 1.0f, 0.95f, 0.15f, 3.20f, 0.50f, 0.40f }, // 12 GREMLIN
        { 1.0f, 0.95f, 2.20f, 0.55f, 1.15f, 1.60f }, // 13 RIFLEMAN
        { 1.0f, 2.20f, 1.50f, 0.85f, 2.30f, 0.50f }, // 14 LURKER
        { 1.0f, 2.40f, 1.60f, 0.65f, 2.50f, 0.65f }, // 15 POINTMAN
        { 1.0f, 0.45f, 2.30f, 0.50f, 0.35f, 2.70f }, // 16 HEAVY
        { 1.0f, 0.40f, 2.30f, 0.45f, 0.35f, 2.50f }, // 17 MARKSMAN
        { 1.0f, 0.50f, 0.65f, 2.80f, 0.30f, 1.90f }, // 18 RAT
        { 1.0f, 1.40f, 0.15f, 2.80f, 1.15f, 0.30f }, // 19 FEMBOY
    };

    float mult = 1.0f;
    if (chem_id == kChemSiegeClash) {
        if (team_ctx == 0 || team_ctx == 1) {
            mult = (static_cast<uint8_t>(team_ctx) == siege_blitz_ctx)
                   ? kMultsV2[arch_idx][4]
                   : kMultsV2[arch_idx][5];
        } else {
            mult = 0.5f * (kMultsV2[arch_idx][4] + kMultsV2[arch_idx][5]);
        }
        if (f.is_side_swap) {
            mult = 0.65f * mult + 0.35f * 1.0f;
        }
    } else {
        const uint8_t col = (chem_id < 4u) ? chem_id : 0u;
        mult = kMultsV2[arch_idx][col];
    }

    if (sig.team_asym == kAsymSplitStyle && chem_id != kChemSiegeClash &&
        (team_ctx == 0 || team_ctx == 1)) {
        const bool is_aggro_side = (static_cast<uint8_t>(team_ctx) == sig.split_aggro_team);
        const bool is_aggro_arch =
            (arch_idx == kArchRusher || arch_idx == kArchPointman || arch_idx == kArchLurker ||
             arch_idx == kArchSweat || arch_idx == kArchDemolitionist);
        const bool is_anchor_arch =
            (arch_idx == kArchCamper || arch_idx == kArchSniper || arch_idx == kArchHeavy ||
             arch_idx == kArchMarksman || arch_idx == kArchTeamPlayer || arch_idx == kArchRifleman);
        if (is_aggro_side) {
            if (is_aggro_arch) mult *= 1.18f;
            else if (is_anchor_arch) mult *= 0.88f;
        } else {
            if (is_anchor_arch) mult *= 1.18f;
            else if (is_aggro_arch) mult *= 0.88f;
        }
    }

    if ((sig.spotlight_mask & (1u << arch_idx)) != 0u && sig.spotlight_mult > 1.01f) {
        mult *= sig.spotlight_mult;
    }
    return mult;
}

// Per-team TDM hard-camper cap matching botnav_brain.hpp:9267..9750.
inline int tdm_camper_cap_for_team(uint8_t chem_id, const LobbySignature& sig,
                                   const ModeMapFlags& f, int team_ctx,
                                   uint8_t siege_blitz_ctx) noexcept {
    int cap = 2;
    if (chem_id == kChemSiegeClash) {
        cap = (static_cast<uint8_t>(team_ctx) == siege_blitz_ctx) ? 1 : 3;
    } else if (chem_id == kChemTurfWarBlitz) {
        cap = 1;
    } else if (chem_id == kChemTacticalCrossfire) {
        cap = 3;
    } else {
        cap = 2;
    }
    if (sig.spotlight_tier == kSpotlightHeavy && sig.theme_id == kThemeSniperLane && !f.is_small_map) {
        if (cap < 3) ++cap;
    }
    if (f.is_small_map && cap > 2) cap = 2;
    return cap;
}

inline int tier_preset_id(std::string_view tier) noexcept {
    if (ieq(tier, "rookie") || ieq(tier, "easiest")) return 0;
    if (ieq(tier, "casual") || ieq(tier, "easy") || ieq(tier, "1")) return 1;
    if (ieq(tier, "regular") || ieq(tier, "medium") || ieq(tier, "2")) return 2;
    if (ieq(tier, "veteran") || ieq(tier, "hard") || ieq(tier, "3")) return 3;
    if (ieq(tier, "elite")) return 4;
    if (ieq(tier, "legend") || ieq(tier, "hardest")) return 5;
    if (ieq(tier, "unc")) return 6;
    if (ieq(tier, "unfair") || ieq(tier, "4")) return 7;
    if (ieq(tier, "aim_only")) return 8;
    return 2;
}

// Boundary-aware femboy match matching bwded_botnames.hpp::is_femboy_name / _bot_personality.gsc.
inline bool is_ascii_alpha_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

inline bool match_short_femboy_token(std::string_view low, std::string_view frag) noexcept {
    const size_t flen = frag.size();
    size_t pos = 0;
    while ((pos = low.find(frag, pos)) != std::string_view::npos) {
        const bool left_ok = (pos == 0) || !is_ascii_alpha_char(low[pos - 1]);
        if (left_ok) {
            if (frag == "nya") return true;
            const size_t end = pos + flen;
            const bool right_end = (end >= low.size()) || !is_ascii_alpha_char(low[end]);
            if (right_end) return true;
            const std::string_view tail = low.substr(end);
            if (tail.rfind("boy", 0) == 0 || tail.rfind("girl", 0) == 0) return true;
            if (frag == "cat" && (tail[0] == 's' || tail[0] == 'z') &&
                (tail.size() == 1 || !is_ascii_alpha_char(tail[1]))) {
                return true;
            }
            if (frag == "fox") {
                if (tail[0] == 'y' && (tail.size() == 1 || !is_ascii_alpha_char(tail[1]))) return true;
                if ((tail.rfind("ie", 0) == 0 || tail.rfind("es", 0) == 0) &&
                    (tail.size() == 2 || !is_ascii_alpha_char(tail[2]))) {
                    return true;
                }
            }
        }
        pos += 1;
    }
    return false;
}

inline bool is_femboy_raw_name(std::string_view raw_name) {
    const std::string low = to_lower_ascii(raw_name);
    if (low.find("uwu") != std::string::npos ||
        low.find("owo") != std::string::npos ||
        low.find("_boy") != std::string::npos ||
        low.find("nasenbluten") != std::string::npos) {
        return true;
    }
    return match_short_femboy_token(low, "fox") ||
           match_short_femboy_token(low, "cat") ||
           match_short_femboy_token(low, "nya");
}

// Mirrors _bot_personality.gsc::build_name_leans() + bot_name_multi_table() on pre-strip raw name.
inline std::array<double, kArchCount> compute_name_lean_mults(std::string_view raw_name, bool enabled) {
    std::array<double, kArchCount> mult;
    mult.fill(1.0);
    if (!enabled || raw_name.empty()) return mult;

    const std::string low = to_lower_ascii(raw_name);
    auto has_frag = [&](std::string_view frag) -> bool {
        if (frag == "fox" || frag == "cat" || frag == "nya") {
            return match_short_femboy_token(low, frag);
        }
        return low.find(frag) != std::string::npos;
    };
    auto apply_lean = [&](const char* frag, std::initializer_list<uint8_t> ids, double factor) {
        if (!has_frag(frag)) return;
        for (uint8_t id : ids) {
            if (mult[id] > 0.0) mult[id] *= factor;
        }
    };
    auto apply_deny = [&](const char* frag, std::initializer_list<uint8_t> ids) {
        if (!has_frag(frag)) return;
        for (uint8_t id : ids) mult[id] = 0.0;
    };

    apply_lean("ttv",         {kArchStreamer, kArchLoudmouth}, 20.0);
    apply_lean("twitch",      {kArchStreamer, kArchLoudmouth}, 20.0);
    apply_lean("yt_",         {kArchStreamer, kArchLoudmouth}, 14.0);
    apply_lean("_live",       {kArchStreamer}, 12.0);
    apply_lean("kick.",       {kArchStreamer}, 12.0);
    apply_lean("snip",        {kArchSniper, kArchQuickscoper}, 8.0);
    apply_lean("sn1p",        {kArchQuickscoper, kArchSniper}, 8.0);
    apply_lean("scope",       {kArchQuickscoper, kArchSniper}, 8.0);
    apply_lean("quick",       {kArchQuickscoper}, 8.0);
    apply_lean("360",         {kArchQuickscoper}, 10.0);
    apply_lean("clips",       {kArchQuickscoper, kArchStreamer}, 6.0);
    apply_lean("xx",          {kArchSweat, kArchQuickscoper, kArchLoudmouth}, 4.0);
    apply_lean("420",         {kArchSweat, kArchLoudmouth, kArchGremlin}, 3.0);
    apply_lean("1337",        {kArchSweat, kArchGremlin}, 4.0);
    apply_lean("leet",        {kArchSweat, kArchGremlin}, 4.0);
    apply_lean("sweat",       {kArchSweat}, 10.0);
    apply_lean("tryhard",     {kArchSweat}, 10.0);
    apply_lean("_pro",        {kArchSweat}, 7.0);
    apply_lean("pro_",        {kArchSweat}, 7.0);
    apply_lean("goat",        {kArchSweat, kArchLoudmouth}, 5.0);
    apply_lean("beast",       {kArchSweat, kArchRusher}, 5.0);
    apply_lean("camp",        {kArchCamper, kArchCoward}, 9.0);
    apply_lean("afk",         {kArchCamper, kArchActualBot}, 9.0);
    apply_lean("zzz",         {kArchCamper, kArchCoward}, 7.0);
    apply_lean("chill",       {kArchCamper, kArchTeamPlayer}, 5.0);
    apply_lean("cozy",        {kArchCamper, kArchCoward}, 6.0);
    apply_lean("rush",        {kArchRusher, kArchRambo}, 8.0);
    apply_lean("blitz",       {kArchRusher}, 8.0);
    apply_lean("yolo",        {kArchRusher, kArchRambo, kArchGremlin}, 6.0);
    apply_lean("send",        {kArchRusher}, 5.0);
    apply_lean("knife",       {kArchRambo}, 14.0);
    apply_lean("stab",        {kArchRambo}, 14.0);
    apply_lean("shank",       {kArchRambo}, 14.0);
    apply_lean("blade",       {kArchRambo}, 10.0);
    apply_lean("melee",       {kArchRambo}, 10.0);
    apply_lean("boom",        {kArchDemolitionist}, 10.0);
    apply_lean("nade",        {kArchDemolitionist}, 12.0);
    apply_lean("_c4",         {kArchDemolitionist}, 12.0);
    apply_lean("demo",        {kArchDemolitionist}, 10.0);
    apply_lean("bomb",        {kArchDemolitionist}, 10.0);
    apply_lean("frag",        {kArchDemolitionist}, 8.0);
    apply_lean("noob",        {kArchActualBot}, 9.0);
    apply_lean("npc",         {kArchActualBot}, 12.0);
    apply_lean("lag",         {kArchActualBot}, 7.0);
    apply_lean("potato",      {kArchActualBot, kArchGremlin}, 8.0);
    apply_lean("clan",        {kArchTeamPlayer}, 6.0);
    apply_lean("team",        {kArchTeamPlayer}, 8.0);
    apply_lean("squad",       {kArchTeamPlayer}, 8.0);
    apply_lean("unit",        {kArchTeamPlayer}, 6.0);
    apply_lean("medic",       {kArchTeamPlayer, kArchCoward}, 7.0);
    apply_lean("loud",        {kArchLoudmouth}, 10.0);
    apply_lean("mic",         {kArchLoudmouth}, 8.0);
    apply_lean("rage",        {kArchLoudmouth}, 8.0);
    apply_lean("toxic",       {kArchLoudmouth}, 10.0);
    apply_lean("spam",        {kArchLoudmouth, kArchDemolitionist}, 6.0);
    apply_lean("gremlin",     {kArchGremlin}, 14.0);
    apply_lean("goblin",      {kArchGremlin}, 14.0);
    apply_lean("chaos",       {kArchGremlin}, 10.0);
    apply_lean("uwu",         {kArchFemboy, kArchGremlin}, 8.0);
    apply_lean("owo",         {kArchFemboy, kArchGremlin}, 8.0);
    apply_lean("nya",         {kArchFemboy}, 10.0);
    apply_lean("fox",         {kArchFemboy}, 8.0);
    apply_lean("cat",         {kArchFemboy}, 8.0);
    apply_lean("_boy",        {kArchFemboy}, 8.0);
    apply_lean("nasenbluten", {kArchFemboy}, 20.0);
    apply_lean("rifle",       {kArchRifleman}, 8.0);
    apply_lean("lurk",        {kArchLurker}, 10.0);
    apply_lean("ghost",       {kArchLurker}, 8.0);
    apply_lean("silent",      {kArchLurker}, 8.0);
    apply_lean("point",       {kArchPointman}, 8.0);
    apply_lean("breach",      {kArchPointman}, 10.0);
    apply_lean("heavy",       {kArchHeavy}, 10.0);
    apply_lean("tank",        {kArchHeavy}, 8.0);
    apply_lean("marksman",    {kArchMarksman}, 10.0);
    apply_lean("dmr",         {kArchMarksman}, 10.0);
    apply_lean("rat",         {kArchRat}, 10.0);

    apply_deny("snip",    {kArchRusher, kArchRambo});
    apply_deny("sn1p",    {kArchRusher, kArchRambo});
    apply_deny("scope",   {kArchRusher, kArchRambo});
    apply_deny("camp",    {kArchRusher, kArchRambo, kArchQuickscoper});
    apply_deny("afk",     {kArchSweat, kArchQuickscoper});
    apply_deny("rush",    {kArchCamper, kArchSniper});
    apply_deny("yolo",    {kArchCamper, kArchSniper});
    apply_deny("knife",   {kArchSniper, kArchCamper});
    apply_deny("npc",     {kArchSweat, kArchQuickscoper, kArchStreamer});
    apply_deny("tryhard", {kArchActualBot, kArchCoward});
    apply_deny("ttv",     {kArchActualBot});
    if (has_frag("nasenbluten")) {
        for (uint8_t i = 0; i < kArchCount; ++i) {
            if (i != kArchFemboy) mult[i] = 0.0;
        }
    }
    return mult;
}

struct CastBotInput {
    std::string raw_name;  // Pre-strip full handle (preserves "[UwU] pawbs", "[TTV] kuro")
    std::string tier;      // Canonical lowercase difficulty tier ("rookie".."unc", "unfair", "aim_only")
};

struct LobbyCastConfig {
    uint32_t lobby_seed = 0;           // Non-zero 32-bit Match-1 seed passed via bw_lobby_seed
    int chem_override = -1;            // -1 = Auto, 0..4 = Locked
    int prev_auto_chem = -1;           // Previous lobby Auto chemistry (no-repeat on SHUFFLE)
    std::string mapname = "mp_dome";
    std::string gametype = "war";
    int personality_mode = 1;          // 0=Off, 1=Random per bot, 2=Forced
    std::string personality_force = "rusher";
    bool personality_names = true;
    int streamer_pct = 50;             // bots_personality_streamer (0..100)
    int actualbot_pct = 50;            // bots_personality_actualbot (0..100)
    int femboy_pct = 10;               // bots_personality_femboy (0..100; <0 -> 10)
    bool unc_lobby = false;            // matches botnav_brain_glue.inl::read_unc_lobby() (bots_skill == "unc")
};

struct LobbyCastResult {
    uint32_t lobby_seed = 0;
    uint8_t chem_id = kChemBalanced;
    bool chem_is_auto = true;
    uint8_t siege_blitz_ctx = 0u;
    LobbySignature sig{};
    std::vector<std::string> arch_keys;    // Per-bot canonical id ("" when personality_mode == 0)
    std::vector<std::string> arch_titles;  // Per-bot display title ("" when personality_mode == 0)
};

inline LobbyCastResult roll_lobby_cast(const LobbyCastConfig& cfg,
                                       const std::vector<CastBotInput>& bots) {
    LobbyCastResult out;
    out.lobby_seed = (cfg.lobby_seed != 0u) ? cfg.lobby_seed : 0x51A6E501u;
    const uint64_t match_seed = static_cast<uint64_t>(out.lobby_seed);
    const ModeMapFlags f = classify_mode_map(cfg.mapname, cfg.gametype);

    const bool unc_lobby = cfg.unc_lobby;

    uint64_t chem_rng = match_seed;
    if (cfg.chem_override >= 0 && cfg.chem_override < static_cast<int>(kChemCount)) {
        out.chem_is_auto = false;
        out.chem_id = static_cast<uint8_t>(cfg.chem_override);
    } else {
        out.chem_is_auto = true;
        out.chem_id = roll_auto_chemistry(chem_rng, f, cfg.prev_auto_chem, unc_lobby);
    }
    out.siege_blitz_ctx = (rand01(chem_rng) < 0.5f) ? 0u : 1u;
    out.sig = roll_lobby_signature(match_seed, out.chem_id, f, unc_lobby);

    const size_t n = bots.size();
    out.arch_keys.resize(n);
    out.arch_titles.resize(n);
    if (n == 0) return out;

    if (cfg.personality_mode == 0) {
        return out;
    }

    if (cfg.personality_mode == 2) {
        const int forced_idx = find_archetype_index(cfg.personality_force);
        const uint8_t idx = (forced_idx >= 0) ? static_cast<uint8_t>(forced_idx) : kArchRusher;
        for (size_t i = 0; i < n; ++i) {
            out.arch_keys[i] = kArchetypes[idx].key;
            out.arch_titles[i] = kArchetypes[idx].title;
        }
        return out;
    }

    // Mode 1: Chemistry + Spotlight + Name-Lean weighted cast roll.
    uint64_t cast_rng = match_seed ^ 0xCA57B07512345678ull ^
                        (static_cast<uint64_t>(out.chem_id) * 0x9E3779B97F4A7C15ull);
    auto next_u32 = [&]() noexcept -> uint32_t {
        return static_cast<uint32_t>(splitmix64(cast_rng) >> 32);
    };

    const int spct = std::clamp(cfg.streamer_pct, 0, 100);
    const int apct = std::clamp(cfg.actualbot_pct, 0, 100);
    const int fpct = (cfg.femboy_pct < 0) ? 10 : std::clamp(cfg.femboy_pct, 0, 100);
    const bool streamer_allowed = (spct > 0) && (static_cast<int>(next_u32() % 100u) < spct);
    const bool actualbot_allowed = (apct > 0) && (static_cast<int>(next_u32() % 100u) < apct);

    // TDM global hard-camper cap: sum of both teams' per-team caps (teams aren't split in lobby).
    const bool tdm_cap_active = ieq(cfg.gametype, "war");
    const int tdm_global_cap = tdm_cap_active
        ? (tdm_camper_cap_for_team(out.chem_id, out.sig, f, 0, out.siege_blitz_ctx) +
           tdm_camper_cap_for_team(out.chem_id, out.sig, f, 1, out.siege_blitz_ctx))
        : 999;

    std::array<int, kArchCount> counts{};
    int hard_campers = 0;

    for (size_t i = 0; i < n; ++i) {
        const auto& b = bots[i];
        const bool is_unc_bot = ieq(b.tier, "unc");
        const int preset_id = tier_preset_id(b.tier);
        const bool fem_name = is_femboy_raw_name(b.raw_name);

        // Strict 1-to-1 femboy lock (matches _bot_personality.gsc::pick_personality_id).
        if (!is_unc_bot && fem_name && fpct > 0) {
            out.arch_keys[i] = kArchetypes[kArchFemboy].key;
            out.arch_titles[i] = kArchetypes[kArchFemboy].title;
            ++counts[kArchFemboy];
            continue;
        }

        const auto name_mult = compute_name_lean_mults(b.raw_name, cfg.personality_names);
        // Alternate conceptual team slot so Siege Clash / Split Style lobbies preview both sides.
        const int team_ctx = f.is_ffa ? -1 : static_cast<int>(i & 1u);

        std::array<int, kArchCount> weights{};
        int total = 0;
        for (uint8_t a = 0; a < kArchCount; ++a) {
            const auto& meta = kArchetypes[a];
            if (is_unc_bot && meta.is_unc_excluded) continue;
            if (a == kArchFemboy) continue;  // femboy only via 1-to-1 femboy name lock above
            if (a == kArchStreamer && !streamer_allowed) continue;
            if (a == kArchActualBot && (!actualbot_allowed || preset_id > 2)) continue;
            if (tdm_cap_active && meta.is_hard_camper && hard_campers >= tdm_global_cap) continue;

            if (meta.max_alive > 0) {
                int cap = meta.max_alive;
                if (cap == 1 && !meta.is_cameo) {
                    if (out.chem_id == kChemPowderKegRivalry ||
                        ((out.sig.theme_lifted_mask & (1u << a)) != 0u)) {
                        cap = 2;
                    }
                }
                if (counts[a] >= cap) continue;
            }

            int w = meta.base_weight;
            if (cfg.personality_names) {
                w = static_cast<int>(static_cast<double>(w) * name_mult[a]);
            }
            const float cm = chemistry_weight_mult(a, out.chem_id, out.sig, f, team_ctx, out.siege_blitz_ctx);
            if (cm > 0.0f) {
                w = static_cast<int>(std::floor(static_cast<double>(w) * static_cast<double>(cm) + 0.5));
            }
            if (is_unc_bot && meta.is_unc_battledad) {
                w *= 4;
            }
            if (w < 0) w = 0;
            weights[a] = w;
            total += w;
        }

        uint8_t picked = kArchRusher;
        if (total > 0) {
            int roll = static_cast<int>(next_u32() % static_cast<uint32_t>(total));
            for (uint8_t a = 0; a < kArchCount; ++a) {
                if (weights[a] <= 0) continue;
                roll -= weights[a];
                if (roll < 0) {
                    picked = a;
                    break;
                }
            }
        } else if (is_unc_bot) {
            picked = kArchRifleman;
        }

        out.arch_keys[i] = kArchetypes[picked].key;
        out.arch_titles[i] = kArchetypes[picked].title;
        ++counts[picked];
        if (kArchetypes[picked].is_hard_camper) ++hard_campers;
    }

    return out;
}

}  // namespace botlobby
