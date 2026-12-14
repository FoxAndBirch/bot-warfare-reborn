-- Private lobby overlay (100% pure core Lua 5.3 + Game.* + UI.*, ZERO Lua stdlib):
--   * Strictly LAN-only: every BWR menu element is hidden and inert unless bw_ded_armed == "1"
--     (Online mode stays completely vanilla).
--   * Row 5 BOT WARFARE button (row 4 overlaps stock focus description; row 5 is clear;
--     shown only when bw_ded_armed == "1").
--   * Stage 2 Pure-Lua Lobby Bot Roster (strictly active ONLY when bw_ded_armed == "1"
--     and bw_ded_enable ~= "0"; 100% hidden and inert otherwise):
--       - Reads pre-split dvars published by bwded.dll:
--           bw_lobby_bot_name_1..17, bw_lobby_bot_level_1..17 ("1".."80"),
--           bw_lobby_bot_shader_1..17 (F1-verified startup-resident shader),
--           with unused slots cleared to "" and bw_lobby_gen published LAST.
--       - Draws [Name] [Emblem] [Level] rows directly beneath real human rows
--         (row 0 at y=34..53.5 is the host; fixed slots 1..17 sit at y = 34 + (i * 20),
--         h = 20, ha=3, va=1; uniform integer pitch & height so rows sit flush with zero gaps,
--         and all SetRect args stay strict Lua 5.3 integers because Plutonium Kaguya binds
--         SetRect(int,int,int,int,int,int) and throws on floats, and all rects are fixed before
--         menu:AddItem() because MenuOverlay copies rects on AddItem).
--       - Trickles bots in one-by-one using wall-clock ms (bw_lobby_clock_ms, FPS-independent) + instant drop.
--       - Includes live N/18 Players count and compact SHUFFLE LOBBY button at y=6 (h=25, opaque cover).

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
BW_LobbySlots = {}

BW_LobbyState = {
    active = false,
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
}

-- All SetRect coordinates MUST stay strict Lua 5.3 integers (Kaguya SetRect binds int, not float).
local BW_LIST_X = -281
local BW_LIST_Y = 34
local BW_LIST_W = 281
local BW_ROW_H = 20
local BW_HEADER_Y = 6
local BW_HEADER_H = 25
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

local function bw_dvar_str(name, fallback)
    local v = Game.GetDvarString(name)
    if v == nil or v == "" then
        return fallback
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

local function bw_hide_slot(slot)
    if not slot.visible then
        return
    end
    slot.visible = false
    slot.shader = ""
    slot.level_text = ""
    slot.name_text = ""
    slot.bg:SetBackColor(0, 0, 0, 0)
    slot.icon:SetMaterial("")
    slot.level:SetText("")
    slot.name:SetText("")
end

local function bw_show_slot(slot, slot_idx, entry)
    local level_txt = "^7" .. entry.level
    local name_txt = "^7" .. entry.name
    if slot.visible and slot.shader == entry.shader
        and slot.level_text == level_txt and slot.name_text == name_txt then
        return
    end
    slot.visible = true
    slot.shader = entry.shader
    slot.level_text = level_txt
    slot.name_text = name_txt

    if (slot_idx % 2) == 1 then
        slot.bg:SetBackColor(0.05, 0.06, 0.06, 0.44)
    else
        slot.bg:SetBackColor(0.09, 0.11, 0.10, 0.50)
    end
    slot.name:SetText(name_txt)
    slot.icon:SetMaterial(entry.shader)
    slot.level:SetText(level_txt)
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

local function bw_hide_all_lobby_bots()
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
        .. bw_dvar_str("bots_personality_femboy", "10")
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
    for slot_idx = 1, BW_MAX_BOTS do
        local slot = BW_LobbySlots[slot_idx]
        if slot ~= nil then
            local bot_idx = slot_idx - humans + 1
            if bot_idx >= 1 and bot_idx <= shown and BW_LobbyState.roster[bot_idx] ~= nil then
                bw_show_slot(slot, slot_idx, BW_LobbyState.roster[bot_idx])
            else
                bw_hide_slot(slot)
            end
        end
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
            upd_txt = "^1MISSING MAP DATA - CLICK TO DOWNLOAD"
        elseif armed and Game.GetDvarString("bw_update_available") == "1" then
            local lbl = Game.GetDvarString("bw_update_label")
            if lbl ~= nil and lbl ~= "" then
                upd_txt = "^3UPDATE AVAILABLE (" .. lbl .. ")"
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

local function refresh_lobby_bots(now_ms)
    -- Strictly hidden and inert whenever unarmed (Online mode) or dedicated server toggled off.
    if not bw_is_lobby_active() then
        if BW_LobbyState.active or BW_LobbyState.header_shown then
            BW_LobbyState.active = false
            BW_LobbyState.last_sig = nil
            BW_LobbyState.last_gen = nil
            BW_LobbyState.roster = {}
            BW_LobbyState.target_count = 0
            BW_LobbyState.shown_count = 0
            BW_LobbyState.next_tick_ms = 0
            bw_hide_all_lobby_bots()
        end
        BW_LobbyState.ui_dirty = false
        return
    end

    BW_LobbyState.active = true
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

local function build_lobby_bot_widgets(menu)
    -- Right-panel live total player count header (fixed non-zero rects set BEFORE AddItem;
    -- hidden purely via transparent backcolor / empty material / empty text).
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
    htxt:SetTextScale(0.35)
    htxt:SetTextOffset(0, 18)
    htxt:SetTextInvertX(false)
    htxt:SetText("")
    bw_add_item(menu, htxt)
    BW_LobbyHeaderText = htxt

    local sbtn = UI.Item.new()
    sbtn:SetRect(-110, BW_HEADER_Y + 3, 102, 19, 3, 1)
    sbtn:SetType(UI.ItemType.Button)
    sbtn:SetFont(UI.Fonts.NormalFont)
    sbtn:SetTextScale(0.28)
    sbtn:SetTextOffset(8, 14)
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
        BW_LobbyState.ui_dirty = true
        bw_request_lobby_roll(bw_settings_signature(bw_human_count()))
    end)
    bw_add_item(menu, sbtn)
    BW_LobbyShuffleBtn = sbtn

    -- Pre-allocate 17 fixed-rect pure-Lua row slots directly under host row 0 (y = 34..53.5):
    -- native MW3 column order aligned under host row: Name (+8, w=188) | Emblem (+202, 16x16) | Level (+222, w=28).
    -- Uses uniform integer pitch == BW_ROW_H (20) starting at y = 54 so adjacent rows sit flush with zero gaps.
    BW_LobbySlots = {}
    for i = 1, BW_MAX_BOTS do
        local row_y = BW_LIST_Y + (i * BW_ROW_H)

        local bg = UI.Item.new()
        bg:SetRect(BW_LIST_X, row_y, BW_LIST_W, BW_ROW_H, 3, 1)
        bg:SetType(UI.ItemType.Rectangle)
        bg:SetBackColor(0, 0, 0, 0)
        bw_add_item(menu, bg)

        local name = UI.Item.new()
        name:SetRect(BW_LIST_X + 8, row_y, 188, BW_ROW_H, 3, 1)
        name:SetType(UI.ItemType.Text)
        name:SetFont(UI.Fonts.NormalFont)
        name:SetTextScale(0.34)
        name:SetTextOffset(0, 15)
        name:SetTextInvertX(false)
        name:SetText("")
        bw_add_item(menu, name)

        local icon = UI.Item.new()
        icon:SetRect(BW_LIST_X + 202, row_y + 2, 16, 16, 3, 1)
        icon:SetType(UI.ItemType.Image)
        icon:SetMaterial("")
        bw_add_item(menu, icon)

        local level = UI.Item.new()
        level:SetRect(BW_LIST_X + 222, row_y, 28, BW_ROW_H, 3, 1)
        level:SetType(UI.ItemType.Text)
        level:SetFont(UI.Fonts.NormalFont)
        level:SetTextScale(0.33)
        level:SetTextOffset(0, 15)
        level:SetTextInvertX(false)
        level:SetText("")
        bw_add_item(menu, level)

        BW_LobbySlots[i] = {
            bg = bg,
            icon = icon,
            level = level,
            name = name,
            visible = false,
            shader = "",
            level_text = "",
            name_text = "",
        }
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

    build_lobby_bot_widgets(menu)
end
