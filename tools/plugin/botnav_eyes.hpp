#pragma once
#include "hal/game_traits.hpp"
// botnav_eyes.hpp -- Native Senses & Eyes engine-free core.
// Pure C++20 header (zero Windows or IW5 engine headers) so botnav_eyes_host.exe can
// compile and verify 100% of sensing, smoke/foliage/BVO1-OBB occlusion, notice timing,
// and frozen-3D kill_confirm_delay logic with unit + mutant tests offline.
//
// Lifetimes (matching botnav_s4_store.hpp):
//   - L1 (level/map): loaded BVO1 visual-only OBB occluders, active smoke plumes,
//     frame snapshot metadata, level counters. Reset on map-init / shutdown;
//     transients (smokes/contacts/kill-tails) also reset on ev_round_v1.
//   - T1 (ent 0..17): per-bot contacts, pending sightings, frozen-3D KillTailState,
//     last fire target, and per-player spawn sequence / muzzle-flash timestamp.
//     Reset on map-init, round, connect/disconnect, spawn, death, and eyes_clear_v1.
//
// Canonical interface: BVO1 + botnav_op_v1/v2.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "botnav_skill_sheet.hpp"

namespace botnav::eyes {

constexpr int kMaxEnts = botnav::hal::GameTraits::kMaxClients;
constexpr int kMaxSmokes = 32;
constexpr int kMaxObbs = 1536;
constexpr int kNumCoreBones = 3;

constexpr std::int32_t kDefaultSmokeDurationMs = 11500;
constexpr std::int32_t kSmokeFadeMs = 1500;
constexpr std::int32_t kSmokeBloomMs = 800;            // linear smoke grenade bloom (0 -> 1 over 0.8 s)
constexpr std::int32_t kDustBloomMs = 200;             // brief explosive dust plume bloom (0 -> 1 over 0.2 s)
constexpr std::int32_t kDustMaxDurationMs = 5000;      // <= 5 s duration = dust puff; > 5 s = smoke grenade
constexpr float kSmokeZBelowU = 68.0f;                 // vertical Z-clamp below grenade floor origin (1.7 m downhill undercut fix)
constexpr float kSmokeZAboveU = 220.0f;                // vertical Z-clamp above grenade floor origin
constexpr float kSmokeCoreFrac = 0.78f;
constexpr float kSmokePointBlankDistMax = 120.0f;  // bots_smoke_pb_dist clamp ceiling (0 = OFF)

constexpr float kDegradedNoticeMult = 1.65f;
constexpr float kCloseDegradedDistSq = 220.0f * 220.0f;
constexpr float kPelvisLoopholeMinDistSq = 400.0f * 400.0f;
constexpr std::int32_t kMuzzleFlashWindowMs = 350;
#ifdef EYES_MUTANT_SHORT_LOUD_REVEAL_450
constexpr std::int32_t kLoudRevealWindowMs = 450;
#else
constexpr std::int32_t kLoudRevealWindowMs = 2400;
#endif
constexpr float kFoliageOpaqueSpanU = 180.0f;
constexpr float kNearEyeFoliageOpaqueSpanU = 90.0f;
constexpr float kNearEyeFoliageWindowU = 160.0f;
constexpr float kFoliageAdmittedBreakSpanU = 240.0f;
constexpr float kFoliagePointBlankU = 96.0f;
constexpr std::int32_t kFoliageLoudRevealMs = kLoudRevealWindowMs;
constexpr std::int32_t kPartialUnseenResetMs = 2000;
constexpr std::int32_t kOrientFlickerHoldMs = 900;  // .1b W1.1b-3: hold orient-only gaze across pillar flickers (0 blind fire!)
constexpr std::int32_t kDamageFastTrackMs = 2500;
constexpr std::int32_t kDamageFastTrackWaitMs = 350;
constexpr std::int32_t kFireActiveWindowMs = 250;
constexpr std::int32_t kFacingShotWindowMs = 100;
constexpr float kFacingShotConeDot = 0.9f;
constexpr std::int32_t kTargetCommitHysteresisMs = 300;
constexpr float kScopeOverlayAdsThreshold = 0.85f;

// frame_sync_v1(flags) bits
constexpr std::uint32_t kSyncPrematchDone = 1u << 0;
constexpr std::uint32_t kSyncGameEnded    = 1u << 1;
constexpr std::uint32_t kSyncTeamBased    = 1u << 2;

// eyes_tick_v2(..., flags, ...) bits
constexpr std::uint32_t kTickFlashed     = 1u << 0;
constexpr std::uint32_t kTickThermalOk   = 1u << 1;
constexpr std::uint32_t kTickOutOfAmmo   = 1u << 2;
constexpr std::uint32_t kTickRenotice    = 1u << 3;
constexpr std::uint32_t kTickVegGate     = 1u << 4;
constexpr std::uint32_t kTickKillTail    = 1u << 5;
constexpr std::uint32_t kTickNotice      = 1u << 6;
constexpr std::uint32_t kTickHandover    = 1u << 7;
constexpr std::uint32_t kTickOrientSplit = 1u << 8;

// Per-contact vis_flags returned by eyes_tick_v2
constexpr std::uint32_t kVisVisible        = 1u << 0;
constexpr std::uint32_t kVisNewlyAdmitted  = 1u << 1;
constexpr std::uint32_t kVisReacquired     = 1u << 2;
constexpr std::uint32_t kVisDegraded       = 1u << 3;
constexpr std::uint32_t kVisContactBreak   = 1u << 4;
constexpr std::uint32_t kVisRankFacingShot = 1u << 5;
constexpr std::uint32_t kVisOrientOnly     = 1u << 6;
constexpr std::uint32_t kVisFireReady      = 1u << 7;
constexpr std::uint32_t kVisHeadOnlyPeek   = 1u << 8;  // bots_human_gunplay_v2: vis_bone==kBoneHead && chest blocked
constexpr std::uint32_t kVisLowerBodyClear = 1u << 9;  // bots_human_gunplay_v2: pelvis/lower-torso unobstructed (sternum drop safe)

// eyes_ray_v2(..., flags) bits
constexpr std::uint32_t kRayVegGate   = 1u << 0;
constexpr std::uint32_t kRayThermalOk = 1u << 1;
constexpr std::uint32_t kRaySkipSmoke = 1u << 2;

// Core bone indices
constexpr int kBoneSpineUpper = 0;
constexpr int kBoneHead       = 1;
constexpr int kBoneMainRoot   = 2;

// BVO1 kind_flags low byte
constexpr std::uint8_t kObbOpaqueBlinds      = 0u;
constexpr std::uint8_t kObbDenseHedge        = 1u;
constexpr std::uint8_t kObbSemiOpaqueFoliage = 2u;
constexpr std::uint32_t kObbFlagIsSmodel     = 0x100u;

enum class RayQuality : std::uint8_t {
    Blocked  = 0,
    Degraded = 1,
    Clear    = 2,
};

struct FoliageRayProbe {
    float fraction = 1.0f;
    std::uint32_t contents = 0u;
    bool start_solid = false;
    bool all_solid = false;
    bool fault = false;
    bool clear = true;
};

// Pure 3-stage foliage-aware sight ray resolver (2-trace open-air fast path, world+smodel foliage Degraded).
template <class SightNoFoliageFn, class BulletFoliageFn, class BulletSkipFn, class FoliageProbeFn>
inline RayQuality resolve_foliage_sight_ray(SightNoFoliageFn&& sight_no_foliage_fn,
                                            BulletFoliageFn&& bullet_foliage_fn,
                                            BulletSkipFn&& bullet_skip_no_foliage_fn,
                                            FoliageProbeFn&& foliage_probe_fn,
                                            std::uint32_t foliage_bit = 0x2u) {
    if (!sight_no_foliage_fn()) return RayQuality::Blocked;
    const FoliageRayProbe first = bullet_foliage_fn();
    if (first.fault) return RayQuality::Blocked;
#ifndef EYES_MUTANT_FOLIAGE_SKIPS_FASTPATH
    if (!first.start_solid && !first.all_solid && !(first.fraction < 1.0f)) {
        return RayQuality::Clear;
    }
#endif
#ifdef EYES_MUTANT_FOLIAGE_START_SOLID_BLOCKS
    if (first.start_solid || first.all_solid) return RayQuality::Blocked;
#endif
    const FoliageRayProbe bt = bullet_skip_no_foliage_fn();
    if (bt.fault || !bt.clear) return RayQuality::Blocked;
    bool hit_foliage = (first.contents & foliage_bit) != 0u;
#ifndef EYES_MUTANT_FOLIAGE_DROPS_BEHIND_GLASS
    if (!hit_foliage) {
        const FoliageRayProbe fol = foliage_probe_fn();
        if (fol.fault) return RayQuality::Blocked;
        hit_foliage = (fol.fraction < 1.0f) || fol.start_solid || fol.all_solid;
    }
#else
    (void)foliage_probe_fn;
#endif
    return hit_foliage ? RayQuality::Degraded : RayQuality::Clear;
}

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool is_finite_f(float v) { return std::isfinite(v); }
inline bool is_finite_v3(const Vec3f& v) { return is_finite_f(v.x) && is_finite_f(v.y) && is_finite_f(v.z); }

inline Vec3f v3_add(const Vec3f& a, const Vec3f& b) { return Vec3f{a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3f v3_sub(const Vec3f& a, const Vec3f& b) { return Vec3f{a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3f v3_scale(const Vec3f& a, float s) { return Vec3f{a.x * s, a.y * s, a.z * s}; }
inline float v3_dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float v3_len_sq(const Vec3f& a) { return v3_dot(a, a); }
inline float v3_dist_sq(const Vec3f& a, const Vec3f& b) { return v3_len_sq(v3_sub(a, b)); }

inline Vec3f v3_norm(const Vec3f& a) {
    const float ls = v3_len_sq(a);
    if (!(ls > 1e-12f)) return Vec3f{0.0f, 0.0f, 0.0f};
    const float inv = 1.0f / std::sqrt(ls);
    return Vec3f{a.x * inv, a.y * inv, a.z * inv};
}

// IW5 angles (pitch, yaw, roll in degrees) -> unit forward vector.
// Matches Q3/IW5 AngleVectors: pitch>0 looks down (-Z), yaw CCW from +X.
inline Vec3f angles_to_forward(const Vec3f& ang_deg) {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float sp = std::sin(ang_deg.x * kDegToRad);
    const float cp = std::cos(ang_deg.x * kDegToRad);
    const float sy = std::sin(ang_deg.y * kDegToRad);
    const float cy = std::cos(ang_deg.y * kDegToRad);
    return Vec3f{cp * cy, cp * sy, -sp};
}

// IW5 angles (pitch, yaw, roll=0 in degrees) -> unit camera-up vector perpendicular to forward.
inline Vec3f angles_to_up(const Vec3f& ang_deg) {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float sp = std::sin(ang_deg.x * kDegToRad);
    const float cp = std::cos(ang_deg.x * kDegToRad);
    const float sy = std::sin(ang_deg.y * kDegToRad);
    const float cy = std::cos(ang_deg.y * kDegToRad);
    return Vec3f{sp * cy, sp * sy, cp};
}

inline float cone_dot_fwd(const Vec3f& target, const Vec3f& eye, const Vec3f& fwd) {
    const Vec3f d = v3_sub(target, eye);
    const float ls = v3_len_sq(d);
    if (!(ls > 1e-12f)) return 1.0f;
    const float inv = 1.0f / std::sqrt(ls);
    return (d.x * fwd.x + d.y * fwd.y + d.z * fwd.z) * inv;
}

inline float cone_dot(const Vec3f& target, const Vec3f& eye, const Vec3f& angles_deg) {
    return cone_dot_fwd(target, eye, angles_to_forward(angles_deg));
}

inline float dist_sq_point_segment(const Vec3f& p, const Vec3f& a, const Vec3f& b) {
    const Vec3f ab = v3_sub(b, a);
    const float span = v3_len_sq(ab);
    float t = 0.0f;
    if (span > 1e-12f) {
        t = v3_dot(v3_sub(p, a), ab) / span;
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
    }
    const Vec3f closest = v3_add(a, v3_scale(ab, t));
    return v3_dist_sq(p, closest);
}

inline std::uint32_t fnv1a_32(const void* data, std::size_t n) {
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

// --------------------------------------------------------------- BVO1 Sidecar
#pragma pack(push, 1)
struct Bvo1Header {
    char magic[4];
    std::uint32_t version;
    std::uint32_t flags;
    std::uint32_t obb_count;
    std::uint32_t payload_fnv1a;
    std::uint32_t source_ff_tag;
    char mapname[40];
};

struct VisualObbDisk {
    float center[3];
    float axis0[3];
    float axis1[3];
    float axis2[3];
    float half[3];
    std::uint32_t kind_flags;
};
#pragma pack(pop)

static_assert(sizeof(Bvo1Header) == 64, "Bvo1Header must be 64 bytes");
static_assert(sizeof(VisualObbDisk) == 64, "VisualObbDisk must be 64 bytes");

struct VisualObb {
    Vec3f center{};
    Vec3f axis[3]{};
    Vec3f half{};
    float bound_radius = 0.0f;
    std::uint8_t kind = kObbOpaqueBlinds;
    bool is_smodel = false;
};

// Serialize a valid BVO1 buffer (for offline tools & unit tests).
inline std::vector<std::uint8_t> make_bvo1_bytes(const std::string& mapname,
                                                 const std::vector<VisualObbDisk>& records,
                                                 std::uint32_t source_ff_tag = 0u) {
    Bvo1Header hdr{};
    hdr.magic[0] = 'B'; hdr.magic[1] = 'V'; hdr.magic[2] = 'O'; hdr.magic[3] = '1';
    hdr.version = 1u;
    hdr.flags = 0u;
    hdr.obb_count = static_cast<std::uint32_t>(records.size());
    hdr.payload_fnv1a = records.empty()
                            ? fnv1a_32(nullptr, 0)
                            : fnv1a_32(records.data(), records.size() * sizeof(VisualObbDisk));
    hdr.source_ff_tag = source_ff_tag;
    const std::size_t ncopy = std::min<std::size_t>(mapname.size(), sizeof(hdr.mapname) - 1);
    std::memcpy(hdr.mapname, mapname.data(), ncopy);
    hdr.mapname[ncopy] = '\0';

    std::vector<std::uint8_t> out(sizeof(Bvo1Header) + records.size() * sizeof(VisualObbDisk));
    std::memcpy(out.data(), &hdr, sizeof(hdr));
    if (!records.empty()) {
        std::memcpy(out.data() + sizeof(hdr), records.data(), records.size() * sizeof(VisualObbDisk));
    }
    return out;
}

// --------------------------------------------------------------- Snapshot & Events
struct PlayerSnap {
    bool active = false;
    bool alive = false;
    std::int32_t entnum = -1;
    std::int32_t session_state = 1;  // 0=playing, 1=dead, 2=spectator, 3=intermission
    std::int32_t team = 0;           // 0=none, 1=axis, 2=allies, 3=spectator
    std::int32_t health = 0;
    std::uint32_t pm_flags = 0;      // 0x1=prone, 0x2=crouch
    std::uint32_t weapon_id = 0;
    std::uint32_t weap_flags = 0;
    std::uint32_t perks0 = 0;
    std::uint32_t perks1 = 0;
    bool has_coldblooded = false;    // client+0x4F0 & 0x10 (engine code-perk)
    bool has_blindeye = false;       // client+0x4F0 & 0x20 (engine code-perk)
    bool has_empimmune = false;      // client+0x4F0 & 0x2000 (engine code-perk)
    float ads_frac = 0.0f;
    // v3 Step 2 live weapon optics (0 = unknown/hip -> falls back to TickParams::fov_cos)
    float ads_zoom_fov_deg = 0.0f;         // resolved live ADS full FOV deg (e.g. 55 RDS, 15 sniper, 8 varzoom)
    std::uint8_t ads_overlay_reticle = 0u; // != 0 -> black-mask scope overlay (disables near_dot when ads_frac >= 0.85)
    float ads_lens_half_deg = 0.0f;        // optional black-mask lens half-angle deg (0 -> ads_zoom_fov_deg*0.5 or 7.5)
    bool is_silenced = false;              // Wasteland: silenced shots NEVER break visual concealment
    bool is_human = false;                 // Spec 3 Eyes LOD: human enemies <=1500 u stay Tier A 20 Hz
    float view_height = 60.0f;
    Vec3f origin{};
    Vec3f velocity{};
    Vec3f viewangles{};
    Vec3f eye{};
    // Lazy per-frame core bone cache (j_spineupper, j_head, j_mainroot)
    bool bones_valid = false;
    std::int32_t bones_frame = -1;
    Vec3f bone_pos[kNumCoreBones]{};
};

struct SmokePlume {
    bool active = false;
    Vec3f origin{};
    std::int32_t start_ms = 0;
    float radius = 255.0f;
    std::int32_t duration_ms = kDefaultSmokeDurationMs;
};

// Structurally holds ZERO entnum field: once frozen on target death, a respawned
// entity on that slot can NEVER pull kill_tail_point across the map.
struct KillTailState {
    bool active = false;
    Vec3f point{};
    Vec3f bot_eye_at_arm{};
    float dist_sq = 0.0f;
    std::int32_t start_ms = 0;
    std::int32_t until_ms = 0;
};

struct ContactState {
    bool pending = false;
    bool admitted = false;
    bool orient_admitted = false;
    std::int32_t subject_spawn_seq = 0;
    std::int32_t first_seen_ms = 0;
    std::int32_t trace_time = 0;
    std::int32_t trace_time_ms = 0;
    std::int32_t no_trace_time = 0;
    std::int32_t sight_t = 0;
    std::int32_t bone_idx = kBoneSpineUpper;
    float dist_sq = 0.0f;
    float acq_dot = 0.0f;
    float initial_acq_dot = 1.0f;  // latched once on initial pending sight (never ratcheted up)
    float pre_orient_best_dot = -1.0f;
    bool pre_orient_dot_locked = false;
    Vec3f point{};
    Vec3f last_seen_pos{};
    Vec3f last_seen_vel{};
    bool degraded = false;
    bool was_target = false;
    bool contact_pending = false;
    std::int32_t reacquire_t = 0;
    std::int32_t kept_trace_ms = 0;
    float renotice_scale = 0.0f;
    float wait_mult = 1.0f;
    std::int32_t partial_seen_ms = 0;
    std::int32_t last_vis_tick_ms = 0;
    std::int32_t unseen_since_ms = 0;
};

struct BotEyesState {
    std::int32_t best_ent = -1;
    std::int32_t best_locked_since_ms = -100000;
    std::int32_t last_fire_target = -1;
    std::int32_t last_fire_ms = -100000;
    std::int32_t recent_attacker_ent = -1;
    std::int32_t recent_dmg_ms = -100000;
    bool recent_dmg_offaxis = false;
    float recent_dmg_angle_deg = 0.0f;
    float recent_dmg_dir_yaw = 0.0f;
    bool recent_dmg_ambush_unconsumed = false;
    std::int32_t skill_band = 2;
    bool use_sheet = false;
    std::int32_t kill_lo_ms = 220;
    std::int32_t kill_hi_ms = 320;
    bool killtail_enabled = true;
    std::uint8_t scan_cursor = 0u;
    std::uint32_t lod_tick_seq = 0u;
    KillTailState kill_tail{};
    std::array<ContactState, kMaxEnts> contacts{};

    void clear() {
        best_ent = -1;
        best_locked_since_ms = -100000;
        last_fire_target = -1;
        last_fire_ms = -100000;
        recent_attacker_ent = -1;
        recent_dmg_ms = -100000;
        recent_dmg_offaxis = false;
        recent_dmg_angle_deg = 0.0f;
        recent_dmg_dir_yaw = 0.0f;
        recent_dmg_ambush_unconsumed = false;
        scan_cursor = 0u;
        lod_tick_seq = 0u;
        kill_tail = KillTailState{};
        for (auto& c : contacts) c = ContactState{};
    }
};

struct TickParams {
    int bot_ent = -1;
    float fov_cos = 0.5f;
    float dist_start = 1000.0f;
    float dist_max = 3500.0f;
    std::int32_t init_react_ms = 250;
    std::int32_t remember_ms = 4000;
    std::int32_t skill_band = 2;
    std::uint32_t flags = 0;
    std::int32_t now_ms = 0;
    float near_r = 280.0f;
    float near_dot = 0.42f;
    std::int32_t react_pct = 72;
    std::int32_t near_share = 100;
    float knife_dist_sq = 16384.0f;
    std::int32_t contact_gone_ms = 1000;
    // Skill sheet hook (bots_skill_sheet, off by default).
    bool use_sheet = false;
    std::int32_t kill_lo_ms = 220;
    std::int32_t kill_hi_ms = 320;
    bool held_corner = false;              // FOLLOW-THROUGH.md Sec 5 (false until corner-hold is wired)
    std::int32_t held_corner_pct = 100;
    std::int32_t held_corner_min_ms = 200;
    botskill::Limits speed_limits{};       // built in, OFF by default in
    // dials (0 in -> zero effect).
    std::int32_t wait_spread_pct = 0;
    std::int32_t slow_chance_pct = 0;
    std::int32_t dist_slow_ms_per_1000u = 0;
    std::int32_t dist_slow_cap_ms = 0;
    std::int32_t head_aim_pct = 0;
    std::int32_t lower_aim_pct = 0;
    // honest Ready rule.
    // OFF by default in /1 (ready_rule_on == false -> zero effect).
    bool ready_rule_on = false;
    bool has_ready_focus = false;
    Vec3f ready_focus_pt{};
    std::int32_t ready_react_ms = 0;
    // Difficulty v3.2 yaw-first Ready (24 deg yaw / 42 deg pitch) + Alert half-step + Unfair override
    bool ready_hipfire_steady = false;       // Akimbo / close Shotgun ambush steady on choke
    bool ready_jump_peek_focused = false;    // deliberate mid-air corner jump-peek onto expected focus
    bool ready_raising_or_turning = false;   // turning/raising gun toward fresh honest cue -> Alert half-step
    bool ready_calm_feet = false;            // Unc calm_feet flag (blocks jump-peek Ready)
    bool unfair_override = false;            // Unfair unclamped override (<150 ms bypasses 150 ms glimpse floor)
    std::uint8_t ready_max_level = 2u;       // 0=Surprised only, 1=Alert max, 2=Full Ready allowed (teammate callout cap)
    float peripheral_edge_mult = 1.0f;       // Center-to-edge outer FOV notice mult (1.0 = off / Unfair)
    float head_only_notice_mult = 1.0f;      // Head-only exposure notice mult beyond 600 u (1.0 = off / Unfair)
    float orient_turn_frac = 0.0f;           // 0 = default (0.75 human / 0.25 Unfair); v2.2 orient_turn_frac_v2
    std::int32_t startle_panic_surp_ms = 0;  // v2.2 Rookie/Casual panic Surprised cap (0 = OFF)
    // Living Bots /C (bots_living_rework=0, 0-diff OFF): range-guarded combat target priority
    int nemesis_ent = -1;
    std::uint8_t nemesis_tier = 0u;
    int streaker_ent = -1;
    float eff_fire_range_sq = 0.0f;  // > 0 enables tie-break strictly within held weapon's effective fire range
    // Wasteland Pillars 1-2 (enabled by skill sheet glue; default false preserves legacy unit tests)
    bool long_range_vision_on = false;
    float vision_game_sense = 50.0f;
    // Believable Shooting (bots_human_gunplay_v2, default false = bit-identical legacy).
    bool human_gunplay_v2 = false;
    bool bot_actively_firing = false;
    float v2_busy_inner_rate = 0.55f;
    float v2_busy_edge_rate = 0.20f;
    float v2_ads_idle_edge_tax = 0.48f;
    std::int32_t v2_commit_ms = 650;
    Vec3f cue_pts[4]{};
    int cue_count = 0;
    // Spec 3 Pillar B.2: 3-tier Eyes LOD (0=OFF bit-identical IW5 default, 1=auto >24p, 2=force ON).
    int scale_lod = 0;
    // Close-range 16:9 vertical frustum widening radius (120 u default for infantry/MW3; 260 u for elevated Seat-1 cupolas).
    float vert_near_r = 120.0f;
};

struct ContactOut {
    std::int32_t entnum = -1;
    std::uint32_t vis_flags = 0;
    float dist_sq = 0.0f;
    std::int32_t bone_idx = kBoneSpineUpper;
    Vec3f point{};
    Vec3f last_seen_pos{};
    Vec3f last_seen_vel{};
    std::int32_t trace_time = 0;
    std::int32_t no_trace_time = 0;
    std::int32_t sight_t = 0;
    float acq_dot = 0.0f;
};

struct TickResult {
    bool ok = false;
    std::int32_t best_ent = -1;
    bool kill_tail_active = false;
    Vec3f kill_tail_pt{};
    int count = 0;
    int rays_used = 0;
    std::uint8_t foliage_min_clear_stance = 0u;  // 0=none, 1=crouch, 2=stand (anti-bobbing thick-grass floor)
    std::array<ContactOut, kMaxEnts> contacts{};
};

using RayFn = RayQuality (*)(const Vec3f& a, const Vec3f& b, int ignore_ent, void* user);

struct RayEvalDetail {
    RayQuality quality = RayQuality::Clear;
    float foliage_span_u = 0.0f;
    float near_eye_span_u = 0.0f;
    bool hit_opaque_obb = false;
};

struct FoliageIntervalUnion {
    struct Span {
        float t0;
        float t1;
    };
    static constexpr int kMaxSpans = 128;
    Span spans[kMaxSpans]{};
    int count = 0;
    float overflow_t = 0.0f;  // conservative fallback if >128 disjoint spans

    void add(float a, float b) noexcept {
        if (a < 0.0f) a = 0.0f;
        if (b > 1.0f) b = 1.0f;
        if (b <= a) return;
        int i = 0;
        while (i < count && spans[i].t1 < a) ++i;
        float lo = a;
        float hi = b;
        int j = i;
        while (j < count && spans[j].t0 <= hi) {
            if (spans[j].t0 < lo) lo = spans[j].t0;
            if (spans[j].t1 > hi) hi = spans[j].t1;
            ++j;
        }
        const int merged = j - i;
        if (merged > 0) {
            spans[i] = Span{lo, hi};
            if (merged > 1) {
                const int tail = count - j;
                for (int k = 0; k < tail; ++k) spans[i + 1 + k] = spans[j + k];
                count -= (merged - 1);
            }
            return;
        }
        if (count < kMaxSpans) {
            for (int k = count; k > i; --k) spans[k] = spans[k - 1];
            spans[i] = Span{lo, hi};
            ++count;
        } else {
            overflow_t += (hi - lo);
        }
    }

    float total_u(float seg_len) const noexcept {
        if (!(seg_len > 0.0f)) return 0.0f;
        float sum_t = overflow_t;
        for (int i = 0; i < count; ++i) sum_t += (spans[i].t1 - spans[i].t0);
        if (sum_t > 1.0f) sum_t = 1.0f;
        return sum_t * seg_len;
    }

    float clipped_u(float t_max, float seg_len) const noexcept {
        if (!(t_max > 0.0f) || !(seg_len > 0.0f)) return 0.0f;
        if (t_max > 1.0f) t_max = 1.0f;
        float sum_t = 0.0f;
        for (int i = 0; i < count; ++i) {
            if (spans[i].t0 >= t_max) break;
            const float hi = (spans[i].t1 < t_max) ? spans[i].t1 : t_max;
            if (hi > spans[i].t0) sum_t += (hi - spans[i].t0);
        }
        if (overflow_t > 0.0f) {
            sum_t += overflow_t;
            if (sum_t > t_max) sum_t = t_max;
        }
        return sum_t * seg_len;
    }
};

struct KillTailQuery {
    bool active = false;
    Vec3f point{};
    std::int32_t remaining_ms = 0;
};

struct TraceCallbacks {
    // Fill out_bones[0..2] (j_spineupper, j_head, j_mainroot) for target_ent.
    // Returns true if engine skeleton read succeeded; false triggers stance fallback.
    bool (*fetch_bones)(int target_ent, Vec3f out_bones[kNumCoreBones], void* user) = nullptr;
    // Engine trace (SightTrace + BulletTrace with kBulletFoliageMask & mesh skip).
    RayQuality (*engine_ray)(const Vec3f& a, const Vec3f& b, int ignore_ent, void* user) = nullptr;
    void* user = nullptr;
};

struct Stats {
    std::uint64_t syncs = 0;
    std::uint64_t ticks = 0;
    std::uint64_t rays = 0;
    std::uint64_t smoke_blocks = 0;
    std::uint64_t smoke_fringes = 0;
    std::uint64_t foliage_degrades = 0;
    std::uint64_t obb_blocks = 0;
    std::uint64_t obb_degrades = 0;
    std::uint64_t kill_tails_armed = 0;
    std::uint64_t kill_tails_cancelled = 0;
    std::uint64_t seh_faults = 0;
    std::int64_t us_total = 0;
    std::int64_t us_worst = 0;
};

// Stance-based bone fallback when G_DObjGetWorldTagPos is unavailable or faults.
inline void fallback_bones_from_snap(const PlayerSnap& s, Vec3f out_bones[kNumCoreBones]) {
    float z_spine = 42.0f, z_head = 62.0f, z_root = 28.0f;
    if ((s.pm_flags & 0x1u) != 0u) {        // prone
        z_spine = 12.0f; z_head = 16.0f; z_root = 10.0f;
    } else if ((s.pm_flags & 0x2u) != 0u) { // crouch
        z_spine = 30.0f; z_head = 44.0f; z_root = 20.0f;
    }
    out_bones[kBoneSpineUpper] = Vec3f{s.origin.x, s.origin.y, s.origin.z + z_spine};
    out_bones[kBoneHead]       = Vec3f{s.origin.x, s.origin.y, s.origin.z + z_head};
    out_bones[kBoneMainRoot]   = Vec3f{s.origin.x, s.origin.y, s.origin.z + z_root};
}

inline bool is_gunfire_mod(const std::string& mod) {
    return mod == "MOD_PISTOL_BULLET" ||
           mod == "MOD_RIFLE_BULLET" ||
           mod == "MOD_HEAD_SHOT" ||
           mod == "MOD_SHOTGUN";
}

// --------------------------------------------------------------- Core Engine
class EyesEngine {
public:
    void on_map_init(const std::string& mapname) {
        mapname_ = mapname;
        obbs_.clear();
        clear_obb_grid();
        obb_source_tag_ = 0;
        clear_transients();
        stats_ = Stats{};
        last_sync_time_ = -1;
        sync_flags_ = 0;
        smoke_point_blank_dist_ = 0.0f;
        for (int i = 0; i < kMaxEnts; ++i) {
            snaps_[i] = PlayerSnap{};
            spawn_seq_[i] = 0;
        }
    }

    void on_round(int /*kind*/) {
        clear_transients();
        last_sync_time_ = -1;
    }

    void on_shutdown() {
        mapname_.clear();
        obbs_.clear();
        clear_obb_grid();
        obb_source_tag_ = 0;
        clear_transients();
        stats_ = Stats{};
        last_sync_time_ = -1;
        sync_flags_ = 0;
        smoke_point_blank_dist_ = 0.0f;
    }

    void clear_transients() {
        for (auto& sm : smokes_) sm = SmokePlume{};
        for (auto& b : bots_) b.clear();
        for (auto& t : last_shot_ms_) t = -100000;
        for (auto& t : last_loud_shot_ms_) t = -100000;
#ifdef EYES_MUTANT_KILLTAIL_FOLLOWS_ENT
        for (auto& v : mutant_victim_) v = -1;
#endif
    }

    void clear_bot(int ent) {
        if (ent < 0 || ent >= kMaxEnts) return;
        bots_[ent].clear();
#ifdef EYES_MUTANT_KILLTAIL_FOLLOWS_ENT
        mutant_victim_[ent] = -1;
#endif
    }

    void on_player_reset(int ent) {
        if (ent < 0 || ent >= kMaxEnts) return;
        bots_[ent].clear();
        last_shot_ms_[ent] = -100000;
        last_loud_shot_ms_[ent] = -100000;
        ++spawn_seq_[ent];
        for (int b = 0; b < kMaxEnts; ++b) {
            bots_[b].contacts[ent] = ContactState{};
            if (bots_[b].best_ent == ent) bots_[b].best_ent = -1;
            if (bots_[b].last_fire_target == ent) bots_[b].last_fire_target = -1;
        }
#ifdef EYES_MUTANT_KILLTAIL_FOLLOWS_ENT
        mutant_victim_[ent] = -1;
#endif
    }

    void on_spawn(int ent, std::int32_t /*life_id*/, std::int32_t spawn_seq) {
        if (ent < 0 || ent >= kMaxEnts) return;
        on_player_reset(ent);
        if (spawn_seq > 0) spawn_seq_[ent] = spawn_seq;
    }

    // Load Tier 2 visual-only OBB sidecar from raw bytes (fail-closed).
    bool load_bvo1_bytes(const void* data, std::size_t size, const std::string& expected_map, std::string* err = nullptr) {
        obbs_.clear();
        clear_obb_grid();
        obb_source_tag_ = 0;
        if (!data || size < sizeof(Bvo1Header)) {
            if (err) *err = "too small for BVO1 header";
            return false;
        }
        Bvo1Header hdr{};
        std::memcpy(&hdr, data, sizeof(hdr));
        if (hdr.magic[0] != 'B' || hdr.magic[1] != 'V' || hdr.magic[2] != 'O' || hdr.magic[3] != '1') {
            if (err) *err = "bad BVO1 magic";
            return false;
        }
        if (hdr.version != 1u) {
            if (err) *err = "unsupported BVO1 version";
            return false;
        }
        if (hdr.obb_count > static_cast<std::uint32_t>(kMaxObbs)) {
            if (err) *err = "obb_count exceeds kMaxObbs";
            return false;
        }
        const std::size_t expected_size = sizeof(Bvo1Header) + static_cast<std::size_t>(hdr.obb_count) * sizeof(VisualObbDisk);
        if (size != expected_size) {
            if (err) *err = "BVO1 size mismatch";
            return false;
        }
        bool nul_ok = false;
        for (std::size_t i = 0; i < sizeof(hdr.mapname); ++i) {
            if (hdr.mapname[i] == '\0') { nul_ok = true; break; }
        }
        if (!nul_ok) {
            if (err) *err = "BVO1 mapname not NUL-terminated";
            return false;
        }
        if (!expected_map.empty() && expected_map != std::string(hdr.mapname)) {
            if (err) *err = "BVO1 mapname mismatch";
            return false;
        }
        const auto* payload = static_cast<const std::uint8_t*>(data) + sizeof(Bvo1Header);
        const std::size_t payload_bytes = static_cast<std::size_t>(hdr.obb_count) * sizeof(VisualObbDisk);
        const std::uint32_t got_fnv = fnv1a_32(payload_bytes ? payload : nullptr, payload_bytes);
        if (got_fnv != hdr.payload_fnv1a) {
            if (err) *err = "BVO1 payload FNV1a mismatch";
            return false;
        }

        std::vector<VisualObb> parsed;
        parsed.reserve(hdr.obb_count);
        for (std::uint32_t i = 0; i < hdr.obb_count; ++i) {
            VisualObbDisk d{};
            std::memcpy(&d, payload + i * sizeof(VisualObbDisk), sizeof(d));
            VisualObb o{};
            o.center  = Vec3f{d.center[0], d.center[1], d.center[2]};
            o.axis[0] = Vec3f{d.axis0[0],  d.axis0[1],  d.axis0[2]};
            o.axis[1] = Vec3f{d.axis1[0],  d.axis1[1],  d.axis1[2]};
            o.axis[2] = Vec3f{d.axis2[0],  d.axis2[1],  d.axis2[2]};
            o.half    = Vec3f{d.half[0],   d.half[1],   d.half[2]};
            if (!is_finite_v3(o.center) || !is_finite_v3(o.half) ||
                o.half.x < 0.5f || o.half.y < 0.5f || o.half.z < 0.5f) {
                if (err) *err = "BVO1 invalid center or half-extents";
                return false;
            }
            for (int a = 0; a < 3; ++a) {
                if (!is_finite_v3(o.axis[a])) {
                    if (err) *err = "BVO1 non-finite axis";
                    return false;
                }
                const float lsq = v3_len_sq(o.axis[a]);
                if (std::fabs(lsq - 1.0f) > 0.1f) {
                    if (err) *err = "BVO1 non-unit axis";
                    return false;
                }
            }
            if (std::fabs(v3_dot(o.axis[0], o.axis[1])) > 0.05f ||
                std::fabs(v3_dot(o.axis[0], o.axis[2])) > 0.05f ||
                std::fabs(v3_dot(o.axis[1], o.axis[2])) > 0.05f) {
                if (err) *err = "BVO1 non-orthogonal axes";
                return false;
            }
            const std::uint8_t k = static_cast<std::uint8_t>(d.kind_flags & 0xFFu);
            if (k > kObbSemiOpaqueFoliage) {
                if (err) *err = "BVO1 unknown OBB kind";
                return false;
            }
            o.kind = k;
            o.is_smodel = (d.kind_flags & kObbFlagIsSmodel) != 0u;
            o.bound_radius = std::sqrt(o.half.x * o.half.x + o.half.y * o.half.y + o.half.z * o.half.z);
            parsed.push_back(o);
        }

        obbs_ = std::move(parsed);
        rebuild_obb_grid();
        obb_source_tag_ = hdr.source_ff_tag;
        return true;
    }

    bool load_bvo1_file(const std::string& path, const std::string& expected_map, std::string* err = nullptr) {
        obbs_.clear();
        clear_obb_grid();
        obb_source_tag_ = 0;
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f.is_open()) {
            if (err) *err = "cannot open file";
            return false;
        }
        const std::streamoff sz = f.tellg();
        if (sz < static_cast<std::streamoff>(sizeof(Bvo1Header)) || sz > 256 * 1024) {
            if (err) *err = "invalid BVO1 file size";
            return false;
        }
        std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
        f.seekg(0, std::ios::beg);
        if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
            if (err) *err = "read failed";
            return false;
        }
        return load_bvo1_bytes(buf.data(), buf.size(), expected_map, err);
    }

    // Clock-correct frame snapshot update (idempotent within same level_time).
    bool begin_frame_sync(std::int32_t level_time, std::uint32_t flags, const std::array<PlayerSnap, kMaxEnts>& snaps) {
        sync_flags_ = flags;
        if (level_time == last_sync_time_ && last_sync_time_ >= 0) {
            return true;
        }
        last_sync_time_ = level_time;
        ++stats_.syncs;
        for (int i = 0; i < kMaxEnts; ++i) {
            snaps_[i] = snaps[i];
            snaps_[i].bones_valid = false;
            snaps_[i].bones_frame = -1;
        }
        expire_smokes(level_time);
        return true;
    }

    bool is_frame_synced(std::int32_t level_time) const {
        return last_sync_time_ >= 0 && last_sync_time_ == level_time;
    }

    void add_smoke(const Vec3f& origin, std::int32_t start_ms, float radius,
                   std::int32_t duration_ms = kDefaultSmokeDurationMs) {
        if (!is_finite_v3(origin) || !(radius > 0.0f)) return;
        if (duration_ms <= 0) duration_ms = kDefaultSmokeDurationMs;
        int slot = -1;
        std::int32_t oldest_t = 0x7FFFFFFF;
        int oldest_idx = 0;
        for (int i = 0; i < kMaxSmokes; ++i) {
            if (!smokes_[i].active) { slot = i; break; }
            if (smokes_[i].start_ms < oldest_t) { oldest_t = smokes_[i].start_ms; oldest_idx = i; }
        }
        if (slot < 0) slot = oldest_idx;
        smokes_[slot] = SmokePlume{true, origin, start_ms, radius, duration_ms};
    }

    void expire_smokes(std::int32_t now_ms) {
        for (auto& sm : smokes_) {
            if (!sm.active) continue;
            if (now_ms >= sm.start_ms + sm.duration_ms || now_ms + 5000 < sm.start_ms) {
                sm.active = false;
            }
        }
    }

    void on_fire(int shooter_ent, int target_ent, std::int32_t now_ms) {
        if (shooter_ent < 0 || shooter_ent >= kMaxEnts) return;
        last_shot_ms_[shooter_ent] = now_ms;
#ifdef EYES_MUTANT_SILENCER_BREAKS_STEALTH
        last_loud_shot_ms_[shooter_ent] = now_ms;
#else
        if (!snaps_[shooter_ent].is_silenced) {
            last_loud_shot_ms_[shooter_ent] = now_ms;
        }
#endif
        if (target_ent >= 0 && target_ent < kMaxEnts && target_ent != shooter_ent) {
            bots_[shooter_ent].last_fire_target = target_ent;
            bots_[shooter_ent].last_fire_ms = now_ms;
        }
    }

    static bool is_directional_combat_mod(const std::string& mod) noexcept {
        return mod != "MOD_FALLING" && mod != "MOD_TRIGGER_HURT" && mod != "MOD_SUICIDE" && mod != "MOD_CRUSH";
    }

    void on_damage(int victim, int attacker, int dmg, const std::string& mod,
                   const Vec3f& hit_dir, std::int32_t now_ms) {
        if (victim < 0 || victim >= kMaxEnts) return;
        Vec3f to_attacker{0.0f, 0.0f, 0.0f};
        bool have_dir = false;
        if (attacker >= 0 && attacker < kMaxEnts && attacker != victim && snaps_[attacker].active && snaps_[victim].active) {
            to_attacker = v3_norm(v3_sub(snaps_[attacker].origin, snaps_[victim].origin));
            have_dir = v3_len_sq(to_attacker) > 0.25f;
        }
        if (!have_dir && is_finite_v3(hit_dir) && v3_len_sq(hit_dir) > 1e-4f) {
            // IW5 Callback_PlayerDamage vDir travels attacker -> victim; negate for victim -> attacker.
            to_attacker = v3_norm(Vec3f{-hit_dir.x, -hit_dir.y, -hit_dir.z});
            have_dir = v3_len_sq(to_attacker) > 0.25f;
        }
        // record directional combat attacker & latch hit-time off-axis flag
        // (>25 deg) so P0_DAMAGE_TURN swinging within 25 deg doesn't wipe out distance/foliage/stillness taxes,
        // and a follow-up bullet from the same unadmitted flanker keeps recent_dmg_offaxis latched!
        if (dmg > 0 && attacker >= 0 && attacker < kMaxEnts && attacker != victim &&
            is_directional_combat_mod(mod)) {
            const bool same_team =
                ((sync_flags_ & kSyncTeamBased) != 0u) && snaps_[victim].active && snaps_[attacker].active &&
                snaps_[victim].team != 0 && snaps_[victim].team == snaps_[attacker].team;
            if (!same_team) {
                auto& vbs = bots_[victim];
                const bool att_admitted = vbs.contacts[attacker].admitted;
                const bool same_unadmitted_ambush =
                    !att_admitted &&
                    (vbs.recent_attacker_ent == attacker) &&
                    (now_ms >= vbs.recent_dmg_ms) &&
                    ((now_ms - vbs.recent_dmg_ms) <= kDamageFastTrackMs) &&
                    vbs.recent_dmg_offaxis;
                bool hit_offaxis = false;
                float hit_angle_deg = 0.0f;
                float hit_dir_yaw = 0.0f;
                if (have_dir && snaps_[victim].active) {
                    const Vec3f vfwd = angles_to_forward(snaps_[victim].viewangles);
                    const float hdot = std::clamp(v3_dot(vfwd, to_attacker), -1.0f, 1.0f);
                    hit_offaxis = (hdot < 0.9063078f);  // > 25 deg
                    constexpr float kRadToDeg = 180.0f / 3.14159265f;
                    hit_angle_deg = std::acos(hdot) * kRadToDeg;
                    const float att_yaw = std::atan2(to_attacker.y, to_attacker.x) * kRadToDeg;
                    hit_dir_yaw = att_yaw - snaps_[victim].viewangles.y;
                    while (hit_dir_yaw > 180.0f) hit_dir_yaw -= 360.0f;
                    while (hit_dir_yaw < -180.0f) hit_dir_yaw += 360.0f;
                }
                vbs.recent_attacker_ent = attacker;
                vbs.recent_dmg_ms = now_ms;
                vbs.recent_dmg_offaxis = same_unadmitted_ambush || hit_offaxis;
                if (att_admitted) {
                    // Already-admitted face-to-face hit: never arm a bogus ambush turn!
                    vbs.recent_dmg_angle_deg = 0.0f;
                    vbs.recent_dmg_dir_yaw = 0.0f;
                    vbs.recent_dmg_ambush_unconsumed = false;
                } else if (!same_unadmitted_ambush) {
                    vbs.recent_dmg_angle_deg = hit_angle_deg;
                    vbs.recent_dmg_dir_yaw = hit_dir_yaw;
                    vbs.recent_dmg_ambush_unconsumed = (hit_angle_deg > 25.0f);
                }
            }
        }
        auto& kt = bots_[victim].kill_tail;
        if (!kt.active) return;

        if (have_dir) {
            const Vec3f eye = snaps_[victim].active ? snaps_[victim].eye : kt.bot_eye_at_arm;
            const Vec3f to_tail = v3_norm(v3_sub(kt.point, eye));
            // Cancel early if hit from another angle (> ~60 deg off the kill-tail bearing).
            if (v3_dot(to_attacker, to_tail) < 0.5f) {
                kt.active = false;
                ++stats_.kill_tails_cancelled;
            }
        }
    }

    void on_death(int victim, int /*attacker*/, const std::string& mod_str,
                  const std::string& /*weapon_str*/, std::int32_t now_ms) {
        if (victim < 0 || victim >= kMaxEnts) return;
        const bool gunfire = is_gunfire_mod(mod_str);

        if (gunfire) {
            for (int b = 0; b < kMaxEnts; ++b) {
                if (b == victim) continue;
                auto& bs = bots_[b];
                if (!bs.killtail_enabled) continue;
                if (!snaps_[b].active || !snaps_[b].alive) continue;
                const auto& c = bs.contacts[victim];
                if (!c.admitted) continue;
                const bool firing_at_victim =
                    (bs.last_fire_target == victim) &&
                    (now_ms >= bs.last_fire_ms) &&
                    ((now_ms - bs.last_fire_ms) <= kFireActiveWindowMs);
                if (!firing_at_victim) continue;

                const std::int32_t delay_ms = compute_kill_confirm_ms(
                    bs.skill_band, c.dist_sq, b, now_ms, bs.use_sheet, bs.kill_lo_ms, bs.kill_hi_ms);
                bs.kill_tail.active = true;
                bs.kill_tail.point = c.point;
                bs.kill_tail.bot_eye_at_arm = snaps_[b].eye;
                bs.kill_tail.dist_sq = c.dist_sq;
                bs.kill_tail.start_ms = now_ms;
                bs.kill_tail.until_ms = now_ms + delay_ms;
#ifdef EYES_MUTANT_KILLTAIL_FOLLOWS_ENT
                mutant_victim_[b] = victim;
#endif
                ++stats_.kill_tails_armed;
            }
        }

        // Victim is dead: revoke live target record for every observer immediately
        // and reset victim's own T1 eyes state.
        bots_[victim].clear();
        ++spawn_seq_[victim];
        snaps_[victim].alive = false;
        for (int b = 0; b < kMaxEnts; ++b) {
            bots_[b].contacts[victim] = ContactState{};
            if (bots_[b].best_ent == victim) {
                bots_[b].best_ent = -1;
                bots_[b].best_locked_since_ms = -100000;
            }
            if (bots_[b].last_fire_target == victim) bots_[b].last_fire_target = -1;
        }
    }

    void set_smoke_point_blank_dist(float dist_u) noexcept {
        if (!std::isfinite(dist_u) || dist_u <= 0.0f) {
            smoke_point_blank_dist_ = 0.0f;
        } else if (dist_u > kSmokePointBlankDistMax) {
            smoke_point_blank_dist_ = kSmokePointBlankDistMax;
        } else {
            smoke_point_blank_dist_ = dist_u;
        }
    }
    float smoke_point_blank_dist() const noexcept { return smoke_point_blank_dist_; }

    // Tier 1 smoke test on segment a -> b (const, uncounted).
    RayQuality smoke_quality_const(const Vec3f& a, const Vec3f& b, std::int32_t now_ms, bool thermal_bypass) const noexcept {
        if (thermal_bypass) return RayQuality::Clear;
#ifdef EYES_MUTANT_SMOKE_NO_POINTBLANK
        const bool point_blank = false;
#elif defined(EYES_MUTANT_SMOKE_POINTBLANK_TOO_WIDE)
        const bool point_blank = (smoke_point_blank_dist_ > 0.0f);
#elif defined(EYES_MUTANT_SMOKE_POINTBLANK_IGNORES_OFF)
        const bool point_blank = v3_dist_sq(a, b) <= (85.0f * 85.0f);
#else
        const bool point_blank = (smoke_point_blank_dist_ > 0.0f) &&
                                 (v3_dist_sq(a, b) <= (smoke_point_blank_dist_ * smoke_point_blank_dist_));
#endif
        RayQuality worst = RayQuality::Clear;
        for (const auto& sm : smokes_) {
            if (!sm.active) continue;
            if (now_ms < sm.start_ms || now_ms >= sm.start_ms + sm.duration_ms) continue;
            const std::int32_t elapsed = now_ms - sm.start_ms;
            const std::int32_t bloom_ms = (sm.duration_ms > kDustMaxDurationMs) ? kSmokeBloomMs : kDustBloomMs;
            float bloom = 1.0f;
#ifdef EYES_MUTANT_SMOKE_NO_BLOOM_RAMP
            (void)elapsed;
            (void)bloom_ms;
#else
            if (bloom_ms > 0 && elapsed < bloom_ms) {
                bloom = static_cast<float>(elapsed) / static_cast<float>(bloom_ms);
                if (bloom < 0.0f) bloom = 0.0f;
            }
#endif
            if (!(bloom > 0.0f)) continue;
            const std::int32_t rem = (sm.start_ms + sm.duration_ms) - now_ms;
            float fade = 1.0f;
            if (rem < kSmokeFadeMs) {
                fade = static_cast<float>(rem) / static_cast<float>(kSmokeFadeMs);
                if (fade < 0.0f) fade = 0.0f;
            }
            Vec3f sa = a;
            Vec3f sb = b;
#ifndef EYES_MUTANT_SMOKE_NO_Z_CLAMP
            {
                const float z_lo = sm.origin.z - kSmokeZBelowU;
                const float z_hi = sm.origin.z + kSmokeZAboveU;
                const float dz = b.z - a.z;
                if (std::fabs(dz) < 1e-6f) {
                    if (a.z < z_lo || a.z > z_hi) continue;
                } else {
                    float t0 = 0.0f;
                    float t1 = 1.0f;
                    float ta = (z_lo - a.z) / dz;
                    float tb = (z_hi - a.z) / dz;
                    if (ta > tb) {
                        const float tmp = ta;
                        ta = tb;
                        tb = tmp;
                    }
                    if (ta > t0) t0 = ta;
                    if (tb < t1) t1 = tb;
                    if (t0 > t1) continue;
                    const Vec3f ab = v3_sub(b, a);
                    sa = v3_add(a, v3_scale(ab, t0));
                    sb = v3_add(a, v3_scale(ab, t1));
                }
            }
#endif
            const float core_r = sm.radius * kSmokeCoreFrac * fade * bloom;
            const float outer_r = sm.radius * (kSmokeCoreFrac + (1.0f - kSmokeCoreFrac) * fade) * bloom;
            const float d2 = dist_sq_point_segment(sm.origin, sa, sb);
            if (d2 <= core_r * core_r) {
                if (point_blank) {
                    worst = RayQuality::Degraded;
                    continue;
                }
                return RayQuality::Blocked;
            }
            if (d2 <= outer_r * outer_r) {
                worst = RayQuality::Degraded;
            }
        }
        return worst;
    }

    // Tier 1 smoke test on segment a -> b, counted.
    RayQuality test_smoke_segment(const Vec3f& a, const Vec3f& b, std::int32_t now_ms, bool thermal_bypass) {
        const RayQuality q = smoke_quality_const(a, b, now_ms, thermal_bypass);
        if (q == RayQuality::Blocked) ++stats_.smoke_blocks;
        else if (q == RayQuality::Degraded) ++stats_.smoke_fringes;
        return q;
    }

    // Tier 2 visual-only BVO1 OBB test on segment a -> b, counted.
    RayQuality test_obb_segment(const Vec3f& a, const Vec3f& b) {
        const RayQuality q = obb_quality(a, b);
        if (q == RayQuality::Blocked) ++stats_.obb_blocks;
        else if (q == RayQuality::Degraded) ++stats_.obb_degrades;
        return q;
    }

    static RayQuality eval_single_obb_detail(const VisualObb& o, const Vec3f& a, const Vec3f& b,
                                             const Vec3f& mid, float hl,
                                             float& out_t0, float& out_t1) noexcept {
        out_t0 = 0.0f;
        out_t1 = 0.0f;
        const float reach = hl + o.bound_radius;
        if (v3_dist_sq(mid, o.center) > reach * reach) return RayQuality::Clear;

        const Vec3f da = v3_sub(a, o.center);
        const Vec3f db = v3_sub(b, o.center);
        float t0 = 0.0f, t1 = 1.0f;
        bool hit = true;
        bool inside_a = true;
        bool inside_b = true;

        for (int k = 0; k < 3 && hit; ++k) {
            const float p = v3_dot(da, o.axis[k]);
            const float q = v3_dot(db, o.axis[k]);
            const float h = (k == 0) ? o.half.x : (k == 1 ? o.half.y : o.half.z);
            if (p < -h || p > h) inside_a = false;
            if (q < -h || q > h) inside_b = false;
            const float d = q - p;
            if (d > -1e-4f && d < 1e-4f) {
                if (p < -h || p > h) hit = false;
                continue;
            }
            float x0 = (-h - p) / d;
            float x1 = (h - p) / d;
            if (x0 > x1) std::swap(x0, x1);
            if (x0 > t0) t0 = x0;
            if (x1 < t1) t1 = x1;
            if (t0 > t1) hit = false;
        }

        if (!hit) return RayQuality::Clear;

        // Opaque blinds (kind 0) NEVER allow inside-skip so hugging blinds cannot see through them.
        // Dense hedges (kind 1) evaluate symmetrically as Degraded when either endpoint grazes inside
        // (eliminates one-way hedge mirrors). Semi-opaque foliage (kind 2) also evaluates symmetrically
        // as Degraded on inside_a and accumulates its [t0, t1] depth span.
#ifdef EYES_MUTANT_BLINDS_INSIDE_SKIP
        if (inside_a) return RayQuality::Clear;
#elif defined(EYES_MUTANT_HEDGE_ONE_WAY_MIRROR)
        if (inside_a && o.kind != kObbOpaqueBlinds) return RayQuality::Clear;
#elif defined(EYES_MUTANT_FOLIAGE_INSIDE_CLEAR)
        if (o.kind == kObbDenseHedge && (inside_a || inside_b)) {
            out_t0 = t0;
            out_t1 = t1;
            return RayQuality::Degraded;
        }
        if (inside_a && o.kind == kObbSemiOpaqueFoliage) return RayQuality::Clear;
#else
        if (o.kind == kObbDenseHedge && (inside_a || inside_b)) {
            out_t0 = t0;
            out_t1 = t1;
            return RayQuality::Degraded;
        }
#endif
        if (o.kind == kObbOpaqueBlinds || o.kind == kObbDenseHedge) return RayQuality::Blocked;
        out_t0 = t0;
        out_t1 = t1;
        return RayQuality::Degraded;
    }

    static RayQuality eval_single_obb(const VisualObb& o, const Vec3f& a, const Vec3f& b,
                                      const Vec3f& mid, float hl) noexcept {
        float t0 = 0.0f, t1 = 0.0f;
        return eval_single_obb_detail(o, a, b, mid, hl, t0, t1);
    }

    // Exact linear reference scan with 128-slot foliage interval union.
    RayEvalDetail obb_detail_linear(const Vec3f& a, const Vec3f& b) const noexcept {
#ifdef EYES_MUTANT_SKIP_OBB
        (void)a; (void)b;
        return RayEvalDetail{};
#else
        if (obbs_.empty()) return RayEvalDetail{};
        const Vec3f mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
        const float seg_len = std::sqrt(v3_dist_sq(a, b));
        const float hl = seg_len * 0.5f;
        RayQuality worst = RayQuality::Clear;
        FoliageIntervalUnion spans{};
        for (const auto& o : obbs_) {
            float ot0 = 0.0f, ot1 = 0.0f;
            const RayQuality q = eval_single_obb_detail(o, a, b, mid, hl, ot0, ot1);
            if (q == RayQuality::Blocked) {
                return RayEvalDetail{RayQuality::Blocked, 0.0f, 0.0f, true};
            }
            if (q == RayQuality::Degraded) {
                worst = RayQuality::Degraded;
                if (ot1 > ot0) spans.add(ot0, ot1);
            }
        }
        RayEvalDetail res{};
        res.quality = worst;
        if (worst == RayQuality::Degraded && seg_len > 1e-4f) {
            res.foliage_span_u = spans.total_u(seg_len);
            const float near_t = (seg_len <= kNearEyeFoliageWindowU) ? 1.0f : (kNearEyeFoliageWindowU / seg_len);
            res.near_eye_span_u = spans.clipped_u(near_t, seg_len);
        }
        return res;
#endif
    }

    // Exact linear reference scan (used directly when <=16 OBBs and for grid-vs-linear equivalence tests).
    RayQuality obb_quality_linear(const Vec3f& a, const Vec3f& b) const noexcept {
        return obb_detail_linear(a, b).quality;
    }

    // Tier 2 BVO1 OBB evaluation with 128-slot interval union, accelerated by 32x32 2D XY CSR grid.
    RayEvalDetail eval_obb_segment_detail(const Vec3f& a, const Vec3f& b) const noexcept {
#ifdef EYES_MUTANT_SKIP_OBB
        (void)a; (void)b;
        return RayEvalDetail{};
#else
        if (obbs_.empty()) return RayEvalDetail{};
        if (!obb_grid_ready_ || obbs_.size() <= 16u) {
            return obb_detail_linear(a, b);
        }

        // Clip segment XY against map OBB XY bounds.
        float t0 = 0.0f;
        float t1 = 1.0f;
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        auto clip_axis = [&](float p0, float d, float lo, float hi) noexcept -> bool {
            if (d > -1e-6f && d < 1e-6f) {
                return (p0 >= lo && p0 <= hi);
            }
            float s0 = (lo - p0) / d;
            float s1 = (hi - p0) / d;
            if (s0 > s1) std::swap(s0, s1);
            if (s0 > t0) t0 = s0;
            if (s1 < t1) t1 = s1;
            return t0 <= t1;
        };
        if (!clip_axis(a.x, dx, obb_grid_min_x_, obb_grid_max_x_) ||
            !clip_axis(a.y, dy, obb_grid_min_y_, obb_grid_max_y_)) {
            return RayEvalDetail{};
        }

        const float sx0 = a.x + dx * t0;
        const float sy0 = a.y + dy * t0;
        const float sx1 = a.x + dx * t1;
        const float sy1 = a.y + dy * t1;

        auto to_cell_x = [&](float x) noexcept -> int {
            const int c = static_cast<int>(std::floor((x - obb_grid_min_x_) * obb_grid_inv_w_));
            return (c < 0) ? 0 : ((c >= kObbGridDim) ? (kObbGridDim - 1) : c);
        };
        auto to_cell_y = [&](float y) noexcept -> int {
            const int c = static_cast<int>(std::floor((y - obb_grid_min_y_) * obb_grid_inv_h_));
            return (c < 0) ? 0 : ((c >= kObbGridDim) ? (kObbGridDim - 1) : c);
        };

        int cx = to_cell_x(sx0);
        int cy = to_cell_y(sy0);
        const int ex = to_cell_x(sx1);
        const int ey = to_cell_y(sy1);

        const Vec3f mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
        const float seg_len = std::sqrt(v3_dist_sq(a, b));
        const float hl = seg_len * 0.5f;
        std::uint64_t seen[kObbSeenWords]{};
        RayQuality worst = RayQuality::Clear;
        FoliageIntervalUnion spans{};

        auto visit_cell = [&](int gx, int gy) noexcept -> bool {
            const std::size_t cell = static_cast<std::size_t>(gy * kObbGridDim + gx);
            const std::uint32_t beg = obb_grid_head_[cell];
            const std::uint32_t end = obb_grid_head_[cell + 1u];
            for (std::uint32_t it = beg; it < end; ++it) {
                const std::uint16_t idx = obb_grid_idx_[it];
                const std::size_t w = static_cast<std::size_t>(idx) >> 6u;
                const std::uint64_t bit = 1ull << (idx & 63u);
                if ((seen[w] & bit) != 0ull) continue;
                seen[w] |= bit;
                float ot0 = 0.0f, ot1 = 0.0f;
                const RayQuality q = eval_single_obb_detail(obbs_[idx], a, b, mid, hl, ot0, ot1);
                if (q == RayQuality::Blocked) return true;
                if (q == RayQuality::Degraded) {
                    worst = RayQuality::Degraded;
                    if (ot1 > ot0) spans.add(ot0, ot1);
                }
            }
            return false;
        };

        auto finish = [&]() noexcept -> RayEvalDetail {
            RayEvalDetail res{};
            res.quality = worst;
            if (worst == RayQuality::Degraded && seg_len > 1e-4f) {
                res.foliage_span_u = spans.total_u(seg_len);
                const float near_t = (seg_len <= kNearEyeFoliageWindowU) ? 1.0f : (kNearEyeFoliageWindowU / seg_len);
                res.near_eye_span_u = spans.clipped_u(near_t, seg_len);
            }
            return res;
        };

        if (visit_cell(cx, cy)) return RayEvalDetail{RayQuality::Blocked, 0.0f, 0.0f, true};
        if (cx == ex && cy == ey) return finish();

        const float cdx = sx1 - sx0;
        const float cdy = sy1 - sy0;
        const int step_x = (cdx > 0.0f) ? 1 : ((cdx < 0.0f) ? -1 : 0);
        const int step_y = (cdy > 0.0f) ? 1 : ((cdy < 0.0f) ? -1 : 0);
        const float cell_w = (obb_grid_max_x_ - obb_grid_min_x_) / static_cast<float>(kObbGridDim);
        const float cell_h = (obb_grid_max_y_ - obb_grid_min_y_) / static_cast<float>(kObbGridDim);

        float t_max_x = 1e30f;
        float t_delta_x = 1e30f;
        if (step_x != 0) {
            const float next_bx = obb_grid_min_x_ + static_cast<float>(cx + (step_x > 0 ? 1 : 0)) * cell_w;
            t_max_x = (next_bx - sx0) / cdx;
            t_delta_x = (cell_w * static_cast<float>(step_x)) / cdx;
            if (t_max_x < 0.0f) t_max_x = 0.0f;
            if (t_delta_x < 0.0f) t_delta_x = -t_delta_x;
        }
        float t_max_y = 1e30f;
        float t_delta_y = 1e30f;
        if (step_y != 0) {
            const float next_by = obb_grid_min_y_ + static_cast<float>(cy + (step_y > 0 ? 1 : 0)) * cell_h;
            t_max_y = (next_by - sy0) / cdy;
            t_delta_y = (cell_h * static_cast<float>(step_y)) / cdy;
            if (t_max_y < 0.0f) t_max_y = 0.0f;
            if (t_delta_y < 0.0f) t_delta_y = -t_delta_y;
        }

        for (int steps = 0; steps < (kObbGridDim * 2 + 2) && (cx != ex || cy != ey); ++steps) {
            const bool can_x = (step_x != 0) && (cx != ex);
            const bool can_y = (step_y != 0) && (cy != ey);
            if (!can_x && !can_y) break;
            if (can_x && can_y && std::fabs(t_max_x - t_max_y) <= 1e-5f) {
                if (visit_cell(cx + step_x, cy)) return RayEvalDetail{RayQuality::Blocked, 0.0f, 0.0f, true};
                if (visit_cell(cx, cy + step_y)) return RayEvalDetail{RayQuality::Blocked, 0.0f, 0.0f, true};
                cx += step_x;
                cy += step_y;
                t_max_x += t_delta_x;
                t_max_y += t_delta_y;
                if (visit_cell(cx, cy)) return RayEvalDetail{RayQuality::Blocked, 0.0f, 0.0f, true};
            } else if (!can_y || (can_x && t_max_x <= t_max_y)) {
                cx += step_x;
                t_max_x += t_delta_x;
                if (visit_cell(cx, cy)) return RayEvalDetail{RayQuality::Blocked, 0.0f, 0.0f, true};
            } else {
                cy += step_y;
                t_max_y += t_delta_y;
                if (visit_cell(cx, cy)) return RayEvalDetail{RayQuality::Blocked, 0.0f, 0.0f, true};
            }
        }
        return finish();
#endif
    }

    // The same test, returning RayQuality only.
    RayQuality obb_quality(const Vec3f& a, const Vec3f& b) const noexcept {
        return eval_obb_segment_detail(a, b).quality;
    }

    // Public const ray evaluation (Tier 1 smoke + Tier 2 OBB detail + engine ray) for non-player probes (e.g. dogs).
    RayEvalDetail eval_ray_detail(const Vec3f& a, const Vec3f& b, int bot_ent,
                                  RayFn ray_fn, void* ray_ctx,
                                  bool veg_gate, bool skip_smoke) const noexcept {
        RayEvalDetail out{};
        if (!skip_smoke) {
            const RayQuality sq = smoke_quality_const(a, b, last_sync_time_, false);
            if (sq == RayQuality::Blocked) {
                out.quality = RayQuality::Blocked;
                return out;
            }
            if (sq == RayQuality::Degraded) out.quality = RayQuality::Degraded;
        }
        if (veg_gate) {
            const RayEvalDetail od = eval_obb_segment_detail(a, b);
            if (od.quality == RayQuality::Blocked) return od;
            if (od.quality == RayQuality::Degraded) {
                out.quality = RayQuality::Degraded;
                out.foliage_span_u = od.foliage_span_u;
                out.near_eye_span_u = od.near_eye_span_u;
            }
        }
        if (ray_fn != nullptr) {
            const RayQuality eq = ray_fn(a, b, bot_ent, ray_ctx);
            if (eq == RayQuality::Blocked) {
                out.quality = RayQuality::Blocked;
                return out;
            }
            if (eq == RayQuality::Degraded) out.quality = RayQuality::Degraded;
        }
        return out;
    }

    // Single ray with full Tier 1 smoke + Tier 2 OBB + engine trace, counted.
    RayEvalDetail eval_ray_counted_detail(const Vec3f& eye, const Vec3f& pt, int ignore_ent, int target_ent,
                                          std::int32_t now_ms, bool veg_gate, bool thermal_ok, bool skip_smoke,
                                          const TraceCallbacks& cb) {
        ++stats_.rays;
        RayEvalDetail out{};

        if (!skip_smoke) {
            bool thermal_bypass = thermal_ok;
#ifdef EYES_MUTANT_SKIP_THERMAL_PERK
            (void)target_ent;
#else
            if (thermal_bypass && target_ent >= 0 && target_ent < kMaxEnts) {
                // IW5 engine code-perks: Assassin (specialty_coldblooded) / Blind Eye (specialty_blindeye)
                if (snaps_[target_ent].has_coldblooded || snaps_[target_ent].has_blindeye) {
                    thermal_bypass = false;
                }
            }
#endif
            const RayQuality sq = test_smoke_segment(eye, pt, now_ms, thermal_bypass);
            if (sq == RayQuality::Blocked) {
                out.quality = RayQuality::Blocked;
                return out;
            }
            if (sq == RayQuality::Degraded) out.quality = RayQuality::Degraded;
        }

        if (veg_gate) {
            const RayEvalDetail od = eval_obb_segment_detail(eye, pt);
            if (od.quality == RayQuality::Blocked) {
                ++stats_.obb_blocks;
                return od;
            }
            if (od.quality == RayQuality::Degraded) {
                ++stats_.obb_degrades;
                out.quality = RayQuality::Degraded;
                out.foliage_span_u = od.foliage_span_u;
                out.near_eye_span_u = od.near_eye_span_u;
            }
        }

        if (cb.engine_ray) {
            const RayQuality eq = cb.engine_ray(eye, pt, ignore_ent, cb.user);
            if (eq == RayQuality::Blocked) {
                out.quality = RayQuality::Blocked;
                return out;
            }
            if (eq == RayQuality::Degraded) {
                out.quality = RayQuality::Degraded;
                ++stats_.foliage_degrades;
            }
        }

        return out;
    }

    // Single ray with full Tier 1 smoke + Tier 2 OBB + engine trace.
    RayQuality eval_ray(const Vec3f& eye, const Vec3f& pt, int ignore_ent, int target_ent,
                        std::int32_t now_ms, bool veg_gate, bool thermal_ok, bool skip_smoke,
                        const TraceCallbacks& cb) {
        return eval_ray_counted_detail(eye, pt, ignore_ent, target_ent, now_ms, veg_gate, thermal_ok, skip_smoke, cb).quality;
    }

    KillTailQuery query_kill_tail(int bot_ent, bool out_of_ammo, std::int32_t now_ms) {
        KillTailQuery q{};
        if (bot_ent < 0 || bot_ent >= kMaxEnts) return q;
        auto& kt = bots_[bot_ent].kill_tail;
        if (!kt.active) return q;

        const bool prematch_done = (sync_flags_ & kSyncPrematchDone) != 0u;
        const bool game_ended = (sync_flags_ & kSyncGameEnded) != 0u;
        if (out_of_ammo || game_ended || !prematch_done || !snaps_[bot_ent].active || !snaps_[bot_ent].alive ||
            now_ms < kt.start_ms || now_ms >= kt.until_ms) {
            kt.active = false;
            if (out_of_ammo) ++stats_.kill_tails_cancelled;
            return q;
        }

        q.active = true;
#ifdef EYES_MUTANT_KILLTAIL_FOLLOWS_ENT
        const int mv = mutant_victim_[bot_ent];
        q.point = (mv >= 0 && mv < kMaxEnts && snaps_[mv].active) ? snaps_[mv].origin : kt.point;
#else
        q.point = kt.point;
#endif
        q.remaining_ms = kt.until_ms - now_ms;
        return q;
    }

    // one-shot hit-time ambush angle query & consume (prevents bogus penalty on later re-peeks!).
    bool query_ambush_turn(int bot_ent, int target_ent, std::int32_t now_ms,
                           float& out_angle_deg, float& out_dir_yaw) const noexcept {
        out_angle_deg = 0.0f;
        out_dir_yaw = 0.0f;
        if (bot_ent < 0 || bot_ent >= kMaxEnts || target_ent < 0 || target_ent >= kMaxEnts) return false;
        const auto& bs = bots_[bot_ent];
        if (!bs.recent_dmg_ambush_unconsumed || bs.recent_attacker_ent != target_ent) return false;
        if (now_ms < bs.recent_dmg_ms || (now_ms - bs.recent_dmg_ms) > kDamageFastTrackMs) return false;
        out_angle_deg = bs.recent_dmg_angle_deg;
        out_dir_yaw = bs.recent_dmg_dir_yaw;
        return true;
    }

    void consume_ambush_turn(int bot_ent, int target_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= kMaxEnts) return;
        auto& bs = bots_[bot_ent];
        if (target_ent < 0 || bs.recent_attacker_ent == target_ent) {
            bs.recent_dmg_ambush_unconsumed = false;
        }
    }

    bool is_target_admitted(int bot_ent, int target_ent) const noexcept {
        if (bot_ent < 0 || bot_ent >= kMaxEnts || target_ent < 0 || target_ent >= kMaxEnts) return false;
        return bots_[bot_ent].contacts[target_ent].admitted;
    }

    // Stage A (bots_foresight): compress an active kill_tail down to human confirm_ms (120-240 ms,
    // NEVER 0 ms snap; actual incoming bullet hits keep on_damage's instant 0 ms cancel!).
    // Believable Shooting: when require_near_crosshair is true, only cancel early if threat #2 is <25 deg (dot > 0.90).
    bool compress_kill_tail_for_threat(int bot_ent, std::int32_t confirm_ms, std::int32_t now_ms,
                                       float threat_dot = 1.0f, bool require_near_crosshair = false) noexcept {
        if (bot_ent < 0 || bot_ent >= kMaxEnts || confirm_ms < 100) return false;
        if (require_near_crosshair && threat_dot <= 0.90f) return false;
        auto& kt = bots_[bot_ent].kill_tail;
        if (!kt.active) return false;
        const std::int32_t target_until = kt.start_ms + confirm_ms;
        if (target_until < kt.until_ms) {
            kt.until_ms = target_until;
            if (now_ms >= kt.until_ms) {
                kt.active = false;
                ++stats_.kill_tails_cancelled;
            }
            return true;
        }
        return false;
    }

    TickResult tick_bot(const TickParams& p, const TraceCallbacks& cb) {
        TickResult out{};
        tick_bot_into(p, cb, out);
        return out;
    }

    void tick_bot_into(const TickParams& p, const TraceCallbacks& cb, TickResult& out) {
        out.ok = false;
        out.best_ent = -1;
        out.kill_tail_active = false;
        out.kill_tail_pt = Vec3f{};
        out.count = 0;
        out.rays_used = 0;
        out.foliage_min_clear_stance = 0u;
        if (p.bot_ent < 0 || p.bot_ent >= kMaxEnts) return;
        ++stats_.ticks;

        const std::int32_t now = (p.now_ms > 0) ? p.now_ms : last_sync_time_;
        auto& bs = bots_[p.bot_ent];
        bs.skill_band = p.skill_band;
        bs.use_sheet = p.use_sheet;
        bs.kill_lo_ms = p.kill_lo_ms;
        bs.kill_hi_ms = p.kill_hi_ms;
        bs.killtail_enabled = (p.flags & kTickKillTail) != 0u;

        const bool prematch_done = (sync_flags_ & kSyncPrematchDone) != 0u;
        const bool game_ended = (sync_flags_ & kSyncGameEnded) != 0u;
        const bool teambased = (sync_flags_ & kSyncTeamBased) != 0u;

        const bool flashed = (p.flags & kTickFlashed) != 0u;
        const bool thermal_ok = (p.flags & kTickThermalOk) != 0u;
        const bool out_of_ammo = (p.flags & kTickOutOfAmmo) != 0u;
        const bool renotice_on = (p.flags & kTickRenotice) != 0u;
        const bool veg_gate = (p.flags & kTickVegGate) != 0u;
        const bool notice_on = (p.flags & kTickNotice) != 0u;
        const bool handover_on = (p.flags & kTickHandover) != 0u;
        const bool orient_split = (p.flags & kTickOrientSplit) != 0u;

        const PlayerSnap& me = snaps_[p.bot_ent];
        const bool blind = !me.active || !me.alive || !prematch_done || game_ended || flashed;

        if (blind || !bs.killtail_enabled || out_of_ammo) {
            if (bs.kill_tail.active && (out_of_ammo || flashed)) ++stats_.kill_tails_cancelled;
            bs.kill_tail.active = false;
        } else if (bs.kill_tail.active && (now < bs.kill_tail.start_ms || now >= bs.kill_tail.until_ms)) {
            bs.kill_tail.active = false;
        }

        // Per-target pass: hoist bot's unit forward/up vectors, 16:9 vertical frustum & scope state once outside loop.
        const Vec3f me_fwd = angles_to_forward(me.viewangles);
        const Vec3f me_up  = angles_to_up(me.viewangles);
        bool v_black_mask = false;
        const float base_v_half_deg = compute_vertical_half_fov_deg(
            me.ads_frac, me.ads_zoom_fov_deg, me.ads_overlay_reticle, me.ads_lens_half_deg,
            p.unfair_override, &v_black_mask);
        constexpr float kDegToRadV = 3.14159265358979323846f / 180.0f;
        const float base_tan_half_v = std::tan(base_v_half_deg * kDegToRadV);
        const float max_v_half_deg = p.unfair_override ? 40.0f : 36.0f;
        const bool bot_mag_scope =
            (me.ads_frac >= 0.80f) &&
            ((me.ads_overlay_reticle != 0u) || (me.ads_zoom_fov_deg > 0.0f && me.ads_zoom_fov_deg <= 32.0f));
        const botskill::LongRangeVisionParams lrv = p.long_range_vision_on
            ? botskill::long_range_vision_params(p.vision_game_sense, p.unfair_override)
            : botskill::LongRangeVisionParams{};
        const bool v2_on = p.human_gunplay_v2 && !p.unfair_override;
        const int prev_incumbent = bs.best_ent;
        const bool busy_in_duel =
            v2_on && (prev_incumbent >= 0 && prev_incumbent < kMaxEnts) &&
            bs.contacts[prev_incumbent].admitted && (bs.contacts[prev_incumbent].no_trace_time == 0);

        constexpr int kLodMaxRaysPerBotTick = 20;
        constexpr float kLodTierADistSq = 900.0f * 900.0f;
        constexpr float kLodTierBDistSq = 2200.0f * 2200.0f;
        constexpr float kLodHumanDistSq = 1500.0f * 1500.0f;
        bool lod_active = false;
        if (p.scale_lod >= 2) {
            lod_active = true;
        } else if (p.scale_lod == 1) {
            int active_n = 0;
            for (int a = 0; a < kMaxEnts; ++a) {
                if (snaps_[a].active) ++active_n;
            }
            lod_active = (active_n > 24);
        }
        std::array<int, kMaxEnts> scan_order{};
        if (!lod_active) {
            for (int i = 0; i < kMaxEnts; ++i) scan_order[i] = i;
        } else {
            ++bs.lod_tick_seq;
            const std::int32_t loud_win_pre =
                v2_on ? 550 : (p.long_range_vision_on ? kLoudRevealWindowMs : kMuzzleFlashWindowMs);
            int hi_n = 0;
            int lo_n = 0;
            std::array<int, kMaxEnts> lo_slots{};
            const int cur = static_cast<int>(bs.scan_cursor) % kMaxEnts;
            for (int k = 0; k < kMaxEnts; ++k) {
                const int idx = (cur + k) % kMaxEnts;
                const auto& cs = bs.contacts[idx];
                const PlayerSnap& ts = snaps_[idx];
                bool prio = cs.pending || (!cs.admitted && cs.partial_seen_ms > 0) ||
                            (cs.admitted && cs.no_trace_time <= 400) ||
                            (idx == bs.best_ent) ||
                            (idx == bs.recent_attacker_ent && now >= bs.recent_dmg_ms &&
                             (now - bs.recent_dmg_ms) <= kDamageFastTrackMs) ||
                            (last_loud_shot_ms_[idx] > 0 && now >= last_loud_shot_ms_[idx] &&
                             (now - last_loud_shot_ms_[idx]) <= loud_win_pre);
                if (!prio && !blind && ts.active && ts.alive && ts.session_state == 0) {
                    const float dsq = v3_dist_sq(me.origin, ts.origin);
                    if (dsq <= kLodTierADistSq || (ts.is_human && dsq <= kLodHumanDistSq)) {
                        prio = true;
                    } else if (me.ads_frac >= 0.50f &&
                               cone_dot_fwd(Vec3f{ts.origin.x, ts.origin.y, ts.origin.z + 42.0f}, me.eye, me_fwd) >= 0.965f) {
                        prio = true;
                    }
                }
                if (prio) {
                    scan_order[hi_n++] = idx;
                } else {
                    lo_slots[lo_n++] = idx;
                }
            }
            for (int k = 0; k < lo_n; ++k) scan_order[hi_n + k] = lo_slots[k];
        }

        int bot_rays_used = 0;
        int first_capped_slot = -1;
        auto run_ray_detail = [&](const Vec3f& eye, const Vec3f& pt, int ignore_ent, int target_ent) -> RayEvalDetail {
            ++bot_rays_used;
            return eval_ray_counted_detail(eye, pt, ignore_ent, target_ent, now, veg_gate, thermal_ok, false, cb);
        };
        auto run_ray = [&](const Vec3f& eye, const Vec3f& pt, int ignore_ent, int target_ent) -> RayQuality {
            return run_ray_detail(eye, pt, ignore_ent, target_ent).quality;
        };

        std::array<std::uint32_t, kMaxEnts> tick_vis_flags{};
        std::array<int, kMaxEnts> tick_rank{};
        for (int oi = 0; oi < kMaxEnts; ++oi) {
            const int j = scan_order[oi];
            auto& c = bs.contacts[j];
            const PlayerSnap& tgt = snaps_[j];

            if (j == p.bot_ent || !tgt.active || (teambased && tgt.team == me.team && me.team != 0)) {
                c = ContactState{};
                continue;
            }
            if ((c.pending || c.admitted || c.orient_admitted || c.partial_seen_ms > 0) && c.subject_spawn_seq != spawn_seq_[j]) {
                c = ContactState{};
            }

            bool visible_now = false;
            bool degraded_now = false;
            bool low_grass_only = false;
            bool head_only_far = false;
            bool head_only_peek = false;
            bool lower_body_clear = false;
            bool lod_skipped = false;
            int vis_bone = kBoneSpineUpper;
            Vec3f vis_point{};
            float dist_sq = 0.0f;
            float dot = -1.0f;
            float eff_fov = p.fov_cos;
            const std::int32_t loud_win =
                v2_on ? 550 : (p.long_range_vision_on ? kLoudRevealWindowMs : kMuzzleFlashWindowMs);
            const bool tgt_loud =
                (last_loud_shot_ms_[j] > 0) &&
                (now >= last_loud_shot_ms_[j]) &&
                ((now - last_loud_shot_ms_[j]) <= loud_win);
            const bool tgt_foliage_loud =
                (last_loud_shot_ms_[j] > 0) &&
                (now >= last_loud_shot_ms_[j]) &&
                ((now - last_loud_shot_ms_[j]) <= kFoliageLoudRevealMs);
#ifdef EYES_MUTANT_NO_DAMAGE_FAST_TRACK
            bool tgt_damaged_me = false;
#else
            const bool tgt_damaged_me =
                (j == bs.recent_attacker_ent) && (now >= bs.recent_dmg_ms) &&
                ((now - bs.recent_dmg_ms) <= kDamageFastTrackMs);
#endif
            const float tgt_spd_sq = tgt.velocity.x * tgt.velocity.x + tgt.velocity.y * tgt.velocity.y;
#ifdef EYES_MUTANT_WALK_COUNTS_AS_SPRINT
            const bool tgt_sprinting = (tgt_spd_sq > 160.0f * 160.0f);
#else
            const bool tgt_sprinting = ((tgt.pm_flags & botnav::hal::GameTraits::PmFlags::kSprinting) != 0u) || (tgt_spd_sq > 215.0f * 215.0f);
#endif
            const bool tgt_prone = (tgt.pm_flags & 0x1u) != 0u;
            const bool tgt_crouch = (tgt.pm_flags & 0x2u) != 0u;

            if (!blind && tgt.alive && tgt.session_state == 0) {
                dist_sq = v3_dist_sq(me.origin, tgt.origin);
                eff_fov = compute_effective_fov(
                    p.fov_cos, dist_sq, notice_on, p.near_r, p.near_dot,
                    me.ads_frac, me.ads_zoom_fov_deg, me.ads_overlay_reticle, me.ads_lens_half_deg);
                // Wasteland: smooth center-cone narrowing past cone_narrow_start_u (no hard 66 m cliff!).
                if (p.long_range_vision_on && !p.unfair_override && !bot_mag_scope && !tgt_loud && !tgt_damaged_me && !c.admitted &&
                    dist_sq > lrv.cone_narrow_start_u * lrv.cone_narrow_start_u) {
                    const float d_u_cone = std::sqrt(dist_sq);
                    const float cone_t = std::clamp((d_u_cone - lrv.cone_narrow_start_u) / 600.0f, 0.0f, 1.0f);
                    constexpr float kNarrowConeRad = 13.5f * (3.14159265358979323846f / 180.0f);
                    const float cur_rad = std::acos(std::clamp(eff_fov, -1.0f, 1.0f));
                    if (cur_rad > kNarrowConeRad) {
                        const float narrowed_cos = std::cos(cur_rad + (kNarrowConeRad - cur_rad) * cone_t);
                        if (narrowed_cos > eff_fov) eff_fov = narrowed_cos;
                    }
                }
                const float head_dz = tgt_prone ? 18.0f : (tgt_crouch ? 44.0f : 56.0f);
                const float dx_t = tgt.origin.x - me.eye.x;
                const float dy_t = tgt.origin.y - me.eye.y;
                const float z_lo_rel = (tgt.origin.z + 8.0f) - me.eye.z;
                const float z_hi_rel = (tgt.origin.z + head_dz) - me.eye.z;
                const float dot_orig = cone_dot_fwd(tgt.origin, me.eye, me_fwd);
                const float dot_head = cone_dot_fwd(Vec3f{tgt.origin.x, tgt.origin.y, tgt.origin.z + head_dz}, me.eye, me_fwd);
                dot = std::max(dot_orig, dot_head);
                {
                    // Exact closest point on vertical body span [origin.z+8, origin.z+head_dz] to aim ray
                    // (fixes close-range scoped sniper aimed at chest when both feet & head poke out of lens).
                    const float hor_fwd = dx_t * me_fwd.x + dy_t * me_fwd.y;
                    if (hor_fwd > 1e-4f) {
                        const float r2_xy = dx_t * dx_t + dy_t * dy_t;
                        const float z_opt_rel = std::clamp((me_fwd.z * r2_xy) / hor_fwd, z_lo_rel, z_hi_rel);
                        const float dot_span = cone_dot_fwd(
                            Vec3f{tgt.origin.x, tgt.origin.y, me.eye.z + z_opt_rel}, me.eye, me_fwd);
                        if (dot_span > dot) dot = dot_span;
                    }
                }

                bool vertical_ok = true;
#ifdef EYES_MUTANT_VERTICAL_FOV_CIRCULAR
                (void)me_up;
                (void)base_v_half_deg;
                (void)base_tan_half_v;
                (void)max_v_half_deg;
                (void)v_black_mask;
#else
                {
                    float eff_tan_v = base_tan_half_v;
                    const float v_near_r = (p.vert_near_r > 0.0f) ? p.vert_near_r : 0.0f;
                    if (!v_black_mask && v_near_r > 0.0f && dist_sq < v_near_r * v_near_r) {
                        const float d_pb = std::sqrt(std::max(0.0f, dist_sq));
                        const float pb_t = std::clamp((v_near_r - d_pb) / 60.0f, 0.0f, 1.0f);
                        const float eff_v_deg = std::min(max_v_half_deg, base_v_half_deg + pb_t * 8.0f);
                        eff_tan_v = std::tan(eff_v_deg * kDegToRadV);
                    }
                    auto pt_in_v_rel = [&](float dz_rel) noexcept -> bool {
                        const float fp = dx_t * me_fwd.x + dy_t * me_fwd.y + dz_rel * me_fwd.z;
                        if (!(fp > 0.0f)) return false;
                        const float up = dx_t * me_up.x + dy_t * me_up.y + dz_rel * me_up.z;
                        return std::fabs(up) <= fp * eff_tan_v;
                    };
                    bool span_in_v = pt_in_v_rel(z_lo_rel) || pt_in_v_rel(z_hi_rel);
                    if (!span_in_v && std::fabs(me_up.z) > 1e-4f) {
                        const float z_zero = -(dx_t * me_up.x + dy_t * me_up.y) / me_up.z;
                        if (z_zero >= z_lo_rel && z_zero <= z_hi_rel) {
                            span_in_v = pt_in_v_rel(z_zero);
                        }
                    }
#ifdef EYES_MUTANT_VERTICAL_FOV_SKIPS_ADMITTED
                    vertical_ok = c.admitted || span_in_v;
#else
                    vertical_ok = span_in_v;
#endif
                }
#endif

                if (dot >= eff_fov && vertical_ok) {
                    int lod_tier = 0;
                    if (lod_active) {
                        const bool tier_a =
                            (dist_sq <= kLodTierADistSq) ||
                            c.pending || (!c.admitted && c.partial_seen_ms > 0) ||
                            (c.admitted && c.no_trace_time <= 400) ||
                            (j == bs.best_ent) || tgt_damaged_me || tgt_loud ||
                            (tgt_foliage_loud && c.sight_t > 0) ||
                            (me.ads_frac >= 0.50f && dot >= 0.965f) ||
                            (tgt.is_human && dist_sq <= kLodHumanDistSq);
                        lod_tier = tier_a ? 0 : ((dist_sq <= kLodTierBDistSq) ? 1 : 2);
                        if (lod_tier == 1 && (((bs.lod_tick_seq + static_cast<std::uint32_t>(j)) & 1u) != 0u)) {
                            lod_skipped = true;
                        } else if (lod_tier == 2 && (((bs.lod_tick_seq + static_cast<std::uint32_t>(j)) & 3u) != 0u)) {
                            lod_skipped = true;
                        }
                        if (!lod_skipped && bot_rays_used >= kLodMaxRaysPerBotTick) {
                            lod_skipped = true;
                            if (first_capped_slot < 0) first_capped_slot = j;
                        }
                    }

                    if (!lod_skipped) {
                        ensure_bones(j, now, cb);
                        const auto& bones = snaps_[j].bone_pos;
                        const bool foliage_exempt =
                            p.unfair_override || thermal_ok || tgt_foliage_loud || tgt_sprinting || tgt_damaged_me ||
                            (dist_sq <= kFoliagePointBlankU * kFoliagePointBlankU);
                        int thin_deg_rays = 0;
                        int best_thin_bone = -1;
                        float best_thin_span_u = 1e30f;
                        int non_break_deg_rays = 0;
                        int best_non_break_bone = -1;
                        float best_non_break_span_u = 1e30f;
                        int all_deg_rays = 0;
                        int first_deg_bone = -1;
                        bool spine_checked = false;
                        RayQuality spine_q = RayQuality::Blocked;

                        int bone_ord[kNumCoreBones] = {kBoneSpineUpper, kBoneHead, kBoneMainRoot};
                        if (lod_tier == 0 && p.use_sheet && (p.head_aim_pct > 0 || p.lower_aim_pct > 0)) {
                            const std::uint32_t bhash =
                                (static_cast<std::uint32_t>(p.bot_ent) * 2654435761u) ^
                                (static_cast<std::uint32_t>(j) * 2246822519u) ^
                                (static_cast<std::uint32_t>(spawn_seq_[j]) * 3266489917u);
                            botskill::aim_bone_order(p.head_aim_pct, p.lower_aim_pct, bhash, bone_ord);
                        }
                        const int max_bones = (lod_active && lod_tier > 0) ? 1 : kNumCoreBones;
                        for (int k = 0; k < max_bones; ++k) {
                            if (lod_active && bot_rays_used >= kLodMaxRaysPerBotTick) {
                                if (first_capped_slot < 0) first_capped_slot = j;
                                lod_skipped = true;
                                break;
                            }
                            const int bi = bone_ord[k];
                            const RayEvalDetail rd = run_ray_detail(me.eye, bones[bi], p.bot_ent, j);
                            const RayQuality rq = rd.quality;
                            if (bi == kBoneSpineUpper) {
                                spine_checked = true;
                                spine_q = rq;
                            }
                            if (rq == RayQuality::Clear) {
                                visible_now = true;
                                degraded_now = false;
                                vis_bone = bi;
                                vis_point = bones[bi];
                                break;
                            }
                            if (rq == RayQuality::Degraded) {
                                if (first_deg_bone < 0) first_deg_bone = bi;
                                ++all_deg_rays;
#ifdef EYES_MUTANT_NO_FOLIAGE_DEPTH_BLOCK
                                const bool bone_thick = false;
                                const bool bone_admitted_break = false;
#else
                                const bool bone_thick =
                                    (rd.foliage_span_u >= kFoliageOpaqueSpanU) ||
                                    (rd.near_eye_span_u >= kNearEyeFoliageOpaqueSpanU);
                                const bool bone_admitted_break =
                                    (rd.foliage_span_u >= kFoliageAdmittedBreakSpanU) ||
                                    (rd.near_eye_span_u >= kNearEyeFoliageOpaqueSpanU);
#endif
                                if (!bone_thick) {
                                    ++thin_deg_rays;
                                    if (best_thin_bone < 0 || rd.foliage_span_u < best_thin_span_u) {
                                        best_thin_bone = bi;
                                        best_thin_span_u = rd.foliage_span_u;
                                    }
                                }
                                if (!bone_admitted_break) {
                                    ++non_break_deg_rays;
                                    if (best_non_break_bone < 0 || rd.foliage_span_u < best_non_break_span_u) {
                                        best_non_break_bone = bi;
                                        best_non_break_span_u = rd.foliage_span_u;
                                    }
                                }
                            }
                        }

                        // Select effective degraded ray count & aim bone (preferring thinnest foliage span).
                        int eff_deg_rays = 0;
                        int eff_deg_bone = -1;
                        if (foliage_exempt) {
                            eff_deg_rays = all_deg_rays;
                            eff_deg_bone = (best_thin_bone >= 0) ? best_thin_bone
                                         : ((best_non_break_bone >= 0) ? best_non_break_bone : first_deg_bone);
                        } else if (c.admitted) {
                            eff_deg_rays = non_break_deg_rays;
                            eff_deg_bone = (best_thin_bone >= 0) ? best_thin_bone : best_non_break_bone;
                        } else {
                            eff_deg_rays = thin_deg_rays;
                            eff_deg_bone = best_thin_bone;
                        }

                        // Wasteland: close "1 lucky pelvis sliver = 0 bush penalty" loophole
                        // past 400 u ONLY when vis_bone == kBoneMainRoot (never penalize a clear exposed head above a bush!).
                        if (visible_now && !degraded_now && !p.unfair_override && !thermal_ok &&
                            dist_sq > kPelvisLoopholeMinDistSq && vis_bone == kBoneMainRoot &&
                            (!lod_active || (lod_tier == 0 && bot_rays_used < kLodMaxRaysPerBotTick))) {
                            if (!spine_checked) {
                                spine_q = run_ray(me.eye, bones[kBoneSpineUpper], p.bot_ent, j);
                                spine_checked = true;
                            }
                            if (spine_q == RayQuality::Degraded) {
                                degraded_now = true;
                            }
                        }

                        // separate shin-height grass from real head-high bushes via ONE honest
                        // upper-crown trace (me.eye -> j_head + 12 u). Prone targets (!tgt_prone == false) and real
                        // tall bushes (crown_q != Clear) keep 100% concealment. Never rescues thick-blocked rays.
#ifndef EYES_MUTANT_SHIN_GRASS_BLOCKS_CROUCH
                        if (p.long_range_vision_on && !p.unfair_override && !thermal_ok && !tgt_prone &&
                            ((!visible_now && eff_deg_rays > 0) || (visible_now && degraded_now)) &&
                            (dist_sq > lrv.foliage_block_dist_u * lrv.foliage_block_dist_u ||
                             dist_sq > lrv.cone_narrow_start_u * lrv.cone_narrow_start_u) &&
                            (!lod_active || (lod_tier == 0 && bot_rays_used < kLodMaxRaysPerBotTick))) {
                            const Vec3f head_crown{
                                bones[kBoneHead].x, bones[kBoneHead].y, bones[kBoneHead].z + 12.0f};
                            const RayQuality crown_q = run_ray(me.eye, head_crown, p.bot_ent, j);
                            if (crown_q == RayQuality::Clear) {
                                low_grass_only = true;
                            }
                        }
#endif

                        // Crouch-only head_crown rescue for targets concealed behind low/mid grass whose helmet
                        // crown clears the grass top (strictly gated on tgt_crouch; never rescues standing targets
                        // behind 55-66 u wheat/reeds; works on both lod_tier 0 and 1; forces vis_bone = kBoneHead).
                        bool crown_rescued = false;
                        if (!visible_now && !foliage_exempt && tgt_crouch && eff_deg_rays == 0 && all_deg_rays > 0 &&
                            (!lod_active || bot_rays_used < kLodMaxRaysPerBotTick)) {
                            const float crown_z = std::min(bones[kBoneHead].z + 10.0f, tgt.origin.z + 49.0f);
                            const Vec3f head_crown{bones[kBoneHead].x, bones[kBoneHead].y, crown_z};
                            const RayEvalDetail crown_d = run_ray_detail(me.eye, head_crown, p.bot_ent, j);
                            if (crown_d.quality == RayQuality::Clear) {
                                low_grass_only = true;
                                crown_rescued = true;
                            }
                        }

                        if (!visible_now && (eff_deg_rays > 0 || crown_rescued)) {
                            const bool close_enough = dist_sq <= kCloseDegradedDistSq;
#ifdef EYES_MUTANT_SKIP_1PX_DEGRADED_GATE
                            (void)close_enough;
                            const bool pass_degraded = true;
#else
                            const bool pass_degraded = (all_deg_rays >= 2) || close_enough || tgt_foliage_loud ||
                                                       tgt_damaged_me || (lod_active && lod_tier > 0);
#endif
                            // Wasteland: split first-spot concealment vs active combat (no mid-fight amnesia!).
                            bool bush_blocked = false;
                            if (p.long_range_vision_on && !p.unfair_override && !thermal_ok &&
                                dist_sq > lrv.foliage_block_dist_u * lrv.foliage_block_dist_u &&
                                !tgt_foliage_loud && !tgt_sprinting && !low_grass_only && !tgt_damaged_me) {
#ifdef EYES_MUTANT_BUSH_BLOCKS_ADMITTED_AMNESIA
                                bush_blocked = true;
#else
                                bush_blocked = !c.admitted;
#endif
                            }
                            if (pass_degraded && !bush_blocked) {
                                visible_now = true;
                                degraded_now = true;
                                vis_bone = crown_rescued ? kBoneHead : eff_deg_bone;
                                vis_point = bones[vis_bone];
                            }
                        }

                        // Wasteland: past cone_narrow_start_u, prone-silent or foliage-silent targets stay
                        // hidden from un-scoped eyes until they sprint or fire loud (standing/crouching in open stays visible!).
                        if (visible_now && p.long_range_vision_on && !p.unfair_override && !bot_mag_scope &&
                            !thermal_ok && !c.admitted && !tgt_damaged_me &&
                            dist_sq > lrv.cone_narrow_start_u * lrv.cone_narrow_start_u) {
                            const bool hide_prone = tgt_prone && !tgt_loud && !tgt_sprinting;
                            const bool hide_foliage = (degraded_now && !low_grass_only) && !tgt_foliage_loud && !tgt_sprinting;
                            if (hide_prone || hide_foliage) {
                                visible_now = false;
                            }
                        }

                        // Head-only exposure check: on head-aim rolls where head was traced before chest,
                        // test j_spineupper beyond 600 u (or at any range when bots_human_gunplay_v2 is active)
                        // before classifying as head-only cover peek.
                        constexpr float kHeadOnlyDistSq =
                            botskill::kHeadOnlyNoticeMinDistU * botskill::kHeadOnlyNoticeMinDistU;
                        if (visible_now && vis_bone == kBoneHead && !p.unfair_override &&
                            ((p.head_only_notice_mult > 1.001f && dist_sq > kHeadOnlyDistSq) || v2_on) &&
                            (!lod_active || (lod_tier == 0 && bot_rays_used < kLodMaxRaysPerBotTick))) {
                            if (!spine_checked) {
                                spine_q = run_ray(me.eye, bones[kBoneSpineUpper], p.bot_ent, j);
                                spine_checked = true;
                            }
                            const bool head_blocked_chest = (spine_q == RayQuality::Blocked);
                            if (p.head_only_notice_mult > 1.001f && dist_sq > kHeadOnlyDistSq) {
                                head_only_far = head_blocked_chest;
                            }
                            if (v2_on) {
                                head_only_peek = head_blocked_chest;
                            }
                        }
                        // Mid-torso sill clearance trace (10.5 u standing /
                        // -5.5 u crouched below j_spineupper) gives a clean safety margin below the -5 u / -2.5 u sternum
                        // shift while allowing waist-high barrels/cars (12-16 u down) to aim mid-chest cleanly!
                        if (v2_on && visible_now && !tgt_prone &&
                            (!lod_active || (lod_tier == 0 && bot_rays_used < kLodMaxRaysPerBotTick))) {
                            if (vis_bone == kBoneMainRoot) {
                                lower_body_clear = true;
                            } else if (vis_bone == kBoneSpineUpper) {
#ifdef EYES_MUTANT_SILL_USES_PELVIS_20U
                                const Vec3f sill_pt = bones[kBoneMainRoot];
#else
                                const float sill_drop = tgt_crouch ? 5.5f : 10.5f;
                                const Vec3f sill_pt{
                                    bones[kBoneSpineUpper].x, bones[kBoneSpineUpper].y,
                                    bones[kBoneSpineUpper].z - sill_drop};
#endif
                                const RayQuality sill_q = run_ray(me.eye, sill_pt, p.bot_ent, j);
                                lower_body_clear = (sill_q != RayQuality::Blocked);
                            }
                        }
                    }
                }
            }

            if (visible_now) {
                if (!c.pending && !c.admitted) {
                    if (c.partial_seen_ms > 0 && c.subject_spawn_seq == spawn_seq_[j]) {
                        c.pending = true;
                        c.trace_time_ms = now;
                        if (dot > c.acq_dot) c.acq_dot = dot;
                        if (!c.pre_orient_dot_locked && dot > c.pre_orient_best_dot) c.pre_orient_best_dot = dot;
                    } else {
                        c = ContactState{};
                        c.pending = true;
                        c.subject_spawn_seq = spawn_seq_[j];
                        c.first_seen_ms = now;
                        c.last_vis_tick_ms = now;
                        c.trace_time_ms = now;
                        c.acq_dot = dot;
                        c.initial_acq_dot = dot;
                        c.pre_orient_best_dot = dot;
                        c.pre_orient_dot_locked = false;
                        if (p.use_sheet && p.wait_spread_pct > 0) {
                            const std::uint32_t wh =
                                (static_cast<std::uint32_t>(p.bot_ent) * 2654435761u) ^
                                (static_cast<std::uint32_t>(j) * 2246822519u) ^
                                (static_cast<std::uint32_t>(now) * 3266489917u) ^
                                (++wait_jitter_seq_ * 668265263u);
                            c.wait_mult = botskill::roll_wait_mult(p.wait_spread_pct, p.slow_chance_pct, wh);
                        }
                    }
                } else if (c.admitted && c.no_trace_time > 0 && c.reacquire_t == 0) {
                    c.reacquire_t = now;
                    c.renotice_scale = (c.kept_trace_ms > 0) ? 0.5f : 0.75f;
                    c.pending = true;
                    c.acq_dot = dot;
                    c.initial_acq_dot = dot;
                    c.pre_orient_best_dot = dot;
                    c.pre_orient_dot_locked = false;
                    if (p.use_sheet && p.wait_spread_pct > 0) {
                        const std::uint32_t wh =
                            (static_cast<std::uint32_t>(p.bot_ent) * 2654435761u) ^
                            (static_cast<std::uint32_t>(j) * 2246822519u) ^
                            (static_cast<std::uint32_t>(now) * 3266489917u) ^
                            (++wait_jitter_seq_ * 668265263u);
                        c.wait_mult = botskill::roll_wait_mult(p.wait_spread_pct, p.slow_chance_pct, wh);
                    } else {
                        c.wait_mult = 1.0f;
                    }
                } else if (c.pending && (!c.admitted || c.reacquire_t > 0)) {
                    // Continuously update best (closest-to-center) acq_dot while pending so walking straight
                    // across the bot's crosshair notices promptly instead of staying stuck at outer-edge wait.
                    if (dot > c.acq_dot) c.acq_dot = dot;
                    if (!c.pre_orient_dot_locked && dot > c.pre_orient_best_dot) c.pre_orient_best_dot = dot;
                }
                bool tgt_expected = false;
                if (v2_on) {
                    const Vec3f to_tgt = v3_norm(v3_sub(vis_point, me.eye));
                    constexpr float kExpectConeCos = 0.8660254f;  // cos(30 deg)
                    if (p.has_ready_focus &&
                        v3_dot(to_tgt, v3_norm(v3_sub(p.ready_focus_pt, me.eye))) >= kExpectConeCos) {
                        tgt_expected = true;
                    }
                    const int n_cues = std::clamp(p.cue_count, 0, 4);
                    for (int ci = 0; !tgt_expected && ci < n_cues; ++ci) {
                        if (v3_dot(to_tgt, v3_norm(v3_sub(p.cue_pts[ci], me.eye))) >= kExpectConeCos) {
                            tgt_expected = true;
                        }
                    }
                }
                const bool busy_on_other = busy_in_duel && (j != prev_incumbent);
                if (!c.admitted) {
                    std::int32_t dt_add = 0;
                    if (c.unseen_since_ms != 0) {
                        dt_add = std::clamp(now - c.last_vis_tick_ms, 0, lod_active ? 50 : 100);
                        c.unseen_since_ms = 0;
                    } else if (now > c.last_vis_tick_ms) {
                        dt_add = (now - c.last_vis_tick_ms);
                        if (lod_active && dt_add > 50) dt_add = 50;
                    }
                    if (dt_add > 0 && busy_on_other && !tgt_expected && !tgt_damaged_me) {
#ifndef EYES_MUTANT_V2_BUSY_FULL_PERIPH
                        constexpr float kInner12Dot = 0.9781476f;  // cos(12 deg)
                        constexpr float kInner15Dot = 0.9659258f;  // cos(15 deg)
                        if (dot < kInner12Dot) {
                            const float edge_cos = std::min(eff_fov, kInner15Dot - 0.01f);
                            float rate = 1.0f;
                            if (dot >= kInner15Dot) {
                                const float t12 = std::clamp((kInner12Dot - dot) / (kInner12Dot - kInner15Dot), 0.0f, 1.0f);
                                rate = 1.0f + (p.v2_busy_inner_rate - 1.0f) * t12;
                            } else {
                                const float t15 = std::clamp((kInner15Dot - dot) / (kInner15Dot - edge_cos), 0.0f, 1.0f);
                                rate = p.v2_busy_inner_rate + (p.v2_busy_edge_rate - p.v2_busy_inner_rate) * t15;
                            }
                            const std::int32_t scaled = static_cast<std::int32_t>(static_cast<float>(dt_add) * rate + 0.5f);
                            dt_add = (scaled >= 1) ? scaled : 1;  // never hard-blind!
                        }
#endif
                    }
                    c.partial_seen_ms += dt_add;
                    c.last_vis_tick_ms = now;
                }

                // Wasteland: classify Ready/Alert FIRST and discount base init_react_ms BEFORE
                // applying distance, peripheral, stillness, and foliage vision taxes (never erase vision taxes!).
                botskill::ReadinessState readiness = botskill::ReadinessState::kSurprised;
                if (p.use_sheet && p.ready_rule_on && p.ready_react_ms > 0) {
#ifdef SKILL_MUTANT_READY_WITHOUT_REASON
                    const bool has_reason = true;
#else
                    const bool has_reason = p.has_ready_focus;
#endif
#ifdef SKILL_MUTANT_READY_WITHOUT_GUN_UP
                    const float eff_ads = 1.0f;
#else
                    const float eff_ads = me.ads_frac;
#endif
#ifdef SKILL_MUTANT_READY_ON_FLANK
                    const bool gun_ready_m = (eff_ads >= botskill::kReadyMinAdsFrac) || p.ready_hipfire_steady ||
                                             (p.ready_jump_peek_focused && !p.ready_calm_feet);
                    if (has_reason && gun_ready_m) {
                        readiness = botskill::ReadinessState::kFullReady;
                    } else if (has_reason && p.ready_raising_or_turning) {
                        readiness = botskill::ReadinessState::kAlert;
                    }
#else
                    bool looking_at_focus = false;
                    if (has_reason) {
                        constexpr float kRad2Deg = 180.0f / 3.14159265358979323846f;
                        const Vec3f df = v3_sub(p.ready_focus_pt, me.eye);
                        const float fxy = std::sqrt(df.x * df.x + df.y * df.y);
                        const float lxy = std::sqrt(me_fwd.x * me_fwd.x + me_fwd.y * me_fwd.y);
                        if (fxy >= 1.0f && lxy >= 1e-4f) {
                            const float look_yaw = std::atan2(me_fwd.y, me_fwd.x) * kRad2Deg;
                            const float look_pitch = std::atan2(me_fwd.z, lxy) * kRad2Deg;
                            const float focus_yaw = std::atan2(df.y, df.x) * kRad2Deg;
                            const float focus_pitch = std::atan2(df.z, fxy) * kRad2Deg;
                            const float dyaw = std::fabs(botskill::detail::wrap_deg_180(focus_yaw - look_yaw));
                            const float dpitch = std::fabs(focus_pitch - look_pitch);
                            looking_at_focus = (dyaw <= botskill::kReadyMaxYawDeg) &&
                                               (dpitch <= botskill::kReadyMaxPitchDeg);
                        }
                    }
                    readiness = botskill::classify_readiness_pts(
                        me.eye.x, me.eye.y, me.eye.z,
                        p.ready_focus_pt.x, p.ready_focus_pt.y, p.ready_focus_pt.z,
                        vis_point.x, vis_point.y, vis_point.z,
                        has_reason && looking_at_focus, eff_ads,
                        p.ready_hipfire_steady, p.ready_jump_peek_focused,
                        p.ready_raising_or_turning, p.ready_calm_feet);
#endif
                    if (p.ready_max_level == 0u) {
                        readiness = botskill::ReadinessState::kSurprised;
                    } else if (p.ready_max_level == 1u && readiness == botskill::ReadinessState::kFullReady) {
                        readiness = botskill::ReadinessState::kAlert;
                    }
                }
#ifdef EYES_MUTANT_V2_DMG_FORGETS_HIT_ANGLE
                const bool dmg_unexpected_offaxis = v2_on && tgt_damaged_me && (dot < 0.9063078f);  // > 25 deg
#else
                const bool dmg_unexpected_offaxis =
                    v2_on && tgt_damaged_me && (bs.recent_dmg_offaxis || (dot < 0.9063078f));  // > 25 deg at hit or now
#endif
                if (tgt_damaged_me) {
                    if (dmg_unexpected_offaxis) {
                        if (readiness == botskill::ReadinessState::kSurprised) {
                            readiness = botskill::ReadinessState::kAlert;
                        }
                    } else {
                        readiness = botskill::ReadinessState::kFullReady;
                    }
                }
                auto apply_readiness_wait = [&](std::int32_t w) noexcept -> std::int32_t {
                    const std::int32_t startle_cap =
                        (p.use_sheet && p.ready_rule_on && p.startle_panic_surp_ms > 0 && p.startle_panic_surp_ms < w)
                            ? p.startle_panic_surp_ms
                            : w;
                    if (readiness == botskill::ReadinessState::kFullReady) {
                        return (p.ready_react_ms < w) ? p.ready_react_ms : w;
                    }
#ifndef EYES_MUTANT_READY_IGNORES_ALERT_HALFSTEP
                    if (readiness == botskill::ReadinessState::kAlert && p.ready_react_ms < w) {
                        const std::int32_t alert_w = (w + p.ready_react_ms) / 2;
                        return (startle_cap < alert_w) ? startle_cap : alert_w;
                    }
#endif
                    return startle_cap;
                };

                std::int32_t base_init_ms = p.init_react_ms;
#ifndef EYES_MUTANT_READY_ERASES_VISION_TAXES
                base_init_ms = apply_readiness_wait(base_init_ms);
#endif
#ifdef SKILL_MUTANT_LIMITS_BEFORE_CUTS
                // Broken copy: applies speed limits before close-range/re-notice cuts so those cuts slip under!
                base_init_ms = botskill::limited_wait_ms(p.speed_limits, base_init_ms, false);
#endif
                // Reaction-Time Polish v2.2: gate close-range near_share by readiness
                // (100% Surprised, 50% Alert, 0% Full Ready; bots_skill_sheet==0 stays bit-identical).
                std::int32_t eff_near_share = p.near_share;
#ifndef EYES_MUTANT_CLOSE_SPEEDUP_DOUBLEDIPS_READY
                if (p.use_sheet && p.ready_rule_on) {
                    if (readiness == botskill::ReadinessState::kFullReady) {
                        eff_near_share = 0;
                    } else if (readiness == botskill::ReadinessState::kAlert) {
                        eff_near_share = p.near_share / 2;
                    }
                }
#endif
                std::int32_t floor_ms = compute_notice_floor(
                    base_init_ms, dist_sq, c.acq_dot,
                    notice_on, handover_on, p.near_r, p.react_pct, eff_near_share);
                // Smooth foveal relief for dead-center (4..12 deg) non-prone, non-foliage sightings.
                float foveal_relief = 0.0f;
                if (v2_on && !dmg_unexpected_offaxis && !busy_on_other && !tgt_prone &&
                    !(degraded_now && !low_grass_only)) {
                    constexpr float kFovealOuterCos = 0.9781476f;  // cos(12 deg)
                    constexpr float kFovealInnerCos = 0.9975641f;  // cos(4 deg)
                    const float foveal_01 = std::clamp(
                        (c.pre_orient_best_dot - kFovealOuterCos) / (kFovealInnerCos - kFovealOuterCos),
                        0.0f, 1.0f);
                    const float ads_boost = (!bot_mag_scope && me.ads_frac >= 0.50f) ? 0.15f : 0.0f;
                    foveal_relief = std::clamp((0.45f + ads_boost) * foveal_01, 0.0f, 0.60f);
                }
                if (p.use_sheet && p.dist_slow_ms_per_1000u > 0) {
                    std::int32_t ds = botskill::eval_dist_slow_ms(dist_sq, p.dist_slow_ms_per_1000u, p.dist_slow_cap_ms);
                    if (p.long_range_vision_on && bot_mag_scope) {
                        ds = (ds + 1) / 2;
                    } else if (foveal_relief > 0.0f) {
                        ds = static_cast<std::int32_t>(static_cast<float>(ds) * (1.0f - foveal_relief) + 0.5f);
                    }
                    floor_ms += ds;
                }
                // Smooth center-to-edge peripheral slowdown (1.0x inside 0..15 deg -> edge_mult at outer FOV edge),
                // faded smoothly by screen size inside ~300 u (100 u -> 0% tax, 300 u -> 100% tax; NEVER widens FOV).
                // Believable Shooting: while busy in a duel on Target A, keep full peripheral slowdown inside 100-300 u;
                // when ADS idle on a lane, add off-axis tax past 12 deg for unexpected flanks.
                float pmult = 1.0f;
                constexpr float kInnerCenterDot = 0.9659258f;  // cos(15 deg)
                if (!p.unfair_override && p.peripheral_edge_mult > 1.001f && c.acq_dot < kInnerCenterDot) {
                    const float edge_cos = std::min(eff_fov, kInnerCenterDot - 0.01f);
                    const float pt = std::clamp((kInnerCenterDot - c.acq_dot) / (kInnerCenterDot - edge_cos), 0.0f, 1.0f);
                    const float d_u = std::sqrt(std::max(0.0f, dist_sq));
#ifndef EYES_MUTANT_V2_BUSY_FULL_PERIPH
                    const float cqc_scale = (busy_on_other && !tgt_expected)
                        ? 1.0f
                        : std::clamp((d_u - 100.0f) / 200.0f, 0.0f, 1.0f);
#else
                    const float cqc_scale = std::clamp((d_u - 100.0f) / 200.0f, 0.0f, 1.0f);
#endif
                    pmult = 1.0f + (p.peripheral_edge_mult - 1.0f) * pt * cqc_scale;
                }
                if (v2_on && !tgt_expected && !tgt_damaged_me && !busy_on_other &&
                    me.ads_frac >= 0.50f && p.v2_ads_idle_edge_tax > 0.001f) {
                    constexpr float kAdsIdleInnerDot = 0.9781476f;  // cos(12 deg)
                    if (c.acq_dot < kAdsIdleInnerDot) {
                        const float edge_cos = std::min(eff_fov, kAdsIdleInnerDot - 0.01f);
                        const float off_t = std::clamp((kAdsIdleInnerDot - c.acq_dot) / (kAdsIdleInnerDot - edge_cos), 0.0f, 1.0f);
                        pmult *= (1.0f + p.v2_ads_idle_edge_tax * off_t);
                    }
                }
                // Wasteland: stillness & posture concealment past 1000 u (Game-Sense scaled;
                // magnified scope <= 32 deg halves extra stillness drag; attacker actively damaging THIS bot is exempt).
                float still_mult = 1.0f;
                bool passive_conceal_dmg_exempt = false;
#ifndef EYES_MUTANT_SILENCED_DMG_KEEPS_PASSIVE_TAX
                passive_conceal_dmg_exempt = tgt_damaged_me;
#endif
                if (p.long_range_vision_on && !p.unfair_override && dist_sq > 1000.0f * 1000.0f &&
                    !tgt_sprinting && !tgt_loud && !passive_conceal_dmg_exempt) {
                    const float d_u = std::sqrt(dist_sq);
                    const float st_t = std::clamp((d_u - 1000.0f) / 1500.0f, 0.0f, 1.0f);
                    if (tgt_prone && tgt_spd_sq < 40.0f * 40.0f) {
                        still_mult = lrv.prone_near_mult + (lrv.prone_far_mult - lrv.prone_near_mult) * st_t;
                    } else if (tgt_spd_sq < 40.0f * 40.0f || tgt_crouch || tgt_prone) {
                        still_mult = lrv.still_near_mult + (lrv.still_far_mult - lrv.still_near_mult) * st_t;
                    } else if (d_u > 1500.0f) {
                        const float wk_t = std::clamp((d_u - 1500.0f) / 1000.0f, 0.0f, 1.0f);
                        still_mult = 1.0f + (lrv.slow_walk_mult - 1.0f) * wk_t;
                    }
                    if (bot_mag_scope) {
                        still_mult = 1.0f + 0.5f * (still_mult - 1.0f);
                    } else if (foveal_relief > 0.0f && still_mult > 1.0f) {
                        still_mult = 1.0f + (still_mult - 1.0f) * (1.0f - foveal_relief);
                    }
                }
                // Head-only exposure tax beyond 600 u (chest blocked, only head visible; Unfair exempt;
                // FullReady/Alert indoor <25 m windows stay snappy).
                float head_mult = 1.0f;
                if (!p.unfair_override && head_only_far && p.head_only_notice_mult > 1.001f &&
                    (readiness == botskill::ReadinessState::kSurprised || dist_sq > 1000.0f * 1000.0f)) {
                    head_mult = p.head_only_notice_mult;
                    if (foveal_relief > 0.0f && head_mult > 1.0f) {
                        head_mult = 1.0f + (head_mult - 1.0f) * (1.0f - foveal_relief);
                    }
                }
                float deg_m = 1.0f;
                if (degraded_now) {
                    deg_m = p.long_range_vision_on ? lrv.degraded_notice_mult : kDegradedNoticeMult;
                    if (low_grass_only && deg_m > 1.25f) deg_m = 1.25f;
                }
                // cap stacked slowdown product (pmult * still_mult * head_only_mult * deg_m) by tier:
                // <=2.80 (Rookie-Regular), <=2.20 (Veteran-Elite), <=1.80 (Legend/Unc).
                float combined_mult = pmult * still_mult * head_mult * deg_m;
                if (combined_mult > 1.001f) {
#ifndef EYES_MUTANT_UNCAPPED_SLOWDOWN_STACK
                    if (!p.unfair_override) {
                        const float mult_cap = (p.vision_game_sense >= 88.0f) ? 1.80f
                                             : ((p.vision_game_sense >= 60.0f) ? 2.20f : 2.80f);
                        if (combined_mult > mult_cap) combined_mult = mult_cap;
                    }
#endif
                    floor_ms = static_cast<std::int32_t>(static_cast<float>(floor_ms) * combined_mult + 0.5f);
                }
                // Smooth long-range recognition ramp past cone_narrow_start_u (non-scoped, non-loud-firing, not actively damaging ME),
                // scaled by readiness: 0.25x kFullReady (<=375 ms), 0.55x kAlert (<=825 ms), 1.00x kSurprised.
                if (p.long_range_vision_on && !p.unfair_override && !bot_mag_scope && !tgt_loud &&
                    !passive_conceal_dmg_exempt &&
                    dist_sq > lrv.cone_narrow_start_u * lrv.cone_narrow_start_u) {
                    const float d_u = std::sqrt(dist_sq);
                    const float cone_t = std::clamp((d_u - lrv.cone_narrow_start_u) / 1000.0f, 0.0f, 1.0f);
#ifdef EYES_MUTANT_FLAT_1500MS_READY_RAMP
                    const float ready_ramp_scale = 1.0f;
#else
                    const float ready_ramp_scale =
                        (readiness == botskill::ReadinessState::kFullReady) ? 0.25f :
                        ((readiness == botskill::ReadinessState::kAlert) ? 0.55f : 1.00f);
#endif
                    floor_ms += static_cast<std::int32_t>(1500.0f * cone_t * ready_ramp_scale + 0.5f);
                }
                // Tiny stationary non-spine glimpse requires sustained exposure (matches _bot_eyes.gsc:288).
                // Difficulty v3.2: Unfair unclamped override bypasses the 150 ms glimpse floor so Unfair fires <150 ms!
#ifdef EYES_MUTANT_UNFAIR_GLIMPSE_CLAMPED_150
                const bool skip_glimpse_floor = false;
#else
                const bool skip_glimpse_floor =
                    p.unfair_override || (p.use_sheet && !p.speed_limits.on && p.init_react_ms < 150);
#endif
                if (!skip_glimpse_floor && vis_bone != kBoneSpineUpper &&
                    v3_len_sq(tgt.velocity) < 3600.0f && floor_ms < 150) {
                    floor_ms = 150;
                }

                const bool was_lost = c.admitted && (c.no_trace_time > 0 || c.reacquire_t > 0);
#ifdef EYES_MUTANT_READY_ERASES_VISION_TAXES
                std::int32_t first_wait = apply_readiness_wait(floor_ms);
#else
                std::int32_t first_wait = floor_ms;
#endif
                if (c.wait_mult != 1.0f) {
                    first_wait = static_cast<std::int32_t>(static_cast<float>(first_wait) * c.wait_mult + 0.5f);
                }
#ifndef SKILL_MUTANT_LIMITS_BEFORE_CUTS
                first_wait = botskill::limited_wait_ms(p.speed_limits, first_wait, false);
#endif
#ifndef EYES_MUTANT_V2_DMG_CAPS_350MS
                if (dmg_unexpected_offaxis) {
                    first_wait = static_cast<std::int32_t>(static_cast<float>(first_wait) * 0.70f + 0.5f);
                    first_wait = botskill::limited_wait_ms(p.speed_limits, first_wait, false);
                } else
#endif
                if (tgt_damaged_me && first_wait > kDamageFastTrackWaitMs) {
                    first_wait = kDamageFastTrackWaitMs;
                }
                bool admit_ok = c.admitted ? true : (c.partial_seen_ms >= first_wait);
                if (was_lost && renotice_on && c.reacquire_t > 0) {
                    std::int32_t re_wait = static_cast<std::int32_t>(c.renotice_scale * static_cast<float>(floor_ms));
#ifdef EYES_MUTANT_READY_ERASES_VISION_TAXES
                    re_wait = apply_readiness_wait(re_wait);
#endif
                    if (c.wait_mult != 1.0f) {
                        re_wait = static_cast<std::int32_t>(static_cast<float>(re_wait) * c.wait_mult + 0.5f);
                    }
#ifndef SKILL_MUTANT_LIMITS_BEFORE_CUTS
                    re_wait = botskill::limited_wait_ms(p.speed_limits, re_wait, true);
#endif
                    if ((now - c.reacquire_t) < re_wait) {
                        admit_ok = false;
                    }
                }

#ifdef EYES_MUTANT_RENOTICE_LEAKS_LIVE
                c.no_trace_time = 0;
                c.point = vis_point;
                c.last_seen_pos = tgt.origin;
#endif

                if (admit_ok) {
                    const bool newly = !c.admitted;
                    const bool reacquired = was_lost;

                    std::int32_t dt = (newly || reacquired) ? 0 : (now - c.trace_time_ms);
                    if (dt > 50) dt = 50;
                    if (dt < 0) dt = 0;

                    c.pending = true;
                    c.admitted = true;
                    c.orient_admitted = true;
                    c.reacquire_t = 0;
                    c.contact_pending = false;
                    c.no_trace_time = 0;
                    c.trace_time_ms = now;
                    c.dist_sq = dist_sq;
                    c.bone_idx = vis_bone;
                    c.point = vis_point;
                    c.last_seen_pos = tgt.origin;
                    c.last_seen_vel = tgt.velocity;
                    c.sight_t = now;
                    c.degraded = degraded_now;

                    float rate = 1.0f;
                    const float near_sq = p.dist_start * p.dist_start;
                    const float far_sq = p.dist_max * p.dist_max;
                    if (far_sq > 0.0f && dist_sq >= far_sq) {
                        rate = 0.0f;
                    } else if (dist_sq > near_sq && far_sq > near_sq) {
                        rate = 1.0f - (dist_sq - near_sq) / (far_sq - near_sq);
                    }
                    c.trace_time += static_cast<std::int32_t>(static_cast<float>(dt) * rate);

                    std::uint32_t vf = kVisVisible | kVisFireReady;
                    if (newly) vf |= kVisNewlyAdmitted;
                    if (reacquired) vf |= kVisReacquired;
                    if (degraded_now) vf |= kVisDegraded;
                    if (v2_on && head_only_peek) vf |= kVisHeadOnlyPeek;
                    if (v2_on && lower_body_clear) vf |= kVisLowerBodyClear;

                    int rank = 1;
                    if (dist_sq <= p.knife_dist_sq) {
                        rank = 3;
                    } else if (last_shot_ms_[j] > 0 && now >= last_shot_ms_[j] &&
                               (now - last_shot_ms_[j]) <= kFacingShotWindowMs &&
                               cone_dot(me.origin, tgt.origin, tgt.viewangles) > kFacingShotConeDot) {
                        rank = 2;
                        vf |= kVisRankFacingShot;
                    }
                    tick_vis_flags[j] = vf;
                    tick_rank[j] = rank;
                } else if (orient_split && !c.admitted) {
                    // Orient-Only admission: skill-scaled orient_turn_frac (Regular 75%, Legend ~50%, Unfair 25%),
                    // fading smoothly to immediate camera turn (0 ms) inside ~300 u ONLY when already inside real FOV.
                    const bool unfair_fast =
                        p.unfair_override || (p.use_sheet && !p.speed_limits.on && p.init_react_ms < 150);
                    float orient_frac = unfair_fast
                        ? 0.25f
                        : ((p.orient_turn_frac > 0.01f) ? p.orient_turn_frac : 0.75f);
                    if (v2_on && !unfair_fast && p.startle_panic_surp_ms == 0 &&
                        !tgt_expected && readiness != botskill::ReadinessState::kFullReady &&
                        (c.initial_acq_dot < 0.7071068f || (tgt_damaged_me && bs.recent_dmg_angle_deg > 45.0f)) &&
                        orient_frac < 0.78f) {
                        orient_frac = 0.78f;
                    }
                    const std::int32_t orient_min = unfair_fast ? 0 : ((orient_frac <= 0.55f) ? 100 : 180);
                    std::int32_t orient_floor_ms = static_cast<std::int32_t>(static_cast<float>(first_wait) * orient_frac);
                    if (orient_floor_ms < orient_min) orient_floor_ms = orient_min;
                    if (orient_floor_ms > first_wait) orient_floor_ms = first_wait;
                    std::int32_t max_orient_lead_ms = 250;
                    if (v2_on && !unfair_fast) {
                        constexpr float kLeadCenterCos = 0.9945219f;  // cos(6 deg)
                        constexpr float kLeadPeriphCos = 0.9063078f;  // cos(25 deg)
                        const float lead_t = std::clamp(
                            (kLeadCenterCos - c.pre_orient_best_dot) / (kLeadCenterCos - kLeadPeriphCos),
                            0.0f, 1.0f);
                        max_orient_lead_ms = static_cast<std::int32_t>(75.0f + 175.0f * lead_t + 0.5f);
#ifndef EYES_MUTANT_ORIENT_UNCAPPED_STARE
                        const std::int32_t min_lead_floor =
                            (first_wait > max_orient_lead_ms) ? (first_wait - max_orient_lead_ms) : 0;
                        if (orient_floor_ms < min_lead_floor) orient_floor_ms = min_lead_floor;
#endif
                    } else if (!unfair_fast && dist_sq <= 1378.0f * 1378.0f && orient_floor_ms > 750) {
                        orient_floor_ms = 750;
                    }
                    if (p.use_sheet && dist_sq < 300.0f * 300.0f) {
                        const float d_u = std::sqrt(std::max(0.0f, dist_sq));
                        const float cqc_fade = std::clamp((d_u - 100.0f) / 200.0f, 0.0f, 1.0f);
                        orient_floor_ms = static_cast<std::int32_t>(static_cast<float>(orient_floor_ms) * cqc_fade + 0.5f);
                    }
                    const bool keep_orient = v2_on && c.orient_admitted &&
                        ((first_wait - c.partial_seen_ms) <= (max_orient_lead_ms + 150));
                    if (v2_on && c.orient_admitted && !keep_orient && c.partial_seen_ms < orient_floor_ms) {
                        c.orient_admitted = false;
                    }
                    if (c.partial_seen_ms >= orient_floor_ms || keep_orient) {
                        c.pre_orient_dot_locked = true;
                        const bool newly_orient = !c.orient_admitted;
                        c.orient_admitted = true;
                        c.dist_sq = dist_sq;
                        c.bone_idx = vis_bone;
                        c.point = vis_point;
                        c.last_seen_pos = tgt.origin;
                        c.last_seen_vel = tgt.velocity;
                        c.sight_t = now;
                        c.degraded = degraded_now;

                        std::uint32_t vf = kVisVisible | kVisOrientOnly;
#ifdef EYES_MUTANT_ORIENT_FIRES_EARLY
                        // Mutant M3: prematurely sets kVisFireReady during the orient-only window!
                        vf |= kVisFireReady;
#endif
                        if (newly_orient) vf |= kVisNewlyAdmitted;
                        if (degraded_now) vf |= kVisDegraded;
                        if (v2_on && head_only_peek) vf |= kVisHeadOnlyPeek;
                        if (v2_on && lower_body_clear) vf |= kVisLowerBodyClear;

                        int rank = 1;
                        if (dist_sq <= p.knife_dist_sq) {
                            rank = 3;
                        } else if (last_shot_ms_[j] > 0 && now >= last_shot_ms_[j] &&
                                   (now - last_shot_ms_[j]) <= kFacingShotWindowMs &&
                                   cone_dot(me.origin, tgt.origin, tgt.viewangles) > kFacingShotConeDot) {
                            rank = 2;
                            vf |= kVisRankFacingShot;
                        }
                        tick_vis_flags[j] = vf;
                        tick_rank[j] = rank;
                    }
                } else if (c.admitted) {
                    // Renotice hold frame: keep last admitted point/pos/vel/trace_time frozen
                    // and continue aging no_trace_time until renotice clears.
                    c.no_trace_time = now - c.trace_time_ms;
                    if (c.no_trace_time < 0) c.no_trace_time = 0;
                    if (c.contact_pending && c.no_trace_time >= p.contact_gone_ms) {
                        c.contact_pending = false;
                        tick_vis_flags[j] |= kVisContactBreak;
                    }
                    if (c.no_trace_time > p.remember_ms) {
                        c = ContactState{};
                    }
                }
            } else if (lod_skipped) {
                // LOD cadence/cap skip: age admitted occlusion cleanly without falsely wiping pending state.
                if (c.admitted) {
                    c.no_trace_time = (now >= c.trace_time_ms) ? (now - c.trace_time_ms) : 0;
                    if (c.contact_pending && c.no_trace_time >= p.contact_gone_ms) {
                        c.contact_pending = false;
                        tick_vis_flags[j] |= kVisContactBreak;
                    }
                    if (c.no_trace_time > p.remember_ms) {
                        c = ContactState{};
                    }
                }
            } else {
                // Not visible this frame
                c.pending = false;
                c.reacquire_t = 0;
                if (c.admitted) {
                    if (c.no_trace_time == 0) {
                        c.kept_trace_ms = c.trace_time;
                        c.was_target = (bs.best_ent == j);
                        c.contact_pending = c.was_target;
                    }
                    c.no_trace_time = now - c.trace_time_ms;
                    if (c.no_trace_time < 0) c.no_trace_time = 0;
                    c.trace_time = 0;
                    if (c.contact_pending && c.no_trace_time >= p.contact_gone_ms) {
                        c.contact_pending = false;
                        tick_vis_flags[j] |= kVisContactBreak;
                    }
                    if (c.no_trace_time > p.remember_ms) {
                        c = ContactState{};
                    }
                } else {
#ifdef EYES_MUTANT_PARTIAL_WIPE_ON_HIDE
                    c = ContactState{};
#else
                    if (c.partial_seen_ms > 0 && now >= c.last_vis_tick_ms) {
                        if (c.unseen_since_ms == 0) c.unseen_since_ms = now;
                        const std::int32_t decay_dt = std::clamp(now - c.last_vis_tick_ms, 0, 200);
                        c.partial_seen_ms -= decay_dt;
                        c.last_vis_tick_ms = now;
                        if (c.partial_seen_ms <= 0 || (now - c.unseen_since_ms) > kPartialUnseenResetMs) {
                            c = ContactState{};
                        } else if (c.orient_admitted) {
                            // .1b W1.1b-3: keep kVisOrientOnly gaze held on c.point across <=900 ms
                            // pillar/railing flickers while partial_seen_ms > 0 (NO kVisVisible, NO kVisFireReady!).
                            c.no_trace_time = (now >= c.sight_t) ? (now - c.sight_t) : 0;
#ifdef EYES_MUTANT_ORIENT_DROPS_ON_FLICKER
                            c.orient_admitted = false;
#else
                            if (c.no_trace_time <= kOrientFlickerHoldMs) {
                                tick_vis_flags[j] = kVisOrientOnly;
                            } else {
                                c.orient_admitted = false;
#ifdef EYES_MUTANT_FOVEAL_UNLOCKS_ON_FLICKER
                                c.pre_orient_dot_locked = false;
#endif
                            }
#endif
                        }
                    } else {
                        c = ContactState{};
                    }
#endif
                }
            }
        }

        if (lod_active) {
            bs.scan_cursor = static_cast<std::uint8_t>(
                (first_capped_slot >= 0) ? first_capped_slot : ((static_cast<int>(bs.scan_cursor) + 1) % kMaxEnts));
        }

        // Select primary target (matching bot_eyes_select tie-breaks + Step 2 & 300 ms hysteresis)
        int best = -1;
        int best_rank = -1;
        bool best_vis = false;
        bool best_fire_ready = false;
        const int incumbent = bs.best_ent;
        const bool incumbent_valid =
            (incumbent >= 0 && incumbent < kMaxEnts) &&
            (bs.contacts[incumbent].admitted || bs.contacts[incumbent].orient_admitted);
        const bool incumbent_fire_vis =
            incumbent_valid &&
            bs.contacts[incumbent].admitted &&
            ((tick_vis_flags[incumbent] & kVisFireReady) != 0u);
#ifndef EYES_MUTANT_TARGET_PING_PONG
        const bool actively_firing_incumbent =
            p.bot_actively_firing ||
            (bs.last_fire_target == incumbent && now >= bs.last_fire_ms && (now - bs.last_fire_ms) <= 600);
#ifdef EYES_MUTANT_V2_COMMIT_STAYS_300MS
        const std::int32_t commit_win_ms = kTargetCommitHysteresisMs;
        (void)actively_firing_incumbent;
#else
        const std::int32_t eff_v2_commit_ms =
            (p.v2_commit_ms > kTargetCommitHysteresisMs) ? p.v2_commit_ms : kTargetCommitHysteresisMs;
        const std::int32_t commit_win_ms =
            (v2_on && actively_firing_incumbent) ? eff_v2_commit_ms : kTargetCommitHysteresisMs;
#endif
        const bool incumbent_locked =
            incumbent_fire_vis &&
            (now >= bs.best_locked_since_ms) &&
            ((now - bs.best_locked_since_ms) < commit_win_ms);
#else
        // Mutant M4: disables 300 ms target commitment hysteresis (allows immediate rank-2 ping-pong!)
        const bool incumbent_locked = false;
        (void)incumbent_fire_vis;
#endif

        const bool prio_active =
            (p.eff_fire_range_sq > 0.0f) &&
            ((p.nemesis_ent >= 0 && p.nemesis_tier >= 1u) || p.streaker_ent >= 0);
        auto prio_scale = [&](int ent, float d2) noexcept -> float {
            if (!prio_active) return 1.0f;
#ifndef EYES_MUTANT_NEMESIS_IGNORES_RANGE
            if (d2 > p.eff_fire_range_sq) return 1.0f;
#else
            (void)d2;
#endif
            if (ent == p.nemesis_ent && p.nemesis_tier >= 1u) return 0.45f;
            if (ent == p.streaker_ent) return 0.55f;
            return 1.0f;
        };

        for (int j = 0; j < kMaxEnts; ++j) {
            const auto& c = bs.contacts[j];
            if (!c.admitted && !c.orient_admitted) continue;
            const bool j_vis = (tick_vis_flags[j] & kVisVisible) != 0u;
            const bool j_fire_ready = (tick_vis_flags[j] & kVisFireReady) != 0u;
            int tier = tick_rank[j];

#ifndef EYES_MUTANT_TARGET_PING_PONG
#ifndef EYES_MUTANT_NEMESIS_OVERRIDES_TIER2
            if (incumbent_locked && j != incumbent) {
                if (v2_on) {
                    const bool j_dmg_me =
                        (j == bs.recent_attacker_ent) && (now >= bs.recent_dmg_ms) &&
                        ((now - bs.recent_dmg_ms) <= kDamageFastTrackMs);
                    const bool j_point_blank = (c.dist_sq < 140.0f * 140.0f);
                    if (!j_dmg_me && !j_point_blank) {
                        continue;
                    }
                    if (j_vis && j_fire_ready && tier < 3) {
                        tier = 3;
                    }
                } else if (tier < 3) {
                    continue;
                }
            }
#endif
#endif

            bool take = false;
            if (best < 0) {
                take = true;
            } else if (j_vis != best_vis) {
                take = j_vis;
            } else if (j_fire_ready != best_fire_ready) {
                // a kVisFireReady challenger ALWAYS overrides kVisOrientOnly!
                take = j_fire_ready;
            } else if (tier != best_rank) {
#ifdef EYES_MUTANT_NEMESIS_OVERRIDES_TIER2
                if (prio_scale(j, c.dist_sq) < 1.0f && prio_scale(best, bs.contacts[best].dist_sq) >= 1.0f) {
                    take = true;
                } else {
                    take = (tier > best_rank);
                }
#else
                take = (tier > best_rank);
#endif
            } else {
                const float sj = (j_vis && j_fire_ready) ? prio_scale(j, c.dist_sq) : 1.0f;
                const float sb = (best_vis && best_fire_ready) ? prio_scale(best, bs.contacts[best].dist_sq) : 1.0f;
                const float bd = bs.contacts[best].dist_sq;
                if (incumbent >= 0 && best == incumbent) {
                    // Break equal-tier incumbent stickiness ONLY after 300 ms lock expires, for an in-range priority target!
                    if (!incumbent_locked && sj < 1.0f && sb >= 1.0f && (c.dist_sq * sj) < bd) {
                        take = true;
                    } else {
                        take = false;
                    }
                } else if (incumbent >= 0 && j == incumbent) {
                    if (!incumbent_locked && sb < 1.0f && sj >= 1.0f && (bd * sb) < c.dist_sq) {
                        take = false;
                    } else {
                        take = true;
                    }
                } else {
                    const float eff_j = c.dist_sq * sj;
                    const float eff_b = bd * sb;
                    take = (eff_j < eff_b) || (eff_j == eff_b && j < best);
                }
            }
            if (take) {
                best = j;
                best_rank = tier;
                best_vis = j_vis;
                best_fire_ready = j_fire_ready;
            }
        }
        if (best != incumbent) {
            bs.best_locked_since_ms = (best >= 0) ? now : -100000;
        } else if (best >= 0 && bs.contacts[best].admitted &&
                   (tick_vis_flags[best] & kVisNewlyAdmitted) != 0u) {
            bs.best_locked_since_ms = now;
        }
        bs.best_ent = best;

        // Early kill_tail cancel if a closer admitted visible threat appears
        if (bs.kill_tail.active) {
            for (int j = 0; j < kMaxEnts; ++j) {
                if ((tick_vis_flags[j] & kVisVisible) != 0u &&
                    bs.contacts[j].dist_sq < bs.kill_tail.dist_sq) {
                    bs.kill_tail.active = false;
                    ++stats_.kill_tails_cancelled;
                    break;
                }
            }
        }

        // Pack output
        out.ok = true;
        out.best_ent = best;
        if (bs.kill_tail.active) {
            out.kill_tail_active = true;
#ifdef EYES_MUTANT_KILLTAIL_FOLLOWS_ENT
            const int mv = mutant_victim_[p.bot_ent];
            out.kill_tail_pt = (mv >= 0 && mv < kMaxEnts && snaps_[mv].active) ? snaps_[mv].origin : bs.kill_tail.point;
#else
            out.kill_tail_pt = bs.kill_tail.point;
#endif
        }
        int n = 0;
        for (int j = 0; j < kMaxEnts; ++j) {
            const auto& c = bs.contacts[j];
            if (!c.admitted && !c.orient_admitted) continue;
            ContactOut co{};
            co.entnum = j;
            co.vis_flags = tick_vis_flags[j];
            co.dist_sq = c.dist_sq;
            co.bone_idx = c.bone_idx;
            co.point = c.point;
            co.last_seen_pos = c.last_seen_pos;
            co.last_seen_vel = c.last_seen_vel;
            co.trace_time = c.trace_time;
            co.no_trace_time = c.no_trace_time;
            co.sight_t = c.sight_t;
            co.acq_dot = c.acq_dot;
            out.contacts[n++] = co;
        }
        out.count = n;
        out.rays_used = bot_rays_used;

        // Anti-bobbing thick-grass posture rise floor (zero engine traces, pure in-memory .bvo1 OBB rays).
        // Evaluates lower stance eye heights regardless of current stance so once a bot rises from
        // prone->crouch or crouch->stand, the floor stays active while in that thick-grass patch.
        bool any_visible_contact = false;
        for (int ci = 0; ci < n; ++ci) {
            if ((out.contacts[ci].vis_flags & kVisVisible) != 0u) {
                any_visible_contact = true;
                break;
            }
        }
        if (!blind && veg_gate && !obbs_.empty() && !any_visible_contact) {
            Vec3f fwd_xy{me_fwd.x, me_fwd.y, 0.0f};
            const float fxy_sq = fwd_xy.x * fwd_xy.x + fwd_xy.y * fwd_xy.y;
            if (fxy_sq > 1e-6f) {
                const float inv = 1.0f / std::sqrt(fxy_sq);
                fwd_xy.x *= inv;
                fwd_xy.y *= inv;
            } else {
                fwd_xy = Vec3f{1.0f, 0.0f, 0.0f};
            }
            auto eye_blinded = [&](float z_off) noexcept -> bool {
                const Vec3f eye_p{me.origin.x, me.origin.y, me.origin.z + z_off};
                const Vec3f end_p{
                    eye_p.x + fwd_xy.x * kNearEyeFoliageWindowU,
                    eye_p.y + fwd_xy.y * kNearEyeFoliageWindowU,
                    eye_p.z};
                const RayEvalDetail d = eval_obb_segment_detail(eye_p, end_p);
                return (d.quality == RayQuality::Blocked) || (d.near_eye_span_u >= kNearEyeFoliageOpaqueSpanU);
            };
            if (eye_blinded(40.0f)) {
                out.foliage_min_clear_stance = eye_blinded(60.0f) ? 0u : 2u;
            } else {
                out.foliage_min_clear_stance = eye_blinded(11.0f) ? 1u : 0u;
            }
        }
    }

    const PlayerSnap& snap(int ent) const { return snaps_[ent]; }
    std::size_t obb_count() const { return obbs_.size(); }
    std::uint32_t obb_source_tag() const { return obb_source_tag_; }
    int active_smoke_count(std::int32_t now_ms) const {
        int n = 0;
        for (const auto& sm : smokes_) {
            if (sm.active && now_ms >= sm.start_ms && now_ms < sm.start_ms + sm.duration_ms) ++n;
        }
        return n;
    }
    const Stats& stats() const { return stats_; }
    Stats& mutable_stats() { return stats_; }
    std::int32_t last_sync_time() const { return last_sync_time_; }
    const std::string& mapname() const { return mapname_; }

private:
    void ensure_bones(int ent, std::int32_t now_ms, const TraceCallbacks& cb) {
        auto& s = snaps_[ent];
        if (s.bones_valid && s.bones_frame == now_ms) return;
        Vec3f b[kNumCoreBones]{};
        bool ok = false;
        if (cb.fetch_bones) {
            ok = cb.fetch_bones(ent, b, cb.user);
        }
        if (!ok) {
            fallback_bones_from_snap(s, b);
        }
        for (int i = 0; i < kNumCoreBones; ++i) s.bone_pos[i] = b[i];
        s.bones_valid = true;
        s.bones_frame = now_ms;
    }

    // Camera-driven 16:9 vertical screen half-FOV (never widened by skill hip_cos; exact round lens on black-mask scopes).
    static float compute_vertical_half_fov_deg(float ads_frac, float ads_zoom_fov_deg,
                                               std::uint8_t ads_overlay_reticle,
                                               float ads_lens_half_deg,
                                               bool unfair_override,
                                               bool* out_black_mask = nullptr) noexcept {
        constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
        const float ads = (ads_frac < 0.0f) ? 0.0f : (ads_frac > 1.0f ? 1.0f : ads_frac);
        const bool black_mask = (ads_overlay_reticle != 0u) && (ads >= kScopeOverlayAdsThreshold);
        if (out_black_mask) *out_black_mask = black_mask;
        if (black_mask) {
            float half_deg = 7.5f;
            if (ads_lens_half_deg > 0.0f) {
                half_deg = ads_lens_half_deg;
            } else if (ads_zoom_fov_deg > 0.0f) {
                half_deg = ads_zoom_fov_deg * 0.5f;
            }
            if (half_deg < 2.0f) half_deg = 2.0f;
            if (half_deg > 35.0f) half_deg = 35.0f;
            return half_deg;
        }
        const float hip_v = unfair_override ? 40.0f : 28.0f;
        if (ads > 0.0f && ads_zoom_fov_deg > 0.0f) {
            const float hz = std::clamp(ads_zoom_fov_deg * 0.5f, 2.0f, 89.0f);
            const float zv = std::max(14.0f, std::atan(std::tan(hz * kDegToRad) * (9.0f / 16.0f)) / kDegToRad);
            return std::min(hip_v, hip_v + (zv - hip_v) * ads);
        }
        return hip_v;
    }

    static float compute_effective_fov(float hip_cos, float dist_sq, bool notice_on,
                                       float near_r, float near_dot,
                                       float ads_frac = 0.0f, float ads_zoom_fov_deg = 0.0f,
                                       std::uint8_t ads_overlay_reticle = 0u,
                                       float ads_lens_half_deg = 0.0f) {
        const float ads = (ads_frac < 0.0f) ? 0.0f : (ads_frac > 1.0f ? 1.0f : ads_frac);
        const bool black_mask = (ads_overlay_reticle != 0u) && (ads >= kScopeOverlayAdsThreshold);

        float base_cos = hip_cos;
        if (ads > 0.0f && (ads_zoom_fov_deg > 0.0f || black_mask)) {
            constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
            float half_deg = 7.5f;
            if (black_mask) {
                if (ads_lens_half_deg > 0.0f) {
                    half_deg = ads_lens_half_deg;
                } else if (ads_zoom_fov_deg > 0.0f) {
                    half_deg = ads_zoom_fov_deg * 0.5f;
                } else {
                    half_deg = 7.5f;
                }
                if (half_deg < 2.0f) half_deg = 2.0f;
                if (half_deg > 35.0f) half_deg = 35.0f;
            } else {
                half_deg = ads_zoom_fov_deg * 0.5f;
                if (half_deg < 2.0f) half_deg = 2.0f;
                if (half_deg > 89.0f) half_deg = 89.0f;
            }
            const float zoom_full_cos = std::cos(half_deg * kDegToRad);
            const float zoom_cos = black_mask
                ? zoom_full_cos
                : (hip_cos + (zoom_full_cos - hip_cos) * ads);

#ifdef EYES_MUTANT_ADS_FOV_INVERTED
            // Mutant M2: breaks (allows Easy bot narrow hip_cos to widen on iron/RDS ADS!)
            base_cos = zoom_cos;
#else
            // ADS zoom can never widen FOV beyond skill hip_cos.
            base_cos = std::max(zoom_cos, hip_cos);
#endif
        }

#ifdef EYES_MUTANT_SCOPED_SEES_OFFSCREEN_30DEG
        // Mutant M1: forgets to disable peripheral near_dot widening under black-mask scope overlay!
        const bool allow_near = notice_on && (near_r > 0.0f);
        const float near_blend = 1.0f;
#else
        // Black-mask scope overlay strictly disables peripheral near_dot widening.
        const bool allow_near = notice_on && (near_r > 0.0f) && !black_mask;
        const float near_blend = (ads_zoom_fov_deg > 0.0f) ? (1.0f - ads) : 1.0f;
#endif
        if (!allow_near || near_blend <= 0.0f) return base_cos;

        const float d = std::sqrt(std::max(0.0f, dist_sq));
        const float k = 1.0f - d / near_r;
        if (k <= 0.0f) return base_cos;
        const float wide = base_cos + (near_dot - base_cos) * (k * near_blend);
        return (wide < base_cos) ? wide : base_cos;
    }

    static std::int32_t compute_notice_floor(std::int32_t init_react_ms, float dist_sq, float acq_dot,
                                             bool notice_on, bool handover_on, float near_r,
                                             std::int32_t react_pct, std::int32_t near_share) {
        std::int32_t w = init_react_ms;
        if (notice_on && near_r > 0.0f) {
            const float d = std::sqrt(std::max(0.0f, dist_sq));
            const float k = 1.0f - d / near_r;
            if (k > 0.0f) {
                float cut = static_cast<float>(100 - react_pct) * k / 100.0f;
                if (near_share != 100) cut = cut * static_cast<float>(near_share) / 100.0f;
                if (cut < 0.0f) cut = 0.0f;
                if (cut > 0.9f) cut = 0.9f;
                w = static_cast<std::int32_t>(static_cast<float>(init_react_ms) * (1.0f - cut));
            }
        }
        if (!handover_on && w < init_react_ms) {
            float q = acq_dot;
            if (q < 0.0f) q = 0.0f;
            if (q > 1.0f) q = 1.0f;
            w = static_cast<std::int32_t>(static_cast<float>(init_react_ms) - q * static_cast<float>(init_react_ms - w));
        }
        return (w < 0) ? 0 : w;
    }

    std::int32_t compute_kill_confirm_ms(std::int32_t skill_band, float dist_sq, int bot_ent, std::int32_t now_ms,
                                         bool use_sheet = false, std::int32_t sheet_lo = 220,
                                         std::int32_t sheet_hi = 320) {
        int lo = 220, hi = 320;
        if (use_sheet) {
#ifndef SKILL_MUTANT_EYES_IGNORES_SHEET_KILL
            lo = sheet_lo;
            hi = (sheet_hi >= sheet_lo) ? sheet_hi : sheet_lo;
#else
            (void)sheet_lo;
            (void)sheet_hi;
#endif
        } else {
            if (skill_band <= 1) { lo = 300; hi = 420; }
            else if (skill_band >= 4) { lo = 140; hi = 220; }
        }

        // Deterministic per-(bot, now, seq) jitter hash
        std::uint32_t h = (static_cast<std::uint32_t>(bot_ent) * 2654435761u) ^
                          (static_cast<std::uint32_t>(now_ms) * 2246822519u) ^
                          (++kill_tail_seq_ * 3266489917u);
        h ^= h >> 13;
        h *= 1274126177u;
        h ^= h >> 16;
        const int span = hi - lo + 1;
        float ms = static_cast<float>(lo + static_cast<int>(h % static_cast<std::uint32_t>(span)));

        // Faster reaction at point-blank (< 250 u -> 0.75x..1.0x)
        const float dist = std::sqrt(std::max(0.0f, dist_sq));
        if (dist < 250.0f) {
            const float scale = 0.75f + 0.25f * (dist / 250.0f);
            ms *= scale;
        }
        return static_cast<std::int32_t>(ms + 0.5f);
    }

    static constexpr int kObbGridDim = 32;
    static constexpr int kObbGridCells = kObbGridDim * kObbGridDim;
    static constexpr int kObbSeenWords = (kMaxObbs + 63) / 64;

    void clear_obb_grid() noexcept {
        obb_grid_ready_ = false;
        obb_grid_min_x_ = obb_grid_max_x_ = 0.0f;
        obb_grid_min_y_ = obb_grid_max_y_ = 0.0f;
        obb_grid_inv_w_ = obb_grid_inv_h_ = 0.0f;
        obb_grid_head_.fill(0u);
        obb_grid_idx_.clear();
    }

    void rebuild_obb_grid() {
        clear_obb_grid();
        if (obbs_.empty()) return;

        const std::size_t n = obbs_.size();
        struct XyBox { float x0, x1, y0, y1; };
        std::vector<XyBox> boxes(n);
        float min_x = 1e30f, max_x = -1e30f;
        float min_y = 1e30f, max_y = -1e30f;
        for (std::size_t i = 0; i < n; ++i) {
            const auto& o = obbs_[i];
            const float ex = std::fabs(o.axis[0].x) * o.half.x +
                             std::fabs(o.axis[1].x) * o.half.y +
                             std::fabs(o.axis[2].x) * o.half.z + 1.0f;
            const float ey = std::fabs(o.axis[0].y) * o.half.x +
                             std::fabs(o.axis[1].y) * o.half.y +
                             std::fabs(o.axis[2].y) * o.half.z + 1.0f;
            const float x0 = o.center.x - ex;
            const float x1 = o.center.x + ex;
            const float y0 = o.center.y - ey;
            const float y1 = o.center.y + ey;
            boxes[i] = XyBox{x0, x1, y0, y1};
            if (x0 < min_x) min_x = x0;
            if (x1 > max_x) max_x = x1;
            if (y0 < min_y) min_y = y0;
            if (y1 > max_y) max_y = y1;
        }
        if ((max_x - min_x) < 32.0f) {
            const float mx = 0.5f * (min_x + max_x);
            min_x = mx - 16.0f;
            max_x = mx + 16.0f;
        }
        if ((max_y - min_y) < 32.0f) {
            const float my = 0.5f * (min_y + max_y);
            min_y = my - 16.0f;
            max_y = my + 16.0f;
        }
        obb_grid_min_x_ = min_x;
        obb_grid_max_x_ = max_x;
        obb_grid_min_y_ = min_y;
        obb_grid_max_y_ = max_y;
        obb_grid_inv_w_ = static_cast<float>(kObbGridDim) / (max_x - min_x);
        obb_grid_inv_h_ = static_cast<float>(kObbGridDim) / (max_y - min_y);

        auto cell_x = [&](float x) noexcept -> int {
            const int c = static_cast<int>(std::floor((x - min_x) * obb_grid_inv_w_));
            return (c < 0) ? 0 : ((c >= kObbGridDim) ? (kObbGridDim - 1) : c);
        };
        auto cell_y = [&](float y) noexcept -> int {
            const int c = static_cast<int>(std::floor((y - min_y) * obb_grid_inv_h_));
            return (c < 0) ? 0 : ((c >= kObbGridDim) ? (kObbGridDim - 1) : c);
        };

        std::array<std::uint32_t, kObbGridCells> counts{};
        for (std::size_t i = 0; i < n; ++i) {
            const int cx0 = cell_x(boxes[i].x0);
            const int cx1 = cell_x(boxes[i].x1);
            const int cy0 = cell_y(boxes[i].y0);
            const int cy1 = cell_y(boxes[i].y1);
            for (int y = cy0; y <= cy1; ++y) {
                for (int x = cx0; x <= cx1; ++x) {
                    ++counts[static_cast<std::size_t>(y * kObbGridDim + x)];
                }
            }
        }
        std::uint32_t total = 0u;
        for (int c = 0; c < kObbGridCells; ++c) {
            obb_grid_head_[static_cast<std::size_t>(c)] = total;
            total += counts[static_cast<std::size_t>(c)];
        }
        obb_grid_head_[static_cast<std::size_t>(kObbGridCells)] = total;
        obb_grid_idx_.assign(total, 0u);

        std::array<std::uint32_t, kObbGridCells> cursor = counts;
        for (int c = 0; c < kObbGridCells; ++c) {
            cursor[static_cast<std::size_t>(c)] = obb_grid_head_[static_cast<std::size_t>(c)];
        }
        for (std::size_t i = 0; i < n; ++i) {
            const int cx0 = cell_x(boxes[i].x0);
            const int cx1 = cell_x(boxes[i].x1);
            const int cy0 = cell_y(boxes[i].y0);
            const int cy1 = cell_y(boxes[i].y1);
            for (int y = cy0; y <= cy1; ++y) {
                for (int x = cx0; x <= cx1; ++x) {
                    const std::size_t cid = static_cast<std::size_t>(y * kObbGridDim + x);
                    obb_grid_idx_[cursor[cid]++] = static_cast<std::uint16_t>(i);
                }
            }
        }
        obb_grid_ready_ = true;
    }

    std::string mapname_;
    std::int32_t last_sync_time_ = -1;
    std::uint32_t sync_flags_ = 0;
    std::uint32_t obb_source_tag_ = 0;
    std::uint32_t kill_tail_seq_ = 0;
    std::uint32_t wait_jitter_seq_ = 0;
    float smoke_point_blank_dist_ = 0.0f;
    std::vector<VisualObb> obbs_;
    bool obb_grid_ready_ = false;
    float obb_grid_min_x_ = 0.0f, obb_grid_max_x_ = 0.0f;
    float obb_grid_min_y_ = 0.0f, obb_grid_max_y_ = 0.0f;
    float obb_grid_inv_w_ = 0.0f, obb_grid_inv_h_ = 0.0f;
    std::array<std::uint32_t, kObbGridCells + 1> obb_grid_head_{};
    std::vector<std::uint16_t> obb_grid_idx_;
    std::array<SmokePlume, kMaxSmokes> smokes_{};
    std::array<PlayerSnap, kMaxEnts> snaps_{};
    std::array<BotEyesState, kMaxEnts> bots_{};
    std::array<std::int32_t, kMaxEnts> spawn_seq_{};
    std::array<std::int32_t, kMaxEnts> last_shot_ms_{};
    std::array<std::int32_t, kMaxEnts> last_loud_shot_ms_{};
    Stats stats_{};
#ifdef EYES_MUTANT_KILLTAIL_FOLLOWS_ENT
    std::array<int, kMaxEnts> mutant_victim_{};
#endif
};

}  // namespace botnav::eyes
