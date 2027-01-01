# Changelog: Bot Warfare Reborn (BWR)

All notable player-facing changes to **Bot Warfare Reborn** for Call of Duty: Modern Warfare 3 (Plutonium IW5).

---

## v1.3.0: Gaze Arbiter, Under-Fire & Reload-Cover Tactics, Dynamic S&D Offense, Recalibrated Tiers & Launchers/C4

### Highlights
- **Gaze Arbiter & Human Scanning:** unified gaze priority arbiter, mid-range audio/cold-hold glances, lost-sight tracking & natural look-around.
- **Under-Fire & Reload-Cover Tactics (ON by default):** bots duck into cover to reload, swap on dry mags & execute multi-leg escape sprints/cover-peeks under fire.
- **Rockets, Launchers, C4 & Mines:** looser launcher/tube play, reliable C4 throws, smarter mine handling & menu controls.
- **Lobby Player Cards & Chemistry Preview:** real clan tags, clean card alignment & upcoming Lobby Chemistry preview.
- **S&D Playbook & Dropped-Bomb Squads:** defending teams run dynamic offensive plays & attackers organize bomb retrieval.
- **Sharper Senses, Tiers, Carriers & Fast Shutdown:** recalibrated tiers, silenced-fire/teammate-death reactions, Juggernaut/TDef carrier polish, instant teardown & Betty aim fix.

### Detailed Changes
- **Unified Gaze Arbiter, Dynamic Mid-Range Audio & Human Gaze:**
  - Replaced competing look-priority hooks with a single unified **Gaze Arbiter** governing combat tracking, lost-sight tracking splits, reload-cover glances, vantage holds, cold-hold glances, and dynamic mid-range audio cues (with vertical frustum, sky-pitch, and ear-cue fixes).
  - Added **Human Gaze** natural scanning with calm idle horizon glances, smooth view sweeps, arrival-zone look-around, and anti-wall-stare protection while suppressing idle look-away near planted bombs, dropped bombs, and contested objectives.
  - Tuned movement Pre-ADS behavior (`bots_pre_ads_move`) so bots keep weapons ready around active corners without sprint-stutter.
- **Dynamic Reload, Reload-Cover v2 & Low-Ammo Discipline (Enabled by Default):**
  - Enabled `reload_cover_v2` and `low_ammo_discipline` by default so bots evaluate ammo state dynamically, step behind nearby cover to reload safely, hold corner cover on dry reloads, swap cleanly to a viable secondary when their primary runs dry in close fights, and hold low-ammo trigger discipline instead of spraying their last few rounds wildly.
- **Under-Fire Tactics & Retreat Escape-Sprint (Enabled by Default):**
  - Enabled `under_fire_tactics` by default so bots taking fire react situationally: peeking cover toward the real shooter's direction, committing to multi-leg retreat escape-sprints, weaving across open ground when flushed, and respecting bomb/objective proximity.
- **Juggernaut & Team Defender Carrier Overhaul:**
  - Upgraded Juggernaut and Team Defender flag-carrier behavior with direct public-carrier pursuit when no delivery pad exists, Hardcore HP-fraction carrier retreats, and guards blocking invalid prone reflexes on Juggernauts and no-prone weapons.
- **Looser Rockets & Grenade Launchers, Working C4 Throws, Active Mines & Menu Controls:**
  - Relaxed RPG-7, SMAW, M320, XM25, and underbarrel grenade-launcher engagement gates so bots fire explosive launchers naturally into contested lanes and enemy clusters instead of holding onto them all match.
  - Fixed bot C4 throw physics and remote detonation timing so C4 lands cleanly and detonates reliably during live fights and objective pushes.
  - Improved active Claymore and Bouncing Betty handling and added dedicated menu toggles so you can configure rockets, launchers, C4, and mines directly from the Private Match and In-Game Bot Menus.
- **Lobby Bot Player Cards, Real Clan Tags, Alignment Fix & Upcoming Chemistry Preview:**
  - Upgraded Private Match lobby bot rows with player cards, authentic clan tags, and fixed text/icon alignment across full lobbies.
  - Added an **Upcoming Lobby Chemistry** preview directly in the Private Match lobby so you can see the rolled match personality style before pressing **START GAME**.
- **Fast LAN Dedicated Shutdown & Non-Blocking Post-Match Report Packing:**
  - Sped up local LAN dedicated server teardown so session locks release almost immediately after a match ends instead of stalling lobby restarts.
  - Moved `!bug` post-match report compression to a non-blocking background streaming packer with low memory overhead so closing or switching matches stays instant.
- **Difficulty Ladder Recalibration, Active Awareness & Actual Bot % Menu Polish:**
  - Recalibrated the full difficulty ladder (*Rookie*, *Casual*, *Regular*, *Veteran*, *Elite*, *Legend*, and *Unc*) for clearer tier-to-tier separation across reaction timing, tracking, active awareness, and footstep hearing without artificial snap-aim.
  - Reordered **Actual Bot %** cleanly under Personalities in the Private Match and In-Game Bot Menus alongside Streamer and Femboy cameo settings.
- **Mine-Shooting Tunnel Vision Fix, S&D Dropped-Bomb Squad & Favela Roof Jump:**
  - Fixed bots getting tunnel-visioned when clearing enemy Claymores and Bouncing Betties; bots now immediately yield to visible live enemies instead of ignoring gunfights, and use crisp burst pulses to destroy mines cleanly.
  - Upgraded Search & Destroy attackers to break out of passive holdouts when the bomb is dropped, assigning the closest healthy attacker to retrieve it with spread escorts while respecting urgent round timers and keeping defending teams strictly zero-cheat.
  - Hardened Favela and narrow-ledge roof jumps so bots commit smoothly across elevated gaps without hesitating or falling short.
- **Silenced Fire & Teammate-Death Awareness:**
  - Refined silenced gunfire detection, teammate-death awareness, and near-miss snap tuning (default `bots_senses_nearmiss` raised to `250` with a new `Off (0)` menu option) so bots respond credibly to suppressed fire and nearby teammate deaths without unfair wallhacks.
- **Dynamic S&D Defending-Team Offense & Coordinated Pushes:**
  - Search & Destroy defending teams now run coordinated pre-plant offensive playbooks including forward site contests, quiet flanks, wing-first flash entries, and site-crunch rotations balanced across rounds (controlled by `bots_sd_def_offense`, enabled by default).
- **Bouncing Betty & Flat-Mine Aim Fix:**
  - Fixed bots shooting over low-profile Bouncing Betties and flat floor mines by calibrating downward floor-mine aim offsets and clear sightline checks, while preventing launchers and panic evades from misfiring at close mines.

---

## v1.2.0: Tactical Holds & Prone Overhaul, Proactive Reloads, Lobby Chemistry v2 & Map Data v3

### Highlights
- **Smarter Prone & Tactical Holds:** cleaner window vantages, off-angle holds & slope-safe ambushes.
- **Proactive Reloads Fixed (#2):** bots top up spent mags between fights & in S&D cover cleanly.
- **Domination & Lobby Chemistry v2:** smoother opening cap splits & richer lobby personalities.
- **Stair Overhang & Jump-Link Fixes:** no more stair-edge ducking or grounded jump-link loops.
- **Map Data v3 (Delta Update):** all 66 maps rebaked with cleaner stairs, doorways & drop-offs.
- **In-Game Changelog & Menu Polish:** full patch notes in-game, Play Now, EMP & Weapon Lab fixes.

### Detailed Changes
- **Full-Funnel Holds, Overlooks, Route-Angles & Improved Prone Mechanics:**
  - Upgraded bot positional holding across the entire decision funnel: bots now commit cleanly to window vantages, off-angle route holds, and arrival/ambush prone spots without oscillating between spots or letting passive roam candidates hijack active holds.
  - Added terrain-sloped and balcony-sloped corner sightline pre-checks, `±15 u` prone leg-room width checks matching MW3's prone box, body yaw-lock during the prone drop transition (fixing premature crouch downgrades), and external-suppression alignment guards (tall grass, water, Bouncing Betties).
  - Improved Free-for-All hold responsiveness with tighter transit bounds while keeping team-mode holds patient and natural, and fixed a mine-walk boundary loop where bots could oscillate around doorway corners before planting.
- **Proactive Low-Clip Reload Fix (GitHub Issue #2):**
  - Enabled `bots_low_clip_reload` by default (`1`) on MW3 so bots proactively top up partially spent magazines between gunfights instead of fighting on a few rounds until empty.
  - Fixed the sprint Catch-22, hurt-in-cover S&D lockout, 500 ms fast-path cache/sampling bugs, and reload sprint cancellation (while keeping full survival sprint during open-ground retreats, air-support shelter, and urgent bomb defuses), plus critically-low `<= 1.5 s` quiet-time capping and a `50%` S&D quiet reload floor after 5 s.
  - Retired 6 obsolete legacy `bots_reflex_reload*` config rows and documented `set bots_low_clip_reload "1"` in `server.cfg.example`.
- **Domination & Lobby Chemistry v2 Upgrades:**
  - Improved Domination opening capper locks, calm no-backtrack route splits, stable 2-cap defense splits, and contested-flag rescue coordination.
  - Upgraded Lobby Chemistry v2 with deeper match personality profiles, calm post-kill transitions, and tighter mode/round-restart consistency.
- **Stair Overhang Crouch Fix & Jump-Link Anti-Freeze:**
  - Fixed bots prematurely ducking or snagging on stair overhang crouch-slivers via runtime crouch-entry weighting and late-crouch boundary handling.
  - Fixed a shared short upward jump-link edge case (`LINK_JUMP` / `LINK_RUNJUMP`) where a bot grounded at takeoff could loop jump attempts in place.
- **In-Game Changelog Viewer, Menu, Killstreak & Weapon Lab Polish:**
  - Fixed Private Match Lobby update button clipping, upgraded the in-game update dialog to a full-width bulleted What's New billboard with a clickable **View Full Changelog** link, and added a paged **Full Changelog** viewer in the Bot Menu's **Updates & Info** tab.
  - Fixed clicking **Play Now** in the in-game Bot Menu mid-match so map reloads apply cleanly instead of stalling.
  - Fixed an EMP killstreak script error when a bot held EMP while an enemy Recon Drone was active.
  - Added LAN-only Weapon Lab core-patch auto-reapply and live player-name persistence in `bwded.dll` so Plutonium launcher updates never silently wipe active Weapon Lab patches.
- **Map Data v3 Pack (Delta-Updateable via Auto-Updater):**
  - Re-baked all shipping MW3 maps with stair-overhang crouch-fringe cleanup, snapped spawn anchor protection, the 2-part deep drop-lip clearance guard, reactive rooftop ladder descents, low-lintel doorways, cliff-rim safety, and full dead-end pruning. Existing `Map Data v2` players receive an automatic **`v2 -> v3` update** via `bwr-updater.exe`.

---

## v1.1.1: Objective Polish, Indoor Grenades, Foliage Vision & Menu Cleanup

- **Redesigned & Decluttered Bot Menus:**
  - Polished the Private Match Lobby, In-Game (`N` key), and End-of-Match bot menus with a cleaner Quick Setup layout, **Route & Flank Spread %** right in Quick Setup, and **All-Same Personality** organized under Personalities.
  - Auto-heals legacy `bw_ded_enable 0` configs on menu open so returning players are never silently stuck with bots disabled.
- **Smarter HQ & Objective Play (`bots_obj_tactics`):**
  - Improved Headquarters attack and defense scaling, bunker forward-defense positioning, flank guards, tactical stance/sector scanning around active objectives, and accurate neutral/overtime objective state handling across **HQ**, **Demolition**, **Global Thermonuclear War**, and **Arena**.
- **Indoor Grenade, Throwback & Doorway Polish:**
  - Fixed bots throwing emergency-dumped and thrown-back Frag grenades upward into low indoor ceilings - dumps and throwbacks now follow ceiling-aware flat/downward arcs and finish turning away from walls before release.
  - Bots now pause briefly outside doorways and close-range lethal throws instead of walking under roofs mid-pin-pull, while keeping open-field tactical throws mobile and preserving prone/crouch ambush holds.
- **Foliage Vision Depth & Posture Polish:**
  - Bots no longer get one-way X-ray vision from inside thick bushes or tall grass; deep stacked foliage conceals quiet targets, unsuppressed bolt-action shots reveal shooters cleanly, and bots blinded in thick grass rise just high enough to see over it instead of staring blindly into blades.
- **Automatic LAN Server Recovery:**
  - Hardened automatic LAN server cleanup and PID verification so a crashed match never leaves the local bot server stuck on the next launch.
- **Map Data v2 Pack (Delta-Updateable via Auto-Updater):**
  - Re-baked **Afghan** (fixed central bunker doorway, crevices, and cliff rim) plus 8 community forum maps (**Ambush**, **Carnival**, **Crash**, **Invasion**, **Karachi**, **Nuketown**, **Storm**, and **Sub Base**) with improved low-lintel doorways, 45-degree staircases, and full all-mode objective coverage. Existing players automatically receive a compact delta download via `bwr-updater.exe`.

---

## v1.1.0: Smarter Objective Battlefront, Route & Flank Spread, and Updater Name Fix

- **Smarter Objective Battlefront & Anti-Loop AI:**
  - Bots now coordinate pushes, holds, and flanks around active objectives across **Domination**, **Headquarters**, **Drop Zone**, **Kill Confirmed**, **Capture the Flag**, **Demolition**, and **Sabotage**, reading contested progress and defending approaches cleanly instead of piling into the same chokepoint.
  - Added anti-loop path routing and fair counter-flush behavior so bots break out of repeated route stalemates and pressure dug-in positions naturally without unfair wallhacks.
- **Tunable Route & Flank Spread (`bots_route_spread`, `0%-100%`, default `50%`):**
  - Added a new **Route & Flank Spread** setting to both the Private Match Lobby and the In-Game Bot Menu (`N` key) so you can dial how tightly bots push the main lanes (`0%`) versus spreading out onto side flanks (`100%`). Changes take effect live mid-match.
- **Bot Name Generator Toggle (`bw_ded_random_names`, default `ON`):**
  - Added a persistent **Bot Name Generator** ON/OFF toggle under **PRIVATE MATCH -> BOT WARFARE -> Lobby & Bots**. Turn it **OFF** to use only names from your `storage/iw5/bots.txt` file (saved across matches and restarts, and updates the live lobby roster immediately).
- **Auto-Updater LAN Player Name Preservation:**
  - Fixed the auto-updater (`bwr-updater.exe`) and LAN relaunch bridge so your in-game player name is preserved automatically after an update finishes and relaunches MW3 in LAN mode.

---

## v1.0.11: 1-Click Map Data Download & Clearer Missing-Map Notices

- **Clickable 1-Click Map Data Download In-Game:**
  - If the core mod is installed without the **Map Data Pack**, Bot Warfare Reborn now detects it immediately offline (bypassing the 6-hour update check cooldown) and shows a clickable **Download Map Data** banner/button in the Private Match lobby, Bot Warfare menu, in-game pause menu, and status bar.
  - Clicking **Download Map Data** launches `bwr-updater.exe` to automatically download, signature-verify, and install all 66 pre-baked maps.
- **Clear Shipped-Map vs. Custom-Map Notices:**
  - When bots are disabled because a map's `.bna` file is missing, the in-game notice now distinguishes all **66 pre-baked shipped maps** (directing you to click **Download Map Data** or run `bwr-updater.exe`) from **unknown custom maps** (directing you to bake them in **BWR Map Studio**).
- **Cleaner Updater Copy:**
  - Replaced generic `Map Data v0` status labels with clear `Map Data: Not Installed` and `Missing Map Data Pack - Downloading Map Data...` progress messages.

---

## v1.0.10: Toolchain Compatibility Fix

- Pinned the release build runner to Visual Studio v143 (`windows-2022`) with a PE linker version check so shipped DLLs stay 100% compatible with older Windows / Plutonium installs.

---

## v1.0.9: Believable Gunplay, Tactical Foresight, Offensive Launchers & Menu Overhaul

### Gunplay, Movement & Tactical Intelligence
- **Believable Shooting & Human Aim Feel:**
  - Bots now fire with weapon-appropriate burst lengths, recoil pacing, and natural spread control instead of robotic snap-beams.
  - Added realistic **hit-flinch** when bots take incoming fire so returning fire genuinely disrupts their aim.
  - Bots react smartly under heavy fire with **prone and open-field cover-ducking** when caught away from hard cover.
  - Added **Beginner Bad Hands** so *Rookie* and *Casual* bots play with approachable, human-like reaction and aim errors.
- **Sharper Spotting, Calibrated Shotguns & Cleaner Movement:**
  - Bots now spot dead-center targets more reliably, fight shotguns at Weapon Lab-calibrated ranges with distinct pump cover-peek vs. full-auto burst tactics, and turn cleanly into forward-facing movement rotations.
- **Tactical Foresight & Combat Anticipation:**
  - Bots read developing lane threats, sightlines, and teammate pressure a step ahead, pre-aiming hot corners, repositioning earlier, and making cleaner push/hold calls across all modes.
- **Offensive Launchers & Opportunistic UAV Stingers:**
  - Bots now carry, draw, fire, and stow offensive launchers (**RPG-7**, **SMAW**, **M320**, and **XM25**) against contested chokepoints and clustered enemies.
  - Anti-air bots take fast opportunistic **Stinger** shots to clear enemy UAVs and air support as soon as they have a clean sky line.
- **Infected Overhaul:**
  - Infected bots now coordinate melee rushes, line up sharper **Throwing Knife** picks, and place **Tactical Insertions** in forward spots to keep constant pressure on survivor holdouts.

### 66-Map Navigation Upgrade & 7 New CoD4 Classics
- **Full 66-Map Roster (41 Built-In + 25 Community Forum Ports):**
  - Added full pre-baked 3D navigation, cover/vantage, and roof-shadow data for 7 additional classic CoD4 community forum ports (*Ambush*, *Countdown*, *Creek*, *Crossfire*, *District*, *Downpour*, and *Shipment*), expanding the shipped pre-baked roster from 59 to **66 maps** (25 community ports).
  - Upgraded all pre-baked maps with accurate standing, crouch, and prone headroom clearance plus ceiling-clamped `<= 18`-unit step-up transitions so bots move smoothly through vents, stairs, and low walkways without snagging.
  - Fixed the **Arkaden** 2nd-floor walkway navigation and **Afghan** out-of-bounds edges so bots stay strictly inside playable space.

### Redesigned Menus, Loadout Controls & End-of-Match Flow
- **Expanded Private Lobby & Loadout Bans:**
  - Cleaner Private Lobby organization expanded to 73 settings with new loadout bans (including **Deathstreaks** `Off`, `All`, `No Cheese`, **Mines & C4**, and **Melee / Knife**) plus **Unc Cameo %**, **Bot Prestige**, **Actual Bot %**, **Wait-for-You**, and **Countdown** controls.
- **Redesigned In-Game Bot Menu (`N` key):**
  - Rebuilt into clean 15-row tabs with a live **Bot Target** stepper so you can scale the match roster or tweak rules mid-game without clutter.
- **End-of-Match Next Match Setup Bar & Intermission-Safe Settings:**
  - Queue your next map, game mode, and bot tweaks right from the end-of-match bar, with intermission-safe Bot Settings that stay responsive between rounds and matches.

---

## v1.0.8: 59-Map Expansion & Match-Start Polish

- **59 Pre-Baked Maps (41 Built-In MW3/DLC/Plutonium + 18 Community Forum Ports):**
  - Bundled full 3D navigation, cover/vantage, and roof-shadow data for 7 additional ported MW2/CoD4 forum maps (*Afghan*, *Carnival*, *Crash*, *Invasion*, *Karachi*, *Storm*, and *Sub Base*, including fresh *Storm* and *Invasion* rebakes), bringing the pre-baked community forum port lineup to 18 maps total (map `.ff` files are downloaded separately from the [Plutonium Forums Custom Maps List](https://forum.plutonium.pw/topic/19591/custom-maps-list-updated-7-9-24) into `usermaps/`).
  - Players who install those map `.ff` files get instant out-of-the-box bot support; unbaked or missing maps never break menu flow.
- **Wait-for-Human Match Start Timer Fix:**
  - Fixed prematch wait-for-human timer ordering so matches cleanly hold until you load in and spawn before running the countdown.
- **Friendly MW2/CoD4 Custom-Map Names:**
  - Non-obvious internal map codenames now display cleanly in Custom Maps and Next Match menus (*Carnival*, *Karachi*, *Sub Base*, *Wet Work*, *District*, *Ambush*, *Downpour*, *Chinatown*, *Winter Crash*).
- **BWR Map Studio v2.3.4:**
  - Fixed mantle-top handling for cleaner custom-map ledge bakes.

---

## v1.0.0: Public Release

### Live Lobby Bots & Difficulty-Matched Progression
- **Live Private Match Lobby Bots (Pure Lua):** Bots now trickle directly into your Private Match lobby list with real names, difficulty-matched levels, prestige icons, a live `N/18 Players` counter, and a **Shuffle Lobby** button. Pressing **START GAME** carries those exact same bots (matching names, ranks, prestiges, and skill tiers) straight into the match.
- **Difficulty-Matched Bot Ranks & Scoreboard Parity (`bots_loadout_rank`, default `Match Skill`):** Bots automatically roll realistic levels and prestiges matched to their difficulty tier (low-level recruits for *Rookie* up to high Prestige and Master Prestige for *Elite* and *Legend*, plus a broad prestige spread for *Unc*), with a 4-way **Bot Ranks** control on Page 1 (`Match Skill`, `Random`, `Match Host`, `Prestige 20`) and reliable scoreboard rank syncing across initial connect and Search & Destroy round restarts.

### Major New AI Systems (All Enabled by Default)
- **6-Tier Difficulty System + `Unc` + Own-Team Level:**
  - Expanded the difficulty menu to **Mixed**, **Rookie**, **Casual**, **Regular** *(default)*, **Veteran**, **Elite**, **Legend**, **Unc**, **Unfair**, and **Perfect Aim No Brain** powered by a unified 5-skill profile (*Reflexes*, *Aim*, *Habits*, *Game Sense*, *Steadiness*).
  - Added **Unc** mode: a calm, methodical older-player playstyle with patient corner slicing, zero jump-spam, zero tilt, and a grounded personality roster (plus rare *Unc* cameos in *Mixed* lobbies).
  - Added **Own-Team Level** (`bots_skill_own_team`) on Page 1 so players can tune friendly bots separately from enemies in team modes (auto-ignored in FFA, Gun Game, OIC, and Juggernaut; Infected-aware).
  - Preserved full backward compatibility with legacy numeric `bots_skill 0..4` configs and text aliases (`easiest`/`easy`/`medium`/`hard`/`hardest`).
- **Archetype & Weapon Expression:**
  - Refined all bot personalities with matched weapon/attachment loadouts, Assault/Support/Specialist strike packages, and dynamic in-fight movement postures.
  - Set Copycat Weapon Envy `OFF` by default for cleaner, more authentic class identities.
- **Mode Strategies Across All Major Gametypes:**
  - Purpose-built team playbooks for **Search & Destroy**, **Domination**, **Capture the Flag** (balanced attack/defense flag splits + honest 5-second carrier pings), **Drop Zone**, **Headquarters**, **Kill Confirmed**, **Infected** (survivor grouping + Throwing Knife offense), **Gun Game** (all weapon tiers with clean utility rules), **Demolition**, **Sabotage**, **Team Defender**, and **TDM / FFA**.
- **Tactical Utility & Combat Senses:**
  - Honest ordnance follow-ups, backdoor Claymores, objective Trophy Systems, overlook Smoke tactics, live grenade dodging and long-fuse frag throwbacks, Bouncing Betty crouch-ducks, Riot Shield / underbarrel / sidearm swaps, directional 3D hearing, quiet corner approaches, and Sky Shadow indoor cover against enemy air support.
  - Fixed **Bots throw grenades = OFF** (`bots_play_nade 0`) to cleanly suppress all bot frags, tacticals, smoke, mines, and EMPs while keeping gunplay and human-grenade dodging active.
- **Push Corner Clearing, 52-Map 3D Navigation & Day-1 Custom Map Support:**
  - Pre-baked 3D polygon navigation, jump/mantle/ladder links, tactical cover/vantage data, and roof-shadow maps across **52 maps**: all 16 MW3 launch maps, 13 MW3 DLC maps (including *Terminal*), 7 Face Off maps, **15 ported MW2/CoD4 classics** (*Bailout*, *Derail*, *Estate*, *Favela*, *Fuel*, *Highrise*, *Overgrown*, *Rust*, *Salvage*, *Scrapyard*, *Skidrow*, *Trailer Park*, *Underpass*, *Vacant*, *Wasteland*), and **Nuketown**, with graceful fallback on installs missing DLC packs.
  - Added **Day-1 Custom Map Support**: drop baked nav files into `usermaps/<map>/botnav/`, select installed custom maps directly from the in-lobby **Custom Map** picker or end-of-match **Next Match** menu, and get a clean one-time in-game notice on unbaked custom maps without hanging or crashing.
  - Smooth 3 ms bot movement ticks (`bottickfix.dll`) and low server frame overhead.

### Redesigned Menus & Local Play Experience
- **Private Match Lobby Menu:** Rebuilt into a two-column MW3-style interface with left sidebar categories, aligned `< Value >` steppers, `ON`/`OFF` pills, 4 one-click presets (*Classic Casual*, *Sweaty Lobby*, *Pure Chaos*, *Tactical*), **Reset to Defaults**, and live hover descriptions across all 65 settings.
- **In-Game Host Menu (`N` key):** Cleaner HUD alignment plus **`A`/`D` left/right value steppers** for quick mid-match adjustments.
- **One-Click LAN Dedicated Play:** Press **START GAME** in a LAN Private Match to launch a local dedicated server automatically with your lobby bot roster, all 65 settings, and active Weapon Lab mods forwarded.
- **Account Safety & Dedicated Server Support:**
  - Fail-closed safety banner keeps the local Bot Server and lobby bot overlays completely inactive in Online mode with zero disk writes.
  - Native AI DLLs strictly enforce dedicated-server-only loading and support both LAN and Internet (`+set dedicated 2`) dedicated servers.
- **Per-Mod Weapon Calibration (`botcal.dat`):** Automatically loads per-mod `botcal.dat` files generated by **CoD Weapon Lab** when playing custom weapon mods while leaving vanilla MW3 untouched.
- **Playtest Feedback Kit (`!bug`):** Optional lobby toggle that lets players type `!bug <note>` in game chat and automatically packs privacy-scrubbed `< 10 MB` report ZIPs (keeping only the latest 5) on match end.

---

## v0.9.0-beta: Closed Beta Foundation

- First complete native C++ dedicated-server bot engine (`botnav.dll` + `bottickfix.dll`) paired with rebuilt MW3 bot scripts (originally built on Bot Warfare 2.3.0 by INeedGames).
- Initial 52-map 3D navigation baking, native eyes/belief/body/brain pipeline, living bot personalities, killstreak piloting, and seamless local LAN dedicated server launcher.
- Standalone Windows installer (`Setup.exe`), Portable archive, Dedicated Server pack, and `SHA256SUMS.txt` verification.
