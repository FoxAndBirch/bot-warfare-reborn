// Core pure-logic module for bwr-updater.exe (Bot Warfare Reborn Auto-Updater).
// Pure C++20 + Win32 CNG (bcrypt.lib), zero external dependencies.
// Unit-tested directly by bwr_updater_host.exe without launching GUI windows or real HTTP traffic.
#pragma once

#include "bwded_common.hpp"
#include "bwr_inflate.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <thread>

namespace bwr_updater {

namespace fs = std::filesystem;

inline constexpr const char* kExpectedRepo = "FoxAndBirch/bot-warfare-reborn";
inline constexpr const char* kLatestJsonUrl =
    "https://github.com/FoxAndBirch/bot-warfare-reborn/releases/latest/download/latest.json";
inline constexpr const char* kLatestSigUrl =
    "https://github.com/FoxAndBirch/bot-warfare-reborn/releases/latest/download/latest.json.sig";
inline constexpr const char* kDefaultKeyId = "foxandbirch-release-2026-1";

inline constexpr int kMaxRedirectHops = 5;
inline constexpr int64_t kDefaultCheckCooldownSeconds = 6 * 3600;
inline constexpr uint32_t kDefaultProcessExitWaitMs = 20000;

struct PinnedPublicKey {
    std::string key_id;
    std::string pub_blob_hex;  // 144 lowercase hex chars (72-byte BCRYPT_ECCPUBLIC_BLOB)
};

// Single pinned public-key table constant (72-byte BCRYPT_ECCPUBLIC_BLOB, 144 hex chars).
// Corresponds to key_id "foxandbirch-release-2026-1".
inline constexpr const char* kPinnedReleaseKey_2026_1_Hex =
    "454353312000000066ad1745ff02d384a4f69c26177d8e0f9afadffeeae20b46ea7479637a736105519836617114b44907cb125928fbc1edfce1ddb4c09a49795117c6f22e46ff46";

inline std::vector<PinnedPublicKey> default_pinned_keys() {
    return {
        {kDefaultKeyId, kPinnedReleaseKey_2026_1_Hex},
    };
}

// ------------------------------------------------------------------ hex / base64 / ECDSA-P256 CNG

inline bool is_hex_sha256(const std::string& s) {
    if (s.size() != 64) return false;
    for (unsigned char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

inline bool decode_hex(const std::string& hex, std::vector<uint8_t>* out) {
    if (hex.empty() || (hex.size() & 1u) != 0) return false;
    out->clear();
    out->reserve(hex.size() / 2);
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int hi = nib(hex[i]);
        const int lo = nib(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out->push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

inline bool decode_base64_strict(const std::string& raw, std::vector<uint8_t>* out) {
    // Strip surrounding/embedded ASCII whitespace only; reject any non-base64 character.
    std::string clean;
    clean.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        clean.push_back(static_cast<char>(c));
    }
    if (clean.empty() || (clean.size() & 3u) != 0) return false;

    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };

    out->clear();
    out->reserve((clean.size() / 4) * 3);
    for (size_t i = 0; i < clean.size(); i += 4) {
        const char c0 = clean[i], c1 = clean[i + 1], c2 = clean[i + 2], c3 = clean[i + 3];
        const int v0 = val(c0);
        const int v1 = val(c1);
        if (v0 < 0 || v1 < 0) return false;
        const bool pad2 = (c2 == '=');
        const bool pad3 = (c3 == '=');
        if (pad2 && !pad3) return false;
        if ((pad2 || pad3) && (i + 4 != clean.size())) return false;
        const int v2 = pad2 ? 0 : val(c2);
        const int v3 = pad3 ? 0 : val(c3);
        if ((!pad2 && v2 < 0) || (!pad3 && v3 < 0)) return false;

        out->push_back(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
        if (!pad2) out->push_back(static_cast<uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
        if (!pad3) out->push_back(static_cast<uint8_t>(((v2 & 0x03) << 6) | v3));
    }
    return true;
}

inline bool sha256_raw_digest(const void* data, size_t len, uint8_t digest_out[32]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
    DWORD obj_len = 0, cb = 0;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len),
                          sizeof(obj_len), &cb, 0) == 0) {
        std::vector<UCHAR> obj(obj_len);
        if (BCryptCreateHash(alg, &hash, obj.data(), obj_len, nullptr, 0, 0) == 0) {
            if (len == 0 || BCryptHashData(hash, const_cast<PUCHAR>(reinterpret_cast<const UCHAR*>(data)),
                                           static_cast<ULONG>(len), 0) == 0) {
                if (BCryptFinishHash(hash, digest_out, 32, 0) == 0) {
                    ok = true;
                }
            }
            BCryptDestroyHash(hash);
        }
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

// Verify base64-encoded 64-byte IEEE P1363 ECDSA-P256 SHA-256 signature using Windows CNG.
inline bool verify_ecdsa_p256_signature(const std::string& payload_bytes,
                                        const std::string& sig_b64,
                                        const std::string& pub_blob_hex,
                                        std::string* err = nullptr) {
    std::vector<uint8_t> pub_blob;
    if (pub_blob_hex.size() != 144 || !decode_hex(pub_blob_hex, &pub_blob) || pub_blob.size() != 72) {
        if (err) *err = "pinned public key is not provisioned or malformed";
        return false;
    }
    uint32_t magic = 0, cb_key = 0;
    std::memcpy(&magic, pub_blob.data(), 4);
    std::memcpy(&cb_key, pub_blob.data() + 4, 4);
    if (magic != BCRYPT_ECDSA_PUBLIC_P256_MAGIC || cb_key != 32u) {
        if (err) *err = "invalid BCRYPT_ECCPUBLIC_BLOB header";
        return false;
    }

    std::vector<uint8_t> sig64;
    if (!decode_base64_strict(sig_b64, &sig64) || sig64.size() != 64) {
        if (err) *err = "invalid base64 ECDSA signature (expected 64-byte IEEE P1363)";
        return false;
    }

    uint8_t digest[32] = {};
    if (!sha256_raw_digest(payload_bytes.data(), payload_bytes.size(), digest)) {
        if (err) *err = "SHA-256 digest computation failed";
        return false;
    }

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) {
        if (err) *err = "BCryptOpenAlgorithmProvider(ECDSA_P256) failed";
        return false;
    }
    bool verified = false;
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key,
                            pub_blob.data(), static_cast<ULONG>(pub_blob.size()), 0) == 0) {
        const NTSTATUS st = BCryptVerifySignature(key, nullptr, digest, 32, sig64.data(), 64, 0);
        verified = (st == 0);
        BCryptDestroyKey(key);
    } else if (err) {
        *err = "BCryptImportKeyPair(ECCPUBLICBLOB) failed";
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!verified && err && err->empty()) {
        *err = "ECDSA-P256 signature verification failed";
    }
    return verified;
}

// ------------------------------------------------------------------ semver

struct Semver {
    int major = 0;
    int minor = 0;
    int patch = 0;
    std::string prerelease;
};

inline std::string strip_leading_v(const std::string& raw) {
    size_t i = 0;
    while (i < raw.size() && std::isspace(static_cast<unsigned char>(raw[i]))) ++i;
    size_t j = raw.size();
    while (j > i && std::isspace(static_cast<unsigned char>(raw[j - 1]))) --j;
    std::string s = raw.substr(i, j - i);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(s.begin());
    return s;
}

inline bool parse_semver(const std::string& raw, Semver* out) {
    const std::string s = strip_leading_v(raw);
    if (s.empty() || s.size() > 64) return false;
    // Strip optional +build metadata
    const size_t plus = s.find('+');
    const std::string no_build = (plus == std::string::npos) ? s : s.substr(0, plus);
    const size_t dash = no_build.find('-');
    const std::string core = (dash == std::string::npos) ? no_build : no_build.substr(0, dash);
    const std::string pre = (dash == std::string::npos) ? "" : no_build.substr(dash + 1);
    if (dash != std::string::npos && pre.empty()) return false;

    int parts[3] = {0, 0, 0};
    size_t start = 0;
    for (int idx = 0; idx < 3; ++idx) {
        const size_t dot = core.find('.', start);
        if (idx < 2 && dot == std::string::npos) return false;
        if (idx == 2 && dot != std::string::npos) return false;
        const std::string tok = (dot == std::string::npos) ? core.substr(start) : core.substr(start, dot - start);
        if (tok.empty() || tok.size() > 9) return false;
        for (unsigned char c : tok) {
            if (!std::isdigit(c)) return false;
        }
        try {
            parts[idx] = std::stoi(tok);
        } catch (...) {
            return false;
        }
        start = dot + 1;
    }
    out->major = parts[0];
    out->minor = parts[1];
    out->patch = parts[2];
    out->prerelease = pre;
    return true;
}

inline int compare_semver(const Semver& a, const Semver& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.prerelease.empty() && b.prerelease.empty()) return 0;
    if (a.prerelease.empty()) return 1;   // 1.2.0 > 1.2.0-rc1
    if (b.prerelease.empty()) return -1;
    if (a.prerelease == b.prerelease) return 0;
    return a.prerelease < b.prerelease ? -1 : 1;
}

inline bool is_remote_version_newer(const std::string& installed_raw, const std::string& remote_raw) {
    Semver inst, rem;
    if (!parse_semver(remote_raw, &rem)) return false;
    if (!parse_semver(installed_raw, &inst)) return true;  // e.g. empty/unrecognized installed version -> treat as 0.0.0
    return compare_semver(rem, inst) > 0;
}

// ------------------------------------------------------------------ strict HTTPS 4-host allowlist

struct ParsedHttpsUrl {
    std::string host;       // lowercased
    std::string path_query; // starts with '/'
    uint16_t port = 443;
};

inline bool is_allowlisted_host(const std::string& host_lower) {
    return host_lower == "github.com" ||
           host_lower == "objects.githubusercontent.com" ||
           host_lower == "release-assets.githubusercontent.com" ||
           host_lower == "github-releases.githubusercontent.com";
}

inline bool validate_download_url(const std::string& url, ParsedHttpsUrl* out = nullptr, std::string* err = nullptr) {
    if (url.size() < 12 || url.size() > 2048) {
        if (err) *err = "URL length out of bounds";
        return false;
    }
    for (unsigned char c : url) {
        if (c <= 0x20 || c >= 0x7F) {
            if (err) *err = "URL contains whitespace or control characters";
            return false;
        }
    }
    static constexpr const char* kHttpsPrefix = "https://";
    if (url.rfind(kHttpsPrefix, 0) != 0) {
        if (err) *err = "URL must use https://";
        return false;
    }
    const size_t host_start = 8;
    const size_t slash = url.find('/', host_start);
    const std::string authority = (slash == std::string::npos) ? url.substr(host_start) : url.substr(host_start, slash - host_start);
    const std::string path_query = (slash == std::string::npos) ? "/" : url.substr(slash);
    if (authority.empty() || authority.find('@') != std::string::npos ||
        authority.find('\\') != std::string::npos || authority.find('?') != std::string::npos) {
        if (err) *err = "URL authority is invalid";
        return false;
    }
    std::string host = authority;
    uint16_t port = 443;
    const size_t colon = authority.find(':');
    if (colon != std::string::npos) {
        host = authority.substr(0, colon);
        const std::string port_str = authority.substr(colon + 1);
        if (port_str != "443") {
            if (err) *err = "non-443 HTTPS port rejected";
            return false;
        }
        port = 443;
    }
    for (char& ch : host) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (!is_allowlisted_host(host)) {
        if (err) *err = "host not in allowlist: " + host;
        return false;
    }
    if (out) {
        out->host = host;
        out->path_query = path_query;
        out->port = port;
    }
    return true;
}

inline bool resolve_redirect_url(const std::string& current_url, const std::string& location,
                                 std::string* next_url_out, std::string* err = nullptr) {
    if (location.empty()) {
        if (err) *err = "empty redirect Location";
        return false;
    }
    std::string candidate;
    if (location.rfind("https://", 0) == 0 || location.rfind("http://", 0) == 0) {
        candidate = location;
    } else if (location.rfind("//", 0) == 0) {
        candidate = "https:" + location;
    } else if (location.front() == '/') {
        ParsedHttpsUrl cur;
        if (!validate_download_url(current_url, &cur, err)) return false;
        candidate = "https://" + cur.host + location;
    } else {
        if (err) *err = "unsupported relative redirect Location";
        return false;
    }
    if (!validate_download_url(candidate, nullptr, err)) return false;
    *next_url_out = std::move(candidate);
    return true;
}

// ------------------------------------------------------------------ latest.json schema

struct DownloadAsset {
    std::string filename;
    std::string url;
    std::string sha256;
    uint64_t size_bytes = 0;
};

struct MapDataDelta {
    int from_version = 0;
    DownloadAsset asset;
};

struct MapDataRelease {
    int version = 0;
    std::string summary;
    std::vector<std::string> highlights;
    std::vector<std::string> changelog;
    DownloadAsset full;
    bool has_delta = false;
    MapDataDelta delta;
};

inline constexpr size_t kMaxHighlightItems = 12;
inline constexpr size_t kMaxChangelogItems = 32;

struct LatestManifest {
    int schema_version = 0;
    std::string key_id;
    std::string repo;
    std::string version;  // normalized without leading v/V
    std::string tag;
    std::string published_at;
    std::string release_url;
    std::string summary;
    std::vector<std::string> highlights;
    std::vector<std::string> changelog;
    bool has_installer = false;
    DownloadAsset installer;
    bool has_portable = false;
    DownloadAsset portable;
    int min_map_data_version = 0;
    bool has_map_data = false;
    MapDataRelease map_data;
};

inline bool parse_download_asset(const bwded::JsonVal& j, DownloadAsset* out, std::string* err) {
    if (j.type != bwded::JsonVal::kObj) {
        if (err) *err = "asset entry is not an object";
        return false;
    }
    out->filename = j.str_or("filename", "");
    out->url = j.str_or("url", "");
    out->sha256 = j.str_or("sha256", "");
    const int64_t sz = j.int_or("size_bytes", 0);
    if (out->filename.empty() || out->filename.find('/') != std::string::npos ||
        out->filename.find('\\') != std::string::npos || out->filename.find("..") != std::string::npos) {
        if (err) *err = "unsafe asset filename";
        return false;
    }
    if (!validate_download_url(out->url, nullptr, err)) return false;
    if (!is_hex_sha256(out->sha256)) {
        if (err) *err = "invalid asset sha256";
        return false;
    }
    if (sz <= 0) {
        if (err) *err = "invalid asset size_bytes";
        return false;
    }
    out->size_bytes = static_cast<uint64_t>(sz);
    return true;
}

inline std::string sanitize_single_line(const std::string& s, size_t max_len = 220) {
    std::string out;
    out.reserve(std::min(s.size(), max_len));
    bool last_space = false;
    for (unsigned char c : s) {
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!out.empty() && !last_space) {
                out.push_back(' ');
                last_space = true;
            }
            continue;
        }
        if (c < 0x20 || c == 0x7F || c == '"' || c == ';') continue;
        out.push_back(static_cast<char>(c));
        last_space = false;
        if (out.size() >= max_len) break;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Fail-closed: verifies ECDSA-P256 signature over exact raw UTF-8 bytes of latest.json,
// enforces schema_version == 1 and repo == expected_repo, and validates all asset URLs & hashes.
inline bool verify_and_parse_latest_manifest(const std::string& raw_latest_bytes,
                                             const std::string& sig_b64,
                                             const std::string& expected_repo,
                                             LatestManifest* out,
                                             std::string* err,
                                             const std::vector<PinnedPublicKey>& pinned_keys = default_pinned_keys()) {
    bwded::JsonVal j;
    if (!bwded::json_parse(raw_latest_bytes, &j) || j.type != bwded::JsonVal::kObj) {
        if (err) *err = "malformed latest.json";
        return false;
    }
    const std::string key_id = j.str_or("key_id", "");
    std::string matched_pub_hex;
    for (const auto& k : pinned_keys) {
        if (k.key_id == key_id) {
            matched_pub_hex = k.pub_blob_hex;
            break;
        }
    }
    if (matched_pub_hex.empty()) {
        if (err) *err = "unknown or unprovisioned key_id: " + key_id;
        return false;
    }
    // Cryptographic signature verification happens BEFORE trusting any field in latest.json.
    if (!verify_ecdsa_p256_signature(raw_latest_bytes, sig_b64, matched_pub_hex, err)) {
        return false;
    }

    LatestManifest m;
    m.schema_version = static_cast<int>(j.int_or("schema_version", 0));
    if (m.schema_version != 1) {
        if (err) *err = "unsupported latest.json schema_version";
        return false;
    }
    m.key_id = key_id;
    m.repo = j.str_or("repo", "");
    if (m.repo != expected_repo) {
        if (err) *err = "latest.json repo mismatch: got " + m.repo + ", expected " + expected_repo;
        return false;
    }
    m.version = strip_leading_v(j.str_or("version", ""));
    Semver sv;
    if (!parse_semver(m.version, &sv)) {
        if (err) *err = "invalid semver in latest.json: " + m.version;
        return false;
    }
    m.tag = j.str_or("tag", "v" + m.version);
    m.published_at = j.str_or("published_at", "");
    m.release_url = j.str_or("release_url", "");
    if (!m.release_url.empty() && !validate_download_url(m.release_url, nullptr, err)) {
        return false;
    }
    m.summary = sanitize_single_line(j.str_or("summary", ""));
    if (auto hit = j.obj.find("highlights"); hit != j.obj.end() && hit->second.type == bwded::JsonVal::kArr) {
        for (const auto& item : hit->second.arr) {
            if (item.type != bwded::JsonVal::kStr) continue;
            const std::string clean = sanitize_single_line(item.s, 220);
            if (!clean.empty()) {
                m.highlights.push_back(clean);
                if (m.highlights.size() >= kMaxHighlightItems) break;
            }
        }
    }
    if (auto cit = j.obj.find("changelog"); cit != j.obj.end() && cit->second.type == bwded::JsonVal::kArr) {
        for (const auto& item : cit->second.arr) {
            if (item.type != bwded::JsonVal::kStr) continue;
            const std::string clean = sanitize_single_line(item.s, 220);
            if (!clean.empty()) {
                m.changelog.push_back(clean);
                if (m.changelog.size() >= kMaxChangelogItems) break;
            }
        }
    }
    m.min_map_data_version = static_cast<int>(j.int_or("min_map_data_version", 0));

    if (auto it = j.obj.find("installer"); it != j.obj.end() && it->second.type == bwded::JsonVal::kObj) {
        if (!parse_download_asset(it->second, &m.installer, err)) return false;
        m.has_installer = true;
    }
    if (auto it = j.obj.find("portable"); it != j.obj.end() && it->second.type == bwded::JsonVal::kObj) {
        if (!parse_download_asset(it->second, &m.portable, err)) return false;
        m.has_portable = true;
    }
    if (!m.has_installer && !m.has_portable) {
        if (err) *err = "latest.json missing both installer and portable assets";
        return false;
    }

    if (auto it = j.obj.find("map_data"); it != j.obj.end() && it->second.type == bwded::JsonVal::kObj) {
        const auto& md = it->second;
        m.has_map_data = true;
        m.map_data.version = static_cast<int>(md.int_or("version", 0));
        if (m.map_data.version <= 0) {
            if (err) *err = "invalid map_data.version";
            return false;
        }
        m.map_data.summary = sanitize_single_line(md.str_or("summary", ""));
        if (auto mhit = md.obj.find("highlights"); mhit != md.obj.end() && mhit->second.type == bwded::JsonVal::kArr) {
            for (const auto& item : mhit->second.arr) {
                if (item.type != bwded::JsonVal::kStr) continue;
                const std::string clean = sanitize_single_line(item.s, 220);
                if (!clean.empty()) {
                    m.map_data.highlights.push_back(clean);
                    if (m.map_data.highlights.size() >= kMaxHighlightItems) break;
                }
            }
        }
        if (auto mcit = md.obj.find("changelog"); mcit != md.obj.end() && mcit->second.type == bwded::JsonVal::kArr) {
            for (const auto& item : mcit->second.arr) {
                if (item.type != bwded::JsonVal::kStr) continue;
                const std::string clean = sanitize_single_line(item.s, 220);
                if (!clean.empty()) {
                    m.map_data.changelog.push_back(clean);
                    if (m.map_data.changelog.size() >= kMaxChangelogItems) break;
                }
            }
        }
        if (!parse_download_asset(md, &m.map_data.full, err)) return false;
        if (auto dit = md.obj.find("delta"); dit != md.obj.end() && dit->second.type == bwded::JsonVal::kObj) {
            const auto& dj = dit->second;
            m.map_data.delta.from_version = static_cast<int>(dj.int_or("from_version", 0));
            if (m.map_data.delta.from_version > 0 &&
                parse_download_asset(dj, &m.map_data.delta.asset, nullptr)) {
                m.map_data.has_delta = true;
            }
        }
    }

    *out = std::move(m);
    return true;
}

// ------------------------------------------------------------------ time & state files

inline int64_t now_utc_unix_seconds() {
    return static_cast<int64_t>(std::time(nullptr));
}

inline std::string format_utc_iso8601(int64_t unix_sec = 0) {
    const std::time_t t = static_cast<std::time_t>(unix_sec > 0 ? unix_sec : now_utc_unix_seconds());
    std::tm gmt{};
    gmtime_s(&gmt, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  gmt.tm_year + 1900, gmt.tm_mon + 1, gmt.tm_mday,
                  gmt.tm_hour, gmt.tm_min, gmt.tm_sec);
    return buf;
}

// Pure Gregorian civil-to-Unix-seconds parser for "YYYY-MM-DDTHH:MM:SSZ" (no local timezone drift).
inline bool parse_utc_iso8601(const std::string& s, int64_t* unix_out) {
    int Y = 0, M = 0, D = 0, h = 0, m = 0, sec = 0;
    if (s.size() != 20 || s[4] != '-' || s[7] != '-' || s[10] != 'T' ||
        s[13] != ':' || s[16] != ':' || s[19] != 'Z') {
        return false;
    }
    if (std::sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2dZ", &Y, &M, &D, &h, &m, &sec) != 6) {
        return false;
    }
    if (Y < 1970 || M < 1 || M > 12 || D < 1 || D > 31 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 60) {
        return false;
    }
    // Howard Hinnant days_from_civil
    int64_t y = Y - (M <= 2 ? 1 : 0);
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const uint64_t yoe = static_cast<uint64_t>(y - era * 400);
    const uint64_t doy = (153u * static_cast<uint64_t>(M + (M > 2 ? -3 : 9)) + 2u) / 5u + static_cast<uint64_t>(D) - 1u;
    const uint64_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    const int64_t days = era * 146097 + static_cast<int64_t>(doe) - 719468;
    *unix_out = days * 86400 + h * 3600 + m * 60 + sec;
    return true;
}

inline bool is_cooldown_elapsed(const std::string& last_checked_utc, int64_t now_unix,
                                int64_t cooldown_sec = kDefaultCheckCooldownSeconds) {
    if (last_checked_utc.empty()) return true;
    int64_t prev = 0;
    if (!parse_utc_iso8601(last_checked_utc, &prev)) return true;
    if (now_unix < prev) return true;  // clock moved backward
    return (now_unix - prev) >= cooldown_sec;
}

inline fs::path get_local_app_data_dir() {
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return fs::path(buf) / "BotWarfareReborn";
    }
    return fs::temp_directory_path() / "BotWarfareReborn";
}

struct UpdaterPrefs {
    bool auto_check = true;
    std::string skipped_version;
    std::string last_checked_utc;
    std::string last_game_dir;
    std::string last_player_name;
    std::string last_attempted_apply_version;
};

inline UpdaterPrefs read_updater_prefs(const fs::path& state_dir) {
    UpdaterPrefs p;
    std::string text;
    if (!bwded::read_file_text(state_dir / "updater.json", &text)) return p;
    bwded::JsonVal j;
    if (!bwded::json_parse(text, &j) || j.type != bwded::JsonVal::kObj) return p;
    p.auto_check = j.bool_or("auto_check", true);
    p.skipped_version = j.str_or("skipped_version", "");
    p.last_checked_utc = j.str_or("last_checked_utc", "");
    p.last_game_dir = j.str_or("last_game_dir", "");
    p.last_player_name = j.str_or("last_player_name", "");
    p.last_attempted_apply_version = j.str_or("last_attempted_apply_version", "");
    return p;
}

inline bool write_updater_prefs(const fs::path& state_dir, const UpdaterPrefs& p) {
    bwded::JsonVal j = bwded::JsonVal::make_obj();
    j.obj["auto_check"] = bwded::JsonVal::make_bool(p.auto_check);
    j.obj["skipped_version"] = bwded::JsonVal::make_str(p.skipped_version);
    j.obj["last_checked_utc"] = bwded::JsonVal::make_str(p.last_checked_utc);
    j.obj["last_game_dir"] = bwded::JsonVal::make_str(p.last_game_dir);
    j.obj["last_player_name"] = bwded::JsonVal::make_str(p.last_player_name);
    j.obj["last_attempted_apply_version"] = bwded::JsonVal::make_str(p.last_attempted_apply_version);
    return bwded::write_file_atomic(state_dir / "updater.json", bwded::json_dump(j) + "\n");
}

// ------------------------------------------------------------------ installed state & 4-way update planner

struct InstalledState {
    std::string core_version = "0.0.0";
    int manifest_version = 1;
    int min_map_data_version = 0;
    int map_data_version = 0;
    bool data_manifest_missing_or_corrupt = false;
    bool is_setup_install = false;
};

inline bool dir_has_any_bna_file(const fs::path& dir) {
    if (dir.empty()) return false;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".bna") return true;
    }
    return false;
}

inline InstalledState detect_installed_state(const fs::path& pluto_root, const fs::path& state_dir) {
    InstalledState st;
    const fs::path bundle = pluto_root / "plugins" / "bwded";

    // Check install_meta.json (written by Inno Setup)
    {
        std::string meta_txt;
        bwded::JsonVal mj;
        if (bwded::read_file_text(state_dir / "install_meta.json", &meta_txt) &&
            bwded::json_parse(meta_txt, &mj) && mj.type == bwded::JsonVal::kObj) {
            st.is_setup_install = (mj.str_or("install_type", "") == "setup");
            const std::string mv = strip_leading_v(mj.str_or("version", ""));
            Semver sv;
            if (parse_semver(mv, &sv)) st.core_version = mv;
        }
    }

    // Check plugins/bwded/manifest.json (authoritative for v2)
    {
        std::string mf_txt;
        bwded::JsonVal j;
        if (bwded::read_file_text(bundle / "manifest.json", &mf_txt) &&
            bwded::json_parse(mf_txt, &j) && j.type == bwded::JsonVal::kObj) {
            st.manifest_version = static_cast<int>(j.int_or("version", 1));
            st.min_map_data_version = static_cast<int>(j.int_or("min_map_data_version", 0));
            const std::string cv = strip_leading_v(j.str_or("core_version", ""));
            Semver sv;
            if (parse_semver(cv, &sv)) st.core_version = cv;
        }
    }

    // Legacy v1 fallback: .bwr-installed text file
    if (st.core_version == "0.0.0") {
        std::string legacy_txt;
        if (bwded::read_file_text(bundle / ".bwr-installed", &legacy_txt)) {
            const std::string lv = strip_leading_v(legacy_txt);
            Semver sv;
            if (parse_semver(lv, &sv)) st.core_version = lv;
        }
    }

    // Check plugins/bwded/data_manifest.json + actual .bna presence
    {
        std::string dm_txt;
        bwded::JsonVal dj;
        if (bwded::read_file_text(bundle / "data_manifest.json", &dm_txt) &&
            bwded::json_parse(dm_txt, &dj) && dj.type == bwded::JsonVal::kObj &&
            dj.int_or("version", 0) == 1 && dj.int_or("map_data_version", 0) > 0 &&
            dj.obj.find("files") != dj.obj.end() && dj.obj["files"].type == bwded::JsonVal::kObj &&
            !dj.obj["files"].obj.empty() &&
            (dir_has_any_bna_file(bundle / "data") ||
             dir_has_any_bna_file(pluto_root / "storage" / "iw5" / "botnav"))) {
            st.map_data_version = static_cast<int>(dj.int_or("map_data_version", 0));
            st.data_manifest_missing_or_corrupt = false;
        } else {
            st.map_data_version = 0;
            st.data_manifest_missing_or_corrupt = true;
        }
    }
    return st;
}

inline bool is_map_data_missing(const InstalledState& inst) {
    return inst.map_data_version <= 0 || inst.data_manifest_missing_or_corrupt;
}

inline std::string format_installed_map_data_label(const InstalledState& inst) {
    if (is_map_data_missing(inst)) {
        return "Map Data: Not Installed";
    }
    return "Map Data v" + std::to_string(inst.map_data_version);
}

enum class UpdateKind {
    kNone,
    kCoreOnly,
    kMapDataOnly,
    kCoreAndMapData,
};

inline const char* update_kind_str(UpdateKind k) {
    switch (k) {
        case UpdateKind::kNone: return "none";
        case UpdateKind::kCoreOnly: return "core_only";
        case UpdateKind::kMapDataOnly: return "mapdata_only";
        case UpdateKind::kCoreAndMapData: return "core_and_mapdata";
    }
    return "none";
}

struct UpdatePlan {
    UpdateKind kind = UpdateKind::kNone;
    bool available = false;
    bool skipped = false;
    bool loop_guarded = false;
    bool need_core = false;
    bool need_map_data = false;
    bool use_map_delta = false;
    bool use_setup_installer = false;
    std::string version_key;       // "<core>:<map_data>"
    std::string label;             // e.g. "v1.2.0", "Map Data v2", "v1.2.0 + Maps v2"
    std::string size_label;        // e.g. "4.8 MB (Map Data Patch)"
    std::string download_mb_str;   // e.g. "4.8"
    uint64_t download_bytes = 0;
    std::string primary_url;
    std::string summary;
    std::vector<std::string> highlights;
    std::vector<std::string> changelog;
    DownloadAsset core_asset;
    DownloadAsset map_asset;
    DownloadAsset map_full_fallback;
};

inline std::string format_mb_tenths(uint64_t bytes) {
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    char buf[32];
    if (mb < 10.0) {
        std::snprintf(buf, sizeof(buf), "%.1f", std::max(0.1, mb));
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f", mb);
    }
    return buf;
}

inline UpdatePlan plan_update(const InstalledState& inst, const LatestManifest& latest,
                              const UpdaterPrefs& prefs, bool ignore_skip = false,
                              bool ignore_loop_guard = false) {
    UpdatePlan p;
    const int latest_mdv = latest.has_map_data ? latest.map_data.version : inst.map_data_version;
    p.version_key = latest.version + ":" + std::to_string(latest_mdv);

    p.need_core = is_remote_version_newer(inst.core_version, latest.version);
    p.need_map_data = latest.has_map_data &&
                      (latest.map_data.version > inst.map_data_version ||
                       inst.data_manifest_missing_or_corrupt ||
                       (latest.min_map_data_version > 0 && inst.map_data_version < latest.min_map_data_version));

    if (!p.need_core && !p.need_map_data) {
        p.kind = UpdateKind::kNone;
        return p;
    }

    if (!ignore_skip && !prefs.skipped_version.empty() && prefs.skipped_version == p.version_key) {
        p.skipped = true;
        p.kind = UpdateKind::kNone;
        return p;
    }
    if (!ignore_loop_guard && !prefs.last_attempted_apply_version.empty() &&
        prefs.last_attempted_apply_version == p.version_key) {
        p.loop_guarded = true;
        p.kind = UpdateKind::kNone;
        return p;
    }

    if (p.need_core) {
        if (inst.is_setup_install && latest.has_installer) {
            p.use_setup_installer = true;
            p.core_asset = latest.installer;
        } else if (latest.has_portable) {
            p.use_setup_installer = false;
            p.core_asset = latest.portable;
        } else {
            p.use_setup_installer = true;
            p.core_asset = latest.installer;
        }
        p.download_bytes += p.core_asset.size_bytes;
    }

    if (p.need_map_data) {
        p.map_full_fallback = latest.map_data.full;
        if (!inst.data_manifest_missing_or_corrupt &&
            inst.map_data_version > 0 &&
            latest.map_data.has_delta &&
            latest.map_data.delta.from_version == inst.map_data_version) {
            p.use_map_delta = true;
            p.map_asset = latest.map_data.delta.asset;
        } else {
            p.use_map_delta = false;
            p.map_asset = latest.map_data.full;
        }
        p.download_bytes += p.map_asset.size_bytes;
    }

    p.available = true;
    p.download_mb_str = format_mb_tenths(p.download_bytes);
    if (p.need_core && p.need_map_data) {
        p.kind = UpdateKind::kCoreAndMapData;
        p.label = "v" + latest.version + " + Maps v" + std::to_string(latest.map_data.version);
        p.size_label = p.download_mb_str + " MB (Core + Map Data)";
        p.primary_url = p.core_asset.url;
        p.summary = !latest.summary.empty() ? latest.summary : latest.map_data.summary;
        p.highlights = latest.highlights;
        p.changelog = latest.changelog;
    } else if (p.need_core) {
        p.kind = UpdateKind::kCoreOnly;
        p.label = "v" + latest.version;
        p.size_label = p.download_mb_str + " MB (Mod Core)";
        p.primary_url = p.core_asset.url;
        p.summary = latest.summary;
        p.highlights = latest.highlights;
        p.changelog = latest.changelog;
    } else {
        p.kind = UpdateKind::kMapDataOnly;
        p.label = "Map Data v" + std::to_string(latest.map_data.version);
        p.size_label = p.download_mb_str + (p.use_map_delta ? " MB (Map Data Patch)" : " MB (Map Data Pack)");
        p.primary_url = p.map_asset.url;
        p.summary = !latest.map_data.summary.empty() ? latest.map_data.summary : latest.summary;
        p.highlights = latest.map_data.highlights;
        const std::string generic_md = "Map Data Pack v" + std::to_string(latest.map_data.version);
        if (!latest.map_data.changelog.empty()) {
            p.changelog = latest.map_data.changelog;
        } else if (!latest.map_data.summary.empty() && latest.map_data.summary != generic_md) {
            p.changelog.push_back(latest.map_data.summary);
        } else if (!latest.changelog.empty()) {
            p.changelog = latest.changelog;
        } else if (!latest.map_data.summary.empty()) {
            p.changelog.push_back(latest.map_data.summary);
        }
    }
    return p;
}

inline std::string format_updater_header(const InstalledState& inst, const LatestManifest* latest) {
    std::string header = "Installed: Core v" + inst.core_version +
                         " | " + format_installed_map_data_label(inst);
    if (latest) {
        header += "    |    Latest: Core v" + latest->version;
        if (latest->has_map_data) {
            header += " | Map Data v" + std::to_string(latest->map_data.version);
        }
    }
    return header;
}

inline std::string format_updater_details(const InstalledState& inst, const LatestManifest* latest,
                                          const UpdatePlan& plan, const std::string& last_err) {
    if (!last_err.empty()) {
        return "Could not complete update check:\r\n" + last_err;
    }
    if (!latest) {
        return "Checking GitHub Releases for signed update manifest...";
    }
    if (plan.available) {
        std::string details;
        if (plan.need_map_data && is_map_data_missing(inst)) {
            details = "Missing BWR Map Data Pack (66 pre-baked MW3 maps).\r\n"
                      "Do you want to download and install the signed Map Data Pack from GitHub?\r\n\r\n"
                      "Download: " + plan.label + " (" + plan.size_label + ")\r\n";
        } else {
            details = "Do you want to download and install this update from GitHub?\r\n\r\n"
                      "Update: " + plan.label + " (" + plan.size_label + ")\r\n";
        }
        if (!plan.changelog.empty()) {
            details += "What's New:\r\n";
            for (const auto& item : plan.changelog) {
                details += "  - " + item + "\r\n";
            }
        } else if (!plan.highlights.empty()) {
            details += "What's New:\r\n";
            for (const auto& item : plan.highlights) {
                details += "  - " + item + "\r\n";
            }
        } else if (!plan.summary.empty()) {
            details += "Changes: " + plan.summary + "\r\n";
        }
        details += "\r\nDownload URL(s):\r\n";
        if (plan.need_core) details += "  " + plan.core_asset.url + "\r\n";
        if (plan.need_map_data) details += "  " + plan.map_asset.url + "\r\n";
        return details;
    }
    return "Bot Warfare Reborn is up to date.\r\n\r\n"
           "Core: v" + inst.core_version + "\r\n" +
           format_installed_map_data_label(inst);
}

inline std::string format_map_data_download_progress(const InstalledState& inst, const UpdatePlan& plan,
                                                     int latest_map_ver, bool with_size) {
    if (is_map_data_missing(inst)) {
        std::string s = "Missing Map Data Pack - Downloading Map Data v" + std::to_string(latest_map_ver);
        if (with_size) {
            s += " (" + format_mb_tenths(plan.map_asset.size_bytes) + " MB)";
        }
        s += "...";
        return s;
    }
    std::string s = "Downloading " + plan.map_asset.filename;
    if (with_size) {
        s += " (" + format_mb_tenths(plan.map_asset.size_bytes) + " MB)";
    }
    s += "...";
    return s;
}

inline std::string format_map_data_apply_progress(const InstalledState& inst, int latest_map_ver) {
    if (is_map_data_missing(inst)) {
        return "Missing Map Data Pack - Installing Map Data v" + std::to_string(latest_map_ver) + "...";
    }
    return "Verifying and applying Map Data v" + std::to_string(latest_map_ver) + "...";
}

// Re-evaluate post-apply installed state: clear last_attempted_apply_version ONLY if the
// update actually satisfied latest.json (otherwise keep it stamped to prevent infinite loops
// on a mis-stamped release).
inline bool finalize_loop_guard_prefs(const InstalledState& inst_after, const LatestManifest& latest,
                                      const std::string& attempted_key, UpdaterPrefs* prefs) {
    const UpdatePlan still_needed = plan_update(inst_after, latest, *prefs,
                                                /*ignore_skip=*/true, /*ignore_loop_guard=*/true);
    if (!still_needed.available) {
        prefs->last_attempted_apply_version.clear();
        prefs->skipped_version.clear();
        return true;
    }
    prefs->last_attempted_apply_version = attempted_key;
    return false;
}

inline bool write_update_status(const fs::path& state_dir, const InstalledState& inst,
                                const LatestManifest* latest, const UpdatePlan& plan,
                                const std::string& checked_utc) {
    bwded::JsonVal j = bwded::JsonVal::make_obj();
    j.obj["available"] = bwded::JsonVal::make_bool(plan.available);
    j.obj["update_kind"] = bwded::JsonVal::make_str(update_kind_str(plan.kind));
    j.obj["version_key"] = bwded::JsonVal::make_str(plan.version_key);
    j.obj["installed_core"] = bwded::JsonVal::make_str(inst.core_version);
    j.obj["latest_core"] = bwded::JsonVal::make_str(latest ? latest->version : inst.core_version);
    j.obj["installed_map_data"] = bwded::JsonVal::make_int(inst.map_data_version);
    j.obj["latest_map_data"] = bwded::JsonVal::make_int(
        (latest && latest->has_map_data) ? latest->map_data.version : inst.map_data_version);
    j.obj["download_bytes"] = bwded::JsonVal::make_int(static_cast<int64_t>(plan.download_bytes));
    j.obj["download_mb"] = bwded::JsonVal::make_str(plan.download_mb_str.empty() ? "0" : plan.download_mb_str);
    j.obj["label"] = bwded::JsonVal::make_str(plan.label);
    j.obj["size_label"] = bwded::JsonVal::make_str(plan.size_label);
    j.obj["download_url"] = bwded::JsonVal::make_str(plan.primary_url);
    j.obj["summary"] = bwded::JsonVal::make_str(plan.summary);
    bwded::JsonVal hl_arr = bwded::JsonVal::make_arr();
    for (const auto& item : plan.highlights) {
        const std::string clean = sanitize_single_line(item, 220);
        if (!clean.empty()) {
            hl_arr.arr.push_back(bwded::JsonVal::make_str(clean));
            if (hl_arr.arr.size() >= kMaxHighlightItems) break;
        }
    }
    j.obj["highlights"] = std::move(hl_arr);
    bwded::JsonVal cl_arr = bwded::JsonVal::make_arr();
    for (const auto& item : plan.changelog) {
        const std::string clean = sanitize_single_line(item, 220);
        if (!clean.empty()) {
            cl_arr.arr.push_back(bwded::JsonVal::make_str(clean));
            if (cl_arr.arr.size() >= kMaxChangelogItems) break;
        }
    }
    j.obj["changelog"] = std::move(cl_arr);
    j.obj["checked_utc"] = bwded::JsonVal::make_str(checked_utc);
    return bwded::write_file_atomic(state_dir / "update_status.json", bwded::json_dump(j) + "\n");
}

inline bool clear_update_status_available(const fs::path& state_dir) {
    std::string text;
    bwded::JsonVal j;
    if (bwded::read_file_text(state_dir / "update_status.json", &text) &&
        bwded::json_parse(text, &j) && j.type == bwded::JsonVal::kObj) {
        j.obj["available"] = bwded::JsonVal::make_bool(false);
        j.obj["update_kind"] = bwded::JsonVal::make_str("none");
        return bwded::write_file_atomic(state_dir / "update_status.json", bwded::json_dump(j) + "\n");
    }
    bwded::JsonVal empty = bwded::JsonVal::make_obj();
    empty.obj["available"] = bwded::JsonVal::make_bool(false);
    empty.obj["update_kind"] = bwded::JsonVal::make_str("none");
    return bwded::write_file_atomic(state_dir / "update_status.json", bwded::json_dump(empty) + "\n");
}

// ------------------------------------------------------------------ safe ZIP path / extension validation

inline std::string ascii_lower_str(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

inline bool is_safe_zip_member_path(const std::string& raw, const std::vector<std::string>& allowed_exts,
                                    bool allow_license_noext = false) {
    if (raw.empty() || raw.size() > 240) return false;
    if (raw.front() == '/' || raw.front() == '\\' || raw.back() == '/' || raw.back() == '\\') return false;
    if (raw.find('\\') != std::string::npos || raw.find(':') != std::string::npos) return false;
    for (unsigned char c : raw) {
        if (c < 0x20 || c >= 0x7F) return false;
    }
    // Check each path segment
    size_t start = 0;
    std::string leaf;
    while (start <= raw.size()) {
        const size_t slash = raw.find('/', start);
        const std::string seg = (slash == std::string::npos) ? raw.substr(start) : raw.substr(start, slash - start);
        if (seg.empty() || seg == "." || seg == ".." || seg.front() == '.' || seg.back() == '.') return false;
        leaf = seg;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    if (allow_license_noext && leaf == "LICENSE") return true;
    const size_t dot = leaf.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string ext = ascii_lower_str(leaf.substr(dot));
    for (const auto& a : allowed_exts) {
        if (ext == a) return true;
    }
    return false;
}

inline std::string safe_data_filename(const std::string& name) {
    if (name.empty() || name.size() > 96 || name.front() == '.' || name.back() == '.') return {};
    for (unsigned char c : name) {
        if (!std::isalnum(c) && c != '_' && c != '-' && c != '.') return {};
    }
    return name;
}

// Strip optional leading "plugins/bwded/" prefix from MapData zip member paths.
inline std::string strip_bwded_prefix(const std::string& member) {
    static constexpr const char* kPref = "plugins/bwded/";
    if (member.rfind(kPref, 0) == 0) return member.substr(14);
    return member;
}

// Atomically apply a MapData full or delta ZIP to <pluto_root>/plugins/bwded/ while
// preserving Core-owned plugins/bwded/botchat.default.txt. Verifies EVERY file listed in the
// new data_manifest.json before swapping; leaves existing data/ 100% untouched on any failure.
inline bool apply_map_data_zip(const fs::path& pluto_root, const fs::path& zip_path,
                               bool is_delta, std::string* err) {
    static const std::vector<std::string> kMapExts = {
        ".bna", ".bnm1", ".bvo1", ".btz", ".btc1", ".bsk1", ".json"
    };
    const fs::path bundle = pluto_root / "plugins" / "bwded";
    const fs::path live_data = bundle / "data";
    const fs::path stage_data = bundle / "data.staging";
    const fs::path stage_meta = bundle / ".map_staging";
    const fs::path old_data = bundle / "data.old";

    std::error_code ec;
    fs::create_directories(bundle, ec);
    fs::remove_all(stage_data, ec);
    fs::remove_all(stage_meta, ec);
    ec.clear();
    fs::create_directories(stage_data, ec);
    fs::create_directories(stage_meta, ec);
    if (ec) {
        if (err) *err = "failed to create map staging folders: " + ec.message();
        return false;
    }

    auto cleanup_staging = [&]() {
        std::error_code cec;
        fs::remove_all(stage_data, cec);
        fs::remove_all(stage_meta, cec);
    };

    // For delta updates, seed stage_data with the existing map data files first.
    if (is_delta) {
        if (!fs::is_directory(live_data, ec)) {
            cleanup_staging();
            if (err) *err = "cannot apply delta without existing plugins/bwded/data/ directory";
            return false;
        }
        for (const auto& entry : fs::directory_iterator(live_data, ec)) {
            if (ec) {
                cleanup_staging();
                if (err) *err = "failed enumerating existing data/: " + ec.message();
                return false;
            }
            if (!entry.is_regular_file(ec)) continue;
            const std::string fn = entry.path().filename().string();
            if (fn == "botchat.default.txt") continue;  // Core-owned; never live in v2 data/
            if (safe_data_filename(fn).empty()) continue;
            if (!fs::copy_file(entry.path(), stage_data / fn, fs::copy_options::overwrite_existing, ec) || ec) {
                cleanup_staging();
                if (err) *err = "failed seeding delta staging file " + fn + ": " + ec.message();
                return false;
            }
        }
    }

    bwr_zip::ZipReader zr;
    if (!zr.open(zip_path, err)) {
        cleanup_staging();
        return false;
    }

    std::vector<std::string> removed_files;
    bool staged_data_manifest = false;
    bool staged_nextmatch = false;

    for (const auto& e : zr.entries()) {
        if (e.is_dir) continue;
        if (!is_safe_zip_member_path(e.name, kMapExts)) {
            cleanup_staging();
            if (err) *err = "rejected unsafe zip member: " + e.name;
            return false;
        }
        const std::string rel = strip_bwded_prefix(e.name);
        if (rel == "botchat.default.txt" || rel == "data/botchat.default.txt") {
            cleanup_staging();
            if (err) *err = "map data archive must not overwrite Core-owned botchat.default.txt";
            return false;
        }
        std::vector<uint8_t> bytes;
        if (!zr.read_entry(e, &bytes, err)) {
            cleanup_staging();
            return false;
        }

        if (rel == "data_manifest.json") {
            if (!bwded::write_file_atomic(stage_meta / "data_manifest.json",
                                          std::string(bytes.begin(), bytes.end()))) {
                cleanup_staging();
                if (err) *err = "failed staging data_manifest.json";
                return false;
            }
            staged_data_manifest = true;
        } else if (rel == "nextmatch.json") {
            if (!bwded::write_file_atomic(stage_meta / "nextmatch.json",
                                          std::string(bytes.begin(), bytes.end()))) {
                cleanup_staging();
                if (err) *err = "failed staging nextmatch.json";
                return false;
            }
            staged_nextmatch = true;
        } else if (rel == "removed_files.json") {
            bwded::JsonVal rj;
            const std::string rtxt(bytes.begin(), bytes.end());
            if (!bwded::json_parse(rtxt, &rj) || rj.type != bwded::JsonVal::kArr) {
                cleanup_staging();
                if (err) *err = "malformed removed_files.json";
                return false;
            }
            for (const auto& item : rj.arr) {
                if (item.type != bwded::JsonVal::kStr) {
                    cleanup_staging();
                    if (err) *err = "malformed entry in removed_files.json";
                    return false;
                }
                const std::string rrel = strip_bwded_prefix(item.s);
                if (rrel.rfind("data/", 0) != 0) {
                    cleanup_staging();
                    if (err) *err = "unsafe path in removed_files.json: " + item.s;
                    return false;
                }
                const std::string fn = safe_data_filename(rrel.substr(5));
                if (fn.empty() || fn == "botchat.default.txt") {
                    cleanup_staging();
                    if (err) *err = "unsafe filename in removed_files.json: " + item.s;
                    return false;
                }
                removed_files.push_back(fn);
            }
        } else if (rel.rfind("data/", 0) == 0) {
            const std::string fn = safe_data_filename(rel.substr(5));
            if (fn.empty()) {
                cleanup_staging();
                if (err) *err = "unsafe data filename in archive: " + e.name;
                return false;
            }
            std::ofstream out(stage_data / fn, std::ios::binary | std::ios::trunc);
            if (!out) {
                cleanup_staging();
                if (err) *err = "failed writing staged data file: " + fn;
                return false;
            }
            if (!bytes.empty()) {
                out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            }
            out.flush();
            if (!out) {
                cleanup_staging();
                if (err) *err = "failed flushing staged data file: " + fn;
                return false;
            }
        } else {
            cleanup_staging();
            if (err) *err = "unexpected non-mapdata entry in archive: " + e.name;
            return false;
        }
    }
    zr.close();

    if (!staged_data_manifest) {
        cleanup_staging();
        if (err) *err = "map data archive missing data_manifest.json";
        return false;
    }

    // Apply removals for delta packs
    for (const auto& fn : removed_files) {
        fs::remove(stage_data / fn, ec);
        ec.clear();
    }

    // Parse & verify EVERY SINGLE FILE listed in staged data_manifest.json before swapping!
    std::string dm_txt;
    bwded::JsonVal dj;
    if (!bwded::read_file_text(stage_meta / "data_manifest.json", &dm_txt) ||
        !bwded::json_parse(dm_txt, &dj) || dj.type != bwded::JsonVal::kObj ||
        dj.int_or("version", 0) != 1 || dj.int_or("map_data_version", 0) <= 0) {
        cleanup_staging();
        if (err) *err = "staged data_manifest.json is malformed";
        return false;
    }
    auto dfit = dj.obj.find("files");
    if (dfit == dj.obj.end() || dfit->second.type != bwded::JsonVal::kObj || dfit->second.obj.empty()) {
        cleanup_staging();
        if (err) *err = "staged data_manifest.json missing files map";
        return false;
    }

    std::set<std::string> expected_data_names;
    for (const auto& [rel, val] : dfit->second.obj) {
        if (val.type != bwded::JsonVal::kStr || !is_hex_sha256(val.s)) {
            cleanup_staging();
            if (err) *err = "invalid sha256 in staged data_manifest.json for: " + rel;
            return false;
        }
        if (rel == "nextmatch.json") {
            const fs::path nm_path = staged_nextmatch ? (stage_meta / "nextmatch.json") : (bundle / "nextmatch.json");
            if (!fs::is_regular_file(nm_path, ec) || bwded::sha256_file(nm_path) != val.s) {
                cleanup_staging();
                if (err) *err = "hash verification failed for nextmatch.json";
                return false;
            }
        } else if (rel.rfind("data/", 0) == 0) {
            const std::string fn = safe_data_filename(rel.substr(5));
            if (fn.empty() || fn == "botchat.default.txt") {
                cleanup_staging();
                if (err) *err = "unsafe data_manifest.json entry: " + rel;
                return false;
            }
            const fs::path fp = stage_data / fn;
            if (!fs::is_regular_file(fp, ec) || bwded::sha256_file(fp) != val.s) {
                cleanup_staging();
                if (err) *err = "hash verification failed for staged file: " + rel;
                return false;
            }
            expected_data_names.insert(fn);
        } else {
            cleanup_staging();
            if (err) *err = "disallowed path in staged data_manifest.json: " + rel;
            return false;
        }
    }

    // Remove any orphaned files in stage_data not present in the new data_manifest.json
    for (const auto& entry : fs::directory_iterator(stage_data, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string fn = entry.path().filename().string();
        if (expected_data_names.find(fn) == expected_data_names.end()) {
            fs::remove(entry.path(), ec);
            ec.clear();
        }
    }

    // Atomic directory swap: live_data -> old_data, stage_data -> live_data
    fs::remove_all(old_data, ec);
    ec.clear();
    const bool had_live = fs::exists(live_data, ec);
    if (had_live) {
        if (!MoveFileExW(live_data.c_str(), old_data.c_str(), MOVEFILE_WRITE_THROUGH)) {
            cleanup_staging();
            if (err) *err = "could not move existing data/ aside (check if game/server is open)";
            return false;
        }
    }
    if (!MoveFileExW(stage_data.c_str(), live_data.c_str(), MOVEFILE_WRITE_THROUGH)) {
        if (had_live) MoveFileExW(old_data.c_str(), live_data.c_str(), MOVEFILE_WRITE_THROUGH);
        cleanup_staging();
        if (err) *err = "could not swap staged data/ into place";
        return false;
    }

    if (staged_nextmatch) {
        MoveFileExW((stage_meta / "nextmatch.json").c_str(), (bundle / "nextmatch.json").c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    if (!MoveFileExW((stage_meta / "data_manifest.json").c_str(), (bundle / "data_manifest.json").c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        if (err) *err = "could not place new data_manifest.json";
        cleanup_staging();
        return false;
    }

    fs::remove_all(old_data, ec);
    fs::remove_all(stage_meta, ec);
    return true;
}

// Safely extract a Core-Portable.zip into <pluto_root>, preserving plugins/bwded/data/,
// nextmatch.json, and data_manifest.json.
inline bool apply_portable_core_zip(const fs::path& pluto_root, const fs::path& zip_path, std::string* err) {
    static const std::vector<std::string> kCoreExts = {
        ".dll", ".exe", ".bin", ".gsc", ".lua", ".iwd", ".txt", ".json", ".md"
    };
    const fs::path stage_root = pluto_root / "plugins" / "bwded" / ".core_staging";
    std::error_code ec;
    fs::remove_all(stage_root, ec);
    ec.clear();
    fs::create_directories(stage_root, ec);

    auto cleanup = [&]() {
        std::error_code cec;
        fs::remove_all(stage_root, cec);
    };

    bwr_zip::ZipReader zr;
    if (!zr.open(zip_path, err)) {
        cleanup();
        return false;
    }

    std::vector<std::string> extracted_rels;
    for (const auto& e : zr.entries()) {
        if (e.is_dir) continue;
        if (!is_safe_zip_member_path(e.name, kCoreExts, /*allow_license_noext=*/true)) {
            cleanup();
            if (err) *err = "rejected unsafe core zip member: " + e.name;
            return false;
        }
        // Core portable archives must never overwrite Map Data Pack files.
        if (e.name.rfind("plugins/bwded/data/", 0) == 0 ||
            e.name == "plugins/bwded/data_manifest.json" ||
            e.name == "plugins/bwded/nextmatch.json") {
            continue;
        }
        std::vector<uint8_t> bytes;
        if (!zr.read_entry(e, &bytes, err)) {
            cleanup();
            return false;
        }
        const fs::path dst = stage_root / e.name;
        fs::create_directories(dst.parent_path(), ec);
        std::ofstream out(dst, std::ios::binary | std::ios::trunc);
        if (!out) {
            cleanup();
            if (err) *err = "failed staging core file: " + e.name;
            return false;
        }
        if (!bytes.empty()) {
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        out.flush();
        if (!out) {
            cleanup();
            if (err) *err = "failed flushing staged core file: " + e.name;
            return false;
        }
        extracted_rels.push_back(e.name);
    }
    zr.close();

    // Verify staged plugins/bwded/manifest.json hashes before touching live files
    const fs::path staged_mf = stage_root / "plugins" / "bwded" / "manifest.json";
    std::string mf_txt;
    bwded::JsonVal mj;
    if (!bwded::read_file_text(staged_mf, &mf_txt) ||
        !bwded::json_parse(mf_txt, &mj) || mj.type != bwded::JsonVal::kObj ||
        mj.obj.find("files") == mj.obj.end() || mj.obj["files"].type != bwded::JsonVal::kObj) {
        cleanup();
        if (err) *err = "Core-Portable archive missing valid plugins/bwded/manifest.json";
        return false;
    }
    for (const auto& [rel, val] : mj.obj["files"].obj) {
        if (val.type != bwded::JsonVal::kStr || !is_hex_sha256(val.s)) {
            cleanup();
            if (err) *err = "invalid core manifest hash for: " + rel;
            return false;
        }
        const fs::path fp = stage_root / "plugins" / "bwded" / rel;
        if (!fs::is_regular_file(fp, ec) || bwded::sha256_file(fp) != val.s) {
            cleanup();
            if (err) *err = "core manifest hash verification failed for: " + rel;
            return false;
        }
    }

    // Atomically move each staged file into pluto_root (manifest.json last)
    for (const auto& rel : extracted_rels) {
        if (rel == "plugins/bwded/manifest.json") continue;
        const fs::path src = stage_root / rel;
        const fs::path dst = pluto_root / rel;
        fs::create_directories(dst.parent_path(), ec);
        if (!MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            cleanup();
            if (err) *err = "could not replace file (in use?): " + rel;
            return false;
        }
    }
    if (!MoveFileExW(staged_mf.c_str(), (pluto_root / "plugins" / "bwded" / "manifest.json").c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        cleanup();
        if (err) *err = "could not replace plugins/bwded/manifest.json";
        return false;
    }
    cleanup();
    return true;
}

// ------------------------------------------------------------------ process wait & MW3 LAN relaunch

// Returns true when the running bwr-updater.exe resides inside <pluto_root>/plugins/bwded/
// (and has not yet handed off to a %TEMP% copy), so Core updates never try to overwrite
// their own locked executable file.
inline bool needs_self_copy_for_apply(const fs::path& self_exe, const fs::path& pluto_root,
                                      bool already_self_copied) {
    if (already_self_copied || self_exe.empty() || pluto_root.empty()) return false;
    std::error_code ec1, ec2;
    const fs::path norm_exe = fs::weakly_canonical(self_exe, ec1);
    const fs::path norm_bundle = fs::weakly_canonical(pluto_root / "plugins" / "bwded", ec2);
    const std::string exe_low = ascii_lower_str((ec1 ? self_exe : norm_exe).generic_string());
    std::string bundle_low = ascii_lower_str((ec2 ? (pluto_root / "plugins" / "bwded") : norm_bundle).generic_string());
    if (!bundle_low.empty() && bundle_low.back() != '/') bundle_low.push_back('/');
    return !bundle_low.empty() && exe_low.rfind(bundle_low, 0) == 0;
}

// Process names that must exit cleanly before applying a BWR update.
// Deliberately excludes plutonium.exe / plutonium-launcher-win32.exe so leaving the
// Plutonium launcher open never blocks silent in-game updates.
inline bool is_blocking_bwr_process_name(const std::string& exe_name) {
    const std::string base = bwded::exe_basename_lower(exe_name);
    return base == "plutonium-bootstrapper-win32.exe" ||
           base == "iw5mp.exe" ||
           base == "bwded-host.exe";
}

inline std::vector<std::pair<uint32_t, std::string>> find_blocking_bwr_processes(
    uint32_t wait_pid = 0, uint32_t exclude_pid = 0) {
    std::vector<std::pair<uint32_t, std::string>> found;
    if (wait_pid != 0 && wait_pid != exclude_pid && bwded::pid_alive(wait_pid)) {
        found.emplace_back(wait_pid, "MW3 (PID " + std::to_string(wait_pid) + ")");
    }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return found;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            const uint32_t pid = static_cast<uint32_t>(pe.th32ProcessID);
            if (pid == exclude_pid) continue;
            std::string name;
            for (const wchar_t* w = pe.szExeFile; *w != L'\0'; ++w) {
                name.push_back(*w < 0x80 ? static_cast<char>(*w) : '?');
            }
            if (is_blocking_bwr_process_name(name)) {
                bool dup = false;
                for (const auto& kv : found) {
                    if (kv.first == pid) { dup = true; break; }
                }
                if (!dup) found.emplace_back(pid, name);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

// Wait up to timeout_ms for MW3 and bwded-host.exe to exit cleanly. NEVER force-kills.
inline bool wait_for_bwr_processes_to_exit(uint32_t wait_pid, uint32_t timeout_ms,
                                           std::vector<std::string>* still_running = nullptr) {
    const uint32_t self_pid = GetCurrentProcessId();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        const auto procs = find_blocking_bwr_processes(wait_pid, self_pid);
        if (procs.empty()) return true;
        if (std::chrono::steady_clock::now() >= deadline) {
            if (still_running) {
                still_running->clear();
                for (const auto& kv : procs) still_running->push_back(kv.second);
            }
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

// Sanitize an IW5 LAN player name (matches bwded::sanitize_relaunch_name).
// Trims outer ASCII whitespace, rejects control chars (<0x20, 0x7F), quotes, semicolons,
// backslashes, and newlines, truncates cleanly to <=32 UTF-8 bytes, and skips empty or
// default "Unknown Soldier" (case-insensitive).
inline std::string sanitize_relaunch_name(const std::string& raw) {
    size_t b = 0;
    size_t e = raw.size();
    while (b < e && (raw[b] == ' ' || raw[b] == '\t')) ++b;
    while (e > b && (raw[e - 1] == ' ' || raw[e - 1] == '\t')) --e;
    if (b >= e) return {};

    std::string s = raw.substr(b, e - b);
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F || c == '"' || c == ';' || c == '\\') {
            return {};
        }
    }

    if (s.size() > 32) {
        size_t cut = 32;
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
        s.resize(cut);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    }
    if (s.empty()) return {};

    std::string lower;
    lower.reserve(s.size());
    for (unsigned char c : s) {
        lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c));
    }
    if (lower == "unknown soldier") return {};
    return s;
}

inline bool is_safe_relaunch_name(const std::string& name) {
    return !name.empty() && sanitize_relaunch_name(name) == name;
}

inline std::string resolve_effective_relaunch_name(const std::string& cli_name,
                                                   const std::string& prefs_name) {
    const std::string clean_cli = sanitize_relaunch_name(cli_name);
    if (!clean_cli.empty()) return clean_cli;
    return sanitize_relaunch_name(prefs_name);
}

struct RelaunchSpec {
    std::vector<std::string> argv;
    fs::path cwd;
    DWORD creation_flags = CREATE_NEW_CONSOLE | CREATE_NEW_PROCESS_GROUP;
    bool inherit_handles = false;
};

// Verified against plutonium-launcher-win32.exe (0x44c3be / 0x263018):
// Signed-in Plutonium LAN mode launches plutonium-bootstrapper-win32.exe with
// `-lan +name <player_name>` (IW5 Cbuf_AddEarlyCommands sets the `name` dvar).
inline bool build_relaunch_spec(const fs::path& pluto_root, const std::string& game_dir,
                                const std::string& fs_game, RelaunchSpec* out, std::string* err,
                                const std::string& relaunch_name = "") {
    if (pluto_root.empty()) {
        if (err) *err = "missing Plutonium root directory";
        return false;
    }
    if (game_dir.empty()) {
        if (err) *err = "missing MW3 game directory";
        return false;
    }
    if (!bwded::is_safe_fs_game(fs_game)) {
        if (err) *err = "unsafe fs_game mod folder: " + fs_game;
        return false;
    }
    const fs::path boot = pluto_root / "bin" / bwded::kPlutoniumGameExe;
    RelaunchSpec spec;
    spec.cwd = pluto_root;
    spec.creation_flags = CREATE_NEW_CONSOLE | CREATE_NEW_PROCESS_GROUP;
    spec.inherit_handles = false;
    spec.argv = {
        boot.string(),
        "iw5mp",
        game_dir,
        "-lan",
        "-no-upnp",
    };
    const std::string clean_name = sanitize_relaunch_name(relaunch_name);
    if (!clean_name.empty()) {
        spec.argv.push_back("+name");
        spec.argv.push_back(clean_name);
    }
    if (!fs_game.empty()) {
        spec.argv.push_back("+set");
        spec.argv.push_back("fs_game");
        spec.argv.push_back(fs_game);
    }
    *out = std::move(spec);
    return true;
}

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring quote_win_arg_w(const std::wstring& a, bool force_quote = false) {
    if (!force_quote && !a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring out = L"\"";
    size_t bs = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++bs;
        } else if (c == L'"') {
            out.append(bs * 2 + 1, L'\\');
            out.push_back(L'"');
            bs = 0;
        } else {
            out.append(bs, L'\\');
            bs = 0;
            out.push_back(c);
        }
    }
    out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return out;
}

inline std::vector<std::wstring> build_trampoline_args(const fs::path& target_exe,
                                                       uint32_t parent_pid,
                                                       const fs::path& root,
                                                       const fs::path& state_dir,
                                                       uint32_t wait_pid,
                                                       const std::string& relaunch_game_dir,
                                                       const std::string& fs_game,
                                                       const std::string& relaunch_name = "") {
    std::vector<std::wstring> args = {
        target_exe.wstring(),
        L"--apply",
        L"--self-copied",
        L"--wait-parent-pid", std::to_wstring(parent_pid),
        L"--root", root.wstring(),
        L"--state-dir", state_dir.wstring(),
    };
    if (wait_pid != 0) {
        args.push_back(L"--wait-pid");
        args.push_back(std::to_wstring(wait_pid));
    }
    if (!relaunch_game_dir.empty()) {
        args.push_back(L"--relaunch-game-dir");
        args.push_back(utf8_to_wide(relaunch_game_dir));
    }
    if (!fs_game.empty()) {
        args.push_back(L"--fs-game");
        args.push_back(utf8_to_wide(fs_game));
    }
    const std::string clean_name = sanitize_relaunch_name(relaunch_name);
    if (!clean_name.empty()) {
        args.push_back(L"--relaunch-name");
        args.push_back(utf8_to_wide(clean_name));
    }
    return args;
}

inline std::wstring format_relaunch_cmdline_w(const RelaunchSpec& spec) {
    std::wstring cmdline;
    for (size_t i = 0; i < spec.argv.size(); ++i) {
        if (i) cmdline.push_back(L' ');
        const std::wstring w = utf8_to_wide(spec.argv[i]);
        // Force-quote the value after "+name" if it contains '+' so IW5 Com_ParseCommandLine
        // does not split the player name into a second console command.
        const bool is_name_val = (i > 0 && spec.argv[i - 1] == "+name");
        const bool need_plus_quote = is_name_val && (w.find(L'+') != std::wstring::npos);
        cmdline += quote_win_arg_w(w, need_plus_quote);
    }
    return cmdline;
}

inline bool launch_mw3_lan(const RelaunchSpec& spec, std::string* err) {
    if (spec.argv.empty()) {
        if (err) *err = "empty relaunch argv";
        return false;
    }
    std::error_code ec;
    if (!fs::is_regular_file(fs::path(spec.argv[0]), ec)) {
        if (err) *err = "Plutonium bootstrapper not found: " + spec.argv[0];
        return false;
    }
    const std::wstring cmdline = format_relaunch_cmdline_w(spec);
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    const std::wstring cwd_w = spec.cwd.wstring();
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr,
                        spec.inherit_handles ? TRUE : FALSE, spec.creation_flags,
                        nullptr, cwd_w.empty() ? nullptr : cwd_w.c_str(), &si, &pi)) {
        if (err) *err = "CreateProcessW failed launching MW3 (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

}  // namespace bwr_updater
