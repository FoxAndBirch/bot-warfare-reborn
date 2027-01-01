#pragma once
#include "hal/game_traits.hpp"
// botnav_ear.hpp -- Noise v2 pure engine-free C+20 native ear core.
//
// Zero Windows, IW5 engine, or BeliefEngine headers/dependencies so ear_selftest.py can compile and
// exhaustively verify every sound classification, 20 Hz landing latch, NoiseMaskRing (friendly +
// enemy + self loud gunfire & explosions), floor dampening, Dead Silence / SitRep Pro, listener
// movement, flashbang deafness, difficulty steps_range scaling, all 7 live _menu.gsc sliders,
// lifecycle resets, and negative mutants offline.
//
// Strictly local: NEVER writes to BeliefEngine (zero team telepathy). Gated OFF by default behind
// bots_hearing_v2=0 (and requires master gates bots_senses != 0 && bots_hearing != 0).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace botear {

constexpr int kMaxEnts = botnav::hal::GameTraits::kMaxClients;
#ifdef BOTNAV_GAME_T4
constexpr std::size_t kMaskRingCap = 64u;
#else
constexpr std::size_t kMaskRingCap = 16u;
#endif

// Verified IW5 engine playerState_t pm_flags (disassembly verified).
// Note: IW5 itself clears kPmFlagAdsWalk (0x40u) when specialty_stalker is active, so testing
// (pm_flags & kPmFlagQuietMask) handles crouch, ADS-walk, and Stalker identically to the engine.
constexpr std::uint32_t kPmFlagProne     = 0x1u;
constexpr std::uint32_t kPmFlagCrouch    = 0x2u;
constexpr std::uint32_t kPmFlagMantle    = 0x4u;
constexpr std::uint32_t kPmFlagLadder    = 0x8u;
constexpr std::uint32_t kPmFlagAdsWalk   = botnav::hal::GameTraits::PmFlags::kAdsWalk;
constexpr std::uint32_t kPmFlagQuietMask = kPmFlagCrouch | kPmFlagAdsWalk;  // 0x42u
constexpr std::uint32_t kPmFlagSprint    = botnav::hal::GameTraits::PmFlags::kSprinting;

// Verified per-game perk bits read into PlayerSnap every frame (noise-v2.md Sec 3.1).
constexpr std::uint32_t kPerk0DeadSilence = botnav::hal::GameTraits::EarPerks::kDeadSilence;  // specialty_quieter
constexpr std::uint32_t kPerk1SitrepPro   = botnav::hal::GameTraits::EarPerks::kSitrepPro;    // specialty_selectivehearing

// 20 Hz vertical-drop / hop landing latch parameters (noise-v2.md Sec 3.1).
constexpr float kLandDropMinU        = 24.0f;
constexpr float kLandHeavyDropU      = 72.0f;
constexpr float kLandAirRunUps       = 110.0f;
constexpr std::int32_t kLandWindowMs = 350;

// Movement speed thresholds (u/s, noise-v2.md Sec 3.2).
constexpr float kSprintUps    = 215.0f;
constexpr float kRunUps       = 110.0f;
constexpr float kWalkMinUps   = 15.0f;
constexpr float kProneMinUps  = 10.0f;
constexpr float kLadderMinUps = 10.0f;

// Base ranges & engine caps (u, standing Medium+ bot, quiet room, no perks; noise-v2.md Sec 3.2).
constexpr float kBaseHeavyDropU  = 820.0f;  constexpr float kCapHeavyDropU  = 1600.0f;
constexpr float kBaseGlassBreakU = 850.0f;  constexpr float kCapGlassBreakU = 1600.0f;
constexpr float kBaseSprintU     = 750.0f;  constexpr float kCapSprintU     = 1400.0f;
constexpr float kBaseDropHopU    = 520.0f;  constexpr float kCapDropHopU    = 1200.0f;
constexpr float kBaseRunLadderU  = 480.0f;  constexpr float kCapRunLadderU  = 1200.0f;
constexpr float kBaseCrouchAdsU  = 155.0f;  constexpr float kCapCrouchAdsU  = 400.0f;
constexpr float kBaseProneU      = 90.0f;   constexpr float kCapProneU      = 120.0f;
constexpr float kCapSuppressedU  = 900.0f;  constexpr float kSuppressedScale = 0.85f;
constexpr float kBaseLoudShotU   = 1550.0f; constexpr float kCapLoudShotU    = 2200.0f;

// Range modifiers (noise-v2.md Sec 2 & 3.2).
constexpr float kFloorMidDzU     = 72.0f;
constexpr float kFloorHighDzU    = 190.0f;
constexpr float kFloorMidMult    = 0.55f;
constexpr float kFloorHighMult   = 0.25f;
constexpr float kDeadSilenceBase = 0.35f;
constexpr float kSitrepProMult   = 1.45f;
constexpr float kListenerRunMult = 0.80f;
constexpr float kListenerSprMult = 0.65f;
constexpr float kListenerSuppressedRunMult = 0.90f;
constexpr float kListenerSuppressedSprMult = 0.85f;
constexpr float kSuppressedDiffMinMult     = 0.80f;
constexpr float kFlashedMult     = 0.20f;

// Global gunfire & explosion masking parameters (NoiseMaskRing).
constexpr float kMaskShotDistU          = 1000.0f;
constexpr float kMaskBlastDistU         = 1400.0f;
constexpr std::int32_t kMaskShotMinMs   = 300;
constexpr std::int32_t kMaskBlastMinMs  = 600;
constexpr std::int32_t kSuppressedCdMs  = 300;
constexpr std::int32_t kLoudShotCdMs    = 350;

// Staggered scan cadence: every 4th 50 ms tick = 200 ms (5 Hz).
constexpr std::uint32_t kScanStrideTicks = 4u;

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline bool finite(const V3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline float flat_speed(const V3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y);
}

inline float speed_3d(const V3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline float dist_3d(const V3& a, const V3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

enum class SoundKind : std::uint8_t {
    kNone           = 0u,
    kProne          = 1u,
    kCrouchAdsWalk  = 2u,
    kRunLadder      = 3u,
    kDropHopMantle  = 4u,
    kSprint         = 5u,
    kHeavyDrop      = 6u,
    kGlassBreak     = 7u,
    kSuppressedShot = 8u,
    kLoudShot       = 9u,
};

inline bool is_footstep_or_landing(SoundKind k) noexcept {
    return k == SoundKind::kProne || k == SoundKind::kCrouchAdsWalk || k == SoundKind::kRunLadder ||
           k == SoundKind::kDropHopMantle || k == SoundKind::kSprint || k == SoundKind::kHeavyDrop;
}

// Live master gates & all 7 "Senses and reflexes" menu sliders (_menu.gsc:511-524).
struct MenuDials {
    bool senses_on = true;         // bots_senses != 0
    bool hearing_on = true;        // bots_hearing != 0
    bool hearing_v2_on = false;    // bots_hearing_v2 == 1 (OFF by default)
    int steps_level = 100;         // bots_senses_steps_level (default 100; lower hears farther)
    int steps_quiet = 50;          // bots_senses_steps_quiet (default 50; 0 = Dead Silence silent)
    int steps_mask = 200;          // bots_senses_steps_mask (default 200 -> 0.50x under gunfire/blast)
    int steps_mask_ms = 300;       // bots_senses_steps_mask_ms (default 300; 0 = off, blast min 600)
    int gunfire_range = 2200;      // bots_senses_gunfire (default 2200)
    int silenced_range = 800;      // bots_senses_silenced (default 800 -> 680 u local ear; 0 = off)
    int nearmiss_range = 250;      // bots_senses_nearmiss (default 250 -> near-miss look radius)

    bool active() const noexcept {
#ifdef EAR_MUTANT_IGNORE_MASTER_GATES
        return senses_on || hearing_on || !hearing_v2_on;
#else
        return senses_on && hearing_on && hearing_v2_on;
#endif
    }

    float steps_level_mult() const noexcept {
#ifdef EAR_MUTANT_IGNORE_STEPS_LEVEL
        return 1.0f;
#else
        const int lv = (steps_level < 10) ? 10 : steps_level;
        return std::clamp(100.0f / static_cast<float>(lv), 0.25f, 2.0f);
#endif
    }

    float dead_silence_mult() const noexcept {
#ifdef EAR_MUTANT_IGNORE_STEPS_QUIET
        return kDeadSilenceBase;
#else
        const float raw = kDeadSilenceBase * (static_cast<float>(steps_quiet) / 50.0f);
        return std::clamp(raw, 0.0f, 1.0f);
#endif
    }

    float mask_mult() const noexcept {
#ifdef EAR_MUTANT_IGNORE_MASK_SLIDER
        return 0.50f;
#else
        const int mk = (steps_mask < 100) ? 100 : steps_mask;
        return 100.0f / static_cast<float>(mk);
#endif
    }

    std::int32_t shot_mask_window_ms() const noexcept {
#ifdef EAR_MUTANT_IGNORE_MASK_WINDOW_MS
        return kMaskShotMinMs;
#else
        return (steps_mask_ms <= 0) ? 0 : steps_mask_ms;
#endif
    }

    std::int32_t blast_mask_window_ms() const noexcept {
        const std::int32_t sw = shot_mask_window_ms();
        return (sw < kMaskBlastMinMs) ? kMaskBlastMinMs : sw;
    }

    float suppressed_base_range() const noexcept {
#ifdef EAR_MUTANT_IGNORE_SILENCED_SLIDER
        return 800.0f * kSuppressedScale;
#else
        if (silenced_range <= 0) return 0.0f;
        return std::min(kCapSuppressedU, static_cast<float>(silenced_range) * kSuppressedScale);
#endif
    }

    float loud_shot_base_range() const noexcept {
        if (gunfire_range <= 0) return 0.0f;
        const float scaled = kBaseLoudShotU * (static_cast<float>(gunfire_range) / 2200.0f);
        return std::clamp(scaled, 0.0f, kCapLoudShotU);
    }
};

// Per-player frame snapshot (mirrors PlayerSnap fields in botnav_eyes.hpp).
struct MoverSnap {
    bool alive = false;
    bool is_bot = false;
    bool remote = false;          // listener in remote streak (cannot hear local steps)
    bool on_ground = true;        // snap.ground_entity != kEntityNumNone
    bool flashed = false;         // kSpecialFlagFlashed (flashbang / concussion deafness)
    int team = 0;                 // 0 = none/FFA, 1 = axis, 2 = allies
    std::uint32_t pm_flags = 0u;
    std::uint32_t perks0 = 0u;
    std::uint32_t perks1 = 0u;
    V3 origin{};
    V3 vel{};
};

// Local-only sound cue delivered to ONE listener (never shared to team / BeliefEngine).
struct HearCue {
    bool heard = false;
    int listener_ent = -1;
    int mover_ent = -1;
    SoundKind kind = SoundKind::kNone;
    V3 origin{};
    float dist = 0.0f;
    float eff_range = 0.0f;
    int rel = 0;                  // int(100.0f * eff_range / max(1.0f, dist)); >= 100 when heard
    bool masked = false;
    std::int32_t heard_ms = 0;
};

struct MaskEvent {
    bool valid = false;
    bool is_explosion = false;
    V3 origin{};
    std::int32_t ms = 0;
};

// 16-entry circular buffer of loud gunfire & explosions (ANY player: friendly, enemy, or self!).
class NoiseMaskRing {
public:
    void clear() noexcept {
        events_.fill(MaskEvent{});
        head_ = 0u;
    }

    void push(const V3& origin, std::int32_t now_ms, bool is_explosion) noexcept {
        if (!finite(origin)) return;
        events_[head_] = MaskEvent{true, is_explosion, origin, now_ms};
        head_ = (head_ + 1u) % kMaskRingCap;
    }

    bool is_masked(const V3& listener_origin, std::int32_t now_ms, const MenuDials& dials) const noexcept {
#ifdef EAR_MUTANT_NO_MASK_RING
        (void)listener_origin;
        (void)now_ms;
        (void)dials;
        return false;
#else
        if (!finite(listener_origin)) return false;
        const std::int32_t shot_win = dials.shot_mask_window_ms();
        const std::int32_t blast_win = dials.blast_mask_window_ms();
        const float shot_r2 = kMaskShotDistU * kMaskShotDistU;
        const float blast_r2 = kMaskBlastDistU * kMaskBlastDistU;
        for (const MaskEvent& ev : events_) {
            if (!ev.valid) continue;
            const std::int32_t age = now_ms - ev.ms;
            if (age < 0) continue;
            const std::int32_t win = ev.is_explosion ? blast_win : shot_win;
            if (win <= 0 || age > win) continue;
            const float dx = ev.origin.x - listener_origin.x;
            const float dy = ev.origin.y - listener_origin.y;
            const float dz = ev.origin.z - listener_origin.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            const float r2 = ev.is_explosion ? blast_r2 : shot_r2;
            if (d2 <= r2) return true;
        }
        return false;
#endif
    }

    std::size_t size_valid() const noexcept {
        std::size_t n = 0u;
        for (const MaskEvent& ev : events_) {
            if (ev.valid) ++n;
        }
        return n;
    }

private:
    std::array<MaskEvent, kMaskRingCap> events_{};
    std::size_t head_ = 0u;
};

struct LandLatch {
    bool initialized = false;
    bool was_on_ground = true;
    float air_peak_z = 0.0f;
    float prev_air_flat_ups = 0.0f;
    std::int32_t last_land_ms = -1000000;
    float last_land_drop_z = 0.0f;

    void reset() noexcept {
        *this = LandLatch{};
    }
};

struct SoundSpec {
    SoundKind kind = SoundKind::kNone;
    float base_range = 0.0f;
    float cap_range = 0.0f;
};

inline SoundSpec spec_for_kind(SoundKind k, const MenuDials& dials) noexcept {
    switch (k) {
        case SoundKind::kHeavyDrop:      return SoundSpec{k, kBaseHeavyDropU, kCapHeavyDropU};
        case SoundKind::kGlassBreak:     return SoundSpec{k, kBaseGlassBreakU, kCapGlassBreakU};
        case SoundKind::kSprint:         return SoundSpec{k, kBaseSprintU, kCapSprintU};
        case SoundKind::kDropHopMantle:  return SoundSpec{k, kBaseDropHopU, kCapDropHopU};
        case SoundKind::kRunLadder:      return SoundSpec{k, kBaseRunLadderU, kCapRunLadderU};
        case SoundKind::kCrouchAdsWalk:  return SoundSpec{k, kBaseCrouchAdsU, kCapCrouchAdsU};
        case SoundKind::kProne:          return SoundSpec{k, kBaseProneU, kCapProneU};
        case SoundKind::kSuppressedShot: return SoundSpec{k, dials.suppressed_base_range(), kCapSuppressedU};
        case SoundKind::kLoudShot:       return SoundSpec{k, dials.loud_shot_base_range(), kCapLoudShotU};
        case SoundKind::kNone:
        default:                         return SoundSpec{};
    }
}

// Pure mover sound classifier (noise-v2.md Sec 3.1 & 3.2).
inline SoundKind classify_mover(const MoverSnap& m, const LandLatch& latch, std::int32_t now_ms) noexcept {
    if (!m.alive || !finite(m.origin) || !finite(m.vel)) return SoundKind::kNone;
    const float flat = flat_speed(m.vel);
    const std::int32_t land_age = now_ms - latch.last_land_ms;
    const bool fresh_land = (land_age >= 0 && land_age <= kLandWindowMs);

#ifndef EAR_MUTANT_NO_LANDING_LATCH
    if (fresh_land && latch.last_land_drop_z >= kLandHeavyDropU) {
        return SoundKind::kHeavyDrop;
    }
#else
    (void)fresh_land;
#endif

    const bool is_prone = (m.pm_flags & kPmFlagProne) != 0u;
    const bool is_quiet_stance = (m.pm_flags & kPmFlagQuietMask) != 0u;
    const bool is_mantle = (m.pm_flags & kPmFlagMantle) != 0u;
    const bool is_ladder = (m.pm_flags & kPmFlagLadder) != 0u;
    const bool is_sprint_flag = (m.pm_flags & kPmFlagSprint) != 0u;
    const bool upright = !is_prone && !is_quiet_stance;

    // Sprint (flag or upright on-ground >= 215 u/s)
    if (is_sprint_flag || (m.on_ground && upright && flat >= kSprintUps)) {
        return SoundKind::kSprint;
    }

    // Normal drop / hop / mantle
    if (is_mantle) {
        return SoundKind::kDropHopMantle;
    }
#ifndef EAR_MUTANT_NO_LANDING_LATCH
    if (fresh_land) {
        return SoundKind::kDropHopMantle;
    }
#endif
    if (!m.on_ground && flat >= kRunUps) {
        return SoundKind::kDropHopMantle;
    }

    // Ladder (movement along ladder; velocity may be purely vertical)
    if (is_ladder && speed_3d(m.vel) >= kLadderMinUps) {
        return SoundKind::kRunLadder;
    }

    // Prone crawl
    if (is_prone) {
        return (flat >= kProneMinUps) ? SoundKind::kProne : SoundKind::kNone;
    }

    // Crouch / ADS-walk (note: Stalker clears 0x40u in IW5, falling through to upright Run if >= 110 u/s)
    if (is_quiet_stance) {
#ifdef EAR_MUTANT_CROUCH_AS_RUN
        return (flat >= kWalkMinUps) ? SoundKind::kRunLadder : SoundKind::kNone;
#else
        return (flat >= kWalkMinUps) ? SoundKind::kCrouchAdsWalk : SoundKind::kNone;
#endif
    }

    // Upright on-ground run or slow walk
    if (m.on_ground) {
        if (flat >= kRunUps) return SoundKind::kRunLadder;
        if (flat >= kWalkMinUps) return SoundKind::kCrouchAdsWalk;
    }

    return SoundKind::kNone;
}

// Compute effective hearing range for one (sound, mover -> listener) pair (noise-v2.md Sec 3.2).
inline float compute_effective_range(SoundKind kind,
                                     const V3& sound_origin,
                                     std::uint32_t mover_perks0,
                                     const MoverSnap& listener,
                                     int listener_steps_range_pct,
                                     bool masked,
                                     const MenuDials& dials) noexcept {
    if (kind == SoundKind::kNone) return 0.0f;
    if (listener_steps_range_pct <= 0) return 0.0f;
    const SoundSpec sp = spec_for_kind(kind, dials);
    if (sp.base_range <= 0.0f) return 0.0f;

    float range = sp.base_range;

    // 1. Vertical / floor dampening (|dz| > 72 -> 0.55x, > 190 -> 0.25x).
#ifndef EAR_MUTANT_NO_FLOOR_DAMPENING
    const float dz = std::fabs(sound_origin.z - listener.origin.z);
    if (dz > kFloorHighDzU) {
        range *= kFloorHighMult;
    } else if (dz > kFloorMidDzU) {
        range *= kFloorMidMult;
    }
#else
    (void)sound_origin;
#endif

    // 2. Dead Silence & SitRep Pro (applies to footsteps/landings only; never muffles glass or suppressed shots).
    const bool step_like = is_footstep_or_landing(kind);
    const bool mover_ds = (mover_perks0 & kPerk0DeadSilence) != 0u;
    const bool listener_sitrep = (listener.perks1 & kPerk1SitrepPro) != 0u;
    if (step_like) {
        if (listener_sitrep) {
#ifndef EAR_MUTANT_NO_SITREP_PRO
            range *= kSitrepProMult;  // ignores Dead Silence
#endif
        } else if (mover_ds) {
#ifndef EAR_MUTANT_NO_DEAD_SILENCE
            range *= dials.dead_silence_mult();
#endif
        }
    }

    // 3. Listener own movement (0.80x run / 0.65x sprint; softened 0.90x / 0.85x for suppressed shots only).
#ifndef EAR_MUTANT_NO_LISTENER_MOVE_PENALTY
    const float my_flat = flat_speed(listener.vel);
    const bool is_suppressed = (kind == SoundKind::kSuppressedShot);
    if (my_flat >= kSprintUps || (listener.pm_flags & kPmFlagSprint) != 0u) {
        range *= is_suppressed ? kListenerSuppressedSprMult : kListenerSprMult;
    } else if (my_flat >= kRunUps) {
        range *= is_suppressed ? kListenerSuppressedRunMult : kListenerRunMult;
    }
#endif

    // 4. Global gunfire / explosion masking.
    if (masked) {
        range *= dials.mask_mult();
    }

    // 5. Flashbang / concussion deafness (0.20x).
#ifndef EAR_MUTANT_NO_FLASH_DEAFNESS
    if (listener.flashed) {
        range *= kFlashedMult;
    }
#endif

    // 6. Difficulty steps_range & live menu bots_senses_steps_level (footstep/landing slider).
    // Suppressed shots floor difficulty scaling at 0.80x (when listener_steps_range_pct > 0);
    // kLoudShot and all footsteps/landings remain 100% untouched.
#ifndef EAR_MUTANT_NO_DIFFICULTY_SCALE
    float diff_mult = static_cast<float>(listener_steps_range_pct) / 100.0f;
    if (kind == SoundKind::kSuppressedShot && diff_mult < kSuppressedDiffMinMult) {
        diff_mult = kSuppressedDiffMinMult;
    }
    range *= diff_mult;
#else
    (void)listener_steps_range_pct;
#endif
    if (step_like) {
        range *= dials.steps_level_mult();
    }

    // Clamp to engine cap.
    if (range > sp.cap_range) range = sp.cap_range;
    if (range < 0.0f) range = 0.0f;
    return range;
}

inline HearCue evaluate_cue(int listener_ent,
                            int mover_ent,
                            SoundKind kind,
                            const V3& sound_origin,
                            std::uint32_t mover_perks0,
                            const MoverSnap& listener,
                            int listener_steps_range_pct,
                            bool masked,
                            const MenuDials& dials,
                            std::int32_t now_ms) noexcept {
    HearCue out{};
    if (kind == SoundKind::kNone || !finite(sound_origin) || !finite(listener.origin)) return out;
    const float eff = compute_effective_range(
        kind, sound_origin, mover_perks0, listener, listener_steps_range_pct, masked, dials);
    if (eff <= 0.0f) return out;
    const float d = dist_3d(sound_origin, listener.origin);
    if (d > eff) return out;
    const float denom = (d < 1.0f) ? 1.0f : d;
    const int rel = static_cast<int>(100.0f * eff / denom);
    if (rel < 100) return out;
    out.heard = true;
    out.listener_ent = listener_ent;
    out.mover_ent = mover_ent;
    out.kind = kind;
    out.origin = sound_origin;
    out.dist = d;
    out.eff_range = eff;
    out.rel = rel;
    out.masked = masked;
    out.heard_ms = now_ms;
    return out;
}

inline bool cue_better(const HearCue& cand, const HearCue& best) noexcept {
    if (!cand.heard) return false;
    if (!best.heard) return true;
    if (cand.rel != best.rel) return cand.rel > best.rel;
    if (cand.dist != best.dist) return cand.dist < best.dist;
    return cand.mover_ent < best.mover_ent;
}

struct EarCounters {
    std::uint64_t scans = 0u;
    std::uint64_t cues_emitted = 0u;
    std::uint64_t land_latches = 0u;
    std::uint64_t heavy_land_latches = 0u;
    std::uint64_t loud_shots = 0u;
    std::uint64_t blasts = 0u;
    std::uint64_t suppressed_events = 0u;
    std::uint64_t loud_shot_cue_events = 0u;
    std::uint64_t glass_events = 0u;
};

class EarSystem {
public:
    EarSystem() noexcept {
        on_map_reset();
    }

    static bool valid_ent(int ent) noexcept {
        return ent >= 0 && ent < kMaxEnts;
    }

    // Full map / match reset (clears latches, ring, throttles, difficulty scalars, counters).
    void on_map_reset() noexcept {
        for (auto& l : latches_) l.reset();
        mask_ring_.clear();
        steps_range_pct_.fill(100);
        last_suppressed_ms_.fill(-1000000);
        last_loud_cue_ms_.fill(-1000000);
        counters_ = EarCounters{};
    }

    // Round reset (S&D / round-based): clears transient latches, mask ring, and shot throttles;
    // preserves connected bots' difficulty steps_range_pct_.
    void on_round_reset() noexcept {
        for (auto& l : latches_) l.reset();
        mask_ring_.clear();
        last_suppressed_ms_.fill(-1000000);
        last_loud_cue_ms_.fill(-1000000);
    }

    void on_death(int ent) noexcept {
        if (!valid_ent(ent)) return;
        latches_[static_cast<std::size_t>(ent)].reset();
        last_suppressed_ms_[static_cast<std::size_t>(ent)] = -1000000;
        last_loud_cue_ms_[static_cast<std::size_t>(ent)] = -1000000;
    }

    void on_spawn(int ent) noexcept {
        if (!valid_ent(ent)) return;
        latches_[static_cast<std::size_t>(ent)].reset();
        last_suppressed_ms_[static_cast<std::size_t>(ent)] = -1000000;
        last_loud_cue_ms_[static_cast<std::size_t>(ent)] = -1000000;
    }

    void on_disconnect(int ent) noexcept {
        if (!valid_ent(ent)) return;
        latches_[static_cast<std::size_t>(ent)].reset();
        last_suppressed_ms_[static_cast<std::size_t>(ent)] = -1000000;
        last_loud_cue_ms_[static_cast<std::size_t>(ent)] = -1000000;
        steps_range_pct_[static_cast<std::size_t>(ent)] = 100;
    }

    void set_steps_range(int ent, int pct) noexcept {
        if (!valid_ent(ent)) return;
        steps_range_pct_[static_cast<std::size_t>(ent)] = std::clamp(pct, 0, 200);
    }

    int steps_range(int ent) const noexcept {
        if (!valid_ent(ent)) return 100;
        return steps_range_pct_[static_cast<std::size_t>(ent)];
    }

    const LandLatch& latch(int ent) const noexcept {
        return latches_[static_cast<std::size_t>(ent)];
    }

    const NoiseMaskRing& mask_ring() const noexcept {
        return mask_ring_;
    }

    const EarCounters& counters() const noexcept {
        return counters_;
    }

    // Staggered 5 Hz schedule (every 4th 50 ms tick per bot).
    static bool should_scan_bot(int bot_ent, std::uint32_t tick_seq) noexcept {
        if (!valid_ent(bot_ent)) return false;
        return ((tick_seq + static_cast<std::uint32_t>(bot_ent)) % kScanStrideTicks) == 0u;
    }

    // 20 Hz frame_sync latch update for one player (catches 1-frame landings & straight-down drops).
    void sync_player(int ent, const MoverSnap& snap, std::int32_t now_ms) noexcept {
        if (!valid_ent(ent)) return;
        LandLatch& l = latches_[static_cast<std::size_t>(ent)];
        if (!snap.alive || !finite(snap.origin) || !finite(snap.vel)) {
            l.reset();
            return;
        }
        const float flat = flat_speed(snap.vel);
        if (!l.initialized) {
            l.initialized = true;
            l.was_on_ground = snap.on_ground;
            l.air_peak_z = snap.origin.z;
            l.prev_air_flat_ups = snap.on_ground ? 0.0f : flat;
            return;
        }
        if (!snap.on_ground) {
            if (l.was_on_ground) {
                l.air_peak_z = snap.origin.z;
                l.prev_air_flat_ups = flat;
            } else {
                if (snap.origin.z > l.air_peak_z) l.air_peak_z = snap.origin.z;
                if (flat > l.prev_air_flat_ups) l.prev_air_flat_ups = flat;
            }
            l.was_on_ground = false;
            return;
        }
        // Currently on ground: detect !was_on_ground -> on_ground landing transition!
        if (!l.was_on_ground) {
            const float drop_z = std::max(0.0f, l.air_peak_z - snap.origin.z);
            const bool vertical_drop = (drop_z >= kLandDropMinU);
            const bool fast_hop = (l.prev_air_flat_ups >= kLandAirRunUps);
            if (vertical_drop || fast_hop) {
                l.last_land_ms = now_ms;
                l.last_land_drop_z = drop_z;
                ++counters_.land_latches;
                if (drop_z >= kLandHeavyDropU) ++counters_.heavy_land_latches;
            }
            l.air_peak_z = snap.origin.z;
            l.prev_air_flat_ups = 0.0f;
            l.was_on_ground = true;
        }
    }

    // Raw gunfire hook (ANY player: friendly, enemy, or self). Only non-silenced shots push to NoiseMaskRing!
    void note_loud_shot(const V3& origin, std::int32_t now_ms, bool silenced) noexcept {
#ifndef EAR_MUTANT_SILENCED_MASKS
        if (silenced) return;
#else
        (void)silenced;
#endif
        mask_ring_.push(origin, now_ms, false);
        ++counters_.loud_shots;
    }

    // Explosion / detonation hook (ear_blast_v1: frags, semtex, C4, claymores, cars, streaks).
    void note_blast(const V3& origin, std::int32_t now_ms) noexcept {
        mask_ring_.push(origin, now_ms, true);
        ++counters_.blasts;
    }

    // Staggered 5 Hz footstep/landing/mantle scan for ONE listener bot. Strictly local (zero Belief writes).
    HearCue scan_listener(int listener_ent,
                          const std::array<MoverSnap, kMaxEnts>& snaps,
                          std::int32_t now_ms,
                          bool teambased,
                          const MenuDials& dials) noexcept {
        HearCue best{};
        if (!dials.active() || !valid_ent(listener_ent)) return best;
        const MoverSnap& me = snaps[static_cast<std::size_t>(listener_ent)];
        if (!me.alive || me.remote || !finite(me.origin) || !finite(me.vel)) return best;
        const int my_sr = steps_range_pct_[static_cast<std::size_t>(listener_ent)];
        if (my_sr <= 0) return best;

        ++counters_.scans;
        const bool masked = mask_ring_.is_masked(me.origin, now_ms, dials);

        for (int i = 0; i < kMaxEnts; ++i) {
            if (i == listener_ent) continue;
            const MoverSnap& mv = snaps[static_cast<std::size_t>(i)];
            if (!mv.alive) continue;
            if (teambased && mv.team == me.team) continue;

            const SoundKind kind = classify_mover(mv, latches_[static_cast<std::size_t>(i)], now_ms);
            if (kind == SoundKind::kNone) continue;

            const HearCue cand = evaluate_cue(
                listener_ent, i, kind, mv.origin, mv.perks0, me, my_sr, masked, dials, now_ms);
            if (cue_better(cand, best)) {
                best = cand;
            }
        }
        if (best.heard) ++counters_.cues_emitted;
        return best;
    }

    // Event-driven close suppressed shot (300 ms per-shooter throttle; local-only, zero minimap/Belief).
    // Returns number of opposing listeners who heard it and fills out_cues[0..count-1].
    int note_suppressed_shot(int shooter_ent,
                             int shooter_team,
                             const V3& shot_origin,
                             const std::array<MoverSnap, kMaxEnts>& snaps,
                             std::int32_t now_ms,
                             bool teambased,
                             const MenuDials& dials,
                             std::array<HearCue, kMaxEnts>& out_cues) noexcept {
        if (!dials.active() || !valid_ent(shooter_ent) || !finite(shot_origin)) return 0;
        if (dials.suppressed_base_range() <= 0.0f) return 0;

        std::int32_t& last_ms = last_suppressed_ms_[static_cast<std::size_t>(shooter_ent)];
#ifndef EAR_MUTANT_NO_SUPPRESSED_THROTTLE
        if (now_ms >= last_ms && (now_ms - last_ms) < kSuppressedCdMs) return 0;
#else
        (void)last_ms;
#endif
        last_ms = now_ms;
        ++counters_.suppressed_events;

        return emit_local_event(
            shooter_ent, shooter_team, SoundKind::kSuppressedShot, shot_origin,
            snaps, now_ms, teambased, dials, out_cues);
    }

    // Event-driven unsuppressed enemy gunfire glance cue (350 ms per-shooter throttle,
    // base 1550 u / ~39 m scaled by gunfire_range, exempt from NoiseMaskRing self-masking, works under
    // stock default dvars regardless of hearing_v2_on!). Local-only: zero BeliefEngine writes.
    int note_loud_shot_cues(int shooter_ent,
                            int shooter_team,
                            const V3& shot_origin,
                            const std::array<MoverSnap, kMaxEnts>& snaps,
                            std::int32_t now_ms,
                            bool teambased,
                            const MenuDials& dials,
                            std::array<HearCue, kMaxEnts>& out_cues) noexcept {
        if (!dials.senses_on || !dials.hearing_on || !valid_ent(shooter_ent) || !finite(shot_origin)) return 0;
        if (dials.loud_shot_base_range() <= 0.0f) return 0;

        std::int32_t& last_ms = last_loud_cue_ms_[static_cast<std::size_t>(shooter_ent)];
#ifndef EAR_MUTANT_NO_LOUD_SHOT_THROTTLE
        if (now_ms >= last_ms && (now_ms - last_ms) < kLoudShotCdMs) return 0;
#else
        (void)last_ms;
#endif
        last_ms = now_ms;
        ++counters_.loud_shot_cue_events;

#ifdef EAR_MUTANT_LOUD_SHOT_SELF_MASKS
        const bool bypass_mask = false;
#else
        const bool bypass_mask = true;
#endif
        return emit_local_event(
            shooter_ent, shooter_team, SoundKind::kLoudShot, shot_origin,
            snaps, now_ms, teambased, dials, out_cues, bypass_mask);
    }

    // Event-driven window glass break (base_range 850 u, cap 1600 u; local-only, zero Belief).
    // breaker_ent may be -1 if unknown; shooter_team used for opposing-team filter when teambased.
    int note_glass_break(int breaker_ent,
                         int breaker_team,
                         const V3& glass_origin,
                         const std::array<MoverSnap, kMaxEnts>& snaps,
                         std::int32_t now_ms,
                         bool teambased,
                         const MenuDials& dials,
                         std::array<HearCue, kMaxEnts>& out_cues) noexcept {
        if (!dials.active() || !finite(glass_origin)) return 0;
        ++counters_.glass_events;
        return emit_local_event(
            breaker_ent, breaker_team, SoundKind::kGlassBreak, glass_origin,
            snaps, now_ms, teambased, dials, out_cues);
    }

private:
    int emit_local_event(int src_ent,
                         int src_team,
                         SoundKind kind,
                         const V3& origin,
                         const std::array<MoverSnap, kMaxEnts>& snaps,
                         std::int32_t now_ms,
                         bool teambased,
                         const MenuDials& dials,
                         std::array<HearCue, kMaxEnts>& out_cues,
                         bool bypass_mask = false) noexcept {
        int n = 0;
        for (int i = 0; i < kMaxEnts; ++i) {
            if (i == src_ent) continue;
            const MoverSnap& me = snaps[static_cast<std::size_t>(i)];
            if (!me.alive || !me.is_bot || me.remote) continue;
            if (teambased && src_team != 0 && me.team == src_team) continue;
            const int my_sr = steps_range_pct_[static_cast<std::size_t>(i)];
            if (my_sr <= 0) continue;
            const bool masked = bypass_mask ? false : mask_ring_.is_masked(me.origin, now_ms, dials);
            const HearCue c = evaluate_cue(
                i, src_ent, kind, origin, 0u, me, my_sr, masked, dials, now_ms);
            if (c.heard) {
                out_cues[static_cast<std::size_t>(n++)] = c;
                ++counters_.cues_emitted;
            }
        }
        return n;
    }

    std::array<LandLatch, kMaxEnts> latches_{};
    NoiseMaskRing mask_ring_{};
    std::array<int, kMaxEnts> steps_range_pct_{};
    std::array<std::int32_t, kMaxEnts> last_suppressed_ms_{};
    std::array<std::int32_t, kMaxEnts> last_loud_cue_ms_{};
    EarCounters counters_{};
};

}  // namespace botear
