-- Status and safety-pause popups for the local LAN dedicated bot server.
-- Polls `bw_ded_status` written by bwded.dll while starting. The broken stock
-- private-match fallback button is deliberately removed (shipped pack requires
-- the dedicated bot server).

BW_DedMenuName = "bw_ded_status"
BW_DedArmPopupName = "bw_ded_arm_error_popup"
BW_UpdatePopupName = "bw_update_popup"
BW_ChangelogPopupName = "bw_changelog_popup"
BW_DedRefs = {}
BW_DedArmRefs = {}
BW_UpdateRefs = {}
BW_ChangelogRefs = {}
BW_DedMenu = nil
BW_DedArmMenu = nil
BW_UpdateMenu = nil
BW_ChangelogMenu = nil
BW_DedStatusItem = nil
BW_DedDetailItem = nil
BW_DedLastText = ""
BW_DedLastDetail = ""
BW_UpdTitleItem = nil
BW_UpdQuestionItem = nil
BW_UpdInfoItem = nil
BW_UpdNoteItems = {}
BW_UpdLastNotes = {}
BW_UpdLinkBtn = nil
BW_UpdLastLinkText = ""
BW_UpdUrlItem = nil
BW_UpdErrItem = nil
BW_UpdLastMissing = nil
BW_UpdLastInfo = ""
BW_UpdLastNotesSig = ""
BW_UpdLastUrl = ""
BW_UpdLastErr = ""
BW_ClReqSeq = 0
BW_ClPageItem = nil
BW_ClRowItems = {}
BW_ClLastRows = {}
BW_ClLastPageText = ""
BW_ClLastSourceSig = ""

local BW_UPD_NOTE_ROWS = 7
local BW_CL_ROWS_PER_PAGE = 14

local BW_INACTIVE_MSG = "Bot Server inactive - disabled in Online mode for account safety."
local BW_INACTIVE_DETAIL = "Launch in LAN mode for bots (or check plugins/bwded/arm_error.txt if Plutonium updated)."
local BW_STARTING_DETAIL = "^7Safe to Alt-Tab - server keeps starting (^3ESC ^7or ^3CANCEL ^7aborts)."
local BW_FAILED_DETAIL = "^7Press ^3CANCEL ^7to go back to the lobby. Your settings are kept."

local function add_item(menu, refs, item)
    menu:AddItem(item)
    refs[#refs + 1] = item
end

local function add_rect(menu, refs, x, y, w, h, r, g, b, a)
    local item = UI.Item.new()
    item:SetRect(x, y, w, h, 2, 2)
    item:SetType(UI.ItemType.Rectangle)
    item:SetBackColor(r, g, b, a)
    add_item(menu, refs, item)
    return item
end

local function add_button(menu, refs, x, y, w, text, onclick)
    local item = UI.Item.new()
    item:SetRect(x, y, w, 26, 2, 2)
    item:SetType(UI.ItemType.Button)
    item:SetFont(UI.Fonts.NormalFont)
    item:SetTextScale(0.35)
    item:SetTextOffset(12, 19)
    item:SetTextInvertX(false)
    item:SetText(text)
    item:SetBackColor(0.16, 0.19, 0.18, 0.92)
    item:OnFocus(function(m, btn)
        btn:SetMaterial("navbar_selection_bar")
        Game.PlaySound("mouse_over")
    end)
    item:OnLeaveFocus(function(m, btn)
        btn:SetMaterial("")
        btn:SetBackColor(0.16, 0.19, 0.18, 0.92)
    end)
    item:OnClick(function(m, btn)
        Game.PlaySound("mouse_click")
        onclick(m, btn)
    end)
    add_item(menu, refs, item)
    return item
end

local function refresh_status()
    if BW_DedStatusItem == nil then
        return
    end
    local armed = (Game.GetDvarString("bw_ded_armed") == "1")
    local msg = ""
    local detail = ""
    if not armed then
        msg = "^3" .. BW_INACTIVE_MSG
        detail = "^7" .. BW_INACTIVE_DETAIL
    else
        msg = Game.GetDvarString("bw_ded_status")
        if msg == nil or msg == "" then
            msg = "Starting bot server..."
        end
        if Game.GetDvarString("bw_ded_failed") == "1" then
            detail = BW_FAILED_DETAIL
        else
            detail = BW_STARTING_DETAIL
        end
    end
    if msg ~= BW_DedLastText then
        BW_DedLastText = msg
        BW_DedStatusItem:SetText(msg)
    end
    if BW_DedDetailItem ~= nil and detail ~= BW_DedLastDetail then
        BW_DedLastDetail = detail
        BW_DedDetailItem:SetText(detail)
    end
end

local function build_status_popup()
    local menu = UI.Menu.new(BW_DedMenuName)
    -- Deliberately NO menu:SetPopup(true): Plutonium closes popup menus on Alt-Tab
    -- or any click outside the card, which made it look like startup aborted.
    BW_DedMenu = menu
    menu:OnOpen(function(m)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            Game.CloseMenu(BW_DedMenuName)
            return
        end
        BW_DedLastText = ""
        BW_DedLastDetail = ""
        refresh_status()
    end)
    menu:OnEsc(function(m)
        -- With SetPopup(true) removed, Alt-Tab/outside clicks never trigger OnEsc,
        -- so pressing ESC is strictly an intentional cancel (matching CANCEL).
        Game.ExecuteCommand("bw_ded_stop")
        Game.CloseMenu(BW_DedMenuName)
    end)

    -- Centered (2, 2) full-screen scrim + modal card (never clips on 4:3 / 16:9 / 21:9)
    add_rect(menu, BW_DedRefs, -960, -540, 1920, 1080, 0.0, 0.0, 0.0, 0.55)
    add_rect(menu, BW_DedRefs, -260, -96, 520, 192, 0.06, 0.08, 0.07, 0.95)
    add_rect(menu, BW_DedRefs, -260, -96, 520, 34, 0.12, 0.15, 0.13, 0.98)
    add_rect(menu, BW_DedRefs, -260, -96, 520, 3, 0.24, 0.66, 0.28, 0.98)

    local title = UI.Item.new()
    title:SetType(UI.ItemType.Text)
    title:SetRect(-244, -90, 488, 26, 2, 2)
    title:SetFont(UI.Fonts.HudBigFont)
    title:SetTextScale(0.38)
    title:SetTextOffset(0, 21)
    title:SetText("BOT WARFARE REBORN - BOT SERVER")
    add_item(menu, BW_DedRefs, title)

    local status = UI.Item.new()
    status:SetType(UI.ItemType.Text)
    status:SetRect(-244, -46, 488, 24, 2, 2)
    status:SetFont(UI.Fonts.NormalFont)
    status:SetTextScale(0.32)
    status:SetTextOffset(0, 18)
    status:SetText("Starting bot server...")
    status:OnFrame(function(m, item)
        refresh_status()
    end)
    add_item(menu, BW_DedRefs, status)
    BW_DedStatusItem = status

    local detail = UI.Item.new()
    detail:SetType(UI.ItemType.Text)
    detail:SetRect(-244, -18, 488, 20, 2, 2)
    detail:SetFont(UI.Fonts.NormalFont)
    detail:SetTextScale(0.26)
    detail:SetTextOffset(0, 16)
    detail:SetText(BW_STARTING_DETAIL)
    add_item(menu, BW_DedRefs, detail)
    BW_DedDetailItem = detail

    add_button(menu, BW_DedRefs, -244, 48, 200, "CANCEL", function(m, btn)
        Game.ExecuteCommand("bw_ded_stop")
        Game.CloseMenu(BW_DedMenuName)
    end)
end

local function build_arm_error_popup()
    local menu = UI.Menu.new(BW_DedArmPopupName)
    -- Deliberately NO menu:SetPopup(true) so clicking outside / Alt-Tab does not dismiss the notice.
    BW_DedArmMenu = menu
    menu:OnEsc(function(m)
        Game.CloseMenu(BW_DedArmPopupName)
    end)

    add_rect(menu, BW_DedArmRefs, -960, -540, 1920, 1080, 0.0, 0.0, 0.0, 0.55)
    add_rect(menu, BW_DedArmRefs, -260, -96, 520, 192, 0.06, 0.08, 0.07, 0.95)
    add_rect(menu, BW_DedArmRefs, -260, -96, 520, 34, 0.26, 0.20, 0.07, 0.98)
    add_rect(menu, BW_DedArmRefs, -260, -96, 520, 3, 0.85, 0.62, 0.14, 0.98)

    local title = UI.Item.new()
    title:SetType(UI.ItemType.Text)
    title:SetRect(-244, -90, 488, 26, 2, 2)
    title:SetFont(UI.Fonts.HudBigFont)
    title:SetTextScale(0.38)
    title:SetTextOffset(0, 21)
    title:SetText("BOT SERVER INACTIVE")
    add_item(menu, BW_DedArmRefs, title)

    local msg1 = UI.Item.new()
    msg1:SetType(UI.ItemType.Text)
    msg1:SetRect(-244, -46, 488, 24, 2, 2)
    msg1:SetFont(UI.Fonts.NormalFont)
    msg1:SetTextScale(0.30)
    msg1:SetTextOffset(0, 18)
    msg1:SetText("^3" .. BW_INACTIVE_MSG)
    add_item(menu, BW_DedArmRefs, msg1)

    local msg2 = UI.Item.new()
    msg2:SetType(UI.ItemType.Text)
    msg2:SetRect(-244, -18, 488, 20, 2, 2)
    msg2:SetFont(UI.Fonts.NormalFont)
    msg2:SetTextScale(0.26)
    msg2:SetTextOffset(0, 16)
    msg2:SetText("^7" .. BW_INACTIVE_DETAIL)
    add_item(menu, BW_DedArmRefs, msg2)

    add_button(menu, BW_DedArmRefs, -244, 48, 180, "OK", function(m, btn)
        Game.CloseMenu(BW_DedArmPopupName)
    end)
end

local function collect_update_note_lines()
    local lines = {}
    for i = 1, 12 do
        local line = Game.GetDvarString("bw_update_note_" .. i)
        if line == nil or line == "" then
            break
        end
        lines[#lines + 1] = line
    end
    if #lines == 0 then
        local sum = Game.GetDvarString("bw_update_summary")
        if sum ~= nil and sum ~= "" then
            lines[1] = "^7- " .. sum
        end
    end
    return lines
end

local function refresh_update_popup()
    local missing = (Game.GetDvarString("bw_map_data_missing") == "1")
    if missing ~= BW_UpdLastMissing then
        BW_UpdLastMissing = missing
        if BW_UpdTitleItem ~= nil then
            if missing then
                BW_UpdTitleItem:SetText("BOT WARFARE REBORN - MISSING MAP DATA")
            else
                BW_UpdTitleItem:SetText("BOT WARFARE REBORN - UPDATE AVAILABLE")
            end
        end
        if BW_UpdQuestionItem ~= nil then
            if missing then
                BW_UpdQuestionItem:SetText("^1Missing BWR Map Data Pack! ^7Download and install from GitHub?")
            else
                BW_UpdQuestionItem:SetText("^7Do you want to download and install this update from GitHub?")
            end
        end
    end

    local lbl = Game.GetDvarString("bw_update_label")
    if lbl == nil or lbl == "" then
        if missing then
            lbl = "Map Data Pack (66 pre-baked MW3 maps)"
        else
            lbl = "New Update"
        end
    end
    local sz = Game.GetDvarString("bw_update_size")
    local info = "^3" .. lbl
    if sz ~= nil and sz ~= "" then
        info = info .. "  ^7(" .. sz .. ")"
    end
    if BW_UpdInfoItem ~= nil and info ~= BW_UpdLastInfo then
        BW_UpdLastInfo = info
        BW_UpdInfoItem:SetText(info)
    end

    local note_sig = (Game.GetDvarString("bw_update_note_count") or "") .. "|" ..
                     (Game.GetDvarString("bw_update_note_1") or "") .. "|" ..
                     (Game.GetDvarString("bw_update_summary") or "") .. "|" ..
                     (missing and "1" or "0")
    if note_sig ~= BW_UpdLastNotesSig then
        BW_UpdLastNotesSig = note_sig
        local lines = collect_update_note_lines()
        if #lines == 0 then
            if missing then
                lines[1] = "^7- Downloads and installs all 66 pre-baked MW3 bot navigation maps."
            else
                lines[1] = "^7- Review full release notes via FULL CHANGELOG below."
            end
        end
        local overflow = (#lines > BW_UPD_NOTE_ROWS)
        for i = 1, BW_UPD_NOTE_ROWS do
            local txt = ""
            if i <= #lines then
                txt = lines[i]
            end
            if BW_UpdNoteItems[i] ~= nil and BW_UpdLastNotes[i] ~= txt then
                BW_UpdLastNotes[i] = txt
                BW_UpdNoteItems[i]:SetText(txt)
            end
        end
        local link_txt = "^3> View Full Changelog..."
        if overflow then
            link_txt = "^3> View Full Changelog (more notes)..."
        end
        if BW_UpdLinkBtn ~= nil and BW_UpdLastLinkText ~= link_txt then
            BW_UpdLastLinkText = link_txt
            BW_UpdLinkBtn:SetText(link_txt)
        end
    end

    local url = Game.GetDvarString("bw_update_url")
    local url_txt = "^7GitHub URL: ^3https://github.com/FoxAndBirch/bot-warfare-reborn/releases/latest"
    if url ~= nil and url ~= "" then
        url_txt = "^7GitHub URL: ^3" .. url
    end
    if BW_UpdUrlItem ~= nil and url_txt ~= BW_UpdLastUrl then
        BW_UpdLastUrl = url_txt
        BW_UpdUrlItem:SetText(url_txt)
    end

    local err = Game.GetDvarString("bw_update_error")
    local err_txt = ""
    if err ~= nil and err ~= "" then
        err_txt = "^1Error: " .. err
    end
    if BW_UpdErrItem ~= nil and err_txt ~= BW_UpdLastErr then
        BW_UpdLastErr = err_txt
        BW_UpdErrItem:SetText(err_txt)
    end
end

local function build_update_popup()
    local menu = UI.Menu.new(BW_UpdatePopupName)
    -- Deliberately NO menu:SetPopup(true) so outside clicks / Alt-Tab never dismiss the consent dialog.
    BW_UpdateMenu = menu
    menu:OnOpen(function(m)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            Game.CloseMenu(BW_UpdatePopupName)
            return
        end
        BW_UpdLastMissing = nil
        BW_UpdLastInfo = ""
        BW_UpdLastNotesSig = ""
        BW_UpdLastNotes = {}
        BW_UpdLastLinkText = ""
        BW_UpdLastUrl = ""
        BW_UpdLastErr = ""
        refresh_update_popup()
    end)
    menu:OnEsc(function(m)
        Game.CloseMenu(BW_UpdatePopupName)
    end)

    -- Centered (2, 2) full-screen scrim + expanded 600x360 consent card (safe inside 4:3/16:9)
    add_rect(menu, BW_UpdateRefs, -960, -540, 1920, 1080, 0.0, 0.0, 0.0, 0.62)
    add_rect(menu, BW_UpdateRefs, -300, -180, 600, 360, 0.06, 0.08, 0.07, 0.96)
    add_rect(menu, BW_UpdateRefs, -300, -180, 600, 34, 0.12, 0.16, 0.13, 0.98)
    add_rect(menu, BW_UpdateRefs, -300, -180, 600, 3, 0.85, 0.65, 0.16, 0.98)

    local title = UI.Item.new()
    title:SetType(UI.ItemType.Text)
    title:SetRect(-284, -174, 568, 26, 2, 2)
    title:SetFont(UI.Fonts.HudBigFont)
    title:SetTextScale(0.36)
    title:SetTextOffset(0, 21)
    title:SetText("BOT WARFARE REBORN - UPDATE AVAILABLE")
    add_item(menu, BW_UpdateRefs, title)
    BW_UpdTitleItem = title

    local q = UI.Item.new()
    q:SetType(UI.ItemType.Text)
    q:SetRect(-284, -140, 568, 20, 2, 2)
    q:SetFont(UI.Fonts.NormalFont)
    q:SetTextScale(0.28)
    q:SetTextOffset(0, 15)
    q:SetText("^7Do you want to download and install this update from GitHub?")
    add_item(menu, BW_UpdateRefs, q)
    BW_UpdQuestionItem = q

    local info = UI.Item.new()
    info:SetType(UI.ItemType.Text)
    info:SetRect(-284, -118, 568, 20, 2, 2)
    info:SetFont(UI.Fonts.NormalFont)
    info:SetTextScale(0.29)
    info:SetTextOffset(0, 15)
    info:SetText("")
    add_item(menu, BW_UpdateRefs, info)
    BW_UpdInfoItem = info

    -- Inset What's New bullet panel (7 text rows + clickable row-8 Full Changelog link button)
    add_rect(menu, BW_UpdateRefs, -284, -92, 568, 154, 0.04, 0.05, 0.05, 0.94)
    add_rect(menu, BW_UpdateRefs, -284, -92, 568, 1, 0.30, 0.36, 0.31, 0.90)

    local wn_hdr = UI.Item.new()
    wn_hdr:SetType(UI.ItemType.Text)
    wn_hdr:SetRect(-274, -88, 548, 16, 2, 2)
    wn_hdr:SetFont(UI.Fonts.NormalFont)
    wn_hdr:SetTextScale(0.24)
    wn_hdr:SetTextOffset(0, 13)
    wn_hdr:SetText("^3WHAT'S NEW")
    add_item(menu, BW_UpdateRefs, wn_hdr)

    BW_UpdNoteItems = {}
    for i = 1, BW_UPD_NOTE_ROWS do
        local row = UI.Item.new()
        row:SetType(UI.ItemType.Text)
        row:SetRect(-274, -70 + ((i - 1) * 16), 548, 16, 2, 2)
        row:SetFont(UI.Fonts.NormalFont)
        row:SetTextScale(0.24)
        row:SetTextOffset(0, 13)
        row:SetText("")
        add_item(menu, BW_UpdateRefs, row)
        BW_UpdNoteItems[i] = row
    end

    local link_btn = UI.Item.new()
    link_btn:SetRect(-274, 42, 548, 18, 2, 2)
    link_btn:SetType(UI.ItemType.Button)
    link_btn:SetFont(UI.Fonts.NormalFont)
    link_btn:SetTextScale(0.24)
    link_btn:SetTextOffset(4, 14)
    link_btn:SetTextInvertX(false)
    link_btn:SetText("^3> View Full Changelog...")
    link_btn:SetBackColor(0.06, 0.09, 0.08, 0.72)
    link_btn:OnFocus(function(m, btn)
        btn:SetMaterial("navbar_selection_bar")
        btn:SetBackColor(0.18, 0.28, 0.21, 0.94)
        Game.PlaySound("mouse_over")
    end)
    link_btn:OnLeaveFocus(function(m, btn)
        btn:SetMaterial("")
        btn:SetBackColor(0.06, 0.09, 0.08, 0.72)
    end)
    link_btn:OnClick(function(m, btn)
        Game.PlaySound("mouse_click")
        Game.OpenMenu(BW_ChangelogPopupName)
    end)
    add_item(menu, BW_UpdateRefs, link_btn)
    BW_UpdLinkBtn = link_btn

    local url_item = UI.Item.new()
    url_item:SetType(UI.ItemType.Text)
    url_item:SetRect(-284, 66, 568, 16, 2, 2)
    url_item:SetFont(UI.Fonts.NormalFont)
    url_item:SetTextScale(0.21)
    url_item:SetTextOffset(0, 13)
    url_item:SetText("")
    add_item(menu, BW_UpdateRefs, url_item)
    BW_UpdUrlItem = url_item

    local note = UI.Item.new()
    note:SetType(UI.ItemType.Text)
    note:SetRect(-284, 83, 568, 16, 2, 2)
    note:SetFont(UI.Fonts.NormalFont)
    note:SetTextScale(0.23)
    note:SetTextOffset(0, 13)
    note:SetText("^7MW3 will close, download & install the update, and reopen in LAN mode.")
    add_item(menu, BW_UpdateRefs, note)

    local err_item = UI.Item.new()
    err_item:SetType(UI.ItemType.Text)
    err_item:SetRect(-284, 100, 568, 16, 2, 2)
    err_item:SetFont(UI.Fonts.NormalFont)
    err_item:SetTextScale(0.24)
    err_item:SetTextOffset(0, 13)
    err_item:SetText("")
    err_item:OnFrame(function(m, item)
        refresh_update_popup()
    end)
    add_item(menu, BW_UpdateRefs, err_item)
    BW_UpdErrItem = err_item

    -- Row 1: primary actions (zero overlap: -284..12, 20..172, 180..284)
    add_button(menu, BW_UpdateRefs, -284, 118, 296, "^2DOWNLOAD & INSTALL (RELAUNCH MW3)", function(m, btn)
        if Game.GetDvarString("bw_map_data_missing") == "1" then
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
        else
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "apply"')
        end
    end)
    add_button(menu, BW_UpdateRefs, 20, 118, 152, "^3FULL CHANGELOG", function(m, btn)
        Game.OpenMenu(BW_ChangelogPopupName)
    end)
    add_button(menu, BW_UpdateRefs, 180, 118, 104, "^7NOT NOW", function(m, btn)
        Game.CloseMenu(BW_UpdatePopupName)
    end)

    -- Row 2: dismiss / opt-out actions (zero overlap: -284..-64, -56..284)
    add_button(menu, BW_UpdateRefs, -284, 148, 220, "^7SKIP VERSION", function(m, btn)
        Game.SetDvar("bw_update_available", "0")
        Game.ExecuteCommand('set bw_update_available "0"; set bw_update_req "skip"')
        if BW_refresh_update_btn ~= nil then
            BW_refresh_update_btn()
        end
        Game.CloseMenu(BW_UpdatePopupName)
    end)
    add_button(menu, BW_UpdateRefs, -56, 148, 340, "^3STOP CHECKING FOR UPDATES", function(m, btn)
        Game.SetDvar("bw_update_available", "0")
        Game.ExecuteCommand('set bw_update_available "0"; set bw_update_req "disable"')
        if BW_refresh_update_btn ~= nil then
            BW_refresh_update_btn()
        end
        Game.CloseMenu(BW_UpdatePopupName)
    end)
end

local function collect_changelog_page_rows()
    local rows = {}
    local has_any = false
    for i = 1, BW_CL_ROWS_PER_PAGE do
        local line = Game.GetDvarString("bw_cl_" .. i) or ""
        rows[i] = line
        if line ~= "" then
            has_any = true
        end
    end
    if has_any then
        local cur_pg = Game.GetDvarString("bw_cl_page") or ""
        local tot_pg = Game.GetDvarString("bw_cl_pages") or ""
        if cur_pg == "" then cur_pg = "1" end
        if tot_pg == "" then tot_pg = "1" end
        return rows, "^3Page " .. cur_pg .. " / " .. tot_pg
    end

    local fallback = {}
    local upd_lines = collect_update_note_lines()
    if #upd_lines > 0 then
        local lbl = Game.GetDvarString("bw_update_label") or ""
        if lbl ~= "" then
            fallback[1] = "^2NEW UPDATE: " .. lbl
        else
            fallback[1] = "^2LATEST UPDATE"
        end
        for i = 1, #upd_lines do
            if #fallback >= BW_CL_ROWS_PER_PAGE then
                break
            end
            fallback[#fallback + 1] = upd_lines[i]
        end
        return fallback, "^3Page 1 / 1"
    end

    fallback[1] = "^3Bot Warfare Reborn Changelog"
    fallback[2] = "^7"
    fallback[3] = "^7No local changelog file was found at plugins/bwded/CHANGELOG.md."
    fallback[4] = "^7Visit GitHub Releases for the full version history."
    return fallback, "^3Page 1 / 1"
end

local function refresh_changelog_popup(force)
    local src_sig = (Game.GetDvarString("bw_cl_page") or "") .. "|" ..
                    (Game.GetDvarString("bw_cl_pages") or "") .. "|" ..
                    (Game.GetDvarString("bw_cl_count") or "") .. "|" ..
                    (Game.GetDvarString("bw_cl_1") or "") .. "|" ..
                    (Game.GetDvarString("bw_cl_14") or "") .. "|" ..
                    (Game.GetDvarString("bw_update_note_count") or "") .. "|" ..
                    (Game.GetDvarString("bw_update_summary") or "")
    if not force and src_sig == BW_ClLastSourceSig then
        return
    end
    BW_ClLastSourceSig = src_sig

    local rows, pg_txt = collect_changelog_page_rows()
    if BW_ClPageItem ~= nil and pg_txt ~= BW_ClLastPageText then
        BW_ClLastPageText = pg_txt
        BW_ClPageItem:SetText(pg_txt)
    end

    for i = 1, BW_CL_ROWS_PER_PAGE do
        local txt = rows[i] or ""
        if BW_ClRowItems[i] ~= nil and BW_ClLastRows[i] ~= txt then
            BW_ClLastRows[i] = txt
            BW_ClRowItems[i]:SetText(txt)
        end
    end
end

local function build_changelog_popup()
    local menu = UI.Menu.new(BW_ChangelogPopupName)
    -- Deliberately NO menu:SetPopup(true) so Alt-Tab / outside clicks never dismiss the viewer.
    BW_ChangelogMenu = menu
    menu:OnOpen(function(m)
        BW_ClLastRows = {}
        BW_ClLastPageText = ""
        BW_ClLastSourceSig = ""
        if (Game.GetDvarString("bw_cl_page") or "") ~= "1" then
            BW_ClReqSeq = BW_ClReqSeq + 1
            Game.ExecuteCommand('set bw_cl_page_req "first:' .. BW_ClReqSeq .. '"')
        end
        refresh_changelog_popup(true)
    end)
    menu:OnEsc(function(m)
        Game.CloseMenu(BW_ChangelogPopupName)
    end)

    -- Centered (2, 2) full-screen scrim + 620x390 changelog card
    add_rect(menu, BW_ChangelogRefs, -960, -540, 1920, 1080, 0.0, 0.0, 0.0, 0.65)
    add_rect(menu, BW_ChangelogRefs, -310, -195, 620, 390, 0.06, 0.08, 0.07, 0.97)
    add_rect(menu, BW_ChangelogRefs, -310, -195, 620, 34, 0.12, 0.16, 0.13, 0.98)
    add_rect(menu, BW_ChangelogRefs, -310, -195, 620, 3, 0.24, 0.66, 0.28, 0.98)

    local title = UI.Item.new()
    title:SetType(UI.ItemType.Text)
    title:SetRect(-294, -189, 430, 26, 2, 2)
    title:SetFont(UI.Fonts.HudBigFont)
    title:SetTextScale(0.36)
    title:SetTextOffset(0, 21)
    title:SetText("BOT WARFARE REBORN - CHANGELOG")
    add_item(menu, BW_ChangelogRefs, title)

    local page_lbl = UI.Item.new()
    page_lbl:SetType(UI.ItemType.Text)
    page_lbl:SetRect(154, -187, 140, 24, 2, 2)
    page_lbl:SetFont(UI.Fonts.NormalFont)
    page_lbl:SetTextScale(0.28)
    page_lbl:SetTextOffset(0, 18)
    page_lbl:SetText("^3Page 1 / 1")
    page_lbl:OnFrame(function(m, item)
        refresh_changelog_popup(false)
    end)
    add_item(menu, BW_ChangelogRefs, page_lbl)
    BW_ClPageItem = page_lbl

    -- Inset scrolling page box (14 pre-allocated rows)
    add_rect(menu, BW_ChangelogRefs, -294, -152, 588, 294, 0.04, 0.05, 0.05, 0.94)
    add_rect(menu, BW_ChangelogRefs, -294, -152, 588, 1, 0.30, 0.36, 0.31, 0.90)

    BW_ClRowItems = {}
    for i = 1, BW_CL_ROWS_PER_PAGE do
        local row = UI.Item.new()
        row:SetType(UI.ItemType.Text)
        row:SetRect(-284, -146 + ((i - 1) * 20), 568, 20, 2, 2)
        row:SetFont(UI.Fonts.NormalFont)
        row:SetTextScale(0.25)
        row:SetTextOffset(0, 15)
        row:SetText("")
        add_item(menu, BW_ChangelogRefs, row)
        BW_ClRowItems[i] = row
    end

    -- Bottom pagination & close bar (zero overlap: -294..-134, -124..36, 134..294)
    add_button(menu, BW_ChangelogRefs, -294, 152, 160, "^7< PREV PAGE", function(m, btn)
        BW_ClReqSeq = BW_ClReqSeq + 1
        Game.ExecuteCommand('set bw_cl_page_req "prev:' .. BW_ClReqSeq .. '"')
    end)
    add_button(menu, BW_ChangelogRefs, -124, 152, 160, "^7NEXT PAGE >", function(m, btn)
        BW_ClReqSeq = BW_ClReqSeq + 1
        Game.ExecuteCommand('set bw_cl_page_req "next:' .. BW_ClReqSeq .. '"')
    end)
    add_button(menu, BW_ChangelogRefs, 134, 152, 160, "^3CLOSE", function(m, btn)
        Game.CloseMenu(BW_ChangelogPopupName)
    end)
end

function Init()
    build_status_popup()
    build_arm_error_popup()
    build_update_popup()
    build_changelog_popup()
end
