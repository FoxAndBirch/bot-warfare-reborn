/*
	_bot_banter
	Personality-flavoured chat, and bots that answer when you type.

	Upstream every line lives in a `switch ( randomint( 42 ) )` inside the
	handler that emits it, so a line is bound to one event for all bots and
	adding one means renumbering a switch.  Here lines are data: arrays keyed
	by "<pool>_<event>", built once at level start, with a fallback to the
	"generic" pool so a personality only has to write the lines that make it
	sound like itself.

	A line is either plain text, or a prefix and a suffix with one slot in
	between for a name, a number or a weapon.  Two parts covers essentially
	every natural taunt and avoids needing a string-replace, which GSC does not
	have.
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\gametypes\_hud_util;
#include maps\mp\bots\_bot_utility;
#include maps\mp\bots\_bot_personality;

/*
	Called from _bot_chat::init.
*/
init()
{
	if ( getdvar( "bots_main_chat" ) == "" ) setdvar( "bots_main_chat", 1.0 );
	if ( getdvar( "bots_chat_debug" ) == "" ) setdvar( "bots_chat_debug", 0 );
	if ( getdvar( "bots_banter" ) == "" ) setdvar( "bots_banter", true );
	if ( getdvar( "bots_banter_reply" ) == "" ) setdvar( "bots_banter_reply", true );
	if ( getdvar( "bots_banter_reply_chance" ) == "" ) setdvar( "bots_banter_reply_chance", 95 );
	if ( getdvar( "bots_banter_cooldown" ) == "" ) setdvar( "bots_banter_cooldown", 6 );
	if ( getdvar( "bots_banter_global_cooldown" ) == "" ) setdvar( "bots_banter_global_cooldown", 2 );
	if ( getdvar( "bots_banter_crossfire" ) == "" ) setdvar( "bots_banter_crossfire", true );
	if ( getdvar( "bots_banter_crossfire_chance" ) == "" ) setdvar( "bots_banter_crossfire_chance", 18 );
	return banter_port_init();
}

// ------------------------------------------------------------ line storage

/*
	The chat table, answered by the botnav DLL through the adapter's generic row
	(botnav_op_v1; tools/plugin/botnav_botchat_glue.inl). Undefined until the
	table is open, and whenever there is no answer: no pool, no line.
*/

/*
	A pool's line count, or undefined when it has none: the test every caller
	used level.bot_lines[ key ] for.
*/

/*
	The line at index i of a pool. A slot line takes fill between its two
	halves, made a string here exactly as the old concatenation made it.
*/

/*
	Opens the table at level start. The pack's init runs before the loose
	adapter's, so the row may not be there yet: wait to the frame's end, then
	one frame more, as the weapon table does. No bot has joined by then.
	Every refusal or fallback prints once a level with its cause.
*/

/*
	A chat source as the console names it: botchat_open_v1's source, his, default or embedded.
*/


/*
	Has this exact line (pool key plus index) gone out in the last win seconds?
	Walks the ring, which is 12 entries, so this is 12 comparisons per draw and
	at most 36 per line picked.
*/

/*
	Remember a line that actually WENT OUT. Only sent lines are remembered: a
	line the roll swallowed was never heard, so it is not a repeat.
*/

/*
	Why a line did NOT go out. The banter probe
	prints one line per line SAID; every path that sends nothing was silent,
	which is how "blocked" and "nothing to say" came to look identical from
	outside. Print-only, under the same dvar.
*/

/*
	Picks a line for this bot's personality, falling back to the generic pool.
	Returns undefined when neither has anything, which is how a caller knows to
	leave the stock chat alone.
*/
// The cut pack clears the lab entry. In an uncut pack a late probe switch
// can still keep the old GSC result and its random stream.

/*
	Rate-limited emit.  Two cooldowns: one per bot so a single bot does not
	monologue, and one across all bots so a twelve-bot lobby does not answer a
	player's "gg" with twelve simultaneous messages.

	subj, optional, is the entity the slot names. It feeds only the probe's
	subject block, and it may be gone by the time the print
	reads it, since most callers wait before calling.

	team, optional, sends the line to team chat (bots_banter_squad_team). A
	team line prints chan team and never draws a crossfire reply, since the
	other team never saw it.
*/


/*
	Say something without it drawing a reply.  This is what stops bots
	answering each other forever: the answer itself is always quiet.
*/


/*
	The banter probe's subject block: who the slot names and
	what they are to the speaker, printed after "chan". Print-only.

	The entity can have disconnected during the caller's wait, so nothing is
	read off it before isdefined and isplayer pass, and "none" / -1 stand for
	"nothing named". rel is mate only in a team mode; free-for-all has no mates.
*/

/*
	Verify whether IW5 GSC can read one character of a string (needed for CAPS
	and typo styling). Runs once at load, only when bots_chat_debug == 2.

	**It may end in a runtime error banner by design**, which is why it is
	never armed alongside a gate that reads error absence. Read it as:
	begin, mid and end = both work; begin without mid = getsubstr or .size
	threw; mid without end = indexing threw; no begin = the probe never ran.
*/

// ------------------------------------------------------------------ events

/*
	Called from _bot_chat::bot_chat_killed_watch before the stock lines.
	Returning true means the stock switch is skipped for this kill.
*/


/*
	Called from _bot_chat::bot_chat_death_watch before the stock lines.
*/


/*
	Called from _bot_script::bot_death_note.  Buckets the death so bot_banter_death
	has something more specific to say than "nice one".

	The death notify that drives the chat fires after the killed callback, so
	the value is always in place by the time it is read; and it is left set
	afterwards rather than cleared, because a stale cause only matters if the
	next death has none, and the next death always sets one.
*/
bot_note_death_cause( mod, weap )
{
	return self banter_port_note_death( mod, weap );
}

/*
	Shot at, and taking cover about it.  Low chances on purpose: suppression
	fires far more often than a kill does, and a lobby that announces every
	near miss is a lobby nobody can read.
*/


/*
	The antics events, dispatched from _bot_chat::start_chat_watch.
*/

/*
	CAN THIS CALLOUT EVER WORK? bot_team_callout returns a bare false for six
	different reasons, and a caller cannot tell a permanent one from a temporary
	one. The equipment registry retries until it gets a true, every 3 s per bot
	per entry, so a key with no pool retries for the life of the entry -- not a
	missing line, a permanent loop.

	This answers the only PERMANENT one: no pool exists for this key, for this
	bot's personality or generic, which cannot change while the level lives
	because the pools are built at load. A caller that latches on false from
	this stops retrying what can never succeed.

	Deliberately NOT covering "banter is off": _menu.gsc lets a player toggle it
	back on mid-match, so that false is temporary and retrying is correct --
	though a caller may reasonably back off rather than ask every 3 s.
*/

// ------------------------------------------------------------------ replies

/*
	Answers a human.  Called on every bot from
	_bot_chat::bot_chat_chat_player_watch, so the first thing it does is bail
	out of the cases that would turn the lobby into a feedback loop: bots
	answering bots, and every bot answering at once.
*/


/*
	Maps what a player typed onto a reply pool.  Deliberately shallow keyword
	matching -- the joke is that the bot answers at all, and something that
	half-understands is funnier than something that only answers exact phrases.
*/

// Lab only. Compare both decisions from one engine random state and keep the
// script decision and its random-after. The chat op returns "" for no reply
// and undefined for an unavailable native decision.


// The lookup returns [] after a current empty pick, or undefined when the
// native candidate was unavailable. The three ring arrays remain GSC-owned.


// Lab-only text receipt. Record the exact operand after the real emit
// returns, for both channels. Short pieces fit the gamelog continuation path.


// Choose an observed RNG state that reaches the personality pool, then
// plant its first line so the normal arm must redraw. The caller arms
// this fixture with bots_banter_norepeat enabled.

// Headless games have no human typing. Use a connected bot and the shipped
// rule table to reach both paths, then restore the live game's stream.

/*
	**One door for team-chat callouts** (BOT-SQUADS.md K; the equipment session's
	gear sightings, BOT-EQUIPMENT.md decisions 2 and 10). Squad callouts will
	come through here too.

	`key` picks a line pool the way BotSay's event does (<pool>_<key>, generic
	fallback), `fill` is a coarse bearing such as "ahead", or "", and `family`
	names the clock ("gear", "squad"). Solo bots may call it.

	Its own rate, not banter's: one clock per team per family, the next line
	allowed 5-15 s after the last one that family SENT, and a 1 s gap against
	any bot line so two never print on one frame. It skips the per-bot and
	global banter cooldowns. p.talk scales the chance and bots_main_chat is
	honoured, with the same roll as BotSay.

	Returns true only when a line went to sayteam. False when the clock, the
	gap, a missing pool, bots_main_chat or the roll blocked it, so a caller can
	let the next bot call a sighting this one could not. The banter probe prints
	every attempt with the reason in `why`.
*/
bot_team_callout( key, fill, family )
{
	return self banter_port_callout( key, fill, family );
}

/*
	THE SAME CALL, RETURNING ITS REASON INSTEAD OF A VERDICT.

	bot_team_callout answers true or false, and a caller cannot tell a refusal
	that will NEVER succeed (no slot for this key; chatter switched off) from one
	that will (the family clock, the 1 s global gap, a lost roll). The equipment
	registry retries every 3 s per bot per entry until it gets a true, so a
	permanent refusal is a permanent loop.

	The function already computes the reason for its own probe line and then
	throws it away. This project's rule is print the inputs, never the verdict;
	a function that computes an operand and returns only a verdict is doing the
	same lossy thing one layer down, and every caller pays for it.

	NOT done by changing bot_team_callout's return type: both callers use it as
	a boolean, and whether a non-empty string is truthy in this engine is not
	something to bet shipped behaviour on. So the reason gets its own entry
	point and callers move when they choose.

	Returns: "sent", "off", "nopool", "clock", "gap", "roll", "mainchat".
	  PERMANENT while the level lives: "nopool" -- pools are built at load.
	  NOT permanent: "off" -- _menu.gsc can toggle chatter back on mid-match.
	  Transient: "clock", "gap", "roll", "mainchat".
*/


// ------------------------------------------------------------- crossfire

/*
	One bot answering another.

	Strictly one hop: the reply is emitted through bot_say_crossfire, which
	never rolls for a reply of its own.  Without that hard stop, bots replying
	to bots is a loop with no exit -- and unlike the player-chat path there is
	no is_bot() guard to fall back on, because here both ends are meant to be
	bots.
*/

// -------------------------------------------------------- social handlers

// -------------------------------------------------------------- streamer

/*
	The Streamer narrates.  It is capped at one per match and only appears in
	some matches at all (see _bot_personality), because the joke is a running
	commentary and two of them talking over each other is just noise.

	It talks on a timer rather than off events, which is the point: a streamer
	fills silence.
*/


/*
	The learned-hotspot events.  Deliberately vague about *where* -- the bots
	have a position, not a callout name, and "that corner" is what a person
	would say anyway.
*/


/*
	The team changed its loadout to counter you.
*/


/* Actual engine/event callbacks capture these values synchronously, before any
   delay. Connection identity is authority; names, teams and relation are values. */
banter_context( actor )
{
	return banter_port_call( 4, actor );
}

banter_live( ctx )
{
	return banter_port_live( ctx );
}

// Debug level 2 distinguishes a live service tick with no classed actors
// from a failed native offer or drain. It does not enqueue or send anything.

banter_killed( victim, attacker, mod, weapon )
{
	return banter_port_call( 6, victim, attacker, mod, weapon );
}

banter_human_say( message, player )
{
	if ( banter_try_bug_bookmark( message, player ) )
	{
		return undefined;
	}
	return banter_port_call( 7, message, player );
}

/*
	Playtester feedback hook (Release Plan Sec 5): typing "!bug <note>" in chat logs
	level.time, map, mode, player position, viewed/nearest bot slot, and note into
	console/g_log so bwded-host.exe can slice +-45 s around each bookmark on match end.
*/
banter_try_bug_bookmark( message, player )
{
	if ( !isdefined( message ) || !isdefined( player ) || !isplayer( player ) || player is_bot() )
	{
		return false;
	}

	raw = "" + message;
	start = 0;
	while ( start < raw.size && getsubstr( raw, start, start + 1 ) == " " )
	{
		start++;
	}
	if ( raw.size - start < 4 )
	{
		return false;
	}
	if ( tolower( getsubstr( raw, start, start + 4 ) ) != "!bug" )
	{
		return false;
	}
	if ( raw.size - start > 4 && getsubstr( raw, start + 4, start + 5 ) != " " )
	{
		return false;
	}

	note_at = start + 4;
	while ( note_at < raw.size && getsubstr( raw, note_at, note_at + 1 ) == " " )
	{
		note_at++;
	}
	note = "no note";
	if ( note_at < raw.size )
	{
		note = getsubstr( raw, note_at, raw.size );
		if ( note.size > 120 )
		{
			note = getsubstr( note, 0, 120 );
		}
	}

	px = 0;
	py = 0;
	pz = 0;
	eye = ( 0, 0, 0 );
	fwd = ( 1, 0, 0 );
	if ( isdefined( player.origin ) )
	{
		px = int( player.origin[ 0 ] );
		py = int( player.origin[ 1 ] );
		pz = int( player.origin[ 2 ] );
		eye = player.origin + ( 0, 0, 56 );
		fwd = anglestoforward( player getplayerangles() );
	}

	viewed_slot = -1;
	viewed_dot = 0.90;
	near_slot = -1;
	near_dist = 999999;

	if ( isdefined( level.players ) )
	{
		for ( i = 0; i < level.players.size; i++ )
		{
			p = level.players[ i ];
			if ( !isdefined( p ) || !p is_bot() || !isdefined( p.origin ) )
			{
				continue;
			}
			delta = ( p.origin + ( 0, 0, 40 ) ) - eye;
			d = length( delta );
			if ( d < near_dist )
			{
				near_dist = d;
				near_slot = p getentitynumber();
			}
			if ( d > 1 && d < 2500 )
			{
				dot = vectordot( fwd, delta / d );
				if ( dot > viewed_dot )
				{
					viewed_dot = dot;
					viewed_slot = p getentitynumber();
				}
			}
		}
	}

	bot_slot = near_slot;
	bot_ref = "nearest";
	if ( viewed_slot >= 0 )
	{
		bot_slot = viewed_slot;
		bot_ref = "viewed";
	}
	else if ( bot_slot < 0 )
	{
		bot_ref = "none";
	}

	BotBuiltinPrintConsole( "Bot Warfare bookmark: t " + gettime() +
		" map " + getdvar( "mapname" ) +
		" mode " + getdvar( "g_gametype" ) +
		" pos " + px + "," + py + "," + pz +
		" bot " + bot_slot +
		" ref " + bot_ref +
		" note " + note );
	player iprintln( "Bug bookmark saved." );
	return true;
}

/*
	Each care package's capture (stock notifies the crate "captured" with its taker): the owner's and the taker's
	lines below, and the owner's crate_cap bot event (the squad probe counts it). The crate's landing is stock's own
	fact, its mode (cratesetupforuse at physics_finished), which the crate offers read; this only waits for a taker.
*/
banter_crate_watch()
{
	level endon( "game_ended" );
	found = [];

	for ( ;; )
	{
		wait 1;
		found = getentarray( "care_package", "targetname" );

		for ( i = 0; i < found.size; i++ )
		{
			if ( isdefined( found[ i ] ) && !isdefined( found[ i ].bot_taker_watch ) )
			{
				found[ i ].bot_taker_watch = true;
				found[ i ] thread banter_crate_taken();
			}
		}
	}
}

banter_crate_taken()
{
	self endon( "death" );
	self waittill( "captured", taker );
	banter_crate_captured( self.owner, taker );

	if ( isdefined( self.owner ) && self.owner is_bot() )
	{
		self.owner BotNotifyBotEvent( "crate_cap", "captured", self, taker );
	}
}

banter_crate_captured( owner, capturer )
{
	return banter_port_call( 11, owner, capturer );
}


// Connection capture can start a disconnect witness. Keep it synchronous,
// before any draw, even for a named event that ultimately makes no offer.
banter_event( msg, a, b, c, d, e, f, g )
{
	return banter_port_call( 8, self, msg, a, b, c );
}

banter_contact( ctx, contact )
{
	return banter_port_call( 9, ctx, contact );
}

banter_contact_live( contact )
{
    return isdefined( contact ) && isdefined( self.bot_body ) && self.bot_body.size >= 9 && self.bot_body[ 8 ];
}


banter_weapon_fired( weapon )
{
	return banter_port_call( 10, self );
}

/*
    F11: plain commands and receipts. The stock method runs in this GSC
    thread; none of the DLL's call frames is live across it. Keep the
    callback operands and any borrowed views rooted through the receipt.
*/
banter_port_init()
{
    if ( isdefined( level.bot_banter_epoch ) ) return;
    level thread banter_port_open();
    level thread banter_port_finish();
}

banter_port_defaults( keys )
{
    for ( i = 0; i < keys.size; i++ )
        if ( getdvar( keys[ i ][ 0 ] ) == "" ) setdvar( keys[ i ][ 0 ], keys[ i ][ 1 ] );
    level.bot_banter_keys = keys;
}

banter_port_open()
{
    if ( !banter_port_wire_ready() ) waittillframeend;
    if ( !banter_port_wire_ready() ) wait 0.05;
    if ( !banter_port_wire_ready() )
    {
        BotBuiltinPrintConsole( "Bot Warfare WARNING: chat lines: no botnav_op_v2; the bots say nothing" );
        return;
    }
    level.bot_banter_wire = level.bot_builtins[ "botnav_op_v2" ];
    keys = [[ level.bot_banter_wire ]]( 680 /* botchat_session_v1 */, 0, 14 );
    if ( !isdefined( keys ) )
    {
        BotBuiltinPrintConsole( "Bot Warfare WARNING: the chat DLL or adapter cannot supply the native banter session" );
        return;
    }
    banter_port_defaults( keys );
    level.bot_banter_epoch = [[ level.bot_banter_wire ]]( 680 /* botchat_session_v1 */, 0 );
    if ( !isdefined( level.bot_banter_epoch ) ) return;
    banter_port_call( 15 );
    level thread banter_s3_loop();
    level thread banter_s3_chem_start();
    level thread banter_s3_killcam_watch();
    if ( isdefined( level.gametype ) && level.gametype == "sd" )
        level thread banter_s3_sd_watch();
    while ( isdefined( level.bot_banter_epoch ) )
    {
        banter_port_call( 1 );
        wait 0.05;
    }
}

banter_port_wire_ready()
{
    return isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] );
}

banter_port_call( op, a, b, c, d, e )
{
    if ( !isdefined( level.bot_banter_epoch ) ) return undefined;
    wire = level.bot_banter_wire;
    epoch = level.bot_banter_epoch;
    r = [[ wire ]]( 680 /* botchat_session_v1 */, epoch, op, level, game, a, b, c, d, e );
    held = [];
    while ( isdefined( r ) && r[ 0 ] )
    {
        v = undefined;
        switch ( r[ 0 ] )
        {
        case 1:
            v = banter_port_actor_view( r[ 2 ], r[ 3 ] );
            break;
        case 2:
            v = banter_port_stock_send( r );
            break;
        case 3:
            v = weaponclass( r[ 2 ] );
            break;
        case 4:
            v = maps\mp\bots\_bot_chat::bot_chat_stock_winner();
            break;
        case 5:
            BotPrintFields( r[ 2 ], r[ 3 ] );
            break;
        case 6:
            actor = r[ 2 ];
            v = int( ( !r[ 3 ] || actor maps\mp\bots\_bot_episode::episode_live( r[ 3 ] ) ) &&
                     actor banter_contact_live( r[ 4 ] ) );
            break;
        case 7:
            v = banter_port_settings();
            break;
        case 8:
            BotBuiltinPrintConsole( r[ 2 ] );
            break;
        case 9:
            v = banter_port_roster_view( r[ 2 ], r[ 3 ] );
            break;
        case 10:
            level.bot_banter_last_nuke = r[ 2 ];
            break;
        case 11:
            r[ 3 ][ 3 ] = spawnstruct();
            r[ 2 ].bot_suppression_chat = r[ 3 ];
            break;
        case 12:
            actor = r[ 2 ];
            actor.bot_contact_chat_next = r[ 3 ];
            lease = actor.bot_suppression_chat;
            if ( isdefined( r[ 4 ] ) && isdefined( lease ) && lease[ 3 ] == r[ 4 ][ 3 ] ) actor.bot_suppression_chat = undefined;
            break;
        }
        held[ held.size ] = v;
        r = [[ wire ]]( 680 /* botchat_session_v1 */, epoch, 2, r[ 1 ], v, held );
    }
    if ( isdefined( r ) ) return r[ 1 ];
    return undefined;
}

banter_port_roster_view( players, bind )
{
    count = players.size;
    views = [ count ];
    for ( i = 0; i < count; i++ )
        views[ i + 1 ] = banter_port_actor_view( players[ i ], bind );
    return views;
}

banter_port_actor_view( actor, bind )
{
    if ( !isdefined( actor ) || !isplayer( actor ) ) return undefined;
    conn = actor.bot_lobby_connection;
    bot = maps\mp\bots\_bot_lobby::lobby_bot( actor );
    if ( bind == 2 && isdefined( actor.name ) || bind == 1 && bot ) conn = maps\mp\bots\_bot_lobby::lobby_connection( actor );
    lobby = undefined;
    if ( isdefined( level.bot_lobby_state ) ) lobby = level.bot_lobby_state.key;
    is_unc = 0;
    if ( bot ) is_unc = int( actor maps\mp\bots\_bot_difficulty::diff_bot_unc_roster() );
    return [ actor getentitynumber(), actor.name, actor.team, conn, bot, actor BotPersonality(),
             actor.bot_classes_built, actor.bot_mood, is_unc, actor.bot_nemesis, isreallyalive( actor ),
             actor maps\mp\bots\_bot_episode::episode_id(), actor, lobby, actor.bot_banter_last,
             actor.bot_suppression_chat, actor.bot_contact_chat_next ];
}

banter_port_stock_send( r )
{
    actor = r[ 2 ];
    if ( getdvarfloat( "bots_main_chat" ) <= 0 ) return false;
    if ( r[ 4 ] ) actor sayteam( r[ 3 ] );
    else actor sayall( r[ 3 ] );
    if ( r[ 5 ] ) actor.bot_banter_last = gettime();
    return true;
}

banter_port_settings()
{
    result = [];
    keys = level.bot_banter_keys;
    for ( i = 0; i < keys.size; i++ )
    {
        if ( keys[ i ][ 2 ] ) result[ i ] = getdvarfloat( keys[ i ][ 0 ] );
        else result[ i ] = getdvarint( keys[ i ][ 0 ] );
    }
    return result;
}

banter_port_finish()
{
    level waittill( "game_ended", winner );
    banter_port_call( 3, winner );
}

banter_port_live( ctx )
{
    live = banter_port_call( 5, ctx );
    return isdefined( live ) && live;
}

banter_port_note_death( mod, weap )
{
    self.bot_death_cause = banter_port_call( 12, mod, weap );
}

banter_port_callout( key, fill, family )
{
    r = banter_port_call( 13, self, key, fill, family );
    self.bot_callout_why = "nostore";
    if ( !isdefined( r ) ) return false;
    self.bot_callout_why = r[ 1 ];
    return r[ 0 ];
}

/*
    Native-wire banter hooks (crush/flirt/idle + 1-hop crush_reply, 7 bot-to-bot chemistry
    hooks, and pre-match Lobby Chemistry cue). Kept outside nativecut.json so
    they survive --shorten builds and query the native botchat table directly.
*/
banter_s3_wire()
{
    if ( isdefined( level.bot_banter_wire ) ) return level.bot_banter_wire;
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
        return level.bot_builtins[ "botnav_op_v2" ];
    return undefined;
}

banter_s3_pool( actor )
{
    p = actor BotPersonality();
    if ( isdefined( p ) )
    {
        pp = BotPF( p, "pool" );
        if ( isdefined( pp ) && pp != "" ) return pp;
    }
    return "generic";
}

banter_bot_team( actor )
{
    if ( !isdefined( actor ) ) return undefined;
    if ( isdefined( actor.pers ) && isdefined( actor.pers[ "team" ] ) &&
         ( actor.pers[ "team" ] == "axis" || actor.pers[ "team" ] == "allies" ) )
        return actor.pers[ "team" ];
    if ( isdefined( actor.team ) && ( actor.team == "axis" || actor.team == "allies" ) )
        return actor.team;
    return undefined;
}

banter_chem_scale( team )
{
    if ( !getdvarint( "bots_banter" ) || getdvarfloat( "bots_main_chat" ) <= 0 ) return 0.0;
    if ( !isdefined( team ) && isdefined( self ) && isplayer( self ) )
        team = banter_bot_team( self );
    s = maps\mp\bots\_bot_personality::bot_chem_banter_scale( team );
    if ( !isdefined( s ) ) return 1.0;
    if ( s <= 0.0 ) return 0.0;
    if ( s < 0.5 ) s = 0.5;
    if ( s > 1.8 ) s = 1.8;
    return s;
}

banter_s3_try_say( actor, event, fill, allow_ending )
{
    if ( !isdefined( actor ) || !isplayer( actor ) || !actor is_bot() ) return 0;
    scale = banter_chem_scale( banter_bot_team( actor ) );
    if ( scale <= 0.0 ) return 0;
    if ( !allow_ending && isdefined( level.gameended ) && level.gameended ) return 0;
    wire = banter_s3_wire();
    if ( !isdefined( wire ) ) return 0;

    now = gettime();
    personal_ms = getdvarint( "bots_banter_cooldown" ) * 1000;
    if ( personal_ms < 0 ) personal_ms = 0;
    if ( personal_ms > 0 )
    {
        personal_ms = int( personal_ms / scale );
        if ( personal_ms < 1000 ) personal_ms = 1000;
    }
    if ( isdefined( actor.bot_banter_last ) && now - actor.bot_banter_last < personal_ms ) return 0;

    global_ms = getdvarint( "bots_banter_global_cooldown" ) * 1000;
    if ( global_ms < 2000 ) global_ms = 2000;
    global_ms = int( global_ms / scale );
    if ( global_ms < 2000 ) global_ms = 2000;
    if ( isdefined( level.bot_s3_only_last ) && now - level.bot_s3_only_last < global_ms ) return 2;

    if ( isdefined( fill ) && fill == "" ) fill = undefined;
    pool = banter_s3_pool( actor );
    if ( actor maps\mp\bots\_bot_difficulty::diff_bot_unc_roster() && randomint( 100 ) < 70 )
    {
        un = [[ wire ]]( 681 /* botchat_count_v1 */, "unc_" + event );
        if ( isdefined( un ) && un > 0 ) pool = "unc";
    }
    pick = [[ wire ]]( 683 /* botchat_pick_v1 */, event, pool, 0, now, 0 );
    if ( !isdefined( pick ) || !isarray( pick ) || pick.size < 2 ) return 0;

    key = pick[ 0 ];
    idx = pick[ 1 ];
    if ( isdefined( level.bot_s3_last_key ) && level.bot_s3_last_key == key &&
         isdefined( level.bot_s3_last_idx ) && level.bot_s3_last_idx == idx )
    {
        retry = [[ wire ]]( 683 /* botchat_pick_v1 */, event, pool, 0, now, 0 );
        if ( isdefined( retry ) && isarray( retry ) && retry.size >= 2 )
        {
            key = retry[ 0 ];
            idx = retry[ 1 ];
        }
    }

    if ( isdefined( fill ) ) line = [[ wire ]]( 682 /* botchat_line_v1 */, key, idx, fill );
    else line = [[ wire ]]( 682 /* botchat_line_v1 */, key, idx );
    if ( !isdefined( line ) || line == "" ) return 0;

    actor sayall( line );
    actor.bot_banter_last = now;
    level.bot_s3_only_last = now;
    level.bot_s3_last_key = key;
    level.bot_s3_last_idx = idx;
    if ( getdvarint( "bots_chat_debug" ) )
        BotBuiltinPrintConsole( "Bot Warfare chat sent: all bytes " + line.size + " s3 " + event + " key " + key );
    return 1;
}

banter_s3_commit_meta( actor, meta )
{
    if ( !isdefined( meta ) || !isdefined( meta.kind ) ) return;
    now = gettime();
    if ( meta.kind == "rival" )
    {
        if ( !isdefined( level.bot_s3_rival_cd ) ) level.bot_s3_rival_cd = [];
        level.bot_s3_rival_cd[ meta.pkey ] = now + 45000;
    }
    else if ( meta.kind == "save" )
    {
        if ( isdefined( actor ) && isplayer( actor ) )
            actor.bot_s3_save_cd = now + 20000;
    }
    else if ( meta.kind == "trade" )
    {
        if ( isdefined( actor ) && isplayer( actor ) &&
             isdefined( actor.bot_s3_killed_at ) && actor.bot_s3_killed_at == meta.killed_at )
            actor.bot_s3_traded = true;
    }
    else if ( meta.kind == "hype" )
    {
        t = meta.target;
        if ( isdefined( t ) && isplayer( t ) &&
             isdefined( t.bot_s3_spawn_time ) && t.bot_s3_spawn_time == meta.spawn_time )
        {
            if ( meta.milestone == 5 ) t.bot_s3_hype_5 = true;
            else if ( meta.milestone == 10 ) t.bot_s3_hype_10 = true;
        }
    }
    else if ( meta.kind == "self_fail" )
    {
        if ( isdefined( actor ) && isplayer( actor ) )
            actor.bot_s3_selffail_cd = now + 30000;
    }
    else if ( meta.kind == "choke" )
    {
        level.bot_s3_choke_done = true;
    }
    else if ( meta.kind == "crush" )
    {
        if ( isdefined( actor ) && isplayer( actor ) )
            actor.bot_s3_flirt_did = true;
    }
}

banter_s3_clear_pending( actor, meta )
{
    if ( !isdefined( meta ) || !isdefined( meta.kind ) ) return;
    if ( meta.kind == "rival" )
    {
        if ( isdefined( level.bot_s3_rival_pend ) ) level.bot_s3_rival_pend[ meta.pkey ] = 0;
    }
    else if ( meta.kind == "save" )
    {
        if ( isdefined( actor ) && isplayer( actor ) ) actor.bot_s3_save_pend = 0;
    }
    else if ( meta.kind == "trade" )
    {
        if ( isdefined( actor ) && isplayer( actor ) ) actor.bot_s3_trade_pend = 0;
    }
    else if ( meta.kind == "hype" )
    {
        t = meta.target;
        if ( isdefined( t ) && isplayer( t ) )
        {
            if ( meta.milestone == 5 ) t.bot_s3_hype_5_pend = 0;
            else if ( meta.milestone == 10 ) t.bot_s3_hype_10_pend = 0;
        }
    }
    else if ( meta.kind == "self_fail" )
    {
        if ( isdefined( actor ) && isplayer( actor ) ) actor.bot_s3_selffail_pend = 0;
    }
    else if ( meta.kind == "choke" )
    {
        level.bot_s3_choke_pend = 0;
    }
}

banter_s3_queue( actor, event, chance, fill, delay, allow_crossfire, allow_ending, reply_actor, reply_event, reply_chance, meta )
{
    if ( !isdefined( actor ) || !isplayer( actor ) || !actor is_bot() )
    {
        banter_s3_clear_pending( actor, meta );
        return;
    }
    scale = banter_chem_scale( banter_bot_team( actor ) );
    if ( scale <= 0.0 ||
         ( !allow_ending && isdefined( level.gameended ) && level.gameended ) ||
         !isdefined( banter_s3_wire() ) )
    {
        banter_s3_clear_pending( actor, meta );
        return;
    }
    if ( chance < 100 )
    {
        eff_chance = int( chance * scale );
        if ( eff_chance < 1 ) eff_chance = 1;
        if ( eff_chance > 100 ) eff_chance = 100;
        if ( eff_chance < 100 && randomint( 100 ) >= eff_chance )
        {
            banter_s3_clear_pending( actor, meta );
            return;
        }
    }
    level thread banter_s3_deliver( actor, event, fill, delay, allow_crossfire, allow_ending, reply_actor, reply_event, reply_chance, meta );
}

banter_s3_deliver( actor, event, fill, delay, allow_crossfire, allow_ending, reply_actor, reply_event, reply_chance, meta )
{
    actor endon( "disconnect" );
    if ( !allow_ending ) level endon( "game_ended" );
    if ( delay > 0 ) wait delay;
    res = banter_s3_try_say( actor, event, fill, allow_ending );
    if ( res == 2 )
    {
        wait 1.2;
        res = banter_s3_try_say( actor, event, fill, allow_ending );
    }
    banter_s3_clear_pending( actor, meta );
    if ( res != 1 ) return;

    banter_s3_commit_meta( actor, meta );

    if ( isdefined( reply_actor ) && isplayer( reply_actor ) && reply_actor != actor &&
         isdefined( reply_event ) && isdefined( actor.name ) && actor.name != "" )
    {
        banter_s3_queue( reply_actor, reply_event, reply_chance, actor.name,
            randomfloatrange( 2.1, 3.6 ), false, allow_ending, undefined, undefined, 0, undefined );
    }
    else if ( allow_crossfire && getdvarint( "bots_banter_crossfire" ) )
    {
        level thread banter_s3_crossfire( actor, event );
    }
}

banter_s3_crossfire_topic( ev )
{
    if ( !isdefined( ev ) ) return undefined;
    if ( ev == "smalltalk" ) return "crossfire_smalltalk";
    if ( ev == "multikill" || ev == "streak_hype" ) return "crossfire_hot";
    if ( ev == "self_fail" ) return "crossfire_tilted";
    if ( ev == "rival_callout" ) return "crossfire_rival";
    return undefined;
}

banter_s3_crossfire( speaker, source_event )
{
    level endon( "game_ended" );
    if ( !isdefined( speaker ) || !isplayer( speaker ) || !isdefined( speaker.name ) || speaker.name == "" ) return;
    if ( !isdefined( level.bots ) || level.bots.size < 2 ) return;
    if ( !getdvarint( "bots_banter" ) || getdvarfloat( "bots_main_chat" ) <= 0 ) return;
    base_cf = getdvarint( "bots_banter_crossfire_chance" );
    if ( base_cf <= 0 ) return;

    cands = [];
    for ( i = 0; i < level.bots.size; i++ )
    {
        b = level.bots[ i ];
        if ( !isdefined( b ) || !isplayer( b ) || b == speaker ) continue;
        if ( !isdefined( b.bot_classes_built ) || !b.bot_classes_built ) continue;
        cands[ cands.size ] = b;
    }
    if ( !cands.size ) return;

    cand = cands[ randomint( cands.size ) ];
    scale = banter_chem_scale( banter_bot_team( cand ) );
    if ( scale <= 0.0 ) return;
    cf_chance = int( base_cf * scale );
    if ( cf_chance <= 0 ) return;
    if ( cf_chance > 100 ) cf_chance = 100;
    if ( randomint( 100 ) >= cf_chance ) return;
    mate = level.teambased && isdefined( cand.team ) && isdefined( speaker.team ) && cand.team == speaker.team;
    ev = "crossfire";
    if ( mate ) ev = "crossfire_mate";
    topic = banter_s3_crossfire_topic( source_event );
    wire = banter_s3_wire();
    if ( isdefined( topic ) && isdefined( wire ) && randomint( 100 ) < 70 )
    {
        tn = [[ wire ]]( 681 /* botchat_count_v1 */, "generic_" + topic );
        if ( isdefined( tn ) && tn > 0 ) ev = topic;
    }
    banter_s3_queue( cand, ev, 100, speaker.name, randomfloatrange( 2.1, 3.6 ), false, false, undefined, undefined, 0, undefined );
}

banter_s3_is_serious_crush( p )
{
    if ( !isdefined( p ) ) return false;
    return p == "sweat" || p == "camper" || p == "heavy" || p == "sniper" || p == "marksman";
}

banter_s3_pick_crush( actor )
{
    if ( !isdefined( level.bots ) || level.bots.size < 2 ) return undefined;
    tier1 = [];
    tier2 = [];
    tier3 = [];
    for ( i = 0; i < level.bots.size; i++ )
    {
        b = level.bots[ i ];
        if ( !isdefined( b ) || !isplayer( b ) || b == actor ) continue;
        if ( !isdefined( b.name ) || b.name == "" ) continue;
        enemy = !level.teambased || !isdefined( b.team ) || !isdefined( actor.team ) || b.team != actor.team;
        if ( enemy && banter_s3_is_serious_crush( b BotPersonality() ) ) tier1[ tier1.size ] = b;
        else if ( enemy ) tier2[ tier2.size ] = b;
        else tier3[ tier3.size ] = b;
    }
    if ( tier1.size ) return tier1[ randomint( tier1.size ) ];
    if ( tier2.size ) return tier2[ randomint( tier2.size ) ];
    if ( tier3.size ) return tier3[ randomint( tier3.size ) ];
    return undefined;
}

banter_s3_loop()
{
    level endon( "game_ended" );
    while ( isdefined( level.bot_banter_epoch ) )
    {
        wait 0.5;
        if ( !isdefined( level.bots ) || !getdvarint( "bots_banter" ) ) continue;
        now = gettime();
        for ( i = 0; i < level.bots.size; i++ )
        {
            b = level.bots[ i ];
            if ( !isdefined( b ) || !isplayer( b ) || !isdefined( b.bot_classes_built ) || !b.bot_classes_built ) continue;

            p = b BotPersonality();
            if ( isdefined( p ) && p == "femboy" )
            {
                if ( !isdefined( b.bot_s3_femboy_greeted ) && isreallyalive( b ) )
                {
                    b.bot_s3_femboy_greeted = true;
                    banter_s3_queue( b, "start", 100, undefined, randomfloatrange( 2.0, 4.5 ), true, false, undefined, undefined, 0, undefined );
                }
                if ( !isdefined( b.bot_s3_flirt_next ) )
                    b.bot_s3_flirt_next = now + randomintrange( 14000, 22000 );
                if ( now >= b.bot_s3_flirt_next )
                {
                    b.bot_s3_flirt_next = now + randomintrange( 18000, 32000 );
                    if ( isreallyalive( b ) )
                    {
                        crush = b.bot_s3_crush;
                        if ( !isdefined( crush ) || !isplayer( crush ) || crush == b ||
                             !isdefined( crush.name ) || crush.name == "" )
                        {
                            crush = banter_s3_pick_crush( b );
                            b.bot_s3_crush = crush;
                        }
                        if ( isdefined( crush ) && ( !isdefined( b.bot_s3_flirt_did ) || randomint( 100 ) < 70 ) )
                        {
                            cmeta = spawnstruct();
                            cmeta.kind = "crush";
                            banter_s3_queue( b, "crush", 95, crush.name, 0, false, false, crush, "crush_reply", 85, cmeta );
                        }
                        else
                        {
                            banter_s3_queue( b, "idle", 95, undefined, 0, true, false, undefined, undefined, 0, undefined );
                        }
                    }
                }
            }

            if ( !( isdefined( b.bot_s3_smalltalk_rolled ) && b.bot_s3_smalltalk_rolled ) &&
                 isreallyalive( b ) && isdefined( b.bot_s3_spawn_time ) && now - b.bot_s3_spawn_time >= 45000 )
            {
                if ( !isdefined( b.bot_s3_combat_at ) || now - b.bot_s3_combat_at >= 15000 )
                {
                    b.bot_s3_smalltalk_rolled = true;
                    banter_s3_queue( b, "smalltalk", 8, undefined, randomfloatrange( 0.5, 1.5 ), true, false, undefined, undefined, 0, undefined );
                }
            }
        }
    }
}

banter_s3_chem_fits( cid, p )
{
    if ( !isdefined( p ) ) return false;
    if ( cid == 1 ) return p == "rusher" || p == "pointman" || p == "lurker" || p == "sweat";
    if ( cid == 2 ) return p == "rifleman" || p == "marksman" || p == "heavy" || p == "camper" || p == "sniper";
    if ( cid == 3 ) return p == "loudmouth" || p == "gremlin" || p == "rambo" || p == "femboy" || p == "demolitionist";
    if ( cid == 4 ) return p == "heavy" || p == "pointman" || p == "rifleman" || p == "camper" || p == "rusher";
    return false;
}

banter_s3_chem_start()
{
    level endon( "game_ended" );
    ready = false;
    for ( ticks = 0; ticks < 40; ticks++ )
    {
        if ( isdefined( level.bots ) )
        {
            for ( i = 0; i < level.bots.size; i++ )
            {
                b = level.bots[ i ];
                if ( isdefined( b ) && isplayer( b ) && isdefined( b.bot_classes_built ) && b.bot_classes_built &&
                     isdefined( b.bot_name_picked ) && b.bot_name_picked )
                {
                    ready = true;
                    break;
                }
            }
        }
        if ( ready ) break;
        wait 0.5;
    }
    if ( !ready ) return;

    wait randomfloatrange( 1.5, 3.5 );
    if ( !isdefined( level.bots ) || !getdvarint( "bots_banter" ) ) return;
    cid = maps\mp\bots\_bot_personality::bot_chem_id();
    if ( cid < 1 || cid > 4 ) return;

    wire = banter_s3_wire();
    if ( !isdefined( wire ) ) return;

    preferred = [];
    fallback = [];
    for ( i = 0; i < level.bots.size; i++ )
    {
        b = level.bots[ i ];
        if ( !isdefined( b ) || !isplayer( b ) || !isdefined( b.bot_classes_built ) || !b.bot_classes_built ) continue;
        fallback[ fallback.size ] = b;
        if ( banter_s3_chem_fits( cid, b BotPersonality() ) ) preferred[ preferred.size ] = b;
    }
    if ( preferred.size ) actor = preferred[ randomint( preferred.size ) ];
    else if ( fallback.size ) actor = fallback[ randomint( fallback.size ) ];
    else return;

    pool = banter_s3_pool( actor );
    ev = "start";
    own_n = [[ wire ]]( 681 /* botchat_count_v1 */, pool + "_start" );
    if ( !( isdefined( own_n ) && own_n > 0 ) && isdefined( level.gametype ) )
    {
        gt_n = [[ wire ]]( 681 /* botchat_count_v1 */, "generic_start_" + level.gametype );
        if ( isdefined( gt_n ) && gt_n > 0 ) ev = "start_" + level.gametype;
    }
    banter_s3_queue( actor, ev, 100, undefined, 0, true, false, undefined, undefined, 0, undefined );
}

banter_s3_killcam_watch()
{
    level waittill( "game_ended" );
    if ( !getdvarint( "bots_banter" ) || getdvarfloat( "bots_main_chat" ) <= 0 ) return;

    shown = false;
    for ( ticks = 0; ticks < 40; ticks++ )
    {
        if ( isdefined( level.showingfinalkillcam ) && level.showingfinalkillcam )
        {
            shown = true;
            break;
        }
        wait 0.25;
    }
    if ( !shown || !isdefined( level.bots ) || !level.bots.size ) return;

    pref = [];
    any = [];
    for ( i = 0; i < level.bots.size; i++ )
    {
        b = level.bots[ i ];
        if ( !isdefined( b ) || !isplayer( b ) || !isdefined( b.bot_classes_built ) || !b.bot_classes_built ) continue;
        any[ any.size ] = b;
        arch = b BotPersonality();
        if ( isdefined( arch ) && ( arch == "loudmouth" || arch == "streamer" || arch == "quickscoper" ||
             arch == "gremlin" || arch == "sweat" || arch == "femboy" ) )
            pref[ pref.size ] = b;
    }
    actor = undefined;
    if ( pref.size && randomint( 100 ) < 65 ) actor = pref[ randomint( pref.size ) ];
    else if ( any.size ) actor = any[ randomint( any.size ) ];
    if ( !isdefined( actor ) ) return;

    banter_s3_queue( actor, "end_killcam", 85, undefined, randomfloatrange( 1.0, 2.8 ), false, true, undefined, undefined, 0, undefined );
}

banter_s3_sd_watch()
{
    level waittill( "game_ended" );
    if ( !( isdefined( level.bombexploded ) && level.bombexploded ) ) return;
    now = gettime();
    if ( isdefined( level.bot_s3_choke_done ) && level.bot_s3_choke_done ) return;
    if ( isdefined( level.bot_s3_choke_pend ) && now < level.bot_s3_choke_pend ) return;
    if ( !isdefined( game[ "defenders" ] ) || !isdefined( level.players ) || !isdefined( level.bots ) ) return;

    def_team = game[ "defenders" ];
    chokers = [];
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( isdefined( p ) && isplayer( p ) && isdefined( p.team ) && p.team == def_team && isreallyalive( p ) )
            chokers[ chokers.size ] = p;
    }
    if ( chokers.size != 1 || !isdefined( chokers[ 0 ].name ) || chokers[ 0 ].name == "" ) return;

    dead_bots = [];
    for ( i = 0; i < level.bots.size; i++ )
    {
        b = level.bots[ i ];
        if ( isdefined( b ) && isplayer( b ) && b != chokers[ 0 ] &&
             isdefined( b.team ) && b.team == def_team && !isreallyalive( b ) )
            dead_bots[ dead_bots.size ] = b;
    }
    if ( !dead_bots.size ) return;

    level.bot_s3_choke_pend = now + 5000;
    meta = spawnstruct();
    meta.kind = "choke";
    mate = dead_bots[ randomint( dead_bots.size ) ];
    banter_s3_queue( mate, "clutch_choke", 50, chokers[ 0 ].name, randomfloatrange( 0.8, 2.0 ), false, true, undefined, undefined, 0, meta );
}

banter_s3_watch_flash()
{
    self endon( "disconnect" );
    level endon( "game_ended" );
    for ( ;; )
    {
        self waittill( "flashbang", pos, amt_dist, amt_angle, attacker );
        if ( isdefined( attacker ) && attacker == self && isalive( self ) )
            self banter_s3_self_fail();
    }
}

banter_s3_self_fail()
{
    if ( !isdefined( self ) || !isplayer( self ) || !self is_bot() ) return;
    now = gettime();
    if ( isdefined( self.bot_s3_selffail_seen ) && now < self.bot_s3_selffail_seen ) return;
    self.bot_s3_selffail_seen = now + 500;
    if ( isdefined( self.bot_s3_selffail_cd ) && now < self.bot_s3_selffail_cd ) return;
    if ( isdefined( self.bot_s3_selffail_pend ) && now < self.bot_s3_selffail_pend ) return;
    if ( randomint( 100 ) >= 30 ) return;
    self.bot_s3_selffail_pend = now + 5000;
    meta = spawnstruct();
    meta.kind = "self_fail";
    banter_s3_queue( self, "self_fail", 100, undefined, randomfloatrange( 0.4, 1.2 ), false, false, undefined, undefined, 0, meta );
}

banter_s3_on_spawned()
{
    if ( !isdefined( self ) || !isplayer( self ) || !self is_bot() ) return;
    now = gettime();
    self.bot_s3_streak = 0;
    self.bot_s3_hype_5 = false;
    self.bot_s3_hype_10 = false;
    self.bot_s3_hype_5_pend = 0;
    self.bot_s3_hype_10_pend = 0;
    self.bot_s3_danger_by = undefined;
    self.bot_s3_spawn_time = now;

    if ( !isdefined( self.bot_s3_flash_watch ) )
    {
        self.bot_s3_flash_watch = true;
        self thread banter_s3_watch_flash();
    }

    rival = self.bot_s3_rival;
    pkey = self.bot_s3_rival_key;
    if ( !isdefined( rival ) || !isplayer( rival ) || rival == self || !isdefined( pkey ) ) return;
    if ( !isdefined( rival.name ) || rival.name == "" ) return;
    if ( level.teambased && isdefined( rival.team ) && isdefined( self.team ) && rival.team == self.team ) return;
    if ( isdefined( rival.bot_lobby_connection ) && rival.bot_lobby_connection.gone ) return;
    if ( !isdefined( level.bot_s3_pair_kills ) || !isdefined( level.bot_s3_pair_kills[ pkey ] ) ||
         level.bot_s3_pair_kills[ pkey ] < 2 ) return;

    // Unify respawn rival_callout with nemesis/head-to-head lead (no contradictions).
    is_nem = isdefined( self.bot_nemesis ) && self.bot_nemesis == rival;
    se = self getentitynumber();
    re = rival getentitynumber();
    r_kills = 0;
    s_kills = 0;
    if ( isdefined( level.bot_s3_pair_dir ) )
    {
        if ( isdefined( level.bot_s3_pair_dir[ re + "_" + se ] ) ) r_kills = level.bot_s3_pair_dir[ re + "_" + se ];
        if ( isdefined( level.bot_s3_pair_dir[ se + "_" + re ] ) ) s_kills = level.bot_s3_pair_dir[ se + "_" + re ];
    }
    if ( !is_nem && r_kills < 2 && r_kills <= s_kills ) return;

    if ( !isdefined( level.bot_s3_rival_cd ) ) level.bot_s3_rival_cd = [];
    if ( isdefined( level.bot_s3_rival_cd[ pkey ] ) && now < level.bot_s3_rival_cd[ pkey ] ) return;
    if ( !isdefined( level.bot_s3_rival_pend ) ) level.bot_s3_rival_pend = [];
    if ( isdefined( level.bot_s3_rival_pend[ pkey ] ) && now < level.bot_s3_rival_pend[ pkey ] ) return;
    if ( randomint( 100 ) >= 25 ) return;

    level.bot_s3_rival_pend[ pkey ] = now + 5000;
    meta = spawnstruct();
    meta.kind = "rival";
    meta.pkey = pkey;
    banter_s3_queue( self, "rival_callout", 100, rival.name, randomfloatrange( 0.8, 2.0 ), false, false, undefined, undefined, 0, meta );
}

banter_s3_on_damaged( attacker, damage, mod, weapon )
{
    if ( !isdefined( self ) || !isplayer( self ) || !self is_bot() ) return;
    now = gettime();
    self.bot_s3_combat_at = now;

    if ( isdefined( attacker ) && attacker == self )
    {
        if ( isdefined( weapon ) )
        {
            w = tolower( weapon );
            if ( issubstr( w, "flash_grenade" ) || issubstr( w, "concussion_grenade" ) ||
                 issubstr( w, "frag_grenade" ) || issubstr( w, "semtex" ) )
                self banter_s3_self_fail();
        }
        return;
    }

    if ( level.teambased && isalive( self ) && isdefined( self.health ) && self.health > 0 && self.health < 40 &&
         isdefined( attacker ) && isplayer( attacker ) && isdefined( attacker.team ) &&
         isdefined( self.team ) && attacker.team != self.team )
    {
        self.bot_s3_danger_by = attacker;
        self.bot_s3_danger_at = now;
    }
}

banter_s3_on_killed( victim, attacker, mod, weapon )
{
    if ( !isdefined( victim ) || !isplayer( victim ) ) return;
    now = gettime();
    victim.bot_s3_streak = 0;
    victim.bot_s3_hype_5 = false;
    victim.bot_s3_hype_10 = false;
    victim.bot_s3_danger_by = undefined;
    victim.bot_s3_combat_at = now;
    if ( !isdefined( victim.bot_s3_dstreak ) ) victim.bot_s3_dstreak = 0;
    victim.bot_s3_dstreak++;

    // 1. S&D clutch_choke: last alive teammate dies with bomb planted (1 per round max).
    if ( isdefined( level.gametype ) && level.gametype == "sd" &&
         isdefined( level.bombplanted ) && level.bombplanted &&
         !( isdefined( level.bombdefused ) && level.bombdefused ) &&
         !( isdefined( level.bot_s3_choke_done ) && level.bot_s3_choke_done ) &&
         !( isdefined( level.bot_s3_choke_pend ) && now < level.bot_s3_choke_pend ) &&
         isdefined( victim.team ) && isdefined( victim.name ) && victim.name != "" &&
         isdefined( level.players ) && isdefined( level.bots ) )
    {
        other_alive = 0;
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( isdefined( p ) && isplayer( p ) && p != victim &&
                 isdefined( p.team ) && p.team == victim.team && isreallyalive( p ) )
            {
                other_alive++;
                break;
            }
        }
        if ( !other_alive )
        {
            dead_bots = [];
            for ( i = 0; i < level.bots.size; i++ )
            {
                b = level.bots[ i ];
                if ( isdefined( b ) && isplayer( b ) && b != victim &&
                     isdefined( b.team ) && b.team == victim.team && !isreallyalive( b ) )
                    dead_bots[ dead_bots.size ] = b;
            }
            if ( dead_bots.size )
            {
                level.bot_s3_choke_pend = now + 5000;
                cmeta = spawnstruct();
                cmeta.kind = "choke";
                mate = dead_bots[ randomint( dead_bots.size ) ];
                banter_s3_queue( mate, "clutch_choke", 50, victim.name, randomfloatrange( 0.8, 2.0 ), false, true, undefined, undefined, 0, cmeta );
            }
        }
    }

    if ( !isdefined( attacker ) || !isplayer( attacker ) || attacker == victim ) return;
    if ( level.teambased && isdefined( attacker.team ) && isdefined( victim.team ) && attacker.team == victim.team ) return;
    attacker.bot_s3_combat_at = now;

    // 1b. Match-aware kill moments (first blood, rapid multikill, comeback off a death skid, longshot).
    prev_dstreak = 0;
    if ( isdefined( attacker.bot_s3_dstreak ) ) prev_dstreak = attacker.bot_s3_dstreak;
    attacker.bot_s3_dstreak = 0;

    if ( !isdefined( level.bot_s3_first_blood ) )
    {
        level.bot_s3_first_blood = true;
        if ( attacker is_bot() && isdefined( victim.name ) && victim.name != "" )
            banter_s3_queue( attacker, "first_blood", 55, victim.name, randomfloatrange( 0.7, 1.8 ), true, false, undefined, undefined, 0, undefined );
    }

    if ( attacker is_bot() )
    {
        if ( isdefined( attacker.bot_s3_rapid_at ) && now - attacker.bot_s3_rapid_at <= 4000 )
            attacker.bot_s3_rapid_n++;
        else
            attacker.bot_s3_rapid_n = 1;
        attacker.bot_s3_rapid_at = now;

        if ( attacker.bot_s3_rapid_n >= 2 && ( !isdefined( attacker.bot_s3_multi_cd ) || now >= attacker.bot_s3_multi_cd ) )
        {
            mchance = 25;
            if ( attacker.bot_s3_rapid_n >= 3 ) mchance = 65;
            if ( randomint( 100 ) < mchance )
            {
                attacker.bot_s3_multi_cd = now + 18000;
                banter_s3_queue( attacker, "multikill", 100, "" + attacker.bot_s3_rapid_n, randomfloatrange( 0.6, 1.5 ), true, false, undefined, undefined, 0, undefined );
            }
        }
        else if ( prev_dstreak >= 4 && ( !isdefined( attacker.bot_s3_comeback_cd ) || now >= attacker.bot_s3_comeback_cd ) )
        {
            attacker.bot_s3_comeback_cd = now + 25000;
            vname = undefined;
            if ( isdefined( victim.name ) && victim.name != "" ) vname = victim.name;
            banter_s3_queue( attacker, "comeback", 45, vname, randomfloatrange( 0.7, 1.8 ), false, false, undefined, undefined, 0, undefined );
        }
        else if ( isdefined( mod ) && ( mod == "MOD_RIFLE_BULLET" || mod == "MOD_PISTOL_BULLET" || mod == "MOD_HEAD_SHOT" ) &&
                  isdefined( attacker.origin ) && isdefined( victim.origin ) &&
                  distance( attacker.origin, victim.origin ) >= 1450 &&
                  ( !isdefined( attacker.bot_s3_long_cd ) || now >= attacker.bot_s3_long_cd ) )
        {
            if ( randomint( 100 ) < 30 )
            {
                attacker.bot_s3_long_cd = now + 25000;
                vname = undefined;
                if ( isdefined( victim.name ) && victim.name != "" ) vname = victim.name;
                banter_s3_queue( attacker, "longshot", 100, vname, randomfloatrange( 0.8, 1.8 ), true, false, undefined, undefined, 0, undefined );
            }
        }
    }

    // 2. Record victim death for future trade_thanks (1 per death max).
    if ( level.teambased && victim is_bot() )
    {
        victim.bot_s3_killed_by = attacker;
        victim.bot_s3_killed_at = now;
        victim.bot_s3_traded = false;
        victim.bot_s3_trade_pend = 0;
    }

    // 3. Track bot-vs-bot AND human-vs-bot pair kills (>= 2) for unified rival_callout.
    if ( victim is_bot() || attacker is_bot() )
    {
        ae = attacker getentitynumber();
        ve = victim getentitynumber();
        if ( ae < ve ) pkey = ae + "_" + ve;
        else pkey = ve + "_" + ae;
        if ( !isdefined( level.bot_s3_pair_kills ) ) level.bot_s3_pair_kills = [];
        if ( !isdefined( level.bot_s3_pair_kills[ pkey ] ) ) level.bot_s3_pair_kills[ pkey ] = 0;
        level.bot_s3_pair_kills[ pkey ]++;
        if ( !isdefined( level.bot_s3_pair_dir ) ) level.bot_s3_pair_dir = [];
        dkey = ae + "_" + ve;
        if ( !isdefined( level.bot_s3_pair_dir[ dkey ] ) ) level.bot_s3_pair_dir[ dkey ] = 0;
        level.bot_s3_pair_dir[ dkey ]++;
        if ( level.bot_s3_pair_kills[ pkey ] >= 2 )
        {
            if ( victim is_bot() )
            {
                victim.bot_s3_rival = attacker;
                victim.bot_s3_rival_key = pkey;
            }
            if ( attacker is_bot() )
            {
                attacker.bot_s3_rival = victim;
                attacker.bot_s3_rival_key = pkey;
            }
        }
    }

    // 4. streak_hype: 5- or 10-kill milestone by a teammate (bot OR human) -> 1 random live bot teammate.
    if ( level.teambased && isdefined( attacker.team ) &&
         isdefined( attacker.name ) && attacker.name != "" && isdefined( level.bots ) )
    {
        if ( !attacker is_bot() )
        {
            sp_t = now;
            if ( isdefined( attacker.lastspawntime ) ) sp_t = attacker.lastspawntime;
            if ( !isdefined( attacker.bot_s3_spawn_time ) || attacker.bot_s3_spawn_time != sp_t )
            {
                attacker.bot_s3_spawn_time = sp_t;
                attacker.bot_s3_streak = 0;
                attacker.bot_s3_hype_5 = false;
                attacker.bot_s3_hype_10 = false;
                attacker.bot_s3_hype_5_pend = 0;
                attacker.bot_s3_hype_10_pend = 0;
            }
        }
        if ( !isdefined( attacker.bot_s3_streak ) ) attacker.bot_s3_streak = 0;
        attacker.bot_s3_streak++;
        hype_ms = 0;
        if ( attacker.bot_s3_streak == 5 &&
             !( isdefined( attacker.bot_s3_hype_5 ) && attacker.bot_s3_hype_5 ) &&
             !( isdefined( attacker.bot_s3_hype_5_pend ) && now < attacker.bot_s3_hype_5_pend ) )
        {
            hype_ms = 5;
        }
        else if ( attacker.bot_s3_streak == 10 &&
                  !( isdefined( attacker.bot_s3_hype_10 ) && attacker.bot_s3_hype_10 ) &&
                  !( isdefined( attacker.bot_s3_hype_10_pend ) && now < attacker.bot_s3_hype_10_pend ) )
        {
            hype_ms = 10;
        }
        if ( hype_ms )
        {
            live_mates = [];
            for ( i = 0; i < level.bots.size; i++ )
            {
                b = level.bots[ i ];
                if ( isdefined( b ) && isplayer( b ) && b != attacker &&
                     isdefined( b.team ) && b.team == attacker.team && isreallyalive( b ) )
                    live_mates[ live_mates.size ] = b;
            }
            if ( live_mates.size )
            {
                if ( hype_ms == 5 ) attacker.bot_s3_hype_5_pend = now + 5000;
                else attacker.bot_s3_hype_10_pend = now + 5000;
                hmeta = spawnstruct();
                hmeta.kind = "hype";
                hmeta.target = attacker;
                hmeta.milestone = hype_ms;
                hmeta.spawn_time = attacker.bot_s3_spawn_time;
                mate = live_mates[ randomint( live_mates.size ) ];
                banter_s3_queue( mate, "streak_hype", 55, attacker.name, randomfloatrange( 0.8, 2.2 ), false, false, undefined, undefined, 0, hmeta );
            }
        }
    }

    // 5. trade_thanks (<= 4.0 s after death, 45%, 0.8-2.0 s, 1 per death max) and
    //    save_thanks (damaged < 40 HP within <= 2.5 s, 40%, 0.8-2.0 s, >= 20 s per-bot cooldown).
    if ( level.teambased && isdefined( attacker.team ) && isdefined( attacker.name ) &&
         attacker.name != "" && isdefined( level.bots ) )
    {
        trade_cands = [];
        save_cands = [];
        for ( i = 0; i < level.bots.size; i++ )
        {
            b = level.bots[ i ];
            if ( !isdefined( b ) || !isplayer( b ) || b == attacker ||
                 !isdefined( b.team ) || b.team != attacker.team ) continue;

            if ( isdefined( b.bot_s3_killed_by ) && b.bot_s3_killed_by == victim &&
                 isdefined( b.bot_s3_killed_at ) && now - b.bot_s3_killed_at <= 4000 &&
                 !( isdefined( b.bot_s3_traded ) && b.bot_s3_traded ) &&
                 !( isdefined( b.bot_s3_trade_pend ) && now < b.bot_s3_trade_pend ) )
            {
                trade_cands[ trade_cands.size ] = b;
            }

            if ( isreallyalive( b ) && isdefined( b.bot_s3_danger_by ) && b.bot_s3_danger_by == victim &&
                 isdefined( b.bot_s3_danger_at ) && now - b.bot_s3_danger_at <= 2500 &&
                 ( !isdefined( b.bot_s3_save_cd ) || now >= b.bot_s3_save_cd ) &&
                 !( isdefined( b.bot_s3_save_pend ) && now < b.bot_s3_save_pend ) )
            {
                save_cands[ save_cands.size ] = b;
            }
        }

        if ( trade_cands.size )
        {
            mate = trade_cands[ randomint( trade_cands.size ) ];
            mate.bot_s3_trade_pend = now + 5000;
            tmeta = spawnstruct();
            tmeta.kind = "trade";
            tmeta.killed_at = mate.bot_s3_killed_at;
            banter_s3_queue( mate, "trade_thanks", 45, attacker.name, randomfloatrange( 0.8, 2.0 ), false, false, undefined, undefined, 0, tmeta );
        }

        if ( save_cands.size )
        {
            mate = save_cands[ randomint( save_cands.size ) ];
            mate.bot_s3_danger_by = undefined;
            if ( randomint( 100 ) < 40 )
            {
                mate.bot_s3_save_pend = now + 5000;
                smeta = spawnstruct();
                smeta.kind = "save";
                banter_s3_queue( mate, "save_thanks", 100, attacker.name, randomfloatrange( 0.8, 2.0 ), false, false, undefined, undefined, 0, smeta );
            }
        }
    }
}

/*
    Rare, crisp tactical callouts on major mode shifts
    (strictly gated on bots_mode_strategy >= 1, bots_banter, bots_main_chat, and generous cooldowns).
*/
banter_mode_shift( team, kind )
{
    if ( getdvarint( "bots_mode_strategy" ) < 1 ) return;
    if ( !getdvarint( "bots_banter" ) || getdvarfloat( "bots_main_chat" ) <= 0 ) return;
    if ( isdefined( level.gameended ) && level.gameended ) return;
    if ( !isdefined( level.bots ) || !level.bots.size ) return;

    now = gettime();
    if ( !isdefined( level.bot_mode_chat_cd ) ) level.bot_mode_chat_cd = [];
    if ( !isdefined( level.bot_mode_chat_cnt ) ) level.bot_mode_chat_cnt = [];
    ckey = team + "_" + kind;
    if ( isdefined( level.bot_mode_chat_cnt[ ckey ] ) && level.bot_mode_chat_cnt[ ckey ] >= 2 ) return;
    if ( isdefined( level.bot_mode_chat_cd[ ckey ] ) && now < level.bot_mode_chat_cd[ ckey ] ) return;

    g_cd = getdvarint( "bots_banter_global_cooldown" ) * 1000;
    if ( g_cd < 12000 ) g_cd = 12000;
    if ( isdefined( level.bot_s3_only_last ) && now - level.bot_s3_only_last < g_cd ) return;

    // Roll rare chance so mode shifts feel natural rather than scripted every single flip.
    chance = 35;
    if ( kind == "last_survivor" ) chance = 75;
    if ( randomint( 100 ) >= chance )
    {
        level.bot_mode_chat_cd[ ckey ] = now + 20000;
        return;
    }

    p_cd = getdvarint( "bots_banter_cooldown" ) * 1000;
    if ( p_cd < 10000 ) p_cd = 10000;
    pref = [];
    any = [];
    for ( i = 0; i < level.bots.size; i++ )
    {
        b = level.bots[ i ];
        if ( !isdefined( b ) || !isplayer( b ) || !isreallyalive( b ) ) continue;
        if ( isdefined( team ) && team != "" && ( !isdefined( b.team ) || b.team != team ) ) continue;
        if ( isdefined( b.bot_banter_last ) && now - b.bot_banter_last < p_cd ) continue;
        arch = b maps\mp\bots\_bot_personality::bot_effective_personality();
        if ( arch == "bot" ) continue;
        any[ any.size ] = b;
        if ( arch == "teamplayer" || arch == "rifleman" || arch == "pointman" || arch == "heavy" )
            pref[ pref.size ] = b;
    }
    actor = undefined;
    if ( pref.size ) actor = pref[ randomint( pref.size ) ];
    else if ( any.size ) actor = any[ randomint( any.size ) ];
    if ( !isdefined( actor ) ) return;

    line = undefined;
    to_all = ( kind == "last_survivor" );
    wire = banter_s3_wire();
    if ( isdefined( wire ) )
    {
        pool = banter_s3_pool( actor );
        pick = [[ wire ]]( 683 /* botchat_pick_v1 */, "mode_" + kind, pool, 0, now, 0 );
        if ( isdefined( pick ) && isarray( pick ) && pick.size >= 2 )
            line = [[ wire ]]( 682 /* botchat_line_v1 */, pick[ 0 ], pick[ 1 ] );
    }
    if ( !isdefined( line ) || line == "" )
    {
        lines = undefined;
        if ( kind == "dom_hold2" )
            lines = [ "hold two flags, don't flip", "we got two, lock it down", "hold our two flags" ];
        else if ( kind == "ctf_standoff" )
            lines = [ "our flag's gone, protect carrier", "protect our carrier, get our flag back" ];
        else if ( kind == "hq_flood" )
            lines = [ "flood the HQ!", "push the HQ now" ];
        else if ( kind == "dz_shift" )
            lines = [ "new drop zone, rotate!", "move to the next drop zone" ];
        else if ( kind == "last_survivor" )
            lines = [ "last survivor!", "one left, swarm!" ];
        else if ( kind == "sd_def_wrap" )
            lines = [ "this lane's empty, wrapping behind", "nothing on my lane, flanking around", "all clear here, wrapping their back" ];
        else if ( kind == "sd_def_numbers" )
            lines = [ "we got numbers, collapse on them", "up in numbers, pinch them now", "man advantage, push in together" ];
        if ( !isdefined( lines ) || !lines.size ) return;
        line = lines[ randomint( lines.size ) ];
    }
    if ( to_all ) actor sayall( line );
    else actor sayteam( line );

    actor.bot_banter_last = now;
    level.bot_s3_only_last = now;
    level.bot_mode_chat_cd[ ckey ] = now + 45000;
    if ( !isdefined( level.bot_mode_chat_cnt[ ckey ] ) ) level.bot_mode_chat_cnt[ ckey ] = 1;
    else level.bot_mode_chat_cnt[ ckey ]++;
}
