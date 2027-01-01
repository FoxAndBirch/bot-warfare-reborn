/* Killstreak call handler, crate/vest/flare interact, shared world-hazard / anti-turret
   combat, and standalone remote/ride controllers. */
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

init()
{
	// bots_ks_aa_share is deliberately left empty until explicitly set:
	// ks_aa_share() returns ks_aa_share_default() when unset, so START GAME never mistakes the default for a chosen value.
	// Single toggle for piloted air rides and ground/recon remote streaks (enabled by default).
	if ( getdvar( "bots_rides" ) == "" )
	{
		setdvar( "bots_rides", 1 );
	}
	level.bot_ks_flares = [];
	level.bot_ks_crates = [];
	level.bot_vest_boxes = [];
	level.bot_hazards = [];
	level thread ks_world_think();
}

sc_enabled()
{
	return getdvarint( "bots_play_killstreak" ) != 0;
}

sc_rides_on()
{
	return getdvarint( "bots_rides" ) != 0;
}

sc_is_ride( name )
{
	if ( !isdefined( name ) ) return false;
	switch ( name )
	{
		case "predator_missile":
		case "ac130":
		case "remote_mortar":
			return true;
	}
	return false;
}

sc_is_phase3( name )
{
	if ( !isdefined( name ) ) return false;
	switch ( name )
	{
		case "remote_uav":
		case "remote_mg_turret":
		case "airdrop_remote_tank":
		case "remote_tank":
			return true;
	}
	return false;
}

sc_is_instant( name )
{
	if ( !isdefined( name ) ) return false;
	switch ( name )
	{
		case "uav":
		case "uav_support":
		case "counter_uav":
		case "triple_uav":
		case "helicopter":
		case "helicopter_flares":
		case "littlebird_support":
		case "emp":
		case "nuke":
			return true;
	}
	return false;
}

sc_is_location( name )
{
	if ( !isdefined( name ) ) return false;
	switch ( name )
	{
		case "precision_airstrike":
		case "stealth_airstrike":
		case "littlebird_flock":
			return true;
	}
	return false;
}

sc_is_marker( name )
{
	if ( !isdefined( name ) ) return false;
	switch ( name )
	{
		case "airdrop_assault":
		case "airdrop_sentry_minigun":
		case "airdrop_juggernaut":
		case "airdrop_trap":
		case "escort_airdrop":
		case "airdrop_juggernaut_recon":
		case "deployable_vest":
			return true;
	}
	return false;
}

sc_is_place( name )
{
	if ( !isdefined( name ) ) return false;
	switch ( name )
	{
		case "ims":
		case "sam_turret":
		case "sentry":
			return true;
	}
	return false;
}

/* Standard streak allowlist (22 streaks) + piloted rides & ground/recon remotes when bots_rides == 1.
   Shared by _bot_loadout.gsc so bots never roll disabled streaks; osprey_gunner stays excluded. */
sc_allowed( name )
{
	return sc_is_instant( name ) || sc_is_location( name ) || sc_is_marker( name ) || sc_is_place( name ) ||
	       ( sc_rides_on() && sc_is_ride( name ) ) || ( sc_rides_on() && sc_is_phase3( name ) );
}

/* Stock _killstreaks.gsc deadlykillstreak() subset (subject to round-start delay in limited-life modes). */
sc_deadly( name )
{
	if ( !isdefined( name ) ) return false;
	switch ( name )
	{
		case "precision_airstrike":
		case "stealth_airstrike":
		case "littlebird_flock":
		case "helicopter":
		case "helicopter_flares":
		case "littlebird_support":
		case "ims":
		case "sentry":
		case "airdrop_sentry_minigun":
		case "predator_missile":
		case "ac130":
		case "remote_mortar":
		case "remote_mg_turret":
		case "airdrop_remote_tank":
		case "remote_tank":
			return true;
	}
	return false;
}

sc_priority( name )
{
	if ( !isdefined( name ) ) return 0;
	switch ( name )
	{
		case "nuke":                     return 100;
		case "emp":                      return 90;
		case "triple_uav":               return 80;
		case "uav":
		case "uav_support":              return 70;
		case "ac130":                    return 68;
		case "counter_uav":              return 65;
		case "remote_mortar":            return 63;
		case "sentry":                   return 62;
		case "remote_tank":              return 61;
		case "helicopter_flares":        return 60;
		case "helicopter":               return 55;
		case "remote_mg_turret":         return 54;
		case "predator_missile":         return 52;
		case "remote_uav":               return 51;
		case "littlebird_support":       return 50;
		case "escort_airdrop":           return 48;
		case "airdrop_juggernaut":       return 47;
		case "airdrop_juggernaut_recon": return 46;
		case "stealth_airstrike":        return 45;
		case "airdrop_sentry_minigun":   return 44;
		case "airdrop_remote_tank":      return 43;
		case "airdrop_assault":          return 42;
		case "precision_airstrike":      return 40;
		case "ims":                      return 38;
		case "deployable_vest":          return 37;
		case "sam_turret":               return 36;
		case "littlebird_flock":         return 35;
		case "airdrop_trap":             return 32;
	}
	return 0;
}

sc_slot_rec( idx )
{
	if ( idx < 0 || !isdefined( self.pers ) || !isdefined( self.pers[ "killstreaks" ] ) ) return undefined;
	return self.pers[ "killstreaks" ][ idx ];
}

sc_slot_avail( idx )
{
	k = self sc_slot_rec( idx );
	if ( !isdefined( k ) || !isdefined( k.available ) ) return 0;
	return int( k.available );
}

sc_slot_kid( idx )
{
	k = self sc_slot_rec( idx );
	if ( !isdefined( k ) || !isdefined( k.kid ) ) return -1;
	return k.kid;
}

sc_slot_consumed( idx, kid0 )
{
	return self sc_slot_avail( idx ) <= 0 || self sc_slot_kid( idx ) != kid0;
}

sc_has_enemy_in_view()
{
	return isdefined( self.bot_body ) && self.bot_body.size >= 9 && self.bot_body[ 8 ];
}

sc_recently_hurt( now )
{
	if ( isdefined( self.bot_pres_hit_t ) && now - self.bot_pres_hit_t < 2000 ) return true;
	if ( isdefined( self.bot_sky_last_hit_t ) && now - self.bot_sky_last_hit_t < 2000 ) return true;
	return false;
}

/* Call safety rule: no visible enemy, not hurt in last ~2 s, on ground,
   not on ladder, not stunned/flashed/last stand, not planting/defusing, not in remote or location map. */
sc_safe_to_call( now )
{
	if ( !isalive( self ) ) return false;
	if ( !isdefined( self.team ) || self.team == "spectator" ) return false;
	if ( self sc_has_enemy_in_view() ) return false;
	if ( self sc_recently_hurt( now ) ) return false;
	if ( !self isonground() || self isonladder() ) return false;
	if ( self isStunned() || self isArtShocked() || self maps\mp\_flashgrenades::isflashbanged() ) return false;
	if ( self inLastStand() || ( isdefined( self.laststand ) && self.laststand ) ) return false;
	if ( self isPlanting() || self isDefusing() ||
	     ( isdefined( self.isplanting ) && self.isplanting ) ||
	     ( isdefined( self.isdefusing ) && self.isdefusing ) )
		return false;
	if ( self isusingremote() || isdefined( self.selectinglocation ) ) return false;
	if ( isdefined( self.iscarrying ) && self.iscarrying ) return false;
	if ( isdefined( self.iscapturingcrate ) && self.iscapturingcrate ) return false;
	return true;
}

sc_vehicles_full( incoming )
{
	maxv = maps\mp\_utility::maxvehiclesallowed();
	if ( maps\mp\_utility::currentactivevehiclecount() >= maxv ) return true;
	faux = 0;
	if ( isdefined( level.fauxvehiclecount ) ) faux = level.fauxvehiclecount;
	return faux + incoming >= maxv;
}

sc_flock_active()
{
	if ( !isdefined( level.heli_flock ) ) return false;
	for ( i = 0; i < level.heli_flock.size; i++ )
	{
		if ( isdefined( level.heli_flock[ i ] ) ) return true;
	}
	return false;
}

sc_enemy_already_emped()
{
	if ( isdefined( level.teambased ) && level.teambased )
	{
		if ( isdefined( level.otherteam ) && isdefined( level.otherteam[ self.team ] ) )
		{
			et = level.otherteam[ self.team ];
			if ( isdefined( level.teamemped ) && isdefined( level.teamemped[ et ] ) && level.teamemped[ et ] )
				return true;
		}
		return false;
	}
	return isdefined( level.empplayer ) && level.empplayer == self;
}

sc_enemy_radar_jammed()
{
	if ( self sc_enemy_already_emped() ) return true;
	if ( isdefined( level.teambased ) && level.teambased )
	{
		return isdefined( level.activecounteruavs ) &&
		       isdefined( level.activecounteruavs[ self.team ] ) &&
		       level.activecounteruavs[ self.team ] > 0;
	}
	return isdefined( level.activecounteruavs ) && isdefined( self.guid ) &&
	       isdefined( level.activecounteruavs[ self.guid ] ) &&
	       level.activecounteruavs[ self.guid ] > 0;
}

sc_is_enemy_ent( ent )
{
	if ( !isdefined( ent ) ) return false;
	if ( isdefined( level.teambased ) && level.teambased )
	{
		if ( isdefined( ent.team ) ) return ent.team != self.team;
		if ( isdefined( ent.owner ) && isdefined( ent.owner.team ) ) return ent.owner.team != self.team;
		return false;
	}
	if ( isdefined( ent.owner ) ) return ent.owner != self;
	return ent != self;
}

sc_any_enemy_in( arr )
{
	if ( !isdefined( arr ) ) return false;
	keys = getarraykeys( arr );
	for ( i = 0; i < keys.size; i++ )
	{
		if ( self sc_is_enemy_ent( arr[ keys[ i ] ] ) ) return true;
	}
	return false;
}

/* 2 = major enemy air/ground/jam streak worth swatting immediately;
   1 = enemy basic radar/UAV (swat after EMP hold window);
   0 = no active enemy streak. */
sc_emp_target_tier()
{
	if ( isdefined( level.chopper ) && self sc_is_enemy_ent( level.chopper ) ) return 2;
	if ( isdefined( level.ac130inuse ) && level.ac130inuse &&
	     isdefined( level.ac130player ) && self sc_is_enemy_ent( level.ac130player ) )
		return 2;
	if ( self sc_any_enemy_in( level.littlebirds ) ) return 2;
	if ( isdefined( level.remote_mortar ) && self sc_is_enemy_ent( level.remote_mortar ) ) return 2;
	if ( self sc_any_enemy_in( level.remote_uav ) ) return 2;
	if ( self sc_any_enemy_in( level.ugvs ) ) return 2;
	if ( self sc_any_enemy_in( level.turrets ) ) return 2;
	if ( self sc_any_enemy_in( level.ims ) ) return 2;

	if ( isdefined( level.teambased ) && level.teambased )
	{
		if ( isdefined( level.otherteam ) && isdefined( level.otherteam[ self.team ] ) )
		{
			et = level.otherteam[ self.team ];
			if ( isdefined( level.activecounteruavs ) && isdefined( level.activecounteruavs[ et ] ) &&
			     level.activecounteruavs[ et ] > 0 )
				return 2;
			if ( isdefined( level.activeuavs ) && isdefined( level.activeuavs[ et ] ) &&
			     level.activeuavs[ et ] > 0 )
				return 1;
		}
		return 0;
	}

	if ( isdefined( level.uavmodels ) )
	{
		keys = getarraykeys( level.uavmodels );
		for ( i = 0; i < keys.size; i++ )
		{
			u = level.uavmodels[ keys[ i ] ];
			if ( !isdefined( u ) || !self sc_is_enemy_ent( u ) ) continue;
			if ( isdefined( u.uavtype ) && u.uavtype == "counter" ) return 2;
			return 1;
		}
	}
	return 0;
}

sc_near_match_end()
{
	tlim = maps\mp\_utility::gettimelimit();
	if ( isdefined( tlim ) && tlim > 0 )
	{
		rem = maps\mp\gametypes\_gamelogic::gettimeremaining();
		if ( isdefined( rem ) && rem <= 45000 ) return true;
	}
	if ( isdefined( level.scorelimit ) && level.scorelimit > 0 )
	{
		thr = level.scorelimit * 85;
		if ( isdefined( level.teambased ) && level.teambased )
		{
			if ( getteamscore( "allies" ) * 100 >= thr || getteamscore( "axis" ) * 100 >= thr )
				return true;
		}
		else if ( isdefined( level.players ) )
		{
			for ( i = 0; i < level.players.size; i++ )
			{
				p = level.players[ i ];
				if ( isdefined( p ) && isdefined( p.score ) && p.score * 100 >= thr )
					return true;
			}
		}
	}
	return false;
}

/* EMP hold rule: swat major enemy streaks immediately; otherwise hold 30-45 s
   waiting for a real enemy streak (swatting enemy radar after the hold window); only burn dry near match end. */
sc_emp_hold_ready( kid, now )
{
	tier = self sc_emp_target_tier();
	if ( tier >= 2 ) return true;
	if ( self sc_near_match_end() ) return true;

	if ( !isdefined( self.sc_emp_kid ) || self.sc_emp_kid != kid )
	{
		self.sc_emp_kid = kid;
		self.sc_emp_t0 = now;
		self.sc_emp_hold_ms = 30000 + randomint( 15001 );
	}

	if ( tier >= 1 && now - self.sc_emp_t0 >= self.sc_emp_hold_ms ) return true;
	return false;
}

/* Stock refusal checks (checked before advertising or calling a streak): EMP, nuke, civilian air traffic,
   round-start delay on deadly streaks, and per-streak airspace / radar-jam / nuke-incoming gates. */
sc_blocked( name )
{
	if ( !isdefined( self.team ) || self.team == "spectator" ) return true;
	if ( self isemped() ) return true;
	if ( isdefined( self.nuked ) && self.nuked ) return true;
	if ( isdefined( level.civilianjetflyby ) ) return true;

	if ( sc_deadly( name ) && isdefined( level.killstreakrounddelay ) && level.killstreakrounddelay &&
	     getgametypenumlives() )
	{
		if ( level.graceperiod - level.ingraceperiod < level.killstreakrounddelay ) return true;
	}

	if ( name == "counter_uav" ) return self sc_enemy_radar_jammed();
	if ( name == "nuke" ) return isdefined( level.nukeincoming ) && level.nukeincoming;
	if ( name == "emp" ) return self sc_enemy_already_emped();

	if ( name == "littlebird_flock" )
	{
		if ( sc_flock_active() ) return true;
		return sc_vehicles_full( 5 );
	}

	if ( name == "helicopter" || name == "helicopter_flares" )
	{
		// Stock _helicopter.gsc queues helicopter & helicopter_flares when level.chopper is busy;
		// only a full vehicle cap refuses without queueing.
		return sc_vehicles_full( 1 );
	}

	if ( name == "littlebird_support" )
	{
		if ( isdefined( level.littlebirdguard ) ) return true;
		if ( isdefined( level.littlebirds ) && level.littlebirds.size >= 4 ) return true;
		if ( !isdefined( level.air_node_mesh ) || !level.air_node_mesh.size ) return true;
		return sc_vehicles_full( 1 );
	}

	if ( name == "airdrop_assault" || name == "airdrop_sentry_minigun" || name == "airdrop_trap" || name == "airdrop_remote_tank" )
	{
		if ( name == "airdrop_remote_tank" && self sc_sd_last_alive_duty() ) return true;
		if ( isdefined( level.littlebirds ) && level.littlebirds.size >= 4 ) return true;
		if ( isdefined( level.fauxvehiclecount ) && level.fauxvehiclecount >= 4 ) return true;
		if ( sc_vehicles_full( 1 ) ) return true;
		return !isdefined( self sc_find_marker_spot( name ) );
	}

	if ( name == "airdrop_juggernaut" || name == "airdrop_juggernaut_recon" )
	{
		if ( sc_vehicles_full( 1 ) ) return true;
		return !isdefined( self sc_find_marker_spot( name ) );
	}

	if ( name == "escort_airdrop" )
	{
		if ( isdefined( level.chopper ) ) return true;
		if ( sc_vehicles_full( 1 ) ) return true;
		return !isdefined( self sc_find_marker_spot( name ) );
	}

	if ( name == "deployable_vest" )
	{
		return !isdefined( self sc_find_marker_spot( name ) );
	}

	if ( name == "sam_turret" )
	{
		if ( !self ks_sky( self.origin ) ) return true;
		return false;
	}

	if ( sc_is_ride( name ) )
	{
		if ( name == "ac130" && isdefined( level.ac130inuse ) && level.ac130inuse ) return true;
		if ( name == "remote_mortar" && isdefined( level.remote_mortar ) ) return true;
		if ( self sc_sd_last_alive_duty() ) return true;
		if ( self sc_round_hold_ride( name ) ) return true;
		return false;
	}

	if ( sc_is_phase3( name ) )
	{
		if ( self sc_sd_last_alive_duty() ) return true;
		if ( name == "remote_uav" )
		{
			if ( isdefined( level.nukeincoming ) && level.nukeincoming ) return true;
			if ( isdefined( level.remote_uav ) && isdefined( level.remote_uav[ self.team ] ) ) return true;
			if ( isdefined( level.littlebirds ) && level.littlebirds.size >= 4 ) return true;
			if ( sc_vehicles_full( 1 ) ) return true;
			if ( self sc_round_hold_ride( name ) ) return true;
		}
		else if ( name == "remote_mg_turret" )
		{
			if ( isdefined( self.remoteturretlist ) && self.remoteturretlist.size > 0 ) return true;
		}
		else if ( name == "remote_tank" )
		{
			if ( isdefined( self bot_seat_tank() ) ) return true;
			if ( sc_vehicles_full( 1 ) ) return true;
			if ( self sc_round_hold_ride( name ) ) return true;
		}
		return false;
	}

	return false;
}

/* Never open a streak laptop as the last alive S&D planter/defuser. */
sc_sd_last_alive_duty()
{
	if ( !isdefined( level.gametype ) || level.gametype != "sd" ) return false;
	if ( !isdefined( self.team ) || !isdefined( level.players ) ) return false;
	alive_mates = 0;
	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];
		if ( isdefined( p ) && isalive( p ) && isdefined( p.team ) && p.team == self.team )
			alive_mates++;
	}
	if ( alive_mates > 1 ) return false;
	planted = isdefined( level.bombplanted ) && level.bombplanted;
	if ( !planted && isdefined( game[ "attackers" ] ) && self.team == game[ "attackers" ] ) return true;
	if ( planted && isdefined( game[ "defenders" ] ) && self.team == game[ "defenders" ] ) return true;
	return false;
}

/* Hold long rides/drones if <15 s left in a round and streaks carry over. */
sc_round_hold_ride( name )
{
	if ( name != "ac130" && name != "remote_mortar" && name != "remote_uav" && name != "remote_tank" ) return false;
	tlim = maps\mp\_utility::gettimelimit();
	if ( !isdefined( tlim ) || tlim <= 0 ) return false;
	rem = maps\mp\gametypes\_gamelogic::gettimeremaining();
	if ( !isdefined( rem ) || rem <= 0 || rem >= 15000 ) return false;
	if ( !isdefined( level.roundlimit ) || level.roundlimit <= 1 ) return false;
	if ( isdefined( game[ "roundsPlayed" ] ) && game[ "roundsPlayed" ] + 1 >= level.roundlimit ) return false;
	return true;
}

/* True right after our team planted the bomb in S&D (40 s gunship/Reaper vs 45 s bomb timer). */
sc_sd_post_plant_team()
{
	return isdefined( level.gametype ) && level.gametype == "sd" &&
	       isdefined( level.bombplanted ) && level.bombplanted &&
	       isdefined( game[ "attackers" ] ) && isdefined( self.team ) && self.team == game[ "attackers" ];
}

// A new life starts with no per-streak refusal backoffs.
sc_waiting( name )
{
	if ( !isdefined( self.sc_life ) || self.sc_life != self.lastspawntime ) return false;
	return isdefined( self.sc_waits[ name ] ) && gettime() < self.sc_waits[ name ];
}

sc_skip( name )
{
	if ( !sc_enabled() ) return true;
	if ( !sc_allowed( name ) ) return true;
	// High-tempo archetypes skip slow 60 s Recon Drone bush-hiding when skill profiles are active.
	if ( name == "remote_uav" && getdvarint( "bots_skill_sheet" ) >= 1 )
	{
		arch = self maps\mp\bots\_bot_personality::bot_effective_personality();
		if ( arch == "rusher" || arch == "rambo" || arch == "femboy" ) return true;
	}
	if ( self sc_blocked( name ) || self sc_waiting( name ) ) return true;
	return false;
}

/* Per-streak backoff after an unsuccessful call:
   - "refused": 10 s -> 20 s -> 40 s -> 60 s cap (exponential for this streak only)
   - "danger": 3 s retry (bot aborted location map to fight; does not escalate)
   - other ("timeout", "lost", "unused"): 10 s for this streak only. */
sc_fail( c, why, now )
{
	if ( !isdefined( self.sc_life ) || self.sc_life != self.lastspawntime )
	{
		self.sc_life = self.lastspawntime;
		self.sc_waits = [];
		self.sc_fails = [];
	}

	if ( !isdefined( c.failed ) )
	{
		c.failed = 10000;

		if ( why == "danger" )
		{
			c.failed = 3000;
		}
		else if ( why == "place_cancel" )
		{
			// Hard 2 s placement cancel waits 15 s before trying a new spot.
			c.failed = 15000;
		}
		else if ( why == "refused" )
		{
			n = 0;
			if ( isdefined( self.sc_fails[ c.name ] ) ) n = self.sc_fails[ c.name ];
			if ( n == 1 ) c.failed = 20000;
			if ( n == 2 ) c.failed = 40000;
			if ( n > 2 ) c.failed = 60000;
			self.sc_fails[ c.name ] = n + 1;
		}
	}

	self.sc_waits[ c.name ] = now + c.failed;
}

sc_worked( c )
{
	if ( isdefined( self.sc_fails ) && isdefined( self.sc_fails[ c.name ] ) ) self.sc_fails[ c.name ] = undefined;
}

sc_slot_ready( idx, now )
{
	ks = self sc_slot_rec( idx );
	if ( !isdefined( ks ) || !isdefined( ks.available ) || !ks.available || !isdefined( ks.streakname ) ) return false;
	if ( idx > 0 && isdefined( self.streaktype ) && self.streaktype == "specialist" ) return false;
	if ( self sc_skip( ks.streakname ) ) return false;
	if ( ks.streakname == "emp" && !self sc_emp_hold_ready( self sc_slot_kid( idx ), now ) ) return false;
	return true;
}

/* Replaces the old 5-bit streak mask:
   - returns 1 when any instant, marker, vest, or placed streak is ready (never blocked by holding an airstrike)
   - returns 2 when only a location streak is ready (brain runs open-sky query_airstrike and passes target point)
   - returns 0 when nothing is callable right now. */
sc_ready_mask()
{
	if ( !sc_enabled() || !isdefined( self.pers ) || !isdefined( self.pers[ "killstreaks" ] ) ) return 0;
	now = gettime();
	has_loc = false;
	for ( i = 0; i < 4; i++ )
	{
		if ( !self sc_slot_ready( i, now ) ) continue;
		name = self.pers[ "killstreaks" ][ i ].streakname;
		if ( sc_is_instant( name ) || sc_is_marker( name ) || sc_is_place( name ) || sc_is_ride( name ) || sc_is_phase3( name ) ) return 1;
		if ( sc_is_location( name ) ) has_loc = true;
	}
	if ( has_loc ) return 2;
	return 0;
}

sc_ready_count()
{
	if ( !sc_enabled() || !isdefined( self.pers ) || !isdefined( self.pers[ "killstreaks" ] ) ) return 0;
	now = gettime();
	n = 0;
	for ( i = 0; i < 4; i++ )
	{
		if ( self sc_slot_ready( i, now ) ) n++;
	}
	return n;
}

/* Picks the best ready slot by exact streak name & allowlist.
   When has_pt is true, prefers ready location streaks first (using the open-sky cluster point),
   else falls back to the highest-priority instant / marker / placed streak. */
sc_pick_slot( has_pt, now )
{
	best_loc = -1; best_loc_p = -1;
	best_inst = -1; best_inst_p = -1;

	for ( i = 0; i < 4; i++ )
	{
		if ( !self sc_slot_ready( i, now ) ) continue;
		name = self.pers[ "killstreaks" ][ i ].streakname;
		pr = sc_priority( name );
		if ( sc_is_ride( name ) && self sc_sd_post_plant_team() ) pr += 25;
		if ( sc_is_location( name ) )
		{
			if ( has_pt && pr > best_loc_p ) { best_loc = i; best_loc_p = pr; }
		}
		else if ( sc_is_instant( name ) || sc_is_marker( name ) || sc_is_place( name ) || sc_is_ride( name ) || sc_is_phase3( name ) )
		{
			if ( pr > best_inst_p ) { best_inst = i; best_inst_p = pr; }
		}
	}

	if ( has_pt && best_loc >= 0 ) return best_loc;
	return best_inst;
}

/* Finds a clear ground point for throwing a Care Package / Escort / Trap / Juggernaut / Vest marker.
   Airdrops require open sky above the landing point; Ballistic Vests work indoors and prefer near teammates. */
sc_find_marker_spot( name )
{
	eye = self geteye();
	ang = self getplayerangles();
	is_vest = ( name == "deployable_vest" );

	if ( is_vest && isdefined( level.teambased ) && level.teambased && isdefined( level.players ) )
	{
		max_mate_r = 320;
		if ( getdvarint( "bots_skill_sheet" ) >= 1 )
		{
			arch = self maps\mp\bots\_bot_personality::bot_effective_personality();
			if ( arch == "pointman" || arch == "teamplayer" || arch == "heavy" ) max_mate_r = 480;
		}
		best_mate = undefined;
		best_d2 = max_mate_r * max_mate_r;
		for ( i = 0; i < level.players.size; i++ )
		{
			p = level.players[ i ];
			if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
			if ( !isdefined( p.team ) || p.team != self.team ) continue;
			d2 = distancesquared( self.origin, p.origin );
			if ( d2 >= 36 * 36 && d2 < best_d2 )
			{
				if ( bullettracepassed( eye, p.origin + ( 0, 0, 24 ), false, self ) )
				{
					best_d2 = d2;
					best_mate = p.origin;
				}
			}
		}
		if ( isdefined( best_mate ) )
		{
			tr = bullettrace( best_mate + ( 0, 0, 24 ), best_mate - ( 0, 0, 64 ), false, self );
			if ( tr[ "fraction" ] < 1.0 ) return tr[ "position" ];
		}
	}

	dist = 96;
	if ( is_vest ) dist = 72;
	offsets = [ 0, 30, -30, 60 ];
	for ( i = 0; i < offsets.size; i++ )
	{
		fwd = anglestoforward( ( 0, ang[ 1 ] + offsets[ i ], 0 ) );
		probe = self.origin + fwd * dist + ( 0, 0, 24 );
		if ( !bullettracepassed( eye, probe, false, self ) ) continue;
		tr = bullettrace( probe, probe - ( 0, 0, 128 ), false, self );
		if ( tr[ "fraction" ] >= 1.0 ) continue;
		g = tr[ "position" ];
		if ( abs( g[ 2 ] - self.origin[ 2 ] ) > 48 ) continue;
		if ( !is_vest && !self ks_sky( g ) ) continue;
		return g;
	}

	if ( is_vest )
		return self.origin + anglestoforward( ( 0, ang[ 1 ], 0 ) ) * 48;
	if ( self ks_sky( self.origin ) )
		return self.origin + anglestoforward( ( 0, ang[ 1 ], 0 ) ) * 48;
	return undefined;
}

/* Picks an open lane facing point for Sentry Gun / IMS / SAM Turret placement. */
sc_find_place_aim( name )
{
	eye = self geteye();
	yaw0 = self getplayerangles()[ 1 ];

	// Pointman/Teamplayer/Heavy bias SAMs & Sentries when skill profiles are active
	// toward covering active objectives & teammate lanes when a clear sightline exists.
	if ( getdvarint( "bots_skill_sheet" ) >= 1 && ( name == "sentry" || name == "sam_turret" || name == "remote_mg_turret" ) )
	{
		arch = self maps\mp\bots\_bot_personality::bot_effective_personality();
		if ( arch == "pointman" || arch == "teamplayer" || arch == "heavy" )
		{
			hot = self ride_hot_objective();
			if ( isdefined( hot ) && ks_dist2d_sq( self.origin, hot ) >= 80 * 80 )
			{
				oyaw = vectortoangles( ( hot[ 0 ] - eye[ 0 ], hot[ 1 ] - eye[ 1 ], 0 ) )[ 1 ];
				ofwd = anglestoforward( ( 0, oyaw, 0 ) );
				otr = bullettrace( eye, eye + ofwd * 420, false, self );
				if ( otr[ "fraction" ] >= 0.45 )
					return eye + ofwd * 240;
			}
		}
	}

	offsets = [ 0, 45, -45, 90 ];
	best_pt = eye + anglestoforward( ( 0, yaw0, 0 ) ) * 240;
	best_f = -1.0;

	for ( i = 0; i < offsets.size; i++ )
	{
		fwd = anglestoforward( ( 0, yaw0 + offsets[ i ], 0 ) );
		dst = eye + fwd * 512;
		tr = bullettrace( eye, dst, false, self );
		if ( tr[ "fraction" ] > best_f )
		{
			best_f = tr[ "fraction" ];
			best_pt = eye + fwd * 240;
		}
	}
	return best_pt;
}

/* Returns the carried misc_turret entity (Sentry, SAM, or IMS) owned by self, or undefined. */
sc_carried_ent()
{
	turrets = getentarray( "misc_turret", "classname" );
	for ( i = 0; i < turrets.size; i++ )
	{
		t = turrets[ i ];
		if ( isdefined( t ) && isdefined( t.carriedby ) && t.carriedby == self ) return t;
	}
	return undefined;
}

/* Cheap 6-ray horizontal chest-height wall check (solid wall within 72 u at bot's back).
   Returns the yaw toward the closest wall, or undefined if completely exposed. */
sc_spot_has_wall_back( pos )
{
	chest = pos + ( 0, 0, 44 );
	best_f = 0.75;
	best_yaw = undefined;
	for ( i = 0; i < 6; i++ )
	{
		yaw = i * 60;
		dst = chest + anglestoforward( ( 0, yaw, 0 ) ) * 96;
		tr = bullettrace( chest, dst, false, self );
		if ( tr[ "fraction" ] < best_f )
		{
			best_f = tr[ "fraction" ];
			best_yaw = yaw;
		}
	}
	return best_yaw;
}

/* Open-sky launch preference for Recon Drone (cheap 6-ray check within ~200 u if indoors). */
sc_find_open_sky_spot()
{
	if ( self ks_sky( self.origin ) ) return undefined;
	eye = self geteye();
	yaw0 = self getplayerangles()[ 1 ];
	offsets = [ 0, 60, -60, 120, -120, 180 ];
	for ( i = 0; i < offsets.size; i++ )
	{
		fwd = anglestoforward( ( 0, yaw0 + offsets[ i ], 0 ) );
		probe = self.origin + fwd * 180 + ( 0, 0, 24 );
		if ( !bullettracepassed( eye, probe, false, self ) ) continue;
		tr = bullettrace( probe, probe - ( 0, 0, 96 ), false, self );
		if ( tr[ "fraction" ] >= 1.0 ) continue;
		g = tr[ "position" ];
		if ( abs( g[ 2 ] - self.origin[ 2 ] ) > 48 ) continue;
		if ( self ks_sky( g ) ) return g;
	}
	return undefined;
}

/* Continuous curve3(habits) laptop wall-cover seek when bots_skill_sheet >= 1;
   legacy base <= 1 threshold preserved when OFF. Never stalls. */
sc_find_laptop_cover()
{
	if ( getdvarint( "bots_skill_sheet" ) >= 1 )
	{
		prof = self maps\mp\bots\_bot_difficulty::diff_profile();
		seek_p = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.habits, 0.0, 0.70, 1.0 ), 0.0, 1.0 );
		if ( randomfloat( 1.0 ) >= seek_p ) return undefined;
	}
	else
	{
		base = self maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
		if ( !isdefined( base ) ) base = 2;
		if ( base <= 1 ) return undefined;
	}

	if ( isdefined( self sc_spot_has_wall_back( self.origin ) ) )
		return undefined;

	eye = self geteye();
	yaw0 = self getplayerangles()[ 1 ];
	offsets = [ 180, 120, -120, 60, -60, 0 ];
	for ( i = 0; i < offsets.size; i++ )
	{
		fwd = anglestoforward( ( 0, yaw0 + offsets[ i ], 0 ) );
		probe = self.origin + fwd * 140 + ( 0, 0, 24 );
		if ( !bullettracepassed( eye, probe, false, self ) ) continue;
		tr = bullettrace( probe, probe - ( 0, 0, 96 ), false, self );
		if ( tr[ "fraction" ] >= 1.0 ) continue;
		g = tr[ "position" ];
		if ( abs( g[ 2 ] - self.origin[ 2 ] ) > 48 ) continue;
		if ( isdefined( self sc_spot_has_wall_back( g ) ) )
			return g;
	}
	return undefined;
}

sc_begin( a, idx )
{
	c = spawnstruct();
	c.name = "";
	if ( isdefined( self.pers[ "killstreaks" ][ idx ] ) && isdefined( self.pers[ "killstreaks" ][ idx ].streakname ) )
		c.name = self.pers[ "killstreaks" ][ idx ].streakname;
	c.t0 = gettime();
	c.idx = idx;
	c.kid0 = self sc_slot_kid( idx );
	c.hp0 = self.health;
	c.item = a.item;
	c.mode = a.ks_mode;
	c.gun = self getcurrentweapon();
	c.t_up = -1;
	c.t_carry = -1;
	c.t_throw = -1;
	c.t_sweep = -1;
	c.t_laptop = -1;
	c.tuck_t = -1;
	c.sweep_i = 0;
	c.conf = false;
	c.threw = false;
	c.placed_sent = false;
	a.sc = c;
	self.sc_call = c;
	if ( c.mode != "camera" )
		self.killstreakindexweapon = idx;
	self thread sc_watch( c );
}

/* Entry point from _bot_episode.gsc when the brain signals a safe streak moment (kind == 4). */
sc_start( pt )
{
	if ( !sc_enabled() || !isdefined( self.pers ) || !isdefined( self.pers[ "killstreaks" ] ) ) return undefined;
	now = gettime();
	if ( !self sc_safe_to_call( now ) ) return undefined;

	has_pt = isdefined( pt ) && lengthsquared( pt ) >= 1;
	// Bias location streaks (gated on bots_mode_strategy >= 1)
	// (Precision Airstrike / Stealth Bomber) toward hot open-sky objectives & publicly pinged carriers.
	if ( getdvarint( "bots_mode_strategy" ) >= 1 )
	{
		hot_obj = self ride_hot_objective();
		if ( isdefined( hot_obj ) && self ks_sky( hot_obj ) && self ride_ff_safe( hot_obj, 380 ) )
		{
			if ( !has_pt || ks_dist2d_sq( pt, hot_obj ) > 350 * 350 )
			{
				pt = hot_obj;
				has_pt = true;
			}
		}
	}
	pick_i = self sc_pick_slot( has_pt, now );
	if ( pick_i < 0 ) return undefined;

	ks = self.pers[ "killstreaks" ][ pick_i ];
	pick_w = maps\mp\killstreaks\_killstreaks::getkillstreakweapon( ks.streakname );
	if ( !isdefined( pick_w ) || pick_w == "" ) return undefined;

	mode = ks_mode( ks.streakname );
	aim_pt = undefined;
	move_pt = undefined;
	if ( mode == "marker" || mode == "vest" )
	{
		aim_pt = self sc_find_marker_spot( ks.streakname );
		if ( !isdefined( aim_pt ) ) return undefined;
	}
	else if ( mode == "place" )
	{
		aim_pt = self sc_find_place_aim( ks.streakname );
		if ( ks.streakname == "remote_uav" )
			move_pt = self sc_find_open_sky_spot();
	}
	else if ( mode == "camera" )
	{
		move_pt = self sc_find_laptop_cover();
	}

	a = spawnstruct();
	a.kind = 4;
	a.t0 = now;
	a.stage = 0;
	a.item = pick_w;
	a.ks_mode = mode;
	a.target = pt;
	if ( isdefined( aim_pt ) ) a.aim_pt = aim_pt;
	if ( isdefined( move_pt ) ) a.move_pt = move_pt;
	else if ( mode == "camera" ) a.stage = 1;
	self sc_begin( a, pick_i );
	if ( mode != "camera" && !( mode == "place" && isdefined( move_pt ) ) )
		self switchtoweapon( pick_w );
	return a;
}

sc_mine( c )
{
	return isdefined( self.killstreakindexweapon ) && self.killstreakindexweapon == c.idx;
}

sc_hurt_since( t0, hp0 )
{
	if ( self.health < hp0 ) return true;
	if ( isdefined( self.bot_pres_hit_t ) && self.bot_pres_hit_t >= t0 ) return true;
	if ( isdefined( self.bot_sky_last_hit_t ) && self.bot_sky_last_hit_t >= t0 ) return true;
	return false;
}

/* One look per server frame at a running call. True once the action is over.
   Handles:
   - instant streaks & queued helicopters
   - location streaks with immediate danger cancel
   - marker/vest throws holding slot until marker leaves hand (Trap 2) + flare stand-clear registration
   - Sentry/IMS/SAM placement checking stock canbeplaced with hard 2 s force_cancel_placement timeout (15 s retry). */
sc_step( a )
{
	c = a.sc;
	now = gettime();
	why = "";

	if ( c.mode == "camera" )
	{
		if ( self isusingremote() )
			return true;

		if ( self sc_hurt_since( c.t0, c.hp0 ) || ( a.stage < 2 && self sc_has_enemy_in_view() ) )
		{
			gun = self sc_gun( c.gun );
			if ( isdefined( gun ) && self getcurrentweapon() != gun ) self switchtoweapon( gun );
			self sc_fail( c, "danger", now );
			return true;
		}

		// Stage 0: fast cover step (hard 2.5 s cap so bots never stall).
		if ( a.stage == 0 )
		{
			if ( !isdefined( a.move_pt ) || ks_dist2d_sq( self.origin, a.move_pt ) <= 40 * 40 || now - c.t0 >= 2500 )
			{
				a.move_pt = undefined;
				a.stage = 1;
			}
			return false;
		}

		// Stage 1: tuck stance (continuous curve3(habits) when bots_skill_sheet >= 1;
		// legacy base >= 2 threshold when OFF) & open laptop.
		if ( a.stage == 1 )
		{
			if ( getdvarint( "bots_skill_sheet" ) >= 1 )
			{
				if ( c.tuck_t < 0 )
				{
					prof = self maps\mp\bots\_bot_difficulty::diff_profile();
					crouch_p = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.habits, 0.0, 0.65, 1.0 ), 0.0, 1.0 );
					prone_p = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.habits, 0.0, 0.25, 0.90 ), 0.0, 1.0 );
					arch = self maps\mp\bots\_bot_personality::bot_effective_personality();
					tuck = undefined;
					if ( ( arch == "camper" || arch == "sniper" ) && randomfloat( 1.0 ) < prone_p ) tuck = "goprone";
					else if ( randomfloat( 1.0 ) < crouch_p ) tuck = "gocrouch";
					if ( isdefined( tuck ) )
					{
						self maps\mp\bots\_bot_engine::engine_brain_key( "+" + tuck );
						a.held_key = tuck;
						c.tuck_t = now;
						return false;
					}
					c.tuck_t = 0;
				}
				if ( c.tuck_t > 0 && now - c.tuck_t < 200 ) return false;
			}
			else
			{
				base = self maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
				if ( !isdefined( base ) ) base = 2;
				if ( base >= 2 && c.tuck_t < 0 )
				{
					arch = self maps\mp\bots\_bot_personality::bot_effective_personality();
					tuck = "gocrouch";
					if ( arch == "camper" || arch == "sniper" ) tuck = "goprone";
					self maps\mp\bots\_bot_engine::engine_brain_key( "+" + tuck );
					a.held_key = tuck;
					c.tuck_t = now;
					return false;
				}
				if ( base >= 2 && now - c.tuck_t < 200 ) return false;
			}

			self.killstreakindexweapon = c.idx;
			c.t_laptop = now;
			self switchtoweapon( c.item );
			a.stage = 2;
			return false;
		}

		// Stage 2: hands-off laptop intro until isusingremote() or stock refusal.
		if ( now - c.t_laptop > 3500 )
		{
			self sc_restore_gun( c );
			self sc_fail( c, "refused", now );
			return true;
		}
		return false;
	}

	if ( c.mode == "location" )
	{
		if ( self sc_hurt_since( c.t0, c.hp0 ) || self sc_has_enemy_in_view() )
		{
			if ( isdefined( self.selectinglocation ) && self.selectinglocation )
				self notify( "cancel_location" );
			gun = self sc_gun( c.gun );
			if ( isdefined( gun ) ) self switchtoweapon( gun );
			self sc_fail( c, "danger", now );
			return true;
		}
	}

	if ( c.mode == "marker" || c.mode == "vest" )
	{
		// Pre-throw danger abort: keep gun ready instead of dying holding a smoke grenade.
		if ( a.stage < 2 && ( self sc_hurt_since( c.t0, c.hp0 ) || self sc_has_enemy_in_view() ) )
		{
			gun = self sc_gun( c.gun );
			if ( isdefined( gun ) ) self switchtoweapon( gun );
			self sc_fail( c, "danger", now );
			return true;
		}

		if ( self sc_slot_consumed( c.idx, c.kid0 ) )
		{
			if ( c.mode == "marker" && isdefined( a.aim_pt ) && !isdefined( c.flare_noted ) )
			{
				c.flare_noted = true;
				ks_flare_note( a.aim_pt, self, undefined );
			}
			return true;
		}

		if ( a.stage == 0 )
		{
			if ( self getcurrentweapon() == c.item && !self isswitchingweapon() )
			{
				c.t_up = now;
				a.stage = 1;
			}
			else if ( now - c.t0 > 2500 )
			{
				self sc_restore_gun( c );
				self sc_fail( c, "timeout", now );
				return true;
			}
		}
		else if ( a.stage == 1 )
		{
			if ( self getammocount( c.item ) <= 0 )
			{
				self sc_restore_gun( c );
				self sc_fail( c, "refused", now );
				return true;
			}
			aim_ok = !isdefined( a.aim_pt ) ||
			         getConeDot( a.aim_pt, self geteye(), self getplayerangles() ) > 0.82 ||
			         now - c.t_up >= 450;
			if ( aim_ok && now - c.t_up >= 150 )
			{
				self maps\mp\bots\_bot_engine::engine_brain_key( "+fire" );
				a.held_key = "fire";
				c.threw = true;
				c.t_throw = now;
				a.stage = 2;
			}
		}
		else if ( a.stage == 2 )
		{
			if ( isdefined( a.held_key ) && a.held_key == "fire" && now - c.t_throw >= 200 )
			{
				self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" );
				a.held_key = undefined;
			}
			left_hand = ( isdefined( self.threwairdropmarker ) && self.threwairdropmarker ) ||
			            self getcurrentweapon() != c.item ||
			            self getammocount( c.item ) <= 0;
			if ( left_hand && c.mode == "marker" && isdefined( a.aim_pt ) && !isdefined( c.flare_noted ) )
			{
				c.flare_noted = true;
				ks_flare_note( a.aim_pt, self, undefined );
			}
			// Trap 2: hold self.killstreakindexweapon while marker is still leaving hand & stock consumes slot!
			if ( self sc_slot_consumed( c.idx, c.kid0 ) )
			{
				return true;
			}
			if ( now - c.t_throw > 2800 )
			{
				self sc_restore_gun( c );
				self sc_fail( c, "refused", now );
				return true;
			}
		}
		return false;
	}

	if ( c.mode == "place" )
	{
		carrying = isdefined( self.iscarrying ) && self.iscarrying;
		ent = self sc_carried_ent();

		if ( self sc_hurt_since( c.t0, c.hp0 ) || self sc_has_enemy_in_view() )
		{
			if ( carrying || isdefined( ent ) ) self notify( "force_cancel_placement" );
			gun = self sc_gun( c.gun );
			if ( isdefined( gun ) ) self switchtoweapon( gun );
			self sc_fail( c, "danger", now );
			return true;
		}

		if ( a.stage == 0 )
		{
			// Recon Drone open-sky launch preference (capped at 2.0 s so it never stalls).
			if ( isdefined( a.move_pt ) )
			{
				if ( ks_dist2d_sq( self.origin, a.move_pt ) <= 48 * 48 || self ks_sky( self.origin ) || now - c.t0 >= 2000 )
				{
					a.move_pt = undefined;
					c.t0 = now;
					self switchtoweapon( c.item );
				}
				return false;
			}
			if ( carrying || isdefined( ent ) )
			{
				c.t_carry = now;
				c.t_sweep = now;
				a.stage = 1;
			}
			else if ( self sc_slot_consumed( c.idx, c.kid0 ) )
			{
				return true;
			}
			else if ( now - c.t0 > 2500 )
			{
				self sc_restore_gun( c );
				self sc_fail( c, "timeout", now );
				return true;
			}
		}
		else if ( a.stage == 1 )
		{
			if ( !carrying && !isdefined( ent ) )
			{
				if ( !self sc_slot_consumed( c.idx, c.kid0 ) ) self sc_fail( c, "lost", now );
				return true;
			}

			// Place ONLY while stock reports canbeplaced (verified in _autosentry, _ims, _remoteuav, _remoteturret, _remotetank).
			if ( isdefined( ent ) && isdefined( ent.canbeplaced ) && ent.canbeplaced && now - c.t_carry >= 200 )
			{
				c.placed_sent = true;
				if ( c.name == "ims" ) self notify( "place_ims" );
				else if ( c.name == "remote_uav" ) self notify( "place_carryRemoteUAV" );
				else if ( c.name == "remote_mg_turret" ) self notify( "place_turret" );
				else if ( c.name == "remote_tank" ) self notify( "place_tank" );
				else self notify( "place_sentry" );
				a.stage = 2;
				a.t1 = now;
				return false;
			}

			// Hard 2-second cancel timeout: cancel, return gun, wait 15 s before new spot.
			if ( now - c.t_carry >= 2000 )
			{
				self notify( "force_cancel_placement" );
				gun = self sc_gun( c.gun );
				if ( isdefined( gun ) ) self switchtoweapon( gun );
				self sc_fail( c, "place_cancel", now );
				return true;
			}

			// Sweep facing yaw every 400 ms while canbeplaced is false to test nearby clear angles.
			if ( now - c.t_sweep >= 400 )
			{
				c.t_sweep = now;
				c.sweep_i++;
				ang = self getplayerangles();
				a.aim_pt = self geteye() + anglestoforward( ( 0, ang[ 1 ] + 60, 0 ) ) * 200;
			}
		}
		else if ( a.stage == 2 )
		{
			if ( ( !carrying && !isdefined( ent ) ) || self sc_slot_consumed( c.idx, c.kid0 ) )
				return true;
			if ( now - a.t1 >= 600 )
			{
				if ( carrying || isdefined( ent ) )
				{
					self notify( "force_cancel_placement" );
					gun = self sc_gun( c.gun );
					if ( isdefined( gun ) ) self switchtoweapon( gun );
					self sc_fail( c, "place_cancel", now );
				}
				return true;
			}
		}
		return false;
	}

	if ( c.mode == "location" && isdefined( self.selectinglocation ) && self.selectinglocation )
	{
		ang = self getplayerangles();
		c.conf = true;
		self notify( "confirm_location", a.target, ang[ 1 ] );
		why = "confirm";
	}
	else if ( !self sc_mine( c ) )
	{
		if ( self sc_slot_consumed( c.idx, c.kid0 ) ) why = "used";
		else why = "lost";
	}
	else if ( self sc_slot_consumed( c.idx, c.kid0 ) )
	{
		why = "used";
	}
	else if ( c.t_up < 0 )
	{
		if ( self getcurrentweapon() == c.item ) c.t_up = now;
		else if ( now - c.t0 > 2500 ) why = "timeout";
	}
	else if ( now - c.t_up > 1500 )
	{
		why = "refused";
	}

	if ( why == "" ) return false;
	if ( why != "confirm" && why != "used" )
	{
		self sc_restore_gun( c );
		self sc_fail( c, why, now );
	}
	return true;
}

sc_is_non_combat_weap( p )
{
	if ( !isdefined( p ) || p == "" || p == "none" ) return true;
	if ( maps\mp\_utility::iskillstreakweapon( p ) ) return true;
	return issubstr( p, "killstreak_" ) || issubstr( p, "_marker_mp" ) || issubstr( p, "deployable_" ) ||
		p == "briefcase_bomb_mp" || p == "briefcase_bomb_defuse_mp";
}

sc_restore_gun( c )
{
	if ( self getcurrentweapon() != c.item ) return;
	gun = self sc_gun( c.gun );
	if ( isdefined( gun ) ) self switchtoweapon( gun );
}

/* The gun to go back to: the one held before the call if it is still carried (and not a streak/marker),
   else the first combat primary. */
sc_gun( w )
{
	prims = self getweaponslistprimaries();

	if ( !sc_is_non_combat_weap( w ) )
	{
		for ( i = 0; i < prims.size; i++ )
		{
			if ( prims[ i ] == w ) return w;
		}
	}

	for ( i = 0; i < prims.size; i++ )
	{
		if ( !sc_is_non_combat_weap( prims[ i ] ) ) return prims[ i ];
	}

	return undefined;
}

/* Cleanup watchdog after a call ends (5 s window, or superseded by a newer call):
   - closes any unconfirmed or lingering location screen
   - draws the bot's gun back if the streak weapon stayed out
   - clears self.killstreakindexweapon after 3 calm frames so a refused call or Strafe Run post-confirm
     vehicle-limit cancel never leaks a stale slot, while still giving stock's queued-helicopter
     background updateKillstreaks() thread room to read & consume the slot without false refusal. */
sc_watch( c )
{
	self endon( "disconnect" );
	level endon( "game_ended" );
	done = -1;
	calm = 0;
	gun_t = 0;

	for ( ;; )
	{
		wait 0.05;
		if ( self.sc_call != c ) return;
		if ( isdefined( self.bot_brain_act ) && isdefined( self.bot_brain_act.sc ) && self.bot_brain_act.sc == c ) continue;
		if ( ( c.mode == "camera" || c.mode == "place" ) && self isusingremote() ) { done = -1; calm = 0; continue; }

		now = gettime();

		if ( done < 0 )
		{
			done = now;
			if ( c.conf ) gun_t = now + 500;
			else gun_t = now + 200;
		}

		screen = c.mode == "location" && isdefined( self.selectinglocation );
		if ( screen && ( !c.conf || now - done > 500 ) ) self notify( "cancel_location" );

		// If a placement call ended unexpectedly while still carrying, force-cancel so the bot is never wedged.
		if ( c.mode == "place" && isdefined( self.iscarrying ) && self.iscarrying && now - done > 300 )
			self notify( "force_cancel_placement" );

		up = isalive( self ) && self getcurrentweapon() == c.item;

		// Trap 2: while a thrown marker is still leaving hand / being consumed by stock _airdrop::watchairdropweaponchange,
		// do NOT switch away or clear self.killstreakindexweapon until consumed or hard timeout!
		marker_pending = ( c.mode == "marker" || c.mode == "vest" ) && c.threw &&
		                 !self sc_slot_consumed( c.idx, c.kid0 ) && now - done < 3500;

		if ( up && !screen && !marker_pending && now >= gun_t )
		{
			gun = self sc_gun( c.gun );
			if ( isdefined( gun ) ) self switchtoweapon( gun );
			gun_t = now + 1000;
		}

		if ( self sc_mine( c ) && !marker_pending )
		{
			calm++;
			if ( screen || up || ( isalive( self ) && self isswitchingweapon() ) ||
			     ( c.mode == "place" && isdefined( self.iscarrying ) && self.iscarrying ) )
				calm = 0;

			if ( calm >= 3 || now - done > 4000 )
			{
				consumed = self sc_slot_consumed( c.idx, c.kid0 );
				self.killstreakindexweapon = undefined;
				if ( !consumed )
				{
					why = "unused";
					if ( c.conf ) why = "refused";
					self sc_fail( c, why, now );
				}
			}
		}

		if ( now - done >= 5000 )
		{
			if ( !isdefined( c.failed ) ) self sc_worked( c );
			return;
		}
	}
}

/* ============================================================================
   Shared World Registry: Flares, Crates, Vest Bags & World Hazards
   (Claymores, Bouncing Betties, C4, and Tactical Insertions register directly
   into level.bot_hazards via ks_hazard_add().)
   ============================================================================ */

ks_watch_flare_marker( g, f )
{
	level endon( "game_ended" );
	if ( !isdefined( g ) || !isdefined( f ) ) return;
	g.bot_flare_watched = true;
	g endon( "death" );
	g waittill( "missile_stuck" );
	if ( isdefined( g ) && isdefined( g.origin ) )
	{
		f.origin = g.origin;
		f.stuck = true;
		f.t0 = gettime();
	}
}

ks_flare_note( pos, owner, ent )
{
	if ( !isdefined( pos ) ) return;
	if ( !isdefined( level.bot_ks_flares ) ) level.bot_ks_flares = [];
	now = gettime();

	if ( isdefined( ent ) )
	{
		for ( i = 0; i < level.bot_ks_flares.size; i++ )
		{
			f = level.bot_ks_flares[ i ];
			if ( !isdefined( f ) ) continue;
			if ( isdefined( f.ent ) && f.ent == ent )
			{
				if ( ( !isdefined( f.stuck ) || !f.stuck ) && isdefined( ent.origin ) )
					f.origin = ent.origin;
				if ( !isdefined( ent.bot_flare_watched ) )
					level thread ks_watch_flare_marker( ent, f );
				return;
			}
		}

		// Adopt/replace any throw-time aim_pt placeholder for this owner so rolling canisters leave zero ghosts.
		for ( i = 0; i < level.bot_ks_flares.size; i++ )
		{
			f = level.bot_ks_flares[ i ];
			if ( !isdefined( f ) || isdefined( f.ent ) || ( isdefined( f.stuck ) && f.stuck ) ) continue;
			same_owner = isdefined( owner ) && isdefined( f.owner ) && f.owner == owner && now - f.t0 < 6000;
			near_pos = distancesquared( f.origin, pos ) < 96 * 96 && now - f.t0 < 12000;
			if ( same_owner || near_pos )
			{
				f.ent = ent;
				f.origin = pos;
				f.stuck = false;
				if ( isdefined( ent.weaponname ) && ( issubstr( ent.weaponname, "escort" ) || issubstr( ent.weaponname, "mega" ) ) )
					f.is_multi = true;
				if ( !isdefined( ent.bot_flare_watched ) )
					level thread ks_watch_flare_marker( ent, f );
				return;
			}
		}
	}
	else
	{
		for ( i = 0; i < level.bot_ks_flares.size; i++ )
		{
			f = level.bot_ks_flares[ i ];
			if ( !isdefined( f ) ) continue;
			if ( isdefined( owner ) && isdefined( f.owner ) && f.owner == owner && now - f.t0 < 4000 )
				return;
			if ( distancesquared( f.origin, pos ) < 96 * 96 && now - f.t0 < 12000 )
				return;
		}
	}

	f = spawnstruct();
	f.origin = pos;
	f.t0 = now;
	f.t0_born = now;
	if ( isdefined( ent ) && isdefined( ent.bot_flare_t0 ) )
		f.t0_born = ent.bot_flare_t0;
	f.owner = owner;
	f.ent = ent;
	f.stuck = false;
	f.is_multi = isdefined( ent ) && isdefined( ent.weaponname ) &&
	             ( issubstr( ent.weaponname, "escort" ) || issubstr( ent.weaponname, "mega" ) );
	f.team = "none";
	if ( isdefined( owner ) && isdefined( owner.team ) ) f.team = owner.team;
	level.bot_ks_flares[ level.bot_ks_flares.size ] = f;

	if ( isdefined( ent ) && !isdefined( ent.bot_flare_watched ) )
		level thread ks_watch_flare_marker( ent, f );
}

ks_watch_vest_marker( g )
{
	level endon( "game_ended" );
	if ( !isdefined( g ) ) return;
	g.bot_vest_watched = true;
	g waittill( "missile_stuck" );
	wait 0.2;
	if ( !isdefined( level.bot_vest_boxes ) ) level.bot_vest_boxes = [];
	models = getentarray( "script_model", "classname" );
	for ( i = 0; i < models.size; i++ )
	{
		m = models[ i ];
		if ( !isdefined( m ) || !isdefined( m.boxtype ) || m.boxtype != "deployable_vest" ) continue;
		if ( !isdefined( m.isusable ) || !m.isusable ) continue;
		seen = false;
		for ( j = 0; j < level.bot_vest_boxes.size; j++ )
		{
			if ( isdefined( level.bot_vest_boxes[ j ] ) && level.bot_vest_boxes[ j ] == m ) { seen = true; break; }
		}
		if ( !seen ) level.bot_vest_boxes[ level.bot_vest_boxes.size ] = m;
	}
}

ks_watch_betty_trigger( m )
{
	m endon( "death" );
	m endon( "mine_destroyed" );
	m endon( "mine_selfdestruct" );
	level endon( "game_ended" );
	m.bot_betty_watched = true;
	m.bot_betty_z0 = m.origin[ 2 ];
	m waittill( "mine_triggered" );
	m.bot_betty_triggered_t = gettime();
}

ks_hazard_add( list, ent, kind, aim_z, threat_r, melee_ok, emp_ok, duck_ok )
{
	if ( !isdefined( ent ) || !isdefined( ent.origin ) ) return list;
	h = spawnstruct();
	h.ent = ent;
	h.kind = kind;
	h.origin = ent.origin;
	h.angles = ( 0, 0, 0 );
	if ( isdefined( ent.angles ) ) h.angles = ent.angles;
	h.team = "none";
	if ( isdefined( ent.team ) ) h.team = ent.team;
	else if ( isdefined( ent.owner ) && isdefined( ent.owner.team ) ) h.team = ent.owner.team;
	h.owner = ent.owner;
	h.aim_z = aim_z;
	h.threat_r = threat_r;
	h.melee_ok = melee_ok;
	h.emp_ok = emp_ok;
	h.duck_ok = duck_ok;
	list[ list.size ] = h;
	return list;
}

ks_world_refresh()
{
	now = gettime();

	// 1. Live Care Packages / Escort / Sentry / Juggernaut / Trap crates (landed & usable only).
	crates = [];
	raw_crates = getentarray( "care_package", "targetname" );
	for ( i = 0; i < raw_crates.size; i++ )
	{
		c = raw_crates[ i ];
		if ( !isdefined( c ) || !isdefined( c.cratetype ) || !isdefined( c.mode ) ) continue;
		if ( !isdefined( c.bot_seen_t ) ) c.bot_seen_t = now;
		crates[ crates.size ] = c;
	}
	level.bot_ks_crates = crates;

	// 2. Active thrown markers (human & bot) -> flare stand-clear + event-driven vest-box capture.
	grens = getentarray( "grenade", "classname" );
	for ( i = 0; i < grens.size; i++ )
	{
		g = grens[ i ];
		if ( !isdefined( g ) || !isdefined( g.weaponname ) ) continue;
		if ( g.weaponname == "deployable_vest_marker_mp" )
		{
			if ( !isdefined( g.bot_vest_watched ) )
				level thread ks_watch_vest_marker( g );
		}
		else if ( issubstr( g.weaponname, "airdrop_" ) && isdefined( g.origin ) )
		{
			if ( !isdefined( g.bot_flare_t0 ) ) g.bot_flare_t0 = now;
			g_multi = issubstr( g.weaponname, "escort" ) || issubstr( g.weaponname, "mega" );
			if ( !ks_flare_has_landed_crate_at( g.origin, g.owner, g.bot_flare_t0, g_multi, now ) )
				ks_flare_note( g.origin, g.owner, g );
		}
	}

	// Prune expired flares (16 s) or flares whose crate has already landed nearby.
	kept_flares = [];
	if ( isdefined( level.bot_ks_flares ) )
	{
		for ( i = 0; i < level.bot_ks_flares.size; i++ )
		{
			f = level.bot_ks_flares[ i ];
			if ( isdefined( f ) && isdefined( f.ent ) && isdefined( f.ent.origin ) && ( !isdefined( f.stuck ) || !f.stuck ) )
				f.origin = f.ent.origin;
			if ( !ks_flare_is_live( f, now ) ) continue;
			kept_flares[ kept_flares.size ] = f;
		}
	}
	level.bot_ks_flares = kept_flares;

	// 3. Prune expired/destroyed Ballistic Vest bags.
	kept_vests = [];
	if ( isdefined( level.bot_vest_boxes ) )
	{
		for ( i = 0; i < level.bot_vest_boxes.size; i++ )
		{
			b = level.bot_vest_boxes[ i ];
			if ( !isdefined( b ) || !isdefined( b.isusable ) || !b.isusable ) continue;
			kept_vests[ kept_vests.size ] = b;
		}
	}
	level.bot_vest_boxes = kept_vests;

	// 4. Shared World-Hazard Registry (turrets + IMS; mines, C4, TI & deployable gear).
	haz = [];
	if ( isdefined( level.turrets ) )
	{
		tkeys = getarraykeys( level.turrets );
		for ( i = 0; i < tkeys.size; i++ )
		{
			t = level.turrets[ tkeys[ i ] ];
			if ( !isdefined( t ) || isdefined( t.carriedby ) ) continue;
			if ( isdefined( t.damagetaken ) && isdefined( t.maxhealth ) && t.damagetaken >= t.maxhealth ) continue;
			if ( isdefined( t.sentrytype ) && t.sentrytype == "sam_turret" )
				haz = ks_hazard_add( haz, t, "sam", 32, 0, true, true, false );
			else
				haz = ks_hazard_add( haz, t, "sentry", 36, 1200, true, true, false );
		}
	}
	if ( isdefined( level.ims ) )
	{
		ikeys = getarraykeys( level.ims );
		for ( i = 0; i < ikeys.size; i++ )
		{
			m = level.ims[ ikeys[ i ] ];
			if ( !isdefined( m ) || isdefined( m.carriedby ) ) continue;
			if ( isdefined( m.hidden ) && m.hidden ) continue;
			if ( isdefined( m.damagetaken ) && isdefined( m.maxhealth ) && m.damagetaken >= m.maxhealth ) continue;
			haz = ks_hazard_add( haz, m, "ims", 12, 260, true, true, false );
		}
	}
	if ( isdefined( level.mines ) )
	{
		mkeys = getarraykeys( level.mines );
		for ( i = 0; i < mkeys.size; i++ )
		{
			m = level.mines[ mkeys[ i ] ];
			if ( !isdefined( m ) || !isdefined( m.origin ) ) continue;
			if ( isdefined( m.disabled ) && m.disabled ) continue;
			wn = "";
			if ( isdefined( m.weaponname ) ) wn = m.weaponname;
			if ( wn == "bouncingbetty_mp" || wn == "bouncingbetty" )
			{
				if ( !isdefined( m.bot_betty_watched ) )
					level thread ks_watch_betty_trigger( m );
				haz = ks_hazard_add( haz, m, "betty", 1.5, 160, false, false, true );
			}
			else if ( wn == "claymore_mp" || wn == "claymore" )
			{
				haz = ks_hazard_add( haz, m, "claymore", 5, 192, false, false, false );
			}
		}
	}
	if ( isdefined( level.players ) )
	{
		for ( i = 0; i < level.players.size; i++ )
		{
			p = level.players[ i ];
			if ( !isdefined( p ) ) continue;
			if ( isdefined( p.c4array ) )
			{
				for ( j = 0; j < p.c4array.size; j++ )
				{
					c4 = p.c4array[ j ];
					if ( !isdefined( c4 ) || !isdefined( c4.origin ) ) continue;
					if ( !( isdefined( c4.activated ) && c4.activated ) ) continue;
					if ( isdefined( c4.disabled ) && c4.disabled ) continue;
					haz = ks_hazard_add( haz, c4, "c4", 1.0, 210, false, false, false );
				}
			}
			if ( isdefined( p.setspawnpoint ) && isdefined( p.setspawnpoint.origin ) &&
			     !( isdefined( p.setspawnpoint.notti ) && p.setspawnpoint.notti ) )
			{
				haz = ks_hazard_add( haz, p.setspawnpoint, "ti", 6, 0, true, false, false );
			}
			if ( isdefined( p.trophyarray ) )
			{
				for ( j = 0; j < p.trophyarray.size; j++ )
				{
					tr = p.trophyarray[ j ];
					if ( !isdefined( tr ) || !isdefined( tr.origin ) ) continue;
					if ( isdefined( tr.damagetaken ) && isdefined( tr.maxhealth ) && tr.damagetaken >= tr.maxhealth ) continue;
					haz = ks_hazard_add( haz, tr, "gear", 14, 0, true, false, false );
				}
			}
			if ( isdefined( p.deployedportableradar ) && isdefined( p.deployedportableradar.origin ) )
			{
				pr = p.deployedportableradar;
				if ( !( isdefined( pr.damagetaken ) && isdefined( pr.maxhealth ) && pr.damagetaken >= pr.maxhealth ) )
					haz = ks_hazard_add( haz, pr, "gear", 8, 0, true, false, false );
			}
		}
	}
	if ( isdefined( level.scramblers ) )
	{
		skeys = getarraykeys( level.scramblers );
		for ( i = 0; i < skeys.size; i++ )
		{
			sc = level.scramblers[ skeys[ i ] ];
			if ( !isdefined( sc ) || !isdefined( sc.origin ) ) continue;
			if ( isdefined( sc.damagetaken ) && isdefined( sc.maxhealth ) && sc.damagetaken >= sc.maxhealth ) continue;
			haz = ks_hazard_add( haz, sc, "gear", 10, 0, true, false, false );
		}
	}
	level.bot_hazards = haz;
}

ks_world_think()
{
	level endon( "game_ended" );
	for ( ;; )
	{
		ks_world_refresh();
		wait 0.5;
	}
}

/* ============================================================================
   Emergent Crate & Vest Pickup + Falling-Flare Stand-Clear
   ============================================================================ */

ks_dist2d_sq( a, b )
{
	dx = a[ 0 ] - b[ 0 ];
	dy = a[ 1 ] - b[ 1 ];
	return dx * dx + dy * dy;
}

/* NEVER let friendly bots touch their own team's airdrop_trap booby trap!
   Also skip enemy trap crates when the bot runs SitRep (specialty_detectexplosive). */
ks_crate_safe_for_bot( c )
{
	if ( !isdefined( c ) || !isdefined( c.cratetype ) ) return false;
	is_trap = ( c.cratetype == "airdrop_trap" ) || ( isdefined( c.mode ) && c.mode == "trap" );
	if ( is_trap )
	{
		if ( isdefined( c.owner ) && c.owner == self ) return false;
		if ( isdefined( level.teambased ) && level.teambased && isdefined( c.team ) && isdefined( self.team ) && c.team == self.team )
			return false;
		if ( self maps\mp\_utility::_hasperk( "specialty_detectexplosive" ) )
			return false;
	}
	if ( issubstr( c.cratetype, "juggernaut" ) && self maps\mp\_utility::isjuggernaut() )
		return false;
	return true;
}

ks_flare_has_landed_crate_at( flare_pos, flare_owner, flare_t0, is_multi, now )
{
	if ( !isdefined( flare_pos ) || !isdefined( level.bot_ks_crates ) || level.bot_ks_crates.size == 0 )
		return false;

	multi = isdefined( is_multi ) && is_multi;
	matched = 0;
	latest_t = -1;
	want_multi_n = 4;

	for ( j = 0; j < level.bot_ks_crates.size; j++ )
	{
		c = level.bot_ks_crates[ j ];
		if ( !isdefined( c ) || !isdefined( c.origin ) ) continue;

		// Require the crate to have appeared after the flare was born so older uncollected crates
		// (e.g. Drop Zone / repeat drops) never cancel a brand-new incoming Care Package warning.
		if ( isdefined( flare_t0 ) && isdefined( c.bot_seen_t ) && c.bot_seen_t < flare_t0 )
			continue;

		near_hit = ( ks_dist2d_sq( c.origin, flare_pos ) < 260 * 260 && abs( c.origin[ 2 ] - flare_pos[ 2 ] ) <= 128 );
		owner_hit = ( isdefined( flare_owner ) && isdefined( c.owner ) && c.owner == flare_owner );
		if ( !near_hit && !owner_hit )
			continue;

		c_multi = isdefined( c.droptype ) && ( c.droptype == "airdrop_escort" || c.droptype == "airdrop_mega" );
		if ( c_multi )
		{
			multi = true;
			if ( c.droptype == "airdrop_escort" ) want_multi_n = 5;
		}
		if ( !multi )
			return true;

		matched++;
		ct = now;
		if ( isdefined( c.bot_seen_t ) ) ct = c.bot_seen_t;
		if ( ct > latest_t ) latest_t = ct;
	}

	if ( multi && matched > 0 )
	{
		if ( matched >= want_multi_n )
			return true;
		if ( isdefined( now ) && latest_t >= 0 && now - latest_t >= 3500 )
			return true;
	}
	return false;
}

ks_flare_is_live( f, now )
{
	if ( !isdefined( f ) || !isdefined( f.origin ) || !isdefined( f.t0 ) )
		return false;
	// Unadopted throw-time placeholder expires quickly (4 s) so dud throws never ghost for 16 s.
	if ( !isdefined( f.ent ) && ( !isdefined( f.stuck ) || !f.stuck ) && now - f.t0 >= 4000 )
		return false;
	if ( now - f.t0 >= 16000 )
		return false;
	born_t = f.t0;
	if ( isdefined( f.t0_born ) ) born_t = f.t0_born;
	f_multi = isdefined( f.is_multi ) && f.is_multi;
	if ( ks_flare_has_landed_crate_at( f.origin, f.owner, born_t, f_multi, now ) )
		return false;
	return true;
}

ks_flare_clear_evade()
{
	self.bot_ks_flare_evade_f = undefined;
	self.bot_ks_flare_evade_pt = undefined;
	self.bot_ks_flare_evade_src = undefined;
	self.bot_ks_flare_evade_until = undefined;
	self.bot_ks_flare_evade_life = undefined;
}

/* Computes a safe stand-clear point ~280 u outside a falling Care Package smoke flare. */
ks_flare_evade_pt( flare_pos )
{
	away = ( self.origin[ 0 ] - flare_pos[ 0 ], self.origin[ 1 ] - flare_pos[ 1 ], 0 );
	if ( lengthsquared( away ) < 4 )
		base_yaw = self getplayerangles()[ 1 ] + 180;
	else
		base_yaw = vectortoangles( away )[ 1 ];

	eye = self geteye();
	offsets = [ 0, 45, -45, 90, -90, 135, -135, 180 ];
	for ( i = 0; i < offsets.size; i++ )
	{
		fwd = anglestoforward( ( 0, base_yaw + offsets[ i ], 0 ) );
		cand = flare_pos + fwd * 280 + ( 0, 0, 24 );
		if ( !bullettracepassed( eye, cand, false, self ) ) continue;
		tr = bullettrace( cand, cand - ( 0, 0, 96 ), false, self );
		if ( tr[ "fraction" ] < 1.0 && abs( tr[ "position" ][ 2 ] - self.origin[ 2 ] ) <= 56 )
			return tr[ "position" ];
	}
	return flare_pos + anglestoforward( ( 0, base_yaw, 0 ) ) * 280;
}

ks_claim_ok( ent, now )
{
	if ( !isdefined( ent.bot_claimer ) || !isalive( ent.bot_claimer ) || ent.bot_claimer == self )
		return true;
	if ( isdefined( ent.bot_claim_t ) && now - ent.bot_claim_t > 2000 )
		return true;
	return false;
}

ks_make_goal( pt, rad, kind, ent )
{
	g = spawnstruct();
	g.pt = pt;
	g.rad = rad;
	g.kind = kind;
	g.ent = ent;
	return g;
}

/* Returns a movement/interact goal for:
   1. Stepping clear of a falling airdrop smoke flare (prevents self-crushing)
   2. Walking to / capturing a landed Care Package / Escort / Sentry / Juggernaut crate
   3. Walking to / grabbing a friendly Ballistic Vest bag.
   Returns undefined when nothing nearby applies or live combat takes priority. */
ks_interact_goal( now )
{
	if ( !isalive( self ) )
	{
		self ks_flare_clear_evade();
		return undefined;
	}

	cur_life = -1;
	if ( isdefined( self.lastspawntime ) ) cur_life = self.lastspawntime;
	if ( isdefined( self.bot_ks_flare_evade_life ) && self.bot_ks_flare_evade_life != cur_life )
		self ks_flare_clear_evade();

	if ( self sc_has_enemy_in_view() ) return undefined;
	if ( self isusingremote() || ( isdefined( self.iscarrying ) && self.iscarrying ) ) return undefined;
	if ( self inLastStand() || self isPlanting() || self isDefusing() ) return undefined;

	// 1. Step clear of an active falling airdrop flare with live canister tracking, latched target, and hysteresis.
	if ( isdefined( level.bot_ks_flares ) && level.bot_ks_flares.size > 0 )
	{
		for ( i = 0; i < level.bot_ks_flares.size; i++ )
		{
			f = level.bot_ks_flares[ i ];
			if ( isdefined( f ) && isdefined( f.ent ) && isdefined( f.ent.origin ) && ( !isdefined( f.stuck ) || !f.stuck ) )
				f.origin = f.ent.origin;
			if ( !ks_flare_is_live( f, now ) ) continue;
			if ( ks_dist2d_sq( self.origin, f.origin ) <= 220 * 220 && abs( self.origin[ 2 ] - f.origin[ 2 ] ) <= 96 )
			{
				need_recalc = !isdefined( self.bot_ks_flare_evade_f ) || self.bot_ks_flare_evade_f != f ||
				              !isdefined( self.bot_ks_flare_evade_pt ) || !isdefined( self.bot_ks_flare_evade_src ) ||
				              ks_dist2d_sq( self.bot_ks_flare_evade_src, f.origin ) > 48 * 48;
				if ( need_recalc )
				{
					self.bot_ks_flare_evade_f = f;
					self.bot_ks_flare_evade_src = f.origin;
					self.bot_ks_flare_evade_pt = self ks_flare_evade_pt( f.origin );
					self.bot_ks_flare_evade_until = now + 2500;
					self.bot_ks_flare_evade_life = cur_life;
				}
				return ks_make_goal( self.bot_ks_flare_evade_pt, 32, "flare_evade", undefined );
			}
		}
	}

	if ( isdefined( self.bot_ks_flare_evade_f ) )
	{
		lf = self.bot_ks_flare_evade_f;
		if ( isdefined( lf ) && isdefined( lf.ent ) && isdefined( lf.ent.origin ) && ( !isdefined( lf.stuck ) || !lf.stuck ) )
			lf.origin = lf.ent.origin;
		if ( !ks_flare_is_live( lf, now ) || abs( self.origin[ 2 ] - lf.origin[ 2 ] ) > 128 )
		{
			self ks_flare_clear_evade();
		}
		else
		{
			d2 = ks_dist2d_sq( self.origin, lf.origin );
			if ( d2 < 275 * 275 )
			{
				if ( !isdefined( self.bot_ks_flare_evade_pt ) || !isdefined( self.bot_ks_flare_evade_src ) ||
				     ks_dist2d_sq( self.bot_ks_flare_evade_src, lf.origin ) > 48 * 48 )
				{
					self.bot_ks_flare_evade_src = lf.origin;
					self.bot_ks_flare_evade_pt = self ks_flare_evade_pt( lf.origin );
				}
				return ks_make_goal( self.bot_ks_flare_evade_pt, 32, "flare_evade", undefined );
			}
			if ( d2 <= 330 * 330 || ( isdefined( self.bot_ks_flare_evade_until ) && now < self.bot_ks_flare_evade_until ) )
			{
				return ks_make_goal( self.origin, 32, "flare_evade", undefined );
			}
			self ks_flare_clear_evade();
		}
	}

	// 2. Out-of-ammo floor gun pickup (works regardless of bots_play_take_carepackages).
	fg = self t2d_pick_floor_gun( now );
	if ( isdefined( fg ) ) return fg;

	if ( getdvarint( "bots_play_take_carepackages" ) )
	{
	// 3. Landed Care Package / Escort Airdrop / Sentry / Juggernaut crates.
	best_c = undefined;
	best_score = -999999;
	if ( isdefined( level.bot_ks_crates ) && level.bot_ks_crates.size > 0 )
	{
		for ( i = 0; i < level.bot_ks_crates.size; i++ )
		{
			c = level.bot_ks_crates[ i ];
			if ( !isdefined( c ) || !isdefined( c.mode ) ) continue;
			if ( !self ks_crate_safe_for_bot( c ) ) continue;
			if ( abs( c.origin[ 2 ] - self.origin[ 2 ] ) > 96 ) continue;

			is_owner = isdefined( c.owner ) && c.owner == self;
			is_mate = !is_owner && isdefined( level.teambased ) && level.teambased &&
			          isdefined( c.team ) && isdefined( self.team ) && c.team == self.team;
			is_escort = isdefined( c.droptype ) && ( c.droptype == "airdrop_escort" || c.droptype == "airdrop_mega" );
			is_grnd_crate = isdefined( c.droptype ) && c.droptype == "airdrop_grnd";
			is_shared = is_escort || is_grnd_crate;

			// Do not steal a living owner's solo crate right beside them; Escort & Drop Zone crates are team-shareable!
			if ( is_mate && !is_shared && isdefined( c.owner ) && isalive( c.owner ) &&
			     distancesquared( c.owner.origin, c.origin ) < 280 * 280 )
				continue;

			// Human-Player Priority: in Drop Zone, always leave >=1 unclaimed airdrop_grnd
			// crate if a living human teammate is within 350 u of the zone (or crate).
			if ( is_grnd_crate && self ks_grnd_save_crate_for_human( c, now ) )
				continue;

			if ( !is_owner && !self ks_claim_ok( c, now ) ) continue;

			d2 = distancesquared( self.origin, c.origin );
			max_d = 550;
			base_p = 500;
			if ( is_owner ) { max_d = 950; base_p = 1500; }
			else if ( is_mate ) { max_d = 650; base_p = 800; }
			if ( d2 > max_d * max_d ) continue;

			sc = base_p - int( sqrt( d2 ) );
			if ( sc > best_score )
			{
				best_score = sc;
				best_c = c;
			}
		}
	}

	if ( isdefined( best_c ) )
	{
		best_c.bot_claimer = self;
		best_c.bot_claim_t = now;
		return ks_make_goal( best_c.origin, 48, "crate", best_c );
	}

	// 3. Friendly Ballistic Vest bags (skip if already wearing a vest or juggernaut).
	if ( !( isdefined( self.haslightarmor ) && self.haslightarmor ) && !self maps\mp\_utility::isjuggernaut() &&
	     isdefined( level.bot_vest_boxes ) && level.bot_vest_boxes.size > 0 )
	{
		best_v = undefined;
		best_vd2 = 520 * 520;
		for ( i = 0; i < level.bot_vest_boxes.size; i++ )
		{
			b = level.bot_vest_boxes[ i ];
			if ( !isdefined( b ) || !isdefined( b.isusable ) || !b.isusable ) continue;
			if ( abs( b.origin[ 2 ] - self.origin[ 2 ] ) > 84 ) continue;
			if ( isdefined( level.teambased ) && level.teambased )
			{
				if ( !isdefined( b.team ) || !isdefined( self.team ) || b.team != self.team ) continue;
			}
			else if ( !isdefined( b.owner ) || b.owner != self ) continue;

			d2 = distancesquared( self.origin, b.origin );
			if ( d2 < best_vd2 )
			{
				best_vd2 = d2;
				best_v = b;
			}
		}
		if ( isdefined( best_v ) )
			return ks_make_goal( best_v.origin, 44, "vest", best_v );
	}
	}

	// 4. Scavenger bag pickup when low on reserve ammo (walk-over auto-pickup).
	sb = self t2d_pick_scavenger_bag( now );
	if ( isdefined( sb ) ) return sb;

	// 5. Enter our own placed Remote Turret once safely outside ownertrigger (r=32).
	rt = self ks_pick_rturret_enter( now );
	if ( isdefined( rt ) ) return rt;

	return undefined;
}

/* Step clear of our placed Remote Turret's pickup trigger (r=32) and enter via >0.75 s +activate hold. */
ks_pick_rturret_enter( now )
{
	if ( !sc_rides_on() || !isdefined( self.remoteturretlist ) || self.remoteturretlist.size == 0 ) return undefined;
	t = self.remoteturretlist[ 0 ];
	if ( !isdefined( t ) || !isdefined( t.origin ) || isdefined( t.carriedby ) ) return undefined;
	if ( isdefined( self.using_remote_turret ) && self.using_remote_turret ) return undefined;
	if ( isdefined( self.bot_rturret_cd ) && now < self.bot_rturret_cd ) return undefined;
	if ( self sc_sd_last_alive_duty() ) return undefined;

	d2 = ks_dist2d_sq( self.origin, t.origin );
	in_trig = isdefined( t.ownertrigger ) && self istouching( t.ownertrigger );
	if ( d2 < 56 * 56 || in_trig )
	{
		// Step outside ownertrigger (r=32) to a clear spot ~96 u away (4-angle trace check so never into a wall).
		away = ( self.origin[ 0 ] - t.origin[ 0 ], self.origin[ 1 ] - t.origin[ 1 ], 0 );
		yaw0 = self getplayerangles()[ 1 ] + 180;
		if ( lengthsquared( away ) >= 4 ) yaw0 = vectortoangles( away )[ 1 ];
		eye_t = t.origin + ( 0, 0, 32 );
		offs = [ 0, 90, -90, 180 ];
		spot = t.origin + anglestoforward( ( 0, yaw0, 0 ) ) * 96;
		for ( i = 0; i < offs.size; i++ )
		{
			cand = t.origin + anglestoforward( ( 0, yaw0 + offs[ i ], 0 ) ) * 96;
			if ( bullettracepassed( eye_t, cand + ( 0, 0, 32 ), false, self ) )
			{
				spot = cand;
				break;
			}
		}
		return ks_make_goal( spot, 28, "rturret_step", t );
	}
	return ks_make_goal( self.origin, 32, "rturret_enter", t );
}

/* Starts a kind == 10 interact hold when the bot has arrived within reach of a crate, vest bag, floor gun, or remote turret enter. */
ks_interact_try_capture( g, now )
{
	if ( !isdefined( g ) || !isdefined( g.ent ) ) return undefined;
	if ( g.kind != "crate" && g.kind != "vest" && g.kind != "floor_gun" && g.kind != "rturret_enter" ) return undefined;
	if ( !self isonground() ) return undefined;
	if ( g.kind == "rturret_enter" )
	{
		if ( isdefined( g.ent.ownertrigger ) && self istouching( g.ent.ownertrigger ) ) return undefined;
		a = spawnstruct();
		a.kind = 10; a.t0 = now; a.stage = 0; a.sub = "rturret_enter";
		a.ent = g.ent; a.hp0 = self.health; a.hold_ms = 1050;
		return a;
	}
	max_r = 72;
	max_z = 56;
	if ( g.kind == "floor_gun" ) { max_r = 64; max_z = 48; }
	if ( ks_dist2d_sq( self.origin, g.ent.origin ) > max_r * max_r || abs( self.origin[ 2 ] - g.ent.origin[ 2 ] ) > max_z )
		return undefined;

	// Stock _airdrop::validateopenconditions blocks opening crates while holding a killstreak weapon.
	curw = self getcurrentweapon();
	if ( g.kind == "crate" && maps\mp\_utility::iskillstreakweapon( curw ) && !issubstr( curw, "jugg_mp" ) )
		return undefined;

	a = spawnstruct();
	a.kind = 10;
	a.t0 = now;
	a.stage = 0;
	a.sub = g.kind;
	a.ent = g.ent;
	a.aim_pt = g.ent.origin + ( 0, 0, 14 );
	if ( g.kind == "floor_gun" ) a.aim_pt = g.ent.origin + ( 0, 0, 6 );
	a.hp0 = self.health;
	a.weap0 = curw;
	if ( g.kind == "floor_gun" )
	{
		a.hold_ms = 900;
	}
	else if ( g.kind == "vest" )
	{
		a.hold_ms = 2800;
	}
	else if ( isdefined( g.ent.owner ) && g.ent.owner == self )
	{
		a.hold_ms = 1200;
	}
	else
	{
		a.hold_ms = 3800;
	}
	return a;
}

/* Steps an active kind == 10 crate / vest / floor gun +activate hold. Returns true when done. */
ks_interact_step( a, now )
{
	if ( !isdefined( a.ent ) ) return true;
	if ( self sc_has_enemy_in_view() || self sc_hurt_since( a.t0, a.hp0 ) ) return true;
	if ( a.sub == "rturret_enter" )
	{
		if ( self isusingremote() || ( isdefined( self.using_remote_turret ) && self.using_remote_turret ) ) return true;
		if ( isdefined( a.ent.ownertrigger ) && self istouching( a.ent.ownertrigger ) ) return true;
	}
	else if ( a.sub == "floor_gun" )
	{
		if ( !self t2d_all_guns_empty() ) return true;
		if ( isdefined( a.weap0 ) && self getcurrentweapon() != a.weap0 ) return true;
	}
	else if ( a.sub == "vest" )
	{
		if ( ( isdefined( self.haslightarmor ) && self.haslightarmor ) ||
		     !isdefined( a.ent.isusable ) || !a.ent.isusable )
			return true;
	}
	else if ( a.sub == "crate" )
	{
		if ( !self ks_crate_safe_for_bot( a.ent ) ) return true;
	}

	if ( a.sub != "rturret_enter" && ks_dist2d_sq( self.origin, a.ent.origin ) > 96 * 96 ) return true;

	dt = now - a.t0;
	if ( a.stage == 0 )
	{
		if ( self isonground() )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "+activate" );
			a.held_key = "activate";
			a.stage = 1;
			a.t1 = now;
		}
		else if ( dt > 500 ) return true;
	}
	else if ( a.stage == 1 )
	{
		if ( now - a.t1 >= a.hold_ms ) return true;
	}
	return false;
}

/* ============================================================================
   Anti-Turret Combat (bots_play_target_other)
   Reads the shared level.bot_hazards registry (Sentry Guns, SAM Turrets, IMS).
   ============================================================================ */

ks_hazard_aim_pt( h )
{
	if ( !isdefined( h ) || !isdefined( h.ent ) ) return undefined;
	if ( ( h.kind == "betty" || h.kind == "c4" ) && isdefined( h.ent.angles ) )
		return h.ent.origin + anglestoup( h.ent.angles ) * h.aim_z;
	return h.ent.origin + ( 0, 0, h.aim_z );
}

ks_hazard_alive( h )
{
	if ( !isdefined( h ) || !isdefined( h.ent ) ) return false;
	if ( isdefined( h.ent.carriedby ) ) return false;
	if ( isdefined( h.ent.hidden ) && h.ent.hidden ) return false;
	if ( isdefined( h.ent.disabled ) && h.ent.disabled ) return false;
	if ( isdefined( h.ent.notti ) && h.ent.notti ) return false;
	if ( isdefined( h.ent.damagetaken ) && isdefined( h.ent.maxhealth ) && h.ent.damagetaken >= h.ent.maxhealth )
		return false;
	return true;
}

ks_hazard_is_mine( kind )
{
	return kind == "claymore" || kind == "betty" || kind == "c4";
}

ks_hazard_is_small( kind )
{
	return kind == "betty" || kind == "claymore" || kind == "c4" || kind == "ti" || kind == "gear";
}

/* Returns false for lock-on launchers (Stinger/Javelin) or explosive launchers/UB-GLs too close or FF-unsafe. */
ks_hazard_weapon_ok( curw, aim_pt, d )
{
	if ( !isdefined( curw ) || curw == "none" ) return false;
	if ( curw == "stinger_mp" || curw == "javelin_mp" ) return false;
	if ( t2d_is_offensive_launcher( curw ) || t2d_is_ub_gl( curw ) )
	{
		b = t2d_launcher_bands( curw, t2d_is_hardcore() );
		if ( d < b.min_d ) return false;
		if ( !self ride_ff_safe( aim_pt, 240 ) ) return false;
	}
	return true;
}

/* Highest-priority survival check: crouch-duck any triggered/bouncing enemy Bouncing Betty within blast radius!
   Stock _damage.gsc:1246 halves Betty damage while crouched & minedamageheightpassed avoids lethal chest blast. */
ks_pick_betty_duck( now )
{
	if ( !getdvarint( "bots_play_move" ) ) return undefined;
	if ( !isdefined( level.bot_hazards ) || !level.bot_hazards.size ) return undefined;
	if ( !isalive( self ) || self isusingremote() || self inLastStand() ) return undefined;

	sheet_on = getdvarint( "bots_skill_sheet" ) >= 1;
	duck_rate = 1.0;
	duck_delay = 0;
	if ( sheet_on )
	{
		prof = self maps\mp\bots\_bot_difficulty::diff_profile();
		if ( prof.unfair_override )
		{
			duck_rate = 1.0;
			duck_delay = 50;
		}
		else
		{
			bsk = 0.55 * prof.reflexes + 0.45 * prof.habits;
			duck_rate = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( bsk, 0.05, 0.65, 0.98 ), 0.05, 1.0 );
			duck_delay = int( maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( bsk, 480.0, 220.0, 90.0 ), 80.0, 500.0 ) + 0.5 );
		}
	}
	me_ent = self getentitynumber();

	for ( i = 0; i < level.bot_hazards.size; i++ )
	{
		h = level.bot_hazards[ i ];
		if ( !isdefined( h ) || !h.duck_ok || h.kind != "betty" ) continue;
		if ( !ks_hazard_alive( h ) ) continue;
		if ( !self sc_is_enemy_ent( h.ent ) ) continue;

		triggered = ( isdefined( h.ent.bot_betty_triggered_t ) && now - h.ent.bot_betty_triggered_t <= 2200 ) ||
		            ( isdefined( h.ent.bot_betty_z0 ) && h.ent.origin[ 2 ] > h.ent.bot_betty_z0 + 8 );
		if ( !triggered ) continue;
		if ( ks_dist2d_sq( self.origin, h.ent.origin ) > 260 * 260 ) continue;
		if ( abs( self.origin[ 2 ] - h.ent.origin[ 2 ] ) > 120 ) continue;

		if ( sheet_on )
		{
			if ( !isdefined( h.ent.bot_duck_ok ) ) h.ent.bot_duck_ok = [];
			if ( !isdefined( h.ent.bot_duck_seen ) ) h.ent.bot_duck_seen = [];
			if ( !isdefined( h.ent.bot_duck_ok[ me_ent ] ) )
			{
				h.ent.bot_duck_ok[ me_ent ] = ( randomfloat( 1.0 ) < duck_rate );
				h.ent.bot_duck_seen[ me_ent ] = now;
			}
			if ( !h.ent.bot_duck_ok[ me_ent ] ) continue;
			if ( now - h.ent.bot_duck_seen[ me_ent ] < duck_delay ) continue;
		}

		a = spawnstruct();
		a.kind = 11;
		a.t0 = now;
		a.stage = 0;
		a.h = h;
		a.mode = "duck";
		a.duck_end = now + 1800;
		a.hp0 = self.health;
		a.los_t = now;
		return a;
	}
	return undefined;
}

/* Solid-turret-aware LOS check: Sentry & SAM are solid after placement, so hitting h.ent counts as clear LOS. */
ks_hazard_los( h, aim_pt )
{
	eye = self geteye();
	tr = bullettrace( eye, aim_pt, true, self );
	if ( isdefined( tr[ "entity" ] ) && tr[ "entity" ] == h.ent ) return true;
	if ( h.kind == "gear" )
		return tr[ "fraction" ] >= 0.98 || distancesquared( tr[ "position" ], aim_pt ) <= 16 * 16;
	if ( ks_hazard_is_small( h.kind ) )
		return tr[ "fraction" ] >= 0.98 || distancesquared( tr[ "position" ], aim_pt ) <= 10 * 10;
	return tr[ "fraction" ] >= 0.92;
}

/* Computes a lateral evade point out of a Sentry Gun's forward 80-deg cone, or backs away from an IMS/mine. */
ks_hazard_evade_pt( h )
{
	if ( !isdefined( h ) || !isdefined( h.ent ) ) return undefined;
	eye = self geteye();
	if ( h.kind == "ims" || ks_hazard_is_mine( h.kind ) )
	{
		away = ( self.origin[ 0 ] - h.ent.origin[ 0 ], self.origin[ 1 ] - h.ent.origin[ 1 ], 0 );
		if ( lengthsquared( away ) < 4 ) yaw = self getplayerangles()[ 1 ] + 180;
		else yaw = vectortoangles( away )[ 1 ];
		fwd = anglestoforward( ( 0, yaw, 0 ) );
		cand = self.origin + fwd * 220 + ( 0, 0, 24 );
		if ( bullettracepassed( eye, cand, false, self ) )
		{
			tr = bullettrace( cand, cand - ( 0, 0, 96 ), false, self );
			if ( tr[ "fraction" ] < 1.0 ) return tr[ "position" ];
		}
		return self.origin + fwd * 180;
	}

	// Sentry Gun: peel laterally perpendicular to the Sentry's facing axis so bots never single-file feed it.
	to_bot = ( self.origin[ 0 ] - h.ent.origin[ 0 ], self.origin[ 1 ] - h.ent.origin[ 1 ], 0 );
	syaw = h.angles[ 1 ];
	sides = [ syaw + 90, syaw - 90, syaw + 145, syaw - 145 ];
	for ( i = 0; i < sides.size; i++ )
	{
		dir = anglestoforward( ( 0, sides[ i ], 0 ) );
		cand = self.origin + dir * 220 + ( 0, 0, 24 );
		if ( !bullettracepassed( eye, cand, false, self ) ) continue;
		tr = bullettrace( cand, cand - ( 0, 0, 96 ), false, self );
		if ( tr[ "fraction" ] < 1.0 && abs( tr[ "position" ][ 2 ] - self.origin[ 2 ] ) <= 56 )
			return tr[ "position" ];
	}
	return undefined;
}

/* Picks the highest-priority visible enemy hazard (Sentry / IMS / SAM / Claymore / Betty / C4 / TI / Gear), or undefined. */
ks_pick_enemy_hazard( now )
{
	if ( !getdvarint( "bots_play_target_other" ) ) return undefined;
	if ( !isdefined( level.bot_hazards ) || !level.bot_hazards.size ) return undefined;
	if ( !isalive( self ) || self sc_has_enemy_in_view() ) return undefined;
	if ( self sc_recently_hurt( now ) ) return undefined;
	if ( self isusingremote() || ( isdefined( self.iscarrying ) && self.iscarrying ) ) return undefined;
	if ( self inLastStand() || self isPlanting() || self isDefusing() ) return undefined;

	eye = self geteye();
	ang = self getplayerangles();
	me_ent = self getentitynumber();
	has_sitrep = self maps\mp\_utility::_hasperk( "specialty_detectexplosive" );
	in_ads = ( self playerads() >= 0.5 );
	recent_enemy_vis = isdefined( self.bot_last_enemy_vis_t ) && ( now - self.bot_last_enemy_vis_t < 2500 );
	small_dwell_ms = 400;
	if ( has_sitrep ) small_dwell_ms = 300;
	sheet_on = getdvarint( "bots_skill_sheet" ) >= 1;
	small_r_scale = 1.0;
	small_near = 180;
	small_dot = 0.45;
	if ( sheet_on )
	{
		prof = self maps\mp\bots\_bot_difficulty::diff_profile();
		hz_r = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.game_sense, 90.0, 220.0, 380.0 ), 80.0, 400.0 );
		small_r_scale = hz_r / 220.0;
		small_near = int( hz_r * 0.82 );
		small_dot = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.game_sense, 0.72, 0.45, 0.25 ), 0.20, 0.78 );
	}
	best = undefined;
	best_score = -999999;

	for ( i = 0; i < level.bot_hazards.size; i++ )
	{
		h = level.bot_hazards[ i ];
		if ( !ks_hazard_alive( h ) ) continue;
		if ( !self sc_is_enemy_ent( h.ent ) ) continue;

		aim_pt = ks_hazard_aim_pt( h );
		if ( !isdefined( aim_pt ) ) continue;

		max_r = 1200;
		prio = 650;
		is_small = false;
		if ( h.kind == "sentry" ) { max_r = 1200; prio = 1100; }
		else if ( h.kind == "ims" ) { max_r = 550; prio = 950; }
		else if ( h.kind == "betty" ) { max_r = 480; prio = 880; is_small = true; }
		else if ( h.kind == "claymore" ) { max_r = 480; prio = 860; is_small = true; }
		else if ( h.kind == "c4" ) { max_r = 460; prio = 840; is_small = true; }
		else if ( h.kind == "ti" ) { max_r = 520; prio = 820; is_small = true; }
		else if ( h.kind == "gear" ) { max_r = 420; prio = 520; is_small = true; }
		if ( sheet_on && is_small ) max_r = int( max_r * small_r_scale );
		if ( has_sitrep && is_small ) max_r += 200;

		d2 = distancesquared( eye, aim_pt );
		if ( d2 > max_r * max_r ) continue;

		dot = getConeDot( aim_pt, eye, ang );
		if ( is_small )
			aware = ( dot > small_dot ) || ( d2 <= small_near * small_near ) || ( has_sitrep && d2 <= 520 * 520 );
		else
			aware = ( dot > 0.35 ) || ( d2 <= 240 * 240 ) || ( has_sitrep && d2 <= 450 * 450 );
		if ( !aware ) continue;
		if ( !self ks_hazard_los( h, aim_pt ) ) continue;

		if ( is_small )
		{
			if ( !isdefined( h.ent.bot_haz_first_t ) ) h.ent.bot_haz_first_t = [];
			if ( !isdefined( h.ent.bot_haz_last_t ) ) h.ent.bot_haz_last_t = [];
			if ( !isdefined( h.ent.bot_haz_first_t[ me_ent ] ) || !isdefined( h.ent.bot_haz_last_t[ me_ent ] ) ||
			     now - h.ent.bot_haz_last_t[ me_ent ] > 1000 )
			{
				h.ent.bot_haz_first_t[ me_ent ] = now;
			}
			h.ent.bot_haz_last_t[ me_ent ] = now;
			if ( recent_enemy_vis ) continue;
			if ( in_ads ) continue;
			if ( now - h.ent.bot_haz_first_t[ me_ent ] < small_dwell_ms ) continue;
		}

		sc = prio - int( sqrt( d2 ) );
		if ( sc > best_score )
		{
			best_score = sc;
			best = h;
		}
	}
	return best;
}

/* Starts a kind == 11 anti-turret / anti-equipment action (Betty duck / EMP / melee / ADS+fire / evade). */
ks_hazard_start( now )
{
	duck = self ks_pick_betty_duck( now );
	if ( isdefined( duck ) ) return duck;

	if ( isdefined( self.ks_haz_cd ) && now < self.ks_haz_cd ) return undefined;
	h = self ks_pick_enemy_hazard( now );
	if ( !isdefined( h ) ) return undefined;

	aim_pt = ks_hazard_aim_pt( h );
	d = distance( self geteye(), aim_pt );
	curw = self getcurrentweapon();
	is_shield = issubstr( curw, "riotshield" );
	is_mine = ks_hazard_is_mine( h.kind );
	has_emp = getdvarint( "bots_play_nade" ) && h.emp_ok && self hasweapon( "emp_grenade_mp" ) && self getammocount( "emp_grenade_mp" ) > 0;
	has_ammo = !is_shield && curw != "none" && self getweaponammoclip( curw ) > 0;
	weap_ok = has_ammo && self ks_hazard_weapon_ok( curw, aim_pt, d );

	mode = "shoot";
	if ( is_mine && d < 175 )
	{
		// Never blow ourselves up shooting a Claymore / Betty / C4 at point-blank: step back outside blast radius first!
		mode = "evade";
	}
	else if ( h.melee_ok && d <= 96 && getdvarint( "bots_play_knife" ) )
	{
		mode = "melee";
	}
	else if ( has_emp && d >= 140 && d <= 750 )
	{
		mode = "emp";
	}
	else if ( !weap_ok || !getdvarint( "bots_play_fire" ) )
	{
		// Cannot shoot right now (empty, shield, lock-on launcher, or explosive launcher too close / FF-unsafe):
		// stow unsafe/lock-on launchers if a fallback gun is available; peel off if inside danger cone!
		if ( has_ammo && !weap_ok && ( curw == "stinger_mp" || curw == "javelin_mp" || t2d_is_offensive_launcher( curw ) ) )
		{
			fb = self t2d_ol_fallback_gun( curw );
			if ( isdefined( fb ) ) self switchtoweapon( fb );
		}
		in_cone = ( h.kind == "sentry" && getConeDot( self.origin, h.ent.origin, h.angles ) > 0.25 ) ||
		          ( h.kind == "ims" && d <= 260 ) ||
		          ( is_mine && d <= 210 );
		if ( !in_cone )
		{
			self.ks_haz_cd = now + 800;
			return undefined;
		}
		mode = "evade";
	}

	a = spawnstruct();
	a.kind = 11;
	a.t0 = now;
	a.stage = 0;
	a.h = h;
	a.mode = mode;
	if ( mode == "evade" ) a.aim_pt = undefined;
	else if ( mode == "emp" ) a.aim_pt = aim_pt + ( 0, 0, int( d * 0.08 ) );
	else a.aim_pt = aim_pt;
	a.hp0 = self.health;
	a.los_t = now;
	if ( mode == "evade" || ( h.kind == "ims" && d < 220 ) )
		a.move_pt = self ks_hazard_evade_pt( h );
	else if ( mode == "shoot" && is_mine && d <= 220 )
		a.move_pt = self.origin;
	return a;
}

/* Steps an active kind == 11 anti-turret / mine-duck engagement. Returns true when finished or yielding to a live player. */
ks_hazard_step( a, now )
{
	if ( a.mode == "duck" )
	{
		if ( !ks_hazard_alive( a.h ) || now >= a.duck_end ) return true;
		if ( ks_dist2d_sq( self.origin, a.h.ent.origin ) > 320 * 320 ) return true;
		if ( a.stage == 0 )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "+gocrouch" );
			a.held_key = "gocrouch";
			a.stage = 1;
		}
		return false;
	}

	if ( !getdvarint( "bots_play_target_other" ) ) return true;
	if ( !ks_hazard_alive( a.h ) ) return true;
	if ( self sc_has_enemy_in_view() )
	{
		self.ks_haz_cd = now + 2000;
		return true;
	}
	if ( a.h.kind != "sentry" && self sc_hurt_since( a.t0, a.hp0 ) )
	{
		self.ks_haz_cd = now + 2000;
		return true;
	}

	dt = now - a.t0;
	if ( dt > 4500 )
	{
		self.ks_haz_cd = now + 600;
		return true;
	}

	aim_pt = ks_hazard_aim_pt( a.h );
	if ( !isdefined( aim_pt ) ) return true;
	d = distance( self geteye(), aim_pt );
	if ( a.mode == "evade" ) a.aim_pt = undefined;
	else if ( a.mode == "emp" ) a.aim_pt = aim_pt + ( 0, 0, int( d * 0.08 ) );
	else a.aim_pt = aim_pt;

	if ( self ks_hazard_los( a.h, aim_pt ) ) a.los_t = now;
	else if ( now - a.los_t > 450 ) return true;

	// If an enemy Betty we were engaging gets triggered nearby, immediately switch to crouch-duck!
	if ( a.h.kind == "betty" && a.h.duck_ok && d <= 260 &&
	     ( ( isdefined( a.h.ent.bot_betty_triggered_t ) && now - a.h.ent.bot_betty_triggered_t <= 2200 ) ||
	       ( isdefined( a.h.ent.bot_betty_z0 ) && a.h.ent.origin[ 2 ] > a.h.ent.bot_betty_z0 + 8 ) ) )
	{
		if ( isdefined( a.held_key ) )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "-" + a.held_key );
			a.held_key = undefined;
		}
		if ( isdefined( a.held_ads ) && a.held_ads )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" );
			a.held_ads = undefined;
		}
		a.mode = "duck";
		a.stage = 0;
		a.aim_pt = undefined;
		a.move_pt = undefined;
		a.duck_end = now + 1800;
		return false;
	}

	// If Sentry Gun hits us while we're in its front cone, peel laterally out of its sightline while fighting!
	if ( a.h.kind == "sentry" && self sc_hurt_since( a.t0, a.hp0 ) &&
	     getConeDot( self.origin, a.h.ent.origin, a.h.angles ) > 0.25 )
	{
		if ( !isdefined( a.move_pt ) ) a.move_pt = self ks_hazard_evade_pt( a.h );
		if ( self.health < a.hp0 - 35 )
		{
			a.mode = "evade";
			a.aim_pt = undefined;
			if ( isdefined( a.held_key ) )
			{
				self maps\mp\bots\_bot_engine::engine_brain_key( "-" + a.held_key );
				a.held_key = undefined;
			}
			if ( isdefined( a.held_ads ) && a.held_ads )
			{
				self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" );
				a.held_ads = undefined;
			}
		}
	}

	if ( a.mode == "evade" )
	{
		if ( !isdefined( a.move_pt ) || ks_dist2d_sq( self.origin, a.move_pt ) <= 48 * 48 || dt >= 1600 )
		{
			self.ks_haz_cd = now + 800;
			return true;
		}
		return false;
	}

	dot = getConeDot( a.aim_pt, self geteye(), self getplayerangles() );

	if ( a.mode == "emp" )
	{
		if ( a.stage == 0 && ( dot > 0.90 || dt >= 300 ) )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "+smoke" );
			a.held_key = "smoke";
			a.stage = 1;
			a.t1 = now;
		}
		else if ( a.stage == 1 && now - a.t1 >= 200 )
		{
			self.ks_haz_cd = now + 900;
			return true;
		}
		return false;
	}

	if ( a.mode == "melee" )
	{
		if ( d > 128 ) return true;
		if ( a.stage == 0 && ( dot > 0.85 || dt >= 250 ) )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "+melee" );
			a.held_key = "melee";
			a.stage = 1;
			a.t1 = now;
		}
		else if ( a.stage == 1 && now - a.t1 >= 200 )
		{
			self.ks_haz_cd = now + 400;
			return true;
		}
		return false;
	}

	// Default mode == "shoot": ADS + fire while lined up on the turret/IMS/mine/TI/gear.
	if ( ks_hazard_is_mine( a.h.kind ) && d < 165 )
	{
		if ( isdefined( a.held_key ) )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "-" + a.held_key );
			a.held_key = undefined;
		}
		if ( isdefined( a.held_ads ) && a.held_ads )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" );
			a.held_ads = undefined;
		}
		a.mode = "evade";
		a.aim_pt = undefined;
		a.move_pt = self ks_hazard_evade_pt( a.h );
		return false;
	}
	curw = self getcurrentweapon();
	if ( curw == "none" || issubstr( curw, "riotshield" ) || self getweaponammoclip( curw ) <= 0 ||
	     !getdvarint( "bots_play_fire" ) || !self ks_hazard_weapon_ok( curw, aim_pt, d ) )
	{
		if ( isdefined( a.held_key ) )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "-" + a.held_key );
			a.held_key = undefined;
		}
		if ( isdefined( a.held_ads ) && a.held_ads )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" );
			a.held_ads = undefined;
		}
		if ( ks_hazard_is_mine( a.h.kind ) && d <= 210 )
		{
			a.mode = "evade";
			a.aim_pt = undefined;
			a.move_pt = self ks_hazard_evade_pt( a.h );
			return false;
		}
		self.ks_haz_cd = now + 800;
		return true;
	}

	if ( a.h.kind == "ims" && d < 220 && !isdefined( a.move_pt ) )
		a.move_pt = self ks_hazard_evade_pt( a.h );
	else if ( ks_hazard_is_mine( a.h.kind ) )
	{
		if ( d <= 220 )
		{
			if ( !isdefined( a.move_pt ) ) a.move_pt = self.origin;
		}
		else if ( isdefined( a.move_pt ) )
		{
			a.move_pt = undefined;
		}
	}

	want_ads = getdvarint( "bots_play_ads" ) && ( d > 180 || ks_hazard_is_small( a.h.kind ) ) && !issubstr( curw, "_akimbo" ) && weaponclass( curw ) != "spread";
	if ( want_ads && !( isdefined( a.held_ads ) && a.held_ads ) && dot > 0.85 )
	{
		self maps\mp\bots\_bot_engine::engine_brain_key( "+ads" );
		a.held_ads = true;
	}
	if ( ks_hazard_is_small( a.h.kind ) )
	{
		lined_up = ( dot > 0.995 ) && ( !want_ads || self playerads() >= 0.80 );
		if ( lined_up )
		{
			if ( !isdefined( a.burst_t0 ) ) a.burst_t0 = now;
			cycle_ms = ( now - a.burst_t0 ) % 220;
			if ( cycle_ms < 120 )
			{
				if ( !( isdefined( a.held_key ) && a.held_key == "fire" ) )
				{
					self maps\mp\bots\_bot_engine::engine_brain_key( "+fire" );
					a.held_key = "fire";
				}
			}
			else if ( isdefined( a.held_key ) && a.held_key == "fire" )
			{
				self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" );
				a.held_key = undefined;
			}
		}
		else
		{
			a.burst_t0 = undefined;
			if ( isdefined( a.held_key ) && a.held_key == "fire" )
			{
				self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" );
				a.held_key = undefined;
			}
		}
	}
	else if ( dot > 0.94 )
	{
		if ( !( isdefined( a.held_key ) && a.held_key == "fire" ) )
		{
			self maps\mp\bots\_bot_engine::engine_brain_key( "+fire" );
			a.held_key = "fire";
		}
	}
	else if ( isdefined( a.held_key ) && a.held_key == "fire" )
	{
		self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" );
		a.held_key = undefined;
	}
	return false;
}

// True when taking Drop Zone crate `target` would leave 0 unclaimed airdrop_grnd
// crates for a living human teammate within 350 u of level.grnd_zone (or the crate itself).
ks_grnd_save_crate_for_human( target, now )
{
	if ( !isdefined( level.gametype ) || level.gametype != "grnd" ) return false;
	if ( !isdefined( level.players ) || !isdefined( self.team ) ) return false;
	zone_pt = target.origin;
	if ( isdefined( level.grnd_zone ) && isdefined( level.grnd_zone.origin ) )
		zone_pt = level.grnd_zone.origin;
	human_near = false;
	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];
		if ( !isdefined( p ) || !isreallyalive( p ) || p is_bot() ) continue;
		if ( !isdefined( p.team ) || p.team != self.team ) continue;
		if ( distancesquared( p.origin, zone_pt ) <= 350 * 350 ||
		     distancesquared( p.origin, target.origin ) <= 350 * 350 )
		{
			human_near = true;
			break;
		}
	}
	if ( !human_near ) return false;
	unclaimed = 0;
	if ( isdefined( level.bot_ks_crates ) )
	{
		for ( i = 0; i < level.bot_ks_crates.size; i++ )
		{
			c = level.bot_ks_crates[ i ];
			if ( !isdefined( c ) || !isdefined( c.mode ) ) continue;
			if ( !isdefined( c.droptype ) || c.droptype != "airdrop_grnd" ) continue;
			if ( !self ks_crate_safe_for_bot( c ) ) continue;
			if ( isdefined( c.bot_claimer ) && isalive( c.bot_claimer ) &&
			     c.bot_claimer != self && isdefined( c.bot_claim_t ) && now - c.bot_claim_t < 6000 )
				continue;
			unclaimed++;
		}
	}
	return unclaimed <= 1;
}

ks_aa_share_default()
{
	return 25;
}

ks_aa_share()
{
	raw = getdvar( "bots_ks_aa_share" );
	if ( !isdefined( raw ) || raw == "" )
	{
		return ks_aa_share_default();
	}

	return getdvarint( "bots_ks_aa_share" );
}

// Prioritize Teamplayer, Heavy, and Rifleman for AA Stinger duty;
// exempt Quickscoper, Rambo, and Rusher so they keep the sidearm their playstyle depends on.
ks_aa_is_carrier()
{
	share = ks_aa_share();
	if ( share <= 0 ) return 0;
	if ( share >= 100 ) return 1;

	arch = self maps\mp\bots\_bot_personality::BotPersonality();
	if ( !isdefined( arch ) ) arch = "";
	if ( arch == "quickscoper" || arch == "rambo" || arch == "rusher" )
		return 0;

	if ( !isdefined( self.bot_ks_aa_roll ) )
	{
		self.bot_ks_aa_roll = randomint( 100 );
	}

	eff = int( share * 0.7 );
	if ( arch == "teamplayer" || arch == "heavy" || arch == "rifleman" )
	{
		eff = int( share * 1.8 );
		if ( eff > 85 ) eff = 85;
	}

	if ( self.bot_ks_aa_roll < eff )
	{
		return 1;
	}

	return 0;
}

ks_mode( name )
{
    switch ( name )
    {
        case "airdrop_assault":
        case "airdrop_sentry_minigun":
        case "airdrop_remote_tank":
        case "airdrop_juggernaut":
        case "airdrop_trap":
        case "airdrop_juggernaut_recon":
        case "escort_airdrop": return "marker";
        case "deployable_vest": return "vest";
        case "sentry":
        case "sam_turret":
        case "remote_mg_turret":
        case "ims":
        case "remote_uav":
        case "remote_tank": return "place";
        case "precision_airstrike":
        case "stealth_airstrike":
        case "littlebird_flock":
        case "osprey_gunner": return "location";
        case "predator_missile":
        case "ac130":
        case "remote_mortar": return "camera";
        case "helicopter":
        case "helicopter_flares":
        case "littlebird_support":
        case "uav":
        case "uav_support":
        case "counter_uav":
        case "triple_uav":
        case "nuke":
        case "emp": return "instant";
    }
    return "unsupported";
}

ks_sky( point )
{
    return bullettracepassed( point + ( 0, 0, 32 ), point + ( 0, 0, 8192 ), false, self );
}

pred_missile_observe( body, item )
{
    if ( !isdefined( body ) || !isdefined( item ) || item != "remotemissile_projectile_mp" ) return;
    self.bot_pred_missile = body;
}

pred_missile_body()
{
    if ( !self isusingremote() || !isdefined( self.bot_pred_missile ) ) return undefined;
    return self.bot_pred_missile;
}

bot_seat_tank()
{
    if ( !isdefined( level.ugvs ) ) return undefined;
    keys = getarraykeys( level.ugvs );
    for ( i = 0; i < keys.size; i++ )
    {
        u = level.ugvs[ keys[ i ] ];
        if ( isdefined( u ) && isdefined( u.owner ) && u.owner == self ) return u;
    }
    return undefined;
}

/* ALWAYS require level.ac130inuse (stock _ac130.gsc:580 sets level.ac130player = level.players[0]
   at map start, which otherwise misidentifies slot-0 Predator pilots as AC-130!). */
bot_seat_kind()
{
    if ( !self isusingremote() ) return "none";
    if ( isdefined( level.ac130inuse ) && level.ac130inuse &&
         isdefined( level.ac130player ) && level.ac130player == self &&
         isdefined( level.ac130 ) && isdefined( level.ac130.planemodel ) )
        return "ac130";
    if ( isdefined( level.remote_mortar ) && isdefined( level.remote_mortar.owner ) && level.remote_mortar.owner == self )
        return "mortar";
    if ( isdefined( self.remoteuav ) && isdefined( self.remoteuav.owner ) && self.remoteuav.owner == self &&
         isdefined( self.remoteuav.playerlinked ) && self.remoteuav.playerlinked )
        return "uav";
    if ( isdefined( self.using_remote_tank ) && self.using_remote_tank && isdefined( self bot_seat_tank() ) )
        return "tank";
    if ( isdefined( self.using_remote_turret ) && self.using_remote_turret &&
         isdefined( self.remoteturretlist ) && self.remoteturretlist.size > 0 && isdefined( self.remoteturretlist[ 0 ] ) )
        return "turret";
    if ( isdefined( level.chopper ) && isdefined( level.chopper.gunner ) && level.chopper.gunner == self )
        return "minigun";
    if ( isdefined( self pred_missile_body() ) ) return "pred";
    return "none";
}

bot_seat_body( kind )
{
    if ( kind == "ac130" ) return level.ac130.planemodel;
    if ( kind == "mortar" ) return level.remote_mortar;
    if ( kind == "uav" ) return self.remoteuav;
    if ( kind == "tank" ) return self bot_seat_tank();
    if ( kind == "turret" ) return self.remoteturretlist[ 0 ];
    if ( kind == "minigun" ) return level.chopper;
    if ( kind == "pred" ) return self pred_missile_body();
    return undefined;
}

bot_ac130_lead( aimpos, target, eye, scale )
{
    if ( !isdefined( target ) || !isplayer( target ) ) return aimpos;
    if ( !isdefined( scale ) ) scale = 1.0;
    gun = self getcurrentweapon(); speed = 0;
    if ( gun == "ac130_105mm_mp" ) speed = 3000;
    else if ( gun == "ac130_40mm_mp" ) speed = 5000;
    else if ( gun == "ac130_25mm_mp" ) speed = 10000;
    if ( !speed ) return aimpos;
    v = target getvelocity();
    ft = distance( eye, aimpos ) / speed;
    return aimpos + ( v[ 0 ] * ft * scale, v[ 1 ] * ft * scale, 0 );
}

bot_seat_native_clear()
{
    if ( !isdefined( self.bot_native_seat ) ) return;
    st = self.bot_native_seat;
    if ( isdefined( st.firing ) && st.firing ) self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" );
    if ( isdefined( st.zooming ) && st.zooming ) self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" );
    if ( isdefined( st.gostand ) && st.gostand ) self maps\mp\bots\_bot_engine::engine_brain_key( "-gostand" );
    if ( isdefined( st.sprint ) && st.sprint ) self maps\mp\bots\_bot_engine::engine_brain_key( "-sprint" );
    if ( isdefined( st.frag ) && st.frag ) self maps\mp\bots\_bot_engine::engine_brain_key( "-frag" );
    if ( isdefined( st.activate ) && st.activate ) self maps\mp\bots\_bot_engine::engine_brain_key( "-activate" );
    if ( isdefined( st.moved ) && st.moved ) self maps\mp\bots\_bot_engine::engine_brain_move( 0, 0 );
    if ( isdefined( st.remote ) && st.remote )
    {
        self maps\mp\bots\_bot_engine::engine_brain_key( "-remote" );
        self maps\mp\bots\_bot_engine::engine_brain_remote( 0, 0 );
    }
    self.bot_native_seat = undefined;
}

/* After a ride ends (if the body survived), glance toward the nearest open lane as the gun comes up. */
ride_note_exit_glance()
{
    if ( !isalive( self ) ) return;
    eye = self geteye();
    best_f = -1.0;
    best_pt = eye + anglestoforward( ( 0, self getplayerangles()[ 1 ], 0 ) ) * 240;
    for ( i = 0; i < 6; i++ )
    {
        fwd = anglestoforward( ( 0, i * 60, 0 ) );
        tr = bullettrace( eye, eye + fwd * 480, false, self );
        if ( tr[ "fraction" ] > best_f )
        {
            best_f = tr[ "fraction" ];
            best_pt = eye + fwd * 260;
        }
    }
    self.bot_ride_glance_pt = best_pt;
    self.bot_ride_glance_t = gettime() + 700;
}

/* ============================================================================
   Piloted Air Rides: Fair, Smooth, Human-Feeling Controllers
   (Predator, AC-130, Reaper — strictly active when bots_rides == 1)
   ============================================================================ */

/* 5-second spawn protection until fresh spawn fires first. */
ride_spawn_protected( p, now )
{
    if ( !isdefined( p.lastspawntime ) ) return false;
    if ( now - p.lastspawntime >= 5000 ) return false;
    if ( isdefined( p.bot_lastround_t ) && p.bot_lastround_t >= p.lastspawntime ) return false;
    return true;
}

/* Assassin (specialty_coldblooded) is invisible while still or firing silenced;
   noticed after ~1.0 s of fast movement or unsilenced fire in view, lost after ~1.5 s quiet.
   Blind Eye is ignored on human-controlled rides (AI streaks only). */
ride_assassin_noticed( p, st, now )
{
    if ( !p _hasperk( "specialty_coldblooded" ) ) return true;
    id = p getentitynumber();
    vel = p getvelocity();
    fast_move = ( vel[ 0 ] * vel[ 0 ] + vel[ 1 ] * vel[ 1 ] ) > 155 * 155;
    w = p getcurrentweapon();
    unsil_fire = isdefined( p.bot_lastround_t ) && now - p.bot_lastround_t <= 1000 &&
                 ( !isdefined( w ) || !issubstr( w, "_silencer" ) );

    if ( !isdefined( st.asn_t ) ) { st.asn_t = []; st.asn_q = []; }
    if ( !isdefined( st.asn_t[ id ] ) ) st.asn_t[ id ] = 0;
    if ( !isdefined( st.asn_q[ id ] ) ) st.asn_q[ id ] = 0;

    if ( fast_move || unsil_fire )
    {
        st.asn_t[ id ] += 50;
        if ( st.asn_t[ id ] > 1500 ) st.asn_t[ id ] = 1500;
        st.asn_q[ id ] = 0;
    }
    else if ( st.asn_t[ id ] >= 1000 )
    {
        st.asn_q[ id ] += 50;
        if ( st.asn_q[ id ] >= 1500 )
        {
            st.asn_t[ id ] = 0;
            st.asn_q[ id ] = 0;
        }
    }
    else
    {
        st.asn_t[ id ] = 0;
    }
    return st.asn_t[ id ] >= 1000;
}

/* Exact stock camera origin, angles, base gimbal angles, and active zoom FOV. */
ride_camera( kind, body )
{
    cam = spawnstruct();
    cam.ignore = body;
    cam.base_ang = undefined;
    if ( kind == "pred" )
    {
        cam.origin = body.origin;
        cam.angles = body.angles;
        cam.fov_dot = 0.78;
        return cam;
    }
    if ( kind == "ac130" )
    {
        org = undefined;
        if ( isdefined( level.ac130 ) )
        {
            org = level.ac130 gettagorigin( "tag_player" );
            cam.base_ang = level.ac130 gettagangles( "tag_player" );
        }
        if ( !isdefined( org ) ) org = self geteye();
        cam.origin = org;
        cam.angles = self getplayerangles();
        gun = self getcurrentweapon();
        if ( gun == "ac130_25mm_mp" ) cam.fov_dot = 0.985;
        else if ( gun == "ac130_40mm_mp" ) cam.fov_dot = 0.95;
        else cam.fov_dot = 0.85;
        return cam;
    }
    if ( kind == "uav" )
    {
        org = body gettagorigin( "tag_turret" );
        if ( !isdefined( org ) ) org = body.origin;
        cam.origin = org;
        cam.angles = self getplayerangles();
        cam.fov_dot = 0.82;
        return cam;
    }
    if ( kind == "turret" )
    {
        org = body gettagorigin( "tag_player" );
        if ( !isdefined( org ) ) org = body.origin + ( 0, 0, 32 );
        cam.origin = org;
        cam.angles = self getplayerangles();
        // Use stationary tripod body.angles (NOT rotating tag_player bone, which causes a runaway spin loop!).
        cam.base_ang = body.angles;
        cam.fov_dot = 0.85;
        return cam;
    }
    if ( kind == "tank" )
    {
        org = undefined;
        if ( isdefined( body.mgturret ) ) org = body.mgturret gettagorigin( "tag_player" );
        if ( !isdefined( org ) ) org = body.origin + ( 0, 0, 36 );
        cam.origin = org;
        cam.angles = self getplayerangles();
        cam.fov_dot = 0.85;
        return cam;
    }
    // Reaper (remote_mortar): stock _remotemortar.gsc:125 links tag_player (40/40 yaw, 25 up / 40 down pitch).
    org = body gettagorigin( "tag_player" );
    if ( !isdefined( org ) ) org = self geteye();
    cam.origin = org;
    cam.angles = self getplayerangles();
    cam.base_ang = body gettagangles( "tag_player" );
    zoomed = ( self getcurrentweapon() == "mortar_remote_zoom_mp" ) || ( isdefined( body.zoomed ) && body.zoomed );
    if ( zoomed ) cam.fov_dot = 0.96;
    else cam.fov_dot = 0.88;
    return cam;
}

ride_in_gimbal( kind, desired, base_ang )
{
    if ( !isdefined( base_ang ) || kind == "pred" || kind == "uav" || kind == "tank" ) return true;
    dp = angleclamp180( desired[ 0 ] - base_ang[ 0 ] );
    dy = angleclamp180( desired[ 1 ] - base_ang[ 1 ] );
    if ( kind == "ac130" )
        return abs( dy ) <= 34 && abs( dp ) <= 34;
    if ( kind == "mortar" )
        return abs( dy ) <= 39 && dp >= -24 && dp <= 39;
    if ( kind == "turret" )
        return abs( dy ) <= 175 && dp >= -48 && dp <= 23;
    return true;
}

ride_clamp_gimbal( kind, ang, base_ang )
{
    if ( !isdefined( base_ang ) || kind == "pred" || kind == "uav" || kind == "tank" ) return ang;
    dp = angleclamp180( ang[ 0 ] - base_ang[ 0 ] );
    dy = angleclamp180( ang[ 1 ] - base_ang[ 1 ] );
    if ( kind == "ac130" )
    {
        if ( dy > 34 ) dy = 34;
        if ( dy < -34 ) dy = -34;
        if ( dp > 34 ) dp = 34;
        if ( dp < -34 ) dp = -34;
    }
    else if ( kind == "mortar" )
    {
        if ( dy > 39 ) dy = 39;
        if ( dy < -39 ) dy = -39;
        if ( dp > 39 ) dp = 39;
        if ( dp < -24 ) dp = -24;
    }
    else if ( kind == "turret" )
    {
        if ( dy > 175 ) dy = 175;
        if ( dy < -175 ) dy = -175;
        if ( dp > 23 ) dp = 23;
        if ( dp < -48 ) dp = -48;
    }
    return ( angleclamp180( base_ang[ 0 ] + dp ), angleclamp180( base_ang[ 1 ] + dy ), 0 );
}

ride_skill_params()
{
    sp = spawnstruct();
    // Difficulty v3.2 Sec 5.1 #7: continuous curve3(reflexes, aim) mirroring botskill::ride_skill_params() when bots_skill_sheet >= 1.
    if ( getdvarint( "bots_skill_sheet" ) >= 1 )
    {
        prof = self maps\mp\bots\_bot_difficulty::diff_profile();
        if ( prof.unfair_override )
        {
            sp.notice_ms = 200;
            sp.max_deg = 7.2;
            sp.lead = 1.00;
            sp.remote_speed = 1.35;
            return sp;
        }
        nsk = 0.70 * prof.reflexes + 0.30 * prof.aim;
        sp.notice_ms = int( maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( nsk, 1150.0, 650.0, 320.0 ), 250.0, 1200.0 ) + 0.5 );
        sp.max_deg = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.aim, 2.2, 3.8, 6.6 ), 1.8, 7.5 );
        sp.lead = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.aim, 0.10, 0.65, 0.96 ), 0.05, 1.0 );
        sp.remote_speed = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.aim, 0.60, 0.95, 1.25 ), 0.55, 1.35 );
        return sp;
    }

    base = self maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
    if ( !isdefined( base ) ) base = 2;
    if ( base <= 1 ) { sp.notice_ms = 950; sp.max_deg = 2.4; sp.lead = 0.40; }
    else if ( base == 2 ) { sp.notice_ms = 650; sp.max_deg = 3.8; sp.lead = 0.65; }
    else if ( base == 3 ) { sp.notice_ms = 480; sp.max_deg = 5.2; sp.lead = 0.85; }
    else { sp.notice_ms = 350; sp.max_deg = 6.8; sp.lead = 0.95; }
    return sp;
}

ride_smooth_angles( cur, desired, max_deg, kind, base_ang )
{
    dp = angleclamp180( desired[ 0 ] - cur[ 0 ] );
    dy = angleclamp180( desired[ 1 ] - cur[ 1 ] );
    sp = dp * 0.22;
    sy = dy * 0.22;
    if ( sp > max_deg ) sp = max_deg;
    if ( sp < 0 - max_deg ) sp = 0 - max_deg;
    if ( sy > max_deg ) sy = max_deg;
    if ( sy < 0 - max_deg ) sy = 0 - max_deg;
    nxt = ( angleclamp180( cur[ 0 ] + sp ), angleclamp180( cur[ 1 ] + sy ), 0 );
    return ride_clamp_gimbal( kind, nxt, base_ang );
}

ride_ff_safe( impact_pos, blast_r )
{
    if ( !isdefined( level.teambased ) || !level.teambased ) return true;
    if ( !isdefined( level.friendlyfire ) || level.friendlyfire == 0 ) return true;
    if ( !isdefined( level.players ) ) return true;
    r2 = blast_r * blast_r;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
        if ( isdefined( p.team ) && isdefined( self.team ) && p.team == self.team )
        {
            if ( distancesquared( p.origin, impact_pos ) <= r2 ) return false;
        }
    }
    return true;
}

ride_impact_clear( cam_origin, aim_pt, ignore )
{
    tr = bullettrace( cam_origin, aim_pt, false, ignore );
    if ( tr[ "fraction" ] >= 0.94 ) return true;
    if ( isdefined( tr[ "position" ] ) && distancesquared( tr[ "position" ], aim_pt ) <= 260 * 260 )
        return true;
    return false;
}

ride_enemies_alive()
{
    if ( !isdefined( level.players ) ) return 0;
    tb = isdefined( level.teambased ) && level.teambased;
    n = 0;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
        if ( isdefined( p.sessionstate ) && p.sessionstate != "playing" ) continue;
        if ( tb && isdefined( p.team ) && isdefined( self.team ) && p.team == self.team ) continue;
        n++;
    }
    return n;
}

/* Returns a blinking/contested objective,
   planted bomb (sd/dd/sab), HQ/Drop Zone, or publicly pinged exposed carrier for streak glances/strikes. */
ride_hot_objective()
{
    gt = "";
    if ( isdefined( level.gametype ) ) gt = level.gametype;
    ms_on = getdvarint( "bots_mode_strategy" ) >= 1;

    if ( ( gt == "sd" || ( ms_on && ( gt == "dd" || gt == "sab" ) ) ) &&
         isdefined( level.bombplanted ) && level.bombplanted &&
         isdefined( level.bombzones ) )
    {
        bz_keys = getarraykeys( level.bombzones );
        for ( i = 0; i < bz_keys.size; i++ )
        {
            bz = level.bombzones[ bz_keys[ i ] ];
            if ( !isdefined( bz ) || !isdefined( bz.curorigin ) ) continue;
            if ( gt == "dd" && !( isdefined( bz.bombplanted ) && bz.bombplanted ) ) continue;
            return bz.curorigin;
        }
    }
    if ( isdefined( level.flags ) )
    {
        for ( i = 0; i < level.flags.size; i++ )
        {
            f = level.flags[ i ];
            if ( !isdefined( f ) || !isdefined( f.origin ) ) continue;
            if ( isdefined( f.useobj ) && isdefined( f.useobj.claimteam ) && f.useobj.claimteam != "none" )
                return f.origin;
        }
    }
    if ( isdefined( level.radioobject ) && isdefined( level.radioobject.curorigin ) )
        return level.radioobject.curorigin;
    if ( isdefined( level.grnd_zone ) && isdefined( level.grnd_zone.origin ) )
        return level.grnd_zone.origin;

    // Mode Strategies Sec 3 #6: publicly pinged exposed carriers (strictly public game-object curorigin, zero hidden coords).
    if ( ms_on )
    {
        if ( gt == "sab" && isdefined( level.sabbomb ) && isdefined( level.sabbomb.carrier ) &&
             isdefined( level.sabbomb.curorigin ) && self sc_is_enemy_ent( level.sabbomb.carrier ) )
            return level.sabbomb.curorigin;
        if ( gt == "tdef" && isdefined( level.gameflag ) && isdefined( level.gameflag.carrier ) &&
             isdefined( level.gameflag.curorigin ) && self sc_is_enemy_ent( level.gameflag.carrier ) )
            return level.gameflag.curorigin;
        if ( ( gt == "ctf" || gt == "ctfpro" ) && isdefined( level.teamflags ) && isdefined( self.team ) )
        {
            own_f = level.teamflags[ self.team ];
            if ( isdefined( own_f ) && isdefined( own_f.carrier ) && isdefined( own_f.curorigin ) &&
                 self sc_is_enemy_ent( own_f.carrier ) )
                return own_f.curorigin;
        }
    }
    return undefined;
}

/* S&D planted friendly bomb info (origin + time left in ms, or undefined). */
ride_sd_planted_bomb()
{
    if ( !self sc_sd_post_plant_team() ) return undefined;
    if ( self ride_enemies_alive() <= 0 ) return undefined;
    pos = undefined;
    if ( isdefined( level.bombzones ) )
    {
        for ( i = 0; i < level.bombzones.size; i++ )
        {
            if ( isdefined( level.bombzones[ i ] ) && isdefined( level.bombzones[ i ].curorigin ) )
            { pos = level.bombzones[ i ].curorigin; break; }
        }
    }
    if ( !isdefined( pos ) ) return undefined;
    info = spawnstruct();
    info.pos = pos;
    info.bleft = 45000;
    if ( isdefined( level.bombtimer ) && isdefined( level.bombplantedtime ) )
        info.bleft = int( level.bombtimer * 1000 ) - ( gettime() - level.bombplantedtime );
    return info;
}

/* Collects all fairly visible, non-spawn-protected, in-FOV, in-gimbal enemies on screen right now. */
ride_scan_visible( kind, cam, st, now )
{
    vis = [];
    if ( !isdefined( level.players ) ) return vis;
    tb = isdefined( level.teambased ) && level.teambased;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
        if ( isdefined( p.sessionstate ) && p.sessionstate != "playing" ) continue;
        if ( tb && isdefined( p.team ) && isdefined( self.team ) && p.team == self.team ) continue;
        if ( ride_spawn_protected( p, now ) ) continue;
        if ( kind == "uav" && isdefined( p.uavremotemarkedby ) ) continue;

        pt = p gettagorigin( "j_spine4" );
        if ( !isdefined( pt ) ) pt = p.origin + ( 0, 0, 40 );
        if ( kind == "pred" && !self ks_sky( p.origin ) ) continue;
        dot = getConeDot( pt, cam.origin, cam.angles );
        req_dot = cam.fov_dot;
        if ( kind == "mortar" && isdefined( st.tgt_ent ) && st.tgt_ent == p && req_dot > 0.90 ) req_dot = 0.90;
        if ( dot < req_dot ) continue;
        desired = vectortoangles( pt - cam.origin );
        if ( !ride_in_gimbal( kind, desired, cam.base_ang ) ) continue;
        if ( !bullettracepassed( cam.origin, pt, false, cam.ignore ) ) continue;
        if ( !self ride_assassin_noticed( p, st, now ) ) continue;

        e = spawnstruct();
        e.p = p;
        e.pos = pt;
        e.dot = dot;
        e.group = 1;
        vis[ vis.size ] = e;
    }

    // Count nearby visible cluster mates for group preference (Predator / 105mm / Reaper).
    cl_r = 260;
    if ( kind == "pred" ) cl_r = 320;
    cl_r2 = cl_r * cl_r;
    for ( i = 0; i < vis.size; i++ )
    {
        cnt = 1;
        for ( j = 0; j < vis.size; j++ )
        {
            if ( i != j && distancesquared( vis[ i ].pos, vis[ j ].pos ) <= cl_r2 ) cnt++;
        }
        vis[ i ].group = cnt;
    }
    return vis;
}

ride_pick_best( vis, blast_r, prefer_ent )
{
    best = undefined;
    best_sc = -999999;
    hot = ride_hot_objective();
    for ( i = 0; i < vis.size; i++ )
    {
        v = vis[ i ];
        if ( !self ride_ff_safe( v.pos, blast_r ) ) continue;
        sc = v.group * 400 + int( v.dot * 200 );
        if ( isdefined( prefer_ent ) && v.p == prefer_ent ) sc += 140;
        if ( isdefined( hot ) && distancesquared( v.pos, hot ) <= 360 * 360 ) sc += 180;
        if ( sc > best_sc ) { best_sc = sc; best = v; }
    }
    return best;
}

/* Gentle objective / map-center scanning point when screen is empty. */
ride_empty_scan_pt( kind, cam, st, now )
{
    if ( !isdefined( st.scan_t ) || now - st.scan_t >= 2600 )
    {
        st.scan_t = now;
        if ( !isdefined( st.scan_i ) ) st.scan_i = 0;
        else st.scan_i++;
        hot = ride_hot_objective();
        if ( isdefined( hot ) && st.scan_i % 2 == 0 )
        {
            st.scan_pt = hot;
        }
        else
        {
            mc = ( 0, 0, 0 );
            if ( isdefined( level.mapcenter ) ) mc = level.mapcenter;
            ang = ( st.scan_i * 75 ) % 360;
            off = anglestoforward( ( 0, ang, 0 ) ) * 420;
            st.scan_pt = mc + off;
        }
    }
    return st.scan_pt;
}

/* Predator Missile: survey 0.8-1.5 s, smooth steer, max 1 mid-flight switch, boost when lined up, 409 u FF check. */
ride_step_pred( st, cam, sp, now )
{
    vis = self ride_scan_visible( "pred", cam, st, now );
    cur_ok = false;
    if ( isdefined( st.tgt_ent ) )
    {
        for ( i = 0; i < vis.size; i++ )
        {
            if ( vis[ i ].p == st.tgt_ent && self ride_ff_safe( vis[ i ].pos, 409 ) )
            {
                st.tgt_pos = vis[ i ].pos;
                cur_ok = true;
                break;
            }
        }
    }

    if ( !cur_ok )
    {
        can_pick = !isdefined( st.tgt_ent ) || ( isdefined( st.pred_switches ) && st.pred_switches < 1 );
        if ( can_pick )
        {
            pick = self ride_pick_best( vis, 409, undefined );
            if ( isdefined( pick ) )
            {
                if ( isdefined( st.tgt_ent ) && st.tgt_ent != pick.p ) st.pred_switches++;
                st.tgt_ent = pick.p;
                st.tgt_pos = pick.pos;
                st.tgt_seen_t = now;
                cur_ok = true;
            }
        }
    }

    want_fire = false;
    aim_pt = st.tgt_pos;
    if ( !isdefined( aim_pt ) ) aim_pt = ride_hot_objective();

    if ( isdefined( aim_pt ) )
    {
        desired = vectortoangles( aim_pt - cam.origin );
        err = ( angleclamp180( desired[ 0 ] - cam.angles[ 0 ] ), angleclamp180( desired[ 1 ] - cam.angles[ 1 ] ), 0 );
        furthest = self maps\mp\bots\_bot_difficulty::diff_val( "remote_furthest" );
        speed = self maps\mp\bots\_bot_difficulty::diff_val( "remote_speed" );
        mag = length( err );
        cmd = ( 0, 0, 0 );
        if ( mag > 0 && furthest > 0 ) cmd = vectornormalize( err ) * speed * min( 1, mag / furthest );
        self maps\mp\bots\_bot_engine::engine_brain_remote( int( cmd[ 0 ] ), int( cmd[ 1 ] ) );
        if ( !st.remote ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+remote" ); st.remote = true; }

        survey_ms = 800;
        if ( sp.notice_ms > survey_ms ) survey_ms = sp.notice_ms;
        dot = getConeDot( aim_pt, cam.origin, cam.angles );
        if ( !st.boosted && cur_ok && dot > 0.96 && now - st.began >= survey_ms &&
             self ride_ff_safe( aim_pt, 409 ) && getdvarint( "bots_play_fire" ) )
        {
            want_fire = true;
            st.boosted = true;
        }
    }
    else if ( !st.remote )
    {
        self maps\mp\bots\_bot_engine::engine_brain_key( "+remote" );
        st.remote = true;
    }

    return want_fire;
}

/* AC-130 next-gun cycle: 105mm -> 40mm -> 25mm -> 105mm. */
ride_ac130_next_gun( curw )
{
    order = [ "ac130_105mm_mp", "ac130_40mm_mp", "ac130_25mm_mp" ];
    if ( curw == "ac130_105mm_mp" ) order = [ "ac130_40mm_mp", "ac130_25mm_mp", "ac130_105mm_mp" ];
    else if ( curw == "ac130_40mm_mp" ) order = [ "ac130_25mm_mp", "ac130_105mm_mp", "ac130_40mm_mp" ];
    else if ( curw == "ac130_25mm_mp" ) order = [ "ac130_105mm_mp", "ac130_40mm_mp", "ac130_25mm_mp" ];
    for ( i = 0; i < order.size; i++ )
    {
        if ( self hasweapon( order[ i ] ) && self getweaponammoclip( order[ i ] ) > 0 )
            return order[ i ];
    }
    return undefined;
}

/* AC-130: 105->40->25 rhythm, 1-target world-position memory, smooth orbit-compensated aim,
   simple velocity lead, roof check, Hardcore FF check, doorway splash, and S&D bomb zoom/last-6s splash. */
ride_step_ac130( st, cam, sp, now )
{
    curw = self getcurrentweapon();
    if ( curw != "ac130_105mm_mp" && curw != "ac130_40mm_mp" && curw != "ac130_25mm_mp" )
        curw = "ac130_105mm_mp";

    if ( !isdefined( st.gun_w ) || st.gun_w != curw )
    {
        st.gun_w = curw;
        st.gun_t = now;
        st.empty25_t = -1;
    }

    // Empty-clip cycle: 105mm -> 40mm -> 25mm -> back to 105mm.
    if ( self getweaponammoclip( curw ) <= 0 )
    {
        nxt = self ride_ac130_next_gun( curw );
        if ( isdefined( nxt ) && nxt != curw )
        {
            self switchtoweapon( nxt );
            st.gun_w = nxt;
            st.gun_t = now;
            st.empty25_t = -1;
            return false;
        }
        return false;
    }

    blast_r = 450;
    if ( curw == "ac130_40mm_mp" ) blast_r = 250;
    else if ( curw == "ac130_25mm_mp" ) blast_r = 120;

    vis = self ride_scan_visible( "ac130", cam, st, now );
    pick = self ride_pick_best( vis, blast_r, st.tgt_ent );

    // ~15-line 1-target world-position memory while on wide 105mm / 40mm so 25mm slews onto a live survivor!
    if ( curw != "ac130_25mm_mp" && vis.size >= 2 && isdefined( pick ) )
    {
        for ( i = 0; i < vis.size; i++ )
        {
            if ( vis[ i ].p != pick.p )
            {
                st.mem_ent = vis[ i ].p;
                st.mem_pos = vis[ i ].pos;
                st.mem_t = now;
                break;
            }
        }
    }

    // Simple doorway intuition: if watched target just ducked indoors, allow 1 splash shot within 2 s.
    if ( !isdefined( pick ) && isdefined( st.tgt_ent ) && isalive( st.tgt_ent ) && isdefined( st.tgt_pos ) &&
         ( !isdefined( st.duck_t ) || now - st.duck_t > 2500 ) )
    {
        st.duck_pos = st.tgt_pos;
        st.duck_t = now;
        st.duck_shot = false;
    }

    aim_pt = undefined;
    can_shoot = false;

    if ( isdefined( pick ) )
    {
        if ( !isdefined( st.tgt_ent ) || st.tgt_ent != pick.p )
            st.tgt_seen_t = now;
        st.tgt_ent = pick.p;
        st.tgt_pos = pick.pos;
        st.empty25_t = -1;
        aim_pt = self bot_ac130_lead( pick.pos, pick.p, cam.origin, sp.lead );
        noticed = ( now - st.tgt_seen_t >= sp.notice_ms );
        // 105mm prefers a group of 2+ for ~2.2 s before spending on a lone visible target.
        ok_105 = ( curw != "ac130_105mm_mp" ) || ( pick.group >= 2 ) || ( now - st.gun_t >= 2200 );
        if ( noticed && ok_105 && self ride_ff_safe( aim_pt, blast_r ) &&
             ride_impact_clear( cam.origin, aim_pt, cam.ignore ) )
            can_shoot = true;
    }
    else
    {
        st.tgt_ent = undefined;
        // 25mm: slew onto remembered live survivor first; pop back wide after ~0.8 s if nobody is visible.
        if ( curw == "ac130_25mm_mp" )
        {
            if ( isdefined( st.mem_pos ) && isdefined( st.mem_t ) && now - st.mem_t <= 4000 &&
                 ( !isdefined( st.mem_ent ) || isalive( st.mem_ent ) ) &&
                 ride_in_gimbal( "ac130", vectortoangles( st.mem_pos - cam.origin ), cam.base_ang ) )
            {
                aim_pt = st.mem_pos;
            }
            if ( st.empty25_t < 0 ) st.empty25_t = now;
            else if ( now - st.empty25_t >= 800 )
            {
                wide = undefined;
                if ( self hasweapon( "ac130_105mm_mp" ) && self getweaponammoclip( "ac130_105mm_mp" ) > 0 ) wide = "ac130_105mm_mp";
                else if ( self hasweapon( "ac130_40mm_mp" ) && self getweaponammoclip( "ac130_40mm_mp" ) > 0 ) wide = "ac130_40mm_mp";
                else if ( self hasweapon( "ac130_105mm_mp" ) ) wide = "ac130_105mm_mp";
                if ( isdefined( wide ) )
                {
                    self switchtoweapon( wide );
                    st.gun_w = wide;
                    st.gun_t = now;
                    st.empty25_t = -1;
                    return false;
                }
            }
        }

        // Doorway splash (1 shot within 2 s on wide explosive shells).
        if ( !isdefined( aim_pt ) && curw != "ac130_25mm_mp" && isdefined( st.duck_pos ) &&
             isdefined( st.duck_t ) && now - st.duck_t <= 2000 && !( isdefined( st.duck_shot ) && st.duck_shot ) )
        {
            if ( self ride_ff_safe( st.duck_pos, blast_r ) && ride_impact_clear( cam.origin, st.duck_pos, cam.ignore ) )
            {
                aim_pt = st.duck_pos;
                can_shoot = true;
                st.duck_pending = true;
            }
        }

        // S&D planted bomb: glance & last 6 s desperation splash while enemy alive.
        if ( !isdefined( aim_pt ) )
        {
            binfo = self ride_sd_planted_bomb();
            if ( isdefined( binfo ) && ride_in_gimbal( "ac130", vectortoangles( binfo.pos - cam.origin ), cam.base_ang ) )
            {
                aim_pt = binfo.pos;
                if ( binfo.bleft <= 6000 && curw != "ac130_25mm_mp" && self ride_ff_safe( binfo.pos, blast_r ) &&
                     ride_impact_clear( cam.origin, binfo.pos, cam.ignore ) )
                    can_shoot = true;
            }
        }

        if ( !isdefined( aim_pt ) )
            aim_pt = self ride_empty_scan_pt( "ac130", cam, st, now );
    }

    desired = vectortoangles( aim_pt - cam.origin );
    nxt_ang = ride_smooth_angles( cam.angles, desired, sp.max_deg, "ac130", cam.base_ang );
    self maps\mp\bots\_bot_engine::engine_brain_angles( nxt_ang );

    dot = getConeDot( aim_pt, cam.origin, nxt_ang );
    fire_dot = 0.985;
    if ( curw == "ac130_105mm_mp" ) fire_dot = 0.975;
    if ( can_shoot && dot >= fire_dot && getdvarint( "bots_play_fire" ) )
    {
        if ( isdefined( st.duck_pending ) && st.duck_pending )
        {
            st.duck_shot = true;
            st.duck_pending = false;
        }
        return true;
    }
    return false;
}

/* Reaper: fire at best visible cluster/target, zoom smoothly (+ads), hold laser to impact,
   smoothly switch if target dies/ducks, Hardcore FF 200 u check. */
ride_step_reaper( st, cam, sp, now )
{
    vis = self ride_scan_visible( "mortar", cam, st, now );
    pick = self ride_pick_best( vis, 200, st.tgt_ent );
    in_flight = isdefined( self.firingreaper ) && self.firingreaper;

    if ( !isdefined( pick ) && isdefined( st.tgt_ent ) && isalive( st.tgt_ent ) && isdefined( st.tgt_pos ) &&
         ( !isdefined( st.duck_t ) || now - st.duck_t > 2500 ) )
    {
        st.duck_pos = st.tgt_pos;
        st.duck_t = now;
        st.duck_shot = false;
    }

    aim_pt = undefined;
    can_shoot = false;
    want_zoom = false;

    if ( isdefined( pick ) )
    {
        if ( !isdefined( st.tgt_ent ) || st.tgt_ent != pick.p )
            st.tgt_seen_t = now;
        st.tgt_ent = pick.p;
        st.tgt_pos = pick.pos;
        aim_pt = pick.pos;
        want_zoom = in_flight || ( getConeDot( aim_pt, cam.origin, cam.angles ) >= 0.94 );
        if ( !in_flight && now - st.tgt_seen_t >= sp.notice_ms && self ride_ff_safe( aim_pt, 200 ) &&
             ride_impact_clear( cam.origin, aim_pt, cam.ignore ) )
            can_shoot = true;
    }
    else
    {
        st.tgt_ent = undefined;
        if ( isdefined( st.duck_pos ) && isdefined( st.duck_t ) && now - st.duck_t <= 2000 &&
             ( in_flight || !( isdefined( st.duck_shot ) && st.duck_shot ) ) )
        {
            if ( self ride_ff_safe( st.duck_pos, 200 ) && ride_impact_clear( cam.origin, st.duck_pos, cam.ignore ) )
            {
                aim_pt = st.duck_pos;
                want_zoom = true;
                if ( !in_flight ) { can_shoot = true; st.duck_pending = true; }
            }
        }
        if ( !isdefined( aim_pt ) )
        {
            binfo = self ride_sd_planted_bomb();
            if ( isdefined( binfo ) && ride_in_gimbal( "mortar", vectortoangles( binfo.pos - cam.origin ), cam.base_ang ) )
            {
                aim_pt = binfo.pos;
                want_zoom = ( binfo.bleft <= 10000 );
                if ( !in_flight && binfo.bleft <= 6000 && self ride_ff_safe( binfo.pos, 200 ) )
                    can_shoot = true;
            }
        }
        if ( !isdefined( aim_pt ) )
            aim_pt = self ride_empty_scan_pt( "mortar", cam, st, now );
    }

    if ( want_zoom && !st.zooming ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+ads" ); st.zooming = true; }
    else if ( !want_zoom && st.zooming ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" ); st.zooming = false; }

    desired = vectortoangles( aim_pt - cam.origin );
    nxt_ang = ride_smooth_angles( cam.angles, desired, sp.max_deg, "mortar", cam.base_ang );
    self maps\mp\bots\_bot_engine::engine_brain_angles( nxt_ang );

    dot = getConeDot( aim_pt, cam.origin, nxt_ang );
    if ( can_shoot && dot >= 0.985 && getdvarint( "bots_play_fire" ) )
    {
        if ( isdefined( st.duck_pending ) && st.duck_pending )
        {
            st.duck_shot = true;
            st.duck_pending = false;
        }
        return true;
    }
    return false;
}

/* ============================================================================
   Ground & Recon Remote Controllers
   (Recon Drone, Remote Turret, Assault Drone — gated behind bots_rides == 1)
   ============================================================================ */

/* Recon Drone: slim single-loop screen-fair shim delegating flight & scouting to native botnav_op_v2(425). */
ride_step_uav( st, cam, sp, now )
{
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
        return false;

    drone = st.body;
    pos = drone.origin;
    fresh = !isdefined( st.uav_init );
    if ( fresh ) st.uav_init = true;

    marked_mask = 0;
    pick = undefined;
    pick_sc = -999999;
    marked_pick = undefined;
    marked_sc = -999999;
    if ( isdefined( level.players ) )
    {
        tb = isdefined( level.teambased ) && level.teambased;
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
            if ( isdefined( p.sessionstate ) && p.sessionstate != "playing" ) continue;
            if ( tb && isdefined( p.team ) && isdefined( self.team ) && p.team == self.team ) continue;

            is_marked = isdefined( p.uavremotemarkedby );
            if ( is_marked )
            {
                e = p getentitynumber();
                if ( e >= 0 && e < 32 ) marked_mask = marked_mask | ( 1 << e );
            }
            if ( ride_spawn_protected( p, now ) ) continue;

            pt = p gettagorigin( "j_spine4" );
            if ( !isdefined( pt ) ) pt = p.origin + ( 0, 0, 40 );
            dot = getConeDot( pt, cam.origin, cam.angles );
            if ( dot < cam.fov_dot ) continue;
            if ( !bullettracepassed( cam.origin, pt, false, cam.ignore ) ) continue;
            if ( !self ride_assassin_noticed( p, st, now ) ) continue;

            sc = int( dot * 200 );
            if ( isdefined( st.tgt_ent ) && st.tgt_ent == p ) sc += 140;
            if ( !is_marked )
            {
                if ( sc > pick_sc )
                {
                    pick_sc = sc;
                    pick = spawnstruct();
                    pick.p = p;
                    pick.pos = pt;
                }
            }
            else if ( sc > marked_sc )
            {
                marked_sc = sc;
                marked_pick = spawnstruct();
                marked_pick.p = p;
                marked_pick.pos = pt;
            }
        }
    }

    if ( isdefined( pick ) )
    {
        if ( !isdefined( st.tgt_ent ) || st.tgt_ent != pick.p ) st.tgt_seen_t = now;
        st.tgt_ent = pick.p;
        st.tgt_pos = pick.pos;
    }
    else
    {
        st.tgt_ent = undefined;
    }

    has_maxh = !isdefined( drone.rangetrigger ) && isdefined( drone.maxheight );
    has_maxd = !isdefined( drone.rangetrigger ) && isdefined( drone.maxdistance ) && isdefined( level.mapcenter );
    in_range = 1;
    if ( isdefined( drone.rangetrigger ) || ( has_maxh && has_maxd ) )
        in_range = ( drone maps\mp\killstreaks\_remoteuav::remoteuav_in_range() == 1 );

    vis_defusing = false;
    if ( isdefined( pick ) && ( pick.p isDefusing() || ( isdefined( pick.p.isdefusing ) && pick.p.isdefusing ) ) )
        vis_defusing = true;
    if ( isdefined( marked_pick ) && ( marked_pick.p isDefusing() || ( isdefined( marked_pick.p.isdefusing ) && marked_pick.p.isdefusing ) ) )
        vis_defusing = true;

    flags = 0;
    if ( fresh ) flags += 1;
    if ( in_range ) flags += 2;
    if ( has_maxh ) flags += 4;
    if ( has_maxd ) flags += 8;
    if ( isdefined( pick ) ) flags += 16;
    if ( isdefined( self.lockedtarget ) && isdefined( pick ) && self.lockedtarget == pick.p ) flags += 32;
    if ( getdvarint( "bots_play_move" ) != 0 ) flags += 64;
    if ( getdvarint( "bots_play_fire" ) != 0 ) flags += 128;
    if ( isdefined( marked_pick ) ) flags += 256;
    if ( vis_defusing ) flags += 512;

    pick_pos = ( 0, 0, 0 );
    pick_ent = -1;
    if ( isdefined( pick ) ) { pick_pos = pick.pos; pick_ent = pick.p getentitynumber(); }
    else if ( isdefined( marked_pick ) ) { pick_pos = marked_pick.pos; pick_ent = marked_pick.p getentitynumber(); }

    dmg = 0;
    if ( isdefined( drone.damagetaken ) ) dmg = drone.damagetaken;
    max_h = 0;
    if ( has_maxh ) max_h = drone.maxheight;
    max_d = 0;
    if ( has_maxd ) max_d = drone.maxdistance;
    mc = pos;
    if ( isdefined( level.mapcenter ) ) mc = level.mapcenter;

    out = [[ level.bot_builtins[ "botnav_op_v2" ] ]](
        425 /* brain_ride_uav_v1 */,
        self getentitynumber(), drone getentitynumber(),
        pos, cam.origin, cam.angles, flags,
        pick_pos, pick_ent, marked_mask,
        dmg, max_h, max_d, mc,
        sp.max_deg, sp.notice_ms
    );
    if ( !isdefined( out ) || !isarray( out ) || out.size < 6 ) return false;

    fwd_cmd = int( out[ 0 ] );
    right_cmd = int( out[ 1 ] );
    cmd_z = int( out[ 2 ] );
    nxt_ang = ( out[ 3 ], out[ 4 ], 0 );
    act = int( out[ 5 ] );
    want_tag = ( act % 2 ) != 0;
    want_exit = ( int( act / 2 ) % 2 ) != 0;

    if ( want_exit )
    {
        if ( st.gostand ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-gostand" ); st.gostand = false; }
        if ( st.sprint ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-sprint" ); st.sprint = false; }
        self maps\mp\bots\_bot_engine::engine_brain_move( 0, 0 );
        st.moved = true;
        if ( !st.activate ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+activate" ); st.activate = true; }
        return false;
    }
    if ( st.activate ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-activate" ); st.activate = false; }

    want_up = ( cmd_z == 1 );
    want_dn = ( cmd_z == -1 );
    if ( want_up && !st.gostand ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+gostand" ); st.gostand = true; }
    else if ( !want_up && st.gostand ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-gostand" ); st.gostand = false; }
    if ( want_dn && !st.sprint ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+sprint" ); st.sprint = true; }
    else if ( !want_dn && st.sprint ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-sprint" ); st.sprint = false; }
    self maps\mp\bots\_bot_engine::engine_brain_move( fwd_cmd, right_cmd );
    st.moved = true;
    self maps\mp\bots\_bot_engine::engine_brain_angles( nxt_ang );

    if ( want_tag )
    {
        self notify( "remoteUAV_tag" );
        return true;
    }
    return false;
}

/* Remote Turret: fair screen-only vision, smooth hallway/entrance sweep, gimbal +-175 / -48..+23,
   and clean +activate exit when idle > 12 s or ground body takes damage. */
ride_step_rturret( st, cam, sp, now )
{
    if ( !isdefined( st.rt_hp0 ) )
    {
        st.rt_hp0 = self.health;
        st.rt_active_t = now;
        st.rt_sweep_dir = 1;
        st.rt_sweep_yaw = 0;
        st.rt_exiting = false;
    }

    vis = self ride_scan_visible( "turret", cam, st, now );
    pick = self ride_pick_best( vis, 0, st.tgt_ent );
    if ( isdefined( pick ) )
    {
        if ( !isdefined( st.tgt_ent ) || st.tgt_ent != pick.p ) st.tgt_seen_t = now;
        st.tgt_ent = pick.p;
        st.tgt_pos = pick.pos;
        st.rt_active_t = now;
    }
    else
    {
        st.tgt_ent = undefined;
    }

    // Exit turret cleanly if ground body took damage (and alive) or idle with no contacts > 12 s.
    body_hurt = isalive( self ) && !( isdefined( self.fauxdead ) && self.fauxdead ) && self.health < st.rt_hp0;
    want_exit = st.rt_exiting || body_hurt || ( !isdefined( pick ) && now - st.rt_active_t >= 12000 );
    if ( want_exit )
    {
        st.rt_exiting = true;
        self.bot_rturret_cd = now + 8000;
        if ( !st.activate ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+activate" ); st.activate = true; }
        return false;
    }
    if ( st.activate ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-activate" ); st.activate = false; }

    aim_pt = undefined;
    if ( isdefined( pick ) )
    {
        aim_pt = pick.pos;
        desired = vectortoangles( aim_pt - cam.origin );
    }
    else
    {
        // Smooth player-speed hallway/entrance sweep across +-65 deg of turret forward arc.
        st.rt_sweep_yaw += st.rt_sweep_dir * 1.4;
        if ( st.rt_sweep_yaw >= 65 ) { st.rt_sweep_yaw = 65; st.rt_sweep_dir = -1; }
        else if ( st.rt_sweep_yaw <= -65 ) { st.rt_sweep_yaw = -65; st.rt_sweep_dir = 1; }
        base_y = cam.angles[ 1 ];
        if ( isdefined( cam.base_ang ) ) base_y = cam.base_ang[ 1 ];
        desired = ( 2, angleclamp180( base_y + st.rt_sweep_yaw ), 0 );
    }

    nxt_ang = ride_smooth_angles( cam.angles, desired, sp.max_deg, "turret", cam.base_ang );
    self maps\mp\bots\_bot_engine::engine_brain_angles( nxt_ang );

    rt_notice = int( sp.notice_ms * 0.65 );
    if ( isdefined( pick ) && now - st.tgt_seen_t >= rt_notice && getdvarint( "bots_play_fire" ) )
    {
        dot = getConeDot( aim_pt, cam.origin, nxt_ang );
        if ( dot >= 0.985 && self ride_ff_safe( aim_pt, 64 ) )
            return true;
    }
    return false;
}

/* Assault Drone: .bna corridor steering via botnav_poly_route / botnav_poly_next (opts=48 no crawl vents),
   rejecting climb/jump links (n[0]==2), with 3-ray obstacle fallback + 1.2 s snag-recovery. */
ride_tank_poly_step( st, tank, goal, now )
{
    pos = tank.origin;
    next_pt = undefined;
    has_poly = isdefined( level.bot_builtins ) &&
               isdefined( level.bot_builtins[ "botnav_poly_route" ] ) &&
               isdefined( level.bot_builtins[ "botnav_poly_next" ] );

    if ( has_poly )
    {
        need_plan = !isdefined( st.tank_plan_t ) || now - st.tank_plan_t >= 2000 ||
                    !isdefined( st.tank_plan_goal ) || distancesquared( st.tank_plan_goal, goal ) > 128 * 128;
        if ( need_plan )
        {
            st.tank_plan_t = now;
            st.tank_plan_goal = goal;
            r = self [[ level.bot_builtins[ "botnav_poly_route" ] ]]( pos, goal, 48, undefined );
            st.tank_poly_ok = isdefined( r ) && isarray( r ) && r.size >= 3;
        }
        if ( isdefined( st.tank_poly_ok ) && st.tank_poly_ok )
        {
            n = self [[ level.bot_builtins[ "botnav_poly_next" ] ]]( pos, undefined, 0 );
            if ( isdefined( n ) && isarray( n ) && n.size >= 2 && n[ 0 ] == 1 )
                next_pt = n[ 1 ];
            else
                st.tank_poly_ok = false; // arrived, off-route, or climb/jump link (n[0]==2) -> replan next goal
        }
    }

    if ( !isdefined( next_pt ) )
    {
        // Wide-chassis 3-ray obstacle fallback (center, +28 deg, -28 deg with +-20 u hull clearance) if no .bna route.
        flat = ( goal[ 0 ] - pos[ 0 ], goal[ 1 ] - pos[ 1 ], 0 );
        if ( length( flat ) > 24 )
        {
            base_y = vectortoangles( flat )[ 1 ];
            eye_t = pos + ( 0, 0, 28 );
            offs = [ 0, 28, -28 ];
            for ( i = 0; i < offs.size; i++ )
            {
                yaw_c = base_y + offs[ i ];
                d = anglestoforward( ( 0, yaw_c, 0 ) );
                side = anglestoright( ( 0, yaw_c, 0 ) ) * 20;
                if ( bullettracepassed( eye_t, eye_t + d * 110, false, tank ) &&
                     bullettracepassed( eye_t + side, eye_t + side + d * 110, false, tank ) &&
                     bullettracepassed( eye_t - side, eye_t - side + d * 110, false, tank ) )
                {
                    next_pt = pos + d * 120;
                    break;
                }
            }
        }
    }
    return next_pt;
}

/* Assault Drone: .bna corridor driving, smooth screen-only aiming, MG (+fire) + Rockets (+frag). */
ride_step_tank( st, cam, sp, now )
{
    tank = st.body;
    pos = tank.origin;
    if ( !isdefined( st.tank_prog_pos ) )
    {
        st.tank_prog_pos = pos;
        st.tank_prog_t = now;
        st.tank_snag_until = 0;
        st.tank_snag_dir = 1;
        st.tank_patrol_i = 0;
        st.tank_rocket_t = 0;
    }

    vis = self ride_scan_visible( "tank", cam, st, now );
    pick = self ride_pick_best( vis, 0, st.tgt_ent );
    if ( isdefined( pick ) )
    {
        if ( !isdefined( st.tgt_ent ) || st.tgt_ent != pick.p ) st.tgt_seen_t = now;
        st.tgt_ent = pick.p;
        st.tgt_pos = pick.pos;
    }
    else
    {
        st.tgt_ent = undefined;
    }

    // Choose corridor destination: close to ~360 u of visible enemy, else patrol hot objectives / map center offsets.
    goal = undefined;
    if ( isdefined( pick ) )
    {
        if ( distancesquared( pos, pick.pos ) > 360 * 360 ) goal = pick.pos;
    }
    else
    {
        hot = ride_hot_objective();
        if ( isdefined( hot ) && st.tank_patrol_i % 2 == 0 )
        {
            goal = hot;
        }
        else
        {
            mc = pos;
            if ( isdefined( level.mapcenter ) ) mc = level.mapcenter;
            ang = ( st.tank_patrol_i * 90 ) % 360;
            goal = mc + anglestoforward( ( 0, ang, 0 ) ) * 380;
        }
        if ( ks_dist2d_sq( pos, goal ) <= 96 * 96 )
            st.tank_patrol_i++;
    }

    // 1.2 s snag-recovery if wheels stall while driving.
    if ( distancesquared( pos, st.tank_prog_pos ) >= 18 * 18 )
    {
        st.tank_prog_pos = pos;
        st.tank_prog_t = now;
    }
    else if ( isdefined( goal ) && now - st.tank_prog_t >= 1200 && now >= st.tank_snag_until )
    {
        st.tank_snag_until = now + 900;
        st.tank_snag_dir = 0 - st.tank_snag_dir;
        st.tank_patrol_i++;
        st.tank_poly_ok = false;
        st.tank_prog_t = now;
    }

    fwd_cmd = 0;
    right_cmd = 0;
    steer_pt = undefined;
    if ( getdvarint( "bots_play_move" ) )
    {
        if ( now < st.tank_snag_until )
        {
            fwd_cmd = -96;
            right_cmd = st.tank_snag_dir * 96;
        }
        else if ( isdefined( goal ) )
        {
            steer_pt = self ride_tank_poly_step( st, tank, goal, now );
            if ( isdefined( steer_pt ) )
            {
                flat = ( steer_pt[ 0 ] - pos[ 0 ], steer_pt[ 1 ] - pos[ 1 ], 0 );
                if ( length( flat ) > 16 )
                {
                    dir_w = vectornormalize( flat );
                    tyaw = tank.angles[ 1 ];
                    cosa = cos( 0 - tyaw );
                    sina = sin( 0 - tyaw );
                    fwd_cmd = int( ( dir_w[ 0 ] * cosa - dir_w[ 1 ] * sina ) * 110 );
                    right_cmd = int( ( 0 - ( dir_w[ 0 ] * sina + dir_w[ 1 ] * cosa ) ) * 110 );
                }
            }
            else
            {
                st.tank_patrol_i++;
            }
        }
    }
    self maps\mp\bots\_bot_engine::engine_brain_move( fwd_cmd, right_cmd );
    st.moved = true;

    // Smooth player-speed aiming: track visible enemy or look along corridor direction.
    aim_pt = undefined;
    if ( isdefined( pick ) ) aim_pt = pick.pos;
    else if ( isdefined( steer_pt ) ) aim_pt = steer_pt + ( 0, 0, 36 );
    else aim_pt = cam.origin + anglestoforward( ( 0, tank.angles[ 1 ], 0 ) ) * 300;
    desired = vectortoangles( aim_pt - cam.origin );
    nxt_ang = ride_smooth_angles( cam.angles, desired, sp.max_deg, "tank", undefined );
    self maps\mp\bots\_bot_engine::engine_brain_angles( nxt_ang );

    // Fire MG (+fire) and Rockets (+frag, 150 ms pulse, 5 s stock reload, Hardcore-FF safe 220 u) when lined up!
    want_fire = false;
    want_frag = ( st.tank_rocket_t > 0 && now - st.tank_rocket_t < 150 );
    if ( isdefined( pick ) && now - st.tgt_seen_t >= sp.notice_ms && getdvarint( "bots_play_fire" ) )
    {
        dot = getConeDot( aim_pt, cam.origin, nxt_ang );
        if ( dot >= 0.985 )
        {
            want_fire = true;
            d2 = distancesquared( pos, pick.pos );
            if ( ( st.tank_rocket_t == 0 || now - st.tank_rocket_t >= 5200 ) && d2 >= 220 * 220 && d2 <= 1200 * 1200 &&
                 self ride_ff_safe( pick.pos, 220 ) )
            {
                want_frag = true;
                st.tank_rocket_t = now;
            }
        }
    }
    if ( want_frag && !st.frag ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+frag" ); st.frag = true; }
    else if ( !want_frag && st.frag ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-frag" ); st.frag = false; }
    return want_fire;
}

ride_tick( kind, body )
{
    now = gettime();
    fresh_seat = !isdefined( self.bot_native_seat ) || self.bot_native_seat.kind != kind || self.bot_native_seat.body != body;
    if ( fresh_seat )
    {
        self bot_seat_native_clear();
        st = spawnstruct();
        st.kind = kind;
        st.body = body;
        st.began = now;
        st.firing = false;
        st.zooming = false;
        st.remote = false;
        st.boosted = false;
        st.gostand = false;
        st.sprint = false;
        st.frag = false;
        st.activate = false;
        st.moved = false;
        st.pred_switches = 0;
        st.tgt_seen_t = now;
        st.empty25_t = -1;
        self.bot_native_seat = st;
    }
    st = self.bot_native_seat;
    cam = self ride_camera( kind, body );
    // Sync Plutonium botangles to stock camera start angle on tick 0 (setplayerangles is overwritten by stored botangles).
    if ( fresh_seat && ( kind == "ac130" || kind == "mortar" || kind == "turret" ) && isdefined( cam.base_ang ) )
    {
        init_ang = cam.base_ang;
        if ( kind == "mortar" && isdefined( level.uavrig ) && isdefined( level.uavrig.origin ) )
            init_ang = ride_clamp_gimbal( "mortar", vectortoangles( level.uavrig.origin - cam.origin ), cam.base_ang );
        self maps\mp\bots\_bot_engine::engine_brain_angles( init_ang );
        cam.angles = init_ang;
    }
    else if ( fresh_seat && ( kind == "uav" || kind == "tank" ) )
    {
        init_ang = ( 10, body.angles[ 1 ], 0 );
        self maps\mp\bots\_bot_engine::engine_brain_angles( init_ang );
        cam.angles = init_ang;
    }
    sp = self ride_skill_params();

    want_fire = false;
    if ( kind == "pred" ) want_fire = self ride_step_pred( st, cam, sp, now );
    else if ( kind == "ac130" ) want_fire = self ride_step_ac130( st, cam, sp, now );
    else if ( kind == "mortar" ) want_fire = self ride_step_reaper( st, cam, sp, now );
    else if ( kind == "uav" ) want_fire = self ride_step_uav( st, cam, sp, now );
    else if ( kind == "turret" ) want_fire = self ride_step_rturret( st, cam, sp, now );
    else if ( kind == "tank" ) want_fire = self ride_step_tank( st, cam, sp, now );

    if ( want_fire && !st.firing ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+fire" ); st.firing = true; }
    else if ( !want_fire && st.firing ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" ); st.firing = false; }
}

bot_seat_native_tick()
{
    if ( !self isusingremote() || ( isdefined( level.gameended ) && level.gameended ) )
    {
        self bot_seat_native_clear();
        return;
    }
    kind = self bot_seat_kind();
    if ( kind != "pred" && kind != "ac130" && kind != "mortar" && kind != "uav" && kind != "turret" && kind != "tank" && kind != "minigun" )
    {
        self bot_seat_native_clear();
        return;
    }
    body = self bot_seat_body( kind );
    if ( !isdefined( body ) )
    {
        self bot_seat_native_clear();
        return;
    }

    if ( sc_rides_on() && ( kind == "pred" || kind == "ac130" || kind == "mortar" || kind == "uav" || kind == "turret" || kind == "tank" ) )
    {
        self ride_tick( kind, body );
        return;
    }

    // Legacy safety fallback while bots_rides == 0 (for console-gifted rides).
    if ( !isdefined( self.bot_native_seat ) || self.bot_native_seat.kind != kind || self.bot_native_seat.body != body )
    {
        self bot_seat_native_clear();
        st = spawnstruct(); st.kind = kind; st.body = body; st.began = gettime();
        st.firing = false; st.zooming = false; st.remote = false; st.boosted = false;
        self.bot_native_seat = st;
    }
    st = self.bot_native_seat;
    eye = self geteye();
    ang = self getplayerangles();
    if ( kind == "pred" ) { eye = body.origin; ang = body.angles; }

    best_p = undefined; best_pt = undefined; best_dot = -2;
    tb = isdefined( level.teambased ) && level.teambased;
    if ( isdefined( level.players ) )
    {
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
            if ( tb && isdefined( p.team ) && isdefined( self.team ) && p.team == self.team ) continue;
            if ( p _hasperk( "specialty_blindeye" ) || p _hasperk( "specialty_coldblooded" ) ) continue;
            pt = p gettagorigin( "j_spine4" );
            if ( !isdefined( pt ) ) pt = p.origin + ( 0, 0, 40 );
            if ( kind == "pred" && !self ks_sky( p.origin ) ) continue;
            if ( !bullettracepassed( eye, pt, false, body ) ) continue;
            d = getConeDot( pt, eye, ang );
            if ( d <= 0.7 ) continue;
            if ( d > best_dot ) { best_dot = d; best_p = p; best_pt = pt; }
        }
    }

    if ( isdefined( best_p ) && kind == "ac130" )
        best_pt = self bot_ac130_lead( best_pt, best_p, eye, 1.0 );

    if ( kind == "ac130" )
    {
        curw = self getcurrentweapon();
        if ( self getweaponammoclip( curw ) <= 0 )
        {
            guns = [ "ac130_105mm_mp", "ac130_40mm_mp", "ac130_25mm_mp" ];
            for ( i = 0; i < guns.size; i++ )
            {
                if ( self hasweapon( guns[ i ] ) && self getweaponammoclip( guns[ i ] ) > 0 )
                { self switchtoweapon( guns[ i ] ); break; }
            }
        }
    }

    want_fire = false;
    if ( isdefined( best_pt ) )
    {
        desired = vectortoangles( best_pt - eye );
        if ( kind == "pred" )
        {
            err = ( angleclamp180( desired[ 0 ] - ang[ 0 ] ), angleclamp180( desired[ 1 ] - ang[ 1 ] ), 0 );
            furthest = self maps\mp\bots\_bot_difficulty::diff_val( "remote_furthest" );
            speed = self maps\mp\bots\_bot_difficulty::diff_val( "remote_speed" );
            if ( getdvarint( "bots_skill_sheet" ) >= 1 )
            {
                rsp = self ride_skill_params();
                if ( isdefined( rsp.remote_speed ) ) speed = speed * rsp.remote_speed;
            }
            mag = length( err ); cmd = ( 0, 0, 0 );
            if ( mag > 0 && furthest > 0 ) cmd = vectornormalize( err ) * speed * min( 1, mag / furthest );
            self maps\mp\bots\_bot_engine::engine_brain_remote( int( cmd[ 0 ] ), int( cmd[ 1 ] ) );
            if ( !st.remote ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+remote" ); st.remote = true; }
            if ( !st.boosted && best_dot > 0.96 && gettime() - st.began >= 600 && getdvarint( "bots_play_fire" ) )
            { want_fire = true; st.boosted = true; }
        }
        else
        {
            dp = angleclamp180( desired[ 0 ] - ang[ 0 ] );
            dy = angleclamp180( desired[ 1 ] - ang[ 1 ] );
            step = 0.35;
            self maps\mp\bots\_bot_engine::engine_brain_angles( ( ang[ 0 ] + dp * step, ang[ 1 ] + dy * step, 0 ) );
            if ( best_dot > 0.985 && getdvarint( "bots_play_fire" ) )
                want_fire = true;
        }
    }
    else if ( kind == "pred" && !st.remote )
    {
        self maps\mp\bots\_bot_engine::engine_brain_key( "+remote" ); st.remote = true;
    }

    if ( want_fire && !st.firing ) { self maps\mp\bots\_bot_engine::engine_brain_key( "+fire" ); st.firing = true; }
    else if ( !want_fire && st.firing ) { self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" ); st.firing = false; }
}

/* ============================================================================
   Native secondary-swap & weapon-handling bridge:
   1) Consume native body_state_v1[8]/[9] want_secondary_swap (Sniper/Javelin
      close rush, Shotgun >620 u, Riot Shield enemy-reload).
   2) Out-of-ammo floor gun pickup & Scavenger bag pickup.
   3) Opportunistic underbarrel _shotgun / _gl / _gp25 / _m320 alt-fire.
   ============================================================================ */

t2d_is_bullet_gun_class( wc )
{
    return wc == "weapon_assault" || wc == "weapon_smg" || wc == "weapon_lmg" ||
           wc == "weapon_shotgun" || wc == "weapon_sniper" ||
           wc == "weapon_pistol" || wc == "weapon_machine_pistol";
}

t2d_is_infected_axis()
{
    return isdefined( level.gametype ) && level.gametype == "infect" &&
           isdefined( self.team ) && self.team == "axis";
}

/* Picks the best viable secondary/alternate gun for body_state_v1[8]/[9] swap_reason (1..4, 7):
   1=Sniper close rush, 2=Javelin close rush, 3=Shotgun >620u, 4=Riot Shield enemy reload,
   7=Short-range gun out of reach (SWAP_SHORT_GUN_OUT_OF_RNG). */
t2d_pick_secondary( curw, reason )
{
    prims = self getweaponslistprimaries();
    if ( !isdefined( prims ) || prims.size < 2 ) return undefined;
    best = undefined;
    best_sc = -1;
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( !isdefined( w ) || w == curw ) continue;
        if ( self getammocount( w ) <= 0 ) continue;
        if ( issubstr( w, "riotshield" ) ) continue;
        wc = maps\mp\_utility::getweaponclass( w );
        if ( !isdefined( wc ) || wc == "weapon_projectile" || wc == "weapon_riot" || t2d_is_offensive_launcher( w ) ) continue;
        if ( reason == 3 && wc == "weapon_shotgun" ) continue;
        if ( reason == 7 && wc == "weapon_shotgun" ) continue;
        if ( ( reason == 1 || reason == 2 ) && wc == "weapon_sniper" ) continue;

        sc = 50;
        if ( reason == 7 )
        {
            // Short-range gun out of reach: prefer rifle/LMG/sniper > SMG > pistol > machine_pistol.
            if ( wc == "weapon_assault" || wc == "weapon_lmg" || wc == "weapon_sniper" ) sc = 100;
            else if ( wc == "weapon_smg" ) sc = 85;
            else if ( wc == "weapon_pistol" ) sc = 75;
            else if ( wc == "weapon_machine_pistol" ) sc = 65;
        }
        else if ( reason == 3 )
        {
            // Shotgun caught >620 u: prefer rifle/LMG/SMG/sniper over handgun if Overkill, else handgun/MP.
            if ( wc == "weapon_assault" || wc == "weapon_lmg" || wc == "weapon_sniper" ) sc = 100;
            else if ( wc == "weapon_smg" ) sc = 85;
            else if ( wc == "weapon_machine_pistol" ) sc = 70;
            else if ( wc == "weapon_pistol" ) sc = 65;
        }
        else
        {
            // Close rush / shield reload punish: prefer fast-draw pistol / machine pistol / shotgun / SMG.
            if ( wc == "weapon_machine_pistol" ) sc = 100;
            else if ( wc == "weapon_pistol" ) sc = 95;
            else if ( wc == "weapon_shotgun" ) sc = 90;
            else if ( wc == "weapon_smg" ) sc = 85;
            else if ( wc == "weapon_assault" ) sc = 75;
        }
        if ( sc > best_sc ) { best_sc = sc; best = w; }
    }
    return best;
}

/* Executes native body_state_v1[8]/[9] want_secondary_swap with 1.2 s anti-spam guard.
   When bots_skill_sheet == 1, C++ botnav_body_planner already enforces wh.swap_delay_ms
   before raising want_secondary_swap, so no duplicate post-decision GSC delay wait runs here. */
t2d_exec_secondary_swap( reason, now )
{
    if ( !isdefined( reason ) || reason <= 0 )
    {
        self.bot_swap_want_r = undefined;
        return false;
    }
    if ( isdefined( self.bot_body_swap_t ) && now - self.bot_body_swap_t < 1200 ) return false;
    curw = self getcurrentweapon();
    if ( !isdefined( curw ) || curw == "" || curw == "none" ) return false;
    if ( maps\mp\_utility::iskillstreakweapon( curw ) ) return false;
    w = self t2d_pick_secondary( curw, reason );
    if ( !isdefined( w ) ) return false;
    cur_wc = maps\mp\_utility::getweaponclass( curw );
    if ( reason == 6 || cur_wc == "weapon_projectile" || t2d_is_offensive_launcher( curw ) )
    {
        // Close-rush / launcher bailout: clear swap_from/swap_to so out-of-combat swap-back never bounces back to a launcher,
        // and finalize offensive launcher draw state + split cooldown cleanly.
        fired = isdefined( self.bot_ol_ammo0 ) && self getammocount( curw ) < self.bot_ol_ammo0;
        tempo = t2d_launcher_tempo();
        self.bot_swap_from = undefined;
        self.bot_swap_to = undefined;
        self.bot_ol_ammo0 = undefined;
        self.bot_ol_draw_t = undefined;
        self.bot_ol_predraw = undefined;
        self.bot_ol_predraw_contact = undefined;
        self.bot_ol_t = now;
        self.bot_ol_cd_until = now + t2d_ol_cooldown_ms( tempo, fired );
    }
    else
    {
        self.bot_swap_from = curw;
        self.bot_swap_to = w;
    }
    self.bot_body_swap_t = now;
    self.bot_swap_want_r = undefined;
    self switchtoweapon( w );
    return true;
}

t2d_is_ub_shotgun( w )
{
    return isdefined( w ) && issubstr( w, "alt_" ) && issubstr( w, "shotgun" );
}

t2d_is_ub_gl( w )
{
    return isdefined( w ) && issubstr( w, "alt_" ) &&
           ( issubstr( w, "_gl" ) || issubstr( w, "_gp25" ) || issubstr( w, "_m320" ) );
}

t2d_is_hardcore()
{
    return ( isdefined( level.hardcoremode ) && level.hardcoremode ) || getdvarint( "scr_hardcore" ) == 1;
}

/* Effective offensive launcher & underbarrel GL tempo (0=off, 1=low, 2=normal, 3=heavy).
   Legacy bots_offensive_launcher_play == 0 forces effective tempo 0. Never gates Masterkey shotguns. */
t2d_launcher_tempo()
{
    if ( getdvar( "bots_offensive_launcher_play" ) != "" && getdvarint( "bots_offensive_launcher_play" ) <= 0 )
        return 0;
    if ( getdvar( "bots_launcher_tempo" ) == "" )
        return 2;
    t = getdvarint( "bots_launcher_tempo" );
    if ( t < 0 ) return 0;
    if ( t > 3 ) return 3;
    return t;
}

t2d_ol_tempo_mult( tempo )
{
    if ( tempo <= 0 ) return 0.0;
    if ( tempo == 1 ) return 0.5;
    if ( tempo == 2 ) return 1.0;
    return 1.6;
}

t2d_ol_cooldown_ms( tempo, fired )
{
    if ( fired )
    {
        if ( tempo <= 1 ) return 6000;
        if ( tempo == 2 ) return 3000;
        return 1800;
    }
    if ( tempo <= 1 ) return 2000;
    if ( tempo == 2 ) return 1200;
    return 800;
}

/* Per-weapon safe draw/stow bands with Hardcore 30 HP safety floor (>= 280 u draw, < 260 u stow). */
t2d_launcher_bands( w, hc )
{
    b = spawnstruct();
    if ( t2d_is_ub_gl( w ) )
    {
        b.min_d = 250;
        b.max_d = 1100;
        b.stow_d = 210;
    }
    else if ( isdefined( w ) && w == "m320_mp" )
    {
        b.min_d = 250;
        b.max_d = 950;
        b.stow_d = 210;
    }
    else if ( isdefined( w ) && w == "xm25_mp" )
    {
        b.min_d = 260;
        b.max_d = 1400;
        b.stow_d = 210;
    }
    else
    {
        // RPG-7 / SMAW
        b.min_d = 280;
        b.max_d = 1500;
        b.stow_d = 240;
    }
    if ( isdefined( hc ) && hc )
    {
        if ( b.min_d < 280 ) b.min_d = 280;
        if ( b.stow_d < 260 ) b.stow_d = 260;
    }
    return b;
}

t2d_enemy_aircraft_active()
{
    if ( isdefined( level.chopper ) && self sc_is_enemy_ent( level.chopper ) ) return true;
    if ( isdefined( level.ac130inuse ) && level.ac130inuse &&
         isdefined( level.ac130player ) && self sc_is_enemy_ent( level.ac130player ) )
        return true;
    if ( self sc_any_enemy_in( level.littlebirds ) ) return true;
    if ( isdefined( level.remote_mortar ) && self sc_is_enemy_ent( level.remote_mortar ) ) return true;
    if ( self sc_any_enemy_in( level.remote_uav ) ) return true;
    if ( isdefined( level.teambased ) && level.teambased )
    {
        if ( isdefined( level.otherteam ) && isdefined( level.otherteam[ self.team ] ) )
        {
            et = level.otherteam[ self.team ];
            if ( isdefined( level.activecounteruavs ) && isdefined( level.activecounteruavs[ et ] ) && level.activecounteruavs[ et ] > 0 ) return true;
            if ( isdefined( level.activeuavs ) && isdefined( level.activeuavs[ et ] ) && level.activeuavs[ et ] > 0 ) return true;
        }
        return false;
    }
    if ( isdefined( level.uavmodels ) )
    {
        keys = getarraykeys( level.uavmodels );
        for ( i = 0; i < keys.size; i++ )
        {
            u = level.uavmodels[ keys[ i ] ];
            if ( isdefined( u ) && self sc_is_enemy_ent( u ) ) return true;
        }
    }
    return false;
}

/* True when bot is within [min_d, max_d] of an actively contested or enemy/neutral objective.
   Strictly excludes uncontested friendly-owned flags/sites so bots never pre-draw walking past safe friendly caps. */
t2d_near_hot_objective( min_d, max_d )
{
    min_d2 = min_d * min_d;
    max_d2 = max_d * max_d;
    if ( isdefined( level.flags ) )
    {
        for ( i = 0; i < level.flags.size; i++ )
        {
            f = level.flags[ i ];
            if ( !isdefined( f ) || !isdefined( f.origin ) ) continue;
            if ( isdefined( f.useobj ) && isdefined( self.team ) &&
                 isdefined( f.useobj.ownerteam ) && f.useobj.ownerteam == self.team )
            {
                contested = ( isdefined( f.useobj.claimteam ) && f.useobj.claimteam != "none" && f.useobj.claimteam != self.team ) ||
                            ( isdefined( f.useobj.curprogress ) && f.useobj.curprogress > 0 );
                if ( !contested ) continue;
            }
            d2 = distancesquared( self.origin, f.origin );
            if ( d2 >= min_d2 && d2 <= max_d2 ) return true;
        }
    }
    if ( isdefined( level.bombzones ) )
    {
        bz_keys = getarraykeys( level.bombzones );
        for ( i = 0; i < bz_keys.size; i++ )
        {
            bz = level.bombzones[ bz_keys[ i ] ];
            if ( !isdefined( bz ) || !isdefined( bz.curorigin ) ) continue;
            if ( isdefined( self.team ) && isdefined( bz.ownerteam ) && bz.ownerteam == self.team )
            {
                hot_site = ( isdefined( bz.bombplanted ) && bz.bombplanted ) ||
                           ( isdefined( level.bombplanted ) && level.bombplanted ) ||
                           ( isdefined( bz.claimteam ) && bz.claimteam != "none" && bz.claimteam != self.team ) ||
                           ( isdefined( bz.curprogress ) && bz.curprogress > 0 );
                if ( !hot_site ) continue;
            }
            d2 = distancesquared( self.origin, bz.curorigin );
            if ( d2 >= min_d2 && d2 <= max_d2 ) return true;
        }
    }
    if ( isdefined( level.radioobject ) && isdefined( level.radioobject.curorigin ) )
    {
        ro = level.radioobject;
        skip_ro = false;
        if ( isdefined( self.team ) && isdefined( ro.ownerteam ) && ro.ownerteam == self.team )
        {
            contested = ( isdefined( ro.claimteam ) && ro.claimteam != "none" && ro.claimteam != self.team ) ||
                        ( isdefined( ro.curprogress ) && ro.curprogress > 0 );
            if ( !contested ) skip_ro = true;
        }
        if ( !skip_ro )
        {
            d2 = distancesquared( self.origin, ro.curorigin );
            if ( d2 >= min_d2 && d2 <= max_d2 ) return true;
        }
    }
    if ( isdefined( level.grnd_zone ) && isdefined( level.grnd_zone.origin ) )
    {
        d2 = distancesquared( self.origin, level.grnd_zone.origin );
        if ( d2 >= min_d2 && d2 <= max_d2 ) return true;
    }
    if ( isdefined( level.sabbomb ) && isdefined( level.sabbomb.curorigin ) )
    {
        friendly_carry = isdefined( level.sabbomb.carrier ) && isdefined( self.team ) &&
                         isdefined( level.sabbomb.carrier.team ) && level.sabbomb.carrier.team == self.team;
        if ( !friendly_carry )
        {
            d2 = distancesquared( self.origin, level.sabbomb.curorigin );
            if ( d2 >= min_d2 && d2 <= max_d2 ) return true;
        }
    }
    if ( isdefined( level.arenaflag ) && isdefined( level.arenaflag.curorigin ) )
    {
        af = level.arenaflag;
        skip_af = false;
        if ( isdefined( self.team ) && isdefined( af.ownerteam ) && af.ownerteam == self.team )
        {
            contested = ( isdefined( af.claimteam ) && af.claimteam != "none" && af.claimteam != self.team ) ||
                        ( isdefined( af.curprogress ) && af.curprogress > 0 );
            if ( !contested ) skip_af = true;
        }
        if ( !skip_af )
        {
            d2 = distancesquared( self.origin, af.curorigin );
            if ( d2 >= min_d2 && d2 <= max_d2 ) return true;
        }
    }
    return false;
}

/* Shared responsive draw roll for offensive launchers and underbarrel GLs. */
t2d_ol_calc_rate( la, tgt, tempo )
{
    tgt_w = tgt getcurrentweapon();
    vs_shield = isdefined( tgt_w ) && issubstr( tgt_w, "riotshield" );
    is_cluster = self t2d_ol_enemy_cluster( tgt, 260 ) >= 2;
    near_obj = maps\mp\bots\_bot_episode::equip_near_objective( tgt.origin, 260 );
    is_dug_in = lengthsquared( tgt getvelocity() ) < 55 * 55;

    if ( vs_shield || is_cluster ) rate = 0.90;
    else if ( near_obj ) rate = 0.85;
    else if ( is_dug_in ) rate = 0.65;
    else rate = 0.45;

    if ( getdvarint( "bots_skill_sheet" ) >= 1 )
    {
        prof = self maps\mp\bots\_bot_difficulty::diff_profile();
        rate *= maps\mp\bots\_bot_difficulty::diff_curve3( prof.habits, 0.35, 1.0, 1.35 );
    }

    arch = self maps\mp\bots\_bot_personality::BotPersonality();
    if ( arch == "demolitionist" ) rate += 0.25;
    else if ( arch == "heavy" || arch == "rambo" || arch == "gremlin" ) rate += 0.15;
    else if ( arch == "bot" ) rate *= 0.35;

    rate *= t2d_ol_tempo_mult( tempo );

    // SMAW acts like RPG in respawn modes; in limited-life modes (S&D / finite lives),
    // apply conservative discipline on casual single-moving-enemy pokes while firing freely on high-value targets.
    if ( isdefined( la ) && la == "iw5_smaw_mp" && !vs_shield && !is_cluster && !is_dug_in && !near_obj )
    {
        limited_life = ( isdefined( level.gametype ) && level.gametype == "sd" ) || maps\mp\_utility::getgametypenumlives() > 0;
        if ( limited_life )
        {
            if ( self t2d_enemy_aircraft_active() ) rate *= 0.40;
            else rate *= 0.55;
        }
    }

    if ( rate < 0.05 ) rate = 0.05;
    if ( rate > 0.95 ) rate = 0.95;
    return rate;
}

/* Opportunistic underbarrel alt-fire:
   - _shotgun: switch in at <=320 u with live target; return when empty, >480 u, or quiet >1.5 s (NEVER gated by bots_launcher_tempo).
   - _gl/_gp25/_m320: gated by bots_launcher_tempo; draw 250..1100 u (280..1100 HC), stow <210 u (<260 HC), Hardcore-FF safe 240 u.
   Never touches hybrid optics. */
t2d_underbarrel_step( now, tgt_ent )
{
    curw = self getcurrentweapon();
    if ( !isdefined( curw ) || curw == "" || curw == "none" ) return false;
    if ( maps\mp\_utility::iskillstreakweapon( curw ) ) return false;
    if ( issubstr( curw, "hybrid" ) ) return false;

    altw = weaponaltweaponname( curw );
    if ( !isdefined( altw ) || altw == "none" || altw == "" || altw == curw ) return false;

    tgt = undefined;
    if ( isdefined( tgt_ent ) && tgt_ent >= 0 && isdefined( level.players ) )
    {
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( isdefined( p ) && p getentitynumber() == tgt_ent && isalive( p ) ) { tgt = p; break; }
        }
    }

    // Currently in underbarrel alt mode -> decide whether to return to main rifle.
    if ( issubstr( curw, "alt_" ) )
    {
        is_sg = t2d_is_ub_shotgun( curw );
        is_gl = t2d_is_ub_gl( curw );
        if ( !is_sg && !is_gl ) return false;
        if ( isdefined( tgt ) ) self.bot_ub_seen_t = now;
        if ( !isdefined( self.bot_ub_seen_t ) ) self.bot_ub_seen_t = now;

        ammo = self getammocount( curw );
        if ( is_sg )
        {
            want_back = ( ammo <= 0 ) || ( now - self.bot_ub_seen_t >= 1500 );
            if ( !want_back && isdefined( tgt ) && distancesquared( self.origin, tgt.origin ) > 480 * 480 )
                want_back = true;
            if ( want_back && self hasweapon( altw ) )
            {
                self.bot_ub_t = now;
                self switchtoweapon( altw );
                return true;
            }
            return false;
        }

        // Underbarrel GL stow & follow-up retention
        tempo = t2d_launcher_tempo();
        if ( !isdefined( self.bot_ub_ammo0 ) ) self.bot_ub_ammo0 = ammo;
        fired = ( ammo < self.bot_ub_ammo0 );
        b = t2d_launcher_bands( curw, t2d_is_hardcore() );

        want_back = ( tempo <= 0 ) || ( ammo <= 0 ) || ( now - self.bot_ub_seen_t >= 1500 );
        if ( !want_back && isdefined( tgt ) && distancesquared( self.origin, tgt.origin ) < b.stow_d * b.stow_d )
            want_back = true;
        if ( !want_back && fired )
        {
            keep = false;
            if ( isdefined( tgt ) )
            {
                d2 = distancesquared( self.origin, tgt.origin );
                if ( d2 >= b.min_d * b.min_d && d2 <= b.max_d * b.max_d && self ride_ff_safe( tgt.origin, 240 ) )
                {
                    if ( tempo >= 3 ) keep = true;
                    else if ( tempo >= 2 )
                    {
                        tgt_w = tgt getcurrentweapon();
                        if ( ( isdefined( tgt_w ) && issubstr( tgt_w, "riotshield" ) ) ||
                             self t2d_ol_enemy_cluster( tgt, 260 ) >= 2 ||
                             lengthsquared( tgt getvelocity() ) < 55 * 55 )
                            keep = true;
                    }
                }
            }
            if ( !keep ) want_back = true;
        }
        if ( want_back && self hasweapon( altw ) )
        {
            self.bot_ub_t = now;
            self.bot_ub_cd_until = now + t2d_ol_cooldown_ms( tempo, fired );
            self.bot_ub_ammo0 = undefined;
            self switchtoweapon( altw );
            return true;
        }
        return false;
    }

    // Currently holding main rifle -> opportunistically engage underbarrel if ammo & target fit.
    if ( !isdefined( tgt ) ) return false;
    if ( !self hasweapon( altw ) || self getammocount( altw ) <= 0 ) return false;

    d2 = distancesquared( self.origin, tgt.origin );
    if ( t2d_is_ub_shotgun( altw ) )
    {
        // Underbarrel Masterkey shotgun: untouched by bots_launcher_tempo!
        if ( isdefined( self.bot_ub_t ) && now - self.bot_ub_t < 2500 ) return false;
        if ( getdvarint( "bots_skill_sheet" ) >= 1 )
        {
            if ( !isdefined( self.bot_ub_roll_t ) || now - self.bot_ub_roll_t >= 1500 )
            {
                self.bot_ub_roll_t = now;
                prof = self maps\mp\bots\_bot_difficulty::diff_profile();
                ub_rate = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.habits, 0.10, 0.55, 0.92 ), 0.05, 1.0 );
                self.bot_ub_roll_ok = ( randomfloat( 1.0 ) < ub_rate );
            }
            if ( !self.bot_ub_roll_ok ) return false;
        }
        if ( d2 <= 320 * 320 )
        {
            self.bot_ub_t = now;
            self.bot_ub_seen_t = now;
            self switchtoweapon( altw );
            return true;
        }
        return false;
    }

    if ( t2d_is_ub_gl( altw ) )
    {
        tempo = t2d_launcher_tempo();
        if ( tempo <= 0 ) return false;
        if ( isdefined( self.bot_ub_cd_until ) && now < self.bot_ub_cd_until ) return false;
        b = t2d_launcher_bands( altw, t2d_is_hardcore() );
        if ( d2 < b.min_d * b.min_d || d2 > b.max_d * b.max_d ) return false;
        if ( !self ride_ff_safe( tgt.origin, 240 ) ) return false;

        if ( !isdefined( self.bot_ub_roll_t ) || now - self.bot_ub_roll_t >= 700 )
        {
            self.bot_ub_roll_t = now;
            ub_rate = self t2d_ol_calc_rate( altw, tgt, tempo );
            self.bot_ub_roll_ok = ( randomfloat( 1.0 ) < ub_rate );
        }
        if ( !self.bot_ub_roll_ok ) return false;

        self.bot_ub_t = now;
        self.bot_ub_seen_t = now;
        self.bot_ub_ammo0 = self getammocount( altw );
        self switchtoweapon( altw );
        return true;
    }
    return false;
}

t2d_is_offensive_launcher( w )
{
    if ( !isdefined( w ) ) return false;
    return w == "rpg_mp" || w == "iw5_smaw_mp" || w == "m320_mp" || w == "xm25_mp";
}

t2d_ol_fallback_gun( curw )
{
    prims = self getweaponslistprimaries();
    if ( !isdefined( prims ) ) return undefined;
    best = undefined;
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( !isdefined( w ) || w == curw || t2d_is_offensive_launcher( w ) ) continue;
        wc = maps\mp\_utility::getweaponclass( w );
        if ( isdefined( wc ) && wc == "weapon_projectile" ) continue;
        if ( self getammocount( w ) <= 0 && !issubstr( w, "riotshield" ) ) continue;
        if ( !isdefined( wc ) || ( wc != "weapon_pistol" && wc != "weapon_machine_pistol" ) ) return w;
        if ( !isdefined( best ) ) best = w;
    }
    return best;
}

t2d_ol_enemy_cluster( tgt, rad )
{
    if ( !isdefined( tgt ) || !isdefined( level.players ) ) return 0;
    r2 = rad * rad;
    cnt = 0;
    tb = isdefined( level.teambased ) && level.teambased;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
        if ( isdefined( p.sessionstate ) && p.sessionstate != "playing" ) continue;
        if ( tb && ( !isdefined( p.team ) || !isdefined( self.team ) || p.team == self.team ) ) continue;
        if ( distancesquared( tgt.origin, p.origin ) <= r2 ) cnt++;
    }
    return cnt;
}

/* Tactical offensive launcher draw, smart cover pre-draw & stow (controlled by bots_launcher_tempo 0..3):
   Draws RPG/SMAW/M320/XM25 in per-weapon safe bands (Hardcore 30 HP floor >=280 u draw / <260 u stow,
   Hardcore-FF safe >=240 u), pre-draws on 3 honest cues when tempo >= 2, retains follow-ups on tempo >= 2,
   and stows with split post-shot vs abort cooldowns. Never touches Gun Game, Infected, or One in the Chamber. */
t2d_offensive_launcher_step( now, tgt_ent, hot_room )
{
    if ( !isdefined( hot_room ) ) hot_room = false;
    if ( isdefined( self.bot_brain_act ) ) return false;
    if ( isdefined( level.gametype ) && ( level.gametype == "gun" || level.gametype == "infect" || level.gametype == "oic" ) ) return false;

    if ( isdefined( self.bot_ol_hp_prev ) && self.health < self.bot_ol_hp_prev )
        self.bot_ol_hurt_t = now;
    self.bot_ol_hp_prev = self.health;

    curw = self getcurrentweapon();
    if ( !isdefined( curw ) || curw == "" || curw == "none" ) return false;
    if ( maps\mp\_utility::iskillstreakweapon( curw ) || issubstr( curw, "riotshield" ) || issubstr( curw, "alt_" ) ) return false;

    tempo = t2d_launcher_tempo();
    holding_la = t2d_is_offensive_launcher( curw );
    if ( tempo <= 0 && !holding_la ) return false;

    tgt = undefined;
    if ( isdefined( tgt_ent ) && tgt_ent >= 0 && isdefined( level.players ) )
    {
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( isdefined( p ) && p getentitynumber() == tgt_ent && isalive( p ) ) { tgt = p; break; }
        }
    }
    if ( isdefined( tgt ) )
    {
        self.bot_ol_last_tgt_pt = tgt.origin;
        self.bot_ol_last_tgt_t = now;
    }

    hc = t2d_is_hardcore();

    // Currently holding an offensive launcher -> decide whether to stow back to primary.
    if ( holding_la )
    {
        if ( isdefined( tgt ) )
        {
            self.bot_ol_seen_t = now;
            self.bot_ol_predraw = false;
        }
        if ( !isdefined( self.bot_ol_seen_t ) ) self.bot_ol_seen_t = now;
        if ( !isdefined( self.bot_ol_draw_t ) ) self.bot_ol_draw_t = now;
        ammo = self getammocount( curw );
        if ( !isdefined( self.bot_ol_ammo0 ) ) self.bot_ol_ammo0 = ammo;
        fired = ( ammo < self.bot_ol_ammo0 );
        b = t2d_launcher_bands( curw, hc );

        want_back = false;
        if ( tempo <= 0 || ammo <= 0 ) want_back = true;
        else if ( isdefined( tgt ) && distancesquared( self.origin, tgt.origin ) < b.stow_d * b.stow_d ) want_back = true;
        else if ( curw == "xm25_mp" )
        {
            if ( self getweaponammoclip( curw ) <= 0 ) want_back = true;
            else if ( fired && now - self.bot_ol_seen_t >= 1500 ) want_back = true;
        }
        else if ( fired )
        {
            keep = false;
            if ( isdefined( tgt ) )
            {
                d2 = distancesquared( self.origin, tgt.origin );
                if ( d2 >= b.min_d * b.min_d && d2 <= b.max_d * b.max_d && self ride_ff_safe( tgt.origin, 240 ) )
                {
                    if ( tempo >= 3 ) keep = true;
                    else if ( tempo >= 2 )
                    {
                        tgt_w = tgt getcurrentweapon();
                        if ( ( isdefined( tgt_w ) && issubstr( tgt_w, "riotshield" ) ) ||
                             self t2d_ol_enemy_cluster( tgt, 260 ) >= 2 ||
                             lengthsquared( tgt getvelocity() ) < 55 * 55 )
                            keep = true;
                    }
                }
            }
            if ( !keep ) want_back = true;
        }

        if ( !want_back )
        {
            if ( isdefined( self.bot_ol_predraw ) && self.bot_ol_predraw )
            {
                max_hold = 3500;
                if ( isdefined( self.bot_ol_predraw_contact ) && self.bot_ol_predraw_contact ) max_hold = 2500;
                max_hp = 100;
                if ( isdefined( self.maxhealth ) && self.maxhealth > 0 ) max_hp = self.maxhealth;
                else if ( hc ) max_hp = 30;
                hf_pd = undefined;
                if ( isdefined( self.pers ) ) hf_pd = self.pers[ "hit_from" ];
                took_fire = ( isdefined( hf_pd ) && now - hf_pd[ 0 ] < 1000 ) ||
                            ( isdefined( self.bot_ol_hurt_t ) && now - self.bot_ol_hurt_t < 1000 );
                if ( now - self.bot_ol_draw_t >= max_hold || self.health * 100 < max_hp * 65 || took_fire )
                    want_back = true;
            }
            else if ( now - self.bot_ol_seen_t >= 2500 || ( now - self.bot_ol_draw_t >= 5000 && !fired ) )
            {
                want_back = true;
            }
        }

        if ( want_back )
        {
            retw = undefined;
            if ( isdefined( self.bot_swap_from ) && self.bot_swap_from != curw &&
                 !t2d_is_offensive_launcher( self.bot_swap_from ) &&
                 self hasweapon( self.bot_swap_from ) &&
                 ( self getammocount( self.bot_swap_from ) > 0 || issubstr( self.bot_swap_from, "riotshield" ) ) )
                retw = self.bot_swap_from;
            if ( !isdefined( retw ) ) retw = self t2d_ol_fallback_gun( curw );
            if ( isdefined( retw ) )
            {
                self.bot_swap_from = undefined;
                self.bot_swap_to = undefined;
                self.bot_ol_ammo0 = undefined;
                self.bot_ol_draw_t = undefined;
                self.bot_ol_predraw = undefined;
                self.bot_ol_predraw_contact = undefined;
                self.bot_ol_t = now;
                self.bot_ol_cd_until = now + t2d_ol_cooldown_ms( tempo, fired );
                self switchtoweapon( retw );
                return true;
            }
        }
        return false;
    }

    // Currently holding primary -> opportunistically draw or smart pre-draw offensive launcher.
    if ( isdefined( self.bot_ol_cd_until ) && now < self.bot_ol_cd_until ) return false;

    la = undefined;
    prims = self getweaponslistprimaries();
    if ( !isdefined( prims ) ) return false;
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( t2d_is_offensive_launcher( w ) && self getammocount( w ) > 0 ) { la = w; break; }
    }
    if ( !isdefined( la ) ) return false;

    b = t2d_launcher_bands( la, hc );

    // Live-target draw path
    if ( isdefined( tgt ) )
    {
        d2 = distancesquared( self.origin, tgt.origin );
        if ( d2 < b.min_d * b.min_d || d2 > b.max_d * b.max_d ) return false;
        if ( !self ride_ff_safe( tgt.origin, 240 ) ) return false;

        if ( !isdefined( self.bot_ol_roll_t ) || now - self.bot_ol_roll_t >= 700 )
        {
            self.bot_ol_roll_t = now;
            rate = self t2d_ol_calc_rate( la, tgt, tempo );
            self.bot_ol_roll_ok = ( randomfloat( 1.0 ) < rate );
        }
        if ( !self.bot_ol_roll_ok ) return false;

        self.bot_swap_from = curw;
        self.bot_swap_to = la;
        self.bot_ol_ammo0 = self getammocount( la );
        self.bot_ol_t = now;
        self.bot_ol_draw_t = now;
        self.bot_ol_seen_t = now;
        self.bot_ol_predraw = false;
        self.bot_ol_predraw_contact = false;
        self switchtoweapon( la );
        return true;
    }

    // Smart Middle-Ground Pre-Draw (tempo >= 2, !isdefined(tgt)):
    // Hard guards: not first 6 s of life, no fire < 1.0 s, health >= 65% of maxhealth (Core 65 / Hardcore 20).
    if ( tempo < 2 ) return false;
    if ( !isdefined( self.bot_spawn_t ) || now - self.bot_spawn_t < 6000 ) return false;
    max_hp_pre = 100;
    if ( isdefined( self.maxhealth ) && self.maxhealth > 0 ) max_hp_pre = self.maxhealth;
    else if ( hc ) max_hp_pre = 30;
    if ( self.health * 100 < max_hp_pre * 65 ) return false;
    hf = undefined;
    if ( isdefined( self.pers ) ) hf = self.pers[ "hit_from" ];
    if ( isdefined( hf ) && now - hf[ 0 ] < 1000 ) return false;
    if ( isdefined( self.bot_ol_hurt_t ) && now - self.bot_ol_hurt_t < 1000 ) return false;

    pre_min = b.min_d;
    if ( pre_min < 260 ) pre_min = 260;

    // Cue 1: recent-contact cover flush (<= 2.5 s ago, 260..1100 u)
    cue1 = false;
    if ( isdefined( self.bot_ol_last_tgt_t ) && now - self.bot_ol_last_tgt_t <= 2500 &&
         isdefined( self.bot_ol_last_tgt_pt ) )
    {
        cd2 = distancesquared( self.origin, self.bot_ol_last_tgt_pt );
        if ( cd2 >= pre_min * pre_min && cd2 <= 1100 * 1100 && self ride_ff_safe( self.bot_ol_last_tgt_pt, 240 ) )
            cue1 = true;
    }
    // Cue 2: approaching contested or enemy-owned objective (260..750 u, strictly excludes safe friendly caps)
    cue2 = !cue1 && self t2d_near_hot_objective( pre_min, 750 );
    // Cue 3: hot room / imminent doorway breach from C++ body_state_v1[11]
    cue3 = !cue1 && !cue2 && hot_room;

    if ( !cue1 && !cue2 && !cue3 ) return false;

    if ( !isdefined( self.bot_ol_roll_t ) || now - self.bot_ol_roll_t >= 700 )
    {
        self.bot_ol_roll_t = now;
        arch = self maps\mp\bots\_bot_personality::BotPersonality();
        if ( cue1 ) prate = 0.65;
        else if ( cue2 ) prate = 0.55;
        else
        {
            // Cue 3 at normal tempo leans explosive/breacher archetypes; heavy tempo rolls eagerly across all carriers.
            if ( tempo == 2 && arch != "demolitionist" && arch != "heavy" && arch != "rambo" && arch != "gremlin" )
                prate = 0.20;
            else
                prate = 0.45;
        }
        if ( getdvarint( "bots_skill_sheet" ) >= 1 )
        {
            prof = self maps\mp\bots\_bot_difficulty::diff_profile();
            prate *= maps\mp\bots\_bot_difficulty::diff_curve3( prof.habits, 0.35, 1.0, 1.35 );
        }
        if ( arch == "demolitionist" ) prate += 0.25;
        else if ( arch == "heavy" || arch == "rambo" || arch == "gremlin" ) prate += 0.15;
        else if ( arch == "bot" ) prate *= 0.35;

        prate *= t2d_ol_tempo_mult( tempo );
        if ( la == "iw5_smaw_mp" && cue3 )
        {
            limited_life = ( isdefined( level.gametype ) && level.gametype == "sd" ) || maps\mp\_utility::getgametypenumlives() > 0;
            if ( limited_life )
            {
                if ( self t2d_enemy_aircraft_active() ) prate *= 0.40;
                else prate *= 0.55;
            }
        }
        if ( prate < 0.05 ) prate = 0.05;
        if ( prate > 0.90 ) prate = 0.90;
        self.bot_ol_roll_ok = ( randomfloat( 1.0 ) < prate );
    }
    if ( !self.bot_ol_roll_ok ) return false;

    self.bot_swap_from = curw;
    self.bot_swap_to = la;
    self.bot_ol_ammo0 = self getammocount( la );
    self.bot_ol_t = now;
    self.bot_ol_draw_t = now;
    self.bot_ol_seen_t = now;
    self.bot_ol_predraw = true;
    self.bot_ol_predraw_contact = cue1;
    self switchtoweapon( la );
    return true;
}

/* True when all usable bullet guns on this bot are completely dry (0 ammo), never counting
   Riot Shields, Juggernauts, or Infected melee rushers. If another loaded gun exists, swaps to it first. */
t2d_all_guns_empty()
{
    if ( self t2d_is_infected_axis() || self maps\mp\_utility::isjuggernaut() ) return false;
    curw = self getcurrentweapon();
    if ( !isdefined( curw ) || curw == "" || curw == "none" ) return false;
    if ( issubstr( curw, "riotshield" ) || maps\mp\_utility::iskillstreakweapon( curw ) ) return false;

    prims = self getweaponslistprimaries();
    if ( !isdefined( prims ) || prims.size == 0 ) return false;
    has_bullet_gun = false;
    loaded_other = undefined;
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( !isdefined( w ) || issubstr( w, "riotshield" ) ) continue;
        wc = maps\mp\_utility::getweaponclass( w );
        if ( !isdefined( wc ) || !t2d_is_bullet_gun_class( wc ) ) continue;
        has_bullet_gun = true;
        if ( self getammocount( w ) > 0 )
        {
            if ( w == curw ) return false;
            if ( !isdefined( loaded_other ) ) loaded_other = w;
        }
    }
    if ( !has_bullet_gun ) return false;
    if ( isdefined( loaded_other ) )
    {
        self switchtoweapon( loaded_other );
        return false;
    }
    return true;
}

/* Refreshes dropped floor weapons at most every 500 ms (ONLY called when an out-of-ammo bot asks). */
t2d_floor_guns_refresh( now )
{
    if ( isdefined( level.bot_floor_guns_t ) && now - level.bot_floor_guns_t < 500 ) return;
    level.bot_floor_guns_t = now;
    out = [];
    ents = getentarray();
    if ( isdefined( ents ) )
    {
        for ( i = 0; i < ents.size; i++ )
        {
            e = ents[ i ];
            if ( !isdefined( e ) || !isdefined( e.classname ) ) continue;
            if ( !issubstr( e.classname, "weapon_" ) || e.classname == "weapon_scavenger_bag_mp" ) continue;
            w = getsubstr( e.classname, 7 );
            if ( !isdefined( w ) || w == "" || issubstr( w, "riotshield" ) || issubstr( w, "killstreak_" ) ) continue;
            wc = maps\mp\_utility::getweaponclass( w );
            if ( !isdefined( wc ) || !t2d_is_bullet_gun_class( wc ) ) continue;
            out[ out.size ] = e;
        }
    }
    level.bot_floor_guns = out;
}

/* Returns a floor_gun interact goal when this bot is completely out of ammo and a dropped gun is within 650 u. */
t2d_pick_floor_gun( now )
{
    if ( !self t2d_all_guns_empty() ) return undefined;
    t2d_floor_guns_refresh( now );
    if ( !isdefined( level.bot_floor_guns ) || level.bot_floor_guns.size == 0 ) return undefined;

    best = undefined;
    best_d2 = 650 * 650;
    for ( i = 0; i < level.bot_floor_guns.size; i++ )
    {
        e = level.bot_floor_guns[ i ];
        if ( !isdefined( e ) || !isdefined( e.origin ) ) continue;
        if ( abs( e.origin[ 2 ] - self.origin[ 2 ] ) > 128 ) continue;
        d2 = distancesquared( self.origin, e.origin );
        if ( d2 < best_d2 )
        {
            best_d2 = d2;
            best = e;
        }
    }
    if ( !isdefined( best ) ) return undefined;
    return ks_make_goal( best.origin, 32, "floor_gun", best );
}

/* True when a Scavenger bot is low on reserve ammo (<= 2 clips) on any bullet primary. */
t2d_scavenger_hungry()
{
    if ( self t2d_is_infected_axis() || !self _hasperk( "specialty_scavenger" ) ) return false;
    prims = self getweaponslistprimaries();
    if ( !isdefined( prims ) ) return false;
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( !isdefined( w ) || issubstr( w, "riotshield" ) ) continue;
        wc = maps\mp\_utility::getweaponclass( w );
        if ( !isdefined( wc ) || !t2d_is_bullet_gun_class( wc ) ) continue;
        clip = weaponclipsize( w );
        if ( !isdefined( clip ) || clip <= 0 ) clip = 20;
        if ( self getweaponammostock( w ) <= clip * 2 ) return true;
    }
    return false;
}

/* Returns a walk-over scav_bag goal when a Scavenger bot is low on reserve ammo and a bag is within 420 u. */
t2d_pick_scavenger_bag( now )
{
    if ( !self t2d_scavenger_hungry() ) return undefined;
    bags = getentarray( "weapon_scavenger_bag_mp", "classname" );
    if ( !isdefined( bags ) || bags.size == 0 ) return undefined;

    best = undefined;
    best_d2 = 420 * 420;
    for ( i = 0; i < bags.size; i++ )
    {
        b = bags[ i ];
        if ( !isdefined( b ) || !isdefined( b.origin ) ) continue;
        if ( abs( b.origin[ 2 ] - self.origin[ 2 ] ) > 84 ) continue;
        d2 = distancesquared( self.origin, b.origin );
        if ( d2 < best_d2 )
        {
            best_d2 = d2;
            best = b;
        }
    }
    if ( !isdefined( best ) ) return undefined;
    return ks_make_goal( best.origin, 20, "scav_bag", best );
}
