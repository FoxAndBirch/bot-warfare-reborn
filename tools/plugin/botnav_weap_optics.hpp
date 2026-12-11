#pragma once
// botnav_weap_optics.hpp -- Pure SSE2 SEH-guarded POD weapon/optic resolver for IW5.
//
// Requires <cstdint>, <cstring> (and MSVC __try/__except) already included at global scope
// (included inside botnav_plugin.cpp via botnav_eyes_glue.inl; ZERO system headers here).
//
// IW5 engine struct offsets (iw5mp.exe):
//   - 0x008DF9C0: WeaponCompleteDef*[256]   (+0x00 name, +0x10 scopes*, +0x14 underbarrels*,
//                                            +0x18 others*, +0x48 fAdsZoomFov, +0x78 altWeaponIdx)
//   - 0x008DFD88: WeaponDef*[256]           (+0x3F8 overlay -> +0x10 reticle [wd+0x408=1032],
//                                            +0x774 can_ads, +0x776 has_varzoom)
//   - 0x00430130 + 0x004300F0: 3-slot attachment walk over wid bits 12..20
//                              (att+0x10 alt_flag, +0x24 bool_ov*, +0x48 ads_primary*,
//                               +0x4C ads_alt*, +0x5C overlay*, +0x84 fov_mult, +0x88 alt_fov_mult,
//                               +0xA1 is_hybrid)
//   - 0x004365C0 + 0x00438630: overlay scope reticle (*(int32*)(overlay + 0x10) != 0)
//   - 0x00434C10 + 0x00434520: attachment-resolved ADS zoom FOV * multipliers
//   - 0x004318B0: can_ads (wd+0x774 / att[+0x24]+0)
//   - 0x00431BB0 + 0x0042FB40 + 0x0042F310: Variable Zoom 25/15/8 deg
//                                           (ps+0x274[15] -> ps+0x2B0 + i*0x0C + 8; override DAT_01BA0E80)
//
// ZERO direct game calls -> ZERO x87 ST(0) instructions (x87check: 0) & full null-pointer safety!

namespace weapoptics {

constexpr std::uintptr_t kWeapCompleteDefs   = 0x008DF9C0u;
constexpr std::uintptr_t kWeapDefs           = 0x008DFD88u;
constexpr std::uintptr_t kVarZoomDvarPtrAddr = 0x01BA0E80u;
constexpr std::uint32_t  kPsWeaponsBase      = 0x274u;  // uint32_t[15]
constexpr std::uint32_t  kPsWeaponStateBase  = 0x2B0u;  // 15 x 0x0C bytes (+8 = int32 varzoom stage 0..2)
constexpr std::uint32_t  kPsWeaponStateOvrd  = 0x358u;  // 0x42F310 override slot when DAT_01BA0E80+0xC != 0
constexpr int            kPsWeaponSlots      = 15;
constexpr std::size_t    kCacheCapacity      = 64u;

struct WeapOpticInfo {
    std::uint32_t wid = 0u;
    bool          is_alt = false;
    bool          valid = false;
    bool          can_ads = true;          // 0x4318b0
    bool          has_varzoom = false;     // 0x431bb0
    std::uint8_t  overlay_reticle = 0u;    // 0x4365c0 (+0x10 != 0 -> Sniper/Thermal black-mask)
    float         base_ads_fov_deg = 0.0f; // 0x434c10 + 0x434520
    // Pure POD ViewKick, CenterSpeed, FireTime & Attachment Clarity fields
    float         hip_pitch_min = 0.0f;    // 0x436110 (wd+0x5F0..0x5FC * att+0x94, ovrd att[+0x58][0..3])
    float         hip_pitch_max = 0.0f;
    float         hip_yaw_min = 0.0f;
    float         hip_yaw_max = 0.0f;
    float         ads_pitch_min = 0.0f;    // 0x436110 (wd+0x5AC..0x5B8 * att+0x94, ovrd att[+0x58][5..8])
    float         ads_pitch_max = 0.0f;
    float         ads_yaw_min = 0.0f;
    float         ads_yaw_max = 0.0f;
    float         hip_center_speed = 1500.0f; // 0x436300 (wcd+0x70 * att+0x98, ovrd att[+0x58]+0x10)
    float         ads_center_speed = 1500.0f; // 0x436460 (wcd+0x6C * att+0x98, ovrd att[+0x58]+0x24)
    std::int32_t  fire_time_ms = 100;         // 0x432db0 + 0x430480 key=3 (wcd+0x5C * att+0x7C)
    std::int32_t  fire_time_akimbo_ms = 100;  // 0x432db0 (wcd+0x60 * att+0x7C)
    float         clarity_mult = 1.0f;        // 0x430130 attachment name: RDS/Holo 0.55, ACOG/HAMR 1.25, Silencer 0.80, Iron 1.00
    bool          is_silenced = false;        // 0x430130 attachment or weapon name carries "silencer"
    std::int32_t  weap_type = 0;              // 0x436E30: 1=bullet, 2=grenade, 3=projectile (wd+0x2C / att+0x0C)
    std::int32_t  weap_class = 0;             // 0x436ED0: 1=sniper, 2=mg, 4=spread, 6=item, 7=rocketlauncher (wd+0x30 / att+0x10)
    std::uint8_t  logged_mask = 0u;        // bit 0: base logged; bits 1..3: varzoom stage 0..2; bit 4: recoil weap logged
    char          weap_name[48] = {};
    char          full_weap_name[96] = {}; // base + "_<att0>_<att1>_<att2>" (lowercase, for GunReachCache / Weapon Lab lookup)
};

struct LiveOpticOut {
    float        raw_ads_fov_deg = 0.0f;   // raw IW5 4:3 ADS FOV (0x434c10 / 0x42fb40 VarZoom 25/15/8)
    float        ads_zoom_fov_deg = 0.0f;  // 16:9 horiz FOV for open sights; raw FOV for black-mask scopes; 0 if !can_ads
    std::uint8_t ads_overlay_reticle = 0u; // !=0 => Sniper/Thermal full-screen black-mask
    float        ads_lens_half_deg = 0.0f; // 4.0f (8 deg VarZoom stage 2) or 7.5f (standard overlay), else 0
    std::int8_t  varzoom_stage = -1;       // -1 = non-varzoom, 0 = 25 deg, 1 = 15 deg, 2 = 8 deg
    bool         can_ads = true;
    bool         newly_logged = false;     // true once per unique (wid, is_alt[, vz_stage]) for startup diagnostic
    bool         recoil_newly_logged = false;
    float        hip_pitch_min = 0.0f;
    float        hip_pitch_max = 0.0f;
    float        hip_yaw_min = 0.0f;
    float        hip_yaw_max = 0.0f;
    float        ads_pitch_min = 0.0f;
    float        ads_pitch_max = 0.0f;
    float        ads_yaw_min = 0.0f;
    float        ads_yaw_max = 0.0f;
    float        hip_center_speed = 1500.0f;
    float        ads_center_speed = 1500.0f;
    std::int32_t fire_time_ms = 100;
    std::int32_t fire_time_akimbo_ms = 100;
    float        clarity_mult = 1.0f;
    bool         is_silenced = false;
    std::int32_t weap_type = 0;
    std::int32_t weap_class = 0;
    char         weap_name[48] = {};
    char         full_weap_name[96] = {};  // attachment-tagged lowercase name (e.g. iw5_acr_mp_silencer, iw5_mk46_mp_grip)
};

inline float fov_4x3_to_16x9_deg(float fov43_deg) {
    if (!(fov43_deg > 1.0f && fov43_deg < 170.0f)) return 0.0f;
    constexpr float kDeg2Rad = 3.14159265358979323846f / 180.0f;
    constexpr float kRad2Deg = 180.0f / 3.14159265358979323846f;
    const float t = std::tan(fov43_deg * 0.5f * kDeg2Rad) * (4.0f / 3.0f);
    const float h = 2.0f * std::atan(t) * kRad2Deg;
    return (h > 1.0f && h < 175.0f && h == h) ? h : fov43_deg;
}

inline WeapOpticInfo g_cache[kCacheCapacity] = {};
inline std::size_t   g_cache_count = 0u;

inline void reset_cache() {
    for (std::size_t i = 0u; i < kCacheCapacity; ++i) {
        g_cache[i] = WeapOpticInfo{};
    }
    g_cache_count = 0u;
}

inline void push_att_slot(std::uintptr_t att, std::uintptr_t out[3]) {
    if (att == 0u) return;
    if (out[0] == 0u) {
        out[0] = att;
    } else if (out[1] == 0u) {
        out[1] = att;
    } else {
        out[2] = att;
    }
}

// Pure POD SEH-guarded mirror of 0x430130 + 0x4300F0 + 0x4365C0 + 0x434C10 + 0x434520 + 0x4318B0 + 0x431BB0.
inline bool seh_resolve_static_pod(std::uint32_t wid, bool is_alt, WeapOpticInfo* out, long* seh_faults) {
    *out = WeapOpticInfo{};
    out->wid = wid;
    out->is_alt = is_alt;
    const std::uint32_t idx = wid & 0xFFu;
    if (idx == 0u) return false;

    __try {
        const std::uintptr_t base_wcd = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + idx * 4u);
        if (base_wcd == 0u) return false;

        // Read base name safely for non-iw5_ check & diagnostic logging
        const char* bnm = *reinterpret_cast<const char* const*>(base_wcd);
        const bool is_iw5 = (bnm != nullptr && bnm[0] == 'i' && bnm[1] == 'w' && bnm[2] == '5' && bnm[3] == '_');
        if (bnm != nullptr) {
            std::size_t k = 0u;
            for (; k + 1u < sizeof(out->weap_name) && bnm[k] != '\0'; ++k) {
                out->weap_name[k] = bnm[k];
            }
            out->weap_name[k] = '\0';
        }

        // Resolve eff_idx (0x434c10 / 0x4318b0 / 0x431bb0 / 0x4365c0)
        std::uint32_t eff_idx = idx;
        const std::uint32_t alt_w = *reinterpret_cast<const std::uint32_t*>(base_wcd + 0x78u);
        if (is_alt && !is_iw5 && (alt_w & 0xFFu) != 0u) {
            eff_idx = alt_w & 0xFFu;
        }
        const std::uintptr_t wcd_eff = *reinterpret_cast<const std::uintptr_t*>(kWeapCompleteDefs + eff_idx * 4u);
        const std::uintptr_t wd_eff  = *reinterpret_cast<const std::uintptr_t*>(kWeapDefs + eff_idx * 4u);
        if (wcd_eff == 0u || wd_eff == 0u) return false;

        // Exact 0x4300F0 + 0x430130 3-slot attachment walk
        std::uintptr_t atts[3] = {0u, 0u, 0u};
        const std::uint32_t u = (wid >> 15u) & 3u;
        std::uintptr_t ub_att = 0u;
        if (u != 0u) {
            const std::uintptr_t ub_arr = *reinterpret_cast<const std::uintptr_t*>(base_wcd + 0x14u);
            if (ub_arr != 0u) {
                ub_att = *reinterpret_cast<const std::uintptr_t*>(ub_arr + (u - 1u) * 4u);
            }
        }
        const bool ub_has_alt = (ub_att != 0u) && (*reinterpret_cast<const std::int32_t*>(ub_att + 0x10u) != 0);
        const bool has_alt_4300f0 = ub_has_alt || (alt_w != 0u);
        const bool alt_active = is_alt && has_alt_4300f0;

        bool early_ub_only = false;
        if (ub_has_alt && alt_active) {
            const std::uint8_t is_hybrid = *reinterpret_cast<const std::uint8_t*>(ub_att + 0xA1u);
            if (is_hybrid == 0u) {
                atts[0] = ub_att;
                early_ub_only = true;
            }
        }
        if (!early_ub_only) {
            const std::uint32_t s = (wid >> 12u) & 7u;
            if (s != 0u) {
                const std::uintptr_t sc_arr = *reinterpret_cast<const std::uintptr_t*>(base_wcd + 0x10u);
                if (sc_arr != 0u) {
                    atts[0] = *reinterpret_cast<const std::uintptr_t*>(sc_arr + (s - 1u) * 4u);
                }
            }
            const std::uint32_t o = (wid >> 17u) & 0xFu;
            if (o != 0u) {
                const std::uintptr_t ot_arr = *reinterpret_cast<const std::uintptr_t*>(base_wcd + 0x18u);
                if (ot_arr != 0u) {
                    for (std::uint32_t bit = 0u; bit < 4u; ++bit) {
                        if ((o & (1u << bit)) != 0u) {
                            const std::uintptr_t a = *reinterpret_cast<const std::uintptr_t*>(ot_arr + bit * 4u);
                            push_att_slot(a, atts);
                        }
                    }
                }
            }
            if (ub_att != 0u) {
                if (!ub_has_alt) {
                    push_att_slot(ub_att, atts);
                } else {
                    const std::uintptr_t p4c = *reinterpret_cast<const std::uintptr_t*>(ub_att + 0x4Cu);
                    const float m88 = *reinterpret_cast<const float*>(ub_att + 0x88u);
                    if (p4c != 0u || (m88 != 1.0f && m88 != 0.0f)) {
                        push_att_slot(ub_att, atts);
                    }
                }
            }
        }

        // 0x436E30 (weapType: wd+0x2C / att+0x0C) & 0x436ED0 (weapClass: wd+0x30 / att+0x10)
        std::int32_t wtype = *reinterpret_cast<const std::int32_t*>(wd_eff + 0x2Cu);
        std::int32_t wclass = *reinterpret_cast<const std::int32_t*>(wd_eff + 0x30u);
        for (int i = 0; i < 3; ++i) {
            if (atts[i] == 0u) continue;
            const std::int32_t ot = *reinterpret_cast<const std::int32_t*>(atts[i] + 0x0Cu);
            if (ot != 0) { wtype = ot; break; }
        }
        for (int i = 0; i < 3; ++i) {
            if (atts[i] == 0u) continue;
            const std::int32_t oc = *reinterpret_cast<const std::int32_t*>(atts[i] + 0x10u);
            if (oc != 0) { wclass = oc; break; }
        }
        out->weap_type = wtype;
        out->weap_class = wclass;

        // 0x4318B0 (can_ads) & 0x431BB0 (has_varzoom)
        bool can_ads = (*reinterpret_cast<const std::uint8_t*>(wd_eff + 0x774u) != 0u);
        bool has_vz  = (*reinterpret_cast<const std::uint8_t*>(wd_eff + 0x776u) != 0u);
        for (int i = 0; i < 3; ++i) {
            if (atts[i] == 0u) continue;
            const std::uintptr_t p24 = *reinterpret_cast<const std::uintptr_t*>(atts[i] + 0x24u);
            if (p24 != 0u) {
                can_ads = (*reinterpret_cast<const std::uint8_t*>(p24 + 0u) != 0u);
                has_vz  = (*reinterpret_cast<const std::uint8_t*>(p24 + 5u) != 0u);
                break;
            }
        }
        out->can_ads = can_ads;
        out->has_varzoom = has_vz;

        // 0x4365C0 (+0x10 overlay reticle: != 0 -> full-screen Sniper/Thermal black-mask)
        std::uintptr_t ov_ptr = 0u;
        for (int i = 0; i < 3; ++i) {
            if (atts[i] == 0u) continue;
            const std::uintptr_t p5c = *reinterpret_cast<const std::uintptr_t*>(atts[i] + 0x5Cu);
            if (p5c != 0u) {
                ov_ptr = p5c;
                break;
            }
        }
        if (ov_ptr == 0u) {
            ov_ptr = wd_eff + 0x3F8u;
        }
        const std::int32_t ret_val = *reinterpret_cast<const std::int32_t*>(ov_ptr + 0x10u);
        out->overlay_reticle = (ret_val != 0) ? 1u : 0u;

        // 0x434C10 + 0x434520 (attachment-resolved fAdsZoomFov * multipliers)
        float fov = *reinterpret_cast<const float*>(wcd_eff + 0x48u);
        float mult = 1.0f;
        for (int i = 0; i < 3; ++i) {
            const std::uintptr_t a = atts[i];
            if (a == 0u) continue;
            const bool hyb = (*reinterpret_cast<const std::uint8_t*>(a + 0xA1u) != 0u);
            if (!hyb || is_alt) {
                const float m84 = *reinterpret_cast<const float*>(a + 0x84u);
                if (m84 > 0.0f && m84 == m84) {
                    mult *= m84;
                }
            } else {
                const std::uintptr_t p4c = *reinterpret_cast<const std::uintptr_t*>(a + 0x4Cu);
                const float m88 = *reinterpret_cast<const float*>(a + 0x88u);
                if (p4c == 0u && m88 != 1.0f && m88 != 0.0f && m88 == m88) {
                    mult *= m88;
                }
            }
        }
        for (int i = 0; i < 3; ++i) {
            const std::uintptr_t a = atts[i];
            if (a == 0u) continue;
            const bool hyb = (*reinterpret_cast<const std::uint8_t*>(a + 0xA1u) != 0u);
            const std::uintptr_t ads_ptr = (!hyb || is_alt)
                ? *reinterpret_cast<const std::uintptr_t*>(a + 0x48u)
                : *reinterpret_cast<const std::uintptr_t*>(a + 0x4Cu);
            if (ads_ptr != 0u) {
                const float ov_fov = *reinterpret_cast<const float*>(ads_ptr + 0x1Cu);
                if (ov_fov > 0.0f && ov_fov == ov_fov) {
                    fov = ov_fov;
                }
                break;
            }
        }
        const float final_fov = fov * mult;
        out->base_ads_fov_deg = (final_fov > 1.0f && final_fov < 170.0f && final_fov == final_fov) ? final_fov : 0.0f;

        // 0x436110 ViewKick bounds: wd+0x5F0..0x5FC (hip), wd+0x5AC..0x5B8 (ADS),
        // scaled by product of non-zero att+0x94, overridden by first att[+0x58] (p[0..3] hip, p[5..8] ADS).
        float h_pmin = *reinterpret_cast<const float*>(wd_eff + 0x5F0u);
        float h_pmax = *reinterpret_cast<const float*>(wd_eff + 0x5F4u);
        float h_ymin = *reinterpret_cast<const float*>(wd_eff + 0x5F8u);
        float h_ymax = *reinterpret_cast<const float*>(wd_eff + 0x5FCu);
        float a_pmin = *reinterpret_cast<const float*>(wd_eff + 0x5ACu);
        float a_pmax = *reinterpret_cast<const float*>(wd_eff + 0x5B0u);
        float a_ymin = *reinterpret_cast<const float*>(wd_eff + 0x5B4u);
        float a_ymax = *reinterpret_cast<const float*>(wd_eff + 0x5B8u);
        float vk_mult = 1.0f;
        float cs_mult = 1.0f;
        float ft_mult = 1.0f;
        std::uintptr_t ov_p58 = 0u;
        float clarity = 1.0f;
        bool silenced = false;
        std::size_t fn_pos = 0u;
        if (out->weap_name[0] != '\0') {
            char wlow[48] = {};
            std::size_t wk = 0u;
            for (; wk + 1u < sizeof(wlow) && out->weap_name[wk] != '\0'; ++wk) {
                const char ch = out->weap_name[wk];
                wlow[wk] = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
                if (fn_pos + 1u < sizeof(out->full_weap_name)) out->full_weap_name[fn_pos++] = wlow[wk];
            }
            wlow[wk] = '\0';
            out->full_weap_name[fn_pos] = '\0';
            if (std::strstr(wlow, "silencer") != nullptr) silenced = true;
        }
        for (int i = 0; i < 3; ++i) {
            const std::uintptr_t a = atts[i];
            if (a == 0u) continue;
            const float m94 = *reinterpret_cast<const float*>(a + 0x94u);
            if (m94 != 0.0f && m94 == m94) vk_mult *= m94;
            const float m98 = *reinterpret_cast<const float*>(a + 0x98u);
            if (m98 != 0.0f && m98 == m98) cs_mult *= m98;
            const float m7c = *reinterpret_cast<const float*>(a + 0x7Cu);
            if (m7c > 0.05f && m7c < 5.0f && m7c == m7c) ft_mult *= m7c;  //
            if (ov_p58 == 0u) {
                const std::uintptr_t p58 = *reinterpret_cast<const std::uintptr_t*>(a + 0x58u);
                if (p58 != 0u) ov_p58 = p58;
            }
            // 0x430130 attachment clarity tag (att+0x00 szInternalName)
            const char* anm = *reinterpret_cast<const char* const*>(a);
            if (anm != nullptr) {
                char low[32] = {};
                std::size_t k = 0u;
                for (; k + 1u < sizeof(low) && anm[k] != '\0'; ++k) {
                    const char ch = anm[k];
                    low[k] = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : ch;
                }
                low[k] = '\0';
                if (k > 0u && fn_pos > 0u && fn_pos + 1u + k < sizeof(out->full_weap_name)) {
                    out->full_weap_name[fn_pos++] = '_';
                    for (std::size_t j = 0u; j < k; ++j) out->full_weap_name[fn_pos++] = low[j];
                    out->full_weap_name[fn_pos] = '\0';
                }
                const bool hyb = (*reinterpret_cast<const std::uint8_t*>(a + 0xA1u) != 0u);
                if (hyb || std::strstr(low, "hybrid") != nullptr || std::strstr(low, "hamr") != nullptr) {
                    clarity *= is_alt ? 0.55f : 1.25f;
                } else if (std::strstr(low, "reflex") != nullptr || std::strstr(low, "eotech") != nullptr ||
                           std::strstr(low, "reddot") != nullptr || std::strstr(low, "holo") != nullptr) {
                    clarity *= 0.55f;
                } else if (std::strstr(low, "acog") != nullptr) {
                    clarity *= 1.25f;
                }
                if (std::strstr(low, "silencer") != nullptr) {
                    clarity *= 0.80f;
                    silenced = true;
                }
            }
        }
        if (clarity < 0.35f) clarity = 0.35f;
        if (clarity > 1.50f) clarity = 1.50f;
        out->clarity_mult = clarity;
        out->is_silenced = silenced;

        // 0x436300 (hip wcd+0x70) & 0x436460 (ADS wcd+0x6C) ViewKick centerSpeed
        float hip_cs = *reinterpret_cast<const float*>(wcd_eff + 0x70u);
        float ads_cs = *reinterpret_cast<const float*>(wcd_eff + 0x6Cu);
        if (ov_p58 != 0u) {
            const float* pf = reinterpret_cast<const float*>(ov_p58);
            h_pmin = pf[0]; h_pmax = pf[1]; h_ymin = pf[2]; h_ymax = pf[3];
            hip_cs = pf[4];  // +0x10
            a_pmin = pf[5]; a_pmax = pf[6]; a_ymin = pf[7]; a_ymax = pf[8];
            ads_cs = pf[9];  // +0x24
        }
        auto fin_or = [](float v, float fb) -> float { return (v == v && v > -1e5f && v < 1e5f) ? v : fb; };
        out->hip_pitch_min = fin_or(h_pmin * vk_mult, 0.0f);
        out->hip_pitch_max = fin_or(h_pmax * vk_mult, 0.0f);
        out->hip_yaw_min   = fin_or(h_ymin * vk_mult, 0.0f);
        out->hip_yaw_max   = fin_or(h_ymax * vk_mult, 0.0f);
        out->ads_pitch_min = fin_or(a_pmin * vk_mult, 0.0f);
        out->ads_pitch_max = fin_or(a_pmax * vk_mult, 0.0f);
        out->ads_yaw_min   = fin_or(a_ymin * vk_mult, 0.0f);
        out->ads_yaw_max   = fin_or(a_ymax * vk_mult, 0.0f);
        const float hcs = hip_cs * cs_mult;
        const float acs = ads_cs * cs_mult;
        out->hip_center_speed = (hcs > 10.0f && hcs < 50000.0f && hcs == hcs) ? hcs : 1500.0f;
        out->ads_center_speed = (acs > 10.0f && acs < 50000.0f && acs == acs) ? acs : 1500.0f;

        // 0x432DB0 + 0x430480: 24-byte attachment time-override table (key == 3)
        // Encode attachment IDs identically to 0x430390: scope (1..7), underbarrel (8/16/24), others (0x20..0x100)
        std::uint32_t aids[3] = {0u, 0u, 0u};
        auto push_aid = [&aids](std::uint32_t v) {
            if (v == 0u) return;
            if (aids[0] == 0u) aids[0] = v;
            else if (aids[1] == 0u) aids[1] = v;
            else aids[2] = v;
        };
        push_aid((wid >> 12u) & 7u);
        push_aid(((wid >> 15u) & 3u) * 8u);
        const std::uint32_t obits = (wid >> 17u) & 0xFu;
        if (obits & 1u) push_aid(0x20u);
        if (obits & 2u) push_aid(0x40u);
        if (obits & 4u) push_aid(0x80u);
        if (obits & 8u) push_aid(0x100u);

        std::int32_t ft_override = 0;
        if (aids[0] != 0u) {
            const std::uint32_t ov_cnt = *reinterpret_cast<const std::uint32_t*>(wcd_eff + 0x20u);
            const std::uintptr_t ov_tbl = *reinterpret_cast<const std::uintptr_t*>(wcd_eff + 0x24u);
            if (ov_tbl != 0u && ov_cnt > 0u && ov_cnt <= 256u) {
                std::uint32_t best_match = 0u;
                for (std::uint32_t ei = 0u; ei < ov_cnt; ++ei) {
                    const std::uintptr_t e = ov_tbl + static_cast<std::uintptr_t>(ei) * 24u;
                    const std::int32_t key = *reinterpret_cast<const std::int32_t*>(e + 0x0Cu);
                    if (key != 3) continue;
                    const std::uint32_t a1 = *reinterpret_cast<const std::uint16_t*>(e + 0x00u);
                    const std::uint32_t a2 = *reinterpret_cast<const std::uint16_t*>(e + 0x02u);
                    std::uint32_t mc = 0u;
                    if (a1 != 0u && (a1 == aids[0] || a1 == aids[1] || a1 == aids[2])) ++mc;
                    if (a2 != 0u && (a2 == aids[0] || a2 == aids[1] || a2 == aids[2])) ++mc;
                    if (mc > best_match) {
                        best_match = mc;
                        ft_override = *reinterpret_cast<const std::int32_t*>(e + (is_alt ? 0x14u : 0x10u));
                    }
                }
            }
        }
        const std::int32_t base_ft = (ft_override > 0) ? ft_override : *reinterpret_cast<const std::int32_t*>(wcd_eff + 0x5Cu);
        const std::int32_t base_ft_ak = *reinterpret_cast<const std::int32_t*>(wcd_eff + 0x60u);
        auto clamp_ft = [](float fms) -> std::int32_t {
            if (!(fms > 1.0f && fms < 10000.0f && fms == fms)) return 100;
            const std::int32_t ms = static_cast<std::int32_t>(fms + 0.5f);
            return (ms < 30) ? 30 : ((ms > 2500) ? 2500 : ms);
        };
        out->fire_time_ms = clamp_ft(static_cast<float>(base_ft) * ft_mult);
        out->fire_time_akimbo_ms = clamp_ft(static_cast<float>(base_ft_ak > 0 ? base_ft_ak : base_ft) * ft_mult);

        out->valid = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (seh_faults) InterlockedIncrement(seh_faults);
        *out = WeapOpticInfo{};
        out->wid = wid;
        out->is_alt = is_alt;
        return false;
    }
}

// Pure POD SEH-guarded mirror of 0x42F310 + 0x42FB40 live Variable Zoom stage lookup (0=25, 1=15, 2=8 deg).
inline int seh_read_varzoom_stage_pod(std::uintptr_t cl, std::uint32_t wid, long* seh_faults) {
    if (cl == 0u || (wid & 0xFFu) == 0u) return 0;
    __try {
        std::uintptr_t entry = 0u;
        const std::uintptr_t dvar = *reinterpret_cast<const std::uintptr_t*>(kVarZoomDvarPtrAddr);
        if (dvar != 0u && *reinterpret_cast<const std::uint8_t*>(dvar + 0xCu) != 0u) {
            entry = cl + kPsWeaponStateOvrd;
        } else {
            for (int i = 0; i < kPsWeaponSlots; ++i) {
                const std::uint32_t sw = *reinterpret_cast<const std::uint32_t*>(
                    cl + kPsWeaponsBase + static_cast<std::uintptr_t>(i) * 4u);
                if (sw == wid) {
                    entry = cl + kPsWeaponStateBase + static_cast<std::uintptr_t>(i) * 0xCu;
                    break;
                }
            }
        }
        if (entry == 0u) return 0;  // null-guard
        const std::int32_t st = *reinterpret_cast<const std::int32_t*>(entry + 8u);
        return (st < 0) ? 0 : ((st > 2) ? 2 : static_cast<int>(st));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (seh_faults) InterlockedIncrement(seh_faults);
        return 0;
    }
}

// Resolve cached static optic info + live varzoom stage for (cl, wid, is_alt).
inline LiveOpticOut resolve_live(std::uintptr_t cl, std::uint32_t wid, bool is_alt, long* seh_faults,
                                 bool claim_recoil_diag = false) {
    LiveOpticOut out{};
    if ((wid & 0xFFu) == 0u) return out;

    WeapOpticInfo* slot = nullptr;
    for (std::size_t i = 0u; i < g_cache_count; ++i) {
        if (g_cache[i].wid == wid && g_cache[i].is_alt == is_alt) {
            slot = &g_cache[i];
            break;
        }
    }
    WeapOpticInfo tmp{};
    if (slot == nullptr) {
        seh_resolve_static_pod(wid, is_alt, &tmp, seh_faults);
        if (g_cache_count < kCacheCapacity) {
            g_cache[g_cache_count] = tmp;
            slot = &g_cache[g_cache_count];
            ++g_cache_count;
        } else {
            slot = &tmp;
        }
    }
    if (!slot->valid) return out;

    out.can_ads = slot->can_ads;
    out.ads_overlay_reticle = slot->overlay_reticle;
    out.hip_pitch_min = slot->hip_pitch_min;
    out.hip_pitch_max = slot->hip_pitch_max;
    out.hip_yaw_min = slot->hip_yaw_min;
    out.hip_yaw_max = slot->hip_yaw_max;
    out.ads_pitch_min = slot->ads_pitch_min;
    out.ads_pitch_max = slot->ads_pitch_max;
    out.ads_yaw_min = slot->ads_yaw_min;
    out.ads_yaw_max = slot->ads_yaw_max;
    out.hip_center_speed = slot->hip_center_speed;
    out.ads_center_speed = slot->ads_center_speed;
    out.fire_time_ms = slot->fire_time_ms;
    out.fire_time_akimbo_ms = slot->fire_time_akimbo_ms;
    out.clarity_mult = slot->clarity_mult;
    out.is_silenced = slot->is_silenced;
    out.weap_type = slot->weap_type;
    out.weap_class = slot->weap_class;
    std::memcpy(out.weap_name, slot->weap_name, sizeof(out.weap_name));
    std::memcpy(out.full_weap_name, slot->full_weap_name, sizeof(out.full_weap_name));

    if (!slot->can_ads) {
        out.raw_ads_fov_deg = 0.0f;
        out.ads_zoom_fov_deg = 0.0f;
        out.varzoom_stage = -1;
    } else if (slot->has_varzoom) {
        static constexpr float kVarZoomFov[3] = {25.0f, 15.0f, 8.0f};
        const int st = seh_read_varzoom_stage_pod(cl, wid, seh_faults);
        out.varzoom_stage = static_cast<std::int8_t>(st);
        out.raw_ads_fov_deg = kVarZoomFov[st];
        out.ads_zoom_fov_deg = (out.ads_overlay_reticle != 0u)
            ? out.raw_ads_fov_deg
            : fov_4x3_to_16x9_deg(out.raw_ads_fov_deg);
    } else {
        out.varzoom_stage = -1;
        out.raw_ads_fov_deg = slot->base_ads_fov_deg;
        out.ads_zoom_fov_deg = (out.ads_overlay_reticle != 0u)
            ? out.raw_ads_fov_deg
            : fov_4x3_to_16x9_deg(out.raw_ads_fov_deg);
    }

    if (out.ads_overlay_reticle != 0u) {
        if (out.varzoom_stage == 2) {
            out.ads_lens_half_deg = 4.0f;  // 8 deg Variable Zoom stage 2
        } else {
            out.ads_lens_half_deg = 7.5f;  // standard Sniper / Thermal overlay lens half-angle
        }
    }

    const std::uint8_t log_bit = (out.varzoom_stage >= 0 && out.varzoom_stage <= 2)
        ? static_cast<std::uint8_t>(1u << (1 + out.varzoom_stage))
        : static_cast<std::uint8_t>(1u);
    if ((slot->logged_mask & log_bit) == 0u) {
        slot->logged_mask |= log_bit;
        out.newly_logged = true;
    }
    if (claim_recoil_diag && (slot->logged_mask & 0x10u) == 0u) {
        slot->logged_mask |= 0x10u;
        out.recoil_newly_logged = true;
    }
    return out;
}

}  // namespace weapoptics
