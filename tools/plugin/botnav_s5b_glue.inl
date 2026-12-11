// botnav_s5b_glue.inl -- Stage S5b Option A live IW5 DB3 glue over botnav_op_v1.
// Included inside botnav_plugin.cpp anonymous namespace (mirrors botnav_fastmove_glue.inl).
// Zero loose _missions.gsc bytecode, zero stock script overrides, 100% fail-closed.
//
// Ops (both fit do_botnav_op_v1(op, a, b, c)):
//   "s5b_init_v1", ::init, ::monitortacinsertionsdestroyed, ::monitorfinalstandsurvival -> 1|0
//   "s5b_reap_v1", entnum -> count of reaped threads (connect-only one-shot latched per bot)
// (botnav_s5b_reaper.hpp is included at global scope in botnav_plugin.cpp)

namespace s5bglue {

constexpr std::uintptr_t kParentTable     = 0x01E72180;
constexpr std::uintptr_t kTimeArrayId     = 0x0208E194;
constexpr std::uintptr_t kPauseArrayId    = 0x0208E198;
constexpr std::uintptr_t kNotifyArrayId   = 0x0208E19C;
constexpr std::uintptr_t kObjNotifyId     = 0x0208E1A0;
constexpr std::uint32_t  kTypeFunction    = 9;
constexpr int            kAssetScriptFile = 0x27;

struct Anchor {
    const char* name;
    std::uintptr_t va;
    unsigned char head[12];
};

// Exact 12-byte DB3 prologues read directly from iw5mp.exe via tools/re/eng.py disasm.
constexpr Anchor kAnchors[] = {
    {"DB_FindXAssetHeader", 0x004CA620, {0x51, 0x53, 0x8b, 0x1d, 0xf8, 0x01, 0x7e, 0x00, 0x55, 0x56, 0x57, 0x8b}},
    {"FindEntityId",        0x00565D30, {0x8b, 0x44, 0x24, 0x08, 0x8b, 0x4c, 0x24, 0x04, 0x56, 0x8d, 0x04, 0x40}},
    {"FindVariable",        0x005651F0, {0x8b, 0x4c, 0x24, 0x04, 0x8b, 0xc1, 0x6b, 0xc0, 0x65, 0x55, 0x56, 0x8b}},
    {"FindObjectVariable",  0x00565800, {0x8b, 0x44, 0x24, 0x08, 0x05, 0x00, 0x00, 0x01, 0x00, 0x89, 0x44, 0x24}},
    {"GetObject",           0x00565BD0, {0x8b, 0x44, 0x24, 0x04, 0x83, 0xe0, 0x01, 0x69, 0xc0, 0x00, 0xc8, 0x00}},
    {"GetVarValAddr",       0x00565900, {0x8b, 0x44, 0x24, 0x04, 0x83, 0xe0, 0x01, 0x69, 0xc0, 0x00, 0xc8, 0x00}},
    {"VM_TerminateTime",    0x005694D0, {0x53, 0x55, 0x56, 0x57, 0xe8, 0xf7, 0xbe, 0xff, 0xff, 0x57, 0x8b, 0xe8}},
    {"VM_TerminateNotify",  0x005695C0, {0x83, 0xec, 0x10, 0x53, 0x57, 0x56, 0xe8, 0x05, 0xbe, 0xff, 0xff, 0x0f}},
    {"VM_TerminateStack",   0x00569250, {0x83, 0xec, 0x10, 0x55, 0x0f, 0xb7, 0x6b, 0x08, 0x56, 0x57, 0x0f, 0xb7}},
    {"Scr_KillThread",      0x00568D50, {0x56, 0x8b, 0x74, 0x24, 0x08, 0x66, 0x83, 0x3c, 0xb5, 0x80, 0xa1, 0xeb}},
};

using db_find_asset_fn    = void*(__cdecl*)(int type, const char* name, int allow_create);
using find_entity_id_fn   = std::uint32_t(__cdecl*)(int entnum, int classnum);
using find_variable_fn    = std::uint32_t(__cdecl*)(std::uint32_t parent, std::uint32_t name);
using find_object_var_fn  = std::uint32_t(__cdecl*)(std::uint32_t parent, std::uint32_t id);
using get_object_fn       = std::uint32_t(__cdecl*)(std::uint32_t parent, std::uint32_t child);
using get_var_val_addr_fn = void*(__cdecl*)(std::uint32_t parent, std::uint32_t child);

const auto DB_FindXAssetHeader = reinterpret_cast<db_find_asset_fn>(0x004CA620);
const auto FindEntityId        = reinterpret_cast<find_entity_id_fn>(0x00565D30);
const auto FindVariable        = reinterpret_cast<find_variable_fn>(0x005651F0);
const auto FindObjectVariable  = reinterpret_cast<find_object_var_fn>(0x00565800);
const auto GetObject           = reinterpret_cast<get_object_fn>(0x00565BD0);
const auto GetVarValAddr       = reinterpret_cast<get_var_val_addr_fn>(0x00565900);

botnav::s5b::Bounds    g_bounds{};
botnav::s5b::ReapLatch g_latch{};
botnav::s5b::TiBounds  g_ti_bounds{};
std::uint32_t          g_gen = 0;
bool                   g_guards_checked = false;
bool                   g_guards_ok = false;

bool check_guards() {
    if (g_guards_checked) return g_guards_ok;
    g_guards_checked = true;
    for (const auto& a : kAnchors) {
        const auto* p = reinterpret_cast<const unsigned char*>(a.va);
        if (std::memcmp(p, a.head, sizeof(a.head)) != 0) {
            out_fmt("s5b guard REFUSED: %s at 0x%08x mismatch", a.name, static_cast<unsigned>(a.va));
            g_guards_ok = false;
            return false;
        }
    }
    g_guards_ok = true;
    return true;
}

bool read_func_arg(unsigned idx, std::uintptr_t* out_pc) {
    if (!out_pc) return false;
    const std::uint32_t n = *reinterpret_cast<const std::uint32_t*>(kVmInParams);
    if (idx >= n) return false;
    const auto* top = *reinterpret_cast<const vm_value* const*>(kVmTop);
    if (!top) return false;
    const vm_value& v = *(top - idx);
    if (v.type != kTypeFunction || v.raw == 0) return false;
    *out_pc = static_cast<std::uintptr_t>(v.raw);
    return true;
}

// Custom-register ABI trampolines (verified in eng.py disasm + independent reviewer 9b1116b3):
// 0x5694d0 (VM_TerminateTimeThread): EDI = waitThreadId (caller-clobbered), [esp+4] = rootThreadId.
__declspec(noinline) void call_terminate_time(std::uint32_t tid) {
    __asm {
        mov ecx, tid
        push ebx
        push esi
        push edi
        mov edi, ecx
        push edi
        mov eax, 0x005694D0
        call eax
        add esp, 4
        pop edi
        pop esi
        pop ebx
    }
}

// 0x5695c0 (VM_TerminateNotifyThread): ESI = waitThreadId, [esp+4] = rootThreadId.
__declspec(noinline) void call_terminate_notify(std::uint32_t tid) {
    __asm {
        mov ecx, tid
        push ebx
        push esi
        push edi
        mov esi, ecx
        push esi
        mov eax, 0x005695C0
        call eax
        add esp, 4
        pop edi
        pop esi
        pop ebx
    }
}

bool live_read_parent(void*, std::uint32_t oid,
                      std::uint8_t* out_type, std::uint16_t* out_self,
                      std::uint32_t* out_next) {
    const auto* entry = reinterpret_cast<const std::uint8_t*>(kParentTable + static_cast<std::uintptr_t>(oid) * 8u);
    std::uint16_t self_id = 0;
    std::uint32_t u = 0;
    std::memcpy(&self_id, entry + 2, sizeof(self_id));
    std::memcpy(&u, entry + 4, sizeof(u));
    *out_type = static_cast<std::uint8_t>(u & 0xFFu);
    *out_self = self_id;
    *out_next = u >> 8;
    return true;
}

const std::uint8_t* live_resolve_stack_buf(void*, std::uint32_t oid,
                                           std::uint8_t type, std::uint16_t self_id,
                                           std::uint32_t next_u,
                                           std::uint8_t* out_child_type) {
    *out_child_type = botnav::s5b::kTypeVarUndefined;
    if (type == botnav::s5b::kTypeTimeThread) {
        const std::uint32_t time_root = *reinterpret_cast<const std::uint32_t*>(kTimeArrayId);
        if (time_root == 0) return nullptr;
        const std::uint32_t time_var = FindVariable(time_root, next_u);
        if (time_var == 0) return nullptr;
        const std::uint32_t bucket = GetObject(time_root, time_var);
        if (bucket == 0) return nullptr;
        const std::uint32_t child = FindObjectVariable(bucket, oid);
        if (child == 0) return nullptr;
        const auto* val = reinterpret_cast<const std::uint8_t*>(GetVarValAddr(bucket, child));
        if (!val) return nullptr;
        *out_child_type = val[6];
        if (val[6] != botnav::s5b::kTypeStack) return nullptr;
        std::uint32_t ptr = 0;
        std::memcpy(&ptr, val, sizeof(ptr));
        return reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(ptr));
    }

    if (type == botnav::s5b::kTypeNotifyThread) {
        const std::uint32_t notify_str = next_u & 0xFFFFu;
        if (notify_str == 0) {
            const std::uint32_t obj_root = *reinterpret_cast<const std::uint32_t*>(kObjNotifyId);
            if (obj_root == 0) return nullptr;
            const std::uint32_t child = FindObjectVariable(obj_root, oid);
            if (child == 0) return nullptr;
            const auto* val = reinterpret_cast<const std::uint8_t*>(GetVarValAddr(obj_root, child));
            if (!val) return nullptr;
            *out_child_type = val[6];
            if (val[6] != botnav::s5b::kTypeStack) return nullptr;
            std::uint32_t ptr = 0;
            std::memcpy(&ptr, val, sizeof(ptr));
            return reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(ptr));
        }

        const std::uint32_t pause_root = *reinterpret_cast<const std::uint32_t*>(kPauseArrayId);
        const std::uint32_t notify_root = *reinterpret_cast<const std::uint32_t*>(kNotifyArrayId);
        if (pause_root == 0 || notify_root == 0) return nullptr;

        const std::uint32_t p_var = FindObjectVariable(pause_root, static_cast<std::uint32_t>(self_id));
        if (p_var == 0) return nullptr;
        const std::uint32_t p_obj = GetObject(pause_root, p_var);
        if (p_obj == 0) return nullptr;
        const std::uint32_t p_child = FindObjectVariable(p_obj, oid);
        if (p_child == 0) return nullptr;
        const auto* p_val = reinterpret_cast<const std::uint8_t*>(GetVarValAddr(p_obj, p_child));
        if (!p_val) return nullptr;
        std::uint32_t notify_obj = 0;
        std::memcpy(&notify_obj, p_val, sizeof(notify_obj));
        if (notify_obj == 0) return nullptr;

        const std::uint32_t n_obj_var = FindObjectVariable(notify_root, notify_obj);
        if (n_obj_var == 0) return nullptr;
        const std::uint32_t n_obj = GetObject(notify_root, n_obj_var);
        if (n_obj == 0) return nullptr;
        const std::uint32_t n_str_var = FindVariable(n_obj, notify_str);
        if (n_str_var == 0) return nullptr;
        const std::uint32_t n_list = GetObject(n_obj, n_str_var);
        if (n_list == 0) return nullptr;
        const std::uint32_t child = FindObjectVariable(n_list, oid);
        if (child == 0) return nullptr;
        const auto* val = reinterpret_cast<const std::uint8_t*>(GetVarValAddr(n_list, child));
        if (!val) return nullptr;
        *out_child_type = val[6];
        if (val[6] != botnav::s5b::kTypeStack) return nullptr;
        std::uint32_t ptr = 0;
        std::memcpy(&ptr, val, sizeof(ptr));
        return reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(ptr));
    }
    return nullptr;
}

void live_terminate_time(void*, std::uint32_t tid) { call_terminate_time(tid); }
void live_terminate_notify(void*, std::uint32_t tid) { call_terminate_notify(tid); }

bool try_arm_from_asset(const char* asset_name,
                        std::uintptr_t init_pc,
                        std::uintptr_t tac_pc,
                        std::uintptr_t after_tac_pc) {
    const auto* asset = reinterpret_cast<const std::uint8_t*>(
        DB_FindXAssetHeader(kAssetScriptFile, asset_name, 0));
    if (!asset) return false;
    std::uint32_t bytecode_len = 0;
    std::uint32_t bytecode_ptr = 0;
    std::memcpy(&bytecode_len, asset + 0x0c, sizeof(bytecode_len));
    std::memcpy(&bytecode_ptr, asset + 0x14, sizeof(bytecode_ptr));
    return botnav::s5b::arm_bounds(&g_bounds,
                                   static_cast<std::uintptr_t>(bytecode_ptr),
                                   bytecode_len, init_pc, tac_pc, after_tac_pc);
}

bool try_arm_ti_from_asset(const char* asset_name,
                           std::uintptr_t clear_pc,
                           std::uintptr_t next_pc) {
    const auto* asset = reinterpret_cast<const std::uint8_t*>(
        DB_FindXAssetHeader(kAssetScriptFile, asset_name, 0));
    if (!asset) return false;
    std::uint32_t bytecode_len = 0;
    std::uint32_t bytecode_ptr = 0;
    std::memcpy(&bytecode_len, asset + 0x0c, sizeof(bytecode_len));
    std::memcpy(&bytecode_ptr, asset + 0x14, sizeof(bytecode_ptr));
    return botnav::s5b::arm_ti_bounds(&g_ti_bounds,
                                      static_cast<std::uintptr_t>(bytecode_ptr),
                                      bytecode_len, clear_pc, next_pc);
}

}  // namespace s5bglue

void trace_s5b_reset(const char* why) {
    ++s5bglue::g_gen;
    s5bglue::g_bounds = botnav::s5b::Bounds{};
    s5bglue::g_ti_bounds = botnav::s5b::TiBounds{};
    s5bglue::g_latch.reset(s5bglue::g_gen);
    out_fmt("s5b reset why %s gen %u", why ? why : "-", static_cast<unsigned>(s5bglue::g_gen));
}

bool trace_s5b_dispatch(const std::string& op) {
    if (op == "s5b_init_v1") {
        s5bglue::g_bounds = botnav::s5b::Bounds{};
        if (!s5bglue::check_guards()) {
            Scr_AddInt(0);
            return true;
        }
        std::uintptr_t init_pc = 0, tac_pc = 0, after_tac_pc = 0;
        if (!s5bglue::read_func_arg(1, &init_pc) ||
            !s5bglue::read_func_arg(2, &tac_pc) ||
            !s5bglue::read_func_arg(3, &after_tac_pc)) {
            out_line("s5b init REFUSED: expected 3 type-9 function pointers");
            Scr_AddInt(0);
            return true;
        }
        const char* matched = nullptr;
        if (s5bglue::try_arm_from_asset("402", init_pc, tac_pc, after_tac_pc)) {
            matched = "402";
        } else if (s5bglue::try_arm_from_asset("maps/mp/gametypes/_missions", init_pc, tac_pc, after_tac_pc)) {
            matched = "maps/mp/gametypes/_missions";
        }
        if (matched && s5bglue::g_bounds.armed) {
            out_fmt("s5b init ARMED asset %s base 0x%08x end 0x%08x tac 0x%08x..0x%08x gen %u",
                    matched,
                    static_cast<unsigned>(s5bglue::g_bounds.base),
                    static_cast<unsigned>(s5bglue::g_bounds.end),
                    static_cast<unsigned>(s5bglue::g_bounds.tac_start),
                    static_cast<unsigned>(s5bglue::g_bounds.tac_end),
                    static_cast<unsigned>(s5bglue::g_gen));
            Scr_AddInt(1);
        } else {
            out_fmt("s5b init REFUSED: init 0x%08x tac 0x%08x after 0x%08x not in ScriptFile 402/_missions",
                    static_cast<unsigned>(init_pc),
                    static_cast<unsigned>(tac_pc),
                    static_cast<unsigned>(after_tac_pc));
            Scr_AddInt(0);
        }
        return true;
    }

    if (op == "s5b_reap_v1") {
        if (!s5bglue::g_bounds.armed || !s5bglue::g_guards_ok) {
            Scr_AddInt(0);
            return true;
        }
        if (nparams() < 2 || arg_type(1) != kTypeInt) {
            Scr_AddInt(0);
            return true;
        }
        const int ent = Scr_GetInt(1);
        if (ent < 0 || ent >= botnav::s5b::kMaxSlots) {
            Scr_AddInt(0);
            return true;
        }
        const std::uint32_t bot_oid = s5bglue::FindEntityId(ent, 0);
        if (bot_oid == 0) {
            Scr_AddInt(0);
            return true;
        }
        botnav::s5b::VmHooks vm{};
        vm.min_oid = 2;
        vm.max_oid = 0x9000;
        vm.max_stack_bytes = 65536;
        vm.read_parent = s5bglue::live_read_parent;
        vm.resolve_stack_buf = s5bglue::live_resolve_stack_buf;
        vm.terminate_time = s5bglue::live_terminate_time;
        vm.terminate_notify = s5bglue::live_terminate_notify;

        const auto res = botnav::s5b::scan_and_reap(
            s5bglue::g_bounds, &s5bglue::g_latch, ent, bot_oid, vm, nullptr);
        const int total = res.reaped_time + res.reaped_notify;
        out_fmt("s5b reap ent %d oid %u reaped %d (time %d notify %d) spared_tac %d non_stack %d other_pc %d latched %d",
                ent, static_cast<unsigned>(bot_oid), total,
                res.reaped_time, res.reaped_notify,
                res.skipped_tac, res.skipped_non_stack, res.skipped_other_pc,
                res.was_latched ? 1 : 0);
        Scr_AddInt(total);
        return true;
    }

    if (op == "s5b_ti_init_v1") {
        s5bglue::g_ti_bounds = botnav::s5b::TiBounds{};
        if (!s5bglue::check_guards()) {
            Scr_AddInt(0);
            return true;
        }
        std::uintptr_t clear_pc = 0, next_pc = 0;
        if (!s5bglue::read_func_arg(1, &clear_pc) ||
            !s5bglue::read_func_arg(2, &next_pc)) {
            out_line("s5b_ti init REFUSED: expected 2 type-9 function pointers");
            Scr_AddInt(0);
            return true;
        }
        const char* matched = nullptr;
        if (s5bglue::try_arm_ti_from_asset("847", clear_pc, next_pc)) {
            matched = "847";
        } else if (s5bglue::try_arm_ti_from_asset("maps/mp/perks/_perkfunctions", clear_pc, next_pc)) {
            matched = "maps/mp/perks/_perkfunctions";
        } else if (s5bglue::try_arm_ti_from_asset("maps/mp/perks/_perkfunctions.gsc", clear_pc, next_pc)) {
            matched = "maps/mp/perks/_perkfunctions.gsc";
        }
        if (matched && s5bglue::g_ti_bounds.armed) {
            out_fmt("s5b_ti init ARMED asset %s base 0x%08x end 0x%08x fn 0x%08x..0x%08x gen %u",
                    matched,
                    static_cast<unsigned>(s5bglue::g_ti_bounds.asset_base),
                    static_cast<unsigned>(s5bglue::g_ti_bounds.asset_end),
                    static_cast<unsigned>(s5bglue::g_ti_bounds.fn_start),
                    static_cast<unsigned>(s5bglue::g_ti_bounds.fn_end),
                    static_cast<unsigned>(s5bglue::g_gen));
            Scr_AddInt(1);
        } else {
            out_fmt("s5b_ti init REFUSED: clear 0x%08x next 0x%08x not in ScriptFile 847/_perkfunctions",
                    static_cast<unsigned>(clear_pc),
                    static_cast<unsigned>(next_pc));
            Scr_AddInt(0);
        }
        return true;
    }

    if (op == "s5b_ti_dedup_v1") {
        if (!s5bglue::g_ti_bounds.armed || !s5bglue::g_guards_ok) {
            Scr_AddInt(0);
            return true;
        }
        if (nparams() < 2 || arg_type(1) != kTypeInt) {
            Scr_AddInt(0);
            return true;
        }
        const int ent = Scr_GetInt(1);
        if (ent < 0 || ent >= botnav::s5b::kMaxSlots) {
            Scr_AddInt(0);
            return true;
        }
        const std::uint32_t player_oid = s5bglue::FindEntityId(ent, 0);
        if (player_oid == 0) {
            Scr_AddInt(0);
            return true;
        }
        botnav::s5b::VmHooks vm{};
        vm.min_oid = 2;
        vm.max_oid = 0x9000;
        vm.max_stack_bytes = 65536;
        vm.read_parent = s5bglue::live_read_parent;
        vm.resolve_stack_buf = s5bglue::live_resolve_stack_buf;
        vm.terminate_time = s5bglue::live_terminate_time;
        vm.terminate_notify = s5bglue::live_terminate_notify;

        const auto res = botnav::s5b::scan_and_dedup_ti(
            s5bglue::g_ti_bounds, player_oid, vm, nullptr);
        out_fmt("s5b_ti dedup ent %d oid %u matched %d kept %d reaped %d non_stack %d other_pc %d",
                ent, static_cast<unsigned>(player_oid),
                res.matched, res.kept, res.reaped,
                res.skipped_non_stack, res.skipped_other_pc);
        Scr_AddInt(res.reaped);
        return true;
    }

    return false;
}
