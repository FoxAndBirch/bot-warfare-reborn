-- Bot Warfare Reborn: standalone mouse-clickable In-Game Bot Menu.
-- Matches the Private Match Lobby menu's sleek two-column sidebar + live bottom
-- hover-description bar, renders in the client UI layer ABOVE gameplay and killcams,
-- captures mouse + ESC cleanly, and consumes 0 HUD slots & 0 localized-string slots.
-- Pure core Lua 5.3 + Game.* + UI.* (ZERO Lua stdlib, ZERO Game.GetDvarInt,
-- ZERO :IsVisible(), ZERO :SetPopup(true), 100% strict integer SetRect args).
-- Opened by bwded.dll ('openmenu bots_ingame') whenever the server increments bw_ig_open;
-- clicks reply via BW_IGMenu:ScriptResponse("bwig_*") -> _menu.gsc::menu_ig_watch().

BW_IGMenuName = "bots_ingame"
BW_IGMenu = nil
BW_IGRefs = {}

BW_IGVerItem = nil
BW_IGTabTitleItem = nil
BW_IGHdrItem = nil
BW_IGMsgItem = nil
BW_IGTargetItem = nil
BW_IGMapDataBtn = nil
BW_IGInfoTitleItem = nil
BW_IGInfoDesc1Item = nil
BW_IGInfoDesc2Item = nil

BW_IGTabBtns = {}
BW_IGRowBgs = {}
BW_IGRowLblBtns = {}
BW_IGRowDecBtns = {}
BW_IGRowMainBtns = {}
BW_IGRowIncBtns = {}

-- In-Game Next Map clickable grid widgets (shown strictly on Tab 7, hidden offscreen otherwise)
BW_IGNMBarAccent = nil
BW_IGNMBarBg = nil
BW_IGNMPickItem = nil
BW_IGNMModeBtns = {}
BW_IGNMP1Btn = nil
BW_IGNMP2Btn = nil
BW_IGNMCPrevBtn = nil
BW_IGNMP3Btn = nil
BW_IGNMCNextBtn = nil
BW_IGNMRandBtn = nil
BW_IGNMMapBtns = {}
BW_IGNMMapCoords = {}
BW_IGNMNowBtn = nil
BW_IGNMAfterBtn = nil
BW_IGNMLobbyBtn = nil
BW_IGNMAvailMaps = {}
BW_IGNMCustomMaps = {}

-- Canonical 41 built-in maps & 12 modes (matching bots_nextmatch.lua)
BW_IGNMMaps = {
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

BW_IGNMModes = {
    { id = "war", name = "Team Deathmatch", short = "TDM" },
    { id = "dom", name = "Domination", short = "Dom" },
    { id = "koth", name = "Headquarters", short = "HQ" },
    { id = "sd", name = "Search and Destroy", short = "S&D" },
    { id = "dd", name = "Demolition", short = "Demo" },
    { id = "conf", name = "Kill Confirmed", short = "Kill Conf" },
    { id = "ctf", name = "Capture the Flag", short = "CTF" },
    { id = "sab", name = "Sabotage", short = "Sabotage" },
    { id = "grnd", name = "Drop Zone", short = "Drop Zone" },
    { id = "tdef", name = "Team Defender", short = "Team Def" },
    { id = "infect", name = "Infected", short = "Infected" },
    { id = "dm", name = "Free-for-all", short = "FFA" },
}

-- Sidebar display order: Quick Setup -> 7 categories -> Presets -> conditional Next Map.
-- IDs match _menu.gsc::menu_ig_page_id(tab_idx): 0..9.
BW_IGTabs = {
    { id = 8, name = "Quick Setup", title = "QUICK SETUP", desc1 = "Most-used live bot controls in one place: difficulty, fill mode, chemistry,", desc2 = "personalities, Living Bots, buddy pairs, grenades, anti-air, and hearing." },
    { id = 0, name = "Bots", title = "BOTS & LOBBY", desc1 = "Adjust bot fill behavior, auto-kick rules, spectator counting, prematch", desc2 = "timers, and spawn a specific bot personality into the live match." },
    { id = 1, name = "Teams & Skill", title = "TEAMS & DIFFICULTY", desc1 = "Configure team assignment, custom Axis split, global & own-team skill,", desc2 = "Unc cameo chance, bot ranks & prestige, and per-team tier mixes." },
    { id = 2, name = "Loadouts & Gear", title = "LOADOUTS & GRENADES", desc1 = "Toggle riot shields, launchers, underbarrel tubes, stealth perks, mines,", desc2 = "deathstreaks, strike packages, counter-picking, grenades, and melee." },
    { id = 3, name = "Streaks & Sky", title = "KILLSTREAKS & SKY", desc1 = "Control bot killstreaks, piloted streaks, care packages, equipment targeting,", desc2 = "sky-shadow indoor cover, and dedicated anti-air responses." },
    { id = 4, name = "Personalities", title = "PERSONALITIES & CHAT", desc1 = "Tune bot archetypes, lobby chemistry, rare cameos, trash talk frequency,", desc2 = "chat replies, crossfire, or print/reroll everyone's personality live." },
    { id = 5, name = "Living & Squads", title = "LIVING BOTS & SQUADS", desc1 = "Control Living Bots moods, antics, teabagging, grudges, weapon envy,", desc2 = "buddy pairs, human wingmen, streak hunts, and flank route spread." },
    { id = 6, name = "Senses & Movement", title = "SENSES & MOVEMENT", desc1 = "Tune 3D hearing, quiet approaches, footsteps, smoke sight,", desc2 = "prone holds & dropshots, jumpshots, and combat duck & weave." },
    { id = 9, name = "Presets", title = "ONE-CLICK PRESETS", desc1 = "Instantly switch the match to Classic Casual, Sweaty Lobby, Pure Chaos,", desc2 = "or Tactical settings in a single click." },
    { id = 7, name = "Next Map", title = "NEXT MAP & MODE", desc1 = "Pick or randomize the next map and game mode right from the match:", desc2 = "switch immediately, queue it for match end, or return to Private Lobby." },
}

-- Rows per tab (1-indexed table matching tab_id + 1, so tab_id 0..9 -> indices 1..10).
-- Each row maps to its _menu.gsc row index (gsc_row 0..15) and reads bw_ig_v<gsc_row>.
BW_IGTabRows = {
    -- Tab 0 (index 1): Bots (man_bots) - Bot Target lives permanently in the top bar
    {
        { gsc_row = 1, kind = "step", label = "Fill Behavior", d1 = "How Bot Target counts players: fill to a total lobby size, keep fixed bots,", d2 = "or balance unequal human teams." },
        { gsc_row = 4, kind = "toggle", label = "Auto-Kick Extra Bots", d1 = "Automatically kick extra bots if players join above the fill target.", d2 = "Turn OFF to keep spawned bots even when new players join." },
        { gsc_row = 5, kind = "toggle", label = "Count Spectators for Fill", d1 = "Include spectating players when calculating how many slots are filled.", d2 = "Turn OFF so bots ignore spectators when filling teams." },
        { gsc_row = 6, kind = "step", label = "Wait for You Before Start", d1 = "Hold prematch until you load in and spawn or pick Spectator (next map).", d2 = "Auto waits on LAN sessions; set Off to start immediately." },
        { gsc_row = 7, kind = "step", label = "Match Start Countdown", d1 = "Override the pre-match countdown length once players are ready (next map).", d2 = "Game Default uses MW3's standard timer; Skip (0s) jumps straight in." },
        { gsc_row = 8, kind = "step", label = "Selected Personality", d1 = "Archetype used when Personalities is All Same, or when clicking ADD BOT below.", d2 = "Choose from 20 distinct playstyles from Rusher and Sniper to Streamer." },
        { gsc_row = 9, kind = "action", label = "Spawn Selected Personality Bot", btn = "^2ADD BOT", d1 = "Immediately add one bot with the Selected Personality into the live match.", d2 = "Available during active gameplay (disabled on the end-game hold screen)." },
    },
    -- Tab 1 (index 2): Teams & Skill (man_team)
    {
        { gsc_row = 0, kind = "step", label = "Bot Team Assignment", d1 = "Auto-Assign balances teams, Allies or Axis stacks one side,", d2 = "and Custom Split uses Bots Assigned to Axis below." },
        { gsc_row = 1, kind = "step", label = "Bots Assigned to Axis (Custom)", d1 = "Number of bots placed on Axis when Bot Team is set to Custom Split.", d2 = "Remaining bots are placed on Allies automatically." },
        { gsc_row = 3, kind = "toggle", label = "Force Bots Onto Team", d1 = "Keep bots locked on their assigned team even if teams look uneven.", d2 = "Useful for humans-vs-bots co-op setups." },
        { gsc_row = 4, kind = "toggle", label = "Team Count Mode", d1 = "Choose whether Custom Split counts everyone on a team or bots only.", d2 = "Set to Bots Only for fixed bot headcounts regardless of humans." },
        { gsc_row = 5, kind = "toggle", label = "Extra Bot Favors Fewer Humans", d1 = "When total bots are odd, give the extra bot to the team with fewer humans.", d2 = "Keeps mixed human-and-bot matches fairer." },
        { gsc_row = 6, kind = "step", label = "Bot Difficulty", d1 = "Global bot skill: Mixed, Rookie through Legend, Unc, Unfair, or Aim Only.", d2 = "Controls reaction timing, aim, burst habits, map sense, utility, and cover." },
        { gsc_row = 7, kind = "step", label = "Own-Team Difficulty", d1 = "Override difficulty for bots on your team (Same matches global Difficulty).", d2 = "Auto-ignored in FFA / Gun Game / OIC; infected bots follow enemy level." },
        { gsc_row = 15, kind = "step", label = "Unc Cameo in Mixed %", d1 = "Chance a Mixed-difficulty match includes calm, methodical Unc cameos (next map).", d2 = "Set 0% for pure 6-tier ladder rolls, or 100% every Mixed match." },
        { gsc_row = 8, kind = "step", label = "Bot Ranks", d1 = "How bot levels (1-80) and prestige emblems are assigned on the scoreboard.", d2 = "Match Difficulty scales badges to each bot's tier." },
        { gsc_row = 14, kind = "step", label = "Bot Prestige", d1 = "Override bot prestige emblems independently of level (new bots / next map).", d2 = "Match Rank / Auto follows each bot's difficulty bracket." },
        { gsc_row = 9, kind = "step", label = "Per-Team Mix Tier", d1 = "Select which skill tier to adjust for Axis and Allies counts below.", d2 = "Lets you hand-craft custom skill mixes on each team." },
        { gsc_row = 10, kind = "step", label = "Axis Count for Selected Tier", d1 = "Number of Axis bots assigned to the currently selected Per-Team Mix Tier.", d2 = "Applies live as bots refresh their tier assignments." },
        { gsc_row = 12, kind = "step", label = "Allies Count for Selected Tier", d1 = "Number of Allies bots assigned to the currently selected Per-Team Mix Tier.", d2 = "Applies live as bots refresh their tier assignments." },
    },
    -- Tab 2 (index 3): Loadouts & Gear (man_loadout)
    {
        { gsc_row = 0, kind = "toggle", label = "Riot Shields", d1 = "Allow bots to equip Riot Shields in their generated classes.", d2 = "Turn OFF for pure gunplay lobbies without shield users." },
        { gsc_row = 1, kind = "toggle", label = "Offensive Launchers", d1 = "Allow bots to carry RPGs, SMAWs, M320s, XM25s, and Javelins.", d2 = "Stinger anti-air launchers are controlled separately under Streaks & Sky." },
        { gsc_row = 2, kind = "toggle", label = "Underbarrel Grenade Launchers", d1 = "Allow bots to equip underbarrel M203 / GP-25 grenade launchers on rifles.", d2 = "Turn OFF for cleaner gunfights without noob-tube spam." },
        { gsc_row = 3, kind = "step", label = "Rocket & GL Usage", d1 = "Controls how often bots draw and fire RPGs, SMAWs, M320s, XM25s, and GLs.", d2 = "Off disables anti-player use (Masterkey shotguns and Stinger AA stay untouched)." },
        { gsc_row = 4, kind = "toggle", label = "Stealth Perks", d1 = "Allow bots to run Blind Eye, Assassin, and Dead Silence in stealth classes.", d2 = "Turn OFF if you want all bots visible to UAVs and streaks." },
        { gsc_row = 5, kind = "step", label = "Deathstreaks", d1 = "Off disables all, All allows every stock deathstreak, and No Cheese bans", d2 = "Final Stand, Martyrdom, and Dead Man's Hand." },
        { gsc_row = 6, kind = "toggle", label = "Support & Specialist Packages", d1 = "Allow bots to pick Support and Specialist strike packages in addition to Assault.", d2 = "Adds variety with UAVs, Ballistic Vests, EMPs, and Specialist rushers." },
        { gsc_row = 7, kind = "toggle", label = "Bots Change Class to Counter You", d1 = "Let bots adapt their class mid-match after dying repeatedly at the same range.", d2 = "For example, switching to a sniper or shotgun to counter your playstyle." },
        { gsc_row = 8, kind = "step", label = "Deaths Before Counter-Shift", d1 = "How many times a bot dies at one engagement range before adapting its class.", d2 = "Lower values make bots counter-pick faster." },
        { gsc_row = 9, kind = "toggle", label = "Bots Throw Grenades", d1 = "Master switch for bot grenades, flashbangs, concussions, and tactical gear.", d2 = "Turn OFF for pure weapons-only matches." },
        { gsc_row = 10, kind = "step", label = "Grenade Frequency", d1 = "Controls how frequently bots throw lethal and tactical grenades in combat.", d2 = "Moderate keeps utility realistic; Chaotic cranks up grenade pressure." },
        { gsc_row = 11, kind = "toggle", label = "Mines & C4", d1 = "Allow bots to equip Claymores, Bouncing Betties, and C4 on normal classes.", d2 = "Turn OFF to swap them to Frags (Infected survivor presets stay untouched)." },
        { gsc_row = 12, kind = "step", label = "Mines & C4 Usage", d1 = "Controls how actively bots plant Claymores/Betties and throw or detonate C4.", d2 = "Off disables mines & C4 without affecting Trophy, Radar, Scrambler, or TI." },
        { gsc_row = 13, kind = "toggle", label = "Bots Melee / Knife", d1 = "Allow bots to melee / panic-knife enemies in close quarters.", d2 = "Turn OFF if you want bots to rely strictly on guns up close." },
    },
    -- Tab 3 (index 4): Streaks & Sky (man_streaks)
    {
        { gsc_row = 0, kind = "toggle", label = "Bots Use Killstreaks", d1 = "Allow bots to call in earned Assault and Support killstreaks.", d2 = "Turn OFF for barebones gunplay without streaks." },
        { gsc_row = 1, kind = "toggle", label = "Bots Take Care Packages", d1 = "Allow bots to secure friendly care packages and steal unguarded enemy drops.", d2 = "Bots still check for nearby danger before capturing." },
        { gsc_row = 2, kind = "toggle", label = "Bots Shoot Streaks & Equipment", d1 = "Allow bots to shoot down enemy air support and destroy claymores and turrets.", d2 = "Turn OFF if you want your streaks and equipment left untouched." },
        { gsc_row = 3, kind = "toggle", label = "Bots Fly Predator / AC-130 / Reaper", d1 = "Allow bots to pilot remote streaks like Predator Missiles, Reapers, and AC-130s.", d2 = "Turn OFF to limit bots to autonomous AI streaks." },
        { gsc_row = 4, kind = "toggle", label = "Sky Shadow Cover & AA Awareness", d1 = "Bots take cover indoors and use roof shadows when enemy air support is up.", d2 = "Prevents bots from feeding kills to AC-130s, Choppers, and Reapers." },
        { gsc_row = 5, kind = "step", label = "Anti-Air Response", d1 = "How bots fight back against enemy helicopters and gunships: Off, LMG fire,", d2 = "or dedicated anti-air Sky Class launchers." },
        { gsc_row = 6, kind = "step", label = "Permanent Anti-Air Carriers %", d1 = "Percentage of bots carrying permanent anti-air launchers in their secondary slot.", d2 = "Higher values clear enemy UAVs and choppers much faster." },
    },
    -- Tab 4 (index 5): Personalities & Chat (man_persona)
    {
        { gsc_row = 0, kind = "step", label = "Personalities Mode", d1 = "Random gives each bot its own identity, All Same uses Selected Personality,", d2 = "and Off runs uniform stock-style bots." },
        { gsc_row = 1, kind = "toggle", label = "Names Pick Personalities", d1 = "Match each bot's personality archetype to its gamertag (Rushers, Snipers, etc.).", d2 = "Turn OFF for completely random name-to-archetype pairings." },
        { gsc_row = 2, kind = "step", label = "Lobby Chemistry", d1 = "Sets the overall pacing and tactical mood of the lobby (applies next map).", d2 = "Auto rolls a fresh chemistry each match: Balanced, Blitz, Tactical, Chaos, Siege." },
        { gsc_row = 3, kind = "step", label = "Matches with a Streamer %", d1 = "Chance that a match includes a Streamer personality bot (applies next map).", d2 = "Set to 0% to disable Streamer spawns." },
        { gsc_row = 4, kind = "step", label = "Matches with a Femboy %", d1 = "Chance that a match includes a Femboy personality bot (applies next map).", d2 = "Default 10% keeps it an occasional cameo; set 0% to turn off." },
        { gsc_row = 5, kind = "step", label = "Matches with an Actual Bot %", d1 = "Chance that a match includes an Actual Bot personality cameo (applies next map).", d2 = "Set to 0% to disable Actual Bot spawns, or 100% for every match." },
        { gsc_row = 6, kind = "toggle", label = "Personality Trash Talk", d1 = "Enable in-game personality trash talk, callouts, and kill reactions in chat.", d2 = "Turn OFF for silent matches with no bot chat messages." },
        { gsc_row = 7, kind = "step", label = "How Much Bots Talk (x)", d1 = "Overall multiplier for how often bots send chat messages during a match.", d2 = "Set to 0.0 (Muted) to silence bot chat without changing other flags." },
        { gsc_row = 8, kind = "step", label = "Quiet Time Between Messages (s)", d1 = "Minimum quiet time in seconds between any two bot chat messages.", d2 = "Raise this if chat scrolls too fast in 18-player matches." },
        { gsc_row = 9, kind = "toggle", label = "Bots Reply to Your Chat", d1 = "Allow bots to read and reply directly to messages you type in game chat.", d2 = "Bots respond in character based on their personality." },
        { gsc_row = 10, kind = "step", label = "Reply Chance %", d1 = "Percentage chance that a bot replies when you send a message in chat.", d2 = "Higher values make bots respond almost every time you talk." },
        { gsc_row = 11, kind = "toggle", label = "Bots Answer Each Other", d1 = "Allow bots to banter back and forth with each other after kills and streaks.", d2 = "Makes the lobby feel like an active public match." },
        { gsc_row = 12, kind = "step", label = "Crossfire Answer Chance %", d1 = "Percentage chance that another bot chimes in after a bot sends banter.", d2 = "Lower values keep crossfire occasional and punchy." },
        { gsc_row = 13, kind = "action", label = "Show Who Is Who", btn = "^2PRINT ROSTER", d1 = "Print every active bot's current personality archetype to the in-game feed.", d2 = "Available during active gameplay." },
        { gsc_row = 14, kind = "action", label = "Reroll Everyone's Personality", btn = "^3REROLL ALL", d1 = "Immediately re-randomize personalities for every bot currently in the match.", d2 = "Available during active gameplay." },
    },
    -- Tab 5 (index 6): Living Bots & Squads (man_living)
    {
        { gsc_row = 0, kind = "toggle", label = "Living Bots (Grudges, Moods, Banter)", d1 = "Master switch for Living Bots: dynamic moods, grudges, momentum, and banter.", d2 = "Turn OFF for simpler classic bot behavior." },
        { gsc_row = 1, kind = "toggle", label = "All Antics", d1 = "Master switch for playful bot antics such as teabagging, grudges, and envy.", d2 = "Turn OFF for strictly businesslike bots." },
        { gsc_row = 2, kind = "toggle", label = "Teabagging", d1 = "Allow cocky bot personalities to occasionally teabag after winning a duel.", d2 = "Only affects personalities inclined to taunt." },
        { gsc_row = 3, kind = "toggle", label = "Grudges & Nemeses", d1 = "Bots remember players who repeatedly kill them and form temporary rivalries.", d2 = "Rivals prioritize hunting down their nemesis." },
        { gsc_row = 4, kind = "step", label = "Max Bots Hunting One Player", d1 = "Maximum number of enemy bots that can hold a grudge against one player at once.", d2 = "Keeps rivalries fun without the whole team tunneling you." },
        { gsc_row = 5, kind = "toggle", label = "Copycat Weapon Envy", d1 = "When ON, bots who keep dying to your weapon may copy your gun on next spawn.", d2 = "OFF by default so bots stick to their own archetypes." },
        { gsc_row = 6, kind = "step", label = "Deaths Before Copying Your Gun", d1 = "How many deaths to your gun before a bot copies it (when Envy is ON).", d2 = "Lower values trigger copycat spawns sooner." },
        { gsc_row = 7, kind = "toggle", label = "All Squad & Rival Behaviour", d1 = "Master switch for squad teamwork, buddy pairs, and coordinated streak hunts.", d2 = "Turn OFF to make every bot play solo." },
        { gsc_row = 8, kind = "toggle", label = "Buddy Pairs", d1 = "Pair friendly bots together so they push lanes, watch flanks, and trade kills.", d2 = "Creates much more believable team movement." },
        { gsc_row = 9, kind = "toggle", label = "Bots Pair With You (Wingman)", d1 = "Allow a friendly bot to act as your personal wingman and cover your pushes.", d2 = "Turn OFF if you prefer roaming completely solo." },
        { gsc_row = 10, kind = "toggle", label = "Gang Up on a Killstreak", d1 = "Enemy bots coordinate to hunt down players on a hot killstreak.", d2 = "Adds tension when you get close to big streaks." },
        { gsc_row = 11, kind = "step", label = "Killstreak That Starts Hunt", d1 = "Killstreak count that triggers enemy bots to organize a hunt.", d2 = "Default 5 kicks in right as players reach mid-tier streaks." },
        { gsc_row = 12, kind = "step", label = "Bots That Join the Hunt", d1 = "Maximum number of enemy bots that break off to hunt a streaking player.", d2 = "Higher values send a heavier squad after you." },
        { gsc_row = 13, kind = "step", label = "Route & Flank Spread %", d1 = "How wide teams fan out across outer lanes and flank routes (0% direct, 100% wide).", d2 = "Raise to 70%-100% in big lobbies; bomb defuses still rush directly." },
        { gsc_row = 14, kind = "step", label = "Moving Pre-ADS", d1 = "How often bots aim down sights while moving toward corners or threats.", d2 = "Off sprints in hipfire; Corners aims only at hot corners; Normal is default." },
    },
    -- Tab 6 (index 7): Senses & Movement (man_senses)
    {
        { gsc_row = 0, kind = "toggle", label = "Hearing & Suppression", d1 = "Master switch for bot hearing (footsteps, gunfire) and near-miss awareness.", d2 = "Turn OFF if you want bots relying strictly on line of sight." },
        { gsc_row = 1, kind = "toggle", label = "Directional 3D Hearing", d1 = "Use directional 3D audio propagation through doorways, corners, and landings.", d2 = "Gives bots realistic sound awareness without wallhacking." },
        { gsc_row = 2, kind = "toggle", label = "Quiet Corner Approaches", d1 = "Bots slow down, crouch, and slice corners quietly when stalking nearby enemies.", d2 = "Makes close-quarters duels and S&D rounds far smarter." },
        { gsc_row = 3, kind = "step", label = "Footstep Hearing Threshold", d1 = "Footstep loudness threshold required for bots to hear movement (lower hears more).", d2 = "Default 100 balances sprint audibility vs crouching stealth." },
        { gsc_row = 4, kind = "step", label = "Dead Silence Footstep Volume %", d1 = "Footstep loudness percentage for players running Dead Silence / SitRep stealth.", d2 = "Lower values make Dead Silence much harder for bots to hear." },
        { gsc_row = 5, kind = "step", label = "Nearby Gunfire Masking %", d1 = "How much nearby gunfire raises the footstep hearing threshold (%).", d2 = "Higher values let you mask your footsteps during loud firefights." },
        { gsc_row = 6, kind = "step", label = "Gunfire Masks Footsteps (ms)", d1 = "Duration in milliseconds that loud gunfire masks nearby footsteps.", d2 = "Simulates ears ringing after nearby shots or explosions." },
        { gsc_row = 7, kind = "step", label = "Gunshot Hearing Radius", d1 = "Maximum distance in map units at which bots react to unsuppressed gunfire.", d2 = "Default 2200 covers most medium-to-large map lanes." },
        { gsc_row = 8, kind = "step", label = "Silenced Gunshot Radius", d1 = "Maximum distance in map units at which bots hear suppressed weapons.", d2 = "Default 800 keeps silencers effective at medium and long range." },
        { gsc_row = 9, kind = "step", label = "Near-Miss Snap Radius", d1 = "Distance in units within which whizzing bullets snap a bot's attention.", d2 = "Higher values make bots react faster to missed shots." },
        { gsc_row = 10, kind = "step", label = "Smoke Point-Blank Sight", d1 = "Point-blank distance in units within which bots can spot enemies in smoke.", d2 = "Default 100 u allows close-range awareness; set 0 for total smoke blindness." },
        { gsc_row = 11, kind = "step", label = "Bot Prone Use", d1 = "How often bots go prone holding angles, rooftops, and objectives plus dropshots.", d2 = "Off disables angle/objective prone and dropshots; High raises prone holds." },
        { gsc_row = 12, kind = "step", label = "Jump-Shots & Jump-Clearing", d1 = "How often aggressive bots jumpshot in gunfights and jump-peek hot corners.", d2 = "Off disables bot jumpshots & corner jump-peeks; High boosts agile roles." },
        { gsc_row = 13, kind = "step", label = "Combat Duck & Weave", d1 = "How often skilled bots duck and crouch-strafe during open gunfights.", d2 = "Off keeps strafes upright; scales by difficulty (absent on Rookie)." },
        { gsc_row = 14, kind = "step", label = "Angle Holding & Patience", d1 = "How long bots hold sightlines and cutoffs before rotating when lanes go quiet.", d2 = "Off stops proactive camping (keeps obj defense); Patient holds hot lanes longer." },
    },
    -- Tab 7 (index 8): Next Map (nextmatch) - rendered by the full clickable map & mode grid
    {},
    -- Tab 8 (index 9): Quick Setup (quick) -> mapped 0..11 in _menu.gsc::menu_ig_quick_target
    {
        { gsc_row = 0, kind = "step", label = "Fill Behavior", d1 = "How Bot Target counts players: Total Players, Fixed Bots, or Balance Humans.", d2 = "Use the - / + Bot Target bar above to adjust headcount live." },
        { gsc_row = 1, kind = "step", label = "Bot Difficulty", d1 = "Global bot skill: Mixed, Rookie through Legend, Unc, Unfair, or Aim Only.", d2 = "Changes take effect immediately on live bots." },
        { gsc_row = 2, kind = "step", label = "Own-Team Difficulty", d1 = "Override difficulty for bots on your team (Same matches global Difficulty).", d2 = "Auto-ignored in FFA / Gun Game / OIC; infected bots follow enemy level." },
        { gsc_row = 3, kind = "step", label = "Lobby Chemistry", d1 = "Overall pacing & tactical mood (applies next map): Auto, Balanced, Blitz,", d2 = "Tactical Crossfire, Powder-Keg Chaos, or Siege Clash." },
        { gsc_row = 4, kind = "step", label = "Personalities Mode", d1 = "Random gives each bot its own identity, All Same uses Selected Personality,", d2 = "and Off runs uniform stock-style bots." },
        { gsc_row = 5, kind = "toggle", label = "Living Bots (Grudges & Moods)", d1 = "Master switch for Living Bots: dynamic moods, grudges, momentum, and banter.", d2 = "Turn OFF for simpler classic bot behavior." },
        { gsc_row = 6, kind = "toggle", label = "Buddy Pairs", d1 = "Pair friendly bots together so they push lanes, watch flanks, and trade kills.", d2 = "Creates much more believable team movement." },
        { gsc_row = 7, kind = "step", label = "Grenade Frequency", d1 = "Controls how frequently bots throw lethal and tactical grenades in combat.", d2 = "Moderate keeps utility realistic; Chaotic cranks up grenade pressure." },
        { gsc_row = 8, kind = "step", label = "Anti-Air Response", d1 = "How bots fight back against enemy helicopters and gunships: Off, LMG fire,", d2 = "or dedicated anti-air Sky Class launchers." },
        { gsc_row = 9, kind = "toggle", label = "Personality Trash Talk", d1 = "Enable in-game personality trash talk, callouts, and kill reactions in chat.", d2 = "Turn OFF for silent matches with no bot chat messages." },
        { gsc_row = 10, kind = "toggle", label = "Directional 3D Hearing", d1 = "Use directional 3D audio propagation through doorways, corners, and landings.", d2 = "Gives bots realistic sound awareness without wallhacking." },
        { gsc_row = 11, kind = "step", label = "Route & Flank Spread %", d1 = "How wide teams fan out across outer lanes and flank routes (0% direct, 100% wide).", d2 = "Raise to 70%-100% in big lobbies; bomb defuses still rush directly." },
    },
    -- Tab 9 (index 10): Presets (presets)
    {
        { gsc_row = 0, kind = "preset", label = "Classic Casual", btn = "^2APPLY", cmd = "bwig_preset_0", d1 = "Relaxed 6v6 MW3 pub feel: Casual bots, balanced chemistry, moderate grenades,", d2 = "living banter, buddy pairs, and all classic loadouts & killstreaks enabled." },
        { gsc_row = 1, kind = "preset", label = "Sweaty Lobby", btn = "^2APPLY", cmd = "bwig_preset_1", d1 = "Fast, sharp competitive 6v6: Legend skill, Turf-War Blitz pace, counter-picking,", d2 = "sharp hearing, 50% anti-air, and no shields, tubes, launchers, or deathstreaks." },
        { gsc_row = 2, kind = "preset", label = "Pure Chaos", btn = "^2APPLY", cmd = "bwig_preset_2", d1 = "Full 18-player mayhem: Mixed skill, Powder-Keg Chaos chemistry, chaotic grenades,", d2 = "chatty 2x banter, max grudges & streak hunts, and every explosive & streak ON." },
        { gsc_row = 3, kind = "preset", label = "Tactical", btn = "^2APPLY", cmd = "bwig_preset_3", d1 = "Methodical, grounded firefights: Veteran skill, Tactical Crossfire, quiet approaches,", d2 = "wingman buddy pairs, stealth perks, no chat spam, no teabagging or deathstreaks." },
    },
}

BW_IGState = {
    frame_counter = 0,
    ready_gen = "",
    tab = 8,
    pending_tab = -1,
    pending_tab_frames = 0,
    nm_shown = false,
    nm_page = 1,
    nm_custom_page = 1,
    nm_manual_page = false,
    nm_sel_map_id = "",
    nm_sel_map_name = "",
    nm_sel_mode_id = "",
    nm_sel_mode_name = "",
    nm_cur_map_id = "",
    nm_cur_map_name = "",
    nm_pending_map_id = "",
    nm_pending_map_frames = 0,
    nm_pending_mode_id = "",
    nm_pending_mode_frames = 0,
    last_ver = nil,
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
    if s == "8" then return 8 end
    if s == "9" then return 9 end
    return 8
end

local function bw_ig_find_tab(tab_id)
    for i = 1, #BW_IGTabs do
        if BW_IGTabs[i].id == tab_id then
            return BW_IGTabs[i]
        end
    end
    return BW_IGTabs[1]
end

local function bw_ig_set_info(title, d1, d2)
    if BW_IGInfoTitleItem ~= nil then
        BW_IGInfoTitleItem:SetText(title or "")
    end
    if BW_IGInfoDesc1Item ~= nil then
        BW_IGInfoDesc1Item:SetText(d1 or "")
    end
    if BW_IGInfoDesc2Item ~= nil then
        BW_IGInfoDesc2Item:SetText(d2 or "")
    end
end

local function bw_ig_show_tab_info(tab_id)
    local t = bw_ig_find_tab(tab_id)
    if t ~= nil then
        bw_ig_set_info("^3" .. t.title, t.desc1, t.desc2)
    end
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
    local cur_tab = bw_ig_find_tab(BW_IGState.tab)
    if BW_IGTabTitleItem ~= nil and cur_tab ~= nil then
        BW_IGTabTitleItem:SetText("^3" .. cur_tab.title)
    end
    for i = 1, #BW_IGTabs do
        local btn = BW_IGTabBtns[i]
        local entry = BW_IGTabs[i]
        if btn ~= nil and entry ~= nil then
            if entry.id == 7 and not show_nm then
                btn:SetRect(-9999, -9999, 1, 1, 2, 2)
            else
                local ty = -142 + ((i - 1) * 23)
                if i >= 2 and i < 9 then
                    ty = ty + 5
                elseif i >= 9 then
                    ty = ty + 11
                end
                btn:SetRect(-304, ty, 140, 21, 2, 2)
                if entry.id == BW_IGState.tab then
                    btn:SetBackColor(0.16, 0.36, 0.19, 0.96)
                    btn:SetText("^2> " .. entry.name)
                else
                    btn:SetBackColor(0.09, 0.12, 0.10, 0.88)
                    btn:SetText("^7  " .. entry.name)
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

local function bw_ig_focus_slot(slot)
    local row = bw_ig_row_entry(slot)
    if row == nil then
        return
    end
    local title = "^3" .. row.label
    if row.kind == "preset" then
        title = "^3Preset: " .. row.label
    end
    bw_ig_set_info(title, row.d1 or "", row.d2 or "")
end

local function bw_ig_style_slot(slot, hovered_part)
    local bg = BW_IGRowBgs[slot]
    local lbl = BW_IGRowLblBtns[slot]
    local dec_b = BW_IGRowDecBtns[slot]
    local main_b = BW_IGRowMainBtns[slot]
    local inc_b = BW_IGRowIncBtns[slot]
    local row = bw_ig_row_entry(slot)
    local ry = -142 + (slot - 1) * 20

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

    bg:SetRect(-150, ry, 454, 19, 2, 2)
    if (slot % 2) == 1 then
        bg:SetBackColor(0.10, 0.12, 0.11, 0.62)
    else
        bg:SetBackColor(0.06, 0.08, 0.07, 0.46)
    end

    lbl:SetRect(-148, ry, 248, 19, 2, 2)
    if hovered_part == "lbl" then
        lbl:SetBackColor(0.16, 0.24, 0.18, 0.84)
    else
        lbl:SetBackColor(0.0, 0.0, 0.0, 0.0)
    end
    lbl:SetText("^7" .. row.label)

    if row.kind == "info" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(104, ry + 1, 196, 17, 2, 2)
        main_b:SetTextOffset(8, 13)
        main_b:SetBackColor(0.09, 0.13, 0.11, 0.90)
        if val == "" then
            main_b:SetText("^7...")
        else
            main_b:SetText("^2" .. val)
        end
    elseif row.kind == "step" then
        dec_b:SetRect(104, ry + 1, 24, 17, 2, 2)
        if hovered_part == "dec" then
            dec_b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        else
            dec_b:SetBackColor(0.13, 0.18, 0.15, 0.94)
        end
        dec_b:SetText("^7<")

        main_b:SetRect(130, ry + 1, 144, 17, 2, 2)
        main_b:SetTextOffset(8, 13)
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

        inc_b:SetRect(276, ry + 1, 24, 17, 2, 2)
        if hovered_part == "inc" then
            inc_b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        else
            inc_b:SetBackColor(0.13, 0.18, 0.15, 0.94)
        end
        inc_b:SetText("^7>")
    elseif row.kind == "toggle" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(176, ry + 1, 124, 17, 2, 2)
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
                main_b:SetBackColor(0.24, 0.25, 0.26, 0.96)
            else
                main_b:SetBackColor(0.14, 0.15, 0.16, 0.94)
            end
            main_b:SetText("^7" .. disp)
        end
    elseif row.kind == "nm_now" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(176, ry + 1, 124, 17, 2, 2)
        main_b:SetTextOffset(12, 13)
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
        main_b:SetRect(176, ry + 1, 124, 17, 2, 2)
        main_b:SetTextOffset(12, 13)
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
        main_b:SetRect(176, ry + 1, 124, 17, 2, 2)
        main_b:SetTextOffset(12, 13)
        if hovered_part == "main" then
            main_b:SetBackColor(0.44, 0.30, 0.13, 0.98)
        else
            main_b:SetBackColor(0.32, 0.21, 0.09, 0.96)
        end
        main_b:SetText("^3BACK TO LOBBY")
    elseif row.kind == "preset" then
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(176, ry + 1, 124, 17, 2, 2)
        main_b:SetTextOffset(36, 13)
        if hovered_part == "main" then
            main_b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        else
            main_b:SetBackColor(0.15, 0.38, 0.18, 0.94)
        end
        main_b:SetText(row.btn or "^2APPLY")
    else
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetRect(176, ry + 1, 124, 17, 2, 2)
        main_b:SetTextOffset(12, 13)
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

local function bw_ig_nm_is_stock(map_id)
    for i = 1, #BW_IGNMMaps do
        if BW_IGNMMaps[i].id == map_id then
            return true
        end
    end
    return false
end

local function bw_ig_nm_p1_count()
    local n = #BW_IGNMAvailMaps
    if n <= 27 then
        return n
    end
    if n == 41 then
        return 23
    end
    return (n + 1) // 2
end

local function bw_ig_nm_custom_pages()
    local n = #BW_IGNMCustomMaps
    if n <= 0 then
        return 0
    end
    return (n + 26) // 27
end

local function bw_ig_nm_reload_maps()
    local use_filter = (Game.GetDvarString("bw_stock_map_filter") == "1")
    local avail = {}
    if use_filter then
        for i = 1, #BW_IGNMMaps do
            local e = BW_IGNMMaps[i]
            if Game.GetDvarString("bw_nm_miss_" .. e.id) ~= "1" then
                avail[#avail + 1] = e
            end
        end
    end
    if #avail == 0 then
        for i = 1, #BW_IGNMMaps do
            avail[i] = BW_IGNMMaps[i]
        end
    end
    BW_IGNMAvailMaps = avail
    if #BW_IGNMAvailMaps <= 27 and BW_IGState.nm_page == 2 then
        BW_IGState.nm_page = 1
    end

    local custom = {}
    local seen = {}
    for i = 1, 162 do
        local id = Game.GetDvarString("bw_usermap_" .. i)
        if id == nil or id == "" then
            break
        end
        if not seen[id] and not bw_ig_nm_is_stock(id) then
            seen[id] = true
            local lbl = Game.GetDvarString("bw_usermap_label_" .. i)
            if lbl == nil or lbl == "" then
                lbl = id
            end
            custom[#custom + 1] = { id = id, name = lbl }
        end
    end
    BW_IGNMCustomMaps = custom
    local cpages = bw_ig_nm_custom_pages()
    if cpages == 0 then
        BW_IGState.nm_custom_page = 1
        if BW_IGState.nm_page == 3 then
            BW_IGState.nm_page = 1
        end
    elseif BW_IGState.nm_custom_page < 1 then
        BW_IGState.nm_custom_page = 1
    elseif BW_IGState.nm_custom_page > cpages then
        BW_IGState.nm_custom_page = cpages
    end
end

local function bw_ig_nm_find_page(map_id)
    local p1 = bw_ig_nm_p1_count()
    for i = 1, #BW_IGNMAvailMaps do
        if BW_IGNMAvailMaps[i].id == map_id then
            if i <= p1 then
                return 1, 1
            end
            return 2, 1
        end
    end
    for i = 1, #BW_IGNMCustomMaps do
        if BW_IGNMCustomMaps[i].id == map_id then
            return 3, ((i - 1) // 27) + 1
        end
    end
    return 1, 1
end

local function bw_ig_nm_entry_for_slot(slot)
    if BW_IGState.nm_page == 3 then
        local off = (BW_IGState.nm_custom_page - 1) * 27
        return BW_IGNMCustomMaps[off + slot]
    end
    local p1 = bw_ig_nm_p1_count()
    if BW_IGState.nm_page == 2 then
        return BW_IGNMAvailMaps[p1 + slot]
    end
    if slot > p1 then
        return nil
    end
    return BW_IGNMAvailMaps[slot]
end

local function bw_ig_nm_style_mode(idx, hovered)
    local btn = BW_IGNMModeBtns[idx]
    local entry = BW_IGNMModes[idx]
    if btn == nil or entry == nil then
        return
    end
    if BW_IGState.tab ~= 7 then
        btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        return
    end
    local row = (idx - 1) // 6
    local col = (idx - 1) % 6
    btn:SetRect(-150 + col * 76, -116 + row * 20, 73, 18, 2, 2)
    local active = (entry.id == BW_IGState.nm_sel_mode_id)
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

local function bw_ig_nm_style_map_slot(slot, hovered)
    local btn = BW_IGNMMapBtns[slot]
    local c = BW_IGNMMapCoords[slot]
    if btn == nil or c == nil then
        return
    end
    if BW_IGState.tab ~= 7 then
        btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        return
    end
    local entry = bw_ig_nm_entry_for_slot(slot)
    if entry == nil then
        btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        return
    end
    btn:SetRect(c.x, c.y, c.w, c.h, 2, 2)
    local selected = (entry.id == BW_IGState.nm_sel_map_id)
    local current = (entry.id == BW_IGState.nm_cur_map_id)
    if selected then
        if hovered then
            btn:SetBackColor(0.22, 0.58, 0.26, 0.98)
        else
            btn:SetBackColor(0.16, 0.48, 0.20, 0.96)
        end
        if current then
            btn:SetText("^2> ^7" .. entry.name .. " ^7(Now)")
        else
            btn:SetText("^2> ^7" .. entry.name)
        end
    elseif current then
        if hovered then
            btn:SetBackColor(0.21, 0.27, 0.18, 0.96)
        else
            btn:SetBackColor(0.13, 0.17, 0.12, 0.94)
        end
        btn:SetText("^3" .. entry.name .. " ^7(Now)")
    else
        if hovered then
            btn:SetBackColor(0.18, 0.25, 0.20, 0.96)
        else
            btn:SetBackColor(0.09, 0.12, 0.11, 0.92)
        end
        btn:SetText("^7" .. entry.name)
    end
end

local function bw_ig_nm_style_page_bar()
    if BW_IGState.tab ~= 7 then
        if BW_IGNMP1Btn ~= nil then BW_IGNMP1Btn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMP2Btn ~= nil then BW_IGNMP2Btn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMCPrevBtn ~= nil then BW_IGNMCPrevBtn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMP3Btn ~= nil then BW_IGNMP3Btn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMCNextBtn ~= nil then BW_IGNMCNextBtn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMRandBtn ~= nil then BW_IGNMRandBtn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        return
    end
    local avail_n = #BW_IGNMAvailMaps
    local p1_n = bw_ig_nm_p1_count()
    local p2_n = avail_n - p1_n
    local custom_n = #BW_IGNMCustomMaps
    local cpages = bw_ig_nm_custom_pages()
    local full_cat = (avail_n == 41)

    if BW_IGNMRandBtn ~= nil then
        BW_IGNMRandBtn:SetRect(214, -74, 90, 20, 2, 2)
        BW_IGNMRandBtn:SetBackColor(0.24, 0.22, 0.10, 0.94)
        BW_IGNMRandBtn:SetText("^3RANDOM MAP")
    end

    local lbl1 = "A-L (23)"
    if not full_cat then
        lbl1 = "Maps (" .. p1_n .. ")"
    end
    local lbl2 = "M-V (18)"
    if not full_cat then
        lbl2 = "P2 (" .. p2_n .. ")"
    end

    if p2_n > 0 and custom_n > 0 then
        BW_IGNMP1Btn:SetRect(-150, -74, 86, 20, 2, 2)
        if BW_IGState.nm_page == 1 then
            BW_IGNMP1Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
            BW_IGNMP1Btn:SetText("^2" .. lbl1)
        else
            BW_IGNMP1Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
            BW_IGNMP1Btn:SetText("^7" .. lbl1)
        end
        BW_IGNMP2Btn:SetRect(-61, -74, 86, 20, 2, 2)
        if BW_IGState.nm_page == 2 then
            BW_IGNMP2Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
            BW_IGNMP2Btn:SetText("^2" .. lbl2)
        else
            BW_IGNMP2Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
            BW_IGNMP2Btn:SetText("^7" .. lbl2)
        end
        if cpages > 1 then
            BW_IGNMCPrevBtn:SetRect(29, -74, 20, 20, 2, 2)
            BW_IGNMCPrevBtn:SetBackColor(0.12, 0.18, 0.14, 0.94)
            BW_IGNMP3Btn:SetRect(51, -74, 136, 20, 2, 2)
            BW_IGNMCNextBtn:SetRect(189, -74, 20, 20, 2, 2)
            BW_IGNMCNextBtn:SetBackColor(0.12, 0.18, 0.14, 0.94)
            local cl = "CUSTOM " .. BW_IGState.nm_custom_page .. "/" .. cpages .. " (" .. custom_n .. ")"
            if BW_IGState.nm_page == 3 then
                BW_IGNMP3Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_IGNMP3Btn:SetText("^2" .. cl)
            else
                BW_IGNMP3Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_IGNMP3Btn:SetText("^7" .. cl)
            end
        else
            BW_IGNMCPrevBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
            BW_IGNMCNextBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
            BW_IGNMP3Btn:SetRect(29, -74, 180, 20, 2, 2)
            local cl = "CUSTOM (" .. custom_n .. ")"
            if BW_IGState.nm_page == 3 then
                BW_IGNMP3Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_IGNMP3Btn:SetText("^2" .. cl)
            else
                BW_IGNMP3Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_IGNMP3Btn:SetText("^7" .. cl)
            end
        end
    elseif p2_n > 0 then
        BW_IGNMP1Btn:SetRect(-150, -74, 176, 20, 2, 2)
        if BW_IGState.nm_page == 1 then
            BW_IGNMP1Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
            BW_IGNMP1Btn:SetText("^2PAGE 1: ^7" .. lbl1)
        else
            BW_IGNMP1Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
            BW_IGNMP1Btn:SetText("^7PAGE 1: " .. lbl1)
        end
        BW_IGNMP2Btn:SetRect(32, -74, 176, 20, 2, 2)
        if BW_IGState.nm_page == 2 then
            BW_IGNMP2Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
            BW_IGNMP2Btn:SetText("^2PAGE 2: ^7" .. lbl2)
        else
            BW_IGNMP2Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
            BW_IGNMP2Btn:SetText("^7PAGE 2: " .. lbl2)
        end
        BW_IGNMCPrevBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
        BW_IGNMP3Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        BW_IGNMCNextBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
    elseif custom_n > 0 then
        BW_IGNMP1Btn:SetRect(-150, -74, 140, 20, 2, 2)
        if BW_IGState.nm_page == 1 then
            BW_IGNMP1Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
            BW_IGNMP1Btn:SetText("^2BUILT-IN (" .. avail_n .. ")")
        else
            BW_IGNMP1Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
            BW_IGNMP1Btn:SetText("^7BUILT-IN (" .. avail_n .. ")")
        end
        BW_IGNMP2Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        if cpages > 1 then
            BW_IGNMCPrevBtn:SetRect(-4, -74, 22, 20, 2, 2)
            BW_IGNMCPrevBtn:SetBackColor(0.12, 0.18, 0.14, 0.94)
            BW_IGNMP3Btn:SetRect(20, -74, 164, 20, 2, 2)
            BW_IGNMCNextBtn:SetRect(186, -74, 22, 20, 2, 2)
            BW_IGNMCNextBtn:SetBackColor(0.12, 0.18, 0.14, 0.94)
            local cl = "CUSTOM " .. BW_IGState.nm_custom_page .. "/" .. cpages .. " (" .. custom_n .. ")"
            if BW_IGState.nm_page == 3 then
                BW_IGNMP3Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_IGNMP3Btn:SetText("^2" .. cl)
            else
                BW_IGNMP3Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_IGNMP3Btn:SetText("^7" .. cl)
            end
        else
            BW_IGNMCPrevBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
            BW_IGNMCNextBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
            BW_IGNMP3Btn:SetRect(-4, -74, 212, 20, 2, 2)
            local cl = "CUSTOM (" .. custom_n .. ")"
            if BW_IGState.nm_page == 3 then
                BW_IGNMP3Btn:SetBackColor(0.16, 0.46, 0.20, 0.96)
                BW_IGNMP3Btn:SetText("^2" .. cl)
            else
                BW_IGNMP3Btn:SetBackColor(0.10, 0.14, 0.12, 0.90)
                BW_IGNMP3Btn:SetText("^7" .. cl)
            end
        end
    else
        BW_IGNMP1Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        BW_IGNMP2Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        BW_IGNMCPrevBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
        BW_IGNMP3Btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        BW_IGNMCNextBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
    end
end

local function bw_ig_nm_style_actions()
    if BW_IGState.tab ~= 7 then
        if BW_IGNMNowBtn ~= nil then BW_IGNMNowBtn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMAfterBtn ~= nil then BW_IGNMAfterBtn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMLobbyBtn ~= nil then BW_IGNMLobbyBtn:SetRect(-9999, -9999, 1, 1, 2, 2) end
        return
    end
    local sure = bw_ig_dvar("bw_ig_v2", "ready")
    local queued = bw_ig_dvar("bw_ig_v3", "idle")
    local show_lob = (bw_ig_dvar("bw_ig_v4", "1") ~= "0")

    local w_act = 148
    local x_after = 3
    if not show_lob then
        w_act = 224
        x_after = 80
    end

    if BW_IGNMNowBtn ~= nil then
        BW_IGNMNowBtn:SetRect(-150, 128, w_act, 26, 2, 2)
        if sure == "confirm" then
            BW_IGNMNowBtn:SetBackColor(0.50, 0.14, 0.12, 0.96)
            BW_IGNMNowBtn:SetText("^1CONFIRM END?")
        else
            BW_IGNMNowBtn:SetBackColor(0.16, 0.48, 0.21, 0.96)
            BW_IGNMNowBtn:SetText("^2PLAY NOW")
        end
    end
    if BW_IGNMAfterBtn ~= nil then
        BW_IGNMAfterBtn:SetRect(x_after, 128, w_act, 26, 2, 2)
        if queued == "queued" then
            BW_IGNMAfterBtn:SetBackColor(0.34, 0.22, 0.09, 0.96)
            BW_IGNMAfterBtn:SetText("^3CANCEL QUEUE")
        else
            BW_IGNMAfterBtn:SetBackColor(0.12, 0.30, 0.24, 0.96)
            BW_IGNMAfterBtn:SetText("^2QUEUE AFTER")
        end
    end
    if BW_IGNMLobbyBtn ~= nil then
        if show_lob then
            BW_IGNMLobbyBtn:SetRect(156, 128, 148, 26, 2, 2)
            BW_IGNMLobbyBtn:SetBackColor(0.32, 0.21, 0.09, 0.96)
            BW_IGNMLobbyBtn:SetText("^3BACK TO LOBBY")
        else
            BW_IGNMLobbyBtn:SetRect(-9999, -9999, 1, 1, 2, 2)
        end
    end
end

local function bw_ig_nm_refresh_grid()
    local show = (BW_IGState.tab == 7)
    if show then
        if BW_IGNMBarAccent ~= nil then BW_IGNMBarAccent:SetRect(-150, -142, 3, 22, 2, 2) end
        if BW_IGNMBarBg ~= nil then BW_IGNMBarBg:SetRect(-147, -142, 451, 22, 2, 2) end
        if BW_IGNMPickItem ~= nil then
            BW_IGNMPickItem:SetRect(-141, -142, 442, 22, 2, 2)
            local mname = BW_IGState.nm_sel_map_name
            if mname == "" then mname = bw_ig_dvar("bw_ig_v0", "Current Map") end
            local gname = BW_IGState.nm_sel_mode_name
            if gname == "" then gname = bw_ig_dvar("bw_ig_v1", "Current Mode") end
            local curm = BW_IGState.nm_cur_map_name
            local suffix = ""
            if curm ~= "" then
                suffix = "  ^7(Now: " .. curm .. ")"
            end
            BW_IGNMPickItem:SetText("^2NEXT: ^7" .. mname .. " ^7- ^3" .. gname .. suffix)
        end
    else
        if BW_IGNMBarAccent ~= nil then BW_IGNMBarAccent:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMBarBg ~= nil then BW_IGNMBarBg:SetRect(-9999, -9999, 1, 1, 2, 2) end
        if BW_IGNMPickItem ~= nil then BW_IGNMPickItem:SetRect(-9999, -9999, 1, 1, 2, 2) end
    end

    for i = 1, #BW_IGNMModes do
        bw_ig_nm_style_mode(i, false)
    end
    bw_ig_nm_style_page_bar()
    for s = 1, 27 do
        bw_ig_nm_style_map_slot(s, false)
    end
    bw_ig_nm_style_actions()
end

local function bw_ig_refresh_rows()
    for slot = 1, 15 do
        bw_ig_style_slot(slot, nil)
    end
    bw_ig_nm_refresh_grid()
end

local function bw_ig_trigger_slot(slot, step)
    local row = bw_ig_row_entry(slot)
    if row == nil or row.kind == "info" then
        return
    end
    Game.PlaySound("mouse_click")
    if step < 0 then
        if row.dec_cmd ~= nil then
            bw_ig_send(row.dec_cmd)
        else
            bw_ig_send("bwig_dec_" .. row.gsc_row)
        end
        return
    end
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

    local ver = bw_ig_dvar("bw_installed_core", "dev")
    if ver ~= BW_IGState.last_ver then
        BW_IGState.last_ver = ver
        if BW_IGVerItem ~= nil then
            if ver == "dev" then
                BW_IGVerItem:SetText("^7dev")
            else
                BW_IGVerItem:SetText("^2" .. ver)
            end
        end
    end

    local nm_shown = (Game.GetDvarString("bw_ig_nm") == "1")
    local need_tabs = is_new_open or force_rows
    if nm_shown ~= BW_IGState.nm_shown then
        BW_IGState.nm_shown = nm_shown
        if not nm_shown and BW_IGState.tab == 7 then
            BW_IGState.tab = 8
        end
        need_tabs = true
    end

    local srv_tab = bw_ig_parse_tab(bw_ig_dvar("bw_ig_tab", "8"))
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
        bw_ig_show_tab_info(BW_IGState.tab)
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
                BW_IGMsgItem:SetText("^7N or ESC to close")
            else
                BW_IGMsgItem:SetText("^2" .. msg)
            end
        end
    end

    local fill_v = bw_ig_dvar("bw_ig_fill", "0")
    local fmode_v = bw_ig_dvar("bw_ig_fmode", "0")
    local tgt_unit = "Players"
    if fmode_v == "1" then
        tgt_unit = "Bots"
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
                BW_IGMapDataBtn:SetRect(68, -173, 114, 20, 2, 2)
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

    if BW_IGState.tab == 7 then
        local srv_mname = bw_ig_dvar("bw_ig_v0", "")
        local srv_gname = bw_ig_dvar("bw_ig_v1", "")
        local srv_sure = bw_ig_dvar("bw_ig_v2", "ready")
        local srv_q = bw_ig_dvar("bw_ig_v3", "idle")
        local srv_lob = bw_ig_dvar("bw_ig_v4", "1")
        local srv_curm = bw_ig_dvar("bw_ig_v5", "")
        local srv_mid = bw_ig_dvar("bw_ig_v6", "")
        local srv_gid = bw_ig_dvar("bw_ig_v7", "")
        local srv_curid = bw_ig_dvar("bw_ig_v8", "")

        local nm_dirty = need_rows
        if srv_curm ~= BW_IGState.nm_cur_map_name or srv_curid ~= BW_IGState.nm_cur_map_id then
            BW_IGState.nm_cur_map_name = srv_curm
            BW_IGState.nm_cur_map_id = srv_curid
            nm_dirty = true
        end

        local accept_m = true
        if BW_IGState.nm_pending_map_id ~= "" then
            if srv_mid == BW_IGState.nm_pending_map_id then
                BW_IGState.nm_pending_map_id = ""
                BW_IGState.nm_pending_map_frames = 0
            elseif BW_IGState.nm_pending_map_frames > 0 then
                BW_IGState.nm_pending_map_frames = BW_IGState.nm_pending_map_frames - 1
                accept_m = false
            else
                BW_IGState.nm_pending_map_id = ""
            end
        end
        if accept_m and (srv_mid ~= BW_IGState.nm_sel_map_id or srv_mname ~= BW_IGState.nm_sel_map_name) then
            BW_IGState.nm_sel_map_id = srv_mid
            BW_IGState.nm_sel_map_name = srv_mname
            if not BW_IGState.nm_manual_page and srv_mid ~= "" then
                local fp, fcp = bw_ig_nm_find_page(srv_mid)
                BW_IGState.nm_page = fp
                BW_IGState.nm_custom_page = fcp
            end
            nm_dirty = true
        end

        local accept_g = true
        if BW_IGState.nm_pending_mode_id ~= "" then
            if srv_gid == BW_IGState.nm_pending_mode_id then
                BW_IGState.nm_pending_mode_id = ""
                BW_IGState.nm_pending_mode_frames = 0
            elseif BW_IGState.nm_pending_mode_frames > 0 then
                BW_IGState.nm_pending_mode_frames = BW_IGState.nm_pending_mode_frames - 1
                accept_g = false
            else
                BW_IGState.nm_pending_mode_id = ""
            end
        end
        if accept_g and (srv_gid ~= BW_IGState.nm_sel_mode_id or srv_gname ~= BW_IGState.nm_sel_mode_name) then
            BW_IGState.nm_sel_mode_id = srv_gid
            BW_IGState.nm_sel_mode_name = srv_gname
            nm_dirty = true
        end

        if srv_sure ~= BW_IGState.last_vals[2] or srv_q ~= BW_IGState.last_vals[3] or srv_lob ~= BW_IGState.last_vals[4] then
            BW_IGState.last_vals[2] = srv_sure
            BW_IGState.last_vals[3] = srv_q
            BW_IGState.last_vals[4] = srv_lob
            nm_dirty = true
        end

        if nm_dirty then
            bw_ig_refresh_rows()
        end
    elseif need_rows then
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
        BW_IGState.last_ver = nil
        BW_IGState.last_hdr = nil
        BW_IGState.last_msg = nil
        BW_IGState.last_target = nil
        BW_IGState.last_map_missing = nil
        BW_IGState.last_vals = {}
        BW_IGState.nm_manual_page = false
        BW_IGState.nm_pending_map_id = ""
        BW_IGState.nm_pending_map_frames = 0
        BW_IGState.nm_pending_mode_id = ""
        BW_IGState.nm_pending_mode_frames = 0
        bw_ig_nm_reload_maps()
        bw_ig_refresh(true)
        bw_ig_show_tab_info(BW_IGState.tab)
    end)

    menu:OnEsc(function(m)
        bw_ig_close_now()
    end)

    -- Subtle semi-transparent backdrop so gameplay and killcams remain visible behind the card
    bw_ig_make_rect(menu, -640, -360, 1280, 720, 0.01, 0.02, 0.02, 0.50)

    -- Main centered tactical card (640 x 440, ha=2, va=2)
    bw_ig_make_rect(menu, -320, -220, 640, 440, 0.05, 0.07, 0.06, 0.96)
    bw_ig_make_rect(menu, -320, -220, 640, 3, 0.24, 0.66, 0.28, 0.98)
    bw_ig_make_rect(menu, -320, -217, 640, 38, 0.09, 0.12, 0.10, 0.98)
    bw_ig_make_rect(menu, -320, -179, 640, 1, 0.22, 0.52, 0.25, 0.85)

    -- Header: title + installed version + active tab title + live roster status + close button
    bw_ig_make_text(
        menu, -308, -216, 194, 20,
        UI.Fonts.HudBigFont, 0.33, 0, 17, false,
        "BOT WARFARE REBORN"
    )

    BW_IGVerItem = bw_ig_make_text(
        menu, -108, -215, 64, 18,
        UI.Fonts.NormalFont, 0.25, 0, 15, false,
        "^7dev"
    )

    BW_IGTabTitleItem = bw_ig_make_text(
        menu, -36, -215, 242, 18,
        UI.Fonts.NormalFont, 0.28, 238, 15, true,
        "^3QUICK SETUP"
    )

    BW_IGHdrItem = bw_ig_make_text(
        menu, -308, -196, 514, 15,
        UI.Fonts.NormalFont, 0.24, 0, 12, false,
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
        menu, 216, -211, 92, 26, 12, 18, 0.28,
        "^7[ X ] CLOSE",
        0.28, 0.11, 0.11, 0.94,
        0.46, 0.16, 0.16, 0.98,
        function(m, b)
            bw_ig_close_now()
        end
    )

    -- Persistent Top Bot Target Stepper & Kick All Bar (always visible across every tab)
    bw_ig_make_rect(menu, -308, -175, 616, 24, 0.08, 0.11, 0.09, 0.92)

    bw_ig_make_text(
        menu, -300, -175, 86, 24,
        UI.Fonts.NormalFont, 0.25, 0, 16, false,
        "^7BOT TARGET:"
    )

    local dec_t = bw_ig_make_button(
        menu, -212, -173, 32, 20, 12, 15, 0.29,
        "^7-",
        0.13, 0.22, 0.16, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_ig_send("bwig_fill_dec")
        end
    )
    dec_t:OnFocus(function(m, b)
        b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        Game.PlaySound("mouse_over")
        bw_ig_set_info("^3Decrease Bot Target", "Lower the target bot/player headcount by 1 and trim excess bots live.", "Changes apply immediately during the match.")
    end)

    bw_ig_make_rect(menu, -176, -173, 128, 20, 0.09, 0.13, 0.11, 0.94)
    BW_IGTargetItem = bw_ig_make_text(
        menu, -176, -173, 128, 20,
        UI.Fonts.NormalFont, 0.26, 10, 15, false,
        "^30 ^7Players"
    )

    local inc_t = bw_ig_make_button(
        menu, -44, -173, 32, 20, 11, 15, 0.29,
        "^7+",
        0.13, 0.34, 0.17, 0.94,
        0.22, 0.56, 0.26, 0.98,
        function(m, b)
            bw_ig_send("bwig_fill_inc")
        end
    )
    inc_t:OnFocus(function(m, b)
        b:SetBackColor(0.22, 0.56, 0.26, 0.98)
        Game.PlaySound("mouse_over")
        bw_ig_set_info("^3Increase Bot Target", "Raise the target bot/player headcount by 1 (up to 18 total players).", "New bots join into the live match automatically.")
    end)

    BW_IGMapDataBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 10, 15, 0.24,
        "",
        0.52, 0.11, 0.09, 0.96,
        0.70, 0.16, 0.12, 0.98,
        function(m, b)
            if Game.GetDvarString("bw_ded_armed") == "1" and Game.GetDvarString("bw_map_data_missing") == "1" then
                Game.ExecuteCommand('set bw_update_error ""; set bw_update_req "download_maps"')
                if BW_IGMsgItem ~= nil then
                    BW_IGState.last_msg = "__downloading_maps__"
                    BW_IGMsgItem:SetText("^3Launching bwr-updater.exe...")
                end
            end
        end
    )

    local kick_b = bw_ig_make_button(
        menu, 188, -173, 116, 20, 22, 15, 0.26,
        "^1KICK ALL",
        0.30, 0.12, 0.12, 0.94,
        0.48, 0.18, 0.18, 0.98,
        function(m, b)
            bw_ig_send("bwig_quick_kickall")
        end
    )
    kick_b:OnFocus(function(m, b)
        b:SetBackColor(0.48, 0.18, 0.18, 0.98)
        Game.PlaySound("mouse_over")
        bw_ig_set_info("^3Kick All Bots", "Immediately remove all bots from this match and set Bot Target to 0.", "Use + above at any time to spawn bots back in.")
    end)

    -- Two main column cards matching bots_warfare.lua: Left Sidebar + Right Settings Pane
    bw_ig_make_rect(menu, -308, -146, 148, 304, 0.08, 0.10, 0.09, 0.90)
    bw_ig_make_rect(menu, -154, -146, 462, 304, 0.07, 0.09, 0.08, 0.88)

    -- Left Sidebar Navigation Buttons (10 tabs: Quick Setup, 7 categories, Presets, conditional Next Map)
    for i = 1, #BW_IGTabs do
        local idx = i
        local entry = BW_IGTabs[idx]
        local btn = UI.Item.new()
        btn:SetRect(-9999, -9999, 1, 1, 2, 2)
        btn:SetType(UI.ItemType.Button)
        btn:SetFont(UI.Fonts.NormalFont)
        btn:SetTextScale(0.26)
        btn:SetTextOffset(8, 15)
        btn:SetTextInvertX(false)
        btn:SetText("^7  " .. entry.name)
        btn:SetBackColor(0.09, 0.12, 0.10, 0.88)
        btn:OnFocus(function(m, b)
            if entry.id == BW_IGState.tab then
                b:SetBackColor(0.22, 0.50, 0.25, 0.98)
            else
                b:SetBackColor(0.16, 0.24, 0.19, 0.96)
            end
            Game.PlaySound("mouse_over")
            bw_ig_set_info("^3" .. entry.title, entry.desc1, entry.desc2)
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
            if entry.id == 7 then
                BW_IGState.nm_manual_page = false
                bw_ig_nm_reload_maps()
            end
            bw_ig_style_tabs()
            bw_ig_refresh_rows()
            bw_ig_show_tab_info(entry.id)
            bw_ig_send("bwig_tab_" .. entry.id)
        end)
        BW_IGTabBtns[idx] = bw_ig_add_item(menu, btn)
    end

    -- 15 Reusable Setting/Action Row Slots in Right Pane
    for slot = 1, 15 do
        local s = slot

        local bg = bw_ig_make_rect(menu, -9999, -9999, 1, 1, 0.07, 0.09, 0.08, 0.65)
        BW_IGRowBgs[s] = bg

        local lbl = UI.Item.new()
        lbl:SetRect(-9999, -9999, 1, 1, 2, 2)
        lbl:SetType(UI.ItemType.Button)
        lbl:SetFont(UI.Fonts.NormalFont)
        lbl:SetTextScale(0.25)
        lbl:SetTextOffset(8, 14)
        lbl:SetTextInvertX(false)
        lbl:SetText("")
        lbl:SetBackColor(0.0, 0.0, 0.0, 0.0)
        lbl:OnFocus(function(m, b)
            bw_ig_style_slot(s, "lbl")
            Game.PlaySound("mouse_over")
            bw_ig_focus_slot(s)
        end)
        lbl:OnLeaveFocus(function(m, b)
            bw_ig_style_slot(s, nil)
        end)
        lbl:OnClick(function(m, b)
            bw_ig_trigger_slot(s, 1)
        end)
        BW_IGRowLblBtns[s] = bw_ig_add_item(menu, lbl)

        local dec_b = UI.Item.new()
        dec_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        dec_b:SetType(UI.ItemType.Button)
        dec_b:SetFont(UI.Fonts.NormalFont)
        dec_b:SetTextScale(0.27)
        dec_b:SetTextOffset(8, 13)
        dec_b:SetTextInvertX(false)
        dec_b:SetText("^7<")
        dec_b:SetBackColor(0.13, 0.18, 0.15, 0.94)
        dec_b:OnFocus(function(m, b)
            bw_ig_style_slot(s, "dec")
            Game.PlaySound("mouse_over")
            bw_ig_focus_slot(s)
        end)
        dec_b:OnLeaveFocus(function(m, b)
            bw_ig_style_slot(s, nil)
        end)
        dec_b:OnClick(function(m, b)
            bw_ig_trigger_slot(s, -1)
        end)
        BW_IGRowDecBtns[s] = bw_ig_add_item(menu, dec_b)

        local main_b = UI.Item.new()
        main_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        main_b:SetType(UI.ItemType.Button)
        main_b:SetFont(UI.Fonts.NormalFont)
        main_b:SetTextScale(0.25)
        main_b:SetTextOffset(8, 13)
        main_b:SetTextInvertX(false)
        main_b:SetText("")
        main_b:SetBackColor(0.10, 0.14, 0.12, 0.94)
        main_b:OnFocus(function(m, b)
            bw_ig_style_slot(s, "main")
            Game.PlaySound("mouse_over")
            bw_ig_focus_slot(s)
        end)
        main_b:OnLeaveFocus(function(m, b)
            bw_ig_style_slot(s, nil)
        end)
        main_b:OnClick(function(m, b)
            bw_ig_trigger_slot(s, 1)
        end)
        BW_IGRowMainBtns[s] = bw_ig_add_item(menu, main_b)

        local inc_b = UI.Item.new()
        inc_b:SetRect(-9999, -9999, 1, 1, 2, 2)
        inc_b:SetType(UI.ItemType.Button)
        inc_b:SetFont(UI.Fonts.NormalFont)
        inc_b:SetTextScale(0.27)
        inc_b:SetTextOffset(8, 13)
        inc_b:SetTextInvertX(false)
        inc_b:SetText("^7>")
        inc_b:SetBackColor(0.13, 0.18, 0.15, 0.94)
        inc_b:OnFocus(function(m, b)
            bw_ig_style_slot(s, "inc")
            Game.PlaySound("mouse_over")
            bw_ig_focus_slot(s)
        end)
        inc_b:OnLeaveFocus(function(m, b)
            bw_ig_style_slot(s, nil)
        end)
        inc_b:OnClick(function(m, b)
            bw_ig_trigger_slot(s, 1)
        end)
        BW_IGRowIncBtns[s] = bw_ig_add_item(menu, inc_b)
    end

    -- Full Clickable Next Map & Mode Grid (Tab 7 only; hidden offscreen on all other tabs)
    BW_IGNMBarAccent = bw_ig_make_rect(menu, -9999, -9999, 1, 1, 0.24, 0.76, 0.30, 0.98)
    BW_IGNMBarBg = bw_ig_make_rect(menu, -9999, -9999, 1, 1, 0.09, 0.21, 0.11, 0.96)
    BW_IGNMPickItem = bw_ig_make_text(
        menu, -9999, -9999, 1, 1,
        UI.Fonts.NormalFont, 0.26, 0, 16, false, ""
    )

    for i = 1, #BW_IGNMModes do
        local idx = i
        local entry = BW_IGNMModes[idx]
        local mbtn = UI.Item.new()
        mbtn:SetRect(-9999, -9999, 1, 1, 2, 2)
        mbtn:SetType(UI.ItemType.Button)
        mbtn:SetFont(UI.Fonts.NormalFont)
        mbtn:SetTextScale(0.24)
        mbtn:SetTextOffset(5, 13)
        mbtn:SetTextInvertX(false)
        mbtn:SetText("^7" .. entry.short)
        mbtn:SetBackColor(0.10, 0.14, 0.12, 0.92)
        mbtn:OnFocus(function(m, b)
            bw_ig_nm_style_mode(idx, true)
            Game.PlaySound("mouse_over")
            bw_ig_set_info("^3Mode: " .. entry.name, "Click to set " .. entry.name .. " as the next match game mode.", "Rules reset cleanly to stock settings when the next map loads.")
        end)
        mbtn:OnLeaveFocus(function(m, b)
            bw_ig_nm_style_mode(idx, false)
        end)
        mbtn:OnClick(function(m, b)
            Game.PlaySound("mouse_click")
            BW_IGState.nm_sel_mode_id = entry.id
            BW_IGState.nm_sel_mode_name = entry.name
            BW_IGState.nm_pending_mode_id = entry.id
            BW_IGState.nm_pending_mode_frames = 24
            bw_ig_nm_refresh_grid()
            bw_ig_send("bwig_nm_mode_" .. entry.id)
        end)
        BW_IGNMModeBtns[idx] = bw_ig_add_item(menu, mbtn)
    end

    BW_IGNMP1Btn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 6, 14, 0.24, "^2A-L",
        0.16, 0.46, 0.20, 0.96, 0.22, 0.56, 0.26, 0.98,
        function(m, b)
            BW_IGState.nm_page = 1
            BW_IGState.nm_manual_page = true
            bw_ig_nm_refresh_grid()
        end
    )
    BW_IGNMP1Btn:OnLeaveFocus(function(m, b) bw_ig_nm_style_page_bar() end)

    BW_IGNMP2Btn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 6, 14, 0.24, "^7M-V",
        0.10, 0.14, 0.12, 0.90, 0.22, 0.56, 0.26, 0.98,
        function(m, b)
            if #BW_IGNMAvailMaps > bw_ig_nm_p1_count() then
                BW_IGState.nm_page = 2
                BW_IGState.nm_manual_page = true
                bw_ig_nm_refresh_grid()
            end
        end
    )
    BW_IGNMP2Btn:OnLeaveFocus(function(m, b) bw_ig_nm_style_page_bar() end)

    BW_IGNMCPrevBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 6, 14, 0.25, "^7<",
        0.12, 0.18, 0.14, 0.94, 0.22, 0.56, 0.26, 0.98,
        function(m, b)
            local cp = bw_ig_nm_custom_pages()
            if cp > 1 then
                BW_IGState.nm_page = 3
                BW_IGState.nm_manual_page = true
                BW_IGState.nm_custom_page = BW_IGState.nm_custom_page - 1
                if BW_IGState.nm_custom_page < 1 then
                    BW_IGState.nm_custom_page = cp
                end
                bw_ig_nm_refresh_grid()
            end
        end
    )
    BW_IGNMCPrevBtn:OnLeaveFocus(function(m, b) bw_ig_nm_style_page_bar() end)

    BW_IGNMP3Btn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 6, 14, 0.23, "^7CUSTOM",
        0.10, 0.14, 0.12, 0.90, 0.22, 0.56, 0.26, 0.98,
        function(m, b)
            local cp = bw_ig_nm_custom_pages()
            if cp > 0 then
                if BW_IGState.nm_page == 3 and cp > 1 then
                    BW_IGState.nm_custom_page = (BW_IGState.nm_custom_page % cp) + 1
                else
                    BW_IGState.nm_page = 3
                end
                BW_IGState.nm_manual_page = true
                bw_ig_nm_refresh_grid()
            end
        end
    )
    BW_IGNMP3Btn:OnLeaveFocus(function(m, b) bw_ig_nm_style_page_bar() end)

    BW_IGNMCNextBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 6, 14, 0.25, "^7>",
        0.12, 0.18, 0.14, 0.94, 0.22, 0.56, 0.26, 0.98,
        function(m, b)
            local cp = bw_ig_nm_custom_pages()
            if cp > 1 then
                BW_IGState.nm_page = 3
                BW_IGState.nm_manual_page = true
                BW_IGState.nm_custom_page = (BW_IGState.nm_custom_page % cp) + 1
                bw_ig_nm_refresh_grid()
            end
        end
    )
    BW_IGNMCNextBtn:OnLeaveFocus(function(m, b) bw_ig_nm_style_page_bar() end)

    BW_IGNMRandBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 8, 14, 0.24, "^3RANDOM MAP",
        0.24, 0.22, 0.10, 0.94, 0.38, 0.34, 0.14, 0.98,
        function(m, b)
            BW_IGState.nm_manual_page = false
            BW_IGState.nm_pending_map_id = ""
            BW_IGState.nm_pending_map_frames = 0
            bw_ig_send("bwig_nm_rand")
        end
    )
    BW_IGNMRandBtn:OnFocus(function(m, b)
        b:SetBackColor(0.38, 0.34, 0.14, 0.98)
        Game.PlaySound("mouse_over")
        bw_ig_set_info("^3Pick Random Map", "Randomly select any installed built-in or custom map on this server.", "The map grid automatically jumps to the rolled map so you can see it.")
    end)
    BW_IGNMRandBtn:OnLeaveFocus(function(m, b) bw_ig_nm_style_page_bar() end)

    for slot = 1, 27 do
        local s = slot
        local col = (s - 1) // 9
        local row = (s - 1) % 9
        BW_IGNMMapCoords[s] = { x = -150 + col * 152, y = -50 + row * 19, w = 149, h = 17 }

        local mb = UI.Item.new()
        mb:SetRect(-9999, -9999, 1, 1, 2, 2)
        mb:SetType(UI.ItemType.Button)
        mb:SetFont(UI.Fonts.NormalFont)
        mb:SetTextScale(0.24)
        mb:SetTextOffset(6, 13)
        mb:SetTextInvertX(false)
        mb:SetText("")
        mb:SetBackColor(0.09, 0.12, 0.11, 0.92)
        mb:OnFocus(function(m, b)
            bw_ig_nm_style_map_slot(s, true)
            Game.PlaySound("mouse_over")
            local entry = bw_ig_nm_entry_for_slot(s)
            if entry ~= nil then
                bw_ig_set_info("^3Map: " .. entry.name, "Click to select " .. entry.name .. " (" .. entry.id .. ") as the next map.", "Then click PLAY NOW to switch immediately or QUEUE AFTER for match end.")
            end
        end)
        mb:OnLeaveFocus(function(m, b)
            bw_ig_nm_style_map_slot(s, false)
        end)
        mb:OnClick(function(m, b)
            local entry = bw_ig_nm_entry_for_slot(s)
            if entry == nil then return end
            Game.PlaySound("mouse_click")
            BW_IGState.nm_sel_map_id = entry.id
            BW_IGState.nm_sel_map_name = entry.name
            BW_IGState.nm_pending_map_id = entry.id
            BW_IGState.nm_pending_map_frames = 24
            bw_ig_nm_refresh_grid()
            bw_ig_send("bwig_nm_map_" .. entry.id)
        end)
        BW_IGNMMapBtns[s] = bw_ig_add_item(menu, mb)
    end

    BW_IGNMNowBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 14, 18, 0.28, "^2PLAY NOW",
        0.16, 0.48, 0.21, 0.96, 0.22, 0.60, 0.27, 0.98,
        function(m, b)
            bw_ig_send("bwig_nm_now")
        end
    )
    BW_IGNMNowBtn:OnFocus(function(m, b)
        if bw_ig_dvar("bw_ig_v2", "ready") == "confirm" then
            b:SetBackColor(0.64, 0.18, 0.16, 0.98)
        else
            b:SetBackColor(0.22, 0.60, 0.27, 0.98)
        end
        Game.PlaySound("mouse_over")
        bw_ig_set_info("^3Switch to Picked Map Now", "End this match early and immediately load the selected map & mode.", "Requires a second click within 4 seconds to confirm so you never misclick.")
    end)
    BW_IGNMNowBtn:OnLeaveFocus(function(m, b) bw_ig_nm_style_actions() end)

    BW_IGNMAfterBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 12, 18, 0.27, "^2QUEUE AFTER",
        0.12, 0.30, 0.24, 0.96, 0.18, 0.44, 0.34, 0.98,
        function(m, b)
            bw_ig_send("bwig_nm_after")
        end
    )
    BW_IGNMAfterBtn:OnFocus(function(m, b)
        if bw_ig_dvar("bw_ig_v3", "idle") == "queued" then
            b:SetBackColor(0.46, 0.30, 0.12, 0.98)
        else
            b:SetBackColor(0.18, 0.44, 0.34, 0.98)
        end
        Game.PlaySound("mouse_over")
        bw_ig_set_info("^3Queue Picked Map After Match", "Finish this match normally, then automatically load the selected map & mode.", "Click again at any time to cancel the queued pick.")
    end)
    BW_IGNMAfterBtn:OnLeaveFocus(function(m, b) bw_ig_nm_style_actions() end)

    BW_IGNMLobbyBtn = bw_ig_make_button(
        menu, -9999, -9999, 1, 1, 12, 18, 0.27, "^3BACK TO LOBBY",
        0.32, 0.21, 0.09, 0.96, 0.44, 0.30, 0.13, 0.98,
        function(m, b)
            bw_ig_send("bwig_nm_lobby")
            BW_IGState.sent_close = true
            Game.SetDvar("bw_ig_open", "0")
            Game.CloseMenu(BW_IGMenuName)
        end
    )
    BW_IGNMLobbyBtn:OnFocus(function(m, b)
        b:SetBackColor(0.44, 0.30, 0.13, 0.98)
        Game.PlaySound("mouse_over")
        bw_ig_set_info("^3Return to Private Lobby", "Shut down this dedicated match cleanly and return to the Private Match lobby.", "All your bot settings are preserved.")
    end)
    BW_IGNMLobbyBtn:OnLeaveFocus(function(m, b) bw_ig_nm_style_actions() end)

    bw_ig_nm_reload_maps()

    -- Bottom Live Hover Info Bar (matching bots_warfare.lua)
    bw_ig_make_rect(menu, -308, 162, 616, 52, 0.09, 0.12, 0.10, 0.96)
    bw_ig_make_rect(menu, -308, 162, 616, 1, 0.22, 0.52, 0.25, 0.80)

    BW_IGInfoTitleItem = bw_ig_make_text(
        menu, -298, 165, 360, 16,
        UI.Fonts.NormalFont, 0.27, 0, 13, false,
        "^3QUICK SETUP"
    )

    BW_IGMsgItem = bw_ig_make_text(
        menu, 68, 165, 230, 16,
        UI.Fonts.NormalFont, 0.24, 228, 13, true,
        "^7N or ESC to close"
    )

    BW_IGInfoDesc1Item = bw_ig_make_text(
        menu, -298, 182, 596, 15,
        UI.Fonts.NormalFont, 0.25, 0, 12, false,
        "Hover any setting or preset for a plain-English explanation."
    )

    BW_IGInfoDesc2Item = bw_ig_make_text(
        menu, -298, 197, 596, 15,
        UI.Fonts.NormalFont, 0.25, 0, 12, false,
        "Works over killcams - use < and > steppers or click ON/OFF pills to update bots live."
    )

    bw_ig_style_tabs()
    bw_ig_refresh_rows()
end

function Init()
    bw_ig_build()
end
