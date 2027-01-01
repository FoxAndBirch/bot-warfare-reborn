// botnav_black_box.hpp -- Diagnostic trace file writer and event table (bots_debug_trace, off by default).
//
// The fields of the rows and events are in botnav_black_box_rows.hpp, and the rule list in botnav_black_box_rules.hpp.
//
// It only records. It has no random number, asks for no route and no sight or collision check, and runs no decision code.
// Nothing here is read by a bot's decisions. The caller gives it the clock and the files, so this header can be tested
// without the game.
//
// Json       builds the members of one line. Text is escaped, and a number that isn't finite is null, never 0.
// Writer     numbers the lines, splits the files between two game steps, and ends each one with its counts.
// Table      for each bot and field, the last event that changed it, and the value that it wrote.
#pragma once
#include "hal/game_traits.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace botbox {

constexpr int kFormat = 1;                                       // the file format
constexpr int kRecorder = 2;                                     // what is recorded, and how (v2: pitch/gaze/posture/cues)
constexpr int kMaxBots = botnav::hal::GameTraits::kMaxClients;
constexpr std::uint64_t kSplitBytes = 250ull * 1024ull * 1024ull;
constexpr std::uint64_t kMinFreeBytes = 10ull * 1024ull * 1024ull * 1024ull;
constexpr std::int64_t kFlushUs = 1000000;                       // real time between two writes
constexpr std::size_t kBufferBytes = 1024u * 1024u;              // written earlier when the buffer is this full

// The members of one JSON object, without its outer braces.
class Json {
public:
    Json& i(std::string_view key, std::int64_t v) {
        name(key);
        return number(v);
    }
    Json& u(std::string_view key, std::uint64_t v) {
        name(key);
        return number(v);
    }
    Json& b(std::string_view key, bool v) { return i(key, v ? 1 : 0); }
    // With 2 decimals. Not finite: null.
    Json& f(std::string_view key, double v) {
        name(key);
        return real(v);
    }
    Json& s(std::string_view key, std::string_view v) {
        name(key);
        text(v);
        return *this;
    }
    Json& null(std::string_view key) {
        name(key);
        out_ += "null";
        return *this;
    }
    // Another object's members as an object, or null if there's none.
    Json& object(std::string_view key, const Json* members) {
        if (!members) return null(key);
        name(key);
        out_ += '{';
        out_ += members->out_;
        out_ += '}';
        return *this;
    }
    Json& open(std::string_view key) { return begin(key, '{'); }
    Json& list(std::string_view key) { return begin(key, '['); }
    // Inside a list: a value without a key.
    Json& item(std::int64_t v) {
        comma();
        return number(v);
    }
    Json& item_f(double v) {
        comma();
        return real(v);
    }
    Json& item_s(std::string_view v) {
        comma();
        text(v);
        return *this;
    }
    Json& item_null() {
        comma();
        out_ += "null";
        return *this;
    }
    Json& open_item(char c) {
        comma();
        out_ += c;
        first_ = true;
        return *this;
    }
    Json& close(char c) {  // '}' or ']'
        out_ += c;
        first_ = false;
        return *this;
    }
    const std::string& str() const noexcept { return out_; }

private:
    Json& begin(std::string_view key, char c) {
        name(key);
        out_ += c;
        first_ = true;
        return *this;
    }
    void comma() {
        if (!first_) out_ += ',';
        first_ = false;
    }
    void name(std::string_view key) {
        comma();
        text(key);
        out_ += ':';
    }
    template <class T> Json& number(T v) {
        std::array<char, 24> buf{};
        const auto r = std::to_chars(buf.data(), buf.data() + buf.size(), v);
        out_.append(buf.data(), r.ptr);
        return *this;
    }
    Json& real(double v) {
#ifdef BOX_MUTANT_NAN_AS_ZERO
        if (!std::isfinite(v)) v = 0.0;
#endif
        if (!std::isfinite(v) || std::fabs(v) > 1.0e15) {
            out_ += "null";
            return *this;
        }
        std::array<char, 40> buf{};
        const auto r = std::to_chars(buf.data(), buf.data() + buf.size(), v, std::chars_format::fixed, 2);
        if (r.ec != std::errc{}) {
            out_ += "null";
            return *this;
        }
        const std::string_view t(buf.data(), static_cast<std::size_t>(r.ptr - buf.data()));
        out_ += t == "-0.00" ? std::string_view("0.00") : t;
        return *this;
    }
    void text(std::string_view v) {
        out_ += '"';
        for (const char c : v) {
            const auto n = static_cast<unsigned char>(c);
#ifndef BOX_MUTANT_UNESCAPED_TEXT
            if (c == '"' || c == '\\') {
                out_ += '\\';
                out_ += c;
                continue;
            }
            if (n < 0x20u || n > 0x7Eu) {  // ASCII only, so a name can't break a line
                constexpr char kHex[] = "0123456789abcdef";
                out_ += "\\u00";
                out_ += kHex[n >> 4];
                out_ += kHex[n & 15u];
                continue;
            }
#endif
            (void)n;
            out_ += c;
        }
        out_ += '"';
    }

    std::string out_;
    bool first_ = true;
};

// Where the files go. The game's version writes real files. The test's keeps them in memory.
class Store {
public:
    virtual ~Store() = default;
    virtual bool open_part(unsigned part) = 0;                   // a new file. Never over one that exists
    virtual bool write(const char* data, std::size_t size) = 0;  // to the open part, through to the disk
    virtual bool close_part() = 0;
    virtual std::optional<std::uint64_t> free_bytes() = 0;       // nothing if it can't be read
};

enum class Kind : std::uint8_t {
    kHead, kRules, kLobby, kPhase, kStep, kPlayers, kRow, kDecision, kEvent, kUnknown, kLife, kDeath, kDamage, kScore, kEnd, kCount
};
constexpr std::size_t kKinds = static_cast<std::size_t>(Kind::kCount);
constexpr std::array<const char*, kKinds> kKindNames{"head",  "rules",   "lobby", "phase", "step",   "players", "row",
                                                     "decision", "event", "unknown", "life", "death", "damage", "score",
                                                     "end"};

struct Counts {
    std::uint64_t lines = 0;                        // all lines, also "end"
    std::array<std::uint64_t, kKinds> kinds{};
    std::array<std::uint64_t, kMaxBots> bot_rows{};
};

struct Limits {
    std::uint64_t split = kSplitBytes;
    std::uint64_t min_free = kMinFreeBytes;
    std::int64_t flush_us = kFlushUs;
    std::size_t buffer = kBufferBytes;
};

enum class State : std::uint8_t { kOff, kOn, kClosed, kCutShort, kFailed };

class Writer {
public:
    State state() const noexcept { return state_; }
    bool on() const noexcept { return state_ == State::kOn; }
    unsigned part() const noexcept { return part_; }
    std::uint64_t next_seq() const noexcept { return seq_ + 1u; }  // the number the next line gets
    const Counts& all() const noexcept { return all_; }            // of the whole series so far

    // head and rules: the members of those two lines, which begin every part. False if it can't start.
    bool open(Store& store, std::string head, std::string rules, std::int64_t us, const Limits& limits = {}) {
        if (state_ == State::kOn) return false;
        *this = Writer{};
        store_ = &store;
        head_ = std::move(head);
        rules_ = std::move(rules);
        limits_ = limits;
        flushed_us_ = us;
        if (!enough_space()) {
            state_ = State::kCutShort;  // nothing was created
            store_ = nullptr;
            return false;
        }
        state_ = State::kOn;
        return start_part();
    }

    // Before a game step's first line. Only here can a new part start, so a step's lines are always in one file.
    void begin_step(std::int32_t ms, std::int64_t us) {
        if (!on()) return;
#ifndef BOX_MUTANT_SPLITS_INSIDE_A_STEP
        split_if_full(ms, us);
#endif
        tick(ms, us);
    }

    // One line. Returns its number, 0 if it wasn't recorded. bot: only for rows, -1 otherwise.
    std::uint64_t put(Kind kind, const Json& members, int bot = -1) {
        if (!on() || kind == Kind::kHead || kind == Kind::kRules || kind == Kind::kEnd) return 0u;
        if (kind == Kind::kRow && (bot < 0 || bot >= kMaxBots)) return 0u;
        const std::uint64_t n = line(kind, members.str());
        if (kind == Kind::kRow) {
            ++here_.bot_rows[static_cast<std::size_t>(bot)];
            ++all_.bot_rows[static_cast<std::size_t>(bot)];
        }
#ifdef BOX_MUTANT_SPLITS_INSIDE_A_STEP
        split_if_full(0, flushed_us_);
#endif
        return on() ? n : 0u;
    }

    // Writes the buffer about once a second, or earlier if it's nearly full, and checks the disk then.
    void tick(std::int32_t ms, std::int64_t us) {
        if (!on()) return;
#ifdef BOX_MUTANT_NEVER_WRITES_IN_BETWEEN
        if (buf_.size() < limits_.buffer) return;
#else
        if (us - flushed_us_ < limits_.flush_us && buf_.size() < limits_.buffer) return;
#endif
        flushed_us_ = us;
        if (!flush()) return;
#ifndef BOX_MUTANT_IGNORES_LOW_DISK
        if (!enough_space()) finish("disk", ms, us, true, Json{});
#else
        (void)ms;
#endif
    }

    // Ends the series. last: more members for the last "end" line.
    void close(const char* why, std::int32_t ms, std::int64_t us, const Json& last = {}) {
        if (on()) finish(why, ms, us, false, last);
    }

private:
    bool enough_space() {
        const std::optional<std::uint64_t> free = store_->free_bytes();
        return free && *free >= limits_.min_free;  // unknown counts as too little
    }

    std::uint64_t line(Kind kind, const std::string& members) {
        ++seq_;
        const std::size_t before = buf_.size();
        buf_ += "{\"type\":\"";
        buf_ += kKindNames[static_cast<std::size_t>(kind)];
        buf_ += "\",\"seq\":";
        buf_ += std::to_string(seq_);
        if (!members.empty()) {
            buf_ += ',';
            buf_ += members;
        }
        buf_ += "}\n";
        bytes_ += buf_.size() - before;
        for (Counts* c : {&here_, &all_}) {
            ++c->lines;
            ++c->kinds[static_cast<std::size_t>(kind)];
        }
        return seq_;
    }

    bool start_part() {
        ++part_;
        here_ = Counts{};
        bytes_ = 0u;
#ifdef BOX_MUTANT_NUMBERS_START_AGAIN
        seq_ = 0u;
#endif
        if (!store_->open_part(part_)) {
            fail();
            return false;
        }
#ifdef BOX_MUTANT_ONLY_THE_FIRST_PART_HAS_A_HEAD
        if (part_ > 1u) return true;
#endif
        Json h;
        h.i("format", kFormat).i("recorder", kRecorder).u("part", part_);
        line(Kind::kHead, head_.empty() ? h.str() : h.str() + "," + head_);
        line(Kind::kRules, rules_);
        return true;
    }

    void split_if_full(std::int32_t ms, std::int64_t us) {
        if (bytes_ < limits_.split) return;
        end_line("split", ms, us, false, false, Json{});
        if (!flush() || !end_part()) return;
        flushed_us_ = us;
        start_part();
    }

    void finish(const char* why, std::int32_t ms, std::int64_t us, bool cut_short, const Json& last) {
        end_line(why, ms, us, true, cut_short, last);
        if (!flush() || !end_part()) return;
        state_ = cut_short ? State::kCutShort : State::kClosed;
        store_ = nullptr;
    }

    // Its own line counts too, so a reader can compare these numbers with what it reads.
    void end_line(const char* why, std::int32_t ms, std::int64_t us, bool last, bool cut_short, const Json& more) {
        Json e;
        e.u("part", part_).b("last", last).s("why", why).b("cut_short", cut_short).i("ms", ms).i("us", us);
        const auto counts = [&e](std::string_view key, Counts c) {
#ifndef BOX_MUTANT_END_LEAVES_ITSELF_OUT
            ++c.lines;
            ++c.kinds[static_cast<std::size_t>(Kind::kEnd)];
#endif
            e.open(key).u("lines", c.lines);
            for (std::size_t k = 0; k < kKinds; ++k) e.u(kKindNames[k], c.kinds[k]);
            e.list("bot_rows");
            for (const std::uint64_t n : c.bot_rows) e.item(static_cast<std::int64_t>(n));
            e.close(']').close('}');
        };
        counts("here", here_);
        counts("total", all_);
        line(Kind::kEnd, more.str().empty() ? e.str() : e.str() + "," + more.str());
    }

    bool flush() {
        if (buf_.empty()) return true;
        const bool ok = store_->write(buf_.data(), buf_.size());
        buf_.clear();
        if (!ok) fail();
        return ok;
    }

    bool end_part() {
        if (store_->close_part()) return true;
        fail();
        return false;
    }

    // After an error, nothing more is written, and no "end" either. So the reader sees that the series is broken.
    void fail() {
#ifdef BOX_MUTANT_AN_END_AFTER_AN_ERROR
        Json e;
        e.u("part", part_).b("last", true);
        line(Kind::kEnd, e.str());
        store_->write(buf_.data(), buf_.size());
#endif
        buf_.clear();
        store_->close_part();
        store_ = nullptr;
        state_ = State::kFailed;
    }

    State state_ = State::kOff;
    Store* store_ = nullptr;
    std::string head_, rules_, buf_;
    Limits limits_{};
    std::uint64_t seq_ = 0u;
    std::uint64_t bytes_ = 0u;  // of this part, also what is still in the buffer
    std::int64_t flushed_us_ = 0;
    unsigned part_ = 0u;
    Counts here_{}, all_{};
};

// Core step event fields.
enum class Field : std::uint8_t { kGoal, kRequest, kRoute, kOrder, kCount };
constexpr std::size_t kFields = static_cast<std::size_t>(Field::kCount);
constexpr std::array<const char*, kFields> kFieldNames{"goal", "request", "route", "order"};

// A field's value, bit for bit. The caller puts everything in it that makes two values different.
using Key = std::array<std::uint32_t, 8>;

// For each bot and field: the number of the last event that changed it, and the value that it wrote.
class Table {
public:
    // A new life starts without any events. So nothing is linked to the life before, unless the caller records again
    // that a value was carried over.
    void new_life(int bot) {
        if (!valid(bot)) return;
#ifndef BOX_MUTANT_LINKS_TO_THE_LAST_LIFE
        for (Entry& e : bots_[static_cast<std::size_t>(bot)]) e = Entry{};
#endif
    }

    // After the event's line: its number and the value it wrote.
    void wrote(int bot, Field field, const Key& value, std::uint64_t seq) {
        if (!valid(bot) || seq == 0u) return;
        at(bot, field) = Entry{seq, value};
    }

    // The last event of this field, 0 if there's none in this life.
    std::uint64_t last(int bot, Field field) const { return valid(bot) ? at(bot, field).seq : 0u; }

    // The event that wrote the value that a decision used: the last one, but only if it wrote that same value.
    // Otherwise 0. Then it's up to the reader to look for an earlier one. It's never guessed here.
    std::uint64_t wrote_it(int bot, Field field, const Key& used) const {
        if (!valid(bot)) return 0u;
        const Entry& e = at(bot, field);
#ifdef BOX_MUTANT_ALWAYS_THE_LAST_EVENT
        (void)used;
        return e.seq;
#else
        return e.seq != 0u && e.value == used ? e.seq : 0u;
#endif
    }

    // When a row is written: does its value have no event? Something without one changed it, or nothing has recorded
    // it yet. Then the caller writes an "unknown" line and passes its number to wrote(), so it's reported only once.
    bool unknown(int bot, Field field, const Key& now) const {
        if (!valid(bot)) return false;
#ifdef BOX_MUTANT_NO_UNKNOWN_WRITER
        (void)field;
        (void)now;
        return false;
#else
        const Entry& e = at(bot, field);
        return e.seq == 0u ? now != Key{} : e.value != now;
#endif
    }

private:
    struct Entry {
        std::uint64_t seq = 0u;
        Key value{};
    };
    static bool valid(int bot) noexcept { return bot >= 0 && bot < kMaxBots; }
    Entry& at(int bot, Field f) { return bots_[static_cast<std::size_t>(bot)][static_cast<std::size_t>(f)]; }
    const Entry& at(int bot, Field f) const {
        return bots_[static_cast<std::size_t>(bot)][static_cast<std::size_t>(f)];
    }

    std::array<std::array<Entry, kFields>, kMaxBots> bots_{};
};

}  // namespace botbox
