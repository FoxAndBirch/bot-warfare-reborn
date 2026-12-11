#pragma once

#include <algorithm>
#include <array>
#include <map>
#include <string_view>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace chat_queue {

struct Participant {
    int entity;
    int connection;
    int lobby;
    std::string team;
};

struct Actor {
    Participant participant;
    std::uint64_t round;
};

struct Current {
    int connection;
    int lobby;
    std::string team;
    bool gone;
    bool bot;
};

struct SubjectDetails {
    std::string name;
    std::string relation;
    bool human;
};

struct Request {
    Actor actor;
    std::optional<Participant> subject;
    std::optional<Participant> second_subject;
    std::string event;
    std::optional<std::string> fill;
    std::optional<std::string> end_team;
    std::int32_t due;
    int chance;
    bool team;
    bool quiet;
    bool ending;
    std::optional<SubjectDetails> details;
    unsigned witness_id = 0;
    bool human_reply = false;
};

enum class Outcome { stale, closing, queued, due, already_said };
enum class QueueMutant { none, keep_disconnected, current_team, keep_nonending, preserve_round, sort_due };

class Pending {
public:
    void reset(std::uint64_t round, QueueMutant mutant = QueueMutant::none) {
        if (mutant != QueueMutant::preserve_round) pending_.clear();
        round_ = round;
        closing_ = false;
        said_.clear();
    }

    void set_end_limit(int limit) { max_end_per_team_ = limit > 0 ? limit : 1; }

    void close() { closing_ = true; }
    bool closing() const { return closing_; }
    std::uint64_t round() const { return round_; }
    std::size_t size() const { return pending_.size(); }

    template <class Lookup>
    bool active(const Actor& actor, const Lookup& lookup) const {
        return live(actor, lookup, QueueMutant::none);
    }

    template <class Lookup>
    bool submit(Request request, const Lookup& lookup) {
        // The two-subject callbacks attach their second participant after admission.
        if (!active(request.actor, lookup) ||
            !live_subject(request.subject, lookup, QueueMutant::none) || pending_.size() >= 64) return false;
        pending_.push_back(std::move(request));
        return true;
    }

    // The GSC uses a snapshot and clears its append list first. A nested
    // append can join a requeue, and neither is considered until next turn.
    std::vector<Request> begin_turn(QueueMutant mutant = QueueMutant::none) {
        auto batch = std::exchange(pending_, {});
        if (mutant == QueueMutant::sort_due) {
            std::stable_sort(batch.begin(), batch.end(), [](const Request& left, const Request& right) {
                return left.due < right.due;
            });
        }
        return batch;
    }

    template <class Lookup>
    Outcome disposition(const Request& request, std::int32_t now, const Lookup& lookup,
                        QueueMutant mutant = QueueMutant::none) const {
        if (!live(request.actor, lookup, mutant) || !live_subject(request.subject, lookup, mutant) ||
            !live_subject(request.second_subject, lookup, mutant)) return Outcome::stale;
        if (closing_ && !request.ending && mutant != QueueMutant::keep_nonending) return Outcome::closing;
        if (request.due > now) return Outcome::queued;
        if (request.end_team) {
            const auto it = said_.find(*request.end_team);
            if (it != said_.end() && it->second >= max_end_per_team_) return Outcome::already_said;
        }
        return Outcome::due;
    }

    void requeue(Request request) { pending_.push_back(std::move(request)); }

    void returned(const Request& request, bool said, std::uint64_t round_before_send) {
        if (said && request.end_team && round_ == round_before_send) ++said_[*request.end_team];
    }

    template <class Lookup, class Deliver, class Observe>
    void drain(std::int32_t now, const Lookup& lookup, const Deliver& deliver, const Observe& observe,
               QueueMutant mutant = QueueMutant::none) {
        for (auto& request : begin_turn(mutant)) {
            const auto outcome = disposition(request, now, lookup, mutant);
            observe(request, outcome);
            if (outcome == Outcome::queued) {
                requeue(std::move(request));
            } else if (outcome == Outcome::due) {
                const auto round = round_;
                const bool said = deliver(request);
                returned(request, said, round);
            }
        }
    }

private:
    template <class Lookup>
    static bool live_participant(const Participant& participant, bool bot, const Lookup& lookup, QueueMutant mutant) {
        const auto current = lookup(participant.entity);
        if (!current) return false;
        const bool same = current->connection == participant.connection && !current->gone;
        return (same || mutant == QueueMutant::keep_disconnected) && current->lobby == participant.lobby &&
               (!bot || current->bot) && (current->team == participant.team || mutant == QueueMutant::current_team);
    }

    template <class Lookup>
    bool live(const Actor& actor, const Lookup& lookup, QueueMutant mutant) const {
        return (actor.round == round_ || mutant == QueueMutant::preserve_round) &&
               live_participant(actor.participant, true, lookup, mutant);
    }

    template <class Lookup>
    static bool live_subject(const std::optional<Participant>& subject, const Lookup& lookup, QueueMutant mutant) {
        return !subject || live_participant(*subject, false, lookup, mutant);
    }

    std::uint64_t round_ = 0;
    bool closing_ = false;
    int max_end_per_team_ = 1;
    std::vector<Request> pending_;
    std::map<std::string, int> said_;
};

struct Lease {
    unsigned token;
    std::uint64_t round;
    Request request;
};

class ServiceTurn {
public:
    // The VM's pending snapshot is local to a turn. A missing receipt cannot
    // carry a delivery or the unfinished part of that snapshot to a later turn.
    void begin(Pending& queue, bool mutant_keep_lease = false, QueueMutant ordering = QueueMutant::none) {
        if (!mutant_keep_lease) active_.reset();
        batch_ = queue.begin_turn(ordering);
        next_ = 0;
    }

    template <class Lookup, class Observe>
    bool visit(Pending& queue, std::int32_t now, const Lookup& lookup, const Observe& observe) {
        if (active_ || next_ == batch_.size()) return false;
        auto& request = batch_[next_++];
        const auto disposition = queue.disposition(request, now, lookup);
        observe(request, disposition);
        if (disposition == Outcome::queued) queue.requeue(std::move(request));
        else if (disposition == Outcome::due) {
            if (++token_ == 0) ++token_;
            active_.emplace(Lease{token_, queue.round(), std::move(request)});
        }
        return true;
    }

    const Lease* effect() const { return active_ ? &*active_ : nullptr; }

    template <class Lookup, class Observe>
    const Lease* take(Pending& queue, std::int32_t now, const Lookup& lookup, const Observe& observe) {
        if (active_) return nullptr;
        while (visit(queue, now, lookup, observe)) {
            if (active_) return effect();
        }
        return nullptr;
    }

    bool has_remaining() const { return next_ < batch_.size(); }

    std::optional<Lease> report(Pending& queue, unsigned token, bool said) {
        if (!active_ || token != active_->token || active_->round != queue.round()) return {};
        queue.returned(active_->request, said, active_->round);
        return std::exchange(active_, std::nullopt);
    }

private:
    std::vector<Request> batch_;
    std::size_t next_ = 0;
    unsigned token_ = 0;
    std::optional<Lease> active_;
};

inline std::int32_t after(std::int32_t now, std::int32_t milliseconds) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(now) + static_cast<std::uint32_t>(milliseconds));
}

inline std::int32_t due_time(std::int32_t now, float seconds) {
    const volatile float milliseconds = seconds * 1000.0f;
    return after(now, static_cast<std::int32_t>(milliseconds));
}

class BindState {
public:
    bool due(const Pending& queue, int now) const { return !queue.closing() && now >= next_; }
    void finished(int now) { next_ = due_time(now, 0.25f); }

    template <class LookUp, class Pool, class DrawInt, class DrawFloat>
    std::optional<bool> actor(Pending& queue, const Actor& actor, bool classes, bool has_pers, bool streamer, bool alive,
               const std::string& game, int now, const LookUp& lookup, const Pool& has_pool, const DrawInt& draw,
               const DrawFloat& draw_float) {
        if (!classes || !has_pers || !queue.active(actor, lookup)) return {};
        const auto& who = actor.participant;
        // A bot is present only on a playing team: one that
        // binds as a spectator and joins a team inside its start line's 0-8 s delay would lose that line to the queue's
        // team liveness rule. Its presence, start line and streamer schedule begin at its first bind on a team.
        if (who.team.empty() || who.team == "spectator") return {};
        const auto key = std::pair{who.lobby, who.connection};
        auto [next_stream, new_presence] = streamer_due_.try_emplace(key, 0);
        std::optional<bool> startup_queued;
        if (new_presence) {
            next_stream->second = after(now, 20000 + draw(25000));
            const auto offer = banter::chatter_offer("start", game, false, has_pool, draw, draw_float);
            startup_queued = queue.submit({actor, {}, {}, offer.event, {}, {}, due_time(now, offer.delay), offer.chance,
                                           false, false, false}, lookup);
        }
        if (streamer && now >= next_stream->second) {
            if (alive) {
                queue.submit({actor, {}, {}, "streamer_idle", {}, {}, now, 70, false, false, false}, lookup);
            }
            next_stream->second = after(now, 25000 + draw(30000));
        }
        return startup_queued;
    }

private:
    int next_ = 0;
    std::map<std::pair<int, int>, int> streamer_due_;
};

struct VoiceSettings {
    bool enabled;
    bool table_ready;
    bool relation;
    int personal_seconds;
    int global_seconds;
    int recent_seconds;
    float chance_scale;
    float volume;
};

struct SpeakerVoice {
    std::string pool = "generic";
    float talk = 1.0f;
    bool animated = false;
    std::optional<std::int32_t> personal_clock;
    bool unc = false;
};

struct Line {
    banter::LineChoice choice;
    std::string text;
    std::string_view refusal;
    int chance = 0;
    float talk = 1.0f;
    int roll = -1;
    bool offer = false;
};

class VoiceState {
public:
    template <class Draw>
    Line ordinary(const ::botnav::botchat::Table& table, const Request& request, const SpeakerVoice& speaker,
                  const VoiceSettings& settings, std::int32_t now, const Draw& draw,
                  ::botnav::botchat::ShuffleBag* deck = nullptr, std::uint32_t bot_seed = 0) const {
        Line answer;
        if (!settings.enabled) {
            answer.refusal = "off";
            return answer;
        }
        if (!settings.table_ready) {
            answer.refusal = "nostore";
            return answer;
        }
        const auto* personal = speaker.personal_clock ? &*speaker.personal_clock : nullptr;
        // Replies to a human who typed should not be silently dropped by another bot's recent chatter.
        const int global_limit = request.human_reply ? 0 : settings.global_seconds;
        answer.refusal = banter::chat_gate(false, now, personal, &last_, settings.personal_seconds, global_limit);
        if (!answer.refusal.empty()) return answer;

        answer = pick(table, request.event, request.fill, speaker.pool, settings, now, draw, deck,
                      bot_seed, speaker.animated, speaker.unc);
        if (!answer.refusal.empty()) return answer;
        const float eff_talk = (request.human_reply && speaker.talk < 1.0f) ? 1.0f : speaker.talk;
        const auto pacing = banter::voice_pacing(request.chance, eff_talk, speaker.animated,
                                                 settings.chance_scale);
        answer.chance = static_cast<int>(pacing.chance);
        answer.talk = pacing.talk;
        const auto vote = banter::voice_vote(answer.chance, settings.volume, draw);
        answer.roll = vote.roll;
        answer.offer = vote.allowed;
        return answer;
    }

    template <class Draw>
    Line callout(const ::botnav::botchat::Table& table, const std::string& event,
                 const std::optional<std::string>& fill, const std::optional<std::string>& team,
                 const std::string& family, const SpeakerVoice& speaker, const VoiceSettings& settings,
                 std::int32_t now, const Draw& draw,
                 ::botnav::botchat::ShuffleBag* deck = nullptr, std::uint32_t bot_seed = 0) const {
        Line answer;
        answer.chance = 100;
        if (!settings.enabled) {
            answer.refusal = "off";
            return answer;
        }
        if (!settings.table_ready) {
            answer.refusal = "nostore";
            return answer;
        }
        if (!team) {
            answer.refusal = "noteam";
            return answer;
        }
        const auto clock = team_clocks_.find(*team + "_" + family);
        const auto* next = clock == team_clocks_.end() ? nullptr : &clock->second;
        answer.refusal = banter::chat_gate(true, now, next, &last_, 0, 0);
        if (!answer.refusal.empty()) return answer;

        const std::string slot = fill && !fill->empty() ? " " + *fill : "";
        answer = pick(table, event, slot, speaker.pool, settings, now, draw, deck, bot_seed,
                      speaker.animated, speaker.unc);
        if (!answer.refusal.empty()) {
            answer.chance = 100;
            return answer;
        }
        const volatile float chance = 100.0f * speaker.talk;
        answer.chance = static_cast<int>(chance);
        answer.talk = speaker.talk;
        const auto vote = banter::voice_vote(answer.chance, settings.volume, draw);
        answer.roll = vote.roll;
        answer.offer = vote.allowed;
        answer.refusal = settings.volume <= 0.0f ? "mainchat" : (vote.allowed ? "sent" : "roll");
        return answer;
    }

    // A positive vote advances the team clock when the stock call returns.
    void callout_returned(const Line& result, const std::string& team, const std::string& family,
                          std::int32_t now, int gap_milliseconds) {
        sent(result, now);
        team_clocks_[team + "_" + family] = static_cast<std::int32_t>(
            static_cast<std::uint32_t>(now) + static_cast<std::uint32_t>(gap_milliseconds));
    }


    void remember(const banter::LineChoice& chosen, std::int32_t now) {
        recent_[next_] = {chosen.key, chosen.index, now};
        next_ = (next_ + 1) % recent_.size();
    }

    void stamp(std::int32_t now) { last_ = now; }
    void sent(const Line& result, std::int32_t now) {
        stamp(now);
        remember(result.choice, now);
    }

private:
    struct RecentLine {
        std::string key;
        int index = -1;
        std::int32_t said_at = 0;
    };

    template <class Draw>
    Line pick(const ::botnav::botchat::Table& table, const std::string& event, const std::optional<std::string>& fill,
              const std::string& pool, const VoiceSettings& settings, std::int32_t now, const Draw& draw,
              ::botnav::botchat::ShuffleBag* deck = nullptr, std::uint32_t bot_seed = 0,
              bool animated = false, bool unc = false) const {
        const auto is_recent = [&](const std::string& key, int index) {
            if (settings.recent_seconds <= 0) return false;
            const auto window = static_cast<std::int32_t>(static_cast<std::uint32_t>(settings.recent_seconds) * 1000u);
            return std::any_of(recent_.begin(), recent_.end(), [&](const RecentLine& entry) {
                const auto elapsed = static_cast<std::int32_t>(static_cast<std::uint32_t>(now) -
                                                               static_cast<std::uint32_t>(entry.said_at));
                return entry.index == index && entry.key == key && elapsed < window;
            });
        };
        Line answer;
        if (deck) {
            const bool has_unc = unc && (::botnav::botchat::count(table, "unc_" + event) >= 0 ||
                                         (settings.relation && ::botnav::botchat::count(table, "unc_" + event + "_rel") >= 0));
            if (has_unc && draw(100) < 70) {
                answer.choice = banter::choose_line_deck(table, *deck, "unc", event, settings.relation, draw, is_recent, 15);
            } else {
                answer.choice = banter::choose_line_deck(table, *deck, pool, event, settings.relation, draw, is_recent);
            }
        } else {
            answer.choice = banter::choose_line(table, pool, event, settings.relation, draw, is_recent);
        }
        const auto* slot = fill ? &*fill : nullptr;
        const bool ok = answer.choice.index >= 0 &&
            (deck ? ::botnav::botchat::line_render(table, answer.choice.key, answer.choice.index, slot, answer.text, draw)
                  : ::botnav::botchat::line(table, answer.choice.key, answer.choice.index, slot, answer.text));
        if (!ok) {
            answer.refusal = "nopool";
        } else if (bot_seed != 0) {
            answer.text = ::botnav::botchat::apply_typing_style(
                answer.text, slot, bot_seed, animated, banter::is_urgent_event(event), draw);
        }
        return answer;
    }

    std::map<std::string, std::int32_t> team_clocks_;
    std::array<RecentLine, 64> recent_;
    std::size_t next_ = 0;
    std::int32_t last_ = 0;
};

}  // namespace chat_queue
