# Bot Warfare Reborn (BWR)

**Real MW3 multiplayer energy, offline or on your own server. Native C++ AI bots for Call of Duty: Modern Warfare 3 (Plutonium IW5).**

Drop into a full Private Match lobby, watch bots trickle in with real names, ranks, and prestige icons, hit **START GAME**, and play against AI that actually vaults ledges, slices corners, cooks grenades, calls in air support, ducks under roofs when a Reaper rolls overhead, and fights for every objective across **59 pre-baked maps**.

---

## Online & Anti-Cheat Safety (Read First)

> **LAN & Dedicated Server Only: Built to Protect Your Account**
>
> - **Zero injectors, zero cheats:** BWR uses no external memory injection (`CreateRemoteThread`, `WriteProcessMemory`, etc.). Every plugin loads strictly through Plutonium's official `plutonium-sdk` loader.
> - **Server-only native AI:** `botnav.dll` and `bottickfix.dll` run **exclusively inside dedicated servers** and hard-refuse any game client process.
> - **Online mode stays untouched:** Local Bot Server play is designed strictly for **Plutonium LAN mode** and **dedicated servers**. In Online mode, the Bot Server stays completely inactive so your account is never put at risk.
> - **Verify your download:** Every official GitHub Release ships with `SHA256SUMS.txt` so you can verify every installer and binary before running it.

---

## What Makes BWR Different

- **Live Private Match Lobby Bots:** Bots trickle straight into your Private Match lobby with real names, difficulty-matched levels, prestige icons, and a live player counter. Hit **Shuffle Lobby** for a fresh roster, press **START GAME**, and those exact same bots load straight into your match.
- **6-Tier Difficulty + `Unc` + Own-Team Level:** Scale bots from *Rookie* up to *Legend* across five human skill axes (Reflexes, Aim, Habits, Game Sense, and Steadiness) with zero wallhacks. Low-skill bots play with approachable Beginner Bad Hands panic aim, while high tiers stay sharp yet cleanly flankable. Try **`Unc`** (calm 20-year MW3 veteran who slices corners and never jump-spams), tune **Unc Cameo %** in *Mixed* lobbies, or set your own team's skill independently with **Own-Team Level**. Bot ranks and prestige icons scale automatically with their difficulty tier.
- **Believable Gunplay, Hit-Flinch & Tactical Foresight:** Weapon-paced bursts, real viewkick flinch when taking fire, honest off-axis ambush turns, prone and open-field cover ducking under heavy fire, crouched/prone room ambushes, and lane-threat foresight so bots pre-aim hot corners and reposition naturally.
- **59-Map 3D Navigation & Smooth 3 ms Movement:** Full pre-baked 3D polygon navmeshes with standing/crouch headroom, strict 18-unit step-up clearance, A* crouch-cost routing, jump/mantle/ladder traversal, corner pre-aiming, low cover, elevated window vantages, and a smooth 3 ms tick rate (`bottickfix.dll`) with zero jitter across all 59 pre-baked maps (22 MW2/CoD4 classics + Nuketown + 36 MW3 stock/DLC/Face Off maps).
- **Tactical Combat, Senses, Launchers & Sky Cover:** Directional 3D hearing through doorways and landings, quiet corner approaches, smoke screens, cooked and banked grenades, Bouncing Betty ducks, purposeful offensive launchers (RPG-7, SMAW, M320, XM25), opportunistic UAV Stinger takedowns, indoor sky-shadow shelter under AC-130s and Reapers, dynamic anti-air classes, and piloted killstreaks. Want pure gunplay or no cheese? Toggle **Bots throw grenades**, **Mines & C4**, **Bots melee / knife**, or **Deathstreaks** (`Off`, `All`, or `No Cheese`) cleanly from the lobby menu.
- **Real Mode Playbooks:** Purpose-built team strategies for TDM, Kill Confirmed, Domination (smart 2-flag control), Search & Destroy (smoke plants, outward defuse cover, fake-defuses), Capture the Flag, Demolition, Headquarters, Drop Zone, Sabotage, Team Defender, Infected (coordinated melee rushes, Throwing Knives, forward Tactical Insertions), Gun Game, and Free-for-All.
- **Living Bot Personalities:** Rushers, Snipers, Campers, Team Players, Marksmen, Corner Rats, Demolitionists, Gremlins, and more, complete with lobby chemistry, grudges, buddy pairs, optional human wingmen, and responsive in-game chat banter.
- **Redesigned Menus, Next Match Setup Bar & One-Click LAN Play:** Two-column MW3-style Private Match menu with 73 settings, 4 one-click presets (*Classic Casual*, *Sweaty Lobby*, *Pure Chaos*, *Tactical*), live hover descriptions, an in-game Host Menu (`N` key with live **Bot Target** stepper and `A`/`D` value stepping), and an end-of-match **Next Match Setup Bar** with intermission-safe Bot Settings. Press **START GAME** in LAN mode and BWR spins up your local dedicated server automatically.
- **CoD Weapon Lab Ready:** Automatically loads per-mod `mods/<slug>/botcal.dat` weapon calibration files exported by [CoD Weapon Lab](https://github.com/FoxAndBirch/cod-weapon-lab) for Mod Folder installs and server packages so bots immediately adapt to custom weapon balance mods.

---

## 59 Pre-Baked Maps (41 Built-In + 18 Community Forum Ports)

BWR ships pre-baked **bot navigation data only** (never retail or community map `.ff` files), complete with 3D polygon meshes, jumps, mantles, ladders, low cover, window vantages, and indoor roof-shadow data:

- **36 MW3 Stock, DLC & Face Off Maps:** All 16 launch maps, all 13 MW3 DLC maps (including *Terminal*), and all 7 Face Off maps (from your MW3 / DLC installation).
- **5 Plutonium IW5 Built-In Classics:** *Favela*, *Highrise*, *Rust*, *Skidrow*, and *Nuketown* (included automatically by Plutonium IW5).
- **18 Optional Community Forum Ports (MW2 & CoD4 Classics):** *Afghan*, *Bailout*, *Carnival*, *Crash*, *Derail*, *Estate*, *Fuel*, *Invasion*, *Karachi*, *Overgrown*, *Salvage*, *Scrapyard*, *Storm*, *Sub Base*, *Trailer Park*, *Underpass*, *Vacant*, and *Wasteland*.
  - **Where to get the map files:** Download any of these community ports (or other custom maps) from the [Plutonium Forums Custom Maps List](https://forum.plutonium.pw/topic/19591/custom-maps-list-updated-7-9-24) and extract each map folder into `%LOCALAPPDATA%\Plutonium\storage\iw5\usermaps\` (for example, `usermaps\mp_afghan\mp_afghan.ff`). BWR's pre-baked bot nav data activates automatically as soon as a map is installed.
- **Day-1 Support for Any Other Custom Map:** Bake any additional installed custom map with [BWR Map Studio](https://github.com/FoxAndBirch/bwr-map-studio) or drop baked nav files into `usermaps/<map>/botnav/`, then pick installed custom maps right from the in-lobby **Custom Map** selector or end-of-match **Next Match** menu.

*Missing a DLC pack or playing an unbaked custom map?* No problem: just pick maps you have installed, and any custom map without a navmesh yet loads cleanly with a clear in-game notice instead of crashing or hanging.

---

## 3-Step Install (Single-Player / LAN)

1. **Close MW3 / Plutonium completely** before installing.
2. **Download & run `BotWarfareReborn-<ver>-Setup.exe`** from GitHub Releases (or extract `BotWarfareReborn-<ver>-Portable.zip` and follow `READ ME FIRST.txt`).
   - *Windows SmartScreen note:* Because this is an unsigned open-source indie release, Windows Defender SmartScreen may show *"Windows protected your PC"* on first launch. Verify the installer hash against `SHA256SUMS.txt`, then click **More info -> Run anyway**.
3. **Launch Plutonium in LAN mode**, open **PRIVATE MATCH -> BOT WARFARE** to pick a preset or customize bot count and skill, watch your lobby fill up, and press **START GAME**.

### Dedicated Server Admins (LAN or Internet)

Download `BotWarfareReborn-<ver>-DedicatedServer.zip` from GitHub Releases. It contains only server-side files (`z_svr_bots.iwd`, `botnav.dll`, `bottickfix.dll`, `.dedicated` markers, 59-map navigation data, `server.cfg.example`, and the full host guide in [DEDICATED-SERVER.md](DEDICATED-SERVER.md)) with zero client files.

---

## Playtest Feedback & `!bug` Reporting

Spot a stuck bot, weird route, or strange decision? Help us fix it in seconds:

1. Open **PRIVATE MATCH -> BOT WARFARE -> Lobby & Bots** and turn **Playtest Feedback Recording** to **ON**.
2. During your match, type **`!bug <short note>`** in game chat (for example, `!bug bot stuck on forklift`) whenever you see an issue.
3. When the match ends, BWR automatically packs a privacy-scrubbed **`< 10 MB` report ZIP** (bookmarks, sliced black-box traces around each bookmark, and sanitized metadata with no Windows username, local paths, or IP addresses) into:
   `%LOCALAPPDATA%\BotWarfareReborn\reports\`
4. Attach that ZIP to a [GitHub Bug Report](.github/ISSUE_TEMPLATE/bug_report.yml). BWR keeps only your last 5 reports so disk usage stays bounded.

---

## Companion Projects: CoD Weapon Lab & BWR Map Studio

- **[CoD Weapon Lab](https://github.com/FoxAndBirch/cod-weapon-lab):** Rebalance MW3 weapons and have BWR bots immediately understand your custom damage, fire rate, recoil, and range profiles. Mod Folder installs and server exports write per-mod `mods/<slug>/botcal.dat` files directly beside your `mod.ff` so vanilla MW3 stays untouched while modded matches play smartly out of the box (Core Patch installs run with empty `fs_game` and keep stock bot calibration).
- **[BWR Map Studio](https://github.com/FoxAndBirch/bwr-map-studio):** Turn any custom or ported MW3 map under `usermaps/` into a bot-ready map in minutes with a visual desktop inspector and standalone CLI.

---

## Uninstall & FAQ

### How do I uninstall?
Close MW3 / Plutonium and run the **Bot Warfare Reborn Uninstaller** from Windows Apps & Features (or the uninstall script in the portable archive). It removes all BWR files and restores any backed-up `.stock` lobby UI files cleanly.

### Why does the lobby say "Bot Server inactive"?
BWR disables its local Bot Server whenever Plutonium is running in Online mode to keep your account safe. Switch Plutonium to **LAN mode** to play with bots. If you are already in LAN mode and still see the notice after a Plutonium update, check `plugins/bwded/arm_error.txt` and look for a BWR compatibility release on GitHub.

### Can I play without all MW3 DLC packs or on custom maps?
Yes. BWR ships bot navigation data for all 59 pre-baked maps (36 MW3 stock/DLC/Face Off maps, 5 Plutonium built-in classics, and 18 optional community forum ports), without bundling any map `.ff` files. Grab any of the 18 community ports you want from the [Plutonium Forums Custom Maps List](https://forum.plutonium.pw/topic/19591/custom-maps-list-updated-7-9-24) and drop them into `storage\iw5\usermaps\`. If you don't own a DLC pack or haven't installed a custom map, simply pick maps you have installed, and unbaked custom maps fall back gracefully without crashing.

### How do I change bot count or difficulty mid-match?
Press **`N`** (Action Slot 1) during a match to open the in-game Host Menu. Use **`W`/`S`** to move between rows, **`A`/`D`** to step values backward or forward, **`SPACE`** to trigger actions, and **`N`** to go back or close.

---

## Credits & Attribution

- **Huge thanks to INeedGames / INeedBot(s):** Bot Warfare Reborn stands on the shoulders of **INeedGames' original [IW5 Bot Warfare (`iw5_bot_warfare`)](https://github.com/ineedbots/iw5_bot_warfare)**, the classic mod that brought playable bots to MW3 and inspired this project from day one. Bot Warfare Reborn is licensed under **GPL-3.0** (see [`LICENSE`](LICENSE) for full license terms).
- **Platform:** Plutonium Team for Plutonium IW5 and the official `plutonium-sdk` (`https://plutonium.pw/`).
- **Community Heritage:** CoD4x Team, PeZBot Team, tinkie101, apdonato, and the original Bot Warfare waypoint creators and IW5 modding community.

See [`LICENSE`](LICENSE) for full licensing details.

*Built with AI-assisted development and testing using Google Gemini.*
