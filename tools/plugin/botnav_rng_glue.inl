// botnav_rng_glue.inl -- the engine's random dword, read and written for the lab's twins, on
// botnav_op_v1("rng_v1", action [, value]) (weapon DLL in-game twin, and the DLL plan's F1, which uses
// these ops rather than a copy).
//
// 0 get the dword at 0x8ACE00 as an int (NOTES: the one LCG every random builtin and about 57
//                engine sites step through irand 0x52EEE0 and flrand 0x52EE90). The first get of a level also
//                looks for the switch file and arms set for that level only.
//   1 set value  writes it, and answers 1; answers 0 and writes nothing unless a get armed it this level.
//
// gameplay TERMS (~13:30 for F10, extended ~15:12 to F1's save and restore): lab only, outside
// navmeasure, a switch file per port, byte guards, one printed line, never shipped.
// - The switch is botnav/rng.on.<net_port> under this DLL's folder: the job's data folder, which the queue creates for
// the job and removes whole after it, so none outlives its job.
// The guards are irand's and flrand's first twelve bytes on disk (DB3; NOTES, step 0), checked in live
//   memory when set arms: if the live bytes are not the disk's (a detour), set stays refused.
// - "This level" is the DLL's map generation (iw5_trace_glue.inl trace_reset), so a switch seen last level arms
//   nothing now (optimization's condition: a stale switch cannot write).
// - The line is the ARMED one, once a level. The values a twin writes are the ones it read; its own lines print them.
namespace rnglue {

std::uint32_t* const kDword = reinterpret_cast<std::uint32_t*>(0x008ACE00);

struct Head { const char* name; std::uintptr_t va; unsigned char b[12]; };
const Head kHeads[] = {
    {"irand", 0x0052EEE0, {0xa1, 0x00, 0xce, 0x8a, 0x00, 0x8b, 0x4c, 0x24, 0x08, 0x69, 0xc0, 0xfd}},
    {"flrand", 0x0052EE90, {0xa1, 0x00, 0xce, 0x8a, 0x00, 0xd9, 0x44, 0x24, 0x08, 0xd9, 0x44, 0x24}},
};

std::string heads_differ() {
    for (const Head& h : kHeads) {
        if (std::memcmp(reinterpret_cast<const void*>(h.va), h.b, sizeof h.b) != 0) return h.name;
    }
    return "";
}

std::uint64_t g_checked = 0;     // the map generation whose first get looked for the switch (0: none yet)
bool g_armed = false;            // set may write, in generation g_checked only
std::string g_why = "no get this level";

bool armed() { return g_armed && g_checked == g_map_generation && g_map_generation != 0; }

void check_level() {
    if (g_checked == g_map_generation) return;
    g_checked = g_map_generation;
    g_armed = false;
    const std::string dir = dll_dir();
    const int port = net_port();
    const std::string sw = dir + "botnav/rng.on." + std::to_string(port);
    const std::string differs = heads_differ();
    if (!differs.empty()) {
        g_why = "engine " + differs + " is not the one read on disk";
    } else if (dir.empty() || port == 0 || GetFileAttributesA(sw.c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_why = "no switch file [" + sw + "]";
    } else {
        g_armed = true;
        g_why = "ok";
        out_line("rng ARMED -- switch file [" + sw + "], map generation " + std::to_string(g_map_generation) +
                 ": set writes the random dword 0x8ACE00 this level; a twin writes back only values it read");
    }
}
}  // namespace rnglue

bool trace_rng_dispatch(const std::string& op) {
    if (op != "rng_v1") return false;
    const int action = arg_given(1) && arg_type(1) == kTypeInt ? Scr_GetInt(1) : -1;
    if (action == 0) {
        rnglue::check_level();
        Scr_AddInt(static_cast<int>(*rnglue::kDword));
    } else if (action == 1) {
        if (!rnglue::armed() || !arg_given(2) || arg_type(2) != kTypeInt) {
            Scr_AddInt(0);
            return true;
        }
        *rnglue::kDword = static_cast<std::uint32_t>(Scr_GetInt(2));
        Scr_AddInt(1);
    } else {
        Scr_AddString("unknown rng action");
    }
    return true;
}
