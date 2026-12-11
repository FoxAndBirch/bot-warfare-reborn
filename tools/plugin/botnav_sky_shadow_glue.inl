// botnav_sky_shadow_glue.inl -- Live game glue for the fail-closed .bsk1 v1 sky shadow-map loader (botnav_sky_shadow.hpp).
// Included inside botnav_plugin.cpp's anonymous namespace right AFTER botnav_btc1_glue.inl
// (botnav_sky_shadow.hpp is included at global scope).
//
// Fail-closed contract:
//   - On cb_game_init (right after trace_btc1_on_map_init): loads botnav\<mapname>.bsk1 (or
//     <bots_bsk1_dir>\<mapname>.bsk1 if override dvar is set and exists), strictly bound against
//     the already-loaded .bna header (polyg::pg_poly.f.h: bake_sha256[32], area count counts[0],
//     portal count counts[2]), .btz header (btzg::g_btz: zone_count, header_fnv, payload_fnv),
//     and .btc1 v2 header (btc1g::g_btc1: payload_fnv, low/off/vantage counts) + payload FNV-1a.
//   - Clean no-op (g_bsk1 remains empty, zero errors) when absent or mismatched.
//   - Logs exactly one status line per map-init (mirroring .btz & .btc1):
//       'bsk1 <map>: loaded [<path>] domes D holds H portals P areas A faults F'
//       'bsk1 <map>: none [<path>]'
//       'bsk1 <map>: REFUSED [<path>]: <reason>'
//   - Exposes read-only 'bsk1_status_v1' op over botnav_op_v1.

namespace bsk1g {

botskyshadow::Bsk1Store g_bsk1;
bool g_bsk1_matched = false;
std::string g_bsk1_path;

const char* error_name(botskyshadow::LoadError e) noexcept {
    using botskyshadow::LoadError;
    switch (e) {
        case LoadError::kOk: return "ok";
        case LoadError::kIoFailed: return "io failed";
        case LoadError::kTooSmall: return "file too small";
        case LoadError::kBadMagic: return "bad magic";
        case LoadError::kBadVersion: return "bad version";
        case LoadError::kNonZeroReserved: return "non-zero flags or reserved bytes";
        case LoadError::kBadBins: return "bad dome bin counts";
        case LoadError::kBadCounts: return "bad section counts";
        case LoadError::kSizeMismatch: return "file size mismatch";
        case LoadError::kBadMapname: return "bad mapname";
        case LoadError::kMapMismatch: return "mapname mismatch";
        case LoadError::kBnaShaMismatch: return "bna_bake_sha256 mismatch";
        case LoadError::kAreaCountMismatch: return "bna_area_count mismatch";
        case LoadError::kPortalCountMismatch: return "bna_portal_count mismatch";
        case LoadError::kZoneCountMismatch: return "btz_zone_count mismatch";
        case LoadError::kBtzFnvMismatch: return "btz header/payload FNV mismatch";
        case LoadError::kBtc1Mismatch: return "btc1 payload FNV or counts mismatch";
        case LoadError::kPayloadFnvMismatch: return "payload FNV-1a mismatch";
        case LoadError::kBadRecord: return "invalid section record";
    }
    return "unknown";
}

}  // namespace bsk1g

void trace_bsk1_on_map_init(const std::string& mapname) {
    using namespace bsk1g;
    g_bsk1.clear();
    g_bsk1_matched = false;
    g_bsk1_path.clear();

    if (!safe_name(mapname)) return;
    const botnav::poly::MapDataDir& mdd = map_data_dir_for(mapname);
    std::string bsk1_path = mdd.dir + mapname + ".bsk1";
    const char* dvar_dir = Dvar_GetString("bots_bsk1_dir", "");
    if (dvar_dir && dvar_dir[0] != '\0') {
        std::string dir(dvar_dir);
        for (char& c : dir) {
            if (c == '/') c = '\\';
        }
        while (!dir.empty() && dir.back() == '\\') dir.pop_back();
        if (!dir.empty()) {
            const std::string p1 = dir + "\\" + mapname + ".bsk1";
            if (GetFileAttributesA(p1.c_str()) != INVALID_FILE_ATTRIBUTES) {
                bsk1_path = p1;
            }
        }
    }
    if (GetFileAttributesA(bsk1_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        out_fmt("bsk1 %s: none [%s]", mapname.c_str(), bsk1_path.c_str());
        return;
    }
    if (!polyg::pg_loaded || !btzg::g_btz.loaded() || !btc1g::g_btc1.loaded()) {
        out_fmt("bsk1 %s: REFUSED [%s]: no paired .bna/.btz/.btc1 loaded", mapname.c_str(), bsk1_path.c_str());
        return;
    }

    botskyshadow::ExpectedBinding expect{};
    expect.check_mapname = true;
    expect.mapname = mapname;
    expect.check_bna_sha = true;
    std::memcpy(expect.bna_bake_sha256.data(), polyg::pg_poly.f.h.bake, 32u);
    expect.check_area_count = true;
    expect.bna_area_count = polyg::pg_poly.f.h.counts[0];
    expect.check_portal_count = true;
    expect.bna_portal_count = polyg::pg_poly.f.h.counts[2];
    expect.check_zone_count = true;
    expect.btz_zone_count = btzg::g_btz.zone_count();
    expect.check_btz_fnv = true;
    expect.btz_header_fnv = btzg::g_btz.header().header_fnv;
    expect.btz_payload_fnv = btzg::g_btz.header().payload_fnv;
    expect.check_btc1_bind = true;
    expect.btc1_payload_fnv = btc1g::g_btc1.payload_fnv1a();
    expect.btc1_low_count = static_cast<std::uint32_t>(btc1g::g_btc1.low_cover().size());
    expect.btc1_off_count = static_cast<std::uint32_t>(btc1g::g_btc1.off_angles().size());
    expect.btc1_vantage_count = static_cast<std::uint32_t>(btc1g::g_btc1.vantages().size());

    if (g_bsk1.load_file(bsk1_path, expect)) {
        g_bsk1_matched = true;
        g_bsk1_path = bsk1_path;
        out_fmt("bsk1 %s: loaded [%s] domes %zu holds %zu portals %zu areas %zu faults %u",
                mapname.c_str(), bsk1_path.c_str(),
                g_bsk1.domes().size(),
                g_bsk1.holds().size(),
                g_bsk1.portals().size(),
                g_bsk1.area_domes().size(),
                g_bsk1.fault_ray_count());
    } else {
        const botskyshadow::LoadError err = g_bsk1.last_error();
        g_bsk1.clear();
        g_bsk1_matched = false;
        g_bsk1_path.clear();
        out_fmt("bsk1 %s: REFUSED [%s]: %s%s", mapname.c_str(), bsk1_path.c_str(), error_name(err),
                mdd.is_usermap ? " (usermap sidecar skipped; .bna stays active)" : "");
    }
}

void trace_bsk1_on_game_shutdown(int free_scripts) {
    // Round restart (free_scripts == 0) stays on the same map; clear only on full game shutdown.
    if (free_scripts != 0) {
        bsk1g::g_bsk1.clear();
        bsk1g::g_bsk1_matched = false;
        bsk1g::g_bsk1_path.clear();
    }
}

void trace_bsk1_on_shutdown() {
    bsk1g::g_bsk1.clear();
    bsk1g::g_bsk1_matched = false;
    bsk1g::g_bsk1_path.clear();
}

bool trace_bsk1_dispatch(const std::string& op) {
    using namespace bsk1g;
    if (op == "bsk1_status_v1") {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "loaded %d map %s domes %zu holds %zu portals %zu areas %zu faults %u matched %d",
                      g_bsk1.loaded() ? 1 : 0,
                      g_bsk1.loaded() ? g_bsk1.mapname().c_str() : "-",
                      g_bsk1.domes().size(),
                      g_bsk1.holds().size(),
                      g_bsk1.portals().size(),
                      g_bsk1.area_domes().size(),
                      g_bsk1.fault_ray_count(),
                      g_bsk1_matched ? 1 : 0);
        Scr_AddString(buf);
        return true;
    }
    return false;
}
