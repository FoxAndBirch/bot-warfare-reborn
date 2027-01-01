// Pure-logic header for bwded.dll (compiled into both bwded.dll and bwded_shim_host.exe).
// All addresses and prologue bytes verified against the IW5 client binary.
#pragma once

#include "bwded_common.hpp"
#include "bwded_botnames.hpp"
#include "bot_lobby_cast.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <functional>

namespace bwded {

#include "bwded_card_tables.inc"

// ------------------------------------------------------------------ DB3 addresses

inline constexpr uintptr_t kPreferredImageBase = 0x00400000;
inline constexpr uintptr_t kAddrXpartygoStruct = 0x013071C8;
inline constexpr uintptr_t kAddrXpartygoNamePtr = 0x013071CC;
inline constexpr uintptr_t kAddrXpartygoHandler = 0x013071D0;
inline constexpr uintptr_t kExpectXpartygoFn = 0x0048F1A0;

inline constexpr uintptr_t kAddrXblivePrivateMatch = 0x05A9701C;
inline constexpr uintptr_t kAddrPartyBase = 0x0132ECA0;        // [0x132eca0] -> SessionData*, [+0x3a] = host flag
inline constexpr uintptr_t kAddrPartyActive = 0x01330BB8;      // == party + 0x1f18
inline constexpr uintptr_t kAddrConnState = 0x010625F4;        // clientUIActives[0].connectionState (0=DISCONNECTED, 3=CONNECTING, 6..10=LOADING/MAPCHANGE, 11=ACTIVE)
inline constexpr uintptr_t kAddrActiveMenu = 0x058F18F0;       // uiInfo.activeMenu (0=UIMENU_NONE, 1=UIMENU_MAIN, 2=UIMENU_INGAME, 7..9=LOBBY)

inline constexpr int kConnStateDisconnected = 0;
inline constexpr int kConnStateConnecting = 3;
inline constexpr int kConnStateActive = 11;

inline constexpr int kUiMenuNone = 0;
inline constexpr int kUiMenuMain = 1;

inline constexpr uintptr_t kFnCgScoresUp = 0x00445B10;
inline constexpr uintptr_t kFnClIsLocalClientInGame = 0x0048EE50;
inline constexpr uintptr_t kFnCmdAddCommand = 0x00545DF0;
inline constexpr uintptr_t kFnCbufAddText = 0x00545680;
inline constexpr uintptr_t kFnUiGetActiveMenu = 0x0058EF20;
inline constexpr uintptr_t kFnUiSetActiveMenu = 0x0058EF50;
inline constexpr uintptr_t kFnDvarFindVar = 0x005BDC40;
inline constexpr uintptr_t kFnDvarGetBool = 0x005BDCF0;
inline constexpr uintptr_t kFnDvarGetInt = 0x005BDD20;
inline constexpr uintptr_t kFnDvarGetString = 0x005BDD90;
inline constexpr uintptr_t kFnDvarGetVariantString = 0x005BDDC0;
inline constexpr uintptr_t kFnMatchRulesGetState = 0x006B8F40;
inline constexpr uintptr_t kFnMatchRulesLoadDSR = 0x006BB470;
inline constexpr uintptr_t kFnMatchRulesSaveDSR = 0x006BB4F0;

struct CodeSiteExpect {
    uintptr_t addr;
    const char* name;
    std::array<uint8_t, 8> bytes;
};

// Exact 8-byte DB3 prologues of the call targets START GAME needs.
// NOTE: Cmd_xpartygo (0x0048f1a0) is INTENTIONALLY excluded here because F1 measured
// Plutonium places a live 5-byte jmp (e9 5b c9 5b 12 -> 0x12a4bb00) directly on 0x0048f1a0
// while leaving the data pointer [0x013071d0] == 0x0048f1a0 intact.
inline constexpr std::array<CodeSiteExpect, 10> kS1CodeSites = {{
    {kFnCmdAddCommand,        "Cmd_AddCommand",        {0x56, 0x8b, 0x74, 0x24, 0x08, 0x56, 0xe8, 0xa5}},
    {kFnCbufAddText,          "Cbuf_AddText",          {0x6a, 0x1f, 0xe8, 0x29, 0xfa, 0x07, 0x00, 0x8b}},
    {kFnUiSetActiveMenu,      "UI_SetActiveMenu",      {0x51, 0x68, 0x40, 0xf6, 0x8e, 0x05, 0xe8, 0x25}},
    {kFnDvarFindVar,          "Dvar_FindVar",          {0x68, 0xec, 0xcd, 0x9c, 0x05, 0xff, 0x15, 0x04}},
    {kFnDvarGetBool,          "Dvar_GetBool",          {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8, 0x46, 0xff}},
    {kFnDvarGetInt,           "Dvar_GetInt",           {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8, 0x16, 0xff}},
    {kFnDvarGetString,        "Dvar_GetString",        {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8, 0xa6, 0xfe}},
    {kFnDvarGetVariantString, "Dvar_GetVariantString", {0x57, 0x8b, 0x7c, 0x24, 0x08, 0xe8, 0x76, 0xfe}},
    {kFnMatchRulesGetState,   "MatchRules_GetState",   {0xa1, 0x44, 0x25, 0x06, 0x01, 0x53, 0x33, 0xdb}},
    {kFnMatchRulesSaveDSR,    "MatchRules_SaveDSR",    {0x8b, 0x44, 0x24, 0x08, 0x83, 0xec, 0x48, 0x56}},
}};

// Only Back to lobby calls this one, so it is checked just before that call. It has not been read in a live client,
// and a mismatch must not turn START GAME back into the stock one.
inline constexpr std::array<CodeSiteExpect, 1> kRestoreCodeSites = {{
    {kFnMatchRulesLoadDSR,    "MatchRules_LoadDSR",    {0x8b, 0x44, 0x24, 0x04, 0x83, 0xec, 0x44, 0x50}},
}};

// Verifies clientUIActives[0].connectionState (0x010625f4) via CL_IsLocalClientInGame (0x0048ee50):
//   33 c0                 xor eax, eax
//   83 3d f4 25 06 01 0b  cmp dword ptr [0x010625f4], 0xb
// Checked separately so a mismatch never turns START GAME back into stock.
inline constexpr std::array<CodeSiteExpect, 1> kConnStateCodeSites = {{
    {kFnClIsLocalClientInGame, "CL_IsLocalClientInGame", {0x33, 0xc0, 0x83, 0x3d, 0xf4, 0x25, 0x06, 0x01}},
}};

// Verifies CG_ScoresUp (0x00445b10: clears cg.showScores and closes UIMENU_SCOREBOARD):
//   56 8b 74 24 08 56 e8 45  (push esi; mov esi,[esp+8]; push esi; call CG_IsActive)
// Checked separately right before bw_ded_nm_open so a mismatch never blocks START GAME arming.
inline constexpr std::array<CodeSiteExpect, 1> kScoresUpCodeSites = {{
    {kFnCgScoresUp, "CG_ScoresUp", {0x56, 0x8b, 0x74, 0x24, 0x08, 0x56, 0xe8, 0x45}},
}};

// Verifies uiInfo.activeMenu (0x058f18f0) via UI_GetActiveMenu (0x0058ef20):
//   a1 f0 18 8f 05 c3 cc cc  (mov eax, dword ptr [0x058f18f0]; ret; int3; int3)
// Checked separately so a mismatch never blocks START GAME arming (graceful timer fallback).
inline constexpr std::array<CodeSiteExpect, 1> kActiveMenuCodeSites = {{
    {kFnUiGetActiveMenu, "UI_GetActiveMenu", {0xa1, 0xf0, 0x18, 0x8f, 0x05, 0xc3, 0xcc, 0xcc}},
}};

inline constexpr const char* kArmErrorFileName = "arm_error.txt";

// ------------------------------------------------------------------ LAN gate

struct LaunchInfo {
    bool lan = false;
    bool dedicated = false;
    bool server_rules = false;  // "+set bw_ded_rules 1": only bwded-host.exe starts a server with it
    std::string evidence;
};

inline LaunchInfo parse_launch_cmdline(const char* cmdline) {
    LaunchInfo out;
    if (!cmdline) return out;
    std::vector<std::string> words;
    std::string cur;
    for (const char* p = cmdline;; ++p) {
        const char c = *p;
        if (c == ' ' || c == '\t' || c == '\0') {
            if (!cur.empty()) words.push_back(cur);
            cur.clear();
            if (c == '\0') break;
        } else if (c != '"') {
            cur.push_back(c);
        }
    }
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w == "-lan") {
            out.lan = true;
            out.evidence += "[-lan]";
        } else if (w == "-dedicated" || w == "+map" || w == "+devmap" || w == "+start_map_rotate") {
            out.dedicated = true;
            out.evidence += "[" + w + "]";
        } else if (w == "+set" && i + 2 < words.size() && words[i + 1] == "dedicated") {
            const std::string& v = words[i + 2];
            const bool digits = !v.empty() && v.find_first_not_of("0123456789") == std::string::npos;
            if (digits && v.find_first_not_of('0') != std::string::npos) {
                out.dedicated = true;
                out.evidence += "[+set dedicated " + v + "]";
            }
        } else if (w == "+set" && i + 2 < words.size() && words[i + 1] == "bw_ded_rules" && words[i + 2] == "1") {
            out.server_rules = true;
        }
    }
    return out;
}

inline bool should_arm_shim(const LaunchInfo& li) {
    return li.lan && !li.dedicated;
}

// The LAN match's own server: its levels' rules follow their mode (bwded_rules.hpp). No client and no other server.
inline bool should_arm_server_rules(const LaunchInfo& li) {
    return li.lan && li.dedicated && li.server_rules;
}

// ------------------------------------------------------------------ engine site verification

using MemReadFn = std::function<bool(uintptr_t addr, void* buf, size_t len)>;

struct SiteCheckResult {
    bool ok = false;
    std::string reason;
};

enum class SlotState {
    kMatch,       // [0x013071d0] == 0x0048f1a0 and name == "xpartygo"
    kPending,     // [0x013071d0] == 0 (Com_Init has not registered commands yet)
    kMismatch,    // unexpected pointer, bad name, or unreadable memory
};

struct SlotCheckResult {
    SlotState state = SlotState::kMismatch;
    std::string reason;
};

template <size_t N>
inline SiteCheckResult verify_sites(const std::array<CodeSiteExpect, N>& sites, uintptr_t image_base,
                                    const MemReadFn& read_mem) {
    SiteCheckResult res;
    if (image_base != kPreferredImageBase) {
        res.reason = "unexpected image base (expected 0x00400000)";
        return res;
    }
    for (const auto& site : sites) {
        std::array<uint8_t, 8> got = {};
        if (!read_mem(site.addr, got.data(), got.size())) {
            res.reason = std::string("unreadable code site: ") + site.name;
            return res;
        }
        if (got != site.bytes) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "%s@0x%08x bytes mismatch (got %02x %02x %02x %02x)",
                          site.name, static_cast<unsigned>(site.addr),
                          got[0], got[1], got[2], got[3]);
            res.reason = buf;
            return res;
        }
    }
    res.ok = true;
    res.reason = "all " + std::to_string(N) + " call targets matched DB3";
    return res;
}

inline SiteCheckResult verify_code_sites(uintptr_t image_base, const MemReadFn& read_mem) {
    return verify_sites(kS1CodeSites, image_base, read_mem);
}

inline std::string format_arm_error_msg(const std::string& reason) {
    const std::string clean = sanitize_cfg_value(reason);
    if (clean.empty()) return "Plutonium updated - Bot Server paused for safety";
    return "Plutonium updated - Bot Server paused for safety (" + clean + ")";
}

// Positive-proof dvar queued ONLY after all 9 sites verified and xpartygo slot installed.
// On arm failure, bwded.dll calls ZERO engine functions; Lua checks bw_ded_armed == "1".
inline std::string format_armed_proof_cmd() {
    return "set bw_ded_armed \"1\"\n";
}

inline SlotCheckResult check_xpartygo_slot(const MemReadFn& read_mem) {
    SlotCheckResult res;
    uint32_t name_ptr = 0;
    uint32_t handler_ptr = 0;
    if (!read_mem(kAddrXpartygoNamePtr, &name_ptr, sizeof(name_ptr)) ||
        !read_mem(kAddrXpartygoHandler, &handler_ptr, sizeof(handler_ptr))) {
        res.reason = "could not read xpartygo struct at 0x013071c8";
        return res;
    }
    if (handler_ptr == 0 && name_ptr == 0) {
        res.state = SlotState::kPending;
        res.reason = "xpartygo slot not yet registered (0x00000000)";
        return res;
    }
    char cname[16] = {};
    if (name_ptr < 0x10000 || !read_mem(name_ptr, cname, 9) || std::strncmp(cname, "xpartygo", 9) != 0) {
        res.reason = "xpartygo struct name mismatch at 0x013071cc";
        return res;
    }
    if (handler_ptr != kExpectXpartygoFn) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "xpartygo slot 0x013071d0 holds 0x%08x (want 0x%08x)",
                      handler_ptr, static_cast<unsigned>(kExpectXpartygoFn));
        res.reason = buf;
        return res;
    }
    res.state = SlotState::kMatch;
    res.reason = "xpartygo slot 0x013071d0 == 0x0048f1a0";
    return res;
}

inline SiteCheckResult verify_engine_sites(uintptr_t image_base, const MemReadFn& read_mem) {
    SiteCheckResult code = verify_code_sites(image_base, read_mem);
    if (!code.ok) return code;
    SlotCheckResult slot = check_xpartygo_slot(read_mem);
    if (slot.state != SlotState::kMatch) {
        SiteCheckResult fail;
        fail.ok = false;
        fail.reason = slot.reason;
        return fail;
    }
    SiteCheckResult ok;
    ok.ok = true;
    ok.reason = "all S1 sites verified";
    return ok;
}

// ------------------------------------------------------------------ divert decision table

struct DivertInputs {
    bool armed = false;
    bool lan = false;
    bool dedicated = false;
    bool session_active = false;
    bool cl_ingame = false;
    bool xblive_privatematch = false;
    bool party_host_flag = false;
    bool ded_enabled = true;        // S3 (D1a): bw_ded_enable defaults to ON when unset/empty
    bool bypass_once = false;       // S3: 1-shot stock fallback from bw_ded_status popup
    bool mod_installed = false;
    bool host_exe_present = false;
    bool manifest_present = false;
    bool botnav_bin_present = false;
    bool queue_locked = false;
    bool botplay_marker_present = false;
    std::string fs_game;
    std::string map_name;
    std::string gametype;
};

struct DivertDecision {
    bool divert = false;
    bool fallthrough_stock = false;
    bool already_active = false;  // session already running: re-open popup with live status
    std::string status_error;     // non-empty when divert failed precheck -> open popup showing error
    std::string log_reason;
};

// Default-ON helper for bw_ded_enable (D1a: empty/unset -> true; "0"/"false"/"off"/"no" -> false).
inline bool parse_dvar_default_on(const char* raw) {
    if (!raw || raw[0] == '\0') return true;
    std::string s(raw);
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (s == "0" || s == "false" || s == "off" || s == "no") return false;
    return true;
}

inline DivertDecision evaluate_divert(const DivertInputs& in) {
    DivertDecision d;
    if (!in.armed || !in.lan || in.dedicated) {
        d.fallthrough_stock = true;
        d.log_reason = "not armed / not LAN client";
        return d;
    }
    if (in.bypass_once) {
        d.fallthrough_stock = true;
        d.log_reason = "bw_ded_bypass_once=1 (stock fallback)";
        return d;
    }
    if (!in.ded_enabled) {
        d.fallthrough_stock = true;
        d.log_reason = "bw_ded_enable=0 (toggle off)";
        return d;
    }
    // Outside a Private Match lobby or not party host -> fall through untouched to stock 0x0048f1a0.
    if (!in.xblive_privatematch || !in.party_host_flag) {
        d.fallthrough_stock = true;
        d.log_reason = "not private match host";
        return d;
    }
    // Re-entrancy / in-match guard (S0 second review: host_flag & xblive_privatematch stay 1 in-match)
    if (in.cl_ingame) {
        d.fallthrough_stock = true;
        d.log_reason = "cl_ingame=1";
        return d;
    }
    if (in.session_active) {
        d.already_active = true;
        d.log_reason = "session already active";
        return d;
    }
    if (!is_safe_fs_game(in.fs_game)) {
        d.status_error = "Invalid or unsafe mod folder (fs_game).";
        d.log_reason = "unsafe fs_game";
        return d;
    }
    if (!is_safe_map_name(in.map_name) || !is_safe_gametype(in.gametype)) {
        d.status_error = "Invalid map or gametype selected in lobby.";
        d.log_reason = "invalid map/gametype";
        return d;
    }
    if (!in.mod_installed) {
        d.status_error = "Bot Warfare mod pack (z_svr_bots.iwd) is missing.";
        d.log_reason = "z_svr_bots.iwd missing";
        return d;
    }
    if (!in.host_exe_present) {
        d.status_error = "Missing session host: plugins/bwded/bwded-host.exe.";
        d.log_reason = "bwded-host.exe missing";
        return d;
    }
    if (!in.manifest_present) {
        d.status_error = "Missing manifest: plugins/bwded/manifest.json.";
        d.log_reason = "manifest.json missing";
        return d;
    }
    if (!in.botnav_bin_present) {
        d.status_error = "Missing botnav plugin: plugins/bwded/botnav.dll.bin.";
        d.log_reason = "botnav.dll.bin missing";
        return d;
    }
    if (in.queue_locked) {
        d.status_error = "Headless test queue is active on this machine.";
        d.log_reason = "queue.lock present";
        return d;
    }
    if (in.botplay_marker_present) {
        d.status_error = "A Bot-Play launcher session is already active.";
        d.log_reason = "botplay marker present";
        return d;
    }
    d.divert = true;
    d.log_reason = "bw_ded_enable=1 (diverting to bwded-host)";
    return d;
}

// ------------------------------------------------------------------ stock fallthrough & dvar truthy

struct StockFallthroughCheck {
    bool allow = false;
    std::string error;
};

// Fail-closed guard: never fall through to stock listen match while botplay_adapter.gsc is staged.
inline StockFallthroughCheck check_stock_fallthrough(bool adapter_still_exists) {
    StockFallthroughCheck c;
    if (adapter_still_exists) {
        c.allow = false;
        c.error = "botplay_adapter.gsc is still staged; refusing stock start (I17)";
        return c;
    }
    c.allow = true;
    return c;
}

inline bool parse_dvar_truthy(const char* raw) {
    if (!raw || raw[0] == '\0') return false;
    std::string s(raw);
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (s == "0" || s == "false" || s == "off" || s == "no") return false;
    if (s == "1" || s == "true" || s == "on" || s == "yes") return true;
    try {
        return std::stoi(s) != 0;
    } catch (...) {
        return false;
    }
}

// Machine-local host.ini playtest_feedback=1 support:
// - On shim arm, if host.ini enables playtest_feedback and bw_ded_playtest is unset/empty,
//   publish non-archived `set bw_ded_playtest "1"` so the Lobby UI shows ON by default.
// - On session start, host.ini playtest_feedback=1 forces playtest_feedback=true.
inline std::string format_playtest_default_cmd(bool host_ini_playtest, const char* current_dvar) {
    if (!host_ini_playtest) return {};
    if (current_dvar && current_dvar[0] != '\0') return {};
    return "set bw_ded_playtest \"1\"\n";
}

inline bool resolve_playtest_feedback_flag(const char* dvar_raw, bool host_ini_playtest) {
    return host_ini_playtest || parse_dvar_truthy(dvar_raw);
}

// ------------------------------------------------------------------ status.json parser

struct HostStatus {
    std::string state;
    std::string progress;
    std::string error;
    std::string nonce;
    int port = 0;
    uint32_t server_pid = 0;
};

inline bool parse_host_status(const std::string& json_text, HostStatus* out) {
    JsonVal j;
    if (!json_parse(json_text, &j) || j.type != JsonVal::kObj) return false;
    HostStatus s;
    s.state = j.str_or("state", "");
    s.progress = j.str_or("progress", "");
    s.error = j.str_or("error", "");
    s.nonce = j.str_or("nonce", "");
    s.port = static_cast<int>(j.int_or("port", 0));
    s.server_pid = static_cast<uint32_t>(j.int_or("server_pid", 0));
    *out = std::move(s);
    return !out->state.empty();
}

inline bool status_matches_nonce(const HostStatus& s, const std::string& expected_nonce) {
    if (expected_nonce.empty()) return true;
    return s.nonce == expected_nonce;
}

inline std::string format_popup_status(const HostStatus& s) {
    if (s.state == "failed") {
        const std::string msg = s.error.empty() ? s.progress : s.error;
        return "FAILED: " + sanitize_cfg_value(msg);
    }
    if (!s.progress.empty()) return sanitize_cfg_value(s.progress);
    return sanitize_cfg_value(s.state);
}

// ------------------------------------------------------------------ S4 client round-trip & lobby restore

struct ReturnSnapshot {
    std::string map_name;
    std::string gametype;
    std::string recipe_name;
    std::map<std::string, std::string> bot_dvars;
    bool valid = false;
};

// Positive 31-bit integer nonce so the poll thread can read bw_ded_back safely via Dvar_GetInt (0x5bdd20).
inline int make_session_nonce_int(uint32_t tick, uint32_t pid) {
    const uint32_t mixed = (tick ^ (pid * 2654435761U)) & 0x7FFFFFFFU;
    return 100000 + static_cast<int>(mixed % 1999900000U);
}

inline bool check_back_to_lobby_signal(int bw_ded_back_val, int expected_nonce) {
    return expected_nonce > 0 && bw_ded_back_val == expected_nonce;
}

// Main-thread command sequence to reopen the Private Match lobby after disconnect (F4 / I14).
inline std::string build_return_lobby_cmds() {
    return "ui_opensummary 0; systemlink 0; splitscreen 0; onlinegame 1; xblive_privatematch 1; "
           "xstartprivateparty; xstartprivatematch; openmenu menu_xboxlive_privatelobby\n";
}

// Post-onOpen restore commands for snapshotted map, mode, and managed bots_* dvars (I15).
inline std::string build_restore_dvars_cmds(const ReturnSnapshot& snap) {
    if (!snap.valid) return {};
    std::ostringstream ss;
    if (is_safe_map_name(snap.map_name)) {
        ss << "set ui_mapname \"" << snap.map_name << "\"\n";
    }
    if (is_safe_gametype(snap.gametype)) {
        ss << "set ui_gametype \"" << snap.gametype << "\"\n";
        ss << "set g_gametype \"" << snap.gametype << "\"\n";
    }
    for (const auto& [k, v] : snap.bot_dvars) {
        if (!is_safe_dvar_name(k)) continue;
        ss << "set " << k << " \"" << sanitize_cfg_value(v) << "\"\n";
    }
    return ss.str();
}

// Tracks client connectionState (0x010625f4) + cl_ingame + uiInfo.activeMenu (0x058f18f0)
// across a dedicated session so Pause -> Leave Game (disconnect) tears down the server and
// restores the lobby cleanly, while ExitLevel -> InitGame map transitions (including custom
// usermap reloads where CL_Disconnect/reconnect briefly drops connectionState to 0 while
// activeMenu == 0 or UIMENU_MAIN after bw_nm_open > 0 or bw_nm_changing > 0) NEVER kill the
// server mid-map-load.
inline constexpr uint64_t kLeaveGraceNormalMs = 2500;     // 2.5 s consecutive (0, 0) at main/lobby menu
inline constexpr uint64_t kLeaveGraceLoadingUiMs = 15000; // 15 s while activeMenu == UIMENU_NONE (CL_Disconnect / DB_LoadXAssets / map_rotate)
inline constexpr uint64_t kLeaveGraceNextMatchMs = 25000; // 25 s after bw_nm_open > 0 or bw_nm_changing > 0 (Play Again / Play Selected / Play Now)

struct SessionConnTracker {
    bool connect_queued = false;
    bool saw_connecting = false;         // observed conn_state >= 3 or cl_ingame == true
    bool saw_ingame = false;             // observed cl_ingame == true or conn_state == 11
    bool nextmatch_armed = false;        // observed bw_nm_open > 0 or bw_nm_changing > 0 (without bw_ded_back)
    bool nextmatch_saw_drop = false;     // observed !cl_ingame after nextmatch_armed (map reload in progress)
    int disconnected_ticks = 0;          // consecutive polls at conn_state == 0 && !cl_ingame after saw_connecting
    bool has_disconnected_since = false; // explicit flag so now_ms == 0 in unit tests works identically
    uint64_t disconnected_since_ms = 0;  // steady_clock ms when current continuous (0, 0) streak began
    uint64_t active_grace_ms = kLeaveGraceNormalMs;
};

inline bool update_session_conn_tracker(SessionConnTracker* t, bool conn_state_valid,
                                        int conn_state, bool cl_ingame,
                                        uint64_t now_ms,
                                        bool active_menu_valid = false,
                                        int active_menu = kUiMenuMain,
                                        bool nm_open_active = false,
                                        uint64_t normal_grace_ms = kLeaveGraceNormalMs,
                                        uint64_t loading_ui_grace_ms = kLeaveGraceLoadingUiMs,
                                        uint64_t nextmatch_grace_ms = kLeaveGraceNextMatchMs,
                                        int min_disconnected_ticks = 2,
                                        bool nm_changing_active = false) {
    if (!t || !t->connect_queued) return false;
    const bool active_in_game = cl_ingame || (conn_state_valid && conn_state == kConnStateActive);
    if (nm_changing_active) {
        // Explicit server-driven mid-match map switch (e.g. In-Game Bot Menu -> Play Now):
        // arm the 25 s reload grace even if this poll woke up after cl_ingame already dropped.
        t->nextmatch_armed = true;
        t->nextmatch_saw_drop = !active_in_game;
    } else if (active_in_game) {
        if (nm_open_active) {
            t->nextmatch_armed = true;
            t->nextmatch_saw_drop = false;
        } else if (t->nextmatch_armed && t->nextmatch_saw_drop) {
            // New map finished loading after a Next Match transition: reset cleanly for the new match.
            t->nextmatch_armed = false;
            t->nextmatch_saw_drop = false;
        }
    } else if (t->nextmatch_armed) {
        t->nextmatch_saw_drop = true;
    }

    if (cl_ingame || (conn_state_valid && conn_state >= kConnStateConnecting)) {
        t->saw_connecting = true;
        if (active_in_game) {
            t->saw_ingame = true;
        }
        t->disconnected_ticks = 0;
        t->has_disconnected_since = false;
        t->disconnected_since_ms = 0;
        return false;
    }
    // Without a verified connectionState read, never guess disconnect from !cl_ingame alone
    // because Next match / map_rotate drops cl_ingame while connectionState stays 3..10.
    if (!conn_state_valid) {
        t->disconnected_ticks = 0;
        t->has_disconnected_since = false;
        t->disconnected_since_ms = 0;
        return false;
    }
    if (conn_state == kConnStateDisconnected && !cl_ingame && t->saw_connecting) {
        if (!t->has_disconnected_since) {
            t->has_disconnected_since = true;
            t->disconnected_since_ms = now_ms;
        }
        ++t->disconnected_ticks;
        uint64_t grace_ms = normal_grace_ms;
        if (active_menu_valid && active_menu == kUiMenuNone && loading_ui_grace_ms > grace_ms) {
            grace_ms = loading_ui_grace_ms;
        }
        if (t->nextmatch_armed && nextmatch_grace_ms > grace_ms) {
            grace_ms = nextmatch_grace_ms;
        }
        t->active_grace_ms = grace_ms;
        const uint64_t elapsed_ms = (now_ms >= t->disconnected_since_ms)
                                        ? (now_ms - t->disconnected_since_ms)
                                        : 0;
        return t->disconnected_ticks >= std::max(1, min_disconnected_ticks) &&
               elapsed_ms >= grace_ms;
    }
    t->disconnected_ticks = 0;
    t->has_disconnected_since = false;
    t->disconnected_since_ms = 0;
    return false;
}

// Decides whether a START GAME click in the Private Match lobby sees a stopping or already-disconnected
// prior session that should be drained synchronously before launching a new match, instead of
// reopening a stale "Joining local bot server..." status popup.
inline bool should_drain_stale_session_on_start(bool session_active, bool session_connected,
                                                bool session_stopping, bool cl_ingame,
                                                bool conn_state_valid, int conn_state) {
    if (!session_active || cl_ingame) return false;
    if (session_stopping) return true;
    if (session_connected && (!conn_state_valid || conn_state == kConnStateDisconnected)) {
        return true;
    }
    return false;
}

// Round-robin UDP port selection across [min_port..max_port]: scans starting right after
// `last_port` (wrapping around) so back-to-back sessions never collide on port/recipe/cfg/log/trace.
template <typename ProbeFn>
inline int select_next_udp_port(int last_port, ProbeFn&& is_free,
                                int min_port = kMinSessionPort,
                                int max_port = kMaxSessionPort) {
    if (min_port > max_port) return 0;
    const int span = max_port - min_port + 1;
    const int start = (last_port >= min_port && last_port < max_port)
                          ? (last_port + 1)
                          : min_port;
    for (int offset = 0; offset < span; ++offset) {
        const int port = min_port + ((start - min_port + offset) % span);
        if (is_free(port)) return port;
    }
    return 0;
}

// While a prior session's marker (plugins/bwded.session.json) is still on disk and
// storage/iw5/bots.txt.bwded-bak exists, read the owner's real bots.txt backup instead of
// the still-staged generated bots.txt.
inline fs::path resolve_owner_bots_txt_path(const fs::path& plutonium_root) {
    std::error_code ec;
    const fs::path storage = plutonium_root / "storage" / "iw5";
    const fs::path marker = plutonium_root / "plugins" / kMarkerName;
    const fs::path bak = storage / "bots.txt.bwded-bak";
    if (fs::exists(marker, ec) && fs::is_regular_file(bak, ec)) {
        return bak;
    }
    return storage / "bots.txt";
}

// Wait helper that polls in <=50 ms slices and aborts immediately when `respect_stop` is true
// and `*stop_flag` becomes set. Returns true if `wait_step` signalled completion before timeout/stop.
template <typename WaitStepFn>
inline bool wait_handle_interruptible(uint32_t wait_ms, const std::atomic<bool>* stop_flag,
                                      bool respect_stop, WaitStepFn&& wait_step) {
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
    while (std::chrono::steady_clock::now() < dl) {
        if (respect_stop && stop_flag && stop_flag->load()) return false;
        const auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            dl - std::chrono::steady_clock::now()).count();
        if (rem_ms <= 0) break;
        const uint32_t slice = static_cast<uint32_t>(std::min<int64_t>(rem_ms, 50));
        if (wait_step(slice)) return true;
    }
    return false;
}

// Watches server-driven bw_nm_open integer counter while connected && cl_ingame:
// resets *last_nm_open = 0 on disconnect, map reload (!cl_ingame), or bw_nm_open <= 0;
// triggers once whenever nm_open_val > 0 && nm_open_val != *last_nm_open.
inline bool should_open_nextmatch_menu(bool connected, bool cl_ingame,
                                       int nm_open_val, int* last_nm_open) {
    if (!last_nm_open) return false;
    if (!connected || !cl_ingame || nm_open_val <= 0) {
        *last_nm_open = 0;
        return false;
    }
    if (nm_open_val != *last_nm_open) {
        *last_nm_open = nm_open_val;
        return true;
    }
    return false;
}

inline std::string build_nextmatch_open_cmd() {
    return "openmenu bots_nextmatch\n";
}

// Watches server-driven bw_ig_open integer counter while connected && cur_ingame:
// resets *last_ig_open = 0 on disconnect, map reload (!cur_ingame), or bw_ig_open <= 0;
// triggers once whenever ig_open_val > 0 && ig_open_val != *last_ig_open.
inline bool should_open_ingame_menu(bool connected, bool cur_ingame,
                                    int ig_open_val, int* last_ig_open) {
    if (!last_ig_open) return false;
    if (!connected || !cur_ingame || ig_open_val <= 0) {
        *last_ig_open = 0;
        return false;
    }
    if (ig_open_val != *last_ig_open) {
        *last_ig_open = ig_open_val;
        return true;
    }
    return false;
}

inline std::string build_ingame_open_cmd() {
    return "openmenu bots_ingame\n";
}

// Candidate argument order for MatchRules_LoadDSR (0x6bb470): tries admin/<name> first (where
// MatchRules_SaveDSR 0x6bb4f0 writes storage/iw5/admin/<name>.dsr), then bare <name>.
inline std::vector<std::string> dsr_reload_candidates(const std::string& recipe_name) {
    if (!is_safe_recipe_name(recipe_name)) return {};
    return {"admin/" + recipe_name, recipe_name};
}

// Fail-closed I14 guard before calling MatchRules_LoadDSR (0x6bb470 -> 0x56fb40 -> [MatchRules_GetState()+8]).
inline bool can_reload_recipe_now(bool onlinegame, bool privatematch,
                                  uintptr_t state_ptr, uintptr_t rules_buf) {
    return onlinegame && privatematch && state_ptr >= 0x10000 && rules_buf >= 0x10000;
}

// ------------------------------------------------------------------ Lobby Roster Roller

inline constexpr int kMaxLobbyBots = 17;
inline constexpr int kMaxLobbyPlayers = 18;
inline constexpr int kMaxIw5Rank = 79;
inline constexpr int kMaxIw5Prestige = 20;

struct RankBracket {
    int rank_min = 34;      // internal IW5 rank 0..79 (Display Level = rank + 1)
    int rank_max = 67;
    int prestige_min = 0;   // 0..20
    int prestige_max = 2;
};

struct LobbyBotEntry {
    std::string name;            // <=15 chars valid IW5 base name (stripped of leading [TAG])
    std::string raw_name;        // Pre-strip full handle (in-memory for femboy/lean checks)
    std::string tier;            // canonical lowercase tier name (rookie..legend, unc, unfair, aim_only)
    int rank = 34;               // internal IW5 rank 0..79
    int prestige = 0;            // 0..20
    int title_row = 1;           // mp/cardTitleTable.csv row index
    int icon_row = 42;           // mp/cardIconTable.csv row index
    std::string archetype;       // canonical id ("rusher".."femboy") or "" when off
    std::string archetype_title; // display title ("Rusher", "Actual Bot", ...) or "" when off
    std::string clantag;         // 1..4 ASCII alnum tag or "" when none

    std::string effective_raw_name() const {
        if (!raw_name.empty()) return raw_name;
        if (!clantag.empty()) return "[" + clantag + "] " + name;
        return name;
    }
};

struct LobbyRollConfig {
    int fill = 0;
    int fill_mode = 0;              // 0=total players, 1=fixed bots, 4=balance humans
    int human_count = 1;            // party_partyPlayerCountNum (F2: clamped to 1..18)
    std::string skill = "regular";
    std::string skill_own_team = "same";
    std::string gametype = "war";
    int loadout_rank_mode = -3;     // -3=match difficulty, -2=random high, -1=match player, 0=random wide, >0=fixed
    double loadout_rank_spread = 8.0; // mirrors bots_loadout_rank_spread (default 8)
    int loadout_prestige_mode = -2; // -2=bracket/auto, -1=match player, 0..20=fixed
    int human_rank = 44;
    int human_prestige = 0;
    bool random_names = true;
    int owner_name_share_pct = kDefaultOwnerNameSharePct;
    int femboy_chance_pct = -1;     // mirrors bots_personality_femboy (0..100, -1 = default)
    int unc_cameo_pct = 50;         // mirrors bots_skill_unc_cameo (0..100, default 50)
    // Stage 1-3 Lobby Player Cards + Chemistry Preview fields (parts[12..20])
    std::string ui_mapname = "mp_dome";
    std::string custom_map;
    std::string custom_map_stock;
    int brain_chemistry = -1;       // mirrors bots_brain_chemistry (-1=Auto, 0..4=Locked)
    int personality_mode = 1;       // mirrors bots_personality (0=Off, 1=Random, 2=Forced)
    std::string personality_force = "rusher";
    bool personality_names = true;  // mirrors bots_personality_names
    int streamer_pct = 50;          // mirrors bots_personality_streamer
    int actualbot_pct = 50;         // mirrors bots_personality_actualbot
    int prev_auto_chem = -1;        // previous lobby Auto chemistry for SHUFFLE no-repeat
    std::vector<std::string> owner_names;
    uint64_t seed = 0;
};

struct LobbyRollResult {
    std::vector<LobbyBotEntry> roster;
    uint32_t lobby_seed = 0;        // Positive 31-bit seed for Match 1 (both Auto and Locked)
    int rank_mode = -3;             // Records cfg.loadout_rank_mode for bw_lobby_rank_mode
    int chem_id = 0;                // 0..4
    bool chem_is_auto = true;       // true iff bots_brain_chemistry == -1
    std::string chem_label = "Balanced";
    std::string resolved_map = "mp_dome";
    std::string gametype = "war";
    botlobby::LobbySignature sig{};
};

inline const CardTitleEntry* find_card_title_by_row(int row_idx) {
    for (size_t i = 0; i < kCardTitleCount; ++i) {
        if (kCardTitles[i].row_idx == row_idx) return &kCardTitles[i];
    }
    return &kCardTitles[0];
}

inline const CardIconEntry* find_card_icon_by_row(int row_idx) {
    const CardIconEntry* fallback = &kCardIcons[0];
    for (size_t i = 0; i < kCardIconCount; ++i) {
        if (kCardIcons[i].row_idx == row_idx) return &kCardIcons[i];
        if (kCardIcons[i].row_idx == 42) fallback = &kCardIcons[i];
    }
    return fallback;
}

inline int roll_card_title_row(std::mt19937_64& rng, bool allow_prestige) {
    size_t count = 0;
    for (size_t i = 0; i < kCardTitleCount; ++i) {
        if (allow_prestige || !kCardTitles[i].is_prestige) ++count;
    }
    if (count == 0) return kCardTitles[0].row_idx;
    size_t pick = static_cast<size_t>(rng() % static_cast<uint64_t>(count));
    for (size_t i = 0; i < kCardTitleCount; ++i) {
        if (!allow_prestige && kCardTitles[i].is_prestige) continue;
        if (pick == 0) return kCardTitles[i].row_idx;
        --pick;
    }
    return kCardTitles[0].row_idx;
}

inline int roll_card_icon_row(std::mt19937_64& rng, bool allow_prestige) {
    size_t count = 0;
    for (size_t i = 0; i < kCardIconCount; ++i) {
        if (allow_prestige || !kCardIcons[i].is_prestige) ++count;
    }
    if (count == 0) return 42;
    size_t pick = static_cast<size_t>(rng() % static_cast<uint64_t>(count));
    for (size_t i = 0; i < kCardIconCount; ++i) {
        if (!allow_prestige && kCardIcons[i].is_prestige) continue;
        if (pick == 0) return kCardIcons[i].row_idx;
        --pick;
    }
    return 42;
}

inline bool is_valid_cod_clantag(const std::string& tag) {
    if (tag.empty() || tag.size() > 4) return false;
    for (unsigned char c : tag) {
        if (!std::isalnum(c)) return false;
    }
    return true;
}

inline std::string trim_ascii_lower(const std::string& raw) {
    size_t a = 0;
    size_t b = raw.size();
    while (a < b && std::isspace(static_cast<unsigned char>(raw[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(raw[b - 1]))) --b;
    return ascii_lower(raw.substr(a, b - a));
}

// Mirrors _bot_difficulty.gsc::diff_resolve_raw + diff_stage12_spec.
inline std::string normalize_difficulty_tier(const std::string& raw) {
    const std::string s = trim_ascii_lower(raw);
    if (s.empty()) return "regular";
    if (s == "0" || s == "mixed") return "mixed";
    if (s == "rookie" || s == "easiest") return "rookie";
    if (s == "1" || s == "casual" || s == "easy") return "casual";
    if (s == "2" || s == "regular" || s == "medium") return "regular";
    if (s == "3" || s == "veteran" || s == "hard") return "veteran";
    if (s == "elite") return "elite";
    if (s == "legend" || s == "hardest") return "legend";
    if (s == "unc") return "unc";
    if (s == "4" || s == "unfair") return "unfair";
    if (s == "aim_only" || s == "perfect aim no brain" || s == "perfect aim, no brain") return "aim_only";
    return "regular";
}

// Exact match to _bot_identity.gsc::identity_difficulty_bracket (internal rank 0..79 = Level 1..80).
inline RankBracket difficulty_bracket_for_tier(const std::string& tier) {
    const std::string t = normalize_difficulty_tier(tier);
    if (t == "rookie")   return {0, 17, 0, 0};
    if (t == "casual")   return {18, 41, 0, 0};
    if (t == "regular")  return {34, 67, 0, 2};
    if (t == "veteran")  return {44, 79, 2, 6};
    if (t == "elite")    return {54, 79, 6, 10};
    if (t == "legend")   return {69, 79, 10, 15};
    if (t == "unc")      return {34, 79, 0, 10};
    if (t == "unfair" || t == "aim_only") return {79, 79, 20, 20};
    return {34, 67, 0, 2};
}

inline bool is_team_based_gametype(const std::string& gt) {
    const std::string g = trim_ascii_lower(gt);
    return !(g == "dm" || g == "gun" || g == "oic" || g == "jugg");
}

// Mirrors _bot_personality.gsc::bot_is_unc_excluded (quickscoper, rambo, streamer, gremlin, femboy).
inline bool is_unc_excluded_family(int family_idx) {
    if (family_idx < 0 || family_idx >= kLeanFamilyCount) return false;
    const std::string fn = kLeanFamilyNames[family_idx];
    return fn == "quickscoper" || fn == "rambo" || fn == "streamer" ||
           fn == "gremlin" || fn == "femboy";
}

inline bool is_unc_allowed_name(const std::string& name) {
    return !is_unc_excluded_family(classify_name_family(name));
}

// Mirrors _bot_difficulty.gsc::diff_roll_v32 (6 human ladder tiers + rare Unc cameo capped at 2; NEVER Unfair).
inline std::string roll_mixed_tier(std::mt19937_64& rng, int& unc_cameos, bool unc_allowed = true) {
    const int unc_w = (unc_allowed && unc_cameos < 2) ? 4 : 0;
    const int total = 12 + 20 + 30 + 20 + 10 + 4 + unc_w;
    int r = static_cast<int>(rng() % static_cast<uint64_t>(total));
    if (r < 12) return "rookie";
    r -= 12;
    if (r < 20) return "casual";
    r -= 20;
    if (r < 30) return "regular";
    r -= 30;
    if (r < 20) return "veteran";
    r -= 20;
    if (r < 10) return "elite";
    r -= 10;
    if (r < 4) return "legend";
    ++unc_cameos;
    return "unc";
}

// Cap bots at min(17, 18 - human_count) and match _bot_lobby.gsc mode 0/1/4 math.
inline int compute_lobby_bot_count(int fill, int fill_mode, int human_count) {
    const int humans = std::clamp(human_count, 1, kMaxLobbyPlayers);
    const int max_bots = std::min(kMaxLobbyBots, kMaxLobbyPlayers - humans);
    if (fill <= 0 || max_bots <= 0) return 0;
    int target = fill;
    if (fill_mode == 0 || fill_mode == 2 || fill_mode == 4 || fill_mode == 5) {
        target -= humans;
    }
    return std::clamp(target, 0, max_bots);
}

inline std::string sanitize_lobby_token(const std::string& raw) {
    std::string out = sanitize_cfg_value(raw);
    out.erase(std::remove(out.begin(), out.end(), '|'), out.end());
    return out;
}

inline std::string format_lobby_bot_dvar(const LobbyBotEntry& e) {
    const std::string name = sanitize_lobby_token(e.name);
    const std::string tier = sanitize_lobby_token(e.tier.empty() ? "regular" : e.tier);
    const int rank = std::clamp(e.rank, 0, kMaxIw5Rank);
    const int prestige = std::clamp(e.prestige, 0, kMaxIw5Prestige);
    const int trow = (e.title_row > 0) ? e.title_row : 1;
    const int irow = (e.icon_row > 0) ? e.icon_row : 42;
    const std::string arch_clean = sanitize_lobby_token(e.archetype);
    const std::string arch_tok = arch_clean.empty() ? "-" : arch_clean;
    const std::string clan_clean = is_valid_cod_clantag(e.clantag) ? e.clantag : std::string();
    const std::string clan_tok = clan_clean.empty() ? "-" : clan_clean;
    return name + "|" + tier + "|" + std::to_string(rank) + "|" + std::to_string(prestige) + "|" +
           std::to_string(trow) + "|" + std::to_string(irow) + "|" + arch_tok + "|" + clan_tok;
}

inline bool parse_lobby_bot_dvar(const std::string& raw, LobbyBotEntry* out) {
    if (!out || raw.empty()) return false;
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= raw.size()) {
        const size_t sep = raw.find('|', start);
        if (sep == std::string::npos) {
            parts.push_back(raw.substr(start));
            break;
        }
        parts.push_back(raw.substr(start, sep - start));
        start = sep + 1;
    }
    if (parts.size() != 4 && parts.size() != 8) return false;
    if (!is_valid_bot_name(parts[0]) || parts[1].empty()) return false;
    int r = 0;
    int p = 0;
    int trow = 1;
    int irow = 42;
    try {
        r = std::stoi(parts[2]);
        p = std::stoi(parts[3]);
        if (parts.size() == 8) {
            trow = std::stoi(parts[4]);
            irow = std::stoi(parts[5]);
        }
    } catch (...) {
        return false;
    }
    LobbyBotEntry e;
    e.name = parts[0];
    e.tier = normalize_difficulty_tier(parts[1]);
    e.rank = std::clamp(r, 0, kMaxIw5Rank);
    e.prestige = std::clamp(p, 0, kMaxIw5Prestige);
    e.title_row = (trow > 0) ? trow : 1;
    e.icon_row = (irow > 0) ? irow : 42;
    if (parts.size() == 8) {
        if (!parts[6].empty() && parts[6] != "-") {
            const int aidx = botlobby::find_archetype_index(parts[6]);
            if (aidx >= 0) {
                e.archetype = botlobby::kArchetypes[aidx].key;
                e.archetype_title = botlobby::kArchetypes[aidx].title;
            }
        }
        if (!parts[7].empty() && parts[7] != "-" && is_valid_cod_clantag(parts[7])) {
            e.clantag = parts[7];
        }
    }
    e.raw_name = e.clantag.empty() ? e.name : ("[" + e.clantag + "] " + e.name);
    *out = std::move(e);
    return true;
}

// Mirrors _bot_identity.gsc::identity_noise (12-sample Irwin-Hall approximation in [-6, +6]).
inline double roll_identity_noise(std::mt19937_64& rng) {
    std::uniform_real_distribution<double> dist(0.0, 1.0);
    double noise = -6.0;
    for (int i = 0; i < 12; ++i) noise += dist(rng);
    return noise;
}

// Forward declaration (implemented below in Custom usermaps section) so roll_lobby_roster_full
// resolves stale bw_custom_map with the exact same rule as START GAME.
struct LaunchMapResolution;
inline LaunchMapResolution resolve_launch_map_checked(const std::string& ui_mapname,
                                                      const std::string& bw_custom_map,
                                                      const std::string& bw_custom_map_stock);

inline LobbyRollResult roll_lobby_roster_full(const LobbyRollConfig& cfg);

inline std::vector<LobbyBotEntry> roll_lobby_roster(const LobbyRollConfig& cfg) {
    return roll_lobby_roster_full(cfg).roster;
}

// F1-verified startup-resident IW5 rank/prestige shader lookup (matches mp/rankicontable.csv).
// Prestige 11..20 -> master_prestige_01..10 (patch_mp.ff); Prestige 1..10 -> rank_prestige1..10 (common_mp.ff);
// Prestige 0 (ranks 0..79) -> 22 base rank_* shaders (common_mp.ff).
inline std::string rank_shader_for_iw5(int rank, int prestige) {
    const int p = std::clamp(prestige, 0, kMaxIw5Prestige);
    if (p >= 11) {
        const int idx = p - 10;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "master_prestige_%02d", idx);
        return buf;
    }
    if (p >= 1) {
        return "rank_prestige" + std::to_string(p);
    }
    const int r = std::clamp(rank, 0, kMaxIw5Rank);
    struct BaseRankRange { int lo; int hi; const char* shader; };
    static constexpr BaseRankRange kBaseRanks[] = {
        {0,  2,  "rank_pvt1"},
        {3,  5,  "rank_pfc1"},
        {6,  8,  "rank_spc1"},
        {9,  11, "rank_cpl1"},
        {12, 14, "rank_sgt1"},
        {15, 18, "rank_ssgt1"},
        {19, 22, "rank_sfc1"},
        {23, 26, "rank_msgt1"},
        {27, 30, "rank_1stsgt1"},
        {31, 34, "rank_sgtmaj1"},
        {35, 38, "rank_cmdsgtmaj1"},
        {39, 42, "rank_2ndlt1"},
        {43, 46, "rank_1stlt1"},
        {47, 50, "rank_capt1"},
        {51, 54, "rank_maj1"},
        {55, 58, "rank_ltcol1"},
        {59, 62, "rank_col1"},
        {63, 66, "rank_bgen1"},
        {67, 70, "rank_majgen1"},
        {71, 74, "rank_ltgen1"},
        {75, 78, "rank_gen1"},
        {79, 79, "rank_comm1"},
    };
    for (const auto& row : kBaseRanks) {
        if (r >= row.lo && r <= row.hi) return row.shader;
    }
    return "rank_pvt1";
}

// Atomically publishes bw_lobby_count, bw_lobby_bot1..17 (8-field), pre-split companion dvars
// (name, level, rank shader, clan tag, card title shader/text/trgb, emblem shader, archetype),
// chemistry preview dvars (bw_lobby_chem_id/label/mode), and bw_lobby_gen LAST as the commit marker.
inline std::string build_lobby_roster_dvars_cmd(const LobbyRollResult& res, uint32_t gen) {
    const size_t n = std::min(res.roster.size(), static_cast<size_t>(kMaxLobbyBots));
    std::ostringstream ss;
    ss << "set bw_lobby_count \"" << n << "\"\n";
    for (size_t i = 0; i < static_cast<size_t>(kMaxLobbyBots); ++i) {
        const size_t slot = i + 1;
        if (i < n) {
            const auto& b = res.roster[i];
            const int r = std::clamp(b.rank, 0, kMaxIw5Rank);
            const int p = std::clamp(b.prestige, 0, kMaxIw5Prestige);
            const std::string clean_name = sanitize_lobby_token(b.name);
            const std::string clan_tok = is_valid_cod_clantag(b.clantag) ? b.clantag : std::string("-");
            const CardTitleEntry* te = find_card_title_by_row(b.title_row);
            const CardIconEntry* ie = find_card_icon_by_row(b.icon_row);
            const std::string tsh = te ? sanitize_cfg_value(te->shader) : std::string("iw5_cardtitle_camo_snow");
            const std::string ttxt_raw = te ? sanitize_cfg_value(te->display_title) : std::string();
            const std::string ttxt = ttxt_raw.empty() ? std::string("-") : ttxt_raw;
            const unsigned trgb = te ? static_cast<unsigned>(te->color_idx) : 0u;
            const std::string ish = ie ? sanitize_cfg_value(ie->shader) : std::string("cardicon_cod4");
            const std::string arch_raw = !b.archetype_title.empty()
                                         ? sanitize_cfg_value(b.archetype_title)
                                         : sanitize_cfg_value(botlobby::archetype_title_from_key(b.archetype));
            const std::string arch_tok = arch_raw.empty() ? std::string("-") : arch_raw;

            ss << "set bw_lobby_bot" << slot << " \"" << format_lobby_bot_dvar(b) << "\"\n";
            ss << "set bw_lobby_bot_name_" << slot << " \"" << clean_name << "\"\n";
            ss << "set bw_lobby_bot_level_" << slot << " \"" << (r + 1) << "\"\n";
            ss << "set bw_lobby_bot_shader_" << slot << " \"" << rank_shader_for_iw5(r, p) << "\"\n";
            ss << "set bw_lobby_bot_clan_" << slot << " \"" << clan_tok << "\"\n";
            ss << "set bw_lobby_bot_tsh_" << slot << " \"" << tsh << "\"\n";
            ss << "set bw_lobby_bot_ttxt_" << slot << " \"" << ttxt << "\"\n";
            ss << "set bw_lobby_bot_trgb_" << slot << " \"" << trgb << "\"\n";
            ss << "set bw_lobby_bot_ish_" << slot << " \"" << ish << "\"\n";
            ss << "set bw_lobby_bot_arch_" << slot << " \"" << arch_tok << "\"\n";
        } else {
            ss << "set bw_lobby_bot" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_name_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_level_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_shader_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_clan_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_tsh_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_ttxt_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_trgb_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_ish_" << slot << " \"\"\n";
            ss << "set bw_lobby_bot_arch_" << slot << " \"\"\n";
        }
    }
    const int cid = std::clamp(res.chem_id, 0, static_cast<int>(botlobby::kChemCount) - 1);
    const std::string clabel = !res.chem_label.empty()
                               ? sanitize_cfg_value(res.chem_label)
                               : std::string(botlobby::lobby_chem_label(cid));
    ss << "set bw_lobby_chem_id \"" << cid << "\"\n";
    ss << "set bw_lobby_chem_label \"" << clabel << "\"\n";
    ss << "set bw_lobby_chem_mode \"" << (res.chem_is_auto ? "auto" : "locked") << "\"\n";
    ss << "set bw_lobby_rank_mode \"" << res.rank_mode << "\"\n";
    ss << "set bw_lobby_gen \"" << gen << "\"\n";
    return ss.str();
}

inline std::string build_lobby_roster_dvars_cmd(const std::vector<LobbyBotEntry>& roster, uint32_t gen) {
    LobbyRollResult res;
    res.roster = roster;
    return build_lobby_roster_dvars_cmd(res, gen);
}

inline std::string format_lobby_roster_dvar_cmd(const std::vector<LobbyBotEntry>& roster, uint32_t gen) {
    return build_lobby_roster_dvars_cmd(roster, gen);
}

inline bool should_trigger_lobby_poll(bool armed, bool cl_ingame, int req, int last_req) {
    return armed && !cl_ingame && req > 0 && req != last_req;
}

// Parses Lua's 21-field (back-compat 10/11/12-field) bw_lobby_roll_spec string:
// 0..11: fill|fill_mode|skill|skill_own_team|loadout_rank|loadout_prestige|gametype|random_names|owner_pct|humans|unc_cameo_pct|femboy_pct
// 12..20: ui_mapname|bw_custom_map|bw_custom_map_stock|bots_brain_chemistry|bots_personality|bots_personality_force|bots_personality_names|bots_personality_streamer|bots_personality_actualbot
// Avoids calling Dvar_GetVariantString (which calls va()/Sys_GetValue TLS) from a worker thread.
inline bool parse_lobby_roll_spec(const std::string& spec, LobbyRollConfig* out) {
    if (!out) return false;
    LobbyRollConfig cfg;
    if (spec.empty()) {
        *out = std::move(cfg);
        return false;
    }
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= spec.size()) {
        const size_t sep = spec.find('|', start);
        if (sep == std::string::npos) {
            parts.push_back(spec.substr(start));
            break;
        }
        parts.push_back(spec.substr(start, sep - start));
        start = sep + 1;
    }
    auto parse_i = [](const std::string& s, int def_val) -> int {
        if (s.empty()) return def_val;
        try {
            return std::stoi(s);
        } catch (...) {
            return def_val;
        }
    };
    auto decode_opt = [](const std::string& s) -> std::string {
        return (s.empty() || s == "-") ? std::string() : s;
    };
    if (parts.size() > 0) cfg.fill = parse_i(parts[0], 0);
    if (parts.size() > 1) cfg.fill_mode = parse_i(parts[1], 0);
    if (parts.size() > 2 && !parts[2].empty()) cfg.skill = parts[2];
    if (parts.size() > 3 && !parts[3].empty()) cfg.skill_own_team = parts[3];
    if (parts.size() > 4) cfg.loadout_rank_mode = parse_i(parts[4], -3);
    if (parts.size() > 5) cfg.loadout_prestige_mode = parse_i(parts[5], -2);
    if (parts.size() > 6 && !parts[6].empty()) cfg.gametype = parts[6];
    if (parts.size() > 7) cfg.random_names = parse_dvar_default_on(parts[7].c_str());
    if (parts.size() > 8) cfg.owner_name_share_pct = std::clamp(parse_i(parts[8], kDefaultOwnerNameSharePct), 0, 100);
    if (parts.size() > 9) cfg.human_count = std::clamp(parse_i(parts[9], 1), 1, kMaxLobbyPlayers);
    if (parts.size() > 10) cfg.unc_cameo_pct = std::clamp(parse_i(parts[10], 50), 0, 100);
    if (parts.size() > 11 && !parts[11].empty()) {
        cfg.femboy_chance_pct = std::clamp(parse_i(parts[11], 10), 0, 100);
    }
    if (parts.size() > 12) {
        const std::string m = decode_opt(parts[12]);
        if (!m.empty()) cfg.ui_mapname = m;
    }
    if (parts.size() > 13) cfg.custom_map = decode_opt(parts[13]);
    if (parts.size() > 14) cfg.custom_map_stock = decode_opt(parts[14]);
    if (parts.size() > 15 && !parts[15].empty()) {
        const int bc = parse_i(parts[15], -1);
        cfg.brain_chemistry = (bc >= 0 && bc < static_cast<int>(botlobby::kChemCount)) ? bc : -1;
    }
    if (parts.size() > 16 && !parts[16].empty()) {
        cfg.personality_mode = std::clamp(parse_i(parts[16], 1), 0, 2);
    }
    if (parts.size() > 17) {
        const std::string pf = decode_opt(parts[17]);
        if (!pf.empty()) cfg.personality_force = pf;
    }
    if (parts.size() > 18 && !parts[18].empty()) {
        cfg.personality_names = parse_dvar_default_on(parts[18].c_str());
    }
    if (parts.size() > 19 && !parts[19].empty()) {
        cfg.streamer_pct = std::clamp(parse_i(parts[19], 50), 0, 100);
    }
    if (parts.size() > 20 && !parts[20].empty()) {
        cfg.actualbot_pct = std::clamp(parse_i(parts[20], 50), 0, 100);
    }
    if (parts.size() > 21 && !parts[21].empty() && parts[21] != "-") {
        try {
            cfg.loadout_rank_spread = std::fabs(std::stod(parts[21]));
        } catch (...) {
            cfg.loadout_rank_spread = 8.0;
        }
    }
    *out = std::move(cfg);
    return parts.size() >= 10;
}

// Monotonic positive wall-clock millisecond dvar for FPS-independent Private Match lobby UI pacing.
// Strictly non-archived `set` (never `seta`); wraps safely below INT32_MAX for Lua Game.GetDvarInt.
inline std::string format_lobby_clock_cmd(uint64_t elapsed_ms) {
    const uint64_t wrapped = (elapsed_ms % 2000000000ULL) + 1ULL;
    return "set bw_lobby_clock_ms \"" + std::to_string(wrapped) + "\"\n";
}

// ------------------------------------------------------------------ Custom usermaps

struct LaunchMapResolution {
    std::string map_name;
    bool cleared_stale_custom = false;
};

// When bw_custom_map is non-empty, launch on bw_custom_map instead of ui_mapname
// without ever writing seta ui_mapname. If bw_custom_map_stock was recorded when the
// player picked bw_custom_map and ui_mapname has since changed (player picked a new
// stock map in Game Setup without reopening BOT WARFARE), treat bw_custom_map as stale
// and launch current ui_mapname instead.
inline LaunchMapResolution resolve_launch_map_checked(const std::string& ui_mapname,
                                                      const std::string& bw_custom_map,
                                                      const std::string& bw_custom_map_stock) {
    auto trim = [](const std::string& s) -> std::string {
        size_t a = 0;
        size_t b = s.size();
        while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
        while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        return s.substr(a, b - a);
    };
    const std::string ui = trim(ui_mapname);
    const std::string custom = trim(bw_custom_map);
    const std::string stock_ref = trim(bw_custom_map_stock);
    LaunchMapResolution out;
    if (!custom.empty() && !stock_ref.empty() && ascii_lower(ui) != ascii_lower(stock_ref)) {
        out.map_name = ui;
        out.cleared_stale_custom = true;
        return out;
    }
    out.map_name = custom.empty() ? ui : custom;
    return out;
}

inline std::string resolve_launch_map(const std::string& ui_mapname, const std::string& bw_custom_map) {
    return resolve_launch_map_checked(ui_mapname, bw_custom_map, "").map_name;
}

inline std::string lobby_roll_config_signature(const LobbyRollConfig& cfg) {
    const LaunchMapResolution lmap = resolve_launch_map_checked(
        cfg.ui_mapname, cfg.custom_map, cfg.custom_map_stock);
    const std::string eff_map = ascii_lower(!lmap.map_name.empty() ? lmap.map_name : std::string("mp_dome"));
    const std::string eff_gt = ascii_lower(!cfg.gametype.empty() ? cfg.gametype : std::string("war"));
    std::ostringstream ss;
    const int eff_spread_x100 = (cfg.loadout_rank_mode == -2)
        ? static_cast<int>(std::floor(std::fabs(cfg.loadout_rank_spread) * 100.0 + 0.5))
        : 0;
    ss << cfg.fill << "|" << cfg.fill_mode << "|"
       << normalize_difficulty_tier(cfg.skill) << "|"
       << trim_ascii_lower(cfg.skill_own_team) << "|"
       << cfg.loadout_rank_mode << "|"
       << eff_spread_x100 << "|"
       << cfg.loadout_prestige_mode << "|"
       << eff_gt << "|" << (cfg.random_names ? 1 : 0) << "|"
       << std::clamp(cfg.owner_name_share_pct, 0, 100) << "|"
       << std::clamp(cfg.human_count, 1, kMaxLobbyPlayers) << "|"
       << std::clamp(cfg.unc_cameo_pct, 0, 100) << "|"
       << cfg.femboy_chance_pct << "|"
       << eff_map << "|" << cfg.brain_chemistry << "|"
       << std::clamp(cfg.personality_mode, 0, 2) << "|"
       << trim_ascii_lower(cfg.personality_force) << "|"
       << (cfg.personality_names ? 1 : 0) << "|"
       << std::clamp(cfg.streamer_pct, 0, 100) << "|"
       << std::clamp(cfg.actualbot_pct, 0, 100);
    return ss.str();
}

// Returns true when START GAME must re-roll the lobby roster/seed/chemistry before launching
// (missing seed, map/gametype drift, bot-count mismatch, or any lobby setting changed).
inline bool should_reroll_lobby_on_start(const LobbyRollResult& cur,
                                         const std::string& cur_sig,
                                         const LobbyRollConfig& live_cfg,
                                         const std::string& live_map,
                                         const std::string& live_gt,
                                         int want_bots) {
    if (want_bots <= 0) return false;
    if (cur.lobby_seed == 0u) return true;
    if (static_cast<int>(cur.roster.size()) != want_bots) return true;
    if (!botlobby::ieq(cur.resolved_map, live_map)) return true;
    if (!botlobby::ieq(cur.gametype, live_gt)) return true;
    if (cur_sig.empty() || cur_sig != lobby_roll_config_signature(live_cfg)) return true;
    return false;
}

inline LobbyRollResult roll_lobby_roster_full(const LobbyRollConfig& cfg) {
    LobbyRollResult result;
    const LaunchMapResolution lmap = resolve_launch_map_checked(
        cfg.ui_mapname, cfg.custom_map, cfg.custom_map_stock);
    result.resolved_map = !lmap.map_name.empty() ? lmap.map_name : std::string("mp_dome");
    result.gametype = !cfg.gametype.empty() ? cfg.gametype : std::string("war");

    const uint64_t seed = (cfg.seed != 0) ? cfg.seed : make_session_seed("lobby");
    uint32_t lobby_seed = static_cast<uint32_t>((seed ^ (seed >> 32)) & 0x7FFFFFFFu);
    if (lobby_seed == 0u) lobby_seed = 0x51A6E501u;
    result.lobby_seed = lobby_seed;
    result.rank_mode = cfg.loadout_rank_mode;

    std::mt19937_64 rng(seed);
    const int count = compute_lobby_bot_count(cfg.fill, cfg.fill_mode, cfg.human_count);

    botlobby::LobbyCastConfig cast_cfg;
    cast_cfg.lobby_seed = lobby_seed;
    cast_cfg.chem_override = cfg.brain_chemistry;
    cast_cfg.prev_auto_chem = cfg.prev_auto_chem;
    cast_cfg.mapname = result.resolved_map;
    cast_cfg.gametype = result.gametype;
    cast_cfg.personality_mode = std::clamp(cfg.personality_mode, 0, 2);
    cast_cfg.personality_force = cfg.personality_force.empty() ? std::string("rusher") : cfg.personality_force;
    cast_cfg.personality_names = cfg.personality_names;
    cast_cfg.streamer_pct = std::clamp(cfg.streamer_pct, 0, 100);
    cast_cfg.actualbot_pct = std::clamp(cfg.actualbot_pct, 0, 100);
    cast_cfg.femboy_pct = cfg.femboy_chance_pct;
    cast_cfg.unc_lobby = botlobby::ieq(normalize_difficulty_tier(cfg.skill), "unc");

    if (count <= 0) {
        const botlobby::LobbyCastResult cast = botlobby::roll_lobby_cast(cast_cfg, {});
        result.chem_id = static_cast<int>(cast.chem_id);
        result.chem_is_auto = cast.chem_is_auto;
        result.chem_label = botlobby::lobby_chem_label(result.chem_id);
        result.sig = cast.sig;
        return result;
    }

    // Resolve enemy vs own-team tier slots FIRST so we know how many non-Unc slots exist.
    // Unc bots exclude "femboy" in _bot_personality.gsc::bot_is_unc_excluded, so a femboy
    // name must NEVER be paired with an Unc tier and an all-Unc lobby gets 0 femboy names.
    const std::string enemy_tier = normalize_difficulty_tier(cfg.skill);
    const std::string own_raw = trim_ascii_lower(cfg.skill_own_team);
    const bool own_active = is_team_based_gametype(result.gametype) && !own_raw.empty() && own_raw != "same";
    const std::string own_tier = own_active ? normalize_difficulty_tier(own_raw) : enemy_tier;

    const int humans = std::clamp(cfg.human_count, 1, kMaxLobbyPlayers);
    const int friendly_slots = own_active ? std::clamp((count + humans) / 2 - humans, 0, count) : 0;

    std::vector<std::string> slot_spec;
    slot_spec.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        slot_spec.push_back((i < friendly_slots) ? own_tier : enemy_tier);
    }
    if (own_active && friendly_slots > 0 && friendly_slots < count) {
        std::shuffle(slot_spec.begin(), slot_spec.end(), rng);
    }

    int unc_cameos = 0;
    const int unc_pct = std::clamp(cfg.unc_cameo_pct, 0, 100);
    const bool unc_allowed = (unc_pct > 0) && (static_cast<int>(rng() % 100ULL) < unc_pct);
    std::vector<std::string> tiers;
    tiers.reserve(static_cast<size_t>(count));
    int non_unc_count = 0;
    for (int i = 0; i < count; ++i) {
        std::string tier = slot_spec[static_cast<size_t>(i)];
        if (tier == "mixed") {
            tier = roll_mixed_tier(rng, unc_cameos, unc_allowed);
        }
        if (tier != "unc") ++non_unc_count;
        tiers.push_back(std::move(tier));
    }

    // Build candidate name pool using effective femboy policy (suppressed in all-Unc lobbies).
    // Deduplicate by stripped base_name (case-insensitive) so "[DE] markus89" and "markus89"
    // never collide in-match after real CoD clan tag extraction.
    const int femboy_fam = find_lean_family_idx("femboy");
    const int effective_fem_pct = (non_unc_count > 0) ? cfg.femboy_chance_pct : 0;
    std::vector<std::string> pool;
    std::set<std::string> pool_seen;
    auto push_unique = [&](const std::string& nm) {
        if (!is_valid_bot_name(nm)) return;
        const std::string key = dedup_name_key(nm, /*t4_mode=*/false);
        if (pool_seen.insert(key).second) pool.push_back(nm);
    };

    if (cfg.random_names) {
        const GeneratedRoster gen = generate_session_roster(
            kDefaultRosterSize, cfg.owner_names, cfg.owner_name_share_pct,
            seed ^ 0xA5A55A5A12345678ULL, effective_fem_pct,
            static_cast<size_t>(std::max(0, non_unc_count)));
        for (const auto& nm : gen.names) push_unique(nm);
    } else {
        const int fpct = (effective_fem_pct < 0) ? 10 : std::clamp(effective_fem_pct, 0, 100);
        const bool allow_femboy = (femboy_fam >= 0) && (non_unc_count > 0) && (fpct > 0) &&
                                  (static_cast<int>(rng() % 100ULL) < fpct);
        std::vector<std::string> shuffled_owner = cfg.owner_names;
        std::shuffle(shuffled_owner.begin(), shuffled_owner.end(), rng);
        std::vector<std::string> non_fem_owner;
        std::vector<std::string> fem_owner;
        for (const auto& nm : shuffled_owner) {
            if (!is_valid_bot_name(nm)) continue;
            if (femboy_fam >= 0 && classify_name_family(nm) == femboy_fam) {
                fem_owner.push_back(nm);
            } else {
                non_fem_owner.push_back(nm);
            }
        }
        for (const auto& nm : non_fem_owner) push_unique(nm);
        bool femboy_in_pool = false;
        if (allow_femboy && !fem_owner.empty()) {
            const std::string& picked_fem = fem_owner.front();
            const std::string key = dedup_name_key(picked_fem, /*t4_mode=*/false);
            if (pool_seen.insert(key).second) {
                const size_t win = std::min<size_t>(
                    12, std::min<size_t>(pool.size() + 1, static_cast<size_t>(non_unc_count)));
                const size_t ins = (win > 0) ? static_cast<size_t>(rng() % win) : 0;
                pool.insert(pool.begin() + static_cast<std::ptrdiff_t>(ins), picked_fem);
                femboy_in_pool = true;
            }
        }
        if (pool.size() < static_cast<size_t>(count) && cfg.femboy_chance_pct != 0) {
            for (const auto& nm : fem_owner) {
                if (pool.size() >= static_cast<size_t>(count)) break;
                push_unique(nm);
            }
        }
        if (pool.size() < static_cast<size_t>(count)) {
            const int fill_fem_pct = (allow_femboy && !femboy_in_pool) ? 100 : 0;
            const GeneratedRoster gen = generate_session_roster(
                kDefaultRosterSize, {}, 0, seed ^ 0x5A5AA5A587654321ULL, fill_fem_pct,
                static_cast<size_t>(std::max(0, non_unc_count)));
            for (const auto& nm : gen.names) {
                if (pool.size() >= static_cast<size_t>(count)) break;
                if (femboy_fam >= 0 && classify_name_family(nm) == femboy_fam &&
                    (!allow_femboy || femboy_in_pool)) {
                    continue;
                }
                if (femboy_fam >= 0 && classify_name_family(nm) == femboy_fam) {
                    femboy_in_pool = true;
                }
                push_unique(nm);
            }
        }
    }

    std::set<std::string> used_names;
    auto take_name = [&](bool need_unc_roster) -> std::string {
        for (const auto& nm : pool) {
            const std::string key = dedup_name_key(nm, /*t4_mode=*/false);
            if (used_names.find(key) != used_names.end()) continue;
            if (need_unc_roster && !is_unc_allowed_name(nm)) continue;
            used_names.insert(key);
            return nm;
        }
        if (need_unc_roster && cfg.random_names) {
            for (int attempt = 0; attempt < 32; ++attempt) {
                const std::string nm = namegen_detail::make_neutral_candidate(rng);
                if (!nm.empty() && used_names.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) return nm;
            }
        }
        if (need_unc_roster && !cfg.random_names) {
            for (const auto& nm : pool) {
                if (femboy_fam >= 0 && classify_name_family(nm) == femboy_fam) continue;
                if (used_names.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) return nm;
            }
        }
        for (const auto& nm : pool) {
            if (need_unc_roster && cfg.random_names && !is_unc_allowed_name(nm)) continue;
            if (used_names.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) return nm;
        }
        return "Bot_" + std::to_string(used_names.size() + 1);
    };

    // Assign non-Unc slots BEFORE Unc slots so a rolled femboy name always lands on a non-Unc bot
    // while every Unc slot still strictly pulls from is_unc_allowed_name().
    std::vector<std::string> chosen_raw_names(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        if (tiers[static_cast<size_t>(i)] != "unc") {
            chosen_raw_names[static_cast<size_t>(i)] = take_name(false);
        }
    }
    for (int i = 0; i < count; ++i) {
        if (tiers[static_cast<size_t>(i)] == "unc") {
            chosen_raw_names[static_cast<size_t>(i)] = take_name(true);
        }
    }

    // Roll chemistry, Spotlight signature, and per-bot archetypes on pre-strip raw names.
    std::vector<botlobby::CastBotInput> cast_in;
    cast_in.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        cast_in.push_back({chosen_raw_names[static_cast<size_t>(i)], tiers[static_cast<size_t>(i)]});
    }
    const botlobby::LobbyCastResult cast = botlobby::roll_lobby_cast(cast_cfg, cast_in);
    result.chem_id = static_cast<int>(cast.chem_id);
    result.chem_is_auto = cast.chem_is_auto;
    result.chem_label = botlobby::lobby_chem_label(result.chem_id);
    result.sig = cast.sig;

    result.roster.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const std::string& tier = tiers[static_cast<size_t>(i)];
        const std::string& raw_nm = chosen_raw_names[static_cast<size_t>(i)];
        const SplitBotName sp = split_cod_clantag(raw_nm);

        LobbyBotEntry entry;
        entry.name = sp.base_name;
        entry.raw_name = raw_nm;
        entry.clantag = sp.clantag;
        entry.tier = tier;

        const int pmode = cfg.loadout_prestige_mode;
        auto pick_non_bracket_prestige = [&]() -> int {
            if (pmode == -1) return std::clamp(cfg.human_prestige, 0, kMaxIw5Prestige);
            if (pmode == -2) return static_cast<int>(rng() % static_cast<uint64_t>(kMaxIw5Prestige + 1));
            return std::clamp(pmode, 0, kMaxIw5Prestige);
        };

        if (cfg.loadout_rank_mode == -3) {
            const RankBracket br = difficulty_bracket_for_tier(tier);
            const int rspan = std::max(0, br.rank_max - br.rank_min);
            entry.rank = br.rank_min + (rspan > 0 ? static_cast<int>(rng() % static_cast<uint64_t>(rspan + 1)) : 0);
            if (pmode == -2) {
                const int pspan = std::max(0, br.prestige_max - br.prestige_min);
                entry.prestige = br.prestige_min +
                                 (pspan > 0 ? static_cast<int>(rng() % static_cast<uint64_t>(pspan + 1)) : 0);
            } else {
                entry.prestige = pick_non_bracket_prestige();
            }
        } else {
            const double noise = roll_identity_noise(rng);
            const double spread = std::fabs(cfg.loadout_rank_spread);
            double val = 45.0 + noise * 20.0;
            if (cfg.loadout_rank_mode == -2) {
                val = static_cast<double>(kMaxIw5Rank) - std::fabs(noise) * spread;
            } else if (cfg.loadout_rank_mode == -1) {
                val = static_cast<double>(std::clamp(cfg.human_rank, 0, kMaxIw5Rank)) + noise * 10.0;
            } else if (cfg.loadout_rank_mode > 0) {
                val = static_cast<double>(cfg.loadout_rank_mode) + noise * 5.0;
            }
            entry.rank = std::clamp(static_cast<int>(std::floor(val + 0.5)), 0, kMaxIw5Rank);
            entry.prestige = pick_non_bracket_prestige();
        }

        const bool allow_prestige_cards = (entry.prestige > 0);
        entry.title_row = roll_card_title_row(rng, allow_prestige_cards);
        entry.icon_row = roll_card_icon_row(rng, allow_prestige_cards);
        if (static_cast<size_t>(i) < cast.arch_keys.size()) {
            entry.archetype = cast.arch_keys[static_cast<size_t>(i)];
            entry.archetype_title = cast.arch_titles[static_cast<size_t>(i)];
        }
        result.roster.push_back(std::move(entry));
    }
    return result;
}

// IW5 dedicated servers load usermaps via "+map <mapname>", NOT "+set fs_game usermaps/...".
// If the client's fs_game holds a usermaps/ path, normalize it to "" (base game); preserve
// real "mods/<slug>" folders and pass invalid/traversal strings through verbatim so
// is_safe_fs_game() refuses fail-closed.
inline std::string normalize_launch_fs_game(const std::string& raw_fs_game) {
    size_t a = 0;
    size_t b = raw_fs_game.size();
    while (a < b && std::isspace(static_cast<unsigned char>(raw_fs_game[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(raw_fs_game[b - 1]))) --b;
    const std::string trimmed = raw_fs_game.substr(a, b - a);
    const std::string low = ascii_lower(trimmed);
    if (low.rfind("usermaps/", 0) == 0 || low.rfind("usermaps\\", 0) == 0) {
        return {};
    }
    return trimmed;
}

inline constexpr size_t kMaxUsermapsSlots = 162;  // 6 full 27-slot pages in Next Match
inline constexpr size_t kMaxUsermapsCsvChars = 900;  // keep single-line `set bw_usermaps` under IW5 1024-byte MAX_STRING_CHARS

// Split a multi-line Cbuf command string into line-aligned chunks <= max_bytes so
// large publishes (e.g. 90-162 custom maps) never overflow IW5's Cbuf_AddText ring buffer.
inline std::vector<std::string> split_cbuf_cmd_chunks(const std::string& cmd, size_t max_bytes = 2048) {
    std::vector<std::string> chunks;
    if (cmd.empty()) return chunks;
    if (max_bytes < 128) max_bytes = 128;
    std::string cur;
    size_t pos = 0;
    while (pos < cmd.size()) {
        const size_t nl = cmd.find('\n', pos);
        const size_t end = (nl == std::string::npos) ? cmd.size() : (nl + 1);
        const std::string line = cmd.substr(pos, end - pos);
        if (!cur.empty() && cur.size() + line.size() > max_bytes) {
            chunks.push_back(std::move(cur));
            cur.clear();
        }
        cur += line;
        pos = end;
    }
    if (!cur.empty()) chunks.push_back(std::move(cur));
    return chunks;
}

// Non-archived client-only dvar command publishing installed usermaps/mp_* names:
// keeps CSV bw_usermaps (safely capped <= 900 chars) for diagnostics/back-compat, plus pre-split
// bw_usermap_1..N and bw_usermap_label_1..N (falling back to raw map ID on label collision) for
// stdlib-free Lua, with sentinel + stale slot clears through max(N+1, prev_count).
inline std::string format_usermaps_dvar_cmd(const std::vector<std::string>& maps, size_t prev_count = 0) {
    std::vector<std::string> clean_maps;
    clean_maps.reserve(std::min(maps.size(), kMaxUsermapsSlots));
    for (const auto& m : maps) {
        if (clean_maps.size() >= kMaxUsermapsSlots) break;
        if (is_safe_map_name(m)) clean_maps.push_back(m);
    }

    std::vector<std::string> labels;
    labels.reserve(clean_maps.size());
    std::map<std::string, int> label_counts;
    for (const auto& m : clean_maps) {
        const std::string lbl = format_custom_map_label(m);
        labels.push_back(lbl);
        ++label_counts[ascii_lower(lbl)];
    }

    std::string csv_diag = sanitize_cfg_value(join_usermaps_csv(clean_maps));
    if (csv_diag.size() > kMaxUsermapsCsvChars) {
        const size_t cut = csv_diag.rfind(',', kMaxUsermapsCsvChars);
        csv_diag = (cut != std::string::npos) ? csv_diag.substr(0, cut) : csv_diag.substr(0, kMaxUsermapsCsvChars);
    }

    std::ostringstream ss;
    ss << "set bw_usermaps \"" << csv_diag << "\"\n";
    for (size_t i = 0; i < clean_maps.size(); ++i) {
        const size_t slot = i + 1;
        const std::string& lbl = (label_counts[ascii_lower(labels[i])] > 1) ? clean_maps[i] : labels[i];
        ss << "set bw_usermap_" << slot << " \"" << sanitize_cfg_value(clean_maps[i]) << "\"\n";
        ss << "set bw_usermap_label_" << slot << " \"" << sanitize_cfg_value(lbl) << "\"\n";
    }
    const size_t clear_end = std::max(clean_maps.size() + 1, std::min(prev_count, kMaxUsermapsSlots));
    for (size_t slot = clean_maps.size() + 1; slot <= clear_end; ++slot) {
        ss << "set bw_usermap_" << slot << " \"\"\n";
        ss << "set bw_usermap_label_" << slot << " \"\"\n";
    }
    return ss.str();
}

// Extract ordered lowercased built-in map IDs from a nextmatch.json dvar table (bots_nm_n + bots_nm_m0..N-1).
inline std::vector<std::string> extract_nextmatch_map_ids(const std::map<std::string, std::string>& table) {
    std::vector<std::string> out;
    const auto nit = table.find("bots_nm_n");
    if (nit == table.end()) return out;
    int n = 0;
    try {
        n = std::max(0, std::stoi(nit->second));
    } catch (...) {
        return out;
    }
    std::set<std::string> seen;
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const auto mit = table.find("bots_nm_m" + std::to_string(i));
        if (mit == table.end()) continue;
        const std::string id = ascii_lower(mit->second.substr(0, mit->second.find(' ')));
        if (is_safe_map_name(id) && seen.insert(id).second) {
            out.push_back(id);
        }
    }
    return out;
}

// Non-archived client-only dvar command telling bots_nextmatch.lua which built-in maps lack .ff files on disk.
// Exact parity with bwded_host_core.hpp session_page_dvars():
//   - Activates filtering (bw_stock_map_filter="1") ONLY when >=1 built-in map is found in installed_ffs;
//     marks only missing built-in maps via bw_nm_miss_<id>="1" (0 extra dvars when all DLCs are installed!).
//   - Safe fallback: if stock_map_ids or installed_ffs is empty or matches 0 built-in maps, emits
//     bw_stock_map_filter="0" so unusual installs never end up with 0 maps.
//   - Clears any previously-missing map that is now installed (or on fallback) with "0".
inline std::string format_stock_maps_filter_dvar_cmd(const std::vector<std::string>& stock_map_ids,
                                                     const std::set<std::string>& installed_ffs,
                                                     const std::set<std::string>& prev_missing = {},
                                                     bool* filter_active_out = nullptr,
                                                     std::set<std::string>* new_missing_out = nullptr) {
    std::vector<std::string> clean_stock;
    std::set<std::string> seen;
    clean_stock.reserve(stock_map_ids.size());
    for (const auto& raw : stock_map_ids) {
        const std::string id = ascii_lower(raw);
        if (is_safe_map_name(id) && seen.insert(id).second) {
            clean_stock.push_back(id);
        }
    }

    size_t kept_count = 0;
    std::set<std::string> missing;
    if (!clean_stock.empty() && !installed_ffs.empty()) {
        for (const auto& id : clean_stock) {
            if (installed_ffs.count(id) > 0) {
                ++kept_count;
            } else {
                missing.insert(id);
            }
        }
    }

    const bool active = (kept_count > 0);
    if (!active) {
        missing.clear();
    }

    std::ostringstream ss;
    ss << "set bw_stock_map_filter \"" << (active ? "1" : "0") << "\"\n";
    for (const auto& id : missing) {
        ss << "set bw_nm_miss_" << id << " \"1\"\n";
    }
    for (const auto& old_id : prev_missing) {
        if (is_safe_map_name(old_id) && missing.count(old_id) == 0) {
            ss << "set bw_nm_miss_" << old_id << " \"0\"\n";
        }
    }
    if (filter_active_out) *filter_active_out = active;
    if (new_missing_out) *new_missing_out = std::move(missing);
    return ss.str();
}

// ------------------------------------------------------------------ Auto-Updater bridge (LAN-only, zero networking)

inline constexpr int64_t kUpdaterCheckCooldownSeconds = 6 * 3600;
inline constexpr size_t kMaxUpdateNoteLines = 12;
inline constexpr size_t kUpdateNoteWrapWidth = 108;
inline constexpr size_t kChangelogWrapWidth = 112;
inline constexpr size_t kMaxChangelogLines = 2000;
inline constexpr size_t kChangelogRowsPerPage = 14;
inline constexpr size_t kMaxUpdateHighlightItems = 12;
inline constexpr size_t kMaxUpdateChangelogItems = 32;

struct UpdateStatusSnapshot {
    bool available = false;
    bool checked = false;
    std::string update_kind;
    std::string version_key;
    std::string label;
    std::string size_label;
    std::string download_url;
    std::string summary;
    std::vector<std::string> highlights;
    std::vector<std::string> changelog;
};

// Normalize common UTF-8 punctuation to ASCII, strip inline Markdown (**bold**, `code`, [lbl](url)),
// and remove unsafe CFG chars (quotes, semicolons, control chars) for safe in-game dvar display.
inline std::string strip_markdown_inline(const std::string& raw) {
    // 1. Replace common UTF-8 punctuation sequences with clean ASCII
    std::string ascii;
    ascii.reserve(raw.size());
    for (size_t i = 0; i < raw.size();) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c == 0xE2 && i + 2 < raw.size()) {
            const unsigned char c1 = static_cast<unsigned char>(raw[i + 1]);
            const unsigned char c2 = static_cast<unsigned char>(raw[i + 2]);
            if (c1 == 0x80 && (c2 == 0x93 || c2 == 0x94)) {  // en-dash / em-dash
                ascii.push_back('-');
                i += 3;
                continue;
            }
            if (c1 == 0x80 && (c2 == 0x98 || c2 == 0x99)) {  // curly single quotes
                ascii.push_back('\'');
                i += 3;
                continue;
            }
            if (c1 == 0x80 && (c2 == 0x9C || c2 == 0x9D)) {  // curly double quotes (stripped)
                i += 3;
                continue;
            }
            if (c1 == 0x86 && c2 == 0x92) {  // right arrow
                ascii += "->";
                i += 3;
                continue;
            }
            if (c1 == 0x80 && c2 == 0xA6) {  // ellipsis
                ascii += "...";
                i += 3;
                continue;
            }
        }
        if (c == 0xC2 && i + 1 < raw.size()) {
            const unsigned char c1 = static_cast<unsigned char>(raw[i + 1]);
            if (c1 == 0xB1) {  // plus-minus
                ascii += "+/-";
                i += 2;
                continue;
            }
            if (c1 == 0xA0) {  // NBSP
                ascii.push_back(' ');
                i += 2;
                continue;
            }
        }
        if (c >= 0x80) {
            ++i;  // skip non-ASCII bytes so IW5 bitmap fonts never show garbled glyphs
            continue;
        }
        ascii.push_back(static_cast<char>(c));
        ++i;
    }

    // 2. Collapse Markdown links [label](url) -> label
    std::string unlinked;
    unlinked.reserve(ascii.size());
    for (size_t i = 0; i < ascii.size();) {
        if (ascii[i] == '[') {
            const size_t close_b = ascii.find(']', i + 1);
            if (close_b != std::string::npos && close_b + 1 < ascii.size() && ascii[close_b + 1] == '(') {
                const size_t close_p = ascii.find(')', close_b + 2);
                if (close_p != std::string::npos) {
                    unlinked.append(ascii, i + 1, close_b - i - 1);
                    i = close_p + 1;
                    continue;
                }
            }
        }
        unlinked.push_back(ascii[i]);
        ++i;
    }

    // 3. Strip **, __, `, ", ;, and control chars; collapse whitespace
    std::string out;
    out.reserve(unlinked.size());
    bool last_space = false;
    for (size_t i = 0; i < unlinked.size();) {
        const char ch = unlinked[i];
        if ((ch == '*' && i + 1 < unlinked.size() && unlinked[i + 1] == '*') ||
            (ch == '_' && i + 1 < unlinked.size() && unlinked[i + 1] == '_')) {
            i += 2;
            continue;
        }
        if (ch == '`') {
            ++i;
            continue;
        }
        if (ch == '*' && (i == 0 || unlinked[i - 1] == ' ' || unlinked[i - 1] == '(' ||
                          i + 1 == unlinked.size() || unlinked[i + 1] == ' ' ||
                          unlinked[i + 1] == ',' || unlinked[i + 1] == '.' || unlinked[i + 1] == ')')) {
            ++i;
            continue;
        }
        const unsigned char u = static_cast<unsigned char>(ch);
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!out.empty() && !last_space) {
                out.push_back(' ');
                last_space = true;
            }
            ++i;
            continue;
        }
        if (u < 0x20 || u == 0x7F || ch == '"' || ch == ';') {
            ++i;
            continue;
        }
        out.push_back(ch);
        last_space = false;
        ++i;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

inline void append_wrapped_lines(const std::string& raw_text, size_t max_chars,
                                 const std::string& first_prefix, const std::string& cont_prefix,
                                 std::vector<std::string>* out, size_t max_total_lines) {
    if (!out || out->size() >= max_total_lines) return;
    const std::string text = strip_markdown_inline(raw_text);
    if (text.empty()) return;

    size_t pos = 0;
    bool first = true;
    while (pos < text.size() && out->size() < max_total_lines) {
        while (pos < text.size() && text[pos] == ' ') ++pos;
        if (pos >= text.size()) break;
        const std::string& pfx = first ? first_prefix : cont_prefix;
        // Visible width ignores 2-char CoD color codes like ^2 / ^3 in prefix
        size_t pfx_vis = 0;
        for (size_t k = 0; k < pfx.size(); ++k) {
            if (pfx[k] == '^' && k + 1 < pfx.size() && std::isdigit(static_cast<unsigned char>(pfx[k + 1]))) {
                ++k;
                continue;
            }
            ++pfx_vis;
        }
        const size_t avail = (max_chars > pfx_vis + 8) ? (max_chars - pfx_vis) : 8;
        const size_t rem = text.size() - pos;
        size_t take = rem;
        if (rem > avail) {
            size_t br = text.rfind(' ', pos + avail);
            if (br != std::string::npos && br > pos) {
                take = br - pos;
            } else {
                take = avail;
            }
        }
        std::string chunk = text.substr(pos, take);
        while (!chunk.empty() && chunk.back() == ' ') chunk.pop_back();
        if (!chunk.empty()) {
            out->push_back(pfx + chunk);
        }
        pos += take;
        first = false;
    }
}

inline bool parse_update_status_json(const std::string& text, UpdateStatusSnapshot* out) {
    JsonVal j;
    if (!json_parse(text, &j) || j.type != JsonVal::kObj) return false;
    UpdateStatusSnapshot s;
    s.available = j.bool_or("available", false);
    std::string checked_utc = sanitize_cfg_value(j.str_or("checked_utc", ""));
    if (checked_utc.empty()) {
        checked_utc = sanitize_cfg_value(j.str_or("checked_at", ""));
    }
    s.checked = s.available || !checked_utc.empty();
    s.update_kind = trim_ascii_lower(sanitize_cfg_value(j.str_or("update_kind", "")));
    s.version_key = sanitize_cfg_value(j.str_or("version_key", ""));
    s.label = sanitize_cfg_value(j.str_or("label", ""));
    s.size_label = sanitize_cfg_value(j.str_or("size_label", ""));
    if (s.size_label.empty()) {
        const std::string mb = sanitize_cfg_value(j.str_or("download_mb", ""));
        if (!mb.empty() && mb != "0") s.size_label = mb + " MB";
    }
    s.download_url = sanitize_cfg_value(j.str_or("download_url", ""));
    s.summary = sanitize_cfg_value(j.str_or("summary", ""));
    if (auto hit = j.obj.find("highlights"); hit != j.obj.end() && hit->second.type == JsonVal::kArr) {
        for (const auto& item : hit->second.arr) {
            if (item.type != JsonVal::kStr) continue;
            const std::string clean = strip_markdown_inline(item.s);
            if (!clean.empty()) {
                s.highlights.push_back(clean);
                if (s.highlights.size() >= kMaxUpdateHighlightItems) break;
            }
        }
    }
    if (auto cit = j.obj.find("changelog"); cit != j.obj.end() && cit->second.type == JsonVal::kArr) {
        for (const auto& item : cit->second.arr) {
            if (item.type != JsonVal::kStr) continue;
            const std::string clean = strip_markdown_inline(item.s);
            if (!clean.empty()) {
                s.changelog.push_back(clean);
                if (s.changelog.size() >= kMaxUpdateChangelogItems) break;
            }
        }
    }
    *out = std::move(s);
    return true;
}

inline std::string ensure_color_prefixed(const std::string& line) {
    if (line.empty()) return "^7";
    if (line.size() >= 2 && line[0] == '^' && std::isdigit(static_cast<unsigned char>(line[1]))) {
        return line;
    }
    return "^7" + line;
}

inline std::string extract_core_ver_tag_for_changelog(const UpdateStatusSnapshot& s) {
    if (!s.version_key.empty()) {
        const size_t colon = s.version_key.find(':');
        std::string core = (colon == std::string::npos) ? s.version_key : s.version_key.substr(0, colon);
        if (!core.empty() && core != "0.0.0") {
            if (core[0] != 'v' && core[0] != 'V') core = "v" + core;
            return core;
        }
    }
    if (!s.label.empty()) {
        const size_t sp = s.label.find(' ');
        std::string tok = (sp == std::string::npos) ? s.label : s.label.substr(0, sp);
        if (tok.size() >= 2 && (tok[0] == 'v' || tok[0] == 'V') && std::isdigit(static_cast<unsigned char>(tok[1]))) {
            return tok;
        }
    }
    return {};
}

inline std::string format_update_lobby_btn(const UpdateStatusSnapshot& s) {
    if (!s.available) return "";
    const bool is_map_only = (s.update_kind == "map_data") ||
                             (trim_ascii_lower(s.label).rfind("map data ", 0) == 0);
    if (is_map_only) return "^3MAP DATA UPDATE";
    const std::string tag = extract_core_ver_tag_for_changelog(s);
    if (!tag.empty()) {
        const std::string cand = "^3UPDATE AVAILABLE (" + tag + ")";
        if (cand.size() <= 29) return cand;
        const std::string compact = "^3UPDATE: " + tag;
        if (compact.size() <= 29) return compact;
    }
    return "^3UPDATE AVAILABLE";
}

inline std::vector<std::string> build_update_note_lines(const UpdateStatusSnapshot& s,
                                                        size_t max_lines = kMaxUpdateNoteLines,
                                                        size_t wrap_width = kUpdateNoteWrapWidth) {
    std::vector<std::string> lines;
    const std::vector<std::string>& src = !s.highlights.empty() ? s.highlights : s.changelog;
    if (!src.empty()) {
        for (const auto& item : src) {
            append_wrapped_lines(item, wrap_width, "- ", "  ", &lines, max_lines);
            if (lines.size() >= max_lines) break;
        }
    } else if (!s.summary.empty()) {
        append_wrapped_lines(s.summary, wrap_width, "- ", "  ", &lines, max_lines);
    }
    for (auto& l : lines) {
        l = ensure_color_prefixed(l);
    }
    return lines;
}

inline std::string format_update_status_dvar_cmds(const UpdateStatusSnapshot& s,
                                                  size_t prev_note_count = kMaxUpdateNoteLines) {
    std::ostringstream ss;
    ss << "set bw_update_available \"" << (s.available ? "1" : "0") << "\"\n";
    ss << "set bw_update_checked \"" << (s.checked ? "1" : "0") << "\"\n";
    ss << "set bw_update_key \"" << sanitize_cfg_value(s.version_key) << "\"\n";
    ss << "set bw_update_label \"" << sanitize_cfg_value(s.label) << "\"\n";
    ss << "set bw_update_lobby_btn \"" << sanitize_cfg_value(format_update_lobby_btn(s)) << "\"\n";
    ss << "set bw_update_size \"" << sanitize_cfg_value(s.size_label) << "\"\n";
    ss << "set bw_update_url \"" << sanitize_cfg_value(s.download_url) << "\"\n";
    ss << "set bw_update_summary \"" << sanitize_cfg_value(s.summary) << "\"\n";

    const std::vector<std::string> notes = build_update_note_lines(s, kMaxUpdateNoteLines, kUpdateNoteWrapWidth);
    ss << "set bw_update_note_count \"" << notes.size() << "\"\n";
    // Always write at least one trailing "" sentinel slot (up to kMaxUpdateNoteLines) so pure
    // Lua loops can terminate on "" without tonumber().
    const size_t min_with_sentinel = std::min(notes.size() + 1, kMaxUpdateNoteLines);
    const size_t total_slots = std::max(min_with_sentinel, std::min(prev_note_count, kMaxUpdateNoteLines));
    for (size_t i = 0; i < total_slots; ++i) {
        const std::string val = (i < notes.size()) ? sanitize_cfg_value(notes[i]) : "";
        ss << "set bw_update_note_" << (i + 1) << " \"" << val << "\"\n";
    }
    return ss.str();
}

inline std::vector<std::string> parse_changelog_markdown(const std::string& md_text,
                                                         size_t max_lines = kMaxChangelogLines,
                                                         size_t wrap_width = kChangelogWrapWidth,
                                                         bool* truncated_out = nullptr) {
    if (truncated_out) *truncated_out = false;
    std::vector<std::string> out;
    if (md_text.empty() || max_lines == 0) return out;

    const size_t probe_limit = max_lines + 1;
    size_t pos = 0;
    bool seen_section = false;
    while (pos < md_text.size() && out.size() < probe_limit) {
        size_t nl = md_text.find('\n', pos);
        if (nl == std::string::npos) nl = md_text.size();
        std::string line = md_text.substr(pos, nl - pos);
        pos = (nl < md_text.size()) ? (nl + 1) : md_text.size();
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        size_t indent = 0;
        while (indent < line.size() && (line[indent] == ' ' || line[indent] == '\t')) ++indent;
        const std::string trimmed = line.substr(indent);
        if (trimmed.empty() || trimmed == "---" || trimmed == "***") continue;

        if (trimmed.rfind("# ", 0) == 0) {
            // Skip top-level document title ("# Changelog: ...")
            continue;
        }
        if (trimmed.rfind("## ", 0) == 0) {
            seen_section = true;
            if (!out.empty() && out.size() + 1 < probe_limit) {
                out.push_back("^7");
            }
            append_wrapped_lines(trimmed.substr(3), wrap_width, "^3", "^3", &out, probe_limit);
            continue;
        }
        if (trimmed.rfind("### ", 0) == 0) {
            seen_section = true;
            append_wrapped_lines(trimmed.substr(4), wrap_width, "^3", "^3", &out, probe_limit);
            continue;
        }
        if (!seen_section) {
            // Skip preamble text above the first ## version heading
            continue;
        }
        if (trimmed.rfind("- ", 0) == 0 || trimmed.rfind("* ", 0) == 0) {
            const std::string body = trimmed.substr(2);
            if (indent >= 2) {
                append_wrapped_lines(body, wrap_width, "^7  - ", "^7    ", &out, probe_limit);
            } else {
                append_wrapped_lines(body, wrap_width, "^7- ", "^7  ", &out, probe_limit);
            }
        } else {
            append_wrapped_lines(trimmed, wrap_width, "^7  ", "^7  ", &out, probe_limit);
        }
    }
    if (out.size() > max_lines) {
        if (truncated_out) *truncated_out = true;
        out.resize(max_lines);
    }
    return out;
}

// Build full in-game changelog lines for the paged changelog viewer:
// If update_status.json has an available incoming update with notes whose version tag is NOT
// already the top heading of installed CHANGELOG.md, prepend "^2NEW UPDATE: <label>" + all
// incoming wrapped bullets right on Page 1 ahead of the installed CHANGELOG.md history.
// If the combined changelog ever exceeds max_lines, the final row explicitly notes that
// older versions are available on GitHub Releases (never silent truncation).
inline std::vector<std::string> build_full_changelog_lines(const std::string& md_text,
                                                           const UpdateStatusSnapshot* incoming,
                                                           size_t max_lines = kMaxChangelogLines,
                                                           size_t wrap_width = kChangelogWrapWidth) {
    if (max_lines == 0) return {};
    bool md_truncated = false;
    const std::vector<std::string> md_lines =
        parse_changelog_markdown(md_text, max_lines, wrap_width, &md_truncated);
    std::vector<std::string> out;
    const size_t probe_limit = max_lines + 1;

    if (incoming && incoming->available &&
        (!incoming->changelog.empty() || !incoming->highlights.empty() || !incoming->summary.empty())) {
        const bool is_map_only = (incoming->update_kind == "map_data") ||
                                 (trim_ascii_lower(incoming->label).rfind("map data ", 0) == 0);
        const std::string tag = is_map_only ? incoming->label : extract_core_ver_tag_for_changelog(*incoming);
        bool already_at_top = false;
        if (!tag.empty() && !md_lines.empty()) {
            const std::string top_l = trim_ascii_lower(md_lines[0]);
            const std::string tag_l = trim_ascii_lower(tag);
            const size_t pos = top_l.find(tag_l);
            if (pos != std::string::npos) {
                const size_t after = pos + tag_l.size();
                if (after >= top_l.size() || !std::isdigit(static_cast<unsigned char>(top_l[after]))) {
                    already_at_top = true;
                }
            }
        }

        if (!already_at_top) {
            const std::string hdr_lbl = !incoming->label.empty() ? incoming->label : tag;
            append_wrapped_lines(
                hdr_lbl.empty() ? "NEW UPDATE" : ("NEW UPDATE: " + hdr_lbl),
                wrap_width, "^2", "^2", &out, probe_limit);
            const std::vector<std::string>& cl_src =
                !incoming->changelog.empty() ? incoming->changelog : incoming->highlights;
            if (!cl_src.empty()) {
                for (const auto& item : cl_src) {
                    append_wrapped_lines(item, wrap_width, "^7- ", "^7  ", &out, probe_limit);
                    if (out.size() >= probe_limit) break;
                }
            } else if (!incoming->summary.empty()) {
                append_wrapped_lines(incoming->summary, wrap_width, "^7- ", "^7  ", &out, probe_limit);
            }
            if (!md_lines.empty() && out.size() + 1 < probe_limit) {
                out.push_back("^7");
            }
        }
    }

    for (const auto& l : md_lines) {
        if (out.size() >= probe_limit) break;
        out.push_back(ensure_color_prefixed(l));
    }
    const bool truncated = md_truncated || (out.size() > max_lines);
    if (truncated) {
        if (out.size() > max_lines) out.resize(max_lines);
        const std::string footer = "^3... older versions available on GitHub Releases";
        if (out.size() < max_lines) {
            out.push_back(footer);
        } else {
            out.back() = footer;
        }
    }
    return out;
}

inline size_t changelog_total_pages(size_t line_count,
                                    size_t rows_per_page = kChangelogRowsPerPage) {
    if (rows_per_page == 0 || line_count == 0) return 1;
    return (line_count + rows_per_page - 1) / rows_per_page;
}

inline size_t apply_changelog_page_req(size_t cur_page, size_t total_pages,
                                       const std::string& raw_req) {
    const size_t tp = (total_pages == 0) ? 1 : total_pages;
    const size_t cp = std::clamp<size_t>(cur_page, 1, tp);
    std::string action = trim_ascii_lower(raw_req);
    const size_t colon = action.find(':');
    if (colon != std::string::npos) action = action.substr(0, colon);
    if (action == "first") return 1;
    if (action == "prev") return (cp > 1) ? (cp - 1) : 1;
    if (action == "next") return (cp < tp) ? (cp + 1) : tp;
    if (action == "last") return tp;
    return cp;
}

// Emit a single atomic Cbuf command (~1.2 KB) carrying ONLY the active 14-row changelog page
// (bw_cl_count, bw_cl_page, bw_cl_pages, bw_cl_1..14) so the engine never burns hundreds of
// dvar slots and the viewer supports unlimited changelog history cleanly.
inline std::string format_changelog_page_dvar_cmds(const std::vector<std::string>& lines,
                                                   size_t page_1based,
                                                   size_t rows_per_page = kChangelogRowsPerPage) {
    const size_t rpp = (rows_per_page == 0) ? kChangelogRowsPerPage : rows_per_page;
    const size_t total_pages = changelog_total_pages(lines.size(), rpp);
    const size_t page = std::clamp<size_t>(page_1based, 1, total_pages);
    const size_t start = (page - 1) * rpp;

    std::ostringstream ss;
    ss << "set bw_cl_count \"" << lines.size() << "\"\n";
    ss << "set bw_cl_page \"" << page << "\"\n";
    ss << "set bw_cl_pages \"" << total_pages << "\"\n";
    for (size_t i = 0; i < rpp; ++i) {
        const size_t idx = start + i;
        const std::string val = (idx < lines.size())
            ? sanitize_cfg_value(ensure_color_prefixed(lines[idx]))
            : "";
        ss << "set bw_cl_" << (i + 1) << " \"" << val << "\"\n";
    }
    return ss.str();
}

inline std::string format_update_error_cmd(const std::string& err) {
    return "set bw_update_error \"" + sanitize_cfg_value(err) + "\"\n";
}

inline std::string format_map_data_missing_cmd(bool missing) {
    return std::string("set bw_map_data_missing \"") + (missing ? "1" : "0") + "\"\n";
}

inline bool dir_has_any_bna_file(const fs::path& dir) {
    if (dir.empty()) return false;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = trim_ascii_lower(entry.path().extension().string());
        if (ext == ".bna") return true;
    }
    return false;
}

// Offline instant check for missing MW3 Map Data Pack:
// Returns true if plugins/bwded/data_manifest.json is missing/corrupt OR there are 0 .bna files
// in both plugins/bwded/data/ and storage/iw5/botnav/.
inline bool detect_map_data_missing(const fs::path& pluto_root, const fs::path& plugins_dir) {
    const fs::path bundle = !plugins_dir.empty()
        ? (plugins_dir / "bwded")
        : (!pluto_root.empty() ? (pluto_root / "plugins" / "bwded") : fs::path{});
    if (bundle.empty()) return true;

    bool manifest_ok = false;
    {
        std::string dm_txt;
        JsonVal dj;
        if (read_file_text(bundle / "data_manifest.json", &dm_txt) &&
            json_parse(dm_txt, &dj) && dj.type == JsonVal::kObj &&
            dj.int_or("version", 0) == 1 && dj.int_or("map_data_version", 0) > 0) {
            auto fit = dj.obj.find("files");
            if (fit != dj.obj.end() && fit->second.type == JsonVal::kObj && !fit->second.obj.empty()) {
                manifest_ok = true;
            }
        }
    }
    if (!manifest_ok) return true;

    const bool has_bundle_bna = dir_has_any_bna_file(bundle / "data");
    const bool has_storage_bna = !pluto_root.empty() && dir_has_any_bna_file(pluto_root / "storage" / "iw5" / "botnav");
    return !has_bundle_bna && !has_storage_bna;
}

struct InstalledVersionInfo {
    std::string core_version;      // e.g. "v1.2.0" or "dev"
    std::string map_data_version;  // e.g. "v2" or "Missing"

    bool operator==(const InstalledVersionInfo& o) const {
        return core_version == o.core_version && map_data_version == o.map_data_version;
    }
    bool operator!=(const InstalledVersionInfo& o) const { return !(*this == o); }
};

inline std::string normalize_display_core_version(const std::string& raw) {
    std::string s = sanitize_cfg_value(raw);
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    s = s.substr(a, b - a);
    if (s.empty()) return {};
    if (s[0] == 'v' || s[0] == 'V') s.erase(0, 1);
    if (s.empty() || s == "0.0.0") return {};
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u) && c != '.' && c != '-' && c != '_') return {};
    }
    if (!std::isdigit(static_cast<unsigned char>(s[0]))) return {};
    return "v" + s;
}

// Offline read of installed Core and Map Data Pack versions from plugins/bwded/manifest.json
// (fallback .bwr-installed) and plugins/bwded/data_manifest.json + .bna presence.
inline InstalledVersionInfo detect_installed_versions(const fs::path& pluto_root, const fs::path& plugins_dir) {
    InstalledVersionInfo info;
    info.core_version = "dev";
    info.map_data_version = "Missing";

    const fs::path bundle = !plugins_dir.empty()
        ? (plugins_dir / "bwded")
        : (!pluto_root.empty() ? (pluto_root / "plugins" / "bwded") : fs::path{});
    if (bundle.empty()) return info;

    {
        std::string mf_txt;
        JsonVal j;
        if (read_file_text(bundle / "manifest.json", &mf_txt) &&
            json_parse(mf_txt, &j) && j.type == JsonVal::kObj) {
            const std::string cv = normalize_display_core_version(j.str_or("core_version", ""));
            if (!cv.empty()) info.core_version = cv;
        }
    }
    if (info.core_version == "dev") {
        std::string legacy_txt;
        if (read_file_text(bundle / ".bwr-installed", &legacy_txt)) {
            const std::string lv = normalize_display_core_version(legacy_txt);
            if (!lv.empty()) info.core_version = lv;
        }
    }

    {
        std::string dm_txt;
        JsonVal dj;
        const bool has_bna = dir_has_any_bna_file(bundle / "data") ||
                             (!pluto_root.empty() && dir_has_any_bna_file(pluto_root / "storage" / "iw5" / "botnav"));
        if (has_bna && read_file_text(bundle / "data_manifest.json", &dm_txt) &&
            json_parse(dm_txt, &dj) && dj.type == JsonVal::kObj &&
            dj.int_or("version", 0) == 1 && dj.int_or("map_data_version", 0) > 0) {
            auto fit = dj.obj.find("files");
            if (fit != dj.obj.end() && fit->second.type == JsonVal::kObj && !fit->second.obj.empty()) {
                info.map_data_version = "v" + std::to_string(dj.int_or("map_data_version", 0));
            }
        }
    }
    return info;
}

inline std::string format_installed_version_dvar_cmds(const InstalledVersionInfo& info) {
    std::ostringstream ss;
    ss << "set bw_installed_core \"" << sanitize_cfg_value(info.core_version.empty() ? "dev" : info.core_version) << "\"\n";
    ss << "set bw_installed_map_data \"" << sanitize_cfg_value(info.map_data_version.empty() ? "Missing" : info.map_data_version) << "\"\n";
    return ss.str();
}

// Edge-triggered latch for bw_update_req: fires once per non-empty action string, then
// refuses re-triggering until the main thread clears bw_update_req back to "".
struct UpdateReqLatch {
    std::string latched;

    std::string poll(const std::string& raw_val) {
        const std::string v = trim_ascii_lower(raw_val);
        if (v.empty()) {
            latched.clear();
            return {};
        }
        if (!latched.empty()) return {};
        if (v == "check" || v == "skip" || v == "disable" || v == "apply" || v == "download_maps") {
            latched = v;
            return v;
        }
        return {};
    }
};

inline bool parse_iso8601_utc_seconds(const std::string& s, int64_t* unix_out) {
    int Y = 0, M = 0, D = 0, h = 0, m = 0, sec = 0;
    if (s.size() != 20 || s[4] != '-' || s[7] != '-' || s[10] != 'T' ||
        s[13] != ':' || s[16] != ':' || s[19] != 'Z') {
        return false;
    }
    if (std::sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2dZ", &Y, &M, &D, &h, &m, &sec) != 6) {
        return false;
    }
    if (Y < 1970 || M < 1 || M > 12 || D < 1 || D > 31 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 60) {
        return false;
    }
    int64_t y = Y - (M <= 2 ? 1 : 0);
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const uint64_t yoe = static_cast<uint64_t>(y - era * 400);
    const uint64_t doy = (153u * static_cast<uint64_t>(M + (M > 2 ? -3 : 9)) + 2u) / 5u + static_cast<uint64_t>(D) - 1u;
    const uint64_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    const int64_t days = era * 146097 + static_cast<int64_t>(doe) - 719468;
    *unix_out = days * 86400 + h * 3600 + m * 60 + sec;
    return true;
}

inline fs::path get_bwr_updater_state_dir() {
    char buf[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return fs::path(buf) / "BotWarfareReborn";
    }
    return {};
}

// Sanitize an IW5 player name for safe LAN relaunch (--relaunch-name / updater.json).
// Trims outer ASCII whitespace, rejects control chars (<0x20, 0x7F), quotes, semicolons,
// backslashes, and newlines, truncates cleanly to <=32 UTF-8 bytes, and skips empty or
// default "Unknown Soldier" (case-insensitive).
inline std::string sanitize_relaunch_name(const std::string& raw) {
    size_t b = 0;
    size_t e = raw.size();
    while (b < e && (raw[b] == ' ' || raw[b] == '\t')) ++b;
    while (e > b && (raw[e - 1] == ' ' || raw[e - 1] == '\t')) --e;
    if (b >= e) return {};

    std::string s = raw.substr(b, e - b);
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F || c == '"' || c == ';' || c == '\\') {
            return {};
        }
    }

    if (s.size() > 32) {
        size_t cut = 32;
        // Avoid splitting a multi-byte UTF-8 sequence (continuation bytes 10xxxxxx)
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
        s.resize(cut);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    }
    if (s.empty()) return {};

    std::string lower;
    lower.reserve(s.size());
    for (unsigned char c : s) {
        lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c));
    }
    if (lower == "unknown soldier") return {};
    return s;
}

inline bool is_safe_relaunch_name(const std::string& name) {
    return !name.empty() && sanitize_relaunch_name(name) == name;
}

// Persist non-empty fs_basepath and/or sanitized player name into
// %LOCALAPPDATA%\BotWarfareReborn\updater.json while preserving auto_check,
// skipped_version, last_checked_utc, and last_attempted_apply_version.
inline bool persist_updater_last_game_dir(const fs::path& state_dir, const std::string& game_dir,
                                          const std::string& player_name = "") {
    const std::string clean_name = sanitize_relaunch_name(player_name);
    if (state_dir.empty() || (game_dir.empty() && clean_name.empty())) return false;
    const fs::path prefs_path = state_dir / "updater.json";
    JsonVal j = JsonVal::make_obj();
    std::string existing;
    if (read_file_text(prefs_path, &existing)) {
        JsonVal parsed;
        if (json_parse(existing, &parsed) && parsed.type == JsonVal::kObj) {
            j = std::move(parsed);
        }
    }
    const bool game_unchanged = game_dir.empty() || j.str_or("last_game_dir", "") == game_dir;
    const bool name_unchanged = clean_name.empty() || j.str_or("last_player_name", "") == clean_name;
    if (game_unchanged && name_unchanged) return true;
    if (j.obj.find("auto_check") == j.obj.end()) j.obj["auto_check"] = JsonVal::make_bool(true);
    if (j.obj.find("skipped_version") == j.obj.end()) j.obj["skipped_version"] = JsonVal::make_str("");
    if (j.obj.find("last_checked_utc") == j.obj.end()) j.obj["last_checked_utc"] = JsonVal::make_str("");
    if (j.obj.find("last_game_dir") == j.obj.end()) j.obj["last_game_dir"] = JsonVal::make_str("");
    if (j.obj.find("last_player_name") == j.obj.end()) j.obj["last_player_name"] = JsonVal::make_str("");
    if (j.obj.find("last_attempted_apply_version") == j.obj.end()) {
        j.obj["last_attempted_apply_version"] = JsonVal::make_str("");
    }
    if (!game_dir.empty()) j.obj["last_game_dir"] = JsonVal::make_str(game_dir);
    if (!clean_name.empty()) j.obj["last_player_name"] = JsonVal::make_str(clean_name);
    return write_file_atomic(prefs_path, json_dump(j) + "\n");
}

inline bool should_spawn_startup_update_check(const fs::path& state_dir, int64_t now_unix,
                                              int64_t cooldown_sec = kUpdaterCheckCooldownSeconds,
                                              bool bypass_cooldown = false) {
    if (state_dir.empty()) return false;
    std::string text;
    if (!read_file_text(state_dir / "updater.json", &text)) {
        return true;  // Default auto_check = true, never checked yet
    }
    JsonVal j;
    if (!json_parse(text, &j) || j.type != JsonVal::kObj) return true;
    if (!j.bool_or("auto_check", true)) return false;
    if (bypass_cooldown) return true;
    const std::string last = j.str_or("last_checked_utc", "");
    if (last.empty()) return true;
    int64_t prev = 0;
    if (!parse_iso8601_utc_seconds(last, &prev)) return true;
    if (now_unix < prev) return true;
    return (now_unix - prev) >= cooldown_sec;
}

inline std::vector<std::string> build_updater_apply_argv(const fs::path& updater_exe,
                                                         uint32_t self_pid,
                                                         const std::string& game_dir,
                                                         const std::string& fs_game,
                                                         const std::string& player_name = "") {
    std::vector<std::string> argv = {
        updater_exe.string(),
        "--apply",
        "--wait-pid",
        std::to_string(self_pid),
    };
    if (!game_dir.empty()) {
        argv.push_back("--relaunch-game-dir");
        argv.push_back(game_dir);
    }
    const std::string norm_mod = normalize_launch_fs_game(fs_game);
    if (!norm_mod.empty() && is_safe_fs_game(norm_mod)) {
        argv.push_back("--fs-game");
        argv.push_back(norm_mod);
    }
    const std::string clean_name = sanitize_relaunch_name(player_name);
    if (!clean_name.empty()) {
        argv.push_back("--relaunch-name");
        argv.push_back(clean_name);
    }
    return argv;
}

// ------------------------------------------------------------------ Weapon Lab plutonium_common_mp.ff pre-Com_Init re-apply

enum class WeaponLabPatchState {
    kNoMarker,
    kNotApplicable,
    kAlreadyApplied,
    kReapplied,
    kUpstreamChanged,
    kSourceMismatch,
    kMissingTarget,
    kCopyFailed,
};

struct WeaponLabPatchResult {
    WeaponLabPatchState state = WeaponLabPatchState::kNoMarker;
    std::string detail;
};

inline bool is_sha256_hex_64(const std::string& s) {
    if (s.size() != 64) return false;
    for (unsigned char c : s) {
        const bool is_digit = (c >= '0' && c <= '9');
        const bool is_lower = (c >= 'a' && c <= 'f');
        const bool is_upper = (c >= 'A' && c <= 'F');
        if (!is_digit && !is_lower && !is_upper) return false;
    }
    return true;
}

inline std::string ascii_lower_copy(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c));
    }
    return out;
}

inline fs::path utf8_str_to_path(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return fs::path(s);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return fs::path(w);
}

inline std::string path_leaf_lower(const std::string& p) {
    const size_t sep = p.find_last_of("/\\");
    return ascii_lower_copy(sep == std::string::npos ? p : p.substr(sep + 1));
}

// Re-apply Weapon Lab's saved patched plutonium_common_mp.ff when Plutonium's launcher reverted
// it back to stock. Runs ONLY in LAN client mode inside on_startup() BEFORE Com_Init loads
// fastfiles (FUN_0048ef80), so both the client and bwded-host.exe load the patched AK-74u /
// Intervention stats even when started through the Plutonium Launcher.
//
// Fail-closed safety invariants:
// - Never writes outside <plutonium_root>/storage/iw5/zone/plutonium_common_mp.ff.
// - Never overwrites when live sha256 != backupSha256 (protects upstream Plutonium updates).
// - Verifies saved source sha256 AND staged temp-file sha256 before atomic MoveFileExW swap.
inline WeaponLabPatchResult reapply_weaponlab_plutonium_patch(const fs::path& plutonium_root) {
    WeaponLabPatchResult res;
    if (plutonium_root.empty()) return res;

    const fs::path storage = plutonium_root / "storage" / "iw5";
    const fs::path marker = storage / ".weaponlab-installed.json";
    std::string raw;
    if (!read_file_text(marker, &raw)) {
        res.state = WeaponLabPatchState::kNoMarker;
        return res;
    }

    JsonVal root;
    if (!json_parse(raw, &root) || root.type != JsonVal::kObj) {
        res.state = WeaponLabPatchState::kNotApplicable;
        res.detail = "marker unreadable";
        return res;
    }
    if (ascii_lower_copy(root.str_or("method", "")) != "core_patch") {
        res.state = WeaponLabPatchState::kNotApplicable;
        res.detail = "method is not core_patch";
        return res;
    }

    auto pf_it = root.obj.find("patchedFiles");
    if (pf_it == root.obj.end() || pf_it->second.type != JsonVal::kObj) {
        res.state = WeaponLabPatchState::kNotApplicable;
        res.detail = "no patchedFiles entry";
        return res;
    }

    const JsonVal* entry = nullptr;
    for (const auto& kv : pf_it->second.obj) {
        if (kv.second.type == JsonVal::kObj && path_leaf_lower(kv.first) == "plutonium_common_mp.ff") {
            entry = &kv.second;
            break;
        }
    }
    if (!entry) {
        res.state = WeaponLabPatchState::kNotApplicable;
        res.detail = "no plutonium_common_mp.ff entry";
        return res;
    }

    const std::string source_str = entry->str_or("source", "");
    const std::string patched_sha = ascii_lower_copy(entry->str_or("sha256", ""));
    const std::string backup_sha = ascii_lower_copy(entry->str_or("backupSha256", ""));
    if (source_str.empty() || !is_sha256_hex_64(patched_sha) || !is_sha256_hex_64(backup_sha) ||
        patched_sha == backup_sha) {
        res.state = WeaponLabPatchState::kSourceMismatch;
        res.detail = "invalid patchedFiles metadata";
        return res;
    }

    const fs::path source_path = utf8_str_to_path(source_str);
    const std::string src_ext = ascii_lower_copy(source_path.extension().string());
    std::error_code ec;
    if (src_ext != ".ff" || !fs::is_regular_file(source_path, ec)) {
        res.state = WeaponLabPatchState::kSourceMismatch;
        res.detail = "saved patched plutonium_common_mp.ff is missing";
        return res;
    }

    const fs::path live_ff = storage / "zone" / "plutonium_common_mp.ff";
    if (!fs::is_regular_file(live_ff, ec)) {
        res.state = WeaponLabPatchState::kMissingTarget;
        res.detail = "live storage/iw5/zone/plutonium_common_mp.ff is missing";
        return res;
    }

    const std::string live_sha = ascii_lower_copy(sha256_file(live_ff));
    if (live_sha.empty()) {
        res.state = WeaponLabPatchState::kMissingTarget;
        res.detail = "could not hash live plutonium_common_mp.ff";
        return res;
    }
    if (live_sha == patched_sha) {
        res.state = WeaponLabPatchState::kAlreadyApplied;
        res.detail = "already patched (" + patched_sha.substr(0, 12) + ")";
        return res;
    }
    if (live_sha != backup_sha) {
        res.state = WeaponLabPatchState::kUpstreamChanged;
        res.detail = "live hash " + live_sha.substr(0, 12) + " != backup " + backup_sha.substr(0, 12) +
                     " (upstream Plutonium update; refusing to overwrite)";
        return res;
    }

    const std::string src_sha = ascii_lower_copy(sha256_file(source_path));
    if (src_sha != patched_sha) {
        res.state = WeaponLabPatchState::kSourceMismatch;
        res.detail = "saved patched copy hash mismatch";
        return res;
    }

    const fs::path tmp_ff = live_ff.parent_path() /
        ("plutonium_common_mp.ff.bwded-reapply-" + std::to_string(GetCurrentProcessId()) + ".tmp");
    fs::remove(tmp_ff, ec);
    if (!CopyFileW(source_path.c_str(), tmp_ff.c_str(), FALSE)) {
        const DWORD err = GetLastError();
        fs::remove(tmp_ff, ec);
        res.state = WeaponLabPatchState::kCopyFailed;
        res.detail = "CopyFileW failed (err=" + std::to_string(err) + ")";
        return res;
    }
    const std::string tmp_sha = ascii_lower_copy(sha256_file(tmp_ff));
    if (tmp_sha != patched_sha) {
        fs::remove(tmp_ff, ec);
        res.state = WeaponLabPatchState::kCopyFailed;
        res.detail = "staged copy sha256 verification failed";
        return res;
    }
    if (!MoveFileExW(tmp_ff.c_str(), live_ff.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD err = GetLastError();
        fs::remove(tmp_ff, ec);
        res.state = WeaponLabPatchState::kCopyFailed;
        res.detail = "MoveFileExW failed (err=" + std::to_string(err) + ")";
        return res;
    }

    res.state = WeaponLabPatchState::kReapplied;
    res.detail = "re-applied Weapon Lab plutonium_common_mp.ff (" + patched_sha.substr(0, 12) +
                 ") after Plutonium launcher revert";
    return res;
}

}  // namespace bwded
