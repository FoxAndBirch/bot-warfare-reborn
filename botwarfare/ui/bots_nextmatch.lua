-- Bot Warfare Reborn: standalone mouse-clickable End-of-Game Next Match screen
-- + lightweight Scoreboard grace/peek overlay.
-- Pure core Lua 5.3 + Game.* + UI.* (ZERO Lua stdlib, ZERO :IsVisible(),
-- ZERO :SetPopup(true), 100% strict integer SetRect args, global-anchored menus).
-- Opened by bwded.dll (CG_ScoresUp(0) + 'openmenu bots_nextmatch') whenever the
-- server increments bw_nm_open ('1', '2', ...); clicks reply via
-- BW_NMMenu:ScriptResponse("bwnm_*") -> GSC menuresponse.

BW_NMMenuName = "bots_nextmatch"
BW_NMMenu = nil
BW_NMRefs = {}

BW_NMSbOverlay = nil
BW_NMSbRefs = {}
BW_NMSbBg = nil
BW_NMSbBar = nil
BW_NMSbText = nil

-- Canonical 41 built-in map list (alphabetical, matches tools/botplay.py next_match_map_choices).
-- Optional forum usermaps are appended dynamically on Page 3 (Custom) when installed in usermaps/.
-- Page 1: indices 1..23 (A - L, 23 maps); Page 2: indices 24..41 (M - V, 18 maps).
BW_NMMaps = {
    { id = "mp_aground_ss", name = "Aground" },
    { id = "mp_plaza2", name = "Arkaden" },
    { id = "mp_mogadishu", name = "Bakaara" },
    { id = "mp_morningwood", name = "Black Box" },
    { id = "mp_boardwalk", name = "Boardwalk" },
    { id = "mp_bootleg", name = "Bootleg" },
    { id = "mp_carbon", name = "Carbon" },
    { id = "mp_shipbreaker", name = "Decommission" },
    { id = "mp_dome", name = "Dome" },
    { id = "mp_exchange", name = "Downturn" },
    { id = "mp_courtyard_ss", name = "Erosion" },
    { id = "mp_lambeth", name = "Fallen" },
    { id = "mp_favela", name = "Favela" },
    { id = "mp_cement", name = "Foundation" },
    { id = "mp_hillside_ss", name = "Getaway" },
    { id = "mp_moab", name = "Gulch" },
    { id = "mp_hardhat", name = "Hardhat" },
    { id = "mp_highrise", name = "Highrise" },
    { id = "mp_interchange", name = "Interchange" },
    { id = "mp_crosswalk_ss", name = "Intersection" },
    { id = "mp_park", name = "Liberation" },
    { id = "mp_alpha", name = "Lockdown" },
    { id = "mp_restrepo_ss", name = "Lookout" },
    { id = "mp_bravo", name = "Mission" },
    { id = "mp_nuked", name = "Nuketown" },
    { id = "mp_qadeem", name = "Oasis" },
    { id = "mp_roughneck", name = "Off Shore" },
    { id = "mp_radar", name = "Outpost" },
    { id = "mp_overwatch", name = "Overwatch" },
    { id = "mp_nola", name = "Parish" },
    { id = "mp_italy", name = "Piazza" },
    { id = "mp_paris", name = "Resistance" },
    { id = "mp_rust", name = "Rust" },
    { id = "mp_meteora", name = "Sanctuary" },
    { id = "mp_seatown", name = "Seatown" },
    { id = "mp_nightshift", name = "Skidrow" },
    { id = "mp_terminal_cls", name = "Terminal" },
    { id = "mp_burn_ss", name = "U-Turn" },
    { id = "mp_underground", name = "Underground" },
    { id = "mp_village", name = "Village" },
    { id = "mp_six_ss", name = "Vortex" },
}

-- Canonical 12-mode list (matches tools/botplay.py BOTPLAY_MODES + codlab/games/iw5/nextmatch.py).
BW_NMModes = {
    { id = "war", name = "Team Deathmatch", short = "TDM" },
    { id = "dom", name = "Domination", short = "Domination" },
    { id = "koth", name = "Headquarters", short = "Headquarters" },
    { id = "sd", name = "Search and Destroy", short = "S&D" },
    { id = "dd", name = "Demolition", short = "Demolition" },
    { id = "conf", name = "Kill Confirmed", short = "Kill Conf." },
    { id = "ctf", name = "Capture the Flag", short = "CTF" },
    { id = "sab", name = "Sabotage", short = "Sabotage" },
    { id = "grnd", name = "Drop Zone", short = "Drop Zone" },
    { id = "tdef", name = "Team Defender", short = "Team Def." },
    { id = "infect", name = "Infected", short = "Infected" },
    { id = "dm", name = "Free-for-all", short = "Free-for-All" },
}

BW_NMTitleSubItem = nil
BW_NMCountdownItem = nil
BW_NMConfirmItem = nil
BW_NMMapHdrItem = nil
BW_NMFillValItem = nil
BW_NMSkillValItem = nil
BW_NMPage1Btn = nil
BW_NMPage2Btn = nil
BW_NMPage3Btn = nil
BW_NMAvailMaps = {}
BW_NMCustomMaps = {}
BW_NMModeBtns = {}
BW_NMMapBtns = {}
BW_NMMapCoords = {}

BW_EscOvMarines = nil
BW_EscOvOpfor = nil
BW_EscOvClass = nil
BW_EscOvTeam = nil
BW_EscOvRefs = {}
BW_EscCooldown = 0

BW_NMState = {
    frame_counter = 0,
    sb_frame_counter = 0,
    ready_gen = "",
    page = 1,
    manual_page = false,
    sel_map_id = "",
    sel_map_name = "",
    pending_map_id = "",
    pending_map_frames = 0,
    cur_map_id = "",
    sel_mode_id = "",
    sel_mode_name = "",
    pending_mode_id = "",
    pending_mode_frames = 0,
    last_cur = nil,
    last_time = nil,
    last_confirm = nil,
    sel_fill = "12",
    sel_fmode = "0",
    sel_skill = "Regular",
    last_fill_disp = nil,
    last_skill_disp = nil,
    sent_action = false,
    sb_shown = false,
    sb_last_text = nil,
}

local function bw_nm_add_item(menu, item)
    menu:AddItem(item)
    BW_NMRefs[#BW_NMRefs + 1] = item
    return item
end

local function bw_nm_sb_add_item(menu, item)
    menu:AddItem(item)
    BW_NMSbRefs[#BW_NMSbRefs + 1] = item
    return item
end

local function bw_nm_send(resp)
    if BW_NMMenu ~= nil then
        BW_NMMenu:ScriptResponse(resp)
    end
end

local function bw_nm_dvar(name, fallback)
    local v = Game.GetDvarString(name)
    if v == nil or v == "" then
        return fallback
    end
    return v
end

local function bw_nm_is_stock_map(map_id)
    for i = 1, #BW_NMMaps do
        if BW_NMMaps[i].id == map_id then
            return true
        end
    end
    return false
end

local function bw_nm_page1_count()
    local n = #BW_NMAvailMaps
    if n <= 27 then
        return n
    end
    if n == 41 then
        return 23
    end
    return (n + 1) // 2
end

local function bw_nm_reload_avail_maps()
    local use_filter = (Game.GetDvarString("bw_stock_map_filter") == "1")
    local avail = {}
    if use_filter then
        for i = 1, #BW_NMMaps do
            local entry = BW_NMMaps[i]
            if Game.GetDvarString("bw_nm_miss_" .. entry.id) ~= "1" then
                avail[#avail + 1] = entry
            end
        end
    end
    if #avail == 0 then
        for i = 1, #BW_NMMaps do
            avail[i] = BW_NMMaps[i]
        end
    end
    BW_NMAvailMaps = avail
    if #BW_NMAvailMaps <= 27 and BW_NMState.page == 2 then
        BW_NMState.page = 1
    end
end

local function bw_nm_reload_custom_maps()
    local custom = {}
    local seen = {}
    for i = 1, 64 do
        local id = Game.GetDvarString("bw_usermap_" .. i)
        if id == nil or id == "" then
            break
        end
        if not seen[id] and not bw_nm_is_stock_map(id) then
            seen[id] = true
            local lbl = Game.GetDvarString("bw_usermap_label_" .. i)
            if lbl == nil or lbl == "" then
                lbl = id
            end
            custom[#custom + 1] = { id = id, name = lbl }
        end
    end
    BW_NMCustomMaps = custom
    if #BW_NMCustomMaps == 0 and BW_NMState.page == 3 then
        BW_NMState.page = 1
    end
end

local function bw_nm_find_map_page(map_id)
    local p1 = bw_nm_page1_count()
    for i = 1, #BW_NMAvailMaps do
        if BW_NMAvailMaps[i].id == map_id then
            if i <= p1 then
                return 1
            end
            return 2
        end
    end
    for i = 1, #BW_NMCustomMaps do
        if BW_NMCustomMaps[i].id == map_id then
            return 3
        end
    end
    return 1
end

local function bw_nm_map_name_for(map_id, fallback)
    for i = 1, #BW_NMMaps do
        if BW_NMMaps[i].id == map_id then
            return BW_NMMaps[i].name
        end
    end
    for i = 1, #BW_NMCustomMaps do
        if BW_NMCustomMaps[i].id == map_id then
            return BW_NMCustomMaps[i].name
        end
    end
    return fallback
end

local function bw_nm_mode_name_for(mode_id, fallback)
    for i = 1, #BW_NMModes do
        if BW_NMModes[i].id == mode_id then
            return BW_NMModes[i].name
        end
    end
    return fallback
end

local function bw_nm_make_rect(menu, x, y, w, h, r, g, b, a)
    local item = UI.Item.new()
    item:SetRect(x, y, w, h, 2, 2)
    item:SetType(UI.ItemType.Rectangle)
    item:SetBackColor(r, g, b, a)
    return bw_nm_add_item(menu, item)
end

local function bw_nm_make_text(menu, x, y, w, h, font, scale, ox, oy, invert_x, text)
    local item = UI.Item.new()
    item:SetRect(x, y, w, h, 2, 2)
    item:SetType(UI.ItemType.Text)
    item:SetFont(font)
    item:SetTextScale(scale)
    item:SetTextOffset(ox, oy)
    item:SetTextInvertX(invert_x)
    item:SetText(text)
    return bw_nm_add_item(menu, item)
end

local function bw_nm_make_button(menu, x, y, w, h, ox, oy, scale, text, br, bg, bb, ba, hr, hg, hb, ha, onclick)
    local btn = UI.Item.new()
    btn:SetRect(x, y, w, h, 2, 2)
    btn:SetType(UI.ItemType.Button)
    btn:SetFont(UI.Fonts.NormalFont)
    btn:SetTextScale(scale)
    btn:SetTextOffset(ox, oy)
    btn:SetTextInvertX(false)
    btn:SetText(text)
    btn:SetBackColor(br, bg, bb, ba)
    btn:OnFocus(function(m, b)
        b:SetBackColor(hr, hg, hb, ha)
        Game.PlaySound("mouse_over")
    end)
    btn:OnLeaveFocus(function(m, b)
        b:SetBackColor(br, bg, bb, ba)
    end)
    btn:OnClick(function(m, b)
        Game.PlaySound("mouse_click")
        onclick(m, b)
    end)
    return bw_nm_add_item(menu, btn)
end

local function bw_nm_update_confirm()
    if BW_NMConfirmItem == nil then
        return
    end
    local mname = BW_NMState.sel_map_name
    if mname == nil or mname == "" then
        mname = bw_nm_map_name_for(BW_NMState.sel_map_id, "This Map Again")
    end
    local gname = BW_NMState.sel_mode_name
    if gname == nil or gname == "" then
        gname = bw_nm_mode_name_for(BW_NMState.sel_mode_id, "Current Mode")
    end
    local unit = "Bots"
    if BW_NMState.sel_fmode == "0" then
        unit = "Players"
    end
    local line = "^2NEXT:  ^7" .. mname .. "  ^7-  ^3" .. gname .. "  ^7|  ^7" .. BW_NMState.sel_fill .. " " .. unit .. " ^7(^3" .. BW_NMState.sel_skill .. "^7)"
    if line ~= BW_NMState.last_confirm then
        BW_NMState.last_confirm = line
        BW_NMConfirmItem:SetText(line)
    end
end

local function bw_nm_style_mode_btn(idx, hovered)
    local btn = BW_NMModeBtns[idx]
    local entry = BW_NMModes[idx]
    if btn == nil or entry == nil then
        return
    end
    local active = (entry.id == BW_NMState.sel_mode_id)
    if active then
        if hovered then
            btn:SetBackColor(0.22, 0.58, 0.26, 0.98)
        else
            btn:SetBackColor(0.16, 0.48, 0.20, 0.96)
        end
        btn:SetText("^2> ^7" .. entry.short)
    else
        if hovered then
            btn:SetBackColor(0.18, 0.26, 0.21, 0.96)
        else
            btn:SetBackColor(0.10, 0.14, 0.12, 0.92)
        end
        btn:SetText("^7" .. entry.short)
    end
end

local function bw_nm_refresh_modes()
    for i = 1, #BW_NMModes do
        bw_nm_style_mode_btn(i, false)
    end
end

local function bw_nm_style_page_tabs()
    local avail_n = #BW_NMAvailMaps
    local p1_n = bw_nm_page1_count()
    local p2_n = avail_n - p1_n
    local custom_n = #BW_NMCustomMaps
    local total_n = avail_n + custom_n
    local full_catalog = (avail_n == 41)

    if p2_n > 0 and custom_n > 0 then
        if BW_NMMapHdrItem ~= nil then
            BW_NMMapHdrItem:SetRect(-286, -68, 148, 22, 2, 2)
            BW_NMMapHdrItem:SetText("^7SELECT MAP  (" .. total_n .. ")")
        end
        if BW_NMPage1Btn ~= nil then
            BW_NMPage1Btn:SetRect(-134, -68, 136, 22, 2, 2)
            BW_NMPage1Btn:SetTextOffset(8, 15)
            local lbl1 = "A-L (23)"
            if not full_catalog then
                lbl1 = "(" .. p1_n .. ")"
            end
            if BW_NMState.page == 1 then
                BW_NMPage1Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_NMPage1Btn:SetText("^2PAGE 1: ^7" .. lbl1)
            else
                BW_NMPage1Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_NMPage1Btn:SetText("^7PAGE 1: " .. lbl1)
            end
        end
        if BW_NMPage2Btn ~= nil then
            BW_NMPage2Btn:SetRect(6, -68, 136, 22, 2, 2)
            BW_NMPage2Btn:SetTextOffset(8, 15)
            local lbl2 = "M-V (18)"
            if not full_catalog then
                lbl2 = "(" .. p2_n .. ")"
            end
            if BW_NMState.page == 2 then
                BW_NMPage2Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_NMPage2Btn:SetText("^2PAGE 2: ^7" .. lbl2)
            else
                BW_NMPage2Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_NMPage2Btn:SetText("^7PAGE 2: " .. lbl2)
            end
        end
        if BW_NMPage3Btn ~= nil then
            BW_NMPage3Btn:SetRect(146, -68, 140, 22, 2, 2)
            BW_NMPage3Btn:SetTextOffset(8, 15)
            if BW_NMState.page == 3 then
                BW_NMPage3Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_NMPage3Btn:SetText("^2PAGE 3: ^7CUSTOM (" .. custom_n .. ")")
            else
                BW_NMPage3Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_NMPage3Btn:SetText("^7PAGE 3: CUSTOM (" .. custom_n .. ")")
            end
        end
    elseif p2_n > 0 then
        if BW_NMMapHdrItem ~= nil then
            BW_NMMapHdrItem:SetRect(-286, -68, 210, 22, 2, 2)
            BW_NMMapHdrItem:SetText("^7SELECT MAP  (" .. avail_n .. " maps)")
        end
        if BW_NMPage1Btn ~= nil then
            BW_NMPage1Btn:SetRect(-68, -68, 174, 22, 2, 2)
            BW_NMPage1Btn:SetTextOffset(12, 15)
            local lbl1 = "A - L  (23)"
            if not full_catalog then
                lbl1 = "(" .. p1_n .. " maps)"
            end
            if BW_NMState.page == 1 then
                BW_NMPage1Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_NMPage1Btn:SetText("^2PAGE 1:  ^7" .. lbl1)
            else
                BW_NMPage1Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_NMPage1Btn:SetText("^7PAGE 1:  " .. lbl1)
            end
        end
        if BW_NMPage2Btn ~= nil then
            BW_NMPage2Btn:SetRect(112, -68, 174, 22, 2, 2)
            BW_NMPage2Btn:SetTextOffset(12, 15)
            local lbl2 = "M - V  (18)"
            if not full_catalog then
                lbl2 = "(" .. p2_n .. " maps)"
            end
            if BW_NMState.page == 2 then
                BW_NMPage2Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_NMPage2Btn:SetText("^2PAGE 2:  ^7" .. lbl2)
            else
                BW_NMPage2Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_NMPage2Btn:SetText("^7PAGE 2:  " .. lbl2)
            end
        end
        if BW_NMPage3Btn ~= nil then
            BW_NMPage3Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        end
    elseif custom_n > 0 then
        if BW_NMMapHdrItem ~= nil then
            BW_NMMapHdrItem:SetRect(-286, -68, 210, 22, 2, 2)
            BW_NMMapHdrItem:SetText("^7SELECT MAP  (" .. total_n .. " maps)")
        end
        if BW_NMPage1Btn ~= nil then
            BW_NMPage1Btn:SetRect(-68, -68, 174, 22, 2, 2)
            BW_NMPage1Btn:SetTextOffset(12, 15)
            if BW_NMState.page == 1 then
                BW_NMPage1Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_NMPage1Btn:SetText("^2BUILT-IN  ^7(" .. avail_n .. ")")
            else
                BW_NMPage1Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_NMPage1Btn:SetText("^7BUILT-IN  (" .. avail_n .. ")")
            end
        end
        if BW_NMPage2Btn ~= nil then
            BW_NMPage2Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        end
        if BW_NMPage3Btn ~= nil then
            BW_NMPage3Btn:SetRect(112, -68, 174, 22, 2, 2)
            BW_NMPage3Btn:SetTextOffset(12, 15)
            if BW_NMState.page == 3 then
                BW_NMPage3Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_NMPage3Btn:SetText("^2CUSTOM  ^7(" .. custom_n .. ")")
            else
                BW_NMPage3Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_NMPage3Btn:SetText("^7CUSTOM  (" .. custom_n .. ")")
            end
        end
    else
        if BW_NMMapHdrItem ~= nil then
            BW_NMMapHdrItem:SetRect(-286, -68, 572, 22, 2, 2)
            BW_NMMapHdrItem:SetText("^7SELECT MAP  (" .. avail_n .. " maps)")
        end
        if BW_NMPage1Btn ~= nil then
            BW_NMPage1Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        end
        if BW_NMPage2Btn ~= nil then
            BW_NMPage2Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        end
        if BW_NMPage3Btn ~= nil then
            BW_NMPage3Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        end
    end
end

local function bw_nm_map_entry_for_slot(slot)
    if BW_NMState.page == 3 then
        return BW_NMCustomMaps[slot]
    end
    local p1 = bw_nm_page1_count()
    if BW_NMState.page == 2 then
        return BW_NMAvailMaps[p1 + slot]
    end
    if slot > p1 then
        return nil
    end
    return BW_NMAvailMaps[slot]
end

local function bw_nm_style_map_slot(slot, hovered)
    local btn = BW_NMMapBtns[slot]
    local coord = BW_NMMapCoords[slot]
    if btn == nil or coord == nil then
        return
    end
    local entry = bw_nm_map_entry_for_slot(slot)
    if entry == nil then
        btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        return
    end
    btn:SetRect(coord.x, coord.y, coord.w, coord.h, 2, 2)
    local selected = (entry.id == BW_NMState.sel_map_id)
    local played = (entry.id == BW_NMState.cur_map_id)
    if selected then
        if hovered then
            btn:SetBackColor(0.22, 0.58, 0.26, 0.98)
        else
            btn:SetBackColor(0.16, 0.48, 0.20, 0.96)
        end
        if played then
            btn:SetText("^2> ^7" .. entry.name .. " ^7(Played)")
        else
            btn:SetText("^2> ^7" .. entry.name)
        end
    elseif played then
        if hovered then
            btn:SetBackColor(0.21, 0.27, 0.18, 0.96)
        else
            btn:SetBackColor(0.13, 0.17, 0.12, 0.94)
        end
        btn:SetText("^3" .. entry.name .. " ^7(Played)")
    else
        if hovered then
            btn:SetBackColor(0.18, 0.25, 0.20, 0.96)
        else
            btn:SetBackColor(0.09, 0.12, 0.11, 0.92)
        end
        btn:SetText("^7" .. entry.name)
    end
end

local function bw_nm_refresh_maps()
    bw_nm_style_page_tabs()
    for slot = 1, 27 do
        bw_nm_style_map_slot(slot, false)
    end
end

local function bw_nm_refresh()
    local open_flag = Game.GetDvarString("bw_nm_open")
    if open_flag == "0" then
        Game.CloseMenu(BW_NMMenuName)
        return
    end

    local is_new_open = false
    if open_flag ~= nil and open_flag ~= "" and open_flag ~= BW_NMState.ready_gen then
        BW_NMState.ready_gen = open_flag
        BW_NMState.sent_action = false
        BW_NMState.manual_page = false
        BW_NMState.pending_map_id = ""
        BW_NMState.pending_map_frames = 0
        BW_NMState.pending_mode_id = ""
        BW_NMState.pending_mode_frames = 0
        is_new_open = true
        bw_nm_reload_avail_maps()
        bw_nm_reload_custom_maps()
        bw_nm_send("bwnm_ready")
    end

    local cur = bw_nm_dvar("bw_nm_cur", "Match Complete")
    local cur_id = bw_nm_dvar("bw_nm_cur_id", "")
    local map_id = bw_nm_dvar("bw_nm_m_id", cur_id)
    local map_label = bw_nm_dvar("bw_nm_map", bw_nm_map_name_for(map_id, "This Map Again"))
    local mode_id = bw_nm_dvar("bw_nm_g_id", "war")
    local mode_label = bw_nm_dvar("bw_nm_mode", bw_nm_mode_name_for(mode_id, "Current Mode"))
    local secs = bw_nm_dvar("bw_nm_time", "60")
    local fill_v = bw_nm_dvar("bw_nm_fill", "12")
    local fmode_v = bw_nm_dvar("bw_nm_fmode", "0")
    local skill_v = bw_nm_dvar("bw_nm_skill", "Regular")

    BW_NMState.sel_fill = fill_v
    BW_NMState.sel_fmode = fmode_v
    BW_NMState.sel_skill = skill_v
    local fill_unit = "Bots"
    if fmode_v == "0" then
        fill_unit = "Players"
    end
    local fill_disp = "^3" .. fill_v .. " ^7" .. fill_unit
    if fill_disp ~= BW_NMState.last_fill_disp then
        BW_NMState.last_fill_disp = fill_disp
        if BW_NMFillValItem ~= nil then
            BW_NMFillValItem:SetText(fill_disp)
        end
    end
    if skill_v ~= BW_NMState.last_skill_disp then
        BW_NMState.last_skill_disp = skill_v
        if BW_NMSkillValItem ~= nil then
            BW_NMSkillValItem:SetText("^3" .. skill_v)
        end
    end

    if cur ~= BW_NMState.last_cur then
        BW_NMState.last_cur = cur
        if BW_NMTitleSubItem ~= nil then
            BW_NMTitleSubItem:SetText("^7Finished: ^7" .. cur)
        end
    end

    if secs ~= BW_NMState.last_time then
        BW_NMState.last_time = secs
        if BW_NMCountdownItem ~= nil then
            BW_NMCountdownItem:SetText("^3Lobby in " .. secs .. "s")
        end
    end

    local need_maps = is_new_open
    local need_modes = is_new_open

    if cur_id ~= BW_NMState.cur_map_id then
        BW_NMState.cur_map_id = cur_id
        need_maps = true
    end
    local accept_map = true
    if BW_NMState.pending_map_id ~= "" then
        if map_id == BW_NMState.pending_map_id then
            BW_NMState.pending_map_id = ""
            BW_NMState.pending_map_frames = 0
        elseif BW_NMState.pending_map_frames > 0 then
            BW_NMState.pending_map_frames = BW_NMState.pending_map_frames - 1
            accept_map = false
        else
            BW_NMState.pending_map_id = ""
        end
    end
    if accept_map and (map_id ~= BW_NMState.sel_map_id or map_label ~= BW_NMState.sel_map_name) then
        BW_NMState.sel_map_id = map_id
        BW_NMState.sel_map_name = map_label
        need_maps = true
    end
    local accept_mode = true
    if BW_NMState.pending_mode_id ~= "" then
        if mode_id == BW_NMState.pending_mode_id then
            BW_NMState.pending_mode_id = ""
            BW_NMState.pending_mode_frames = 0
        elseif BW_NMState.pending_mode_frames > 0 then
            BW_NMState.pending_mode_frames = BW_NMState.pending_mode_frames - 1
            accept_mode = false
        else
            BW_NMState.pending_mode_id = ""
        end
    end
    if accept_mode and (mode_id ~= BW_NMState.sel_mode_id or mode_label ~= BW_NMState.sel_mode_name) then
        BW_NMState.sel_mode_id = mode_id
        BW_NMState.sel_mode_name = mode_label
        need_modes = true
    end

    if is_new_open and not BW_NMState.manual_page then
        BW_NMState.page = bw_nm_find_map_page(BW_NMState.sel_map_id)
    end

    if need_maps then
        bw_nm_refresh_maps()
    end
    if need_modes then
        bw_nm_refresh_modes()
    end
    bw_nm_update_confirm()
end

local function bw_nm_sb_set_visible(show)
    if show == BW_NMState.sb_shown then
        return
    end
    BW_NMState.sb_shown = show
    if show then
        BW_NMSbBg:SetBackColor(0.05, 0.08, 0.06, 0.88)
        BW_NMSbBar:SetBackColor(0.22, 0.66, 0.27, 0.96)
    else
        BW_NMSbBg:SetBackColor(0.0, 0.0, 0.0, 0.0)
        BW_NMSbBar:SetBackColor(0.0, 0.0, 0.0, 0.0)
        BW_NMState.sb_last_text = ""
        BW_NMSbText:SetText("")
    end
end

local function bw_nm_sb_refresh()
    if Game.GetDvarString("bw_ded_armed") ~= "1" then
        bw_nm_sb_set_visible(false)
        return
    end
    local phase = Game.GetDvarString("bw_nm_phase")
    if phase == "sb" then
        local left = bw_nm_dvar("bw_nm_sb_left", "5")
        local txt = "^2Next Match in ^3" .. left .. "s  ^7|  ^7Press ^3TAB ^7to skip"
        bw_nm_sb_set_visible(true)
        if txt ~= BW_NMState.sb_last_text then
            BW_NMState.sb_last_text = txt
            BW_NMSbText:SetText(txt)
        end
    elseif phase == "peek" then
        local txt = "^7Viewing Scoreboard  ^7|  ^7Press ^3TAB ^7or ^3N ^7for Next Match"
        bw_nm_sb_set_visible(true)
        if txt ~= BW_NMState.sb_last_text then
            BW_NMState.sb_last_text = txt
            BW_NMSbText:SetText(txt)
        end
    else
        bw_nm_sb_set_visible(false)
    end
end

local function bw_nm_build_sb_overlay()
    local sb = UI.MenuOverlay.new("scoreboard")
    -- Anchor globally so Lua GC never collects the scoreboard overlay handle.
    -- Fixed rects are set BEFORE AddItem because MenuOverlay copies rects on AddItem;
    -- visibility toggles via alpha 0 + empty text.
    BW_NMSbOverlay = sb

    BW_NMSbBg = UI.Item.new()
    BW_NMSbBg:SetRect(-210, 206, 420, 24, 2, 2)
    BW_NMSbBg:SetType(UI.ItemType.Rectangle)
    BW_NMSbBg:SetBackColor(0.0, 0.0, 0.0, 0.0)
    bw_nm_sb_add_item(sb, BW_NMSbBg)

    BW_NMSbBar = UI.Item.new()
    BW_NMSbBar:SetRect(-210, 206, 4, 24, 2, 2)
    BW_NMSbBar:SetType(UI.ItemType.Rectangle)
    BW_NMSbBar:SetBackColor(0.0, 0.0, 0.0, 0.0)
    bw_nm_sb_add_item(sb, BW_NMSbBar)

    BW_NMSbText = UI.Item.new()
    BW_NMSbText:SetRect(-198, 206, 404, 24, 2, 2)
    BW_NMSbText:SetType(UI.ItemType.Text)
    BW_NMSbText:SetFont(UI.Fonts.NormalFont)
    BW_NMSbText:SetTextScale(0.30)
    BW_NMSbText:SetTextOffset(0, 17)
    BW_NMSbText:SetTextInvertX(false)
    BW_NMSbText:SetText("")
    BW_NMSbText:OnFrame(function(m, item)
        BW_NMState.sb_frame_counter = BW_NMState.sb_frame_counter + 1
        if (BW_NMState.sb_frame_counter % 6) ~= 1 then
            return
        end
        bw_nm_sb_refresh()
    end)
    bw_nm_sb_add_item(sb, BW_NMSbText)
end

local function bw_nm_build()
    local menu = UI.Menu.new(BW_NMMenuName)
    -- Anchor globally so Lua GC never collects the menu handle.
    -- Deliberately NO menu:SetPopup(true): Plutonium closes popup menus on any click
    -- outside the menu's own SetRect.
    BW_NMMenu = menu

    menu:OnOpen(function(m)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            Game.CloseMenu(BW_NMMenuName)
            return
        end
        BW_NMState.frame_counter = 0
        BW_NMState.last_cur = nil
        BW_NMState.last_time = nil
        BW_NMState.last_confirm = nil
        BW_NMState.last_fill_disp = nil
        BW_NMState.last_skill_disp = nil
        bw_nm_reload_avail_maps()
        bw_nm_reload_custom_maps()
        bw_nm_refresh()
    end)

    menu:OnEsc(function(m)
        if not BW_NMState.sent_action then
            bw_nm_send("bwnm_hide")
        end
        Game.CloseMenu(BW_NMMenuName)
    end)

    -- Subtle full-screen dark vignette behind the card
    bw_nm_make_rect(menu, -640, -360, 1280, 720, 0.01, 0.02, 0.02, 0.58)

    -- Main centered tactical card (600 x 436, ha=2, va=2)
    bw_nm_make_rect(menu, -300, -218, 600, 436, 0.05, 0.07, 0.06, 0.96)
    bw_nm_make_rect(menu, -300, -218, 600, 3, 0.24, 0.66, 0.28, 0.98)
    bw_nm_make_rect(menu, -300, -215, 600, 42, 0.09, 0.12, 0.10, 0.98)
    bw_nm_make_rect(menu, -300, -173, 600, 1, 0.22, 0.52, 0.25, 0.85)

    -- Header title, finished subtitle, and live countdown
    bw_nm_make_text(
        menu, -286, -213, 396, 22,
        UI.Fonts.HudBigFont, 0.34, 0, 18, false,
        "MATCH COMPLETE  -  NEXT MATCH"
    )

    BW_NMTitleSubItem = bw_nm_make_text(
        menu, -286, -191, 396, 16,
        UI.Fonts.NormalFont, 0.25, 0, 12, false,
        "^7Finished: ^7Match Complete"
    )

    BW_NMCountdownItem = bw_nm_make_text(
        menu, 114, -211, 172, 28,
        UI.Fonts.NormalFont, 0.34, 170, 20, true,
        "^3Lobby in 60s"
    )
    -- Single throttled 1-in-6 frame poller (drives generation-keyed bwnm_ready + dirty-checked UI sync).
    BW_NMCountdownItem:OnFrame(function(m, item)
        BW_NMState.frame_counter = BW_NMState.frame_counter + 1
        if (BW_NMState.frame_counter % 6) ~= 1 then
            return
        end
        bw_nm_refresh()
    end)

    -- Unmistakable bright green confirmation banner
    bw_nm_make_rect(menu, -286, -167, 4, 28, 0.24, 0.76, 0.30, 0.98)
    bw_nm_make_rect(menu, -282, -167, 568, 28, 0.09, 0.21, 0.11, 0.96)
    BW_NMConfirmItem = bw_nm_make_text(
        menu, -274, -167, 554, 28,
        UI.Fonts.NormalFont, 0.34, 0, 20, false,
        "^2NEXT MATCH SET:  ^7This Map Again  ^7-  ^3Current Mode"
    )

    -- Mode selector section (2 rows x 6 clickable pills = all 12 modes visible at once)
    bw_nm_make_text(
        menu, -286, -133, 572, 14,
        UI.Fonts.NormalFont, 0.23, 0, 11, false,
        "^7GAME MODE  (click to select)"
    )

    for i = 1, #BW_NMModes do
        local idx = i
        local entry = BW_NMModes[idx]
        local row = (idx - 1) // 6
        local col = (idx - 1) % 6
        local bx = -286 + col * 96
        local by = -117 + row * 23

        local btn = UI.Item.new()
        btn:SetRect(bx, by, 92, 20, 2, 2)
        btn:SetType(UI.ItemType.Button)
        btn:SetFont(UI.Fonts.NormalFont)
        btn:SetTextScale(0.26)
        btn:SetTextOffset(6, 15)
        btn:SetTextInvertX(false)
        btn:SetText("^7" .. entry.short)
        btn:SetBackColor(0.10, 0.14, 0.12, 0.92)
        btn:OnFocus(function(m, b)
            bw_nm_style_mode_btn(idx, true)
            Game.PlaySound("mouse_over")
        end)
        btn:OnLeaveFocus(function(m, b)
            bw_nm_style_mode_btn(idx, false)
        end)
        btn:OnClick(function(m, b)
            Game.PlaySound("mouse_click")
            BW_NMState.sel_mode_id = entry.id
            BW_NMState.sel_mode_name = entry.name
            BW_NMState.pending_mode_id = entry.id
            BW_NMState.pending_mode_frames = 24
            bw_nm_refresh_modes()
            bw_nm_update_confirm()
            bw_nm_send("bwnm_mode_" .. entry.id)
        end)
        BW_NMModeBtns[idx] = bw_nm_add_item(menu, btn)
    end

    -- Map selector header + Page 1 / Page 2 / dynamic Page 3 (Custom) tabs
    BW_NMMapHdrItem = bw_nm_make_text(
        menu, -286, -68, 210, 22,
        UI.Fonts.NormalFont, 0.24, 0, 15, false,
        "^7SELECT MAP  (41 maps)"
    )

    BW_NMPage1Btn = bw_nm_make_button(
        menu, -68, -68, 174, 22, 12, 15, 0.26,
        "^2PAGE 1:  ^7A - L  (23)",
        0.16, 0.46, 0.20, 0.96,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            BW_NMState.page = 1
            BW_NMState.manual_page = true
            bw_nm_refresh_maps()
        end
    )
    BW_NMPage1Btn:OnLeaveFocus(function(m, b)
        bw_nm_style_page_tabs()
    end)

    BW_NMPage2Btn = bw_nm_make_button(
        menu, 112, -68, 174, 22, 12, 15, 0.26,
        "^7PAGE 2:  M - V  (18)",
        0.10, 0.14, 0.12, 0.90,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            if #BW_NMAvailMaps > bw_nm_page1_count() then
                BW_NMState.page = 2
                BW_NMState.manual_page = true
                bw_nm_refresh_maps()
            end
        end
    )
    BW_NMPage2Btn:OnLeaveFocus(function(m, b)
        bw_nm_style_page_tabs()
    end)

    BW_NMPage3Btn = bw_nm_make_button(
        menu, -9999, -9999, 1, 1, 8, 15, 0.26,
        "^7PAGE 3: CUSTOM (0)",
        0.10, 0.14, 0.12, 0.90,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            if #BW_NMCustomMaps > 0 then
                BW_NMState.page = 3
                BW_NMState.manual_page = true
                bw_nm_refresh_maps()
            end
        end
    )
    BW_NMPage3Btn:OnLeaveFocus(function(m, b)
        bw_nm_style_page_tabs()
    end)

    -- 3-column x 9-row clickable map grid (27 slots/page; Page 2 hides slots 26-27 offscreen)
    for slot = 1, 27 do
        local s = slot
        local col = (s - 1) // 9
        local row = (s - 1) % 9
        local mx = -286 + col * 192
        local my = -42 + row * 19
        BW_NMMapCoords[s] = { x = mx, y = my, w = 188, h = 17 }

        local btn = UI.Item.new()
        btn:SetRect(mx, my, 188, 17, 2, 2)
        btn:SetType(UI.ItemType.Button)
        btn:SetFont(UI.Fonts.NormalFont)
        btn:SetTextScale(0.26)
        btn:SetTextOffset(8, 13)
        btn:SetTextInvertX(false)
        btn:SetText("")
        btn:SetBackColor(0.09, 0.12, 0.11, 0.92)
        btn:OnFocus(function(m, b)
            bw_nm_style_map_slot(s, true)
            Game.PlaySound("mouse_over")
        end)
        btn:OnLeaveFocus(function(m, b)
            bw_nm_style_map_slot(s, false)
        end)
        btn:OnClick(function(m, b)
            local entry = bw_nm_map_entry_for_slot(s)
            if entry == nil then
                return
            end
            Game.PlaySound("mouse_click")
            BW_NMState.sel_map_id = entry.id
            BW_NMState.sel_map_name = entry.name
            BW_NMState.pending_map_id = entry.id
            BW_NMState.pending_map_frames = 24
            bw_nm_refresh_maps()
            bw_nm_update_confirm()
            bw_nm_send("bwnm_map_" .. entry.id)
        end)
        BW_NMMapBtns[s] = bw_nm_add_item(menu, btn)
    end

    -- Next Match Setup Bar (24 px high, y=132..156: Bot Target, Difficulty, Bot Settings)
    bw_nm_make_rect(menu, -286, 132, 572, 24, 0.08, 0.11, 0.09, 0.94)

    bw_nm_make_text(
        menu, -280, 132, 58, 24,
        UI.Fonts.NormalFont, 0.24, 0, 16, false,
        "^7TARGET:"
    )

    bw_nm_make_button(
        menu, -220, 134, 24, 20, 8, 15, 0.28,
        "^7<",
        0.12, 0.18, 0.14, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_nm_send("bwnm_fill_dn")
        end
    )

    bw_nm_make_rect(menu, -194, 134, 86, 20, 0.09, 0.13, 0.11, 0.94)
    BW_NMFillValItem = bw_nm_make_text(
        menu, -194, 134, 86, 20,
        UI.Fonts.NormalFont, 0.25, 6, 15, false,
        "^312 ^7Players"
    )

    bw_nm_make_button(
        menu, -106, 134, 24, 20, 8, 15, 0.28,
        "^7>",
        0.12, 0.18, 0.14, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_nm_send("bwnm_fill_up")
        end
    )

    bw_nm_make_text(
        menu, -74, 132, 50, 24,
        UI.Fonts.NormalFont, 0.24, 0, 16, false,
        "^7SKILL:"
    )

    bw_nm_make_button(
        menu, -22, 134, 24, 20, 8, 15, 0.28,
        "^7<",
        0.12, 0.18, 0.14, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_nm_send("bwnm_skill_prev")
        end
    )

    bw_nm_make_rect(menu, 4, 134, 114, 20, 0.09, 0.13, 0.11, 0.94)
    BW_NMSkillValItem = bw_nm_make_text(
        menu, 4, 134, 114, 20,
        UI.Fonts.NormalFont, 0.25, 8, 15, false,
        "^3Regular"
    )

    bw_nm_make_button(
        menu, 120, 134, 24, 20, 8, 15, 0.28,
        "^7>",
        0.12, 0.18, 0.14, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_nm_send("bwnm_skill_next")
        end
    )

    bw_nm_make_button(
        menu, 152, 134, 130, 20, 14, 15, 0.26,
        "^2BOT SETTINGS",
        0.14, 0.34, 0.18, 0.96,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_nm_send("bwnm_settings")
            Game.CloseMenu(BW_NMMenuName)
        end
    )

    -- Bottom divider
    bw_nm_make_rect(menu, -286, 160, 572, 1, 0.24, 0.32, 0.26, 0.70)

    -- Bottom 4 one-click CTAs (total width 178 + 6 + 126 + 6 + 134 + 6 + 116 = 572 px)
    bw_nm_make_button(
        menu, -286, 166, 178, 28, 14, 20, 0.32,
        "^2PLAY SELECTED",
        0.16, 0.48, 0.21, 0.96,
        0.22, 0.60, 0.27, 0.98,
        function(m, b)
            BW_NMState.sent_action = true
            bw_nm_send("bwnm_next")
            Game.CloseMenu(BW_NMMenuName)
        end
    )

    bw_nm_make_button(
        menu, -102, 166, 126, 28, 14, 20, 0.31,
        "^7PLAY AGAIN",
        0.12, 0.30, 0.24, 0.94,
        0.18, 0.44, 0.34, 0.98,
        function(m, b)
            BW_NMState.sent_action = true
            bw_nm_send("bwnm_again")
            Game.CloseMenu(BW_NMMenuName)
        end
    )

    bw_nm_make_button(
        menu, 30, 166, 134, 28, 10, 20, 0.29,
        "^7VIEW SCOREBOARD",
        0.15, 0.19, 0.18, 0.94,
        0.23, 0.29, 0.27, 0.98,
        function(m, b)
            bw_nm_send("bwnm_hide")
            Game.CloseMenu(BW_NMMenuName)
        end
    )

    bw_nm_make_button(
        menu, 170, 166, 116, 28, 10, 20, 0.29,
        "^3BACK TO LOBBY",
        0.32, 0.21, 0.09, 0.94,
        0.44, 0.30, 0.13, 0.98,
        function(m, b)
            BW_NMState.sent_action = true
            bw_nm_send("bwnm_lobby")
            Game.CloseMenu(BW_NMMenuName)
        end
    )

    -- Footer hint
    bw_nm_make_text(
        menu, -286, 198, 572, 16,
        UI.Fonts.NormalFont, 0.23, 2, 12, false,
        "^7Click any map & mode above, then PLAY SELECTED  |  ESC hides to view scoreboard (TAB or N reopens)"
    )

    bw_nm_reload_avail_maps()
    bw_nm_reload_custom_maps()
    bw_nm_refresh_maps()
    bw_nm_refresh_modes()
end

-- In-game Bot Warfare menu ESC close: IW5 CL_KeyEvent (0x48d120) intercepts ESC
-- before keybinds and opens g_scriptMainMenu (class_marines / class_opfor / class /
-- team_marinesopfor) client-side. While bw_menu_open == "1", intercept that open
-- on frame 1, close the pause menu, and send "bwmenu_esc" to _menu.gsc.
local function bw_esc_on_pause_frame(menu_name)
    if Game.GetDvarString("bw_ded_armed") ~= "1" then
        return
    end
    if BW_EscCooldown > 0 then
        BW_EscCooldown = BW_EscCooldown - 1
        return
    end
    if Game.GetDvarString("bw_menu_open") == "1" then
        BW_EscCooldown = 10
        Game.SetDvar("bw_menu_open", "0")
        bw_nm_send("bwmenu_esc")
        Game.CloseMenu(menu_name)
    end
end

local function bw_esc_attach_item(ov, menu_name)
    local item = UI.Item.new()
    item:SetRect(0, 0, 1, 1, 1, 1)
    item:SetType(UI.ItemType.Text)
    item:SetFont(UI.Fonts.NormalFont)
    item:SetTextScale(0.20)
    item:SetText("")
    item:OnFrame(function(m, it)
        bw_esc_on_pause_frame(menu_name)
    end)
    ov:AddItem(item)
    BW_EscOvRefs[#BW_EscOvRefs + 1] = item
end

local function bw_nm_build_esc_overlays()
    local ov1 = UI.MenuOverlay.new("class_marines")
    bw_esc_attach_item(ov1, "class_marines")
    BW_EscOvMarines = ov1

    local ov2 = UI.MenuOverlay.new("class_opfor")
    bw_esc_attach_item(ov2, "class_opfor")
    BW_EscOvOpfor = ov2

    local ov3 = UI.MenuOverlay.new("class")
    bw_esc_attach_item(ov3, "class")
    BW_EscOvClass = ov3

    local ov4 = UI.MenuOverlay.new("team_marinesopfor")
    bw_esc_attach_item(ov4, "team_marinesopfor")
    BW_EscOvTeam = ov4
end

function Init()
    bw_nm_build_sb_overlay()
    bw_nm_build()
    bw_nm_build_esc_overlays()
end
