// bottickfix_core.inl -- Shared game-agnostic per-piece sub-step execution core.
//
// Included by bottickfix.cpp (IW5) and games/t4/bottickfix_t4.cpp (T4) inside their anonymous
// namespace after defining GameTraits-matched client/ps/slot symbols (kPsEventSeq, kPsEvents,
// g_faults, g_fm_slots, g_body_slots, who, PiecePsSnap).
//
// HARD CONTRACT (Spec 2 Catch #1):
//   - ZERO raw `bytes[0x...]` offset writes on usercmd_s!
//   - Every usercmd_s read/write goes strictly through `botnav::hal::GameTraits::UserCmd::*`.
//   - Zero heap allocations anywhere on the hot per-piece path.

std::uint32_t body_drain_fire_events(std::uint32_t client, std::uint32_t seq0) {
    __try {
#ifdef BOTNAV_GAME_T4
        constexpr std::uint32_t kEvSeqMask = 0xFFu;
#else
        constexpr std::uint32_t kEvSeqMask = 0xFFFFFFu;
#endif
        const auto c = static_cast<std::uintptr_t>(client);
        const std::uint32_t seq1 = *reinterpret_cast<const std::uint32_t*>(c + kPsEventSeq);
        const std::uint32_t delta = (seq1 - seq0) & kEvSeqMask;
        if (delta == 0u) return 0u;
        const std::uint32_t n = (delta > 4u) ? 4u : delta;
        const std::uint32_t start = (seq1 - n) & kEvSeqMask;
        std::uint32_t fired = 0u;
        for (std::uint32_t k = 0u; k < n; ++k) {
            const std::uint32_t slot = (start + k) & 3u;
            const std::int32_t ev = (*reinterpret_cast<const std::int32_t*>(c + kPsEvents + slot * 4u)) & 0xFF;
            if (botnav::hal::GameTraits::is_fire_weapon_event(ev)) ++fired;
        }
        return fired;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ++g_faults;
        return 0u;
    }
}

struct BodyPieceApplyResult {
    bool body_owns_view = false;
    bool remote_or_dead = false;
    bool can_hold_crouch = false;  // the read worked, and the bot is not dead, in a remote, mantling or on a ladder
    bool suppress_sprint = false;
    std::uint32_t buttons = 0u;
};

BodyPieceApplyResult body_apply_piece(const who& w, void* cmd, const PiecePsSnap& snap, std::uint32_t incoming_buttons,
                                      int dt_ms, int piece_idx, bool fm_tail_active, float piece_elapsed_s = -1.0f) {
    using Cmd = botnav::hal::GameTraits::UserCmd;
    using Btn = botnav::hal::GameTraits::Buttons;
    BodyPieceApplyResult res{};
    res.buttons = incoming_buttons;
    if (w.number < 0 || w.number >= static_cast<int>(botbody::kBotBodyMaxSlots)) return res;
    botbody::BotBodySlot& slot = g_body_slots[w.number];
    if (!slot.enabled || !snap.has_body) return res;

    botbody::AimPieceIn in = snap.body_in;
    const int eff_dt_ms = (dt_ms > 0) ? dt_ms : 3;
    in.dt_s = static_cast<float>(eff_dt_ms) * 0.001f;
    in.piece_idx = static_cast<std::uint32_t>(piece_idx >= 0 ? piece_idx : 0);
    in.piece_elapsed_s = piece_elapsed_s;
    in.fm_tail_active = fm_tail_active;
    in.incoming_buttons = incoming_buttons;

    const bool slot_reset = (slot.applied_slot_gen != slot.slot_gen);
    if (!in.remote_or_dead && slot_reset) {
        botbody::reset_offhand_exec(slot.offhand_exec);
    }
    // Capture current view BEFORE step_body_piece so an active Tier-2 offhand slew
    // advances smoothly each piece without gun aim pulling live_view backward.
    const bool pre_oh_valid = (slot.aim_state.last_cmd_valid != 0u) && !slot_reset;
    const float pre_oh_p = pre_oh_valid ? slot.aim_state.live_view.pitch : in.live_pitch;
    const float pre_oh_y = pre_oh_valid ? slot.aim_state.live_view.yaw : in.live_yaw;

    res.remote_or_dead = in.remote_or_dead;
    res.can_hold_crouch = !in.remote_or_dead && !in.mantle_or_ladder;
    const botbody::AimPieceOut out = botbody::step_body_piece(slot, in);

    auto* bytes = static_cast<unsigned char*>(cmd);
    if (out.write_angles) {
        Cmd::write_angles(bytes, out.cmd_p, out.cmd_y);
        res.body_owns_view = true;
    }
    if (out.write_buttons) {
        Cmd::write_buttons(bytes, out.out_buttons);
        res.buttons = out.out_buttons;
    }
    if (out.write_melee_ent) {
#ifdef BOTNAV_GAME_T4
        if (out.out_melee_dist == 0u || out.out_melee_ent >= botbody::kEntityNumNone) {
            Cmd::clear_melee_charge(bytes);
        } else {
            Cmd::write_melee_charge(bytes, out.out_melee_ent, out.out_melee_dist, in.live_yaw);
        }
#else
        Cmd::write_melee_charge(bytes, out.out_melee_ent, out.out_melee_dist, in.live_yaw);
#endif
    }
#ifdef BOTNAV_GAME_T4
    else {
        Cmd::clear_melee_charge(bytes);
    }
#endif

    // Native Offhands (BotBodyApiV5): 3 ms edge/cook/release/State-21 executor.
    // Strictly gated on active!=0 || suppress_state21!=0 so idle GSC mines/C4/gear/bombs
    // pass +frag, +smoke, and +activate straight through untouched! Direct in-place refs (0 memcpy).
    if (snap.has_offhand && !in.remote_or_dead &&
        (slot.offhand_cmd.active != 0u || slot.offhand_exec.suppress_state21 != 0u)) {
        const auto& oh_cmd = *reinterpret_cast<const botoffhand::OffhandCmd*>(&slot.offhand_cmd);
        auto& oh_exec = *reinterpret_cast<botoffhand::OffhandExecState*>(&slot.offhand_exec);

        std::uint32_t oh_buttons = res.buttons;
        bool oh_view_lock = false;
        float oh_pitch = oh_cmd.aim_pitch;
        float oh_yaw = oh_cmd.aim_yaw;
        botoffhand::step_offhand_3ms(oh_cmd, oh_exec, snap.offhand_ps, res.buttons,
                                     oh_buttons, oh_view_lock, oh_pitch, oh_yaw,
                                     true, pre_oh_p, pre_oh_y);

        // Tier-2 view lock (VIEW_HANDS_HARD_OVERRIDE): yields only to Tier 0 (remote_or_dead)
        // and Tier 1 (mantle/ladder/fm_tail); releases immediately at weaponState==19 && weaponDelay==0!
        if (oh_view_lock && !in.mantle_or_ladder && !in.fm_tail_active) {
            float hp = 0.0f;
            float hy = 0.0f;
            botoffhand::slew_offhand_view_3ms(pre_oh_p, pre_oh_y, oh_pitch, oh_yaw,
                                              slot.aim_plan.spring_params.wmax, in.dt_s, hp, hy);
            const std::int32_t cp = fastmove::angle_to_cmd(hp, in.delta_pitch);
            const std::int32_t cy = fastmove::angle_to_cmd(hy, in.delta_yaw);
            Cmd::write_angles(bytes, cp, cy);
            slot.aim_state.live_view.pitch = hp;
            slot.aim_state.live_view.yaw = hy;
            slot.aim_state.live_view.wp = 0.0f;
            slot.aim_state.live_view.wy = 0.0f;
            slot.aim_state.phase = botbody::AIM_PHASE_PURSUIT;
            slot.aim_state.initialized = 1u;
            slot.aim_state.last_cmd_p = cp;
            slot.aim_state.last_cmd_y = cy;
            slot.aim_state.last_cmd_valid = 1u;
            res.body_owns_view = true;
            // Suppress gun fire/ADS and sprint during active offhand pin-pull/cook/windup.
            oh_buttons &= ~(botbody::kCombatBtnAttack | botbody::kCombatBtnAds |
                            botbody::kCombatBtnDualLeft | Btn::kSprint);
            res.suppress_sprint = true;
        } else if (oh_exec.view_released != 0u && !in.mantle_or_ladder && !in.fm_tail_active &&
                   out.write_angles &&
                   (snap.offhand_ps.weapon_state == botoffhand::kWeapStateOffhandFire ||
                    snap.offhand_ps.weapon_state == botoffhand::kWeapStateOffhandEnd)) {
            // WS2.4: Smooth 0.25-0.35 s post-release camera recovery while empty-hands raising (ws 19/21),
            // unless actively taking close combat damage (kOffhandRecoveryDmgFlag).
            const bool taking_dmg = (slot.aim_plan.plan_flags & botoffhand::kOffhandRecoveryDmgFlag) != 0u;
            float rp = 0.0f;
            float ry = 0.0f;
            botoffhand::slew_offhand_recovery_3ms(pre_oh_p, pre_oh_y,
                                                  slot.aim_state.live_view.pitch,
                                                  slot.aim_state.live_view.yaw,
                                                  in.dt_s, taking_dmg, rp, ry);
            const std::int32_t cp = fastmove::angle_to_cmd(rp, in.delta_pitch);
            const std::int32_t cy = fastmove::angle_to_cmd(ry, in.delta_yaw);
            Cmd::write_angles(bytes, cp, cy);
            slot.aim_state.live_view.pitch = rp;
            slot.aim_state.live_view.yaw = ry;
            slot.aim_state.live_view.wp = 0.0f;
            slot.aim_state.live_view.wy = 0.0f;
            slot.aim_state.last_cmd_p = cp;
            slot.aim_state.last_cmd_y = cy;
            slot.aim_state.last_cmd_valid = 1u;
            res.body_owns_view = true;
        }
        Cmd::write_buttons(bytes, oh_buttons);
        res.buttons = oh_buttons;
    }
    return res;
}

// Crouch or bit-31 prone held at a standstill (bot_hold_crouch.hpp: arrival crouch + dropshot prone).
// Only called while the bot's FastMove slot is off: a slot that is on owns the stance.
void body_hold_crouch(const who& w, void* cmd, const BodyPieceApplyResult& br) {
    using Cmd = botnav::hal::GameTraits::UserCmd;
    const std::uint32_t until = g_body_slots[w.number].hold_crouch_until_ms;
    if (until == 0u) return;
    Cmd::write_buttons(static_cast<unsigned char*>(cmd),
                       holdcrouch::apply(br.buttons, until, w.level, br.can_hold_crouch));
}

void fast_move_apply_piece(const who& w, void* cmd, const PiecePsSnap& snap, std::uint32_t incoming_buttons, int dt_ms,
                           int piece_idx, int piece_time_ms, bool body_owns_view = false) {
    using Cmd = botnav::hal::GameTraits::UserCmd;
    if (w.number < 0 || w.number >= static_cast<int>(fastmove::kFastMoveMaxSlots)) return;
    fastmove::FastMoveSlot& slot = g_fm_slots[w.number];
    const std::uint32_t true_phase = static_cast<std::uint32_t>((piece_idx >= 0 ? piece_idx : 0) % 17);
    slot.piece_phase = true_phase;
    if (slot.mode == fastmove::FM_OFF) {
        slot.spring_initialized = 0u;
        slot.handed_off_tail = 0u;
        slot.handoff_delay_pieces = 0u;
        slot.handoff_wait_origin = 0u;
        slot.approach_samples = 0u;
        return;
    }
    if (!snap.has_fm) return;

    auto* bytes = static_cast<unsigned char*>(cmd);
    std::int32_t raw_angles[3] = {0, 0, 0};
    Cmd::read_angles(bytes, raw_angles);
    const std::int32_t raw_p = raw_angles[0];
    const std::int32_t raw_y = raw_angles[1];

    fastmove::BodyState st = snap.fm_st;
    const float delta_p = snap.fm_delta_p;
    const float delta_y = snap.fm_delta_y;
    float move_scale = snap.fm_move_scale;
    const float cur_pitch = fastmove::angle_clamp_180(static_cast<float>(raw_p & 0xFFFF) * (360.0f / 65536.0f) + delta_p);
    const float cur_yaw = fastmove::angle_clamp_180(static_cast<float>(raw_y & 0xFFFF) * (360.0f / 65536.0f) + delta_y);
    st.view_pitch = cur_pitch;
    st.view_yaw = cur_yaw;
    if (move_scale <= 0.05f || move_scale > 3.0f) {
        move_scale = (slot.move_scale > 0.05f) ? slot.move_scale : 1.0f;
    }

    if (slot.generation != slot.applied_generation) {
        slot.approach.integ = 0.0f;
        slot.handed_off_tail = 0u;
        slot.tail_idx = 0u;
        slot.left_ground = 0u;
        slot.air_ticks = 0u;
        slot.handoff_delay_pieces = 0u;
        slot.handoff_wait_origin = 0u;
        slot.approach_samples = 0u;
        std::memset(&slot.receipt, 0, sizeof(slot.receipt));
        slot.applied_generation = slot.generation;
    }

    const bool combat_owns_view = (slot.combat_aim_active != 0u) || body_owns_view;
    if (!combat_owns_view) {
        if (slot.spring_seed_seq != slot.applied_seed_seq) {
            slot.live_spring = slot.seed_spring;
            slot.spring_initialized = 1u;
            slot.applied_seed_seq = slot.spring_seed_seq;
        } else if (!slot.spring_initialized) {
            slot.live_spring = fastmove::SpringState{cur_pitch, cur_yaw, 0.0f, 0.0f};
            slot.spring_initialized = 1u;
        }
    }

    const int eff_dt_ms = (dt_ms > 0) ? dt_ms : 3;
    const float dt_s = static_cast<float>(eff_dt_ms) * 0.001f;
    const std::uint32_t safe_tail_len =
        (slot.tail_len <= fastmove::kFastMoveMaxTail) ? slot.tail_len : fastmove::kFastMoveMaxTail;
    slot.approach.form_b = (slot.mode == fastmove::FM_APPROACH_B);
    slot.approach.move_scale = move_scale;
    if (slot.mode == fastmove::FM_APPROACH_B && !slot.handed_off_tail) {
        if (slot.receipt.state >= fastmove::HANDOFF_REFUSE_SPEED) {
            return;  // latched entry refusal: wait cleanly for 50 ms GSC poll without firing tail
        }
        const float spd = std::sqrt(st.vx * st.vx + st.vy * st.vy);
        if (slot.approach_samples == 0u || spd < slot.receipt.vmin_approach) {
            slot.receipt.vmin_approach = spd;
        }
        if (spd <= 1.0f) {
            slot.receipt.still_ms += static_cast<std::uint32_t>(eff_dt_ms);
        }
        ++slot.approach_samples;

        const float across = (st.x - slot.approach.target_x) * (-slot.approach.axis_y) +
                             (st.y - slot.approach.target_y) * slot.approach.axis_x;
        const float vel_yaw = spd > 1.0f ? (std::atan2(st.vy, st.vx) * fastmove::kRad2Deg) : slot.approach.axis_yaw;
        const float herr = (slot.approach.target_speed > 1.0f)
                               ? fastmove::angle_clamp_180(vel_yaw - slot.approach.axis_yaw)
                               : 0.0f;
        auto stamp_receipt = [&](fastmove::HandoffState hs, std::uint32_t dly, bool unk) {
            slot.receipt.state = static_cast<std::uint32_t>(hs);
            slot.receipt.phase = true_phase;
            slot.receipt.delay_pieces = dly;
            slot.receipt.was_unknown = unk ? 1u : 0u;
            slot.receipt.t_ms = piece_time_ms;
            slot.receipt.ex = st.x;
            slot.receipt.ey = st.y;
            slot.receipt.ez = st.z;
            slot.receipt.ev = spd;
            slot.receipt.eyaw = vel_yaw;
            slot.receipt.herr = herr;
            slot.receipt.across = across;
        };
        auto start_tail = [&]() {
            slot.handed_off_tail = 1u;
            slot.tail_idx = 0u;
            slot.left_ground = 0u;
            slot.air_ticks = 0u;
        };
        const bool speed_allows_wait =
            (slot.approach.target_speed <= 1.0f) ||
            (slot.wait_speed_pct > 0.0f &&
             std::fabs(spd - slot.approach.target_speed) <= slot.approach.target_speed * (slot.wait_speed_pct * 0.01f));

        if (slot.handoff_delay_pieces > 0u) {
            --slot.handoff_delay_pieces;
            if (slot.handoff_delay_pieces == 0u) {
                fastmove::HandoffState ws = fastmove::eval_entry_window(
                    spd, herr, across, slot.approach.target_speed,
                    slot.speed_lo, slot.speed_hi, slot.heading_lo, slot.heading_hi, slot.max_across);
                if (ws == fastmove::HANDOFF_OK && slot.handoff_wait_origin == 2u && !speed_allows_wait) {
                    ws = fastmove::HANDOFF_REFUSE_SPEED;
                }
                const std::uint32_t waited = slot.receipt.delay_pieces;
                const bool unk = (slot.receipt.was_unknown != 0u);
                stamp_receipt(ws, waited, unk);
                if (ws != fastmove::HANDOFF_OK) return;
                start_tail();
            }
        } else if (safe_tail_len > 0u && fastmove::should_handoff_entry(st, slot.approach)) {
            if (slot.enforce_entry_window == 0u) {
                stamp_receipt(fastmove::HANDOFF_OK, 0u, false);
                start_tail();
            } else {
                const fastmove::HandoffState ws = fastmove::eval_entry_window(
                    spd, herr, across, slot.approach.target_speed,
                    slot.speed_lo, slot.speed_hi, slot.heading_lo, slot.heading_hi, slot.max_across);
                if (ws != fastmove::HANDOFF_OK) {
                    stamp_receipt(ws, 0u, false);
                    return;
                }
                const fastmove::PhaseDecision pd = fastmove::eval_c2_phase(
                    slot.phase_back_mask, slot.phase_fwd_and_known, true_phase,
                    slot.allow_unknown_phase != 0u, speed_allows_wait);
                if (!pd.admit) {
                    stamp_receipt(fastmove::HANDOFF_REFUSE_PHASE, 0u, pd.was_unknown);
                    return;
                }
                if (pd.delay_pieces == 0u) {
                    stamp_receipt(fastmove::HANDOFF_OK, 0u, pd.was_unknown);
                    start_tail();
                } else {
                    slot.handoff_delay_pieces = pd.delay_pieces;
                    slot.handoff_wait_origin = pd.is_forward ? 1u : 2u;
                    slot.receipt.delay_pieces = pd.delay_pieces;
                    slot.receipt.was_unknown = pd.was_unknown ? 1u : 0u;
                }
            }
        }
    }

    const std::uint32_t eff_mode =
        (slot.mode == fastmove::FM_APPROACH_B && slot.handed_off_tail) ? fastmove::FM_TAIL : slot.mode;

    fastmove::SpringState combat_pin{cur_pitch, cur_yaw, 0.0f, 0.0f};
    fastmove::SpringState& active_spr = combat_owns_view ? combat_pin : slot.live_spring;
    const float before_yaw = active_spr.yaw;
    const float before_wy = active_spr.wy;
    float want_yaw = before_yaw;
    fastmove::PieceCmd out = {};

    if (eff_mode == fastmove::FM_APPROACH_A || eff_mode == fastmove::FM_APPROACH_B) {
        fastmove::ApproachTarget tgt = slot.approach;
        tgt.hold_buttons &= ~fastmove::kBtnSprint;  // sanitize so Rule 1 sprint guard stays airtight
        if (combat_owns_view) {
            tgt.want_pitch = cur_pitch;
            tgt.want_yaw = cur_yaw;
        }
        want_yaw = tgt.want_yaw;
        out = fastmove::step_ground_approach(st, tgt, active_spr, dt_s, slot.spring_params);
        slot.approach.integ = tgt.integ;
        if (eff_mode == fastmove::FM_APPROACH_A) ++slot.executor_moves;
        else ++slot.executor_link_moves;
    } else if (eff_mode == fastmove::FM_TAIL) {
        if (safe_tail_len == 0u) return;
        const std::uint32_t idx = (slot.tail_idx < safe_tail_len) ? slot.tail_idx : (safe_tail_len - 1u);
        const fastmove::TailCmd& rc = slot.tail_cmds[idx];
        const bool on_ground = (st.ground_entity != fastmove::kEntityNone);
        if (!on_ground) {
            ++slot.air_ticks;
            slot.left_ground = 1u;
        } else {
            slot.air_ticks = 0u;
        }
        fastmove::TailGroundTarget tg = slot.tail_ground;
        tg.enabled = tg.enabled && (slot.tail_idx < slot.tail_ground_limit) && !slot.left_ground;
        fastmove::AirTarget air = slot.air;
        air.air_ticks = static_cast<int>(slot.air_ticks);
        std::int8_t in_fwd = rc.fwd, in_right = rc.right;
        const bool on_special = (st.pm_flags & fastmove::kPmfMantleOrLadder) != 0u;
        if (combat_owns_view && on_ground && !on_special && !tg.enabled) {
            fastmove::rotate_recorded_ground_stick(rc.fwd, rc.right, rc.yaw, cur_yaw, move_scale,
                                                   (st.pm_flags & fastmove::kPmfSprinting) != 0u, in_fwd, in_right);
        }
        const float rec_p = combat_owns_view ? cur_pitch : rc.pitch;
        const float rec_y = combat_owns_view ? cur_yaw : rc.yaw;
        want_yaw = rec_y;
        const bool preserve_air = (slot.preserve_air_stick != 0u) || ((rc.flags & 1u) != 0u);
        out = fastmove::step_tail_piece(st, in_fwd, in_right, rc.buttons, rec_p, rec_y, move_scale,
                                        tg, air, active_spr, dt_s, slot.spring_params, preserve_air);
        if (slot.tail_idx < 0xFFFFFFFEu) ++slot.tail_idx;
        ++slot.executor_link_moves;
    } else {
        return;
    }

    const bool is_sprinting = (st.pm_flags & fastmove::kPmfSprinting) != 0u;
    if (is_sprinting &&
        ((out.keep_sprint && out.fwd <= 105) ||
         ((out.buttons & fastmove::kBtnSprint) && !(st.prev_buttons & fastmove::kBtnSprint)))) {
        ++slot.rule1_viol;
    }
    if (!combat_owns_view &&
        !fastmove::spring_continuity_ok(before_yaw, before_wy, want_yaw, slot.live_spring.wy, dt_s, slot.spring_params)) {
        ++slot.rule9_snap_viol;
    }

    // Write movement stick + movement-only button bits via typed GameTraits::UserCmd accessors.
    Cmd::write_move(bytes, out.fwd, out.right);
    Cmd::write_buttons(bytes, fastmove::merge_move_buttons(incoming_buttons, out.buttons));

    // View write: ONLY when combat_aim_active == 0 (when combat owns aim, leave cmd.angles untouched).
    if (!combat_owns_view) {
        Cmd::write_angles(bytes, fastmove::angle_to_cmd(out.pitch, delta_p), fastmove::angle_to_cmd(out.yaw, delta_y));
    }
}
