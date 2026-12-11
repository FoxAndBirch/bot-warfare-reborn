-- Status and safety-pause popups for the local LAN dedicated bot server.
-- Polls `bw_ded_status` written by bwded.dll while starting. The broken stock
-- private-match fallback button is deliberately removed (shipped pack requires
-- the dedicated bot server).

BW_DedMenuName = "bw_ded_status"
BW_DedArmPopupName = "bw_ded_arm_error_popup"
BW_DedRefs = {}
BW_DedArmRefs = {}
BW_DedMenu = nil
BW_DedArmMenu = nil
BW_DedStatusItem = nil
BW_DedDetailItem = nil
BW_DedLastText = ""
BW_DedLastDetail = ""

local BW_INACTIVE_MSG = "Bot Server inactive - disabled in Online mode for account safety."
local BW_INACTIVE_DETAIL = "Launch in LAN mode for bots (or check plugins/bwded/arm_error.txt if Plutonium updated)."

local function add_item(menu, refs, item)
    menu:AddItem(item)
    refs[#refs + 1] = item
end

local function add_button(menu, refs, x, y, w, text, onclick)
    local item = UI.Item.new()
    item:SetRect(x, y, w, 22, 1, 1)
    item:SetType(UI.ItemType.Button)
    item:SetFont(UI.Fonts.NormalFont)
    item:SetTextScale(0.35)
    item:SetTextOffset(12, 18)
    item:SetTextInvertX(false)
    item:SetText(text)
    item:SetBackColor(0.16, 0.19, 0.18, 0.90)
    item:OnFocus(function(m, btn)
        btn:SetMaterial("navbar_selection_bar")
        Game.PlaySound("mouse_over")
    end)
    item:OnLeaveFocus(function(m, btn)
        btn:SetMaterial("")
        btn:SetBackColor(0.16, 0.19, 0.18, 0.90)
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
    menu:SetPopup(true)
    menu:OnOpen(function(m)
        BW_DedLastText = ""
        BW_DedLastDetail = ""
        refresh_status()
    end)
    menu:OnEsc(function(m)
        -- Hide popup on ESC/Alt-Tab without cancelling a booting server;
        -- clicking START GAME re-opens this popup with live status, and CANCEL stops it.
        Game.CloseMenu(BW_DedMenuName)
    end)

    local panel = UI.Item.new()
    panel:SetRect(-76, 64, 520, 168, 1, 1)
    panel:SetType(UI.ItemType.Rectangle)
    panel:SetBackColor(0.06, 0.08, 0.07, 0.92)
    add_item(menu, BW_DedRefs, panel)

    local header = UI.Item.new()
    header:SetRect(-76, 64, 520, 32, 1, 1)
    header:SetType(UI.ItemType.Rectangle)
    header:SetBackColor(0.12, 0.15, 0.13, 0.96)
    add_item(menu, BW_DedRefs, header)

    local title = UI.Item.new()
    title:SetType(UI.ItemType.Text)
    title:SetRect(-64, 68, 496, 26, 1, 1)
    title:SetFont(UI.Fonts.HudBigFont)
    title:SetTextScale(0.40)
    title:SetTextOffset(0, 22)
    title:SetText("BOT WARFARE REBORN - BOT SERVER")
    add_item(menu, BW_DedRefs, title)

    local status = UI.Item.new()
    status:SetType(UI.ItemType.Text)
    status:SetRect(-64, 108, 496, 24, 1, 1)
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
    detail:SetRect(-64, 134, 496, 20, 1, 1)
    detail:SetFont(UI.Fonts.NormalFont)
    detail:SetTextScale(0.28)
    detail:SetTextOffset(0, 16)
    detail:SetText("")
    add_item(menu, BW_DedRefs, detail)
    BW_DedDetailItem = detail

    add_button(menu, BW_DedRefs, -64, 178, 220, "CANCEL", function(m, btn)
        Game.ExecuteCommand("bw_ded_stop")
        Game.CloseMenu(BW_DedMenuName)
    end)

    BW_DedMenu = menu
end

local function build_arm_error_popup()
    local menu = UI.Menu.new(BW_DedArmPopupName)
    menu:SetPopup(true)
    menu:OnEsc(function(m)
        Game.CloseMenu(BW_DedArmPopupName)
    end)

    local panel = UI.Item.new()
    panel:SetRect(-76, 84, 520, 176, 1, 1)
    panel:SetType(UI.ItemType.Rectangle)
    panel:SetBackColor(0.06, 0.08, 0.07, 0.94)
    add_item(menu, BW_DedArmRefs, panel)

    local header = UI.Item.new()
    header:SetRect(-76, 84, 520, 32, 1, 1)
    header:SetType(UI.ItemType.Rectangle)
    header:SetBackColor(0.26, 0.20, 0.07, 0.96)
    add_item(menu, BW_DedArmRefs, header)

    local title = UI.Item.new()
    title:SetType(UI.ItemType.Text)
    title:SetRect(-64, 88, 496, 26, 1, 1)
    title:SetFont(UI.Fonts.HudBigFont)
    title:SetTextScale(0.38)
    title:SetTextOffset(0, 22)
    title:SetText("BOT SERVER INACTIVE")
    add_item(menu, BW_DedArmRefs, title)

    local msg1 = UI.Item.new()
    msg1:SetType(UI.ItemType.Text)
    msg1:SetRect(-64, 128, 496, 22, 1, 1)
    msg1:SetFont(UI.Fonts.NormalFont)
    msg1:SetTextScale(0.32)
    msg1:SetTextOffset(0, 18)
    msg1:SetText("^3" .. BW_INACTIVE_MSG)
    add_item(menu, BW_DedArmRefs, msg1)

    local msg2 = UI.Item.new()
    msg2:SetType(UI.ItemType.Text)
    msg2:SetRect(-64, 152, 496, 22, 1, 1)
    msg2:SetFont(UI.Fonts.NormalFont)
    msg2:SetTextScale(0.28)
    msg2:SetTextOffset(0, 18)
    msg2:SetText("^7" .. BW_INACTIVE_DETAIL)
    add_item(menu, BW_DedArmRefs, msg2)

    add_button(menu, BW_DedArmRefs, -64, 214, 180, "OK", function(m, btn)
        Game.CloseMenu(BW_DedArmPopupName)
    end)

    BW_DedArmMenu = menu
end

function Init()
    build_status_popup()
    build_arm_error_popup()
end
