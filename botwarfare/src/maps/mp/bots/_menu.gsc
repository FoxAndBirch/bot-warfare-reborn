/*
	_menu
	The host's in-game menu: who may hold it, its pages of rows, and what each row writes.
	The fork's own code throughout. It replaces the menu of upstream Bot Warfare (INeedGames,
	2021), and still offers every setting that menu offered, written to the same dvars.
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\gametypes\_hud_util;
#include maps\mp\bots\_bot_utility;

init()
{
    menu_settings();
    if ( isdefined( level.bot_menu_domain ) ) return;
    level.bot_menu_domain = spawnstruct();
    level thread menu_bind_players( level.bot_menu_domain );
}

/*
	The menu's own settings, registered the way every module registers its own: bots_main_menu
	turns the host menu on, bots_menu_rows is how many rows a page draws at once (MenuVisibleRows),
	bots_menu_debug is kept for the lab harness's probe table (tools/agentlab/run.py), and
	bots_menu_lab names the one bot a lab may give the menu (menu_host); 0 names none.
*/
menu_settings()
{
    if ( getdvar( "bots_main_menu" ) == "" ) setdvar( "bots_main_menu", 1 );
    if ( getdvar( "bots_menu_rows" ) == "" ) setdvar( "bots_menu_rows", 14 );
    if ( getdvar( "bots_menu_debug" ) == "" ) setdvar( "bots_menu_debug", 0 );
    if ( getdvar( "bots_menu_lab" ) == "" ) setdvar( "bots_menu_lab", 0 );
}

removeChildFixed( element )
{
	temp = [];
	
	for ( i = 0; i < self.children.size ; i++ )
	{
		if ( isdefined( self.children[ i ] ) && self.children[ i ] != element )
		{
			self.children[ i ].index = temp.size;
			temp[ temp.size ] = self.children[ i ];
		}
	}
	
	self.children = temp;
	
	element.index = undefined;
	element.parent = undefined;
}

destroyElemFixed()
{
	if ( !isdefined( self ) )
	{
		return;
	}
	
	if ( isdefined( self.parent ) )
	{
		self.parent removeChildFixed( self );
	}
	
	self destroyelem();
}

OpenSub( page, unused )
{
    if ( !self menu_callback_live() ) return;
    self menu_view( self.bot_menu_dispatch.session, page );
}

/*
	Places the submenu's rows, and hides the ones outside the window.

	The renderer used to put row i at a fixed y = -160 + i * 20 and draw all of
	them.  That is fine until a submenu outgrows the screen: the HUD is 480 tall
	with 0 at the centre, so row 21 lands at 260 and row 22 at 280 -- **off the
	bottom, and therefore unselectable rather than merely ugly**, because the
	cursor still walks onto rows nobody can read.  Senses and reflexes hit it
	first, at 23 rows.

	So the list scrolls.  The cursor is kept near the middle of the window where
	there is context either side of it, and clamped at both ends so the first
	and last screens are full rather than half empty.

	**A short menu is placed exactly where it always was**: with fewer rows than
	the window, first is 0 and every row keeps its old y.  That is deliberate --
	nine of the eleven submenus fit, and none of them should move.

	The elements are repositioned rather than destroyed and recreated. They are
	built once per submenu open, and rebuilding them on every cursor step would
	turn a scroll into a flicker.
*/
/*
	How many option rows a submenu draws at once.

	**Bounded by the HUD element budget, not by the screen.**  The menu already
	spends about thirteen elements on the main row, the shader, the scroller and
	the version string, and createfontstring simply stops returning usable
	elements a little over thirty -- with no error, which is why a submenu that
	grew past the limit lost its tail silently and looked like a scrolling bug.
	Capped at 14 labels (15 left no room for stock archived HUD elements on Bot
	settings, causing the last drawn row to show its value without a label).
	11 main entries, the shader, the scroller, and the version take 14 of the
	31 archived slots, so 14 labels leave 3 for stock. Any setting above 14 is
	clamped to 14 (menu_view).

	That ceiling is the client's 31 ARCHIVED elements (iw5mp.exe 0x507F80 copies
	the level's hud elements to a client into two arrays of 31, one for archived
	and one for not). Each row also has a value element created with archived=false
	so it uses the non-archived 31-element pool (shared with stock notify, lower
	message, and rank elements — about nine per player, more at match end),
	leaving the archived label budget untouched.
*/
MenuVisibleRows()
{
	rows = getdvarint( "bots_menu_rows" );

	// 0 means the dvar was never registered, not "no rows".
	if ( rows < 6 )
	{
		rows = 14;
	}

	return rows;
}

/*
	Fills the row pool from the options around the cursor.

	Each element is a *slot*, not an option: slot n always sits at the same y,
	and which option it shows depends on where the list is scrolled to.  That is
	what keeps the element count fixed however long a submenu gets.

	`self.menu_first` is the option index in slot 0, and ShowOptionOn needs it
	to know which slot to highlight -- it is the one piece of state the two
	functions share.

	A submenu that fits keeps its old appearance exactly: first is 0, slot n
	shows option n at the y it always had.
*/

/*
	**settext only when the text changes** (BOT-PERF-REVIEW.md M11). ShowOptionOn sets every
	visible row at 20 Hz, about 300 calls a second with the menu open, and each call makes
	the engine search the localized-string configstrings for its text. A row whose text is
	unchanged already shows that string under the same slot, so skipping the call changes
	nothing on screen and takes no new slot. Every settext on a menu row goes through here,
	so the remembered text cannot disagree with the element; a new element has none.
	Called on the hud element.
*/
menu_settext( text, m )
{
    if ( !menu_session_live( m ) || !isdefined( self ) || !isdefined( text ) ) return;
    if ( isdefined( self.bot_menu_text ) && self.bot_menu_text == text ) return;
    self settext( text );
    self.bot_menu_text = text;
}

/*
	A bot count set from the menu, kept to 0..sv_maxclients (BOT-PERF-REVIEW.md H1b).
	Past either end the number means nothing -- there are no negative bots and no more
	slots -- but each new value put two new label strings into the 599-slot localized
	string table, because the increase and decrease rows both show it, and a held
	button could run the table out and drop the map.
*/
menu_clamp_count( n )
{
	max = getdvarint( "sv_maxclients" );

	if ( max > 0 && n > max )
	{
		n = max;
	}

	if ( n < 0 )
	{
		n = 0;
	}

	return n;
}

AddMenu( page, num, text, function, arg1, arg2 )
{
    m = self.bot_menu_build;
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    m.option[ "Name" ][ page ][ num ] = text;
    m.option[ "Function" ][ page ][ num ] = function;
    m.option[ "Arg1" ][ page ][ num ] = arg1;
    m.option[ "Arg2" ][ page ][ num ] = arg2;
}

AddBack( page, back )
{
    m = self.bot_menu_build;
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    m.back[ page ] = back;
}

addOptions()
{
    if ( !menu_session_live( self.bot_menu_build ) ) return;
	// 7 permanent top-level pages (+ conditional Next match = 8 max). Every page fits
	// inside the 14-row window (zero scrolling) and frees 4 archived client HUD slots.

	self menu_page( "man_bots", 0, "Manage bots" );

	self AddMenu( "man_bots", 0, "Kick all bots", ::menu_lobby, "kickall", 0 );

	self menu_choice( "man_bots", 1, "Fill behavior: ", ::menu_lobby, "fillmode", getdvarint( "bots_manage_fill_mode" ),
		menu_pick( getdvarint( "bots_manage_fill_mode" ), 0, "fill total player count", 1, "keep this many bots", 4, "fill and balance human teams" ) );

	self menu_count( "man_bots", 2, "Increase bots to keep in-game: ", ::menu_lobby, "fillup", getdvarint( "bots_manage_fill" ) );
	self menu_count( "man_bots", 3, "Decrease bots to keep in-game: ", ::menu_lobby, "filldown", getdvarint( "bots_manage_fill" ) );

	self menu_toggle( "man_bots", 4, "Auto-kick extra bots: ", "bots_manage_fill_kick", getdvarint( "bots_manage_fill_kick" ), "Kicking bots when bots_fill is exceeded: " );

	self menu_toggle( "man_bots", 5, "Count spectators for fill: ", "bots_manage_fill_spec", getdvarint( "bots_manage_fill_spec" ), "Count players on spectator for bots_fill: " );

	self menu_choice( "man_bots", 6, "Wait for you before start: ", ::menu_lobby, "waithuman", getdvarint( "bots_wait_human_start" ),
		menu_waithuman_word( getdvarint( "bots_wait_human_start" ) ) );

	self menu_choice( "man_bots", 7, "Match start countdown: ", ::menu_lobby, "starttimer", getdvarint( "bots_match_start_time" ),
		menu_starttimer_word( getdvarint( "bots_match_start_time" ) ) );

	_temp = getdvar( "bots_personality_force" );

	if ( maps\mp\bots\_bot_personality::bot_personality_exists( _temp ) )
	{
		_temp = maps\mp\bots\_bot_personality::bot_personality_title( _temp );
	}

	self menu_choice( "man_bots", 8, "Selected personality: ", ::bot_persona, "force", "", _temp );
	self AddMenu( "man_bots", 9, "Add selected personality bot", ::menu_lobby, "add_personality", "" );

	//

	self menu_page( "man_team", 1, "Teams" );

	self menu_choice( "man_team", 0, "Bot team: ", ::menu_lobby, "team", getdvar( "bots_team" ), getdvar( "bots_team" ) );

	self menu_count( "man_team", 1, "Increase bots on axis: ", ::menu_lobby, "teamup", getdvarint( "bots_team_amount" ) );
	self menu_count( "man_team", 2, "Decrease bots on axis: ", ::menu_lobby, "teamdown", getdvarint( "bots_team_amount" ) );

	self menu_toggle( "man_team", 3, "Force bots onto team: ", "bots_team_force", getdvarint( "bots_team_force" ), "Forcing bots to team: " );

	self menu_toggle( "man_team", 4, "Team count mode: ", "bots_team_mode", getdvarint( "bots_team_mode" ), "Only count bots on team: ", "only bots", "everyone" );

	self menu_toggle( "man_team", 5, "Extra bot favors fewer humans: ", "bots_team_human_bias", getdvarint( "bots_team_human_bias" ), "Extra bot prefers the team with fewer humans: " );

	self menu_choice( "man_team", 6, "Bot difficulty: ", ::menu_lobby, "skill", getdvar( "bots_skill" ),
		maps\mp\bots\_bot_difficulty::diff_label( getdvar( "bots_skill" ) ) );

	self menu_choice( "man_team", 7, "Own-Team Level: ", ::menu_lobby, "ownteam", getdvar( "bots_skill_own_team" ),
		maps\mp\bots\_bot_difficulty::diff_own_team_label( getdvar( "bots_skill_own_team" ) ) );

	self menu_choice( "man_team", 8, "Bot Ranks: ", ::menu_lobby, "rankmode", getdvarint( "bots_loadout_rank" ),
		menu_rank_word( getdvarint( "bots_loadout_rank" ) ) );

	_tempSel = maps\mp\bots\_bot_difficulty::diff_menu_sel();
	_tempName = maps\mp\bots\_bot_difficulty::diff_title( _tempSel );

	self menu_choice( "man_team", 9, "Per-team mix tier: ", ::menu_lobby, "mixsel", _tempSel, _tempName );

	_tempDvar = maps\mp\bots\_bot_difficulty::diff_mix_count( "axis", _tempSel );
	self menu_count( "man_team", 10, "Increase " + _tempName + " on axis: ", ::menu_lobby, "axismixup", _tempSel, _tempDvar );
	self menu_count( "man_team", 11, "Decrease " + _tempName + " on axis: ", ::menu_lobby, "axismixdown", _tempSel, _tempDvar );

	_tempDvar = maps\mp\bots\_bot_difficulty::diff_mix_count( "allies", _tempSel );
	self menu_count( "man_team", 12, "Increase " + _tempName + " on allies: ", ::menu_lobby, "alliesmixup", _tempSel, _tempDvar );
	self menu_count( "man_team", 13, "Decrease " + _tempName + " on allies: ", ::menu_lobby, "alliesmixdown", _tempSel, _tempDvar );

	self menu_choice( "man_team", 14, "Bot Prestige: ", ::menu_lobby, "prestigemode", getdvarint( "bots_loadout_prestige" ),
		menu_prestige_word( getdvarint( "bots_loadout_prestige" ) ) );

	self menu_count( "man_team", 15, "Unc cameo in Mixed %: ", ::menu_lobby, "unccameo", getdvarint( "bots_skill_unc_cameo" ) );

	//

	self menu_page( "man_loadout", 2, "Loadouts" );

	self menu_toggle( "man_loadout", 0, "Riot shields: ", "bots_loadout_riot_shields", getdvarint( "bots_loadout_riot_shields" ), "Bots using riot shields: " );

	self menu_toggle( "man_loadout", 1, "Offensive launchers: ", "bots_loadout_offensive_launchers", getdvarint( "bots_loadout_offensive_launchers" ), "Bots using offensive launchers: " );

	self menu_toggle( "man_loadout", 2, "Underbarrel grenade launchers: ", "bots_loadout_weapon_tubes", getdvarint( "bots_loadout_weapon_tubes" ), "Bots using underbarrel grenade launchers: " );

	self menu_choice( "man_loadout", 3, "Rocket & GL usage: ", ::bot_persona, "launchertempo", getdvarint( "bots_launcher_tempo" ),
		menu_pick( getdvarint( "bots_launcher_tempo" ), 0, "off", 1, "low", 2, "normal", 3, "heavy" ) );

	self menu_toggle( "man_loadout", 4, "Stealth perks: ", "bots_loadout_stealth_perks", getdvarint( "bots_loadout_stealth_perks" ), "Bots using stealth perks: " );

	self menu_choice( "man_loadout", 5, "Deathstreaks: ", ::bot_persona, "deathstreaks", getdvarint( "bots_loadout_deathstreaks" ),
		menu_deathstreak_word( getdvarint( "bots_loadout_deathstreaks" ) ) );

	self menu_toggle( "man_loadout", 6, "Support & Specialist packages: ", "bots_loadout_alt_streaks", getdvarint( "bots_loadout_alt_streaks" ), "Bots using Support and Specialist packages: " );

	self menu_flag( "man_loadout", 7, "Bots change class to counter you: ", ::bot_persona, "classchange", getdvarint( "bots_class_change" ) );

	self menu_count( "man_loadout", 8, "Deaths at one range before shift: ", ::bot_persona, "counterdeaths", getdvarint( "bots_social_counter_deaths" ) );

	self menu_toggle( "man_loadout", 9, "Bots throw grenades: ", "bots_play_nade", getdvarint( "bots_play_nade" ), "Bots nade: " );

	self menu_choice( "man_loadout", 10, "Grenade frequency: ", ::bot_persona, "nadetempo", getdvarint( "bots_nade_tempo" ),
		menu_pick( getdvarint( "bots_nade_tempo" ), 0, "off", 1, "moderate", 2, "chaotic" ) );

	self menu_toggle( "man_loadout", 11, "Mines & C4: ", "bots_loadout_mines", getdvarint( "bots_loadout_mines" ), "Bots using mines & C4: " );

	self menu_choice( "man_loadout", 12, "Mines & C4 usage: ", ::bot_persona, "minetempo", getdvarint( "bots_mine_tempo" ),
		menu_pick( getdvarint( "bots_mine_tempo" ), 0, "off", 1, "low", 2, "normal", 3, "heavy" ) );

	self menu_toggle( "man_loadout", 13, "Bots melee / knife: ", "bots_play_knife", getdvarint( "bots_play_knife" ), "Bots melee / knife: " );

	//

	self menu_page( "man_streaks", 3, "Killstreaks" );

	self menu_toggle( "man_streaks", 0, "Bots use killstreaks: ", "bots_play_killstreak", getdvarint( "bots_play_killstreak" ), "Bots use killstreaks: " );

	self menu_toggle( "man_streaks", 1, "Bots take care packages: ", "bots_play_take_carepackages", getdvarint( "bots_play_take_carepackages" ), "Bots take carepackages: " );

	self menu_toggle( "man_streaks", 2, "Bots shoot streaks & equipment: ", "bots_play_target_other", getdvarint( "bots_play_target_other" ), "Bots target other: " );

	self menu_toggle( "man_streaks", 3, "Bots fly Predator, AC-130, Reaper: ", "bots_rides", getdvarint( "bots_rides" ), "Bots fly Predator, AC-130, Reaper: " );

	self menu_toggle( "man_streaks", 4, "Sky shadow cover & AA awareness: ", "bots_sky_shadow", getdvarint( "bots_sky_shadow" ), "Sky shadow cover & AA awareness: " );

	self menu_choice( "man_streaks", 5, "Anti-air response: ", ::custom_systems, "skyguns", getdvarint( "bots_sky_guns" ),
		menu_pick( getdvarint( "bots_sky_guns" ), 0, "off", 1, "LMGs", 2, "sky class" ) );

	self menu_count( "man_streaks", 6, "Permanent anti-air carriers %: ", ::custom_systems, "aashare", maps\mp\bots\_bot_streaks::ks_aa_share() );

	//

	self menu_page( "man_persona", 4, "Personalities" );

	self menu_choice( "man_persona", 0, "Personalities: ", ::bot_persona, "mode", getdvarint( "bots_personality" ),
		menu_pick( getdvarint( "bots_personality" ), 0, "off (stock bots)", 1, "random per bot", 2, "all the same" ) );

	self menu_flag( "man_persona", 1, "Names pick personalities: ", ::bot_persona, "bots_personality_names", getdvarint( "bots_personality_names" ) );

	self menu_choice( "man_persona", 2, "Lobby chemistry: ", ::bot_persona, "chemistry", getdvarint( "bots_brain_chemistry" ),
		menu_chem_word( getdvarint( "bots_brain_chemistry" ) ) );

	self menu_count( "man_persona", 3, "Matches with a Streamer %: ", ::bot_persona, "streamer", getdvarint( "bots_personality_streamer" ) );

	self menu_count( "man_persona", 4, "Matches with a Femboy %: ", ::bot_persona, "femboy", getdvarint( "bots_personality_femboy" ) );

	self menu_count( "man_persona", 5, "Matches with an Actual Bot %: ", ::bot_persona, "actualbot", getdvarint( "bots_personality_actualbot" ) );

	self menu_flag( "man_persona", 6, "Personality trash talk: ", ::bot_persona, "banter", getdvarint( "bots_banter" ) );

	self menu_count( "man_persona", 7, "How much bots talk (x): ", ::bot_persona, "chatamount", getdvarfloat( "bots_main_chat" ) );

	self menu_count( "man_persona", 8, "Quiet time between messages (s): ", ::bot_persona, "cooldown", getdvarint( "bots_banter_global_cooldown" ) );

	self menu_flag( "man_persona", 9, "Bots reply to your chat: ", ::bot_persona, "reply", getdvarint( "bots_banter_reply" ) );

	self menu_count( "man_persona", 10, "Reply chance %: ", ::bot_persona, "replychance", getdvarint( "bots_banter_reply_chance" ) );

	self menu_flag( "man_persona", 11, "Bots answer each other: ", ::bot_persona, "crossfire", getdvarint( "bots_banter_crossfire" ) );

	self menu_count( "man_persona", 12, "Crossfire answer chance %: ", ::bot_persona, "crossfirechance", getdvarint( "bots_banter_crossfire_chance" ) );

	self AddMenu( "man_persona", 13, "Show who is who", ::bot_persona, "roster", "" );

	self AddMenu( "man_persona", 14, "Reroll everyone's personality", ::bot_persona, "reroll", "" );

	//

	self menu_page( "man_living", 5, "Living Bots" );

	self menu_toggle( "man_living", 0, "Living Bots (grudges, moods, banter): ", "bots_living_rework", getdvarint( "bots_living_rework" ), "Living Bots: " );

	self menu_flag( "man_living", 1, "All antics: ", ::bot_persona, "antics", getdvarint( "bots_antics" ) );

	self menu_flag( "man_living", 2, "Teabagging: ", ::bot_persona, "tbag", getdvarint( "bots_antics_tbag" ) );

	self menu_flag( "man_living", 3, "Grudges and nemeses: ", ::bot_persona, "grudge", getdvarint( "bots_antics_grudge" ) );

	self menu_count( "man_living", 4, "Max bots hunting one player: ", ::bot_persona, "grudgemax", getdvarint( "bots_antics_grudge_max" ) );

	self menu_flag( "man_living", 5, "Copycat weapon envy: ", ::bot_persona, "envy", getdvarint( "bots_antics_envy" ) );

	self menu_count( "man_living", 6, "Deaths before copying your gun: ", ::bot_persona, "envydeaths", getdvarint( "bots_antics_envy_deaths" ) );

	self menu_flag( "man_living", 7, "All squad & rival behaviour: ", ::bot_persona, "social", getdvarint( "bots_social" ) );

	self menu_flag( "man_living", 8, "Buddy pairs: ", ::bot_persona, "buddypairs", getdvarint( "bots_buddy_pairs" ) );

	self menu_flag( "man_living", 9, "Bots pair with you (wingman): ", ::bot_persona, "buddyhuman", getdvarint( "bots_buddy_human" ) );

	self menu_flag( "man_living", 10, "Gang up on a killstreak: ", ::bot_persona, "hunt", getdvarint( "bots_social_hunt" ) );

	self menu_count( "man_living", 11, "Killstreak that starts hunt: ", ::bot_persona, "huntstreak", getdvarint( "bots_social_hunt_streak" ) );

	self menu_count( "man_living", 12, "Bots that join the hunt: ", ::bot_persona, "huntbots", getdvarint( "bots_social_hunt_bots" ) );

	self menu_count( "man_living", 13, "Route & flank spread %: ", ::bot_persona, "routespread", getdvarint( "bots_route_spread" ) );

	self menu_choice( "man_living", 14, "Moving Pre-ADS: ", ::bot_persona, "preadsmove", getdvarint( "bots_pre_ads_move" ),
		menu_pick( getdvarint( "bots_pre_ads_move" ), 0, "off", 1, "corners", 2, "normal", 3, "high" ) );

	//

	self menu_page( "man_senses", 6, "Senses & Movement" );

	self menu_flag( "man_senses", 0, "Hearing and suppression: ", ::bot_persona, "bots_senses", getdvarint( "bots_senses" ) );

	self menu_toggle( "man_senses", 1, "Directional 3D hearing: ", "bots_hearing_v2", getdvarint( "bots_hearing_v2" ), "Directional 3D hearing: " );

	self menu_toggle( "man_senses", 2, "Quiet corner approaches: ", "bots_quiet_approach", getdvarint( "bots_quiet_approach" ), "Quiet corner approaches: " );

	self menu_count( "man_senses", 3, "Footstep hearing threshold: ", ::bot_persona, "stepslevel", getdvarint( "bots_senses_steps_level" ) );

	self menu_count( "man_senses", 4, "Dead Silence footstep volume %: ", ::bot_persona, "stepsquiet", getdvarint( "bots_senses_steps_quiet" ) );

	self menu_count( "man_senses", 5, "Nearby gunfire masking %: ", ::bot_persona, "stepsmask", getdvarint( "bots_senses_steps_mask" ) );

	self menu_count( "man_senses", 6, "Gunfire masks footsteps (ms): ", ::bot_persona, "stepsmaskms", getdvarint( "bots_senses_steps_mask_ms" ) );

	self menu_count( "man_senses", 7, "Gunshot hearing radius: ", ::bot_persona, "sensegun", getdvarint( "bots_senses_gunfire" ) );

	self menu_count( "man_senses", 8, "Silenced gunshot radius: ", ::bot_persona, "sensesil", getdvarint( "bots_senses_silenced" ) );

	self menu_count( "man_senses", 9, "Near-miss snap radius: ", ::bot_persona, "sensemiss", getdvarint( "bots_senses_nearmiss" ) );

	self menu_count( "man_senses", 10, "Smoke point-blank sight: ", ::bot_persona, "smokepb", getdvarint( "bots_smoke_pb_dist" ) );

	self menu_choice( "man_senses", 11, "Bot prone use: ", ::bot_persona, "proneuse", getdvarint( "bots_prone_use" ),
		menu_pick( getdvarint( "bots_prone_use" ), 0, "off", 1, "low", 2, "normal", 3, "high" ) );

	self menu_choice( "man_senses", 12, "Jump-shots & jump-clearing: ", ::bot_persona, "jumpshotuse", getdvarint( "bots_jumpshot_use" ),
		menu_pick( getdvarint( "bots_jumpshot_use" ), 0, "off", 1, "low", 2, "normal", 3, "high" ) );

	self menu_choice( "man_senses", 13, "Combat duck & weave: ", ::bot_persona, "crouchweave", getdvarint( "bots_crouch_weave" ),
		menu_pick( getdvarint( "bots_crouch_weave" ), 0, "off", 1, "low", 2, "normal", 3, "high" ) );

	self menu_choice( "man_senses", 14, "Angle holding & patience: ", ::bot_persona, "holdpatience", getdvarint( "bots_hold_patience" ),
		menu_pick( getdvarint( "bots_hold_patience" ), 0, "off", 1, "short", 2, "normal", 3, "patient" ) );

	// The "Next match" page. Its rows and all it does live in _bot_nextmatch.gsc. It is here
	// only where Weapon Lab's launcher listed its maps for a server on this PC: on any other
	// server the top row is the seven entries above and nothing of that file runs.
	if ( maps\mp\bots\_bot_nextmatch::nm_shown() )
	{
		self menu_page( "nextmatch", 7, "Next match" );
		self maps\mp\bots\_bot_nextmatch::nm_rows();
	}
}

/*
	Handler for both new pages.  Toggles follow the house pattern -- the current
	value arrives as b and the option writes !b -- and the numeric options wrap
	round rather than clamping, because the menu has no left/right on a row.
*/
bot_persona( a, b )
{
    if ( !self menu_callback_live() ) return;
	switch ( a )
	{
		case "mode":
			setdvar( "bots_personality", ( b + 1 ) % 3 );
			self iprintln( "Personalities changed. It applies to bots added from now on." );
			break;

		case "force":
			self cycle_forced_personality();
			break;

		case "banter":
			setdvar( "bots_banter", !b );
			self iprintln( "Personality trash talk: " + !b );
			break;

		case "reply":
			setdvar( "bots_banter_reply", !b );
			self iprintln( "Bots reply to your chat: " + !b );
			break;

		case "replychance":
			b += 20;

			if ( b > 100 )
			{
				b = 0;
			}

			setdvar( "bots_banter_reply_chance", b );
			self iprintln( "Reply chance: " + b + "%" );
			break;

		case "chatamount":
			if ( b <= 0.0 )
			{
				b = 0.5;
			}
			else if ( b >= 4.0 )
			{
				b = 0.0;
			}
			else
			{
				b *= 2;
			}

			setdvar( "bots_main_chat", b );
			self iprintln( "Bots talk: x" + b );
			break;

		case "cooldown":
			b++;

			if ( b > 10 )
			{
				b = 0;
			}

			setdvar( "bots_banter_global_cooldown", b );
			self iprintln( "Quiet time between bot messages: " + b + "s" );
			break;

		case "roster":
			self print_bot_roster();
			break;

		case "reroll":
			self reroll_personalities();
			break;

		case "antics":
			setdvar( "bots_antics", !b );
			self iprintln( "All antics: " + !b );
			break;

		case "tbag":
			setdvar( "bots_antics_tbag", !b );
			self iprintln( "Teabagging: " + !b );
			break;

		case "grudge":
			setdvar( "bots_antics_grudge", !b );
			self iprintln( "Grudges: " + !b );
			break;

		case "grudgemax":
			b++;

			if ( b > 3 )
			{
				b = 1;
			}

			setdvar( "bots_antics_grudge_max", b );
			self iprintln( "Bots that can hunt one player: " + b );
			break;

		case "envy":
			setdvar( "bots_antics_envy", !b );
			self iprintln( "Copycat weapon envy: " + !b );
			break;

		case "envydeaths":
			b++;

			if ( b > 6 )
			{
				b = 1;
			}

			setdvar( "bots_antics_envy_deaths", b );
			self iprintln( "Deaths before copying your gun: " + b );
			break;

		case "nadetempo":
			setdvar( "bots_nade_tempo", ( b + 1 ) % 3 );
			self iprintln( "Grenade frequency: " + menu_pick( ( b + 1 ) % 3, 0, "off", 1, "moderate", 2, "chaotic" ) );
			break;

		case "launchertempo":
			setdvar( "bots_launcher_tempo", ( b + 1 ) % 4 );
			self iprintln( "Rocket & GL usage: " + menu_pick( ( b + 1 ) % 4, 0, "off", 1, "low", 2, "normal", 3, "heavy" ) );
			break;

		case "minetempo":
			setdvar( "bots_mine_tempo", ( b + 1 ) % 4 );
			self iprintln( "Mines & C4 usage: " + menu_pick( ( b + 1 ) % 4, 0, "off", 1, "low", 2, "normal", 3, "heavy" ) );
			break;

		case "bots_senses":
			setdvar( "bots_senses", !b );
			self iprintln( "Hearing and suppression: " + !b );
			break;

        case "stepslevel":
            b += 25;
            if ( b > 200 )
            {
                b = 25;
            }
            setdvar( "bots_senses_steps_level", b );
            self iprintln( "Footstep hearing threshold (lower hears more): " + b );
            break;

        case "stepsquiet":
            b += 25;
            if ( b > 100 )
            {
                b = 0;
            }
            setdvar( "bots_senses_steps_quiet", b );
            self iprintln( "Dead Silence footstep volume %: " + b );
            break;

        case "stepsmask":
            b += 50;
            if ( b > 400 )
            {
                b = 100;
            }
            setdvar( "bots_senses_steps_mask", b );
            self iprintln( "Nearby gunfire hearing threshold %: " + b );
            break;

        case "stepsmaskms":
            b += 100;
            if ( b > 1000 )
            {
                b = 0;
            }
            setdvar( "bots_senses_steps_mask_ms", b );
            self iprintln( "Gunfire masks footsteps for ms: " + b );
            break;

		case "sensegun":
			b += 400;

			if ( b > 4000 )
			{
				b = 400;
			}

			setdvar( "bots_senses_gunfire", b );
			self iprintln( "Gunshot radius: " + b );
			break;

		case "sensesil":
			b += 200;

			if ( b > 1800 )
			{
				b = 0;
			}

			setdvar( "bots_senses_silenced", b );
			self iprintln( "Silenced gunshot radius: " + b );
			break;

		case "sensemiss":
			b += 50;

			if ( b > 350 )
			{
				b = 0;
			}

			setdvar( "bots_senses_nearmiss", b );
			self iprintln( "Counts as a near miss within: " + b );
			break;

		case "smokepb":
			if ( b >= 120 )
			{
				setdvar( "bots_smoke_pb_dist", 0 );
				self iprintln( "Smoke point-blank sight: OFF (0 u)" );
			}
			else if ( b < 60 )
			{
				setdvar( "bots_smoke_pb_dist", 60 );
				self iprintln( "Smoke point-blank sight: 60 u" );
			}
			else if ( b < 80 )
			{
				setdvar( "bots_smoke_pb_dist", 80 );
				self iprintln( "Smoke point-blank sight: 80 u" );
			}
			else if ( b < 100 )
			{
				setdvar( "bots_smoke_pb_dist", 100 );
				self iprintln( "Smoke point-blank sight: 100 u" );
			}
			else
			{
				setdvar( "bots_smoke_pb_dist", 120 );
				self iprintln( "Smoke point-blank sight: 120 u" );
			}
			break;

		case "proneuse":
			setdvar( "bots_prone_use", ( b + 1 ) % 4 );
			self iprintln( "Bot prone use: " + menu_pick( ( b + 1 ) % 4, 0, "off", 1, "low", 2, "normal", 3, "high" ) );
			break;

		case "jumpshotuse":
			setdvar( "bots_jumpshot_use", ( b + 1 ) % 4 );
			self iprintln( "Jump-shots & jump-clearing: " + menu_pick( ( b + 1 ) % 4, 0, "off", 1, "low", 2, "normal", 3, "high" ) );
			break;

		case "crouchweave":
			setdvar( "bots_crouch_weave", ( b + 1 ) % 4 );
			self iprintln( "Combat duck & weave: " + menu_pick( ( b + 1 ) % 4, 0, "off", 1, "low", 2, "normal", 3, "high" ) );
			break;

		case "holdpatience":
			setdvar( "bots_hold_patience", ( b + 1 ) % 4 );
			self iprintln( "Angle holding & patience: " + menu_pick( ( b + 1 ) % 4, 0, "off", 1, "short", 2, "normal", 3, "patient" ) );
			break;

		case "preadsmove":
			setdvar( "bots_pre_ads_move", ( b + 1 ) % 4 );
			self iprintln( "Moving Pre-ADS: " + menu_pick( ( b + 1 ) % 4, 0, "off", 1, "corners", 2, "normal", 3, "high" ) );
			break;

		case "bots_personality_names":
			setdvar( "bots_personality_names", !b );
			self iprintln( "Names pick personalities: " + !b );
			break;

		case "crossfire":
			setdvar( "bots_banter_crossfire", !b );
			self iprintln( "Bots answer each other: " + !b );
			break;

		case "crossfirechance":
			b += 10;

			if ( b > 60 )
			{
				b = 0;
			}

			setdvar( "bots_banter_crossfire_chance", b );
			self iprintln( "Chance they answer each other: " + b + "%" );
			break;

		case "chemistry":
			b++;

			if ( b > 4 )
			{
				b = -1;
			}

			setdvar( "bots_brain_chemistry", b );
			self iprintln( "Lobby chemistry: " + menu_chem_word( b ) );
			break;

		case "streamer":
			b += 25;

			if ( b > 100 )
			{
				b = 0;
			}

			setdvar( "bots_personality_streamer", b );
			self iprintln( "Matches with a Streamer: " + b + "% (applies next map)" );
			break;

		case "actualbot":
			b += 25;

			if ( b > 100 )
			{
				b = 0;
			}

			setdvar( "bots_personality_actualbot", b );
			self iprintln( "Matches with an Actual Bot: " + b + "% (applies next map)" );
			break;

		case "deathstreaks":
			if ( b >= 2 )
			{
				setdvar( "bots_loadout_deathstreaks", 0 );
				self iprintln( "Bots deathstreaks: Off" );
			}
			else if ( b <= 0 )
			{
				setdvar( "bots_loadout_deathstreaks", 1 );
				self iprintln( "Bots deathstreaks: All" );
			}
			else
			{
				setdvar( "bots_loadout_deathstreaks", 2 );
				self iprintln( "Bots deathstreaks: No Cheese (no Final Stand / Martyrdom / Dead Man's Hand)" );
			}
			break;

		case "femboy":
			if ( b >= 100 )
			{
				setdvar( "bots_personality_femboy", 0 );
				self iprintln( "Matches with a Femboy: 0% (applies next map)" );
			}
			else if ( b < 10 )
			{
				setdvar( "bots_personality_femboy", 10 );
				self iprintln( "Matches with a Femboy: 10% (applies next map)" );
			}
			else if ( b < 25 )
			{
				setdvar( "bots_personality_femboy", 25 );
				self iprintln( "Matches with a Femboy: 25% (applies next map)" );
			}
			else if ( b < 50 )
			{
				setdvar( "bots_personality_femboy", 50 );
				self iprintln( "Matches with a Femboy: 50% (applies next map)" );
			}
			else
			{
				setdvar( "bots_personality_femboy", 100 );
				self iprintln( "Matches with a Femboy: 100% (applies next map)" );
			}
			break;

		case "social":
			setdvar( "bots_social", !b );
			self iprintln( "Squad and rival behaviour: " + !b );
			break;

		case "buddypairs":
			setdvar( "bots_buddy_pairs", !b );
			self iprintln( "Buddy pairs: " + !b );
			break;

		case "buddyhuman":
			setdvar( "bots_buddy_human", !b );
			self iprintln( "Bots pair with you: " + !b );
			break;

		case "hunt":
			setdvar( "bots_social_hunt", !b );
			self iprintln( "Gang up on a killstreak: " + !b );
			break;

		case "huntstreak":
			b++;

			if ( b > 10 )
			{
				b = 3;
			}

			setdvar( "bots_social_hunt_streak", b );
			self iprintln( "Killstreak that sets it off: " + b );
			break;

		case "huntbots":
			b++;

			if ( b > 3 )
			{
				b = 1;
			}

			setdvar( "bots_social_hunt_bots", b );
			self iprintln( "Bots that join the hunt: " + b );
			break;

		case "routespread":
			b += 10;

			if ( b > 100 )
			{
				b = 0;
			}

			setdvar( "bots_route_spread", b );
			self iprintln( "Route & flank spread %: " + b );
			break;

		case "classchange":
			setdvar( "bots_class_change", !b );
			self iprintln( "Bots change class for a reason: " + !b );
			break;

		case "counterdeaths":
			b++;

			if ( b > 10 )
			{
				b = 2;
			}

			setdvar( "bots_social_counter_deaths", b );
			self iprintln( "Deaths at one range before they shift: " + b );
			break;
	}
}

/*
	Steps bots_personality_force to the next archetype in the roster.
*/
cycle_forced_personality()
{
	self cycle_forced_personality_dir( 1 );
}

cycle_forced_personality_dir( step )
{
    if ( !self menu_callback_live() ) return;
	if ( !isdefined( level.bot_personality_ids ) || !level.bot_personality_ids.size )
	{
		return;
	}
	
	cur = getdvar( "bots_personality_force" );
	n = level.bot_personality_ids.size;
	next = 0;
	
	for ( i = 0; i < n; i++ )
	{
		if ( level.bot_personality_ids[ i ] == cur )
		{
			next = ( i + step + n ) % n;
			break;
		}
	}
	
	id = level.bot_personality_ids[ next ];
	setdvar( "bots_personality_force", id );
	self iprintln( "Selected personality: " + maps\mp\bots\_bot_personality::bot_personality_title( id ) );
}

/*
	Prints who is playing as what.  Without this the personalities are only
	visible by watching, which is fun but makes them impossible to tune.
*/
print_bot_roster()
{
    if ( !self menu_callback_live() ) return;
    lines = [];
	bots = getBotArray();
	
	if ( !bots.size )
	{
		self iprintln( "No bots in the game." );
		return;
	}
	
	if ( !getdvarint( "bots_personality" ) )
	{
		self iprintln( "Personalities are off." );
		return;
	}

	raw_chem_str = getdvar( "bots_brain_chemistry" );
	raw_chem = getdvarint( "bots_brain_chemistry" );
	if ( raw_chem_str != "" && raw_chem >= 0 && raw_chem <= 4 )
	{
		lines[ lines.size ] = "Lobby chemistry: " + menu_chem_word( raw_chem );
	}
	
	for ( i = 0; i < bots.size; i++ )
	{
		bot = bots[ i ];
		p = bot maps\mp\bots\_bot_personality::BotPersonality();
	
		if ( !isdefined( p ) )
		{
			continue;
		}
	
		mood = "";
	
		if ( isdefined( bot.bot_mood ) && bot.bot_mood != "calm" )
		{
			mood = " (" + bot.bot_mood;

			if ( isdefined( bot.bot_mood_target ) && isdefined( bot.bot_mood_target.name ) )
			{
				mood += " at " + bot.bot_mood_target.name;
			}

			mood += ")";
		}
	
		lines[ lines.size ] = bot.name + ": " + maps\mp\bots\_bot_personality::bot_personality_title( p ) + mood;
	}
    self.bot_menu_binding.output = lines;
    self.bot_menu_binding.output_read = 0;
}

/*
	Deals everyone a new archetype without having to kick and re-add them.
*/
reroll_personalities()
{
    if ( !self menu_callback_live() ) return;
	bots = getBotArray();

	for ( i = 0; i < bots.size; i++ )
	{
		// Shift the name hash before reassigning.  With
		// bots_personality_names_stable at 1 the archetype is a
		// pure function of the name, so without this the reroll recomputed the
		// same hash, chose the same archetype for every bot, and reported
		// success having changed nothing at all.  See bot_name_hash().
		bots[ i ].bot_hash_offset = randomintrange( 1, 100000 );
		bots[ i ].bot_gremlin_life = undefined;

		bots[ i ] maps\mp\bots\_bot_personality::bot_assign_personality();
		bots[ i ] maps\mp\bots\_bot_episode::body_push_profile();
	}

	self iprintln( "Rerolled " + bots.size + " bot personalities." );
}

/*
	The Custom Systems page carries only owner-level feature choices.  Every
	case stays a finite, explicit cycle so tools/botmenu.py can prove the Lua
	page's values from this handler instead of duplicating a guessed range.
*/
custom_systems( a, b )
{
    if ( !self menu_callback_live() ) return;
	switch ( a )
	{
		case "aashare":
			switch ( b )
			{
				case 0:
					setdvar( "bots_ks_aa_share", 25 );
					break;

				case 25:
					setdvar( "bots_ks_aa_share", 50 );
					break;

				case 50:
					setdvar( "bots_ks_aa_share", 75 );
					break;

				case 75:
					setdvar( "bots_ks_aa_share", 100 );
					break;

				default:
					setdvar( "bots_ks_aa_share", 0 );
					break;
			}
			break;

		case "skyguns":
			switch ( b )
			{
				case 0:
					setdvar( "bots_sky_guns", 1 );
					break;

				case 1:
					setdvar( "bots_sky_guns", 2 );
					break;

				default:
					setdvar( "bots_sky_guns", 0 );
					break;
			}
			break;
	}
}

/*
	The lobby's own settings, behind the Manage bots and Manage teams pages: how bots are kept,
	which team they join, how hard they are. Each case writes the dvar the lobby manager reads.
	A two-way switch on these pages is a menu_toggle row and never comes here, and the add and
	kick rows call menu_request_roster themselves.

	The two cycles are chains of literal writes so tools/botmenu.py can prove the lobby screen's
	values from them: fill mode 0 -> 1 -> 4 -> 0, team autoassign -> allies -> axis -> custom ->
	autoassign, and a value off the cycle starts it again.
*/
menu_lobby( a, b )
{
    if ( !self menu_callback_live() ) return;
	switch ( a )
	{
		case "add_personality":
			if ( isdefined( level.bots_nm_hold ) || ( isdefined( level.gameended ) && level.gameended ) )
			{
				self iprintln( "Available in-match." );
				break;
			}
			id = getdvar( "bots_personality_force" );
			if ( !maps\mp\bots\_bot_personality::bot_personality_exists( id ) )
				self iprintln( "The selected personality is unavailable." );
			else self menu_request_roster( "add", 1, id );
			break;

		case "kickall":
			setdvar( "bots_manage_fill", 0 );
			maps\mp\bots\_bot_nextmatch::nm_set( "trim", "1" );
			if ( isdefined( level.bots_nm_hold ) || ( isdefined( level.gameended ) && level.gameended ) )
			{
				self iprintln( "Bot target set to 0 for next match." );
			}
			else
			{
				self menu_request_roster( "kick", getBotArray().size );
			}
			break;

		case "fillmode":
			if ( b == 0 )
			{
				setdvar( "bots_manage_fill_mode", 1 );
				self iprintln( "Bot fill will keep this many bots." );
			}
			else if ( b == 1 )
			{
				setdvar( "bots_manage_fill_mode", 4 );
				self iprintln( "Bot fill will fill and balance human teams." );
			}
			else
			{
				setdvar( "bots_manage_fill_mode", 0 );
				self iprintln( "Bot fill will maintain the total player count." );
			}
			break;

		case "fillup":
			_n = menu_clamp_count( b + 1 );
			setdvar( "bots_manage_fill", _n );
			self iprintln( "Increased to maintain " + _n + " bot(s)." );
			break;

		case "filldown":
			_n = menu_clamp_count( b - 1 );
			setdvar( "bots_manage_fill", _n );
			maps\mp\bots\_bot_nextmatch::nm_set( "trim", "1" );
			self iprintln( "Decreased to maintain " + _n + " bot(s)." );
			break;

		case "waithuman":
			if ( b == 0 )
			{
				setdvar( "bots_wait_human_start", -1 );
				self iprintln( "Wait for you before start: Auto (LAN) (applies next map)" );
			}
			else if ( b == -1 )
			{
				setdvar( "bots_wait_human_start", 1 );
				self iprintln( "Wait for you before start: Always (applies next map)" );
			}
			else
			{
				setdvar( "bots_wait_human_start", 0 );
				self iprintln( "Wait for you before start: Off (applies next map)" );
			}
			break;

		case "starttimer":
			if ( b >= 15 )
			{
				setdvar( "bots_match_start_time", -1 );
				self iprintln( "Match start countdown: Game Default (applies next map)" );
			}
			else if ( b < 0 )
			{
				setdvar( "bots_match_start_time", 0 );
				self iprintln( "Match start countdown: Skip (0s) (applies next map)" );
			}
			else if ( b < 3 )
			{
				setdvar( "bots_match_start_time", 3 );
				self iprintln( "Match start countdown: 3s (applies next map)" );
			}
			else if ( b < 5 )
			{
				setdvar( "bots_match_start_time", 5 );
				self iprintln( "Match start countdown: 5s (applies next map)" );
			}
			else if ( b < 10 )
			{
				setdvar( "bots_match_start_time", 10 );
				self iprintln( "Match start countdown: 10s (applies next map)" );
			}
			else
			{
				setdvar( "bots_match_start_time", 15 );
				self iprintln( "Match start countdown: 15s (applies next map)" );
			}
			break;

		case "prestigemode":
			if ( b >= 20 )
			{
				setdvar( "bots_loadout_prestige", -2 );
				self iprintln( "Bot prestige: Match Rank / Auto (applies to new bots / next match)" );
			}
			else if ( b < -1 )
			{
				setdvar( "bots_loadout_prestige", -1 );
				self iprintln( "Bot prestige: Match You (applies to new bots / next match)" );
			}
			else if ( b < 0 )
			{
				setdvar( "bots_loadout_prestige", 0 );
				self iprintln( "Bot prestige: None (0) (applies to new bots / next match)" );
			}
			else if ( b < 5 )
			{
				setdvar( "bots_loadout_prestige", 5 );
				self iprintln( "Bot prestige: P5 (applies to new bots / next match)" );
			}
			else if ( b < 10 )
			{
				setdvar( "bots_loadout_prestige", 10 );
				self iprintln( "Bot prestige: P10 (applies to new bots / next match)" );
			}
			else if ( b < 15 )
			{
				setdvar( "bots_loadout_prestige", 15 );
				self iprintln( "Bot prestige: P15 (applies to new bots / next match)" );
			}
			else
			{
				setdvar( "bots_loadout_prestige", 20 );
				self iprintln( "Bot prestige: Max (20) (applies to new bots / next match)" );
			}
			break;

		case "unccameo":
			b += 25;

			if ( b > 100 )
			{
				b = 0;
			}

			setdvar( "bots_skill_unc_cameo", b );
			maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();
			self iprintln( "Unc cameo in Mixed: " + b + "% (applies next map)" );
			break;

		case "team":
			if ( b == "autoassign" ) setdvar( "bots_team", "allies" );
			else if ( b == "allies" ) setdvar( "bots_team", "axis" );
			else if ( b == "axis" ) setdvar( "bots_team", "custom" );
			else setdvar( "bots_team", "autoassign" );
			self iprintlnbold( "Changed bot team to " + getdvar( "bots_team" ) + "." );
			break;

		case "teamup":
			_n = menu_clamp_count( b + 1 );
			setdvar( "bots_team_amount", _n );
			self iprintln( _n + " bot(s) will try to be on axis team." );
			break;

		case "teamdown":
			_n = menu_clamp_count( b - 1 );
			setdvar( "bots_team_amount", _n );
			self iprintln( _n + " bot(s) will try to be on axis team." );
			break;

		case "skill":
			_next = maps\mp\bots\_bot_difficulty::diff_menu_step( b, 1 );
			setdvar( "bots_skill", _next );
			maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();

			self iprintlnbold( "Changed bot difficulty to " +
				maps\mp\bots\_bot_difficulty::diff_label( _next ) + "." );
			break;

		case "ownteam":
			_next = maps\mp\bots\_bot_difficulty::diff_own_team_step( b, 1 );
			setdvar( "bots_skill_own_team", _next );

			self iprintlnbold( "Changed own-team bot level to " +
				maps\mp\bots\_bot_difficulty::diff_own_team_label( _next ) + "." );
			break;

		case "rankmode":
			if ( b == 0 )
			{
				setdvar( "bots_loadout_rank", -3 );
				self iprintln( "Bot ranks: Match Difficulty." );
			}
			else if ( b == -3 )
			{
				setdvar( "bots_loadout_rank", -2 );
				self iprintln( "Bot ranks: Random High (applies to new bots / next match)." );
			}
			else if ( b == -2 )
			{
				setdvar( "bots_loadout_rank", -1 );
				self iprintln( "Bot ranks: Match Player (applies to new bots / next match)." );
			}
			else
			{
				setdvar( "bots_loadout_rank", 0 );
				self iprintln( "Bot ranks: Random Wide (applies to new bots / next match)." );
			}
			break;

		case "mixsel":
			setdvar( "bots_skill_mix_sel",
				( b % maps\mp\bots\_bot_difficulty::diff_count() ) + 1 );
			break;

		case "axismixup":
			self diff_menu_bump( "axis", b, 1 );
			break;

		case "axismixdown":
			self diff_menu_bump( "axis", b, -1 );
			break;

		case "alliesmixup":
			self diff_menu_bump( "allies", b, 1 );
			break;

		case "alliesmixdown":
			self diff_menu_bump( "allies", b, -1 );
			break;
	}
}

/*
	Moves one level's count in one team's mix spec, and says what it did.
	bots_skill 0 is set alongside it because a per-team mix that nothing reads
	is the single most confusing thing this menu could do.
*/
diff_menu_bump( team, band, by )
{
    if ( !self menu_callback_live() ) return;
	n = menu_clamp_count( maps\mp\bots\_bot_difficulty::diff_mix_count( team, band ) + by );

	maps\mp\bots\_bot_difficulty::diff_mix_set( team, band, n );

	if ( !maps\mp\bots\_bot_difficulty::diff_is_mixed( getdvar( "bots_skill" ) ) )
	{
		setdvar( "bots_skill", "mixed" );
		maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();
		self iprintln( "Bot difficulty set to mixed, so the per-team mix applies." );
	}

	self iprintln( n + " " + maps\mp\bots\_bot_difficulty::diff_title( band ) +
		" bot(s) will be on the " + team + " team." );
}

/*
	Drops a page's rows from row n on.  For a page that has a row more or less
	from one build to the next: every other page writes the same rows at every
	build, and a shorter build would keep the longer one's last rows.

	All four tables, not the names alone: every bound in this file reads the
	names' size, so a row cleared there is neither drawn nor walked onto, but a
	select calls the function under the cursor unasked.  And the cursor is put
	back inside, because nothing else corrects it until it is moved.

	It belongs beside AddMenu and stands at the file's end: the settings
	screen's two generated files carry the line number of every row of
	addOptions, and a function put in above them would move all of them.
*/
TrimMenu( page, n )
{
    m = self.bot_menu_build;
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    for ( i = n; isdefined( m.option[ "Name" ][ page ][ i ] ); i++ )
    {
        m.option[ "Name" ][ page ][ i ] = undefined;
        m.option[ "Function" ][ page ][ i ] = undefined;
        m.option[ "Arg1" ][ page ][ i ] = undefined;
        m.option[ "Arg2" ][ page ][ i ] = undefined;
    }
    if ( n > 0 && isdefined( m.cursor[ page ] ) && m.cursor[ page ] >= n ) m.cursor[ page ] = n - 1;
}

/*
	THE ROW FORMS. addOptions builds every page from these and from AddMenu, one row a line.
	tools/botmenu.py reads the same lines to build the lobby's settings screen, so a new form
	here is a new pattern there (menu_rows), proved on its selftest's fixture.

	menu_page   a page's entry on the top row and its way back to it
	menu_count  a setting shown as a number: the label, and the value beside it by setvalue
	menu_choice a setting shown as a word: the label, and one word of a fixed few beside it
	menu_flag   a two-way menu_choice whose handler is a case of its own: the word for the value
	            now, "true" or "false" unless the row names its two
	menu_toggle a two-way setting with no handler of its own: menu_flip writes the dvar the
	            row names, and prints the line the row gave for it
	AddMenu     a row that is its text alone: an action, or a row another file builds

	THE LABEL NEVER CARRIES THE VALUE. Every distinct string a hud element is given by settext
	takes one of the level's localized-string configstrings, and nothing frees one until the
	level ends: when the table is full the engine stops the level (Com_ERROR "G_FindConfigstringIndex:
	overflow (469)"). A label built as "Seconds before the rest join in: " + value made a new
	string at every press, and job 20261029-menustage filled the table in 365 presses, four times
	over. So the label is fixed text, a number goes through setvalue (no configstring), a word is
	one of the row's own few, and the line a press prints goes through iprintln, a server command
	(no configstring either: in iw5mp.exe neither print builtin, nor setvalue, ever reaches the
	function settext calls, 0x52D900). However many presses, the strings the menu
	uses are its labels plus that vocabulary.
*/
menu_page( page, num, title )
{
    self AddMenu( "Main", num, title, ::OpenSub, page, "" );
    self AddBack( page, "Main" );
}

menu_count( page, num, label, func, action, arg, value )
{
    m = self.bot_menu_build;
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    if ( !isdefined( value ) ) value = arg;
    self AddMenu( page, num, label, func, action, arg );
    m.option[ "Kind" ][ page ][ num ] = "n";
    m.option[ "Value" ][ page ][ num ] = value;
}

menu_choice( page, num, label, func, action, arg, word )
{
    m = self.bot_menu_build;
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    self AddMenu( page, num, label, func, action, arg );
    m.option[ "Kind" ][ page ][ num ] = "w";
    m.option[ "Value" ][ page ][ num ] = word;
}

menu_flag( page, num, label, func, action, now, on, off )
{
    self menu_choice( page, num, label, func, action, now, menu_word( now, on, off ) );
}

/*
	The line printed after the flip is decided as the row is built, because the row already
	holds everything it says: the row's own feedback words and the value it will write, or,
	where a row gives none, its label with the word for the new value. A press always meets
	the line of the build it was made on: a press marks the table dirty and the next frame
	rebuilds it, as it rebuilds the label.
*/
menu_toggle( page, num, label, dvar, now, say, on, off )
{
    m = self.bot_menu_build;
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    self menu_flag( page, num, label, ::menu_flip, dvar, now, on, off );
    if ( isdefined( say ) ) say += !now;
    else say = label + menu_word( !now, on, off );
    m.option[ "Say" ][ page ][ num ] = say;
}

menu_word( now, on, off )
{
    if ( now )
    {
        if ( isdefined( on ) ) return on;
        return "true";
    }
    if ( isdefined( off ) ) return off;
    return "false";
}

/* A label word for a setting with three or four named values; any other value reads "out of range". */
menu_pick( now, a, aw, b, bw, c, cw, d, dw )
{
    if ( now == a ) return aw;
    if ( now == b ) return bw;
    if ( now == c ) return cw;
    if ( isdefined( d ) && now == d ) return dw;
    return "out of range";
}

/* Display word for bots_brain_chemistry (-1 auto, 0..4 matching botnav_brain.hpp LobbyChemistry). */
menu_chem_word( v )
{
    if ( v == -1 ) return "auto";
    if ( v == 0 ) return "balanced";
    if ( v == 1 ) return "blitz";
    if ( v == 2 ) return "tactical";
    if ( v == 3 ) return "powder-keg";
    if ( v == 4 ) return "siege clash";
    return "auto";
}

/* Display word for bots_loadout_rank (-3 Match Difficulty, -2 Random High, -1 Match Player, 0 Random Wide). */
menu_rank_word( v )
{
    if ( v == -3 ) return "match difficulty";
    if ( v == -2 ) return "random high";
    if ( v == -1 ) return "match player";
    if ( v == 0 ) return "random wide";
    if ( v > 0 ) return "custom (" + v + ")";
    return "match difficulty";
}

menu_prestige_word( v )
{
    if ( v == -2 ) return "match rank / auto";
    if ( v == -1 ) return "match you";
    if ( v == 0 ) return "none (0)";
    if ( v == 20 ) return "max (20)";
    if ( v > 0 ) return "P" + v;
    return "match rank / auto";
}

menu_waithuman_word( v )
{
    if ( v == 1 ) return "always";
    if ( v == 0 ) return "off";
    return "auto (LAN)";
}

menu_starttimer_word( v )
{
    if ( v < 0 ) return "game default";
    if ( v == 0 ) return "skip (0s)";
    return v + "s";
}

menu_deathstreak_word( v )
{
    if ( v == 0 ) return "off";
    if ( v == 2 ) return "no cheese";
    return "all";
}

/*
	The one handler of every menu_toggle row: arg1 is the dvar, arg2 the value the row was
	built with, and the setting becomes its opposite. The row's printed line is read from the
	table the press was dispatched from.
*/
menu_flip( dvar, now )
{
    if ( !self menu_callback_live() ) return;
    d = self.bot_menu_dispatch;
    setdvar( dvar, !now );
    say = d.session.option[ "Say" ];
    if ( isdefined( say ) && isdefined( say[ d.page ] ) && isdefined( say[ d.page ][ d.row ] ) )
        self iprintln( say[ d.page ][ d.row ] );
}

/*
	Shows row i's value in this value element: a number by setvalue, a word by settext (one of
	the row's few, so a slot it already has), nothing for a row that is its text alone. Called on
	the element. A number is remembered in the same field as a text, under "#", so a change from
	one to the other is always drawn and an unchanged one never is.
*/
menu_show_value( m, page, i )
{
    kind = undefined;
    if ( isdefined( m.option[ "Kind" ] ) && isdefined( m.option[ "Kind" ][ page ] ) ) kind = m.option[ "Kind" ][ page ][ i ];
    if ( !isdefined( kind ) )
    {
        self.alpha = 0;
        return;
    }
    self.alpha = 1;
    if ( kind == "n" ) self menu_setvalue( m.option[ "Value" ][ page ][ i ], m );
    else self menu_settext( m.option[ "Value" ][ page ][ i ], m );
}

menu_setvalue( value, m )
{
    if ( !menu_session_live( m ) || !isdefined( self ) || !isdefined( value ) ) return;
    if ( isdefined( self.bot_menu_text ) && self.bot_menu_text == "#" + value ) return;
    self setvalue( value );
    self.bot_menu_text = "#" + value;
}

/* One of the menu's two bands, the black strip behind the top row and the red cursor on it:
   a stock icon of the white shader, tinted, centred at the top row's height. */
menu_band( width, height, color, sort )
{
    band = self createicon( "white", width, height );
    band.color = color;
    band.sort = sort;
    band.alpha = 1;
    band.foreground = true;
    band.hidewheninmenu = false;
    band setpoint( "CENTER", "CENTER", 0, -225 );
    return band;
}

/* The world behind the open menu is blurred, and given back when it closes. */
menu_blur( r, sc )
{
    self setclientdvar( "r_blur", r );
    self setclientdvar( "sc_blur", sc );
}

/* Closes any open host menu session and forces client r_blur/sc_blur back to clear. */
menu_clear_host_blur()
{
    if ( !isdefined( self ) || !isdefined( self.pers ) ) return;
    if ( isdefined( self.bot_menu_binding ) && isdefined( self.bot_menu_binding.session ) )
        menu_close( self.bot_menu_binding.session );
    self.bot_menu_blur = undefined;
    self menu_blur( "0", "2" );
}

menu_exit_cleanup( domain )
{
    level waittill( "exitLevel_called" );
    if ( !isdefined( level.players ) ) return;
    for ( n = 0; n < level.players.size; n++ )
    {
        p = level.players[ n ];
        if ( isdefined( p ) && !maps\mp\bots\_bot_lobby::lobby_bot( p ) )
            p menu_clear_host_blur();
    }
}

/*
	Who may hold the host menu: the lobby's host, as the lobby says, and never a bot -- except
	the one bot a lab names. bots_menu_lab holds that bot's entity number plus one; at 0, its
	registered value, no bot qualifies. A headless server has no human, so without this no
	server the harness starts could ever run a row: a lab script names a bot, presses its
	buttons with the notifies the bindings send (bots_open_menu, bots_up, bots_down, bots_left,
	bots_right, bots_select), and reads back what each row wrote. Only the server sets the dvar,
	never a player, and a request the menu passes on (add, kick) is still refused for a bot by
	lobby_manual's own check.
*/
menu_host( actor )
{
    if ( !isdefined( actor ) ) return false;
    if ( !maps\mp\bots\_bot_lobby::lobby_bot( actor ) ) return actor maps\mp\bots\_bot_lobby::lobby_host();
    return getdvarint( "bots_menu_lab" ) == actor getentitynumber() + 1;
}

/* A menu is owned by a human connection, then by one captured open session.
   No bot action, bot slot, generic exit notify or mutable self HUD table grants authority. */
menu_owner_connected( b )
{
    return isdefined( b ) && isdefined( b.actor ) && isdefined( level.bot_menu_domain ) &&
        b.domain == level.bot_menu_domain && isdefined( b.connection ) && !b.connection.gone &&
        isdefined( level.bot_lobby_state ) && b.connection.owner == level.bot_lobby_state.key &&
        isdefined( b.actor.bot_lobby_connection ) && b.actor.bot_lobby_connection == b.connection &&
        isdefined( b.actor.bot_menu_binding ) && b.actor.bot_menu_binding == b;
}

menu_binding_live( b )
{
    return menu_owner_connected( b ) && !b.ended && getdvarint( "bots_main_menu" ) && menu_host( b.actor );
}

menu_session_live( m )
{
    return isdefined( m ) && !m.ended && menu_binding_live( m.binding ) &&
        isdefined( m.binding.session ) && m.binding.session == m;
}

menu_callback_live()
{
    if ( !isdefined( self.bot_menu_dispatch ) ) return false;
    d = self.bot_menu_dispatch;
    return menu_session_live( d.session ) && d.session.binding.actor == self &&
        d.connection == d.session.binding.connection && d.view == d.session.view &&
        d.page == d.session.page && isdefined( d.function );
}

menu_bind_players( domain )
{
    level endon( "game_ended" );
    level thread menu_exit_cleanup( domain );
    level thread menu_game_end_cleanup( domain );
    while ( level.bot_menu_domain == domain )
    {
        if ( isdefined( level.players ) )
        {
            for ( n = 0; n < level.players.size; n++ )
            {
                actor = level.players[ n ];
                if ( !menu_host( actor ) ) continue;
                old = actor.bot_menu_binding;
                if ( isdefined( old ) && menu_binding_live( old ) ) continue;
                if ( isdefined( old ) && !old.ended ) menu_binding_end( old );
                // Always clear any residual client blur/menu flag from a prior map/endgame transition.
                if ( !maps\mp\bots\_bot_lobby::lobby_bot( actor ) )
                {
                    actor menu_blur( "0", "2" );
                    actor setclientdvars( "bw_menu_open", "0", "bw_ig_open", "0" );
                }
                if ( !getdvarint( "bots_main_menu" ) ) continue;
                b = spawnstruct();
                b.actor = actor;
                b.connection = maps\mp\bots\_bot_lobby::lobby_connection( actor );
                b.domain = domain;
                b.ended = false;
                b.output = [];
                b.output_read = 0;
                b.requests = [];
                b.inputs = [];
                b.ig_open_gen = 0;
                b.ig_last_tab = 8;
                b.greeting = gettime() + 1000;
                b.hint = gettime() + 6000;
                actor.bot_menu_binding = b;
                actor thread menu_input( b, "bots_open_menu", "+actionslot 1" );
                actor thread menu_input( b, "bots_escape", "togglemenu" );
                actor thread menu_escape_watch( b );
                actor thread menu_ig_watch( b );
                actor thread menu_input( b, "bots_select", "+gostand" );
                actor thread menu_input( b, "bots_left", "+moveleft" );
                actor thread menu_input( b, "bots_right", "+moveright" );
                actor thread menu_input( b, "bots_up", "+forward" );
                actor thread menu_input( b, "bots_down", "+back" );
                actor thread menu_service( b );
            }
        }
        wait 0.25;
    }
}

menu_input( b, key, command )
{
    // Capture only. The captured binding cancels only its own listeners.
    b endon( "ended" );
    self endon( "disconnect" );
    if ( !menu_binding_live( b ) ) return;
    if ( isdefined( command ) ) self notifyonplayercommand( key, command );
    for ( ;; )
    {
        self waittill( key );
        if ( !menu_binding_live( b ) ) return;
        if ( b.inputs.size >= 16 ) continue;
        receipt = spawnstruct();
        receipt.binding = b;
        receipt.session = b.session;
        receipt.key = key;
        if ( isdefined( receipt.session ) ) receipt.view = receipt.session.view;
        b.inputs[ b.inputs.size ] = receipt;
    }
}

/*
    IW5 CL_KeyEvent (0x48d120) intercepts K_ESCAPE before keybinds and opens g_scriptMainMenu
    (class_marines / class_opfor / class / team_marinesopfor) client-side without running togglemenu.
    Client Lua pause-menu overlays send "bwmenu_esc" via menuresponse while bw_menu_open == "1";
    any pause-menu action also closes the Bot Warfare overlay cleanly.
*/
menu_escape_watch( b )
{
    b endon( "ended" );
    self endon( "disconnect" );
    if ( !menu_binding_live( b ) ) return;
    menu = undefined;
    resp = undefined;
    is_esc = false;
    is_pause = false;
    receipt = undefined;
    for ( ;; )
    {
        self waittill( "menuresponse", menu, resp );
        if ( !menu_binding_live( b ) ) return;
        if ( !isdefined( b.session ) || !isdefined( resp ) ) continue;
        if ( isdefined( b.session.is_lua ) && b.session.is_lua ) continue;
        is_esc = ( resp == "bwmenu_esc" );
        is_pause = ( isdefined( menu ) && (
            ( isdefined( game[ "menu_class_allies" ] ) && menu == game[ "menu_class_allies" ] ) ||
            ( isdefined( game[ "menu_class_axis" ] ) && menu == game[ "menu_class_axis" ] ) ||
            ( isdefined( game[ "menu_class" ] ) && menu == game[ "menu_class" ] ) ||
            ( isdefined( game[ "menu_team" ] ) && menu == game[ "menu_team" ] ) ) );
        if ( !is_esc && !is_pause ) continue;
        if ( b.inputs.size >= 16 ) continue;
        receipt = spawnstruct();
        receipt.binding = b;
        receipt.session = b.session;
        receipt.key = "bots_escape";
        receipt.view = b.session.view;
        b.inputs[ b.inputs.size ] = receipt;
    }
}

menu_drain( b )
{
    if ( !menu_binding_live( b ) || b.actor != self ) return;
    inputs = b.inputs;
    b.inputs = [];
    for ( n = 0; n < inputs.size; n++ )
    {
        receipt = inputs[ n ];
        if ( receipt.binding != b || !menu_binding_live( b ) ) return;
        m = receipt.session;
        if ( !isdefined( m ) )
        {
            if ( receipt.key == "bots_open_menu" && !isdefined( b.session ) &&
                 !( isdefined( level.bots_nm_lua_ready ) && level.bots_nm_lua_ready ) &&
                 !isdefined( level.bots_nm_hold ) )
            {
                if ( self menu_ig_can_lua() ) self menu_ig_open( b );
                else self menu_open( b );
            }
            continue;
        }
        if ( !menu_session_live( m ) || m.view != receipt.view ) continue;
        if ( isdefined( m.is_lua ) && m.is_lua )
        {
            if ( receipt.key == "bots_escape" || receipt.key == "bots_open_menu" )
            {
                self playlocalsound( "mouse_click" );
                menu_close( m );
            }
            continue;
        }
        if ( receipt.key == "bots_escape" )
        {
            self playlocalsound( "mouse_click" );
            menu_close( m );
            self closepopupmenu();
            self closeingamemenu();
        }
        else if ( receipt.key == "bots_open_menu" )
        {
            self playlocalsound( "mouse_click" );
            if ( m.page != "Main" ) self menu_view( m, m.back[ m.page ] );
            else menu_close( m );
        }
        else self menu_press( m, receipt.key );
    }
}

menu_service( b )
{
    for ( ;; )
    {
        if ( !menu_binding_live( b ) )
        {
            menu_binding_end( b );
            return;
        }
        self menu_drain( b );
        if ( !menu_binding_live( b ) ) return;
        now = gettime();
        if ( b.greeting > 0 && now >= b.greeting )
        {
            self iprintln( "Welcome to Bot Warfare " + self.name + "!" );
            b.greeting = 0;
        }
        if ( b.hint > 0 && now >= b.hint )
        {
            self iprintln( "Press [{+actionslot 1}] to open menu!" );
            b.hint = 0;
        }
        if ( b.output_read < b.output.size )
        {
            self iprintln( b.output[ b.output_read ] );
            b.output_read++;
        }
        self menu_receipts( b );
        m = b.session;
        if ( menu_session_live( m ) )
        {
            if ( isdefined( m.is_lua ) && m.is_lua )
            {
                self menu_ig_tick( b, m, now );
            }
            else
            {
                if ( m.dirty || now >= m.rebuild ) self menu_rebuild( m );
                if ( menu_session_live( m ) ) self menu_render( m );
            }
        }
        wait 0.05;
    }
}

menu_binding_end( b )
{
    if ( !isdefined( b ) || b.ended ) return;
    if ( isdefined( b.session ) ) menu_close( b.session );
    b.ended = true;
    b.output = [];
    b.requests = [];
    b.inputs = [];
    b notify( "ended" );
}

menu_open( b )
{
    if ( !menu_binding_live( b ) || b.actor != self ) return undefined;
    if ( isdefined( b.session ) ) menu_close( b.session );
    m = spawnstruct();
    m.binding = b;
    m.ended = false;
    m.page = "Main";
    m.cursor = [];
    m.cursor[ "Main" ] = 0;
    m.main = [];
    m.rows = [];
    m.value = [];
    m.view = 0;
    m.dirty = true;
    b.session = m;
    self.bots_nm_sure = undefined;
    if ( !maps\mp\bots\_bot_lobby::lobby_bot( self ) ) self setclientdvar( "bw_menu_open", "1" );
    self menu_rebuild( m );
    self menu_view( m, "Main" );
    return m;
}

menu_rebuild( m )
{
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    self.bot_menu_build = m;
    m.option = [];
    m.back = [];
    self addOptions();
    if ( isdefined( self.bot_menu_build ) && self.bot_menu_build == m ) self.bot_menu_build = undefined;
    m.dirty = false;
    m.rebuild = gettime() + 400;
    total = m.option[ "Name" ][ m.page ].size;
    if ( !isdefined( m.cursor[ m.page ] ) || m.cursor[ m.page ] >= total ) m.cursor[ m.page ] = 0;
    if ( m.main.size && m.page != "Main" && isdefined( m.row_total ) && m.row_total != total ) self menu_view( m, m.page );
}

menu_view( m, page )
{
    if ( !menu_session_live( m ) || m.binding.actor != self || !isdefined( page ) ||
        !isdefined( m.option[ "Name" ][ page ] ) ) return;
    for ( n = 0; n < m.rows.size; n++ ) m.rows[ n ] destroyElemFixed();
    for ( n = 0; n < m.value.size; n++ ) m.value[ n ] destroyElemFixed();
    m.rows = [];
    m.value = [];
    m.page = page;
    m.view++;
    if ( !isdefined( m.cursor[ page ] ) ) m.cursor[ page ] = 0;
    if ( !m.main.size )
    {
        tab_count = m.option[ "Name" ][ "Main" ].size;
        tab_step = 86;
        if ( tab_count > 7 ) tab_step = 76;
        tab_start = 0 - int( ( tab_count - 1 ) * tab_step / 2 );
        for ( n = 0; n < tab_count; n++ )
        {
            h = self createfontstring( "default", 1.4 );
            h setpoint( "CENTER", "CENTER", tab_start + n * tab_step, -218 );
            h.sort = 999;
            h.foreground = true;
            h.hidewheninmenu = false;
            m.main[ n ] = h;
        }
        m.shader = self menu_band( 1000, 32, ( 0.05, 0.06, 0.06 ), -2 );
        m.shader.alpha = 0.88;
        m.shader setpoint( "CENTER", "CENTER", 0, -218 );
        m.scroller = self menu_band( tab_step - 4, 24, ( 0.18, 0.48, 0.20 ), -1 );
        m.scroller.alpha = 0.88;
        // Non-archived panel backdrop + active row highlight stay strictly off the 31-archived budget.
        m.panel = self createicon( "white", 548, 308 );
        m.panel.color = ( 0.04, 0.05, 0.05 );
        m.panel.sort = -3;
        m.panel.alpha = 0;
        m.panel.archived = false;
        m.panel.foreground = true;
        m.panel.hidewheninmenu = false;
        m.panel setpoint( "CENTER", "CENTER", 0, -24 );
        m.row_bar = self createicon( "white", 540, 19 );
        m.row_bar.color = ( 0.18, 0.44, 0.20 );
        m.row_bar.sort = -1;
        m.row_bar.alpha = 0;
        m.row_bar.archived = false;
        m.row_bar.foreground = true;
        m.row_bar.hidewheninmenu = false;
        m.row_bar setpoint( "CENTER", "CENTER", 0, -164 );
        m.version = self createfontstring( "objective", 1 );
        m.version setpoint( "BOTTOM", "BOTTOM", 0, -4 );
        m.version.sort = 999;
        m.version.foreground = true;
        m.version.hidewheninmenu = false;
        m.version.glowcolor = ( 0, 0, 0 );
        m.version.glowalpha = 1;
        m.version menu_settext( "Bot Warfare Reborn " + level.bw_version + "  |  W/S Move  |  A/D Step  |  SPACE Select  |  N Back  |  ESC Close", m );
    }
    m.row_total = m.option[ "Name" ][ page ].size;
    if ( page != "Main" )
    {
        count = m.row_total;
        rows = MenuVisibleRows();
        if ( rows > 14 ) rows = 14;
        if ( count > rows ) count = rows;
        for ( n = 0; n < count; n++ )
        {
            h = self createfontstring( "default", 1.45 );
            h.sort = 999;
            h.foreground = true;
            h.hidewheninmenu = false;
            m.rows[ n ] = h;
            // A client holds 31 archived hud elements and 31 that are not (iw5mp.exe 0x507F80 sorts
            // each by its archived field). The labels share the archived 31 with the top row, the
            // bands and stock's own; the values take the other 31. 14 rows, not 15: see MenuVisibleRows.
            h = self createfontstring( "default", 1.45 );
            h.sort = 999;
            h.archived = false;
            h.foreground = true;
            h.hidewheninmenu = false;
            m.value[ n ] = h;
        }
    }
    m.dirty = true;
}

menu_press( m, key )
{
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    page = m.page;
    total = m.option[ "Name" ][ page ].size;
    if ( total <= 0 ) return;
    if ( key == "bots_select" )
    {
        row = m.cursor[ page ];
        fn = m.option[ "Function" ][ page ][ row ];
        if ( !isdefined( fn ) ) return;
        d = spawnstruct();
        d.session = m;
        d.connection = m.binding.connection;
        d.page = page;
        d.view = m.view;
        d.row = row;
        d.function = fn;
        self.bot_menu_dispatch = d;
        self playlocalsound( "mouse_click" );
        self [[ fn ]]( m.option[ "Arg1" ][ page ][ row ], m.option[ "Arg2" ][ page ][ row ] );
        if ( isdefined( self.bot_menu_dispatch ) && self.bot_menu_dispatch == d ) self.bot_menu_dispatch = undefined;
        m.dirty = true;
        return;
    }
    // On submenus, A/D (bots_left/bots_right) step setting rows backward/forward.
    if ( page != "Main" && ( key == "bots_left" || key == "bots_right" ) )
    {
        row = m.cursor[ page ];
        if ( !isdefined( m.option[ "Kind" ] ) || !isdefined( m.option[ "Kind" ][ page ] ) ||
            !isdefined( m.option[ "Kind" ][ page ][ row ] ) ) return;
        fn = m.option[ "Function" ][ page ][ row ];
        if ( !isdefined( fn ) ) return;
        d = spawnstruct();
        d.session = m;
        d.connection = m.binding.connection;
        d.page = page;
        d.view = m.view;
        d.row = row;
        d.function = fn;
        self.bot_menu_dispatch = d;
        self playlocalsound( "mouse_click" );
        step = 1;
        if ( key == "bots_left" ) step = -1;
        self menu_step_row( fn, m.option[ "Arg1" ][ page ][ row ], m.option[ "Arg2" ][ page ][ row ], step );
        if ( isdefined( self.bot_menu_dispatch ) && self.bot_menu_dispatch == d ) self.bot_menu_dispatch = undefined;
        m.dirty = true;
        return;
    }
    delta = 0;
    if ( page == "Main" && key == "bots_left" || page != "Main" && key == "bots_up" ) delta = -1;
    if ( page == "Main" && key == "bots_right" || page != "Main" && key == "bots_down" ) delta = 1;
    if ( !delta ) return;
    m.cursor[ page ] = ( m.cursor[ page ] + delta + total ) % total;
    self playlocalsound( "mouse_over" );
}

/*
	Directional A/D stepper for in-game submenu setting rows.
	Paired up/down rows step +1 on D and -1 on A; all other rows call their
	existing forward handler on D and exact reverse step on A.
*/
menu_step_row( fn, a, b, step )
{
    if ( !self menu_callback_live() ) return;
    if ( fn == ::menu_lobby )
    {
        if ( a == "fillup" || a == "filldown" )
        {
            if ( step > 0 ) self menu_lobby( "fillup", b );
            else self menu_lobby( "filldown", b );
            return;
        }
        if ( a == "teamup" || a == "teamdown" )
        {
            if ( step > 0 ) self menu_lobby( "teamup", b );
            else self menu_lobby( "teamdown", b );
            return;
        }
        if ( a == "axismixup" || a == "axismixdown" )
        {
            if ( step > 0 ) self menu_lobby( "axismixup", b );
            else self menu_lobby( "axismixdown", b );
            return;
        }
        if ( a == "alliesmixup" || a == "alliesmixdown" )
        {
            if ( step > 0 ) self menu_lobby( "alliesmixup", b );
            else self menu_lobby( "alliesmixdown", b );
            return;
        }
    }
    if ( step > 0 )
    {
        self [[ fn ]]( a, b );
        return;
    }
    self menu_step_back( fn, a, b );
}

menu_step_back( fn, a, b )
{
    if ( !self menu_callback_live() ) return;
    if ( fn == ::menu_flip )
    {
        self [[ fn ]]( a, b );
        return;
    }
    if ( fn == ::menu_lobby )
    {
        if ( a == "fillmode" )
        {
            if ( b == 4 )
            {
                setdvar( "bots_manage_fill_mode", 1 );
                self iprintln( "Bot fill will keep this many bots." );
            }
            else if ( b == 1 )
            {
                setdvar( "bots_manage_fill_mode", 0 );
                self iprintln( "Bot fill will maintain the total player count." );
            }
            else
            {
                setdvar( "bots_manage_fill_mode", 4 );
                self iprintln( "Bot fill will fill and balance human teams." );
            }
            return;
        }
        if ( a == "team" )
        {
            if ( b == "custom" ) setdvar( "bots_team", "axis" );
            else if ( b == "axis" ) setdvar( "bots_team", "allies" );
            else if ( b == "allies" ) setdvar( "bots_team", "autoassign" );
            else setdvar( "bots_team", "custom" );
            self iprintlnbold( "Changed bot team to " + getdvar( "bots_team" ) + "." );
            return;
        }
        if ( a == "skill" )
        {
            _prev = maps\mp\bots\_bot_difficulty::diff_menu_step( b, -1 );
            setdvar( "bots_skill", _prev );
            maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();
            self iprintlnbold( "Changed bot difficulty to " +
                maps\mp\bots\_bot_difficulty::diff_label( _prev ) + "." );
            return;
        }
        if ( a == "ownteam" )
        {
            _prev = maps\mp\bots\_bot_difficulty::diff_own_team_step( b, -1 );
            setdvar( "bots_skill_own_team", _prev );
            self iprintlnbold( "Changed own-team bot level to " +
                maps\mp\bots\_bot_difficulty::diff_own_team_label( _prev ) + "." );
            return;
        }
        if ( a == "rankmode" )
        {
            if ( b == -3 )
            {
                setdvar( "bots_loadout_rank", 0 );
                self iprintln( "Bot ranks: Random Wide (applies to new bots / next match)." );
            }
            else if ( b == 0 )
            {
                setdvar( "bots_loadout_rank", -1 );
                self iprintln( "Bot ranks: Match Player (applies to new bots / next match)." );
            }
            else if ( b == -1 )
            {
                setdvar( "bots_loadout_rank", -2 );
                self iprintln( "Bot ranks: Random High (applies to new bots / next match)." );
            }
            else
            {
                setdvar( "bots_loadout_rank", -3 );
                self iprintln( "Bot ranks: Match Difficulty." );
            }
            return;
        }
        if ( a == "mixsel" )
        {
            _cnt = maps\mp\bots\_bot_difficulty::diff_count();
            setdvar( "bots_skill_mix_sel", ( ( b - 2 + _cnt ) % _cnt ) + 1 );
            return;
        }
        if ( a == "waithuman" )
        {
            if ( b == -1 )
            {
                setdvar( "bots_wait_human_start", 0 );
                self iprintln( "Wait for you before start: Off (applies next map)" );
            }
            else if ( b == 0 )
            {
                setdvar( "bots_wait_human_start", 1 );
                self iprintln( "Wait for you before start: Always (applies next map)" );
            }
            else
            {
                setdvar( "bots_wait_human_start", -1 );
                self iprintln( "Wait for you before start: Auto (LAN) (applies next map)" );
            }
            return;
        }
        if ( a == "starttimer" )
        {
            if ( b < 0 )
            {
                setdvar( "bots_match_start_time", 15 );
                self iprintln( "Match start countdown: 15s (applies next map)" );
            }
            else if ( b <= 0 )
            {
                setdvar( "bots_match_start_time", -1 );
                self iprintln( "Match start countdown: Game Default (applies next map)" );
            }
            else if ( b <= 3 )
            {
                setdvar( "bots_match_start_time", 0 );
                self iprintln( "Match start countdown: Skip (0s) (applies next map)" );
            }
            else if ( b <= 5 )
            {
                setdvar( "bots_match_start_time", 3 );
                self iprintln( "Match start countdown: 3s (applies next map)" );
            }
            else if ( b <= 10 )
            {
                setdvar( "bots_match_start_time", 5 );
                self iprintln( "Match start countdown: 5s (applies next map)" );
            }
            else
            {
                setdvar( "bots_match_start_time", 10 );
                self iprintln( "Match start countdown: 10s (applies next map)" );
            }
            return;
        }
        if ( a == "prestigemode" )
        {
            if ( b <= -2 )
            {
                setdvar( "bots_loadout_prestige", 20 );
                self iprintln( "Bot prestige: Max (20) (applies to new bots / next match)" );
            }
            else if ( b <= -1 )
            {
                setdvar( "bots_loadout_prestige", -2 );
                self iprintln( "Bot prestige: Match Rank / Auto (applies to new bots / next match)" );
            }
            else if ( b <= 0 )
            {
                setdvar( "bots_loadout_prestige", -1 );
                self iprintln( "Bot prestige: Match You (applies to new bots / next match)" );
            }
            else if ( b <= 5 )
            {
                setdvar( "bots_loadout_prestige", 0 );
                self iprintln( "Bot prestige: None (0) (applies to new bots / next match)" );
            }
            else if ( b <= 10 )
            {
                setdvar( "bots_loadout_prestige", 5 );
                self iprintln( "Bot prestige: P5 (applies to new bots / next match)" );
            }
            else if ( b <= 15 )
            {
                setdvar( "bots_loadout_prestige", 10 );
                self iprintln( "Bot prestige: P10 (applies to new bots / next match)" );
            }
            else
            {
                setdvar( "bots_loadout_prestige", 15 );
                self iprintln( "Bot prestige: P15 (applies to new bots / next match)" );
            }
            return;
        }
        if ( a == "unccameo" )
        {
            b -= 25;
            if ( b < 0 ) b = 100;
            setdvar( "bots_skill_unc_cameo", b );
            maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();
            self iprintln( "Unc cameo in Mixed: " + b + "% (applies next map)" );
            return;
        }
        self [[ fn ]]( a, b );
        return;
    }
    if ( fn == ::custom_systems )
    {
        if ( a == "aashare" )
        {
            if ( b <= 0 ) setdvar( "bots_ks_aa_share", 100 );
            else if ( b <= 25 ) setdvar( "bots_ks_aa_share", 0 );
            else if ( b <= 50 ) setdvar( "bots_ks_aa_share", 25 );
            else if ( b <= 75 ) setdvar( "bots_ks_aa_share", 50 );
            else setdvar( "bots_ks_aa_share", 75 );
            return;
        }
        if ( a == "skyguns" )
        {
            if ( b == 2 ) setdvar( "bots_sky_guns", 1 );
            else if ( b == 1 ) setdvar( "bots_sky_guns", 0 );
            else setdvar( "bots_sky_guns", 2 );
            return;
        }
        self [[ fn ]]( a, b );
        return;
    }
    if ( fn == ::bot_persona )
    {
        if ( a == "mode" )
        {
            setdvar( "bots_personality", ( b + 2 ) % 3 );
            self iprintln( "Personalities changed. It applies to bots added from now on." );
            return;
        }
        if ( a == "force" )
        {
            self cycle_forced_personality_dir( -1 );
            return;
        }
        if ( a == "nadetempo" )
        {
            _prev = ( b + 2 ) % 3;
            setdvar( "bots_nade_tempo", _prev );
            self iprintln( "Grenade frequency: " + menu_pick( _prev, 0, "off", 1, "moderate", 2, "chaotic" ) );
            return;
        }
        if ( a == "launchertempo" )
        {
            _prev = ( b + 3 ) % 4;
            setdvar( "bots_launcher_tempo", _prev );
            self iprintln( "Rocket & GL usage: " + menu_pick( _prev, 0, "off", 1, "low", 2, "normal", 3, "heavy" ) );
            return;
        }
        if ( a == "minetempo" )
        {
            _prev = ( b + 3 ) % 4;
            setdvar( "bots_mine_tempo", _prev );
            self iprintln( "Mines & C4 usage: " + menu_pick( _prev, 0, "off", 1, "low", 2, "normal", 3, "heavy" ) );
            return;
        }
        if ( a == "chemistry" )
        {
            b--;
            if ( b < -1 ) b = 4;
            setdvar( "bots_brain_chemistry", b );
            self iprintln( "Lobby chemistry: " + menu_chem_word( b ) );
            return;
        }
        if ( a == "streamer" )
        {
            b -= 25;
            if ( b < 0 ) b = 100;
            setdvar( "bots_personality_streamer", b );
            self iprintln( "Matches with a Streamer: " + b + "% (applies next map)" );
            return;
        }
        if ( a == "actualbot" )
        {
            b -= 25;
            if ( b < 0 ) b = 100;
            setdvar( "bots_personality_actualbot", b );
            self iprintln( "Matches with an Actual Bot: " + b + "% (applies next map)" );
            return;
        }
        if ( a == "deathstreaks" )
        {
            if ( b <= 0 )
            {
                setdvar( "bots_loadout_deathstreaks", 2 );
                self iprintln( "Bots deathstreaks: No Cheese (no Final Stand / Martyrdom / Dead Man's Hand)" );
            }
            else if ( b == 1 )
            {
                setdvar( "bots_loadout_deathstreaks", 0 );
                self iprintln( "Bots deathstreaks: Off" );
            }
            else
            {
                setdvar( "bots_loadout_deathstreaks", 1 );
                self iprintln( "Bots deathstreaks: All" );
            }
            return;
        }
        if ( a == "femboy" )
        {
            if ( b <= 0 )
            {
                setdvar( "bots_personality_femboy", 100 );
                self iprintln( "Matches with a Femboy: 100% (applies next map)" );
            }
            else if ( b <= 10 )
            {
                setdvar( "bots_personality_femboy", 0 );
                self iprintln( "Matches with a Femboy: 0% (applies next map)" );
            }
            else if ( b <= 25 )
            {
                setdvar( "bots_personality_femboy", 10 );
                self iprintln( "Matches with a Femboy: 10% (applies next map)" );
            }
            else if ( b <= 50 )
            {
                setdvar( "bots_personality_femboy", 25 );
                self iprintln( "Matches with a Femboy: 25% (applies next map)" );
            }
            else
            {
                setdvar( "bots_personality_femboy", 50 );
                self iprintln( "Matches with a Femboy: 50% (applies next map)" );
            }
            return;
        }
        if ( a == "chatamount" )
        {
            if ( b <= 0.0 ) b = 4.0;
            else if ( b <= 0.5 ) b = 0.0;
            else b *= 0.5;
            setdvar( "bots_main_chat", b );
            self iprintln( "Bots talk: x" + b );
            return;
        }
        if ( a == "cooldown" )
        {
            b--;
            if ( b < 0 ) b = 10;
            setdvar( "bots_banter_global_cooldown", b );
            self iprintln( "Quiet time between bot messages: " + b + "s" );
            return;
        }
        if ( a == "replychance" )
        {
            b -= 20;
            if ( b < 0 ) b = 100;
            setdvar( "bots_banter_reply_chance", b );
            self iprintln( "Reply chance: " + b + "%" );
            return;
        }
        if ( a == "crossfirechance" )
        {
            b -= 10;
            if ( b < 0 ) b = 60;
            setdvar( "bots_banter_crossfire_chance", b );
            self iprintln( "Chance they answer each other: " + b + "%" );
            return;
        }
        if ( a == "grudgemax" )
        {
            b--;
            if ( b < 1 ) b = 3;
            setdvar( "bots_antics_grudge_max", b );
            self iprintln( "Bots that can hunt one player: " + b );
            return;
        }
        if ( a == "envydeaths" )
        {
            b--;
            if ( b < 1 ) b = 6;
            setdvar( "bots_antics_envy_deaths", b );
            self iprintln( "Deaths before copying your gun: " + b );
            return;
        }
        if ( a == "huntstreak" )
        {
            b--;
            if ( b < 3 ) b = 10;
            setdvar( "bots_social_hunt_streak", b );
            self iprintln( "Killstreak that sets it off: " + b );
            return;
        }
        if ( a == "huntbots" )
        {
            b--;
            if ( b < 1 ) b = 3;
            setdvar( "bots_social_hunt_bots", b );
            self iprintln( "Bots that join the hunt: " + b );
            return;
        }
        if ( a == "routespread" )
        {
            b -= 10;
            if ( b < 0 ) b = 100;
            setdvar( "bots_route_spread", b );
            self iprintln( "Route & flank spread %: " + b );
            return;
        }
        if ( a == "counterdeaths" )
        {
            b--;
            if ( b < 2 ) b = 10;
            setdvar( "bots_social_counter_deaths", b );
            self iprintln( "Deaths at one range before they shift: " + b );
            return;
        }
        if ( a == "stepslevel" )
        {
            b -= 25;
            if ( b < 25 ) b = 200;
            setdvar( "bots_senses_steps_level", b );
            self iprintln( "Footstep hearing threshold (lower hears more): " + b );
            return;
        }
        if ( a == "stepsquiet" )
        {
            b -= 25;
            if ( b < 0 ) b = 100;
            setdvar( "bots_senses_steps_quiet", b );
            self iprintln( "Dead Silence footstep volume %: " + b );
            return;
        }
        if ( a == "stepsmask" )
        {
            b -= 50;
            if ( b < 100 ) b = 400;
            setdvar( "bots_senses_steps_mask", b );
            self iprintln( "Nearby gunfire hearing threshold %: " + b );
            return;
        }
        if ( a == "stepsmaskms" )
        {
            b -= 100;
            if ( b < 0 ) b = 1000;
            setdvar( "bots_senses_steps_mask_ms", b );
            self iprintln( "Gunfire masks footsteps for ms: " + b );
            return;
        }
        if ( a == "sensegun" )
        {
            b -= 400;
            if ( b < 400 ) b = 4000;
            setdvar( "bots_senses_gunfire", b );
            self iprintln( "Gunshot radius: " + b );
            return;
        }
        if ( a == "sensesil" )
        {
            b -= 200;
            if ( b < 0 ) b = 1800;
            setdvar( "bots_senses_silenced", b );
            self iprintln( "Silenced gunshot radius: " + b );
            return;
        }
        if ( a == "sensemiss" )
        {
            b -= 50;
            if ( b < 0 ) b = 350;
            setdvar( "bots_senses_nearmiss", b );
            self iprintln( "Counts as a near miss within: " + b );
            return;
        }
        if ( a == "smokepb" )
        {
            if ( b <= 0 )
            {
                setdvar( "bots_smoke_pb_dist", 120 );
                self iprintln( "Smoke point-blank sight: 120 u" );
            }
            else if ( b <= 60 )
            {
                setdvar( "bots_smoke_pb_dist", 0 );
                self iprintln( "Smoke point-blank sight: OFF (0 u)" );
            }
            else if ( b <= 80 )
            {
                setdvar( "bots_smoke_pb_dist", 60 );
                self iprintln( "Smoke point-blank sight: 60 u" );
            }
            else if ( b <= 100 )
            {
                setdvar( "bots_smoke_pb_dist", 80 );
                self iprintln( "Smoke point-blank sight: 80 u" );
            }
            else
            {
                setdvar( "bots_smoke_pb_dist", 100 );
                self iprintln( "Smoke point-blank sight: 100 u" );
            }
            return;
        }
        if ( a == "proneuse" )
        {
            _prev = ( b + 3 ) % 4;
            setdvar( "bots_prone_use", _prev );
            self iprintln( "Bot prone use: " + menu_pick( _prev, 0, "off", 1, "low", 2, "normal", 3, "high" ) );
            return;
        }
        if ( a == "jumpshotuse" )
        {
            _prev = ( b + 3 ) % 4;
            setdvar( "bots_jumpshot_use", _prev );
            self iprintln( "Jump-shots & jump-clearing: " + menu_pick( _prev, 0, "off", 1, "low", 2, "normal", 3, "high" ) );
            return;
        }
        if ( a == "crouchweave" )
        {
            _prev = ( b + 3 ) % 4;
            setdvar( "bots_crouch_weave", _prev );
            self iprintln( "Combat duck & weave: " + menu_pick( _prev, 0, "off", 1, "low", 2, "normal", 3, "high" ) );
            return;
        }
        if ( a == "holdpatience" )
        {
            _prev = ( b + 3 ) % 4;
            setdvar( "bots_hold_patience", _prev );
            self iprintln( "Angle holding & patience: " + menu_pick( _prev, 0, "off", 1, "short", 2, "normal", 3, "patient" ) );
            return;
        }
        if ( a == "preadsmove" )
        {
            _prev = ( b + 3 ) % 4;
            setdvar( "bots_pre_ads_move", _prev );
            self iprintln( "Moving Pre-ADS: " + menu_pick( _prev, 0, "off", 1, "corners", 2, "normal", 3, "high" ) );
            return;
        }
        // Remaining bot_persona setting rows are boolean flags: stepping back toggles cleanly.
        self bot_persona( a, b );
        return;
    }
    self [[ fn ]]( a, b );
}

menu_render( m )
{
    v = undefined;
    y = 0;
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    self.bot_menu_freeze = m;
    freeze = self isonground() || !isalive( self ) || !gameflag( "prematch_done" ) || level.gameended;
    self freezecontrols( freeze );
    self.bot_menu_blur = m;
    self menu_blur( "5", "15" );
    selected = m.cursor[ "Main" ];
    for ( n = 0; n < m.main.size; n++ )
    {
        m.main[ n ] menu_settext( m.option[ "Name" ][ "Main" ][ n ], m );
        m.main[ n ].fontscale = 1.35;
        m.main[ n ].color = ( 0.78, 0.82, 0.78 );
    }
    m.scroller.x = m.main[ selected ].x;
    m.scroller.y = m.main[ selected ].y;
    m.main[ selected ].fontscale = 1.5;
    m.main[ selected ].color = ( 1.0, 1.0, 1.0 );
    h = m.main[ selected ];
    if ( m.page != "Main" )
    {
        if ( isdefined( m.panel ) ) m.panel.alpha = 0.72;
        total = m.option[ "Name" ][ m.page ].size;
        first = 0;
        if ( total > m.rows.size ) first = int( clamp( m.cursor[ m.page ] - int( m.rows.size / 2 ), 0, total - m.rows.size ) );
        // Aligned two-column submenu: labels right-aligned to x=84, values left-aligned from x=100.
        for ( n = 0; n < m.rows.size; n++ )
        {
            y = -164 + n * 21;
            m.rows[ n ] menu_settext( m.option[ "Name" ][ m.page ][ first + n ], m );
            m.rows[ n ] setpoint( "RIGHT", "CENTER", 84, y );
            m.rows[ n ].fontscale = 1.45;
            m.rows[ n ].color = ( 0.86, 0.89, 0.86 );
            m.value[ n ] menu_show_value( m, m.page, first + n );
            m.value[ n ] setpoint( "LEFT", "CENTER", 100, y );
            m.value[ n ].fontscale = 1.45;
            m.value[ n ].color = ( 0.90, 0.90, 0.72 );
        }
        slot = m.cursor[ m.page ] - first;
        if ( slot >= 0 && slot < m.rows.size )
        {
            h = m.rows[ slot ];
            v = m.value[ slot ];
            if ( isdefined( m.row_bar ) )
            {
                m.row_bar.x = 0;
                m.row_bar.y = -164 + slot * 21;
                m.row_bar.alpha = 0.48;
            }
            h.fontscale = 1.6;
            h.color = ( 1.0, 0.94, 0.42 );
            if ( isdefined( v ) )
            {
                v.fontscale = 1.6;
                v.color = ( 1.0, 0.94, 0.42 );
            }
        }
    }
    else
    {
        if ( isdefined( m.panel ) ) m.panel.alpha = 0;
        if ( isdefined( m.row_bar ) ) m.row_bar.alpha = 0;
    }
}

menu_close( m )
{
    if ( !isdefined( m ) || m.ended ) return;
    m.ended = true;
    b = m.binding;
    actor = b.actor;
    // Destroy captured handles only. No lookup through a successor's actor fields.
    for ( n = 0; n < m.rows.size; n++ ) m.rows[ n ] destroyElemFixed();
    for ( n = 0; n < m.value.size; n++ ) m.value[ n ] destroyElemFixed();
    for ( n = 0; n < m.main.size; n++ ) m.main[ n ] destroyElemFixed();
    if ( isdefined( m.shader ) ) m.shader destroyElemFixed();
    if ( isdefined( m.scroller ) ) m.scroller destroyElemFixed();
    if ( isdefined( m.panel ) ) m.panel destroyElemFixed();
    if ( isdefined( m.row_bar ) ) m.row_bar destroyElemFixed();
    if ( isdefined( m.version ) ) m.version destroyElemFixed();
    m.rows = [];
    m.value = [];
    m.main = [];
    m.option = undefined;
    m.back = undefined;
    if ( isdefined( b.session ) && b.session == m ) b.session = undefined;
    if ( !menu_owner_connected( b ) ) return;
    if ( !maps\mp\bots\_bot_lobby::lobby_bot( actor ) )
    {
        if ( isdefined( m.is_lua ) && m.is_lua ) actor setclientdvar( "bw_ig_open", "0" );
        else actor setclientdvar( "bw_menu_open", "0" );
    }
    if ( isdefined( actor.bot_menu_freeze ) && actor.bot_menu_freeze == m )
    {
        actor.bot_menu_freeze = undefined;
        actor freezecontrols( !gameflag( "prematch_done" ) || level.gameended );
    }
    if ( isdefined( actor.bot_menu_blur ) && actor.bot_menu_blur == m )
    {
        actor.bot_menu_blur = undefined;
        actor menu_blur( "0", "2" );
    }
    if ( isdefined( m.is_lua ) && m.is_lua && isdefined( level.bots_nm_hold ) &&
         isdefined( level.bots_nm_phase ) && level.bots_nm_phase == "settings" )
    {
        level.bots_nm_phase = "peek";
        level.bots_nm_reopen_req = true;
    }
}

menu_request_roster( kind, count, personality )
{
    if ( !self menu_callback_live() ) return;
    b = self.bot_menu_dispatch.session.binding;
    requests = maps\mp\bots\_bot_lobby::lobby_manual( self, b.connection, kind, count, personality );
    for ( n = 0; n < requests.size; n++ ) b.requests[ b.requests.size ] = requests[ n ];
    self iprintln( "Requested " + requests.size + " bot " + kind + " operation(s)." );
}

menu_receipts( b )
{
    if ( !menu_binding_live( b ) || b.actor != self ) return;
    pending = [];
    for ( n = 0; n < b.requests.size; n++ )
    {
        request = b.requests[ n ];
        if ( isdefined( request.receipt ) )
            self iprintln( "Bot " + request.kind + " #" + request.serial + ": " + request.receipt.status );
        else pending[ pending.size ] = request;
    }
    b.requests = pending;
}

/*
    Lua in-game Bot Menu bridge (bots_ingame.lua via bwded.dll bw_ig_open -> openmenu bots_ingame).
    Works over killcams, captures mouse cleanly, consumes 0 HUD slots & 0 localized-string slots,
    reuses 100% of addOptions() handlers & menu_step_row(), and falls back to the legacy GSC HUD
    menu after 1.2 s if the client does not ack bwig_ready (remote / non-bwded clients).
*/
menu_ig_can_lua()
{
    if ( maps\mp\bots\_bot_lobby::lobby_bot( self ) ) return false;
    if ( getdvar( "bw_ded_nonce" ) == "" ) return false;
    if ( isdefined( level.gameended ) && level.gameended && !isdefined( level.bots_nm_hold ) ) return false;
    return true;
}

menu_game_end_cleanup( domain )
{
    level waittill( "game_ended" );
    if ( !isdefined( level.players ) ) return;
    for ( n = 0; n < level.players.size; n++ )
    {
        p = level.players[ n ];
        if ( !isdefined( p ) || maps\mp\bots\_bot_lobby::lobby_bot( p ) ) continue;
        if ( isdefined( p.bot_menu_binding ) && isdefined( p.bot_menu_binding.session ) )
            menu_close( p.bot_menu_binding.session );
        p setclientdvars( "bw_ig_open", "0", "bw_menu_open", "0" );
    }
}

menu_ig_page_id( tab_idx )
{
    if ( tab_idx == 0 ) return "man_bots";
    if ( tab_idx == 1 ) return "man_team";
    if ( tab_idx == 2 ) return "man_loadout";
    if ( tab_idx == 3 ) return "man_streaks";
    if ( tab_idx == 4 ) return "man_persona";
    if ( tab_idx == 5 ) return "man_living";
    if ( tab_idx == 6 ) return "man_senses";
    if ( tab_idx == 7 && maps\mp\bots\_bot_nextmatch::nm_shown() ) return "nextmatch";
    if ( tab_idx == 8 ) return "quick";
    if ( tab_idx == 9 ) return "presets";
    return "quick";
}

menu_ig_quick_target( idx )
{
    qt = spawnstruct();
    if ( idx == 0 ) { qt.page = "man_bots"; qt.row = 1; return qt; }
    if ( idx == 1 ) { qt.page = "man_team"; qt.row = 6; return qt; }
    if ( idx == 2 ) { qt.page = "man_team"; qt.row = 7; return qt; }
    if ( idx == 3 ) { qt.page = "man_persona"; qt.row = 2; return qt; }
    if ( idx == 4 ) { qt.page = "man_persona"; qt.row = 0; return qt; }
    if ( idx == 5 ) { qt.page = "man_living"; qt.row = 0; return qt; }
    if ( idx == 6 ) { qt.page = "man_living"; qt.row = 8; return qt; }
    if ( idx == 7 ) { qt.page = "man_loadout"; qt.row = 10; return qt; }
    if ( idx == 8 ) { qt.page = "man_streaks"; qt.row = 5; return qt; }
    if ( idx == 9 ) { qt.page = "man_persona"; qt.row = 6; return qt; }
    if ( idx == 10 ) { qt.page = "man_senses"; qt.row = 1; return qt; }
    if ( idx == 11 ) { qt.page = "man_living"; qt.row = 13; return qt; }
    return undefined;
}

menu_ig_apply_preset( pid )
{
    old_fill = getdvarint( "bots_manage_fill" );
    label = "";
    if ( pid == 0 )
    {
        label = "Classic Casual";
        setdvar( "bots_manage_fill", 12 );
        setdvar( "bots_manage_fill_mode", 0 );
        setdvar( "bots_skill", "casual" );
        setdvar( "bots_skill_own_team", "same" );
        setdvar( "bots_brain_chemistry", 0 );
        setdvar( "bots_nade_tempo", 1 );
        setdvar( "bots_play_nade", 1 );
        setdvar( "bots_personality", 1 );
        setdvar( "bots_banter", 1 );
        setdvar( "bots_main_chat", "1.0" );
        setdvar( "bots_living_rework", 1 );
        setdvar( "bots_antics", 1 );
        setdvar( "bots_antics_tbag", 1 );
        setdvar( "bots_buddy_pairs", 1 );
        setdvar( "bots_buddy_human", 1 );
        setdvar( "bots_route_spread", 50 );
        setdvar( "bots_hearing_v2", 1 );
        setdvar( "bots_quiet_approach", 1 );
        setdvar( "bots_prone_use", 2 );
        setdvar( "bots_jumpshot_use", 2 );
        setdvar( "bots_crouch_weave", 2 );
        setdvar( "bots_hold_patience", 2 );
        setdvar( "bots_pre_ads_move", 2 );
        setdvar( "bots_sky_shadow", 1 );
        setdvar( "bots_sky_guns", 2 );
        setdvar( "bots_loadout_riot_shields", 1 );
        setdvar( "bots_loadout_offensive_launchers", 1 );
        setdvar( "bots_loadout_weapon_tubes", 1 );
        setdvar( "bots_launcher_tempo", 2 );
        setdvar( "bots_mine_tempo", 2 );
        setdvar( "bots_loadout_deathstreaks", 1 );
    }
    else if ( pid == 1 )
    {
        label = "Sweaty Lobby";
        setdvar( "bots_manage_fill", 12 );
        setdvar( "bots_manage_fill_mode", 0 );
        setdvar( "bots_skill", "legend" );
        setdvar( "bots_skill_own_team", "same" );
        setdvar( "bots_brain_chemistry", 1 );
        setdvar( "bots_nade_tempo", 1 );
        setdvar( "bots_play_nade", 1 );
        setdvar( "bots_personality", 1 );
        setdvar( "bots_banter", 1 );
        setdvar( "bots_main_chat", "0.5" );
        setdvar( "bots_living_rework", 1 );
        setdvar( "bots_antics", 1 );
        setdvar( "bots_antics_tbag", 1 );
        setdvar( "bots_buddy_pairs", 1 );
        setdvar( "bots_route_spread", 50 );
        setdvar( "bots_hearing_v2", 1 );
        setdvar( "bots_quiet_approach", 1 );
        setdvar( "bots_prone_use", 2 );
        setdvar( "bots_jumpshot_use", 3 );
        setdvar( "bots_crouch_weave", 3 );
        setdvar( "bots_hold_patience", 1 );
        setdvar( "bots_pre_ads_move", 1 );
        setdvar( "bots_senses_steps_level", 75 );
        setdvar( "bots_sky_shadow", 1 );
        setdvar( "bots_sky_guns", 2 );
        setdvar( "bots_ks_aa_share", 50 );
        setdvar( "bots_loadout_riot_shields", 0 );
        setdvar( "bots_loadout_offensive_launchers", 0 );
        setdvar( "bots_loadout_weapon_tubes", 0 );
        setdvar( "bots_launcher_tempo", 0 );
        setdvar( "bots_mine_tempo", 1 );
        setdvar( "bots_loadout_deathstreaks", 0 );
        setdvar( "bots_class_change", 1 );
    }
    else if ( pid == 2 )
    {
        label = "Pure Chaos";
        setdvar( "bots_manage_fill", 18 );
        setdvar( "bots_manage_fill_mode", 0 );
        setdvar( "bots_skill", "mixed" );
        setdvar( "bots_skill_own_team", "same" );
        setdvar( "bots_brain_chemistry", 3 );
        setdvar( "bots_nade_tempo", 2 );
        setdvar( "bots_play_nade", 1 );
        setdvar( "bots_personality", 1 );
        setdvar( "bots_banter", 1 );
        setdvar( "bots_main_chat", "2.0" );
        setdvar( "bots_banter_reply_chance", 100 );
        setdvar( "bots_banter_crossfire_chance", 40 );
        setdvar( "bots_living_rework", 1 );
        setdvar( "bots_antics", 1 );
        setdvar( "bots_antics_tbag", 1 );
        setdvar( "bots_antics_grudge_max", 3 );
        setdvar( "bots_social_hunt", 1 );
        setdvar( "bots_social_hunt_bots", 3 );
        setdvar( "bots_route_spread", 80 );
        setdvar( "bots_prone_use", 2 );
        setdvar( "bots_jumpshot_use", 3 );
        setdvar( "bots_crouch_weave", 2 );
        setdvar( "bots_hold_patience", 0 );
        setdvar( "bots_pre_ads_move", 1 );
        setdvar( "bots_play_killstreak", 1 );
        setdvar( "bots_rides", 1 );
        setdvar( "bots_loadout_riot_shields", 1 );
        setdvar( "bots_loadout_offensive_launchers", 1 );
        setdvar( "bots_loadout_weapon_tubes", 1 );
        setdvar( "bots_launcher_tempo", 3 );
        setdvar( "bots_mine_tempo", 3 );
        setdvar( "bots_loadout_deathstreaks", 1 );
    }
    else if ( pid == 3 )
    {
        label = "Tactical";
        setdvar( "bots_manage_fill", 12 );
        setdvar( "bots_manage_fill_mode", 0 );
        setdvar( "bots_skill", "veteran" );
        setdvar( "bots_skill_own_team", "same" );
        setdvar( "bots_brain_chemistry", 2 );
        setdvar( "bots_nade_tempo", 1 );
        setdvar( "bots_play_nade", 1 );
        setdvar( "bots_personality", 1 );
        setdvar( "bots_banter", 0 );
        setdvar( "bots_living_rework", 1 );
        setdvar( "bots_antics", 0 );
        setdvar( "bots_antics_tbag", 0 );
        setdvar( "bots_buddy_pairs", 1 );
        setdvar( "bots_buddy_human", 1 );
        setdvar( "bots_route_spread", 50 );
        setdvar( "bots_hearing_v2", 1 );
        setdvar( "bots_quiet_approach", 1 );
        setdvar( "bots_prone_use", 3 );
        setdvar( "bots_jumpshot_use", 1 );
        setdvar( "bots_crouch_weave", 2 );
        setdvar( "bots_hold_patience", 3 );
        setdvar( "bots_pre_ads_move", 3 );
        setdvar( "bots_senses_steps_level", 75 );
        setdvar( "bots_sky_shadow", 1 );
        setdvar( "bots_sky_guns", 2 );
        setdvar( "bots_loadout_riot_shields", 0 );
        setdvar( "bots_loadout_weapon_tubes", 0 );
        setdvar( "bots_launcher_tempo", 1 );
        setdvar( "bots_mine_tempo", 2 );
        setdvar( "bots_loadout_deathstreaks", 0 );
        setdvar( "bots_loadout_stealth_perks", 1 );
        setdvar( "bots_class_change", 1 );
    }
    else
    {
        return "";
    }
    maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();
    if ( getdvarint( "bots_manage_fill" ) < old_fill )
        maps\mp\bots\_bot_nextmatch::nm_set( "trim", "1" );
    return label;
}

menu_ig_open( b )
{
    if ( !menu_binding_live( b ) || b.actor != self ) return undefined;
    if ( isdefined( b.session ) ) menu_close( b.session );
    m = spawnstruct();
    m.binding = b;
    m.ended = false;
    m.is_lua = true;
    m.lua_ready = false;
    m.lua_open_t = gettime();
    m.lua_next_sync = 0;
    m.lua_sent = [];
    m.lua_msg = "";
    m.tab_idx = b.ig_last_tab;
    if ( m.tab_idx < 0 || m.tab_idx > 9 || ( m.tab_idx == 7 && ( !maps\mp\bots\_bot_nextmatch::nm_shown() || isdefined( level.bots_nm_hold ) ) ) )
        m.tab_idx = 8;
    m.page = menu_ig_page_id( m.tab_idx );
    m.cursor = [];
    m.cursor[ "Main" ] = 0;
    m.main = [];
    m.rows = [];
    m.value = [];
    m.view = 1;
    m.dirty = true;
    b.session = m;
    self.bots_nm_sure = undefined;
    b.ig_open_gen++;
    self menu_rebuild( m );
    self menu_ig_push_state( m, true );
    self setclientdvar( "bw_ig_open", "" + b.ig_open_gen );
    return m;
}

menu_ig_tick( b, m, now )
{
    if ( !menu_session_live( m ) ) return;
    if ( isdefined( level.gameended ) && level.gameended && !isdefined( level.bots_nm_hold ) )
    {
        menu_close( m );
        return;
    }
    if ( !m.lua_ready && now - m.lua_open_t >= 1200 )
    {
        menu_close( m );
        self menu_open( b );
        return;
    }
    if ( m.dirty || now >= m.lua_next_sync )
    {
        self menu_rebuild( m );
        self menu_ig_push_state( m, false );
        m.lua_next_sync = now + 1000;
    }
}

menu_ig_header_text()
{
    skill = maps\mp\bots\_bot_difficulty::diff_label( getdvar( "bots_skill" ) );
    if ( isdefined( level.bots_nm_hold ) && isdefined( level.bots_nm_hold_end ) )
    {
        secs_left = int( ( level.bots_nm_hold_end - gettime() + 999 ) / 1000 );
        if ( secs_left < 0 ) secs_left = 0;
        return "Lobby in " + secs_left + "s  |  Target: " + getdvarint( "bots_manage_fill" ) + "  |  Skill: " + skill;
    }
    allies = 0;
    axis = 0;
    total = 0;
    bots = getBotArray();
    for ( i = 0; i < bots.size; i++ )
    {
        p = bots[ i ];
        if ( !isdefined( p ) ) continue;
        total++;
        if ( isdefined( p.pers ) && isdefined( p.pers[ "team" ] ) )
        {
            if ( p.pers[ "team" ] == "allies" ) allies++;
            else if ( p.pers[ "team" ] == "axis" ) axis++;
        }
    }
    return "Bots: " + total + " (" + allies + " Allies / " + axis + " Axis)  |  Skill: " + skill;
}

menu_ig_push_if_dirty( m, key, val )
{
    sval = "" + val;
    if ( isdefined( m.lua_sent[ key ] ) && m.lua_sent[ key ] == sval ) return;
    m.lua_sent[ key ] = sval;
    self setclientdvar( key, sval );
}

menu_ig_push_state( m, force )
{
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    if ( force ) m.lua_sent = [];
    nm_flag = "0";
    if ( maps\mp\bots\_bot_nextmatch::nm_shown() && !isdefined( level.bots_nm_hold ) ) nm_flag = "1";
    self menu_ig_push_if_dirty( m, "bw_ig_tab", "" + m.tab_idx );
    self menu_ig_push_if_dirty( m, "bw_ig_nm", nm_flag );
    self menu_ig_push_if_dirty( m, "bw_ig_hdr", self menu_ig_header_text() );
    self menu_ig_push_if_dirty( m, "bw_ig_msg", m.lua_msg );
    self menu_ig_push_if_dirty( m, "bw_ig_fill", "" + getdvarint( "bots_manage_fill" ) );
    self menu_ig_push_if_dirty( m, "bw_ig_fmode", "" + getdvarint( "bots_manage_fill_mode" ) );

    page = m.page;
    if ( page == "nextmatch" )
    {
        sure = "ready";
        if ( isdefined( self.bots_nm_sure ) && gettime() - self.bots_nm_sure < 4000 ) sure = "confirm";
        queued = "idle";
        if ( maps\mp\bots\_bot_nextmatch::nm_get( "when" ) == "after" ) queued = "queued";
        lob = "0";
        if ( !isdefined( level.bots_nm_hold ) && getdvar( "bw_ded_nonce" ) != "" ) lob = "1";
        self menu_ig_push_if_dirty( m, "bw_ig_v0", maps\mp\bots\_bot_nextmatch::nm_picked_map_label() );
        self menu_ig_push_if_dirty( m, "bw_ig_v1", maps\mp\bots\_bot_nextmatch::nm_picked_mode_label() );
        self menu_ig_push_if_dirty( m, "bw_ig_v2", sure );
        self menu_ig_push_if_dirty( m, "bw_ig_v3", queued );
        self menu_ig_push_if_dirty( m, "bw_ig_v4", lob );
        self menu_ig_push_if_dirty( m, "bw_ig_v5", maps\mp\bots\_bot_nextmatch::nm_cur_map_label() );
        self menu_ig_push_if_dirty( m, "bw_ig_v6", maps\mp\bots\_bot_nextmatch::nm_picked_map_id() );
        self menu_ig_push_if_dirty( m, "bw_ig_v7", maps\mp\bots\_bot_nextmatch::nm_picked_mode_id() );
        self menu_ig_push_if_dirty( m, "bw_ig_v8", getdvar( "mapname" ) );
        for ( r = 9; r < 16; r++ )
            self menu_ig_push_if_dirty( m, "bw_ig_v" + r, "" );
        return;
    }

    if ( page == "quick" )
    {
        for ( r = 0; r < 16; r++ )
        {
            v = "";
            qt = menu_ig_quick_target( r );
            if ( isdefined( qt ) && isdefined( m.option[ "Value" ] ) &&
                 isdefined( m.option[ "Value" ][ qt.page ] ) &&
                 isdefined( m.option[ "Value" ][ qt.page ][ qt.row ] ) )
            {
                v = "" + m.option[ "Value" ][ qt.page ][ qt.row ];
            }
            self menu_ig_push_if_dirty( m, "bw_ig_v" + r, v );
        }
        return;
    }

    if ( page == "presets" )
    {
        for ( r = 0; r < 16; r++ )
            self menu_ig_push_if_dirty( m, "bw_ig_v" + r, "" );
        return;
    }

    for ( r = 0; r < 16; r++ )
    {
        v = "";
        if ( isdefined( m.option[ "Value" ] ) && isdefined( m.option[ "Value" ][ page ] ) &&
             isdefined( m.option[ "Value" ][ page ][ r ] ) )
        {
            v = "" + m.option[ "Value" ][ page ][ r ];
        }
        self menu_ig_push_if_dirty( m, "bw_ig_v" + r, v );
    }
}

menu_ig_run_page_row( m, page, row, step )
{
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    if ( !isdefined( m.option[ "Function" ] ) || !isdefined( m.option[ "Function" ][ page ] ) ) return;
    fn = m.option[ "Function" ][ page ][ row ];
    if ( !isdefined( fn ) ) return;
    d = spawnstruct();
    d.session = m;
    d.connection = m.binding.connection;
    d.page = page;
    d.view = m.view;
    d.row = row;
    d.function = fn;
    self.bot_menu_dispatch = d;
    if ( step < 0 )
        self menu_step_row( fn, m.option[ "Arg1" ][ page ][ row ], m.option[ "Arg2" ][ page ][ row ], -1 );
    else
        self [[ fn ]]( m.option[ "Arg1" ][ page ][ row ], m.option[ "Arg2" ][ page ][ row ] );
    if ( isdefined( self.bot_menu_dispatch ) && self.bot_menu_dispatch == d ) self.bot_menu_dispatch = undefined;
    m.dirty = true;
}

menu_ig_run_row( m, row, step )
{
    if ( !menu_session_live( m ) || m.binding.actor != self ) return;
    if ( m.page == "quick" )
    {
        qt = menu_ig_quick_target( row );
        if ( !isdefined( qt ) ) return;
        self menu_ig_run_page_row( m, qt.page, qt.row, step );
        return;
    }
    self menu_ig_run_page_row( m, m.page, row, step );
}

menu_ig_watch( b )
{
    b endon( "ended" );
    self endon( "disconnect" );
    if ( !menu_binding_live( b ) ) return;
    for ( ;; )
    {
        self waittill( "menuresponse", menu, resp );
        if ( !menu_binding_live( b ) ) return;
        if ( !isdefined( resp ) || !issubstr( resp, "bwig_" ) ) continue;
        m = b.session;
        if ( !menu_session_live( m ) || !isdefined( m.is_lua ) || !m.is_lua ) continue;

        if ( resp == "bwig_ready" )
        {
            m.lua_ready = true;
            self menu_rebuild( m );
            self menu_ig_push_state( m, true );
        }
        else if ( resp == "bwig_close" )
        {
            menu_close( m );
        }
        else if ( issubstr( resp, "bwig_tab_" ) && resp.size > 9 )
        {
            t = int( getsubstr( resp, 9 ) );
            if ( t >= 0 && t <= 9 )
            {
                if ( t == 7 && ( !maps\mp\bots\_bot_nextmatch::nm_shown() || isdefined( level.bots_nm_hold ) ) ) continue;
                m.tab_idx = t;
                b.ig_last_tab = t;
                m.page = menu_ig_page_id( t );
                m.lua_msg = "";
                self menu_rebuild( m );
                self menu_ig_push_state( m, true );
            }
        }
        else if ( issubstr( resp, "bwig_preset_" ) && resp.size > 12 )
        {
            pid = int( getsubstr( resp, 12 ) );
            pname = menu_ig_apply_preset( pid );
            if ( pname != "" )
            {
                m.lua_msg = "Applied preset: " + pname;
                self menu_rebuild( m );
                self menu_ig_push_state( m, false );
            }
        }
        else if ( issubstr( resp, "bwig_act_" ) && resp.size > 9 )
        {
            r = int( getsubstr( resp, 9 ) );
            if ( r >= 0 && r < 16 )
            {
                if ( isdefined( level.bots_nm_hold ) &&
                     ( ( m.page == "man_bots" && r == 9 ) || ( m.page == "man_persona" && ( r == 13 || r == 14 ) ) ) )
                {
                    m.lua_msg = "Available in-match";
                    self menu_ig_push_state( m, false );
                    continue;
                }
                self menu_ig_run_row( m, r, 1 );
                m.lua_msg = "Updated setting";
                if ( menu_session_live( m ) )
                {
                    self menu_rebuild( m );
                    self menu_ig_push_state( m, false );
                }
            }
        }
        else if ( issubstr( resp, "bwig_dec_" ) && resp.size > 9 )
        {
            r = int( getsubstr( resp, 9 ) );
            if ( r >= 0 && r < 16 )
            {
                if ( isdefined( level.bots_nm_hold ) &&
                     ( ( m.page == "man_bots" && r == 9 ) || ( m.page == "man_persona" && ( r == 13 || r == 14 ) ) ) )
                {
                    m.lua_msg = "Available in-match";
                    self menu_ig_push_state( m, false );
                    continue;
                }
                self menu_ig_run_row( m, r, -1 );
                m.lua_msg = "Updated setting";
                if ( menu_session_live( m ) )
                {
                    self menu_rebuild( m );
                    self menu_ig_push_state( m, false );
                }
            }
        }
        else if ( resp == "bwig_fill_inc" )
        {
            _n = menu_clamp_count( getdvarint( "bots_manage_fill" ) + 1 );
            setdvar( "bots_manage_fill", _n );
            m.lua_msg = "Bot target set to " + _n;
            self menu_rebuild( m );
            self menu_ig_push_state( m, false );
        }
        else if ( resp == "bwig_fill_dec" )
        {
            _n = menu_clamp_count( getdvarint( "bots_manage_fill" ) - 1 );
            setdvar( "bots_manage_fill", _n );
            maps\mp\bots\_bot_nextmatch::nm_set( "trim", "1" );
            m.lua_msg = "Bot target set to " + _n;
            self menu_rebuild( m );
            self menu_ig_push_state( m, false );
        }
        else if ( resp == "bwig_quick_kickall" )
        {
            setdvar( "bots_manage_fill", 0 );
            maps\mp\bots\_bot_nextmatch::nm_set( "trim", "1" );
            if ( isdefined( level.bots_nm_hold ) || ( isdefined( level.gameended ) && level.gameended ) )
            {
                m.lua_msg = "Bot target set to 0 for next match";
            }
            else
            {
                requests = maps\mp\bots\_bot_lobby::lobby_manual( self, b.connection, "kick", getBotArray().size, undefined );
                for ( n = 0; n < requests.size; n++ ) b.requests[ b.requests.size ] = requests[ n ];
                m.lua_msg = "Kicking all bots (target set to 0)";
            }
            self menu_rebuild( m );
            self menu_ig_push_state( m, false );
        }
        else if ( resp == "bwig_nm_mprev" )
        {
            m.nm_sure = undefined;
            self.bots_nm_sure = undefined;
            maps\mp\bots\_bot_nextmatch::nm_step_map( -1 );
            m.lua_msg = "Selected map: " + maps\mp\bots\_bot_nextmatch::nm_picked_map_label();
            self menu_ig_push_state( m, false );
        }
        else if ( resp == "bwig_nm_mnext" )
        {
            m.nm_sure = undefined;
            self.bots_nm_sure = undefined;
            maps\mp\bots\_bot_nextmatch::nm_step_map( 1 );
            m.lua_msg = "Selected map: " + maps\mp\bots\_bot_nextmatch::nm_picked_map_label();
            self menu_ig_push_state( m, false );
        }
        else if ( resp == "bwig_nm_gprev" )
        {
            m.nm_sure = undefined;
            self.bots_nm_sure = undefined;
            maps\mp\bots\_bot_nextmatch::nm_step_mode( -1 );
            m.lua_msg = "Selected mode: " + maps\mp\bots\_bot_nextmatch::nm_picked_mode_label();
            self menu_ig_push_state( m, false );
        }
        else if ( resp == "bwig_nm_gnext" )
        {
            m.nm_sure = undefined;
            self.bots_nm_sure = undefined;
            maps\mp\bots\_bot_nextmatch::nm_step_mode( 1 );
            m.lua_msg = "Selected mode: " + maps\mp\bots\_bot_nextmatch::nm_picked_mode_label();
            self menu_ig_push_state( m, false );
        }
        else if ( issubstr( resp, "bwig_nm_map_" ) && resp.size > 12 )
        {
            map_id = getsubstr( resp, 12 );
            idx = maps\mp\bots\_bot_nextmatch::nm_find_map_index( map_id );
            if ( idx >= 0 )
            {
                m.nm_sure = undefined;
                self.bots_nm_sure = undefined;
                maps\mp\bots\_bot_nextmatch::nm_set( "pm", "" + idx );
                m.lua_msg = "Selected map: " + maps\mp\bots\_bot_nextmatch::nm_picked_map_label();
                self menu_ig_push_state( m, false );
            }
        }
        else if ( issubstr( resp, "bwig_nm_mode_" ) && resp.size > 13 )
        {
            mode_id = getsubstr( resp, 13 );
            idx = maps\mp\bots\_bot_nextmatch::nm_find_mode_index( mode_id );
            if ( idx >= 0 )
            {
                m.nm_sure = undefined;
                self.bots_nm_sure = undefined;
                maps\mp\bots\_bot_nextmatch::nm_set( "pg", "" + idx );
                maps\mp\bots\_bot_nextmatch::nm_set( "p1", "" );
                maps\mp\bots\_bot_nextmatch::nm_set( "p2", "" );
                maps\mp\bots\_bot_nextmatch::nm_set( "p3", "" );
                m.lua_msg = "Selected mode: " + maps\mp\bots\_bot_nextmatch::nm_picked_mode_label();
                self menu_ig_push_state( m, false );
            }
        }
        else if ( resp == "bwig_nm_rand" )
        {
            m.nm_sure = undefined;
            self.bots_nm_sure = undefined;
            maps\mp\bots\_bot_nextmatch::nm_pick_random_map();
            m.lua_msg = "Random map: " + maps\mp\bots\_bot_nextmatch::nm_picked_map_label();
            self menu_ig_push_state( m, false );
        }
        else if ( resp == "bwig_nm_now" || resp == "bwig_nm_after" || resp == "bwig_nm_lobby" )
        {
            act = "now";
            if ( resp == "bwig_nm_after" ) act = "after";
            else if ( resp == "bwig_nm_lobby" ) act = "lobby";
            d = spawnstruct();
            d.session = m;
            d.connection = b.connection;
            d.page = m.page;
            d.view = m.view;
            d.row = 0;
            d.function = maps\mp\bots\_bot_nextmatch::nm_press;
            self.bot_menu_dispatch = d;
            self maps\mp\bots\_bot_nextmatch::nm_press( act, 0 );
            if ( isdefined( self.bot_menu_dispatch ) && self.bot_menu_dispatch == d ) self.bot_menu_dispatch = undefined;
            if ( act == "lobby" )
            {
                menu_close( m );
                continue;
            }
            if ( act == "now" )
            {
                if ( isdefined( self.bots_nm_sure ) && gettime() - self.bots_nm_sure < 4000 )
                    m.lua_msg = "Click PLAY NOW again within 4s to confirm";
                else
                    m.lua_msg = "Ending match for next map...";
            }
            else if ( act == "after" )
            {
                if ( maps\mp\bots\_bot_nextmatch::nm_get( "when" ) == "after" ) m.lua_msg = "Queued for after this match";
                else m.lua_msg = "Cleared queued next match";
            }
            else m.lua_msg = "Returning to lobby...";
            if ( menu_session_live( m ) ) self menu_ig_push_state( m, false );
        }
    }
}
