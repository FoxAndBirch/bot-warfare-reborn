// botnav_brain_glue.inl -- Wave 5a Native Tactical Brain & Drives/Emergence glue
// (Drives, Personality & Guardrailed Emergence v2).
//
// Included inside botnav_plugin.cpp's anonymous namespace AFTER botnav_body_glue.inl
// (botnav_brain.hpp is included at global scope). Zero new engine builtins or adapter
// wrappers: dispatches 8 flat ops over existing botnav_op_v1 / botnav_op_v2:
//   "brain_mode_v2"        (mode_flags, score_axis, score_allies, score_limit, time_left_ms,
//                           time_limit_ms, round_num, air_axis, air_allies, bomb_left_ms [, seed]) -> 1 | 0
//   "brain_obj_v2"         (slot_idx, kind, pos_vec3, radius, owner_team, progress_01, obj_flags,
//                           urgency, carrier_ent, deliver_pos_vec3, expire_ms, min_def, max_atk)   -> 1 | 0
//   "brain_spawn_prior_v2" (team_id, opp_spawn_vec3, mode)                                         -> 1 | 0
//   "brain_profile_v2"     (bot_ent, arch_id_or_str, skill_band, equip_mask, streak_ready_mask,
//                           streak_count, has_cqc_sec, has_aa, is_bomb_carrier, role_override)     -> 1 | 0
//   "brain_equip_v1"       (bot_ent, equip_mask, packed_streaks_and_flags)                         -> 1 | 0
//   "brain_chem_v1"        (["id" | arch_id_or_str [, team_id]]) -> chem_id | mult_float | [chem_id, m0..m19]
//   "brain_action_v1"      (bot_ent [, consume_01]) -> [act_kind, target_vec3, target_ent, param_int, action_seq]
//   "brain_lab_v1"         (bot_ent) -> its last brain inputs and result, 16 ints. Read-only, for lab tests
//   "brain_cover_line_v1"  (a_vec3, b_vec3 [, kind]) -> the cover checks' line test: 1 Open, 0 Blocked, -1 Unknown.
//                          kind 0 (or none): a hiding line, 1: a looking line. Read-only
//   "brain_spotting_line_v1" (a_vec3, b_vec3) -> spotting's own test without smoke: 1 seen, 0 blocked, -1 not known. Lab
//   "brain_list_line_v1"   (a_vec3, b_vec3) -> the hedge and blind list alone: 0 blocked, 1 slowed, 2 clear, -1 bad
//                          arguments. It ignores bots_veg_gate, and it counts and changes nothing. Lab
//   "brain_status_v1"      () -> diagnostic summary string
//
// Enforces all 4 mandatory pre-build safety locks:
// Canonical IW5 team_id: 0 = neutral/none, 1 = axis (ctx=0), 2 = allies (ctx=1) everywhere.
// brain_spawn_prior_v2 accumulates opposing spawn zones across calls (mode=1 clear+add,
//            mode=0 add, mode=2 commit -> calls BeliefEngine::seed_round_spawn_prior ONCE with full array).
// ACT_INTERACT_USE carries target_pt + hold_ms for thin GSC botaction("+activate") sink.
// BrainDecisionOut::goal_seq >= 0x40000001u (disjoint from GSC walk_ticket.seq); body_goal_v2
//            OR-preserves all GSC safety/hands flags (remote, hold_fire_hands, plant/defuse, stunned, flashed).
//   Fail-closed kill-switch: bots_native_brain (default 0) requires bots_native_brain==1 &&
//            bots_native_body==1 && bots_native_corridor==1 && bots_fast_move==1 && btz && belief loaded.
//
// bots_live_cover (0|1, default 0): a hurt bot's retreat spot must be hidden from where an enemy was last seen
//            (live cover selection).
// bots_hold_cover (0|1, default 0): a bot holding a flag, site, bomb or lane takes a hidden spot that still sees
//            what it guards (hold cover). Its own switch, with the same trace callback and frame cap.
// bots_low_clip_reload (0|1, default 1): a bot tops up a low clip when nobody is around. Explicit
//            0 disables it (e.g. lab A/B runs); with 1, the game's clip size and reload time are read.
// bots_gun_swap_back (0|1, default 1): a bot goes back to its main gun when nobody is around
//            (gun switch-back). It needs a pack whose scripts send bits 21 to 23 of brain_equip_v1.
// bots_frag_past_strike (0|1, default 0): a bot that keeps its airstrike can still throw its frag.
// bots_sky_guns (0|1|2, default 2): sky guns, 2 also with the sky class (class-changes-and-sky-guns.md,
//            anti-air launcher/LMG logic).
// bots_no_empty_goal (0|1, default 0): a bot without any other goal, and with its own area on its bad list, goes to
//            the nearest other area. Without one, it makes no decision. With 0, its goal is (0, 0, 0)
//            (diagnostic trace).
// bots_keep_mine_spot (0|1, default 0): a bot in its holdout keeps its mine spot (goals-and-movement 2.3). Not finished:
// see the top of botnav_brain.hpp. Read in refresh_brain_config().
// bots_breach_wait (0|1, default 0): a bot's breach wait starts its clock on arrival and keeps it (goals-and-movement 2.4).
// Not finished: see the top of botnav_brain.hpp. Read in refresh_brain_config().
// (Permanent core plumbing always ON in: tact_lowcover, tact_offangle, smoke_tactics=Full, route_split,
//  attack_roles, corner_pace, goal_flips, sd_fix.)
// bots_nearest_zone (0|1, default 0): a bot whose area isn't known decides from the nearest one. With 0, it decides
//            from area 0.

#include "botnav_cover_time.hpp"     // pure logic, offline-tested by cover_time_selftest.py; botnav only
#include "botnav_retreat_track.hpp"  // pure logic, offline-tested by retreat_track_selftest.py; botnav only
#include "botnav_spot_line.hpp"      // pure logic, offline-tested by spot_line_selftest.py; botnav only

namespace bodyg {
extern bool g_skill_sheet_on;
extern bool g_is_sd_gametype;
extern bool g_is_jugg_gametype;
extern botbody::BotProfile g_profiles[botbody::kBotBodyMaxSlots];
extern botstyle::BotCombatStyle g_style_v2[botbody::kBotBodyMaxSlots];
}  // namespace bodyg

int trace_body_eff_reload_ms(int bot_ent, int clip_ammo, int clip_size, bool by_shell, int fallback_reload_ms) noexcept;
bool trace_body_near_hot_corner(int bot_ent, int now_ms) noexcept;

namespace braing {

constexpr std::size_t kMaxSpawnPriorZones = 16u;

botrec::RecBrain g_brain;
botkit::KitManager g_kit;
std::array<std::uint64_t, botbrain::kMaxBots> g_kit_tok{};
botbrain::MatchStateIn g_match{};
bool g_tbag_on = false;
bool g_living_cfg_init = false;
bool g_living_grudge_on = true;
int g_living_grudge_max = 1;
bool g_living_hunt_on = true;
int g_living_hunt_streak = 5;
int g_living_hunt_bots = 2;
std::array<std::uint8_t, botbrain::kMaxBots> g_synced_mood{};
std::array<int, botbrain::kMaxBots> g_synced_nem{};
std::array<int, botbrain::kMaxBots> g_synced_mood_tgt{};

botkit::MapShape map_shape_from_btz() noexcept {
    if (!btzg::g_btz.loaded()) return botkit::MapShape::Normal;
    const std::uint32_t Z = btzg::g_btz.zone_count();
    float total_area = 0.0f;
    float roofed_area = 0.0f;
    for (std::uint32_t zi = 0u; zi < Z; ++zi) {
        const auto* zd = btzg::g_btz.zone(static_cast<std::uint8_t>(zi));
        if (!zd) continue;
        total_area += zd->walkable_area;
        if (zd->sky_exposure < 0.35f) roofed_area += zd->walkable_area;
    }
    const float roof_frac = (total_area > 0.0f) ? (roofed_area / total_area) : 0.0f;
    return botkit::classify_map_shape(total_area, roof_frac);
}

int kit_duration_ms(botsky::Kind k) noexcept {
    if (k == botsky::kGunnerOsprey) return 75000;
    if (k == botsky::kAc130 || k == botsky::kReaper) return 40000;
    return 60000;
}

int kit_find_ent_for_tok(std::uint64_t tok) noexcept {
    if (tok == 0u) return -1;
    for (int i = 0; i < static_cast<int>(botbrain::kMaxBots); ++i) {
        if (g_kit_tok[static_cast<std::size_t>(i)] == tok) return i;
    }
    return -1;
}
botbrain::BotProfileIn g_profiles[botbrain::kMaxBots] = {};
bool g_profile_set[botbrain::kMaxBots] = {};
bool g_last_human_meta[botbrain::kMaxBots] = {};

// Live telemetry caches for Mode Strategies v2, Tactical Utility v2.0, and honest 5 s public carrier pings
std::array<botbrain::BotModeContext, botbrain::kMaxBots> g_mode_ctx{};
std::array<botbrain::BotUtilContext, botbrain::kMaxBots> g_util_ctx{};
struct CarrierPingCache {
    std::int32_t               last_ping_ms = -100000;
    std::int32_t               last_obj_ms = -100000;
    int                        carrier_ent = -1;
    botmode::PublicCarrierPing ping{};
};
std::array<CarrierPingCache, 2> g_carrier_ping{};  // indexed by hunter team_to_ctx (0=axis, 1=allies)
std::array<botbrain::ObjectiveDescriptor, botbrain::kMaxObjectives> g_uav_objs{};
std::array<botmode::HumanContext, 2> g_uav_human_ctx{};
botrideuav::RideUavController g_ride_uav{};

void clear_carrier_pings() noexcept {
    g_carrier_ping.fill(CarrierPingCache{});
    g_brain.set_public_carrier_ping(botbrain::kTeamAxis, botmode::PublicCarrierPing{});
    g_brain.set_public_carrier_ping(botbrain::kTeamAllies, botmode::PublicCarrierPing{});
}

// Honest 5 s minimap ping cadence from enemy carrier objectives (never continuous live coords).
void update_carrier_ping_from_obj(const botbrain::ObjectiveDescriptor& desc, int now_ms) noexcept {
    if (desc.kind != botbrain::OBJ_ESCORT_CARRIER) return;
    if ((desc.obj_flags & botbrain::kObjFlagFriendlyOnly) != 0u) return;
    if (desc.owner_team != botbrain::kTeamAxis && desc.owner_team != botbrain::kTeamAllies) return;
    const int hunter_team = (desc.owner_team == botbrain::kTeamAxis) ? botbrain::kTeamAllies : botbrain::kTeamAxis;
    const int hctx = botbrain::detail::team_to_ctx(hunter_team);
    if (hctx < 0 || hctx > 1) return;
    auto& cache = g_carrier_ping[static_cast<std::size_t>(hctx)];
    cache.last_obj_ms = now_ms;
    bool carrier_assassin = false;
    if (desc.carrier_ent >= 0 && desc.carrier_ent < static_cast<int>(botbrain::kMaxBots)) {
        const auto& csn = eyesg::g_eyes.snap(desc.carrier_ent);
        carrier_assassin = (csn.perks1 & botbuddy::kPerkAssassinMask) != 0u;
    }
    const bool new_cycle = !cache.ping.has_ping ||
                           cache.carrier_ent != desc.carrier_ent ||
                           now_ms < cache.last_ping_ms ||
                           (now_ms - cache.last_ping_ms) >= 5000;
    if (new_cycle) {
        cache.last_ping_ms = now_ms;
        cache.carrier_ent = desc.carrier_ent;
        cache.ping.has_ping = true;
        cache.ping.ping_pos = botmode::Vec3f{desc.pos.x, desc.pos.y, desc.pos.z};
        cache.ping.ping_age_ms = 0u;
        cache.ping.carrier_assassin_pro = carrier_assassin;
        cache.ping.enemy_dest_pos = (desc.deliver_zone == botbrain::kNoZone)
            ? cache.ping.ping_pos
            : botmode::Vec3f{desc.deliver_pos.x, desc.deliver_pos.y, desc.deliver_pos.z};
    } else {
        cache.ping.ping_age_ms = static_cast<std::uint32_t>(now_ms - cache.last_ping_ms);
        cache.ping.carrier_assassin_pro = carrier_assassin;
    }
    g_brain.set_public_carrier_ping(hunter_team, cache.ping);
}

// Honest live Body/Eyes visible target distance (returns -1.0f when no live target is visible).
float live_visible_target_dist_u(int bot_ent, int now_ms, const botbrain::Vec3f& origin) noexcept {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return -1.0f;
    const auto& ce = bodyg::g_eyes_cache[bot_ent];
    if (!ce.has_tick || now_ms < ce.tick_ms || (now_ms - ce.tick_ms) > 500) return -1.0f;
    const int cnt = (ce.res.count < static_cast<int>(botnav::eyes::kMaxEnts))
        ? ce.res.count
        : static_cast<int>(botnav::eyes::kMaxEnts);
    float best_u = 1e30f;
    bool found = false;
    for (int k = 0; k < cnt; ++k) {
        const auto& c = ce.res.contacts[k];
        if (c.entnum < 0 || c.entnum >= static_cast<int>(botbrain::kMaxBots)) continue;
        if ((c.vis_flags & botnav::eyes::kVisVisible) == 0u) continue;
        float d = 0.0f;
        if (c.dist_sq > 0.0f) {
            d = std::sqrtf(c.dist_sq);
        } else {
            const float dx = c.last_seen_pos.x - origin.x;
            const float dy = c.last_seen_pos.y - origin.y;
            const float dz = c.last_seen_pos.z - origin.z;
            d = std::sqrtf(dx * dx + dy * dy + dz * dz);
        }
        if (d < best_u) {
            best_u = d;
            found = true;
        }
    }
    return found ? best_u : -1.0f;
}

// Honest native live enrichment before decide_bot(): uses only this bot's own admitted eyes/belief
// contacts for enemy distances and living teammate snapshots for blast-cone safety.
void enrich_live_mode_and_util(int bot_ent, int now_ms, int team, const botbrain::Vec3f& origin,
                               bool has_target, bool live_in_hard_cover) noexcept {
    const bool mode_on = g_brain.mode_strategy_on();
    const bool util_on = g_brain.tactical_utility_on();
    if (!mode_on && !util_on) return;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return;

    // 1. Advance or expire honest 5 s public carrier ping without refreshing position mid-cycle.
    if (mode_on) {
        const int hctx = botbrain::detail::team_to_ctx(team);
        if (hctx >= 0 && hctx <= 1) {
            auto& cache = g_carrier_ping[static_cast<std::size_t>(hctx)];
            if (cache.ping.has_ping) {
                if (now_ms < cache.last_obj_ms || (now_ms - cache.last_obj_ms) > 1500) {
                    cache = CarrierPingCache{};
                } else {
                    cache.ping.ping_age_ms = (now_ms >= cache.last_ping_ms)
                        ? static_cast<std::uint32_t>(now_ms - cache.last_ping_ms)
                        : 0u;
                }
                g_brain.set_public_carrier_ping(team, cache.ping);
            }
        }
    }

    auto& mctx = g_mode_ctx[static_cast<std::size_t>(bot_ent)];
    auto& uctx = g_util_ctx[static_cast<std::size_t>(bot_ent)];

    // 2. Honest dist_to_target_u & nearest_infected_dist_u from this bot's own admitted eyes contacts
    //    (with honest recent belief sighting fallback when eyes has no live contact).
    float best_enemy_u = 9999.0f;
    bool have_enemy_pos = false;
    botbrain::Vec3f best_enemy_pos{};
    float best_inf_u = 9999.0f;
    bool any_target_visible = false;
    bool head_only_peek = false;
    int32_t best_belief_age_ms = 999999;
    const bool check_infect = mode_on && (g_brain.mode_id() == botmode::MODE_INFECT) && !mctx.is_infected;

    const auto& ce = bodyg::g_eyes_cache[bot_ent];
    if (ce.has_tick && now_ms >= ce.tick_ms && (now_ms - ce.tick_ms) <= 500) {
        const int cnt = (ce.res.count < static_cast<int>(botnav::eyes::kMaxEnts))
            ? ce.res.count
            : static_cast<int>(botnav::eyes::kMaxEnts);
        for (int k = 0; k < cnt; ++k) {
            const auto& c = ce.res.contacts[k];
            if (c.entnum < 0 || c.entnum >= static_cast<int>(botbrain::kMaxBots)) continue;
            if ((c.vis_flags & botnav::eyes::kVisVisible) != 0u) {
                any_target_visible = true;
                if ((c.vis_flags & botnav::eyes::kVisHeadOnlyPeek) != 0u) {
                    head_only_peek = true;
                }
            }
            float d = 0.0f;
            if (c.dist_sq > 0.0f) {
                d = std::sqrtf(c.dist_sq);
            } else {
                const float dx = c.last_seen_pos.x - origin.x;
                const float dy = c.last_seen_pos.y - origin.y;
                const float dz = c.last_seen_pos.z - origin.z;
                d = std::sqrtf(dx * dx + dy * dy + dz * dz);
            }
            if (d < best_enemy_u) {
                best_enemy_u = d;
                best_enemy_pos = botbrain::Vec3f{c.last_seen_pos.x, c.last_seen_pos.y, c.last_seen_pos.z};
                have_enemy_pos = true;
            }
            if (check_infect) {
                const auto& esn = eyesg::g_eyes.snap(c.entnum);
                if (g_mode_ctx[static_cast<std::size_t>(c.entnum)].is_infected ||
                    (esn.team != botbrain::kTeamNone && esn.team != team)) {
                    if (d < best_inf_u) best_inf_u = d;
                }
            }
        }
    }

    if ((!have_enemy_pos || (check_infect && best_inf_u >= 9999.0f)) && beliefg::g_belief.loaded()) {
        const int bctx = beliefg::g_belief.context_for_ent(bot_ent);
        if (bctx >= 0) {
            for (int j = 0; j < static_cast<int>(botbrain::kMaxBots); ++j) {
                if (j == bot_ent) continue;
                const auto sq = beliefg::g_belief.last_sighting(bctx, j);
                if (!sq.ok || now_ms < sq.seen_ms || (now_ms - sq.seen_ms) > 2500) continue;
                const float dx = sq.feet.x - origin.x;
                const float dy = sq.feet.y - origin.y;
                const float dz = sq.feet.z - origin.z;
                const float d = std::sqrtf(dx * dx + dy * dy + dz * dz);
                if (!have_enemy_pos && d < best_enemy_u) {
                    best_enemy_u = d;
                    best_enemy_pos = botbrain::Vec3f{sq.feet.x, sq.feet.y, sq.feet.z};
                    best_belief_age_ms = now_ms - sq.seen_ms;
                    have_enemy_pos = true;
                }
                if (check_infect && (now_ms - sq.seen_ms) <= 1500) {
                    const auto& esn = eyesg::g_eyes.snap(j);
                    if (g_mode_ctx[static_cast<std::size_t>(j)].is_infected ||
                        (esn.team != botbrain::kTeamNone && esn.team != team)) {
                        if (d < best_inf_u) best_inf_u = d;
                    }
                }
            }
        }
    }

    // Recent LOS break check for safe over-cover C4 (OFFHAND_C4 runs full ballistic doorway/ceiling traces).
    const botbody::LastSeenHint lsh = bodyg::g_planner.last_seen_hint(bot_ent);
    const bool recent_lsh_2s = (lsh.valid && now_ms >= lsh.last_seen_ms && (now_ms - lsh.last_seen_ms) <= 2000);
    const bool recent_lsh_4s = (lsh.valid && now_ms >= lsh.last_seen_ms && (now_ms - lsh.last_seen_ms) <= 4000);
    const std::int32_t last_dmg_ms = eyesg::g_last_dmg_ms[static_cast<std::size_t>(bot_ent)];
    const bool recent_dmg_4s = (last_dmg_ms > 0 && now_ms >= last_dmg_ms && (now_ms - last_dmg_ms) <= 4000);
    const bool recent_pursuit_or_dmg = recent_lsh_4s || recent_dmg_4s;

    bool recent_los_break = false;
    if (!any_target_visible) {
        if (recent_lsh_2s) {
            const float dx = lsh.last_seen_pos.x - origin.x;
            const float dy = lsh.last_seen_pos.y - origin.y;
            const float dz = lsh.last_seen_pos.z - origin.z;
            const float d_lsh = std::sqrtf(dx * dx + dy * dy + dz * dz);
            if (d_lsh >= 185.0f && d_lsh <= 380.0f) {
                recent_los_break = true;
            }
            if (!have_enemy_pos) {
                best_enemy_u = d_lsh;
                best_enemy_pos = botbrain::Vec3f{lsh.last_seen_pos.x, lsh.last_seen_pos.y, lsh.last_seen_pos.z};
                have_enemy_pos = true;
            }
        } else if (have_enemy_pos && best_belief_age_ms <= 2000 &&
                   best_enemy_u >= 185.0f && best_enemy_u <= 380.0f) {
            recent_los_break = true;
        }
    }

    // 2 & 3. Canonical dist_to_target_u, nearest_infected_dist_u & friendly_in_blast_cone via hal::brain_parity.
    const bool teambased = (g_match.mode_flags & botbrain::kModeFlagTeambased) != 0u;
    std::array<botnav::hal::TeammateBlastSnap, botbrain::kMaxBots> mates{};
    std::size_t mate_n = 0u;
    if (util_on && teambased && (team == botbrain::kTeamAxis || team == botbrain::kTeamAllies)) {
        for (int j = 0; j < static_cast<int>(botbrain::kMaxBots); ++j) {
            if (j == bot_ent) continue;
            const auto& sn = eyesg::g_eyes.snap(j);
            if (!sn.active || !sn.alive || sn.team != team) continue;
            mates[mate_n++] = botnav::hal::TeammateBlastSnap{
                j, sn.active, sn.alive, sn.team,
                botbrain::Vec3f{sn.origin.x, sn.origin.y, sn.origin.z}};
        }
    }
    botnav::hal::BotModeUtilInput bmu{};
    bmu.bot_ent                   = bot_ent;
    bmu.team                      = team;
    bmu.teambased                 = teambased;
    bmu.util_on                   = util_on;
    bmu.origin                    = origin;
    bmu.view_yaw_deg              = eyesg::g_eyes.snap(bot_ent).viewangles.y;
    bmu.has_target                = has_target;
    bmu.live_vis_target_u         = live_visible_target_dist_u(bot_ent, now_ms, origin);
    bmu.have_enemy_pos            = have_enemy_pos;
    bmu.best_enemy_pos            = best_enemy_pos;
    bmu.best_enemy_u              = best_enemy_u;
    bmu.nearest_infected_u        = best_inf_u;
    bmu.update_target_flags       = true;
    bmu.target_behind_low_cover   = head_only_peek || recent_los_break;
    bmu.target_stunned_or_unaware = uctx.target_stunned_or_unaware;
    bmu.mates                     = mates.data();
    bmu.mate_count                = mate_n;
    botnav::hal::build_bot_mode_and_util_context(bmu, mctx, uctx);
    uctx.has_enemy_pos = bmu.have_enemy_pos;
    uctx.enemy_pos     = bmu.have_enemy_pos ? bmu.best_enemy_pos : botbrain::Vec3f{};

    // Live IW5 chase-bait inputs: require ACTUAL local cover (vantage/offangle/smoke cover OR <=72 u from a
    // zone cover anchor — never whole-zone presence!) AND a recent <=4 s personal sighting or damage cue!
    uctx.in_hard_cover = live_in_hard_cover;
    const std::uint8_t my_z_cov = beliefg::observer_zone_of_ent(bot_ent);
    bool near_local_cover = live_in_hard_cover;
    if (!near_local_cover && btzg::g_btz.loaded() && my_z_cov < btzg::g_btz.zone_count()) {
        const auto* zd_cov = btzg::g_btz.zone(my_z_cov);
        if (zd_cov != nullptr) {
            const std::uint32_t c_cnt = (zd_cov->cover_count < 2u) ? zd_cov->cover_count : 2u;
            for (std::uint32_t ci = 0u; ci < c_cnt; ++ci) {
                const float cdx = origin.x - zd_cov->cover_pos[ci][0];
                const float cdy = origin.y - zd_cov->cover_pos[ci][1];
                const float cdz = std::fabs(origin.z - zd_cov->cover_pos[ci][2]);
                if ((cdx * cdx + cdy * cdy) <= (72.0f * 72.0f) && cdz <= 56.0f) {
                    near_local_cover = true;
                    break;
                }
            }
        }
    }
    uctx.behind_hard_cover = (!any_target_visible && near_local_cover && recent_pursuit_or_dmg);
    if (have_enemy_pos && recent_pursuit_or_dmg && best_enemy_u < 9999.0f) {
        std::uint16_t wd = 0u;
        if (btzg::g_btz.loaded() && my_z_cov < btzg::g_btz.zone_count()) {
            const std::uint8_t ez = beliefg::zone_of_pos(best_enemy_pos.x, best_enemy_pos.y, best_enemy_pos.z);
            if (ez < btzg::g_btz.zone_count()) {
                const std::uint16_t wraw = btzg::g_btz.walk_time_ds(my_z_cov, ez);
                if (wraw != botbrain::kWalkUnreachable) wd = wraw;
            }
        }
        const float raw_ds = (best_enemy_u > 0.0f) ? (best_enemy_u / 19.0f) : 0.0f;
        const std::uint16_t dist_ds = static_cast<std::uint16_t>((raw_ds > 65000.0f) ? 65000.0f : raw_ds);
        uctx.chaser_walk_lead_ds = (wd > dist_ds) ? wd : dist_ds;
    } else {
        uctx.chaser_walk_lead_ds = 0u;
    }

    if (mode_on) g_brain.set_bot_mode_context(bot_ent, mctx);
    if (util_on || mode_on) g_brain.set_bot_util_context(bot_ent, uctx);
}

// multi-spawn accumulation buffers per team_ctx (0=axis, 1=allies)
std::uint8_t g_spawn_zones[2][kMaxSpawnPriorZones] = {};
std::uint32_t g_spawn_zone_cnt[2] = {0u, 0u};

bool g_native_brain_on = false;
int g_cfg_frame_ms = -1;
botspot::ListRule g_list_rule{};  // bots_cover_list_hide and bots_cover_list_look, both on if unset
bool g_spot_list_on = false;  // bots_veg_gate, as spotting's script reads it: does spotting use the hedge and blind list?
botnav::hal::TactOffAngleTable g_offangle_tbl{};

// Tactical Positioning v2 (bots_tact_lowcover=1): verified.btc1 low-cover candidate source for botfire::Search.
std::size_t btc1_low_cover_candidates(
    int bot_ent, std::uint8_t my_zone, const botbrain::Vec3f& bot_pos, const botfire::Enemy& enemy,
    std::array<botfire::V3, botfire::kMaxPoints>& out_pts, void*) noexcept {
    if (!btc1g::g_btc1.loaded()) return 0u;
    bottact::LowCoverQuery q{};
    q.zone_id = static_cast<std::uint16_t>(my_zone);
    q.bot_pos = botbtc1::Vec3f{bot_pos.x, bot_pos.y, bot_pos.z};
    q.enemy = enemy;
    q.tact_lowcover_0_100 = trace_body_tact_dials(bot_ent).lowcover;
    q.conservative_vehicles = true;  // Checkpoint A: keep conservative on Seatown sedans (<=44 u)
    return bottact::gather_low_cover_candidates(true, btc1g::g_btc1, q, out_pts);
}

void apply_tact_offangle(int bot_ent, int now_ms, const botbrain::BotBrainIn& bin,
                         botbrain::BrainDecisionOut* out_dec) {
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots) || !out_dec) return;
    botnav::hal::TactOffAngleIn tin{};
    tin.bot_ent                = bot_ent;
    tin.now_ms                 = now_ms;
    tin.vantage_active         = trace_body_vantage_active(bot_ent);
    tin.tact_offangle_0_100    = trace_body_tact_dials(bot_ent).offangle;
    tin.has_tact_style         = trace_body_tact_style(bot_ent, &tin.tact_style);
    tin.preserve_legacy_stance = false;
    botnav::hal::step_tact_offangle_controller(
        g_brain, &btzg::g_btz, &btc1g::g_btc1, &beliefg::g_belief,
        tin, bin, *out_dec, g_offangle_tbl);
}

void maybe_burn_arrived_offangle(int bot_ent, std::int32_t now_ms) noexcept {
    botstyle::TacticalPosStyleSlice style{};
    const bool style_on = trace_body_tact_style(bot_ent, &style);
    (void)g_offangle_tbl.record_burn_if_active(
        bot_ent, now_ms, style_on, style.angle_burn_disciplined);
}
// Smoke v2 Stages 1-3 (permanent Full v2 in)
botsmoke::SmokeTable g_smoke_table{};
botsmoke::SuppressionTable g_smoke_suppress{};
botsmoke::LaneHoldTable g_smoke_lane{};
struct SmokeBotState {
    std::int32_t redirect_until_ms = 0;
    std::uint8_t redirect_from_zone = botbrain::kNoZone;
    std::uint8_t redirect_zone = botbrain::kNoZone;
    botbrain::Vec3f redirect_pos{};
    std::uint32_t redirect_seq = 0u;
    bool in_hard_cover = false;
    bool in_lane_hold = false;
    std::int32_t last_throw_ms = -100000;
    std::int32_t last_skip_ms = -100000;
    botbrain::BrainActionOut pending_throw{};
};
std::array<SmokeBotState, botbrain::kMaxBots> g_smoke_bot{};
std::uint32_t g_smoke_seq_counter = 0x70000000u;
struct SmokeTacticsCounters {
    std::uint64_t smokes_added = 0u;
    std::uint64_t step_outs = 0u;
    std::uint64_t hold_hard_cover = 0u;
    std::uint64_t lane_holds = 0u;
    std::uint64_t lane_rotates = 0u;
    std::uint64_t throws_suppressed = 0u;
    std::uint64_t throws_emitted = 0u;
};
SmokeTacticsCounters g_smoke_c{};

bool smoke_world_clear(const botsmoke::Vec3f& a, const botsmoke::Vec3f& b, void*) {
    const sightg::Bullet bt = sightg::bullet(
        Vec3{a.x, a.y, a.z}, Vec3{b.x, b.y, b.z},
        sightg::kNoEntity, static_cast<int>(sightg::kVisualSolidBits));
    if (std::strcmp(bt.surface, "fault") == 0) return false;
    return !bt.start_solid && !(bt.fraction < 1.0f);
}

botsmoke::BotTask classify_smoke_task(const botbrain::BrainDecisionOut& dec) noexcept {
    switch (dec.intent) {
        case botbrain::INTENT_HOLDOUT_PRIMARY: return botsmoke::BotTask::kOverwatch;
        case botbrain::INTENT_HOLDOUT_ROTATE:  return botsmoke::BotTask::kGuardPost;
        case botbrain::INTENT_ANTICIPATE:      return botsmoke::BotTask::kHoldAngle;
        case botbrain::INTENT_OBJECTIVE:       return botsmoke::BotTask::kCapObjective;
        case botbrain::INTENT_COVER_RETREAT:
        case botbrain::INTENT_STREAK_SHELTER:  return botsmoke::BotTask::kReloadOrHealInCover;
        default:                               return botsmoke::BotTask::kRoam;
    }
}

void apply_smoke_tactics(int bot_ent, int now_ms, const botbrain::BotBrainIn& bin,
                         botbrain::BrainDecisionOut* out_dec) {
    if (!out_dec || !out_dec->valid || !bin.alive || bin.remote_or_dead) {
        return;
    }
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return;
    g_smoke_table.prune_expired(now_ms);
    g_smoke_suppress.prune_expired(now_ms);

    auto& sb = g_smoke_bot[bot_ent];
    const botsmoke::BotTask task = classify_smoke_task(*out_dec);
    const bool has_thermal = g_profiles[bot_ent].has_thermal;
    const botsmoke::Vec3f bot_eye{bin.origin.x, bin.origin.y, bin.origin.z + 60.0f};
    const std::uint32_t Z = btzg::g_btz.loaded() ? btzg::g_btz.zone_count() : 0u;
    const int bctx = beliefg::g_belief.loaded() ? beliefg::g_belief.context_for_ent(bot_ent) : -1;

    // Resolve per-bot SmokeStyleSlice (from live composed style_v2, or LobbyStyleMod fallback when chemistry_v2 is ON).
    botstyle::SmokeStyleSlice smoke_style{};
    bool smoke_style_ready = false;
    float smoke_habits = 65.0f;
    float smoke_gs = 65.0f;
    if (bodyg::g_profiles[bot_ent].has_skill_v32) {
        smoke_habits = bodyg::g_profiles[bot_ent].skill_v32.habits;
        smoke_gs = bodyg::g_profiles[bot_ent].skill_v32.game_sense;
    }
    if (bodyg::g_profiles[bot_ent].has_style_v2) {
        smoke_style = bodyg::g_style_v2[bot_ent].smoke;
        smoke_style_ready = true;
    } else if (g_brain.chemistry_v2_on()) {
        const botstyle::LobbyStyleMod lmod = g_brain.style_mod_for_team(bin.team);
        if (lmod.active) {
            botstyle::KitWeaponInput kw_fb{};
            kw_fb.perks.has_thermal = has_thermal;
            const botstyle::KitCombatProfile kcp = botstyle::build_kit_combat_profile(kw_fb);
            botstyle::SkillStyleInput sk_fb{};
            sk_fb.habits = smoke_habits;
            sk_fb.game_sense = smoke_gs;
            smoke_style = botstyle::compose_combat_style(
                static_cast<std::uint8_t>(g_profiles[bot_ent].archetype), kcp, sk_fb,
                false, botstyle::CombatMoveTuning{}, &lmod).smoke;
            smoke_style_ready = true;
        }
    }

    extern std::uint64_t g_match_seed;
    auto smoke_roll_01 = [&](std::uint32_t salt) noexcept -> float {
        std::uint64_t h = g_match_seed ^
                          (static_cast<std::uint64_t>(bot_ent + 1) * 0x9E3779B97F4A7C15ull) ^
                          (static_cast<std::uint64_t>(static_cast<std::uint32_t>(now_ms / 2000)) * 0xBF58476D1CE4E5B9ull) ^
                          (static_cast<std::uint64_t>(salt) * 0x94D049BB133111EBull);
        h ^= (h >> 30);
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= (h >> 27);
        return static_cast<float>(h & 0xFFFFu) * (1.0f / 65536.0f);
    };

    // Archetype Style v2.0 + Lobby Chemistry v2 smoke push-through evaluation (anti-lemming killbox veto preserved).
    bool smoke_push_through = false;
    if (smoke_style_ready && g_smoke_table.active_count(now_ms) > 0) {
        botstyle::SmokePushContext push_ctx{};
        push_ctx.close_threat_or_obj =
            (task == botsmoke::BotTask::kCapObjective) ||
            (out_dec->intent == botbrain::INTENT_BREACH_PUSH) ||
            (out_dec->intent == botbrain::INTENT_BELIEF_HUNT) ||
            (out_dec->intent == botbrain::INTENT_BLOODLUST_PUSH) ||
            (bctx >= 0 && out_dec->target_zone < Z &&
             beliefg::g_belief.expected_enemies(bctx, out_dec->target_zone) >= 0.30f);
        push_ctx.in_active_killbox =
            (bctx >= 0 && bin.my_zone < Z && beliefg::g_belief.killbox_at(bctx, bin.my_zone) >= 1.5f) ||
            (bctx >= 0 && out_dec->target_zone < Z && beliefg::g_belief.killbox_at(bctx, out_dec->target_zone) >= 1.5f);
        push_ctx.recent_smoke_exit_death =
            (bctx >= 0 && bin.my_zone < Z && beliefg::g_belief.attrition_at(bctx, bin.my_zone) >= 1.5f);
        push_ctx.roll_0_1 = smoke_roll_01(static_cast<std::uint32_t>(bin.my_zone) + 17u);

        botstyle::LmgSmokeSuppressContext lmg_ctx{};
        lmg_ctx.clip_ammo = bin.clip_ammo;
        lmg_ctx.ms_since_saw_enemy_enter_smoke = (bin.has_target || bin.visible_enemies > 0) ? 0 : -1;
        lmg_ctx.is_silenced = eyesg::g_frame_optics_valid[bot_ent] && eyesg::g_frame_optics[bot_ent].is_silenced;
        lmg_ctx.is_sd_mode = bodyg::g_is_sd_gametype;

        const auto eng = botsmoke::evaluate_smoke_engagement(
            botsmoke::Mode::kFull, smoke_style, push_ctx, lmg_ctx);
        smoke_push_through = (eng.push_decision == botstyle::SMOKE_DECISION_PUSH_THROUGH);
    }

    // ----  Behaviors 2 & 3 (modes 1 & 2): blinded rear step-out & lane-blocked hold/rotate
    // (Skipped when Lobby/Archetype smoke_push_through allows pressing through non-killbox smoke.)
    if (!smoke_push_through && Z > 0u && bin.my_zone < Z && botsmoke::is_sight_dependent_hold(task)) {
        // Keep an active, still-unblinded step-out/rotate redirect intact while leaving the origin zone (no 20 Hz replan/counter spam).
        const bool redirect_live = (sb.redirect_until_ms > now_ms && sb.redirect_zone < Z &&
                                    bin.my_zone == sb.redirect_from_zone && bin.my_zone != sb.redirect_zone);
        const bool redirect_clear = redirect_live &&
            !botsmoke::is_any_smoke_blinding(
                botsmoke::Vec3f{sb.redirect_pos.x, sb.redirect_pos.y, sb.redirect_pos.z + 60.0f},
                false, g_smoke_table, now_ms, smoke_world_clear, nullptr);
        if (redirect_clear) {
            out_dec->target_zone = sb.redirect_zone;
            out_dec->goal_pos = sb.redirect_pos;
            out_dec->goal_radius = 48.0f;
            out_dec->goal_seq = sb.redirect_seq;
            sb.in_hard_cover = false;
            sb.in_lane_hold = false;
        } else {
        std::array<botsmoke::AdjArea, 16> adj{};
        int adj_n = 0;
        const auto [ex_ptr, ex_n] = btzg::g_btz.exit_slice(bin.my_zone);
        for (std::size_t i = 0u; i < ex_n && adj_n < static_cast<int>(adj.size()); ++i) {
            const std::uint8_t nz = ex_ptr[i].to_zone;
            if (nz >= Z || nz == bin.my_zone) continue;
            bool dup = false;
            for (int k = 0; k < adj_n; ++k) {
                if (adj[k].area_id == static_cast<std::int32_t>(nz)) { dup = true; break; }
            }
            if (dup) continue;
            const auto* nzd = btzg::g_btz.zone(nz);
            if (!nzd) continue;
            const bool has_cov = nzd->cover_count > 0u;
            const float* pt = has_cov ? nzd->cover_pos[0] : nzd->center;
            adj[adj_n++] = botsmoke::AdjArea{
                static_cast<std::int32_t>(nz),
                botsmoke::Vec3f{pt[0], pt[1], pt[2]},
                60.0f,
                has_cov,
            };
        }

        const bool has_threat = out_dec->has_look_pt;
        const botsmoke::Vec3f threat_pt =
            has_threat ? botsmoke::Vec3f{out_dec->look_pt.x, out_dec->look_pt.y, out_dec->look_pt.z}
                       : botsmoke::Vec3f{};
        const auto step_res = botsmoke::evaluate_blinded_step_out(
            botsmoke::Mode::kFull, bot_ent, task, bot_eye, has_thermal, static_cast<std::int32_t>(bin.my_zone),
            has_threat, threat_pt, adj.data(), adj_n, g_smoke_table, now_ms,
            smoke_world_clear, nullptr, g_smoke_suppress);
        if (step_res.action == botsmoke::StepOutAction::kStepOut &&
            step_res.target_area_id >= 0 && static_cast<std::uint32_t>(step_res.target_area_id) < Z) {
            const std::uint8_t tz = static_cast<std::uint8_t>(step_res.target_area_id);
            const auto* tzd = btzg::g_btz.zone(tz);
            if (tzd) {
                const float* pt = (tzd->cover_count > 0u) ? tzd->cover_pos[0] : tzd->center;
                sb.redirect_from_zone = bin.my_zone;
                sb.redirect_zone = tz;
                sb.redirect_pos = botbrain::Vec3f{pt[0], pt[1], pt[2]};
                sb.redirect_until_ms = step_res.suppress_expire_ms;
                sb.redirect_seq = ++g_smoke_seq_counter;
                sb.in_hard_cover = false;
                sb.in_lane_hold = false;
                out_dec->target_zone = sb.redirect_zone;
                out_dec->goal_pos = sb.redirect_pos;
                out_dec->goal_radius = 48.0f;
                out_dec->goal_seq = sb.redirect_seq;
                ++g_smoke_c.step_outs;
            }
        } else if (step_res.action == botsmoke::StepOutAction::kHoldHardCover) {
            sb.in_lane_hold = false;
            if (!sb.in_hard_cover) {
                sb.in_hard_cover = true;
                ++g_smoke_c.hold_hard_cover;
            }
        } else if (out_dec->has_look_pt) {
            sb.in_hard_cover = false;
            const botsmoke::Vec3f post_pt{out_dec->look_pt.x, out_dec->look_pt.y, out_dec->look_pt.z};
            const std::uint8_t pz = beliefg::zone_of_pos(out_dec->look_pt.x, out_dec->look_pt.y, out_dec->look_pt.z);
            const std::int32_t post_id = (pz < Z) ? static_cast<std::int32_t>(pz) : 0;
            const auto lane_res = botsmoke::evaluate_lane_blocked_hold(
                botsmoke::Mode::kFull, bot_ent, task, bot_eye, has_thermal, static_cast<std::int32_t>(bin.my_zone),
                post_id, post_pt, g_smoke_table, now_ms, smoke_world_clear, nullptr,
                g_smoke_lane, g_smoke_suppress, smoke_style_ready ? &smoke_style : nullptr);
            if (lane_res.action == botsmoke::LaneHoldAction::kHoldLaneFront) {
                if (!sb.in_lane_hold) {
                    sb.in_lane_hold = true;
                    ++g_smoke_c.lane_holds;
                }
            } else if (lane_res.action == botsmoke::LaneHoldAction::kDropHoldAndRotate) {
                sb.in_lane_hold = false;
                // Rotate to best unsuppressed adjacent zone with hard cover/overlook.
                std::uint8_t best_z = botbrain::kNoZone;
                for (int k = 0; k < adj_n; ++k) {
                    const std::int32_t az = adj[k].area_id;
                    if (g_smoke_suppress.is_suppressed(bot_ent, az, -1, now_ms)) continue;
                    const botsmoke::Vec3f ceye{adj[k].pos.x, adj[k].pos.y, adj[k].pos.z + 60.0f};
                    if (botsmoke::is_any_smoke_blinding(ceye, false, g_smoke_table, now_ms, smoke_world_clear, nullptr)) {
                        continue;
                    }
                    if (best_z == botbrain::kNoZone || adj[k].has_hard_cover) {
                        best_z = static_cast<std::uint8_t>(az);
                        if (adj[k].has_hard_cover) break;
                    }
                }
                if (best_z < Z) {
                    const auto* tzd = btzg::g_btz.zone(best_z);
                    if (tzd) {
                        const float* pt = (tzd->cover_count > 0u) ? tzd->cover_pos[0] : tzd->center;
                        sb.redirect_from_zone = bin.my_zone;
                        sb.redirect_zone = best_z;
                        sb.redirect_pos = botbrain::Vec3f{pt[0], pt[1], pt[2]};
                        sb.redirect_until_ms = lane_res.suppress_expire_ms;
                        sb.redirect_seq = ++g_smoke_seq_counter;
                        out_dec->target_zone = sb.redirect_zone;
                        out_dec->goal_pos = sb.redirect_pos;
                        out_dec->goal_radius = 48.0f;
                        out_dec->goal_seq = sb.redirect_seq;
                        ++g_smoke_c.lane_rotates;
                    }
                }
            } else {
                sb.in_lane_hold = false;
            }
        } else {
            sb.in_hard_cover = false;
            sb.in_lane_hold = false;
        }
        }
    } else {
        sb.in_hard_cover = false;
        sb.in_lane_hold = false;
    }

    // Zero ping-pong: if brain returned a suppressed spot while our step-out/rotate redirect is live, keep redirect.
    if (Z > 0u && sb.redirect_until_ms > now_ms && sb.redirect_zone < Z &&
        out_dec->target_zone < Z && out_dec->target_zone != sb.redirect_zone) {
        const std::int32_t cur_post =
            out_dec->has_look_pt
                ? static_cast<std::int32_t>(beliefg::zone_of_pos(out_dec->look_pt.x, out_dec->look_pt.y, out_dec->look_pt.z))
                : -1;
        if (g_smoke_suppress.is_suppressed(bot_ent, static_cast<std::int32_t>(out_dec->target_zone), cur_post, now_ms)) {
            out_dec->target_zone = sb.redirect_zone;
            out_dec->goal_pos = sb.redirect_pos;
            out_dec->goal_radius = 48.0f;
            out_dec->goal_seq = sb.redirect_seq;
        }
    }

    // ----  Behavior 1 (permanent Full v2): suppress harmful smoke throws & emit purposeful smoke throws
    {
        botsmoke::SmokeThrowContext sctx{};
        sctx.bot_eye = bot_eye;
        sctx.has_smoke_ammo = (g_profiles[bot_ent].equip_mask & botbrain::kEquipSmoke) != 0u;
        sctx.has_thermal = has_thermal;
        sctx.in_active_duel = bin.has_target && bin.visible_enemies > 0;
        sctx.has_clear_los_to_enemy = sctx.in_active_duel;
        sctx.enemy_dist_u = 9999.0f;
        if (sctx.in_active_duel) {
            const auto& ec = bodyg::g_eyes_cache[bot_ent];
            if (ec.has_tick && (now_ms - ec.tick_ms) <= 250) {
                for (int k = 0; k < ec.res.count; ++k) {
                    const auto& ct = ec.res.contacts[k];
                    if ((ct.vis_flags & botnav::eyes::kVisVisible) == 0u) continue;
                    const float d = botsmoke::dist2d(
                        bot_eye, botsmoke::Vec3f{ct.last_seen_pos.x, ct.last_seen_pos.y, ct.last_seen_pos.z});
                    if (d < sctx.enemy_dist_u) sctx.enemy_dist_u = d;
                }
            }
            if (sctx.enemy_dist_u > 9000.0f) sctx.enemy_dist_u = 500.0f;
        }
        const float smoke_hp_frac = static_cast<float>(bin.health) /
                                    static_cast<float>((bin.max_health > 0) ? bin.max_health : 100);
        sctx.retreating_low_hp = (out_dec->intent == botbrain::INTENT_COVER_RETREAT) ||
                                 (bin.health > 0 && smoke_hp_frac <= 0.45f) ||
                                 trace_body_under_fire_retreating(bot_ent);
        sctx.is_sniper_overwatch =
            (g_profiles[bot_ent].archetype == botbrain::ARCH_SNIPER ||
             g_profiles[bot_ent].archetype == botbrain::ARCH_MARKSMAN) &&
            botsmoke::is_sight_dependent_hold(task);
        sctx.has_watched_look_pt = out_dec->has_look_pt;
        sctx.watched_look_pt = botsmoke::Vec3f{out_dec->look_pt.x, out_dec->look_pt.y, out_dec->look_pt.z};
        if (smoke_style_ready) {
            sctx.style_enabled = true;
            sctx.style = smoke_style;
            sctx.habits_0_100 = smoke_habits;
            sctx.game_sense_0_100 = smoke_gs;
            sctx.throw_roll_0_1 = smoke_roll_01(static_cast<std::uint32_t>(out_dec->target_zone) + 53u);
            if (g_brain.chemistry_v2_on()) {
                sctx.lobby_smoke_mult = g_brain.profile_for_team(bin.team).overlook_smoke_mult;
            }
        }

        const bool has_legacy_smoke =
            (out_dec->action.kind == botbrain::ACT_THROW_TACTICAL && out_dec->action.param_int == 1);
        if (has_legacy_smoke) {
            sctx.has_legacy_candidate = true;
            sctx.legacy_target_pos =
                botsmoke::Vec3f{out_dec->action.target_pt.x, out_dec->action.target_pt.y, out_dec->action.target_pt.z};
        }
        botnav::hal::BrainTacticalCuesOut cues{};
        botnav::hal::populate_brain_tactical_cues(
            g_brain, bot_ent, bin.team, bctx, now_ms, bin, *out_dec,
            &btzg::g_btz, nullptr, cues);
        if (cues.has_utility_smoke_target) {
            sctx.has_overlook_watcher = true;
            sctx.overlook_watcher_pos = botsmoke::Vec3f{
                cues.utility_smoke_target.x, cues.utility_smoke_target.y, cues.utility_smoke_target.z};
        } else if (bctx >= 0 && out_dec->target_zone < Z) {
            const auto ovw = beliefg::g_belief.top_watcher_zone(bctx, out_dec->target_zone);
            if (ovw.ok && ovw.watch_danger >= 0.35f) {
                sctx.has_overlook_watcher = true;
                sctx.overlook_watcher_pos = botsmoke::Vec3f{ovw.look_pt.x, ovw.look_pt.y, ovw.look_pt.z};
            }
        }
        if (out_dec->intent == botbrain::INTENT_OBJECTIVE && !bin.in_hands_busy &&
            out_dec->action.kind == botbrain::ACT_NONE && out_dec->target_zone < Z &&
            !cues.friendly_overwatch_covering) {
            sctx.pushing_objective = true;
            // Keep objective_pos at goal_pos; cues.utility_smoke_target is already in overlook_watcher_pos
            // so maybe_shift_overlook() honors overlook_smoke_eagerness >= 0.35f and range bounds cleanly.
            sctx.objective_pos = botsmoke::Vec3f{out_dec->goal_pos.x, out_dec->goal_pos.y, out_dec->goal_pos.z};
            sctx.objective_cap_radius_u = (out_dec->goal_radius > 160.0f) ? out_dec->goal_radius : 160.0f;
            if (bctx >= 0) {
                sctx.objective_enemy_prob = beliefg::g_belief.expected_enemies(bctx, out_dec->target_zone);
                sctx.objective_contested =
                    beliefg::g_belief.zone_exposure(bctx, out_dec->target_zone, now_ms) >= 0.35f ||
                    beliefg::g_belief.killbox_at(bctx, out_dec->target_zone) >= 0.75f;
            }
        }
        if (out_dec->action.kind == botbrain::ACT_NONE && cues.smoke_choke_warranted) {
            sctx.crossing_hot_choke = true;
            sctx.choke_contested = true;
            sctx.choke_pos = botsmoke::Vec3f{
                cues.smoke_choke_pos.x, cues.smoke_choke_pos.y, cues.smoke_choke_pos.z};
        }

        if (!g_brain.play_nade_on()) {
            if (has_legacy_smoke) {
                out_dec->action = botbrain::BrainActionOut{};
                g_brain.clear_action(bot_ent);
            }
            sb.pending_throw = botbrain::BrainActionOut{};
            return;
        }

        const auto tr = botsmoke::evaluate_smoke_throw(
            botsmoke::Mode::kFull, sctx, g_smoke_table, now_ms, smoke_world_clear, nullptr);
        if (tr.action == botsmoke::ThrowAction::kSuppress && has_legacy_smoke) {
            out_dec->action = botbrain::BrainActionOut{};
            g_brain.clear_action(bot_ent);
            ++g_smoke_c.throws_suppressed;
        } else if (tr.action == botsmoke::ThrowAction::kNone &&
                   tr.reason == botsmoke::ThrowReason::kSkillRateSkipped &&
                   !has_legacy_smoke && out_dec->action.kind == botbrain::ACT_NONE &&
                   (now_ms - sb.last_skip_ms) >= 6000) {
            // Lock failed skill/chemistry roll on an actually eligible throw for 6s (no 2s re-roll spam).
            sb.last_skip_ms = now_ms;
        } else if (tr.action == botsmoke::ThrowAction::kThrow && !has_legacy_smoke &&
                   out_dec->action.kind == botbrain::ACT_NONE &&
                   (now_ms - sb.last_throw_ms) >= 6000 &&
                   (now_ms - sb.last_skip_ms) >= 6000) {
            botbrain::BrainActionOut act{};
            act.kind = botbrain::ACT_THROW_TACTICAL;
            act.param_int = 1;
            act.target_pt = botbrain::Vec3f{tr.target_pos.x, tr.target_pos.y, tr.target_pos.z};
            act.action_seq = ++g_smoke_seq_counter;
            out_dec->action = act;
            sb.pending_throw = act;
            sb.last_throw_ms = now_ms;
            ++g_smoke_c.throws_emitted;
        }
    }
}
std::uint64_t g_match_seed = 0ull;
std::string g_map_name;
int g_last_chem_ov = -1;
int g_prev_auto_chem = -1;       // session-persistent across map loads (never cleared in reset_state_only)
int g_map_prev_auto_chem = -1;   // snapshot of g_prev_auto_chem at map start for !g_seed_locked re-inits & round restarts
botbrain::Match1LobbyLatch g_match1_latch{}; // session-persistent Match-1 bw_lobby_seed / bw_lobby_chem_roll latch
bool g_last_unc_lobby = false;
bool g_seed_locked = false;
// Session-persistent round-restart tracker (free_scripts==0 in map_restart(true) round-based modes):
// preserves match seed, frozen map_prev_auto_chem, round_index, and Siege halftime side-bind across rounds.
bool g_round_restart_pending = false;
std::string g_round_restart_map;
std::uint64_t g_saved_round_seed = 0ull;
std::uint32_t g_saved_round_index = 0u;
int g_saved_init_blitz_team = botbrain::kTeamNone;
bool g_saved_siege_bound_once = false;
std::array<std::uint8_t, 2> g_saved_sd_def_last_pb{0u, 0u};
std::array<bool, 2> g_saved_sd_def_has_last{false, false};
std::array<std::uint8_t, 2> g_saved_sd_def_prev_hot{0u, 0u};
int g_saved_sd_def_team = botbrain::kTeamNone;
bool g_summary_logged = false;

inline void clear_saved_sd_def_state() noexcept {
    g_saved_sd_def_last_pb  = {0u, 0u};
    g_saved_sd_def_has_last = {false, false};
    g_saved_sd_def_prev_hot = {0u, 0u};
    g_saved_sd_def_team     = botbrain::kTeamNone;
}

inline void save_sd_def_state_on_round_shutdown() noexcept {
    for (int tc = 0; tc < 2; ++tc) {
        const std::size_t u = static_cast<std::size_t>(tc);
        g_saved_sd_def_last_pb[u]  = g_brain.last_sd_def_playbook(tc);
        g_saved_sd_def_has_last[u] = g_brain.has_last_sd_def_playbook(tc);
        g_saved_sd_def_prev_hot[u] = g_brain.prev_round_hot_site(tc);
    }
    int cur_def_team = botbrain::kTeamNone;
    if (g_brain.sd_def_plan_push_zone(botbrain::kTeamAxis, 0u) != botbrain::kNoZone) {
        cur_def_team = botbrain::kTeamAxis;
    } else if (g_brain.sd_def_plan_push_zone(botbrain::kTeamAllies, 0u) != botbrain::kNoZone) {
        cur_def_team = botbrain::kTeamAllies;
    } else if (g_brain.siege_side_bound_once()) {
        const int bteam = g_brain.siege_blitz_team();
        if (bteam == botbrain::kTeamAxis) cur_def_team = botbrain::kTeamAllies;
        else if (bteam == botbrain::kTeamAllies) cur_def_team = botbrain::kTeamAxis;
    } else {
        const int ldt = static_cast<int>(g_brain.last_sd_def_team());
        if (ldt == botbrain::kTeamAxis || ldt == botbrain::kTeamAllies) cur_def_team = ldt;
    }
    // Clear the non-defending team's stale attacker-lane memory on halftime side-swap.
    if (cur_def_team == botbrain::kTeamAxis) {
        g_saved_sd_def_prev_hot[1] = 0u;
        g_saved_sd_def_team = botbrain::kTeamAxis;
    } else if (cur_def_team == botbrain::kTeamAllies) {
        g_saved_sd_def_prev_hot[0] = 0u;
        g_saved_sd_def_team = botbrain::kTeamAllies;
    }
}

inline void restore_saved_sd_def_state() noexcept {
    const std::uint8_t def_team_u8 =
        (g_saved_sd_def_team == botbrain::kTeamAxis || g_saved_sd_def_team == botbrain::kTeamAllies)
            ? static_cast<std::uint8_t>(g_saved_sd_def_team) : 0u;
    g_brain.restore_round_sd_def_state(
        g_saved_sd_def_last_pb[0], g_saved_sd_def_last_pb[1],
        g_saved_sd_def_has_last[0], g_saved_sd_def_has_last[1],
        g_saved_sd_def_prev_hot[0], g_saved_sd_def_prev_hot[1],
        def_team_u8);
}

inline bool has_saved_round_state() noexcept {
    return g_saved_round_index > 0u || g_saved_siege_bound_once ||
           g_saved_sd_def_has_last[0] || g_saved_sd_def_has_last[1] ||
           g_saved_sd_def_prev_hot[0] != 0u || g_saved_sd_def_prev_hot[1] != 0u ||
           g_saved_sd_def_team != botbrain::kTeamNone;
}

std::uint64_t g_mode_calls = 0;
std::uint64_t g_obj_calls = 0;
std::uint64_t g_prior_commits = 0;
std::uint64_t g_prof_calls = 0;
std::uint64_t g_bad_arch_calls = 0;
std::uint64_t g_act_polls = 0;
long long g_us_total = 0;
long long g_us_worst = 0;

// Print-only: one rt_end row per retreat, and what live cover's lines answered.
botretreat::Track g_rt[botbrain::kMaxBots] = {};
botretreat::Counters g_rtc{};
struct CoverLines {
    std::uint64_t asked = 0u, open = 0u, blocked = 0u, solid = 0u, fault = 0u;
};
CoverLines g_cover_lines{};
// Diagnostic only (bots_cover_list_count 1): how many hiding spots are hidden only because of the
// hedge and blind list. `alone`: with the list every line is blocked, without it at least one is open. `unclear`:
// not every line is blocked now (the enemy's place can have moved a little since the check), or one isn't known.
struct ListAudit {
    std::uint64_t spots = 0u, alone = 0u, unclear = 0u;
};
ListAudit g_list_audit[botbrain::kSightUses][botbrain::kSpotAudits] = {};
// Diagnostic only (behind bots_frame_cost 1): per-search and per-frame cover search times.
botcovertime::Counter g_cover_time{};
long long cover_time_now(void*) noexcept { return micros(); }
void cover_time_note(std::uint32_t use, std::int32_t now_ms, long long us, bool is_search, void*) noexcept {
    g_cover_time.add(now_ms, us, is_search, use == botbrain::kSightHold);
}

// The engine traces each feature's lines cost, for the Derail sheet: each callback's `user` points at its own.
std::uint64_t g_sight_traces[botbrain::kSightUses] = {};
static_assert(botbrain::kSightRetreat == 0u && botbrain::kSightHold == 1u && botbrain::kSightFire == 2u &&
              botbrain::kSightSky == 3u && botbrain::kSightUses == 4u, "sight-trace table order");

// Low-clip reload telemetry. partial_starts counts with the switch off too: it shows whether bots top
// up without the rule. The clip size is read only with the switch on, so with it off every decision is unsized.
bool g_was_reloading[botbrain::kMaxBots] = {};
bool g_hold_reload_corner[botbrain::kMaxBots] = {};
std::uint64_t g_partial_starts = 0u;
std::uint64_t g_sized = 0u;
std::uint64_t g_unsized = 0u;

// Gun switch-back telemetry, switch on or off: brain_equip_v1 refreshes in which the bot is off its
// main gun (held), and in which it is and could also go back to it (ready).
std::uint64_t g_swap_held = 0u;
std::uint64_t g_swap_ready = 0u;

// (Bug #2 /): differential waist-high cover crouch-eye counters for Stage B verification.
std::uint64_t g_crouch_eye_kept = 0u;
std::uint64_t g_crouch_eye_stripped = 0u;

// Route split telemetry: corridor route calls made with its area costs. Kept here, because
// the body may be reset before this summary is printed.
std::uint64_t g_route_used = 0u;
std::uint64_t g_route_found = 0u;
long long g_route_us = 0;
long long g_route_worst = 0;

// brain_lab_v1: each bot's last brain inputs and result. Read-only: no decision reads it.
struct LabIn {
    bool set = false;
    int now_ms = 0;
    bool has_target = false;
    int visible = 0;
    int health = 0;
    botbrain::BrainDecisionOut out{};
    float pressure = 0.0f;
};
LabIn g_lab[botbrain::kMaxBots] = {};

void clear_lab(int ent) {
    if (ent >= 0 && ent < static_cast<int>(botbrain::kMaxBots)) g_lab[ent] = LabIn{};
}

int lab_int(float v) {
    return (std::isfinite(v) && std::fabs(v) < 1e9f) ? static_cast<int>(v) : 0;
}

// Closest (dmin) is -1 if the bot was never on the spot's floor. dend is the distance at the end.
void print_retreat(int ent, int now_ms, const botretreat::Row& r) {
    out_fmt("rt_end t %d bot %d seq %u r %.0f age %d d0 %.0f dmin %.1f dend %.1f why %s",
            now_ms, ent, r.seq, r.radius, r.age_ms, r.d0, r.dmin, r.dend, botretreat::end_name(r.end));
}

void cut_retreat(int ent, botretreat::End why, int now_ms) {
    if (ent < 0 || ent >= static_cast<int>(botbrain::kMaxBots)) return;
    botretreat::Row r{};
    if (botretreat::finish(g_rt[ent], g_rtc, why, now_ms, &r)) print_retreat(ent, now_ms, r);
}

const char* current_gametype() {
    if (!g_ready) return "";
    const char* gt = Dvar_GetString("g_gametype", "");
    return gt ? gt : "";
}

bool read_unc_lobby() {
    if (!g_ready) return false;
    if (bodyg::read_dvar_int("bots_skill_sheet", 0) < 1) return false;
    const char* sk = Dvar_GetString("bots_skill", "");
    return sk && botbrain::detail::str_ieq(sk, "unc");
}

bool read_chem_v2_on() {
    if (!g_ready) return true;
    return bodyg::read_dvar_int("bots_brain_chem_v2", 1) != 0;
}

int read_chem_override() {
    if (!g_ready) return -1;
    const int v = bodyg::read_dvar_int("bots_brain_chemistry", -1);
    if (v >= 0 && v < static_cast<int>(botbrain::CHEM_COUNT)) return v;
    return -1;
}

botbrain::Match1LobbyDvars read_match1_lobby_dvars() {
    botbrain::Match1LobbyDvars d{};
    if (!g_ready) return d;
    const char* s_seed = Dvar_GetString("bw_lobby_seed", "");
    if (s_seed && s_seed[0]) {
        char* end = nullptr;
        const unsigned long long v = std::strtoull(s_seed, &end, 10);
        if (end != s_seed && v > 0ull && v <= 0xFFFFFFFFull) {
            d.lobby_seed = static_cast<std::uint64_t>(v);
        }
    }
    const char* s_roll = Dvar_GetString("bw_lobby_chem_roll", "");
    if (s_roll && s_roll[0]) {
        char* end = nullptr;
        const long rv = std::strtol(s_roll, &end, 10);
        if (end != s_roll && rv >= 0L && rv < static_cast<long>(botbrain::CHEM_COUNT)) {
            d.lobby_chem_roll = static_cast<int>(rv);
        }
    }
    const char* s_map = Dvar_GetString("bw_lobby_chem_map", "");
    d.lobby_chem_map = s_map ? s_map : "";
    const char* s_gt  = Dvar_GetString("bw_lobby_chem_gt", "");
    d.lobby_chem_gt  = s_gt  ? s_gt  : "";
    return d;
}

std::uint64_t fnv1a_64(const char* s) {
    std::uint64_t h = 14695981039346656037ull;
    if (!s) return h;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
        h ^= static_cast<std::uint64_t>(*p);
        h *= 1099511628211ull;
    }
    return h;
}

std::uint64_t resolve_match_seed(const std::string& map) {
    if (g_ready) {
        const char* s = Dvar_GetString("bots_brain_seed", "");
        if (s && s[0]) {
            char* end = nullptr;
            const unsigned long long v = std::strtoull(s, &end, 10);
            if (end != s && v != 0ull) return static_cast<std::uint64_t>(v);
        }
    }
    std::uint64_t mix = static_cast<std::uint64_t>(GetTickCount64());
    mix ^= static_cast<std::uint64_t>(GetCurrentProcessId()) * 0x9E3779B97F4A7C15ull;
    mix ^= (g_map_generation + 1ull) << 32;
    mix ^= fnv1a_64(map.c_str());
    return mix ? mix : 0x51A6E500D15EA5Eull;
}

bool parse_archetype(unsigned arg_idx, botbrain::ArchetypeId* out) {
    if (!arg_given(arg_idx)) return false;
    const unsigned t = arg_type(arg_idx);
    if (t == kTypeInt) {
        const int v = Scr_GetInt(arg_idx);
        if (v >= 0 && v < static_cast<int>(botbrain::ARCH_COUNT)) {
            *out = static_cast<botbrain::ArchetypeId>(v);
            return true;
        }
        return false;
    }
    if (t == kTypeString) {
        const char* s = Scr_GetString(arg_idx);
        if (!s || !s[0]) return false;
        if (std::strcmp(s, "actual_bot") == 0) {
            *out = botbrain::ARCH_ACTUAL_BOT;
            return true;
        }
        for (std::uint8_t i = 0; i < botbrain::ARCH_COUNT; ++i) {
            const auto id = static_cast<botbrain::ArchetypeId>(i);
            if (std::strcmp(s, botbrain::BrainEngine::archetype_id_str(id)) == 0) {
                *out = id;
                return true;
            }
        }
    }
    return false;
}

// Would something solid stop a bullet from a to b? One engine trace, and more only when the first hit is mesh, which
// is stepped past. The mask leaves out characters, so a body never blocks. Glass counts as open. Solid and Fault
// mean "not known": never read them as Blocked, because an eye point inside a wall would make everything look hidden.
// It keeps no counters, so near-miss checks can use it without changing live cover's numbers.
enum class LineHit : std::uint8_t { Open, Blocked, Solid, Fault };

LineHit shot_line_hit(const botbrain::Vec3f& a, const botbrain::Vec3f& b) {
    const Vec3 va{a.x, a.y, a.z};
    const Vec3 vb{b.x, b.y, b.z};
    const sightg::Bullet first = sightg::bullet(va, vb, sightg::kNoEntity, sightg::kBulletMask);
    if (first.surface != nullptr && std::strcmp(first.surface, "fault") == 0) return LineHit::Fault;
    if (first.all_solid || first.start_solid) return LineHit::Solid;  // all solid, starts in solid
    if (!(first.fraction < 1.0f)) return LineHit::Open;
    const bool glass = sightg::is_glass_hit(first);
    const bool skip_cf = (first.contents & static_cast<std::uint32_t>(sightg::kSkipContents)) != 0u;
    if (!glass && !skip_cf) return LineHit::Blocked;
    const sightg::Bullet t = sightg::bullet_skip_from_first(first, va, vb, sightg::kNoEntity,
                                                            sightg::kBulletMask, sightg::kSkipContents);
    if (t.surface != nullptr && std::strcmp(t.surface, "fault") == 0) return LineHit::Fault;
    return sightg::clear(t) ? LineHit::Open : LineHit::Blocked;
}

// Would the bots' own spotting be stopped between a (the one who looks) and b? For live cover, hold cover and low
// cover: a spot is hidden only if bots could not see it. Spotting needs a clear sight trace AND a bullet trace that also
// skips foliage (cb_engine_ray). So it can see through a surface that is both foliage and solid, where shot_line_hit()
// says Blocked (world object visibility check). It is also stopped by the map's hedge and blind list
// while bots_veg_gate is on, and by smoke, which is left out here.
// Solid and Fault are answered as in shot_line_hit(): not known. botnav_spot_line.hpp has the order.
// One trace for a plain solid hit or a line the list blocks; at least two more for any other line.
LineHit spot_line_hit(const botbrain::Vec3f& a, const botbrain::Vec3f& b, bool use_list,
                      int ignore = sightg::kNoEntity) {
    alignas(16) unsigned char raw[128] = {};
    const float fa[3] = {a.x, a.y, a.z};
    const float fb[3] = {b.x, b.y, b.z};
    const char* surface = "";
    botspot::First first = botspot::First::kOther;
    if (!sightg::seh_bullet_trace(raw, fa, fb, ignore, sightg::kBulletMask, &surface)) {
        first = botspot::First::kFault;
    } else if (raw[0x28] != 0u || raw[0x29] != 0u) {
        first = botspot::First::kInSolid;  // all solid, starts in solid
    } else {
        float fraction = 1.0f;
        std::uint32_t contents = 0u;
        std::memcpy(&fraction, raw, 4);
        std::memcpy(&contents, raw + 0x14, 4);
        // Spotting skips neither a plain solid hit nor anything behind it. Glass, mesh and foliage need the full test.
        constexpr std::uint32_t kSeenThrough =
            static_cast<std::uint32_t>(sightg::kSkipContents | sightg::kContentsFoliage);
        if (fraction < 1.0f && (contents & kSeenThrough) == 0u && std::strcmp(surface, "glass") != 0) {
            first = botspot::First::kPlainSolid;
        }
    }
    const botnav::eyes::Vec3f ea{a.x, a.y, a.z};
    const botnav::eyes::Vec3f eb{b.x, b.y, b.z};
    const auto list_blocks = [&] { return eyesg::g_eyes.obb_quality(ea, eb) == botnav::eyes::RayQuality::Blocked; };
    const auto full_test = [&] {
        // A faulted trace makes cb_engine_ray answer Blocked, which here would read as hidden. The fault count shows it.
        const long faults_before = sightg::s_seh_faults;
        const botnav::eyes::RayQuality seen = eyesg::cb_engine_ray(ea, eb, ignore, nullptr);
        if (sightg::s_seh_faults != faults_before) return botspot::Full::kFault;
        return (seen == botnav::eyes::RayQuality::Blocked) ? botspot::Full::kBlocked : botspot::Full::kOpen;
    };
    switch (botspot::spot_line(first, use_list, list_blocks, full_test)) {
        case botspot::Seen::kOpen: return LineHit::Open;
        case botspot::Seen::kBlocked: return LineHit::Blocked;
        case botspot::Seen::kInSolid: return LineHit::Solid;
        case botspot::Seen::kFault: break;
    }
    return LineHit::Fault;
}

// Tactical Positioning v2 (bots_tact_lowcover=1):
// Visual-truth kHide ray using verified IW5 kVisualSolidBits=0x801001, bare 0x2000 clipshot sight() re-check,
// and fail-open 4.0 u glass stepping so car windows, chain-link fences, and invisible clips never pass as cover.
LineHit hide_line_visual_hit(const botbrain::Vec3f& a, const botbrain::Vec3f& b, bool use_list) {
    const botspot::Point3f pa{a.x, a.y, a.z};
    const botspot::Point3f pb{b.x, b.y, b.z};
    const botnav::eyes::Vec3f la{a.x, a.y, a.z};
    const botnav::eyes::Vec3f lb{b.x, b.y, b.z};
    const auto trace_bullet = [](const botspot::Point3f& p, const botspot::Point3f& q) {
        const sightg::Bullet bt = sightg::bullet(Vec3{p.x, p.y, p.z}, Vec3{q.x, q.y, q.z},
                                                 sightg::kNoEntity, sightg::kBulletMask);
        botspot::TraceHit th{};
        th.fault = (std::strcmp(bt.surface, "fault") == 0);
        th.start_solid = bt.all_solid || bt.start_solid;
        th.fraction = bt.fraction;
        th.contents = bt.contents;
        th.is_glass = sightg::is_glass_hit(bt);
        return th;
    };
    const auto trace_sight = [](const botspot::Point3f& p, const botspot::Point3f& q) {
        bool fault = false;
        const bool ok = sightg::sight_checked(Vec3{p.x, p.y, p.z}, Vec3{q.x, q.y, q.z},
                                              sightg::kNoEntity, sightg::kSightNoFoliageMask, &fault);
        if (fault) return botspot::Full::kFault;
        return ok ? botspot::Full::kOpen : botspot::Full::kBlocked;
    };
    const auto list_blocks = [&] { return eyesg::g_eyes.obb_quality(la, lb) == botnav::eyes::RayQuality::Blocked; };
    switch (botspot::hide_line_visual(pa, pb, use_list, trace_bullet, trace_sight, list_blocks)) {
        case botspot::Seen::kOpen: return LineHit::Open;
        case botspot::Seen::kBlocked: return LineHit::Blocked;
        case botspot::Seen::kInSolid: return LineHit::Solid;
        case botspot::Seen::kFault: break;
    }
    return LineHit::Fault;
}

// Does the list count for this kind of line? Only while bots_veg_gate is on, and if its kind's setting is on.
bool list_counts_for(botbrain::LineKind kind) {
    return g_spot_list_on && botspot::list_counts(kind == botbrain::LineKind::kHide, g_list_rule);
}

// Lab only: counts the hiding spots that depend on the list alone. Its lines are extra ones, outside the brain's limit a
// frame, so it must stay off in any timing.
void count_list_spot(std::uint32_t use, botbrain::SpotAudit what, const botbrain::Vec3f& eye,
                     const botbrain::Vec3f* points, std::uint32_t n, void*) {
    ListAudit& c = g_list_audit[use][static_cast<std::size_t>(what)];
    ++c.spots;
    bool open = false;
    for (std::uint32_t i = 0u; i < n; ++i) {
        const LineHit h0 = hide_line_visual_hit(eye, points[i], list_counts_for(botbrain::LineKind::kHide));
        if (h0 != LineHit::Blocked) {
            ++c.unclear;
            return;
        }
    }
    for (std::uint32_t i = 0u; i < n; ++i) {
        const LineHit h = hide_line_visual_hit(eye, points[i], false);
        if (h == LineHit::Open) open = true;
        else if (h != LineHit::Blocked) {
            ++c.unclear;
            return;
        }
    }
    if (open) ++c.alone;
}

// The brain's callback for live cover, hold cover and low cover: spot_line_hit(), with its answers counted. `user` is
// the feature's trace count in g_sight_traces. Nothing reads either count, so no choice changes.
botbrain::ShotLine live_cover_line(const botbrain::Vec3f& a, const botbrain::Vec3f& b, void* user) {
    ++g_cover_lines.asked;
    const std::uint64_t traces_before = sightg::s_engine_traces;
    const int raw_ign = g_brain.line_ignore_ent();
    const int pass_ent = (raw_ign >= 0 && raw_ign < sightg::kNoEntity) ? raw_ign : sightg::kNoEntity;
    const LineHit hit = (g_brain.line_kind() == botbrain::LineKind::kHide)
                            ? hide_line_visual_hit(a, b, list_counts_for(botbrain::LineKind::kHide))
                            : spot_line_hit(a, b, list_counts_for(g_brain.line_kind()), pass_ent);
    LineHit eff_hit = hit;
    // Tactical Positioning v2 (low-cover-and-routes): on kLook (not sky-gun ignore),
    // verify standing barrel clearance at z+52 u (8 u below 60 u eye) so 53-56 u barriers don't clip rising/sloped shots.
    if (g_brain.line_kind() == botbrain::LineKind::kLook &&
        pass_ent == sightg::kNoEntity && eff_hit == LineHit::Open) {
        const botbrain::Vec3f muzzle{a.x, a.y, a.z - 8.0f};
        const LineHit mh = shot_line_hit(muzzle, b);
        if (mh != LineHit::Open) eff_hit = mh;
    }
    if (user) *static_cast<std::uint64_t*>(user) += sightg::s_engine_traces - traces_before;
    switch (eff_hit) {
        case LineHit::Open: ++g_cover_lines.open; return botbrain::ShotLine::Open;
        case LineHit::Blocked: ++g_cover_lines.blocked; return botbrain::ShotLine::Blocked;
        case LineHit::Solid: ++g_cover_lines.solid; return botbrain::ShotLine::Unknown;
        default: ++g_cover_lines.fault; return botbrain::ShotLine::Unknown;
    }
}

// The game's own numbers for the gun in hand: the clip size (with attachments and extended mags), whether it is
// loaded shell by shell, and how long a reload with rounds left takes. Nothing is set if a call faults or the
// size makes no sense, so clip_size stays 0 and the rule stays off. A fault counts in the body's SEH count.
const auto kGunClipSize = reinterpret_cast<int(__cdecl*)(std::uintptr_t, std::uint32_t, int)>(0x00438D70);
const auto kGunByShell = reinterpret_cast<char(__cdecl*)(std::uint32_t, int)>(0x00431D30);
const auto kGunReloadMs = reinterpret_cast<int(__cdecl*)(std::uint32_t, int, int)>(0x00433170);
const auto kGunRaiseMs = reinterpret_cast<int(__cdecl*)(std::uint32_t, int, int)>(0x00433610);

int g_launcher_raise_ms = -1;  // cached per-map Stinger iRaiseTime from live WeaponDef (honors Weapon Lab tweaks)

int seh_read_launcher_raise_ms() {
    if (g_launcher_raise_ms >= 0) return g_launcher_raise_ms;
    g_launcher_raise_ms = 0;  // 0 = fallback to botsky::kDefaultRaiseMs
    __try {
        const auto* wcds = reinterpret_cast<const std::uintptr_t*>(bodyg::kWeapCompleteDefs);
        for (std::uint32_t wid = 1u; wid < 256u; ++wid) {
            const std::uintptr_t wcd = wcds[wid];
            if (wcd == 0u) continue;
            const char* name = *reinterpret_cast<const char* const*>(wcd);
            if (!name) continue;
            if (std::strcmp(name, "stinger_mp") == 0 || std::strcmp(name, "iw5_smaw_mp") == 0) {
                const int ms = kGunRaiseMs(wid, 0, 0);
                if (ms >= 200 && ms <= 3000) {
                    g_launcher_raise_ms = ms;
                    if (std::strcmp(name, "stinger_mp") == 0) break;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&bodyg::g_seh_faults);
        g_launcher_raise_ms = 0;
    }
    return g_launcher_raise_ms;
}

bool seh_read_gun(const BrainGunIn& g, int* clip_size, bool* by_shell, int* reload_ms) {
    if (!g.known || g.ps == 0u || (g.weapon_id & 0xFFu) == 0u) return false;
    __try {
        const int alt = ((g.weapon_flags & 0x8000u) != 0u) ? 1 : 0;
        const int one = kGunClipSize(g.ps, g.weapon_id, alt);
        if (one <= 0 || one > 1000) return false;
        const bool shell = kGunByShell(g.weapon_id, alt) != 0;
        const int ms = kGunReloadMs(g.weapon_id, alt, (g.dual_flag == 1) ? 1 : 0);
        *clip_size = ((g.weapon_flags & 0x100u) != 0u) ? one * 2 : one;  // akimbo: clip_ammo is both clips too
        *by_shell = shell;
        *reload_ms = (ms > 0 && ms < 60000) ? ms : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&bodyg::g_seh_faults);
        return false;
    }
}

// Diagnostic only (cost benchmark): what sight lines and route searches cost on this
// map. Nothing runs unless a lab script calls brain_timing_v1. The lines run from one living player's eye to points
// near another: they cost the same kind of work, but they are not real cover requests. Nothing here changes what a bot
// knows or does, but it takes time on the game's thread, so use it only in the lab.
constexpr int kTimingBudget = static_cast<int>(botbrain::kCoverFrameTraces) - 8;  // 8 stay free for existing features
struct Timing {
    botcost::Burst burst{};
    const char* kind = "-";
    unsigned next_line = 0u;
    long long us = 0, frame_worst = 0;
    std::uint64_t traces = 0u;
};
Timing g_timing{};
using TimingEnts = std::array<int, botbrain::kMaxBots>;

int timing_players(TimingEnts& ents) {
    int n = 0;
    for (int i = 0; i < static_cast<int>(botbrain::kMaxBots); ++i) {
        const auto& s = eyesg::g_eyes.snap(i);
        if (s.active && s.alive) ents[static_cast<std::size_t>(n++)] = i;
    }
    return n;
}

LineHit timing_line(const TimingEnts& ents, int n, unsigned k) {
    const unsigned un = static_cast<unsigned>(n);
    const unsigned a = k % un;
    const unsigned b = (a + 1u + (k / un) % (un - 1u)) % un;  // never the same player
    const auto& from = eyesg::g_eyes.snap(ents[a]);
    const auto& to = eyesg::g_eyes.snap(ents[b]);
    const float dx = static_cast<float>((k * 37u) % 193u) - 96.0f;
    const float dy = static_cast<float>((k * 61u) % 193u) - 96.0f;
    const float dz = (k % 2u) != 0u ? 60.0f : 40.0f;          // head and chest
    return spot_line_hit(botbrain::Vec3f{from.eye.x, from.eye.y, from.eye.z},
                         botbrain::Vec3f{to.origin.x + dx, to.origin.y + dy, to.origin.z + dz},
                         list_counts_for(botbrain::LineKind::kHide));
}

// One frame of a burst, after the op has started one
void timing_frame(int now_ms) {
    Timing& t = g_timing;
    if (!t.burst.running()) return;
    TimingEnts ents{};
    const int n = timing_players(ents);
    if (n < 2) {
        out_fmt("brain_timing burst %s stopped: fewer than two living players", t.kind);
        t.burst.stop();
        return;
    }
    const std::uint64_t traces_before = sightg::s_engine_traces;
    const long long t0 = micros();
    t.burst.step(now_ms, kTimingBudget, [&] { (void)timing_line(ents, n, t.next_line++); });
    const long long us = micros() - t0;
    t.traces += sightg::s_engine_traces - traces_before;
    t.us += us;
    if (us > t.frame_worst) t.frame_worst = us;
    if (t.burst.running()) return;
    out_fmt("brain_timing burst %s requests %d lines_each %d budget %d frames %d lines %d worst_wait_ms %d "
            "within0 %d within100 %d within250 %d us %lld frame_worst_us %lld traces %llu",
            t.kind, t.burst.requests(), t.burst.lines_each(), kTimingBudget, t.burst.frames(), t.burst.asked(),
            t.burst.worst_wait_ms(), t.burst.within(0), t.burst.within(100), t.burst.within(250), t.us,
            t.frame_worst, static_cast<unsigned long long>(t.traces));
}

int timing_lines(int count) {
    TimingEnts ents{};
    const int n = timing_players(ents);
    if (n < 2 || count < 1 || count > static_cast<int>(botbrain::kCoverFrameTraces)) return -1;
    int hits[4] = {};
    long long total = 0, worst = 0;
    const std::uint64_t traces_before = sightg::s_engine_traces;
    for (int i = 0; i < count; ++i) {
        const long long t0 = micros();
        const LineHit h = timing_line(ents, n, g_timing.next_line++);
        const long long us = micros() - t0;
        total += us;
        if (us > worst) worst = us;
        ++hits[static_cast<int>(h)];
    }
    out_fmt("brain_timing lines %d us %lld line_worst_us %lld open %d blocked %d unknown %d traces %llu", count, total,
            worst, hits[static_cast<int>(LineHit::Open)], hits[static_cast<int>(LineHit::Blocked)],
            hits[static_cast<int>(LineHit::Solid)] + hits[static_cast<int>(LineHit::Fault)],
            static_cast<unsigned long long>(sightg::s_engine_traces - traces_before));
    return static_cast<int>(total);
}

// The searches are between living players, farthest pairs first, with the bots' usual options. They skip the bots'
// plan budget and its counters, and nobody walks them.
int timing_routes(int count) {
    TimingEnts ents{};
    const int n = timing_players(ents);
    if (n < 2 || count < 1 || count > 3 || !polyg::pg_loaded) return -1;
    struct PairD { float d2; botnav::poly::V3 a, b; };
    std::vector<PairD> pairs;
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            const auto& p = eyesg::g_eyes.snap(ents[static_cast<std::size_t>(i)]).origin;
            const auto& q = eyesg::g_eyes.snap(ents[static_cast<std::size_t>(j)]).origin;
            const auto pp = polyg::pg_poly.project(botnav::poly::V3{p.x, p.y, p.z}, 24.0);
            const auto qq = polyg::pg_poly.project(botnav::poly::V3{q.x, q.y, q.z}, 24.0);
            if (!pp.ok || !qq.ok) continue;
            const float dx = p.x - q.x, dy = p.y - q.y;
            pairs.push_back(PairD{dx * dx + dy * dy, polyg::pg_poly.cell_point(pp.cell), polyg::pg_poly.cell_point(qq.cell)});
        }
    }
    if (static_cast<int>(pairs.size()) < count) return -1;
    std::sort(pairs.begin(), pairs.end(), [](const PairD& x, const PairD& y) { return x.d2 > y.d2; });
    constexpr std::uint32_t opts = (85u << 8) | 32u;  // as for a healthy bot: no fall that hurts too much, no prone-only
    int found = 0;
    long long total = 0, worst = 0;
    double longest = 0.0;
    for (int i = 0; i < count; ++i) {
        const PairD& pr = pairs[static_cast<std::size_t>(i)];
        const long long t0 = micros();
        const auto r = polyg::pg_poly.route(pr.a, pr.b, {}, opts);
        const long long us = micros() - t0;
        total += us;
        if (us > worst) worst = us;
        if (r.found) {
            ++found;
            if (r.length > longest) longest = r.length;
        }
    }
    out_fmt("brain_timing routes %d found %d us %lld route_worst_us %lld longest %.0f", count, found, total, worst,
            longest);
    return static_cast<int>(total);
}

void refresh_brain_config(int now_ms) {
    // Track 1A.3: refresh dvars at 4 Hz (250 ms) via type-safe 0x5BDCC0 direct pointers (bodyg::read_dvar_int).
    if (g_cfg_frame_ms >= 0 && now_ms >= g_cfg_frame_ms && (now_ms - g_cfg_frame_ms) < 250) return;
    g_cfg_frame_ms = now_ms;
    g_spot_list_on = (bodyg::read_dvar_int("bots_veg_gate", 0) != 0);  // as in _bot_episode.gsc: unset counts as off
    const botspot::ListRule rule_before = g_list_rule;
    g_list_rule.hiding = (bodyg::read_dvar_int("bots_cover_list_hide", 1) != 0);
    g_list_rule.looking = (bodyg::read_dvar_int("bots_cover_list_look", 1) != 0);
    if (g_list_rule.hiding != rule_before.hiding || g_list_rule.looking != rule_before.looking) {
        out_fmt("cover_list rule hiding %d looking %d", g_list_rule.hiding ? 1 : 0, g_list_rule.looking ? 1 : 0);
    }
    timing_frame(now_ms);  // only does something in a lab burst
    // Shared BrainEngine settings sync via hal::apply_common_brain_settings (MW3 enables Phase-B dials).
    const bool want_cover = (bodyg::read_dvar_int("bots_live_cover", 0) == 1);
    const bool want_hold = (bodyg::read_dvar_int("bots_hold_cover", 0) == 1);
    const auto want_low_fn = btc1g::g_btc1.loaded() ? btc1_low_cover_candidates : nullptr;
    const bool want_audit = (bodyg::read_dvar_int("bots_cover_list_count", 0) == 1);  // lab only
    if (want_audit != g_brain.spot_audit_on()) {
        g_brain.set_spot_audit(want_audit ? count_list_spot : nullptr);
        out_fmt("cover_list count %d", want_audit ? 1 : 0);
    }
    const bool want_trace = boxg::on();
    if (want_trace != g_brain.decision_trace_on()) {
        g_brain.set_decision_trace(want_trace);
    }
    const int sky = bodyg::read_dvar_int("bots_sky_guns", 2);
    const int want_sky = (sky == 1 || sky == 2) ? sky : 0;
    if (want_sky != g_brain.sky_guns() || (want_sky != 0 && !g_brain.sky_line_on())) {
        g_brain.set_sky_guns(want_sky, live_cover_line, &g_sight_traces[botbrain::kSightSky]);
        out_fmt("brain_sky switch %d", want_sky);
    }
    const bool want_sky_shadow = (bodyg::read_dvar_int("bots_sky_shadow", 1) != 0);
    const botskyshadow::Bsk1Store* want_bsk1 =
        (want_sky_shadow && bsk1g::g_bsk1.loaded()) ? &bsk1g::g_bsk1 : nullptr;
    if (want_sky_shadow != g_brain.sky_shadow_on() ||
        (want_sky_shadow && !g_brain.sky_shadow_line_on()) ||
        want_bsk1 != g_brain.sky_shadow_bsk1()) {
        g_brain.set_sky_shadow(want_sky_shadow, want_sky_shadow ? live_cover_line : nullptr,
                               &g_sight_traces[botbrain::kSightSky], want_bsk1);
        out_fmt("brain_sky_shadow switch %d bsk1 %d", want_sky_shadow ? 1 : 0, want_bsk1 ? 1 : 0);
    }

    const bool want_living = (bodyg::read_dvar_int("bots_living_rework", 1) != 0);
    const bool antics_on = (bodyg::read_dvar_int("bots_antics", 1) != 0);
    const bool social_on = (bodyg::read_dvar_int("bots_social", 1) != 0);
    const bool grudge_on = antics_on && (bodyg::read_dvar_int("bots_antics_grudge", 1) != 0);
    const int grudge_max = bodyg::read_dvar_int("bots_antics_grudge_max", 1);
    const bool hunt_on = social_on && (bodyg::read_dvar_int("bots_social_hunt", 1) != 0);
    const int hunt_streak = bodyg::read_dvar_int("bots_social_hunt_streak", 5);
    const int hunt_bots = bodyg::read_dvar_int("bots_social_hunt_bots", 2);
    g_tbag_on = want_living && antics_on && (bodyg::read_dvar_int("bots_antics_tbag", 1) != 0);
    const bool sync_living_cfg = want_living && (!g_living_cfg_init ||
        grudge_on != g_living_grudge_on || grudge_max != g_living_grudge_max ||
        hunt_on != g_living_hunt_on || hunt_streak != g_living_hunt_streak ||
        hunt_bots != g_living_hunt_bots);
    if (sync_living_cfg) {
        g_living_cfg_init = true;
        g_living_grudge_on = grudge_on;
        g_living_grudge_max = grudge_max;
        g_living_hunt_on = hunt_on;
        g_living_hunt_streak = hunt_streak;
        g_living_hunt_bots = hunt_bots;
    }

    int want_prone_use = bodyg::read_dvar_int("bots_prone_use", 2);
    if (want_prone_use < 0) want_prone_use = 0;
    if (want_prone_use > 3) want_prone_use = 3;
    int want_hold_pat = bodyg::read_dvar_int("bots_hold_patience", 2);
    if (want_hold_pat < 0) want_hold_pat = 0;
    if (want_hold_pat > 3) want_hold_pat = 3;
    if (bodyg::read_dvar_int("bots_play_camp", 1) == 0) want_hold_pat = 0;

    botnav::hal::CommonBrainSettings cbs{};
    cbs.live_cover          = want_cover;
    cbs.hold_cover          = want_hold;
    cbs.fire_spots          = true;
    cbs.low_clip_reload     = (bodyg::read_dvar_int("bots_low_clip_reload", 1) != 0);
    cbs.gun_swap_back       = (bodyg::read_dvar_int("bots_gun_swap_back", 1) != 0);
    cbs.frag_past_strike    = (bodyg::read_dvar_int("bots_frag_past_strike", 0) == 1);
    cbs.no_empty_goal       = (bodyg::read_dvar_int("bots_no_empty_goal", 0) == 1);
    cbs.nearest_zone        = (bodyg::read_dvar_int("bots_nearest_zone", 0) == 1);
    cbs.keep_mine_spot      = (bodyg::read_dvar_int("bots_keep_mine_spot", 1) != 0);
    cbs.breach_wait         = (bodyg::read_dvar_int("bots_breach_wait", 0) == 1);
    cbs.hunt_spread         = (bodyg::read_dvar_int("bots_hunt_spread", 1) != 0);
    cbs.route_spread_pct    = bodyg::read_dvar_int("bots_route_spread", 50);
    cbs.battlefront_v1      = bodyg::read_dvar_int("bots_battlefront_v1", 3);
    cbs.hearing_v2          = (bodyg::read_dvar_int("bots_hearing_v2", 1) != 0);
    cbs.living_rework       = want_living;
    cbs.buddy_pairs         = (bodyg::read_dvar_int("bots_buddy_pairs", 1) != 0);
    cbs.buddy_human         = (bodyg::read_dvar_int("bots_buddy_human", 1) != 0);
    cbs.skill_sheet         = (bodyg::read_dvar_int("bots_skill_sheet", 0) == 1);
    cbs.mode_strategy       = (bodyg::read_dvar_int("bots_mode_strategy", 0) == 1);
    cbs.sd_def_offense      = (bodyg::read_dvar_int("bots_sd_def_offense", 1) != 0);
    cbs.tactical_utility    = (bodyg::read_dvar_int("bots_tactical_utility", 0) == 1);
    cbs.nade_tempo          = bodyg::read_dvar_int("bots_nade_tempo", 1);
    cbs.play_nade           = (bodyg::read_dvar_int("bots_play_nade", 1) != 0);
    cbs.ambush_prone        = (bodyg::read_dvar_int("bots_ambush_prone", 0) != 0);
    cbs.foresight           = (bodyg::read_dvar_int("bots_foresight", 0) != 0);
    cbs.obj_tactics         = (bodyg::read_dvar_int("bots_obj_tactics", 0) != 0);
    cbs.apply_living_cfg    = sync_living_cfg;
    cbs.grudge_on           = grudge_on;
    cbs.grudge_max          = grudge_max;
    cbs.hunt_on             = hunt_on;
    cbs.hunt_streak         = hunt_streak;
    cbs.hunt_bots           = hunt_bots;
    cbs.apply_callbacks     = true;
    cbs.live_cover_fn       = live_cover_line;
    cbs.live_cover_user     = &g_sight_traces[botbrain::kSightRetreat];
    cbs.hold_cover_fn       = live_cover_line;
    cbs.hold_cover_user     = &g_sight_traces[botbrain::kSightHold];
    cbs.fire_spots_fn       = live_cover_line;
    cbs.fire_spots_user     = &g_sight_traces[botbrain::kSightFire];
    cbs.low_cover_fn        = want_low_fn;
    cbs.low_cover_user      = nullptr;
    cbs.obj_tactics_zone_fn = [](const botbrain::Vec3f& pt, void*) noexcept -> std::uint8_t {
        return beliefg::zone_of_pos(pt.x, pt.y, pt.z);
    };
    cbs.obj_tactics_user    = nullptr;
    cbs.apply_cover_timer   = true;
    cbs.cover_timer_on      = g_frame_cost_on;
    cbs.cover_now_fn        = cover_time_now;
    cbs.cover_note_fn       = cover_time_note;
    cbs.cover_timer_user    = nullptr;
    cbs.enable_phase_b_dials = true;
    cbs.prone_use_level     = want_prone_use;
    cbs.hold_patience_level = want_hold_pat;

    botnav::hal::CommonBrainSettingsChanged ch{};
    botnav::hal::apply_common_brain_settings(g_brain, cbs, &ch);
    if (ch.live_cover)       out_fmt("brain_cover switch %d", cbs.live_cover ? 1 : 0);
    if (ch.hold_cover)       out_fmt("brain_hold switch %d", cbs.hold_cover ? 1 : 0);
    if (ch.fire_spots)       out_fmt("fire_spot switch 1");
    if (ch.low_clip_reload)  out_fmt("brain_reload switch %d", cbs.low_clip_reload ? 1 : 0);
    if (ch.gun_swap_back)    out_fmt("brain_swap switch %d", cbs.gun_swap_back ? 1 : 0);
    if (ch.frag_past_strike) out_fmt("brain_kept_strike frag switch %d", cbs.frag_past_strike ? 1 : 0);
    if (ch.no_empty_goal)    out_fmt("brain_no_place empty switch %d", cbs.no_empty_goal ? 1 : 0);
    if (ch.nearest_zone)     out_fmt("brain_no_place nearest switch %d", cbs.nearest_zone ? 1 : 0);
    if (ch.keep_mine_spot)   out_fmt("brain_mine_spot switch %d", cbs.keep_mine_spot ? 1 : 0);
    if (ch.breach_wait)      out_fmt("brain_breach_wait switch %d", cbs.breach_wait ? 1 : 0);
    if (ch.hunt_spread)      out_fmt("brain_hunt_spread switch %d", cbs.hunt_spread ? 1 : 0);
    if (ch.route_spread_pct) out_fmt("brain_route_spread pct %d", g_brain.route_spread_pct());
    if (ch.battlefront_v1)   out_fmt("brain_battlefront_v1 mask %d", g_brain.battlefront_v1());
    if (ch.hearing_v2)       out_fmt("brain_hearing_v2 switch %d", cbs.hearing_v2 ? 1 : 0);
    if (ch.living_rework)    out_fmt("brain_living_rework switch %d", cbs.living_rework ? 1 : 0);
    if (ch.buddy_pairs)      out_fmt("brain_buddy_pairs switch %d", cbs.buddy_pairs ? 1 : 0);
    if (ch.buddy_human)      out_fmt("brain_buddy_human switch %d", cbs.buddy_human ? 1 : 0);
    if (ch.skill_sheet)      out_fmt("brain_skill_sheet switch %d", cbs.skill_sheet ? 1 : 0);
    if (ch.mode_strategy)    out_fmt("brain_mode_strategy switch %d", cbs.mode_strategy ? 1 : 0);
    if (ch.sd_def_offense)   out_fmt("brain_sd_def_offense switch %d", cbs.sd_def_offense ? 1 : 0);
    if (ch.tactical_utility) out_fmt("brain_tactical_utility switch %d", cbs.tactical_utility ? 1 : 0);
    if (ch.play_nade) {
        if (!cbs.play_nade) {
            for (auto& sb : g_smoke_bot) sb.pending_throw = botbrain::BrainActionOut{};
        }
        out_fmt("brain_play_nade switch %d", cbs.play_nade ? 1 : 0);
    }
    if (ch.ambush_prone)     out_fmt("brain_ambush_prone switch %d", cbs.ambush_prone ? 1 : 0);
    if (ch.prone_use_level)  out_fmt("brain_prone_use level %d", g_brain.prone_use_level());
    if (ch.hold_patience)    out_fmt("brain_hold_patience level %d", g_brain.hold_patience_level());
    if (ch.foresight)        out_fmt("brain_foresight switch %d", cbs.foresight ? 1 : 0);
    if (ch.obj_tactics)      out_fmt("brain_obj_tactics switch %d", cbs.obj_tactics ? 1 : 0);

    const bool want_dyn_reload = (bodyg::read_dvar_int("bots_reload_cover_v2", 1) != 0);
    if (want_dyn_reload != g_brain.dynamic_reload_on()) {
        g_brain.set_dynamic_reload(want_dyn_reload);
        out_fmt("brain_dyn_reload switch %d", want_dyn_reload ? 1 : 0);
    }

    // Live IW5 mine & launcher tempo controls (default normal=2; iw5_mine_tempo_v2 enabled on IW5 only).
    if (!g_brain.iw5_mine_tempo_v2_on()) {
        g_brain.set_iw5_mine_tempo_v2(true);
    }
    int want_mine_tempo = bodyg::read_dvar_int("bots_mine_tempo", 2);
    if (want_mine_tempo < 0) want_mine_tempo = 0;
    if (want_mine_tempo > 3) want_mine_tempo = 3;
    if (want_mine_tempo != g_brain.mine_tempo()) {
        g_brain.set_mine_tempo(want_mine_tempo);
        out_fmt("brain_mine_tempo %d", want_mine_tempo);
    }
    int want_launcher_tempo = bodyg::read_dvar_int("bots_launcher_tempo", 2);
    if (want_launcher_tempo < 0) want_launcher_tempo = 0;
    if (want_launcher_tempo > 3) want_launcher_tempo = 3;
    if (bodyg::read_dvar_int("bots_offensive_launcher_play", 1) == 0) want_launcher_tempo = 0;
    if (want_launcher_tempo != g_brain.launcher_tempo()) {
        g_brain.set_launcher_tempo(want_launcher_tempo);
        out_fmt("brain_launcher_tempo %d", want_launcher_tempo);
    }

    // Lobby Chemistry Redesign Rev 2 (WS3-C++): live chemistry_v2 toggle + live bots_brain_chemistry polling
    // EVEN AFTER g_seed_locked so mid-match menu/console edits take effect immediately!
    const bool want_chem_v2 = read_chem_v2_on();
    if (want_chem_v2 != g_brain.chemistry_v2_on()) {
        g_brain.set_chemistry_v2(want_chem_v2);
        out_fmt("brain_chem_v2 switch %d", want_chem_v2 ? 1 : 0);
    }
    const int want_chem_ov = read_chem_override();
    if (want_chem_ov != g_last_chem_ov) {
        g_last_chem_ov = want_chem_ov;
        g_brain.set_chemistry(g_match1_latch.effective_chem_override(want_chem_ov));
        out_fmt("brain_chem live ov %d active %u gen %u",
                want_chem_ov,
                static_cast<unsigned>(g_brain.chemistry()),
                static_cast<unsigned>(g_brain.lobby_profile_gen()));
    }
    const bool want_unc = read_unc_lobby();
    if (want_unc != g_last_unc_lobby) {
        g_last_unc_lobby = want_unc;
        g_brain.set_unc_lobby(want_unc);
        out_fmt("brain_unc_lobby switch %d active %u gen %u",
                want_unc ? 1 : 0,
                static_cast<unsigned>(g_brain.chemistry()),
                static_cast<unsigned>(g_brain.lobby_profile_gen()));
    }

    if (!g_brain.floor_project_on()) {
        g_brain.set_floor_project(
            [](const botbrain::Vec3f& in_pt, botbrain::Vec3f& out_pt, void*) noexcept -> bool {
                if (!polyg::pg_loaded || polyg::pg_poly.f.h.cell <= 0.0f) {
                    out_pt = in_pt;
                    return true;
                }
                const auto pr = polyg::pg_poly.project(
                    botnav::poly::V3{in_pt.x, in_pt.y, in_pt.z}, 32.0);
                const auto& pf = polyg::pg_poly.f;
                if (pr.ok && pr.cell < pf.cells.size() && pr.area < pf.areas.size() &&
                    (pf.areas[pr.area].flags & botnav::poly::kAreaNoStand) == 0u) {
                    const float cstep = pf.h.cell;
                    const auto& c = pf.cells[pr.cell];
                    const float px = static_cast<float>(c.ix) * cstep;
                    const float py = static_cast<float>(c.iy) * cstep;
                    const float pz = static_cast<float>(pr.z);
                    const float dx = px - in_pt.x;
                    const float dy = py - in_pt.y;
                    if (dx * dx + dy * dy <= 48.0f * 48.0f && std::fabs(pz - in_pt.z) <= 36.0f) {
                        out_pt = botbrain::Vec3f{px, py, pz};
                        return true;
                    }
                }
                return false;
            },
            nullptr);
    }
    const bool want = (bodyg::read_dvar_int("bots_native_brain", 0) == 1);
    const bool was_on = g_native_brain_on;
    // Fail-closed: requires native_brain && native_body && native_corridor && fast_move && btz && belief
    g_native_brain_on = want &&
                        bodyg::g_native_body_on &&
                        bodyg::g_native_corridor_on &&
                        btzg::g_btz.loaded() &&
                        beliefg::ready_for_ops();
    if (was_on && !g_native_brain_on) {
        for (int i = 0; i < static_cast<int>(botbrain::kMaxBots); ++i) {
            g_brain.clear_action(i);
            cut_retreat(i, botretreat::End::Cut, now_ms);
        }
    }
}

void refresh_alive_counts_into_match(int now_ms) {
    int alive_ax = 0, alive_al = 0, tot_ax = 0, tot_al = 0;
    for (int i = 0; i < static_cast<int>(botbrain::kMaxBots); ++i) {
        const auto& sn = eyesg::g_eyes.snap(i);
        if (!sn.active) continue;
        if (sn.team == botbrain::kTeamAxis) {
            ++tot_ax;
            if (sn.alive) ++alive_ax;
        } else if (sn.team == botbrain::kTeamAllies) {
            ++tot_al;
            if (sn.alive) ++alive_al;
        }
        // Sync all 18 slots (including human owner!) so human kills/deaths trigger teammate Contagion Ripples
        const std::uint8_t zi = sn.alive ? beliefg::zone_of_pos(sn.origin.x, sn.origin.y, sn.origin.z)
                                         : botbrain::kNoZone;
        g_brain.sync_player_pose(i, sn.team, sn.alive,
                                 botbrain::Vec3f{sn.origin.x, sn.origin.y, sn.origin.z}, zi);
        const bool is_bot = bodyg::g_seen_as_bot[static_cast<std::size_t>(i)] ||
                            (beliefg::g_last_eyes_tick_ms[static_cast<std::size_t>(i)] >= 0) ||
                            g_profile_set[static_cast<std::size_t>(i)];
        const bool is_human = !is_bot;
        if (g_brain.buddy_pairs_on()) {
            botnav::hal::HumanSnapInput hsi{};
            hsi.is_human                = is_human;
            hsi.alive                   = sn.alive;
            hsi.perks0                  = sn.perks0;
            hsi.perks1                  = sn.perks1;
            hsi.vel_x                   = sn.velocity.x;
            hsi.vel_y                   = sn.velocity.y;
            hsi.view_yaw_deg            = sn.viewangles.y;
            hsi.now_ms                  = now_ms;
            hsi.last_unsilenced_fire_ms = bodyg::g_last_unsilenced_fire_ms[static_cast<std::size_t>(i)];
            if (is_human && sn.alive && (sn.weapon_id & 0xFFu) != 0u) {
                const bool is_alt = (sn.weap_flags & 0x8000u) != 0u;
                hsi.is_silenced = weapoptics::resolve_live(0u, sn.weapon_id, is_alt, &eyesg::g_seh_faults).is_silenced;
            }
            botbrain::BuddySlotMeta bm{};
            botnav::hal::build_human_context_and_buddy_meta(hsi, nullptr, &bm);
            g_brain.set_buddy_meta(i, bm);
            g_last_human_meta[static_cast<std::size_t>(i)] = is_human;
        } else if (is_human != g_last_human_meta[static_cast<std::size_t>(i)]) {
            // Keep human/bot slot identity synced even when buddy pairing is disabled.
            botbrain::BuddySlotMeta bm{};
            bm.is_human = is_human;
            g_brain.set_buddy_meta(i, bm);
            g_last_human_meta[static_cast<std::size_t>(i)] = is_human;
        }
    }
    g_match.now_ms = now_ms;
    g_match.alive_axis = alive_ax;
    g_match.alive_allies = alive_al;
    g_match.total_axis = tot_ax;
    g_match.total_allies = tot_al;
    g_brain.set_match_state(g_match);
}

// Sight-line counts and engine trace costs for diagnostic logging. Print-only.
void log_sight_rows(const char* why) {
    const auto& st = g_brain.stats();
    const auto u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    static constexpr std::array<const char*, botbrain::kSightUses> kNames{"retreat", "hold", "fire", "sky"};
    for (std::uint32_t use = 0u; use < botbrain::kSightUses; ++use) {
        const auto& s = st.sight[use];
        out_fmt("brain_sight summary why %s use %s lines %llu done %llu put_off %llu dropped %llu wait_ms %llu "
                "worst_ms %llu w0 %llu w100 %llu w250 %llu w500 %llu w1000 %llu wmore %llu traces %llu",
                why ? why : "-", kNames[use], u(s.lines), u(s.done),
                u(s.put_off), u(s.dropped), u(s.wait_ms), u(s.worst_ms), u(s.waits[0]), u(s.waits[1]), u(s.waits[2]),
                u(s.waits[3]), u(s.waits[4]), u(s.waits[5]), u(g_sight_traces[use]));
    }
    // <lines>:<frames>. out_fmt cuts a line at 640 bytes, so a long one goes on in another row.
    const std::string head = std::string("brain_sight_frames summary why ") + (why ? why : "-");
    std::string row;
    for (std::size_t i = 1u; i < st.frame_lines.size(); ++i) {
        if (st.frame_lines[i] == 0u) continue;
        char part[48];
        std::snprintf(part, sizeof(part), " %u:%llu", static_cast<unsigned>(i), u(st.frame_lines[i]));
        if (head.size() + row.size() + std::strlen(part) > 600u) {
            out_fmt("%s%s", head.c_str(), row.c_str());
            row.clear();
        }
        row += part;
    }
    out_fmt("%s%s", head.c_str(), row.c_str());
}

// Low cover telemetry: one line per spot change. Print-only: it only
// compares the brain's read-only state with what it last printed. A level's end prints no line for an open spot.
struct FireSeen {
    bool active = false;
    bool arrived = false;
    botfire::Phase phase = botfire::Phase::kAway;
    std::uint32_t number = 0u;
};
FireSeen g_fire_seen[botbrain::kMaxBots] = {};
constexpr std::array<const char*, botfire::kEnds> kFireEnds{
    "dead", "empty", "hit", "time", "goal", "urgent", "badway", "late", "moved", "dead"};  // kNone: the state was cleared

void note_fire(int bot, int now_ms) {
    const botfire::Use& use = g_brain.fire_use(bot);
    FireSeen& seen = g_fire_seen[bot];
    const std::uint32_t n = use.number();
    const bool other = n != seen.number;  // one spot after another without a step in between: the first was cleared
    if (seen.active && (!use.active() || other)) {
        const auto why = other ? botfire::End::kDead : use.last_end();
        out_fmt("fire_spot end bot %d t %d n %u why %s", bot, now_ms, seen.number,
                kFireEnds[static_cast<std::size_t>(why)]);
        seen.active = false;
    }
    if (use.active() && !seen.active) {
        const botfire::V3& at = use.spot();
        const botfire::Enemy& e = use.enemy();
        out_fmt("fire_spot go bot %d t %d n %u src %d at %.1f %.1f %.1f enemy %.1f %.1f %.1f", bot, now_ms, n,
                static_cast<int>(e.source), at.x, at.y, at.z, e.feet.x, e.feet.y, e.feet.z);
        seen = FireSeen{true, false, botfire::Phase::kAway, n};
    }
    seen.number = n;
    if (!seen.active) return;
    if (use.arrived() && !seen.arrived) out_fmt("fire_spot there bot %d t %d n %u", bot, now_ms, n);
    seen.arrived = use.arrived();
    const botfire::Phase phase = use.phase();
    if (phase == botfire::Phase::kUp && seen.phase != botfire::Phase::kUp) {
        out_fmt("fire_spot up bot %d t %d n %u", bot, now_ms, n);
    } else if (phase == botfire::Phase::kHidden && seen.phase == botfire::Phase::kUp) {
        out_fmt("fire_spot down bot %d t %d n %u", bot, now_ms, n);
    }
    seen.phase = phase;
}

// Two rows: together they could be over 640 bytes, where out_fmt cuts a row.
void log_fire_rows(const char* why) {
    const auto u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    const int on = g_brain.fire_spots_on() ? 1 : 0;
    const botfire::UseCounters& f = g_brain.fire_uses();
    const botfire::Counters& c = g_brain.fire_counts();
    const auto end = [&](botfire::End e) { return u(f.ended[static_cast<std::size_t>(e)]); };
    out_fmt("fire_spot summary why %s on %d set_off %llu seen_on_way %llu waited_b1 %llu end_empty %llu end_hit %llu "
            "end_time %llu end_goal %llu end_urgent %llu end_badway %llu end_late %llu end_moved %llu end_dead %llu",
            why ? why : "-", on, u(f.set_off), u(f.seen_on_way), u(f.waited_b1), end(botfire::End::kEmpty),
            end(botfire::End::kHit), end(botfire::End::kTime), end(botfire::End::kGoal), end(botfire::End::kUrgent),
            end(botfire::End::kBadWay), end(botfire::End::kLate), end(botfire::End::kMoved), end(botfire::End::kDead));
    out_fmt("fire_search summary why %s on %d searches %llu restarts %llu lines %llu waits %llu found_seen %llu "
            "found_area %llu none_seen %llu none_area %llu rechecks %llu recheck_bad %llu settled_away %llu "
            "most_lines %u arrivals %llu ups %llu ups_seen %llu ups_short %llu left_empty %llu left_hit %llu "
            "left_time %llu",
            why ? why : "-", on, u(c.searches), u(c.restarts), u(c.lines), u(c.waits),
            u(c.found[static_cast<std::size_t>(botfire::Source::kSighting)]),
            u(c.found[static_cast<std::size_t>(botfire::Source::kOpening)]),
            u(c.none[static_cast<std::size_t>(botfire::Source::kSighting)]),
            u(c.none[static_cast<std::size_t>(botfire::Source::kOpening)]), u(c.rechecks), u(c.recheck_bad),
            u(c.settled_away), static_cast<unsigned>(c.most_lines), u(c.arrivals), u(c.ups), u(c.ups_seen),
            u(c.ups_short), u(c.left_empty), u(c.left_hit), u(c.left_time));
}

void log_summary(const char* why) {
    if (g_summary_logged) return;
    g_summary_logged = true;
    const auto& st = g_brain.stats();
    out_fmt("brain summary why %s enabled %d chem %u seed %llu sc %d/%d rnd %d ticks %llu decs %llu "
            "mode_ops %llu obj_ops %llu priors %llu profs %llu bad_arch %llu act_polls %llu "
            "blust %llu/%llu holdrot %llu boyc %llu breach %llu nem %llu/%llu "
            "hype %llu shock %llu acts %llu shelt %llu aa %llu us %lld worst %lld",
            why ? why : "-",
            g_native_brain_on ? 1 : 0,
            static_cast<unsigned>(g_brain.chemistry()),
            static_cast<unsigned long long>(g_match_seed),
            g_match.score_allies,
            g_match.score_axis,
            g_match.round_num,
            static_cast<unsigned long long>(st.team_ticks),
            static_cast<unsigned long long>(st.decisions),
            static_cast<unsigned long long>(g_mode_calls),
            static_cast<unsigned long long>(g_obj_calls),
            static_cast<unsigned long long>(g_prior_commits),
            static_cast<unsigned long long>(g_prof_calls),
            static_cast<unsigned long long>(g_bad_arch_calls),
            static_cast<unsigned long long>(g_act_polls),
            static_cast<unsigned long long>(st.bloodlust_triggers),
            static_cast<unsigned long long>(st.bloodlust_pushes),
            static_cast<unsigned long long>(st.holdout_rotations),
            static_cast<unsigned long long>(st.meatgrinder_boycotts),
            static_cast<unsigned long long>(st.breach_pairs),
            static_cast<unsigned long long>(st.nemesis_hunts),
            static_cast<unsigned long long>(st.nemesis_avoids),
            static_cast<unsigned long long>(st.contagion_hypes),
            static_cast<unsigned long long>(st.contagion_shocks),
            static_cast<unsigned long long>(st.actions_emitted),
            static_cast<unsigned long long>(st.shelter_picks),
            static_cast<unsigned long long>(st.aa_picks),
            g_us_total, g_us_worst);
    // Rows of their own: out_fmt cuts a line at 640 bytes (the row above has been 305 at most).
    const auto u = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    out_fmt("brain_cover summary why %s on %d cover_searches %llu cover_found %llu cover_traces %llu "
            "lines %llu open %llu blocked %llu solid %llu fault %llu",
            why ? why : "-", g_brain.live_cover_on() ? 1 : 0, u(st.cover_searches), u(st.cover_found),
            u(st.cover_traces), u(g_cover_lines.asked), u(g_cover_lines.open), u(g_cover_lines.blocked),
            u(g_cover_lines.solid), u(g_cover_lines.fault));
    for (std::size_t use = 0; use < botbrain::kSightUses && g_brain.spot_audit_on(); ++use) {
        const ListAudit& t = g_list_audit[use][static_cast<std::size_t>(botbrain::SpotAudit::kTaken)];
        const ListAudit& p = g_list_audit[use][static_cast<std::size_t>(botbrain::SpotAudit::kPost)];
        out_fmt("cover_list summary why %s use %u list %d taken %llu alone %llu unclear %llu "
                "posts %llu posts_alone %llu posts_unclear %llu hiding %d looking %d",
                why ? why : "-", static_cast<unsigned>(use), g_spot_list_on ? 1 : 0, u(t.spots), u(t.alone),
                u(t.unclear), u(p.spots), u(p.alone), u(p.unclear), g_list_rule.hiding ? 1 : 0,
                g_list_rule.looking ? 1 : 0);
    }
    out_fmt("brain_hold summary why %s on %d hold_searches %llu hold_found %llu",
            why ? why : "-", g_brain.hold_cover_on() ? 1 : 0, u(st.hold_searches), u(st.hold_found));
    out_fmt("brain_hunt_spread summary why %s on %d skips %llu",
            why ? why : "-", g_brain.hunt_spread_on() ? 1 : 0, u(st.hunt_spread_skips));
    g_cover_time.close();
    if (g_frame_cost_on || g_cover_time.frames > 0u || g_cover_time.searches > 0u) {
        out_fmt("cover_time summary why %s on %d searches %llu retreat %llu hold %llu guard %llu "
                "over_250 %llu search_us %lld search_worst_us %lld search_worst_t %d "
                "frames %llu over_500 %llu frame_us %lld frame_worst_us %lld frame_worst_t %d",
                why ? why : "-", g_frame_cost_on ? 1 : 0, u(g_cover_time.searches),
                u(g_cover_time.retreat_searches), u(g_cover_time.hold_searches),
                u(g_cover_time.guard_checks), u(g_cover_time.searches_over),
                g_cover_time.search_total_us, g_cover_time.search_worst_us, g_cover_time.search_worst_ms,
                u(g_cover_time.frames), u(g_cover_time.frames_over), g_cover_time.frame_total_us,
                g_cover_time.frame_worst_us, g_cover_time.frame_worst_ms);
    }
    out_fmt("brain_reload summary why %s on %d dyn %d top_up_presses %llu top_up_starts %llu partial_starts %llu "
            "sized %llu unsized %llu dyn_holds %llu dyn_pauses %llu dyn_walks %llu",
            why ? why : "-", g_brain.low_clip_reload_on() ? 1 : 0, g_brain.dynamic_reload_on() ? 1 : 0,
            u(st.top_up_presses), u(st.top_up_starts), u(g_partial_starts), u(g_sized), u(g_unsized),
            u(st.dyn_reload_holds), u(st.dyn_reload_corner_pauses), u(st.dyn_reload_walks));
    out_fmt("brain_swap summary why %s on %d close_swaps %llu swap_backs %llu close_kept %llu held %llu ready %llu",
            why ? why : "-", g_brain.gun_swap_back_on() ? 1 : 0, u(st.close_swaps), u(st.swap_backs),
            u(st.close_kept), u(g_swap_held), u(g_swap_ready));
    out_fmt("brain_route summary why %s on %d plans %llu peers %llu steers %llu zone_splits %llu "
            "used %llu found %llu us %lld worst %lld",
            why ? why : "-", 1, u(st.route_plans), u(st.route_peers),
            u(st.route_steers), u(st.route_zone_splits), u(g_route_used), u(g_route_found), g_route_us,
            g_route_worst);
    out_fmt("brain_roles summary why %s on %d press %llu flank %llu slice %llu joins %llu waits %llu throws %llu",
            why ? why : "-", 1, u(st.role_press), u(st.role_flank),
            u(st.role_slice), u(st.role_joins), u(st.role_waits), u(st.press_throws));
    out_fmt("brain_corner summary why %s on %d later %llu slows %llu",
            why ? why : "-", 1, u(st.corner_later), u(st.corner_slows));
    out_fmt("brain_kept_strike summary why %s uav_on %d frag_on %d uavs %llu frags %llu",
            why ? why : "-", 1, g_brain.frag_past_strike_on() ? 1 : 0,
            u(st.uavs_past_strike), u(st.frags_past_strike));
    out_fmt("brain_no_place summary why %s empty_on %d nearest_on %d no_place %llu",
            why ? why : "-", g_brain.no_empty_goal_on() ? 1 : 0, g_brain.nearest_zone_on() ? 1 : 0, u(st.no_place));
    out_fmt("brain_crouch_eye summary why %s kept %llu stripped %llu",
            why ? why : "-", u(g_crouch_eye_kept), u(g_crouch_eye_stripped));
    out_fmt("brain_foresight_wait summary why %s on %d entries %llu ticks %llu",
            why ? why : "-", g_brain.foresight_on() ? 1 : 0,
            u(st.foresight_wait_entries), u(st.foresight_wait_ticks));
    const auto& bs = g_brain.buddy_stats();
    if (g_brain.buddy_pairs_on() || bs.obj_overwatch_pairs > 0u || bs.trade_swing_pairs > 0u || bs.human_loud_pairs > 0u) {
        out_fmt("buddy_pairs summary why %s on %d human %d mode %u obj_ov %llu trade %llu human_push %llu "
                "stealth_skip %llu walk_rej %llu breakoffs %llu banter %llu",
                why ? why : "-",
                g_brain.buddy_pairs_on() ? 1 : 0,
                g_brain.buddy_human_on() ? 1 : 0,
                static_cast<unsigned>(g_brain.buddy_mode()),
                u(bs.obj_overwatch_pairs),
                u(bs.trade_swing_pairs),
                u(bs.human_loud_pairs),
                u(bs.stealth_human_skips),
                u(bs.walk_or_floor_rejects),
                u(bs.pair_breakoffs),
                u(bs.human_banter_emitted));
    }
    std::uint64_t rt_open = 0u;
    for (const botretreat::Track& t : g_rt) {
        if (t.active) ++rt_open;
    }
    out_fmt("brain_retreat summary why %s started %llu arrived %llu badpath %llu changed %llu died %llu cut %llu "
            "open %llu balanced %d",
            why ? why : "-", u(g_rtc.started), u(g_rtc.ended[0]), u(g_rtc.ended[1]), u(g_rtc.ended[2]),
            u(g_rtc.ended[3]), u(g_rtc.ended[4]), u(rt_open), botretreat::balances(g_rtc, rt_open) ? 1 : 0);
    log_sight_rows(why);
    log_fire_rows(why);
    out_fmt("smoke_tactics summary why %s mode 2 smokes %llu step_outs %llu hard_cover %llu "
            "lane_holds %llu lane_rotates %llu suppressed %llu emitted %llu",
            why ? why : "-",
            u(g_smoke_c.smokes_added), u(g_smoke_c.step_outs), u(g_smoke_c.hold_hard_cover),
            u(g_smoke_c.lane_holds), u(g_smoke_c.lane_rotates),
            u(g_smoke_c.throws_suppressed), u(g_smoke_c.throws_emitted));
    out_fmt("tact_offangle summary why %s started %llu arrived %llu walk_exp %llu burns %llu grass %llu",
            why ? why : "-",
            u(g_offangle_tbl.holds_started), u(g_offangle_tbl.arrived), u(g_offangle_tbl.walk_expired),
            u(g_offangle_tbl.burns_recorded), u(g_offangle_tbl.grass_crouches));
}

void reset_state_only(const char* why, bool log_first) {
    if (log_first && (g_brain.stats().decisions > 0u || g_mode_calls > 0u || g_prof_calls > 0u)) {
        log_summary(why);
    }
    g_match = botbrain::MatchStateIn{};
    for (std::uint32_t i = 0; i < botbrain::kMaxBots; ++i) {
        g_profiles[i] = botbrain::BotProfileIn{};
        g_profile_set[i] = false;
        g_last_human_meta[i] = false;
        g_mode_ctx[i] = botbrain::BotModeContext{};
        g_util_ctx[i] = botbrain::BotUtilContext{};
        g_rt[i] = botretreat::Track{};
        g_was_reloading[i] = false;
        g_hold_reload_corner[i] = false;
        g_lab[i] = LabIn{};
        g_fire_seen[i] = FireSeen{};
    }
    g_carrier_ping.fill(CarrierPingCache{});
    g_uav_objs.fill(botbrain::ObjectiveDescriptor{});
    g_uav_human_ctx.fill(botmode::HumanContext{});
    g_ride_uav.clear_all();
    g_rtc = botretreat::Counters{};
    g_cover_lines = CoverLines{};
    g_cover_time = botcovertime::Counter{};
    for (auto& use : g_list_audit) {
        for (ListAudit& c : use) c = ListAudit{};
    }
    g_timing = Timing{};
    for (std::uint64_t& n : g_sight_traces) n = 0u;
    g_partial_starts = 0u;
    g_sized = 0u;
    g_unsized = 0u;
    g_swap_held = 0u;
    g_swap_ready = 0u;
    g_crouch_eye_kept = 0u;
    g_crouch_eye_stripped = 0u;
    g_route_used = 0u;
    g_route_found = 0u;
    g_route_us = 0;
    g_route_worst = 0;
    g_spawn_zone_cnt[0] = 0u;
    g_spawn_zone_cnt[1] = 0u;
    g_native_brain_on = false;
    g_offangle_tbl.clear_all(true);
    g_smoke_table.clear();
    g_smoke_suppress.clear_all();
    g_smoke_lane.clear_all();
    g_smoke_bot = {};
    g_smoke_c = SmokeTacticsCounters{};
    g_cfg_frame_ms = -1;
    g_last_chem_ov = -1;
    g_seed_locked = false;
    g_mode_calls = 0;
    g_obj_calls = 0;
    g_prior_commits = 0;
    g_prof_calls = 0;
    g_bad_arch_calls = 0;
    g_act_polls = 0;
    g_us_total = 0;
    g_us_worst = 0;
    g_summary_logged = false;
}

std::uint64_t g_vantage_dead_end_gen = 0u;

// Wave B: Compute per-VantagePost BNA polygon dead-end mantle perch mask ONCE per map load
// (rejects tiny single-entry dead-end mantle perches like Dome area 603 inside multi-area zones across all 52 maps).
void sync_vantage_dead_end_mask() {
    if (!polyg::pg_loaded || !btc1g::g_btc1.loaded()) return;
    if (g_vantage_dead_end_gen == g_map_generation && g_vantage_dead_end_gen != 0u) return;
    g_vantage_dead_end_gen = g_map_generation;
    const auto& vans = btc1g::g_btc1.vantages();
    if (vans.empty()) {
        g_brain.set_vantage_dead_end_mask(nullptr, 0u);
        return;
    }
    const auto& f = polyg::pg_poly.f;
    const std::size_t n_areas = f.areas.size();
    if (n_areas == 0u || !(f.h.cell > 0.0f)) {
        g_brain.set_vantage_dead_end_mask(nullptr, 0u);
        return;
    }
    const float cell_u2 = f.h.cell * f.h.cell;
    // Count distinct undirected walk-portal neighbors & mantle/drop/jump link flags per BNA area in O(P + L).
    std::vector<std::uint16_t> pdeg(n_areas, 0u);
    std::vector<std::uint8_t> has_vert_link(n_areas, 0u);
    for (const auto& pt : f.portals) {
        if (pt.from < n_areas && pt.to < n_areas && pt.from != pt.to) {
            if (pdeg[pt.from] < 65535u) ++pdeg[pt.from];
            if (pdeg[pt.to] < 65535u) ++pdeg[pt.to];
        }
    }
    for (const auto& lp : polyg::pg_poly.pairs) {
        if (lp.link >= f.links.size()) continue;
        const std::uint8_t lk = f.links[lp.link].kind;
        if (lk == botnav::btz::kLinkDrop || lk == botnav::btz::kLinkMantle ||
            lk == botnav::btz::kLinkJump || lk == botnav::btz::kLinkRunJump) {
            if (lp.from_area < n_areas) has_vert_link[lp.from_area] = 1u;
            if (lp.to_area < n_areas) has_vert_link[lp.to_area] = 1u;
        }
    }
    std::vector<std::uint8_t> mask(vans.size(), 0u);
    std::size_t rejected = 0u;
    for (std::size_t i = 0u; i < vans.size(); ++i) {
        const auto& post = vans[i];
        if (post.has_sill_cover()) continue;
        const auto pr = polyg::pg_poly.project(
            botnav::poly::V3{post.stand_pos.x, post.stand_pos.y, post.stand_pos.z}, 16.0);
        if (!pr.ok || pr.area >= n_areas) continue;
        const auto& ar = f.areas[pr.area];
        const float au2 = static_cast<float>(ar.ncells) * cell_u2;
        double min_dim = 9999.0;
        if (ar.nv >= 3u && static_cast<std::size_t>(ar.first) + ar.nv <= f.vx.size() &&
            static_cast<std::size_t>(ar.first) + ar.nv <= f.vy.size()) {
            double x0 = f.vx[ar.first], x1 = x0;
            double y0 = f.vy[ar.first], y1 = y0;
            for (std::uint32_t k = 1u; k < ar.nv; ++k) {
                const double vx = f.vx[ar.first + k];
                const double vy = f.vy[ar.first + k];
                if (vx < x0) x0 = vx;
                if (vx > x1) x1 = vx;
                if (vy < y0) y0 = vy;
                if (vy > y1) y1 = vy;
            }
            const double dx = x1 - x0;
            const double dy = y1 - y0;
            min_dim = (dx < dy) ? dx : dy;
        }
        // Undirected portal degree: each bidirectional portal increments both endpoints once per direction (~2 per neighbor).
        const bool single_portal_entry = (pdeg[pr.area] <= 2u);
        const bool narrow = post.is_narrow_ledge();
        const bool has_drop = (post.flags & botbtc1::kVantageFlagHasDrop) != 0u;
        const bool mantle_or_drop = has_drop || (has_vert_link[pr.area] != 0u);
        const bool rej_dead_end = (au2 <= 3200.0f) && (narrow || min_dim <= 44.0) && mantle_or_drop && single_portal_entry;
        const bool rej_narrow_rim = narrow && has_drop && (au2 <= 2200.0f);
        if (rej_dead_end || rej_narrow_rim) {
            mask[i] = 1u;
            ++rejected;
        }
    }
    g_brain.set_vantage_dead_end_mask(mask.data(), mask.size());
    out_fmt("brain_w4_perch_filter vantages %zu rejected %zu", vans.size(), rejected);
}

void reset_all(const char* why, bool log_first, const std::string& map) {
    const bool is_round_restart =
        g_round_restart_pending && !map.empty() && !g_round_restart_map.empty() &&
        (g_round_restart_map == map) && (g_saved_round_seed != 0ull);
    g_round_restart_pending = false;
    reset_state_only(why, log_first);
    g_vantage_dead_end_gen = 0u;
    g_map_name = map;
    const char* gt_raw = current_gametype();
    const std::string gt_owned = gt_raw ? gt_raw : "";
    const char* gt = gt_owned.c_str();
    g_match1_latch.on_map_reset(is_round_restart, g_map_name.c_str(), gt, read_match1_lobby_dvars());
    if (is_round_restart) {
        g_match_seed = g_match1_latch.effective_seed(g_saved_round_seed);
        // Preserve frozen g_map_prev_auto_chem so Round N+1 keeps Round 1's Auto chemistry & signature.
    } else {
        g_match_seed = g_match1_latch.effective_seed(resolve_match_seed(map));
        g_map_prev_auto_chem = g_prev_auto_chem;
        g_saved_round_index = 0u;
        g_saved_init_blitz_team = botbrain::kTeamNone;
        g_saved_siege_bound_once = false;
        clear_saved_sd_def_state();
    }
    g_last_chem_ov = read_chem_override();
    const int eff_chem_ov = g_match1_latch.effective_chem_override(g_last_chem_ov);
    g_last_unc_lobby = read_unc_lobby();
    g_brain.set_chemistry_v2(read_chem_v2_on());
    g_brain.on_map_init(&btzg::g_btz, &beliefg::g_belief, g_match_seed, eff_chem_ov, gt, g_map_name.c_str(),
                        g_map_prev_auto_chem, g_last_unc_lobby);
    if (is_round_restart) {
        g_brain.restore_round_siege_state(g_saved_round_index, g_saved_init_blitz_team, g_saved_siege_bound_once);
        restore_saved_sd_def_state();
    }
    if (g_last_chem_ov < 0) {
        g_prev_auto_chem = static_cast<int>(g_brain.chemistry());
    }
    sync_vantage_dead_end_mask();
    if (!map.empty()) {
        out_fmt("brain %s: init chem %u ov %d gt %s seed %llu btz %d belief %d",
                map.c_str(),
                static_cast<unsigned>(g_brain.chemistry()),
                g_last_chem_ov,
                (gt && gt[0]) ? gt : "-",
                static_cast<unsigned long long>(g_match_seed),
                btzg::g_btz.loaded() ? 1 : 0, beliefg::g_belief.loaded() ? 1 : 0);
    }
}

void add_spawn_prior_point(int ctx, const Vec3& pt) {
    if (ctx < 0 || ctx > 1) return;
    if (g_spawn_zone_cnt[ctx] >= kMaxSpawnPriorZones) return;
    const std::uint8_t z = beliefg::zone_of_pos(pt.x, pt.y, pt.z);
    if (z >= btzg::g_btz.zone_count()) return;
    for (std::uint32_t i = 0; i < g_spawn_zone_cnt[ctx]; ++i) {
        if (g_spawn_zones[ctx][i] == z) return;
    }
    g_spawn_zones[ctx][g_spawn_zone_cnt[ctx]++] = z;
}

}  // namespace braing

namespace bodyg {
float read_dvar_float(const char* name, float fallback);
}

const botroute::Plan& trace_brain_route_plan(int bot_ent) { return braing::g_brain.route_plan(bot_ent); }

// Route spacing gap telemetry. Read-only.
// For the stuck log. The second is true while a switch is on whose rule can set or change a goal without
// saying so: live cover, hold cover and attack roles.
int trace_brain_chemistry() { return static_cast<int>(braing::g_brain.chemistry()); }
botstyle::LobbyStyleMod trace_brain_style_mod_for_team(int team) {
    return braing::g_brain.style_mod_for_team(team);
}
std::uint32_t trace_brain_lobby_profile_gen() {
    return braing::g_brain.lobby_profile_gen();
}
int trace_brain_opening_prenade_delta(int team) {
    return braing::g_brain.opening_prenade_cap_delta_for_team(team);
}
float trace_brain_holdout_gear_priority(int team) {
    return braing::g_brain.holdout_gear_priority_for_team(team);
}
float trace_brain_banter_scale(int team_id = 0) {
    if (bodyg::read_dvar_int("bots_banter", 1) == 0 ||
        bodyg::read_dvar_float("bots_main_chat", 1.0f) <= 0.0f) {
        return 0.0f;
    }
    return braing::g_brain.banter_scale_for_team(team_id);
}
// For the stuck log: does the bot have a low-cover spot now, and that use's number? Read-only.
bool trace_brain_fire_spot(int bot_ent, std::uint32_t* number) {
    const botfire::Use& use = braing::g_brain.fire_use(bot_ent);
    *number = use.number();
    return use.active();
}
bool trace_brain_fire_spot_state(int bot_ent, bool* out_arrived, botfire::Phase* out_phase) {
    const botfire::Use& use = braing::g_brain.fire_use(bot_ent);
    if (out_arrived) *out_arrived = use.arrived();
    if (out_phase) *out_phase = use.phase();
    return use.active();
}
bool trace_brain_offangle_state(int bot_ent, bool* out_pre_ads, bool* out_suppress_look_side, bool* out_grass_crouch) {
    if (out_pre_ads) *out_pre_ads = false;
    if (out_suppress_look_side) *out_suppress_look_side = false;
    if (out_grass_crouch) *out_grass_crouch = false;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return false;
    const auto& ho = braing::g_offangle_tbl.out[bot_ent];
    if (!ho.active) return false;
    if (out_pre_ads) *out_pre_ads = ho.pre_ads_want;
    if (out_suppress_look_side) *out_suppress_look_side = ho.suppress_look_side;
    if (out_grass_crouch) *out_grass_crouch = ho.crouch_in_tall_grass;
    return true;
}
bool trace_brain_can_change_goals() {
    return true;  // attack roles are permanent core behavior
}
std::uint64_t trace_brain_match_seed() { return braing::g_match_seed; }
float trace_brain_trade_gap_chance(int bot_ent, int team) { return braing::g_brain.trade_gap_chance(bot_ent, team); }
bool trace_brain_goal_is_urgent(int bot_ent) { return braing::g_brain.goal_is_urgent(bot_ent); }
bool trace_brain_is_jugg_carrier(int bot_ent) noexcept {
    if (!bodyg::g_is_jugg_gametype || bot_ent < 0) return false;
    for (const auto& ob : braing::g_uav_objs) {
        if (ob.kind == botbrain::OBJ_ESCORT_CARRIER && ob.carrier_ent == bot_ent) {
            return true;
        }
    }
    return false;
}
bool trace_brain_top_up_pending(int bot_ent) noexcept {
    return braing::g_native_brain_on && braing::g_brain.top_up_pending(bot_ent);
}
bool trace_brain_hold_reload_corner(int bot_ent) noexcept {
    if (!braing::g_native_brain_on || bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return false;
    return braing::g_hold_reload_corner[bot_ent];
}
bool trace_brain_low_clip_reload_on() noexcept {
    return braing::g_brain.low_clip_reload_on();
}
int trace_brain_role_of(int bot_ent) { return static_cast<int>(braing::g_brain.role_of(bot_ent)); }
botbrain::ChokeReactOut trace_brain_eval_choke_react(int bot_ent, const botbrain::ChokeReactIn& in) {
    return braing::g_brain.eval_choke_react(bot_ent, in);
}
const botbrain::DecisionTrace& trace_brain_decision_trace(int bot_ent) { return braing::g_brain.decision_trace(bot_ent); }

void trace_brain_note_route(bool found, long long us) {
    ++braing::g_route_used;
    if (found) ++braing::g_route_found;
    braing::g_route_us += us;
    if (us > braing::g_route_worst) braing::g_route_worst = us;
}

// Nothing solid from a to b? False too when the trace fails or starts in something solid. Uncounted.
bool trace_shot_line_clear(const float a[3], const float b[3]) {
    return braing::shot_line_hit(botbrain::Vec3f{a[0], a[1], a[2]}, botbrain::Vec3f{b[0], b[1], b[2]}) ==
           braing::LineHit::Open;
}

// Visual sight check: stops on solid walls, .bvo1 hedges/blinds (spot_line_hit with use_list=true),
// AND local active smoke clouds. Leave trace_shot_line_clear() untouched for bullet-only checks (S&D smoke-spray).
bool trace_sight_line_clear(const float a[3], const float b[3], std::int32_t now_ms) {
    const botnav::eyes::Vec3f ea{a[0], a[1], a[2]};
    const botnav::eyes::Vec3f eb{b[0], b[1], b[2]};
    if (beliefg::segment_blocked_by_local_smoke(ea, eb, now_ms)) return false;
    return braing::spot_line_hit(botbrain::Vec3f{a[0], a[1], a[2]},
                                 botbrain::Vec3f{b[0], b[1], b[2]},
                                 /*use_list=*/true) == braing::LineHit::Open;
}

bool trace_brain_is_objective_pinned(int bot_ent) {
    return braing::g_brain.bot_is_objective_pinned(bot_ent);
}

bool trace_brain_near_complete_obj(int bot_ent, botbody::Vec3f* out_center, float* out_radius) {
    botbrain::Vec3f c{};
    float r = 96.0f;
    const bool ok = braing::g_brain.bot_near_complete_obj(bot_ent, &c, &r);
    if (out_center) *out_center = botbody::Vec3f{c.x, c.y, c.z};
    if (out_radius) *out_radius = r;
    return ok;
}

bool trace_brain_near_hot_obj(int bot_ent, const botbody::Vec3f& origin, float max_dist_u) {
    return braing::g_brain.bot_near_hot_obj(
        bot_ent, botbrain::Vec3f{origin.x, origin.y, origin.z}, max_dist_u);
}

void trace_brain_clear_fire_use(int bot_ent, std::int32_t now_ms) noexcept {
    braing::g_brain.clear_fire_use(bot_ent, now_ms);
}

bool trace_brain_is_forward_obj_perch(int bot_ent) {
    return braing::g_brain.bot_is_forward_obj_perch(bot_ent);
}

bool trace_brain_in_flank_or_carrier(int bot_ent) {
    return braing::g_brain.bot_in_flank_or_carrier(bot_ent);
}

bool trace_brain_echelon_info(int bot_ent, std::int32_t now_ms, bool* out_is_wingman, float* out_cohesion_mult) {
    if (!braing::g_native_brain_on) {
        if (out_is_wingman) *out_is_wingman = false;
        if (out_cohesion_mult) *out_cohesion_mult = 0.0f;
        return false;
    }
    return braing::g_brain.bot_echelon_info(bot_ent, now_ms, out_is_wingman, out_cohesion_mult);
}

bool trace_brain_choke_react_ready(int bot_ent, std::int32_t now_ms) {
    if (!braing::g_native_brain_on) return false;
    return braing::g_brain.choke_react_ready(bot_ent, now_ms);
}

void trace_brain_commit_choke_react(int bot_ent, const botbrain::ChokeReactOut& cro, std::int32_t now_ms,
                                    const botbody::Vec3f& bot_origin, std::uint8_t my_zone) {
    if (!braing::g_native_brain_on || cro.kind == botbrain::CHOKE_REACT_NONE) return;
    const botbrain::Vec3f bo{bot_origin.x, bot_origin.y, bot_origin.z};
    bool has_split = false;
    botbrain::Vec3f wide_pt{};
    botbrain::Vec3f tight_pt{};
    if (cro.kind == botbrain::CHOKE_REACT_DOUBLE_SWING &&
        btzg::g_btz.loaded() && cro.death_zone < btzg::g_btz.zone_count()) {
        const auto* hz = btzg::g_btz.zone(cro.death_zone);
        const botbrain::Vec3f hc{hz->center[0], hz->center[1], hz->center[2]};
        // 1) Prefer real .btz cover_pos[0/1] if >= 28 u apart
        if (hz->cover_count >= 2u) {
            const botbrain::Vec3f c0{hz->cover_pos[0][0], hz->cover_pos[0][1], hz->cover_pos[0][2]};
            const botbrain::Vec3f c1{hz->cover_pos[1][0], hz->cover_pos[1][1], hz->cover_pos[1][2]};
            const float dx = c1.x - c0.x;
            const float dy = c1.y - c0.y;
            if (dx * dx + dy * dy >= 28.0f * 28.0f) {
                wide_pt = c0;
                tight_pt = c1;
                has_split = true;
            }
        }
        // 2) Else project +/- 36 u lateral offsets onto standable BNA floor via polyg::pg_poly.project(..., 32.0)
        if (!has_split && polyg::pg_loaded && polyg::pg_poly.f.h.cell > 0.0f) {
            const float fx_raw = hc.x - cro.entry_pos.x;
            const float fy_raw = hc.y - cro.entry_pos.y;
            const float flen = std::sqrt(fx_raw * fx_raw + fy_raw * fy_raw);
            if (flen > 1e-3f) {
                const float lx = -(fy_raw / flen);
                const float ly = (fx_raw / flen);
                const auto p1 = polyg::pg_poly.project(
                    botnav::poly::V3{hc.x + lx * 36.0, hc.y + ly * 36.0, hc.z}, 32.0);
                const auto p2 = polyg::pg_poly.project(
                    botnav::poly::V3{hc.x - lx * 36.0, hc.y - ly * 36.0, hc.z}, 32.0);
                const auto& pf = polyg::pg_poly.f;
                const bool ok1 = p1.ok && p1.cell < pf.cells.size() && p1.area < pf.areas.size() &&
                                 (pf.areas[p1.area].flags & botnav::poly::kAreaNoStand) == 0u;
                const bool ok2 = p2.ok && p2.cell < pf.cells.size() && p2.area < pf.areas.size() &&
                                 (pf.areas[p2.area].flags & botnav::poly::kAreaNoStand) == 0u;
                if (ok1 && ok2) {
                    const float cstep = pf.h.cell;
                    const auto& c1 = pf.cells[p1.cell];
                    const auto& c2 = pf.cells[p2.cell];
                    const float x1 = static_cast<float>(c1.ix) * cstep;
                    const float y1 = static_cast<float>(c1.iy) * cstep;
                    const float x2 = static_cast<float>(c2.ix) * cstep;
                    const float y2 = static_cast<float>(c2.iy) * cstep;
                    const float dx = x2 - x1;
                    const float dy = y2 - y1;
                    if (dx * dx + dy * dy >= 28.0f * 28.0f) {
                        wide_pt = botbrain::Vec3f{x1, y1, static_cast<float>(p1.z)};
                        tight_pt = botbrain::Vec3f{x2, y2, static_cast<float>(p2.z)};
                        has_split = true;
                    }
                }
            }
        }
    }
    braing::g_brain.commit_choke_react(bot_ent, cro, now_ms, bo, my_zone, has_split, wide_pt, tight_pt);
}

// ------------------------------------------------ Lifecycle & Event Feeds (Zero Extra GSC Calls)
void trace_brain_on_map_init(const std::string& map) {
    braing::g_launcher_raise_ms = -1;
    braing::g_living_cfg_init = false;
    braing::g_synced_mood.fill(0xFFu);
    braing::g_synced_nem.fill(-2);
    braing::g_synced_mood_tgt.fill(-2);
    braing::reset_all("map-init", true, map);
}

void trace_brain_on_smoke(const botnav::eyes::Vec3f& origin, std::int32_t start_ms, float radius) {
    const botsmoke::ActiveSmoke sm = botsmoke::make_active_smoke(
        botsmoke::Vec3f{origin.x, origin.y, origin.z}, start_ms, radius);
    if (braing::g_smoke_table.add_smoke(sm)) ++braing::g_smoke_c.smokes_added;
}

void trace_brain_on_frame_sync(std::int32_t now_ms, std::uint32_t sync_flags) {
    using namespace braing;
    // Refresh body/corridor/brain kill-switch once per frame
    bodyg::refresh_frame_config(now_ms);
    refresh_brain_config(now_ms);
    const bool cost_playing = g_frame_cost_on && (sync_flags & botnav::eyes::kSyncPrematchDone) != 0u &&
                              (sync_flags & botnav::eyes::kSyncGameEnded) == 0u;
    g_frame_cost.play(cost_playing);
    g_cover_time.play(cost_playing);
    boxg::phase((sync_flags & botnav::eyes::kSyncPrematchDone) != 0u,
                (sync_flags & botnav::eyes::kSyncGameEnded) != 0u, now_ms);
    if (!g_native_brain_on) return;

    const bool teambased = (sync_flags & botnav::eyes::kSyncTeamBased) != 0u;
    if (teambased) g_match.mode_flags |= botbrain::kModeFlagTeambased;
    else           g_match.mode_flags &= ~botbrain::kModeFlagTeambased;

    refresh_alive_counts_into_match(now_ms);

    const bool prematch_done = (sync_flags & botnav::eyes::kSyncPrematchDone) != 0u;
    const bool game_ended = (sync_flags & botnav::eyes::kSyncGameEnded) != 0u;
    if (prematch_done && !game_ended) {
        const long long t0 = micros();
        g_brain.tick_team(now_ms);
        const long long us = micros() - t0;
        frame_cost_add(us);
        g_us_total += us;
        if (us > g_us_worst) g_us_worst = us;
    }
}

void trace_brain_on_round(int /*kind*/) {
    braing::g_spawn_zone_cnt[0] = 0u;
    braing::g_spawn_zone_cnt[1] = 0u;
    braing::g_smoke_table.clear();
    braing::g_smoke_suppress.clear_all();
    braing::g_smoke_lane.clear_all();
    braing::g_smoke_bot = {};
    braing::g_mode_ctx.fill(botbrain::BotModeContext{});
    braing::g_util_ctx.fill(botbrain::BotUtilContext{});
    braing::clear_carrier_pings();
    braing::g_uav_objs.fill(botbrain::ObjectiveDescriptor{});
    braing::g_uav_human_ctx.fill(botmode::HumanContext{});
    braing::g_ride_uav.clear_all();
    braing::g_brain.on_round(level_time());
    for (int i = 0; i < static_cast<int>(botbrain::kMaxBots); ++i) {
        braing::cut_retreat(i, botretreat::End::Cut, level_time());
    }
}

void trace_brain_on_spawn(int ent, std::int32_t now_ms) {
    braing::cut_retreat(ent, botretreat::End::Cut, now_ms);
    braing::clear_lab(ent);
    if (ent >= 0 && ent < static_cast<int>(botbrain::kMaxBots)) {
        braing::g_smoke_suppress.clear_bot(ent);
        braing::g_smoke_lane.clear_bot(ent);
        braing::g_smoke_bot[ent] = braing::SmokeBotState{};
        braing::g_offangle_tbl.reset_hold(ent, true);
        braing::g_util_ctx[ent] = botbrain::BotUtilContext{};
        braing::g_mode_ctx[ent].nearest_infected_dist_u = 9999.0f;
        braing::g_ride_uav.clear_bot(ent);
    }
    braing::g_brain.on_player_spawn(ent, now_ms);
}

void trace_brain_on_damage(int victim, int attacker, int dmg, std::int32_t now_ms,
                           const botnav::eyes::Vec3f& vdir, bool hit_off_axis) {
    braing::maybe_burn_arrived_offangle(victim, now_ms);
    if (!braing::g_native_brain_on) return;
    braing::g_brain.on_damage_taken(victim, attacker, dmg, now_ms,
                                    botbrain::Vec3f{vdir.x, vdir.y, vdir.z}, hit_off_axis);
}

void trace_brain_on_death(int victim, int attacker, const std::string& mod, const std::string& /*weap*/,
                          std::int32_t now_ms) {
    braing::cut_retreat(victim, botretreat::End::Died, now_ms);
    braing::clear_lab(victim);
    if (victim >= 0 && victim < static_cast<int>(botbrain::kMaxBots)) {
        braing::g_smoke_suppress.clear_bot(victim);
        braing::g_smoke_lane.clear_bot(victim);
        braing::g_smoke_bot[victim] = braing::SmokeBotState{};
        braing::g_offangle_tbl.reset_hold(victim, false);
        if (braing::g_brain.mode_id() == botmode::MODE_OIC && braing::g_mode_ctx[victim].oic_lives_left > 0) {
            braing::g_mode_ctx[victim].oic_lives_left -= 1;
        }
    }
    braing::maybe_burn_arrived_offangle(attacker, now_ms);
    if (attacker >= 0 && attacker < static_cast<int>(botbrain::kMaxBots) &&
        victim >= 0 && victim < static_cast<int>(botbrain::kMaxBots) && attacker != victim) {
        const std::uint64_t atok = braing::g_kit_tok[static_cast<std::size_t>(attacker)];
        const std::uint64_t vtok = braing::g_kit_tok[static_cast<std::size_t>(victim)];
        if (atok != 0u) braing::g_kit.record_kill(attacker, atok, vtok);
    }
    if (!braing::g_native_brain_on) return;
    const bool humil = (mod == "MOD_MELEE" || mod == "MOD_IMPACT" || mod == "MOD_CRUSH");
    braing::g_brain.on_kill_death(attacker, victim, humil, now_ms);
}

void trace_brain_on_player_reset(unsigned int client_num) {
    if (client_num >= botbrain::kMaxBots) return;
    const int ent = static_cast<int>(client_num);
    if (braing::g_kit_tok[static_cast<std::size_t>(ent)] != 0u) {
        botsky::Places tmp = braing::g_brain.sky_places();
        braing::g_kit.bot_left(ent, braing::g_kit_tok[static_cast<std::size_t>(ent)], tmp);
        if (std::memcmp(&tmp, &braing::g_brain.sky_places(), sizeof(tmp)) != 0) {
            braing::g_brain.sky_place_forget(ent);
        }
        braing::g_kit_tok[static_cast<std::size_t>(ent)] = 0u;
    }
    braing::cut_retreat(ent, botretreat::End::Cut, g_ready ? level_time() : 0);
    braing::clear_lab(ent);
    braing::g_smoke_suppress.clear_bot(ent);
    braing::g_smoke_lane.clear_bot(ent);
    braing::g_smoke_bot[ent] = braing::SmokeBotState{};
    braing::g_offangle_tbl.clear_bot(ent);
    braing::g_brain.on_player_disconnect(ent);
    braing::g_profiles[ent] = botbrain::BotProfileIn{};
    braing::g_profile_set[ent] = false;
    braing::g_last_human_meta[ent] = false;
    braing::g_mode_ctx[ent] = botbrain::BotModeContext{};
    braing::g_util_ctx[ent] = botbrain::BotUtilContext{};
    braing::g_synced_mood[ent] = 0xFFu;
    braing::g_synced_nem[ent] = -2;
    braing::g_synced_mood_tgt[ent] = -2;
    braing::g_ride_uav.clear_bot(ent);
}

void trace_brain_on_game_shutdown(int free_scripts) {
    if (free_scripts == 0) {
        if (braing::g_brain.stats().decisions > 0u) braing::log_summary("round-restart");
        braing::g_round_restart_pending = true;
        braing::g_round_restart_map = braing::g_map_name;
        braing::g_saved_round_seed = braing::g_match_seed;
        braing::g_saved_round_index = braing::g_brain.round_index() + 1u;
        braing::g_saved_init_blitz_team = braing::g_brain.initial_siege_blitz_team();
        braing::g_saved_siege_bound_once = braing::g_brain.siege_side_bound_once();
        braing::save_sd_def_state_on_round_shutdown();
        braing::g_summary_logged = false;
        braing::g_spawn_zone_cnt[0] = 0u;
        braing::g_spawn_zone_cnt[1] = 0u;
        braing::g_smoke_table.clear();
        braing::g_smoke_suppress.clear_all();
        braing::g_smoke_lane.clear_all();
        braing::g_smoke_bot = {};
        braing::g_offangle_tbl.clear_all(false);
        braing::g_mode_ctx.fill(botbrain::BotModeContext{});
        braing::g_util_ctx.fill(botbrain::BotUtilContext{});
        braing::clear_carrier_pings();
        braing::g_uav_objs.fill(botbrain::ObjectiveDescriptor{});
        braing::g_uav_human_ctx.fill(botmode::HumanContext{});
        braing::g_ride_uav.clear_all();
        braing::g_brain.on_round(g_ready ? level_time() : 0);
    } else {
        braing::g_round_restart_pending = false;
        braing::g_round_restart_map.clear();
        braing::g_saved_round_seed = 0ull;
        braing::g_saved_round_index = 0u;
        braing::g_saved_init_blitz_team = botbrain::kTeamNone;
        braing::g_saved_siege_bound_once = false;
        braing::clear_saved_sd_def_state();
        braing::reset_state_only("game-shutdown-free", true);
        braing::g_kit.clear();
        braing::g_kit_tok.fill(0u);
        braing::g_brain = botbrain::BrainEngine{};
    }
}

void trace_brain_on_shutdown() {
    braing::g_round_restart_pending = false;
    braing::g_round_restart_map.clear();
    braing::g_saved_round_seed = 0ull;
    braing::g_saved_round_index = 0u;
    braing::g_saved_init_blitz_team = botbrain::kTeamNone;
    braing::g_saved_siege_bound_once = false;
    braing::clear_saved_sd_def_state();
    braing::g_match1_latch = botbrain::Match1LobbyLatch{};
    braing::reset_state_only("plugin-shutdown", true);
    braing::g_kit.clear();
    braing::g_kit_tok.fill(0u);
    braing::g_brain = botbrain::BrainEngine{};
}

bool trace_brain_is_active() {
    braing::refresh_brain_config(level_time());
    return braing::g_native_brain_on;
}

// Native Offhands: atomically intercept ACT_THROW_FRAG (1)
// and ACT_THROW_TACTICAL (2) in C++ while leaving ACT_PLACE_MINE (3) and deployable gear untouched on GSC!
bool trace_brain_consume_offhand_action(int bot_ent, botbrain::BrainActionOut* out_act) {
    if (!out_act) return false;
    *out_act = botbrain::BrainActionOut{};
    if (!braing::g_native_brain_on) return false;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return false;
    if (braing::g_smoke_bot[bot_ent].pending_throw.kind == botbrain::ACT_THROW_TACTICAL) {
        *out_act = braing::g_smoke_bot[bot_ent].pending_throw;
        braing::g_smoke_bot[bot_ent].pending_throw = botbrain::BrainActionOut{};
        return true;
    }
    const botbrain::BrainActionOut act = braing::g_brain.poll_action(bot_ent);
    if (act.kind == botbrain::ACT_THROW_FRAG || act.kind == botbrain::ACT_THROW_TACTICAL) {
        braing::g_brain.clear_action(bot_ent);
        *out_act = act;
        return true;
    }
    return false;
}

// Direct C++ Brain -> Corridor -> Body decision bridge called inside body_goal_v2 (ZERO extra 20 Hz GSC loop!)
bool trace_brain_decide_for_body(
    int bot_ent, int now_ms, bool alive, bool remote_or_dead, int team,
    const botbody::Vec3f& origin, int health, float ammo_frac,
    bool has_blindeye, bool has_assassin, bool has_target, int visible_enemies,
    bool corridor_arrived, bool corridor_bad_path, bool in_hands_busy,
    botbrain::BrainDecisionOut* out_dec,
    botbrain::BotDrivesView* out_drives,
    const BrainGunIn* gun,
    std::int16_t oor_stalk_zone) {
    using namespace braing;
    if (!out_dec) return false;
    *out_dec = botbrain::BrainDecisionOut{};
    if (out_drives) *out_drives = botbrain::BotDrivesView{};
    refresh_brain_config(now_ms);
    if (!g_native_brain_on) return false;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) return false;

    const long long t0 = micros();
    botbrain::BotBrainIn bin{};
    bin.now_ms = now_ms;
    bin.alive = alive;
    bin.remote_or_dead = remote_or_dead;
    bin.team = team;  // canonical gclient_s::team (0=none, 1=axis, 2=allies)
    bin.origin = botbrain::Vec3f{origin.x, origin.y, origin.z};
    bin.my_zone = beliefg::observer_zone_of_ent(bot_ent);
    bin.health = health;
    bin.max_health = (((g_match.mode_flags & botbrain::kModeFlagHardcore) != 0u) ||
                      (bodyg::read_dvar_int("g_hardcore", 0) != 0))
                         ? 30
                         : 100;
    bin.ammo_frac = ammo_frac;
    bin.has_blindeye = has_blindeye;
    bin.has_assassin = has_assassin;
    bin.has_target = has_target;
    bin.visible_enemies = visible_enemies;
    bin.corridor_arrived = corridor_arrived;
    bin.corridor_bad_path = corridor_bad_path;
    bin.is_bomb_carrier = g_profiles[bot_ent].is_bomb_carrier;
    bin.in_hands_busy = in_hands_busy;
    bin.oor_stalk_zone = oor_stalk_zone;
    bin.recent_upward_climb = trace_body_recent_upward_climb(bot_ent, now_ms);
    if (trace_body_tact_vantages_on()) {
        const float gr = trace_body_gun_window_range(bot_ent);
        if (gr > 1.0f) bin.gun_window_range = gr;
        bin.tact_offangle_0_100 = trace_body_tact_dials(bot_ent).offangle;
        bin.vantage_hold_active = trace_body_vantage_active(bot_ent);
        bin.vantage_rotate_now = trace_body_vantage_consume_rotate(bot_ent);
    }
    if (gun) {
        bin.is_reloading = gun->is_reloading;
        bin.is_riotshield = gun->is_riotshield;
        bin.is_sprinting = (gun->pm_flags & 0x4000u) != 0u;
        bin.on_ladder = (gun->pm_flags & 0x8u) != 0u;
        if (gun->known) {
            bin.clip_ammo = gun->clip_ammo;
            bin.reserve_ammo = gun->stock_ammo;
            if (alive && g_brain.low_clip_reload_on()) {
                int size = 0, ms = 0;
                bool shell = false;
                if (seh_read_gun(*gun, &size, &shell, &ms)) {
                    bin.clip_size = size;
                    bin.reload_by_shell = shell;
                    bin.reload_ms = ms;
                    if (g_brain.dynamic_reload_on()) {
                        bin.eff_reload_ms = trace_body_eff_reload_ms(bot_ent, bin.clip_ammo, size, shell, ms);
                    }
                }
            }
        }
    }
    if (alive && g_brain.dynamic_reload_on()) {
        bin.near_hot_corner = trace_body_near_hot_corner(bot_ent, now_ms);
    }
    if (g_brain.sky_shadow_on()) {
        bin.sky_lock_ms = botsky::launcher_lock_ms(seh_read_launcher_raise_ms(), has_blindeye);
    }
    if (g_brain.hearing_v2_on()) {
        bodyg::EarInvestigateCue cue{};
        if (trace_body_ear_investigate_cue(bot_ent, &cue) && cue.valid) {
            bin.has_ear_cue = true;
            bin.ear_cue_pos = botbrain::Vec3f{cue.pos.x, cue.pos.y, cue.pos.z};
            bin.ear_cue_zone = cue.zone;
            bin.ear_cue_rel = cue.rel;
            bin.ear_cue_ms = cue.last_heard_ms;
        }
    }
    sync_vantage_dead_end_mask();
    {
        bodyg::MateBlockSignal mbs{};
        if (trace_body_mate_block_signal(bot_ent, &mbs)) {
            bin.mate_blocked_behind = mbs.blocked_behind_mate;
            bin.mate_blocked_at_goal = mbs.blocked_at_goal;
            bin.mate_blocker_ent = mbs.blocker_ent;
            bin.mate_blocked_ms = mbs.blocked_ms;
            bin.blocking_teammate = mbs.blocking_teammate;
            bin.blocked_mate_ent = mbs.blocked_mate_ent;
            bin.blocked_mate_pos = botbrain::Vec3f{mbs.blocked_mate_pos.x, mbs.blocked_mate_pos.y, mbs.blocked_mate_pos.z};
            bin.blocking_mate_ms = mbs.blocking_mate_ms;
        }
    }
    const bool want_trace = boxg::on();
    if (want_trace != g_brain.decision_trace_on()) g_brain.set_decision_trace(want_trace);
    const std::uint64_t decisions_before = g_brain.stats().decisions;

    if (alive && !remote_or_dead) {
        const auto* vst_cov = trace_body_vantage_state(bot_ent);
        const bool live_in_hard_cover =
            (vst_cov != nullptr && vst_cov->active && vst_cov->arrived) ||
            g_offangle_tbl.out[bot_ent].active ||
            g_smoke_bot[bot_ent].in_hard_cover;
        enrich_live_mode_and_util(bot_ent, now_ms, team, bin.origin, has_target, live_in_hard_cover);
    }

    *out_dec = g_brain.decide_bot(bot_ent, bin);
    g_hold_reload_corner[bot_ent] =
        (out_dec->valid && alive && !remote_or_dead && g_brain.dynamic_reload_on() && out_dec->hold_reload_corner);
    // Sky Shadow Map (bots_sky_shadow=0): feed per-bot active aircraft route threat
    // into BotRouteThreatTable (applies ONLY on new route plans via sky_area_extra_s + PortalExtra).
    if (trace_body_sky_shadow_on()) {
        botskyshadow::RouteThreat rt{};
        if (bin.alive && !bin.remote_or_dead && g_brain.sky_route_threat(bot_ent, rt)) {
            trace_body_set_sky_route_threat(bot_ent, rt, now_ms);
        } else {
            trace_body_clear_sky_route_threat(bot_ent);
        }
    }
    // Elevated Window & Ledge Vantages Part B (bots_tact_vantages=0):
    // Hand off BrainEngine's chosen .btc1 v2 VantagePost to TacticalPosManager VantageHoldState (16 u arrival,
    // strafe clamp, sill reload/low-HP duck, duck-before-rotate, breakable-glass utility/stealth guards).
    if (trace_body_tact_vantages_on() && btc1g::g_btc1.loaded()) {
        if (out_dec->valid && bin.alive && !bin.remote_or_dead &&
            out_dec->vantage_assigned && out_dec->vantage_post_idx < btc1g::g_btc1.vantages().size()) {
            const auto* vst = trace_body_vantage_state(bot_ent);
            if (!vst || !vst->active || vst->post_idx != out_dec->vantage_post_idx) {
                const std::int32_t cap = (out_dec->vantage_hold_cap_ms > 0) ? out_dec->vantage_hold_cap_ms : 10000;
                trace_body_vantage_begin(bot_ent, out_dec->vantage_post_idx,
                                         btc1g::g_btc1.vantages()[out_dec->vantage_post_idx],
                                         now_ms, cap, bottact::kVantageArrivalRadiusU);
            } else if (g_brain.hold_patience_level() >= 0 && out_dec->vantage_hold_cap_ms > 0) {
                trace_body_vantage_sync_cap(bot_ent, now_ms, out_dec->vantage_hold_cap_ms);
            }
        } else if (trace_body_vantage_active(bot_ent)) {
            trace_body_vantage_clear(bot_ent);
        }
        // Suppress close utility throws if currently holding an intact breakable-glass window (h-1203-103942-03da).
        const auto* vo = trace_body_vantage_out(bot_ent);
        if (vo && vo->block_close_utility &&
            (out_dec->action.kind == botbrain::ACT_THROW_FRAG || out_dec->action.kind == botbrain::ACT_THROW_TACTICAL)) {
            out_dec->action = botbrain::BrainActionOut{};
            g_brain.clear_action(bot_ent);
        }
    }
    // Tactical Positioning v2 (low-cover-and-routes):
    // Upgrade ONLY raw unverified .btz zd->cover_pos anchors (never live-checked cover, overlooks, or mine spots)
    // to a direction-verified.btc1 low-cover spot; for interior corner holdouts (INTENT_HOLDOUT_PRIMARY /
    // ROTATE), verify crouch-eye (+40 u) -> look_pt via spot_line_hit AFTER apply_tact_offangle() on the final
    // goal_pos/look_pt instead of blindly stripping stance_pref=1->0!
    bool chosen_low_cover = false;
    bool need_holdout_crouch_verify = false;
    if (out_dec->valid && bin.alive && !bin.remote_or_dead &&
        !g_brain.fire_use(bot_ent).active() && btzg::g_btz.loaded() &&
        !g_brain.bot_mine_walk_pending(bot_ent) &&
        g_brain.poll_action(bot_ent).kind != botbrain::ACT_PLACE_MINE) {
        const bool is_cover_fallback =
            (out_dec->intent == botbrain::INTENT_COVER_RETREAT && !g_brain.live_cover_on()) ||
            ((out_dec->intent == botbrain::INTENT_HOLDOUT_PRIMARY ||
              out_dec->intent == botbrain::INTENT_HOLDOUT_ROTATE) && !g_brain.hold_cover_on());
        const std::uint32_t Z = btzg::g_btz.zone_count();
        if (is_cover_fallback && out_dec->target_zone < Z) {
            const auto* zd = btzg::g_btz.zone(out_dec->target_zone);
            bool matches_raw_cover = false;
            if (zd) {
                for (std::uint32_t k = 0u; k < zd->cover_count && k < 2u; ++k) {
                    const float dx = out_dec->goal_pos.x - zd->cover_pos[k][0];
                    const float dy = out_dec->goal_pos.y - zd->cover_pos[k][1];
                    const float dz = out_dec->goal_pos.z - zd->cover_pos[k][2];
                    if (dx * dx + dy * dy + dz * dz <= 4.0f) {
                        matches_raw_cover = true;
                        break;
                    }
                }
            }
            if (matches_raw_cover) {
                const std::uint16_t tz = static_cast<std::uint16_t>(out_dec->target_zone);
                const botbtc1::LowCoverSpot* chosen = nullptr;
                if (btc1g::g_btc1.loaded()) {
                    const int sk_low = trace_body_tact_dials(bot_ent).lowcover;
                    bool have_tp = false;
                    botbtc1::Vec3f tp{};
                    if (out_dec->has_look_pt) {
                        tp = botbtc1::Vec3f{out_dec->look_pt.x, out_dec->look_pt.y, out_dec->look_pt.z};
                        have_tp = true;
                    } else if (beliefg::g_belief.loaded()) {
                        const auto pq = beliefg::g_belief.query_preaim(bot_ent, out_dec->target_zone);
                        if (pq.ok) {
                            tp = botbtc1::Vec3f{pq.aim_pt.x, pq.aim_pt.y, pq.aim_pt.z};
                            have_tp = true;
                        }
                    }
                    if (have_tp && sk_low > 0) {
                        const botbtc1::Vec3f bp{bin.origin.x, bin.origin.y, bin.origin.z};
                        const botbtc1::LowCoverSpot* c = btc1g::g_btc1.best_low_cover(tz, bp, tp, sk_low);
                        if (c && !((c->flags & botbtc1::kLowFlagVehicleHull) != 0u &&
                                   c->cover_top_dz > bottact::kConservativeVehicleTopDzMax)) {
                            chosen = c;
                        }
                    }
                }
                if (chosen) {
                    out_dec->goal_pos = botbrain::Vec3f{chosen->pos.x, chosen->pos.y, chosen->pos.z};
                    chosen_low_cover = true;
                } else if (out_dec->stance_pref >= 1) {
                    const bool is_holdout_crouch =
                        (out_dec->intent == botbrain::INTENT_HOLDOUT_PRIMARY ||
                         out_dec->intent == botbrain::INTENT_HOLDOUT_ROTATE);
                    if (is_holdout_crouch) {
                        need_holdout_crouch_verify = true;
                    } else {
                        out_dec->stance_pref = 0;  // unverified raw .btz cover_pos -> stay standing
                    }
                }
            }
        }
    }
    apply_tact_offangle(bot_ent, now_ms, bin, out_dec);
    {
        botnav::hal::WaistCoverStanceIn wci{};
        wci.bot_ent                    = bot_ent;
        wci.chosen_low_cover           = chosen_low_cover;
        wci.need_holdout_crouch_verify = need_holdout_crouch_verify;
        wci.strip_when_no_look_pt      = true;
        wci.preserve_prone_holds       = false;
        bool wc_cache_hit = false;
        const auto wc_res = botnav::hal::apply_waist_cover_stance_downgrade(
            g_brain, g_offangle_tbl, wci, bin, *out_dec,
            [&](const botbrain::Vec3f& a, const botbrain::Vec3f& b) noexcept -> botbrain::ShotLine {
                const LineHit h = spot_line_hit(a, b, g_spot_list_on, bot_ent);
                if (h == LineHit::Open)    return botbrain::ShotLine::Open;
                if (h == LineHit::Blocked) return botbrain::ShotLine::Blocked;
                return botbrain::ShotLine::Unknown;
            },
            &g_offangle_tbl.waist_cover_cache[static_cast<std::size_t>(bot_ent)],
            &wc_cache_hit);
        if (!wc_cache_hit) {
            if (wc_res == botnav::hal::WaistCoverStanceResult::kStripped) {
                ++g_crouch_eye_stripped;
            } else if (wc_res == botnav::hal::WaistCoverStanceResult::kKept) {
                ++g_crouch_eye_kept;
            }
        }
    }
    apply_smoke_tactics(bot_ent, now_ms, bin, out_dec);
    if (out_drives) *out_drives = g_brain.bot_drives(bot_ent, now_ms);
    g_seed_locked = true;
    const long long us = micros() - t0;
    g_us_total += us;
    if (us > g_us_worst) g_us_worst = us;

    note_fire(bot_ent, now_ms);  // print-only, after the timing

    // Print-only, after the timing (low-clip reload). A step without gun data keeps the last reload state, so a
    // running reload is not counted twice.
    if (alive && g_brain.stats().decisions != decisions_before) ++(bin.clip_size > 0 ? g_sized : g_unsized);
    if (!alive) {
        g_was_reloading[bot_ent] = false;
    } else if (gun) {
        if (gun->is_reloading && !g_was_reloading[bot_ent] && gun->known && gun->clip_ammo > 0) ++g_partial_starts;
        g_was_reloading[bot_ent] = gun->is_reloading;
    }

    // Print-only, after the timing (live-cover telemetry). The corridor's two answers are about the goal of this
    // bot's last decision, so they go to the open retreat before the new decision can end it.
    botretreat::Track& rt = g_rt[bot_ent];
    botretreat::Row row{};
    const float pos[3] = {origin.x, origin.y, origin.z};
    if (!alive) {
        cut_retreat(bot_ent, botretreat::End::Died, now_ms);
    } else {
        if (botretreat::observe(rt, g_rtc, now_ms, pos, corridor_arrived, corridor_bad_path, &row)) {
            print_retreat(bot_ent, now_ms, row);
        }
        const float goal[3] = {out_dec->goal_pos.x, out_dec->goal_pos.y, out_dec->goal_pos.z};
        const bool retreat = out_dec->valid && out_dec->intent == botbrain::INTENT_COVER_RETREAT;
        if (botretreat::decided(rt, g_rtc, now_ms, retreat, out_dec->goal_seq, goal, out_dec->goal_radius, pos,
                                &row)) {
            print_retreat(bot_ent, now_ms, row);
        }
    }

    // For brain_lab_v1 only.
    if (alive) {
        LabIn& lab = g_lab[bot_ent];
        lab.set = true;
        lab.now_ms = now_ms;
        lab.has_target = has_target;
        lab.visible = visible_enemies;
        lab.health = health;
        lab.out = *out_dec;
        lab.pressure = out_drives ? out_drives->pressure : 0.0f;
    }
    return out_dec->valid;
}

bool trace_brain_sky_gun_target(int bot_ent, botbrain::SkyGunTarget* out) {
    if (!out) return false;
    *out = botbrain::SkyGunTarget{};
    if (!braing::g_native_brain_on || braing::g_brain.sky_guns() == 0) return false;
    *out = braing::g_brain.sky_gun_target(bot_ent);
    return out->active;
}

// Read-only S&D bomb timer/defender query for Quiet Approach's < 18 s post-plant defuse sprint guard.
bool trace_brain_sd_bomb_state(int bot_ent, bool* out_planted, float* out_timer_s, bool* out_is_defender) {
    if (!braing::g_native_brain_on) {
        if (out_planted) *out_planted = false;
        if (out_timer_s) *out_timer_s = 0.0f;
        if (out_is_defender) *out_is_defender = false;
        return false;
    }
    return braing::g_brain.sd_bomb_state(bot_ent, out_planted, out_timer_s, out_is_defender);
}

bool trace_brain_sd_quiet_state(int bot_ent, int team, botbrain::SdQuietState* out) {
    if (!out) return false;
    *out = botbrain::SdQuietState{};
    if (!braing::g_native_brain_on) return false;
    *out = braing::g_brain.sd_quiet_state(bot_ent, team);
    return out->valid;
}

bool trace_brain_living_rework_on() {
    return braing::g_native_brain_on && braing::g_brain.living_rework_on();
}

bool trace_brain_buddy_yield(int bot_ent, botbuddy::PersonalSpaceOut* out) {
    if (!out || !braing::g_native_brain_on || !braing::g_brain.buddy_pairs_on()) return false;
    *out = braing::g_brain.buddy_personal_space(bot_ent);
    if (out->must_yield && polyg::pg_loaded && polyg::pg_poly.f.h.cell > 0.0f) {
        const auto pr = polyg::pg_poly.project(
            botnav::poly::V3{out->yield_pos.x, out->yield_pos.y, out->yield_pos.z}, 32.0);
        const auto& pf = polyg::pg_poly.f;
        bool ok = false;
        if (pr.ok && pr.cell < pf.cells.size() && pr.area < pf.areas.size() &&
            (pf.areas[pr.area].flags & botnav::poly::kAreaNoStand) == 0u) {
            const float cstep = pf.h.cell;
            const auto& c = pf.cells[pr.cell];
            const float px = static_cast<float>(c.ix) * cstep;
            const float py = static_cast<float>(c.iy) * cstep;
            const float pz = static_cast<float>(pr.z);
            const float dx = px - out->yield_pos.x;
            const float dy = py - out->yield_pos.y;
            if (dx * dx + dy * dy <= 48.0f * 48.0f && std::fabs(pz - out->yield_pos.z) <= 36.0f) {
                out->yield_pos = botbuddy::Vec3f{px, py, pz};
                ok = true;
            }
        }
        if (!ok) {
            out->must_yield = false;
            return false;
        }
    }
    return out->must_yield;
}

// Wave B W5: TDM smart outdoor cover-path overlook exposure mask for botnav_body_glue.inl A* route planner.
// Returns true ONLY in TDM (MODE_WAR); out_mask[az]=0 keeps open outdoor ground penalty-free until an enemy
// actually appears on an overlook watching az.
bool trace_brain_tdm_outdoor_overlook_mask(int cov_bctx, std::int32_t now_ms,
                                           std::uint8_t* out_mask, std::uint32_t zone_count) {
    if (!braing::g_native_brain_on || !out_mask || zone_count == 0u) return false;
    if (braing::g_brain.mode_id() != botmode::MODE_WAR) return false;
    if (!btzg::g_btz.loaded() || !beliefg::g_belief.loaded()) return false;
    return bottact::fill_tdm_outdoor_overlook_mask(btzg::g_btz, beliefg::g_belief, cov_bctx, now_ms, out_mask, zone_count);
}

bool trace_brain_tbag_on() {
    return braing::g_native_brain_on && braing::g_tbag_on;
}

void trace_brain_eyes_priority(int bot_ent, int now_ms, int* out_nem_ent, std::uint8_t* out_nem_tier, int* out_streaker_ent) {
    if (out_nem_ent) *out_nem_ent = -1;
    if (out_nem_tier) *out_nem_tier = 0u;
    if (out_streaker_ent) *out_streaker_ent = -1;
    if (!braing::g_native_brain_on || !braing::g_brain.living_rework_on()) return;
    const auto d = braing::g_brain.bot_drives(bot_ent, now_ms);
    if (out_nem_ent) *out_nem_ent = d.nemesis_ent;
    if (out_nem_tier) *out_nem_tier = d.nemesis_tier;
    if (out_streaker_ent) *out_streaker_ent = d.streaker_ent;
}

bool trace_brain_has_chat_events() {
    return braing::g_native_brain_on && braing::g_brain.living_rework_on() && braing::g_brain.has_chat_events();
}

std::size_t trace_brain_drain_chat_events(botbrain::BrainChatEvent* out, std::size_t cap) {
    if (!braing::g_native_brain_on || !braing::g_brain.living_rework_on()) return 0u;
    return braing::g_brain.drain_chat_events(out, cap);
}

void trace_brain_push_chat_event(int actor_ent, int subject_ent, botbrain::BrainChatKind kind,
                                 std::uint8_t detail, int now_ms) {
    if (!braing::g_native_brain_on || !braing::g_brain.living_rework_on()) return;
    if (actor_ent < 0 || actor_ent >= static_cast<int>(botbrain::kMaxBots)) return;
    const std::int8_t se = (subject_ent >= 0 && subject_ent < static_cast<int>(botbrain::kMaxBots))
        ? static_cast<std::int8_t>(subject_ent) : static_cast<std::int8_t>(-1);
    braing::g_brain.push_chat_event_external(static_cast<std::uint8_t>(actor_ent), se, kind, detail, now_ms);
}

bool trace_brain_last_kill_info(int bot_ent, int* out_ms, botbrain::Vec3f* out_victim_pos,
                                bool* out_nem, bool* out_streaker, bool* out_sd_final) {
    if (!braing::g_native_brain_on || !braing::g_brain.living_rework_on()) return false;
    return braing::g_brain.last_kill_info(bot_ent, out_ms, out_victim_pos, out_nem, out_streaker, out_sd_final);
}

// ------------------------------------------------ Flat GSC Op Router (8 ops)
bool trace_brain_dispatch(botnav::opcodes::BotOp op) {
    using namespace braing;
    using botnav::opcodes::BotOp;

    if (op == BotOp::kBrainModeV2) {
        // (op, mode_flags, score_axis, score_allies, score_limit, time_left_ms,
        //  time_limit_ms, round_num, air_axis, air_allies, bomb_left_ms [, match_seed_opt])
        ++g_mode_calls;
        const int now_ms = level_time();
        bodyg::refresh_frame_config(now_ms);
        refresh_brain_config(now_ms);

        // Optional deterministic seed, unc_lobby, or bots_brain_chemistry override before first decision
        if (!g_seed_locked) {
            std::uint64_t new_seed = g_match1_latch.effective_seed(g_match_seed);
            if (arg_given(11) && arg_type(11) == kTypeInt) {
                const int s_opt = Scr_GetInt(11);
                if (s_opt > 0) new_seed = static_cast<std::uint64_t>(s_opt);
            }
            const int chem_ov = read_chem_override();
            const int eff_chem_ov = g_match1_latch.effective_chem_override(chem_ov);
            const bool unc_on = read_unc_lobby();
            if (new_seed != g_match_seed || chem_ov != g_last_chem_ov || unc_on != g_last_unc_lobby) {
                g_match_seed = new_seed;
                g_last_chem_ov = chem_ov;
                g_last_unc_lobby = unc_on;
                g_brain.set_chemistry_v2(read_chem_v2_on());
                g_brain.on_map_init(&btzg::g_btz, &beliefg::g_belief, g_match_seed, eff_chem_ov,
                                    current_gametype(), g_map_name.c_str(),
                                    g_map_prev_auto_chem, g_last_unc_lobby);
                if (has_saved_round_state()) {
                    g_brain.restore_round_siege_state(
                        g_saved_round_index, g_saved_init_blitz_team, g_saved_siege_bound_once);
                    restore_saved_sd_def_state();
                }
                if (g_last_chem_ov < 0) {
                    g_prev_auto_chem = static_cast<int>(g_brain.chemistry());
                }
                std::fill_n(g_last_human_meta, botbrain::kMaxBots, false);
            }
        }

        // canonical IW5 team order (axis=1 first, allies=2 second)
        g_match.mode_flags = static_cast<std::uint32_t>(eyesg::opt_int(1, static_cast<int>(botbrain::kModeFlagTeambased)));
        if (bodyg::read_dvar_int("g_hardcore", 0) != 0) {
            g_match.mode_flags |= botbrain::kModeFlagHardcore;
        }
        g_match.score_axis = eyesg::opt_int(2, 0);
        g_match.score_allies = eyesg::opt_int(3, 0);
        g_match.score_limit = eyesg::opt_int(4, 75);
        g_match.time_left_ms = eyesg::opt_int(5, 600000);
        g_match.time_limit_ms = eyesg::opt_int(6, 600000);
        g_match.round_num = eyesg::opt_int(7, 1);
        const int air_ax = eyesg::opt_int(8, 0);
        const int air_al = eyesg::opt_int(9, 0);
        g_match.enemy_airstreak_axis = static_cast<std::uint8_t>(air_ax < 0 ? 0 : (air_ax > 2 ? 2 : air_ax));
        g_match.enemy_airstreak_allies = static_cast<std::uint8_t>(air_al < 0 ? 0 : (air_al > 2 ? 2 : air_al));
        g_match.bomb_left_ms = eyesg::opt_int(10, 0);
        refresh_alive_counts_into_match(now_ms);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBrainObjV2) {
        // (op, slot_idx, kind, pos_vec3, radius, owner_team, progress_01, obj_flags,
        //  urgency, carrier_ent, deliver_pos_vec3, expire_ms, min_def, max_atk)
        ++g_obj_calls;
        const int slot_idx = eyesg::opt_int(1, -1);
        if (slot_idx < 0) {
            g_brain.clear_objectives();
            g_uav_objs.fill(botbrain::ObjectiveDescriptor{});
            stuckg::g_log.objs_clear();
            Scr_AddInt(1);
            return true;
        }
        if (slot_idx >= static_cast<int>(botbrain::kMaxObjectives)) {
            Scr_AddInt(0);
            return true;
        }
        botbrain::ObjectiveDescriptor desc{};
        const int k = eyesg::opt_int(2, 0);
        if (k < 0 || k > static_cast<int>(botbrain::OBJ_FRONTLINE_ANCHOR)) {
            Scr_AddInt(0);
            return true;
        }
        desc.kind = static_cast<botbrain::ObjectiveKind>(k);
        Vec3 pv{};
        if (arg_given(3) && arg_type(3) == kTypeVector && arg_vec("brain_obj_v2", 3, &pv)) {
            desc.pos = botbrain::Vec3f{pv.x, pv.y, pv.z};
            desc.zone_id = beliefg::zone_of_pos(pv.x, pv.y, pv.z);
            if (desc.zone_id == botbrain::kNoZone &&
                desc.kind != botbrain::OBJ_NONE &&
                desc.kind != botbrain::OBJ_SURVIVE_HUNT &&
                desc.kind != botbrain::OBJ_FRONTLINE_ANCHOR &&
                polyg::pg_loaded && btzg::g_btz.loaded() &&
                std::isfinite(pv.x) && std::isfinite(pv.y) && std::isfinite(pv.z)) {
                const botnav::poly::V3 p3{pv.x, pv.y, pv.z};
                // Try same-story <=64 u drop first so a crate/trigger beside a balcony or stairwell
                // never snaps past an upper floor onto a lower story; only extend to 160 u for
                // high-floating OBJ_CAPTURE_ZONE markers when no floor exists within 64 u.
                botnav::poly::Projection pr = polyg::pg_poly.project_down_fallback(p3, 48.0, 64.0);
                if (!pr.ok && desc.kind == botbrain::OBJ_CAPTURE_ZONE) {
                    pr = polyg::pg_poly.project_down_fallback(p3, 48.0, 160.0);
                }
                if (pr.ok) {
                    const std::uint8_t zi = btzg::g_btz.zone_of_area(pr.area);
                    if (zi < btzg::g_btz.zone_count()) {
                        desc.pos.z = static_cast<float>(pr.z);
                        desc.zone_id = zi;
                    }
                }
            }
        }
        desc.radius = fastmove::clampf(eyesg::opt_flt(4, 64.0f), 8.0f, 512.0f);
        // canonical IW5 team_id (0=neutral, 1=axis, 2=allies)
        const int ot = eyesg::opt_int(5, 0);
        desc.owner_team = static_cast<std::uint8_t>((ot == 1 || ot == 2) ? ot : 0);
        desc.progress_01 = fastmove::clampf(eyesg::opt_flt(6, 0.0f), 0.0f, 1.0f);
        desc.obj_flags = static_cast<std::uint32_t>(eyesg::opt_int(7, 0));
        desc.urgency = fastmove::clampf(eyesg::opt_flt(8, 0.5f), 0.0f, 1.0f);
        desc.carrier_ent = eyesg::opt_int(9, -1);
        Vec3 dv{};
        if (arg_given(10) && arg_type(10) == kTypeVector && arg_vec("brain_obj_v2", 10, &dv)) {
            desc.deliver_pos = botbrain::Vec3f{dv.x, dv.y, dv.z};
            desc.deliver_zone = beliefg::zone_of_pos(dv.x, dv.y, dv.z);
            if (desc.deliver_zone == botbrain::kNoZone &&
                polyg::pg_loaded && btzg::g_btz.loaded() &&
                std::isfinite(dv.x) && std::isfinite(dv.y) && std::isfinite(dv.z)) {
                const botnav::poly::Projection pr =
                    polyg::pg_poly.project_down_fallback(botnav::poly::V3{dv.x, dv.y, dv.z}, 48.0, 64.0);
                if (pr.ok) {
                    const std::uint8_t zi = btzg::g_btz.zone_of_area(pr.area);
                    if (zi < btzg::g_btz.zone_count()) {
                        desc.deliver_pos.z = static_cast<float>(pr.z);
                        desc.deliver_zone = zi;
                    }
                }
            }
        }
        desc.expire_ms = eyesg::opt_int(11, 0);
        const int md = eyesg::opt_int(12, 0);
        const int ma = eyesg::opt_int(13, 4);
        desc.min_def = static_cast<std::uint8_t>(md < 0 ? 0 : (md > 18 ? 18 : md));
        desc.max_atk = static_cast<std::uint8_t>(ma < 0 ? 0 : (ma > 18 ? 18 : ma));

        const bool ok = g_brain.set_objective(static_cast<std::uint32_t>(slot_idx), desc);
        if (ok) {
            g_uav_objs[static_cast<std::size_t>(slot_idx)] = desc;
            update_carrier_ping_from_obj(desc, level_time());
            stuckg::g_log.obj(slot_idx, level_time(), static_cast<int>(desc.kind), desc.owner_team, desc.radius,
                              desc.obj_flags, botstuck::V3{desc.pos.x, desc.pos.y, desc.pos.z});
            boxg::score(level_time(), slot_idx, static_cast<int>(desc.kind), desc.owner_team, desc.radius,
                        desc.obj_flags, botbox::V3{desc.pos.x, desc.pos.y, desc.pos.z});
        }
        Scr_AddInt(ok ? 1 : 0);
        return true;
    }

    if (op == BotOp::kBrainSpawnPriorV2) {
        // (op, team_id, opp_spawn_vec3, mode)
        //   team_id: canonical 1=axis (ctx 0), 2=allies (ctx 1)
        //   mode: 1 = clear+add, 0 = add, 2 = optional add + commit ONCE to BeliefEngine::seed_round_spawn_prior
        const int team_id = eyesg::opt_int(1, 0);
        const int ctx = botbrain::detail::team_to_ctx(team_id);
        if (ctx < 0 || !btzg::g_btz.loaded() || !beliefg::g_belief.loaded()) {
            Scr_AddInt(0);
            return true;
        }
        const int mode = eyesg::opt_int(3, 0);
        if (mode == 1) {
            g_spawn_zone_cnt[ctx] = 0u;
        }
        Vec3 sp{};
        if (arg_given(2) && arg_type(2) == kTypeVector && arg_vec("brain_spawn_prior_v2", 2, &sp)) {
            add_spawn_prior_point(ctx, sp);
        }
        if (mode == 2) {
            if (g_spawn_zone_cnt[ctx] > 0u) {
                beliefg::g_belief.seed_round_spawn_prior(ctx, g_spawn_zones[ctx], g_spawn_zone_cnt[ctx], level_time());
                ++g_prior_commits;
            }
            const int cnt = static_cast<int>(g_spawn_zone_cnt[ctx]);
            g_spawn_zone_cnt[ctx] = 0u;
            Scr_AddInt(cnt);
            return true;
        }
        Scr_AddInt(static_cast<int>(g_spawn_zone_cnt[ctx]));
        return true;
    }

    if (op == BotOp::kBrainProfileV2) {
        // (op, bot_ent, arch_id_or_str, skill_band, equip_mask, streak_ready_mask,
        //  streak_count, has_cqc_secondary, has_aa_launcher, is_bomb_carrier, role_override)
        ++g_prof_calls;
        const int bot_ent = eyesg::opt_int(1, -1);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) {
            Scr_AddInt(0);
            return true;
        }
        botbrain::BotProfileIn prof = g_profiles[bot_ent];
        botbrain::ArchetypeId arch = prof.archetype;
        if (arg_given(2)) {
            if (parse_archetype(2, &arch)) {
                prof.archetype = arch;
            } else {
                ++g_bad_arch_calls;
            }
        }
        const int sb = eyesg::opt_int(3, 3);
        prof.skill_band = static_cast<std::uint8_t>(sb < 0 ? 0 : (sb > 7 ? 7 : sb));
        prof.equip_mask = static_cast<std::uint32_t>(eyesg::opt_int(4, 0));
        prof.streak_ready_mask = static_cast<std::uint32_t>(eyesg::opt_int(5, 0));
        prof.streak_count = eyesg::opt_int(6, 0);
        prof.has_cqc_secondary = eyesg::opt_int(7, 0) != 0;
        prof.has_aa_launcher = eyesg::opt_int(8, 0) != 0;
        prof.is_bomb_carrier = eyesg::opt_int(9, 0) != 0;
        const int ro = eyesg::opt_int(10, 0);
        prof.role_override = static_cast<std::uint8_t>(ro < 0 ? 0 : (ro > 3 ? 3 : ro));
        // A new life (gun switch-back): not known until the next brain_equip_v1, at most 1 s later.
        prof.holding_secondary = false;
        prof.main_gun_ready = false;
        prof.holding_close_gun = false;
        prof.has_sky_lmg = false;
        prof.has_thermal = false;
        prof.never_tilts = eyesg::opt_int(11, 0) != 0;

        g_profiles[bot_ent] = prof;
        g_profile_set[bot_ent] = true;
        g_brain.set_profile(bot_ent, prof, true);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBrainEquipV1) {
        // Fast mid-life refresh: (op, bot_ent, equip_mask, packed_streaks_and_flags)
        //   packed: b0..7 streak_ready_mask, b8..15 streak_count, b16 cqc_sec, b17 aa, b18 bomb_carrier, b19..20 role_override,
        //           b21 off its main gun, b22 main gun ready, b23 close-range gun in hand (0 from an older pack)
        const int bot_ent = eyesg::opt_int(1, -1);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) {
            Scr_AddInt(0);
            return true;
        }
        auto& prof = g_profiles[bot_ent];
        prof.equip_mask = static_cast<std::uint32_t>(eyesg::opt_int(2, 0));
        const std::uint32_t pk = static_cast<std::uint32_t>(eyesg::opt_int(3, 0));
        prof.streak_ready_mask = pk & 0xFFu;
        prof.streak_count = static_cast<int>((pk >> 8) & 0xFFu);
        prof.has_cqc_secondary = ((pk & (1u << 16)) != 0u);
        prof.has_aa_launcher = ((pk & (1u << 17)) != 0u);
        prof.is_bomb_carrier = ((pk & (1u << 18)) != 0u);
        prof.role_override = static_cast<std::uint8_t>((pk >> 19) & 0x3u);
        prof.holding_secondary = (pk & (1u << 21)) != 0u;
        prof.main_gun_ready = (pk & (1u << 22)) != 0u;
        prof.holding_close_gun = (pk & (1u << 23)) != 0u;
        prof.has_sky_lmg = (pk & (1u << 24)) != 0u;
        prof.has_thermal = (pk & botbrain::kEquipThermal) != 0u;
        if (prof.holding_secondary) {
            ++g_swap_held;
            if (prof.main_gun_ready) ++g_swap_ready;
        }
        g_brain.set_profile(bot_ent, prof, false);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBrainChemV1) {
        // Lobby Chemistry Sync (Rev 2 / GSC Op 405 contract):
        //   brain_chem_v1("id")                      -> scalar int chemistry_id (0..4, zero array allocs)
        //   brain_chem_v1("theme_lifted")            -> scalar int uint32 bitmask (bit 0 rusher never set)
        //   brain_chem_v1("camper_cap" [, team_id])  -> scalar int 1..3 (team_id: 1=axis, 2=allies, 0=none)
        //   brain_chem_v1("banter_scale")            -> scalar float (0.0f when bots_banter==0 || bots_main_chat<=0)
        //   brain_chem_v1(arch_id_or_str [, team_id])-> team-aware float multiplier (CHEM_SIEGE_CLASH aware)
        //   brain_chem_v1()                          -> [chemistry_id (0..4), mult_0, ..., mult_19]
        const bool want_chem_v2 = read_chem_v2_on();
        if (want_chem_v2 != g_brain.chemistry_v2_on()) {
            g_brain.set_chemistry_v2(want_chem_v2);
        }
        const int chem_ov = read_chem_override();
        if (!g_seed_locked) {
            const bool unc_on = read_unc_lobby();
            if (chem_ov != g_last_chem_ov || unc_on != g_last_unc_lobby) {
                g_last_chem_ov = chem_ov;
                g_last_unc_lobby = unc_on;
                const int eff_chem_ov = g_match1_latch.effective_chem_override(chem_ov);
                g_brain.on_map_init(&btzg::g_btz, &beliefg::g_belief, g_match_seed, eff_chem_ov,
                                    current_gametype(), g_map_name.c_str(),
                                    g_map_prev_auto_chem, g_last_unc_lobby);
                if (has_saved_round_state()) {
                    g_brain.restore_round_siege_state(
                        g_saved_round_index, g_saved_init_blitz_team, g_saved_siege_bound_once);
                    restore_saved_sd_def_state();
                }
                if (g_last_chem_ov < 0) {
                    g_prev_auto_chem = static_cast<int>(g_brain.chemistry());
                }
                std::fill_n(g_last_human_meta, botbrain::kMaxBots, false);
            }
        } else if (chem_ov != g_last_chem_ov) {
            g_last_chem_ov = chem_ov;
            g_brain.set_chemistry(g_match1_latch.effective_chem_override(chem_ov));
        }
        if (arg_given(1)) {
            if (arg_type(1) == kTypeString) {
                const char* s = Scr_GetString(1);
                if (s && std::strcmp(s, "id") == 0) {
                    Scr_AddInt(static_cast<int>(g_brain.chemistry()));
                    return true;
                }
                if (s && std::strcmp(s, "theme_lifted") == 0) {
                    Scr_AddInt(static_cast<int>(g_brain.theme_lifted_mask()));
                    return true;
                }
                if (s && std::strcmp(s, "camper_cap") == 0) {
                    const int team_id = eyesg::opt_int(2, botbrain::kTeamNone);
                    Scr_AddInt(g_brain.tdm_camper_cap_for_team(team_id));
                    return true;
                }
                if (s && std::strcmp(s, "banter_scale") == 0) {
                    const int team_id = eyesg::opt_int(2, botbrain::kTeamNone);
                    Scr_AddFloat(trace_brain_banter_scale(team_id));
                    return true;
                }
            }
            botbrain::ArchetypeId id = botbrain::ARCH_RUSHER;
            if (parse_archetype(1, &id)) {
                const int team_id = eyesg::opt_int(2, botbrain::kTeamNone);
                Scr_AddFloat(g_brain.chemistry_weight_mult(id, team_id));
            } else {
                ++g_bad_arch_calls;
                Scr_AddFloat(1.0f);
            }
            return true;
        }
        Scr_MakeArray();
        Scr_AddInt(static_cast<int>(g_brain.chemistry())); Scr_AddArray();
        for (std::uint8_t i = 0; i < botbrain::ARCH_COUNT; ++i) {
            Scr_AddFloat(g_brain.chemistry_weight_mult(static_cast<botbrain::ArchetypeId>(i)));
            Scr_AddArray();
        }
        return true;
    }

    if (op == BotOp::kBrainActionV1) {
        // (op, bot_ent [, consume_01]) -> [act_kind, target_vec3, target_ent, param_int, action_seq]
        ++g_act_polls;
        const int bot_ent = eyesg::opt_int(1, -1);
        const bool consume = eyesg::opt_int(2, 0) != 0;
        botbrain::BrainActionOut act{};
        if (g_native_brain_on && bot_ent >= 0 && bot_ent < static_cast<int>(botbrain::kMaxBots)) {
            act = g_brain.poll_action(bot_ent);
            // Native Offhands: keep ACT_THROW_FRAG (1) & ACT_THROW_TACTICAL (2) purely in C+
            // when bots_native_offhand is active (do NOT clear here; body_goal_v2 consumes them).
            if (trace_body_native_offhand_active() &&
                (act.kind == botbrain::ACT_THROW_FRAG || act.kind == botbrain::ACT_THROW_TACTICAL)) {
                act = botbrain::BrainActionOut{};
            } else if (trace_body_tact_vantages_on() &&
                       (act.kind == botbrain::ACT_THROW_FRAG || act.kind == botbrain::ACT_THROW_TACTICAL) &&
                       trace_body_vantage_out(bot_ent) && trace_body_vantage_out(bot_ent)->block_close_utility) {
                if (consume) g_brain.clear_action(bot_ent);
                act = botbrain::BrainActionOut{};
            } else if (consume && act.kind != botbrain::ACT_NONE) {
                g_brain.clear_action(bot_ent);
            }
        }
        const float pt[3] = {act.target_pt.x, act.target_pt.y, act.target_pt.z};
        Scr_MakeArray();
        Scr_AddInt(static_cast<int>(act.kind));      Scr_AddArray();  // [0] act_kind
        Scr_AddVector(pt);                           Scr_AddArray();  // [1] target_vec3
        Scr_AddInt(act.target_ent);                  Scr_AddArray();  // [2] target_ent
        Scr_AddInt(act.param_int);                   Scr_AddArray();  // [3] param_int
        Scr_AddInt(static_cast<int>(act.action_seq));Scr_AddArray();  // [4] action_seq
        return true;
    }

    if (op == BotOp::kBrainSkyV2) {
        // (op, index, count, kind, ent, team_id, owner_ent, pos_vec3, vel_vec3, health_left, flares, age_ms) -> 1, or 0
        // if it doesn't fit. One call for each aircraft in modes_sky_list(), in order from index 0. With count 0, the
        // sky is clear, and the rest can be left out. Flares aren't used yet. Both places must be vectors.
        const int now_ms = level_time();
        const int index = eyesg::opt_int(1, -1);
        const int count = eyesg::opt_int(2, -1);
        botsky::Craft c{};
        bool ok = count == 0;
        if (count > 0) {
            const int kind = eyesg::opt_int(3, 0);
            Vec3 pv{}, vv{};
            ok = kind >= botsky::kAttackHeli && kind <= botsky::kReaper &&
                 arg_given(7) && arg_type(7) == kTypeVector && arg_vec("brain_sky_v2", 7, &pv) &&
                 arg_given(8) && arg_type(8) == kTypeVector && arg_vec("brain_sky_v2", 8, &vv);
            if (ok) {
                c.kind = static_cast<botsky::Kind>(kind);
                c.ent = eyesg::opt_int(4, -1);
                const int team = eyesg::opt_int(5, 0);  // 1=axis, 2=allies
                c.team = (team == botbrain::kTeamAxis || team == botbrain::kTeamAllies) ? team : 0;
                c.owner = eyesg::opt_int(6, -1);
                c.pos = {static_cast<float>(pv.x), static_cast<float>(pv.y), static_cast<float>(pv.z)};
                c.vel = {static_cast<float>(vv.x), static_cast<float>(vv.y), static_cast<float>(vv.z)};
                c.left = eyesg::opt_int(9, -1);
                const int age = eyesg::opt_int(11, 0);
                c.appeared_ms = now_ms - (age > 0 ? age : 0);
            }
        }
        ok = ok && g_brain.put_sky(index, count, c, now_ms);
        Scr_AddInt(ok ? 1 : 0);
        return true;
    }

    if (op == BotOp::kBrainSkyBotV1) {
        // (op, bot_ent, loaded_01, spare, can_lock_01, spawn_perk_01, busy_flags) -> 1 | 0
        // busy_flags: bit 0 planting, bit 1 defusing, bit 2 last_stand, bit 3 in_streak.
        const int bot_ent = eyesg::opt_int(1, -1);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) {
            Scr_AddInt(0);
            return true;
        }
        botsky::SkyBotIn s{};
        s.loaded = eyesg::opt_int(2, 0) != 0;
        const int spare = eyesg::opt_int(3, 0);
        s.spare = spare > 0 ? spare : 0;
        s.can_lock = eyesg::opt_int(4, 0) != 0;
        s.spawn_perk = eyesg::opt_int(5, 0) != 0;
        const std::uint32_t busy = static_cast<std::uint32_t>(eyesg::opt_int(6, 0));
        s.planting = (busy & (1u << 0)) != 0u;
        s.defusing = (busy & (1u << 1)) != 0u;
        s.last_stand = (busy & (1u << 2)) != 0u;
        s.in_streak = (busy & (1u << 3)) != 0u;
        s.updated_ms = level_time();
        g_brain.put_sky_bot(bot_ent, s);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBrainSkyHitV1) {
        // (op, victim_ent, weapon_str) -> 1 | 0. Classifies weapon via botsky::hit_by().
        const int victim = eyesg::opt_int(1, -1);
        if (victim < 0 || victim >= static_cast<int>(botbrain::kMaxBots)) {
            Scr_AddInt(0);
            return true;
        }
        const char* weap = (arg_given(2) && arg_type(2) == kTypeString) ? Scr_GetString(2) : "";
        const botsky::Kind kind = botsky::hit_by(weap ? weap : "");
        g_brain.on_sky_hit(victim, kind, level_time());
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBrainSkyDownV1) {
        // (op, shooter_ent, pilot_ent, pilot_is_human_01, pilot_present_01) -> [chat_kind, name_pilot_01, grudge_added_01]
        const int shooter = eyesg::opt_int(1, -1);
        const int pilot = eyesg::opt_int(2, -1);
        const bool pilot_human = eyesg::opt_int(3, 0) != 0;
        const bool pilot_present = eyesg::opt_int(4, 0) != 0;
        g_brain.on_sky_down(shooter, pilot_present ? pilot : -1, pilot_human, level_time());
        const botkit::SkyDownOut sd = botkit::on_aircraft_shot_down(pilot_human, pilot_present, chatglue::draw(100));
        Scr_MakeArray();
        Scr_AddInt(static_cast<int>(sd.chat));                      Scr_AddArray();
        Scr_AddInt(sd.name_pilot ? 1 : 0);                          Scr_AddArray();
        Scr_AddInt(sd.bot_pilot_grudge_add > 0.0f ? 1 : 0);         Scr_AddArray();
        return true;
    }

    if (op == BotOp::kKitBagV1) {
        // (op, bot_ent, tok, arch_id_or_str, diff_mask, has_sky_01) -> 1 | 0
        const int bot_ent = eyesg::opt_int(1, -1);
        const int tok_i = eyesg::opt_int(2, 0);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots) || tok_i <= 0) {
            Scr_AddInt(0);
            return true;
        }
        botbrain::ArchetypeId arch = g_profiles[bot_ent].archetype;
        if (arg_given(3)) parse_archetype(3, &arch);
        const std::uint32_t diff_mask = static_cast<std::uint32_t>(eyesg::opt_int(4, 0));
        const bool has_sky = eyesg::opt_int(5, 0) != 0;
        const std::uint64_t tok = static_cast<std::uint64_t>(tok_i);
        g_kit_tok[static_cast<std::size_t>(bot_ent)] = tok;
        g_kit.set_bag(bot_ent, tok, static_cast<int>(arch), diff_mask, has_sky, map_shape_from_btz());
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kKitDeathV1) {
        // (op, bot_ent, tok, killer_ent, killer_tok, killer_is_human_01, weapon_group_int) -> 1 | 0
        const int bot_ent = eyesg::opt_int(1, -1);
        const int tok_i = eyesg::opt_int(2, 0);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots) || tok_i <= 0) {
            Scr_AddInt(0);
            return true;
        }
        const int killer_ent = eyesg::opt_int(3, -1);
        const int ktok_i = eyesg::opt_int(4, 0);
        const bool killer_human = eyesg::opt_int(5, 0) != 0;
        const int wg_i = eyesg::opt_int(6, 0);
        const std::uint64_t tok = static_cast<std::uint64_t>(tok_i);
        const std::uint64_t ktok = (ktok_i > 0) ? static_cast<std::uint64_t>(ktok_i) : 0u;
        g_kit_tok[static_cast<std::size_t>(bot_ent)] = tok;
        if (killer_ent >= 0 && killer_ent < static_cast<int>(botbrain::kMaxBots) && ktok != 0u) {
            g_kit_tok[static_cast<std::size_t>(killer_ent)] = ktok;
        }
        const auto wg = (wg_i >= 0 && wg_i <= static_cast<int>(botkit::WeaponGroup::Aircraft))
                            ? static_cast<botkit::WeaponGroup>(wg_i)
                            : botkit::WeaponGroup::Other;
        g_kit.record_death(bot_ent, tok, ktok, killer_human, wg);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kKitRefusedV1) {
        // (op, bot_ent, tok) -> 1 | 0
        const int bot_ent = eyesg::opt_int(1, -1);
        const int tok_i = eyesg::opt_int(2, 0);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots) || tok_i <= 0) {
            Scr_AddInt(0);
            return true;
        }
        botsky::Places tmp = g_brain.sky_places();
        g_kit.refused(bot_ent, static_cast<std::uint64_t>(tok_i), tmp);
        if (std::memcmp(&tmp, &g_brain.sky_places(), sizeof(tmp)) != 0) {
            g_brain.sky_place_drop(bot_ent);
        }
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kKitAskV1) {
        // (op, bot_ent, tok, held_cls, support_01, support_pts, may_choose_01, has_sky_01,
        //  one_life_01, adapts, likes_lmg_01, side_id, team_size, is_ffa_01)
        // -> [cls, why_int, aircraft_num, cause_kind, subject_ent, weapon_group, shadow_cls, shadow_blocked_by]
        const int bot_ent = eyesg::opt_int(1, -1);
        const int tok_i = eyesg::opt_int(2, 0);
        const int now_ms = level_time();
        botkit::FullAnswer ans{};
        if (bot_ent >= 0 && bot_ent < static_cast<int>(botbrain::kMaxBots) && tok_i > 0) {
            const std::uint64_t tok = static_cast<std::uint64_t>(tok_i);
            g_kit_tok[static_cast<std::size_t>(bot_ent)] = tok;
            const int sky_mode = bodyg::read_dvar_int("bots_sky_guns", 2);
            const bool cc_on = bodyg::read_dvar_int("bots_class_change", 1) != 0;
            const int side = eyesg::opt_int(11, 0);
            const bool is_ffa = eyesg::opt_int(13, 0) != 0;
            botkit::FullAsk fa{};
            fa.sky.bot = bot_ent;
            fa.sky.token = tok;
            fa.sky.side = is_ffa ? 0 : side;
            fa.sky.team_size = eyesg::opt_int(12, 1);
            fa.sky.now_ms = now_ms;
            fa.sky.sky_on = (sky_mode == 2);
            fa.sky.may_choose = eyesg::opt_int(6, 0) != 0;
            fa.sky.has_sky_class = eyesg::opt_int(7, 0) != 0;
            fa.sky.one_life = eyesg::opt_int(8, 0) != 0;
            fa.sky.band = static_cast<int>(g_profiles[bot_ent].skill_band);
            fa.sky.adapts = eyesg::opt_int(9, 0);
            fa.sky.likes_lmg = eyesg::opt_int(10, 0) != 0;
            fa.sky.support = eyesg::opt_int(4, 0) != 0;
            fa.sky.support_points = eyesg::opt_int(5, 0);
            fa.sky.held = eyesg::opt_int(3, botkit::kMainClass);
            fa.class_change_on = cc_on;
            fa.is_ffa = is_ffa;
            fa.arch_id = static_cast<int>(g_profiles[bot_ent].archetype);

            std::array<botkit::Aircraft, botsky::SkyList::kMax> list{};
            const botsky::SkyList& sl = g_brain.sky_list();
            const int n = sl.size(now_ms);
            for (int i = 0; i < n; ++i) {
                const botsky::Craft& c = sl.at(i);
                botkit::Aircraft a{};
                a.number = c.number;
                a.kind = c.kind;
                a.enemy = botsky::is_enemy(c, !is_ffa, side, bot_ent);
                a.answer = g_brain.sky_mood_for(side, c.number);
                a.kills = g_brain.sky_kills_for(side, c.number);
                a.age_ms = now_ms - c.appeared_ms;
                if (a.age_ms < 0) a.age_ms = 0;
                const int dur = kit_duration_ms(c.kind);
                a.left_ms = dur - a.age_ms;
                if (a.left_ms < 0) a.left_ms = 0;
                list[static_cast<std::size_t>(i)] = a;
            }
            botsky::Places tmp = g_brain.sky_places();
            ans = g_kit.ask(fa, list, n, tmp);
            if (std::memcmp(&tmp, &g_brain.sky_places(), sizeof(tmp)) != 0) {
                if (ans.aircraft > 0 &&
                    (ans.why == botkit::FullWhy::SkyJob || ans.why == botkit::FullWhy::StillNeeded)) {
                    if (fa.sky.held != botkit::kSkyClass) g_brain.sky_place_drop(bot_ent);
                    for (int i = 0; i < n; ++i) {
                        const botkit::Aircraft& c = list[static_cast<std::size_t>(i)];
                        if (c.number != ans.aircraft) continue;
                        botsky::PlaceAsk p{};
                        p.bot = fa.sky.bot;
                        p.side = fa.sky.side;
                        p.aircraft = c.number;
                        p.kind = c.kind;
                        p.mood = c.answer.mood;
                        p.gunner = botsky::bullets_hurt(c.kind);
                        p.team_size = fa.sky.team_size;
                        p.respawning = true;
                        p.now_ms = fa.sky.now_ms;
                        g_brain.sky_place_take(p);
                        break;
                    }
                } else {
                    g_brain.sky_place_drop(bot_ent);
                }
            }
        }
        const int subj_ent = kit_find_ent_for_tok(ans.cause.killer_token);
        Scr_MakeArray();
        Scr_AddInt(ans.cls);                                   Scr_AddArray();
        Scr_AddInt(static_cast<int>(ans.why));                 Scr_AddArray();
        Scr_AddInt(ans.aircraft);                              Scr_AddArray();
        Scr_AddInt(static_cast<int>(ans.cause.kind));          Scr_AddArray();
        Scr_AddInt(subj_ent);                                  Scr_AddArray();
        Scr_AddInt(static_cast<int>(ans.cause.group));         Scr_AddArray();
        Scr_AddInt(ans.shadow_rule5.cls);                      Scr_AddArray();
        Scr_AddInt(ans.shadow_rule5.blocked_by);               Scr_AddArray();
        return true;
    }

    if (op == BotOp::kKitSpawnedV1) {
        // (op, bot_ent, tok, side_id, is_ffa_01, actual_cls)
        // -> [confirmed_change, confirmed_sky, confirmed_reason, chat_kind, subject_ent, grudge_applied]
        const int bot_ent = eyesg::opt_int(1, -1);
        const int tok_i = eyesg::opt_int(2, 0);
        botkit::SpawnOut out{};
        int subj_ent = -1;
        int grudge_applied = 0;
        if (bot_ent >= 0 && bot_ent < static_cast<int>(botbrain::kMaxBots) && tok_i > 0) {
            const std::uint64_t tok = static_cast<std::uint64_t>(tok_i);
            g_kit_tok[static_cast<std::size_t>(bot_ent)] = tok;
            const int side = eyesg::opt_int(3, 0);
            const bool is_ffa = eyesg::opt_int(4, 0) != 0;
            const int cls = eyesg::opt_int(5, botkit::kMainClass);
            const int now_ms = level_time();
            botsky::Places tmp = g_brain.sky_places();
            out = g_kit.spawned(bot_ent, tok, is_ffa ? 0 : side, is_ffa, cls, now_ms,
                                chatglue::draw(100), tmp);
            if (std::memcmp(&tmp, &g_brain.sky_places(), sizeof(tmp)) != 0) {
                if (cls == botkit::kSkyClass) g_brain.sky_place_spawned(bot_ent, now_ms);
                else g_brain.sky_place_drop(bot_ent);
            }
            subj_ent = kit_find_ent_for_tok(out.chat_subject_token);
            if (out.grudge_floor > 0.0f && out.grudge_target_token != 0u) {
                const int target_ent = kit_find_ent_for_tok(out.grudge_target_token);
                if (target_ent >= 0 && target_ent != bot_ent) {
                    g_brain.on_kit_grudge(bot_ent, target_ent, out.grudge_floor);
                    grudge_applied = 1;
                }
            }
        }
        Scr_MakeArray();
        Scr_AddInt(out.confirmed_change ? 1 : 0);              Scr_AddArray();
        Scr_AddInt(out.confirmed_sky ? 1 : 0);                 Scr_AddArray();
        Scr_AddInt(out.confirmed_reason ? 1 : 0);              Scr_AddArray();
        Scr_AddInt(static_cast<int>(out.chat));                Scr_AddArray();
        Scr_AddInt(subj_ent);                                  Scr_AddArray();
        Scr_AddInt(grudge_applied);                            Scr_AddArray();
        return true;
    }

    if (op == BotOp::kBrainCoverLineV1) {
        // (op, a_vec3, b_vec3 [, kind]) -> 1 Open, 0 Blocked, -1 Unknown (Solid, Fault or bad arguments). The real test
        // behind live_cover_line, without its counters (for world object visibility checks). kind 1 is a looking line, and
        // anything else a hiding line. Read-only.
        Vec3 va{}, vb{};
        if (!arg_vec("brain_cover_line_v1", 1, &va) || !arg_vec("brain_cover_line_v1", 2, &vb)) {
            Scr_AddInt(-1);
            return true;
        }
        refresh_brain_config(level_time());  // for the list's settings, also while the brain is off
        const auto kind = (eyesg::opt_int(3, 0) == 1) ? botbrain::LineKind::kLook : botbrain::LineKind::kHide;
        const int raw_ign = eyesg::opt_int(4, sightg::kNoEntity);
        const int pass_ent = (raw_ign >= 0 && raw_ign < sightg::kNoEntity) ? raw_ign : sightg::kNoEntity;
        const LineHit h = spot_line_hit(botbrain::Vec3f{static_cast<float>(va.x), static_cast<float>(va.y), static_cast<float>(va.z)},
                                        botbrain::Vec3f{static_cast<float>(vb.x), static_cast<float>(vb.y), static_cast<float>(vb.z)},
                                        list_counts_for(kind), pass_ent);
        Scr_AddInt(h == LineHit::Open ? 1 : (h == LineHit::Blocked ? 0 : -1));
        return true;
    }

    if (op == BotOp::kBrainSpottingLineV1) {
        // (op, a_vec3, b_vec3) -> 1 seen, 0 blocked, -1 not known (a faulted trace or bad arguments). Lab only, for the
        // object check: spotting's own eval_ray() for this line, with the hedge and blind list as spotting uses it, but
        // without smoke. It shares no code with spot_line_hit() except the list and the engine part. It only adds
        // to the eyes' printed counts.
        Vec3 va{}, vb{};
        if (!arg_vec("brain_spotting_line_v1", 1, &va) || !arg_vec("brain_spotting_line_v1", 2, &vb)) {
            Scr_AddInt(-1);
            return true;
        }
        refresh_brain_config(level_time());
        botnav::eyes::TraceCallbacks cb{};
        cb.engine_ray = eyesg::cb_engine_ray;
        const long faults_before = sightg::s_seh_faults;
        const auto seen = eyesg::g_eyes.eval_ray(
            botnav::eyes::Vec3f{static_cast<float>(va.x), static_cast<float>(va.y), static_cast<float>(va.z)},
            botnav::eyes::Vec3f{static_cast<float>(vb.x), static_cast<float>(vb.y), static_cast<float>(vb.z)},
            sightg::kNoEntity, -1, level_time(), g_spot_list_on, false, true, cb);
        if (sightg::s_seh_faults != faults_before) Scr_AddInt(-1);
        else Scr_AddInt(seen == botnav::eyes::RayQuality::Blocked ? 0 : 1);
        return true;
    }

    if (op == BotOp::kBrainListLineV1) {
        // (op, a_vec3, b_vec3) -> 0 blocked, 1 slowed, 2 clear, -1 bad arguments. Lab only: what the hedge and blind list
        // alone says about this line, whatever bots_veg_gate says, also behind a wall. a is the one who looks. A map
        // without a loaded list is always clear, so the report needs the log's row for the list. Read-only, and it
        // counts nothing.
        Vec3 va{}, vb{};
        if (!arg_vec("brain_list_line_v1", 1, &va) || !arg_vec("brain_list_line_v1", 2, &vb)) {
            Scr_AddInt(-1);
            return true;
        }
        const auto list_only = eyesg::g_eyes.obb_quality(
            botnav::eyes::Vec3f{static_cast<float>(va.x), static_cast<float>(va.y), static_cast<float>(va.z)},
            botnav::eyes::Vec3f{static_cast<float>(vb.x), static_cast<float>(vb.y), static_cast<float>(vb.z)});
        Scr_AddInt(list_only == botnav::eyes::RayQuality::Blocked ? 0
                   : (list_only == botnav::eyes::RayQuality::Degraded ? 1 : 2));
        return true;
    }

    if (op == BotOp::kBrainTimingV1) {
        // (op, kind, n) Diagnostic benchmark only. "lines" (n 1 to 48) or "routes" (n 1 to 3):
        // its time in microseconds. "exit" or "recheck": 1 if a burst of 18 requests (11 or 2 lines each)
        // starts, 0 if one still runs. -1: it can't run (bad arguments, fewer than two living players, no map).
        // Every result is also one brain_timing row.
        const std::string kind = (arg_given(1) && arg_type(1) == kTypeString) ? std::string(Scr_GetString(1)) : "";
        int result = -1;
        if (kind == "lines") {
            result = timing_lines(eyesg::opt_int(2, 0));
        } else if (kind == "routes") {
            result = timing_routes(eyesg::opt_int(2, 0));
        } else if (kind == "exit" || kind == "recheck") {
            TimingEnts ents{};
            const int now_ms = level_time();
            if (timing_players(ents) >= 2) {
                if (g_timing.burst.running()) {
                    result = 0;
                } else {
                    g_timing = Timing{};
                    g_timing.kind = (kind == "exit") ? "exit" : "recheck";
                    result = g_timing.burst.begin(botcost::Burst::kMaxRequests, (kind == "exit") ? 11 : 2, now_ms) ? 1 : 0;
                    timing_frame(now_ms);  // all of them ask now, so this frame counts
                }
            }
        }
        Scr_AddInt(result);
        return true;
    }

    if (op == BotOp::kBrainLabV1) {
        // (op, bot_ent) -> [set, now_ms, has_target, visible_enemies, health, valid, intent, goal_seq & 0x3fffffff,
        //                   goal_active, stance_pref, pace_pref, pressure x10, goal x, y, z, goal_radius]
        // All ints, from this bot's last brain step in this life. All 0 if there is none.
        const int bot_ent = eyesg::opt_int(1, -1);
        const LabIn lab = (bot_ent >= 0 && bot_ent < static_cast<int>(botbrain::kMaxBots)) ? g_lab[bot_ent] : LabIn{};
        const botbrain::BrainDecisionOut& d = lab.out;
        const int v[16] = {
            lab.set ? 1 : 0, lab.now_ms, lab.has_target ? 1 : 0, lab.visible, lab.health,
            (lab.set && d.valid) ? 1 : 0, lab.set ? static_cast<int>(d.intent) : 0,
            static_cast<int>(d.goal_seq & 0x3fffffffu), static_cast<int>(d.goal_active), d.stance_pref,
            lab.set ? d.pace_pref : 0, lab_int(lab.pressure * 10.0f), lab_int(d.goal_pos.x),
            lab_int(d.goal_pos.y), lab_int(d.goal_pos.z), lab.set ? lab_int(d.goal_radius) : 0};
        Scr_MakeArray();
        for (const int x : v) {
            Scr_AddInt(x);
            Scr_AddArray();
        }
        return true;
    }

    if (op == BotOp::kBrainModeCtxV1) {
        // (op, bot_ent, gun_tier, gun_weapon_class, oic_lives, oic_ammo, flags_mask)
        // flags_mask bits: 1=is_infected, 2=infect_started, 4=infect_final_uav, 8=enemy_ti_spotted,
        //                  16=enemy_ti_safe_ambush, 32=target_has_riot_shield, 64=visible_enemy_turret,
        //                  128=target_is_enemy_jugg, 256=has_live_planted_mine
        const int bot_ent = eyesg::opt_int(1, -1);
        if (bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) {
            Scr_AddInt(0);
            return true;
        }
        const int tier = eyesg::opt_int(2, 1);
        const int wcls = eyesg::opt_int(3, static_cast<int>(botmode::WEAP_AR));
        const int oic_lives = eyesg::opt_int(4, 3);
        const int oic_ammo = eyesg::opt_int(5, 1);
        const std::uint32_t flags = static_cast<std::uint32_t>(eyesg::opt_int(6, 0));

        auto& mctx = g_mode_ctx[static_cast<std::size_t>(bot_ent)];
        mctx.gun_tier = static_cast<std::uint8_t>(tier < 1 ? 1 : (tier > 18 ? 18 : tier));
        mctx.gun_weapon_class = static_cast<botmode::GunWeaponClass>(
            wcls < 0 ? 0 : (wcls > static_cast<int>(botmode::WEAP_LAUNCHER_JAVELIN)
                                ? static_cast<int>(botmode::WEAP_LAUNCHER_JAVELIN) : wcls));
        mctx.oic_lives_left = (oic_lives < 0) ? 0 : (oic_lives > 3 ? 3 : oic_lives);
        mctx.oic_ammo = (oic_ammo < 0) ? 0 : oic_ammo;
        mctx.is_infected = (flags & 1u) != 0u;
        mctx.infect_started = (flags & 2u) != 0u;
        mctx.infect_final_uav = (flags & 4u) != 0u;
        mctx.has_live_planted_mine = (flags & 256u) != 0u;

        auto& uctx = g_util_ctx[static_cast<std::size_t>(bot_ent)];
        const auto& bsn = eyesg::g_eyes.snap(bot_ent);
        const botbrain::Vec3f borig{bsn.origin.x, bsn.origin.y, bsn.origin.z};
        uctx.dist_to_target_u = live_visible_target_dist_u(bot_ent, level_time(), borig);
        uctx.enemy_ti_spotted = (flags & 8u) != 0u;
        uctx.enemy_ti_safe_ambush = (flags & 16u) != 0u;
        uctx.target_has_riot_shield = (flags & 32u) != 0u;
        uctx.visible_enemy_turret = (flags & 64u) != 0u;
        uctx.target_is_enemy_jugg = (flags & 128u) != 0u;

        g_brain.set_bot_mode_context(bot_ent, mctx);
        g_brain.set_bot_util_context(bot_ent, uctx);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBrainHumanCtxV1) {
        // (op, team_int, killstreak, ox, oy, oz, flags_mask, dz_free_crates)
        // team_int: canonical IW5 gclient_s::team (1=axis, 2=allies; zero remapping).
        // flags_mask bits: 1=present, 2=alive, 4=sprinting_to_pickup, 8=carrying_objective,
        //                  16=in_or_near_drop_zone, 32=stealth_loadout
        const int team_int = eyesg::opt_int(1, 0);
        if (team_int != botbrain::kTeamAxis && team_int != botbrain::kTeamAllies) {
            Scr_AddInt(0);
            return true;
        }
        const int ks = eyesg::opt_int(2, 0);
        const float ox = eyesg::opt_flt(3, 0.0f);
        const float oy = eyesg::opt_flt(4, 0.0f);
        const float oz = eyesg::opt_flt(5, 0.0f);
        const std::uint32_t flags = static_cast<std::uint32_t>(eyesg::opt_int(6, 0));
        const int dz_crates = eyesg::opt_int(7, 0);

        botnav::hal::HumanSnapInput hsi{};
        hsi.update_human_ctx         = true;
        hsi.present                  = (flags & 1u) != 0u;
        hsi.alive                    = (flags & 2u) != 0u;
        hsi.same_team                = true;
        hsi.killstreak               = ks;
        hsi.origin_x                 = ox;
        hsi.origin_y                 = oy;
        hsi.origin_z                 = oz;
        hsi.sprinting_to_pickup      = (flags & 4u) != 0u;
        hsi.carrying_objective       = (flags & 8u) != 0u;
        hsi.in_or_near_drop_zone     = (flags & 16u) != 0u;
        hsi.stealth_loadout_override = (flags & 32u) != 0u;
        hsi.drop_zone_free_crates    = dz_crates;
        botmode::HumanContext hc{};
        botnav::hal::build_human_context_and_buddy_meta(hsi, &hc, nullptr);

        g_brain.set_human_context(team_int, hc);
        const int hctx = botbrain::detail::team_to_ctx(team_int);
        if (hctx >= 0 && hctx <= 1) {
            g_uav_human_ctx[static_cast<std::size_t>(hctx)] = hc;
        }
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kBrainRideUavV1) {
        // (op, bot_ent, drone_ent, drone_pos, cam_origin, cam_angles, flags, pick_pos, pick_ent,
        //  marked_mask, damagetaken, max_height, max_dist, map_center, sp_max_deg, sp_notice_ms)
        const int now_ms = level_time();
        botrideuav::RideUavIn in{};
        in.bot_ent = eyesg::opt_int(1, -1);
        in.drone_ent = eyesg::opt_int(2, -1);
        Vec3 v_pos{}, v_cam{}, v_ang{}, v_pick{}, v_mc{};
        if (arg_given(3) && arg_type(3) == kTypeVector && arg_vec("brain_ride_uav_v1", 3, &v_pos)) {
            in.drone_pos = botrideuav::Vec3{v_pos.x, v_pos.y, v_pos.z};
        }
        if (arg_given(4) && arg_type(4) == kTypeVector && arg_vec("brain_ride_uav_v1", 4, &v_cam)) {
            in.cam_origin = botrideuav::Vec3{v_cam.x, v_cam.y, v_cam.z};
        } else {
            in.cam_origin = in.drone_pos;
        }
        if (arg_given(5) && arg_type(5) == kTypeVector && arg_vec("brain_ride_uav_v1", 5, &v_ang)) {
            in.cam_angles = botrideuav::Vec3{v_ang.x, v_ang.y, v_ang.z};
        }
        in.flags = static_cast<std::uint32_t>(eyesg::opt_int(6, 0));
        if (arg_given(7) && arg_type(7) == kTypeVector && arg_vec("brain_ride_uav_v1", 7, &v_pick)) {
            in.pick_pos = botrideuav::Vec3{v_pick.x, v_pick.y, v_pick.z};
        }
        in.pick_ent = eyesg::opt_int(8, -1);
        in.marked_mask = static_cast<std::uint64_t>(static_cast<std::uint32_t>(eyesg::opt_int(9, 0)));
        in.damagetaken = eyesg::opt_int(10, 0);
        in.max_height = eyesg::opt_flt(11, 0.0f);
        in.max_dist = eyesg::opt_flt(12, 0.0f);
        if (arg_given(13) && arg_type(13) == kTypeVector && arg_vec("brain_ride_uav_v1", 13, &v_mc)) {
            in.map_center = botrideuav::Vec3{v_mc.x, v_mc.y, v_mc.z};
        } else {
            in.map_center = in.drone_pos;
        }
        in.sp_max_deg = eyesg::opt_flt(14, 22.0f);
        in.sp_notice_ms = eyesg::opt_int(15, 650);

        botrideuav::RideUavEnv env{};
        env.now_ms = now_ms;
        env.mode_id = g_brain.mode_id();
        env.teambased = (g_match.mode_flags & botbrain::kModeFlagTeambased) != 0u;
        env.flight_seed = static_cast<std::uint32_t>(g_match_seed ^ (g_match_seed >> 32));
        env.btz = btzg::g_btz.loaded() ? &btzg::g_btz : nullptr;
        env.belief = beliefg::g_belief.loaded() ? &beliefg::g_belief : nullptr;

        env.trace_fn = [](const botrideuav::Vec3& a, const botrideuav::Vec3& b,
                          int ignore_ent, int mask, void*) noexcept -> botrideuav::TraceHit {
            const int ign = (ignore_ent >= 0) ? ignore_ent : sightg::kNoEntity;
            const sightg::Bullet bt = sightg::bullet(Vec3{a.x, a.y, a.z}, Vec3{b.x, b.y, b.z}, ign, mask);
            return botrideuav::TraceHit{bt.fraction, bt.start_solid, bt.all_solid};
        };
        if (polyg::pg_loaded) {
            env.snap_fn = [](const botrideuav::Vec3& pt, float max_xy, void*) noexcept -> botrideuav::AerialSnap {
                return botrideuav::aerial_snap_cell_from_planner(polyg::pg_poly, pt, max_xy);
            };
            env.route_fn = [](const botrideuav::AerialSnap& from, const botrideuav::AerialSnap& to,
                              const std::uint32_t* avoid, std::uint32_t avoid_n,
                              botrideuav::PolyPlanOut* out, void*) -> bool {
                polyg::budget_tick();
                if (!polyg::pg_budget.allow()) {
                    polyg::pg_budget.defer();
                    if (out) {
                        *out = botrideuav::PolyPlanOut{};
                        out->budgeted_out = true;
                    }
                    return false;
                }
                const long long t0 = micros();
                const bool ok = botrideuav::poly_route_from_planner(polyg::pg_poly, from, to, avoid, avoid_n, out);
                const long long us = micros() - t0;
                polyg::pg_budget.spent(us);
                return ok;
            };
        }

        // Compact active objectives mirrored alongside BrainEngine.
        std::array<botbrain::ObjectiveDescriptor, botbrain::kMaxObjectives> active_objs{};
        std::uint32_t active_obj_n = 0u;
        for (const auto& ob : g_uav_objs) {
            if (ob.kind != botbrain::OBJ_NONE) {
                active_objs[active_obj_n++] = ob;
            }
        }
        env.objs = active_objs.data();
        env.obj_count = active_obj_n;

        // Bot team, parked body origin, living counts, and non-remote teammates.
        int my_team = 0;
        if (in.bot_ent >= 0 && in.bot_ent < static_cast<int>(botnav::eyes::kMaxEnts)) {
            const auto& self_sn = eyesg::g_eyes.snap(in.bot_ent);
            if (self_sn.active) {
                my_team = self_sn.team;
                if (self_sn.alive) {
                    env.body_pos = botrideuav::Vec3{self_sn.origin.x, self_sn.origin.y, self_sn.origin.z};
                    env.body_pos_valid = true;
                }
            }
        }
        env.bot_team = my_team;
        if (beliefg::g_belief.loaded() && in.bot_ent >= 0 && in.bot_ent < static_cast<int>(botnav::eyes::kMaxEnts)) {
            env.belief_ctx = beliefg::g_belief.context_for_ent(in.bot_ent);
        }

        // Skill-tier teammate callout filter measured from drone_pos.
        bool sheet_on = false;
        const botskill::BotSkillProfile prof = trace_brain_skill_profile(in.bot_ent, &sheet_on);
        const botnav::belief::TeammateCalloutFilter callout_filter =
            botnav::belief::make_teammate_callout_filter(
                prof, sheet_on, in.bot_ent,
                botnav::belief::Vec3f{in.drone_pos.x, in.drone_pos.y, in.drone_pos.z},
                now_ms);
        env.callout_filter = &callout_filter;

        // Honest 5 s enemy carrier ping (with 1500 ms stale expiry).
        const int hctx = botbrain::detail::team_to_ctx(my_team);
        if (hctx >= 0 && hctx <= 1) {
            auto& cache = g_carrier_ping[static_cast<std::size_t>(hctx)];
            if (cache.ping.has_ping) {
                if (now_ms < cache.last_obj_ms || (now_ms - cache.last_obj_ms) > 1500) {
                    cache = CarrierPingCache{};
                    g_brain.set_public_carrier_ping(my_team, cache.ping);
                } else {
                    env.carrier_ping = &cache.ping;
                    env.carrier_ping_obj_age_ms = now_ms - cache.last_obj_ms;
                }
            }
            env.human_ctx = &g_uav_human_ctx[static_cast<std::size_t>(hctx)];
        }

        // Heard briefcase audio cue (S&D/DD/Sab defuse alert).
        botbody::Vec3f bc_pos{};
        int bc_kind = 0;
        std::int32_t bc_ms = -100000;
        if (trace_body_briefcase_cue(in.bot_ent, now_ms, &bc_pos, &bc_kind, &bc_ms)) {
            env.briefcase_alert.active = true;
            env.briefcase_alert.pos = botrideuav::Vec3{bc_pos.x, bc_pos.y, bc_pos.z};
            env.briefcase_alert.kind = bc_kind;
            env.briefcase_alert.age_ms = now_ms - bc_ms;
        }

        // Living counts + non-remote teammates for escort/push scouting.
        std::array<botrideuav::TeammateInfo, botrideuav::kMaxTeammates> mates{};
        std::uint32_t mate_n = 0u;
        int living_mates = 0;
        int living_foes = 0;
        for (int e = 0; e < static_cast<int>(botnav::eyes::kMaxEnts); ++e) {
            const auto& sn = eyesg::g_eyes.snap(e);
            if (!sn.active || !sn.alive || sn.session_state != 0) continue;
            const bool same_team = env.teambased && my_team != 0 && sn.team == my_team;
            if (same_team) {
                ++living_mates;
                if (e != in.bot_ent && !eyesg::g_remote_or_linked[static_cast<std::size_t>(e)] &&
                    mate_n < botrideuav::kMaxTeammates) {
                    botrideuav::TeammateInfo ti{};
                    ti.ent = e;
                    ti.pos = botrideuav::Vec3{sn.origin.x, sn.origin.y, sn.origin.z};
                    ti.fwd = botrideuav::forward_from_angles(0.0f, sn.viewangles.y);
                    ti.is_human = (e < static_cast<int>(botbrain::kMaxBots)) &&
                                  (g_last_human_meta[e] || !g_profile_set[e]);
                    const std::int32_t lfire = (e < static_cast<int>(botbody::kBotBodyMaxSlots))
                        ? bodyg::g_last_unsilenced_fire_ms[static_cast<std::size_t>(e)]
                        : -100000;
                    const std::int32_t ldmg = eyesg::g_last_dmg_ms[static_cast<std::size_t>(e)];
                    ti.is_fighting = (now_ms >= lfire && (now_ms - lfire) <= 2500) ||
                                     (now_ms >= ldmg && (now_ms - ldmg) <= 2500);
                    for (std::uint32_t oi = 0u; oi < active_obj_n; ++oi) {
                        const auto& ob = active_objs[oi];
                        if (ob.kind == botbrain::OBJ_ESCORT_CARRIER && ob.carrier_ent == e) {
                            ti.is_carrier = true;
                            break;
                        }
                    }
                    mates[mate_n++] = ti;
                }
            } else if (e != in.bot_ent && (!env.teambased || (sn.team != 0 && sn.team != my_team && sn.team != 3))) {
                ++living_foes;
            }
        }
        env.teammates = mates.data();
        env.teammate_count = mate_n;
        env.living_teammates = (living_mates > 0) ? living_mates : 1;
        env.living_enemies = (living_foes > 0) ? living_foes : 1;

        const botrideuav::RideUavOut res = g_ride_uav.step(in, env);
        Scr_MakeArray();
        Scr_AddInt(res.fwd_cmd);
        Scr_AddArray();
        Scr_AddInt(res.right_cmd);
        Scr_AddArray();
        Scr_AddInt(res.cmd_z);
        Scr_AddArray();
        Scr_AddFloat(res.nxt_pitch);
        Scr_AddArray();
        Scr_AddFloat(res.nxt_yaw);
        Scr_AddArray();
        Scr_AddInt(res.act_flags);
        Scr_AddArray();
        return true;
    }

    if (op == BotOp::kBrainLivingSyncV1) {
        // Living Bots D2.3 change-only sync via existing botnav_op_v2 (zero new builtins, zero VM churn):
        // Returns 0 when OFF or unchanged; returns [mood_str, nem_ent, mood_target_ent] ONLY when changed!
        const int bot_ent = eyesg::opt_int(1, -1);
        if (!g_native_brain_on || !g_brain.living_rework_on() ||
            bot_ent < 0 || bot_ent >= static_cast<int>(botbrain::kMaxBots)) {
            Scr_AddInt(0);
            return true;
        }
        const auto d = g_brain.bot_drives(bot_ent, level_time());
        const std::uint8_t m = static_cast<std::uint8_t>(d.mood);
        if (g_synced_mood[bot_ent] == m && g_synced_nem[bot_ent] == d.nemesis_ent &&
            g_synced_mood_tgt[bot_ent] == d.mood_target_ent) {
            Scr_AddInt(0);
            return true;
        }
        g_synced_mood[bot_ent] = m;
        g_synced_nem[bot_ent] = d.nemesis_ent;
        g_synced_mood_tgt[bot_ent] = d.mood_target_ent;
        Scr_MakeArray();
        Scr_AddString(botbrain::mood_name(d.mood));
        Scr_AddArray();
        Scr_AddInt(d.nemesis_ent);
        Scr_AddArray();
        Scr_AddInt(d.mood_target_ent);
        Scr_AddArray();
        return true;
    }

    if (op == BotOp::kBrainStatusV1) {
        const auto& st = g_brain.stats();
        char buf[448];
        std::snprintf(buf, sizeof(buf),
                      "on %d chem %u sc %d/%d rnd %d ticks %llu decs %llu bad_arch %llu blust %llu/%llu holdrot %llu boyc %llu "
                      "breach %llu nem %llu/%llu hype %llu shock %llu acts %llu shelt %llu aa %llu "
                      "us %lld worst %lld",
                      g_native_brain_on ? 1 : 0,
                      static_cast<unsigned>(g_brain.chemistry()),
                      g_match.score_allies,
                      g_match.score_axis,
                      g_match.round_num,
                      static_cast<unsigned long long>(st.team_ticks),
                      static_cast<unsigned long long>(st.decisions),
                      static_cast<unsigned long long>(g_bad_arch_calls),
                      static_cast<unsigned long long>(st.bloodlust_triggers),
                      static_cast<unsigned long long>(st.bloodlust_pushes),
                      static_cast<unsigned long long>(st.holdout_rotations),
                      static_cast<unsigned long long>(st.meatgrinder_boycotts),
                      static_cast<unsigned long long>(st.breach_pairs),
                      static_cast<unsigned long long>(st.nemesis_hunts),
                      static_cast<unsigned long long>(st.nemesis_avoids),
                      static_cast<unsigned long long>(st.contagion_hypes),
                      static_cast<unsigned long long>(st.contagion_shocks),
                      static_cast<unsigned long long>(st.actions_emitted),
                      static_cast<unsigned long long>(st.shelter_picks),
                      static_cast<unsigned long long>(st.aa_picks),
                      g_us_total, g_us_worst);
        Scr_AddString(buf);
        return true;
    }

    return false;
}
