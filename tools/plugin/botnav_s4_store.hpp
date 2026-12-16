#pragma once
#include "hal/game_traits.hpp"
// botnav_s4_store.hpp -- Stage S4-A + S4-B/S5a-B native state store.
// Pure C++20 header (no Windows or engine headers) so host unit + mutant selftests
// compile and verify 100% of production logic before any DLL build or server run.
//
// Three lifetimes:
//   - L1 (level-scoped): map-scoped team/world tables (bot_flagways,
//     bot_intent.trouble, bot_hotspots). Reset on game-shutdown, map-init, plugin-shutdown.
//   - T1 (ent 0..17): per-round / per-connection state (bot_delivery_last, bot_pres,
//     aim_response, bot_kc). Reset on game-shutdown, map-init, plugin-shutdown, and per-ent
//     on player connect/disconnect (humans + bots).
//   - T2 (monotonic uint32_t s4_tok): cross-round pers state (choose_ring,
//     bot_identity, kit_snap, kit_class[0..14], mm_hunch, skill, behavior). Preserved
//     across S&D round restarts (freeScripts==0 / same-map map-init), cleared on map change
//     or plugin-shutdown, LRU-bounded at kMaxTokens=256 with strictly monotonic next_tok_.
//
// COFF section budget note: uses compact std::vector / std::array only (NO unordered_map/map).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace botnav::s4 {

constexpr int kMaxEnts = botnav::hal::GameTraits::kMaxClients;
constexpr std::size_t kMaxPresRing = 15;
constexpr std::size_t kMaxChooseRing = 3;
constexpr int kMaxKitSlots = 15;
constexpr std::size_t kMaxTokens = 256;

constexpr std::uint32_t kAimFlagModel      = 1u << 0;
constexpr std::uint32_t kAimFlagRespProbe  = 1u << 1;
constexpr std::uint32_t kAimFlagFireProbe  = 1u << 2;

struct TypedVal {
    enum class Kind : std::uint8_t { Undef = 0, Int = 1, Float = 2, Str = 3 };
    Kind kind = Kind::Undef;
    std::int32_t i = 0;
    float f = 0.0f;
    std::string s;

    static TypedVal make_undef() { return TypedVal{}; }
    static TypedVal make_int(std::int32_t v) { TypedVal t; t.kind = Kind::Int; t.i = v; return t; }
    static TypedVal make_float(float v) { TypedVal t; t.kind = Kind::Float; t.f = v; return t; }
    static TypedVal make_str(std::string v) { TypedVal t; t.kind = Kind::Str; t.s = std::move(v); return t; }

    bool operator==(const TypedVal& o) const {
        if (kind != o.kind) return false;
        switch (kind) {
            case Kind::Undef: return true;
            case Kind::Int:   return i == o.i;
            case Kind::Float: return f == o.f;
            case Kind::Str:   return s == o.s;
        }
        return false;
    }
    bool operator!=(const TypedVal& o) const { return !(*this == o); }
};

inline float angle_clamp_180(float deg) {
    // Matches IW5 GSC angleclamp180: wrap to [-180, 180).
    float x = std::fmod(deg + 180.0f, 360.0f);
    if (x < 0.0f) x += 360.0f;
    return x - 180.0f;
}

// --------------------------------------------------------------- T1: DeliveryLast
struct DeliveryRecord {
    bool valid = false;
    std::int32_t conn_serial = 0;
    std::int32_t stamp = 0;
    std::string klass;
    std::string curclass;
    std::string kind;
    std::string primary;
    std::string secondary;
    bool build_def = false;
    std::int32_t build = 0;
    std::array<std::int32_t, 7> rules{};
    std::array<TypedVal, 13> base_facts{};
    std::vector<std::pair<std::int32_t, std::string>> dyn_facts;

    bool equal_payload(const DeliveryRecord& o) const {
        return conn_serial == o.conn_serial &&
               stamp == o.stamp &&
               klass == o.klass &&
               curclass == o.curclass &&
               kind == o.kind &&
               primary == o.primary &&
               secondary == o.secondary &&
               build_def == o.build_def &&
               (!build_def || build == o.build) &&
               rules == o.rules &&
               base_facts == o.base_facts &&
               dyn_facts == o.dyn_facts;
    }
};

// --------------------------------------------------------------- T1: PresRing
struct PresEntry {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    std::int32_t t = 0;
    std::int32_t f = 0;
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

// --------------------------------------------------------------- T1: AimResponse
struct AimRespState {
    bool initialized = false;
    std::int32_t life = -1;            // rState[0]
    std::int32_t last_t = 0;           // rState[2]
    float bearing = 0.0f;              // rState[3]
    float rate = -99999.0f;            // rState[4]
    float abs_error = 0.0f;            // rState[5]
    std::int32_t start_t = 0;          // rState[6]
    std::int32_t deadline_t = 0;       // rState[7]
    std::int32_t phase = 0;            // rState[8]
    float gain = 1.0f;                 // rState[9]
    std::int32_t pending_desired = 0;  // rState[10]
    std::int32_t pending_t = 0;        // rState[11]
    std::int32_t episode = 0;          // rState[12]
    std::int32_t last_print_t = -500;  // rState[13]
    std::int32_t desired = 0;          // rState[14]
    std::int32_t rev_dir = 0;          // rState[15]
    std::int32_t rev_t = 0;            // rState[16]
    std::int32_t inelig_t = -1;        // rState[17]
    bool subject_def = false;          // isdefined(rState[18])
    std::int32_t subject = 0;          // rState[18]
};

struct AimRespIn {
    std::int32_t now = 0;
    std::int32_t life = 0;
    bool eligible = false;
    bool subject_def = false;
    std::int32_t subject = 0;
    bool has_prev_ent = false;
    bool same_ent = false;
    float bearing = 0.0f;
    float abs_error = 0.0f;
    float wy = 0.0f;
    std::int32_t duration_ms = 300;
    float sweep = 0.92f;
    float track = 1.04f;
    std::uint32_t flags = 0;
};

struct AimRespOut {
    float used = 1.0f;
    float shadow = 1.0f;
    bool should_print = false;
    const char* event_str = "sample";
    std::int32_t phase = 0;
    std::int32_t request = 0;
    std::int32_t episode = 0;
    std::int32_t start_t = 0;
    std::int32_t deadline_t = 0;
    std::int32_t gap = 0;
    std::int32_t history = 0;
    std::int32_t rev = 0;
    float rate = -99999.0f;
    float prev_rate = -99999.0f;
};

// --------------------------------------------------------------- T2: Identity
struct BotIdentity {
    bool valid = false;
    std::int32_t mode = 0;
    float spread = 0.0f;
    std::int32_t maximum = 0;
    float human_mean = 0.0f;
    float human_spread = 0.0f;
    std::int32_t human_count = 0;
    float noise = 0.0f;
    std::int32_t rank = 0;
    std::int32_t xp = 0;
    std::int32_t prestige_mode = 0;
    std::int32_t prestige = 0;
    std::string title;
    std::string icon;
    std::int32_t born = 0;
    std::int32_t generation = 0;
};

// --------------------------------------------------------------- T2: KitClass
struct KitWeapon {
    TypedVal weapon;
    TypedVal buff;
    TypedVal camo;
    TypedVal reticle;
    std::array<TypedVal, 2> atts;
};

struct KitRecord {
    std::uint32_t rev = 0;  // 0 == absent; monotonic >= 1 when present
    std::array<KitWeapon, 2> weapons;
    // Perks indices in GSC: 0, 1, 2, 3, 5, 6
    std::array<TypedVal, 6> perks;
    TypedVal deathstreak;
    std::array<TypedVal, 3> streaks;
};

// --------------------------------------------------------------- L1: Flagways / Trouble / Hotspots (S4-B / S5a-B)
struct FlagWay {
    std::string lab;
    std::string src;
    std::int32_t len = 0;
    std::string near_str;
    std::int32_t near0 = -1;
    std::int32_t brg = 0;
    std::vector<std::int32_t> way;
    bool spots_set = false;
    std::vector<std::int32_t> spots;
};

struct TroubleEntry {
    Vec3f pos{};
    Vec3f from{};
    std::int32_t t = 0;
    std::string kind;
    std::int32_t who_ent = -1;
    std::int32_t who_conn = -1;
};

struct HotspotEntry {
    std::int32_t id = 0;
    Vec3f origin{};
    std::int32_t deaths = 0;
    std::int32_t kills = 0;
    Vec3f watch_from{};
    std::int32_t last = 0;
    std::int32_t nade_time = 0;
    std::int32_t nade_score = 0;
    std::int32_t said = 0;
};

constexpr int kMaxFlagways = 48;
constexpr int kMaxTrouble = 8;
constexpr int kMaxHotspots = 64;

struct TroubleRing {
    TroubleEntry entries[kMaxTrouble]{};
    int count = 0;
    void clear() { count = 0; }
};

struct HotspotList {
    HotspotEntry entries[kMaxHotspots]{};
    int count = 0;
    void clear() { count = 0; }
};

struct L1State {
    FlagWay flagways[kMaxFlagways]{};
    int flagway_count = 0;
    TroubleRing trouble[2]{};
    HotspotList hotspots[2]{};
    std::int32_t hotspot_serial = 0;

    void reset() {
        for (int i = 0; i < flagway_count; ++i) flagways[i] = FlagWay{};
        flagway_count = 0;
        trouble[0].clear();
        trouble[1].clear();
        hotspots[0].clear();
        hotspots[1].clear();
        hotspot_serial = 0;
    }
};

// --------------------------------------------------------------- T1: BotKc (B7)
struct BotKcRecord {
    bool valid = false;
    std::int32_t seq = 0;
    std::int32_t t = 0;
    std::int32_t cam = 0;
    std::string why;
    TypedVal k;
    bool has_at = false;
    Vec3f at{};
    bool has_last = false;
    Vec3f last{};
    std::int32_t yaw = 0;
    std::string gun;
    std::int32_t pre = 2500;
    std::int32_t post = 2000;
    std::int32_t tip = 0;
    std::int32_t spot = 0;
    std::int32_t as = 0;
    std::int32_t kn = -1;
    std::int32_t sw = 0;
};

// --------------------------------------------------------------- T2: MmHunch (B6)
struct MmHunchRecord {
    bool valid = false;
    std::int32_t epoch = 0;
    Vec3f pos{};
    float conf = 0.0f;
    std::int32_t evid_t = 0;
    std::string src;
    std::int32_t rec_id = -1;
    std::int32_t live = 0;
    std::int32_t seed_t = 0;
    std::string team;
};

struct T1Slot {
    DeliveryRecord deliv_last;
    DeliveryRecord deliv_staged;
    std::vector<PresEntry> pres;
    AimRespState aim;
    BotKcRecord kc;

    void reset() {
        deliv_last = DeliveryRecord{};
        deliv_staged = DeliveryRecord{};
        pres.clear();
        aim = AimRespState{};
        kc = BotKcRecord{};
    }
};

struct T2Slot {
    std::uint32_t tok = 0;
    std::uint64_t lru_tick = 0;
    // Slice 5: choose_ring (sorted unique link keys per slot)
    std::vector<std::vector<std::int32_t>> choose_ring;
    std::vector<std::int32_t> ring_staged;
    // Slice 6: bot_identity
    BotIdentity identity;
    // Slice 7: kit_snap
    bool snap_committed = false;
    std::vector<std::pair<std::string, TypedVal>> snap;
    // Slice 8: kit_class[0..14]
    std::array<KitRecord, kMaxKitSlots> kits{};
    KitRecord kit_staged{};
    std::int32_t kit_staged_idx = -1;
    // S4-B B6: mm_hunch
    MmHunchRecord hunch;
    // S4-B B8: skill / behavior maps
    std::vector<std::pair<std::string, TypedVal>> skill;
    std::vector<std::pair<std::string, TypedVal>> behavior;
};

class Store {
public:
    Store() = default;

    // ---- Lifecycle ----
    void reset_t1_all() {
        for (auto& s : t1_) s.reset();
    }

    void reset_t1_ent(int ent) {
#ifdef S4_MUTANT_SKIP_T1_DISCONNECT_RESET
        (void)ent;
        return;
#else
        if (ent >= 0 && ent < kMaxEnts) t1_[static_cast<std::size_t>(ent)].reset();
#endif
    }

    void on_map_init(const std::string& mapname) {
        l1_.reset();
        reset_t1_all();
        if (!last_map_.empty() && !mapname.empty() && mapname != last_map_) {
            t2_.clear();
        }
        if (!mapname.empty()) last_map_ = mapname;
    }

    void on_game_shutdown(int /*free_scripts*/) {
        // S&D round restarts call on_game_shutdown(0) followed by on_map_init(same_map).
        // Always wipe L1 and T1; preserve T2 across round restarts.
        l1_.reset();
        reset_t1_all();
#ifdef S4_MUTANT_WIPE_T2_ON_SD_ROUND
        t2_.clear();
#endif
#ifdef S4_MUTANT_SKILL_WIPE_ON_SD
        for (auto& s : t2_) {
            s.skill.clear();
            s.behavior.clear();
        }
#endif
    }

    void on_plugin_shutdown() {
        l1_.reset();
        reset_t1_all();
        t2_.clear();
        last_map_.clear();
    }

    std::uint32_t alloc_token() {
        const std::uint32_t tok = ++next_tok_;
        if (tok == 0) {
            next_tok_ = 1;
        }
        const std::uint32_t id = next_tok_;
        if (t2_.size() >= kMaxTokens) {
            evict_lru();
        }
        T2Slot slot{};
        slot.tok = id;
        slot.lru_tick = ++lru_clock_;
        t2_.push_back(std::move(slot));
        return id;
    }

    bool has_token(std::uint32_t tok) const {
        return find_t2_const(tok) != nullptr;
    }

    std::size_t t2_size() const { return t2_.size(); }

    // ---- Slice 2: bot_delivery_last ----
    bool deliv_stage(int ent, std::int32_t conn_serial, std::int32_t stamp,
                     std::string klass, std::string curclass, std::string kind,
                     std::string primary, std::string secondary,
                     bool build_def, std::int32_t build,
                     const std::array<std::int32_t, 7>& rules) {
        if (ent < 0 || ent >= kMaxEnts) return false;
        auto& st = t1_[static_cast<std::size_t>(ent)].deliv_staged;
        st = DeliveryRecord{};
        st.valid = true;
        st.conn_serial = conn_serial;
        st.stamp = stamp;
        st.klass = std::move(klass);
        st.curclass = std::move(curclass);
        st.kind = std::move(kind);
        st.primary = std::move(primary);
        st.secondary = std::move(secondary);
        st.build_def = build_def;
        st.build = build;
        st.rules = rules;
        return true;
    }

    bool deliv_set_base(int ent, const std::array<TypedVal, 13>& base_facts) {
        if (ent < 0 || ent >= kMaxEnts) return false;
        t1_[static_cast<std::size_t>(ent)].deliv_staged.base_facts = base_facts;
        return true;
    }

    bool deliv_append_dyn(int ent, std::int32_t tag, const std::vector<std::string>& items) {
        if (ent < 0 || ent >= kMaxEnts) return false;
        auto& d = t1_[static_cast<std::size_t>(ent)].deliv_staged.dyn_facts;
#ifdef S4_MUTANT_TRUNCATE_DYN_PERKS
        d.clear();
#endif
        for (const auto& s : items) d.emplace_back(tag, s);
        return true;
    }

    bool deliv_compare(int ent) const {
        if (ent < 0 || ent >= kMaxEnts) return false;
        const auto& slot = t1_[static_cast<std::size_t>(ent)];
        if (!slot.deliv_last.valid || !slot.deliv_staged.valid) return false;
        return slot.deliv_last.equal_payload(slot.deliv_staged);
    }

    bool deliv_commit(int ent) {
        if (ent < 0 || ent >= kMaxEnts) return false;
        auto& slot = t1_[static_cast<std::size_t>(ent)];
        if (!slot.deliv_staged.valid) return false;
        slot.deliv_last = slot.deliv_staged;
        slot.deliv_last.valid = true;
        return true;
    }

    // ---- Slice 3: bot_pres ----
    bool pres_add(int ent, float x, float y, float z, std::int32_t now, std::int32_t died,
                  bool lr_def, std::int32_t lr_t, bool ph_def, std::int32_t ph_t) {
        if (ent < 0 || ent >= kMaxEnts) return false;
        auto& ring = t1_[static_cast<std::size_t>(ent)].pres;
        const std::int32_t last = ring.empty() ? 0 : ring.back().t;
        std::int32_t f = died ? 1 : 0;
        if ((lr_def && lr_t > last) || (ph_def && ph_t > last)) f = 1;
        if (ring.size() >= kMaxPresRing) {
            ring.erase(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(ring.size() - (kMaxPresRing - 1)));
        }
        ring.push_back(PresEntry{x, y, z, now, f});
        return true;
    }

    bool pres_safe(int ent, std::int32_t now, std::int32_t life, const Vec3f* pts, int n_pts) const {
        if (ent < 0 || ent >= kMaxEnts || !pts || n_pts <= 0) return false;
        const auto& ring = t1_[static_cast<std::size_t>(ent)].pres;
        constexpr float kRadSq = 300.0f * 300.0f;
        for (const auto& e : ring) {
            if (e.f || (now - e.t) >= life) continue;
            for (int j = 0; j < n_pts; ++j) {
                const float dx = e.x - pts[j].x;
                const float dy = e.y - pts[j].y;
                const float dz = e.z - pts[j].z;
                if (dx * dx + dy * dy + dz * dz <= kRadSq) return true;
            }
        }
        return false;
    }

    std::size_t pres_size(int ent) const {
        if (ent < 0 || ent >= kMaxEnts) return 0;
        return t1_[static_cast<std::size_t>(ent)].pres.size();
    }

    // ---- Slice 4: aim_response ----
    void aim_resp_clear(int ent) {
        if (ent >= 0 && ent < kMaxEnts) t1_[static_cast<std::size_t>(ent)].aim = AimRespState{};
    }

    AimRespOut aim_resp_step(int ent, const AimRespIn& in) {
        AimRespOut out{};
        if (ent < 0 || ent >= kMaxEnts) return out;
        auto& st = t1_[static_cast<std::size_t>(ent)].aim;
        if (!st.initialized) {
            st = AimRespState{};
            st.initialized = true;
            st.life = -1;
            st.last_t = in.now;
            st.rate = -99999.0f;
            st.gain = 1.0f;
            st.last_print_t = -500;
            st.inelig_t = -1;
        }
        const std::int32_t gap = in.now - st.last_t;
        std::int32_t history = 0;
        float rate = -99999.0f;
        float prev_rate = -99999.0f;
        std::int32_t rev = 0;
        const char* ev = "sample";
        const std::int32_t prev_phase = st.phase;

        std::int32_t delta = gap;
        if (delta <= 0 || delta > 100) delta = 50;
        float slew = static_cast<float>(delta) / 100.0f;
        if (slew > 1.0f) slew = 1.0f;

        std::int32_t dur = in.duration_ms;
        if (dur < 100) dur = 100;
        if (dur > 500) dur = 500;

        if (in.eligible) {
            const bool same_subj = st.subject_def && in.subject_def && (st.subject == in.subject);
            const bool same = (st.life == in.life) && in.has_prev_ent && in.same_ent &&
                              same_subj && (gap > 0) && (gap <= 100);
            const bool is_new = !same;
            const bool active = st.deadline_t > in.now;
            if (same) {
                history = 1;
                rate = angle_clamp_180(in.bearing - st.bearing) * 1000.0f / static_cast<float>(gap);
                prev_rate = st.rate;
                if (prev_rate != -99999.0f && std::fabs(prev_rate) >= 10.0f &&
                    std::fabs(rate) >= 10.0f && (prev_rate * rate < 0.0f)) {
                    st.rev_dir = (rate < 0.0f) ? -1 : 1;
                    st.rev_t = in.now;
                }
                if (st.rev_dir != 0) {
                    if (rate * static_cast<float>(st.rev_dir) < 10.0f) {
                        st.rev_dir = 0;
                    } else if (in.now - st.rev_t >= 100) {
                        rev = 1;
                        st.rev_dir = 0;
                    }
                }
            }
            std::int32_t desired = 2;
            if (in.abs_error <= 5.0f && std::fabs(in.wy) < 90.0f && (!history || std::fabs(rate) < 10.0f)) {
                desired = 0;
            } else if (in.abs_error >= 30.0f || std::fabs(in.wy) >= 180.0f) {
                desired = 1;
            }
            const bool cross = same && (in.abs_error >= 30.0f) && (st.abs_error < 30.0f);
            if (is_new || cross || rev) {
                ev = "start";
                // Exact _bot_aim.gsc:636-638: gap <= 100 (without gap > 0), and (!same_ent || same_subj)
                if (active && in.has_prev_ent && st.life == in.life && gap <= 100 &&
                    (!in.same_ent || same_subj)) {
                    ev = "interrupt";
                } else {
                    st.gain = 1.0f;
                }
                st.start_t = in.now;
                st.deadline_t = in.now + dur;
                st.episode++;
                st.phase = (ev[0] == 'i') ? 3 : desired;
                st.desired = desired;
                st.pending_desired = desired;
                st.pending_t = in.now;
                if (is_new) st.rev_dir = 0;
            } else if (desired != st.desired) {
                if (desired != st.pending_desired) {
                    st.pending_desired = desired;
                    st.pending_t = in.now;
                }
                if (desired != 2 || (in.now - st.pending_t) >= 100) {
                    st.desired = desired;
                    st.phase = desired;
                    ev = "phase";
                }
            } else {
                st.pending_desired = desired;
                st.pending_t = in.now;
                if (st.phase == 3) st.phase = desired;
            }
            st.life = in.life;
            st.subject_def = in.subject_def;
            st.subject = in.subject;
            st.bearing = in.bearing;
            st.rate = rate;
            st.abs_error = in.abs_error;
            st.inelig_t = -1;

            float u = static_cast<float>(st.deadline_t - in.now) / static_cast<float>(dur);
            if (u < 0.0f) u = 0.0f;
            if (u > 1.0f) u = 1.0f;
            float req = 1.0f;
            if (st.desired == 1) {
                req = in.sweep;
                if (req < 0.90f) req = 0.90f;
                if (req > 1.0f) req = 1.0f;
            } else if (st.desired == 2) {
                req = in.track;
                if (req < 1.0f) req = 1.0f;
                if (req > 1.10f) req = 1.10f;
            }
            const float desired_gain = 1.0f + (req - 1.0f) * u * u * (3.0f - 2.0f * u);
            st.gain += (desired_gain - st.gain) * slew;
            if (st.desired == 0 || in.now >= st.deadline_t + 100) st.gain = 1.0f;
        } else {
            ev = "ineligible";
            if (st.inelig_t < 0) st.inelig_t = in.now;
            st.rate = -99999.0f;
            st.phase = 0;
            st.desired = 0;
            st.rev_dir = 0;
            st.deadline_t = st.inelig_t;
            st.gain += (1.0f - st.gain) * slew;
            if (in.now >= st.inelig_t + 100 || st.life != in.life) st.gain = 1.0f;
        }

        const bool resp_model = (in.flags & kAimFlagModel) != 0;
#ifdef S4_MUTANT_AIM_PRINT_ON_FIREPROBE
        const bool resp_probe = (in.flags & (kAimFlagRespProbe | kAimFlagFireProbe)) != 0;
#else
        const bool resp_probe = (in.flags & kAimFlagRespProbe) != 0;
#endif
        float used = 1.0f;
        if (resp_model && in.eligible) used = st.gain;

        std::int32_t every = 500;
        if (in.eligible && in.now <= st.start_t + 400) every = 50;
        bool should_print = false;
        if (resp_probe && ((in.now - st.last_print_t) >= every ||
                           (in.eligible && (ev[0] != 's' || ev[1] != 'a' || prev_phase != st.phase)))) {
            st.last_print_t = in.now;
            should_print = true;
        }

        st.last_t = in.now;

        out.used = used;
        out.shadow = st.gain;
        out.should_print = should_print;
        out.event_str = ev;
        out.phase = st.phase;
        out.request = st.desired;
        out.episode = st.episode;
        out.start_t = st.start_t;
        out.deadline_t = st.deadline_t;
        out.gap = gap;
        out.history = history;
        out.rev = rev;
        out.rate = rate;
        out.prev_rate = prev_rate;
        return out;
    }

    // ---- Slice 5: choose_ring ----
    bool ring_begin(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s) return false;
        s->ring_staged.clear();
        return true;
    }

    bool ring_chunk(std::uint32_t tok, const std::int32_t* nodes, int count) {
        auto* s = touch_t2(tok);
        if (!s || !nodes || count < 0) return false;
        for (int i = 0; i < count; ++i) s->ring_staged.push_back(nodes[i]);
        return true;
    }

    std::int32_t ring_shared(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s || s->choose_ring.empty() || s->ring_staged.size() < 2) return 0;
        std::int32_t shared = 0;
        const auto& r = s->ring_staged;
        // Exact _bot_choose.gsc:582-594: DO NOT deduplicate candidate route r;
        // increment once per i = 1..r.size-1 if key exists in any stored ring slot.
#ifdef S4_MUTANT_DEDUP_CANDIDATE_RING
        std::vector<std::int32_t> seen_cand;
#endif
        for (std::size_t i = 1; i < r.size(); ++i) {
            const std::int32_t key = r[i] * 4096 + r[i - 1];
#ifdef S4_MUTANT_DEDUP_CANDIDATE_RING
            if (std::find(seen_cand.begin(), seen_cand.end(), key) != seen_cand.end()) continue;
            seen_cand.push_back(key);
#endif
            for (const auto& slot : s->choose_ring) {
                if (std::binary_search(slot.begin(), slot.end(), key)) {
                    ++shared;
                    break;
                }
            }
        }
        return shared;
    }

    bool ring_push(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s) return false;
        std::vector<std::int32_t> links;
        const auto& r = s->ring_staged;
        if (r.size() >= 2) {
            links.reserve(r.size() - 1);
            for (std::size_t i = r.size(); i > 1; --i) {
                links.push_back(r[i - 1] * 4096 + r[i - 2]);
            }
            std::sort(links.begin(), links.end());
            links.erase(std::unique(links.begin(), links.end()), links.end());
        }
        // Exact _bot_choose.gsc:749-758: ALWAYS push (even if empty when r.size < 2)
        // and evict oldest when size >= 3.
        if (s->choose_ring.size() >= kMaxChooseRing) {
            s->choose_ring.erase(s->choose_ring.begin());
        }
        s->choose_ring.push_back(std::move(links));
        return true;
    }

    // ---- Slice 6: bot_identity ----
    bool ident_set(std::uint32_t tok, const BotIdentity& id) {
        auto* s = touch_t2(tok);
        if (!s) return false;
        s->identity = id;
        s->identity.valid = true;
        return true;
    }

    const BotIdentity* ident_get(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s || !s->identity.valid) return nullptr;
        return &s->identity;
    }

    // ---- Slice 7: kit_snap ----
    bool snap_clear(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s) return false;
        s->snap_committed = false;
        s->snap.clear();
        return true;
    }

    bool snap_set(std::uint32_t tok, const std::string& key, TypedVal val) {
        auto* s = touch_t2(tok);
        if (!s) return false;
        for (auto it = s->snap.begin(); it != s->snap.end(); ++it) {
            if (it->first == key) {
                if (val.kind == TypedVal::Kind::Undef) {
                    s->snap.erase(it);
                } else {
                    it->second = std::move(val);
                }
                return true;
            }
        }
        if (val.kind != TypedVal::Kind::Undef) {
            s->snap.emplace_back(key, std::move(val));
        }
        return true;
    }

    bool snap_commit(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s) return false;
        s->snap_committed = true;
        return true;
    }

    bool snap_has(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        return s && s->snap_committed;
    }

    const TypedVal* snap_get(std::uint32_t tok, const std::string& key) {
        auto* s = touch_t2(tok);
        if (!s || !s->snap_committed) return nullptr;
        for (const auto& kv : s->snap) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    const std::vector<std::pair<std::string, TypedVal>>* snap_all(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s || !s->snap_committed) return nullptr;
        return &s->snap;
    }

    // ---- Slice 8: kit_class[0..14] ----
    bool kit_stage_weapon(std::uint32_t tok, int idx, int wslot, const KitWeapon& w) {
        auto* s = touch_t2(tok);
        if (!s || idx < 0 || idx >= kMaxKitSlots || (wslot != 0 && wslot != 1)) return false;
        if (s->kit_staged_idx != idx) {
            s->kit_staged = KitRecord{};
            s->kit_staged_idx = idx;
        }
        s->kit_staged.weapons[static_cast<std::size_t>(wslot)] = w;
        return true;
    }

    std::uint32_t kit_commit(std::uint32_t tok, int idx,
                             const std::array<TypedVal, 6>& perks,
                             const TypedVal& deathstreak,
                             const std::array<TypedVal, 3>& streaks) {
        auto* s = touch_t2(tok);
        if (!s || idx < 0 || idx >= kMaxKitSlots || s->kit_staged_idx != idx) return 0;
        s->kit_staged.perks = perks;
        s->kit_staged.deathstreak = deathstreak;
        s->kit_staged.streaks = streaks;
        s->kit_staged.rev = ++next_kit_rev_;
        if (s->kit_staged.rev == 0) s->kit_staged.rev = ++next_kit_rev_;
        s->kits[static_cast<std::size_t>(idx)] = s->kit_staged;
        s->kit_staged_idx = -1;
        return s->kits[static_cast<std::size_t>(idx)].rev;
    }

    std::uint32_t kit_rev(std::uint32_t tok, int idx) {
        auto* s = touch_t2(tok);
        if (!s) return 0;
        if (idx == -1) {
            for (const auto& k : s->kits) if (k.rev != 0) return 1;
            return 0;
        }
        if (idx < 0 || idx >= kMaxKitSlots) return 0;
        return s->kits[static_cast<std::size_t>(idx)].rev;
    }

    bool kit_drop(std::uint32_t tok, int idx) {
        auto* s = touch_t2(tok);
        if (!s || idx < 0 || idx >= kMaxKitSlots) return false;
        s->kits[static_cast<std::size_t>(idx)] = KitRecord{};
        return true;
    }

    bool kit_clear_from(std::uint32_t tok, int from_idx) {
        auto* s = touch_t2(tok);
        if (!s || from_idx < 0) return false;
        for (int i = from_idx; i < kMaxKitSlots; ++i) {
            s->kits[static_cast<std::size_t>(i)] = KitRecord{};
        }
        return true;
    }

    const KitRecord* kit_get(std::uint32_t tok, int idx) {
        auto* s = touch_t2(tok);
        if (!s || idx < 0 || idx >= kMaxKitSlots) return nullptr;
        const auto& k = s->kits[static_cast<std::size_t>(idx)];
        return k.rev != 0 ? &k : nullptr;
    }

    // For botnav_botchat_glue.inl::decode_view (kitnative receipt parity)
    bool kit_receipt(std::uint32_t tok, bool* out_has_snap, std::uint32_t* out_mask) const {
        const auto* s = find_t2_const(tok);
        if (!s) return false;
        if (out_has_snap) *out_has_snap = s->snap_committed;
        std::uint32_t mask = 0;
        if (s->snap_committed) {
            for (int slot = 0; slot < 13; ++slot) {
                const auto& k = s->kits[static_cast<std::size_t>(slot)];
                if (k.rev != 0 && k.weapons[0].weapon.kind == TypedVal::Kind::Str) {
                    mask |= (1u << slot);
                }
            }
        }
        if (out_mask) *out_mask = mask;
        return true;
    }

    // ---- Stage S4-B / Reserve S5a-B: L1 Flagways (B3) ----
    void fw_clear() {
        for (int i = 0; i < l1_.flagway_count; ++i) l1_.flagways[i] = FlagWay{};
        l1_.flagway_count = 0;
    }

    bool fw_set_meta(std::string lab, std::string src, std::int32_t len,
                     std::string near_str, std::int32_t near0, std::int32_t brg) {
        if (lab.empty() || src.empty()) return false;
        for (int i = 0; i < l1_.flagway_count; ++i) {
            auto& fw = l1_.flagways[i];
            if (fw.lab == lab && fw.src == src) {
                fw.len = len;
                fw.near_str = std::move(near_str);
                fw.near0 = near0;
                fw.brg = brg;
                fw.way.clear();
                fw.spots_set = false;
                fw.spots.clear();
                return true;
            }
        }
        if (l1_.flagway_count >= kMaxFlagways) return false;
        auto& fw = l1_.flagways[l1_.flagway_count++];
        fw = FlagWay{};
        fw.lab = std::move(lab);
        fw.src = std::move(src);
        fw.len = len;
        fw.near_str = std::move(near_str);
        fw.near0 = near0;
        fw.brg = brg;
        return true;
    }

    bool fw_append_way(const std::string& lab, const std::string& src,
                       const std::int32_t* nodes, int count) {
        if (!nodes || count < 0) return false;
        for (int i = 0; i < l1_.flagway_count; ++i) {
            auto& fw = l1_.flagways[i];
            if (fw.lab == lab && fw.src == src) {
                for (int k = 0; k < count; ++k) fw.way.push_back(nodes[k]);
                return true;
            }
        }
        return false;
    }

    bool fw_spots_begin(const std::string& lab, const std::string& src) {
        for (int i = 0; i < l1_.flagway_count; ++i) {
            auto& fw = l1_.flagways[i];
            if (fw.lab == lab && fw.src == src) {
                fw.spots_set = true;
                fw.spots.clear();
                return true;
            }
        }
        return false;
    }

    bool fw_append_spots(const std::string& lab, const std::string& src,
                         const std::int32_t* spots, int count) {
        if (!spots || count < 0) return false;
        for (int i = 0; i < l1_.flagway_count; ++i) {
            auto& fw = l1_.flagways[i];
            if (fw.lab == lab && fw.src == src) {
                fw.spots_set = true;
                for (int k = 0; k < count; ++k) fw.spots.push_back(spots[k]);
                return true;
            }
        }
        return false;
    }

    std::vector<std::string> fw_labs() const {
        std::vector<std::string> out;
        for (int i = 0; i < l1_.flagway_count; ++i) {
            const auto& lab = l1_.flagways[i].lab;
            bool seen = false;
            for (const auto& x : out) { if (x == lab) { seen = true; break; } }
            if (!seen) out.push_back(lab);
        }
        return out;
    }

    std::vector<std::string> fw_srcs(const std::string& lab) const {
        std::vector<std::string> out;
        for (int i = 0; i < l1_.flagway_count; ++i) {
            if (l1_.flagways[i].lab == lab) out.push_back(l1_.flagways[i].src);
        }
        return out;
    }

    const FlagWay* fw_get(const std::string& lab, const std::string& src) const {
        for (int i = 0; i < l1_.flagway_count; ++i) {
            if (l1_.flagways[i].lab == lab && l1_.flagways[i].src == src) return &l1_.flagways[i];
        }
        return nullptr;
    }

    // ---- Stage S4-B / Reserve S5a-B: L1 Intent Trouble (B4) ----
    void trb_clear() {
        l1_.trouble[0].clear();
        l1_.trouble[1].clear();
    }

    bool trb_add(int team_id, Vec3f pos, Vec3f from, std::int32_t t,
                 std::string kind, std::int32_t who_ent, std::int32_t who_conn) {
        if (team_id != 0 && team_id != 1) return false;
        auto& ring = l1_.trouble[team_id];
        if (ring.count >= kMaxTrouble) {
            for (int i = 1; i < kMaxTrouble; ++i) ring.entries[i - 1] = std::move(ring.entries[i]);
            ring.count = kMaxTrouble - 1;
        }
        ring.entries[ring.count++] = TroubleEntry{pos, from, t, std::move(kind), who_ent, who_conn};
        return true;
    }

    int trb_list(int team_id, std::int32_t now, std::int32_t max_age_ms,
                 std::int32_t excl_ent, std::int32_t excl_conn, TroubleEntry* out, int cap) const {
        int n_out = 0;
        if ((team_id != 0 && team_id != 1) || !out || cap <= 0) return 0;
        const auto& ring = l1_.trouble[team_id];
        for (int i = ring.count - 1; i >= 0 && n_out < cap; --i) {
            const auto& e = ring.entries[i];
            if (now - e.t >= max_age_ms) continue;
            if (excl_ent >= 0 && e.who_ent == excl_ent && e.who_conn == excl_conn) continue;
            out[n_out++] = e;
        }
        return n_out;
    }

    // ---- Stage S4-B / Reserve S5a-B: L1 Hotspots (B5) ----
    void hs_clear(int team_id) {
        if (team_id < 0) {
            l1_.hotspots[0].clear();
            l1_.hotspots[1].clear();
            l1_.hotspot_serial = 0;
            return;
        }
#ifdef S4_MUTANT_HS_NO_MEMCLEAR
        (void)team_id;
        return;
#else
        if (team_id == 0 || team_id == 1) {
            l1_.hotspots[team_id].clear();
        }
#endif
    }

    bool hs_record(int team_id, Vec3f origin, std::int32_t sign, bool has_wf, Vec3f wf,
                   std::int32_t now, std::int32_t max_spots) {
        if (team_id != 0 && team_id != 1) return false;
        auto& spots = l1_.hotspots[team_id];
        constexpr float kMergeSq = 320.0f * 320.0f;
        for (int i = 0; i < spots.count; ++i) {
            auto& sp = spots.entries[i];
            const float dx = sp.origin.x - origin.x;
            const float dy = sp.origin.y - origin.y;
            const float dz = sp.origin.z - origin.z;
            if (dx * dx + dy * dy + dz * dz > kMergeSq) continue;
            if (sign > 0) {
                if (sp.kills < 8) sp.kills += 1;
            } else {
                sp.deaths += 1;
                if (has_wf) {
                    sp.watch_from.x += (wf.x - sp.watch_from.x) * 0.35f;
                    sp.watch_from.y += (wf.y - sp.watch_from.y) * 0.35f;
                    sp.watch_from.z += (wf.z - sp.watch_from.z) * 0.35f;
                }
            }
            sp.last = now;
            sp.origin.x += (origin.x - sp.origin.x) * 0.25f;
            sp.origin.y += (origin.y - sp.origin.y) * 0.25f;
            sp.origin.z += (origin.z - sp.origin.z) * 0.25f;
            return true;
        }
        HotspotEntry sp{};
        sp.id = l1_.hotspot_serial++;
        sp.origin = origin;
        sp.watch_from = origin;
        sp.last = now;
        if (sign > 0) {
            sp.kills = 1;
        } else {
            sp.deaths = 1;
            if (has_wf) sp.watch_from = wf;
        }
        if (spots.count < kMaxHotspots) {
            spots.entries[spots.count++] = sp;
        }
        const int cap = (max_spots > 0 && max_spots < kMaxHotspots) ? max_spots : kMaxHotspots;
        if (spots.count > cap) {
            int worst = 0;
            for (int i = 1; i < spots.count; ++i) {
                const int mine = spots.entries[i].deaths + spots.entries[i].kills;
                const int theirs = spots.entries[worst].deaths + spots.entries[worst].kills;
                if (mine < theirs || (mine == theirs && spots.entries[i].last < spots.entries[worst].last)) {
                    worst = i;
                }
            }
            for (int j = worst + 1; j < spots.count; ++j) spots.entries[j - 1] = spots.entries[j];
            --spots.count;
        }
        return true;
    }

    void hs_decay(int team_id, std::int32_t now, std::int32_t forget_ms) {
        if (team_id != 0 && team_id != 1) return;
        auto& spots = l1_.hotspots[team_id];
        int write = 0;
        for (int i = 0; i < spots.count; ++i) {
            auto sp = spots.entries[i];
            if (now - sp.last > forget_ms) {
                if (sp.deaths > 0) sp.deaths -= 1;
                if (sp.kills > 0) sp.kills -= 1;
                sp.last = now;
                sp.said = 0;
            }
            if (sp.deaths > 0 || sp.kills > 0) {
                spots.entries[write++] = sp;
            }
        }
        spots.count = write;
    }

    const HotspotList* hs_list(int team_id) const {
        if (team_id != 0 && team_id != 1) return nullptr;
        return &l1_.hotspots[team_id];
    }

    // ---- Stage S4-B: T2 mm_hunch (B6) ----
    bool hunch_set(std::uint32_t tok, const MmHunchRecord& h) {
        auto* s = touch_t2(tok);
        if (!s) return false;
        s->hunch = h;
        s->hunch.valid = true;
        return true;
    }

    const MmHunchRecord* hunch_get(std::uint32_t tok) {
        auto* s = touch_t2(tok);
        if (!s || !s->hunch.valid) return nullptr;
        return &s->hunch;
    }

    const MmHunchRecord* hunch_end(std::uint32_t tok, std::int32_t epoch, float conf) {
        auto* s = touch_t2(tok);
        if (!s || !s->hunch.valid || s->hunch.epoch != epoch || !s->hunch.live || conf < s->hunch.conf) {
            return nullptr;
        }
        s->hunch.live = 0;
        return &s->hunch;
    }

    // ---- Stage S4-B: T1 bot_kc (B7) ----
    std::int32_t kc_set(int ent, BotKcRecord kc) {
        if (ent < 0 || ent >= kMaxEnts) return 0;
        ++next_kc_seq_;
        if (next_kc_seq_ <= 0) next_kc_seq_ = 1;
        kc.valid = true;
        kc.seq = next_kc_seq_;
#ifdef S4_MUTANT_KC_TYPE_COERCE
        if (kc.k.kind == TypedVal::Kind::Str) {
            kc.k = TypedVal::make_int(0);
        }
#endif
        t1_[static_cast<std::size_t>(ent)].kc = std::move(kc);
        return next_kc_seq_;
    }

    const BotKcRecord* kc_get(int ent) const {
        if (ent < 0 || ent >= kMaxEnts) return nullptr;
        const auto& kc = t1_[static_cast<std::size_t>(ent)].kc;
        return kc.valid ? &kc : nullptr;
    }

    const BotKcRecord* kc_get_seq(int ent, std::int32_t seq) const {
        const auto* kc = kc_get(ent);
        return (kc && kc->seq == seq) ? kc : nullptr;
    }

    bool kc_set_last(int ent, std::int32_t seq, Vec3f last) {
        if (ent < 0 || ent >= kMaxEnts) return false;
        auto& kc = t1_[static_cast<std::size_t>(ent)].kc;
        if (!kc.valid || kc.seq != seq) return false;
        kc.has_last = true;
        kc.last = last;
        return true;
    }

    bool kc_set_flag(int ent, std::int32_t seq, int field_id, std::int32_t val) {
        if (ent < 0 || ent >= kMaxEnts) return false;
        auto& kc = t1_[static_cast<std::size_t>(ent)].kc;
        if (!kc.valid || kc.seq != seq) return false;
        if (field_id == 0) { kc.kn = val; return true; }
        if (field_id == 1) { kc.spot = val; return true; }
        if (field_id == 2) { kc.tip = val; return true; }
        return false;
    }

    // ---- Stage S4-B: T2 skill / behavior maps (B8) ----
    bool sb_set(std::uint32_t tok, int map_id, const std::string& key, TypedVal val) {
        auto* s = touch_t2(tok);
        if (!s || (map_id != 0 && map_id != 1) || key.empty()) return false;
        auto& mp = (map_id == 0) ? s->skill : s->behavior;
        for (auto it = mp.begin(); it != mp.end(); ++it) {
            if (it->first == key) {
                if (val.kind == TypedVal::Kind::Undef) {
                    mp.erase(it);
                } else {
                    it->second = std::move(val);
                }
                return true;
            }
        }
        if (val.kind != TypedVal::Kind::Undef) {
            mp.emplace_back(key, std::move(val));
        }
        return true;
    }

    const TypedVal* sb_get(std::uint32_t tok, int map_id, const std::string& key) {
        auto* s = touch_t2(tok);
        if (!s || (map_id != 0 && map_id != 1) || key.empty()) return nullptr;
        const auto& mp = (map_id == 0) ? s->skill : s->behavior;
        for (const auto& kv : mp) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

private:
    const T2Slot* find_t2_const(std::uint32_t tok) const {
        if (tok == 0) return nullptr;
        for (const auto& s : t2_) {
            if (s.tok == tok) return &s;
        }
        return nullptr;
    }

    T2Slot* touch_t2(std::uint32_t tok) {
        if (tok == 0) return nullptr;
        for (auto& s : t2_) {
            if (s.tok == tok) {
#ifndef S4_MUTANT_FIFO_INSTEAD_OF_LRU
                s.lru_tick = ++lru_clock_;
#endif
                return &s;
            }
        }
        return nullptr;
    }

    void evict_lru() {
        if (t2_.empty()) return;
        std::size_t oldest = 0;
        for (std::size_t i = 1; i < t2_.size(); ++i) {
            if (t2_[i].lru_tick < t2_[oldest].lru_tick) oldest = i;
        }
        t2_.erase(t2_.begin() + static_cast<std::ptrdiff_t>(oldest));
    }

    L1State l1_{};
    std::array<T1Slot, kMaxEnts> t1_{};
    std::vector<T2Slot> t2_{};
    std::uint32_t next_tok_ = 0;
    std::uint32_t next_kit_rev_ = 0;
    std::int32_t next_kc_seq_ = 0;
    std::uint64_t lru_clock_ = 0;
    std::string last_map_;
};

}  // namespace botnav::s4
