#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace botnav::loadout {

// The caller supplies the existing actor taste and the stock class lookup.
constexpr int class_tie(int taste, std::string_view name, std::optional<int> class_index) {
    if (!class_index) return -1;

    std::int64_t ordinal = *class_index;
    if (name.find("custom") != std::string_view::npos) ordinal += 5;
    else if (name.find("axis") != std::string_view::npos) ordinal += 10;
    else if (name.find("allies") != std::string_view::npos) ordinal += 15;

    for (std::int64_t step = 0; step <= ordinal; ++step) {
        taste = (taste * 25173 + 13849) % 65521;
    }
    return taste;
}

// Recipe flags arrive in stock slot order. With no active flag, stock
// candidates have class0 through class4 names.
inline std::vector<std::string> class_candidates(std::string_view team, bool match_rules,
                                                bool allow_custom, bool allow_stock,
                                                std::span<const int> recipes) {
    if (team != "axis" && team != "allies") return {};

    const bool use_custom = !match_rules || allow_custom;
    const bool has_recipe = std::any_of(recipes.begin(), recipes.end(), [](int flag) { return flag != 0; });
    std::vector<std::string> names;
    names.reserve(10);

    for (std::size_t slot = 0; slot < 5; ++slot) {
        if (use_custom) names.push_back("custom" + std::to_string(slot + 1));
        if (use_custom && !allow_stock) continue;
        if (!has_recipe) names.push_back("class" + std::to_string(slot));
        else if (slot < recipes.size() && recipes[slot]) {
            names.push_back(std::string(team) + "_recipe" + std::to_string(slot + 1));
        }
    }
    return names;
}

// The two spans say which job and variation slots exist in the snapshot.
// The stored value in a defined slot can be zero, as in the general variation.
inline std::vector<std::string> role_class_candidates(int jobs, std::span<const int> job_defined,
                                                       std::span<const int> variation_defined) {
    std::vector<std::string> names{"custom1"};
    for (int index = 1; index < 15; ++index) {
        const auto flags = index <= jobs ? job_defined : variation_defined;
        const auto slot = static_cast<std::size_t>(index <= jobs ? index - 1 : index - jobs - 1);
        if (slot < flags.size() && flags[slot]) names.push_back("custom" + std::to_string(index + 1));
    }
    return names;
}

struct RankedClass {
    std::string name;
    int fit;
    int tie;
};

struct ClassChoice {
    std::string name;
    std::string reason;
    std::string_view mode;
    bool refused_request;
};

inline std::optional<ClassChoice> choose_class(std::span<const RankedClass> candidates,
                                               std::optional<std::string_view> previous,
                                               std::optional<std::string_view> requested,
                                               std::optional<std::string_view> reason,
                                               std::optional<std::string_view> request_reason,
                                               bool general) {
    if (candidates.empty()) return std::nullopt;

    const RankedClass* best = &candidates.front();
    const RankedClass* keep = nullptr;
    const RankedClass* request = nullptr;
    for (const auto& item : candidates) {
        if (previous && *previous == item.name) keep = &item;
        if (requested && *requested == item.name) request = &item;
        if (item.fit > best->fit || (item.fit == best->fit && item.tie > best->tie)) best = &item;
    }

    std::string why = reason && !reason->empty() ? std::string(*reason) : "refresh";
    if (!previous || previous->empty()) why = "initial";
    const bool queued = requested && request_reason && !request_reason->empty();
    if (queued) {
        why = *request_reason;
        if (request) return ClassChoice{request->name, why, "request", false};
    }

    if (keep) return ClassChoice{keep->name, why, "keep", queued};
    if (general && candidates.front().name == "custom1") return ClassChoice{"custom1", why, "general", queued};
    return ClassChoice{best->name, why, "fit", queued};
}

constexpr int char_code(unsigned char ch) {
    return ch >= 32 && ch <= 126 ? ch - 31 : 0;
}

inline int token_code(std::string_view token) {
    int code = 0;
    for (unsigned char ch : token) code = (code * 251 + char_code(ch)) % 65521;
    return code;
}

inline bool key_less(std::string_view first, std::string_view second) {
    const auto length = std::min(first.size(), second.size());
    for (std::size_t i = 0; i < length; ++i) {
        const int a = char_code(static_cast<unsigned char>(first[i]));
        const int b = char_code(static_cast<unsigned char>(second[i]));
        if (a != b) return a < b;
    }
    return first.size() < second.size();
}

struct OfferOrder {
    std::string key;
    int tie;
    int tie2;
};

inline OfferOrder offer_order(int seed, std::string_view slot, std::span<const std::string> tokens) {
    OfferOrder order{std::string(slot), seed, (seed + 97) % 65521};
    const auto fold = [&](std::string_view value) {
        const int code = token_code(value);
        order.tie = (order.tie * 25173 + code) % 65521;
        order.tie2 = (order.tie2 * 173 + code) % 65521;
    };
    fold(slot);
    for (const auto& token : tokens) {
        order.key += '|';
        order.key += token;
        fold(token);
    }

    // The GSC mixer masks each signed right shift and keeps the low 32 bits.
    auto mixed = (static_cast<std::uint32_t>(order.tie) << 16) | static_cast<std::uint32_t>(order.tie2);
    mixed = (mixed ^ (mixed >> 16)) * 2146121005u;
    mixed = (mixed ^ (mixed >> 15)) * 2221713035u;
    order.tie = static_cast<int>((mixed ^ (mixed >> 16)) & 2147483647u);
    return order;
}

using ScoreCell = std::variant<int, float>;
using OfferScore = std::array<ScoreCell, 4>;

struct RankedOffer {
    OfferOrder order;
    OfferScore score;
};

inline std::partial_ordering compare_score(ScoreCell left, ScoreCell right) {
    const auto a = std::get_if<int>(&left);
    const auto b = std::get_if<int>(&right);
    if (a && b) return *a <=> *b;

    const float x = a ? static_cast<float>(*a) : std::get<float>(left);
    const float y = b ? static_cast<float>(*b) : std::get<float>(right);
    // Script equality compares the rounded float32 difference with this epsilon.
    if (std::fabs(x - y) < 1e-6f) return std::partial_ordering::equivalent;
    return x <=> y;
}

inline bool offer_better(const RankedOffer* candidate, const RankedOffer* incumbent) {
    if (!candidate) return false;
    if (!incumbent) return true;
    for (std::size_t i = 0; i < candidate->score.size(); ++i) {
        const auto compare = compare_score(candidate->score[i], incumbent->score[i]);
        if (compare != std::partial_ordering::equivalent) return compare == std::partial_ordering::greater;
    }
    const auto& a = candidate->order;
    const auto& b = incumbent->order;
    if (a.tie != b.tie) return a.tie > b.tie;
    if (a.tie2 != b.tie2) return a.tie2 > b.tie2;
    return key_less(a.key, b.key);
}

} // namespace botnav::loadout
