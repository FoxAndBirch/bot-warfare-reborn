#pragma once
#include "hal/game_traits.hpp"
// A bot on the move glances through a doorway it passes, but only if an enemy might be in that room.
//
// Pure engine-free logic. The only output is a point to look at:
// there is no speed, stance or goal in it, so it cannot slow a bot down, in a safe room or anywhere else.
//
// WHERE. Only a real doorway of the zone the bot is in: a walk exit the zone maker marked as pinched by walls (up to
// 130 units wide) and not one of its artificial cuts over open ground. 64 to 700 units away, and within 80 degrees of
// the way the bot moves (30 while sprinting, so the look does not end the sprint). Never standing still.
//
// WHEN. An enemy might be there if both hold:
//   1. the belief expects at least kMinExpected enemies in the room;
//   2. the room is not safe. It is safe if the belief expects fewer than kSafeExpected enemies there and a living
//      teammate (not the bot itself) is closer to it, by walking time and more than 2.5 s ahead, than every zone
//      with 0.20 or more expected enemies (expected_enemies only, zero fight_heat). Without teammates (free-for-all) no room is safe.
// The belief is the team's. Nothing here reads where an enemy really is.
//
// HOW. One glance of 350 to 600 ms, then a pause of 1.5 to 3 s, and not the same room again for 8 s (the last eight
// rooms). Only six careful archetypes do it (kCheckers).
//
// It overrides nothing: no glance with a target, a kill-tail look, a strong belief look (0.30 or more, today's
// pre-aim), or when look_free is false. The switch is bots_room_check, off by default. Off: nothing is looked at and
// no wall is checked, but the glances are still counted, so runs with it on and off can be compared on `could`. Only
// the wall check can make them differ, because a blocked doorway starts no glance.
//
// WIRING (in botnav_body_glue.inl): call step() once per body step, after every other look (the script's, the
// brain's, the lost-sight, near-miss and hear looks) and before the corridor step. out -> look_mode = OverrideSoft,
// look_pt, has_look_pt. Nothing else may be changed from here. Call clear(bot) on death, spawn and disconnect, and
// clear_all() at a round or map change.
#include "botnav_archetype_style.hpp"
#include "botnav_skill_sheet.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botroom {

// The same size as botbody::kBotBodyMaxSlots; the glue asserts it.
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr std::uint8_t kNoZone = 0xFFu;        // botnav::belief::kNoZone
constexpr std::uint16_t kUnreachable = 0xFFFFu;  // botnav::btz::kWalkUnreachable

// botnav::btz: kLinkWalk, kExitFlagChoke and kExitFlagVoronoiCut. The glue asserts them.
constexpr std::uint8_t kWalkLink = 0u;
constexpr std::uint8_t kDoorFlag = 0x02u;
constexpr std::uint8_t kArtificialFlag = 0x08u;

constexpr float kMinExpected = 0.04f;
constexpr float kSafeExpected = 0.12f;
constexpr float kHotExpected = 0.20f;           // a hot zone, for safe-room distance (expected_enemies only; fight_heat retired)
constexpr std::uint32_t kSafeLeadDs = 25u;     // tenths of a second of walking

constexpr float kMinDistU = 64.0f;             // flat
constexpr float kMaxDistU = 700.0f;
constexpr float kMovingUps = 35.0f;            // flat; the planner's moving_any
constexpr float kWalkConeDeg = 80.0f;
constexpr float kSprintConeDeg = 30.0f;        // Narrower cone while sprinting so glances do not break sprint
constexpr float kChestZ = 50.0f;               // Legacy fallback (replaced by stance-matched eye_offset_z)
constexpr float kDefaultEyeOffsetZ = 60.0f;    // Default standing eye height above doorway floor

constexpr float kCrossLaneMinGameSense = 65.0f;
constexpr float kCrossLaneMinDeg = 35.0f;
constexpr float kCrossLaneMaxDeg = 75.0f;
constexpr std::int32_t kCrossLaneGlanceMinMs = 450;
constexpr std::int32_t kCrossLaneGlanceMaxMs = 700;
constexpr std::int32_t kCrossLaneCdMinMs = 4000;
constexpr std::int32_t kCrossLaneCdMaxMs = 8000;

constexpr std::int32_t kGlanceMinMs = 350;
constexpr std::int32_t kGlanceMaxMs = 600;
constexpr std::int32_t kPauseMinMs = 1500;
constexpr std::int32_t kPauseMaxMs = 3000;
constexpr std::int32_t kSearchMs = 250;        // the belief changes four times a second
constexpr std::int32_t kCheckedMs = 8000;
constexpr std::size_t kCheckedSlots = 8u;

// Six careful archetypes that glance through doorways, by botbrain::ArchetypeId: Sweat 6, Teamplayer 8, Rifleman 13,
// Lurker 14, Pointman 15, Marksman 17. Other archetypes skip passive doorway glances.
constexpr std::uint32_t kCheckers =
    (1u << 6) | (1u << 8) | (1u << 13) | (1u << 14) | (1u << 15) | (1u << 17);

inline bool checks_rooms(std::uint8_t archetype) noexcept {
#ifdef ROOMCHECK_MUTANT_EVERYONE_CHECKS
    (void)archetype;
    return true;
#else
    return archetype < 32u && ((kCheckers >> archetype) & 1u) != 0u;
#endif
}

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

// The team's belief and where its other living bots are.
struct World {
    const float* expected = nullptr;           // expected enemies per zone
    const float* fight = nullptr;              // deprecated (ignored; expected_enemies only)
    std::size_t zones = 0u;                    // how long those two are
    const std::uint8_t* mates = nullptr;       // zones of the OTHER living teammates
    std::size_t mate_count = 0u;
};

// Whether the room `z` is on our safe side (see WHEN). Graph is botnav::btz::BtzGraph.
template <class Graph>
bool is_safe_room(const Graph& g, const World& w, std::uint8_t z) noexcept {
#ifdef ROOMCHECK_MUTANT_NO_SAFE_ROOMS
    (void)g;
    (void)w;
    (void)z;
    return false;
#else
#ifndef ROOMCHECK_MUTANT_SAFE_WHATEVER_IS_EXPECTED
    if (w.expected[z] >= kSafeExpected) return false;
#endif
    std::uint32_t friends = kUnreachable;
    for (std::size_t i = 0; i < w.mate_count; ++i) {
        if (w.mates[i] >= w.zones) continue;
        const std::uint32_t d = g.walk_time_ds(w.mates[i], z);
        if (d < friends) friends = d;
    }
    if (friends >= kUnreachable) return false;
    std::uint32_t threat = kUnreachable;
    for (std::size_t h = 0; h < w.zones; ++h) {
#ifdef ROOMCHECK_MUTANT_HOT_EXPECTED_IGNORED
        const bool hot = false;
#else
        const bool hot = w.expected[h] >= kHotExpected;
#endif
        if (!hot) continue;
        const std::uint32_t d = g.walk_time_ds(static_cast<std::uint8_t>(h), z);
        if (d < threat) threat = d;
    }
#ifdef ROOMCHECK_MUTANT_NO_LEAD_NEEDED
    return friends < threat;
#else
    return friends + kSafeLeadDs < threat;
#endif
#endif
}

struct Counters {
    // Counted with the switch on or off.
    std::uint64_t could = 0u;       // glances: with the switch off, those it would have started
    std::uint64_t safe = 0u;        // searches that left out a doorway in reach only because its room is safe
    std::uint64_t cut_busy = 0u;    // glances ended early by a target, a kill tail or another look
    std::uint64_t cut_turn = 0u;    // glances ended early because the doorway left the cone or came too close
    // Only with the switch on.
    std::uint64_t started = 0u;     // glances started
    std::uint64_t sent = 0u;        // body steps with a look sent
    std::uint64_t wall = 0u;        // glances not started, because a wall is close in the way
};

// What the body knows about the bot at this step. look_free must be read AFTER every other look.
struct In {
    bool alive = false;
    bool remote = false;
    bool has_target = false;
    bool kill_tail = false;
    bool strong_look = false;       // has_belief_preaim with a probability of 0.30 or more
    bool look_free = false;         // no look set by anything else, and the hands are free
    bool sprinting = false;
    std::uint8_t archetype = 0xFFu;
    std::uint8_t my_zone = kNoZone;
    V3 origin{};
    V3 vel{};
    std::int32_t now_ms = 0;
    // Archetype Style v2.0 & Difficulty v3.2 curve3 (OFF by default for backward compatibility)
    bool style_enabled = false;
    botstyle::TacticalPosStyleSlice style{};
    float habits_0_100 = 50.0f;
    // Phase B §3.2: stance-matched eye height & T-junction / cross-lane choke check for higher game_sense
    float eye_offset_z = kDefaultEyeOffsetZ;
    float game_sense_0_100 = 50.0f;
};

inline bool effective_checks_rooms(const In& in) noexcept {
    if (!in.style_enabled) return checks_rooms(in.archetype);
#ifndef ROOMCHECK_MUTANT_STYLE_IGNORES_FLOOR_EXEMPT
    if (in.style.floor_exempt) return false;
#endif
#ifndef ROOMCHECK_MUTANT_STYLE_IGNORES_HABITS
    if (in.habits_0_100 < 20.0f) return false;
#endif
    return checks_rooms(in.archetype) || in.style.pre_ads_preferred || in.style.quiet_approach_stealth;
}

inline float effective_pause_scale(const In& in) noexcept {
    if (!in.style_enabled) return 1.0f;
#ifdef ROOMCHECK_MUTANT_STYLE_IGNORES_HABITS
    return 1.0f;
#else
    return botskill::curve3(in.habits_0_100, 2.20f, 1.00f, 0.65f);
#endif
}

class Table {
public:
    // Whether this bot glances through a doorway at this step, and where. clear_of_wall(point) is asked only when a
    // glance would start, and only with the switch on. Call it once per body step.
    template <class Graph, class ClearFn>
    bool step(bool on, int bot, const In& in, const Graph& g, const World& w, ClearFn&& clear_of_wall, V3* out,
              Counters& c) {
        if (!valid(bot)) return false;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
#ifndef ROOMCHECK_MUTANT_DEATH_KEEPS_ROOMS
        if (!in.alive) clear(bot);
#endif
        if (!in.alive) return false;
#ifndef ROOMCHECK_MUTANT_OLD_CLOCK_KEEPS_ROOMS
        if (in.now_ms < s.last_ms) clear(bot);
#endif
        s.last_ms = in.now_ms;
        if (s.rng == 0u) s.rng = (static_cast<std::uint32_t>(bot) + 1u) * 0x9E3779B9u;

        const float speed = std::sqrt(in.vel.x * in.vel.x + in.vel.y * in.vel.y);
        bool fit = !in.remote && effective_checks_rooms(in) && finite(in.origin) && finite(in.vel);
#ifndef ROOMCHECK_MUTANT_LOOKS_STANDING
        fit = fit && speed > kMovingUps;
#endif
        const float pause_scale = effective_pause_scale(in);
        if (!fit) {
            stop(s, in.now_ms, pause_scale);
            return false;
        }
        bool busy = false;
#ifndef ROOMCHECK_MUTANT_OVERRIDES_TARGET
        busy = busy || in.has_target;
#endif
#ifndef ROOMCHECK_MUTANT_OVERRIDES_KILL_TAIL
        busy = busy || in.kill_tail;
#endif
#ifndef ROOMCHECK_MUTANT_OVERRIDES_STRONG_LOOK
        busy = busy || in.strong_look;
#endif
#ifndef ROOMCHECK_MUTANT_OVERRIDES_OTHER_LOOK
        busy = busy || !in.look_free;
#endif
        if (busy) {
            if (s.looking) {
                ++c.cut_busy;
                stop(s, in.now_ms, pause_scale);
            }
            return false;
        }

        if (s.looking) {
            if (in.now_ms >= s.until_ms) {
                stop(s, in.now_ms, pause_scale);
            } else if (!in_reach(s.pt, in, speed)) {
                ++c.cut_turn;
                stop(s, in.now_ms, pause_scale);
            }
        }
        if (!s.looking) {
            if (in.now_ms < s.next_ms || in.now_ms < s.search_ms) return false;
            s.search_ms = in.now_ms + kSearchMs;
            std::uint8_t room = kNoZone;
            V3 pt{};
            bool is_cross_lane = false;
            if (!find(g, w, s, in, speed, &room, &pt, &is_cross_lane, c)) return false;
#ifndef ROOMCHECK_MUTANT_NO_WALL_CHECK
            if (on && !clear_of_wall(pt)) {
                ++c.wall;
                return false;
            }
#else
            (void)clear_of_wall;
#endif
            s.looking = true;
            s.pt = pt;
            if (is_cross_lane) {
                s.until_ms = in.now_ms + roll(s, kCrossLaneGlanceMinMs, kCrossLaneGlanceMaxMs);
                s.cross_lane_next_ms = in.now_ms + roll(s, kCrossLaneCdMinMs, kCrossLaneCdMaxMs);
            } else {
                s.until_ms = in.now_ms + roll(s, kGlanceMinMs, kGlanceMaxMs);
            }
            remember(s, room, in.now_ms);
            ++c.could;
            if (on) ++c.started;
        }
#ifndef ROOMCHECK_MUTANT_SWITCH_IGNORED
        if (!on) return false;
#endif
        ++c.sent;
        *out = s.pt;
        return true;
    }

    // Death, spawn and disconnect of one bot. Its dice go on, so it does not start every life alike.
    void clear(int bot) noexcept {
        if (!valid(bot)) return;
        Slot& s = slots_[static_cast<std::size_t>(bot)];
        const std::uint32_t rng = s.rng;
        s = Slot{};
        s.rng = rng;
    }

    // A round or a map change.
    void clear_all() noexcept {
#ifndef ROOMCHECK_MUTANT_ROUND_KEEPS_ROOMS
        for (int bot = 0; bot < kMaxBots; ++bot) clear(bot);
#endif
    }

private:
    struct Slot {
        bool looking = false;
        V3 pt{};
        std::int32_t last_ms = -2147483647;   // the level clock at the last step; it goes back at a new map
        std::int32_t until_ms = 0;
        std::int32_t next_ms = -2147483647;   // no new glance before this
        std::int32_t search_ms = -2147483647;
        std::int32_t cross_lane_next_ms = -2147483647;
        std::array<std::uint8_t, kCheckedSlots> rooms{};
        std::array<std::int32_t, kCheckedSlots> rooms_ms{};
        std::size_t room_at = 0u;
        std::size_t room_count = 0u;
        std::uint32_t rng = 0u;
    };

    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }

    static std::int32_t roll(Slot& s, std::int32_t low, std::int32_t high) noexcept {
#ifdef ROOMCHECK_MUTANT_METRONOME
        (void)s;
        (void)high;
        return low;
#else
        s.rng ^= s.rng << 13;
        s.rng ^= s.rng >> 17;
        s.rng ^= s.rng << 5;
        return low + static_cast<std::int32_t>(s.rng % static_cast<std::uint32_t>(high - low + 1));
#endif
    }

    // Ends a glance and starts its pause. Without a glance there is nothing to end.
    static void stop(Slot& s, std::int32_t now_ms, float pause_scale = 1.0f) noexcept {
        if (!s.looking) return;
        s.looking = false;
#ifndef ROOMCHECK_MUTANT_NO_PAUSE
        const std::int32_t base_pause = roll(s, kPauseMinMs, kPauseMaxMs);
        const std::int32_t scaled_pause =
            static_cast<std::int32_t>(std::lround(static_cast<float>(base_pause) * pause_scale));
        s.next_ms = now_ms + ((scaled_pause < 500) ? 500 : scaled_pause);
#else
        (void)now_ms;
        (void)pause_scale;
#endif
    }

    static void remember(Slot& s, std::uint8_t room, std::int32_t now_ms) noexcept {
        s.rooms[s.room_at] = room;
        s.rooms_ms[s.room_at] = now_ms;
        s.room_at = (s.room_at + 1u) % kCheckedSlots;
        if (s.room_count < kCheckedSlots) ++s.room_count;
    }

    static bool checked(const Slot& s, std::uint8_t room, std::int32_t now_ms) noexcept {
#ifdef ROOMCHECK_MUTANT_SAME_ROOM_AGAIN
        (void)s;
        (void)room;
        (void)now_ms;
        return false;
#else
        for (std::size_t i = 0; i < s.room_count; ++i) {
            if (s.rooms[i] == room && now_ms - s.rooms_ms[i] < kCheckedMs) return true;
        }
        return false;
#endif
    }

    // Whether a point is at the right distance and inside the cone around the way the bot moves.
    static bool in_reach(const V3& pt, const In& in, float speed) noexcept {
        const float dx = pt.x - in.origin.x;
        const float dy = pt.y - in.origin.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist < kMinDistU || dist > kMaxDistU) return false;
        if (speed <= 0.0f) return true;  // only reached by the standing mutant
#ifdef ROOMCHECK_MUTANT_WIDE_SPRINT_LOOK
        const float cone = kWalkConeDeg;
#else
        const float cone = in.sprinting ? kSprintConeDeg : kWalkConeDeg;
#endif
        const float cos_off = (dx * in.vel.x + dy * in.vel.y) / (dist * speed);
        return cos_off >= std::cos(cone * 3.14159265358979f / 180.0f);
    }

    // The doorway in reach whose room has the most expected enemies, of those worth a look.
    // Falls back to an open T-junction / cross-lane choke (35-75 deg off travel, hipfire, 4-8 s cooldown)
    // for higher-game_sense bots while preserving is_safe_room and all doorway guards.
    template <class Graph>
    static bool find(const Graph& g, const World& w, const Slot& s, const In& in, float speed, std::uint8_t* room,
                     V3* pt, bool* is_cross_lane, Counters& c) noexcept {
        *is_cross_lane = false;
        if (!w.expected || in.my_zone >= w.zones) return false;
        const auto exits = g.exit_slice(in.my_zone);
#ifdef ROOMCHECK_MUTANT_HARDCODED_CHEST_50
        const float eye_off_z = kChestZ;
#else
        const float raw_eye = std::isfinite(in.eye_offset_z) ? in.eye_offset_z : kDefaultEyeOffsetZ;
        const float eye_off_z = (raw_eye < 11.0f) ? 11.0f : (raw_eye > 64.0f ? 64.0f : raw_eye);
#endif
        bool found = false;
        bool left_out_safe = false;
        float best = 0.0f;

        bool found_cross = false;
        float best_cross = 0.0f;
        std::uint8_t cross_room = kNoZone;
        V3 cross_pt{};
        const bool allow_cross =
#ifdef ROOMCHECK_MUTANT_NO_TJUNCTION_CHECK
            false;
#else
            !in.sprinting && (in.game_sense_0_100 >= kCrossLaneMinGameSense) &&
            (in.now_ms >= s.cross_lane_next_ms) && (speed > 0.0f);
#endif
        const float cos_cross_min = std::cos(kCrossLaneMaxDeg * 3.14159265f / 180.0f);  // cos(75 deg)
        const float cos_cross_max = std::cos(kCrossLaneMinDeg * 3.14159265f / 180.0f);  // cos(35 deg)

        for (std::size_t i = 0; i < exits.second; ++i) {
            const auto& ex = exits.first[i];
            const std::uint8_t z = ex.to_zone;
            if (z >= w.zones || z == in.my_zone || ex.link_kind != kWalkLink) continue;
#ifndef ROOMCHECK_MUTANT_ARTIFICIAL_CUTS
            if ((ex.flags & kArtificialFlag) != 0u) continue;
#endif
            const bool is_door = (ex.flags & kDoorFlag) != 0u;
#ifndef ROOMCHECK_MUTANT_ANY_OPENING
            if (!is_door) {
                if (!allow_cross) continue;
                const V3 cp{ex.center[0], ex.center[1], ex.center[2] + eye_off_z};
                if (!finite(cp) || !in_reach(cp, in, speed) || checked(s, z, in.now_ms)) continue;
                const float dx = cp.x - in.origin.x;
                const float dy = cp.y - in.origin.y;
                const float dist = std::sqrt(dx * dx + dy * dy);
                const float cos_off = (dx * in.vel.x + dy * in.vel.y) / (dist * speed);
                if (cos_off < cos_cross_min || cos_off > cos_cross_max) continue;
                const float expected = w.expected[z];
#ifndef ROOMCHECK_MUTANT_LOOKS_AT_EMPTY_ROOMS
                if (!(expected >= kMinExpected)) continue;
#endif
                if (found_cross && expected <= best_cross) continue;
                if (is_safe_room(g, w, z)) {
                    left_out_safe = true;
                    continue;
                }
                found_cross = true;
                best_cross = expected;
                cross_room = z;
                cross_pt = cp;
                continue;
            }
#else
            (void)is_door;
            (void)allow_cross;
            (void)best_cross;
            (void)cos_cross_min;
            (void)cos_cross_max;
#endif
            const V3 p{ex.center[0], ex.center[1], ex.center[2] + eye_off_z};
            if (!finite(p) || !in_reach(p, in, speed) || checked(s, z, in.now_ms)) continue;
            const float expected = w.expected[z];
#ifndef ROOMCHECK_MUTANT_LOOKS_AT_EMPTY_ROOMS
            if (!(expected >= kMinExpected)) continue;
#endif
            if (found && expected <= best) continue;
            if (is_safe_room(g, w, z)) {
                left_out_safe = true;
                continue;
            }
            found = true;
            best = expected;
            *room = z;
            *pt = p;
        }
        if (found) {
            if (left_out_safe) ++c.safe;
            return true;
        }
        if (found_cross) {
            *room = cross_room;
            *pt = cross_pt;
            *is_cross_lane = true;
            if (left_out_safe) ++c.safe;
            return true;
        }
        if (left_out_safe) ++c.safe;
        return false;
    }

    std::array<Slot, static_cast<std::size_t>(kMaxBots)> slots_{};
};

}  // namespace botroom
