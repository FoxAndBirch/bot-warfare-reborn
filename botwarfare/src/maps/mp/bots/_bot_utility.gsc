/*
	_bot_utility
	Author: INeedGames
	Date: 05/07/2021
	The shared functions for bots
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\gametypes\_hud_util;

/*
	Waits for the built-ins to be defined
*/


/*
	Prints to console without dev script on
*/

BotBuiltinPrintConsole( s )
{
    println( s );
    if ( getdvarint( "bots_log_mirror" ) ) logprint( s + "\n" );
}

BotPrintFields( tag, f )
{
	// The longest string a probe may build, the mirror's line feed included: 91 is the top
	// of the quarter-word class. The one place to change it.
	limit = 91 - 1;
	head = 12 + tag.size;
	total = head + 2;

	for ( i = 0; i < f.size; i++ )
	{
		total += f[ i ].size;
	}

	if ( total <= limit )
	{
		s = "Bot Warfare " + tag + ": ";

		for ( i = 0; i < f.size; i++ )
		{
			s += f[ i ];
		}

		BotPrintPiece( tag, s, limit );
		return;
	}

	// Room for fields: the first piece carries "+: " and a tail of at most 11 characters
	// (" ++99#99999"); a later one a prefix of at most 25 ("Bot Warfare +: #99999 99:").
	room1 = limit - head - 3 - 11;
	roomk = limit - 25;

	// The print guards itself: a field that could not sit in a piece by itself is cut into parts
	// that can. Only the first field can meet the first piece's smaller room with nothing before it.
	for ( i = 0; i < f.size; i++ )
	{
		if ( f[ i ].size > roomk || ( i == 0 && f[ i ].size > room1 ) )
		{
			f = BotFieldsFit( f, room1, roomk );
			break;
		}
	}

	pieces = 1;
	used = 0;
	room = room1;

	for ( i = 0; i < f.size; i++ )
	{
		if ( used > 0 && used + f[ i ].size > room )
		{
			pieces++;
			used = 0;
			room = roomk;
		}

		used += f[ i ].size;
	}

	if ( !isdefined( level.bot_piece_id ) )
	{
		level.bot_piece_id = randomint( 90000 );
	}

	level.bot_piece_id = ( level.bot_piece_id + 1 ) % 100000;
	id = level.bot_piece_id;
	k = 1;
	used = 0;
	room = room1;
	s = "Bot Warfare " + tag + "+: ";

	for ( i = 0; i < f.size; i++ )
	{
		if ( used > 0 && used + f[ i ].size > room )
		{
			if ( k == 1 )
			{
				s = s + " ++" + ( pieces - 1 ) + "#" + id;
			}

			BotPrintPiece( tag, s, limit );
			k++;
			used = 0;
			room = roomk;
			s = "Bot Warfare +: #" + id + " " + k + ":";
		}

		s += f[ i ];
		used += f[ i ].size;
	}

	BotPrintPiece( tag, s, limit );
}

BotPrintPiece( tag, s, limit )
{
	BotBuiltinPrintConsole( s );

	if ( s.size > limit )
	{
		BotBuiltinPrintConsole( "Bot Warfare longpiece: " + tag + " len " + s.size + " limit " + limit );
	}
}

BotFieldsFit( f, room1, roomk )
{
	out = [];

	for ( i = 0; i < f.size; i++ )
	{
		room = roomk;

		if ( i == 0 )
		{
			room = room1;
		}

		if ( room < 1 )
		{
			room = 1;
		}

		s = f[ i ];

		if ( s.size <= room )
		{
			out[ out.size ] = s;
			continue;
		}

		start = 0;

		while ( s.size - start > room )
		{
			end = start + room;

			for ( j = end; j > start; j-- )
			{
				if ( s[ j ] == "_" )
				{
					end = j;
					break;
				}
			}

			out[ out.size ] = getsubstr( s, start, end );
			start = end;
		}

		out[ out.size ] = getsubstr( s, start, s.size );
	}

	return out;
}

bot_wait_notify_or_timeout( name, t )
{
	self bot_wait_notify_or_timeout_inner( name, t );
}

bot_wait_notify_or_timeout_inner( name, t )
{
	if ( name != "death" )
	{
		self endon( "death" );
	}

	self endon( name );
	wait t;
}

is_bot()
{
	return maps\mp\bots\_bot_lobby::lobby_bot( self );
}

BotNotifyBotEvent_( msg, a, b, c, d, e, f, g, connection )
{
    self endon( "disconnect" );
    waittillframeend;
    if ( !isdefined( connection ) || connection.gone || !isdefined( self.bot_lobby_connection ) ||
        self.bot_lobby_connection != connection ) return;
    self bot_event_debug( msg, a, b, c, d, e, f, g );
    self notify( "bot_event", msg, a, b, c, d, e, f, g );
}

BotNotifyBotEvent( msg, a, b, c, d, e, f, g )
{
    self maps\mp\bots\_bot_banter::banter_event( msg, a, b, c, d, e, f, g );
    connection = maps\mp\bots\_bot_lobby::lobby_connection( self );
    self thread BotNotifyBotEvent_( msg, a, b, c, d, e, f, g, connection );
}

bot_same( a, b )
{
    if ( !isdefined( a ) || !isdefined( b ) ) return !isdefined( a ) && !isdefined( b );
    return a == b;
}

getThreat()
{
	if ( !isdefined( self.bot.target ) )
	{
		return undefined;
	}
	
	return self.bot.target.entity;
}

hasThreat()
{
	return ( isdefined( self getThreat() ) );
}

isDefusing()
{
	return ( isdefined( self.isdefusing ) && self.isdefusing );
}

isPlanting()
{
	return ( isdefined( self.isplanting ) && self.isplanting );
}

inLastStand()
{
	return ( isdefined( self.laststand ) && self.laststand ) ||
	       ( isdefined( self.infinalstand ) && self.infinalstand );
}

isStunned()
{
	return ( isdefined( self.concussionendtime ) && self.concussionendtime > gettime() );
}

isArtShocked()
{
	return ( isdefined( self.beingartilleryshellshocked ) && self.beingartilleryshellshocked );
}

bot_str( v )
{
	if ( !isdefined( v ) )
	{
		return "undef";
	}

	return "" + v;
}

bot_weapon_auto( weap )
{
	if ( weaponisauto( weap ) )
	{
		return true;
	}

	// the machine pistols the engine does not call auto (level.bots_fullautoguns, by base name)
	parts = strtok( weap, "_" );

	if ( parts.size < 2 )
	{
		return false;
	}

	return isdefined( level.bots_fullautoguns[ parts[ 1 ] ] );
}

getBotToKick()
{
	return maps\mp\bots\_bot_lobby::lobby_kick_candidate();
}

GetHostPlayer()
{
	return maps\mp\bots\_bot_lobby::lobby_host_player();
}

bot_wait_for_host()
{
	maps\mp\bots\_bot_lobby::lobby_wait_host();
}

getConeDot( to, from, dir )
{
	dirToTarget = vectornormalize( to - from );
	forward = anglestoforward( dir );
	return vectordot( dirToTarget, forward );
}

getBotArray()
{
	return maps\mp\bots\_bot_lobby::lobby_bots();
}

bot_bootstrap_live( p )
{
    if ( !isdefined( p ) || !isdefined( self.bot_episode_bootstrap ) || self.bot_episode_bootstrap != p ||
         !isdefined( p.kind ) || p.kind != "bootstrap" || !isdefined( p.life ) ||
         !self maps\mp\bots\_bot_episode::episode_live( p.life ) || !isdefined( p.used ) || p.used ||
         !isdefined( p.spawn_receipt ) || p.spawn_receipt != self.bot_spawn_receipt || !isdefined( self.bot ) ) return false;
    if ( isdefined( self.bot.ch_run ) || isdefined( self.bot.ch_hrun ) || isdefined( self.bot.script_goal_owner ) || isdefined( self.bot.script_goal ) ||
         isdefined( self.bot.use_owner ) || isdefined( self.bot.freeze_owner ) || isdefined( self.bot.lock_owner ) ||
         isdefined( self.bot.aim_owner ) || isdefined( self.bot.enemy_owner ) || isdefined( self.bot.stance ) ||
         isdefined( self.bot.walk_ticket ) || isdefined( self.bot.nav_leg ) || isdefined( self.bot.motor ) || isdefined( self.bot_link_ep ) ) return false;
    if ( isdefined( self.bot.keys ) )
    {
        keys = getarraykeys( self.bot.keys );
        for ( i = 0; i < keys.size; i++ ) if ( isdefined( self.bot.keys[ keys[ i ] ] ) ) return false;
    }
    return true;
}

bot_event_debug( msg, a, b, c, d, e, f, g )
{
	if ( !getdvarint( "bots_main_debug" ) ) return;
    mode = getdvarint( "bots_main_debug" );
    if ( !mode || ( mode < 2 && msg != "debug" ) ) return;
    if ( !self is_bot() ) return; // The removed listener was started only for bots.
    fields = [];
    fields[ 0 ] = self.name;
    fields[ 1 ] = ": ";
    if ( mode >= 2 )
    {
        if ( isstring( msg ) ) fields[ 2 ] = msg;
        else fields[ 2 ] = "" + msg;
        args = [];
        args[ 0 ] = a; args[ 1 ] = b; args[ 2 ] = c; args[ 3 ] = d;
        args[ 4 ] = e; args[ 5 ] = f; args[ 6 ] = g;
        // Undefined native array children are omitted: the payload width is seven.
        for ( i = 0; i < 7; i++ )
        {
            if ( !isdefined( args[ i ] ) || !isstring( args[ i ] ) ) continue;
            fields[ fields.size ] = ", ";
            fields[ fields.size ] = args[ i ];
        }
    }
    else
    {
        if ( isstring( a ) ) fields[ 2 ] = a;
        else fields[ 2 ] = "" + a;
    }
    BotPrintFields( "debug", fields );
}
