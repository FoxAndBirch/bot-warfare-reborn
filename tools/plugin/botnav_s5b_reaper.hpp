#pragma once
// botnav_s5b_reaper.hpp -- Native script thread reaper for leaked _missions.gsc & TI threads.
// Pure portable C++20 core. Verified against IW5 script VM parent-table layout.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace botnav::s5b {

constexpr std::uint8_t kTypeVarUndefined = 0x00;
constexpr std::uint8_t kTypeCodePos      = 0x07;
constexpr std::uint8_t kTypeStack        = 0x0c;
constexpr std::uint8_t kTypeThread       = 0x0f;
constexpr std::uint8_t kTypeNotifyThread = 0x10;
constexpr std::uint8_t kTypeTimeThread   = 0x11;
constexpr std::uint8_t kTypeChildThread  = 0x12;

constexpr std::size_t kStackHeaderBytes  = 0x0b;
constexpr std::size_t kStackEntryBytes   = 5;
constexpr std::size_t kMaxTargets        = 128;
constexpr int kMaxSlots                  = 64;

struct Bounds {
    std::uintptr_t base      = 0;
    std::uintptr_t end       = 0;
    std::uintptr_t tac_start = 0;
    std::uintptr_t tac_end   = 0;
    bool armed               = false;
};

struct ReapLatch {
    bool latched[kMaxSlots] = {};
    std::uint32_t latched_oid[kMaxSlots] = {};
    std::uint32_t generation = 0;

    void reset(std::uint32_t new_gen) {
        std::memset(latched, 0, sizeof(latched));
        std::memset(latched_oid, 0, sizeof(latched_oid));
        generation = new_gen;
    }
};

struct StackExtractResult {
    bool ok = false;
    std::uintptr_t root_pc = 0;
};

struct ReapResult {
    int reaped_time       = 0;
    int reaped_notify     = 0;
    int skipped_tac       = 0;
    int skipped_non_stack = 0;
    int skipped_other_pc  = 0;
    bool was_latched      = false;
    bool bounds_ok        = false;
    bool truncated        = false;
};

struct VmHooks {
    std::uint32_t min_oid = 2;       // parent_table_init (0x565010): 0 and 1 are free-list sentinels
    std::uint32_t max_oid = 0x9000;  // parent_table_init (0x565010): 36,864 parent entries (0x1e72180..0x1eba180)
    std::size_t max_stack_bytes = 65536;
    bool (*read_parent)(void* ctx, std::uint32_t oid,
                        std::uint8_t* out_type, std::uint16_t* out_self,
                        std::uint32_t* out_next) = nullptr;
    // Returns VariableStackBuffer* if entry exists; sets *out_child_type to the raw child
    // variable type byte (0x0c = VAR_STACK for suspended thread, 0x00 for endon waiter).
    const std::uint8_t* (*resolve_stack_buf)(void* ctx, std::uint32_t oid,
                                             std::uint8_t type, std::uint16_t self_id,
                                             std::uint32_t next_u,
                                             std::uint8_t* out_child_type) = nullptr;
    void (*terminate_time)(void* ctx, std::uint32_t tid) = nullptr;
    void (*terminate_notify)(void* ctx, std::uint32_t tid) = nullptr;
};

inline bool arm_bounds(Bounds* out,
                       std::uintptr_t asset_base,
                       std::uint32_t asset_len,
                       std::uintptr_t init_pc,
                       std::uintptr_t tac_pc,
                       std::uintptr_t after_tac_pc) {
    if (!out) return false;
    *out = Bounds{};
    if (asset_base == 0 || asset_len == 0) return false;
    const std::uintptr_t end = asset_base + static_cast<std::uintptr_t>(asset_len);
    if (end <= asset_base) return false;  // overflow wrap guard
#ifndef S5B_MUTANT_SKIP_INIT_CHECK
    if (init_pc < asset_base || init_pc >= end) return false;
#else
    (void)init_pc;
#endif
    if (tac_pc < asset_base || tac_pc >= end) return false;
    if (after_tac_pc <= tac_pc || after_tac_pc > end) return false;
    out->base = asset_base;
    out->end = end;
    out->tac_start = tac_pc;
    out->tac_end = after_tac_pc;
    out->armed = true;
    return true;
}

inline StackExtractResult extract_root_pc(const std::uint8_t* sb,
                                          std::size_t max_readable_bytes) {
    StackExtractResult res{};
    if (!sb || max_readable_bytes < kStackHeaderBytes) return res;

    std::uint32_t pos = 0;
    std::uint16_t size = 0;
    std::uint16_t buf_len = 0;
    std::memcpy(&pos, sb + 0x00, sizeof(pos));
    std::memcpy(&size, sb + 0x04, sizeof(size));
    std::memcpy(&buf_len, sb + 0x06, sizeof(buf_len));

    const std::size_t need = kStackHeaderBytes + static_cast<std::size_t>(size) * kStackEntryBytes;
    if (buf_len < need || buf_len > max_readable_bytes) return res;
    if (pos == 0) return res;

    // VM_ArchiveStack (0x5690f0) writes from end downward: index 0 is the bottom-most (root)
    // entry and index (size - 1) is the innermost entry. The first type == 7 (VAR_CODEPOS)
    // entry from index 0 gives root frame R's return PC inside _missions.gsc.
#ifndef S5B_MUTANT_WRONG_STACK_ORDER
    for (std::size_t i = 0; i < static_cast<std::size_t>(size); ++i) {
        const std::uint8_t* entry = sb + kStackHeaderBytes + i * kStackEntryBytes;
        if (entry[0] == kTypeCodePos) {
            std::uint32_t saved_pc = 0;
            std::memcpy(&saved_pc, entry + 1, sizeof(saved_pc));
            if (saved_pc == 0) return res;
            res.ok = true;
            res.root_pc = static_cast<std::uintptr_t>(saved_pc);
            return res;
        }
    }
#else
    for (std::size_t k = static_cast<std::size_t>(size); k > 0; --k) {
        const std::uint8_t* entry = sb + kStackHeaderBytes + (k - 1) * kStackEntryBytes;
        if (entry[0] == kTypeCodePos) {
            std::uint32_t saved_pc = 0;
            std::memcpy(&saved_pc, entry + 1, sizeof(saved_pc));
            if (saved_pc == 0) return res;
            res.ok = true;
            res.root_pc = static_cast<std::uintptr_t>(saved_pc);
            return res;
        }
    }
#endif
    res.ok = true;
    res.root_pc = static_cast<std::uintptr_t>(pos);
    return res;
}

inline bool is_in_missions(const Bounds& b, std::uintptr_t pc) {
    return b.armed && pc >= b.base && pc < b.end;
}

inline bool is_in_tac_exclusion(const Bounds& b, std::uintptr_t pc) {
    return b.armed && pc >= b.tac_start && pc < b.tac_end;
}

inline ReapResult scan_and_reap(const Bounds& b,
                                ReapLatch* latch,
                                int entnum,
                                std::uint32_t bot_oid,
                                const VmHooks& vm,
                                void* ctx) {
    ReapResult r{};
    r.bounds_ok = b.armed;
    if (!b.armed || !latch || entnum < 0 || entnum >= kMaxSlots || bot_oid == 0) return r;
    if (!vm.read_parent || !vm.resolve_stack_buf || !vm.terminate_time || !vm.terminate_notify) return r;

#ifndef S5B_MUTANT_IGNORE_LATCH
    if (latch->latched[entnum] && latch->latched_oid[entnum] == bot_oid) {
        r.was_latched = true;
        return r;
    }
#endif

    struct Target {
        std::uint32_t oid;
        std::uint8_t type;
    };
    Target targets[kMaxTargets] = {};
    std::size_t n_targets = 0;

    // Pass 1: strictly read-only scan of parent table; collect candidate root threads.
    for (std::uint32_t oid = vm.min_oid; oid < vm.max_oid; ++oid) {
        std::uint8_t type = 0;
        std::uint16_t self_id = 0;
        std::uint32_t next_u = 0;
        if (!vm.read_parent(ctx, oid, &type, &self_id, &next_u)) continue;
        if (type != kTypeNotifyThread && type != kTypeTimeThread) continue;
        if (static_cast<std::uint32_t>(self_id) != bot_oid) continue;

        std::uint8_t child_type = kTypeVarUndefined;
        const std::uint8_t* sb = vm.resolve_stack_buf(ctx, oid, type, self_id, next_u, &child_type);
#ifndef S5B_MUTANT_REAP_ENDON_WAITERS
        if (child_type != kTypeStack || !sb) {
            ++r.skipped_non_stack;
            continue;
        }
#else
        if (!sb && child_type == kTypeVarUndefined) {
            // Mutant path: recklessly collects an endon waiter (child_type == 0x00)
            if (n_targets < kMaxTargets) targets[n_targets++] = {oid, type};
            continue;
        }
        if (!sb) continue;
#endif
        const StackExtractResult ext = extract_root_pc(sb, vm.max_stack_bytes);
        if (!ext.ok) {
            ++r.skipped_non_stack;
            continue;
        }
        if (!is_in_missions(b, ext.root_pc)) {
            ++r.skipped_other_pc;
            continue;
        }
#ifndef S5B_MUTANT_IGNORE_TAC_EXCLUSION
        if (is_in_tac_exclusion(b, ext.root_pc)) {
            ++r.skipped_tac;
            continue;
        }
#endif
        if (n_targets < kMaxTargets) {
            targets[n_targets++] = {oid, type};
        } else {
            r.truncated = true;
        }
    }

    // Pass 2: terminate collected threads, re-verifying type & self_id before each call.
    for (std::size_t i = 0; i < n_targets; ++i) {
        std::uint8_t cur_type = 0;
        std::uint16_t cur_self = 0;
        std::uint32_t cur_next = 0;
        if (!vm.read_parent(ctx, targets[i].oid, &cur_type, &cur_self, &cur_next)) continue;
        if (cur_type != targets[i].type || static_cast<std::uint32_t>(cur_self) != bot_oid) continue;

        if (targets[i].type == kTypeTimeThread) {
            vm.terminate_time(ctx, targets[i].oid);
            ++r.reaped_time;
        } else if (targets[i].type == kTypeNotifyThread) {
            vm.terminate_notify(ctx, targets[i].oid);
            ++r.reaped_notify;
        }
    }

    if (r.reaped_time + r.reaped_notify > 0) {
        latch->latched[entnum] = true;
        latch->latched_oid[entnum] = bot_oid;
    }
    return r;
}

// Unlatched keep-1 deduplicator for stock maps/mp/perks/_perkfunctions.gsc
// (patch_mp ScriptFile "847") clearprevioustispawnpoint() leak on Tactical Insertion respawns.
// Binary-verified (0x5695c0 -> 0x569250 -> 0x568d50 -> 0x569060): terminating a duplicate
// root 0x10 thread cleanly unwinds child 0x12 (waittill_any) + both endon waiters without
// executing deleteti(self.setspawnpoint), while keeping 1 live thread intact per player.
struct TiBounds {
    std::uintptr_t asset_base = 0;
    std::uintptr_t asset_end  = 0;
    std::uintptr_t fn_start   = 0;
    std::uintptr_t fn_end     = 0;
    bool armed                = false;
};

struct TiDedupResult {
    int matched           = 0;
    int kept              = 0;
    int reaped            = 0;
    int skipped_non_stack = 0;
    int skipped_other_pc  = 0;
    bool bounds_ok        = false;
    bool truncated        = false;
};

inline bool arm_ti_bounds(TiBounds* out,
                          std::uintptr_t asset_base,
                          std::uint32_t asset_len,
                          std::uintptr_t clear_pc,
                          std::uintptr_t next_pc) {
    if (!out) return false;
    *out = TiBounds{};
    if (asset_base == 0 || asset_len == 0) return false;
    const std::uintptr_t end = asset_base + static_cast<std::uintptr_t>(asset_len);
    if (end <= asset_base) return false;
#ifndef S5B_MUTANT_TI_SKIP_ASSET_CHECK
    if (clear_pc < asset_base || clear_pc >= end) return false;
    if (next_pc <= clear_pc || next_pc > end) return false;
#else
    if (next_pc <= clear_pc) return false;
#endif
    out->asset_base = asset_base;
    out->asset_end  = end;
    out->fn_start   = clear_pc;
    out->fn_end     = next_pc;
    out->armed      = true;
    return true;
}

inline bool is_in_ti_fn(const TiBounds& b, std::uintptr_t pc) {
#ifndef S5B_MUTANT_TI_WRONG_RANGE
    return b.armed && pc >= b.fn_start && pc < b.fn_end;
#else
    return b.armed && pc >= b.asset_base && pc < b.asset_end;
#endif
}

inline TiDedupResult scan_and_dedup_ti(const TiBounds& b,
                                       std::uint32_t player_oid,
                                       const VmHooks& vm,
                                       void* ctx) {
    TiDedupResult r{};
    r.bounds_ok = b.armed;
    if (!b.armed || player_oid == 0) return r;
    if (!vm.read_parent || !vm.resolve_stack_buf || !vm.terminate_notify) return r;

    std::uint32_t matches[kMaxTargets] = {};
    std::size_t n_matches = 0;

    // Pass 1: strictly read-only scan of parent table; collect root 0x10 threads
    // owned by player_oid whose bottom-most return PC is inside clearprevioustispawnpoint().
    for (std::uint32_t oid = vm.min_oid; oid < vm.max_oid; ++oid) {
        std::uint8_t type = 0;
        std::uint16_t self_id = 0;
        std::uint32_t next_u = 0;
        if (!vm.read_parent(ctx, oid, &type, &self_id, &next_u)) continue;
        if (type != kTypeNotifyThread) continue;
        if (static_cast<std::uint32_t>(self_id) != player_oid) continue;

        std::uint8_t child_type = kTypeVarUndefined;
        const std::uint8_t* sb = vm.resolve_stack_buf(ctx, oid, type, self_id, next_u, &child_type);
        if (child_type != kTypeStack || !sb) {
            ++r.skipped_non_stack;
            continue;
        }
        const StackExtractResult ext = extract_root_pc(sb, vm.max_stack_bytes);
        if (!ext.ok) {
            ++r.skipped_non_stack;
            continue;
        }
        if (!is_in_ti_fn(b, ext.root_pc)) {
            ++r.skipped_other_pc;
            continue;
        }
        if (n_matches < kMaxTargets) {
            matches[n_matches++] = oid;
        } else {
            r.truncated = true;
        }
    }

    r.matched = static_cast<int>(n_matches);
    if (n_matches == 0) return r;

#ifndef S5B_MUTANT_TI_KILL_ALL
    r.kept = 1;
    if (n_matches <= 1) return r;
    constexpr std::size_t kStartReap = 1;
#else
    r.kept = 0;
    constexpr std::size_t kStartReap = 0;
#endif

    // Pass 2: keep matches[0] intact and terminate duplicates [kStartReap .. n_matches),
    // re-verifying type & self_id immediately before each VM_TerminateNotifyThread call.
    for (std::size_t i = kStartReap; i < n_matches; ++i) {
        std::uint8_t cur_type = 0;
        std::uint16_t cur_self = 0;
        std::uint32_t cur_next = 0;
        if (!vm.read_parent(ctx, matches[i], &cur_type, &cur_self, &cur_next)) continue;
        if (cur_type != kTypeNotifyThread || static_cast<std::uint32_t>(cur_self) != player_oid) continue;
        vm.terminate_notify(ctx, matches[i]);
        ++r.reaped;
    }
    return r;
}

}  // namespace botnav::s5b
