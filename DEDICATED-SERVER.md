# Bot Warfare Reborn: Dedicated Server Host Manual

Complete setup and configuration guide for running **Bot Warfare Reborn (BWR)** on a headless **Plutonium IW5 (MW3)** dedicated server, on LAN or the public internet.

No Python, no client UI files, and no manual patching required.

---

## 1. Quick Start (5 Minutes)

### Step 1: Download the server pack
Grab **`BotWarfareReborn-<ver>-DedicatedServer.zip`** from the GitHub Releases page. It contains **server-only files** (zero client UI or client DLLs):

```text
<PlutoniumServerRoot>/
  server.cfg.example
  plugins/
    botnav.dll
    botnav.dedicated          # Required marker: arms botnav.dll on dedicated servers
    bottickfix.dll
    bottickfix.dedicated      # Required marker: arms 3 ms bot ticking on dedicated servers
    botnav/
      botchat.default.txt     # Shipped banter lines
      mp_*.bna / .bnm1 / ...  # Pre-baked 66-map 3D navigation & cover data
  storage/
    iw5/
      z_svr_bots.iwd          # Core mod scripts
      bots.txt                # Curated bot names
      scripts/
        mp/
          botplay_adapter.gsc # Bridge between GSC and botnav.dll
```

Extract the ZIP straight into your Plutonium server root folder so `plugins/` and `storage/` line up with the existing folders.

> **Keep the `.dedicated` marker files in `plugins/`.** Both `botnav.dll` and `bottickfix.dll` check for those markers plus an engine-level headless server check, and both unconditionally refuse to load inside a normal game client.

### Step 2: Create `server.cfg`
Copy `server.cfg.example` to `storage/iw5/server.cfg` (or your server's active config path) and edit `sv_hostname`, `bots_manage_fill`, `bots_skill`, and `sv_maprotation`.

### Step 3: Launch the server
Plutonium IW5 uses `+set dedicated 2` for public internet servers and `+set dedicated 1` for LAN servers.

**Public Internet Server:**
```bat
plutonium-bootstrapper-win32.exe iw5mp "C:\Games\MW3" +set dedicated 2 +set net_port 27016 +set sv_config "server.cfg" +start_map_rotate
```

**LAN-Only Server:**
```bat
plutonium-bootstrapper-win32.exe iw5mp "C:\Games\MW3" -lan -no-upnp +set dedicated 1 +set net_port 27016 +set sv_config "server.cfg" +start_map_rotate
```

*(If your server launcher script passes a Plutonium server key with `+set key "<YOUR_SERVER_KEY>"`, keep it alongside the flags above as usual.)*

---

## 2. Verifying Everything Loaded

Once the first map loads, watch the server console for:
- Bots connecting and logging their difficulty and personality assignments.
- **No** `NOT ARMED` or `NOT READY` lines from `botnav` or `bottickfix`.
- **No** `Bot Warfare WARNING` about missing native tables or missing nav data.

Make sure `set bots_step_ms "3"` is present in your `server.cfg`. Without it, `bottickfix.dll` stays in pass-through mode (`0`) and bots fall back to stock 50 ms movement steps instead of smooth 3 ms steps.

---

## 3. Core Server Configuration Reference

Every dvar below can go directly into `server.cfg` using `set <dvar> "<value>"`.

### Population, Slot Management & Idle CPU
IW5 supports up to **18 total players** (`sv_maxclients "18"`), counting humans and bots together.

| Dvar | Default | What it does |
| :--- | :--- | :--- |
| `bots_manage_fill` | `0` | Target player/bot count (set e.g. `12` for 6v6, `18` for full Ground War). |
| `bots_manage_fill_mode` | `0` | `0` = total player count (humans replace bots); `1` = fixed bot count up to free slots; `4` = total count plus auto-fill to keep unequal human teams balanced. |
| `bots_manage_fill_kick` | `0` | Set to `1` on public servers so bots automatically leave as real players join. |
| `bots_manage_fill_watchplayers` | `0` | Set to `1` on public servers to keep **0 bots while the server is empty** and spawn them the moment a human connects (saves CPU when idle). |
| `bots_manage_fill_spec` | `1` | Count spectators toward `bots_manage_fill`. |
| `bots_wait_human_start` | `-1` | `-1` = auto, `1` = hold prematch countdown until a human loads in, `0` = off. |
| `bots_match_start_time` | `-1` | Override prematch countdown seconds (`-1` = stock, or `0`, `3`, `5`, `10`, `15`). |
| `bots_main_kickBotsAtEnd` | `0` | Kick bots at match end before map change (leave `0` for normal persistent rosters). |

### Admin Access for the In-Game `N` Menu
On public servers, **set `bots_main_firstIsHost "0"`** and list your admins by Plutonium GUID so random players cannot change server bot settings mid-match:

```cfg
set bots_main_firstIsHost "0"
set bots_main_GUIDs "1234567,7654321"   // Comma-separated Plutonium GUIDs
```

On private/friends servers where you want whoever joins first to control the `N` menu, set `bots_main_firstIsHost "1"`.

### Teams & Balancing
| Dvar | Default | What it does |
| :--- | :--- | :--- |
| `bots_team` | `"autoassign"` | `"autoassign"`, `"allies"`, `"axis"`, or `"custom"` (uses `bots_team_amount`). |
| `bots_team_amount` | `0` | Number of Axis players/bots when `bots_team "custom"`. |
| `bots_team_force` | `0` | `1` = strictly enforce team balance or forced team assignment. |
| `bots_team_mode` | `0` | `0` = balance total team size (humans + bots); `1` = balance bots only. |
| `bots_team_human_bias` | `1` | Keeps human teams even when auto-assigning bots. |

### Difficulty & Skill Tiers
Set `bots_skill` to any tier name below (legacy numbers `0..4` also still work):

| Value | Playstyle |
| :--- | :--- |
| `"mixed"` | Public-lobby spread across all 6 human tiers plus rare *Unc* cameos (never rolls *Unfair*). |
| `"rookie"` | First night on MW3: slower reactions, wider sprays, misses obvious mines. |
| `"casual"` | Weekend pub player: basic cover and awareness. |
| `"regular"` | **Default.** Balanced pub feel: dynamic strafing, cover use, objective smokes, buddy trades. |
| `"veteran"` | Strong regular: crisp peeks, cooked/dodged grenades, Betty ducks, sidearm swaps, class counters. |
| `"elite"` | Top-of-scoreboard pub player: sharp utility, coordinated trades, camper memory. |
| `"legend"` | Human-limit pub star: tightest fair reactions, still cleanly flankable with zero wallhacks. |
| `"unc"` | Older, calmer, methodical player: slower reflexes with sharp map sense, slices corners, zero jump-spam, never tilts, grounded loadouts. |
| `"unfair"` | Arcade challenge mode off the human ladder: instant reactions and pinpoint aim. |
| `"aim_only"` | Perfect aim paired with rookie-level movement and habits. |

| Dvar | Default | What it does |
| :--- | :--- | :--- |
| `bots_skill` | `"regular"` | Global bot difficulty tier (or enemy team tier when `bots_skill_own_team` is set). |
| `bots_skill_own_team` | `"same"` | Set your teammates' skill independently in team modes (same values as `bots_skill`, or `"same"`). |
| `bots_skill_unc_cameo` | `50` | Percent chance (`0..100`) a `mixed` match rolls up to 2 *Unc* cameos. |
| `bots_loadout_rank` | `-3` | Bot rank scaling (`-3` = auto-match each bot's difficulty tier; `1..80` = fixed rank). |
| `bots_loadout_prestige` | `-2` | Bot prestige icon scaling (`-2` = auto-match difficulty tier; `0..20` = fixed prestige). |

### Lobby Chemistry, Personalities & Antics
| Dvar | Default | What it does |
| :--- | :--- | :--- |
| `bots_brain_chemistry` | `-1` | `-1` = Auto (mode/map aware), `0` = Balanced, `1` = Turf-War Blitz, `2` = Tactical Crossfire, `3` = Powder-Keg Chaos, `4` = Siege Clash. |
| `bots_personality` | `1` | `0` = off, `1` = random archetype per bot, `2` = force everyone to `bots_personality_force`. |
| `bots_personality_force` | `"rusher"` | Archetype ID when `bots_personality "2"` (e.g. `rusher`, `camper`, `sniper`, `quickscoper`, `demolitionist`, `rambo`, `sweat`, `bot`, `teamplayer`, `coward`, `loudmouth`, `gremlin`, `streamer`, `rifleman`, `lurker`, `pointman`, `heavy`, `marksman`, `rat`). |
| `bots_personality_names` | `1` | Bot names nudge which archetype a bot rolls. |
| `bots_personality_names_stable` | `0` | `1` = the same bot name always rolls the same archetype every match. |
| `bots_personality_streamer` | `50` | Percent chance (`0..100`) a match spawns a Streamer (at most 1 per match). |
| `bots_personality_actualbot` | `50` | Percent chance (`0..100`) a match rolls an *Actual Bot* personality. |
| `bots_antics` | `1` | Master switch for grudges, meltdowns, teabagging, 360s, and knife charges. |
| `bots_antics_grudge` | `1` | Bots hold grudges against players who keep killing them (`bots_antics_grudge_max` caps simultaneous hunters, default `1`). |
| `bots_antics_tbag` | `1` | Teabagging after kills when safe. |
| `bots_buddy_pairs` | `1` | Bots pair up and trade kills. |
| `bots_buddy_human` | `1` | Friendly bots can act as a human player's wingman. |
| `bots_social_hunt` | `1` | Enemy bots coordinate to stop a player on a killstreak (`bots_social_hunt_streak`, default `5`). |

### Loadouts, Gear & Pure-Gunplay Controls
| Dvar | Default | What it does |
| :--- | :--- | :--- |
| `bots_play_nade` | `1` | Set to `0` for pure gunplay (suppresses all bot frags, tacticals, smoke, mines, and EMPs). |
| `bots_loadout_mines` | `1` | Allow bots to equip Claymores, Bouncing Betties, and C4. |
| `bots_play_knife` | `1` | Allow bots to use melee / knife attacks. |
| `bots_loadout_riot_shields` | `1` | Allow bots to equip Riot Shields. |
| `bots_loadout_offensive_launchers` | `1` | Allow RPG / SMAW / XM25 / Javelin (anti-air Stingers stay available when `bots_sky_guns` is on). |
| `bots_loadout_weapon_tubes` | `1` | Allow underbarrel grenade launchers. |
| `bots_loadout_stealth_perks` | `1` | Allow Blind Eye, Assassin, and Dead Silence. |
| `bots_loadout_deathstreaks` | `1` | `0` = off, `1` = all deathstreaks, `2` = No Cheese (bans Final Stand, Martyrdom, and Dead Man's Hand). |
| `bots_loadout_alt_streaks` | `1` | Allow Support and Specialist strike packages. |
| `bots_play_killstreak` | `1` | Allow bots to call in earned killstreaks. |
| `bots_sky_guns` | `2` | Anti-air response (`0` = off, `1` = basic, `2` = full class swap & stagger). |
| `bots_sky_shadow` | `1` | Bots take indoor cover under enemy AC-130s, Reapers, and Choppers. |

### Tactical AI & Movement
| Dvar | Default | What it does |
| :--- | :--- | :--- |
| `bots_step_ms` | `0` (set `3`!) | Native tick step in ms via `bottickfix.dll` (`3` recommended; `0` = stock 50 ms). |
| `bots_mode_strategy` | `1` | Dedicated team playbooks across all objective modes. |
| `bots_tactical_utility` | `1` | Smart smoke, Trophy Systems, backdoor Claymores, and Betty ducks. |
| `bots_push_clear` | `1` | Natural corner clearing and room-entry pre-aiming. |
| `bots_smoke_tactics` | `2` | Objective and crossing smoke screens (`0` = off, `2` = full). |
| `bots_hearing` | `2` | Footstep hearing & listener movement scaling (`0` = off, `2` = full). |
| `bots_hearing_v2` | `1` | Directional 3D hearing through doorways, corners, and landings (`0` = off, `1` = on). |
| `bots_quiet_approach` | `1` | Skilled bots drop sprint and creep near suspected enemies. |
| `bots_ambush_prone` | `1` | Allow bots to take prone ambush positions in cover or rooms (`0` = off, `1` = on). |

### In-Game Banter & Chat Replies
| Dvar | Default | What it does |
| :--- | :--- | :--- |
| `bots_banter` | `1` | Master switch for bot text chat. |
| `bots_main_chat` | `1.0` | Chat frequency multiplier (`0` = silent, `0.5` = quieter, `2.0` = very chatty). |
| `bots_banter_reply` | `1` | Bots respond when human players type in chat. |
| `bots_banter_reply_chance` | `95` | Percent chance (`0..100`) a bot replies to a player message. |
| `bots_banter_crossfire` | `1` | Bots reply to each other (strictly one hop, never loops). |
| `bots_banter_cooldown` | `6` | Minimum seconds before the same bot speaks again. |
| `bots_banter_global_cooldown` | `2` | Minimum seconds between any two bot messages lobby-wide (try `8` to `15` on busy 18-player servers). |

---

## 4. Ready-to-Use Server Presets

Drop any block below straight into `server.cfg`:

### Public 6v6 Pub Server (Auto-scales with humans, sleeps when empty)
```cfg
set sv_maxclients "18"
set bots_step_ms "3"
set bots_manage_fill "12"
set bots_manage_fill_mode "4"
set bots_manage_fill_kick "1"
set bots_manage_fill_watchplayers "1"
set bots_main_firstIsHost "0"
set bots_main_GUIDs "YOUR_GUID_HERE"
set bots_skill "mixed"
set bots_brain_chemistry "-1"
set bots_banter_global_cooldown "8"
```

### Competitive / No-Cheese Server (No shields, tubes, launchers, or deathstreaks)
```cfg
set sv_maxclients "12"
set bots_step_ms "3"
set bots_manage_fill "12"
set bots_manage_fill_mode "0"
set bots_manage_fill_kick "1"
set bots_skill "veteran"
set bots_brain_chemistry "2"
set bots_loadout_riot_shields "0"
set bots_loadout_offensive_launchers "0"
set bots_loadout_weapon_tubes "0"
set bots_loadout_deathstreaks "0"
set bots_banter_global_cooldown "12"
```

### Pure Gunplay Server (Zero bot grenades, mines, or streaks)
```cfg
set bots_step_ms "3"
set bots_skill "regular"
set bots_play_nade "0"
set bots_play_killstreak "0"
set bots_loadout_riot_shields "0"
set bots_loadout_offensive_launchers "0"
set bots_loadout_weapon_tubes "0"
```

---

## 5. Customizing Names, Chat, Custom Maps & Weapon Mods

### Custom Bot Names (`storage/iw5/bots.txt`)
Edit `storage/iw5/bots.txt` with one name per line. Plutonium reads names from the top of the file, so mix different styles near the top rather than grouping all sniper or streamer names together.

### Custom Chat Lines (`storage/iw5/botchat.txt`)
Copy `plugins/botnav/botchat.default.txt` to `storage/iw5/botchat.txt` and edit freely. `botnav.dll` always checks `storage/iw5/botchat.txt` first and never overwrites it during updates.

### Custom Maps & Ported Classics
BWR ships bot navigation data (never map `.ff` files) for all 66 pre-baked maps inside `plugins/botnav/`:
- **36 MW3 Launch, DLC & Face Off Maps** (including *Terminal*)
- **5 Plutonium IW5 Built-In Classics:** *Favela*, *Highrise*, *Rust*, *Skidrow*, and *Nuketown*
- **25 Optional Community Forum Ports (MW2 & CoD4 Classics):** *Afghan*, *Ambush*, *Bailout*, *Carnival*, *Countdown*, *Crash*, *Creek*, *Crossfire*, *Derail*, *District*, *Downpour*, *Estate*, *Fuel*, *Invasion*, *Karachi*, *Overgrown*, *Salvage*, *Scrapyard*, *Shipment*, *Storm*, *Sub Base*, *Trailer Park*, *Underpass*, *Vacant*, and *Wasteland*. Download the map `.ff` files you want to host from the [Plutonium Forums Custom Maps List](https://forum.plutonium.pw/topic/19591/custom-maps-list-updated-7-9-24) and drop them into `storage/iw5/usermaps/<mapname>/`. Any map files you don't install simply remain unused.

For additional community custom maps beyond those 66:
1. Bake nav files using **BWR Map Studio** (or grab a map's `.bna`/`.bnm1` pack).
2. Drop the nav files into `usermaps/<mapname>/botnav/` (or `plugins/botnav/`).
3. Add the map to `sv_maprotation`. Any map without baked nav data falls back safely without crashing.

### Pairing with CoD Weapon Lab Mods
1. Start the server with `+set fs_game "mods/<your_mod>"`.
2. Place the exported `botcal.dat` at `mods/<your_mod>/botcal.dat`.
3. `botnav.dll` automatically reads `botcal.dat` on map load so bots adjust burst length, recoil, and engagement range for your modded guns.

---

## 6. Troubleshooting

- **Bots do not spawn or console mentions missing native tables:** Verify both `storage/iw5/scripts/mp/botplay_adapter.gsc` and `plugins/botnav.dll` + `plugins/botnav.dedicated` are in place, and that your launch command includes `+set dedicated 1` or `+set dedicated 2`.
- **Bots move choppily (50 ms steps):** Check that `plugins/bottickfix.dll` and `plugins/bottickfix.dedicated` exist AND that `set bots_step_ms "3"` is in `server.cfg`.
- **Need detailed plugin startup logs:** In release dedicated mode, both DLLs stay quiet on disk by default so logs do not grow unbounded. To inspect plugin load/arm messages on disk, create an empty `plugins/bottickfix.log` file (or set `set bots_log_mirror "1"` in `server.cfg`) and restart the server.
- **Plutonium update warning (`NOT READY: engine function does not match`):** Both DLLs check engine signatures before touching anything and safely disarm if a Plutonium update shifts internal addresses. Watch the GitHub Releases page for a compatibility update.
