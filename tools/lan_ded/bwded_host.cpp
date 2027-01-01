// bwded-host.exe -- out-of-process LAN dedicated session host for Bot Warfare Reborn.
//
// Modes:
//   bwded-host.exe --root <plutonium_root> --session <port> [--game-pid <pid>]
//   bwded-host.exe --root <plutonium_root> --sweep
//   bwded-host.exe --selftest
//   bwded-host.exe --selftest-bundle <a COPY of a real plugins/bwded/>   (works on its own temp copy of that)
//
// Strictly windowless when spawned by bwded.dll (CREATE_NO_WINDOW); spawns the
// dedicated server hidden inside a kill-on-close Job Object.
#include "bwded_host_core.hpp"
#include "bwded_report.hpp"

#include <psapi.h>

#include <cstdio>
#include <iostream>

namespace {

using namespace bwded;

// Selftest-only fallback override for pack_playtest_report()'s output directory so
// selftest runs never write into or prune the real %LOCALAPPDATA%/BotWarfareReborn/reports dir.
fs::path g_selftest_reports_dir;

struct ScopedSelftestReportsDir {
    fs::path prev;
    explicit ScopedSelftestReportsDir(fs::path dir) : prev(std::move(g_selftest_reports_dir)) {
        g_selftest_reports_dir = std::move(dir);
    }
    ~ScopedSelftestReportsDir() {
        g_selftest_reports_dir = std::move(prev);
    }
};

std::string timestamp_dir() {
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04u%02u%02uT%02u%02u%02u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

void prune_old_log_dirs(const fs::path& keep_root, size_t max_keep = 5) {
    std::error_code ec;
    if (!fs::is_directory(keep_root, ec)) return;
    std::vector<fs::path> dirs;
    for (const auto& e : fs::directory_iterator(keep_root, ec)) {
        if (e.is_directory(ec)) dirs.push_back(e.path());
    }
    if (dirs.size() <= max_keep) return;
    std::sort(dirs.begin(), dirs.end());
    for (size_t i = 0; i + max_keep < dirs.size(); ++i) {
        fs::remove_all(dirs[i], ec);
    }
}

std::string read_session_glog(const SessionLayout& l) {
    std::string out;
    if (!l.mod_glog_path.empty() && read_file_text(l.mod_glog_path, &out) && !out.empty()) {
        return out;
    }
    read_file_text(l.glog_path, &out);
    return out;
}

std::string read_botnav_logs(const SessionLayout& l, uint32_t server_pid) {
    std::string out;
    const fs::path exact = l.plugins / ("botnav_" + std::to_string(server_pid) + ".log");
    if (read_file_text(exact, &out)) return out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(l.plugins, ec)) {
        const std::string fn = e.path().filename().string();
        if (fn.rfind("botnav_", 0) == 0 && fn.size() > 4 && fn.substr(fn.size() - 4) == ".log") {
            std::string part;
            if (read_file_text(e.path(), &part)) out += part + "\n";
        }
    }
    return out;
}

// Only for a failure before any server process of this session has run. The popup shows this text.
std::string no_server(const std::string& what) {
    return what + ". No server was started.";
}

// Ask the dedicated server to exit gracefully via console "quit" so botnav.dll flushes & closes
// .bbox.jsonl (final ~1 s + "end" summary) and .stuck.txt (32 KB buffer + "end" summary) cleanly.
// Falls back to kill_pid() if the server does not exit within graceful_wait_ms.
bool graceful_stop_server(uint32_t server_pid, uint32_t graceful_wait_ms = 2500,
                          uint32_t kill_wait_ms = 5000, bool* exited_gracefully = nullptr) {
    if (exited_gracefully) *exited_gracefully = false;
    if (server_pid == 0 || !pid_alive(server_pid)) {
        if (exited_gracefully) *exited_gracefully = true;
        return true;
    }
    char self_exe[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, self_exe, MAX_PATH) > 0 && graceful_wait_ms > 0) {
        uint32_t helper_pid = 0;
        std::string helper_err;
        const std::vector<std::string> helper_argv = {
            self_exe, "--send-quit", std::to_string(server_pid),
        };
        if (spawn_hidden(helper_argv, fs::path(), nullptr, &helper_pid, &helper_err)) {
            wait_pid_exit(helper_pid, 1500);
            if (wait_pid_exit(server_pid, graceful_wait_ms)) {
                if (exited_gracefully) *exited_gracefully = true;
                return true;
            }
        }
    }
    return kill_pid(server_pid, kill_wait_ms);
}

void log_host_problem(const SessionLayout& l, const std::string& msg) {
    try {
        std::error_code ec;
        fs::create_directories(l.logs_keep_root, ec);
        write_file_atomic(l.logs_keep_root / "last_start_problem.txt", timestamp_dir() + " " + msg + "\n");
    } catch (...) {
    }
}

void append_problem_log(const fs::path& log_path, const std::string& msg) {
    if (log_path.empty()) return;
    try {
        std::error_code ec;
        if (log_path.has_parent_path()) fs::create_directories(log_path.parent_path(), ec);
        std::ofstream out(log_path, std::ios::binary | std::ios::app);
        if (out) {
            out << timestamp_dir() << " " << msg << "\n";
        }
    } catch (...) {
    }
}

bool has_pending_report_jobs(const fs::path& pending_dir) {
    std::error_code ec;
    if (pending_dir.empty() || !fs::is_directory(pending_dir, ec)) return false;
    for (const auto& e : fs::directory_iterator(pending_dir, ec)) {
        if (!e.is_directory(ec)) continue;
        const std::string fn = e.path().filename().string();
        if (fn.rfind("job_", 0) == 0 && fs::is_regular_file(e.path() / "job.json", ec)) {
            return true;
        }
    }
    return false;
}

// Fast (<10 ms) pre-take_out handoff into storage/iw5/bwded/pending_reports/job_<stamp>_<port>_<pid>/.
// Commits job.json atomically LAST so incomplete folders are ignored on crash/reboot.
bool stage_pending_report_job(const SessionLayout& l,
                              const SessionRequest& req,
                              const HostIniConfig& host_cfg,
                              uint32_t server_pid,
                              fs::file_time_type session_start_ft,
                              const fs::path& effective_reports_dir,
                              std::string* err) {
    std::error_code ec;
    const std::string stamp = make_report_datestamp();
    const std::string base_name = "job_" + stamp + "_" + std::to_string(req.port) + "_" +
                                  std::to_string(GetCurrentProcessId());
    fs::path job_dir = l.pending_reports_dir / base_name;
    for (int suf = 2; fs::exists(job_dir, ec) && suf < 100; ++suf) {
        job_dir = l.pending_reports_dir / (base_name + "_" + std::to_string(suf));
    }
    fs::create_directories(job_dir, ec);
    if (ec || !fs::is_directory(job_dir, ec)) {
        if (err) *err = "could not create pending report job dir: " + ec.message();
        return false;
    }

    // 1. Snapshot small logs (~100-300 KB) so take_out() still keeps its own copy under bwded-logs/<ts>/.
    std::string glog_file;
    std::string mod_glog_file;
    std::string botnav_log_file;
    std::string demo_file;

    if (fs::is_regular_file(l.glog_path, ec)) {
        if (fs::copy_file(l.glog_path, job_dir / l.glog_name, fs::copy_options::overwrite_existing, ec) && !ec) {
            glog_file = l.glog_name;
        }
        ec.clear();
    }
    if (!l.mod_glog_path.empty() && l.mod_glog_path != l.glog_path && fs::is_regular_file(l.mod_glog_path, ec)) {
        const std::string mname = "mod_" + l.glog_name;
        if (fs::copy_file(l.mod_glog_path, job_dir / mname, fs::copy_options::overwrite_existing, ec) && !ec) {
            mod_glog_file = mname;
        }
        ec.clear();
    }
    const std::string nav_log = read_botnav_logs(l, server_pid);
    if (!nav_log.empty() && write_file_atomic(job_dir / "botnav.log", nav_log)) {
        botnav_log_file = "botnav.log";
    }
    if (req.playtest_feedback) {
        const fs::path demo = find_recent_theater_demo(l.storage, fs::path(req.game_dir), session_start_ft);
        if (!demo.empty() && fs::is_regular_file(demo, ec)) {
            const fs::path dst_demo = job_dir / "theater.demo";
            if (CreateHardLinkW(dst_demo.c_str(), demo.c_str(), nullptr)) {
                demo_file = "theater.demo";
            } else if (fs::copy_file(demo, dst_demo, fs::copy_options::overwrite_existing, ec) && !ec) {
                demo_file = "theater.demo";
            }
            ec.clear();
        }
    }

    // 2. O(1) same-volume MoveFileExW of trace_<port>/ -> job_dir/trace (WITHOUT pre-creating job_dir/trace).
    // Fallback on Defender/AV handle lock: create job_dir/trace and move each file with 5x50 ms retry + copy_file.
    bool moved_any_trace = false;
    if (fs::is_directory(l.trace_dir, ec)) {
        const fs::path dst_trace = job_dir / "trace";
        if (MoveFileExW(l.trace_dir.c_str(), dst_trace.c_str(), 0)) {
            moved_any_trace = true;
        } else {
            fs::create_directories(dst_trace, ec);
            ec.clear();
            for (const auto& fe : fs::directory_iterator(l.trace_dir, ec)) {
                if (!fe.is_regular_file(ec)) continue;
                if (move_or_copy_file_retry(fe.path(), dst_trace / fe.path().filename(),
                                            /*move_source=*/true, 5, 50)) {
                    moved_any_trace = true;
                }
            }
        }
    }

    if (!req.playtest_feedback && !moved_any_trace && glog_file.empty() && mod_glog_file.empty()) {
        fs::remove_all(job_dir, ec);
        return false;
    }

    // 3. Commit job.json atomically LAST.
    JsonVal j = JsonVal::make_obj();
    j.obj["version"] = JsonVal::make_int(1);
    j.obj["map_name"] = JsonVal::make_str(req.map_name);
    j.obj["gametype"] = JsonVal::make_str(req.gametype);
    j.obj["fs_game"] = JsonVal::make_str(req.fs_game);
    j.obj["date_stamp"] = JsonVal::make_str(stamp);
    j.obj["glog_name"] = JsonVal::make_str(l.glog_name);
    j.obj["glog_file"] = JsonVal::make_str(glog_file);
    j.obj["mod_glog_file"] = JsonVal::make_str(mod_glog_file);
    j.obj["botnav_log_file"] = JsonVal::make_str(botnav_log_file);
    j.obj["demo_file"] = JsonVal::make_str(demo_file);
    j.obj["playtest_feedback"] = JsonVal::make_bool(req.playtest_feedback);
    j.obj["blackbox_keep_dir"] = JsonVal::make_str(host_cfg.blackbox_keep_dir.string());
    j.obj["reports_dir"] = JsonVal::make_str(effective_reports_dir.string());
    JsonVal bd = JsonVal::make_obj();
    for (const auto& [k, v] : req.bot_dvars) {
        bd.obj[k] = JsonVal::make_str(v);
    }
    j.obj["bot_dvars"] = std::move(bd);

    if (!write_file_atomic(job_dir / "job.json", json_dump(j) + "\n")) {
        if (err) *err = "failed writing pending report job.json";
        return false;
    }
    return true;
}

// Spawn a %TEMP% self-copy worker (--drain-report-jobs) so plugins/bwded/bwded-host.exe is never locked
// while reports/blackboxes finish packing in the background.
bool spawn_temp_report_packer(const fs::path& pending_dir,
                              const fs::path& problem_log_path,
                              std::string* err) {
    char self_buf[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, self_buf, MAX_PATH) == 0) {
        if (err) *err = "GetModuleFileNameA failed";
        return false;
    }
    const fs::path self_exe(self_buf);
    std::error_code ec;
    const fs::path temp_dir = fs::temp_directory_path(ec);
    if (ec || temp_dir.empty()) {
        if (err) *err = "temp_directory_path failed";
        return false;
    }

    // Best-effort cleanup of stale numbered fallback copies when unlocked.
    for (const auto& e : fs::directory_iterator(temp_dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string fn = e.path().filename().string();
        if (fn.rfind("bwr-report-packer-", 0) == 0 && fn.size() > 4 &&
            fn.compare(fn.size() - 4, 4, ".exe") == 0) {
            std::error_code rm_ec;
            fs::remove(e.path(), rm_ec);
        }
    }
    ec.clear();

    fs::path target = temp_dir / "bwr-report-packer.exe";
    bool need_copy = true;
    if (fs::is_regular_file(target, ec)) {
        const uint64_t s1 = fs::file_size(self_exe, ec);
        const uint64_t s2 = fs::file_size(target, ec);
        if (!ec && s1 == s2 && sha256_file(self_exe) == sha256_file(target)) {
            need_copy = false;
        }
    }
    ec.clear();
    if (need_copy) {
        if (!fs::copy_file(self_exe, target, fs::copy_options::overwrite_existing, ec) || ec) {
            target = temp_dir / ("bwr-report-packer-" + std::to_string(GetCurrentProcessId()) + ".exe");
            ec.clear();
            if (!fs::copy_file(self_exe, target, fs::copy_options::overwrite_existing, ec) || ec) {
                if (err) *err = "could not copy bwded-host.exe to %TEMP%: " + ec.message();
                return false;
            }
        }
    }

    std::vector<std::string> argv = {
        target.string(),
        "--drain-report-jobs", pending_dir.string(),
    };
    if (!problem_log_path.empty()) {
        argv.push_back("--log-problem");
        argv.push_back(problem_log_path.string());
    }
    // CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | BELOW_NORMAL_PRIORITY_CLASS;
    // NO DETACHED_PROCESS (Win32 ignores CREATE_NO_WINDOW with it), NO kill-on-close Job Object.
    return spawn_hidden(argv, temp_dir, /*job_handle=*/nullptr, nullptr, err, BELOW_NORMAL_PRIORITY_CLASS);
}

int drain_report_jobs_dir(const fs::path& pending_dir,
                          const fs::path& problem_log_path,
                          bool use_mutex = true) {
    HANDLE mu = nullptr;
    bool holds_mutex = false;
    auto try_acquire_mutex = [&]() -> bool {
        if (!use_mutex) return true;
        if (!mu) {
            mu = CreateMutexW(nullptr, FALSE, L"Local\\BwrReportPackerMutex");
            if (!mu) return true;
        }
        const DWORD w = WaitForSingleObject(mu, 0);
        if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) {
            holds_mutex = true;
            return true;
        }
        return false;
    };
    auto release_mutex_now = [&]() {
        if (mu && holds_mutex) {
            ReleaseMutex(mu);
            holds_mutex = false;
        }
    };

    if (!try_acquire_mutex()) {
        if (mu) CloseHandle(mu);
        return 0;
    }

    struct MutexGuard {
        HANDLE* h = nullptr;
        bool* held = nullptr;
        ~MutexGuard() {
            if (h && *h) {
                if (held && *held) {
                    ReleaseMutex(*h);
                    *held = false;
                }
                CloseHandle(*h);
                *h = nullptr;
            }
        }
    } mutex_guard{&mu, &holds_mutex};

    std::error_code ec;
    if (pending_dir.empty() || !fs::is_directory(pending_dir, ec)) {
        return 0;
    }

    // Prune uncommitted orphan job_* folders (no job.json) older than 24 hours BEFORE draining.
    const auto cutoff = fs::file_time_type::clock::now() - std::chrono::hours(24);
    for (const auto& e : fs::directory_iterator(pending_dir, ec)) {
        if (!e.is_directory(ec)) continue;
        const std::string fn = e.path().filename().string();
        if (fn.rfind("job_", 0) != 0) continue;
        std::error_code jec, mtec;
        if (fs::is_regular_file(e.path() / "job.json", jec)) continue;
        const auto mt = e.last_write_time(mtec);
        if (!mtec && mt < cutoff) {
            std::error_code rm_ec;
            fs::remove_all(e.path(), rm_ec);
        }
    }
    ec.clear();

    auto find_next_job = [&]() -> fs::path {
        std::vector<std::pair<std::string, fs::path>> jobs;
        std::error_code dec;
        for (const auto& e : fs::directory_iterator(pending_dir, dec)) {
            if (!e.is_directory(dec)) continue;
            const std::string fn = e.path().filename().string();
            if (fn.rfind("job_", 0) == 0 && fs::is_regular_file(e.path() / "job.json", dec)) {
                jobs.emplace_back(fn, e.path());
            }
        }
        if (jobs.empty()) return {};
        std::sort(jobs.begin(), jobs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        return jobs.front().second;
    };

    while (true) {
        const fs::path job_dir = find_next_job();
        if (job_dir.empty()) {
            // Release mutex and re-check once so a job committed right as we exited is never stranded.
            release_mutex_now();
            if (has_pending_report_jobs(pending_dir) && try_acquire_mutex()) {
                continue;
            }
            break;
        }

        std::string raw;
        JsonVal j;
        if (!read_file_text(job_dir / "job.json", &raw) || !json_parse(raw, &j) || j.type != JsonVal::kObj) {
            append_problem_log(problem_log_path, "corrupt pending report job.json in " + job_dir.filename().string());
            fs::remove_all(job_dir, ec);
            continue;
        }

        const std::string map_name = j.str_or("map_name");
        const std::string gametype = j.str_or("gametype");
        const std::string fs_game = j.str_or("fs_game");
        const std::string date_stamp = j.str_or("date_stamp");
        const std::string glog_name = j.str_or("glog_name");
        const std::string glog_file = j.str_or("glog_file");
        const std::string mod_glog_file = j.str_or("mod_glog_file");
        const std::string botnav_log_file = j.str_or("botnav_log_file");
        const std::string demo_file = j.str_or("demo_file");
        const bool playtest_feedback = j.bool_or("playtest_feedback", false);
        const fs::path keep_dir = j.str_or("blackbox_keep_dir");
        const fs::path reports_dir = j.str_or("reports_dir");

        std::map<std::string, std::string> bot_dvars;
        if (auto it = j.obj.find("bot_dvars"); it != j.obj.end() && it->second.type == JsonVal::kObj) {
            for (const auto& [k, v] : it->second.obj) {
                if (v.type == JsonVal::kStr) bot_dvars[k] = v.s;
            }
        }

        std::vector<std::pair<fs::path, std::string>> glog_sources;
        if (!glog_file.empty() && fs::is_regular_file(job_dir / glog_file, ec)) {
            glog_sources.emplace_back(job_dir / glog_file, glog_name.empty() ? glog_file : glog_name);
        }
        ec.clear();
        if (!mod_glog_file.empty() && fs::is_regular_file(job_dir / mod_glog_file, ec)) {
            const std::string dst_n = glog_sources.empty()
                ? (glog_name.empty() ? mod_glog_file : glog_name)
                : mod_glog_file;
            glog_sources.emplace_back(job_dir / mod_glog_file, dst_n);
        }
        ec.clear();

        BlackboxArchiveResult arch;
        if (!keep_dir.empty()) {
            try {
                arch = archive_blackbox_from_sources(
                    job_dir / "trace", glog_sources, keep_dir, map_name,
                    date_stamp, kDefaultBlackboxKeepSessions, /*move_trace_files=*/true);
                if (!arch.error.empty()) {
                    append_problem_log(problem_log_path, "archive_blackbox_session failed: " + arch.error);
                }
            } catch (const std::exception& e) {
                append_problem_log(problem_log_path, std::string("archive_blackbox_session exception: ") + e.what());
            } catch (...) {
                append_problem_log(problem_log_path, "archive_blackbox_session exception: unknown");
            }
        }

        // Dynamically skip redundant .bbox.jsonl.gz ONLY when every expected trace archived cleanly.
        const bool all_archived = arch.archived && arch.all_traces_archived && arch.failed_files == 0;
        const bool want_full_gz = !all_archived;
        if (playtest_feedback) {
            try {
                PackReportOptions ropts;
                ropts.reports_dir = reports_dir;
                ropts.trace_dir = all_archived ? arch.session_dir : (job_dir / "trace");
                if (!demo_file.empty() && fs::is_regular_file(job_dir / demo_file, ec)) {
                    ropts.demo_path = job_dir / demo_file;
                }
                ec.clear();
                ropts.map_name = map_name;
                ropts.gametype = gametype;
                ropts.fs_game = fs_game;
                ropts.date_stamp = date_stamp;
                if (!mod_glog_file.empty()) read_file_text(job_dir / mod_glog_file, &ropts.glog_text);
                if (ropts.glog_text.empty() && !glog_file.empty()) read_file_text(job_dir / glog_file, &ropts.glog_text);
                if (!botnav_log_file.empty()) read_file_text(job_dir / botnav_log_file, &ropts.botnav_log_text);
                ropts.bot_dvars = std::move(bot_dvars);
                ropts.write_full_trace_gz = want_full_gz;

                const PackReportResult pr = pack_playtest_report(ropts);
                if (!pr.ok && !pr.error.empty()) {
                    append_problem_log(problem_log_path, "pack_playtest_report failed: " + pr.error);
                }
            } catch (const std::exception& e) {
                append_problem_log(problem_log_path, std::string("pack_playtest_report exception: ") + e.what());
            } catch (...) {
                append_problem_log(problem_log_path, "pack_playtest_report exception: unknown");
            }
        }

        bool removed = false;
        for (int attempt = 0; attempt < 5 && !removed; ++attempt) {
            ec.clear();
            fs::remove_all(job_dir, ec);
            if (!ec && !fs::exists(job_dir, ec)) {
                removed = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!removed) {
            append_problem_log(problem_log_path, "could not remove completed job dir " + job_dir.filename().string());
            MoveFileExW((job_dir / "job.json").c_str(), (job_dir / "job.done").c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }
    return 0;
}

// Cleans up first, so the popup's "failed" comes when the files are already out.
int fail_before_server(const SessionLayout& l, const SessionRequest& req, const SessionMarker& marker,
                       const char* stage, std::string what, bool claim_no_server = true) {
    const bool keep_rec = request_has_newer_session_with_recipe(l.request_file, req.nonce, marker.recipe_name);
    const TakeOutReport rep = take_out(l, marker, l.logs_keep_root / timestamp_dir(), 10, 200, keep_rec);
    if (!rep.errors.empty()) what += ". Cleanup problem: " + rep.errors.front();
    write_status(l, "failed", stage, claim_no_server ? no_server(what) : what, req.port, 0, req.nonce);
    return 1;
}

int run_session_body(const fs::path& root, int port, uint32_t cli_game_pid,
                     const std::vector<std::string>* test_server_argv, std::string* active_nonce_out = nullptr,
                     const fs::path& test_reports_dir = {}) {
    // Load request.json from storage/iw5/bwded/request.json
    const fs::path req_path = root / "storage" / "iw5" / "bwded" / "request.json";
    SessionRequest req;
    std::string err;
    if (!parse_request_file(req_path, &req, &err)) {
        const SessionLayout fallback = make_layout(root, port, "mp_dome", "bw_session_" + std::to_string(port));
        write_status(fallback, "failed", "Request error", no_server(err), port, 0);
        return 1;
    }
    if (active_nonce_out) *active_nonce_out = req.nonce;
    if (port > 0) req.port = port;
    if (cli_game_pid != 0) req.game_pid = cli_game_pid;
    if (req.recipe_name.empty()) {
        req.recipe_name = "bw_session_" + std::to_string(req.port);
    }

    const SessionLayout l = make_layout(root, req.port, req.map_name, req.recipe_name, req.fs_game);
    const HostIniConfig host_cfg = read_host_ini_config(l.host_ini);
    apply_host_ini_overrides(host_cfg, &req);
    write_status(l, "staging", "Checking session files...", "", req.port, 0, req.nonce);

    // Sweep any stale marker first - automatically, the player never cleans up by hand. If the last match's helper is
    // still closing (packing a playtest report, waiting for its server), give it 30 s on a single verified handle
    // (image name + creation time, zero PID-recycling TOCTOU), then end it: its kill-on-close job takes its server too.
    if (fs::exists(l.marker)) {
        SessionMarker old;
        if (read_marker(l.marker, &old) && old.host_pid != 0 && old.host_pid != GetCurrentProcessId()) {
            HANDLE old_h = open_verified_session_process(
                old.host_pid, old.host_start_ft, l.marker, SessionPidKind::kHost, PROCESS_TERMINATE);
            if (old_h) {
                write_status(l, "staging", "Waiting for the last bot match to close...", "", req.port, 0, req.nonce);
                const auto wait_until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
                while (WaitForSingleObject(old_h, 0) == WAIT_TIMEOUT &&
                       std::chrono::steady_clock::now() < wait_until) {
                    SessionRequest live_req;
                    if (parse_request_file(req_path, &live_req, nullptr) && request_stops_session(live_req, req.nonce)) {
                        CloseHandle(old_h);
                        write_status(l, "failed", "Cancelled", no_server("cancelled by user"), req.port, 0, req.nonce);
                        return 1;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                if (WaitForSingleObject(old_h, 0) == WAIT_TIMEOUT) {
                    kill_verified_handle(old_h, 5000);
                }
                CloseHandle(old_h);
            }
        }
    }
    if (fs::exists(l.marker)) {
        // A few passes: a file can stay locked for a moment (server exiting, antivirus scan).
        std::string sweep_msg;
        bool swept = false;
        for (int pass = 0; pass < 3 && !swept; ++pass) {
            if (pass > 0) std::this_thread::sleep_for(std::chrono::seconds(1));
            swept = sweep_root(root, &sweep_msg, 10, 200, req.recipe_name);
        }
        if (!swept) {
            // The popup is for the player. The technical reason goes to a file for bug reports.
            log_host_problem(l, sweep_msg);
            write_status(l, "failed", "Previous session still active",
                         "The last bot match is still closing. Press Start again in a few seconds",
                         req.port, 0, req.nonce);
            return 1;
        }
    }

    Manifest manifest;
    if (!preflight(l, req, &manifest, &err)) {
        // Nothing has been placed yet, so there is nothing to take out but the recipe saved for this session.
        const std::string recipe_note = discard_refused_recipe(l, req.port);
        if (recipe_note == "could not remove the recipe") err += ". Cleanup problem: " + recipe_note;
        write_status(l, "failed", "Preflight refused (" + recipe_note + ")", no_server(err), req.port, 0, req.nonce);
        return 1;
    }

    SessionMarker marker;
    if (!stage_session(l, req, manifest, &marker, &err)) {
        return fail_before_server(l, req, marker, "Staging failed", err);
    }

    std::vector<std::string> argv;
    if (test_server_argv) {
        argv = *test_server_argv;
    } else if (!build_server_args(l, req, &argv, &err)) {
        return fail_before_server(l, req, marker, "Bad server arguments", err);
    }

    write_status(l, "booting", "Starting dedicated server...", "", req.port, 0, req.nonce);
    const auto session_start_ft = fs::file_time_type::clock::now();
    HANDLE job = create_kill_on_close_job();
    uint32_t server_pid = 0;
    if (!spawn_hidden(argv, root, job, &server_pid, &err)) {
        if (job) CloseHandle(job);
        // After a failed job assignment the process existed, suspended, and was told to end: no claim about it.
        const bool never_created = err.rfind("CreateProcessA failed", 0) == 0 || err == "empty argv";
        return fail_before_server(l, req, marker, "Could not start server", err, never_created);
    }
    marker.server_pid = server_pid;
    marker.server_start_ft = get_pid_creation_ft(server_pid);
    marker.steps.push_back("spawned server pid " + std::to_string(server_pid));
    write_marker(l, marker);

    // Wait up to 90 s for botnav ready+served+map and InitGame on the asked map
    write_status(l, "loading", "Loading " + req.map_name + "...", "", req.port, server_pid, req.nonce);
    bool booted = false;
    bool hid = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    while (std::chrono::steady_clock::now() < deadline) {
        if (!pid_alive(server_pid)) {
            err = "dedicated server exited during boot";
            break;
        }
        if (req.game_pid != 0 && !pid_alive(req.game_pid)) {
            err = "game process exited during boot";
            break;
        }
        // Check stop signal (or newer session nonce) in request.json
        SessionRequest live_req;
        if (parse_request_file(req_path, &live_req, nullptr) && request_stops_session(live_req, req.nonce)) {
            err = live_req.stop_requested ? "cancelled by user" : "superseded by newer session";
            break;
        }

        const std::string nav_log = read_botnav_logs(l, server_pid);
        const std::string glog = read_session_glog(l);
        const ReadyCheck rc = check_ready_logs(nav_log, glog, req.map_name);
        if (!rc.fatal.empty()) {
            err = "plugin refused: " + rc.fatal;
            break;
        }
        if (rc.ready) {
            std::string hide_err;
            hid = hide_dlls(l, &marker, &hide_err);
            (void)hid;
            booted = true;
            break;
        }
        write_status(l, "loading", rc.waiting_for, "", req.port, server_pid, req.nonce);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (!booted) {
        if (err.empty()) err = "server boot timed out after 90 s";
        write_status(l, "stopping", "Stopping bot server...", "", req.port, server_pid, req.nonce);
        kill_pid(server_pid, 5000);
        if (job) CloseHandle(job);
        if (!host_cfg.blackbox_keep_dir.empty()) {
            try {
                archive_blackbox_session(l, host_cfg.blackbox_keep_dir, req.map_name,
                                         "", kDefaultBlackboxKeepSessions, /*move_trace_files=*/true);
            } catch (const std::exception& e) {
                log_host_problem(l, std::string("archive_blackbox_session failed: ") + e.what());
            } catch (...) {
                log_host_problem(l, "archive_blackbox_session failed: unknown exception");
            }
        }
        const bool keep_rec = request_has_newer_session_with_recipe(req_path, req.nonce, marker.recipe_name);
        take_out(l, marker, l.logs_keep_root / timestamp_dir(), 10, 200, keep_rec, false, req.nonce);
        prune_old_log_dirs(l.logs_keep_root);
        // Report "failed" AFTER take_out() completes so the shim never sees "failed" while staged files remain.
        write_status(l, "failed", "Server boot failed", err, req.port, 0, req.nonce);
        return 1;
    }

    write_status(l, "ready", "Joining local bot server...", "", req.port, server_pid, req.nonce);

    // Watch server pid, game pid, and stop request (100 ms poll for fast <5 s teardown)
    bool server_crashed_midmatch = false;
    while (true) {
        SessionRequest live_req;
        if (parse_request_file(req_path, &live_req, nullptr) && request_stops_session(live_req, req.nonce)) break;
        if (req.game_pid != 0 && !pid_alive(req.game_pid)) break;
        if (!pid_alive(server_pid)) {
            server_crashed_midmatch = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    write_status(l, "stopping", "Stopping bot server...", "", req.port, server_pid, req.nonce);
    if (!server_crashed_midmatch) {
        graceful_stop_server(server_pid, 2500, 5000);
    } else {
        kill_pid(server_pid, 5000);
    }
    if (job) CloseHandle(job);

    // Fast (<10 ms) handoff into pending_reports/ so take_out() releases plugins/bwded.session.json immediately
    // and heavy blackbox archival + playtest report packing run asynchronously in %TEMP%/bwr-report-packer.exe.
    const fs::path effective_reports_dir = !test_reports_dir.empty() ? test_reports_dir
                                         : !host_cfg.reports_dir.empty() ? host_cfg.reports_dir
                                         : g_selftest_reports_dir;
    bool staged_report_job = false;
    if (req.playtest_feedback || !host_cfg.blackbox_keep_dir.empty()) {
        try {
            std::string handoff_err;
            staged_report_job = stage_pending_report_job(
                l, req, host_cfg, server_pid, session_start_ft, effective_reports_dir, &handoff_err);
            if (!staged_report_job && !handoff_err.empty()) {
                log_host_problem(l, "stage_pending_report_job failed: " + handoff_err);
            }
        } catch (const std::exception& e) {
            log_host_problem(l, std::string("stage_pending_report_job exception: ") + e.what());
        } catch (...) {
            log_host_problem(l, "stage_pending_report_job exception: unknown");
        }
    }

    const bool keep_rec = request_has_newer_session_with_recipe(req_path, req.nonce, marker.recipe_name);
    const TakeOutReport rep = take_out(l, marker, l.logs_keep_root / timestamp_dir(), 10, 200,
                                       keep_rec, false, req.nonce);
    prune_old_log_dirs(l.logs_keep_root);

    if (staged_report_job || has_pending_report_jobs(l.pending_reports_dir)) {
        try {
            std::string spawn_err;
            if (!spawn_temp_report_packer(l.pending_reports_dir,
                                          l.logs_keep_root / "last_report_problem.txt",
                                          &spawn_err)) {
                log_host_problem(l, "spawn_temp_report_packer failed: " + spawn_err);
            }
        } catch (const std::exception& e) {
            log_host_problem(l, std::string("spawn_temp_report_packer exception: ") + e.what());
        } catch (...) {
            log_host_problem(l, "spawn_temp_report_packer exception: unknown");
        }
    }

    if (!rep.errors.empty()) {
        write_status(l, "failed", "Cleanup had errors", rep.errors.front(), req.port, 0, req.nonce);
        return 1;
    }
    if (server_crashed_midmatch) {
        write_status(l, "failed", "Bot server stopped unexpectedly",
                     "Dedicated server exited unexpectedly mid-match", req.port, 0, req.nonce);
        return 1;
    }
    write_status(l, "clean", "Session cleaned up", "", req.port, 0, req.nonce);
    return 0;
}

// Last line of defence: whatever throws inside a session, the staged files still come out (sweep_root accepts this
// process's own marker) and the popup gets a plain answer instead of a stuck "Starting...".
int run_session(const fs::path& root, int port, uint32_t cli_game_pid,
                const std::vector<std::string>* test_server_argv = nullptr,
                const fs::path& test_reports_dir = {}) {
    std::string what;
    std::string my_nonce;
    try {
        return run_session_body(root, port, cli_game_pid, test_server_argv, &my_nonce, test_reports_dir);
    } catch (const std::exception& e) {
        what = e.what();
    } catch (...) {
        what = "unknown exception";
    }
    const fs::path req_path = root / "storage" / "iw5" / "bwded" / "request.json";
    SessionRequest live_req;
    const bool has_live_req = parse_request_file(req_path, &live_req, nullptr);
    const bool newer_active = has_live_req && !live_req.stop_requested && !live_req.nonce.empty() &&
                              !my_nonce.empty() && live_req.nonce != my_nonce;
    const std::string keep_recipe_name = newer_active
        ? (live_req.recipe_name.empty() ? ("bw_session_" + std::to_string(live_req.port)) : live_req.recipe_name)
        : std::string();

    bool swept = false;
    std::string sweep_msg;
    try {
        swept = sweep_root(root, &sweep_msg, 10, 200, keep_recipe_name);
    } catch (...) {
        sweep_msg = "sweep threw";
    }
    try {
        const int p = port > 0 ? port : live_req.port;
        const SessionLayout l = make_layout(root, p, live_req.map_name.empty() ? "mp_dome" : live_req.map_name,
                                            "bw_session_" + std::to_string(p), live_req.fs_game);
        log_host_problem(l, "host exception: " + what + "; " + sweep_msg);
        if (!newer_active) {
            const std::string msg = swept
                ? "The bot server helper hit an error and cleaned up. Press Start again"
                : "The bot server helper hit an error. Press Start again in a few seconds";
            write_status(l, "failed", "Bot server helper error", msg, p, 0,
                         my_nonce.empty() ? live_req.nonce : my_nonce);
        }
    } catch (...) {
    }
    return 1;
}

int run_fake_server(int sleep_ms, const fs::path& ready_root, int port, const std::string& map_name,
                    const fs::path& quit_flush_dir = {}, bool ignore_quit = false) {
    const uint32_t me = GetCurrentProcessId();
    fs::path bbox_path;
    fs::path stuck_path;
    if (!ready_root.empty() && port > 0 && !map_name.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        const fs::path nav_log = ready_root / "plugins" / ("botnav_" + std::to_string(me) + ".log");
        const fs::path glog = ready_root / "storage" / "iw5" / ("bwded_" + std::to_string(port) + ".log");
        write_file_atomic(nav_log,
            "state ready\n"
            "state served\n"
            "poly map " + map_name + ": loaded [fake]\n"
            "map " + map_name + ": loaded [fake]\n");
        write_file_atomic(glog,
            "  0:00 ------------------------------------------------------------\n"
            "  0:00 InitGame\n"
            "  0:00 Bot Warfare: weapon table ok, builtin registered at init\n");
    }
    if (!quit_flush_dir.empty() && !map_name.empty()) {
        std::error_code ec;
        fs::create_directories(quit_flush_dir, ec);
        bbox_path = quit_flush_dir / (map_name + "-" + std::to_string(me) + "-1-001.bbox.jsonl");
        stuck_path = quit_flush_dir / (map_name + "-" + std::to_string(me) + "-1.stuck.txt");
        // Simulate un-flushed 32 KB stuck-log buffer (0 bytes on disk) + open blackbox without closing "end" line.
        write_file_atomic(stuck_path, "");
        write_file_atomic(bbox_path, "{\"type\":\"head\",\"seq\":1,\"map\":\"" + map_name + "\"}\n");
    }
    if (sleep_ms > 0) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(sleep_ms);
        HANDLE conin = ignore_quit ? INVALID_HANDLE_VALUE
                                   : CreateFileW(L"CONIN$", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                 nullptr, OPEN_EXISTING, 0, nullptr);
        std::string line_buf;
        while (std::chrono::steady_clock::now() < deadline) {
            if (conin != INVALID_HANDLE_VALUE) {
                DWORD avail = 0;
                if (GetNumberOfConsoleInputEvents(conin, &avail) && avail > 0) {
                    INPUT_RECORD rec = {};
                    DWORD got = 0;
                    if (ReadConsoleInputW(conin, &rec, 1, &got) && got == 1 &&
                        rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown) {
                        const wchar_t ch = rec.Event.KeyEvent.uChar.UnicodeChar;
                        if (ch == L'\r' || ch == L'\n') {
                            if (line_buf == "quit") {
                                if (!stuck_path.empty()) {
                                    write_file_atomic(stuck_path,
                                        "columns begin version map\n"
                                        "begin 1 " + map_name + "\n"
                                        "end game-shutdown 5000 2 1 0 0 0 0 0 0 0 0 0 0 0 0\n");
                                }
                                if (!bbox_path.empty()) {
                                    write_file_atomic(bbox_path,
                                        "{\"type\":\"head\",\"seq\":1,\"map\":\"" + map_name + "\"}\n"
                                        "{\"type\":\"end\",\"seq\":2,\"why\":\"game-shutdown\",\"last\":1}\n");
                                }
                                CloseHandle(conin);
                                return 0;
                            }
                            line_buf.clear();
                        } else if (ch >= 0x20 && ch < 0x7f) {
                            line_buf.push_back(static_cast<char>(ch));
                        }
                    }
                    continue;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (conin != INVALID_HANDLE_VALUE) CloseHandle(conin);
    }
    return 0;
}

// ------------------------------------------------------------------ --selftest

// Every regular file under `root`, as relative path -> sha256.
std::map<std::string, std::string> tree_hashes(const fs::path& root) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (it->is_regular_file()) out[fs::relative(it->path(), root).generic_string()] = sha256_file(it->path());
    }
    if (ec) out["<unreadable: " + ec.message() + ">"] = "";
    return out;
}

// What differs between two trees, or "" when they are the same.
std::string tree_difference(const std::map<std::string, std::string>& want,
                            const std::map<std::string, std::string>& got) {
    std::string out;
    for (const auto& [name, sha] : want) {
        const auto it = got.find(name);
        if (it == got.end()) out += " missing:" + name;
        else if (it->second != sha) out += " changed:" + name;
    }
    for (const auto& entry : got) {
        if (want.find(entry.first) == want.end()) out += " extra:" + entry.first;
    }
    return out;
}

// The shim's order: the recipe first, then request.json.
void write_click(const fs::path& root, int port, const std::string& map, const std::string& nonce, bool stop) {
    JsonVal j = JsonVal::make_obj();
    j.obj["port"] = JsonVal::make_int(port);
    j.obj["map"] = JsonVal::make_str(map);
    j.obj["gametype"] = JsonVal::make_str("dom");
    j.obj["recipe"] = JsonVal::make_str("bw_session_" + std::to_string(port));
    j.obj["game_dir"] = JsonVal::make_str("C:/game/iw5");
    j.obj["nonce"] = JsonVal::make_str(nonce);
    j.obj["game_pid"] = JsonVal::make_int(0);
    j.obj["stop"] = JsonVal::make_bool(stop);
    write_file_atomic(root / "storage" / "iw5" / "admin" / ("bw_session_" + std::to_string(port) + ".dsr"),
                      "gameOpt gametype \"dom\"\n");
    write_file_atomic(root / "storage" / "iw5" / "bwded" / "request.json", json_dump(j) + "\n");
}

// Runs the real session code on a click that must be refused. The server command is a fake that would write two logs
// into `root`, so a server that did start shows in the tree as well. "" when all of it holds, else what does not:
// failed, the needle named, "No server was started.", no server pid, and the only change on disk is status.json added
// (or rewritten) and this click's recipe gone.
std::string refusal_problem(const fs::path& root, int port, const std::string& map, const std::string& nonce,
                            const std::string& needle, const std::string& self_exe, std::string* popup = nullptr) {
    write_click(root, port, map, nonce, false);
    const SessionLayout l = make_layout(root, port, map, "bw_session_" + std::to_string(port));
    auto want = tree_hashes(root);
    const std::string recipe_rel = fs::relative(l.recipe, root).generic_string();
    const std::string status_rel = fs::relative(l.status_file, root).generic_string();
    std::string out;
    if (want.erase(recipe_rel) != 1) out += " the click's recipe was not there to begin with;";
    const std::vector<std::string> argv = {
        self_exe, "--fake-server", "20000", "--ready-root", root.string(),
        "--port", std::to_string(port), "--map", map,
    };
    const int rc = run_session(root, port, 0, &argv);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // the fake server writes its logs after 120 ms
    std::string raw;
    JsonVal st;
    read_file_text(l.status_file, &raw);
    json_parse(raw, &st);
    const std::string error = st.str_or("error");
    if (popup) *popup = error;
    if (rc == 0 || st.str_or("state") != "failed") out += " not refused;";
    if (error.find(needle) == std::string::npos) out += " does not name " + needle + ";";
    if (error.find("No server was started.") == std::string::npos) out += " does not say that no server was started;";
    if (st.int_or("server_pid", -1) != 0 || st.str_or("nonce") != nonce) out += " wrong pid or nonce;";
    auto got = tree_hashes(root);
    if (got.erase(status_rel) != 1) out += " no status.json;";
    want.erase(status_rel);
    const std::string left = tree_difference(want, got);
    if (!left.empty()) out += " files differ:" + left + ";";
    return out.empty() ? out : out + " error was: " + error;
}

struct DirEntrySnapshot {
    bool is_regular = false;
    uint64_t size = 0;
    int64_t mtime_ticks = 0;
    bool operator==(const DirEntrySnapshot&) const = default;
};

struct DirSnapshot {
    bool exists = false;
    bool is_dir = false;
    std::map<std::string, DirEntrySnapshot> entries;
    bool operator==(const DirSnapshot&) const = default;
};

DirSnapshot snapshot_dir_state(const fs::path& dir) {
    DirSnapshot s;
    std::error_code ec;
    s.exists = fs::exists(dir, ec);
    if (ec || !s.exists) return s;
    s.is_dir = fs::is_directory(dir, ec);
    if (ec || !s.is_dir) return s;
    for (auto it = fs::recursive_directory_iterator(dir, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code rel_ec, reg_ec, sz_ec, mt_ec;
        const std::string rel = fs::relative(it->path(), dir, rel_ec).generic_string();
        if (rel_ec) continue;
        DirEntrySnapshot info;
        info.is_regular = it->is_regular_file(reg_ec) && !reg_ec;
        if (info.is_regular) {
            const uint64_t sz = it->file_size(sz_ec);
            info.size = sz_ec ? 0 : sz;
        }
        const auto mt = it->last_write_time(mt_ec);
        info.mtime_ticks = mt_ec ? 0 : static_cast<int64_t>(mt.time_since_epoch().count());
        s.entries[rel] = info;
    }
    return s;
}

int run_selftest() {
    int fails = 0;
    auto check = [&](const char* label, bool ok, const std::string& detail = "") {
        if (!ok) ++fails;
        std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", label,
                    detail.empty() ? "" : ": ", detail.c_str());
    };

    const fs::path tmp = fs::temp_directory_path() /
                         ("bwded_host_selftest_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(tmp, ec);

    const fs::path real_reports_dir = default_reports_dir();
    const DirSnapshot real_reports_before = snapshot_dir_state(real_reports_dir);
    const ScopedSelftestReportsDir reports_guard(tmp / "selftest_reports");

    auto make_fake_root = [&](const fs::path& root, bool include_botnav = true,
                              bool corrupt_botnav = false, bool add_queue_lock = false) {
        fs::remove_all(root, ec);
        fs::create_directories(root / "plugins" / "bwded" / "data", ec);
        fs::create_directories(root / "storage" / "iw5" / "admin", ec);
        fs::create_directories(root / "bin", ec);

        write_file_atomic(root / "storage" / "iw5" / "z_svr_bots.iwd", "fake-iwd");
        write_file_atomic(root / "storage" / "iw5" / "server.cfg", "// untouched user server.cfg\n");
        write_file_atomic(root / "plugins" / "bwded" / "botplay_adapter.gsc", "// adapter\n");
        write_file_atomic(root / "plugins" / "bwded" / "bottickfix.dll.bin", "fake-tick-dll");
        write_file_atomic(root / "plugins" / "bwded" / "data" / "mp_paris.nav", "fake-nav");
        write_file_atomic(root / "plugins" / "bwded" / "data" / "botchat.default.txt", "hi\n");
        // A second map: what a Next match pick loads.
        write_file_atomic(root / "plugins" / "bwded" / "data" / "mp_other.bna", "fake-other-bna");
        write_file_atomic(root / "plugins" / "bwded" / "data" / "mp_other.btz", "fake-other-btz");

        const std::string botnav_bytes = "fake-botnav-dll";
        const std::string botnav_sha = sha256_bytes(botnav_bytes.data(), botnav_bytes.size());
        if (include_botnav) {
            write_file_atomic(root / "plugins" / "bwded" / "botnav.dll.bin",
                              corrupt_botnav ? "tampered-bytes!" : botnav_bytes);
        }

        JsonVal mf = JsonVal::make_obj();
        JsonVal files = JsonVal::make_obj();
        files.obj["botnav.dll.bin"] = JsonVal::make_str(botnav_sha);
        files.obj["bottickfix.dll.bin"] = JsonVal::make_str(
            sha256_file(root / "plugins" / "bwded" / "bottickfix.dll.bin"));
        files.obj["botplay_adapter.gsc"] = JsonVal::make_str(
            sha256_file(root / "plugins" / "bwded" / "botplay_adapter.gsc"));
        for (const char* name : {"mp_paris.nav", "botchat.default.txt", "mp_other.bna", "mp_other.btz"}) {
            files.obj[std::string("data/") + name] = JsonVal::make_str(
                sha256_file(root / "plugins" / "bwded" / "data" / name));
        }
        mf.obj["files"] = std::move(files);
        write_file_atomic(root / "plugins" / "bwded" / "manifest.json", json_dump(mf) + "\n");

        if (add_queue_lock) {
            const fs::path qdir = root / "fake_queue";
            fs::create_directories(qdir, ec);
            write_file_atomic(qdir / "queue.lock", "locked");
            write_file_atomic(root / "plugins" / "bwded" / "host.ini",
                              "queue_state=" + qdir.string() + "\n");
        }
    };

    // Case 1: Known-good full lifecycle (preflight -> stage -> hide -> ready -> take_out)
    {
        const fs::path r = tmp / "c1";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500;
        req.map_name = "mp_paris";
        req.gametype = "dom";
        req.recipe_name = "bw_session_27500";
        req.game_dir = "C:/game/iw5";
        req.nonce = "99123";
        req.bot_dvars["bots_manage_fill"] = "9";
        req.bot_dvars["bots_skill"] = "5";

        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        write_file_atomic(l.recipe, "gameOpt gametype \"dom\"\ngameOpt commonOption.scoreLimit \"100\"\n");
        const std::string server_cfg_sha_before = sha256_file(r / "storage" / "iw5" / "server.cfg");

        Manifest mf;
        std::string err;
        check("c1-preflight", preflight(l, req, &mf, &err), err);

        SessionMarker mark;
        check("c1-stage", stage_session(l, req, mf, &mark, &err), err);
        check("c1-peekstub-staged", fs::exists(l.peekstub_switch));
        check("c1-every-map-staged", [&]() {
            for (const char* name : {"mp_paris.nav", "botchat.default.txt", "mp_other.bna", "mp_other.btz"}) {
                if (sha256_file(l.data_dir / name) != sha256_file(l.bundle_dir / "data" / name)) return false;
            }
            return tree_hashes(l.data_dir).size() == 5;  // the four and the peekstub switch, nothing else
        }());
        check("c1-adapter-last",
              !mark.steps.empty() && mark.steps.back() == "placed scripts/mp/botplay_adapter.gsc",
              mark.steps.empty() ? "" : mark.steps.back());
        check("c1-cfg-has-dsr-and-tick-sets", [&]() {
            std::string t;
            return read_file_text(l.cfg, &t) &&
                   t.find("set sv_maprotation \"dsr bw_session_27500 map mp_paris\"") != std::string::npos &&
                   t.find("set bots_manage_fill \"9\"") != std::string::npos &&
                   t.find("set bots_step_ms \"3\"") != std::string::npos &&
                   t.find("set bots_step_hook \"0\"") != std::string::npos;
        }());

        // Check status.json carries nonce cleanly
        check("c1-status-nonce", write_status(l, "ready", "ok", "", req.port, 4321, req.nonce) && [&]() {
            std::string st;
            return read_file_text(l.status_file, &st) &&
                   st.find("\"nonce\": \"99123\"") != std::string::npos;
        }());

        std::vector<std::string> argv;
        check("c1-server-args", build_server_args(l, req, &argv, &err) &&
              argv.size() > 5 && argv[3] == "-lan" && argv.back() == "+start_map_rotate", err);
        std::string line;
        for (const auto& word : argv) line += word + " ";
        check("c1-server-args-turn-the-rules-on", line.find(" +set bw_ded_rules 1 ") != std::string::npos);

        // Simulate real IW5 plugin & g_log lines (without embedding local user paths in the binary)
        const std::string fake_root_prefix = std::string(1, 'C') + ":\\Users\\Player\\AppData\\Local\\Plutonium\\plugins\\botnav\\";
        const std::string real_nav_log =
            "state ready\n"
            "state served\n"
            "poly map mp_paris: loaded [" + fake_root_prefix + "mp_paris.bna]\n"
            "map mp_paris: loaded [" + fake_root_prefix + "mp_paris.nav]\n";
        const std::string real_glog =
            "  0:00 ------------------------------------------------------------\n"
            "  0:00 InitGame\n"
            "  0:00 Bot Warfare: weapon table ok, builtin registered at init\n";

        const ReadyCheck rc_miss = check_ready_logs("state ready\n", "", "mp_paris");
        check("c1-ready-missing-served", !rc_miss.ready && rc_miss.fatal.empty(), rc_miss.waiting_for);
        const ReadyCheck rc_fatal = check_ready_logs("state notready badbytes\n", "", "mp_paris");
        check("c1-ready-fatal", !rc_fatal.ready && !rc_fatal.fatal.empty(), rc_fatal.fatal);
        const ReadyCheck rc_wrong_map = check_ready_logs(real_nav_log, real_glog, "mp_dome");
        check("c1-ready-wrong-map-fails", !rc_wrong_map.ready && rc_wrong_map.fatal.empty(), rc_wrong_map.waiting_for);
        const ReadyCheck rc_no_stamp = check_ready_logs(real_nav_log, "  0:00 InitGame\n", "mp_paris");
        check("c1-ready-missing-mod-stamp-fails", !rc_no_stamp.ready && rc_no_stamp.fatal.empty(), rc_no_stamp.waiting_for);
        const ReadyCheck rc_ok = check_ready_logs(real_nav_log, real_glog, "mp_paris");
        check("c1-ready-ok", rc_ok.ready && rc_ok.fatal.empty());

        check("c1-hide-dlls", hide_dlls(l, &mark, &err) && fs::exists(l.dll_held) && !fs::exists(l.dll), err);

        // Write fake plugin log to check archival
        write_file_atomic(l.plugins / "botnav_1234.log", "state ready\nstate served\n");
        const TakeOutReport rep = take_out(l, mark, l.logs_keep_root / "test1", 2, 10);
        check("c1-takeout-clean", rep.errors.empty() && !fs::exists(l.script) && !fs::exists(l.dll_held) &&
              !fs::exists(l.peekstub_switch) && !fs::exists(l.data_dir) &&
              !fs::exists(l.marker) && !fs::exists(l.recipe) && !fs::exists(l.cfg) &&
              fs::exists(l.logs_keep_root / "test1" / "botnav_1234.log"),
              rep.errors.empty() ? "0 errors" : rep.errors.front());
        check("c1-server-cfg-untouched",
              sha256_file(r / "storage" / "iw5" / "server.cfg") == server_cfg_sha_before);
    }

    // Case 2: Known-bad missing botnav.dll.bin refuses naming it
    {
        const fs::path r = tmp / "c2";
        make_fake_root(r, /*include_botnav=*/false);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; std::string err;
        const bool ok = preflight(l, req, &mf, &err);
        check("c2-missing-botnav-refused", !ok && err.find("botnav.dll.bin") != std::string::npos, err);
    }

    // Case 3: Known-bad sha256 mismatch refused
    {
        const fs::path r = tmp / "c3";
        make_fake_root(r, /*include_botnav=*/true, /*corrupt_botnav=*/true);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; std::string err;
        const bool ok = preflight(l, req, &mf, &err);
        check("c3-sha-mismatch-refused", !ok && err == "Damaged file: botnav.dll.bin", err);
    }

    // Case 4: Known-bad pre-existing plugins/botnav.dll refused without modifying it
    {
        const fs::path r = tmp / "c4";
        make_fake_root(r);
        write_file_atomic(r / "plugins" / "botnav.dll", "user-file");
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; std::string err;
        const bool ok = preflight(l, req, &mf, &err);
        std::string txt;
        read_file_text(r / "plugins" / "botnav.dll", &txt);
        check("c4-preexisting-dll-refused", !ok && txt == "user-file", err);
    }

    // Case 5: Known-bad queue.lock present refused
    {
        const fs::path r = tmp / "c5";
        make_fake_root(r, true, false, /*add_queue_lock=*/true);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; std::string err;
        const bool ok = preflight(l, req, &mf, &err);
        check("c5-queue-lock-refused", !ok && err.find("queue.lock") != std::string::npos, err);
    }

    // Case 6: bots_manage_fill clamping (mode 0 Total Players allows 18 -> 17 bots + human;
    // mode 1 Fixed Bots clamps 18 -> 17) + tick defaults/overrides
    {
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "war"; req.recipe_name = "bw_session_27500";
        req.bot_dvars["bots_manage_fill"] = "18";
        bool clamped_total = false;
        const std::string cfg_total18 = render_session_cfg(req, /*has_tick=*/false, &clamped_total);

        req.bot_dvars["bots_manage_fill"] = "19";
        bool clamped_total19 = false;
        const std::string cfg_total19 = render_session_cfg(req, /*has_tick=*/false, &clamped_total19);

        req.bot_dvars["bots_manage_fill_mode"] = "1";
        req.bot_dvars["bots_manage_fill"] = "18";
        bool clamped_fixed = false;
        const std::string cfg_notick = render_session_cfg(req, /*has_tick=*/false, &clamped_fixed);
        check("c6-fill-18-mode-aware-clamp",
              !clamped_total && cfg_total18.find("set bots_manage_fill \"18\"") != std::string::npos &&
              clamped_total19 && cfg_total19.find("set bots_manage_fill \"18\"") != std::string::npos &&
              clamped_fixed && cfg_notick.find("set bots_manage_fill \"17\"") != std::string::npos &&
              cfg_notick.find("bots_step_ms") == std::string::npos);

        const std::string cfg_tick = render_session_cfg(req, /*has_tick=*/true);
        check("c6-tick-defaults-emitted",
              cfg_tick.find("set bots_step_ms \"3\"") != std::string::npos &&
              cfg_tick.find("set bots_step_hook \"0\"") != std::string::npos);

        req.bot_dvars["bots_step_ms"] = "0";
        const std::string cfg_override = render_session_cfg(req, /*has_tick=*/true);
        check("c6-tick-user-override-honored",
              cfg_override.find("set bots_step_ms \"0\"") != std::string::npos &&
              cfg_override.find("set bots_step_ms \"3\"") == std::string::npos);
    }

    // Case 7: Modified recipe left in place on take_out, and it does NOT block (no error, marker removed)
    {
        const fs::path r = tmp / "c7";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        write_file_atomic(l.recipe, "original-recipe");
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        write_file_atomic(l.recipe, "user-edited-recipe");
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        std::string txt;
        read_file_text(l.recipe, &txt);
        check("c7-modified-recipe-preserved-not-blocking",
              rep.errors.empty() && txt == "user-edited-recipe" && !fs::exists(l.marker),
              rep.errors.empty() ? "" : rep.errors.front());
    }

    // Case 7b: stale marker whose recipe has the SAME bytes as the new click's: the sweep for the new session must
    // keep the new session's recipe (keep_recipe_name), not delete it as the old session's.
    {
        const fs::path r = tmp / "c7b";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        write_file_atomic(l.recipe, "same-rules");
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        mark.host_pid = 999999;  // dead host
        mark.server_pid = 0;
        write_marker(l, mark);
        std::string msg;
        const bool ok = sweep_root(r, &msg, 2, 10, "bw_session_27500");
        check("c7b-sweep-keeps-new-sessions-recipe",
              ok && fs::exists(l.recipe) && !fs::exists(l.marker) && !fs::exists(l.dll) && !fs::exists(l.script), msg);
    }

    // Case 7c: player edited bots.txt after staging: sweep completes, his edit stays, his old file is kept aside,
    // and the next session can back up again (no leftover bots.txt.bwded-bak).
    {
        const fs::path r = tmp / "c7c";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        req.random_names = true;
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        write_file_atomic(l.bots_txt, "Alice\nBob\n");
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        const bool staged = stage_session(l, req, mf, &mark, &err);
        write_file_atomic(l.bots_txt, "Edited\n");
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        std::string now_txt, aside_txt;
        read_file_text(l.bots_txt, &now_txt);
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(l.storage, ec)) {
            const std::string fn = e.path().filename().string();
            if (fn.rfind("bots.txt.bwded-bak.", 0) == 0) read_file_text(e.path(), &aside_txt);
        }
        check("c7c-edited-bots-txt-not-blocking",
              staged && rep.errors.empty() && now_txt == "Edited\n" && aside_txt == "Alice\nBob\n" &&
              !fs::exists(l.bots_txt_bak) && !fs::exists(l.marker),
              rep.errors.empty() ? err : rep.errors.front());
    }

    // Case 8: Locked adapter prevents botnav.dll deletion (I17)
    {
        const fs::path r = tmp / "c8";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        // Hold exclusive handle on adapter so DeleteFileW fails
        HANDLE lock = CreateFileW(l.script.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        const bool dll_still_there = fs::exists(l.dll);
        if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
        check("c8-i17-locked-adapter-keeps-dll",
              !rep.adapter_removed && dll_still_there && fs::exists(l.marker));
    }

    // Case 9: Sweep dead-pid marker cleans up cleanly
    {
        const fs::path r = tmp / "c9";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        mark.host_pid = 999999;  // dead pid
        mark.server_pid = 0;
        write_marker(l, mark);
        std::string msg;
        const bool ok = sweep_root(r, &msg, 2, 10);
        check("c9-sweep-dead-marker", ok && !fs::exists(l.marker) && !fs::exists(l.dll) && !fs::exists(l.script), msg);
    }

    // Case 10: Disallowed ports, bad map name, fs_game forwarding + fail-closed traversal checks
    {
        check("c10-port-refusals",
              !is_allowed_port(27016) && !is_allowed_port(27019) && !is_allowed_port(27050) &&
              is_allowed_port(27500) && !is_safe_map_name("../evil") && is_safe_map_name("mp_paris"));
        const fs::path r = tmp / "c10";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom";
        req.recipe_name = "bw_session_27500"; req.game_dir = "D:/game/iw5";
        req.fs_game = "mods/weapon_overhaul-v2.1";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name, req.fs_game);
        Manifest mf; std::string err;
        std::vector<std::string> argv;
        const bool good_pre = preflight(l, req, &mf, &err);
        const bool good_args = build_server_args(l, req, &argv, &err);
        std::string joined;
        for (const auto& w : argv) joined += w + " ";
        check("c10-fs-game-valid-forwarded",
              good_pre && good_args &&
              joined.find("+set fs_game mods/weapon_overhaul-v2.1 ") != std::string::npos &&
              l.mod_glog_path == (l.storage / "mods/weapon_overhaul-v2.1" / l.glog_name),
              err);

        bool all_bad_refused = true;
        for (const char* bad_fg : {
                 "mods/../evil", "../evil", "mods/a/b", "mods/a\\b", "C:/evil",
                 "mods/.hidden", "mods/foo;quit", "mods/has space", "other/mod", "mods/"
             }) {
            SessionRequest bad_req = req;
            bad_req.fs_game = bad_fg;
            std::string e1, e2;
            std::vector<std::string> a2;
            if (is_safe_fs_game(bad_fg) || preflight(l, bad_req, &mf, &e1) ||
                build_server_args(l, bad_req, &a2, &e2)) {
                all_bad_refused = false;
            }
        }
        check("c10-fs-game-unsafe-refused", all_bad_refused);
    }

    // ---- S2 Refusal & Real-Process Crash-Recovery Matrix (cases c11..c17) ----
    char self_exe_buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, self_exe_buf, MAX_PATH);
    const std::string self_exe = self_exe_buf;

    auto write_test_req = [&](const fs::path& r, int p, const std::string& nonce, uint32_t gpid = 0,
                              bool stop_flag = false) {
        JsonVal j = JsonVal::make_obj();
        j.obj["port"] = JsonVal::make_int(p);
        j.obj["map"] = JsonVal::make_str("mp_paris");
        j.obj["gametype"] = JsonVal::make_str("dom");
        j.obj["recipe"] = JsonVal::make_str("bw_session_" + std::to_string(p));
        j.obj["game_dir"] = JsonVal::make_str("C:/game/iw5");
        j.obj["nonce"] = JsonVal::make_str(nonce);
        j.obj["fs_game"] = JsonVal::make_str("");
        j.obj["game_pid"] = JsonVal::make_int(gpid);
        j.obj["stop"] = JsonVal::make_bool(stop_flag);
        JsonVal bd = JsonVal::make_obj();
        bd.obj["bots_manage_fill"] = JsonVal::make_str("9");
        j.obj["bot_dvars"] = std::move(bd);
        write_file_atomic(r / "storage" / "iw5" / "bwded" / "request.json", json_dump(j) + "\n");
        write_file_atomic(r / "storage" / "iw5" / "admin" / ("bw_session_" + std::to_string(p) + ".dsr"),
                          "gameOpt gametype \"dom\"\n");
    };

    auto wait_status_state = [&](const fs::path& status_path, const std::string& want, int max_ms,
                                 JsonVal* out_j = nullptr) -> bool {
        const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(max_ms);
        while (std::chrono::steady_clock::now() < dl) {
            std::string txt;
            JsonVal j;
            if (read_file_text(status_path, &txt) && json_parse(txt, &j) && j.str_or("state") == want) {
                if (out_j) *out_j = std::move(j);
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return false;
    };

    auto root_has_zero_staged = [&](const SessionLayout& l, bool allow_recipe = false) -> bool {
        return !fs::exists(l.script) && !fs::exists(l.hold_script) && !fs::exists(l.dll) && !fs::exists(l.dll_held) &&
               !fs::exists(l.tick_dll) && !fs::exists(l.tick_dll_held) && !fs::exists(l.marker) &&
               !fs::exists(l.cfg) && (allow_recipe || !fs::exists(l.recipe)) && !fs::exists(l.data_dir) &&
               !fs::exists(l.nav_switch) && !fs::exists(l.tick_dir) && !fs::exists(l.bots_txt_bak);
    };

    // Case 11 (S2): Real UDP port-taken refusal (and succeeds once port freed)
    {
        const fs::path r = tmp / "c11";
        make_fake_root(r);
        WSADATA wsa = {};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        SOCKET held = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        int busy_port = 0;
        for (int p = 27540; p <= 27590; ++p) {
            sockaddr_in addr = {};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(static_cast<u_short>(p));
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (bind(held, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
                busy_port = p;
                break;
            }
        }
        SessionRequest req;
        req.port = busy_port; req.map_name = "mp_paris"; req.gametype = "dom";
        req.recipe_name = "bw_session_" + std::to_string(busy_port);
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; std::string err;
        const bool refused_busy = (busy_port > 0) && !preflight(l, req, &mf, &err) &&
                                  err.find("already in use") != std::string::npos;
        closesocket(held);
        WSACleanup();
        std::string err2;
        const bool ok_after_free = (busy_port > 0) && preflight(l, req, &mf, &err2);
        check("c11-s2-port-taken-refused", refused_busy && ok_after_free,
              refused_busy ? err : "did not refuse busy port");
    }

    // Crash cases 13 to 17 and 21 start from a root with a second map. This shows that its files were there.
    auto other_map_placed = [](const SessionLayout& l) {
        return fs::exists(l.data_dir / "mp_other.bna") && fs::exists(l.data_dir / "mp_other.btz");
    };

    // Case 12 (s4-nextnav): every map's files are checked; a bad or missing one of ANY map refuses the session,
    // before a server, with the file named and only request.json and status.json left.
    {
        const fs::path r = tmp / "c12";
        const fs::path data = r / "plugins" / "bwded" / "data";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27541; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27541";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; std::string err;
        check("c12-all-good-accepted", preflight(l, req, &mf, &err) && mf.total_bytes > 0, err);
        // The user's own recipe is there throughout, and no refusal may touch it.
        write_file_atomic(l.admin_dir / "my_rules.dsr", "gameOpt gametype \"war\"\n");

        for (const char* name : {"mp_other.bna", "mp_other.btz", "mp_paris.nav", "botchat.default.txt"}) {
            std::string good;
            read_file_text(data / name, &good);
            std::string bad = good;
            bad[0] = static_cast<char>(bad[0] ^ 1);  // one byte, same size
            write_file_atomic(data / name, bad);
            std::string why = refusal_problem(r, 27541, "mp_paris", "n12", std::string("Damaged file: data/") + name, self_exe);
            check((std::string("c12-damaged-") + name).c_str(), why.empty(), why);
            fs::remove(data / name, ec);
            why = refusal_problem(r, 27541, "mp_paris", "n12", std::string("Missing file: data/") + name, self_exe);
            check((std::string("c12-missing-") + name).c_str(), why.empty(), why);
            write_file_atomic(data / name, good);
        }
        std::string err2;
        check("c12-restored-accepted", preflight(l, req, &mf, &err2), err2);

        // An entry that is not a plain file name is refused, not copied.
        for (const char* rel : {"data/sub/mp_x.bna", "data/..mp_x", "data/", "data/.hidden", "data/a b.bna", "data/C:x"}) {
            std::string txt;
            JsonVal j;
            read_file_text(l.manifest, &txt);
            json_parse(txt, &j);
            j.obj["files"].obj[rel] = JsonVal::make_str("00");
            write_file_atomic(l.manifest, json_dump(j) + "\n");
            std::string e;
            const bool refused = !preflight(l, req, &mf, &e) && e.find("unsafe manifest path") != std::string::npos;
            check((std::string("c12-unsafe-entry ") + rel).c_str(), refused, e);
            write_file_atomic(l.manifest, txt);
        }
        check("c12-data-entry-names", data_entry_name("data/mp_courtyard_ss.bnm1") == "mp_courtyard_ss.bnm1" &&
              data_entry_name("data/botchat.default.txt") == "botchat.default.txt" &&
              data_entry_name("botnav.dll.bin").empty() && data_entry_name("nextmatch.json").empty());
    }

    // Case 23: too little free disk refuses with both numbers; exactly enough is accepted.
    {
        const fs::path r = tmp / "c23";
        make_fake_root(r);
        g_test_free_bytes = 12ull * 1024 * 1024 + 5;
        std::string popup;
        const std::string why = refusal_problem(r, 27553, "mp_paris", "n23",
                                                "Not enough disk space: 65 MB needed, 12 MB free", self_exe, &popup);
        check("c23-too-little-disk-refused", why.empty(), why.empty() ? popup : why);
        SessionRequest req;
        req.port = 27553; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27553";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; std::string err;
        g_test_free_bytes.reset();
        const bool real_disk = preflight(l, req, &mf, &err);
        const uint64_t need = mf.total_bytes + kDiskMarginBytes;
        g_test_free_bytes = need;
        const bool exact = check_free_disk(l, mf, &err);
        g_test_free_bytes = need - 1;
        const bool one_short = !check_free_disk(l, mf, &err);
        g_test_free_bytes.reset();
        check("c23-disk-boundary", real_disk && exact && one_short, err);
    }

    // Case 24: a refusal removes only this click's own recipe.
    {
        const fs::path r = tmp / "c24";
        make_fake_root(r);
        const int p = 27554;
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27554");
        const auto age_recipe = [&](int seconds_before_request) {
            fs::last_write_time(l.recipe, fs::last_write_time(l.request_file) - std::chrono::seconds(seconds_before_request));
        };
        write_click(r, p, "mp_paris", "n24", false);
        check("c24-own-recipe-removed", discard_refused_recipe(l, p) == "recipe removed" && !fs::exists(l.recipe));
        for (const int seconds : {3600, 121, -6}) {
            write_click(r, p, "mp_paris", "n24", false);
            age_recipe(seconds);
            const std::string did = discard_refused_recipe(l, p);
            check(("c24-recipe-kept, " + std::to_string(seconds) + " s before the request").c_str(),
                  did.rfind("recipe kept", 0) == 0 && fs::exists(l.recipe), did);
        }
        write_click(r, p, "mp_paris", "n24", false);
        age_recipe(60);
        check("c24-a-minute-old-removed", discard_refused_recipe(l, p) == "recipe removed");
        // The port's name only: another session's recipe, or a user's own, is never this click's.
        write_click(r, p, "mp_paris", "n24", false);
        check("c24-another-port-kept", discard_refused_recipe(l, p + 1) == "no recipe of this session" && fs::exists(l.recipe));
        const SessionLayout mine = make_layout(r, p, "mp_paris", "my_rules");
        write_file_atomic(mine.recipe, "gameOpt gametype \"war\"\n");
        check("c24-owner-recipe-kept", discard_refused_recipe(mine, p) == "no recipe of this session" && fs::exists(mine.recipe));
        SessionMarker live;
        live.recipe_name = "bw_session_27554";
        write_marker(l, live);
        const std::string owned = discard_refused_recipe(l, p);
        write_file_atomic(l.marker, "not json");
        const std::string unreadable = discard_refused_recipe(l, p);
        check("c24-marker-keeps-recipe", owned.rfind("recipe kept", 0) == 0 && unreadable.rfind("recipe kept", 0) == 0 &&
              fs::exists(l.recipe), owned + " / " + unreadable);
        live.recipe_name = "bw_session_27999";
        write_marker(l, live);
        check("c24-other-sessions-marker", discard_refused_recipe(l, p) == "recipe removed");
    }

    // Case 25: the next click does not act on what a refusal left: an old "stop": true and an old "failed" status.
    {
        const fs::path r = tmp / "c25";
        const fs::path bad = r / "plugins" / "bwded" / "data" / "mp_other.bna";
        make_fake_root(r);
        const int p = 27555;
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27555");
        std::string good;
        read_file_text(bad, &good);
        write_file_atomic(bad, "damaged");
        std::string why = refusal_problem(r, p, "mp_paris", "old", "Damaged file: data/mp_other.bna", self_exe);
        write_click(r, p, "mp_paris", "old", true);  // the old request, now with "stop": true
        write_file_atomic(bad, good);
        std::string old_status;
        read_file_text(l.status_file, &old_status);
        if (old_status.find("\"failed\"") == std::string::npos) why += " no old failed status to start from;";

        write_click(r, p, "mp_paris", "new", false);  // the next click writes its own request over the old one
        const std::vector<std::string> fake_argv = {
            self_exe, "--fake-server", "20000",
            "--ready-root", r.string(), "--port", std::to_string(p), "--map", "mp_paris",
        };
        int sess_rc = -1;
        std::thread th([&]() { sess_rc = run_session(r, p, 0, &fake_argv); });
        JsonVal ready_j;
        const bool reached_ready = wait_status_state(l.status_file, "ready", 5000, &ready_j);
        std::this_thread::sleep_for(std::chrono::milliseconds(600));  // six polls: an old stop would end it by now
        const uint32_t spid = static_cast<uint32_t>(ready_j.int_or("server_pid", 0));
        std::string now_raw; JsonVal now_j;
        read_file_text(l.status_file, &now_raw);
        json_parse(now_raw, &now_j);
        const bool still_up = spid != 0 && pid_alive(spid) && now_j.str_or("state") == "ready";
        write_click(r, p, "mp_paris", "new", true);
        th.join();
        check("c25-next-click-ignores-old-files",
              why.empty() && reached_ready && ready_j.str_or("nonce") == "new" && still_up && sess_rc == 0 &&
              root_has_zero_staged(l), why + " nonce " + ready_j.str_or("nonce"));
    }

    // Case 26: a copy that fails part way. stage_session names the file, and take_out removes what was placed.
    {
        const fs::path r = tmp / "c26";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27556; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27556";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        const auto before = tree_hashes(r);
        Manifest mf; SessionMarker mark; std::string err;
        const bool pre_ok = preflight(l, req, &mf, &err);
        const fs::path gone = l.bundle_dir / "data" / "mp_other.btz";
        fs::remove(gone, ec);
        const bool failed = pre_ok && !stage_session(l, req, mf, &mark, &err);
        const bool part_placed = fs::exists(l.data_dir / "mp_other.bna") && !fs::exists(l.data_dir / "mp_other.btz");
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        write_file_atomic(gone, "fake-other-btz");
        const std::string left = tree_difference(before, tree_hashes(r));
        check("c26-copy-fails-part-way", failed && part_placed && err.find("data/mp_other.btz") != std::string::npos &&
              rep.errors.empty() && root_has_zero_staged(l) && left.empty(), err + left);
    }

    // Case 27: the popup's text. The longest real file name stays visible, and nothing offers the normal match.
    {
        const std::string text = "FAILED: " + no_server("Damaged file: data/mp_courtyard_ss.bnm1");
        check("c27-popup-text", text == "FAILED: Damaged file: data/mp_courtyard_ss.bnm1. No server was started." &&
              sanitize_cfg_value(text) == text && text.find("normal match") == std::string::npos,
              text + " (" + std::to_string(text.size()) + " characters)");
    }

    // Case 13b (2026-12-19 owner bug): the last session's host died without cleaning up, then the player clicks Start.
    // The shim saves the new rules over admin/bw_session_<port>.dsr BEFORE the host sweeps. The old build refused
    // forever with "sweep incomplete: recipe sha256 mismatch". Now the sweep passes and the session goes on to boot
    // (the fake server exits at once, so it fails later with "exited during boot" - past the sweep).
    {
        const fs::path r = tmp / "c13b";
        make_fake_root(r);
        const int p = 27500;
        SessionRequest old_req;
        old_req.port = p; old_req.map_name = "mp_paris"; old_req.gametype = "dom";
        old_req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27500");
        write_file_atomic(l.recipe, "old-match-rules");
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, old_req, &mf, &err);
        stage_session(l, old_req, mf, &mark, &err);
        mark.host_pid = 999999;  // the crashed host
        mark.server_pid = 0;
        write_marker(l, mark);
        write_click(r, p, "mp_paris", "n13b", false);  // new rules saved over the recipe, then request.json
        const std::vector<std::string> fake_argv = {self_exe, "--fake-server", "150"};
        const int rc = run_session(r, p, 0, &fake_argv);
        std::string st_txt; JsonVal st_j;
        read_file_text(l.status_file, &st_txt);
        json_parse(st_txt, &st_j);
        const std::string e = st_j.str_or("error");
        check("c13b-stale-marker-plus-new-recipe-does-not-brick",
              rc != 0 && e.find("exited during boot") != std::string::npos &&
              e.find("sweep") == std::string::npos && root_has_zero_staged(l),
              e);
    }

    // Case 13c: damaged marker -> set aside, every staged file still comes out, no refusal.
    {
        const fs::path r = tmp / "c13c";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        write_file_atomic(l.marker, "{\"port\": 27500, \"steps\": [\"plac");  // torn write
        std::string msg;
        const bool ok = sweep_root(r, &msg, 2, 10);
        check("c13c-unreadable-marker-recovers",
              ok && !fs::exists(l.marker) && !fs::exists(l.dll) && !fs::exists(l.script) &&
              !fs::exists(l.data_dir) && root_has_zero_staged(l), msg);
    }

    // Case 13d: recycled pids (legacy marker without *_start_ft). The marker names a host and a server pid that now
    // belong to a process started AFTER the marker was written. The sweep must neither refuse nor kill that process.
    {
        const fs::path r = tmp / "c13d";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        uint32_t stranger = 0;
        std::string sp_err;
        spawn_hidden({self_exe, "--fake-server", "8000"}, r, nullptr, &stranger, &sp_err);
        mark.host_pid = stranger;
        mark.host_start_ft = 0;
        mark.server_pid = stranger;
        mark.server_start_ft = 0;
        write_marker(l, mark);
        std::error_code ec;
        fs::last_write_time(l.marker, fs::file_time_type::clock::now() - std::chrono::seconds(30), ec);
        std::string msg;
        const bool ok = sweep_root(r, &msg, 2, 10);
        const bool stranger_alive = pid_alive(stranger);
        if (stranger != 0) kill_pid(stranger, 3000);
        check("c13d-recycled-pid-not-waited-not-killed",
              stranger != 0 && ok && stranger_alive && !fs::exists(l.marker) && root_has_zero_staged(l),
              msg + (ec ? " (mtime: " + ec.message() + ")" : ""));
    }

    // Case 13e: a bots.txt backup left by an older session must pass preflight AND stage_session without blocking.
    {
        const fs::path r = tmp / "c13e";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        req.random_names = true;
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        write_file_atomic(l.bots_txt, "Alice\n");
        write_file_atomic(l.bots_txt_bak, "OlderBackup\n");
        Manifest mf; SessionMarker mark; std::string err;
        const bool pre_ok = preflight(l, req, &mf, &err);
        const bool staged = pre_ok && stage_session(l, req, mf, &mark, &err);
        const TakeOutReport rep = staged ? take_out(l, mark, {}, 2, 10) : TakeOutReport{};
        std::string now_txt, older_txt;
        read_file_text(l.bots_txt, &now_txt);
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(l.storage, ec)) {
            if (e.path().filename().string().rfind("bots.txt.bwded-bak.", 0) == 0) read_file_text(e.path(), &older_txt);
        }
        check("c13e-stale-bots-backup-not-blocking",
              pre_ok && staged && rep.errors.empty() && now_txt == "Alice\n" && older_txt == "OlderBackup\n" &&
              !fs::exists(l.bots_txt_bak),
              !pre_ok ? ("preflight: " + err) : (staged ? (rep.errors.empty() ? "" : rep.errors.front()) : err));
    }

    // Case 13f: exact start_ft guard + image-name check. Even if marker mtime is in the future (clock jump or fast
    // PID reuse within 1 s), a mismatched creation FILETIME is never treated as our session and never killed.
    {
        const fs::path r = tmp / "c13f";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        uint32_t stranger = 0;
        std::string sp_err;
        spawn_hidden({self_exe, "--fake-server", "8000"}, r, nullptr, &stranger, &sp_err);
        const uint64_t real_ft = get_pid_creation_ft(stranger);
        mark.host_pid = stranger;
        mark.host_start_ft = (real_ft > 1000) ? (real_ft - 1000) : 1;
        mark.server_pid = stranger;
        mark.server_start_ft = (real_ft > 2000) ? (real_ft - 2000) : 2;
        write_marker(l, mark);
        std::error_code ec;
        fs::last_write_time(l.marker, fs::file_time_type::clock::now() + std::chrono::seconds(60), ec);
        std::string msg;
        const bool ok = sweep_root(r, &msg, 2, 10);
        const bool stranger_alive = pid_alive(stranger);
        if (stranger != 0) kill_pid(stranger, 3000);
        const bool img_ok = image_matches_session_kind("bwded-host.exe", SessionPidKind::kHost) &&
                            !image_matches_session_kind("chrome.exe", SessionPidKind::kHost) &&
                            !image_matches_session_kind("plutonium-bootstrapper-win32.exe", SessionPidKind::kHost) &&
                            image_matches_session_kind("plutonium-bootstrapper-win32.exe", SessionPidKind::kServer) &&
                            !image_matches_session_kind("chrome.exe", SessionPidKind::kServer);
        check("c13f-exact-start-ft-and-image-guard",
              stranger != 0 && real_ft != 0 && ok && stranger_alive && img_ok &&
              !fs::exists(l.marker) && root_has_zero_staged(l), msg);
    }

    // Case 13g: unreadable marker + locked botnav.dll + non-27500 port + leftover bots.txt.bwded-bak.
    // Pass 1 fails on locked DLL and MUST keep the marker on disk; Pass 2 after unlock sweeps port 27501 files,
    // moves bots.txt.bwded-bak aside, moves the unreadable marker aside, and preflight on 27501 passes.
    {
        const fs::path r = tmp / "c13g";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27501; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27501";
        req.random_names = true;
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        write_file_atomic(l.bots_txt, "OwnerBot\n");
        Manifest mf; SessionMarker mark; std::string err;
        const bool p0 = preflight(l, req, &mf, &err);
        const bool s0 = p0 && stage_session(l, req, mf, &mark, &err);
        write_file_atomic(l.marker, "{\"port\": 27501, \"broken");
        HANDLE lock_h = CreateFileW(l.dll.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::string msg1, msg2;
        const bool ok1 = sweep_root(r, &msg1, 1, 10);
        const bool marker_kept_on_fail = fs::exists(l.marker);
        if (lock_h != INVALID_HANDLE_VALUE) CloseHandle(lock_h);
        const bool ok2 = sweep_root(r, &msg2, 2, 10);
        Manifest mf2; std::string err2;
        const bool pre_after = preflight(l, req, &mf2, &err2);
        std::string bak_aside;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(l.storage, ec)) {
            if (e.path().filename().string().rfind("bots.txt.bwded-bak.", 0) == 0) read_file_text(e.path(), &bak_aside);
        }
        check("c13g-unreadable-marker-retry-port27501-and-bak",
              p0 && s0 && lock_h != INVALID_HANDLE_VALUE && !ok1 && marker_kept_on_fail &&
              ok2 && !fs::exists(l.marker) && !fs::exists(l.nav_switch) && !fs::exists(l.cfg) &&
              !fs::exists(l.bots_txt_bak) && bak_aside == "OwnerBot\n" && pre_after,
              !pre_after ? ("preflight2: " + err2) : (msg1 + " / " + msg2));
    }

    // Case 13h: changed session_<port>.cfg header is preserved aside rather than blocking preflight forever.
    {
        const fs::path r = tmp / "c13h";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        write_file_atomic(l.cfg, "// user custom cfg\nset sv_hostname \"mine\"\n");
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        Manifest mf2; std::string err2;
        const bool pre_after = preflight(l, req, &mf2, &err2);
        std::string saved_cfg;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(l.session_dir, ec)) {
            if (e.path().filename().string().rfind("session_27500.cfg.changed.", 0) == 0) {
                read_file_text(e.path(), &saved_cfg);
            }
        }
        check("c13h-changed-session-cfg-moved-aside-not-blocking",
              rep.errors.empty() && !fs::exists(l.marker) && !fs::exists(l.cfg) &&
              saved_cfg.find("user custom cfg") != std::string::npos && pre_after,
              !pre_after ? ("preflight2: " + err2) : (rep.errors.empty() ? "" : rep.errors.front()));
    }

    // Case 13i: a still-closing older host does not delete an identical recipe saved by a newer active session.
    {
        const fs::path r = tmp / "c13i";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27500; req.map_name = "mp_paris"; req.gametype = "dom"; req.recipe_name = "bw_session_27500";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        write_file_atomic(l.recipe, "identical-rules");
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        write_test_req(r, 27500, "new-session-2", 0, false);
        const bool newer_same = request_has_newer_session_with_recipe(l.request_file, "old-session-1", "bw_session_27500");
        const bool same_nonce = request_has_newer_session_with_recipe(l.request_file, "new-session-2", "bw_session_27500");
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10, newer_same);
        write_test_req(r, 27500, "new-session-2", 0, true);
        const bool stopped_req = request_has_newer_session_with_recipe(l.request_file, "old-session-1", "bw_session_27500");
        check("c13i-closing-host-keeps-newer-sessions-identical-recipe",
              newer_same && !same_nonce && !stopped_req && rep.errors.empty() &&
              fs::exists(l.recipe) && !fs::exists(l.marker),
              rep.errors.empty() ? "" : rep.errors.front());
    }

    // Case 13 (S2): Server killed / exits mid-boot -> failed status + 0 leftovers
    {
        const fs::path r = tmp / "c13";
        make_fake_root(r);
        const int p = 27542;
        write_test_req(r, p, "n13");
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27542");
        const std::string cfg_before = sha256_file(r / "storage" / "iw5" / "server.cfg");
        const std::vector<std::string> fake_argv = {self_exe, "--fake-server", "150"};
        const int rc = run_session(r, p, 0, &fake_argv);
        std::string st_txt; JsonVal st_j;
        read_file_text(l.status_file, &st_txt);
        json_parse(st_txt, &st_j);
        check("c13-s2-server-killed-mid-boot",
              rc != 0 && st_j.str_or("state") == "failed" &&
              st_j.str_or("error").find("exited during boot") != std::string::npos &&
              st_j.str_or("error").find("No server was started") == std::string::npos &&
              root_has_zero_staged(l) && sha256_file(r / "storage" / "iw5" / "server.cfg") == cfg_before,
              st_j.str_or("error"));
    }

    // Case 14 (S2): Server killed mid-match -> failed status naming unexpected exit + 0 leftovers
    {
        const fs::path r = tmp / "c14";
        make_fake_root(r);
        const int p = 27543;
        write_test_req(r, p, "n14");
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27543");
        const std::vector<std::string> fake_argv = {
            self_exe, "--fake-server", "20000",
            "--ready-root", r.string(), "--port", std::to_string(p), "--map", "mp_paris",
        };
        int sess_rc = 0;
        std::thread th([&]() { sess_rc = run_session(r, p, 0, &fake_argv); });
        JsonVal ready_j;
        const bool reached_ready = wait_status_state(l.status_file, "ready", 5000, &ready_j);
        const uint32_t spid = static_cast<uint32_t>(ready_j.int_or("server_pid", 0));
        const bool had_other = other_map_placed(l);
        if (spid != 0) kill_pid(spid, 3000);
        th.join();
        std::string st_txt; JsonVal st_j;
        read_file_text(l.status_file, &st_txt);
        json_parse(st_txt, &st_j);
        check("c14-s2-server-killed-mid-match",
              reached_ready && had_other && spid != 0 && sess_rc != 0 &&
              st_j.str_or("error").find("No server was started") == std::string::npos &&
              st_j.str_or("state") == "failed" &&
              st_j.str_or("error").find("unexpectedly mid-match") != std::string::npos &&
              root_has_zero_staged(l),
              st_j.str_or("error"));
    }

    // Case 15 (S2): Game process killed -> host kills server + runs clean take_out (<2 s)
    {
        const fs::path r = tmp / "c15";
        make_fake_root(r);
        const int p = 27544;
        uint32_t fake_game_pid = 0;
        std::string sp_err;
        const bool g_ok = spawn_hidden({self_exe, "--fake-server", "20000"}, r, nullptr, &fake_game_pid, &sp_err);
        write_test_req(r, p, "n15", fake_game_pid);
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27544");
        const std::vector<std::string> fake_argv = {
            self_exe, "--fake-server", "20000",
            "--ready-root", r.string(), "--port", std::to_string(p), "--map", "mp_paris",
        };
        int sess_rc = -1;
        std::thread th([&]() { sess_rc = run_session(r, p, fake_game_pid, &fake_argv); });
        JsonVal ready_j;
        const bool reached_ready = wait_status_state(l.status_file, "ready", 5000, &ready_j);
        const uint32_t spid = static_cast<uint32_t>(ready_j.int_or("server_pid", 0));
        const bool had_other = other_map_placed(l);
        if (fake_game_pid != 0) kill_pid(fake_game_pid, 3000);
        th.join();
        std::string st_txt; JsonVal st_j;
        read_file_text(l.status_file, &st_txt);
        json_parse(st_txt, &st_j);
        check("c15-s2-game-killed-cleans-server-and-files",
              g_ok && reached_ready && had_other && spid != 0 && !pid_alive(spid) &&
              sess_rc == 0 && st_j.str_or("state") == "clean" && root_has_zero_staged(l),
              st_j.str_or("state"));
    }

    // Case 16 (S2): Host itself killed -> kill-on-close Job Object terminates server + --sweep cleans up
    {
        const fs::path r = tmp / "c16";
        make_fake_root(r);
        const int p = 27545;
        write_test_req(r, p, "n16");
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27545");
        uint32_t host_pid = 0;
        std::string sp_err;
        const bool h_ok = spawn_hidden(
            {self_exe, "--root", r.string(), "--session", std::to_string(p), "--selftest-fake-ready"},
            r, nullptr, &host_pid, &sp_err);
        JsonVal ready_j;
        const bool reached_ready = h_ok && wait_status_state(l.status_file, "ready", 5000, &ready_j);
        const uint32_t spid = static_cast<uint32_t>(ready_j.int_or("server_pid", 0));
        const bool had_other = other_map_placed(l);
        if (host_pid != 0) kill_pid(host_pid, 3000);
        // Wait briefly for Windows Job Object to reap fake server
        for (int k = 0; k < 20 && spid != 0 && pid_alive(spid); ++k) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        const bool server_reaped_by_job = (spid != 0 && !pid_alive(spid));
        std::string sw_msg;
        const bool sw_ok = sweep_root(r, &sw_msg, 5, 50);
        check("c16-s2-host-killed-job-kills-server-and-sweep",
              h_ok && reached_ready && had_other && server_reaped_by_job && sw_ok && root_has_zero_staged(l),
              sw_msg);
    }

    // Case 17 (S2): Known-good session still starts & cleans up cleanly right after every crash
    {
        const fs::path r = tmp / "c17";
        make_fake_root(r);
        const int p = 27546;
        write_test_req(r, p, "n17");
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27546");
        const std::vector<std::string> fake_argv = {
            self_exe, "--fake-server", "20000",
            "--ready-root", r.string(), "--port", std::to_string(p), "--map", "mp_paris",
        };
        int sess_rc = -1;
        std::thread th([&]() { sess_rc = run_session(r, p, 0, &fake_argv); });
        const bool reached_ready = wait_status_state(l.status_file, "ready", 5000);
        const bool had_other = other_map_placed(l);
        write_test_req(r, p, "n17", 0, /*stop_flag=*/true);
        th.join();
        std::string st_txt; JsonVal st_j;
        read_file_text(l.status_file, &st_txt);
        json_parse(st_txt, &st_j);
        check("c17-s2-known-good-after-crashes",
              reached_ready && had_other && sess_rc == 0 && st_j.str_or("state") == "clean" && root_has_zero_staged(l),
              st_j.str_or("state"));
    }

    // ---- Per-session random bot names (cases c18..c21) ----

    // Case 18: 3 consecutive 12-bot sessions -> analytical expected overlap vs observed,
    // known-bad static 12/12 contrast, 19/19 lean family coverage, interleaved lean spread, <=15 char limit.
    {
        // Build a 124-name owner pool (matching live bots.txt scale, incl. Nasenbluten Easter egg) + invalid noise
        std::ostringstream owner_raw;
        owner_raw << "# owner comment\r\nNasenbluten\r\nWayTooLongBotNameOver15Chars\r\n";
        for (int i = 0; i < 123; ++i) {
            owner_raw << "OwnerBot_" << (100 + i) << "\r\n";
        }
        const std::vector<std::string> owner_pool = parse_bots_txt_lines(owner_raw.str());
        const bool owner_parsed_ok =
            (owner_pool.size() == 124) &&
            std::find(owner_pool.begin(), owner_pool.end(), "Nasenbluten") != owner_pool.end();

        // Verify all 19 lean families can generate valid classified names
        std::mt19937_64 fam_rng(0x57B07001ULL);
        int fam_ok_count = 0;
        for (int f = 0; f < kLeanFamilyCount; ++f) {
            const std::string c = namegen_detail::make_lean_candidate(f, fam_rng);
            if (!c.empty() && is_valid_bot_name(c) && classify_name_family(c) == f) ++fam_ok_count;
        }

        // Verify spaces, [TAG] clan tags, and Nasenbluten Easter egg pass validation, while IW5-unsafe forms are rejected
        const bool fmt_ok =
            is_valid_bot_name("just a guy") &&
            is_valid_bot_name("[DE] markus89") &&
            is_valid_bot_name("[BROS] Mitch") &&
            is_valid_bot_name("aim.exe") &&
            is_valid_bot_name("Nasenbluten") &&
            !is_valid_bot_name("WayTooLongBotNameOver15Chars") &&
            !is_valid_bot_name(" leading") &&
            !is_valid_bot_name("trailing ") &&
            !is_valid_bot_name("two  spaces") &&
            !is_valid_bot_name("[Unclosed") &&
            !is_valid_bot_name("[] empty") &&
            !is_valid_bot_name("[TOO_LONG] x") &&
            !is_valid_bot_name("bad;name") &&
            !is_valid_bot_name("bad^1name");

        const double exp_ov = expected_pair_overlap(12, static_cast<int>(owner_pool.size()), kDefaultOwnerNameSharePct);
        std::array<GeneratedRoster, 3> rosters;
        bool all_valid = true;
        bool all_spread_ok = true;
        for (int s = 0; s < 3; ++s) {
            rosters[s] = generate_session_roster(
                kDefaultRosterSize, owner_pool, kDefaultOwnerNameSharePct,
                0xC0FFEE0000000001ULL + static_cast<uint64_t>(s) * 0x9E3779B97F4A7C15ULL);
            std::set<std::string> uniq;
            if (rosters[s].names.size() != kDefaultRosterSize) all_valid = false;
            for (const auto& nm : rosters[s].names) {
                if (!is_valid_bot_name(nm) || !uniq.insert(ascii_lower(nm)).second) all_valid = false;
            }
            if (rosters[s].distinct_families_first12 < 4 || rosters[s].distinct_families_first12 > 7 ||
                rosters[s].max_family_repeat_first12 > 2 || rosters[s].neutral_first12 < 5) {
                all_spread_ok = false;
            }
        }
        auto pair_overlap12 = [](const GeneratedRoster& a, const GeneratedRoster& b) -> int {
            std::set<std::string> sa;
            for (size_t i = 0; i < 12 && i < a.names.size(); ++i) sa.insert(ascii_lower(a.names[i]));
            int ov = 0;
            for (size_t i = 0; i < 12 && i < b.names.size(); ++i) {
                if (sa.count(ascii_lower(b.names[i]))) ++ov;
            }
            return ov;
        };
        const int ov01 = pair_overlap12(rosters[0], rosters[1]);
        const int ov12 = pair_overlap12(rosters[1], rosters[2]);
        const int ov02 = pair_overlap12(rosters[0], rosters[2]);
        // Known-bad contrast: static bots.txt always serves the same first 12 names (12/12 overlap)
        GeneratedRoster static_a;
        static_a.names.assign(owner_pool.begin(), owner_pool.begin() + 12);
        const int static_ov = pair_overlap12(static_a, static_a);

        // Verify strict match-level femboy policy across 0%, 10% (500 seeds), and 100% (count=6, 17, 24)
        // plus Nasenbluten classification into femboy_fam so it is gated identically.
        const int fem_fam = find_lean_family_idx("femboy");
        bool fem_policy_ok = (fem_fam >= 0) &&
                             (classify_name_family("nasenbluten") == fem_fam) &&
                             (classify_name_family("Nasenbluten") == fem_fam) &&
                             (classify_name_family("[TTV] Nasenbluten") == fem_fam) &&
                             (classify_name_family("Knife_Cat") == fem_fam) &&
                             (classify_name_family("KnifeUwU") == fem_fam) &&
                             !is_femboy_name("Kowalski");
        // 0% -> 0 femboy names across 50 seeds (even with Nasenbluten in owner_pool)
        for (int t = 0; t < 50 && fem_policy_ok; ++t) {
            const uint64_t fseed = 0xFE0B000000000001ULL + static_cast<uint64_t>(t) * 0x9E3779B97F4A7C15ULL;
            const GeneratedRoster r0 = generate_session_roster(24, owner_pool, kDefaultOwnerNameSharePct, fseed, 0);
            for (const auto& nm : r0.names) {
                if (classify_name_family(nm) == fem_fam || is_femboy_name(nm)) fem_policy_ok = false;
            }
        }
        // 100% -> EXACTLY 1 femboy name for count=6, count=17, and count=24 (never 0, never >=2, not always slot 0)
        std::set<size_t> fem_slots_6;
        for (int t = 0; t < 50 && fem_policy_ok; ++t) {
            const uint64_t fseed = 0xFE0B010000000001ULL + static_cast<uint64_t>(t) * 0x9E3779B97F4A7C15ULL;
            for (size_t cnt : {size_t(6), size_t(17), size_t(24)}) {
                const GeneratedRoster r100 = generate_session_roster(cnt, owner_pool, kDefaultOwnerNameSharePct, fseed, 100);
                int fcnt = 0;
                for (size_t i = 0; i < r100.names.size(); ++i) {
                    if (classify_name_family(r100.names[i]) == fem_fam || is_femboy_name(r100.names[i])) {
                        ++fcnt;
                        if (cnt == 6) fem_slots_6.insert(i);
                    }
                }
                if (fcnt != 1) fem_policy_ok = false;
            }
        }
        if (fem_slots_6.size() < 3) fem_policy_ok = false;  // shuffled, never stuck on slot 0
        // 10% across 500 seeds -> empirical rate 4%..18% (20..90/500), every lobby has 0 or 1 (never >=2)
        int fem10_hits = 0;
        for (int t = 0; t < 500 && fem_policy_ok; ++t) {
            const uint64_t fseed = 0xFE0B100000000001ULL + static_cast<uint64_t>(t) * 0x9E3779B97F4A7C15ULL;
            const GeneratedRoster r10 = generate_session_roster(17, owner_pool, kDefaultOwnerNameSharePct, fseed, 10);
            int fcnt = 0;
            for (const auto& nm : r10.names) {
                if (classify_name_family(nm) == fem_fam || is_femboy_name(nm)) ++fcnt;
            }
            if (fcnt > 1) fem_policy_ok = false;
            if (fcnt == 1) ++fem10_hits;
        }
        if (fem10_hits < 20 || fem10_hits > 90) fem_policy_ok = false;

        char detail[256];
        std::snprintf(detail, sizeof(detail),
                      "exp_ov=%.3f obs=(%d,%d,%d)/12 static_bad=%d/12 fams=%d/%d spread=(%d,%d,%d) neut=(%d,%d,%d) maxrep=(%d,%d,%d) fem_ok=%d fem10=%d/500",
                      exp_ov, ov01, ov12, ov02, static_ov, fam_ok_count, kLeanFamilyCount,
                      rosters[0].distinct_families_first12, rosters[1].distinct_families_first12,
                      rosters[2].distinct_families_first12,
                      rosters[0].neutral_first12, rosters[1].neutral_first12, rosters[2].neutral_first12,
                      rosters[0].max_family_repeat_first12, rosters[1].max_family_repeat_first12,
                      rosters[2].max_family_repeat_first12, fem_policy_ok ? 1 : 0, fem10_hits);
        check("c18-s7-three-12bot-sessions-overlap-and-spread",
              owner_parsed_ok && fmt_ok && fem_policy_ok && fam_ok_count == kLeanFamilyCount && all_valid && all_spread_ok &&
              static_ov == 12 && ov01 <= 3 && ov12 <= 3 && ov02 <= 3 && exp_ov < 0.2,
              detail);
    }

    // Case 19 (S7 N1): Owner bots.txt backup + byte-identical restore, absent-before cleanup, & opt-out
    {
        // (a) Existing owner bots.txt restored byte-identically (CRLF + comments preserved)
        const fs::path r = tmp / "c19a";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27547; req.map_name = "mp_paris"; req.gametype = "dom";
        req.recipe_name = "bw_session_27547"; req.nonce = "n19a";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        const std::string owner_bytes = "# My custom bots.txt\r\nTTV_OwnerOne\r\nCozyOwnerTwo\r\n";
        write_file_atomic(l.bots_txt, owner_bytes);
        const std::string orig_sha = sha256_file(l.bots_txt);

        Manifest mf; SessionMarker mark; std::string err;
        const bool pre_ok = preflight(l, req, &mf, &err);
        const bool st_ok = pre_ok && stage_session(l, req, mf, &mark, &err);
        const bool changed_during = st_ok && fs::exists(l.bots_txt_bak) &&
                                    sha256_file(l.bots_txt_bak) == orig_sha &&
                                    sha256_file(l.bots_txt) != orig_sha &&
                                    mark.bots_txt_staged && mark.bots_txt_existed;
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        const bool restored_ok = rep.errors.empty() && fs::exists(l.bots_txt) &&
                                 sha256_file(l.bots_txt) == orig_sha && !fs::exists(l.bots_txt_bak);
        check("c19a-s7-owner-bots-txt-byte-identical-restore", changed_during && restored_ok,
              rep.errors.empty() ? "sha256 match" : rep.errors.front());

        // (b) No bots.txt before session -> generated bots.txt removed cleanly on take_out
        const fs::path r2 = tmp / "c19b";
        make_fake_root(r2);
        SessionRequest req2 = req;
        req2.port = 27548; req2.recipe_name = "bw_session_27548"; req2.nonce = "n19b";
        const SessionLayout l2 = make_layout(r2, req2.port, req2.map_name, req2.recipe_name);
        Manifest mf2; SessionMarker mark2; std::string err2;
        const bool st2 = preflight(l2, req2, &mf2, &err2) && stage_session(l2, req2, mf2, &mark2, &err2);
        const bool created_during = st2 && fs::exists(l2.bots_txt) && !fs::exists(l2.bots_txt_bak) &&
                                    mark2.bots_txt_staged && !mark2.bots_txt_existed;
        const TakeOutReport rep2 = take_out(l2, mark2, {}, 2, 10);
        check("c19b-s7-absent-bots-txt-cleaned-on-takeout",
              created_during && rep2.errors.empty() && !fs::exists(l2.bots_txt) && !fs::exists(l2.marker),
              rep2.errors.empty() ? "removed" : rep2.errors.front());

        // (c) Opt-out (random_names = false) leaves owner bots.txt completely untouched
        const fs::path r3 = tmp / "c19c";
        make_fake_root(r3);
        SessionRequest req3 = req;
        req3.port = 27549; req3.recipe_name = "bw_session_27549"; req3.nonce = "n19c";
        req3.random_names = false;
        const SessionLayout l3 = make_layout(r3, req3.port, req3.map_name, req3.recipe_name);
        write_file_atomic(l3.bots_txt, owner_bytes);
        Manifest mf3; SessionMarker mark3; std::string err3;
        const bool st3 = preflight(l3, req3, &mf3, &err3) && stage_session(l3, req3, mf3, &mark3, &err3);
        const bool untouched_during = st3 && !mark3.bots_txt_staged && !fs::exists(l3.bots_txt_bak) &&
                                      sha256_file(l3.bots_txt) == orig_sha;
        const TakeOutReport rep3 = take_out(l3, mark3, {}, 2, 10);
        check("c19c-s7-opt-out-leaves-bots-txt-untouched",
              untouched_during && rep3.errors.empty() && sha256_file(l3.bots_txt) == orig_sha);

        // (d) 512-line staged bots.txt headroom for BOTH random_names=true and random_names=false
        //     (with 30-line custom bots.txt + lobby_bots), <= 1 femboy, byte-identical owner restore,
        //     plus boundary-aware fox/cat/nya guard (Hellcat/Wildcat/Tomcat/Foxhole/Foxtrot/Tanya)!
        const bool fox_ok = !is_femboy_name("MuddyFoxhole") && !is_femboy_name("FoxholePhil") &&
                            !is_femboy_name("Hellcat") && !is_femboy_name("HellCat") &&
                            !is_femboy_name("Wildcat") && !is_femboy_name("WildCat") &&
                            !is_femboy_name("Tomcat") && !is_femboy_name("TomCat") &&
                            !is_femboy_name("DesertFox") && !is_femboy_name("RedFox") &&
                            !is_femboy_name("GrayFox") && !is_femboy_name("Foxtrot") &&
                            !is_femboy_name("Foxhound") && !is_femboy_name("Tanya") &&
                            is_femboy_name("fluffy fox") && is_femboy_name("uwu catboy") &&
                            is_femboy_name("CatboyKevlar") && is_femboy_name("NyaKitten");
        const fs::path r4 = tmp / "c19d";
        make_fake_root(r4);
        SessionRequest req4 = req;
        req4.port = 27551; req4.recipe_name = "bw_session_27551"; req4.nonce = "n19d";
        req4.random_names = false;
        req4.lobby_bots = {"CustomAlpha|10", "CustomBeta|12", "FloofyUwU|20"};
        const SessionLayout l4 = make_layout(r4, req4.port, req4.map_name, req4.recipe_name);
        std::string custom30;
        for (int ci = 1; ci <= 29; ++ci) custom30 += "CustomLine" + std::to_string(ci) + "\r\n";
        custom30 += "uwu_extra\r\n";
        write_file_atomic(l4.bots_txt, custom30);
        const std::string custom30_sha = sha256_file(l4.bots_txt);
        Manifest mf4; SessionMarker mark4; std::string err4;
        const bool st4 = preflight(l4, req4, &mf4, &err4) && stage_session(l4, req4, mf4, &mark4, &err4);
        std::string staged_raw4;
        read_file_text(l4.bots_txt, &staged_raw4);
        std::istringstream ss4(staged_raw4);
        std::string ln4;
        size_t staged_lines4 = 0;
        size_t fem_lines4 = 0;
        while (std::getline(ss4, ln4)) {
            if (!ln4.empty() && ln4.back() == '\r') ln4.pop_back();
            if (ln4.empty()) continue;
            ++staged_lines4;
            if (is_femboy_name(ln4)) ++fem_lines4;
        }
        const TakeOutReport rep4 = take_out(l4, mark4, {}, 2, 10);
        const bool restored4 = rep4.errors.empty() && sha256_file(l4.bots_txt) == custom30_sha &&
                               !fs::exists(l4.bots_txt_bak);
        check("c19d-512-headroom-custom-cycle-and-foxhole-guard",
              fox_ok && st4 && staged_lines4 == kStagedBotsTxtSize && fem_lines4 == 1 && restored4,
              "lines=" + std::to_string(staged_lines4) + " fem=" + std::to_string(fem_lines4));
    }

    // Case 20 (S7 N1): External edit to bots.txt during session is never clobbered
    {
        const fs::path r = tmp / "c20";
        make_fake_root(r);
        SessionRequest req;
        req.port = 27550; req.map_name = "mp_paris"; req.gametype = "dom";
        req.recipe_name = "bw_session_27550"; req.nonce = "n20";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        const std::string orig = "OriginalBot\r\n";
        const std::string ext_edit = "UserEditedDuringMatch\r\n";
        write_file_atomic(l.bots_txt, orig);
        const std::string orig_sha = sha256_file(l.bots_txt);
        Manifest mf; SessionMarker mark; std::string err;
        preflight(l, req, &mf, &err);
        stage_session(l, req, mf, &mark, &err);
        write_file_atomic(l.bots_txt, ext_edit);
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        std::string cur_txt;
        read_file_text(l.bots_txt, &cur_txt);
        // Never clobbered, original kept aside, and (2026-12-19) it no longer blocks every later session.
        std::string aside_sha;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(l.storage, ec)) {
            if (e.path().filename().string().rfind("bots.txt.bwded-bak.", 0) == 0) aside_sha = sha256_file(e.path());
        }
        check("c20-s7-external-bots-txt-edit-preserved",
              rep.errors.empty() && cur_txt == ext_edit && !fs::exists(l.bots_txt_bak) && aside_sha == orig_sha &&
              !fs::exists(l.marker),
              rep.errors.empty() ? "" : rep.errors.front());
    }

    // Case 21 (S7 N1): Host crash (TerminateProcess) + --sweep restores owner bots.txt byte-identically
    {
        const fs::path r = tmp / "c21";
        make_fake_root(r);
        const int p = 27551;
        write_test_req(r, p, "n21");
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27551");
        const std::string owner_bytes = "# Owner list before crash\r\nRushAlpha\r\nCampBeta\r\n";
        write_file_atomic(l.bots_txt, owner_bytes);
        const std::string orig_sha = sha256_file(l.bots_txt);

        uint32_t host_pid = 0;
        std::string sp_err;
        const bool h_ok = spawn_hidden(
            {self_exe, "--root", r.string(), "--session", std::to_string(p), "--selftest-fake-ready"},
            r, nullptr, &host_pid, &sp_err);
        JsonVal ready_j;
        const bool reached_ready = h_ok && wait_status_state(l.status_file, "ready", 5000, &ready_j);
        const bool swapped_live = reached_ready && fs::exists(l.bots_txt_bak) &&
                                  sha256_file(l.bots_txt) != orig_sha;
        const uint32_t spid = static_cast<uint32_t>(ready_j.int_or("server_pid", 0));
        if (host_pid != 0) kill_pid(host_pid, 3000);
        for (int k = 0; k < 20 && spid != 0 && pid_alive(spid); ++k) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        std::string sw_msg;
        const bool sw_ok = sweep_root(r, &sw_msg, 5, 50);
        check("c21-s7-crash-and-sweep-restores-owner-bots-txt",
              h_ok && swapped_live && sw_ok && root_has_zero_staged(l) &&
              fs::exists(l.bots_txt) && sha256_file(l.bots_txt) == orig_sha,
              sw_msg);
    }

    // ---- S4: End-of-match hold script & Next match cfg (case c22) ----
    {
        const fs::path r = tmp / "c22";
        make_fake_root(r);
        const std::string hold_bytes = "init() { }\n";
        const std::string nm_bytes =
            "{\"bots_nm_n\":\"2\",\"bots_nm_m0\":\"mp_dome Dome\",\"bots_nm_g\":\"3\","
            "\"bots_nm_g0\":\"war Team Deathmatch\",\"bots_nm_g1\":\"arena Arena\",\"bots_nm_g2\":\"dom Domination\","
            "\"bots_nm_r0_1\":\"timelimit 0,5 Match time\",\"bots_nm_r1_2\":\"scorelimit 0,50 Score target\"}\n";
        write_file_atomic(r / "plugins" / "bwded" / kHoldScriptName, hold_bytes);
        write_file_atomic(r / "plugins" / "bwded" / "nextmatch.json", nm_bytes);
        // Add both to manifest.json
        std::string mf_txt; JsonVal mf_j;
        read_file_text(r / "plugins" / "bwded" / "manifest.json", &mf_txt);
        json_parse(mf_txt, &mf_j);
        mf_j.obj["files"].obj[kHoldScriptName] = JsonVal::make_str(sha256_bytes(hold_bytes.data(), hold_bytes.size()));
        mf_j.obj["files"].obj["nextmatch.json"] = JsonVal::make_str(sha256_bytes(nm_bytes.data(), nm_bytes.size()));
        write_file_atomic(r / "plugins" / "bwded" / "manifest.json", json_dump(mf_j) + "\n");

        SessionRequest req;
        req.port = 27552; req.map_name = "mp_paris"; req.gametype = "dom";
        req.recipe_name = "bw_session_27552"; req.nonce = "445566";
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf; SessionMarker mark; std::string err;
        const bool pre_ok = preflight(l, req, &mf, &err);
        const bool st_ok = pre_ok && stage_session(l, req, mf, &mark, &err);
        std::string cfg_txt;
        read_file_text(l.cfg, &cfg_txt);
        const bool staged_ok = st_ok && fs::exists(l.hold_script) &&
                               cfg_txt.find("set bots_nm_n \"2\"") != std::string::npos &&
                               cfg_txt.find("set bots_nm_m0 \"mp_dome Dome\"") != std::string::npos &&
                               cfg_txt.find("set bots_log_mirror \"1\"") != std::string::npos;
        // The lobby's mode comes first, so a map pick keeps it. Arena has no rules file, so it is left out, and
        // there are no rule rows.
        check("c22-page-lobby-mode-first",
              cfg_txt.find("set bots_nm_g \"2\"\n") != std::string::npos &&
              cfg_txt.find("set bots_nm_g0 \"dom Domination\"\n") != std::string::npos &&
              cfg_txt.find("set bots_nm_g1 \"war Team Deathmatch\"\n") != std::string::npos &&
              cfg_txt.find("bots_nm_g2") == std::string::npos && cfg_txt.find("bots_nm_r") == std::string::npos);
        const auto table = load_nextmatch_dvars(l.nextmatch_json);
        const auto page_gun = session_page_dvars(table, "gun");
        const auto page_arena = session_page_dvars(table, "arena");
        check("c22-page-other-lobbies-and-no-table",
              page_gun.at("bots_nm_g") == "3" && page_gun.at("bots_nm_g0") == "gun gun" &&
              page_gun.at("bots_nm_g1") == "war Team Deathmatch" && page_gun.at("bots_nm_g2") == "dom Domination" &&
              page_gun.count("bots_nm_m0") == 1 && page_arena.at("bots_nm_g0") == "arena Arena" &&
              session_page_dvars({}, "dom").empty());
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        const bool clean_ok = rep.errors.empty() && root_has_zero_staged(l);

        // Known-bad: tampered nextmatch.json refused by preflight
        write_file_atomic(r / "plugins" / "bwded" / "nextmatch.json", "{\"bots_nm_n\":\"99\"}\n");
        std::string err_tamper;
        const bool tamper_refused = !preflight(l, req, &mf, &err_tamper) &&
                                    err_tamper.find("nextmatch.json") != std::string::npos;
        check("c22-s4-hold-script-and-nextmatch-cfg", staged_ok && clean_ok && tamper_refused,
              tamper_refused ? err_tamper : err);
    }

    // Case 28 (Release Plan Sec 2): Running-game process check matches plutonium-bootstrapper-win32.exe
    {
        const bool match_ok =
            is_plutonium_game_exe("plutonium-bootstrapper-win32.exe") &&
            is_plutonium_game_exe("PLUTONIUM-BOOTSTRAPPER-WIN32.EXE") &&
            is_plutonium_game_exe("D:\\Plutonium\\bin\\plutonium-bootstrapper-win32.exe") &&
            is_plutonium_game_exe("iw5mp.exe") &&
            !is_plutonium_game_exe("notepad.exe") &&
            !is_plutonium_game_exe("python.exe") &&
            is_plutonium_or_launcher_exe("plutonium.exe") &&
            is_plutonium_or_launcher_exe("plutonium-launcher-win32.exe");
        const auto pids = find_running_game_pids(/*include_launcher=*/false, GetCurrentProcessId());
        (void)pids;
        check("c28-plutonium-bootstrapper-process-check", match_ok);
    }

    // Case 29 (Release Plan Sec 5): Playtest cfg dvars, !bug bookmark parsing, +-45 s slicing,
    // privacy scrubbing, <10 MB ZIP + .gz packer, demo embed/sidecar split, and rolling 5-report / size prune.
    {
        // 29a. Standard IEEE CRC-32 check vector
        check("c29a-crc32-vector", crc32_bytes("123456789", 9) == 0xCBF43926u);

        // 29b. Playtest toggle gates bots_debug_trace / theater dvars in session cfg
        SessionRequest pt_req;
        pt_req.port = 27558; pt_req.map_name = "mp_dome"; pt_req.gametype = "dom";
        pt_req.recipe_name = "bw_session_27558"; pt_req.playtest_feedback = true;
        const std::string cfg_pt = render_session_cfg(pt_req, false, nullptr, {}, fs::path("D:/tmp/trace_27558"));
        pt_req.playtest_feedback = false;
        const std::string cfg_off = render_session_cfg(pt_req, false, nullptr, {}, fs::path("D:/tmp/trace_27558"));
        check("c29b-playtest-cfg-dvars",
              cfg_pt.find("set bots_debug_trace \"1\"") != std::string::npos &&
              cfg_pt.find("set bots_debug_trace_dir \"D:/tmp/trace_27558\"") != std::string::npos &&
              cfg_pt.find("set bots_stuck_log \"1\"") != std::string::npos &&
              cfg_pt.find("set bots_stuck_log_dir \"D:/tmp/trace_27558\"") != std::string::npos &&
              cfg_pt.find("set theater_active \"1\"") != std::string::npos &&
              cfg_pt.find("set cl_demo_enabled \"1\"") != std::string::npos &&
              cfg_off.find("bots_debug_trace") == std::string::npos &&
              cfg_off.find("bots_stuck_log") == std::string::npos &&
              cfg_off.find("theater_active") == std::string::npos);

        // 29c. Privacy scrubber strips usernames, drive/UNC paths, IPv4, IPv6
        const std::string synthetic_user = "SecretTester99";
        const std::string drive_sample = std::string(1, 'C') + ":\\Users\\" + synthetic_user + "\\Desktop\\secret.txt";
        const std::string raw_pii =
            "User " + synthetic_user + " path=" + drive_sample +
            " unc=\\\\FILESVR\\share\\dump.txt ip4=192.168.42.77 pub=203.0.113.5 ip6=[2001:db8::42] map=mp_dome";
        const std::string clean_pii = scrub_privacy_text(raw_pii, {synthetic_user});
        check("c29c-privacy-scrubber",
              clean_pii.find(synthetic_user) == std::string::npos &&
              clean_pii.find("192.168.42.77") == std::string::npos &&
              clean_pii.find("203.0.113.5") == std::string::npos &&
              clean_pii.find("2001:db8::42") == std::string::npos &&
              clean_pii.find("FILESVR") == std::string::npos &&
              clean_pii.find("Desktop") == std::string::npos &&
              clean_pii.find("map=mp_dome") != std::string::npos,
              clean_pii);

        // 29d. !bug bookmark parsing + +-45 s slicing + <10 MB ZIP + small vs oversized demo handling
        const fs::path pt_root = tmp / "c29";
        const fs::path trace_dir = pt_root / "trace";
        const fs::path rep_dir = pt_root / "reports";
        fs::create_directories(trace_dir, ec);

        std::ostringstream bbox;
        bbox << "{\"k\":\"head\",\"map\":\"mp_favela\",\"gametype\":\"sd\"}\n";
        bbox << "{\"k\":\"rules\",\"version\":1}\n";
        for (int sec = 0; sec <= 300; ++sec) {
            const int64_t ms = static_cast<int64_t>(sec) * 1000;
            bbox << "{\"k\":\"step\",\"step\":" << (sec + 1) << ",\"ms\":" << ms
                 << ",\"note\":\"owner=" << synthetic_user << " ip=10.0.0.9\"}\n";
        }
        write_file_atomic(trace_dir / "mp_favela-1234-1-001.bbox.jsonl", bbox.str());

        const std::string glog_bm =
            "  2:30 Bot Warfare bookmark: t 150000 map mp_favela mode sd pos 120,-45,16 bot 4 ref viewed note bot stuck on stairs by " +
            synthetic_user + " 192.168.1.9\n";
        const auto bms = parse_bookmarks_from_glog(glog_bm);
        check("c29d-bookmark-parse",
              bms.size() == 1 && bms[0].t_ms == 150000 && bms[0].map_name == "mp_favela" &&
              bms[0].bot_slot == 4 && bms[0].bot_ref == "viewed" &&
              bms[0].note.find("stuck on stairs") != std::string::npos);

        // Slice directly to verify exact +-45 s bounds (105000..195000 kept, 10000 & 290000 dropped)
        std::vector<std::string> lines;
        {
            std::istringstream ls(bbox.str());
            std::string ln;
            while (std::getline(ls, ln)) lines.push_back(ln);
        }
        const SliceResult sl = slice_bbox_lines(lines, bms, kBookmarkHalfWindowMs, 4 * 1024 * 1024, {synthetic_user});
        check("c29e-slice-45s-window",
              sl.jsonl.find("\"k\":\"head\"") != std::string::npos &&
              sl.jsonl.find("\"k\":\"BOOKMARK\"") != std::string::npos &&
              sl.jsonl.find("\"ms\":105000") != std::string::npos &&
              sl.jsonl.find("\"ms\":195000") != std::string::npos &&
              sl.jsonl.find("\"ms\":10000,") == std::string::npos &&
              sl.jsonl.find("\"ms\":290000,") == std::string::npos &&
              sl.jsonl.find(synthetic_user) == std::string::npos &&
              sl.jsonl.find("10.0.0.9") == std::string::npos);

        // Small demo -> embedded inside ZIP; oversized demo -> sidecar .demo beside ZIP
        const fs::path small_demo = pt_root / "small.demo";
        write_file_atomic(small_demo, std::string(4096, 'D'));

        PackReportOptions opts;
        opts.reports_dir = rep_dir;
        opts.trace_dir = trace_dir;
        opts.demo_path = small_demo;
        opts.map_name = "mp_favela";
        opts.gametype = "sd";
        opts.fs_game = "mods/bwr_beta";
        opts.date_stamp = "20261203_230001";
        opts.glog_text = glog_bm;
        opts.botnav_log_text = "state ready\npoly map mp_favela: loaded [" + drive_sample + "]\n";
        opts.bot_dvars["bots_skill"] = "2";
        opts.extra_usernames = {synthetic_user};

        const PackReportResult pr1 = pack_playtest_report(opts);
        std::string zip_raw;
        read_file_text(pr1.zip_path, &zip_raw);
        check("c29f-pack-small-demo-embedded",
              pr1.ok && pr1.demo_embedded && pr1.zip_bytes > 64 && pr1.zip_bytes < kMaxDiscordZipBytes &&
              fs::is_regular_file(pr1.full_trace_gz_path) &&
              zip_raw.size() >= 4 && zip_raw[0] == 'P' && zip_raw[1] == 'K' &&
              zip_raw.find(synthetic_user) == std::string::npos,
              pr1.error);

        // Oversized demo (random incompressible bytes > max_zip_with_demo_bytes) -> saved as sidecar
        const fs::path big_demo = pt_root / "big.demo";
        {
            std::vector<uint8_t> noise(64 * 1024);
            std::mt19937 rng(0x12345678u);
            for (auto& b : noise) b = static_cast<uint8_t>(rng() & 0xFFu);
            std::ofstream fout(big_demo, std::ios::binary | std::ios::trunc);
            fout.write(reinterpret_cast<const char*>(noise.data()), static_cast<std::streamsize>(noise.size()));
        }
        opts.demo_path = big_demo;
        opts.date_stamp = "20261203_230002";
        opts.max_zip_with_demo_bytes = 32 * 1024;  // small test budget so 64 KB noise demo spills to sidecar
        const PackReportResult pr2 = pack_playtest_report(opts);
        check("c29g-pack-large-demo-sidecar",
              pr2.ok && !pr2.demo_embedded && !pr2.sidecar_demo_path.empty() &&
              fs::is_regular_file(pr2.sidecar_demo_path) && pr2.zip_bytes < kMaxDiscordZipBytes,
              pr2.error);

        // 29h. Rolling auto-prune: 7 reports -> pruned to last 5; tight byte cap -> pruned further
        const fs::path prune_dir = pt_root / "prune_test";
        fs::create_directories(prune_dir, ec);
        for (int idx = 1; idx <= 7; ++idx) {
            const std::string st = "match_20261203_23000" + std::to_string(idx) + "_mp_dome_dom";
            write_file_atomic(prune_dir / (st + ".zip"), std::string(10000, 'Z'));
            write_file_atomic(prune_dir / (st + ".bbox.jsonl.gz"), std::string(5000, 'G'));
        }
        const PruneSummary ps_cnt = prune_reports_dir(prune_dir, 5, 500ull * 1024 * 1024);
        const bool kept_5 = (ps_cnt.groups_kept == 5 && ps_cnt.groups_removed == 2 &&
                             !fs::exists(prune_dir / "match_20261203_230001_mp_dome_dom.zip") &&
                             !fs::exists(prune_dir / "match_20261203_230002_mp_dome_dom.bbox.jsonl.gz") &&
                             fs::exists(prune_dir / "match_20261203_230007_mp_dome_dom.zip"));
        const PruneSummary ps_bytes = prune_reports_dir(prune_dir, 5, 35000);  // 15 KB per group -> keeps 2 (30 KB)
        check("c29h-prune-5-reports-and-size-cap",
              kept_5 && ps_bytes.groups_kept == 2 && ps_bytes.bytes_kept <= 35000 &&
              fs::exists(prune_dir / "match_20261203_230006_mp_dome_dom.zip") &&
              fs::exists(prune_dir / "match_20261203_230007_mp_dome_dom.zip"));
    }

    // Case 30 (Lobby Roster): lobby_bots JSON parse, session cfg bw_lobby_bot1..N emission,
    // bots.txt prefix ordering (both random_names=true and false), and byte-identical restore.
    {
        const fs::path r = tmp / "c30";
        make_fake_root(r);
        const std::string orig_bots = "OwnerAlpha\nOwnerBeta\nOwnerGamma\n";
        write_file_atomic(r / "storage" / "iw5" / "bots.txt", orig_bots);
        const std::string orig_sha = sha256_file(r / "storage" / "iw5" / "bots.txt");

        JsonVal j = JsonVal::make_obj();
        j.obj["port"] = JsonVal::make_int(27560);
        j.obj["map"] = JsonVal::make_str("mp_paris");
        j.obj["gametype"] = JsonVal::make_str("dom");
        j.obj["recipe"] = JsonVal::make_str("bw_session_27560");
        j.obj["game_dir"] = JsonVal::make_str("C:/game/iw5");
        j.obj["nonce"] = JsonVal::make_str("lobby30");
        j.obj["random_names"] = JsonVal::make_bool(true);
        JsonVal larr = JsonVal::make_arr();
        larr.arr.push_back(JsonVal::make_str("LobbyFirst|veteran|61|4"));
        larr.arr.push_back(JsonVal::make_str("LobbySecond|unc|72|9"));
        larr.arr.push_back(JsonVal::make_str("OwnerAlpha|rookie|7|0"));
        larr.arr.push_back(JsonVal::make_str("LobbyFourth|legend|79|14"));
        j.obj["lobby_bots"] = std::move(larr);
        const fs::path req_p = r / "storage" / "iw5" / "bwded" / "request.json";
        write_file_atomic(req_p, json_dump(j) + "\n");

        SessionRequest req;
        std::string err;
        const bool parsed_ok = parse_request_file(req_p, &req, &err) && req.lobby_bots.size() == 4;
        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf;
        SessionMarker mark;
        const bool staged_ok = parsed_ok && preflight(l, req, &mf, &err) && stage_session(l, req, mf, &mark, &err);

        std::string cfg_txt, staged_bots;
        read_file_text(l.cfg, &cfg_txt);
        read_file_text(l.bots_txt, &staged_bots);
        const auto staged_lines = parse_bots_txt_lines(staged_bots);
        const bool cfg_ok = cfg_txt.find("set bw_lobby_count \"4\"") != std::string::npos &&
                            cfg_txt.find("set bw_lobby_bot1 \"LobbyFirst|veteran|61|4\"") != std::string::npos &&
                            cfg_txt.find("set bw_lobby_bot2 \"LobbySecond|unc|72|9\"") != std::string::npos &&
                            cfg_txt.find("set bw_lobby_bot3 \"OwnerAlpha|rookie|7|0\"") != std::string::npos &&
                            cfg_txt.find("set bw_lobby_bot4 \"LobbyFourth|legend|79|14\"") != std::string::npos;
        const bool prefix_ok = staged_lines.size() >= 18 &&
                               staged_lines[0] == "LobbyFirst" &&
                               staged_lines[1] == "LobbySecond" &&
                               staged_lines[2] == "OwnerAlpha" &&
                               staged_lines[3] == "LobbyFourth";

        // Verify OwnerAlpha is not duplicated in staged bots.txt
        int owner_alpha_cnt = 0;
        for (const auto& nm : staged_lines) {
            if (ascii_lower(nm) == "owneralpha") ++owner_alpha_cnt;
        }
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        const bool restored_ok = rep.errors.empty() && sha256_file(l.bots_txt) == orig_sha && !fs::exists(l.bots_txt_bak);
        check("c30-lobby-bots-cfg-prefix-and-restore",
              staged_ok && cfg_ok && prefix_ok && owner_alpha_cnt == 1 && restored_ok,
              err);

        // Also test random_names=false with lobby_bots still staging prefix + restoring owner bots.txt
        req.random_names = false;
        SessionMarker mark2;
        std::string err2;
        const bool staged2 = preflight(l, req, &mf, &err2) && stage_session(l, req, mf, &mark2, &err2);
        std::string staged_bots2;
        read_file_text(l.bots_txt, &staged_bots2);
        const auto lines2 = parse_bots_txt_lines(staged_bots2);
        const TakeOutReport rep2 = take_out(l, mark2, {}, 2, 10);
        check("c30b-lobby-bots-random-off-prefix-and-restore",
              staged2 && lines2.size() >= 18 &&
              lines2[0] == "LobbyFirst" && lines2[1] == "LobbySecond" &&
              rep2.errors.empty() && sha256_file(l.bots_txt) == orig_sha,
              err2);

        // 30c: random_names=false with 18-name custom bots.txt (incl. fox/cat handles) stages ZERO generated names
        const std::vector<std::string> custom18 = {
            "AlphaOne", "BravoTwo", "Charlie3", "DeltaFour", "EchoFive", "GolfSix",
            "Hotel7", "India8", "Juliet9", "Kilo10", "Lima11", "Mike12",
            "Oscar13", "Papa14", "Quebec15", "Romeo16", "FoxHound", "BlackCat",
        };
        std::set<std::string> custom18_set;
        std::ostringstream custom18_ss;
        for (const auto& nm : custom18) {
            custom18_set.insert(ascii_lower(nm));
            custom18_ss << nm << "\n";
        }
        write_file_atomic(l.bots_txt, custom18_ss.str());
        const std::string custom18_sha = sha256_file(l.bots_txt);
        SessionRequest req3 = req;
        req3.random_names = false;
        req3.lobby_bots = {"AlphaOne|regular|15|0", "FoxHound|veteran|42|1", "Romeo16|casual|8|0"};
        SessionMarker mark3;
        std::string err3;
        const bool staged3 = preflight(l, req3, &mf, &err3) && stage_session(l, req3, mf, &mark3, &err3);
        std::string staged_bots3;
        read_file_text(l.bots_txt, &staged_bots3);
        const auto lines3 = parse_bots_txt_lines(staged_bots3);
        bool all_from_owner = (lines3.size() == 18);
        for (const auto& nm : lines3) {
            if (custom18_set.find(ascii_lower(nm)) == custom18_set.end()) all_from_owner = false;
        }
        const TakeOutReport rep3 = take_out(l, mark3, {}, 2, 10);
        check("c30c-random-off-full-owner-pool-zero-generated",
              staged3 && all_from_owner &&
              lines3[0] == "AlphaOne" && lines3[1] == "FoxHound" && lines3[2] == "Romeo16" &&
              rep3.errors.empty() && sha256_file(l.bots_txt) == custom18_sha,
              err3);
    }

    // Case 31 (Custom Maps): custom maps (hyphenated mp_nuketown-v2, non-hanging unbaked map,
    // non-fatal usermaps/ sidecar REFUSED vs fatal stock sidecar REFUSED, bots_nm_* usermaps append).
    {
        const std::string glog_ok =
            "  0:00 ------------------------------------------------------------\n"
            "  0:00 InitGame\n"
            "  0:00 Bot Warfare: weapon table ok, builtin registered at init\n";

        // 31a. Hyphenated map name allowed; unsafe traversal & bare mp_ rejected; friendly MW2/CoD4 overrides + fallback
        check("c31a-hyphenated-map-validation",
              is_safe_map_name("mp_nuketown-v2") &&
              !is_safe_map_name("../bad") && !is_safe_map_name("mp_") &&
              format_custom_map_label("mp_nuketown-v2") == "Nuketown V2 (Custom)" &&
              format_custom_map_label("mp_afghan") == "Afghan (Custom)" &&
              format_custom_map_label("mp_abandon") == "Carnival (Custom)" &&
              format_custom_map_label("mp_boneyard") == "Scrapyard (Custom)" &&
              format_custom_map_label("mp_brecourt") == "Wasteland (Custom)" &&
              format_custom_map_label("MP_CHECKPOINT") == "Karachi (Custom)" &&
              format_custom_map_label("mp_compact") == "Salvage (Custom)" &&
              format_custom_map_label("mp_complex") == "Bailout (Custom)" &&
              format_custom_map_label("mp_fuel2") == "Fuel (Custom)" &&
              format_custom_map_label("mp_trailerpark") == "Trailer Park (Custom)" &&
              format_custom_map_label("mp_derail") == "Derail (Custom)" &&
              format_custom_map_label("mp_estate") == "Estate (Custom)" &&
              format_custom_map_label("mp_overgrown") == "Overgrown (Custom)" &&
              format_custom_map_label("mp_underpass") == "Underpass (Custom)" &&
              format_custom_map_label("mp_vacant") == "Vacant (Custom)" &&
              format_custom_map_label("mp_subbase") == "Sub Base (Custom)" &&
              format_custom_map_label("mp_cargoship") == "Wet Work (Custom)" &&
              format_custom_map_label("mp_citystreets") == "District (Custom)" &&
              format_custom_map_label("mp_convoy") == "Ambush (Custom)" &&
              format_custom_map_label("mp_farm") == "Downpour (Custom)" &&
              format_custom_map_label("mp_carentan") == "Chinatown (Custom)" &&
              format_custom_map_label("mp_crash_snow") == "Winter Crash (Custom)");

        // 31b. Unbaked custom map ("poly map <map>: no file") reaches ready without hanging
        const std::string unbaked_log =
            "state ready\n"
            "state served\n"
            "poly map mp_nuketown-v2: no file [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.bna]\n"
            "bsk1 mp_nuketown-v2: REFUSED [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.bsk1]: no paired .bna/.btz/.btc1 loaded\n";
        const ReadyCheck rc_unbaked = check_ready_logs(unbaked_log, glog_ok, "mp_nuketown-v2");
        check("c31b-unbaked-map-ready-no-hang",
              rc_unbaked.ready && rc_unbaked.fatal.empty(),
              rc_unbaked.fatal.empty() ? rc_unbaked.waiting_for : rc_unbaked.fatal);

        // 31c. usermaps/ sidecar REFUSED after poly map loaded is non-fatal; stock sidecar REFUSED & poly REFUSED stay fatal
        const std::string usermap_sidecar_log =
            "state ready\n"
            "state served\n"
            "poly map mp_nuketown-v2: loaded [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.bna]\n"
            "eyes bvo1 mp_nuketown-v2: REFUSED [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.bvo1]: unsupported BVO1 version\n"
            "btz mp_nuketown-v2: REFUSED [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.btz]: BTZ header FNV mismatch\n"
            "btc1 mp_nuketown-v2: REFUSED [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.btc1]: version mismatch\n"
            "bsk1 mp_nuketown-v2: REFUSED [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.bsk1]: version mismatch\n"
            "bnm1 mp_nuketown-v2: REFUSED [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.bnm1]: hash mismatch\n";
        const ReadyCheck rc_um = check_ready_logs(usermap_sidecar_log, glog_ok, "mp_nuketown-v2");

        const std::string stock_sidecar_log =
            "state ready\n"
            "state served\n"
            "poly map mp_paris: loaded [C:\\plutonium\\plugins\\botnav\\mp_paris.bna]\n"
            "btz mp_paris: REFUSED [C:\\plutonium\\plugins\\botnav\\mp_paris.btz]: BTZ payload FNV mismatch\n";
        const ReadyCheck rc_stock = check_ready_logs(stock_sidecar_log, glog_ok, "mp_paris");

        const std::string poly_bad_log =
            "state ready\n"
            "state served\n"
            "poly map mp_nuketown-v2: REFUSED [C:\\game\\usermaps\\mp_nuketown-v2\\botnav\\mp_nuketown-v2.bna]: bad magic\n";
        const ReadyCheck rc_poly_bad = check_ready_logs(poly_bad_log, glog_ok, "mp_nuketown-v2");

        check("c31c-usermaps-sidecar-nonfatal-stock-fatal",
              rc_um.ready && rc_um.fatal.empty() &&
              !rc_stock.ready && rc_stock.fatal.find("btz mp_paris: REFUSED") != std::string::npos &&
              !rc_poly_bad.ready && rc_poly_bad.fatal.find("poly map mp_nuketown-v2: REFUSED") != std::string::npos);

        // 31d. bwded-host scans installed .ff files (zone/<lang|dlc>, storage/zone, usermaps) to filter
        // nextmatch.json down to installed maps and appends valid custom maps with friendly labels.
        const fs::path r = tmp / "c31";
        make_fake_root(r);
        write_file_atomic(r / "game" / "zone" / "english" / "mp_dome.ff", "ff");
        write_file_atomic(r / "game" / "zone" / "dlc" / "mp_terminal_cls.ff", "ff");
        write_file_atomic(r / "storage" / "iw5" / "zone" / "mp_nuked.ff", "ff");
        write_file_atomic(r / "storage" / "iw5" / "usermaps" / "mp_nuketown-v2" / "mp_nuketown-v2.ff", "ff");
        write_file_atomic(r / "storage" / "iw5" / "usermaps" / "mp_boneyard" / "mp_boneyard.ff", "ff");
        fs::create_directories(r / "storage" / "iw5" / "usermaps" / "mp_missing_ff", ec);
        write_file_atomic(r / "storage" / "iw5" / "usermaps" / "bad_map" / "bad_map.ff", "ff");
        JsonVal nm = JsonVal::make_obj();
        nm.obj["bots_nm_n"] = JsonVal::make_str("4");
        nm.obj["bots_nm_m0"] = JsonVal::make_str("mp_dome Dome");
        nm.obj["bots_nm_m1"] = JsonVal::make_str("mp_italy Piazza");
        nm.obj["bots_nm_m2"] = JsonVal::make_str("mp_nuked Nuketown");
        nm.obj["bots_nm_m3"] = JsonVal::make_str("mp_terminal_cls Terminal");
        nm.obj["bots_nm_g"] = JsonVal::make_str("2");
        nm.obj["bots_nm_g0"] = JsonVal::make_str("war Team Deathmatch");
        nm.obj["bots_nm_g1"] = JsonVal::make_str("dom Domination");
        write_file_atomic(r / "plugins" / "bwded" / "nextmatch.json", json_dump(nm) + "\n");

        SessionRequest req;
        req.port = 27561;
        req.map_name = "mp_nuketown-v2";
        req.gametype = "dom";
        req.recipe_name = "bw_session_27561";
        req.game_dir = (r / "game").string();
        req.nonce = "um31";
        write_file_atomic(r / "game" / "usermaps" / "mp_compact" / "mp_compact.ff", "ff");

        const SessionLayout l = make_layout(r, req.port, req.map_name, req.recipe_name);
        Manifest mf;
        SessionMarker mark;
        std::string err;
        const bool ok_stage = preflight(l, req, &mf, &err) && stage_session(l, req, mf, &mark, &err);
        std::string cfg_txt;
        read_file_text(l.cfg, &cfg_txt);
        const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
        check("c31d-usermaps-and-installed-ff-filter-in-nextmatch-cfg",
              ok_stage && rep.errors.empty() &&
              cfg_txt.find("set sv_maprotation \"dsr bw_session_27561 map mp_nuketown-v2\"") != std::string::npos &&
              cfg_txt.find("set bots_nm_n \"6\"") != std::string::npos &&
              cfg_txt.find("set bots_nm_m0 \"mp_dome Dome\"") != std::string::npos &&
              cfg_txt.find("set bots_nm_m1 \"mp_nuked Nuketown\"") != std::string::npos &&
              cfg_txt.find("set bots_nm_m2 \"mp_terminal_cls Terminal\"") != std::string::npos &&
              cfg_txt.find("set bots_nm_m3 \"mp_boneyard Scrapyard (Custom)\"") != std::string::npos &&
              cfg_txt.find("set bots_nm_m4 \"mp_compact Salvage (Custom)\"") != std::string::npos &&
              cfg_txt.find("set bots_nm_m5 \"mp_nuketown-v2 Nuketown V2 (Custom)\"") != std::string::npos &&
              cfg_txt.find("mp_italy") == std::string::npos &&
              cfg_txt.find("mp_missing_ff") == std::string::npos &&
              cfg_txt.find("bad_map") == std::string::npos,
              err);

        // 31e. Safe fallback: empty installed_ffs OR 0-match installed_ffs keeps full table (never 0 maps)
        const auto nm_raw_map = load_nextmatch_dvars(l.nextmatch_json);
        const auto fb_empty = session_page_dvars(nm_raw_map, "war", {}, {});
        const auto fb_nomatch = session_page_dvars(nm_raw_map, "war", {}, {"mp_nonexistent"});
        check("c31e-installed-ff-empty-and-zeromatch-fallback",
              fb_empty.at("bots_nm_n") == "4" &&
              fb_empty.at("bots_nm_m1") == "mp_italy Piazza" &&
              fb_nomatch.at("bots_nm_n") == "4" &&
              fb_nomatch.at("bots_nm_m1") == "mp_italy Piazza");
    }

    // Case 32: Session stop & nonce-supersede guard + cancel-during-boot cleans up before reporting failed
    {
        SessionRequest same_go;
        same_go.nonce = "n100";
        same_go.stop_requested = false;
        SessionRequest same_stop = same_go;
        same_stop.stop_requested = true;
        SessionRequest newer_go;
        newer_go.nonce = "n200";
        newer_go.stop_requested = false;
        SessionRequest empty_nonce;
        empty_nonce.nonce = "";
        empty_nonce.stop_requested = false;
        check("c32a-request-stops-session-and-nonce-supersede",
              !request_stops_session(same_go, "n100") &&
              request_stops_session(same_stop, "n100") &&
              request_stops_session(newer_go, "n100") &&
              !request_stops_session(empty_nonce, "n100") &&
              !request_stops_session(same_go, ""));

        // Live cancel-during-boot: when status.json reaches "failed", zero staged files / marker remain on disk.
        const fs::path r = tmp / "c32b";
        make_fake_root(r);
        write_test_req(r, 27562, "n32b", 0, false);
        const SessionLayout l = make_layout(r, 27562, "mp_paris", "bw_session_27562");
        const std::vector<std::string> hang_argv = {self_exe, "--fake-server", "20000"};
        int session_rc = -1;
        std::thread host_thr([&]() { session_rc = run_session(r, 27562, 0, &hang_argv); });
        const bool reached_loading = wait_status_state(l.status_file, "loading", 4000);
        // Supersede with a newer nonce (simulates relaunch without explicit stop=true)
        write_test_req(r, 27562, "n32b_newer", 0, false);
        JsonVal fail_st;
        const bool reached_failed = wait_status_state(l.status_file, "failed", 6000, &fail_st);
        const bool clean_when_failed = reached_failed && root_has_zero_staged(l, /*allow_recipe=*/true) &&
                                       fs::exists(l.recipe);
        host_thr.join();
        check("c32b-boot-superseded-cleans-before-failed-status",
              reached_loading && reached_failed && clean_when_failed && session_rc != 0 &&
              fail_st.str_or("error").find("superseded") != std::string::npos,
              fail_st.str_or("error"));
    }

    // Case 33: Optional machine-local host.ini playtest_feedback=1 + blackbox_keep_dir archival & rolling 15-session prune
    {
        const fs::path c33 = tmp / "c33";
        const fs::path keep_root = c33 / "keep_bb";
        const fs::path ini_on = c33 / "host_on.ini";
        const fs::path ini_off = c33 / "host_off.ini";
        write_file_atomic(ini_on,
            "# machine-local settings\n"
            "playtest_feedback = 1\n"
            "blackbox_keep_dir = \"" + keep_root.generic_string() + "\"\n");
        write_file_atomic(ini_off, "playtest_feedback=0\n");

        const HostIniConfig cfg_on = read_host_ini_config(ini_on);
        const HostIniConfig cfg_off = read_host_ini_config(ini_off);
        const HostIniConfig cfg_absent = read_host_ini_config(c33 / "nonexistent.ini");

        SessionRequest r_on;
        r_on.port = 27563; r_on.map_name = "mp_dome"; r_on.gametype = "dom";
        r_on.recipe_name = "bw_session_27563"; r_on.playtest_feedback = false;
        r_on.bot_dvars["bots_stuck_log"] = "0";
        r_on.bot_dvars["bots_debug_trace"] = "0";
        apply_host_ini_overrides(cfg_on, &r_on);
        const std::string cfg_txt = render_session_cfg(r_on, false, nullptr, {}, fs::path("D:/tmp/trace_27563"));

        SessionRequest r_off;
        r_off.playtest_feedback = false;
        apply_host_ini_overrides(cfg_off, &r_off);
        apply_host_ini_overrides(cfg_absent, &r_off);

        check("c33a-host-ini-playtest-override",
              cfg_on.playtest_feedback && cfg_on.blackbox_keep_dir == keep_root &&
              !cfg_off.playtest_feedback && cfg_off.blackbox_keep_dir.empty() &&
              !cfg_absent.playtest_feedback && cfg_absent.blackbox_keep_dir.empty() &&
              r_on.playtest_feedback && !r_off.playtest_feedback &&
              cfg_txt.find("set bots_debug_trace \"1\"") != std::string::npos &&
              cfg_txt.find("set bots_stuck_log \"1\"") != std::string::npos &&
              cfg_txt.find("set bots_stuck_log_dir \"D:/tmp/trace_27563\"") != std::string::npos &&
              cfg_txt.find("set bots_stuck_log \"0\"") == std::string::npos &&
              cfg_txt.find("set bots_debug_trace \"0\"") == std::string::npos);

        // 33b. Archive .bbox.jsonl + .stuck.txt + bwded_<port>.log across 18 sessions -> prune to latest 15,
        // leaving unrelated folders/files inside keep_root untouched.
        const fs::path root33 = c33 / "root";
        const SessionLayout l33 = make_layout(root33, 27563, "mp_dome", "bw_session_27563");
        write_file_atomic(l33.trace_dir / "mp_dome-1-1-001.bbox.jsonl", "{\"k\":\"head\"}\n");
        write_file_atomic(l33.trace_dir / "mp_dome-1-1-001.stuck.txt", "stuck sample\n");
        write_file_atomic(l33.glog_path, "  0:00 InitGame\n");
        write_file_atomic(keep_root / "notes" / "keep.txt", "do not delete\n");
        write_file_atomic(keep_root / "readme.txt", "keep me\n");

        BlackboxArchiveResult last_res;
        for (int i = 1; i <= 18; ++i) {
            char ts[32];
            std::snprintf(ts, sizeof(ts), "20261207_1400%02d", i);
            last_res = archive_blackbox_session(l33, keep_root, "mp_dome", ts, 15);
        }

        size_t session_dir_count = 0;
        for (const auto& e : fs::directory_iterator(keep_root, ec)) {
            if (e.is_directory(ec) && is_blackbox_session_dir_name(e.path().filename().string())) {
                ++session_dir_count;
            }
        }
        const fs::path newest_dir = keep_root / "20261207_140018_mp_dome";
        check("c33b-blackbox-archive-and-prune-15",
              last_res.archived && last_res.bbox_count == 1 && last_res.stuck_count == 1 && last_res.glog_count == 1 &&
              session_dir_count == 15 &&
              !fs::exists(keep_root / "20261207_140001_mp_dome") &&
              !fs::exists(keep_root / "20261207_140003_mp_dome") &&
              fs::exists(keep_root / "20261207_140004_mp_dome") &&
              fs::exists(newest_dir / "mp_dome-1-1-001.bbox.jsonl") &&
              fs::exists(newest_dir / "mp_dome-1-1-001.stuck.txt") &&
              fs::exists(newest_dir / "bwded_27563.log") &&
              fs::exists(keep_root / "notes" / "keep.txt") &&
              fs::exists(keep_root / "readme.txt"));

        // 33c. No-op when keep_root is empty or no session files exist; mod_glog_path archived when present.
        const BlackboxArchiveResult empty_root_res = archive_blackbox_session(l33, {}, "mp_dome", "20261207_140100");
        const SessionLayout l33_empty = make_layout(c33 / "empty_root", 27564, "mp_paris", "bw_session_27564");
        const fs::path empty_keep = c33 / "empty_keep";
        const BlackboxArchiveResult no_files_res = archive_blackbox_session(l33_empty, empty_keep, "mp_paris", "20261207_140101");

        const SessionLayout l33_mod = make_layout(c33 / "mod_root", 27565, "mp_paris", "bw_session_27565", "mods/testmod");
        write_file_atomic(l33_mod.mod_glog_path, "  0:00 ModInitGame\n");
        const fs::path mod_keep = c33 / "mod_keep";
        const BlackboxArchiveResult mod_res = archive_blackbox_session(l33_mod, mod_keep, "mp_paris", "20261207_140102");
        check("c33c-blackbox-archive-edge-cases",
              !empty_root_res.archived &&
              !no_files_res.archived && !fs::exists(empty_keep) &&
              mod_res.archived && mod_res.glog_count == 1 &&
              fs::exists(mod_keep / "20261207_140102_mp_paris" / "bwded_27565.log"));

        // 33d. Swept session archives .bbox.jsonl + .stuck.txt + bwded_<port>.log BEFORE take_out() removes them.
        {
            const fs::path sw_root = c33 / "sweep_arch_root";
            const fs::path sw_keep = c33 / "sweep_arch_keep";
            make_fake_root(sw_root);
            write_file_atomic(sw_root / "plugins" / "bwded" / "host.ini",
                "playtest_feedback=1\n"
                "blackbox_keep_dir=" + sw_keep.generic_string() + "\n");
            SessionRequest sw_req;
            sw_req.port = 27568;
            sw_req.map_name = "mp_terminal_cls";
            sw_req.gametype = "koth";
            sw_req.recipe_name = "bw_session_27568";
            sw_req.playtest_feedback = true;
            const SessionLayout sw_l = make_layout(sw_root, sw_req.port, sw_req.map_name, sw_req.recipe_name);
            Manifest sw_mf;
            SessionMarker sw_mark;
            std::string sw_err;
            const bool sw_pre = preflight(sw_l, sw_req, &sw_mf, &sw_err);
            const bool sw_stg = sw_pre && stage_session(sw_l, sw_req, sw_mf, &sw_mark, &sw_err);
            sw_mark.host_pid = 999999;  // dead host
            sw_mark.server_pid = 0;
            write_marker(sw_l, sw_mark);
            write_file_atomic(sw_l.trace_dir / "mp_terminal_cls-1-1-001.bbox.jsonl", "{\"k\":\"head\"}\n");
            write_file_atomic(sw_l.trace_dir / "mp_terminal_cls-1-1-001.stuck.txt", "stuck sweep sample\n");
            write_file_atomic(sw_l.glog_path, "  0:00 InitGame\n");

            std::string sw_msg;
            const bool sw_ok = sweep_root(sw_root, &sw_msg, 2, 10);
            bool found_bbox = false, found_stuck = false, found_glog = false;
            if (fs::is_directory(sw_keep, ec)) {
                for (const auto& e : fs::directory_iterator(sw_keep, ec)) {
                    if (!e.is_directory(ec)) continue;
                    const std::string dn = e.path().filename().string();
                    if (dn.find("_mp_terminal_cls") == std::string::npos) continue;
                    found_bbox = fs::is_regular_file(e.path() / "mp_terminal_cls-1-1-001.bbox.jsonl", ec);
                    found_stuck = fs::is_regular_file(e.path() / "mp_terminal_cls-1-1-001.stuck.txt", ec);
                    found_glog = fs::is_regular_file(e.path() / "bwded_27568.log", ec);
                }
            }
            check("c33d-sweep-archives-blackbox",
                  sw_stg && sw_ok && !fs::exists(sw_l.marker) && !fs::exists(sw_l.trace_dir) &&
                  found_bbox && found_stuck && found_glog,
                  sw_msg);
        }

        // 33e. Known-bad unwritable blackbox_keep_dir (regular file blocking dir creation) never blocks sweep_root().
        {
            const fs::path bad_root = c33 / "sweep_badkeep_root";
            const fs::path bad_keep_file = c33 / "blocked_keep_file";
            make_fake_root(bad_root);
            write_file_atomic(bad_keep_file, "i am a file, not a dir\n");
            write_file_atomic(bad_root / "plugins" / "bwded" / "host.ini",
                "playtest_feedback=1\n"
                "blackbox_keep_dir=" + bad_keep_file.generic_string() + "\n");
            SessionRequest bad_req;
            bad_req.port = 27569;
            bad_req.map_name = "mp_dome";
            bad_req.gametype = "dom";
            bad_req.recipe_name = "bw_session_27569";
            bad_req.playtest_feedback = true;
            const SessionLayout bad_l = make_layout(bad_root, bad_req.port, bad_req.map_name, bad_req.recipe_name);
            Manifest bad_mf;
            SessionMarker bad_mark;
            std::string bad_err;
            const bool bad_pre = preflight(bad_l, bad_req, &bad_mf, &bad_err);
            const bool bad_stg = bad_pre && stage_session(bad_l, bad_req, bad_mf, &bad_mark, &bad_err);
            bad_mark.host_pid = 999999;
            bad_mark.server_pid = 0;
            write_marker(bad_l, bad_mark);
            write_file_atomic(bad_l.trace_dir / "mp_dome-1-1-001.bbox.jsonl", "{\"k\":\"head\"}\n");
            write_file_atomic(bad_l.glog_path, "  0:00 InitGame\n");

            std::string bad_msg;
            const bool bad_ok = sweep_root(bad_root, &bad_msg, 2, 10);
            check("c33e-sweep-archival-error-never-bricks",
                  bad_stg && bad_ok && !fs::exists(bad_l.marker) && !fs::exists(bad_l.trace_dir),
                  bad_msg);
        }
    }

    // Case 34: Graceful console "quit" flushes buffered stuck-log + blackbox end summary BEFORE handoff & take_out;
    // hung server ignoring "quit" falls back cleanly to kill_pid.
    {
        const fs::path r = tmp / "c34a";
        const fs::path keep_root = tmp / "c34a_keep";
        const fs::path c34a_reports = tmp / "c34a_reports";
        make_fake_root(r);
        const int p = 27566;
        write_file_atomic(r / "plugins" / "bwded" / "host.ini",
            "playtest_feedback=1\n"
            "blackbox_keep_dir=" + keep_root.generic_string() + "\n"
            "reports_dir=" + c34a_reports.generic_string() + "\n");
        write_test_req(r, p, "n34a", 0, false);
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27566");
        const std::vector<std::string> fake_argv = {
            self_exe, "--fake-server", "15000",
            "--ready-root", r.string(), "--port", std::to_string(p), "--map", "mp_paris",
            "--quit-flush-dir", l.trace_dir.string(),
        };
        int sess_rc = -1;
        std::thread th([&]() { sess_rc = run_session(r, p, 0, &fake_argv); });
        const bool reached_ready = wait_status_state(l.status_file, "ready", 5000);
        // Trigger clean stop: run_session must send console "quit" -> fake server flushes 0-byte stuck log + bbox end -> handoff -> take_out -> %TEMP% drain.
        write_test_req(r, p, "n34a", 0, true);
        th.join();

        // Wait for async %TEMP%\bwr-report-packer.exe to drain pending_reports/
        const auto drain_dl = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (std::chrono::steady_clock::now() < drain_dl) {
            bool any_job = false;
            if (fs::is_directory(l.pending_reports_dir, ec)) {
                for (const auto& je : fs::directory_iterator(l.pending_reports_dir, ec)) {
                    if (je.is_directory(ec)) { any_job = true; break; }
                }
            }
            if (!any_job) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        std::string archived_stuck, archived_bbox, archived_glog;
        if (fs::is_directory(keep_root, ec)) {
            for (const auto& dir_e : fs::directory_iterator(keep_root, ec)) {
                if (!dir_e.is_directory(ec)) continue;
                for (const auto& fe : fs::directory_iterator(dir_e.path(), ec)) {
                    const std::string fn = fe.path().filename().string();
                    if (fn.size() > 10 && fn.substr(fn.size() - 10) == ".stuck.txt") read_file_text(fe.path(), &archived_stuck);
                    else if (fn.size() > 11 && fn.substr(fn.size() - 11) == ".bbox.jsonl") read_file_text(fe.path(), &archived_bbox);
                    else if (fn == l.glog_name) read_file_text(fe.path(), &archived_glog);
                }
            }
        }
        size_t c34a_report_zips = 0;
        size_t c34a_report_gzs = 0;
        if (fs::is_directory(c34a_reports, ec)) {
            for (const auto& fe : fs::directory_iterator(c34a_reports, ec)) {
                if (!fe.is_regular_file(ec)) continue;
                const std::string fn = fe.path().filename().string();
                if (fn.size() > 4 && fn.substr(fn.size() - 4) == ".zip" && fe.file_size(ec) > 0) {
                    ++c34a_report_zips;
                } else if (fn.size() > 14 && fn.substr(fn.size() - 14) == ".bbox.jsonl.gz") {
                    ++c34a_report_gzs;
                }
            }
        }
        check("c34a-graceful-quit-flushes-logs-before-archive",
              reached_ready && sess_rc == 0 && root_has_zero_staged(l) &&
              c34a_report_zips == 1 && c34a_report_gzs == 0 &&
              archived_stuck.find("end game-shutdown") != std::string::npos &&
              archived_bbox.find("\"type\":\"end\"") != std::string::npos &&
              archived_glog.find("InitGame") != std::string::npos,
              archived_stuck.empty()
                  ? "stuck log empty/missing"
                  : ("flushed+archived report_zips=" + std::to_string(c34a_report_zips) +
                     " report_gzs=" + std::to_string(c34a_report_gzs)));

        // 34b. Hung server that ignores "quit" still falls back cleanly to kill_pid after graceful timeout.
        uint32_t hung_pid = 0;
        std::string sp_err;
        const bool spawned = spawn_hidden({self_exe, "--fake-server", "15000", "--ignore-quit"}, tmp, nullptr, &hung_pid, &sp_err);
        bool exited_gracefully = true;
        const bool stopped = spawned && graceful_stop_server(hung_pid, 250, 3000, &exited_gracefully);
        check("c34b-hung-server-fallback-kill",
              spawned && stopped && !exited_gracefully && !pid_alive(hung_pid));
    }

    // Case 35: Dual-manifest v2 (manifest.json + data_manifest.json) + Core-owned botchat.default.txt
    // plus backwards-compatible legacy v1 verification.
    {
        const auto write_core_v2 = [&](const fs::path& root, int min_mdv,
                                       bool include_data_manifest, int mdv,
                                       const std::string& extra_dm_entry = "") {
            const fs::path b = root / "plugins" / "bwded";
            fs::create_directories(b / "data", ec);
            fs::create_directories(root / "storage" / "iw5" / "admin", ec);
            write_file_atomic(root / "storage" / "iw5" / "z_svr_bots.iwd", "fake-pack");
            write_file_atomic(b / "botnav.dll.bin", "FAKE_BOTNAV_V2");
            write_file_atomic(b / "botplay_adapter.gsc", "// adapter v2\n");
            write_file_atomic(b / "botchat.default.txt", "gg\nhf\n");
            write_file_atomic(b / "nextmatch.json", "{\"bots_nm_n\":\"1\",\"bots_nm_m0\":\"mp_paris Resistance\"}\n");
            write_file_atomic(b / "data" / "mp_paris.bna", "FAKE_BNA_V2");

            JsonVal core = JsonVal::make_obj();
            core.obj["version"] = JsonVal::make_int(2);
            core.obj["core_version"] = JsonVal::make_str("1.2.0");
            core.obj["min_map_data_version"] = JsonVal::make_int(min_mdv);
            JsonVal cf = JsonVal::make_obj();
            cf.obj["botnav.dll.bin"] = JsonVal::make_str(sha256_file(b / "botnav.dll.bin"));
            cf.obj["botplay_adapter.gsc"] = JsonVal::make_str(sha256_file(b / "botplay_adapter.gsc"));
            cf.obj["botchat.default.txt"] = JsonVal::make_str(sha256_file(b / "botchat.default.txt"));
            core.obj["files"] = std::move(cf);
            write_file_atomic(b / "manifest.json", json_dump(core) + "\n");

            if (include_data_manifest) {
                JsonVal dm = JsonVal::make_obj();
                dm.obj["version"] = JsonVal::make_int(1);
                dm.obj["map_data_version"] = JsonVal::make_int(mdv);
                JsonVal df = JsonVal::make_obj();
                df.obj["data/mp_paris.bna"] = JsonVal::make_str(sha256_file(b / "data" / "mp_paris.bna"));
                df.obj["nextmatch.json"] = JsonVal::make_str(sha256_file(b / "nextmatch.json"));
                if (!extra_dm_entry.empty()) {
                    df.obj[extra_dm_entry] = JsonVal::make_str(sha256_file(b / "botnav.dll.bin"));
                }
                dm.obj["files"] = std::move(df);
                write_file_atomic(b / "data_manifest.json", json_dump(dm) + "\n");
            }
        };

        // 35a. v2 happy path: verifies both manifests, copies plugins/bwded/botchat.default.txt -> plugins/botnav/botchat.default.txt
        const fs::path r35a = tmp / "c35a";
        write_core_v2(r35a, 1, true, 2);
        const SessionLayout l35a = make_layout(r35a, 27567, "mp_paris", "bw_session_27567");
        SessionRequest req35;
        req35.port = 27567; req35.map_name = "mp_paris"; req35.gametype = "war"; req35.recipe_name = "bw_session_27567";
        Manifest mf35a; SessionMarker mk35a; std::string err35a;
        const bool ok_pre = preflight(l35a, req35, &mf35a, &err35a, false);
        const bool ok_stg = ok_pre && stage_session(l35a, req35, mf35a, &mk35a, &err35a);
        const bool chat_copied = fs::is_regular_file(l35a.data_dir / "botchat.default.txt", ec) &&
                                 sha256_file(l35a.data_dir / "botchat.default.txt") == sha256_file(l35a.bundle_dir / "botchat.default.txt");
        const bool bna_copied = fs::is_regular_file(l35a.data_dir / "mp_paris.bna", ec);
        const TakeOutReport rep35a = take_out(l35a, mk35a, {}, 2, 10);
        check("c35a-dual-manifest-v2-happy-path",
              ok_pre && ok_stg && mf35a.version == 2 && mf35a.has_data_manifest &&
              mf35a.core_version == "1.2.0" && mf35a.map_data_version == 2 &&
              chat_copied && bna_copied && rep35a.errors.empty() && root_has_zero_staged(l35a),
              err35a);

        // 35b. v2 missing data_manifest.json fails preflight with clear Map Data Pack missing error
        const fs::path r35b = tmp / "c35b";
        write_core_v2(r35b, 1, false, 0);
        const SessionLayout l35b = make_layout(r35b, 27568, "mp_paris", "bw_session_27568");
        Manifest mf35b; std::string err35b;
        const bool ok35b = load_and_verify_manifest(l35b, &mf35b, &err35b);
        check("c35b-v2-missing-data-manifest-refused",
              !ok35b && err35b.find("Map Data Pack missing") != std::string::npos, err35b);

        // 35c. Reject duplicate key, non-data path, path traversal, and outdated map_data_version
        const fs::path r35c_nondata = tmp / "c35c_nondata";
        write_core_v2(r35c_nondata, 1, true, 2, "botnav.dll.bin");
        Manifest mf_tmp; std::string err_nondata;
        const bool ok_nondata = load_and_verify_manifest(make_layout(r35c_nondata, 27569, "mp_paris", "r"), &mf_tmp, &err_nondata);

        const fs::path r35c_dup = tmp / "c35c_dup";
        write_core_v2(r35c_dup, 1, true, 2);
        {
            const fs::path b = r35c_dup / "plugins" / "bwded";
            std::string mtxt;
            read_file_text(b / "manifest.json", &mtxt);
            JsonVal mj;
            json_parse(mtxt, &mj);
            mj.obj["files"].obj["nextmatch.json"] = JsonVal::make_str(sha256_file(b / "nextmatch.json"));
            write_file_atomic(b / "manifest.json", json_dump(mj) + "\n");
        }
        std::string err_dup;
        const bool ok_dup = load_and_verify_manifest(make_layout(r35c_dup, 27569, "mp_paris", "r"), &mf_tmp, &err_dup);

        const fs::path r35c_trav = tmp / "c35c_trav";
        write_core_v2(r35c_trav, 1, true, 2, "data/../evil.bna");
        std::string err_trav;
        const bool ok_trav = load_and_verify_manifest(make_layout(r35c_trav, 27569, "mp_paris", "r"), &mf_tmp, &err_trav);

        const fs::path r35c_old = tmp / "c35c_old";
        write_core_v2(r35c_old, 3, true, 2);
        std::string err_old;
        const bool ok_old = load_and_verify_manifest(make_layout(r35c_old, 27569, "mp_paris", "r"), &mf_tmp, &err_old);

        check("c35c-v2-rejects-unsafe-dup-outdated-data-manifest",
              !ok_nondata && !ok_dup && !ok_trav && !ok_old &&
              err_dup.find("duplicate") != std::string::npos &&
              err_old.find("outdated") != std::string::npos,
              "nondata=" + err_nondata + " dup=" + err_dup + " trav=" + err_trav + " old=" + err_old);

        // 35d. Legacy v1 manifest with data/botchat.default.txt and no data_manifest.json keeps working unchanged
        const fs::path r35d = tmp / "c35d";
        make_fake_root(r35d);
        write_file_atomic(r35d / "plugins" / "bwded" / "data" / "mp_paris.bna", "legacy paris bna\n");
        write_file_atomic(r35d / "plugins" / "bwded" / "data" / "botchat.default.txt", "legacy chat\n");
        {
            const fs::path b = r35d / "plugins" / "bwded";
            JsonVal j = JsonVal::make_obj();
            j.obj["version"] = JsonVal::make_int(1);
            JsonVal f = JsonVal::make_obj();
            f.obj["botnav.dll.bin"] = JsonVal::make_str(sha256_file(b / "botnav.dll.bin"));
            f.obj["bottickfix.dll.bin"] = JsonVal::make_str(sha256_file(b / "bottickfix.dll.bin"));
            f.obj["botplay_adapter.gsc"] = JsonVal::make_str(sha256_file(b / "botplay_adapter.gsc"));
            f.obj["data/mp_paris.bna"] = JsonVal::make_str(sha256_file(b / "data" / "mp_paris.bna"));
            f.obj["data/botchat.default.txt"] = JsonVal::make_str(sha256_file(b / "data" / "botchat.default.txt"));
            j.obj["files"] = std::move(f);
            write_file_atomic(b / "manifest.json", json_dump(j) + "\n");
        }
        const SessionLayout l35d = make_layout(r35d, 27570, "mp_paris", "bw_session_27570");
        req35.port = 27570; req35.recipe_name = "bw_session_27570";
        Manifest mf35d; SessionMarker mk35d; std::string err35d;
        const bool ok35d = preflight(l35d, req35, &mf35d, &err35d, false) &&
                           stage_session(l35d, req35, mf35d, &mk35d, &err35d);
        const bool v1_chat_ok = fs::is_regular_file(l35d.data_dir / "botchat.default.txt", ec);
        take_out(l35d, mk35d, {}, 2, 10);
        check("c35d-legacy-v1-manifest-backwards-compat",
              ok35d && mf35d.version == 1 && !mf35d.has_data_manifest && v1_chat_ok, err35d);
    }

    // Case 36: Fast shutdown lock release (<2 s) + %TEMP%\bwr-report-packer.exe async drain,
    // chronological multi-map sort, archival failure dynamic fallback, and 256 MB cap + orphan .tmp prune.
    {
        // 36a. Fast lock release + real %TEMP%\bwr-report-packer.exe drain on ~12 MB synthetic trace
        const fs::path r = tmp / "c36a";
        const fs::path keep_root = tmp / "c36a_keep";
        const fs::path rep_dir = tmp / "c36a_reports";
        make_fake_root(r);
        const int p = 27571;
        write_file_atomic(r / "plugins" / "bwded" / "host.ini",
            "playtest_feedback=1\n"
            "blackbox_keep_dir=" + keep_root.generic_string() + "\n"
            "reports_dir=" + rep_dir.generic_string() + "\n");
        write_test_req(r, p, "n36a", 0, false);
        const SessionLayout l = make_layout(r, p, "mp_paris", "bw_session_27571");
        const std::vector<std::string> fake_argv = {
            self_exe, "--fake-server", "15000",
            "--ready-root", r.string(), "--port", std::to_string(p), "--map", "mp_paris",
        };
        int sess_rc = -1;
        std::thread th([&]() { sess_rc = run_session(r, p, 0, &fake_argv); });
        const bool reached_ready = wait_status_state(l.status_file, "ready", 5000);
        // Drop a ~12 MB synthetic trace into trace_<port>/ before stopping.
        if (reached_ready) {
            fs::create_directories(l.trace_dir, ec);
            std::ofstream tf(l.trace_dir / "mp_paris-100-1-001.bbox.jsonl", std::ios::binary | std::ios::trunc);
            tf << "{\"k\":\"head\",\"map\":\"mp_paris\",\"gametype\":\"dom\"}\n";
            tf << "{\"k\":\"lobby\",\"seed\":9001,\"chemistry\":\"sweaty\"}\n";
            const std::string line = "{\"k\":\"step\",\"step\":1,\"ms\":1000,\"bot\":1,\"pos\":[10,20,30],\"pad\":\"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ\"}\n";
            for (int k = 0; k < 100000; ++k) tf.write(line.data(), static_cast<std::streamsize>(line.size()));
        }
        const auto t_stop0 = std::chrono::steady_clock::now();
        write_test_req(r, p, "n36a", 0, true);
        th.join();
        const auto release_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t_stop0).count();
        const bool marker_gone_fast = !fs::exists(l.marker, ec) && root_has_zero_staged(l);

        // Verify %TEMP%\bwr-report-packer.exe was populated and bwded-host.exe itself is unlocked (can be opened for read/write share check).
        const fs::path temp_packer = fs::temp_directory_path(ec) / "bwr-report-packer.exe";
        const bool temp_packer_exists = fs::is_regular_file(temp_packer, ec);

        // Wait up to 20 s for async background packer to drain pending_reports/.
        bool drained = false;
        const auto dl = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (std::chrono::steady_clock::now() < dl) {
            bool any_job = false;
            if (fs::is_directory(l.pending_reports_dir, ec)) {
                for (const auto& je : fs::directory_iterator(l.pending_reports_dir, ec)) {
                    if (je.is_directory(ec)) { any_job = true; break; }
                }
            }
            if (!any_job) { drained = true; break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        bool archived_big_bbox = false;
        if (fs::is_directory(keep_root, ec)) {
            for (const auto& de : fs::directory_iterator(keep_root, ec)) {
                if (!de.is_directory(ec)) continue;
                const fs::path bf = de.path() / "mp_paris-100-1-001.bbox.jsonl";
                if (fs::is_regular_file(bf, ec) && fs::file_size(bf, ec) > 10000000) {
                    archived_big_bbox = true;
                }
            }
        }
        size_t rep_zips = 0, rep_gzs = 0;
        if (fs::is_directory(rep_dir, ec)) {
            for (const auto& fe : fs::directory_iterator(rep_dir, ec)) {
                if (!fe.is_regular_file(ec)) continue;
                const std::string fn = fe.path().filename().string();
                if (fn.size() > 4 && fn.substr(fn.size() - 4) == ".zip" && fe.file_size(ec) < kMaxDiscordZipBytes) ++rep_zips;
                else if (fn.size() > 14 && fn.substr(fn.size() - 14) == ".bbox.jsonl.gz") ++rep_gzs;
            }
        }
        check("c36a-fast-lock-release-and-temp-packer-drain",
              reached_ready && sess_rc == 0 && marker_gone_fast && release_ms < 2000 &&
              temp_packer_exists && drained && archived_big_bbox && rep_zips == 1 && rep_gzs == 0,
              "release_ms=" + std::to_string(release_ms) + " drained=" + std::to_string(drained) +
              " zips=" + std::to_string(rep_zips) + " gzs=" + std::to_string(rep_gzs));

        // 36b. Chronological (series_num, part_num) sort beats alphabetical map-name sort
        const fs::path mm_dir = tmp / "c36b_sort";
        fs::create_directories(mm_dir, ec);
        write_file_atomic(mm_dir / "mp_terminal_cls-100-1-001.bbox.jsonl", "{\"k\":\"head\",\"map\":\"mp_terminal_cls\"}\n");
        write_file_atomic(mm_dir / "mp_alpha-100-2-001.bbox.jsonl", "{\"k\":\"head\",\"map\":\"mp_alpha\"}\n");
        write_file_atomic(mm_dir / "mp_dome-100-3-001.bbox.jsonl", "{\"k\":\"head\",\"map\":\"mp_dome\"}\n");
        write_file_atomic(mm_dir / "mp_dome-100-3-002.bbox.jsonl", "{\"k\":\"step\",\"ms\":190000}\n");
        const auto sorted_bb = collect_sorted_bbox_files(mm_dir);
        const bool sort_ok = sorted_bb.size() == 4 &&
                             sorted_bb[0].filename == "mp_terminal_cls-100-1-001.bbox.jsonl" &&
                             sorted_bb[1].filename == "mp_alpha-100-2-001.bbox.jsonl" &&
                             sorted_bb[2].filename == "mp_dome-100-3-001.bbox.jsonl" &&
                             sorted_bb[3].filename == "mp_dome-100-3-002.bbox.jsonl";
        check("c36b-chronological-series-part-sort", sort_ok,
              sorted_bb.size() == 4 ? (sorted_bb[0].filename + " -> " + sorted_bb[3].filename) : "wrong count");

        // 36c. Archival failure (unwritable keep_dir blocked by regular file) keeps write_full_trace_gz=true dynamically
        const fs::path p36c = tmp / "c36c_pending";
        const fs::path job36c = p36c / "job_20261231_191500_27572_1";
        const fs::path rep36c = tmp / "c36c_reports";
        const fs::path bad_keep_file = tmp / "c36c_blocked_file";
        const fs::path prob36c = tmp / "c36c_problems.txt";
        fs::create_directories(job36c / "trace", ec);
        write_file_atomic(bad_keep_file, "blocker file\n");
        write_file_atomic(job36c / "trace" / "mp_dome-100-1-001.bbox.jsonl",
                          "{\"k\":\"head\",\"map\":\"mp_dome\"}\n{\"k\":\"step\",\"ms\":1000}\n");
        write_file_atomic(job36c / "bwded_27572.log", "  0:00 InitGame\n");
        {
            JsonVal jj = JsonVal::make_obj();
            jj.obj["version"] = JsonVal::make_int(1);
            jj.obj["map_name"] = JsonVal::make_str("mp_dome");
            jj.obj["gametype"] = JsonVal::make_str("dom");
            jj.obj["fs_game"] = JsonVal::make_str("");
            jj.obj["date_stamp"] = JsonVal::make_str("20261231_191500");
            jj.obj["glog_name"] = JsonVal::make_str("bwded_27572.log");
            jj.obj["glog_file"] = JsonVal::make_str("bwded_27572.log");
            jj.obj["playtest_feedback"] = JsonVal::make_bool(true);
            jj.obj["blackbox_keep_dir"] = JsonVal::make_str(bad_keep_file.string());
            jj.obj["reports_dir"] = JsonVal::make_str(rep36c.string());
            write_file_atomic(job36c / "job.json", json_dump(jj) + "\n");
        }
        drain_report_jobs_dir(p36c, prob36c, /*use_mutex=*/false);
        const bool zip36c = fs::is_regular_file(rep36c / "match_20261231_191500_mp_dome_dom.zip", ec);
        const bool gz36c = fs::is_regular_file(rep36c / "match_20261231_191500_mp_dome_dom.bbox.jsonl.gz", ec);
        const bool job36c_cleaned = !fs::exists(job36c, ec);
        check("c36c-archival-failure-keeps-full-trace-gz",
              zip36c && gz36c && job36c_cleaned,
              "zip=" + std::to_string(zip36c) + " gz=" + std::to_string(gz36c) +
              " cleaned=" + std::to_string(job36c_cleaned));

        // 36d. Default max_full_trace_raw_bytes == 0 (unlimited) keeps full .bbox.jsonl.gz;
        // explicit non-zero cap skips .bbox.jsonl.gz while still producing Discord ZIP; prune removes orphan .tmp.
        const fs::path tr36d = tmp / "c36d_trace";
        const fs::path rep36d = tmp / "c36d_reports";
        fs::create_directories(tr36d, ec);
        write_file_atomic(tr36d / "mp_dome-100-1-001.bbox.jsonl",
                          "{\"k\":\"head\",\"map\":\"mp_dome\"}\n" + std::string(12000, ' ') + "\n{\"k\":\"step\",\"ms\":5000}\n");
        PackReportOptions o36d_def;
        o36d_def.reports_dir = rep36d;
        o36d_def.trace_dir = tr36d;
        o36d_def.map_name = "mp_dome";
        o36d_def.gametype = "dom";
        o36d_def.date_stamp = "20261231_191559";
        o36d_def.write_full_trace_gz = true;
        const PackReportResult pr36d_def = pack_playtest_report(o36d_def);

        PackReportOptions o36d;
        o36d.reports_dir = rep36d;
        o36d.trace_dir = tr36d;
        o36d.map_name = "mp_dome";
        o36d.gametype = "dom";
        o36d.date_stamp = "20261231_191600";
        o36d.write_full_trace_gz = true;
        o36d.max_full_trace_raw_bytes = 4096;  // explicit opt-in cap threshold
        const PackReportResult pr36d = pack_playtest_report(o36d);
        const fs::path orphan_tmp = rep36d / "match_20261231_190000_mp_dome_dom.bbox.jsonl.gz.tmp";
        write_file_atomic(orphan_tmp, "partial-interrupted-gz");
        prune_reports_dir(rep36d);
        check("c36d-raw-cap-skips-gz-keeps-zip-and-prunes-orphan-tmp",
              kDefaultMaxFullTraceRawBytes == 0 &&
              pr36d_def.ok && !pr36d_def.full_trace_gz_skipped_cap && fs::is_regular_file(pr36d_def.full_trace_gz_path, ec) &&
              pr36d.ok && pr36d.full_trace_gz_skipped_cap && pr36d.full_trace_gz_path.empty() &&
              fs::is_regular_file(pr36d.zip_path, ec) && !fs::exists(orphan_tmp, ec),
              pr36d.error);

        // 36e. Partial archive failure (1 of 2 traces locked exclusively while glog + trace 1 succeed):
        // must report archived=false, failed_files=1, error naming failed file, AND roll back trace 1
        // into trace_dir so both traces remain intact for Discord ZIP + fallback .bbox.jsonl.gz!
        {
            const fs::path tr36e = tmp / "c36e_trace";
            const fs::path keep36e = tmp / "c36e_keep";
            const fs::path glog36e = tmp / "c36e_bwded.log";
            fs::create_directories(tr36e, ec);
            const fs::path f1 = tr36e / "mp_alpha-100-1-001.bbox.jsonl";
            const fs::path f2 = tr36e / "mp_dome-100-2-001.bbox.jsonl";
            write_file_atomic(f1, "{\"k\":\"head\",\"map\":\"mp_alpha\"}\n{\"k\":\"step\",\"ms\":1000}\n");
            write_file_atomic(f2, "{\"k\":\"head\",\"map\":\"mp_dome\"}\n{\"k\":\"step\",\"ms\":2000}\n");
            write_file_atomic(glog36e, "  0:00 InitGame\n");
            // Hold exclusive non-shared handle on f2 so MoveFileExW and copy_file both fail on f2
            // while f1 and glog36e succeed.
            HANDLE lock_h = CreateFileW(f2.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            BlackboxArchiveResult partial = archive_blackbox_from_sources(
                tr36e, {{glog36e, "bwded_27573.log"}}, keep36e, "mp_dome", "20261231_191700",
                kDefaultBlackboxKeepSessions, /*move_trace_files=*/true);
            if (lock_h != INVALID_HANDLE_VALUE) CloseHandle(lock_h);
            const bool both_intact_in_staging = fs::is_regular_file(f1, ec) && fs::is_regular_file(f2, ec);
            check("c36e-partial-archive-failure-rolls-back-and-reports-error",
                  lock_h != INVALID_HANDLE_VALUE &&
                  !partial.archived && !partial.all_traces_archived &&
                  partial.failed_files == 1 && partial.glog_count == 1 &&
                  partial.error.find("mp_dome-100-2-001.bbox.jsonl") != std::string::npos &&
                  both_intact_in_staging,
                  "err=" + partial.error + " intact=" + std::to_string(both_intact_in_staging));
        }

        // 36f. Real Blackbox v2 schema ("type":"head/rules/phase/lobby/end" with "ms": +
        // "type":"step" -> "type":"players"/"row" WITHOUT "ms": inheriting cur_ms) AND
        // fair multi-bookmark core +-10 s retention (Bookmark #1 never starves Bookmark #2).
        {
            const bool meta_ok =
                is_header_or_meta_jsonl("{\"type\":\"head\",\"v\":2,\"ms\":0,\"map\":\"mp_alpha\"}") &&
                is_header_or_meta_jsonl("{\"type\":\"rules\",\"ms\":0}") &&
                is_header_or_meta_jsonl("{\"type\":\"phase\",\"ms\":50}") &&
                is_header_or_meta_jsonl("{\"type\":\"lobby\",\"ms\":100,\"seed\":555}") &&
                is_header_or_meta_jsonl("{\"type\":\"end\",\"ms\":400000}") &&
                !is_header_or_meta_jsonl("{\"type\":\"step\",\"ms\":1000}") &&
                !is_header_or_meta_jsonl("{\"type\":\"players\",\"p\":[[0,1,2,3]]}") &&
                !is_header_or_meta_jsonl("{\"type\":\"row\",\"bot\":1,\"pos\":[10,20,30]}");

            std::vector<std::string> v2_lines;
            v2_lines.push_back("{\"type\":\"head\",\"v\":2,\"ms\":0,\"map\":\"mp_alpha\"}");
            v2_lines.push_back("{\"type\":\"rules\",\"ms\":0,\"maxclients\":18}");
            v2_lines.push_back("{\"type\":\"phase\",\"ms\":50,\"phase\":\"playing\"}");
            v2_lines.push_back("{\"type\":\"lobby\",\"ms\":100,\"seed\":555,\"chemistry\":\"sweaty\"}");
            for (int sec = 0; sec <= 240; ++sec) {
                v2_lines.push_back("{\"type\":\"step\",\"ms\":" + std::to_string(sec * 1000) + "}");
                v2_lines.push_back("{\"type\":\"players\",\"p\":[[0,10,20,30]],\"tag\":\"P_" + std::to_string(sec) + "\"}");
                v2_lines.push_back("{\"type\":\"row\",\"bot\":1,\"tag\":\"R_" + std::to_string(sec) + "\"}");
            }
            v2_lines.push_back("{\"type\":\"end\",\"ms\":240000,\"why\":\"game-shutdown\"}");
            const auto bms_v2 = parse_bookmarks_from_glog(
                "  2:00 Bot Warfare bookmark: t 120000 map mp_alpha mode dom pos 1,2,3 bot 1 ref viewed note v2 check\n");
            const SliceResult sl_v2 = slice_bbox_lines(v2_lines, bms_v2, 10000, 1024 * 1024);
            const bool v2_inherit_ok =
                sl_v2.jsonl.find("\"type\":\"head\"") != std::string::npos &&
                sl_v2.jsonl.find("\"type\":\"lobby\"") != std::string::npos &&
                sl_v2.jsonl.find("\"type\":\"end\"") != std::string::npos &&
                sl_v2.jsonl.find("\"tag\":\"P_120\"") != std::string::npos &&
                sl_v2.jsonl.find("\"tag\":\"R_120\"") != std::string::npos &&
                sl_v2.jsonl.find("\"tag\":\"R_110\"") != std::string::npos &&
                sl_v2.jsonl.find("\"tag\":\"R_130\"") != std::string::npos &&
                sl_v2.jsonl.find("\"tag\":\"R_10\"") == std::string::npos &&
                sl_v2.jsonl.find("\"tag\":\"R_230\"") == std::string::npos;

            // Also verify centered per-bookmark selection under tight overflow cap:
            // On a busy window [t-2000 .. t+2000] where total bytes >> raw_cap, BOTH bookmarks must
            // keep their exact bug moment (t=100000 & t=320000) and drop outer edges (t-2000) first!
            std::vector<report_stream_detail::CandidateLine> fb_cands;
            uint64_t fseq = 0;
            for (int off = -2000; off <= 2000; off += 100) {
                fb_cands.push_back(report_stream_detail::CandidateLine{
                    0, 0, fseq++, 100000 + off, true, false,
                    "{\"type\":\"row\",\"bm\":1,\"off\":" + std::to_string(off) + ",\"p\":\"" + std::string(120, 'a') + "\"}"});
            }
            for (int off = -2000; off <= 2000; off += 100) {
                fb_cands.push_back(report_stream_detail::CandidateLine{
                    0, 1, fseq++, 320000 + off, true, false,
                    "{\"type\":\"row\",\"bm\":2,\"off\":" + std::to_string(off) + ",\"p\":\"" + std::string(120, 'b') + "\"}"});
            }
            const auto bms2 = parse_bookmarks_from_glog(
                "  1:40 Bot Warfare bookmark: t 100000 map mp_alpha mode dom pos 1,2,3 bot 1 ref viewed note bm1\n"
                "  5:20 Bot Warfare bookmark: t 320000 map mp_alpha mode dom pos 4,5,6 bot 2 ref viewed note bm2\n");
            const SliceResult fb_sl = report_stream_detail::slice_candidates_in_memory(
                fb_cands, fb_cands.size(), bms2, {{0, 1}}, {0, 0}, 2000, 1600, {});
            const bool fb_fair_ok = fb_sl.overflowed_raw_cap &&
                                    fb_sl.jsonl.find("\"bm\":1,\"off\":0") != std::string::npos &&
                                    fb_sl.jsonl.find("\"bm\":2,\"off\":0") != std::string::npos &&
                                    fb_sl.jsonl.find("\"off\":-2000") == std::string::npos;

            check("c36f-blackbox-v2-schema-and-inherited-ms",
                  meta_ok && v2_inherit_ok && fb_fair_ok,
                  "meta_ok=" + std::to_string(meta_ok) + " inherit_ok=" + std::to_string(v2_inherit_ok) +
                  " fb_fair=" + std::to_string(fb_fair_ok));
        }
    }

    const DirSnapshot real_reports_after = snapshot_dir_state(real_reports_dir);
    check("c34c-selftest-never-touches-real-reports-dir",
          real_reports_after == real_reports_before,
          "before=" + std::to_string(real_reports_before.entries.size()) +
          " after=" + std::to_string(real_reports_after.entries.size()));

    fs::remove_all(tmp, ec);
    std::printf("SELFTEST: %s (%d failures)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}

// ------------------------------------------------------------------ --selftest-bundle
// The real check-and-place code on a copy of a real bundle, in a temp root. `source` is only read.
int run_bundle_selftest(const fs::path& source) {
    int fails = 0;
    auto check = [&](const std::string& label, bool ok, const std::string& detail = "") {
        if (!ok) ++fails;
        std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", label.c_str(), detail.empty() ? "" : ": ", detail.c_str());
    };
    const auto ms_since = [](std::chrono::steady_clock::time_point t0) {
        return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count()) + " ms";
    };
    char self_buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, self_buf, MAX_PATH);
    const std::string self_exe = self_buf;

    std::error_code ec;
    const fs::path root = fs::temp_directory_path() /
                          ("bwded_bundle_selftest_" + std::to_string(GetCurrentProcessId()));
    const ScopedSelftestReportsDir reports_guard(root / "selftest_reports");
    const fs::path bundle = root / "plugins" / "bwded";
    fs::remove_all(root, ec);
    const auto source_before = tree_hashes(source);
    fs::create_directories(bundle.parent_path(), ec);
    fs::copy(source, bundle, fs::copy_options::recursive, ec);
    check("copy of the bundle made", !ec && fs::is_regular_file(bundle / "manifest.json"), ec.message());
    fs::remove(bundle / "host.ini", ec);  // names this PC's job queue; not part of what is tested
    fs::create_directories(root / "storage" / "iw5" / "admin", ec);
    write_file_atomic(root / "storage" / "iw5" / "z_svr_bots.iwd", "stand-in pack");
    write_file_atomic(root / "storage" / "iw5" / "admin" / "my_rules.dsr", "gameOpt gametype \"war\"\n");

    const std::string start_map = "mp_dome";
    const int port = 27557;
    SessionRequest req;
    req.port = port; req.map_name = start_map; req.gametype = "dom";
    req.recipe_name = "bw_session_" + std::to_string(port);
    const SessionLayout l = make_layout(root, port, start_map, req.recipe_name);

    // Good copy: accepted, every listed data file placed with its listed hash and nothing else, then all taken out.
    const auto before = tree_hashes(root);
    Manifest mf; SessionMarker mark; std::string err;
    auto t0 = std::chrono::steady_clock::now();
    const bool accepted = preflight(l, req, &mf, &err);
    const std::string check_ms = ms_since(t0);
    check("good bundle accepted", accepted, accepted
          ? std::to_string(mf.files.size()) + " files, " + std::to_string(mf.total_bytes) + " bytes, checked in " + check_ms
          : err);
    t0 = std::chrono::steady_clock::now();
    const bool staged = accepted && stage_session(l, req, mf, &mark, &err);
    check("good bundle staged", staged, staged ? "in " + ms_since(t0) : err);
    size_t listed = 0;
    size_t right = 0;
    std::map<std::string, size_t> by_map;
    size_t longest = 0;
    bool has_data_chat = false;
    for (const auto& [rel, sha] : mf.files) {
        const std::string name = data_entry_name(rel);
        if (name.empty()) continue;
        if (name == "botchat.default.txt") has_data_chat = true;
        ++listed;
        if (sha256_file(l.data_dir / name) == sha) ++right;
        if (name.rfind("mp_", 0) == 0) ++by_map[name.substr(0, name.find('.'))];
        longest = std::max(longest, ("FAILED: " + no_server("Damaged file: " + rel)).size());
    }
    if (!has_data_chat) {
        auto rcit = mf.files.find("botchat.default.txt");
        if (rcit != mf.files.end()) {
            ++listed;
            if (sha256_file(l.data_dir / "botchat.default.txt") == rcit->second) ++right;
        }
    }
    const size_t placed = tree_hashes(l.data_dir).size();
    check("every listed data file placed, with its hash", listed > 0 && right == listed && placed == listed + 1,
          std::to_string(right) + " of " + std::to_string(listed) + " right; " + std::to_string(placed) +
          " files in botnav/ (the data and the peekstub switch)");
    check("all stock maps placed (>=52)", by_map.size() >= 52, std::to_string(by_map.size()) + " maps");
    std::printf("INFO longest damaged-file popup text: %zu characters\n", longest);
    const TakeOutReport rep = take_out(l, mark, {}, 2, 10);
    const std::string left = tree_difference(before, tree_hashes(root));
    check("taken out, nothing left and the bundle unchanged", rep.errors.empty() && left.empty(),
          rep.errors.empty() ? left : rep.errors.front());

    // Bad copies: one byte changed, or the file gone, in a map other than the first, for each file type it has.
    size_t types = 0;
    for (const char* ext : {"bna", "bnm1", "btz", "bvo1", "btc1", "bsk1", "nav"}) {
        const std::string rel = std::string("data/mp_paris.") + ext;
        if (mf.files.find(rel) == mf.files.end()) {
            std::printf("INFO %s is not in this bundle\n", rel.c_str());
            continue;
        }
        const fs::path file = bundle / rel;
        const fs::path aside = root.parent_path() / (root.filename().string() + ".aside");
        fs::copy_file(file, aside, fs::copy_options::overwrite_existing, ec);
        const uint64_t size = fs::file_size(file, ec);
        bool changed = false;
        {
            std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
            const auto at = static_cast<std::streamoff>(size / 2);
            char c = 0;
            f.seekg(at);
            f.get(c);
            f.seekp(at);
            f.put(static_cast<char>(c ^ 1));
            f.flush();
            changed = size > 0 && f.good();
        }
        changed = changed && fs::file_size(file, ec) == size && sha256_file(file) != sha256_file(aside);
        std::string popup;
        std::string why = refusal_problem(root, port, start_map, "bad", "Damaged file: " + rel, self_exe, &popup);
        check("one byte changed in " + rel + " refused", changed && why.empty(), changed && why.empty() ? popup : "changed=" +
              std::to_string(changed) + why);
        fs::remove(file, ec);
        why = refusal_problem(root, port, start_map, "bad", "Missing file: " + rel, self_exe, &popup);
        check("missing " + rel + " refused", why.empty(), why.empty() ? popup : why);
        fs::copy_file(aside, file, fs::copy_options::overwrite_existing, ec);
        fs::remove(aside, ec);
        ++types;
    }
    check("at least two file types tried", types >= 2, std::to_string(types));

    g_test_free_bytes = mf.total_bytes + kDiskMarginBytes - 1;
    std::string popup;
    const std::string why = refusal_problem(root, port, start_map, "full", "Not enough disk space: ", self_exe, &popup);
    g_test_free_bytes.reset();
    check("one byte too little disk refused", why.empty(), why.empty() ? popup : why);

    // After all of that, the repaired copy is good again.
    SessionMarker mark2;
    const auto again = tree_hashes(root);
    const bool ok_again = preflight(l, req, &mf, &err) && stage_session(l, req, mf, &mark2, &err);
    const TakeOutReport rep2 = take_out(l, mark2, {}, 2, 10);
    const std::string left2 = tree_difference(again, tree_hashes(root));
    check("the repaired bundle is accepted, staged and taken out", ok_again && rep2.errors.empty() && left2.empty(),
          ok_again ? left2 : err);
    check("the source folder was only read", tree_difference(source_before, tree_hashes(source)).empty());

    fs::remove_all(root, ec);
    check("temp root removed", !fs::exists(root));
    std::printf("BUNDLE SELFTEST: %s (%d failures)\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    fs::path selftest_bundle;
    fs::path selftest_report_dir;
    fs::path selftest_report_mm_dir;
    fs::path selftest_report_multimap_dir;
    fs::path bench_report_dir;
    int bench_report_mb = 200;
    fs::path drain_jobs_dir;
    fs::path problem_log_path;
    fs::path root;
    int port = 0;
    uint32_t game_pid = 0;
    bool do_sweep = false;
    bool do_selftest = false;
    bool check_game_running = false;
    bool fake_ready_mode = false;
    int sample_names_n = 0;
    int fake_server_ms = -1;
    fs::path ready_root;
    std::string ready_map;
    fs::path quit_flush_dir;
    bool ignore_quit = false;
    uint32_t send_quit_pid = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--selftest") do_selftest = true;
        else if (a == "--selftest-bundle" && i + 1 < argc) selftest_bundle = argv[++i];
        else if (a == "--selftest-report" && i + 1 < argc) selftest_report_dir = argv[++i];
        else if (a == "--selftest-report-multimember" && i + 1 < argc) selftest_report_mm_dir = argv[++i];
        else if (a == "--selftest-report-multimap" && i + 1 < argc) selftest_report_multimap_dir = argv[++i];
        else if (a == "--bench-report" && i + 1 < argc) {
            bench_report_dir = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') bench_report_mb = std::clamp(std::atoi(argv[++i]), 1, 512);
        }
        else if (a == "--drain-report-jobs" && i + 1 < argc) drain_jobs_dir = argv[++i];
        else if (a == "--log-problem" && i + 1 < argc) problem_log_path = argv[++i];
        else if (a == "--check-game-running") check_game_running = true;
        else if (a == "--sweep") do_sweep = true;
        else if (a == "--selftest-fake-ready") fake_ready_mode = true;
        else if (a == "--sample-names") {
            sample_names_n = (i + 1 < argc && argv[i + 1][0] != '-') ? std::atoi(argv[++i]) : 12;
        }
        else if (a == "--fake-server" && i + 1 < argc) fake_server_ms = std::atoi(argv[++i]);
        else if (a == "--ready-root" && i + 1 < argc) ready_root = argv[++i];
        else if (a == "--quit-flush-dir" && i + 1 < argc) quit_flush_dir = argv[++i];
        else if (a == "--ignore-quit") ignore_quit = true;
        else if (a == "--send-quit" && i + 1 < argc) send_quit_pid = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (a == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--map" && i + 1 < argc) ready_map = argv[++i];
        else if (a == "--root" && i + 1 < argc) root = argv[++i];
        else if (a == "--session" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--game-pid" && i + 1 < argc) game_pid = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
    }

    if (!drain_jobs_dir.empty()) {
        return drain_report_jobs_dir(drain_jobs_dir, problem_log_path, /*use_mutex=*/true);
    }
    if (send_quit_pid != 0) {
        return send_console_line_attached(send_quit_pid, "quit") ? 0 : 1;
    }
    if (fake_server_ms >= 0) {
        return run_fake_server(fake_server_ms, ready_root, port, ready_map, quit_flush_dir, ignore_quit);
    }
    if (check_game_running) {
        const auto pids = find_running_game_pids(/*include_launcher=*/true, GetCurrentProcessId());
        if (pids.empty()) {
            std::printf("GAME_RUNNING: NONE\n");
            return 0;
        }
        std::printf("GAME_RUNNING:");
        for (uint32_t pid : pids) std::printf(" %u", pid);
        std::printf("\n");
        return 1;
    }
    if (!selftest_report_dir.empty()) {
        std::error_code ec;
        const fs::path trace_dir = selftest_report_dir / "trace_in";
        const fs::path out_dir = selftest_report_dir / "reports_out";
        fs::create_directories(trace_dir, ec);
        const std::string syn_user = "SecretTester99";
        const std::string syn_path = std::string(1, 'C') + ":\\Users\\" + syn_user + "\\AppData\\Local\\Plutonium\\plugins\\botnav\\mp_favela.bna";
        std::ostringstream bbox;
        bbox << "{\"k\":\"head\",\"map\":\"mp_favela\",\"gametype\":\"sd\"}\n";
        for (int sec = 0; sec <= 240; ++sec) {
            bbox << "{\"k\":\"step\",\"step\":" << (sec + 1) << ",\"ms\":" << (sec * 1000)
                 << ",\"msg\":\"user=" << syn_user << " ip=192.168.7.55\"}\n";
        }
        write_file_atomic(trace_dir / "mp_favela-100-1-001.bbox.jsonl", bbox.str());
        const fs::path demo = selftest_report_dir / "sample.demo";
        write_file_atomic(demo, std::string(2048, 'T'));
        PackReportOptions opts;
        opts.reports_dir = out_dir;
        opts.trace_dir = trace_dir;
        opts.demo_path = demo;
        opts.map_name = "mp_favela";
        opts.gametype = "sd";
        opts.fs_game = "mods/bwr_beta";
        opts.date_stamp = "20261203_235959";
        opts.glog_text = "  2:00 Bot Warfare bookmark: t 120000 map mp_favela mode sd pos 10,20,30 bot 3 ref viewed note stuck on ladder " + syn_user + " 10.1.2.3\n";
        opts.botnav_log_text = "state ready\npoly map mp_favela: loaded [" + syn_path + "]\n";
        opts.bot_dvars["bots_skill"] = "2";
        opts.extra_usernames = {syn_user};
        const PackReportResult pr = pack_playtest_report(opts);
        if (!pr.ok) {
            std::printf("FAIL selftest-report: %s\n", pr.error.c_str());
            return 1;
        }
        std::printf("REPORT_ZIP=%s\nREPORT_GZ=%s\n", pr.zip_path.string().c_str(), pr.full_trace_gz_path.string().c_str());
        return 0;
    }
    if (!selftest_report_mm_dir.empty()) {
        // Generate >5 MB synthetic trace (forcing >=2 RFC 1952 4 MB gzip members with PII across boundary)
        std::error_code ec;
        const fs::path trace_dir = selftest_report_mm_dir / "trace_in";
        const fs::path out_dir = selftest_report_mm_dir / "reports_out";
        fs::create_directories(trace_dir, ec);
        const std::string syn_user = "BoundarySecret99";
        size_t total_lines = 0;
        {
            std::ofstream tf(trace_dir / "mp_dome-100-1-001.bbox.jsonl", std::ios::binary | std::ios::trunc);
            tf << "{\"k\":\"head\",\"map\":\"mp_dome\",\"gametype\":\"dom\"}\n";
            ++total_lines;
            tf << "{\"k\":\"lobby\",\"seed\":4242,\"chemistry\":\"sweaty\"}\n";
            ++total_lines;
            size_t bytes_written = 0;
            int step = 0;
            while (bytes_written < 5500000) {
                ++step;
                std::string ln = "{\"k\":\"step\",\"step\":" + std::to_string(step) +
                                 ",\"ms\":" + std::to_string(step * 50) +
                                 ",\"bot\":3,\"pos\":[120,340,16],\"note\":\"u=" + syn_user +
                                 " ip=192.168.7.55 pad=abcdefghijklmnopqrstuvwxyz0123456789abcdef\"}\n";
                tf.write(ln.data(), static_cast<std::streamsize>(ln.size()));
                bytes_written += ln.size();
                ++total_lines;
            }
        }
        PackReportOptions opts;
        opts.reports_dir = out_dir;
        opts.trace_dir = trace_dir;
        opts.map_name = "mp_dome";
        opts.gametype = "dom";
        opts.date_stamp = "20261231_190000";
        opts.extra_usernames = {syn_user};
        opts.write_full_trace_gz = true;
        const PackReportResult pr = pack_playtest_report(opts);
        if (!pr.ok) {
            std::printf("FAIL selftest-report-multimember: %s\n", pr.error.c_str());
            return 1;
        }
        std::printf("REPORT_ZIP=%s\nREPORT_GZ=%s\nEXPECTED_LINES=%zu\n",
                    pr.zip_path.string().c_str(), pr.full_trace_gz_path.string().c_str(), total_lines);
        return 0;
    }
    if (!selftest_report_multimap_dir.empty()) {
        std::error_code ec;
        const fs::path trace_dir = selftest_report_multimap_dir / "trace_in";
        const fs::path out_dir = selftest_report_multimap_dir / "reports_out";
        fs::create_directories(trace_dir, ec);
        // 3-map session where alphabetical order (alpha, dome, terminal) != chronological series order (terminal=1, alpha=2, dome=3)
        {
            std::ostringstream s1;
            s1 << "{\"k\":\"head\",\"map\":\"mp_terminal_cls\",\"gametype\":\"dom\"}\n";
            for (int sec = 0; sec <= 240; ++sec) {
                s1 << "{\"k\":\"step\",\"ms\":" << (sec * 1000) << ",\"tag\":\"MAP_TERM_ONLY\"}\n";
            }
            write_file_atomic(trace_dir / "mp_terminal_cls-100-1-001.bbox.jsonl", s1.str());
        }
        {
            std::ostringstream s2;
            s2 << "{\"k\":\"head\",\"map\":\"mp_alpha\",\"gametype\":\"dom\"}\n";
            for (int sec = 0; sec <= 240; ++sec) {
                s2 << "{\"k\":\"step\",\"ms\":" << (sec * 1000) << ",\"tag\":\"MAP_ALPHA_HIT\"}\n";
            }
            write_file_atomic(trace_dir / "mp_alpha-100-2-001.bbox.jsonl", s2.str());
        }
        {
            std::ostringstream s3p1;
            s3p1 << "{\"k\":\"head\",\"map\":\"mp_dome\",\"gametype\":\"dom\"}\n";
            s3p1 << "{\"k\":\"lobby\",\"seed\":777,\"chemistry\":\"chaotic\"}\n";
            for (int sec = 0; sec <= 180; ++sec) {
                s3p1 << "{\"k\":\"step\",\"ms\":" << (sec * 1000) << ",\"tag\":\"MAP_DOME_P1\"}\n";
            }
            write_file_atomic(trace_dir / "mp_dome-100-3-001.bbox.jsonl", s3p1.str());
            std::ostringstream s3p2;
            for (int sec = 181; sec <= 190; ++sec) {
                s3p2 << "{\"k\":\"step\",\"ms\":" << (sec * 1000) << ",\"tag\":\"MAP_DOME_P2\"}\n";
            }
            write_file_atomic(trace_dir / "mp_dome-100-3-002.bbox.jsonl", s3p2.str());
        }

        // 1. !bug on mp_alpha at t=120000 -> must isolate mp_alpha only (not mp_terminal_cls or mp_dome)
        PackReportOptions ob;
        ob.reports_dir = out_dir;
        ob.trace_dir = trace_dir;
        ob.map_name = "mp_dome";
        ob.gametype = "dom";
        ob.date_stamp = "20261231_190100";
        ob.glog_text = "  2:00 Bot Warfare bookmark: t 120000 map mp_alpha mode dom pos 1,2,3 bot 2 ref viewed note alpha bug\n";
        ob.write_full_trace_gz = false;
        const PackReportResult pr_bug = pack_playtest_report(ob);

        // 2. No bookmarks -> must tail mp_dome series 3 (both -002 and -001 with k:lobby seed=777), NOT mp_terminal_cls
        PackReportOptions onb = ob;
        onb.date_stamp = "20261231_190200";
        onb.glog_text = "  0:00 InitGame\n";
        onb.write_full_trace_gz = false;
        const PackReportResult pr_nobm = pack_playtest_report(onb);

        // 3. Cap exceeded -> skips .gz, notes reason in match_meta.json & bookmarks.txt, still writes valid ZIP
        PackReportOptions ocap = onb;
        ocap.date_stamp = "20261231_190300";
        ocap.write_full_trace_gz = true;
        ocap.max_full_trace_raw_bytes = 4096;
        const PackReportResult pr_cap = pack_playtest_report(ocap);

        // 4. Real Blackbox v2 schema + 2 bookmarks under tight candidate budget (proves inherited cur_ms
        // for type:players/row, fair core +-10 s reservation so Bookmark #1 never starves Bookmark #2,
        // and kAttempts step-down when +-45 s exceeds raw_cap).
        const fs::path v2_dir = selftest_report_multimap_dir / "trace_v2";
        fs::create_directories(v2_dir, ec);
        {
            std::ofstream vf(v2_dir / "mp_alpha-100-1-001.bbox.jsonl", std::ios::binary | std::ios::trunc);
            vf << "{\"type\":\"head\",\"v\":2,\"ms\":0,\"map\":\"mp_alpha\",\"gametype\":\"dom\"}\n";
            vf << "{\"type\":\"rules\",\"ms\":0,\"maxclients\":18}\n";
            vf << "{\"type\":\"phase\",\"ms\":50,\"phase\":\"playing\"}\n";
            vf << "{\"type\":\"lobby\",\"ms\":100,\"seed\":888,\"chemistry\":\"sweaty\"}\n";
            std::mt19937 rng(0x51525354u);
            auto make_incomp = [&](size_t n) {
                static const char kHex[] = "0123456789abcdef";
                std::string s;
                s.reserve(n);
                for (size_t i = 0; i < n; ++i) s.push_back(kHex[rng() & 15u]);
                return s;
            };
            for (int sec = 0; sec <= 400; ++sec) {
                vf << "{\"type\":\"step\",\"ms\":" << (sec * 1000) << ",\"seq\":" << sec << "}\n";
                vf << "{\"type\":\"players\",\"p\":[[0,10,20,30]],\"tag\":\"V2P_" << sec << "\",\"pad\":\"" << make_incomp(140) << "\"}\n";
                vf << "{\"type\":\"row\",\"bot\":1,\"tag\":\"V2R_" << sec << "\",\"pad\":\"" << make_incomp(140) << "\"}\n";
            }
            vf << "{\"type\":\"end\",\"ms\":400000,\"why\":\"game-shutdown\"}\n";
        }
        PackReportOptions ov2;
        ov2.reports_dir = out_dir;
        ov2.trace_dir = v2_dir;
        ov2.map_name = "mp_alpha";
        ov2.gametype = "dom";
        ov2.date_stamp = "20261231_190400";
        ov2.glog_text =
            "  1:40 Bot Warfare bookmark: t 100000 map mp_alpha mode dom pos 1,2,3 bot 1 ref viewed note bm1\n"
            "  5:20 Bot Warfare bookmark: t 320000 map mp_alpha mode dom pos 4,5,6 bot 2 ref viewed note bm2\n";
        ov2.write_full_trace_gz = false;
        // Force genuine step-down: +-45 s high-entropy slice (~30 KB compressed) exceeds max_zip_bytes=16 KB,
        // so kAttempts must step down to a tighter window (<45 s) while preserving BOTH bm1 and bm2!
        ov2.max_candidate_slice_bytes = 128 * 1024;
        ov2.max_zip_bytes = 16 * 1024;
        const PackReportResult pr_v2 = pack_playtest_report(ov2);

        if (!pr_bug.ok || !pr_nobm.ok || !pr_cap.ok || !pr_v2.ok) {
            std::printf("FAIL selftest-report-multimap\n");
            return 1;
        }
        std::printf("ZIP_BUG=%s\nZIP_NOBM=%s\nZIP_CAP=%s\nCAP_GZ=%s\nZIP_V2=%s\nV2_WIN=%lld\n",
                    pr_bug.zip_path.string().c_str(),
                    pr_nobm.zip_path.string().c_str(),
                    pr_cap.zip_path.string().c_str(),
                    pr_cap.full_trace_gz_path.string().c_str(),
                    pr_v2.zip_path.string().c_str(),
                    static_cast<long long>(pr_v2.used_window_sec));
        return 0;
    }
    if (!bench_report_dir.empty()) {
        std::error_code ec;
        fs::remove_all(bench_report_dir, ec);
        const fs::path trace_dir = bench_report_dir / "trace_in";
        const fs::path out_dir = bench_report_dir / "reports_out";
        fs::create_directories(trace_dir, ec);
        const uint64_t target_bytes = static_cast<uint64_t>(bench_report_mb) * 1024ull * 1024ull;
        const uint64_t per_file = target_bytes / 2;
        const auto t_gen0 = std::chrono::steady_clock::now();
        for (int fidx = 1; fidx <= 2; ++fidx) {
            const std::string map = (fidx == 1) ? "mp_alpha" : "mp_dome";
            std::ofstream tf(trace_dir / (map + "-100-" + std::to_string(fidx) + "-001.bbox.jsonl"),
                             std::ios::binary | std::ios::trunc);
            tf << "{\"k\":\"head\",\"map\":\"" << map << "\",\"gametype\":\"dom\"}\n";
            tf << "{\"k\":\"lobby\",\"seed\":12345,\"chemistry\":\"balanced\"}\n";
            uint64_t written = 0;
            int step = 0;
            while (written < per_file) {
                ++step;
                char buf[256];
                const int n = std::snprintf(
                    buf, sizeof(buf),
                    "{\"k\":\"step\",\"step\":%d,\"ms\":%d,\"bot\":%d,\"pos\":[%d,%d,%d],\"vel\":[%d,%d,0],\"st\":\"move\",\"wp\":%d,\"goal\":%d,\"vis\":%d}\n",
                    step, step * 50, step % 12, (step * 7) % 2000, (step * 11) % 2000, 16,
                    (step * 3) % 190, (step * 5) % 190, step % 512, (step + 17) % 512, step % 2);
                if (n > 0) {
                    tf.write(buf, n);
                    written += static_cast<uint64_t>(n);
                }
            }
        }
        const auto t_pack0 = std::chrono::steady_clock::now();
        PackReportOptions opts;
        opts.reports_dir = out_dir;
        opts.trace_dir = trace_dir;
        opts.map_name = "mp_dome";
        opts.gametype = "dom";
        opts.date_stamp = "20261231_200000";
        opts.glog_text = "  2:00 Bot Warfare bookmark: t 120000 map mp_alpha mode dom pos 10,20,30 bot 3 ref viewed note bench check\n";
        opts.write_full_trace_gz = true;
        const PackReportResult pr = pack_playtest_report(opts);
        const auto t_pack1 = std::chrono::steady_clock::now();
        const double gen_s = std::chrono::duration<double>(t_pack0 - t_gen0).count();
        const double pack_s = std::chrono::duration<double>(t_pack1 - t_pack0).count();
        PROCESS_MEMORY_COUNTERS pmc = {};
        double peak_mb = 0.0;
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            peak_mb = static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
        }
        const uint64_t gz_bytes = (!pr.full_trace_gz_path.empty() && fs::is_regular_file(pr.full_trace_gz_path, ec))
                                      ? fs::file_size(pr.full_trace_gz_path, ec) : 0;
        const double raw_mb = static_cast<double>(pr.total_raw_trace_bytes) / (1024.0 * 1024.0);
        const double mbps = (pack_s > 0.001) ? (raw_mb / pack_s) : 0.0;
        std::printf("BENCH_REPORT ok=%d raw=%.1fMB gen=%.2fs pack=%.2fs throughput=%.1fMB/s peak_rss=%.1fMB zip=%lluB gz=%lluB skipped_cap=%d err=%s\n",
                    pr.ok ? 1 : 0, raw_mb, gen_s, pack_s, mbps, peak_mb,
                    static_cast<unsigned long long>(pr.zip_bytes),
                    static_cast<unsigned long long>(gz_bytes),
                    pr.full_trace_gz_skipped_cap ? 1 : 0,
                    pr.error.c_str());
        fs::remove_all(bench_report_dir, ec);
        return pr.ok ? 0 : 1;
    }
    if (do_selftest) return run_selftest();
    if (!selftest_bundle.empty()) return run_bundle_selftest(selftest_bundle);
    if (sample_names_n > 0) {
        std::vector<std::string> owner_names;
        if (!root.empty()) {
            std::string raw;
            if (read_file_text(root / "storage" / "iw5" / "bots.txt", &raw)) {
                owner_names = parse_bots_txt_lines(raw);
            }
        }
        const GeneratedRoster r = generate_session_roster(
            static_cast<size_t>(std::clamp(sample_names_n, 1, 128)),
            owner_names, kDefaultOwnerNameSharePct, make_session_seed("sample"));
        for (size_t i = 0; i < r.names.size(); ++i) {
            const int f = classify_name_family(r.names[i]);
            const char* fn = (f >= 0 && f < kLeanFamilyCount) ? kLeanFamilyNames[f] : "neutral";
            std::printf("%2zu. %-15s  [%s]\n", i + 1, r.names[i].c_str(), fn);
        }
        std::printf("summary: count=%zu owner_mixed=%d generated=%d fams12=%d maxrep12=%d\n",
                    r.names.size(), r.owner_mixed_count, r.generated_count,
                    r.distinct_families_first12, r.max_family_repeat_first12);
        return 0;
    }
    if (root.empty()) {
        // Default root: two levels up from plugins/bwded/bwded-host.exe
        char exe[MAX_PATH] = {};
        if (GetModuleFileNameA(nullptr, exe, MAX_PATH) > 0) {
            root = fs::path(exe).parent_path().parent_path().parent_path();
        }
    }
    if (do_sweep) {
        std::string msg;
        const bool ok = sweep_root(root, &msg);
        std::printf("SWEEP %s: %s\n", ok ? "OK" : "FAIL", msg.c_str());
        return ok ? 0 : 1;
    }
    if (port > 0) {
        if (fake_ready_mode) {
            char self_exe_buf[MAX_PATH] = {};
            GetModuleFileNameA(nullptr, self_exe_buf, MAX_PATH);
            const std::vector<std::string> fake_argv = {
                self_exe_buf, "--fake-server", "20000",
                "--ready-root", root.string(), "--port", std::to_string(port), "--map", "mp_paris",
            };
            return run_session(root, port, game_pid, &fake_argv,
                               root / "storage" / "iw5" / "bwded" / "selftest_reports");
        }
        return run_session(root, port, game_pid);
    }
    std::printf("usage: bwded-host.exe --selftest | --sweep [--root DIR] | --session PORT [--root DIR] [--game-pid PID]\n");
    return 2;
}
