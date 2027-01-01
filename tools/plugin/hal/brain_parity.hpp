#pragma once
// brain_parity.hpp -- Shared GameTraits-parameterized C++20 BrainEngine parity core
// for MW3 (IW5), WaW (T4), and future CoD ports (docs/plans/waw-mw3-deep-parity-plan.md WS2).
//
// Pure engine-free C++20: zero Windows headers, zero engine pointers or raw VAs.
// Compiled identically into botnav.dll (MW3), botnav_t4.dll (WaW), and offline host tests.
//
// Canonical 5-function surface:
//   1. hal::build_human_context_and_buddy_meta()  -- BuddySlotMeta (is_backing_up, loud_pushing,
//                                                    per-game stealth perks) + botmode::HumanContext
//   2. hal::build_bot_mode_and_util_context()     -- friendly_in_blast_cone (140/420/180 u),
//                                                    dist_to_target_u, nearest_infected_dist_u
//   3. hal::step_tact_offangle_controller()       -- .btc1 off-angle selection, hold stepping,
//                                                    AngleBurnTable, ear-snap/stance rules
//   4. hal::populate_brain_tactical_cues()        -- ChokeReact, smoke_choke_warranted,
//                                                    utility_smoke_target, double_swing, ear_snap,
//                                                    friendly_overwatch, objective_pinned, S&D state
//   5. hal::apply_common_brain_settings()         -- shared BrainEngine Phase-A toggles/callbacks,
//                                                    strictly gating Phase-B dials behind
//                                                    enable_phase_b_dials (false on WaW Phase A!)

#include "game_traits.hpp"

#include "../botnav_brain.hpp"
#include "../botnav_mode_strategy.hpp"
#include "../botnav_tactical_pos.hpp"
#include "../botnav_btz.hpp"
#include "../botnav_btc1.hpp"
#include "../botnav_belief.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace botnav::hal {

// Per-game stealth perk check:
//   - MW3 (IW5): Dead Silence (perks0) || Assassin (perks1)
//   - WaW (T4):  Dead Silence (perks0 & 0x200) || Camouflage / specialty_gpsjammer (perks0 & 0x1)
template <class Traits = GameTraits>
inline bool has_stealth_perk_mask(std::uint32_t perks0, std::uint32_t perks1) noexcept {
    if ((perks0 & Traits::EarPerks::kDeadSilence) != 0u) return true;
    if ((perks1 & Traits::EarPerks::kAssassin) != 0u) return true;
    if constexpr (requires { Traits::has_camouflage_stealth(perks0); }) {
        if (Traits::has_camouflage_stealth(perks0)) return true;
    }
    return false;
}

// ============================================================================
// 1. Canonical HumanContext & BuddySlotMeta Builder
// ============================================================================

struct HumanSnapInput {
    bool          is_human                 = false;
    bool          alive                    = false;
    bool          is_silenced              = false;
    std::uint32_t perks0                   = 0u;
    std::uint32_t perks1                   = 0u;
    float         origin_x                 = 0.0f;
    float         origin_y                 = 0.0f;
    float         origin_z                 = 0.0f;
    float         vel_x                    = 0.0f;
    float         vel_y                    = 0.0f;
    float         view_yaw_deg             = 0.0f;
    std::int32_t  now_ms                   = 0;
    std::int32_t  last_unsilenced_fire_ms  = 0;      // >0 when recent unsilenced shot recorded

    // Optional HumanContext population (applied when out_hc != nullptr && update_human_ctx == true).
    bool          update_human_ctx         = false;
    bool          present                  = false;
    bool          same_team                = true;
    int           killstreak               = 0;
    bool          sprinting_to_pickup      = false;
    bool          carrying_objective       = false;
    bool          in_or_near_drop_zone     = false;
    bool          stealth_loadout_override = false;
    int           drop_zone_free_crates    = 0;
};

inline void build_human_context_and_buddy_meta(const HumanSnapInput& in,
                                               botmode::HumanContext* out_hc,
                                               botbrain::BuddySlotMeta* out_bm) noexcept {
    const bool stealth_kit = in.is_silenced || has_stealth_perk_mask(in.perks0, in.perks1);

    if (out_bm != nullptr) {
        botbrain::BuddySlotMeta bm{};
        bm.is_human    = in.is_human;
        bm.is_silenced = in.is_silenced;
        bm.perks0      = in.perks0;
        bm.perks1      = in.perks1;
        bm.view_yaw    = in.view_yaw_deg;
        bm.speed_xy    = std::sqrt(in.vel_x * in.vel_x + in.vel_y * in.vel_y);
        const float rad     = in.view_yaw_deg * (3.14159265f / 180.0f);
        const float fwd_dot = in.vel_x * std::cos(rad) + in.vel_y * std::sin(rad);
        bm.is_backing_up = (fwd_dot < -25.0f);
        if (in.is_human && in.alive) {
            const bool fired_loud =
                (in.last_unsilenced_fire_ms > 0) &&
                (in.now_ms >= in.last_unsilenced_fire_ms) &&
                ((in.now_ms - in.last_unsilenced_fire_ms) <= 4000);
            bm.loud_pushing = !stealth_kit && (bm.speed_xy >= 110.0f || fired_loud);
        }
        *out_bm = bm;
    }

    if (out_hc != nullptr && in.update_human_ctx) {
        botmode::HumanContext hc{};
        hc.present               = in.present;
        hc.alive                 = in.alive;
        hc.same_team             = in.same_team;
        hc.killstreak            = (in.killstreak < 0) ? 0 : in.killstreak;
        hc.origin                = botmode::Vec3f{in.origin_x, in.origin_y, in.origin_z};
        hc.sprinting_to_pickup   = in.sprinting_to_pickup;
        hc.carrying_objective    = in.carrying_objective;
        hc.in_or_near_drop_zone  = in.in_or_near_drop_zone;
        hc.stealth_loadout       = in.stealth_loadout_override || stealth_kit;
        hc.drop_zone_free_crates = (in.drop_zone_free_crates < 0) ? 0 : in.drop_zone_free_crates;
        *out_hc = hc;
    }
}

// ============================================================================
// 2. Canonical BotModeContext & BotUtilContext Builder (Blast-Cone Safety)
// ============================================================================

struct TeammateBlastSnap {
    int             slot   = -1;
    bool            active = false;
    bool            alive  = false;
    int             team   = 0;
    botbrain::Vec3f origin{};
};

struct BotModeUtilInput {
    int                      bot_ent                   = -1;
    int                      team                      = 0;
    bool                     teambased                 = true;
    bool                     util_on                   = true;
    botbrain::Vec3f          origin{};
    float                    view_yaw_deg              = 0.0f;
    bool                     has_target                = false;
    float                    live_vis_target_u         = -1.0f;
    bool                     have_enemy_pos            = false;
    botbrain::Vec3f          best_enemy_pos{};
    float                    best_enemy_u              = 9999.0f;
    float                    nearest_infected_u        = 9999.0f;
    bool                     update_planted_mine       = false;
    bool                     has_live_planted_mine     = false;
    bool                     update_target_flags       = false;
    bool                     target_behind_low_cover   = false;
    bool                     target_stunned_or_unaware = false;
    const TeammateBlastSnap* mates                     = nullptr;
    std::size_t              mate_count                = 0u;
};

inline void build_bot_mode_and_util_context(const BotModeUtilInput& in,
                                            botbrain::BotModeContext& mctx,
                                            botbrain::BotUtilContext& uctx) noexcept {
    mctx.nearest_infected_dist_u = in.nearest_infected_u;
    if (in.update_planted_mine) {
        mctx.has_live_planted_mine = in.has_live_planted_mine;
    }

    uctx.dist_to_target_u = (in.live_vis_target_u >= 0.0f)
        ? in.live_vis_target_u
        : ((in.has_target && in.have_enemy_pos) ? in.best_enemy_u : -1.0f);
    if (in.update_target_flags) {
        uctx.target_behind_low_cover   = in.target_behind_low_cover;
        uctx.target_stunned_or_unaware = in.target_stunned_or_unaware;
    }

    // Honest friendly_in_blast_cone check using public living teammate snapshots:
    //   - <= 140 u close proximity
    //   - <= 420 u forward cone (cos(40 deg) ~= 0.766) within enemy_dist + 120 u
    //   - <= 180 u around best_enemy_pos
    bool mate_in_cone = false;
    if (in.util_on && in.teambased &&
        (in.team == botbrain::kTeamAxis || in.team == botbrain::kTeamAllies) &&
        in.mates != nullptr && in.mate_count > 0u) {
        float dir_x = 1.0f;
        float dir_y = 0.0f;
        bool have_dir = false;
        if (in.have_enemy_pos) {
            const float ex   = in.best_enemy_pos.x - in.origin.x;
            const float ey   = in.best_enemy_pos.y - in.origin.y;
            const float elen = std::sqrt(ex * ex + ey * ey);
            if (elen > 1.0f) {
                dir_x    = ex / elen;
                dir_y    = ey / elen;
                have_dir = true;
            }
        }
        if (!have_dir) {
            const float rad = in.view_yaw_deg * (3.14159265f / 180.0f);
            dir_x = std::cos(rad);
            dir_y = std::sin(rad);
        }
        for (std::size_t j = 0u; j < in.mate_count; ++j) {
            const auto& sn = in.mates[j];
            if (!sn.active || !sn.alive || sn.slot == in.bot_ent || sn.team != in.team) continue;
            const float mx       = sn.origin.x - in.origin.x;
            const float my       = sn.origin.y - in.origin.y;
            const float mz       = sn.origin.z - in.origin.z;
            const float mdist_xy = std::sqrt(mx * mx + my * my);
            const float mdist    = std::sqrt(mx * mx + my * my + mz * mz);
            if (mdist <= 140.0f) {
                mate_in_cone = true;
                break;
            }
            if (mdist <= 420.0f && mdist_xy > 1.0f) {
                const float dot = (mx * dir_x + my * dir_y) / mdist_xy;
                if (dot >= 0.766f && (!in.have_enemy_pos || mdist <= in.best_enemy_u + 120.0f)) {
                    mate_in_cone = true;
                    break;
                }
            }
            if (in.have_enemy_pos) {
                const float bx = sn.origin.x - in.best_enemy_pos.x;
                const float by = sn.origin.y - in.best_enemy_pos.y;
                const float bz = sn.origin.z - in.best_enemy_pos.z;
                if (bx * bx + by * by + bz * bz <= 180.0f * 180.0f) {
                    mate_in_cone = true;
                    break;
                }
            }
        }
    }
    uctx.friendly_in_blast_cone = mate_in_cone;
}

// ============================================================================
// 3. Canonical .btc1 Off-Angle Controller & AngleBurnTable
// ============================================================================

struct WaistCoverCache {
    std::uint32_t goal_seq       = 0u;
    bool          valid          = false;
    bool          strip_to_stand = false;
};

struct TactOffAngleTable {
    bottact::AngleBurnTable                                     burns{};
    std::array<bottact::OffAngleHoldState, botbrain::kMaxBots>  hold{};
    std::array<bottact::OffAngleHoldOut, botbrain::kMaxBots>    out{};
    std::array<std::uint32_t, botbrain::kMaxBots>               seq{};
    std::uint32_t                                               seq_counter = 0x74000000u;
    std::array<std::uint8_t, botbrain::kMaxBots>                expired_zone{};
    std::array<std::uint32_t, botbrain::kMaxBots>               expired_seq{};
    std::array<WaistCoverCache, botbrain::kMaxBots>             waist_cover_cache{};
    std::uint64_t                                               holds_started  = 0u;
    std::uint64_t                                               arrived        = 0u;
    std::uint64_t                                               walk_expired   = 0u;
    std::uint64_t                                               burns_recorded = 0u;
    std::uint64_t                                               grass_crouches = 0u;

    TactOffAngleTable() noexcept {
        expired_zone.fill(botbrain::kNoZone);
    }

    void reset_hold(int bot_ent, bool clear_expired = false) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return;
        const std::size_t i = static_cast<std::size_t>(bot_ent);
        hold[i].reset();
        out[i] = bottact::OffAngleHoldOut{};
        waist_cover_cache[i] = WaistCoverCache{};
        if (clear_expired) {
            expired_zone[i] = botbrain::kNoZone;
            expired_seq[i]  = 0u;
        }
    }

    // Arrived-only, burn-disciplined off-angle burn (h-1222-005638-27b7):
    // never burn an unreached spot mid-transit (arrived_ms < 0), and honor archetype burn-discipline.
    bool record_burn_if_active(int bot_ent, std::int32_t now_ms,
                               bool style_on = false,
                               bool angle_burn_disciplined = true) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return false;
        const std::size_t i = static_cast<std::size_t>(bot_ent);
        if (!hold[i].active || hold[i].arrived_ms < 0) return false;
        if (style_on && !angle_burn_disciplined) return false;
        burns.record_burn(bot_ent, hold[i].pos, now_ms);
        hold[i].reset();
        out[i] = bottact::OffAngleHoldOut{};
        ++burns_recorded;
        return true;
    }

    void clear_bot(int bot_ent) noexcept {
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return;
        burns.clear_bot(bot_ent);
        reset_hold(bot_ent, true);
    }

    void clear_all(bool reset_counters = false) noexcept {
        burns.clear_all();
        for (auto& st : hold) st.reset();
        for (auto& ho : out) ho = bottact::OffAngleHoldOut{};
        expired_zone.fill(botbrain::kNoZone);
        expired_seq.fill(0u);
        waist_cover_cache.fill(WaistCoverCache{});
        if (reset_counters) {
            seq.fill(0u);
            holds_started  = 0u;
            arrived        = 0u;
            walk_expired   = 0u;
            burns_recorded = 0u;
            grass_crouches = 0u;
        }
    }
};

struct TactOffAngleIn {
    int                             bot_ent                = -1;
    std::int32_t                    now_ms                 = 0;
    bool                            vantage_active         = false;
    int                             tact_offangle_0_100    = 0;
    bool                            has_tact_style         = false;
    botstyle::TacticalPosStyleSlice tact_style{};
    // Phase-A WaW guardrail: when true, treats prone_use_level & hold_patience_level as legacy (-1)
    // so valid stance_pref == 2 holds are never clobbered and no new tactical prone is rolled.
    bool                            preserve_legacy_stance = false;
};

// Pure 2-zone incoming/cross-zone BTZ exit resolver (delegates to bottact::resolve_incoming_exit).
inline bool resolve_incoming_btz_exit(const botnav::btz::BtzGraph& btz,
                                      std::uint8_t hold_z,
                                      std::uint16_t watch_exit_idx,
                                      std::uint8_t* out_primary_z,
                                      std::uint8_t* out_bridge_z,
                                      botbrain::Vec3f* out_ec) noexcept {
    botbtc1::Vec3f ec{};
    if (!bottact::resolve_incoming_exit(btz, hold_z, watch_exit_idx, out_primary_z, out_bridge_z, &ec)) {
        return false;
    }
    if (out_ec) {
        *out_ec = botbrain::Vec3f{ec.x, ec.y, ec.z};
    }
    return true;
}

template <class BrainT>
inline bool step_tact_offangle_controller(BrainT& brain,
                                          const botnav::btz::BtzGraph* btz,
                                          const botbtc1::Btc1Store* btc1,
                                          const botnav::belief::BeliefEngine* belief,
                                          const TactOffAngleIn& in,
                                          const botbrain::BotBrainIn& bin,
                                          botbrain::BrainDecisionOut& dec,
                                          TactOffAngleTable& tbl) noexcept {
    if (in.bot_ent < 0 || in.bot_ent >= static_cast<int>(botbrain::kMaxBots)) return false;
    const std::size_t idx = static_cast<std::size_t>(in.bot_ent);
    auto& st = tbl.hold[idx];
    auto& ho = tbl.out[idx];
    ho = bottact::OffAngleHoldOut{};

    if (in.vantage_active || !dec.valid || !bin.alive || bin.remote_or_dead ||
        !btc1 || !btc1->loaded() || !btz || !btz->loaded() || !belief || !belief->loaded()) {
        st.reset();
        return false;
    }

    const std::uint32_t Z = btz->zone_count();
    const int bctx = belief->context_for_ent(in.bot_ent);
    if (bin.my_zone >= Z || bctx < 0) {
        st.reset();
        return false;
    }

    const std::uint8_t hold_z = (dec.target_zone < Z) ? dec.target_zone : bin.my_zone;
    const std::int32_t prone_lvl = in.preserve_legacy_stance
        ? botbrain::BrainEngine::kProneUseLegacy
        : brain.prone_use_level();
    const std::int32_t hold_pat_lvl = in.preserve_legacy_stance
        ? botbrain::BrainEngine::kHoldPatienceLegacy
        : brain.hold_patience_level();
    const bool dyn_hold = (hold_pat_lvl >= 0);

    const bool raw_ear_snap = brain.bot_holdout_ear_snap_active(in.bot_ent);
    const bool ear_bypass = dyn_hold
        ? (raw_ear_snap && bin.has_ear_cue && bin.ear_cue_zone == hold_z)
        : raw_ear_snap;
    const bool bypass_offangle =
        brain.bot_is_approach_overlook(in.bot_ent) ||
        botbrain::should_bypass_tact_offangle(
            dec.intent, dec.stance_pref, prone_lvl,
            brain.bot_mine_walk_pending(in.bot_ent),
            brain.poll_action(in.bot_ent).kind,
            ear_bypass,
            brain.is_infected_hunter_bot(in.bot_ent));
    if (bypass_offangle) {
        st.reset();
        return false;
    }

    const auto [ex_ptr, ex_n] = btz->exit_slice(hold_z);
    const bool adj_ear_boost = dyn_hold && bin.has_ear_cue &&
        in.now_ms >= bin.ear_cue_ms && (in.now_ms - bin.ear_cue_ms) <= 3500 &&
        bin.ear_cue_zone < Z && bin.ear_cue_zone != hold_z;
    const float ear_boost_val = bottact::kOffAngleMinWatchBelief + 0.04f;

    auto belief_with_ear = [&](std::uint8_t z) noexcept -> float {
        if (z >= Z) return 0.0f;
        float e = belief->expected_enemies(bctx, z);
        if (adj_ear_boost && z == bin.ear_cue_zone && e < ear_boost_val) {
            e = ear_boost_val;
        }
        return e;
    };
    auto max_rear_excluding = [&](std::uint8_t excl_a, std::uint8_t excl_b) noexcept -> float {
        float mr = 0.0f;
        for (std::size_t i = 0u; i < ex_n; ++i) {
            const std::uint8_t nz = ex_ptr[i].to_zone;
            if (nz >= Z || nz == hold_z || nz == excl_a || nz == excl_b) continue;
            const float e = belief->expected_enemies(bctx, nz);
            if (e > mr) mr = e;
        }
        return mr;
    };
    auto resolved_watch_e = [&](std::uint8_t primary_z, std::uint8_t bridge_z) noexcept -> float {
        const float ep = belief_with_ear(primary_z);
        const float eb = (bridge_z < Z) ? belief_with_ear(bridge_z) : 0.0f;
        return (eb > ep) ? eb : ep;
    };

    // Find hottest incoming approach exit strictly from fair BeliefEngine.
    std::uint16_t hot_exit_idx = botbtc1::kAnyWatchExit;
    std::uint8_t hot_from_z = botbrain::kNoZone;
    float hot_e = 0.0f;
    for (std::size_t i = 0u; i < ex_n; ++i) {
        const std::uint8_t nz = ex_ptr[i].to_zone;
        if (nz >= Z || nz == hold_z) continue;
        const float e = belief_with_ear(nz);
        if (e > hot_e) {
            std::uint16_t rev_idx = botbtc1::kAnyWatchExit;
            const auto* nzd = btz->zone(nz);
            if (nzd) {
                const auto [rev_ptr, rev_n] = btz->exit_slice(nz);
                for (std::size_t k = 0u; k < rev_n; ++k) {
                    if (rev_ptr[k].to_zone == hold_z) {
                        rev_idx = static_cast<std::uint16_t>(nzd->exit_start + k);
                        break;
                    }
                }
            }
            hot_e        = e;
            hot_from_z   = nz;
            hot_exit_idx = rev_idx;
        }
    }

    const bool is_holdout_primary = (dec.intent == botbrain::INTENT_HOLDOUT_PRIMARY);
    const std::uint32_t cur_hold_seq = dyn_hold ? brain.bot_holdout_seq(in.bot_ent) : 0u;

    if (!st.active || st.zone_id != static_cast<std::uint16_t>(hold_z)) {
        st.reset();
        const bool locked_expired_hold = dyn_hold && is_holdout_primary &&
            tbl.expired_zone[idx] == hold_z &&
            tbl.expired_seq[idx] == cur_hold_seq;
        const bool near_hold_zone = bottact::is_near_offangle_hold_zone(
            *btz, bin.my_zone,
            botbtc1::Vec3f{bin.origin.x, bin.origin.y, bin.origin.z},
            hold_z,
            botbtc1::Vec3f{dec.goal_pos.x, dec.goal_pos.y, dec.goal_pos.z});
        const bool is_ffa_mode = (brain.mode_id() == botmode::MODE_DM);
        if (!locked_expired_hold && near_hold_zone && in.tact_offangle_0_100 > 0 && hot_from_z < Z) {
            bottact::OffAngleSelectIn sel{};
            sel.bot_idx                = in.bot_ent;
            sel.zone_id                = static_cast<std::uint16_t>(hold_z);
            sel.watch_exit_idx         = hot_exit_idx;
            sel.tact_offangle_0_100    = in.tact_offangle_0_100;
            sel.watched_exit_expected  = hot_e;
            sel.rear_side_max_expected = max_rear_excluding(hot_from_z, botbrain::kNoZone);
            sel.now_ms                 = in.now_ms;
            sel.dynamic_drain          = dyn_hold;
            sel.is_ffa                 = is_ffa_mode;
            if (dyn_hold) {
                sel.style_enabled  = in.has_tact_style;
                sel.style          = in.tact_style;
                sel.patience_scale = (hold_pat_lvl == 0) ? 0.45f
                                   : ((hold_pat_lvl == 1) ? 0.72f
                                   : ((hold_pat_lvl == 2) ? 1.00f : 1.35f));
            }
            const int eff_offangle = sel.style_enabled ? sel.style.offangle_0_100 : sel.tact_offangle_0_100;
            const bool respect_burns = !sel.style_enabled || sel.style.angle_burn_disciplined;
            auto spot_belief_rear_ok = [&](const botbtc1::OffAngleSpot* sp,
                                           std::uint8_t* out_pz, std::uint8_t* out_bz,
                                           botbrain::Vec3f* out_ec_pt) noexcept -> bool {
                if (!sp) return false;
                std::uint8_t pz = botbrain::kNoZone, bz = botbrain::kNoZone;
                botbrain::Vec3f ec{};
                if (!resolve_incoming_btz_exit(*btz, hold_z, sp->watch_exit_idx, &pz, &bz, &ec)) {
                    return false;
                }
                const float spot_watch_e = resolved_watch_e(pz, bz);
                if (spot_watch_e < bottact::offangle_min_watch_belief(dyn_hold)) return false;
                if (bottact::offangle_rear_threat_blocks(
                        dyn_hold, is_ffa_mode, max_rear_excluding(pz, bz), spot_watch_e, false)) {
                    return false;
                }
                if (sel.style_enabled && sel.style.cqc_interior_vantage_only) {
                    const float dx = ec.x - sp->pos.x;
                    const float dy = ec.y - sp->pos.y;
                    if ((dx * dx + dy * dy) > (botstyle::kCornerRatLongSwapU * botstyle::kCornerRatLongSwapU)) {
                        return false;
                    }
                }
                if (out_pz) *out_pz = pz;
                if (out_bz) *out_bz = bz;
                if (out_ec_pt) *out_ec_pt = ec;
                return true;
            };

            // Pass 1: Primary direct hot_from_z -> hold_z spots
            bottact::OffAnglePick pick{};
            if (hot_exit_idx != botbtc1::kAnyWatchExit) {
                pick = bottact::select_offangle_spot(true, *btc1, sel, tbl.burns);
                if (pick.spot && !spot_belief_rear_ok(pick.spot, nullptr, nullptr, nullptr)) {
                    pick = bottact::OffAnglePick{};
                }
            }
            // Pass 2: Threat-directed cross-zone / self-zone-inverted scan (primary_z == hot_from_z || bridge_z == hot_from_z)
            if (!pick.spot && eff_offangle > 0) {
                const auto* slice_ptr = btc1->zone_off_angle_data(static_cast<std::uint16_t>(hold_z));
                const std::size_t slice_n = btc1->zone_off_angle_count(static_cast<std::uint16_t>(hold_z));
                const botbtc1::OffAngleSpot* best_sp = nullptr;
                std::uint8_t best_sc_u8 = 0u;
                for (std::size_t si = 0u; si < slice_n && slice_ptr != nullptr; ++si) {
                    const botbtc1::OffAngleSpot& sp = slice_ptr[si];
                    if (respect_burns && tbl.burns.is_burned(in.bot_ent, sp.pos, in.now_ms)) continue;
                    std::uint8_t pz = botbrain::kNoZone, bz = botbrain::kNoZone;
                    if (!spot_belief_rear_ok(&sp, &pz, &bz, nullptr)) continue;
                    if (pz != hot_from_z && bz != hot_from_z) continue;
                    if (!best_sp || sp.score_u8 > best_sc_u8) {
                        best_sp = &sp;
                        best_sc_u8 = sp.score_u8;
                    }
                }
                if (best_sp) {
                    pick.spot = best_sp;
                    pick.score = static_cast<float>(best_sc_u8) * (1.0f / 255.0f);
                    pick.hold_cap_ms = bottact::compute_scaled_offangle_hold_cap_ms(eff_offangle, sel);
                }
            }
            // Pass 3: Cold kAnyWatchExit fallback (pre-verified against resolved 2-zone belief & rear threat
            // so zero Tick-0 self-aborts and zero poisoned expired_zone locks can occur!)
            if (!pick.spot) {
                sel.watch_exit_idx = botbtc1::kAnyWatchExit;
                pick = bottact::select_offangle_spot(true, *btc1, sel, tbl.burns);
                if (pick.spot && !spot_belief_rear_ok(pick.spot, nullptr, nullptr, nullptr)) {
                    pick = bottact::OffAnglePick{};
                }
            }
            if (pick.spot) {
                bottact::begin_offangle_hold(st, pick, in.now_ms);
                tbl.seq[idx] = ++tbl.seq_counter;
                ++tbl.holds_started;
            }
        }
    }
    if (!st.active) return false;

    std::uint8_t primary_z = hot_from_z;
    std::uint8_t bridge_z = botbrain::kNoZone;
    botbrain::Vec3f watch_ec{};
    const bool have_ec = resolve_incoming_btz_exit(
        *btz, static_cast<std::uint8_t>(st.zone_id), st.watch_exit_idx,
        &primary_z, &bridge_z, &watch_ec);
    const float watch_e = resolved_watch_e(primary_z, bridge_z);

    bottact::OffAngleHoldStepIn step_in{};
    step_in.bot_idx                = in.bot_ent;
    step_in.now_ms                 = in.now_ms;
    step_in.watched_exit_expected  = watch_e;
    step_in.rear_side_max_expected = max_rear_excluding(primary_z, bridge_z);
    step_in.in_combat              = bin.has_target || (bin.visible_enemies > 0);
    step_in.target_in_watched_cone = !step_in.in_combat;
    step_in.is_ffa                 = (brain.mode_id() == botmode::MODE_DM);
    if (dyn_hold) {
        step_in.dynamic_drain = true;
        if (is_holdout_primary) {
            step_in.external_sync_cap_ms = brain.bot_holdout_remaining_safety_ms(in.bot_ent, in.now_ms);
        }
    }
    [&](auto& s) noexcept {
        if constexpr (requires { s.has_bot_pos; s.bot_pos; }) {
            s.bot_pos     = botbtc1::Vec3f{bin.origin.x, bin.origin.y, bin.origin.z};
            s.has_bot_pos = true;
        }
    }(step_in);

    const bool was_arrived = (st.arrived_ms >= 0);
    const std::int32_t walk_elapsed_ms = (in.now_ms > st.start_ms) ? (in.now_ms - st.start_ms) : 0;
    ho = bottact::step_offangle_hold(true, st, step_in, tbl.burns);
    if (!was_arrived && ho.arrived) {
        ++tbl.arrived;
    }
    if (!ho.active) {
        if (!was_arrived && walk_elapsed_ms >= bottact::offangle_max_walk_ms(dyn_hold)) {
            ++tbl.walk_expired;
        }
        if (dyn_hold && is_holdout_primary) {
            tbl.expired_zone[idx] = hold_z;
            tbl.expired_seq[idx]  = cur_hold_seq;
        }
        return false;
    }

    const std::int32_t prev_stance = dec.stance_pref;
    dec.target_zone = static_cast<std::uint8_t>(st.zone_id);
    dec.goal_pos    = botbrain::Vec3f{st.pos.x, st.pos.y, st.pos.z};
    dec.goal_radius = bottact::kOffAngleArrivalRadiusU;
    dec.goal_seq    = tbl.seq[idx];
    if (have_ec) {
        dec.has_look_pt = true;
        dec.look_mode   = botbody::kLookModeOverrideSoft;
        dec.look_pt     = botbrain::Vec3f{watch_ec.x, watch_ec.y, watch_ec.z + 50.0f};
    }

    const bool watch_far =
        have_ec &&
        ((watch_ec.x - st.pos.x) * (watch_ec.x - st.pos.x) +
         (watch_ec.y - st.pos.y) * (watch_ec.y - st.pos.y)) >= (175.0f * 175.0f);
    const std::uint32_t offangle_salt =
        0x4F46u ^ static_cast<std::uint32_t>(st.zone_id) ^ tbl.seq[idx];
    const bool wants_prone_roll =
        !in.preserve_legacy_stance && !ho.crouch_in_tall_grass && prone_lvl >= 2 && watch_far &&
        brain.wants_tactical_prone(in.bot_ent, bin, botbrain::BrainEngine::ProneContext::kAngleHold, offangle_salt);
    if (ho.crouch_in_tall_grass) {
        ++tbl.grass_crouches;
    }
    dec.stance_pref = botbrain::resolve_tact_offangle_stance(
        dec.intent, prev_stance, prone_lvl, ho.crouch_in_tall_grass, watch_far,
        brain.bot_choke_double_swing_active(in.bot_ent), wants_prone_roll);
    return true;
}

// ============================================================================
// 4. Canonical Brain Tactical Cues Populator
// ============================================================================

struct BrainTacticalCuesOut {
    bool                    valid                       = false;
    bool                    choke_react_ready           = false;
    bool                    has_choke_react             = false;
    botbrain::ChokeReactOut choke_react{};
    bool                    smoke_choke_warranted       = false;
    botbrain::Vec3f         smoke_choke_pos{};
    bool                    has_utility_smoke_target    = false;
    botbrain::Vec3f         utility_smoke_target{};
    bool                    choke_double_swing_active   = false;
    bool                    holdout_ear_snap_active     = false;
    bool                    friendly_overwatch_covering = false;
    bool                    objective_pinned            = false;
    bool                    forward_obj_perch           = false;
    bool                    sd_bomb_planted             = false;
    float                   sd_bomb_timer_s             = 0.0f;
    bool                    sd_bomb_is_defender         = false;
    botbrain::SdQuietState  sd_quiet{};
};

// ============================================================================
// 3b. Shared 2-Ray Waist-High Cover Crouch/Prone Downgrade (MW3 + WaW Parity)
// ============================================================================
// Differential eye_crouch (+40 u) vs eye_stand (+60 u) sightline check:
// downgrades crouched holdouts / .btc1 off-angles behind waist-high cover
// (crouch blocked AND stand open) to standing, while preserving tall-grass
// crouches, doorframe peeks (both blocked), and (when preserve_prone_holds=true
// in WaW Phase A) valid Heavy/Sniper/Marksman stance==2 prone holds.
// When opt_cache != nullptr and dec.goal_seq != 0u, caches the verdict per goal_seq
// so stationary holdouts do not repeat 2 rays every frame.

enum class WaistCoverStanceResult : std::uint8_t {
    kSkipped  = 0u,
    kKept     = 1u,
    kStripped = 2u,
};

struct WaistCoverStanceIn {
    int  bot_ent                    = -1;
    bool chosen_low_cover           = false;
    bool need_holdout_crouch_verify = false;
    bool strip_when_no_look_pt      = true;   // MW3 strips crouch if !has_look_pt; WaW sets false to keep holdout crouch
    bool preserve_prone_holds       = false;  // WaW Phase A: true keeps stance==2 Heavy/Sniper/Marksman prone holds intact
};

template <class BrainT, class LineOpenFn>
inline WaistCoverStanceResult apply_waist_cover_stance_downgrade(
    const BrainT& brain,
    const TactOffAngleTable& oa_tbl,
    const WaistCoverStanceIn& in,
    const botbrain::BotBrainIn& bin,
    botbrain::BrainDecisionOut& dec,
    LineOpenFn&& is_line_open,
    WaistCoverCache* opt_cache = nullptr,
    bool* out_cache_hit = nullptr) noexcept {
    if (out_cache_hit != nullptr) *out_cache_hit = false;
    if (in.bot_ent < 0 || in.bot_ent >= static_cast<int>(botbrain::kMaxBots)) {
        return WaistCoverStanceResult::kSkipped;
    }
    const std::size_t idx = static_cast<std::size_t>(in.bot_ent);
    const bool oa_active = oa_tbl.out[idx].active;
    const bool oa_grass  = oa_tbl.out[idx].crouch_in_tall_grass;
    const bool stance_eligible = in.preserve_prone_holds
        ? (dec.stance_pref == 1)
        : (dec.stance_pref >= 1);
    if (!dec.valid || !bin.alive || bin.remote_or_dead ||
        !stance_eligible || in.chosen_low_cover || dec.vantage_assigned ||
        brain.bot_mine_walk_pending(in.bot_ent) ||
        brain.poll_action(in.bot_ent).kind == botbrain::ACT_PLACE_MINE ||
        oa_grass) {
        return WaistCoverStanceResult::kSkipped;
    }
    const bool intent_eligible =
        (dec.intent == botbrain::INTENT_HOLDOUT_PRIMARY ||
         dec.intent == botbrain::INTENT_HOLDOUT_ROTATE ||
         (dec.intent == botbrain::INTENT_ANTICIPATE && oa_active));
    if (!intent_eligible || (!in.need_holdout_crouch_verify && !oa_active)) {
        return WaistCoverStanceResult::kSkipped;
    }
    const bool use_cache = (opt_cache != nullptr) && (dec.goal_seq != 0u);
    if (use_cache && opt_cache->valid && opt_cache->goal_seq == dec.goal_seq) {
        if (out_cache_hit != nullptr) *out_cache_hit = true;
        if (opt_cache->strip_to_stand) {
            dec.stance_pref = 0;  // waist-high cover blocks crouch without blocking stand -> stay standing
            return WaistCoverStanceResult::kStripped;
        }
        return WaistCoverStanceResult::kKept;
    }
    if (dec.has_look_pt) {
        const botbrain::Vec3f eye_crouch{
            dec.goal_pos.x, dec.goal_pos.y, dec.goal_pos.z + 40.0f};
        const botbrain::Vec3f eye_stand{
            dec.goal_pos.x, dec.goal_pos.y, dec.goal_pos.z + 60.0f};
        auto eval_ray = [&](const botbrain::Vec3f& a, const botbrain::Vec3f& b) noexcept -> botbrain::ShotLine {
            using Ret = std::decay_t<decltype(is_line_open(a, b))>;
            if constexpr (std::is_same_v<Ret, botbrain::ShotLine>) {
                return is_line_open(a, b);
            } else {
                return is_line_open(a, b) ? botbrain::ShotLine::Open : botbrain::ShotLine::Blocked;
            }
        };
        const botbrain::ShotLine crouch_hit = eval_ray(eye_crouch, dec.look_pt);
        if (crouch_hit == botbrain::ShotLine::Unknown) {
            // Trace skipped (budget exhausted) or faulted: keep stance for now, DO NOT cache!
            return WaistCoverStanceResult::kSkipped;
        }
        const bool crouch_open = (crouch_hit == botbrain::ShotLine::Open);
        botbrain::ShotLine stand_hit = botbrain::ShotLine::Open;
        if (!crouch_open) {
            stand_hit = eval_ray(eye_stand, dec.look_pt);
            if (stand_hit == botbrain::ShotLine::Unknown) {
                // Stand ray skipped/faulted: DO NOT cache a false-blocked verdict for the whole hold!
                return WaistCoverStanceResult::kSkipped;
            }
        }
        const bool stand_open = (stand_hit == botbrain::ShotLine::Open);
        const bool strip_now  = botbrain::should_strip_crouch_for_waist_cover(stand_open, crouch_open);
        if (use_cache) {
            opt_cache->valid          = true;
            opt_cache->goal_seq       = dec.goal_seq;
            opt_cache->strip_to_stand = strip_now;
        }
        if (strip_now) {
            dec.stance_pref = 0;  // waist-high cover blocks crouch without blocking stand -> stay standing
            return WaistCoverStanceResult::kStripped;
        }
        return WaistCoverStanceResult::kKept;
    }
    if (in.strip_when_no_look_pt) {
        if (use_cache) {
            opt_cache->valid          = true;
            opt_cache->goal_seq       = dec.goal_seq;
            opt_cache->strip_to_stand = true;
        }
        dec.stance_pref = 0;
        return WaistCoverStanceResult::kStripped;
    }
    return WaistCoverStanceResult::kSkipped;
}

template <class BrainT>
inline void populate_brain_tactical_cues(BrainT& brain,
                                         int bot_ent,
                                         int team,
                                         int bctx,
                                         std::int32_t now_ms,
                                         const botbrain::BotBrainIn& bin,
                                         const botbrain::BrainDecisionOut& dec,
                                         const botnav::btz::BtzGraph* btz,
                                         const botbrain::ChokeReactIn* opt_choke_in,
                                         BrainTacticalCuesOut& out) noexcept {
    out = BrainTacticalCuesOut{};
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return;

    out.valid                     = dec.valid;
    out.choke_react_ready         = brain.choke_react_ready(bot_ent, now_ms);
    if (opt_choke_in != nullptr) {
        out.choke_react     = brain.eval_choke_react(bot_ent, *opt_choke_in);
        out.has_choke_react = (out.choke_react.kind != botbrain::CHOKE_REACT_NONE);
    }
    out.choke_double_swing_active = brain.bot_choke_double_swing_active(bot_ent);
    out.holdout_ear_snap_active   = brain.bot_holdout_ear_snap_active(bot_ent);
    out.objective_pinned          = brain.bot_is_objective_pinned(bot_ent);
    out.forward_obj_perch         = brain.bot_is_forward_obj_perch(bot_ent);
    brain.sd_bomb_state(bot_ent, &out.sd_bomb_planted, &out.sd_bomb_timer_s, &out.sd_bomb_is_defender);
    out.sd_quiet                  = brain.sd_quiet_state(bot_ent, team);
    out.has_utility_smoke_target  = brain.query_utility_smoke_target(bot_ent, &out.utility_smoke_target);

    const std::uint32_t Z = (btz != nullptr && btz->loaded()) ? btz->zone_count() : 0u;
    if (dec.valid && dec.target_zone < Z) {
        out.friendly_overwatch_covering = brain.has_friendly_overwatch_covering(team, dec.target_zone, bot_ent);
    }

    if (dec.valid &&
        (dec.intent == botbrain::INTENT_OBJECTIVE || dec.intent == botbrain::INTENT_BREACH_PUSH) &&
        !bin.in_hands_busy && Z > 0u && bin.my_zone < Z && bctx >= 0) {
        const auto [ex_ptr, ex_n] = btz->exit_slice(bin.my_zone);
        for (std::size_t i = 0u; i < ex_n; ++i) {
            if (brain.smoke_choke_warranted(bctx, bin.my_zone, ex_ptr[i])) {
                out.smoke_choke_warranted = true;
                out.smoke_choke_pos = botbrain::Vec3f{
                    ex_ptr[i].center[0], ex_ptr[i].center[1], ex_ptr[i].center[2]};
                break;
            }
        }
    }
}

// ============================================================================
// 5. Canonical Shared BrainEngine Settings Sync (Phase-B Dials Guarded!)
// ============================================================================

struct CommonBrainSettings {
    // Shared Phase-A toggles
    bool live_cover       = false;
    bool hold_cover       = false;
    bool fire_spots       = true;
    bool low_clip_reload  = false;
    bool gun_swap_back    = true;
    bool frag_past_strike = false;
    bool no_empty_goal    = false;
    bool nearest_zone     = false;
    bool keep_mine_spot   = true;
    bool breach_wait      = false;
    bool hunt_spread      = true;
    int  route_spread_pct = 50;
    int  battlefront_v1   = 3;
    bool hearing_v2       = true;
    bool living_rework    = true;
    bool buddy_pairs      = true;
    bool buddy_human      = true;
    bool skill_sheet      = false;
    bool mode_strategy    = false;
    bool sd_def_offense   = false;
    bool tactical_utility = false;
    int  nade_tempo       = 1;
    bool play_nade        = true;
    bool ambush_prone     = false;
    bool foresight        = false;
    bool obj_tactics      = false;

    bool apply_living_cfg = true;
    bool grudge_on        = true;
    int  grudge_max       = 1;
    bool hunt_on          = true;
    int  hunt_streak      = 5;
    int  hunt_bots        = 2;

    bool apply_play_obj_mode = false;
    int  play_obj_mode       = 0;

    // Optional callbacks (wired when apply_callbacks == true)
    bool                                  apply_callbacks     = false;
    bool                                  force_callbacks     = false;
    botbrain::ShotLineFn                  live_cover_fn       = nullptr;
    void*                                 live_cover_user     = nullptr;
    botbrain::ShotLineFn                  hold_cover_fn       = nullptr;
    void*                                 hold_cover_user     = nullptr;
    botbrain::ShotLineFn                  fire_spots_fn       = nullptr;
    void*                                 fire_spots_user     = nullptr;
    botbrain::BrainEngine::LowCoverPtsFn  low_cover_fn        = nullptr;
    void*                                 low_cover_user      = nullptr;
    botbrain::BrainEngine::ZoneOfPosFn    obj_tactics_zone_fn = nullptr;
    void*                                 obj_tactics_user    = nullptr;
    bool                                  apply_cover_timer   = false;
    bool                                  cover_timer_on      = false;
    botbrain::CoverNowFn                  cover_now_fn        = nullptr;
    botbrain::CoverNoteFn                 cover_note_fn       = nullptr;
    void*                                 cover_timer_user    = nullptr;

    // Phase-B guarded dials:
    //   - MW3: enable_phase_b_dials = true  (syncs prone_use_level & hold_patience_level)
    //   - WaW Phase A: enable_phase_b_dials = false (leaves both untouched at -1 legacy!)
    bool         enable_phase_b_dials = false;
    std::int32_t prone_use_level      = botbrain::BrainEngine::kProneUseLegacy;
    std::int32_t hold_patience_level  = botbrain::BrainEngine::kHoldPatienceLegacy;
};

struct CommonBrainSettingsChanged {
    bool live_cover       = false;
    bool hold_cover       = false;
    bool fire_spots       = false;
    bool low_clip_reload  = false;
    bool gun_swap_back    = false;
    bool frag_past_strike = false;
    bool no_empty_goal    = false;
    bool nearest_zone     = false;
    bool keep_mine_spot   = false;
    bool breach_wait      = false;
    bool hunt_spread      = false;
    bool route_spread_pct = false;
    bool battlefront_v1   = false;
    bool hearing_v2       = false;
    bool living_rework    = false;
    bool buddy_pairs      = false;
    bool buddy_human      = false;
    bool skill_sheet      = false;
    bool mode_strategy    = false;
    bool sd_def_offense   = false;
    bool tactical_utility = false;
    bool nade_tempo       = false;
    bool play_nade        = false;
    bool ambush_prone     = false;
    bool foresight        = false;
    bool obj_tactics      = false;
    bool prone_use_level  = false;
    bool hold_patience    = false;
};

template <class BrainT>
inline void apply_common_brain_settings(BrainT& brain,
                                        const CommonBrainSettings& cfg,
                                        CommonBrainSettingsChanged* out_changed = nullptr) noexcept {
    CommonBrainSettingsChanged ch{};

    if (cfg.apply_callbacks) {
        if (cfg.force_callbacks || cfg.live_cover != brain.live_cover_on()) {
            brain.set_live_cover(cfg.live_cover, cfg.live_cover_fn, cfg.live_cover_user);
            ch.live_cover = true;
        }
        if (cfg.force_callbacks || cfg.hold_cover != brain.hold_cover_on()) {
            brain.set_hold_cover(cfg.hold_cover, cfg.hold_cover_fn, cfg.hold_cover_user);
            ch.hold_cover = true;
        }
        if (cfg.force_callbacks ||
            cfg.fire_spots != brain.fire_spots_on() ||
            cfg.low_cover_fn != brain.btc1_low_cover_fn()) {
            brain.set_fire_spots(cfg.fire_spots, cfg.fire_spots_fn, cfg.fire_spots_user,
                                 cfg.low_cover_fn, cfg.low_cover_user);
            ch.fire_spots = true;
        }
        if (cfg.force_callbacks || cfg.obj_tactics != brain.obj_tactics_on()) {
            brain.set_obj_tactics(cfg.obj_tactics, cfg.obj_tactics_zone_fn, cfg.obj_tactics_user);
            ch.obj_tactics = true;
        }
        if (cfg.apply_cover_timer && (cfg.force_callbacks || cfg.cover_timer_on != brain.cover_timer_on())) {
            brain.set_cover_timer(cfg.cover_timer_on ? cfg.cover_now_fn : nullptr,
                                  cfg.cover_timer_on ? cfg.cover_note_fn : nullptr,
                                  cfg.cover_timer_user);
        }
    }

    if (cfg.low_clip_reload != brain.low_clip_reload_on()) {
        brain.set_low_clip_reload(cfg.low_clip_reload);
        ch.low_clip_reload = true;
    }
    if (cfg.gun_swap_back != brain.gun_swap_back_on()) {
        brain.set_gun_swap_back(cfg.gun_swap_back);
        ch.gun_swap_back = true;
    }
    if (cfg.frag_past_strike != brain.frag_past_strike_on()) {
        brain.set_frag_past_strike(cfg.frag_past_strike);
        ch.frag_past_strike = true;
    }
    if (cfg.no_empty_goal != brain.no_empty_goal_on()) {
        brain.set_no_empty_goal(cfg.no_empty_goal);
        ch.no_empty_goal = true;
    }
    if (cfg.nearest_zone != brain.nearest_zone_on()) {
        brain.set_nearest_zone(cfg.nearest_zone);
        ch.nearest_zone = true;
    }
    if (cfg.keep_mine_spot != brain.keep_mine_spot_on()) {
        brain.set_keep_mine_spot(cfg.keep_mine_spot);
        ch.keep_mine_spot = true;
    }
    if (cfg.breach_wait != brain.breach_wait_on()) {
        brain.set_breach_wait(cfg.breach_wait);
        ch.breach_wait = true;
    }
    if (cfg.hunt_spread != brain.hunt_spread_on()) {
        brain.set_hunt_spread(cfg.hunt_spread);
        ch.hunt_spread = true;
    }
    const int sp = (cfg.route_spread_pct < 0) ? 50 : ((cfg.route_spread_pct > 100) ? 100 : cfg.route_spread_pct);
    if (sp != brain.route_spread_pct()) {
        brain.set_route_spread_pct(sp);
        ch.route_spread_pct = true;
    }
    const int bf = (cfg.battlefront_v1 < 0) ? 0 : ((cfg.battlefront_v1 > 3) ? 3 : cfg.battlefront_v1);
    if (bf != brain.battlefront_v1()) {
        brain.set_battlefront_v1(bf);
        ch.battlefront_v1 = true;
    }
    if (cfg.hearing_v2 != brain.hearing_v2_on()) {
        brain.set_hearing_v2(cfg.hearing_v2);
        ch.hearing_v2 = true;
    }
    if (cfg.living_rework != brain.living_rework_on()) {
        brain.set_living_rework(cfg.living_rework);
        ch.living_rework = true;
    }
    if (cfg.buddy_pairs != brain.buddy_pairs_on()) {
        brain.set_buddy_pairs(cfg.buddy_pairs);
        ch.buddy_pairs = true;
    }
    if (cfg.buddy_human != brain.buddy_human_on()) {
        brain.set_buddy_human(cfg.buddy_human);
        ch.buddy_human = true;
    }
    if (cfg.skill_sheet != brain.skill_sheet_on()) {
        brain.set_skill_sheet(cfg.skill_sheet);
        ch.skill_sheet = true;
    }
    if (cfg.mode_strategy != brain.mode_strategy_on()) {
        brain.set_mode_strategy(cfg.mode_strategy);
        ch.mode_strategy = true;
    }
    if (cfg.sd_def_offense != brain.sd_def_offense_on()) {
        brain.set_sd_def_offense(cfg.sd_def_offense);
        ch.sd_def_offense = true;
    }
    if (cfg.tactical_utility != brain.tactical_utility_on()) {
        brain.set_tactical_utility(cfg.tactical_utility);
        ch.tactical_utility = true;
    }
    if (cfg.nade_tempo != brain.nade_tempo()) {
        brain.set_nade_tempo(cfg.nade_tempo);
        ch.nade_tempo = true;
    }
    if (cfg.play_nade != brain.play_nade_on()) {
        brain.set_play_nade(cfg.play_nade);
        ch.play_nade = true;
    }
    if (cfg.ambush_prone != brain.ambush_prone_on()) {
        brain.set_ambush_prone(cfg.ambush_prone);
        ch.ambush_prone = true;
    }
    if (cfg.foresight != brain.foresight_on()) {
        brain.set_foresight(cfg.foresight);
        ch.foresight = true;
    }
    if constexpr (requires { brain.set_play_obj_mode(cfg.play_obj_mode); }) {
        if (cfg.apply_play_obj_mode) {
            brain.set_play_obj_mode(cfg.play_obj_mode);
        }
    }
    if (cfg.apply_living_cfg) {
        brain.set_living_cfg(
            cfg.grudge_on, std::clamp(cfg.grudge_max, 1, 3),
            cfg.hunt_on, std::clamp(cfg.hunt_streak, 3, 15), std::clamp(cfg.hunt_bots, 1, 3));
    }

    // Phase-B guarded dials: ONLY synced when explicitly opted-in (MW3).
    // WaW Phase A keeps enable_phase_b_dials == false so both stay at -1 (legacy).
    if (cfg.enable_phase_b_dials) {
        const std::int32_t pl = std::clamp<std::int32_t>(cfg.prone_use_level, 0, 3);
        if (pl != brain.prone_use_level()) {
            brain.set_prone_use_level(pl);
            ch.prone_use_level = true;
        }
        const std::int32_t hl = std::clamp<std::int32_t>(cfg.hold_patience_level, 0, 3);
        if (hl != brain.hold_patience_level()) {
            brain.set_hold_patience_level(hl);
            ch.hold_patience = true;
        }
    }

    if (out_changed != nullptr) {
        *out_changed = ch;
    }
}

}  // namespace botnav::hal
