-- Status and safety-pause popups for the local LAN dedicated bot server.
-- Polls `bw_ded_status` written by bwded.dll while starting. The broken stock
-- private-match fallback button is deliberately removed (shipped pack requires
-- the dedicated bot server).

BW_DedMenuName = "bw_ded_status"
BW_DedArmPopupName = "bw_ded_arm_error_popup"
BW_UpdatePopupName = "bw_update_popup"
BW_DedRefs = {}
BW_DedArmRefs = {}
BW_UpdateRefs = {}
BW_DedMenu = nil
BW_DedArmMenu = nil
BW_UpdateMenu = nil
BW_DedStatusItem = nil
BW_DedDetailItem = nil
BW_DedLastText = ""
BW_DedLastDetail = ""
BW_UpdTitleItem = nil
BW_UpdQuestionItem = nil
BW_UpdInfoItem = nil
BW_UpdSummaryItem = nil
BW_UpdUrlItem = nil
BW_UpdErrItem = nil
BW_UpdLastMissing = nil
BW_UpdLastInfo = ""
BW_UpdLastSummary = ""
BW_UpdLastUrl = ""
BW_UpdLastErr = ""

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

    local sum = Game.GetDvarString("bw_update_summary")
    local sum_txt = ""
    if sum ~= nil and sum ~= "" then
        sum_txt = "^7Changes: " .. sum
    end
    if BW_UpdSummaryItem ~= nil and sum_txt ~= BW_UpdLastSummary then
        BW_UpdLastSummary = sum_txt
        BW_UpdSummaryItem:SetText(sum_txt)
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
        BW_UpdLastSummary = ""
        BW_UpdLastUrl = ""
        BW_UpdLastErr = ""
        refresh_update_popup()
    end)
    menu:OnEsc(function(m)
        Game.CloseMenu(BW_UpdatePopupName)
    end)

    -- Centered (2, 2) full-screen scrim + consent card
    add_rect(menu, BW_UpdateRefs, -960, -540, 1920, 1080, 0.0, 0.0, 0.0, 0.60)
    add_rect(menu, BW_UpdateRefs, -290, -135, 580, 270, 0.06, 0.08, 0.07, 0.96)
    add_rect(menu, BW_UpdateRefs, -290, -135, 580, 34, 0.12, 0.16, 0.13, 0.98)
    add_rect(menu, BW_UpdateRefs, -290, -135, 580, 3, 0.85, 0.65, 0.16, 0.98)

    local title = UI.Item.new()
    title:SetType(UI.ItemType.Text)
    title:SetRect(-274, -129, 548, 26, 2, 2)
    title:SetFont(UI.Fonts.HudBigFont)
    title:SetTextScale(0.36)
    title:SetTextOffset(0, 21)
    title:SetText("BOT WARFARE REBORN - UPDATE AVAILABLE")
    add_item(menu, BW_UpdateRefs, title)
    BW_UpdTitleItem = title

    local q = UI.Item.new()
    q:SetType(UI.ItemType.Text)
    q:SetRect(-274, -92, 548, 22, 2, 2)
    q:SetFont(UI.Fonts.NormalFont)
    q:SetTextScale(0.30)
    q:SetTextOffset(0, 16)
    q:SetText("^7Do you want to download and install this update from GitHub?")
    add_item(menu, BW_UpdateRefs, q)
    BW_UpdQuestionItem = q

    local info = UI.Item.new()
    info:SetType(UI.ItemType.Text)
    info:SetRect(-274, -68, 548, 22, 2, 2)
    info:SetFont(UI.Fonts.NormalFont)
    info:SetTextScale(0.30)
    info:SetTextOffset(0, 16)
    info:SetText("")
    add_item(menu, BW_UpdateRefs, info)
    BW_UpdInfoItem = info

    local summary = UI.Item.new()
    summary:SetType(UI.ItemType.Text)
    summary:SetRect(-274, -44, 548, 20, 2, 2)
    summary:SetFont(UI.Fonts.NormalFont)
    summary:SetTextScale(0.25)
    summary:SetTextOffset(0, 15)
    summary:SetText("")
    add_item(menu, BW_UpdateRefs, summary)
    BW_UpdSummaryItem = summary

    local url_item = UI.Item.new()
    url_item:SetType(UI.ItemType.Text)
    url_item:SetRect(-274, -22, 548, 20, 2, 2)
    url_item:SetFont(UI.Fonts.NormalFont)
    url_item:SetTextScale(0.22)
    url_item:SetTextOffset(0, 14)
    url_item:SetText("")
    add_item(menu, BW_UpdateRefs, url_item)
    BW_UpdUrlItem = url_item

    local note = UI.Item.new()
    note:SetType(UI.ItemType.Text)
    note:SetRect(-274, 4, 548, 20, 2, 2)
    note:SetFont(UI.Fonts.NormalFont)
    note:SetTextScale(0.25)
    note:SetTextOffset(0, 15)
    note:SetText("^7MW3 will close, download & install the update, and reopen in LAN mode.")
    add_item(menu, BW_UpdateRefs, note)

    local err_item = UI.Item.new()
    err_item:SetType(UI.ItemType.Text)
    err_item:SetRect(-274, 28, 548, 22, 2, 2)
    err_item:SetFont(UI.Fonts.NormalFont)
    err_item:SetTextScale(0.26)
    err_item:SetTextOffset(0, 16)
    err_item:SetText("")
    err_item:OnFrame(function(m, item)
        refresh_update_popup()
    end)
    add_item(menu, BW_UpdateRefs, err_item)
    BW_UpdErrItem = err_item

    add_button(menu, BW_UpdateRefs, -274, 62, 336, "^2DOWNLOAD & INSTALL (RELAUNCH MW3)", function(m, btn)
        if Game.GetDvarString("bw_map_data_missing") == "1" then
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
        else
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "apply"')
        end
    end)
    add_button(menu, BW_UpdateRefs, 72, 62, 202, "^7NOT NOW", function(m, btn)
        Game.CloseMenu(BW_UpdatePopupName)
    end)
    add_button(menu, BW_UpdateRefs, -274, 96, 220, "^7SKIP VERSION", function(m, btn)
        Game.SetDvar("bw_update_available", "0")
        Game.ExecuteCommand('set bw_update_available "0"; set bw_update_req "skip"')
        if BW_refresh_update_btn ~= nil then
            BW_refresh_update_btn()
        end
        Game.CloseMenu(BW_UpdatePopupName)
    end)
    add_button(menu, BW_UpdateRefs, -44, 96, 318, "^3STOP CHECKING FOR UPDATES", function(m, btn)
        Game.SetDvar("bw_update_available", "0")
        Game.ExecuteCommand('set bw_update_available "0"; set bw_update_req "disable"')
        if BW_refresh_update_btn ~= nil then
            BW_refresh_update_btn()
        end
        Game.CloseMenu(BW_UpdatePopupName)
    end)
end

function Init()
    build_status_popup()
    build_arm_error_popup()
    build_update_popup()
end
