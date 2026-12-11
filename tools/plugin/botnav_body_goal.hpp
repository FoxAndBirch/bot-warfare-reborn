// botnav_body_goal.hpp -- a bot's goal in one body step, and who wrote it last (
// 4.2).
//
// The body step changes its goal only with these functions. They always make the same writes as the code that they
// replaced, whether the black box records or not. They also keep who wrote it last, and why. Only the black box reads
// that, never a decision.
// So anything new that changes the goal needs a function here. The compiler refuses other writes of its place, radius
// and number. black_box_check.py looks for other writes of the two fields that it can't protect: the body step's
// goal_active, and the mover's goal.
//
// No destructor: the body step has __try blocks, so it can't have objects that need one.
#pragma once

#include <cstdint>
#include <optional>
#include <type_traits>

#include "botnav_black_box_step.hpp"

namespace botbox {

// V: the body step's own type for a place (x, y, z).
template <class V>
class BodyGoal {
    static_assert(std::is_trivially_destructible_v<V>);

public:
    // active: the body step's own field, because its other parts read it there.
    explicit BodyGoal(std::uint32_t& active) noexcept : active_(active) {}
    BodyGoal(const BodyGoal&) = delete;
    BodyGoal& operator=(const BodyGoal&) = delete;

    const V& pos() const noexcept { return pos_; }
    const bool& has_pos() const noexcept { return has_pos_; }
    const float& radius() const noexcept { return radius_; }
    const std::uint32_t& number() const noexcept { return number_; }

    Who who() const noexcept { return who_; }
    Rule rule() const noexcept { return rule_; }
    const GoalFacts& facts() const noexcept { return facts_; }

    // What the script sent with this step. Without a place, the old one stays, but nothing reads it.
    void script(std::uint32_t active, bool has_pos, const V& pos, float radius, std::uint32_t number) noexcept {
        active_ = active;
        has_pos_ = has_pos;
        if (has_pos) pos_ = pos;
        radius_ = radius;
        number_ = number;
        say(Who::kScript, active == 1u ? Rule::kGoalScript : Rule::kGoalScriptNone);
    }

    // A valid decision of the brain. It always has a place. zone: -1 for none.
    void brain(std::uint32_t active, const V& pos, float radius, std::uint32_t number, int intent, int zone) noexcept {
        active_ = active;
        pos_ = pos;
        has_pos_ = true;
        radius_ = radius;
#ifndef GOAL_MUTANT_KEEPS_THE_SCRIPTS_NUMBER
        number_ = number;
#else
        (void)number;
#endif
        facts_.intent = intent;
        facts_.zone = zone >= 0 ? std::optional<int>(zone) : std::nullopt;
        say(Who::kBrain, brain_rule(intent, active == 1u, radius));
    }

    // It has to stand: it plants or defuses, or it's near a pending grenade. The number and radius stay.
    void stand(Who who, Rule rule) noexcept {
        active_ = 0u;
#ifndef GOAL_MUTANT_STANDING_KEEPS_THE_PLACE
        has_pos_ = false;
#endif
#ifndef GOAL_MUTANT_STANDING_KEEPS_THE_WRITER
        say(who, rule);
#else
        (void)who;
        (void)rule;
#endif
    }

    // What the mover gets: this goal. Without a place, it's where the bot is.
    template <class In, class P>
    void to_mover(In& cin, const P& origin) const noexcept {
        cin.goal_active = active_;
        cin.goal_seq = number_;
        cin.goal_pos = has_pos_ ? P{pos_.x, pos_.y, pos_.z} : origin;
        cin.goal_radius = radius_;
    }

    // A knife or shield rush, after to_mover(): only the mover gets this goal. The body step's own goal stays.
    // Its number is always 0. The mover notices that its target moves by the place. -1: not known.
    template <class In, class P>
    void rush(In& cin, const P& at, int target, int clip, int stock, bool shield) noexcept {
        cin.goal_active = 1u;
#ifndef GOAL_MUTANT_A_RUSH_KEEPS_THE_NUMBER
        cin.goal_seq = 0u;
#endif
        cin.goal_pos = at;
        cin.goal_radius = 40.0f;
        facts_.target = known(target);
        facts_.clip = known(clip);
        facts_.stock = known(stock);
        facts_.shield = shield;
        say(Who::kRush, Rule::kGoalRush);
    }

private:
    static std::optional<int> known(int x) noexcept { return x >= 0 ? std::optional<int>(x) : std::nullopt; }
    void say(Who who, Rule rule) noexcept {
        who_ = who;
        rule_ = rule;
    }

    std::uint32_t& active_;
    V pos_{};
    bool has_pos_ = false;
    float radius_ = 32.0f;
    std::uint32_t number_ = 0u;
    Who who_ = Who::kNobody;
    Rule rule_ = Rule::kGoalScriptNone;
    GoalFacts facts_{};
};

}  // namespace botbox
