/*
	_bot
	Author: INeedGames
	Date: 05/07/2021
	The entry point and manager of the bots.
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\gametypes\_hud_util;
#include maps\mp\bots\_bot_utility;

/*
	Initiates the whole bot scripts.
*/
init()
{
    level.bw_version = "2.3.0";
    if ( !maps\mp\bots\_bot_config::config_bind( "gate" ) ) return;   // the data tables unreadable: no bots
    if ( !getdvarint( "bots_main" ) ) return;
    if ( !maps\mp\bots\_bot_episode::episode_boot_claim() ) return;
    maps\mp\bots\_bot_config::config_bind( "route" );
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) || !isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
    {
        level thread bot_no_plugin_banner();
        return;
    }
    if ( isdefined( level.bot_builtins[ "botnav_poly_why" ] ) && [[ level.bot_builtins[ "botnav_poly_why" ] ]]() == "not loaded" )
    {
        maps\mp\bots\_bot_nextmatch::init();
        level thread bot_no_navmesh_notice();
        return;
    }
    thread bot_hook_callbacks();
    maps\mp\bots\_bot_config::config_bind( "boot" );
    maps\mp\bots\_bot_config::config_bind( "crates" );
    maps\mp\bots\_bot_config::config_bind( "equipment" );
    maps\mp\bots\_bot_config::config_bind( "final" );
    maps\mp\bots\_bot_bundle::bundle_start();
    if ( getdvar( "bots_running_public_scene" ) == "" ) setdvar( "bots_running_public_scene", 0 );

	if ( !isdefined( game[ "botWarfare" ] ) )
	{
		game[ "botWarfare" ] = true;
		game[ "botWarfareInitTime" ] = gettime();
	}
	
	maps\mp\bots\_bot_episode::ordnance_smoke_init();
	
	level.bots_mingrenadedistance = 256;
	level.bots_mingrenadedistance *= level.bots_mingrenadedistance;
	level.bots_maxgrenadedistance = 1024;
	level.bots_maxgrenadedistance *= level.bots_maxgrenadedistance;
	level.bots_maxknifedistance = 128;
	level.bots_maxknifedistance *= level.bots_maxknifedistance;
	level.bots_goaldistance = 27.5;
	level.bots_goaldistance *= level.bots_goaldistance;
	level.bots_noadsdistance = 200;
	level.bots_noadsdistance *= level.bots_noadsdistance;
	// The median stock shotgun's reach at the calibration's fixed 0.748s
	// engagement budget, under the pellet draw traced in iw5mp.exe (Weapon
	// Lab botcal, engagement_budget).  Times cal.reach it is a shotgun's
	// measured reach in units.
	level.bots_maxshotgundistance = 620;
	level.bots_maxshotgundistance *= level.bots_maxshotgundistance;
	// Akimbo and c4death gated on the shotgun distance, and watchToLook on
	// twice it, before shotguns were recalibrated.  Held where they were.
	level.bots_maxakimbodistance = 500;
	level.bots_maxakimbodistance *= level.bots_maxakimbodistance;
	
	level.smokeradius = 255;

	level.bots = []; // the connected bots, kept by the lobby (lobby_roster_join)

	level.bots_fullautoguns = [];
	level.bots_fullautoguns[ "fmg9" ] = true;
	level.bots_fullautoguns[ "skorpion" ] = true;
	level.bots_fullautoguns[ "mp9" ] = true;
	level.bots_fullautoguns[ "g18" ] = true;
	level.bots_fullautoguns[ "mp5" ] = true;
	level.bots_fullautoguns[ "m9" ] = true;
	level.bots_fullautoguns[ "p90" ] = true;
	level.bots_fullautoguns[ "pp90m1" ] = true;
	level.bots_fullautoguns[ "ump45" ] = true;
	level.bots_fullautoguns[ "mp7" ] = true;
	level.bots_fullautoguns[ "ak47" ] = true;
	level.bots_fullautoguns[ "m4" ] = true;
	level.bots_fullautoguns[ "fad" ] = true;
	level.bots_fullautoguns[ "acr" ] = true;
	level.bots_fullautoguns[ "scar" ] = true;
	level.bots_fullautoguns[ "g36c" ] = true;
	level.bots_fullautoguns[ "cm901" ] = true;
	level.bots_fullautoguns[ "aa12" ] = true;
	level.bots_fullautoguns[ "m60" ] = true;
	level.bots_fullautoguns[ "mk46" ] = true;
	level.bots_fullautoguns[ "pecheneg" ] = true;
	level.bots_fullautoguns[ "sa80" ] = true;
	level.bots_fullautoguns[ "mg36" ] = true;
	
	level.bots_fullautoguns[ "ak74u" ] = true;
	
	level.bots_fullautoguns[ "25mm" ] = true;
	level.bots_fullautoguns[ "40mm" ] = true;
	level.bots_fullautoguns[ "105mm" ] = true;
	level.bots_fullautoguns[ "remote" ] = true;
	
	maps\mp\bots\_bot_personality::init();
	maps\mp\bots\_bot_loadout::bot_counter_init();
	maps\mp\bots\_bot_modes::modes_init();
	maps\mp\bots\_bot_weaponcal::init();
	maps\mp\bots\_bot_nextmatch::init();
	maps\mp\bots\_bot_streaks::init();

	// THE DIFFICULTY TABLE.  Built before anything can read it, every cell
	// registered as a bots_diff_* dvar, and an old config migrated once.
	// diff_think() is what makes those dvars live: see DIFFICULTY.md.
	maps\mp\bots\_bot_difficulty::diff_boot();
	maps\mp\bots\_bot_difficulty::diff_register( 0 );
	maps\mp\bots\_bot_difficulty::diff_announce();
	level thread maps\mp\bots\_bot_difficulty::diff_think();

	level thread fixAirshipAttractor();
	
	maps\mp\bots\_bot_episode::episode_init();
	level thread bot_connect_watch();
	// a care package's capture, for its owner's banter line (stock's own crate mode says it has landed)
	level thread maps\mp\bots\_bot_banter::banter_crate_watch();
	// what each player's minimap shows (pinged by a radar, jammed), surveyed once a second
	maps\mp\bots\_bot_minimap::minimap_init();
	
	level thread handleBots();
	level thread bot_say_watch();
}

bot_no_plugin_banner()
{
	level endon( "game_ended" );
	level waittill( "connected", player );
	wait 3.0;
	for ( i = 0; i < 3; i++ )
	{
		if ( isdefined( level.players ) )
		{
			for ( j = 0; j < level.players.size; j++ )
				if ( isdefined( level.players[ j ] ) )
					level.players[ j ] iprintlnbold( "^1Bot Warfare requires Dedicated Server (Bot-Play) - botnav.dll not loaded" );
		}
		wait 12.0;
	}
}

bot_is_shipped_map( mapname )
{
	if ( !isdefined( mapname ) )
		return false;
	switch ( tolower( mapname ) )
	{
		case "mp_abandon":
		case "mp_afghan":
		case "mp_aground_ss":
		case "mp_alpha":
		case "mp_boardwalk":
		case "mp_boneyard":
		case "mp_bootleg":
		case "mp_bravo":
		case "mp_brecourt":
		case "mp_burn_ss":
		case "mp_carbon":
		case "mp_cement":
		case "mp_checkpoint":
		case "mp_citystreets":
		case "mp_compact":
		case "mp_complex":
		case "mp_convoy":
		case "mp_countdown":
		case "mp_courtyard_ss":
		case "mp_crash":
		case "mp_creek":
		case "mp_crossfire":
		case "mp_crosswalk_ss":
		case "mp_derail":
		case "mp_dome":
		case "mp_estate":
		case "mp_exchange":
		case "mp_farm":
		case "mp_favela":
		case "mp_fuel2":
		case "mp_hardhat":
		case "mp_highrise":
		case "mp_hillside_ss":
		case "mp_interchange":
		case "mp_invasion":
		case "mp_italy":
		case "mp_lambeth":
		case "mp_meteora":
		case "mp_moab":
		case "mp_mogadishu":
		case "mp_morningwood":
		case "mp_nightshift":
		case "mp_nola":
		case "mp_nuked":
		case "mp_overgrown":
		case "mp_overwatch":
		case "mp_paris":
		case "mp_park":
		case "mp_plaza2":
		case "mp_qadeem":
		case "mp_radar":
		case "mp_restrepo_ss":
		case "mp_roughneck":
		case "mp_rust":
		case "mp_seatown":
		case "mp_shipbreaker":
		case "mp_shipment":
		case "mp_six_ss":
		case "mp_storm":
		case "mp_subbase":
		case "mp_terminal_cls":
		case "mp_trailerpark":
		case "mp_underground":
		case "mp_underpass":
		case "mp_vacant":
		case "mp_village":
			return true;
	}
	return false;
}

bot_no_navmesh_notice()
{
	level endon( "game_ended" );
	mapname = getdvar( "mapname" );
	if ( bot_is_shipped_map( mapname ) )
		BotBuiltinPrintConsole( "Bot Warfare: Missing BWR Map Data for " + mapname + "! This map ships pre-baked - open the Bot Warfare menu or Private Match lobby and click Download Map Data (or run bwr-updater.exe)." );
	else
		BotBuiltinPrintConsole( "Bot Warfare: Custom map " + mapname + " has no bot navmesh yet - bots are disabled for this match. Bake it with BWR Map Studio." );
	if ( isdefined( level.players ) )
	{
		for ( i = 0; i < level.players.size; i++ )
		{
			if ( isdefined( level.players[ i ] ) && isplayer( level.players[ i ] ) )
				level.players[ i ] thread bot_no_navmesh_notify_player();
		}
	}
	for ( ;; )
	{
		level waittill( "connected", player );
		if ( isdefined( player ) && isplayer( player ) )
			player thread bot_no_navmesh_notify_player();
	}
}

bot_no_navmesh_notify_player()
{
	self endon( "disconnect" );
	level endon( "game_ended" );
	if ( self is_bot() )
		return;
	if ( isdefined( self.pers ) && isdefined( self.pers[ "bw_no_nav_notified" ] ) )
		return;
	self bot_no_navmesh_wait_spawn();
	wait 1.5;
	if ( !isdefined( self ) )
		return;
	if ( isdefined( self.pers ) )
		self.pers[ "bw_no_nav_notified" ] = true;
	mapname = getdvar( "mapname" );
	if ( bot_is_shipped_map( mapname ) )
	{
		self iprintlnbold( "^1Missing BWR Map Data for " + mapname + "!^7 Open Bot Warfare menu or Private Lobby -> ^3Download Map Data^7." );
		self iprintln( "^1Missing BWR Map Data for " + mapname + "!^7 This map ships pre-baked - open the Bot Warfare menu or Private Match lobby and click ^3Download Map Data^7 (or run bwr-updater.exe)." );
	}
	else
	{
		self iprintlnbold( "^3Custom map " + mapname + " has no bot navmesh yet - bots are disabled for this match." );
		self iprintln( "^3Custom map " + mapname + " has no bot navmesh yet - bots are disabled for this match. Bake it with BWR Map Studio." );
	}
}

bot_no_navmesh_wait_spawn()
{
	self endon( "disconnect" );
	self endon( "spawned_player" );
	level endon( "game_ended" );
	wait 10.0;
}

/*
	Change func pointer to ours, so that we can link the player ref to the rocket
*/


/*
	The airship's attractor fix.
	The game's COMPILED airship script (_escortairdrop createairship: the Osprey gunner and the
	escort airdrop) reads the attractor's strength from level field number 12410. Plutonium runs
	the helicopter script that should write it from a loose SOURCE copy, and source text cannot
	name that field (its name in the compiler's table carries a blank): the loose script writes
	another field that looks the same. So the read is empty, missile_createattractorent refuses,
	the console prints a script error block at every airship on every map, and the airship flies
	with no pull on rockets that are not locked on. Verified by removing it ("The airship's
	attractor error is Plutonium's loose helicopter script writing a field the compiled airship
	cannot see": four airships of four threw and carried no attractor; with the field written,
	four of four carried one and none threw.

	The mend writes that one field, by the form the game's compiler takes as the number itself
	(_id_ and four hex digits: 307A is 12410), with the helicopter script's own value, 1000.
	Only when it is missing: if Plutonium ever writes it, this does nothing. And only once the
	sister field, the range (12411, _id_307B), is there, which the loose script does write under
	its right number: on a map where the helicopter script's start returns early neither exists
	and nothing is written. No stock script is copied or replaced.
*/
fixAirshipAttractor()
{
	for ( i = 0; i < 40; i++ )
	{
		if ( isdefined( level._id_307B ) )
		{
			if ( !isdefined( level._id_307A ) )
			{
				level._id_307A = 1000;
			}
			
			break;
		}
		
		wait 0.05;
	}
}

/*
	Starts the threads for bots.
*/
handleBots()
{
	level maps\mp\bots\_bot_lobby::lobby_run();
}

/*
	The hook callback for when any player becomes damaged.
*/
bot_player_damaged( eInflictor, eAttacker, iDamage, iDFlags, sMeansOfDeath, sWeapon, vPoint, vDir, sHitLoc, timeOffset )
{
	// The presence ring's fight mark (_bot_senses::bot_presence_add): hit by a player of the other side. One field
	// write for every player, including human players, just like the blue dot.
	if ( isdefined( eAttacker ) && isplayer( eAttacker ) && eAttacker != self && ( !level.teambased || !isdefined( eAttacker.team ) || !isdefined( self.team ) || eAttacker.team != self.team ) )
	{
		self.bot_pres_hit_t = gettime();
	}

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
	{
		atk_ent = -1;
		if ( isdefined( eAttacker ) && isplayer( eAttacker ) ) atk_ent = eAttacker getentitynumber();
		dm_mod = "";
		if ( isdefined( sMeansOfDeath ) ) dm_mod = sMeansOfDeath;
		dm_dir = ( 0, 0, 0 );
		if ( isdefined( vDir ) ) dm_dir = vDir;
		dm_w = "";
		if ( isdefined( sWeapon ) ) dm_w = sWeapon;
		// Tactical Utility Play 1: honest on-screen Blast Shield hitmarker flag for explosive/flash/stun hits (zero victim coords).
		hit_bs = 0;
		is_ord = ( dm_mod == "MOD_GRENADE" || dm_mod == "MOD_GRENADE_SPLASH" || dm_mod == "MOD_EXPLOSIVE" ||
		           dm_mod == "MOD_PROJECTILE" || dm_mod == "MOD_PROJECTILE_SPLASH" ||
		           dm_w == "flash_grenade_mp" || dm_w == "concussion_grenade_mp" || dm_w == "emp_grenade_mp" );
		if ( is_ord && isdefined( self.perks ) && ( self maps\mp\_utility::_hasperk( "_specialty_blastshield" ) ||
		                                            self maps\mp\_utility::_hasperk( "specialty_blastshield" ) ||
		                                            self maps\mp\_utility::_hasperk( "specialty_stun_resistance" ) ) )
			hit_bs = 1;
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 103 /* ev_damage_v2 */, self getentitynumber(), atk_ent, iDamage, dm_mod, dm_dir, dm_w, hit_bs );
		if ( maps\mp\bots\_bot_modes::modes_sky_list_on() && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
		{
			self.bot_sky_last_hit_t = gettime();
			self.bot_sky_last_hit_w = dm_w;
			[[ level.bot_builtins[ "botnav_op_v1" ] ]]( 409 /* brain_sky_hit_v1 */, self getentitynumber(), dm_w );
		}
	}

	self maps\mp\bots\_bot_script::human_damage_callout( eInflictor, eAttacker, iDamage, sMeansOfDeath );

	if ( self is_bot() )
	{
		self maps\mp\bots\_bot_internal::bot_hurt_note( eInflictor, eAttacker, iDamage, iDFlags, sMeansOfDeath, sWeapon, vPoint, vDir, sHitLoc, timeOffset );
		self maps\mp\bots\_bot_script::bot_hurt_note( eInflictor, eAttacker, iDamage, iDFlags, sMeansOfDeath, sWeapon, vPoint, vDir, sHitLoc, timeOffset );
	}

	self [[ level.bot_stock_damaged ]]( eInflictor, eAttacker, iDamage, iDFlags, sMeansOfDeath, sWeapon, vPoint, vDir, sHitLoc, timeOffset );

	if ( isdefined( self ) && self is_bot() )
	{
		self maps\mp\bots\_bot_banter::banter_s3_on_damaged( eAttacker, iDamage, sMeansOfDeath, sWeapon );
	}
}

/*
	The hook callback when any player gets killed.
*/
bot_player_killed( eInflictor, eAttacker, iDamage, sMeansOfDeath, sWeapon, vDir, sHitLoc, timeOffset, deathAnimDuration )
{
	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
	{
		katk_ent = -1;
		if ( isdefined( eAttacker ) && isplayer( eAttacker ) ) katk_ent = eAttacker getentitynumber();
		kmod = "";
		if ( isdefined( sMeansOfDeath ) ) kmod = sMeansOfDeath;
		kweap = "";
		if ( isdefined( sWeapon ) ) kweap = sWeapon;
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 104 /* ev_death_v2 */, self getentitynumber(), katk_ent, kmod, kweap );
	}
	maps\mp\bots\_bot_banter::banter_killed( self, eAttacker, sMeansOfDeath, sWeapon );
	maps\mp\bots\_bot_banter::banter_s3_on_killed( self, eAttacker, sMeansOfDeath, sWeapon );

	if ( self is_bot() )
	{
		if ( !( isdefined( self.fauxdead ) && self.fauxdead ) && !self isusingremote() )
		{
			self.pers[ "look" ] = undefined;
		}
		self maps\mp\bots\_bot_internal::bot_death_note( eInflictor, eAttacker, iDamage, sMeansOfDeath, sWeapon, vDir, sHitLoc, timeOffset, deathAnimDuration );
		self maps\mp\bots\_bot_script::bot_death_note( eInflictor, eAttacker, iDamage, sMeansOfDeath, sWeapon, vDir, sHitLoc, timeOffset, deathAnimDuration );
	}

	// Probe only: the class-roles shadow, both ends of the kill (kit_class_shadow returns on its
	// first line unless bots_loadout_debug is on). Threaded, so a fault in it cannot stop this callback.
	self thread maps\mp\bots\_bot_loadout::kit_class_shadow( "death", eAttacker, sWeapon );

	self [[ level.bot_stock_killed ]]( eInflictor, eAttacker, iDamage, sMeansOfDeath, sWeapon, vDir, sHitLoc, timeOffset, deathAnimDuration );
}

/*
	Starts the callbacks.
*/
bot_hook_callbacks()
{
	level waittill( "prematch_over" ); // iw4madmin waits this long for some reason...
	wait 0.05; // so we need to be one frame after it sets up its callbacks.
	level.bot_stock_damaged = level.callbackplayerdamage;
	level.callbackplayerdamage = ::bot_player_damaged;
	
	level.bot_stock_killed = level.callbackplayerkilled;
	level.callbackplayerkilled = ::bot_player_killed;
}

/*
	Thread when any player connects. Starts the threads needed.
*/
bot_connect_watch()
{
    // Register actual roster receivers, including spectators. Only observed
    // playing/alive/native-ready bodies can attach an already-alive episode.
    existing = [];
    if ( isdefined( level.players ) )
        for ( i = 0; i < level.players.size; i++ )
        {
            player = level.players[ i ];
            if ( !isdefined( player ) || !isplayer( player ) ) continue;
            connection = player maps\mp\bots\_bot_episode::episode_connect();
            if ( isdefined( connection ) )
            { entry = spawnstruct(); entry.player = player; entry.connection = connection; existing[ existing.size ] = entry; }
        }
    for ( i = 0; i < existing.size; i++ )
        existing[ i ].player thread bot_player_connected( existing[ i ].connection );
    for ( ;; )
    {
        level waittill( "connected", player );
        connection = player maps\mp\bots\_bot_episode::episode_connect();
        if ( isdefined( connection ) ) player thread bot_player_connected( connection );
    }
}



/*
	Called when a player connects.
*/
bot_player_connected( connection )
{
	self endon( "disconnect" );
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ||
         !isdefined( self.pers ) || connection.boot_started ) return;
    connection.boot_started = true;

	self thread maps\mp\bots\_bot_episode::ordnance_release_watch();
	self thread bot_round_watch();
	
	// who hosts: the lobby's binding (bots_main_firstIsHost, the GUID list), once a connection
	if ( !isdefined( self.pers[ "bot_host" ] ) )
	{
		self thread maps\mp\bots\_bot_lobby::lobby_bind_host();
	}
	
	if ( !self is_bot() )
	{
		self thread maps\mp\bots\_bot_script::bot_s5b_ti_human_watch();
		self maps\mp\bots\_bot_episode::episode_ready( connection );
		return;
	}
	
	// a fast restart keeps pers but a bot's marks are put back on every connect
	maps\mp\bots\_bot_lobby::lobby_mark_bot( self );

	// Once ever per bot, on its first live connection. pers survives a round restart, so
	// pers[ "bots" ] (made by _bot_internal::added) says whether added has run; isBotWarfare
	// cannot, because the lobby marks its own bots with it before they connect.
	if ( !isdefined( self.pers[ "bots" ] ) )
	{
		self bot_added( connection );
	}
	else
	{
		self maps\mp\bots\_bot_identity::identity_sync_scoreboard();
		self thread maps\mp\bots\_bot_identity::identity_sync_after_connect();
	}

	self maps\mp\bots\_bot_internal::bot_internal_connected( connection );
	self thread maps\mp\bots\_bot_script::bot_script_connected( connection );
	maps\mp\bots\_bot_lobby::lobby_roster_join( self );

}

/*
	DEBUG
*/


/*
	When a bot gets added into the game.
*/
bot_added( connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) || connection.added ) return;
    self endon( "disconnect" );
    connection.added = true;
    self maps\mp\bots\_bot_internal::bot_pers_new();
    self maps\mp\bots\_bot_personality::bot_assign_personality();
    self maps\mp\bots\_bot_script::bot_script_added();
}

/*
	Adds a bot to the game.
*/


/*
	The name-argument probe.  Bot names are Plutonium's, handed out from the top
	of storage/iw5/bots.txt inside addtestclient(), and nothing on record says
	whether its IW5 builtin takes a name: the stock GSC never calls it and
	add_bot passes nothing.  If it does, the mod can deal names from its own list
	instead of the file's fixed order, which restarts on every fresh boot.

	Adds ONE bot asking for a name, prints what it got, and kicks it.  Readings:
	  got NameArgProbe         the argument is honoured
	  got <a bots.txt name>    the argument is ignored
	  calling, and no result   the call errored; the script runtime error is
	                           in console.log
	"defined 0" means addtestclient returned nothing (no free slot), which
	answers neither question.

/*
	The old bots_skill 8: a count of bots per level, per team, with whatever
	is left over on level 1.

	**ASSIGNED IN ENTITY-NUMBER ORDER, WHICH STOCK DID NOT DO.**  Stock walked
	level.players, whose order is not stable, so a bot could be "one of the
	two hard ones" on one 1.5-second tick and easy on the next -- the same bot
	changing difficulty every few seconds for the whole match.  Sorting by a
	number that does not move makes a bot's level stable for as long as the
	roster is.
*/
diff_apply_counts( team )
{
	count = maps\mp\bots\_bot_difficulty::diff_count();
	want = maps\mp\bots\_bot_difficulty::diff_mix_spec( team );

	total = 0;

	for ( i = 1; i <= count; i++ )
	{
		total = total + want[ i ];
	}

	if ( total <= 0 )
	{
		return;
	}

	bots = [];

	for ( i = 0; i < level.players.size; i++ )
	{
		player = level.players[ i ];

		if ( !player is_bot() || !isdefined( player.pers[ "team" ] ) )
		{
			continue;
		}

		if ( player.pers[ "team" ] != team )
		{
			continue;
		}

		bots[ bots.size ] = player;
	}

	// Insertion sort on the entity number.  The lobby is at most 18 bots.
	for ( i = 1; i < bots.size; i++ )
	{
		hold = bots[ i ];
		j = i - 1;

		while ( j >= 0 && bots[ j ] getentitynumber() > hold getentitynumber() )
		{
			bots[ j + 1 ] = bots[ j ];
			j--;
		}

		bots[ j + 1 ] = hold;
	}

	// Hardest level first, so "two unfair ones" stays true when the team is
	// smaller than the counts add up to -- which is what stock did with hard
	// before med before the remainder.
	at = 0;

	for ( band = count; band >= 1; band-- )
	{
		for ( n = 0; n < want[ band ] && at < bots.size; n++ )
		{
			bots[ at ] maps\mp\bots\_bot_difficulty::bot_skill_set( "base", band );
			at++;
		}
	}

	for ( ; at < bots.size; at++ )
	{
		bots[ at ] maps\mp\bots\_bot_difficulty::bot_skill_set( "base", 1 );
	}
}

/*
	A server thread for monitoring all bot's difficulty levels for custom server settings.
*/


/*
	Whether the team manager may move this bot now.

	A team change of a living player runs stock menuallies/menuaxis, which suicide it
	(_menus.gsc, only when sessionstate is "playing"). With respawns that costs a death
	and a respawn wait. **In a limited-lives mode it costs the round:** bots moved mid-round
	would die at round start and sit the rest of the round out. So there, under bots_team_lives_hold, only a bot that is not alive moves. A dead
	one has pers[ "lives" ] at 0 already, so the move grants no respawn -- mayspawn refuses
	it until the next round, which it starts on the new team.
*/
teamBots_may_move()
{
	if ( !getdvarint( "bots_team_lives_hold" ) || !getgametypenumlives() )
	{
		return true;
	}

	return !isdefined( self.sessionstate ) || self.sessionstate != "playing";
}

/*
	The teambal probe's per-round state. Level fields die with the round's map_restart;
	teamClassWatch can print before teamBots' first pass, so every reader calls this.
*/
teamBots_probe_init()
{
	if ( !isdefined( level.bots_team_pass ) )
	{
		level.bots_team_pass = 0;
		level.bots_team_dfr = 0;
		level.bots_team_ab = 0;
		level.bots_team_xb = 0;
		level.bots_team_ap = 0;
		level.bots_team_xp = 0;
	}
}

/*
	**The teambal probe** (bots_team_debug). One line per:
	  mv   a move this manager makes, printed BEFORE it (st is the state the move meets)
	  dfr  the first pass of a run of passes that wanted a move and found no bot allowed
	  ext  a bot whose team changed since the last pass and this manager did not do it
	  cw   teamClassWatch sending autoassign because self.team is not a team (to is "u"
	       when it is undefined, as after a round's map_restart before stock restores it)
	  hb   the first pass of each round and every 20th after (30 s)
	tm/to are the team before and after. ab/xb/ap/xp are bots and humans per team from the
	last completed count, dfr the passes held so far, pass the passes this round (1.5 s each).
	Logs who triggered team moves between rounds in limited-lives modes.
*/
teamBots_probe( ev, path, bot, from, to )
{
	if ( !getdvarint( "bots_team_debug" ) )
	{
		return;
	}

	teamBots_probe_init();

	name = "-";
	st = "-";
	sst = "-";

	if ( isdefined( bot ) )
	{
		name = bot_str( bot.name );

		if ( isdefined( bot.sessionstate ) )
		{
			st = bot.sessionstate;
		}

		if ( isdefined( bot.sessionteam ) )
		{
			sst = bot.sessionteam;
		}
	}

	if ( !isdefined( from ) )
	{
		from = "-";
	}

	if ( !isdefined( to ) )
	{
		to = "-";
	}

	// through the shared print, a list of fields: the inline line built about 146 characters as
	// one string, a half word of the script pool every time it ran; the text is unchanged field for field
	ln = [];
	ln[ ln.size ] = "ev " + ev;
	ln[ ln.size ] = " path " + path;
	ln[ ln.size ] = " bot " + name;
	ln[ ln.size ] = " st " + st;
	ln[ ln.size ] = " sst " + sst;
	ln[ ln.size ] = " tm " + from;
	ln[ ln.size ] = " to " + to;
	ln[ ln.size ] = " nl " + getgametypenumlives();
	ln[ ln.size ] = " ab " + level.bots_team_ab;
	ln[ ln.size ] = " xb " + level.bots_team_xb;
	ln[ ln.size ] = " ap " + level.bots_team_ap;
	ln[ ln.size ] = " xp " + level.bots_team_xp;
	ln[ ln.size ] = " dfr " + level.bots_team_dfr;
	ln[ ln.size ] = " pass " + level.bots_team_pass;
	ln[ ln.size ] = " t " + gettime();
	BotPrintFields( "teambal", ln );
}

/*
	A wanted move found no bot it may move (teamBots_may_move). Counted, and printed once
	per run of held passes; the move that ends the run carries the count.
*/
teamBots_note_held( path )
{
	teamBots_probe_init();
	level.bots_team_dfr++;

	if ( level.bots_team_dfr == 1 )
	{
		teamBots_probe( "dfr", path );
	}
}

/*
	Every move this manager makes goes through here, so the probe can tell its own moves
	from anybody else's: pers[ "bots_team_seen" ] is what the last pass saw, and the menu
	functions change pers[ "team" ] before their first wait.
*/
teamBots_do_move( toTeam, path )
{
	teamBots_probe( "mv", path, self, self.pers[ "team" ], toTeam );
	teamBots_probe_init();
	level.bots_team_dfr = 0;

	if ( toTeam == "allies" )
	{
		self thread [[ level.allies ]]();
	}
	else if ( toTeam == "axis" )
	{
		self thread [[ level.axis ]]();
	}
	else
	{
		self thread [[ level.spectator ]]();
	}

	self.pers[ "bots_team_seen" ] = self.pers[ "team" ];
}

/*
	Moves the least-disrupted bot to a team. A bot which is dead or between
	spawns goes first; otherwise the live bot with the smallest current streak
	is chosen. Team changes can clear a class, objective action, and streak, so
	the ordinary first-player-in-the-array choice is needlessly destructive.
	A bot teamBots_may_move refuses is not a candidate at all.
*/


/*
	Loop
*/


/*
	A server thread for monitoring all bot's teams for custom server settings.
*/


/*
	Loops
*/


/*
	A server thread for monitoring all bot's in game. Will add and kick bots according to server settings.
*/


/*
	A thread for ALL players when they fire.
*/
bot_round_watch()
{
	self endon( "disconnect" );
	firedWeapon = undefined;

	// Every round a player fires. Whether he is shooting now is his last round's time against the clock
	// (_bot_minimap::minimap_fires_loud, a second): no flag a thread drops a second later, in the middle of a frame.
	while ( isdefined( self ) )
	{
		self waittill( "weapon_fired", firedWeapon );
		self maps\mp\bots\_bot_banter::banter_weapon_fired( firedWeapon );

		// The time of this player's last ROUND: one weapon_fired a round by construction, so no gun or launcher is
		// blind to it (a clip count misses a one-round launcher's). Read by the re-peek floor's stream test
		// (bots_renotice_stream 1, _bot_reflex::bot_renotice_stream). One field write.
		self.bot_lastround_t = gettime();
		if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
		{
			[[ level.bot_builtins[ "botnav_op_v1" ] ]]( 106 /* eyes_fire_v1 */, self getentitynumber(), -1 );
		}
	}
}

/*
	When a player chats
*/
bot_say_watch()
{
	for ( ;; )
	{
		level waittill( "say", message, player, is_hidden );
		maps\mp\bots\_bot_banter::banter_human_say( message, player );
		
		// Chat-say debug probe: one line per engine "say" notify,
		// bots included, to establish whether bot chat and team chat reach it.
		// Print-only. player is guarded before any field read, and is_hidden is
		// printed raw because what it means is part of the question.
		if ( getdvarint( "bots_chat_debug" ) )
		{
			who = "undef";
			isbot = -1;
			team = "none";
			hid = "u";

			if ( isdefined( player ) && isplayer( player ) )
			{
				isbot = 0;

				if ( isdefined( player.name ) )
				{
					who = player.name;
				}

				if ( player is_bot() )
				{
					isbot = 1;
				}

				if ( isdefined( player.team ) )
				{
					team = player.team;
				}
			}

			if ( isdefined( is_hidden ) )
			{
				hid = "" + is_hidden;
			}

			BotBuiltinPrintConsole( "Bot Warfare chatsay: " + who + " bot " + isbot + " team " + team +
				" hidden " + hid + " text " + bot_str( message ) );
		}
	}
}
