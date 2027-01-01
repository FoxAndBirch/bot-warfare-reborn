#pragma once
#include "hal/game_traits.hpp"
// botnav_buddy.hpp -- Pure Core: Event-Driven Buddy Teamwork
// .
//
// Pure engine-free C++20, zero Windows/IW5 headers, zero heap allocations on hot path,
// pure LF, MSVC /O2 /W4 /WX /std:c++20 /arch:SSE2, float32 x87check-clean arithmetic.
//
// Gated OFF behind bots_buddy_pairs=0 (and bots_buddy_human=1 when pairs enabled).
// Enforced structural invariants:
//   - Teambased non-Infected modes ONLY (!is_teambased || mode == MODE_INFECT -> OFF).
//   - Zero peacetime conga lines: route_split stays active outside the 3 event-driven moments.
//   - Hard cap of 2: strictly (leader, wingman/overwatch) — never 3+ bots chained.
//   - Graph walk-time + same-floor gating everywhere: walk_time_ds <= 25 (2.5 s) AND |dz| <= 72 u.
//   - Three event-driven moments:
//       (1) Objective Overwatch: 220-450 u offset cover node watching danger doorway during
//           S&D/Sab plant/defuse or Dom/HQ/Drop Zone cap.
//       (2) 4-Second Belief-Only Trade Swing: nearest free teammate within 2.5 s walk / same floor
//           swings gun-up via Belief slot_prob_at (never wallhack!) + KC post-trade tag boost <= 220 u.
//       (3) Role-Fixed Killbox Breaches: archetype entry_score ordering (replaces slot-order
//           count_lower_breach_partners() & 1, zero dependency on quarantined bots_breach_wait).
//   - Stealth-Safe Human Wingman: max 1 friendly supportive bot, 180 u bubble + instant doorway yield,
//     NEVER attaches during roam if human runs Assassin (perks1 & 0x10), Dead Silence (perks0 & 0x20000000),
//     or Silencer; emits avenger-voiced buddy_covered_human banter for human saves/trades ONLY
//     (leaving GSC's victim-voiced bot-to-bot trade_thanks untouched).

#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botbuddy {

constexpr uint32_t kMaxSlots             = static_cast<uint32_t>(botnav::hal::GameTraits::kMaxClients);
constexpr uint8_t  kNoZone               = 0xFFu;
constexpr uint16_t kWalkUnreachable      = 0xFFFFu;
constexpr uint16_t kMaxWalkTimeDs        = 25u;      // <= 2.5 s real walkable path
constexpr float    kMaxFloorDeltaZ       = 72.0f;    // same floor |dz| <= 72 u
constexpr float    kObjCoverMinDistU     = 220.0f;   // 220-450 u offset cover (never stack on leader)
constexpr float    kObjCoverMaxDistU     = 450.0f;
constexpr float    kBotBubbleU           = 140.0f;   // minimum personal-space bubble for bot leader
constexpr float    kHumanBubbleU         = 180.0f;   // minimum personal-space bubble for human leader
constexpr float    kDoorwayYieldPadU     = 40.0f;
constexpr float    kKcPostTradeDistU     = 220.0f;   // KC post-trade tag pickup boost radius
constexpr uint32_t kObjCoverTtlMs        = 15000u;   // hard 15 s max TTL for Objective Overwatch
constexpr uint32_t kLoudPushTtlMs        = 15000u;   // hard 15 s max TTL for Human Loud Push
constexpr uint32_t kTradeTtlMs           = 4000u;    // hard 4 s TTL for Belief-Only Trade Swing
constexpr uint32_t kRepairCooldownMs     = 15000u;   // 15 s re-pair cooldown between same two slots
constexpr uint32_t kBanterCooldownMs     = 30000u;   // 30 s cooldown on buddy_covered_human banter
constexpr float    kBanterChance         = 0.35f;    // 35% chance on human trade/save
constexpr int32_t  kHeavyDamageMin       = 45;       // heavy damage trigger for Trade Swing
constexpr uint32_t kKcPostTradeWindowMs  = 2500u;    // fresh post-trade window for KC tag boost

// Per-game PlayerSnap stealth perk masks (sourced from GameTraits::EarPerks)
constexpr uint32_t kPerkDeadSilenceMask  = botnav::hal::GameTraits::EarPerks::kDeadSilence;
constexpr uint32_t kPerkAssassinMask     = botnav::hal::GameTraits::EarPerks::kAssassin;

// Unified 20-archetype IDs (matching botbrain::ArchetypeId / botbody 0..19)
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

enum ModeKind : uint8_t {
    MODE_TDM     = 0u,
    MODE_KC      = 1u,
    MODE_DOM     = 2u,
    MODE_HQ      = 3u,
    MODE_DZ      = 4u,
    MODE_SD      = 5u,
    MODE_SAB     = 6u,
    MODE_DEM     = 7u,
    MODE_CTF     = 8u,
    MODE_FFA     = 9u,
    MODE_GUNGAME = 10u,
    MODE_OIC     = 11u,
    MODE_INFECT  = 12u,
#ifdef BOTNAV_GAME_T4
    MODE_TWAR    = 13u,
#endif
};

enum BuddyRole : uint8_t {
    ROLE_NONE      = 0u,
    ROLE_LEADER    = 1u,
    ROLE_WINGMAN   = 2u,
    ROLE_OVERWATCH = 3u,  // sniper / marksman ranged sightline cover only
};

enum BuddyReason : uint8_t {
    REASON_NONE            = 0u,
    REASON_OBJ_COVER       = 1u,
    REASON_TRADE_SWING     = 2u,
    REASON_BREACH          = 3u,
    REASON_HUMAN_LOUD_PUSH = 4u,
    REASON_LANE_PAIR       = 5u,  // Pure 3D proximity + compatible-heading pair (zero 2D lanes)
};

enum BreachRole : uint8_t {
    BREACH_ROLE_POINTMAN        = 0u,  // standing point-man entry
    BREACH_ROLE_COVER           = 1u,  // crouched cover / overwatch
    BREACH_ROLE_SNIPER_OVERWATCH= 2u,  // sniper ranged overwatch
};

enum BuddyBanterKind : uint8_t {
    BANTER_NONE                = 0u,
    BANTER_BUDDY_COVERED_HUMAN = 1u,  // avenger-voiced pool for D4 pulse() queue
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

// Per-team REASON_LANE_PAIR cap ([0]=Axis team==1, [1]=Allies team==2).
// Default {0, 0} keeps legacy callers bit-identical; operator=(int) sets both teams symmetrically.
struct LanePairCap {
    uint8_t team[2] = {0u, 0u};

    constexpr LanePairCap() noexcept = default;
    constexpr LanePairCap(int both) noexcept : team{clamp_u8(both), clamp_u8(both)} {}
    constexpr LanePairCap(uint8_t axis, uint8_t allies) noexcept : team{axis, allies} {}

    static constexpr uint8_t clamp_u8(int v) noexcept {
        return (v <= 0) ? 0u : ((v > 255) ? 255u : static_cast<uint8_t>(v));
    }

    constexpr LanePairCap& operator=(int both) noexcept {
        const uint8_t c = clamp_u8(both);
        team[0] = c;
        team[1] = c;
        return *this;
    }

    constexpr uint8_t& operator[](size_t idx) noexcept { return team[idx & 1u]; }
    constexpr uint8_t  operator[](size_t idx) const noexcept { return team[idx & 1u]; }

    constexpr int for_team(int team_id) const noexcept {
        if (team_id == 1) return static_cast<int>(team[0]);
        if (team_id == 2) return static_cast<int>(team[1]);
        return static_cast<int>(team[0] > team[1] ? team[0] : team[1]);
    }

    constexpr bool any_enabled() const noexcept { return team[0] > 0u || team[1] > 0u; }
};

struct BuddyConfig {
    bool        buddy_pairs_enabled = false;  // bots_buddy_pairs (default 0 OFF)
    bool        buddy_human_enabled = true;   // bots_buddy_human (default 1 when pairs ON)
    bool        is_teambased = true;
    ModeKind    mode = MODE_TDM;
    bool        skill_scaling_enabled = false; // Difficulty v3.2 curve3 trade_delay/rate & overwatch_rate (OFF by default)
    LanePairCap lane_pair_cap{};              // per-team REASON_LANE_PAIR cap ([0]=Axis, [1]=Allies; 0=off/legacy)

    constexpr void set_lane_pair_caps(uint8_t axis_cap, uint8_t allies_cap) noexcept {
        lane_pair_cap[0] = axis_cap;
        lane_pair_cap[1] = allies_cap;
    }

    constexpr int lane_pair_cap_for_team(int team_id) const noexcept {
        return lane_pair_cap.for_team(team_id);
    }
};

// Compact per-slot BuddyLink matching Sec 3.2 (zero heap allocs)
struct BuddyLink {
    int8_t   buddy_ent = -1;           // partner slot (0..17, may be human if leader)
    uint8_t  buddy_role = ROLE_NONE;   // 0=none, 1=leader, 2=wingman, 3=overwatch
    uint8_t  buddy_reason = REASON_NONE;
    uint32_t buddy_until_ms = 0u;      // hard breakoff deadline
    uint32_t trade_start_ms = 0u;      // earliest now_ms for Trade Swing activation (curve3 trade_delay_ms)
    int8_t   buddy_trade_killer = -1;  // enemy ent (queried ONLY via Belief, never wallhack!)
    uint8_t  buddy_trade_zone = kNoZone;
    int8_t   buddy_last_ent = -1;      // prevents instant re-pair
    uint32_t buddy_cd_until_ms = 0u;   // 15 s re-pair cooldown (12 s for REASON_LANE_PAIR)
    uint32_t trade_done_ms = 0u;       // timestamp of completed trade for KC post-trade tag boost
    uint8_t  trade_done_zone = kNoZone;
    Vec3f    trade_done_pos{};
    uint32_t last_banter_ms = 0u;      // 30 s cooldown for buddy_covered_human
    uint32_t leader_stopped_since_ms = 0u;  // break REASON_LANE_PAIR if leader stops > 2.5 s
};

struct SlotSnap {
    int32_t  ent = -1;
    bool     active = false;
    bool     alive = false;
    bool     is_human = false;
    int32_t  team = 0;
    uint8_t  archetype_id = ARCH_RIFLEMAN;
    uint8_t  zone = kNoZone;
    Vec3f    origin{};
    float    view_yaw = 0.0f;
    bool     is_sniper = false;
    bool     doing_objective = false;  // S&D/Sab plant/defuse or Dom/HQ/DZ cap
    uint8_t  obj_zone = kNoZone;
    bool     loud_pushing = false;     // human pushing loud lane/objective
    // Stealth inspection fields (human only; ignored for bots):
    uint32_t perks0 = 0u;
    uint32_t perks1 = 0u;
    bool     is_silenced = false;
    bool     is_stopped = false;
    bool     is_backing_up = false;
    bool     in_doorway = false;
    // Difficulty v3.2 curve3 game_sense scaling (used only when cfg.skill_scaling_enabled == true)
    float    game_sense_0_100 = 50.0f;
    bool     calm_feet = false;
    float    buddy_roll_0_1 = 0.0f;
    // pure 3D REASON_LANE_PAIR fields (zero 2D coordinate lanes)
    uint8_t  target_zone = kNoZone;
    float    entry_score = 0.0f;
    bool     stationary_hold = false;
    bool     retreating = false;
};

struct GraphCallbacks {
    // Returns walkable graph travel time in deciseconds (1 ds = 0.1 s), or kWalkUnreachable (0xFFFF).
    uint16_t (*walk_time_ds)(uint8_t from_zone, uint8_t to_zone, void* user) = nullptr;
    void* user = nullptr;
};

struct BeliefCallbacks {
    // Strictly Belief-only killer zone query (wraps belief_->slot_prob_at; NEVER ground-truth coords!).
    // Returns zone with highest non-zero belief probability for killer_ent, or kNoZone if unseen.
    uint8_t (*best_killer_zone)(int32_t observer_ent, int32_t killer_ent,
                                float* out_prob, void* user) = nullptr;
    void* user = nullptr;
};

struct CoverNodeCandidate {
    uint8_t zone = kNoZone;
    Vec3f   pos{};
    float   threat_approach_prob = 0.0f;  // [0..1] Belief probability on approach watched by this node
    bool    watches_danger_doorway = false;
    bool    is_ranged_sightline = false;  // preferred by ROLE_OVERWATCH (sniper/marksman)
    bool    has_cover = true;
};

struct OverwatchNodeOut {
    bool    found = false;
    int32_t best_index = -1;
    uint8_t zone = kNoZone;
    Vec3f   pos{};
    float   dist_to_leader_u = 0.0f;
    float   intent_score = 0.0f;  // ~74..82 per plan Sec 3.4.1
};

struct TradeSwingOut {
    bool     active = false;
    int32_t  killer_ent = -1;
    uint8_t  target_zone = kNoZone;
    bool     used_fallback_zone = false;  // true when killer unseen in Belief -> teammate death/damage zone
    bool     pushing = false;             // FightLegs li.pushing = true
    uint8_t  pace = 0u;                   // pace = 2 (gun-up swing)
    float    intent_score = 0.0f;         // ~84 per plan Sec 3.4.2
    uint32_t remaining_ms = 0u;
};

struct BreachCandidate {
    int32_t ent = -1;
    bool    is_sniper = false;
    bool    is_breacher = false;
    float   lead = 0.5f;         // [0..1] archetype lead trait
    float   base_hunger = 50.0f; // [0..100] archetype base_hunger
};

struct BreachPairRoles {
    BreachRole role_a = BREACH_ROLE_POINTMAN;
    BreachRole role_b = BREACH_ROLE_COVER;
    int32_t    pointman_ent = -1;
    int32_t    support_ent = -1;
};

struct PersonalSpaceOut {
    bool  must_yield = false;
    bool  doorway_yield = false;
    Vec3f yield_pos{};
    float yield_yaw = 0.0f;
    float dist_2d_u = 0.0f;
};

struct KcTagCandidate {
    Vec3f pos{};
    bool  is_enemy_tag = true;  // true = confirm (red), false = deny (blue)
};

struct KcPostTradeOut {
    bool  boost_active = false;
    float score_boost = 0.0f;
    float dist_u = 0.0f;
};

struct BuddyBanterEvent {
    bool            emit = false;
    BuddyBanterKind kind = BANTER_NONE;
    int32_t         speaker_ent = -1;
    int32_t         human_ent = -1;
};

struct BuddyStats {
    uint64_t obj_overwatch_pairs = 0u;
    uint64_t trade_swing_pairs = 0u;
    uint64_t human_loud_pairs = 0u;
    uint64_t lane_pairs = 0u;
    uint64_t stealth_human_skips = 0u;
    uint64_t walk_or_floor_rejects = 0u;
    uint64_t pair_breakoffs = 0u;
    uint64_t human_banter_emitted = 0u;
};

namespace detail {

constexpr float kPi      = 3.14159265f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;

inline float dist2d(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    return std::sqrtf(dx * dx + dy * dy);
}

inline float dist3(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float dz = b.z - a.z;
    return std::sqrtf(dx * dx + dy * dy + dz * dz);
}

inline float wrap_180(float a) noexcept {
    while (a >= 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}

inline float yaw_deg_of(float dx, float dy) noexcept {
    return wrap_180(std::atan2f(dy, dx) * kRad2Deg);
}

}  // namespace detail

// ---- 1. Pure Mode, Archetype, Stealth, Distance & Breach Role Predicates ----

inline bool is_mode_eligible(const BuddyConfig& cfg) noexcept {
#ifndef BUDDY_MUTANT_ACTIVE_WHEN_OFF
    if (!cfg.buddy_pairs_enabled) return false;
#endif
#ifndef BUDDY_MUTANT_ALLOWS_FFA
    if (!cfg.is_teambased || cfg.mode == MODE_FFA || cfg.mode == MODE_GUNGAME || cfg.mode == MODE_OIC) {
        return false;
    }
#endif
#ifndef BUDDY_MUTANT_ALLOWS_INFECTED
    if (cfg.mode == MODE_INFECT) return false;
#endif
    return true;
}

inline bool is_objective_overwatch_mode(ModeKind mode) noexcept {
    return mode == MODE_DOM || mode == MODE_HQ || mode == MODE_DZ ||
           mode == MODE_SD || mode == MODE_SAB || mode == MODE_DEM
#ifdef BOTNAV_GAME_T4
           || mode == MODE_TWAR
#endif
           ;
}

inline bool is_overwatch_only_archetype(uint8_t arch) noexcept {
    return arch == ARCH_SNIPER || arch == ARCH_MARKSMAN;
}

inline bool is_lone_wolf_archetype(uint8_t arch) noexcept {
    return arch == ARCH_CAMPER || arch == ARCH_RAT || arch == ARCH_LURKER || arch == ARCH_RAMBO;
}

inline bool is_preferred_wingman_archetype(uint8_t arch) noexcept {
    return arch == ARCH_TEAMPLAYER || arch == ARCH_POINTMAN || arch == ARCH_COWARD ||
           arch == ARCH_RIFLEMAN || arch == ARCH_ACTUAL_BOT || arch == ARCH_DEMOLITIONIST;
}

// Sec 3.4.4: supportive bots eligible to adopt a human player as Leader
inline bool is_human_wingman_archetype(uint8_t arch) noexcept {
    return arch == ARCH_TEAMPLAYER || arch == ARCH_POINTMAN ||
           arch == ARCH_RIFLEMAN || arch == ARCH_COWARD;
}

inline int wingman_archetype_priority(uint8_t arch) noexcept {
    switch (arch) {
        case ARCH_TEAMPLAYER:    return 100;
        case ARCH_COWARD:        return 88;
        case ARCH_POINTMAN:      return 84;
        case ARCH_RIFLEMAN:      return 74;
        case ARCH_DEMOLITIONIST: return 70;
        case ARCH_ACTUAL_BOT:    return 65;
        case ARCH_SNIPER:        return 60;  // overwatch-only
        case ARCH_MARKSMAN:      return 60;  // overwatch-only
        default:                 return 40;
    }
}

// Sec 3.4.4 Hard Stealth Protection: Assassin, Dead Silence, OR Silencer!
inline bool is_human_stealth(uint32_t perks0, uint32_t perks1, bool is_silenced) noexcept {
    return ((perks0 & kPerkDeadSilenceMask) != 0u) ||
           ((perks1 & kPerkAssassinMask) != 0u) ||
           is_silenced;
}

inline bool is_human_stealth(const SlotSnap& s) noexcept {
    return is_human_stealth(s.perks0, s.perks1, s.is_silenced);
}

// Sec 3.1.3: Graph walk-time <= 25 ds (2.5 s) AND same-floor |dz| <= 72 u (NEVER raw 3D Euclidean!)
inline bool passes_walk_and_floor_gate(const Vec3f& a_pos, uint8_t a_zone,
                                       const Vec3f& b_pos, uint8_t b_zone,
                                       const GraphCallbacks& graph,
                                       uint16_t* out_walk_ds = nullptr) noexcept {
    const float dz = std::fabsf(a_pos.z - b_pos.z);
#ifndef BUDDY_MUTANT_IGNORES_FLOOR_DZ
    if (dz > kMaxFloorDeltaZ) return false;
#else
    (void)dz;
#endif
    uint16_t wds = kWalkUnreachable;
    if (a_zone == b_zone && a_zone != kNoZone) {
        wds = 0u;
    } else if (graph.walk_time_ds != nullptr && a_zone != kNoZone && b_zone != kNoZone) {
        wds = graph.walk_time_ds(a_zone, b_zone, graph.user);
    }
    if (out_walk_ds != nullptr) *out_walk_ds = wds;
#ifndef BUDDY_MUTANT_IGNORES_WALK_TIME
    if (wds == kWalkUnreachable || wds > kMaxWalkTimeDs) return false;
#endif
    return true;
}

// Sec 3.4.3 Role-Fixed Killbox Breaches (replaces slot-order count_lower_breach_partners() & 1;
// zero dependency on quarantined bots_breach_wait!).
inline float compute_breach_entry_score(const BreachCandidate& c) noexcept {
    return (c.is_sniper ? -100.0f : 0.0f) +
           (c.is_breacher ? 40.0f : 0.0f) +
           (c.lead * 30.0f) +
           (c.base_hunger * 0.3f);
}

inline BreachPairRoles assign_breach_roles(const BreachCandidate& a, const BreachCandidate& b) noexcept {
    BreachPairRoles out{};
#ifdef BUDDY_MUTANT_BREACH_SLOT_ORDER
    // Negative mutant: legacy slot-order assignment (puts low-slot Coward ahead of high-slot Rusher!)
    const bool a_leads = (a.ent <= b.ent);
#else
    const float sa = compute_breach_entry_score(a);
    const float sb = compute_breach_entry_score(b);
    bool a_leads = false;
    if (a.is_sniper && !b.is_sniper) {
        a_leads = false;
    } else if (!a.is_sniper && b.is_sniper) {
        a_leads = true;
    } else if (std::fabsf(sa - sb) > 1e-4f) {
        a_leads = (sa > sb);
    } else {
        a_leads = (a.ent <= b.ent);
    }
#endif
    if (a_leads) {
        out.role_a = a.is_sniper ? BREACH_ROLE_SNIPER_OVERWATCH : BREACH_ROLE_POINTMAN;
        out.role_b = b.is_sniper ? BREACH_ROLE_SNIPER_OVERWATCH : BREACH_ROLE_COVER;
        out.pointman_ent = a.ent;
        out.support_ent = b.ent;
    } else {
        out.role_b = b.is_sniper ? BREACH_ROLE_SNIPER_OVERWATCH : BREACH_ROLE_POINTMAN;
        out.role_a = a.is_sniper ? BREACH_ROLE_SNIPER_OVERWATCH : BREACH_ROLE_COVER;
        out.pointman_ent = b.ent;
        out.support_ent = a.ent;
    }
    return out;
}

// Sec 3.4.1 Objective Overwatch offset cover node selector (220-450 u away, same floor, <=25 ds walk, watches danger doorway).
inline OverwatchNodeOut select_overwatch_cover_node(const SlotSnap& wing, const SlotSnap& leader,
                                                    BuddyRole wing_role,
                                                    const CoverNodeCandidate* cands, uint32_t cand_count,
                                                    const GraphCallbacks& graph) noexcept {
    OverwatchNodeOut out{};
    if (cands == nullptr || cand_count == 0u) return out;

    float best_score = -1e9f;
    for (uint32_t i = 0u; i < cand_count; ++i) {
        const CoverNodeCandidate& c = cands[i];
        if (!c.has_cover) continue;
        const float d_lead = detail::dist2d(c.pos, leader.origin);
#ifndef BUDDY_MUTANT_OBJ_STACKS_ON_LEADER
        if (d_lead < kObjCoverMinDistU || d_lead > kObjCoverMaxDistU) continue;
#else
        if (d_lead > kObjCoverMaxDistU) continue;
#endif
        if (std::fabsf(c.pos.z - leader.origin.z) > kMaxFloorDeltaZ) continue;
        uint16_t wds = kWalkUnreachable;
        if (!passes_walk_and_floor_gate(wing.origin, wing.zone, c.pos, c.zone, graph, &wds)) continue;

        float score = 74.0f + 5.0f * c.threat_approach_prob;
        if (c.watches_danger_doorway) score += 3.0f;
        if (wing_role == ROLE_OVERWATCH && c.is_ranged_sightline) score += 2.0f;
        // Mild preference for sweet-spot ~320 u offset & short walk time
        score -= 0.005f * std::fabsf(d_lead - 320.0f);
        score -= 0.05f * static_cast<float>(wds);
#ifdef BUDDY_MUTANT_OBJ_STACKS_ON_LEADER
        // Negative mutant strongly prefers stacking right on top of the Leader!
        score += (d_lead < 120.0f) ? 40.0f : 0.0f;
#endif
        if (score > best_score) {
            best_score = score;
            out.found = true;
            out.best_index = static_cast<int32_t>(i);
            out.zone = c.zone;
            out.pos = c.pos;
            out.dist_to_leader_u = d_lead;
            out.intent_score = (score > 82.0f) ? 82.0f : (score < 74.0f ? 74.0f : score);
        }
    }
    return out;
}

// Sec 3.1.4 & 3.4.4 Personal-Space Bubble (180 u human / 140 u bot) & Instant Doorway Yield!
inline PersonalSpaceOut compute_personal_space_yield(const SlotSnap& wing, const SlotSnap& leader) noexcept {
    PersonalSpaceOut out{};
    const float d2 = detail::dist2d(wing.origin, leader.origin);
    out.dist_2d_u = d2;

#ifdef BUDDY_MUTANT_NO_HUMAN_BUBBLE_YIELD
    (void)wing;
    (void)leader;
    return out;
#else
    const float min_bubble = leader.is_human ? kHumanBubbleU : kBotBubbleU;
    const bool in_bubble = (d2 < min_bubble);
    const bool door_crowded = (wing.in_doorway || leader.in_doorway) &&
                              (d2 < min_bubble + kDoorwayYieldPadU) &&
                              (leader.is_stopped || leader.is_backing_up || in_bubble);
    if (!in_bubble && !door_crowded) return out;

    out.must_yield = true;
    out.doorway_yield = door_crowded;

    // Step away / laterally clear of Leader's facing or backing path
    const float dx = wing.origin.x - leader.origin.x;
    const float dy = wing.origin.y - leader.origin.y;
    float away_yaw = (dx * dx + dy * dy > 1.0f)
                         ? detail::yaw_deg_of(dx, dy)
                         : detail::wrap_180(leader.view_yaw + 90.0f);
    if (door_crowded) {
        // Lateral sidestep perpendicular to leader facing to clear the doorframe immediately!
        const float side_sign = (detail::wrap_180(away_yaw - leader.view_yaw) >= 0.0f) ? 90.0f : -90.0f;
        away_yaw = detail::wrap_180(leader.view_yaw + side_sign);
    }
    const float yr = away_yaw * detail::kDeg2Rad;
    const float step_u = (min_bubble - d2 > 64.0f) ? (min_bubble - d2 + 40.0f) : 96.0f;
    out.yield_yaw = away_yaw;
    out.yield_pos = Vec3f{
        wing.origin.x + std::cosf(yr) * step_u,
        wing.origin.y + std::sinf(yr) * step_u,
        wing.origin.z,
    };
    return out;
#endif
}

// Sec 3.4.2 Kill Confirmed post-trade tag pickup boost within 220 u (no live visible enemy!)
inline KcPostTradeOut compute_kc_post_trade_boost(const BuddyConfig& cfg,
                                                  const BuddyLink& link,
                                                  uint32_t now_ms,
                                                  bool has_visible_enemy,
                                                  const KcTagCandidate& tag) noexcept {
    KcPostTradeOut out{};
    if (!is_mode_eligible(cfg) || cfg.mode != MODE_KC || has_visible_enemy) return out;

    const bool active_trade = (link.buddy_reason == REASON_TRADE_SWING && now_ms < link.buddy_until_ms);
    const bool recent_trade = (link.trade_done_ms > 0u && now_ms >= link.trade_done_ms &&
                               (now_ms - link.trade_done_ms) <= kKcPostTradeWindowMs);
    if (!active_trade && !recent_trade) return out;

    const float dz = std::fabsf(tag.pos.z - link.trade_done_pos.z);
    if (dz > kMaxFloorDeltaZ) return out;
    const float d = detail::dist2d(tag.pos, link.trade_done_pos);
    out.dist_u = d;
    if (d > kKcPostTradeDistU) return out;

    out.boost_active = true;
    out.score_boost = tag.is_enemy_tag ? 28.0f : 22.0f;
    return out;
}

// ---- 2. Stateful Event-Driven Buddy Manager (zero heap allocs, 18 slots) ----
class BuddyManager {
public:
    BuddyManager() { on_map_init(); }

    void set_config(const BuddyConfig& cfg) noexcept { cfg_ = cfg; }
    const BuddyConfig& config() const noexcept { return cfg_; }
    const BuddyStats& stats() const noexcept { return stats_; }

    void on_map_init() noexcept {
        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            links_[i] = BuddyLink{};
        }
        stats_ = BuddyStats{};
    }

    void on_round() noexcept {
        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            links_[i] = BuddyLink{};
        }
    }

    void on_player_spawn(int32_t ent, uint32_t now_ms = 0u) noexcept {
        if (!valid_slot(ent)) return;
        break_pair(ent, now_ms, false);
        const uint32_t kept_banter = links_[ent].last_banter_ms;
        links_[ent] = BuddyLink{};
        links_[ent].last_banter_ms = kept_banter;
    }

    void on_player_disconnect(int32_t ent, uint32_t now_ms = 0u) noexcept {
        if (!valid_slot(ent)) return;
        break_pair(ent, now_ms, false);
        links_[ent] = BuddyLink{};
    }

    void on_team_swap(int32_t ent, uint32_t now_ms = 0u) noexcept {
        on_player_disconnect(ent, now_ms);
    }

    const BuddyLink& link_of(int32_t ent) const noexcept {
        static constexpr BuddyLink kEmpty{};
        return valid_slot(ent) ? links_[ent] : kEmpty;
    }

    // Sec 2: route_split runs untouched 95% of the match; temporarily suppressed ONLY during an active event pair!
    // REASON_LANE_PAIR: only the Wingman pauses independent route_split; Leader keeps full Splitter flanking!
    bool should_pause_route_split(int32_t ent, uint32_t now_ms) const noexcept {
        if (!is_mode_eligible(cfg_) || !valid_slot(ent)) return false;
        const BuddyLink& l = links_[ent];
        if (l.buddy_role == ROLE_NONE || l.buddy_reason == REASON_NONE || now_ms >= l.buddy_until_ms) return false;
        if (l.buddy_reason == REASON_LANE_PAIR) return l.buddy_role == ROLE_WINGMAN;
        return true;
    }

    // Periodic 50 ms / team tick: expire deadlines, break invalid links, run Objective Overwatch & Loud Human Push!
    void tick_team(uint32_t now_ms, const SlotSnap* snaps, uint32_t snap_count,
                   const GraphCallbacks& graph) noexcept {
        if (!is_mode_eligible(cfg_)) {
            for (uint32_t i = 0u; i < kMaxSlots; ++i) {
                if (links_[i].buddy_role != ROLE_NONE) break_pair(static_cast<int32_t>(i), now_ms, false);
            }
            return;
        }
        if (snaps == nullptr || snap_count == 0u) return;

        // Index snaps by entnum (0..17) on stack (zero heap alloc!)
        const SlotSnap* by_ent[kMaxSlots]{};
        int team_alive[8]{};
        for (uint32_t i = 0u; i < snap_count; ++i) {
            const SlotSnap& s = snaps[i];
            if (!valid_slot(s.ent) || !s.active) continue;
            by_ent[s.ent] = &s;
            if (s.alive && s.team >= 0 && s.team < 8) {
                ++team_alive[s.team];
            }
        }

        // 1) Expire TTLs and break links whose condition ended (dead, finished obj, stealth human, too far)
        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            const BuddyLink& l = links_[i];
            if (l.buddy_role == ROLE_NONE) continue;
            const SlotSnap* me = by_ent[i];
            if (me == nullptr || !me->alive || now_ms >= l.buddy_until_ms) {
                break_pair(static_cast<int32_t>(i), now_ms, true);
                continue;
            }
            if (l.buddy_role == ROLE_WINGMAN || l.buddy_role == ROLE_OVERWATCH) {
                if (l.buddy_reason == REASON_TRADE_SWING) continue;  // Trade Swing lives until 4 s TTL even after mate died!
                const int32_t le = l.buddy_ent;
                const SlotSnap* lead = valid_slot(le) ? by_ent[le] : nullptr;
                if (lead == nullptr || !lead->alive || lead->team != me->team) {
                    break_pair(static_cast<int32_t>(i), now_ms, true);
                    continue;
                }
                if (l.buddy_reason == REASON_OBJ_COVER) {
                    if (!lead->doing_objective || (lead->obj_zone != kNoZone && lead->zone != lead->obj_zone)) {
                        break_pair(static_cast<int32_t>(i), now_ms, true);
                        continue;
                    }
                } else if (l.buddy_reason == REASON_HUMAN_LOUD_PUSH) {
                    if (!cfg_.buddy_human_enabled || !lead->is_human || !lead->loud_pushing ||
                        is_human_stealth(*lead) ||
                        !passes_walk_and_floor_gate(me->origin, me->zone, lead->origin, lead->zone, graph)) {
                        break_pair(static_cast<int32_t>(i), now_ms, true);
                        continue;
                    }
                } else if (l.buddy_reason == REASON_LANE_PAIR) {
                    // instant breakoffs:
                    // (1) separated by > 3.2 s walk or > 84 u vertical floor
                    // (2) leader stops > 2.5 s or enters objective (upgrade to REASON_OBJ_COVER)
                    // (3) either partner retreating or lane_pair_cap disabled
                    constexpr uint16_t kLaneBreakWalkDs = 32u;
                    constexpr float    kLaneBreakDzU    = 84.0f;
                    constexpr uint32_t kLaneStopBreakMs = 2500u;
                    bool break_now = (cfg_.lane_pair_cap_for_team(me->team) <= 0) || me->retreating || lead->retreating ||
                                     lead->doing_objective;
                    if (!break_now) {
                        const float dz = std::fabs(me->origin.z - lead->origin.z);
                        if (dz > kLaneBreakDzU) {
                            break_now = true;
                        } else if (me->zone != lead->zone) {
                            uint16_t wds = kWalkUnreachable;
                            if (graph.walk_time_ds != nullptr && me->zone != kNoZone && lead->zone != kNoZone) {
                                wds = graph.walk_time_ds(me->zone, lead->zone, graph.user);
                            }
                            if (wds > kLaneBreakWalkDs) break_now = true;
                        }
                    }
                    if (!break_now) {
                        if (lead->stationary_hold || lead->is_stopped) {
                            if (links_[i].leader_stopped_since_ms == 0u) {
                                links_[i].leader_stopped_since_ms = now_ms;
                            } else if (now_ms >= links_[i].leader_stopped_since_ms &&
                                       (now_ms - links_[i].leader_stopped_since_ms) > kLaneStopBreakMs) {
                                break_now = true;
                            }
                        } else {
                            links_[i].leader_stopped_since_ms = 0u;
                        }
                    }
                    if (break_now) {
                        break_pair(static_cast<int32_t>(i), now_ms, !lead->doing_objective);
                        continue;
                    }
                }
            }
        }

        // 2) Moment #1: Objective Overwatch (Dom/HQ/DZ cap, S&D/Sab/Dem plant/defuse)
        if (is_objective_overwatch_mode(cfg_.mode)) {
            for (uint32_t i = 0u; i < kMaxSlots; ++i) {
                const SlotSnap* lead = by_ent[i];
                if (lead == nullptr || !lead->alive || !lead->doing_objective) continue;
                if (lead->is_human && !cfg_.buddy_human_enabled) continue;
                if (lead->team < 0 || lead->team >= 8) continue;
                if (!is_slot_free(lead->ent)) continue;
                const int max_pairs = team_pair_cap(team_alive[lead->team]);
                if (count_team_active_pairs(lead->team, by_ent) >= max_pairs) continue;

                const int32_t wing_ent = pick_best_wingman(*lead, REASON_OBJ_COVER, now_ms, by_ent, graph);
                if (wing_ent >= 0) {
                    const BuddyRole wrole = is_overwatch_only_archetype(by_ent[wing_ent]->archetype_id)
                                                ? ROLE_OVERWATCH
                                                : ROLE_WINGMAN;
                    form_pair(lead->ent, wing_ent, wrole, REASON_OBJ_COVER, now_ms + kObjCoverTtlMs);
                    ++stats_.obj_overwatch_pairs;
                }
            }
        }

        // 3) Stealth-Safe Human Wingman loud push (at most 1 friendly bot per human!)
        if (cfg_.buddy_human_enabled) {
            for (uint32_t i = 0u; i < kMaxSlots; ++i) {
                const SlotSnap* human = by_ent[i];
                if (human == nullptr || !human->alive || !human->is_human || !human->loud_pushing) continue;
                if (human->team < 0 || human->team >= 8) continue;
                if (!is_slot_free(human->ent)) continue;
#ifndef BUDDY_MUTANT_ATTACHES_STEALTH_HUMAN
                if (is_human_stealth(*human)) {
                    ++stats_.stealth_human_skips;
                    continue;
                }
#endif
                if (count_human_wingmen(human->ent) >= 1) continue;
                const int max_pairs = team_pair_cap(team_alive[human->team]);
                if (count_team_active_pairs(human->team, by_ent) >= max_pairs) continue;

                const int32_t wing_ent = pick_best_wingman(*human, REASON_HUMAN_LOUD_PUSH, now_ms, by_ent, graph);
                if (wing_ent >= 0) {
                    form_pair(human->ent, wing_ent, ROLE_WINGMAN, REASON_HUMAN_LOUD_PUSH, now_ms + kLoudPushTtlMs);
                    ++stats_.human_loud_pairs;
                }
            }
        }

        // 4) Pure 3D REASON_LANE_PAIR (proximity <= 25 ds, |dz| <= 72 u, compatible heading <= 55 ds; zero 2D lanes)
        if (cfg_.lane_pair_cap.any_enabled()) {
            constexpr uint16_t kLaneHeadingMaxDs = 55u;
            constexpr uint32_t kLanePairTtlMs    = 16000u;
            for (uint32_t i = 0u; i < kMaxSlots; ++i) {
                const SlotSnap* a = by_ent[i];
                if (a == nullptr || !a->alive || a->is_human) continue;
                if (a->team < 0 || a->team >= 8) continue;
                if (a->doing_objective || a->stationary_hold || a->retreating) continue;
                if (a->target_zone == kNoZone || a->zone == kNoZone) continue;
                if (!is_slot_free(a->ent)) continue;
                if (is_lone_wolf_archetype(a->archetype_id) || is_overwatch_only_archetype(a->archetype_id)) continue;

                const int team_cap = cfg_.lane_pair_cap_for_team(a->team);
                const int team_max = (team_cap < (team_alive[a->team] / 2))
                                         ? team_cap
                                         : (team_alive[a->team] / 2);
                if (team_max <= 0 || count_team_lane_pairs(a->team, by_ent) >= team_max) continue;

                int32_t best_b = -1;
                int best_score = -100000;
                for (uint32_t j = i + 1u; j < kMaxSlots; ++j) {
                    const SlotSnap* b = by_ent[j];
                    if (b == nullptr || !b->alive || b->is_human || b->team != a->team) continue;
                    if (b->doing_objective || b->stationary_hold || b->retreating) continue;
                    if (b->target_zone == kNoZone || b->zone == kNoZone) continue;
                    if (!is_slot_free(b->ent)) continue;
                    if (on_repair_cooldown(a->ent, b->ent, now_ms)) continue;
                    if (is_lone_wolf_archetype(b->archetype_id) || is_overwatch_only_archetype(b->archetype_id)) continue;

                    uint16_t wds = kWalkUnreachable;
                    if (!passes_walk_and_floor_gate(a->origin, a->zone, b->origin, b->zone, graph, &wds)) {
                        ++stats_.walk_or_floor_rejects;
                        continue;
                    }
#ifndef BUDDY_MUTANT_LANE_PAIR_IGNORES_HEADING
                    uint16_t hds = 0u;
                    if (a->target_zone != b->target_zone) {
                        if (graph.walk_time_ds == nullptr) continue;
                        hds = graph.walk_time_ds(a->target_zone, b->target_zone, graph.user);
                        if (hds > kLaneHeadingMaxDs) continue;
                    }
#else
                    (void)kLaneHeadingMaxDs;
                    const uint16_t hds = 0u;
#endif
                    const int score = 200 - static_cast<int>(wds) * 3 - static_cast<int>(hds);
                    if (best_b < 0 || score > best_score) {
                        best_b = b->ent;
                        best_score = score;
                    }
                }
                if (best_b >= 0) {
                    const SlotSnap* b = by_ent[best_b];
                    const bool a_leads = (a->entry_score > b->entry_score) ||
                                         (a->entry_score == b->entry_score && a->ent < b->ent);
                    const int32_t lead_ent = a_leads ? a->ent : b->ent;
                    const int32_t wing_ent = a_leads ? b->ent : a->ent;
                    form_pair(lead_ent, wing_ent, ROLE_WINGMAN, REASON_LANE_PAIR, now_ms + kLanePairTtlMs);
                    ++stats_.lane_pairs;
                }
            }
        }
    }

    // Moment #2: 4-Second Belief-Only Trade Swing trigger on teammate death OR heavy damage (>= 45)!
    // Returns the assigned trader entnum (0..17), or -1 if no eligible free teammate within 2.5 s walk / same floor.
    int32_t on_teammate_down_or_heavy_hit(int32_t victim_ent, int32_t killer_ent,
                                          int32_t damage, bool is_death,
                                          uint32_t now_ms,
                                          const SlotSnap* snaps, uint32_t snap_count,
                                          const GraphCallbacks& graph) noexcept {
        if (!is_mode_eligible(cfg_) || !valid_slot(victim_ent)) return -1;
        if (!is_death && damage < kHeavyDamageMin) return -1;
        if (snaps == nullptr || snap_count == 0u) return -1;

        const SlotSnap* by_ent[kMaxSlots]{};
        for (uint32_t i = 0u; i < snap_count; ++i) {
            const SlotSnap& s = snaps[i];
            if (valid_slot(s.ent) && s.active) by_ent[s.ent] = &s;
        }
        const SlotSnap* vic = by_ent[victim_ent];
        if (vic == nullptr) return -1;

        // If victim died (or took heavy hit while in REASON_LANE_PAIR), break their pair so partner can Trade Swing!
        if ((is_death && links_[victim_ent].buddy_role != ROLE_NONE) ||
            (!is_death && links_[victim_ent].buddy_reason == REASON_LANE_PAIR)) {
            break_pair(victim_ent, now_ms, false);
        }

        // At most 1 trader per fallen/damaged teammate (avoid dogpiling!)
        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            const BuddyLink& l = links_[i];
            if (l.buddy_reason == REASON_TRADE_SWING && l.buddy_ent == static_cast<int8_t>(victim_ent) &&
                now_ms < l.buddy_until_ms) {
                return -1;
            }
        }

        // Nearest free living teammate (including Lone Wolves per Sec 3.3!) within walk_time_ds <= 25 & |dz| <= 72 u
        int32_t best_ent = -1;
        uint16_t best_wds = kWalkUnreachable;
        float best_d2 = 1e9f;
        uint32_t best_trade_delay_ms = 0u;

        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            const SlotSnap* cand = by_ent[i];
            if (cand == nullptr || !cand->alive || cand->is_human) continue;
            if (cand->ent == victim_ent || cand->team != vic->team) continue;
            if (!is_slot_free(cand->ent)) continue;
#ifndef BUDDY_MUTANT_TRADE_WASTES_SLOT_ON_HOLDER
            // Do not waste the sole 4 s trade-swing slot on a stationary holdout,
            // retreating bot, or active objective worker; hand it to the next nearest free roamer.
            if (cand->stationary_hold || cand->retreating || cand->doing_objective) continue;
#endif

            uint32_t cand_delay_ms = 0u;
            if (cfg_.skill_scaling_enabled) {
#ifndef BUDDY_MUTANT_TRADE_IGNORES_SKILL
                const botskill::BuddySkillParams sk = botskill::buddy_skill_params(cand->game_sense_0_100, cand->calm_feet);
                if (cand->buddy_roll_0_1 >= sk.trade_rate_01) continue;
                cand_delay_ms = (sk.trade_delay_ms > 0) ? static_cast<uint32_t>(sk.trade_delay_ms) : 0u;
#endif
            }

            uint16_t wds = kWalkUnreachable;
            if (!passes_walk_and_floor_gate(cand->origin, cand->zone, vic->origin, vic->zone, graph, &wds)) {
                ++stats_.walk_or_floor_rejects;
                continue;
            }
            const float d2 = detail::dist2d(cand->origin, vic->origin);
            if (best_ent < 0 || wds < best_wds || (wds == best_wds && d2 < best_d2)) {
                best_ent = cand->ent;
                best_wds = wds;
                best_d2 = d2;
                best_trade_delay_ms = cand_delay_ms;
            }
        }

        if (best_ent < 0) return -1;

        BuddyLink& tl = links_[best_ent];
        tl.buddy_ent = static_cast<int8_t>(victim_ent);
        tl.buddy_role = ROLE_WINGMAN;
        tl.buddy_reason = REASON_TRADE_SWING;
        tl.trade_start_ms = now_ms + best_trade_delay_ms;
        tl.buddy_until_ms = tl.trade_start_ms + kTradeTtlMs;
        tl.buddy_trade_killer = valid_slot(killer_ent) ? static_cast<int8_t>(killer_ent) : static_cast<int8_t>(-1);
        tl.buddy_trade_zone = vic->zone;
        tl.trade_done_pos = vic->origin;
        ++stats_.trade_swing_pairs;
        return best_ent;
    }

    // Moment #2 Execution: strictly Belief-only trade target zone (ZERO wallhack — falls back to teammate death zone!)
    TradeSwingOut query_trade_swing(int32_t bot_ent, uint32_t now_ms,
                                    const BeliefCallbacks& belief_cb,
                                    uint8_t ground_truth_killer_zone_unused = kNoZone) const noexcept {
        TradeSwingOut out{};
        if (!is_mode_eligible(cfg_) || !valid_slot(bot_ent)) return out;
        const BuddyLink& l = links_[bot_ent];
        if (l.buddy_reason != REASON_TRADE_SWING || now_ms < l.trade_start_ms || now_ms >= l.buddy_until_ms) return out;

        out.active = true;
        out.killer_ent = l.buddy_trade_killer;
        out.pushing = true;
        out.pace = 2u;
        out.intent_score = 84.0f;
        out.remaining_ms = l.buddy_until_ms - now_ms;

#ifdef BUDDY_MUTANT_TRADE_WALLHACK
        // Negative mutant: cheats by reading raw ground-truth enemy zone instead of Belief!
        (void)belief_cb;
        out.target_zone = (ground_truth_killer_zone_unused != kNoZone)
                              ? ground_truth_killer_zone_unused
                              : l.buddy_trade_zone;
        out.used_fallback_zone = false;
#else
        (void)ground_truth_killer_zone_unused;
        uint8_t bzone = kNoZone;
        float bprob = 0.0f;
        if (l.buddy_trade_killer >= 0 && belief_cb.best_killer_zone != nullptr) {
            bzone = belief_cb.best_killer_zone(bot_ent, l.buddy_trade_killer, &bprob, belief_cb.user);
        }
        if (bzone != kNoZone && bprob > 0.0f) {
            out.target_zone = bzone;
            out.used_fallback_zone = false;
        } else {
            out.target_zone = l.buddy_trade_zone;
            out.used_fallback_zone = true;
        }
#endif
        return out;
    }

    // Record trade kill completion (sets KC post-trade window & emits avenger-voiced banter for HUMAN saves ONLY!)
    BuddyBanterEvent on_trade_kill_completed(int32_t avenger_ent, int32_t saved_ent,
                                             bool saved_is_human, const Vec3f& trade_pos,
                                             uint8_t trade_zone, uint32_t now_ms,
                                             float roll_01) noexcept {
        BuddyBanterEvent ev{};
        if (!is_mode_eligible(cfg_) || !valid_slot(avenger_ent)) return ev;

        BuddyLink& l = links_[avenger_ent];
        l.trade_done_ms = now_ms;
        l.trade_done_zone = trade_zone;
        l.trade_done_pos = trade_pos;
        if (l.buddy_reason == REASON_TRADE_SWING) {
            break_pair(avenger_ent, now_ms, true);
        }

        // Sec 3.4.2 Voice Fix:
        // - Bot-to-bot trades: leave GSC's victim-voiced trade_thanks untouched (ZERO C++ emit!).
        // - Human teammate trades/saves: emit avenger-voiced buddy_covered_human (35% chance, 30 s cd).
#ifndef BUDDY_MUTANT_DOUBLE_FIRES_BOT_BANTER
        if (!saved_is_human) return ev;
#else
        (void)saved_is_human;
#endif
        if (l.last_banter_ms > 0u && now_ms >= l.last_banter_ms &&
            (now_ms - l.last_banter_ms) < kBanterCooldownMs) {
            return ev;
        }
        if (roll_01 >= kBanterChance) return ev;

        l.last_banter_ms = now_ms;
        ev.emit = true;
        ev.kind = BANTER_BUDDY_COVERED_HUMAN;
        ev.speaker_ent = avenger_ent;
        ev.human_ent = saved_ent;
        ++stats_.human_banter_emitted;
        return ev;
    }

private:
    static bool valid_slot(int32_t ent) noexcept {
        return ent >= 0 && ent < static_cast<int32_t>(kMaxSlots);
    }

    static int team_pair_cap(int alive_count) noexcept {
        if (alive_count <= 1) return 0;
        if (alive_count == 2) return 1;  // 2v2 S&D plant overwatch
        return alive_count / 3;          // floor(team_alive / 3) per Sec 3.4.1
    }

    bool is_slot_free(int32_t ent) const noexcept {
        if (!valid_slot(ent)) return false;
#ifdef BUDDY_MUTANT_ALLOWS_CONGA_TRIPLE
        // Negative mutant: lets already-paired leaders adopt additional wingmen (3+ conga chain!)
        return links_[ent].buddy_role != ROLE_WINGMAN && links_[ent].buddy_role != ROLE_OVERWATCH;
#else
        return links_[ent].buddy_role == ROLE_NONE;
#endif
    }

    int count_human_wingmen(int32_t human_ent) const noexcept {
        int n = 0;
        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            const BuddyLink& l = links_[i];
            if ((l.buddy_role == ROLE_WINGMAN || l.buddy_role == ROLE_OVERWATCH) &&
                l.buddy_ent == static_cast<int8_t>(human_ent)) {
                ++n;
            }
        }
        return n;
    }

    int count_team_active_pairs(int team, const SlotSnap* const* by_ent) const noexcept {
        int n = 0;
        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            if (links_[i].buddy_role == ROLE_WINGMAN || links_[i].buddy_role == ROLE_OVERWATCH) {
                if (by_ent[i] != nullptr && by_ent[i]->team == team) ++n;
            }
        }
        return n;
    }

    int count_team_lane_pairs(int team, const SlotSnap* const* by_ent) const noexcept {
        int n = 0;
        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            if (links_[i].buddy_role == ROLE_WINGMAN && links_[i].buddy_reason == REASON_LANE_PAIR) {
                if (by_ent[i] != nullptr && by_ent[i]->team == team) ++n;
            }
        }
        return n;
    }

    bool on_repair_cooldown(int32_t a, int32_t b, uint32_t now_ms) const noexcept {
        if (!valid_slot(a) || !valid_slot(b)) return false;
        const BuddyLink& la = links_[a];
        const BuddyLink& lb = links_[b];
        if (la.buddy_last_ent == static_cast<int8_t>(b) && now_ms < la.buddy_cd_until_ms) return true;
        if (lb.buddy_last_ent == static_cast<int8_t>(a) && now_ms < lb.buddy_cd_until_ms) return true;
        return false;
    }

    int32_t pick_best_wingman(const SlotSnap& lead, BuddyReason reason, uint32_t now_ms,
                              const SlotSnap* const* by_ent, const GraphCallbacks& graph) noexcept {
        int32_t best_ent = -1;
        int best_score = -100000;

        for (uint32_t i = 0u; i < kMaxSlots; ++i) {
            const SlotSnap* cand = by_ent[i];
            if (cand == nullptr || !cand->alive || cand->is_human) continue;
            if (cand->ent == lead.ent || cand->team != lead.team) continue;
            if (cand->doing_objective) continue;
            if (!is_slot_free(cand->ent)) continue;
            if (on_repair_cooldown(lead.ent, cand->ent, now_ms)) continue;

            // Sec 3.3 & 3.4.4 archetype filtering
            if (is_lone_wolf_archetype(cand->archetype_id)) continue;
            if (reason == REASON_HUMAN_LOUD_PUSH) {
                if (!is_human_wingman_archetype(cand->archetype_id)) continue;
                if (is_overwatch_only_archetype(cand->archetype_id)) continue;
            }

            // Difficulty v3.2 curve3 overwatch adoption rate (game_sense_0_100)
            if (cfg_.skill_scaling_enabled && reason == REASON_OBJ_COVER) {
#ifndef BUDDY_MUTANT_OVERWATCH_IGNORES_SKILL
                const botskill::BuddySkillParams sk = botskill::buddy_skill_params(cand->game_sense_0_100, cand->calm_feet);
                if (cand->buddy_roll_0_1 >= sk.overwatch_rate_01) continue;
#endif
            }

            uint16_t wds = kWalkUnreachable;
            if (!passes_walk_and_floor_gate(cand->origin, cand->zone, lead.origin, lead.zone, graph, &wds)) {
                ++stats_.walk_or_floor_rejects;
                continue;
            }

            const int prio = wingman_archetype_priority(cand->archetype_id);
            const int score = prio - static_cast<int>(wds) * 2;
            if (best_ent < 0 || score > best_score) {
                best_ent = cand->ent;
                best_score = score;
            }
        }
        return best_ent;
    }

    void form_pair(int32_t leader_ent, int32_t wing_ent, BuddyRole wing_role,
                   BuddyReason reason, uint32_t until_ms) noexcept {
        if (!valid_slot(leader_ent) || !valid_slot(wing_ent)) return;
        BuddyLink& ll = links_[leader_ent];
        ll.buddy_ent = static_cast<int8_t>(wing_ent);
        ll.buddy_role = ROLE_LEADER;
        ll.buddy_reason = reason;
        ll.buddy_until_ms = until_ms;
        ll.leader_stopped_since_ms = 0u;

        BuddyLink& wl = links_[wing_ent];
        wl.buddy_ent = static_cast<int8_t>(leader_ent);
        wl.buddy_role = wing_role;
        wl.buddy_reason = reason;
        wl.buddy_until_ms = until_ms;
        wl.leader_stopped_since_ms = 0u;
    }

    void break_pair(int32_t ent, uint32_t now_ms, bool set_cooldown) noexcept {
        if (!valid_slot(ent)) return;
        BuddyLink& l = links_[ent];
        const int32_t partner = l.buddy_ent;
        const bool had_role = (l.buddy_role != ROLE_NONE);
        const uint32_t cd_ms = (l.buddy_reason == REASON_LANE_PAIR) ? 12000u : kRepairCooldownMs;
        if (had_role) ++stats_.pair_breakoffs;

        if (set_cooldown && valid_slot(partner)) {
            l.buddy_last_ent = static_cast<int8_t>(partner);
            l.buddy_cd_until_ms = now_ms + cd_ms;
        }
        l.buddy_ent = -1;
        l.buddy_role = ROLE_NONE;
        l.buddy_reason = REASON_NONE;
        l.buddy_until_ms = 0u;
        l.buddy_trade_killer = -1;
        l.buddy_trade_zone = kNoZone;
        l.leader_stopped_since_ms = 0u;

        if (valid_slot(partner) && links_[partner].buddy_ent == static_cast<int8_t>(ent)) {
            BuddyLink& pl = links_[partner];
            if (set_cooldown) {
                pl.buddy_last_ent = static_cast<int8_t>(ent);
                pl.buddy_cd_until_ms = now_ms + cd_ms;
            }
            pl.buddy_ent = -1;
            pl.buddy_role = ROLE_NONE;
            pl.buddy_reason = REASON_NONE;
            pl.buddy_until_ms = 0u;
            pl.buddy_trade_killer = -1;
            pl.buddy_trade_zone = kNoZone;
            pl.leader_stopped_since_ms = 0u;
        }
    }

    BuddyConfig                         cfg_{};
    std::array<BuddyLink, kMaxSlots>    links_{};
    BuddyStats                          stats_{};
};

}  // namespace botbuddy
