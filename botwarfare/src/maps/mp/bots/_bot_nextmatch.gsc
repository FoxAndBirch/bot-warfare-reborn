/*
	_bot_nextmatch
	The host menu's "Next match" page: the host picks the next map and mode,
	and that mode's time, score and rounds, without leaving the game.
	On a LAN dedicated session (bw_ded_nonce set),
	hooks _gamelogic::checkforpersonalbests via replacefunc to hold at the
	scoreboard with Play again / Play picked next match / Back to lobby and a
	60 s countdown defaulting to Back to lobby.

	THE PACK CARRIES NO LIST.  Which maps there are, what the modes are called,
	which rules a mode has and which numbers the game's own menu offers for each
	are things Weapon Lab's Play locally panel already knows.  Its launcher
	writes them into the session's server.cfg as short settings, one an entry,
	and this file reads them one at a time when the page is drawn.  A table of
	53 maps behind switch statements was drafted first and thrown away: it was
	four thousand bytes of the two million a level load may compile, on the day
	the pack had outgrown them, and settings cost that pool nothing.

	ONE FAMILY OF SETTINGS, ONE STEM.  Every setting of the page is bots_nm_ and
	a short name, and every read and write of one goes through nm_get and nm_set
	below, the only two places the stem stands: a search for it finds them all,
	and tools/dvars.py knows the family by that stem.  The one name written out
	whole is the count, bots_nm_n.

	  WRITTEN BY THE LAB'S LAUNCHER, never by the pack:
	  bots_nm_n          how many maps it listed.  ABSENT OR NOUGHT ON ANY SERVER
	                     THE LAUNCHER DID NOT START: then there is no page and
	                     nothing in this file runs.
	  m<i>               map i: its id, one blank, its name ("mp_dome Dome")
	  g                  how many modes
	  g<i>               mode i: its id, one blank, its name ("dom Domination")
	  r<i>_<r>           rule r of mode i, r from 1 to 3: its key, one blank, the
	                     numbers the game's own menu offers for it with commas
	                     between, one blank, its label
	                     ("timelimit 0,5,10,20,30 Match time").  The rule's setting
	                     is scr_<mode>_<key>.  Absent for a rule the mode has not
	                     or the Lab does not offer.
	  ONE SETTING AN ENTRY AND NO MORE.  A server holds 4,096 settings and ends
	  at the next new name (iw5mp.exe 0x5be740), so an id and its name share
	  one.  nm_tok and nm_after take such a text apart.
	  KEPT BY THIS FILE:
	  pm  pg  p<r>       the pick that is being made: map, mode, a number a rule
	  when               "after" while a pick waits for this match's end
	  s1  s2             the rotation as it stood before a waiting pick
	  cg  c<r>  ck<r>    the pick's mode and rules, carried to the next level
	  hold               optional end-of-match hold timeout in seconds (default 60)
	  sim                headless-lab simulated pick ("again"|"next"|"lobby")

	Never one long setting with everything in it: a long text is the script
	string pool's known danger.  Drawn, the page holds one short text a row.

	THE LOCK.  nm_shown(): the count is there and is not nought, AND net_ip reads
	this PC.  A setting read with no default reads empty where nobody wrote it,
	so a server the launcher did not start shows nothing, not a page of defaults.
	(A script reads "dedicated" as 0 on a dedicated server, so that is no lock:
	job 20261013-pagefacts.)  The lab's own servers are all started on this PC's
	address too (tools/agentlab/parallel.py), so on a lab server the count alone
	decides: a job that sets bots_nm_n gets the page, and no other does.

	WHAT A PRESS DOES.  Nothing to the match being played.  "Play it now" and
	"Play it after this match" write the map into the server's rotation, put the
	rules into the carry settings, and set the mode only in the frame in which
	the level is left: the pack and the game both read g_gametype while a match
	runs.  At the next level's start, if it is the picked mode, the rules are set
	after the game has stamped its own, as the Lab's launcher types them.

	THE MAP.  With an empty rotation line the engine starts the same map again
	whatever its working copy holds, and with a line it takes the copy's first
	map.  So the pick goes into the line
	where the line is empty, and in front of the working copy where it is not.

	Lines for whoever listens, the Lab's launcher and parselog first:
	  Bot Warfare nextmatch: when <now|after|again|hold_next|sim_next> map <id> mode <id> r1 [<>] r2 [<>] r3 [<>]
	  Bot Warfare nextmatch_set: key <setting> was [<>] set [<>]
	  Bot Warfare session_end: stage <start|done|mid> nonce <id> choice <c> host <0|1> hold <s> elapsed <ms> t <ms>
*/

#include maps\mp\bots\_bot_utility;

init()
{
	// Registered at nought, so that a server whose launcher wrote no list reads no list.
	if ( getdvar( "bots_nm_n" ) == "" )
	{
		setdvar( "bots_nm_n", 0 );
	}

	if ( getdvar( "bots_nextmatch_debug" ) == "" )
	{
		setdvar( "bots_nextmatch_debug", 0 );
	}

	// Ensure match-start wait dvars exist even on no-navmesh maps where config_bind("boot") is skipped.
	if ( getdvar( "bots_wait_human_start" ) == "" )
	{
		setdvar( "bots_wait_human_start", -1 );
	}

	if ( getdvar( "bots_wait_human_timeout" ) == "" )
	{
		setdvar( "bots_wait_human_timeout", 0 );
	}

	if ( getdvar( "bots_match_start_time" ) == "" )
	{
		setdvar( "bots_match_start_time", -1 );
	}

	// Suppress stock IW5 After Action Report auto-popup (ui_opensummary 1 at _gamelogic.gsc:2004)
	// on match end / return to lobby.
	level thread nm_clear_summary_watch();

	// Arm wait-for-human prematch hook when wait-for-human is active OR a custom match-start countdown is set.
	if ( nm_wait_human_active() || ( getdvar( "bots_match_start_time" ) != "" && getdvar( "bots_match_start_time" ) != "-1" ) )
	{
		level.bots_nm_prematch = ::nm_prematch_period;
		level thread nm_spectator_watch();
	}

	// Arm end-of-match hold ONLY on a bwded session or when the S4 hold probe is explicitly enabled.
	// Note: never call precachemenu("bots_nextmatch") here -- stock PC MP already fills all 32/32
	// CS_SCRIPT_MENUS slots (0xbec..0xc0b); bwded.dll opens bots_nextmatch.lua directly via bw_nm_open.
	if ( nm_ded_active() )
	{
		level.bots_nm_endgame_hold = ::nm_endgame_hold;
		level thread nm_intermission_guard();
	}

	if ( !nm_shown() )
	{
		return;
	}

	level thread nm_level();
}

nm_ded_active()
{
	return ( getdvar( "bw_ded_nonce" ) != "" || getdvarint( "bots_nextmatch_debug" ) > 0 );
}

nm_wait_human_active()
{
	wait_dvar = getdvar( "bots_wait_human_start" );
	if ( wait_dvar == "0" )
	{
		return false;
	}
	if ( wait_dvar == "1" )
	{
		return true;
	}
	return ( getdvar( "bw_ded_nonce" ) != "" && getdvarint( "bots_nextmatch_debug" ) <= 0 );
}

nm_spectator_watch()
{
	level endon( "game_ended" );

	if ( isdefined( level.players ) )
	{
		for ( i = 0; i < level.players.size; i++ )
		{
			p = level.players[ i ];
			if ( isdefined( p ) && isplayer( p ) && !p is_bot() )
			{
				p thread nm_human_spectator_listen();
				p thread nm_human_spawn_clear_spec();
			}
		}
	}

	for ( ;; )
	{
		level waittill( "connected", p );
		if ( isdefined( p ) && isplayer( p ) && !p is_bot() )
		{
			p thread nm_human_spectator_listen();
			p thread nm_human_spawn_clear_spec();
		}
	}
}

nm_human_spectator_listen()
{
	self endon( "disconnect" );
	level endon( "game_ended" );

	if ( isdefined( self.bw_spec_listen ) )
	{
		return;
	}
	self.bw_spec_listen = true;

	for ( ;; )
	{
		self waittill( "menuresponse", menu, resp );
		if ( !isdefined( menu ) || !isdefined( resp ) || !isdefined( self.pers ) )
		{
			continue;
		}
		if ( isdefined( game[ "menu_team" ] ) && menu == game[ "menu_team" ] )
		{
			if ( resp == "spectator" )
			{
				self.pers[ "bw_chose_spectator" ] = true;
			}
			else if ( resp == "allies" || resp == "axis" || resp == "autoassign" )
			{
				self.pers[ "bw_chose_spectator" ] = undefined;
			}
		}
	}
}

nm_human_spawn_clear_spec()
{
	self endon( "disconnect" );
	level endon( "game_ended" );

	if ( isdefined( self.bw_spec_spawn_clear ) )
	{
		return;
	}
	self.bw_spec_spawn_clear = true;

	for ( ;; )
	{
		self waittill( "spawned_player" );
		if ( isdefined( self.pers ) )
		{
			self.pers[ "bw_chose_spectator" ] = undefined;
		}
	}
}

nm_human_ready()
{
	if ( !isdefined( level.players ) )
	{
		return false;
	}

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];
		if ( !isdefined( p ) || !isplayer( p ) || p is_bot() )
		{
			continue;
		}
		if ( isdefined( p.hasspawned ) && p.hasspawned )
		{
			return true;
		}
		if ( isdefined( p.pers ) && isdefined( p.pers[ "bw_chose_spectator" ] ) && p.pers[ "bw_chose_spectator" ] )
		{
			return true;
		}
	}

	return false;
}

nm_destroy_elem_on_game_end( elem )
{
	level endon( "bw_prematch_wait_done" );
	level waittill( "game_ended" );
	if ( isdefined( elem ) )
	{
		elem maps\mp\gametypes\_hud_util::destroyelem();
	}
}

nm_log_prematch( stage, detail )
{
	line = "Bot Warfare prematch: stage=" + stage;
	if ( isdefined( detail ) && detail != "" )
	{
		line += " " + detail;
	}
	line += " t=" + gettime();
	println( line );
	logprint( line + "\n" );
}

/*
	Replaces _gamelogic::prematchperiod() via bwded_hold.gsc::main() on LAN dedicated sessions
	(or explicit bots_wait_human_start 1). Holds prematch until a human has loaded and spawned
	(team + class picked, or auto-spawned in infect/gun/oic/jugg/round 2+) or explicitly
	clicked Spectator, then runs a crisp stock match_starting_in countdown across all modes.
*/
nm_prematch_period()
{
	level endon( "game_ended" );

	active = nm_wait_human_active();
	ready = nm_human_ready();
	if ( active && !ready )
	{
		visionsetnaked( "mpIntro", 0 );
		wait_txt = maps\mp\gametypes\_hud_util::createserverfontstring( "objective", 1.5 );
		wait_txt maps\mp\gametypes\_hud_util::setpoint( "CENTER", "CENTER", 0, -40 );
		wait_txt.sort = 1001;
		wait_txt.foreground = 0;
		wait_txt.hidewheninmenu = 1;
		wait_txt settext( game[ "strings" ][ "waiting_for_players" ] );
		level thread nm_destroy_elem_on_game_end( wait_txt );

		timeout_s = getdvarint( "bots_wait_human_timeout" );
		wait_start_t = gettime();
		deadline = 0;
		if ( timeout_s > 0 )
		{
			deadline = wait_start_t + timeout_s * 1000;
		}

		nm_log_prematch( "wait_start", "timeout=" + timeout_s + " ready=0" );

		wait_reason = "human_ready";
		while ( !level.gameended && !nm_human_ready() )
		{
			if ( deadline > 0 && gettime() >= deadline )
			{
				wait_reason = "timeout";
				break;
			}
			wait 0.1;
		}
		if ( level.gameended )
		{
			wait_reason = "game_ended";
		}

		nm_log_prematch( "wait_end", "reason=" + wait_reason + " elapsed=" + ( gettime() - wait_start_t ) );

		level notify( "bw_prematch_wait_done" );
		if ( isdefined( wait_txt ) )
		{
			wait_txt maps\mp\gametypes\_hud_util::destroyelem();
		}
		if ( level.gameended )
		{
			visionsetnaked( "", 0 );
			return;
		}
	}
	else
	{
		nm_log_prematch( "wait_skip", "active=" + active + " ready=" + ready );
	}

	cfg_s = getdvar( "bots_match_start_time" );
	if ( cfg_s != "" && cfg_s != "-1" )
	{
		start_secs = int( cfg_s );
	}
	else
	{
		start_secs = 5;
		if ( isdefined( level.prematchperiodend ) && level.prematchperiodend > 0 )
		{
			start_secs = int( level.prematchperiodend );
		}
	}

	// Stock matchstarttimer() requires >= 2 to run the numeric countdown loop.
	if ( start_secs > 0 && start_secs < 2 )
	{
		start_secs = 2;
	}

	nm_log_prematch( "countdown", "secs=" + start_secs );

	if ( start_secs >= 2 )
	{
		maps\mp\gametypes\_gamelogic::matchstarttimer( "match_starting_in", start_secs );
	}
	else
	{
		maps\mp\gametypes\_gamelogic::matchstarttimerskip();
	}

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];
		if ( !isdefined( p ) )
		{
			continue;
		}
		p maps\mp\_utility::freezecontrolswrapper( 0 );
		p enableweapons();
		if ( !isdefined( p.pers ) || !isdefined( p.pers[ "team" ] ) )
		{
			continue;
		}
		hint = maps\mp\_utility::getobjectivehinttext( p.pers[ "team" ] );
		if ( !isdefined( hint ) || !isdefined( p.hasspawned ) || !p.hasspawned )
		{
			continue;
		}
		p setclientdvar( "scr_objectiveText", hint );
		p thread maps\mp\gametypes\_hud_message::hintmessage( hint );
	}

	nm_log_prematch( "done", "players=" + level.players.size );
}

nm_clear_summary_all()
{
	if ( !isdefined( level.players ) )
	{
		return;
	}

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];

		if ( isdefined( p ) && isplayer( p ) && !p is_bot() )
		{
			p setclientdvar( "ui_opensummary", 0 );
		}
	}
}

nm_clear_summary_watch()
{
	level waittill( "game_ended" );
	// Stock _gamelogic.gsc:1962 waits one frame after game_ended before setting ui_opensummary 1 at :2004.
	wait 0.1;
	nm_clear_summary_all();
	level waittill( "exitLevel_called" );
	nm_clear_summary_all();
}

nm_shown()
{
	if ( getdvarint( "bots_nm_n" ) <= 0 )
	{
		return false;
	}

	return ( getdvar( "net_ip" ) == "127.0.0.1" || nm_ded_active() );
}

nm_get( name )
{
	return getdvar( "bots_nm_" + name );
}

nm_set( name, value )
{
	setdvar( "bots_nm_" + name, value );
}

nm_log_nextmatch( when, id, mode, r1, r2, r3 )
{
	BotBuiltinPrintConsole( "Bot Warfare nextmatch: when " + when + " map " + id + " mode " + mode +
		" r1 [" + r1 + "] r2 [" + r2 + "] r3 [" + r3 + "]" );
}

nm_log_session_end( stage, nonce, choice, host, hold, elapsed )
{
	BotBuiltinPrintConsole( "Bot Warfare session_end: stage " + stage + " nonce " + nonce +
		" choice " + choice + " host " + host + " hold " + hold + " elapsed " + elapsed +
		" t " + gettime() );
}

/*
	Word n of a list setting, counted from 0, and the text after its first n
	words.  The launcher writes one blank between words and none at the ends.
*/
nm_tok( text, n )
{
	toks = strtok( text, " " );

	if ( n >= toks.size )
	{
		return "";
	}

	return toks[ n ];
}

nm_after( text, n )
{
	toks = strtok( text, " " );
	at = 0;

	for ( i = 0; i < n && i < toks.size; i++ )
	{
		at += toks[ i ].size + 1;
	}

	if ( at >= text.size )
	{
		return "";
	}

	return getsubstr( text, at );
}

/*
	The page's rows, built with every other page's each time the menu rebuilds
	its option table.  self is the host.
*/
nm_rows()
{
	g = nm_get( "pg" );

	if ( g == "" )
	{
		g = "" + nm_cur_mode_index();
	}

	mode = nm_after( nm_get( "g" + g ), 1 );
	map = "this map again";

	if ( nm_get( "pm" ) != "" )
	{
		map = nm_after( nm_get( "m" + nm_get( "pm" ) ), 1 );
	}

	// NO ROW'S TEXT IS BUILT FROM TWO THINGS THAT CHANGE.  Every different text a row
	// shows takes one of the 599 slots a level has for such texts and keeps it until the
	// map changes (_menu.gsc, menu_settext), and "Play it now: Dome, Domination" would
	// be a new one for every pair looked at.  So the top rows are fixed texts, the mode
	// has its eleven, and the picked map stands as its name alone, which is the same
	// text as its own row below and takes no slot of its own.
	row = 0;

	if ( isdefined( level.bots_nm_hold ) )
	{
		secs_left = 0;

		if ( isdefined( level.bots_nm_hold_end ) )
		{
			secs_left = int( ( level.bots_nm_hold_end - gettime() + 999 ) / 1000 );

			if ( secs_left < 0 )
			{
				secs_left = 0;
			}
		}

		self maps\mp\bots\_menu::AddMenu( "nextmatch", 0, "Play again", ::nm_press, "again", 0 );
		self maps\mp\bots\_menu::AddMenu( "nextmatch", 1, "Play picked next match", ::nm_press, "hold_next", 0 );
		self maps\mp\bots\_menu::AddMenu( "nextmatch", 2, "Back to lobby", ::nm_press, "lobby", 0 );
		// Numeric value via setvalue (menu_count): zero localized string slots burned per tick.
		self maps\mp\bots\_menu::menu_count( "nextmatch", 3, "Back to lobby in (s): ", ::nm_press, "lobby", 0, secs_left );
		row = 4;
	}
	else
	{
		if ( isdefined( self.bots_nm_sure ) && gettime() - self.bots_nm_sure < 4000 )
		{
			self maps\mp\bots\_menu::AddMenu( "nextmatch", 0, "Press again to end this match", ::nm_press, "now", 0 );
		}
		else
		{
			self maps\mp\bots\_menu::AddMenu( "nextmatch", 0, "Play it now", ::nm_press, "now", 0 );
		}

		if ( nm_get( "when" ) == "after" )
		{
			self maps\mp\bots\_menu::AddMenu( "nextmatch", 1, "A pick is waiting: press to take it back", ::nm_press, "after", 0 );
		}
		else
		{
			self maps\mp\bots\_menu::AddMenu( "nextmatch", 1, "Play it after this match", ::nm_press, "after", 0 );
		}

		row = 2;
	}

	self maps\mp\bots\_menu::AddMenu( "nextmatch", row, "Mode: " + mode, ::nm_press, "mode", 0 );
	row++;

	for ( r = 1; r <= 3; r++ )
	{
		rule = nm_get( "r" + g + "_" + r );

		if ( rule == "" )
		{
			continue;
		}

		v = nm_get( "p" + r );

		if ( v == "" )
		{
			v = "Game's own";
		}
		else if ( v == "0" )
		{
			v = "Unlimited";
		}

		self maps\mp\bots\_menu::AddMenu( "nextmatch", row, nm_after( rule, 2 ) + ": " + v, ::nm_press, "rule", r );
		row++;
	}

	if ( !isdefined( level.bots_nm_hold ) && getdvar( "bw_ded_nonce" ) != "" )
	{
		self maps\mp\bots\_menu::AddMenu( "nextmatch", row, "Back to lobby", ::nm_press, "lobby", 0 );
		row++;
	}

	self maps\mp\bots\_menu::AddMenu( "nextmatch", row, "Picked map:", ::nm_press, "none", 0 );
	self maps\mp\bots\_menu::AddMenu( "nextmatch", row + 1, map, ::nm_press, "none", 0 );
	row += 2;

	n = getdvarint( "bots_nm_n" );

	for ( i = 0; i < n; i++ )
	{
		self maps\mp\bots\_menu::AddMenu( "nextmatch", row, nm_after( nm_get( "m" + i ), 1 ), ::nm_press, "map", i );
		row++;
	}

	// Every other page has the same rows at every rebuild.  This one has a rule row more or
	// less from mode to mode, and a shorter page would keep the longer one's last rows.
	self maps\mp\bots\_menu::TrimMenu( "nextmatch", row );
}

nm_exit_now( mode )
{
	if ( isdefined( level.bots_nm_exiting ) )
	{
		return;
	}
	level.bots_nm_exiting = true;
	nm_trim_excess_bots();
	nm_clear_summary_all();
	host = nm_find_host();
	if ( isdefined( host ) && isdefined( host.pers ) )
	{
		if ( isdefined( host.bot_menu_binding ) && isdefined( host.bot_menu_binding.session ) )
		{
			maps\mp\bots\_menu::menu_close( host.bot_menu_binding.session );
		}
		host setclientdvars( "ui_opensummary", 0, "bw_ig_open", "0", "bw_nm_open", "0", "bw_nm_changing", "1" );
		host closepopupmenu();
		host closeingamemenu();
		host maps\mp\bots\_menu::menu_clear_host_blur();
		// Wait ~250 ms (5 server snapshots) so the client closes bots_ingame and bwded.dll's
		// 100 ms poll loop latches bw_nm_changing=1 (25 s reload grace) before exitlevel(0).
		wait 0.25;
	}
	setdvar( "g_gametype", mode );
	exitlevel( 0 );
}

nm_stage_pick( what, g )
{
	if ( what == "now" && isdefined( level.bots_nm_exiting ) )
	{
		return;
	}

	if ( nm_get( "when" ) == "after" )
	{
		setdvar( "sv_maprotation", nm_get( "s1" ) );
		setdvar( "sv_maprotationcurrent", nm_get( "s2" ) );
		nm_set( "when", "" );
		nm_set( "cg", "" );

		if ( what == "after" )
		{
			return;
		}
	}

	id = getdvar( "mapname" );

	if ( nm_get( "pm" ) != "" )
	{
		id = nm_tok( nm_get( "m" + nm_get( "pm" ) ), 0 );
	}

	nm_set( "s1", getdvar( "sv_maprotation" ) );
	nm_set( "s2", getdvar( "sv_maprotationcurrent" ) );

	if ( what == "hold_next" || ( what == "now" && getdvar( "bw_ded_nonce" ) != "" ) || getdvar( "sv_maprotation" ) == "" )
	{
		setdvar( "sv_maprotation", "map " + id );
		setdvar( "sv_maprotationcurrent", "map " + id );
	}
	else
	{
		setdvar( "sv_maprotationcurrent", "map " + id + " " + getdvar( "sv_maprotationcurrent" ) );
	}

	mode_id = nm_tok( nm_get( "g" + g ), 0 );

	if ( mode_id == "" )
	{
		mode_id = getdvar( "g_gametype" );
	}

	nm_set( "cg", mode_id );

	for ( r = 1; r <= 3; r++ )
	{
		nm_set( "c" + r, nm_get( "p" + r ) );
		nm_set( "ck" + r, nm_tok( nm_get( "r" + g + "_" + r ), 0 ) );
	}

	if ( what == "hold_next" )
	{
		nm_set( "when", "after" );
	}
	else
	{
		nm_set( "when", what );
	}

	nm_log_nextmatch( what, id, nm_get( "cg" ), nm_get( "c1" ), nm_get( "c2" ), nm_get( "c3" ) );

	if ( what == "now" )
	{
		level thread nm_exit_now( nm_get( "cg" ) );
	}
}

/*
	A pressed row.  The menu threads this with the row's two arguments.
*/
nm_press( what, arg )
{
    if ( !self maps\mp\bots\_menu::menu_callback_live() ) return;
    m = self.bot_menu_dispatch.session;
	// "Play it now" ends the match the host is in, and its row is where the cursor stands
	// when the page opens.  So it asks once more to prevent accidental match-ends:
	// the first press only changes the
	// row, to "Press again to end this match", for four seconds; a second press inside them
	// does it, and a press of any other row takes the question back.
	if ( what != "now" )
	{
		m.nm_sure = undefined;
        self.bots_nm_sure = undefined;
	}
	else if ( !isdefined( m.nm_sure ) || gettime() - m.nm_sure >= 4000 )
	{
		m.nm_sure = gettime();
        self.bots_nm_sure = m.nm_sure;
		return;
	}

	// The two rows that only show the pick.
	if ( what == "none" )
	{
		return;
	}

	if ( what == "again" )
	{
		if ( isdefined( level.bots_nm_hold ) )
		{
			level.bots_nm_hold_choice = "again";
		}

		return;
	}

	if ( what == "lobby" )
	{
		if ( isdefined( level.bots_nm_hold ) )
		{
			level.bots_nm_hold_choice = "lobby";
			return;
		}

		nonce = getdvar( "bw_ded_nonce" );

		if ( nonce != "" )
		{
			nm_log_session_end( "mid", nonce, "lobby", 1, 0, 0 );
			self setclientdvar( "bw_ded_back", nonce );
		}

		return;
	}

	g = nm_get( "pg" );

	if ( g == "" )
	{
		g = "" + nm_cur_mode_index();
	}

	if ( what == "map" )
	{
		nm_set( "pm", arg );
		return;
	}

	if ( what == "mode" )
	{
		g = int( g ) + 1;

		if ( g >= int( nm_get( "g" ) ) )
		{
			g = 0;
		}

		nm_set( "pg", g );
		nm_set( "p1", "" );
		nm_set( "p2", "" );
		nm_set( "p3", "" );
		return;
	}

	if ( what == "rule" )
	{
		// The next of the game's own choices; past the last, the game's own value again.
		toks = strtok( nm_tok( nm_get( "r" + g + "_" + arg ), 1 ), "," );
		v = nm_get( "p" + arg );
		next = "";

		if ( v == "" && toks.size )
		{
			next = toks[ 0 ];
		}

		for ( i = 0; i + 1 < toks.size; i++ )
		{
			if ( toks[ i ] == v )
			{
				next = toks[ i + 1 ];
			}
		}

		nm_set( "p" + arg, next );
		return;
	}

	if ( what == "hold_next" )
	{
		nm_stage_pick( "hold_next", g );

		if ( isdefined( level.bots_nm_hold ) )
		{
			level.bots_nm_hold_choice = "next";
		}

		return;
	}

	// "now" or "after".  A pick that is already waiting is taken back first: the rotation
	// is put as it stood, so that a second press never stacks a second map on the first.
	if ( what == "now" )
	{
		m.nm_sure = undefined;
		self.bots_nm_sure = undefined;
	}
	nm_stage_pick( what, g );
}

nm_find_host()
{
	if ( !isdefined( level.players ) )
	{
		return undefined;
	}

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];

		if ( isdefined( p ) && !maps\mp\bots\_bot_lobby::lobby_bot( p ) && p maps\mp\bots\_bot_lobby::lobby_host() )
		{
			return p;
		}
	}

	return undefined;
}

/*
	Engine fact (iw5mp.exe 0x448770 CG_Draw2D + 0x448630 CG_DrawIntermission):
	When a client has ps->pm_type == PM_INTERMISSION (self.sessionstate == "intermission"),
	CG_Draw2D forces cg.showScores = 1 + UIMENU_SCOREBOARD and RETURNS without ever calling
	CG_Draw2dHudElems (0x454000), so no scripted _menu.gsc HUD element can render at all.
	Switching the host out of "intermission" into "spectator" on the same server tick as
	spawning_intermission (before SV_SendClientMessages sends PM_INTERMISSION) keeps the
	camera frozen on the intermission vista while letting CG_Draw2dHudElems draw the Next
	Match menu cleanly on top. Holding TAB still shows the scoreboard on demand.
*/
nm_keep_host_out_of_intermission( host )
{
	if ( !isdefined( host ) || !isdefined( host.pers ) )
	{
		return;
	}

	if ( isdefined( host.sessionstate ) && host.sessionstate == "intermission" )
	{
		host.sessionstate = "spectator";
		host closepopupmenu();
		host closeingamemenu();
		host freezecontrols( true );
	}
}

nm_intermission_guard()
{
	level endon( "exitLevel_called" );
	level waittill( "spawning_intermission" );
	for ( ;; )
	{
		waittillframeend;
		if ( isdefined( level.bots_nm_phase ) && ( level.bots_nm_phase == "menu" || level.bots_nm_phase == "settings" ) )
		{
			host = nm_find_host();
			nm_keep_host_out_of_intermission( host );
		}
		wait 0.05;
	}
}

nm_cur_map_label()
{
	cur = getdvar( "mapname" );
	n = getdvarint( "bots_nm_n" );
	for ( i = 0; i < n; i++ )
	{
		entry = nm_get( "m" + i );
		if ( nm_tok( entry, 0 ) == cur )
		{
			lbl = nm_after( entry, 1 );
			if ( lbl != "" ) return lbl;
		}
	}
	return cur;
}

nm_cur_mode_index()
{
	cur = getdvar( "g_gametype" );
	gc = int( nm_get( "g" ) );
	for ( i = 0; i < gc; i++ )
	{
		if ( nm_tok( nm_get( "g" + i ), 0 ) == cur )
		{
			return i;
		}
	}
	return 0;
}

nm_cur_mode_label()
{
	idx = nm_cur_mode_index();
	lbl = nm_after( nm_get( "g" + idx ), 1 );
	if ( lbl != "" ) return lbl;
	return getdvar( "g_gametype" );
}

nm_picked_map_id()
{
	pm = nm_get( "pm" );
	if ( pm == "" )
	{
		return getdvar( "mapname" );
	}
	id = nm_tok( nm_get( "m" + pm ), 0 );
	if ( id != "" ) return id;
	return getdvar( "mapname" );
}

nm_picked_map_label()
{
	pm = nm_get( "pm" );
	if ( pm == "" )
	{
		return nm_cur_map_label();
	}
	lbl = nm_after( nm_get( "m" + pm ), 1 );
	if ( lbl != "" ) return lbl;
	return nm_cur_map_label();
}

nm_picked_mode_id()
{
	pg = nm_get( "pg" );
	if ( pg == "" )
	{
		pg = "" + nm_cur_mode_index();
	}
	id = nm_tok( nm_get( "g" + pg ), 0 );
	if ( id != "" ) return id;
	return getdvar( "g_gametype" );
}

nm_picked_mode_label()
{
	pg = nm_get( "pg" );
	if ( pg == "" )
	{
		pg = "" + nm_cur_mode_index();
	}
	lbl = nm_after( nm_get( "g" + pg ), 1 );
	if ( lbl != "" ) return lbl;
	return nm_cur_mode_label();
}

nm_find_map_index( map_id )
{
	n = getdvarint( "bots_nm_n" );
	for ( i = 0; i < n; i++ )
	{
		if ( nm_tok( nm_get( "m" + i ), 0 ) == map_id )
		{
			return i;
		}
	}
	return -1;
}

nm_find_mode_index( mode_id )
{
	gc = int( nm_get( "g" ) );
	for ( i = 0; i < gc; i++ )
	{
		if ( nm_tok( nm_get( "g" + i ), 0 ) == mode_id )
		{
			return i;
		}
	}
	return -1;
}

nm_step_map( delta )
{
	n = getdvarint( "bots_nm_n" );
	if ( n <= 0 ) return;
	pm = nm_get( "pm" );
	if ( pm == "" )
	{
		if ( delta > 0 ) nm_set( "pm", "0" );
		else nm_set( "pm", "" + ( n - 1 ) );
		return;
	}
	idx = int( pm ) + delta;
	if ( idx < 0 || idx >= n )
	{
		nm_set( "pm", "" );
		return;
	}
	nm_set( "pm", "" + idx );
}

nm_pick_random_map()
{
	n = getdvarint( "bots_nm_n" );
	if ( n <= 0 ) return;
	cur_id = nm_picked_map_id();
	cur_idx = nm_find_map_index( cur_id );
	pick = randomint( n );
	if ( n > 1 && pick == cur_idx )
	{
		pick = ( pick + 1 + randomint( n - 1 ) ) % n;
	}
	nm_set( "pm", "" + pick );
}

nm_chem_label( v )
{
	if ( v == 0 ) return "Balanced";
	if ( v == 1 ) return "Blitz";
	if ( v == 2 ) return "Tactical";
	if ( v == 3 ) return "Chaos";
	if ( v == 4 ) return "Siege";
	return "Auto";
}

nm_step_mode( delta )
{
	gc = int( nm_get( "g" ) );
	if ( gc <= 0 ) return;
	pg = nm_get( "pg" );
	cur = 0;
	if ( pg == "" ) cur = nm_cur_mode_index();
	else cur = int( pg );
	nxt = ( cur + delta + gc ) % gc;
	nm_set( "pg", "" + nxt );
	nm_set( "p1", "" );
	nm_set( "p2", "" );
	nm_set( "p3", "" );
}

nm_push_pick_dvars( host )
{
	if ( !isdefined( host ) || !isdefined( host.pers ) ) return;
	host setclientdvars(
		"bw_nm_m_id", nm_picked_map_id(),
		"bw_nm_map", nm_picked_map_label(),
		"bw_nm_g_id", nm_picked_mode_id(),
		"bw_nm_mode", nm_picked_mode_label()
	);
}

nm_push_setup_dvars( host )
{
	if ( !isdefined( host ) || !isdefined( host.pers ) ) return;
	host setclientdvars(
		"bw_nm_fill", "" + getdvarint( "bots_manage_fill" ),
		"bw_nm_fmode", "" + getdvarint( "bots_manage_fill_mode" ),
		"bw_nm_skill", maps\mp\bots\_bot_difficulty::diff_label( getdvar( "bots_skill" ) ),
		"bw_nm_chem", nm_chem_label( getdvarint( "bots_brain_chemistry" ) )
	);
}

nm_clamp_fill( n )
{
	max = getdvarint( "sv_maxclients" );
	if ( max <= 0 || max > 18 ) max = 18;
	if ( n < 0 ) return 0;
	if ( n > max ) return max;
	return n;
}

nm_trim_excess_bots()
{
	if ( nm_get( "trim" ) != "1" ) return;
	view = maps\mp\bots\_bot_lobby::lobby_snapshot();
	settings = maps\mp\bots\_bot_lobby::lobby_settings();
	reserve = 0;
	if ( view.humans == 0 && getdvar( "bw_ded_nonce" ) != "" ) reserve = 1;
	available = view.capacity - view.humans - view.spectators - reserve;
	target = maps\mp\bots\_bot_lobby::lobby_fill_count( settings.mode, settings.amount, view.humans, view.spectators,
		settings.countSpec, settings.watch, view.axisHumans, view.alliesHumans, available );
	excess = view.bots.size - target;
	if ( excess <= 0 )
	{
		nm_set( "trim", "" );
		return;
	}
	kicked = [];
	for ( i = 0; i < view.bots.size && excess > 0; i++ )
	{
		bot = view.bots[ i ];
		if ( !isdefined( bot ) ) continue;
		ent = bot getentitynumber();
		seen = false;
		for ( j = 0; j < kicked.size; j++ )
		{
			if ( kicked[ j ] == ent ) { seen = true; break; }
		}
		if ( seen ) continue;
		kicked[ kicked.size ] = ent;
		kick( ent, "EXE_PLAYERKICKED" );
		excess--;
	}
}

nm_push_lua_state( host, open_gen, phase, sb_left, secs_left )
{
	if ( !isdefined( host ) || !isdefined( host.pers ) ) return;
	host setclientdvars(
		"bw_nm_cur", nm_cur_map_label() + " - " + nm_cur_mode_label(),
		"bw_nm_cur_id", getdvar( "mapname" ),
		"bw_nm_m_id", nm_picked_map_id(),
		"bw_nm_map", nm_picked_map_label(),
		"bw_nm_g_id", nm_picked_mode_id(),
		"bw_nm_mode", nm_picked_mode_label()
	);
	nm_push_setup_dvars( host );
	host setclientdvars(
		"bw_nm_phase", phase,
		"bw_nm_sb_left", "" + sb_left,
		"bw_nm_time", "" + secs_left,
		"bw_nm_open", "" + open_gen
	);
}

nm_enter_menu_phase( host, secs_left )
{
	if ( !isdefined( host ) || !isdefined( host.pers ) ) return;
	level.bots_nm_phase = "menu";
	level.bots_nm_reopen_req = false;
	host maps\mp\bots\_menu::menu_clear_host_blur();
	nm_keep_host_out_of_intermission( host );
	host freezecontrols( true );
	// Wait 2 server snapshots (0.1 s) so the client leaves PM_INTERMISSION before
	// bwded.dll calls CG_ScoresUp(0) + openmenu bots_nextmatch on bw_nm_open increment.
	wait 0.1;
	if ( !isdefined( host ) || !isdefined( host.pers ) || level.bots_nm_hold_choice != "" ) return;
	if ( level.bots_nm_phase != "menu" ) return;
	level.bots_nm_open_gen++;
	nm_push_lua_state( host, level.bots_nm_open_gen, "menu", 0, secs_left );
}

nm_lua_response_watch( host )
{
	level endon( "bots_nm_hold_done" );
	host endon( "disconnect" );
	for ( ;; )
	{
		host waittill( "menuresponse", menu, resp );
		if ( !isdefined( resp ) || !issubstr( resp, "bwnm_" ) ) continue;
		if ( resp == "bwnm_ready" )
		{
			level.bots_nm_lua_ready = true;
		}
		else if ( issubstr( resp, "bwnm_map_" ) && resp.size > 9 )
		{
			map_id = getsubstr( resp, 9 );
			idx = nm_find_map_index( map_id );
			if ( idx >= 0 )
			{
				nm_set( "pm", "" + idx );
				nm_push_pick_dvars( host );
			}
		}
		else if ( issubstr( resp, "bwnm_mode_" ) && resp.size > 10 )
		{
			mode_id = getsubstr( resp, 10 );
			idx = nm_find_mode_index( mode_id );
			if ( idx >= 0 )
			{
				nm_set( "pg", "" + idx );
				nm_set( "p1", "" );
				nm_set( "p2", "" );
				nm_set( "p3", "" );
				nm_push_pick_dvars( host );
			}
		}
		else if ( resp == "bwnm_mnext" )
		{
			nm_step_map( 1 );
			nm_push_pick_dvars( host );
		}
		else if ( resp == "bwnm_mprev" )
		{
			nm_step_map( -1 );
			nm_push_pick_dvars( host );
		}
		else if ( resp == "bwnm_gnext" )
		{
			nm_step_mode( 1 );
			nm_push_pick_dvars( host );
		}
		else if ( resp == "bwnm_gprev" )
		{
			nm_step_mode( -1 );
			nm_push_pick_dvars( host );
		}
		else if ( resp == "bwnm_fill_up" )
		{
			n = nm_clamp_fill( getdvarint( "bots_manage_fill" ) + 1 );
			setdvar( "bots_manage_fill", n );
			nm_push_setup_dvars( host );
		}
		else if ( resp == "bwnm_fill_dn" )
		{
			n = nm_clamp_fill( getdvarint( "bots_manage_fill" ) - 1 );
			setdvar( "bots_manage_fill", n );
			nm_set( "trim", "1" );
			nm_push_setup_dvars( host );
		}
		else if ( resp == "bwnm_skill_next" )
		{
			nxt = maps\mp\bots\_bot_difficulty::diff_menu_step( getdvar( "bots_skill" ), 1 );
			setdvar( "bots_skill", nxt );
			maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();
			nm_push_setup_dvars( host );
		}
		else if ( resp == "bwnm_skill_prev" )
		{
			prv = maps\mp\bots\_bot_difficulty::diff_menu_step( getdvar( "bots_skill" ), -1 );
			setdvar( "bots_skill", prv );
			maps\mp\bots\_bot_identity::identity_lobby_tiers_stale();
			nm_push_setup_dvars( host );
		}
		else if ( resp == "bwnm_chem_next" )
		{
			cv = getdvarint( "bots_brain_chemistry" ) + 1;
			if ( cv > 4 ) cv = -1;
			setdvar( "bots_brain_chemistry", cv );
			nm_push_setup_dvars( host );
		}
		else if ( resp == "bwnm_chem_prev" )
		{
			cv = getdvarint( "bots_brain_chemistry" ) - 1;
			if ( cv < -1 ) cv = 4;
			setdvar( "bots_brain_chemistry", cv );
			nm_push_setup_dvars( host );
		}
		else if ( resp == "bwnm_rand_map" )
		{
			nm_pick_random_map();
			nm_push_pick_dvars( host );
		}
		else if ( resp == "bwnm_settings" )
		{
			level.bots_nm_phase = "settings";
			level.bots_nm_reopen_req = false;
			nm_keep_host_out_of_intermission( host );
			host setclientdvars( "bw_nm_open", "0", "bw_nm_phase", "settings", "bw_nm_sb_left", "0" );
			if ( isdefined( host.bot_menu_binding ) )
			{
				host maps\mp\bots\_menu::menu_ig_open( host.bot_menu_binding );
			}
		}
		else if ( resp == "bwnm_again" )
		{
			level.bots_nm_hold_choice = "again";
		}
		else if ( resp == "bwnm_next" )
		{
			g = nm_get( "pg" );
			if ( g == "" ) g = "" + nm_cur_mode_index();
			nm_stage_pick( "hold_next", g );
			level.bots_nm_hold_choice = "next";
		}
		else if ( resp == "bwnm_lobby" )
		{
			level.bots_nm_hold_choice = "lobby";
		}
		else if ( resp == "bwnm_hide" )
		{
			level.bots_nm_phase = "peek";
			level.bots_nm_reopen_req = false;
			host.sessionstate = "intermission";
			host setclientdvars( "bw_nm_open", "0", "bw_nm_phase", "peek", "bw_nm_sb_left", "0" );
		}
	}
}

nm_tab_skip_watch( host )
{
	level endon( "bots_nm_hold_done" );
	host endon( "disconnect" );
	// 0.5 s debounce so a player holding TAB at final killcam does not skip Phase 1 by accident.
	wait 0.5;
	host notifyonplayercommand( "nm_tab", "-scores" );
	for ( ;; )
	{
		host waittill( "nm_tab" );
		if ( !isdefined( level.bots_nm_phase ) ) continue;
		if ( level.bots_nm_phase == "sb" )
		{
			level.bots_nm_tab_skip = true;
		}
		else if ( level.bots_nm_phase == "peek" )
		{
			level.bots_nm_reopen_req = true;
		}
	}
}

nm_lua_reopen_watch( host )
{
	level endon( "bots_nm_hold_done" );
	host endon( "disconnect" );
	wait 0.5;
	host notifyonplayercommand( "bots_open_menu", "+actionslot 1" );
	for ( ;; )
	{
		host waittill( "bots_open_menu" );
		if ( !isdefined( level.bots_nm_phase ) ) continue;
		if ( level.bots_nm_phase == "sb" )
		{
			level.bots_nm_tab_skip = true;
		}
		else if ( level.bots_nm_phase == "peek" )
		{
			level.bots_nm_reopen_req = true;
		}
	}
}

nm_open_hold_menu( host )
{
	if ( !isdefined( host ) || !isdefined( host.bot_menu_binding ) )
	{
		return;
	}

	nm_keep_host_out_of_intermission( host );
	b = host.bot_menu_binding;

	if ( !host maps\mp\bots\_menu::menu_binding_live( b ) )
	{
		return;
	}

	m = b.session;

	if ( !isdefined( m ) || !host maps\mp\bots\_menu::menu_session_live( m ) )
	{
		m = host maps\mp\bots\_menu::menu_open( b );
	}

	if ( isdefined( m ) && host maps\mp\bots\_menu::menu_session_live( m ) )
	{
		host maps\mp\bots\_menu::menu_rebuild( m );
		host maps\mp\bots\_menu::menu_view( m, "nextmatch" );
	}
}

/*
	Stock checkforpersonalbests() body followed by the S4 end-of-match menu hold.
	Replaces _gamelogic::checkforpersonalbests (called after _gamelogic.gsc:2106-2107
	closes all menus at intermission) ONLY when bw_ded_nonce or bots_nextmatch_debug is set.
*/
nm_endgame_hold()
{
	foreach ( var_1 in level.players )
	{
		if ( !isdefined( var_1 ) )
		{
			continue;
		}

		if ( var_1 maps\mp\_utility::rankingenabled() )
		{
			var_2 = var_1 getplayerdata( "round", "kills" );
			var_3 = var_1 getplayerdata( "round", "deaths" );
			var_4 = var_1.pers[ "summary" ][ "xp" ];
			var_5 = var_1 getplayerdata( "bestKills" );
			var_6 = var_1 getplayerdata( "mostDeaths" );
			var_7 = var_1 getplayerdata( "mostXp" );

			if ( var_2 > var_5 )
			{
				var_1 setplayerdata( "bestKills", var_2 );
			}

			if ( var_4 > var_7 )
			{
				var_1 setplayerdata( "mostXp", var_4 );
			}

			if ( var_3 > var_6 )
			{
				var_1 setplayerdata( "mostDeaths", var_3 );
			}

			var_1 maps\mp\gametypes\_gamelogic::checkforbestweapon();
			var_1 maps\mp\_matchdata::logplayerxp( var_4, "totalXp" );
			var_1 maps\mp\_matchdata::logplayerxp( var_1.pers[ "summary" ][ "score" ], "scoreXp" );
			var_1 maps\mp\_matchdata::logplayerxp( var_1.pers[ "summary" ][ "challenge" ], "challengeXp" );
			var_1 maps\mp\_matchdata::logplayerxp( var_1.pers[ "summary" ][ "match" ], "matchXp" );
			var_1 maps\mp\_matchdata::logplayerxp( var_1.pers[ "summary" ][ "misc" ], "miscXp" );
		}

		if ( isdefined( var_1.pers[ "confirmed" ] ) )
		{
			var_1 maps\mp\_matchdata::logkillsconfirmed();
		}

		if ( isdefined( var_1.pers[ "denied" ] ) )
		{
			var_1 maps\mp\_matchdata::logkillsdenied();
		}
	}

	nonce = getdvar( "bw_ded_nonce" );
	dbg = getdvarint( "bots_nextmatch_debug" ) > 0;

	if ( nonce == "" && !dbg )
	{
		return;
	}

	host = nm_find_host();

	if ( !isdefined( host ) && !dbg )
	{
		return;
	}

	hold_s = int( nm_get( "hold" ) );

	if ( hold_s <= 0 )
	{
		hold_s = 60;
	}

	nonce_tok = nonce;

	if ( nonce_tok == "" )
	{
		nonce_tok = "none";
	}

	host_flag = 0;

	if ( isdefined( host ) )
	{
		host_flag = 1;
	}

	start_t = gettime();
	level.bots_nm_hold = 1;
	level.bots_nm_hold_choice = "";
	level.bots_nm_hold_end = start_t + hold_s * 1000;
	level.bots_nm_lua_ready = false;
	level.bots_nm_phase = "sb";
	level.bots_nm_open_gen = 0;
	level.bots_nm_tab_skip = false;
	level.bots_nm_reopen_req = false;
	nm_log_session_end( "start", nonce_tok, "pending", host_flag, hold_s, 0 );

	if ( nm_get( "pg" ) == "" )
	{
		nm_set( "pg", "" + nm_cur_mode_index() );
	}

	sb_secs = int( nm_get( "sb_secs" ) );
	if ( sb_secs <= 0 )
	{
		sb_secs = 5;
	}
	if ( sb_secs > 15 )
	{
		sb_secs = 15;
	}

	fallback_opened = false;
	last_secs_sent = hold_s;
	menu_enter_t = start_t;
	if ( isdefined( host ) )
	{
		// Phase 1: Clean unobstructed scoreboard grace window (~5 s) with TAB early-dismiss.
		host.sessionstate = "intermission";
		nm_push_lua_state( host, 0, "sb", sb_secs, hold_s );
		level thread nm_lua_response_watch( host );
		level thread nm_tab_skip_watch( host );
		level thread nm_lua_reopen_watch( host );

		sb_end_t = gettime() + sb_secs * 1000;
		last_sb_sent = sb_secs;
		while ( level.bots_nm_hold_choice == "" && !level.bots_nm_tab_skip && gettime() < sb_end_t )
		{
			if ( !isdefined( host ) || !isdefined( host.pers ) )
			{
				level.bots_nm_hold_choice = "left";
				break;
			}
			sb_left = int( ( sb_end_t - gettime() + 999 ) / 1000 );
			if ( sb_left < 0 ) sb_left = 0;
			if ( sb_left != last_sb_sent )
			{
				last_sb_sent = sb_left;
				host setclientdvar( "bw_nm_sb_left", "" + sb_left );
			}
			wait 0.1;
		}

		if ( level.bots_nm_hold_choice == "" && isdefined( host ) && isdefined( host.pers ) )
		{
			// Phase 2: Switch to spectator (2 snapshots), then increment bw_nm_open so
			// bwded.dll calls CG_ScoresUp(0) + openmenu bots_nextmatch cleanly.
			secs_left = int( ( level.bots_nm_hold_end - gettime() + 999 ) / 1000 );
			if ( secs_left < 0 ) secs_left = 0;
			last_secs_sent = secs_left;
			nm_enter_menu_phase( host, secs_left );
			menu_enter_t = gettime();
		}
	}

	sim = "";
	g = "0";
	while ( level.bots_nm_hold_choice == "" && gettime() < level.bots_nm_hold_end )
	{
		if ( host_flag && ( !isdefined( host ) || !isdefined( host.pers ) ) )
		{
			level.bots_nm_hold_choice = "left";
		}
		else if ( host_flag && isdefined( host ) )
		{
			secs_left = int( ( level.bots_nm_hold_end - gettime() + 999 ) / 1000 );
			if ( secs_left < 0 ) secs_left = 0;
			if ( secs_left != last_secs_sent )
			{
				last_secs_sent = secs_left;
				host setclientdvar( "bw_nm_time", "" + secs_left );
			}
			if ( level.bots_nm_phase == "peek" && level.bots_nm_reopen_req )
			{
				nm_enter_menu_phase( host, secs_left );
				menu_enter_t = gettime();
			}
			else if ( level.bots_nm_phase == "settings" )
			{
				nm_keep_host_out_of_intermission( host );
			}
			else if ( level.bots_nm_phase == "menu" )
			{
				nm_keep_host_out_of_intermission( host );
				// Fallback to GSC _menu.gsc ONLY for non-bwded / remote clients without bots_nextmatch.lua.
				if ( !level.bots_nm_lua_ready && !fallback_opened && gettime() - menu_enter_t >= 1200 )
				{
					fallback_opened = true;
					nm_open_hold_menu( host );
				}
			}
		}
		else if ( !host_flag && dbg && gettime() - start_t >= 1000 )
		{
			sim = nm_get( "sim" );

			if ( sim != "" )
			{
				nm_set( "sim", "" );

				if ( sim == "next" )
				{
					g = nm_get( "pg" );

					if ( g == "" )
					{
						g = "0";
					}

					nm_stage_pick( "hold_next", g );
					level.bots_nm_hold_choice = "next";
				}
				else if ( sim == "again" || sim == "lobby" )
				{
					level.bots_nm_hold_choice = sim;
				}
			}
		}

		if ( level.bots_nm_hold_choice == "" )
		{
			wait 0.1;
		}
	}

	choice = level.bots_nm_hold_choice;

	if ( choice == "" )
	{
		choice = "timeout";
	}

	elapsed = gettime() - start_t;
	level notify( "bots_nm_hold_done" );
	level.bots_nm_phase = undefined;
	level.bots_nm_hold = undefined;
	level.bots_nm_lua_ready = false;
	level.bots_nm_open_gen = 0;
	level.bots_nm_tab_skip = false;
	level.bots_nm_reopen_req = false;
	if ( isdefined( host ) && isdefined( host.pers ) )
	{
		if ( isdefined( host.bot_menu_binding ) && isdefined( host.bot_menu_binding.session ) )
		{
			maps\mp\bots\_menu::menu_close( host.bot_menu_binding.session );
		}
		host setclientdvars( "ui_opensummary", 0, "bw_nm_open", "0", "bw_nm_phase", "done", "bw_nm_sb_left", "0", "bw_ig_open", "0" );
		host closepopupmenu();
		host closeingamemenu();
		host maps\mp\bots\_menu::menu_clear_host_blur();
	}
	nm_log_session_end( "done", nonce_tok, choice, host_flag, hold_s, elapsed );

	if ( choice == "again" || choice == "next" )
	{
		nm_trim_excess_bots();
	}

	if ( choice == "lobby" || choice == "timeout" )
	{
		if ( isdefined( host ) && nonce != "" )
		{
			host setclientdvar( "bw_ded_back", nonce );
			wait_end = gettime() + 8000;

			while ( gettime() < wait_end && isdefined( host ) && isdefined( host.pers ) )
			{
				wait 0.25;
			}
		}
	}
	else if ( choice == "again" )
	{
		// This map and mode, whatever the rotation holds. In a LAN match its line can start with
		// the lobby's recipe and map, and a pick that still waits would set its mode at the exit.
		nm_set( "when", "" );
		nm_set( "cg", "" );
		setdvar( "sv_maprotation", "map " + getdvar( "mapname" ) );
		setdvar( "sv_maprotationcurrent", "map " + getdvar( "mapname" ) );

		nm_log_nextmatch( "again", getdvar( "mapname" ), getdvar( "g_gametype" ), "", "", "" );
	}
}

/*
	Once a level.  A round's restart runs every script's start again and is not
	a new level: the game array lasts through it and not through a load, so
	the mark below is what tells the two apart.  No endon: the mode of a pick
	made for "after this match" is set in the frame the game leaves the level.
*/
nm_level()
{
	if ( !isdefined( game[ "bots_nm" ] ) )
	{
		game[ "bots_nm" ] = 1;
		mode = nm_get( "cg" );
		nm_set( "cg", "" );
		nm_set( "when", "" );
		nm_set( "pm", "" );
		nm_set( "pg", "" );

		if ( mode != "" )
		{
			wait 3;

			for ( r = 1; r <= 3; r++ )
			{
				v = nm_get( "c" + r );
				k = nm_get( "ck" + r );

				if ( v == "" || k == "" || mode != getdvar( "g_gametype" ) )
				{
					continue;
				}

				k = "scr_" + mode + "_" + k;
				BotBuiltinPrintConsole( "Bot Warfare nextmatch_set: key " + k + " was [" + getdvar( k ) + "] set [" + v + "]" );
				setdvar( k, v );
			}
		}
	}

	level waittill( "exitLevel_called" );

	if ( nm_get( "when" ) == "after" )
	{
		host = nm_find_host();
		if ( isdefined( host ) && isdefined( host.pers ) )
		{
			host setclientdvar( "bw_nm_changing", "1" );
		}
		setdvar( "g_gametype", nm_get( "cg" ) );
	}
}
