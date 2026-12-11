#pragma once
// Dynamic class switching for anti-air sky classes and mid-match counter-picks (bags, rules, cooldowns, grudges, chat).
// SkyClasses + sky_class_gun (bots_sky_guns=2) and KitManager (class bags, map shape ordering, counter rules,
// human 1-death-sooner rule, Support streak wait, confirmed-spawn grudge floor, chat triggers, shadow telemetry).
// Both switches default OFF (bots_sky_guns=0, bots_class_change=0) and work independently.
//
// Pure engine-free logic with no RNG. The caller asks once per
// death (kit_ask_v1) and sends the request itself, only in the killcam or when killcams are off.
//
// WHAT COUNTS. Only a spawn in the sky class does (spawned()). A request that never reached the bot (refused(), or a
// spawn in another class) costs nothing and frees its place. State belongs to one bot connection (its token): it lasts
// between rounds, never passes to another bot, and clear() ends it at the start of a match.
// This limits class changes, never who shoots: a bot that already has a launcher follows the launcher rule in
// botnav_sky.hpp, and so does a bot in its sky class.
#include "botnav_sky.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace botkit {

using botsky::Kind;
using botsky::Mood;
using botsky::kMaxBots;
using botsky::kNever;

constexpr int kMainClass = 1, kSkyClass = 7;            // custom1 and custom7
constexpr int kKeepClass = -1;

constexpr int kWillingAdapts = 60, kNormalAdapts = 20;
constexpr int kEmptyMs = 3000;              // places still empty this long after the start
constexpr int kNormalWaitMs = 4000, kStubbornWaitMs = 10000;
constexpr int kMinLeftMs = 15000;           // the aircraft must stay at least this long
constexpr int kEasyBands = 2;               // the two easiest skill bands never go
constexpr int kMostSky = 2, kMostSkySwarm = 3;
constexpr int kSupportPoints = 3;

// How long after the mood's start a dead bot may go. kNever: it never changes class.
constexpr int go_after(int adapts, bool likes_lmg, [[maybe_unused]] bool support_waits) {
#ifndef KIT_MUTANT_ADAPTS_0_CHANGES
    if (adapts <= 0) return kNever;
#endif
#ifndef KIT_MUTANT_SUPPORT_BOTS_GO_FIRST
    if (support_waits) return kEmptyMs + kStubbornWaitMs;           // picked last (mine: as late as a stubborn bot)
#endif
    if (likes_lmg || adapts >= kWillingAdapts) return kEmptyMs;
#ifdef KIT_MUTANT_NOBODY_WAITS
    return kEmptyMs;
#else
    return kEmptyMs + (adapts >= kNormalAdapts ? kNormalWaitMs : kStubbornWaitMs);
#endif
}

struct Aircraft {
    int number = 0;                         // in the match, from 1
    Kind kind = botsky::kNoAircraft;
    bool enemy = false;                     // of this bot. In free-for-all, never its own
    botsky::Answer answer{};                // botsky::roll()
    int kills = 0;                          // for botsky::started()
    int age_ms = 0;
    int left_ms = 0;                        // how long it still stays
};

struct Ask {
    int bot = 0;                            // its slot
    std::uint64_t token = 0;                // its connection. 0 is none
    int side = 0;                           // 1 axis, 2 allies, 0 in free-for-all
    int team_size = 0;
    int now_ms = 0;
    bool sky_on = false;                    // bots_sky_guns is 2
    bool may_choose = false;                // the mode has class choice, no test forces it, and it has its class snapshot
    bool has_sky_class = false;
    bool one_life = false;                  // a mode with one life a round
    int band = 0;                           // the skill band, 0 is the easiest
    int adapts = 0;
    bool likes_lmg = false;
    bool support = false;                   // it uses Support streaks
    int support_points = 0;
    int held = kMainClass;                  // the class it has now
};

enum class Why : std::uint8_t {
    Keep,                                   // nothing to do
    NotAllowed,
    SkyJob,                                 // to the sky class, for aircraft
    StillNeeded,                            // stays in the sky class
    Back,                                   // to the class it came from
    SwitchedOff                             // back to main, because sky classes were turned off
};

struct Answer {
    int cls = kKeepClass;                   // the class to ask for
    Why why = Why::Keep;
    int aircraft = 0;                       // for SkyJob: the aircraft's number
};

// Whether a bot in its sky class can help against this aircraft: its LMG or its Stinger can.
constexpr bool can_help(const Aircraft& a) { return a.enemy && botsky::is_aircraft(a.kind); }

class SkyClasses {
public:
    constexpr void clear() { *this = SkyClasses{}; }

    // How many of this side are in the sky class, or respawn into it (for at most 10 s, like their place).
    constexpr int count(int side, [[maybe_unused]] int now_ms) const {
        int n = 0;
        for (const State& s : state_) {
            if (s.token == 0 || s.side != side) continue;
#ifdef KIT_MUTANT_RESPAWNS_DONT_COUNT
            n += s.in_sky;
#else
            n += s.in_sky || (s.asked && now_ms - s.asked_ms < botsky::kRespawnHoldMs);
#endif
        }
        return n;
    }

    constexpr bool in_sky(int bot, std::uint64_t token) const { return mine(bot, token) && state_[at(bot)].in_sky; }

    // Once per death. list holds every aircraft that is up. A SkyJob answer also takes the bot's place.
    template <std::size_t N>
    constexpr Answer ask(const Ask& a, const std::array<Aircraft, N>& list, int size, botsky::Places& places) {
        Answer out{};
        if (!ok(a.bot) || a.token == 0) return out;
        State& s = state(a.bot, a.token);
        s.side = a.side;
        // It died again before the last request reached it, so that one never counted.
        if (s.asked) drop(a.bot, places);
        const int n = std::min(size, static_cast<int>(N));
        if (a.held == kSkyClass) {
            if (!a.may_choose) return {kKeepClass, Why::NotAllowed, 0};
#ifndef KIT_MUTANT_SWITCH_OFF_KEEPS_THE_CLASS
            if (!a.sky_on) {
                places.drop(a.bot);
                return {kMainClass, Why::SwitchedOff, 0};
            }
#endif
            bool needed = false;
            for (int i = 0; i < n; ++i) {
                const Aircraft& c = list[static_cast<std::size_t>(i)];
                if (!can_help(c)) continue;
                needed = true;
                // Bots in the class get places first, from the mood's start. It keeps the class without one too.
                if (botsky::started(c.answer, c.age_ms, c.kills) && places.take(place_for(a, c)))
                    return {kKeepClass, Why::StillNeeded, c.number};
            }
            if (needed) return {kKeepClass, Why::StillNeeded, 0};
#ifdef KIT_MUTANT_NEVER_GOES_BACK
            return out;
#else
            places.drop(a.bot);
            return {s.came_from, Why::Back, 0};
#endif
        }
        if (!a.sky_on || !a.may_choose || !a.has_sky_class) return {kKeepClass, Why::NotAllowed, 0};
#ifndef KIT_MUTANT_ONE_LIFE_MODES_CHANGE
        if (a.one_life) return {kKeepClass, Why::NotAllowed, 0};
#endif
#ifndef KIT_MUTANT_EASY_BOTS_CHANGE
        if (a.band < kEasyBands) return {kKeepClass, Why::NotAllowed, 0};
#endif
        const int wait = go_after(a.adapts, a.likes_lmg, a.support && a.support_points >= kSupportPoints);
        if (wait == kNever) return {kKeepClass, Why::NotAllowed, 0};

        bool swarm = false;
        for (int i = 0; i < n; ++i) {
            const Aircraft& c = list[static_cast<std::size_t>(i)];
            swarm = swarm || (can_help(c) && c.answer.mood == Mood::Swarm);
        }
#ifndef KIT_MUTANT_NO_SKY_CLASS_LIMIT
        if (count(a.side, a.now_ms) >= (swarm ? kMostSkySwarm : kMostSky)) return out;
#endif
        for (int i = 0; i < n; ++i) {
            const Aircraft& c = list[static_cast<std::size_t>(i)];
            if (!can_help(c) || !botsky::started(c.answer, c.age_ms, c.kills)) continue;
            // A shrug starts late, at its third kill. The time it started isn't known here, so its wait is counted from
            // the normal start (mine).
            if (c.age_ms < c.answer.start_ms + wait) continue;
#ifndef KIT_MUTANT_LEAVING_AIRCRAFT_COUNT
            if (c.left_ms < kMinLeftMs) continue;
#endif
#ifndef KIT_MUTANT_CHANGES_WITHOUT_A_PLACE
            if (!places.take(place_for(a, c))) continue;
#endif
            s.asked = true;
            s.asked_ms = a.now_ms;
            s.asked_from = a.held;
#ifdef KIT_MUTANT_AN_ASK_ALREADY_COUNTS
            s.in_sky = true;
#endif
            return {kSkyClass, Why::SkyJob, c.number};
        }
        return out;
    }

    // The game didn't take the request. The caller must clear it too, so the class watcher can't deliver it later.
    constexpr void refused(int bot, std::uint64_t token, botsky::Places& places) {
        if (mine(bot, token) && state_[at(bot)].asked) drop(bot, places);
    }

    // Once per life, with the class that the bot really has.
    constexpr void spawned(int bot, std::uint64_t token, int cls, int now_ms, botsky::Places& places) {
        if (!ok(bot) || token == 0) return;
        State& s = state(bot, token);
        if (cls == kSkyClass) {
            if (s.asked) s.came_from = s.asked_from;
            places.spawned(bot, now_ms);
            s.in_sky = true;
            s.asked = false;
            return;
        }
#ifdef KIT_MUTANT_A_MISSED_CHANGE_KEEPS_ITS_PLACE
        s.asked = false;
#else
        if (s.asked) drop(bot, places);
#endif
        s.in_sky = false;
        s.came_from = kMainClass;
    }

    // The bot left. Its slot may get another bot, so its place and its skip go too.
    constexpr void left(int bot, std::uint64_t token, botsky::Places& places) {
        if (!mine(bot, token)) return;
        state_[at(bot)] = State{};
        places.forget(bot);
    }

private:
    struct State {
        std::uint64_t token = 0;
        int side = 0;
        bool in_sky = false;                // confirmed by a spawn
        bool asked = false;                 // a request that no spawn has confirmed yet
        int asked_ms = 0;
        int asked_from = kMainClass;
        int came_from = kMainClass;
    };

    // A place for a bot that respawns in the sky class: its LMG where bullets hurt, or its Stinger.
    static constexpr botsky::PlaceAsk place_for(const Ask& a, const Aircraft& c) {
        botsky::PlaceAsk p{};
        p.bot = a.bot;
        p.side = a.side;
        p.aircraft = c.number;
        p.kind = c.kind;
        p.mood = c.answer.mood;
        p.gunner = botsky::bullets_hurt(c.kind);
        p.team_size = a.team_size;
        p.respawning = true;
        p.now_ms = a.now_ms;
        return p;
    }

    static constexpr bool ok(int bot) { return bot >= 0 && bot < kMaxBots; }
    static constexpr std::size_t at(int bot) { return static_cast<std::size_t>(bot); }
    constexpr bool mine(int bot, std::uint64_t token) const { return ok(bot) && token != 0 && state_[at(bot)].token == token; }

    // This connection's state. Another connection in the same slot starts empty.
    constexpr State& state(int bot, std::uint64_t token) {
        State& s = state_[at(bot)];
#ifndef KIT_MUTANT_STATE_PASSES_TO_ANOTHER_BOT
        if (s.token != token) s = State{};
#endif
        s.token = token;
        return s;
    }

    constexpr void drop(int bot, botsky::Places& places) {
        state_[at(bot)].asked = false;
        places.drop(bot);
    }

    std::array<State, kMaxBots> state_{};
};

// ---------------------------------------------------------------- which gun a bot in its sky class uses (3.5, v5)
enum class Gun : std::uint8_t { Lmg, Launcher };

struct GunIn {
    Kind kind = botsky::kNoAircraft;
    bool lmg_loaded = false;
    bool clear_line = false;
    float distance = 0.0f;
    bool gunner_place = false;              // botsky::Places::has()
    Gun now = Gun::Launcher;
    bool in_burst_or_lock = false;          // it's firing its LMG, or its Stinger is locking or locked
};

// The LMG first where bullets hurt, and only while it's loaded, has a clear line, is in range and the bot has a place.
// Otherwise the launcher rule straight away, with no place and no reload first. Never a switch in a burst or a lock.
constexpr Gun sky_class_gun(const GunIn& in) {
#ifndef KIT_MUTANT_SWITCHES_IN_A_BURST
    if (in.in_burst_or_lock) return in.now;
#endif
#ifndef KIT_MUTANT_LMG_AT_THE_AC130
    if (!botsky::bullets_hurt(in.kind)) return Gun::Launcher;
#endif
#ifndef KIT_MUTANT_RELOADS_THE_LMG_FIRST
    if (!in.lmg_loaded) return Gun::Launcher;
#endif
#ifndef KIT_MUTANT_LMG_OUT_OF_RANGE
    if (in.distance > botsky::kGunnerRange) return Gun::Launcher;
#endif
#ifndef KIT_MUTANT_LMG_WITHOUT_A_PLACE
    if (!in.gunner_place) return Gun::Launcher;
#endif
    return in.clear_line ? Gun::Lmg : Gun::Launcher;
}

// =============================================================================
// Unified Sky-Class & Counter-Pick Decision Core
// =============================================================================

// Job class indices matching codlab/games/iw5/kitjobs.py (custom(index + 1)):
constexpr int kCloseClass   = 2;
constexpr int kLongClass    = 3;
constexpr int kSneakyClass  = 4;
constexpr int kRunnerClass  = 5;
constexpr int kSupportClass = 6;
// kSkyClass = 7 (antiair) already defined above
constexpr int kDefendClass  = 8;
constexpr int kScoutClass   = 9;

constexpr int kArchCount = 20;  // matches botnav_brain.hpp ARCH_RUSHER(0)..ARCH_FEMBOY(19)
constexpr int kArchActualBot = 7;

// Map shape thresholds from .btz zones (roofed = sky_exposure < 0.35, never openness):
constexpr float kMapSmallFloorSqU = 5000000.0f;
constexpr float kMapLargeFloorSqU = 12000000.0f;
constexpr float kMapIndoorRoofFrac = 0.36f;

// Counter-pick & favourite-class tracking limits:
constexpr int kMinDeathsForRule5 = 4;        // never in first 3 deaths (deaths 1, 2, 3 blocked)
constexpr int kMinLivesInClass = 4;          // at least 4 lives in current class
constexpr int kTeamChangeCooldownMs = 90000; // 90 s per team
constexpr int kFfaChangeCooldownMs = 45000;  // 45 s whole lobby in FFA
constexpr int kFavFailCauseDeaths = 2;       // 2 more deaths to same cause -> not working
constexpr int kFavFailZeroKillLives = 3;     // 3 lives without a kill -> not working
constexpr int kDeathRingSize = 6;            // largest window is 6 (stubborn: 5 of 6)
constexpr int kMaxBlockedCauses = 6;

// Grudge & Chat constants:
constexpr float kConfirmedGrudgeFloor = 60.0f;
constexpr float kPilotShotDownGrudgeBonus = 20.0f;
constexpr int kChatTeamCooldownMs = 120000;  // 2 minutes shared per team
constexpr int kSkyClassChatPct = 35;
constexpr int kBotAircraftBragPct = 90;

enum class Style : std::uint8_t { None = 0, Hunter, Digger, Duelist, Helper, Copycat };
enum class MapShape : std::uint8_t { Normal = 0, SmallIndoor, Large };

enum class WeaponGroup : std::uint8_t {
    Other = 0,      // ARs, pistols, unlisted — intentionally NO weapon-group answer row
    Sniper = 1,
    Close = 2,      // SMG, shotgun, knife
    Lmg = 3,
    Explosive = 4,
    Aircraft = 5,   // deaths to aircraft NEVER count for rules 4 & 5
};

enum class CauseKind : std::uint8_t { None = 0, Player = 1, Weapon = 2 };

struct Cause {
    CauseKind kind = CauseKind::None;
    std::uint64_t killer_token = 0u;
    bool killer_is_human = false;
    WeaponGroup group = WeaponGroup::Other;       // listed group (for Weapon, or dominant listed group for Player)
    bool use_group_row = false;                   // true for Weapon, or Player when one listed group is strict majority

    constexpr bool same_as(const Cause& o) const noexcept {
        if (kind != o.kind) return false;
        if (kind == CauseKind::Player) return killer_token == o.killer_token;
        if (kind == CauseKind::Weapon) return group == o.group;
        return true;
    }
};

constexpr bool is_fav_class(int cls) noexcept {
    return cls == kCloseClass || cls == kLongClass || cls == kSneakyClass ||
           cls == kRunnerClass || cls == kSupportClass || cls == kDefendClass || cls == kScoutClass;
}

constexpr bool is_listed_weapon_group(WeaponGroup g) noexcept {
    return g == WeaponGroup::Sniper || g == WeaponGroup::Close ||
           g == WeaponGroup::Lmg || g == WeaponGroup::Explosive;
}

// Size wins if a map is both large and indoor.
constexpr MapShape classify_map_shape(float floor_area_sq_u, float roofed_frac) noexcept {
    if (floor_area_sq_u > 0.0f && floor_area_sq_u < kMapSmallFloorSqU) return MapShape::SmallIndoor;
    if (floor_area_sq_u > kMapLargeFloorSqU) return MapShape::Large;
    if (roofed_frac >= kMapIndoorRoofFrac) return MapShape::SmallIndoor;
    return MapShape::Normal;
}

struct PersonalitySpec {
    Style style = Style::None;
    std::array<int, 4> favs{};
    bool never_adapts = false;  // Sniper, Knife Rambo (adapts == 0)
};

// 20-personality class bag table, indexed by botnav_brain.hpp ArchetypeId (0..19).
constexpr PersonalitySpec personality_spec(int arch_id) noexcept {
    switch (arch_id) {
        case 0:  return {Style::Hunter,  {kRunnerClass, kCloseClass, kSneakyClass, kSupportClass}, false};  // Rusher
        case 1:  return {Style::Digger,  {kDefendClass, kSneakyClass, kCloseClass, kSupportClass}, false};  // Camper
        case 2:  return {Style::None,    {0, 0, 0, 0}, true};                                               // Sniper
        case 3:  return {Style::Duelist, {kRunnerClass, kCloseClass, kSneakyClass, kDefendClass}, false};   // Quickscoper
        case 4:  return {Style::Hunter,  {kCloseClass, kDefendClass, kSupportClass, kRunnerClass}, false};  // Demolitionist
        case 5:  return {Style::None,    {0, 0, 0, 0}, true};                                               // Knife Rambo
        case 6:  return {Style::Hunter,  {kRunnerClass, kLongClass, kCloseClass, kSneakyClass}, false};     // Sweat
        case 7:  return {Style::Copycat, {kCloseClass, kLongClass, kSupportClass, kRunnerClass}, false};    // Actual Bot
        case 8:  return {Style::Helper,  {kSupportClass, kDefendClass, kScoutClass, kRunnerClass}, false};  // Team Player
        case 9:  return {Style::Digger,  {kSneakyClass, kDefendClass, kScoutClass, kSupportClass}, false};  // Coward
        case 10: return {Style::Hunter,  {kSupportClass, kCloseClass, kRunnerClass, kSneakyClass}, false};  // Loudmouth
        case 11: return {Style::Hunter,  {kLongClass, kCloseClass, kRunnerClass, kSneakyClass}, false};     // Streamer
        case 12: return {Style::Hunter,  {kSneakyClass, kCloseClass, kRunnerClass, kSupportClass}, false};  // Gremlin
        case 13: return {Style::Helper,  {kSupportClass, kRunnerClass, kDefendClass, kScoutClass}, false};    // Rifleman
        case 14: return {Style::Hunter,  {kSneakyClass, kScoutClass, kCloseClass, kRunnerClass}, false};    // Lurker
        case 15: return {Style::Hunter,  {kCloseClass, kSupportClass, kRunnerClass, kDefendClass}, false};  // Pointman
        case 16: return {Style::Digger,  {kCloseClass, kScoutClass, kRunnerClass, kSneakyClass}, false};    // Heavy
        case 17: return {Style::Duelist, {kLongClass, kScoutClass, kCloseClass, kSneakyClass}, false};      // Marksman
        case 18: return {Style::Digger,  {kDefendClass, kSneakyClass, kRunnerClass, kCloseClass}, false};   // Corner Rat
        case 19: return {Style::Hunter,  {kRunnerClass, kCloseClass, kSneakyClass, kSupportClass}, false};  // Furry Femboy
        default: return {Style::None,    {0, 0, 0, 0}, true};
    }
}

struct Bag {
    Style style = Style::None;
    bool has_sky = false;
    int fav_count = 0;
    std::array<int, 3> favs{};

    constexpr bool contains_fav(int cls) const noexcept {
        for (int i = 0; i < fav_count; ++i) {
            if (favs[static_cast<std::size_t>(i)] == cls) return true;
        }
        return false;
    }
};

// Build a bot's bag (main + optional sky + up to 3 favourites really different from main).
// diff_mask bit (1u << cls) is 1 iff kit_bag_v1 confirmed class `cls` is really different from main.
// map_shape only reorders favourites already in the personality's list — it NEVER adds one.
constexpr Bag build_bag(int arch_id, std::uint32_t diff_mask, bool has_sky, MapShape map_shape) noexcept {
    Bag out{};
    const PersonalitySpec sp = personality_spec(arch_id);
    out.style = sp.style;
    out.has_sky = has_sky && !sp.never_adapts;
    if (sp.never_adapts || sp.style == Style::None) return out;

    std::array<int, 4> ordered{};
    int n_ord = 0;
    auto is_promoted = [map_shape](int cls) {
        if (map_shape == MapShape::SmallIndoor) return cls == kCloseClass || cls == kRunnerClass;
        if (map_shape == MapShape::Large) return cls == kLongClass || cls == kScoutClass;
        return false;
    };
    for (int pass = 0; pass < 2; ++pass) {
        for (int cls : sp.favs) {
            if (cls <= 0) continue;
            if (is_promoted(cls) != (pass == 0)) continue;
            ordered[static_cast<std::size_t>(n_ord++)] = cls;
        }
    }
    for (int i = 0; i < n_ord && out.fav_count < 3; ++i) {
        const int cls = ordered[static_cast<std::size_t>(i)];
        if ((diff_mask & (1u << static_cast<unsigned>(cls))) == 0u) continue;
        out.favs[static_cast<std::size_t>(out.fav_count++)] = cls;
    }
    return out;
}

// Counter-pick answer table: returns first matching class in the bot's bag, or kKeepClass if none is.
constexpr int pick_answer_class(const Bag& bag, const Cause& cause) noexcept {
    if (bag.style == Style::None || cause.kind == CauseKind::None) return kKeepClass;
    std::array<int, 4> row{};
    int n = 0;
    auto set = [&](std::initializer_list<int> list) {
        n = 0;
        for (int c : list) row[static_cast<std::size_t>(n++)] = c;
    };
    const bool use_grp = cause.use_group_row && is_listed_weapon_group(cause.group);
    if (use_grp) {
        switch (cause.group) {
            case WeaponGroup::Sniper:
                switch (bag.style) {
                    case Style::Hunter:  set({kSneakyClass, kRunnerClass, kLongClass}); break;
                    case Style::Digger:  set({kSneakyClass, kDefendClass, kScoutClass}); break;
                    case Style::Duelist: set({kLongClass, kScoutClass, kSneakyClass}); break;
                    case Style::Helper:  set({kSupportClass, kScoutClass, kRunnerClass}); break;
                    case Style::Copycat: set({kLongClass}); break;
                    default: break;
                }
                break;
            case WeaponGroup::Close:
                switch (bag.style) {
                    case Style::Hunter:  set({kCloseClass, kSupportClass, kRunnerClass}); break;
                    case Style::Digger:  set({kDefendClass, kCloseClass}); break;
                    case Style::Duelist: set({kDefendClass, kCloseClass}); break;
                    case Style::Helper:  set({kDefendClass, kSupportClass}); break;
                    case Style::Copycat: set({kCloseClass}); break;
                    default: break;
                }
                break;
            case WeaponGroup::Lmg:
                switch (bag.style) {
                    case Style::Hunter:  set({kSneakyClass, kRunnerClass, kLongClass}); break;
                    case Style::Digger:  set({kSneakyClass, kScoutClass}); break;
                    case Style::Duelist: set({kLongClass, kScoutClass, kSneakyClass}); break;
                    case Style::Helper:  set({kSupportClass, kRunnerClass}); break;
                    case Style::Copycat: set({kSupportClass}); break;
                    default: break;
                }
                break;
            case WeaponGroup::Explosive:
                switch (bag.style) {
                    case Style::Hunter:  set({kDefendClass, kSupportClass, kRunnerClass}); break;
                    case Style::Digger:  set({kDefendClass, kScoutClass, kRunnerClass}); break;
                    case Style::Duelist: set({kDefendClass, kSneakyClass}); break;
                    case Style::Helper:  set({kDefendClass, kSupportClass}); break;
                    case Style::Copycat: set({kRunnerClass}); break;
                    default: break;
                }
                break;
            default: break;
        }
    } else if (cause.kind == CauseKind::Player) {
        // "One player" row
        switch (bag.style) {
            case Style::Hunter:  set({kSneakyClass, kCloseClass, kLongClass, kRunnerClass}); break;
            case Style::Digger:  set({kDefendClass, kSneakyClass, kCloseClass}); break;
            case Style::Duelist: set({kLongClass, kScoutClass, kRunnerClass}); break;
            case Style::Helper:  set({kScoutClass, kSupportClass, kRunnerClass}); break;
            case Style::Copycat: set({kRunnerClass}); break;
            default: break;
        }
    }
    for (int i = 0; i < n; ++i) {
        const int cls = row[static_cast<std::size_t>(i)];
#ifdef KIT_MUTANT_CLASS_OUTSIDE_BAG
        return cls;
#else
        if (bag.contains_fav(cls)) return cls;
#endif
    }
    return kKeepClass;
}

enum class FullWhy : std::uint8_t {
    Keep = 0,
    NotAllowed,
    SkyJob,
    StillNeeded,
    SkyBack,
    SwitchedOff,
    FavWorking,
    FavFailed,
    FavSettled,
    ReasonPlayer,
    ReasonWeapon,
};

enum class ChatKind : std::uint8_t {
    None = 0,
    CounterPlayer,   // counter_player with killer name
    CounterClose,    // counter ("close")
    CounterRange,    // counter ("range")
    EnvyGun,         // envy (Actual Bot copying sniper/close gun)
    SkyClass,        // short sky-class line (35%)
    SkyDown,         // aircraft shoot-down brag (names pilot if present)
};

struct Rule5Eval {
    bool qualified = false;
    int cls = kKeepClass;
    Cause cause{};
    int blocked_by = 0;  // 0=ok, 1=adapts0, 2=first3deaths, 3=lives<4, 4=already_used, 5=team_cd, 6=support, 7=no_cause, 8=cause_blocked, 9=no_bag_answer
};

struct FullAsk {
    Ask sky{};                      // Sky-class ask fields (bot, token, side, team_size, now_ms, sky_on, may_choose, has_sky_class, one_life, band, adapts, likes_lmg, support, support_points, held)
    bool class_change_on = false;   // bots_class_change == 1
    bool is_ffa = false;            // true in FFA (shared 45 s cooldown instead of 90 s per team)
    int arch_id = 0;                // 0..19 (used for Actual Bot envy chat)
};

struct FullAnswer {
    int cls = kKeepClass;
    FullWhy why = FullWhy::Keep;
    int aircraft = 0;               // for SkyJob / StillNeeded
    Cause cause{};                  // for ReasonPlayer / ReasonWeapon / FavFailed / FavSettled
    Rule5Eval shadow_rule5{};       // always populated (even when bots_class_change==0) for shadow telemetry
};

struct SpawnOut {
    bool confirmed_change = false;
    bool confirmed_sky = false;
    bool confirmed_reason = false;
    std::uint64_t grudge_target_token = 0u;
    float grudge_floor = 0.0f;      // 60.0f ONLY on confirmed player-caused spawn (0 otherwise!)
    ChatKind chat = ChatKind::None;
    std::uint64_t chat_subject_token = 0u;
    bool chat_human_subject = false;
};

struct SkyDownOut {
    ChatKind chat = ChatKind::None;
    bool name_pilot = false;
    float bot_pilot_grudge_add = 0.0f;
};

// Confirmed spawn raises grudge to at least 60; NEVER lowers an existing higher grudge!
constexpr float apply_confirmed_grudge(float existing_grudge, float floor_val) noexcept {
#ifdef KIT_MUTANT_GRUDGE_LOWERS_EXISTING
    return (floor_val > 0.0f) ? floor_val : existing_grudge;
#else
    return (floor_val > existing_grudge) ? floor_val : existing_grudge;
#endif
}

// Shooting an aircraft down — always brags if human called it, otherwise 90%; never uses 2-min limit.
constexpr SkyDownOut on_aircraft_shot_down(bool pilot_is_human, bool pilot_present, int roll_0_99) noexcept {
    SkyDownOut out{};
    const bool brag = pilot_is_human || (roll_0_99 >= 0 && roll_0_99 < kBotAircraftBragPct);
    if (brag) {
        out.chat = ChatKind::SkyDown;
        out.name_pilot = pilot_present;
    }
    if (!pilot_is_human && pilot_present) {
        out.bot_pilot_grudge_add = kPilotShotDownGrudgeBonus;
    }
    return out;
}

class KitManager {
public:
    constexpr void clear() noexcept { *this = KitManager{}; }

    constexpr const SkyClasses& sky() const noexcept { return sky_; }

    // Set/update bot's bag (kit_bag_v1). Rebuilding a bot's classes updates the bag
    // while PRESERVING its used allowance, death history, and blocked causes!
    constexpr void set_bag(int bot, std::uint64_t token, int arch_id,
                           std::uint32_t diff_mask, bool has_sky, MapShape map_shape) noexcept {
        if (!ok(bot) || token == 0u) return;
        BotState& s = state(bot, token);
        s.arch_id = arch_id;
        s.bag = build_bag(arch_id, diff_mask, has_sky, map_shape);
    }

    constexpr const Bag* bag_of(int bot, std::uint64_t token) const noexcept {
        if (!mine(bot, token)) return nullptr;
        return &bots_[at(bot)].bag;
    }

    // Record an enemy kill of this bot (kit_death_v1).
    // Deaths to aircraft do NOT count for counter-pick rules 4 and 5.
    constexpr void record_death(int bot, std::uint64_t token, std::uint64_t killer_token,
                                bool killer_is_human, WeaponGroup group) noexcept {
        if (!ok(bot) || token == 0u) return;
        BotState& s = state(bot, token);
#ifndef KIT_MUTANT_AIRCRAFT_DEATH_COUNTS_RULE5
        if (group == WeaponGroup::Aircraft) return;
#endif
        ++s.total_deaths;
        if (is_fav_class(s.held_class)) {
            ++s.fav_deaths;
            if (s.fav_life_kills == 0) ++s.fav_zero_kill_lives;
            if (s.fav_cause.kind == CauseKind::Player && killer_token == s.fav_cause.killer_token) {
                ++s.fav_cause_deaths;
            } else if (s.fav_cause.kind == CauseKind::Weapon && group == s.fav_cause.group) {
                ++s.fav_cause_deaths;
            }
        }
        s.deaths[static_cast<std::size_t>(s.death_head)] = DeathRec{killer_token, killer_is_human, group};
        s.death_head = (s.death_head + 1) % kDeathRingSize;
        if (s.death_count < kDeathRingSize) ++s.death_count;
    }

    // Record a kill made by this bot (for Rule 4 settled & working checks).
    constexpr void record_kill(int bot, std::uint64_t token, std::uint64_t victim_token) noexcept {
        if (!mine(bot, token)) return;
        BotState& s = bots_[at(bot)];
        if (is_fav_class(s.held_class)) {
            ++s.fav_kills;
            ++s.fav_life_kills;
            s.fav_zero_kill_lives = 0;
            if (s.fav_cause.kind == CauseKind::Player && victim_token == s.fav_cause.killer_token) {
                s.fav_settled = true;
            }
        }
    }

    // Notify that a player/bot left the match (settles any pending Player cause against them).
    constexpr void player_left(std::uint64_t left_token) noexcept {
        if (left_token == 0u) return;
        for (BotState& s : bots_) {
            if (s.token == 0u) continue;
            if (is_fav_class(s.held_class) && s.fav_cause.kind == CauseKind::Player &&
                s.fav_cause.killer_token == left_token) {
                s.fav_settled = true;
            }
        }
    }

    // Bot disconnected (frees slot, sky place & connection state).
    constexpr void bot_left(int bot, std::uint64_t token, botsky::Places& places) noexcept {
        sky_.left(bot, token, places);
        if (mine(bot, token)) {
            bots_[at(bot)] = BotState{};
        }
        player_left(token);
    }

    // Request refused by game (costs nothing, grants no grudge, frees sky place).
    constexpr void refused(int bot, std::uint64_t token, botsky::Places& places) noexcept {
        sky_.refused(bot, token, places);
        if (mine(bot, token)) {
            bots_[at(bot)].pending_reason = false;
            bots_[at(bot)].pending_cls = kKeepClass;
            bots_[at(bot)].pending_cause = Cause{};
        }
    }

    // Inspect pending grudge (must be 0 before spawn!).
    constexpr float pending_grudge(int bot, std::uint64_t token) const noexcept {
        if (!mine(bot, token)) return 0.0f;
        return bots_[at(bot)].early_grudge;
    }

    constexpr bool cause_is_blocked(int bot, std::uint64_t token, const Cause& c) const noexcept {
        if (!mine(bot, token)) return false;
        return is_cause_blocked(bots_[at(bot)], c);
    }

    // Once per death (kit_ask_v1): evaluates rules 1 -> 2 -> 3 -> 4 -> 5 in exact priority order,
    // and ALWAYS populates shadow_rule5 for telemetry even when bots_class_change == 0.
    template <std::size_t N>
    constexpr FullAnswer ask(const FullAsk& fa, const std::array<Aircraft, N>& list, int size,
                             botsky::Places& places) noexcept {
        FullAnswer out{};
        const Ask& a = fa.sky;
        if (!ok(a.bot) || a.token == 0u) return out;
        BotState& s = state(a.bot, a.token);
        s.side = a.side;
        s.arch_id = fa.arch_id;
        s.held_class = a.held;
        s.pending_reason = false;
        s.pending_cls = kKeepClass;
        s.pending_cause = Cause{};

        // Always compute Rule 5 shadow telemetry even when bots_class_change == 0.
        out.shadow_rule5 = eval_rule5(s, fa);

        // Rule 1: Not allowed (mode/test/snapshot/adapts==0).
        if (!a.may_choose || a.adapts <= 0) {
            out.why = FullWhy::NotAllowed;
            return out;
        }
        if (!a.sky_on && !fa.class_change_on) {
            if (a.held == kSkyClass) {
                places.drop(a.bot);
                out.cls = kMainClass;
                out.why = FullWhy::SwitchedOff;
                return out;
            }
            if (is_fav_class(a.held)) {
                out.cls = kMainClass;
                out.why = FullWhy::SwitchedOff;
                return out;
            }
            out.why = FullWhy::NotAllowed;
            return out;
        }

        // Rule 2 & Rule 3: Sky needs someone / already in sky class (delegated to SkyClasses).
        if (a.held == kSkyClass) {
            const Answer sa = sky_.ask(a, list, size, places);
            out.cls = sa.cls;
            out.aircraft = sa.aircraft;
            if (sa.why == Why::SwitchedOff) out.why = FullWhy::SwitchedOff;
            else if (sa.why == Why::StillNeeded) out.why = FullWhy::StillNeeded;
            else if (sa.why == Why::Back) out.why = FullWhy::SkyBack;
            else out.why = FullWhy::Keep;
            return out;
        }
        if (a.sky_on) {
            const Answer sa = sky_.ask(a, list, size, places);
            if (sa.why == Why::SkyJob) {
                out.cls = sa.cls;
                out.why = FullWhy::SkyJob;
                out.aircraft = sa.aircraft;
                return out;
            }
        }

        // Rule 4: In a favourite class.
        if (is_fav_class(a.held)) {
            if (!fa.class_change_on) {
                out.cls = kMainClass;
                out.why = FullWhy::SwitchedOff;
                return out;
            }
            const bool not_working = (s.fav_cause_deaths >= kFavFailCauseDeaths) ||
                                     (s.fav_zero_kill_lives >= kFavFailZeroKillLives);
            if (not_working) {
                block_cause(s, s.fav_cause);
                out.cls = kMainClass;
                out.why = FullWhy::FavFailed;
                out.cause = s.fav_cause;
                return out;
            }
            const bool settled_back = s.fav_settled && (s.fav_kills <= s.fav_deaths);
            if (settled_back) {
                out.cls = kMainClass;
                out.why = FullWhy::FavSettled;
                out.cause = s.fav_cause;
                return out;
            }
#ifdef KIT_MUTANT_WORKING_FAV_DROPPED
            out.cls = kMainClass;
            out.why = FullWhy::FavSettled;
            return out;
#else
            out.why = FullWhy::FavWorking;
            return out;
#endif
        }

        // Rule 5: What keeps killing it (only acts when bots_class_change == 1).
#ifndef KIT_MUTANT_OFF_SWITCH_ACTS
        if (!fa.class_change_on) {
            out.why = FullWhy::Keep;
            return out;
        }
#endif
        if (out.shadow_rule5.qualified && out.shadow_rule5.cls != kKeepClass) {
            s.pending_reason = true;
            s.pending_cls = out.shadow_rule5.cls;
            s.pending_cause = out.shadow_rule5.cause;
#ifdef KIT_MUTANT_GRUDGE_BEFORE_SPAWN
            if (s.pending_cause.kind == CauseKind::Player) {
                s.early_grudge = kConfirmedGrudgeFloor;
            }
#endif
            out.cls = out.shadow_rule5.cls;
            out.cause = out.shadow_rule5.cause;
            out.why = (out.cause.kind == CauseKind::Player) ? FullWhy::ReasonPlayer : FullWhy::ReasonWeapon;
            return out;
        }
        return out;
    }

    // Once per life (kit_spawned_v1): confirms actual spawned class.
    // ONLY this consumes the bot's allowance, starts the team/FFA cooldown, raises grudge >= 60, and triggers chat!
    constexpr SpawnOut spawned(int bot, std::uint64_t token, int side, bool is_ffa, int cls,
                               int now_ms, int chat_roll_0_99, botsky::Places& places) noexcept {
        SpawnOut out{};
        if (!ok(bot) || token == 0u) return out;
        BotState& s = state(bot, token);
        s.side = side;

        const bool was_sky = sky_.in_sky(bot, token);
        const bool was_asked_sky = (cls == kSkyClass) && !was_sky;
        sky_.spawned(bot, token, cls, now_ms, places);

        if (cls != s.held_class) {
            s.held_class = cls;
            s.lives_in_class = 1;
        } else {
            ++s.lives_in_class;
        }
        s.fav_life_kills = 0;

        // Confirmed spawn in sky class
        if (cls == kSkyClass) {
            s.pending_reason = false;
            s.pending_cls = kKeepClass;
            if (was_asked_sky) {
                out.confirmed_change = true;
                out.confirmed_sky = true;
                if (chat_roll_0_99 >= 0 && chat_roll_0_99 < kSkyClassChatPct && can_team_chat(side, now_ms)) {
                    stamp_team_chat(side, now_ms);
                    out.chat = ChatKind::SkyClass;
                }
            }
            return out;
        }

        // Confirmed spawn in requested favourite class (Rule 5)
        if (s.pending_reason && cls == s.pending_cls && is_fav_class(cls)) {
            const Cause c = s.pending_cause;
            s.pending_reason = false;
            s.pending_cls = kKeepClass;
            s.pending_cause = Cause{};
            s.used_reason_change = true;
            s.fav_cause = c;
            s.fav_kills = 0;
            s.fav_deaths = 0;
            s.fav_cause_deaths = 0;
            s.fav_zero_kill_lives = 0;
            s.fav_settled = false;
            stamp_change_cooldown(side, is_ffa, now_ms);

            out.confirmed_change = true;
            out.confirmed_reason = true;
            if (c.kind == CauseKind::Player) {
                out.grudge_target_token = c.killer_token;
                out.grudge_floor = kConfirmedGrudgeFloor;
                out.chat_subject_token = c.killer_token;
                out.chat_human_subject = c.killer_is_human;
                if (c.killer_is_human) {
#ifndef KIT_MUTANT_HUMAN_CHAT_SKIPPED
                    out.chat = ChatKind::CounterPlayer;  // ALWAYS fires for a human!
#endif
                } else if (can_team_chat(side, now_ms)) {
                    stamp_team_chat(side, now_ms);
                    out.chat = ChatKind::CounterPlayer;
                }
            } else if (c.kind == CauseKind::Weapon) {
                if (c.group == WeaponGroup::Close || c.group == WeaponGroup::Sniper) {
                    if (can_team_chat(side, now_ms)) {
                        stamp_team_chat(side, now_ms);
                        if (s.arch_id == kArchActualBot) {
                            out.chat = ChatKind::EnvyGun;
                        } else {
                            out.chat = (c.group == WeaponGroup::Close) ? ChatKind::CounterClose : ChatKind::CounterRange;
                        }
                    }
                }
            }
            return out;
        }

        // Missed/aborted request or returned to main -> pending reason costs NOTHING!
        s.pending_reason = false;
        s.pending_cls = kKeepClass;
        s.pending_cause = Cause{};
        if (!is_fav_class(cls)) {
            s.fav_cause = Cause{};
            s.fav_kills = 0;
            s.fav_deaths = 0;
            s.fav_cause_deaths = 0;
            s.fav_zero_kill_lives = 0;
            s.fav_settled = false;
        }
        return out;
    }

private:
    struct DeathRec {
        std::uint64_t killer_token = 0u;
        bool killer_is_human = false;
        WeaponGroup group = WeaponGroup::Other;
    };

    struct BotState {
        std::uint64_t token = 0u;
        int side = 0;
        int arch_id = 0;
        Bag bag{};
        int held_class = kMainClass;
        int lives_in_class = 0;
        int total_deaths = 0;
        bool used_reason_change = false;
        bool pending_reason = false;
        int pending_cls = kKeepClass;
        Cause pending_cause{};
        float early_grudge = 0.0f;

        // Active favourite tracking (Rule 4)
        Cause fav_cause{};
        int fav_kills = 0;
        int fav_deaths = 0;
        int fav_life_kills = 0;
        int fav_cause_deaths = 0;
        int fav_zero_kill_lives = 0;
        bool fav_settled = false;

        // Recent non-aircraft enemy deaths (ring of up to 6)
        std::array<DeathRec, kDeathRingSize> deaths{};
        int death_head = 0;
        int death_count = 0;

        // Blocked causes for this match
        std::array<Cause, kMaxBlockedCauses> blocked{};
        int blocked_count = 0;
    };

    static constexpr bool ok(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }
    static constexpr std::size_t at(int bot) noexcept { return static_cast<std::size_t>(bot); }
    static constexpr int team_idx(int side) noexcept { return (side == 1) ? 1 : ((side == 2) ? 2 : 0); }

    constexpr bool mine(int bot, std::uint64_t token) const noexcept {
        return ok(bot) && token != 0u && bots_[at(bot)].token == token;
    }

    constexpr BotState& state(int bot, std::uint64_t token) noexcept {
        BotState& s = bots_[at(bot)];
#ifndef KIT_MUTANT_STATE_PASSES_TO_ANOTHER_BOT
        if (s.token != token) s = BotState{};
#endif
        s.token = token;
        return s;
    }

    constexpr bool is_cause_blocked(const BotState& s, const Cause& c) const noexcept {
#ifdef KIT_MUTANT_BLOCKED_CAUSE_RETURNS
        (void)s; (void)c;
        return false;
#else
        for (int i = 0; i < s.blocked_count; ++i) {
            if (s.blocked[static_cast<std::size_t>(i)].same_as(c)) return true;
        }
        return false;
#endif
    }

    constexpr void block_cause(BotState& s, const Cause& c) noexcept {
        if (c.kind == CauseKind::None || is_cause_blocked(s, c)) return;
        if (s.blocked_count < kMaxBlockedCauses) {
            s.blocked[static_cast<std::size_t>(s.blocked_count++)] = c;
        }
    }

    constexpr bool on_change_cooldown(int side, bool is_ffa, int now_ms) const noexcept {
#ifdef KIT_MUTANT_TEAM_COOLDOWN_IGNORED
        (void)side; (void)is_ffa; (void)now_ms;
        return false;
#else
        if (is_ffa) {
            return has_ffa_change_ && (now_ms - last_ffa_change_ms_ < kFfaChangeCooldownMs);
        }
        const int idx = team_idx(side);
        return has_team_change_[static_cast<std::size_t>(idx)] &&
               (now_ms - last_team_change_ms_[static_cast<std::size_t>(idx)] < kTeamChangeCooldownMs);
#endif
    }

    constexpr void stamp_change_cooldown(int side, bool is_ffa, int now_ms) noexcept {
        if (is_ffa) {
            has_ffa_change_ = true;
            last_ffa_change_ms_ = now_ms;
        } else {
            const int idx = team_idx(side);
            has_team_change_[static_cast<std::size_t>(idx)] = true;
            last_team_change_ms_[static_cast<std::size_t>(idx)] = now_ms;
        }
    }

    constexpr bool can_team_chat(int side, int now_ms) const noexcept {
        const int idx = team_idx(side);
        return !has_team_chat_[static_cast<std::size_t>(idx)] ||
               (now_ms - last_team_chat_ms_[static_cast<std::size_t>(idx)] >= kChatTeamCooldownMs);
    }

    constexpr void stamp_team_chat(int side, int now_ms) noexcept {
        const int idx = team_idx(side);
        has_team_chat_[static_cast<std::size_t>(idx)] = true;
        last_team_chat_ms_[static_cast<std::size_t>(idx)] = now_ms;
    }

    // Rule 5 evaluation (used both for live Rule 5 and always-on shadow telemetry).
    constexpr Rule5Eval eval_rule5(const BotState& s, const FullAsk& fa) const noexcept {
        Rule5Eval r{};
        const Ask& a = fa.sky;
        if (a.adapts <= 0) { r.blocked_by = 1; return r; }
#ifndef KIT_MUTANT_FIRST_3_DEATHS_CHANGE
        if (s.total_deaths < kMinDeathsForRule5) { r.blocked_by = 2; return r; }
#endif
#ifndef KIT_MUTANT_LIVES_IN_CLASS_IGNORED
        if (s.lives_in_class < kMinLivesInClass) { r.blocked_by = 3; return r; }
#endif
#ifndef KIT_MUTANT_SECOND_CHANGE_ALLOWED
        if (s.used_reason_change) { r.blocked_by = 4; return r; }
#endif
        if (on_change_cooldown(a.side, fa.is_ffa, a.now_ms)) { r.blocked_by = 5; return r; }
#ifndef KIT_MUTANT_SUPPORT_RULE5_IGNORED
        if (a.support && a.support_points >= kSupportPoints) { r.blocked_by = 6; return r; }
#endif

        // Window & base threshold by adapts: willing(60+) 3/4, normal(20-59) 4/5, stubborn(1-19) 5/6.
        const int window = (a.adapts >= kWillingAdapts) ? 4 : ((a.adapts >= kNormalAdapts) ? 5 : 6);
        const int base_need = window - 1;
        const int n_rec = std::min(s.death_count, window);
        if (n_rec <= 0) { r.blocked_by = 7; return r; }

        // Gather the last `n_rec` deaths in chronological slice.
        std::array<DeathRec, kDeathRingSize> recent{};
        for (int i = 0; i < n_rec; ++i) {
            const int idx = (s.death_head - 1 - i + kDeathRingSize) % kDeathRingSize;
            recent[static_cast<std::size_t>(i)] = s.deaths[static_cast<std::size_t>(idx)];
        }

        // Priority 1: Same player (human counts 1 death sooner; if both human & bot qualify, human wins!).
        Cause best_human{};
        int best_human_cnt = 0;
        Cause best_bot{};
        int best_bot_cnt = 0;

        for (int i = 0; i < n_rec; ++i) {
            const std::uint64_t kt = recent[static_cast<std::size_t>(i)].killer_token;
            if (kt == 0u) continue;
            bool seen = false;
            for (int p = 0; p < i; ++p) {
                if (recent[static_cast<std::size_t>(p)].killer_token == kt) { seen = true; break; }
            }
            if (seen) continue;

            int cnt = 0;
            bool is_human = recent[static_cast<std::size_t>(i)].killer_is_human;
            std::array<int, 5> grp_cnt{};
            for (int j = 0; j < n_rec; ++j) {
                if (recent[static_cast<std::size_t>(j)].killer_token != kt) continue;
                ++cnt;
                if (recent[static_cast<std::size_t>(j)].killer_is_human) is_human = true;
                const auto g = static_cast<int>(recent[static_cast<std::size_t>(j)].group);
                if (g >= 1 && g <= 4) ++grp_cnt[static_cast<std::size_t>(g)];
            }
            int need = base_need;
#ifdef KIT_MUTANT_BOT_GETS_SOONER_RULE
            need = base_need - 1;
#elif defined(KIT_MUTANT_HUMAN_MISSING_SOONER_RULE)
            need = base_need;
#else
            if (is_human) need = base_need - 1;
#endif
            if (cnt < need) continue;

            // Strict majority of a listed weapon group -> use that group's answer row.
            WeaponGroup dom_grp = WeaponGroup::Other;
            bool use_grp = false;
            for (int g = 1; g <= 4; ++g) {
                if (grp_cnt[static_cast<std::size_t>(g)] * 2 > cnt) {
                    dom_grp = static_cast<WeaponGroup>(g);
                    use_grp = true;
                    break;
                }
            }
            Cause c{CauseKind::Player, kt, is_human, dom_grp, use_grp};
            if (is_cause_blocked(s, c)) continue;

            if (is_human) {
                if (cnt > best_human_cnt) { best_human_cnt = cnt; best_human = c; }
            } else {
                if (cnt > best_bot_cnt) { best_bot_cnt = cnt; best_bot = c; }
            }
        }

        if (best_human_cnt > 0 || best_bot_cnt > 0) {
            const Cause win = (best_human_cnt > 0) ? best_human : best_bot;
            const int cls = pick_answer_class(s.bag, win);
            r.cause = win;
            if (cls == kKeepClass) { r.blocked_by = 9; return r; }
            r.qualified = true;
            r.cls = cls;
            return r;
        }

        // Priority 2: Same listed weapon group (ARs / Other excluded; always uses full base_need).
        WeaponGroup best_grp = WeaponGroup::Other;
        int best_grp_cnt = 0;
        for (int g = 1; g <= 4; ++g) {
            const auto wg = static_cast<WeaponGroup>(g);
            int cnt = 0;
            for (int j = 0; j < n_rec; ++j) {
                if (recent[static_cast<std::size_t>(j)].group == wg) ++cnt;
            }
            if (cnt < base_need) continue;
            Cause c{CauseKind::Weapon, 0u, false, wg, true};
            if (is_cause_blocked(s, c)) continue;
            if (cnt > best_grp_cnt) { best_grp_cnt = cnt; best_grp = wg; }
        }
        if (best_grp_cnt > 0) {
            Cause win{CauseKind::Weapon, 0u, false, best_grp, true};
            const int cls = pick_answer_class(s.bag, win);
            r.cause = win;
            if (cls == kKeepClass) { r.blocked_by = 9; return r; }
            r.qualified = true;
            r.cls = cls;
            return r;
        }

        r.blocked_by = 7;
        return r;
    }

    SkyClasses sky_{};
    std::array<BotState, kMaxBots> bots_{};
    std::array<bool, 3> has_team_change_{};
    std::array<int, 3> last_team_change_ms_{};
    bool has_ffa_change_ = false;
    int last_ffa_change_ms_ = 0;
    std::array<bool, 3> has_team_chat_{};
    std::array<int, 3> last_team_chat_ms_{};
};

}  // namespace botkit
