-- Private lobby overlay (100% pure core Lua 5.3 + Game.* + UI.*, ZERO Lua stdlib):
--   * Strictly LAN-only: every BWR menu element is hidden and inert unless bw_ded_armed == "1"
--     (Online mode stays completely vanilla).
--   * Row 5 BOT WARFARE button (row 4 overlaps stock focus description; row 5 is clear;
--     shown only when bw_ded_armed == "1").
--   * Stage 1-3 Pure-Lua Lobby Bot Roster, Stock-Geometry Hover Player Card & Chemistry Preview
--     (strictly active ONLY when bw_ded_armed == "1" and bw_ded_enable ~= "0"; 100% hidden and
--     inert otherwise):
--       - Reads pre-split dvars published by bwded.dll:
--           bw_lobby_bot_name_1..17, bw_lobby_bot_level_1..17 ("1".."80"),
--           bw_lobby_bot_shader_1..17 (F1-verified startup-resident rank/prestige shader),
--           bw_lobby_bot_clan_1..17, bw_lobby_bot_tsh_1..17, bw_lobby_bot_ttxt_1..17,
--           bw_lobby_bot_trgb_1..17, bw_lobby_bot_ish_1..17, bw_lobby_bot_arch_1..17,
--           bw_lobby_chem_label, bw_lobby_chem_mode,
--           with "-" sentinel decoded to "" and bw_lobby_gen published LAST.
--       - Stock MW3 column alignment matching menu_xboxlive_privatelobby.menu:1168-1193:
--           Name at BW_LIST_X + 40 (w=156, scale 0.375), Rank Icon at +200 (18x18),
--           Level at +220 (w=28, scale 0.375); fixed slots 1..17 at y = 34 + (i * 20), h = 20.
--       - Compact header bar (y=2..21; SHUFFLE LOBBY y=3..20) sits strictly above Row 0's host
--         hover card (y=22..62), and overlapping bot row visuals hide automatically while
--         party_listFocus == 1 on a human row (keeping the row's Button hit-rect active so
--         sweeping Row 0 -> Bot #1 transitions cleanly with zero double cards or clipping).
--       - Stock-geometry 240x40 MW3 Bot Player Card added AFTER all 17 bot rows in AddItem order
--         (plus opt-in Archetype strip gated on bw_lobby_show_archetype == "1", OFF by default).
--       - Pre-anchored per-row hover cards (safe default): BW_CARD_DYNAMIC_RECT = false creates
--         17 fixed pre-anchored 11-item hover cards (total ~380/512 items, well under
--         MAX_MENUITEMS = 512) so hover cards never stick at Row 1 if UI.MenuOverlay freezes
--         SetRect at AddItem(); Online mode still creates 0 bot-row Buttons and 0 hover cards
--         whenever bw_ded_armed ~= "1".
--       - Opt-in Upcoming Lobby Chemistry strip beneath the left map preview (x=-64, y=330,
--         w=301, h=24, align 1,1; visible ONLY when bw_lobby_show_chemistry == "1", OFF by default).
--       - All SetRect args stay strict Lua 5.3 integers (Kaguya SetRect binds int, not float).

BW_LobbyMenu = nil
BW_LobbyRefs = {}
BW_LobbyBotBtn = nil
BW_LobbyUpdateBtn = nil
BW_LobbyPollItem = nil
BW_LobbyLastArmed = nil
BW_LobbyLastUpdateText = ""

BW_LobbyHeaderBg = nil
BW_LobbyHeaderText = nil
BW_LobbyShuffleBtn = nil
BW_LobbyChemBg = nil
BW_LobbyChemText = nil
BW_LobbySlots = {}
BW_LobbyCardShared = nil
BW_LobbyCardSlots = {}

-- Verified safe default: false = 17 fixed pre-anchored per-row cards (~380/512 items, immune to
-- MenuOverlay freezing SetRect at AddItem); true = single 11-item shared card moved via SetRect.
local BW_CARD_DYNAMIC_RECT = false
local build_lobby_bot_widgets = nil

BW_LobbyState = {
    active = false,
    bot_widgets_built = false,
    last_sig = nil,
    last_gen = nil,
    last_humans = 1,
    roster = {},
    target_count = 0,
    shown_count = 0,
    next_tick_ms = 0,
    last_clock_str = "",
    clock_ticks = 0,
    stale_frames = 0,
    next_tick_frame = 0,
    frame_counter = 0,
    req_seq = 0,
    gen_seq = 0,
    pending_shuffle = false,
    ui_dirty = true,
    header_shown = false,
    last_header_text = "",
    hovered_slot = 0,
    active_card_slot = 0,
    last_host_focus = 0,
    last_host_row = 0,
    host_focus_ignore_frames = 0,
    last_show_arch = "",
    last_chem_key = "",
    chem_shown = false,
}

-- All SetRect coordinates MUST stay strict Lua 5.3 integers (Kaguya SetRect binds int, not float).
local BW_LIST_X = -281
local BW_LIST_Y = 34
local BW_LIST_W = 281
local BW_ROW_H = 20
local BW_HEADER_Y = 2
local BW_HEADER_H = 19
local BW_CARD_X = -279
local BW_CARD_W = 240
local BW_CARD_H = 40
local BW_ARCH_H = 16
local BW_CHEM_X = -64
local BW_CHEM_Y = 330
local BW_CHEM_W = 301
local BW_CHEM_H = 24
local BW_MAX_BOTS = 17
local BW_MAX_PLAYERS = 18

local function bw_min2(a, b)
    if a < b then
        return a
    end
    return b
end

local function bw_min3(a, b, c)
    return bw_min2(bw_min2(a, b), c)
end

local function bw_clamp_int(v, lo, hi)
    if v < lo then
        return lo
    end
    if v > hi then
        return hi
    end
    return v
end

local function bw_dvar_str(name, fallback)
    local v = Game.GetDvarString(name)
    if v == nil or v == "" then
        return fallback
    end
    return v
end

local function bw_dvar_opt(name)
    local v = Game.GetDvarString(name)
    if v == nil or v == "" or v == "-" then
        return ""
    end
    return v
end

local function bw_is_ded_enabled()
    local v = Game.GetDvarString("bw_ded_enable")
    if v == nil or v == "" then
        return true
    end
    if v == "0" or v == "false" or v == "FALSE" or v == "off" or v == "OFF" or v == "no" or v == "NO" then
        return false
    end
    return true
end

local function bw_is_lobby_active()
    return Game.GetDvarString("bw_ded_armed") == "1" and bw_is_ded_enabled()
end

-- Exact same integer dvar read pattern used by Plutonium's own main.lua.
local function bw_human_count()
    local n = Game.GetDvarInt("party_partyPlayerCountNum")
    if n == nil or n < 1 then
        return 1
    end
    if n > BW_MAX_PLAYERS then
        return BW_MAX_PLAYERS
    end
    return n
end

local function bw_card_y_for_row(row_idx)
    -- Stock MW3 formula (menu_xboxlive_privatelobby.menu:1209): 32 + (row * 19.5 - 10), integer-safe.
    local y = 32 + ((row_idx * 39) // 2) - 10
    return bw_clamp_int(y, 22, 400)
end

local function bw_title_color_code(trgb)
    if trgb == "1" or trgb == "^3" or trgb == "1 1 0.7" or trgb == "1.0 1.0 0.7" or trgb == "1,1,0.7" then
        return "^3"
    end
    return "^7"
end

-- Pure core Lua 5.3 horizontal visual centering inside the 157px title banner (no stdlib).
local function bw_center_title_text(raw_txt, color_code)
    if raw_txt == nil or raw_txt == "" then
        return ""
    end
    local n = #raw_txt
    local pad = 0
    if n < 22 then
        pad = ((22 - n) * 3) // 4
        if pad > 14 then
            pad = 14
        end
    end
    local prefix = ""
    for k = 1, pad do
        prefix = prefix .. " "
    end
    return prefix .. color_code .. raw_txt
end

local function bw_set_slot_bg(slot, slot_idx, highlighted)
    if highlighted then
        slot.bg:SetBackColor(0.20, 0.28, 0.23, 0.72)
    elseif (slot_idx % 2) == 1 then
        slot.bg:SetBackColor(0.05, 0.06, 0.06, 0.44)
    else
        slot.bg:SetBackColor(0.09, 0.11, 0.10, 0.50)
    end
end

local function bw_hide_slot_visuals(slot)
    if not slot.visible then
        return
    end
    slot.visible = false
    slot.highlighted = false
    slot.shader = ""
    slot.level_text = ""
    slot.name_text = ""
    slot.bg:SetBackColor(0, 0, 0, 0)
    slot.icon:SetMaterial("")
    slot.level:SetText("")
    slot.name:SetText("")
end

local function bw_park_slot_btn(slot)
    if slot.btn == nil or slot.btn_parked then
        return
    end
    slot.btn_parked = true
    slot.btn:SetRect(-9999, -9999, 1, 1, 3, 1)
end

local function bw_activate_slot_btn(slot, slot_idx)
    if slot.btn == nil or not slot.btn_parked then
        return
    end
    slot.btn_parked = false
    local row_y = BW_LIST_Y + (slot_idx * BW_ROW_H)
    slot.btn:SetRect(BW_LIST_X, row_y, BW_LIST_W, BW_ROW_H, 3, 1)
end

local function bw_hide_slot(slot)
    slot.active_row = false
    slot.bot_idx = 0
    bw_park_slot_btn(slot)
    bw_hide_slot_visuals(slot)
end

local function bw_show_slot(slot, slot_idx, bot_idx, entry, highlighted, masked_by_host)
    slot.active_row = true
    slot.bot_idx = bot_idx
    bw_activate_slot_btn(slot, slot_idx)
    if masked_by_host then
        -- Hide ONLY visuals overlapping the host's stock hover card; keep Button hit-rect active
        -- so moving from Row 0 onto Bot #1 immediately triggers OnFocus and clears party_listFocus.
        bw_hide_slot_visuals(slot)
        return
    end
    local level_txt = "^7" .. entry.level
    local name_txt = "^7" .. entry.name
    if entry.clan ~= "" then
        name_txt = "^7[" .. entry.clan .. "] " .. entry.name
    end
    if slot.visible and slot.highlighted == highlighted and slot.shader == entry.shader
        and slot.level_text == level_txt and slot.name_text == name_txt then
        return
    end
    slot.visible = true
    slot.highlighted = highlighted
    slot.shader = entry.shader
    slot.level_text = level_txt
    slot.name_text = name_txt

    bw_set_slot_bg(slot, slot_idx, highlighted)
    slot.name:SetText(name_txt)
    slot.icon:SetMaterial(entry.shader)
    slot.level:SetText(level_txt)
end

local function bw_set_card_rect(card, cx, cy)
    if card.cx == cx and card.cy == cy then
        return
    end
    card.cx = cx
    card.cy = cy
    card.border:SetRect(cx, cy, BW_CARD_W, BW_CARD_H, 3, 1)
    card.scanlines:SetRect(cx + 1, cy + 1, 237, 37, 3, 1)
    card.emblem:SetRect(cx + 3, cy + 3, 35, 35, 3, 1)
    card.title_bg:SetRect(cx + 34, cy - 4, 157, 31, 3, 1)
    card.title_txt:SetRect(cx + 34, cy - 4, 157, 31, 3, 1)
    card.bot_name:SetRect(cx + 40, cy + 22, 147, 17, 3, 1)
    card.clan:SetRect(cx + 188, cy + 3, 51, 18, 3, 1)
    card.rank_icon:SetRect(cx + 192, cy + 19, 19, 19, 3, 1)
    card.rank_lvl:SetRect(cx + 212, cy + 19, 22, 18, 3, 1)
    card.arch_bg:SetRect(cx, cy + BW_CARD_H, BW_CARD_W, BW_ARCH_H, 3, 1)
    card.arch_txt:SetRect(cx + 6, cy + BW_CARD_H, 228, BW_ARCH_H, 3, 1)
end

local function bw_hide_card(card)
    if card == nil or not card.visible then
        return
    end
    card.visible = false
    card.arch_visible = false
    card.border:SetBackColor(0, 0, 0, 0)
    card.scanlines:SetMaterial("")
    card.emblem:SetMaterial("")
    card.title_bg:SetMaterial("")
    card.title_txt:SetText("")
    card.bot_name:SetText("")
    card.clan:SetText("")
    card.rank_icon:SetMaterial("")
    card.rank_lvl:SetText("")
    card.arch_bg:SetBackColor(0, 0, 0, 0)
    card.arch_txt:SetText("")
end

local function bw_hide_all_cards()
    BW_LobbyState.active_card_slot = 0
    if BW_LobbyCardShared ~= nil then
        bw_hide_card(BW_LobbyCardShared)
    end
    for i = 1, BW_MAX_BOTS do
        if BW_LobbyCardSlots[i] ~= nil then
            bw_hide_card(BW_LobbyCardSlots[i])
        end
    end
end

local function bw_apply_card_entry(card, slot_idx, entry)
    if card == nil or entry == nil then
        return
    end
    -- Gracefully hide the card if companion calling-card / emblem dvars have not been populated yet.
    if entry.tsh == "" and entry.ish == "" then
        bw_hide_card(card)
        return
    end
    if BW_CARD_DYNAMIC_RECT then
        bw_set_card_rect(card, BW_CARD_X, bw_card_y_for_row(slot_idx))
    end
    card.visible = true
    card.border:SetBackColor(0, 0, 0, 1)
    card.scanlines:SetMaterial("playercard_scanlines_512")
    card.emblem:SetMaterial(entry.ish)
    card.title_bg:SetMaterial(entry.tsh)
    card.title_txt:SetText(bw_center_title_text(entry.ttxt, bw_title_color_code(entry.trgb)))
    local name_scale = 0.34
    local name_len = #entry.name
    if name_len > 14 then
        name_scale = 0.24
    elseif name_len > 11 then
        name_scale = 0.30
    end
    if card.name_scale ~= name_scale then
        card.name_scale = name_scale
        card.bot_name:SetTextScale(name_scale)
    end
    card.bot_name:SetText("^3" .. entry.name)
    if entry.clan ~= "" then
        card.clan:SetText("^3[" .. entry.clan .. "]")
    else
        card.clan:SetText("")
    end
    card.rank_icon:SetMaterial(entry.shader)
    card.rank_lvl:SetText("^7" .. entry.level)

    -- Opt-in Extended Archetype strip (ships OFF by default; strictly gated on bw_lobby_show_archetype == "1").
    local show_arch = (Game.GetDvarString("bw_lobby_show_archetype") == "1")
    local arch_label = ""
    if show_arch then
        if Game.GetDvarString("bots_personality") == "0" then
            arch_label = "Off"
        elseif entry.arch ~= "" then
            arch_label = entry.arch
        end
    end
    if show_arch and arch_label ~= "" then
        card.arch_visible = true
        card.arch_bg:SetBackColor(0.04, 0.06, 0.05, 0.94)
        card.arch_txt:SetText("^3Archetype: ^7" .. arch_label)
    else
        card.arch_visible = false
        card.arch_bg:SetBackColor(0, 0, 0, 0)
        card.arch_txt:SetText("")
    end
end

local function bw_show_card_for_slot(slot_idx, entry)
    if BW_CARD_DYNAMIC_RECT then
        BW_LobbyState.active_card_slot = slot_idx
        bw_apply_card_entry(BW_LobbyCardShared, slot_idx, entry)
    else
        if BW_LobbyState.active_card_slot ~= 0 and BW_LobbyState.active_card_slot ~= slot_idx then
            bw_hide_card(BW_LobbyCardSlots[BW_LobbyState.active_card_slot])
        end
        BW_LobbyState.active_card_slot = slot_idx
        bw_apply_card_entry(BW_LobbyCardSlots[slot_idx], slot_idx, entry)
    end
end

local function bw_hide_header()
    if not BW_LobbyState.header_shown then
        return
    end
    BW_LobbyState.header_shown = false
    BW_LobbyState.last_header_text = ""
    if BW_LobbyHeaderBg ~= nil then
        BW_LobbyHeaderBg:SetBackColor(0, 0, 0, 0)
    end
    if BW_LobbyHeaderText ~= nil then
        BW_LobbyHeaderText:SetText("")
    end
    if BW_LobbyShuffleBtn ~= nil then
        BW_LobbyShuffleBtn:SetBackColor(0, 0, 0, 0)
        BW_LobbyShuffleBtn:SetMaterial("")
        BW_LobbyShuffleBtn:SetText("")
    end
end

local function bw_show_header(humans, shown_bots)
    local total = humans + shown_bots
    if total > BW_MAX_PLAYERS then
        total = BW_MAX_PLAYERS
    end
    local txt = "^7" .. total .. "/18 Players"
    if not BW_LobbyState.header_shown then
        BW_LobbyState.header_shown = true
        if BW_LobbyHeaderBg ~= nil then
            BW_LobbyHeaderBg:SetBackColor(0.05, 0.07, 0.06, 0.96)
        end
        if BW_LobbyShuffleBtn ~= nil then
            BW_LobbyShuffleBtn:SetBackColor(0.14, 0.19, 0.16, 0.92)
            BW_LobbyShuffleBtn:SetText("^3SHUFFLE LOBBY")
        end
    end
    if BW_LobbyHeaderText ~= nil and txt ~= BW_LobbyState.last_header_text then
        BW_LobbyState.last_header_text = txt
        BW_LobbyHeaderText:SetText(txt)
    end
end

local function bw_hide_chemistry_strip()
    if not BW_LobbyState.chem_shown and BW_LobbyState.last_chem_key == "" then
        return
    end
    BW_LobbyState.chem_shown = false
    BW_LobbyState.last_chem_key = ""
    if BW_LobbyChemBg ~= nil then
        BW_LobbyChemBg:SetBackColor(0, 0, 0, 0)
    end
    if BW_LobbyChemText ~= nil then
        BW_LobbyChemText:SetText("")
    end
end

local function bw_refresh_chemistry_strip()
    if not bw_is_lobby_active() or Game.GetDvarString("bw_lobby_show_chemistry") ~= "1" then
        bw_hide_chemistry_strip()
        return
    end
    local label = bw_dvar_opt("bw_lobby_chem_label")
    if label == "" then
        bw_hide_chemistry_strip()
        return
    end
    local mode = bw_dvar_opt("bw_lobby_chem_mode")
    local suffix = ""
    if mode == "auto" then
        suffix = " (Auto)"
    elseif mode == "locked" then
        suffix = " (Locked)"
    end
    local key = label .. "|" .. suffix
    if BW_LobbyState.chem_shown and BW_LobbyState.last_chem_key == key then
        return
    end
    BW_LobbyState.chem_shown = true
    BW_LobbyState.last_chem_key = key
    if BW_LobbyChemBg ~= nil then
        BW_LobbyChemBg:SetBackColor(0.05, 0.07, 0.06, 0.90)
    end
    if BW_LobbyChemText ~= nil then
        BW_LobbyChemText:SetText("^3LOBBY CHEMISTRY: ^7" .. label .. suffix)
    end
end

local function bw_hide_all_lobby_bots()
    BW_LobbyState.hovered_slot = 0
    bw_hide_all_cards()
    bw_hide_header()
    for i = 1, BW_MAX_BOTS do
        if BW_LobbySlots[i] ~= nil then
            bw_hide_slot(BW_LobbySlots[i])
        end
    end
end

local function bw_schedule_next_trickle(slot_idx, gen_seq, now_ms)
    local delay_ms = 50 + (((slot_idx + gen_seq) % 2) * 50)
    if now_ms > 0 then
        BW_LobbyState.next_tick_ms = now_ms + delay_ms
    else
        BW_LobbyState.next_tick_ms = 0
        local step = 4 + ((slot_idx + gen_seq) % 4)
        BW_LobbyState.next_tick_frame = BW_LobbyState.frame_counter + step
    end
end

local function bw_trickle_due(now_ms)
    if now_ms > 0 then
        if BW_LobbyState.next_tick_ms <= 0 or BW_LobbyState.next_tick_ms > now_ms + 5000 then
            return true
        end
        return now_ms >= BW_LobbyState.next_tick_ms
    end
    return BW_LobbyState.frame_counter >= BW_LobbyState.next_tick_frame
end

local function bw_settings_signature(humans)
    return bw_dvar_str("bots_manage_fill", "0") .. "|"
        .. bw_dvar_str("bots_manage_fill_mode", "0") .. "|"
        .. bw_dvar_str("bots_skill", "regular") .. "|"
        .. bw_dvar_str("bots_skill_own_team", "same") .. "|"
        .. bw_dvar_str("bots_loadout_rank", "-3") .. "|"
        .. bw_dvar_str("bots_loadout_prestige", "-2") .. "|"
        .. bw_dvar_str("ui_gametype", "war") .. "|"
        .. bw_dvar_str("bw_ded_random_names", "1") .. "|"
        .. bw_dvar_str("bw_ded_owner_name_pct", "20") .. "|"
        .. humans .. "|"
        .. bw_dvar_str("bots_skill_unc_cameo", "50") .. "|"
        .. bw_dvar_str("bots_personality_femboy", "10") .. "|"
        .. bw_dvar_str("ui_mapname", "mp_dome") .. "|"
        .. bw_dvar_str("bw_custom_map", "-") .. "|"
        .. bw_dvar_str("bw_custom_map_stock", "-") .. "|"
        .. bw_dvar_str("bots_brain_chemistry", "-1") .. "|"
        .. bw_dvar_str("bots_personality", "1") .. "|"
        .. bw_dvar_str("bots_personality_force", "rusher") .. "|"
        .. bw_dvar_str("bots_personality_names", "1") .. "|"
        .. bw_dvar_str("bots_personality_streamer", "50") .. "|"
        .. bw_dvar_str("bots_personality_actualbot", "50")
end

-- Signals bwded.dll's background dvar poller without requiring any pre-START-GAME engine command:
-- writes bw_lobby_roll_spec first (type-7 string dvar), then increments local req_seq into bw_lobby_roll_req.
local function bw_request_lobby_roll(sig)
    BW_LobbyState.req_seq = BW_LobbyState.req_seq + 1
    local req_str = "" .. BW_LobbyState.req_seq
    local spec = sig or ""
    Game.SetDvar("bw_lobby_roll_spec", spec)
    Game.SetDvar("bw_lobby_roll_req", req_str)
    Game.ExecuteCommand('set bw_lobby_roll_spec "' .. spec .. '"; set bw_lobby_roll_req "' .. req_str .. '"')
end

local function bw_load_roster_from_dvars(humans)
    local cap = bw_min2(BW_MAX_BOTS, BW_MAX_PLAYERS - humans)
    local list = {}
    for i = 1, cap do
        local name = Game.GetDvarString("bw_lobby_bot_name_" .. i)
        if name ~= nil and name ~= "" then
            local level_s = Game.GetDvarString("bw_lobby_bot_level_" .. i)
            if level_s == nil or level_s == "" then
                level_s = "1"
            end
            local shader = Game.GetDvarString("bw_lobby_bot_shader_" .. i)
            if shader == nil or shader == "" then
                shader = "rank_pvt1"
            end
            list[#list + 1] = {
                name = name,
                level = level_s,
                shader = shader,
                clan = bw_dvar_opt("bw_lobby_bot_clan_" .. i),
                tsh = bw_dvar_opt("bw_lobby_bot_tsh_" .. i),
                ttxt = bw_dvar_opt("bw_lobby_bot_ttxt_" .. i),
                trgb = bw_dvar_opt("bw_lobby_bot_trgb_" .. i),
                ish = bw_dvar_opt("bw_lobby_bot_ish_" .. i),
                arch = bw_dvar_opt("bw_lobby_bot_arch_" .. i),
            }
        end
    end
    return list
end

local function bw_render_lobby_bots(humans)
    local cap = bw_min2(BW_MAX_BOTS, BW_MAX_PLAYERS - humans)
    local shown = bw_min3(BW_LobbyState.shown_count, #BW_LobbyState.roster, cap)
    local target = bw_min2(BW_LobbyState.target_count, cap)
    if target <= 0 then
        bw_hide_all_lobby_bots()
        return
    end
    bw_show_header(humans, shown)

    local host_focus = Game.GetDvarInt("party_listFocus")
    local host_row = Game.GetDvarInt("party_selectedIndex")
    if host_focus == nil then
        host_focus = 0
    end
    if host_row == nil or host_row < 0 then
        host_row = 0
    end

    local mask_active = (host_focus == 1 and BW_LobbyState.hovered_slot == 0 and host_row < humans)
    local host_card_top = 0
    local host_card_bottom = 0
    if mask_active then
        host_card_top = bw_card_y_for_row(host_row)
        host_card_bottom = host_card_top + BW_CARD_H
    end

    local hovered_entry = nil
    for slot_idx = 1, BW_MAX_BOTS do
        local slot = BW_LobbySlots[slot_idx]
        if slot ~= nil then
            local bot_idx = slot_idx - humans + 1
            if bot_idx >= 1 and bot_idx <= shown and BW_LobbyState.roster[bot_idx] ~= nil then
                local row_y = BW_LIST_Y + (slot_idx * BW_ROW_H)
                local masked = mask_active and (row_y < host_card_bottom) and ((row_y + BW_ROW_H) > host_card_top)
                local is_hovered = (BW_LobbyState.hovered_slot == slot_idx)
                local entry = BW_LobbyState.roster[bot_idx]
                bw_show_slot(slot, slot_idx, bot_idx, entry, is_hovered, masked)
                if is_hovered then
                    hovered_entry = entry
                end
            else
                if BW_LobbyState.hovered_slot == slot_idx then
                    BW_LobbyState.hovered_slot = 0
                end
                bw_hide_slot(slot)
            end
        end
    end

    if hovered_entry ~= nil and BW_LobbyState.hovered_slot > 0 then
        bw_show_card_for_slot(BW_LobbyState.hovered_slot, hovered_entry)
    else
        bw_hide_all_cards()
    end
end

local function refresh_lobby_bot_btn()
    if BW_LobbyBotBtn == nil then
        return
    end
    local armed = (Game.GetDvarString("bw_ded_armed") == "1")
    if armed ~= BW_LobbyLastArmed then
        BW_LobbyLastArmed = armed
        if armed then
            BW_LobbyBotBtn:SetText("BOT WARFARE")
        else
            BW_LobbyBotBtn:SetText("")
            BW_LobbyBotBtn:SetMaterial("")
        end
    end
    if BW_LobbyUpdateBtn ~= nil then
        local upd_txt = ""
        if armed and Game.GetDvarString("bw_map_data_missing") == "1" then
            upd_txt = "^1MISSING MAP DATA"
        elseif armed and Game.GetDvarString("bw_update_available") == "1" then
            local btn_lbl = Game.GetDvarString("bw_update_lobby_btn")
            if btn_lbl ~= nil and btn_lbl ~= "" then
                upd_txt = btn_lbl
            else
                upd_txt = "^3UPDATE AVAILABLE"
            end
        end
        if upd_txt ~= BW_LobbyLastUpdateText then
            BW_LobbyLastUpdateText = upd_txt
            BW_LobbyUpdateBtn:SetText(upd_txt)
            if upd_txt == "" then
                BW_LobbyUpdateBtn:SetMaterial("")
            end
        end
    end
end

local function refresh_host_focus_state()
    if not BW_LobbyState.active then
        return
    end
    local hf = Game.GetDvarInt("party_listFocus")
    local hr = Game.GetDvarInt("party_selectedIndex")
    if hf == nil then
        hf = 0
    end
    if hr == nil or hr < 0 then
        hr = 0
    end
    if BW_LobbyState.host_focus_ignore_frames > 0 then
        if hf == 0 then
            BW_LobbyState.host_focus_ignore_frames = 0
            BW_LobbyState.last_host_focus = 0
            BW_LobbyState.last_host_row = hr
        else
            BW_LobbyState.host_focus_ignore_frames = BW_LobbyState.host_focus_ignore_frames - 1
            return
        end
    end
    if hf ~= BW_LobbyState.last_host_focus or hr ~= BW_LobbyState.last_host_row then
        local prev_hf = BW_LobbyState.last_host_focus
        BW_LobbyState.last_host_focus = hf
        BW_LobbyState.last_host_row = hr
        if hf == 1 and prev_hf == 0 and BW_LobbyState.hovered_slot ~= 0 then
            -- Focus returned to the stock human list; immediately dismiss any open bot card.
            BW_LobbyState.hovered_slot = 0
            bw_hide_all_cards()
        end
        BW_LobbyState.ui_dirty = true
    end
end

local function refresh_lobby_bots(now_ms)
    -- Strictly hidden and inert whenever unarmed (Online mode) or dedicated server toggled off.
    if not bw_is_lobby_active() then
        if BW_LobbyState.active or BW_LobbyState.header_shown or BW_LobbyState.chem_shown then
            BW_LobbyState.active = false
            BW_LobbyState.last_sig = nil
            BW_LobbyState.last_gen = nil
            BW_LobbyState.roster = {}
            BW_LobbyState.target_count = 0
            BW_LobbyState.shown_count = 0
            BW_LobbyState.next_tick_ms = 0
            BW_LobbyState.last_host_focus = 0
            BW_LobbyState.last_host_row = 0
            BW_LobbyState.host_focus_ignore_frames = 0
            BW_LobbyState.last_show_arch = ""
            bw_hide_all_lobby_bots()
            bw_hide_chemistry_strip()
        end
        BW_LobbyState.ui_dirty = false
        return
    end

    BW_LobbyState.active = true
    if not BW_LobbyState.bot_widgets_built and BW_LobbyMenu ~= nil and build_lobby_bot_widgets ~= nil then
        build_lobby_bot_widgets(BW_LobbyMenu)
    end
    local humans = bw_human_count()
    local sig = bw_settings_signature(humans)
    if sig ~= BW_LobbyState.last_sig then
        BW_LobbyState.last_sig = sig
        BW_LobbyState.last_humans = humans
        bw_request_lobby_roll(sig)
    end

    local gen = Game.GetDvarString("bw_lobby_gen") or ""
    if gen ~= "" and gen ~= BW_LobbyState.last_gen then
        local prev_gen = BW_LobbyState.last_gen
        BW_LobbyState.last_gen = gen
        BW_LobbyState.gen_seq = BW_LobbyState.gen_seq + 1
        BW_LobbyState.roster = bw_load_roster_from_dvars(humans)
        local new_target = #BW_LobbyState.roster
        BW_LobbyState.target_count = new_target

        if BW_LobbyState.pending_shuffle or prev_gen == nil then
            BW_LobbyState.pending_shuffle = false
            BW_LobbyState.shown_count = 0
            BW_LobbyState.hovered_slot = 0
            bw_hide_all_cards()
            bw_schedule_next_trickle(1, BW_LobbyState.gen_seq, now_ms)
        elseif new_target < BW_LobbyState.shown_count then
            -- Instant drop when fill is lowered or more humans join.
            BW_LobbyState.shown_count = new_target
        elseif new_target > BW_LobbyState.shown_count then
            bw_schedule_next_trickle(BW_LobbyState.shown_count + 1, BW_LobbyState.gen_seq, now_ms)
        end
        BW_LobbyState.ui_dirty = true
    end

    if humans ~= BW_LobbyState.last_humans then
        BW_LobbyState.last_humans = humans
        local cap = bw_min2(BW_MAX_BOTS, BW_MAX_PLAYERS - humans)
        if BW_LobbyState.target_count > cap then
            BW_LobbyState.target_count = cap
        end
        if BW_LobbyState.shown_count > cap then
            BW_LobbyState.shown_count = cap
        end
        BW_LobbyState.ui_dirty = true
    end

    local show_arch_s = Game.GetDvarString("bw_lobby_show_archetype") or ""
    if show_arch_s ~= BW_LobbyState.last_show_arch then
        BW_LobbyState.last_show_arch = show_arch_s
        if BW_LobbyState.hovered_slot > 0 then
            BW_LobbyState.ui_dirty = true
        end
    end

    refresh_host_focus_state()
    bw_refresh_chemistry_strip()

    -- Organic one-by-one join trickle paced in real wall-clock ms (50..100 ms/bot, FPS-independent) + join tick sound.
    local cap = bw_min2(BW_MAX_BOTS, BW_MAX_PLAYERS - humans)
    local want = bw_min3(BW_LobbyState.target_count, #BW_LobbyState.roster, cap)
    if not BW_LobbyState.pending_shuffle and BW_LobbyState.shown_count < want and bw_trickle_due(now_ms) then
        BW_LobbyState.shown_count = BW_LobbyState.shown_count + 1
        Game.PlaySound("mouse_over")
        bw_schedule_next_trickle(BW_LobbyState.shown_count + 1, BW_LobbyState.gen_seq, now_ms)
        BW_LobbyState.ui_dirty = true
    end

    if BW_LobbyState.ui_dirty then
        BW_LobbyState.ui_dirty = false
        bw_render_lobby_bots(humans)
    end
end

local function bw_add_item(menu, item)
    menu:AddItem(item)
    BW_LobbyRefs[#BW_LobbyRefs + 1] = item
    return item
end

local function bw_create_card_group(menu, cx, cy)
    local border = UI.Item.new()
    border:SetRect(cx, cy, BW_CARD_W, BW_CARD_H, 3, 1)
    border:SetType(UI.ItemType.Rectangle)
    border:SetBackColor(0, 0, 0, 0)
    bw_add_item(menu, border)

    local scanlines = UI.Item.new()
    scanlines:SetRect(cx + 1, cy + 1, 237, 37, 3, 1)
    scanlines:SetType(UI.ItemType.Image)
    scanlines:SetMaterial("")
    bw_add_item(menu, scanlines)

    local emblem = UI.Item.new()
    emblem:SetRect(cx + 3, cy + 3, 35, 35, 3, 1)
    emblem:SetType(UI.ItemType.Image)
    emblem:SetMaterial("")
    bw_add_item(menu, emblem)

    local title_bg = UI.Item.new()
    title_bg:SetRect(cx + 34, cy - 4, 157, 31, 3, 1)
    title_bg:SetType(UI.ItemType.Image)
    title_bg:SetMaterial("")
    bw_add_item(menu, title_bg)

    local title_txt = UI.Item.new()
    title_txt:SetRect(cx + 34, cy - 4, 157, 31, 3, 1)
    title_txt:SetType(UI.ItemType.Text)
    title_txt:SetFont(UI.Fonts.NormalFont)
    title_txt:SetTextScale(0.34)
    title_txt:SetTextOffset(6, 21)
    title_txt:SetTextInvertX(false)
    title_txt:SetText("")
    bw_add_item(menu, title_txt)

    local bot_name = UI.Item.new()
    bot_name:SetRect(cx + 40, cy + 22, 147, 17, 3, 1)
    bot_name:SetType(UI.ItemType.Text)
    bot_name:SetFont(UI.Fonts.NormalFont)
    bot_name:SetTextScale(0.34)
    bot_name:SetTextOffset(0, 13)
    bot_name:SetTextInvertX(false)
    bot_name:SetText("")
    bw_add_item(menu, bot_name)

    local clan = UI.Item.new()
    clan:SetRect(cx + 188, cy + 3, 51, 18, 3, 1)
    clan:SetType(UI.ItemType.Text)
    clan:SetFont(UI.Fonts.NormalFont)
    clan:SetTextScale(0.35)
    clan:SetTextOffset(0, 14)
    clan:SetTextInvertX(false)
    clan:SetText("")
    bw_add_item(menu, clan)

    local rank_icon = UI.Item.new()
    rank_icon:SetRect(cx + 192, cy + 19, 19, 19, 3, 1)
    rank_icon:SetType(UI.ItemType.Image)
    rank_icon:SetMaterial("")
    bw_add_item(menu, rank_icon)

    local rank_lvl = UI.Item.new()
    rank_lvl:SetRect(cx + 212, cy + 19, 22, 18, 3, 1)
    rank_lvl:SetType(UI.ItemType.Text)
    rank_lvl:SetFont(UI.Fonts.NormalFont)
    rank_lvl:SetTextScale(0.36)
    rank_lvl:SetTextOffset(0, 14)
    rank_lvl:SetTextInvertX(false)
    rank_lvl:SetText("")
    bw_add_item(menu, rank_lvl)

    local arch_bg = UI.Item.new()
    arch_bg:SetRect(cx, cy + BW_CARD_H, BW_CARD_W, BW_ARCH_H, 3, 1)
    arch_bg:SetType(UI.ItemType.Rectangle)
    arch_bg:SetBackColor(0, 0, 0, 0)
    bw_add_item(menu, arch_bg)

    local arch_txt = UI.Item.new()
    arch_txt:SetRect(cx + 6, cy + BW_CARD_H, 228, BW_ARCH_H, 3, 1)
    arch_txt:SetType(UI.ItemType.Text)
    arch_txt:SetFont(UI.Fonts.NormalFont)
    arch_txt:SetTextScale(0.29)
    arch_txt:SetTextOffset(0, 12)
    arch_txt:SetTextInvertX(false)
    arch_txt:SetText("")
    bw_add_item(menu, arch_txt)

    return {
        cx = cx,
        cy = cy,
        visible = false,
        arch_visible = false,
        name_scale = 0.34,
        border = border,
        scanlines = scanlines,
        emblem = emblem,
        title_bg = title_bg,
        title_txt = title_txt,
        bot_name = bot_name,
        clan = clan,
        rank_icon = rank_icon,
        rank_lvl = rank_lvl,
        arch_bg = arch_bg,
        arch_txt = arch_txt,
    }
end

build_lobby_bot_widgets = function(menu)
    -- Strict Online-mode isolation: never create interactive bot-row Buttons or
    -- hover cards unless bw_ded_armed == "1", so Online Private Match human rows stay 100% untouched.
    if BW_LobbyState.bot_widgets_built or Game.GetDvarString("bw_ded_armed") ~= "1" then
        return
    end
    BW_LobbyState.bot_widgets_built = true

    -- Compact top header bar (y=2..21, SHUFFLE LOBBY y=3..20) strictly above Row 0's host card (y=22..62).
    local hbg = UI.Item.new()
    hbg:SetRect(BW_LIST_X, BW_HEADER_Y, BW_LIST_W, BW_HEADER_H, 3, 1)
    hbg:SetType(UI.ItemType.Rectangle)
    hbg:SetBackColor(0, 0, 0, 0)
    bw_add_item(menu, hbg)
    BW_LobbyHeaderBg = hbg

    local htxt = UI.Item.new()
    htxt:SetRect(BW_LIST_X + 8, BW_HEADER_Y, 160, BW_HEADER_H, 3, 1)
    htxt:SetType(UI.ItemType.Text)
    htxt:SetFont(UI.Fonts.NormalFont)
    htxt:SetTextScale(0.32)
    htxt:SetTextOffset(0, 14)
    htxt:SetTextInvertX(false)
    htxt:SetText("")
    bw_add_item(menu, htxt)
    BW_LobbyHeaderText = htxt

    local sbtn = UI.Item.new()
    sbtn:SetRect(-110, BW_HEADER_Y + 1, 102, 17, 3, 1)
    sbtn:SetType(UI.ItemType.Button)
    sbtn:SetFont(UI.Fonts.NormalFont)
    sbtn:SetTextScale(0.27)
    sbtn:SetTextOffset(8, 13)
    sbtn:SetTextInvertX(false)
    sbtn:SetBackColor(0, 0, 0, 0)
    sbtn:SetText("")
    sbtn:OnFocus(function(m, btn)
        if bw_is_lobby_active() and BW_LobbyState.header_shown then
            btn:SetMaterial("navbar_selection_bar")
            Game.PlaySound("mouse_over")
        end
    end)
    sbtn:OnLeaveFocus(function(m, btn)
        btn:SetMaterial("")
        if bw_is_lobby_active() and BW_LobbyState.header_shown then
            btn:SetBackColor(0.14, 0.19, 0.16, 0.92)
        else
            btn:SetBackColor(0, 0, 0, 0)
        end
    end)
    sbtn:OnClick(function(m, btn)
        if not bw_is_lobby_active() or not BW_LobbyState.header_shown then
            return
        end
        Game.PlaySound("mouse_click")
        BW_LobbyState.pending_shuffle = true
        BW_LobbyState.shown_count = 0
        BW_LobbyState.hovered_slot = 0
        bw_hide_all_cards()
        BW_LobbyState.ui_dirty = true
        bw_request_lobby_roll(bw_settings_signature(bw_human_count()))
    end)
    bw_add_item(menu, sbtn)
    BW_LobbyShuffleBtn = sbtn

    -- Opt-in Upcoming Lobby Chemistry strip beneath the left map preview (x=-64, y=330, w=301, h=24, align 1,1).
    local chem_bg = UI.Item.new()
    chem_bg:SetRect(BW_CHEM_X, BW_CHEM_Y, BW_CHEM_W, BW_CHEM_H, 1, 1)
    chem_bg:SetType(UI.ItemType.Rectangle)
    chem_bg:SetBackColor(0, 0, 0, 0)
    bw_add_item(menu, chem_bg)
    BW_LobbyChemBg = chem_bg

    local chem_txt = UI.Item.new()
    chem_txt:SetRect(BW_CHEM_X + 8, BW_CHEM_Y, BW_CHEM_W - 16, BW_CHEM_H, 1, 1)
    chem_txt:SetType(UI.ItemType.Text)
    chem_txt:SetFont(UI.Fonts.NormalFont)
    chem_txt:SetTextScale(0.30)
    chem_txt:SetTextOffset(0, 17)
    chem_txt:SetTextInvertX(false)
    chem_txt:SetText("")
    bw_add_item(menu, chem_txt)
    BW_LobbyChemText = chem_txt

    -- Pre-allocate 17 stock-aligned pure-Lua row slots directly under host row 0:
    -- Name at +40 (w=156, scale 0.375) | Rank Icon at +200 (18x18) | Level at +220 (w=28, scale 0.375).
    local init_humans = bw_human_count()
    BW_LobbySlots = {}
    for i = 1, BW_MAX_BOTS do
        local slot_idx = i
        local row_y = BW_LIST_Y + (slot_idx * BW_ROW_H)

        local bg = UI.Item.new()
        bg:SetRect(BW_LIST_X, row_y, BW_LIST_W, BW_ROW_H, 3, 1)
        bg:SetType(UI.ItemType.Rectangle)
        bg:SetBackColor(0, 0, 0, 0)
        bw_add_item(menu, bg)

        local name = UI.Item.new()
        name:SetRect(BW_LIST_X + 40, row_y, 156, BW_ROW_H, 3, 1)
        name:SetType(UI.ItemType.Text)
        name:SetFont(UI.Fonts.NormalFont)
        name:SetTextScale(0.375)
        name:SetTextOffset(0, 15)
        name:SetTextInvertX(false)
        name:SetText("")
        bw_add_item(menu, name)

        local icon = UI.Item.new()
        icon:SetRect(BW_LIST_X + 200, row_y + 1, 18, 18, 3, 1)
        icon:SetType(UI.ItemType.Image)
        icon:SetMaterial("")
        bw_add_item(menu, icon)

        local level = UI.Item.new()
        level:SetRect(BW_LIST_X + 220, row_y, 28, BW_ROW_H, 3, 1)
        level:SetType(UI.ItemType.Text)
        level:SetFont(UI.Fonts.NormalFont)
        level:SetTextScale(0.375)
        level:SetTextOffset(0, 15)
        level:SetTextInvertX(false)
        level:SetText("")
        bw_add_item(menu, level)

        local btn = UI.Item.new()
        local btn_parked = false
        if slot_idx < init_humans then
            -- Never place a bot hit-rect over real human rows already present in multi-human LAN.
            btn:SetRect(-9999, -9999, 1, 1, 3, 1)
            btn_parked = true
        else
            -- Initialize at the real row rect before AddItem so Stage 0 F2 hover never deadlocks
            -- off-screen if MenuOverlay freezes SetRect; bw_hide_slot() parks inactive rows when
            -- BW_CARD_DYNAMIC_RECT is true.
            btn:SetRect(BW_LIST_X, row_y, BW_LIST_W, BW_ROW_H, 3, 1)
        end
        btn:SetType(UI.ItemType.Button)
        btn:SetFont(UI.Fonts.NormalFont)
        btn:SetTextScale(0.25)
        btn:SetTextOffset(0, 0)
        btn:SetTextInvertX(false)
        btn:SetBackColor(0, 0, 0, 0)
        btn:SetMaterial("")
        btn:SetText("")
        btn:OnFocus(function(m, b)
            local slot = BW_LobbySlots[slot_idx]
            if not bw_is_lobby_active() or slot == nil or not slot.active_row then
                return
            end
            local entry = BW_LobbyState.roster[slot.bot_idx]
            if entry == nil then
                return
            end
            local prev_hover = BW_LobbyState.hovered_slot
            -- Immediately dismiss the stock host hover card when sweeping from Row 0 onto a bot row.
            Game.SetDvar("party_listFocus", "0")
            BW_LobbyState.last_host_focus = 0
            BW_LobbyState.host_focus_ignore_frames = 3
            BW_LobbyState.hovered_slot = slot_idx
            if prev_hover > 0 and prev_hover ~= slot_idx then
                local prev_slot = BW_LobbySlots[prev_hover]
                if prev_slot ~= nil and prev_slot.visible then
                    prev_slot.highlighted = false
                    bw_set_slot_bg(prev_slot, prev_hover, false)
                end
            end
            bw_show_slot(slot, slot_idx, slot.bot_idx, entry, true, false)
            bw_show_card_for_slot(slot_idx, entry)
            Game.PlaySound("mouse_over")
            BW_LobbyState.ui_dirty = true
        end)
        btn:OnLeaveFocus(function(m, b)
            local slot = BW_LobbySlots[slot_idx]
            if slot ~= nil and slot.visible then
                slot.highlighted = false
                bw_set_slot_bg(slot, slot_idx, false)
            end
            if BW_LobbyState.hovered_slot == slot_idx then
                BW_LobbyState.hovered_slot = 0
                bw_hide_all_cards()
                BW_LobbyState.ui_dirty = true
            end
        end)
        btn:OnClick(function(m, b)
            -- Intentionally silent on bot rows.
        end)
        bw_add_item(menu, btn)

        BW_LobbySlots[slot_idx] = {
            bg = bg,
            icon = icon,
            level = level,
            name = name,
            btn = btn,
            btn_parked = btn_parked,
            active_row = false,
            bot_idx = 0,
            visible = false,
            highlighted = false,
            shader = "",
            level_text = "",
            name_text = "",
        }
    end

    -- Bot Hover Player Card added AFTER all 17 bot rows in AddItem order so no bot row ever clips over it.
    BW_LobbyCardShared = nil
    BW_LobbyCardSlots = {}
    if BW_CARD_DYNAMIC_RECT then
        BW_LobbyCardShared = bw_create_card_group(menu, BW_CARD_X, bw_card_y_for_row(1))
    else
        for i = 1, BW_MAX_BOTS do
            BW_LobbyCardSlots[i] = bw_create_card_group(menu, BW_CARD_X, bw_card_y_for_row(i))
        end
    end
end

function Init()
    local menu = UI.MenuOverlay.new("menu_xboxlive_privatelobby")
    -- Anchor overlay menu in a global so Lua GC never frees it (and all overlay items) after 5-10 s.
    BW_LobbyMenu = menu
    -- Seed req_seq via GetDvarString (bw_lobby_roll_req is a type-7 string dvar; never read with GetDvarInt).
    -- Starting at 1 when already "1" (so first roll sends "2") and 0 otherwise (so first roll sends "1")
    -- guarantees the first post-Com_Restart roll is always positive and always differs from bwded's last_req.
    if Game.GetDvarString("bw_lobby_roll_req") == "1" then
        BW_LobbyState.req_seq = 1
    else
        BW_LobbyState.req_seq = 0
    end
    -- Row 5 BOT WARFARE button using exact common.lua Menu_AddButton row-5 geometry,
    -- starting hidden and strictly gated on bw_ded_armed == "1" (zero :IsVisible callbacks).
    local bw_btn = UI.Item.new()
    bw_btn:SetRect(-64, 135, 300, 17, 1, 1)
    bw_btn:SetType(UI.ItemType.Button)
    bw_btn:SetFont(UI.Fonts.NormalFont)
    bw_btn:SetTextScale(0.375)
    bw_btn:SetTextOffset(277, 18)
    bw_btn:SetTextInvertX(true)
    bw_btn:SetText("")
    bw_btn:SetMaterial("")
    bw_btn:OnFocus(function(m, btn)
        if Game.GetDvarString("bw_ded_armed") == "1" then
            btn:SetMaterial("navbar_selection_bar")
            Game.PlaySound("mouse_over")
        end
    end)
    bw_btn:OnLeaveFocus(function(m, btn)
        btn:SetMaterial("")
    end)
    bw_btn:OnClick(function(m, btn)
        if Game.GetDvarString("bw_ded_armed") == "1" then
            Game.PlaySound("mouse_click")
            Game.OpenMenu("bots_warfare")
        end
    end)
    bw_add_item(menu, bw_btn)
    BW_LobbyBotBtn = bw_btn

    -- Row 6 UPDATE AVAILABLE / MISSING MAP DATA button (y=155, strictly hidden unless armed in LAN mode).
    local upd_btn = UI.Item.new()
    upd_btn:SetRect(-64, 155, 300, 17, 1, 1)
    upd_btn:SetType(UI.ItemType.Button)
    upd_btn:SetFont(UI.Fonts.NormalFont)
    upd_btn:SetTextScale(0.35)
    upd_btn:SetTextOffset(277, 18)
    upd_btn:SetTextInvertX(true)
    upd_btn:SetText("")
    upd_btn:SetMaterial("")
    upd_btn:OnFocus(function(m, btn)
        if Game.GetDvarString("bw_ded_armed") == "1" and
           (Game.GetDvarString("bw_map_data_missing") == "1" or Game.GetDvarString("bw_update_available") == "1") then
            btn:SetMaterial("navbar_selection_bar")
            Game.PlaySound("mouse_over")
        end
    end)
    upd_btn:OnLeaveFocus(function(m, btn)
        btn:SetMaterial("")
    end)
    upd_btn:OnClick(function(m, btn)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            return
        end
        if Game.GetDvarString("bw_map_data_missing") == "1" then
            Game.PlaySound("mouse_click")
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
        elseif Game.GetDvarString("bw_update_available") == "1" then
            Game.PlaySound("mouse_click")
            Game.OpenMenu("bw_update_popup")
        end
    end)
    bw_add_item(menu, upd_btn)
    BW_LobbyUpdateBtn = upd_btn

    -- Invisible throttled ~40 ms poller anchor (toggles Row 5/6 buttons + lobby bot roster in LAN mode only).
    local poll = UI.Item.new()
    poll:SetRect(-64, 174, 1, 1, 1, 1)
    poll:SetType(UI.ItemType.Text)
    poll:SetFont(UI.Fonts.NormalFont)
    poll:SetTextScale(0.25)
    poll:SetTextOffset(0, 0)
    poll:SetTextInvertX(false)
    poll:SetText("")
    poll:OnFrame(function(m, item)
        BW_LobbyState.frame_counter = BW_LobbyState.frame_counter + 1
        refresh_host_focus_state()
        local clk_s = Game.GetDvarString("bw_lobby_clock_ms")
        if clk_s ~= nil and clk_s ~= "" and clk_s ~= BW_LobbyState.last_clock_str then
            BW_LobbyState.last_clock_str = clk_s
            BW_LobbyState.clock_ticks = BW_LobbyState.clock_ticks + 1
            BW_LobbyState.stale_frames = 0
            local now_ms = BW_LobbyState.clock_ticks * 50
            refresh_lobby_bot_btn()
            refresh_lobby_bots(now_ms)
            return
        end
        BW_LobbyState.stale_frames = BW_LobbyState.stale_frames + 1
        if BW_LobbyState.ui_dirty then
            refresh_lobby_bot_btn()
            refresh_lobby_bots(BW_LobbyState.clock_ticks * 50)
        elseif clk_s == nil or clk_s == "" then
            if (BW_LobbyState.frame_counter % 10) == 1 then
                refresh_lobby_bot_btn()
                refresh_lobby_bots(0)
            end
        elseif BW_LobbyState.stale_frames >= 60 then
            BW_LobbyState.stale_frames = 0
            BW_LobbyState.clock_ticks = BW_LobbyState.clock_ticks + 1
            refresh_lobby_bot_btn()
            refresh_lobby_bots(BW_LobbyState.clock_ticks * 50)
        end
    end)
    bw_add_item(menu, poll)
    BW_LobbyPollItem = poll
    refresh_lobby_bot_btn()

    if Game.GetDvarString("bw_ded_armed") == "1" then
        build_lobby_bot_widgets(menu)
    end
end
