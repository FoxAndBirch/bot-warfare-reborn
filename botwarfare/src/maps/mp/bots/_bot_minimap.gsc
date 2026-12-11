#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

/*
	THE MINIMAP: what a player's minimap shows him, as the bots read it. One model, read by the intel board
	(_bot_intent), the chooser's look (_bot_choose) and each bot's own read on its senses tick (minimap_read).
	It replaces upstream Bot Warfare's per-bot scan and level watchers with an
	engine-faithful radar and jamming model so bots see the same minimap effects as players.

	A PORTABLE RADAR follows the engine's own dvars (registered by iw5mp.exe):
	every compassPortableRadarSweepTime ms (2000) a ring grows from the radar out to
	compassPortableRadarRadius (850 units), and an enemy is pinged when it reaches him; the ping shows where he
	was for compassRadarPingFadeTime s (4) ("How long an enemy is visible on the compass after it is detected by
	radar"). compassPortableRadarMinVelocity is 0, so standing still hides nobody. The ring is this file's reading
	of the compass's draw arithmetic (elapsed / sweep * radius), not of a detection routine. A ping belongs to the
	radar's side: its team, or in free-for-all its owner. Sources: a thrown radar (deployedportableradar), a
	Juggernaut's own (personalradar, on him), and the Team Defender flag's, on its carrier, which is its carrier's
	enemies' (stock tdef.gsc flagattachradar( var_3 )).

	A SCRAMBLER (and a remote UAV's jammer) jams an enemy's minimap fully within radarjamDistMin (350) and fades
	linearly to nothing at radarjamDistMax (800): the engine's intensity 1 - ( clamp( d, min, max ) - min ) /
	( max - min ) (radarjamSinCurve 0; 0x472920 in iw5mp.exe). Fully jammed, a minimap is dark; partly, a dot
	read through the static is that much less sure (the menus that draw it are not in the exe).

	Distances are 3D, as upstream's and stock's trackers measure them; the engine's own is not read. Assassin keeps
	a player off a radar's ping and Assassin Pro keeps his minimap through a jam, as upstream had them: the engine
	tests one perk bit (0x2000) for the jam, not yet named.
*/
minimap_init()
{
	if ( getdvar( "bots_hearing_v2" ) == "" )
	{
		setdvar( "bots_hearing_v2", 1 );
	}

	if ( getdvar( "bots_quiet_approach" ) == "" )
	{
		setdvar( "bots_quiet_approach", 1 );
	}

	level.bot_pings = [];
	level.bot_radar_sweeps = [];
	level.bot_jam = [];
	level thread minimap_ping_think();
	level thread minimap_jam_think();
	level thread briefcase_audio_think();
	level thread ear_blast_watch();
}

minimap_dvar_f( name, fallback )
{
	v = getdvarfloat( name );

	if ( v <= 0 )
	{
		return fallback;
	}

	return v;
}

/* Every frame, each radar's ring: an enemy it reaches is pinged, once a sweep. */
minimap_ping_think()
{
	level endon( "game_ended" );
	sources = undefined;
	src = undefined;
	rec = undefined;
	keep = [];
	now = 0;
	sweep = 0;
	reach = 0;
	k = 0;
	ring = 0;

	for ( ;; )
	{
		wait 0.05;
		now = gettime();
		sweep = minimap_dvar_f( "compassPortableRadarSweepTime", 2000 );
		reach = minimap_dvar_f( "compassPortableRadarRadius", 850 );
		sources = minimap_radar_sources();
		keep = [];

		for ( i = 0; i < sources.size; i++ )
		{
			src = sources[ i ];
			rec = level.bot_radar_sweeps[ src.id ];

			if ( !isdefined( rec ) )
			{
				rec = spawnstruct();
				rec.t0 = now;
				rec.k = -1;
			}

			k = int( ( now - rec.t0 ) / sweep );

			if ( k != rec.k )
			{
				rec.k = k;
				rec.done = [];
			}

			ring = ( now - rec.t0 - k * sweep ) / sweep * reach;
			rec.done = minimap_ring( src, ring, rec.done, now );
			keep[ src.id ] = rec;
		}

		level.bot_radar_sweeps = keep;
	}
}

/* The radars now: { id, at, team, owner, side } each. side is whose minimap its pings are on. */
minimap_radar_sources()
{
	out = [];
	p = undefined;
	r = undefined;
	src = undefined;

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];

		if ( !isdefined( p ) )
		{
			continue;
		}

		r = p.deployedportableradar;

		if ( isdefined( r ) && isdefined( r.model ) && r.model == "weapon_radar" )
		{
			out[ out.size ] = minimap_source( "d" + r getentitynumber(), r.origin, r.team, r.owner );
		}

		if ( isdefined( p.personalradar ) && isreallyalive( p ) )
		{
			out[ out.size ] = minimap_source( "p" + p getentitynumber(), p.origin, p.team, p );
		}
	}

	flag = level.gameflag;

	if ( isdefined( flag ) && isdefined( flag.carrier ) && isdefined( flag.portable_radar ) )
	{
		r = flag.portable_radar;
		out[ out.size ] = minimap_source( "f" + r getentitynumber(), flag.carrier.origin, r.team, r.owner );
	}

	return out;
}

minimap_source( id, at, team, owner )
{
	src = spawnstruct();
	src.id = id;
	src.at = at;
	src.team = team;
	src.owner = owner;
	src.side = minimap_side_of( team, owner );
	return src;
}

/* A side's key: the team in a team mode, a player's entity number in free-for-all. */
minimap_side_of( team, player )
{
	if ( level.teambased )
	{
		return team;
	}

	if ( !isdefined( player ) )
	{
		return undefined;
	}

	return "e" + player getentitynumber();
}

/*
	The enemies inside the ring that it has not pinged this sweep: pinged now at where they stand. Returns done
	(an array handed to a function is a copy).
*/
minimap_ring( src, ring, done, now )
{
	p = undefined;
	key = "";
	rec = undefined;

	if ( !isdefined( src.side ) )
	{
		return done;
	}

	if ( !isdefined( level.bot_pings[ src.side ] ) )
	{
		level.bot_pings[ src.side ] = [];
	}

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];

		if ( !isdefined( p ) || !isreallyalive( p ) || bot_same( p, src.owner ) )
		{
			continue;
		}

		if ( level.teambased && isdefined( src.team ) && isdefined( p.team ) && p.team == src.team )
		{
			continue;
		}

		key = p getentitynumber() + "";

		if ( isdefined( done[ key ] ) || p _hasperk( "specialty_coldblooded" ) || distance( p.origin, src.at ) > ring )
		{
			continue;
		}

		done[ key ] = true;
		rec = spawnstruct();
		rec.at = p.origin;
		rec.t = now;
		level.bot_pings[ src.side ][ key ] = rec;
	}

	return done;
}

/* Once a second, how jammed each player's minimap is (0 to 1), and pings past their fade dropped. */
minimap_jam_think()
{
	level endon( "game_ended" );
	fade = 0;
	sides = [];
	keys = [];
	kept = [];
	now = 0;

	for ( ;; )
	{
		level.bot_jam = minimap_jam_survey();
		level.bot_jam_t = gettime(); // the survey's frame, for a lab shadow (bwlab_mmshadow_v2)
		wait 1;
		now = gettime();
		fade = minimap_dvar_f( "compassRadarPingFadeTime", 4 ) * 1000;
		sides = getarraykeys( level.bot_pings );

		for ( i = 0; i < sides.size; i++ )
		{
			keys = getarraykeys( level.bot_pings[ sides[ i ] ] );
			kept = [];

			for ( j = 0; j < keys.size; j++ )
			{
				if ( now - level.bot_pings[ sides[ i ] ][ keys[ j ] ].t <= fade )
				{
					kept[ keys[ j ] ] = level.bot_pings[ sides[ i ] ][ keys[ j ] ];
				}
			}

			level.bot_pings[ sides[ i ] ] = kept;
		}
	}
}

minimap_jam_survey()
{
	jam = [];
	jammers = [];
	r = undefined;

	if ( isdefined( level.scramblers ) )
	{
		for ( i = 0; i < level.scramblers.size; i++ )
		{
			if ( isdefined( level.scramblers[ i ] ) )
			{
				jammers[ jammers.size ] = level.scramblers[ i ];
			}
		}
	}

	if ( isdefined( level.remote_uav ) )
	{
		r = level.remote_uav[ "axis" ];

		if ( isdefined( r ) )
		{
			jammers[ jammers.size ] = r;
		}

		r = level.remote_uav[ "allies" ];

		if ( isdefined( r ) )
		{
			jammers[ jammers.size ] = r;
		}
	}

	if ( !jammers.size )
	{
		return jam;
	}

	lo = minimap_dvar_f( "radarjamDistMin", 350 );
	hi = minimap_dvar_f( "radarjamDistMax", 800 );
	p = undefined;
	most = 0;
	d = 0;
	x = 0;

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];

		if ( !isdefined( p ) || !isreallyalive( p ) || p _hasperk( "specialty_spygame" ) )
		{
			continue;
		}

		most = 0;

		for ( j = 0; j < jammers.size; j++ )
		{
			r = jammers[ j ];

			if ( bot_same( p, r.owner ) || ( level.teambased && isdefined( r.team ) && isdefined( p.team ) && p.team == r.team ) )
			{
				continue;
			}

			d = distance( p.origin, r.origin );
			x = 1;

			if ( hi > lo )
			{
				x = 1 - ( max( lo, min( hi, d ) ) - lo ) / ( hi - lo );
			}
			else if ( d > lo )
			{
				x = 0;
			}

			most = max( most, x );
		}

		if ( most > 0 )
		{
			jam[ p getentitynumber() + "" ] = most;
		}
	}

	return jam;
}

/* The ping on side's minimap of p, { at, t }, or undefined: none within the fade. */
minimap_ping( p, side )
{
	if ( !isdefined( p ) || !isdefined( side ) || !isdefined( level.bot_pings ) || !isdefined( level.bot_pings[ side ] ) )
	{
		return undefined;
	}

	rec = level.bot_pings[ side ][ p getentitynumber() + "" ];

	if ( !isdefined( rec ) || gettime() - rec.t > minimap_dvar_f( "compassRadarPingFadeTime", 4 ) * 1000 )
	{
		return undefined;
	}

	return rec;
}

/* How jammed p's own minimap is, 0 (clear) to 1 (full static). */
minimap_jam( p )
{
	if ( !isdefined( p ) || !isdefined( level.bot_jam ) )
	{
		return 0;
	}

	x = level.bot_jam[ p getentitynumber() + "" ];

	if ( !isdefined( x ) )
	{
		return 0;
	}

	return x;
}

/* Whether a side's UAV is up: a team's in a team mode, the player's own in free-for-all. */
minimap_radar_up( viewer )
{
	if ( level.teambased )
	{
		return minimap_team_radar( viewer.team );
	}

	return isdefined( viewer.guid ) && isdefined( level.activeuavs[ viewer.guid ] ) && level.activeuavs[ viewer.guid ] > 0;
}

minimap_team_radar( team )
{
	if ( !isdefined( team ) )
	{
		return false;
	}

	if ( team == "axis" && isdefined( level.infect_axis_radar_on ) && level.infect_axis_radar_on )
	{
		return true;
	}

	return isdefined( level.activeuavs[ team ] ) && level.activeuavs[ team ] > 0;
}

/*
	Whether this viewer's minimap shows him nothing now: hardcore without his side's UAV, or, unless he has Assassin
	Pro, an EMP, a nuke, a full jam, or the enemy's counter-UAV (in free-for-all, his radar blocked).
*/
minimap_dark( viewer, radar_up )
{
	if ( level.hardcoremode && !radar_up )
	{
		return true;
	}

	if ( viewer _hasperk( "specialty_spygame" ) )
	{
		return false;
	}

	if ( ( isdefined( viewer.team ) && viewer.team != "spectator" && viewer maps\mp\_utility::isemped() ) || viewer isnuked() || minimap_jam( viewer ) >= 1 )
	{
		return true;
	}

	if ( level.teambased )
	{
		return isdefined( viewer.team ) && isdefined( level.otherteam[ viewer.team ] ) && isdefined( level.activecounteruavs[ level.otherteam[ viewer.team ] ] ) && level.activecounteruavs[ level.otherteam[ viewer.team ] ] > 0;
	}

	return isdefined( viewer.isradarblocked ) && viewer.isradarblocked;
}

/*
	How firmly side's minimap (radar_up: its UAV) shows this enemy, 0 for not at all: a gun fired without a silencer,
	the UAV unless he has Assassin, a Recon paint, a radar's ping on that side, a Juggernaut, a remote UAV's mark. 80
	when the UAV is up or he is marked (a firm fix), else 65.
*/
minimap_shows( subject, radar_up, side )
{
	marked = isdefined( subject.uavremotemarkedby );
	shown = marked || subject isjuggernaut() || isdefined( minimap_ping( subject, side ) ) || subject maps\mp\perks\_perkfunctions::ispainted();

	infect_ping = isdefined( side ) && side == "axis" && isdefined( level.infect_axis_radar_on ) && level.infect_axis_radar_on;

	if ( !shown && radar_up && ( infect_ping || !subject _hasperk( "specialty_coldblooded" ) ) )
	{
		shown = true;
	}

	if ( !shown && minimap_fires_loud( subject ) )
	{
		shown = true;
	}

	if ( !shown )
	{
		return 0;
	}

	if ( radar_up || marked )
	{
		return 80;
	}

	return 65;
}

/* A round fired in the last second, without a silencer (_bot::bot_round_watch stamps every round). */
minimap_fires_loud( subject )
{
	return isdefined( subject.bot_lastround_t ) && gettime() - subject.bot_lastround_t < 1000 && !issubstr( subject getcurrentweapon(), "_silencer" );
}

/*
	Where side's minimap draws subject when a radar's ping is all that shows him, or undefined: the place the ping
	caught him. Fire, a paint, a Juggernaut, a remote mark or the UAV draw him where he is.
*/
minimap_ping_at( subject, radar_up, side )
{
	ping = minimap_ping( subject, side );

	infect_ping = isdefined( side ) && side == "axis" && isdefined( level.infect_axis_radar_on ) && level.infect_axis_radar_on;

	if ( !isdefined( ping ) || isdefined( subject.uavremotemarkedby ) || subject isjuggernaut() ||
		subject maps\mp\perks\_perkfunctions::ispainted() || minimap_fires_loud( subject ) ||
		( radar_up && ( infect_ping || !subject _hasperk( "specialty_coldblooded" ) ) ) )
	{
		return undefined;
	}

	return ping.at;
}

/*
	The enemies a side's minimap shows, { who, conf }, walking the players from the last index down as upstream's
	scan did, so the first one in a bot's reach is the same one it picked. team is the side in a team mode; in
	free-for-all viewer is, and everyone else is his enemy.
*/
minimap_rows( team, viewer, radar_up )
{
	rows = [];
	p = undefined;
	e = undefined;
	conf = 0;
	side = minimap_side_of( team, viewer );

	for ( i = level.players.size - 1; i >= 0; i-- )
	{
		p = level.players[ i ];

		if ( !isdefined( p ) || !isdefined( p.team ) || p.sessionstate != "playing" || !isreallyalive( p ) )
		{
			continue;
		}

		if ( level.teambased )
		{
			if ( p.team == team )
			{
				continue;
			}
		}
		else if ( bot_same( p, viewer ) )
		{
			continue;
		}

		// bots_senses_remote_blind (default 0): a player on a remote is not on the minimap rows. A gunship's
		// gunner IS the gunship, and a dot in the sky is nowhere a bot can go.
		if ( getdvarint( "bots_senses_remote_blind" ) && p isusingremote() )
		{
			continue;
		}

		conf = minimap_shows( p, radar_up, side );

		if ( conf > 0 )
		{
			e = spawnstruct();
			e.who = p;
			e.conf = conf;
			rows[ rows.size ] = e;
		}
	}

	return rows;
}

minimap_is_unfair()
{
	if ( getdvarint( "bots_skill_sheet" ) >= 1 )
	{
		prof = self maps\mp\bots\_bot_difficulty::diff_profile();
		return isdefined( prof.unfair_override ) && prof.unfair_override;
	}

	return self maps\mp\bots\_bot_difficulty::diff_band() >= 4;
}

/*
	Human minimap glance cadence scaled by game_sense
	(Rookie ~6.0s, Casual ~4.5s, Regular ~3.2s, Veteran ~2.2s, Elite/Legend/Unc ~1.5s; Unfair 1.0s).
*/
minimap_glance_interval_ms()
{
	if ( self minimap_is_unfair() )
	{
		return 1000;
	}

	if ( getdvarint( "bots_skill_sheet" ) >= 1 )
	{
		prof = self maps\mp\bots\_bot_difficulty::diff_profile();
		return int( maps\mp\bots\_bot_difficulty::diff_clamp(
			maps\mp\bots\_bot_difficulty::diff_curve3( prof.game_sense, 6600.0, 3200.0, 400.0 ),
			1500.0, 6200.0 ) + 0.5 );
	}

	band = self maps\mp\bots\_bot_difficulty::diff_band();
	if ( band <= 1 )
	{
		return 4500;
	}
	if ( band == 2 )
	{
		return 3200;
	}
	if ( band == 3 )
	{
		return 2000;
	}
	return 1000;
}

/* Eyes-busy skip: do not glance at the minimap mid-gunfight, while firing, or aimed down sights. */
minimap_eyes_busy( now )
{
	if ( self minimap_is_unfair() )
	{
		return false;
	}

	if ( ( isdefined( self.bot_body_vis_ent ) && self.bot_body_vis_ent >= 0 ) || self hasThreat() )
	{
		return true;
	}

	if ( ( isdefined( self.bot_body ) && self.bot_body.size >= 3 && self.bot_body[ 2 ] != 0 ) ||
	     ( isdefined( self.bot_lastround_t ) && now - self.bot_lastround_t < 600 ) )
	{
		return true;
	}

	if ( self playerads() >= 0.5 )
	{
		return true;
	}

	return false;
}

/*
	Practical minimap reach squared: tightened from cross-map help_dist * sqrt(8) (~85m)
	down to realistic nearby-fight radius (~1550u / ~39m on Regular, scaling wider on Veteran+/Legend/Unc).
*/
minimap_reach_sq()
{
	if ( self minimap_is_unfair() )
	{
		hd = self maps\mp\bots\_bot_difficulty::bot_skill_get( "help_dist" );
		return 8 * hd * hd;
	}

	if ( getdvarint( "bots_skill_sheet" ) >= 1 )
	{
		prof = self maps\mp\bots\_bot_difficulty::diff_profile();
		r = maps\mp\bots\_bot_difficulty::diff_clamp(
			maps\mp\bots\_bot_difficulty::diff_curve3( prof.game_sense, 1050.0, 1550.0, 2400.0 ),
			1000.0, 2600.0 );
		return r * r;
	}

	band = self maps\mp\bots\_bot_difficulty::diff_band();
	if ( band <= 1 )
	{
		r = 1250.0;
	}
	else if ( band == 2 )
	{
		r = 1550.0;
	}
	else
	{
		r = 2000.0;
	}
	return r * r;
}

/*
	The minimap enemy this bot reads now, or undefined: nothing while its own minimap is dark, else the first of rows
	(its side's, made for it when none is given) within its game_sense-scaled minimap reach.
*/
minimap_pick( rows )
{
	radar_up = minimap_radar_up( self );
	who = undefined;
	reach = 0;

	if ( minimap_dark( self, radar_up ) )
	{
		return undefined;
	}

	if ( !isdefined( rows ) )
	{
		rows = minimap_rows( self.team, self, radar_up );
	}

	reach = self minimap_reach_sq();

	for ( i = 0; i < rows.size; i++ )
	{
		who = rows[ i ].who;

		if ( isdefined( who ) && isreallyalive( who ) && distancesquared( self.origin, who.origin ) <= reach )
		{
			return who;
		}
	}

	return undefined;
}

/*
	A bot's read of its minimap, on its senses tick (_bot_episode::episode_life_tick): gated by human
	glance cadence (minimap_glance_interval_ms) and eyes-busy skip (minimap_eyes_busy).
*/
minimap_read()
{
	now = gettime();
	if ( isdefined( self.bot_minimap_next_t ) && now < self.bot_minimap_next_t )
	{
		return;
	}

	if ( self minimap_eyes_busy( now ) )
	{
		return;
	}

	interval = self minimap_glance_interval_ms();
	if ( interval > 1000 )
	{
		interval = interval + randomintrange( -200, 201 );
		if ( interval < 1000 )
		{
			interval = 1000;
		}
	}
	self.bot_minimap_next_t = now + interval;

	who = self minimap_pick( undefined );

	// The read's record, for a lab shadow that asks the rule the same frame (bwlab_mmshadow). Field writes only.
	self.bot_minimap_pick = who;
	self.bot_minimap_t = now;

	if ( !isdefined( who ) )
	{
		return;
	}

	radar_up = minimap_radar_up( self );
	at = minimap_ping_at( who, radar_up, minimap_side_of( self.team, self ) );
	if ( !isdefined( at ) ) at = who.origin;
	self maps\mp\bots\_bot_episode::belief_cue( 2, at, max( 0.1, 1 - minimap_jam( self ) ), -1 );
}

/*
	What this bot's ears give it, once a second (_bot_episode::episode_life_tick): the loudest enemy footsteps it
	hears, else the enemy a heartbeat sensor in its hands shows. It only tells the native belief a blurred place,
	never who it was. The rules and numbers are those of _bot_senses::bot_hear_read before 8a5be2aa5.
	bots_hearing 1 is on, 0 is off, 2 adds airborne horizontal hops (as "run") and listener movement scaling.
*/
hear_read()
{
	mode = getdvarint( "bots_hearing" );

	if ( !isreallyalive( self ) )
	{
		return;
	}

	// Directional hearing (bots_hearing_v2 == 1): the native 5 Hz ear in botnav_ear.hpp owns
	// footsteps locally (zero BeliefEngine team telepathy); sync this bot's difficulty steps_range
	// scalar on change, skip hear_steps_pick(), and run hear_heartbeat_pick() only.
	if ( mode && self maps\mp\bots\_bot_difficulty::diff_cap( "hear_steps" ) )
	{
		if ( getdvarint( "bots_hearing_v2" ) == 1 )
		{
			self ear_sync_steps_range();
		}
		else
		{
			pick = self hear_steps_pick( mode );

			if ( isdefined( pick ) )
			{
				pos = self hear_steps_at( pick.who.origin );
				if ( maps\mp\bots\_bot_episode::belief_ready() && isplayer( self ) && isdefined( pos ) )
				{
					[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 201 /* belief_cue_v2 */, self getentitynumber(), 1, pos, 0.4, -1, pick.rel );
				}
				return;
			}
		}
	}

	// Gate Heartbeat Sensor on bots_senses rather than diff_cap("hear_steps").
	if ( !getdvarint( "bots_senses" ) )
	{
		return;
	}

	who = self hear_heartbeat_pick();

	if ( isdefined( who ) )
	{
		// anywhere on a flat disc of 100 units; the root makes the disc evenly filled
		a = randomfloat( 360 );
		k = sqrt( randomfloat( 1 ) ) * 100;
		self maps\mp\bots\_bot_episode::belief_cue( 5, hear_floor( who.origin + ( cos( a ) * k, sin( a ) * k, 0 ) ), 0.7, -1 );
	}
}

// Push per-bot difficulty steps_range scalar into native EarSystem on spawn/difficulty change
// (1 call per change; 0 calls when bots_hearing_v2 != 1).
ear_sync_steps_range()
{
	if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
	{
		return;
	}

	share = int( self maps\mp\bots\_bot_difficulty::diff_val( "steps_range" ) );

	if ( !isdefined( self.bot_ear_steps_range ) || self.bot_ear_steps_range != share )
	{
		self.bot_ear_steps_range = share;
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 306 /* ear_steps_range_v1 */, self getentitynumber(), share );
	}
}

// Lightweight explosion/detonation watcher feeding NoiseMaskRing via botnav_op_v2("ear_blast_v1", pos).
// Dormant when bots_hearing_v2 != 1.
ear_blast_watch()
{
	level endon( "game_ended" );
	i = 0;
	p = undefined;

	for ( ;; )
	{
		if ( getdvarint( "bots_hearing_v2" ) != 1 )
		{
			wait 0.5;
			continue;
		}

		for ( i = 0; i < level.players.size; i++ )
		{
			p = level.players[ i ];

			if ( !isdefined( p ) || isdefined( p.bot_ear_blast_armed ) )
			{
				continue;
			}

			p.bot_ear_blast_armed = true;
			p thread ear_blast_player_watch();
		}

		wait 0.5;
	}
}

ear_blast_is_explosive( item )
{
	if ( !isdefined( item ) || item == "" )
	{
		return false;
	}

	if ( item == "smoke_grenade_mp" || item == "trophy_mp" || item == "portable_radar_mp" ||
	     item == "scrambler_mp" || item == "throwingknife_mp" || item == "flare_mp" )
	{
		return false;
	}

	return true;
}

ear_blast_player_watch()
{
	self endon( "disconnect" );
	level endon( "game_ended" );
	body = undefined;
	item = undefined;

	for ( ;; )
	{
		self waittill( "grenade_fire", body, item );

		if ( getdvarint( "bots_hearing_v2" ) != 1 || !isdefined( body ) || !ear_blast_is_explosive( item ) )
		{
			continue;
		}

		body thread ear_blast_body_watch();
	}
}

ear_blast_body_watch()
{
	level endon( "game_ended" );
	self thread maps\mp\gametypes\_shellshock::endondeath();
	self endon( "end_explode" );
	self waittill( "explode", pos );

	if ( getdvarint( "bots_hearing_v2" ) != 1 || !isdefined( pos ) )
	{
		return;
	}

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
	{
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 305 /* ear_blast_v1 */, pos );
	}
}

/* The loudest enemy steps at or over this bot's level (struct .who/.rel), or undefined; a tie goes to the nearer, then the lower number. */
hear_steps_pick( mode )
{
	best = undefined;
	bestLoud = -1;
	bestDist = 999999;
	bestEnt = 999999;

	if ( !isdefined( mode ) )
	{
		mode = getdvarint( "bots_hearing" );
	}

	if ( !getdvarint( "bots_senses" ) )
	{
		return undefined;
	}

	share = self maps\mp\bots\_bot_difficulty::diff_val( "steps_range" );

	if ( share <= 0 )
	{
		return undefined;
	}

	lv = int( max( 1, getdvarint( "bots_senses_steps_level" ) ) * 100.0 / share );

	if ( self hear_masked() )
	{
		lv = int( lv * max( 100, getdvarint( "bots_senses_steps_mask" ) ) / 100.0 );
	}

	// Noise Step 1 (bots_hearing 2): listener movement raises required loudness (+25% running >=110 u/s, +50% sprinting >=215 u/s).
	if ( mode >= 2 )
	{
		myVel = self getvelocity();
		myFlat = length( ( myVel[ 0 ], myVel[ 1 ], 0 ) );
		if ( myFlat >= 215 )
		{
			lv = int( lv * 150 / 100.0 );
		}
		else if ( myFlat >= 110 )
		{
			lv = int( lv * 125 / 100.0 );
		}
	}

	sitrep = self _hasperk( "specialty_selectivehearing" );

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];

		if ( !isdefined( p ) || !isdefined( p.sessionstate ) || p == self || p.sessionstate != "playing" || !isreallyalive( p ) )
		{
			continue;
		}

		if ( level.teambased && self.team == p.team )
		{
			continue;
		}

		d = distance( p.origin, self.origin );
		ld = hear_step_loud( p hear_step_kind( mode ), d, p _hasperk( "specialty_quieter" ), sitrep );

		if ( ld <= 0 || ld < lv )
		{
			continue;
		}

		ent = p getentitynumber();

		if ( ld > bestLoud || ( ld == bestLoud && ( d < bestDist || ( d == bestDist && ent < bestEnt ) ) ) )
		{
			best = p;
			bestLoud = ld;
			bestDist = d;
			bestEnt = ent;
		}
	}

	if ( !isdefined( best ) )
	{
		return undefined;
	}

	res = spawnstruct();
	res.who = best;
	res.rel = int( bestLoud * 100.0 / max( 1, lv ) );
	return res;
}

/* How a player moves, as his steps sound. 215 u/s for a sprint is an approximation; bots_hearing 2 treats airborne horizontal hops (>=110 u/s 2D) conservatively as "run" while straight falls stay silent. */
hear_step_kind( mode )
{
	vel = self getvelocity();
	speed = length( vel );

	if ( speed < 10 )
	{
		return "still";
	}

	if ( self isonladder() )
	{
		return "run";
	}

	if ( !self isonground() )
	{
		if ( isdefined( mode ) && mode >= 2 )
		{
			flat = length( ( vel[ 0 ], vel[ 1 ], 0 ) );
			if ( flat >= 110 )
			{
				return "run";
			}
		}
		return "air";
	}

	stance = self getstance();

	if ( stance == "prone" )
	{
		return "prone";
	}

	if ( stance == "crouch" || ( self playerads() > 0 && !self _hasperk( "specialty_stalker" ) ) || speed < 110 )
	{
		return "walk";
	}

	if ( speed >= 215 )
	{
		return "sprint";
	}

	return "run";
}

/* Loudness at the ear, per mille. Sitrep hears every step x4, a Dead Silence one too; else Dead Silence is quieter. */
hear_step_loud( kind, d, quiet, sitrep )
{
	v = 0;
	d0 = 50.0;
	d1 = 0.0;
	t = 0.0;

	if ( kind == "run" )
	{
		v = 350;
		d1 = 1200.0;
	}
	else if ( kind == "sprint" )
	{
		v = 450;
		d1 = 1400.0;
	}
	else if ( kind == "walk" )
	{
		v = 420;
		d0 = 7.0;
		d1 = 400.0;
	}
	else if ( kind == "prone" )
	{
		v = 300;
		d0 = 60.0;
		d1 = 120.0;
	}

	if ( d >= d1 )
	{
		return 0;
	}

	if ( d > d0 )
	{
		t = ( d - d0 ) / ( d1 - d0 );
	}

	if ( t < 0.041 )
	{
		c = 1.0 - 0.316 * t / 0.041;
	}
	else if ( t < 0.28 )
	{
		c = 0.684 - 0.282 * ( t - 0.041 ) / 0.239;
	}
	else if ( t < 0.631 )
	{
		c = 0.402 - 0.204 * ( t - 0.28 ) / 0.351;
	}
	else
	{
		c = 0.198 * ( 1.0 - t ) / 0.369;
	}

	if ( sitrep )
	{
		v *= 4;
	}
	else if ( quiet )
	{
		v = v * min( 100, max( 0, getdvarint( "bots_senses_steps_quiet" ) ) ) / 100.0;
	}

	return int( v * c );
}

/*
	Whether a shot fired near this bot in the last bots_senses_steps_mask_ms covers the steps: anyone's, within
	1000 units or the shot's own range when that is less. It reads each player's last round
	(_bot::bot_round_watch), so no list of shots is kept.
*/
hear_masked()
{
	now = gettime();
	win = getdvarint( "bots_senses_steps_mask_ms" );

	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];

		if ( !isdefined( p ) || !isdefined( p.bot_lastround_t ) || now - p.bot_lastround_t > win || p isusingremote() )
		{
			continue;
		}

		r = getdvarint( "bots_senses_gunfire" );

		if ( issubstr( p getcurrentweapon(), "_silencer" ) )
		{
			r = getdvarint( "bots_senses_silenced" );
		}

		r = min( 1000, r );

		if ( distancesquared( p geteye(), self.origin ) <= r * r )
		{
			return true;
		}
	}

	return false;
}

/*
	The nearest enemy a working heartbeat sensor in this bot's hands shows, or undefined: living, without
	IW5 Assassin (specialty_coldblooded), within 520 units and 0.6 of the look. An EMP or a nuke blinds it,
	but not with Assassin Pro (uses IW5 specialty_coldblooded, 520 u range, nearest target).
*/
hear_heartbeat_pick()
{
	if ( !issubstr( self getcurrentweapon(), "_heartbeat" ) )
	{
		return undefined;
	}

	if ( !self _hasperk( "specialty_spygame" ) && ( ( isdefined( self.team ) && self.team != "spectator" && self maps\mp\_utility::isemped() ) || self isnuked() ) )
	{
		return undefined;
	}

	look = self getplayerangles();
	best = undefined;
	best_d2 = 520 * 520;

	for ( i = level.players.size - 1; i >= 0; i-- )
	{
		p = level.players[ i ];

		if ( !isdefined( p ) || bot_same( p, self ) || p.sessionstate != "playing" || !isreallyalive( p ) )
		{
			continue;
		}

		if ( ( level.teambased && p.team == self.team ) || p _hasperk( "specialty_coldblooded" ) )
		{
			continue;
		}

		d2 = distancesquared( p.origin, self.origin );
		if ( d2 <= best_d2 && getConeDot( p.origin, self.origin, look ) >= 0.6 )
		{
			best = p;
			best_d2 = d2;
		}
	}

	return best;
}

/*
	Where an ear puts steps made at pos: off by up to 20 % of the distance along the line and 5 % across it, each at
	least 32 units, as an ear tells a direction well and a distance roughly.
*/
hear_steps_at( pos )
{
	flat = ( pos[ 0 ] - self.origin[ 0 ], pos[ 1 ] - self.origin[ 1 ], 0 );
	d = length( flat );
	u = ( 1, 0, 0 );

	if ( d >= 1 )
	{
		u = vectornormalize( flat );
	}

	side = ( 0 - u[ 1 ], u[ 0 ], 0 );
	rad = max( 32, d * 0.2 );
	lat = max( 32, d * 0.05 );
	return hear_floor( pos + u * randomfloatrange( 0 - rad, rad ) + side * randomfloatrange( 0 - lat, lat ) );
}

hear_floor( p )
{
	down = bullettrace( p + ( 0, 0, 48 ), p - ( 0, 0, 200 ), false, undefined );
	return down[ "position" ];
}

/*
	Honest S&D / Sabotage / Demolition briefcase audio cues:
	Grounded in IW5 patch_mp.ff / CG_EntityEvent (0x44f170) verified engine sound facts:
	  - Defuse START/HOLD (MP_bomb_defuse, vol 1.0, 150..2000 u): ~1000 u quiet, shortened by gunfire, strictly <= 2000 u.
	  - Plant START (weap_raise, vol 0.45..0.50, 7..500 u): rising edge only, ~300 u quiet, shortened by gunfire, strictly <= 500 u.
	Runs at 10 Hz on bomb modes only so brief 0.3-0.6 s fake-defuse taps are heard honestly.
*/
briefcase_audio_think()
{
	level endon( "game_ended" );

	if ( !isdefined( level.gametype ) )
	{
		return;
	}

	gt = level.gametype;

	if ( gt != "sd" && gt != "sab" && gt != "dd" )
	{
		return;
	}

	was_def = [];
	was_plt = [];
	last_def_t = [];

	for ( ;; )
	{
		wait 0.1;

		if ( !getdvarint( "bots_hearing" ) || !getdvarint( "bots_senses" ) )
		{
			continue;
		}

		now = gettime();
		next_def = [];
		next_plt = [];
		next_def_t = [];

		for ( i = 0; i < level.players.size; i++ )
		{
			p = level.players[ i ];

			if ( !isdefined( p ) || !isdefined( p.sessionstate ) || p.sessionstate != "playing" || !isreallyalive( p ) )
			{
				continue;
			}

			key = "e" + p getentitynumber();
			def_now = p isDefusing();
			plt_now = p isPlanting();
			prev_def = isdefined( was_def[ key ] ) && was_def[ key ];
			prev_plt = isdefined( was_plt[ key ] ) && was_plt[ key ];
			prev_t = -10000;

			if ( isdefined( last_def_t[ key ] ) )
			{
				prev_t = last_def_t[ key ];
			}

			if ( def_now )
			{
				next_def[ key ] = true;

				if ( !prev_def || now - prev_t >= 1000 )
				{
					briefcase_emit_cue( p, 2, 1000.0, 2000.0, 0.85, 260 );
					next_def_t[ key ] = now;
				}
				else
				{
					next_def_t[ key ] = prev_t;
				}
			}

			if ( plt_now )
			{
				next_plt[ key ] = true;

				if ( !prev_plt )
				{
					briefcase_emit_cue( p, 1, 300.0, 500.0, 0.75, 220 );
				}
			}
		}

		was_def = next_def;
		was_plt = next_plt;
		last_def_t = next_def_t;
	}
}

briefcase_emit_cue( src_p, kind, base_r, max_r, conf, rel )
{
	if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
	{
		return;
	}

	mode = getdvarint( "bots_hearing" );

	for ( i = 0; i < level.players.size; i++ )
	{
		b = level.players[ i ];

		if ( !isdefined( b ) || b == src_p || !isdefined( b.sessionstate ) || b.sessionstate != "playing" || !isreallyalive( b ) )
		{
			continue;
		}

		if ( !b is_bot() || b isusingremote() )
		{
			continue;
		}

		if ( level.teambased && isdefined( src_p.team ) && isdefined( b.team ) && b.team == src_p.team )
		{
			continue;
		}

		if ( !b maps\mp\bots\_bot_difficulty::diff_cap( "hear_steps" ) )
		{
			continue;
		}

		share = b maps\mp\bots\_bot_difficulty::diff_val( "steps_range" );

		if ( share <= 0 )
		{
			continue;
		}

		r = base_r * share / 100.0;

		if ( b hear_masked() )
		{
			r *= 0.55;
		}

		if ( mode >= 2 )
		{
			myVel = b getvelocity();
			myFlat = length( ( myVel[ 0 ], myVel[ 1 ], 0 ) );

			if ( myFlat >= 215 )
			{
				r *= 0.80;
			}
			else if ( myFlat >= 110 )
			{
				r *= 0.90;
			}
		}

		if ( r > max_r )
		{
			r = max_r;
		}

		d = distance( src_p.origin, b.origin );

		if ( d > r )
		{
			continue;
		}

		blur = min( 24.0, d * 0.03 );
		pos = hear_floor( src_p.origin + ( randomfloatrange( 0 - blur, blur ), randomfloatrange( 0 - blur, blur ), 0 ) );
		ent_id = b getentitynumber();
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 201 /* belief_cue_v2 */, ent_id, 1, pos, conf, -1, rel );
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 304 /* body_briefcase_cue_v1 */, ent_id, pos, kind );
	}
}
