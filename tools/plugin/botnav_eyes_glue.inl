// botnav_eyes_glue.inl -- Native Senses & Eyes live IW5 glue.
// Included inside botnav_plugin.cpp's anonymous namespace AFTER botnav_sight_glue.inl
// (botnav_eyes.hpp is included at global scope).
//
// Canonical interface (zero new adapter wrappers:
// dispatches frame_sync_v1, ev_*, eyes_* over existing botnav_op_v1 / botnav_op_v2).
//
// Mandatory Binary Safety Rules:
//   Rule #1: NEVER call G_GetPlayerViewOrigin (0x004FACA0) -- BOTH linked branches
//            call Com_Error(ERR_DROP) -> longjmp, bypassing SEH & destructors.
//            Use SEH-wrapped eye_origin_bob (0x0041C3F0, 3rd arg level.time) for
//            unlinked players; for linked players call SEH-wrapped G_DObjGetWorldTagPos
//            on linked_ent with uint16_t tag_player [0x01C8E060] and fall back to
//            eye_origin_bob on 0/fault.
//   Rule #2: Wrap G_DObjGetWorldTagPos (0x0052E3D0) in plain-C POD-only __try/__except
//            SEH (IW5 null-deref bug when dobj->skel.mat == nullptr and bone > 0),
//            checking dobj = Com_GetServerDObj(ent) != nullptr and skipping only when
//            dobj->skel.timeStamp == cur_epoch && dobj->skel.mat == nullptr (preserving
//            0x52E150 -> 0x5737D0 lazy skeleton allocation on fresh spawns).

#include "botnav_weap_optics.hpp"

namespace eyesg {

constexpr std::uintptr_t kLevelTimeAddr     = 0x01C6D980u;
constexpr std::uintptr_t kGEntitiesBase     = 0x01A66E28u;
constexpr std::uintptr_t kGEntityStride     = 0x274u;
constexpr int            kMaxWorldEnts      = 2048;
constexpr std::int32_t   kEntityNumNone     = botnav::common::kEntityNumNone;
constexpr std::uintptr_t kSkelEpochAddr     = 0x02108218u;
constexpr std::uintptr_t kTagHeadAddr       = 0x01C8DF88u;  // uint16_t scr_string_t
constexpr std::uintptr_t kTagSpine4Addr     = 0x01C8DF84u;  // uint16_t scr_string_t
constexpr std::uintptr_t kTagMainRootAddr   = 0x01C8E16Cu;  // uint16_t scr_string_t
constexpr std::uintptr_t kTagPlayerAddr     = 0x01C8E060u;  // uint16_t scr_string_t

const auto kDObjGetWorldTagPos =
    reinterpret_cast<int(__cdecl*)(void*, std::uint32_t, float*)>(0x0052E3D0);
const auto kComGetServerDObj =
    reinterpret_cast<void*(__cdecl*)(void*)>(0x00556A70);
const auto kSLFindString =
    reinterpret_cast<std::uint16_t(__cdecl*)(const char*)>(0x00564560);
const auto kEyeOriginBob =
    reinterpret_cast<void(__cdecl*)(const void*, float*, int)>(0x0041C3F0);

botnav::eyes::EyesEngine g_eyes;
std::uint16_t g_tag_spineupper = 0;
bool g_tag_spineupper_resolved = false;
bool g_orient_split_on = false;  // v3 Step 2: mirrors bots_native_body == 1 (leaves legacy GSC unchanged)
bool g_dmg_track_inited = false;
std::int32_t g_last_dmg_ms[botnav::eyes::kMaxEnts] = {};
bool g_last_dmg_rear[botnav::eyes::kMaxEnts] = {};
bool g_remote_or_linked[botnav::eyes::kMaxEnts] = {};
bool g_on_ground[botnav::eyes::kMaxEnts] = {};
// Track 1A.7: per-frame cached weapoptics from frame_sync_v1 for body_goal_v2 reuse (0 duplicate SEH reads).
weapoptics::LiveOpticOut g_frame_optics[botnav::eyes::kMaxEnts] = {};
std::uint32_t g_frame_optics_wid[botnav::eyes::kMaxEnts] = {};
bool g_frame_optics_alt[botnav::eyes::kMaxEnts] = {};
bool g_frame_optics_valid[botnav::eyes::kMaxEnts] = {};
long g_seh_faults = 0;

void reset_dmg_track_all() {
    for (int i = 0; i < botnav::eyes::kMaxEnts; ++i) {
        g_last_dmg_ms[i] = -100000;
        g_last_dmg_rear[i] = false;
        g_remote_or_linked[i] = false;
        g_on_ground[i] = true;
        g_frame_optics_valid[i] = false;
    }
    g_dmg_track_inited = true;
}

void reset_dmg_track_slot(int ent) {
    if (ent < 0 || ent >= botnav::eyes::kMaxEnts) return;
    g_last_dmg_ms[ent] = -100000;
    g_last_dmg_rear[ent] = false;
    g_remote_or_linked[ent] = false;
    g_on_ground[ent] = true;
    g_frame_optics_valid[ent] = false;
}

// --------------------------------------------------------------- POD-only SEH wrappers
bool seh_read_u16(std::uintptr_t addr, std::uint16_t* out) {
    __try {
        *out = *reinterpret_cast<const std::uint16_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out = 0;
        return false;
    }
}

bool seh_find_string(const char* name, std::uint16_t* out_tag) {
    if (!name || !name[0]) { *out_tag = 0; return false; }
    __try {
        *out_tag = kSLFindString(name);
        return *out_tag != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out_tag = 0;
        return false;
    }
}

bool seh_get_world_tag_pos(int entnum, std::uint32_t tag, float out_pos[3]) {
    if (entnum < 0 || entnum >= kMaxWorldEnts || tag == 0u) return false;
    __try {
        auto* ent = reinterpret_cast<unsigned char*>(
            kGEntitiesBase + static_cast<std::uintptr_t>(entnum) * kGEntityStride);
        if (ent[0x103u] == 0u) return false;  // r.inuse
        void* dobj = kComGetServerDObj(ent);
        if (!dobj) return false;
        // Skip only if skel pool already failed for this dobj on the current epoch
        // (0x52E150 -> 0x5737D0 lazily allocates dobj+0x78 when epoch mismatches).
        const int cur_epoch = *reinterpret_cast<const volatile int*>(kSkelEpochAddr);
        const int dobj_epoch = *reinterpret_cast<const int*>(static_cast<const unsigned char*>(dobj) + 0x74u);
        void* const skel_mat = *reinterpret_cast<void* const*>(static_cast<const unsigned char*>(dobj) + 0x78u);
        if (dobj_epoch == cur_epoch && skel_mat == nullptr) return false;

        float tmp[3] = {0.0f, 0.0f, 0.0f};
        const int ok = kDObjGetWorldTagPos(ent, tag, tmp);
        if (ok == 0) return false;
        if (!(tmp[0] == tmp[0] && tmp[1] == tmp[1] && tmp[2] == tmp[2])) return false;
        out_pos[0] = tmp[0];
        out_pos[1] = tmp[1];
        out_pos[2] = tmp[2];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
}

bool seh_eye_origin_bob(const void* ps, int lvl_time, float out_pos[3]) {
    __try {
        float tmp[3] = {0.0f, 0.0f, 0.0f};
        kEyeOriginBob(ps, tmp, lvl_time);
        if (!(tmp[0] == tmp[0] && tmp[1] == tmp[1] && tmp[2] == tmp[2])) return false;
        out_pos[0] = tmp[0];
        out_pos[1] = tmp[1];
        out_pos[2] = tmp[2];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        return false;
    }
}

bool seh_read_player_snap(int entnum, int lvl_time, botnav::eyes::PlayerSnap* out) {
    *out = botnav::eyes::PlayerSnap{};
    if (entnum < 0 || entnum >= botnav::eyes::kMaxEnts) return false;
    g_remote_or_linked[entnum] = false;
    g_on_ground[entnum] = true;
    g_frame_optics_valid[entnum] = false;
    std::uintptr_t snap_cl = 0u;
    bool ok = false;
    __try {
        const std::uintptr_t ent = kGEntitiesBase + static_cast<std::uintptr_t>(entnum) * kGEntityStride;
        const std::uint8_t inuse = *reinterpret_cast<const std::uint8_t*>(ent + 0x103u);
        if (inuse == 0u) return true;
        const std::uintptr_t cl = *reinterpret_cast<const std::uintptr_t*>(ent + 0x158u);
        if (cl == 0u) return true;
        const std::int32_t connected = *reinterpret_cast<const std::int32_t*>(cl + 0x3338u);
        if (connected != 2) return true;
        snap_cl = cl;

        out->active = true;
        out->entnum = entnum;
        out->health = *reinterpret_cast<const std::int32_t*>(ent + 0x19Cu);
        out->session_state = *reinterpret_cast<const std::int32_t*>(cl + 0x330Cu);
        out->team = *reinterpret_cast<const std::int32_t*>(cl + 0x33D0u);
        out->alive = (out->session_state == 0) && (out->health > 0);
        out->pm_flags = *reinterpret_cast<const std::uint32_t*>(cl + 0x0Cu);
        g_on_ground[entnum] = (*reinterpret_cast<const std::int32_t*>(cl + 0x6Cu) != kEntityNumNone);

        const float* orig = reinterpret_cast<const float*>(cl + 0x1Cu);
        const float* vel  = reinterpret_cast<const float*>(cl + 0x28u);
        const float* ang  = reinterpret_cast<const float*>(cl + 0x158u);
        out->origin = botnav::eyes::Vec3f{orig[0], orig[1], orig[2]};
        out->velocity = botnav::eyes::Vec3f{vel[0], vel[1], vel[2]};
        out->viewangles = botnav::eyes::Vec3f{ang[0], ang[1], ang[2]};
        out->view_height = *reinterpret_cast<const float*>(cl + 0x168u);

        out->weapon_id = *reinterpret_cast<const std::uint32_t*>(cl + 0x370u);
        out->weap_flags = *reinterpret_cast<const std::uint32_t*>(cl + 0x374u);
        out->ads_frac = *reinterpret_cast<const float*>(cl + 0x378u);
        out->perks0 = *reinterpret_cast<const std::uint32_t*>(cl + 0x4ECu);
        out->perks1 = *reinterpret_cast<const std::uint32_t*>(cl + 0x4F0u);
        out->has_coldblooded = (out->perks1 & 0x10u) != 0u;
        out->has_blindeye    = (out->perks1 & 0x20u) != 0u;
        out->has_empimmune   = (out->perks1 & 0x2000u) != 0u;

        // Mandatory Safety Rule #1: NEVER call G_GetPlayerViewOrigin (0x4FACA0).
        const int pm_type = *reinterpret_cast<const std::int32_t*>(cl + 0x04u);
        const bool view_link = (*reinterpret_cast<const std::uint8_t*>(cl + 0x14u) & 4u) != 0u;
        const bool ent_link  = (*reinterpret_cast<const std::uint32_t*>(cl + 0xF8u) & 0x3800u) != 0u;
        g_remote_or_linked[entnum] = botnav::hal::GameTraits::is_dead_or_spectator_pm(pm_type) || view_link || ent_link;
        float eye_out[3] = {0.0f, 0.0f, 0.0f};
        bool got_eye = false;
        if (view_link || ent_link) {
            const std::int32_t link_idx = view_link
                ? *reinterpret_cast<const std::int32_t*>(cl + 0x1D8u)
                : *reinterpret_cast<const std::int32_t*>(cl + 0x1BCu);
            std::uint16_t tag_player = 0;
            if (link_idx >= 0 && link_idx < kMaxWorldEnts && seh_read_u16(kTagPlayerAddr, &tag_player) && tag_player != 0) {
                got_eye = seh_get_world_tag_pos(link_idx, tag_player, eye_out);
            }
        }
        if (!got_eye) {
            got_eye = seh_eye_origin_bob(reinterpret_cast<const void*>(cl), lvl_time, eye_out);
        }
        if (got_eye) {
            out->eye = botnav::eyes::Vec3f{eye_out[0], eye_out[1], eye_out[2]};
        } else {
            const float z_eye = (out->view_height > 8.0f) ? (out->origin.z + out->view_height) : (out->origin.z + 8.0f);
            out->eye = botnav::eyes::Vec3f{out->origin.x, out->origin.y, z_eye};
        }
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedIncrement(&g_seh_faults);
        *out = botnav::eyes::PlayerSnap{};
        return false;
    }
    if (ok && out->active && out->alive && (out->weapon_id & 0xFFu) != 0u) {
        // v3 Step 2: pure SEH-guarded SSE2 POD optic resolver (0x430130/0x4365C0/0x434C10/0x42FB40)
        const bool is_alt = (out->weap_flags & 0x8000u) != 0u;
        const auto opt = weapoptics::resolve_live(snap_cl, out->weapon_id, is_alt, &g_seh_faults, true);
        out->ads_zoom_fov_deg = opt.ads_zoom_fov_deg;
        out->ads_overlay_reticle = opt.ads_overlay_reticle;
        out->ads_lens_half_deg = opt.ads_lens_half_deg;
        out->is_silenced = opt.is_silenced;
        g_frame_optics[entnum] = opt;
        g_frame_optics_wid[entnum] = out->weapon_id;
        g_frame_optics_alt[entnum] = is_alt;
        g_frame_optics_valid[entnum] = true;
        if (opt.newly_logged) {
            out_fmt("optics seen wid %08x alt %d weap %s can_ads %d raw %.1f fov %.1f ovl %u lens %.1f vz %d",
                    out->weapon_id, is_alt ? 1 : 0, opt.weap_name[0] ? opt.weap_name : "-",
                    opt.can_ads ? 1 : 0, opt.raw_ads_fov_deg, opt.ads_zoom_fov_deg,
                    static_cast<unsigned>(opt.ads_overlay_reticle), opt.ads_lens_half_deg,
                    static_cast<int>(opt.varzoom_stage));
        }
    }
    return ok;
}

// --------------------------------------------------------------- Callbacks for EyesEngine
std::uint16_t resolve_spineupper_tag() {
    if (!g_tag_spineupper_resolved) {
        g_tag_spineupper_resolved = true;
        std::uint16_t t = 0;
        if (seh_find_string("j_spineupper", &t) && t != 0) {
            g_tag_spineupper = t;
        } else {
            seh_read_u16(kTagSpine4Addr, &g_tag_spineupper);
        }
    }
    return g_tag_spineupper;
}

bool cb_fetch_bones(int target_ent, botnav::eyes::Vec3f out_bones[botnav::eyes::kNumCoreBones], void*) {
    if (target_ent < 0 || target_ent >= botnav::eyes::kMaxEnts) return false;
    const auto& snap = g_eyes.snap(target_ent);
    if (!snap.active || !snap.alive) return false;

    botnav::eyes::Vec3f fb[botnav::eyes::kNumCoreBones]{};
    botnav::eyes::fallback_bones_from_snap(snap, fb);

    std::uint16_t tags[botnav::eyes::kNumCoreBones] = {};
    tags[botnav::eyes::kBoneSpineUpper] = resolve_spineupper_tag();
    seh_read_u16(kTagHeadAddr, &tags[botnav::eyes::kBoneHead]);
    seh_read_u16(kTagMainRootAddr, &tags[botnav::eyes::kBoneMainRoot]);

    bool any_ok = false;
    for (int i = 0; i < botnav::eyes::kNumCoreBones; ++i) {
        float pos[3] = {0.0f, 0.0f, 0.0f};
        if (tags[i] != 0 && seh_get_world_tag_pos(target_ent, tags[i], pos)) {
            out_bones[i] = botnav::eyes::Vec3f{pos[0], pos[1], pos[2]};
            any_ok = true;
        } else {
            out_bones[i] = fb[i];
        }
    }
    return any_ok;
}

botnav::eyes::RayQuality cb_engine_ray(const botnav::eyes::Vec3f& a, const botnav::eyes::Vec3f& b,
                                       int ignore_ent, void*) {
    const Vec3 va{a.x, a.y, a.z};
    const Vec3 vb{b.x, b.y, b.z};
    const int ign = (ignore_ent >= 0 && ignore_ent <= sightg::kNoEntity) ? ignore_ent : sightg::kNoEntity;
    const auto to_probe = [](const sightg::Bullet& bt, bool check_clear) noexcept -> botnav::eyes::FoliageRayProbe {
        botnav::eyes::FoliageRayProbe p{};
        p.fraction = bt.fraction;
        p.contents = bt.contents;
        p.start_solid = bt.start_solid;
        p.all_solid = bt.all_solid;
        p.fault = (bt.surface != nullptr && std::strcmp(bt.surface, "fault") == 0);
        p.clear = check_clear ? sightg::clear(bt) : true;
        return p;
    };
    return botnav::eyes::resolve_foliage_sight_ray(
        [&]() { return sightg::sight(va, vb, ign, sightg::kSightNoFoliageMask); },
        [&]() { return to_probe(sightg::bullet(va, vb, ign, sightg::kBulletFoliageMask), false); },
        [&]() {
            std::uint32_t skipped_contents = 0u;
            return to_probe(
                sightg::bullet_skip(va, vb, ign, sightg::kBulletMask, sightg::kSkipContents, &skipped_contents),
                true);
        },
        [&]() { return to_probe(sightg::bullet(va, vb, ign, sightg::kFoliageProbeMask), false); },
        static_cast<std::uint32_t>(sightg::kContentsFoliage));
}

bool do_frame_sync(std::uint32_t flags) {
    if (!g_dmg_track_inited) reset_dmg_track_all();
    const std::int32_t now = level_time();
    const char* nb = Dvar_GetString("bots_native_body", "0");
    g_orient_split_on = (nb != nullptr && std::strcmp(nb, "1") == 0);
    const char* pb_s = Dvar_GetString("bots_smoke_pb_dist", "0");
    float pb_dist = 0.0f;
    if (pb_s && pb_s[0]) {
        char* end = nullptr;
        const float parsed = std::strtof(pb_s, &end);
        if (end != pb_s && std::isfinite(parsed)) pb_dist = parsed;
    }
    g_eyes.set_smoke_point_blank_dist(pb_dist);
    if (g_eyes.is_frame_synced(now)) {
        // Still refresh flags in case prematch_done/game_ended flipped mid-frame.
        std::array<botnav::eyes::PlayerSnap, botnav::eyes::kMaxEnts> dummy{};
        return g_eyes.begin_frame_sync(now, flags, dummy);
    }
    static std::array<botnav::eyes::PlayerSnap, botnav::eyes::kMaxEnts> snaps{};
    snaps.fill(botnav::eyes::PlayerSnap{});
    for (int i = 0; i < botnav::eyes::kMaxEnts; ++i) {
        seh_read_player_snap(i, now, &snaps[i]);
    }
    g_eyes.mutable_stats().seh_faults =
        static_cast<std::uint64_t>(g_seh_faults) + static_cast<std::uint64_t>(sightg::s_seh_faults);
    return g_eyes.begin_frame_sync(now, flags, snaps);
}

int opt_int(unsigned idx, int def) {
    if (!arg_given(idx)) return def;
    const auto t = arg_type(idx);
    if (t == kTypeInt) return Scr_GetInt(idx);
    if (t == kTypeFloat) return static_cast<int>(Scr_GetFloat(idx));
    return def;
}

float opt_flt(unsigned idx, float def) {
    if (!arg_given(idx)) return def;
    const auto t = arg_type(idx);
    if (t == kTypeFloat || t == kTypeInt) return Scr_GetFloat(idx);
    return def;
}

std::string opt_str(unsigned idx) {
    if (!arg_given(idx) || arg_type(idx) != kTypeString) return std::string();
    const char* s = Scr_GetString(idx);
    return s ? std::string(s, strnlen(s, 256)) : std::string();
}

void add_v3f(const botnav::eyes::Vec3f& p) {
    const float v[3] = {p.x, p.y, p.z};
    Scr_AddVector(v);
}

}  // namespace eyesg

void emit_eyes_summary(const char* why) {
    using namespace eyesg;
    const auto& st = g_eyes.stats();
    out_fmt("eyes summary why %s syncs %llu ticks %llu rays %llu obb_count %zu smoke_blocks %llu "
            "foliage_degrades %llu obb_blocks %llu obb_degrades %llu kill_tails %llu kill_cancels %llu "
            "seh_faults %llu us_total %lld us_worst %lld",
            why ? why : "-",
            static_cast<unsigned long long>(st.syncs),
            static_cast<unsigned long long>(st.ticks),
            static_cast<unsigned long long>(st.rays),
            g_eyes.obb_count(),
            static_cast<unsigned long long>(st.smoke_blocks),
            static_cast<unsigned long long>(st.foliage_degrades),
            static_cast<unsigned long long>(st.obb_blocks),
            static_cast<unsigned long long>(st.obb_degrades),
            static_cast<unsigned long long>(st.kill_tails_armed),
            static_cast<unsigned long long>(st.kill_tails_cancelled),
            static_cast<unsigned long long>(g_seh_faults) + static_cast<unsigned long long>(sightg::s_seh_faults),
            static_cast<long long>(st.us_total),
            static_cast<long long>(st.us_worst));
}

void trace_eyes_on_map_init(const std::string& mapname) {
    using namespace eyesg;
    emit_eyes_summary("map-init");
    g_eyes.on_map_init(mapname);
    weapoptics::reset_cache();
    reset_dmg_track_all();
    g_tag_spineupper = 0;
    g_tag_spineupper_resolved = false;
    g_seh_faults = 0;

    if (!safe_name(mapname)) return;
    const botnav::poly::MapDataDir& mdd = map_data_dir_for(mapname);
    const std::string bvo_path = mdd.dir + mapname + ".bvo1";
    if (GetFileAttributesA(bvo_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        out_fmt("eyes bvo1 %s: none [%s]", mapname.c_str(), bvo_path.c_str());
        return;
    }
    std::string err;
    if (g_eyes.load_bvo1_file(bvo_path, mapname, &err)) {
        out_fmt("eyes bvo1 %s: loaded [%s] obbs %zu tag %08x",
                mapname.c_str(), bvo_path.c_str(), g_eyes.obb_count(), g_eyes.obb_source_tag());
    } else {
        out_fmt("eyes bvo1 %s: REFUSED [%s]: %s%s", mapname.c_str(), bvo_path.c_str(), err.c_str(),
                mdd.is_usermap ? " (usermap sidecar skipped; .bna stays active)" : "");
    }
}

void trace_eyes_on_player_reset(unsigned int client_num) {
    if (client_num < static_cast<unsigned int>(botnav::eyes::kMaxEnts)) {
        eyesg::g_eyes.on_player_reset(static_cast<int>(client_num));
        eyesg::reset_dmg_track_slot(static_cast<int>(client_num));
    }
}

void trace_eyes_on_game_shutdown(int free_scripts) {
    if (free_scripts == 0) {
        emit_eyes_summary("round-restart");
        eyesg::g_eyes.on_round(2);
        eyesg::reset_dmg_track_all();
    } else {
        emit_eyes_summary("game-shutdown");
        eyesg::g_eyes.on_shutdown();
        weapoptics::reset_cache();
        eyesg::reset_dmg_track_all();
        eyesg::g_tag_spineupper = 0;
        eyesg::g_tag_spineupper_resolved = false;
        eyesg::g_seh_faults = 0;
    }
}

void trace_eyes_on_shutdown() {
    if (eyesg::g_eyes.stats().syncs > 0 || eyesg::g_eyes.stats().ticks > 0 ||
        eyesg::g_eyes.stats().rays > 0 || eyesg::g_seh_faults > 0) {
        emit_eyes_summary("plugin-shutdown");
    }
    eyesg::g_eyes.on_shutdown();
    weapoptics::reset_cache();
    eyesg::reset_dmg_track_all();
    eyesg::g_tag_spineupper = 0;
    eyesg::g_tag_spineupper_resolved = false;
    eyesg::g_seh_faults = 0;
}

bool trace_eyes_dispatch(botnav::opcodes::BotOp op) {
    using namespace eyesg;
    using botnav::opcodes::BotOp;

    if (op == BotOp::kFrameSyncV1) {
        const auto flags = static_cast<std::uint32_t>(opt_int(1, 0));
        const long long t0 = micros();
        const bool ok = do_frame_sync(flags);
        const long long us = micros() - t0;
        g_eyes.mutable_stats().us_total += us;
        if (us > g_eyes.mutable_stats().us_worst) g_eyes.mutable_stats().us_worst = us;
        frame_cost_add(us);
        if (ok) {
            const std::int32_t now_sync = level_time();
            fmglue::resolve_for_frame(now_sync);
            trace_belief_on_frame_sync(now_sync, flags);
            trace_body_on_frame_sync(now_sync, flags);
            trace_brain_on_frame_sync(now_sync, flags);
            trace_jump_bench_on_frame_sync(now_sync, flags);
        }
        Scr_AddInt(ok ? 1 : 0);
        return true;
    }

    if (op == BotOp::kEvRoundV1) {
        const int kind = opt_int(1, 0);
        g_eyes.on_round(kind);
        reset_dmg_track_all();
        trace_belief_on_round(kind);
        trace_body_on_round(kind);
        trace_brain_on_round(kind);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEvSpawnV1) {
        const int ent = opt_int(1, -1);
        const int life_id = opt_int(2, 0);
        const int spawn_seq = opt_int(3, 0);
        g_eyes.on_spawn(ent, life_id, spawn_seq);
        reset_dmg_track_slot(ent);
        trace_belief_on_spawn(ent, level_time());
        trace_body_on_spawn(ent, level_time());
        trace_brain_on_spawn(ent, level_time());
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEvDamageV2) {
        // (op, victim, attacker, dmg, mod_str, hit_dir_vec3 [, sWeapon_str [, hit_blast_shield_int]])
        const int victim = opt_int(1, -1);
        const int attacker = opt_int(2, -1);
        const int dmg = opt_int(3, 0);
        const std::string mod = opt_str(4);
        botnav::eyes::Vec3f dir{};
        if (arg_given(5) && arg_type(5) == kTypeVector) {
            Vec3 v{};
            if (arg_vec("ev_damage_v2", 5, &v)) dir = botnav::eyes::Vec3f{v.x, v.y, v.z};
        }
        const std::string s_weapon = arg_given(6) ? opt_str(6) : std::string{};
        const bool hit_blast_shield = arg_given(7) ? (opt_int(7, 0) != 0) : false;
        const std::int32_t now = level_time();
        bool hit_off_axis = false;
        if (victim >= 0 && victim < botnav::eyes::kMaxEnts && dmg > 0) {
            g_last_dmg_ms[victim] = now;
            bool rear = false;
            const auto& vs = g_eyes.snap(victim);
            if (vs.active) {
                float dx = 0.0f, dy = 0.0f;
                bool have = false;
                if (attacker >= 0 && attacker < botnav::eyes::kMaxEnts && attacker != victim) {
                    const auto& as = g_eyes.snap(attacker);
                    if (as.active) {
                        dx = as.origin.x - vs.origin.x;
                        dy = as.origin.y - vs.origin.y;
                        have = (dx * dx + dy * dy > 1.0f);
                    }
                }
                if (!have && (dir.x * dir.x + dir.y * dir.y > 1e-4f)) {
                    // Callback_PlayerDamage vDir travels attacker -> victim; negate for victim -> attacker.
                    dx = -dir.x;
                    dy = -dir.y;
                    have = true;
                }
                if (have) {
                    const float inv = 1.0f / std::sqrt(dx * dx + dy * dy);
                    const float yaw_rad = vs.viewangles.y * 0.0174532925f;
                    const float dot = (dx * inv) * std::cos(yaw_rad) + (dy * inv) * std::sin(yaw_rad);
                    rear = (dot < -0.25f);
                    hit_off_axis = (dot <= 0.42261826f);  // >= 65 deg off view yaw
                }
            }
            g_last_dmg_rear[victim] = rear;
        }
        g_eyes.on_damage(victim, attacker, dmg, mod, dir, now);
        trace_belief_on_damage(victim, now);
        trace_body_on_damage(victim, attacker, dmg, mod, dir, now);
        trace_brain_on_damage(victim, attacker, dmg, now, dir, hit_off_axis);
        if (attacker >= 0 && attacker != victim && dmg > 0 && !s_weapon.empty()) {
            on_ordnance_hitmarker_hook(attacker, victim, s_weapon.c_str(), hit_blast_shield, now);
        }
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEvDeathV2) {
        // (op, victim, attacker, mod_str, weapon_str)
        const int victim = opt_int(1, -1);
        const int attacker = opt_int(2, -1);
        const std::string mod = opt_str(3);
        const std::string weap = opt_str(4);
        const std::int32_t now = level_time();
        reset_dmg_track_slot(victim);
        trace_belief_on_death(victim, attacker, now);
        trace_body_on_death(victim, attacker, mod, now);
        trace_brain_on_death(victim, attacker, mod, weap, now);
        g_eyes.on_death(victim, attacker, mod, weap, now);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEvSmokeV1) {
        // (op, origin_vec3, start_time_ms, radius_f [, duration_ms [, visual_only_01]])
        Vec3 v{};
        if (!arg_vec("ev_smoke_v1", 1, &v)) { Scr_AddInt(0); return true; }
        const std::int32_t start_ms = opt_int(2, level_time());
        const float radius = opt_flt(3, 255.0f);
        std::int32_t duration_ms = opt_int(4, botnav::eyes::kDefaultSmokeDurationMs);
        if (duration_ms <= 0) duration_ms = botnav::eyes::kDefaultSmokeDurationMs;
        const bool visual_only = (opt_int(5, 0) != 0);
        const botnav::eyes::Vec3f orig{v.x, v.y, v.z};
        g_eyes.add_smoke(orig, start_ms, radius, duration_ms);
        trace_belief_on_smoke(orig, start_ms, radius, duration_ms);
        if (!visual_only) {
            trace_brain_on_smoke(orig, start_ms, radius);
        }
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEyesFireV1) {
        // (op, shooter_ent, target_ent)
        const int shooter = opt_int(1, -1);
        const int target = opt_int(2, -1);
        const std::int32_t now = level_time();
        g_eyes.on_fire(shooter, target, now);
        trace_body_on_fire(shooter, now);
        trace_belief_on_fire(shooter, now);
        trace_near_miss_on_fire(shooter, now);
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEyesClearV1) {
        g_eyes.clear_bot(opt_int(1, -1));
        Scr_AddInt(1);
        return true;
    }

    if (op == BotOp::kEyesRayV2) {
        // (op, target_ent, eye_vec3, bone_str_or_idx, ignore_ent, flags) -> [1, pt_vec3, degraded_01] | 0
        const int target_ent = opt_int(1, -1);
        Vec3 eye_v{};
        if (target_ent < 0 || target_ent >= botnav::eyes::kMaxEnts || !arg_vec("eyes_ray_v2", 2, &eye_v)) {
            Scr_AddInt(0);
            return true;
        }
        const int ignore_ent = opt_int(4, sightg::kNoEntity);
        const auto rflags = static_cast<std::uint32_t>(opt_int(5, 0));

        // Resolve target bone world point under SEH (supports string bone name OR int 0..2).
        std::uint16_t tag = 0;
        int fallback_idx = botnav::eyes::kBoneSpineUpper;
        if (arg_given(3) && arg_type(3) == kTypeString) {
            const std::string bname = opt_str(3);
            if (bname == "j_spineupper") {
                tag = resolve_spineupper_tag();
                fallback_idx = botnav::eyes::kBoneSpineUpper;
            } else if (bname == "j_head") {
                seh_read_u16(kTagHeadAddr, &tag);
                fallback_idx = botnav::eyes::kBoneHead;
            } else if (bname == "j_mainroot") {
                seh_read_u16(kTagMainRootAddr, &tag);
                fallback_idx = botnav::eyes::kBoneMainRoot;
            } else if (bname == "j_spine4") {
                seh_read_u16(kTagSpine4Addr, &tag);
                fallback_idx = botnav::eyes::kBoneSpineUpper;
            } else {
                seh_find_string(bname.c_str(), &tag);
            }
        } else {
            const int bidx = opt_int(3, 0);
            if (bidx == botnav::eyes::kBoneHead) {
                seh_read_u16(kTagHeadAddr, &tag);
                fallback_idx = botnav::eyes::kBoneHead;
            } else if (bidx == botnav::eyes::kBoneMainRoot) {
                seh_read_u16(kTagMainRootAddr, &tag);
                fallback_idx = botnav::eyes::kBoneMainRoot;
            } else {
                tag = resolve_spineupper_tag();
                fallback_idx = botnav::eyes::kBoneSpineUpper;
            }
        }

        float pt_arr[3] = {0.0f, 0.0f, 0.0f};
        botnav::eyes::Vec3f pt{};
        if (tag != 0 && seh_get_world_tag_pos(target_ent, tag, pt_arr)) {
            pt = botnav::eyes::Vec3f{pt_arr[0], pt_arr[1], pt_arr[2]};
        } else {
            const auto& snap = g_eyes.snap(target_ent);
            if (!snap.active || !snap.alive) { Scr_AddInt(0); return true; }
            botnav::eyes::Vec3f fb[botnav::eyes::kNumCoreBones]{};
            botnav::eyes::fallback_bones_from_snap(snap, fb);
            pt = fb[fallback_idx];
        }

        botnav::eyes::TraceCallbacks cb{};
        cb.fetch_bones = cb_fetch_bones;
        cb.engine_ray = cb_engine_ray;
        const bool veg_gate = (rflags & botnav::eyes::kRayVegGate) != 0u;
        const bool thermal_ok = (rflags & botnav::eyes::kRayThermalOk) != 0u;
        const bool skip_smoke = (rflags & botnav::eyes::kRaySkipSmoke) != 0u;

        const auto rq = g_eyes.eval_ray(
            botnav::eyes::Vec3f{eye_v.x, eye_v.y, eye_v.z}, pt,
            ignore_ent, target_ent, level_time(), veg_gate, thermal_ok, skip_smoke, cb);
        if (rq == botnav::eyes::RayQuality::Blocked) {
            Scr_AddInt(0);
            return true;
        }
        Scr_MakeArray();
        Scr_AddInt(1);                                               Scr_AddArray();
        add_v3f(pt);                                                 Scr_AddArray();
        Scr_AddInt(rq == botnav::eyes::RayQuality::Degraded ? 1 : 0); Scr_AddArray();
        return true;
    }

    if (op == BotOp::kEyesTickV2) {
        // (op, bot_ent, fov_cos, dist_start, dist_max, init_react_ms, remember_ms,
        //  skill_band, flags, now_ms [, near_r, near_dot, react_pct, near_share,
        //  knife_dist_sq, contact_gone_ms])
        const long long t0 = micros();
        botnav::eyes::TickParams p{};
        p.bot_ent        = opt_int(1, -1);
        p.fov_cos        = opt_flt(2, 0.5f);
        p.dist_start     = opt_flt(3, 1000.0f);
        p.dist_max       = opt_flt(4, 3500.0f);
        p.init_react_ms  = opt_int(5, 250);
        p.remember_ms    = opt_int(6, 4000);
        p.skill_band     = opt_int(7, 2);
        p.flags          = static_cast<std::uint32_t>(opt_int(8, 0));
        if (g_orient_split_on) {
            p.flags |= botnav::eyes::kTickOrientSplit;
        }
        p.now_ms         = opt_int(9, level_time());
        p.near_r         = opt_flt(10, 400.0f);
        p.near_dot       = opt_flt(11, -0.35f);
        p.react_pct      = opt_int(12, 50);
        p.near_share     = opt_int(13, 100);
        p.knife_dist_sq  = opt_flt(14, 16384.0f);
        p.contact_gone_ms = opt_int(15, 1000);
        trace_skill_sheet_fill_eyes(p);
        if (trace_brain_living_rework_on()) {
            trace_brain_eyes_priority(p.bot_ent, p.now_ms, &p.nemesis_ent, &p.nemesis_tier, &p.streaker_ent);
            p.eff_fire_range_sq = trace_body_eff_fire_range_sq(p.bot_ent);
        }

        botnav::eyes::TraceCallbacks cb{};
        cb.fetch_bones = cb_fetch_bones;
        cb.engine_ray = cb_engine_ray;

        const auto res = g_eyes.tick_bot(p, cb);
        const long long us = micros() - t0;
        g_eyes.mutable_stats().us_total += us;
        if (us > g_eyes.mutable_stats().us_worst) g_eyes.mutable_stats().us_worst = us;
        frame_cost_add(us);
        g_eyes.mutable_stats().seh_faults =
            static_cast<std::uint64_t>(g_seh_faults) + static_cast<std::uint64_t>(sightg::s_seh_faults);
        const long long t_after = g_frame_cost_on ? micros() : 0;
        trace_near_miss_set_react(p.bot_ent, p.init_react_ms);
        trace_belief_on_eyes_tick(p.bot_ent, p.fov_cos, p.flags, p.now_ms, res);
        trace_body_on_eyes_tick(p.bot_ent, p.now_ms, res);
        if (g_frame_cost_on) frame_cost_add(micros() - t_after);

        // _bot_episode.gsc discards the return value
        // of eyes_tick_v2, so returning a single status int cuts ~360 discarded GSC arrays/sec down to zero.
        Scr_AddInt(res.ok ? 1 : 0);
        return true;
    }

    if (op == BotOp::kEyesStatusV1) {
        const auto& st = g_eyes.stats();
        char buf[320];
        std::snprintf(buf, sizeof(buf),
                      "syncs %llu ticks %llu rays %llu obbs %zu smokes %d smoke_blk %llu fol_deg %llu "
                      "obb_blk %llu obb_deg %llu ktails %llu kcancel %llu seh %llu us %lld worst %lld",
                      static_cast<unsigned long long>(st.syncs),
                      static_cast<unsigned long long>(st.ticks),
                      static_cast<unsigned long long>(st.rays),
                      g_eyes.obb_count(),
                      g_eyes.active_smoke_count(level_time()),
                      static_cast<unsigned long long>(st.smoke_blocks),
                      static_cast<unsigned long long>(st.foliage_degrades),
                      static_cast<unsigned long long>(st.obb_blocks),
                      static_cast<unsigned long long>(st.obb_degrades),
                      static_cast<unsigned long long>(st.kill_tails_armed),
                      static_cast<unsigned long long>(st.kill_tails_cancelled),
                      static_cast<unsigned long long>(g_seh_faults + sightg::s_seh_faults),
                      static_cast<long long>(st.us_total),
                      static_cast<long long>(st.us_worst));
        Scr_AddString(buf);
        return true;
    }

    return false;
}
