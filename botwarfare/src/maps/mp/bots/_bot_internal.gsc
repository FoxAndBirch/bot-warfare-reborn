/* Trimmed native shell for bot lifecycle, weapon cache, reload & sprint state. */
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;
#include maps\mp\bots\_bot_weaponcal;

bot_pers_new()
{
	record = [];
	if ( !maps\mp\bots\_bot_loadout::s4_ready() )
	{
		record[ "skill" ] = [];
		record[ "behavior" ] = [];
		record[ "behavior" ][ "quickscope" ] = false;
	}
	record[ "unlocks" ] = [];
	record[ "killcam_wait" ] = 0.5 + randomint( 3 );
	self.pers[ "bots" ] = record;
	if ( maps\mp\bots\_bot_loadout::s4_ready() )
	{
		self maps\mp\bots\_bot_difficulty::bot_behav_set( "quickscope", false );
	}
}

bot_internal_connected( connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) || connection.internal_ready ) return;
    connection.internal_ready = true;
    self.bot = maps\mp\bots\_bot_episode::episode_connection_state( self.origin );
}

onPlayerSpawned( life, connection, physical )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ||
         !self maps\mp\bots\_bot_episode::episode_live( life ) || self.bot_episode_initialized != life ||
         !isdefined( physical ) || physical != self.bot_spawn_receipt ||
         ( isdefined( connection.internal_life ) && connection.internal_life == life ) ) return false;
    connection.internal_life = life;
    self thread maps\mp\bots\_bot_episode::episode_job( connection, life, "cache", maps\mp\bots\_bot_internal::bot_weapon_cache );
    self thread bot_life_start( life, connection );
    return true;
}

bot_life_start( life, connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ||
         !self maps\mp\bots\_bot_episode::episode_live( life ) ) return;
    self endon( "disconnect" ); self endon( "bot_episode_closed" + life );
    wait self maps\mp\bots\_bot_difficulty::bot_skill_get( "spawn_time" );
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ||
         !self maps\mp\bots\_bot_episode::episode_live( life ) ) return;
    self thread maps\mp\bots\_bot_episode::episode_job( connection, life, "life_tick", maps\mp\bots\_bot_episode::episode_life_tick );
    self maps\mp\bots\_bot_script::onBotSpawned( life, connection );
}

resetBotVars( bootstrap )
{
    life = self maps\mp\bots\_bot_episode::episode_id();
    if ( !isdefined( self.bot ) || !isdefined( life ) || !isdefined( bootstrap ) ||
         !isdefined( self.bot_episode_bootstrap ) || self.bot_episode_bootstrap != bootstrap ||
         bootstrap.kind != "bootstrap" || bootstrap.life != life || bootstrap.used ||
         bootstrap.spawn_receipt != self.bot_spawn_receipt ||
         ( isdefined( self.bot_episode_initialized ) && self.bot_episode_initialized == life ) ) return false;
    if ( !self maps\mp\bots\_bot_engine::engine_stop( bootstrap ) || !bootstrap.used ||
         !self maps\mp\bots\_bot_episode::episode_live( life ) ) return false;
    self.bot = maps\mp\bots\_bot_episode::episode_connection_state( self.origin );
    return true;
}

bot_weapon_reach( w )
{
	if ( w == "none" )
	{
		return 1;
	}

	k = weaponclass( w );
	f = 1;

	if ( k == "rifle" ) f = 0.9;
	else if ( k == "smg" ) f = 0.7;
	else if ( k == "pistol" ) f = 0.5;

	return f * bot_cal( w ).range;
}

bot_weapon_sniper( w )
{
	return w != "none" && weaponclass( w ) == "sniper";
}

bot_weapon_cache_note( w )
{
	self.bot.is_cur_full_auto = bot_weapon_auto( w );
	self.bot.cur_weap_cal = bot_cal( w );
	self.bot.cur_weap_dist_multi = bot_weapon_reach( w );
	self.bot.is_cur_sniper = bot_weapon_sniper( w );
	self.bot.is_cur_akimbo = issubstr( w, "_akimbo" );
}

bot_weapon_cache()
{
	held = self getcurrentweapon();

	for ( ;; )
	{
		self bot_weapon_cache_note( held );
		self waittill( "weapon_change", held );
	}
}

bot_death_note( eInflictor, eAttacker, iDamage, sMeansOfDeath, sWeapon, vDir, sHitLoc, timeOffset, deathAnimDuration )
{
}

bot_hurt_note( eInflictor, eAttacker, iDamage, iDFlags, sMeansOfDeath, sWeapon, vPoint, vDir, sHitLoc, timeOffset )
{
}
