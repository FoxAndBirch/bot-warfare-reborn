// botnav_fastmove_glue.inl -- cross-DLL bridge between GSC (botnav_op_v1),
// ProgramStore/LinkSidecar (botnav_program_store.hpp), and bottickfix.dll's single-owner
// FastMoveApiV2 (tools/plugin/fast_move_abi.hpp).
//
// Included inside botnav_plugin.cpp's anonymous namespace (after iw5_trace_glue.inl and
// botnav_poly_glue.inl). Zero new engine builtins; all 10 ops fit do_botnav_op_v1(op, a, b, c)
// (checked by botwarfare/tools/callshape.py):
//   "fm_off_v1"        (ent)
//   "fm_path_v1"       (ent, target_vec, flags)    -- Form A ordinary path segment (or Form B if flags & 0x10)
//   "fm_link_v1"       (ent, target_vec, flags)    -- Form B link run-up (executor_link_moves)
//   "fm_aim_v1"        (ent, combat_active, want)  -- view ownership & FM_APPROACH_B vs FM_TAIL split
//   "fm_seed_v1"       (ent, pitch_yaw_wp_vec, wy) -- combat -> movement spring seed, clears combat_aim_active
//   "fm_stats_v1"      (ent)                       -- returns [path_moves, link_moves, rule1_viol, rule9_viol]
//   "fm_poly_line_v1"  (ent)                       -- returns [0] or [1|2, link_id, conn_idx, line_rule, lf, room, ahead, yaw, spd, flags, take, land]
//   "fm_prog_arm_v1"   (ent, link_id, health)      -- arms BPR1 program into FastMoveSlot, returns [1, conn, pid, kind, tail_len] or [3, ...navprog...]
//   "fm_prog_poll_v1"  (ent)                       -- returns [0] idle, [1] approach_b, [2] tail, or [3, ...navprog...] done/refused/timeout
//   "fm_prog_abort_v1" (ent, reason_str)           -- disarms active program and returns [0] or [3, ...navprog...]
//
// OWNERSHIP & LOAD/UNLOAD SAFETY (Stage 2b):
//   - Never hard-links bottickfix.dll: resolves lazily via GetModuleHandleA("bottickfix.dll") +
//     GetProcAddress("bottickfix_get_fastmove_api").
//   - Verifies abi_ver == 2 && struct_size == sizeof(FastMoveApiV2) &&
//     slot_size == sizeof(FastMoveSlot) && slots != nullptr && max_slots == 18 && armed == 1
//     before every read or write.
//   - trace_fastmove_poly_clear() runs at the TOP of botnav_poly_level_start() (before all 4 early returns)
//     and inside fmglue::reset() on map-init / game-shutdown / plugin-shutdown so stale BPR1/BPL1 stores
//     can never survive across map changes.
//   - Zero heap allocations in hot per-frame ops (only on-demand connection decode under 5 ms/frame budget).

namespace fmglue {

constexpr std::uintptr_t kFmEntities   = 0x01A66E28;
constexpr std::uint32_t  kFmEntSize    = 0x274;
constexpr std::uint32_t  kFmEntClient  = 0x158;
constexpr std::uint32_t  kFmPsOrigin   = 0x1C;
constexpr std::uint32_t  kFmPsVelocity = 0x28;
constexpr std::uint32_t  kFmPsGround   = 0x6C;
constexpr std::uint32_t  kFmPsScale    = 0x228;

// Flags bitmask passed in arg 3 of fm_path_v1 / fm_link_v1:
constexpr std::uint32_t kFlagSprint = 0x01u;
constexpr std::uint32_t kFlagCrouch = 0x02u;
constexpr std::uint32_t kFlagProne  = 0x04u;
constexpr std::uint32_t kFlagCombat = 0x08u;
constexpr std::uint32_t kFlagLink   = 0x10u;
constexpr std::uint32_t kFlagJump   = 0x20u;

constexpr std::int64_t kDecodeBudgetUs = 5000;   // <= 5 ms/frame total decode across all bots
constexpr float        kMaxAcrossU     = 16.0f;  // lateral entry window half-width (matches Q3 16 u arrival radius)

struct Shadow {
    std::uint32_t last_mode = 0u;
    float last_tx = 0.0f, last_ty = 0.0f, last_tz = 0.0f;
    float want_pitch = 0.0f, want_yaw = 0.0f;
    bool has_want = false;
};

struct ProgExec {
    bool active = false;
    bool handoff_seen = false;
    std::uint32_t link_id = 0u;
    std::uint32_t conn_idx = 0u;
    std::uint32_t program_id = 0u;
    std::uint16_t kind = 0u;
    std::uint8_t damage = 0u;
    std::uint32_t generation = 0u;
    std::uint32_t tail_len = 0u;
    int armed_ms = 0;
    int handoff_ms = 0;
    int last_poll_ms = 0;
    float target_speed = 0.0f;
    float land_x = 0.0f, land_y = 0.0f, land_z = 0.0f;
    float entry_x = 0.0f, entry_y = 0.0f, entry_z = 0.0f;
    float axis_yaw = 0.0f;
};

struct EntityKinematics {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float vx = 0.0f, vy = 0.0f, vz = 0.0f;
    std::int32_t ground_entity = fastmove::kEntityNone;
    float move_scale = 1.0f;
};

HMODULE g_mod = nullptr;
fastmove::FastMoveApiV2* g_api = nullptr;
std::int32_t g_resolve_frame_ms = -100000;
Shadow g_shadow[fastmove::kFastMoveMaxSlots] = {};
ProgExec g_prog[fastmove::kFastMoveMaxSlots] = {};
botnav::program_store::ProgramStore g_bpr_store;
botnav::program_store::LinkSidecar g_bpl_sidecar;
bool g_bpr_loaded = false;
bool g_bpl_loaded = false;
std::int64_t g_decode_frame_ms = -1;
std::int64_t g_decode_spent_us = 0;
long g_calls = 0;
long long g_last_hb_us = -10000000LL;

bool api_valid(const fastmove::FastMoveApiV2* p) {
    return p != nullptr &&
           p->abi_ver == fastmove::kFastMoveAbiVersion &&
           p->struct_size == static_cast<std::uint32_t>(sizeof(fastmove::FastMoveApiV2)) &&
           p->slot_size == static_cast<std::uint32_t>(sizeof(fastmove::FastMoveSlot)) &&
           p->slots != nullptr &&
           p->max_slots == fastmove::kFastMoveMaxSlots &&
           p->armed == 1u;
}

bool api_valid_safe(const fastmove::FastMoveApiV2* p) {
    if (!p) return false;
    __try {
        return api_valid(p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

fastmove::FastMoveApiV2* resolve_uncached() {
    const HMODULE mod = GetModuleHandleA(botnav::hal::GameTraits::kTickfixDllName);
    if (!mod) {
        g_api = nullptr;
        g_mod = nullptr;
        return nullptr;
    }
    if (g_api != nullptr && g_mod == mod) {
        if (api_valid_safe(g_api)) return g_api;
        g_api = nullptr;
        g_mod = nullptr;
    }
    const auto fn = reinterpret_cast<fastmove::get_fastmove_api_fn>(
        GetProcAddress(mod, "bottickfix_get_fastmove_api"));
    if (!fn) return nullptr;
    fastmove::FastMoveApiV2* p = fn(fastmove::kFastMoveAbiVersion);
    if (!api_valid_safe(p)) return nullptr;
    g_mod = mod;
    g_api = p;
    return g_api;
}

// Track 1A.2: resolve bottickfix.dll API ONCE per 50 ms frame inside frame_sync_v1 (NEVER map-init-only,
// avoiding the alphabetical botnav.dll < bottickfix.dll load race while cutting ~140 GetModuleHandleA locks/frame to 1).
fastmove::FastMoveApiV2* resolve_for_frame(std::int32_t now_ms) {
    g_resolve_frame_ms = now_ms;
    return resolve_uncached();
}

fastmove::FastMoveApiV2* resolve() {
    if (!g_ready) return nullptr;
    const std::int32_t now_ms = level_time();
    if (g_resolve_frame_ms == now_ms) return g_api;
    return resolve_for_frame(now_ms);
}

bool read_entity_kinematics(int ent, EntityKinematics* out) {
    if (ent < 0 || ent >= static_cast<int>(fastmove::kFastMoveMaxSlots) || !out) return false;
    __try {
        const std::uintptr_t e = kFmEntities + static_cast<std::uintptr_t>(ent) * kFmEntSize;
        const std::uint32_t cl = *reinterpret_cast<const std::uint32_t*>(e + kFmEntClient);
        if (!cl) return false;
        const std::uintptr_t c = static_cast<std::uintptr_t>(cl);
        out->x = *reinterpret_cast<const float*>(c + kFmPsOrigin);
        out->y = *reinterpret_cast<const float*>(c + kFmPsOrigin + 4);
        out->z = *reinterpret_cast<const float*>(c + kFmPsOrigin + 8);
        out->vx = *reinterpret_cast<const float*>(c + kFmPsVelocity);
        out->vy = *reinterpret_cast<const float*>(c + kFmPsVelocity + 4);
        out->vz = *reinterpret_cast<const float*>(c + kFmPsVelocity + 8);
        out->ground_entity = *reinterpret_cast<const std::int32_t*>(c + kFmPsGround);
        out->move_scale = *reinterpret_cast<const float*>(c + kFmPsScale);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool read_entity_origin_scale(int ent, float* ox, float* oy, float* oz, float* mscale) {
    EntityKinematics k{};
    if (!read_entity_kinematics(ent, &k)) return false;
    *ox = k.x;
    *oy = k.y;
    *oz = k.z;
    *mscale = k.move_scale;
    return true;
}

void sum_counters(const fastmove::FastMoveApiV2* p, int ent,
                  std::uint32_t* path_moves, std::uint32_t* link_moves,
                  std::uint32_t* r1, std::uint32_t* r9) {
    *path_moves = 0u;
    *link_moves = 0u;
    *r1 = 0u;
    *r9 = 0u;
    if (!api_valid(p)) return;
    const int lo = (ent >= 0 && ent < static_cast<int>(p->max_slots)) ? ent : 0;
    const int hi = (ent >= 0 && ent < static_cast<int>(p->max_slots)) ? (ent + 1)
                                                                      : static_cast<int>(p->max_slots);
    for (int i = lo; i < hi; ++i) {
        *path_moves += p->slots[i].executor_moves;
        *link_moves += p->slots[i].executor_link_moves;
        *r1 += p->slots[i].rule1_viol;
        *r9 += p->slots[i].rule9_snap_viol;
    }
}

void maybe_heartbeat() {
    const long long now = micros();
    if (now - g_last_hb_us < 10000000LL) return;
    g_last_hb_us = now;
    std::uint32_t pm = 0u, lm = 0u, r1 = 0u, r9 = 0u;
    fastmove::FastMoveApiV2* p = resolve();
    if (p) sum_counters(p, -1, &pm, &lm, &r1, &r9);
    out_fmt("fastmove heartbeat api %d bpr %d path_moves %u link_moves %u r1_viol %u r9_viol %u calls %ld",
            p ? 1 : 0, g_bpr_loaded ? 1 : 0, pm, lm, r1, r9, g_calls);
}

void poly_clear() {
    g_bpr_store.clear();
    g_bpl_sidecar = botnav::program_store::LinkSidecar{};
    g_bpr_loaded = false;
    g_bpl_loaded = false;
    std::memset(g_prog, 0, sizeof(g_prog));
    g_decode_frame_ms = -1;
    g_decode_spent_us = 0;
}

void poly_loaded() {
    poly_clear();
    if (!polyg::pg_loaded || !safe_name(polyg::pg_map)) return;
    const botnav::poly::MapDataDir& mdd = map_data_dir_for(polyg::pg_map);
    const std::string bpr_path = mdd.dir + polyg::pg_map + ".bpr1";
    if (GetFileAttributesA(bpr_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        out_fmt("fastmove bpr1 %s: no file [%s]", polyg::pg_map.c_str(), bpr_path.c_str());
        return;
    }
    const std::string floor_hex = botnav::poly::hex(polyg::pg_poly.f.h.floor, 32);
    std::string why;
    const long long t0 = micros();
    if (!g_bpr_store.load_file(bpr_path, polyg::pg_map, floor_hex, "", &why)) {
        out_fmt("fastmove bpr1 %s: REFUSED [%s]: %s%s", polyg::pg_map.c_str(), bpr_path.c_str(), why.c_str(),
                mdd.is_usermap ? " (usermap sidecar skipped; .bna stays active)" : "");
        poly_clear();
        return;
    }
    g_bpr_loaded = true;
    out_fmt("fastmove bpr1 %s: loaded [%s] conns %zu progs %u sha %.16s us %lld",
            polyg::pg_map.c_str(), bpr_path.c_str(), g_bpr_store.connection_count(),
            g_bpr_store.program_count(), g_bpr_store.file_sha_hex().c_str(), micros() - t0);

    // Optional BPL1 v1 sidecar for v5 .bna files (v6 .bna resolves directly via record_for_link + link_land_matches).
    if (polyg::pg_poly.f.h.version == 5u) {
        const std::string bpl_path = bpr_path + ".links";
        if (GetFileAttributesA(bpl_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::ifstream in(bpl_path, std::ios::binary | std::ios::ate);
            if (in) {
                const std::streamoff sz = in.tellg();
                if (sz > 0 && static_cast<std::uint64_t>(sz) <= 16u * 1024u * 1024u) {
                    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
                    in.seekg(0, std::ios::beg);
                    if (in.read(reinterpret_cast<char*>(bytes.data()), sz)) {
                        std::array<std::uint8_t, 32> bake_id{};
                        std::memcpy(bake_id.data(), polyg::pg_poly.f.h.bake, 32);
                        std::string bwhy;
                        if (g_bpl_sidecar.load_bytes(bytes, bake_id, g_bpr_store, &bwhy)) {
                            g_bpl_loaded = true;
                            out_fmt("fastmove bpl1 %s: loaded [%s] links %zu",
                                    polyg::pg_map.c_str(), bpl_path.c_str(), g_bpl_sidecar.size());
                        } else {
                            out_fmt("fastmove bpl1 %s: REFUSED [%s]: %s%s",
                                    polyg::pg_map.c_str(), bpl_path.c_str(), bwhy.c_str(),
                                    mdd.is_usermap ? " (usermap sidecar skipped; .bna stays active)" : "");
                        }
                    }
                }
            }
        }
    }
}

void reset(const char* why) {
    std::uint32_t pm = 0u, lm = 0u, r1 = 0u, r9 = 0u;
    fastmove::FastMoveApiV2* p = resolve();
    if (p) {
        sum_counters(p, -1, &pm, &lm, &r1, &r9);
    }
    out_fmt("fastmove summary why %s api %d bpr %d path_moves %u link_moves %u r1_viol %u r9_viol %u calls %ld",
            why ? why : "-", p ? 1 : 0, g_bpr_loaded ? 1 : 0, pm, lm, r1, r9, g_calls);
    poly_clear();
    g_mod = nullptr;
    g_api = nullptr;
    std::memset(g_shadow, 0, sizeof(g_shadow));
    g_calls = 0;
    g_last_hb_us = -10000000LL;
}

bool valid_ent(int ent) {
    return ent >= 0 && ent < static_cast<int>(fastmove::kFastMoveMaxSlots);
}

// Resolve a .bna link_id -> BPR1 conn_idx enforcing BOTH bitwise float32 take_xyz AND land_xyz (S1.2/S1.5 lock).
std::int32_t resolve_conn_for_link(std::uint32_t link_id) {
    if (!polyg::pg_loaded || !g_bpr_loaded) return -1;
    const botnav::poly::AreaFile& f = polyg::pg_poly.f;
    if (link_id >= f.links.size()) return -1;
    std::int32_t ci = -1;
    if (f.h.version >= 6u) {
        std::string rwhy;
        const long r = botnav::poly::record_for_link(
            f, link_id, g_bpr_store.file_sha_hex(), g_bpr_store.connection_count(),
            [](std::size_t idx) {
                botnav::poly::RecordSource rs;
                if (idx < g_bpr_store.connection_count()) {
                    const auto& ch = g_bpr_store.header(idx);
                    rs.has = true;
                    rs.x = ch.take_xyz[0];
                    rs.y = ch.take_xyz[1];
                    rs.z = ch.take_xyz[2];
                }
                return rs;
            },
            &rwhy);
        if (r < 0) return -1;
        ci = static_cast<std::int32_t>(r);
    } else if (g_bpl_loaded) {
        const botnav::poly::Link& L = f.links[link_id];
        if (L.count < 1u || L.first >= f.members.size()) return -1;
        const botnav::poly::Member& m = f.members[L.first];
        const float mtake[3] = {
            static_cast<float>(m.take.x),
            static_cast<float>(m.take.y),
            static_cast<float>(m.take.z),
        };
        ci = g_bpl_sidecar.resolve_link(link_id, mtake, nullptr);
        if (ci < 0) return -1;
    } else {
        return -1;
    }
    if (static_cast<std::size_t>(ci) >= g_bpr_store.connection_count()) return -1;
    const auto& ch = g_bpr_store.header(static_cast<std::size_t>(ci));
    if (!botnav::poly::link_land_matches(f, link_id, ch.land_xyz[0], ch.land_xyz[1], ch.land_xyz[2])) {
        return -1;
    }
    return ci;
}

// Push exact 30-element [3, ent..exitv] navprog operand array onto GSC stack (zero verdicts; matches locked contract).
void push_navprog_event(int ent, int t_ms, int link_id, int conn_idx, int pid, int kind,
                        const char* cause, int f0,
                        float ex, float ey, float ez, float eyaw, float ev, float tv, float herr,
                        int ph, int delay, int unk, float vmin, int still_ms, int air_ms,
                        float lx, float ly, float lz, float tdist, float tdz,
                        int gnd, int dmg, float exitv) {
    const auto ri = [](float v) -> int {
        return std::isfinite(v) ? static_cast<int>(std::lround(v)) : 0;
    };
    const float herr_1dp = std::isfinite(herr) ? (std::round(herr * 10.0f) * 0.1f) : 0.0f;
    Scr_MakeArray();
    Scr_AddInt(3);                            Scr_AddArray();  // [0] status: done/refused/aborted
    Scr_AddInt(ent);                          Scr_AddArray();  // [1] ent
    Scr_AddInt(t_ms);                         Scr_AddArray();  // [2] t
    Scr_AddInt(link_id);                      Scr_AddArray();  // [3] link
    Scr_AddInt(conn_idx);                     Scr_AddArray();  // [4] conn
    Scr_AddInt(pid);                          Scr_AddArray();  // [5] pid
    Scr_AddInt(kind);                         Scr_AddArray();  // [6] kind
    Scr_AddString(cause ? cause : "unknown"); Scr_AddArray();  // [7] cause
    Scr_AddInt(f0);                           Scr_AddArray();  // [8] f0
    Scr_AddInt(ri(ex));                       Scr_AddArray();  // [9] ex
    Scr_AddInt(ri(ey));                       Scr_AddArray();  // [10] ey
    Scr_AddInt(ri(ez));                       Scr_AddArray();  // [11] ez
    Scr_AddInt(ri(eyaw));                     Scr_AddArray();  // [12] eyaw
    Scr_AddInt(ri(ev));                       Scr_AddArray();  // [13] ev
    Scr_AddInt(ri(tv));                       Scr_AddArray();  // [14] tv
    Scr_AddFloat(herr_1dp);                   Scr_AddArray();  // [15] herr (0.1 deg precision)
    Scr_AddInt(ph);                           Scr_AddArray();  // [16] ph
    Scr_AddInt(delay);                        Scr_AddArray();  // [17] delay
    Scr_AddInt(unk);                          Scr_AddArray();  // [18] unk
    Scr_AddInt(ri(vmin));                     Scr_AddArray();  // [19] vmin
    Scr_AddInt(still_ms);                     Scr_AddArray();  // [20] still
    Scr_AddInt(air_ms);                       Scr_AddArray();  // [21] airms
    Scr_AddInt(ri(lx));                       Scr_AddArray();  // [22] lx
    Scr_AddInt(ri(ly));                       Scr_AddArray();  // [23] ly
    Scr_AddInt(ri(lz));                       Scr_AddArray();  // [24] lz
    Scr_AddInt(ri(tdist));                    Scr_AddArray();  // [25] tdist
    Scr_AddInt(ri(tdz));                      Scr_AddArray();  // [26] tdz
    Scr_AddInt(gnd ? 1 : 0);                  Scr_AddArray();  // [27] gnd
    Scr_AddInt(dmg);                          Scr_AddArray();  // [28] dmg
    Scr_AddInt(ri(exitv));                    Scr_AddArray();  // [29] exitv
}

void push_prog_finish_from_slot(int ent, const ProgExec& pe, const fastmove::FastMoveSlot& slot,
                                const char* cause, int now_ms, bool is_refusal) {
    EntityKinematics k{};
    const bool have_k = read_entity_kinematics(ent, &k);
    const float cur_spd = have_k ? std::sqrt(k.vx * k.vx + k.vy * k.vy) : 0.0f;
    const float cur_yaw = (have_k && cur_spd > 1.0f) ? (std::atan2(k.vy, k.vx) * fastmove::kRad2Deg) : pe.axis_yaw;
    const int cur_gnd = (have_k && k.ground_entity != fastmove::kEntityNone) ? 1 : 0;

    const bool have_rcpt = (slot.applied_generation == pe.generation && slot.receipt.state != fastmove::HANDOFF_PENDING);
    const float ex = have_rcpt ? slot.receipt.ex : k.x;
    const float ey = have_rcpt ? slot.receipt.ey : k.y;
    const float ez = have_rcpt ? slot.receipt.ez : k.z;
    const float ev = have_rcpt ? slot.receipt.ev : cur_spd;
    const float eyaw = have_rcpt ? slot.receipt.eyaw : cur_yaw;
    const float herr = have_rcpt ? slot.receipt.herr
                                 : (pe.target_speed > 1.0f ? fastmove::angle_clamp_180(cur_yaw - pe.axis_yaw) : 0.0f);
    const int ph = have_rcpt ? static_cast<int>(slot.receipt.phase) : static_cast<int>(slot.piece_phase);
    const int delay = have_rcpt ? static_cast<int>(slot.receipt.delay_pieces) : 0;
    const int unk = have_rcpt ? static_cast<int>(slot.receipt.was_unknown) : 0;
    const int f0 = have_rcpt ? slot.receipt.t_ms : (pe.handoff_seen ? pe.handoff_ms : pe.armed_ms);
    const float vmin = (slot.applied_generation == pe.generation && slot.approach_samples > 0u)
                           ? slot.receipt.vmin_approach
                           : cur_spd;
    const int still_ms = (slot.applied_generation == pe.generation) ? static_cast<int>(slot.receipt.still_ms) : 0;
    const int air_ms = (is_refusal || !pe.handoff_seen) ? -1 : (std::max)(0, now_ms - pe.handoff_ms);
    const float dx = k.x - pe.land_x;
    const float dy = k.y - pe.land_y;
    const float tdist = std::sqrt(dx * dx + dy * dy);
    const float tdz = k.z - pe.land_z;

    push_navprog_event(ent, now_ms, static_cast<int>(pe.link_id), static_cast<int>(pe.conn_idx),
                       static_cast<int>(pe.program_id), static_cast<int>(pe.kind), cause, f0,
                       ex, ey, ez, eyaw, ev, pe.target_speed, herr, ph, delay, unk, vmin, still_ms,
                       air_ms, k.x, k.y, k.z, tdist, tdz, cur_gnd, static_cast<int>(pe.damage), cur_spd);
}

bool prog_still_live(int ent) {
    if (!g_prog[ent].active) return false;
    // Orphan watchdog: if the owning GSC thread disconnected mid-program, fm_prog_poll_v1 stops arriving.
    if (level_time() - g_prog[ent].last_poll_ms > 500) {
        g_prog[ent].active = false;
        return false;
    }
    return true;
}

// top_speed (u/s): the target speed is at most this, 0 for no limit. Never for a link or a jump. Only the spacing gap
// gives one (route spacing gap).
bool set_target(int ent, const Vec3& tgt, std::uint32_t flags, float top_speed = 0.0f) {
    if (!valid_ent(ent)) return false;
    // Defense-in-depth (Catch B2/C2): never clobber an active BPR1 program slot with legacy fm_path/fm_link.
    if (prog_still_live(ent)) return false;
    if (!std::isfinite(tgt.x) || !std::isfinite(tgt.y) || !std::isfinite(tgt.z)) return false;
    fastmove::FastMoveApiV2* p = resolve();
    if (!p) return false;
    float ox = 0.0f, oy = 0.0f, oz = 0.0f, ms = 1.0f;
    if (!read_entity_origin_scale(ent, &ox, &oy, &oz, &ms)) return false;
    if (!(ms > 0.05f && ms <= 3.0f)) ms = 1.0f;

    const float dx = tgt.x - ox;
    const float dy = tgt.y - oy;
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 1.0f) {
        p->slots[ent].mode = fastmove::FM_OFF;
        g_shadow[ent].last_mode = fastmove::FM_OFF;
        g_shadow[ent].has_want = false;
        return true;
    }

    const float ax = dx / dist;
    const float ay = dy / dist;
    const float ayaw = std::atan2(ay, ax) * fastmove::kRad2Deg;
    const bool want_sprint = (flags & kFlagSprint) != 0u;
    const bool is_link = (flags & kFlagLink) != 0u;
    std::uint32_t hold = 0u;
    if (flags & kFlagCrouch) hold |= 0x200u;
    if (flags & kFlagProne) hold |= 0x100u;
    if (flags & kFlagJump) hold = (hold & ~0x200u) | 0x400u;
    const std::uint32_t new_mode = is_link ? fastmove::FM_APPROACH_B : fastmove::FM_APPROACH_A;

    fastmove::FastMoveSlot& slot = p->slots[ent];
    Shadow& sh = g_shadow[ent];
    const float dtx = tgt.x - sh.last_tx;
    const float dty = tgt.y - sh.last_ty;
    const float dtz = tgt.z - sh.last_tz;
    const bool new_seg = (sh.last_mode != new_mode) ||
                         (dtx * dtx + dty * dty + dtz * dtz > 16.0f);

    if (new_seg) {
        ++slot.generation;
        sh.last_mode = new_mode;
        sh.last_tx = tgt.x;
        sh.last_ty = tgt.y;
        sh.last_tz = tgt.z;
    }

    slot.combat_aim_active = (flags & kFlagCombat) != 0u ? 1u : 0u;
    slot.spring_params = fastmove::SpringParams{4.0f, 0.2f, 0.7f, 0.0f};
    slot.approach.target_x = tgt.x;
    slot.approach.target_y = tgt.y;
    slot.approach.target_z = tgt.z;
    slot.approach.axis_x = ax;
    slot.approach.axis_y = ay;
    slot.approach.axis_yaw = ayaw;
    slot.approach.target_speed = (want_sprint ? 285.0f : 190.0f) * ms;
    if (top_speed > 0.0f && top_speed < slot.approach.target_speed && !is_link && (flags & kFlagJump) == 0u) {
        slot.approach.target_speed = top_speed;
    }
    slot.approach.move_scale = ms;
    slot.approach.want_pitch = sh.has_want ? sh.want_pitch : 0.0f;
    slot.approach.want_yaw = sh.has_want ? sh.want_yaw : ayaw;
    slot.approach.hold_buttons = hold;
    slot.approach.want_sprint = want_sprint;
    slot.approach.form_b = is_link;
    slot.approach.look_dist = 24.0f;
    slot.approach.kv = 0.65f;
    slot.approach.ki = 0.06f;
    slot.move_scale = ms;
    slot.tail_len = 0u;
    slot.enforce_entry_window = 0u;
    slot.mode = new_mode;
    return true;
}

// Stage 4B reusable C++ helpers for botnav_corridor.hpp / botnav_body_glue.inl (zero GSC round-trips).
bool set_off(int ent) {
    if (!valid_ent(ent)) return false;
    fastmove::FastMoveApiV2* p = resolve();
    if (!p) return false;
    if (prog_still_live(ent)) return false;
    p->slots[ent].mode = fastmove::FM_OFF;
    g_shadow[ent].last_mode = fastmove::FM_OFF;
    g_shadow[ent].has_want = false;
    return true;
}

bool bpr_has_link(std::uint32_t link_id) {
    return resolve_conn_for_link(link_id) >= 0;
}

// Returns: 1 = armed FM_APPROACH_B OK, -1 = decode budget deferred (retry next frame), 0 = refused/unavailable.
int bpr_arm_native(int ent, std::uint32_t link_id, int health, int now_ms) {
    if (!valid_ent(ent)) return 0;
    fastmove::FastMoveApiV2* api = resolve();
    if (!api || !polyg::pg_loaded || !g_bpr_loaded) return 0;
    const std::int32_t conn_idx = resolve_conn_for_link(link_id);
    if (conn_idx < 0) return 0;
    if (now_ms != g_decode_frame_ms) {
        g_decode_frame_ms = now_ms;
        g_decode_spent_us = 0;
    }
    bool deferred = false;
    std::string dwhy;
    const botnav::program_store::DecodedConnection* dc = g_bpr_store.get_connection_budgeted(
        static_cast<std::size_t>(conn_idx), kDecodeBudgetUs, g_decode_spent_us, micros, &deferred, &dwhy);
    if (deferred) return -1;
    if (!dc || dc->programs.empty()) return 0;
    if (health < 0) health = 0;
    const int max_dmg = (health > 1) ? (std::min)(health - 1, 99) : 0;
    const botnav::program_store::DecodedProgram* best_moving = nullptr;
    const botnav::program_store::DecodedProgram* best_rest = nullptr;
    for (const auto& dp : dc->programs) {
        const auto& ph = dp.hdr;
        if (static_cast<int>(ph.damage) >= health || static_cast<int>(ph.damage) > max_dmg) continue;
        if (dp.last_change_piece >= fastmove::kFastMoveMaxTail) continue;
        const bool is_moving = (ph.target_speed > 1.0f) && ((ph.flags & botnav::program_store::kProgRestOnly) == 0u);
        if (is_moving) {
            if (!best_moving || ph.time_s < best_moving->hdr.time_s) best_moving = &dp;
        } else {
            if (!best_rest || ph.time_s < best_rest->hdr.time_s) best_rest = &dp;
        }
    }
    const botnav::program_store::DecodedProgram* chosen = best_moving ? best_moving : best_rest;
    if (!chosen) return 0;

    fastmove::FastMoveSlot& slot = api->slots[ent];
    const char* fwhy = nullptr;
    if (!botnav::program_store::fill_fastmove_slot(*chosen, slot, &fwhy)) return 0;
    slot.enforce_entry_window = 1u;
    slot.allow_unknown_phase = 0u;
    slot.max_across = kMaxAcrossU;
    slot.spring_params = fastmove::SpringParams{4.0f, 0.2f, 0.7f, 0.0f};
    slot.combat_aim_active = 0u;
    ++slot.generation;
    slot.mode = fastmove::FM_APPROACH_B;

    ProgExec& pe = g_prog[ent];
    pe = ProgExec{};
    pe.active = true;
    pe.handoff_seen = false;
    pe.link_id = link_id;
    pe.conn_idx = static_cast<std::uint32_t>(conn_idx);
    pe.program_id = chosen->hdr.program_id;
    pe.kind = chosen->hdr.kind;
    pe.damage = chosen->hdr.damage;
    pe.generation = slot.generation;
    pe.tail_len = static_cast<std::uint32_t>(chosen->hdr.tail_pieces);
    pe.armed_ms = now_ms;
    pe.handoff_ms = 0;
    pe.last_poll_ms = now_ms;
    pe.target_speed = chosen->hdr.target_speed;
    pe.land_x = chosen->hdr.land_xyz[0];
    pe.land_y = chosen->hdr.land_xyz[1];
    pe.land_z = chosen->hdr.land_xyz[2];
    pe.entry_x = chosen->hdr.entry_xyz[0];
    pe.entry_y = chosen->hdr.entry_xyz[1];
    pe.entry_z = chosen->hdr.entry_xyz[2];
    pe.axis_yaw = slot.approach.axis_yaw;
    g_shadow[ent].last_mode = fastmove::FM_APPROACH_B;
    g_shadow[ent].has_want = false;
    return 1;
}

// Returns: 0 = idle, 1 = FM_APPROACH_B, 2 = FM_TAIL, 3 = landed OK (cursor advanced), -1 = refused/missed/timeout.
int bpr_poll_native(int ent, int now_ms) {
    if (!valid_ent(ent) || !g_prog[ent].active) return 0;
    fastmove::FastMoveApiV2* api = resolve();
    ProgExec& pe = g_prog[ent];
    pe.last_poll_ms = now_ms;
    if (!api) {
        pe.active = false;
        return -1;
    }
    fastmove::FastMoveSlot& slot = api->slots[ent];
    const bool gen_live = (slot.applied_generation == pe.generation);
    if (gen_live && slot.receipt.state >= fastmove::HANDOFF_REFUSE_SPEED) {
        pe.active = false;
        slot.mode = fastmove::FM_OFF;
        g_shadow[ent].last_mode = fastmove::FM_OFF;
        return -1;
    }
    if (gen_live && slot.handed_off_tail != 0u) {
        if (!pe.handoff_seen) {
            pe.handoff_seen = true;
            pe.handoff_ms = (slot.receipt.t_ms > 0) ? slot.receipt.t_ms : now_ms;
        }
        if (slot.tail_idx >= pe.tail_len) {
            EntityKinematics k{};
            const bool have_k = read_entity_kinematics(ent, &k);
            const float dx = k.x - pe.land_x;
            const float dy = k.y - pe.land_y;
            const float tdist = std::sqrt(dx * dx + dy * dy);
            const float tdz = k.z - pe.land_z;
            const bool on_gnd = have_k && (k.ground_entity != fastmove::kEntityNone);
            const bool landed = on_gnd && (tdist <= 48.0f) && (std::fabs(tdz) <= 18.0f);
            const std::uint32_t done_link = pe.link_id;
            pe.active = false;
            slot.mode = fastmove::FM_OFF;
            g_shadow[ent].last_mode = fastmove::FM_OFF;
            if (landed && polyg::pg_loaded) {
                polyg::Slot& ps = polyg::pg_slot[ent];
                botnav::poly::Route& r = ps.route;
                if (ps.level == polyg::pg_level && r.found) {
                    while (r.cursor < r.targets.size()) {
                        const botnav::poly::Target& T = r.targets[r.cursor];
                        if (T.stretch >= r.steer.size()) break;
                        const botnav::poly::Stretch& st = r.steer[T.stretch];
                        const bool match_wl = (!T.link && st.is_line &&
                                               st.pair < polyg::pg_poly.pairs.size() &&
                                               polyg::pg_poly.pairs[st.pair].link == done_link);
                        const bool match_lnk = (T.link &&
                                                st.pair < polyg::pg_poly.pairs.size() &&
                                                polyg::pg_poly.pairs[st.pair].link == done_link);
                        if (!match_wl && !match_lnk) break;
                        ++r.cursor;
                        if (match_lnk) break;
                    }
                }
            }
            return landed ? 3 : -1;
        }
        const int tail_budget_ms = (std::max)(3000, static_cast<int>(pe.tail_len) * 4 + 1000);
        if (now_ms - pe.handoff_ms > tail_budget_ms) {
            pe.active = false;
            slot.mode = fastmove::FM_OFF;
            g_shadow[ent].last_mode = fastmove::FM_OFF;
            return -1;
        }
        return 2;
    }
    if (now_ms - pe.armed_ms > 6000) {
        pe.active = false;
        slot.mode = fastmove::FM_OFF;
        g_shadow[ent].last_mode = fastmove::FM_OFF;
        return -1;
    }
    return 1;
}

bool bpr_abort_native(int ent, bool is_combat_abort) {
    if (!valid_ent(ent) || !g_prog[ent].active) return true;
    fastmove::FastMoveApiV2* api = resolve();
    if (api && is_combat_abort) {
        const fastmove::FastMoveSlot& slot = api->slots[ent];
        if (slot.applied_generation == g_prog[ent].generation && slot.handed_off_tail != 0u) {
            return false;  // mid-air FM_TAIL: refuse combat abort
        }
    }
    g_prog[ent].active = false;
    if (api) {
        api->slots[ent].mode = fastmove::FM_OFF;
        g_shadow[ent].last_mode = fastmove::FM_OFF;
    }
    return true;
}

}  // namespace fmglue

void trace_fastmove_poly_clear() {
    fmglue::poly_clear();
}

void trace_fastmove_poly_loaded() {
    fmglue::poly_loaded();
}

void trace_fastmove_reset(const char* why) {
    fmglue::reset(why);
}

bool trace_fastmove_dispatch(botnav::opcodes::BotOp op) {
    using botnav::opcodes::BotOp;
    if (op == BotOp::kFmOffV1) {
        ++fmglue::g_calls;
        if (!arg_given(1) || arg_type(1) != kTypeInt) { Scr_AddInt(0); return true; }
        const int ent = Scr_GetInt(1);
        fastmove::FastMoveApiV2* p = fmglue::resolve();
        if (!p || !fmglue::valid_ent(ent)) { Scr_AddInt(0); return true; }
        // Defense-in-depth (Catch B2): active BPR1 programs are disarmed only by fm_prog_abort_v1 / poll / reset.
        if (fmglue::prog_still_live(ent)) { Scr_AddInt(0); return true; }
        p->slots[ent].mode = fastmove::FM_OFF;
        fmglue::g_shadow[ent].last_mode = fastmove::FM_OFF;
        fmglue::g_shadow[ent].has_want = false;
        Scr_AddInt(1);
        return true;
    }
    if (op == BotOp::kFmPathV1 || op == BotOp::kFmLinkV1) {
        ++fmglue::g_calls;
        if (!arg_given(1) || arg_type(1) != kTypeInt ||
            !arg_given(2) || arg_type(2) != kTypeVector ||
            !arg_given(3) || arg_type(3) != kTypeInt) {
            Scr_AddInt(0);
            return true;
        }
        const int ent = Scr_GetInt(1);
        float v[3] = {};
        Scr_GetVector(2, v);
        std::uint32_t flags = static_cast<std::uint32_t>(Scr_GetInt(3));
        if (op == BotOp::kFmLinkV1) flags |= fmglue::kFlagLink;
        Scr_AddInt(fmglue::set_target(ent, Vec3{v[0], v[1], v[2]}, flags) ? 1 : 0);
        fmglue::maybe_heartbeat();
        return true;
    }
    if (op == BotOp::kFmAimV1) {
        ++fmglue::g_calls;
        if (!arg_given(1) || arg_type(1) != kTypeInt ||
            !arg_given(2) || arg_type(2) != kTypeInt ||
            !arg_given(3) || arg_type(3) != kTypeVector) {
            return true;
        }
        const int ent = Scr_GetInt(1);
        const int combat = Scr_GetInt(2);
        float want[3] = {};
        Scr_GetVector(3, want);
        fastmove::FastMoveApiV2* p = fmglue::resolve();
        if (!p || !fmglue::valid_ent(ent)) return true;
        fastmove::FastMoveSlot& slot = p->slots[ent];
        fmglue::Shadow& sh = fmglue::g_shadow[ent];
        int dll_owns = 0;
        if (fmglue::g_prog[ent].active) {
            const bool in_tail = (slot.applied_generation == fmglue::g_prog[ent].generation && slot.handed_off_tail != 0u);
            if (in_tail) {
                // (FM_TAIL): player owns view unconditionally; read-only spring sync.
                slot.combat_aim_active = 0u;
                dll_owns = 1;
            } else {
                // (FM_APPROACH_B): yield view on combat; otherwise preserve ProgHdr want_pitch/want_yaw (Rule 7).
                slot.combat_aim_active = (combat != 0) ? 1u : 0u;
                dll_owns = (combat == 0) ? 1 : 0;
            }
        } else {
            slot.combat_aim_active = (combat != 0) ? 1u : 0u;
            if (combat == 0) {
                sh.want_pitch = want[0];
                sh.want_yaw = want[1];
                sh.has_want = true;
                slot.approach.want_pitch = want[0];
                slot.approach.want_yaw = want[1];
            } else {
                sh.has_want = false;
            }
            dll_owns = (combat == 0 && slot.mode != fastmove::FM_OFF) ? 1 : 0;
        }
        Scr_MakeArray();
        Scr_AddFloat(slot.live_spring.pitch); Scr_AddArray();
        Scr_AddFloat(slot.live_spring.yaw);   Scr_AddArray();
        Scr_AddFloat(slot.live_spring.wp);    Scr_AddArray();
        Scr_AddFloat(slot.live_spring.wy);    Scr_AddArray();
        Scr_AddInt(dll_owns);                 Scr_AddArray();
        return true;
    }
    if (op == BotOp::kFmSeedV1) {
        ++fmglue::g_calls;
        if (!arg_given(1) || arg_type(1) != kTypeInt ||
            !arg_given(2) || arg_type(2) != kTypeVector ||
            !arg_given(3) || (arg_type(3) != kTypeFloat && arg_type(3) != kTypeInt)) {
            Scr_AddInt(0);
            return true;
        }
        const int ent = Scr_GetInt(1);
        float v[3] = {};
        Scr_GetVector(2, v);
        const float wy = (arg_type(3) == kTypeFloat) ? Scr_GetFloat(3) : static_cast<float>(Scr_GetInt(3));
        fastmove::FastMoveApiV2* p = fmglue::resolve();
        if (!p || !fmglue::valid_ent(ent)) { Scr_AddInt(0); return true; }
        fastmove::FastMoveSlot& slot = p->slots[ent];
        const fastmove::SpringState seed{v[0], v[1], v[2], wy};
        slot.seed_spring = seed;
        slot.live_spring = seed;
        ++slot.spring_seed_seq;
        slot.combat_aim_active = 0u;
        Scr_AddInt(1);
        return true;
    }
    if (op == BotOp::kFmStatsV1) {
        ++fmglue::g_calls;
        const int ent = (arg_given(1) && arg_type(1) == kTypeInt) ? Scr_GetInt(1) : -1;
        std::uint32_t pm = 0u, lm = 0u, r1 = 0u, r9 = 0u;
        fmglue::sum_counters(fmglue::resolve(), ent, &pm, &lm, &r1, &r9);
        Scr_MakeArray();
        Scr_AddInt(static_cast<int>(pm)); Scr_AddArray();
        Scr_AddInt(static_cast<int>(lm)); Scr_AddArray();
        Scr_AddInt(static_cast<int>(r1)); Scr_AddArray();
        Scr_AddInt(static_cast<int>(r9)); Scr_AddArray();
        return true;
    }
    if (op == BotOp::kFmPolyLineV1) {
        ++fmglue::g_calls;
        // IW5 Scr_MakeArray (0x0056ade0) calls Scr_ClearOutParams (0x00569010) and zeroes inparamcount
        // [0x20b4a98], so EVERY arg_given / arg_type / Scr_Get* read MUST happen BEFORE Scr_MakeArray().
        auto ret_zero = []() -> bool {
            Scr_MakeArray();
            Scr_AddInt(0); Scr_AddArray();
            return true;
        };
        if (!arg_given(1) || arg_type(1) != kTypeInt || !polyg::pg_loaded) {
            return ret_zero();
        }
        const int ent = Scr_GetInt(1);
        if (!fmglue::valid_ent(ent)) {
            return ret_zero();
        }
        const polyg::Slot& ps = polyg::pg_slot[ent];
        const botnav::poly::Route& r = ps.route;
        if (ps.level != polyg::pg_level || !r.found || r.cursor >= r.targets.size()) {
            return ret_zero();
        }
        const botnav::poly::Target& T = r.targets[r.cursor];
        if (T.stretch >= r.steer.size()) {
            return ret_zero();
        }
        const botnav::poly::Stretch& st = r.steer[T.stretch];
        int mode_tag = 0;
        std::uint32_t pair_idx = 0u;
        botnav::poly::V3 take_pt{}, land_pt{};
        if (!T.link && st.is_line) {
            // Verify W_line -> following link stretch pair agreement (Catch + nav 7d5a).
            if (T.stretch + 1u >= r.steer.size() || !r.steer[T.stretch + 1u].link ||
                st.pair != r.steer[T.stretch + 1u].pair) {
                return ret_zero();
            }
            mode_tag = 1;
            pair_idx = st.pair;
            take_pt = r.steer[T.stretch + 1u].take;
            land_pt = r.steer[T.stretch + 1u].land;
        } else if (T.link) {
            mode_tag = 2;
            pair_idx = st.pair;
            take_pt = st.take;
            land_pt = st.land;
        } else {
            return ret_zero();
        }
        if (pair_idx >= polyg::pg_poly.pairs.size()) {
            return ret_zero();
        }
        const std::uint32_t link_id = polyg::pg_poly.pairs[pair_idx].link;
        if (link_id >= polyg::pg_poly.f.links.size()) {
            return ret_zero();
        }
        const botnav::poly::Link& L = polyg::pg_poly.f.links[link_id];
        if (L.source != 1u) {
            return ret_zero();
        }
        const std::int32_t conn_idx = fmglue::resolve_conn_for_link(link_id);
        const float tv[3] = {static_cast<float>(take_pt.x), static_cast<float>(take_pt.y), static_cast<float>(take_pt.z)};
        const float lv[3] = {static_cast<float>(land_pt.x), static_cast<float>(land_pt.y), static_cast<float>(land_pt.z)};
        Scr_MakeArray();
        Scr_AddInt(mode_tag);                              Scr_AddArray();  // [0] 1=W_line, 2=direct link
        Scr_AddInt(static_cast<int>(link_id));             Scr_AddArray();  // [1] link_id
        Scr_AddInt(static_cast<int>(conn_idx));            Scr_AddArray();  // [2] conn_idx (-1 if unresolved)
        Scr_AddInt(static_cast<int>(L.line_rule));         Scr_AddArray();  // [3] line_rule
        Scr_AddFloat(L.line_lf);                           Scr_AddArray();  // [4] line_lf
        Scr_AddFloat(L.line_room);                         Scr_AddArray();  // [5] line_room
        Scr_AddFloat(L.line_ahead);                        Scr_AddArray();  // [6] line_ahead
        Scr_AddFloat(L.line_axis_yaw);                     Scr_AddArray();  // [7] line_axis_yaw
        Scr_AddFloat(L.line_entry_speed);                  Scr_AddArray();  // [8] line_entry_speed
        Scr_AddInt(static_cast<int>(L.line_flags));        Scr_AddArray();  // [9] line_flags
        Scr_AddVector(tv);                                 Scr_AddArray();  // [10] take_xyz
        Scr_AddVector(lv);                                 Scr_AddArray();  // [11] land_xyz
        return true;
    }
    if (op == BotOp::kFmProgArmV1) {
        ++fmglue::g_calls;
        if (!arg_given(1) || arg_type(1) != kTypeInt ||
            !arg_given(2) || arg_type(2) != kTypeInt) {
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
            return true;
        }
        const int ent = Scr_GetInt(1);
        const int link_id_i = Scr_GetInt(2);
        int health = (arg_given(3) && arg_type(3) == kTypeInt) ? Scr_GetInt(3) : 100;
        if (health < 0) health = 0;
        const int now_ms = level_time();
        if (!fmglue::valid_ent(ent) || link_id_i < 0) {
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
            return true;
        }
        fmglue::EntityKinematics k{};
        const bool have_k = fmglue::read_entity_kinematics(ent, &k);
        const float cur_spd = have_k ? std::sqrt(k.vx * k.vx + k.vy * k.vy) : 0.0f;
        const float cur_yaw = (have_k && cur_spd > 1.0f) ? (std::atan2(k.vy, k.vx) * fastmove::kRad2Deg) : 0.0f;
        const int cur_gnd = (have_k && k.ground_entity != fastmove::kEntityNone) ? 1 : 0;
        auto emit_arm_refuse = [&](const char* cause, int conn_i, int pid_i, int kind_i) {
            fmglue::push_navprog_event(ent, now_ms, link_id_i, conn_i, pid_i, kind_i, cause, now_ms,
                                       k.x, k.y, k.z, cur_yaw, cur_spd, 0.0f, 0.0f,
                                       0, 0, 0, cur_spd, 0, -1,
                                       k.x, k.y, k.z, 0.0f, 0.0f, cur_gnd, 0, cur_spd);
        };
        fastmove::FastMoveApiV2* api = fmglue::resolve();
        if (!api || !polyg::pg_loaded || !fmglue::g_bpr_loaded) {
            emit_arm_refuse("refuse_nolink", -1, -1, -1);
            return true;
        }
        const std::uint32_t link_id = static_cast<std::uint32_t>(link_id_i);
        const std::int32_t conn_idx = fmglue::resolve_conn_for_link(link_id);
        if (conn_idx < 0) {
            emit_arm_refuse("refuse_nolink", -1, -1, -1);
            return true;
        }
        if (now_ms != fmglue::g_decode_frame_ms) {
            fmglue::g_decode_frame_ms = now_ms;
            fmglue::g_decode_spent_us = 0;
        }
        bool deferred = false;
        std::string dwhy;
        const botnav::program_store::DecodedConnection* dc = fmglue::g_bpr_store.get_connection_budgeted(
            static_cast<std::size_t>(conn_idx), fmglue::kDecodeBudgetUs, fmglue::g_decode_spent_us,
            micros, &deferred, &dwhy);
        if (deferred) {
            emit_arm_refuse("refuse_budget", conn_idx, -1, -1);
            return true;
        }
        if (!dc || dc->programs.empty()) {
            emit_arm_refuse("refuse_nolink", conn_idx, -1, -1);
            return true;
        }
        const int max_dmg = (health > 1) ? (std::min)(health - 1, 99) : 0;
        bool saw_dmg_refuse = false;
        bool saw_abi512_refuse = false;
        const botnav::program_store::DecodedProgram* best_moving = nullptr;
        const botnav::program_store::DecodedProgram* best_rest = nullptr;
        for (const auto& dp : dc->programs) {
            const auto& ph = dp.hdr;
            if (static_cast<int>(ph.damage) >= health || static_cast<int>(ph.damage) > max_dmg) {
                saw_dmg_refuse = true;
                continue;
            }
            if (dp.last_change_piece >= fastmove::kFastMoveMaxTail) {
                saw_abi512_refuse = true;
                continue;
            }
            const bool is_moving = (ph.target_speed > 1.0f) && ((ph.flags & botnav::program_store::kProgRestOnly) == 0u);
            if (is_moving) {
                if (!best_moving || ph.time_s < best_moving->hdr.time_s) best_moving = &dp;
            } else {
                if (!best_rest || ph.time_s < best_rest->hdr.time_s) best_rest = &dp;
            }
        }
        // Plan rule: never stop for a move that has a feasible moving-entry program.
        const botnav::program_store::DecodedProgram* chosen = best_moving ? best_moving : best_rest;
        if (!chosen) {
            const char* cause = saw_dmg_refuse ? "refuse_damage"
                                               : (saw_abi512_refuse ? "refuse_abi512" : "refuse_nolink");
            emit_arm_refuse(cause, conn_idx, -1, -1);
            return true;
        }

        fastmove::FastMoveSlot& slot = api->slots[ent];
        const char* fwhy = nullptr;
        if (!botnav::program_store::fill_fastmove_slot(*chosen, slot, &fwhy)) {
            emit_arm_refuse("refuse_abi512", conn_idx, static_cast<int>(chosen->hdr.program_id),
                            static_cast<int>(chosen->hdr.kind));
            return true;
        }
        slot.enforce_entry_window = 1u;
        slot.allow_unknown_phase = 0u;  // locked off for Stage 2b
        slot.max_across = fmglue::kMaxAcrossU;
        slot.spring_params = fastmove::SpringParams{4.0f, 0.2f, 0.7f, 0.0f};
        slot.combat_aim_active = 0u;
        ++slot.generation;
        slot.mode = fastmove::FM_APPROACH_B;

        fmglue::ProgExec& pe = fmglue::g_prog[ent];
        pe = fmglue::ProgExec{};
        pe.active = true;
        pe.handoff_seen = false;
        pe.link_id = link_id;
        pe.conn_idx = static_cast<std::uint32_t>(conn_idx);
        pe.program_id = chosen->hdr.program_id;
        pe.kind = chosen->hdr.kind;
        pe.damage = chosen->hdr.damage;
        pe.generation = slot.generation;
        pe.tail_len = static_cast<std::uint32_t>(chosen->hdr.tail_pieces);
        pe.armed_ms = now_ms;
        pe.handoff_ms = 0;
        pe.last_poll_ms = now_ms;
        pe.target_speed = chosen->hdr.target_speed;
        pe.land_x = chosen->hdr.land_xyz[0];
        pe.land_y = chosen->hdr.land_xyz[1];
        pe.land_z = chosen->hdr.land_xyz[2];
        pe.entry_x = chosen->hdr.entry_xyz[0];
        pe.entry_y = chosen->hdr.entry_xyz[1];
        pe.entry_z = chosen->hdr.entry_xyz[2];
        pe.axis_yaw = slot.approach.axis_yaw;

        fmglue::g_shadow[ent].last_mode = fastmove::FM_APPROACH_B;
        fmglue::g_shadow[ent].has_want = false;

        Scr_MakeArray();
        Scr_AddInt(1);                               Scr_AddArray();  // [0] armed OK
        Scr_AddInt(static_cast<int>(pe.conn_idx));   Scr_AddArray();  // [1] conn_idx
        Scr_AddInt(static_cast<int>(pe.program_id)); Scr_AddArray();  // [2] program_id
        Scr_AddInt(static_cast<int>(pe.kind));       Scr_AddArray();  // [3] kind
        Scr_AddInt(static_cast<int>(pe.tail_len));   Scr_AddArray();  // [4] tail_len
        fmglue::maybe_heartbeat();
        return true;
    }
    if (op == BotOp::kFmProgPollV1) {
        ++fmglue::g_calls;
        if (!arg_given(1) || arg_type(1) != kTypeInt) {
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
            return true;
        }
        const int ent = Scr_GetInt(1);
        if (!fmglue::valid_ent(ent) || !fmglue::g_prog[ent].active) {
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
            return true;
        }
        fastmove::FastMoveApiV2* api = fmglue::resolve();
        fmglue::ProgExec& pe = fmglue::g_prog[ent];
        const int now_ms = level_time();
        pe.last_poll_ms = now_ms;
        if (!api) {
            pe.active = false;
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
            return true;
        }
        fastmove::FastMoveSlot& slot = api->slots[ent];
        const bool gen_live = (slot.applied_generation == pe.generation);

        // 1. Pre-entry window / C2 phase refusal latched by bottickfix.dll at exact 3 ms piece.
        if (gen_live && slot.receipt.state >= fastmove::HANDOFF_REFUSE_SPEED) {
            const char* cause = "refuse_phase";
            if (slot.receipt.state == fastmove::HANDOFF_REFUSE_SPEED) cause = "refuse_window_speed";
            else if (slot.receipt.state == fastmove::HANDOFF_REFUSE_HEADING) cause = "refuse_window_heading";
            else if (slot.receipt.state == fastmove::HANDOFF_REFUSE_LATERAL) cause = "refuse_window_lateral";
            fmglue::ProgExec snap = pe;
            pe.active = false;
            slot.mode = fastmove::FM_OFF;
            fmglue::g_shadow[ent].last_mode = fastmove::FM_OFF;
            fmglue::push_prog_finish_from_slot(ent, snap, slot, cause, now_ms, true);
            return true;
        }

        // 2. Handoff into FM_TAIL observed.
        if (gen_live && slot.handed_off_tail != 0u) {
            if (!pe.handoff_seen) {
                pe.handoff_seen = true;
                pe.handoff_ms = (slot.receipt.t_ms > 0) ? slot.receipt.t_ms : now_ms;
            }
            if (slot.tail_idx >= pe.tail_len) {
                fmglue::EntityKinematics k{};
                const bool have_k = fmglue::read_entity_kinematics(ent, &k);
                const float dx = k.x - pe.land_x;
                const float dy = k.y - pe.land_y;
                const float tdist = std::sqrt(dx * dx + dy * dy);
                const float tdz = k.z - pe.land_z;
                const bool on_gnd = have_k && (k.ground_entity != fastmove::kEntityNone);
                const char* cause = "missed_dist";
                if (tdist <= 48.0f && std::fabs(tdz) <= 18.0f) cause = on_gnd ? "landed" : "missed_air";
                else if (!on_gnd) cause = "missed_air";
                fmglue::ProgExec snap = pe;
                pe.active = false;
                slot.mode = fastmove::FM_OFF;
                fmglue::g_shadow[ent].last_mode = fastmove::FM_OFF;
                // Advance polygon route cursor past the completed W_line and/or L targets so neighbor-polygon
                // or off-cell coast landings never re-arm the same link on the next botnav_poly_next call.
                if (std::strcmp(cause, "landed") == 0 && polyg::pg_loaded) {
                    polyg::Slot& ps = polyg::pg_slot[ent];
                    botnav::poly::Route& r = ps.route;
                    if (ps.level == polyg::pg_level && r.found) {
                        while (r.cursor < r.targets.size()) {
                            const botnav::poly::Target& T = r.targets[r.cursor];
                            if (T.stretch >= r.steer.size()) break;
                            const botnav::poly::Stretch& st = r.steer[T.stretch];
                            const bool match_wl = (!T.link && st.is_line &&
                                                   st.pair < polyg::pg_poly.pairs.size() &&
                                                   polyg::pg_poly.pairs[st.pair].link == snap.link_id);
                            const bool match_lnk = (T.link &&
                                                    st.pair < polyg::pg_poly.pairs.size() &&
                                                    polyg::pg_poly.pairs[st.pair].link == snap.link_id);
                            if (!match_wl && !match_lnk) break;
                            ++r.cursor;
                            if (match_lnk) break;
                        }
                    }
                }
                fmglue::push_prog_finish_from_slot(ent, snap, slot, cause, now_ms, false);
                return true;
            }
            const int tail_budget_ms = (std::max)(3000, static_cast<int>(pe.tail_len) * 4 + 1000);
            if (now_ms - pe.handoff_ms > tail_budget_ms) {
                fmglue::ProgExec snap = pe;
                pe.active = false;
                slot.mode = fastmove::FM_OFF;
                fmglue::g_shadow[ent].last_mode = fastmove::FM_OFF;
                fmglue::push_prog_finish_from_slot(ent, snap, slot, "aborted_timeout", now_ms, false);
                return true;
            }
            Scr_MakeArray(); Scr_AddInt(2); Scr_AddArray();  // [0]=2: FM_TAIL in progress
            return true;
        }

        // 3. Still in FM_APPROACH_B.
        if (now_ms - pe.armed_ms > 6000) {
            fmglue::ProgExec snap = pe;
            pe.active = false;
            slot.mode = fastmove::FM_OFF;
            fmglue::g_shadow[ent].last_mode = fastmove::FM_OFF;
            fmglue::push_prog_finish_from_slot(ent, snap, slot, "aborted_timeout", now_ms, true);
            return true;
        }
        Scr_MakeArray(); Scr_AddInt(1); Scr_AddArray();  // [0]=1: FM_APPROACH_B in progress
        return true;
    }
    if (op == BotOp::kFmProgAbortV1) {
        ++fmglue::g_calls;
        if (!arg_given(1) || arg_type(1) != kTypeInt) {
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
            return true;
        }
        const int ent = Scr_GetInt(1);
        std::string reason = "aborted_stale";
        if (arg_given(2) && arg_type(2) == kTypeString) {
            const char* s = Scr_GetString(2);
            if (s && s[0]) reason = s;
        }
        if (!fmglue::valid_ent(ent) || !fmglue::g_prog[ent].active) {
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
            return true;
        }
        fastmove::FastMoveApiV2* api = fmglue::resolve();
        // Race guard (0..49 ms window): if bottickfix.dll already handed off into FM_TAIL on this frame
        // before GSC polled fm_prog_poll_v1, refuse combat abort so mid-air view lock holds cleanly.
        if (api && reason == "aborted_combat") {
            const fastmove::FastMoveSlot& slot = api->slots[ent];
            if (slot.applied_generation == fmglue::g_prog[ent].generation && slot.handed_off_tail != 0u) {
                Scr_MakeArray(); Scr_AddInt(2); Scr_AddArray();
                return true;
            }
        }
        fmglue::ProgExec snap = fmglue::g_prog[ent];
        fmglue::g_prog[ent].active = false;
        const int now_ms = level_time();
        if (api) {
            fastmove::FastMoveSlot& slot = api->slots[ent];
            if (!snap.handoff_seen && slot.applied_generation == snap.generation && slot.handed_off_tail != 0u) {
                snap.handoff_seen = true;
                snap.handoff_ms = (slot.receipt.t_ms > 0) ? slot.receipt.t_ms : now_ms;
            }
            slot.mode = fastmove::FM_OFF;
            fmglue::g_shadow[ent].last_mode = fastmove::FM_OFF;
            fmglue::push_prog_finish_from_slot(ent, snap, slot, reason.c_str(), now_ms, !snap.handoff_seen);
        } else {
            Scr_MakeArray(); Scr_AddInt(0); Scr_AddArray();
        }
        return true;
    }
    return false;
}
