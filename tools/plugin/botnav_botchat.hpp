// botnav_botchat.hpp -- Bot chat line pools and reply keyword classifier, loaded from an editable text file.
//
// No engine calls: the core parser runs standalone, and the glue (botnav_botchat_glue.inl) only
// moves its answers to and from script. What a bot says and when stays in _bot_banter.gsc; this holds the
// STORE that _bot_banter used to build into four level arrays at every level start.
//
// THE FILE
//   # a note                    any line whose first non-blank character is '#'; blank lines are ignored
//   [generic_kill]              a pool: a-z, 0-9 and _ only, at most 64 characters, once per file
//   got 'em                     a line: index 0 of the pool. Lines are trimmed of surrounding blanks
//   {} down                     a slot line: {} is where a name, number or weapon goes, at most one
//   [classify]                  the reply rules, tried in order on what a player typed (lower case)
//   reply_hacks "hack" "cheat"  a rule: the reply pool, then quoted keywords; any keyword inside the text matches,
//                               a leading or trailing blank in a keyword meaning a word edge (keyword_in)
//   reply_named {name}          the rule that matches the answering bot's own name (lower case)
// A line's index is its order in its pool. The shipped file lists each pool's plain lines first and its slot
// lines after, which is the order _bot_banter's arrays gave them, so every (pool, index) is today's line.
//
// A FILE IS TAKEN WHOLE OR REFUSED WHOLE: parse() answers false with the line number and the reason, and the
// caller falls back to the next source. Keys that a file drops or adds are not refusals: lacks()/extra() list
// them against a reference table for the warning.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace botnav {
namespace botchat {

constexpr std::size_t kMaxFileBytes = 1024 * 1024;
constexpr std::size_t kMaxKey = 64;
constexpr std::size_t kMaxLines = 32768;
constexpr std::size_t kMaxRules = 512;
constexpr std::size_t kFill = 32;       // the longest fill a line must leave room for
// A conservative cap on a line, its fill included: 149 characters, matching G_Say (0x502b60), which copies a player's
// message into a 0x96-byte buffer (push 0x96 at 0x502c1b). Because a bot's sayall does not emit a say; record or
// raise a "say" notify the way G_Say does for a human player, this cap is enforced on loaded chat files as a safety bound.
constexpr std::size_t kMaxSaid = 149;
constexpr const char* kContract = "botchat-v1";

struct Line {
    std::string pre;   // a plain line's whole text, or a slot line's text before {}
    std::string post;  // a slot line's text after {}
    bool slot = false;
    bool has_choices = false;
};

struct Rule {
    std::string kind;                // the reply pool's event, e.g. reply_hacks
    std::vector<std::string> words;  // matched with a plain substring test
    bool name = false;               // {name}: the answering bot's own name
};

struct Table {
    std::vector<std::string> order;                          // pools in file order
    std::unordered_map<std::string, std::vector<Line>> pools;
    std::vector<Rule> rules;
    std::size_t lines = 0;
    std::size_t slots = 0;
};

inline bool key_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }

inline std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

inline std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// One [classify] rule line: a pool event, then quoted keywords or {name}.
inline bool parse_rule(const std::string& s, Rule& r, std::string& why) {
    std::size_t i = 0;
    while (i < s.size() && key_char(s[i])) ++i;
    if (i == 0 || i > kMaxKey) { why = "a rule must start with its reply pool (a-z, 0-9, _)"; return false; }
    r.kind = s.substr(0, i);
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') ++i;
        if (i >= s.size()) break;
        if (s.compare(i, 6, "{name}") == 0) { r.name = true; i += 6; continue; }
        if (s[i] != '"') { why = "a keyword must be in double quotes, or {name}"; return false; }
        const std::size_t end = s.find('"', i + 1);
        if (end == std::string::npos) { why = "a keyword's closing quote is missing"; return false; }
        if (end == i + 1) { why = "an empty keyword would match everything"; return false; }
        r.words.push_back(s.substr(i + 1, end - i - 1));
        i = end + 1;
    }
    if (r.words.empty() && !r.name) { why = "a rule has no keyword"; return false; }
    return true;
}

inline bool parse(const std::string& text, Table& t, std::string& why) {
    t = Table{};
    if (text.empty()) { why = "the file is empty"; return false; }
    if (text.size() > kMaxFileBytes) { why = "the file is larger than " + std::to_string(kMaxFileBytes) + " bytes"; return false; }
    std::string cur;           // the pool being filled, "" before the first header
    bool in_classify = false;
    bool seen_classify = false;
    std::size_t lineno = 0, pos = 0;
    auto fail = [&](const std::string& w) { why = "line " + std::to_string(lineno) + ": " + w; return false; };
    while (pos <= text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        const std::string raw = text.substr(pos, nl - pos);
        pos = nl + 1;
        ++lineno;
        for (unsigned char c : raw)
            if (c != '\t' && c != '\r' && (c < 0x20 || c > 0x7e)) return fail("a character outside printable ASCII");
        const std::string s = trim(raw);
        if (s.empty() || s[0] == '#') { if (nl == text.size()) break; continue; }
        if (s[0] == '[') {
            if (s.back() != ']') return fail("a pool header must end with ]");
            const std::string key = s.substr(1, s.size() - 2);
            if (key.empty() || key.size() > kMaxKey) return fail("a pool name must be 1 to 64 characters");
            for (char c : key)
                if (!key_char(c)) return fail("a pool name may hold a-z, 0-9 and _ only");
            if (!cur.empty() && t.pools[cur].empty()) return fail("pool [" + cur + "] has no line");
            if (key == "classify") {
                if (seen_classify) return fail("[classify] appears twice");
                seen_classify = in_classify = true;
                cur.clear();
                continue;
            }
            if (t.pools.count(key)) return fail("pool [" + key + "] appears twice");
            in_classify = false;
            cur = key;
            t.pools[key];
            t.order.push_back(key);
            continue;
        }
        if (in_classify) {
            Rule r;
            std::string w;
            if (!parse_rule(s, r, w)) return fail(w);
            if (t.rules.size() >= kMaxRules) return fail("more than " + std::to_string(kMaxRules) + " rules");
            t.rules.push_back(r);
            continue;
        }
        if (cur.empty()) return fail("a line before any [pool]");
        Line l;
        std::size_t slot_pos = std::string::npos;
        std::size_t max_len = 0;
        for (std::size_t i = 0; i < s.size();) {
            if (s[i] == '}') return fail("a stray { or }");
            if (s[i] != '{') {
                ++max_len;
                ++i;
                continue;
            }
            if (i + 1 < s.size() && s[i + 1] == '}') {
                if (slot_pos != std::string::npos) return fail("more than one {}, or a stray { or }");
                slot_pos = i;
                i += 2;
                continue;
            }
            const std::size_t close = s.find('}', i + 1);
            if (close == std::string::npos) return fail("a stray { or }");
            const std::string_view inner(s.data() + i + 1, close - i - 1);
            if (inner.find('{') != std::string_view::npos || inner.find('|') == std::string_view::npos)
                return fail("a stray { or }");
            l.has_choices = true;
            std::size_t best = 0, part_start = 0;
            while (true) {
                const std::size_t bar = inner.find('|', part_start);
                const std::size_t part_len = (bar == std::string_view::npos ? inner.size() : bar) - part_start;
                if (part_len > best) best = part_len;
                if (bar == std::string_view::npos) break;
                part_start = bar + 1;
            }
            max_len += best;
            i = close + 1;
        }
        if (slot_pos == std::string::npos) {
            l.pre = s;
        } else {
            l.pre = s.substr(0, slot_pos);
            l.post = s.substr(slot_pos + 2);
            l.slot = true;
        }
        if (max_len + (l.slot ? kFill : 0) > kMaxSaid)
            return fail("longer than " + std::to_string(kMaxSaid) + " characters" + (l.slot ? " with a 32-character fill" : ""));
        if (t.lines >= kMaxLines) return fail("more than " + std::to_string(kMaxLines) + " lines");
        t.pools[cur].push_back(l);
        ++t.lines;
        if (l.slot) ++t.slots;
        if (nl == text.size()) break;
    }
    if (!cur.empty() && t.pools[cur].empty()) { why = "pool [" + cur + "] has no line"; return false; }
    if (t.order.empty()) { why = "the file has no pool"; return false; }
    return true;
}

// Expands {opt1|opt2|...} inline choice groups in a validated line segment.
template <class Draw>
inline std::string expand_choices(const std::string& raw, Draw&& draw_int) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size();) {
        if (raw[i] != '{') {
            out.push_back(raw[i++]);
            continue;
        }
        const std::size_t close = raw.find('}', i + 1);
        if (close == std::string::npos) {
            out.push_back(raw[i++]);
            continue;
        }
        const std::string_view inner(raw.data() + i + 1, close - i - 1);
        std::vector<std::string_view> opts;
        std::size_t start = 0;
        while (true) {
            const std::size_t bar = inner.find('|', start);
            if (bar == std::string_view::npos) {
                opts.push_back(inner.substr(start));
                break;
            }
            opts.push_back(inner.substr(start, bar - start));
            start = bar + 1;
        }
        if (!opts.empty()) {
            const int idx = opts.size() == 1 ? 0 : draw_int(static_cast<int>(opts.size()));
            const std::size_t safe = (idx >= 0 && static_cast<std::size_t>(idx) < opts.size())
                ? static_cast<std::size_t>(idx) : 0u;
            out.append(opts[safe].data(), opts[safe].size());
        }
        i = close + 1;
    }
    return out;
}

inline std::string tidy_expanded(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool prev_space = true;
    for (char c : s) {
        if (c == ' ') {
            if (!prev_space) out.push_back(' ');
            prev_space = true;
        } else {
            out.push_back(c);
            prev_space = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// The pool's line count, or -1 when the pool does not exist (script reads undefined).
inline int count(const Table& t, const std::string& key) {
    const auto it = t.pools.find(key);
    return it == t.pools.end() ? -1 : static_cast<int>(it->second.size());
}

// The line at index i, expanding {a|b} choices with draw_int when present.
template <class Draw>
inline bool line_render(const Table& t, const std::string& key, int i, const std::string* fill,
                        std::string& out, Draw&& draw_int) {
    const auto it = t.pools.find(key);
    if (it == t.pools.end() || i < 0 || static_cast<std::size_t>(i) >= it->second.size()) return false;
    const Line& l = it->second[static_cast<std::size_t>(i)];
    if (l.slot && !fill) return false;
    if (!l.has_choices) {
        out = l.slot ? (l.pre + *fill + l.post) : l.pre;
        return true;
    }
    const std::string pre = expand_choices(l.pre, draw_int);
    if (!l.slot) {
        out = tidy_expanded(pre);
        return true;
    }
    const std::string post = expand_choices(l.post, draw_int);
    // Tidy only pre and post so a player's name fill is preserved verbatim, while keeping clean spacing around it.
    std::string clean_pre = tidy_expanded(pre);
    if (!pre.empty() && pre.back() == ' ' && !clean_pre.empty()) clean_pre.push_back(' ');
    std::string clean_post = tidy_expanded(post);
    if (!post.empty() && post.front() == ' ' && !clean_post.empty()) clean_post.insert(clean_post.begin(), ' ');
    out = clean_pre + *fill + clean_post;
    return true;
}

// The line at index i. False when there is none, or it is a slot line and no fill was given: script reads
// undefined, which is _bot_banter's pick_line rule for a slot line with nothing to put in it.
inline bool line(const Table& t, const std::string& key, int i, const std::string* fill, std::string& out) {
    return line_render(t, key, i, fill, out, [](int) { return 0; });
}

// Session-persistent shuffle-bag (deck) per pool: deals every line once before reshuffling,
// and avoids repeating the last dealt line across reshuffle boundaries and map loads.
class ShuffleBag {
public:
    void clear() { decks_.clear(); }

    template <class Draw, class Avoid>
    int draw(const std::string& key, int pool_size, Draw&& draw_int, Avoid&& avoid) {
        if (pool_size <= 0) return -1;
        if (pool_size == 1) return 0;
        Deck& d = decks_[key];
        if (d.size != pool_size) {
            d.size = pool_size;
            d.last = -1;
            d.remaining.clear();
        }
        if (d.remaining.empty()) {
            d.remaining.resize(static_cast<std::size_t>(pool_size));
            for (int i = 0; i < pool_size; ++i) d.remaining[static_cast<std::size_t>(i)] = i;
            for (int i = pool_size - 1; i > 0; --i) {
                const int j = draw_int(i + 1);
                if (j >= 0 && j <= i) std::swap(d.remaining[static_cast<std::size_t>(i)], d.remaining[static_cast<std::size_t>(j)]);
            }
            if (d.last >= 0 && d.remaining.back() == d.last) {
                std::swap(d.remaining.back(), d.remaining.front());
            }
        }
        std::size_t pick_pos = d.remaining.size() - 1;
        for (std::size_t k = d.remaining.size(); k > 0; --k) {
            if (!avoid(key, d.remaining[k - 1])) {
                pick_pos = k - 1;
                break;
            }
        }
        const int chosen = d.remaining[pick_pos];
        d.remaining[pick_pos] = d.remaining.back();
        d.remaining.pop_back();
        d.last = chosen;
        return chosen;
    }

private:
    struct Deck {
        int size = 0;
        int last = -1;
        std::vector<int> remaining;
    };
    std::unordered_map<std::string, Deck> decks_;
};

inline std::uint32_t fnv1a_seed(std::string_view s) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

// Subtle per-bot typing style: keeps authored shouts and player-name fills verbatim while giving
// individual bots consistent capitalization/punctuation quirks and mood-driven caps bursts.
template <class Draw>
inline std::string apply_typing_style(const std::string& text, const std::string* protected_fill,
                                      std::uint32_t bot_seed, bool animated, bool urgent, Draw&& draw_int) {
    if (text.empty()) return text;
    std::size_t upper = 0, lower_cnt = 0;
    for (unsigned char c : text) {
        if (c >= 'A' && c <= 'Z') ++upper;
        else if (c >= 'a' && c <= 'z') ++lower_cnt;
    }
    // Preserve lines already intentionally shouted or non-alphabetic.
    if (lower_cnt == 0 || upper * 2 >= lower_cnt) return text;

    std::size_t fill_start = std::string::npos, fill_end = std::string::npos;
    if (protected_fill && !protected_fill->empty()) {
        fill_start = text.find(*protected_fill);
        if (fill_start != std::string::npos) fill_end = fill_start + protected_fill->size();
    }
    auto in_fill = [&](std::size_t i) { return fill_start != std::string::npos && i >= fill_start && i < fill_end; };

    std::string out = text;

    // Animated (hot/tilted) bots occasionally burst into ALL CAPS on short reactions.
    if (animated && out.size() <= 46 && draw_int(100) < (urgent ? 30 : 20)) {
        for (std::size_t i = 0; i < out.size(); ++i) {
            if (!in_fill(i) && out[i] >= 'a' && out[i] <= 'z') out[i] = static_cast<char>(out[i] - 'a' + 'A');
        }
        return out;
    }

    const std::uint32_t bucket = bot_seed % 5u;
    if (bucket == 3u) {
        // Sentence-case typer: capitalize first letter when not inside a filled name.
        if (!in_fill(0) && out[0] >= 'a' && out[0] <= 'z') {
            out[0] = static_cast<char>(out[0] - 'a' + 'A');
        }
    } else if (bucket == 4u && out.size() + 3 <= kMaxSaid) {
        const char back = out.back();
        const bool ends_word = (back >= 'a' && back <= 'z') || (back >= 'A' && back <= 'Z');
        if (ends_word) {
            const int r = draw_int(100);
            if (urgent && r < 22) out.push_back('!');
            else if (!urgent && out.size() <= 38 && r < 14) out += "...";
        }
    }
    return out;
}

inline bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
inline bool alpha_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool digit_char(char c) { return c >= '0' && c <= '9'; }

inline std::string deleet(std::string_view s) {
    bool has_alpha = false;
    for (char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) { has_alpha = true; break; }
    }
    std::string out(s);
    if (!has_alpha) return out;
    for (char& c : out) {
        switch (c) {
        case '0': c = 'o'; break;
        case '1': c = 'i'; break;
        case '3': c = 'e'; break;
        case '4': c = 'a'; break;
        case '5': c = 's'; break;
        case '7': c = 't'; break;
        default: break;
        }
    }
    return out;
}

// Strips a leading [CLAN] tag (e.g. "[DE] markus89" -> "markus89", "[H2O2] vex" -> "vex")
// and surrounding non-alphanumeric punctuation ("vex." -> "vex"), provided >= 3 word chars remain.
inline std::string strip_name_core(std::string_view raw) {
    std::string s = lower(std::string(raw));
    if (!s.empty() && s.front() == '[') {
        const std::size_t close = s.find(']');
        if (close != std::string::npos && close + 1 < s.size()) {
            const std::string rest = trim(s.substr(close + 1));
            std::size_t alnum = 0;
            for (char c : rest) if (word_char(c)) ++alnum;
            if (alnum >= 3) s = rest;
        }
    }
    std::size_t a = 0, b = s.size();
    while (a < b && !word_char(s[a])) ++a;
    while (b > a && !word_char(s[b - 1])) --b;
    return s.substr(a, b - a);
}

// Common English / CoD chat words that should never hijack a bot's name via partial matching
// (full multi-word names like "wrong lobby" still match verbatim in Tier 1).
inline bool is_name_stopword(std::string_view w) {
    static constexpr std::string_view kStops[] = {
        "the", "and", "for", "are", "not", "but", "all", "can", "was", "one", "two", "out", "get", "got",
        "how", "who", "why", "did", "now", "too", "off", "yes", "nah", "hey", "sup", "bro", "man", "guy",
        "lol", "wtf", "omg", "afk", "pro", "bad", "mad", "sad", "big", "new", "old", "way", "day", "run",
        "gun", "hit", "aim", "lag", "bot", "you", "his", "her", "its", "our", "she", "him", "see", "say",
        "that", "this", "with", "from", "have", "just", "what", "when", "your", "they", "them", "then",
        "than", "here", "were", "been", "into", "over", "some", "more", "very", "good", "nice", "game",
        "play", "kill", "shot", "team", "stop", "cant", "dont", "wont", "like", "know", "yeah", "nope",
        "lmao", "haha", "back", "come", "down", "even", "only", "real", "time", "well", "will", "work",
        "also", "much", "make", "take", "wait", "look", "need", "want", "said", "dead", "bots", "chat",
        "would", "could", "should", "where", "there", "their", "about", "after", "still", "think", "right",
        "lobby", "wrong", "skill", "issue", "asked", "flash", "knife", "spray", "trial", "energy", "going",
    };
    for (std::string_view s : kStops) {
        if (w == s) return true;
    }
    return false;
}

// Damerau-Levenshtein distance <= 1 (1 substitution, insertion, deletion, or adjacent swap).
inline bool edit_dist_le1(std::string_view a, std::string_view b) {
    const std::size_t na = a.size(), nb = b.size();
    if (na == nb) {
        std::size_t diff = 0, first = 0;
        for (std::size_t i = 0; i < na; ++i) {
            if (a[i] != b[i]) {
                if (diff == 0) first = i;
                else if (diff == 1 && i == first + 1 && a[first] == b[i] && a[i] == b[first]) return true;
                else return false;
                ++diff;
            }
        }
        return diff <= 1;
    }
    if (na + 1 != nb && nb + 1 != na) return false;
    const std::string_view& sh = na < nb ? a : b;
    const std::string_view& lo = na < nb ? b : a;
    std::size_t i = 0, j = 0;
    bool skipped = false;
    while (i < sh.size() && j < lo.size()) {
        if (sh[i] == lo[j]) { ++i; ++j; }
        else {
            if (skipped) return false;
            skipped = true;
            ++j;
        }
    }
    return true;
}

// Extracts searchable lowercase tokens (including CamelCase parts, stripped trailing digits,
// xX...Xx wrappers, and deleeted forms) from a bot's display name.
inline std::vector<std::string> name_tokens(std::string_view raw) {
    std::string work(raw);
    if (!work.empty() && work.front() == '[') {
        const std::size_t close = work.find(']');
        if (close != std::string::npos && close + 1 < work.size()) {
            const std::string rest = trim(work.substr(close + 1));
            std::size_t alnum = 0;
            for (char c : rest) if (alpha_char(c) || digit_char(c)) ++alnum;
            if (alnum >= 3) work = rest;
        }
    }
    std::vector<std::string> out;
    auto push_unique = [&](const std::string& tok) {
        if (tok.size() < 3) return;
        if (std::find(out.begin(), out.end(), tok) == out.end()) out.push_back(tok);
    };
    auto add_variants = [&](const std::string& tok) {
        if (tok.size() < 3) return;
        push_unique(tok);
        const std::string dl = deleet(tok);
        push_unique(dl);
        // Strip leading/trailing "xx" decoration ("xxsn1p3rxx" -> "sn1p3r" / "sniper")
        if (tok.size() >= 7 && tok.rfind("xx", 0) == 0 && tok.substr(tok.size() - 2) == "xx") {
            const std::string mid = tok.substr(2, tok.size() - 4);
            push_unique(mid);
            push_unique(deleet(mid));
        }
        // Strip trailing digits ("markus89" -> "markus", "nokia3310" -> "nokia", "makita18v" -> "makita")
        std::size_t alpha_end = 0;
        while (alpha_end < tok.size() && tok[alpha_end] >= 'a' && tok[alpha_end] <= 'z') ++alpha_end;
        if (alpha_end >= 3 && alpha_end < tok.size() && digit_char(tok[alpha_end])) {
            push_unique(tok.substr(0, alpha_end));
        }
    };

    // Joined alphanumeric stem (e.g. "Solo_m0n" -> "solom0n" -> "solomon")
    std::string joined;
    for (char c : work) {
        const char lc = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        if (word_char(lc)) joined.push_back(lc);
    }
    add_variants(joined);

    // Split on non-alphanumeric separators, then split CamelCase boundaries within each piece.
    for (std::size_t i = 0; i < work.size();) {
        while (i < work.size() && !alpha_char(work[i]) && !digit_char(work[i])) ++i;
        std::size_t end = i;
        while (end < work.size() && (alpha_char(work[end]) || digit_char(work[end]))) ++end;
        if (end > i) {
            const std::string piece = work.substr(i, end - i);
            add_variants(lower(piece));
            // CamelCase split (e.g. SweatyBetty -> sweaty, betty; FeralRoomba -> feral, roomba)
            std::size_t cs = 0;
            for (std::size_t k = 1; k < piece.size(); ++k) {
                const bool prev_lo = piece[k - 1] >= 'a' && piece[k - 1] <= 'z';
                const bool cur_up = piece[k] >= 'A' && piece[k] <= 'Z';
                const bool next_lo = (k + 1 < piece.size()) && (piece[k + 1] >= 'a' && piece[k + 1] <= 'z');
                const bool prev_up = piece[k - 1] >= 'A' && piece[k - 1] <= 'Z';
                if ((prev_lo && cur_up) || (prev_up && cur_up && next_lo)) {
                    add_variants(lower(piece.substr(cs, k - cs)));
                    cs = k;
                }
            }
            if (cs > 0) add_variants(lower(piece.substr(cs)));
        }
        i = end;
    }
    return out;
}

inline std::vector<std::string> chat_words(std::string_view lower_text) {
    std::vector<std::string> words;
    for (std::size_t at = 0; at < lower_text.size();) {
        while (at < lower_text.size() && !word_char(lower_text[at])) ++at;
        std::size_t end = at;
        while (end < lower_text.size() && word_char(lower_text[end])) ++end;
        if (end > at) words.emplace_back(lower_text.substr(at, end - at));
        at = end;
    }
    return words;
}

inline bool word_bounded_in(std::string_view text, std::string_view needle) {
    if (needle.empty()) return false;
    for (std::size_t at = text.find(needle); at != std::string_view::npos; at = text.find(needle, at + 1)) {
        if (at > 0 && word_char(text[at - 1])) continue;
        const std::size_t end = at + needle.size();
        if (end < text.size() && word_char(text[end])) continue;
        return true;
    }
    return false;
}

// True when a lower-case player chat line mentions a bot by full name, stripped core name,
// unique partial/leetspeak token, or 1-edit typo (for the [classify] {name} rule).
inline bool name_mentioned(const std::string& lower_text, const std::string& raw_name) {
    const std::string lname = lower(raw_name);
    if (lname.size() >= 3 && lower_text.find(lname) != std::string::npos) return true;
    const std::string core = strip_name_core(raw_name);
    if (core.size() >= 3 && word_bounded_in(lower_text, core)) return true;
    const auto toks = name_tokens(raw_name);
    if (toks.empty()) return false;
    for (const std::string& w : chat_words(lower_text)) {
        if (w.size() < 3 || is_name_stopword(w)) continue;
        const std::string dw = deleet(w);
        for (const std::string& tok : toks) {
            if (tok == w || tok == dw) return true;
            if (w.size() >= 4 && (tok.find(w) != std::string::npos || tok.find(dw) != std::string::npos)) return true;
            if (w.size() >= 5 && tok.size() >= 5 && (edit_dist_le1(w, tok) || edit_dist_le1(dw, tok))) return true;
        }
    }
    return false;
}

// One keyword against what a player typed (owner, 11-29: "hey" kept answering "they", "lag" answered "flag"). A
// keyword's leading or trailing blank is a word edge, not a character: " hey" matches "hey" at the start of the
// text or after anything that is not a letter or digit, and "hi " matches "hi" before one or at the end. A keyword
// that was written with literal blanks ("hi ") therefore matches everything it matched before, and also "hi" at the
// end of a message or before punctuation. Blanks inside a keyword stay literal; a keyword of blanks only is literal.
inline bool keyword_in(const std::string& text, const std::string& w) {
    std::size_t a = 0, b = w.size();
    while (a < b && w[a] == ' ') ++a;
    while (b > a && w[b - 1] == ' ') --b;
    if (a == b) return text.find(w) != std::string::npos;
    const bool left = a > 0, right = b < w.size();
    const std::string core = w.substr(a, b - a);
    for (std::size_t at = text.find(core); at != std::string::npos; at = text.find(core, at + 1)) {
        if (left && at > 0 && word_char(text[at - 1])) continue;
        const std::size_t end = at + core.size();
        if (right && end < text.size() && word_char(text[end])) continue;
        return true;
    }
    return false;
}

// The first rule that matches what a player typed (already lower case, as classify_message received it).
// "" when none does; the caller keeps its own roll for that case.
inline std::string classify(const Table& t, const std::string& text, const std::string* name) {
    for (const Rule& r : t.rules) {
        for (const std::string& w : r.words)
            if (keyword_in(text, w)) return r.kind;
        if (r.name && name && name_mentioned(text, *name)) return r.kind;
    }
    return "";
}

// Pools the reference has and t lacks, and pools t has that the reference does not: the warning's two lists.
inline std::vector<std::string> lacks(const Table& t, const Table& ref) {
    std::vector<std::string> v;
    for (const std::string& k : ref.order)
        if (!t.pools.count(k)) v.push_back(k);
    return v;
}
inline std::vector<std::string> extra(const Table& t, const Table& ref) { return lacks(ref, t); }

// WHERE THE LINES COME FROM, in priority order:
//   1. user override file, storage/iw5/botchat.txt in the game folder: read-only, never overwritten;
//   2. the shipped default, plugins/botnav/botchat.default.txt;
//   3. the copy compiled into the DLL, so a missing or broken install never leaves the bots with nothing to say.
// A file is taken whole or passed over whole. notes say why a file was passed over (user file refused: its line and why)
// or what is odd about the one taken (pools it lacks or adds; a default that is not this build's). The user override
// file being absent is not a note (it is optional). The default being absent is, because only the compiled-in copy remains.
// read(path, &text, &why) gives a file's bytes, or false with why ("missing", "unreadable"). The caller provides the
// file reader so unit tests can exercise the full priority order without disk IO.
constexpr const char* kHisName = "storage/iw5/botchat.txt";
constexpr const char* kDefaultName = "plugins/botnav/botchat.default.txt";

struct Opened {
    Table table;
    std::string source;              // his | default | embedded
    std::vector<std::string> notes;
};

using Reader = std::function<bool(const std::string& path, std::string* text, std::string* why)>;

inline std::string pool_list(const std::vector<std::string>& v) {
    std::string s;
    for (std::size_t i = 0; i < v.size() && i < 6; ++i) s += (i ? ", " : "") + v[i];
    return v.size() > 6 ? s + ", ..." : s;
}

inline void resolve(const std::string& his_path, const std::string& default_path, const Table& ref,
                    const std::string& embedded, const Reader& read, Opened& out) {
    out = Opened{};
    std::string text, why;
    if (!his_path.empty() && read(his_path, &text, &why)) {
        if (parse(text, out.table, why)) {
            out.source = "his";
            const auto missing = lacks(out.table, ref), added = extra(out.table, ref);
            if (!missing.empty())
                out.notes.push_back(std::string(kHisName) + " has no [" + pool_list(missing) + "] (" +
                                    std::to_string(missing.size()) + " pools fall back to generic)");
            if (!added.empty())
                out.notes.push_back(std::string(kHisName) + " adds [" + pool_list(added) + "], which nothing asks for");
            return;
        }
        out.notes.push_back(std::string(kHisName) + " refused, " + why);
        out.table = Table{};
    }
    if (!default_path.empty() && read(default_path, &text, &why)) {
        if (parse(text, out.table, why)) {
            out.source = "default";
            if (text != embedded)
                out.notes.push_back(std::string(kDefaultName) + " differs from this DLL's own copy (an install from another build?)");
            return;
        }
        out.notes.push_back(std::string(kDefaultName) + " refused, " + why);
    } else {
        out.notes.push_back(std::string(kDefaultName) + " " + why);
    }
    out.table = ref;
    out.source = "embedded";
}

}  // namespace botchat
}  // namespace botnav
