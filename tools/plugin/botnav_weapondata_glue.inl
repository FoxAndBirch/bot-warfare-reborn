// botnav_weapondata_glue.inl -- the bots' weapon table, answered natively on botnav_flood_next( op, ... )
// (optimization, 2026-11-05; botnav_offload_weapondata.hpp is the reader, weapondata_block.py its reference).
//
//   "weapondata_open_v1", stub_stamp   reads maps/mp/bots/_bot_weapondata.gsc through the engine's own
//                                      FS_ReadFile, parses its data block, and answers "ok" or why not:
//                                      "contract", "stamp", "missing" or "unreadable <why>"
//   "weapondata_rows_v1", ""           [[name, n1 .. n16], ...]  (empty when the last open was not ok)
//   "weapondata_atts_v1", ""           [[token, n1 .. n16], ...]
//   "weapondata_excl_v1", ""           [[scope, item], ...]
//   "weapondata_kick_v1", raw          [1, n1 .. n15 (, n16)] or [0]
//   "weapondata_times_v1", raw         [1, n1 .. n11] or [0]
//
// THE STAMP CHECK (2026-11-05): the stub hands in its OWN stamp literal, and the block the DLL read
// must carry the same. A DLL reading another copy of the member than the one the game compiled (a loose
// file earlier in the search order) refuses with "stamp", and the stub plays on as stock and says so.
//
// The member is read at every open, so the numbers are the ones the game has in this level. The engine's
// temp hunk the read takes is given back before anything else happens (FS_FreeFile), as every engine
// caller does after checking the room first (0x6bb480: FS_ReadFile( path, 0 ), the room, then the read).
// botnav_offload_weapondata.hpp is included at the top of botnav_plugin.cpp, at global scope: this file is
// included inside the plugin's anonymous namespace, where a header's namespace botnav would be another one.
namespace wdglue {
namespace wd = ::botnav::weapondata;

const auto FS_ReadFile = reinterpret_cast<int(__cdecl*)(const char*, void**)>(0x005B1FB0);
const auto FS_FreeFile = reinterpret_cast<void(__cdecl*)(void*)>(0x005AF990);
const auto Hunk_TempHasRoom = reinterpret_cast<bool(__cdecl*)(int)>(0x005B6E50);
constexpr const char* kMember = "maps/mp/bots/_bot_weapondata.gsc";

// The three engine functions only this file calls, by their first twelve bytes on disk (DB3), checked in live
// memory before the first read. A mismatch refuses ONLY the weapon table ("unreadable engine <name>"): the
// rest of botnav keeps its own check (kEngine), so a Plutonium patch here cannot disarm navigation.
// Scr_AddFloat (0x56AA70) is botnav_poly_glue.inl's and kEngine guards it (polygon 149ae07f9). This file is
// included after that one, so the unqualified call in push() is that function.
struct Head { const char* name; std::uintptr_t va; unsigned char b[12]; };
const Head kHeads[] = {
    {"FS_ReadFile", 0x005B1FB0, {0x53, 0x56, 0x8b, 0x74, 0x24, 0x0c, 0x85, 0xf6, 0x74, 0x05, 0x80, 0x3e}},
    {"FS_FreeFile", 0x005AF990, {0xe9, 0xfb, 0x75, 0x00, 0x00, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc}},
    {"Hunk_TempHasRoom", 0x005B6E50, {0xa1, 0x30, 0xa9, 0x9b, 0x05, 0x8b, 0x54, 0x24, 0x04, 0x8d, 0x48, 0x0f}},
};

std::string heads_differ() {
    for (const Head& h : kHeads) {
        if (std::memcmp(reinterpret_cast<const void*>(h.va), h.b, sizeof h.b) != 0) return h.name;
    }
    return "";
}

wd::Table g_table;
bool g_ok = false;
std::string g_status = "not opened";
int g_bytes = -1;     // the member's size as the engine's reader gave it at the last open (-1: none)

void push(const wd::Num& n) {
    if (n.integer) Scr_AddInt(n.i);
    else Scr_AddFloat(n.f);
    Scr_AddArray();
}

void push_answer(const std::vector<wd::Num>* v) {
    Scr_MakeArray();
    Scr_AddInt(v ? 1 : 0);
    Scr_AddArray();
    if (v) for (const wd::Num& n : *v) push(n);
}

void push_rows(const std::vector<wd::Row>& rows) {
    Scr_MakeArray();
    if (g_ok) {
        for (const wd::Row& r : rows) {
            Scr_MakeArray();
            Scr_AddString(r.name.c_str());
            Scr_AddArray();
            for (const wd::Num& n : r.v) push(n);
            Scr_AddArray();
        }
    }
}

std::string open(const std::string& stub_stamp) {
    g_ok = false;
    g_table = wd::Table{};
    g_bytes = -1;

    // When active fs_game is a safe mods/<slug>, prefer <storage>/<fs_game>/botcal.dat
    // (BOTCAL-DATA 1) over the built-in pack table. Falls back cleanly for vanilla MW3
    // or if absent/malformed/unsafe. Copy each Dvar_GetString result immediately because
    // the engine returns a shared static string buffer across consecutive calls.
    {
        const char* fg_raw = Dvar_GetString("fs_game", "");
        const std::string fs_game = fg_raw ? fg_raw : "";
        const char* fh_raw = Dvar_GetString("fs_homepath", "");
        const std::string fs_home = fh_raw ? fh_raw : "";
        const char* fb_raw = Dvar_GetString("fs_basepath", "");
        const std::string fs_base = fb_raw ? fb_raw : "";
        wd::Table mod_table;
        std::string mod_path;
        std::string mod_why;
        int mod_bytes = -1;
        const wd::ModLoadStatus st =
            wd::load_mod_botcal_dat(fs_game, fs_home, fs_base, dll_dir(), mod_table, mod_path, mod_why, &mod_bytes);
        if (st == wd::ModLoadStatus::kLoaded) {
            g_table = std::move(mod_table);
            g_bytes = mod_bytes;
            g_ok = true;
            out_line("weapondata mod override loaded [" + mod_path + "] stamp [" + g_table.stamp + "] rows " +
                     std::to_string(g_table.rows.size()));
            return "ok";
        }
        if (st == wd::ModLoadStatus::kUnsafeFsGame) {
            out_line("weapondata mod override REFUSED unsafe fs_game [" + fs_game + "]; using pack table");
        } else if (st == wd::ModLoadStatus::kMalformed) {
            out_line("weapondata mod override REFUSED malformed [" + mod_path + "]: " + mod_why + "; using pack table");
        }
    }

    const std::string differs = heads_differ();
    if (!differs.empty()) return "unreadable engine " + differs + " is not the one read on disk";
    const int size = FS_ReadFile(kMember, nullptr);
    g_bytes = size;
    if (size < 0) return "missing";
    if (static_cast<std::size_t>(size) > wd::kMaxMemberBytes) {
        return "unreadable the member is larger than " + std::to_string(wd::kMaxMemberBytes) + " bytes";
    }
    if (!Hunk_TempHasRoom(size + 1)) return "unreadable no room in the temp hunk";
    void* buf = nullptr;
    const int got = FS_ReadFile(kMember, &buf);
    if (got < 0 || !buf) return "missing";
    // The engine's temp hunk is given back on every path, the copy's failure included (polygon's read, 11-09).
    std::string text;
    try {
        text.assign(static_cast<const char*>(buf), static_cast<std::size_t>(got));
    } catch (...) {
        FS_FreeFile(buf);
        return "unreadable no memory to copy the member";
    }
    FS_FreeFile(buf);
    std::string why;
    if (!wd::parse(text, g_table, why)) return "unreadable " + why;
    const std::string refused = wd::refusal(g_table, stub_stamp);
    if (!refused.empty()) return refused;
    g_ok = true;
    return "ok";
}
}  // namespace wdglue

bool trace_weapondata_dispatch(const std::string& op) {
    if (op.rfind("weapondata_", 0) != 0) return false;
    std::string arg;
    if (nparams() >= 2 && arg_type(1) == kTypeString) trace_str(1, &arg);
    if (op == "weapondata_open_v1") {
        wdglue::g_status = wdglue::open(arg);
        out_line("weapondata open " + wdglue::g_status + " bytes " + std::to_string(wdglue::g_bytes) + " stamp [" +
                 wdglue::g_table.stamp + "] rows " + std::to_string(wdglue::g_table.rows.size()) + " kick " +
                 std::to_string(wdglue::g_table.kick.size()) + " time " + std::to_string(wdglue::g_table.time.size()));
        Scr_AddString(wdglue::g_status.c_str());
    } else if (op == "weapondata_rows_v1") {
        wdglue::push_rows(wdglue::g_table.rows);
    } else if (op == "weapondata_atts_v1") {
        wdglue::push_rows(wdglue::g_table.atts);
    } else if (op == "weapondata_excl_v1") {
        Scr_MakeArray();
        if (wdglue::g_ok) {
            for (const auto& e : wdglue::g_table.excl) {
                Scr_MakeArray();
                Scr_AddString(e.first.c_str()); Scr_AddArray();
                Scr_AddString(e.second.c_str()); Scr_AddArray();
                Scr_AddArray();
            }
        }
    } else if (op == "weapondata_kick_v1") {
        wdglue::push_answer(wdglue::g_ok ? ::botnav::weapondata::kick(wdglue::g_table, arg) : nullptr);
    } else if (op == "weapondata_times_v1") {
        wdglue::push_answer(wdglue::g_ok ? ::botnav::weapondata::times(wdglue::g_table, arg) : nullptr);
    } else {
        Scr_AddString("unknown weapondata op");
    }
    return true;
}
