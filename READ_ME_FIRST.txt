================================================================================
  BOT WARFARE REBORN (BWR) -- READ ME FIRST
  Call of Duty: Modern Warfare 3 (Plutonium IW5)
================================================================================

1. ONLINE & ANTI-CHEAT SAFETY (PLEASE READ FIRST)
--------------------------------------------------------------------------------
- LAN & Dedicated Server Only: Bot Warfare Reborn is built strictly for
  Plutonium LAN mode and dedicated servers to keep your account safe.
- Zero Injectors, Zero Cheats: No external memory injection APIs are used.
  All plugins load strictly through Plutonium's official plugin SDK.
- Server-Only Native AI: botnav.dll and bottickfix.dll run EXCLUSIVELY inside
  dedicated servers and hard-refuse any game client process.
- Online Mode Stays Clean: In Online mode, the local Bot Server remains
  inactive so your account is never put at risk.
- Always close Plutonium and MW3 completely (check Task Manager for
  plutonium-bootstrapper-win32.exe and plutonium.exe) before installing,
  updating, or uninstalling files.


2. WINDOWS SMARTSCREEN & CHECKSUM VERIFICATION
--------------------------------------------------------------------------------
- Every official GitHub Release ships with SHA256SUMS.txt. Verify the SHA-256
  hash of your download before running any executable.
- Because BWR is an unsigned open-source indie release, Windows Defender
  SmartScreen may display "Windows protected your PC" on first launch.
  After verifying SHA256SUMS.txt, click "More info" -> "Run anyway".


3. QUICKSTART: PORTABLE.ZIP (SINGLE-PLAYER / LAN PRIVATE MATCH)
--------------------------------------------------------------------------------
1) Close Plutonium and MW3 completely.
2) Copy the included "plugins" and "storage" folders into your Plutonium
   folder:
     %LOCALAPPDATA%\Plutonium\
   (If you already have custom ui_mp menu files, back them up first.)
3) Launch Plutonium in LAN mode (-lan) and start MW3 Multiplayer.
4) Go to:  PRIVATE MATCH -> BOT WARFARE
   - Pick a quick preset (Classic Casual, Sweaty Lobby, Pure Chaos, Tactical)
     or adjust Bot Count, Difficulty, Personalities, and Tactics.
5) Press START GAME. BWR automatically starts a local LAN dedicated server
   with your selected map, mode, rules, and bot settings and connects you.
6) In-Match Host Menu: Press N (Action Slot 1) during a match to open the
   host menu (step Bot Target with [ - ] N [ + ], move rows with W/S, step
   values backward/forward with A/D, select with SPACE, go back with N).
   Between matches, use the Next Match Setup Bar to adjust Bot Target,
   Difficulty, or open full Bot Settings before loading the next map.

Note on Plutonium updates: If a future Plutonium update changes internal
addresses, BWR automatically pauses the local Bot Server for safety without
crashing your game and writes details to plugins\bwded\arm_error.txt.


4. QUICKSTART: DEDICATEDSERVER.ZIP (LAN OR INTERNET DEDICATED SERVERS)
--------------------------------------------------------------------------------
DedicatedServer.zip contains SERVER-ONLY files (zero client files):
  - storage/iw5/z_svr_bots.iwd
  - storage/iw5/scripts/mp/botplay_adapter.gsc
  - plugins/botnav.dll + plugins/botnav.dedicated + plugins/botnav/<map data>
  - plugins/bottickfix.dll + plugins/bottickfix.dedicated
  - server.cfg.example

Setup:
1) Extract DedicatedServer.zip into your dedicated server's Plutonium folder.
2) Keep plugins/botnav.dedicated and plugins/bottickfix.dedicated in place
   so both server plugins activate automatically on dedicated servers.
3) Copy server.cfg.example to storage/iw5/server.cfg and customize bot count,
   difficulty, chemistry, banter, and map rotation.
4) Start your server with +set dedicated 2 (Internet) or +set dedicated 1 (LAN)
   and +set sv_config "server.cfg" +start_map_rotate.


5. REPORTING BUGS WITH !bug (DISCORD-READY < 10 MB REPORTS)
--------------------------------------------------------------------------------
Spotted a stuck bot, weird route, or strange decision? Help us fix it fast:
1) In PRIVATE MATCH -> BOT WARFARE -> Lobby & Bots, turn
   "Playtest Feedback Recording" to ON.
2) During the match, type in chat:
     !bug <short description>
   Example:
     !bug bot stuck behind forklift near B flag
3) When the match ends, BWR automatically builds a privacy-scrubbed ZIP
   (under 10 MB, sliced +-45 seconds around each !bug bookmark, with Windows
   username, local paths, and IP addresses stripped) in:
     %LOCALAPPDATA%\BotWarfareReborn\reports\
4) Attach that ZIP to a Bug Report on GitHub. BWR automatically keeps only
   your last 5 match reports (max 500 MB) so disk space stays bounded.


6. CREDITS & LICENSE
--------------------------------------------------------------------------------
- Huge thanks to INeedGames for the original IW5 Bot Warfare (iw5_bot_warfare,
  https://github.com/ineedbots/iw5_bot_warfare, GPL-3.0). See README.md and LICENSE.
- Powered by Plutonium IW5 and the official plutonium-sdk.
- Built with AI-assisted development and testing using Google Gemini.
================================================================================
