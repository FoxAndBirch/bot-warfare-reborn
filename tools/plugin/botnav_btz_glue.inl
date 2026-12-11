// botnav_btz_glue.inl -- Coarse Tactical Zone Graph (BTZ1 v1) live IW5 glue.
// Included inside botnav_plugin.cpp's anonymous namespace AFTER botnav_poly_glue.inl and botnav_eyes_glue.inl
// (botnav_btz.hpp is included at global scope).
//
// Fail-closed contract:
//   - On cb_game_init (after botnav_poly_level_start): loads botnav\<mapname>.btz bound against the
//     already-loaded .bna v4 header in polyg::pg_poly.f.h (mapname, bake_sha256[32], counts[0], fnvs[0] --
//     zero re-reading .bna from disk!).
//   - Also caches exact 64-hex SHA-256 (btzg::g_btz_sha256) of the loaded .btz bytes for live
//     btz-belief-replay-v1 validation (zero extra DLL dependencies, single disk read).
//   - Logs exactly one status line per map-init:
//       'btz <map>: loaded [<path>] zones Z exits E obbs O'
//       'btz <map>: none [<path>]'
//       'btz <map>: REFUSED [<path>]: <reason>'
//   - Leaves .bvo1 loading untouched and independent.
//   - Exposes read-only 'btz_status_v1' op over botnav_op_v1.

namespace btzg {

botnav::btz::BtzGraph g_btz;
bool g_btz_bna_matched = false;
std::string g_btz_sha256;

inline std::uint32_t sha_rotr(std::uint32_t x, unsigned n) noexcept {
    return (x >> n) | (x << (32u - n));
}

// Pure FIPS 180-4 SHA-256 (lowercase 64-hex) matching Python hashlib.sha256(path.read_bytes()).hexdigest().
std::string sha256_hex(const std::uint8_t* data, std::size_t len) {
    static constexpr std::uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    std::uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };

    auto compress = [&](const std::uint8_t blk[64]) {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(blk[i * 4 + 0]) << 24) |
                   (static_cast<std::uint32_t>(blk[i * 4 + 1]) << 16) |
                   (static_cast<std::uint32_t>(blk[i * 4 + 2]) << 8)  |
                   (static_cast<std::uint32_t>(blk[i * 4 + 3]));
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = sha_rotr(w[i - 15], 7) ^ sha_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = sha_rotr(w[i - 2], 17) ^ sha_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
            const std::uint32_t S0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    };

    std::size_t off = 0;
    while (off + 64u <= len) {
        compress(data + off);
        off += 64u;
    }
    std::uint8_t tail[128] = {};
    const std::size_t rem = len - off;
    if (rem > 0u) std::memcpy(tail, data + off, rem);
    tail[rem] = 0x80u;
    const std::size_t total_tail = (rem < 56u) ? 64u : 128u;
    const std::uint64_t bit_len = static_cast<std::uint64_t>(len) * 8ull;
    for (int i = 0; i < 8; ++i) {
        tail[total_tail - 8u + static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((bit_len >> (56 - i * 8)) & 0xFFu);
    }
    compress(tail);
    if (total_tail == 128u) compress(tail + 64u);

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64u, '0');
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) {
            out[static_cast<std::size_t>(i * 8 + j)] = kHex[(h[i] >> (28 - j * 4)) & 0xFu];
        }
    }
    return out;
}

}  // namespace btzg

void trace_btz_on_map_init(const std::string& mapname) {
    using namespace btzg;
    g_btz.clear();
    g_btz_bna_matched = false;
    g_btz_sha256.clear();

    if (!safe_name(mapname)) return;
    const botnav::poly::MapDataDir& mdd = map_data_dir_for(mapname);
    std::string btz_path = mdd.dir + mapname + ".btz";
    const char* dvar_dir = Dvar_GetString("bots_btz_dir", "");
    if (dvar_dir && dvar_dir[0] != '\0') {
        std::string dir(dvar_dir);
        for (char& c : dir) {
            if (c == '/') c = '\\';
        }
        while (!dir.empty() && dir.back() == '\\') dir.pop_back();
        if (!dir.empty()) {
            const std::string p1 = dir + "\\" + mapname + ".btz";
            const std::string p2 = dir + "\\" + mapname + "-v2.btz";
            if (GetFileAttributesA(p1.c_str()) != INVALID_FILE_ATTRIBUTES) {
                btz_path = p1;
            } else if (GetFileAttributesA(p2.c_str()) != INVALID_FILE_ATTRIBUTES) {
                btz_path = p2;
            }
        }
    }
    if (GetFileAttributesA(btz_path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        out_fmt("btz %s: none [%s]", mapname.c_str(), btz_path.c_str());
        return;
    }
    if (!polyg::pg_loaded) {
        out_fmt("btz %s: REFUSED [%s]: no paired .bna loaded", mapname.c_str(), btz_path.c_str());
        return;
    }

    botnav::btz::BnaBinding bind{};
    bind.mapname = polyg::pg_poly.f.h.map;
    std::memcpy(bind.bake_sha256, polyg::pg_poly.f.h.bake, 32u);
    bind.area_count = polyg::pg_poly.f.h.counts[0];
    bind.areas_fnv = polyg::pg_poly.f.h.fnvs[0];

    std::ifstream f(btz_path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) {
        out_fmt("btz %s: REFUSED [%s]: cannot open BTZ file", mapname.c_str(), btz_path.c_str());
        return;
    }
    const std::streampos end_pos = f.tellg();
    if (end_pos < 0) {
        out_fmt("btz %s: REFUSED [%s]: cannot stat BTZ file", mapname.c_str(), btz_path.c_str());
        return;
    }
    const auto sz = static_cast<std::size_t>(end_pos);
    f.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(sz);
    if (sz > 0u && !f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
        out_fmt("btz %s: REFUSED [%s]: short read on BTZ file", mapname.c_str(), btz_path.c_str());
        return;
    }

    std::string err;
    if (g_btz.load_bytes(buf.data(), buf.size(), mapname, &bind, &err)) {
        g_btz_bna_matched = true;
        g_btz_sha256 = sha256_hex(buf.data(), buf.size());
        out_fmt("btz %s: loaded [%s] zones %u exits %u obbs %u hazards %u",
                mapname.c_str(), btz_path.c_str(),
                g_btz.zone_count(), g_btz.exit_count(), g_btz.obb_count(), g_btz.hazard_count());
    } else {
        g_btz.clear();
        g_btz_bna_matched = false;
        g_btz_sha256.clear();
        out_fmt("btz %s: REFUSED [%s]: %s%s", mapname.c_str(), btz_path.c_str(), err.c_str(),
                mdd.is_usermap ? " (usermap sidecar skipped; .bna stays active)" : "");
    }
}

void trace_btz_on_game_shutdown(int free_scripts) {
    // Round restart (free_scripts == 0) stays on the same map; clear only on full game shutdown.
    if (free_scripts != 0) {
        btzg::g_btz.clear();
        btzg::g_btz_bna_matched = false;
        btzg::g_btz_sha256.clear();
    }
}

void trace_btz_on_shutdown() {
    btzg::g_btz.clear();
    btzg::g_btz_bna_matched = false;
    btzg::g_btz_sha256.clear();
}

bool trace_btz_dispatch(const std::string& op) {
    using namespace btzg;
    if (op == "btz_status_v1") {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "loaded %d map %s zones %u exits %u obbs %u hazards %u areas %u bna_match %d",
                      g_btz.loaded() ? 1 : 0,
                      g_btz.loaded() ? g_btz.mapname().c_str() : "-",
                      g_btz.zone_count(),
                      g_btz.exit_count(),
                      g_btz.obb_count(),
                      g_btz.hazard_count(),
                      g_btz.bna_area_count(),
                      g_btz_bna_matched ? 1 : 0);
        Scr_AddString(buf);
        return true;
    }
    return false;
}
