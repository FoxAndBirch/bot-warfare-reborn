-- Bot Warfare Reborn: private-lobby settings menu.
--
-- Two-column MW3-style screen with left navigation sidebar, aligned right-pane
-- < Value > steppers & ON/OFF pills, 1-click presets, reset to defaults, and a
-- live bottom info bar that updates on focus.
--
-- The generated schema lives in this same file because Plutonium isolates
-- loose Lua sources. tools/botmenu.py owns only the marked block below.

-- BOTMENU GENERATED SETTINGS BEGIN
BW_Settings = {
    { category = "Lobby & Bots", dvar = "bots_manage_fill_mode", label = "Fill behavior: ", default = "0", values = { "0", "1", "4" }, editable = true, source_line = 214 },
    { category = "Lobby & Bots", dvar = "bots_manage_fill", label = "Bot fill amount: ", default = "0", values = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18" }, editable = true, source_line = 217 },
    { category = "Lobby & Bots", dvar = "bots_manage_fill_kick", label = "Auto-kick extra bots: ", default = "false", values = { "0", "1" }, editable = true, source_line = 220 },
    { category = "Lobby & Bots", dvar = "bots_manage_fill_spec", label = "Count spectators for fill: ", default = "true", values = { "0", "1" }, editable = true, source_line = 222 },
    { category = "Lobby & Bots", dvar = "bots_wait_human_start", label = "Wait for you before start: ", default = "-1", values = { "-1", "1", "0" }, editable = true, source_line = 224 },
    { category = "Lobby & Bots", dvar = "bots_match_start_time", label = "Match start countdown: ", default = "-1", values = { "-1", "0", "3", "5", "10", "15" }, editable = true, source_line = 227 },
    { category = "Lobby & Bots", dvar = "bots_personality_force", label = "Selected personality: ", default = "rusher", values = { "rusher", "camper", "sniper", "quickscoper", "demolitionist", "rambo", "sweat", "bot", "teamplayer", "coward", "loudmouth", "streamer", "gremlin", "rifleman", "lurker", "pointman", "heavy", "marksman", "rat", "femboy" }, editable = true, source_line = 237 },
    { category = "Teams & Difficulty", dvar = "bots_team", label = "Bot team: ", default = "autoassign", values = { "allies", "axis", "custom", "autoassign" }, editable = true, source_line = 244 },
    { category = "Teams & Difficulty", dvar = "bots_team_amount", label = "Bots assigned to Axis: ", default = "0", values = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17" }, editable = true, source_line = 246 },
    { category = "Teams & Difficulty", dvar = "bots_team_force", label = "Force bots onto team: ", default = "false", values = { "0", "1" }, editable = true, source_line = 249 },
    { category = "Teams & Difficulty", dvar = "bots_team_mode", label = "Team count mode: ", default = "0", values = { "0", "1" }, editable = true, source_line = 251 },
    { category = "Teams & Difficulty", dvar = "bots_team_human_bias", label = "Extra bot favors fewer humans: ", default = "true", values = { "0", "1" }, editable = true, source_line = 253 },
    { category = "Teams & Difficulty", dvar = "bots_skill", label = "Difficulty: ", default = "regular", values = { "mixed", "rookie", "casual", "regular", "veteran", "elite", "legend", "unc", "unfair", "aim_only" }, editable = true, source_line = 255 },
    { category = "Teams & Difficulty", dvar = "bots_skill_own_team", label = "Own-Team Level: ", default = "same", values = { "same", "mixed", "rookie", "casual", "regular", "veteran", "elite", "legend", "unc", "unfair", "aim_only" }, editable = true, source_line = 258 },
    { category = "Teams & Difficulty", dvar = "bots_loadout_rank", label = "Bot Ranks: ", default = "-3", values = { "-3", "-2", "-1", "0" }, editable = true, source_line = 261 },
    { category = "Teams & Difficulty", dvar = "bots_loadout_prestige", label = "Bot Prestige: ", default = "-2", values = { "-2", "-1", "0", "5", "10", "15", "20" }, editable = true, source_line = 277 },
    { category = "Teams & Difficulty", dvar = "bots_skill_unc_cameo", label = "Unc cameo in Mixed %: ", default = "50", values = { "0", "25", "50", "75", "100" }, editable = true, source_line = 280 },
    { category = "Loadouts & Grenades", dvar = "bots_loadout_riot_shields", label = "Riot shields: ", default = "true", values = { "0", "1" }, editable = true, source_line = 286 },
    { category = "Loadouts & Grenades", dvar = "bots_loadout_offensive_launchers", label = "Offensive launchers: ", default = "true", values = { "0", "1" }, editable = true, source_line = 288 },
    { category = "Loadouts & Grenades", dvar = "bots_loadout_weapon_tubes", label = "Underbarrel grenade launchers: ", default = "true", values = { "0", "1" }, editable = true, source_line = 290 },
    { category = "Loadouts & Grenades", dvar = "bots_launcher_tempo", label = "Rocket & GL usage: ", default = "2", values = { "0", "1", "2", "3" }, editable = true, source_line = 292 },
    { category = "Loadouts & Grenades", dvar = "bots_loadout_stealth_perks", label = "Stealth perks: ", default = "true", values = { "0", "1" }, editable = true, source_line = 295 },
    { category = "Loadouts & Grenades", dvar = "bots_loadout_deathstreaks", label = "Deathstreaks: ", default = "1", values = { "0", "1", "2" }, editable = true, source_line = 297 },
    { category = "Loadouts & Grenades", dvar = "bots_loadout_alt_streaks", label = "Support & Specialist packages: ", default = "true", values = { "0", "1" }, editable = true, source_line = 300 },
    { category = "Loadouts & Grenades", dvar = "bots_class_change", label = "Bots change class to counter you: ", default = "1", values = { "0", "1" }, editable = true, source_line = 302 },
    { category = "Loadouts & Grenades", dvar = "bots_social_counter_deaths", label = "Deaths at one range before shift: ", default = "6", values = { "2", "3", "4", "5", "6", "7", "8", "9", "10" }, editable = true, source_line = 304 },
    { category = "Loadouts & Grenades", dvar = "bots_play_nade", label = "Bots throw grenades: ", default = "true", values = { "0", "1" }, editable = true, source_line = 306 },
    { category = "Loadouts & Grenades", dvar = "bots_nade_tempo", label = "Grenade frequency: ", default = "1", values = { "0", "1", "2" }, editable = true, source_line = 308 },
    { category = "Loadouts & Grenades", dvar = "bots_loadout_mines", label = "Mines & C4: ", default = "true", values = { "0", "1" }, editable = true, source_line = 311 },
    { category = "Loadouts & Grenades", dvar = "bots_mine_tempo", label = "Mines & C4 usage: ", default = "2", values = { "0", "1", "2", "3" }, editable = true, source_line = 313 },
    { category = "Loadouts & Grenades", dvar = "bots_play_knife", label = "Bots melee / knife: ", default = "true", values = { "0", "1" }, editable = true, source_line = 316 },
    { category = "Killstreaks & Sky", dvar = "bots_play_killstreak", label = "Bots use killstreaks: ", default = "true", values = { "0", "1" }, editable = true, source_line = 322 },
    { category = "Killstreaks & Sky", dvar = "bots_play_take_carepackages", label = "Bots take care packages: ", default = "true", values = { "0", "1" }, editable = true, source_line = 324 },
    { category = "Killstreaks & Sky", dvar = "bots_play_target_other", label = "Bots shoot streaks & equipment: ", default = "true", values = { "0", "1" }, editable = true, source_line = 326 },
    { category = "Killstreaks & Sky", dvar = "bots_rides", label = "Bots fly Predator, AC-130, Reaper: ", default = "1", values = { "0", "1" }, editable = true, source_line = 328 },
    { category = "Killstreaks & Sky", dvar = "bots_sky_shadow", label = "Sky shadow cover & AA awareness: ", default = "1", values = { "0", "1" }, editable = true, source_line = 330 },
    { category = "Killstreaks & Sky", dvar = "bots_sky_guns", label = "Anti-air response: ", default = "2", values = { "1", "2", "0" }, editable = true, source_line = 332 },
    { category = "Killstreaks & Sky", dvar = "bots_ks_aa_share", label = "Permanent anti-air carriers %: ", default = "25", values = { "25", "50", "75", "100", "0" }, editable = true, source_line = 335 },
    { category = "Personalities & Chat", dvar = "bots_personality", label = "Personalities: ", default = "1", values = { "0", "1", "2" }, editable = true, source_line = 341 },
    { category = "Personalities & Chat", dvar = "bots_personality_names", label = "Names pick personalities: ", default = "1", values = { "0", "1" }, editable = true, source_line = 344 },
    { category = "Personalities & Chat", dvar = "bots_brain_chemistry", label = "Lobby chemistry: ", default = "-1", values = { "-1", "0", "1", "2", "3", "4" }, editable = true, source_line = 346 },
    { category = "Personalities & Chat", dvar = "bots_personality_streamer", label = "Matches with a Streamer %: ", default = "50", values = { "0", "25", "50", "75", "100" }, editable = true, source_line = 349 },
    { category = "Personalities & Chat", dvar = "bots_personality_femboy", label = "Matches with a Femboy %: ", default = "10", values = { "0", "10", "25", "50", "100" }, editable = true, source_line = 351 },
    { category = "Personalities & Chat", dvar = "bots_personality_actualbot", label = "Matches with an Actual Bot %: ", default = "50", values = { "0", "25", "50", "75", "100" }, editable = true, source_line = 353 },
    { category = "Personalities & Chat", dvar = "bots_banter", label = "Personality trash talk: ", default = "true", values = { "0", "1" }, editable = true, source_line = 355 },
    { category = "Personalities & Chat", dvar = "bots_main_chat", label = "How much bots talk (x): ", default = "1.0", values = { "0.5", "1.0", "2.0", "4.0", "0.0" }, editable = true, source_line = 357 },
    { category = "Personalities & Chat", dvar = "bots_banter_global_cooldown", label = "Quiet time between messages (s): ", default = "2", values = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10" }, editable = true, source_line = 359 },
    { category = "Personalities & Chat", dvar = "bots_banter_reply", label = "Bots reply to your chat: ", default = "true", values = { "0", "1" }, editable = true, source_line = 361 },
    { category = "Personalities & Chat", dvar = "bots_banter_reply_chance", label = "Reply chance %: ", default = "95", values = { "0", "20", "40", "60", "80", "95", "100" }, editable = true, source_line = 363 },
    { category = "Personalities & Chat", dvar = "bots_banter_crossfire", label = "Bots answer each other: ", default = "true", values = { "0", "1" }, editable = true, source_line = 365 },
    { category = "Personalities & Chat", dvar = "bots_banter_crossfire_chance", label = "Crossfire answer chance %: ", default = "18", values = { "0", "10", "18", "20", "28", "30", "38", "40", "48", "50", "58", "60" }, editable = true, source_line = 367 },
    { category = "Living Bots & Squads", dvar = "bots_living_rework", label = "Living Bots (grudges, moods, banter): ", default = "1", values = { "0", "1" }, editable = true, source_line = 377 },
    { category = "Living Bots & Squads", dvar = "bots_antics", label = "All antics: ", default = "true", values = { "0", "1" }, editable = true, source_line = 379 },
    { category = "Living Bots & Squads", dvar = "bots_antics_tbag", label = "Teabagging: ", default = "true", values = { "0", "1" }, editable = true, source_line = 381 },
    { category = "Living Bots & Squads", dvar = "bots_antics_grudge", label = "Grudges and nemeses: ", default = "true", values = { "0", "1" }, editable = true, source_line = 383 },
    { category = "Living Bots & Squads", dvar = "bots_antics_grudge_max", label = "Max bots hunting one player: ", default = "1", values = { "1", "2", "3" }, editable = true, source_line = 385 },
    { category = "Living Bots & Squads", dvar = "bots_antics_envy", label = "Copycat weapon envy: ", default = "false", values = { "0", "1" }, editable = true, source_line = 387 },
    { category = "Living Bots & Squads", dvar = "bots_antics_envy_deaths", label = "Deaths before copying your gun: ", default = "3", values = { "1", "2", "3", "4", "5", "6" }, editable = true, source_line = 389 },
    { category = "Living Bots & Squads", dvar = "bots_social", label = "All squad & rival behaviour: ", default = "1", values = { "0", "1" }, editable = true, source_line = 391 },
    { category = "Living Bots & Squads", dvar = "bots_buddy_pairs", label = "Buddy pairs: ", default = "true", values = { "0", "1" }, editable = true, source_line = 393 },
    { category = "Living Bots & Squads", dvar = "bots_buddy_human", label = "Bots pair with you (wingman): ", default = "true", values = { "0", "1" }, editable = true, source_line = 395 },
    { category = "Living Bots & Squads", dvar = "bots_social_hunt", label = "Gang up on a killstreak: ", default = "true", values = { "0", "1" }, editable = true, source_line = 397 },
    { category = "Living Bots & Squads", dvar = "bots_social_hunt_streak", label = "Killstreak that starts hunt: ", default = "5", values = { "3", "4", "5", "6", "7", "8", "9", "10" }, editable = true, source_line = 399 },
    { category = "Living Bots & Squads", dvar = "bots_social_hunt_bots", label = "Bots that join the hunt: ", default = "2", values = { "1", "2", "3" }, editable = true, source_line = 401 },
    { category = "Living Bots & Squads", dvar = "bots_route_spread", label = "Route & flank spread %: ", default = "50", values = { "0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100" }, editable = true, source_line = 403 },
    { category = "Living Bots & Squads", dvar = "bots_pre_ads_move", label = "Moving Pre-ADS: ", default = "2", values = { "0", "1", "2", "3" }, editable = true, source_line = 405 },
    { category = "Senses & Movement", dvar = "bots_senses", label = "Hearing and suppression: ", default = "true", values = { "0", "1" }, editable = true, source_line = 412 },
    { category = "Senses & Movement", dvar = "bots_hearing_v2", label = "Directional 3D hearing: ", default = "1", values = { "0", "1" }, editable = true, source_line = 414 },
    { category = "Senses & Movement", dvar = "bots_quiet_approach", label = "Quiet corner approaches: ", default = "1", values = { "0", "1" }, editable = true, source_line = 416 },
    { category = "Senses & Movement", dvar = "bots_senses_steps_level", label = "Footstep hearing threshold: ", default = "100", values = { "25", "50", "75", "100", "125", "150", "175", "200" }, editable = true, source_line = 418 },
    { category = "Senses & Movement", dvar = "bots_senses_steps_quiet", label = "Dead Silence footstep volume %: ", default = "50", values = { "0", "25", "50", "75", "100" }, editable = true, source_line = 420 },
    { category = "Senses & Movement", dvar = "bots_senses_steps_mask", label = "Nearby gunfire masking %: ", default = "200", values = { "100", "150", "200", "250", "300", "350", "400" }, editable = true, source_line = 422 },
    { category = "Senses & Movement", dvar = "bots_senses_steps_mask_ms", label = "Gunfire masks footsteps (ms): ", default = "300", values = { "0", "100", "200", "300", "400", "500", "600", "700", "800", "900", "1000" }, editable = true, source_line = 424 },
    { category = "Senses & Movement", dvar = "bots_senses_gunfire", label = "Gunshot hearing radius: ", default = "2200", values = { "400", "800", "1200", "1600", "2000", "2200", "2400", "2600", "2800", "3000", "3200", "3400", "3600", "3800", "4000" }, editable = true, source_line = 426 },
    { category = "Senses & Movement", dvar = "bots_senses_silenced", label = "Silenced gunshot radius: ", default = "800", values = { "0", "200", "400", "600", "800", "1000", "1200", "1400", "1600", "1800" }, editable = true, source_line = 428 },
    { category = "Senses & Movement", dvar = "bots_senses_nearmiss", label = "Near-miss snap radius: ", default = "250", values = { "0", "50", "100", "150", "200", "250", "300", "350" }, editable = true, source_line = 430 },
    { category = "Senses & Movement", dvar = "bots_smoke_pb_dist", label = "Smoke point-blank sight: ", default = "100", values = { "0", "60", "80", "100", "120" }, editable = true, source_line = 432 },
    { category = "Senses & Movement", dvar = "bots_prone_use", label = "Bot prone use: ", default = "2", values = { "0", "1", "2", "3" }, editable = true, source_line = 434 },
    { category = "Senses & Movement", dvar = "bots_jumpshot_use", label = "Jump-shots & jump-clearing: ", default = "2", values = { "0", "1", "2", "3" }, editable = true, source_line = 437 },
    { category = "Senses & Movement", dvar = "bots_crouch_weave", label = "Combat duck & weave: ", default = "2", values = { "0", "1", "2", "3" }, editable = true, source_line = 440 },
    { category = "Senses & Movement", dvar = "bots_hold_patience", label = "Angle holding & patience: ", default = "2", values = { "0", "1", "2", "3" }, editable = true, source_line = 443 },
}
-- BOTMENU GENERATED SETTINGS END

BW_MenuName = "bots_warfare"
BW_ArmErrorPopupName = "bw_ded_arm_error_popup"
BW_Menus = {}
BW_MenuItems = {}
BW_RootBuilt = false
BW_MaxRows = 15
BW_ActiveTab = "quick"
BW_ActiveRows = {}
BW_RowSlots = {}
BW_SidebarButtons = {}
BW_HeaderSubItem = nil
BW_HeaderVerItem = nil
BW_HeaderUpdateBtn = nil
BW_UpdateCheckPending = false
BW_SafetyBannerBg = nil
BW_SafetyBannerText = nil
BW_SafetyLastArmed = nil
BW_InfoTitleItem = nil
BW_InfoDescItem = nil
BW_InfoDesc2Item = nil

BW_SettingsByDvar = {}
BW_LocalValues = {}
BW_CustomMaps = {}
BW_CustomMapSet = {}
BW_CustomMapLabels = {}
BW_LastUiMapname = nil

-- Clean human-readable display names for enum/choice dvars.
BW_ValueNames = {
    bots_manage_fill_mode = {
        ["0"] = "Total Players",
        ["1"] = "Fixed Bots",
        ["4"] = "Balance Humans",
    },
    bots_team = {
        autoassign = "Auto-Assign",
        allies = "Allies",
        axis = "Axis",
        custom = "Custom Split",
    },
    bots_team_mode = {
        ["0"] = "Everyone",
        ["1"] = "Bots Only",
    },
    bots_skill = {
        mixed = "Mixed",
        rookie = "Rookie",
        casual = "Casual",
        regular = "Regular",
        veteran = "Veteran",
        elite = "Elite",
        legend = "Legend",
        unc = "Unc",
        unfair = "Unfair",
        aim_only = "Perfect Aim No Brain",
        ["0"] = "Mixed",
        ["1"] = "Casual",
        ["2"] = "Regular",
        ["3"] = "Veteran",
        ["4"] = "Unfair",
        easiest = "Rookie",
        easy = "Casual",
        medium = "Regular",
        hard = "Veteran",
        hardest = "Legend",
    },
    bots_skill_own_team = {
        same = "Same",
        mixed = "Mixed",
        rookie = "Rookie",
        casual = "Casual",
        regular = "Regular",
        veteran = "Veteran",
        elite = "Elite",
        legend = "Legend",
        unc = "Unc",
        unfair = "Unfair",
        aim_only = "Perfect Aim No Brain",
        ["0"] = "Mixed",
        ["1"] = "Casual",
        ["2"] = "Regular",
        ["3"] = "Veteran",
        ["4"] = "Unfair",
        easiest = "Rookie",
        easy = "Casual",
        medium = "Regular",
        hard = "Veteran",
        hardest = "Legend",
    },
    bots_loadout_rank = {
        ["-3"] = "Match Difficulty",
        ["-2"] = "Random High",
        ["-1"] = "Match Player",
        ["0"] = "Random Wide",
    },
    bots_loadout_prestige = {
        ["-2"] = "Match Rank / Auto",
        ["-1"] = "Match You",
        ["0"] = "None (0)",
        ["5"] = "P5",
        ["10"] = "P10",
        ["15"] = "P15",
        ["20"] = "Max (20)",
    },
    bots_wait_human_start = {
        ["-1"] = "Auto (LAN)",
        ["1"] = "Always",
        ["0"] = "Off",
    },
    bots_match_start_time = {
        ["-1"] = "Game Default",
        ["0"] = "Skip (0s)",
        ["3"] = "3s",
        ["5"] = "5s",
        ["10"] = "10s",
        ["15"] = "15s",
    },
    bots_loadout_deathstreaks = {
        ["0"] = "Off",
        ["1"] = "All",
        ["2"] = "No Cheese",
    },
    bots_nade_tempo = {
        ["0"] = "Off",
        ["1"] = "Moderate",
        ["2"] = "Chaotic",
    },
    bots_launcher_tempo = {
        ["0"] = "Off",
        ["1"] = "Low",
        ["2"] = "Normal",
        ["3"] = "Heavy",
    },
    bots_mine_tempo = {
        ["0"] = "Off",
        ["1"] = "Low",
        ["2"] = "Normal",
        ["3"] = "Heavy",
    },
    bots_sky_guns = {
        ["0"] = "Off",
        ["1"] = "LMGs",
        ["2"] = "Sky Class",
    },
    bots_personality = {
        ["0"] = "Off (Stock)",
        ["1"] = "Random",
        ["2"] = "All Same",
    },
    bots_brain_chemistry = {
        ["-1"] = "Auto",
        ["0"] = "Balanced",
        ["1"] = "Turf-War Blitz",
        ["2"] = "Tactical Crossfire",
        ["3"] = "Powder-Keg Chaos",
        ["4"] = "Siege Clash",
    },
    bots_main_chat = {
        ["0.0"] = "Muted",
        ["0.5"] = "Quiet (0.5x)",
        ["1.0"] = "Normal (1x)",
        ["2.0"] = "Chatty (2x)",
        ["4.0"] = "Non-Stop (4x)",
    },
    bots_personality_force = {
        rusher = "Rusher",
        camper = "Camper",
        sniper = "Sniper",
        quickscoper = "Quickscoper",
        demolitionist = "Demolitionist",
        rambo = "Rambo",
        sweat = "Sweat",
        bot = "Standard Bot",
        teamplayer = "Team Player",
        coward = "Coward",
        loudmouth = "Loudmouth",
        streamer = "Streamer",
        gremlin = "Gremlin",
        rifleman = "Rifleman",
        lurker = "Lurker",
        pointman = "Pointman",
        heavy = "Heavy",
        marksman = "Marksman",
        rat = "Rat",
        femboy = "Femboy",
    },
    bots_senses_nearmiss = {
        ["0"] = "Off",
    },
    bots_smoke_pb_dist = {
        ["0"] = "Off",
    },
    bots_prone_use = {
        ["0"] = "Off",
        ["1"] = "Low",
        ["2"] = "Normal",
        ["3"] = "High",
    },
    bots_jumpshot_use = {
        ["0"] = "Off",
        ["1"] = "Low",
        ["2"] = "Normal",
        ["3"] = "High",
    },
    bots_crouch_weave = {
        ["0"] = "Off",
        ["1"] = "Low",
        ["2"] = "Normal",
        ["3"] = "High",
    },
    bots_hold_patience = {
        ["0"] = "Off",
        ["1"] = "Short",
        ["2"] = "Normal",
        ["3"] = "Patient",
    },
    bots_pre_ads_move = {
        ["0"] = "Off",
        ["1"] = "Corners",
        ["2"] = "Normal",
        ["3"] = "High",
    },
}

-- Numeric unit suffixes for clean display in < Value > steppers.
BW_ValueUnits = {
    bots_ks_aa_share = "%",
    bots_skill_unc_cameo = "%",
    bots_personality_streamer = "%",
    bots_personality_femboy = "%",
    bots_personality_actualbot = "%",
    bots_banter_reply_chance = "%",
    bots_banter_crossfire_chance = "%",
    bots_route_spread = "%",
    bots_senses_steps_quiet = "%",
    bots_senses_steps_mask = "%",
    bots_banter_global_cooldown = "s",
    bots_senses_steps_mask_ms = " ms",
    bots_senses_gunfire = " u",
    bots_senses_silenced = " u",
    bots_senses_nearmiss = " u",
    bots_smoke_pb_dist = " u",
}

-- Plain-English descriptions shown in the bottom info bar on hover (1-2 lines).
BW_Descriptions = {
    bw_ded_enable = {
        "Launch a local LAN dedicated server automatically when you press START GAME.",
        "Required for full native bot navigation, smart tactics, and 3 ms tick rate.",
    },
    bw_custom_map = {
        "Override the Private Match lobby map with a custom map installed in usermaps/.",
        "Survives Game Setup mode/recipe edits; resets if you change the stock map.",
    },
    bw_ded_random_names = {
        "Generate fresh random bot handles each match (blending in your bots.txt list).",
        "Turn OFF to use ONLY names from storage/iw5/bots.txt (saved across restarts).",
    },
    bw_lobby_show_archetype = {
        "Show each bot's rolled personality archetype on the lobby hover player card.",
        "OFF by default to keep bots' playstyles a surprise until you meet them in-match.",
    },
    bw_lobby_show_chemistry = {
        "Show the rolled Upcoming Lobby Chemistry banner beneath the lobby map preview.",
        "OFF by default; turn ON to preview whether the next match is Blitz, Tactical, or Siege.",
    },
    bw_ded_playtest = {
        "Record playtest diagnostics and enable !bug <note> in chat to bookmark issues.",
        "Packs <10 MB report ZIPs into %LOCALAPPDATA%/BotWarfareReborn/reports/ on match end.",
    },
    bots_manage_fill_mode = {
        "Choose how Bot Fill Amount counts players: fill up to a total lobby size,",
        "keep a fixed number of bots, or balance unequal human teams.",
    },
    bots_manage_fill = {
        "Target number of players or bots to maintain in the match (0 disables auto-fill).",
        "Recommended: 12 for classic 6v6, or 18 for full 18-player 9v9 chaos.",
    },
    bots_manage_fill_kick = {
        "Automatically kick extra bots if players join and push the lobby over the fill target.",
        "Turn OFF to keep spawned bots in the match even when new players join.",
    },
    bots_manage_fill_spec = {
        "Include spectators when calculating how many players are already in the lobby.",
        "Turn OFF if you want bots to ignore spectating players when filling teams.",
    },
    bots_wait_human_start = {
        "Hold prematch until you load in and spawn or pick Spectator (applies next map).",
        "Auto waits on LAN sessions; set Off to let bots start the match immediately.",
    },
    bots_match_start_time = {
        "Override the pre-match countdown length once players are ready (applies next map).",
        "Game Default uses MW3's standard timer; Skip (0s) jumps straight into action.",
    },
    bots_personality_force = {
        "Archetype used when Personalities is set to All Same, or when adding a specific bot",
        "from the in-game host menu.",
    },
    bots_team = {
        "Default team assignment for bots: Auto-Assign balances teams, Allies or Axis stacks",
        "one side, and Custom Split uses the Bots Assigned to Axis count.",
    },
    bots_team_amount = {
        "Number of bots to place on the Axis team when Bot Team is set to Custom Split.",
        "Remaining bots are placed on Allies automatically.",
    },
    bots_team_force = {
        "Force bots to stay on their assigned team even when teams look unbalanced.",
        "Useful for humans-vs-bots co-op setups.",
    },
    bots_team_mode = {
        "Choose whether Custom Split counts everyone on a team or only bots.",
        "Set to Bots Only for fixed bot headcounts regardless of human players.",
    },
    bots_team_human_bias = {
        "When total bots are odd, give the extra bot to the team with fewer human players.",
        "Keeps mixed human-and-bot matches fairer.",
    },
    bots_skill = {
        "Global bot skill: Mixed, Rookie through Legend, Unc (calm older player), Unfair, or Aim Only.",
        "Controls reaction timing, aim, burst habits, map sense, utility, and cover play.",
    },
    bots_skill_own_team = {
        "Override difficulty for bots on your team (Same matches global Difficulty).",
        "Auto-ignored in FFA / Gun Game / OIC; in Infected, infected bots follow enemy level.",
    },
    bots_loadout_rank = {
        "How bot levels (1-80) and prestige emblems are assigned on the scoreboard.",
        "Match Difficulty scales badges to each bot's tier (Rookie 1-18 up to Legend P10-15).",
    },
    bots_loadout_prestige = {
        "Override bot prestige emblems independently of level (applies to new bots / next map).",
        "Match Rank / Auto follows each bot's difficulty bracket; Match You copies your prestige.",
    },
    bots_skill_unc_cameo = {
        "Chance a Mixed-difficulty match includes up to 2 calm, methodical Unc cameos (applies next map).",
        "Set 0% for pure 6-tier ladder rolls, or 100% to allow Unc cameos every Mixed match.",
    },
    bots_loadout_riot_shields = {
        "Allow bots to equip Riot Shields in their generated classes.",
        "Turn OFF for pure gunplay lobbies without shield users.",
    },
    bots_loadout_offensive_launchers = {
        "Allow bots to carry RPGs, SMAWs, M320s, XM25s, and Javelins in generated classes.",
        "Stinger anti-air launchers are controlled separately under Killstreaks.",
    },
    bots_loadout_weapon_tubes = {
        "Allow bots to equip underbarrel M203 / GP-25 grenade launchers on rifles.",
        "Turn OFF for cleaner gunfights without noob-tube spam.",
    },
    bots_loadout_stealth_perks = {
        "Allow bots to run Blind Eye, Assassin, and Dead Silence in stealth classes.",
        "Turn OFF if you want all bots visible to UAVs and streaks.",
    },
    bots_loadout_deathstreaks = {
        "Control MW3 bot deathstreaks: Off disables all, All allows every stock deathstreak,",
        "and No Cheese bans Final Stand, Martyrdom, and Dead Man's Hand (keeps Juiced/Revenge/Hollow Points).",
    },
    bots_loadout_mines = {
        "Allow bots to equip Claymores, Bouncing Betties, and C4 on ordinary classes.",
        "Turn OFF to swap them to Frags (Infected survivor presets stay untouched).",
    },
    bots_play_knife = {
        "Allow bots to melee / panic-knife enemies in close quarters.",
        "Turn OFF if you want bots to rely strictly on guns up close.",
    },
    bots_loadout_alt_streaks = {
        "Allow bots to pick Support and Specialist strike packages in addition to Assault.",
        "Adds variety with UAVs, Ballistic Vests, EMPs, and perk-chaining rushers.",
    },
    bots_class_change = {
        "Let bots adapt their class mid-match after dying repeatedly at the same range.",
        "For example, switching to a sniper or shotgun to counter how you play.",
    },
    bots_social_counter_deaths = {
        "How many times a bot dies at the same engagement range before adapting its class.",
        "Lower values make bots counter-pick faster.",
    },
    bots_play_nade = {
        "Master switch for bot grenades, flashbangs, concussions, and tactical equipment.",
        "Turn OFF for pure weapons-only matches.",
    },
    bots_nade_tempo = {
        "Controls how frequently bots throw lethal and tactical grenades in combat.",
        "Moderate keeps utility realistic; Chaotic cranks up grenade pressure.",
    },
    bots_launcher_tempo = {
        "Controls how often bots draw and fire RPGs, SMAWs, M320s, XM25s, and underbarrel GLs.",
        "Off disables anti-player launcher fire; Masterkey shotguns and Stinger AA stay untouched.",
    },
    bots_mine_tempo = {
        "Controls how actively bots plant Claymores and Betties and throw or detonate C4.",
        "Off disables mines & C4 without affecting Trophy, Radar, Scrambler, or Tactical Insertion.",
    },
    bots_play_killstreak = {
        "Allow bots to call in earned Assault and Support killstreaks.",
        "Turn OFF for barebones gunplay without streaks.",
    },
    bots_play_take_carepackages = {
        "Allow bots to secure friendly care packages and steal unguarded enemy drops.",
        "Bots still check for danger before capturing.",
    },
    bots_play_target_other = {
        "Allow bots to shoot down enemy air support and destroy claymores, SAMs, and turrets.",
        "Turn OFF if you want your streaks and equipment left untouched.",
    },
    bots_rides = {
        "Allow bots to pilot remote streaks like Predator Missiles, Reapers, and AC-130s.",
        "Turn OFF to limit bots to autonomous AI streaks.",
    },
    bots_sky_shadow = {
        "Bots take cover indoors and use roof shadows when enemy air support is overhead.",
        "Prevents bots from feeding kills to AC-130s, Choppers, and Reapers.",
    },
    bots_sky_guns = {
        "How bots fight back against enemy helicopters and gunships: Off, LMG fire,",
        "or dedicated anti-air Sky Class launchers.",
    },
    bots_ks_aa_share = {
        "Percentage of bots carrying permanent anti-air launchers in their secondary slot.",
        "Higher values clear enemy UAVs and choppers much faster.",
    },
    bots_personality = {
        "Controls bot playstyles and chat archetypes: Random gives each bot its own identity,",
        "All Same uses Selected Personality, and Off runs uniform stock-style bots.",
    },
    bots_personality_names = {
        "Match each bot's personality archetype to its gamertag (e.g. Rushers, Snipers, Campers).",
        "Turn OFF for completely random name-to-archetype pairings.",
    },
    bots_brain_chemistry = {
        "Sets the overall pacing and tactical mood of the lobby (applies next map).",
        "Auto rolls a fresh chemistry each match: Balanced, Blitz, Crossfire, Chaos, or Siege.",
    },
    bots_personality_streamer = {
        "Chance that a match includes a Streamer personality bot (applies next map).",
        "Set to 0% to disable Streamer spawns.",
    },
    bots_personality_femboy = {
        "Chance that a match includes a Femboy personality bot (applies next map).",
        "Default 10% keeps it an occasional fun cameo; set 0% to turn off completely.",
    },
    bots_personality_actualbot = {
        "Chance that a match includes an Actual Bot personality cameo (applies next map).",
        "Set to 0% to disable Actual Bot spawns, or 100% for every match.",
    },
    bots_banter = {
        "Enable in-game personality trash talk, callouts, and kill reactions in chat.",
        "Turn OFF for silent matches with no bot chat messages.",
    },
    bots_main_chat = {
        "Overall multiplier for how often bots send chat messages during a match.",
        "Set to Muted (0x) to silence bot chat without changing other banter flags.",
    },
    bots_banter_global_cooldown = {
        "Minimum quiet time in seconds between any two bot chat messages across the lobby.",
        "Raise this if chat scrolls too fast in 18-player matches.",
    },
    bots_banter_reply = {
        "Allow bots to read and reply directly to messages you type in game chat.",
        "Bots respond in character based on their personality.",
    },
    bots_banter_reply_chance = {
        "Percentage chance that a bot replies when you send a message in chat.",
        "Higher values make bots respond almost every time you talk.",
    },
    bots_banter_crossfire = {
        "Allow bots to banter back and forth with each other after kills and streaks.",
        "Makes the lobby feel like an active public match.",
    },
    bots_banter_crossfire_chance = {
        "Percentage chance that another bot chimes in after a bot sends a banter line.",
        "Lower values keep crossfire occasional and punchy.",
    },
    bots_living_rework = {
        "Master switch for Living Bots: dynamic moods, grudges, momentum, and lively banter.",
        "Turn OFF for simpler classic bot behavior.",
    },
    bots_antics = {
        "Master switch for playful bot antics such as teabagging, grudges, and weapon envy.",
        "Turn OFF for strictly businesslike bots.",
    },
    bots_antics_tbag = {
        "Allow cocky bot personalities to occasionally teabag after winning a duel.",
        "Only affects personalities inclined to taunt.",
    },
    bots_antics_grudge = {
        "Bots remember players who repeatedly kill them and form temporary rivalries.",
        "Rivals prioritize hunting down their nemesis.",
    },
    bots_antics_grudge_max = {
        "Maximum number of enemy bots that can simultaneously hold a grudge against one player.",
        "Keeps rivalries fun without the whole team tunneling you.",
    },
    bots_antics_envy = {
        "When ON, bots who keep dying to your weapon may copy your gun on their next spawn.",
        "OFF by default so bots stick to their own archetypes.",
    },
    bots_antics_envy_deaths = {
        "How many deaths to your gun before a bot copies it (when Copycat Weapon Envy is ON).",
        "Lower values trigger copycat spawns sooner.",
    },
    bots_social = {
        "Master switch for squad teamwork, buddy pairs, and coordinated streak hunts.",
        "Turn OFF to make every bot play solo.",
    },
    bots_buddy_pairs = {
        "Pair friendly bots together so they push lanes, watch flanks, and trade kills.",
        "Creates much more believable team movement.",
    },
    bots_buddy_human = {
        "Allow a friendly bot to act as your personal wingman and cover your pushes.",
        "Turn OFF if you prefer roaming completely solo.",
    },
    bots_social_hunt = {
        "Enemy bots coordinate to hunt down players on a hot killstreak.",
        "Adds tension when you get close to big streaks.",
    },
    bots_social_hunt_streak = {
        "Killstreak count that triggers enemy bots to organize a hunt against the streak holder.",
        "Default 5 kicks in right as players reach mid-tier streaks.",
    },
    bots_social_hunt_bots = {
        "Maximum number of enemy bots that break off to hunt a streaking player at once.",
        "Higher values send a heavier squad after you.",
    },
    bots_route_spread = {
        "How wide teams fan out across outer lanes and flank routes (0% direct, 50% default, 100% wide).",
        "Raise to 70%-100% in big lobbies for wider flanks; bomb defuses still rush directly.",
    },
    bots_senses = {
        "Master switch for bot hearing (footsteps, gunfire) and near-miss combat awareness.",
        "Turn OFF if you want bots relying strictly on line of sight.",
    },
    bots_hearing_v2 = {
        "Use directional 3D audio propagation through doorways, corners, and landings.",
        "Gives bots realistic sound awareness without wallhacking.",
    },
    bots_quiet_approach = {
        "Bots slow down, crouch, and slice corners quietly when stalking nearby enemies.",
        "Makes close-quarters duels and S&D rounds far smarter.",
    },
    bots_senses_steps_level = {
        "Footstep loudness threshold required for bots to hear movement (lower hears more).",
        "Default 100 balances sprint audibility vs crouching stealth.",
    },
    bots_senses_steps_quiet = {
        "Footstep loudness percentage for players running Dead Silence / SitRep stealth.",
        "Lower values make Dead Silence much harder for bots to hear.",
    },
    bots_senses_steps_mask = {
        "How much nearby gunfire raises the footstep hearing threshold (%).",
        "Higher values let you mask your footsteps during loud firefights.",
    },
    bots_senses_steps_mask_ms = {
        "Duration in milliseconds that loud gunfire masks nearby footsteps.",
        "Simulates ears ringing after nearby shots or explosions.",
    },
    bots_senses_gunfire = {
        "Maximum distance in map units at which bots react to unsuppressed gunfire.",
        "Default 2200 covers most medium-to-large map lanes.",
    },
    bots_senses_silenced = {
        "Maximum distance in map units at which bots hear suppressed weapons.",
        "Default 800 keeps silencers effective at medium and long range.",
    },
    bots_senses_nearmiss = {
        "Distance in units within which whizzing bullets snap a bot's attention to the shooter.",
        "Set Off (0) to disable near-miss snaps; higher values make bots react faster.",
    },
    bots_smoke_pb_dist = {
        "Point-blank distance in units within which bots can spot enemies inside smoke.",
        "Default 100 u allows close-range awareness; set Off (0) for total smoke blindness.",
    },
    bots_prone_use = {
        "How often bots go prone holding angles, rooftops, and objectives plus dropshots.",
        "Off disables angle/objective prone and dropshots; High raises prone holds.",
    },
    bots_jumpshot_use = {
        "How often aggressive bots jumpshot in gunfights and jump-peek hot corners.",
        "Off disables bot jumpshots & corner jump-peeks; High boosts agile roles.",
    },
    bots_crouch_weave = {
        "How often skilled bots duck and crouch-strafe during open gunfights.",
        "Off keeps strafes upright; scales by difficulty (absent on Rookie).",
    },
    bots_hold_patience = {
        "How long bots hold sightlines and cutoffs before rotating when lanes go quiet.",
        "Off stops proactive camping (keeps obj defense); Patient holds hot lanes longer.",
    },
    bots_pre_ads_move = {
        "How often bots aim down sights while moving toward corners or threats.",
        "Off sprints in hipfire; Corners aims only at hot corners; Normal is default.",
    },
}

BW_QuickSetupOrder = {
    "bots_manage_fill",
    "bots_manage_fill_mode",
    "bots_skill",
    "bots_skill_own_team",
    "bots_brain_chemistry",
    "bots_personality",
    "bots_living_rework",
    "bots_buddy_pairs",
    "bots_nade_tempo",
    "bots_sky_guns",
    "bots_banter",
    "bots_hearing_v2",
    "bots_route_spread",
}

BW_Presets = {
    {
        id = "classic_casual",
        label = "Classic Casual",
        desc1 = "Relaxed 6v6 MW3 pub feel: Casual bots, balanced chemistry, moderate grenades,",
        desc2 = "living banter, buddy pairs, and all classic loadouts & killstreaks enabled.",
        values = {
            { "bots_manage_fill", "12" },
            { "bots_manage_fill_mode", "0" },
            { "bots_skill", "casual" },
            { "bots_skill_own_team", "same" },
            { "bots_brain_chemistry", "0" },
            { "bots_nade_tempo", "1" },
            { "bots_play_nade", "1" },
            { "bots_personality", "1" },
            { "bots_banter", "1" },
            { "bots_main_chat", "1.0" },
            { "bots_living_rework", "1" },
            { "bots_antics", "1" },
            { "bots_antics_tbag", "1" },
            { "bots_buddy_pairs", "1" },
            { "bots_buddy_human", "1" },
            { "bots_route_spread", "50" },
            { "bots_hearing_v2", "1" },
            { "bots_quiet_approach", "1" },
            { "bots_prone_use", "2" },
            { "bots_jumpshot_use", "2" },
            { "bots_crouch_weave", "2" },
            { "bots_hold_patience", "2" },
            { "bots_pre_ads_move", "2" },
            { "bots_sky_shadow", "1" },
            { "bots_sky_guns", "2" },
            { "bots_loadout_riot_shields", "1" },
            { "bots_loadout_offensive_launchers", "1" },
            { "bots_loadout_weapon_tubes", "1" },
            { "bots_launcher_tempo", "2" },
            { "bots_mine_tempo", "2" },
            { "bots_loadout_deathstreaks", "1" },
        },
    },
    {
        id = "sweaty_lobby",
        label = "Sweaty Lobby",
        desc1 = "Fast, sharp competitive 6v6: Legend skill, Turf-War Blitz pace, counter-picking,",
        desc2 = "sharp hearing, 50% anti-air, and no shields, tubes, launchers, or deathstreaks.",
        values = {
            { "bots_manage_fill", "12" },
            { "bots_manage_fill_mode", "0" },
            { "bots_skill", "legend" },
            { "bots_skill_own_team", "same" },
            { "bots_brain_chemistry", "1" },
            { "bots_nade_tempo", "1" },
            { "bots_play_nade", "1" },
            { "bots_personality", "1" },
            { "bots_banter", "1" },
            { "bots_main_chat", "0.5" },
            { "bots_living_rework", "1" },
            { "bots_antics", "1" },
            { "bots_antics_tbag", "1" },
            { "bots_buddy_pairs", "1" },
            { "bots_route_spread", "50" },
            { "bots_hearing_v2", "1" },
            { "bots_quiet_approach", "1" },
            { "bots_prone_use", "2" },
            { "bots_jumpshot_use", "3" },
            { "bots_crouch_weave", "3" },
            { "bots_hold_patience", "1" },
            { "bots_pre_ads_move", "1" },
            { "bots_senses_steps_level", "75" },
            { "bots_sky_shadow", "1" },
            { "bots_sky_guns", "2" },
            { "bots_ks_aa_share", "50" },
            { "bots_loadout_riot_shields", "0" },
            { "bots_loadout_offensive_launchers", "0" },
            { "bots_loadout_weapon_tubes", "0" },
            { "bots_launcher_tempo", "0" },
            { "bots_mine_tempo", "1" },
            { "bots_loadout_deathstreaks", "0" },
            { "bots_class_change", "1" },
        },
    },
    {
        id = "pure_chaos",
        label = "Pure Chaos",
        desc1 = "Full 18-player mayhem: Mixed skill, Powder-Keg Chaos chemistry, chaotic grenades,",
        desc2 = "chatty 2x banter, max grudges & streak hunts, and every explosive & streak ON.",
        values = {
            { "bots_manage_fill", "18" },
            { "bots_manage_fill_mode", "0" },
            { "bots_skill", "mixed" },
            { "bots_skill_own_team", "same" },
            { "bots_brain_chemistry", "3" },
            { "bots_nade_tempo", "2" },
            { "bots_play_nade", "1" },
            { "bots_personality", "1" },
            { "bots_banter", "1" },
            { "bots_main_chat", "2.0" },
            { "bots_banter_reply_chance", "100" },
            { "bots_banter_crossfire_chance", "40" },
            { "bots_living_rework", "1" },
            { "bots_antics", "1" },
            { "bots_antics_tbag", "1" },
            { "bots_antics_grudge_max", "3" },
            { "bots_social_hunt", "1" },
            { "bots_social_hunt_bots", "3" },
            { "bots_route_spread", "80" },
            { "bots_prone_use", "2" },
            { "bots_jumpshot_use", "3" },
            { "bots_crouch_weave", "2" },
            { "bots_hold_patience", "0" },
            { "bots_pre_ads_move", "1" },
            { "bots_play_killstreak", "1" },
            { "bots_rides", "1" },
            { "bots_loadout_riot_shields", "1" },
            { "bots_loadout_offensive_launchers", "1" },
            { "bots_loadout_weapon_tubes", "1" },
            { "bots_launcher_tempo", "3" },
            { "bots_mine_tempo", "3" },
            { "bots_loadout_deathstreaks", "1" },
        },
    },
    {
        id = "tactical",
        label = "Tactical",
        desc1 = "Methodical, grounded firefights: Veteran skill, Tactical Crossfire, quiet approaches,",
        desc2 = "wingman buddy pairs, stealth perks, no chat spam, no teabagging or deathstreaks.",
        values = {
            { "bots_manage_fill", "12" },
            { "bots_manage_fill_mode", "0" },
            { "bots_skill", "veteran" },
            { "bots_skill_own_team", "same" },
            { "bots_brain_chemistry", "2" },
            { "bots_nade_tempo", "1" },
            { "bots_play_nade", "1" },
            { "bots_personality", "1" },
            { "bots_banter", "0" },
            { "bots_living_rework", "1" },
            { "bots_antics", "0" },
            { "bots_antics_tbag", "0" },
            { "bots_buddy_pairs", "1" },
            { "bots_buddy_human", "1" },
            { "bots_route_spread", "50" },
            { "bots_hearing_v2", "1" },
            { "bots_quiet_approach", "1" },
            { "bots_prone_use", "3" },
            { "bots_jumpshot_use", "1" },
            { "bots_crouch_weave", "2" },
            { "bots_hold_patience", "3" },
            { "bots_pre_ads_move", "3" },
            { "bots_senses_steps_level", "75" },
            { "bots_sky_shadow", "1" },
            { "bots_sky_guns", "2" },
            { "bots_loadout_riot_shields", "0" },
            { "bots_loadout_weapon_tubes", "0" },
            { "bots_launcher_tempo", "1" },
            { "bots_mine_tempo", "2" },
            { "bots_loadout_deathstreaks", "0" },
            { "bots_loadout_stealth_perks", "1" },
            { "bots_class_change", "1" },
        },
    },
}

BW_LabelOverrides = {
    bots_personality_force = "All-Same Personality: ",
}

BW_SidebarTabs = {
    { id = "quick", label = "Quick Setup", title = "QUICK SETUP", desc1 = "Most-used match controls in one place: bot count, fill mode, skill,", desc2 = "lobby chemistry, personalities, teamwork, grenades, and flank spread." },
    { id = "Lobby & Bots", label = "Lobby & Bots", title = "LOBBY & BOTS", desc1 = "Configure bot name generator, bot headcount, fill mode,", desc2 = "auto-kick rules, spectator counting, and match start timers." },
    { id = "Teams & Difficulty", label = "Teams & Skill", title = "TEAMS & DIFFICULTY", desc1 = "Set bot team balance, custom Axis splits, human-favoring tiebreakers,", desc2 = "global difficulty (Rookie to Legend + Unc), Own-Team Level, and Bot Ranks." },
    { id = "Loadouts & Grenades", label = "Loadouts & Gear", title = "LOADOUTS & GRENADES", desc1 = "Control riot shields, launchers, underbarrel tubes, stealth perks,", desc2 = "deathstreaks, strike packages, counter-picking, and grenade tempo." },
    { id = "Killstreaks & Sky", label = "Streaks & Sky", title = "KILLSTREAKS & SKY", desc1 = "Configure bot killstreaks, piloted streaks, care packages,", desc2 = "sky-shadow indoor cover, and dedicated anti-air responses." },
    { id = "Personalities & Chat", label = "Personalities", title = "PERSONALITIES & CHAT", desc1 = "Tune bot archetypes, lobby chemistry, rare cameos, trash talk,", desc2 = "chat frequency, player replies, and bot-to-bot crossfire." },
    { id = "Living Bots & Squads", label = "Living & Squads", title = "LIVING BOTS & SQUADS", desc1 = "Control Living Bots moods, antics, teabagging, grudges, weapon envy,", desc2 = "buddy pairs, human wingmen, and killstreak hunts." },
    { id = "Senses & Movement", label = "Senses & Movement", title = "SENSES & MOVEMENT", desc1 = "Tune 3D hearing, quiet approaches, footsteps, smoke sight,", desc2 = "prone holds & dropshots, jumpshots, and combat duck & weave." },
    { id = "presets", label = "Presets", title = "ONE-CLICK PRESETS", desc1 = "Instantly configure the entire lobby for Classic Casual, Sweaty Lobby,", desc2 = "Pure Chaos, or Tactical playstyles in a single click." },
    { id = "updates", label = "Updates & Info", title = "UPDATES & INFO", desc1 = "View installed Bot Warfare Reborn & Map Data Pack versions, check GitHub", desc2 = "Releases for updates, and toggle Playtest Feedback Recording." },
}

-- Virtual setting wrappers for bwded client controls.
BW_DedSetting = {
    category = "Lobby & Bots",
    dvar = "bw_ded_enable",
    label = "Dedicated Bot Server (LAN): ",
    default = "1",
    values = { "0", "1" },
    editable = true,
    is_ded_toggle = true,
}

BW_CustomMapSetting = {
    category = "Lobby & Bots",
    dvar = "bw_custom_map",
    label = "Custom Map: ",
    default = "",
    values = { "" },
    editable = false,
    is_custom_map = true,
    non_archived = true,
}

BW_RandomNamesSetting = {
    category = "Lobby & Bots",
    dvar = "bw_ded_random_names",
    label = "Bot Name Generator: ",
    default = "1",
    values = { "0", "1" },
    editable = true,
    is_random_names_toggle = true,
}

BW_LobbyShowArchSetting = {
    category = "Lobby & Bots",
    dvar = "bw_lobby_show_archetype",
    label = "Lobby Card: Show Archetype: ",
    default = "0",
    values = { "0", "1" },
    editable = true,
    is_off_bool_toggle = true,
}

BW_LobbyShowChemSetting = {
    category = "Lobby & Bots",
    dvar = "bw_lobby_show_chemistry",
    label = "Lobby: Show Chemistry Preview: ",
    default = "0",
    values = { "0", "1" },
    editable = true,
    is_off_bool_toggle = true,
}

BW_PlaytestSetting = {
    category = "updates",
    dvar = "bw_ded_playtest",
    label = "Playtest Feedback Recording: ",
    default = "0",
    values = { "0", "1" },
    editable = true,
    is_playtest_toggle = true,
}

BW_CheckUpdateAction = {
    id = "check_update",
    label = "Check for Updates Now",
    pill = "^3CHECK",
    desc1 = "Fetch the signed release manifest from GitHub Releases (check-only, zero auto-downloads).",
    desc2 = "If a newer Mod Core or Map Data Pack is available, an install button will appear right here.",
}

BW_InstallUpdateAction = {
    id = "install_update",
    label = "Install Available Update",
    pill = "^2INSTALL",
    desc1 = "Open the update dialog to review the GitHub release notes, file size, and URL.",
    desc2 = "Nothing is downloaded until you confirm in the update dialog.",
}

BW_DownloadMapsAction = {
    id = "download_maps",
    label = "Download Map Data Pack",
    pill = "^3GET MAPS",
    desc1 = "Close MW3 and launch bwr-updater.exe to download the signed 66-map navigation pack.",
    desc2 = "MW3 reopens automatically in LAN mode once the Map Data Pack finishes installing.",
}

BW_ViewChangelogAction = {
    id = "view_changelog",
    label = "View Full Changelog",
    pill = "^3NOTES",
    desc1 = "Browse the full Bot Warfare Reborn changelog (including any pending update notes).",
    desc2 = "Use < PREV PAGE and NEXT PAGE > to scroll through recent and past versions.",
}

local function bw_index_settings()
    BW_SettingsByDvar = {}
    BW_SettingsByDvar["bw_ded_enable"] = BW_DedSetting
    BW_SettingsByDvar["bw_custom_map"] = BW_CustomMapSetting
    BW_SettingsByDvar["bw_ded_random_names"] = BW_RandomNamesSetting
    BW_SettingsByDvar["bw_lobby_show_archetype"] = BW_LobbyShowArchSetting
    BW_SettingsByDvar["bw_lobby_show_chemistry"] = BW_LobbyShowChemSetting
    BW_SettingsByDvar["bw_ded_playtest"] = BW_PlaytestSetting
    for i = 1, #BW_Settings do
        local s = BW_Settings[i]
        BW_SettingsByDvar[s.dvar] = s
    end
end

function BW_read_dvar(dvar)
    if BW_LocalValues[dvar] ~= nil then
        return BW_LocalValues[dvar]
    end
    return Game.GetDvarString(dvar)
end

function BW_set_custom_map(val)
    local v = val or ""
    BW_LocalValues["bw_custom_map"] = v
    Game.SetDvar("bw_custom_map", v)
    if v ~= "" then
        local cur_ui = Game.GetDvarString("ui_mapname") or ""
        BW_LocalValues["bw_custom_map_stock"] = cur_ui
        Game.SetDvar("bw_custom_map_stock", cur_ui)
        if cur_ui ~= "" then
            BW_LastUiMapname = cur_ui
        end
    else
        BW_LocalValues["bw_custom_map_stock"] = ""
        Game.SetDvar("bw_custom_map_stock", "")
    end
end

function BW_sync_custom_map_with_stock()
    local cur_ui = Game.GetDvarString("ui_mapname") or ""
    if cur_ui ~= "" then
        local cur_custom = BW_read_dvar("bw_custom_map") or ""
        local saved_stock = BW_read_dvar("bw_custom_map_stock") or ""
        if cur_custom ~= "" then
            if (saved_stock ~= "" and cur_ui ~= saved_stock) or
               (BW_LastUiMapname ~= nil and BW_LastUiMapname ~= "" and cur_ui ~= BW_LastUiMapname) then
                BW_set_custom_map("")
            end
        end
        BW_LastUiMapname = cur_ui
    end
end

-- Reads pre-split custom map dvars published by bwded.dll (bw_usermap_1..162 & bw_usermap_label_1..162).
function BW_refresh_custom_maps()
    BW_sync_custom_map_with_stock()

    local maps = {}
    local seen = {}
    local labels = { [""] = "Stock Lobby Map" }
    local vals = { "" }

    for i = 1, 162 do
        local id = Game.GetDvarString("bw_usermap_" .. i)
        if id == nil or id == "" then
            break
        end
        if not seen[id] then
            seen[id] = true
            maps[#maps + 1] = id
            vals[#vals + 1] = id
            local lbl = Game.GetDvarString("bw_usermap_label_" .. i)
            if lbl == nil or lbl == "" then
                labels[id] = id
            else
                labels[id] = lbl
            end
        end
    end

    BW_CustomMaps = maps
    BW_CustomMapSet = seen
    BW_CustomMapLabels = labels
    BW_CustomMapSetting.values = vals
    BW_CustomMapSetting.editable = (#maps > 0)

    -- Clear dangling bw_custom_map if it is no longer present in bw_usermap_*.
    local cur = BW_read_dvar("bw_custom_map") or ""
    if cur ~= "" and not seen[cur] then
        BW_set_custom_map("")
    end
end

function BW_custom_map_value()
    local cur = BW_read_dvar("bw_custom_map") or ""
    if cur == "" or not BW_CustomMapSet[cur] then
        return ""
    end
    return cur
end

function BW_clean_label(label)
    if label == nil then
        return ""
    end
    return label
end

function BW_ded_enabled_value()
    local value = BW_read_dvar("bw_ded_enable")
    if value == nil or value == "" then
        return "1"
    end
    if value == "0" or value == "false" or value == "FALSE" or value == "off" or value == "OFF" then
        return "0"
    end
    return "1"
end

function BW_random_names_enabled_value()
    local value = BW_read_dvar("bw_ded_random_names")
    if value == nil or value == "" then
        return "1"
    end
    if value == "0" or value == "false" or value == "FALSE" or value == "off" or value == "OFF" or value == "no" or value == "NO" then
        return "0"
    end
    return "1"
end

function BW_off_bool_value(dvar)
    local value = BW_read_dvar(dvar)
    if value == nil or value == "" then
        return "0"
    end
    if value == "1" or value == "true" or value == "TRUE" or value == "on" or value == "ON" then
        return "1"
    end
    return "0"
end

function BW_playtest_enabled_value()
    return BW_off_bool_value("bw_ded_playtest")
end

function BW_value(setting)
    if setting.is_ded_toggle then
        return BW_ded_enabled_value()
    end
    if setting.is_custom_map then
        return BW_custom_map_value()
    end
    if setting.is_random_names_toggle then
        return BW_random_names_enabled_value()
    end
    if setting.is_playtest_toggle then
        return BW_playtest_enabled_value()
    end
    if setting.is_off_bool_toggle then
        return BW_off_bool_value(setting.dvar)
    end
    local value = BW_read_dvar(setting.dvar)
    if value == nil or value == "" then
        return setting.default
    end
    return value
end

function BW_is_bool_pill(setting)
    if setting == nil then
        return false
    end
    if BW_ValueNames[setting.dvar] ~= nil then
        return false
    end
    return #setting.values == 2 and setting.values[1] == "0" and setting.values[2] == "1"
end

function BW_is_truthy(val)
    return val == "1" or val == "true" or val == "on" or val == "ON"
end

BW_SkillAliases = {
    ["0"] = "mixed",
    ["1"] = "casual",
    ["2"] = "regular",
    ["3"] = "veteran",
    ["4"] = "unfair",
    easiest = "rookie",
    Easiest = "rookie",
    EASIEST = "rookie",
    easy = "casual",
    Easy = "casual",
    EASY = "casual",
    medium = "regular",
    Medium = "regular",
    MEDIUM = "regular",
    hard = "veteran",
    Hard = "veteran",
    HARD = "veteran",
    hardest = "legend",
    Hardest = "legend",
    HARDEST = "legend",
    Same = "same",
    SAME = "same",
    Mixed = "mixed",
    MIXED = "mixed",
    Rookie = "rookie",
    ROOKIE = "rookie",
    Casual = "casual",
    CASUAL = "casual",
    Regular = "regular",
    REGULAR = "regular",
    Veteran = "veteran",
    VETERAN = "veteran",
    Elite = "elite",
    ELITE = "elite",
    Legend = "legend",
    LEGEND = "legend",
    Unc = "unc",
    UNC = "unc",
    Unfair = "unfair",
    UNFAIR = "unfair",
    Aim_Only = "aim_only",
    AIM_ONLY = "aim_only",
}

BW_FloatCanon = {
    ["0"] = "0.0",
    ["1"] = "1.0",
    ["2"] = "2.0",
    ["4"] = "4.0",
}

function BW_value_index(setting)
    local current = BW_value(setting)
    if current == "true" or current == "TRUE" then
        current = "1"
    elseif current == "false" or current == "FALSE" then
        current = "0"
    end
    if setting.dvar == "bots_skill" or setting.dvar == "bots_skill_own_team" then
        if BW_SkillAliases[current] ~= nil then
            current = BW_SkillAliases[current]
        end
    end
    if setting.dvar == "bots_main_chat" and BW_FloatCanon[current] ~= nil then
        current = BW_FloatCanon[current]
    end
    for index = 1, #setting.values do
        if setting.values[index] == current then
            return index
        end
    end
    return 1
end

function BW_format_value(setting, raw_val)
    if setting.is_custom_map then
        if raw_val == nil and #BW_CustomMaps == 0 then
            return "None Installed"
        end
        local cm = raw_val
        if cm == nil then
            cm = BW_custom_map_value()
        end
        if cm == nil or cm == "" then
            return "Stock Lobby Map"
        end
        return BW_CustomMapLabels[cm] or cm
    end
    local val = raw_val
    if val == nil then
        val = BW_value(setting)
    end
    if val == "true" then
        val = "1"
    elseif val == "false" then
        val = "0"
    end
    local names = BW_ValueNames[setting.dvar]
    if names ~= nil and names[val] ~= nil then
        return names[val]
    end
    if BW_is_bool_pill(setting) then
        if BW_is_truthy(val) then
            return "ON"
        end
        return "OFF"
    end
    if setting.dvar == "bots_manage_fill" then
        if val == "0" then
            return "Off (0)"
        end
        local fm = BW_read_dvar("bots_manage_fill_mode")
        if fm == "1" then
            return val .. " Bots"
        end
        return val .. " Players"
    end
    if setting.dvar == "bots_team_amount" then
        return val .. " Axis"
    end
    local unit = BW_ValueUnits[setting.dvar]
    if unit ~= nil then
        return val .. unit
    end
    return val
end

function BW_set_info(title, line1, line2)
    if BW_InfoTitleItem ~= nil then
        BW_InfoTitleItem:SetText(title or "")
    end
    if BW_InfoDescItem ~= nil then
        BW_InfoDescItem:SetText(line1 or "")
    end
    if BW_InfoDesc2Item ~= nil then
        BW_InfoDesc2Item:SetText(line2 or "")
    end
end

function BW_setting_label(setting)
    if setting == nil then
        return ""
    end
    if BW_LabelOverrides ~= nil and BW_LabelOverrides[setting.dvar] ~= nil then
        return BW_LabelOverrides[setting.dvar]
    end
    return BW_clean_label(setting.label)
end

function BW_show_setting_info(setting)
    if setting == nil then
        return
    end
    if setting.is_custom_map then
        if #BW_CustomMaps == 0 then
            BW_set_info(
                "^3Custom Map  ^7(None Installed)",
                "Drop custom or ported IW5 maps into storage/iw5/usermaps/mp_<name>/ to pick them here.",
                "No custom maps detected yet. Stock Private Match lobby map will be used."
            )
            return
        end
        local cur = BW_custom_map_value()
        if cur ~= "" then
            BW_set_info(
                "^3Custom Map  ^2(" .. cur .. ")",
                "Selected custom map folder: usermaps/" .. cur .. "/ (launched on START GAME).",
                "Survives Game Setup mode/recipe edits; resets if you change the stock lobby map."
            )
        else
            BW_set_info(
                "^3Custom Map  ^7(" .. #BW_CustomMaps .. " installed, Default: Stock Lobby Map)",
                "Override the Private Match lobby map with any custom map installed in usermaps/.",
                "Survives Game Setup mode/recipe edits; resets if you change the stock lobby map."
            )
        end
        return
    end
    local label = BW_setting_label(setting)
    local def_text = BW_format_value(setting, setting.default)
    local title = "^3" .. label .. "  ^7(Default: " .. def_text .. ")"
    local desc = BW_Descriptions[setting.dvar]
    if desc ~= nil then
        BW_set_info(title, desc[1] or "", desc[2] or "")
    else
        BW_set_info(title, "Adjusts " .. setting.dvar .. " for your private match.", "")
    end
end

function BW_write_dvar(dvar, value)
    BW_LocalValues[dvar] = value
    Game.SetDvar(dvar, value)
    Game.ExecuteCommand("seta " .. dvar .. ' "' .. value .. '"')
end

function BW_installed_core_str()
    local v = Game.GetDvarString("bw_installed_core")
    if v == nil or v == "" then
        return "dev"
    end
    return v
end

function BW_installed_map_data_str()
    local missing = (Game.GetDvarString("bw_map_data_missing") == "1")
    local v = Game.GetDvarString("bw_installed_map_data")
    if missing or v == nil or v == "" or v == "Missing" then
        return "Missing"
    end
    return v
end

function BW_update_status_value()
    local err = Game.GetDvarString("bw_update_error")
    if err ~= nil and err ~= "" then
        BW_UpdateCheckPending = false
        return "^1Error"
    end
    local missing = (Game.GetDvarString("bw_map_data_missing") == "1")
    if missing then
        BW_UpdateCheckPending = false
        return "^1Maps Missing"
    end
    if Game.GetDvarString("bw_update_available") == "1" then
        BW_UpdateCheckPending = false
        local lbl = Game.GetDvarString("bw_update_label")
        if lbl ~= nil and lbl ~= "" then
            return "^3" .. lbl
        end
        return "^3Available"
    end
    if Game.GetDvarString("bw_update_checked") == "1" then
        BW_UpdateCheckPending = false
        return "^2Up to date"
    end
    if BW_UpdateCheckPending then
        return "^3Checking..."
    end
    return "^7Not checked"
end

function BW_refresh_header_version()
    if BW_HeaderVerItem == nil then
        return
    end
    local core = BW_installed_core_str()
    if core == "dev" then
        BW_HeaderVerItem:SetText("^7dev")
    else
        BW_HeaderVerItem:SetText("^2" .. core)
    end
end

function BW_rows_for_tab(tab_id)
    local rows = {}
    if tab_id == "quick" then
        for i = 1, #BW_QuickSetupOrder do
            local key = BW_QuickSetupOrder[i]
            if key ~= "bw_custom_map" or #BW_CustomMaps > 0 then
                local s = BW_SettingsByDvar[key]
                if s ~= nil then
                    rows[#rows + 1] = { kind = "setting", setting = s }
                end
            end
        end
        return rows
    end
    if tab_id == "presets" then
        for i = 1, #BW_Presets do
            rows[#rows + 1] = { kind = "preset", preset = BW_Presets[i] }
        end
        return rows
    end
    if tab_id == "updates" then
        local core = BW_installed_core_str()
        local core_disp = "^2" .. core
        if core == "dev" then
            core_disp = "^7dev (local build)"
        end
        local md = BW_installed_map_data_str()
        local md_disp = "^2" .. md .. " (Installed)"
        if md == "Missing" then
            md_disp = "^1Missing (66 maps)"
        end
        local err = Game.GetDvarString("bw_update_error") or ""
        local upd_val = BW_update_status_value()
        local upd_d1 = "Current status from GitHub Releases (check-only; nothing downloads without your confirmation)."
        local upd_d2 = "Click Check for Updates Now to fetch the latest signed manifest."
        if err ~= "" then
            upd_d1 = "^1Last update check error: ^7" .. err
            upd_d2 = "Verify plugins/bwded/bwr-updater.exe exists and try checking again."
        elseif Game.GetDvarString("bw_map_data_missing") == "1" then
            upd_d1 = "This install is missing the signed Map Data Pack (66 pre-baked MW3 maps)."
            upd_d2 = "Click Download Map Data Pack below to install it automatically."
        elseif Game.GetDvarString("bw_update_available") == "1" then
            local sum = Game.GetDvarString("bw_update_summary") or ""
            local sz = Game.GetDvarString("bw_update_size") or ""
            upd_d1 = "A newer Bot Warfare Reborn release is available on GitHub Releases."
            if sum ~= "" then
                upd_d2 = sum
            elseif sz ~= "" then
                upd_d2 = "Download size: " .. sz .. ". Click Install Available Update to review."
            else
                upd_d2 = "Click Install Available Update below to review changelog and download."
            end
        elseif Game.GetDvarString("bw_update_checked") == "1" then
            upd_d1 = "Your installed Mod Core (" .. core .. ") and Map Data Pack (" .. md .. ") are up to date."
            upd_d2 = "You can re-check GitHub Releases at any time using Check for Updates Now."
        end

        rows[#rows + 1] = {
            kind = "info",
            label = "Installed Mod Version: ",
            value = core_disp,
            desc1 = "Installed Bot Warfare Reborn Core build read from plugins/bwded/manifest.json.",
            desc2 = "Also shown in the menu header across Lobby, In-Game, and Next Match screens.",
        }
        rows[#rows + 1] = {
            kind = "info",
            label = "Map Data Pack: ",
            value = md_disp,
            desc1 = "Installed pre-baked MW3 bot navigation pack (plugins/bwded/data_manifest.json).",
            desc2 = "Covers 66 stock, DLC, and community maps for instant smart pathfinding.",
        }
        rows[#rows + 1] = {
            kind = "info",
            label = "Update Status: ",
            value = upd_val,
            desc1 = upd_d1,
            desc2 = upd_d2,
        }
        rows[#rows + 1] = { kind = "action", action = BW_CheckUpdateAction }
        if Game.GetDvarString("bw_map_data_missing") == "1" then
            rows[#rows + 1] = { kind = "action", action = BW_DownloadMapsAction }
        elseif Game.GetDvarString("bw_update_available") == "1" then
            rows[#rows + 1] = { kind = "action", action = BW_InstallUpdateAction }
        end
        rows[#rows + 1] = { kind = "action", action = BW_ViewChangelogAction }
        rows[#rows + 1] = { kind = "setting", setting = BW_PlaytestSetting }
        return rows
    end
    if tab_id == "Lobby & Bots" then
        rows[#rows + 1] = { kind = "setting", setting = BW_RandomNamesSetting }
        if Game.GetDvarString("bw_ded_armed") == "1" then
            rows[#rows + 1] = { kind = "setting", setting = BW_LobbyShowArchSetting }
            rows[#rows + 1] = { kind = "setting", setting = BW_LobbyShowChemSetting }
        end
    end
    for i = 1, #BW_Settings do
        local s = BW_Settings[i]
        if s.category == tab_id and not (tab_id == "Lobby & Bots" and s.dvar == "bots_personality_force") then
            rows[#rows + 1] = { kind = "setting", setting = s }
            if tab_id == "Personalities & Chat" and s.dvar == "bots_personality" then
                local pf = BW_SettingsByDvar["bots_personality_force"]
                if pf ~= nil then
                    rows[#rows + 1] = { kind = "setting", setting = pf }
                end
            end
        end
    end
    return rows
end

function BW_refresh_row(slot_index)
    local slot = BW_RowSlots[slot_index]
    if slot == nil then
        return
    end
    local y = slot.y
    local entry = BW_ActiveRows[slot_index]
    if entry == nil then
        slot.mode = "empty"
        slot.bg:SetRect(0, 0, 0, 0, 1, 1)
        slot.bg:SetBackColor(0, 0, 0, 0)
        slot.label_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.label_btn:SetMaterial("")
        slot.label_btn:SetText("")
        slot.pill_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.pill_btn:SetText("")
        slot.pill_btn:SetBackColor(0, 0, 0, 0)
        slot.prev_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.prev_btn:SetText("")
        slot.prev_btn:SetBackColor(0, 0, 0, 0)
        slot.val_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.val_btn:SetText("")
        slot.val_btn:SetBackColor(0, 0, 0, 0)
        slot.next_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.next_btn:SetText("")
        slot.next_btn:SetBackColor(0, 0, 0, 0)
        return
    end

    slot.bg:SetRect(140, y, 424, 19, 1, 1)
    if (slot_index % 2) == 1 then
        slot.bg:SetBackColor(0.10, 0.12, 0.11, 0.58)
    else
        slot.bg:SetBackColor(0.06, 0.08, 0.07, 0.44)
    end
    slot.label_btn:SetRect(140, y, 232, 19, 1, 1)

    if entry.kind == "info" then
        slot.mode = "info"
        slot.label_btn:SetText("^7" .. entry.label)
        slot.pill_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.pill_btn:SetText("")
        slot.pill_btn:SetBackColor(0, 0, 0, 0)
        slot.prev_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.prev_btn:SetText("")
        slot.prev_btn:SetBackColor(0, 0, 0, 0)
        slot.val_btn:SetRect(374, y + 1, 186, 17, 1, 1)
        slot.val_btn:SetBackColor(0.10, 0.13, 0.12, 0.88)
        slot.val_btn:SetText(entry.value or "")
        slot.next_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.next_btn:SetText("")
        slot.next_btn:SetBackColor(0, 0, 0, 0)
        return
    end

    if entry.kind == "action" then
        slot.mode = "pill"
        slot.label_btn:SetText("^7" .. entry.action.label)
        slot.pill_btn:SetRect(470, y + 1, 90, 17, 1, 1)
        slot.pill_btn:SetText(entry.action.pill)
        if entry.action.id == "install_update" then
            slot.pill_btn:SetBackColor(0.15, 0.42, 0.19, 0.94)
        elseif entry.action.id == "download_maps" then
            slot.pill_btn:SetBackColor(0.48, 0.12, 0.10, 0.94)
        else
            slot.pill_btn:SetBackColor(0.24, 0.22, 0.10, 0.92)
        end
        slot.prev_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.prev_btn:SetText("")
        slot.prev_btn:SetBackColor(0, 0, 0, 0)
        slot.val_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.val_btn:SetText("")
        slot.val_btn:SetBackColor(0, 0, 0, 0)
        slot.next_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.next_btn:SetText("")
        slot.next_btn:SetBackColor(0, 0, 0, 0)
        return
    end

    if entry.kind == "preset" then
        slot.mode = "pill"
        slot.label_btn:SetText("^7" .. entry.preset.label)
        slot.pill_btn:SetRect(470, y + 1, 90, 17, 1, 1)
        slot.pill_btn:SetText("^2APPLY")
        slot.pill_btn:SetBackColor(0.15, 0.38, 0.18, 0.90)
        slot.prev_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.prev_btn:SetText("")
        slot.prev_btn:SetBackColor(0, 0, 0, 0)
        slot.val_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.val_btn:SetText("")
        slot.val_btn:SetBackColor(0, 0, 0, 0)
        slot.next_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.next_btn:SetText("")
        slot.next_btn:SetBackColor(0, 0, 0, 0)
        return
    end

    local setting = entry.setting
    slot.label_btn:SetText("^7" .. BW_setting_label(setting))
    if BW_is_bool_pill(setting) then
        slot.mode = "pill"
        slot.pill_btn:SetRect(470, y + 1, 90, 17, 1, 1)
        local on = BW_is_truthy(BW_value(setting))
        if on then
            slot.pill_btn:SetText("^2ON")
            slot.pill_btn:SetBackColor(0.15, 0.42, 0.19, 0.92)
        else
            slot.pill_btn:SetText("^7OFF")
            slot.pill_btn:SetBackColor(0.18, 0.19, 0.21, 0.90)
        end
        slot.prev_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.prev_btn:SetText("")
        slot.prev_btn:SetBackColor(0, 0, 0, 0)
        slot.val_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.val_btn:SetText("")
        slot.val_btn:SetBackColor(0, 0, 0, 0)
        slot.next_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.next_btn:SetText("")
        slot.next_btn:SetBackColor(0, 0, 0, 0)
    else
        slot.mode = "stepper"
        slot.pill_btn:SetRect(0, 0, 0, 0, 1, 1)
        slot.pill_btn:SetText("")
        slot.pill_btn:SetBackColor(0, 0, 0, 0)
        slot.prev_btn:SetRect(374, y + 1, 24, 17, 1, 1)
        slot.prev_btn:SetText("^7<")
        slot.prev_btn:SetBackColor(0.16, 0.19, 0.18, 0.90)
        slot.val_btn:SetRect(400, y + 1, 134, 17, 1, 1)
        slot.val_btn:SetBackColor(0.12, 0.14, 0.13, 0.88)
        slot.next_btn:SetRect(536, y + 1, 24, 17, 1, 1)
        slot.next_btn:SetText("^7>")
        slot.next_btn:SetBackColor(0.16, 0.19, 0.18, 0.90)
        local text = BW_format_value(setting)
        if setting.is_custom_map and not setting.editable then
            text = "^7" .. text
        elseif not setting.editable then
            text = "^7" .. text .. " [LOCKED]"
        else
            text = "^3" .. text
        end
        slot.val_btn:SetText(text)
    end
end

function BW_refresh_sidebar()
    for i = 1, #BW_SidebarButtons do
        local sb = BW_SidebarButtons[i]
        if sb.tab.id == BW_ActiveTab then
            sb.btn:SetText("^2> " .. sb.tab.label)
            sb.btn:SetBackColor(0.16, 0.32, 0.17, 0.92)
        else
            sb.btn:SetText("^7  " .. sb.tab.label)
            sb.btn:SetBackColor(0, 0, 0, 0)
        end
    end
end

function BW_refresh_update_btn()
    if BW_HeaderUpdateBtn == nil then
        return
    end
    local armed = (Game.GetDvarString("bw_ded_armed") == "1")
    local missing_maps = (armed and Game.GetDvarString("bw_map_data_missing") == "1")
    local upd_avail = (armed and Game.GetDvarString("bw_update_available") == "1")
    if missing_maps then
        BW_HeaderUpdateBtn:SetRect(232, 4, 88, 22, 1, 1)
        BW_HeaderUpdateBtn:SetBackColor(0.48, 0.11, 0.09, 0.96)
        BW_HeaderUpdateBtn:SetTextOffset(10, 16)
        BW_HeaderUpdateBtn:SetText("^3GET MAPS")
    elseif upd_avail then
        BW_HeaderUpdateBtn:SetRect(232, 4, 88, 22, 1, 1)
        BW_HeaderUpdateBtn:SetBackColor(0.32, 0.24, 0.08, 0.94)
        BW_HeaderUpdateBtn:SetTextOffset(17, 16)
        BW_HeaderUpdateBtn:SetText("^3UPDATE")
    else
        BW_HeaderUpdateBtn:SetRect(0, 0, 0, 0, 1, 1)
        BW_HeaderUpdateBtn:SetBackColor(0, 0, 0, 0)
        BW_HeaderUpdateBtn:SetMaterial("")
        BW_HeaderUpdateBtn:SetText("")
    end
end

function BW_run_action(action)
    if action == nil then
        return
    end
    if action.id == "check_update" then
        BW_UpdateCheckPending = true
        Game.ExecuteCommand('set bw_update_error ""; set bw_update_checked "0"; set bw_update_req "check"')
        BW_refresh_all()
        BW_set_info(
            "^3Checking GitHub Releases...",
            "Fetching signed release manifest in the background (check-only, zero auto-downloads).",
            "Hover or click any row after a moment to refresh status; UPDATE appears if a newer release is found."
        )
    elseif action.id == "install_update" then
        if Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_update_available") == "1" then
            Game.OpenMenu("bw_update_popup")
        end
    elseif action.id == "view_changelog" then
        Game.OpenMenu("bw_changelog_popup")
    elseif action.id == "download_maps" then
        if Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_map_data_missing") == "1" then
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
            BW_set_info(
                "^3Downloading BWR Map Data Pack...",
                "Closing MW3 and launching bwr-updater.exe to install the signed Map Data Pack.",
                "MW3 will reopen automatically in LAN mode once the 66 pre-baked maps finish installing."
            )
        end
    end
end

function BW_refresh_all()
    BW_refresh_custom_maps()
    BW_refresh_header_version()
    BW_refresh_update_btn()
    BW_ActiveRows = BW_rows_for_tab(BW_ActiveTab)
    for i = 1, #BW_SidebarTabs do
        if BW_SidebarTabs[i].id == BW_ActiveTab and BW_HeaderSubItem ~= nil then
            BW_HeaderSubItem:SetText("^3" .. BW_SidebarTabs[i].title)
            break
        end
    end
    BW_refresh_sidebar()
    for slot_index = 1, BW_MaxRows do
        BW_refresh_row(slot_index)
    end
end

function BW_select_tab(tab_id)
    BW_ActiveTab = tab_id
    BW_refresh_all()
    for i = 1, #BW_SidebarTabs do
        local t = BW_SidebarTabs[i]
        if t.id == tab_id then
            BW_set_info("^3" .. t.title, t.desc1, t.desc2)
            break
        end
    end
end

function BW_step_slot(slot_index, by)
    local entry = BW_ActiveRows[slot_index]
    if entry == nil or entry.kind ~= "setting" then
        return
    end
    local setting = entry.setting
    if not setting.editable then
        return
    end
    local index = BW_value_index(setting) + by
    if index < 1 then
        index = #setting.values
    elseif index > #setting.values then
        index = 1
    end
    local value = setting.values[index]
    if setting.is_custom_map then
        BW_set_custom_map(value)
    elseif setting.non_archived then
        BW_LocalValues[setting.dvar] = value
        Game.SetDvar(setting.dvar, value)
    else
        BW_write_dvar(setting.dvar, value)
    end
    if setting.dvar == "bots_manage_fill_mode" then
        BW_refresh_all()
    else
        BW_refresh_row(slot_index)
    end
    BW_show_setting_info(setting)
end

function BW_apply_preset(preset)
    if preset == nil or preset.values == nil then
        return
    end
    for i = 1, #preset.values do
        local pair = preset.values[i]
        BW_write_dvar(pair[1], pair[2])
    end
    BW_refresh_all()
    BW_set_info(
        "^2Applied Preset: " .. preset.label,
        preset.desc1,
        preset.desc2
    )
end

function BW_reset_defaults()
    for i = 1, #BW_Settings do
        local s = BW_Settings[i]
        local def = s.default
        if def == "true" then
            def = "1"
        elseif def == "false" then
            def = "0"
        end
        BW_write_dvar(s.dvar, def)
    end
    BW_write_dvar("bw_ded_enable", "1")
    BW_write_dvar("bw_ded_random_names", "1")
    BW_write_dvar("bw_ded_playtest", "0")
    if Game.GetDvarString("bw_ded_armed") == "1" then
        BW_write_dvar("bw_lobby_show_archetype", "0")
        BW_write_dvar("bw_lobby_show_chemistry", "0")
    end
    BW_set_custom_map("")
    BW_refresh_all()
    BW_set_info(
        "^2All Settings Reset to Defaults",
        "Restored all " .. #BW_Settings .. " Bot Warfare settings to recommended defaults.",
        "Adjust any category or pick a preset from the left sidebar."
    )
end

function BW_refresh_safety_banner()
    if BW_SafetyBannerBg == nil or BW_SafetyBannerText == nil then
        return
    end
    local armed = (Game.GetDvarString("bw_ded_armed") == "1")
    local missing = (armed and Game.GetDvarString("bw_map_data_missing") == "1")
    local ded_on = (BW_ded_enabled_value() ~= "0")
    if armed == BW_SafetyLastArmed and missing == BW_SafetyLastMissing and ded_on == BW_SafetyLastDedOn then
        return
    end
    BW_SafetyLastArmed = armed
    BW_SafetyLastMissing = missing
    BW_SafetyLastDedOn = ded_on
    if armed and missing then
        BW_SafetyBannerBg:SetBackColor(0.42, 0.08, 0.08, 0.96)
        BW_SafetyBannerText:SetText("")
        if BW_MapDataBannerBtn ~= nil then
            BW_MapDataBannerBtn:SetRect(-56, 32, 624, 17, 1, 1)
            BW_MapDataBannerBtn:SetBackColor(0.46, 0.10, 0.08, 0.96)
            BW_MapDataBannerBtn:SetText("^1Missing BWR Map Data - Click to Download Now  ^3(66 pre-baked MW3 maps)")
        end
    else
        if BW_MapDataBannerBtn ~= nil then
            BW_MapDataBannerBtn:SetRect(0, 0, 0, 0, 1, 1)
            BW_MapDataBannerBtn:SetBackColor(0, 0, 0, 0)
            BW_MapDataBannerBtn:SetText("")
        end
        if armed and not ded_on then
            BW_SafetyBannerBg:SetBackColor(0.26, 0.20, 0.07, 0.92)
            BW_SafetyBannerText:SetText("^3Bot Server disabled (bw_ded_enable 0) - run 'seta bw_ded_enable 1' or Reset to Defaults to re-enable bots.")
        elseif armed then
            BW_SafetyBannerBg:SetBackColor(0.08, 0.17, 0.09, 0.88)
            BW_SafetyBannerText:SetText("^2Bot Server Ready (LAN)  ^7-  Press START GAME in the Private Match lobby to play with native bots.")
        else
            BW_SafetyBannerBg:SetBackColor(0.26, 0.20, 0.07, 0.92)
            BW_SafetyBannerText:SetText("^3Bot Server inactive - disabled in Online mode for account safety. Launch in LAN mode for bots (or check plugins/bwded/arm_error.txt if Plutonium updated).")
        end
    end
end

function BW_add_item(menu, refs, item)
    menu:AddItem(item)
    refs[#refs + 1] = item
end

function BW_make_rect(menu, refs, x, y, w, h, ha, va, r, g, b, a)
    local item = UI.Item.new()
    item:SetRect(x, y, w, h, ha, va)
    item:SetType(UI.ItemType.Rectangle)
    item:SetBackColor(r, g, b, a)
    BW_add_item(menu, refs, item)
    return item
end

function BW_make_text(menu, refs, x, y, w, h, font, scale, ox, oy, invert_x, text)
    local item = UI.Item.new()
    item:SetRect(x, y, w, h, 1, 1)
    item:SetType(UI.ItemType.Text)
    item:SetFont(font)
    item:SetTextScale(scale)
    item:SetTextOffset(ox, oy)
    item:SetTextInvertX(invert_x)
    item:SetText(text)
    BW_add_item(menu, refs, item)
    return item
end

function BW_build_root()
    if BW_RootBuilt then
        return true
    end
    if BW_Settings == nil then
        return false
    end

    bw_index_settings()

    local refs = {}
    local screen = UI.Menu.new(BW_MenuName)
    screen:OnOpen(function(menu)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            Game.CloseMenu(BW_MenuName)
            return
        end
        BW_LocalValues = {}
        -- Auto-heal any legacy archived bw_ded_enable=0 now that the footgun toggle is removed.
        if BW_ded_enabled_value() == "0" then
            BW_write_dvar("bw_ded_enable", "1")
        end
        BW_SafetyLastArmed = nil
        BW_SafetyLastMissing = nil
        BW_SafetyLastDedOn = nil
        BW_refresh_all()
        BW_refresh_safety_banner()
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            BW_set_info(
                "^3Bot Server Inactive",
                "Bot Server inactive - disabled in Online mode for account safety.",
                "Launch in LAN mode for bots (or check plugins/bwded/arm_error.txt if Plutonium updated)."
            )
        else
            for i = 1, #BW_SidebarTabs do
                if BW_SidebarTabs[i].id == BW_ActiveTab then
                    BW_set_info("^3" .. BW_SidebarTabs[i].title, BW_SidebarTabs[i].desc1, BW_SidebarTabs[i].desc2)
                    break
                end
            end
        end
    end)
    screen:OnEsc(function(menu)
        Game.CloseMenu(BW_MenuName)
    end)

    -- Full-screen background + dark tactical veil
    local background = UI.Item.new()
    background:SetRect(0, 0, 640, 480, 4, 4)
    background:SetType(UI.ItemType.Image)
    background:SetMaterial("background_image")
    BW_add_item(screen, refs, background)

    BW_make_rect(screen, refs, -64, 0, 640, 480, 1, 0, 0.03, 0.04, 0.04, 0.80)

    -- Header bar
    BW_make_rect(screen, refs, -56, 0, 624, 30, 1, 1, 0.11, 0.13, 0.12, 0.94)
    BW_make_text(screen, refs, -44, 0, 210, 28, UI.Fonts.HudBigFont, 0.36, 0, 23, false, "BOT WARFARE REBORN")
    BW_HeaderVerItem = BW_make_text(screen, refs, 170, 2, 56, 24, UI.Fonts.NormalFont, 0.27, 0, 19, false, "^7dev")
    -- Compact UPDATE button in clear center header slot (x=232..320; never collides with title/ver or BW_HeaderSubItem x=326..556)
    local hdr_upd = UI.Item.new()
    hdr_upd:SetRect(0, 0, 0, 0, 1, 1)
    hdr_upd:SetType(UI.ItemType.Button)
    hdr_upd:SetFont(UI.Fonts.NormalFont)
    hdr_upd:SetTextScale(0.32)
    hdr_upd:SetTextOffset(18, 16)
    hdr_upd:SetTextInvertX(false)
    hdr_upd:SetText("")
    hdr_upd:SetBackColor(0, 0, 0, 0)
    hdr_upd:OnFocus(function(menu, b)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            return
        end
        if Game.GetDvarString("bw_map_data_missing") == "1" then
            b:SetBackColor(0.68, 0.16, 0.12, 0.98)
            Game.PlaySound("mouse_over")
            BW_set_info(
                "^1Missing BWR Map Data Pack",
                "66 pre-baked MW3 maps require the signed Map Data Pack.",
                "Click to close MW3, download & install Map Data automatically, and relaunch."
            )
        elseif Game.GetDvarString("bw_update_available") == "1" then
            b:SetBackColor(0.46, 0.35, 0.10, 0.98)
            Game.PlaySound("mouse_over")
            BW_set_info(
                "^3Bot Warfare Reborn Update Available",
                "Click to view the GitHub download URL, file size, and changelog.",
                "Nothing is downloaded until you confirm in the update dialog."
            )
        end
    end)
    hdr_upd:OnLeaveFocus(function(menu, b)
        BW_refresh_update_btn()
    end)
    hdr_upd:OnClick(function(menu, b)
        if Game.GetDvarString("bw_ded_armed") ~= "1" then
            return
        end
        if Game.GetDvarString("bw_map_data_missing") == "1" then
            Game.PlaySound("mouse_click")
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
            BW_set_info(
                "^3Downloading BWR Map Data Pack...",
                "Closing MW3 and launching bwr-updater.exe to install the signed Map Data Pack.",
                "MW3 will reopen automatically in LAN mode once the 66 pre-baked maps finish installing."
            )
        elseif Game.GetDvarString("bw_update_available") == "1" then
            Game.PlaySound("mouse_click")
            Game.OpenMenu("bw_update_popup")
        end
    end)
    BW_add_item(screen, refs, hdr_upd)
    BW_HeaderUpdateBtn = hdr_upd
    BW_HeaderSubItem = BW_make_text(screen, refs, 326, 2, 230, 24, UI.Fonts.NormalFont, 0.33, 224, 19, true, "^3QUICK SETUP")

    local sep_top = UI.Item.new()
    sep_top:SetRect(-56, 30, 624, 2, 1, 1)
    sep_top:SetType(UI.ItemType.Image)
    sep_top:SetMaterial("gradient_fadein")
    BW_add_item(screen, refs, sep_top)

    -- Persistent fail-closed Bot Server status banner + clickable Missing Map Data download banner
    BW_SafetyBannerBg = BW_make_rect(screen, refs, -56, 32, 624, 17, 1, 1, 0.26, 0.20, 0.07, 0.92)
    BW_SafetyBannerText = BW_make_text(screen, refs, -48, 32, 612, 17, UI.Fonts.NormalFont, 0.24, 0, 13, false, "")

    local md_btn = UI.Item.new()
    md_btn:SetRect(0, 0, 0, 0, 1, 1)
    md_btn:SetType(UI.ItemType.Button)
    md_btn:SetFont(UI.Fonts.NormalFont)
    md_btn:SetTextScale(0.25)
    md_btn:SetTextOffset(8, 13)
    md_btn:SetTextInvertX(false)
    md_btn:SetText("")
    md_btn:SetBackColor(0, 0, 0, 0)
    md_btn:OnFocus(function(menu, b)
        if Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_map_data_missing") == "1" then
            b:SetBackColor(0.66, 0.16, 0.12, 0.98)
            Game.PlaySound("mouse_over")
            BW_set_info(
                "^1Missing BWR Map Data Pack",
                "This install is missing the signed Map Data Pack (66 pre-baked MW3 maps).",
                "Click this banner to download & install Map Data automatically via bwr-updater.exe."
            )
        end
    end)
    md_btn:OnLeaveFocus(function(menu, b)
        if Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_map_data_missing") == "1" then
            b:SetBackColor(0.46, 0.10, 0.08, 0.96)
        end
    end)
    md_btn:OnClick(function(menu, b)
        if Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_map_data_missing") == "1" then
            Game.PlaySound("mouse_click")
            Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
            BW_set_info(
                "^3Downloading BWR Map Data Pack...",
                "Closing MW3 and launching bwr-updater.exe to install the signed Map Data Pack.",
                "MW3 will reopen automatically in LAN mode once the 66 pre-baked maps finish installing."
            )
        end
    end)
    BW_add_item(screen, refs, md_btn)
    BW_MapDataBannerBtn = md_btn

    -- Two main column cards: Left Sidebar & Right Settings Pane
    BW_make_rect(screen, refs, -56, 52, 186, 318, 1, 1, 0.08, 0.10, 0.09, 0.88)
    BW_make_rect(screen, refs, 136, 52, 432, 318, 1, 1, 0.07, 0.09, 0.08, 0.86)

    -- Left Sidebar navigation buttons (10 tabs fit cleanly in y=56..274 above divider y=312)
    BW_SidebarButtons = {}
    for i = 1, #BW_SidebarTabs do
        local tab = BW_SidebarTabs[i]
        local y = 56 + ((i - 1) * 21)
        if i >= 2 and i < 9 then
            y = y + 4
        elseif i >= 9 then
            y = y + 10
        end
        local btn = UI.Item.new()
        btn:SetRect(-52, y, 178, 19, 1, 1)
        btn:SetType(UI.ItemType.Button)
        btn:SetFont(UI.Fonts.NormalFont)
        btn:SetTextScale(0.30)
        btn:SetTextOffset(8, 14)
        btn:SetTextInvertX(false)
        btn:SetText("^7  " .. tab.label)
        btn:OnFocus(function(menu, b)
            b:SetMaterial("navbar_selection_bar")
            Game.PlaySound("mouse_over")
            BW_refresh_header_version()
            BW_refresh_update_btn()
            BW_set_info("^3" .. tab.title, tab.desc1, tab.desc2)
        end)
        btn:OnLeaveFocus(function(menu, b)
            b:SetMaterial("")
            BW_refresh_sidebar()
        end)
        btn:OnClick(function(menu, b)
            Game.PlaySound("mouse_click")
            BW_select_tab(tab.id)
        end)
        BW_add_item(screen, refs, btn)
        BW_SidebarButtons[#BW_SidebarButtons + 1] = { tab = tab, btn = btn }
    end

    -- Sidebar divider above utility actions
    local sep_side = UI.Item.new()
    sep_side:SetRect(-52, 312, 178, 1, 1, 1)
    sep_side:SetType(UI.ItemType.Image)
    sep_side:SetMaterial("gradient_fadein")
    BW_add_item(screen, refs, sep_side)

    -- Reset to Defaults button (bottom of sidebar)
    local reset_btn = UI.Item.new()
    reset_btn:SetRect(-52, 319, 178, 20, 1, 1)
    reset_btn:SetType(UI.ItemType.Button)
    reset_btn:SetFont(UI.Fonts.NormalFont)
    reset_btn:SetTextScale(0.30)
    reset_btn:SetTextOffset(8, 15)
    reset_btn:SetTextInvertX(false)
    reset_btn:SetText("^3  Reset to Defaults")
    reset_btn:OnFocus(function(menu, b)
        b:SetMaterial("navbar_selection_bar")
        Game.PlaySound("mouse_over")
        BW_set_info(
            "^3Reset to Defaults",
            "Restore all " .. #BW_Settings .. " Bot Warfare settings back to their default values.",
            "Takes effect immediately in this lobby and saves to your config."
        )
    end)
    reset_btn:OnLeaveFocus(function(menu, b)
        b:SetMaterial("")
    end)
    reset_btn:OnClick(function(menu, b)
        Game.PlaySound("mouse_click")
        BW_reset_defaults()
    end)
    BW_add_item(screen, refs, reset_btn)

    -- Close button (bottom of sidebar)
    local close_btn = UI.Item.new()
    close_btn:SetRect(-52, 343, 178, 20, 1, 1)
    close_btn:SetType(UI.ItemType.Button)
    close_btn:SetFont(UI.Fonts.NormalFont)
    close_btn:SetTextScale(0.30)
    close_btn:SetTextOffset(8, 15)
    close_btn:SetTextInvertX(false)
    close_btn:SetText("^7  Back to Lobby")
    close_btn:OnFocus(function(menu, b)
        b:SetMaterial("navbar_selection_bar")
        Game.PlaySound("mouse_over")
        BW_set_info("^3Back to Lobby", "Close Bot Warfare settings and return to the Private Match lobby.", "All changes are already saved.")
    end)
    close_btn:OnLeaveFocus(function(menu, b)
        b:SetMaterial("")
    end)
    close_btn:OnClick(function(menu, b)
        Game.PlaySound("mouse_click")
        Game.CloseMenu(BW_MenuName)
    end)
    BW_add_item(screen, refs, close_btn)

    -- Right Pane: 15 reusable aligned Label | Control row slots (shown/hidden via SetRect, ZERO per-frame callbacks)
    BW_RowSlots = {}
    for slot_index = 1, BW_MaxRows do
        local idx = slot_index
        local y = 54 + ((idx - 1) * 21)

        local bg = BW_make_rect(screen, refs, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0)

        local function focus_row()
            if BW_ActiveTab == "updates" then
                BW_refresh_all()
            end
            local entry = BW_ActiveRows[idx]
            if entry == nil then
                return
            end
            if entry.kind == "preset" then
                BW_set_info("^3Preset: " .. entry.preset.label, entry.preset.desc1, entry.preset.desc2)
            elseif entry.kind == "action" then
                BW_set_info("^3" .. entry.action.label, entry.action.desc1, entry.action.desc2)
            elseif entry.kind == "info" then
                BW_set_info("^3" .. entry.label, entry.desc1 or "", entry.desc2 or "")
            elseif entry.kind == "setting" then
                BW_show_setting_info(entry.setting)
            end
        end

        -- Left label button (hover shows description; click toggles / steps +1 / applies preset)
        local label_btn = UI.Item.new()
        label_btn:SetRect(0, 0, 0, 0, 1, 1)
        label_btn:SetType(UI.ItemType.Button)
        label_btn:SetFont(UI.Fonts.NormalFont)
        label_btn:SetTextScale(0.31)
        label_btn:SetTextOffset(10, 15)
        label_btn:SetTextInvertX(false)
        label_btn:SetText("")
        label_btn:OnFocus(function(menu, b)
            if BW_ActiveRows[idx] == nil then
                return
            end
            b:SetMaterial("navbar_selection_bar")
            Game.PlaySound("mouse_over")
            focus_row()
        end)
        label_btn:OnLeaveFocus(function(menu, b)
            b:SetMaterial("")
        end)
        label_btn:OnClick(function(menu, b)
            local entry = BW_ActiveRows[idx]
            if entry == nil then
                return
            end
            Game.PlaySound("mouse_click")
            if entry.kind == "preset" then
                BW_apply_preset(entry.preset)
            elseif entry.kind == "action" then
                BW_run_action(entry.action)
            elseif entry.kind == "info" then
                BW_refresh_all()
                focus_row()
            else
                BW_step_slot(idx, 1)
            end
        end)
        BW_add_item(screen, refs, label_btn)

        -- Right-aligned ON/OFF pill (also used as APPLY button on Presets tab)
        local pill_btn = UI.Item.new()
        pill_btn:SetRect(0, 0, 0, 0, 1, 1)
        pill_btn:SetType(UI.ItemType.Button)
        pill_btn:SetFont(UI.Fonts.NormalFont)
        pill_btn:SetTextScale(0.31)
        pill_btn:SetTextOffset(30, 14)
        pill_btn:SetTextInvertX(false)
        pill_btn:SetText("")
        pill_btn:SetBackColor(0, 0, 0, 0)
        pill_btn:OnFocus(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot == nil or slot.mode ~= "pill" then
                return
            end
            b:SetBackColor(0.34, 0.44, 0.34, 0.96)
            Game.PlaySound("mouse_over")
            focus_row()
        end)
        pill_btn:OnLeaveFocus(function(menu, b)
            BW_refresh_row(idx)
        end)
        pill_btn:OnClick(function(menu, b)
            local entry = BW_ActiveRows[idx]
            if entry == nil then
                return
            end
            Game.PlaySound("mouse_click")
            if entry.kind == "preset" then
                BW_apply_preset(entry.preset)
            elseif entry.kind == "action" then
                BW_run_action(entry.action)
            elseif entry.kind == "info" then
                BW_refresh_all()
                focus_row()
            else
                BW_step_slot(idx, 1)
            end
        end)
        BW_add_item(screen, refs, pill_btn)

        -- Left stepper button "<"
        local prev_btn = UI.Item.new()
        prev_btn:SetRect(0, 0, 0, 0, 1, 1)
        prev_btn:SetType(UI.ItemType.Button)
        prev_btn:SetFont(UI.Fonts.NormalFont)
        prev_btn:SetTextScale(0.32)
        prev_btn:SetTextOffset(8, 14)
        prev_btn:SetTextInvertX(false)
        prev_btn:SetText("")
        prev_btn:SetBackColor(0, 0, 0, 0)
        prev_btn:OnFocus(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot == nil or slot.mode ~= "stepper" then
                return
            end
            b:SetBackColor(0.28, 0.42, 0.28, 0.96)
            Game.PlaySound("mouse_over")
            focus_row()
        end)
        prev_btn:OnLeaveFocus(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot ~= nil and slot.mode == "stepper" then
                b:SetBackColor(0.16, 0.19, 0.18, 0.90)
            else
                b:SetBackColor(0, 0, 0, 0)
            end
        end)
        prev_btn:OnClick(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot == nil or slot.mode ~= "stepper" then
                return
            end
            Game.PlaySound("mouse_click")
            BW_step_slot(idx, -1)
        end)
        BW_add_item(screen, refs, prev_btn)

        -- Center value display button (click steps forward +1)
        local val_btn = UI.Item.new()
        val_btn:SetRect(0, 0, 0, 0, 1, 1)
        val_btn:SetType(UI.ItemType.Button)
        val_btn:SetFont(UI.Fonts.NormalFont)
        val_btn:SetTextScale(0.30)
        val_btn:SetTextOffset(6, 14)
        val_btn:SetTextInvertX(false)
        val_btn:SetText("")
        val_btn:SetBackColor(0, 0, 0, 0)
        val_btn:OnFocus(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot == nil or (slot.mode ~= "stepper" and slot.mode ~= "info") then
                return
            end
            if slot.mode == "stepper" then
                b:SetBackColor(0.22, 0.30, 0.23, 0.94)
            else
                b:SetBackColor(0.14, 0.19, 0.17, 0.92)
            end
            Game.PlaySound("mouse_over")
            focus_row()
        end)
        val_btn:OnLeaveFocus(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot ~= nil and slot.mode == "stepper" then
                b:SetBackColor(0.12, 0.14, 0.13, 0.88)
            elseif slot ~= nil and slot.mode == "info" then
                b:SetBackColor(0.10, 0.13, 0.12, 0.88)
            else
                b:SetBackColor(0, 0, 0, 0)
            end
        end)
        val_btn:OnClick(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot == nil or (slot.mode ~= "stepper" and slot.mode ~= "info") then
                return
            end
            Game.PlaySound("mouse_click")
            if slot.mode == "info" then
                BW_refresh_all()
                focus_row()
            else
                BW_step_slot(idx, 1)
            end
        end)
        BW_add_item(screen, refs, val_btn)

        -- Right stepper button ">"
        local next_btn = UI.Item.new()
        next_btn:SetRect(0, 0, 0, 0, 1, 1)
        next_btn:SetType(UI.ItemType.Button)
        next_btn:SetFont(UI.Fonts.NormalFont)
        next_btn:SetTextScale(0.32)
        next_btn:SetTextOffset(8, 14)
        next_btn:SetTextInvertX(false)
        next_btn:SetText("")
        next_btn:SetBackColor(0, 0, 0, 0)
        next_btn:OnFocus(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot == nil or slot.mode ~= "stepper" then
                return
            end
            b:SetBackColor(0.28, 0.42, 0.28, 0.96)
            Game.PlaySound("mouse_over")
            focus_row()
        end)
        next_btn:OnLeaveFocus(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot ~= nil and slot.mode == "stepper" then
                b:SetBackColor(0.16, 0.19, 0.18, 0.90)
            else
                b:SetBackColor(0, 0, 0, 0)
            end
        end)
        next_btn:OnClick(function(menu, b)
            local slot = BW_RowSlots[idx]
            if slot == nil or slot.mode ~= "stepper" then
                return
            end
            Game.PlaySound("mouse_click")
            BW_step_slot(idx, 1)
        end)
        BW_add_item(screen, refs, next_btn)

        BW_RowSlots[idx] = {
            y = y,
            mode = "empty",
            bg = bg,
            label_btn = label_btn,
            pill_btn = pill_btn,
            prev_btn = prev_btn,
            val_btn = val_btn,
            next_btn = next_btn,
        }
    end

    -- Bottom Info Bar (live hover description)
    BW_make_rect(screen, refs, -56, 374, 624, 52, 1, 1, 0.10, 0.12, 0.11, 0.94)
    local sep_bot = UI.Item.new()
    sep_bot:SetRect(-56, 374, 624, 1, 1, 1)
    sep_bot:SetType(UI.ItemType.Image)
    sep_bot:SetMaterial("gradient_fadein")
    BW_add_item(screen, refs, sep_bot)

    BW_InfoTitleItem = BW_make_text(screen, refs, -44, 376, 600, 17, UI.Fonts.NormalFont, 0.32, 0, 14, false, "^3QUICK SETUP")
    BW_InfoDescItem = BW_make_text(screen, refs, -44, 392, 600, 16, UI.Fonts.NormalFont, 0.29, 0, 13, false, "Hover any setting or preset for a plain-English explanation.")
    BW_InfoDesc2Item = BW_make_text(screen, refs, -44, 407, 600, 16, UI.Fonts.NormalFont, 0.29, 0, 13, false, "Use < and > steppers or click ON/OFF pills to customize your match.")

    BW_Menus[BW_MenuName] = screen
    BW_MenuItems[BW_MenuName] = refs
    BW_RootBuilt = true
    return true
end

function BW_open_root()
    Game.OpenMenu(BW_MenuName)
end

function BW_Open()
    if BW_RootBuilt then
        BW_open_root()
    end
end

-- Plutonium registers UI.Menu objects while it calls each source file's Init.
-- Creating a menu later from a button callback does not add it to the registry.
function Init()
    BW_build_root()
end
