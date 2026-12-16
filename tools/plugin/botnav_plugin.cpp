// botnav.dll -- the navigation plugin's core entry TU: Plutonium SDK lifecycle,
// engine prologue byte guards, script VM checked getters, cached dvar reader,
// buffered log writer, live glass reader, and botnav_op_v1/v2 dispatch hub.
//
// Modular TU layout (Part C):
//   /EHa engine-memory & SEH glue TUs:
//     botnav_plugin.cpp, botnav_eyes_glue.cpp, botnav_body_glue.cpp,
//     botnav_brain_glue.cpp, botnav_aux_glue.cpp
//   /EHsc pure-math TUs (zero SEH, zero Windows/engine headers):
//     botnav_poly_tu.cpp, botnav_belief_tu.cpp, botnav_body_tu.cpp, botnav_brain_tu.cpp

#include "botnav_plugin_api.hpp"

namespace botplug {

struct engine_fn {
    const char* name;
    std::uintptr_t va;
    unsigned char head[12];
};

const engine_fn kEngine[] = {
    {"Scr_GetNumParam", 0x0056AA10, {0xa1, 0x98, 0x4a, 0x0b, 0x02, 0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc}},
    {"Scr_GetInt",      0x0056A010, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x05, 0x98, 0x4a, 0x0b, 0x02, 0x73, 0x4a}},
    {"Scr_GetFloat",    0x0056A190, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x05, 0x98, 0x4a, 0x0b, 0x02, 0x73, 0x27}},
    {"Scr_GetVector",   0x0056A4D0, {0x8b, 0x44, 0x24, 0x04, 0x3b, 0x05, 0x98, 0x4a, 0x0b, 0x02, 0x73, 0x5e}},
    {"Scr_AddInt",      0x0056AA20, {0x83, 0x3d, 0x98, 0x4a, 0x0b, 0x02, 0x00, 0x74, 0x05, 0xe8, 0xe2, 0xe5}},
    {"Scr_AddString",   0x0056AC00, {0x83, 0x3d, 0x98, 0x4a, 0x0b, 0x02, 0x00, 0x74, 0x05, 0xe8, 0x02, 0xe4}},
    {"Scr_AddVector",   0x0056AD20, {0x83, 0x3d, 0x98, 0x4a, 0x0b, 0x02, 0x00, 0x74, 0x05, 0xe8, 0xe2, 0xe2}},
    {"Scr_MakeArray",   0x0056ADE0, {0x83, 0x3d, 0x98, 0x4a, 0x0b, 0x02, 0x00, 0x74, 0x05, 0xe8, 0x22, 0xe2}},
    {"Scr_AddArray",    0x0056AE30, {0xa1, 0x90, 0x4a, 0x0b, 0x02, 0xff, 0x0d, 0x94, 0x4a, 0x0b, 0x02, 0x83}},
    {"Dvar_GetString",  0x005BDE50, {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8, 0xe6, 0xfd, 0xff, 0xff, 0x85, 0xc0}},
    // Track 1A.3: standard cdecl wrapper of Dvar_FindVar (0x5bdc40), verified via eng.py disasm 0x5bdcc0
    {"Dvar_FindVar",    0x005BDCC0, {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8, 0x76, 0xff, 0xff, 0xff, 0x5f, 0xc3}},
    {"Scr_GetString",   0x0056A3D0, {0x8b, 0x44, 0x24, 0x04, 0x50, 0xe8, 0x26, 0xfe, 0xff, 0xff, 0x83, 0xc4}},
    // the polygon answers' floats (botnav_poly_glue.inl: read out of the stock cos builtin)
    {"Scr_AddFloat",    0x0056AA70, {0x83, 0x3d, 0x98, 0x4a, 0x0b, 0x02, 0x00, 0x74, 0x05, 0xe8, 0x92, 0xe5}},
    // gettime's handler: mov eax, [0x1C6D980] (level.time); push eax; call Scr_AddInt -- the plan budget's frame
    {"gettime",         0x00517E00, {0xa1, 0x80, 0xd9, 0xc6, 0x01, 0x50, 0xe8, 0x15, 0x2c, 0x05, 0x00, 0x59}},
    // botnav_sees (botnav_sight_glue.inl): the two engine traces sighttracepassed and bullettrace
    // call, read from their handlers 0x51BF50 and 0x51BC90, and the surface-type name bullettrace reports
    {"sight_trace",     0x0050D080, {0x8b, 0x44, 0x24, 0x18, 0x8b, 0x4c, 0x24, 0x14, 0x8b, 0x54, 0x24, 0x10}},
    {"bullet_trace",       0x0050CFB0, {0x8b, 0x44, 0x24, 0x10, 0x83, 0xec, 0x0c, 0x50, 0x8d, 0x4c, 0x24, 0x04}},
    {"surface_name",       0x005C4750, {0x8b, 0x44, 0x24, 0x04, 0x8d, 0x48, 0xff, 0x83, 0xf9, 0x1d, 0x77, 0x0b}},
    // live client standing max walk & sprint speed for speed-aware A*
    {"weapon_move_scale",  0x004321F0, {0x8b, 0x4c, 0x24, 0x04, 0x53, 0x8b, 0x5c, 0x24, 0x0c, 0x56, 0x57, 0x84}},
    {"pm_sprint_time_max", 0x0041BA70, {0x56, 0x8b, 0x74, 0x24, 0x08, 0x85, 0xf6, 0x74, 0x13, 0xf7, 0x86, 0x74}},
    // Native Eyes (6da5 verified prologues)
    {"dobj_world_tag_pos", 0x0052E3D0, {0x8b, 0x44, 0x24, 0x08, 0x83, 0xec, 0x30, 0x53, 0x56, 0x8b, 0x74, 0x24}},
    {"com_server_dobj",    0x00556A70, {0x8b, 0x4c, 0x24, 0x04, 0x81, 0xe9, 0x28, 0x6e, 0xa6, 0x01, 0xb8, 0xf3}},
    {"sl_find_string",     0x00564560, {0x8b, 0x54, 0x24, 0x04, 0x8b, 0xc2, 0x56, 0x8d, 0x70, 0x01, 0x8d, 0x9b}},
    {"eye_origin_bob",     0x0041C3F0, {0x83, 0xec, 0x10, 0x56, 0x8b, 0x74, 0x24, 0x1c, 0x57, 0x8b, 0x7c, 0x24}},
};

plutonium::sdk::iinterface* g_iface = nullptr;
HMODULE g_module = nullptr;
bool g_armed = false;
bool g_served = false;
bool g_ready = false;          // armed AND every byte guard passed: the only state that answers
HANDLE g_out = INVALID_HANDLE_VALUE;
LARGE_INTEGER g_qpf = {};
LARGE_INTEGER g_t0 = {};

long g_bad_args = 0;           // calls refused for their shape

// ------------------------------------------------------------------ plumbing
long long micros() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (now.QuadPart - g_t0.QuadPart) * 1000000LL / g_qpf.QuadPart;
}

void log_info(const std::string& m) {
    if (g_iface) g_iface->logging()->info("[botnav] " + m);
}

// Track 1A.3: type-safe 0x5BDCC0 cached dvar reader (branches on dvar_t+0x08 type verified in 0x5bcba0:
// 0=bool, 1=float, 5=int, 6=enum, 7=string [+set/setdvar]; re-probes unregistered nullptr at 2 Hz).
struct FastDvarSlot {
    const char* name = nullptr;
    const void* dvar = nullptr;
    std::int32_t last_probe_ms = -100000;
};
constexpr std::size_t kFastDvarCap = 192u;
std::array<FastDvarSlot, kFastDvarCap> g_fast_dvars{};
std::size_t g_fast_dvar_count = 0u;

void fast_dvar_reset() noexcept {
    g_fast_dvar_count = 0u;
    for (auto& s : g_fast_dvars) s = FastDvarSlot{};
}

const void* fast_dvar_lookup(const char* name, std::int32_t now_ms) {
    if (!g_ready || !name || !name[0]) return nullptr;
    for (std::size_t i = 0u; i < g_fast_dvar_count; ++i) {
        auto& s = g_fast_dvars[i];
        if (s.name == name || std::strcmp(s.name, name) == 0) {
            if (!s.dvar && (now_ms < s.last_probe_ms || (now_ms - s.last_probe_ms) >= 500)) {
                s.last_probe_ms = now_ms;
                s.dvar = Dvar_FindVar(name);
            }
            return s.dvar;
        }
    }
    const void* p = Dvar_FindVar(name);
    if (g_fast_dvar_count < kFastDvarCap) {
        g_fast_dvars[g_fast_dvar_count++] = FastDvarSlot{name, p, now_ms};
    }
    return p;
}

bool seh_read_dvar_int(const void* dvar, int fallback, int* out) {
    __try {
        const auto* base = static_cast<const std::uint8_t*>(dvar);
        const std::uint8_t type = base[0x08u];
        if (type == 0u) {
            *out = (base[0x0Cu] != 0u) ? 1 : 0;
            return true;
        }
        if (type == 5u || type == 6u) {
            *out = *reinterpret_cast<const std::int32_t*>(base + 0x0Cu);
            return true;
        }
        if (type == 1u) {
            const float f = *reinterpret_cast<const float*>(base + 0x0Cu);
            *out = std::isfinite(f) ? static_cast<int>(f) : fallback;
            return true;
        }
        if (type == 7u) {
            const char* s = *reinterpret_cast<const char* const*>(base + 0x0Cu);
            if (!s || !s[0]) { *out = fallback; return true; }
            char* end = nullptr;
            const long v = std::strtol(s, &end, 10);
            *out = (end != s) ? static_cast<int>(v) : fallback;
            return true;
        }
        *out = fallback;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = fallback;
        return false;
    }
}

bool seh_read_dvar_float(const void* dvar, float fallback, float* out) {
    __try {
        const auto* base = static_cast<const std::uint8_t*>(dvar);
        const std::uint8_t type = base[0x08u];
        if (type == 1u) {
            const float f = *reinterpret_cast<const float*>(base + 0x0Cu);
            *out = std::isfinite(f) ? f : fallback;
            return true;
        }
        if (type == 5u || type == 6u) {
            *out = static_cast<float>(*reinterpret_cast<const std::int32_t*>(base + 0x0Cu));
            return true;
        }
        if (type == 0u) {
            *out = (base[0x0Cu] != 0u) ? 1.0f : 0.0f;
            return true;
        }
        if (type == 7u) {
            const char* s = *reinterpret_cast<const char* const*>(base + 0x0Cu);
            if (!s || !s[0]) { *out = fallback; return true; }
            char* end = nullptr;
            const float v = std::strtof(s, &end);
            *out = (end != s && std::isfinite(v)) ? v : fallback;
            return true;
        }
        *out = fallback;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = fallback;
        return false;
    }
}

int fast_dvar_int(const char* name, int fallback, std::int32_t now_ms) {
    const void* p = fast_dvar_lookup(name, now_ms);
    if (!p) return fallback;
    int v = fallback;
    seh_read_dvar_int(p, fallback, &v);
    return v;
}

float fast_dvar_float(const char* name, float fallback, std::int32_t now_ms) {
    const void* p = fast_dvar_lookup(name, now_ms);
    if (!p) return fallback;
    float v = fallback;
    seh_read_dvar_float(p, fallback, &v);
    return v;
}

// Track 1A.8: 8 KB write buffer for botnav_<pid>.log so out_line() avoids a Win32 WriteFile syscall per line.
constexpr std::size_t kOutBufCap = 8192u;
char g_out_buf[kOutBufCap] = {};
std::size_t g_out_len = 0u;

void flush_out() {
    if (g_out == INVALID_HANDLE_VALUE || g_out_len == 0u) return;
    DWORD written = 0;
    WriteFile(g_out, g_out_buf, static_cast<DWORD>(g_out_len), &written, nullptr);
    g_out_len = 0u;
}

void out_line(const std::string& s) {
    if (g_out == INVALID_HANDLE_VALUE) return;
    const std::size_t need = s.size() + 2u;
    if (need >= kOutBufCap) {
        flush_out();
        const std::string row = s + "\r\n";
        DWORD written = 0;
        WriteFile(g_out, row.data(), static_cast<DWORD>(row.size()), &written, nullptr);
        return;
    }
    if (g_out_len + need > kOutBufCap) flush_out();
    if (!s.empty()) {
        std::memcpy(g_out_buf + g_out_len, s.data(), s.size());
        g_out_len += s.size();
    }
    g_out_buf[g_out_len++] = '\r';
    g_out_buf[g_out_len++] = '\n';
}

void out_fmt(const char* fmt, ...) {
    char buf[640];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    out_line(buf);
}

void out_memory(const char* tag) {
    MEMORY_BASIC_INFORMATION mbi{};
    std::uintptr_t at = 0, largest = 0, free_total = 0, private_commit = 0;
    while (VirtualQuery(reinterpret_cast<const void*>(at), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        const std::uintptr_t size = mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            free_total += size;
            if (size > largest) largest = size;
        } else if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE) {
            private_commit += size;
        }
        const std::uintptr_t next = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + size;
        if (next <= at) break;
        at = next;
    }
    constexpr double kMiB = 1024.0 * 1024.0;
    out_fmt("ground memory %s: largest free block %.1f MiB, free %.1f MiB, private committed %.1f MiB, top %.0f MiB",
            tag, largest / kMiB, free_total / kMiB, private_commit / kMiB, at / kMiB);
}

std::string dll_dir() {
    char path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameA(g_module, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::string();
    std::string s(path, n);
    const auto cut = s.find_last_of("\\/");
    if (cut == std::string::npos) return std::string();
    return s.substr(0, cut + 1);
}

bool safe_name(const std::string& s) {
    return botnav::poly::is_safe_map_name(s);
}

namespace {
std::string g_resolved_map_name;
botnav::poly::MapDataDir g_resolved_map_dir{};
}  // namespace

const botnav::poly::MapDataDir& resolve_map_data_dir(const std::string& mapname) {
    g_resolved_map_name = mapname;
    // Copy each Dvar_GetString result immediately because the engine returns a shared static buffer.
    const char* nd_raw = Dvar_GetString("bots_nav_dir", "");
    const std::string nav_dir = nd_raw ? nd_raw : "";
    const char* fh_raw = Dvar_GetString("fs_homepath", "");
    const std::string fs_home = fh_raw ? fh_raw : "";
    const char* fb_raw = Dvar_GetString("fs_basepath", "");
    const std::string fs_base = fb_raw ? fb_raw : "";
    g_resolved_map_dir = botnav::poly::resolve_map_data_dir(
        mapname, nav_dir, fs_home, fs_base, dll_dir(),
        [](const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; });
    return g_resolved_map_dir;
}

const botnav::poly::MapDataDir& map_data_dir_for(const std::string& mapname) {
    if (!mapname.empty() && mapname == g_resolved_map_name && !g_resolved_map_dir.dir.empty()) {
        return g_resolved_map_dir;
    }
    return resolve_map_data_dir(mapname);
}

int net_port() {
    const char* cl = GetCommandLineA();
    if (!cl) return 0;
    const char* p = std::strstr(cl, "net_port");
    if (!p) return 0;
    p += 8;
    while (*p == ' ' || *p == '\t' || *p == '"') ++p;
    int v = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); ++p; }
    return v;
}

std::string dedicated_evidence() {
    const char* cl = GetCommandLineA();
    if (!cl) return "";
    std::vector<std::string> words;
    std::string cur;
    for (const char* p = cl;; ++p) {
        const char c = *p;
        if (c == ' ' || c == '\t' || c == '\0') {
            if (!cur.empty()) words.push_back(cur);
            cur.clear();
            if (c == '\0') break;
        } else if (c != '"') {
            cur.push_back(c);
        }
    }
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (words[i] == "-dedicated") return "-dedicated";
        if (words[i] == "+set" && i + 2 < words.size() && words[i + 1] == "dedicated") {
            const std::string& v = words[i + 2];
            const bool digits = !v.empty() && v.find_first_not_of("0123456789") == std::string::npos;
            if (digits && v.find_first_not_of('0') != std::string::npos) return "+set dedicated " + v;
        }
    }
    return "";
}

bool read_bytes(std::uintptr_t a, unsigned char* out, std::size_t n) {
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Engine/hardware headless dedicated-server proof (mirrors bottickfix.cpp dedicated_test()):
// Unconditionally refuses any game client (D3D object/device, window, sound driver, or uncut
// renderer/sound entrypoints) regardless of command-line flags or marker files.
bool dedicated_hardware_ok(std::string* out_failed) {
    constexpr std::uintptr_t kD3dPtr      = 0x05FC0C24;
    constexpr std::uintptr_t kD3dDevPtr   = 0x05FC0C28;
    constexpr std::uintptr_t kWindowA     = 0x05AA3170;
    constexpr std::uintptr_t kWindowB     = 0x05AA305C;
    constexpr std::uintptr_t kSoundDriver = 0x05A91608;
    constexpr std::uintptr_t kRenderStart = 0x0048EEA0;
    constexpr std::uintptr_t kSoundStart  = 0x005C6F90;
    static constexpr unsigned char kCutRender[5] = {0xc3, 0x58, 0x69, 0xfb, 0x00};
    static constexpr unsigned char kCutSound[5]  = {0xc3, 0x58, 0x6d, 0x81, 0x00};

    std::uint32_t d3d = 0, dev = 0, wa = 0, wb = 0, snd = 0;
    unsigned char rb[5] = {}, sb[5] = {};
    const bool readable =
        read_bytes(kD3dPtr, reinterpret_cast<unsigned char*>(&d3d), 4) &&
        read_bytes(kD3dDevPtr, reinterpret_cast<unsigned char*>(&dev), 4) &&
        read_bytes(kWindowA, reinterpret_cast<unsigned char*>(&wa), 4) &&
        read_bytes(kWindowB, reinterpret_cast<unsigned char*>(&wb), 4) &&
        read_bytes(kSoundDriver, reinterpret_cast<unsigned char*>(&snd), 4) &&
        read_bytes(kRenderStart, rb, sizeof(rb)) &&
        read_bytes(kSoundStart, sb, sizeof(sb));
    std::string failed;
    auto add = [&](const char* why) {
        if (!failed.empty()) failed += "; ";
        failed += why;
    };
    if (!readable) add("dedicated check addresses unreadable");
    if (d3d != 0) add("Direct3D object held");
    if (dev != 0) add("Direct3D device held");
    if (wa != 0 || wb != 0) add("window held");
    if (snd != 0) add("sound driver held");
    if (readable && std::memcmp(rb, kCutRender, sizeof(rb)) != 0) add("renderer start not headless cut");
    if (readable && std::memcmp(sb, kCutSound, sizeof(sb)) != 0) add("sound start not headless cut");
    if (out_failed) *out_failed = failed;
    return failed.empty();
}

bool read_client_speed_cap(std::uint32_t entnum, double* out_walk, double* out_sprint) {
    if (!g_ready || entnum >= static_cast<std::uint32_t>(botnav::hal::GameTraits::kMaxClients) || !out_walk || !out_sprint) return false;
    __try {
        const std::uintptr_t ent = botnav::common::kGEntitiesAddr +
                                   static_cast<std::uintptr_t>(entnum) * botnav::common::kGEntityStride;
        const std::uintptr_t cl = *reinterpret_cast<const std::uintptr_t*>(ent + botnav::common::kGEntityClient);
        if (cl == 0u) return false;
        const std::int32_t connected = *reinterpret_cast<const std::int32_t*>(cl + 0x3338u);
        if (connected != 2) return false;
        const std::int32_t base_i = *reinterpret_cast<const std::int32_t*>(cl + 0x5cu);
        if (base_i <= 0 || base_i > 2000) return false;
        const double base_speed = static_cast<double>(base_i);

        float script_scale_f = *reinterpret_cast<const float*>(cl + 0x33bcu);
        if (!(script_scale_f > 0.0f && script_scale_f <= 10.0f)) {
            script_scale_f = *reinterpret_cast<const float*>(cl + 0x228u);
        }
        const double script_scale = (script_scale_f > 0.0f && script_scale_f <= 10.0f)
                                        ? static_cast<double>(script_scale_f) : 1.0;

        const std::uint32_t weapon = *reinterpret_cast<const std::uint32_t*>(cl + 0x370u);
        const std::uint32_t weap_id = weapon & 0xffu;
        const std::uint32_t alt_mode = (*reinterpret_cast<const std::uint32_t*>(cl + 0x374u) >> 15) & 1u;
        void* const* const weap_defs = reinterpret_cast<void* const*>(botnav::common::kWeapDefsAddr);
        void* const* const weap_complete = reinterpret_cast<void* const*>(botnav::common::kWeapCompleteAddr);
        const bool have_weap = (weap_id != 0u) && (weap_defs[weap_id] != nullptr) &&
                               (alt_mode == 0u || (weap_complete[weap_id] != nullptr &&
                                                   *reinterpret_cast<void* const*>(weap_complete[weap_id]) != nullptr));

        double weapon_scale = 1.0;
        if (have_weap) {
            float wm = 1.0f, wa = 1.0f;
            Weapon_MoveScale(weapon, alt_mode, &wm, &wa);
            if (wm > 0.0f && wm <= 10.0f) weapon_scale = static_cast<double>(wm);
        }

        const double max_walk = base_speed * weapon_scale * script_scale;
        if (!(max_walk > 0.0)) return false;

        const std::uint32_t pm_flags = *reinterpret_cast<const std::uint32_t*>(cl + 0x0cu);
        bool sprint_ok = (pm_flags & 0x20000u) == 0u;
        if (sprint_ok && have_weap) {
            sprint_ok = (PM_SprintTimeMax(reinterpret_cast<const void*>(cl)) > 0);
        }
        *out_walk = max_walk;
        *out_sprint = sprint_ok ? (max_walk * 1.5) : max_walk;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool guards_pass() {
    bool ok = true;
    for (const auto& f : kEngine) {
        unsigned char got[12] = {};
        const bool readable = read_bytes(f.va, got, sizeof(got));
        const bool same = readable && std::memcmp(got, f.head, sizeof(got)) == 0;
        const bool detoured = readable && !same && got[0] == 0xE9 &&
                              std::memcmp(got + 5, f.head + 5, sizeof(got) - 5) == 0;
        std::int32_t rel = 0;
        std::memcpy(&rel, got + 1, 4);
        char buf[240];
        std::snprintf(buf, sizeof(buf),
                      "guard %s 0x%08x %s [%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x] jmp 0x%08x",
                      f.name, static_cast<unsigned>(f.va),
                      same ? "OK" : detoured ? "DETOURED" : (readable ? "MISMATCH" : "UNREADABLE"),
                      got[0], got[1], got[2], got[3], got[4], got[5],
                      got[6], got[7], got[8], got[9], got[10], got[11],
                      detoured ? static_cast<unsigned>(f.va + 5 + rel) : 0u);
        out_line(buf);
        if (!same && !detoured) { log_info(buf); ok = false; }
    }
    return ok;
}

// ------------------------------------------------------- arguments, checked (routed through EngineHAL)
unsigned nparams() {
    return botnav::hal::scr_num_params();
}

std::uint32_t arg_type(unsigned i) {
    return botnav::hal::scr_arg_type(i);
}

bool arg_given(unsigned i) {
    return i < nparams() && arg_type(i) != 0;
}

void bad_args(const char* fn, unsigned i) {
    if (InterlockedIncrement(&g_bad_args) <= 20) {
        out_fmt("badargs %s arg %u of %u type %u", fn, i, nparams(), i < nparams() ? arg_type(i) : 99u);
    }
}

bool arg_num(const char* fn, unsigned i, float* out) {
    if (i >= nparams() || (arg_type(i) != kTypeInt && arg_type(i) != kTypeFloat)) { bad_args(fn, i); return false; }
    *out = Scr_GetFloat(i);
    return true;
}

bool arg_int(const char* fn, unsigned i, int* out) {
    if (i >= nparams()) { bad_args(fn, i); return false; }
    if (arg_type(i) == kTypeInt) { *out = Scr_GetInt(i); return true; }
    if (arg_type(i) == kTypeFloat) { *out = static_cast<int>(Scr_GetFloat(i)); return true; }
    bad_args(fn, i);
    return false;
}

bool arg_vec(const char* fn, unsigned i, Vec3* out) {
    if (i >= nparams() || arg_type(i) != kTypeVector) { bad_args(fn, i); return false; }
    float v[3] = {0, 0, 0};
    Scr_GetVector(i, v);
    out->x = v[0]; out->y = v[1]; out->z = v[2];
    return true;
}

const char* arg_cstr(const char* fn, unsigned i, std::size_t* out_len) {
    if (i >= nparams() || arg_type(i) != kTypeString) { bad_args(fn, i); return nullptr; }
    const char* s = Scr_GetString(i);
    if (!s) { bad_args(fn, i); return nullptr; }
    if (out_len) *out_len = strnlen(s, 256);
    return s;
}

bool arg_str(const char* fn, unsigned i, std::string* out) {
    std::size_t len = 0u;
    const char* s = arg_cstr(fn, i, &len);
    if (!s) return false;
    out->assign(s, len);
    return true;
}

void add_vec(const Vec3& p) {
    const float v[3] = {p.x, p.y, p.z};
    Scr_AddVector(v);
}

// ------------------------------------------------------------------ live glass
static_assert(botnav::glass_live::kMaxPieces == static_cast<std::size_t>(botnav::kMaxGlassPieces),
              "the live glass reader and the route search must size the broken set alike");
botnav::glass_live::State g_glass;
long long g_glass_at = -1000000;
std::string g_glass_said;
bool g_glass_prev_valid = false;
bool g_glass_prev_known = false;
std::uint32_t g_glass_prev_count = 0u;
std::uint32_t g_glass_prev_thresh = 0u;
std::bitset<botnav::glass_live::kMaxPieces> g_glass_prev_broken{};

bool glass_engine_read(std::uint32_t a, void* out, std::size_t n) {
    if (a < 0x10000 || !n || n > botnav::glass_live::kMaxPieces * botnav::glass_live::kStride ||
        std::uint64_t(a) + n > 0x80000000ull)
        return false;
    MEMORY_BASIC_INFORMATION mb{};
    if (VirtualQuery(reinterpret_cast<const void*>(std::uintptr_t(a)), &mb, sizeof(mb)) != sizeof(mb)) return false;
    const auto start = reinterpret_cast<std::uintptr_t>(mb.BaseAddress);
    const unsigned pr = mb.Protect & 0xff;
    const bool readable = pr == PAGE_READONLY || pr == PAGE_READWRITE || pr == PAGE_WRITECOPY ||
                          pr == PAGE_EXECUTE_READ || pr == PAGE_EXECUTE_READWRITE || pr == PAGE_EXECUTE_WRITECOPY;
    if (mb.State != MEM_COMMIT || (mb.Protect & PAGE_GUARD) || !readable || start > a ||
        std::uint64_t(start) + mb.RegionSize < std::uint64_t(a) + n)
        return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(std::uintptr_t(a)), n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

const botnav::glass_live::State& glass_now() {
    const long long now = micros();
    if (now - g_glass_at < 50000) return g_glass;
    g_glass_at = now;
    g_glass = botnav::glass_live::decode(glass_engine_read);
    const bool changed = !g_glass_prev_valid ||
                         g_glass.known != g_glass_prev_known ||
                         g_glass.count != g_glass_prev_count ||
                         g_glass.threshold != g_glass_prev_thresh ||
                         g_glass.broken != g_glass_prev_broken;
    if (!changed) return g_glass;
    g_glass_prev_valid = true;
    g_glass_prev_known = g_glass.known;
    g_glass_prev_count = g_glass.count;
    g_glass_prev_thresh = g_glass.threshold;
    g_glass_prev_broken = g_glass.broken;

    char pieces[432];
    std::size_t plen = 0u;
    for (std::size_t p = 0; p < botnav::glass_live::kMaxPieces && plen < 400u; ++p) {
        if (!g_glass.broken.test(p)) continue;
        const int w = std::snprintf(pieces + plen, sizeof(pieces) - plen, plen ? " %zu" : "%zu", p);
        if (w > 0) plen += static_cast<std::size_t>(w);
    }
    pieces[plen] = '\0';
    char said[640];
    std::snprintf(said, sizeof(said), "glass live known %d count %u threshold %u broken %d pieces [%s] why %s",
                  int(g_glass.known), g_glass.count, g_glass.threshold, g_glass.broken_count, pieces,
                  g_glass.known ? "-" : g_glass.why.c_str());
    if (g_glass_said != said) {
        g_glass_said = said;
        out_line(said);
    }
    return g_glass;
}

bool glass_live_on() {
    const char* v = Dvar_GetString("bots_nav_glass_live", "1");
    return !(v && std::strcmp(v, "0") == 0);
}

bool g_frame_cost_on = false;
botframe::Counter g_frame_cost{};

void frame_cost_add(long long us) {
    if (g_frame_cost_on) g_frame_cost.add(level_time(), us);
}

#include "iw5_trace_glue.inl"

// --------------------------------------------------- retired .nav grid no-ops
void PLUTONIUM_CALLBACK fn_flood_begin() {}
void PLUTONIUM_CALLBACK fn_flood_seed() {}
void PLUTONIUM_CALLBACK fn_flood_next() {
    if (!g_ready) return;
    if (nparams()) trace_dispatch();
}
void PLUTONIUM_CALLBACK fn_flood_put() {}
void PLUTONIUM_CALLBACK fn_flood_stats() {}
void PLUTONIUM_CALLBACK fn_link() {}
void PLUTONIUM_CALLBACK fn_link_stamp() {}
void PLUTONIUM_CALLBACK fn_flood_save() {}
void PLUTONIUM_CALLBACK fn_route() {}

void PLUTONIUM_CALLBACK fn_glass() {
    if (!g_ready) return;
    int p = -1;
    if (!arg_int("glass", 0, &p)) return;
    g_glass_at = -1000000;
    const auto& g = glass_now();
    const bool in = g.known && p >= 0 &&
                    p < static_cast<int>(std::min<std::uint32_t>(g.count, botnav::glass_live::kMaxPieces));
    Scr_MakeArray();
    Scr_AddInt(g.known ? 1 : 0);
    Scr_AddArray();
    Scr_AddInt(in ? (g.broken.test(static_cast<std::size_t>(p)) ? 1 : 0) : -1);
    Scr_AddArray();
    Scr_AddInt(in ? static_cast<int>(g.word[static_cast<std::size_t>(p)]) : -1);
    Scr_AddArray();
    Scr_AddInt(g.broken_count);
    Scr_AddArray();
    Scr_AddInt(static_cast<int>(g.count));
    Scr_AddArray();
    Scr_AddInt(static_cast<int>(g.threshold));
    Scr_AddArray();
}

void PLUTONIUM_CALLBACK fn_scriptmem() {
    if (!g_ready) return;
    std::string tag;
    if (!arg_str("scriptmem", 0, &tag)) return;
    const auto s = botnav::mtpool::decode(glass_engine_read);
    std::string line = "scriptmem tag " + tag + " known " + std::to_string(int(s.known));
    if (s.known) {
        line += " free_units " + std::to_string(s.free_units) + " aligned";
        for (int c = 0; c < botnav::mtpool::kClasses; ++c)
            line += " " + std::to_string(1u << c) + ":" + std::to_string(s.aligned[static_cast<std::size_t>(c)]);
        line += " runs " + s.runs + " why -";
    } else {
        line += " why " + s.why;
    }
    out_line(line);
}

void PLUTONIUM_CALLBACK fn_glass_stack() {}
void PLUTONIUM_CALLBACK fn_route_clear() {}
void PLUTONIUM_CALLBACK fn_route_nodes() {}
void PLUTONIUM_CALLBACK fn_route_kinds() {}
void PLUTONIUM_CALLBACK fn_info() {}

// ------------------------------------------------------------- map start, log
void PLUTONIUM_CALLBACK cb_game_init(int, int) {
    if (!g_ready) return;
    std::string hw_fail;
    if (!dedicated_hardware_ok(&hw_fail)) {
        g_ready = false;
        log_info("DISARMED: dedicated-server check no longer holds (" + hw_fail + ")");
        out_line("state disarmed notdedicated");
        flush_out();
        return;
    }
    fast_dvar_reset();
    g_glass_prev_valid = false;
    trace_reset("map-init");
    dbglue::reset_s2_runtime_stores();
    trace_loadout_on_map_init();
    botnav_poly_level_start();
    botnav_sight_level_start();
    const char* m = Dvar_GetString("mapname", "");
    const std::string map = m ? m : "";
    trace_s4_on_map_init(map);
    trace_eyes_on_map_init(map);
    trace_btz_on_map_init(map);
    trace_btc1_on_map_init(map);
    trace_bsk1_on_map_init(map);
    trace_record_on_map_init(map);
    trace_belief_on_map_init(map);
    trace_stuck_on_map_init(map);
    trace_box_on_map_init(map);
    trace_body_on_map_init(map);
    trace_brain_on_map_init(map);
    trace_jump_bench_on_map_init(map);
}

plutonium::sdk::interfaces::scheduler::evaluation PLUTONIUM_CALLBACK log_tick() {
    flush_out();
    return plutonium::sdk::interfaces::scheduler::reschedule;
}

void PLUTONIUM_CALLBACK cb_served() {
    if (g_served) return;
    g_served = true;
    out_line("state served");
    log_info("SERVED -- Plutonium called this plugin back (on_after_dvar_init): its services are live "
             "in this process");
}

void PLUTONIUM_CALLBACK cb_player_reset_all(unsigned int client_num) {
    cb_s4_player_reset(client_num);
    if (g_ready) {
        trace_eyes_on_player_reset(client_num);
        trace_belief_on_player_reset(client_num);
        trace_body_on_player_reset(client_num);
        trace_brain_on_player_reset(client_num);
    }
}

class botnav_plugin final : public plutonium::sdk::plugin {
public:
    const char* plugin_name() override { return "botnav"; }

    bool is_game_supported(plutonium::sdk::game game) override {
        return game == plutonium::sdk::game::iw5;
    }

    void on_startup(plutonium::sdk::iinterface* iface, plutonium::sdk::game) override {
        g_iface = iface;
        QueryPerformanceFrequency(&g_qpf);
        QueryPerformanceCounter(&g_t0);

        auto* gsc = iface->gsc();
        gsc->register_function("botnav_flood_begin", fn_flood_begin);
        gsc->register_function("botnav_flood_seed", fn_flood_seed);
        gsc->register_function("botnav_flood_next", fn_flood_next);
        gsc->register_function("botnav_flood_put", fn_flood_put);
        gsc->register_function("botnav_flood_stats", fn_flood_stats);
        gsc->register_function("botnav_flood_save", fn_flood_save);
        gsc->register_function("botnav_route", fn_route);
        gsc->register_function("botnav_route_clear", fn_route_clear);
        gsc->register_function("botnav_route_nodes", fn_route_nodes);
        gsc->register_function("botnav_info", fn_info);
        gsc->register_function("botnav_link", fn_link);
        gsc->register_function("botnav_link_stamp", fn_link_stamp);
        gsc->register_function("botnav_route_kinds", fn_route_kinds);
        gsc->register_function("botnav_glass", fn_glass);
        gsc->register_function("botnav_glass_stack", fn_glass_stack);
        gsc->register_function("botnav_scriptmem", fn_scriptmem);
        botnav_poly_register(gsc);
        botnav_sight_register(gsc);

        const std::string calls = std::to_string(kRegistered) + " register calls made";
        const std::string dir = dll_dir();
        const int port = net_port();
        const std::string sw = dir + "botnav.on." + std::to_string(port);
        const std::string ded_marker = dir + "botnav.dedicated";
        const bool have_port_switch = !dir.empty() && port != 0 &&
                                      GetFileAttributesA(sw.c_str()) != INVALID_FILE_ATTRIBUTES;
        const bool have_ded_marker = !dir.empty() &&
                                     GetFileAttributesA(ded_marker.c_str()) != INVALID_FILE_ATTRIBUTES;
        if (!have_port_switch && !have_ded_marker) {
            log_info(std::string("NOT ARMED: no switch file [") +
                     (dir.empty() ? "<path unavailable>" : sw) +
                     "]; " + calls + "; every builtin returns undefined; no file read or written");
            return;
        }
        const std::string active_sw = have_port_switch ? sw : ded_marker;

        // Silent by default in release dedicated mode (botnav.dedicated without lab log opt-in).
        char env_log[8] = {};
        const bool env_log_on = (GetEnvironmentVariableA("BOTNAV_LOG", env_log, sizeof(env_log)) == 1u &&
                                 env_log[0] == '1');
        const bool opt_log_file = !dir.empty() &&
                                  GetFileAttributesA((dir + "botnav.log").c_str()) != INVALID_FILE_ATTRIBUTES;
        const bool want_log = have_port_switch || opt_log_file || env_log_on;

        char name[MAX_PATH] = {};
        const auto module = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr));
        if (want_log) {
            std::snprintf(name, sizeof(name), "%sbotnav_%u.log", dir.c_str(),
                          static_cast<unsigned>(GetCurrentProcessId()));
            g_out = CreateFileA(name, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
            if (g_out != INVALID_HANDLE_VALUE) {
                out_fmt("# botnav pid %u port %d base 0x%08x sdk %u file version %u rule %u",
                        static_cast<unsigned>(GetCurrentProcessId()), port, static_cast<unsigned>(module),
                        this->plugin_version(), botnav::kFileVersion, botnav::kRuleVersion);
            }
        }

        const std::string cmd_dedicated = dedicated_evidence();
        std::string dedicated = cmd_dedicated;
        if (dedicated.empty() && have_ded_marker) {
            dedicated = "marker:botnav.dedicated";
        }
        if (dedicated.empty()) {
            log_info(std::string("NOT ARMED: this process was not started as a dedicated server (looked for ") +
                     "\"-dedicated\" and \"+set dedicated <not 0>\" on its command line, found neither). In a "
                     "game client Plutonium takes nothing a plugin registers: do not place the adapter. "
                     "Switch file found: [" + active_sw + "]; " + calls + "; every builtin returns undefined");
            out_line("state notarmed notdedicated");
            flush_out();
            return;
        }
        g_armed = true;
        log_info(std::string("ARMED -- switch file tested: [") + active_sw + "]; started as a dedicated server: [" +
                 dedicated + "]; " + calls);

        iface->callbacks()->on_after_dvar_init(cb_served);

        if (want_log) {
            if (g_out == INVALID_HANDLE_VALUE) {
                log_info(std::string("NOT READY: cannot open [") + name + "]; every builtin returns undefined");
                return;
            }
            log_info(std::string("log: [") + name + "]");
        }
        if (module != kPreferredBase) {
            log_info("NOT READY: image is relocated; every builtin returns undefined");
            out_line("state notready relocated");
            flush_out();
            return;
        }
        if (!guards_pass()) {
            log_info("NOT READY: an engine function does not match the disassembly; "
                     "every builtin returns undefined");
            out_line("state notready guards");
            flush_out();
            return;
        }
        const auto guard = botnav::hal::evaluate_host_guard();
        if (!guard.allow_arm) {
            log_info("NOT READY: host guard refused (" + guard.reason + "); every builtin returns undefined");
            out_line("state notready notdedicated");
            flush_out();
            return;
        }
        g_ready = true;
        out_line("state ready");
        flush_out();
        log_info("READY -- the engine's functions match; SERVED will say whether Plutonium is listening");

        iface->callbacks()->on_game_init(cb_game_init);
        iface->callbacks()->on_scripts_execute(cb_trace_scripts);
        iface->callbacks()->on_game_shutdown(cb_trace_shutdown);
        iface->callbacks()->on_player_connect(cb_player_reset_all);
        iface->callbacks()->on_player_disconnect(cb_player_reset_all);
        iface->scheduler()->every(log_tick, 5000, plutonium::sdk::interfaces::scheduler::game);
        iface->scheduler()->on_frame(cb_peekstub_frame_game, plutonium::sdk::interfaces::scheduler::game);
    }

    void on_shutdown() override {
        trace_reset("plugin-shutdown");
        trace_s4_on_plugin_shutdown();
        trace_jump_bench_on_shutdown();
        trace_brain_on_shutdown();
        trace_body_on_shutdown();
        trace_stuck_on_shutdown();
        trace_box_on_shutdown();
        trace_eyes_on_shutdown();
        trace_belief_on_shutdown();
        trace_record_on_shutdown();
        trace_bsk1_on_shutdown();
        trace_btc1_on_shutdown();
        trace_btz_on_shutdown();
        dbglue::reset_s2_runtime_stores();
        out_fmt("shutdown routes 0 found 0 total_us 0 worst_us 0 refused %ld", g_bad_args);
        flush_out();
        if (g_out != INVALID_HANDLE_VALUE) {
            CloseHandle(g_out);
            g_out = INVALID_HANDLE_VALUE;
        }
        g_ready = false;
        g_iface = nullptr;
    }
};

botnav_plugin g_plugin;

}  // namespace botplug

#ifndef BOTNAV_GAME_T4
#include "games/iw5/iw5_hal.inl"
#include "games/iw5/iw5_host_guard.inl"
#endif

PLUTONIUM_API plutonium::sdk::plugin* PLUTONIUM_CALLBACK on_initialize() {
    return &botplug::g_plugin;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        botplug::g_module = module;
    }
    return TRUE;
}
