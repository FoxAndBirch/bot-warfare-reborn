// Loadout shadow & direct wdglue planner: accepts owned scalar arguments and returns a diagnostic result.
#include "botnav_loadout_catalog.hpp"
#include "botnav_loadout_planner.hpp"
#include "botnav_opcodes.hpp"

#include <bitset>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>

#ifdef BOTNAV_IN_BOTPLUG_NS
namespace botplug {
#else
namespace {
#endif
namespace loadoutglue {

struct Rejection {
    const char* check = nullptr;
    int argument = -1;
    int type = -1;
};

bool reject(Rejection* failure, unsigned index, const char* check) {
    if (failure) {
        failure->check = check;
        failure->argument = static_cast<int>(index);
        failure->type = index < nparams() ? arg_type(index) : -1;
    }
    return false;
}

bool read_int(unsigned index, int& value, Rejection* failure = nullptr) {
    if (index >= nparams() || arg_type(index) != kTypeInt) return reject(failure, index, "expected_int");
    value = Scr_GetInt(index);
    return true;
}

std::chrono::steady_clock::duration elapsed(std::chrono::steady_clock::time_point start) {
    return std::chrono::steady_clock::now() - start;
}

int microseconds(std::chrono::steady_clock::duration duration) {
    const auto n = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
    return static_cast<int>(std::min<std::int64_t>(n, INT_MAX));
}

void class_tie() {
    const auto start = std::chrono::steady_clock::now();
    int seed;
    std::string name;
    if (!read_int(1, seed) || seed < 0 || seed >= 65521 || !trace_str(2, &name)) return;
    std::optional<int> index;
    if (nparams() > 3 && arg_type(3) != 0) {
        int value;
        if (!read_int(3, value) || value < -1 || value > 255) return;
        index = value;
    }
    const int result = botnav::loadout::class_tie(seed, name, index);
    const int micros = microseconds(elapsed(start));
    Scr_MakeArray();
    Scr_AddInt(result);
    Scr_AddArray();
    Scr_AddInt(micros);
    Scr_AddArray();
}

namespace model = botnav::loadout;

struct Sample {
    int ticket = 0;
    std::string kind;
    model::PlanContext context;
    model::Catalog catalog;
    std::chrono::steady_clock::duration native_time{};
    std::bitset<static_cast<std::size_t>(model::Pool::Count)> pools;
    std::bitset<4> forces;
    std::optional<model::FullRecord> planned;
    std::optional<model::FullRecord> source;
    bool text = false;
    bool numbers = false;
    Rejection rejection;
    std::string rejected_operation;
};

std::optional<Sample> pending;
int next_ticket = 0;

// Cached direct Catalog built from wdglue::g_table + dbglue::g_weapon_types + one-time map seeds.
// Automatically invalidated and rebuilt whenever wdglue::g_table.stamp, dbglue::g_weapon_types_gen, or seeds change.
model::direct::StaticSeeds direct_seeds;
std::uint64_t direct_seed_gen = 0u;
model::direct::CachedCatalog direct_cache;

void reset_direct_state() {
    pending.reset();
    direct_seeds = model::direct::StaticSeeds{};
    ++direct_seed_gen;
    direct_cache.clear();
}

// The catalog gives a 423-byte upper bound for all 22 record fields
// and their separators (largest pool is 342 bytes).
constexpr std::size_t kMaxWireTextBytes = 423;

bool read_text(unsigned index, std::string& value, Rejection* failure = nullptr) {
    if (index >= nparams() || arg_type(index) != kTypeString) return reject(failure, index, "expected_string");
    const char* text = Scr_GetString(index);
    if (!text) return reject(failure, index, "string_unavailable");
    const std::size_t size = strnlen(text, kMaxWireTextBytes + 1);
    if (size > kMaxWireTextBytes) {
        if (!failure) out_fmt("loadout shadow refused: text argument %u exceeds %zu bytes", index, kMaxWireTextBytes);
        return reject(failure, index, "text_over_limit");
    }
    value.assign(text, size);
    return true;
}

void scalar_receipt() {
    if (nparams() < 2) return;
    std::string text;
    if (arg_type(1) == kTypeInt) {
        text = "i:" + std::to_string(Scr_GetInt(1));
    } else if (arg_type(1) == kTypeFloat) {
        char bits[16];
        std::snprintf(bits, sizeof(bits), "f:%08x", std::bit_cast<unsigned>(Scr_GetFloat(1)));
        text = bits;
    } else if (arg_type(1) == kTypeString && read_text(1, text)) {
        text.insert(0, "s:");
    } else {
        return;
    }
    Scr_AddString(text.c_str());
}

bool read_optional_text(unsigned index, std::string& value, Rejection* failure) {
    if (index >= nparams() || arg_type(index) == 0) return true;
    return read_text(index, value, failure);
}

bool read_float(unsigned index, float& value, Rejection* failure) {
    if (index >= nparams() || (arg_type(index) != kTypeFloat && arg_type(index) != kTypeInt))
        return reject(failure, index, "expected_number");
    value = Scr_GetFloat(index);
    return std::isfinite(value) || reject(failure, index, "number_not_finite");
}

bool read_bool(unsigned index, bool& value, Rejection* failure) {
    int flag;
    if (!read_int(index, flag, failure)) return false;
    if (flag != 0 && flag != 1) return reject(failure, index, "expected_bool_0_or_1");
    value = flag != 0;
    return true;
}

void log_rejection(int ticket, std::string_view op, const Rejection& refusal, const char* assembly) {
    out_fmt("L4J|ticket=%d|op=%.*s|arg=%d|type=%d|check=%s|assembly=%s|cap=%zu",
            ticket, static_cast<int>(op.size()), op.data(), refusal.argument, refusal.type,
            refusal.check, assembly, kMaxWireTextBytes);
}

void log_unmatched(int incoming, std::string_view op, const Rejection& refusal) {
    out_fmt("L4X|incoming=%d|pending=%d|op=%.*s|arg=%d|type=%d|check=%s|cap=%zu",
            incoming, pending ? pending->ticket : 0, static_cast<int>(op.size()), op.data(),
            refusal.argument, refusal.type, refusal.check, kMaxWireTextBytes);
}

std::vector<std::string> words(std::string_view text) {
    std::vector<std::string> values;
    while (!text.empty()) {
        const auto slash = text.find('/');
        values.emplace_back(text.substr(0, slash));
        if (slash == text.npos) break;
        text.remove_prefix(slash + 1);
    }
    return values;
}

std::optional<model::Pool> pool_of(std::string_view name) {
    constexpr std::array names{"primary", "secondary", "tactical", "lethal",
                               "perk1", "perk2", "perk3", "perk4", "perk5"};
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (name == names[i]) return static_cast<model::Pool>(i);
    }
    return std::nullopt;
}

void start_sample() {
    const auto start = std::chrono::steady_clock::now();
    int seed;
    std::string kind;
    Rejection refusal;
    if (!read_int(1, seed, &refusal)) {
        log_unmatched(0, "begin", refusal);
        return;
    }
    if (seed < 0 || seed >= 65521) {
        reject(&refusal, 1, "seed_range");
        log_unmatched(0, "begin", refusal);
        return;
    }
    if (!read_text(2, kind, &refusal)) {
        log_unmatched(0, "begin", refusal);
        return;
    }
    if (kind != "plan" && kind != "snapshot" && kind != "vary") {
        reject(&refusal, 2, "unknown_root");
        log_unmatched(0, "begin", refusal);
        return;
    }

    if (pending) {
        if (pending->rejection.check)
            log_rejection(pending->ticket, pending->rejected_operation, pending->rejection, "sample_abandoned");
        else
            log_rejection(pending->ticket, "begin", {"sample_abandoned"}, "sample_abandoned");
    }
    next_ticket = next_ticket == INT_MAX ? 1 : next_ticket + 1;
    auto& sample = pending.emplace();
    sample.ticket = next_ticket;
    sample.kind = std::move(kind);
    sample.context.seed = seed;
    Scr_AddInt(next_ticket);
    sample.native_time += elapsed(start);
}

bool context_text(Sample& sample) {
    auto* refusal = &sample.rejection;
    if (sample.text) return reject(refusal, 2, "duplicate_text_context");
    auto& ctx = sample.context;
    sample.text = read_text(2, ctx.primary_request, refusal) && read_text(3, ctx.primary_exclude, refusal)
        && read_text(4, ctx.primary_pref, refusal) && read_text(5, ctx.primary_atts, refusal)
        && read_text(6, ctx.secondary_required, refusal) && read_text(7, ctx.secondary_pref, refusal)
        && read_text(8, ctx.secondary_atts, refusal) && read_text(9, ctx.tactical, refusal)
        && read_text(10, ctx.lethal, refusal) && read_optional_text(11, ctx.tactical_want, refusal)
        && read_optional_text(12, ctx.lethal_want, refusal) && read_text(13, ctx.intents, refusal);
    return sample.text;
}

bool context_numbers(Sample& sample) {
    auto* refusal = &sample.rejection;
    if (sample.numbers) return reject(refusal, 2, "duplicate_number_context");
    auto& ctx = sample.context;
    bool overkill_known = false;
    float overkill = 0;
    float zoom_lean = 0;
    sample.numbers = read_bool(2, ctx.job_needs, refusal) && read_int(3, ctx.mag_floor, refusal)
        && read_int(4, ctx.mag_weight, refusal) && read_float(5, ctx.reach_min, refusal)
        && read_bool(6, ctx.zoom_want, refusal) && read_float(7, ctx.want_range, refusal)
        && read_float(8, ctx.want_hip, refusal) && read_float(9, ctx.range_tol, refusal)
        && read_bool(10, overkill_known, refusal) && read_float(11, overkill, refusal)
        && read_bool(12, ctx.carry_weight, refusal) && read_float(13, zoom_lean, refusal)
        && read_bool(14, ctx.aa_role, refusal);
    if (!sample.numbers) return false;
    // The GSC clamp builtin returns float even when its dvar and both limits are ints.
    if (zoom_lean < 0 || zoom_lean > 400) return reject(refusal, 13, "zoom_range");
    if (zoom_lean != std::trunc(zoom_lean)) return reject(refusal, 13, "zoom_fraction");
    if (overkill < 0 || overkill > 100 || overkill != std::trunc(overkill))
        return reject(refusal, 11, "overkill_range_or_fraction");
    if (overkill_known) ctx.overkill = static_cast<int>(overkill);
    ctx.zoom_lean = static_cast<int>(zoom_lean);
    return true;
}

bool context_pool(Sample& sample, bool forced) {
    auto* refusal = &sample.rejection;
    std::string name, payload, selected;
    if (!read_text(2, name, refusal) || !read_text(3, payload, refusal)) return false;
    const auto kind = pool_of(name);
    if (!kind) return reject(refusal, 2, "unknown_pool");
    const auto slot = static_cast<std::size_t>(*kind);
    auto items = words(payload);
    if (items.size() > 160) return reject(refusal, 3, "pool_item_limit");
    if (std::find(items.begin(), items.end(), "") != items.end()) return reject(refusal, 3, "empty_pool_item");

    if (forced) {
        if (slot >= sample.forces.size()) return reject(refusal, 2, "unforceable_slot");
        if (sample.forces[slot]) return reject(refusal, 2, "duplicate_force");
        if (!read_optional_text(4, selected, refusal)) return false;
        auto& force = sample.context.force(*kind);
        if (!selected.empty() && std::find(items.begin(), items.end(), selected) == items.end())
            return reject(refusal, 4, "force_pick_not_in_pool");
        force.legal = std::move(items);
        if (!selected.empty()) force.selected = std::move(selected);
        sample.forces.set(slot);
    } else {
        if (sample.pools[slot]) return reject(refusal, 2, "duplicate_pool");
        sample.context.pool(*kind) = std::move(items);
        sample.pools.set(slot);
    }
    return true;
}

bool catalog_gun(Sample& sample) {
    auto* refusal = &sample.rejection;
    auto& weapons = sample.catalog.weapons;
    if (weapons.size() >= 160) return reject(refusal, 2, "gun_limit");
    model::WeaponRules weapon;
    std::string buffs, attachments;
    if (!read_text(2, weapon.name, refusal)) return false;
    if (weapon.name.empty()) return reject(refusal, 2, "empty_gun_name");
    if (!read_text(3, weapon.type, refusal) || !read_float(4, weapon.range_scale, refusal)
        || !read_float(5, weapon.range, refusal) || !read_float(6, weapon.long_reach, refusal)
        || !read_float(7, weapon.hip, refusal) || !read_float(8, weapon.kick, refusal)
        || !read_int(9, weapon.clipsize, refusal) || !read_int(10, weapon.weight_milli, refusal)
        || !read_int(11, weapon.zoom, refusal) || !read_int(12, weapon.class_zoom, refusal)
        || !read_text(13, buffs, refusal) || !read_text(14, attachments, refusal)) return false;
    if (std::any_of(weapons.begin(), weapons.end(), [&](const auto& old) { return old.name == weapon.name; }))
        return reject(refusal, 2, "duplicate_gun");
    weapon.buffs = words(buffs);
    weapon.attachments = words(attachments);
    if (weapon.buffs.size() > 16) return reject(refusal, 13, "gun_buff_limit");
    if (weapon.attachments.size() > 16) return reject(refusal, 14, "gun_attachment_limit");
    weapons.push_back(std::move(weapon));
    return true;
}

bool catalog_streak(Sample& sample) {
    auto* refusal = &sample.rejection;
    auto& streaks = sample.catalog.streaks;
    if (streaks.size() >= 65) return reject(refusal, 2, "streak_limit");
    model::StreakRules row;
    if (!read_text(2, row.name, refusal)) return false;
    if (row.name.empty()) return reject(refusal, 2, "empty_streak_name");
    if (!read_text(3, row.assault_group, refusal) || !read_text(4, row.support_group, refusal)
        || !read_text(5, row.specialist_group, refusal)) return false;
    if (nparams() > 6 && arg_type(6) == kTypeInt) {
        const int kc = Scr_GetInt(6);
        if (kc > 0) row.kill_cost = kc;
    }
    if (std::any_of(streaks.begin(), streaks.end(), [&](const auto& old) { return old.name == row.name; }))
        return reject(refusal, 2, "duplicate_streak");
    streaks.push_back(std::move(row));
    return true;
}

bool catalog_compatible(Sample& sample) {
    auto* refusal = &sample.rejection;
    std::string first, seconds;
    if (!read_text(2, first, refusal)) return false;
    if (first.empty()) return reject(refusal, 2, "empty_attachment_name");
    if (!read_text(3, seconds, refusal)) return false;
    auto allowed = words(seconds);
    auto& pairs = sample.catalog.compatible;
    if (pairs.size() + allowed.size() > 4096) return reject(refusal, 3, "compatibility_limit");
    for (auto& second : allowed) pairs.emplace_back(first, std::move(second));
    return true;
}

bool catalog_intent(Sample& sample) {
    auto* refusal = &sample.rejection;
    std::string intent, fragments;
    if (sample.catalog.intent_fragments.size() >= 32) return reject(refusal, 2, "intent_limit");
    if (!read_text(2, intent, refusal)) return false;
    if (intent.empty()) return reject(refusal, 2, "empty_intent_name");
    if (!read_text(3, fragments, refusal)) return false;
    sample.catalog.intent_fragments.emplace_back(std::move(intent), std::move(fragments));
    return true;
}

constexpr std::array record_slots{0, 1, 2, 3, 5, 6};

bool input_record(Sample& sample) {
    auto* refusal = &sample.rejection;
    std::string kind, encoded;
    if (!read_text(2, kind, refusal) || !read_text(3, encoded, refusal)) return false;
    if (kind != "plan" && kind != "source") return reject(refusal, 2, "unknown_record_side");
    auto& receiver = kind == "plan" ? sample.planned : sample.source;
    const auto fields = words(encoded);
    if (receiver) return reject(refusal, 2, "duplicate_record_side");
    if (fields.size() != 22) return reject(refusal, 3, "record_arity");
    model::FullRecord record;
    std::size_t i = 0;
    for (auto& weapon : record.weapons) {
        weapon.weapon = fields[i++];
        weapon.buff = fields[i++];
        weapon.attachments[0] = fields[i++];
        weapon.attachments[1] = fields[i++];
        weapon.camo = fields[i++];
        weapon.reticle = fields[i++];
    }
    for (const int slot : record_slots) record.perks[slot] = fields[i++];
    record.deathstreak = fields[i++];
    for (auto& token : record.streaks) token = fields[i++];
    receiver = std::move(record);
    return true;
}

std::string output_record(const model::FullRecord& record) {
    std::string encoded;
    const auto field = [&](const std::string& value) {
        if (!encoded.empty()) encoded += '/';
        encoded += value;
    };
    for (const auto& weapon : record.weapons) {
        field(weapon.weapon);
        field(weapon.buff);
        for (const auto& att : weapon.attachments) field(att);
        field(weapon.camo);
        field(weapon.reticle);
    }
    for (const int slot : record_slots) field(record.perks[slot]);
    field(record.deathstreak);
    for (const auto& token : record.streaks) field(token);
    return encoded;
}

const char* assembly_failure(const Sample& sample, const model::Catalog& catalog) {
    if (sample.rejection.check) return "sample_invalid";
    if (!sample.text) return "context_text_missing";
    if (!sample.numbers) return "context_numbers_missing";
    if (!sample.pools[0]) return "primary_pool_missing";
    if (!sample.forces[0]) return "primary_force_missing";
    const auto& ctx = sample.context;
    const auto gun_exists = [&](const std::string& name) {
        return std::any_of(catalog.weapons.begin(), catalog.weapons.end(),
                           [&name](const model::WeaponRules& gun) { return gun.name == name; });
    };
    const auto has_guns = [&](model::Pool kind) {
        const auto& legal = ctx.pool(kind);
        const auto& forced = ctx.force(kind).legal;
        return std::all_of(legal.begin(), legal.end(), gun_exists)
            && std::all_of(forced.begin(), forced.end(), gun_exists);
    };
    if (!has_guns(model::Pool::Primary)) return "primary_gun_missing";
    if (sample.kind == "snapshot") return nullptr;
    if (!sample.pools.all()) return "other_pool_missing";
    if (!sample.forces.all()) return "other_force_missing";
    if (!has_guns(model::Pool::Secondary)) return "secondary_gun_missing";
    if (sample.kind == "vary") {
        if (!sample.planned) return "variation_plan_missing";
        if (!sample.source) return "variation_source_missing";
    }
    return nullptr;
}

void push_refusal(std::string_view op, const Rejection& refusal) {
    Scr_MakeArray();
    Scr_AddString("refused");
    Scr_AddArray();
    Scr_AddString(std::string(op).c_str());
    Scr_AddArray();
    Scr_AddInt(refusal.argument);
    Scr_AddArray();
    Scr_AddString(refusal.check);
    Scr_AddArray();
}

void report_solve_refusal(int ticket, std::string_view op, const Rejection& refusal,
                          const char* assembly, bool live) {
    if (live) push_refusal(op, refusal);
    else log_rejection(ticket, op, refusal, assembly);
}

void solve_sample_with_catalog(Sample sample, const model::Catalog& catalog,
                               std::chrono::steady_clock::time_point entry, bool live,
                               std::string_view solve_op = "solve") {
    bool mutant;
    Rejection refusal;
    if (!read_bool(2, mutant, &refusal)) {
        if (sample.rejection.check)
            report_solve_refusal(sample.ticket, sample.rejected_operation, sample.rejection, "not_checked", live);
        else
            report_solve_refusal(sample.ticket, solve_op, refusal, "not_checked", live);
        return;
    }
    if (const char* failure = assembly_failure(sample, catalog)) {
        if (sample.rejection.check)
            report_solve_refusal(sample.ticket, sample.rejected_operation, sample.rejection, failure, live);
        else
            report_solve_refusal(sample.ticket, solve_op, {failure}, failure, live);
        return;
    }
    auto& ctx = sample.context;
    const auto start = std::chrono::steady_clock::now();
    std::optional<model::FullRecord> result;
    std::string answer, outcome;
    if (sample.kind == "snapshot") {
        answer = model::snapshot_primary(catalog, ctx).value_or("-");
        outcome = "snapshot";
    } else if (sample.kind == "plan") {
        auto plan = model::plan(catalog, ctx);
        result = std::move(plan.record);
        outcome = result ? "plan" : std::string(plan.refusal);
        if (mutant && result) result->perks[1] = "row4_mutant_perk1";
    } else {
        auto varied = model::vary(catalog, ctx, *sample.planned, *sample.source);
        result = std::move(varied.record);
        outcome = varied.mode;
    }
    const int micros = microseconds(elapsed(start));
    if (result) answer = output_record(*result);
    if (answer.empty()) answer = "-";

    Scr_MakeArray();
    Scr_AddString(outcome.c_str());
    Scr_AddArray();
    Scr_AddString(answer.c_str());
    Scr_AddArray();
    Scr_AddInt(micros);
    Scr_AddArray();
    Scr_AddInt(microseconds(sample.native_time + elapsed(entry)));
    Scr_AddArray();
}

void seed_reset() {
    direct_seeds = model::direct::StaticSeeds{};
    ++direct_seed_gen;
    direct_cache.clear();
    Scr_AddInt(1);
}

void seed_gun() {
    std::string name, atts;
    int clipsize = 0;
    if (direct_seeds.guns.size() >= 160 || !read_text(1, name) || name.empty()
        || !read_int(2, clipsize) || !read_text(3, atts)) {
        Scr_AddInt(0);
        return;
    }
    auto parsed = words(atts);
    if (parsed.size() > 16) {
        Scr_AddInt(0);
        return;
    }
    for (auto& g : direct_seeds.guns) {
        if (g.name == name) {
            g.clipsize = clipsize;
            g.attachments = std::move(parsed);
            ++direct_seed_gen;
            Scr_AddInt(1);
            return;
        }
    }
    direct_seeds.guns.push_back(model::direct::GunStatic{std::move(name), clipsize, std::move(parsed)});
    ++direct_seed_gen;
    Scr_AddInt(1);
}

void seed_compatible() {
    std::string first, seconds;
    if (!read_text(1, first) || first.empty() || !read_text(2, seconds)) {
        Scr_AddInt(0);
        return;
    }
    auto allowed = words(seconds);
    if (direct_seeds.compatible.size() + allowed.size() > 4096) {
        Scr_AddInt(0);
        return;
    }
    for (auto& second : allowed) direct_seeds.compatible.emplace_back(first, std::move(second));
    ++direct_seed_gen;
    Scr_AddInt(1);
}

void seed_streak() {
    model::StreakRules row;
    if (direct_seeds.streaks.size() >= 65 || !read_text(1, row.name) || row.name.empty()
        || !read_text(2, row.assault_group) || !read_text(3, row.support_group)
        || !read_text(4, row.specialist_group)) {
        Scr_AddInt(0);
        return;
    }
    if (nparams() > 5 && arg_type(5) == kTypeInt) {
        const int kc = Scr_GetInt(5);
        if (kc > 0) row.kill_cost = kc;
    }
    for (auto& old : direct_seeds.streaks) {
        if (old.name == row.name) {
            old = std::move(row);
            ++direct_seed_gen;
            Scr_AddInt(1);
            return;
        }
    }
    direct_seeds.streaks.push_back(std::move(row));
    ++direct_seed_gen;
    Scr_AddInt(1);
}

void seed_commit() {
    const bool ok = model::direct::ensure_cached(
        direct_cache, wdglue::g_ok, wdglue::g_table,
        dbglue::g_weapon_types, dbglue::g_weapon_types_gen,
        direct_seeds, direct_seed_gen);
    Scr_AddInt(ok ? 1 : 0);
}

void apply_solve_style_args(model::PlanContext& ctx) {
    // Archetype & weapon expression styling: enabled under bots_skill_sheet >= 1
    // (100% bit-identical OFF when 0), with optional trailing args (4: archetype_id, 5: skill_tier,
    // 6: mode_id, 7: is_gremlin, 8: style_override).
    bool style_on = false;
    std::string live_mode;
#ifdef BOTNAV_IN_BOTPLUG_NS
    {
        const char* ss = Dvar_GetString("bots_skill_sheet", "0");
        style_on = (ss && std::atoi(ss) >= 1);
        const char* gt = Dvar_GetString("g_gametype", "");
        if (gt && gt[0]) live_mode = gt;
    }
#endif
    std::string arch_id, mode_arg;
    int skill_tier = 2;
    int gremlin_flag = 0;
    int style_override = -1;
    if (nparams() > 4 && arg_type(4) == kTypeString) read_text(4, arch_id);
    if (nparams() > 5 && arg_type(5) == kTypeInt) skill_tier = Scr_GetInt(5);
    if (nparams() > 6 && arg_type(6) == kTypeString) read_text(6, mode_arg);
    if (nparams() > 7 && arg_type(7) == kTypeInt) gremlin_flag = Scr_GetInt(7);
    if (nparams() > 8 && arg_type(8) == kTypeInt) style_override = Scr_GetInt(8);
    if (style_override == 0) style_on = false;
    else if (style_override == 1) style_on = true;

    ctx.style_enabled = style_on;
    if (!arch_id.empty()) ctx.archetype_id = std::move(arch_id);
    ctx.skill_tier = (skill_tier >= 0 && skill_tier <= 7) ? skill_tier : 2;
    if (!mode_arg.empty()) ctx.mode_id = std::move(mode_arg);
    else if (!live_mode.empty()) ctx.mode_id = std::move(live_mode);
    ctx.is_gremlin = (gremlin_flag != 0) || (ctx.archetype_id == "gremlin");
}

void plan_direct() {
    const auto start = std::chrono::steady_clock::now();
    int ticket = 0, live_flag = 0;
    const bool live = read_int(3, live_flag) && live_flag == 1;
    Rejection refusal;
    if (!read_int(1, ticket, &refusal)) {
        if (live) push_refusal("loadout_plan_direct_v1", refusal);
        else log_unmatched(0, "loadout_plan_direct_v1", refusal);
        return;
    }
    if (!pending || ticket != pending->ticket) {
        reject(&refusal, 1, pending ? "ticket_mismatch" : "no_pending_ticket");
        if (live) push_refusal("loadout_plan_direct_v1", refusal);
        else log_unmatched(ticket, "loadout_plan_direct_v1", refusal);
        return;
    }
    auto completed = std::move(*pending);
    pending.reset();
    if (!model::direct::ensure_cached(direct_cache, wdglue::g_ok, wdglue::g_table,
                                      dbglue::g_weapon_types, dbglue::g_weapon_types_gen,
                                      direct_seeds, direct_seed_gen)) {
        Rejection wd_refusal{"weapondata_not_ready", 0, 0};
        report_solve_refusal(completed.ticket, "loadout_plan_direct_v1", wd_refusal, "weapondata_not_ready", live);
        return;
    }
    apply_solve_style_args(completed.context);
    solve_sample_with_catalog(std::move(completed), direct_cache.catalog, start, live, "loadout_plan_direct_v1");
}

void add_row(std::string_view operation) {
    const auto start = std::chrono::steady_clock::now();
    // Slot 3 is omitted by the shadow and set to 1 by the shipping GSC bridge.
    int ticket, live_flag;
    const bool live = operation == "solve" && read_int(3, live_flag) && live_flag == 1;
    Rejection refusal;
    if (!read_int(1, ticket, &refusal)) {
        if (live) push_refusal(operation, refusal);
        else log_unmatched(0, operation, refusal);
        return;
    }
    if (!pending || ticket != pending->ticket) {
        reject(&refusal, 1, pending ? "ticket_mismatch" : "no_pending_ticket");
        if (live) push_refusal(operation, refusal);
        else log_unmatched(ticket, operation, refusal);
        return;
    }
    if (operation == "solve") {
        auto completed = std::move(*pending);
        pending.reset();
        apply_solve_style_args(completed.context);
        const auto catalog = completed.catalog;
        solve_sample_with_catalog(std::move(completed), catalog, start, live);
        return;
    }
    if (pending->rejection.check) return;
    bool good;
    if (operation == "text") good = context_text(*pending);
    else if (operation == "numbers") good = context_numbers(*pending);
    else if (operation == "pool") good = context_pool(*pending, false);
    else if (operation == "force") good = context_pool(*pending, true);
    else if (operation == "gun") good = catalog_gun(*pending);
    else if (operation == "streak") good = catalog_streak(*pending);
    else if (operation == "compatible") good = catalog_compatible(*pending);
    else if (operation == "intent") good = catalog_intent(*pending);
    else if (operation == "record") good = input_record(*pending);
    else good = reject(&pending->rejection, 0, "unknown_operation");
    if (!good) pending->rejected_operation = operation;
    pending->native_time += elapsed(start);
}

} // namespace loadoutglue

void trace_loadout_on_map_init() {
    loadoutglue::reset_direct_state();
}

bool trace_loadout_dispatch_op(botnav::opcodes::BotOp op) {
    using botnav::opcodes::BotOp;
    switch (op) {
        case BotOp::kLoadoutLiveV1:
            Scr_AddInt(1);
            return true;
        case BotOp::kLoadoutPlanDirectV1:
            loadoutglue::plan_direct();
            return true;
        case BotOp::kLoadoutSeedResetV1:
            loadoutglue::seed_reset();
            return true;
        case BotOp::kLoadoutSeedGunV1:
            loadoutglue::seed_gun();
            return true;
        case BotOp::kLoadoutSeedCompatibleV1:
            loadoutglue::seed_compatible();
            return true;
        case BotOp::kLoadoutSeedStreakV1:
            loadoutglue::seed_streak();
            return true;
        case BotOp::kLoadoutSeedCommitV1:
            loadoutglue::seed_commit();
            return true;
        case BotOp::kLoadoutShadowKitReceiptV1: {
            int index;
            const auto& counts = dbglue::kit_receipt_counts();
            if (dbglue::kit_receipt_enabled() && loadoutglue::read_int(1, index)
                && index >= 0 && static_cast<std::size_t>(index) < counts.size()) {
                Scr_AddInt(static_cast<int>(std::min(counts[index], static_cast<unsigned>(INT_MAX))));
            }
            return true;
        }
        case BotOp::kLoadoutShadowScalarV1:
            loadoutglue::scalar_receipt();
            return true;
        case BotOp::kLoadoutClassTieShadowV1:
            loadoutglue::class_tie();
            return true;
        case BotOp::kLoadoutShadowBegin:
            loadoutglue::start_sample();
            return true;
        case BotOp::kLoadoutShadowText:
            loadoutglue::add_row("text");
            return true;
        case BotOp::kLoadoutShadowNumbers:
            loadoutglue::add_row("numbers");
            return true;
        case BotOp::kLoadoutShadowPool:
            loadoutglue::add_row("pool");
            return true;
        case BotOp::kLoadoutShadowForce:
            loadoutglue::add_row("force");
            return true;
        case BotOp::kLoadoutShadowGun:
            loadoutglue::add_row("gun");
            return true;
        case BotOp::kLoadoutShadowStreak:
            loadoutglue::add_row("streak");
            return true;
        case BotOp::kLoadoutShadowCompatible:
            loadoutglue::add_row("compatible");
            return true;
        case BotOp::kLoadoutShadowIntent:
            loadoutglue::add_row("intent");
            return true;
        case BotOp::kLoadoutShadowRecord:
            loadoutglue::add_row("record");
            return true;
        case BotOp::kLoadoutShadowSolve:
            loadoutglue::add_row("solve");
            return true;
        default:
            return false;
    }
}

bool trace_loadout_dispatch(const std::string& op) {
    const auto code = botnav::opcodes::from_string(op);
    if (botnav::opcodes::subsystem_of(code) == botnav::opcodes::Subsystem::kLoadout) {
        return trace_loadout_dispatch_op(code);
    }
    constexpr std::string_view prefix = "loadout_shadow_v1_";
    if (!op.starts_with(prefix)) return false;
    const auto operation = std::string_view(op).substr(prefix.size());
    if (operation == "begin") loadoutglue::start_sample();
    else loadoutglue::add_row(operation);
    return true;
}

#ifdef BOTNAV_IN_BOTPLUG_NS
} // namespace botplug
#else
} // namespace
#endif
