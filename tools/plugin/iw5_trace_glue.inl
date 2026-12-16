// Included inside botnav_plugin.cpp's anonymous namespace, after checked VM
// plumbing. C+ hygiene: legacy v1
// traversal/discovery/generation/witness handlers pruned; preserves lifecycle
// witnesses, shared VM string helper, and the 10 live botnav_op_v1 dispatchers.

bool g_scripts_started = false;
DWORD g_game_thread = 0;
std::uint64_t g_map_generation = 0;

void trace_fastmove_reset(const char* why);
void trace_s5b_reset(const char* why);
void trace_s4_on_game_shutdown(int free_scripts);
void trace_jump_bench_on_game_shutdown(int free_scripts);
void trace_brain_on_game_shutdown(int free_scripts);
void trace_body_on_game_shutdown(int free_scripts);
void trace_stuck_on_game_shutdown(int free_scripts);
void trace_box_on_game_shutdown(int free_scripts);
void trace_eyes_on_game_shutdown(int free_scripts);
void trace_belief_on_game_shutdown(int free_scripts);
void trace_record_on_game_shutdown(int free_scripts);
void trace_btz_on_game_shutdown(int free_scripts);
void trace_btc1_on_game_shutdown(int free_scripts);
void trace_bsk1_on_game_shutdown(int free_scripts);

void trace_reset(const char* why) {
    trace_fastmove_reset(why);
    trace_s5b_reset(why);
    g_scripts_started = false;
    g_game_thread = 0;
    ++g_map_generation;
}

void PLUTONIUM_CALLBACK cb_trace_scripts() {
    if (!g_ready || !g_served || !g_map_generation) return;
    if (g_game_thread && g_game_thread != GetCurrentThreadId()) {
        trace_reset("script-thread-changed");
        return;
    }
    g_game_thread = GetCurrentThreadId();
    g_scripts_started = true;
    out_fmt("traversal scripts witness thread %u mapgen %llu", g_game_thread, g_map_generation);
}

void PLUTONIUM_CALLBACK cb_trace_shutdown(int free_scripts) {
    if (g_ready) {
        trace_s4_on_game_shutdown(free_scripts);
        trace_jump_bench_on_game_shutdown(free_scripts);
        trace_brain_on_game_shutdown(free_scripts);
        trace_body_on_game_shutdown(free_scripts);
        trace_stuck_on_game_shutdown(free_scripts);
        trace_box_on_game_shutdown(free_scripts);
        trace_eyes_on_game_shutdown(free_scripts);
        trace_belief_on_game_shutdown(free_scripts);
        trace_record_on_game_shutdown(free_scripts);
        trace_bsk1_on_game_shutdown(free_scripts);
        trace_btc1_on_game_shutdown(free_scripts);
        trace_btz_on_game_shutdown(free_scripts);
        trace_reset("game-shutdown");
        flush_out();
    }
}

bool trace_str(unsigned i, std::string* out) {
    if (!arg_str("traversal", i, out) || out->empty() || out->size() >= 256) return false;
    return true; // no silently truncated operation, digest, evidence or ID
}

bool trace_weapondata_dispatch(const std::string& op);   // botnav_weapondata_glue.inl: the weapon table's ops
bool trace_datablock_dispatch(const std::string& op);    // botnav_datablock_glue.inl: the data tables' ops
bool trace_rng_dispatch(const std::string& op);          // botnav_rng_glue.inl: the random dword, for lab twins
bool trace_fastmove_dispatch(botnav::opcodes::BotOp op); // botnav_fastmove_glue.inl:.2 FastMoveApiV1 ops
bool trace_s5b_dispatch(const std::string& op);          // botnav_s5b_glue.inl: Stage S5b Option A _missions reaper ops
bool trace_s4_dispatch(const std::string& op);           // botnav_s4_glue.inl: Stage S4-A per-bot T1/T2 state store ops
bool trace_poly_dispatch(const std::string& op);         // botnav_poly_glue.inl: BNM1 link_meta & v2 exercise ops
bool trace_loadout_dispatch_op(botnav::opcodes::BotOp op); // botnav_loadout_glue.inl: loadout direct + shadow ops
bool trace_loadout_dispatch(const std::string& op);      // legacy string entry for unknown loadout_shadow_v1_* error path
bool trace_eyes_dispatch(botnav::opcodes::BotOp op);     // botnav_eyes_glue.inl: Native Eyes & frame_sync_v1 ops
bool trace_btz_dispatch(const std::string& op);          // botnav_btz_glue.inl: BTZ1 status op
bool trace_btc1_dispatch(const std::string& op);         // botnav_btc1_glue.inl: Tactical Positioning v2 BTC1 status op
bool trace_bsk1_dispatch(const std::string& op);         // botnav_sky_shadow_glue.inl: Sky Shadow Map BSK1 status op
bool trace_belief_dispatch(botnav::opcodes::BotOp op);   // botnav_belief_glue.inl: Factored Native Belief ops
bool trace_body_dispatch(botnav::opcodes::BotOp op);     // botnav_body_glue.inl: Stage 4A/4B Native Body & Corridor ops
bool trace_brain_dispatch(botnav::opcodes::BotOp op);    // botnav_brain_glue.inl: Wave 5a Native Brain ops
bool trace_persona_dispatch(botnav::opcodes::BotOp op);  // botnav_persona_glue.inl: Stage 2 Persona ops (700..702)

void trace_dispatch_op(botnav::opcodes::BotOp op) {
    using botnav::opcodes::Subsystem;
    switch (botnav::opcodes::subsystem_of(op)) {
        case Subsystem::kEyes:       trace_eyes_dispatch(op); return;
        case Subsystem::kBelief:     trace_belief_dispatch(op); return;
        case Subsystem::kBody:       trace_body_dispatch(op); return;
        case Subsystem::kBrain:      trace_brain_dispatch(op); return;
        case Subsystem::kFastMove:   trace_fastmove_dispatch(op); return;
        case Subsystem::kLoadout:    trace_loadout_dispatch_op(op); return;
        case Subsystem::kBtz:        trace_btz_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kBtc1:       trace_btc1_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kBsk1:       trace_bsk1_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kBotchat:    trace_botchat_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kWeapondata: trace_weapondata_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kDatablock:  trace_datablock_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kRng:        trace_rng_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kS5b:        trace_s5b_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kS4:         trace_s4_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kPoly:       trace_poly_dispatch(std::string(botnav::opcodes::to_string(op))); return;
        case Subsystem::kPersona:    trace_persona_dispatch(op); return;
        case Subsystem::kInvalid:    return;
    }
}

void trace_dispatch() {
    if (arg_type(0) == kTypeInt) {
        const botnav::opcodes::BotOp op = botnav::opcodes::from_int(Scr_GetInt(0));
        if (op != botnav::opcodes::BotOp::kInvalid) trace_dispatch_op(op);
        return;
    }
    std::string op_str;
    if (!trace_str(0, &op_str)) return;
    const botnav::opcodes::BotOp op = botnav::opcodes::from_string(op_str);
    if (op != botnav::opcodes::BotOp::kInvalid) {
        trace_dispatch_op(op);
        return;
    }
    // Preserve legacy unknown-subop diagnostics for prefix dispatchers.
    if (trace_loadout_dispatch(op_str)) return;
    if (trace_weapondata_dispatch(op_str)) return;
    if (trace_datablock_dispatch(op_str)) return;
    if (trace_botchat_dispatch(op_str)) return;
}
