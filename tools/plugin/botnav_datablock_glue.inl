// botnav_datablock_glue.inl -- the bots' pure data tables, answered natively on botnav_flood_next( op, ... ) through
// the adapter's generic row botnav_op_v1 (optimization, 2026-11-10; gsc-to-dll's first cut). botnav_offload_datablock.hpp
// is the reader, botwarfare/tools/datablock.py the writer and its reference.
//
//   "datablock_open_v1", member, stub_stamp   reads that member through the engine's own FS_ReadFile, parses its
//                                             block, and answers "ok" or why not: "unknown member", "missing",
//                                             "member <path>", "stamp" or "unreadable <why>"
//   "datablock_rows_v1", member, section      [[field, ...], ...]: that section's rows in the block's order, each
//                                             field an int, a float or a string as its literal was; [] when the
//                                             member's last open was not ok, or the section has no rows
//
//   "datablock_kit_job_v1", member, index   one typed kit-job row, or the final fallback row
//
// THE STAMP CHECK, as the weapon table's: the stub hands in its own copy of the block's stamp, so a DLL reading
// another copy of the member than the one the game compiled refuses with "stamp" (the gate then stops the bots).
// Included after botnav_weapondata_glue.inl, whose guarded engine reader (wdglue: FS_ReadFile, FS_FreeFile,
// Hunk_TempHasRoom and their on-disk heads) this file uses as it is.
namespace dbglue {
namespace db = ::botnav::datablock;

// The members a block may be read from. _menu.gsc holds addOptions' plain rows (menu-shrink, W9; datablock.py's
// fourth table): a pack built with it opens it in the gate, so an older DLL stops the bots with "unknown member".
constexpr char kKitJobsMember[] = "maps/mp/bots/_bot_kitjobs.gsc";
constexpr char kDiffMember[] = "maps/mp/bots/_bot_difficulty.gsc";
constexpr char kPersonalityMember[] = "maps/mp/bots/_bot_personality.gsc";
const char* const kMembers[] = {"maps/mp/bots/_bot_config.gsc", kDiffMember,
                                kPersonalityMember, "maps/mp/bots/_menu.gsc", kKitJobsMember};

struct Opened {
    db::Table table;
    bool ok = false;
    std::string status = "not opened";
    int bytes = -1;
};
std::map<std::string, Opened> g_open;
::botnav::s2::RouteTypesStore g_route_types;
::botnav::s2::WeaponTypesStore g_weapon_types;
std::uint64_t g_weapon_types_gen = 0u;
::botnav::s2::PersonalityStore g_personas;

void reset_s2_runtime_stores() {
    g_route_types.reset();
    g_weapon_types.reset();
    ++g_weapon_types_gen;
}

void push_s2_cell_value(const ::botnav::s2::Cell& c) {
    if (c.type == 'i') Scr_AddInt(c.i);
    else if (c.type == 'f') Scr_AddFloat(c.f);
    else Scr_AddString(c.s.c_str());
}

std::string live_dvar_get(const char* name, const char* fallback) {
    const char* s = Dvar_GetString(name, fallback ? fallback : "");
    return s ? std::string(s) : std::string();
}

bool g_kit_receipt_enabled = false;
std::array<unsigned, 9> g_kit_receipt_counts{};
bool kit_receipt_enabled() { return g_kit_receipt_enabled; }
const std::array<unsigned, 9>& kit_receipt_counts() { return g_kit_receipt_counts; }

bool persona_voice(const std::string& id, std::string* pool_out, float* talk_out) {
    if (!g_personas.exists(id)) return false;
    const auto pool = g_personas.get(id, "pool");
    const auto talk = g_personas.get(id, "talk");
    if (pool_out) *pool_out = (pool && pool->type == 's') ? pool->s : "generic";
    if (talk_out) *talk_out = talk ? (talk->type == 'f' ? talk->f : static_cast<float>(talk->i)) : 1.0f;
    return true;
}

bool known(const std::string& member) {
    for (const char* m : kMembers) if (member == m) return true;
    return false;
}

std::string open(const std::string& member, const std::string& stub_stamp, Opened* o) {
    o->ok = false;
    o->table = db::Table{};
    o->bytes = -1;
    if (!known(member)) return "unknown member";
    const std::string differs = wdglue::heads_differ();
    if (!differs.empty()) return "unreadable engine " + differs + " is not the one read on disk";
    const int size = wdglue::FS_ReadFile(member.c_str(), nullptr);
    o->bytes = size;
    if (size < 0) return "missing";
    if (static_cast<std::size_t>(size) > db::kMaxMemberBytes) {
        return "unreadable the member is larger than " + std::to_string(db::kMaxMemberBytes) + " bytes";
    }
    if (!wdglue::Hunk_TempHasRoom(size + 1)) return "unreadable no room in the temp hunk";
    void* buf = nullptr;
    const int got = wdglue::FS_ReadFile(member.c_str(), &buf);
    if (got < 0 || !buf) return "missing";
    std::string text;
    try {
        text.assign(static_cast<const char*>(buf), static_cast<std::size_t>(got));
    } catch (...) {
        wdglue::FS_FreeFile(buf);
        return "unreadable no memory to copy the member";
    }
    wdglue::FS_FreeFile(buf);
    std::string why;
    if (!db::parse(text, &o->table, &why)) return "unreadable " + why;
    const std::string refused = db::refusal(o->table, member, stub_stamp);
    if (!refused.empty()) return refused;
    o->ok = true;
    return "ok";
}

void push_field(const db::Field& f) {
    if (f.type == 'i') Scr_AddInt(f.i);
    else if (f.type == 'f') Scr_AddFloat(f.f);
    else Scr_AddString(f.s.c_str());
    Scr_AddArray();
}

void push_rows(const std::string& member, const std::string& section) {
    Scr_MakeArray();
    const auto it = g_open.find(member);
    if (it == g_open.end() || !it->second.ok) return;
    for (const db::Row& r : it->second.table.rows) {
        if (r.section != section) continue;
        Scr_MakeArray();
        for (const db::Field& f : r.fields) push_field(f);
        Scr_AddArray();
    }
}
void push_kit_job(const std::string& member, int index) {
    Scr_MakeArray();
    if (member != kKitJobsMember) return;
    const auto found = g_open.find(member);
    if (found == g_open.end() || !found->second.ok) return;
    const auto& rows = found->second.table.rows;
    if (rows.empty()) return;
    const std::size_t fallback = rows.size() - 1;
    const std::size_t slot = index >= 0 && static_cast<std::size_t>(index) < fallback
        ? static_cast<std::size_t>(index) : fallback;
    for (const auto& field : rows[slot].fields) push_field(field);
    if (g_kit_receipt_enabled && slot != fallback && slot < g_kit_receipt_counts.size()) {
        auto& count = g_kit_receipt_counts[slot];
        if (count == 0) out_line("Bot Warfare kitnative: index " + std::to_string(slot) + "|");
        if (count < UINT_MAX) ++count;
    }
}

}  // namespace dbglue

bool trace_datablock_dispatch(const std::string& op) {
    if (op.rfind("datablock_", 0) != 0) return false;
    std::string member, arg;
    if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &member);
    if (nparams() >= 3 && arg_type(2) == kTypeString) trace_str(2, &arg);
    if (op == "datablock_open_v1") {
        dbglue::Opened& o = dbglue::g_open[dbglue::known(member) ? member : std::string("?")];
        o.status = dbglue::open(member, arg, &o);
        if (member == dbglue::kKitJobsMember) {
            dbglue::g_kit_receipt_counts.fill(0);
            const char* armed = Dvar_GetString("bots_kit_native_receipt", "0");
            dbglue::g_kit_receipt_enabled = o.ok && armed && std::strcmp(armed, "1") == 0;
        } else if (member == dbglue::kPersonalityMember) {
            if (o.ok) dbglue::g_personas.load(o.table);
            else dbglue::g_personas.reset();
        }
        out_line("datablock open " + member + " " + o.status + " bytes " + std::to_string(o.bytes) + " table " +
                 o.table.table + " stamp [" + o.table.stamp + "] rows " + std::to_string(o.table.rows.size()));
        Scr_AddString(o.status.c_str());
    } else if (op == "datablock_rows_v1") {
        dbglue::push_rows(member, arg);
    } else if (op == "datablock_kit_job_v1") {
        const int index = nparams() >= 3 && arg_type(2) == kTypeInt ? Scr_GetInt(2) : -1;
        dbglue::push_kit_job(member, index);
    } else if (op == "datablock_diff_meta_v1") {
        // op, band_1based -> [count, id, title] (or [0] if diff table not opened)
        const int band = nparams() >= 2 && arg_type(1) == kTypeInt ? Scr_GetInt(1) : 1;
        Scr_MakeArray();
        const auto it = dbglue::g_open.find(dbglue::kDiffMember);
        if (it == dbglue::g_open.end() || !it->second.ok) {
            Scr_AddInt(0); Scr_AddArray();
        } else {
            const auto bands = ::botnav::s2::diff_bands(it->second.table);
            const int cnt = static_cast<int>(bands.size());
            Scr_AddInt(cnt); Scr_AddArray();
            const int idx = ::botnav::s2::clamp_band_index(band, cnt);
            if (idx >= 0) {
                Scr_AddString(bands[static_cast<std::size_t>(idx)].id.c_str()); Scr_AddArray();
                Scr_AddString(bands[static_cast<std::size_t>(idx)].title.c_str()); Scr_AddArray();
            }
        }
    } else if (op == "datablock_diff_get_v1") {
        // op, band_1based, section, key -> [1, value] or [0]
        const int band = nparams() >= 2 && arg_type(1) == kTypeInt ? Scr_GetInt(1) : 1;
        std::string sec, key;
        if (nparams() >= 3 && arg_type(2) == kTypeString) trace_str(2, &sec);
        if (nparams() >= 4 && arg_type(3) == kTypeString) trace_str(3, &key);
        Scr_MakeArray();
        const auto it = dbglue::g_open.find(dbglue::kDiffMember);
        if (it != dbglue::g_open.end() && it->second.ok) {
            const auto cell = ::botnav::s2::diff_get(it->second.table, band, sec, key, false, dbglue::live_dvar_get);
            if (cell) {
                Scr_AddInt(1); Scr_AddArray();
                dbglue::push_s2_cell_value(*cell); Scr_AddArray();
                return true;
            }
        }
        Scr_AddInt(0); Scr_AddArray();
    } else if (op == "datablock_diff_section_v1") {
        // op, band_1based, section, authored_only -> [k0, v0, k1, v1, ...]
        const int band = nparams() >= 2 && arg_type(1) == kTypeInt ? Scr_GetInt(1) : 1;
        std::string sec;
        if (nparams() >= 3 && arg_type(2) == kTypeString) trace_str(2, &sec);
        const bool authored_only = nparams() >= 4 && arg_type(3) == kTypeInt && Scr_GetInt(3) != 0;
        Scr_MakeArray();
        const auto it = dbglue::g_open.find(dbglue::kDiffMember);
        if (it != dbglue::g_open.end() && it->second.ok) {
            const auto pairs = ::botnav::s2::diff_section(it->second.table, band, sec, authored_only, dbglue::live_dvar_get);
            for (const auto& kv : pairs) {
                Scr_AddString(kv.first.c_str()); Scr_AddArray();
                dbglue::push_s2_cell_value(kv.second); Scr_AddArray();
            }
        }
    } else if (op == "datablock_name_mult_v1") {
        // op, lower_name, ids_csv -> [mult_0, mult_1, ...]
        std::string lower_name, ids_csv;
        if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &lower_name);
        if (nparams() >= 3 && arg_type(2) == kTypeString) trace_str(2, &ids_csv);
        const auto ids = ids_csv.empty() ? std::vector<std::string>{} : dbglue::db::split(ids_csv, ',');
        const auto it = dbglue::g_open.find(dbglue::kPersonalityMember);
        const std::string raw_on = dbglue::live_dvar_get("bots_personality_names", "1");
        const bool names_on = std::strtol(raw_on.c_str(), nullptr, 10) != 0;
        Scr_MakeArray();
        if (it != dbglue::g_open.end() && it->second.ok) {
            const auto mults = ::botnav::s2::name_leans_mult(it->second.table, lower_name, ids, names_on);
            for (float v : mults) {
                Scr_AddFloat(v); Scr_AddArray();
            }
        } else {
            for (std::size_t i = 0; i < ids.size(); ++i) {
                Scr_AddFloat(1.0f); Scr_AddArray();
            }
        }
    } else if (op == "datablock_wtype_reset_v1") {
        dbglue::g_weapon_types.reset();
        ++dbglue::g_weapon_types_gen;
        Scr_AddInt(1);
    } else if (op == "datablock_wtype_set_v1") {
        std::string wname, wtype;
        if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &wname);
        if (nparams() >= 3 && arg_type(2) == kTypeString) trace_str(2, &wtype);
        dbglue::g_weapon_types.set(wname, wtype);
        ++dbglue::g_weapon_types_gen;
        Scr_AddInt(1);
    } else if (op == "datablock_wtype_get_v1") {
        std::string wname;
        if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &wname);
        const std::string got = dbglue::g_weapon_types.get(wname);
        Scr_AddString(got.c_str());
    } else if (op == "datablock_kit_char_v1") {
        std::string ch;
        if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &ch);
        Scr_AddInt(::botnav::s2::kit_char_code(ch));
    } else if (op == "datablock_persona_ids_v1") {
        Scr_MakeArray();
        for (const std::string& pid : dbglue::g_personas.ids()) {
            Scr_AddString(pid.c_str()); Scr_AddArray();
        }
    } else if (op == "datablock_persona_exists_v1") {
        std::string pid;
        if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &pid);
        Scr_AddInt(dbglue::g_personas.exists(pid) ? 1 : 0);
    } else if (op == "datablock_persona_get_v1") {
        std::string pid, fld;
        if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &pid);
        if (nparams() >= 3 && arg_type(2) == kTypeString) trace_str(2, &fld);
        Scr_MakeArray();
        const auto cell = dbglue::g_personas.get(pid, fld);
        if (cell) {
            Scr_AddInt(1); Scr_AddArray();
            dbglue::push_s2_cell_value(*cell); Scr_AddArray();
        } else {
            Scr_AddInt(0); Scr_AddArray();
        }
    } else {
        Scr_AddString("unknown datablock op");
    }
    return true;
}
