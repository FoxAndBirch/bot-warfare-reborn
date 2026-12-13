/* Trimmed native bot script hooks: classes, difficulty stamps, killcam skip,
   Belief death/hurt cues, TI dedup & mission reaper, launcher lockon. */
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\gametypes\_hud_util;
#include maps\mp\bots\_bot_utility;

bot_script_added()
{
	self endon( "disconnect" );
	self set_diff();
	self maps\mp\bots\_bot_identity::identity_apply();
	self setClasses();
}

bot_script_connected( connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) || connection.script_ready ) return;
    connection.script_ready = true;
	self endon( "disconnect" );

	self.bot_change_class = true;
	self thread maps\mp\bots\_bot_episode::episode_connection_job( connection, "difficulty", maps\mp\bots\_bot_script::bot_skill_stamps );
	self thread maps\mp\bots\_bot_episode::episode_connection_job( connection, "conn_tick", maps\mp\bots\_bot_episode::episode_conn_tick );
	self thread maps\mp\bots\_bot_episode::episode_connection_job( connection, "ride_ctrl", maps\mp\bots\_bot_episode::episode_ride_controller );
	self thread maps\mp\bots\_bot_episode::episode_connection_job( connection, "missiles", maps\mp\bots\_bot_episode::episode_missile_observer );
	self thread maps\mp\bots\_bot_episode::episode_connection_job( connection, "ongiveloadout", maps\mp\bots\_bot_script::onGiveLoadout );
	self thread maps\mp\bots\_bot_episode::episode_connection_job( connection, "onkillcam", maps\mp\bots\_bot_script::bot_killcam_skips );
	self thread maps\mp\bots\_bot_episode::episode_connection_job( connection, "onskydown", maps\mp\bots\_bot_script::bot_sky_down_watch );

	self maps\mp\bots\_bot_episode::episode_ready( connection );
	self thread bot_s5b_reap_missions();
	self thread bot_flash_hit_watch();
	wait 4;
	if ( self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ) self.challengedata = [];
}

bot_s5b_reap_missions()
{
	self endon( "disconnect" );
	if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
		return;
	waittillframeend;
	wait 0.05;
	if ( !isdefined( level.bot_s5b_armed ) )
	{
		level.bot_s5b_armed = [[ level.bot_builtins[ "botnav_op_v1" ] ]](
			"s5b_init_v1",
			maps\mp\gametypes\_missions::init,
			maps\mp\gametypes\_missions::monitortacinsertionsdestroyed,
			maps\mp\gametypes\_missions::monitorfinalstandsurvival
		);
	}
	if ( isdefined( level.bot_s5b_armed ) && !isstring( level.bot_s5b_armed ) && level.bot_s5b_armed == 1 )
		[[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s5b_reap_v1", self getentitynumber() );
}

// Tactical Utility Play 1: forward stock _flashgrenades.gsc:95 honest "flash_hit" hitmarker
// via ev_damage_v2 (103) with victim=-1 (zero victim entity or coordinates; strictly mirrors
// MW3's on-screen flash hitmarker icon). Gated on bots_tactical_utility > 0.
bot_flash_hit_watch()
{
	self endon( "disconnect" );
	level endon( "game_ended" );
	for ( ;; )
	{
		self waittill( "flash_hit" );
		if ( getdvarint( "bots_tactical_utility" ) <= 0 ) continue;
		if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) continue;
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 103 /* ev_damage_v2 */, -1, self getentitynumber(), 1, "MOD_FLASH", ( 0, 0, 0 ), "flash_grenade_mp", 0 );
	}
}

bot_s5b_ti_dedup()
{
	if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
		return;
	if ( !isdefined( level.bot_s5b_ti_armed ) )
	{
		level.bot_s5b_ti_armed = [[ level.bot_builtins[ "botnav_op_v1" ] ]](
			"s5b_ti_init_v1",
			maps\mp\perks\_perkfunctions::clearprevioustispawnpoint,
			maps\mp\perks\_perkfunctions::updatetispawnposition
		);
	}
	if ( isdefined( level.bot_s5b_ti_armed ) && !isstring( level.bot_s5b_ti_armed ) && level.bot_s5b_ti_armed == 1 )
		[[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s5b_ti_dedup_v1", self getentitynumber() );
}

bot_s5b_ti_human_watch()
{
	self endon( "disconnect" );
	level endon( "game_ended" );
	for ( ;; )
	{
		self waittill( "giveLoadout" );
		if ( isdefined( self.perks ) && self maps\mp\_utility::_hasperk( "specialty_tacticalinsertion" ) )
			self bot_s5b_ti_dedup();
	}
}

bot_script_spawned( life, connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ||
         !self maps\mp\bots\_bot_episode::episode_live( life ) || self.bot_episode_initialized != life ||
         ( isdefined( connection.script_life ) && connection.script_life == life ) ) return false;
    connection.script_life = life;
    self.bot_lock_goal = false;
    self.pers[ "hit_from" ] = undefined;
    self maps\mp\bots\_bot_banter::banter_s3_on_spawned();
    self maps\mp\bots\_bot_loadout::kit_on_spawned();
    return true;
}

onBotSpawned( life, connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ||
         !self maps\mp\bots\_bot_episode::episode_live( life ) || self.bot_episode_initialized != life ||
         ( isdefined( connection.logical_queued ) && connection.logical_queued == life ) ) return false;
    connection.logical_queued = life;
    if ( isdefined( self.bot ) ) self.bot.life_post_ready = life;
    return true;
}

bot_script_died( life, connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_match( life ) || self.bot_episode_connection != connection ) return;
    self.wantsafespawn = true;
    if ( !isdefined( level.killcam ) || !level.killcam )
        self thread bot_nokillcam_kit_ask();
}

bot_hit_by_enemy( eAttacker, iDamage, sMeansOfDeath )
{
	if ( !isdefined( self.team ) || !isdefined( eAttacker ) || !isdefined( eAttacker.team ) )
	{
		return false;
	}

	if ( iDamage <= 0 || sMeansOfDeath == "MOD_FALLING" || sMeansOfDeath == "MOD_SUICIDE" || maps\mp\bots\_bot_utility::bot_same( eAttacker, self ) )
	{
		return false;
	}

	return !level.teambased || eAttacker.team != self.team;
}

bot_hit_in_person( eInflictor, eAttacker )
{
	return isdefined( eInflictor ) && isdefined( eInflictor.classname ) && eInflictor.classname == "player" && isalive( eAttacker );
}

bot_death_note( eInflictor, eAttacker, iDamage, sMeansOfDeath, sWeapon, vDir, sHitLoc, timeOffset, deathAnimDuration )
{
	if ( !isdefined( self.team ) )
	{
		return;
	}

	if ( !self bot_hit_by_enemy( eAttacker, iDamage, sMeansOfDeath ) )
	{
		return;
	}

	// Native Belief cue (cue_kind 3 = teammate_death): raise honest suspicion
	// around the fallen teammate own death spot (never hidden killer origin).
	if ( level.teambased )
	{
		self maps\mp\bots\_bot_episode::belief_cue( 3, self.origin, 0.65, -1 );
	}

	self maps\mp\bots\_bot_banter::bot_note_death_cause( sMeansOfDeath, sWeapon );
	self maps\mp\bots\_bot_loadout::note_counter_death( eAttacker, sWeapon );
	self maps\mp\bots\_bot_loadout::kit_note_death( eAttacker, sMeansOfDeath, sWeapon );
}

bot_hurt_note( eInflictor, eAttacker, iDamage, iDFlags, sMeansOfDeath, sWeapon, vPoint, vDir, sHitLoc, timeOffset )
{
	if ( !self bot_hit_by_enemy( eAttacker, iDamage, sMeansOfDeath ) )
	{
		return;
	}

	if ( !bot_hit_in_person( eInflictor, eAttacker ) )
	{
		return;
	}

	if ( isdefined( vDir ) )
	{
		hf = self.pers[ "hit_from" ];
		off = 0;

		if ( isdefined( hf ) && gettime() - hf[ 0 ] < 2000 )
		{
			off = hf[ 2 ];
		}
		else if ( getdvarfloat( "bots_senses_hit_arc" ) > 0 )
		{
			off = randomfloatrange( 0 - getdvarfloat( "bots_senses_hit_arc" ) * 0.5, getdvarfloat( "bots_senses_hit_arc" ) * 0.5 );
		}

		way = vectortoangles( ( 0, 0, 0 ) - vDir );
		hf = [];
		hf[ 0 ] = gettime();
		hf[ 1 ] = way[ 1 ] + off;
		hf[ 2 ] = off;
		self.pers[ "hit_from" ] = hf;

		// Native Belief cue (cue_kind 4 = damage_dir): strictly uses blurred hurt bearing hf[ 1 ].
		self maps\mp\bots\_bot_episode::belief_cue( 4, self.origin + anglestoforward( ( 0, hf[ 1 ], 0 ) ) * 350, 0.5, -1 );
	}
}

// Push Corner Clear (gated on bots_push_clear > 0):
// Throttled (350 ms per pair) human-player direct bullet-damage team callout so friendly bots
// receive honest callouts when a living human teammate tags an enemy (even silenced).
human_damage_callout( eInflictor, eAttacker, iDamage, sMeansOfDeath )
{
	if ( getdvarint( "bots_push_clear" ) <= 0 )
	{
		return;
	}

	if ( !isdefined( level.teambased ) || !level.teambased )
	{
		return;
	}

	if ( !self bot_hit_by_enemy( eAttacker, iDamage, sMeansOfDeath ) )
	{
		return;
	}

	if ( !bot_hit_in_person( eInflictor, eAttacker ) )
	{
		return;
	}

	if ( !isplayer( eAttacker ) || eAttacker is_bot() || eAttacker maps\mp\_utility::isusingremote() )
	{
		return;
	}

	if ( sMeansOfDeath != "MOD_RIFLE_BULLET" && sMeansOfDeath != "MOD_PISTOL_BULLET" && sMeansOfDeath != "MOD_HEAD_SHOT" )
	{
		return;
	}

	now = gettime();
	ent = self getentitynumber();
	if ( !isdefined( eAttacker.bot_hdmg_t ) )
	{
		eAttacker.bot_hdmg_t = [];
	}

	if ( isdefined( eAttacker.bot_hdmg_t[ ent ] ) && now - eAttacker.bot_hdmg_t[ ent ] < 350 )
	{
		return;
	}

	eAttacker.bot_hdmg_t[ ent ] = now;
	eAttacker maps\mp\bots\_bot_episode::belief_cue( 2, self.origin, 1.0, ent );
}

bot_killcam_skips()
{
	shown = 0;

	for ( ;; )
	{
		self waittill( "begin_killcam" );
		shown++;
		self.bot_kc_shown = shown;
		self thread bot_killcam_skip( shown );
		self thread bot_killcam_kit_ask( shown );
	}
}

// Sec 3.4 & 8.2: ask once 0.1 s after begin_killcam (past the 0.05 s archive abort, >=0.5 s before skip).
bot_killcam_kit_ask( shown )
{
	self endon( "disconnect" );
	self endon( "spawned" );
	level endon( "game_ended" );
	if ( !self maps\mp\bots\_bot_loadout::kit_change_enabled() && getdvarint( "bots_class_change_debug" ) <= 0 )
		return;
	wait 0.1;
	if ( !isdefined( self.bot_kc_shown ) || self.bot_kc_shown != shown )
		return;
	if ( !self maps\mp\_utility::isinkillcam() || !isdefined( self.killcam ) || !self.killcam )
		return;
	self maps\mp\bots\_bot_loadout::kit_ask_on_death( "killcam" );
}

// Sec 3.4 & 8.2: with killcams off, poll in 0.05 s steps up to 2.5 s (covers normal +0.5 s & Copycat +1.5 s)
// for stock's future respawn timer before calling kit_ask_on_death.
bot_nokillcam_kit_ask()
{
	self endon( "disconnect" );
	self endon( "spawned" );
	level endon( "game_ended" );
	if ( !self maps\mp\bots\_bot_loadout::kit_change_enabled() && getdvarint( "bots_class_change_debug" ) <= 0 )
		return;
	if ( isdefined( level.killcam ) && level.killcam )
		return;
	for ( step = 0; step < 50; step++ )
	{
		wait 0.05;
		if ( isdefined( level.gameended ) && level.gameended ) return;
		if ( isdefined( self.fauxdead ) && self.fauxdead ) return;
		if ( self maps\mp\_utility::isusingremote() ) return;
		if ( isdefined( self.sessionstate ) && self.sessionstate == "playing" ) return;
		if ( isdefined( self.deathtime ) && isdefined( self.respawntimerstarttime ) &&
			 self.respawntimerstarttime >= self.deathtime && self.respawntimerstarttime > gettime() )
		{
			self maps\mp\bots\_bot_loadout::kit_ask_on_death( "nokillcam" );
			return;
		}
	}
}

// Sec 3.6: listen for aircraft shoot-downs (both notifies can fire for AH-6; modes_sky_note_down deduplicates).
bot_sky_down_watch()
{
	for ( ;; )
	{
		self waittill_any( "destroyed_helicopter", "destroyed_killstreak" );
		maps\mp\bots\_bot_modes::modes_sky_note_down( self );
	}
}

bot_killcam_skip( shown )
{
	self endon( "disconnect" );
	patience = 1.5;

	if ( isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "killcam_wait" ] ) )
	{
		patience = self.pers[ "bots" ][ "killcam_wait" ];
	}

	wait patience + 0.1;

	if ( isdefined( self.killcam ) && self.bot_kc_shown == shown )
	{
		self notify( "abort_killcam" );
	}
}

bot_skill_stamps()
{
	for ( ;; )
	{
		self maps\mp\bots\_bot_difficulty::diff_stamp();
		self maps\mp\bots\_bot_personality::bot_apply_personality();
		if ( self maps\mp\bots\_bot_episode::body_native_on() )
			self maps\mp\bots\_bot_episode::body_push_profile();
		self bot_wait_notify_or_timeout( "bot_reapply_skill", 5 );
	}
}

onGiveLoadout()
{
    connection = self.bot_episode_connection;
    self maps\mp\bots\_bot_delivery::delivery_native_watch( connection );
}

set_diff()
{
	self maps\mp\bots\_bot_difficulty::diff_pick();
}

setClasses()
{
	self maps\mp\bots\_bot_loadout::kit_build_classes();
}

getPrimaries()
{
	return maps\mp\bots\_bot_loadout::kit_catalog( "primary" );
}

bot_launcher_lockon()
{
	kinds = [ "javelin_mp", "stinger_mp", "iw5_smaw_mp" ];

	for ( i = 0; i < kinds.size; i++ )
	{
		if ( self getammocount( kinds[ i ] ) )
		{
			return kinds[ i ];
		}
	}

	return undefined;
}
