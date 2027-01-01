// botnav_black_box_rules.hpp -- Diagnostic trace rule table and enum names.
//
// Each recorded change or decision names one rule from this list, and the values that the rule compared, in this order.
// A rule without values compares nothing. "Default" or "other" isn't a rule: order.no_case should never appear, and the
// reader reports it if it does.
//
// Every file holds both lists. black_box_rules.json is the reader's copy, generated from here.
// The reader refuses a file whose lists differ from its own. Any change to them needs a new kRules.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "botnav_black_box.hpp"

namespace botbox {

constexpr int kRules = 1;

// X(name in the code, id, text, the values' names in order)
#define BOX_RULES(X)                                                                                                    \
    X(kGoalBrain, "goal.brain", "The brain chose this goal.", "intent")                                                 \
    X(kGoalBrainHold, "goal.brain_hold", "The brain told it to stay where it is.", "intent")                            \
    X(kGoalBrainFallback, "goal.brain_fallback",                                                                        \
      "The brain had no other option, so it chose the middle of the zone that it uses for the bot.", "intent")          \
    X(kGoalBrainEmpty, "goal.brain_empty",                                                                              \
      "The brain had no option left, so its goal is empty, at 0, 0, 0. This may be a fault.", "intent zone")            \
    X(kGoalScriptNone, "goal.script_none", "Without the brain, the script gave it no goal.", "")                        \
    X(kGoalScript, "goal.script", "Without the brain, the script gave it this goal.", "")                               \
    X(kGoalPlant, "goal.plant", "It is planting or defusing, so it has no goal to walk to.", "")                        \
    X(kGoalHazard, "goal.hazard", "It keeps still near a grenade that is about to be thrown or to go off.", "")         \
    X(kGoalRush, "goal.rush", "It runs at its target to use its knife or shield.", "target clip stock shield")          \
    X(kGoalDead, "goal.dead", "It died or is in a remote, so it has no goal.", "alive remote")                          \
    X(kReqNewGoal, "req.new_goal", "It has a new goal.", "")                                                            \
    X(kReqLinkFailed, "req.link_failed", "Its jump, drop, ladder or other link failed.", "link")                        \
    X(kReqOffRoute, "req.off_route", "It was no longer on its route.", "replans free")                                  \
    X(kReqStall, "req.stall", "It didn't get 8 units further in 1.5 s.", "still_ms limit_ms")                           \
    X(kReqJam, "req.jam", "It was behind a bot that wasn't moving, and didn't get 8 units further in 0.75 s.",          \
      "still_ms limit_ms block")                                                                                        \
    X(kReqGoalInAir, "req.goal_in_air", "Its goal changed during a jump.", "")                                          \
    X(kReqJumpFailsafe, "req.jump_failsafe", "A jump that isn't part of its route took longer than 1 s.", "")          \
    X(kReqDeferredAgain, "req.deferred_again", "Its last request was put off, so it asks again.", "of")                 \
    X(kRouteFound, "route.found", "The route search found a way.", "length points")                                     \
    X(kRouteNoFloorStart, "route.no_floor_start", "There is no floor on the map's walk areas near the bot.", "")        \
    X(kRouteNoFloorGoal, "route.no_floor_goal", "There is no floor on the map's walk areas near the goal.", "")         \
    X(kRouteAirborne, "route.airborne", "Put off: it is in the air with no floor close below.", "")                     \
    X(kRoutePutOffTime, "route.put_off_time",                                                                           \
      "Put off: the route searches of this game step have used up their real time.", "used_us limit_us")                \
    X(kRouteNotFound, "route.not_found", "The route search found no way.", "why")                                       \
    X(kOrderNoGoal, "order.no_goal", "It has no goal to walk to, so it stands.", "goal_active")                         \
    X(kOrderArrived, "order.arrived", "It is in its goal's radius and has stopped.",                                    \
      "dist dz radius dz_limit ground speed brake_ms")                                                                  \
    X(kOrderBrake, "order.brake", "It is in its goal's radius and is stopping.",                                        \
      "dist dz radius dz_limit ground speed brake_ms")                                                                  \
    X(kOrderYieldFight, "order.yield_fight", "It has a target, so it doesn't walk on.", "has_target")                   \
    X(kOrderHeldLink, "order.held_link", "Fight legs keep it from starting a jump, drop or other link.", "link")        \
    X(kOrderWaitRoute, "order.wait_route", "Its route request was put off. It asks again in the next step.", "req")     \
    X(kOrderWaitReplanOffRoute, "order.wait_replan_off_route",                                                          \
      "It wasn't on its route. It asks for a new one in the next step.", "replans limit")                               \
    X(kOrderWaitReplanStall, "order.wait_replan_stall",                                                                 \
      "It didn't get 8 units further in 1.5 s. It asks for a new route in the next step.", "still_ms limit_ms")         \
    X(kOrderWaitReplanJam, "order.wait_replan_jam",                                                                     \
      "It was behind a bot that wasn't moving, and didn't get 8 units further in 0.75 s. It asks for a new route in "   \
      "the next step.",                                                                                                 \
      "still_ms limit_ms block")                                                                                        \
    X(kOrderWaitReplanLink, "order.wait_replan_link",                                                                   \
      "Its jump, drop, ladder or other link failed at once. It asks for a new route in the next step.", "link")         \
    X(kOrderBadPath, "order.bad_path", "It gave up on this goal. It stands until it gets another one.",                 \
      "why still_ms still_limit_ms replans replans_limit stall_replan")                                                 \
    X(kOrderNoCase, "order.no_case", "No other rule fits. This should never happen.", "next_kind")                      \
    X(kOrderWalk, "order.walk", "It walks to the next point of its route.", "")                                         \
    X(kOrderWalkStraight, "order.walk_straight",                                                                        \
      "Its route has ended away from its goal, so it walks straight there.", "dist dz radius")                          \
    X(kOrderSidestepBlock, "order.sidestep_block", "It walks around a bot that isn't moving.", "block side")            \
    X(kOrderBias, "order.bias", "It walks on in a fight, a little to one side (fight legs).", "bias_x bias_y")          \
    X(kOrderFightStep, "order.fight_step", "It steps aside in a fight (fight legs).", "")                               \
    X(kOrderLink, "order.link", "It does a jump, drop, ladder or other link.", "link link_kind phase")                  \
    X(kOrderLinkDecodeLimit, "order.link_decode_limit",                                                                 \
      "It does a normal link. Reading its stored jump was put off, because the real time for that was used up.",        \
      "link link_kind used_us limit_us")                                                                                \
    X(kOrderProgram, "order.program", "A stored jump moves it.", "link link_kind")                                      \
    X(kOrderLadder, "order.ladder", "It is on a ladder that isn't part of its route, so it climbs off.", "")            \
    X(kOrderImpromptuAir, "order.impromptu_air", "It is in a jump that isn't part of its route.", "air_ms limit_ms")

enum class Rule : std::uint8_t {
#define BOX_X(name, id, text, values) name,
    BOX_RULES(BOX_X)
#undef BOX_X
        kCount
};

struct RuleInfo {
    std::string_view id, text, values;
};
constexpr std::size_t kRuleCount = static_cast<std::size_t>(Rule::kCount);
constexpr std::array<RuleInfo, kRuleCount> kRuleInfo{{
#define BOX_X(name, id, text, values) {id, text, values},
    BOX_RULES(BOX_X)
#undef BOX_X
}};

constexpr const RuleInfo& info(Rule r) noexcept { return kRuleInfo[static_cast<std::size_t>(r)]; }

// The names of a list like "dist dz radius", one after the other. Empty after the last one.
class Names {
public:
    constexpr explicit Names(std::string_view all) noexcept : rest_(all) {}
    constexpr std::string_view next() noexcept {
        const std::size_t to = rest_.find(' ');
        const std::string_view one = rest_.substr(0, to);
        rest_ = to == std::string_view::npos ? std::string_view{} : rest_.substr(to + 1);
        return one;
    }
    constexpr bool done() const noexcept { return rest_.empty(); }

private:
    std::string_view rest_;
};

// What a rule compared: exactly the values from the list, in that order. A wrong, missing or extra one makes ok()
// false. The event then says so, and the reader refuses the file.
class Values {
public:
    explicit Values(Rule rule) : rule_(rule), names_(info(rule).values) {}
    Values& i(std::string_view key, std::int64_t v) {
        take(key);
        json_.i(key, v);
        return *this;
    }
    Values& f(std::string_view key, double v) {
        take(key);
        json_.f(key, v);
        return *this;
    }
    Values& s(std::string_view key, std::string_view v) {
        take(key);
        json_.s(key, v);
        return *this;
    }
    Values& null(std::string_view key) {
        take(key);
        json_.null(key);
        return *this;
    }
    Rule rule() const noexcept { return rule_; }
#ifdef BOX_MUTANT_MISSING_VALUES_ARE_FINE
    bool ok() const noexcept { return ok_; }
#else
    bool ok() const noexcept { return ok_ && names_.done(); }
#endif
    const Json& json() const noexcept { return json_; }

private:
    void take(std::string_view key) noexcept {
#ifdef BOX_MUTANT_ANY_VALUE_NAME_IS_FINE
        (void)key;
        (void)names_.next();
#else
        if (names_.done() || names_.next() != key) ok_ = false;
#endif
    }

    Rule rule_;
    Names names_;
    Json json_;
    bool ok_ = true;
};

// The names behind the numbers in a file. bits: each name stands for one bit (1, 2, 4 and so on), and several can be set.
struct NumberName {
    std::uint32_t value;
    std::string_view name;
};
struct NumberList {
    std::string_view list;
    bool bits;
    const NumberName* names;
    std::size_t count;
};

inline constexpr NumberName kStatusNames[] = {{0, "idle"}, {1, "moving"}, {2, "arrived"}, {3, "bad_path"}, {4, "link"}};
inline constexpr NumberName kActNames[] = {{0, "stand"}, {1, "walk"}, {2, "program"}};
inline constexpr NumberName kFlagNames[] = {{1, "sprint"}, {2, "crouch"}, {4, "prone"}, {8, "combat"}, {16, "link"}, {32, "jump"}};
inline constexpr NumberName kLinkNames[] = {{0, "none"},   {1, "drop"},  {2, "pane"},     {3, "mantle"},  {4, "ladder"},
                                            {5, "catch"},  {6, "jump"},  {7, "run_jump"}, {8, "run_off"}, {9, "ladder_bail"}};
// 0x800: freezecontrols(). 0x400: stance keys disabled, matching 0x800.
inline constexpr NumberName kPmNames[] = {{1, "prone"},  {2, "crouch"},           {4, "mantle"},     {8, "ladder"},
                                          {0x400, "no_stance_keys"}, {0x800, "frozen"}, {0x4000, "sprint"}};
inline constexpr NumberName kBusyNames[] = {{1, "link"},  {2, "program"}, {4, "ladder"}, {8, "mantle"},
                                            {16, "jump"}, {32, "plant"},  {64, "remote"}};
inline constexpr NumberName kWaitNames[] = {{1, "hazard"}, {2, "fight"}, {4, "route"}, {8, "brake"}, {16, "throw"}, {32, "crouch"}};
// Only the ones that our own code names. Any other number has no name here.
inline constexpr NumberName kWeaponNames[] = {{0, "ready"},         {16, "offhand_start"}, {17, "offhand_prepare"},
                                              {18, "offhand_hold"}, {19, "offhand_throw"}, {20, "detonate"},
                                              {21, "offhand_end"},  {29, "blocked_29"},    {30, "blocked_30"}};
inline constexpr NumberName kIntentNames[] = {
    {0, "idle"},         {1, "objective"},    {2, "bloodlust_push"}, {3, "holdout_primary"}, {4, "holdout_rotate"},
    {5, "breach_stage"}, {6, "breach_push"},  {7, "nemesis_hunt"},   {8, "belief_hunt"},     {9, "high_ground"},
    {10, "cover_retreat"}, {11, "streak_shelter"}, {12, "streak_anti_air"}, {13, "anticipate"}};
inline constexpr NumberName kObjKindNames[] = {{0, "none"},         {1, "capture_zone"},   {2, "interact_point"},
                                               {3, "collect_item"}, {4, "escort_carrier"}, {5, "survive_hunt"}};
inline constexpr NumberName kTeamNames[] = {{0, "none"}, {1, "axis"}, {2, "allies"}};
inline constexpr NumberName kStanceNames[] = {{0, "stand"}, {1, "crouch"}, {2, "prone"}};
inline constexpr NumberName kPaceNames[] = {{0, "walk"}, {1, "sprint"}, {2, "careful"}};

constexpr std::string_view number_name(const NumberName* names, std::size_t count, int value) noexcept {
    for (std::size_t k = 0; k < count; ++k) {
        if (static_cast<int>(names[k].value) == value) return names[k].name;
    }
    return {};
}
constexpr std::string_view stance_name(int value) noexcept { return number_name(kStanceNames, std::size(kStanceNames), value); }
constexpr std::string_view pace_name(int value) noexcept { return number_name(kPaceNames, std::size(kPaceNames), value); }

// Canonical GazeSource names (matches Behavior Seam Arbiters Section 5.2 priority table).
// Kept outside kNumberLists so kRules remains 1 and preserved v1 files validate unchanged.
enum class GazeSrc : std::uint8_t {
    kNone = 0,
    kScriptHard,
    kMantleCorridor,
    kProneAlign,
    kSatchelLowerHull,
    kP0DamageTurn,
    kP1FreshAudioOrWhiz,
    kLostSightEdge,
    kReloadCoverThreat,
    kUnderFireCoverPeek,
    kP2VantageSill,
    kP3TacticalHold,
    kP4PushClear,
    kP5bObjSectorBreak,
    kP5BeliefOrQuiet,
    kP5bObjSector,
    kRoomCheck,
    kTbag,
    kP6BrainTransit,
    kP7HorizonScan,
    kCorridorAuto,
    kCount
};
inline constexpr std::array<std::string_view, static_cast<std::size_t>(GazeSrc::kCount)> kGazeSrcNames{
    "none",
    "script_hard",
    "mantle_corridor",
    "prone_align",
    "satchel_lower_hull",
    "p0_damage",
    "p1_audio_whiz",
    "lost_sight",
    "reload_cover",
    "under_fire_cover_peek",
    "p2_vantage",
    "p3_tactical_hold",
    "p4_push_clear",
    "p5b_obj_sector_break",
    "p5_belief_quiet",
    "p5b_obj_sector",
    "room_check",
    "tbag",
    "p6_brain_transit",
    "p7_horizon_scan",
    "corridor_auto",
};
constexpr std::string_view gaze_src_name(GazeSrc s) noexcept {
    const auto idx = static_cast<std::size_t>(s);
    return idx < kGazeSrcNames.size() ? kGazeSrcNames[idx] : std::string_view{};
}

// Canonical post-Corridor FastMove owner tags (matches Section 3.2).
enum class FmSrc : std::uint8_t {
    kNone = 0,
    kMover,
    kFightLegs,
    kEvadeMissile,
    kDropshot,
    kOpenField,
    kUnderFire,
    kReloadCover,
    kImpromptuJump,
    kGoAround,
    kForesightPause,
    kTbag,
    kCount
};
inline constexpr std::array<std::string_view, static_cast<std::size_t>(FmSrc::kCount)> kFmSrcNames{
    "none",
    "mover",
    "fight_legs",
    "evade_missile",
    "dropshot",
    "open_field",
    "under_fire",
    "reload_cover",
    "impromptu_jump",
    "go_around",
    "foresight_pause",
    "tbag",
};
constexpr std::string_view fm_src_name(FmSrc s) noexcept {
    const auto idx = static_cast<std::size_t>(s);
    return idx < kFmSrcNames.size() ? kFmSrcNames[idx] : std::string_view{};
}

template <std::size_t N> constexpr NumberList list(std::string_view name, bool bits, const NumberName (&names)[N]) {
    return {name, bits, names, N};
}
inline constexpr std::array kNumberLists{
    list("status", false, kStatusNames),    list("act", false, kActNames),        list("flags", true, kFlagNames),
    list("link_kind", false, kLinkNames),   list("pm", true, kPmNames),           list("busy", true, kBusyNames),
    list("wait", true, kWaitNames),         list("wstate", false, kWeaponNames),  list("intent", false, kIntentNames),
    list("obj_kind", false, kObjKindNames), list("team", false, kTeamNames),      list("obj_owner", false, kTeamNames),
    list("stance", false, kStanceNames),    list("pace", false, kPaceNames)};

// The members of the "rules" line: the whole list and the names of the numbers.
inline std::string rules_members() {
    Json j;
    j.i("version", kRules).list("rules");
    for (const RuleInfo& r : kRuleInfo) {
        j.open_item('{').s("id", r.id).s("text", r.text).list("values");
        for (Names n(r.values); !n.done();) j.item_s(n.next());
        j.close(']').close('}');
    }
    j.close(']').open("numbers");
    for (const NumberList& l : kNumberLists) {
        j.open(l.list).b("bits", l.bits).open("names");
        for (std::size_t k = 0; k < l.count; ++k) j.s(std::to_string(l.names[k].value), l.names[k].name);
        j.close('}').close('}');
    }
    j.close('}');
    return j.str();
}

}  // namespace botbox
