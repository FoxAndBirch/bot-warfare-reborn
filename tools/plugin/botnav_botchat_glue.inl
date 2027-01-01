// botnav_botchat_glue.inl -- Live game glue for bot chat pools, dispatched via botnav_flood_next( op, ... ) through
// botnav_op_v1. botnav_botchat.hpp holds the standalone parser. Included into botnav_plugin.cpp's anonymous namespace
// after the argument helpers; iw5_trace_glue.inl's trace_dispatch_body asks trace_botchat_dispatch first, before any traversal context.
//
//   "botchat_open_v1", contract        reads the chat file and answers [ok, source, warning]:
//                                        ok 1 when a table is open; source his | default | embedded;
//                                        warning "" or why a file was passed over (script prints it once a level)
//   "botchat_count_v1", pool           the pool's line count, or undefined when it has none
//   "botchat_line_v1", pool, i, fill   the line, its fill put in; undefined when there is none, or for a slot line
//                                        with fill undefined (pick_line's rule). fill arrives as a string
//   "botchat_classify_v1", text, name  the reply pool's event for what a player typed, or "" for no rule
//   "botchat_status_v1"                "keys K plain P slots S rules R source X", for the chatpool print
//
// WHERE THE LINES COME FROM, in priority order, at every open (bc::resolve implements the order):
// user override storage/iw5/botchat.txt beside the plugins folder (read-only, never overwritten); then
// plugins/botnav/botchat.default.txt (the shipped default); then the copy compiled into this DLL
// (botnav_botchat_default.inc), so a missing or broken install never leaves the bots with nothing to say.
// A file is taken whole or passed over whole, and the warning names the file, the line and why.
// Plain file IO from those two paths: nothing is read through the game's search path.
#include "botnav_banter.inl"
#include "botnav_banter_queue.hpp"
#include <functional>

float trace_brain_banter_scale(int team_id = 0);

// Shared guarded random stream used by banter scheduling (included later in this TU).
namespace rnglue {
std::string heads_differ();
bool armed();
extern std::uint64_t g_checked;
}

namespace dbglue {
bool kit_receipt_enabled();
const std::array<unsigned, 9>& kit_receipt_counts();
bool persona_voice(const std::string& id, std::string* pool_out, float* talk_out);
}

namespace chatglue {
namespace bc = ::botnav::botchat;
#include "botnav_botchat_default.inc"

bc::Table g_table;
bc::Table g_ref;            // the compiled-in copy: the reference for dropped and added pools
bc::ShuffleBag g_deck;      // session-persistent per-pool shuffle-bag across map loads
bool g_ref_ok = false;
bool g_ok = false;
std::string g_source = "none";
std::string g_warning;

// A file of at most kMaxFileBytes; false with why when it is not there or cannot be read.
bool read_file(const std::string& path, std::string* out, std::string* why) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { *why = "missing"; return false; }
    out->clear();
    char buf[8192];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
        out->append(buf, n);
        if (out->size() > bc::kMaxFileBytes) break;
    }
    const bool bad = std::ferror(f) != 0;
    std::fclose(f);
    if (bad) { *why = "unreadable"; return false; }
    return true;
}

void open(const std::string& contract) {
    g_ok = false;
    g_source = "none";
    g_warning.clear();
    g_table = bc::Table{};
    if (contract != bc::kContract) { g_warning = "the script asks for contract " + contract + ", this DLL answers " + bc::kContract; return; }
    const std::string embedded(reinterpret_cast<const char*>(kBotchatDefault), kBotchatDefaultBytes);
    if (!g_ref_ok) {
        std::string why;
        g_ref_ok = bc::parse(embedded, g_ref, why);
        if (!g_ref_ok) { g_warning = "the DLL's own copy is refused: " + why; return; }
    }
    // dll_dir() is the game root's plugins\ folder; storage\iw5\ is its sibling under the same root.
    const std::string root = dll_dir();
    const std::string his = root.empty() ? root : root + "..\\storage\\iw5\\botchat.txt";
    const std::string def = root.empty() ? root : root + "botnav\\botchat.default.txt";
    bc::Opened o;
    bc::resolve(his, def, g_ref, embedded, read_file, o);
    g_table = std::move(o.table);
    g_source = o.source;
    g_ok = true;
    for (std::size_t i = 0; i < o.notes.size(); ++i) g_warning += (i ? "; " : "") + o.notes[i];
}

int draw(int max) {
    const auto irand = reinterpret_cast<int(__cdecl*)(int, int)>(0x0052EEE0);
    return irand(0, max);
}

float draw_float(float min, float max) {
    const auto flrand = reinterpret_cast<float(__cdecl*)(float, float)>(0x0052EE90);
    const volatile float rounded = flrand(min, max);
    return rounded;
}

bool has_pool(const std::string& pool) {
    return bc::count(g_table, pool) >= 0;
}

void add_float(float value) {
    const auto push = reinterpret_cast<void(__cdecl*)(float)>(0x0056AA70);
    push(value); Scr_AddArray();
}

void push_offer(const banter::EventChoice& result) {
    Scr_MakeArray();
    if (result.event.empty()) return;
    Scr_AddString(result.event.c_str()); Scr_AddArray();
    Scr_AddInt(result.chance); Scr_AddArray();
    add_float(result.delay);
    Scr_AddInt(static_cast<int>(result.fill)); Scr_AddArray();
    Scr_AddInt(result.team); Scr_AddArray();
}

// A string argument of any length up to 1,024, or false when the argument is not a string (undefined included).
bool arg_text(unsigned i, std::string* out) {
    if (i >= nparams() || arg_type(i) != kTypeString) return false;
    const char* s = Scr_GetString(i);
    if (!s) return false;
    out->assign(s, strnlen(s, 1024));
    return true;
}

// F0's checked variable layout. Read the level's three existing ring arrays
// by reference during this builtin; no value or VM pointer survives the call.
struct RingEntry {
    std::string key;
    int index;
    int time;
};

bool ring_array(unsigned arg, std::uint32_t& id) {
    if (!arg_given(arg) || arg_type(arg) != 1) return false;
    const auto* top = *reinterpret_cast<const vm_value* const*>(kVmTop);
    id = (top - arg)->raw;
    if (id == 0 || id > 0xffff) return false;
    return *reinterpret_cast<const unsigned char*>(0x01E72180 + 8u * id + 4u) == 0x16;
}

bool read_ring(std::vector<RingEntry>& ring) {
    if (!arg_given(6)) return true;  // GSC's no-ring case
    const auto find = reinterpret_cast<unsigned(__cdecl*)(unsigned, unsigned)>(0x005651F0);
    const auto text = reinterpret_cast<const char*(__cdecl*)(unsigned)>(0x00564270);
    constexpr unsigned char kFindHead[] = {0x8b, 0x4c, 0x24, 0x04, 0x8b, 0xc1, 0x6b, 0xc0, 0x65, 0x55, 0x56};
    constexpr unsigned char kTextHead[] = {0x8b, 0x44, 0x24, 0x04, 0x85, 0xc0, 0x74, 0x0e, 0x8b, 0x0d, 0x00, 0x20};
    if (std::memcmp(reinterpret_cast<const void*>(0x005651F0), kFindHead, sizeof kFindHead) ||
        std::memcmp(reinterpret_cast<const void*>(0x00564270), kTextHead, sizeof kTextHead)) return false;

    std::uint32_t array[3];
    for (unsigned i = 0; i < 3; ++i) if (!ring_array(6 + i, array[i])) return false;

    for (unsigned i = 0; i < 12; ++i) {
        std::uint32_t raw[3];
        for (unsigned j = 0; j < 3; ++j) {
            const auto child = find(array[j], 0x800000 + i);
            if (child == 0) {
                // Keys are dense: the only writer appends all three values,
                // then wraps and overwrites once it reaches twelve.
                if (j == 0) return true;
                return false;
            }
            const auto cell = 0x01EFE180 + 16u * (child + 0xC800u * (array[j] & 1u));
            if (*reinterpret_cast<const unsigned char*>(cell + 6u) != (j == 0 ? kTypeString : kTypeInt)) return false;
            raw[j] = *reinterpret_cast<const std::uint32_t*>(cell);
        }
        const char* key = text(raw[0]);
        if (!key) return false;
        ring.push_back({key, static_cast<int>(raw[1]), static_cast<int>(raw[2])});
    }
    return true;
}

void pick(const std::string& event) {
    std::string pool;
    if (!arg_text(2, &pool) || !arg_given(5) || arg_type(3) != kTypeInt ||
        arg_type(4) != kTypeInt || arg_type(5) != kTypeInt ||
        !rnglue::heads_differ().empty()) return;

    const bool relation = Scr_GetInt(3) != 0;
    const auto now = static_cast<std::uint32_t>(Scr_GetInt(4));
    const int win = Scr_GetInt(5);
    const bool mutant = arg_given(9) && arg_type(9) == kTypeInt && Scr_GetInt(9) == 1;
    if (mutant && !rnglue::armed()) return;

    std::vector<RingEntry> ring;
    if (win > 0 && !read_ring(ring)) return;
    const auto recent = [&](const std::string& key, int index) {
        const auto cutoff = static_cast<std::int32_t>(static_cast<std::uint32_t>(win) * 1000u);
        for (const RingEntry& entry : ring) {
            const auto elapsed = static_cast<std::int32_t>(now - static_cast<std::uint32_t>(entry.time));
            if (entry.key == key && entry.index == index && elapsed < cutoff) return true;
        }
        return false;
    };
    const auto answer = mutant
        ? banter::choose_line(g_table, pool, event, relation, draw, recent, 100)
        : banter::choose_line_deck(g_table, g_deck, pool, event, relation, draw, recent, 35);
    Scr_MakeArray();
    if (answer.index >= 0) {
        Scr_AddString(answer.key.c_str()); Scr_AddArray();
        Scr_AddInt(answer.index); Scr_AddArray();
        Scr_AddInt(answer.redraws); Scr_AddArray();
    }
}

std::string status() {
    return "keys " + std::to_string(g_table.order.size()) + " plain " + std::to_string(g_table.lines - g_table.slots) +
           " slots " + std::to_string(g_table.slots) + " rules " + std::to_string(g_table.rules.size()) + " source " + g_source;
}
}  // namespace chatglue

// F11's synchronous chat bridge borrows script objects only for the current
// command. Pending requests copy the entity, connection, lobby and round keys.
namespace chatwire {
constexpr std::uintptr_t kCells = 0x01efe180;
constexpr std::uintptr_t kObjects = 0x01e72180;
constexpr std::uint32_t kObject = 1;
// AllocObject (0x565530), Scr_GetEntityId (0x567d80), AllocArray (0x565550).
constexpr std::uint8_t kStructObject = 0x13;
constexpr std::uint8_t kEntityObject = 0x15;
constexpr std::uint8_t kArrayObject = 0x16;
constexpr std::uintptr_t kCanonicalTable = 0x01d6eb1c;
constexpr std::uint32_t kCanonicalSlots = 4095;

const auto find_variable = reinterpret_cast<std::uint32_t(__cdecl*)(std::uint32_t, std::uint32_t)>(0x005651f0);
const auto find_string = reinterpret_cast<std::uint32_t(__cdecl*)(const char*)>(0x00564560);
const auto read_string = reinterpret_cast<const char*(__cdecl*)(std::uint32_t)>(0x00564270);
const auto add_object = reinterpret_cast<void(__cdecl*)(std::uint32_t)>(0x0056ab60);

template <std::size_t N>
bool head(std::uintptr_t address, const unsigned char (&expected)[N]) {
    return std::memcmp(reinterpret_cast<const void*>(address), expected, N) == 0;
}

bool ready() {
    constexpr unsigned char variable_head[] = {0x8b, 0x4c, 0x24, 0x04, 0x8b, 0xc1, 0x6b, 0xc0, 0x65, 0x55, 0x56};
    constexpr unsigned char name_head[] = {0x8b, 0x54, 0x24, 0x04, 0x8b, 0xc2, 0x56, 0x8d, 0x70, 0x01};
    constexpr unsigned char string_head[] = {0x8b, 0x44, 0x24, 0x04, 0x85, 0xc0, 0x74, 0x0e, 0x8b, 0x0d};
    constexpr unsigned char canonical_head[] = {0x51, 0x53, 0x55, 0x56, 0x8b, 0x74, 0x24, 0x14, 0x8d, 0x44, 0x24, 0x0c};
    constexpr unsigned char push_head[] = {0x83, 0x3d, 0x98, 0x4a, 0x0b, 0x02, 0x00, 0x74, 0x05};
    // Verify the field record and the two instructions that locate the client.
    constexpr unsigned char entity_base[] = {
        0x69, 0xc0, 0x74, 0x02, 0x00, 0x00, 0x8b, 0xd1, 0x81, 0xe2,
        0x00, 0xe0, 0x00, 0x00, 0x05, 0x28, 0x6e, 0xa6, 0x01,
    };
    constexpr unsigned char client_pointer[] = {0x8b, 0x80, 0x58, 0x01, 0x00, 0x00};
    constexpr std::uint32_t pers_field[] = {0x06ce, 0x3334, 10, 0x00522060, 0};
    static const bool pers_layout = head(0x0052bd18, entity_base) &&
        head(0x0052bd86, client_pointer) &&
        std::memcmp(reinterpret_cast<const void*>(0x007fd2fc + 21 * 0x18), pers_field, sizeof pers_field) == 0;
    return pers_layout && head(0x005651f0, variable_head) && head(0x00564560, name_head) &&
           head(0x00564270, string_head) && head(0x005619a0, canonical_head) &&
           head(0x0056ab60, push_head);
}

vm_value operand(unsigned i) {
    if (i >= nparams()) return {};
    const auto* top = *reinterpret_cast<const vm_value* const*>(kVmTop);
    return top[-static_cast<int>(i)];
}

std::uint8_t object_kind(vm_value value) {
    if (value.type != kObject || value.raw == 0 || value.raw > 0xffff) return 0;
    return *reinterpret_cast<const std::uint8_t*>(kObjects + 8u * value.raw + 4u);
}

vm_value member(vm_value value, std::uint32_t key) {
    const auto kind = object_kind(value);
    if (!key || (kind != kStructObject && kind != kEntityObject && kind != kArrayObject)) return {};
    const auto child = find_variable(value.raw, key);
    if (!child || child >= 0xc800) return {};
    const auto* cell = reinterpret_cast<const unsigned char*>(kCells + 16u * (child + 0xc800u * (value.raw & 1u)));
    std::uint16_t owner = 0;
    std::memcpy(&owner, cell + 10, sizeof owner);
    if (owner != value.raw) return {};
    vm_value out{};
    std::memcpy(&out.raw, cell, sizeof out.raw);
    out.type = cell[6];
    return out;
}

// Dot fields carry a canonical name (Scr_LoadCanonicalName 0x56b040).
// String-keyed GSC arrays instead use the live SL string ID. Resolve the
// compiler's fixed names or look up an already interned custom name without
// inserting anything into the 4,095-slot canonical table.
std::uint32_t canonical_key(std::string_view name) {
    constexpr std::pair<std::string_view, std::uint32_t> stock[] = {
        {"owner", 0x07ca}, {"player", 0x0862}, {"gametype", 0x1d33}, {"nukeinfo", 0x35c3},
        {"nukeincoming", 0x3106}, {"players", 0x0a11}, {"teambased", 0x2b81},
        {"finalkillcam_winner", 0x31a6}, {"class", 0x2f80}, {"weapons", 0x37f4}, {"weapon", 0x0739},
    };
    for (const auto& [key, id] : stock) {
        if (name == key) return id;
    }
    const auto* table = *reinterpret_cast<const std::uint32_t* const*>(kCanonicalTable);
    if (!table) return 0;
    std::uint32_t hash = 0;
    for (char letter : name) hash = hash * 31u + static_cast<std::int8_t>(letter);
    const auto* text = reinterpret_cast<const char*>(table) + 0x3fff;
    std::uint32_t slot = hash % kCanonicalSlots + 1;
    for (std::uint32_t scanned = 0; scanned < kCanonicalSlots; ++scanned) {
        const auto offset = table[slot];
        if (offset == 0 || offset > 0xc000) return 0;
        if (name == text + offset) return slot + 0x826a;
        slot = slot % kCanonicalSlots + 1;
    }
    return 0;
}

vm_value field(vm_value value, const char* key) {
    const auto kind = object_kind(value);
    if (kind == kArrayObject) return member(value, find_string(key));
    if (kind == kStructObject || kind == kEntityObject) return member(value, canonical_key(key));
    return {};
}
vm_value index(vm_value value, unsigned i) { return member(value, 0x800000u + i); }

int integer(vm_value value, int fallback = 0) {
    return value.type == kTypeInt ? static_cast<int>(value.raw) : fallback;
}

float number(vm_value value, float fallback) {
    if (value.type == kTypeInt) {
        const volatile float rounded = static_cast<float>(integer(value));
        return rounded;
    }
    if (value.type != kTypeFloat) return fallback;
    float out;
    std::memcpy(&out, &value.raw, sizeof out);
    return out;
}

std::optional<std::string> string(vm_value value) {
    if (value.type != kTypeString || !value.raw) return {};
    const auto* text = read_string(value.raw);
    return text ? std::optional<std::string>(text) : std::nullopt;
}

std::optional<std::string> script_text(vm_value value) {
    if (value.type == kTypeInt) return std::to_string(integer(value));
    return string(value);
}

bool object_argument(vm_value value) {
    const auto kind = object_kind(value);
    return kind == kStructObject || kind == kEntityObject || kind == kArrayObject;
}

// Borrow the same object ID the built-in pers getter would push. A view comes
// from isplayer() on the same server-thread call. The ID is used only in
// decode_view, before the next GSC action can start.
vm_value client_pers(vm_value actor, int entity) {
    constexpr std::uint32_t parent_count = 0x9000;
    constexpr std::uint32_t entity_count = 2048;
    if (actor.type != kObject || !actor.raw || actor.raw >= parent_count ||
        static_cast<unsigned>(entity) >= entity_count) return {};
    const auto* parent = reinterpret_cast<const std::uint16_t*>(kObjects + 8u * actor.raw);
    if (parent[2] != kEntityObject || parent[1] != entity) return {};
    constexpr std::uintptr_t entities = 0x01a66e28;
    const auto client = *reinterpret_cast<const std::uintptr_t*>(entities + entity * 0x274u + 0x158u);
    if (!client) return {};
    const auto id = *reinterpret_cast<const std::uint16_t*>(client + 0x3334u);
    if (!id || id >= parent_count) return {};
    const vm_value pers{id, kObject};
    return object_kind(pers) == kArrayObject ? pers : vm_value{};
}

struct ScriptField {
    enum class Kind { integer, scalar, text, object, array };
    Kind kind = Kind::integer;
    int integer = 0;
    float scalar = 0;
    vm_value object{};
    std::string text;
    std::vector<ScriptField> array;

    explicit ScriptField(int value) : integer(value) {}
    explicit ScriptField(float value) : kind(Kind::scalar), scalar(value) {}
    explicit ScriptField(vm_value value) : kind(Kind::object), object(value) {}
    explicit ScriptField(std::string value) : kind(Kind::text), text(std::move(value)) {}
    explicit ScriptField(std::vector<ScriptField> value) : kind(Kind::array), array(std::move(value)) {}
};

void append(const ScriptField& field) {
    switch (field.kind) {
    case ScriptField::Kind::integer: Scr_AddInt(field.integer); break;
    case ScriptField::Kind::scalar:
        chatglue::add_float(field.scalar);
        return;
    case ScriptField::Kind::object: add_object(field.object.raw); break;
    case ScriptField::Kind::text: Scr_AddString(field.text.c_str()); break;
    case ScriptField::Kind::array:
        Scr_MakeArray();
        for (const auto& item : field.array) append(item);
        break;
    }
    Scr_AddArray();
}

void packet(std::vector<ScriptField> fields) {
    Scr_MakeArray();
    for (const auto& item : fields) append(item);
}

void answer() { packet({ScriptField(0)}); }
void answer(ScriptField field) { packet({ScriptField(0), std::move(field)}); }

using Fields = std::vector<ScriptField>;

enum class Event : int {
    turn = 1, continue_call, finish, capture, live, killed, human_say,
    bot_event, contact, weapon_fired, crate, death_cause, callout, defaults, boot,
    probe_enqueue, probe_turn, probe_status, probe_recent
};

enum class Action : int {
    actor_view = 1, stock_send, weapon_class, stock_winner, print_fields,
    contact_check, settings, console, actor_roster, nuke_key, hold_contact, contact_clock
};

enum class Capture : int { inspect = 0, bot_context = 1, subject = 2 };

struct Setting {
    const char* name;
    int initial;
    std::optional<float> scalar;
};

constexpr std::array settings{
    Setting{"bots_main_chat", 0, 1.0f},
    Setting{"bots_chat_debug", 0, {}},
    Setting{"bots_banter", 1, {}},
    Setting{"bots_banter_reply", 1, {}},
    Setting{"bots_banter_reply_chance", 95, {}},
    Setting{"bots_banter_cooldown", 6, {}},
    Setting{"bots_banter_crossfire", 1, {}},
    Setting{"bots_banter_crossfire_chance", 18, {}},
    Setting{"bots_banter_global_cooldown", 2, {}},
    Setting{"bots_banter_chance_scale", 0, 0.75f},
    Setting{"bots_banter_debug", 0, {}},
    Setting{"bots_banter_relation", 1, {}},
    Setting{"bots_banter_squad_team", 1, {}},
    Setting{"bots_banter_norepeat", 120, {}},
};

void defaults() {
    Fields keys;
    for (const auto& setting : settings) {
        const auto initial = setting.scalar ? ScriptField(*setting.scalar) : ScriptField(setting.initial);
        keys.emplace_back(Fields{ScriptField(std::string(setting.name)), initial,
                                 ScriptField(static_cast<int>(setting.scalar.has_value()))});
    }
    packet(std::move(keys));
}

struct Settings {
    chat_queue::VoiceSettings voice;
    int chat_debug;
    bool banter_debug;
    bool reply;
    int reply_chance;
    bool crossfire;
    int crossfire_chance;
    bool squad_team;
};

Settings decode_settings(vm_value row) {
    const auto int_at = [row](unsigned slot) { return integer(index(row, slot), settings[slot].initial); };
    const auto float_at = [row](unsigned slot) { return number(index(row, slot), *settings[slot].scalar); };
    return {{int_at(2) != 0, chatglue::g_ok, int_at(11) != 0, int_at(5), int_at(8),
             int_at(13), float_at(9), float_at(0)},
            int_at(1), int_at(10) != 0, int_at(3) != 0, int_at(4),
            int_at(6) != 0, int_at(7), int_at(12) != 0};
}

int team_id_from_str(const std::string& team) noexcept {
    if (team == "axis") return 1;
    if (team == "allies") return 2;
    return 0;
}

// Per-team Lobby Chemistry Rev 2 banter cadence scaling (Siege Blitz 1.15x vs Fortress 0.80x).
// Strictly OFF when bots_banter==0 or bots_main_chat<=0; neutral 1.0x when bots_brain_chem_v2==0.
chat_queue::VoiceSettings scaled_voice_for_team(const chat_queue::VoiceSettings& base, const std::string& team) {
    chat_queue::VoiceSettings v = base;
    if (!v.enabled || v.volume <= 0.0f) return v;
    const float raw = trace_brain_banter_scale(team_id_from_str(team));
    if (raw <= 0.0f) {
        v.enabled = false;
        return v;
    }
    const float s = (raw < 0.5f) ? 0.5f : ((raw > 1.8f) ? 1.8f : raw);
    v.chance_scale *= s;
    if (v.personal_seconds > 0) {
        v.personal_seconds = static_cast<int>(static_cast<float>(v.personal_seconds) / s + 0.5f);
        if (v.personal_seconds < 1) v.personal_seconds = 1;
    }
    if (v.global_seconds > 0) {
        v.global_seconds = static_cast<int>(static_cast<float>(v.global_seconds) / s + 0.5f);
        if (v.global_seconds < 1) v.global_seconds = 1;
    }
    return v;
}

int scaled_crossfire_chance_for_team(const Settings& config, const std::string& team) {
    if (!config.voice.enabled || config.voice.volume <= 0.0f) return 0;
    const float raw = trace_brain_banter_scale(team_id_from_str(team));
    if (raw <= 0.0f) return 0;
    const float s = (raw < 0.5f) ? 0.5f : ((raw > 1.8f) ? 1.8f : raw);
    int c = static_cast<int>(static_cast<float>(config.crossfire_chance) * s + 0.5f);
    if (c < 0) c = 0;
    if (c > 100) c = 100;
    return c;
}

int level_time() { return *reinterpret_cast<const int*>(0x01c6d980); }

struct ActorView {
    vm_value actor{};
    vm_value connection{};
    std::optional<std::string> team;
    chat_queue::Participant current{-1, -1, -1, "none"};
    bool bot = false;
    bool connected = false;
    bool classes = false;
    bool has_pers = false;
    bool alive = false;
    bool streamer = false;
    bool has_personality = false;
    std::string name;
    bool named = false;
    chat_queue::SpeakerVoice speaker;
    vm_value nemesis{};
    vm_value life{};
    std::optional<std::string> pers_team;
    int pers_score = -1;
    bool kit_snapshot = false;
    int kit_held = -1;
    unsigned kit_weapon_mask = 0;
    vm_value suppression{};
    std::optional<int> contact_due;
};

ActorView decode_view(vm_value row) {
    ActorView view;
    view.actor = index(row, 12);
    view.connection = index(row, 3);
    const auto owner = field(view.connection, "owner");
    const auto lobby = index(row, 13);
    view.team = string(index(row, 2));
    view.current.entity = integer(index(row, 0), -1);
    view.current.connection = integer(field(view.connection, "serial"), -1);
    if (object_argument(owner) && object_argument(lobby) && owner.raw == lobby.raw) {
        view.current.lobby = static_cast<int>(lobby.raw);
    }
    if (view.team) view.current.team = *view.team;
    view.bot = integer(index(row, 4)) != 0;
    view.connected = view.current.entity >= 0 && view.current.connection >= 0 &&
                     view.current.lobby >= 0 && integer(field(view.connection, "gone"), 1) == 0 &&
                     object_argument(view.actor);
    const auto name = string(index(row, 1));
    view.named = name.has_value();
    view.name = name.value_or("undef");
    const auto personality = index(row, 5);
    if (personality.type == kTypeString) {
        const auto pid = string(personality);
        std::string pool = "generic";
        float talk = 1.0f;
        if (pid && !pid->empty() && dbglue::persona_voice(*pid, &pool, &talk)) {
            view.has_personality = true;
            view.speaker.pool = pool;
            view.speaker.talk = talk;
            view.streamer = (*pid == "streamer");
        } else {
            view.has_personality = false;
            view.speaker.pool = "generic";
            view.speaker.talk = 1.0f;
            view.streamer = false;
        }
    } else {
        view.has_personality = object_argument(personality);
        view.speaker.pool = string(field(personality, "pool")).value_or("generic");
        view.speaker.talk = number(field(personality, "talk"), 1.0f);
        view.streamer = string(field(personality, "id")) == "streamer";
    }
    view.classes = integer(index(row, 6)) != 0;
    const auto mood = string(index(row, 7));
    view.speaker.animated = mood == "hot" || mood == "tilted";
    view.speaker.unc = integer(index(row, 8)) != 0;
    const auto pers = client_pers(view.actor, view.current.entity);
    const auto bots = field(pers, "bots");
    view.has_pers = object_argument(bots);
    view.pers_team = string(field(pers, "team"));
    view.pers_score = integer(field(pers, "score"), -1);
    if (dbglue::kit_receipt_enabled() && view.bot && view.connected && view.classes) {
        const auto s4tok = integer(field(pers, "s4_tok"), 0);
        if (s4tok > 0 && s4glue_kit_receipt(static_cast<std::uint32_t>(s4tok), &view.kit_snapshot, &view.kit_weapon_mask)) {
            if (view.kit_snapshot) view.kit_held = integer(field(bots, "kit_held"), -1);
        } else {
            view.kit_snapshot = object_kind(field(bots, "kit_snap")) == kArrayObject;
            if (view.kit_snapshot) {
                view.kit_held = integer(field(bots, "kit_held"), -1);
                const auto classes = field(bots, "kit_class");
                for (unsigned slot = 0; slot < 13; ++slot) {
                    const auto weapon = field(index(field(index(classes, slot), "weapons"), 0), "weapon");
                    if (string(weapon)) view.kit_weapon_mask |= 1u << slot;
                }
            }
        }
    }
    view.nemesis = index(row, 9);
    view.alive = integer(index(row, 10)) != 0;
    view.life = index(row, 11);
    const auto clock = index(row, 14);
    if (clock.type == kTypeInt) view.speaker.personal_clock = integer(clock);
    view.suppression = index(row, 15);
    const auto contact_due = index(row, 16);
    if (contact_due.type == kTypeInt) view.contact_due = integer(contact_due);
    return view;
}

std::optional<chat_queue::Actor> decode_context(vm_value context, int epoch, bool reference = false) {
    if (integer(index(context, 1), -1) != epoch) return {};
    const auto team = string(index(context, 5));
    if (!team) return {};
    const auto lobby = index(context, 4);
    const auto owner = reference && object_argument(lobby) ? static_cast<int>(lobby.raw) : integer(lobby, -1);
    return chat_queue::Actor{{integer(index(context, 2), -1), integer(index(context, 3), -1), owner, *team},
                             static_cast<std::uint64_t>(epoch)};
}

using ActorViews = std::vector<ActorView>;

auto current_roster(const ActorViews& views) {
    return [&views](int entity) -> std::optional<chat_queue::Current> {
        for (const auto& view : views) {
            const auto& who = view.current;
            if (entity == who.entity && view.connected) {
                return chat_queue::Current{who.connection, who.lobby, who.team, false, view.bot};
            }
        }
        return {};
    };
}

const ActorView* find_actor(const ActorViews& views, int entity) {
    for (const auto& view : views) {
        if (view.current.entity == entity) return &view;
    }
    return nullptr;
}

std::string keyed(std::string name, std::string_view value) {
    name.append(value);
    return name;
}

std::string keyed(std::string name, int value) {
    name += std::to_string(value);
    return name;
}

bool same_object(vm_value earlier, vm_value later) {
    return earlier.type == kObject && later.type == kObject && earlier.raw == later.raw;
}

bool has_voice_pool(const ActorView& speaker, const std::string& event) {
    return (speaker.speaker.unc && chatglue::has_pool("unc_" + event)) ||
           (speaker.speaker.pool != "generic" && chatglue::has_pool(speaker.speaker.pool + "_" + event)) ||
           chatglue::has_pool("generic_" + event);
}

banter::EventChoice chatter(const std::string& kind, const std::string& detail = {}, bool preferred = false) {
    return banter::chatter_offer(kind, detail, preferred, chatglue::has_pool, chatglue::draw, chatglue::draw_float);
}

chat_queue::SubjectDetails describe(const ActorView& actor, const ActorView& subject, bool team_mode) {
    const char* relation = "foe";
    if (same_object(actor.actor, subject.actor)) relation = "self";
    else if (team_mode && actor.current.team == subject.current.team) relation = "mate";
    return {subject.name, relation, !subject.bot};
}

using Receipt = std::function<void(vm_value)>;

struct Query {
    Receipt returned;
    int time;
    unsigned action;
    bool has_suppression_receipt;
};

// Only the uncut, RNG-armed lab scripts issue the witness commands. The
// actual turn, picker, stock effect and receipt are the production path.
struct ProbeReceipt {
    std::string event;
    std::string text;
    int due;
    int time;
    int index;
    int redraws;
    int roll;
    bool offered;
    bool sent;
    bool team;
};

// Start-line diagnostic receipt: emits one DLL-log line at a start line's bind,
// at its final disposition, and at its vote, so every startup chat request can be traced. OFF unless the dvar
// bots_banter_start_debug is set. Logging only: no control flow below depends on it.
namespace startrcpt {
inline bool on() {
    const char* v = Dvar_GetString("bots_banter_start_debug", "0");
    return v && v[0] && !(v[0] == '0' && v[1] == 0);
}
inline bool is_start(const std::string& event) { return event == "start" || event.rfind("start_", 0) == 0; }
inline const char* outcome_name(chat_queue::Outcome o) {
    switch (o) {
    case chat_queue::Outcome::stale: return "stale";
    case chat_queue::Outcome::closing: return "closing";
    case chat_queue::Outcome::queued: return "queued";
    case chat_queue::Outcome::due: return "due";
    default: return "other";
    }
}
}  // namespace startrcpt

struct Session {
    int epoch = 0;
    int next_token = 0;
    std::map<int, Query> queries;
    chat_queue::Pending queue;
    chat_queue::ServiceTurn turn;
    chat_queue::VoiceState voice;
    chat_queue::BindState binding;
    int diagnostic_due = 0;
    bool bind_printed = false;
    bool drain_printed = false;
    bool service_printed = false;
    bool probing = false;
    bool shadow_reference = false;
    bool shadow_drop_death = false;
    bool count_actions = false;
    int action_report_due = 0;
    std::array<unsigned, 12> action_counts{};
    unsigned suppression_receipts = 0;
    std::optional<ProbeReceipt> probe_receipt;
    std::array<bool, 9> kit_index_printed{};
    std::map<int, std::string> kit_printed_classes;

    void reset() {
        epoch = epoch == INT_MAX ? 1 : epoch + 1;
        queries.clear();
        queue.reset(static_cast<std::uint64_t>(epoch));
        queue.set_end_limit(3);
        turn.begin(queue);
        voice = {};
        binding = {};
        diagnostic_due = chat_queue::after(level_time(), 45000);
        bind_printed = false;
        drain_printed = false;
        service_printed = false;
        probing = false;
        probe_receipt.reset();
        const char* watch_actions = Dvar_GetString("bots_banter_action_receipt", "0");
        count_actions = watch_actions && std::strcmp(watch_actions, "1") == 0;
        action_report_due = level_time();
        action_counts.fill(0);
        suppression_receipts = 0;
        kit_index_printed.fill(false);
        kit_printed_classes.clear();
        last_line = {};
        last_at_human.clear();
    }

    // The GSC caller keeps its operands and completed views rooted until
    // the last receipt. An abandoned call is dropped on a later frame.
    void expire_queries(int now) {
        for (auto entry = queries.begin(); entry != queries.end();) {
            if (entry->second.time != now) entry = queries.erase(entry);
            else ++entry;
        }
    }

    void issue(Action action, Fields arguments, Receipt returned, bool countable = true) {
        const int now = level_time();
        expire_queries(now);
        if (next_token == INT_MAX) next_token = 0;
        const int token = ++next_token;
        const bool suppression = action == Action::contact_clock && arguments.size() == 3;
        queries.emplace(token, Query{std::move(returned), now,
                                     countable ? static_cast<unsigned>(action) : 0, suppression});
        Fields response{ScriptField(static_cast<int>(action)), ScriptField(token)};
        response.insert(response.end(), std::make_move_iterator(arguments.begin()),
                        std::make_move_iterator(arguments.end()));
        packet(std::move(response));
    }

    void continued(int token, vm_value value) {
        const auto it = queries.find(token);
        if (it == queries.end() || it->second.time != level_time()) {
            answer();
            return;
        }
        const auto action = it->second.action;
        if (count_actions && action > 0 && action <= action_counts.size() && action_counts[action - 1] < UINT_MAX)
            ++action_counts[action - 1];
        if (count_actions && it->second.has_suppression_receipt && suppression_receipts < UINT_MAX)
            ++suppression_receipts;
        auto returned = std::move(it->second.returned);
        queries.erase(it);
        returned(value);
    }

    void actor_view(vm_value actor, Capture capture, std::function<void(ActorView)> returned) {
        if (!object_argument(actor)) {
            returned({});
            return;
        }
        issue(Action::actor_view, {ScriptField(actor), ScriptField(static_cast<int>(capture))},
              [returned = std::move(returned)](vm_value row) { returned(decode_view(row)); });
    }

    void capture(vm_value actor) {
        actor_view(actor, Capture::bot_context, [this](ActorView view) {
            if (!view.bot || !view.connected) {
                answer();
                return;
            }
            const auto& who = view.current;
            answer(ScriptField(Fields{ScriptField(view.actor), ScriptField(epoch),
                  ScriptField(who.entity), ScriptField(who.connection), ScriptField(who.lobby), ScriptField(who.team)}));
        });
    }

    void live(vm_value context) {
        const auto actor = decode_context(context, epoch);
        if (!actor) {
            answer(ScriptField(0));
            return;
        }
        actor_view(index(context, 0), Capture::inspect, [captured = actor->participant](ActorView view) {
            const auto& current = view.current;
            const bool live = view.bot && view.connected && captured.entity == current.entity &&
                              captured.connection == current.connection && captured.lobby == current.lobby &&
                              captured.team == current.team;
            answer(ScriptField(static_cast<int>(live)));
        });
    }
    void with_settings(std::function<void(Settings)> returned) {
        issue(Action::settings, {}, [returned = std::move(returned)](vm_value values) {
            returned(decode_settings(values));
        });
    }

    void roster(vm_value players, Capture capture, std::function<void(ActorViews)> returned) {
        if (object_kind(players) != kArrayObject) return returned({});
        issue(Action::actor_roster, {ScriptField(players), ScriptField(static_cast<int>(capture))},
              [returned = std::move(returned)](vm_value rows) {
            ActorViews views;
            const auto count = integer(index(rows, 0));
            if (count > 0 && count <= 1024) {
                views.reserve(static_cast<unsigned>(count));
                for (int i = 1; i <= count; ++i) {
                    auto view = decode_view(index(rows, static_cast<unsigned>(i)));
                    if (view.current.entity >= 0) views.push_back(std::move(view));
                }
            }
            returned(std::move(views));
        });
    }

    void console(std::string line, Receipt returned, bool countable = true) {
        issue(Action::console, {ScriptField(std::move(line))}, std::move(returned), countable);
    }

    void print_all(std::vector<std::string> lines, Receipt returned, std::size_t next = 0, bool countable = true) {
        if (next == lines.size()) return returned({});
        auto line = std::move(lines[next]);
        console(std::move(line), [this, lines = std::move(lines), next, returned, countable](vm_value) mutable {
            print_all(std::move(lines), returned, next + 1, countable);
        }, countable);
    }

    // Count completed callback receipts. The observer's own console packets
    // are excluded, so action 8 measures the ordinary service's use of it.
    void action_observation(Receipt returned) {
        const int now = level_time();
        if (!count_actions || now < action_report_due) return returned({});
        action_report_due = chat_queue::after(now, 5000);
        std::vector<std::string> lines;
        for (unsigned i = 0; i < action_counts.size(); ++i) {
            lines.push_back("Bot Warfare actionnative: a " + std::to_string(i + 1) +
                            " count " + std::to_string(action_counts[i]) + "|");
        }
        lines.push_back("Bot Warfare actionnative: suppression receipt count " +
                        std::to_string(suppression_receipts) + "|");
        print_all(std::move(lines), std::move(returned), 0, false);
    }

    void boot(vm_value script_level, vm_value game) {
        with_settings([this, script_level, game](Settings config) {
            std::vector<std::string> lines;
            std::string source = chatglue::g_source;
            if (source == "his") source = "storage/iw5/botchat.txt (your own lines)";
            if (source == "default") source = "plugins/botnav/botchat.default.txt (the shipped lines)";
            if (source == "embedded") source = "the shipped copy built into botnav.dll";
            lines.push_back("Bot Warfare chat lines: " + source);
            if (!chatglue::g_warning.empty()) {
                lines.push_back("Bot Warfare WARNING: chat lines from " + chatglue::g_source + ": " + chatglue::g_warning);
            }
            if (chatglue::g_source == "embedded") {
                lines.emplace_back("Bot Warfare WARNING: chat lines: no chat file is present, so the bots use the shipped lines built into botnav.dll; your own lines go in storage/iw5/botchat.txt, which is read first");
            }
            if (chatglue::g_ok && config.chat_debug) lines.emplace_back("Bot Warfare chat native: ready 1");
            if (config.chat_debug) {
                lines.push_back("Bot Warfare chatpool: " + chatglue::status());
                const auto rounds = field(game, "roundsWon");
                const auto scores = field(game, "teamScores");
                lines.push_back("Bot Warfare roundstart: gametype " + string(field(script_level, "gametype")).value_or("undef") +
                                keyed(" rwa ", integer(field(rounds, "allies"), -1)) +
                                keyed(" rwx ", integer(field(rounds, "axis"), -1)) +
                                keyed(" allies ", integer(field(scores, "allies"), -1)) +
                                keyed(" axis ", integer(field(scores, "axis"), -1)));
            }
            print_all(std::move(lines), [](vm_value) { answer(); });
        });
    }

    // Context and participants are copied. Only packet arguments from the
    // current GSC call carry VM objects to a stock method.
    bool submit(const ActorView& actor, const ActorView* subject, const ActorView* second,
                banter::EventChoice offer, std::optional<std::string> fill, bool team_mode,
                bool quiet = false, std::optional<std::string> end_team = {}, bool human_reply = false,
                bool allow_ending = false) {
        if (!actor.connected || !actor.bot || offer.event.empty()) return false;
        auto scoped = [&actor, subject, second](int entity) -> std::optional<chat_queue::Current> {
            for (const auto* view : {&actor, subject, second}) {
                if (!view || view->current.entity != entity) continue;
                const auto& who = view->current;
                return chat_queue::Current{who.connection, who.lobby, who.team, !view->connected, view->bot};
            }
            return {};
        };
        chat_queue::Request request{{actor.current, queue.round()}, {}, {}, std::move(offer.event), std::move(fill),
                                    end_team, chat_queue::due_time(level_time(), offer.delay), offer.chance,
                                    offer.team == 1, quiet, end_team.has_value() || human_reply || allow_ending,
                                    {}, 0, human_reply};
        if (subject) {
            request.subject = subject->current;
            request.details = describe(actor, *subject, team_mode);
        }
        if (second) request.second_subject = second->current;
        return queue.submit(std::move(request), scoped);
    }

    void death_cause(vm_value mod_arg, vm_value weapon_arg, std::function<void(std::string)> returned) {
        const auto mod = string(mod_arg);
        const auto weapon = string(weapon_arg);
        const bool knife = weapon && weapon->find("knife") != std::string::npos;
        const std::string result = banter::death_cause(mod ? mod->c_str() : nullptr, weapon ? weapon->c_str() : nullptr, knife);
        if (result != "class") {
            returned(result);
            return;
        }
        issue(Action::weapon_class, {ScriptField(*weapon)}, [returned = std::move(returned)](vm_value value) {
            returned(banter::death_class(string(value).value_or("")));
        });
    }

    void scripted_death(vm_value mod, vm_value weapon) {
        death_cause(mod, weapon, [](std::string cause) {
            if (cause.empty()) answer();
            else answer(ScriptField(std::move(cause)));
        });
    }

    void killed(vm_value victim, vm_value attacker, vm_value mod, vm_value weapon, bool team_mode) {
        if (!object_argument(victim) || !object_argument(attacker) || same_object(victim, attacker)) return answer();
        actor_view(victim, Capture::inspect, [this, victim, attacker, mod, weapon, team_mode](ActorView inspected) {
            if (!object_argument(inspected.actor)) return answer();
            actor_view(attacker, Capture::bot_context, [this, inspected, victim, mod, weapon, team_mode](ActorView killer) {
                if (!object_argument(killer.actor)) return answer();
                auto death_offer = [this, killer, victim, mod, weapon, team_mode](vm_value) {
                    actor_view(victim, Capture::bot_context, [this, killer, mod, weapon, team_mode](ActorView killed) {
                        if (!killed.connected || !killed.bot) return answer();
                        actor_view(killer.actor, Capture::subject, [this, killed, mod, weapon, team_mode](ActorView subject) {
                            if (!object_argument(subject.actor) || !subject.named) return answer();
                            death_cause(mod, weapon, [this, killed, subject, team_mode](const std::string& cause) {
                                const bool named = !cause.empty() && has_voice_pool(killed, "death_" + cause);
                                auto offer = chatter("death", cause, named);
                                if (!shadow_drop_death)
                                    submit(killed, &subject, nullptr, std::move(offer), subject.name, team_mode);
                                answer();
                            });
                        });
                    });
                };
                if (killer.connected && killer.bot && (!team_mode || killer.team != inspected.team)) {
                    actor_view(victim, Capture::subject, [this, killer, victim, team_mode, death_offer](ActorView subject) {
                        if (object_argument(subject.actor) && subject.named) {
                            const bool revenge = same_object(killer.nemesis, victim);
                            submit(killer, &subject, nullptr, chatter("kill", "", revenge), subject.name, team_mode);
                        }
                        death_offer({});
                    });
                } else death_offer({});
            });
        });
    }

    void crates(vm_value owner, vm_value taker, bool team_mode) {
        if (!object_argument(owner) || !object_argument(taker) || same_object(owner, taker)) return answer();
        auto capture = [this, owner, taker, team_mode](vm_value) {
            actor_view(taker, Capture::bot_context, [this, owner, team_mode](ActorView actor) {
                if (!actor.connected || !actor.bot) return answer();
                actor_view(owner, Capture::subject, [this, actor, team_mode](ActorView subject) {
                    if (object_argument(subject.actor) && subject.named) {
                        submit(actor, &subject, nullptr, chatter("crate", "", true), subject.name, team_mode);
                    }
                    answer();
                });
            });
        };
        actor_view(owner, Capture::bot_context, [this, taker, team_mode, capture](ActorView actor) {
            if (!actor.connected || !actor.bot) return capture({});
            actor_view(taker, Capture::subject, [this, actor, team_mode, capture](ActorView subject) {
                if (object_argument(subject.actor) && subject.named) {
                    submit(actor, &subject, nullptr, chatter("crate"), subject.name, team_mode);
                }
                capture({});
            });
        });
    }

    void script_event(vm_value actor_arg, std::string message, vm_value phase_arg, vm_value detail_arg,
                      vm_value second_arg, bool team_mode) {
        actor_view(actor_arg, Capture::bot_context,
            [this, message = std::move(message), phase_arg, detail_arg, second_arg, team_mode](ActorView actor) {
                if (!actor.connected || !actor.bot || queue.closing() || phase_arg.type == 0) return answer();
                const auto phase = string(phase_arg).value_or("");
                const bool need_subject = (message == "grudge" && phase == "start") || message == "squad" ||
                                         message == "hunt" || message == "rivalry" || message == "escalate" ||
                                         (message == "counter" && phase == "player") || message == "sky_down";
                const bool has_second = message == "rivalry" && phase != "start";
                auto choose = [this, actor, message, phase, detail_arg, second_arg, team_mode]
                              (ActorView subject, ActorView second, bool squad_team) {
                    using namespace banter::event_flag;
                    unsigned flags = detail_arg.type ? has_detail : 0;
                    const bool named = object_argument(subject.actor) && subject.named;
                    const bool named_second = object_argument(second.actor) && second.named;
                    if (named) flags |= has_subject;
                    if (named_second) flags |= has_second_subject;
                    if (squad_team) flags |= banter::event_flag::squad_team;
                    if (integer(second_arg)) flags |= join_bot;
                    std::string detail;
                    std::optional<std::string> fill;
                    if (message == "killstreak" && phase == "call") detail = script_text(detail_arg).value_or("");
                    if (message == "clutch" || message == "envy") fill = script_text(detail_arg);
                    auto offer = banter::event_choice(message, phase, detail, flags, chatglue::has_pool, chatglue::draw_float);
                    if (offer.fill == banter::EventFill::subject) fill = subject.name;
                    else if (offer.fill == banter::EventFill::joined) fill = subject.name + " and " + second.name;
                    submit(actor, named ? &subject : nullptr, named_second ? &second : nullptr,
                           std::move(offer), std::move(fill), team_mode);
                    answer();
                };
                auto chosen = [this, message, choose](ActorView subject, ActorView second) {
                    if (message != "squad") return choose(std::move(subject), std::move(second), false);
                    with_settings([choose, subject = std::move(subject), second = std::move(second)](Settings settings) {
                        choose(subject, second, settings.squad_team);
                    });
                };
                if (!need_subject) return chosen({}, {});
                actor_view(detail_arg, Capture::subject, [this, has_second, second_arg, chosen](ActorView subject) {
                    if (!has_second) return chosen(std::move(subject), {});
                    actor_view(second_arg, Capture::subject, [subject = std::move(subject), chosen](ActorView second) {
                        chosen(subject, std::move(second));
                    });
                });
            });
    }

    void reply_choice(std::string message, vm_value player, ActorViews candidates,
                      unsigned first, unsigned tried, bool team_mode, Settings config, bool addressed = false) {
        if (tried >= candidates.size()) return answer();
        const auto speaker = candidates[(first + tried) % candidates.size()];
        actor_view(player, Capture::subject,
            [this, player, message = std::move(message), candidates = std::move(candidates), first, tried,
             speaker, team_mode, config, addressed](ActorView subject) mutable {
                if (object_argument(subject.actor) && subject.named) {
                    const bool mate = config.voice.relation && describe(speaker, subject, team_mode).relation == "mate";
                    const auto* name = speaker.named ? &speaker.name : nullptr;
                    const std::string pool = speaker.has_personality ? speaker.speaker.pool : std::string{};
                    // The bot the human named or answered (banter::reply_target) answers even when no rule
                    // matches, and after its own cooldown has run out.
                    const bool first_addressed = addressed && tried == 0;
                    auto offer = banter::reply_offer(chatglue::g_table, message, name, pool, mate,
                                                     chatglue::draw, chatglue::draw_float, false,
                                                     first_addressed ? 100 : 75);
                    if (!offer.event.empty()) {
                        const auto* clock = speaker.speaker.personal_clock ? &*speaker.speaker.personal_clock : nullptr;
                        const auto sv = scaled_voice_for_team(config.voice, speaker.current.team);
                        offer.delay = banter::reply_wait(offer.delay, level_time(), clock, sv.personal_seconds);
                        submit(speaker, &subject, nullptr, std::move(offer), subject.name, team_mode, false, {}, true);
                        return answer();
                    }
                }
                reply_choice(std::move(message), player, std::move(candidates), first, tried + 1, team_mode, config);
            });
    }

    // The last chat lines the bots sent (banter::reply_target): any line, and per human the last line about them.
    banter::SaidLine last_line;
    std::map<int, banter::SaidLine> last_at_human;

    void note_line(const ActorView& actor, const chat_queue::Request& request) {
        const banter::SaidLine line{actor.current.entity, actor.current.connection, level_time(), true};
        last_line = line;
        if (request.subject && request.details && request.details->human) last_at_human[request.subject->entity] = line;
    }

    void human_say(vm_value message_arg, vm_value player, vm_value script_level, bool team_mode) {
        auto message = string(message_arg);
        if (!message || !object_argument(player)) return answer();
        with_settings([this, message = std::move(*message), player, script_level, team_mode](Settings config) {
            if (!config.voice.enabled || !config.reply) return answer();
            actor_view(player, Capture::inspect, [this, message, player, script_level, team_mode, config](ActorView human) {
                if (!object_argument(human.actor) || human.bot) return answer();
                // The reply roll is drawn first, as before; a bot the human named or answered skips it.
                const bool admitted = banter::group_admit(config.reply_chance, chatglue::draw);
                const int human_entity = human.current.entity;
                roster(field(script_level, "players"), Capture::bot_context,
                    [this, message, player, team_mode, config, admitted, human_entity](ActorViews candidates) {
                        std::erase_if(candidates, [](const ActorView& view) {
                            return !view.connected || !view.bot || !view.has_pers || !view.classes ||
                                   (view.has_personality && view.speaker.talk <= 0.0f);
                        });
                        if (candidates.empty()) return answer();
                        std::vector<banter::ReplyCandidate> names;
                        names.reserve(candidates.size());
                        for (const auto& view : candidates)
                            names.push_back({view.named ? view.name : std::string{}, view.current.entity, view.current.connection});
                        const auto at = last_at_human.find(human_entity);
                        const auto target = banter::reply_target(message, names,
                            at == last_at_human.end() ? banter::SaidLine{} : at->second, last_line, level_time());
                        if (!target.addressed && !admitted) return answer();
                        const auto first = target.index >= 0
                            ? target.index : banter::group_first(static_cast<int>(candidates.size()), chatglue::draw);
                        if (first < 0) return answer();
                        reply_choice(chatglue::bc::lower(message), player, std::move(candidates),
                                     static_cast<unsigned>(first), 0, team_mode, config, target.addressed);
                    });
            });
        });
    }

    void crossfire(ActorView speaker, std::string source_event, vm_value script_level, bool team_mode,
                   Settings config, Receipt returned) {
        if (!config.crossfire ||
            !banter::group_admit(scaled_crossfire_chance_for_team(config, speaker.current.team), chatglue::draw)) {
            return returned({});
        }
        roster(field(script_level, "players"), Capture::inspect,
               [this, speaker, source_event = std::move(source_event), team_mode, config, returned](ActorViews views) {
            std::erase_if(views, [speaker](const ActorView& view) {
                return !view.bot || !view.has_pers || same_object(view.actor, speaker.actor);
            });
            bound_roster(std::move(views), 0,
                         [this, speaker, source_event, team_mode, config, returned](ActorViews candidates) {
                std::erase_if(candidates, [](const ActorView& view) { return !view.connected || !view.bot; });
                const auto chosen = banter::group_first(static_cast<int>(candidates.size()), chatglue::draw);
                if (chosen < 0) return returned({});
                actor_view(speaker.actor, Capture::subject,
                    [this, speaker, source_event, actor = candidates[chosen], team_mode, config, returned](ActorView subject) {
                        if (!subject.named || !object_argument(subject.actor)) return returned({});
                        const bool mate = config.voice.relation && describe(actor, subject, team_mode).relation == "mate";
                        auto offer = chatter("crossfire", "", mate);
                        const char* topic = banter::crossfire_topic(source_event);
                        if (topic[0] != '\0' && has_voice_pool(actor, topic) && banter::group_admit(70, chatglue::draw)) {
                            offer.event = topic;
                        }
                        submit(actor, &subject, nullptr, std::move(offer), subject.name, team_mode, true,
                               {}, false, queue.closing());
                        if (config.banter_debug) {
                            console("Bot Warfare banterx: " + speaker.name + " said 1 replier " + actor.name, returned);
                        } else returned({});
                    });
            });
        });
    }

    void bound_roster(ActorViews candidates, std::size_t next, std::function<void(ActorViews)> returned) {
        if (next >= candidates.size()) return returned(std::move(candidates));
        const auto actor = candidates[next].actor;
        actor_view(actor, Capture::bot_context,
            [this, candidates = std::move(candidates), next, returned](ActorView captured) mutable {
                candidates[next] = std::move(captured);
                bound_roster(std::move(candidates), next + 1, returned);
            });
    }

    void ending_offer(ActorViews views, std::size_t next, std::string winner, vm_value game,
                      bool team_mode, Settings config) {
        while (next < views.size() && !views[next].bot) ++next;
        if (next == views.size()) return answer();
        const auto selected = views[next].actor;
        actor_view(selected, Capture::bot_context,
            [this, views = std::move(views), next, winner = std::move(winner), game, team_mode, config]
            (ActorView actor) mutable {
                if (!actor.connected || !actor.bot) {
                    return ending_offer(std::move(views), next + 1, std::move(winner), game, team_mode, config);
                }
                speak_ending(std::move(views), next, std::move(winner), game, team_mode, config, actor);
            });
    }

    void speak_ending(ActorViews views, std::size_t next, std::string winner, vm_value game,
                      bool team_mode, Settings config, const ActorView& actor) {
        auto event = std::string(banter::end_role(team_mode, winner.empty() ? nullptr : winner.c_str(), actor.current.team));
        const auto team = team_mode ? actor.current.team : "ffa";
        const auto finish_offer = [this, views, next, winner, game, team_mode, config, actor, team]
                                  (std::string label, ActorView subject) {
            const auto named = object_argument(subject.actor) && subject.named;
            auto offer = chatter("end");
            offer.event = label;
            // Spread endgame reactions across Victory banner, Final Killcam, and Scoreboard (1.5-15.5 s)
            // in live matches (shadow reference keeps chatter("end")'s raw 0-10 s draw).
            if (!shadow_reference) offer.delay = 1.5f + chatglue::draw_float(0.0f, 14.0f);
            const auto fill = named ? std::optional(subject.name) : std::nullopt;
            const bool queued = submit(actor, named ? &subject : nullptr, nullptr,
                                       std::move(offer), fill, team_mode, false, team);
            auto advance = [this, views, next, winner, game, team_mode, config](vm_value) {
                ending_offer(views, next + 1, winner, game, team_mode, config);
            };
            if (queued && config.chat_debug) {
                const auto scores = field(game, "teamScores");
                print_fields("endchat_offer", {actor.name, " team " + team, " winner " + winner,
                    keyed(" allies ", integer(field(scores, "allies"), -1)),
                    keyed(" axis ", integer(field(scores, "axis"), -1)), " ev " + label, " queued 1"}, std::move(advance));
            } else advance({});
        };
        if (event == "end_win" || event == "end_lose") {
            const auto suffix = event == "end_win" ? "_mvp" : "_blame";
            const ActorView* best = nullptr;
            int best_score = -1;
            for (const auto& view : views) {
                if (same_object(actor.actor, view.actor) || view.pers_team != winner) continue;
                const int score = view.pers_score;
                if (score > best_score) {
                    best = &view;
                    best_score = score;
                }
            }
            if (best && banter::group_admit(40, chatglue::draw) && has_voice_pool(actor, event + suffix)) {
                actor_view(best->actor, Capture::subject, [event, suffix, finish_offer](ActorView subject) {
                    const bool named = object_argument(subject.actor) && subject.named;
                    finish_offer(named ? event + suffix : event, std::move(subject));
                });
                return;
            }
            const auto scores = field(game, "teamScores");
            const int allies = integer(field(scores, "allies"), -1);
            const int axis = integer(field(scores, "axis"), -1);
            if (allies >= 0 && axis >= 0) {
                const int hi = allies > axis ? allies : axis;
                const int lo = allies < axis ? allies : axis;
                const int diff = hi - lo;
                if (hi >= 4 && (diff <= 3 || diff * 10 <= hi) &&
                    has_voice_pool(actor, event + "_close") && banter::group_admit(65, chatglue::draw)) {
                    event += "_close";
                } else if (((hi >= 6 && lo * 2 <= hi && diff >= 10) || (hi >= 4 && lo == 0)) &&
                           has_voice_pool(actor, event + "_stomp") && banter::group_admit(60, chatglue::draw)) {
                    event += "_stomp";
                }
            }
        }
        finish_offer(std::move(event), {});
    }

    void finish(vm_value notify, vm_value final_killcam, vm_value script_level, vm_value game, bool team_mode) {
        queue.close();
        const auto winner = string(notify).value_or("");
        const auto cam = string(final_killcam).value_or("");
        auto completed = [this, script_level, game, team_mode](std::string winner) {
            with_settings([this, script_level, game, team_mode, winner = std::move(winner)](Settings config) {
                roster(field(script_level, "players"), Capture::inspect, [this, winner, game, team_mode, config](ActorViews views) {
                    ending_offer(std::move(views), 0, winner, game, team_mode, config);
                });
            });
        };
        switch (banter::winner_source(winner, cam)) {
        case 1: completed(winner); break;
        case 2: completed(cam); break;
        default:
            issue(Action::stock_winner, {}, [completed](vm_value value) { completed(string(value).value_or("")); });
            break;
        }
    }

    static bool can_speak(const ActorView& actor, const chat_queue::Actor& captured) {
        const auto& a = actor.current;
        const auto& b = captured.participant;
        return actor.connected && actor.bot && a.entity == b.entity && a.connection == b.connection &&
               a.lobby == b.lobby && a.team == b.team;
    }

    void clock_contact(const ActorView& actor, vm_value receipt) {
        const int next = chat_queue::after(level_time(), 15000 + chatglue::draw(15000));
        Fields arguments{ScriptField(actor.actor), ScriptField(next)};
        if (object_kind(receipt) == kArrayObject) arguments.emplace_back(receipt);
        issue(Action::contact_clock, std::move(arguments), [](vm_value) { answer(); });
    }

    void contact(vm_value context, vm_value contact_arg) {
        const auto ctx = decode_context(context, epoch, shadow_reference);
        if (!ctx || object_kind(contact_arg) != kStructObject) return answer();
        actor_view(index(context, 0), Capture::inspect, [this, ctx = *ctx, context, contact_arg](ActorView actor) {
            if (!can_speak(actor, ctx)) return answer();
            issue(Action::contact_check, {ScriptField(actor.actor), ScriptField(0), ScriptField(contact_arg)},
                [this, actor, context, contact_arg](vm_value visible) {
                    if (!integer(visible)) return answer();
                    with_settings([this, actor, context, contact_arg](Settings config) {
                        if (!config.voice.enabled || (actor.contact_due && level_time() < *actor.contact_due) ||
                            !actor.has_personality || config.voice.volume <= 0.0f) return answer();
                        const volatile float talk = 8.0f * actor.speaker.talk;
                        const volatile float chance = talk * config.voice.volume;
                        const auto effect = banter::contact_effect(false, static_cast<int>(chance), chatglue::draw);
                        if (effect.action == 0) return answer();
                        if (effect.action == 1) {
                            std::string line_text = effect.line;
                            const bool use_unc = actor.speaker.unc && chatglue::has_pool("unc_contact_spot") &&
                                                 banter::group_admit(70, chatglue::draw);
                            const auto chosen = banter::choose_line_deck(
                                chatglue::g_table, chatglue::g_deck,
                                use_unc ? std::string("unc") : actor.speaker.pool, "contact_spot",
                                config.voice.relation, chatglue::draw, [](const std::string&, int) { return false; },
                                use_unc ? 15 : 35);
                            std::string rendered;
                            if (chosen.index >= 0 && chatglue::bc::line_render(chatglue::g_table, chosen.key,
                                                                               chosen.index, nullptr, rendered,
                                                                               chatglue::draw)) {
                                line_text = std::move(rendered);
                            }
                            stock_send(actor, line_text, true, false, [this, actor, config, line_text](vm_value receipt) {
                                if (!integer(receipt)) return answer();
                                after_stock_send(line_text, true, config, [this, actor](vm_value) {
                                    clock_contact(actor, {});
                                });
                            });
                            return;
                        }
                        const auto life = integer(actor.life);
                        if (life <= 0) return answer();
                        issue(Action::hold_contact, {ScriptField(actor.actor),
                              ScriptField(Fields{ScriptField(context), ScriptField(contact_arg), ScriptField(life)})},
                              [](vm_value) { answer(); });
                    });
                });
        });
    }

    void fired(vm_value actor_arg) {
        actor_view(actor_arg, Capture::inspect, [this](ActorView actor) {
            const auto receipt = actor.suppression;
            const auto context = index(receipt, 0);
            const auto ctx = decode_context(context, epoch, shadow_reference);
            const auto record = index(receipt, 1);
            const auto life = integer(index(receipt, 2));
            if (!ctx || !same_object(index(context, 0), actor.actor) || !can_speak(actor, *ctx) ||
                object_kind(record) != kStructObject || life <= 0) return answer();
            with_settings([this, actor, receipt, record, life](Settings config) {
                if (!config.voice.enabled) return answer();
                issue(Action::contact_check, {ScriptField(actor.actor), ScriptField(life), ScriptField(record)},
                    [this, actor, receipt, config](vm_value visible) {
                        if (!integer(visible) || (actor.contact_due && level_time() < *actor.contact_due)) return answer();
                        const auto effect = banter::contact_effect(true, 0, chatglue::draw);
                        std::string line_text = effect.line;
                        const bool use_unc = actor.speaker.unc && chatglue::has_pool("unc_contact_suppress") &&
                                             banter::group_admit(70, chatglue::draw);
                        const auto chosen = banter::choose_line_deck(
                            chatglue::g_table, chatglue::g_deck,
                            use_unc ? std::string("unc") : actor.speaker.pool, "contact_suppress",
                            config.voice.relation, chatglue::draw, [](const std::string&, int) { return false; },
                            use_unc ? 15 : 35);
                        std::string rendered;
                        if (chosen.index >= 0 && chatglue::bc::line_render(chatglue::g_table, chosen.key,
                                                                           chosen.index, nullptr, rendered,
                                                                           chatglue::draw)) {
                            line_text = std::move(rendered);
                        }
                        stock_send(actor, line_text, true, false, [this, actor, receipt, config, line_text](vm_value result) {
                            if (!integer(result)) return answer();
                            after_stock_send(line_text, true, config, [this, actor, receipt](vm_value) {
                                clock_contact(actor, receipt);
                            });
                        });
                    });
            });
        });
    }

    void callout(vm_value actor_arg, std::string event, std::optional<std::string> fill, std::string family) {
        actor_view(actor_arg, Capture::bot_context,
            [this, event = std::move(event), fill = std::move(fill), family = std::move(family)](ActorView actor) {
                const auto result = [](bool sent, std::string why) {
                    answer(ScriptField(Fields{ScriptField(static_cast<int>(sent)), ScriptField(std::move(why))}));
                };
                if (!actor.bot || !actor.connected) return result(false, "nostore");
                with_settings([this, actor, event, fill, family, result](Settings config) {
                    const auto now = level_time();
                    const auto tv = scaled_voice_for_team(config.voice, actor.current.team);
                    const auto line = voice.callout(chatglue::g_table, event, fill, actor.team, family, actor.speaker,
                                                    tv, now, chatglue::draw, &chatglue::g_deck,
                                                    chatglue::bc::fnv1a_seed(actor.name));
                    auto finalize = [this, actor, event, family, config, now, line, result](bool sent) {
                        if (line.offer) {
                            voice.callout_returned(line, actor.current.team, family, now, 5000 + chatglue::draw(10001));
                        }
                        if (!config.banter_debug) return result(sent, std::string(line.refusal));
                        const auto& why = line.refusal;
                        const int rep = line.choice.index >= 0 ? line.choice.redraws : -1;
                        print_fields("banter", {actor.name, " ev " + event, " quiet 0", keyed(" chance ", line.chance),
                            keyed(" talk ", static_cast<int>(line.talk * 100.0f)),
                            keyed(" mod ", static_cast<int>(config.voice.volume * 100.0f)), keyed(" roll ", line.roll),
                            keyed(" said ", sent), keyed(" stamped ", sent), " xfire 0 fix 1 chan team",
                            keyed(" idx ", line.choice.index), keyed(" rep ", rep), " family " + family, keyed(" why ", why)},
                            [result, sent, why](vm_value) { result(sent, std::string(why)); });
                    };
                    if (!line.offer) return finalize(false);
                    stock_send(actor, line.text, true, false, [this, config, line, finalize](vm_value receipt) {
                        if (integer(receipt)) after_stock_send(line.text, true, config, [finalize](vm_value) { finalize(true); });
                        else finalize(false);
                    });
                });
            });
    }

    void probe_enqueue(vm_value actor_arg, std::string event, std::string fill, int delay, int chance) {
        probing = true;
        probe_receipt.reset();
        actor_view(actor_arg, Capture::inspect, [this, event = std::move(event), fill = std::move(fill), delay, chance]
                   (ActorView actor) mutable {
            if (!actor.connected || !actor.bot || delay < 0 || delay > 9000) return answer();
            const auto now = level_time();
            const bool team = event == "@team";
            if (team) event = "kill";
            int due = chat_queue::after(now, delay);
            if (event == "@reply") {
                const auto* name = actor.named ? &actor.name : nullptr;
                const auto offer = banter::reply_offer(chatglue::g_table, "good game", name, actor.speaker.pool, false,
                                                        chatglue::draw, chatglue::draw_float);
                if (offer.event.empty()) return answer();
                event = offer.event;
                chance = offer.chance;
                due = chat_queue::due_time(now, offer.delay);
            }
            const auto lookup = [&actor](int entity) -> std::optional<chat_queue::Current> {
                const auto& who = actor.current;
                if (entity != who.entity) return {};
                return chat_queue::Current{who.connection, who.lobby, who.team, false, actor.bot};
            };
            const bool added = queue.submit({{actor.current, queue.round()}, {}, {}, event, fill, {}, due, chance,
                                             team, true, false, {}}, lookup);
            if (added) answer(ScriptField(Fields{ScriptField(event), ScriptField(due)}));
            else answer();
        });
    }

    void probe_status() const {
        if (!probe_receipt) return answer();
        const auto& row = *probe_receipt;
        answer(ScriptField(Fields{ScriptField(row.event), ScriptField(row.text), ScriptField(row.due), ScriptField(row.time),
               ScriptField(row.index), ScriptField(row.redraws), ScriptField(row.roll), ScriptField(static_cast<int>(row.offered)),
               ScriptField(static_cast<int>(row.sent)), ScriptField(static_cast<int>(row.team))}));
    }

    void after_stock_send(const std::string& text, bool team, const Settings& config, Receipt returned) {
        if (!config.chat_debug) return returned({});
        console(std::string("Bot Warfare chat sent: ") + (team ? "team" : "all") +
                keyed(" bytes ", static_cast<int>(text.size())), std::move(returned));
    }

    void nuke_speakers(ActorViews views, std::size_t next, vm_value owner, bool team_mode, Receipt returned) {
        while (next < views.size() && (!views[next].bot || !views[next].connected)) ++next;
        if (next == views.size()) return returned({});
        const auto actor = views[next];
        actor_view(owner, Capture::subject, [this, views = std::move(views), next, owner, actor, team_mode, returned]
                  (ActorView subject) mutable {
            if (object_argument(subject.actor) && subject.named) {
                const auto description = describe(actor, subject, team_mode);
                submit(actor, &subject, nullptr, chatter("nuke", description.relation), subject.name, team_mode);
            }
            nuke_speakers(std::move(views), next + 1, owner, team_mode, returned);
        });
    }

    void nuke_edge(vm_value script_level, ActorViews views, bool team_mode, Receipt returned) {
        const auto seen = field(script_level, "bot_banter_last_nuke");
        if (field(script_level, "nukeincoming").type == 0 && field(script_level, "moabincoming").type == 0) {
            if (object_argument(seen)) issue(Action::nuke_key, {}, std::move(returned));
            else returned({});
            return;
        }
        const auto info = field(script_level, "nukeinfo");
        const auto owner = field(info, "player");
        if (!object_argument(owner) || same_object(info, seen)) return returned({});
        issue(Action::nuke_key, {ScriptField(info)}, [this, views = std::move(views), owner, team_mode, returned]
              (vm_value) mutable {
            nuke_speakers(std::move(views), 0, owner, team_mode, returned);
        });
    }

    void print_fields(std::string tag, std::vector<std::string> values, Receipt returned) {
        Fields fields;
        for (auto& value : values) fields.emplace_back(std::move(value));
        issue(Action::print_fields, {ScriptField(std::move(tag)), ScriptField(std::move(fields))}, std::move(returned));
    }

    void stock_send(const ActorView& actor, std::string text, bool team, bool ordinary, Receipt returned) {
        const chat_queue::Actor captured{actor.current, queue.round()};
        actor_view(actor.actor, Capture::inspect,
            [this, captured, text = std::move(text), team, ordinary, returned = std::move(returned)](ActorView current) {
                if (captured.round != queue.round() || !can_speak(current, captured)) return returned({});
                // This is the last receipt before GSC issues the stock method.
                // The VM runs both instructions on the same thread without a wait.
                issue(Action::stock_send, {ScriptField(current.actor), ScriptField(text),
                      ScriptField(static_cast<int>(team)), ScriptField(static_cast<int>(ordinary))}, returned);
            });
    }

    void ordinary_trace(const ActorView& actor, const chat_queue::Request& request,
                        const chat_queue::Line& line, const Settings& config, bool sent, Receipt returned) {
        if (!config.banter_debug) {
            returned({});
            return;
        }
        if (!line.refusal.empty()) {
            console("Bot Warfare banterwhy: " + actor.name + " ev " + request.event + " why " +
                    std::string(line.refusal), std::move(returned));
            return;
        }
        const chat_queue::SubjectDetails blank{"none", "none", false};
        const auto& subject = request.details ? *request.details : blank;
        const bool crossfire = sent && !request.quiet && !request.team;
        print_fields("banter", {actor.name, " ev " + request.event, keyed(" quiet ", request.quiet),
                     keyed(" chance ", line.chance), keyed(" talk ", static_cast<int>(line.talk * 100.0f)),
                     keyed(" mod ", static_cast<int>(config.voice.volume * 100.0f)), keyed(" roll ", line.roll),
                     keyed(" said ", sent), keyed(" stamped ", sent), keyed(" xfire ", crossfire), " fix 1",
                     request.team ? " chan team" : " chan all", keyed(" idx ", line.choice.index),
                     keyed(" rep ", line.choice.redraws) + " subj " + subject.name + " rel " + subject.relation +
                         keyed(" human ", request.details ? static_cast<int>(subject.human) : -1) +
                         " key " + line.choice.key}, std::move(returned));
    }

    void drain(vm_value script_level, bool team_mode, Settings config, const ActorViews& views) {
        const int now = level_time();
        int disposition = -1;
        const auto* lease = turn.take(queue, now, current_roster(views),
            [&](const chat_queue::Request& request, chat_queue::Outcome outcome) {
                if (outcome != chat_queue::Outcome::queued && startrcpt::is_start(request.event) && startrcpt::on())
                    out_fmt("startrcpt out t %d ent %d event %s outcome %s due %d team %s", now,
                            request.actor.participant.entity, request.event.c_str(), startrcpt::outcome_name(outcome),
                            request.due, request.actor.participant.team.c_str());
                if (config.chat_debug < 2 || drain_printed || request.due > now) return;
                drain_printed = true;
                switch (outcome) {
                case chat_queue::Outcome::stale: disposition = -2; break;
                case chat_queue::Outcome::closing: disposition = 0; break;
                case chat_queue::Outcome::queued: disposition = 1; break;
                default: disposition = 2; break;
                }
            });
        auto deliver = [this, script_level, team_mode, config](chat_queue::Lease selected, ActorView actor) {
            const auto tv = scaled_voice_for_team(config.voice, actor.current.team);
            const auto line = voice.ordinary(chatglue::g_table, selected.request, actor.speaker, tv,
                                             level_time(), chatglue::draw, &chatglue::g_deck,
                                             chatglue::bc::fnv1a_seed(actor.name));
            const auto complete = [this, script_level, team_mode, config, selected, actor, line](bool sent) {
                if (startrcpt::is_start(selected.request.event) && startrcpt::on())
                    out_fmt("startrcpt vote t %d ent %d event %s offer %d sent %d", level_time(),
                            selected.request.actor.participant.entity, selected.request.event.c_str(),
                            line.offer ? 1 : 0, sent ? 1 : 0);
                if (probing) {
                    probe_receipt = ProbeReceipt{selected.request.event, line.text, selected.request.due, level_time(),
                        line.choice.index, line.choice.redraws, line.roll, line.offer, sent, selected.request.team};
                }
                if (sent) voice.stamp(level_time());
                if (sent) note_line(actor, selected.request);
                ordinary_trace(actor, selected.request, line, config, sent,
                    [this, script_level, team_mode, config, selected, actor, line, sent](vm_value) {
                        if (sent) voice.remember(line.choice, level_time());
                        auto next = [this, script_level, team_mode, config, selected, sent](vm_value) {
                            turn.report(queue, selected.token, sent);
                            if (!turn.has_remaining()) return answer();
                            roster(field(script_level, "players"), Capture::inspect,
                                   [this, script_level, team_mode, config](ActorViews fresh) {
                                drain(script_level, team_mode, config, fresh);
                            });
                        };
                        if (sent && !selected.request.quiet && !selected.request.team && config.crossfire) {
                            actor_view(actor.actor, Capture::inspect,
                                       [this, actor, ev = selected.request.event, script_level, team_mode, config, next]
                                       (ActorView current) {
                                if (!current.connected || !current.bot || current.current.lobby != actor.current.lobby ||
                                    current.current.connection != actor.current.connection ||
                                    current.current.team != actor.current.team) return next({});
                                crossfire(std::move(current), ev, script_level, team_mode, config, next);
                            });
                        } else next({});
                    });
            };
            if (!line.offer) {
                complete(false);
                return;
            }
            stock_send(actor, line.text, selected.request.team, true,
                [this, actor, config, line, selected, complete](vm_value receipt) {
                    const bool sent = integer(receipt) != 0;
                    if (sent && config.chat_debug) {
                        console(std::string("Bot Warfare chat sent: ") + (selected.request.team ? "team" : "all") +
                                keyed(" bytes ", static_cast<int>(line.text.size())),
                                [complete](vm_value) { complete(true); });
                    } else complete(sent);
                });
        };
        if (disposition != -1) {
            const std::optional<chat_queue::Lease> selected = lease ? std::optional(*lease) : std::nullopt;
            const auto* actor = selected ? find_actor(views, selected->request.actor.participant.entity) : nullptr;
            console(keyed("Bot Warfare chat drain: t ", now) + keyed(" action ", disposition),
                    [selected, actor = actor ? *actor : ActorView{}, deliver](vm_value) {
                if (selected) deliver(*selected, actor);
                else answer();
            });
            return;
        }
        if (!lease) {
            answer();
            return;
        }
        const auto* actor = find_actor(views, lease->request.actor.participant.entity);
        if (!actor) return answer();  // The successful live lookup above requires this row.
        deliver(*lease, *actor);
    }

    // Per-category lobby cooldown timestamps (12-30 s anti-spam)
    std::array<int, static_cast<std::size_t>(botbrain::CHAT_COUNT)> brain_chat_cd_ms{};

    void drain_brain_chat_events(const ActorViews& views, bool team_mode) {
        if (queue.closing() || !trace_brain_has_chat_events()) return;
        std::array<botbrain::BrainChatEvent, botbrain::kBrainChatQueueCap> evs{};
        const std::size_t n = trace_brain_drain_chat_events(evs.data(), evs.size());
        const int now = level_time();
        for (std::size_t i = 0; i < n; ++i) {
            const auto& ev = evs[i];
            if (ev.kind == botbrain::CHAT_NONE || ev.kind >= brain_chat_cd_ms.size()) continue;
            const ActorView* actor = find_actor(views, static_cast<int>(ev.actor_ent));
            if (!actor || !actor->connected || !actor->bot) continue;
            const ActorView* subject = (ev.subject_ent >= 0) ? find_actor(views, static_cast<int>(ev.subject_ent)) : nullptr;
            const bool named = subject && object_argument(subject->actor) && subject->named;

            int lobby_cd = 15000;
            int tuned_chance = 30;
            std::string msg, phase, detail;
            std::optional<std::string> fill;
            unsigned flags = named ? banter::event_flag::has_subject : 0u;
            bool force_team_chat = false;

            switch (static_cast<botbrain::BrainChatKind>(ev.kind)) {
                case botbrain::CHAT_ESCALATE_ANGRY:
                    msg = "escalate"; phase = "angry"; lobby_cd = 15000; tuned_chance = 55; break;
                case botbrain::CHAT_MOOD_HOT:
                    msg = "mood"; phase = "hot"; lobby_cd = 15000; tuned_chance = 22; break;
                case botbrain::CHAT_MOOD_RATTLED:
                    msg = "mood"; phase = "rattled"; lobby_cd = 15000; tuned_chance = 22; break;
                case botbrain::CHAT_HUNT_START:
                    msg = "hunt"; phase = "start"; lobby_cd = 20000; tuned_chance = 65; break;
                case botbrain::CHAT_HUNT_STOP:
                    msg = "hunt"; phase = "stop"; lobby_cd = 20000; tuned_chance = 60; break;
                case botbrain::CHAT_TBAG:
                    msg = "tbag"; phase = "stop"; lobby_cd = 15000; tuned_chance = 30; break;
                case botbrain::CHAT_CLUTCH:
                    msg = "clutch"; phase = "start"; lobby_cd = 20000; tuned_chance = 50;
                    detail = std::to_string(static_cast<int>(ev.detail > 0u ? ev.detail : 1u));
                    fill = detail;
                    flags |= banter::event_flag::has_detail;
                    break;
                case botbrain::CHAT_BREACH_PUSH:
                    msg = "charge"; phase = "start"; lobby_cd = 15000; tuned_chance = 30;
                    force_team_chat = true;
                    break;
                case botbrain::CHAT_STREAK_CALL:
                    msg = "killstreak"; phase = "call"; lobby_cd = 12000; tuned_chance = 30;
                    detail = (ev.detail == static_cast<std::uint8_t>(botbrain::kStreakUav)) ? "uav" : "airstrike";
                    flags |= banter::event_flag::has_detail;
                    break;
                case botbrain::CHAT_BUDDY_COVERED_HUMAN:
                    msg = "buddy"; phase = "covered_human"; lobby_cd = 30000; tuned_chance = 35;
                    force_team_chat = true;
                    break;
                case botbrain::CHAT_SD_DEF_WRAP:
                    if (!team_mode) continue;
                    msg = "charge"; phase = "start"; lobby_cd = 25000; tuned_chance = 35;
                    force_team_chat = true;
                    break;
                case botbrain::CHAT_SD_DEF_NUMBERS:
                    if (!team_mode) continue;
                    msg = "charge"; phase = "start"; lobby_cd = 25000; tuned_chance = 35;
                    force_team_chat = true;
                    break;
                default: continue;
            }
            if (brain_chat_cd_ms[ev.kind] > 0 && now >= brain_chat_cd_ms[ev.kind] &&
                (now - brain_chat_cd_ms[ev.kind]) < lobby_cd) {
                continue;
            }
            auto offer = banter::event_choice(msg, phase, detail, flags, chatglue::has_pool, chatglue::draw_float);
            if (offer.event.empty()) continue;
            if (ev.kind == botbrain::CHAT_SD_DEF_WRAP && chatglue::has_pool("generic_sd_def_wrap")) {
                offer.event = "sd_def_wrap";
            } else if (ev.kind == botbrain::CHAT_SD_DEF_NUMBERS && chatglue::has_pool("generic_sd_def_numbers")) {
                offer.event = "sd_def_numbers";
            }
            offer.chance = tuned_chance;
            if (force_team_chat && team_mode) offer.team = 1;
            if (offer.fill == banter::EventFill::subject && named) fill = subject->name;
            if (submit(*actor, named ? subject : nullptr, nullptr, std::move(offer), std::move(fill), team_mode)) {
                brain_chat_cd_ms[ev.kind] = now;
            }
        }
    }

    void begin_drain(vm_value script_level, bool team_mode, Settings config, const ActorViews& views) {
        drain_brain_chat_events(views, team_mode);
        turn.begin(queue);
        drain(script_level, team_mode, config, views);
    }

    // Only records actually published by kit_class_choice and kit_class_ready
    // are sampled. The game builds the class from the same stamped rows used
    // by the uncut diagnostic twin; this observer supplies no class operands.
    void kit_observation(const ActorViews& views, Receipt returned) {
        if (!dbglue::kit_receipt_enabled()) return returned({});
        const auto& reads = dbglue::kit_receipt_counts();
        std::vector<std::string> lines;
        for (unsigned i = 0; i < reads.size(); ++i) {
            if (!reads[i] || kit_index_printed[i]) continue;
            kit_index_printed[i] = true;
            lines.push_back("Bot Warfare kitnative: index " + std::to_string(i) + "|");
            lines.push_back("Bot Warfare kitnative: read " + std::to_string(i) +
                            " count " + std::to_string(reads[i]) + "|");
        }
        for (const auto& view : views) {
            if (!view.kit_snapshot) continue;
            const auto selected = string(field(view.actor, "bot_kit_chosen"));
            if (!selected) continue;
            const auto held = view.kit_held;
            int slot = 0;
            while (slot < 13 && *selected != "custom" + std::to_string(slot + 1)) ++slot;
            const bool valid = slot < 13 && (view.kit_weapon_mask & (1u << slot)) &&
                               (slot == 0 ? held == -1 : held == slot);
            auto line = keyed("Bot Warfare kitnative: class e ", view.current.entity) +
                        keyed(" c ", view.current.connection) + keyed(" held ", held) +
                        " sel " + *selected + keyed(" valid ", valid) + "|";
            const auto seen = kit_printed_classes.find(view.current.connection);
            if (seen != kit_printed_classes.end() && seen->second == line) continue;
            kit_printed_classes[view.current.connection] = line;
            lines.push_back(std::move(line));
        }
        print_all(std::move(lines), std::move(returned));
    }

    void after_bind(vm_value script_level, bool team_mode, Settings config, ActorViews views) {
        auto ready = [this, script_level, team_mode, config, views](vm_value) {
            const int now = level_time();
            binding.finished(now);
            if (config.chat_debug < 2 || service_printed || now < diagnostic_due) {
                return begin_drain(script_level, team_mode, config, views);
            }
            service_printed = true;
            const auto bots = std::count_if(views.begin(), views.end(), [](const ActorView& actor) { return actor.bot; });
            const auto classed = std::count_if(views.begin(), views.end(), [](const ActorView& actor) {
                return actor.bot && actor.classes;
            });
            const auto alive = std::count_if(views.begin(), views.end(), [](const ActorView& actor) {
                return actor.bot && actor.alive;
            });
            console(keyed("Bot Warfare chat service: t ", now) + keyed(" bots ", static_cast<int>(bots)) +
                    keyed(" classed ", static_cast<int>(classed)) + keyed(" alive ", static_cast<int>(alive)) +
                    keyed(" pending ", static_cast<int>(queue.size())),
                    [this, script_level, team_mode, config, views](vm_value) {
                begin_drain(script_level, team_mode, config, views);
            });
        };
        auto observe_actions = [this, ready](vm_value) { action_observation(ready); };
        auto observe_kit = [this, views, observe_actions](vm_value) { kit_observation(views, observe_actions); };
        nuke_edge(script_level, std::move(views), team_mode, std::move(observe_kit));
    }

    void bind_actors(vm_value script_level, bool team_mode, Settings config, ActorViews views,
                     const std::string& gametype, std::size_t next) {
        while (next < views.size() && !views[next].bot) ++next;
        if (next == views.size()) return after_bind(script_level, team_mode, config, std::move(views));
        const auto entity = views[next].actor;
        actor_view(entity, Capture::bot_context,
            [this, script_level, team_mode, config, views = std::move(views), gametype, next](ActorView captured) mutable {
                views[next] = std::move(captured);
                const auto& view = views[next];
                const int now = level_time();
                if (startrcpt::on() && (view.current.team.empty() || view.current.team == "spectator"))
                    out_fmt("startrcpt spec t %d ent %d conn %d team %s classes %d pers %d", level_time(),
                            view.current.entity, view.current.connection,
                            view.current.team.empty() ? "-" : view.current.team.c_str(), view.classes ? 1 : 0,
                            view.has_pers ? 1 : 0);
                const auto startup = binding.actor(queue, {view.current, queue.round()}, view.classes, view.has_pers,
                    view.streamer, view.alive, gametype, now, current_roster(views),
                    chatglue::has_pool, chatglue::draw, chatglue::draw_float);
                if (startup && startrcpt::on())
                    out_fmt("startrcpt sub t %d ent %d conn %d team %s queued %d", now, view.current.entity,
                            view.current.connection, view.current.team.c_str(), *startup ? 1 : 0);
                if (config.chat_debug >= 2 && startup && !bind_printed) {
                    bind_printed = true;
                    console(keyed("Bot Warfare chat bind: t ", now) + " offer 1" + keyed(" queued ", *startup),
                        [this, script_level, team_mode, config, views = std::move(views), gametype, next](vm_value) mutable {
                            bind_actors(script_level, team_mode, config, std::move(views), gametype, next + 1);
                        });
                } else bind_actors(script_level, team_mode, config, std::move(views), gametype, next + 1);
            });
    }

    void pulse(vm_value script_level, bool bind_enabled = true) {
        const int now = level_time();
        expire_queries(now);
        const bool bind = bind_enabled && binding.due(queue, now);
        const bool team_mode = integer(field(script_level, "teambased")) != 0;
        if (!bind && queue.size() == 0 && !trace_brain_has_chat_events()) {
            turn.begin(queue);
            answer();
            return;
        }
        with_settings([this, script_level, bind, team_mode](Settings config) {
            roster(field(script_level, "players"), Capture::inspect,
                   [this, script_level, bind, team_mode, config](ActorViews views) {
                if (!bind) return begin_drain(script_level, team_mode, config, views);
                const auto gametype = string(field(script_level, "gametype")).value_or("");
                bind_actors(script_level, team_mode, config, std::move(views), gametype, 0);
            });
        });
    }

};

Session g_session;

// Both transports enter these same handlers. Only the GSC receiver for the
// lab transport may turn a stock action into an observed, side-effect-free receipt.
template <class Argument>
bool ingress(Session& session, Event event, vm_value script_level, vm_value game, Argument arg) {
    const bool team_mode = integer(field(script_level, "teambased")) != 0;
    switch (event) {
    case Event::finish:
        session.finish(arg(0), field(script_level, "finalkillcam_winner"), script_level, game, team_mode);
        return true;
    case Event::contact:
        session.contact(arg(0), arg(1));
        return true;
    case Event::weapon_fired:
        session.fired(arg(0));
        return true;
    case Event::killed:
        session.killed(arg(0), arg(1), arg(2), arg(3), team_mode);
        return true;
    case Event::crate:
        session.crates(arg(0), arg(1), team_mode);
        return true;
    case Event::bot_event:
        session.script_event(arg(0), string(arg(1)).value_or(""), arg(2), arg(3), arg(4), team_mode);
        return true;
    case Event::human_say:
        session.human_say(arg(0), arg(1), script_level, team_mode);
        return true;
    default:
        return false;
    }
}

Session g_shadow;
std::uint64_t g_shadow_map = 0;
int g_shadow_time = 0;
std::size_t g_shadow_prefix = 0;

void shadow_result() {
    auto accepted = g_shadow.queue.begin_turn();
    Fields rows;
    rows.emplace_back(static_cast<int>(accepted.size() - g_shadow_prefix));
    for (std::size_t i = g_shadow_prefix; i < accepted.size(); ++i) {
        const auto& request = accepted[i];
        const auto& actor = request.actor.participant;
        const chat_queue::Participant missing{-1, -1, -1, "none"};
        const auto& subject = request.subject ? *request.subject : missing;
        const auto& second = request.second_subject ? *request.second_subject : missing;
        rows.emplace_back(Fields{
            ScriptField(actor.entity), ScriptField(actor.connection), ScriptField(actor.team),
            ScriptField(subject.entity), ScriptField(subject.connection), ScriptField(subject.team),
            ScriptField(second.entity), ScriptField(second.connection), ScriptField(second.team),
            ScriptField(request.event), ScriptField(static_cast<int>(request.fill.has_value())),
            ScriptField(request.fill.value_or("")), ScriptField(static_cast<int>(request.team)),
            ScriptField(static_cast<int>(request.quiet)), ScriptField(request.chance),
            ScriptField(request.due - g_shadow_time), ScriptField(request.end_team.value_or(""))});
    }
    g_shadow_map = 0;
    g_shadow = {};
    answer(ScriptField(std::move(rows)));
}

void shadow_dispatch() {
    if (!rnglue::armed() || !ready()) return answer();
    const int command = integer(operand(1));
    if (command == -1 || command == -2) {
        if (g_shadow_map != rnglue::g_checked || g_shadow_time != level_time()) return answer();
        if (command == -1) return g_shadow.continued(integer(operand(2), -1), operand(3));
        if (!g_shadow.queries.empty()) return answer();
        return shadow_result();
    }
    const auto script_level = operand(2);
    const auto args = operand(4);
    const int prefix = integer(operand(5), -1);
    if (object_kind(script_level) != kStructObject || object_kind(args) != kArrayObject ||
        prefix < 0 || prefix > 64) return answer();
    g_shadow = {};
    g_shadow.epoch = 1;
    g_shadow.shadow_reference = true;
    g_shadow.shadow_drop_death = integer(operand(7)) != 0;
    g_shadow.queue.reset(1);
    if (integer(operand(6))) g_shadow.queue.close();
    g_shadow_map = rnglue::g_checked;
    g_shadow_time = level_time();
    g_shadow_prefix = static_cast<std::size_t>(prefix);
    for (int i = 0; i < prefix; ++i) g_shadow.queue.requeue({});
    if (!ingress(g_shadow, static_cast<Event>(command), script_level, operand(3),
                 [args](unsigned i) { return index(args, i); })) {
        g_shadow_map = 0;
        g_shadow = {};
        answer();
    }
}

void dispatch() {
    const auto epoch_or_open = operand(1);
    if (epoch_or_open.type != kTypeInt) return;
    const int epoch = integer(epoch_or_open);
    if (epoch == 0) {
        if (!ready() || !rnglue::heads_differ().empty()) return;
        if (integer(operand(2)) == static_cast<int>(Event::defaults)) {
            defaults();
        } else if (operand(2).type == 0) {
            chatglue::open(chatglue::bc::kContract);
            g_session.reset();
            Scr_AddInt(g_session.epoch);
        }
        return;
    }
    if (epoch != g_session.epoch || operand(2).type != kTypeInt) return;
    const auto event = static_cast<Event>(integer(operand(2)));
    if (event == Event::continue_call) {
        g_session.continued(integer(operand(3), -1), operand(4));
        return;
    }

    const auto script_level = operand(3);
    if (object_kind(script_level) != kStructObject && object_kind(script_level) != kArrayObject) {
        answer();
        return;
    }
    const auto game = operand(4);
    if (ingress(g_session, event, script_level, game, [](unsigned i) { return operand(i + 5); })) return;
    switch (event) {
    case Event::probe_enqueue:
        if (!rnglue::armed()) return answer();
        g_session.probe_enqueue(operand(5), string(operand(6)).value_or(""), string(operand(7)).value_or(""),
                                integer(operand(8)), integer(operand(9)));
        break;
    case Event::probe_turn:
        if (!rnglue::armed() || !g_session.probing) return answer();
        g_session.pulse(script_level, false);
        break;
    case Event::probe_status:
        if (!rnglue::armed() || !g_session.probing) return answer();
        g_session.probe_status();
        break;
    case Event::probe_recent:
        if (!rnglue::armed() || !g_session.probing) return answer();
        g_session.voice = {};
        g_session.voice.remember({string(operand(5)).value_or(""), integer(operand(6)), 0}, level_time());
        answer();
        break;
    case Event::callout:
        g_session.callout(operand(5), string(operand(6)).value_or(""), script_text(operand(7)),
                          string(operand(8)).value_or("gear"));
        break;
    case Event::death_cause:
        g_session.scripted_death(operand(5), operand(6));
        break;
    case Event::boot:
        g_session.boot(script_level, game);
        break;
    case Event::turn:
        g_session.pulse(script_level);
        break;
    case Event::capture:
        g_session.capture(operand(5));
        break;
    case Event::live:
        g_session.live(operand(5));
        break;
    default:
        answer();
        break;
    }
}
}  // namespace chatwire

bool trace_botchat_dispatch(const std::string& op) {
    if (op.rfind("botchat_", 0) != 0) return false;
    if (op == "botchat_session_v1") {
        chatwire::dispatch();
        return true;
    }
    namespace bc = ::botnav::botchat;
    std::string a;
    if (op == "botchat_count_v1") {
        if (!chatglue::g_ok || !chatglue::arg_text(1, &a)) return true;
        const int n = bc::count(chatglue::g_table, a);
        if (n >= 0) Scr_AddInt(n);
    } else if (op == "botchat_line_v1") {
        int i = -1;
        if (!chatglue::g_ok || !chatglue::arg_text(1, &a) || nparams() < 3 || arg_type(2) != kTypeInt) return true;
        i = Scr_GetInt(2);
        std::string fill, out;
        const bool has_fill = chatglue::arg_text(3, &fill);
        if (bc::line_render(chatglue::g_table, a, i, has_fill ? &fill : nullptr, out, chatglue::draw))
            Scr_AddString(out.c_str());
    } else if (op == "botchat_pick_v1") {
        if (chatglue::g_ok && chatglue::arg_text(1, &a)) chatglue::pick(a);
    } else if (op == "botchat_open_v1") {
        chatglue::arg_text(1, &a);
        chatglue::open(a);
        out_line("botchat open ok " + std::to_string(chatglue::g_ok ? 1 : 0) + " " + chatglue::status() +
                 " warning [" + chatglue::g_warning + "]");
        Scr_MakeArray();
        Scr_AddInt(chatglue::g_ok ? 1 : 0); Scr_AddArray();
        Scr_AddString(chatglue::g_source.c_str()); Scr_AddArray();
        Scr_AddString(chatglue::g_warning.c_str()); Scr_AddArray();
    } else if (op == "botchat_status_v1") {
        Scr_AddString(chatglue::status().c_str());
    }
    return true;
}
