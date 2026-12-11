// botnav_stuck_log_glue.inl -- opens and closes the stuck log (botnav_stuck_log.hpp). What each field
// means: format specification
//
// Included inside botnav_plugin.cpp's anonymous namespace BEFORE botnav_body_glue.inl, whose body step fills it. The
// body, brain and script-objective code only pass values to g_log. Nothing reads them back.
//
// Dvars, read only here, at each map start:
//   bots_stuck_log      (0|1, default 0)
//   bots_stuck_log_dir  (no default: without a folder, nothing is written). The folder must exist.
// One file a map start: <dir>\<map>-<pid>-<number>.stuck.txt. It ends when the game frees its scripts, at the next map
// start or when the plugin shuts down. A round restart goes on in the same file. Lab only: it writes 32 KB blocks on
// the game's thread, and the file stops at 64 MB.

namespace stuckg {

botstuck::Log g_log;
std::unique_ptr<botstuck::FileSink> g_sink;  // open as long as g_log is on
std::string g_path;
unsigned g_number = 0u;
long long g_us = 0;
long long g_us_worst = 0;
std::uint64_t g_steps = 0u;

// Adds the time of one call of the log. Only used while it is on.
void add_time(long long us) {
    g_us += us;
    if (us > g_us_worst) g_us_worst = us;
}

#ifndef BOTNAV_PLUGIN_API_INCLUDED
// The same for a whole scope. Not in trace_body_dispatch(), whose __try blocks allow no destructors.
class Timer {
public:
    Timer() : start_(micros()) {}
    ~Timer() { add_time(micros() - start_); }
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;

private:
    long long start_;
};
#endif

void close_log(const char* why) {
    if (!g_log.on()) return;
    g_log.close(why, level_time());
    out_fmt("stuck_log summary why %s on 1 samples %llu lines %llu dropped %llu full %d us %lld worst_us %lld steps %llu "
            "file [%s]",
            why, static_cast<unsigned long long>(g_log.asked(botstuck::Type::kSample)),
            static_cast<unsigned long long>(g_log.lines()), static_cast<unsigned long long>(g_log.dropped()),
            g_log.full() ? 1 : 0, g_us, g_us_worst, static_cast<unsigned long long>(g_steps), g_path.c_str());
    g_sink.reset();
}

// A plain map name only: it becomes part of a file name.
bool plain_map(const std::string& map) {
    if (map.empty() || map.size() > 64u) return false;
    for (const char c : map) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

void open_log(const std::string& map) {
    const char* want = Dvar_GetString("bots_stuck_log", "0");
    if (!want || std::strcmp(want, "1") != 0) {
        out_fmt("stuck_log open map %s on 0", map.c_str());
        return;
    }
    const char* d = Dvar_GetString("bots_stuck_log_dir", "");
    std::string dir = d ? d : "";
    for (char& c : dir) {
        if (c == '/') c = '\\';
    }
    while (!dir.empty() && dir.back() == '\\') dir.pop_back();
    if (dir.empty() || !plain_map(map)) {
        out_fmt("stuck_log open map %s on 1 REFUSED: folder [%s] plain map %d", map.c_str(), dir.c_str(),
                plain_map(map) ? 1 : 0);
        return;
    }
    g_path = dir + "\\" + map + "-" + std::to_string(static_cast<unsigned>(GetCurrentProcessId())) + "-" +
             std::to_string(++g_number) + ".stuck.txt";
    std::FILE* f = std::fopen(g_path.c_str(), "wbx");  // never over a file that exists
    if (!f) {
        out_fmt("stuck_log open map %s on 1 FAILED to create [%s]", map.c_str(), g_path.c_str());
        return;
    }
    g_us = 0;
    g_us_worst = 0;
    g_steps = 0u;
    g_sink = std::make_unique<botstuck::FileSink>(f);
    const char* gt = Dvar_GetString("g_gametype", "-");
    g_log.open(*g_sink, map.c_str(), gt ? gt : "-", "-", level_time());
    out_fmt("stuck_log open map %s on 1 file [%s]", map.c_str(), g_path.c_str());
}

}  // namespace stuckg

// Before trace_body_on_map_init.
void trace_stuck_on_map_init(const std::string& map) {
    stuckg::close_log("new-map");
    stuckg::open_log(map);
}

// After the body's own shutdown.
void trace_stuck_on_game_shutdown(int free_scripts) {
    if (free_scripts != 0) stuckg::close_log("game-shutdown");
}

void trace_stuck_on_shutdown() { stuckg::close_log("plugin-shutdown"); }
