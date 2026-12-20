# Bot Warfare Reborn (BWR)

**Lively MW3 multiplayer bot lobbies, offline or on your own server for Call of Duty: Modern Warfare 3 (Plutonium IW5).**

![Bot Warfare Reborn gameplay showcase](assets/hero.webp)

A variety of systems allow bots to express a range of behaviours that you haven't experienced from MW3 bots before. They experience real recoil, hear real sounds and work off information available to them and the team, with which they model their internal understanding of a match. They can influence each other and coordinate pushes and holds together. Bots can dynamically throw grenades and evade killstreaks based on their understanding of a map, and this mod comes with support for **66 pre-baked Maps** including DLC and community-made MW2 and CoD4 maps from the forum. (Map files have to be owned or downloaded from the Forum.)

You can play alone from a Private Match lobby, join up with friends via LAN or host the bots on a dedicated server. Bots can be configured right in the Private Match lobby screen or via the configuration files on a server. During a live match you can change the bots' configuration by pressing `N` to open the in-game menu.

---

## What Makes BWR Different

- **Live Private Match Lobbies:** Bots trickle into your lobby with real names, ranks, and prestige icons. Hit **Shuffle Lobby** for a fresh roster, press **START GAME**, and those exact bots load straight into the match.
- **Fair, Human-Feeling Difficulty:** Pick from **6 skill tiers** (*Rookie* to *Legend*), **Mixed** lobbies, or specialty modes like **Unc** (calmer, methodical older players), **Unfair**, and **Perfect Aim No Brain**. Low tiers feel approachable, high tiers stay sharp without wallhacks, and **Own-Team Level** lets you tune your teammates separately.
- **66 Pre-Baked Maps with Smooth Movement:** Native C++ 3D navigation lets bots vault, climb ladders, pre-aim corners, use low cover and windows, and move smoothly across all 36 MW3/DLC/Face Off maps, 5 Plutonium classics, and 25 community MW2/CoD4 ports.
- **Real Tactics & Objective Play:** Bots play every mode properly (2-flag Domination control, smoked S&D plants/defuses, Kill Confirmed tags, Infected rushes), hear footsteps and gunfire around corners, cook grenades, use launchers, and duck indoors under AC-130s and Reapers.
- **Distinct Personalities & Banter:** Rushers, Snipers, Campers, Gremlins, Corner Rats, and more, complete with rivalries, buddy pairs, and in-game chat banter.
- **Full Menu Control & Easy Setup:** A redesigned MW3-style Bot Warfare menu with 4 one-click presets (*Classic Casual*, *Sweaty Lobby*, *Pure Chaos*, *Tactical*), loadout bans (toggle shields, grenades, mines, knives, or cheesy deathstreaks), an in-game Host Menu (`N` key), and an end-of-match Next Match bar.
- **CoD Weapon Lab Ready:** Automatically adapts to custom weapon balance mods exported by [CoD Weapon Lab](https://github.com/FoxAndBirch/cod-weapon-lab).

Want the full breakdown of every feature, personality, and mode playbook? See [FEATURES.md](FEATURES.md).

---

## See It in Action

### Live Private Match Lobby
Watch bots trickle straight into your Private Match lobby with real names, difficulty-matched levels, and prestige icons, then drop right into your match when you press **START GAME**.

![Live Private Match lobby with bots joining](assets/bots-join-lobby.gif)

### Redesigned Bot Warfare Menu
Browse all settings in a clean MW3-style Private Match menu with one-click presets, difficulty and rank controls, loadout bans, personality tuning, and live hover descriptions.

![Redesigned Bot Warfare Private Match menu pages](assets/bot-menu-showcase.gif)

### End-of-Match Next Match Menu
Keep the matches rolling without dropping back to the lobby. When a game ends, skip straight from the scoreboard (`TAB`) into the mouse-clickable **Next Match** screen to pick your next map (including custom maps) and game mode, tweak bot count, difficulty, or full bot settings on the fly, and jump right into the next round.

![End-of-match Next Match menu with map, mode, and bot setup controls](assets/end-game-menu.gif)

---

## 3-Step Install (Single-Player / LAN)

1. **Close MW3 / Plutonium completely** before installing.
2. **Download & run `BotWarfareReborn-<ver>-Setup.exe`** from [GitHub Releases](https://github.com/FoxAndBirch/bot-warfare-reborn/releases/latest) (or extract `BotWarfareReborn-<ver>-Portable.zip` and follow `READ ME FIRST.txt`).
   - *Windows SmartScreen note:* Because this is an unsigned open-source indie release, Windows Defender SmartScreen may show *"Windows protected your PC"* on first launch. Click **More info -> Run anyway** (optional: you can verify the download against `SHA256SUMS.txt` on the Releases page).
3. **Launch Plutonium in LAN mode**, open **PRIVATE MATCH -> BOT WARFARE** to pick a preset or customize bot count and skill, watch your lobby fill up, and press **START GAME**.

### Dedicated Server Admins (LAN or Internet)

Download `BotWarfareReborn-<ver>-DedicatedServer.zip` from [GitHub Releases](https://github.com/FoxAndBirch/bot-warfare-reborn/releases/latest). It contains only server-side files (`z_svr_bots.iwd`, `botnav.dll`, `bottickfix.dll`, `.dedicated` markers, 66-map navigation data, `server.cfg.example`, and the full host guide in [DEDICATED-SERVER.md](DEDICATED-SERVER.md)) with zero client files.

---

## 66 Pre-Baked Maps (41 Built-In + 25 Community Forum Ports)

BWR ships pre-baked **bot navigation data only** (never retail or community map `.ff` files):

- **36 MW3 Stock, DLC & Face Off Maps:** All 16 launch maps, all 13 MW3 DLC maps (including *Terminal*), and all 7 Face Off maps (from your MW3 / DLC installation).
- **5 Plutonium IW5 Built-In Classics:** *Favela*, *Highrise*, *Rust*, *Skidrow*, and *Nuketown* (included automatically by Plutonium IW5).
- **25 Optional Community Forum Ports (MW2 & CoD4 Classics):** *Afghan*, *Ambush*, *Bailout*, *Carnival*, *Countdown*, *Crash*, *Creek*, *Crossfire*, *Derail*, *District*, *Downpour*, *Estate*, *Fuel*, *Invasion*, *Karachi*, *Overgrown*, *Salvage*, *Scrapyard*, *Shipment*, *Storm*, *Sub Base*, *Trailer Park*, *Underpass*, *Vacant*, and *Wasteland*.
  - **Where to get the map files:** Download any of these community ports (or other custom maps) from the [Plutonium Forums Custom Maps List](https://forum.plutonium.pw/topic/19591/custom-maps-list-updated-7-9-24) and extract each map folder into `%LOCALAPPDATA%\Plutonium\storage\iw5\usermaps\` (for example, `usermaps\mp_afghan\mp_afghan.ff`). BWR's pre-baked bot nav data activates automatically as soon as a map is installed.
- **Day-1 Support for Any Other Custom Map:** Bake any additional installed custom map with [BWR Map Studio](https://github.com/FoxAndBirch/bwr-map-studio) or drop baked nav files into `usermaps/<map>/botnav/`, then pick installed custom maps right from the in-lobby **Custom Map** selector or end-of-match **Next Match** menu.

*Missing a DLC pack or playing an unbaked custom map?* No problem: just pick maps you have installed, and any custom map without a navmesh yet loads cleanly with a clear in-game notice instead of crashing or hanging.

---

## Playtest Feedback & `!bug` Reporting

Spot a stuck bot, weird route, or strange decision? Help us fix it in seconds:

1. Open **PRIVATE MATCH -> BOT WARFARE -> Lobby & Bots** and turn **Playtest Feedback Recording** to **ON**.
2. During your match, type **`!bug <short note>`** in game chat (for example, `!bug bot stuck on forklift`) whenever you see an issue.
3. When the match ends, BWR automatically packs a small (`< 10 MB`), privacy-scrubbed report ZIP (no Windows username, local paths, or IP addresses) into:
   `%LOCALAPPDATA%\BotWarfareReborn\reports\`
4. Attach that ZIP to a [GitHub Bug Report](https://github.com/FoxAndBirch/bot-warfare-reborn/issues/new?template=bug_report.yml). BWR keeps only your last 5 reports so disk usage stays bounded.

---

## Companion Projects: CoD Weapon Lab & BWR Map Studio

- **[CoD Weapon Lab](https://github.com/FoxAndBirch/cod-weapon-lab):** Rebalance MW3 weapons with real ballistics charts and have BWR bots automatically adapt to your custom damage, fire rate, recoil, and range profiles.
- **[BWR Map Studio](https://github.com/FoxAndBirch/bwr-map-studio):** Turn any custom or ported MW3 map under `usermaps/` into a bot-ready map in minutes with a visual desktop inspector and standalone CLI.

---

## Uninstall & FAQ

### How do I uninstall?
Close MW3 / Plutonium and run the **Bot Warfare Reborn Uninstaller** from Windows Apps & Features (or the uninstall script in the portable archive). It removes all BWR files and restores any backed-up `.stock` lobby UI files cleanly.

### Why don't the Bot Warfare menus show up in Online mode?
BWR disables its local Bot Server and hides all BWR menus whenever Plutonium is running in Online mode so Online stays completely vanilla. Switch Plutonium to **LAN mode** to see the **BOT WARFARE** menu and play with bots. If you are already in LAN mode and the menu still does not appear after a Plutonium update, check `plugins/bwded/arm_error.txt` and look for a BWR compatibility release on GitHub.

### Can I play without all MW3 DLC packs or on custom maps?
Yes. Just pick maps you have installed, and drop any community map ports you want into `storage\iw5\usermaps\`. Missing DLC maps are skipped cleanly, and unbaked custom maps load with a clear notice instead of crashing.

### How do I use only my own custom bot names from `bots.txt`?
Open **PRIVATE MATCH -> BOT WARFARE -> Lobby & Bots** and set **Bot Name Generator** to **OFF**. The lobby immediately switches to using only the names in `storage\iw5\bots.txt` (3–15 characters, one per line), and the setting is saved automatically across game restarts.

### How do I change bot count or difficulty mid-match?
Press **`N`** (Action Slot 1) during a match to open the in-game Host Menu. Use **`W`/`S`** to move between rows, **`A`/`D`** to step values backward or forward, **`SPACE`** to trigger actions, and **`N`** to go back or close.

---

## Credits & Attribution

- **Huge thanks to INeedGames / INeedBot(s):** Bot Warfare Reborn stands on the shoulders of **INeedGames' original [IW5 Bot Warfare (`iw5_bot_warfare`)](https://github.com/ineedbots/iw5_bot_warfare)**, the classic mod that brought playable bots to MW3 and inspired this project from day one. Bot Warfare Reborn is licensed under **GPL-3.0** (see [`LICENSE`](LICENSE) for full license terms).
- **Platform:** Plutonium Team for Plutonium IW5 and the official `plutonium-sdk` (`https://plutonium.pw/`).
- **Community Heritage:** CoD4x Team, PeZBot Team, tinkie101, apdonato, and the original Bot Warfare waypoint creators and IW5 modding community.

See [`LICENSE`](LICENSE) for full licensing details.

*Built with AI-assisted development and testing using Google Gemini.*
