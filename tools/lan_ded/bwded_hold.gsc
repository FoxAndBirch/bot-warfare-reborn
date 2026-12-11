// bwded_hold.gsc -- LAN dedicated prematch wait-for-human + end-of-match hold hooks.
//
// Staged into storage/iw5/scripts/mp/bwded_hold.gsc by bwded-host.exe for a LAN dedicated
// session (and removed first alongside botplay_adapter.gsc in take_out()).
//
// Kept as a loose script outside z_svr_bots.iwd because replacefunc is a Plutonium runtime
// GSC builtin not in stock IW5's gsc-tool builtin table. Dispatching through level callbacks
// set by _bot_nextmatch::init() keeps z_svr_bots.iwd cleanly compilable with gsc-tool.
//
// Timing: Plutonium runs loose scripts' main() BEFORE gametype main() and
// codecallback_startgametype -> startgame() -> prematchperiod(), whereas init() runs AFTER
// codecallback_startgametype. prematchperiod MUST be replaced in main().

bwded_prematch_log( stage, detail )
{
	line = "Bot Warfare prematch: stage=" + stage + " " + detail + " t=" + gettime();
	println( line );
	logprint( line + "\n" );
}

main()
{
	wait_dvar = getdvar( "bots_wait_human_start" );
	has_nonce = ( getdvar( "bw_ded_nonce" ) != "" );
	nm_dbg = getdvarint( "bots_nextmatch_debug" );
	want_wait = ( wait_dvar == "1" ) || ( wait_dvar != "0" && has_nonce && nm_dbg <= 0 );
	bwded_prematch_log( "arm", "want=" + want_wait + " wait_dvar=[" + wait_dvar + "] nonce=" + has_nonce + " dbg=" + nm_dbg );
	if ( want_wait )
	{
		replacefunc( maps\mp\gametypes\_gamelogic::prematchperiod, ::bwded_prematch_dispatch );
	}
}

init()
{
	if ( getdvar( "bw_ded_nonce" ) != "" || getdvarint( "bots_nextmatch_debug" ) > 0 )
	{
		replacefunc( maps\mp\gametypes\_gamelogic::checkforpersonalbests, ::bwded_hold_dispatch );
	}
}

bwded_prematch_dispatch()
{
	level endon( "game_ended" );

	// Wait for _bot::init() -> _bot_nextmatch::init() to register level.bots_nm_prematch.
	// _bot_config's datablock gate yields at waittillframeend (behind us in IW5's FIFO queue)
	// and may yield one extra frame (wait 0.05) if the adapter runs late. Poll up to 1.0 s.
	waited = 0;
	while ( !isdefined( level.bots_nm_prematch ) && waited < 20 )
	{
		wait 0.05;
		waited++;
		if ( getdvar( "bots_main" ) == "0" )
			break;
	}

	if ( isdefined( level.bots_nm_prematch ) )
	{
		bwded_prematch_log( "dispatch", "mode=nm waited_frames=" + waited );
		[[ level.bots_nm_prematch ]]();
		return;
	}

	bwded_prematch_log( "fallback", "reason=no_callback waited_frames=" + waited + " bots_main=[" + getdvar( "bots_main" ) + "]" );

	// Stock _gamelogic::prematchperiod() fallback if _bot::init() did not run (e.g. bots_main 0).
	if ( level.prematchperiod > 0 )
	{
		if ( level.console )
		{
			thread maps\mp\gametypes\_gamelogic::matchstarttimer( "match_starting_in", level.prematchperiod );
			wait( level.prematchperiod );
		}
		else
		{
			maps\mp\gametypes\_gamelogic::matchstarttimerpc();
		}
	}
	else
	{
		maps\mp\gametypes\_gamelogic::matchstarttimerskip();
	}

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];
		if ( !isdefined( p ) )
			continue;
		p maps\mp\_utility::freezecontrolswrapper( 0 );
		p enableweapons();
		if ( !isdefined( p.pers ) || !isdefined( p.pers[ "team" ] ) )
			continue;
		hint = maps\mp\_utility::getobjectivehinttext( p.pers[ "team" ] );
		if ( !isdefined( hint ) || !isdefined( p.hasspawned ) || !p.hasspawned )
			continue;
		p setclientdvar( "scr_objectiveText", hint );
		p thread maps\mp\gametypes\_hud_message::hintmessage( hint );
	}
}

bwded_hold_dispatch()
{
	if ( isdefined( level.bots_nm_endgame_hold ) )
	{
		[[ level.bots_nm_endgame_hold ]]();
	}
}
