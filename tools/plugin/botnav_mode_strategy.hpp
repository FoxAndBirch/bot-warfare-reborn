#pragma once
#include "hal/game_traits.hpp"
// botnav_mode_strategy.hpp -- Mode Strategies Pure C++20 Core Module (zero engine/Windows headers).
//
// Pure engine-free C++20, zero heap allocations on hot path, pure LF,
// MSVC /O2 /W4 /WX /EHsc /std:c++20 and x86 /arch:SSE2 clean, float32 arithmetic.
//
// Gated behind bots_mode_strategy.
// Implements:
//   - ModeId covering all 20 stock IW5 modes + string parser & team/buddy classifiers
//   - 2 Bold Tempo Gear-Shifts (Opening Rush 0-20s + Crunch Time / Overtime) & Hardcore pacing
//   - Sharp State-Flip Wakeup Detector (urgent_interrupt breaking 4.5s goal lock)
//   - Human-Player Priority helpers (Dom 5+ streak spawn-flip reluctance, pickup yield, DZ spare crate)
//   - All 8 Reusable Strategy Primitives pulling skill curves via shared curve3(skill, v0, v50, v100)
//   - Lightweight mode loadout nudges, objective killstreak target bias & rare mode banter tags

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace botmode {

constexpr uint32_t kMaxSlots               = static_cast<uint32_t>(botnav::hal::GameTraits::kMaxClients);
constexpr uint8_t  kNoZone                 = 0xFFu;
constexpr uint16_t kWalkUnreachable        = 0xFFFFu;
constexpr uint32_t kOpeningRushMs          = 20000u;    // 0-20 s bold Opening Rush gear
constexpr uint32_t kCrunchTimeRemMs        = 90000u;    // final 90 s Crunch Time gear
constexpr uint32_t kSdClockUrgentRemMs     = 35000u;    // S&D <35 s commit urgency
constexpr uint32_t kCtfStandoffEscalateMs  = 30000u;    // +1 flag-recovery attacker after 30 s standoff
constexpr uint32_t kPublicPingMaxAgeMs     = 10000u;    // honest 5s ping stale horizon (never live coords)
constexpr float    kDropZoneRadiusU        = 290.0f;    // real IW5 grnd radius 280-300 u (fixes old 128 u bug)
constexpr float    kKcCloseFloorDistU      = 120.0f;    // <=120 u safe tag instant pickup floor
constexpr float    kKcMidRangeDistU        = 250.0f;    // >250 u hot-tag clear/bait threshold
constexpr float    kSameFloorMaxDzU        = 72.0f;
constexpr float    kHumanYieldDistU        = 180.0f;    // human beside flag/bomb pickup yield radius
constexpr float    kJavelinMinStandoffU    = 320.0f;    // Tier 18 Javelin minimum safe standoff
constexpr uint32_t kJavelinLockHoldMs      = 2000u;     // ~2 s outdoor ground-lock ADS hold
constexpr float    kMinFortressAreaSqU     = 32000.0f;  // rejects tiny dead-end closets in Infected
constexpr float    kMinFortressSightlineU  = 420.0f;    // requires long approach sightline in Infected
constexpr float    kInfectDraftSpacingU    = 160.0f;    // nervous spacing during 8 s Infected draft
constexpr float    kInfectBreachDistU      = 240.0f;    // survivor breach kite distance
constexpr uint32_t kModeBanterCooldownMs   = 25000u;    // rare readable mode banter cooldown

// Canonical IW5 team IDs (matching _bot_modes.gsc)
constexpr int32_t  kTeamNeutral            = 0;
constexpr int32_t  kTeamAxis               = 1;
constexpr int32_t  kTeamAllies             = 2;

// Unified 20-archetype IDs (matching botbrain / botbuddy 0..19)
enum ArchetypeId : uint8_t {
    ARCH_RUSHER        = 0u,
    ARCH_CAMPER        = 1u,
    ARCH_SNIPER        = 2u,
    ARCH_QUICKSCOPER   = 3u,
    ARCH_DEMOLITIONIST = 4u,
    ARCH_RAMBO         = 5u,
    ARCH_SWEAT         = 6u,
    ARCH_ACTUAL_BOT    = 7u,
    ARCH_TEAMPLAYER    = 8u,
    ARCH_COWARD        = 9u,
    ARCH_LOUDMOUTH     = 10u,
    ARCH_STREAMER      = 11u,
    ARCH_GREMLIN       = 12u,
    ARCH_RIFLEMAN      = 13u,
    ARCH_LURKER        = 14u,
    ARCH_POINTMAN      = 15u,
    ARCH_HEAVY         = 16u,
    ARCH_MARKSMAN      = 17u,
    ARCH_RAT           = 18u,
    ARCH_FEMBOY        = 19u,
    ARCH_COUNT         = 20u,
};

// All 20 stock IW5 modes (+ MODE_UNKNOWN)
enum ModeId : uint8_t {
    MODE_UNKNOWN = 0u,
    MODE_WAR     = 1u,   // Team Deathmatch ("war")
    MODE_DM      = 2u,   // Free-For-All ("dm")
    MODE_CONF    = 3u,   // Kill Confirmed ("conf")
    MODE_DOM     = 4u,   // Domination ("dom")
    MODE_SD      = 5u,   // Search & Destroy ("sd")
    MODE_CTF     = 6u,   // Capture the Flag ("ctf", "ctfpro")
    MODE_ONEFLAG = 7u,   // One-Flag CTF ("oneflag")
    MODE_KOTH    = 8u,   // Headquarters ("koth")
    MODE_SAB     = 9u,   // Sabotage ("sab")
    MODE_DD      = 10u,  // Demolition ("dd")
    MODE_GRND    = 11u,  // Drop Zone ("grnd")
    MODE_TDEF    = 12u,  // Team Defender ("tdef")
    MODE_GTNW    = 13u,  // Global Thermonuclear War ("gtnw")
    MODE_ARENA   = 14u,  // Arena ("arena")
    MODE_VIP     = 15u,  // VIP ("vip")
    MODE_INFECT  = 16u,  // Infected ("infect")
    MODE_GUN     = 17u,  // Gun Game ("gun")
    MODE_OIC     = 18u,  // One in the Chamber ("oic")
    MODE_JUGG    = 19u,  // FFA Juggernaut ("jugg")
    MODE_TJUGG   = 20u,  // Team Juggernaut ("tjugg")
#ifdef BOTNAV_GAME_T4
    MODE_TWAR    = 21u,  // WaW War / Momentum ("twar")
    MODE_COUNT   = 22u,
#else
    MODE_COUNT   = 21u,
#endif
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline float clampf(float v, float lo, float hi) noexcept {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float dist2d(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

inline float dist3d(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Shared Difficulty v3.2 pull curve: Regular=50 is permanently anchored at v50.
inline float curve3(float skill, float v0, float v50, float v100) noexcept {
    const float s = clampf(skill, 0.0f, 100.0f);
    if (s <= 50.0f) {
        const float t = s * 0.02f;
        return v0 + (v50 - v0) * t;
    }
    const float t = (s - 50.0f) * 0.02f;
    return v50 + (v100 - v50) * t;
}

// 5-skill difficulty profile + Unc flags (mirrors botnav_skill_sheet.hpp)
struct SkillProfile {
    float reflexes    = 50.0f;
    float aim         = 50.0f;
    float habits      = 50.0f;
    float game_sense  = 50.0f;
    float steadiness  = 50.0f;
    bool  calm_feet   = false;
    bool  never_tilts = false;
    bool  is_unc      = false;
};

inline SkillProfile skill_rookie() noexcept  { return {20.0f, 15.0f, 12.0f, 10.0f, 20.0f, false, false, false}; }
inline SkillProfile skill_regular() noexcept { return {50.0f, 50.0f, 50.0f, 50.0f, 50.0f, false, false, false}; }
inline SkillProfile skill_legend() noexcept  { return {95.0f, 92.0f, 95.0f, 95.0f, 90.0f, false, false, false}; }
inline SkillProfile skill_unc() noexcept     { return {38.0f, 75.0f, 95.0f, 95.0f, 94.0f, true,  true,  true};  }

// Archetype family helpers
inline bool is_bold_archetype(uint8_t a) noexcept {
    return a == ARCH_RUSHER || a == ARCH_RAMBO || a == ARCH_SWEAT || a == ARCH_FEMBOY || a == ARCH_POINTMAN;
}

inline bool is_flanker_archetype(uint8_t a) noexcept {
    return a == ARCH_LURKER || a == ARCH_SWEAT || a == ARCH_RUSHER || a == ARCH_RAT;
}

inline bool is_anchor_archetype(uint8_t a) noexcept {
    return a == ARCH_HEAVY || a == ARCH_TEAMPLAYER || a == ARCH_CAMPER || a == ARCH_RIFLEMAN || a == ARCH_DEMOLITIONIST;
}

inline bool is_sniper_or_camper(uint8_t a) noexcept {
    return a == ARCH_SNIPER || a == ARCH_MARKSMAN || a == ARCH_CAMPER || a == ARCH_RAT || a == ARCH_COWARD;
}

inline bool is_troll_archetype(uint8_t a) noexcept {
    return a == ARCH_RAMBO || a == ARCH_GREMLIN || a == ARCH_SWEAT || a == ARCH_RUSHER;
}

// Lobby chemistry IDs (matching existing 5 chemistries)
enum LobbyChemistry : uint8_t {
    CHEM_BALANCED   = 0u,
    CHEM_BLITZ      = 1u,
    CHEM_TACTICAL   = 2u,
    CHEM_POWDER_KEG = 3u,
    CHEM_SIEGE      = 4u,
};

// ---------------------------------------------------------------------------
// ModeId parsing & mode metadata (all 20 stock IW5 modes)
// ---------------------------------------------------------------------------
inline bool streq_ci(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return *a == '\0' && *b == '\0';
}

inline ModeId parse_mode_id(const char* gt) noexcept {
    if (!gt || !gt[0]) return MODE_UNKNOWN;
#ifdef BOTNAV_GAME_T4
    if (streq_ci(gt, "war") || streq_ci(gt, "tdm")) return MODE_WAR;
#else
    if (streq_ci(gt, "war"))     return MODE_WAR;
#endif
    if (streq_ci(gt, "dm"))      return MODE_DM;
    if (streq_ci(gt, "conf"))    return MODE_CONF;
    if (streq_ci(gt, "dom"))     return MODE_DOM;
    if (streq_ci(gt, "sd"))      return MODE_SD;
    if (streq_ci(gt, "ctf") || streq_ci(gt, "ctfpro")) return MODE_CTF;
    if (streq_ci(gt, "oneflag")) return MODE_ONEFLAG;
    if (streq_ci(gt, "koth"))    return MODE_KOTH;
    if (streq_ci(gt, "sab"))     return MODE_SAB;
    if (streq_ci(gt, "dd"))      return MODE_DD;
    if (streq_ci(gt, "grnd"))    return MODE_GRND;
    if (streq_ci(gt, "tdef"))    return MODE_TDEF;
    if (streq_ci(gt, "gtnw"))    return MODE_GTNW;
    if (streq_ci(gt, "arena"))   return MODE_ARENA;
    if (streq_ci(gt, "vip"))     return MODE_VIP;
    if (streq_ci(gt, "infect"))  return MODE_INFECT;
    if (streq_ci(gt, "gun"))     return MODE_GUN;
    if (streq_ci(gt, "oic"))     return MODE_OIC;
    if (streq_ci(gt, "jugg"))    return MODE_JUGG;
    if (streq_ci(gt, "tjugg"))   return MODE_TJUGG;
#ifdef BOTNAV_GAME_T4
    if (streq_ci(gt, "twar"))    return MODE_TWAR;
#endif
    return MODE_UNKNOWN;
}

inline const char* mode_name(ModeId id) noexcept {
    switch (id) {
        case MODE_WAR:     return "war";
        case MODE_DM:      return "dm";
        case MODE_CONF:    return "conf";
        case MODE_DOM:     return "dom";
        case MODE_SD:      return "sd";
        case MODE_CTF:     return "ctf";
        case MODE_ONEFLAG: return "oneflag";
        case MODE_KOTH:    return "koth";
        case MODE_SAB:     return "sab";
        case MODE_DD:      return "dd";
        case MODE_GRND:    return "grnd";
        case MODE_TDEF:    return "tdef";
        case MODE_GTNW:    return "gtnw";
        case MODE_ARENA:   return "arena";
        case MODE_VIP:     return "vip";
        case MODE_INFECT:  return "infect";
        case MODE_GUN:     return "gun";
        case MODE_OIC:     return "oic";
        case MODE_JUGG:    return "jugg";
        case MODE_TJUGG:   return "tjugg";
#ifdef BOTNAV_GAME_T4
        case MODE_TWAR:    return "twar";
#endif
        default:           return "unknown";
    }
}

// Note: IW5 sets level.teambased=1 in FFA Juggernaut ("jugg"),
// so we classify true team-scoring modes and Buddy-eligible modes explicitly!
inline bool is_ffa_scoring_mode(ModeId id) noexcept {
    return id == MODE_DM || id == MODE_GUN || id == MODE_OIC || id == MODE_JUGG;
}

inline bool allows_buddy_pairs(ModeId id) noexcept {
    if (id == MODE_UNKNOWN || is_ffa_scoring_mode(id) || id == MODE_INFECT) return false;
    return true;
}

// ---------------------------------------------------------------------------
// 2 Bold Tempo Gear-Shifts + Hardcore Pacing
// ---------------------------------------------------------------------------
enum TempoGear : uint8_t {
    TEMPO_NORMAL       = 0u,
    TEMPO_OPENING_RUSH = 1u,  // 0-20 s bold opening sprint / lane spread
    TEMPO_CRUNCH_TIME  = 2u,  // last 90 s, close late score, Overtime/Sudden Death, or S&D <35 s
};

struct MatchClock {
    bool     enabled            = false;  // bots_mode_strategy master switch (default OFF)
    ModeId   mode               = MODE_UNKNOWN;
    uint32_t elapsed_ms         = 0u;
    uint32_t remaining_ms       = 300000u;
    int32_t  own_score          = 0;
    int32_t  enemy_score        = 0;      // in FFA/jugg: top opponent score (top-2 gap!)
    int32_t  score_limit        = 75;
    bool     in_overtime        = false;  // level.inovertime
    bool     disable_spawning   = false;  // level.disablespawning (Sabotage Sudden Death!)
    bool     hardcore           = false;  // g_hardcore != 0
    LobbyChemistry chemistry    = CHEM_BALANCED;
};

struct TempoOut {
    TempoGear gear               = TEMPO_NORMAL;
    bool      sudden_death       = false;
    bool      sd_clock_urgent    = false;
    int32_t   score_diff         = 0;     // own_score - enemy_score (uses top-2 gap in FFA/jugg)
    float     aggression_mult    = 1.0f;  // >1 pushes harder; <1 tightens cover
    float     cover_caution_mult = 1.0f;  // raised in Hardcore, Sudden Death, & leading Crunch Time
    float     quiet_approach_add = 0.0f;  // extra quiet-approach bias in Hardcore / S&D / OIC
};

inline TempoOut compute_tempo(const MatchClock& mc) noexcept {
    TempoOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!mc.enabled) return out;
#endif
    out.score_diff = mc.own_score - mc.enemy_score;
    out.sudden_death = mc.in_overtime || mc.disable_spawning;

    const bool late_clock = (mc.remaining_ms > 0u && mc.remaining_ms <= kCrunchTimeRemMs);
    const bool high_score = (mc.score_limit > 0) &&
                            (std::max(mc.own_score, mc.enemy_score) * 100 >= mc.score_limit * 85);
    const bool close_late = high_score && (std::abs(out.score_diff) * 100 <= std::max(1, mc.score_limit) * 15);
    out.sd_clock_urgent = (mc.mode == MODE_SD) && (mc.remaining_ms > 0u && mc.remaining_ms <= kSdClockUrgentRemMs);

    if (out.sudden_death || out.sd_clock_urgent || late_clock || close_late) {
        out.gear = TEMPO_CRUNCH_TIME;
        if (out.score_diff < 0 || out.sd_clock_urgent) {
            out.aggression_mult = 1.25f;
            out.cover_caution_mult = 0.90f;
        } else if (out.score_diff > 0) {
            out.aggression_mult = 0.88f;
            out.cover_caution_mult = 1.25f;
        } else {
            out.aggression_mult = 1.12f;
            out.cover_caution_mult = 1.15f;
        }
    } else if (mc.elapsed_ms < kOpeningRushMs) {
        out.gear = TEMPO_OPENING_RUSH;
        out.aggression_mult = 1.22f;
        out.cover_caution_mult = 0.85f;
    }

    if (out.sudden_death) {
        out.cover_caution_mult = std::max(out.cover_caution_mult, 1.35f);
    }
    if (mc.hardcore) {
        out.cover_caution_mult *= 1.30f;
        out.quiet_approach_add += 0.25f;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Sharp State-Flip Wakeup Detector (breaks 4.5 s brain goal lock!)
// ---------------------------------------------------------------------------
enum WakeupBits : uint32_t {
    WAKE_NONE              = 0u,
    WAKE_CTF_HOME_RETURNED = 1u << 0,
    WAKE_HILL_SHIFTED      = 1u << 1,
    WAKE_OIC_AMMO_FLIP     = 1u << 2,
    WAKE_BOMB_EVENT        = 1u << 3,
    WAKE_INFECT_REVEAL     = 1u << 4,
    WAKE_DOM_SPAWN_FLIP    = 1u << 5,
};

struct ModePublicSnap {
    ModeId  mode              = MODE_UNKNOWN;
    bool    ctf_own_flag_home = true;
    bool    ctf_carrying_flag = false;
    uint8_t active_hill_zone  = kNoZone;   // HQ / Drop Zone active zone
    int32_t oic_ammo          = 1;         // personal OIC bullet count
    bool    bomb_a_planted    = false;     // separate A & B states (fixes Demolition bug!)
    bool    bomb_b_planted    = false;
    bool    infect_started    = false;     // false during 8 s draft, true on First Infected reveal
    bool    infect_final_uav  = false;     // true once stock MW3 Final-Survivor UAV activates
    uint8_t dom_owned_mask    = 0u;        // 3-bit mask of flags owned by this bot's team
};

struct WakeupTracker {
    bool           initialized = false;
    ModePublicSnap prev{};

    void reset() noexcept {
        initialized = false;
        prev = ModePublicSnap{};
    }

    // Returns bitmask of WakeupBits; non-zero => fire urgent_interrupt to break 4.5 s goal lock.
    uint32_t update(bool enabled, const ModePublicSnap& cur) noexcept {
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
        if (!enabled) return WAKE_NONE;
#else
        (void)enabled;
#endif
        if (!initialized || prev.mode != cur.mode) {
            prev = cur;
            initialized = true;
            return WAKE_NONE;
        }

        uint32_t bits = WAKE_NONE;

        if ((cur.mode == MODE_CTF || cur.mode == MODE_ONEFLAG) &&
            !prev.ctf_own_flag_home && cur.ctf_own_flag_home) {
            bits |= WAKE_CTF_HOME_RETURNED;
        }
        if ((cur.mode == MODE_KOTH || cur.mode == MODE_GRND ||
             cur.mode == MODE_GTNW || cur.mode == MODE_ARENA
#ifdef BOTNAV_GAME_T4
             || cur.mode == MODE_TWAR
#endif
            ) &&
            prev.active_hill_zone != cur.active_hill_zone &&
            cur.active_hill_zone != kNoZone) {
            bits |= WAKE_HILL_SHIFTED;
        }
#ifndef MODE_STRAT_MUTANT_OIC_NO_AMMO_WAKEUP
        if (cur.mode == MODE_OIC) {
            const bool prev_loaded = (prev.oic_ammo > 0);
            const bool cur_loaded  = (cur.oic_ammo > 0);
            if (prev_loaded != cur_loaded) {
                bits |= WAKE_OIC_AMMO_FLIP;
            }
        }
#endif
        if (cur.mode == MODE_SD || cur.mode == MODE_DD || cur.mode == MODE_SAB) {
            if (prev.bomb_a_planted != cur.bomb_a_planted ||
                prev.bomb_b_planted != cur.bomb_b_planted) {
                bits |= WAKE_BOMB_EVENT;
            }
        }
        if (cur.mode == MODE_INFECT) {
            if ((!prev.infect_started && cur.infect_started) ||
                (!prev.infect_final_uav && cur.infect_final_uav)) {
                bits |= WAKE_INFECT_REVEAL;
            }
        }
        if (cur.mode == MODE_DOM && prev.dom_owned_mask != cur.dom_owned_mask) {
            bits |= WAKE_DOM_SPAWN_FLIP;
        }

        prev = cur;
        return bits;
    }
};

// ---------------------------------------------------------------------------
// Human-Player Priority Helpers ("Playing Around You")
// ---------------------------------------------------------------------------
struct HumanContext {
    bool    present                = false;
    bool    alive                  = false;
    bool    same_team              = false;
    int32_t killstreak             = 0;
    Vec3f   origin{};
    bool    sprinting_to_pickup    = false;
    bool    carrying_objective     = false;
    bool    in_or_near_drop_zone   = false;
    int32_t drop_zone_free_crates  = 0;
    bool    stealth_loadout        = false;  // Assassin / Dead Silence / Silencer
};

inline bool dom_protect_human_streak(const HumanContext& hc) noexcept {
#ifdef MODE_STRAT_MUTANT_DOM_IGNORES_HUMAN_STREAK
    (void)hc;
    return false;
#else
    return hc.present && hc.alive && hc.same_team && hc.killstreak >= 5;
#endif
}

inline bool should_yield_pickup_to_human(float bot_dist_u, float human_dist_u,
                                         const HumanContext& hc) noexcept {
    if (!hc.present || !hc.alive || !hc.same_team) return false;
    if (!hc.sprinting_to_pickup) return false;
    return (human_dist_u <= kHumanYieldDistU) && (human_dist_u <= bot_dist_u + 80.0f);
}

inline bool drop_zone_can_take_crate(const HumanContext& hc) noexcept {
    if (hc.drop_zone_free_crates <= 0) return false;
#ifndef MODE_STRAT_MUTANT_DZ_STEALS_LAST_CRATE
    if (hc.present && hc.alive && hc.same_team && hc.in_or_near_drop_zone) {
        return hc.drop_zone_free_crates > 1;  // always leave >=1 unclaimed crate for human!
    }
#endif
    return true;
}

// ---------------------------------------------------------------------------
// Primitive 1: Dynamic Nearest-2-Cap Map Control (Domination)
// ---------------------------------------------------------------------------
enum DomAction : uint8_t {
    DOM_NONE                 = 0u,
    DOM_CAP_NEAREST_UNOWNED  = 1u,  // opening or <2 flags: anchor caps nearest unowned
    DOM_CONTEST_SECOND_FLAG  = 2u,  // opening or <2 flags: fast entry contests shortest-walk 2nd flag
    DOM_DEFEND_OWNED_TWO     = 3u,  // holds ANY 2 flags: hold those 2 & lanes between them
    DOM_BACKCAP_TRAP_BREAK   = 4u,  // spawn-trapped on 1 flag: Lurker/Sweat back-caps 3rd flag
    DOM_PUSH_THIRD_FLAG      = 5u,  // Crunch-Time deficit, Rookie carelessness, or greedy pub flip
};

struct DomFlag {
    uint8_t  zone          = kNoZone;
    int32_t  owner_team    = kTeamNeutral;
    uint16_t walk_ds       = kWalkUnreachable;  // bot's walkable time to this flag
    bool     contested     = false;
    bool     in_killbox    = false;
};

struct DomInput {
    bool                      enabled          = false;
    int32_t                   bot_team         = kTeamAllies;
    uint8_t                   archetype_id     = ARCH_RIFLEMAN;
    uint8_t                   team_rank        = 0u;  // 0..8 index among living teammates
    SkillProfile              skill{};
    TempoOut                  tempo{};
    LobbyChemistry            chemistry        = CHEM_BALANCED;
    HumanContext              human{};
    std::array<DomFlag, 3>    flags{};
    float                     greedy_roll_01   = 0.5f;  // deterministic caller roll in [0..1]
    // Lobby Chemistry v2 per-team Domination 2-cap discipline delta (d-1221-205737-db2d §4.4):
    // When use_lobby_dom_discipline_delta==true, replaces coarse chemistry switch with exact team delta
    // (Blitz -0.20, Tac +0.18, PK -0.18, Siege Blitz -0.22, Siege Fortress +0.20; human streak lock still wins!).
    bool                      use_lobby_dom_discipline_delta = false;
    float                     lobby_dom_discipline_delta     = 0.0f;
    // Domination opening home-flag pin: team-spawn consensus neutral flag index
    // (-1 = legacy per-bot sorting; 0..2 = keep home cappers on pinned flag and B-pushers on nearest != pinned).
    int8_t                    pinned_home_flag_idx           = -1;
    // Stable 2-cap defender assignment (default -1 = legacy walk-sorted team_rank parity;
    // 0..2 = team-stable owned flag index when holding 2 flags and neither is contested).
    int8_t                    pinned_defend_flag_idx         = -1;
};

struct DomOut {
    DomAction action            = DOM_NONE;
    int8_t    target_flag_idx   = -1;     // 0=A, 1=B, 2=C (layout-agnostic!)
    float     third_cap_penalty = 0.0f;   // negative score bias against flipping 3rd flag
    bool      human_streak_lock = false;
};

inline DomOut eval_domination_2cap(const DomInput& in) noexcept {
    DomOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    int owned_count = 0;
    int owned_idx[3] = {-1, -1, -1};
    int unowned_count = 0;
    int unowned_idx[3] = {-1, -1, -1};

    for (int i = 0; i < 3; ++i) {
        if (in.flags[static_cast<size_t>(i)].owner_team == in.bot_team) {
            owned_idx[owned_count++] = i;
        } else {
            unowned_idx[unowned_count++] = i;
        }
    }

    // Sort unowned flags by bot's real walkable distance (layout-agnostic: linear AND triangle!)
    auto sort_by_walk = [&](int* arr, int cnt) {
        for (int i = 0; i < cnt; ++i) {
            for (int j = i + 1; j < cnt; ++j) {
                if (in.flags[static_cast<size_t>(arr[j])].walk_ds <
                    in.flags[static_cast<size_t>(arr[i])].walk_ds) {
                    const int tmp = arr[i];
                    arr[i] = arr[j];
                    arr[j] = tmp;
                }
            }
        }
    };
    sort_by_walk(owned_idx, owned_count);
    sort_by_walk(unowned_idx, unowned_count);

#ifdef MODE_STRAT_MUTANT_DOM_HARDCODED_HOME_B
    // Bad mutant: hardcodes flag 0 + flag 1 regardless of which 2 flags team actually holds!
    out.action = (in.flags[1].owner_team == in.bot_team) ? DOM_DEFEND_OWNED_TWO : DOM_CONTEST_SECOND_FLAG;
    out.target_flag_idx = (in.flags[0].owner_team != in.bot_team) ? 0 : 1;
    return out;
#endif

    // Case 1: Holding ALL 3 flags -> defend nearest 2 (prioritize contested)
    if (owned_count == 3) {
        out.action = DOM_DEFEND_OWNED_TWO;
        int pick = owned_idx[0];
        for (int k = 0; k < 3; ++k) {
            if (in.flags[static_cast<size_t>(owned_idx[k])].contested) {
                pick = owned_idx[k];
                break;
            }
        }
        out.target_flag_idx = static_cast<int8_t>(pick);
        return out;
    }

    // Case 2: Holding ANY 2 flags -> Dynamic Nearest-2-Cap Lock!
    if (owned_count == 2) {
        const int third = unowned_idx[0];
        out.human_streak_lock = dom_protect_human_streak(in.human);

        // Discipline scales smoothly with Game Sense (Rookie=0.15, Regular=0.68, Legend/Unc=0.96)
        float discipline = curve3(in.skill.game_sense, 0.15f, 0.68f, 0.96f);
        if (in.skill.is_unc) discipline = std::max(discipline, 0.97f);

        // Anti-stagnation: bold archetypes & lobby chemistry modulate 2-cap discipline
        if (is_bold_archetype(in.archetype_id)) discipline -= 0.18f;
        if (in.use_lobby_dom_discipline_delta) {
            if (std::isfinite(in.lobby_dom_discipline_delta)) {
                discipline += clampf(in.lobby_dom_discipline_delta, -0.35f, 0.35f);
            }
        } else {
            if (in.chemistry == CHEM_BLITZ || in.chemistry == CHEM_POWDER_KEG) discipline -= 0.12f;
            if (in.chemistry == CHEM_TACTICAL || in.chemistry == CHEM_SIEGE) discipline += 0.10f;
        }

        // Human 5+ streak guardrail overrides pub greed so friendly bots don't flip spawns!
        if (out.human_streak_lock) {
            discipline = std::max(discipline, 0.98f);
        }
        discipline = clampf(discipline, 0.05f, 0.99f);

        // Crunch-Time deficit exception: must triple-cap to catch up
        const bool must_triple = (in.tempo.gear == TEMPO_CRUNCH_TIME) && (in.tempo.score_diff < -15);
        if (must_triple || (in.greedy_roll_01 > discipline && !out.human_streak_lock)) {
            out.action = DOM_PUSH_THIRD_FLAG;
            out.target_flag_idx = static_cast<int8_t>(third);
            out.third_cap_penalty = 0.0f;
            return out;
        }

        // Defend whichever 2 flags we currently hold (preferring any contested flag, else pinned/legacy split)
        out.action = DOM_DEFEND_OWNED_TWO;
        out.third_cap_penalty = -1.0f * discipline;
        const bool c0 = in.flags[static_cast<size_t>(owned_idx[0])].contested;
        const bool c1 = in.flags[static_cast<size_t>(owned_idx[1])].contested;
        int def_pick = owned_idx[0];
        if (c1 && !c0) {
            def_pick = owned_idx[1];
        } else if (!c0 && !c1) {
            if (in.pinned_defend_flag_idx >= 0 && in.pinned_defend_flag_idx < 3 &&
                in.flags[static_cast<size_t>(in.pinned_defend_flag_idx)].owner_team == in.bot_team) {
                def_pick = in.pinned_defend_flag_idx;
            } else if ((in.team_rank & 1u) != 0u) {
                def_pick = owned_idx[1];  // legacy standalone fallback
            }
        }
        out.target_flag_idx = static_cast<int8_t>(def_pick);
        return out;
    }

    // Case 3: Holding 1 flag -> check if spawn-trapped (2nd flag is killboxed/contested)
    if (owned_count == 1 && unowned_count == 2) {
        const int nearest_enemy = unowned_idx[0];
        const int far_enemy     = unowned_idx[1];
        const bool second_locked = in.flags[static_cast<size_t>(nearest_enemy)].in_killbox ||
                                   in.flags[static_cast<size_t>(nearest_enemy)].contested;
        const float trap_iq = curve3(in.skill.game_sense, 0.05f, 0.55f, 0.95f);
        if (second_locked && is_flanker_archetype(in.archetype_id) && trap_iq >= 0.45f) {
            out.action = DOM_BACKCAP_TRAP_BREAK;
            out.target_flag_idx = static_cast<int8_t>(far_enemy);
            return out;
        }
        out.action = DOM_CONTEST_SECOND_FLAG;
        out.target_flag_idx = static_cast<int8_t>(nearest_enemy);
        return out;
    }

    // Case 4: Holding 0 flags (Opening Rush / wipe) -> nearest 2 bots always cap home flag, rest contest 2nd
    if (unowned_count >= 2) {
        const float split_iq = curve3(in.skill.game_sense, 0.15f, 0.65f, 0.95f);
#ifdef MODE_STRAT_MUTANT_DOM_OPENING_SKIPS_HOME_FLAG
        const bool take_nearest = (in.team_rank < 2u && is_anchor_archetype(in.archetype_id)) ||
                                  (split_iq < 0.30f);
#else
        const bool take_nearest = (in.team_rank < 2u) ||
                                  (split_iq < 0.30f);  // Rookie clumps more on 1st flag
#endif
        const bool pinned_valid = (in.pinned_home_flag_idx >= 0 && in.pinned_home_flag_idx < 3 &&
                                   in.flags[static_cast<size_t>(in.pinned_home_flag_idx)].owner_team != in.bot_team);
        if (take_nearest) {
            out.action = DOM_CAP_NEAREST_UNOWNED;
            out.target_flag_idx = pinned_valid
                ? in.pinned_home_flag_idx
                : static_cast<int8_t>(unowned_idx[0]);
        } else {
            out.action = DOM_CONTEST_SECOND_FLAG;
            if (pinned_valid) {
                int second_pick = unowned_idx[0];
                for (int k = 0; k < unowned_count; ++k) {
                    if (unowned_idx[k] != static_cast<int>(in.pinned_home_flag_idx)) {
                        second_pick = unowned_idx[k];
                        break;
                    }
                }
                out.target_flag_idx = static_cast<int8_t>(second_pick);
            } else {
                out.target_flag_idx = static_cast<int8_t>(unowned_idx[1]);
            }
        }
        return out;
    }

    if (unowned_count == 1) {
        out.action = DOM_CAP_NEAREST_UNOWNED;
        out.target_flag_idx = static_cast<int8_t>(unowned_idx[0]);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Primitive 2: Carrier Survival, CTF Standoff + 30 s Escalation & Ahead Escort
// ---------------------------------------------------------------------------
enum CarrierAction : uint8_t {
    CARRIER_NONE             = 0u,
    CARRIER_SPRINT_SCORE     = 1u,  // delivery pad open: move to score via safe/covered route
    CARRIER_STANDOFF_HOLD    = 2u,  // CTF own flag missing: tuck into near-base cover (NEVER empty pad!)
    CARRIER_FORTRESS_HOLD    = 3u,  // TDef / Jugg / TJugg: anchor defensible indoor/high-ground building
    CARRIER_ESCORT_AHEAD     = 4u,  // non-carrier teammate: clear ahead of delivery carrier
    CARRIER_ESCORT_SHELL     = 5u,  // non-carrier teammate: layered shell around TDef/Jugg/standoff carrier
    CARRIER_RECOVER_OWN_FLAG = 6u,  // CTF standoff escalation: hunt enemy carrier to break stalemate
    CARRIER_YIELD_TO_HUMAN   = 7u,  // yield flag/bomb pickup to nearby sprinting human
};

struct CarrierInput {
    bool         enabled                 = false;
    ModeId       mode                    = MODE_CTF;
    bool         is_carrier              = false;
    bool         friendly_has_carrier    = false;
    bool         own_flag_home           = true;   // CTF only
    uint32_t     standoff_elapsed_ms     = 0u;     // ms spent in CTF standoff
    uint8_t      defender_rank           = 0u;     // 0..5 among non-carrier teammates
    bool         pickup_available        = false;
    float        bot_dist_to_pickup_u    = 9999.0f;
    float        human_dist_to_pickup_u  = 9999.0f;
    SkillProfile skill{};
    HumanContext human{};
};

struct CarrierOut {
    CarrierAction action                      = CARRIER_NONE;
    float         covered_route_bias          = 0.0f;  // [0..1] flank/covered delivery preference
    int32_t       escalate_recovery_attackers = 0;     // +1 after 30 s standoff, +2 after 60 s
    bool          use_friendly_portable_radar = false; // Team Defender carrier's free team radar
    bool          forbid_empty_pad_stand      = false;
    bool          suppress_solo_rush          = false;
};

inline CarrierOut eval_carrier_survival(const CarrierInput& in) noexcept {
    CarrierOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    const bool is_tdef_mode = (in.mode == MODE_TDEF);
    const bool is_jugg_mode = (in.mode == MODE_JUGG || in.mode == MODE_TJUGG);
    const bool is_ctf_mode  = (in.mode == MODE_CTF || in.mode == MODE_ONEFLAG);

    // Human-player priority: yield pickup when human is right beside flag/bomb sprinting at it
    if (!in.is_carrier && in.pickup_available &&
        should_yield_pickup_to_human(in.bot_dist_to_pickup_u, in.human_dist_to_pickup_u, in.human)) {
        out.action = CARRIER_YIELD_TO_HUMAN;
        return out;
    }

    // Standoff anti-stalemate escalation counter (CTF)
    if (is_ctf_mode && in.friendly_has_carrier && !in.own_flag_home) {
#ifndef MODE_STRAT_MUTANT_CTF_NO_30S_ESCALATION
        if (in.standoff_elapsed_ms >= kCtfStandoffEscalateMs * 2u) {
            out.escalate_recovery_attackers = 2;
        } else if (in.standoff_elapsed_ms >= kCtfStandoffEscalateMs) {
            out.escalate_recovery_attackers = 1;
        }
#endif
    }

    if (in.is_carrier) {
        // Juggernaut / Team Juggernaut carriers hunt actively (stock jugg.gsc awards points ONLY for
        // kills as Juggernaut, never passive shelter survival).
        if (is_jugg_mode) {
            out.action = CARRIER_NONE;
            out.suppress_solo_rush = false;
            out.covered_route_bias = 0.0f;
            return out;
        }

        out.covered_route_bias = curve3(in.skill.game_sense, 0.10f, 0.55f, 0.95f);

        // Team Defender carrier holds defensible indoor/cover fortress (NEVER suicide-rushes enemy spawn!):
        if (is_tdef_mode) {
            out.action = CARRIER_FORTRESS_HOLD;
            out.suppress_solo_rush = true;
            out.use_friendly_portable_radar = true;
            return out;
        }

        // CTF Standoff: own flag is missing -> tuck into defensible near-base cover!
        if (is_ctf_mode && !in.own_flag_home) {
#ifdef MODE_STRAT_MUTANT_CTF_EMPTY_PAD_SUICIDE
            out.action = CARRIER_SPRINT_SCORE;
            out.forbid_empty_pad_stand = false;
            return out;
#else
            out.action = CARRIER_STANDOFF_HOLD;
            out.forbid_empty_pad_stand = true;
            out.suppress_solo_rush = true;
            return out;
#endif
        }

        // Delivery pad is open (CTF home or Sabotage): sprint to score on safe/covered route
        out.action = CARRIER_SPRINT_SCORE;
        return out;
    }

    // Non-carrier teammate roles
    if (in.friendly_has_carrier || in.human.carrying_objective) {
        if (is_tdef_mode || is_jugg_mode) {
            out.action = CARRIER_ESCORT_SHELL;
            out.use_friendly_portable_radar = is_tdef_mode;
            return out;
        }
        if (is_ctf_mode && !in.own_flag_home) {
            // Base shell protects standoff carrier; escalated attackers go recover own flag!
            const int32_t recovery_quota = 1 + out.escalate_recovery_attackers;
            if (static_cast<int32_t>(in.defender_rank) < recovery_quota) {
                out.action = CARRIER_RECOVER_OWN_FLAG;
            } else {
                out.action = CARRIER_ESCORT_SHELL;
            }
            return out;
        }
        // Delivery carrier (especially human carrying!): push AHEAD to clear the path
        out.action = CARRIER_ESCORT_AHEAD;
        out.covered_route_bias = curve3(in.skill.game_sense, 0.15f, 0.55f, 0.90f);
    }

    return out;
}

// ---------------------------------------------------------------------------
// Primitive 3: Honest 5-Second Stale-Ping Cut-Off Intercept (ZERO Wallhack!)
// ---------------------------------------------------------------------------
enum InterceptAction : uint8_t {
    INTERCEPT_NONE         = 0u,
    INTERCEPT_PURSUE_PING  = 1u,  // already beside last public ping -> direct chase
    INTERCEPT_CUTOFF_CHOKE = 2u,  // closer to destination -> cut off choke ahead of carrier
};

// Struct deliberately holds ONLY public HUD/minimap ping fields — ZERO live carrier coords!
struct PublicCarrierPing {
    bool     has_ping               = false;
    Vec3f    ping_pos{};
    uint32_t ping_age_ms            = 0u;     // 0..5000 ms fresh cycle (stale > 10000 ms)
    bool     carrier_assassin_pro   = false;  // respects Assassin Pro stealth!
    Vec3f    enemy_dest_pos{};                // public enemy flag base / bomb site
};

struct ChokeCandidate {
    uint8_t zone = kNoZone;
    Vec3f   pos{};
    float   dist_to_dest_u = 9999.0f;
    float   dist_to_ping_u = 9999.0f;
};

struct InterceptInput {
    bool               enabled       = false;
    Vec3f              bot_pos{};
    PublicCarrierPing  ping{};
    SkillProfile       skill{};
    const ChokeCandidate* chokes     = nullptr;
    size_t             choke_count   = 0u;
    float              cutoff_roll01 = 0.5f;  // deterministic roll [0..1]
};

struct InterceptOut {
    InterceptAction action       = INTERCEPT_NONE;
    Vec3f           target_pos{};
    uint8_t         target_zone  = kNoZone;
    float           cutoff_iq    = 0.0f;
};

inline InterceptOut eval_cutoff_intercept(const InterceptInput& in) noexcept {
    InterceptOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
#ifndef MODE_STRAT_MUTANT_CUTOFF_IGNORES_ASSASSIN_OR_STALE
    if (!in.ping.has_ping || in.ping.carrier_assassin_pro || in.ping.ping_age_ms > kPublicPingMaxAgeMs) {
        return out;  // 100% honest: no public ping -> no intercept!
    }
#endif

    const float bot_to_ping = dist2d(in.bot_pos, in.ping.ping_pos);
    const float bot_to_dest = dist2d(in.bot_pos, in.ping.enemy_dest_pos);
    const float ping_to_dest = dist2d(in.ping.ping_pos, in.ping.enemy_dest_pos);
    out.cutoff_iq = curve3(in.skill.game_sense, 0.12f, 0.58f, 0.95f);

    // If defender is already right beside the ping, pursue it directly
    if (bot_to_ping <= 350.0f || bot_to_dest > ping_to_dest + 120.0f ||
        !in.chokes || in.choke_count == 0u || in.cutoff_roll01 > out.cutoff_iq) {
        out.action = INTERCEPT_PURSUE_PING;
        out.target_pos = in.ping.ping_pos;
        return out;
    }

    // Pick best choke strictly BETWEEN last public ping and enemy destination
    int best_idx = -1;
    float best_score = -1e9f;
    for (size_t i = 0u; i < in.choke_count; ++i) {
        const ChokeCandidate& c = in.chokes[i];
        // Choke must lie closer to destination than the ping did (ahead of carrier!)
        if (c.dist_to_dest_u >= ping_to_dest) continue;
        const float bot_to_c = dist2d(in.bot_pos, c.pos);
        // Prefer chokes reachable by bot before carrier covers ping->choke
        const float score = (c.dist_to_ping_u - bot_to_c) - 0.25f * c.dist_to_dest_u;
        if (score > best_score) {
            best_score = score;
            best_idx = static_cast<int>(i);
        }
    }

    if (best_idx >= 0) {
        out.action = INTERCEPT_CUTOFF_CHOKE;
        out.target_pos = in.chokes[static_cast<size_t>(best_idx)].pos;
        out.target_zone = in.chokes[static_cast<size_t>(best_idx)].zone;
    } else {
        out.action = INTERCEPT_PURSUE_PING;
        out.target_pos = in.ping.ping_pos;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Primitive 4: No-Respawn HQ Lock vs Infinite-Respawn Flood + Drop Zone Split
// ---------------------------------------------------------------------------
enum HillAction : uint8_t {
    HILL_NONE                = 0u,
    HILL_PERIMETER_LOCK      = 1u,  // HQ holder (no respawn): cover/vantage lock, no wander-off!
    HILL_LAST_SURVIVOR_STALL = 2u,  // HQ holder <=2 alive: pure stall for score ticks
    HILL_ANCHOR_INSIDE       = 3u,  // Drop Zone / HQ capper inside real 280-300 u zone
    HILL_OUTER_SLAYER        = 4u,  // Drop Zone / HQ outer-ring slayer cutting off attackers
    HILL_FLOOD_BREACH        = 5u,  // infinite-respawn attacker: 1-for-1 explosive/flash flood
    HILL_EARLY_ROTATE        = 6u,  // rotate early to incoming hill
    HILL_GRAB_DZ_CRATE       = 7u,  // safe Drop Zone crate grab (leaves >=1 crate near human!)
};

struct HillInput {
    bool         enabled           = false;
    ModeId       mode              = MODE_KOTH;
    bool         team_holds_hill   = false;
    bool         enemy_holds_hill  = false;  // Distinguishes enemy-held vs neutral HQ
    bool         can_respawn       = true;   // false for HQ defenders!
    int32_t      alive_teammates   = 6;
    uint8_t      team_rank         = 0u;
    uint8_t      archetype_id      = ARCH_RIFLEMAN;
    bool         incoming_known    = false;
    uint32_t     hill_rem_ms       = 45000u;
    bool         battlefront_v1    = false;  // Proposal D+: preserves 4-5 inside scorers in MODE_GRND
    SkillProfile skill{};
    HumanContext human{};
};

struct HillOut {
    HillAction action               = HILL_NONE;
    float      effective_radius_u   = kDropZoneRadiusU;
    bool       suppress_hunt        = false;
    bool       suppress_bloodlust   = false;
    bool       prefer_explosives    = false;
    bool       allow_crate_grab     = false;
    float      anti_semtex_spread_u = 160.0f;
};

inline int koth_cap_limit(bool enemy_holds_hill, int team_size, bool battlefront_v1) noexcept {
    if (battlefront_v1 && enemy_holds_hill) {
#ifdef BRAIN_MUTANT_KOTH_ENEMY_CAP_STARVED
        return (team_size >= 6) ? 3 : 2;
#else
        int lim = team_size / 2;
        if (lim < 2) lim = 2;
        if (lim > 5) lim = 5;
        return lim;
#endif
    }
    return (team_size >= 6) ? 3 : 2;
}

inline HillOut eval_hill_control(const HillInput& in) noexcept {
    HillOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    out.effective_radius_u = (in.mode == MODE_GRND) ? kDropZoneRadiusU : 220.0f;
    const float iq = curve3(in.skill.game_sense, 0.15f, 0.60f, 0.95f);

    // HQ No-Respawn Holders: perimeter cover lock beats idle hunting & Bloodlust!
    if (in.mode == MODE_KOTH && in.team_holds_hill && !in.can_respawn) {
#ifdef MODE_STRAT_MUTANT_HQ_DEFENDER_WANDERS
        out.action = HILL_OUTER_SLAYER;
        out.suppress_hunt = false;
        out.suppress_bloodlust = false;
        return out;
#else
        out.suppress_hunt = true;
        out.suppress_bloodlust = true;
        out.anti_semtex_spread_u = curve3(in.skill.habits, 85.0f, 165.0f, 220.0f);
        if (in.alive_teammates <= 2) {
            out.action = HILL_LAST_SURVIVOR_STALL;
        } else {
            out.action = HILL_PERIMETER_LOCK;
        }
        return out;
#endif
    }

    // Early rotation when current hill is about to expire (Legend/Unc rotate early)
    if (in.incoming_known && in.hill_rem_ms <= 12000u && iq >= 0.55f && in.team_rank >= 3u) {
        out.action = HILL_EARLY_ROTATE;
        return out;
    }

    // Drop Zone crate sharing (always leaving >=1 crate when human is in or near the zone!)
    if (in.mode == MODE_GRND) {
        out.allow_crate_grab = drop_zone_can_take_crate(in.human);
    }

    // Infinite-respawn attackers on enemy-held HQ or Demolition
    // Neutral HQ (!team_holds_hill && !enemy_holds_hill) NEVER floods — splits into
    // 2-3 HILL_ANCHOR_INSIDE + remaining HILL_OUTER_SLAYER. Enemy-held HQ caps HILL_FLOOD_BREACH to
    // 2-3 breachers (team_rank < 3) + 3-4 HILL_OUTER_SLAYER!
#ifdef MODE_STRAT_MUTANT_HQ_ALL_FLOOD_BREACH
    if (in.can_respawn && !in.team_holds_hill && (in.mode == MODE_KOTH || in.mode == MODE_DD)) {
        out.action = HILL_FLOOD_BREACH;
        out.prefer_explosives = true;
        return out;
    }
#else
    if (in.can_respawn && !in.team_holds_hill &&
        ((in.mode == MODE_KOTH && in.enemy_holds_hill) || in.mode == MODE_DD)) {
        const uint8_t breach_cap = in.battlefront_v1
            ? static_cast<uint8_t>(koth_cap_limit(true, static_cast<int>(in.alive_teammates), true))
            : 3u;
        if (in.mode == MODE_KOTH && in.team_rank >= breach_cap) {
            out.action = HILL_OUTER_SLAYER;
            out.prefer_explosives = false;
            return out;
        }
        out.action = HILL_FLOOD_BREACH;
        out.prefer_explosives = true;
        return out;
    }
#endif

    // Drop Zone & neutral HQ: 2-3 Anchors inside 280-300 u + 2-3 Outer-Ring Slayers
    // Neutral HQ guarantees all team_rank < 3u bots cap inside regardless of archetype!
#ifdef MODE_STRAT_MUTANT_HQ_NEUTRAL_RANK2_SLAYER
    const bool neutral_hq_capper = false;
#else
    const bool neutral_hq_capper =
        ((in.mode == MODE_KOTH
#ifdef BOTNAV_GAME_T4
          || in.mode == MODE_TWAR
#endif
         ) && !in.team_holds_hill && !in.enemy_holds_hill && in.team_rank < 3u);
#endif
    const uint8_t inside_cap = (in.battlefront_v1 && in.mode == MODE_GRND)
        ? static_cast<uint8_t>((in.alive_teammates >= 7) ? 5u : 4u)
        : 3u;
    const bool wants_anchor = is_anchor_archetype(in.archetype_id) ||
        (in.team_rank < ((in.battlefront_v1 && in.mode == MODE_GRND) ? inside_cap : 2u)) ||
        neutral_hq_capper;
    if (iq < 0.25f) {
        // Rookie over-stacks inside the hill
        out.action = HILL_ANCHOR_INSIDE;
    } else if (wants_anchor && in.team_rank < inside_cap) {
        out.action = HILL_ANCHOR_INSIDE;
    } else {
        out.action = HILL_OUTER_SLAYER;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Primitive 5: Multi-Site Split & Honest Info Rotation (Demolition + S&D)
// ---------------------------------------------------------------------------
enum SdPlaybook : uint8_t {
    SD_PLAYBOOK_FAST_A         = 0u,
    SD_PLAYBOOK_FAST_B         = 1u,
    SD_PLAYBOOK_DEFAULT_SPREAD = 2u,
    SD_PLAYBOOK_SLOW_LURK      = 3u,
};

enum SiteLane : uint8_t {
    LANE_NONE      = 0u,
    LANE_SITE_A    = 1u,
    LANE_SITE_B    = 2u,
    LANE_MID_FLANK = 3u,
};

struct MultiSiteInput {
    bool         enabled                 = false;
    ModeId       mode                    = MODE_SD;
    bool         is_attacker             = true;
    uint8_t      team_rank               = 0u;   // 0..5 among living teammates
    uint8_t      team_size               = 6u;
    uint8_t      archetype_id            = ARCH_RIFLEMAN;
    uint32_t     round_seed              = 0u;
    bool         site_a_alive            = true;
    bool         site_b_alive            = true;
    bool         site_a_planted          = false;
    bool         site_b_planted          = false;
    float        site_a_timer_s          = 0.0f;  // independent A & B bomb timers!
    float        site_b_timer_s          = 0.0f;
    // Honest public/Belief evidence on the OTHER site (gunfire, sightings, teammate deaths — ZERO wallhack!)
    float        belief_evidence_a       = 0.0f;  // [0..1]
    float        belief_evidence_b       = 0.0f;  // [0..1]
    SkillProfile skill{};
    TempoOut     tempo{};
};

struct MultiSiteOut {
    SdPlaybook playbook                = SD_PLAYBOOK_DEFAULT_SPREAD;
    SiteLane   assigned_lane           = LANE_NONE;
    bool       hard_site_lock          = false;  // MUST stay false for Demolition attackers!
    bool       allow_heal_breach_aa    = true;
    bool       defender_flex_rotate    = false;
    bool       clock_urgent            = false;
    float      most_urgent_timer_s     = 0.0f;
};

inline MultiSiteOut eval_multisite_split(const MultiSiteInput& in) noexcept {
    MultiSiteOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    out.clock_urgent = in.tempo.sd_clock_urgent;

    // Track most urgent active bomb timer across independent A & B timers
    if (in.site_a_planted && in.site_b_planted) {
        out.most_urgent_timer_s = std::min(in.site_a_timer_s, in.site_b_timer_s);
    } else if (in.site_a_planted) {
        out.most_urgent_timer_s = in.site_a_timer_s;
    } else if (in.site_b_planted) {
        out.most_urgent_timer_s = in.site_b_timer_s;
    }

    // --- Demolition (decoupled from S&D; independent A/B bomb timers) ---
    if (in.mode == MODE_DD) {
#ifdef MODE_STRAT_MUTANT_DEMO_SITE_LOCK
        out.hard_site_lock = true;
        out.allow_heal_breach_aa = false;
#else
        out.hard_site_lock = false;       // NEVER paralyze Demolition attackers!
        out.allow_heal_breach_aa = true;  // hurt bots heal, breachers breach, AA shoots helis
#endif
        if (in.site_a_alive && !in.site_b_alive) {
            out.assigned_lane = LANE_SITE_A;
            return out;
        }
        if (!in.site_a_alive && in.site_b_alive) {
            out.assigned_lane = LANE_SITE_B;
            return out;
        }
        if (in.is_attacker) {
            // Double-plant pressure: if one site is already planted, split half to defend + half to plant other!
            if (in.site_a_planted && !in.site_b_planted) {
                out.assigned_lane = (in.team_rank % 2u == 0u) ? LANE_SITE_B : LANE_SITE_A;
            } else if (in.site_b_planted && !in.site_a_planted) {
                out.assigned_lane = (in.team_rank % 2u == 0u) ? LANE_SITE_A : LANE_SITE_B;
            } else {
                // Both alive & unplanted: clean two-site split (Rookie clumps more)
                const float split_iq = curve3(in.skill.game_sense, 0.15f, 0.65f, 0.95f);
                if (split_iq < 0.25f) {
                    out.assigned_lane = LANE_SITE_A;
                } else {
                    out.assigned_lane = (in.team_rank % 2u == 0u) ? LANE_SITE_A : LANE_SITE_B;
                }
            }
        } else {
            // Defenders: urgent defuse on planted site (shorter timer first!), else cover both alive sites
            if (in.site_a_planted && in.site_b_planted) {
                out.assigned_lane = (in.site_a_timer_s <= in.site_b_timer_s) ? LANE_SITE_A : LANE_SITE_B;
            } else if (in.site_a_planted) {
                out.assigned_lane = LANE_SITE_A;
            } else if (in.site_b_planted) {
                out.assigned_lane = LANE_SITE_B;
            } else {
                out.assigned_lane = (in.team_rank % 2u == 0u) ? LANE_SITE_A : LANE_SITE_B;
            }
        }
        return out;
    }

    // --- Search & Destroy (Playbooks + Mandatory Split + Honest Belief Defender Flex) ---
    out.playbook = static_cast<SdPlaybook>(in.round_seed % 4u);

    if (in.is_attacker) {
        if (in.site_a_planted) { out.assigned_lane = LANE_SITE_A; return out; }
        if (in.site_b_planted) { out.assigned_lane = LANE_SITE_B; return out; }

        if (out.playbook == SD_PLAYBOOK_FAST_A || out.playbook == SD_PLAYBOOK_FAST_B) {
            const SiteLane main_site = (out.playbook == SD_PLAYBOOK_FAST_A) ? LANE_SITE_A : LANE_SITE_B;
#ifndef MODE_STRAT_MUTANT_SD_ALL_6_ONE_DOOR
            // Pitfall Guardrail: ALWAYS keep 1-2 bots on mid/secondary lane so 6 bots NEVER jam one doorway!
            const uint8_t split_slots = (in.team_size >= 5u) ? 2u : 1u;
            const bool is_split_slot = (in.team_size >= 3u) &&
                                       (in.team_rank >= static_cast<uint8_t>(in.team_size - split_slots));
            if (is_split_slot) {
                out.assigned_lane = LANE_MID_FLANK;
                return out;
            }
#endif
            out.assigned_lane = main_site;
            return out;
        }

        if (out.playbook == SD_PLAYBOOK_SLOW_LURK) {
            if (is_flanker_archetype(in.archetype_id) || in.team_rank == 0u) {
                out.assigned_lane = LANE_MID_FLANK;
            } else {
                out.assigned_lane = (in.team_rank % 2u == 0u) ? LANE_SITE_A : LANE_SITE_B;
            }
            return out;
        }

        // Default Spread across A, B, and Mid
        const uint8_t mod = static_cast<uint8_t>(in.team_rank % 3u);
        out.assigned_lane = (mod == 0u) ? LANE_SITE_A : ((mod == 1u) ? LANE_SITE_B : LANE_MID_FLANK);
        return out;
    }

    // S&D Defender: planted bomb overrides immediately; otherwise honest Belief flex rotation!
    if (in.site_a_planted) {
        out.assigned_lane = LANE_SITE_A;
        out.defender_flex_rotate = true;
        return out;
    }
    if (in.site_b_planted) {
        out.assigned_lane = LANE_SITE_B;
        out.defender_flex_rotate = true;
        return out;
    }

    const SiteLane base_site = (in.team_rank % 2u == 0u) ? LANE_SITE_A : LANE_SITE_B;
    out.assigned_lane = base_site;

    // Honest Belief flex threshold: Legend/Unc rotate at 0.55 evidence, Regular at 0.72, Rookie at 0.92
    const float flex_thresh = curve3(in.skill.game_sense, 0.92f, 0.72f, 0.55f);
    // Keep anchor rank 0/1 home until bomb confirmed; flex rank >= 2 rotates on honest evidence
    const bool is_flex_slot = (in.team_rank >= 2u);
    if (is_flex_slot) {
        if (base_site == LANE_SITE_B && in.belief_evidence_a >= flex_thresh && in.belief_evidence_b < 0.25f) {
            out.assigned_lane = LANE_SITE_A;
            out.defender_flex_rotate = true;
        } else if (base_site == LANE_SITE_A && in.belief_evidence_b >= flex_thresh && in.belief_evidence_a < 0.25f) {
            out.assigned_lane = LANE_SITE_B;
            out.defender_flex_rotate = true;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Primitive 5b: Dynamic S&D Defending-Team Offense & Coordinated Pushes
// ---------------------------------------------------------------------------
enum SdDefPlaybook : uint8_t {
    SD_DEF_STANDARD_HOLD   = 0u,
    SD_DEF_FORWARD_CONTEST = 1u,
    SD_DEF_LANE_CRUNCH_A   = 2u,
    SD_DEF_LANE_CRUNCH_B   = 3u,
    SD_DEF_LURK_FLANK      = 4u,
    SD_DEF_AGGRO_BLITZ     = 5u,
    SD_DEF_PLAYBOOK_COUNT  = 6u,
};

enum SdDefRole : uint8_t {
    SD_DEF_ROLE_ANCHOR          = 0u,
    SD_DEF_ROLE_FORWARD_CONTEST = 1u,
    SD_DEF_ROLE_PUSH_POINT      = 2u,
    SD_DEF_ROLE_PUSH_WING       = 3u,
    SD_DEF_ROLE_LURK_FLANK      = 4u,
    SD_DEF_ROLE_WRAP            = 5u,
    SD_DEF_ROLE_NUMBERS_HUNT    = 6u,
    SD_DEF_ROLE_STALE_PROBE     = 7u,
    SD_DEF_ROLE_HUMAN_WING      = 8u,
};

inline int32_t sd_def_offense_fit(uint8_t arch, bool holding_close_gun,
                                  bool has_dead_silence, SdDefPlaybook pb) noexcept {
    if (pb == SD_DEF_LANE_CRUNCH_A || pb == SD_DEF_LANE_CRUNCH_B || pb == SD_DEF_AGGRO_BLITZ) {
        int32_t base = 40;
        switch (arch) {
            case ARCH_RUSHER:        base = 95; break;
            case ARCH_POINTMAN:      base = 90; break;
            case ARCH_SWEAT:         base = 88; break;
            case ARCH_RAMBO:         base = 86; break;
            case ARCH_FEMBOY:        base = 84; break;
            case ARCH_DEMOLITIONIST: base = 80; break;
            case ARCH_QUICKSCOPER:   base = 74; break;
            case ARCH_LURKER:        base = 70; break;
            case ARCH_LOUDMOUTH:     base = 65; break;
            case ARCH_STREAMER:      base = 65; break;
            case ARCH_RIFLEMAN:      base = 60; break;
            case ARCH_GREMLIN:       base = 58; break;
            case ARCH_TEAMPLAYER:    base = 56; break;
            case ARCH_RAT:           base = 42; break;
            case ARCH_ACTUAL_BOT:    base = 40; break;
            case ARCH_MARKSMAN:      return 10;  // hard-excluded from CQC rush
            case ARCH_HEAVY:         return 8;
            case ARCH_CAMPER:        return 5;
            case ARCH_SNIPER:        return 5;
            case ARCH_COWARD:        return 5;
            default:                 base = 40; break;
        }
        return base + (holding_close_gun ? 8 : 0);
    }

    if (pb == SD_DEF_LURK_FLANK) {
        int32_t base = 35;
        switch (arch) {
            case ARCH_LURKER:        base = 98; break;
            case ARCH_SWEAT:         base = 86; break;
            case ARCH_RUSHER:        base = 82; break;
            case ARCH_RAT:           base = 78; break;
            case ARCH_POINTMAN:      base = 72; break;
            case ARCH_FEMBOY:        base = 64; break;
            case ARCH_RIFLEMAN:      base = 60; break;
            case ARCH_QUICKSCOPER:   base = 56; break;
            case ARCH_GREMLIN:       base = 54; break;
            case ARCH_TEAMPLAYER:    base = 52; break;
            case ARCH_DEMOLITIONIST: base = 50; break;
            case ARCH_RAMBO:         base = 48; break;
            case ARCH_LOUDMOUTH:     base = 45; break;
            case ARCH_STREAMER:      base = 45; break;
            case ARCH_ACTUAL_BOT:    base = 35; break;
            case ARCH_MARKSMAN:      return 24;
            case ARCH_HEAVY:         return 15;
            case ARCH_SNIPER:        return 14;
            case ARCH_CAMPER:        return 12;
            case ARCH_COWARD:        return 10;
            default:                 base = 35; break;
        }
        return base + ((has_dead_silence && base >= 45) ? 15 : 0);
    }

    if (pb == SD_DEF_FORWARD_CONTEST) {
        int32_t base = 40;
        switch (arch) {
            case ARCH_RIFLEMAN:      base = 85; break;
            case ARCH_MARKSMAN:      base = 85; break;
            case ARCH_TEAMPLAYER:    base = 80; break;
            case ARCH_POINTMAN:      base = 78; break;
            case ARCH_SWEAT:         base = 78; break;
            case ARCH_SNIPER:        base = 72; break;
            case ARCH_QUICKSCOPER:   base = 70; break;
            case ARCH_RUSHER:        base = 68; break;
            case ARCH_DEMOLITIONIST: base = 66; break;
            case ARCH_LURKER:        base = 66; break;
            case ARCH_FEMBOY:        base = 66; break;
            case ARCH_HEAVY:         base = 64; break;
            case ARCH_RAMBO:         base = 62; break;
            case ARCH_LOUDMOUTH:     base = 60; break;
            case ARCH_STREAMER:      base = 60; break;
            case ARCH_GREMLIN:       base = 58; break;
            case ARCH_RAT:           base = 48; break;
            case ARCH_ACTUAL_BOT:    base = 40; break;
            case ARCH_CAMPER:        return 30;
            case ARCH_COWARD:        return 10;
            default:                 base = 40; break;
        }
        return base + ((holding_close_gun && base >= 45) ? 4 : 0);
    }

    // SD_DEF_STANDARD_HOLD (general mid-round mobile collapse / probe ranking)
    int32_t base = 45;
    switch (arch) {
        case ARCH_RUSHER:        base = 90; break;
        case ARCH_POINTMAN:      base = 88; break;
        case ARCH_SWEAT:         base = 86; break;
        case ARCH_LURKER:        base = 84; break;
        case ARCH_RAMBO:         base = 80; break;
        case ARCH_FEMBOY:        base = 78; break;
        case ARCH_RIFLEMAN:      base = 70; break;
        case ARCH_TEAMPLAYER:    base = 66; break;
        case ARCH_DEMOLITIONIST: base = 66; break;
        case ARCH_QUICKSCOPER:   base = 64; break;
        case ARCH_GREMLIN:       base = 62; break;
        case ARCH_LOUDMOUTH:     base = 58; break;
        case ARCH_STREAMER:      base = 58; break;
        case ARCH_MARKSMAN:      base = 55; break;
        case ARCH_RAT:           base = 52; break;
        case ARCH_ACTUAL_BOT:    base = 42; break;
        case ARCH_HEAVY:         return 25;
        case ARCH_SNIPER:        return 20;
        case ARCH_CAMPER:        return 15;
        case ARCH_COWARD:        return 10;
        default:                 base = 45; break;
    }
    return base + (holding_close_gun ? 8 : 0);
}

struct SdDefPlanInput {
    bool           enabled             = false;
    uint32_t       round_seed          = 0u;
    LobbyChemistry chemistry           = CHEM_BALANCED;
    uint8_t        tempo_lean          = 1u;     // 0=SLOW, 1=NORMAL, 2=FAST
    bool           asym_split          = false;
    bool           asym_aggro_side     = false;  // true=aggro side, false=anchor side (when asym_split)
    int32_t        score_diff          = 0;      // own_score - enemy_score (<= -2 boosts offense 1.35x)
    uint8_t        team_size           = 6u;     // living bot defenders
    uint8_t        mobile_bot_count    = 6u;     // living bot defenders with CQC push fit >= 45
    uint8_t        forward_fit_count   = 6u;     // living bot defenders with forward/lurk fit >= 45
    uint8_t        last_playbook       = static_cast<uint8_t>(SD_DEF_STANDARD_HOLD);
    bool           has_last_playbook   = false;
    uint8_t        prev_round_hot_site = 0u;     // 0=none, 1=A, 2=B (honest cross-round memory)
    bool           unc_lobby           = false;
    SkillProfile   skill{};
};

struct SdDefPlanOut {
    SdDefPlaybook  playbook              = SD_DEF_STANDARD_HOLD;
    uint8_t        target_site           = 0u;      // 0=A, 1=B
    uint8_t        forward_lane          = 0u;      // 0=A, 1=B, 2=Mid
    uint8_t        pusher_quota          = 0u;      // max offensive bots
    uint32_t       sync_wait_ms          = 900u;    // 0 Rookie -> 900 Reg -> 1800 Leg/Unc
    uint32_t       stale_probe_delay_ms  = 50000u;  // 35s Blitz/PK, 50s Bal, 60s Tac/Siege
    uint8_t        stale_probe_quota     = 1u;
    float          entry_flash_prob      = 0.45f;   // 0.10 Rookie -> 0.45 Reg -> 0.85 Leg -> 0.90 Unc
    float          wrap_iq_prob          = 0.65f;   // 0.20 Rookie -> 0.65 Reg -> 0.95 Leg/Unc
    float          got_one_fallback_prob = 0.42f;   // 0.08 Rookie -> 0.42 Reg -> 0.85 Leg -> 0.92 Unc
};

inline uint32_t sd_def_mix32(uint32_t x) noexcept {
    x += 0x9E3779B9u;
    x = (x ^ (x >> 16u)) * 0x85EBCA6Bu;
    x = (x ^ (x >> 13u)) * 0xC2B2AE35u;
    return x ^ (x >> 16u);
}

inline SdDefPlanOut eval_sd_defense_plan(const SdDefPlanInput& in) noexcept {
    SdDefPlanOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    const bool is_unc = in.unc_lobby || in.skill.is_unc;
    const float gs = clampf(in.skill.game_sense, 0.0f, 100.0f);

    // Difficulty v3.2 curves (Rookie GS 10 -> Regular GS 50 -> Legend/Unc GS 95)
    out.sync_wait_ms = static_cast<uint32_t>(
        std::lround(clampf(curve3(gs, -225.0f, 900.0f, 1900.0f), 0.0f, 1800.0f)));
    out.entry_flash_prob = is_unc
        ? 0.90f
        : clampf(curve3(gs, 0.01f, 0.45f, 0.89f), 0.05f, 0.90f);
    out.wrap_iq_prob = clampf(curve3(gs, 0.09f, 0.65f, 0.98f), 0.15f, 0.95f);

    float fb = clampf(curve3(gs, 0.00f, 0.42f, 0.90f), 0.05f, 0.95f);
    if (in.chemistry == CHEM_TACTICAL || in.chemistry == CHEM_SIEGE) fb += 0.15f;
    else if (in.chemistry == CHEM_BLITZ || in.chemistry == CHEM_POWDER_KEG) fb -= 0.25f;
    if (is_unc && fb < 0.92f) fb = 0.92f;
    out.got_one_fallback_prob = clampf(fb, 0.05f, 0.95f);

    if (in.chemistry == CHEM_BLITZ) {
        out.stale_probe_delay_ms = 35000u;
        out.stale_probe_quota = 2u;
    } else if (in.chemistry == CHEM_POWDER_KEG) {
        out.stale_probe_delay_ms = 35000u;
        out.stale_probe_quota = 2u;
    } else if (in.chemistry == CHEM_TACTICAL || in.chemistry == CHEM_SIEGE) {
        out.stale_probe_delay_ms = 60000u;
        out.stale_probe_quota = 1u;
    } else {
        out.stale_probe_delay_ms = 50000u;
        out.stale_probe_quota = 1u;
    }

    if (in.team_size < 2u) {
        out.playbook = SD_DEF_STANDARD_HOLD;
        out.pusher_quota = 0u;
        return out;
    }

    // Layer 1 chemistry base weights: [HOLD, FWD, CRUNCH_TOTAL, LURK, BLITZ]
    float w_hold   = 45.0f;
    float w_fwd    = 20.0f;
    float w_crunch = 18.0f;
    float w_lurk   = 14.0f;
    float w_blitz  = 3.0f;
    switch (in.chemistry) {
        case CHEM_BLITZ:
            w_hold = 15.0f; w_fwd = 15.0f; w_crunch = 35.0f; w_lurk = 10.0f; w_blitz = 25.0f;
            break;
        case CHEM_TACTICAL:
            w_hold = 45.0f; w_fwd = 30.0f; w_crunch = 13.0f; w_lurk = 12.0f; w_blitz = 0.0f;
            break;
        case CHEM_POWDER_KEG:
            w_hold = 20.0f; w_fwd = 15.0f; w_crunch = 25.0f; w_lurk = 20.0f; w_blitz = 20.0f;
            break;
        case CHEM_SIEGE:
            w_hold = 65.0f; w_fwd = 25.0f; w_crunch = 5.0f;  w_lurk = 5.0f;  w_blitz = 0.0f;
            break;
        case CHEM_BALANCED:
        default:
            break;
    }

    // Layer 2 tempo & team-asymmetry modifiers
    if (in.tempo_lean == 2u) {
        w_hold *= 0.75f;
        w_fwd *= 1.35f; w_crunch *= 1.35f; w_lurk *= 1.35f; w_blitz *= 1.35f;
    } else if (in.tempo_lean == 0u) {
        w_hold *= 1.35f;
        w_blitz *= 0.50f;
    }
    if (in.asym_split) {
        if (in.asym_aggro_side) {
            w_fwd *= 1.30f; w_crunch *= 1.30f; w_lurk *= 1.30f; w_blitz *= 1.30f;
        } else {
            w_hold *= 1.30f; w_fwd *= 1.30f;
        }
    }
    if (in.score_diff <= -2) {
        w_fwd *= 1.35f; w_crunch *= 1.35f; w_lurk *= 1.35f; w_blitz *= 1.35f;
    }

    // Difficulty frequency scale (0.55x Rookie -> 1.00x Regular -> 1.05x Legend; Unc 1.00x, 0% Blitz)
    const float freq = is_unc ? 1.00f : clampf(curve3(gs, 0.44f, 1.00f, 1.055f), 0.45f, 1.10f);
    w_fwd *= freq;
    w_crunch *= freq;
    w_lurk *= freq;
    w_blitz *= freq;
    if (gs < 30.0f) w_blitz *= 0.50f;
    if (is_unc || in.chemistry == CHEM_TACTICAL || in.chemistry == CHEM_SIEGE) {
        w_blitz = 0.0f;
    }

    // Honest cross-round lane memory splits LANE_CRUNCH 65%/35% toward the neglected flank
    float w_crunch_a = w_crunch * 0.50f;
    float w_crunch_b = w_crunch * 0.50f;
#ifndef MODE_STRAT_MUTANT_SD_DEF_IGNORES_HOT_SITE
    if (in.prev_round_hot_site == 1u) {
        w_crunch_a = w_crunch * 0.35f;
        w_crunch_b = w_crunch * 0.65f;
    } else if (in.prev_round_hot_site == 2u) {
        w_crunch_a = w_crunch * 0.65f;
        w_crunch_b = w_crunch * 0.35f;
    }
#endif

    // Anti-repeat across rounds (never back-to-back AGGRO_BLITZ; halve immediate repeat)
#ifndef MODE_STRAT_MUTANT_SD_DEF_ALLOWS_REPEAT_BLITZ
    if (in.has_last_playbook) {
        switch (static_cast<SdDefPlaybook>(in.last_playbook)) {
            case SD_DEF_STANDARD_HOLD:   w_hold *= 0.50f; break;
            case SD_DEF_FORWARD_CONTEST: w_fwd *= 0.50f; break;
            case SD_DEF_LANE_CRUNCH_A:   w_crunch_a *= 0.50f; break;
            case SD_DEF_LANE_CRUNCH_B:   w_crunch_b *= 0.50f; break;
            case SD_DEF_LURK_FLANK:      w_lurk *= 0.50f; break;
            case SD_DEF_AGGRO_BLITZ:     w_blitz = 0.0f; break;
            default: break;
        }
    }
#endif

    // Roster & team-size safety gates (4v4 downgrades LANE_CRUNCH -> FWD/LURK; <2 mobile bots -> no CRUNCH/BLITZ)
#ifndef MODE_STRAT_MUTANT_SD_DEF_IGNORES_ROSTER_GATE
    if (in.team_size <= 4u) {
        const float shift = w_crunch_a + w_crunch_b;
        w_crunch_a = 0.0f;
        w_crunch_b = 0.0f;
        w_fwd += shift * 0.50f;
        w_lurk += shift * 0.50f;
        if (in.team_size <= 3u) {
            w_blitz = 0.0f;
        }
    }
    if (in.mobile_bot_count < 2u) {
        const float shift = w_crunch_a + w_crunch_b + w_blitz;
        w_crunch_a = 0.0f;
        w_crunch_b = 0.0f;
        w_blitz = 0.0f;
        if (in.forward_fit_count >= 1u) {
            w_fwd += shift * 0.55f;
            w_lurk += shift * 0.45f;
        } else {
            w_hold += shift;
        }
    }
    if (in.forward_fit_count == 0u) {
        w_fwd = 0.0f;
        w_lurk = 0.0f;
        w_crunch_a = 0.0f;
        w_crunch_b = 0.0f;
        w_blitz = 0.0f;
        if (w_hold <= 0.0f) w_hold = 1.0f;
    }
#endif

    const float total_w = w_hold + w_fwd + w_crunch_a + w_crunch_b + w_lurk + w_blitz;
    if (total_w <= 0.0f) {
        out.playbook = SD_DEF_STANDARD_HOLD;
        out.pusher_quota = 0u;
        return out;
    }

    const uint32_t h0 = sd_def_mix32(in.round_seed ^ 0x53444446u);
    const uint32_t h1 = sd_def_mix32(h0 ^ 0xA5A55A5Au);
    const float u0 = static_cast<float>(h0 & 0x00FFFFFFu) * (1.0f / 16777216.0f);
    const float u1 = static_cast<float>(h1 & 0x00FFFFFFu) * (1.0f / 16777216.0f);
    const float pick = u0 * total_w;

    float acc = w_hold;
    if (pick < acc) {
        out.playbook = SD_DEF_STANDARD_HOLD;
    } else if (pick < (acc += w_fwd)) {
        out.playbook = SD_DEF_FORWARD_CONTEST;
    } else if (pick < (acc += w_crunch_a)) {
        out.playbook = SD_DEF_LANE_CRUNCH_A;
    } else if (pick < (acc += w_crunch_b)) {
        out.playbook = SD_DEF_LANE_CRUNCH_B;
    } else if (pick < (acc += w_lurk)) {
        out.playbook = SD_DEF_LURK_FLANK;
    } else {
        out.playbook = SD_DEF_AGGRO_BLITZ;
    }

    // Assign target_site, forward_lane, and safe pusher_quota
    const uint8_t max_non_anchor_2 = (in.team_size > 2u) ? static_cast<uint8_t>(in.team_size - 2u) : 0u;
    const uint8_t max_non_anchor_1 = (in.team_size > 1u) ? static_cast<uint8_t>(in.team_size - 1u) : 0u;

    switch (out.playbook) {
        case SD_DEF_STANDARD_HOLD:
            out.pusher_quota = 0u;
            break;
        case SD_DEF_FORWARD_CONTEST: {
            // Bias FORWARD_CONTEST 65% toward the hammered site to contest attackers' favorite route
#ifndef MODE_STRAT_MUTANT_SD_DEF_IGNORES_HOT_SITE
            if (in.prev_round_hot_site == 1u) {
                out.forward_lane = (u1 < 0.65f) ? 0u : ((u1 < 0.85f) ? 2u : 1u);
            } else if (in.prev_round_hot_site == 2u) {
                out.forward_lane = (u1 < 0.65f) ? 1u : ((u1 < 0.85f) ? 2u : 0u);
            } else
#endif
            {
                out.forward_lane = (u1 < 0.34f) ? 0u : ((u1 < 0.67f) ? 1u : 2u);
            }
            out.target_site = (out.forward_lane == 1u) ? 1u : 0u;
            const uint8_t want = (in.team_size <= 4u) ? 1u : 2u;
            const uint8_t cap = (in.team_size >= 4u) ? max_non_anchor_2 : max_non_anchor_1;
            out.pusher_quota = std::min<uint8_t>(want, std::min<uint8_t>(cap, in.forward_fit_count));
            break;
        }
        case SD_DEF_LANE_CRUNCH_A:
        case SD_DEF_LANE_CRUNCH_B: {
            out.target_site = (out.playbook == SD_DEF_LANE_CRUNCH_A) ? 0u : 1u;
            out.forward_lane = out.target_site;
            // Tighter quota: <= 2 pushers for team_size <= 6; up to 3 for 7v7+
            const uint8_t want = (in.team_size <= 6u) ? 2u : 3u;
            out.pusher_quota = std::min<uint8_t>(want, std::min<uint8_t>(max_non_anchor_2, in.mobile_bot_count));
            break;
        }
        case SD_DEF_LURK_FLANK:
            out.forward_lane = 2u;
            out.target_site = (u1 < 0.50f) ? 0u : 1u;
            out.pusher_quota = (max_non_anchor_1 >= 1u && in.forward_fit_count >= 1u) ? 1u : 0u;
            break;
        case SD_DEF_AGGRO_BLITZ: {
            out.target_site = (u1 < 0.50f) ? 0u : 1u;
            out.forward_lane = out.target_site;
            const uint8_t want = (in.team_size >= 6u) ? 4u : 3u;
            const uint8_t cap = (in.team_size >= 6u) ? max_non_anchor_2 : max_non_anchor_1;
            out.pusher_quota = std::min<uint8_t>(want, std::min<uint8_t>(cap, in.mobile_bot_count));
            break;
        }
        default:
            out.playbook = SD_DEF_STANDARD_HOLD;
            out.pusher_quota = 0u;
            break;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Primitive 6: Smart Tag Value, Clusters & Baiting (Kill Confirmed)
// ---------------------------------------------------------------------------
enum TagAction : uint8_t {
    TAG_IGNORE               = 0u,
    TAG_INSTANT_CLOSE_PICKUP = 1u,  // <=120 u safe tag at feet: grab immediately!
    TAG_RUN_PICKUP           = 2u,  // normal / jackpot tag run
    TAG_CLEAR_FIRST          = 3u,  // >250 u hot Killbox tag: clear/flash before stepping out
    TAG_BAIT_FROM_COVER      = 4u,  // Sniper/Camper/Marksman watches hot red tag from cover
    TAG_PRIORITY_BLUE_DENY   = 5u,  // Crunch-Time leader locking down friendly blue denies
};

struct TagInput {
    bool         enabled                 = false;
    bool         is_friendly_blue_tag    = false;
    float        dist_2d_u               = 9999.0f;
    float        delta_z_u               = 0.0f;
    bool         enemy_visible_on_screen = false;
    bool         in_hot_killbox          = false;
    uint32_t     tag_age_ms              = 5000u;
    int32_t      cluster_count           = 1;     // >=2 => multi-tag jackpot
    uint8_t      archetype_id            = ARCH_RIFLEMAN;
    SkillProfile skill{};
    TempoOut     tempo{};
};

struct TagOut {
    TagAction action         = TAG_IGNORE;
    float     priority_score = 0.0f;
};

inline TagOut eval_tag_value(const TagInput& in) noexcept {
    TagOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    // Locked Pitfall Guardrail: <= 120 u safe tag at feet -> NEVER pause or walk past!
#ifndef MODE_STRAT_MUTANT_KC_SKIPS_CLOSE_TAG
    const bool same_floor = (std::fabs(in.delta_z_u) <= kSameFloorMaxDzU);
    if (same_floor && in.dist_2d_u <= kKcCloseFloorDistU && !in.enemy_visible_on_screen) {
        out.action = TAG_INSTANT_CLOSE_PICKUP;
        out.priority_score = 100.0f;
        return out;
    }
#endif

    // Crunch-Time leader blue-deny lockdown
    const bool crunch_leading = (in.tempo.gear == TEMPO_CRUNCH_TIME) && (in.tempo.score_diff > 0);
    if (crunch_leading && in.is_friendly_blue_tag && in.dist_2d_u <= 450.0f && !in.in_hot_killbox) {
        out.action = TAG_PRIORITY_BLUE_DENY;
        out.priority_score = 85.0f;
        return out;
    }

    const float caution_iq = curve3(in.skill.game_sense, 0.10f, 0.55f, 0.95f);
    const bool hot_mid_tag = (in.dist_2d_u > kKcMidRangeDistU) &&
                             (in.in_hot_killbox || in.tag_age_ms < 3500u);

    // Hot mid/long-range tag (> 250 u): Rookie dives blindly; Legend/Unc clear or bait!
    if (hot_mid_tag && caution_iq >= 0.45f) {
        if (!in.is_friendly_blue_tag && is_sniper_or_camper(in.archetype_id)) {
            out.action = TAG_BAIT_FROM_COVER;
            out.priority_score = 65.0f + 8.0f * static_cast<float>(std::min(in.cluster_count, 4));
            return out;
        }
        out.action = TAG_CLEAR_FIRST;
        out.priority_score = 58.0f + 10.0f * static_cast<float>(std::min(in.cluster_count, 4));
        return out;
    }

    // Normal / multi-tag jackpot sweep
    float score = 40.0f + 18.0f * static_cast<float>(std::max(0, std::min(in.cluster_count, 5) - 1));
    if (is_bold_archetype(in.archetype_id) || in.archetype_id == ARCH_TEAMPLAYER) {
        score += 12.0f;
    }
    if (in.is_friendly_blue_tag && is_sniper_or_camper(in.archetype_id) && in.dist_2d_u <= 300.0f) {
        score += 10.0f;
    }
    score -= in.dist_2d_u * 0.03f;
    if (score > 10.0f) {
        out.action = TAG_RUN_PICKUP;
        out.priority_score = score;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Primitive 7: Gun Game Weapon-Tier Posture + Tier 18 Javelin + OIC 3-Life Flip
// ---------------------------------------------------------------------------
enum GunWeaponClass : uint8_t {
    WEAP_PISTOL           = 0u,
    WEAP_SMG              = 1u,
    WEAP_SHOTGUN          = 2u,
    WEAP_AR               = 3u,
    WEAP_LMG              = 4u,
    WEAP_SNIPER           = 5u,
    WEAP_LAUNCHER_JAVELIN = 6u,  // MW3 Gun Game Tier 18 finale!
};

enum GunOicPosture : uint8_t {
    POSTURE_NONE                 = 0u,
    POSTURE_GG_RACE_PUSH         = 1u,
    POSTURE_GG_JAVELIN_SEEK_SKY  = 2u,  // indoors: move to open sky first (NEVER ceiling-suicide!)
    POSTURE_GG_JAVELIN_LOCK_ADS  = 3u,  // outdoors at >=360 u: hold ~2 s ADS ground-lock
    POSTURE_GG_KNIFE_DEMOTE      = 4u,  // bold/troll bot knife-demoting Gun Game leader
    POSTURE_OIC_LOADED_DUEL      = 5u,  // >=1 bullet: quiet patient 1-shot duel
    POSTURE_OIC_EMPTY_KNIFE_RUSH = 6u,  // 0 bullets: tight-interior knife ambush / flank rush
};

struct GunOicInput {
    bool           enabled             = false;
    ModeId         mode                = MODE_GUN;
    uint8_t        archetype_id        = ARCH_RIFLEMAN;
    SkillProfile   skill{};
    // Gun Game fields
    uint8_t        gun_tier            = 1u;     // 1..18 (18 = Javelin)
    GunWeaponClass weapon_class        = WEAP_AR;
    bool           has_open_sky        = true;   // from .bsk1 roof bit / trace
    float          dist_to_target_u    = 600.0f;
    bool           target_is_leader    = false;
    // OIC fields
    int32_t        oic_lives_left      = 3;      // personal remaining lives (3 -> 2 -> 1)
    int32_t        oic_ammo            = 1;      // personal bullets in clip
};

struct GunOicOut {
    GunOicPosture posture               = POSTURE_NONE;
    float         preferred_range_u     = 650.0f;
    float         anti_camp_mult        = 1.0f;
    bool          javelin_ground_lock   = false;
    bool          forbid_secondary_swap = false;
    bool          forbid_indoor_fire    = false;
    uint32_t      lock_hold_ms          = 0u;
    float         life_scarcity         = 0.0f;  // OIC 3->2->1 scarcity [0..1]
    bool          prefer_tight_interior = false;
    bool          seek_melee            = false;
};

inline GunOicOut eval_gun_and_oic(const GunOicInput& in) noexcept {
    GunOicOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif

    // --- Gun Game ---
    if (in.mode == MODE_GUN) {
        out.anti_camp_mult = curve3(in.skill.habits, 1.30f, 1.65f, 1.95f);

        // Tier 18 Javelin Finale — Competence Floor applies to ALL tiers including Rookie!
        if (in.gun_tier >= 18u || in.weapon_class == WEAP_LAUNCHER_JAVELIN) {
#ifdef MODE_STRAT_MUTANT_GG_JAVELIN_INDOOR_SUICIDE
            out.posture = POSTURE_GG_JAVELIN_LOCK_ADS;
            out.forbid_indoor_fire = false;
            out.forbid_secondary_swap = false;
            return out;
#else
            out.javelin_ground_lock = true;
            out.forbid_secondary_swap = true;  // no secondary exists in Gun Game!
            out.forbid_indoor_fire = true;     // NEVER ceiling-suicide indoors!
            out.preferred_range_u = 850.0f;
            out.lock_hold_ms = kJavelinLockHoldMs;
            if (in.dist_to_target_u < 0.0f) {
#ifdef MODE_STRAT_MUTANT_GG_JAVELIN_FREEZES_NO_TARGET
                out.posture = !in.has_open_sky ? POSTURE_GG_JAVELIN_SEEK_SKY : POSTURE_GG_JAVELIN_LOCK_ADS;
#else
                // No live target: roam normally so Javelin bots never freeze seeking sky or locking empty ground!
                out.posture = POSTURE_GG_RACE_PUSH;
#endif
            } else if (in.dist_to_target_u < kJavelinMinStandoffU) {
                // Close live target (< 320 u): melee/hip-rush instead of seeking sky!
                out.posture = POSTURE_GG_KNIFE_DEMOTE;
                out.seek_melee = true;
                out.preferred_range_u = 80.0f;
            } else if (!in.has_open_sky) {
                out.posture = POSTURE_GG_JAVELIN_SEEK_SKY;
            } else {
                out.posture = POSTURE_GG_JAVELIN_LOCK_ADS;
            }
            return out;
#endif
        }

        // Bold/troll personalities occasionally knife-demote the Gun Game leader up close
        if (in.target_is_leader && in.dist_to_target_u >= 0.0f && in.dist_to_target_u <= 240.0f &&
            is_troll_archetype(in.archetype_id)) {
            out.posture = POSTURE_GG_KNIFE_DEMOTE;
            out.seek_melee = true;
            out.preferred_range_u = 80.0f;
            return out;
        }

        // Weapon-tier engagement range adaptation (tighter spacing at higher Game Sense)
        const float discipline = curve3(in.skill.game_sense, 0.45f, 0.78f, 1.00f);
        float ideal = 650.0f;
        switch (in.weapon_class) {
            case WEAP_SHOTGUN: ideal = 260.0f; break;
            case WEAP_PISTOL:  ideal = 380.0f; break;
            case WEAP_SMG:     ideal = 440.0f; break;
            case WEAP_AR:      ideal = 720.0f; break;
            case WEAP_LMG:     ideal = 820.0f; break;
            case WEAP_SNIPER:  ideal = 1150.0f; break;
            default:           ideal = 650.0f; break;
        }
        out.preferred_range_u = 650.0f + (ideal - 650.0f) * discipline;
        out.posture = POSTURE_GG_RACE_PUSH;
        return out;
    }

    // --- One in the Chamber (Personal 3-Life Scarcity + Instant Loaded/Empty Flip) ---
    if (in.mode == MODE_OIC) {
        const float base_scarcity = (in.oic_lives_left <= 1) ? 1.00f
                                  : ((in.oic_lives_left == 2) ? 0.60f : 0.25f);
        out.life_scarcity = clampf(base_scarcity * curve3(in.skill.game_sense, 0.55f, 0.90f, 1.15f), 0.15f, 1.0f);

        if (in.oic_ammo <= 0) {
            // Competence Floor: even Rookie knows to knife when out of bullets!
            out.posture = POSTURE_OIC_EMPTY_KNIFE_RUSH;
            out.prefer_tight_interior = true;
            out.seek_melee = true;
            out.preferred_range_u = 80.0f;
        } else {
            out.posture = POSTURE_OIC_LOADED_DUEL;
            out.preferred_range_u = 520.0f + 240.0f * out.life_scarcity;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Primitive 8: Infected 8 s Draft, Sightline+Space Fortresses & Honest Swarm
// ---------------------------------------------------------------------------
enum InfectPhase : uint8_t {
    INFECT_PRE_DRAFT       = 0u,  // 0-8 s countdown before First Infected flips
    INFECT_MAIN_SIEGE      = 1u,  // standard survivors vs growing horde (ZERO wallhack!)
    INFECT_LAST_MAN_UAV    = 2u,  // stock MW3 real Final-Survivor UAV active -> 17-bot swarm!
};

enum InfectAction : uint8_t {
    INFECT_NONE                   = 0u,
    INFECT_DRAFT_RALLY            = 1u,  // 8 s draft: sprint to holds with nervous spacing
    INFECT_SURVIVOR_FORTRESS_HOLD = 2u,  // 1-2 sightline+space group fortresses
    INFECT_SURVIVOR_ROAM_KITE     = 3u,  // bold Rusher/Sweat/Rambo roamers
    INFECT_SURVIVOR_KITE_BACKPEDAL= 4u,  // breached: backpedal ONLY along safe ground!
    INFECT_SURVIVOR_STAND_FIGHT   = 5u,  // breached with cliff/drop behind: stand & shoot, NEVER jump off!
    INFECT_HORDE_HONEST_HUNT      = 6u,  // honest Belief/gunfire/sighting hunt (no wallhack!)
    INFECT_HORDE_LMS_SWARM        = 7u,  // Final-Survivor UAV: multi-door/window swarm + Throwing Knives
};

struct FortressCandidate {
    uint8_t zone              = kNoZone;
    float   floor_area_squ    = 0.0f;   // must be >= kMinFortressAreaSqU (rejects dead-end closets!)
    float   max_sightline_u   = 0.0f;   // must be >= kMinFortressSightlineU
    float   choke_score_01    = 0.0f;   // [0..1] defensible entry choke score
    int32_t friendly_count    = 0;      // rallies into 1-2 classic group fortresses
};

struct InfectedInput {
    bool                    enabled                 = false;
    InfectPhase             phase                   = INFECT_MAIN_SIEGE;
    bool                    is_infected             = false;
    uint8_t                 archetype_id            = ARCH_RIFLEMAN;
    SkillProfile            skill{};
    // Survivor breach & safe-ground state
    float                   nearest_infected_dist_u = 9999.0f;
    bool                    has_safe_ground_retreat = true;   // false if rooftop edge / drop behind!
    // Preset kit honesty (stock Infected gives no Trophy Systems)
    bool                    preset_has_mine         = true;
    // Infected TI drop context
    bool                    ti_in_survivor_sight    = false;
    bool                    ti_behind_cover         = true;
    float                   ti_dist_to_front_u      = 450.0f;
    // Fortress candidates
    const FortressCandidate* fortresses             = nullptr;
    size_t                  fortress_count          = 0u;
    // Infected anti-turtle: deterministic draft/siege split & settled-defender stability
    uint8_t                 bot_slot                = 0u;      // slot bucket for splitting across top 2-3 fortresses
    uint8_t                 my_zone                 = kNoZone; // current zone (protects settled defenders #1..#5)
    int32_t                 settled_zone_rank       = -1;      // 0-based rank among living survivors inside my_zone (-1 if not inside)
};

struct InfectedOut {
    InfectAction action                     = INFECT_NONE;
    uint8_t      fortress_zone              = kNoZone;
    float        draft_spacing_u            = 0.0f;
    bool         forbid_role_override_deafen= true;   // retires role_override=1 on survivors
    bool         allow_gsc_wallhack         = false;  // retires infect_rush_goal() permanently!
    bool         prefer_throwing_knife      = false;
    bool         drop_ti_now                = false;
    bool         use_preset_mine            = false;
};

inline InfectedOut eval_infected(const InfectedInput& in) noexcept {
    InfectedOut out{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!in.enabled) return out;
#endif
    out.forbid_role_override_deafen = true;
    out.allow_gsc_wallhack = false;

    // Rank up to top 3 legal fortresses by base defensibility (sightline + choke + usable floor area).
    uint8_t top_zones[3] = {kNoZone, kNoZone, kNoZone};
    float   top_base[3]  = {-1e9f, -1e9f, -1e9f};
    size_t  n_top = 0u;
    for (size_t i = 0u; i < in.fortress_count && in.fortresses; ++i) {
        const FortressCandidate& f = in.fortresses[i];
#ifndef MODE_STRAT_MUTANT_INFECT_CLOSET_OR_CLIFF
        if (f.floor_area_squ < kMinFortressAreaSqU || f.max_sightline_u < kMinFortressSightlineU) {
            continue;  // reject tiny dead-end closets!
        }
#endif
        const float base_s = f.max_sightline_u * 0.002f + f.choke_score_01 * 2.2f +
                             std::min(f.floor_area_squ, 140000.0f) * 0.000012f;
        size_t pos = n_top;
        while (pos > 0u && base_s > top_base[pos - 1u]) {
            if (pos < 3u) {
                top_base[pos] = top_base[pos - 1u];
                top_zones[pos] = top_zones[pos - 1u];
            }
            --pos;
        }
        if (pos < 3u) {
            top_base[pos] = base_s;
            top_zones[pos] = f.zone;
            if (n_top < 3u) ++n_top;
        }
    }

    // Peak #1: 8-second pre-draft tension — split deterministically across top 2-3 legal fortresses
    // (~5 survivors per fortress instead of sending all 18 to Fortress #1!).
    if (in.phase == INFECT_PRE_DRAFT) {
        out.action = INFECT_DRAFT_RALLY;
        out.draft_spacing_u = kInfectDraftSpacingU;
        if (n_top > 0u) {
#ifdef MODE_STRAT_MUTANT_INFECT_ALL_SINGLE_FORTRESS
            out.fortress_zone = top_zones[0];
#else
            out.fortress_zone = top_zones[static_cast<size_t>(in.bot_slot) % n_top];
#endif
        }
        return out;
    }

    const float iq = curve3(in.skill.game_sense, 0.15f, 0.60f, 0.95f);

    // --- Survivor side ---
    if (!in.is_infected) {
        out.use_preset_mine = in.preset_has_mine;

        // Safe-ground breach kiting guardrail!
        if (in.nearest_infected_dist_u <= kInfectBreachDistU) {
#ifdef MODE_STRAT_MUTANT_INFECT_CLOSET_OR_CLIFF
            out.action = INFECT_SURVIVOR_KITE_BACKPEDAL;  // bad mutant: kites off cliff!
            return out;
#else
            out.action = in.has_safe_ground_retreat ? INFECT_SURVIVOR_KITE_BACKPEDAL
                                                    : INFECT_SURVIVOR_STAND_FIGHT;
            return out;
#endif
        }

        // Bold roamers kite/roam; Rookie scatters more
        const bool is_roamer = (in.archetype_id == ARCH_RUSHER || in.archetype_id == ARCH_SWEAT ||
                                in.archetype_id == ARCH_RAMBO);
        if (is_roamer && iq >= 0.40f) {
            out.action = INFECT_SURVIVOR_ROAM_KITE;
            return out;
        }

        // Score defensible fortresses across top 2-3 legal zones:
        // - Soft rally bonus up to 4 teammates + small slot-affinity nudge (matches draft split -> 0 t=8s stampede!)
        // - Crowd-overflow penalty (>=5 teammates) ONLY on unsettled bots or #6+ overflow (settled_zone_rank >= 5)
        //   so settled defenders (#1..#5) hold their post cleanly instead of ping-ponging across the map!
        const uint8_t preferred_draft_z = (n_top > 0u)
            ? top_zones[static_cast<size_t>(in.bot_slot) % n_top]
            : kNoZone;
        float best_score = -1e9f;
        uint8_t best_zone = kNoZone;
        for (size_t i = 0u; i < in.fortress_count && in.fortresses; ++i) {
            const FortressCandidate& f = in.fortresses[i];
#ifndef MODE_STRAT_MUTANT_INFECT_CLOSET_OR_CLIFF
            if (f.floor_area_squ < kMinFortressAreaSqU || f.max_sightline_u < kMinFortressSightlineU) {
                continue;  // reject tiny dead-end closets!
            }
#endif
            const bool settled_here = (in.my_zone == f.zone && in.settled_zone_rank >= 0 && in.settled_zone_rank < 5);
            const float rally_bonus = std::min(static_cast<float>(f.friendly_count), 4.0f) * (0.35f * iq);
            const float draft_keep = (f.zone == preferred_draft_z) ? 0.35f : 0.0f;
            const float settled_keep = settled_here ? 1.20f : 0.0f;
            float overflow_pen = 0.0f;
#ifndef MODE_STRAT_MUTANT_INFECT_ALL_SINGLE_FORTRESS
            if (!settled_here && f.friendly_count >= 5) {
                overflow_pen = 3.5f + 0.8f * static_cast<float>(f.friendly_count - 4);
            }
#endif
            const float s = f.max_sightline_u * 0.002f + f.choke_score_01 * 2.2f +
                            std::min(f.floor_area_squ, 140000.0f) * 0.000012f +
                            rally_bonus + draft_keep + settled_keep - overflow_pen;
            if (s > best_score) {
                best_score = s;
                best_zone = f.zone;
            }
        }
        out.fortress_zone = best_zone;
        out.draft_spacing_u = kInfectDraftSpacingU;
        out.action = (best_zone != kNoZone) ? INFECT_SURVIVOR_FORTRESS_HOLD : INFECT_SURVIVOR_ROAM_KITE;
        return out;
    }

    // --- Infected Horde side (ZERO wallhack; honest Belief until real Final-Survivor UAV!) ---
    out.action = (in.phase == INFECT_LAST_MAN_UAV) ? INFECT_HORDE_LMS_SWARM : INFECT_HORDE_HONEST_HUNT;
    out.prefer_throwing_knife = (in.phase == INFECT_LAST_MAN_UAV) || (iq >= 0.60f);

    // Covered Tactical Insertion placement (never blind timer in survivor sightlines!)
    const bool good_ti_dist = (in.ti_dist_to_front_u >= 220.0f && in.ti_dist_to_front_u <= 900.0f);
    if (good_ti_dist) {
        if (iq >= 0.45f) {
            out.drop_ti_now = in.ti_behind_cover && !in.ti_in_survivor_sight;
        } else {
            // Rookie drops looser TIs, still never directly inside active survivor firing line
            out.drop_ti_now = !in.ti_in_survivor_sight;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Lightweight Mode Loadout Nudges, Objective Killstreak Bias & Rare Banter
// ---------------------------------------------------------------------------
struct ModeLoadoutNudge {
    float trophy_mult        = 1.0f;
    float smoke_mult         = 1.0f;
    float blast_shield_mult  = 1.0f;
    float dead_silence_mult  = 1.0f;
    float sitrep_mult        = 1.0f;
    float riot_shield_mult   = 1.0f;
    bool  skip_kill_streaks  = false;  // Drop Zone: only crate streaks exist!
};

inline ModeLoadoutNudge eval_mode_loadout_nudge(bool enabled, ModeId mode,
                                                bool riot_shields_allowed) noexcept {
    ModeLoadoutNudge n{};
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!enabled) return n;
#else
    (void)enabled;
#endif
    switch (mode) {
        case MODE_DOM:
        case MODE_KOTH:
        case MODE_DD:
#ifdef BOTNAV_GAME_T4
        case MODE_TWAR:
#endif
            n.trophy_mult = 1.65f;
            n.smoke_mult = 1.45f;
            n.blast_shield_mult = 1.55f;
            break;
        case MODE_GRND:
            n.trophy_mult = 1.85f;
            n.smoke_mult = 1.60f;
            n.blast_shield_mult = 1.70f;
            n.riot_shield_mult = riot_shields_allowed ? 1.50f : 0.0f;
            n.skip_kill_streaks = true;
            break;
        case MODE_SD:
            n.dead_silence_mult = 1.75f;
            n.sitrep_mult = 1.55f;
            n.smoke_mult = 1.40f;
            break;
        default:
            break;
    }
    if (!riot_shields_allowed) n.riot_shield_mult = 0.0f;
    return n;
}

enum StreakObjKind : uint8_t {
    STREAK_OBJ_NONE            = 0u,
    STREAK_OBJ_FLASHING_FLAG   = 1u,
    STREAK_OBJ_CONTESTED_HILL  = 2u,
    STREAK_OBJ_PLANTED_BOMB    = 3u,
    STREAK_OBJ_EXPOSED_CARRIER = 4u,  // strictly from public ping + open sky
};

inline float eval_streak_obj_bias(bool enabled, StreakObjKind kind, bool open_sky) noexcept {
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!enabled) return 0.0f;
#else
    (void)enabled;
#endif
    if (!open_sky) return 0.0f;
    switch (kind) {
        case STREAK_OBJ_FLASHING_FLAG:   return 1.45f;
        case STREAK_OBJ_CONTESTED_HILL:  return 1.60f;
        case STREAK_OBJ_PLANTED_BOMB:    return 1.55f;
        case STREAK_OBJ_EXPOSED_CARRIER: return 1.35f;
        default:                         return 0.0f;
    }
}

enum ModeBanterKind : uint8_t {
    MODE_BANTER_NONE          = 0u,
    MODE_BANTER_DOM_HOLD_TWO  = 1u,  // "hold two flags, don't flip"
    MODE_BANTER_CTF_STANDOFF  = 2u,  // "our flag's gone, protect carrier"
    MODE_BANTER_HQ_FLOOD      = 3u,  // "flood the HQ!"
    MODE_BANTER_INFECT_LMS    = 4u,  // "last survivor!"
};

inline ModeBanterKind pick_mode_banter(bool enabled, ModeBanterKind candidate,
                                       uint32_t now_ms, uint32_t& last_banter_ms) noexcept {
#ifndef MODE_STRAT_MUTANT_ACTIVE_WHEN_OFF
    if (!enabled) return MODE_BANTER_NONE;
#else
    (void)enabled;
#endif
    if (candidate == MODE_BANTER_NONE) return MODE_BANTER_NONE;
    if (last_banter_ms != 0u && (now_ms - last_banter_ms) < kModeBanterCooldownMs) {
        return MODE_BANTER_NONE;
    }
    last_banter_ms = now_ms;
    return candidate;
}

}  // namespace botmode
