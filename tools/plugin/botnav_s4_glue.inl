// botnav_s4_glue.inl -- Stage S4-A live IW5 glue over botnav_op_v1 / botnav_op_v2.
// Included inside botnav_aux_glue.cpp namespace botplug (botnav_s4_store.hpp included at global scope).
// Define BOTNAV_S4_CLANTAG_HELPERS_ONLY before including in standalone pure-C++ host tests to compile
// only the s4_clantag sanitization / userinfo patching / NA_BOT guard helpers with zero engine headers.
// Zero new adapter wrappers (reuses do_botnav_op_v1(4) & do_botnav_op_v2(19)), zero stock overrides.

namespace s4_clantag {

inline constexpr std::size_t kMaxUserinfoLen = 1024u;
inline constexpr std::size_t kMaxClanTagLen = 4u;

inline bool is_ascii_alnum(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9');
}

// Strict CoD clan-tag validator: 1..4 ASCII alphanumerics [A-Za-z0-9]{1,4}. Rejects empty,
// >4-char, whitespace, punctuation, and Cbuf/userinfo meta-characters.
inline bool sanitize_clantag(std::string_view raw, std::string* out) {
    if (raw.empty() || raw.size() > kMaxClanTagLen) return false;
    for (char c : raw) {
        if (!is_ascii_alnum(c)) return false;
    }
    if (out) out->assign(raw.data(), raw.size());
    return true;
}

// Exact IW5 engine bot predicate (verified via 0x577240 & 0x55C1D0):
// active occupied svs.clients slot whose netchan.remoteAddress.type == 0 (NA_BOT).
inline bool is_svs_client_bot_fields(
    int slot,
    int max_clients,
    std::int32_t cl_state,
    std::int32_t remote_addr_type
) noexcept {
    return slot >= 0 && slot < max_clients && cl_state != 0 && remote_addr_type == 0;
}

inline char ascii_tolower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool ascii_ieq(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0u; i < a.size(); ++i) {
        if (ascii_tolower(a[i]) != ascii_tolower(b[i])) return false;
    }
    return true;
}

inline bool has_userinfo_bad_char(std::string_view s) noexcept {
    for (char c : s) {
        if (c == '\\' || c == ';' || c == '"' || c == '\0' || c == '\n' || c == '\r') {
            return true;
        }
    }
    return false;
}

// Pure-C++ mirror of IW5 Info_SetValueForKey (0x5C3170): removes any existing case-insensitive
// key match, preserves all other \k\v pairs in order, appends \key\val when non-empty, and
// enforces the 1024-byte (1023 + NUL) userinfo buffer limit.
inline bool patch_userinfo_key(
    const char* in_info,
    std::string_view key,
    std::string_view val,
    std::string* out
) {
    if (!out || key.empty() || has_userinfo_bad_char(key) || has_userinfo_bad_char(val)) {
        return false;
    }
    std::string_view src;
    if (in_info) {
        std::size_t len = 0u;
        while (len < kMaxUserinfoLen && in_info[len] != '\0') ++len;
        if (len >= kMaxUserinfoLen) return false;
        src = std::string_view(in_info, len);
    }

    std::string rebuilt;
    rebuilt.reserve(src.size() + key.size() + val.size() + 4u);

    std::size_t i = 0u;
    if (i < src.size() && src[i] == '\\') ++i;
    while (i < src.size()) {
        const std::size_t sep = src.find('\\', i);
        if (sep == std::string_view::npos) break;
        const std::string_view k = src.substr(i, sep - i);
        const std::size_t v_start = sep + 1u;
        const std::size_t next = src.find('\\', v_start);
        const std::string_view v = (next == std::string_view::npos)
            ? src.substr(v_start)
            : src.substr(v_start, next - v_start);
        if (!k.empty() && !ascii_ieq(k, key)) {
            rebuilt.push_back('\\');
            rebuilt.append(k.data(), k.size());
            rebuilt.push_back('\\');
            rebuilt.append(v.data(), v.size());
        }
        if (next == std::string_view::npos) break;
        i = next + 1u;
    }

    if (!val.empty()) {
        const std::size_t add_len = 2u + key.size() + val.size();
        if (rebuilt.size() + add_len >= kMaxUserinfoLen) return false;
        rebuilt.push_back('\\');
        rebuilt.append(key.data(), key.size());
        rebuilt.push_back('\\');
        rebuilt.append(val.data(), val.size());
    }
    if (rebuilt.size() >= kMaxUserinfoLen) return false;
    *out = std::move(rebuilt);
    return true;
}

inline bool patch_userinfo_clantag(
    const char* in_info,
    std::string_view raw_tag,
    std::string* out_info,
    std::string* out_clean_tag = nullptr
) {
    if (!out_info) return false;
    std::string clean;
    if (!sanitize_clantag(raw_tag, &clean)) return false;
    std::string step1;
    std::string step2;
    std::string step3;
    if (!patch_userinfo_key(in_info, "clantag", clean, &step1)) return false;
    if (!patch_userinfo_key(step1.c_str(), "ec_TagText", clean, &step2)) return false;
    if (!patch_userinfo_key(step2.c_str(), "ec_usingTag", "1", &step3)) return false;
    *out_info = std::move(step3);
    if (out_clean_tag) *out_clean_tag = std::move(clean);
    return true;
}

}  // namespace s4_clantag

#ifndef BOTNAV_S4_CLANTAG_HELPERS_ONLY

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

#ifndef BOTNAV_GAME_T4
// Stage 2 IW5 server-side bot clan-tag replication (verified via tools/re/eng.py Stage 0 F3):
//   - svs.numClients @ 0x04B5CF8C, svs.clients @ 0x04B5CF90, stride 0x78698
//   - client_t+0x00 = state (!=0 active), +0x28 = netchan.remoteAddress.type (0 == NA_BOT)
//   - g_entities[slot].client @ 0x01A66F80 + slot * 0x274
//   - gclient+0x3338 = sess.connected (2 == CON_CONNECTED), [0x01C6D9BC] = name-lock guard
//   - gclient+0x3448 = sess.cs.usingTag (uint32), gclient+0x346C = sess.cs.ec_TagText (char[8])
struct ClanTagEngineFn {
    std::uintptr_t va;
    unsigned char head[12];
};

inline constexpr ClanTagEngineFn kClanTagEngineFns[] = {
    // SV_UserinfoChanged: void __cdecl(void* cl)
    {0x00571410u, {0x81, 0xec, 0xa0, 0x00, 0x00, 0x00, 0x53, 0x55, 0x56, 0x57, 0x8b, 0xbc}},
    // ClientUserinfoChanged: void __cdecl(int clientNum)
    {0x004FADB0u, {0x81, 0xec, 0x00, 0x08, 0x00, 0x00, 0x53, 0x8b, 0x9c, 0x24, 0x08, 0x08}},
    // SV_SetUserinfo: void __cdecl(int clientNum, const char* info)
    {0x00573D90u, {0x56, 0x8b, 0x74, 0x24, 0x08, 0x57, 0x85, 0xf6, 0x7c, 0x08, 0x3b, 0x35}},
    // SV_GetUserinfo: void __cdecl(int clientNum, char* buf, int bufSize)
    {0x00573E00u, {0x56, 0x57, 0x8b, 0x7c, 0x24, 0x14, 0x83, 0xff, 0x01, 0x7d, 0x10, 0x57}},
};

inline constexpr std::uintptr_t kSvsNumClientsAddr   = 0x04B5CF8Cu;
inline constexpr std::uintptr_t kSvsClientsBase      = 0x04B5CF90u;
inline constexpr std::size_t    kSvsClientStride     = 0x78698u;
inline constexpr std::size_t    kClStateOff          = 0x00u;
inline constexpr std::size_t    kClRemoteTypeOff     = 0x28u;
inline constexpr std::uintptr_t kGentClientTable     = 0x01A66F80u;
inline constexpr std::size_t    kGentStride          = 0x274u;
inline constexpr std::uintptr_t kLevelNameLockAddr   = 0x01C6D9BCu;
inline constexpr std::size_t    kGClientConnectedOff = 0x3338u;
inline constexpr std::size_t    kGClientUsingTagOff  = 0x3448u;
inline constexpr std::size_t    kGClientTagTextOff   = 0x346Cu;

using FnSvUserinfoChanged     = void(__cdecl*)(void* cl);
using FnClientUserinfoChanged = void(__cdecl*)(int client_num);
using FnSvSetUserinfo         = void(__cdecl*)(int client_num, const char* info);
using FnSvGetUserinfo         = void(__cdecl*)(int client_num, char* buf, int buf_size);

struct ClanTagStats {
    bool prologues_checked = false;
    bool prologues_ok = false;
    std::uint32_t calls = 0u;
    std::uint32_t applied = 0u;
    std::uint32_t direct_gc = 0u;
    std::uint32_t rejected = 0u;
    std::uint32_t seh_faults = 0u;
};
ClanTagStats g_clantag_stats{};

// Pure-POD SEH helpers (no C++ destructors inside __try blocks for MSVC /EHa C2712 safety).
bool seh_clantag_prologues_ok(bool* out_seh) noexcept {
    if (out_seh) *out_seh = false;
    __try {
        for (const auto& fn : kClanTagEngineFns) {
            if (std::memcmp(reinterpret_cast<const void*>(fn.va), fn.head, sizeof(fn.head)) != 0) {
                return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (out_seh) *out_seh = true;
        return false;
    }
}

bool seh_read_bot_userinfo(
    int slot,
    char* out_buf,
    int buf_size,
    std::uint8_t** out_cl,
    bool* out_seh
) noexcept {
    if (out_seh) *out_seh = false;
    if (!out_buf || buf_size < 2 || !out_cl) return false;
    bool p_seh = false;
    const bool pok = seh_clantag_prologues_ok(&p_seh);
    g_clantag_stats.prologues_checked = true;
    g_clantag_stats.prologues_ok = pok;
    if (!pok) {
        if (out_seh) *out_seh = p_seh;
        return false;
    }
    __try {
        const std::int32_t max_clients = *reinterpret_cast<const std::int32_t*>(kSvsNumClientsAddr);
        if (slot < 0 || slot >= max_clients) return false;
        auto* cl = reinterpret_cast<std::uint8_t*>(
            kSvsClientsBase + static_cast<std::size_t>(slot) * kSvsClientStride
        );
        const std::int32_t cl_state = *reinterpret_cast<const std::int32_t*>(cl + kClStateOff);
        const std::int32_t remote_type = *reinterpret_cast<const std::int32_t*>(cl + kClRemoteTypeOff);
        if (!s4_clantag::is_svs_client_bot_fields(slot, max_clients, cl_state, remote_type)) {
            return false;
        }
        out_buf[0] = '\0';
        const auto get_ui = reinterpret_cast<FnSvGetUserinfo>(kClanTagEngineFns[3].va);
        get_ui(slot, out_buf, buf_size);
        out_buf[buf_size - 1] = '\0';
        *out_cl = cl;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (out_seh) *out_seh = true;
        return false;
    }
}

bool seh_commit_bot_clantag(
    int slot,
    std::uint8_t* cl,
    const char* new_userinfo,
    const char* clean_tag,
    bool* out_direct_gc,
    bool* out_seh
) noexcept {
    if (out_direct_gc) *out_direct_gc = false;
    if (out_seh) *out_seh = false;
    if (!cl || !new_userinfo || !clean_tag) return false;
    bool p_seh = false;
    if (!seh_clantag_prologues_ok(&p_seh)) {
        if (out_seh) *out_seh = p_seh;
        return false;
    }
    __try {
        const std::int32_t max_clients = *reinterpret_cast<const std::int32_t*>(kSvsNumClientsAddr);
        if (slot < 0 || slot >= max_clients) return false;
        const std::int32_t cl_state = *reinterpret_cast<const std::int32_t*>(cl + kClStateOff);
        const std::int32_t remote_type = *reinterpret_cast<const std::int32_t*>(cl + kClRemoteTypeOff);
        if (!s4_clantag::is_svs_client_bot_fields(slot, max_clients, cl_state, remote_type)) {
            return false;
        }
        const auto set_ui = reinterpret_cast<FnSvSetUserinfo>(kClanTagEngineFns[2].va);
        const auto sv_changed = reinterpret_cast<FnSvUserinfoChanged>(kClanTagEngineFns[0].va);
        const auto cl_changed = reinterpret_cast<FnClientUserinfoChanged>(kClanTagEngineFns[1].va);

        set_ui(slot, new_userinfo);
        sv_changed(cl);

        auto* gclient = *reinterpret_cast<std::uint8_t* const*>(
            kGentClientTable + static_cast<std::size_t>(slot) * kGentStride
        );
        if (gclient != nullptr) {
            const std::int32_t sess_conn =
                *reinterpret_cast<const std::int32_t*>(gclient + kGClientConnectedOff);
            const std::int32_t name_lock =
                *reinterpret_cast<const std::int32_t*>(kLevelNameLockAddr);
            if (sess_conn == 2 && name_lock != 0) {
                // Stage 0 F3 catch: ClientUserinfoChanged (0x4FADB0) takes an early branch when
                // sess.connected == 2 && [0x01C6D9BC] != 0 and skips ec_TagText/ec_usingTag.
                // Write the replicated clientState_s fields directly so the tag renders live
                // while userinfo preserves it across round restarts.
                char tag_slot[8] = {};
                for (std::size_t i = 0u; i < s4_clantag::kMaxClanTagLen && clean_tag[i] != '\0'; ++i) {
                    tag_slot[i] = clean_tag[i];
                }
                std::memcpy(gclient + kGClientTagTextOff, tag_slot, sizeof(tag_slot));
                *reinterpret_cast<std::uint32_t*>(gclient + kGClientUsingTagOff) = 1u;
                if (out_direct_gc) *out_direct_gc = true;
            } else {
                cl_changed(slot);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (out_seh) *out_seh = true;
        return false;
    }
}

bool apply_bot_clantag(int slot, const std::string& raw_tag) {
    ++g_clantag_stats.calls;
    if (!g_ready) { ++g_clantag_stats.rejected; return false; }
    std::string clean_tag;
    if (!s4_clantag::sanitize_clantag(raw_tag, &clean_tag)) { ++g_clantag_stats.rejected; return false; }

    char cur_userinfo[s4_clantag::kMaxUserinfoLen] = {};
    std::uint8_t* cl = nullptr;
    bool seh = false;
    if (!seh_read_bot_userinfo(slot, cur_userinfo, static_cast<int>(sizeof(cur_userinfo)), &cl, &seh)) {
        if (seh) ++g_clantag_stats.seh_faults;
        ++g_clantag_stats.rejected;
        return false;
    }
    std::string patched_userinfo;
    if (!s4_clantag::patch_userinfo_clantag(cur_userinfo, clean_tag, &patched_userinfo)) {
        ++g_clantag_stats.rejected;
        return false;
    }
    bool direct_gc = false;
    if (!seh_commit_bot_clantag(slot, cl, patched_userinfo.c_str(), clean_tag.c_str(), &direct_gc, &seh)) {
        if (seh) ++g_clantag_stats.seh_faults;
        ++g_clantag_stats.rejected;
        return false;
    }
    ++g_clantag_stats.applied;
    if (direct_gc) ++g_clantag_stats.direct_gc;
    return true;
}

void log_clantag_summary(const char* why) {
    if (g_clantag_stats.calls == 0u && !g_clantag_stats.prologues_checked) return;
    out_fmt("s4_clantag summary why %s prologues_ok %d calls %u applied %u direct_gc %u rejected %u seh %u",
            why ? why : "-",
            g_clantag_stats.prologues_ok ? 1 : 0,
            g_clantag_stats.calls,
            g_clantag_stats.applied,
            g_clantag_stats.direct_gc,
            g_clantag_stats.rejected,
            g_clantag_stats.seh_faults);
}
#endif  // !BOTNAV_GAME_T4

}  // namespace s4glue

bool s4glue_kit_receipt(std::uint32_t tok, bool* out_has_snap, std::uint32_t* out_mask) {
    return s4glue::g_store.kit_receipt(tok, out_has_snap, out_mask);
}

void trace_s4_on_map_init(const std::string& mapname) {
#ifndef BOTNAV_GAME_T4
    s4glue::g_clantag_stats = s4glue::ClanTagStats{};
#endif
    s4glue::g_store.on_map_init(mapname);
}

void trace_s4_on_game_shutdown(int free_scripts) {
#ifndef BOTNAV_GAME_T4
    s4glue::log_clantag_summary(free_scripts ? "game-shutdown-free" : "game-shutdown");
#endif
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
    if (op == "bot_set_clantag_v1") {
        // (op, slot, tag) -> 1 on NA_BOT tag applied, 0 on rejected/human/invalid.
        const int slot = s4glue::read_int_opt(1, -1);
        const std::string tag = s4glue::read_str_opt(2);
#ifndef BOTNAV_GAME_T4
        Scr_AddInt(s4glue::apply_bot_clantag(slot, tag) ? 1 : 0);
#else
        (void)slot;
        (void)tag;
        Scr_AddInt(0);
#endif
        return true;
    }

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

#endif  // !BOTNAV_S4_CLANTAG_HELPERS_ONLY
