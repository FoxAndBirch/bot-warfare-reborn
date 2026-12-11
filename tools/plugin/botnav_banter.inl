// Included beside botnav_botchat.hpp by the plugin and the offline witness.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace banter {

template <class Draw>
std::string reply_event(const ::botnav::botchat::Table& table, const std::string& text,
                        const std::string* name, Draw&& random_int, int fallback_cutoff = 25) {
    std::string event = ::botnav::botchat::classify(table, text, name);
    if (!event.empty()) return event;
    return random_int(100) < fallback_cutoff ? "reply_generic" : "";
}

struct LineChoice {
    std::string key;
    int index = -1;
    int redraws = 0;
};

template <class Draw, class Recent>
LineChoice choose_line(const ::botnav::botchat::Table& table, const std::string& pool,
                       const std::string& event, bool relation, Draw&& random_int,
                       Recent&& recently_sent, int generic_cutoff = 35) {
    using ::botnav::botchat::count;
    std::string key = pool + "_" + event;
    if (relation && count(table, key + "_rel") >= 0) key += "_rel";

    int lines = count(table, key);
    // A missing personality pool skips the 35% roll even when generic exists.
    if (lines < 0 || random_int(100) < generic_cutoff) {
        const std::string generic = "generic_" + event;
        const int generic_lines = count(table, generic);
        if (generic_lines >= 0) {
            key = generic;
            lines = generic_lines;
        }
    }
    if (lines <= 0) return {};

    int index = random_int(lines);
    int redraws = 0;
    while (redraws < 2 && recently_sent(key, index)) {
        index = random_int(lines);
        ++redraws;
    }
    return {key, index, redraws};
}

template <class Draw, class Recent>
LineChoice choose_line_deck(const ::botnav::botchat::Table& table, ::botnav::botchat::ShuffleBag& deck,
                            const std::string& pool, const std::string& event, bool relation,
                            Draw&& random_int, Recent&& recently_sent, int generic_cutoff = 35) {
    using ::botnav::botchat::count;
    std::string key = pool + "_" + event;
    if (relation && count(table, key + "_rel") >= 0) key += "_rel";

    int lines = count(table, key);
    if (lines < 0 || random_int(100) < generic_cutoff) {
        const std::string generic = "generic_" + event;
        const int generic_lines = count(table, generic);
        if (generic_lines >= 0) {
            key = generic;
            lines = generic_lines;
        }
    }
    if (lines <= 0) return {};
    const int index = deck.draw(key, lines, random_int, recently_sent);
    return {key, index, 0};
}

// The operands stay with GSC, which also owns the stock score fallback.
inline int winner_source(const std::string& notify, const std::string& final_killcam,
                         bool mutant = false) {
    if (mutant && !final_killcam.empty()) return 2;
    if (notify == "axis" || notify == "allies" || notify == "tie" || notify == "none") return 1;
    return final_killcam.empty() ? 0 : 2;
}

struct VoicePacing {
    float talk;
    float chance;
};

inline VoicePacing voice_pacing(int chance, float talk, bool animated, float scale,
                                bool mutant = false) {
    if (animated && !mutant) {
        const volatile float adjusted_talk = talk * 1.6f;
        talk = adjusted_talk;
    }
    // The VM stores float32 after the mixed cast and after each multiply.
    const volatile float input = static_cast<float>(chance);
    const volatile float initial = input * talk;
    const volatile float adjusted = initial * (chance < 100 ? scale : 1.0f);
    return {talk, adjusted};
}

struct VoiceVote {
    int roll = -1;
    bool allowed = false;
};

template <class Draw>
VoiceVote voice_vote(int chance, float main_chat, Draw&& random_int, bool mutant = false) {
    if (!(main_chat > 0.0f)) return {};
    if (chance >= 100 || main_chat >= 100.0f) return {-1, true};
    const int roll = random_int(100);
    const volatile float chance_float = static_cast<float>(chance);
    const volatile float threshold = chance_float * main_chat;
    return {roll, mutant ? roll <= threshold : roll < threshold};
}

namespace event_flag {
constexpr unsigned has_detail = 1;
constexpr unsigned has_subject = 2;
constexpr unsigned has_second_subject = 4;
constexpr unsigned join_bot = 8;
constexpr unsigned squad_team = 16;
}  // namespace event_flag

enum class EventFill { none, subject, detail, joined };

struct EventChoice {
    std::string event;
    int chance = 0;
    float delay = 0;
    EventFill fill = EventFill::none;
    int team = -1;  // undefined in the script, including squad_down
};

template <class HasPool, class DrawFloat>
EventChoice event_choice(const std::string& message, const std::string& phase,
                         const std::string& detail, unsigned flags,
                         HasPool&& has_pool, DrawFloat&& draw, bool mutant = false) {
    using namespace event_flag;
    constexpr auto subject = EventFill::subject;
    constexpr auto joined = EventFill::joined;
    const auto named = [&](const char* event, int chance) -> EventChoice {
        const float delay = draw(.5f, 2.0f);
        if (flags & has_subject) return {event, chance, delay, subject};
        return {};
    };
    if (message == "killstreak") {
        if (phase != "call" || !(flags & has_detail)) return {};
        std::string event = "streak_" + detail;
        if (!has_pool("generic_" + event)) return {"streak", 30};
        return {std::move(event), 100};
    }
    if (message == "tbag" && phase == "stop") return {"tbag", 50};
    if (message == "throwback" && phase == "stop") return {"throwback", 10};
    if (message == "attack_vehicle" && phase == "start") return {"antiair", 10};
    if (message == "suppressed") {
        if (phase == "cover") return {"tocover", 16, draw(.2f, .9f)};
        if (phase == "start") return {"suppressed", 7, draw(.2f, 1.1f)};
        return {};
    }
    if (message == "grudge" && phase == "start") return named("nemesis", 70);
    if (message == "mood" && (phase == "hot" || phase == "rattled"))
        return {"mood_" + phase, 30, draw(1.0f, 3.0f)};
    if (message == "clutch" && (flags & has_detail))
        return {"clutch", 60, draw(.5f, 1.5f), EventFill::detail};
    if (message == "panic") return {"panic", mutant ? 26 : 25};
    if (message == "charge" && phase == "start") return {"charge", 45};
    if (message == "buddy" && phase == "covered_human") {
        const float delay = draw(.4f, 1.5f);
        if (flags & has_subject) return {"buddy_covered_human", 35, delay, subject, 1};
        return {};
    }
    if (message == "squad") {
        const float delay = draw(.5f, 2.5f);
        if (!(flags & has_subject)) return {};
        const int team = (flags & squad_team) != 0;
        if (phase == "join") {
            if (flags & join_bot) return {"squad_join", 45, delay, subject, team};
            return {"squad_join_player", 80, delay, subject, team};
        }
        if (phase == "down") return {"squad_down", 70, delay, subject};
        if (phase == "leave") return {"squad_leave", 25, delay, subject, team};
        if (phase == "lost") return {"squad_lost", 40, delay, subject, team};
        return {};
    }
    if (message == "hunt") {
        if (phase == "start") return named("hunt_start", 90);
        return named("hunt_stop", 70);
    }
    if (message == "rivalry") {
        if (phase == "start") return named("rivalry_start", 85);
        if ((flags & (has_subject | has_second_subject)) != (has_subject | has_second_subject)) return {};
        return {"rivalry_comment", 85, draw(.5f, 2.0f), joined};
    }
    if (message == "escalate") {
        if (phase == "knife") return named("escalate_knife", 90);
        return named("escalate_angry", 70);
    }
    if (message == "envy" && (flags & has_detail))
        return {"envy", 90, draw(1.0f, 3.0f), EventFill::detail};
    if (message == "spot") {
        const float delay = draw(.5f, 2.0f);
        if (phase == "caution") return {"spot_caution", 35, delay};
        if (phase == "nade") return {"spot_nade", 55, delay};
        if (phase == "gang") return {"spot_gang", 90, delay};
        return {};
    }
    if (message == "counter") {
        if (phase == "player") {
            const float delay = draw(1.0f, 3.0f);
            if (flags & has_subject) return {"counter_player", 100, delay, subject};
            return {};
        }
        if (phase == "sky") return {"sky_class", 100, draw(0.5f, 2.0f)};
        return {phase == "range" ? "counter_range" : "counter_close", 80, draw(1.0f, 3.0f)};
    }
    if (message == "sky_down") {
        const float delay = draw(0.5f, 2.0f);
        if (flags & has_subject) return {"sky_down", 100, delay, subject};
        return {"sky_down_anon", 100, delay};
    }
    return {};
}

template <class HasPool, class DrawInt, class DrawFloat>
EventChoice chatter_offer(const std::string& kind, const std::string& detail, bool use_detail,
                          HasPool&& has_pool, DrawInt&& draw_int, DrawFloat&& draw_float,
                          bool mutant = false) {
    if (kind == "kill")
        return {use_detail && !mutant ? "revenge" : "kill", 22, static_cast<float>(draw_int(3) + 1)};
    if (kind == "death") {
        if (use_detail) return {"death_" + detail, 30};
        return {"death", 20};
    }
    if (kind == "crate") return {use_detail ? "crate_stole" : "crate_lost", 10};
    if (kind == "nuke") {
        if (detail == "self") return {"nuke_self", 30};
        if (detail == "mate") return {"nuke_mate", 30};
        return {"nuke_foe", 30};
    }
    if (kind == "start") {
        std::string event = "start_" + detail;
        if (!has_pool("generic_" + event)) event = "start";
        const int first = draw_int(5);
        return {std::move(event), 7, static_cast<float>(first + draw_int(5))};
    }
    if (kind == "crossfire")
        return {use_detail ? "crossfire_mate" : "crossfire", 100, draw_float(1.0f, 3.0f)};
    if (kind == "end") {
        const int first = draw_int(6);
        return {"end", 100, static_cast<float>(first + draw_int(6))};
    }
    return {};
}

template <class DrawInt, class DrawFloat>
EventChoice reply_offer(const ::botnav::botchat::Table& table, const std::string& text,
                        const std::string* name, const std::string& pool, bool mate,
                        DrawInt&& draw_int, DrawFloat&& draw_float, bool mutant = false,
                        int fallback_cutoff = -1) {
    using ::botnav::botchat::count;
    std::string event = reply_event(table, text, name, draw_int,
                                    fallback_cutoff >= 0 ? fallback_cutoff : (mutant ? 100 : 25));
    if (event.empty()) return {};
    if (mate && !mutant) {
        event += "_mate";
        if (count(table, "generic_" + event) < 0) return {};
    } else if (count(table, "generic_" + event) < 0 &&
               (pool.empty() || count(table, pool + "_" + event) < 0)) {
        return {};
    }
    return {std::move(event), 100, draw_float(.8f, 3.5f), EventFill::subject};
}

// WHO ANSWERS A HUMAN FIRST (owner 11-29: replies to a bot's message should come from that bot). Before this, a
// random bot answered, so "betty you suck" was usually answered by somebody else and a reply to a bot's taunt by a
// stranger. In order:
//   1. a bot the message names: its whole name inside the text (the longest such name), else a word of at least
//      four letters or digits found inside exactly one bot's name ("betty" for SweatyBetty);
//   2. the bot whose sent line was about this human, within at_window milliseconds;
//   3. the bot that sent any chat line, within any_window milliseconds.
// addressed is true for 1 and 2: that bot answers whatever the reply roll says, and with a line even when no rule
// matches. 3 only puts that bot first in the usual order. Names and text are compared in lower case.
struct ReplyCandidate {
    std::string name;
    int entity = -1;
    int connection = -1;
};

struct SaidLine {
    int entity = -1;
    int connection = -1;
    int time = 0;
    bool valid = false;
};

struct ReplyTarget {
    int index = -1;
    bool addressed = false;
};

inline ReplyTarget reply_target(const std::string& text, const std::vector<ReplyCandidate>& candidates,
                                const SaidLine& at_human, const SaidLine& any_line, int now,
                                int at_window = 12000, int any_window = 6000) {
    namespace bc = ::botnav::botchat;
    const auto recent = [&](const SaidLine& line, int window) -> int {
        if (!line.valid) return -1;
        const auto elapsed = static_cast<std::int32_t>(static_cast<std::uint32_t>(now) -
                                                       static_cast<std::uint32_t>(line.time));
        if (elapsed < 0 || elapsed > window) return -1;
        for (std::size_t i = 0; i < candidates.size(); ++i)
            if (candidates[i].entity == line.entity && candidates[i].connection == line.connection)
                return static_cast<int>(i);
        return -1;
    };
    const int rec_at = recent(at_human, at_window);
    const int rec_any = recent(any_line, any_window);
    const auto resolve_hits = [&](const std::vector<int>& hits) -> int {
        if (hits.size() == 1) return hits[0];
        if (hits.size() > 1) {
            if (rec_at >= 0 && std::find(hits.begin(), hits.end(), rec_at) != hits.end()) return rec_at;
            if (rec_any >= 0 && std::find(hits.begin(), hits.end(), rec_any) != hits.end()) return rec_any;
        }
        return -1;
    };

    const std::string said = bc::lower(text);

    // Tier 1a: exact full name (3+ chars, longest wins).
    int best = -1;
    std::size_t best_len = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const std::string name = bc::lower(candidates[i].name);
        if (name.size() >= 3 && name.size() > best_len && said.find(name) != std::string::npos) {
            best = static_cast<int>(i);
            best_len = name.size();
        }
    }
    if (best >= 0) return {best, true};

    // Tier 1b: clan-tag/punctuation-stripped core name (3+ chars, word-bounded; e.g. "vex" -> "[H2O2] vex" / "vex.").
    {
        std::size_t core_best_len = 0;
        std::vector<int> core_hits;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const std::string core = bc::strip_name_core(candidates[i].name);
            if (core.size() < 3 || bc::is_name_stopword(core)) continue;
            if (!bc::word_bounded_in(said, core)) continue;
            if (core.size() > core_best_len) {
                core_best_len = core.size();
                core_hits = {static_cast<int>(i)};
            } else if (core.size() == core_best_len) {
                core_hits.push_back(static_cast<int>(i));
            }
        }
        if (const int idx = resolve_hits(core_hits); idx >= 0) return {idx, true};
    }

    const auto words = bc::chat_words(said);
    std::vector<std::vector<std::string>> cand_toks(candidates.size());
    std::vector<std::string> cand_lower(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        cand_lower[i] = bc::lower(candidates[i].name);
        cand_toks[i] = bc::name_tokens(candidates[i].name);
    }

    auto scan_words = [&](std::size_t min_len, auto&& match_fn) -> int {
        int picked = -1;
        std::size_t picked_len = 0;
        for (const std::string& w : words) {
            if (w.size() < min_len || bc::is_name_stopword(w)) continue;
            if (w.size() <= picked_len) continue;
            const std::string dw = bc::deleet(w);
            std::vector<int> hits;
            for (std::size_t i = 0; i < candidates.size(); ++i) {
                if (match_fn(i, w, dw)) hits.push_back(static_cast<int>(i));
            }
            if (const int idx = resolve_hits(hits); idx >= 0) {
                picked = idx;
                picked_len = w.size();
            }
        }
        return picked;
    };

    // Tier 2a: exact token match (3+ chars, including CamelCase parts, stripped digits & leetspeak).
    if (const int idx = scan_words(3, [&](std::size_t i, const std::string& w, const std::string& dw) {
            for (const std::string& tok : cand_toks[i])
                if (tok == w || tok == dw) return true;
            return false;
        }); idx >= 0) return {idx, true};

    // Tier 2b: 4+ char substring match (normal or deleeted).
    if (const int idx = scan_words(4, [&](std::size_t i, const std::string& w, const std::string& dw) {
            if (cand_lower[i].find(w) != std::string::npos) return true;
            for (const std::string& tok : cand_toks[i])
                if (tok.find(w) != std::string::npos || tok.find(dw) != std::string::npos) return true;
            return false;
        }); idx >= 0) return {idx, true};

    // Tier 2c: 3-char token prefix match (e.g. "bob" -> "BobrPL", "kev" -> "kevs", "mak" -> "Makita18V").
    if (const int idx = scan_words(3, [&](std::size_t i, const std::string& w, const std::string& dw) {
            if (w.size() != 3) return false;
            for (const std::string& tok : cand_toks[i])
                if (tok.rfind(w, 0) == 0 || tok.rfind(dw, 0) == 0) return true;
            return false;
        }); idx >= 0) return {idx, true};

    // Tier 3: 1-edit typo tolerance on 5+ char words against 5+ char name tokens.
    if (const int idx = scan_words(5, [&](std::size_t i, const std::string& w, const std::string& dw) {
            for (const std::string& tok : cand_toks[i])
                if (tok.size() >= 5 && (bc::edit_dist_le1(w, tok) || bc::edit_dist_le1(dw, tok))) return true;
            return false;
        }); idx >= 0) return {idx, true};

    if (rec_at >= 0) return {rec_at, true};
    if (rec_any >= 0) return {rec_any, false};
    return {};
}

// The wait an addressed bot's answer needs so its own chat cooldown does not drop it: an answer to a bot's own line
// comes a few seconds after that line, inside the bots_banter_cooldown window (6 s by default), where chat_gate
// would refuse it. At least the drawn delay, at most 10 s.
inline float reply_wait(float drawn, int now, const std::int32_t* personal_clock, int personal_seconds) {
    if (!personal_clock || personal_seconds <= 0) return drawn;
    const auto ready = static_cast<std::int32_t>(static_cast<std::uint32_t>(*personal_clock) +
                                                 static_cast<std::uint32_t>(personal_seconds) * 1000u + 300u);
    const auto left = static_cast<std::int32_t>(static_cast<std::uint32_t>(ready) - static_cast<std::uint32_t>(now));
    const float wait = static_cast<float>(left) / 1000.0f;
    if (wait <= drawn) return drawn;
    return wait > 10.0f ? 10.0f : wait;
}

struct ContactEffect {
    int action;  // 0 drop, 1 say, 2 arm the follow-up on weapon_fired
    const char* line;
};

template <class DrawInt>
ContactEffect contact_effect(bool fired, int chance, DrawInt&& draw, bool mutant = false) {
    if (fired) return {1, mutant ? "Enemy spotted!" : "Suppressing fire!"};
    if (draw(100) >= chance) return {0, ""};
    if (draw(100) < 70) return {1, "Enemy spotted!"};
    return {2, ""};
}

inline const char* chat_gate(bool team, int now, const int* player_clock, const int* level_clock,
                            int personal_seconds, int global_seconds, bool mutant = false) {
    const auto before = [mutant](int value, int limit) { return mutant ? value <= limit : value < limit; };
    const auto elapsed = [now](int since) {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(now) -
                                         static_cast<std::uint32_t>(since));
    };
    const auto millis = [](int seconds) {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(seconds) * 1000u);
    };
    if (team) {
        if (player_clock && before(now, *player_clock)) return "clock";
        if (level_clock && before(elapsed(*level_clock), 1000)) return "gap";
    } else {
        if (player_clock && before(elapsed(*player_clock), millis(personal_seconds))) return "cooldown";
        if (level_clock && before(elapsed(*level_clock), millis(global_seconds))) return "global";
    }
    return "";
}

inline const char* death_cause(const char* mod, const char* weapon, bool knife,
                              bool mutant = false) {
    if (!mod) return "";
    const std::string_view cause(mod);
    if (cause == "MOD_MELEE" || (knife && !mutant)) return "knife";
    if (cause == "MOD_GRENADE" || cause == "MOD_GRENADE_SPLASH" || cause == "MOD_EXPLOSIVE" ||
        cause == "MOD_PROJECTILE" || cause == "MOD_PROJECTILE_SPLASH") return "boom";
    if (cause == "MOD_HEAD_SHOT") return "head";
    if (!weapon || std::string_view(weapon) == "none") return "";
    return "class";
}

inline const char* death_class(std::string_view weapon_class) {
    if (weapon_class == "sniper") return "sniper";
    if (weapon_class == "spread") return "shotgun";
    return "";
}

inline const char* end_role(bool teambased, const char* winner, std::string_view team,
                            bool mutant = false) {
    if (!teambased) return "end_ffa";
    if (!winner) return "end_draw";
    const std::string_view win(winner);
    if (win == "none" || win == "tie") return "end_draw";
    return win == team && !mutant ? "end_win" : "end_lose";
}

template <class Draw>
bool group_admit(int chance, Draw&& draw, bool mutant = false) {
    const int roll = draw(100);
    return mutant ? roll <= chance : roll < chance;
}

template <class Draw>
int group_first(int count, Draw&& draw, bool mutant = false) {
    if (count <= 0) return -1;
    const int picked = draw(count);
    return mutant ? (picked + 1) % count : picked;
}

enum class ServiceAction { drop, requeue, deliver };

inline ServiceAction service_choice(bool live, bool closing, bool ending, int now, int due,
                                    bool mutant = false) {
    if (!live || (closing && !ending)) return ServiceAction::drop;
    const bool waiting = mutant ? due >= now : due > now;
    return waiting ? ServiceAction::requeue : ServiceAction::deliver;
}

inline const char* crossfire_topic(std::string_view source_event) {
    if (source_event == "death_sniper") return "crossfire_sniper";
    if (source_event == "death_shotgun") return "crossfire_shotgun";
    if (source_event == "death_knife") return "crossfire_knife";
    if (source_event == "death_boom") return "crossfire_boom";
    if (source_event == "mood_rattled" || source_event == "self_fail") return "crossfire_tilted";
    if (source_event == "mood_hot" || source_event == "multikill" || source_event == "streak_hype") return "crossfire_hot";
    if (source_event == "smalltalk" || source_event == "streamer_idle") return "crossfire_smalltalk";
    if (source_event == "nemesis" || source_event == "rival_callout") return "crossfire_rival";
    return "";
}

inline bool is_urgent_event(std::string_view event) {
    return event == "panic" || event == "suppressed" || event == "death" || event.rfind("death_", 0) == 0 ||
           event == "revenge" || event == "nemesis" || event == "mood_rattled" || event == "multikill" ||
           event == "clutch";
}

}  // namespace banter
