// botnav_s4_glue.inl -- Stage S4-A live IW5 glue over botnav_op_v1 / botnav_op_v2.
// Included inside botnav_plugin.cpp anonymous namespace (botnav_s4_store.hpp included at global scope).
// Zero new adapter wrappers (reuses do_botnav_op_v1(4) & do_botnav_op_v2(19)), zero stock overrides.

namespace s4glue {

botnav::s4::Store g_store;

botnav::s4::TypedVal read_typed_arg(unsigned idx) {
    using botnav::s4::TypedVal;
    if (idx >= nparams()) return TypedVal::make_undef();
    const std::uint32_t t = arg_type(idx);
    if (t == 0) return TypedVal::make_undef();
    if (t == kTypeInt) return TypedVal::make_int(Scr_GetInt(idx));
    if (t == kTypeFloat) return TypedVal::make_float(Scr_GetFloat(idx));
    if (t == kTypeString) {
        const char* s = Scr_GetString(idx);
        return TypedVal::make_str(s ? std::string(s, strnlen(s, 256)) : std::string());
    }
    return TypedVal::make_undef();
}

void push_typed_val(const botnav::s4::TypedVal& v) {
    using botnav::s4::TypedVal;
    switch (v.kind) {
        case TypedVal::Kind::Int:   Scr_AddInt(v.i); break;
        case TypedVal::Kind::Float: Scr_AddFloat(v.f); break;
        case TypedVal::Kind::Str:   Scr_AddString(v.s.c_str()); break;
        case TypedVal::Kind::Undef: Scr_AddInt(0); break;
    }
}

std::string read_str_opt(unsigned idx) {
    if (idx >= nparams() || arg_type(idx) != kTypeString) return std::string();
    const char* s = Scr_GetString(idx);
    return s ? std::string(s, strnlen(s, 256)) : std::string();
}

int read_int_opt(unsigned idx, int def = 0) {
    if (idx >= nparams()) return def;
    const auto t = arg_type(idx);
    if (t == kTypeInt) return Scr_GetInt(idx);
    if (t == kTypeFloat) return static_cast<int>(Scr_GetFloat(idx));
    return def;
}

float read_flt_opt(unsigned idx, float def = 0.0f) {
    if (idx >= nparams()) return def;
    const auto t = arg_type(idx);
    if (t == kTypeFloat || t == kTypeInt) return Scr_GetFloat(idx);
    return def;
}

}  // namespace s4glue

bool s4glue_kit_receipt(std::uint32_t tok, bool* out_has_snap, std::uint32_t* out_mask) {
    return s4glue::g_store.kit_receipt(tok, out_has_snap, out_mask);
}

void trace_s4_on_map_init(const std::string& mapname) {
    s4glue::g_store.on_map_init(mapname);
}

void trace_s4_on_game_shutdown(int free_scripts) {
    s4glue::g_store.on_game_shutdown(free_scripts);
}

void trace_s4_on_plugin_shutdown() {
    s4glue::g_store.on_plugin_shutdown();
}

void PLUTONIUM_CALLBACK cb_s4_player_reset(unsigned int client_num) {
    if (!g_ready) return;
    s4glue::g_store.reset_t1_ent(static_cast<int>(client_num));
}

bool trace_s4_dispatch(const std::string& op) {
    if (op.size() < 4 || op[0] != 's' || op[1] != '4' || op[2] != '_') return false;

    if (op == "s4_ping_v1") {
        Scr_AddInt(1);
        return true;
    }

    if (op == "s4_tok_alloc_v1") {
        Scr_AddInt(static_cast<int>(s4glue::g_store.alloc_token()));
        return true;
    }

    // ---- Slice 2: bot_delivery_last ----
    if (op == "s4_deliv_stage_v2") {
        // (op, ent, conn_ser, stamp, klass, curclass, kind, prim, sec, bld_def, bld, r0..r6) = 18 params
        const int ent = s4glue::read_int_opt(1, -1);
        const int conn_ser = s4glue::read_int_opt(2, 0);
        const int stamp = s4glue::read_int_opt(3, 0);
        std::array<std::int32_t, 7> rules{};
        for (unsigned i = 0; i < 7; ++i) rules[i] = s4glue::read_int_opt(11 + i, 0);
        const bool ok = s4glue::g_store.deliv_stage(
            ent, conn_ser, stamp,
            s4glue::read_str_opt(4), s4glue::read_str_opt(5), s4glue::read_str_opt(6),
            s4glue::read_str_opt(7), s4glue::read_str_opt(8),
            s4glue::read_int_opt(9, 0) != 0, s4glue::read_int_opt(10, 0), rules);
        Scr_AddInt(ok ? 1 : 0);
        return true;
    }
    if (op == "s4_deliv_base_v2") {
        // (op, ent, f0..f12) = 15 params
        const int ent = s4glue::read_int_opt(1, -1);
        std::array<botnav::s4::TypedVal, 13> base{};
        for (unsigned i = 0; i < 13; ++i) base[i] = s4glue::read_typed_arg(2 + i);
        Scr_AddInt(s4glue::g_store.deliv_set_base(ent, base) ? 1 : 0);
        return true;
    }
    if (op == "s4_deliv_dyn_v2") {
        // (op, ent, tag, count, v0..v14) = up to 19 params; APPENDS chunk
        const int ent = s4glue::read_int_opt(1, -1);
        const int tag = s4glue::read_int_opt(2, 0);
        int cnt = s4glue::read_int_opt(3, 0);
        if (cnt < 0) cnt = 0;
        if (cnt > 15) cnt = 15;
        std::vector<std::string> items;
        items.reserve(static_cast<std::size_t>(cnt));
        for (int i = 0; i < cnt; ++i) {
            items.push_back(s4glue::read_str_opt(4u + static_cast<unsigned>(i)));
        }
        Scr_AddInt(s4glue::g_store.deliv_append_dyn(ent, tag, items) ? 1 : 0);
        return true;
    }
    if (op == "s4_deliv_cmp_v1") {
        Scr_AddInt(s4glue::g_store.deliv_compare(s4glue::read_int_opt(1, -1)) ? 1 : 0);
        return true;
    }
    if (op == "s4_deliv_commit_v1") {
        Scr_AddInt(s4glue::g_store.deliv_commit(s4glue::read_int_opt(1, -1)) ? 1 : 0);
        return true;
    }

    // ---- Slice 6: bot_identity ----
    if (op == "s4_ident_set_v2") {
        // (op, tok, mode, spread, max, hMean, hSpread, hCount, noise, rank, xp, pMode, prestige, title, icon, born, gen) = 17 params
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        botnav::s4::BotIdentity id{};
        id.mode = s4glue::read_int_opt(2, 0);
        id.spread = s4glue::read_flt_opt(3, 0.0f);
        id.maximum = s4glue::read_int_opt(4, 0);
        id.human_mean = s4glue::read_flt_opt(5, 0.0f);
        id.human_spread = s4glue::read_flt_opt(6, 0.0f);
        id.human_count = s4glue::read_int_opt(7, 0);
        id.noise = s4glue::read_flt_opt(8, 0.0f);
        id.rank = s4glue::read_int_opt(9, 0);
        id.xp = s4glue::read_int_opt(10, 0);
        id.prestige_mode = s4glue::read_int_opt(11, 0);
        id.prestige = s4glue::read_int_opt(12, 0);
        id.title = s4glue::read_str_opt(13);
        id.icon = s4glue::read_str_opt(14);
        id.born = s4glue::read_int_opt(15, 0);
        id.generation = s4glue::read_int_opt(16, 0);
        Scr_AddInt(s4glue::g_store.ident_set(tok, id) ? 1 : 0);
        return true;
    }
    if (op == "s4_ident_get_v1") {
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const auto* id = s4glue::g_store.ident_get(tok);
        if (!id) return true;  // returns undefined
        Scr_MakeArray();
        Scr_AddInt(id->mode);              Scr_AddArray();  // 0
        Scr_AddFloat(id->spread);          Scr_AddArray();  // 1
        Scr_AddInt(id->maximum);           Scr_AddArray();  // 2
        Scr_AddFloat(id->human_mean);      Scr_AddArray();  // 3
        Scr_AddFloat(id->human_spread);    Scr_AddArray();  // 4
        Scr_AddInt(id->human_count);       Scr_AddArray();  // 5
        Scr_AddFloat(id->noise);           Scr_AddArray();  // 6
        Scr_AddInt(id->rank);              Scr_AddArray();  // 7
        Scr_AddInt(id->xp);                Scr_AddArray();  // 8
        Scr_AddInt(id->prestige_mode);     Scr_AddArray();  // 9
        Scr_AddInt(id->prestige);          Scr_AddArray();  // 10
        Scr_AddString(id->title.c_str());  Scr_AddArray();  // 11
        Scr_AddString(id->icon.c_str());   Scr_AddArray();  // 12
        Scr_AddInt(id->born);              Scr_AddArray();  // 13
        Scr_AddInt(id->generation);        Scr_AddArray();  // 14
        return true;
    }

    // ---- Slice 7: kit_snap ----
    if (op == "s4_snap_clear_v1") {
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        Scr_AddInt(s4glue::g_store.snap_clear(tok) ? 1 : 0);
        return true;
    }
    if (op == "s4_snap_set_v1") {
        // (op, tok, key, val)
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const std::string k = s4glue::read_str_opt(2);
        Scr_AddInt(s4glue::g_store.snap_set(tok, k, s4glue::read_typed_arg(3)) ? 1 : 0);
        return true;
    }
    if (op == "s4_snap_commit_v1") {
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        Scr_AddInt(s4glue::g_store.snap_commit(tok) ? 1 : 0);
        return true;
    }
    if (op == "s4_snap_has_v1") {
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        Scr_AddInt(s4glue::g_store.snap_has(tok) ? 1 : 0);
        return true;
    }
    if (op == "s4_snap_all_v1") {
        // Returns alternating [key0, val0, key1, val1, ...] transient array, or undefined if uncommitted.
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const auto* mp = s4glue::g_store.snap_all(tok);
        if (!mp) return true;  // undefined
        Scr_MakeArray();
        for (const auto& kv : *mp) {
            Scr_AddString(kv.first.c_str()); Scr_AddArray();
            s4glue::push_typed_val(kv.second); Scr_AddArray();
        }
        return true;
    }

    // ---- Slice 8: kit_class[0..14] ----
    if (op == "s4_kit_save_w_v2") {
        // (op, tok, idx, wslot, weapon, buff, camo, reticle, att0, att1) = 10 params
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int idx = s4glue::read_int_opt(2, -1);
        const int wslot = s4glue::read_int_opt(3, -1);
        botnav::s4::KitWeapon w{};
        w.weapon  = s4glue::read_typed_arg(4);
        w.buff    = s4glue::read_typed_arg(5);
        w.camo    = s4glue::read_typed_arg(6);
        w.reticle = s4glue::read_typed_arg(7);
        w.atts[0] = s4glue::read_typed_arg(8);
        w.atts[1] = s4glue::read_typed_arg(9);
        Scr_AddInt(s4glue::g_store.kit_stage_weapon(tok, idx, wslot, w) ? 1 : 0);
        return true;
    }
    if (op == "s4_kit_save_p_v2") {
        // (op, tok, idx, p0, p1, p2, p3, p5, p6, ds, s0, s1, s2) = 13 params
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int idx = s4glue::read_int_opt(2, -1);
        std::array<botnav::s4::TypedVal, 6> perks = {
            s4glue::read_typed_arg(3), s4glue::read_typed_arg(4), s4glue::read_typed_arg(5),
            s4glue::read_typed_arg(6), s4glue::read_typed_arg(7), s4glue::read_typed_arg(8)
        };
        const auto ds = s4glue::read_typed_arg(9);
        std::array<botnav::s4::TypedVal, 3> streaks = {
            s4glue::read_typed_arg(10), s4glue::read_typed_arg(11), s4glue::read_typed_arg(12)
        };
        Scr_AddInt(static_cast<int>(s4glue::g_store.kit_commit(tok, idx, perks, ds, streaks)));
        return true;
    }
    if (op == "s4_kit_rev_v1") {
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int idx = s4glue::read_int_opt(2, -1);
        Scr_AddInt(static_cast<int>(s4glue::g_store.kit_rev(tok, idx)));
        return true;
    }
    if (op == "s4_kit_drop_v1") {
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int idx = s4glue::read_int_opt(2, -1);
        Scr_AddInt(s4glue::g_store.kit_drop(tok, idx) ? 1 : 0);
        return true;
    }
    if (op == "s4_kit_clear_from_v1") {
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int from_idx = s4glue::read_int_opt(2, 0);
        Scr_AddInt(s4glue::g_store.kit_clear_from(tok, from_idx) ? 1 : 0);
        return true;
    }
    if (op == "s4_kit_get_v1") {
        // Returns 23-elem transient array [22 flat fields, 22-bit defined mask], or undefined.
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int idx = s4glue::read_int_opt(2, -1);
        const auto* kr = s4glue::g_store.kit_get(tok, idx);
        if (!kr) return true;  // undefined
        const botnav::s4::TypedVal* vals[22] = {
            &kr->weapons[0].weapon, &kr->weapons[0].buff, &kr->weapons[0].camo, &kr->weapons[0].reticle,
            &kr->weapons[0].atts[0], &kr->weapons[0].atts[1],
            &kr->weapons[1].weapon, &kr->weapons[1].buff, &kr->weapons[1].camo, &kr->weapons[1].reticle,
            &kr->weapons[1].atts[0], &kr->weapons[1].atts[1],
            &kr->perks[0], &kr->perks[1], &kr->perks[2], &kr->perks[3], &kr->perks[4], &kr->perks[5],
            &kr->deathstreak,
            &kr->streaks[0], &kr->streaks[1], &kr->streaks[2],
        };
        std::uint32_t mask = 0;
        Scr_MakeArray();
        for (int i = 0; i < 22; ++i) {
            if (vals[i]->kind != botnav::s4::TypedVal::Kind::Undef) mask |= (1u << i);
            s4glue::push_typed_val(*vals[i]);
            Scr_AddArray();
        }
        Scr_AddInt(static_cast<int>(mask));
        Scr_AddArray();
        return true;
    }

    // ---- Stage S4-B: T2 skill / behavior maps (B8) ----
    if (op == "s4_sb_set_v2") {
        // (op, tok, map_id, key, val) = 5 params (map_id: 0=skill, 1=behavior)
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int map_id = s4glue::read_int_opt(2, -1);
        const std::string key = s4glue::read_str_opt(3);
        Scr_AddInt(s4glue::g_store.sb_set(tok, map_id, key, s4glue::read_typed_arg(4)) ? 1 : 0);
        return true;
    }
    if (op == "s4_sb_get_v1") {
        // (op, tok, map_id, key) = 4 params -> returns val directly or undefined!
        const auto tok = static_cast<std::uint32_t>(s4glue::read_int_opt(1, 0));
        const int map_id = s4glue::read_int_opt(2, -1);
        const std::string key = s4glue::read_str_opt(3);
        const auto* val = s4glue::g_store.sb_get(tok, map_id, key);
        if (!val || val->kind == botnav::s4::TypedVal::Kind::Undef) return true;  // undefined
        s4glue::push_typed_val(*val);
        return true;
    }

    return false;
}
