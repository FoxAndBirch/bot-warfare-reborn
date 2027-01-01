// Core session lifecycle for bwded-host.exe (port of tools/botplay.py @852b8c140).
// Every path is derived from (root, port, map, recipe) -- never trusted from a marker.
// Adapter is placed LAST and removed FIRST (I17).
#pragma once

#include "bwded_common.hpp"
#include "bwded_botnames.hpp"

#include <chrono>
#include <thread>

namespace bwded {

struct SessionRequest {
    int port = kMinSessionPort;
    std::string map_name;
    std::string gametype = "war";
    std::string recipe_name;
    std::string game_dir;
    std::string nonce;
    std::string fs_game;
    uint32_t game_pid = 0;
    bool stop_requested = false;
    bool random_names = true;
    bool playtest_feedback = false;
    int owner_name_share_pct = kDefaultOwnerNameSharePct;
    std::map<std::string, std::string> bot_dvars;
    std::vector<std::string> lobby_bots;  // ordered 8-field "name|tier|rank|prestige|trow|irow|arch|clan"
    uint32_t lobby_seed = 0;              // Match-1 seed for both Auto and Locked chemistry Spotlight sync
    int lobby_chem_roll = -1;             // 0..4 ONLY when Auto (-1) mode; -1 when locked
    std::string lobby_chem_map;           // map used for Match-1 chemistry/seed preview
    std::string lobby_chem_gt;            // gametype used for Match-1 chemistry/seed preview
};

inline constexpr const char* kHoldScriptName = "bwded_hold.gsc";

struct SessionLayout {
    fs::path root;
    fs::path plugins;
    fs::path storage;
    fs::path bundle_dir;   // plugins/bwded/
    fs::path manifest;     // plugins/bwded/manifest.json
    fs::path data_manifest; // plugins/bwded/data_manifest.json (dual-manifest v2 Map Data Pack)
    fs::path nextmatch_json; // plugins/bwded/nextmatch.json (optional bots_nm_* table)
    fs::path host_ini;     // plugins/bwded/host.ini (optional local queue_state path)

    fs::path dll;             // plugins/botnav.dll
    fs::path dll_held;        // plugins/botnav.dll.bwded-held
    fs::path nav_switch;      // plugins/botnav.on.<port>
    fs::path data_dir;        // plugins/botnav/
    fs::path peekstub_switch; // plugins/botnav/peekstub.on.<port>

    fs::path tick_dll;      // plugins/bottickfix.dll
    fs::path tick_dll_held; // plugins/bottickfix.dll.bwded-held
    fs::path tick_dir;      // plugins/bottickfix/
    fs::path tick_switch;   // plugins/bottickfix/on.<port>

    fs::path weapontime_measure;  // plugins/weapontime_probe.on
    fs::path script;              // storage/iw5/scripts/mp/botplay_adapter.gsc
    fs::path hold_script;         // storage/iw5/scripts/mp/bwded_hold.gsc (S4 replacefunc hook)
    fs::path marker;              // plugins/bwded.session.json

    fs::path session_dir;   // storage/iw5/bwded/
    fs::path cfg;           // storage/iw5/bwded/session_<port>.cfg
    fs::path request_file;  // storage/iw5/bwded/request.json
    fs::path status_file;   // storage/iw5/bwded/status.json
    std::string sv_config;  // "bwded/session_<port>.cfg"

    fs::path admin_dir;     // storage/iw5/admin/
    fs::path recipe;        // storage/iw5/admin/<recipe_name>.dsr
    fs::path bots_txt;      // storage/iw5/bots.txt (per-session bot name list)
    fs::path bots_txt_bak;  // storage/iw5/bots.txt.bwded-bak (user backup)
    fs::path pack;          // storage/iw5/z_svr_bots.iwd
    fs::path logs_keep_root;// storage/iw5/bwded-logs/
    fs::path glog_path;     // storage/iw5/<glog_name>
    fs::path mod_glog_path; // storage/iw5/<fs_game>/<glog_name> (empty when vanilla)
    fs::path trace_dir;           // storage/iw5/bwded/trace_<port>/ (only created when playtest_feedback=true)
    fs::path pending_reports_dir; // storage/iw5/bwded/pending_reports/
    std::string glog_name;        // "bwded_<port>.log"
};

inline SessionLayout make_layout(const fs::path& root, int port, const std::string& map_name,
                                 const std::string& recipe_name, const std::string& fs_game = "") {
    (void)map_name;
    SessionLayout l;
    l.root = root;
    l.plugins = root / "plugins";
    l.storage = root / "storage" / "iw5";
    l.bundle_dir = l.plugins / "bwded";
    l.manifest = l.bundle_dir / "manifest.json";
    l.data_manifest = l.bundle_dir / "data_manifest.json";
    l.nextmatch_json = l.bundle_dir / "nextmatch.json";
    l.host_ini = l.bundle_dir / "host.ini";

    l.dll = l.plugins / "botnav.dll";
    l.dll_held = l.plugins / (std::string("botnav.dll") + kHeldSuffix);
    l.nav_switch = l.plugins / ("botnav.on." + std::to_string(port));
    l.data_dir = l.plugins / "botnav";
    l.peekstub_switch = l.data_dir / ("peekstub.on." + std::to_string(port));

    l.tick_dll = l.plugins / "bottickfix.dll";
    l.tick_dll_held = l.plugins / (std::string("bottickfix.dll") + kHeldSuffix);
    l.tick_dir = l.plugins / "bottickfix";
    l.tick_switch = l.tick_dir / ("on." + std::to_string(port));

    l.weapontime_measure = l.plugins / "weapontime_probe.on";
    l.script = l.storage / "scripts" / "mp" / kAdapterName;
    l.hold_script = l.storage / "scripts" / "mp" / kHoldScriptName;
    l.marker = l.plugins / kMarkerName;

    l.session_dir = l.storage / "bwded";
    l.sv_config = "bwded/session_" + std::to_string(port) + ".cfg";
    l.cfg = l.session_dir / ("session_" + std::to_string(port) + ".cfg");
    l.request_file = l.session_dir / "request.json";
    l.status_file = l.session_dir / "status.json";

    l.admin_dir = l.storage / "admin";
    l.recipe = l.admin_dir / (recipe_name + ".dsr");
    l.bots_txt = l.storage / "bots.txt";
    l.bots_txt_bak = l.storage / "bots.txt.bwded-bak";
    l.pack = l.storage / "z_svr_bots.iwd";
    l.logs_keep_root = l.storage / "bwded-logs";
    l.glog_name = "bwded_" + std::to_string(port) + ".log";
    l.glog_path = l.storage / l.glog_name;
    if (!fs_game.empty() && is_safe_fs_game(fs_game)) {
        l.mod_glog_path = l.storage / fs_game / l.glog_name;
    }
    l.trace_dir = l.session_dir / ("trace_" + std::to_string(port));
    l.pending_reports_dir = l.session_dir / "pending_reports";
    return l;
}

inline std::vector<fs::path> owned_targets(const SessionLayout& l) {
    return {
        l.dll, l.dll_held, l.nav_switch, l.data_dir,
        l.tick_dll, l.tick_dll_held, l.tick_dir,
        l.script, l.hold_script, l.cfg,
    };
}

inline fs::path unique_aside_path(const fs::path& p, const std::string& tag = "") {
    std::error_code ec;
    const std::string base = p.string() + (tag.empty() ? "." : ("." + tag + ".")) +
                             std::to_string(GetTickCount64());
    fs::path cand(base);
    for (int n = 1; fs::exists(cand, ec) && n < 1000; ++n) {
        cand = fs::path(base + "." + std::to_string(n));
    }
    return cand;
}

inline bool is_session_port_str(const std::string& s) {
    if (s.empty() || s.size() > 5) return false;
    for (unsigned char c : s) {
        if (!std::isdigit(c)) return false;
    }
    const int p = std::atoi(s.c_str());
    return p >= kMinSessionPort && p <= kMaxSessionPort;
}

inline constexpr size_t kDefaultBlackboxKeepSessions = 15;

inline void apply_host_ini_overrides(const HostIniConfig& host_cfg, SessionRequest* req) {
    if (!req) return;
    if (host_cfg.playtest_feedback) {
        req->playtest_feedback = true;
    }
}

inline bool is_blackbox_session_dir_name(const std::string& name) {
    // Matches YYYYMMDD_HHMMSS_<map> (or YYYYMMDDTHHMMSS_<map>)
    if (name.size() < 17) return false;
    for (size_t i = 0; i < 8; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) return false;
    }
    if (name[8] != '_' && name[8] != 'T') return false;
    for (size_t i = 9; i < 15; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) return false;
    }
    return name[15] == '_';
}

inline size_t prune_blackbox_sessions(const fs::path& keep_root, size_t max_keep = kDefaultBlackboxKeepSessions) {
    std::error_code ec;
    if (keep_root.empty() || !fs::is_directory(keep_root, ec)) return 0;
    std::vector<std::pair<std::string, fs::path>> dirs;
    for (const auto& e : fs::directory_iterator(keep_root, ec)) {
        if (!e.is_directory(ec)) continue;
        const std::string fn = e.path().filename().string();
        if (is_blackbox_session_dir_name(fn)) {
            dirs.emplace_back(fn, e.path());
        }
    }
    if (dirs.size() <= max_keep) return 0;
    std::sort(dirs.begin(), dirs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    size_t removed = 0;
    for (size_t i = 0; i + max_keep < dirs.size(); ++i) {
        fs::remove_all(dirs[i].second, ec);
        if (!ec) ++removed;
    }
    return removed;
}

struct BlackboxArchiveResult {
    bool archived = false;
    bool all_traces_archived = false;
    fs::path session_dir;
    size_t bbox_count = 0;
    size_t bbox_expected = 0;
    size_t stuck_count = 0;
    size_t stuck_expected = 0;
    size_t glog_count = 0;
    size_t glog_expected = 0;
    size_t failed_files = 0;
    size_t pruned_dirs = 0;
    std::string error;
};

// Move a file on the same NTFS volume with short retries (for transient AV handles),
// falling back to copy_file (e.g. cross-drive or locked source) so no trace is lost.
// When `defer_copy_remove` is true and copy_file is used, the caller removes `src` only
// after all files in the batch succeed; `*used_move_out` reports whether MoveFileExW moved it.
inline bool move_or_copy_file_retry(const fs::path& src, const fs::path& dst,
                                    bool move_source, int attempts = 5, int pause_ms = 50,
                                    bool defer_copy_remove = false, bool* used_move_out = nullptr) {
    if (used_move_out) *used_move_out = false;
    std::error_code ec;
    if (move_source) {
        for (int i = 0; i < attempts; ++i) {
            if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                if (used_move_out) *used_move_out = true;
                return true;
            }
            const DWORD err = GetLastError();
            if (err == ERROR_NOT_SAME_DEVICE) break;
            if (i + 1 < attempts) std::this_thread::sleep_for(std::chrono::milliseconds(pause_ms));
        }
    }
    if (fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec) && !ec) {
        if (move_source && !defer_copy_remove) {
            std::error_code rm_ec;
            fs::remove(src, rm_ec);
        }
        return true;
    }
    return false;
}

// Archive closed .bbox.jsonl, .stuck.txt, and g_log files from explicit sources into
// <keep_root>/<YYYYMMDD_HHMMSS>_<map>/ and prune older session folders.
// All-or-nothing guarantee for trace files: if any expected file fails (e.g. full cross-drive
// or locked handle), failed_files > 0, error names the failed files, any already-moved traces
// are rolled back to `trace_dir`, and `archived` / `all_traces_archived` stay false so the
// caller keeps `trace_dir` intact for report packing and fallback .bbox.jsonl.gz.
inline BlackboxArchiveResult archive_blackbox_from_sources(
    const fs::path& trace_dir,
    const std::vector<std::pair<fs::path, std::string>>& glog_files,
    const fs::path& keep_root,
    const std::string& map_name,
    const std::string& timestamp = "",
    size_t max_keep = kDefaultBlackboxKeepSessions,
    bool move_trace_files = false) {
    BlackboxArchiveResult res;
    if (keep_root.empty()) return res;

    std::error_code ec;
    std::vector<std::pair<fs::path, std::string>> bbox_files;
    std::vector<std::pair<fs::path, std::string>> stuck_files;
    if (!trace_dir.empty() && fs::is_directory(trace_dir, ec)) {
        for (const auto& e : fs::directory_iterator(trace_dir, ec)) {
            if (!e.is_regular_file(ec)) continue;
            const std::string fn = e.path().filename().string();
            if (fn.size() > 11 && fn.substr(fn.size() - 11) == ".bbox.jsonl") {
                bbox_files.emplace_back(e.path(), fn);
            } else if (fn.size() > 10 && fn.substr(fn.size() - 10) == ".stuck.txt") {
                stuck_files.emplace_back(e.path(), fn);
            }
        }
        std::sort(bbox_files.begin(), bbox_files.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        std::sort(stuck_files.begin(), stuck_files.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    }

    std::vector<std::pair<fs::path, std::string>> valid_glogs;
    for (const auto& [src, dst_name] : glog_files) {
        if (!src.empty() && !dst_name.empty() && fs::is_regular_file(src, ec)) {
            valid_glogs.emplace_back(src, dst_name);
        }
        ec.clear();
    }

    res.bbox_expected = bbox_files.size();
    res.stuck_expected = stuck_files.size();
    res.glog_expected = valid_glogs.size();
    if (bbox_files.empty() && stuck_files.empty() && valid_glogs.empty()) {
        return res;
    }

    std::string stamp = timestamp;
    if (stamp.empty()) {
        SYSTEMTIME st = {};
        GetLocalTime(&st);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%04u%02u%02u_%02u%02u%02u",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        stamp = buf;
    }
    const std::string safe_map = is_safe_ident(map_name, 48) ? map_name : "unknown_map";
    const std::string base_dir_name = stamp + "_" + safe_map;
    fs::path dest_dir = keep_root / base_dir_name;
    for (int suffix = 2; fs::exists(dest_dir, ec) && suffix < 100; ++suffix) {
        dest_dir = keep_root / (base_dir_name + "_" + std::to_string(suffix));
    }

    fs::create_directories(dest_dir, ec);
    if (ec || !fs::is_directory(dest_dir, ec)) {
        res.error = "could not create blackbox keep dir: " + ec.message();
        return res;
    }

    auto note_fail = [&](const std::string& dst_name) {
        ++res.failed_files;
        if (res.error.empty()) res.error = "failed to archive: " + dst_name;
        else res.error += ", " + dst_name;
    };

    std::vector<std::pair<fs::path, fs::path>> moved_pairs;
    std::vector<fs::path> copied_sources_to_remove;

    auto transfer_trace = [&](const fs::path& src, const std::string& dst_name, size_t* counter) {
        const fs::path dst = dest_dir / dst_name;
        bool used_move = false;
        if (move_or_copy_file_retry(src, dst, move_trace_files, 5, 50,
                                    /*defer_copy_remove=*/true, &used_move)) {
            ++(*counter);
            if (used_move) moved_pairs.emplace_back(src, dst);
            else if (move_trace_files) copied_sources_to_remove.push_back(src);
        } else {
            note_fail(dst_name);
        }
    };

    for (const auto& [src, dst_name] : bbox_files) {
        transfer_trace(src, dst_name, &res.bbox_count);
    }
    for (const auto& [src, dst_name] : stuck_files) {
        transfer_trace(src, dst_name, &res.stuck_count);
    }
    for (const auto& [src, dst_name] : valid_glogs) {
        if (fs::copy_file(src, dest_dir / dst_name, fs::copy_options::overwrite_existing, ec) && !ec) {
            ++res.glog_count;
        } else {
            note_fail(dst_name);
        }
        ec.clear();
    }

    const bool traces_complete = (res.bbox_count == res.bbox_expected) &&
                                 (res.stuck_count == res.stuck_expected);
    if (res.failed_files > 0 || !traces_complete) {
        // Partial failure: roll back any already-moved trace files into trace_dir so the
        // staging folder retains 100% of traces for Discord report packing & fallback .gz.
        for (const auto& [orig_src, moved_dst] : moved_pairs) {
            MoveFileExW(moved_dst.c_str(), orig_src.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        res.session_dir = dest_dir;
        res.all_traces_archived = false;
        res.archived = false;
        return res;
    }

    // All files succeeded: remove deferred cross-drive copy sources now.
    for (const auto& src : copied_sources_to_remove) {
        std::error_code rm_ec;
        fs::remove(src, rm_ec);
    }

    res.session_dir = dest_dir;
    res.all_traces_archived = traces_complete;
    res.archived = traces_complete && (res.bbox_count + res.stuck_count + res.glog_count) > 0;
    if (res.archived) {
        res.pruned_dirs = prune_blackbox_sessions(keep_root, max_keep);
    }
    return res;
}

// Before take_out() removes trace_<port>/ and bwded_<port>.log, copy (or move when move_trace_files=true)
// closed .bbox.jsonl, .stuck.txt, and bwded_<port>.log into <keep_root>/<YYYYMMDD_HHMMSS>_<map>/ and prune older session folders.
inline BlackboxArchiveResult archive_blackbox_session(const SessionLayout& l,
                                                      const fs::path& keep_root,
                                                      const std::string& map_name,
                                                      const std::string& timestamp = "",
                                                      size_t max_keep = kDefaultBlackboxKeepSessions,
                                                      bool move_trace_files = false) {
    std::error_code ec;
    std::vector<std::pair<fs::path, std::string>> glog_files;
    const bool has_base_glog = !l.glog_path.empty() && fs::is_regular_file(l.glog_path, ec);
    if (has_base_glog) {
        glog_files.emplace_back(l.glog_path, l.glog_name);
    }
    if (!l.mod_glog_path.empty() && l.mod_glog_path != l.glog_path && fs::is_regular_file(l.mod_glog_path, ec)) {
        glog_files.emplace_back(l.mod_glog_path, has_base_glog ? ("mod_" + l.glog_name) : l.glog_name);
    }
    return archive_blackbox_from_sources(l.trace_dir, glog_files, keep_root, map_name,
                                         timestamp, max_keep, move_trace_files);
}

inline bool queue_holds(const SessionLayout& l, std::string* why) {
    const auto cfg = read_host_ini_config(l.host_ini);
    if (cfg.queue_state.empty()) return false;
    const fs::path qdir(cfg.queue_state);
    std::error_code ec;
    if (fs::exists(qdir / "queue.lock", ec)) {
        if (why) *why = "headless queue is active (queue.lock present)";
        return true;
    }
    if (fs::exists(qdir / "recovery.json", ec)) {
        if (why) *why = "headless queue recovery.json present";
        return true;
    }
    return false;
}

inline bool write_status(const SessionLayout& l, const std::string& state,
                         const std::string& progress, const std::string& error,
                         int port, uint32_t server_pid, const std::string& nonce = "") {
    JsonVal j = JsonVal::make_obj();
    j.obj["state"] = JsonVal::make_str(state);
    j.obj["progress"] = JsonVal::make_str(progress);
    j.obj["error"] = JsonVal::make_str(error);
    j.obj["port"] = JsonVal::make_int(port);
    j.obj["server_pid"] = JsonVal::make_int(server_pid);
    j.obj["nonce"] = JsonVal::make_str(nonce);
    return write_file_atomic(l.status_file, json_dump(j) + "\n");
}

inline bool parse_request_file(const fs::path& p, SessionRequest* out, std::string* err) {
    std::string text;
    if (!read_file_text(p, &text)) {
        if (err) *err = "missing request file: " + p.string();
        return false;
    }
    JsonVal j;
    if (!json_parse(text, &j) || j.type != JsonVal::kObj) {
        if (err) *err = "invalid JSON in request file";
        return false;
    }
    SessionRequest r;
    r.port = static_cast<int>(j.int_or("port", kMinSessionPort));
    r.map_name = j.str_or("map", "");
    r.gametype = j.str_or("gametype", "war");
    r.recipe_name = j.str_or("recipe", "");
    r.game_dir = j.str_or("game_dir", "");
    r.nonce = j.str_or("nonce", "");
    r.fs_game = j.str_or("fs_game", "");
    r.game_pid = static_cast<uint32_t>(j.int_or("game_pid", 0));
    r.stop_requested = j.bool_or("stop", false);
    r.random_names = j.bool_or("random_names", true);
    r.playtest_feedback = j.bool_or("playtest_feedback", false);
    r.owner_name_share_pct = std::clamp(
        static_cast<int>(j.int_or("owner_name_share_pct", kDefaultOwnerNameSharePct)), 0, 100);
    {
        const int64_t ls = j.int_or("lobby_seed", 0);
        r.lobby_seed = (ls > 0 && ls <= 0xFFFFFFFFLL) ? static_cast<uint32_t>(ls) : 0u;
        const int cr = static_cast<int>(j.int_or("lobby_chem_roll", -1));
        r.lobby_chem_roll = (cr >= 0 && cr < 5) ? cr : -1;
        r.lobby_chem_map = sanitize_cfg_value(j.str_or("lobby_chem_map", ""));
        r.lobby_chem_gt = sanitize_cfg_value(j.str_or("lobby_chem_gt", ""));
    }
    auto it = j.obj.find("bot_dvars");
    if (it != j.obj.end() && it->second.type == JsonVal::kObj) {
        for (const auto& [k, v] : it->second.obj) {
            if (v.type == JsonVal::kStr && is_safe_dvar_name(k)) {
                r.bot_dvars[k] = sanitize_cfg_value(v.s);
            }
        }
    }
    auto lit = j.obj.find("lobby_bots");
    if (lit != j.obj.end() && lit->second.type == JsonVal::kArr) {
        for (const auto& entry : lit->second.arr) {
            if (r.lobby_bots.size() >= 17) break;
            if (entry.type == JsonVal::kStr) {
                const std::string clean = sanitize_cfg_value(entry.s);
                if (!clean.empty()) r.lobby_bots.push_back(clean);
            }
        }
    }
    *out = std::move(r);
    return true;
}

// Returns true when live request.json explicitly asks to stop, OR has been superseded by a newer session nonce.
inline bool request_stops_session(const SessionRequest& live_req, const std::string& my_nonce) {
    if (live_req.stop_requested) return true;
    if (!my_nonce.empty() && !live_req.nonce.empty() && live_req.nonce != my_nonce) return true;
    return false;
}

// Clamp bots_manage_fill safely for 18-slot IW5 lobbies with a human host:
// - Fixed Bots mode (bots_manage_fill_mode == 1): <= 17 (17 bots + 1 human = 18 max).
// - Total Players (0) / Balance Humans (4): <= 18 (18 total players = 17 bots + 1 human;
//   _bot_lobby.gsc reserves 1 slot while humans == 0 on bw_ded_nonce servers).
inline std::map<std::string, std::string> sanitize_and_clamp_bot_dvars(
    const std::map<std::string, std::string>& in, bool* clamped_fill = nullptr) {
    if (clamped_fill) *clamped_fill = false;
    int fill_mode = 0;
    if (auto mit = in.find("bots_manage_fill_mode"); mit != in.end()) {
        try { fill_mode = std::stoi(sanitize_cfg_value(mit->second)); } catch (...) { fill_mode = 0; }
    }
    const int fill_cap = (fill_mode == 1) ? kMaxBotsWithHuman : (kMaxBotsWithHuman + 1);
    std::map<std::string, std::string> out;
    for (const auto& [k, v] : in) {
        if (!is_safe_dvar_name(k)) continue;
        std::string clean = sanitize_cfg_value(v);
        if (k == "bots_manage_fill") {
            try {
                int n = std::stoi(clean);
                if (n > fill_cap) {
                    clean = std::to_string(fill_cap);
                    if (clamped_fill) *clamped_fill = true;
                } else if (n < 0) {
                    clean = "0";
                }
            } catch (...) {
                clean = "0";
            }
        }
        out[k] = clean;
    }
    return out;
}

inline std::map<std::string, std::string> load_nextmatch_dvars(const fs::path& p) {
    std::map<std::string, std::string> out;
    std::string text;
    if (!read_file_text(p, &text)) return out;
    JsonVal j;
    if (!json_parse(text, &j) || j.type != JsonVal::kObj) return out;
    for (const auto& [k, v] : j.obj) {
        if (v.type == JsonVal::kStr && k.rfind("bots_nm_", 0) == 0 && is_safe_dvar_name(k)) {
            out[k] = sanitize_cfg_value(v.s);
        }
    }
    return out;
}

// Scan installed <map>.ff files across game_dir/zone/<any subdir>, storage/zone/<any subdir>,
// and usermaps_dirs so Next Match lists only maps that can actually load on this install.
// The Next match page's settings for one session. The page starts on its first mode, so that is the lobby's: picking
// only a map keeps the mode. After it come the listed modes that have a stock rules file, because the server gives
// each level its mode's rules (bwded_rules.hpp). No rule rows: the mode's script sets the rules again at every round,
// and the page would set a pick only once, after the load.
// When installed_ffs is non-empty and matches >=1 map in table, filters table maps down to installed .ff files only
// (safe fallback: if installed_ffs is empty or matches 0 maps, keeps the full table so unusual installs never get 0 maps).
inline std::map<std::string, std::string> session_page_dvars(const std::map<std::string, std::string>& table,
                                                             const std::string& gametype,
                                                             const std::vector<std::string>& custom_maps = {},
                                                             const std::set<std::string>& installed_ffs = {}) {
    std::map<std::string, std::string> out;
    for (const auto& [k, v] : table) {
        if (k.rfind("bots_nm_g", 0) != 0 && k.rfind("bots_nm_r", 0) != 0) out[k] = v;
    }
    if (out.empty()) return out;
    int orig_n = 0;
    const auto nit0 = out.find("bots_nm_n");
    if (nit0 != out.end()) {
        try { orig_n = std::max(0, std::stoi(nit0->second)); } catch (...) { orig_n = 0; }
    }
    if (!installed_ffs.empty() && orig_n > 0) {
        std::vector<std::string> kept;
        kept.reserve(static_cast<size_t>(orig_n));
        for (int i = 0; i < orig_n; ++i) {
            const auto mit = out.find("bots_nm_m" + std::to_string(i));
            if (mit == out.end()) continue;
            const std::string id = ascii_lower(mit->second.substr(0, mit->second.find(' ')));
            if (installed_ffs.count(id) > 0) {
                kept.push_back(mit->second);
            }
        }
        if (!kept.empty()) {
            for (int i = 0; i < orig_n; ++i) {
                out.erase("bots_nm_m" + std::to_string(i));
            }
            for (size_t i = 0; i < kept.size(); ++i) {
                out["bots_nm_m" + std::to_string(i)] = kept[i];
            }
            out["bots_nm_n"] = std::to_string(kept.size());
        }
    }
    if (!custom_maps.empty()) {
        int n = 0;
        const auto nit = out.find("bots_nm_n");
        if (nit != out.end()) {
            try { n = std::max(0, std::stoi(nit->second)); } catch (...) { n = 0; }
        }
        std::set<std::string> existing_ids;
        for (int i = 0; i < n; ++i) {
            const auto mit = out.find("bots_nm_m" + std::to_string(i));
            if (mit == out.end()) continue;
            const std::string id = mit->second.substr(0, mit->second.find(' '));
            existing_ids.insert(ascii_lower(id));
        }
        for (const auto& cm : custom_maps) {
            if (!is_safe_map_name(cm)) continue;
            if (!existing_ids.insert(ascii_lower(cm)).second) continue;
            out["bots_nm_m" + std::to_string(n)] = cm + " " + format_custom_map_label(cm);
            ++n;
        }
        out["bots_nm_n"] = std::to_string(n);
    }
    std::vector<std::string> modes = {gametype + " " + gametype};  // a mode the list does not name shows its id
    for (size_t i = 0;; ++i) {
        const auto it = table.find("bots_nm_g" + std::to_string(i));
        if (it == table.end()) break;
        const std::string id = it->second.substr(0, it->second.find(' '));
        if (id == gametype) modes[0] = it->second;
        else if (mode_has_stock_rules(id)) modes.push_back(it->second);
    }
    out["bots_nm_g"] = std::to_string(modes.size());
    for (size_t i = 0; i < modes.size(); ++i) out["bots_nm_g" + std::to_string(i)] = modes[i];
    return out;
}

inline std::string render_session_cfg(const SessionRequest& req, bool has_tick = false,
                                      bool* clamped_fill = nullptr,
                                      const std::map<std::string, std::string>& nm_dvars = {},
                                      const fs::path& trace_dir = {}) {
    std::ostringstream ss;
    ss << kCfgHeader << "\n";
    ss << "set bots_main_firstIsHost \"1\"\n";
    ss << "set bots_manage_fill_kick \"1\"\n";
    ss << "set g_logSync \"1\"\n";
    if (!req.nonce.empty()) {
        ss << "set bw_ded_nonce \"" << sanitize_cfg_value(req.nonce) << "\"\n";
    }
    const auto dvars = sanitize_and_clamp_bot_dvars(req.bot_dvars, clamped_fill);
    if (dvars.find("bots_log_mirror") == dvars.end()) {
        ss << "set bots_log_mirror \"1\"\n";
    }
    if (req.playtest_feedback && !trace_dir.empty()) {
        const std::string clean_trace = sanitize_cfg_value(trace_dir.generic_string());
        ss << "set bots_debug_trace \"1\"\n";
        ss << "set bots_debug_trace_dir \"" << clean_trace << "\"\n";
        ss << "set bots_stuck_log \"1\"\n";
        ss << "set bots_stuck_log_dir \"" << clean_trace << "\"\n";
        ss << "set theater_active \"1\"\n";
        ss << "set cl_demo_enabled \"1\"\n";
    }
    // Default to 3 ms bot movement ticks when bottickfix.dll is staged (bots_step_ms defaults to 0/inert otherwise).
    if (has_tick) {
        if (dvars.find("bots_step_ms") == dvars.end()) {
            ss << "set bots_step_ms \"3\"\n";
        }
        if (dvars.find("bots_step_hook") == dvars.end()) {
            ss << "set bots_step_hook \"0\"\n";
        }
    }
    for (const auto& [k, v] : nm_dvars) {
        if (k.rfind("bots_nm_", 0) != 0 || !is_safe_dvar_name(k)) continue;
        ss << "set " << k << " \"" << sanitize_cfg_value(v) << "\"\n";
    }
    for (const auto& [k, v] : dvars) {
        if (k == "bots_main_firstIsHost" || k == "bots_manage_fill_kick") continue;
        if (req.playtest_feedback && (k == "bots_debug_trace" || k == "bots_debug_trace_dir" ||
                                      k == "bots_stuck_log" || k == "bots_stuck_log_dir" ||
                                      k == "theater_active" || k == "cl_demo_enabled")) continue;
        ss << "set " << k << " \"" << v << "\"\n";
    }
    if (!req.lobby_bots.empty()) {
        const size_t n = std::min<size_t>(req.lobby_bots.size(), 17);
        ss << "set bw_lobby_count \"" << n << "\"\n";
        for (size_t i = 0; i < n; ++i) {
            ss << "set bw_lobby_bot" << (i + 1) << " \"" << sanitize_cfg_value(req.lobby_bots[i]) << "\"\n";
        }
    }
    // Emit Match-1 seed/map/gt whenever lobby_seed != 0 (BOTH Auto -1 AND Locked 0..4,
    // so Spotlight/Heavy Theme/cast matches the lobby preview 100%).
    // Emit bw_lobby_chem_roll ONLY when Auto (-1) rolled a chemistry (0..4).
    if (req.lobby_seed != 0u) {
        const std::string cmap = !req.lobby_chem_map.empty()
                                 ? sanitize_cfg_value(req.lobby_chem_map)
                                 : sanitize_cfg_value(req.map_name);
        const std::string cgt = !req.lobby_chem_gt.empty()
                                ? sanitize_cfg_value(req.lobby_chem_gt)
                                : sanitize_cfg_value(req.gametype);
        ss << "set bw_lobby_seed \"" << req.lobby_seed << "\"\n";
        ss << "set bw_lobby_chem_map \"" << cmap << "\"\n";
        ss << "set bw_lobby_chem_gt \"" << cgt << "\"\n";
        if (req.lobby_chem_roll >= 0 && req.lobby_chem_roll < 5) {
            ss << "set bw_lobby_chem_roll \"" << req.lobby_chem_roll << "\"\n";
        }
    }
    ss << "set sv_maprotation \"dsr " << req.recipe_name << " map " << req.map_name << "\"\n";
    return ss.str();
}

// Exact port of botplay.py build_server_args + gameconsole.py build_dedicated_args (F3 verified).
inline bool build_server_args(const SessionLayout& l, const SessionRequest& req,
                              std::vector<std::string>* argv_out, std::string* err) {
    if (!is_allowed_port(req.port)) {
        if (err) *err = "disallowed port " + std::to_string(req.port);
        return false;
    }
    if (!is_safe_map_name(req.map_name)) {
        if (err) *err = "invalid map name: " + req.map_name;
        return false;
    }
    if (!is_safe_gametype(req.gametype)) {
        if (err) *err = "invalid gametype: " + req.gametype;
        return false;
    }
    if (!is_safe_recipe_name(req.recipe_name)) {
        if (err) *err = "invalid recipe name: " + req.recipe_name;
        return false;
    }
    if (!is_safe_fs_game(req.fs_game)) {
        if (err) *err = "invalid or unsafe fs_game mod folder: " + req.fs_game;
        return false;
    }
    if (!is_safe_sv_config(l.sv_config)) {
        if (err) *err = "invalid sv_config path: " + l.sv_config;
        return false;
    }
    const fs::path boot = l.root / "bin" / kPlutoniumGameExe;
    std::vector<std::string> a;
    a.push_back(boot.string());
    a.push_back("iw5mp");
    a.push_back(req.game_dir);
    a.push_back("-lan");
    a.push_back("-no-upnp");
    a.push_back("+set"); a.push_back("dedicated"); a.push_back("1");
    if (!req.fs_game.empty()) {
        a.push_back("+set"); a.push_back("fs_game"); a.push_back(req.fs_game);
    }
    a.push_back("+set"); a.push_back("net_ip"); a.push_back("127.0.0.1");
    a.push_back("+set"); a.push_back("net_port"); a.push_back(std::to_string(req.port));
    a.push_back("+set"); a.push_back("sv_hostname"); a.push_back("bwded");
    a.push_back("+set"); a.push_back("sv_maxclients"); a.push_back(std::to_string(kMaxClientsCap));
    a.push_back("+set"); a.push_back("g_log"); a.push_back(l.glog_name);
    if (req.gametype != "war") {
        a.push_back("+set"); a.push_back("g_gametype"); a.push_back(req.gametype);
    }
    a.push_back("+set"); a.push_back("bw_ded_rules"); a.push_back("1");  // for bwded.dll there: bwded_rules.hpp
    a.push_back("+set"); a.push_back("sv_config"); a.push_back(l.sv_config);
    a.push_back("+start_map_rotate");
    *argv_out = std::move(a);
    return true;
}

struct Manifest {
    int version = 1;
    std::string core_version;
    int min_map_data_version = 0;
    int map_data_version = 0;
    bool has_data_manifest = false;
    std::map<std::string, std::string> files;  // relative under plugins/bwded/ -> sha256 hex
    uint64_t total_bytes = 0;  // every listed file's size: at least what a session copies
};

inline constexpr uint64_t kDiskMarginBytes = 64ull * 1024 * 1024;
// Selftests only: the free bytes the disk check sees in place of the real disk's.
inline std::optional<uint64_t> g_test_free_bytes;

// The plain file name of a "data/<name>" entry, or "" when the entry is not one.
inline std::string data_entry_name(const std::string& rel) {
    if (rel.rfind("data/", 0) != 0) return {};
    const std::string name = rel.substr(5);
    if (name.empty() || name.size() > 96 || name.front() == '.' || name.back() == '.') return {};
    for (const char c : name) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-' && c != '.') return {};
    }
    return name;
}

inline bool is_safe_manifest_rel_path(const std::string& rel) {
    if (rel.empty() || rel.size() > 128) return false;
    if (rel.front() == '/' || rel.front() == '\\' || rel.back() == '/' || rel.back() == '\\') return false;
    if (rel.find("..") != std::string::npos) return false;
    if (rel.find('\\') != std::string::npos || rel.find(':') != std::string::npos) return false;
    if (rel.rfind("data/", 0) == 0) {
        return !data_entry_name(rel).empty();
    }
    if (rel.find('/') != std::string::npos) return false;
    if (rel.front() == '.' || rel.back() == '.') return false;
    for (const char c : rel) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-' && c != '.') return false;
    }
    return true;
}

// Every listed file is checked, whatever map the session starts on: a Next match pick can load any bundled map, and
// botnav looks for a map's files again at every level start. A missing or damaged file of
// any map refuses the session. A file that the manifest does not list (a map without .bvo1 or .nav) is not needed.
// Supports both legacy v1 single manifest.json and v2 dual-manifest (manifest.json + data_manifest.json).
inline bool load_and_verify_manifest(const SessionLayout& l, Manifest* out, std::string* err) {
    std::string text;
    if (!read_file_text(l.manifest, &text)) {
        if (err) *err = "missing manifest.json under plugins/bwded/";
        return false;
    }
    JsonVal j;
    if (!json_parse(text, &j) || j.type != JsonVal::kObj) {
        if (err) *err = "malformed manifest.json";
        return false;
    }
    const int mf_version = static_cast<int>(j.int_or("version", 1));
    if (mf_version != 1 && mf_version != 2) {
        if (err) *err = "unsupported manifest.json version: " + std::to_string(mf_version);
        return false;
    }
    const auto fit = j.obj.find("files");
    if (mf_version == 2 && (fit == j.obj.end() || fit->second.type != JsonVal::kObj)) {
        if (err) *err = "malformed manifest.json: missing files map";
        return false;
    }
    const auto& map_obj = (fit != j.obj.end() && fit->second.type == JsonVal::kObj)
                          ? fit->second.obj : j.obj;
    Manifest m;
    m.version = mf_version;
    m.core_version = j.str_or("core_version", "");
    m.min_map_data_version = static_cast<int>(j.int_or("min_map_data_version", 0));
    for (const auto& [rel, val] : map_obj) {
        if (val.type != JsonVal::kStr) {
            if (mf_version == 2) {
                if (err) *err = "malformed manifest.json hash for: " + rel;
                return false;
            }
            continue;
        }
        if (!is_safe_manifest_rel_path(rel)) {
            if (err) *err = "unsafe manifest path: " + rel;
            return false;
        }
        m.files[rel] = val.s;
    }
    // Required Core files in bundle
    for (const char* req_file : {"botnav.dll.bin", "botplay_adapter.gsc"}) {
        if (m.files.find(req_file) == m.files.end()) {
            if (err) *err = std::string("manifest missing required entry: ") + req_file;
            return false;
        }
    }

    // Dual-manifest (v2): merge plugins/bwded/data_manifest.json when present (required for v2).
    std::error_code dm_ec;
    const bool has_dm = !l.data_manifest.empty() && fs::is_regular_file(l.data_manifest, dm_ec);
    if (mf_version == 2 && !has_dm) {
        if (err) *err = "Map Data Pack missing - run Bot Warfare Reborn Updater to download map data.";
        return false;
    }
    if (has_dm) {
        std::string dm_text;
        if (!read_file_text(l.data_manifest, &dm_text)) {
            if (err) *err = "could not read data_manifest.json under plugins/bwded/";
            return false;
        }
        JsonVal dj;
        if (!json_parse(dm_text, &dj) || dj.type != JsonVal::kObj) {
            if (err) *err = "malformed data_manifest.json";
            return false;
        }
        const int dm_ver = static_cast<int>(dj.int_or("version", 1));
        if (dm_ver != 1) {
            if (err) *err = "unsupported data_manifest.json version: " + std::to_string(dm_ver);
            return false;
        }
        const auto dfit = dj.obj.find("files");
        if (dfit == dj.obj.end() || dfit->second.type != JsonVal::kObj) {
            if (err) *err = "malformed data_manifest.json: missing files map";
            return false;
        }
        m.has_data_manifest = true;
        m.map_data_version = static_cast<int>(dj.int_or("map_data_version", 0));
        if (m.min_map_data_version > 0 && m.map_data_version < m.min_map_data_version) {
            if (err) {
                *err = "Map Data Pack outdated (v" + std::to_string(m.map_data_version) +
                       ", requires v" + std::to_string(m.min_map_data_version) +
                       ") - run Bot Warfare Reborn Updater.";
            }
            return false;
        }
        for (const auto& [rel, val] : dfit->second.obj) {
            if (val.type != JsonVal::kStr || val.s.empty()) {
                if (err) *err = "malformed data_manifest.json hash for: " + rel;
                return false;
            }
            const bool allowed = (rel == "nextmatch.json") || !data_entry_name(rel).empty();
            if (!allowed || !is_safe_manifest_rel_path(rel)) {
                if (err) *err = "unsafe data_manifest path: " + rel;
                return false;
            }
            if (m.files.find(rel) != m.files.end()) {
                if (err) *err = "duplicate manifest entry in data_manifest.json: " + rel;
                return false;
            }
            m.files[rel] = val.s;
        }
    }

    // The text goes into the popup, so it is short and names the file.
    for (const auto& [rel, want_sha] : m.files) {
        const fs::path fp = l.bundle_dir / rel;
        std::error_code ec;
        if (!fs::is_regular_file(fp, ec)) {
            if (err) *err = "Missing file: " + rel;
            return false;
        }
        if (sha256_file(fp) != want_sha) {
            if (err) *err = "Damaged file: " + rel;
            return false;
        }
        const uint64_t size = fs::file_size(fp, ec);
        if (ec) {
            if (err) *err = "Could not read the size of " + rel;
            return false;
        }
        m.total_bytes += size;
    }
    *out = std::move(m);
    return true;
}

// Before anything is copied. "Needed" is rounded up and "free" down, so the two numbers never read as equal.
inline bool check_free_disk(const SessionLayout& l, const Manifest& m, std::string* err) {
    constexpr uint64_t kMB = 1024 * 1024;
    const uint64_t need = m.total_bytes + kDiskMarginBytes;
    uint64_t have = 0;
    if (g_test_free_bytes) {
        have = *g_test_free_bytes;
    } else {
        std::error_code ec;
        const fs::space_info space = fs::space(l.plugins, ec);
        if (ec) {
            if (err) *err = "Could not read the free disk space";
            return false;
        }
        have = space.available;
    }
    if (have >= need) return true;
    if (err) {
        *err = "Not enough disk space: " + std::to_string((need + kMB - 1) / kMB) + " MB needed, " +
               std::to_string(have / kMB) + " MB free";
    }
    return false;
}

inline bool preflight(const SessionLayout& l, const SessionRequest& req, Manifest* manifest_out,
                      std::string* err, bool check_port_free = true) {
    if (!is_allowed_port(req.port)) {
        if (err) *err = "port " + std::to_string(req.port) + " is not allowed";
        return false;
    }
    if (check_port_free && !is_udp_port_free(req.port)) {
        if (err) *err = "UDP port " + std::to_string(req.port) + " is already in use";
        return false;
    }
    if (!is_safe_map_name(req.map_name)) {
        if (err) *err = "invalid map name: " + req.map_name;
        return false;
    }
    if (!is_safe_gametype(req.gametype)) {
        if (err) *err = "invalid gametype: " + req.gametype;
        return false;
    }
    if (!is_safe_recipe_name(req.recipe_name)) {
        if (err) *err = "invalid recipe name: " + req.recipe_name;
        return false;
    }
    if (!is_safe_fs_game(req.fs_game)) {
        if (err) *err = "invalid or unsafe fs_game mod folder: " + req.fs_game;
        return false;
    }
    std::string qwhy;
    if (queue_holds(l, &qwhy)) {
        if (err) *err = qwhy;
        return false;
    }
    std::error_code ec;
    if (fs::exists(l.marker, ec)) {
        if (err) *err = "previous session marker plugins/bwded.session.json still present (sweep needed)";
        return false;
    }
    if (!fs::is_regular_file(l.pack, ec)) {
        if (err) *err = "Bot Warfare mod pack missing: storage/iw5/z_svr_bots.iwd";
        return false;
    }
    if (fs::exists(l.weapontime_measure, ec)) {
        if (err) *err = "weapontime_probe.on measurement switch present; refusing";
        return false;
    }
    for (const auto& t : owned_targets(l)) {
        if (fs::exists(t, ec)) {
            if (err) *err = "pre-existing file blocks staging: " + t.filename().string();
            return false;
        }
    }
    if (!load_and_verify_manifest(l, manifest_out, err)) return false;
    return check_free_disk(l, *manifest_out, err);
}

struct SessionMarker {
    int port = 0;
    std::string map_name;
    std::string recipe_name;
    std::string recipe_sha256;
    std::string fs_game;
    uint32_t host_pid = 0;
    uint64_t host_start_ft = 0;
    uint32_t server_pid = 0;
    uint64_t server_start_ft = 0;
    uint32_t game_pid = 0;
    bool has_tick = false;
    bool playtest_feedback = false;
    bool bots_txt_staged = false;
    bool bots_txt_existed = false;
    std::string bots_txt_orig_sha256;
    std::string bots_txt_gen_sha256;
    std::vector<std::string> steps;
};

inline bool write_marker(const SessionLayout& l, const SessionMarker& m) {
    JsonVal j = JsonVal::make_obj();
    j.obj["port"] = JsonVal::make_int(m.port);
    j.obj["map"] = JsonVal::make_str(m.map_name);
    j.obj["recipe"] = JsonVal::make_str(m.recipe_name);
    j.obj["recipe_sha256"] = JsonVal::make_str(m.recipe_sha256);
    j.obj["fs_game"] = JsonVal::make_str(m.fs_game);
    j.obj["host_pid"] = JsonVal::make_int(m.host_pid);
    j.obj["host_start_ft"] = JsonVal::make_int(static_cast<int64_t>(m.host_start_ft));
    j.obj["server_pid"] = JsonVal::make_int(m.server_pid);
    j.obj["server_start_ft"] = JsonVal::make_int(static_cast<int64_t>(m.server_start_ft));
    j.obj["game_pid"] = JsonVal::make_int(m.game_pid);
    j.obj["has_tick"] = JsonVal::make_bool(m.has_tick);
    j.obj["playtest_feedback"] = JsonVal::make_bool(m.playtest_feedback);
    j.obj["bots_txt_staged"] = JsonVal::make_bool(m.bots_txt_staged);
    j.obj["bots_txt_existed"] = JsonVal::make_bool(m.bots_txt_existed);
    j.obj["bots_txt_orig_sha256"] = JsonVal::make_str(m.bots_txt_orig_sha256);
    j.obj["bots_txt_gen_sha256"] = JsonVal::make_str(m.bots_txt_gen_sha256);
    JsonVal arr = JsonVal::make_arr();
    for (const auto& s : m.steps) arr.arr.push_back(JsonVal::make_str(s));
    j.obj["steps"] = std::move(arr);
    return write_file_atomic(l.marker, json_dump(j) + "\n");
}

inline bool read_marker(const fs::path& marker_path, SessionMarker* out) {
    std::string text;
    if (!read_file_text(marker_path, &text)) return false;
    JsonVal j;
    if (!json_parse(text, &j) || j.type != JsonVal::kObj) return false;
    SessionMarker m;
    m.port = static_cast<int>(j.int_or("port", 0));
    m.map_name = j.str_or("map", "");
    m.recipe_name = j.str_or("recipe", "");
    m.recipe_sha256 = j.str_or("recipe_sha256", "");
    m.fs_game = j.str_or("fs_game", "");
    m.host_pid = static_cast<uint32_t>(j.int_or("host_pid", 0));
    const int64_t hft = j.int_or("host_start_ft", 0);
    m.host_start_ft = hft > 0 ? static_cast<uint64_t>(hft) : 0;
    m.server_pid = static_cast<uint32_t>(j.int_or("server_pid", 0));
    const int64_t sft = j.int_or("server_start_ft", 0);
    m.server_start_ft = sft > 0 ? static_cast<uint64_t>(sft) : 0;
    m.game_pid = static_cast<uint32_t>(j.int_or("game_pid", 0));
    m.has_tick = j.bool_or("has_tick", false);
    m.playtest_feedback = j.bool_or("playtest_feedback", false);
    m.bots_txt_staged = j.bool_or("bots_txt_staged", false);
    m.bots_txt_existed = j.bool_or("bots_txt_existed", false);
    m.bots_txt_orig_sha256 = j.str_or("bots_txt_orig_sha256", "");
    m.bots_txt_gen_sha256 = j.str_or("bots_txt_gen_sha256", "");
    auto it = j.obj.find("steps");
    if (it != j.obj.end() && it->second.type == JsonVal::kArr) {
        for (const auto& s : it->second.arr) {
            if (s.type == JsonVal::kStr) m.steps.push_back(s.s);
        }
    }
    *out = std::move(m);
    return true;
}

// Marker-first staging in exact botplay.py order; adapter placed LAST (I17).
inline bool stage_session(const SessionLayout& l, const SessionRequest& req,
                          const Manifest& manifest, SessionMarker* marker, std::string* err) {
    std::error_code ec;
    marker->port = req.port;
    marker->map_name = req.map_name;
    marker->recipe_name = req.recipe_name;
    marker->fs_game = req.fs_game;
    marker->host_pid = GetCurrentProcessId();
    marker->host_start_ft = get_current_process_creation_ft();
    marker->game_pid = req.game_pid;
    marker->has_tick = manifest.files.find("bottickfix.dll.bin") != manifest.files.end() &&
                       fs::is_regular_file(l.bundle_dir / "bottickfix.dll.bin", ec);
    marker->playtest_feedback = req.playtest_feedback;

    // Record recipe hash if the shim wrote admin/<recipe>.dsr
    if (fs::is_regular_file(l.recipe, ec)) {
        marker->recipe_sha256 = sha256_file(l.recipe);
    }

    auto step = [&](const std::string& label) -> bool {
        marker->steps.push_back(label);
        return write_marker(l, *marker);
    };

    if (!write_marker(l, *marker)) {
        if (err) *err = "failed to write session marker";
        return false;
    }

    // 1. botnav.dll + switch
    fs::create_directories(l.plugins, ec);
    if (!fs::copy_file(l.bundle_dir / "botnav.dll.bin", l.dll, ec) || ec) {
        if (err) *err = "failed to copy botnav.dll: " + ec.message();
        return false;
    }
    step("placed botnav.dll");

    if (!write_file_atomic(l.nav_switch, "")) {
        if (err) *err = "failed to write botnav switch";
        return false;
    }
    step("placed botnav.on." + std::to_string(req.port));

    // 2. bottickfix.dll + switch (optional)
    if (marker->has_tick) {
        if (!fs::copy_file(l.bundle_dir / "bottickfix.dll.bin", l.tick_dll, ec) || ec) {
            if (err) *err = "failed to copy bottickfix.dll: " + ec.message();
            return false;
        }
        step("placed bottickfix.dll");
        fs::create_directories(l.tick_dir, ec);
        if (!write_file_atomic(l.tick_switch, "")) {
            if (err) *err = "failed to write bottickfix switch";
            return false;
        }
        step("placed bottickfix/on." + std::to_string(req.port));
    }

    // 3. Every bundled map's data and botchat.default.txt into plugins/botnav/, as plain copies. preflight has checked
    // each file's hash. They stay until take_out removes the whole folder, so a later map finds its own.
    // Core-owned botchat.default.txt lives at plugins/bwded/botchat.default.txt (v2), with backwards-compatible
    // fallback if a legacy v1 manifest lists data/botchat.default.txt.
    fs::create_directories(l.data_dir, ec);
    std::vector<std::string> data_names;
    bool has_data_botchat = false;
    for (const auto& entry : manifest.files) {
        const std::string name = data_entry_name(entry.first);
        if (!name.empty()) {
            data_names.push_back(name);
            if (name == "botchat.default.txt") has_data_botchat = true;
        }
    }
    const bool has_root_botchat = manifest.files.find("botchat.default.txt") != manifest.files.end();
    const size_t total_copy_count = data_names.size() + ((has_root_botchat && !has_data_botchat) ? 1u : 0u);
    step("placing " + std::to_string(total_copy_count) + " data files in botnav/");
    for (const auto& name : data_names) {
        if (!fs::copy_file(l.bundle_dir / "data" / name, l.data_dir / name, ec) || ec) {
            if (err) *err = "Could not copy data/" + name + (ec ? ": " + ec.message() : std::string());
            return false;
        }
    }
    if (has_root_botchat && !has_data_botchat) {
        if (!fs::copy_file(l.bundle_dir / "botchat.default.txt", l.data_dir / "botchat.default.txt", ec) || ec) {
            if (err) *err = "Could not copy botchat.default.txt" + (ec ? ": " + ec.message() : std::string());
            return false;
        }
    }
    step("placed " + std::to_string(total_copy_count) + " data files in botnav/");

    // 3b. peekstub switch inside plugins/botnav/ (removed automatically when botnav/ goes out)
    if (!write_file_atomic(l.peekstub_switch, "")) {
        if (err) *err = "failed to write botnav/peekstub.on." + std::to_string(req.port);
        return false;
    }
    step("placed botnav/" + l.peekstub_switch.filename().string());

    // 3c. Playtest feedback session trace folder (created before server launch so bots_debug_trace opens cleanly)
    if (req.playtest_feedback) {
        fs::remove_all(l.trace_dir, ec);
        ec.clear();
        fs::create_directories(l.trace_dir, ec);
        if (ec || !fs::is_directory(l.trace_dir, ec)) {
            if (err) *err = "failed to create playtest trace dir: " + ec.message();
            return false;
        }
        step("created playtest trace dir");
    }

    // 4. Session cfg under storage/iw5/bwded/session_<port>.cfg (server.cfg never touched)
    std::vector<fs::path> usermaps_dirs = {l.storage / "usermaps", l.root / "usermaps"};
    if (!req.game_dir.empty()) {
        usermaps_dirs.push_back(fs::path(req.game_dir) / "usermaps");
    }
    const std::vector<std::string> custom_maps = scan_usermaps(usermaps_dirs);
    const std::set<std::string> installed_ffs = req.game_dir.empty()
        ? std::set<std::string>{}
        : scan_installed_map_ffs(fs::path(req.game_dir), l.storage, usermaps_dirs);
    const auto nm_dvars = session_page_dvars(
        load_nextmatch_dvars(l.nextmatch_json), req.gametype, custom_maps, installed_ffs);
    const std::string cfg_text = render_session_cfg(
        req, marker->has_tick, nullptr, nm_dvars, req.playtest_feedback ? l.trace_dir : fs::path{});
    if (!write_file_atomic(l.cfg, cfg_text)) {
        if (err) *err = "failed to write session cfg";
        return false;
    }
    step("placed " + l.sv_config);

    // 4b. Lobby Roster: per-session bots.txt staging.
    // When req.lobby_bots is present, those exact names are placed FIRST in order so the
    // dedicated server spawns the identical lobby roster 1-for-1 (same names, levels, tiers).
    // Marker-first backup (bots.txt.bwded-bak) + SHA-256 verified atomic swap;
    // restored byte-identically on take_out() (normal stop or crash + --sweep).
    std::vector<std::string> lobby_names;
    {
        std::set<std::string> seen_lobby;
        for (const auto& raw_entry : req.lobby_bots) {
            const size_t bar = raw_entry.find('|');
            const std::string nm = (bar == std::string::npos) ? raw_entry : raw_entry.substr(0, bar);
            if (!is_valid_bot_name(nm)) continue;
            if (seen_lobby.insert(ascii_lower(nm)).second) {
                lobby_names.push_back(nm);
            }
        }
    }
    if (req.random_names || !lobby_names.empty()) {
        std::vector<std::string> owner_names;
        if (fs::is_regular_file(l.bots_txt, ec)) {
            std::string orig_raw;
            if (!read_file_text(l.bots_txt, &orig_raw)) {
                if (err) *err = "failed to read existing bots.txt";
                return false;
            }
            const std::string orig_sha = sha256_bytes(orig_raw.data(), orig_raw.size());
            if (orig_sha.empty()) {
                if (err) *err = "failed to hash existing bots.txt";
                return false;
            }
            owner_names = parse_bots_txt_lines(orig_raw);
            marker->bots_txt_existed = true;
            marker->bots_txt_orig_sha256 = orig_sha;
            if (!write_marker(l, *marker)) {
                if (err) *err = "failed to record bots.txt orig hash in marker";
                return false;
            }
            if (fs::exists(l.bots_txt_bak, ec)) {
                // A backup left by an older session: keep it under a unique name rather than refuse to start.
                const fs::path aside = unique_aside_path(l.bots_txt_bak);
                if (!MoveFileExW(l.bots_txt_bak.c_str(), aside.c_str(), MOVEFILE_WRITE_THROUGH)) {
                    if (err) *err = "failed to move old bots.txt backup aside";
                    return false;
                }
            }
            if (!fs::copy_file(l.bots_txt, l.bots_txt_bak, ec) || ec) {
                if (err) *err = "failed to back up bots.txt: " + ec.message();
                return false;
            }
            if (sha256_file(l.bots_txt_bak) != orig_sha) {
                if (err) *err = "bots.txt backup sha256 verification failed";
                return false;
            }
            step("backed up bots.txt");
        }
        std::vector<std::string> final_names;
        final_names.reserve(kStagedBotsTxtSize);
        std::set<std::string> used_lower;
        for (const auto& nm : lobby_names) {
            if (used_lower.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) {
                final_names.push_back(nm);
            }
        }
        int femboy_pct = -1;
        {
            auto fit = req.bot_dvars.find("bots_personality_femboy");
            if (fit != req.bot_dvars.end() && !fit->second.empty()) {
                try {
                    femboy_pct = std::clamp(std::stoi(fit->second), 0, 100);
                } catch (...) {
                    femboy_pct = -1;
                }
            }
        }
        // When lobby_names is non-empty, bwded.dll already rolled the single match femboy coin;
        // suppress femboy names in trailing padding lines so mid-match fill bumps never add a second femboy.
        const int pad_femboy_pct = lobby_names.empty() ? femboy_pct : 0;
        if (req.random_names) {
            const GeneratedRoster roster = generate_session_roster(
                kStagedBotsTxtSize, owner_names, req.owner_name_share_pct,
                make_session_seed(req.nonce), pad_femboy_pct);
            for (const auto& nm : roster.names) {
                if (final_names.size() >= kStagedBotsTxtSize) break;
                if (used_lower.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) {
                    final_names.push_back(nm);
                }
            }
        } else {
            const int femboy_fam = find_lean_family_idx("femboy");
            const int fpct = (pad_femboy_pct < 0) ? 10 : std::clamp(pad_femboy_pct, 0, 100);
            std::mt19937_64 pad_rng(make_session_seed(req.nonce) ^ 0x51525354ULL);
            const bool allow_pad_fem = (femboy_fam >= 0) && (fpct > 0) &&
                                       (static_cast<int>(pad_rng() % 100ULL) < fpct);
            bool pad_fem_used = false;
            std::vector<std::string> deferred_fem_owner;
            std::vector<std::string> non_fem_owner;
            for (const auto& nm : owner_names) {
                const bool is_fem = (femboy_fam >= 0 && classify_name_family(nm) == femboy_fam);
                if (!is_fem) non_fem_owner.push_back(nm);
                if (final_names.size() >= kStagedBotsTxtSize) continue;
                if (is_fem && (!allow_pad_fem || pad_fem_used)) {
                    deferred_fem_owner.push_back(nm);
                    continue;
                }
                if (used_lower.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) {
                    if (is_fem) pad_fem_used = true;
                    final_names.push_back(nm);
                }
            }
            if (final_names.size() < 18 && femboy_pct != 0) {
                for (const auto& nm : deferred_fem_owner) {
                    if (final_names.size() >= 18) break;
                    if (used_lower.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) {
                        final_names.push_back(nm);
                    }
                }
            }
            if (final_names.size() < 18) {
                const GeneratedRoster fill_roster = generate_session_roster(
                    kStagedBotsTxtSize, {}, 0, make_session_seed(req.nonce),
                    (allow_pad_fem && !pad_fem_used) ? 100 : 0);
                for (const auto& nm : fill_roster.names) {
                    if (final_names.size() >= kStagedBotsTxtSize) break;
                    if (used_lower.insert(dedup_name_key(nm, /*t4_mode=*/false)).second) {
                        final_names.push_back(nm);
                    }
                }
            }
            // Cycle shuffled non-femboy passes of custom owner_names up to kStagedBotsTxtSize (512)
            // so marathon sessions with kick/re-add never run off the end into bot0/bot1...
            if (final_names.size() < kStagedBotsTxtSize) {
                std::vector<std::string> cycle_pool = non_fem_owner;
                if (cycle_pool.empty()) {
                    for (const auto& nm : final_names) {
                        if (femboy_fam < 0 || classify_name_family(nm) != femboy_fam) {
                            cycle_pool.push_back(nm);
                        }
                    }
                }
                if (!cycle_pool.empty()) {
                    while (final_names.size() < kStagedBotsTxtSize) {
                        std::shuffle(cycle_pool.begin(), cycle_pool.end(), pad_rng);
                        for (const auto& nm : cycle_pool) {
                            if (final_names.size() >= kStagedBotsTxtSize) break;
                            final_names.push_back(nm);
                        }
                    }
                }
            }
        }
        if (final_names.size() < 18) {
            if (err) *err = "bot name generator produced fewer than 18 names";
            return false;
        }
        const std::string gen_text = render_bots_txt(final_names);
        const std::string gen_sha = sha256_bytes(gen_text.data(), gen_text.size());
        if (gen_sha.empty()) {
            if (err) *err = "failed to hash generated bots.txt";
            return false;
        }
        marker->bots_txt_staged = true;
        marker->bots_txt_gen_sha256 = gen_sha;
        if (!write_marker(l, *marker)) {
            if (err) *err = "failed to record generated bots.txt hash in marker";
            return false;
        }
        if (!write_file_atomic(l.bots_txt, gen_text)) {
            if (err) *err = "failed to write per-session bots.txt";
            return false;
        }
        if (sha256_file(l.bots_txt) != gen_sha) {
            if (err) *err = "per-session bots.txt sha256 verification failed";
            return false;
        }
        step("staged bots.txt");
    }

    // 4c. S4 end-of-match hold script (optional in legacy minimal test bundles, always in stage_bundle)
    const fs::path hold_src = l.bundle_dir / kHoldScriptName;
    if (fs::is_regular_file(hold_src, ec)) {
        fs::create_directories(l.hold_script.parent_path(), ec);
        if (!fs::copy_file(hold_src, l.hold_script, ec) || ec) {
            if (err) *err = "failed to copy hold script: " + ec.message();
            return false;
        }
        step("placed scripts/mp/" + std::string(kHoldScriptName));
    }

    // 5. Adapter LAST (I17: adapter without DLL breaks map loads)
    fs::create_directories(l.script.parent_path(), ec);
    if (!fs::copy_file(l.bundle_dir / kAdapterName, l.script, ec) || ec) {
        if (err) *err = "failed to copy adapter script: " + ec.message();
        return false;
    }
    step("placed scripts/mp/" + std::string(kAdapterName));
    return true;
}

inline bool hide_dlls(const SessionLayout& l, SessionMarker* marker, std::string* err) {
    auto hide_one = [&](const fs::path& src, const fs::path& dst, const char* label) -> bool {
        std::error_code ec;
        if (!fs::exists(src, ec)) return true;
        if (!MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            if (err) *err = std::string("failed to hide ") + label + " (err=" +
                            std::to_string(GetLastError()) + ")";
            return false;
        }
        marker->steps.push_back(std::string("hid ") + label);
        write_marker(l, *marker);
        return true;
    };
    bool ok = hide_one(l.dll, l.dll_held, "botnav.dll");
    if (marker->has_tick) {
        ok = hide_one(l.tick_dll, l.tick_dll_held, "bottickfix.dll") && ok;
    }
    return ok;
}

struct ReadyCheck {
    bool ready = false;
    std::string fatal;
    std::string waiting_for;
};

inline bool glog_has_initgame(const std::string& glog) {
    std::istringstream ss(glog);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t pos = 0;
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
        // Skip optional IW5 g_log timestamp ("0:00 " or "12:34 ")
        size_t t = pos;
        while (t < line.size() && std::isdigit(static_cast<unsigned char>(line[t]))) ++t;
        if (t > pos && t < line.size() && line[t] == ':') {
            ++t;
            size_t t2 = t;
            while (t2 < line.size() && std::isdigit(static_cast<unsigned char>(line[t2]))) ++t2;
            if (t2 > t && t2 < line.size() && line[t2] == ' ') {
                pos = t2 + 1;
            }
        }
        const std::string rest = line.substr(pos);
        if (rest == "InitGame" || rest.rfind("InitGame:", 0) == 0 || rest.rfind("InitGame ", 0) == 0) {
            return true;
        }
    }
    return false;
}

// Port of botplay.py gate_state() (2683-2707), matched to real IW5 g_log & botnav log lines.
// Real IW5 g_log emits "  0:00 InitGame" + "  0:00 Bot Warfare: weapon table ok, builtin registered at init"
// (no colon and no \mapname\...); botnav log confirms the loaded map name via poly map / map / brain lines.
// Custom usermap readiness rules:
//   * "poly map <map>: no file" is non-hanging server-ready (unbaked custom map boots with fallback + HUD notice).
//   * Sidecar REFUSED lines (.bnm1/.bvo1/.btz/.btc1/.bsk1) from usermaps/ are non-fatal when poly map loaded
//     (or on an unbaked custom map); bundled stock sidecar REFUSED lines remain fatal.
inline bool line_mentions_usermaps(const std::string& line) {
    const std::string low = ascii_lower(line);
    return low.find("usermaps/") != std::string::npos || low.find("usermaps\\") != std::string::npos;
}

inline ReadyCheck check_ready_logs(const std::string& botnav_log, const std::string& glog,
                                   const std::string& map_name) {
    ReadyCheck rc;
    bool saw_ready = false;
    bool saw_served = false;
    bool saw_map = false;
    bool saw_poly_loaded = false;
    bool saw_poly_no_file = false;
    std::string stock_sidecar_fatal;
    std::string usermap_sidecar_fatal;
    const std::string poly_pfx = "poly map " + map_name + ": loaded";
    const std::string poly_no_file_pfx = "poly map " + map_name + ": no file";
    const std::string nav_pfx = "map " + map_name + ": loaded";
    const std::string brain_pfx = "brain " + map_name + ": init";
    std::istringstream ss(botnav_log);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("state notarmed", 0) == 0 ||
            line.rfind("state notready", 0) == 0 ||
            line.rfind("map " + map_name + ": REFUSED", 0) == 0 ||
            line.rfind("poly map " + map_name + ": REFUSED", 0) == 0) {
            rc.fatal = line;
            return rc;
        }
        const bool is_sidecar_refused =
            line.rfind("eyes bvo1 " + map_name + ": REFUSED", 0) == 0 ||
            line.rfind("btz " + map_name + ": REFUSED", 0) == 0 ||
            line.rfind("btc1 " + map_name + ": REFUSED", 0) == 0 ||
            line.rfind("bsk1 " + map_name + ": REFUSED", 0) == 0 ||
            line.rfind("bnm1 " + map_name + ": REFUSED", 0) == 0 ||
            line.rfind("poly map " + map_name + ": bnm1 REFUSED", 0) == 0;
        if (is_sidecar_refused) {
            if (line_mentions_usermaps(line)) {
                if (usermap_sidecar_fatal.empty()) usermap_sidecar_fatal = line;
            } else {
                if (stock_sidecar_fatal.empty()) stock_sidecar_fatal = line;
            }
            continue;
        }
        if (line == "state ready") saw_ready = true;
        if (line == "state served") saw_served = true;
        if (line.rfind(poly_pfx, 0) == 0) {
            saw_poly_loaded = true;
            saw_map = true;
        } else if (line.rfind(poly_no_file_pfx, 0) == 0) {
            saw_poly_no_file = true;
            saw_map = true;
        } else if (line.rfind(nav_pfx, 0) == 0 || line.rfind(brain_pfx, 0) == 0) {
            saw_map = true;
        }
    }
    if (!stock_sidecar_fatal.empty()) {
        rc.fatal = stock_sidecar_fatal;
        return rc;
    }
    if (!usermap_sidecar_fatal.empty() && !saw_poly_loaded && !saw_poly_no_file) {
        rc.fatal = usermap_sidecar_fatal;
        return rc;
    }
    if (!saw_ready) {
        rc.waiting_for = "waiting for botnav state ready";
        return rc;
    }
    if (!saw_served) {
        rc.waiting_for = "waiting for botnav state served";
        return rc;
    }
    if (!saw_map) {
        rc.waiting_for = "waiting for botnav map load on " + map_name;
        return rc;
    }
    if (!glog_has_initgame(glog) || glog.find("Bot Warfare:") == std::string::npos) {
        rc.waiting_for = "waiting for server InitGame on " + map_name;
        return rc;
    }
    rc.ready = true;
    return rc;
}

inline bool remove_file_retry(const fs::path& p, int attempts = 10, int pause_ms = 200) {
    std::error_code ec;
    for (int i = 0; i < attempts; ++i) {
        if (!fs::exists(p, ec)) return true;
        if (DeleteFileW(p.c_str())) return true;
        if (i + 1 < attempts) std::this_thread::sleep_for(std::chrono::milliseconds(pause_ms));
    }
    return !fs::exists(p, ec);
}

// A refused session leaves no recipe behind. For START GAME the shim saves admin/bw_session_<port>.dsr, writes
// request.json and then starts the host, all in one click. Only a file that fits that goes: this exact name, no session
// marker that may own it, and written from 120 s before request.json to 5 s after it. Everything else stays. Returns
// what it did, for status.json.
inline std::string discard_refused_recipe(const SessionLayout& l, int port) {
    const std::string name = "bw_session_" + std::to_string(port);
    std::error_code ec;
    if (l.recipe.filename().string() != name + ".dsr" || !fs::is_regular_file(l.recipe, ec)) {
        return "no recipe of this session";
    }
    if (fs::exists(l.marker, ec)) {
        SessionMarker live;
        if (!read_marker(l.marker, &live) || live.recipe_name == name) {
            return "recipe kept: a session marker may own it";
        }
    }
    const auto made = fs::last_write_time(l.recipe, ec);
    if (ec) return "recipe kept: its time could not be read";
    const auto asked = fs::last_write_time(l.request_file, ec);
    if (ec) return "recipe kept: the request's time could not be read";
    if (made > asked + std::chrono::seconds(5) || made < asked - std::chrono::seconds(120)) {
        return "recipe kept: it was not written with this request";
    }
    return remove_file_retry(l.recipe) ? "recipe removed" : "could not remove the recipe";
}

struct TakeOutReport {
    std::vector<std::string> order;
    std::vector<std::string> errors;
    bool adapter_removed = true;
};

// True when request.json now belongs to a different, active (non-stop) session using the same recipe file.
// Prevents a still-closing older host from deleting the recipe the incoming session just saved.
inline bool request_has_newer_session_with_recipe(const fs::path& req_path,
                                                  const std::string& my_nonce,
                                                  const std::string& recipe_name) {
    if (recipe_name.empty()) return false;
    SessionRequest live_req;
    if (!parse_request_file(req_path, &live_req, nullptr)) return false;
    if (live_req.stop_requested) return false;
    if (live_req.nonce.empty()) return false;
    if (!my_nonce.empty() && live_req.nonce == my_nonce) return false;
    const std::string live_recipe = live_req.recipe_name.empty()
        ? ("bw_session_" + std::to_string(live_req.port))
        : live_req.recipe_name;
    return live_recipe == recipe_name;
}

// Reverse-order take-out (port of botplay.py take_out 2507-2628).
// Adapter is ALWAYS removed first; botnav.dll is NEVER removed if adapter removal fails (I17).
// Rule for every "not ours any more" case below: leave the file where it is, note it in rep.order, and do NOT count it
// as an error. An error keeps the marker, and a kept marker makes every later Start Game refuse, so a file we merely
// chose not to touch must never block the player forever (2026-12-19: the shim rewrites admin/<recipe>.dsr before the
// host sweeps, so a recipe hash mismatch after a crashed session was a permanent "sweep incomplete" brick).
// keep_recipe: the incoming session already saved its own rules under the same recipe name; leave that file alone.
inline TakeOutReport take_out(const SessionLayout& l, const SessionMarker& mark,
                              const fs::path& keep_dir, int attempts = 10, int pause_ms = 200,
                              bool keep_recipe = false, bool marker_unreadable = false,
                              const std::string& my_nonce = "") {
    TakeOutReport rep;
    std::error_code ec;

    // Moves a leftover bots.txt backup aside under a unique name, so the player's names are kept and the next
    // session can make its own backup.
    auto set_bak_aside = [&](const char* why) {
        const fs::path aside = unique_aside_path(l.bots_txt_bak);
        if (MoveFileExW(l.bots_txt_bak.c_str(), aside.c_str(), MOVEFILE_WRITE_THROUGH)) {
            rep.order.push_back(std::string(why) + "; kept old backup as " + aside.filename().string());
        } else {
            rep.errors.push_back(std::string(why) + "; could not move bots.txt.bwded-bak aside");
        }
    };

    auto remove_or_aside_cfg = [&](const fs::path& cfg_path, const std::string& label) {
        if (!fs::exists(cfg_path, ec)) return;
        std::string txt;
        bool read_ok = false;
        for (int i = 0; i < attempts; ++i) {
            if (read_file_text(cfg_path, &txt)) {
                read_ok = true;
                break;
            }
            if (!fs::exists(cfg_path, ec)) {
                read_ok = true;
                txt.clear();
                break;
            }
            if (i + 1 < attempts) std::this_thread::sleep_for(std::chrono::milliseconds(pause_ms));
        }
        if (!read_ok) {
            rep.errors.push_back("could not read " + label);
            return;
        }
        if (!fs::exists(cfg_path, ec)) return;
        if (txt.rfind(kCfgHeader, 0) == 0) {
            if (remove_file_retry(cfg_path, attempts, pause_ms))
                rep.order.push_back("removed " + label);
            else
                rep.errors.push_back("could not remove " + label);
        } else {
            // Not ours: preserve it under a unique name so it never blocks preflight on the next Start.
            const fs::path aside = unique_aside_path(cfg_path, "changed");
            if (MoveFileExW(cfg_path.c_str(), aside.c_str(), MOVEFILE_WRITE_THROUGH))
                rep.order.push_back("kept changed " + label + " as " + aside.filename().string());
            else
                rep.errors.push_back("could not move changed " + label + " aside");
        }
    };

    auto keep_copy = [&](const fs::path& src, const std::string& name) {
        if (keep_dir.empty()) return;
        fs::create_directories(keep_dir, ec);
        fs::copy_file(src, keep_dir / name, fs::copy_options::overwrite_existing, ec);
    };

    // 1. Adapter & S4 hold script FIRST
    if (fs::exists(l.script, ec)) {
        if (remove_file_retry(l.script, attempts, pause_ms)) {
            rep.order.push_back("removed " + std::string(kAdapterName));
        } else {
            rep.adapter_removed = false;
            rep.errors.push_back("could not remove " + std::string(kAdapterName));
        }
    }
    if (fs::exists(l.hold_script, ec)) {
        if (remove_file_retry(l.hold_script, attempts, pause_ms)) {
            rep.order.push_back("removed " + std::string(kHoldScriptName));
        } else {
            rep.errors.push_back("could not remove " + std::string(kHoldScriptName));
        }
    }

    // 2. Keep & remove botnav_*.log and bottickfix_*.log
    if (fs::is_directory(l.plugins, ec)) {
        for (const auto& entry : fs::directory_iterator(l.plugins, ec)) {
            const std::string fn = entry.path().filename().string();
            const bool is_nav_log = (fn.rfind("botnav_", 0) == 0 && fn.size() > 4 &&
                                     fn.substr(fn.size() - 4) == ".log");
            const bool is_tick_log = (fn.rfind("bottickfix_", 0) == 0 && fn.size() > 4 &&
                                      fn.substr(fn.size() - 4) == ".log");
            if (is_nav_log || is_tick_log) {
                keep_copy(entry.path(), fn);
                if (remove_file_retry(entry.path(), attempts, pause_ms)) {
                    rep.order.push_back("kept and removed " + fn);
                } else {
                    rep.errors.push_back("could not remove " + fn);
                }
            }
        }
    }

    // 3. Remove plugins/botnav/ and switch (plus any session-port switch when marker was unreadable)
    if (fs::exists(l.data_dir, ec)) {
        ec.clear();
        fs::remove_all(l.data_dir, ec);
        if (ec) rep.errors.push_back("could not remove plugins/botnav/: " + ec.message());
        else rep.order.push_back("removed plugins/botnav/");
    }
    if (fs::exists(l.nav_switch, ec)) {
        if (remove_file_retry(l.nav_switch, attempts, pause_ms))
            rep.order.push_back("removed " + l.nav_switch.filename().string());
        else
            rep.errors.push_back("could not remove " + l.nav_switch.filename().string());
    }
    if (marker_unreadable && fs::is_directory(l.plugins, ec)) {
        for (const auto& entry : fs::directory_iterator(l.plugins, ec)) {
            const std::string fn = entry.path().filename().string();
            if (fn.rfind("botnav.on.", 0) == 0 && is_session_port_str(fn.substr(10))) {
                if (remove_file_retry(entry.path(), attempts, pause_ms))
                    rep.order.push_back("removed " + fn);
                else
                    rep.errors.push_back("could not remove " + fn);
            }
        }
    }

    // 4. Remove bottickfix dir and DLLs
    if (fs::exists(l.tick_dir, ec)) {
        ec.clear();
        fs::remove_all(l.tick_dir, ec);
        if (ec) rep.errors.push_back("could not remove plugins/bottickfix/: " + ec.message());
        else rep.order.push_back("removed plugins/bottickfix/");
    }
    for (const auto& td : {l.tick_dll, l.tick_dll_held}) {
        if (fs::exists(td, ec)) {
            if (remove_file_retry(td, attempts, pause_ms))
                rep.order.push_back("removed " + td.filename().string());
            else
                rep.errors.push_back("could not remove " + td.filename().string());
        }
    }

    // 5. Remove session cfg only if header matches kCfgHeader (never touches server.cfg)
    remove_or_aside_cfg(l.cfg, l.sv_config);
    if (marker_unreadable && fs::is_directory(l.session_dir, ec)) {
        for (const auto& entry : fs::directory_iterator(l.session_dir, ec)) {
            const std::string fn = entry.path().filename().string();
            if (fn.rfind("session_", 0) == 0 && fn.size() > 12 &&
                fn.substr(fn.size() - 4) == ".cfg" &&
                is_session_port_str(fn.substr(8, fn.size() - 12))) {
                remove_or_aside_cfg(entry.path(), "bwded/" + fn);
            }
        }
    }

    // 6. Remove admin/<recipe>.dsr ONLY if sha256 matches marker.recipe_sha256
    const bool keep_recipe_now = keep_recipe ||
        (!my_nonce.empty() && !mark.recipe_name.empty() &&
         request_has_newer_session_with_recipe(l.request_file, my_nonce, mark.recipe_name));
    if (keep_recipe_now) {
        rep.order.push_back("kept admin/" + l.recipe.filename().string() + " (saved by the new session)");
    } else if (!mark.recipe_name.empty() && fs::exists(l.recipe, ec)) {
        const std::string got = sha256_file(l.recipe);
        if (!mark.recipe_sha256.empty() && got == mark.recipe_sha256) {
            if (remove_file_retry(l.recipe, attempts, pause_ms))
                rep.order.push_back("removed admin/" + l.recipe.filename().string());
            else
                rep.errors.push_back("could not remove admin/" + l.recipe.filename().string());
        } else {
            // Changed since staging (normally: the shim saved the next click's rules over it). Inert; leave it.
            rep.order.push_back("left admin/" + l.recipe.filename().string() + " in place (changed since staging)");
        }
    }

    // 6b. Restore the user's storage/iw5/bots.txt byte-identically (or remove if absent before)
    if (mark.bots_txt_staged || fs::exists(l.bots_txt_bak, ec)) {
        const bool cur_exists = fs::exists(l.bots_txt, ec);
        const std::string cur_sha = cur_exists ? sha256_file(l.bots_txt) : "";
        if (mark.bots_txt_existed) {
            if (cur_exists && !mark.bots_txt_orig_sha256.empty() && cur_sha == mark.bots_txt_orig_sha256) {
                // Crash happened before bots.txt was overwritten; original is already intact.
                if (fs::exists(l.bots_txt_bak, ec)) {
                    if (remove_file_retry(l.bots_txt_bak, attempts, pause_ms))
                        rep.order.push_back("removed redundant bots.txt.bwded-bak");
                    else
                        rep.errors.push_back("could not remove bots.txt.bwded-bak");
                }
            } else if (!cur_exists || (!mark.bots_txt_gen_sha256.empty() && cur_sha == mark.bots_txt_gen_sha256)) {
                if (!fs::is_regular_file(l.bots_txt_bak, ec)) {
                    rep.order.push_back("bots.txt.bwded-bak missing; nothing to restore");
                } else if (sha256_file(l.bots_txt_bak) != mark.bots_txt_orig_sha256) {
                    set_bak_aside("bots.txt.bwded-bak changed; bots.txt left as is");
                } else {
                    bool moved = false;
                    for (int i = 0; i < attempts; ++i) {
                        if (MoveFileExW(l.bots_txt_bak.c_str(), l.bots_txt.c_str(),
                                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                            moved = true;
                            break;
                        }
                        if (i + 1 < attempts) std::this_thread::sleep_for(std::chrono::milliseconds(pause_ms));
                    }
                    if (!moved) {
                        rep.errors.push_back("could not restore bots.txt from bots.txt.bwded-bak");
                    } else if (sha256_file(l.bots_txt) != mark.bots_txt_orig_sha256) {
                        rep.errors.push_back("restored bots.txt sha256 verification failed");
                    } else {
                        rep.order.push_back("restored owner bots.txt");
                    }
                }
            } else {
                // The player edited bots.txt since staging: keep his edit, and keep his old file beside it.
                if (fs::exists(l.bots_txt_bak, ec)) set_bak_aside("bots.txt edited since staging; left as is");
                else rep.order.push_back("bots.txt edited since staging; left as is");
            }
        } else if (mark.bots_txt_staged) {
            if (cur_exists) {
                if (!mark.bots_txt_gen_sha256.empty() && cur_sha == mark.bots_txt_gen_sha256) {
                    if (remove_file_retry(l.bots_txt, attempts, pause_ms))
                        rep.order.push_back("removed generated bots.txt");
                    else
                        rep.errors.push_back("could not remove generated bots.txt");
                } else {
                    rep.order.push_back("bots.txt edited since staging; left as is");
                }
            }
        } else if (fs::exists(l.bots_txt_bak, ec)) {
            // Leftover backup without marker metadata (e.g. unreadable marker): preserve aside so it never blocks.
            set_bak_aside("leftover bots.txt.bwded-bak without marker details");
        }
    }

    // 7. Keep server g_log if present (check both base storage/iw5/ and active fs_game folder)
    if (fs::is_regular_file(l.glog_path, ec)) {
        keep_copy(l.glog_path, l.glog_name);
        remove_file_retry(l.glog_path, attempts, pause_ms);
    }
    if (!l.mod_glog_path.empty() && l.mod_glog_path != l.glog_path && fs::is_regular_file(l.mod_glog_path, ec)) {
        keep_copy(l.mod_glog_path, "mod_" + l.glog_name);
        remove_file_retry(l.mod_glog_path, attempts, pause_ms);
    }
    if (fs::exists(l.trace_dir, ec)) {
        ec.clear();
        fs::remove_all(l.trace_dir, ec);
        if (!ec) rep.order.push_back("removed playtest trace dir");
    }

    // 8. Remove botnav.dll LAST -- ONLY if adapter is confirmed gone (I17!)
    if (!rep.adapter_removed) {
        rep.errors.push_back("adapter not removed; leaving botnav.dll in place (I17)");
        return rep;
    }
    for (const auto& nd : {l.dll, l.dll_held}) {
        if (fs::exists(nd, ec)) {
            if (remove_file_retry(nd, attempts, pause_ms))
                rep.order.push_back("removed " + nd.filename().string());
            else
                rep.errors.push_back("could not remove " + nd.filename().string());
        }
    }

    // 9. Remove (or set aside if unreadable) marker LAST, only if 0 errors
    if (rep.errors.empty() && fs::exists(l.marker, ec)) {
        if (marker_unreadable) {
            const fs::path aside = unique_aside_path(l.marker, "unreadable");
            if (MoveFileExW(l.marker.c_str(), aside.c_str(), MOVEFILE_WRITE_THROUGH))
                rep.order.push_back("moved unreadable marker aside as " + aside.filename().string());
            else
                rep.errors.push_back("could not move unreadable marker aside");
        } else {
            if (remove_file_retry(l.marker, attempts, pause_ms))
                rep.order.push_back("removed marker");
            else
                rep.errors.push_back("could not remove marker");
        }
    }
    return rep;
}

enum class SessionPidKind { kHost, kServer };

inline bool image_matches_session_kind(const std::string& img_lower, SessionPidKind kind) {
    if (img_lower.empty()) return false;
    if (kind == SessionPidKind::kHost) {
        return img_lower == "bwded-host.exe";
    }
    // Dedicated server is Plutonium/IW5 in production, or bwded-host.exe --fake-server in selftests.
    return is_plutonium_game_exe(img_lower) || img_lower == "bwded-host.exe";
}

// Opens a live process ONLY if it matches both the expected executable image AND exact creation
// time (or, for legacy markers without *_start_ft, existed when the marker was written).
// Keeping the returned HANDLE across wait/terminate eliminates Windows PID-recycling TOCTOU.
inline HANDLE open_verified_session_process(uint32_t pid, uint64_t expected_start_ft,
                                            const fs::path& marker_path, SessionPidKind kind,
                                            DWORD extra_access = 0) {
    if (pid == 0) return nullptr;
    const DWORD access = PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | extra_access;
    HANDLE h = OpenProcess(access, FALSE, pid);
    if (!h) return nullptr;
    bool ours = false;
    uint64_t proc_ft = 0;
    if (WaitForSingleObject(h, 0) == WAIT_TIMEOUT &&
        get_process_creation_ft(h, &proc_ft) &&
        image_matches_session_kind(get_process_image_basename_lower(h), kind)) {
        if (expected_start_ft != 0) {
            ours = (proc_ft == expected_start_ft);
        } else {
            WIN32_FILE_ATTRIBUTE_DATA fad = {};
            if (!marker_path.empty() && GetFileAttributesExW(marker_path.c_str(), GetFileExInfoStandard, &fad)) {
                ULARGE_INTEGER mw;
                mw.LowPart = fad.ftLastWriteTime.dwLowDateTime;
                mw.HighPart = fad.ftLastWriteTime.dwHighDateTime;
                ours = proc_ft <= mw.QuadPart + 10000000ULL;  // 1 s slack for legacy markers
            }
        }
    }
    if (!ours) {
        CloseHandle(h);
        return nullptr;
    }
    return h;
}

inline bool pid_is_from_session(uint32_t pid, const fs::path& marker_path,
                                uint64_t expected_start_ft = 0,
                                SessionPidKind kind = SessionPidKind::kHost) {
    HANDLE h = open_verified_session_process(pid, expected_start_ft, marker_path, kind, 0);
    if (!h) return false;
    CloseHandle(h);
    return true;
}

inline bool kill_verified_handle(HANDLE h, uint32_t wait_ms = 5000) {
    if (!h) return true;
    TerminateProcess(h, 0);
    return WaitForSingleObject(h, wait_ms) == WAIT_OBJECT_0;
}

// keep_recipe_name: the recipe the incoming session saved just before it started this sweep (run_session); a stale
// marker naming the same recipe must not delete or judge it.
inline bool sweep_root(const fs::path& root, std::string* summary, int attempts = 10,
                       int pause_ms = 200, const std::string& keep_recipe_name = "") {
    const fs::path marker_path = root / "plugins" / kMarkerName;
    std::error_code ec;
    if (!fs::exists(marker_path, ec)) {
        if (summary) *summary = "no marker present";
        return true;
    }
    SessionMarker m;
    bool marker_unreadable = false;
    if (!read_marker(marker_path, &m)) {
        // Keep the unreadable marker on disk until take_out succeeds with 0 errors, so retries still see it.
        marker_unreadable = true;
        m = SessionMarker{};
        m.port = kMinSessionPort;
    }
    if (m.host_pid != 0 && m.host_pid != GetCurrentProcessId() &&
        pid_is_from_session(m.host_pid, marker_path, m.host_start_ft, SessionPidKind::kHost)) {
        if (summary) *summary = "host pid " + std::to_string(m.host_pid) + " still alive; refusing sweep";
        return false;
    }
    const SessionLayout l = make_layout(root, m.port, m.map_name, m.recipe_name, m.fs_game);
    std::string qwhy;
    if (queue_holds(l, &qwhy)) {
        if (summary) *summary = "sweep refused: " + qwhy;
        return false;
    }
    if (m.server_pid != 0) {
        HANDLE srv_h = open_verified_session_process(
            m.server_pid, m.server_start_ft, marker_path, SessionPidKind::kServer, PROCESS_TERMINATE);
        if (srv_h) {
            kill_verified_handle(srv_h, 5000);
            CloseHandle(srv_h);
        }
    }
    try {
        const HostIniConfig host_cfg = read_host_ini_config(l.host_ini);
        if (!host_cfg.blackbox_keep_dir.empty()) {
            archive_blackbox_session(l, host_cfg.blackbox_keep_dir, m.map_name,
                                     "", kDefaultBlackboxKeepSessions, /*move_trace_files=*/true);
        }
    } catch (...) {
        // Never allow blackbox archival to block or brick swept session recovery.
    }
    const bool keep_recipe = !keep_recipe_name.empty() && m.recipe_name == keep_recipe_name;
    const TakeOutReport rep = take_out(l, m, l.logs_keep_root / "sweep", attempts, pause_ms,
                                       keep_recipe, marker_unreadable);
    if (!rep.errors.empty()) {
        if (summary) *summary = "sweep incomplete: " + rep.errors.front();
        return false;
    }
    if (summary) *summary = "sweep clean (" + std::to_string(rep.order.size()) + " steps)";
    return true;
}

}  // namespace bwded
