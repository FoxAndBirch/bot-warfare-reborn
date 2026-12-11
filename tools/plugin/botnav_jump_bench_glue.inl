// botnav_jump_bench_glue.inl -- Impromptu Jump-Arc Stage 0b POD SEH capsule trace wrapper
// & gated live 0x50cf40 benchclock microbenchmark.
//
// Included inside botnav_plugin.cpp's anonymous namespace AFTER botnav_brain_glue.inl.
// Zero heap allocations, zero GSC edits, zero adapter wrappers, and zero work when
// bots_jump_bench == 0 (default OFF).
//
// DB3-verified ABI (iw5mp.exe 0x50cf40 -> 0x57d8a0 -> 0x541050 / 0x544e80, body-and-traces.md):
//   void (__cdecl*)(void* raw44, const float* start3, const float* end3,
//                   const float* bounds24, int pass_ent, int content_mask)
//   bounds24 = { mid_x, mid_y, mid_z, half_x, half_y, half_z }
//   standing player capsule (r=15, H=70): { 0, 0, 35, 15, 15, 35 }
//   mask = 0x02810011 (CONTENTS_SOLID | CONTENTS_GLASS | CONTENTS_PLAYERCLIP | CONTENTS_BODY)

namespace jumpg {

using CapsuleTraceFn = void(__cdecl*)(void*, const float*, const float*, const float*, int, int);
const auto kCapsuleTrace = reinterpret_cast<CapsuleTraceFn>(0x0050CF40);

constexpr int kPlayerCapsuleMask = 0x02810011;
constexpr int kNoEntity = 0x7ff;
constexpr float kStandBounds24[6] = {0.0f, 0.0f, 35.0f, 15.0f, 15.0f, 35.0f};
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

// Exact 4-chord g_eff=680 u/s^2, t_apex-pinned standing sprint jump arc (285 u/s, v_z0=249.8 u/s,
// knots at t = {0.0, 0.184, 0.368, 0.552, 0.736} s; §2-3).
constexpr float kChordDx[5] = {0.0f, 52.44f, 104.88f, 157.32f, 209.76f};
constexpr float kChordDz[5] = {0.0f, 34.45f, 45.64f, 34.45f, 0.0f};

// Fixed-size zero-alloc percentile histograms:
//   trace_hist: 0.1 us bins [0.0 .. 204.6 us], bin 2047 = overflow (>= 204.7 us)
//   batch_hist: 1.0 us bins [0 .. 2046 us],    bin 2047 = overflow (>= 2047 us)
constexpr std::size_t kHistBins = 2048u;

struct CapsuleTraceOut {
    bool ok = false;
    float fraction = 0.0f;
    std::uint32_t sflags = 0u;
    std::uint32_t contents = 0u;
    std::int32_t hit_type = 0;
    std::uint16_t hit_id = 0u;
    bool allsolid = false;
    bool startsolid = false;
    bool walkable = false;
};

long g_seh_faults = 0;
std::string g_map;
int g_cfg_frame_ms = -1;
int g_bench_batch = 0;
int g_rr_cursor = 0;
bool g_summary_logged = false;

std::uint64_t g_frames = 0u;
std::uint64_t g_traces = 0u;
std::uint64_t g_clear = 0u;
std::uint64_t g_hit = 0u;
std::uint64_t g_startsolid = 0u;
std::uint64_t g_glass_hit = 0u;
std::uint64_t g_body_hit = 0u;
double g_us_sum = 0.0;
double g_us_worst = 0.0;
double g_batch_us_sum = 0.0;
double g_batch_us_worst = 0.0;
std::uint32_t g_trace_hist[kHistBins] = {};
std::uint32_t g_batch_hist[kHistBins] = {};

// live impromptu-jump 0x50cf40 trace telemetry (separate from bots_jump_bench)
std::uint64_t g_live_traces = 0u;
std::uint64_t g_live_startsolid = 0u;
double g_live_us_sum = 0.0;
double g_live_us_worst = 0.0;
std::uint32_t g_live_hist[kHistBins] = {};

void record_live_trace_us(double us) {
    ++g_live_traces;
    g_live_us_sum += us;
    if (us > g_live_us_worst) g_live_us_worst = us;
    const long long b = static_cast<long long>(us * 10.0 + 0.5);
    const std::size_t bi = (b <= 0) ? 0u
        : ((static_cast<std::size_t>(b) >= kHistBins) ? (kHistBins - 1u) : static_cast<std::size_t>(b));
    ++g_live_hist[bi];
}

// Plain-C POD-only SEH wrapper around 0x50cf40 (no C++ destructors inside __try; zero heap allocs).
bool seh_player_capsule_trace(unsigned char raw[64], const float from[3], const float to[3],
                              const float bounds24[6], int pass_ent, int mask) {
    __try {
        kCapsuleTrace(raw, from, to, bounds24, pass_ent, mask);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
}

CapsuleTraceOut trace_standing_capsule(const float from[3], const float to[3], int pass_ent,
                                       int mask = kPlayerCapsuleMask) {
    CapsuleTraceOut out{};
    if (!std::isfinite(from[0]) || !std::isfinite(from[1]) || !std::isfinite(from[2]) ||
        !std::isfinite(to[0]) || !std::isfinite(to[1]) || !std::isfinite(to[2])) {
        return out;
    }
    alignas(16) unsigned char raw[64] = {};
    if (!seh_player_capsule_trace(raw, from, to, kStandBounds24, pass_ent, mask)) {
        return out;
    }
    out.ok = true;
    std::memcpy(&out.fraction, raw + 0x00, 4);
    std::memcpy(&out.sflags, raw + 0x10, 4);
    std::memcpy(&out.contents, raw + 0x14, 4);
    std::memcpy(&out.hit_type, raw + 0x1c, 4);
    std::memcpy(&out.hit_id, raw + 0x20, 2);
    out.allsolid = (raw[0x28] != 0u);
    out.startsolid = (raw[0x29] != 0u);
    out.walkable = (raw[0x2a] != 0u);
    return out;
}

double hist_quantile(const std::uint32_t* hist, std::uint64_t total, double q, double bin_w) {
    if (total == 0u) return 0.0;
    const std::uint64_t target = static_cast<std::uint64_t>(std::ceil(q * static_cast<double>(total)));
    const std::uint64_t need = (target < 1u) ? 1u : target;
    std::uint64_t acc = 0u;
    for (std::size_t i = 0u; i < kHistBins; ++i) {
        acc += hist[i];
        if (acc >= need) {
            return static_cast<double>(i) * bin_w;
        }
    }
    return static_cast<double>(kHistBins - 1u) * bin_w;
}

void log_report(const char* tag, const char* why) {
    if (g_traces == 0u && g_seh_faults == 0) return;
    const double mean_us = (g_traces > 0u) ? (g_us_sum / static_cast<double>(g_traces)) : 0.0;
    const double p50 = hist_quantile(g_trace_hist, g_traces, 0.50, 0.1);
    const double p90 = hist_quantile(g_trace_hist, g_traces, 0.90, 0.1);
    const double p95 = hist_quantile(g_trace_hist, g_traces, 0.95, 0.1);
    const double p99 = hist_quantile(g_trace_hist, g_traces, 0.99, 0.1);
    const double bp50 = hist_quantile(g_batch_hist, g_frames, 0.50, 1.0);
    const double bp95 = hist_quantile(g_batch_hist, g_frames, 0.95, 1.0);
    const double bp99 = hist_quantile(g_batch_hist, g_frames, 0.99, 1.0);
    out_fmt("jump_bench %s why %s map %s batch %d frames %llu traces %llu seh %ld "
            "us_mean %.2f p50 %.1f p90 %.1f p95 %.1f p99 %.1f worst %.1f "
            "batch_p50 %.1f batch_p95 %.1f batch_p99 %.1f batch_max %.1f "
            "clear %llu hit %llu solid %llu glass %llu body %llu",
            tag ? tag : "summary",
            why ? why : "-",
            g_map.empty() ? "-" : g_map.c_str(),
            g_bench_batch,
            static_cast<unsigned long long>(g_frames),
            static_cast<unsigned long long>(g_traces),
            g_seh_faults,
            mean_us, p50, p90, p95, p99, g_us_worst,
            bp50, bp95, bp99, g_batch_us_worst,
            static_cast<unsigned long long>(g_clear),
            static_cast<unsigned long long>(g_hit),
            static_cast<unsigned long long>(g_startsolid),
            static_cast<unsigned long long>(g_glass_hit),
            static_cast<unsigned long long>(g_body_hit));
}

void reset_stats(const char* why, bool log_first) {
    if (log_first && !g_summary_logged && (g_traces > 0u || g_seh_faults > 0)) {
        g_summary_logged = true;
        log_report("summary", why);
    }
    g_cfg_frame_ms = -1;
    g_bench_batch = 0;
    g_rr_cursor = 0;
    g_frames = 0u;
    g_traces = 0u;
    g_clear = 0u;
    g_hit = 0u;
    g_startsolid = 0u;
    g_glass_hit = 0u;
    g_body_hit = 0u;
    g_us_sum = 0.0;
    g_us_worst = 0.0;
    g_batch_us_sum = 0.0;
    g_batch_us_worst = 0.0;
    std::memset(g_trace_hist, 0, sizeof(g_trace_hist));
    std::memset(g_batch_hist, 0, sizeof(g_batch_hist));
    g_summary_logged = false;
}

int poll_bench_batch(int now_ms) {
    if (now_ms == g_cfg_frame_ms) return g_bench_batch;
    g_cfg_frame_ms = now_ms;
    const int raw = bodyg::read_dvar_int("bots_jump_bench", 0);
    if (raw <= 0) {
        g_bench_batch = 0;
    } else if (raw == 1) {
        g_bench_batch = 12;  // plan hard cap: 3 bots x 4-chord arcs = 12 capsule traces/frame
    } else {
        g_bench_batch = (raw > 24) ? 24 : raw;
    }
    return g_bench_batch;
}

}  // namespace jumpg

void trace_jump_bench_on_map_init(const std::string& map) {
    jumpg::reset_stats("map-init", true);
    jumpg::g_map = map;
}

void trace_jump_bench_on_game_shutdown(int free_scripts) {
    jumpg::reset_stats(free_scripts ? "game-shutdown-free" : "round-restart", true);
}

void trace_jump_bench_on_shutdown() {
    jumpg::reset_stats("plugin-shutdown", true);
}

void trace_jump_bench_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags) {
    using namespace jumpg;
    if (!g_ready) return;
    const int want = poll_bench_batch(now_ms);
    if (want <= 0) return;

    const bool prematch_done = (sync_flags & botnav::eyes::kSyncPrematchDone) != 0u;
    const bool game_ended = (sync_flags & botnav::eyes::kSyncGameEnded) != 0u;
    if (!prematch_done || game_ended) return;

    const double qpf = (g_qpf.QuadPart > 0) ? static_cast<double>(g_qpf.QuadPart) : 1.0;
    const double ticks_to_us = 1000000.0 / qpf;

    int done_this_frame = 0;
    LARGE_INTEGER bt0{};
    QueryPerformanceCounter(&bt0);

    for (int scanned = 0; scanned < botnav::eyes::kMaxEnts && done_this_frame < want; ++scanned) {
        const int ent = (g_rr_cursor + scanned) % botnav::eyes::kMaxEnts;
        const auto& sn = eyesg::g_eyes.snap(ent);
        if (!sn.active || !sn.alive || eyesg::g_remote_or_linked[ent]) continue;

        float hx = 1.0f;
        float hy = 0.0f;
        const float vh2 = sn.velocity.x * sn.velocity.x + sn.velocity.y * sn.velocity.y;
        if (vh2 > 1600.0f) {
            const float inv = 1.0f / std::sqrt(vh2);
            hx = sn.velocity.x * inv;
            hy = sn.velocity.y * inv;
        } else {
            const float rad = sn.viewangles.y * kDegToRad;
            hx = std::cos(rad);
            hy = std::sin(rad);
        }

        const float ox = sn.origin.x;
        const float oy = sn.origin.y;
        const float oz = sn.origin.z;

        for (int c = 0; c < 4 && done_this_frame < want; ++c) {
            const float p0[3] = {ox + hx * kChordDx[c], oy + hy * kChordDx[c], oz + kChordDz[c]};
            const float p1[3] = {ox + hx * kChordDx[c + 1], oy + hy * kChordDx[c + 1], oz + kChordDz[c + 1]};

            LARGE_INTEGER t0{}, t1{};
            QueryPerformanceCounter(&t0);
            const CapsuleTraceOut tr = trace_standing_capsule(p0, p1, ent, kPlayerCapsuleMask);
            QueryPerformanceCounter(&t1);

            const double us = static_cast<double>(t1.QuadPart - t0.QuadPart) * ticks_to_us;
            ++g_traces;
            ++done_this_frame;
            g_us_sum += us;
            if (us > g_us_worst) g_us_worst = us;

            const long long b = static_cast<long long>(us * 10.0 + 0.5);
            const std::size_t bi = (b <= 0) ? 0u
                : ((static_cast<std::size_t>(b) >= kHistBins) ? (kHistBins - 1u) : static_cast<std::size_t>(b));
            ++g_trace_hist[bi];

            if (tr.ok) {
                if (tr.startsolid || tr.allsolid) ++g_startsolid;
                if (tr.fraction < 1.0f) {
                    ++g_hit;
                    if (((tr.sflags >> 20u) & 0x1fu) == 9u) ++g_glass_hit;
                    if ((tr.contents & 0x02000000u) != 0u) ++g_body_hit;
                } else {
                    ++g_clear;
                }
            }
        }
    }

    if (done_this_frame > 0) {
        LARGE_INTEGER bt1{};
        QueryPerformanceCounter(&bt1);
        const double bus = static_cast<double>(bt1.QuadPart - bt0.QuadPart) * ticks_to_us;
        ++g_frames;
        g_rr_cursor = (g_rr_cursor + 3) % botnav::eyes::kMaxEnts;
        g_batch_us_sum += bus;
        if (bus > g_batch_us_worst) g_batch_us_worst = bus;
        const long long bb = static_cast<long long>(bus + 0.5);
        const std::size_t bbi = (bb <= 0) ? 0u
            : ((static_cast<std::size_t>(bb) >= kHistBins) ? (kHistBins - 1u) : static_cast<std::size_t>(bb));
        ++g_batch_hist[bbi];

        if ((g_frames % 200u) == 0u) {
            log_report("heartbeat", "periodic");
        }
    }
}

// ------------------------------------------------  Live Impromptu Jump POD SEH Trace Helpers
bool trace_jump_capsule_clear(const float a[3], const float b[3], int pass_ent) {
    using namespace jumpg;
    if (!g_ready) return false;
    const double qpf = (g_qpf.QuadPart > 0) ? static_cast<double>(g_qpf.QuadPart) : 1.0;
    const double ticks_to_us = 1000000.0 / qpf;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const CapsuleTraceOut tr = trace_standing_capsule(a, b, pass_ent, kPlayerCapsuleMask);
    QueryPerformanceCounter(&t1);
    record_live_trace_us(static_cast<double>(t1.QuadPart - t0.QuadPart) * ticks_to_us);
    if (tr.ok && (tr.startsolid || tr.allsolid)) {
        ++g_live_startsolid;
    }
    return tr.ok && !tr.startsolid && !tr.allsolid && tr.fraction >= 0.999f;
}

bool trace_jump_probe_floor_z(const float pt[3], float max_drop_u, int pass_ent, float* out_floor_z) {
    using namespace jumpg;
    if (!g_ready || !out_floor_z || !(max_drop_u > 0.0f)) return false;
    const float to[3] = {pt[0], pt[1], pt[2] - max_drop_u};
    const double qpf = (g_qpf.QuadPart > 0) ? static_cast<double>(g_qpf.QuadPart) : 1.0;
    const double ticks_to_us = 1000000.0 / qpf;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const CapsuleTraceOut tr = trace_standing_capsule(pt, to, pass_ent, kPlayerCapsuleMask);
    QueryPerformanceCounter(&t1);
    record_live_trace_us(static_cast<double>(t1.QuadPart - t0.QuadPart) * ticks_to_us);
    if (!tr.ok) return false;
    if (tr.startsolid || tr.allsolid) {
        *out_floor_z = pt[2];
        return true;
    }
    if (tr.fraction < 1.0f) {
        *out_floor_z = pt[2] - max_drop_u * tr.fraction;
        return true;
    }
    return false;
}

// Confirms a real > 18 u waist-rail blocker between takeoff and drop edge so open ledges walk off penalty-free.
bool trace_jump_probe_rail_blocker(const float takeoff[3], const float land[3], int pass_ent, float* out_blocker_h) {
    using namespace jumpg;
    if (out_blocker_h) *out_blocker_h = 0.0f;
    if (!g_ready) return false;
    const float dx = land[0] - takeoff[0];
    const float dy = land[1] - takeoff[1];
    const float d2 = std::sqrt(dx * dx + dy * dy);
    if (!(d2 > 8.0f)) return false;
    const float probe_len = (d2 < 56.0f) ? d2 : 56.0f;
    const float inv = 1.0f / d2;
    const float from[3] = {takeoff[0], takeoff[1], takeoff[2] + 19.0f};
    const float to[3] = {takeoff[0] + dx * inv * probe_len, takeoff[1] + dy * inv * probe_len, takeoff[2] + 19.0f};
    const double qpf = (g_qpf.QuadPart > 0) ? static_cast<double>(g_qpf.QuadPart) : 1.0;
    const double ticks_to_us = 1000000.0 / qpf;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const CapsuleTraceOut tr = trace_standing_capsule(from, to, pass_ent, kPlayerCapsuleMask);
    QueryPerformanceCounter(&t1);
    record_live_trace_us(static_cast<double>(t1.QuadPart - t0.QuadPart) * ticks_to_us);
    if (tr.ok && (tr.startsolid || tr.allsolid || tr.fraction < 0.99f)) {
        if (out_blocker_h) *out_blocker_h = 32.0f;
        return true;
    }
    return false;
}

double trace_jump_live_p99_us() {
    using namespace jumpg;
    return hist_quantile(g_live_hist, g_live_traces, 0.99, 0.1);
}

std::uint64_t trace_jump_live_count() {
    return jumpg::g_live_traces;
}

std::uint64_t trace_jump_live_startsolid() {
    return jumpg::g_live_startsolid;
}

long trace_jump_seh_faults() {
    return jumpg::g_seh_faults;
}

void trace_jump_live_reset() {
    using namespace jumpg;
    g_live_traces = 0u;
    g_live_startsolid = 0u;
    g_live_us_sum = 0.0;
    g_live_us_worst = 0.0;
    std::memset(g_live_hist, 0, sizeof(g_live_hist));
}
