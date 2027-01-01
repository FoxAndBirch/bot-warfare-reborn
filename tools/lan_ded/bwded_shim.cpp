// bwded.dll -- in-game LAN private-match shim for Bot Warfare Reborn.
//
// Dedicated client-side shim DLL (keeps server-only botnav.dll untouched).
// Inert unless the process is a game client started with -lan, or the server that bwded-host.exe started
// ("+set bw_ded_rules 1"), where it only sets each level's rules (bwded_rules.hpp, server_game_init below).
// Hooks xpartygo ONLY by swapping the aligned data pointer at [0x013071d0]
// (never patches code bytes; never collides with Plutonium's live e9 detour on 0x0048f1a0).
// In S3 (D1a), normal START GAME diverts to a local dedicated server when LAN + mod +
// bw_ded_enable (default ON); setting bw_ded_enable=0 or bw_ded_bypass_once=1 falls
// through cleanly to stock 0x0048f1a0. Every press logs which handler ran.
#include <plutonium_sdk.hpp>

#include "bwded_shim_logic.hpp"
#include "bwded_rules.hpp"
#include "bwded_host_core.hpp"
#include "bwded_dvars.inc"

#include <atomic>
#include <ctime>
#include <mutex>
#include <thread>

namespace {

using namespace bwded;

// Engine function signatures (verified against IW5 retail binary)
using CmdHandlerFn = void(__cdecl*)();
using CmdAddCommandFn = void(__cdecl*)(const char* name, CmdHandlerFn fn, void* cmd_struct);
using CbufAddTextFn = void(__cdecl*)(int local_client_num, const char* text);
using DvarGetBoolFn = bool(__cdecl*)(const char* name);
using DvarGetIntFn = int(__cdecl*)(const char* name);
using DvarGetStringFn = const char*(__cdecl*)(const char* name);
using DvarGetVariantStringFn = const char*(__cdecl*)(const char* name);
using MatchRulesGetStateFn = void*(__cdecl*)();
using MatchRulesLoadDSRFn = bool(__cdecl*)(const char* name);
using MatchRulesSaveDSRFn = bool(__cdecl*)(const void* state, const char* name);
using CgScoresUpFn = void(__cdecl*)(int local_client_num);

// Engine cmd_function_t struct layout [0]=next [1]=name [2]=function (I3)
struct CmdFunctionSlot {
    void* next = nullptr;
    const char* name = nullptr;
    CmdHandlerFn fn = nullptr;
};

HMODULE g_self_module = nullptr;
LaunchInfo g_launch;
fs::path g_plugins_dir;
fs::path g_plutonium_root;
fs::path g_log_path;
std::mutex g_log_mu;

std::atomic<bool> g_armed{false};
std::atomic<bool> g_hooked{false};
std::atomic<bool> g_commands_registered{false};
std::atomic<bool> g_session_active{false};
std::atomic<bool> g_session_connected{false};
std::atomic<bool> g_session_stopping{false};
std::atomic<bool> g_poll_stop{false};
std::atomic<bool> g_arm_stop{false};
std::atomic<bool> g_return_ran{false};
std::atomic<bool> g_restore_done{false};

CmdFunctionSlot g_cmd_ping;
CmdFunctionSlot g_cmd_stop;
CmdFunctionSlot g_cmd_return;
CmdFunctionSlot g_cmd_restore;
CmdFunctionSlot g_cmd_roll_lobby;
CmdFunctionSlot g_cmd_refresh_usermaps;
CmdFunctionSlot g_cmd_nm_open;

std::mutex g_session_mu;
HANDLE g_host_proc = nullptr;
uint32_t g_host_pid = 0;
fs::path g_active_request_path;
fs::path g_active_status_path;
std::string g_last_popup_status;
ReturnSnapshot g_return_snap;
int g_active_port = 0;
std::vector<LobbyBotEntry> g_lobby_roster;
LobbyRollResult g_lobby_roll_result;
std::string g_lobby_roll_sig;
int g_last_auto_chem = -1;
uint32_t g_lobby_gen = 0;
bool g_usermaps_published = false;
std::string g_last_usermaps_csv;
size_t g_last_usermaps_count = 0;
std::vector<std::string> g_stock_map_ids;
bool g_stock_filter_published = false;
bool g_last_stock_filter_active = false;
std::set<std::string> g_last_missing_stock_maps;
std::thread g_poll_thread;
std::thread g_arm_thread;

void log_line(const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_log_mu);
    if (g_log_path.empty()) return;
    std::ofstream out(g_log_path, std::ios::app | std::ios::binary);
    if (!out) return;
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    char ts[32];
    std::snprintf(ts, sizeof(ts), "%02u:%02u:%02u.%03u ",
                  st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    out << ts << "[bwded] " << msg << "\n";
}

bool seh_read_mem(uintptr_t addr, void* buf, size_t len) {
    __try {
        std::memcpy(buf, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool read_conn_state(int* out) {
    if (!out) return false;
    int32_t v = 0;
    if (!seh_read_mem(kAddrConnState, &v, sizeof(v))) return false;
    *out = static_cast<int>(v);
    return true;
}

bool read_active_menu(int* out) {
    if (!out) return false;
    int32_t v = 0;
    if (!seh_read_mem(kAddrActiveMenu, &v, sizeof(v))) return false;
    *out = static_cast<int>(v);
    return true;
}

void sleep_interruptible_ms(int total_ms) {
    int slept = 0;
    while (slept < total_ms && !g_poll_stop.load()) {
        const int step = std::min(50, total_ms - slept);
        std::this_thread::sleep_for(std::chrono::milliseconds(step));
        slept += step;
    }
}

// Thread-safe string dvar reader for known type-7 string dvars (e.g. bw_lobby_roll_spec):
// uses Dvar_GetString (0x5bdd90 -> Dvar_FindVar reader lock), NEVER calls va()/TLS.
size_t seh_read_string_dvar_raw(const char* name, char* buf, size_t cap) {
    if (!buf || cap == 0) return 0;
    auto get_cstr = reinterpret_cast<DvarGetStringFn>(kFnDvarGetString);
    __try {
        const char* p = get_cstr(name);
        if (!p || reinterpret_cast<uintptr_t>(p) < 0x10000) return 0;
        size_t n = 0;
        while (n + 1 < cap && p[n] != '\0') {
            buf[n] = p[n];
            ++n;
        }
        buf[n] = '\0';
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        buf[0] = '\0';
        return 0;
    }
}

std::string seh_read_string_dvar(const char* name) {
    char buf[512] = {};
    const size_t n = seh_read_string_dvar_raw(name, buf, sizeof(buf));
    return std::string(buf, n);
}

// Main-thread only: Dvar_GetVariantString (0x5bddc0) writes into IW5's 2-slot va() ring
// buffer (0x5c2cf0). Copying immediately into an owning std::string guarantees no two
// variant pointers can ever alias or overwrite each other across consecutive calls.
std::string get_str_copy(const char* name) {
    auto fn = reinterpret_cast<DvarGetVariantStringFn>(kFnDvarGetVariantString);
    const char* raw = fn(name);
    return raw ? std::string(raw) : std::string();
}

void queue_cmd(const std::string& cmd) {
    auto fn = reinterpret_cast<CbufAddTextFn>(kFnCbufAddText);
    fn(0, cmd.c_str());
}

void set_popup_status(const std::string& msg) {
    const std::string clean = sanitize_cfg_value(msg);
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        g_last_popup_status = clean;
    }
    const bool is_failed = (clean.rfind("FAILED", 0) == 0);
    queue_cmd("set bw_ded_status \"" + clean + "\"\nset bw_ded_failed \"" + (is_failed ? "1" : "0") + "\"\n");
}

// Fail-closed arm error reporter: NEVER calls queue_cmd() or any engine function.
// Writes diagnostic text to plugins/bwded/arm_error.txt and log_line only.
void report_arm_error(const std::string& reason) {
    log_line("NOT ARMED (" + reason + ")");
    if (!g_plugins_dir.empty()) {
        write_file_atomic(g_plugins_dir / "bwded" / kArmErrorFileName,
                          format_arm_error_msg(reason) + "\n");
    }
}

int pick_free_udp_port() {
    int last_port = 0;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        last_port = g_active_port;
    }
    return select_next_udp_port(last_port, is_udp_port_free);
}

void signal_host_stop() {
    fs::path req_path;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        req_path = g_active_request_path;
    }
    if (req_path.empty() && !g_plutonium_root.empty()) {
        req_path = g_plutonium_root / "storage" / "iw5" / "bwded" / "request.json";
    }
    if (req_path.empty()) return;
    std::string txt;
    JsonVal j = JsonVal::make_obj();
    if (read_file_text(req_path, &txt)) {
        json_parse(txt, &j);
        if (j.type != JsonVal::kObj) j = JsonVal::make_obj();
    }
    j.obj["stop"] = JsonVal::make_bool(true);
    write_file_atomic(req_path, json_dump(j) + "\n");
}

// Wait up to `wait_ms` for bwded-host.exe to finish take_out() and exit cleanly.
// When `respect_poll_stop` is true, aborts in <=50 ms if Start Game sets g_poll_stop.
void wait_for_host_exit(uint32_t host_pid, uint32_t wait_ms, bool respect_poll_stop = false) {
    HANDLE wait_h = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        if (g_host_proc && (host_pid == 0 || g_host_pid == host_pid)) {
            DuplicateHandle(GetCurrentProcess(), g_host_proc, GetCurrentProcess(), &wait_h,
                            SYNCHRONIZE, FALSE, 0);
        }
    }
    if (!wait_h && host_pid != 0) {
        wait_h = OpenProcess(SYNCHRONIZE, FALSE, host_pid);
    }
    if (!wait_h && !g_plugins_dir.empty()) {
        const fs::path marker_path = g_plugins_dir / kMarkerName;
        SessionMarker m;
        if (read_marker(marker_path, &m) && m.host_pid != 0) {
            wait_h = open_verified_session_process(
                m.host_pid, m.host_start_ft, marker_path, SessionPidKind::kHost, 0);
        }
    }
    if (!wait_h) return;
    const bool exited = wait_handle_interruptible(
        wait_ms, &g_poll_stop, respect_poll_stop,
        [&](uint32_t slice_ms) { return WaitForSingleObject(wait_h, slice_ms) == WAIT_OBJECT_0; });
    const char* outcome = exited ? "exited"
                        : (respect_poll_stop && g_poll_stop.load()) ? "interrupted"
                        : "timeout";
    log_line("wait_for_host_exit(" + std::to_string(wait_ms) + " ms): wait=" + outcome);
    CloseHandle(wait_h);
}

// Synchronously ask bwded-host.exe to stop and wait up to `wait_ms` so take_out() completes cleanly.
void stop_and_wait_host(uint32_t wait_ms) {
    g_session_stopping.store(true);
    signal_host_stop();
    wait_for_host_exit(0, wait_ms);
}

void __cdecl cmd_bw_ded_ping() {
    // IW5 has no `echo` console command; log cleanly to bwded_<pid>.log
    // and update bw_ded_status without triggering "Unknown cmd echo".
    log_line("bw_ded_ping OK (main thread)");
    set_popup_status("bwded shim alive");
}

void __cdecl cmd_bw_ded_stop() {
    log_line("bw_ded_stop requested");
    g_session_stopping.store(true);
    signal_host_stop();
    set_popup_status("Stopping bot server...");
}

void __cdecl cmd_bw_ded_return() {
    // S4 (F4 / I14): reopen Private Match lobby on main thread after disconnect.
    log_line("bw_ded_return: reopening private match lobby");
    queue_cmd(build_return_lobby_cmds());
    g_return_ran.store(true);
}

void __cdecl cmd_bw_ded_restore() {
    // S4 (I14 / I15): runs AFTER lobby onOpen (exec dvar_defaults.cfg) has finished.
    ReturnSnapshot snap;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        snap = g_return_snap;
    }
    if (snap.valid) {
        auto get_bool = reinterpret_cast<DvarGetBoolFn>(kFnDvarGetBool);
        auto get_rules_state = reinterpret_cast<MatchRulesGetStateFn>(kFnMatchRulesGetState);
        auto load_dsr = reinterpret_cast<MatchRulesLoadDSRFn>(kFnMatchRulesLoadDSR);
        void* state_obj = get_rules_state();
        void* rules_buf = nullptr;
        if (state_obj) {
            seh_read_mem(reinterpret_cast<uintptr_t>(state_obj) + 8, &rules_buf, sizeof(rules_buf));
        }
        const bool online = get_bool("onlinegame");
        const bool priv = get_bool("xblive_privatematch");
        const SiteCheckResult site = verify_sites(
            kRestoreCodeSites, reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)), seh_read_mem);
        // Reload .dsr FIRST (0x6bb470 -> 0x56fb40 -> 0x6bbee0 matchrules_refresh runs synchronously),
        // then queue dvar_cmds so ui_mapname, ui_gametype, g_gametype, and managed bots_* dvars
        // are locked in cleanly after any DSR refresh.
        if (!site.ok) {
            log_line("bw_ded_restore: rules not reloaded: " + site.reason);
        } else if (can_reload_recipe_now(online, priv,
                                  reinterpret_cast<uintptr_t>(state_obj),
                                  reinterpret_cast<uintptr_t>(rules_buf))) {
            bool reloaded = false;
            std::string used_arg;
            for (const auto& cand : dsr_reload_candidates(snap.recipe_name)) {
                if (load_dsr(cand.c_str())) {
                    reloaded = true;
                    used_arg = cand;
                    break;
                }
            }
            log_line(std::string("bw_ded_restore: map=") + snap.map_name +
                     " mode=" + snap.gametype +
                     " dvars=" + std::to_string(snap.bot_dvars.size()) +
                     " recipe_reload=" + (reloaded ? ("OK(" + used_arg + ")") : "FAILED"));
        } else {
            log_line("bw_ded_restore: skipped 0x6bb470 reload (I14 guard not met: online=" +
                     std::string(online ? "1" : "0") + " priv=" + (priv ? "1" : "0") + ")");
        }
        const std::string dvar_cmds = build_restore_dvars_cmds(snap);
        if (!dvar_cmds.empty()) {
            queue_cmd(dvar_cmds);
        }
    }
    g_restore_done.store(true);
}

int parse_dvar_int_default(const char* raw, int def_val) {
    if (!raw || raw[0] == '\0') return def_val;
    try {
        return std::stoi(raw);
    } catch (...) {
        return def_val;
    }
}

double parse_dvar_double_default(const char* raw, double def_val) {
    if (!raw || raw[0] == '\0') return def_val;
    try {
        return std::stod(raw);
    } catch (...) {
        return def_val;
    }
}

std::vector<LobbyBotEntry> roll_and_publish_lobby_roster_from_cfg(LobbyRollConfig cfg,
                                                                  bool pace_chunks = false) {
    if (!g_armed.load() || !g_launch.lan || g_launch.dedicated) return {};
    if (!g_plutonium_root.empty()) {
        std::string raw_bots;
        if (read_file_text(resolve_owner_bots_txt_path(g_plutonium_root), &raw_bots)) {
            cfg.owner_names = parse_bots_txt_lines(raw_bots);
        }
    }

    uint32_t next_gen = 0;
    int prev_auto = -1;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        next_gen = g_lobby_gen + 1;
        prev_auto = g_last_auto_chem;
    }
    cfg.seed = make_session_seed("lobby-" + std::to_string(next_gen));
    if (cfg.prev_auto_chem < 0) cfg.prev_auto_chem = prev_auto;

    const std::string cfg_sig = lobby_roll_config_signature(cfg);
    LobbyRollResult rolled = roll_lobby_roster_full(cfg);
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        g_lobby_roster = rolled.roster;
        g_lobby_roll_result = rolled;
        g_lobby_roll_sig = cfg_sig;
        if (rolled.chem_is_auto) g_last_auto_chem = rolled.chem_id;
        g_lobby_gen = next_gen;
    }
    const std::string cmd = build_lobby_roster_dvars_cmd(rolled, next_gen);
    const auto chunks = split_cbuf_cmd_chunks(cmd, 2048);
    for (size_t ci = 0; ci < chunks.size(); ++ci) {
        if (ci > 0 && pace_chunks) std::this_thread::sleep_for(std::chrono::milliseconds(15));
        queue_cmd(chunks[ci]);
    }
    log_line("lobby_roll: gen=" + std::to_string(next_gen) +
             " bots=" + std::to_string(rolled.roster.size()) +
             " humans=" + std::to_string(cfg.human_count) +
             " fill=" + std::to_string(cfg.fill) +
             " mode=" + std::to_string(cfg.fill_mode) +
             " map=" + rolled.resolved_map +
             " gt=" + rolled.gametype +
             " chem=" + std::to_string(rolled.chem_id) + "(" + rolled.chem_label + "," +
             (rolled.chem_is_auto ? "auto" : "locked") + ")" +
             " seed=" + std::to_string(rolled.lobby_seed) +
             " chunks=" + std::to_string(chunks.size()) +
             " skill=" + cfg.skill +
             " own=" + cfg.skill_own_team +
             " rank_mode=" + std::to_string(cfg.loadout_rank_mode));
    return rolled.roster;
}

// Main-thread only (uses Dvar_GetVariantString via get_str_copy, safe with 2-slot va() ring).
LobbyRollConfig read_live_lobby_roll_config_main_thread() {
    LobbyRollConfig cfg;
    cfg.fill = parse_dvar_int_default(get_str_copy("bots_manage_fill").c_str(), 0);
    cfg.fill_mode = parse_dvar_int_default(get_str_copy("bots_manage_fill_mode").c_str(), 0);
    cfg.human_count = std::clamp(parse_dvar_int_default(get_str_copy("party_partyPlayerCountNum").c_str(), 1), 1, kMaxLobbyPlayers);
    const std::string raw_skill = get_str_copy("bots_skill");
    const std::string raw_own = get_str_copy("bots_skill_own_team");
    const std::string raw_gt = get_str_copy("ui_gametype");
    const std::string raw_map = get_str_copy("ui_mapname");
    cfg.skill = !raw_skill.empty() ? raw_skill : "regular";
    cfg.skill_own_team = !raw_own.empty() ? raw_own : "same";
    cfg.gametype = !raw_gt.empty() ? raw_gt : "war";
    cfg.ui_mapname = !raw_map.empty() ? raw_map : "mp_dome";
    cfg.custom_map = get_str_copy("bw_custom_map");
    cfg.custom_map_stock = get_str_copy("bw_custom_map_stock");
    cfg.loadout_rank_mode = parse_dvar_int_default(get_str_copy("bots_loadout_rank").c_str(), -3);
    cfg.loadout_rank_spread = parse_dvar_double_default(get_str_copy("bots_loadout_rank_spread").c_str(), 8.0);
    cfg.loadout_prestige_mode = parse_dvar_int_default(get_str_copy("bots_loadout_prestige").c_str(), -2);
    cfg.random_names = parse_dvar_default_on(get_str_copy("bw_ded_random_names").c_str());
    cfg.owner_name_share_pct = std::clamp(
        parse_dvar_int_default(get_str_copy("bw_ded_owner_name_pct").c_str(), kDefaultOwnerNameSharePct), 0, 100);
    {
        const std::string raw_fem = get_str_copy("bots_personality_femboy");
        if (!raw_fem.empty()) {
            cfg.femboy_chance_pct = std::clamp(parse_dvar_int_default(raw_fem.c_str(), -1), 0, 100);
        }
        const std::string raw_unc = get_str_copy("bots_skill_unc_cameo");
        if (!raw_unc.empty()) {
            cfg.unc_cameo_pct = std::clamp(parse_dvar_int_default(raw_unc.c_str(), 50), 0, 100);
        }
        const std::string raw_chem = get_str_copy("bots_brain_chemistry");
        if (!raw_chem.empty()) {
            const int bc = parse_dvar_int_default(raw_chem.c_str(), -1);
            cfg.brain_chemistry = (bc >= 0 && bc < static_cast<int>(botlobby::kChemCount)) ? bc : -1;
        }
        const std::string raw_pmode = get_str_copy("bots_personality");
        if (!raw_pmode.empty()) {
            cfg.personality_mode = std::clamp(parse_dvar_int_default(raw_pmode.c_str(), 1), 0, 2);
        }
        const std::string raw_pforce = get_str_copy("bots_personality_force");
        if (!raw_pforce.empty()) cfg.personality_force = raw_pforce;
        const std::string raw_pnames = get_str_copy("bots_personality_names");
        if (!raw_pnames.empty()) cfg.personality_names = parse_dvar_default_on(raw_pnames.c_str());
        const std::string raw_str = get_str_copy("bots_personality_streamer");
        if (!raw_str.empty()) cfg.streamer_pct = std::clamp(parse_dvar_int_default(raw_str.c_str(), 50), 0, 100);
        const std::string raw_ab = get_str_copy("bots_personality_actualbot");
        if (!raw_ab.empty()) cfg.actualbot_pct = std::clamp(parse_dvar_int_default(raw_ab.c_str(), 50), 0, 100);
    }
    return cfg;
}

std::vector<LobbyBotEntry> roll_and_publish_lobby_roster() {
    if (!g_armed.load() || !g_launch.lan || g_launch.dedicated) return {};
    return roll_and_publish_lobby_roster_from_cfg(read_live_lobby_roll_config_main_thread(), /*pace_chunks=*/false);
}

// Thread-safe map scanner: uses only g_plutonium_root / g_plugins_dir + SEH-copied type-7 fs_basepath
// (NEVER calls Dvar_GetVariantString / va() / TLS) and publishes non-archived `set bw_usermaps` plus
// `set bw_stock_map_filter` / `set bw_nm_miss_<id>` so bots_nextmatch.lua matches server installed-.ff filtering.
void refresh_usermaps_dvar(bool force = false, bool pace_chunks = false) {
    if (!g_armed.load() || !g_launch.lan || g_launch.dedicated) return;
    const fs::path storage = g_plutonium_root.empty() ? fs::path{} : (g_plutonium_root / "storage" / "iw5");
    std::vector<fs::path> dirs;
    if (!g_plutonium_root.empty()) {
        dirs.push_back(storage / "usermaps");
        dirs.push_back(g_plutonium_root / "usermaps");
    }
    const std::string base = seh_read_string_dvar("fs_basepath");
    if (!base.empty()) {
        dirs.push_back(fs::path(base) / "usermaps");
    }
    const std::vector<std::string> maps = scan_usermaps(dirs);
    const std::string csv = join_usermaps_csv(maps);
    bool should_publish = force;
    size_t prev_count = 0;
    std::vector<std::string> stock_ids;
    std::set<std::string> prev_missing;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        prev_count = g_last_usermaps_count;
        if (!g_usermaps_published || csv != g_last_usermaps_csv) {
            g_usermaps_published = true;
            g_last_usermaps_csv = csv;
            g_last_usermaps_count = std::min(maps.size(), kMaxUsermapsSlots);
            should_publish = true;
        }
        stock_ids = g_stock_map_ids;
        prev_missing = g_last_missing_stock_maps;
    }
    if (should_publish) {
        const auto chunks = split_cbuf_cmd_chunks(format_usermaps_dvar_cmd(maps, prev_count), 2048);
        for (size_t ci = 0; ci < chunks.size(); ++ci) {
            if (ci > 0 && pace_chunks) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            queue_cmd(chunks[ci]);
        }
        log_line("bw_usermaps updated (" + std::to_string(maps.size()) + ", " +
                 std::to_string(chunks.size()) + " chunk(s)): " +
                 (csv.empty() ? "<none>" : (csv.size() > 200 ? csv.substr(0, 200) + "..." : csv)));
    }

    if (stock_ids.empty() && !g_plugins_dir.empty()) {
        stock_ids = extract_nextmatch_map_ids(
            load_nextmatch_dvars(g_plugins_dir / "bwded" / "nextmatch.json"));
        if (!stock_ids.empty()) {
            std::lock_guard<std::mutex> lk(g_session_mu);
            g_stock_map_ids = stock_ids;
        }
    }
    const std::set<std::string> installed_ffs = base.empty()
        ? std::set<std::string>{}
        : scan_installed_map_ffs(fs::path(base), storage, dirs);
    bool filter_active = false;
    std::set<std::string> new_missing;
    const std::string filter_cmd = format_stock_maps_filter_dvar_cmd(
        stock_ids, installed_ffs, prev_missing, &filter_active, &new_missing);
    bool should_publish_filter = force;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        if (!g_stock_filter_published ||
            filter_active != g_last_stock_filter_active ||
            new_missing != g_last_missing_stock_maps) {
            g_stock_filter_published = true;
            g_last_stock_filter_active = filter_active;
            g_last_missing_stock_maps = new_missing;
            should_publish_filter = true;
        }
    }
    if (should_publish_filter) {
        queue_cmd(filter_cmd);
        log_line("bw_stock_map_filter=" + std::string(filter_active ? "1" : "0") +
                 " (stock=" + std::to_string(stock_ids.size()) +
                 " installed_ffs=" + std::to_string(installed_ffs.size()) +
                 " missing=" + std::to_string(new_missing.size()) + ")");
    }
}

void __cdecl cmd_bw_ded_refresh_usermaps() {
    refresh_usermaps_dvar(/*force=*/true);
}

void __cdecl cmd_bw_ded_roll_lobby() {
    roll_and_publish_lobby_roster();
    refresh_usermaps_dvar(/*force=*/false);
}

void __cdecl cmd_bw_ded_nm_open() {
    refresh_usermaps_dvar(/*force=*/false);
    const SiteCheckResult sc = verify_sites(
        kScoresUpCodeSites, reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)), seh_read_mem);
    if (sc.ok) {
        auto scores_up = reinterpret_cast<CgScoresUpFn>(kFnCgScoresUp);
        scores_up(0);
        log_line("bw_ded_nm_open: CG_ScoresUp(0) cleared scoreboard + queueing openmenu bots_nextmatch");
    } else {
        log_line("bw_ded_nm_open: CG_ScoresUp site mismatch (" + sc.reason +
                 "); queueing openmenu bots_nextmatch only");
    }
    queue_cmd(build_nextmatch_open_cmd());
}

void register_shim_commands_main_thread() {
    if (g_commands_registered.exchange(true)) return;
    auto add_cmd = reinterpret_cast<CmdAddCommandFn>(kFnCmdAddCommand);
    add_cmd("bw_ded_ping", &cmd_bw_ded_ping, &g_cmd_ping);
    add_cmd("bw_ded_stop", &cmd_bw_ded_stop, &g_cmd_stop);
    add_cmd("bw_ded_return", &cmd_bw_ded_return, &g_cmd_return);
    add_cmd("bw_ded_restore", &cmd_bw_ded_restore, &g_cmd_restore);
    add_cmd("bw_ded_roll_lobby", &cmd_bw_ded_roll_lobby, &g_cmd_roll_lobby);
    add_cmd("bw_ded_refresh_usermaps", &cmd_bw_ded_refresh_usermaps, &g_cmd_refresh_usermaps);
    add_cmd("bw_ded_nm_open", &cmd_bw_ded_nm_open, &g_cmd_nm_open);
    log_line("registered main-thread commands: bw_ded_ping, bw_ded_stop, bw_ded_return, bw_ded_restore, bw_ded_roll_lobby, bw_ded_refresh_usermaps, bw_ded_nm_open");
}

// ------------------------------------------------------------------ Auto-Updater Bridge (LAN-only, zero networking)

std::mutex g_update_mu;
bool g_update_status_loaded = false;
fs::file_time_type g_update_status_mtime{};
std::string g_last_update_key;
bool g_map_data_missing_set = false;
bool g_last_map_data_missing = false;
bool g_installed_versions_set = false;
InstalledVersionInfo g_last_installed_versions{};
size_t g_last_update_note_count = 0;
bool g_changelog_published = false;
fs::file_time_type g_changelog_mtime{};
bool g_changelog_file_existed = false;
std::string g_changelog_incoming_sig;
std::vector<std::string> g_changelog_lines;
size_t g_changelog_page = 1;
UpdateStatusSnapshot g_last_update_snapshot{};

bool refresh_map_data_missing_dvar(bool force) {
    const bool missing = detect_map_data_missing(g_plutonium_root, g_plugins_dir);
    bool publish = false;
    {
        std::lock_guard<std::mutex> lk(g_update_mu);
        if (force || !g_map_data_missing_set || missing != g_last_map_data_missing) {
            g_map_data_missing_set = true;
            g_last_map_data_missing = missing;
            publish = true;
        }
    }
    if (publish) {
        queue_cmd(format_map_data_missing_cmd(missing));
        log_line("map_data_missing published: " + std::string(missing ? "1" : "0"));
    }
    return missing;
}

void refresh_installed_versions_dvar(bool force) {
    const InstalledVersionInfo ver = detect_installed_versions(g_plutonium_root, g_plugins_dir);
    bool publish = false;
    {
        std::lock_guard<std::mutex> lk(g_update_mu);
        if (force || !g_installed_versions_set || ver != g_last_installed_versions) {
            g_installed_versions_set = true;
            g_last_installed_versions = ver;
            publish = true;
        }
    }
    if (publish) {
        queue_cmd(format_installed_version_dvar_cmds(ver));
        log_line("installed_versions published: core=" + ver.core_version +
                 " map_data=" + ver.map_data_version);
    }
}

std::wstring shim_utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::wstring shim_quote_arg_w(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring out = L"\"";
    size_t bs = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++bs;
        } else if (c == L'"') {
            out.append(bs * 2 + 1, L'\\');
            out.push_back(L'"');
            bs = 0;
        } else {
            out.append(bs, L'\\');
            bs = 0;
            out.push_back(c);
        }
    }
    out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return out;
}

bool spawn_detached_visible_w(const std::vector<std::string>& argv, const fs::path& cwd, std::string* err) {
    if (argv.empty()) {
        if (err) *err = "empty argv";
        return false;
    }
    std::wstring cmdline;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i) cmdline.push_back(L' ');
        cmdline += shim_quote_arg_w(shim_utf8_to_wide(argv[i]));
    }
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    const std::wstring cwd_w = cwd.wstring();
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NEW_PROCESS_GROUP, nullptr,
                        cwd_w.empty() ? nullptr : cwd_w.c_str(), &si, &pi)) {
        if (err) *err = "could not launch bwr-updater.exe (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void publish_changelog_dvars(const UpdateStatusSnapshot* snap, bool force) {
    fs::path cl_path;
    if (!g_plugins_dir.empty()) {
        cl_path = g_plugins_dir / "bwded" / "CHANGELOG.md";
    } else if (!g_plutonium_root.empty()) {
        cl_path = g_plutonium_root / "plugins" / "bwded" / "CHANGELOG.md";
    }
    std::error_code ec;
    const bool exists = !cl_path.empty() && fs::is_regular_file(cl_path, ec);
    fs::file_time_type mtime{};
    if (exists) {
        mtime = fs::last_write_time(cl_path, ec);
        if (ec) ec.clear();
    }

    std::string incoming_sig;
    if (snap && snap->available) {
        incoming_sig = snap->version_key + "|" + snap->label + "|" + snap->summary + "|" +
                       std::to_string(snap->highlights.size()) + "|" +
                       std::to_string(snap->changelog.size());
        if (!snap->changelog.empty()) incoming_sig += "|" + snap->changelog.front();
        else if (!snap->highlights.empty()) incoming_sig += "|" + snap->highlights.front();
    }

    {
        std::lock_guard<std::mutex> lk(g_update_mu);
        if (!force && g_changelog_published && exists == g_changelog_file_existed &&
            (!exists || mtime == g_changelog_mtime) && incoming_sig == g_changelog_incoming_sig) {
            return;
        }
    }

    std::string md_text;
    if (exists) {
        read_file_text(cl_path, &md_text);
    }
    std::vector<std::string> lines = build_full_changelog_lines(md_text, snap);
    const size_t line_count = lines.size();
    const size_t total_pages = changelog_total_pages(line_count);
    std::string page_cmd;
    {
        std::lock_guard<std::mutex> lk(g_update_mu);
        g_changelog_published = true;
        g_changelog_file_existed = exists;
        g_changelog_mtime = mtime;
        g_changelog_incoming_sig = incoming_sig;
        g_changelog_lines = std::move(lines);
        g_changelog_page = std::clamp<size_t>(g_changelog_page, 1, total_pages);
        page_cmd = format_changelog_page_dvar_cmds(g_changelog_lines, g_changelog_page);
    }
    queue_cmd(page_cmd);
    log_line("changelog published: lines=" + std::to_string(line_count) +
             " pages=" + std::to_string(total_pages) +
             " file=" + std::string(exists ? "1" : "0"));
}

void handle_changelog_page_req(const std::string& raw_req) {
    std::string page_cmd;
    {
        std::lock_guard<std::mutex> lk(g_update_mu);
        const size_t total_pages = changelog_total_pages(g_changelog_lines.size());
        g_changelog_page = apply_changelog_page_req(g_changelog_page, total_pages, raw_req);
        page_cmd = format_changelog_page_dvar_cmds(g_changelog_lines, g_changelog_page);
    }
    queue_cmd(page_cmd);
}

void poll_update_status_file(bool force) {
    const fs::path state_dir = get_bwr_updater_state_dir();
    if (state_dir.empty()) return;
    const fs::path status_path = state_dir / "update_status.json";
    std::error_code ec;
    const bool exists = fs::is_regular_file(status_path, ec);
    if (!exists) {
        bool need_clear = false;
        size_t prev_notes = 0;
        {
            std::lock_guard<std::mutex> lk(g_update_mu);
            if (g_update_status_loaded) {
                g_update_status_loaded = false;
                g_last_update_key.clear();
                g_last_update_snapshot = UpdateStatusSnapshot{};
                prev_notes = g_last_update_note_count;
                g_last_update_note_count = 0;
                need_clear = true;
            }
        }
        if (need_clear) {
            queue_cmd(format_update_status_dvar_cmds(UpdateStatusSnapshot{}, prev_notes));
        }
        publish_changelog_dvars(nullptr, force);
        return;
    }
    const auto mtime = fs::last_write_time(status_path, ec);
    if (ec) return;
    bool unchanged = false;
    UpdateStatusSnapshot cached_snap;
    {
        std::lock_guard<std::mutex> lk(g_update_mu);
        if (!force && g_update_status_loaded && mtime == g_update_status_mtime) {
            unchanged = true;
            cached_snap = g_last_update_snapshot;
        }
    }
    if (unchanged) {
        publish_changelog_dvars(&cached_snap, /*force=*/false);
        return;
    }
    std::string text;
    if (!read_file_text(status_path, &text)) return;
    UpdateStatusSnapshot snap;
    if (!parse_update_status_json(text, &snap)) return;
    size_t prev_notes = 0;
    const size_t new_notes = build_update_note_lines(snap).size();
    {
        std::lock_guard<std::mutex> lk(g_update_mu);
        g_update_status_loaded = true;
        g_update_status_mtime = mtime;
        g_last_update_key = snap.version_key;
        g_last_update_snapshot = snap;
        prev_notes = g_last_update_note_count;
        g_last_update_note_count = new_notes;
    }
    queue_cmd(format_update_status_dvar_cmds(snap, prev_notes));
    publish_changelog_dvars(&snap, force);
    log_line("update_status published: available=" + std::string(snap.available ? "1" : "0") +
             " label=" + snap.label + " notes=" + std::to_string(new_notes));
}

void maybe_launch_startup_update_check() {
    const bool map_data_missing = refresh_map_data_missing_dvar(/*force=*/true);
    refresh_installed_versions_dvar(/*force=*/true);
    const fs::path state_dir = get_bwr_updater_state_dir();
    if (state_dir.empty()) return;
    const std::string game_dir = seh_read_string_dvar("fs_basepath");
    const std::string player_name = sanitize_relaunch_name(seh_read_string_dvar("name"));
    if (!game_dir.empty() || !player_name.empty()) {
        persist_updater_last_game_dir(state_dir, game_dir, player_name);
    }
    poll_update_status_file(/*force=*/true);
    const fs::path updater_exe = g_plugins_dir / "bwded" / "bwr-updater.exe";
    std::error_code ec;
    if (!fs::is_regular_file(updater_exe, ec)) return;
    const int64_t now_sec = static_cast<int64_t>(std::time(nullptr));
    if (!should_spawn_startup_update_check(state_dir, now_sec, kUpdaterCheckCooldownSeconds,
                                           /*bypass_cooldown=*/map_data_missing)) {
        return;
    }
    std::vector<std::string> argv = {updater_exe.string(), "--check-only"};
    if (map_data_missing) {
        argv.push_back("--force");
    }
    uint32_t pid = 0;
    std::string err;
    if (spawn_hidden(argv, g_plugins_dir / "bwded", nullptr, &pid, &err)) {
        log_line(std::string("spawned startup bwr-updater.exe --check-only") +
                 (map_data_missing ? " --force (map_data_missing)" : "") +
                 " pid=" + std::to_string(pid));
    } else {
        log_line("startup bwr-updater.exe --check-only failed: " + err);
    }
}

void handle_update_request_action(const std::string& action) {
    const fs::path updater_exe = g_plugins_dir / "bwded" / "bwr-updater.exe";
    std::error_code ec;
    const bool has_updater = fs::is_regular_file(updater_exe, ec);

    if (action == "check") {
        queue_cmd(format_update_error_cmd(""));
        if (!has_updater) {
            queue_cmd(format_update_error_cmd("bwr-updater.exe not found under plugins/bwded/"));
            return;
        }
        uint32_t pid = 0;
        std::string err;
        if (spawn_hidden({updater_exe.string(), "--check-only", "--force"},
                         g_plugins_dir / "bwded", nullptr, &pid, &err)) {
            log_line("spawned manual bwr-updater.exe --check-only --force pid=" + std::to_string(pid));
        } else {
            queue_cmd(format_update_error_cmd("Update check failed: " + err));
        }
        return;
    }

    if (action == "skip") {
        std::string key;
        {
            std::lock_guard<std::mutex> lk(g_update_mu);
            key = g_last_update_key;
        }
        queue_cmd("set bw_update_available \"0\"\n" + format_update_error_cmd(""));
        if (has_updater && !key.empty()) {
            uint32_t pid = 0;
            std::string err;
            spawn_hidden({updater_exe.string(), "--skip-version", key},
                         g_plugins_dir / "bwded", nullptr, &pid, &err);
        }
        log_line("update skipped: " + key);
        return;
    }

    if (action == "disable") {
        queue_cmd("set bw_update_available \"0\"\n" + format_update_error_cmd(""));
        if (has_updater) {
            uint32_t pid = 0;
            std::string err;
            spawn_hidden({updater_exe.string(), "--disable-auto-check"},
                         g_plugins_dir / "bwded", nullptr, &pid, &err);
        }
        log_line("automatic update checks disabled by user");
        return;
    }

    if (action == "apply" || action == "download_maps") {
        if (!has_updater) {
            queue_cmd(format_update_error_cmd("Updater not found: plugins/bwded/bwr-updater.exe"));
            return;
        }
        // 1. Stop and wait for any active bwded-host.exe before closing MW3
        stop_and_wait_host(6000);
        // 2. SEH-read game directory + optional validated fs_game + sanitized player name
        const std::string game_dir = seh_read_string_dvar("fs_basepath");
        const std::string raw_mod = seh_read_string_dvar("fs_game");
        const std::string player_name = sanitize_relaunch_name(seh_read_string_dvar("name"));
        const fs::path state_dir = get_bwr_updater_state_dir();
        if (!state_dir.empty() && (!game_dir.empty() || !player_name.empty())) {
            persist_updater_last_game_dir(state_dir, game_dir, player_name);
        }
        const std::vector<std::string> argv = build_updater_apply_argv(
            updater_exe, GetCurrentProcessId(), game_dir, raw_mod, player_name);
        // 3. Launch detached visible bwr-updater.exe; queue quit ONLY if CreateProcessW succeeds
        std::string err;
        if (!spawn_detached_visible_w(argv, g_plugins_dir / "bwded", &err)) {
            log_line("bwr-updater.exe --apply (" + action + ") launch failed: " + err);
            queue_cmd(format_update_error_cmd(err));
            return;
        }
        log_line("launched bwr-updater.exe --apply (" + action + "); queueing clean MW3 quit");
        queue_cmd(format_update_error_cmd("") + "quit\n");
    }
}

// Persist the live `name` dvar into updater.json once Com_AddStartupCommands has populated it.
// Startup arming runs inside Com_Init (0x556060) right when CL_Init registers xpartygo, BEFORE
// Com_AddStartupCommands (0x5557f0) applies `+name`, so startup sees "Unknown Soldier".
// Tracks last_saved_name to avoid redundant disk writes while still picking up `/name` changes;
// sanitize_relaunch_name skips empty/"Unknown Soldier" so valid saved names are never clobbered.
void maybe_persist_live_player_name(std::string* last_saved_name) {
    const std::string clean = sanitize_relaunch_name(seh_read_string_dvar("name"));
    if (clean.empty()) return;
    if (last_saved_name && *last_saved_name == clean) return;
    const fs::path state_dir = get_bwr_updater_state_dir();
    if (state_dir.empty()) return;
    if (persist_updater_last_game_dir(state_dir, "", clean) && last_saved_name) {
        *last_saved_name = clean;
    }
}

// Polls bw_lobby_roll_req on g_arm_thread every ~50 ms using only thread-safe engine calls
// (Dvar_GetBool, Dvar_GetInt, Dvar_GetString on type-7 string dvar, CS-locked Cbuf_AddText).
// Publishes monotonic wall-clock bw_lobby_clock_ms while in Private Match lobby so Lua bot-join
// trickle is decoupled from FPS, refreshes bw_usermaps + update_status.json + bw_map_data_missing
// every ~2 s, persists live player name once populated, and processes latched bw_update_req
// commands both in lobby and in-game. Zero SDK scheduler(), zero Cmd_AddCommand off main thread.
void lobby_roll_poll_loop() {
    auto get_bool = reinterpret_cast<DvarGetBoolFn>(kFnDvarGetBool);
    auto get_int = reinterpret_cast<DvarGetIntFn>(kFnDvarGetInt);
    const uint64_t t0 = GetTickCount64();
    int last_req = 0;
    int ticks_since_usermaps = 40;
    std::string last_saved_player_name;
    std::string last_cl_page_req;
    UpdateReqLatch update_latch;
    while (!g_arm_stop.load()) {
        if (g_armed.load()) {
            const std::string upd_action = update_latch.poll(seh_read_string_dvar("bw_update_req"));
            if (!upd_action.empty()) {
                queue_cmd("set bw_update_req \"\"\n");
                handle_update_request_action(upd_action);
            }
            const std::string cl_req = seh_read_string_dvar("bw_cl_page_req");
            if (!cl_req.empty() && cl_req != last_cl_page_req) {
                last_cl_page_req = cl_req;
                handle_changelog_page_req(cl_req);
            }
            if (!get_bool("cl_ingame")) {
                if (get_bool("xblive_privatematch")) {
                    queue_cmd(format_lobby_clock_cmd(GetTickCount64() - t0));
                }
                const int req = get_int("bw_lobby_roll_req");
                if (should_trigger_lobby_poll(true, false, req, last_req)) {
                    last_req = req;
                    LobbyRollConfig cfg;
                    const std::string spec = seh_read_string_dvar("bw_lobby_roll_spec");
                    parse_lobby_roll_spec(spec, &cfg);
                    if (cfg.femboy_chance_pct < 0) {
                        const std::string raw_fem = seh_read_string_dvar("bots_personality_femboy");
                        if (!raw_fem.empty()) {
                            cfg.femboy_chance_pct = std::clamp(parse_dvar_int_default(raw_fem.c_str(), -1), 0, 100);
                        } else {
                            const int fv = get_int("bots_personality_femboy");
                            if (fv > 0) cfg.femboy_chance_pct = std::clamp(fv, 0, 100);
                        }
                    }
                    {
                        const std::string raw_sp = seh_read_string_dvar("bots_loadout_rank_spread");
                        if (!raw_sp.empty()) {
                            cfg.loadout_rank_spread = std::fabs(parse_dvar_double_default(raw_sp.c_str(), 8.0));
                        } else {
                            const int sp_i = get_int("bots_loadout_rank_spread");
                            if (sp_i != 0) cfg.loadout_rank_spread = std::fabs(static_cast<double>(sp_i));
                        }
                    }
                    roll_and_publish_lobby_roster_from_cfg(std::move(cfg), /*pace_chunks=*/true);
                    refresh_usermaps_dvar(/*force=*/false, /*pace_chunks=*/true);
                    refresh_map_data_missing_dvar(/*force=*/false);
                    refresh_installed_versions_dvar(/*force=*/false);
                    poll_update_status_file(/*force=*/false);
                    maybe_persist_live_player_name(&last_saved_player_name);
                    ticks_since_usermaps = 0;
                } else if (++ticks_since_usermaps >= 40) {
                    ticks_since_usermaps = 0;
                    refresh_usermaps_dvar(/*force=*/false, /*pace_chunks=*/true);
                    refresh_map_data_missing_dvar(/*force=*/false);
                    refresh_installed_versions_dvar(/*force=*/false);
                    poll_update_status_file(/*force=*/false);
                    maybe_persist_live_player_name(&last_saved_player_name);
                }
            } else if (++ticks_since_usermaps >= 40) {
                ticks_since_usermaps = 0;
                refresh_map_data_missing_dvar(/*force=*/false);
                refresh_installed_versions_dvar(/*force=*/false);
                poll_update_status_file(/*force=*/false);
                maybe_persist_live_player_name(&last_saved_player_name);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void sweep_stale_session_if_needed() {
    std::error_code ec;
    const fs::path marker = g_plugins_dir / kMarkerName;
    const fs::path host_exe = g_plugins_dir / "bwded" / "bwded-host.exe";
    if (!fs::exists(marker, ec) || !fs::is_regular_file(host_exe, ec)) return;
    SessionMarker m;
    if (read_marker(marker, &m) && m.host_pid != 0 &&
        pid_is_from_session(m.host_pid, marker, m.host_start_ft, SessionPidKind::kHost)) return;
    std::string err;
    uint32_t pid = 0;
    const std::vector<std::string> argv = {
        host_exe.string(), "--root", g_plutonium_root.string(), "--sweep",
    };
    if (spawn_hidden(argv, g_plutonium_root, nullptr, &pid, &err)) {
        log_line("launched background sweep pid=" + std::to_string(pid));
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (h) {
            WaitForSingleObject(h, 10000);
            CloseHandle(h);
        }
    } else {
        log_line("sweep spawn failed: " + err);
    }
}

// Shared post-disconnect return sequence for BOTH end-of-match "Back to lobby" (bw_ded_back)
// and Pause -> Leave Game (CL_Disconnect -> connectionState == 0):
//   1. Runs bw_ded_return on main thread and waits until onlinegame=1 && xblive_privatematch=1.
//   2. Waits 450 ms (interruptible) so menu_xboxlive_privatelobby onOpen (exec dvar_defaults.cfg) finishes.
//   3. Runs bw_ded_restore on main thread (reloads admin/<recipe>.dsr BEFORE host stop removes it,
//      and restores ui_mapname, ui_gametype, g_gametype, and managed bots_* dvars).
void run_return_and_restore_to_lobby() {
    auto get_bool = reinterpret_cast<DvarGetBoolFn>(kFnDvarGetBool);
    if (g_poll_stop.load()) return;

    g_return_ran.store(false);
    g_restore_done.store(false);
    queue_cmd("bw_ded_return\n");

    const auto ret_dl = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!g_poll_stop.load() &&
           !(g_return_ran.load() && get_bool("onlinegame") && get_bool("xblive_privatematch")) &&
           std::chrono::steady_clock::now() < ret_dl) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (g_poll_stop.load()) return;

    // Allow lobby onOpen (exec dvar_defaults.cfg) to execute after Private Match lobby actually opened.
    sleep_interruptible_ms(450);
    if (g_poll_stop.load()) return;

    queue_cmd("bw_ded_restore\n");
    const auto rest_dl = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!g_poll_stop.load() && !g_restore_done.load() &&
           std::chrono::steady_clock::now() < rest_dl) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void poll_host_worker(fs::path status_path, int port, uint32_t host_pid,
                      std::string expected_nonce, int expected_nonce_int) {
    auto get_bool = reinterpret_cast<DvarGetBoolFn>(kFnDvarGetBool);
    auto get_int = reinterpret_cast<DvarGetIntFn>(kFnDvarGetInt);
    const uintptr_t img_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const SiteCheckResult conn_site = verify_sites(kConnStateCodeSites, img_base, seh_read_mem);
    if (!conn_site.ok) {
        log_line("poll worker: connectionState site check failed (" + conn_site.reason + ")");
    }
    const SiteCheckResult menu_site = verify_sites(kActiveMenuCodeSites, img_base, seh_read_mem);
    if (!menu_site.ok) {
        log_line("poll worker: activeMenu site check failed (" + menu_site.reason + ")");
    }
    SessionConnTracker conn_tracker;
    bool connected = false;
    bool need_wait_host_exit = false;
    bool logged_grace_start = false;
    bool nm_changing_clear_queued = false;
    int last_nm_open = 0;
    int last_ig_open = 0;
    std::string last_text;
    const auto poll_t0 = std::chrono::steady_clock::now();
    while (!g_poll_stop.load()) {
        bool cur_ingame = false;
        std::string raw;
        HostStatus st;
        if (read_file_text(status_path, &raw) && parse_host_status(raw, &st) &&
            status_matches_nonce(st, expected_nonce)) {
            const std::string text = format_popup_status(st);
            if (text != last_text) {
                last_text = text;
                set_popup_status(text);
                log_line("host status: state=" + st.state + " msg=" + text);
            }
            if (st.state == "ready" && !connected) {
                connected = true;
                g_session_connected.store(true);
                conn_tracker.connect_queued = true;
                const int target_port = st.port > 0 ? st.port : port;
                log_line("server ready; queuing connect 127.0.0.1:" + std::to_string(target_port));
                queue_cmd("connect 127.0.0.1:" + std::to_string(target_port) + "\n");
            } else if (st.state == "failed") {
                if (connected) {
                    log_line("server failed mid-match: " + text);
                    queue_cmd("disconnect\nopenmenu bw_ded_status\n");
                }
                g_session_stopping.store(true);
                need_wait_host_exit = true;
                break;
            } else if (st.state == "clean") {
                g_session_stopping.store(true);
                need_wait_host_exit = true;
                break;
            }
        }
        // S4 Back to lobby signal (end-of-match / Next Match menu): thread-safe integer read via Dvar_GetInt (0x5bdd20).
        if (connected && check_back_to_lobby_signal(get_int("bw_ded_back"), expected_nonce_int)) {
            log_line("bw_ded_back matched nonce=" + expected_nonce +
                     " -> disconnecting before server stop");
            queue_cmd("set bw_ded_back \"0\"\ndisconnect\n");
            const auto disc_dl = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!g_poll_stop.load() && std::chrono::steady_clock::now() < disc_dl) {
                const bool ingame = get_bool("cl_ingame");
                int cs = kConnStateDisconnected;
                const bool cs_ok = conn_site.ok && read_conn_state(&cs);
                if (!ingame && (!cs_ok || cs == kConnStateDisconnected)) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            sleep_interruptible_ms(200);
            run_return_and_restore_to_lobby();
            // Only now signal host stop (so admin/<recipe>.dsr stayed on disk for 0x6bb470).
            g_session_stopping.store(true);
            signal_host_stop();
            need_wait_host_exit = true;
            break;
        }
        // Pause -> Leave Game vs ExitLevel/InitGame map transition (including custom usermap reloads):
        // Never fire on a transient (conn_state=0, cl_ingame=0) blip; require >= 2.5 s at a menu,
        // 15 s while activeMenu==UIMENU_NONE (CL_Disconnect/DB_LoadXAssets), or 25 s after
        // bw_nm_open>0 / bw_nm_changing>0 (end-of-match Next Match or in-game Play Now).
        if (connected) {
            int cs = kConnStateDisconnected;
            const bool cs_ok = conn_site.ok && read_conn_state(&cs);
            int am = kUiMenuMain;
            const bool am_ok = menu_site.ok && read_active_menu(&am);
            cur_ingame = get_bool("cl_ingame");
            const int nm_open_val = get_int("bw_nm_open");
            const int nm_changing_val = get_int("bw_nm_changing");
            const int ig_open_val = get_int("bw_ig_open");
            if (nm_changing_val > 0) {
                if (!nm_changing_clear_queued) {
                    nm_changing_clear_queued = true;
                    log_line("bw_nm_changing=" + std::to_string(nm_changing_val) +
                             " -> armed 25s map-transition grace");
                    queue_cmd("set bw_nm_changing \"0\"\n");
                }
            } else {
                nm_changing_clear_queued = false;
            }
            const uint64_t now_ms = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - poll_t0).count());
            const bool was_in_grace = conn_tracker.has_disconnected_since;
            if (update_session_conn_tracker(&conn_tracker, cs_ok, cs, cur_ingame, now_ms,
                                            am_ok, am, nm_open_val > 0,
                                            kLeaveGraceNormalMs, kLeaveGraceLoadingUiMs,
                                            kLeaveGraceNextMatchMs, 2, nm_changing_val > 0)) {
                last_nm_open = 0;
                last_ig_open = 0;
                logged_grace_start = false;
                log_line("client left match (conn_state=0, cl_ingame=0, saw_ingame=" +
                         std::string(conn_tracker.saw_ingame ? "1" : "0") +
                         ", active_menu=" + (am_ok ? std::to_string(am) : std::string("n/a")) +
                         ", nextmatch_armed=" + (conn_tracker.nextmatch_armed ? "1" : "0") +
                         ", grace_ms=" + std::to_string(conn_tracker.active_grace_ms) +
                         ") -> returning to private match lobby and stopping server");
                run_return_and_restore_to_lobby();
                // Only now signal host stop so admin/<recipe>.dsr stayed on disk for 0x6bb470.
                g_session_stopping.store(true);
                signal_host_stop();
                need_wait_host_exit = true;
                break;
            }
            if (conn_tracker.has_disconnected_since && !logged_grace_start) {
                logged_grace_start = true;
                log_line("conn_state=0 grace started (active_menu=" +
                         (am_ok ? std::to_string(am) : std::string("n/a")) +
                         ", nextmatch_armed=" + (conn_tracker.nextmatch_armed ? "1" : "0") +
                         ", grace_ms=" + std::to_string(conn_tracker.active_grace_ms) + ")");
            } else if (!conn_tracker.has_disconnected_since && (was_in_grace || logged_grace_start)) {
                logged_grace_start = false;
                log_line("conn_state recovered during grace (conn_state=" +
                         (cs_ok ? std::to_string(cs) : std::string("n/a")) +
                         ", cl_ingame=" + (cur_ingame ? "1" : "0") +
                         ") -> map transition survived");
            }
            if (should_open_nextmatch_menu(connected, cur_ingame, nm_open_val, &last_nm_open)) {
                log_line("bw_nm_open=" + std::to_string(nm_open_val) + " -> queuing bw_ded_nm_open");
                queue_cmd("bw_ded_nm_open\n");
            }
            if (should_open_ingame_menu(connected, cur_ingame, ig_open_val, &last_ig_open)) {
                log_line("bw_ig_open=" + std::to_string(ig_open_val) + " -> queuing openmenu bots_ingame");
                queue_cmd(build_ingame_open_cmd());
            }
        } else {
            last_nm_open = 0;
            last_ig_open = 0;
            logged_grace_start = false;
            nm_changing_clear_queued = false;
        }
        if (host_pid != 0 && !pid_alive(host_pid)) {
            if (!connected) {
                set_popup_status("FAILED: session host exited unexpectedly");
                log_line("host pid exited before ready");
            } else {
                set_popup_status("FAILED: bot server stopped unexpectedly");
                log_line("host pid exited mid-match");
                queue_cmd("disconnect\nopenmenu bw_ded_status\n");
            }
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(connected ? 100 : 200));
    }
    if (need_wait_host_exit && host_pid != 0 && pid_alive(host_pid)) {
        wait_for_host_exit(host_pid, 6000, /*respect_poll_stop=*/true);
    }
    g_session_connected.store(false);
    g_session_stopping.store(false);
    g_session_active.store(false);
    log_line("poll worker exited");
}

void open_status_popup() {
    // F1 confirmed Plutonium registers live `openmenu` (0x12a2d390) on cmd_functions.
    queue_cmd("openmenu bw_ded_status\n");
}

void __cdecl hooked_xpartygo() {
    register_shim_commands_main_thread();

    auto get_bool = reinterpret_cast<DvarGetBoolFn>(kFnDvarGetBool);
    auto stock_xpartygo = reinterpret_cast<CmdHandlerFn>(kExpectXpartygoFn);

    // S3 (D1a): bw_ded_enable defaults to ON (1) when unset; bw_ded_bypass_once is 1-shot stock fallback.
    const bool ded_enabled = parse_dvar_default_on(get_str_copy("bw_ded_enable").c_str());
    const bool bypass_once = parse_dvar_truthy(get_str_copy("bw_ded_bypass_once").c_str());
    if (bypass_once) {
        queue_cmd("set bw_ded_bypass_once \"0\"\n");
    }

    uint32_t priv_dvar_ptr = 0;
    uint8_t priv_val = 0;
    if (seh_read_mem(kAddrXblivePrivateMatch, &priv_dvar_ptr, 4) && priv_dvar_ptr >= 0x10000) {
        seh_read_mem(priv_dvar_ptr + 0x0C, &priv_val, 1);
    }

    uint32_t party_session_ptr = 0;
    uint8_t host_flag = 0;
    if (seh_read_mem(kAddrPartyBase, &party_session_ptr, 4) && party_session_ptr >= 0x10000) {
        seh_read_mem(party_session_ptr + 0x3A, &host_flag, 1);
    }

    const fs::path storage = g_plutonium_root / "storage" / "iw5";
    const fs::path bundle = g_plugins_dir / "bwded";
    std::error_code ec;

    SessionLayout check_lay = make_layout(g_plutonium_root, kMinSessionPort, "mp_dome", "bw_session_27500");
    std::string qwhy;

    const bool cur_ingame = get_bool("cl_ingame");
    if (g_armed.load() && g_launch.lan && !g_launch.dedicated &&
        ded_enabled && !bypass_once && priv_val != 0 && host_flag != 0 && !cur_ingame &&
        g_session_active.load()) {
        const bool conn_site_ok = verify_sites(
            kConnStateCodeSites, reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)), seh_read_mem).ok;
        int cur_conn_state = kConnStateDisconnected;
        const bool conn_state_valid = conn_site_ok && read_conn_state(&cur_conn_state);
        if (should_drain_stale_session_on_start(g_session_active.load(),
                                                g_session_connected.load(),
                                                g_session_stopping.load(),
                                                cur_ingame,
                                                conn_state_valid,
                                                cur_conn_state)) {
            log_line("START GAME: non-blocking handoff of prior " +
                     std::string(g_session_stopping.load() ? "stopping" : "disconnected") +
                     " session before launch (conn_state=" +
                     (conn_state_valid ? std::to_string(cur_conn_state) : std::string("n/a")) + ")");
            g_poll_stop.store(true);
            g_session_stopping.store(true);
            signal_host_stop();
            if (g_poll_thread.joinable()) {
                g_poll_thread.join();
            }
            // Brief <=500 ms grace for the fast-exiting host to release its marker; any remaining
            // wait/sweep runs off the main thread inside the newly spawned bwded-host.exe.
            wait_for_host_exit(0, 500, /*respect_poll_stop=*/false);
            g_session_connected.store(false);
            g_session_stopping.store(false);
            g_session_active.store(false);
        }
    }

    DivertInputs in;
    in.armed = g_armed.load();
    in.lan = g_launch.lan;
    in.dedicated = g_launch.dedicated;
    in.session_active = g_session_active.load();
    in.cl_ingame = cur_ingame;
    in.xblive_privatematch = (priv_val != 0);
    in.party_host_flag = (host_flag != 0);
    in.ded_enabled = ded_enabled;
    in.bypass_once = bypass_once;
    in.mod_installed = fs::is_regular_file(storage / "z_svr_bots.iwd", ec);
    in.host_exe_present = fs::is_regular_file(bundle / "bwded-host.exe", ec);
    in.manifest_present = fs::is_regular_file(bundle / "manifest.json", ec);
    in.botnav_bin_present = fs::is_regular_file(bundle / "botnav.dll.bin", ec);
    in.queue_locked = queue_holds(check_lay, &qwhy);
    in.botplay_marker_present = fs::exists(g_plugins_dir / "botplay.session.json", ec);
    const std::string raw_fs_game = get_str_copy("fs_game");
    const std::string stock_map = get_str_copy("ui_mapname");
    const std::string custom_map = get_str_copy("bw_custom_map");
    const std::string custom_stock = get_str_copy("bw_custom_map_stock");
    const std::string mode_name = get_str_copy("ui_gametype");
    const LaunchMapResolution lmap = resolve_launch_map_checked(stock_map, custom_map, custom_stock);
    if (lmap.cleared_stale_custom) {
        queue_cmd("set bw_custom_map \"\"\nset bw_custom_map_stock \"\"\n");
        log_line("cleared stale bw_custom_map (ui_mapname changed from " + custom_stock + " to " + stock_map + ")");
    }
    in.fs_game = normalize_launch_fs_game(raw_fs_game);
    in.map_name = lmap.map_name;
    in.gametype = mode_name;

    const DivertDecision dec = evaluate_divert(in);
    const char* handler_label = dec.divert ? "bwded_divert"
                              : dec.fallthrough_stock ? "stock_0x0048f1a0"
                              : dec.already_active ? "bwded_reopen_status"
                              : "bwded_refused";
    log_line(std::string("START GAME -> handler=") + handler_label +
             " (bw_ded_enable=" + (ded_enabled ? "1" : "0") +
             " bypass_once=" + (bypass_once ? "1" : "0") +
             " reason=" + dec.log_reason + ")");

    if (dec.fallthrough_stock) {
        // Synchronous drain: if a host/session is stopping or a marker exists, wait for
        // take_out() to finish (up to 6 s), sweep any dead marker, and REFUSE stock listen
        // launch if scripts/mp/botplay_adapter.gsc still exists.
        if (g_session_active.load() || fs::exists(g_plugins_dir / kMarkerName, ec)) {
            stop_and_wait_host(6000);
            sweep_stale_session_if_needed();
        }
        const bool adapter_present = fs::exists(storage / "scripts" / "mp" / kAdapterName, ec);
        const StockFallthroughCheck ft = check_stock_fallthrough(adapter_present);
        if (!ft.allow) {
            set_popup_status("FAILED: " + ft.error);
            open_status_popup();
            log_line("refusing stock fallthrough: " + ft.error);
            return;
        }
        stock_xpartygo();
        return;
    }
    if (dec.already_active) {
        std::string cur;
        {
            std::lock_guard<std::mutex> lk(g_session_mu);
            cur = g_last_popup_status;
        }
        set_popup_status(cur.empty() ? "Bot server is starting..." : cur);
        open_status_popup();
        return;
    }
    if (!dec.divert) {
        set_popup_status("FAILED: " + dec.status_error);
        open_status_popup();
        return;
    }

    // Open status popup immediately on normal START GAME divert
    set_popup_status("Starting bot server...");
    open_status_popup();

    // Re-verify actual call targets right before diverting (guards against post-startup patches).
    const uintptr_t img_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const SiteCheckResult live_sites = verify_code_sites(img_base, seh_read_mem);
    if (!live_sites.ok) {
        set_popup_status("FAILED: engine code mismatch (" + live_sites.reason + ")");
        log_line("refusing divert: " + live_sites.reason);
        return;
    }

    // Diverting to local dedicated server
    const int port = pick_free_udp_port();
    if (port == 0) {
        set_popup_status("FAILED: no free UDP port in 27500-27599");
        log_line("no free UDP port");
        return;
    }

    const std::string recipe_name = "bw_session_" + std::to_string(port);
    const std::string game_dir = get_str_copy("fs_basepath");
    if (game_dir.empty()) {
        set_popup_status("FAILED: fs_basepath is empty");
        log_line("fs_basepath empty");
        return;
    }

    // I8: save current lobby Game Setup rules directly to storage/iw5/admin/bw_session_<port>.dsr
    auto get_rules_state = reinterpret_cast<MatchRulesGetStateFn>(kFnMatchRulesGetState);
    auto save_dsr = reinterpret_cast<MatchRulesSaveDSRFn>(kFnMatchRulesSaveDSR);
    void* state_obj = get_rules_state();
    void* rules_buf = nullptr;
    if (state_obj) {
        seh_read_mem(reinterpret_cast<uintptr_t>(state_obj) + 8, &rules_buf, sizeof(rules_buf));
    }
    if (!rules_buf || !save_dsr(rules_buf, recipe_name.c_str())) {
        set_popup_status("FAILED: could not save lobby match rules (.dsr)");
        log_line("MatchRules_SaveDSR failed for " + recipe_name);
        return;
    }
    const fs::path recipe_path = storage / "admin" / (recipe_name + ".dsr");
    if (!fs::is_regular_file(recipe_path, ec)) {
        set_popup_status("FAILED: saved recipe file not found in admin/");
        log_line("recipe file missing after save: " + recipe_path.string());
        return;
    }

    // Snapshot all managed bots_* dvars using type-safe Dvar_GetVariantString (0x5bddc0).
    // Keep stock ui_mapname in ReturnSnapshot so bw_custom_map never pollutes ui_mapname.
    JsonVal dvars_obj = JsonVal::make_obj();
    ReturnSnapshot snap;
    snap.map_name = stock_map;
    snap.gametype = in.gametype;
    snap.recipe_name = recipe_name;
    snap.valid = true;
    for (size_t i = 0; i < kManagedBotDvarCount; ++i) {
        const char* name = kManagedBotDvars[i];
        const std::string val = get_str_copy(name);
        if (!val.empty()) {
            const std::string clean = sanitize_cfg_value(val);
            dvars_obj.obj[name] = JsonVal::make_str(clean);
            snap.bot_dvars[name] = clean;
        }
    }

    const int nonce_int = make_session_nonce_int(GetTickCount(), GetCurrentProcessId());
    const std::string nonce_str = std::to_string(nonce_int);
    const fs::path session_dir = storage / "bwded";
    const fs::path req_path = session_dir / "request.json";
    const fs::path status_path = session_dir / "status.json";

    const bool random_names = parse_dvar_default_on(get_str_copy("bw_ded_random_names").c_str());
    const HostIniConfig host_cfg = read_host_ini_config(bundle / "host.ini");
    const bool playtest_feedback = resolve_playtest_feedback_flag(
        get_str_copy("bw_ded_playtest").c_str(), host_cfg.playtest_feedback);
    int owner_name_pct = kDefaultOwnerNameSharePct;
    const std::string pct_raw = get_str_copy("bw_ded_owner_name_pct");
    if (!pct_raw.empty()) {
        try {
            owner_name_pct = std::clamp(std::stoi(pct_raw), 0, 100);
        } catch (...) {
            owner_name_pct = kDefaultOwnerNameSharePct;
        }
    }

    // Include pre-rolled lobby roster + Match-1 seed/chemistry so in-match names, tags,
    // calling cards, emblems, tiers, levels, archetypes, and Spotlight chemistry match 1-for-1.
    // Re-roll if seed is missing, map/gametype drifted, bot count changed, or any setting changed;
    // clear completely when want_bots == 0 so stale lobby_bots/lobby_seed/lobby_chem_* never ship.
    LobbyRollResult lobby_roll;
    std::string lobby_sig;
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        lobby_roll = g_lobby_roll_result;
        lobby_sig = g_lobby_roll_sig;
    }
    LobbyRollConfig live_cfg = read_live_lobby_roll_config_main_thread();
    const int want_bots = compute_lobby_bot_count(live_cfg.fill, live_cfg.fill_mode, live_cfg.human_count);
    if (want_bots == 0) {
        lobby_roll = LobbyRollResult{};
    } else if (should_reroll_lobby_on_start(lobby_roll, lobby_sig, live_cfg, in.map_name, in.gametype, want_bots)) {
        roll_and_publish_lobby_roster_from_cfg(std::move(live_cfg), /*pace_chunks=*/false);
        std::lock_guard<std::mutex> lk(g_session_mu);
        lobby_roll = g_lobby_roll_result;
    }
    if (want_bots > 0) {
        dvars_obj.obj["bw_lobby_rank_mode"] = JsonVal::make_str(std::to_string(lobby_roll.rank_mode));
    }
    JsonVal lobby_arr = JsonVal::make_arr();
    for (size_t i = 0; i < lobby_roll.roster.size() && i < static_cast<size_t>(kMaxLobbyBots); ++i) {
        lobby_arr.arr.push_back(JsonVal::make_str(format_lobby_bot_dvar(lobby_roll.roster[i])));
    }

    JsonVal req = JsonVal::make_obj();
    req.obj["port"] = JsonVal::make_int(port);
    req.obj["map"] = JsonVal::make_str(in.map_name);
    req.obj["gametype"] = JsonVal::make_str(in.gametype);
    req.obj["recipe"] = JsonVal::make_str(recipe_name);
    req.obj["game_dir"] = JsonVal::make_str(game_dir);
    req.obj["nonce"] = JsonVal::make_str(nonce_str);
    req.obj["fs_game"] = JsonVal::make_str(in.fs_game);
    req.obj["game_pid"] = JsonVal::make_int(GetCurrentProcessId());
    req.obj["stop"] = JsonVal::make_bool(false);
    req.obj["random_names"] = JsonVal::make_bool(random_names);
    req.obj["playtest_feedback"] = JsonVal::make_bool(playtest_feedback);
    req.obj["owner_name_share_pct"] = JsonVal::make_int(owner_name_pct);
    req.obj["lobby_seed"] = JsonVal::make_int(static_cast<int64_t>(lobby_roll.lobby_seed));
    req.obj["lobby_chem_roll"] = JsonVal::make_int(lobby_roll.chem_is_auto ? lobby_roll.chem_id : -1);
    req.obj["lobby_chem_map"] = JsonVal::make_str(lobby_roll.resolved_map);
    req.obj["lobby_chem_gt"] = JsonVal::make_str(lobby_roll.gametype);
    req.obj["bot_dvars"] = std::move(dvars_obj);
    req.obj["lobby_bots"] = std::move(lobby_arr);

    if (!write_file_atomic(req_path, json_dump(req) + "\n")) {
        fs::remove(recipe_path, ec);  // Clean up orphan .dsr on early failure
        set_popup_status("FAILED: could not write request.json");
        log_line("failed to write " + req_path.string());
        return;
    }

    // Clear any stale status.json from an earlier session before launching host/poll.
    fs::remove(status_path, ec);

    // Join any previous poll thread cleanly
    if (g_poll_thread.joinable()) {
        g_poll_stop.store(true);
        g_poll_thread.join();
    }

    // Do NOT put bwded-host.exe inside a shim-owned kill-on-close Job Object:
    // bwded-host.exe puts the dedicated iw5mp server inside its OWN kill-on-close Job Object
    // and must survive game quit/crash long enough to run take_out() cleanly!
    const std::vector<std::string> argv = {
        (bundle / "bwded-host.exe").string(),
        "--root", g_plutonium_root.string(),
        "--session", std::to_string(port),
        "--game-pid", std::to_string(GetCurrentProcessId()),
    };
    uint32_t host_pid = 0;
    std::string spawn_err;
    if (!spawn_hidden(argv, g_plutonium_root, /*job_handle=*/nullptr, &host_pid, &spawn_err)) {
        fs::remove(recipe_path, ec);  // Clean up orphan .dsr on spawn failure
        set_popup_status("FAILED: could not launch bwded-host.exe (" + spawn_err + ")");
        log_line("host spawn failed: " + spawn_err);
        return;
    }

    HANDLE host_proc = OpenProcess(SYNCHRONIZE, FALSE, host_pid);
    {
        std::lock_guard<std::mutex> lk(g_session_mu);
        if (g_host_proc) CloseHandle(g_host_proc);
        g_host_proc = host_proc;
        g_host_pid = host_pid;
        g_active_request_path = req_path;
        g_active_status_path = status_path;
        g_return_snap = std::move(snap);
        g_active_port = port;
    }

    queue_cmd("set bw_ded_back \"0\"\nset bw_nm_open \"0\"\nset bw_ig_open \"0\"\nset bw_nm_changing \"0\"\n");
    if (playtest_feedback) {
        queue_cmd("set theater_active \"1\"\nset cl_demo_enabled \"1\"\n");
    }
    g_return_ran.store(false);
    g_restore_done.store(false);
    g_session_connected.store(false);
    g_session_stopping.store(false);
    g_session_active.store(true);
    g_poll_stop.store(false);
    set_popup_status("Starting bot server on port " + std::to_string(port) + "...");
    log_line("launched bwded-host.exe pid=" + std::to_string(host_pid) +
             " port=" + std::to_string(port) + " map=" + in.map_name + " mode=" + in.gametype +
             " nonce=" + nonce_str);
    g_poll_thread = std::thread(poll_host_worker, status_path, port, host_pid, nonce_str, nonce_int);
}

// ---- the LAN match's own server: its levels' rules follow their mode ----

using RecipeLoadStockFn = int(__cdecl*)(void* buffer, const char* mode);
using DdlGetDefFn = uint8_t*(__cdecl*)(const char* name, uint32_t bytes);
using DdlWriteVersionFn = void(__cdecl*)(void* def, void* state);
using Crc32Fn = uint32_t(__cdecl*)(const void* bytes, uint32_t size, uint32_t seed);

LevelRules g_level_rules;
bool g_rules_checked = false;
bool g_rules_ok = false;

void seal_recipe(uint8_t* buffer) {
    // As 0x6bbe60 does after it has loaded war's stock rules.
    uint8_t* def = reinterpret_cast<DdlGetDefFn>(kFnDdlGetDef)("mp/recipes.def", kRecipeStateBytes);
    struct { uint8_t* bytes; uint32_t size; } state = {buffer, kRecipeStateBytes};
    reinterpret_cast<DdlWriteVersionFn>(kFnDdlWriteVersion)(def, &state);
    const uint32_t size = *reinterpret_cast<uint32_t*>(def + 0x30);
    const uint32_t crc = reinterpret_cast<Crc32Fn>(kFnCrc32)(buffer, size, 0);
    std::memcpy(buffer + kRecipeChecksumAt, &crc, sizeof(crc));
}

// Plutonium's on_game_init: (level time, restart), on the server's main thread, before the level's scripts load.
void PLUTONIUM_CALLBACK server_game_init(int, int restart) {
    if (!g_rules_checked) {
        g_rules_checked = true;
        const SiteCheckResult sc = verify_sites(
            kRulesCodeSites, reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)), seh_read_mem);
        g_rules_ok = sc.ok;
        log_line(sc.ok ? "server rules READY: " + sc.reason
                       : "server rules OFF, so another mode keeps the lobby's rules: " + sc.reason);
    }
    if (!g_rules_ok) return;
    const std::string mode = get_str_copy("g_gametype");
    RulesEngine engine;
    engine.block = [] {
        return static_cast<RulesBlock*>(reinterpret_cast<MatchRulesGetStateFn>(kFnMatchRulesGetState)());
    };
    engine.load_stock = [](uint8_t* buffer, const char* name) {
        return reinterpret_cast<RecipeLoadStockFn>(kFnRecipeLoadStock)(buffer, name) != 0;
    };
    engine.seal = seal_recipe;
    const std::string said = g_level_rules.on_level(engine, mode, restart != 0);
    if (!said.empty()) log_line(said);
}

class bwded_plugin : public plutonium::sdk::plugin {
public:
    uint32_t plugin_version() override { return 1; }
    const char* plugin_name() override { return "bwded"; }
    bool is_game_supported(plutonium::sdk::game game) override {
        return game == plutonium::sdk::game::iw5;
    }

    static bool install_xpartygo_slot(const char* when) {
        auto* slot = reinterpret_cast<volatile LONG*>(kAddrXpartygoHandler);
        const LONG want = static_cast<LONG>(kExpectXpartygoFn);
        const LONG ours = static_cast<LONG>(reinterpret_cast<uintptr_t>(&hooked_xpartygo));
        if (InterlockedCompareExchange(slot, ours, want) != want) {
            report_arm_error(std::string(when) + ": xpartygo slot changed concurrently");
            return false;
        }
        g_hooked.store(true);
        g_armed.store(true);
        if (!g_plugins_dir.empty()) {
            std::error_code ec;
            fs::remove(g_plugins_dir / "bwded" / kArmErrorFileName, ec);
        }
        // Only after all 10 code sites verified and xpartygo installed: set positive-proof dvar
        // directly via CS-locked Cbuf_AddText (SDK scheduler() is a no-op in game clients).
        queue_cmd(format_armed_proof_cmd());
        if (!g_plugins_dir.empty()) {
            const HostIniConfig host_cfg = read_host_ini_config(g_plugins_dir / "bwded" / "host.ini");
            const std::string pt_cmd = format_playtest_default_cmd(
                host_cfg.playtest_feedback, seh_read_string_dvar("bw_ded_playtest").c_str());
            if (!pt_cmd.empty()) {
                queue_cmd(pt_cmd);
            }
        }
        refresh_usermaps_dvar(/*force=*/true, /*pace_chunks=*/true);
        maybe_launch_startup_update_check();
        log_line(std::string("ARMED (") + when +
                 ": LAN client; swapped [0x013071d0] -> hooked_xpartygo; 10 call targets matched DB3; bw_ded_armed=1)");
        return true;
    }

    static void deferred_arm_worker(uintptr_t base) {
        // Plugins load before Com_Init registers xpartygo into .bss (0x013071c8); wait up to 60 s.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (!g_arm_stop.load() && std::chrono::steady_clock::now() < deadline) {
            const SlotCheckResult sr = check_xpartygo_slot(seh_read_mem);
            if (sr.state == SlotState::kMatch) {
                const SiteCheckResult sc = verify_code_sites(base, seh_read_mem);
                if (!sc.ok) {
                    report_arm_error("deferred code site check failed: " + sc.reason);
                    return;
                }
                if (install_xpartygo_slot("deferred after Com_Init")) {
                    lobby_roll_poll_loop();
                }
                return;
            }
            if (sr.state == SlotState::kMismatch) {
                report_arm_error("deferred slot mismatch: " + sr.reason);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!g_arm_stop.load()) {
            report_arm_error("timed out waiting 60 s for xpartygo registration");
        }
    }

    void on_startup(plutonium::sdk::iinterface* iface, plutonium::sdk::game game) override {
        // Check -lan on line 1: when unarmed (online mode or non-matching process), return
        // immediately with ZERO disk writes, zero threads, and zero engine memory touches.
        g_launch = parse_launch_cmdline(GetCommandLineA());
        if (!g_launch.lan) return;
        if (game != plutonium::sdk::game::iw5) return;

        const bool arm_server = should_arm_server_rules(g_launch) && (iface != nullptr);
        const bool arm_client = should_arm_shim(g_launch);
        if (!arm_server && !arm_client) return;

        char dll_path[MAX_PATH] = {};
        if (GetModuleFileNameA(g_self_module, dll_path, MAX_PATH) > 0) {
            g_plugins_dir = fs::path(dll_path).parent_path();
            g_plutonium_root = g_plugins_dir.parent_path();
            g_log_path = g_plugins_dir / ("bwded_" + std::to_string(GetCurrentProcessId()) + ".log");
        }

        if (arm_server) {
            iface->callbacks()->on_game_init(server_game_init);
            log_line("SERVER RULES (the LAN match's own server): checked at the first level start");
            return;
        }

        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        const SiteCheckResult sc = verify_code_sites(base, seh_read_mem);
        if (!sc.ok) {
            report_arm_error("site check failed: " + sc.reason);
            return;
        }

        // Synchronously re-apply Weapon Lab's patched plutonium_common_mp.ff BEFORE Com_Init
        // opens fastfiles (FUN_0048ef80), so Plutonium Launcher LAN launches keep AK-74u /
        // Intervention edits intact on both the client and bwded-host.exe.
        {
            const WeaponLabPatchResult wl = reapply_weaponlab_plutonium_patch(g_plutonium_root);
            if (wl.state == WeaponLabPatchState::kReapplied ||
                wl.state == WeaponLabPatchState::kUpstreamChanged ||
                wl.state == WeaponLabPatchState::kSourceMismatch ||
                wl.state == WeaponLabPatchState::kCopyFailed) {
                log_line("weaponlab patch: " + wl.detail);
            }
        }

        sweep_stale_session_if_needed();

        const SlotCheckResult sr = check_xpartygo_slot(seh_read_mem);
        if (sr.state == SlotState::kMatch) {
            if (install_xpartygo_slot("startup")) {
                g_arm_stop.store(false);
                g_arm_thread = std::thread(lobby_roll_poll_loop);
            }
        } else if (sr.state == SlotState::kPending) {
            log_line("xpartygo slot 0x013071d0 pending (pre-Com_Init); waiting in background");
            g_arm_stop.store(false);
            g_arm_thread = std::thread(deferred_arm_worker, base);
        } else {
            report_arm_error("slot check failed: " + sr.reason);
        }
    }

    void on_shutdown() override {
        if (!g_launch.lan || g_log_path.empty()) return;
        g_arm_stop.store(true);
        if (g_arm_thread.joinable()) {
            g_arm_thread.join();
        }
        if (g_hooked.exchange(false)) {
            auto* slot = reinterpret_cast<volatile LONG*>(kAddrXpartygoHandler);
            const LONG ours = static_cast<LONG>(reinterpret_cast<uintptr_t>(&hooked_xpartygo));
            const LONG orig = static_cast<LONG>(kExpectXpartygoFn);
            InterlockedCompareExchange(slot, orig, ours);
            log_line("restored [0x013071d0] -> 0x0048f1a0");
        }
        g_poll_stop.store(true);
        // Signal bwded-host.exe to stop and wait up to 5 s so take_out() completes cleanly.
        stop_and_wait_host(5000);
        if (g_poll_thread.joinable()) {
            g_poll_thread.join();
        }
        {
            std::lock_guard<std::mutex> lk(g_session_mu);
            if (g_host_proc) {
                CloseHandle(g_host_proc);
                g_host_proc = nullptr;
            }
            g_host_pid = 0;
        }
        g_armed.store(false);
        log_line("shutdown complete");
    }
};

bwded_plugin g_plugin;

}  // namespace

PLUTONIUM_API plutonium::sdk::plugin* PLUTONIUM_CALLBACK on_initialize() {
    return &g_plugin;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_module = module;
    }
    return TRUE;
}
