# Bot Warfare Reborn: Features & Player Guide

Bot Warfare Reborn (BWR) turns Call of Duty: Modern Warfare 3 (Plutonium IW5) private matches and dedicated servers into fast, believable lobbies powered by a native C++ AI engine (`botnav.dll` + `bottickfix.dll`), pre-baked 3D navigation across 66 maps, live Private Match lobby bots, and human-style combat intelligence.

---

## 1. Core AI & Lobby Systems

### A. 6-Tier Difficulty System + `Unc` + Own-Team Level
Difficulty scales across five human-style axes (**Reflexes**, **Aim**, **Habits**, **Game Sense**, and **Steadiness**) without turning low-skill bots into broken AI or high-skill bots into wallhacking aimbots. Every human tier respects honest line-of-sight, sound cues, and flank vulnerability.

| Preset | Who They Play Like |
| :--- | :--- |
| **Mixed** | Varied public-lobby spread across all 6 human tiers (plus rare **Unc** cameos), never rolling *Unfair*. |
| **Rookie** | First evening on MW3: slow to notice flanks, wider sprays, reloads early after kills, misses obvious mines, plays out in the open. |
| **Casual** | Weekend player: aims center-mass, uses basic cover, starts reacting to loud sprints and incoming grenades. |
| **Regular** *(Default)* | Balanced pub baseline: dynamic combat strafing, cover/window play, objective smokes, buddy trades, and solid map reads. |
| **Veteran** | Strong regular: crisp swings, reloads behind cover, cooks and dodges grenades, ducks Bouncing Betties, swaps sidearms cleanly, and counter-picks classes. |
| **Elite** | Top of the scoreboard: fast, disciplined movement, sharp utility, coordinated trades, and repeat-camper memory. |
| **Legend** | Human-limit pub star: tightest fair reaction timing (`~175 ms` Ready), smart windows/off-angles, explosive entry pressure for rushers, still cleanly beatable by flanks and timing. |
| **Unc** | Older, calmer, methodical player: slower raw reflexes paired with sharp map sense and patience. Slices corners with gun up near threats, zero jump-spam, never tilts under pressure, and favors classic grounded loadouts. |
| **Unfair** | Arcade challenge mode off the human ladder: unclamped instant reactions and pinpoint aim. Excluded from Mixed lobbies. |
| **Perfect Aim No Brain** | Laser aim paired with rookie-level positioning and habits. |

- **Reaction-Time Polish & Beginner Bad Hands:** Low-skill bots (*Rookie*, *Casual*, and *Actual Bot*) show human-like startle panic, delayed ADS, recoil climb, and wider panic sprays when ambushed, while higher tiers scale smoothly up to sharp but fair human reaction floors without instant wallhack snaps.
- **Believable Shooting, Real Hit-Flinch & Flankable Bots:** Incoming hits produce real viewkick flinch, off-axis ambushes force honest turn-and-reacquire timing instead of instant 180 snaps, and bots duck prone or break to cover under heavy open-field fire.
- **Own-Team Level (`bots_skill_own_team`, default `Same`):** Tune your teammates independently from the enemy team in team-based modes (for example, *Legend* enemies with *Casual* teammates for a carry challenge). Automatically ignored in teamless modes (Free-for-All, Gun Game, One in the Chamber, Juggernaut); in **Infected**, infected players and bots automatically follow the enemy-team level once infected.
- **Unc Cameo % (`bots_skill_unc_cameo`, default `50%`):** Control how often *Mixed* lobbies spawn up to two *Unc* cameos (from `0%` to `100%`).
- **Difficulty-Matched Bot Levels (`bots_loadout_rank`, default `Match Skill`):** Bots automatically receive realistic ranks and prestige icons matched to their skill tier (fresh non-prestige recruits for *Rookie*, rising prestiges through *Regular* and *Veteran*, high prestiges and Master Prestige icons for *Elite* and *Legend*, and a broad mix of non-prestige to mid/high-prestige ranks for *Unc*). Prefer random ranks, Prestige 20, or matching your own rank? Switch **Bot Ranks** and **Bot Prestige** anytime under **Teams & Difficulty**. Scoreboard ranks and badges stay synced across map loads and round-based modes like Search & Destroy.
- **Backward Compatibility:** Legacy numeric `bots_skill 0..4` configs (`0=Mixed`, `1=Casual`, `2=Regular`, `3=Veteran`, `4=Unfair`) and text aliases (`easiest`, `easy`, `medium`, `hard`, `hardest`) continue to work automatically.

### B. Live Private Match Lobby Bots
Before you even load a map, your MW3 Private Match lobby feels alive:

- **Real-Time Lobby Roster:** Bots trickle naturally into the Private Match player list with their real names, difficulty-matched levels, prestige icons, and a live `N/18 Players` counter that responds instantly as you change bot count or skill.
- **Shuffle Lobby:** Click **Shuffle Lobby** right inside Private Match to roll a fresh cast of bots anytime before starting.
- **Bot Name Generator Toggle (`bw_ded_random_names`, default `ON`):** Leave **ON** for fresh generated handles blended with your `storage/iw5/bots.txt` list, or switch **Bot Name Generator** to **OFF** under **PRIVATE MATCH -> BOT WARFARE -> Lobby & Bots** to use only names from `storage/iw5/bots.txt` (persisted across restarts).
- **1-for-1 Match Parity:** When you press **START GAME**, the exact same bots sitting in your lobby drop into the match with identical names, ranks, prestiges, and skill tiers.
- **LAN-Safe Pure Lua UI:** Built with pure Lua overlays using native IW5 rank and prestige shaders. Stays completely hidden and inert in Online mode.

### C. Living Bot Personalities & Weapon Expression
Personalities own *how* a bot plays, while difficulty owns *how well* it executes:

- **Aggressive & Entry:** *Rusher*, *Pointman*, *Sweat*, *Quickscoper*, *Knife Rambo*
- **Tactical & Anchor:** *Rifleman*, *Team Player*, *Marksman*, *Heavy*, *Demolitionist*, *Camper*, *Sniper*
- **Sneaky & Disruptive:** *Lurker*, *Corner Rat*, *Coward*
- **Wildcards & Banter:** *Loudmouth*, *Streamer*, *Gremlin*, *Actual Bot*

Each archetype shapes class loadouts, strike packages (Assault, Support, Specialist), preferred engagement ranges, combat strafing posture, and responsive in-game chat banter. Five **Lobby Chemistries** (*Balanced*, *Turf-War Blitz*, *Tactical Crossfire*, *Powder-Keg Chaos*, *Siege Clash*, or *Auto*) vary match-to-match pacing, while **Living Bots** adds dynamic moods, short-lived grudges, killstreak hunts, buddy pairs, and an optional human wingman who respects your stealth flanks.

### D. Mode-Specific Team Strategies
Bots read real objective states and play each mode like players who know the rules, with zero wallhacks or hidden coordinates:

- **Search & Destroy:** Split-lane opening playbooks, briefcase audio cues, smoke-screened plants/defuses, outward-aiming defuse cover, dropped-bomb recovery, and tactical 1v1 fake-defuses at higher skill.
- **Domination:** Dynamic nearest-2-cap control (holding two flags instead of mindlessly triple-capping and flipping spawns), active flag contests, and overwatch offsets.
- **Capture the Flag:** Balanced attacker/defender splits across full maps, carrier escorting, honest 5-second public carrier pings, and standoff recovery escalation.
- **Drop Zone & Headquarters:** Active zone rotation, care-package captures with danger checks, outer slayer cover, and no-respawn HQ perimeter holds.
- **Kill Confirmed:** Smart tag valuation (instant close pickups, blue friendly denies, baiting or clearing hot killboxes before running in).
- **Infected:** Survivor fortress grouping, kiting, Throwing Knife offense for Infected, and automatic skill-team transitions on conversion.
- **Gun Game & Free-for-All:** Weapon-tier-aware pacing across all 18 Gun Game tiers, melee setback defense, and clean utility rules.
- **Demolition, Sabotage, Team Defender & TDM:** Site pressure, bomb-timer urgency, defensible carrier holds, and active killbox flanking.

### E. Tactical Utility, Senses & Sky Awareness
- **Smart Ordnance, Mines & Launchers:** Cooked frags, bank-shot throws, live grenade dodging and long-fuse frag throwbacks, Bouncing Betty crouch-ducks, honest mine/C4/Claymore/Tactical Insertion spotting, backdoor Claymores, Trophy Systems on objectives, purposeful offensive launcher play (RPG, SMAW, XM25, M320), and Riot Shield / underbarrel / sidearm swaps. Toggle **Bots throw grenades** (`bots_play_nade`), **Mines & C4** (`bots_loadout_mines`), **Bots melee / knife** (`bots_play_knife`), or **Deathstreaks** (`Off` / `All` / `No Cheese`, banning Final Stand, Martyrdom, and Dead Man's Hand while keeping Juiced, Revenge, and Hollow Points) cleanly from the lobby menu.
- **Useful Smoke Tactics:** Bots throw smoke to cross open lanes or screen objectives without blinding friendly snipers, step cleanly out of blinding clouds, and rotate around blocked sightlines.
- **Directional 3D Hearing, Quiet Approaches & Ambush Holds:** Sound travels through doorways, corners, and landings, respecting Dead Silence, SitRep Pro, gunfire masking, and flashbang deafness. Skilled bots drop sprint, slice corners quietly when closing in, and hold crouched or prone room ambushes when anticipating incoming threats.
- **Sky Shadow Cover & Anti-Air:** Pre-baked roof-shadow data lets bots shelter indoors under enemy AC-130s, Reapers, and Choppers, while anti-air classes, opportunistic UAV Stinger takedowns, and piloted streaks (Predator, Reaper, AC-130, Remote Turret, Recon/Assault Drones) keep airspace lively.

### F. Push Corner Clearing & 66-Map Native Navigation
- **Fluid 3 ms Movement, Stance-Aware Routing & Corner Clearing:** `bottickfix.dll` runs bot movement at a smooth 3 ms step rate while Push Corner Clearing lets bots pre-aim dangerous corners, doorways, and side-edges naturally as they advance. Stance-aware A* crouch pricing, late-crouch entry, per-cell crouch headroom, and strict 18-unit step-up clearance keep bots flowing cleanly through low overhangs and tight geometry without snagging.
- **Complete 66-Map Pre-Baked Roster (41 Built-In + 25 Community Forum Ports):** BWR ships pre-baked bot navigation data only (polygon floor meshes, jump/mantle/ladder links, low cover, elevated window vantages, off-angles, and roof-shadow cover; never map `.ff` files), with graceful fallback on custom maps or installs missing DLC packs:
  - **16 MW3 Launch Maps:** *Arkaden*, *Bakaara*, *Bootleg*, *Carbon*, *Dome*, *Downturn*, *Fallen*, *Hardhat*, *Interchange*, *Lockdown*, *Mission*, *Outpost*, *Resistance*, *Seatown*, *Underground*, and *Village*.
  - **13 MW3 DLC Maps:** *Black Box*, *Boardwalk*, *Decommission*, *Foundation*, *Gulch*, *Liberation*, *Oasis*, *Off Shore*, *Overwatch*, *Parish*, *Piazza*, *Sanctuary*, and *Terminal*.
  - **7 MW3 Face Off Maps:** *Aground*, *Erosion*, *Getaway*, *Intersection*, *Lookout*, *U-Turn*, and *Vortex*.
  - **5 Plutonium IW5 Built-In Classics:** *Favela*, *Highrise*, *Rust*, *Skidrow*, and *Nuketown* (included automatically with Plutonium IW5).
  - **25 Optional Community Forum Ports (MW2 & CoD4 Classics):** *Afghan*, *Ambush*, *Bailout*, *Carnival*, *Countdown*, *Crash*, *Creek*, *Crossfire*, *Derail*, *District*, *Downpour*, *Estate*, *Fuel*, *Invasion*, *Karachi*, *Overgrown*, *Salvage*, *Scrapyard*, *Shipment*, *Storm*, *Sub Base*, *Trailer Park*, *Underpass*, *Vacant*, and *Wasteland*. Download the map `.ff` files you want from the [Plutonium Forums Custom Maps List](https://forum.plutonium.pw/topic/19591/custom-maps-list-updated-7-9-24) and drop each map folder into `%LOCALAPPDATA%\Plutonium\storage\iw5\usermaps\` for instant out-of-the-box bot support.
- **Day-1 Custom Map Support (`usermaps/`):** Drop baked bot navigation files into `usermaps/<map>/botnav/` and BWR loads them automatically ahead of stock folders. Pick installed custom maps directly from the **Custom Map** selector in **PRIVATE MATCH -> BOT WARFARE** (survives Game Setup mode/recipe edits and resets if you pick a new stock map) or from end-of-match **Next Match**, with friendly display names for classic MW2/CoD4 codenames. Unbaked custom maps boot cleanly with a one-time in-game notice so you always know when a map needs baking.

---

## 2. Redesigned Menus & Controls

### Private Match Lobby Menu (`PRIVATE MATCH -> BOT WARFARE`)
- **Two-Column MW3 Layout:** Left navigation sidebar (*Quick Setup*, *Lobby & Bots*, *Teams & Skill*, *Loadouts & Gear*, *Streaks & Sky*, *Personalities*, *Living & Squads*, *Senses & Audio*, and *Presets*) paired with aligned right-pane controls.
- **Fast Controls:** `< Value >` steppers with plain-English names, green/dark `ON`/`OFF` pills, **Reset to Defaults**, and a live bottom info bar explaining every setting as you hover.
- **4 One-Click Presets:**
  - **Classic Casual:** Relaxed 6v6 MW3 pub feel (*Casual* bots, Balanced chemistry, all classic gear and banter ON).
  - **Sweaty Lobby:** Fast competitive 6v6 (*Legend* bots, Turf-War Blitz, sharp hearing, 50% anti-air, no shields/tubes/launchers/deathstreaks).
  - **Pure Chaos:** Full 18-player mayhem (*Mixed* skill, Powder-Keg Chaos, chaotic grenades, 2x banter, max grudges and streak hunts).
  - **Tactical:** Grounded, quiet firefights (*Veteran* bots, Tactical Crossfire, quiet approaches, wingman pairs, no chat spam or deathstreaks).

### In-Game Host Menu (`N` Key) & End-of-Match Next Match Setup Bar
Press **`N`** (Action Slot 1) mid-match to step the live **Bot Target** (`[ - ] N [ + ]` + **Kick All**), change difficulty or Own-Team Level, adjust loadouts, or inspect the personality roster:
- **`W` / `S`:** Move up and down rows
- **`A` / `D`:** Step values backward and forward
- **`SPACE`:** Toggle or trigger action
- **`N`:** Go back / close menu

Between matches, the end-of-match **Next Match** screen includes a **Setup Bar** where you can change **Bot Target**, switch **Difficulty**, or click **`[ BOT SETTINGS ]`** to adjust full bot settings right during intermission before voting or loading the next map.

---

## 3. Seamless Local Play & Dedicated Servers

- **One-Click LAN Play:** Launch Plutonium in **LAN mode**, configure your match in **PRIVATE MATCH**, and click **START GAME**. BWR automatically starts a local dedicated server with your chosen map, mode, recipe, lobby roster, and all 73 bot settings, then shuts it down cleanly when you leave.
- **Account-Safe by Design:** In Online mode, the local Bot Server stays completely inactive. Native AI DLLs (`botnav.dll` and `bottickfix.dll`) run strictly inside dedicated server processes and hard-refuse game clients.
- **Public & LAN Dedicated Servers:** Server admins can drop `BotWarfareReborn-<ver>-DedicatedServer.zip` straight onto a headless IW5 server (supports both LAN and `+set dedicated 2` Internet servers with zero client files).

---

## 4. Per-Mod Weapon Calibration (`botcal.dat`)

Playing with a custom weapon balance mod built in **CoD Weapon Lab**? BWR automatically looks for a `botcal.dat` file inside your active mod folder (`mods/<your_mod>/botcal.dat`) on map load and calibrates bot burst pacing, recoil handling, and effective engagement distances to match your custom guns, while vanilla MW3 matches stay on stock calibration.

---

## 5. Built-In Playtest Feedback Kit (`!bug`)

1. Enable **Playtest Feedback Recording** under **BOT WARFARE -> Lobby & Bots**.
2. Type **`!bug <short note>`** in game chat whenever you spot a stuck bot, strange route, or gameplay issue.
3. At match end, BWR automatically writes a privacy-scrubbed **`< 10 MB` ZIP** (bookmarks, short black-box trace slices around each bookmark, and sanitized match metadata with zero personal paths, usernames, or IP addresses) to `%LOCALAPPDATA%\BotWarfareReborn\reports\` (keeping only the latest 5 ZIPs).
4. Attach the ZIP directly to a GitHub Bug Report.
