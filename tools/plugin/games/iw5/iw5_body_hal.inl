// iw5_body_hal.inl -- IW5 SEH engine readers for botnav_body_glue (split from botnav_body_glue.inl).
// Included inside namespace botplug::bodyg under #ifndef BOTNAV_GAME_T4.

bool seh_read_client_keys(std::uintptr_t cl, botbox::Row::Keys* out) {
    static_assert(std::is_trivially_destructible_v<botbox::Row::Keys>, "SEH helper requires POD keys");
    *out = botbox::Row::Keys{};
    if (!cl) return false;
    __try {
        const auto* cmd = reinterpret_cast<const unsigned char*>(cl + kClCmd);
        std::int8_t fwd = 0, right = 0;
        out->buttons = botnav::hal::GameTraits::UserCmd::read_buttons(cmd);
        botnav::hal::GameTraits::UserCmd::read_move(cmd, &fwd, &right);
        out->forward = static_cast<int>(fwd);
        out->right = static_cast<int>(right);
        out->known = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out = botbox::Row::Keys{};
        return false;
    }
}

bool seh_read_engine_snap(int entnum, EngineSnap* out) {
    *out = EngineSnap{};
    if (entnum < 0 || entnum >= static_cast<int>(botbody::kBotBodyMaxSlots)) return false;
    __try {
        const std::uintptr_t ent = kGEntitiesBase + static_cast<std::uintptr_t>(entnum) * kGEntityStride;
        if (*reinterpret_cast<const std::uint8_t*>(ent + kEntInuse) == 0u) return false;
        const std::uint32_t cl32 = *reinterpret_cast<const std::uint32_t*>(ent + kEntClient);
        if (!cl32) return false;
        const std::uintptr_t cl = static_cast<std::uintptr_t>(cl32);

        const int sess = *reinterpret_cast<const int*>(cl + kClSessionState);
        const int conn = *reinterpret_cast<const int*>(cl + kClConnected);
        const int pm_type = *reinterpret_cast<const int*>(cl + kPsPmType);
        const int health = *reinterpret_cast<const int*>(ent + kEntHealth);
        const std::uint32_t other_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsOtherFlags);
        const std::uint32_t eflags = *reinterpret_cast<const std::uint32_t*>(cl + kPsEFlags);

        out->valid = true;
        out->cl_ptr = cl;
        out->alive = (sess == 0 && conn == 2 && pm_type < 8 && health > 0);
        out->in_last_stand = (pm_type == 7);
        out->remote_or_linked = botnav::hal::GameTraits::is_dead_or_spectator_pm(pm_type) || ((other_flags & 0x4u) != 0u) || ((eflags & 0x3800u) != 0u);
        out->health = health;
        out->team = *reinterpret_cast<const int*>(cl + kClTeam);
        out->ground_entity = *reinterpret_cast<const std::int32_t*>(cl + kPsGroundEntity);
        out->jump_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsJumpTime);
        out->view_height_target = *reinterpret_cast<const std::int32_t*>(cl + kPsViewHeightTgt);
        out->stance_standing = (out->view_height_target != 0x16 &&
                                out->view_height_target != 0x28 &&
                                out->view_height_target != 0x0b);
        const std::uint32_t old_btns = *reinterpret_cast<const std::uint32_t*>(cl + kClOldCmdButtons);
        out->prev_jump_held = ((old_btns & 0x400u) != 0u);

        out->origin.x = *reinterpret_cast<const float*>(cl + kPsOrigin);
        out->origin.y = *reinterpret_cast<const float*>(cl + kPsOrigin + 4u);
        out->origin.z = *reinterpret_cast<const float*>(cl + kPsOrigin + 8u);
        out->velocity.x = *reinterpret_cast<const float*>(cl + kPsVelocity);
        out->velocity.y = *reinterpret_cast<const float*>(cl + kPsVelocity + 4u);
        out->velocity.z = *reinterpret_cast<const float*>(cl + kPsVelocity + 8u);
        out->viewangles.x = *reinterpret_cast<const float*>(cl + kPsViewAngles);
        out->viewangles.y = *reinterpret_cast<const float*>(cl + kPsViewAngles + 4u);
        out->viewangles.z = *reinterpret_cast<const float*>(cl + kPsViewAngles + 8u);

        const float vh = *reinterpret_cast<const float*>(cl + kPsViewHeight);
        out->eye = botbody::Vec3f{out->origin.x, out->origin.y, out->origin.z + (vh > 5.0f ? vh : 60.0f)};

        out->pm_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsPmFlags);
        out->pm_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kPsPmTime);
        out->ads_frac = *reinterpret_cast<const float*>(cl + kPsAdsFrac);
        out->aim_spread_scale = *reinterpret_cast<const float*>(cl + kPsAimSpreadScale);
        out->weapon_id = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeapon);
        out->weapon_flags = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeaponFlags);
        out->dual_flag = *reinterpret_cast<const int*>(cl + kPsDualFlag);
        out->weapon_time_r = *reinterpret_cast<const int*>(cl + kPsWeaponTimeR);
        out->weapon_state_r = *reinterpret_cast<const int*>(cl + kPsWeaponStateR);
        out->weapon_time_l = *reinterpret_cast<const int*>(cl + kPsWeaponTimeL);
        out->weapon_state_l = *reinterpret_cast<const int*>(cl + kPsWeaponStateL);

        // DB3 0x42e560 / 0x42e8b0 / 0x42e9d0 clip ammo scan (15 slots at ps+0x40c, 12 bytes/slot)
        // Prefer exact primary_key (wd+0x220 if nonzero, else weapon_id | 0x1000000 when is_alt, else weapon_id),
        // then exact weapon_id (hybrid optics share primary ammo), then wid_lo fallback.
        const std::uint32_t wid_lo = out->weapon_id & 0xFFu;
        int clip = -1;
        int stock = -1;
        if (wid_lo != 0u) {
            const bool is_alt = (out->weapon_flags & 0x8000u) != 0u;
            const bool akimbo_flag = (out->weapon_flags & 0x100u) != 0u;
            std::uint32_t eff_idx = wid_lo;
            if (is_alt) {
                const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + wid_lo * 4u);
                if (wcd_ptr) {
                    const char* nm = *reinterpret_cast<const char* const*>(wcd_ptr);
                    if (!nm || !(nm[0] == 'i' && nm[1] == 'w' && nm[2] == '5' && nm[3] == '_')) {
                        const std::uint32_t alt_w = *reinterpret_cast<const std::uint32_t*>(wcd_ptr + kWcdAltWeaponIdx);
                        if ((alt_w & 0xFFu) != 0u) eff_idx = alt_w & 0xFFu;
                    }
                }
            }
            std::uint32_t shared_key = 0u;
            std::uint32_t shared_stock_key = 0u;
            const auto wd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + eff_idx * 4u);
            if (wd_ptr) {
                shared_key = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedClipKey);
                shared_stock_key = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedStockKey);
            }
            const std::uint32_t primary_key =
                (shared_key != 0u) ? shared_key : (is_alt ? (out->weapon_id | 0x1000000u) : out->weapon_id);
            const std::uint32_t primary_stock_key =
                (shared_stock_key != 0u) ? shared_stock_key : (is_alt ? (out->weapon_id | 0x1000000u) : out->weapon_id);
            int clip_exact_primary = -1;
            int clip_exact_primary_r = 1;
            int clip_exact_primary_l = 1;
            int clip_exact_wid = -1;
            int clip_exact_wid_r = 1;
            int clip_exact_wid_l = 1;
            int clip_lo_fallback = -1;
            int clip_lo_fallback_r = 1;
            int clip_lo_fallback_l = 1;
            for (int k = 0; k < kPsAmmoClipSlots; ++k) {
                const std::uintptr_t row = cl + kPsAmmoClipBase + static_cast<std::uintptr_t>(k) * 12u;
                const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                if (rw == 0u) continue;
                const int r_cnt = *reinterpret_cast<const int*>(row + 4u);
                const int l_cnt = *reinterpret_cast<const int*>(row + 8u);
                const int val = akimbo_flag ? ((r_cnt > 0 ? r_cnt : 0) + (l_cnt > 0 ? l_cnt : 0)) : r_cnt;
                if (rw == primary_key) {
                    clip_exact_primary = val;
                    clip_exact_primary_r = (r_cnt > 0) ? r_cnt : 0;
                    clip_exact_primary_l = (l_cnt > 0) ? l_cnt : 0;
                    break;
                }
                if (clip_exact_wid < 0 && rw == out->weapon_id) {
                    clip_exact_wid = val;
                    clip_exact_wid_r = (r_cnt > 0) ? r_cnt : 0;
                    clip_exact_wid_l = (l_cnt > 0) ? l_cnt : 0;
                }
                if (clip_lo_fallback < 0 && (rw & 0xFFu) == wid_lo) {
                    clip_lo_fallback = val;
                    clip_lo_fallback_r = (r_cnt > 0) ? r_cnt : 0;
                    clip_lo_fallback_l = (l_cnt > 0) ? l_cnt : 0;
                }
            }
            if (clip_exact_primary >= 0) {
                clip = clip_exact_primary;
                out->clip_ammo_r = clip_exact_primary_r;
                out->clip_ammo_l = clip_exact_primary_l;
            } else if (clip_exact_wid >= 0) {
                clip = clip_exact_wid;
                out->clip_ammo_r = clip_exact_wid_r;
                out->clip_ammo_l = clip_exact_wid_l;
            } else if (clip_lo_fallback >= 0) {
                clip = clip_lo_fallback;
                out->clip_ammo_r = clip_lo_fallback_r;
                out->clip_ammo_l = clip_lo_fallback_l;
            }

            // DB3 0x42e9d0 / 0x42e440 reserve stock ammo scan (15 slots at ps+0x394, 8 bytes/slot)
            int stock_exact_primary = -1;
            int stock_exact_wid = -1;
            int stock_lo_fallback = -1;
            for (int k = 0; k < kPsAmmoStockSlots; ++k) {
                const std::uintptr_t row = cl + kPsAmmoStockBase + static_cast<std::uintptr_t>(k) * 8u;
                const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                if (rw == 0u) continue;
                const int cnt = *reinterpret_cast<const int*>(row + 4u);
                if (rw == primary_stock_key) {
                    stock_exact_primary = cnt;
                    break;
                }
                if (stock_exact_wid < 0 && rw == out->weapon_id) {
                    stock_exact_wid = cnt;
                }
                if (stock_lo_fallback < 0 && (rw & 0xFFu) == wid_lo) {
                    stock_lo_fallback = cnt;
                }
            }
            stock = (stock_exact_primary >= 0) ? stock_exact_primary
                                               : ((stock_exact_wid >= 0) ? stock_exact_wid : stock_lo_fallback);
        }
        out->clip_ammo = (clip >= 0) ? clip : 1;
        if (clip < 0) {
            out->clip_ammo_r = 1;
            out->clip_ammo_l = 1;
        }
        out->stock_ammo = (stock >= 0) ? stock : 1;
        out->clip_known = (clip >= 0);
        out->stock_known = (stock >= 0);
        out->ammo_known = (out->clip_known && out->stock_known);
        out->perks0 = *reinterpret_cast<const std::uint32_t*>(cl + kPsPerks0);

        // v3 Step 3: live Kick/prone recoilScale, server GunKick & Focus-scaled damage flinch
        if ((out->weapon_flags & 0x400u) != 0u) {
            const float rs = static_cast<float>(*reinterpret_cast<const std::int32_t*>(cl + kClRecoilScale)) * 0.01f;
            out->recoil_scale = (rs >= 0.1f && rs <= 3.0f && rs == rs) ? rs : 1.0f;
        } else {
            out->recoil_scale = 1.0f;
        }
        const float gkp = *reinterpret_cast<const float*>(cl + kClGunKickAngles);
        const float gky = *reinterpret_cast<const float*>(cl + kClGunKickAngles + 4u);
        out->gun_kick_pitch = (gkp == gkp && gkp > -45.0f && gkp < 45.0f) ? gkp : 0.0f;
        out->gun_kick_yaw = (gky == gky && gky > -45.0f && gky < 45.0f) ? gky : 0.0f;
        out->flinch_time_ms = *reinterpret_cast<const std::int32_t*>(cl + kClDamageTime);
        const float fr = *reinterpret_cast<const float*>(cl + kClDamageRoll);
        const float fp = *reinterpret_cast<const float*>(cl + kClDamagePitch);
        out->flinch_roll = (fr == fr && fr > -90.0f && fr < 90.0f) ? fr : 0.0f;
        out->flinch_pitch = (fp == fp && fp > -90.0f && fp < 90.0f) ? fp : 0.0f;
        const float vks = *reinterpret_cast<const float*>(cl + kClViewKickScale);
        out->flinch_view_kick_scale = (vks == vks && vks >= 0.1f && vks <= 2.0f) ? vks : 1.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out = EngineSnap{};
        return false;
    }
}

struct WeapReloadPod {
    int clip_size = 0;
    std::int32_t reload_ms = 2400;
    std::int32_t empty_reload_ms = 2600;
    std::int32_t reload_start_ms = 500;
    std::int32_t reload_end_ms = 400;
    std::int32_t dual_reload_ms = 2400;
    std::int32_t dual_empty_reload_ms = 2600;
    std::int32_t dual_reload_start_ms = 500;
    std::int32_t dual_reload_end_ms = 400;
    bool can_fast_reload = true;
    bool segmented_reload = false;
    bool no_prone = false;
    std::int32_t proj_speed_i = 0;
    std::int32_t proj_speed_up_i = 0;
};

float seh_read_perk_reload_mult() {
    float mult = 0.5f;
    __try {
        const auto dvar_ptr = *reinterpret_cast<const std::uintptr_t*>(kDvarPerkReloadMultPtr);
        if (dvar_ptr) {
            const float v = *reinterpret_cast<const float*>(dvar_ptr + 0x0Cu);
            if (v == v && v >= 0.05f && v <= 1.0f) mult = v;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
    }
    return mult;
}

bool seh_read_weapon_def(std::uint32_t weapon_id, bool is_alt, int* out_firetype, int* out_wclass,
                         char out_name[96], WeapReloadPod* out_rel = nullptr) {
    *out_firetype = 0;
    *out_wclass = 0;
    out_name[0] = '\0';
    if (out_rel) *out_rel = WeapReloadPod{};
    const std::uint32_t idx = weapon_id & 0xFFu;
    if (idx == 0u) return false;
    __try {
        std::uint32_t eff_idx = idx;
        const auto base_wcd = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + idx * 4u);
        if (is_alt && base_wcd) {
            const char* bnm = *reinterpret_cast<const char* const*>(base_wcd);
            if (!bnm || !(bnm[0] == 'i' && bnm[1] == 'w' && bnm[2] == '5' && bnm[3] == '_')) {
                const std::uint32_t alt_w = *reinterpret_cast<const std::uint32_t*>(base_wcd + kWcdAltWeaponIdx);
                if ((alt_w & 0xFFu) != 0u) eff_idx = alt_w & 0xFFu;
            }
        }
        const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + eff_idx * 4u);
        const auto wd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + eff_idx * 4u);
        if (!wd_ptr) return false;
        *out_firetype = *reinterpret_cast<const int*>(wd_ptr + kWdFireType);
        *out_wclass = *reinterpret_cast<const int*>(wd_ptr + kWdWeapClass);
        if (out_rel) {
            auto clamp_ms = [](std::int32_t v, std::int32_t fb) -> std::int32_t {
                return (v > 0 && v <= 30000) ? v : fb;
            };
            const std::int32_t r_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadTimeMs), 2400);
            const std::int32_t re_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadEmptyMs), r_ms);
            const std::int32_t rs_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadStartMs), 500);
            const std::int32_t rnd_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdReloadEndMs), 400);
            out_rel->reload_ms = r_ms;
            out_rel->empty_reload_ms = re_ms;
            out_rel->reload_start_ms = rs_ms;
            out_rel->reload_end_ms = rnd_ms;
            out_rel->dual_reload_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualReloadMs), r_ms);
            out_rel->dual_empty_reload_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualEmptyMs), re_ms);
            out_rel->dual_reload_start_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualStartMs), rs_ms);
            out_rel->dual_reload_end_ms = clamp_ms(*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdDualEndMs), rnd_ms);
            out_rel->can_fast_reload = (*reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdAllowFastRel) != 0u);
            out_rel->segmented_reload = (*reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdSegmentedRel) != 0u);
            out_rel->no_prone = (*reinterpret_cast<const std::uint8_t*>(wd_ptr + kWdNoProne) != 0u);
            const std::int32_t ps_i = *reinterpret_cast<const std::int32_t*>(wd_ptr + kWdProjSpeedI);
            const std::int32_t psu_i = *reinterpret_cast<const std::int32_t*>(wd_ptr + kWdProjSpeedUpI);
            if (ps_i > 50 && ps_i < 10000) out_rel->proj_speed_i = ps_i;
            if (psu_i >= -500 && psu_i <= 2000) out_rel->proj_speed_up_i = psu_i;
            if (wcd_ptr) {
                const int cs = *reinterpret_cast<const std::int32_t*>(wcd_ptr + kWcdClipSize);
                if (cs > 0 && cs <= 500) out_rel->clip_size = cs;
            }
        }
        if (wcd_ptr) {
            const char* nm = *reinterpret_cast<const char* const*>(wcd_ptr);
            if (nm) {
                for (int i = 0; i < 95 && nm[i]; ++i) out_name[i] = nm[i];
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
}

float wd_num_f(const botnav::weapondata::Num& n) {
    return n.integer ? static_cast<float>(n.i) : n.f;
}

const WeapMetaCache& resolve_weap_meta(int bot_ent, std::uint32_t weapon_id, bool is_alt) {
    auto& c = g_weap_cache[bot_ent];
    if (c.valid && c.wid == weapon_id && c.is_alt == is_alt) return c;
    c = WeapMetaCache{};
    c.wid = weapon_id;
    c.is_alt = is_alt;
    c.valid = true;

    int firetype = 0, wclass = 0;
    char name[96] = {};
    WeapReloadPod rpod{};
    if (seh_read_weapon_def(weapon_id, is_alt, &firetype, &wclass, name, &rpod)) {
        c.clip_size = rpod.clip_size;
        c.reload_ms = rpod.reload_ms;
        c.empty_reload_ms = rpod.empty_reload_ms;
        c.reload_start_ms = rpod.reload_start_ms;
        c.reload_end_ms = rpod.reload_end_ms;
        c.dual_reload_ms = rpod.dual_reload_ms;
        c.dual_empty_reload_ms = rpod.dual_empty_reload_ms;
        c.dual_reload_start_ms = rpod.dual_reload_start_ms;
        c.dual_reload_end_ms = rpod.dual_reload_end_ms;
        c.can_fast_reload = rpod.can_fast_reload;
        c.segmented_reload = rpod.segmented_reload;
        c.no_prone = rpod.no_prone;
        c.is_full_auto = (firetype == 0);
        c.is_burst = (firetype >= 2 && firetype <= 4);
        c.is_sniper = (wclass == 1);
        c.is_mg = (wclass == 2);
        c.weap_class = wclass;
        c.is_shotgun = (wclass == 4);
        const bool is_proj_gl = botbody::is_projectile_gl_weapon(wclass, name);
        c.is_launcher = (wclass == 7) || is_proj_gl;
        c.is_javelin = (std::strstr(name, "javelin") != nullptr);
        c.is_stinger = (std::strstr(name, "stinger") != nullptr);
        c.is_offensive_launcher = c.is_launcher && !c.is_javelin && !c.is_stinger;
        c.is_arcing_gl = is_proj_gl;
        c.is_xm25 = (std::strstr(name, "xm25") != nullptr);
        c.proj_speed_i = rpod.proj_speed_i;
        c.proj_speed_up_i = rpod.proj_speed_up_i;
        if (is_proj_gl) c.is_full_auto = false;
        c.is_riotshield = (std::strstr(name, "riotshield") != nullptr);
        c.is_jugg_weap = botopen::is_jugg_weapon_name(name);
        c.is_c4death = (std::strstr(name, "c4death") != nullptr);
        c.has_hybrid_optic = (std::strstr(name, "hybrid") != nullptr);
        c.has_varzoom = (std::strstr(name, "vzscope") != nullptr || std::strstr(name, "varzoom") != nullptr);
        std::memcpy(c.name, name, sizeof(c.name));
        const bool pump_or_bolt_name =
            (std::strstr(name, "msr") != nullptr || std::strstr(name, "l96") != nullptr ||
             std::strstr(name, "spas12") != nullptr || std::strstr(name, "1887") != nullptr ||
             std::strstr(name, "ksg") != nullptr || std::strstr(name, "ks23") != nullptr);
        c.is_shell_reload = c.is_shotgun && (std::strstr(name, "spas12") != nullptr ||
                                             std::strstr(name, "1887") != nullptr ||
                                             std::strstr(name, "ksg") != nullptr ||
                                             std::strstr(name, "ks23") != nullptr ||
                                             std::strstr(name, "striker") != nullptr);
        c.is_bolt_action = (firetype == 1 && (pump_or_bolt_name || (c.is_sniper && std::strstr(name, "barrett") == nullptr &&
                            std::strstr(name, "dragunov") == nullptr && std::strstr(name, "rsass") == nullptr &&
                            std::strstr(name, "as50") == nullptr)));

        // Lookup Weapon Lab calibration row (bot_cal_row: [0]=range, [1]=hip, ..., [8]=reach, [9..15]=recoil curve)
        if (wdglue::g_ok && name[0]) {
            for (const auto& row : wdglue::g_table.rows) {
                if (!row.name.empty() && std::strstr(name, row.name.c_str()) != nullptr && row.v.size() >= 9u) {
                    const float rg = wd_num_f(row.v[0]);
                    const float hp = wd_num_f(row.v[1]);
                    const float rc = wd_num_f(row.v[8]);
                    if (rg > 0.05f && rg < 10.0f) c.cal_range = rg;
                    if (hp > 0.05f && hp < 10.0f) c.cal_hip = hp;
                    if (rc > 0.05f && rc < 10.0f) c.cal_reach = rc;
                    if (row.v.size() >= 7u) {
                        const float rf = wd_num_f(row.v[6]);
                        if (rf > 0.05f && rf < 10.0f) c.cal_refill = rf;
                    }
                    break;
                }
            }
        }
    }
    return c;
}

// SEH helper: checks if the bot carries any viable non-offhand combat secondary
// (rifle/sniper/mg/smg/shotgun/pistol; excludes launchers/riotshields/offhands/items) with clip + stock > 0,
// and optionally checks whether any viable secondary has meaningfully longer GunReachCache reach (> cur_reach_u + 150 u).
bool seh_has_viable_secondary(std::uintptr_t cl, std::uint32_t cur_wid,
                              float cur_reach_u = 0.0f, bool* out_longer_reach = nullptr) {
    if (out_longer_reach) *out_longer_reach = false;
    if (!g_ready || !cl) return false;
    const std::uint32_t cur_idx = cur_wid & 0xFFu;
    std::uint32_t sec_wids[4] = {};
    int sec_count = 0;
    __try {
        for (int i = 0; i < kPsWeapSlots; ++i) {
            const std::uint32_t wid = *reinterpret_cast<const std::uint32_t*>(
                cl + kPsWeapsEquipped + static_cast<std::uintptr_t>(i) * 4u);
            const std::uint32_t idx = wid & 0xFFu;
            if (idx == 0u || idx == cur_idx) continue;
            const auto wd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + idx * 4u);
            if (!wd_ptr) continue;
            if (*reinterpret_cast<const std::int32_t*>(wd_ptr + kWdOffhandClass) != 0) continue;
            const int wclass = *reinterpret_cast<const int*>(wd_ptr + kWdWeapClass);
            // 0=rifle, 1=sniper, 2=mg, 3=smg, 4=spread, 5=pistol (excludes 6=grenade, 7=rocketlauncher, 8=turret, 9=non-player, 10=item/riotshield)
            if (wclass < 0 || wclass > 5) continue;
            const auto wcd_ptr = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + idx * 4u);
            if (wcd_ptr) {
                const char* nm = *reinterpret_cast<const char* const*>(wcd_ptr);
                if (nm && std::strstr(nm, "riotshield") != nullptr) continue;
            }
            const std::uint32_t sk_clip = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedClipKey);
            const std::uint32_t sk_stock = *reinterpret_cast<const std::uint32_t*>(wd_ptr + kWdSharedStockKey);
            const std::uint32_t clip_key = (sk_clip != 0u) ? sk_clip : wid;
            const std::uint32_t stock_key = (sk_stock != 0u) ? sk_stock : wid;
            bool has_ammo = false;
            int total_ammo = 0;
            for (int k = 0; k < kPsAmmoClipSlots; ++k) {
                const std::uintptr_t row = cl + kPsAmmoClipBase + static_cast<std::uintptr_t>(k) * 12u;
                const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                if (rw == 0u) continue;
                if (rw == clip_key || rw == wid || (rw & 0xFFu) == idx) {
                    const int r_cnt = *reinterpret_cast<const int*>(row + 4u);
                    const int l_cnt = *reinterpret_cast<const int*>(row + 8u);
                    if (r_cnt > 0) total_ammo += r_cnt;
                    if (l_cnt > 0) total_ammo += l_cnt;
                    if (rw == clip_key) break;
                }
            }
            if (total_ammo > 0) {
                has_ammo = true;
            } else {
                for (int k = 0; k < kPsAmmoStockSlots; ++k) {
                    const std::uintptr_t row = cl + kPsAmmoStockBase + static_cast<std::uintptr_t>(k) * 8u;
                    const std::uint32_t rw = *reinterpret_cast<const std::uint32_t*>(row);
                    if (rw == 0u) continue;
                    if (rw == stock_key || rw == wid || (rw & 0xFFu) == idx) {
                        const int cnt = *reinterpret_cast<const int*>(row + 4u);
                        if (cnt > 0) { has_ammo = true; break; }
                        if (rw == stock_key) break;
                    }
                }
            }
            if (has_ammo) {
                if (!out_longer_reach) return true;
                if (sec_count < 4) sec_wids[sec_count++] = wid;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
    if (sec_count <= 0) return false;
    if (out_longer_reach && cur_reach_u > 100.0f) {
        const botnav::weapondata::Table* wdt = wdglue::g_ok ? &wdglue::g_table : nullptr;
        for (int k = 0; k < sec_count; ++k) {
            const auto sec_opt = weapoptics::resolve_live(cl, sec_wids[k], false, &g_seh_faults, false);
            const float sec_reach = g_gun_reach_cache.range_for_optic(wdt, sec_opt);
            if (sec_reach > cur_reach_u + 150.0f) {
                *out_longer_reach = true;
                break;
            }
        }
    }
    return true;
}

// Track 2D.2 SEH helper: reads visible target's reloading & firing-at-me combat state from playerState_s.
void seh_read_target_combat_state(int target_ent, const botbody::Vec3f& bot_eye, int now_ms,
                                  bool* out_reloading, bool* out_firing_at_me) {
    *out_reloading = false;
    *out_firing_at_me = false;
    if (!g_ready || target_ent < 0 || target_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    __try {
        const std::uintptr_t ent = kGEntitiesBase + static_cast<std::uintptr_t>(target_ent) * kGEntityStride;
        if (*reinterpret_cast<const std::uint8_t*>(ent + kEntInuse) == 0u) return;
        const std::uint32_t cl32 = *reinterpret_cast<const std::uint32_t*>(ent + kEntClient);
        if (!cl32) return;
        const std::uintptr_t cl = static_cast<std::uintptr_t>(cl32);

        const int ws_r = *reinterpret_cast<const int*>(cl + kPsWeaponStateR);
        const int ws_l = *reinterpret_cast<const int*>(cl + kPsWeaponStateL);
        const std::uint32_t wflags = *reinterpret_cast<const std::uint32_t*>(cl + kPsWeaponFlags);
        const std::uint32_t eflags = *reinterpret_cast<const std::uint32_t*>(cl + kPsEFlags);

        *out_reloading = (ws_r >= 7 && ws_r <= 12) || (ws_l >= 7 && ws_l <= 12) || ((wflags & 0x1u) != 0u);

        const bool recent_fire = (ws_r == 5 || ws_l == 5 || ((eflags & 0x40u) != 0u) ||
                                  (now_ms >= g_last_unsilenced_fire_ms[target_ent] &&
                                   (now_ms - g_last_unsilenced_fire_ms[target_ent]) <= 350));
        if (recent_fire) {
            const float tx = *reinterpret_cast<const float*>(cl + kPsOrigin);
            const float ty = *reinterpret_cast<const float*>(cl + kPsOrigin + 4u);
            const float tz = *reinterpret_cast<const float*>(cl + kPsOrigin + 8u);
            const float tvh = *reinterpret_cast<const float*>(cl + kPsViewHeight);
            const float tp = *reinterpret_cast<const float*>(cl + kPsViewAngles) * fastmove::kDeg2Rad;
            const float tyaw = *reinterpret_cast<const float*>(cl + kPsViewAngles + 4u) * fastmove::kDeg2Rad;
            const float cp = std::cosf(tp);
            const float fx = cp * std::cosf(tyaw);
            const float fy = cp * std::sinf(tyaw);
            const float fz = -std::sinf(tp);
            const float dx = bot_eye.x - tx;
            const float dy = bot_eye.y - ty;
            const float dz = bot_eye.z - (tz + (tvh > 5.0f ? tvh : 60.0f));
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > 1.0f) {
                const float inv_d = 1.0f / std::sqrtf(d2);
                const float aim_dot = (dx * fx + dy * fy + dz * fz) * inv_d;
                if (aim_dot >= 0.80f) {
                    *out_firing_at_me = true;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out_reloading = false;
        *out_firing_at_me = false;
    }
}

// 50 ms Friendly-Fire check (zero traces at 3 ms!): geometric capsule test against live teammates
bool cb_friendly_in_line(const botbody::Vec3f& eye, const botbody::Vec3f& end_pt,
                         int bot_ent, void* user) {
    (void)user;
    if (bot_ent < 0 || bot_ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return false;
    const auto& self_snap = eyesg::g_eyes.snap(bot_ent);
    if (!self_snap.active || self_snap.team == 0) return false;

    const float dx = end_pt.x - eye.x;
    const float dy = end_pt.y - eye.y;
    const float dz = end_pt.z - eye.z;
    const float seg_len_sq = dx * dx + dy * dy + dz * dz;
    if (!(seg_len_sq > 1.0f)) return false;
    const float inv_len_sq = 1.0f / seg_len_sq;

    constexpr float kFriendlyRadiusSq = 18.0f * 18.0f;
    for (int i = 0; i < static_cast<int>(botbody::kBotBodyMaxSlots); ++i) {
        if (i == bot_ent) continue;
        const auto& tm = eyesg::g_eyes.snap(i);
        if (!tm.active || !tm.alive || tm.team != self_snap.team) continue;
        // Project teammate torso midpoint onto muzzle segment (0 < t < 1)
        const float tx = tm.origin.x;
        const float ty = tm.origin.y;
        const float tz = tm.origin.z + 36.0f;
        const float t = ((tx - eye.x) * dx + (ty - eye.y) * dy + (tz - eye.z) * dz) * inv_len_sq;
        if (t <= 0.02f || t >= 0.98f) continue;
        const float px = eye.x + dx * t;
        const float py = eye.y + dy * t;
        const float pz = eye.z + dz * t;
        const float dxy_sq = (px - tx) * (px - tx) + (py - ty) * (py - ty);
        if (dxy_sq <= kFriendlyRadiusSq && pz >= tm.origin.z - 4.0f && pz <= tm.origin.z + 72.0f) {
            return true;
        }
    }
    return false;
}

// 50 ms Launcher self-blast guard (200 ms throttled inside BodyPlanner, zero traces at 3 ms!)
float cb_launcher_hit_dist(const botbody::Vec3f& eye, const botbody::Vec3f& target_pt,
                           int bot_ent, void* user) {
    (void)user;
    const float dx = target_pt.x - eye.x;
    const float dy = target_pt.y - eye.y;
    const float dz = target_pt.z - eye.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(dist > 1.0f)) return 0.0f;
    const Vec3 a{eye.x, eye.y, eye.z};
    const Vec3 b{target_pt.x, target_pt.y, target_pt.z};
    const sightg::Bullet tr = sightg::bullet(a, b, bot_ent, sightg::kBulletMask | 0x80);
    return tr.fraction * dist;
}

// Anti-wall-stare clearance check: requires >= 85% clear sightline up to 120 u
// in front of eye so Tier 4 belief_preaim & Brain soft overrides never stare straight into walls.
bool is_look_clear_of_wall(const botbody::Vec3f& eye, const botbody::Vec3f& cand, int bot_ent) {
    const float dx = cand.x - eye.x;
    const float dy = cand.y - eye.y;
    const float dz = cand.z - eye.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(dist >= 24.0f)) return false;
    const float probe_dist = (dist < 120.0f) ? dist : 120.0f;
    const float inv = probe_dist / dist;
    const Vec3 a{eye.x, eye.y, eye.z};
    const Vec3 b{eye.x + dx * inv, eye.y + dy * inv, eye.z + dz * inv};
    const sightg::Bullet tr = sightg::bullet(a, b, bot_ent, sightg::kBulletMask);
    if (tr.surface && std::strcmp(tr.surface, "fault") == 0) return false;
    return tr.fraction >= 0.85f;
}

// Polish A + Step 3 + Native Offhands: accumulate live executor telemetry before slot_gen reset.
void accum_slot_telemetry(int ent) {
    if (ent < 0 || ent >= static_cast<int>(botbody::kBotBodyMaxSlots)) return;
    botbody::BotBodySlot* sl = slot_ptr(ent);
    if (!sl) return;
    __try {
        const std::uint32_t agen = sl->applied_slot_gen;
        if (agen != 0u && agen != g_accum_slot_gen[ent]) {
            g_accum_db_holds += sl->aim_state.deadband_holds;
            for (std::uint32_t t = 0; t < botbody::VIEW_TIER_COUNT; ++t) {
                g_accum_tier_tot[t] += sl->aim_state.view_tier_counts[t];
            }
            g_accum_pulses_exec += sl->btn_state.pulses_fired;
            g_accum_melee_exec += sl->btn_state.melee_pulses_fired;
            g_accum_vk_shots += sl->recoil_state.total_shots_fired;
            g_accum_oh_throws += sl->offhand_exec.throws_released;
            g_accum_oh_dumps += sl->offhand_exec.emergency_dumps;
            g_accum_oh_s21 += sl->offhand_exec.state21_blocks;
            g_accum_slot_gen[ent] = agen;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
    }
}

void read_total_exec_telemetry(std::uint64_t* out_db, std::uint64_t out_tiers[botbody::VIEW_TIER_COUNT],
                               std::uint64_t* out_epulse, std::uint64_t* out_emelee,
                               std::uint64_t* out_vk_shots) {
    *out_db = g_accum_db_holds;
    for (std::uint32_t t = 0; t < botbody::VIEW_TIER_COUNT; ++t) out_tiers[t] = g_accum_tier_tot[t];
    *out_epulse = g_accum_pulses_exec;
    *out_emelee = g_accum_melee_exec;
    *out_vk_shots = g_accum_vk_shots;
    botbody::BotBodyApiV5* api = resolve_api();
    const botbody::BotBodySlot* arr = api ? api->slots : g_local_slots;
    if (arr) {
        __try {
            for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
                const std::uint32_t agen = arr[i].applied_slot_gen;
                if (agen != 0u && agen != g_accum_slot_gen[i]) {
                    *out_db += arr[i].aim_state.deadband_holds;
                    for (std::uint32_t t = 0; t < botbody::VIEW_TIER_COUNT; ++t) {
                        out_tiers[t] += arr[i].aim_state.view_tier_counts[t];
                    }
                    *out_epulse += arr[i].btn_state.pulses_fired;
                    *out_emelee += arr[i].btn_state.melee_pulses_fired;
                    *out_vk_shots += arr[i].recoil_state.total_shots_fired;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&g_seh_faults);
        }
    }
}

void read_total_offhand_exec_telemetry(std::uint64_t* out_throws, std::uint64_t* out_dumps,
                                       std::uint64_t* out_s21) {
    *out_throws = g_accum_oh_throws;
    *out_dumps = g_accum_oh_dumps;
    *out_s21 = g_accum_oh_s21;
    botbody::BotBodyApiV5* api = resolve_api();
    const botbody::BotBodySlot* arr = api ? api->slots : g_local_slots;
    if (arr) {
        __try {
            for (std::uint32_t i = 0; i < botbody::kBotBodyMaxSlots; ++i) {
                const std::uint32_t agen = arr[i].applied_slot_gen;
                if (agen != 0u && agen != g_accum_slot_gen[i]) {
                    *out_throws += arr[i].offhand_exec.throws_released;
                    *out_dumps += arr[i].offhand_exec.emergency_dumps;
                    *out_s21 += arr[i].offhand_exec.state21_blocks;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            InterlockedIncrement(&g_offhand_seh);
        }
    }
}

