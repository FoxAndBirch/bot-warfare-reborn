#pragma once
// Would the bots' own spotting be stopped between two points? This is the decision behind spot_line_hit()
// (botnav_brain_glue.inl), which live cover, hold cover and low cover query.
//
// Spotting (EyesEngine::eval_ray in botnav_eyes.hpp) is stopped by smoke, by the map's hedge and blind list (.bvo1,
// while bots_veg_gate is on) or by the engine's traces. Until now, the cover checks only asked the engine. Now
// they ask the list too. They still leave out smoke: it moves and goes away, and a cover spot has to outlast it.
//
// Every line goes from the one who looks (a) to what they look at (b). That matters for a hedge: whoever stands in it
// can see out, but nobody can see in. A blind blocks both ways. See-through foliage in the list never hides anything.
//
// "Not known" comes first: if a lies in something solid, the line says nothing, not even where a blind crosses it.
// "Hidden" must never come from a bad start point.
//
// Engine-free. The glue makes the traces and passes them in as functions, so each is only run if it's needed. The
// list costs no trace, so it's asked before the full test, which costs at least two more.
#include "hal/game_traits.hpp"

#include <cmath>
#include <cstdint>

namespace botspot {

// Verified IW5 visual-solid & see-through content bits:
//   0x1      CONTENTS_SOLID
//   0x1000   CONTENTS_OPAQUE / sight brush
//   0x800000 static model
//   0x10     CONTENTS_GLASS
//   0x30000  chain-link / open mesh (kSkipContents)
//   0x2      CONTENTS_FOLIAGE
constexpr std::uint32_t kVisualSolidBits = 0x801001u;
constexpr std::uint32_t kContentsGlass   = 0x10u;
constexpr std::uint32_t kContentsMesh    = 0x30000u;
constexpr std::uint32_t kContentsFoliage = 0x2u;

constexpr float kGlassStepU    = 4.0f;
constexpr int   kMaxGlassSkips = 4;
constexpr float kOtherStepU    = 1.0f;
constexpr int   kMaxOtherSkips = 8;

struct Point3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

constexpr bool is_glass_surface_name(const char* s) noexcept {
    return s != nullptr && s[0] == 'g' && s[1] == 'l' && s[2] == 'a' && s[3] == 's' && s[4] == 's' && s[5] == '\0';
}

struct TraceHit {
    bool fault = false;
    bool start_solid = false;          // IW5 trace_t: raw[0x28] != 0 || raw[0x29] != 0
    float fraction = 1.0f;
    std::uint32_t contents = 0u;
    bool is_glass = false;             // STRICTLY surface == "glass" (surf_type == 9); NEVER contents & 0x10!
};

// What the first bullet trace says
enum class First : std::uint8_t {
    kFault,         // it failed
    kInSolid,       // it starts in something solid
    kPlainSolid,    // it hits something solid that spotting never skips (no mesh, foliage or glass)
    kOther          // nothing, or something that spotting may see through: needs the full test
};

// What spotting's engine part (cb_engine_ray) says. Degraded counts as open.
enum class Full : std::uint8_t { kFault, kBlocked, kOpen };

enum class Seen : std::uint8_t { kOpen, kBlocked, kInSolid, kFault };

// Which lines the .bvo1 hedge/blind list counts for: each kind of line has its own setting
// (bots_cover_list_hide and bots_cover_list_look). Both are on by default so cover checks match
// spotting, and both only apply while bots_veg_gate is on.
//   looking: does a blind stop the bot's own view of its post or target?
//   hiding:  does a blind hide the bot? Note that vegetation/blind OBBs do not stop bullets, so
//            turning hiding off forces hiding spots to be blocked by engine geometry traces instead.
struct ListRule {
    bool hiding = true;
    bool looking = true;
};

constexpr bool list_counts(bool hiding_line, const ListRule& rule) noexcept {
#if defined(SPOT_MUTANT_KINDS_SWAPPED)
    return hiding_line ? rule.looking : rule.hiding;
#elif defined(SPOT_MUTANT_ONE_SETTING_FOR_BOTH)
    (void)hiding_line;
    return rule.hiding || rule.looking;
#else
    return hiding_line ? rule.hiding : rule.looking;
#endif
}

// list_blocks(): does the hedge and blind list block the line (RayQuality::Blocked)? full_test(): the engine part.
template <class ListBlocks, class FullTest>
Seen spot_line(First first, bool use_list, ListBlocks&& list_blocks, FullTest&& full_test) {
#ifdef SPOT_MUTANT_LIST_BEFORE_NOT_KNOWN
    if (use_list && list_blocks()) return Seen::kBlocked;
#endif
    if (first == First::kFault) return Seen::kFault;
    if (first == First::kInSolid) return Seen::kInSolid;
    if (first == First::kPlainSolid) return Seen::kBlocked;
#if defined(SPOT_MUTANT_NO_LIST)
    (void)use_list;
    (void)list_blocks;
#elif defined(SPOT_MUTANT_LIST_WHEN_OFF)
    (void)use_list;
    if (list_blocks()) return Seen::kBlocked;
#else
    if (use_list && list_blocks()) return Seen::kBlocked;
#endif
    switch (full_test()) {
        case Full::kOpen: return Seen::kOpen;
        case Full::kBlocked: return Seen::kBlocked;
        case Full::kFault: break;
    }
#ifdef SPOT_MUTANT_A_FAULT_HIDES
    return Seen::kBlocked;
#else
    return Seen::kFault;
#endif
}

// Classify a single bullet trace hit for cover checks.
// When visual_truth is true (bots_tact_lowcover=1), bare clipshot (contents lacking kVisualSolidBits) never
// short-circuits to kPlainSolid so it can be re-checked with sight() and stepped past.
constexpr First classify_first(const TraceHit& h, bool visual_truth) noexcept {
    if (h.fault) return First::kFault;
    if (h.start_solid) return First::kInSolid;
    if (h.fraction < 1.0f) {
        if constexpr (botnav::hal::GameTraits::kHasLiveGlass) {
            const bool seen_through =
                h.is_glass || (h.contents & (kContentsMesh | kContentsFoliage)) != 0u;
            if (!seen_through) {
#ifdef SPOT_MUTANT_CLIPSHOT_IS_SOLID
                (void)visual_truth;
                return First::kPlainSolid;
#else
                if (!visual_truth || (h.contents & (kVisualSolidBits | kContentsGlass)) != 0u) return First::kPlainSolid;
#endif
            }
        } else {
            const bool seen_through = (h.contents & kContentsFoliage) != 0u;
            if (!seen_through) {
#ifdef SPOT_MUTANT_CLIPSHOT_IS_SOLID
                (void)visual_truth;
                return First::kPlainSolid;
#else
                if (!visual_truth || (h.contents & kVisualSolidBits) != 0u) return First::kPlainSolid;
#endif
            }
        }
    }
    return First::kOther;
}

// Visual-truth cover ray for LineKind::kHide (enemy eye a -> bot crouched body b).
// Fast-paths real visual-solid hits (0x801001) in 1 trace; re-checks bare 0x2000 clipshot with sight(); steps 4.0 u
// through glass (up to 4 skips) and 1.0 u through mesh/foliage/transparent clip (up to 8 skips), failing OPEN on
// post-step start_solid or skip exhaustion so car windows/fences/invisible clips never impersonate solid cover.
template <class BulletFn, class SightFn, class ListFn>
Seen hide_line_visual(const Point3f& a, const Point3f& b, bool use_list, BulletFn&& trace_bullet,
                      SightFn&& trace_sight, ListFn&& list_blocks) {
    TraceHit h = trace_bullet(a, b);
    const First first = classify_first(h, true);
    if (first == First::kFault) return Seen::kFault;
    if (first == First::kInSolid) return Seen::kInSolid;
    if (first == First::kPlainSolid) return Seen::kBlocked;
    if (use_list && list_blocks()) return Seen::kBlocked;

    const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
    const double dy = static_cast<double>(b.y) - static_cast<double>(a.y);
    const double dz = static_cast<double>(b.z) - static_cast<double>(a.z);
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);

    bool sight_confirmed_open = false;
    double done = 0.0;
    int glass_skips = 0;
    int other_skips = 0;
    Point3f from = a;

    while (h.fraction < 1.0f) {
        const bool is_glass = botnav::hal::GameTraits::kHasLiveGlass ? h.is_glass : false;
        const bool is_mesh_or_foliage = botnav::hal::GameTraits::kHasLiveGlass
            ? ((h.contents & (kContentsMesh | kContentsFoliage)) != 0u)
            : ((h.contents & kContentsFoliage) != 0u);

        if (!is_glass && !is_mesh_or_foliage) {
            // Bare clipshot / weapon-clip hit lacking kVisualSolidBits: re-check with sight(0x801803).
#ifndef SPOT_MUTANT_CLIPSHOT_SKIPS_SIGHT_CHECK
            if (!sight_confirmed_open) {
                const Full sr = trace_sight(from, b);
                if (sr == Full::kFault) return Seen::kFault;
                if (sr == Full::kBlocked) return Seen::kBlocked;
                sight_confirmed_open = true;
            }
#endif
        }

        if (is_glass) {
#ifdef SPOT_MUTANT_GLASS_STEP_STOPS_BEFORE_WALL
            (void)glass_skips;
            return Seen::kOpen;
#else
            if (++glass_skips > kMaxGlassSkips) {
#ifdef SPOT_MUTANT_GLASS_FAILS_CLOSED_EXHAUSTED
                return Seen::kBlocked;
#else
                return Seen::kOpen;  // fail open on glass exhaustion
#endif
            }
#endif
        } else {
            if (++other_skips > kMaxOtherSkips) return Seen::kOpen;
        }

        if (!(len > 1.0)) return Seen::kOpen;
        const double hit_dist = done + (len - done) * static_cast<double>(h.fraction);
        const double step_u = is_glass ? static_cast<double>(kGlassStepU) : static_cast<double>(kOtherStepU);
        done = hit_dist + step_u;
        if (done >= len) break;

        const double u = done / len;
        from = Point3f{
            static_cast<float>(static_cast<double>(a.x) + dx * u),
            static_cast<float>(static_cast<double>(a.y) + dy * u),
            static_cast<float>(static_cast<double>(a.z) + dz * u),
        };
        h = trace_bullet(from, b);
        if (h.fault) return Seen::kFault;
        if (h.start_solid) {
#ifdef SPOT_MUTANT_GLASS_FAILS_CLOSED_STARTSOLID
            if (is_glass) return Seen::kBlocked;
#endif
            return Seen::kOpen;  // fail open on post-step start_solid (thick/angled car glass)
        }
        if (classify_first(h, true) == First::kPlainSolid) return Seen::kBlocked;
    }

    if (!sight_confirmed_open) {
        const Full sr = trace_sight(a, b);
        if (sr == Full::kFault) return Seen::kFault;
        if (sr == Full::kBlocked) return Seen::kBlocked;
    }
    return Seen::kOpen;
}

// ---------------------------------------------------------------------------
// Sight/Eyes bullet_skip core (steps through thin bullet-transparent barriers that glass/foliage/roller-doors share):
// Steps past true "glass" surfaces (NEVER contents & 0x10, which solid metal
// security roller doors also carry!) using normal-aware step 2.0 / max(cos_a, 0.25)
// clamped to [2.0, 8.0] u so oblique/double-pane open glass passes while solid
// static models right behind intact glass (e.g. Skidrow WHOLESALE metal) stay blocked.
// ---------------------------------------------------------------------------
struct SightBulletHit {
    float fraction = 1.0f;
    float normal[3] = {0.0f, 0.0f, 0.0f};
    std::uint32_t contents = 0u;
    bool all_solid = false;
    bool start_solid = false;
    bool is_glass_surface = false;  // STRICTLY surface == "glass" (NEVER contents & 0x10!)
    bool fault = false;
};

inline double sight_glass_step_u(double ux, double uy, double uz, const float normal[3]) noexcept {
    const double n0 = static_cast<double>(normal[0]);
    const double n1 = static_cast<double>(normal[1]);
    const double n2 = static_cast<double>(normal[2]);
    const double nlen = std::sqrt(n0 * n0 + n1 * n1 + n2 * n2);
    if (!(nlen > 0.5)) return 2.0;
    const double cos_a = std::fabs(ux * n0 + uy * n1 + uz * n2) / nlen;
    const double denom = (cos_a > 0.25) ? cos_a : 0.25;
    const double adv = 2.0 / denom;
    return (adv < 2.0) ? 2.0 : ((adv > 8.0) ? 8.0 : adv);
}

constexpr bool sight_bullet_clear(const SightBulletHit& t) noexcept {
#ifdef SPOT_MUTANT_SIGHT_GLASS_EARLY_CLEAR
    return !t.fault && (!(t.fraction < 1.0f) || t.is_glass_surface);
#else
    return !t.fault && !(t.fraction < 1.0f) && !t.all_solid && !t.start_solid;
#endif
}

template <class TraceFn>
SightBulletHit bullet_skip_sight_from(const SightBulletHit& first,
                                      const Point3f& a, const Point3f& b,
                                      std::uint32_t skip_contents_mask,
                                      int max_skips,
                                      TraceFn&& trace_fn,
                                      std::uint32_t* out_skipped_contents = nullptr) {
    if (out_skipped_contents) *out_skipped_contents = 0u;
    SightBulletHit t = first;
    if (t.fault) return t;
    const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
    const double dy = static_cast<double>(b.y) - static_cast<double>(a.y);
    const double dz = static_cast<double>(b.z) - static_cast<double>(a.z);
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(len > 1.0)) return t;
    const double ux = dx / len, uy = dy / len, uz = dz / len;

    double done = 0.0;
    bool prev_was_glass = false;
    std::uint32_t prev_glass_cf = 0u;
    for (int k = 0; k < max_skips && !t.fault && !t.all_solid && t.fraction < 1.0f; ++k) {
        if (t.start_solid && !prev_was_glass) break;
#ifdef SPOT_MUTANT_SIGHT_USES_CONTENTS_GLASS
        const bool glass = botnav::hal::GameTraits::kHasLiveGlass
            ? (t.is_glass_surface || ((t.contents & kContentsGlass) != 0u)) : false;
#elif defined(SPOT_MUTANT_SIGHT_GLASS_EARLY_CLEAR)
        const bool glass = false;
#else
        const bool glass = botnav::hal::GameTraits::kHasLiveGlass ? t.is_glass_surface : false;
#endif
        const bool skip_cf = botnav::hal::GameTraits::kHasLiveGlass
            ? ((skip_contents_mask != 0u) && ((t.contents & skip_contents_mask) != 0u))
            : (((skip_contents_mask & ~kContentsMesh) != 0u) && ((t.contents & (skip_contents_mask & ~kContentsMesh)) != 0u));
        if (!glass && !skip_cf) break;
        if (skip_cf && out_skipped_contents) *out_skipped_contents |= t.contents;

        const double hit = done + (len - done) * static_cast<double>(t.fraction);
#ifdef SPOT_MUTANT_SIGHT_GLASS_FIXED_1U_STEP
        (void)ux; (void)uy; (void)uz;
        const double adv = 1.0;
#else
        const double adv = glass ? sight_glass_step_u(ux, uy, uz, t.normal) : 1.0;
#endif
        prev_was_glass = glass;
        prev_glass_cf = glass ? t.contents : 0u;
        done = hit + adv;
        if (done >= len) {
            t.fraction = 1.0f;
            t.all_solid = false;
            t.start_solid = false;
            t.is_glass_surface = false;
            t.contents = 0u;
            return t;
        }
        const double u = done / len;
        const Point3f from{
            static_cast<float>(static_cast<double>(a.x) + dx * u),
            static_cast<float>(static_cast<double>(a.y) + dy * u),
            static_cast<float>(static_cast<double>(a.z) + dz * u),
        };
        t = trace_fn(from, b);
    }
#ifndef SPOT_MUTANT_SIGHT_NO_STARTSOLID_GLASS_CLEAR
    // IW5 0x50CFB0 1-hop start_solid-inside-glass rule (verified 85/85 across Highrise/Terminal/Skidrow/Arkaden):
    // When adv lands inside a thick/oblique open glass brush, 0x50CFB0 already traces to b against all other
    // geometry and returns fraction==1, all_solid==0, start_solid==1, contents==prev_glass_cf (0x10 set, 0x1 clear).
    if constexpr (botnav::hal::GameTraits::kHasLiveGlass) {
        if (!t.fault && !(t.fraction < 1.0f) && !t.all_solid && t.start_solid &&
            prev_was_glass && (t.contents & kContentsGlass) != 0u &&
            (t.contents & 1u) == 0u && t.contents == prev_glass_cf) {
            t.start_solid = false;
        }
    } else {
        (void)prev_glass_cf;
    }
#else
    (void)prev_glass_cf;
#endif
    if (!t.fault && t.fraction < 1.0f) {
        t.fraction = static_cast<float>((done + (len - done) * static_cast<double>(t.fraction)) / len);
    }
    return t;
}

}  // namespace botspot
