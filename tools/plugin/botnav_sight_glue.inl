// Included by botnav_plugin.cpp inside its anonymous namespace, after botnav_poly_glue.inl. Not compiled alone.
//
// botnav_sees(a, b [, ignore]): would a PLAYER see b from a? Dome's open
// chain-link mesh is world collision with contents 0x32680: clipshot (0x2000) and no sight bit. So bullettrace stops
// on it, and bots were blind through fences a player sees through. The bots' rule (_bot_eyes.gsc bot_eyes_ray) is
// sighttracepassed AND (bullettrace reaches b OR stops on glass). This makes the SAME two engine calls those two GSC
// builtins make, read from their handlers in iw5mp.exe, with ONE change: clipshot leaves the bullet half's mask.
//   sight   0x50D080( int* result, start, end, ignore, ignore2, mask ): sighttracepassed's (handler 0x51BF50), mask
//           0x801803 (characters off), passed = result 0. World sight + entities; sight brushes (0x1000) block.
//   bullet  0x50CFB0( trace* out, start, end, ignore, mask, 0 ): bullettrace's (handler 0x51BC90), mask 0x806831; here
// 0x804831. A point trace with the static-model flag set, so props still block (NOTES).
//   surface 0x5C4750( type ): the name bullettrace reports, type = (surfaceFlags >> 20) & 0x1f; "glass" passes.
// The trace result: fraction at +0, surfaceFlags +0x10, contents +0x14, hit type +0x1c, hit id +0x20 (as
// iw5_trace_adapter.hpp decodes the same core's result). ignore: an entity number, 0x7ff (none) when not given.
// botnav_sees_detail( a, b [, ignore] ) is the proof probe's: both verdicts and the hit's fields, and the call's us.
// Both take three more optional arguments, sight_mask, bullet_mask and skip_contents (defaults 0x801803, 0x806831 and
// 0x30000): v1b. The masks are today's; a first bullet hit whose contents carry skip_contents (the mesh
// signature: Dome's 0x32680, Rust's 0x326c0) is passed by re-tracing from 1 u beyond it, up to 8 times. Weapon clip
// (0x2080, clipmissile + clipshot, on every map and often wrapping drawn objects) keeps blocking. v1 was
// bullet_mask 0x804831 with skip 0. The OLD answer of the detail builtin always uses today's masks and no skip.

namespace sightg {

#ifndef BOTNAV_PLUGIN_API_INCLUDED
const auto kSightTrace = reinterpret_cast<void(__cdecl*)(int*, const float*, const float*, int, int, int)>(0x0050D080);
const auto kBulletTrace = reinterpret_cast<void(__cdecl*)(void*, const float*, const float*, int, int, int)>(0x0050CFB0);
const auto kSurfaceName = reinterpret_cast<const char*(__cdecl*)(int)>(0x005C4750);
constexpr int kNoEntity = botnav::common::kEntityNumNone;
constexpr int kSightMask = 0x801803;                       // sighttracepassed, characters off
constexpr int kBulletMask = 0x806831;                      // bullettrace, characters off: today's bullet half
constexpr int kContentsFoliage = 0x2;                      // CONTENTS_FOLIAGE (iw5mp.exe 0x544890 / 0x5E0C30)
constexpr int kContentsGlass = 0x10;                       // CONTENTS_GLASS (iw5mp.exe glass surface/brush)
constexpr std::uint32_t kVisualSolidBits = 0x801001u;      // CONTENTS_SOLID | CONTENTS_OPAQUE | static-model
constexpr int kSightNoFoliageMask = kSightMask & ~kContentsFoliage; // 0x801801: solid/sky/ai_nosight/smodel, no foliage
constexpr int kFoliageProbeMask = 0x800000 | kContentsFoliage;      // 0x800002: world + static-model foliage only
constexpr int kBulletFoliageMask = kBulletMask | kContentsFoliage; // 0x806833: foliage+static-model bullet half
constexpr int kSeeMask = kBulletMask & ~0x2000;            // 0x804831: v1's bullet half, without clipshot
constexpr int kSkipContents = 0x30000;                     // v1b: the mesh signature a re-trace passes
constexpr int kMaxSkips = 8;
#endif

long s_calls = 0, s_refused = 0, s_seh_faults = 0;
// Engine traces made through the two functions below, also ones that faulted. Print-only: live and hold cover
// take the difference over each of their lines.
std::uint64_t s_engine_traces = 0u;
long long s_us = 0, s_worst = 0;

#ifndef BOTNAV_PLUGIN_API_INCLUDED
struct Bullet {
    float fraction = 1.0f;
    float normal[3] = {0.0f, 0.0f, 0.0f};
    std::uint32_t sflags = 0, contents = 0;
    std::int32_t hit_type = 0;
    std::uint16_t hit_id = 0;
    bool all_solid = false;
    bool start_solid = false;
    const char* surface = "";
};
#endif

// POD-only plain-C SEH wrappers around IW5 engine trace entrypoints (Safety Rule #2).
bool seh_bullet_trace(unsigned char raw[128], const float a[3], const float b[3], int ignore, int mask,
                      const char** out_surface) {
    ++s_engine_traces;
    __try {
        kBulletTrace(raw, a, b, ignore, mask, 0);
        std::uint32_t sflags = 0;
        std::memcpy(&sflags, raw + 0x10, 4);
        const char* name = kSurfaceName(static_cast<int>((sflags >> 20) & 0x1f));
        *out_surface = name ? name : "";
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&s_seh_faults);
        *out_surface = "";
        return false;
    }
}

bool seh_sight_trace(int* out_result, const float a[3], const float b[3], int ignore, int mask) {
    ++s_engine_traces;
    __try {
        int res = 1;
        kSightTrace(&res, a, b, ignore, kNoEntity, mask);
        *out_result = res;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&s_seh_faults);
        *out_result = 1;
        return false;
    }
}

Bullet bullet(const Vec3& a, const Vec3& b, int ignore, int mask) {
    alignas(16) unsigned char raw[128] = {};
    const float fa[3] = {a.x, a.y, a.z};
    const float fb[3] = {b.x, b.y, b.z};
    const char* surface = "";
    Bullet r;
    if (!seh_bullet_trace(raw, fa, fb, ignore, mask, &surface)) {
        r.fraction = 0.0f;  // fail closed on SEH fault
        r.surface = "fault";
        return r;
    }
    std::memcpy(&r.fraction, raw, 4);
    std::memcpy(r.normal, raw + 0x04, 12);
    std::memcpy(&r.sflags, raw + 0x10, 4);
    std::memcpy(&r.contents, raw + 0x14, 4);
    std::memcpy(&r.hit_type, raw + 0x1c, 4);
    std::memcpy(&r.hit_id, raw + 0x20, 2);
    r.all_solid = (raw[0x28] != 0u);
    r.start_solid = (raw[0x29] != 0u);
    r.surface = surface;
    return r;
}

// Strict glass surface check (NEVER contents & kContentsGlass: solid metal security roller doors carry cf=0x8002010!).
bool is_glass_hit(const Bullet& t) {
    return t.surface != nullptr && std::strcmp(t.surface, "glass") == 0;
}

// Bullet half with skips: steps past true "glass" surfaces (normal-aware 2..8 u + 1-hop start_solid-inside-glass)
// and hits whose contents carry `skip` (1 u step), up to kMaxSkips times. Delegates to botspot::bullet_skip_sight_from.
Bullet bullet_skip_from_first(const Bullet& first, const Vec3& a, const Vec3& b, int ignore, int mask, int skip,
                              std::uint32_t* out_skipped_contents) {
    auto to_hit = [](const Bullet& x) -> botspot::SightBulletHit {
        botspot::SightBulletHit h{};
        h.fraction = x.fraction;
        h.normal[0] = x.normal[0];
        h.normal[1] = x.normal[1];
        h.normal[2] = x.normal[2];
        h.contents = x.contents;
        h.all_solid = x.all_solid;
        h.start_solid = x.start_solid;
        h.is_glass_surface = is_glass_hit(x);
        h.fault = (x.surface != nullptr && std::strcmp(x.surface, "fault") == 0);
        return h;
    };
    Bullet last = first;
    const auto trace_fn = [&](const botspot::Point3f& f, const botspot::Point3f& to) -> botspot::SightBulletHit {
        last = bullet(Vec3{f.x, f.y, f.z}, Vec3{to.x, to.y, to.z}, ignore, mask);
        return to_hit(last);
    };
    const botspot::SightBulletHit res = botspot::bullet_skip_sight_from(
        to_hit(first),
        botspot::Point3f{a.x, a.y, a.z},
        botspot::Point3f{b.x, b.y, b.z},
        static_cast<std::uint32_t>(skip),
        kMaxSkips,
        trace_fn,
        out_skipped_contents);
    last.fraction = res.fraction;
    last.contents = res.contents;
    last.all_solid = res.all_solid;
    last.start_solid = res.start_solid;
    if (res.fault) {
        last.surface = "fault";
    } else if (!(res.fraction < 1.0f) && !res.all_solid && !res.start_solid && !res.is_glass_surface) {
        last.surface = "none";
    }
    return last;
}

Bullet bullet_skip(const Vec3& a, const Vec3& b, int ignore, int mask, int skip,
                   std::uint32_t* out_skipped_contents) {
    const Bullet first = bullet(a, b, ignore, mask);
    return bullet_skip_from_first(first, a, b, ignore, mask, skip, out_skipped_contents);
}

bool sight(const Vec3& a, const Vec3& b, int ignore, int mask) {
    const float fa[3] = {a.x, a.y, a.z};
    const float fb[3] = {b.x, b.y, b.z};
    int result = 1;
    if (!seh_sight_trace(&result, fa, fb, ignore, mask)) return false;
    return result == 0;
}

bool sight_checked(const Vec3& a, const Vec3& b, int ignore, int mask, bool* out_fault) {
    const float fa[3] = {a.x, a.y, a.z};
    const float fb[3] = {b.x, b.y, b.z};
    int result = 1;
    if (!seh_sight_trace(&result, fa, fb, ignore, mask)) {
        if (out_fault) *out_fault = true;
        return false;
    }
    if (out_fault) *out_fault = false;
    return result == 0;
}

// Final bullet-half clear test (drops legacy glass early-exit; glass is stepped through in bullet_skip).
bool clear(const Bullet& t) {
    return !(t.fraction < 1.0f) && !t.all_solid && !t.start_solid &&
           !(t.surface != nullptr && std::strcmp(t.surface, "fault") == 0);
}

// the shared head: a, b, the optional ignore (undefined: none) and the two optional masks; false (counted) on a wrong
// shape
bool args(const char* fn, Vec3* a, Vec3* b, int* ignore, int* sight_mask, int* bullet_mask, int* skip) {
    *ignore = kNoEntity;
    *sight_mask = kSightMask;
    *bullet_mask = kBulletMask;
    *skip = kSkipContents;
    const bool ok = arg_vec(fn, 0, a) && arg_vec(fn, 1, b) &&
        (!arg_given(2) || (arg_int(fn, 2, ignore) && *ignore >= 0 && *ignore <= kNoEntity)) &&
        (!arg_given(3) || arg_int(fn, 3, sight_mask)) && (!arg_given(4) || arg_int(fn, 4, bullet_mask)) &&
        (!arg_given(5) || arg_int(fn, 5, skip));
    if (!ok) ++s_refused;
    return ok;
}

}  // namespace sightg

// botnav_sees( a, b [, ignore] ) -> 1 | 0
void PLUTONIUM_CALLBACK fn_sees() {
    if (!g_ready) return;
    using namespace sightg;
    Vec3 a, b;
    int ignore, smask, bmask, skip;
    if (!args("sees", &a, &b, &ignore, &smask, &bmask, &skip)) return;
    const long long t0 = micros();
    const bool seen = sight(a, b, ignore, smask) && clear(bullet_skip(a, b, ignore, bmask, skip));
    const long long us = micros() - t0;
    ++s_calls; s_us += us; if (us > s_worst) s_worst = us;
    frame_cost_add(us);
    Scr_AddInt(seen ? 1 : 0);
}

// botnav_sees_detail( a, b [, ignore] ) -> [ new_seen, old_seen, sight_ok, new_fraction, new_surface, old_fraction,
//     old_surface, old_contents, old_surface_flags, old_hit_type, old_hit_id, us ]: old = today's masks, new = this
//     builtin's; us = the new verdict's two engine calls, timed alone. Floats as Scr_AddFloat, ints as Scr_AddInt.
void PLUTONIUM_CALLBACK fn_sees_detail() {
    if (!g_ready) return;
    using namespace sightg;
    Vec3 a, b;
    int ignore, smask, bmask, skip;
    if (!args("sees_detail", &a, &b, &ignore, &smask, &bmask, &skip)) return;
    const long long t0 = micros();
    const bool sight_new = sight(a, b, ignore, smask);
    const Bullet nb = bullet_skip(a, b, ignore, bmask, skip);
    const long long us = micros() - t0;
    const bool sight_ok = smask == kSightMask ? sight_new : sight(a, b, ignore, kSightMask);   // today's sight half
    const Bullet ob = bullet(a, b, ignore, kBulletMask);
    const bool new_seen = sight_new && clear(nb);
    const bool old_seen = sight_ok && (!(ob.fraction < 1.0f) || is_glass_hit(ob));
    Scr_MakeArray();
    Scr_AddInt(new_seen ? 1 : 0); Scr_AddArray();
    Scr_AddInt(old_seen ? 1 : 0); Scr_AddArray();
    Scr_AddInt(sight_ok ? 1 : 0); Scr_AddArray();
    Scr_AddFloat(nb.fraction); Scr_AddArray();
    Scr_AddString(nb.surface); Scr_AddArray();
    Scr_AddFloat(ob.fraction); Scr_AddArray();
    Scr_AddString(ob.surface); Scr_AddArray();
    Scr_AddInt(static_cast<int>(ob.contents)); Scr_AddArray();
    Scr_AddInt(static_cast<int>(ob.sflags)); Scr_AddArray();
    Scr_AddInt(ob.hit_type); Scr_AddArray();
    Scr_AddInt(static_cast<int>(ob.hit_id)); Scr_AddArray();
    Scr_AddInt(static_cast<int>(us)); Scr_AddArray();
}

// botnav_sees_clock() -> the plugin's microsecond clock, low 31 bits: the proof probe brackets a batch of today's GSC
// pair and a batch of botnav_sees within one frame with it (gettime does not move inside a frame)
void PLUTONIUM_CALLBACK fn_sees_clock() {
    if (!g_ready) return;
    Scr_AddInt(static_cast<int>(micros() & 0x7fffffffLL));
}

// Each level's start prints the last level's counts (as the polygon questions do), so a match's sight cost is read
// from the plugin log: "sight level ended: calls N refused R us U worst W".
void botnav_sight_level_start() {
    using namespace sightg;
    if (s_calls > 0 || s_refused > 0 || s_seh_faults > 0)
        out_fmt("sight level ended: calls %ld refused %ld seh %ld us %lld worst %lld",
                s_calls, s_refused, s_seh_faults, s_us, s_worst);
    s_calls = s_refused = s_seh_faults = 0;
    s_us = s_worst = 0;
}

constexpr int kSightBuiltins = 3;

void botnav_sight_register(plutonium::sdk::interfaces::gsc* gsc) {
    int n = 0;
    gsc->register_function("botnav_sees", fn_sees); ++n;
    gsc->register_function("botnav_sees_detail", fn_sees_detail); ++n;
    gsc->register_function("botnav_sees_clock", fn_sees_clock); ++n;
    if (n != kSightBuiltins)
        log_info("sight: " + std::to_string(n) + " register calls, but kSightBuiltins says " + std::to_string(kSightBuiltins));
}
