// botnav_record_glue.inl -- opens and closes a recording of the brain's and belief's inputs
// . What is recorded, and how it is replayed: botnav_input_record.hpp, input_replay.py.
//
// Included inside botnav_plugin.cpp's anonymous namespace AFTER botnav_belief_glue.inl and botnav_brain_glue.inl,
// whose g_belief and g_brain are botrec::RecBelief and botrec::RecBrain. Once the spacing gap is wired, its table is
// a botrec::RecGap (botnav_input_record_gap.hpp): define BOTNAV_RECORD_GAP as its name before including this.
// The recorder changes no choice: it only writes down what is already passed in and what comes out.
//
// Dvars, read only here, at each map start:
//   bots_input_record      (0|1|2, default 0). 1: the brain, the belief and the spacing gap. 2: also the mover and
//                          the body, once BOTNAV_RECORD_MOVER and BOTNAV_RECORD_BODY name them (a botrec::RecMover
//                          and a botrec::RecBody, botnav_input_record_body.hpp). 2 makes the file much bigger.
//   bots_input_record_dir  (no default: without a folder, nothing is recorded). The folder must exist.
// One file a map start: <dir>\<map>-<pid>-<number>.bnir. It ends when the game frees its scripts, at the next map start
// or when the plugin shuts down. A round restart goes on in the same file. Lab only: it writes 1 MB blocks on the
// game's thread, and the file can reach 256 MB.

namespace recg {

std::unique_ptr<botrec::FileSink> g_sink;
std::unique_ptr<botrec::Recorder> g_rec;  // after g_sink, so it is destroyed first
std::string g_path;
unsigned g_number = 0u;

void close_recording(const char* why) {
    if (!g_rec) return;
#ifdef BOTNAV_RECORD_GAP
    BOTNAV_RECORD_GAP.finish();
#endif
#ifdef BOTNAV_RECORD_LEGS
    BOTNAV_RECORD_LEGS.finish();
#endif
    g_rec->close(why);
#ifdef BOTNAV_RECORD_GAP
    BOTNAV_RECORD_GAP.attach(nullptr);
#endif
#ifdef BOTNAV_RECORD_LEGS
    BOTNAV_RECORD_LEGS.attach(nullptr);
#endif
#if defined(BOTNAV_RECORD_MOVER) && defined(BOTNAV_RECORD_BODY)
    BOTNAV_RECORD_MOVER.attach(nullptr);
    BOTNAV_RECORD_BODY.attach(nullptr);
#endif
    braing::g_brain.attach(nullptr);
    beliefg::g_belief.attach(nullptr);
    out_fmt("input_record summary why %s on 1 records %llu bytes %llu full %d failed %d dropped %llu file [%s]", why,
            static_cast<unsigned long long>(g_rec->records()), static_cast<unsigned long long>(g_rec->bytes()),
            g_rec->full() ? 1 : 0, g_rec->failed() ? 1 : 0, static_cast<unsigned long long>(g_rec->dropped()),
            g_path.c_str());
    g_rec.reset();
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

void open_recording(const std::string& map) {
    const char* want = Dvar_GetString("bots_input_record", "0");
    const bool all = want && std::strcmp(want, "2") == 0;
    if (!all && (!want || std::strcmp(want, "1") != 0)) {
        out_fmt("input_record open map %s on 0", map.c_str());
        return;
    }
    const char* d = Dvar_GetString("bots_input_record_dir", "");
    std::string dir = d ? d : "";
    for (char& c : dir) {
        if (c == '/') c = '\\';
    }
    while (!dir.empty() && dir.back() == '\\') dir.pop_back();
    if (dir.empty() || !plain_map(map) || !btzg::g_btz.loaded() || btzg::g_btz_sha256.size() != 64u) {
        out_fmt("input_record open map %s on 1 REFUSED: folder [%s] plain map %d map file %d", map.c_str(), dir.c_str(),
                plain_map(map) ? 1 : 0, btzg::g_btz.loaded() ? 1 : 0);
        return;
    }
    g_path = dir + "\\" + map + "-" + std::to_string(static_cast<unsigned>(GetCurrentProcessId())) + "-" +
             std::to_string(++g_number) + ".bnir";
    std::FILE* f = std::fopen(g_path.c_str(), "wbx");  // never over a file that exists
    if (!f) {
        out_fmt("input_record open map %s on 1 FAILED to create [%s]", map.c_str(), g_path.c_str());
        return;
    }
    g_sink = std::make_unique<botrec::FileSink>(f);
    g_rec = std::make_unique<botrec::Recorder>(*g_sink);
    braing::g_brain.attach(g_rec.get());
    beliefg::g_belief.attach(g_rec.get());
    const bool fresh = braing::g_brain.fresh();
    g_rec->put(botrec::Type::Begin, botrec::Begin{map, btzg::g_btz_sha256, "-", fresh ? 1 : 0});
    braing::g_brain.write_state();
    beliefg::g_belief.write_state();
#ifdef BOTNAV_RECORD_GAP
    BOTNAV_RECORD_GAP.attach(g_rec.get());
    BOTNAV_RECORD_GAP.write_state();
#endif
#ifdef BOTNAV_RECORD_LEGS  // fight legs' table (botnav_input_record_legs.hpp), at levels 1 and 2
    BOTNAV_RECORD_LEGS.attach(g_rec.get());
    BOTNAV_RECORD_LEGS.write_state();
#endif
#if defined(BOTNAV_RECORD_MOVER) && defined(BOTNAV_RECORD_BODY)
    const int level = all ? 2 : 1;
    if (all) {
        BOTNAV_RECORD_MOVER.attach(g_rec.get());
        BOTNAV_RECORD_BODY.attach(g_rec.get());
        BOTNAV_RECORD_BODY.write_state();
    }
#else
    const int level = 1;  // this build can't record the mover and the body
#endif
    out_fmt("input_record open map %s on 1 level %d fresh_brain %d file [%s]", map.c_str(), level, fresh ? 1 : 0,
            g_path.c_str());
}

}  // namespace recg

// After trace_btz_on_map_init (it needs the map file's hash) and before trace_belief_on_map_init.
void trace_record_on_map_init(const std::string& map) {
    recg::close_recording("new-map");
    recg::open_recording(map);
}

// After the brain's and the belief's own shutdown, so their last calls are still in the file.
void trace_record_on_game_shutdown(int free_scripts) {
    if (free_scripts != 0) recg::close_recording("game-shutdown");
}

void trace_record_on_shutdown() { recg::close_recording("plugin-shutdown"); }
