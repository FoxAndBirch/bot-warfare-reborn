-- Bot Warfare Reborn: standalone mouse-clickable In-Game Bot Menu.
-- Renders in the client UI layer ABOVE gameplay and killcams (unlike GSC HUD _menu.gsc),
-- captures mouse + ESC cleanly, consumes 0 HUD slots & 0 localized-string configstrings.
-- Pure core Lua 5.3 + Game.* + UI.* (ZERO Lua stdlib, ZERO Game.GetDvarInt,
-- ZERO :IsVisible(), ZERO :SetPopup(true), 100% strict integer SetRect args).
-- Opened by bwded.dll ('openmenu bots_ingame') whenever the server increments bw_ig_open;
-- clicks reply via BW_IGMenu:ScriptResponse("bwig_*") -> _menu.gsc::menu_ig_watch().

BW_IGMenuName = "bots_ingame"
BW_IGMenu = nil
BW_IGRefs = {}

BW_IGHdrItem = nil
BW_IGMsgItem = nil
BW_IGTargetItem = nil
BW_IGMapDataBtn = nil
BW_IGTabBtns = {}
BW_IGRowBgs = {}
BW_IGRowLbls = {}
BW_IGRowDecBtns = {}
BW_IGRowMainBtns = {}
BW_IGRowIncBtns = {}

BW_IGTabs = {
    { id = 0, name = "Bots" },
    { id = 1, name = "Teams" },
    { id = 2, name = "Loadouts" },
    { id = 3, name = "Streaks" },
    { id = 4, name = "Personas" },
    { id = 5, name = "Living" },
    { id = 6, name = "Senses" },
    { id = 7, name = "Next Map" },
}

-- Rows per tab (1-indexed table matching tab_id + 1). Each row maps to its exact
-- _menu.gsc::addOptions() row index (gsc_row 0..15) and reads bw_ig_v<gsc_row>.
BW_IGTabRows = {
    -- Tab 0: Bots (man_bots)
    {
        { gsc_row = 1, kind = "step", label = "Fill Behavior" },
        { gsc_row = 2, kind = "step", label = "Bots to Keep In-Game" },
        { gsc_row = 4, kind = "toggle", label = "Auto-Kick Extra Bots" },
        { gsc_row = 5, kind = "toggle", label = "Count Spectators for Fill" },
        { gsc_row = 6, kind = "step", label = "Wait for You Before Start" },
        { gsc_row = 7, kind = "step", label = "Match Start Countdown" },
        { gsc_row = 8, kind = "step", label = "Selected Personality" },
        { gsc_row = 9, kind = "action", label = "Spawn Selected Personality Bot", btn = "^2ADD BOT" },
    },
    -- Tab 1: Teams (man_team)
    {
        { gsc_row = 0, kind = "step", label = "Bot Team Assignment" },
        { gsc_row = 1, kind = "step", label = "Bots Assigned to Axis (Custom)" },
        { gsc_row = 3, kind = "toggle", label = "Force Bots Onto Team" },
        { gsc_row = 4, kind = "toggle", label = "Team Count Mode" },
        { gsc_row = 5, kind = "toggle", label = "Extra Bot Favors Fewer Humans" },
        { gsc_row = 6, kind = "step", label = "Bot Difficulty" },
        { gsc_row = 7, kind = "step", label = "Own-Team Difficulty" },
        { gsc_row = 15, kind = "step", label = "Unc Cameo in Mixed %" },
        { gsc_row = 8, kind = "step", label = "Bot Ranks" },
        { gsc_row = 14, kind = "step", label = "Bot Prestige" },
        { gsc_row = 9, kind = "step", label = "Per-Team Mix Tier" },
        { gsc_row = 10, kind = "step", label = "Axis Count for Selected Tier" },
        { gsc_row = 12, kind = "step", label = "Allies Count for Selected Tier" },
    },
    -- Tab 2: Loadouts (man_loadout)
    {
        { gsc_row = 0, kind = "toggle", label = "Riot Shields" },
        { gsc_row = 1, kind = "toggle", label = "Offensive Launchers" },
        { gsc_row = 2, kind = "toggle", label = "Underbarrel Grenade Launchers" },
        { gsc_row = 3, kind = "toggle", label = "Stealth Perks" },
        { gsc_row = 4, kind = "step", label = "Deathstreaks" },
        { gsc_row = 5, kind = "toggle", label = "Support & Specialist Packages" },
        { gsc_row = 10, kind = "toggle", label = "Mines & C4" },
        { gsc_row = 6, kind = "toggle", label = "Bots Change Class to Counter You" },
        { gsc_row = 7, kind = "step", label = "Deaths Before Counter-Shift" },
        { gsc_row = 8, kind = "toggle", label = "Bots Throw Grenades" },
        { gsc_row = 9, kind = "step", label = "Grenade Frequency" },
        { gsc_row = 11, kind = "toggle", label = "Bots Melee / Knife" },
    },
    -- Tab 3: Killstreaks (man_streaks)
    {
        { gsc_row = 0, kind = "toggle", label = "Bots Use Killstreaks" },
        { gsc_row = 1, kind = "toggle", label = "Bots Take Care Packages" },
        { gsc_row = 2, kind = "toggle", label = "Bots Shoot Streaks & Equipment" },
        { gsc_row = 3, kind = "toggle", label = "Bots Fly Predator / AC-130 / Reaper" },
        { gsc_row = 4, kind = "toggle", label = "Sky Shadow Cover & AA Awareness" },
        { gsc_row = 5, kind = "step", label = "Anti-Air Response" },
        { gsc_row = 6, kind = "step", label = "Permanent Anti-Air Carriers %" },
    },
    -- Tab 4: Personalities (man_persona)
    {
        { gsc_row = 0, kind = "step", label = "Personalities Mode" },
        { gsc_row = 1, kind = "toggle", label = "Names Pick Personalities" },
        { gsc_row = 2, kind = "step", label = "Lobby Chemistry" },
        { gsc_row = 3, kind = "step", label = "Matches with a Streamer %" },
        { gsc_row = 4, kind = "step", label = "Matches with a Femboy %" },
        { gsc_row = 14, kind = "step", label = "Matches with an Actual Bot %" },
        { gsc_row = 5, kind = "toggle", label = "Personality Trash Talk" },
        { gsc_row = 6, kind = "step", label = "How Much Bots Talk (x)" },
        { gsc_row = 7, kind = "step", label = "Quiet Time Between Messages (s)" },
        { gsc_row = 8, kind = "toggle", label = "Bots Reply to Your Chat" },
        { gsc_row = 9, kind = "step", label = "Reply Chance %" },
        { gsc_row = 10, kind = "toggle", label = "Bots Answer Each Other" },
        { gsc_row = 11, kind = "step", label = "Crossfire Answer Chance %" },
        { gsc_row = 12, kind = "action", label = "Show Who Is Who", btn = "^2PRINT ROSTER" },
        { gsc_row = 13, kind = "action", label = "Reroll Everyone's Personality", btn = "^3REROLL ALL" },
    },
    -- Tab 5: Living Bots (man_living)
    {
        { gsc_row = 0, kind = "toggle", label = "Living Bots (Grudges, Moods, Banter)" },
        { gsc_row = 1, kind = "toggle", label = "All Antics" },
        { gsc_row = 2, kind = "toggle", label = "Teabagging" },
        { gsc_row = 3, kind = "toggle", label = "Grudges & Nemeses" },
        { gsc_row = 4, kind = "step", label = "Max Bots Hunting One Player" },
        { gsc_row = 5, kind = "toggle", label = "Copycat Weapon Envy" },
        { gsc_row = 6, kind = "step", label = "Deaths Before Copying Your Gun" },
        { gsc_row = 7, kind = "toggle", label = "All Squad & Rival Behaviour" },
        { gsc_row = 8, kind = "toggle", label = "Buddy Pairs" },
        { gsc_row = 9, kind = "toggle", label = "Bots Pair With You (Wingman)" },
        { gsc_row = 10, kind = "toggle", label = "Gang Up on a Killstreak" },
        { gsc_row = 11, kind = "step", label = "Killstreak That Starts Hunt" },
        { gsc_row = 12, kind = "step", label = "Bots That Join the Hunt" },
        { gsc_row = 13, kind = "step", label = "Route & Flank Spread %" },
    },
    -- Tab 6: Senses (man_senses)
    {
        { gsc_row = 0, kind = "toggle", label = "Hearing & Suppression" },
        { gsc_row = 1, kind = "toggle", label = "Directional 3D Hearing" },
        { gsc_row = 2, kind = "toggle", label = "Quiet Corner Approaches" },
        { gsc_row = 3, kind = "step", label = "Footstep Hearing Threshold" },
        { gsc_row = 4, kind = "step", label = "Dead Silence Footstep Volume %" },
        { gsc_row = 5, kind = "step", label = "Nearby Gunfire Masking %" },
        { gsc_row = 6, kind = "step", label = "Gunfire Masks Footsteps (ms)" },
        { gsc_row = 7, kind = "step", label = "Gunshot Hearing Radius" },
        { gsc_row = 8, kind = "step", label = "Silenced Gunshot Radius" },
        { gsc_row = 9, kind = "step", label = "Near-Miss Snap Radius" },
        { gsc_row = 10, kind = "step", label = "Smoke Point-Blank Sight" },
    },
    -- Tab 7: Next Match (nextmatch)
    {
        { gsc_row = 0, kind = "step", label = "Next Map", dec_cmd = "bwig_nm_mprev", inc_cmd = "bwig_nm_mnext" },
        { gsc_row = 1, kind = "step", label = "Next Game Mode", dec_cmd = "bwig_nm_gprev", inc_cmd = "bwig_nm_gnext" },
        { gsc_row = 2, kind = "nm_now", label = "Switch to Picked Map Now", cmd = "bwig_nm_now" },
        { gsc_row = 3, kind = "nm_after", label = "Queue Picked Map After Match", cmd = "bwig_nm_after" },
        { gsc_row = 4, kind = "nm_lobby", label = "Return to Private Lobby", cmd = "bwig_nm_lobby" },
    },
}

BW_IGState = {
    frame_counter = 0,
    ready_gen = "",
    tab = 0,
    pending_tab = -1,
    pending_tab_frames = 0,
    nm_shown = false,
    last_hdr = nil,
    last_msg = nil,
    last_target = nil,
    last_map_missing = nil,
    last_vals = {},
    sent_close = false,
}

local function bw_ig_add_item(menu, item)
    menu:AddItem(item)
    BW_IGRefs[#BW_IGRefs + 1] = item
    return item
end

local function bw_ig_send(resp)
    if BW_IGMenu ~= nil then
        BW_IGMenu:ScriptResponse(resp)
    end
end

local function bw_ig_dvar(name, fallback)
    local v = Game.GetDvarString(name)
    if v == nil or v == "" then
        return fallback
    end
    return v
end

local function bw_ig_parse_tab(s)
    if s == "0" then return 0 end
    if s == "1" then return 1 end
    if s == "2" then return 2 end
    if s == "3" then return 3 end
    if s == "4" then return 4 end
    if s == "5" then return 5 end
    if s == "6" then return 6 end
    if s == "7" then return 7 end
    return 0
end

local function bw_ig_make_rect(menu, x, y, w, h, r, g, b, a)
    local item = UI.Item.new()
    item:SetRect(x, y, w, h, 2, 2)
    item:SetType(UI.ItemType.Rectangle)
    item:SetBackColor(r, g, b, a)
    return bw_ig_add_item(menu, item)
end

local function bw_ig_make_text(menu, x, y, w, h, font, scale, ox, oy, invert_x, text)
    local item = UI.Item.new()
    item:SetRect(x, y, w, h, 2, 2)
    item:SetType(UI.ItemType.Text)
    item:SetFont(font)
    item:SetTextScale(scale)
    item:SetTextOffset(ox, oy)
    item:SetTextInvertX(invert_x)
    item:SetText(text)
    return bw_ig_add_item(menu, item)
end

local function bw_ig_make_button(menu, x, y, w, h, ox, oy, scale, text, br, bg, bb, ba, hr, hg, hb, ha, onclick)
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
    return bw_ig_add_item(menu, btn)
end

local function bw_ig_style_tabs()
    local show_nm = BW_IGState.nm_shown
    local count = 7
    local bw = 81
    local stride = 85
    if show_nm then
        count = 8
        bw = 71
        stride = 74
    end
    for i = 1, 8 do
        local btn = BW_IGTabBtns[i]
        local entry = BW_IGTabs[i]
        if btn ~= nil and entry ~= nil then
            if i > count then
                btn:SetRect(-9999, -9999, 1, 1, 2, 2)
            else
                local tx = -296 + (i - 1) * stride
                btn:SetRect(tx, -141, bw, 22, 2, 2)
                if entry.id == BW_IGState.tab then
                    btn:SetBackColor(0.16, 0.48, 0.21, 0.96)
                    btn:SetText("^2" .. entry.name)
                else
                    btn:SetBackColor(0.10, 0.14, 0.12, 0.92)
                    btn:SetText("^7" .. entry.name)
                end
            end
        end
    end
end

local function bw_ig_row_entry(slot)
    local rows = BW_IGTabRows[BW_IGState.tab + 1]
    if rows == nil then
        return nil
    end
    return rows[slot]
end

local function bw_ig_style_slot(slot, hovered_part)
    local bg = BW_IGRowBgs[slot]
    local lbl = BW_IGRowLbls[slot]
    local dec_b = BW_IGRowDecBtns[slot]
    local main_b = BW_IGRowMainBtns[slot]
    local inc_b = BW_IGRowIncBtns[slot]
    local row = bw_ig_row_entry(slot)
    local ry = -112 + (slot - 1) * 20

    if row == nil then
        bg:SetRect(-9999, -9999, 1, 1, 2, 2)
        lbl:SetRect(-9999, -9999, 1, 1, 2, 2)
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        return
    end

    local val = bw_ig_dvar("bw_ig_v" .. row.gsc_row, "")

    -- Hide Return to Private Lobby when not in a bwded session
    if row.kind == "nm_lobby" and val == "0" then
        bg:SetRect(-9999, -9999, 1, 1, 2, 2)
        lbl:SetRect(-9999, -9999, 1, 1, 2, 2)
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        return
    end

    bg:SetRect(-296, ry, 592, 19, 2, 2)
    if (slot % 2) == 1 then
        bg:SetBackColor(0.08, 0.10, 0.09, 0.72)
    else
        bg:SetBackColor(0.06, 0.08, 0.07, 0.52)
    end

    lbl:SetRect(-288, ry, 344, 19, 2, 2)
    lbl:SetText("^7" .. row.label)

    if row.kind == "step" then
        dec_b:SetRect(62, ry + 1, 28, 17, 2, 2)
        if hovered_part == "dec" then
            dec_b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        else
            dec_b:SetBackColor(0.12, 0.18, 0.14, 0.94)
        end
        dec_b:SetText("^7<")

        main_b:SetRect(94, ry + 1, 166, 17, 2, 2)
        main_b:SetTextOffset(10, 13)
        if hovered_part == "main" then
            main_b:SetBackColor(0.18, 0.28, 0.21, 0.96)
        else
            main_b:SetBackColor(0.10, 0.14, 0.12, 0.94)
        end
        if val == "" then
            main_b:SetText("^7...")
        else
            main_b:SetText("^3" .. val)
        end

        inc_b:SetRect(264, ry + 1, 28, 17, 2, 2)
        if hovered_part == "inc" then
            inc_b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        else
            inc_b:SetBackColor(0.12, 0.18, 0.14, 0.94)
        end
        inc_b:SetText("^7>")
    elseif row.kind == "toggle" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(132, ry + 1, 160, 17, 2, 2)
        main_b:SetTextOffset(14, 13)
        local is_on = (val == "true" or val == "1" or val == "only bots")
        local disp = "OFF"
        if val == "true" or val == "1" then
            disp = "ON"
        elseif val == "false" or val == "0" or val == "" then
            disp = "OFF"
        else
            disp = val
        end
        if is_on then
            if hovered_part == "main" then
                main_b:SetBackColor(0.22, 0.58, 0.26, 0.98)
            else
                main_b:SetBackColor(0.15, 0.44, 0.19, 0.96)
            end
            main_b:SetText("^2" .. disp)
        else
            if hovered_part == "main" then
                main_b:SetBackColor(0.24, 0.24, 0.24, 0.96)
            else
                main_b:SetBackColor(0.13, 0.14, 0.14, 0.94)
            end
            main_b:SetText("^7" .. disp)
        end
    elseif row.kind == "nm_now" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(132, ry + 1, 160, 17, 2, 2)
        main_b:SetTextOffset(14, 13)
        if val == "confirm" then
            if hovered_part == "main" then
                main_b:SetBackColor(0.62, 0.18, 0.16, 0.98)
            else
                main_b:SetBackColor(0.48, 0.14, 0.12, 0.96)
            end
            main_b:SetText("^1CONFIRM END?")
        else
            if hovered_part == "main" then
                main_b:SetBackColor(0.22, 0.58, 0.26, 0.98)
            else
                main_b:SetBackColor(0.15, 0.44, 0.19, 0.96)
            end
            main_b:SetText("^2PLAY NOW")
        end
    elseif row.kind == "nm_after" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(132, ry + 1, 160, 17, 2, 2)
        main_b:SetTextOffset(14, 13)
        if val == "queued" then
            if hovered_part == "main" then
                main_b:SetBackColor(0.46, 0.30, 0.12, 0.98)
            else
                main_b:SetBackColor(0.34, 0.22, 0.09, 0.96)
            end
            main_b:SetText("^3CANCEL QUEUE")
        else
            if hovered_part == "main" then
                main_b:SetBackColor(0.18, 0.44, 0.34, 0.98)
            else
                main_b:SetBackColor(0.12, 0.30, 0.24, 0.96)
            end
            main_b:SetText("^2QUEUE AFTER")
        end
    elseif row.kind == "nm_lobby" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(132, ry + 1, 160, 17, 2, 2)
        main_b:SetTextOffset(14, 13)
        if hovered_part == "main" then
            main_b:SetBackColor(0.44, 0.30, 0.13, 0.98)
        else
            main_b:SetBackColor(0.32, 0.21, 0.09, 0.96)
        end
        main_b:SetText("^3BACK TO LOBBY")
    else
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(132, ry + 1, 160, 17, 2, 2)
        main_b:SetTextOffset(14, 13)
        if hovered_part == "main" then
            main_b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        else
            main_b:SetBackColor(0.14, 0.36, 0.18, 0.96)
        end
        if row.btn ~= nil then
            main_b:SetText(row.btn)
        else
            main_b:SetText("^2RUN")
        end
    end
end

local function bw_ig_refresh_rows()
    for slot = 1, 15 do
        bw_ig_style_slot(slot, nil)
    end
end

local function bw_ig_refresh(force_rows)
    local open_flag = Game.GetDvarString("bw_ig_open")
    if open_flag == "0" then
        Game.CloseMenu(BW_IGMenuName)
        return
    end

    local is_new_open = false
    if open_flag ~= nil and open_flag ~= "" and open_flag ~= BW_IGState.ready_gen then
        BW_IGState.ready_gen = open_flag
        BW_IGState.sent_close = false
        BW_IGState.pending_tab = -1
        BW_IGState.pending_tab_frames = 0
        BW_IGState.last_vals = {}
        is_new_open = true
        bw_ig_send("bwig_ready")
    end

    local nm_shown = (Game.GetDvarString("bw_ig_nm") == "1")
    local need_tabs = is_new_open or force_rows
    if nm_shown ~= BW_IGState.nm_shown then
        BW_IGState.nm_shown = nm_shown
        if not nm_shown and BW_IGState.tab == 7 then
            BW_IGState.tab = 0
        end
        need_tabs = true
    end

    local srv_tab = bw_ig_parse_tab(bw_ig_dvar("bw_ig_tab", "0"))
    local accept_tab = true
    if BW_IGState.pending_tab >= 0 then
        if srv_tab == BW_IGState.pending_tab then
            BW_IGState.pending_tab = -1
            BW_IGState.pending_tab_frames = 0
        elseif BW_IGState.pending_tab_frames > 0 then
            BW_IGState.pending_tab_frames = BW_IGState.pending_tab_frames - 1
            accept_tab = false
        else
            BW_IGState.pending_tab = -1
        end
    end
    local need_rows = is_new_open or force_rows
    if accept_tab and srv_tab ~= BW_IGState.tab then
        BW_IGState.tab = srv_tab
        BW_IGState.last_vals = {}
        need_tabs = true
        need_rows = true
    end

    local hdr = bw_ig_dvar("bw_ig_hdr", "Live Bot Controls")
    if hdr ~= BW_IGState.last_hdr then
        BW_IGState.last_hdr = hdr
        if BW_IGHdrItem ~= nil then
            BW_IGHdrItem:SetText("^7" .. hdr)
        end
    end

    local msg = bw_ig_dvar("bw_ig_msg", "")
    if msg ~= BW_IGState.last_msg then
        BW_IGState.last_msg = msg
        if BW_IGMsgItem ~= nil then
            if msg == "" then
                BW_IGMsgItem:SetText("^7Click any control above to update bots live")
            else
                BW_IGMsgItem:SetText("^2" .. msg)
            end
        end
    end

    local fill_v = bw_ig_dvar("bw_ig_fill", "0")
    local fmode_v = bw_ig_dvar("bw_ig_fmode", "0")
    local tgt_unit = "Bots"
    if fmode_v == "0" then
        tgt_unit = "Players"
    end
    local tgt_txt = "^3" .. fill_v .. " ^7" .. tgt_unit
    if fill_v == "0" then
        tgt_txt = "^70 (Off)"
    end
    if tgt_txt ~= BW_IGState.last_target then
        BW_IGState.last_target = tgt_txt
        if BW_IGTargetItem ~= nil then
            BW_IGTargetItem:SetText(tgt_txt)
        end
    end

    local map_missing = (Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_map_data_missing") == "1")
    if map_missing ~= BW_IGState.last_map_missing then
        BW_IGState.last_map_missing = map_missing
        if BW_IGMapDataBtn ~= nil then
            if map_missing then
                BW_IGMapDataBtn:SetRect(58, -171, 114, 24, 2, 2)
                BW_IGMapDataBtn:SetBackColor(0.52, 0.11, 0.09, 0.96)
                BW_IGMapDataBtn:SetText("^3GET MAP DATA")
            else
                BW_IGMapDataBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
                BW_IGMapDataBtn:SetBackColor(0, 0, 0, 0)
                BW_IGMapDataBtn:SetText("")
            end
        end
    end

    if need_tabs then
        bw_ig_style_tabs()
    end

    if need_rows then
        for r = 0, 15 do
            BW_IGState.last_vals[r] = bw_ig_dvar("bw_ig_v" .. r, "")
        end
        bw_ig_refresh_rows()
    else
        local rows = BW_IGTabRows[BW_IGState.tab + 1]
        if rows ~= nil then
            for slot = 1, #rows do
                local gr = rows[slot].gsc_row
                local v = bw_ig_dvar("bw_ig_v" .. gr, "")
                if v ~= BW_IGState.last_vals[gr] then
                    BW_IGState.last_vals[gr] = v
                    bw_ig_style_slot(slot, nil)
                end
            end
        end
    end
end

local function bw_ig_close_now()
    if not BW_IGState.sent_close then
        BW_IGState.sent_close = true
        bw_ig_send("bwig_close")
    end
    Game.SetDvar("bw_ig_open", "0")
    Game.CloseMenu(BW_IGMenuName)
end

local function bw_ig_build()
    local menu = UI.Menu.new(BW_IGMenuName)
    -- Anchor globally so Lua GC never collects the menu handle.
    -- Deliberately NO menu:SetPopup(true): Plutonium closes popup menus on any click
    -- outside the menu's own SetRect.
    BW_IGMenu = menu

    menu:OnOpen(function(m)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            Game.CloseMenu(BW_IGMenuName)
            return
        end
        BW_IGState.frame_counter = 0
        BW_IGState.last_hdr = nil
        BW_IGState.last_msg = nil
        BW_IGState.last_target = nil
        BW_IGState.last_map_missing = nil
        BW_IGState.last_vals = {}
        bw_ig_refresh(true)
    end)

    menu:OnEsc(function(m)
        bw_ig_close_now()
    end)

    -- Subtle semi-transparent backdrop so gameplay and killcams remain visible behind the card
    bw_ig_make_rect(menu, -640, -360, 1280, 720, 0.01, 0.02, 0.02, 0.45)

    -- Main centered tactical card (620 x 440, ha=2, va=2)
    bw_ig_make_rect(menu, -310, -220, 620, 440, 0.05, 0.07, 0.06, 0.95)
    bw_ig_make_rect(menu, -310, -220, 620, 3, 0.24, 0.66, 0.28, 0.98)
    bw_ig_make_rect(menu, -310, -217, 620, 40, 0.09, 0.12, 0.10, 0.98)
    bw_ig_make_rect(menu, -310, -177, 620, 1, 0.22, 0.52, 0.25, 0.85)

    -- Header title, live roster status, and close button
    bw_ig_make_text(
        menu, -296, -215, 480, 20,
        UI.Fonts.HudBigFont, 0.32, 0, 17, false,
        "BOT WARFARE REBORN  -  LIVE CONTROLS"
    )

    BW_IGHdrItem = bw_ig_make_text(
        menu, -296, -195, 488, 16,
        UI.Fonts.NormalFont, 0.25, 0, 12, false,
        "^7Live Bot Controls"
    )
    -- Single throttled 1-in-6 frame poller (drives bwig_ready + dirty-checked UI sync + game_ended close)
    BW_IGHdrItem:OnFrame(function(m, item)
        BW_IGState.frame_counter = BW_IGState.frame_counter + 1
        if (BW_IGState.frame_counter % 6) ~= 1 then
            return
        end
        bw_ig_refresh(false)
    end)

    bw_ig_make_button(
        menu, 204, -211, 92, 26, 12, 18, 0.28,
        "^7[ X ] CLOSE",
        0.28, 0.11, 0.11, 0.94,
        0.46, 0.16, 0.16, 0.98,
        function(m, b)
            bw_ig_close_now()
        end
    )

    -- Persistent Top Bot Target Stepper & Kick All Bar (always visible across every tab)
    bw_ig_make_text(
        menu, -296, -171, 102, 24,
        UI.Fonts.NormalFont, 0.25, 0, 17, false,
        "^7BOT TARGET:"
    )

    bw_ig_make_button(
        menu, -190, -171, 42, 24, 15, 17, 0.30,
        "^7-",
        0.13, 0.22, 0.16, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_ig_send("bwig_fill_dec")
        end
    )

    bw_ig_make_rect(menu, -144, -171, 152, 24, 0.09, 0.13, 0.11, 0.94)
    BW_IGTargetItem = bw_ig_make_text(
        menu, -144, -171, 152, 24,
        UI.Fonts.NormalFont, 0.28, 12, 17, false,
        "^30 ^7Players"
    )

    bw_ig_make_button(
        menu, 12, -171, 42, 24, 14, 17, 0.30,
        "^7+",
        0.13, 0.34, 0.17, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_ig_send("bwig_fill_inc")
        end
    )

    BW_IGMapDataBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 12, 17, 0.25,
        "",
        0.52, 0.11, 0.09, 0.96,
        0.70, 0.16, 0.12, 0.98,
        function(m, b)
            if Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_map_data_missing") == "1" then
                Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
                if BW_IGMsgItem ~= nil then
                    BW_IGState.last_msg = "__downloading_maps__"
                    BW_IGMsgItem:SetText("^3Launching bwr-updater.exe to download signed Map Data Pack...")
                end
            end
        end
    )

    bw_ig_make_button(
        menu, 176, -171, 120, 24, 24, 17, 0.27,
        "^1KICK ALL",
        0.30, 0.12, 0.12, 0.94,
        0.48, 0.18, 0.18, 0.98,
        function(m, b)
            bw_ig_send("bwig_quick_kickall")
        end
    )

    -- 8 Category Tab Buttons (7 permanent + conditional Next Map)
    for i = 1, 8 do
        local idx = i
        local entry = BW_IGTabs[idx]
        local btn = UI.Item.new()
        btn:SetRect(-296 + (idx - 1) * 74, -141, 71, 22, 2, 2)
        btn:SetType(UI.ItemType.Button)
        btn:SetFont(UI.Fonts.NormalFont)
        btn:SetTextScale(0.25)
        btn:SetTextOffset(6, 15)
        btn:SetTextInvertX(false)
        btn:SetText("^7" .. entry.name)
        btn:SetBackColor(0.10, 0.14, 0.12, 0.92)
        btn:OnFocus(function(m, b)
            if entry.id == BW_IGState.tab then
                b:SetBackColor(0.22, 0.58, 0.26, 0.98)
            else
                b:SetBackColor(0.18, 0.26, 0.21, 0.96)
            end
            Game.PlaySound("mouse_over")
        end)
        btn:OnLeaveFocus(function(m, b)
            bw_ig_style_tabs()
        end)
        btn:OnClick(function(m, b)
            Game.PlaySound("mouse_click")
            BW_IGState.tab = entry.id
            BW_IGState.pending_tab = entry.id
            BW_IGState.pending_tab_frames = 24
            BW_IGState.last_vals = {}
            bw_ig_style_tabs()
            bw_ig_refresh_rows()
            bw_ig_send("bwig_tab_" .. entry.id)
        end)
        BW_IGTabBtns[idx] = bw_ig_add_item(menu, btn)
    end

    -- Divider below tabs
    bw_ig_make_rect(menu, -296, -115, 592, 1, 0.24, 0.34, 0.26, 0.78)

    -- 15 Reusable Setting/Action Row Slots
    for slot = 1, 15 do
        local s = slot

        local bg = bw_ig_make_rect(menu, -9999, -9999, 1, 1, 0.07, 0.09, 0.08, 0.65)
        BW_IGRowBgs[s] = bg

        local lbl = bw_ig_make_text(
            menu, -9999, -9999, 1, 1,
            UI.Fonts.NormalFont, 0.26, 0, 14, false, ""
        )
        BW_IGRowLbls[s] = lbl

        local dec_b = UI.Item.new()
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        dec_b:SetType(UI.ItemType.Button)
        dec_b:SetFont(UI.Fonts.NormalFont)
        dec_b:SetTextScale(0.27)
        dec_b:SetTextOffset(9, 13)
        dec_b:SetTextInvertX(false)
        dec_b:SetText("^7<")
        dec_b:SetBackColor(0.12, 0.18, 0.14, 0.94)
        dec_b:OnFocus(function(m, b)
            bw_ig_style_slot(s, "dec")
            Game.PlaySound("mouse_over")
        end)
        dec_b:OnLeaveFocus(function(m, b)
            bw_ig_style_slot(s, nil)
        end)
        dec_b:OnClick(function(m, b)
            local row = bw_ig_row_entry(s)
            if row == nil then return end
            Game.PlaySound("mouse_click")
            if row.dec_cmd ~= nil then
                bw_ig_send(row.dec_cmd)
            else
                bw_ig_send("bwig_dec_" .. row.gsc_row)
            end
        end)
        BW_IGRowDecBtns[s] = bw_ig_add_item(menu, dec_b)

        local main_b = UI.Item.new()
        main_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetType(UI.ItemType.Button)
        main_b:SetFont(UI.Fonts.NormalFont)
        main_b:SetTextScale(0.27)
        main_b:SetTextOffset(10, 14)
        main_b:SetTextInvertX(false)
        main_b:SetText("")
        main_b:SetBackColor(0.10, 0.14, 0.12, 0.94)
        main_b:OnFocus(function(m, b)
            bw_ig_style_slot(s, "main")
            Game.PlaySound("mouse_over")
        end)
        main_b:OnLeaveFocus(function(m, b)
            bw_ig_style_slot(s, nil)
        end)
        main_b:OnClick(function(m, b)
            local row = bw_ig_row_entry(s)
            if row == nil then return end
            Game.PlaySound("mouse_click")
            if row.cmd ~= nil then
                bw_ig_send(row.cmd)
                if row.kind == "nm_lobby" then
                    BW_IGState.sent_close = true
                    Game.SetDvar("bw_ig_open", "0")
                    Game.CloseMenu(BW_IGMenuName)
                end
            elseif row.inc_cmd ~= nil then
                bw_ig_send(row.inc_cmd)
            else
                bw_ig_send("bwig_act_" .. row.gsc_row)
            end
        end)
        BW_IGRowMainBtns[s] = bw_ig_add_item(menu, main_b)

        local inc_b = UI.Item.new()
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetType(UI.ItemType.Button)
        inc_b:SetFont(UI.Fonts.NormalFont)
        inc_b:SetTextScale(0.27)
        inc_b:SetTextOffset(9, 13)
        inc_b:SetTextInvertX(false)
        inc_b:SetText("^7>")
        inc_b:SetBackColor(0.12, 0.18, 0.14, 0.94)
        inc_b:OnFocus(function(m, b)
            bw_ig_style_slot(s, "inc")
            Game.PlaySound("mouse_over")
        end)
        inc_b:OnLeaveFocus(function(m, b)
            bw_ig_style_slot(s, nil)
        end)
        inc_b:OnClick(function(m, b)
            local row = bw_ig_row_entry(s)
            if row == nil then return end
            Game.PlaySound("mouse_click")
            if row.inc_cmd ~= nil then
                bw_ig_send(row.inc_cmd)
            else
                bw_ig_send("bwig_act_" .. row.gsc_row)
            end
        end)
        BW_IGRowIncBtns[s] = bw_ig_add_item(menu, inc_b)
    end

    -- Bottom divider & status/hint bar
    bw_ig_make_rect(menu, -296, 192, 592, 1, 0.24, 0.32, 0.26, 0.70)

    BW_IGMsgItem = bw_ig_make_text(
        menu, -296, 196, 380, 18,
        UI.Fonts.NormalFont, 0.25, 2, 13, false,
        "^7Click any control above to update bots live"
    )

    bw_ig_make_text(
        menu, 92, 196, 204, 18,
        UI.Fonts.NormalFont, 0.24, 202, 13, true,
        "^7Works over killcams  |  N or ESC close"
    )

    bw_ig_style_tabs()
    bw_ig_refresh_rows()
end

function Init()
    bw_ig_build()
end
