// botnav_peekstub_glue.inl -- server-message-pump hook (for botnav_plugin.cpp)
// ): a stub for the game image's PeekMessageA that answers
// 'no message' without asking Windows.
//
// WHY: at a display transition with a device change Windows holds any thread that asks it for messages, and a
// dedicated server asks about 17 times a frame (the user32 counter,: 88,111 PeekMessageA in 245 s, no
// GetMessage, so no message ever arrived). The engine's get-event 0x5cc730 pumps PeekMessageA whenever its event queue is
// empty; with FALSE back it finds the queue empty, as it always does in a windowless server, and goes on.
//
// ARMED only when BOTH hold, checked at a level's first frame (once per map generation):
//   * this process is a DEDICATED server, by its own command line (PEEKSTUB_DEDICATED(): the plugin's
//     dedicated_evidence(), '-dedicated' or '+set dedicated <not 0>');
//   * the switch file botnav/peekstub.on.<net_port> exists beside this DLL.
// Then, once per process, the user32 import slot named PeekMessageA in the game image (PEEKSTUB_MODULE(), 0x00400000)
// is pointed at stub_peek. Unarmed, nothing is touched and the real call is made.
//
// PRINTS THE INPUTS: 'peekstub ARMED -- <evidence>, switch file [...], slot PeekMessageA <old> -> <stub>' or 'peekstub
// NOT ARMED -- <why>' once, and each level second 'peekstub t <level ms> frames <n> calls <n> max_ms <int>' (the stub's
// own count plus worst single-frame QPC wall ms in that 1-sec bin).

#ifndef PEEKSTUB_MODULE
#define PEEKSTUB_MODULE() (reinterpret_cast<unsigned char*>(0x00400000))
#endif
#ifndef PEEKSTUB_LEVEL_TIME
#define PEEKSTUB_LEVEL_TIME() (*reinterpret_cast<const int*>(0x01C6D980))   // level.time (server-pacing.md)
#endif
#ifndef PEEKSTUB_DEDICATED
#define PEEKSTUB_DEDICATED() (dedicated_evidence())
#endif

namespace peekstub {
std::uint64_t g_checked = 0;
bool g_on = false;
bool g_patched = false;
bool g_said = false;
volatile long g_calls = 0;
int g_win_t0 = -1;
long g_frames = 0;
long long g_qpc_freq = 0;
long long g_last_qpc = 0;
long long g_max_frame_ms = 0;

long long qpc_now() {
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

long long qpc_freq() {
    if (g_qpc_freq <= 0) {
        LARGE_INTEGER f{};
        if (QueryPerformanceFrequency(&f) && f.QuadPart > 0) g_qpc_freq = f.QuadPart;
    }
    return g_qpc_freq;
}

BOOL WINAPI stub_peek(LPMSG, HWND, UINT, UINT, UINT) {
    InterlockedIncrement(&g_calls);
    return FALSE;                     // 'no message': the game's loop finds its event queue empty and goes on
}

std::string patch() {
    unsigned char* base = PEEKSTUB_MODULE();
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return "no MZ at the module base";
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return "no PE header";
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return "no import directory";
    for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
        if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), "user32.dll") != 0) continue;
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->FirstThunk);
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk
                                                                                              : imp->FirstThunk));
        for (int i = 0; iat[i].u1.Function; ++i) {
            if (names[i].u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
            const char* name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData)->Name;
            if (std::strcmp(name, "PeekMessageA") != 0) continue;
            const DWORD old_ptr = iat[i].u1.Function;
#ifndef PEEKSTUB_MUTANT_NO_PATCH   // peekstub_host.cpp only: a stub that never replaces the slot; the armed check FAILS
            DWORD old;
            VirtualProtect(&iat[i].u1.Function, 4, PAGE_READWRITE, &old);
            iat[i].u1.Function = static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(&stub_peek));
            VirtualProtect(&iat[i].u1.Function, 4, old, &old);
#endif
            char buf[96];
            std::snprintf(buf, sizeof(buf), "slot PeekMessageA 0x%08lx -> 0x%08lx", static_cast<unsigned long>(old_ptr),
                          static_cast<unsigned long>(reinterpret_cast<std::uintptr_t>(&stub_peek)));
            return std::string("OK ") + buf;
        }
        return "no PeekMessageA slot in user32's table";
    }
    return "no user32.dll import descriptor";
}

bool on() {
    if (g_checked != g_map_generation) {
        g_checked = g_map_generation;
        g_win_t0 = -1;                // level.time resets to 0 on map reload (Bot-Play playlists)
        g_frames = 0;
        g_last_qpc = 0;
        g_max_frame_ms = 0;
        if (g_map_generation == 0) return false;
        const std::string sw = dll_dir() + "botnav/peekstub.on." + std::to_string(net_port());
        if (GetFileAttributesA(sw.c_str()) == INVALID_FILE_ATTRIBUTES) return g_on;
        const std::string evidence = PEEKSTUB_DEDICATED();
        if (evidence.empty()) {
            if (!g_said) out_line("peekstub NOT ARMED -- the switch file is there but this process is not a dedicated server");
            g_said = true;
            return false;
        }
        if (!g_patched) {
            const std::string r = patch();
            if (r.rfind("OK ", 0) != 0) {
                if (!g_said) out_line("peekstub NOT ARMED -- " + r);
                g_said = true;
                return false;
            }
            g_patched = true;
            out_line("peekstub ARMED -- " + evidence + ", switch file [" + sw + "], " + r.substr(3));
        }
        g_on = true;
    }
    return g_on;
}

void frame() {
    if (!on()) return;
    ++g_frames;
    const long long now_qpc = qpc_now();
    const long long freq = qpc_freq();
    if (g_last_qpc > 0 && freq > 0 && now_qpc > g_last_qpc) {
        const long long dt_ms = ((now_qpc - g_last_qpc) * 1000LL + (freq / 2)) / freq;
        if (dt_ms > g_max_frame_ms) g_max_frame_ms = dt_ms;
    }
    g_last_qpc = now_qpc;
    const int t = PEEKSTUB_LEVEL_TIME();
    if (g_win_t0 < 0) g_win_t0 = t;
    if (t - g_win_t0 < 1000) return;
    out_line("peekstub t " + std::to_string(t) + " frames " + std::to_string(g_frames) + " calls " +
             std::to_string(InterlockedExchange(&g_calls, 0)) + " max_ms " + std::to_string(g_max_frame_ms));
    g_frames = 0;
    g_max_frame_ms = 0;
    g_win_t0 = t;
}
}  // namespace peekstub

void PLUTONIUM_CALLBACK cb_peekstub_frame_game() { peekstub::frame(); }
