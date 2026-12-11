// botnav_btc1_glue.inl -- Live game glue for the fail-closed .btc1 tactical sidecar loader (botnav_btc1.hpp).
// Included inside botnav_plugin.cpp's anonymous namespace right AFTER botnav_btz_glue.inl
// (botnav_btc1.hpp is included at global scope).
//
// Fail-closed contract:
//   - On cb_game_init (right after trace_btz_on_map_init): loads botnav\<mapname>.btc1 (or
//     <bots_btc1_dir>\<mapname>.btc1 if override dvar is set and exists), strictly bound against
//     the already-loaded .bna header (polyg::pg_poly.f.h: bake_sha256[32], portal count counts[2])
//     and .btz header (btzg::g_btz: zone_count, header_fnv, payload_fnv) + payload FNV-1a.
//   - Clean no-op (g_btc1 remains empty, zero errors) when absent or mismatched.
//   - Logs exactly one status line per map-init (mirroring .btz):
//       'btc1 <map>: loaded [<path>] low L portals P off O'
//       'btc1 <map>: none [<path>]'
//       'btc1 <map>: REFUSED [<path>]: <reason>'
//   - Exposes read-only 'btc1_status_v1' op over botnav_op_v1.

namespace btc1g {

botbtc1::Btc1Store g_btc1;
bool g_btc1_matched = false;
std::string g_btc1_path;

const char* error_name(botbtc1::LoadError e) noexcept {
    using botbtc1::LoadError;
    switch (e) {
        case LoadError::kOk: return "ok";
        case LoadError::kIoFailed: return "io failed";
        case LoadError::kTooSmall: return "file too small";
        case LoadError::kBadMagic: return "bad magic";
        case LoadError::kBadVersion: return "bad version";
        case LoadError::kNonZeroReserved: return "non-zero flags or reserved bytes";
        case LoadError::kBadCounts: return "bad section counts";
        case LoadError::kSizeMismatch: return "file size mismatch";
        case LoadError::kBadMapname: return "bad mapname";
        case LoadError::kMapMismatch: return "mapname mismatch";
        case LoadError::kBnaShaMismatch: return "bna_bake_sha256 mismatch";
        case LoadError::kZoneCountMismatch: return "btz_zone_count mismatch";
        case LoadError::kPortalCountMismatch: return "bna_portal_count mismatch";
        case LoadError::kBtzFnvMismatch: return "btz header/payload FNV mismatch";
        case LoadError::kPayloadFnvMismatch: return "payload FNV-1a mismatch";
        case LoadError::kBadRecord: return "invalid section record";
    }
    return "unknown";
}

}  // namespace btc1g

void trace_btc1_on_map_init(const std::string& mapname) {
    using namespace btc1g;
    g_btc1.clear();
    g_btc1_matched = false;
    g_btc1_path.clear();

    if (!safe_name(mapname)) return;
    const botnav::poly::MapDataDir& mdd = map_data_dir_for(mapname);
    std::string btc1_path = mdd.dir + mapname + ".btc1";
    const char* dvar_dir = Dvar_GetString("bots_btc1_dir", "");
    if (dvar_dir && dvar_dir[0] != '\0') {
        std::string dir(dvar_dir);
        for (char& c : dir) {
            if (c == '/') c = '\\';
        }
        while (!dir.empty() && dir.back() == '\\') dir.pop_back();
        if (!dir.empty()) {
            const std::string p1 = dir + "\\" + mapname + ".btc1";
            if (GetFileAttributesA(p1.c_str()) != INVALID_FILE_ATTRIBUTES) {
                btc1_path = p1;
            }
        }
    }
    if (GetFileAttributesA(btc1_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        out_fmt("btc1 %s: none [%s]", mapname.c_str(), btc1_path.c_str());
        return;
    }
    if (!polyg::pg_loaded || !btzg::g_btz.loaded()) {
        out_fmt("btc1 %s: REFUSED [%s]: no paired .bna/.btz loaded", mapname.c_str(), btc1_path.c_str());
        return;
    }

    botbtc1::ExpectedBinding expect{};
    expect.check_mapname = true;
    expect.mapname = mapname;
    expect.check_bna_sha = true;
    std::memcpy(expect.bna_bake_sha256.data(), polyg::pg_poly.f.h.bake, 32u);
    expect.check_zone_count = true;
    expect.btz_zone_count = btzg::g_btz.zone_count();
    expect.check_portal_count = true;
    expect.bna_portal_count = polyg::pg_poly.f.h.counts[2];
    expect.check_btz_fnv = true;
    expect.btz_header_fnv = btzg::g_btz.header().header_fnv;
    expect.btz_payload_fnv = btzg::g_btz.header().payload_fnv;

    if (g_btc1.load_file(btc1_path, expect)) {
        g_btc1_matched = true;
        g_btc1_path = btc1_path;
        out_fmt("btc1 %s: loaded [%s] v%u low %zu portals %zu off %zu vant %zu vvis %zu",
                mapname.c_str(), btc1_path.c_str(),
                g_btc1.version(),
                g_btc1.low_cover().size(),
                g_btc1.portal_masks().size(),
                g_btc1.off_angles().size(),
                g_btc1.vantages().size(),
                g_btc1.vantage_vis().size());
    } else {
        const botbtc1::LoadError err = g_btc1.last_error();
        g_btc1.clear();
        g_btc1_matched = false;
        g_btc1_path.clear();
        out_fmt("btc1 %s: REFUSED [%s]: %s%s", mapname.c_str(), btc1_path.c_str(), error_name(err),
                mdd.is_usermap ? " (usermap sidecar skipped; .bna stays active)" : "");
    }
}

void trace_btc1_on_game_shutdown(int free_scripts) {
    // Round restart (free_scripts == 0) stays on the same map; clear only on full game shutdown.
    if (free_scripts != 0) {
        btc1g::g_btc1.clear();
        btc1g::g_btc1_matched = false;
        btc1g::g_btc1_path.clear();
    }
}

void trace_btc1_on_shutdown() {
    btc1g::g_btc1.clear();
    btc1g::g_btc1_matched = false;
    btc1g::g_btc1_path.clear();
}

bool trace_btc1_dispatch(const std::string& op) {
    using namespace btc1g;
    if (op == "btc1_status_v1") {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "loaded %d map %s low %zu portals %zu off %zu matched %d ver %u vant %zu vvis %zu",
                      g_btc1.loaded() ? 1 : 0,
                      g_btc1.loaded() ? g_btc1.mapname().c_str() : "-",
                      g_btc1.low_cover().size(),
                      g_btc1.portal_masks().size(),
                      g_btc1.off_angles().size(),
                      g_btc1_matched ? 1 : 0,
                      g_btc1.version(),
                      g_btc1.vantages().size(),
                      g_btc1.vantage_vis().size());
        Scr_AddString(buf);
        return true;
    }
    return false;
}
