// bwr-updater.exe -- standalone native Win32 auto-updater for Bot Warfare Reborn.
//
// Canonical install path: <Plutonium>\plugins\bwded\bwr-updater.exe
// Pure Win32 + C++20 STL + WinHTTP + Windows CNG (bcrypt.lib), zero external deps.
//
// Modes:
//   (no args)                                      Interactive Win32 updater dialog (asks before downloading)
//   --check-only [--force]                         Silent check-only (fetches ONLY latest.json + .sig; 0 installer/map bytes)
//   --apply --wait-pid <pid> [--relaunch-game-dir <dir>] [--fs-game <mod>] [--root <pluto>]
//                                                  Self-copies to %TEMP%, waits for MW3 + bwded-host.exe, applies update, relaunches LAN
//   --skip-version "<core>:<map_data>"             Records skipped_version and clears update_status.json available flag
//   --disable-auto-check                           Disables auto_check in updater.json and clears update_status.json
#include "bwr_updater_core.hpp"

#include <winhttp.h>
#include <shellapi.h>
#include <commctrl.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

using namespace bwr_updater;

constexpr DWORD kCheckTimeoutMs = 5000;
constexpr DWORD kDownloadTimeoutMs = 60000;
constexpr size_t kMaxManifestBytes = 256 * 1024;
constexpr size_t kMaxSigBytes = 4096;

constexpr UINT WM_UPDATER_CHECK_DONE = WM_APP + 1;
constexpr UINT WM_UPDATER_PROGRESS = WM_APP + 2;
constexpr UINT WM_UPDATER_APPLY_DONE = WM_APP + 3;

constexpr int IDC_TITLE = 1001;
constexpr int IDC_STATUS = 1002;
constexpr int IDC_DETAILS = 1003;
constexpr int IDC_PROGRESS = 1004;
constexpr int IDC_PROGRESS_LBL = 1005;
constexpr int IDC_AUTOCHECK = 1006;
constexpr int IDC_BTN_INSTALL = 1007;
constexpr int IDC_BTN_NOTNOW = 1008;
constexpr int IDC_BTN_STOPCHECK = 1009;
constexpr int IDC_BTN_LAUNCH = 1010;
constexpr int IDC_BTN_RECHECK = 1011;

struct CliOptions {
    bool check_only = false;
    bool force = false;
    bool apply = false;
    bool self_copied = false;
    bool disable_auto_check = false;
    std::string skip_version;
    uint32_t wait_pid = 0;
    uint32_t wait_parent_pid = 0;
    fs::path root;
    fs::path state_dir;
    std::string relaunch_game_dir;
    std::string fs_game;
};

fs::path get_self_exe_path() {
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? fs::path(buf) : fs::path();
}

fs::path derive_pluto_root(const fs::path& self_exe) {
    // <Plutonium>\plugins\bwded\bwr-updater.exe -> 3 parents up
    if (self_exe.empty()) return {};
    const fs::path d1 = self_exe.parent_path();
    const fs::path d2 = d1.parent_path();
    const fs::path d3 = d2.parent_path();
    return d3;
}

CliOptions parse_cli() {
    CliOptions o;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::string a = wide_to_utf8(argv[i]);
            if (a == "--check-only") o.check_only = true;
            else if (a == "--force") o.force = true;
            else if (a == "--apply") o.apply = true;
            else if (a == "--self-copied") o.self_copied = true;
            else if (a == "--disable-auto-check") o.disable_auto_check = true;
            else if (a == "--skip-version" && i + 1 < argc) o.skip_version = wide_to_utf8(argv[++i]);
            else if (a == "--wait-pid" && i + 1 < argc) {
                o.wait_pid = static_cast<uint32_t>(std::wcstoul(argv[++i], nullptr, 10));
            } else if (a == "--wait-parent-pid" && i + 1 < argc) {
                o.wait_parent_pid = static_cast<uint32_t>(std::wcstoul(argv[++i], nullptr, 10));
            } else if (a == "--root" && i + 1 < argc) {
                o.root = fs::path(argv[++i]);
            } else if (a == "--state-dir" && i + 1 < argc) {
                o.state_dir = fs::path(argv[++i]);
            } else if (a == "--relaunch-game-dir" && i + 1 < argc) {
                o.relaunch_game_dir = wide_to_utf8(argv[++i]);
            } else if (a == "--fs-game" && i + 1 < argc) {
                o.fs_game = wide_to_utf8(argv[++i]);
            }
        }
        LocalFree(argv);
    }
    if (o.root.empty()) {
        o.root = derive_pluto_root(get_self_exe_path());
    }
    if (o.state_dir.empty()) {
        o.state_dir = get_local_app_data_dir();
    }
    return o;
}

// ------------------------------------------------------------------ WinHTTP (strict HTTPS + manual 4-host redirects)

HINTERNET open_winhttp_session(DWORD timeout_ms) {
    HINTERNET h = WinHttpOpen(L"BWR-Updater/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h) {
        h = WinHttpOpen(L"BWR-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (h) {
        WinHttpSetTimeouts(h, static_cast<int>(timeout_ms), static_cast<int>(timeout_ms),
                           static_cast<int>(timeout_ms), static_cast<int>(timeout_ms));
    }
    return h;
}

using ProgressCallback = std::function<void(uint64_t done, uint64_t total)>;

bool winhttp_fetch_impl(const std::string& initial_url,
                        DWORD timeout_ms,
                        size_t max_bytes,
                        const fs::path* dest_file,
                        const std::string& expected_sha256,
                        std::string* out_mem,
                        const ProgressCallback& progress_cb,
                        const std::atomic<bool>* cancel_flag,
                        std::string* err) {
    HINTERNET hSession = open_winhttp_session(timeout_ms);
    if (!hSession) {
        if (err) *err = "WinHttpOpen failed (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }

    std::string cur_url = initial_url;
    bool ok = false;

    for (int hop = 0; hop <= kMaxRedirectHops; ++hop) {
        if (cancel_flag && cancel_flag->load()) {
            if (err) *err = "cancelled";
            break;
        }
        ParsedHttpsUrl parsed;
        if (!validate_download_url(cur_url, &parsed, err)) {
            break;
        }
        const std::wstring host_w = utf8_to_wide(parsed.host);
        const std::wstring path_w = utf8_to_wide(parsed.path_query);

        HINTERNET hConnect = WinHttpConnect(hSession, host_w.c_str(), parsed.port, 0);
        if (!hConnect) {
            if (err) *err = "could not connect to " + parsed.host;
            break;
        }
        HINTERNET hRequest = WinHttpOpenRequest(
            hConnect, L"GET", path_w.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!hRequest) {
            WinHttpCloseHandle(hConnect);
            if (err) *err = "WinHttpOpenRequest failed";
            break;
        }

        // Enforce manual redirect verification at every hop (Plan Sec 1.2 #2)
        DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY,
                         &redirect_policy, sizeof(redirect_policy));

        if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(hRequest, nullptr)) {
            const DWORD e = GetLastError();
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            if (err) *err = "network request failed (err=" + std::to_string(e) + ")";
            break;
        }

        DWORD status_code = 0;
        DWORD status_len = sizeof(status_code);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &status_len, WINHTTP_NO_HEADER_INDEX);

        if (status_code == 301 || status_code == 302 || status_code == 303 ||
            status_code == 307 || status_code == 308) {
            if (hop == kMaxRedirectHops) {
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                if (err) *err = "too many HTTP redirects (> 5)";
                break;
            }
            DWORD loc_bytes = 0;
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                WINHTTP_NO_OUTPUT_BUFFER, &loc_bytes, WINHTTP_NO_HEADER_INDEX);
            std::string location;
            if (loc_bytes > 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
                std::wstring loc_w(loc_bytes / sizeof(wchar_t), L'\0');
                if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                        loc_w.data(), &loc_bytes, WINHTTP_NO_HEADER_INDEX)) {
                    while (!loc_w.empty() && loc_w.back() == L'\0') loc_w.pop_back();
                    location = wide_to_utf8(loc_w);
                }
            }
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);

            std::string next_url;
            if (!resolve_redirect_url(cur_url, location, &next_url, err)) {
                break;
            }
            cur_url = std::move(next_url);
            continue;
        }

        if (status_code != 200) {
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            if (err) *err = "HTTP error " + std::to_string(status_code);
            break;
        }

        uint64_t total_len = 0;
        {
            wchar_t cl_buf[64] = {};
            DWORD cl_sz = sizeof(cl_buf);
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                    cl_buf, &cl_sz, WINHTTP_NO_HEADER_INDEX)) {
                total_len = _wcstoui64(cl_buf, nullptr, 10);
            }
        }

        std::ofstream fout;
        BCRYPT_ALG_HANDLE hash_alg = nullptr;
        BCRYPT_HASH_HANDLE hash_obj = nullptr;
        std::vector<UCHAR> hash_mem;
        if (dest_file) {
            std::error_code ec;
            fs::create_directories(dest_file->parent_path(), ec);
            fout.open(*dest_file, std::ios::binary | std::ios::trunc);
            if (!fout) {
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                if (err) *err = "could not open download staging file";
                break;
            }
            if (BCryptOpenAlgorithmProvider(&hash_alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
                DWORD obj_len = 0, cb = 0;
                if (BCryptGetProperty(hash_alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len),
                                      sizeof(obj_len), &cb, 0) == 0) {
                    hash_mem.resize(obj_len);
                    BCryptCreateHash(hash_alg, &hash_obj, hash_mem.data(), obj_len, nullptr, 0, 0);
                }
            }
            if (!hash_obj) {
                fout.close();
                std::error_code rec;
                fs::remove(*dest_file, rec);
                if (hash_alg) BCryptCloseAlgorithmProvider(hash_alg, 0);
                WinHttpCloseHandle(hRequest);
                WinHttpCloseHandle(hConnect);
                if (err) *err = "could not initialize SHA-256 hasher";
                break;
            }
        } else if (out_mem) {
            out_mem->clear();
        }

        uint64_t received = 0;
        std::vector<uint8_t> buf(65536);
        bool stream_ok = true;
        while (true) {
            if (cancel_flag && cancel_flag->load()) {
                stream_ok = false;
                if (err) *err = "cancelled";
                break;
            }
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
                stream_ok = false;
                if (err) *err = "download interrupted";
                break;
            }
            if (avail == 0) break;
            while (avail > 0) {
                const DWORD want = static_cast<DWORD>(std::min<DWORD>(avail, static_cast<DWORD>(buf.size())));
                DWORD got = 0;
                if (!WinHttpReadData(hRequest, buf.data(), want, &got)) {
                    stream_ok = false;
                    if (err) *err = "download read failed";
                    break;
                }
                if (got == 0) break;
                received += got;
                if (max_bytes > 0 && received > max_bytes) {
                    stream_ok = false;
                    if (err) *err = "response exceeded size cap";
                    break;
                }
                if (dest_file) {
                    fout.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(got));
                    if (!fout) {
                        stream_ok = false;
                        if (err) *err = "disk write failed while downloading";
                        break;
                    }
                    if (BCryptHashData(hash_obj, buf.data(), got, 0) != 0) {
                        stream_ok = false;
                        if (err) *err = "SHA-256 hash update failed";
                        break;
                    }
                } else if (out_mem) {
                    out_mem->append(reinterpret_cast<const char*>(buf.data()), got);
                }
                avail -= got;
                if (progress_cb) progress_cb(received, total_len);
            }
            if (!stream_ok) break;
        }

        if (dest_file) {
            fout.flush();
            fout.close();
            std::string got_hex;
            if (stream_ok) {
                UCHAR digest[32] = {};
                if (BCryptFinishHash(hash_obj, digest, 32, 0) == 0) {
                    static const char* kHex = "0123456789abcdef";
                    got_hex.resize(64);
                    for (int i = 0; i < 32; ++i) {
                        got_hex[i * 2] = kHex[(digest[i] >> 4) & 0xF];
                        got_hex[i * 2 + 1] = kHex[digest[i] & 0xF];
                    }
                }
            }
            if (hash_obj) BCryptDestroyHash(hash_obj);
            if (hash_alg) BCryptCloseAlgorithmProvider(hash_alg, 0);
            if (!stream_ok || (!expected_sha256.empty() && got_hex != expected_sha256)) {
                std::error_code rec;
                fs::remove(*dest_file, rec);
                if (stream_ok && err) {
                    *err = "SHA-256 checksum mismatch (download corrupted or tampered)";
                }
                stream_ok = false;
            }
        }

        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        ok = stream_ok;
        break;
    }

    WinHttpCloseHandle(hSession);
    return ok;
}

bool fetch_verified_latest(LatestManifest* out, std::string* err, const std::atomic<bool>* cancel_flag = nullptr) {
    std::string raw_json;
    std::string raw_sig;
    if (!winhttp_fetch_impl(kLatestJsonUrl, kCheckTimeoutMs, kMaxManifestBytes,
                            nullptr, "", &raw_json, nullptr, cancel_flag, err)) {
        return false;
    }
    if (!winhttp_fetch_impl(kLatestSigUrl, kCheckTimeoutMs, kMaxSigBytes,
                            nullptr, "", &raw_sig, nullptr, cancel_flag, err)) {
        return false;
    }
    return verify_and_parse_latest_manifest(raw_json, raw_sig, kExpectedRepo, out, err);
}

// ------------------------------------------------------------------ Core Setup.exe launch (ShellExecuteExW)

bool run_core_setup_silent(const fs::path& installer_exe, const fs::path& pluto_root,
                           const std::function<void()>& on_launched, std::string* err) {
    const std::wstring params = L"/SILENT /SUPPRESSMSGBOXES /NORESTART /DIR=" + quote_win_arg_w(pluto_root.wstring());
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"open";
    sei.lpFile = installer_exe.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        const DWORD e = GetLastError();
        if (err) {
            *err = (e == ERROR_CANCELLED)
                ? "installer elevation cancelled by user"
                : "could not launch Core-Setup.exe (err=" + std::to_string(e) + ")";
        }
        return false;
    }
    if (!sei.hProcess) {
        if (err) *err = "Core-Setup.exe did not return a process handle";
        return false;
    }
    if (on_launched) on_launched();
    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(sei.hProcess, &exit_code);
    CloseHandle(sei.hProcess);
    if (exit_code != 0) {
        if (err) *err = "Core-Setup.exe exited with code " + std::to_string(exit_code);
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ Self-copy for --apply

bool self_copy_and_reexec(const CliOptions& opt) {
    const fs::path self = get_self_exe_path();
    if (self.empty()) return false;
    const fs::path temp_dir = fs::temp_directory_path();
    fs::path target = temp_dir / "bwr-updater-run.exe";
    std::error_code ec;
    if (!fs::copy_file(self, target, fs::copy_options::overwrite_existing, ec) || ec) {
        target = temp_dir / ("bwr-updater-run-" + std::to_string(GetCurrentProcessId()) + ".exe");
        ec.clear();
        if (!fs::copy_file(self, target, fs::copy_options::overwrite_existing, ec) || ec) {
            return false;
        }
    }

    std::vector<std::wstring> args = {
        target.wstring(),
        L"--apply",
        L"--self-copied",
        L"--wait-parent-pid", std::to_wstring(GetCurrentProcessId()),
        L"--root", opt.root.wstring(),
        L"--state-dir", opt.state_dir.wstring(),
    };
    if (opt.wait_pid != 0) {
        args.push_back(L"--wait-pid");
        args.push_back(std::to_wstring(opt.wait_pid));
    }
    if (!opt.relaunch_game_dir.empty()) {
        args.push_back(L"--relaunch-game-dir");
        args.push_back(utf8_to_wide(opt.relaunch_game_dir));
    }
    if (!opt.fs_game.empty()) {
        args.push_back(L"--fs-game");
        args.push_back(utf8_to_wide(opt.fs_game));
    }

    std::wstring cmdline;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) cmdline.push_back(L' ');
        cmdline += quote_win_arg_w(args[i]);
    }
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NEW_PROCESS_GROUP, nullptr, temp_dir.c_str(), &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// ------------------------------------------------------------------ Silent CLI modes

int run_check_only(const CliOptions& opt) {
    UpdaterPrefs prefs = read_updater_prefs(opt.state_dir);
    if (!opt.force) {
        if (!prefs.auto_check) return 0;
        if (!is_cooldown_elapsed(prefs.last_checked_utc, now_utc_unix_seconds())) return 0;
    }

    const InstalledState inst = detect_installed_state(opt.root, opt.state_dir);
    LatestManifest latest;
    std::string err;
    if (!fetch_verified_latest(&latest, &err)) {
        return 1;
    }
    const std::string now_iso = format_utc_iso8601();
    prefs.last_checked_utc = now_iso;
    write_updater_prefs(opt.state_dir, prefs);

    const UpdatePlan plan = plan_update(inst, latest, prefs, /*ignore_skip=*/false, /*ignore_loop_guard=*/false);
    write_update_status(opt.state_dir, inst, &latest, plan, now_iso);
    return 0;
}

int run_skip_version(const CliOptions& opt) {
    UpdaterPrefs prefs = read_updater_prefs(opt.state_dir);
    prefs.skipped_version = opt.skip_version;
    write_updater_prefs(opt.state_dir, prefs);
    clear_update_status_available(opt.state_dir);
    return 0;
}

int run_disable_auto_check(const CliOptions& opt) {
    UpdaterPrefs prefs = read_updater_prefs(opt.state_dir);
    prefs.auto_check = false;
    write_updater_prefs(opt.state_dir, prefs);
    clear_update_status_available(opt.state_dir);
    return 0;
}

// ------------------------------------------------------------------ Apply pipeline (used by --apply and GUI)

struct ApplyCallbacks {
    std::function<void(const std::string& status, int pct)> on_progress;
    std::function<bool(const std::vector<std::string>& procs)> on_still_running_retry;
    std::atomic<bool>* cancel = nullptr;
};

bool execute_apply_pipeline(const CliOptions& opt, const LatestManifest* cached_latest,
                            const ApplyCallbacks& cb, std::string* err) {
    auto report = [&](const std::string& s, int pct) {
        if (cb.on_progress) cb.on_progress(s, pct);
    };

    // 0. If handed off from the live plugins/bwded/bwr-updater.exe, wait for the parent updater
    // process to exit cleanly so its executable file lock is released before Core files are replaced.
    if (opt.wait_parent_pid != 0 && opt.wait_parent_pid != GetCurrentProcessId()) {
        report("Preparing updater...", 2);
        bwded::wait_pid_exit(opt.wait_parent_pid, 10000);
    }

    // 1. Wait cleanly for MW3 and bwded-host.exe (never force-kill!)
    while (true) {
        report("Waiting for MW3 and Bot Server to close...", 5);
        std::vector<std::string> still;
        if (wait_for_bwr_processes_to_exit(opt.wait_pid, kDefaultProcessExitWaitMs, &still)) {
            break;
        }
        if (cb.cancel && cb.cancel->load()) {
            if (err) *err = "cancelled";
            return false;
        }
        if (!cb.on_still_running_retry || !cb.on_still_running_retry(still)) {
            if (err) *err = "MW3 or Bot Server is still running";
            return false;
        }
    }

    // 2. Fetch & cryptographically verify latest.json + .sig
    LatestManifest latest;
    if (cached_latest) {
        latest = *cached_latest;
    } else {
        report("Verifying signed release manifest from GitHub...", 12);
        if (!fetch_verified_latest(&latest, err, cb.cancel)) return false;
    }

    const InstalledState inst = detect_installed_state(opt.root, opt.state_dir);
    UpdaterPrefs prefs = read_updater_prefs(opt.state_dir);
    const UpdatePlan plan = plan_update(inst, latest, prefs, /*ignore_skip=*/true, /*ignore_loop_guard=*/true);
    if (!plan.available) {
        write_update_status(opt.state_dir, inst, &latest, plan, format_utc_iso8601());
        report("Bot Warfare Reborn is already up to date.", 100);
        return true;
    }

    // Stamp last_attempted_apply_version ONLY once mutating apply actually begins
    // (after downloads + SHA-256 succeed, and for Core-Setup.exe only after ShellExecuteExW
    // succeeds so a download hiccup or UAC cancel never suppresses future update checks).
    bool apply_stamped = false;
    auto stamp_apply_attempt = [&]() {
        if (!apply_stamped) {
            apply_stamped = true;
            prefs.last_attempted_apply_version = plan.version_key;
            write_updater_prefs(opt.state_dir, prefs);
        }
    };

    const fs::path staging = opt.state_dir / "updates" / "staging";
    std::error_code ec;
    fs::remove_all(staging, ec);
    ec.clear();
    fs::create_directories(staging, ec);

    auto cleanup_staging = [&]() {
        std::error_code cec;
        fs::remove_all(staging, cec);
    };

    // 3. Download & apply Mod Core if needed
    if (plan.need_core) {
        const fs::path core_file = staging / plan.core_asset.filename;
        report("Downloading " + plan.core_asset.filename + " (" +
                   format_mb_tenths(plan.core_asset.size_bytes) + " MB)...", 20);
        auto prog = [&](uint64_t done, uint64_t total) {
            const uint64_t denom = (total > 0) ? total : plan.core_asset.size_bytes;
            const int frac = denom > 0 ? static_cast<int>((done * 30ull) / denom) : 0;
            report("Downloading " + plan.core_asset.filename + "...", 20 + std::clamp(frac, 0, 30));
        };
        if (!winhttp_fetch_impl(plan.core_asset.url, kDownloadTimeoutMs, 0,
                                &core_file, plan.core_asset.sha256, nullptr, prog, cb.cancel, err)) {
            cleanup_staging();
            return false;
        }

        report("Installing Mod Core v" + latest.version + "...", 55);
        if (plan.use_setup_installer) {
            if (!run_core_setup_silent(core_file, opt.root, stamp_apply_attempt, err)) {
                cleanup_staging();
                return false;
            }
        } else {
            stamp_apply_attempt();
            if (!apply_portable_core_zip(opt.root, core_file, err)) {
                cleanup_staging();
                return false;
            }
        }
    }

    // 4. Download & apply Map Data Pack if needed (with automatic delta -> full fallback)
    if (plan.need_map_data) {
        const fs::path map_file = staging / plan.map_asset.filename;
        report("Downloading " + plan.map_asset.filename + " (" +
                   format_mb_tenths(plan.map_asset.size_bytes) + " MB)...", 60);
        auto prog = [&](uint64_t done, uint64_t total) {
            const uint64_t denom = (total > 0) ? total : plan.map_asset.size_bytes;
            const int frac = denom > 0 ? static_cast<int>((done * 25ull) / denom) : 0;
            report("Downloading " + plan.map_asset.filename + "...", 60 + std::clamp(frac, 0, 25));
        };
        if (!winhttp_fetch_impl(plan.map_asset.url, kDownloadTimeoutMs, 0,
                                &map_file, plan.map_asset.sha256, nullptr, prog, cb.cancel, err)) {
            cleanup_staging();
            return false;
        }

        report("Verifying and applying Map Data v" + std::to_string(latest.map_data.version) + "...", 88);
        stamp_apply_attempt();
        std::string map_err;
        bool map_ok = apply_map_data_zip(opt.root, map_file, plan.use_map_delta, &map_err);
        if (!map_ok && plan.use_map_delta) {
            // Automatic full fallback (Plan Sec 2.2 #5 & Sec 3.1)
            report("Delta check failed; downloading full " + plan.map_full_fallback.filename + "...", 70);
            const fs::path full_file = staging / plan.map_full_fallback.filename;
            auto prog_full = [&](uint64_t done, uint64_t total) {
                const uint64_t denom = (total > 0) ? total : plan.map_full_fallback.size_bytes;
                const int frac = denom > 0 ? static_cast<int>((done * 20ull) / denom) : 0;
                report("Downloading full " + plan.map_full_fallback.filename + "...", 70 + std::clamp(frac, 0, 20));
            };
            if (!winhttp_fetch_impl(plan.map_full_fallback.url, kDownloadTimeoutMs, 0,
                                    &full_file, plan.map_full_fallback.sha256, nullptr, prog_full, cb.cancel, err)) {
                cleanup_staging();
                return false;
            }
            report("Verifying and applying full Map Data v" + std::to_string(latest.map_data.version) + "...", 92);
            map_ok = apply_map_data_zip(opt.root, full_file, /*is_delta=*/false, &map_err);
        }
        if (!map_ok) {
            cleanup_staging();
            if (err) *err = map_err;
            return false;
        }
    }

    cleanup_staging();

    // 5. Update status & clear loop guard ONLY if installed state now satisfies latest.json
    const InstalledState inst_after = detect_installed_state(opt.root, opt.state_dir);
    prefs.last_checked_utc = format_utc_iso8601();
    finalize_loop_guard_prefs(inst_after, latest, plan.version_key, &prefs);
    write_updater_prefs(opt.state_dir, prefs);

    UpdatePlan done_plan;
    done_plan.kind = UpdateKind::kNone;
    done_plan.available = false;
    write_update_status(opt.state_dir, inst_after, &latest, done_plan, prefs.last_checked_utc);
    report("Update complete!", 100);
    return true;
}

// ------------------------------------------------------------------ Win32 GUI

struct GuiState {
    CliOptions opt;
    HWND hwnd = nullptr;
    HFONT font_body = nullptr;
    HFONT font_title = nullptr;
    HWND lbl_status = nullptr;
    HWND edit_details = nullptr;
    HWND progress = nullptr;
    HWND lbl_progress = nullptr;
    HWND chk_autocheck = nullptr;
    HWND btn_install = nullptr;
    HWND btn_notnow = nullptr;
    HWND btn_stopcheck = nullptr;
    HWND btn_launch = nullptr;
    HWND btn_recheck = nullptr;

    std::atomic<bool> busy{false};
    std::atomic<bool> cancel{false};
    std::thread worker;

    std::mutex mu;
    bool has_latest = false;
    LatestManifest latest;
    UpdatePlan plan;
    InstalledState inst;
    UpdaterPrefs prefs;
    std::string last_err;
    std::string prog_text;
    int prog_pct = 0;
    bool apply_succeeded = false;
};

void set_ctrl_text(HWND h, const std::string& utf8) {
    if (!h) return;
    const std::wstring w = utf8_to_wide(utf8);
    SetWindowTextW(h, w.c_str());
}

void refresh_interactive_ui(GuiState* st) {
    std::lock_guard<std::mutex> lk(st->mu);
    const bool busy = st->busy.load();
    std::string header = "Installed: Core v" + st->inst.core_version +
                         " | Map Data v" + std::to_string(st->inst.map_data_version);
    if (st->has_latest) {
        header += "    |    Latest: Core v" + st->latest.version;
        if (st->latest.has_map_data) {
            header += " | Map Data v" + std::to_string(st->latest.map_data.version);
        }
    }
    set_ctrl_text(st->lbl_status, header);

    std::string details;
    if (!st->last_err.empty()) {
        details = "Could not complete update check:\r\n" + st->last_err;
    } else if (!st->has_latest) {
        details = "Checking GitHub Releases for signed update manifest...";
    } else if (st->plan.available) {
        details = "Do you want to download and install this update from GitHub?\r\n\r\n"
                  "Update: " + st->plan.label + " (" + st->plan.size_label + ")\r\n";
        if (!st->plan.summary.empty()) {
            details += "Changes: " + st->plan.summary + "\r\n";
        }
        details += "\r\nDownload URL(s):\r\n";
        if (st->plan.need_core) details += "  " + st->plan.core_asset.url + "\r\n";
        if (st->plan.need_map_data) details += "  " + st->plan.map_asset.url + "\r\n";
    } else {
        details = "Bot Warfare Reborn is up to date.\r\n\r\n"
                  "Core: v" + st->inst.core_version + "\r\n"
                  "Map Data Pack: v" + std::to_string(st->inst.map_data_version);
    }
    set_ctrl_text(st->edit_details, details);

    SendMessageW(st->chk_autocheck, BM_SETCHECK, st->prefs.auto_check ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(st->btn_install, !busy && st->plan.available);
    EnableWindow(st->btn_recheck, !busy);
    EnableWindow(st->btn_stopcheck, !busy);
    EnableWindow(st->chk_autocheck, !busy);
    const bool can_launch = !busy && !st->prefs.last_game_dir.empty() &&
                            fs::is_regular_file(st->opt.root / "bin" / bwded::kPlutoniumGameExe);
    EnableWindow(st->btn_launch, can_launch);
    set_ctrl_text(st->btn_notnow, busy ? "Cancel" : "Not Now");
}

void start_check_thread(GuiState* st) {
    if (st->worker.joinable()) st->worker.join();
    st->busy.store(true);
    st->cancel.store(false);
    {
        std::lock_guard<std::mutex> lk(st->mu);
        st->last_err.clear();
        st->has_latest = false;
        st->plan = UpdatePlan{};
        st->inst = detect_installed_state(st->opt.root, st->opt.state_dir);
        st->prefs = read_updater_prefs(st->opt.state_dir);
    }
    refresh_interactive_ui(st);
    set_ctrl_text(st->lbl_progress, "Checking GitHub Releases...");

    st->worker = std::thread([st]() {
        LatestManifest lat;
        std::string err;
        const bool ok = fetch_verified_latest(&lat, &err, &st->cancel);
        {
            std::lock_guard<std::mutex> lk(st->mu);
            if (ok) {
                st->has_latest = true;
                st->latest = lat;
                st->plan = plan_update(st->inst, lat, st->prefs, /*ignore_skip=*/true, /*ignore_loop_guard=*/true);
                const std::string now_iso = format_utc_iso8601();
                st->prefs.last_checked_utc = now_iso;
                write_updater_prefs(st->opt.state_dir, st->prefs);
                write_update_status(st->opt.state_dir, st->inst, &lat, st->plan, now_iso);
            } else {
                st->last_err = err;
            }
        }
        st->busy.store(false);
        PostMessageW(st->hwnd, WM_UPDATER_CHECK_DONE, ok ? 1 : 0, 0);
    });
}

void start_apply_thread(GuiState* st, bool use_cached_latest) {
    if (st->worker.joinable()) st->worker.join();
    st->busy.store(true);
    st->cancel.store(false);
    if (!st->opt.apply) refresh_interactive_ui(st);

    st->worker = std::thread([st, use_cached_latest]() {
        LatestManifest cached;
        bool has_cached = false;
        if (use_cached_latest) {
            std::lock_guard<std::mutex> lk(st->mu);
            if (st->has_latest) {
                cached = st->latest;
                has_cached = true;
            }
        }
        ApplyCallbacks cb;
        cb.cancel = &st->cancel;
        cb.on_progress = [st](const std::string& msg, int pct) {
            {
                std::lock_guard<std::mutex> lk(st->mu);
                st->prog_text = msg;
                st->prog_pct = pct;
            }
            PostMessageW(st->hwnd, WM_UPDATER_PROGRESS, static_cast<WPARAM>(pct), 0);
        };
        cb.on_still_running_retry = [st](const std::vector<std::string>& procs) -> bool {
            std::string list;
            for (size_t i = 0; i < procs.size(); ++i) {
                if (i) list += ", ";
                list += procs[i];
            }
            const std::wstring msg = utf8_to_wide(
                "Please close MW3 / Bot Server before updating:\n\n" + list +
                "\n\nClick Retry once closed, or Cancel to abort.");
            const int r = MessageBoxW(st->hwnd, msg.c_str(), L"Bot Warfare Reborn Updater",
                                      MB_RETRYCANCEL | MB_ICONWARNING);
            return r == IDRETRY;
        };

        std::string err;
        const bool ok = execute_apply_pipeline(st->opt, has_cached ? &cached : nullptr, cb, &err);
        {
            std::lock_guard<std::mutex> lk(st->mu);
            st->apply_succeeded = ok;
            st->last_err = ok ? "" : err;
            st->inst = detect_installed_state(st->opt.root, st->opt.state_dir);
            st->prefs = read_updater_prefs(st->opt.state_dir);
            if (ok) {
                st->plan = UpdatePlan{};
            }
        }
        st->busy.store(false);
        PostMessageW(st->hwnd, WM_UPDATER_APPLY_DONE, ok ? 1 : 0, 0);
    });
}

LRESULT CALLBACK updater_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<GuiState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_UPDATER_CHECK_DONE: {
            refresh_interactive_ui(st);
            set_ctrl_text(st->lbl_progress, wp ? "Ready." : "Check failed.");
            return 0;
        }
        case WM_UPDATER_PROGRESS: {
            std::string txt;
            int pct = 0;
            {
                std::lock_guard<std::mutex> lk(st->mu);
                txt = st->prog_text;
                pct = st->prog_pct;
            }
            set_ctrl_text(st->lbl_progress, txt);
            SendMessageW(st->progress, PBM_SETPOS, static_cast<WPARAM>(std::clamp(pct, 0, 100)), 0);
            return 0;
        }
        case WM_UPDATER_APPLY_DONE: {
            const bool ok = (wp != 0);
            if (st->opt.apply) {
                if (ok) {
                    if (!st->opt.relaunch_game_dir.empty()) {
                        RelaunchSpec spec;
                        std::string rerr;
                        if (build_relaunch_spec(st->opt.root, st->opt.relaunch_game_dir, st->opt.fs_game, &spec, &rerr)) {
                            launch_mw3_lan(spec, &rerr);
                        }
                    } else {
                        MessageBoxW(hwnd, L"Bot Warfare Reborn has been updated successfully!",
                                    L"Bot Warfare Reborn Updater", MB_OK | MB_ICONINFORMATION);
                    }
                    DestroyWindow(hwnd);
                } else {
                    std::string err;
                    {
                        std::lock_guard<std::mutex> lk(st->mu);
                        err = st->last_err;
                    }
                    if (err != "cancelled") {
                        const std::wstring werr = utf8_to_wide("Update failed:\n\n" + err);
                        MessageBoxW(hwnd, werr.c_str(), L"Bot Warfare Reborn Updater", MB_OK | MB_ICONERROR);
                    }
                    DestroyWindow(hwnd);
                }
            } else {
                refresh_interactive_ui(st);
                if (ok) {
                    set_ctrl_text(st->lbl_progress, "Update installed successfully!");
                    SendMessageW(st->progress, PBM_SETPOS, 100, 0);
                } else {
                    std::string err;
                    {
                        std::lock_guard<std::mutex> lk(st->mu);
                        err = st->last_err;
                    }
                    set_ctrl_text(st->lbl_progress, "Update failed: " + err);
                }
            }
            return 0;
        }
        case WM_COMMAND: {
            const int id = LOWORD(wp);
            if (id == IDC_BTN_INSTALL) {
                if (!st->busy.load()) {
                    // When launched interactively (e.g. Start Menu or CoD Weapon Lab) out of
                    // <Plutonium>\plugins\bwded\bwr-updater.exe, hand off to a %TEMP% copy before
                    // applying a Mod Core update so the running executable never locks itself.
                    bool need_core = false;
                    {
                        std::lock_guard<std::mutex> lk(st->mu);
                        need_core = st->plan.need_core;
                    }
                    if (need_core && needs_self_copy_for_apply(get_self_exe_path(), st->opt.root, st->opt.self_copied)) {
                        CliOptions handoff = st->opt;
                        handoff.apply = true;
                        if (self_copy_and_reexec(handoff)) {
                            DestroyWindow(hwnd);
                            return 0;
                        }
                        MessageBoxW(hwnd,
                                    L"Could not copy updater to temp folder to safely replace bwr-updater.exe.",
                                    L"Bot Warfare Reborn Updater", MB_OK | MB_ICONERROR);
                        return 0;
                    }
                    start_apply_thread(st, /*use_cached_latest=*/true);
                }
            } else if (id == IDC_BTN_NOTNOW) {
                if (st->busy.load()) {
                    st->cancel.store(true);
                    set_ctrl_text(st->lbl_progress, "Cancelling...");
                } else {
                    DestroyWindow(hwnd);
                }
            } else if (id == IDC_BTN_RECHECK) {
                if (!st->busy.load()) start_check_thread(st);
            } else if (id == IDC_AUTOCHECK) {
                const bool checked = (SendMessageW(st->chk_autocheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
                {
                    std::lock_guard<std::mutex> lk(st->mu);
                    st->prefs.auto_check = checked;
                    write_updater_prefs(st->opt.state_dir, st->prefs);
                    if (!checked) clear_update_status_available(st->opt.state_dir);
                }
            } else if (id == IDC_BTN_STOPCHECK) {
                {
                    std::lock_guard<std::mutex> lk(st->mu);
                    st->prefs.auto_check = false;
                    write_updater_prefs(st->opt.state_dir, st->prefs);
                    clear_update_status_available(st->opt.state_dir);
                }
                refresh_interactive_ui(st);
                set_ctrl_text(st->lbl_progress, "Automatic update checks disabled.");
            } else if (id == IDC_BTN_LAUNCH) {
                std::string gdir;
                {
                    std::lock_guard<std::mutex> lk(st->mu);
                    gdir = st->prefs.last_game_dir;
                }
                RelaunchSpec spec;
                std::string rerr;
                if (build_relaunch_spec(st->opt.root, gdir, "", &spec, &rerr) && launch_mw3_lan(spec, &rerr)) {
                    DestroyWindow(hwnd);
                } else {
                    const std::wstring werr = utf8_to_wide("Could not launch MW3 (LAN):\n\n" + rerr);
                    MessageBoxW(hwnd, werr.c_str(), L"Bot Warfare Reborn Updater", MB_OK | MB_ICONERROR);
                }
            }
            return 0;
        }
        case WM_CLOSE: {
            if (st->busy.load()) {
                st->cancel.store(true);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY: {
            st->cancel.store(true);
            if (st->worker.joinable()) st->worker.join();
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int run_gui(HINSTANCE hInst, const CliOptions& opt) {
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);

    auto st = std::make_unique<GuiState>();
    st->opt = opt;
    st->inst = detect_installed_state(opt.root, opt.state_dir);
    st->prefs = read_updater_prefs(opt.state_dir);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = updater_wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"BWRUpdaterWndClass";
    RegisterClassExW(&wc);

    const int win_w = opt.apply ? 520 : 600;
    const int win_h = opt.apply ? 190 : 410;
    RECT wa = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int x = wa.left + ((wa.right - wa.left) - win_w) / 2;
    const int y = wa.top + ((wa.bottom - wa.top) - win_h) / 2;

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"Bot Warfare Reborn Updater",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        x, y, win_w, win_h, nullptr, nullptr, hInst, st.get());
    if (!hwnd) return 1;
    st->hwnd = hwnd;

    st->font_body = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    st->font_title = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    auto make_ctrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD style,
                         int cx, int cy, int cw, int ch, int id, HFONT font = nullptr) {
        HWND h = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                 cx, cy, cw, ch, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)),
                                 hInst, nullptr);
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : st->font_body), TRUE);
        return h;
    };

    if (opt.apply) {
        make_ctrl(L"STATIC", L"Updating Bot Warfare Reborn...", 0, 18, 16, 470, 24, IDC_TITLE, st->font_title);
        st->lbl_progress = make_ctrl(L"STATIC", L"Waiting for MW3 and Bot Server to close...", 0, 18, 48, 470, 22, IDC_PROGRESS_LBL);
        st->progress = make_ctrl(PROGRESS_CLASSW, L"", PBS_SMOOTH, 18, 76, 470, 22, IDC_PROGRESS);
        SendMessageW(st->progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        st->btn_notnow = make_ctrl(L"BUTTON", L"Cancel", BS_PUSHBUTTON, 398, 112, 90, 28, IDC_BTN_NOTNOW);
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        start_apply_thread(st.get(), /*use_cached_latest=*/false);
    } else {
        make_ctrl(L"STATIC", L"Bot Warfare Reborn Updater", 0, 18, 14, 550, 24, IDC_TITLE, st->font_title);
        st->lbl_status = make_ctrl(L"STATIC", L"Checking installed versions...", 0, 18, 44, 550, 20, IDC_STATUS);
        st->edit_details = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            18, 70, 548, 170, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(IDC_DETAILS)), hInst, nullptr);
        SendMessageW(st->edit_details, WM_SETFONT, reinterpret_cast<WPARAM>(st->font_body), TRUE);

        st->lbl_progress = make_ctrl(L"STATIC", L"Checking GitHub Releases...", 0, 18, 248, 548, 20, IDC_PROGRESS_LBL);
        st->progress = make_ctrl(PROGRESS_CLASSW, L"", PBS_SMOOTH, 18, 270, 548, 18, IDC_PROGRESS);
        SendMessageW(st->progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

        st->chk_autocheck = make_ctrl(
            L"BUTTON", L"Automatically check for updates from GitHub Releases",
            BS_AUTOCHECKBOX, 18, 298, 360, 22, IDC_AUTOCHECK);
        st->btn_recheck = make_ctrl(L"BUTTON", L"Check Again", BS_PUSHBUTTON, 466, 295, 100, 26, IDC_BTN_RECHECK);

        st->btn_install = make_ctrl(L"BUTTON", L"Download && Install", BS_DEFPUSHBUTTON, 18, 334, 145, 30, IDC_BTN_INSTALL);
        st->btn_notnow = make_ctrl(L"BUTTON", L"Not Now", BS_PUSHBUTTON, 171, 334, 88, 30, IDC_BTN_NOTNOW);
        st->btn_stopcheck = make_ctrl(L"BUTTON", L"Stop Checking for Updates", BS_PUSHBUTTON, 267, 334, 168, 30, IDC_BTN_STOPCHECK);
        st->btn_launch = make_ctrl(L"BUTTON", L"Launch MW3 (LAN)", BS_PUSHBUTTON, 443, 334, 123, 30, IDC_BTN_LAUNCH);

        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        start_check_thread(st.get());
    }

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    if (st->font_body) DeleteObject(st->font_body);
    if (st->font_title) DeleteObject(st->font_title);
    return (opt.apply && !st->apply_succeeded) ? 1 : 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    const CliOptions opt = parse_cli();

    if (opt.disable_auto_check) return run_disable_auto_check(opt);
    if (!opt.skip_version.empty()) return run_skip_version(opt);
    if (opt.check_only) return run_check_only(opt);

    if (opt.apply && needs_self_copy_for_apply(get_self_exe_path(), opt.root, opt.self_copied)) {
        // Copy self to %TEMP%\bwr-updater-run.exe so Core-Setup.exe / Core-Portable.zip can overwrite
        // plugins\bwded\bwr-updater.exe cleanly without a file lock.
        if (self_copy_and_reexec(opt)) {
            return 0;
        }
    }

    return run_gui(hInst, opt);
}
