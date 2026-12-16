#pragma once
#include "hal/game_traits.hpp"
// Anti-air targeting and shelter policy: who shoots at which enemy aircraft, when, and how boldly (behind bots_sky_guns).
//
// Pure engine-free logic. The only random part is one seeded roll for each
// aircraft and side, so the same seed and facts always give the same answer.
//
// LAUNCHERS ("if it can help, it tries"): every free bot with a launcher goes for an enemy aircraft it
// has noticed, if it has a rocket that can lock and a clear view now or within 4 s. No mood, start time, place, limit or
// teammate's shot is an input here, so none of them can stop it. A bot that guards a post shoots from there and never
// leaves it. Boldness decides HOW it shoots, never WHETHER (Launcher, pick_spot).
// GUNNERS (a magazine of 75 or more), and bots that leave their job or change class, need a PLACE (Places), from the
// aircraft's mood (roll). Launcher bots that follow the rule above never need one and never count towards a limit. So
// Places counts only the bots that were given one.
//
// Blind Eye only protects from guns that the game aims: the attack helicopter, AH-6, Pave Low and escort Osprey. A person
// or a bot aims the others. Everyone has it for 5 s after a spawn (self.spawnperk), and that isn't the perk (BlindEye).
//
// Never change aim, recoil, damage or hit chance, and never limit launcher bots.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace botsky {

// The same size as botbody::kBotBodyMaxSlots. The glue must assert it.
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;

// The kinds of modes_sky_list() in _bot_modes.gsc.
enum Kind : std::uint8_t {
    kNoAircraft = 0, kAttackHeli = 1, kFlownHeli = 2, kPaveLow = 3, kEscortOsprey = 4, kGunnerOsprey = 5, kAh6 = 6,
    kAc130 = 7, kReaper = 8
};

constexpr bool is_aircraft(Kind k) { return k >= kAttackHeli && k <= kReaper; }

// The AC-130 takes no bullet damage, and the Reaper is out of range.
constexpr bool bullets_hurt(Kind k) {
#ifdef SKY_MUTANT_BULLETS_AT_THE_AC130
    return is_aircraft(k);
#else
    return k >= kAttackHeli && k <= kAh6;
#endif
}

// The game aims its guns, so Blind Eye works. (A person or bot aims the flown helicopter, Osprey Gunner, AC-130 and Reaper.)
constexpr bool game_aims(Kind k) {
#ifdef SKY_MUTANT_BLIND_EYE_EVERYWHERE
    return is_aircraft(k);
#else
    return k == kAttackHeli || k == kAh6 || k == kPaveLow || k == kEscortOsprey;
#endif
}

struct BlindEye {
    bool has = false;                       // the script says it has the perk
    bool from_spawn = false;                // self.spawnperk: it's only the 5 s after a spawn
    constexpr bool perk() const {
#ifdef SKY_MUTANT_SPAWN_PROTECTION_COUNTS
        return has;
#else
        return has && !from_spawn;
#endif
    }
};

constexpr bool protects(const BlindEye& e, Kind k) { return e.perk() && game_aims(k); }

// ---------------------------------------------------------------- which aircraft a hit came from (3.5, "How it takes the shot")
constexpr char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

constexpr bool same_text(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lower(a[i]) != lower(b[i])) return false;
    }
    return true;
}

// kNoAircraft for any other weapon, or one that isn't known: that counts as a hit from the ground. The names are from
// patch_mp 898, 947, 979 and 981 (most likely the running copies, not proven), and from the dump's _helicopter.gsc,
// which isn't the copy that runs. No script I searched names the flown helicopter's gun.
constexpr Kind hit_by(std::string_view weapon) {
    struct Row {
        std::string_view weapon;
        Kind kind;
    };
    constexpr std::array<Row, 10> rows = {{
        {"cobra_20mm_mp", kAttackHeli},
        {"harrier_ffar_mp", kAttackHeli},   // the attack helicopter's rockets
        {"pavelow_minigun_mp", kPaveLow},
        {"osprey_minigun_mp", kEscortOsprey},
        {"osprey_player_minigun_mp", kGunnerOsprey},
        {"littlebird_guard_minigun_mp", kAh6},
        {"ac130_25mm_mp", kAc130},
        {"ac130_40mm_mp", kAc130},
        {"ac130_105mm_mp", kAc130},
        {"remote_mortar_missile_mp", kReaper},
    }};
    for (const Row& r : rows) {
        if (same_text(r.weapon, weapon)) return r.kind;
    }
#ifdef SKY_MUTANT_UNKNOWN_WEAPONS_ARE_AIRCRAFT
    return kAttackHeli;
#else
    return kNoAircraft;
#endif
}

// ---------------------------------------------------------------- is this bot free?
constexpr int kMinHealth = 40;
constexpr int kGroundHitMs = 3000;          // no sky work for this long after damage from the ground
constexpr int kNever = -1;                  // a time that has not happened

// Less than span ago. A time after now is from an older match, so it doesn't count.
constexpr bool recent(int when_ms, int now_ms, int span_ms) {
    return when_ms != kNever && now_ms >= when_ms && now_ms - when_ms < span_ms;
}

// ---------------------------------------------------------------- the aircraft that are up (3.1, brain_sky_v2)
struct Craft {
    int number = 0;                         // in the match, from 1. SkyList gives it
    Kind kind = kNoAircraft;
    int ent = -1;                           // what to aim at. For the AC-130, its plane model
    int team = 0;                           // 1 axis, 2 allies, 0 not known
    int owner = -1;                         // its caller's entity, -1 if they have left
    int appeared_ms = 0;                    // when the script's list first saw it
    std::array<float, 3> pos{};
    std::array<float, 3> vel{};             // units a second
    int left = -1;                          // its health, -1 not known
};

// Never the bot's own, and never its side's. With teams, one whose side isn't known is nobody's enemy. The same rule as
// modes_sky_enemy() in _bot_modes.gsc, which doesn't check the caller with teams.
constexpr bool is_enemy(const Craft& c, bool team_based, int team, [[maybe_unused]] int bot) {
#ifndef SKY_MUTANT_OWN_AIRCRAFT_ARE_ENEMIES
    if (c.owner == bot) return false;
#endif
    return !team_based || (c.team != 0 && team != 0 && c.team != team);
}

// Every aircraft that is up, on both sides, as modes_sky_list() sends them: at most one attack helicopter, flown
// helicopter, Pave Low or Osprey, and one AH-6, AC-130 and Reaper. A new list counts once its last aircraft is in, so
// nobody sees half a list. A list that isn't renewed for 1 s is empty. clear() at the start of a match.
class SkyList {
public:
    static constexpr int kMax = 4;
    static constexpr int kStaleMs = 1000;

    constexpr void clear() { *this = SkyList{}; }

    // Aircraft `index` of `count`, in order from 0. With count 0, the sky is clear. False if it doesn't fit, and then the
    // rest of this list is ignored too.
    constexpr bool put(int index, int count, const Craft& c, int now_ms) {
        if (count == 0) {
            size_ = coming_ = 0;
            updated_ms_ = now_ms;
            return true;
        }
        if (index == 0) {
            coming_ = 0;
            count_ = count;
        }
        if (count < 0 || count > kMax || count != count_ || index != coming_ || index >= count ||
            !is_aircraft(c.kind) || c.ent < 0) {
            coming_ = kMax + 1;             // wait for the next index 0
            return false;
        }
        next_[static_cast<std::size_t>(index)] = c;
        ++coming_;
#ifndef SKY_MUTANT_HALF_A_LIST_COUNTS
        if (coming_ < count) return true;
#endif
        for (int i = 0; i < coming_; ++i) number(next_[static_cast<std::size_t>(i)]);
        now_ = next_;
        size_ = coming_;
        updated_ms_ = now_ms;
        return true;
    }

    constexpr int size(int now_ms) const {
#ifdef SKY_MUTANT_OLD_LISTS_STAY
        (void)now_ms;
        return size_;
#else
        return recent(updated_ms_, now_ms, kStaleMs) ? size_ : 0;
#endif
    }

    // i from 0 to size() - 1
    constexpr const Craft& at(int i) const { return now_[static_cast<std::size_t>(i)]; }

    // The aircraft with this number, or nullptr if it's gone.
    constexpr const Craft* find(int number_wanted, int now_ms) const {
        for (int i = 0; i < size(now_ms); ++i) {
            if (at(i).number == number_wanted) return &at(i);
        }
        return nullptr;
    }

private:
    // The same aircraft keeps its number: the same kind, entity, caller and first sight. An entity can be used again.
    constexpr void number(Craft& c) {
        for (int i = 0; i < size_; ++i) {
            const Craft& o = at(i);
            if (o.kind != c.kind || o.ent != c.ent || o.owner != c.owner) continue;
#ifndef SKY_MUTANT_A_NEW_ONE_KEEPS_THE_OLD_NUMBER
            if (o.appeared_ms != c.appeared_ms) continue;
#endif
            c.number = o.number;
            return;
        }
        c.number = ++last_number_;
    }

    std::array<Craft, kMax> now_{};
    std::array<Craft, kMax> next_{};
    int size_ = 0;
    int coming_ = 0;                        // how many of the next list are in
    int count_ = 0;                         // and how many it will have
    int last_number_ = 0;
    int updated_ms_ = kNever;
};

// Which enemy aircraft this bot takes: keep the try's current aircraft while it is still up and an enemy's,
// otherwise the nearest enemy aircraft (3D distance squared), tie-breaking by lower aircraft number.
constexpr const Craft* pick_craft(const SkyList& list, int now_ms, int keep_number, [[maybe_unused]] bool team_based,
                                  [[maybe_unused]] int team, [[maybe_unused]] int bot,
                                  const std::array<float, 3>& origin) {
#ifndef SKY_MUTANT_DROPS_CURRENT_CRAFT
    if (keep_number > 0) {
        if (const Craft* cur = list.find(keep_number, now_ms)) {
#ifdef SKY_MUTANT_PICKS_FRIENDLY_CRAFT
            return cur;
#else
            if (is_enemy(*cur, team_based, team, bot)) return cur;
#endif
        }
    }
#else
    (void)keep_number;
#endif
    const Craft* best = nullptr;
    float best_d2 = 0.0f;
    const int n = list.size(now_ms);
    for (int i = 0; i < n; ++i) {
        const Craft& c = list.at(i);
#ifndef SKY_MUTANT_PICKS_FRIENDLY_CRAFT
        if (!is_enemy(c, team_based, team, bot)) continue;
#endif
        const float dx = c.pos[0] - origin[0];
        const float dy = c.pos[1] - origin[1];
        const float dz = c.pos[2] - origin[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (!best || d2 < best_d2 || (d2 == best_d2 && c.number < best->number)) {
            best = &c;
            best_d2 = d2;
        }
    }
    return best;
}

// Per-bot sky facts that BotBrainIn lacks (script -> brain_sky_bot_v1). Stale values count as "can't lock".
constexpr int kBotSkyStaleMs = 1000;
struct SkyBotIn {
    bool loaded = false;                    // a rocket in the launcher
    int spare = 0;                          // reserve rockets
    bool can_lock = false;                  // Stinger or SMAW, never Javelin
    bool spawn_perk = false;                // self.spawnperk: 5 s spawn Blind Eye (NOT the perk)
    bool planting = false;
    bool defusing = false;
    bool last_stand = false;
    bool in_streak = false;
    int updated_ms = kNever;
};

constexpr bool sky_bot_can_lock(const SkyBotIn& s, [[maybe_unused]] int now_ms) {
#ifdef SKY_MUTANT_STALE_SKY_BOT_COUNTS
    return s.can_lock;
#else
    return s.can_lock && recent(s.updated_ms, now_ms, kBotSkyStaleMs);
#endif
}

struct BotState {
    bool carrying = false;                  // an objective
    bool planting = false;
    bool defusing = false;
    bool last_stand = false;
    bool in_streak = false;                 // controls a streak
    bool at_post = false;                   // holds a required post or objective
    bool sees_enemy = false;
    int health = 100;
    int ground_hit_ms = kNever;             // when something on the ground (or anything unknown) last hit it
};

// A post stops a gunner, but never a launcher bot: it shoots from there.
constexpr bool is_free(const BotState& b, [[maybe_unused]] int now_ms, bool post_counts) {
#ifndef SKY_MUTANT_BUSY_BOTS_ANSWER
    if (b.carrying || b.planting || b.defusing || b.last_stand || b.in_streak) return false;
#endif
    if (post_counts && b.at_post) return false;
#ifndef SKY_MUTANT_WEAK_BOTS_ANSWER
    if (b.health < kMinHealth) return false;
#endif
#ifndef SKY_MUTANT_ENEMIES_DONT_WIN
    if (b.sees_enemy) return false;
#endif
#ifndef SKY_MUTANT_GROUND_HITS_DONT_STOP
    if (recent(b.ground_hit_ms, now_ms, kGroundHitMs)) return false;
#endif
    return true;
}

// ---------------------------------------------------------------- the mood: one roll for each aircraft and side
enum class Mood : std::uint8_t { Shrug, Normal, Swarm };

constexpr double kShrug = 0.15, kNormal = 0.55;         // the rest is a swarm (0.30)
constexpr int kNormalMinMs = 2000, kNormalMaxMs = 7000, kSwarmMinMs = 1000, kSwarmMaxMs = 4000;
constexpr int kShrugKills = 3;

struct Answer {
    Mood mood = Mood::Normal;
    int start_ms = 0;                       // after the aircraft appeared. For a shrug, the earliest start
};

constexpr std::uint64_t mix(std::uint64_t x) {          // splitmix64
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

// side: 1 axis, 2 allies, the side it is an enemy of. 0 in free-for-all, where the whole lobby shares one roll.
// aircraft: its number in the match. Bots never roll for themselves. The start comes from the same roll.
constexpr Answer roll(std::uint64_t match_seed, int side, int aircraft) {
#ifdef SKY_MUTANT_ONE_ROLL_FOR_ALL_AIRCRAFT
    aircraft = 0;
#endif
#ifdef SKY_MUTANT_SIDES_SHARE_A_ROLL
    side = 0;
#endif
    const std::uint64_t h = mix(mix(mix(match_seed) ^ static_cast<std::uint64_t>(side + 1)) ^
                                static_cast<std::uint64_t>(static_cast<std::int64_t>(aircraft)));
    const double u = static_cast<double>(h >> 11) / 9007199254740992.0;         // 0 <= u < 1
    const auto between = [](int low, int high, double part) { return low + static_cast<int>((high - low) * part); };
    if (u < kShrug) return {Mood::Shrug, between(kNormalMinMs, kNormalMaxMs, u / kShrug)};
    if (u < kShrug + kNormal) return {Mood::Normal, between(kNormalMinMs, kNormalMaxMs, (u - kShrug) / kNormal)};
    return {Mood::Swarm, between(kSwarmMinMs, kSwarmMaxMs, (u - kShrug - kNormal) / (1.0 - kShrug - kNormal))};
}

// Whether gunners, and bots that need a place, may start. kills: how many of this side it has killed (in free-for-all,
// how many others).
constexpr bool started(const Answer& a, int age_ms, [[maybe_unused]] int kills) {
#ifndef SKY_MUTANT_SHRUG_NEVER_ENDS
    if (a.mood == Mood::Shrug && kills < kShrugKills) return false;
#else
    if (a.mood == Mood::Shrug) return false;
#endif
#ifdef SKY_MUTANT_SHRUG_STARTS_EARLY
    if (a.mood == Mood::Shrug) return true;
#endif
    return age_ms >= a.start_ms;
}

// ---------------------------------------------------------------- boldness: how a launcher bot takes its shot
enum class Group : std::uint8_t { Bold, Middle, Careful };

constexpr float kBoldBelow = 0.4f, kCarefulAbove = 0.7f, kMoodShift = 0.15f;         // E
constexpr float kConfidenceGap = 15.0f;                                              // E

// confidence_gap: its confidence now, minus its normal.
constexpr Group group_of(float death_avoid, float camp_bias, [[maybe_unused]] float confidence_gap) {
    float care = std::clamp(0.6f * death_avoid + 0.4f * camp_bias, 0.0f, 1.0f);
#ifndef SKY_MUTANT_CONFIDENCE_IGNORED
    if (confidence_gap >= kConfidenceGap) care -= kMoodShift;
    if (confidence_gap <= -kConfidenceGap) care += kMoodShift;
#endif
    return care < kBoldBelow ? Group::Bold : care > kCarefulAbove ? Group::Careful : Group::Middle;
}

constexpr int kMaxWalkMs = 4000;                        // E: a clear view within this
constexpr int kMiddleCoverMs = 2000, kCarefulCoverMs = 1000;

// Launcher raise + ADS + lock duration (_stinger.gsc: 1.0 s lock, 0.5 s w/ Blind Eye Pro).
constexpr int kDefaultRaiseMs = 1100;
constexpr int kLauncherAdsMs = 350;
constexpr int kStingerLockMs = 1000;
constexpr int kStingerFastLockMs = 500;
constexpr int kDefaultLockWindowMs = 2200;

constexpr int launcher_lock_ms(int weapon_raise_ms, [[maybe_unused]] bool faster_lockon) {
    const int raise = (weapon_raise_ms > 0) ? std::clamp(weapon_raise_ms, 200, 3000) : kDefaultRaiseMs;
#ifdef SKY_MUTANT_IGNORES_FASTER_LOCKON
    const int lock = kStingerLockMs;
#else
    const int lock = faster_lockon ? kStingerFastLockMs : kStingerLockMs;
#endif
    return std::clamp(raise + kLauncherAdsMs + lock, 800, 5000);
}

// Constant-velocity aircraft position prediction for [arrival, arrival + lock] & Hard 3 s look-ahead.
constexpr std::array<float, 3> predict_craft_pos(const Craft& c, float dt_s) {
#ifdef SKY_MUTANT_PREDICT_IGNORES_VEL
    (void)dt_s;
    return c.pos;
#else
    const float dt = std::clamp(dt_s, 0.0f, 10.0f);
    return {
        c.pos[0] + c.vel[0] * dt,
        c.pos[1] + c.vel[1] * dt,
        c.pos[2] + c.vel[2] * dt,
    };
#endif
}

// Organic personality route-shade weights (seconds; bounded below kMaxAreaPenaltyS=2.5 / kMaxPortalPenaltyS=0.6).
// Zero artificial team-quota sliders: organic personality & skill shelter policy.
struct RouteShadeWeights {
    double area_s = 0.0;
    double portal_s = 0.0;
};

constexpr RouteShadeWeights route_shade_for(Group g) {
    switch (g) {
        case Group::Bold:    return {0.55, 0.18};  // light route shade only
        case Group::Middle:  return {1.25, 0.35};  // shaded alleys & building cut-throughs
        case Group::Careful: return {2.00, 0.52};  // strong route shade
    }
    return {1.25, 0.35};
}

// Organic personality & skill shelter policy.
constexpr bool should_shelter(Group g, int skill_band, int killstreak, bool finite_lives,
                              bool hurt_by_air, bool heavy_explosive) {
    if (hurt_by_air) return true;
    if (skill_band <= 1) return (killstreak >= 4) || finite_lives;
    if (g == Group::Bold) {
#ifdef SKY_MUTANT_BOLD_HIDES_ALWAYS
        return true;
#else
        return killstreak >= 4;
#endif
    }
    if (g == Group::Middle) return (killstreak >= 4) || finite_lives;
    return (killstreak >= 4) || finite_lives || heavy_explosive;
}

constexpr bool in_reach(int walk_ms) {      // kNever isn't
#ifdef SKY_MUTANT_WALKS_TOO_FAR
    return walk_ms >= 0;
#else
    return walk_ms >= 0 && walk_ms <= kMaxWalkMs;
#endif
}

struct Spot {
    int walk_ms = 0;                        // from where the bot is
    int cover_ms = kNever;                  // from the spot to cover from this aircraft. kNever: there is none
    float exposure = 0.0f;                  // how much can see it. Less is better
    bool clear = false;                     // a clear line to the aircraft now (a live trace)
};

// The spot for this try, or -1 if none has a clear view within reach. Bold and protected bots take the quickest view. The
// others take the quickest one with cover near enough. If there is none, they take the least exposed one: finding no
// cover is never a reason not to try.
template <std::size_t N>
constexpr int pick_spot(const std::array<Spot, N>& spots, int count, Group group, bool protected_here) {
    const int limit = group == Group::Careful ? kCarefulCoverMs : kMiddleCoverMs;
    const bool open = protected_here || group == Group::Bold;
    int best = -1, least = -1;
    for (int i = 0; i < count && i < static_cast<int>(N); ++i) {
        const Spot& s = spots[static_cast<std::size_t>(i)];
        if (!s.clear || !in_reach(s.walk_ms)) continue;
        if (least < 0 || s.exposure < spots[static_cast<std::size_t>(least)].exposure) least = i;
        if (!open && (s.cover_ms == kNever || s.cover_ms > limit)) continue;
        if (best < 0 || s.walk_ms < spots[static_cast<std::size_t>(best)].walk_ms) best = i;
    }
#ifdef SKY_MUTANT_NO_COVER_NO_TRY
    return best;
#else
    return best >= 0 ? best : least;
#endif
}

// ---------------------------------------------------------------- the launcher rule
constexpr int kNoticeHardMs = 2000, kNoticeEasyMs = 6000;
constexpr int kNoShotMs = 12000;            // this long without a clear shot ends the try
constexpr int kBackToJobMs = 5000;          // then its job for this long, and then it tries again
constexpr int kHitCoverMs = 2000;           // How long a hit from the aircraft keeps the bot in cover

// When this bot has noticed the aircraft, or kNever. skill01: 0 for the easiest bots, 1 for the hardest. Without a public
// call, the time starts when the bot itself first sees it.
constexpr int noticed_at(bool public_call, int appeared_ms, int first_seen_ms, float skill01) {
    const int from = public_call ? appeared_ms : first_seen_ms;
    if (from == kNever) return kNever;
    return from + kNoticeEasyMs - static_cast<int>((kNoticeEasyMs - kNoticeHardMs) * std::clamp(skill01, 0.0f, 1.0f));
}

// Fire only at a full lock on this aircraft. An early press starts the Stinger's 1.059 s fire timer and sends no rocket,
// so it must not happen even for one frame.
constexpr bool press_fire(int stinger_stage, [[maybe_unused]] bool locked_on_this) {
#ifdef SKY_MUTANT_FIRES_WHILE_LOCKING
    return stinger_stage >= 1 && locked_on_this;
#elif defined(SKY_MUTANT_FIRES_AT_ANOTHER_LOCK)
    return stinger_stage == 2;
#else
    return stinger_stage == 2 && locked_on_this;
#endif
}

enum class Do : std::uint8_t {
    Nothing,                                // back to its job
    Move,                                   // go to the spot (pick_spot)
    Shoot,                                  // raise the launcher and lock. press_fire decides the shot. The script ends
                                            // one attempt after 5 s without a full lock (3.5)
    Reload,                                 // in cover if reload_in_cover
    Cover                                   // the aircraft hit it, so it takes cover and then tries again
};

enum class Why : std::uint8_t {
    Trying, NoTarget, NotNoticed, NotFree, GoalFirst, NoRocket, BackAtJob, NoView, AtPostNoView, NoClearShot
};

struct LauncherIn {
    int now_ms = 0;
    int aircraft = 0;                       // its number in the match. A new one starts a new try
    Kind kind = kNoAircraft;
    bool enemy = false;                     // an enemy's. In free-for-all, anyone's but the bot's own
    int noticed_ms = kNever;                // noticed_at()
    BotState bot{};
    bool goal_action = false;               // the goal that won has its own action now, such as a plant
    bool loaded = false;                    // a rocket in the launcher
    int spare = 0;                          // rockets it can reload
    bool can_lock = false;                  // this launcher, on this aircraft. Never a Javelin
    bool clear_now = false;                 // a clear line from where the bot is
    int view_ms = kNever;                   // the walk to the nearest clear view. kNever: none is known
    Group group = Group::Middle;            // group_of(). Only read when a try starts
    BlindEye blind_eye{};
    int air_hit_ms = kNever;                // when this aircraft last hit it
};

struct LauncherOut {
    Do what = Do::Nothing;
    Why why = Why::NoTarget;
    Group group = Group::Middle;            // this try's
    bool reload_in_cover = false;           // never at a post: it reloads there
};

// One bot's tries at one aircraft at a time. clear() on death, spawn, disconnect and a new match. Bots never share one.
class Launcher {
public:
    constexpr void clear() { *this = Launcher{}; }
    constexpr bool trying() const { return start_ms_ != kNever; }
    constexpr int aircraft() const { return aircraft_; }
    constexpr Group group() const { return group_; }

    // Once per decision. After its last rocket, the bot goes back to its job.
    constexpr LauncherOut step(const LauncherIn& in) {
        LauncherOut out{};
#ifdef SKY_MUTANT_SHOOTS_FRIENDLY_AIRCRAFT
        if (!is_aircraft(in.kind)) {
#else
        if (!is_aircraft(in.kind) || !in.enemy) {
#endif
            clear();
            return out;                     // NoTarget
        }
        if (in.aircraft != aircraft_) {
            clear();
            aircraft_ = in.aircraft;
        }
        if (in.noticed_ms == kNever || in.now_ms < in.noticed_ms) return stop(out, Why::NotNoticed);
#ifdef SKY_MUTANT_POST_STOPS_LAUNCHERS
        if (!is_free(in.bot, in.now_ms, true)) return stop(out, Why::NotFree);
#else
        if (!is_free(in.bot, in.now_ms, false)) return stop(out, Why::NotFree);
#endif
#ifndef SKY_MUTANT_SHOT_BEFORE_THE_GOAL
        if (in.goal_action) return stop(out, Why::GoalFirst);
#endif
        if (!in.can_lock || (!in.loaded && in.spare <= 0)) return stop(out, Why::NoRocket);
#ifndef SKY_MUTANT_NEVER_BACK_TO_THE_JOB
        if (back_until_ms_ != kNever && in.now_ms < back_until_ms_) return stop(out, Why::BackAtJob);
#endif
        if (in.bot.at_post && !in.clear_now) {
#ifndef SKY_MUTANT_GUARDS_LEAVE_THEIR_POST
            return stop(out, Why::AtPostNoView);
#endif
        }
        const bool reach = in_reach(in.view_ms);
        if (!trying()) {
            if (!in.clear_now && !reach) return stop(out, Why::NoView);
            start_ms_ = last_clear_ms_ = in.now_ms;
            group_ = in.group;
        }
#ifdef SKY_MUTANT_GROUP_CHANGES_IN_A_TRY
        group_ = in.group;
#endif
        if (in.clear_now) last_clear_ms_ = in.now_ms;
        if (in.now_ms - last_clear_ms_ >= kNoShotMs) {
            back_until_ms_ = in.now_ms + kBackToJobMs;
#ifdef SKY_MUTANT_NEVER_TRIES_AGAIN
            back_until_ms_ = 2147483647;
#endif
            return stop(out, Why::NoClearShot);
        }

        const bool safe = protects(in.blind_eye, in.kind);
        out.why = Why::Trying;
        out.group = group_;
        out.reload_in_cover = !safe && group_ != Group::Bold && !in.bot.at_post;
#ifdef SKY_MUTANT_RELOADS_IN_THE_OPEN
        out.reload_in_cover = false;
#endif
        const bool hit = in.air_hit_ms >= start_ms_ && recent(in.air_hit_ms, in.now_ms, kHitCoverMs);
#ifdef SKY_MUTANT_BOLD_BOTS_RUN
        if (hit && !safe) out.what = Do::Cover;
#else
        if (hit && !safe && group_ != Group::Bold) out.what = Do::Cover;
#endif
        else if (!in.loaded) out.what = Do::Reload;
        else if (in.clear_now) out.what = Do::Shoot;
        else if (reach) out.what = Do::Move;
        else out.why = Why::NoView;         // too far now. The try and its 12 s go on, so it can't start again early
        // A guard never leaves its post, not even for cover. Its goal keeps its place and stance.
        if (in.bot.at_post && (out.what == Do::Move || out.what == Do::Cover)) {
#ifndef SKY_MUTANT_GUARDS_LEAVE_THEIR_POST
            out.what = in.loaded ? Do::Shoot : Do::Reload;
#endif
        }
        return out;
    }

private:
    int aircraft_ = 0;
    int start_ms_ = kNever;
    int last_clear_ms_ = kNever;
    int back_until_ms_ = kNever;
    Group group_ = Group::Middle;

    constexpr LauncherOut stop(LauncherOut& out, Why why) {
        start_ms_ = last_clear_ms_ = kNever;
        out.why = why;
        return out;
    }
};

// ---------------------------------------------------------------- gunners
constexpr int kMinMagazine = 75;
constexpr float kGunnerRange = 4500.0f;

struct GunnerIn {
    Kind kind = kNoAircraft;
    bool enemy = false;                     // in free-for-all, never the bot's own
    int magazine = 0;
    bool loaded = false;
    bool gun_ready = false;                 // in its hands, or its main gun that it can switch back to
    float distance = 0.0f;
    BlindEye blind_eye{};
    bool by_cover = false;                  // next to a wall or under a roof
    bool hurt_by_it = false;                // this aircraft has hit it during this visit
};

// 2,000 health. The Pave Low and Ospreys have 4,000.
constexpr bool low_health(Kind k) { return k == kAttackHeli || k == kFlownHeli || k == kAh6; }

// Whether this bot can be a gunner for this aircraft. is_free(), with posts, and a place come on top.
constexpr bool gunner_can(const GunnerIn& in) {
#ifndef SKY_MUTANT_SHOOTS_FRIENDLY_AIRCRAFT
    if (!in.enemy) return false;
#endif
    if (!bullets_hurt(in.kind)) return false;
#ifndef SKY_MUTANT_SMALL_MAGAZINES
    if (in.magazine < kMinMagazine) return false;
#endif
    if (!in.loaded || !in.gun_ready || in.distance > kGunnerRange) return false;
    if (protects(in.blind_eye, in.kind)) return true;
    // The perk's extra bullet damage still works on an Osprey Gunner, but it doesn't protect the bot there. So the bot's
    // group decides what it does after a hit, as with a rocket.
    if (in.kind == kGunnerOsprey && in.blind_eye.perk()) return true;
#ifndef SKY_MUTANT_HURT_GUNNERS_GO_ON
    if (in.hurt_by_it) return false;
#endif
#ifdef SKY_MUTANT_BIG_AIRCRAFT_WITHOUT_THE_PERK
    return in.by_cover;
#else
    return low_health(in.kind) && in.by_cover;
#endif
}

// ---------------------------------------------------------------- places
constexpr int kMostPerAircraft = 3, kMostInFreeForAll = 2;
constexpr int kPlaceNoShotMs = 12000, kSkipMs = 15000, kRespawnHoldMs = 10000;

// How many gunners (or launchers, for the AC-130 and Reaper) this mood gives places to. A shrug counts as normal once it
// has started. A player-flown helicopter uses the same cadence as an attack helicopter.
constexpr int seats(Kind k, Mood m) {
    const bool swarm = m == Mood::Swarm;
    switch (k) {
        case kPaveLow: case kEscortOsprey: case kGunnerOsprey: return 2;
        case kReaper: return swarm ? 2 : 1;
        case kAc130: return swarm ? 3 : 2;
        case kAttackHeli: case kFlownHeli: case kAh6: return swarm ? 2 : 1;
        default: return 0;
    }
}

// How many bots of one team may hold places in all. An AC-130 needs 3 rockets and a bot carries 2, so there it's at least 2.
constexpr int team_limit([[maybe_unused]] Kind k, int team_size) {
    const int third = std::max(1, team_size / 3);
#ifdef SKY_MUTANT_AC130_LIMIT_LIKE_THE_REST
    return third;
#else
    return k == kAc130 ? std::max(2, third) : third;
#endif
}

struct PlaceAsk {
    int bot = 0;                            // its slot, 0 to kMaxBots - 1
    int side = 0;                           // 1 axis, 2 allies, 0 in free-for-all
    int aircraft = 0;                       // its number in the match, from 1
    Kind kind = kNoAircraft;
    Mood mood = Mood::Normal;
    bool gunner = false;                    // false: a launcher
    int team_size = 0;                      // not used in free-for-all
    bool respawning = false;                // dead, and holds it until its spawn is confirmed
    int now_ms = 0;
};

// Every place, for both sides. A bot has at most one. clear() at the start of a match.
class Places {
public:
    constexpr void clear() { *this = Places{}; }

    constexpr bool has(int bot, int aircraft) const {
        if (!ok(bot) || aircraft <= 0) return false;
#ifdef SKY_MUTANT_ANOTHER_BOTS_PLACE_IS_ENOUGH
        for (const Held& h : held_) if (h.aircraft == aircraft) return true;
#endif
        return held_[at(bot)].aircraft == aircraft;
    }

    constexpr int count(int side, int aircraft) const {
        int n = 0;
        for (const Held& h : held_) n += h.aircraft == aircraft && h.side == side && aircraft > 0;
        return n;
    }

    // True if the bot now has a place on this aircraft (a new one, or the one it had). Bullets or rockets: the kind of
    // weapon that can hurt the aircraft gets the places, so a gunner gets the first one wherever bullets count.
    constexpr bool take(const PlaceAsk& a) {
        if (!ok(a.bot) || a.aircraft <= 0 || !is_aircraft(a.kind)) return false;
#ifndef SKY_MUTANT_LAUNCHERS_FILL_GUNNER_PLACES
        if (a.gunner != bullets_hurt(a.kind)) return false;
#endif
        Held& mine = held_[at(a.bot)];
        if (mine.aircraft == a.aircraft) {
            // It died with its place and respawns for it. Asking again gives it no more time.
            if (a.respawning && mine.respawn_until_ms == kNever) mine.respawn_until_ms = a.now_ms + kRespawnHoldMs;
            return true;
        }
        [[maybe_unused]] const Skip& skip = skip_[at(a.bot)];
#ifndef SKY_MUTANT_SKIPPED_AIRCRAFT_AGAIN
        if (skip.aircraft == a.aircraft && a.now_ms < skip.until_ms) return false;
#endif
        [[maybe_unused]] const int here = count(a.side, a.aircraft);
        [[maybe_unused]] int side_total = 0;
        for (int i = 0; i < kMaxBots; ++i) side_total += i != a.bot && held_[at(i)].aircraft > 0 && held_[at(i)].side == a.side;
#ifndef SKY_MUTANT_NO_SEATS
        if (here >= seats(a.kind, a.mood)) return false;
#endif
#ifndef SKY_MUTANT_NO_LIMIT_PER_AIRCRAFT
        if (here >= (a.side == 0 ? kMostInFreeForAll : kMostPerAircraft)) return false;
#endif
#ifndef SKY_MUTANT_NO_TEAM_LIMIT
        if (a.side != 0 && side_total >= team_limit(a.kind, a.team_size)) return false;
#endif
        mine = Held{a.aircraft, a.side, a.now_ms, a.respawning ? a.now_ms + kRespawnHoldMs : kNever};
        return true;
    }

    // The bot that held a place while dead has spawned. Its 12 s start now.
    constexpr void spawned(int bot, int now_ms) {
        if (!ok(bot) || held_[at(bot)].aircraft <= 0) return;
        held_[at(bot)].respawn_until_ms = kNever;
        held_[at(bot)].last_shot_ms = now_ms;
    }

    // Once per decision for each bot that has a place. clear_shot: it has one now.
    constexpr void tick(int bot, bool clear_shot, int now_ms) {
        if (!ok(bot)) return;
        Held& h = held_[at(bot)];
        if (h.aircraft <= 0) return;
        if (h.respawn_until_ms != kNever) {
#ifndef SKY_MUTANT_RESPAWN_HOLDS_FOR_EVER
            if (now_ms >= h.respawn_until_ms) give_up(bot, now_ms);       // mine: the skip. Else it would ask again at once
#endif
            return;
        }
        if (clear_shot) h.last_shot_ms = now_ms;
#ifndef SKY_MUTANT_PLACE_NEVER_GIVEN_UP
        if (now_ms - h.last_shot_ms >= kPlaceNoShotMs) give_up(bot, now_ms);
#endif
    }

    // It stops working on the aircraft: it isn't free, changed its mind, died without a respawn for it, or left.
    constexpr void drop(int bot) {
        if (ok(bot)) held_[at(bot)] = Held{};
    }

    // The bot's slot now belongs to another bot, or a new match has started.
    constexpr void forget(int bot) {
        if (!ok(bot)) return;
        held_[at(bot)] = Held{};
#ifndef SKY_MUTANT_SKIPS_PASS_TO_ANOTHER_BOT
        skip_[at(bot)] = Skip{};
#endif
    }

    // The aircraft is gone, for everyone.
    constexpr void gone(int aircraft) {
#ifndef SKY_MUTANT_PLACES_OUTLIVE_THE_AIRCRAFT
        for (Held& h : held_) if (h.aircraft == aircraft) h = Held{};
#else
        (void)aircraft;
#endif
    }

private:
    struct Held {
        int aircraft = 0;
        int side = 0;
        int last_shot_ms = kNever;          // or when it got the place, or spawned
        int respawn_until_ms = kNever;      // kNever: it is alive
    };
    struct Skip {                           // only the last one: the one before has at most 5 s left by then
        int aircraft = 0;
        int until_ms = 0;
    };
    constexpr void give_up(int bot, int now_ms) {
        skip_[at(bot)] = Skip{held_[at(bot)].aircraft, now_ms + kSkipMs};
        held_[at(bot)] = Held{};
    }
    static constexpr bool ok(int bot) { return bot >= 0 && bot < kMaxBots; }
    static constexpr std::size_t at(int bot) { return static_cast<std::size_t>(bot); }
    std::array<Held, kMaxBots> held_{};
    std::array<Skip, kMaxBots> skip_{};
};

}  // namespace botsky
