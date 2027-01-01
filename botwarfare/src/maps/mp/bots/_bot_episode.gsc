#include maps\mp\bots\_bot_utility;

/* Sole logical publisher. Stock stamps are observations, never identities.
   Canonical IDs never repeat in this VM; physical receipts grant no purpose. */
episode_id()
{
    if ( !isdefined( self.bot_episode ) || !self episode_live( self.bot_episode ) ) return undefined;
    return self.bot_episode;
}

episode_match( life )
{
    return isdefined( life ) && isdefined( self.bot_episode ) && self.bot_episode == life &&
        isdefined( level.bot_episode_context ) && isdefined( self.bot_episode_context ) &&
        self.bot_episode_context == level.bot_episode_context &&
        isdefined( self.bot_episode_connection ) && self.bot_episode_connection.context == level.bot_episode_context &&
        self.bot_episode_connection.player == self;
}

episode_live( life )
{
    return self episode_match( life ) && isdefined( self.bot_episode_open ) && self.bot_episode_open &&
        self.bot_episode_connection.open && level.bot_episode_context.open;
}

episode_connection_live( connection )
{
    return self episode_connection_match( connection ) && connection.open && level.bot_episode_context.open;
}

episode_connection_match( connection )
{
    return isdefined( connection ) && isdefined( level.bot_episode_context ) &&
        connection.context == level.bot_episode_context && connection.player == self &&
        isdefined( self.bot_episode_connection ) && self.bot_episode_connection == connection;
}

episode_boot_claim()
{
    if ( isdefined( level.bot_episode_context ) ) return false;
    context = spawnstruct(); context.open = true; context.connections = [];
    context.next_connection = 0; context.event_seq = 0; context.initialized = false;
    level.bot_episode_context = context;
    if ( !isdefined( level.bot_episode_seq ) ) level.bot_episode_seq = 0;
    return true;
}

episode_init()
{
    context = level.bot_episode_context;
    if ( !isdefined( context ) || !context.open || context.initialized ) return;
    context.initialized = true;
    episode_register_jobs();
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 101 /* ev_round_v1 */, 0 );
    level thread episode_end_watch( context );
    level thread episode_restart_watch( context );
}

episode_observed_alive()
{
    return isplayer( self ) && isdefined( self.sessionstate ) && self.sessionstate == "playing" &&
        isalive( self ) && isdefined( self.lastspawntime );
}

/* A connection object is captured from the actual player receiver/engine
   roster in this VM. Replayed startup cannot create another job registry. */
episode_connect()
{
    context = level.bot_episode_context;
    if ( !isdefined( context ) || !isplayer( self ) ) return undefined;
    connection = self.bot_episode_connection;
    if ( self episode_connection_match( connection ) && connection.open ) return connection;
    same_context = isdefined( self.bot_episode_context ) && self.bot_episode_context == context;
    if ( same_context && isdefined( connection ) && connection.player != self ) return undefined;
    if ( same_context && isdefined( self.bot_episode ) && isdefined( self.bot_episode_open ) && self.bot_episode_open ) return undefined;
    if ( same_context && isdefined( self.bot_episode ) )
    {
        prior = self.bot_episode_closed;
        if ( !isdefined( prior ) || prior.life != self.bot_episode || !isdefined( connection ) ) return undefined;
        if ( !episode_release_complete( prior.release, self.bot_episode ) )
            self episode_close( connection, self.bot_episode, prior.reason );
        if ( !episode_release_complete( prior.release, self.bot_episode ) ) return undefined;
    }
    if ( !same_context )
    { self.bot_episode = undefined; self.bot_episode_closed = undefined; }
    connection = spawnstruct(); connection.context = context; connection.player = self;
    context.next_connection++; connection.serial = context.next_connection;
    connection.open = true; connection.ready = false; connection.boot_started = false;
    connection.internal_ready = false; connection.script_ready = false; connection.added = false;
    connection.physical_seq = 0; connection.connection_jobs = [];
    self.bot_episode_connection = connection; self.bot_episode_context = context;
    self.bot_episode_open = false; self.bot_spawn_receipt = undefined;
    self.bot_episode_bootstrap = undefined; self.bot_episode_initialized = undefined;
    context.connections[ context.connections.size ] = connection;
    self thread episode_spawn_watch( connection );
    self thread episode_disconnect_watch( connection );
    return connection;
}

episode_ready( connection )
{
    if ( !self episode_connection_live( connection ) || connection.ready ) return;
    connection.ready = true;
    if ( !self episode_observed_alive() ) return;
    physical = self.bot_spawn_receipt;
    if ( !isdefined( physical ) || physical.connection != connection )
        physical = self episode_physical( connection, "alive_attach" );
    if ( isdefined( physical ) && !isdefined( self episode_id() ) ) self episode_open( connection, physical );
}

episode_physical( connection, source )
{
    if ( !self episode_connection_match( connection ) || !connection.open ) return undefined;
    physical = spawnstruct(); physical.kind = "spawn_receipt"; physical.context = connection.context;
    physical.connection = connection; physical.player = self; physical.source = source; physical.t = gettime();
    connection.physical_seq++; physical.seq = connection.physical_seq;
    physical.native_stamp = undefined;
    if ( isdefined( self.lastspawntime ) ) physical.native_stamp = self.lastspawntime;
    self.bot_spawn_receipt = physical;
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
    {
        ep_id = 0;
        if ( isdefined( self.bot_episode ) ) ep_id = self.bot_episode;
        [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 102 /* ev_spawn_v1 */, self getentitynumber(), ep_id, physical.seq );
    }
    self episode_note( connection, self.bot_episode, "physical", physical, undefined );
    // Notification data only. No stop, reset, purpose change or daemon restart.
    self notify( "bot_episode_physical", physical, connection );
    return physical;
}

episode_spawn_watch( connection )
{
    self endon( "disconnect" );
    for ( ;; )
    {
        self waittill( "spawned_player" );
        if ( !self episode_connection_match( connection ) || !connection.open ) return;
        self episode_on_spawn( connection );
    }
}

episode_on_spawn( connection )
{
    if ( !self episode_connection_match( connection ) || !connection.open ) return;
    physical = self episode_physical( connection, "spawned_player" );
    if ( connection.ready && self episode_observed_alive() && !isdefined( self episode_id() ) )
        self episode_open( connection, physical );
    else if ( connection.ready && isdefined( self episode_id() ) )
        self episode_start_bot( connection, self episode_id() );
}

episode_open( connection, physical )
{
    if ( !self episode_connection_live( connection ) || !connection.ready || !self episode_observed_alive() ||
         !isdefined( physical ) || self.bot_spawn_receipt != physical || physical.connection != connection ||
         isdefined( self episode_id() ) ) return undefined;
    previous = self.bot_episode;
    if ( isdefined( previous ) && self.bot_episode_context == connection.context )
    {
        closed = self.bot_episode_closed;
        if ( !isdefined( closed ) || closed.life != previous ) return undefined;
        if ( !episode_release_complete( closed.release, previous ) )
        {
            if ( closed.connection != connection ) return undefined;
            self episode_close( connection, previous, closed.reason );
        }
        if ( !episode_release_complete( closed.release, previous ) ) return undefined;
    }
    // Refuse exhaustion; wrapping or reusing an ID is never a fallback.
    if ( level.bot_episode_seq < 0 || level.bot_episode_seq >= 2147483646 ) return undefined;
    level.bot_episode_seq++;
    life = level.bot_episode_seq;
    self.bot_episode = life; self.bot_episode_context = connection.context; self.bot_episode_open = true;
    self.bot_episode_closed = undefined; self.bot_episode_bootstrap = undefined;
    self.bot_last_enemy_vis_t = undefined;
    connection.opened_at = gettime(); connection.opened_life = life;
    self thread episode_death_watch( connection, life );
    if ( self is_bot() )
    {
        p = spawnstruct(); p.kind = "bootstrap"; p.life = life; p.spawn_receipt = physical;
        p.native_stamp = physical.native_stamp; p.used = false;
        self.bot_episode_bootstrap = p;
        if ( !self maps\mp\bots\_bot_internal::resetBotVars( p ) ||
             !self episode_live( life ) || !self episode_connection_live( connection ) )
        { self.bot_episode_bootstrap = undefined; self episode_note( connection, life, "bootstrap_refused", physical, undefined ); return undefined; }
        self.bot_episode_bootstrap = undefined;
        self.bot_episode_initialized = life;
        self episode_start_bot( connection, life );
    }
    self episode_note( connection, life, "opened", physical, undefined );
    self notify( "bot_episode_opened", life, connection );
    return life;
}

/* Retry only an unfulfilled SAME genuine-open startup obligation. A physical
   notification never allocates another cohort or reruns fresh-life reset. */
episode_start_bot( connection, life )
{
    if ( !self episode_connection_live( connection ) || !self episode_live( life ) ||
         !self is_bot() || connection.opened_life != life || self.bot_episode_initialized != life ) return;
    self maps\mp\bots\_bot_script::bot_script_spawned( life, connection );
    self maps\mp\bots\_bot_internal::onPlayerSpawned( life, connection, self.bot_spawn_receipt );
}

episode_death_watch( connection, life )
{
    if ( !self episode_connection_live( connection ) || !self episode_live( life ) ) return;
    self endon( "disconnect" ); self endon( "bot_episode_closed" + life );
    self waittill( "death" );
    if ( self episode_connection_live( connection ) && self episode_match( life ) )
        self episode_close( connection, life, "death" );
}

episode_disconnect_watch( connection )
{
    self waittill( "disconnect" );
    if ( !isdefined( self.bot_episode_connection ) || self.bot_episode_connection != connection ||
         connection.context != level.bot_episode_context ) return;
    life = self.bot_episode;
    if ( isdefined( life ) ) self episode_disconnect_close( life );
    connection.open = false;
}

/* At a disconnect the entity is going: a write to one of its fields fails (OP_SetSelfFieldVariableField) and so
   does a builtin called on it ("attempt to call a method on 'dead entity'", bot_key_release's botmovement), so
   20261029-rootstage's scene servers printed 24 errors at their bots' disconnects, and the release behind them
   stopped there: the life's acts and calls stayed linked, cycles to the level's end. Only the data side runs here,
   with no write on self and no builtin: the life's acts in the slots are unlinked and its killstreak contexts
   dropped. Its keys, freeze and locks are the engine's to drop with the entity. */
episode_disconnect_close( life )
{
    if ( !isdefined( self.bot ) ) return;
}

episode_close( connection, life, reason )
{
    if ( !self episode_match( life ) || self.bot_episode_connection != connection ) return undefined;
    closed = self.bot_episode_closed;
    if ( !self.bot_episode_open && isdefined( closed ) && closed.life == life &&
         episode_release_complete( closed.release, life ) ) return closed;
    self.bot_episode_open = false;
    if ( !isdefined( closed ) || closed.life != life )
    {
        closed = spawnstruct(); closed.kind = "episode_closed"; closed.life = life;
        closed.connection = connection; closed.reason = reason; closed.t = gettime(); closed.release = undefined;
        self.bot_episode_closed = closed;
    }
    if ( reason == "death" && self is_bot() )
    {
        self maps\mp\bots\_bot_script::bot_script_died( life, connection );
        if ( !( isdefined( level.gameended ) && level.gameended ) )
            self.bot_hunt_target = undefined;
    }
    if ( self is_bot() )
    {
        self brain_action_clear();
        // Fake-death survival: never kill an active ride controller on ground faux-death!
        if ( reason == "game_ended" || reason == "restarting" || !self maps\mp\_utility::isusingremote() )
            self maps\mp\bots\_bot_streaks::bot_seat_native_clear();
        self eyes_clear_native();
    }
    release = spawnstruct();
    release.kind = "episode_release";
    release.life = life;
    release.match = true;
    release.finished = true;
    closed.release = release;
    self episode_note( connection, life, "closed", self.bot_spawn_receipt, release );
    // LAST: an endon may terminate this actual publisher caller here.
    self notify( "bot_episode_closed" + life, closed );
    return closed;
}

/* Source completion only, never native/body acknowledgment. A mismatched or
   unfinished finalizer cannot authorize ID replacement or a closed signal. */
episode_release_complete( release, life )
{
    return isdefined( release ) && isdefined( release.kind ) && release.kind == "episode_release" &&
        isdefined( release.life ) && release.life == life && isdefined( release.match ) && release.match == true &&
        isdefined( release.finished ) && release.finished == true;
}

episode_end_watch( context )
{
    level waittill( "game_ended" );
    episode_context_close( context, "game_ended" );
}

episode_restart_watch( context )
{
    level waittill( "restarting" );
    episode_context_close( context, "restarting" );
}

episode_context_close( context, reason )
{
    if ( !isdefined( context ) || level.bot_episode_context != context || !context.open ) return;
    context.open = false;
    // Capture current connection objects; do not look up replacement players.
    captured = [];
    for ( i = 0; i < context.connections.size; i++ ) captured[ i ] = context.connections[ i ];
    for ( i = 0; i < captured.size; i++ )
    {
        c = captured[ i ]; player = c.player;
        if ( !isdefined( player ) || !isdefined( player.bot_episode_connection ) || player.bot_episode_connection != c ) continue;
        life = player.bot_episode;
        if ( isdefined( life ) ) player episode_close( c, life, reason );
    }
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
    {
        rk = 1;
        if ( reason == "restarting" ) rk = 2;
        [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 101 /* ev_round_v1 */, rk );
    }
    level notify( "bot_episode_vm_closed", context );
}

/* A fixed caller supplies each existing job pointer; this registry grants no
   action/goal/input authority. It only prevents duplicate connection workers. */
episode_connection_job( connection, key, fn )
{
    self endon( "disconnect" ); level endon( "bot_episode_vm_closed" );
    if ( !self episode_connection_live( connection ) || !isdefined( level.bot_episode_connection_jobs[ key ] ) ||
         level.bot_episode_connection_jobs[ key ] != fn || isdefined( connection.connection_jobs[ key ] ) ) return;
    connection.connection_jobs[ key ] = true;
    self [[ fn ]]();
}

episode_job( connection, life, key, fn )
{
    if ( !self episode_connection_live( connection ) || !self episode_live( life ) ||
         !isdefined( level.bot_episode_life_jobs[ key ] ) || level.bot_episode_life_jobs[ key ] != fn ) return;
    self endon( "disconnect" ); self endon( "bot_episode_closed" + life );
    jobs = connection.jobs;
    if ( !isdefined( jobs ) || jobs.life != life )
    { jobs = spawnstruct(); jobs.life = life; jobs.keys = []; connection.jobs = jobs; }
    if ( isdefined( jobs.keys[ key ] ) ) return;
    jobs.keys[ key ] = true;
    self [[ fn ]]();
}

episode_register_jobs()
{
    level.bot_episode_connection_jobs = [];
    level.bot_episode_connection_jobs[ "difficulty" ] = maps\mp\bots\_bot_script::bot_skill_stamps;
    level.bot_episode_connection_jobs[ "conn_tick" ] = ::episode_conn_tick;
    level.bot_episode_connection_jobs[ "ride_ctrl" ] = ::episode_ride_controller;
    level.bot_episode_connection_jobs[ "missiles" ] = ::episode_missile_observer;
    level.bot_episode_connection_jobs[ "ongiveloadout" ] = maps\mp\bots\_bot_script::onGiveLoadout;
    level.bot_episode_connection_jobs[ "onkillcam" ] = maps\mp\bots\_bot_script::bot_killcam_skips;
    level.bot_episode_connection_jobs[ "onskydown" ] = maps\mp\bots\_bot_script::bot_sky_down_watch;
    level.bot_episode_life_jobs = [];
    level.bot_episode_life_jobs[ "cache" ] = maps\mp\bots\_bot_internal::bot_weapon_cache;
    level.bot_episode_life_jobs[ "life_tick" ] = ::episode_life_tick;
}

episode_conn_tick()
{
    for ( ;; )
    {
        self maps\mp\bots\_bot_loadout::kit_class_watch_step();
        wait 0.25;
    }
}

/* Connection-scoped 20 Hz killstreak ride controller.
   Runs from isusingremote() start until ride ends, surviving fake ground deaths (fauxdead=1),
   and cleanly releasing all fire/ads/remote inputs on ride exit, match end, or disconnect. */
episode_ride_controller()
{
    was_riding = false;
    while ( !( isdefined( level.gameended ) && level.gameended ) )
    {
        if ( self maps\mp\_utility::isusingremote() )
        {
            was_riding = true;
            self maps\mp\bots\_bot_streaks::bot_seat_native_tick();
            wait 0.05;
        }
        else
        {
            if ( was_riding )
            {
                self maps\mp\bots\_bot_streaks::bot_seat_native_clear();
                was_riding = false;
                if ( isalive( self ) && !( isdefined( self.fauxdead ) && self.fauxdead ) )
                    self maps\mp\bots\_bot_streaks::ride_note_exit_glance();
            }
            wait 0.1;
        }
    }
    self maps\mp\bots\_bot_streaks::bot_seat_native_clear();
}

/* Native 20 Hz life loop: Eyes/FrameSync -> 1 Hz equip+minimap, 1 Hz hearing -> Body/Corridor/Brain tick. */
episode_life_tick()
{
    life = self episode_id();
    if ( !isdefined( life ) ) return;
    self eyes_clear_native();
    if ( self body_brain_on() )
        self brain_push_mode_ctx();
    ent_phase = self getentitynumber();

    while ( self episode_live( life ) && !( isdefined( level.gameended ) && level.gameended ) )
    {
        now = gettime();
        if ( isalive( self ) )
            self eyes_tick_native( now );

        sf = int( now / 50 ) + ent_phase;
        if ( sf % 20 == 0 && self body_brain_on() )
        {
            self brain_push_equip();
            self maps\mp\bots\_bot_minimap::minimap_read();
        }
        else if ( sf % 20 == 10 && self body_brain_on() )
        {
            self maps\mp\bots\_bot_minimap::hear_read();
        }

        waittillframeend;
        if ( !self episode_live( life ) || ( isdefined( level.gameended ) && level.gameended ) )
        {
            self brain_action_clear();
            if ( ( isdefined( level.gameended ) && level.gameended ) || !self maps\mp\_utility::isusingremote() )
                self maps\mp\bots\_bot_streaks::bot_seat_native_clear();
            return;
        }

        self body_tick_step( life );
        wait 0.05;
    }
    self brain_action_clear();
    if ( ( isdefined( level.gameended ) && level.gameended ) || !self maps\mp\_utility::isusingremote() )
        self maps\mp\bots\_bot_streaks::bot_seat_native_clear();
}

episode_missile_observer()
{
    for ( ;; )
    {
        self waittill( "missile_fire", body, item );
        self maps\mp\bots\_bot_streaks::pred_missile_observe( body, item );
    }
}

frame_sync_native( now )
{
    if ( isdefined( level.bot_s1_sync_t ) && level.bot_s1_sync_t == now ) return;
    level.bot_s1_sync_t = now;
    sflags = 0;
    if ( maps\mp\_utility::gameflag( "prematch_done" ) ) sflags += 1;
    if ( isdefined( level.gameended ) && level.gameended ) sflags += 2;
    if ( isdefined( level.teambased ) && level.teambased ) sflags += 4;
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 100 /* frame_sync_v1 */, sflags );
}

eyes_clear_native()
{
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 107 /* eyes_clear_v1 */, self getentitynumber() );
}

eyes_can_fire( weapon )
{
    if ( !isdefined( weapon ) || weapon == "" || weapon == "none" ||
         issubstr( weapon, "riotshield" ) ) return false;
    if ( self maps\mp\_utility::isusingremote() ) return false;
    return self getweaponammoclip( weapon ) > 0;
}

eyes_thermal_smoke()
{
    if ( !issubstr( self getcurrentweapon(), "_thermal" ) ) return false;
    if ( self playerads() < 1 ) return false;
    if ( ( ( isdefined( self.team ) && self.team != "spectator" && self maps\mp\_utility::isemped() ) || self maps\mp\_utility::isnuked() ) && !( isdefined( self.perks ) && self maps\mp\_utility::_hasperk( "specialty_empimmune" ) ) ) return false;
    return true;
}

eyes_tick_native( now )
{
    frame_sync_native( now );
    if ( self maps\mp\_utility::isusingremote() || !getdvarint( "bots_native_eyes" ) ||
         !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
        return;

    fov = self maps\mp\bots\_bot_difficulty::bot_skill_get( "fov" );
    ads_t = self maps\mp\bots\_bot_difficulty::bot_skill_get( "ads_fov_multi" ) * self playerads();
    fov = fov + ( 0.90 - fov ) * ads_t;

    flags = 0;
    if ( self maps\mp\_flashgrenades::isflashbanged() ) flags += 1;
    if ( self eyes_thermal_smoke() ) flags += 2;
    if ( !self eyes_can_fire( self getcurrentweapon() ) ) flags += 4;
    if ( getdvarint( "bots_renotice" ) ) flags += 8;
    if ( getdvarint( "bots_veg_gate" ) ) flags += 16;
    if ( getdvarint( "bots_native_eyes_killtail" ) ) flags += 32;
    if ( getdvarint( "bots_notice" ) ) flags += 64;
    if ( getdvarint( "bots_senses_handover" ) ) flags += 128;

    dmul = 1;
    if ( isdefined( self.bot ) && isdefined( self.bot.cur_weap_dist_multi ) ) dmul = self.bot.cur_weap_dist_multi;
    dstart = self maps\mp\bots\_bot_difficulty::bot_skill_get( "dist_start" ) * dmul;
    dmax = self maps\mp\bots\_bot_difficulty::bot_skill_get( "dist_max" ) * dmul;
    react = self maps\mp\bots\_bot_difficulty::bot_skill_get( "init_react_time" );
    rem = self maps\mp\bots\_bot_difficulty::bot_skill_get( "remember_time" );
    band = self maps\mp\bots\_bot_difficulty::diff_band();
    near_r = getdvarint( "bots_notice_near" );
    near_dot = getdvarint( "bots_notice_near_dot" ) / 100.0;
    react_pct = getdvarint( "bots_notice_react_pct" );
    near_share = self maps\mp\bots\_bot_difficulty::diff_val( "near_react" );
    cg_ms = getdvarint( "bots_contact_gone_ms" );

    [[ level.bot_builtins[ "botnav_op_v2" ] ]](
        109 /* eyes_tick_v2 */, self getentitynumber(), fov, dstart, dmax, react, rem, band, flags, now,
        near_r, near_dot, react_pct, near_share, level.bots_maxknifedistance, cg_ms );
}

ordnance_smoke_init()
{
    level.bot_smokes = [];
    level thread ordnance_smoke_keep();
}

ordnance_explosive_dust_tier( item )
{
    if ( !isdefined( item ) || item == "" ) return 0;
    w = tolower( item );
    if ( w == "c4_mp" || w == "rpg_mp" || w == "iw5_smaw_mp" || w == "smaw_mp" || w == "javelin_mp" )
        return 2;
    if ( w == "frag_grenade_mp" || w == "frag_grenade_short_mp" || w == "semtex_mp" ||
         w == "claymore_mp" || w == "bouncingbetty_mp" || w == "xm25_mp" || w == "m320_mp" ||
         issubstr( w, "gl_" ) || issubstr( w, "_gl" ) || issubstr( w, "gp25" ) ||
         issubstr( w, "m203" ) || issubstr( w, "m320" ) )
        return 1;
    return 0;
}

ordnance_explode_dust_watch( tier )
{
    level endon( "game_ended" );
    self thread maps\mp\gametypes\_shellshock::endondeath();
    self endon( "end_explode" );
    self waittill( "explode", pos );
    if ( !isdefined( pos ) ) return;
    radius = 140;
    duration_ms = 3200;
    if ( tier >= 2 )
    {
        radius = 160;
        duration_ms = 3500;
    }
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 105 /* ev_smoke_v1 */, pos, gettime(), radius, duration_ms, 1 );
}

ordnance_missile_watch()
{
    self endon( "disconnect" );
    level endon( "game_ended" );
    for ( ;; )
    {
        self waittill( "missile_fire", body, item );
        if ( !isdefined( body ) || !isdefined( item ) ) continue;
        tier = ordnance_explosive_dust_tier( item );
        if ( tier > 0 )
            body thread ordnance_explode_dust_watch( tier );
    }
}

ordnance_release_watch()
{
    self endon( "disconnect" );
    level endon( "game_ended" );
    self thread ordnance_missile_watch();
    for ( ;; )
    {
        self waittill( "grenade_fire", body, item );
        if ( !isdefined( body ) || !isdefined( item ) ) continue;
        body.name = item;
        if ( item == "smoke_grenade_mp" )
        {
            r = spawnstruct();
            r.body = body;
            r.at = body getorigin();
            r.owner = self;
            r.thrown_t = gettime();
            r.cloud_t = -1;
            level.bot_smokes[ level.bot_smokes.size ] = r;
        }
        else
        {
            tier = ordnance_explosive_dust_tier( item );
            if ( tier > 0 )
                body thread ordnance_explode_dust_watch( tier );
        }
    }
}

ordnance_smoke_keep()
{
    level endon( "game_ended" );
    for ( ;; )
    {
        wait 0.05;
        if ( !isdefined( level.bot_smokes ) || !level.bot_smokes.size ) continue;
        now = gettime();
        smokes = [];
        for ( i = 0; i < level.bot_smokes.size; i++ )
        {
            r = level.bot_smokes[ i ];
            if ( isdefined( r.body ) )
            {
                r.at = r.body getorigin();
            }
            else if ( r.cloud_t < 0 )
            {
                r.cloud_t = now;
                if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
                    [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 105 /* ev_smoke_v1 */, r.at, now, level.smokeradius );
            }
            else if ( now - r.cloud_t >= 11500 )
            {
                continue;
            }
            smokes[ smokes.size ] = r;
        }
        level.bot_smokes = smokes;
    }
}

belief_ready()
{
    return getdvarint( "bots_native_belief" ) &&
        isdefined( level.bot_builtins ) &&
        isdefined( level.bot_builtins[ "botnav_op_v1" ] ) &&
        isdefined( level.bot_builtins[ "botnav_op_v2" ] );
}

belief_cue( kind, pos, conf, subj )
{
    if ( !belief_ready() || !isplayer( self ) || !isdefined( pos ) ) return;
    if ( !isdefined( conf ) ) conf = 0.7;
    if ( !isdefined( subj ) ) subj = -1;
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 201 /* belief_cue_v2 */, self getentitynumber(), kind, pos, conf, subj );
}

belief_status_text()
{
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        return "belief: plugin not loaded";
    s = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 200 /* belief_status_v1 */ );
    if ( !isdefined( s ) ) return "belief: unavailable";
    return "belief: " + s;
}

sddef_facts()
{
    if ( !isdefined( level.gametype ) || level.gametype != "sd" ||
         ( isdefined( level.gameended ) && level.gameended ) ||
         !isdefined( level.bombplanted ) || !level.bombplanted ||
         !isdefined( level.bombdefused ) || level.bombdefused ||
         !isdefined( level.bombexploded ) || level.bombexploded ||
         !isdefined( level.sdbombmodel ) || !isdefined( level.sdbombmodel.origin ) ||
         !isdefined( level.bombzones ) || !isdefined( game[ "defenders" ] ) ||
         ( game[ "defenders" ] != "allies" && game[ "defenders" ] != "axis" ) ) return undefined;
    found = undefined; keys = getarraykeys( level.bombzones );
    for ( i = 0; i < keys.size; i++ )
    {
        site = level.bombzones[ keys[ i ] ];
        if ( !isdefined( site ) || !isdefined( site.bombdefusetrig ) || !isdefined( site.label ) ||
             !isdefined( site.ownerteam ) || site.ownerteam != game[ "defenders" ] ) continue;
        trigger = site.bombdefusetrig;
        if ( !isdefined( trigger.origin ) || trigger.origin != level.sdbombmodel.origin ||
             !isdefined( trigger.label ) || trigger.label != site.label ||
             !isdefined( trigger.classname ) || !issubstr( trigger.classname, "use" ) ||
             isdefined( trigger.trigger_off ) ) continue;
        if ( isdefined( found ) ) return undefined;
        found = spawnstruct(); found.site = site; found.native_trigger = trigger;
        found.point = level.sdbombmodel.origin; found.model = level.sdbombmodel;
        found.defenders = game[ "defenders" ]; found.label = site.label;
    }
    return found;
}

/* Native Body & Corridor non-destructive GSC bridge (BotBodyApiV3; bots_native_body/corridor 0|1). */
body_native_on()
{
    return getdvarint( "bots_native_body" ) == 1 && isdefined( level.bot_builtins ) &&
        isdefined( level.bot_builtins[ "botnav_op_v2" ] ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] );
}

/* Safety lock: fail-closed unless bots_fast_move == 1 too. */
body_corridor_on()
{
    return self body_native_on() && getdvarint( "bots_native_corridor" ) == 1 && getdvarint( "bots_fast_move" ) == 1;
}

/* Native brain fail-closed gate: requires native body, corridor, fastmove, and native brain mode. */
body_brain_on()
{
    return self body_corridor_on() && getdvarint( "bots_native_brain" ) == 1 &&
        maps\mp\bots\_bot_modes::modes_native_supported();
}

body_link_active()
{
    return isdefined( self.bot_body ) && self.bot_body.size >= 6 &&
        ( self.bot_body[ 4 ] == 4 || ( self.bot_body[ 5 ] & 3 ) != 0 );
}

brain_pick_weapon( list )
{
    for ( i = 0; i < list.size; i++ )
    {
        w = list[ i ];
        if ( self hasweapon( w ) && self getammocount( w ) > 0 ) return w;
    }
    return undefined;
}

brain_gun_class( w )
{
    if ( !isdefined( w ) || w == "none" || w == "" ) return "none";
    wc = maps\mp\_utility::getweaponclass( w );
    if ( !isdefined( wc ) ) return "none";
    return wc;
}

/* The gun to go back to, or undefined. After a doorway swap (kind 6): the gun held before it.
   Otherwise, on a pistol or machine pistol: the first main gun with ammo, as the old swap rule had it. */
brain_main_gun( curw )
{
    if ( isdefined( self.bot_swap_to ) && curw == self.bot_swap_to )
    {
        if ( isdefined( self.bot_swap_from ) && self hasweapon( self.bot_swap_from ) &&
             !maps\mp\bots\_bot_streaks::t2d_is_offensive_launcher( self.bot_swap_from ) &&
             brain_gun_class( self.bot_swap_from ) != "weapon_projectile" &&
             ( self getammocount( self.bot_swap_from ) > 0 || issubstr( self.bot_swap_from, "riotshield" ) ) )
            return self.bot_swap_from;
        return undefined;
    }
    wc = brain_gun_class( curw );
    ol_held = maps\mp\bots\_bot_streaks::t2d_is_offensive_launcher( curw ) ||
              ( wc == "weapon_projectile" && curw != "stinger_mp" && curw != "javelin_mp" );
    if ( wc != "weapon_pistol" && wc != "weapon_machine_pistol" && !ol_held ) return undefined;
    prims = self getweaponslistprimaries();
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( w == curw || self getammocount( w ) <= 0 || issubstr( w, "riotshield" ) ) continue;
        wc = brain_gun_class( w );
        if ( wc == "weapon_pistol" || wc == "weapon_machine_pistol" || wc == "weapon_projectile" ||
             maps\mp\bots\_bot_streaks::t2d_is_offensive_launcher( w ) ) continue;
        return w;
    }
    return undefined;
}

/*
 * brain_equip_v1 (404) & brain_profile_v2 (403) equip_mask bitmask layout:
 *   Legacy bits 0..7 (preserved identically for existing C++ consumers):
 *     bit  0 (1)        : kEquipFrag              (any throwable lethal: frag, semtex)
 *     bit  1 (2)        : kEquipTac               (any throwable tactical: flash, concussion, emp)
 *     bit  2 (4)        : kEquipSmoke             (smoke_grenade_mp)
 *     bit  3 (8)        : kEquipMine              (any mine: claymore_mp or bouncingbetty_mp)
 *     bit  4 (16)       : kEquipC4                (c4_mp)
 *     bit  5 (32)       : kEquipTrophy            (trophy_mp)
 *     bit  6 (64)       : kEquipTI                (flare_mp / Tactical Insertion)
 *     bit  7 (128)      : kEquipRadarOrScrambler  (legacy combined: portable_radar_mp OR scrambler_mp)
 *   Unpacked equipment identity bits 8..17:
 *     bit  8 (256)      : kEquipFragOnly          (frag_grenade_mp — cookable)
 *     bit  9 (512)      : kEquipSemtex            (semtex_mp — sticky)
 *     bit 10 (1024)     : kEquipKnife             (throwingknife_mp — Throwing Knife)
 *     bit 11 (2048)     : kEquipFlash             (flash_grenade_mp — 1.5 s airburst)
 *     bit 12 (4096)     : kEquipStun              (concussion_grenade_mp — 1.0 s impact stun)
 *     bit 13 (8192)     : kEquipEmp               (emp_grenade_mp — situational EMP)
 *     bit 14 (16384)    : kEquipRadar             (portable_radar_mp)
 *     bit 15 (32768)    : kEquipScrambler         (scrambler_mp)
 *     bit 16 (65536)    : kEquipClaymore          (claymore_mp — directional)
 *     bit 17 (131072)   : kEquipBetty             (bouncingbetty_mp — bouncing mine)
 *   Script-only perks & optic/muzzle flags bits 18..25:
 *     bit 18 (262144)   : kPerkBlastShield        (_specialty_blastshield / specialty_blastshield / specialty_stun_resistance)
 *     bit 19 (524288)   : kPerkRecon              (specialty_paint / specialty_paint_pro)
 *     bit 20 (1048576)  : kPerkStalkerPro         (specialty_delaymine / specialty_stalker)
 *     bit 21 (2097152)  : kPerkSitRep             (specialty_detectexplosive)
 *     bit 22 (4194304)  : kPerkQuickdrawPro       (specialty_fastoffhand / specialty_quickdraw)
 *     bit 23 (8388608)  : kPerkDeadSilence        (specialty_quieter)
 *     bit 24 (16777216) : kEquipThermalMask       (EMP-checked thermal optic; also mirrored on packed bit 25)
 *     bit 25 (33554432) : kEquipSilenced          (current weapon has _silencer)
 */
brain_equip_snapshot()
{
    eq = 0;
    has_frag = self hasweapon( "frag_grenade_mp" ) && self getammocount( "frag_grenade_mp" ) > 0;
    has_semtex = self hasweapon( "semtex_mp" ) && self getammocount( "semtex_mp" ) > 0;
    has_knife = self hasweapon( "throwingknife_mp" ) && self getammocount( "throwingknife_mp" ) > 0;
    has_flash = self hasweapon( "flash_grenade_mp" ) && self getammocount( "flash_grenade_mp" ) > 0;
    has_stun = self hasweapon( "concussion_grenade_mp" ) && self getammocount( "concussion_grenade_mp" ) > 0;
    has_emp = self hasweapon( "emp_grenade_mp" ) && self getammocount( "emp_grenade_mp" ) > 0;
    has_clay = self hasweapon( "claymore_mp" ) && self getammocount( "claymore_mp" ) > 0;
    has_betty = self hasweapon( "bouncingbetty_mp" ) && self getammocount( "bouncingbetty_mp" ) > 0;
    has_radar = self hasweapon( "portable_radar_mp" ) && self getammocount( "portable_radar_mp" ) > 0;
    has_scram = self hasweapon( "scrambler_mp" ) && self getammocount( "scrambler_mp" ) > 0;

    if ( has_frag || has_semtex ) eq += 1;
    if ( has_flash || has_stun || has_emp ) eq += 2;
    if ( self hasweapon( "smoke_grenade_mp" ) && self getammocount( "smoke_grenade_mp" ) > 0 ) eq += 4;
    if ( has_clay || has_betty ) eq += 8;
    if ( self hasweapon( "c4_mp" ) && self getammocount( "c4_mp" ) > 0 ) eq += 16;
    if ( self hasweapon( "trophy_mp" ) && self getammocount( "trophy_mp" ) > 0 ) eq += 32;
    if ( self hasweapon( "flare_mp" ) && self getammocount( "flare_mp" ) > 0 ) eq += 64;
    if ( has_radar || has_scram ) eq += 128;

    if ( has_frag ) eq += 256;
    if ( has_semtex ) eq += 512;
    if ( has_knife ) eq += 1024;
    if ( has_flash ) eq += 2048;
    if ( has_stun ) eq += 4096;
    if ( has_emp ) eq += 8192;
    if ( has_radar ) eq += 16384;
    if ( has_scram ) eq += 32768;
    if ( has_clay ) eq += 65536;
    if ( has_betty ) eq += 131072;

    if ( isdefined( self.perks ) )
    {
        if ( self maps\mp\_utility::_hasperk( "_specialty_blastshield" ) ||
             self maps\mp\_utility::_hasperk( "specialty_blastshield" ) ||
             self maps\mp\_utility::_hasperk( "specialty_stun_resistance" ) ) eq += 262144;
        if ( self maps\mp\_utility::_hasperk( "specialty_paint" ) ||
             self maps\mp\_utility::_hasperk( "specialty_paint_pro" ) ) eq += 524288;
        if ( self maps\mp\_utility::_hasperk( "specialty_delaymine" ) ||
             self maps\mp\_utility::_hasperk( "specialty_stalker" ) ) eq += 1048576;
        if ( self maps\mp\_utility::_hasperk( "specialty_detectexplosive" ) ) eq += 2097152;
        if ( self maps\mp\_utility::_hasperk( "specialty_fastoffhand" ) ||
             self maps\mp\_utility::_hasperk( "specialty_quickdraw" ) ) eq += 4194304;
        if ( self maps\mp\_utility::_hasperk( "specialty_quieter" ) ) eq += 8388608;
    }

    // Clean instant (1) / location (2) streak readiness mask.
    smask = self maps\mp\bots\_bot_streaks::sc_ready_mask();
    scnt = self maps\mp\bots\_bot_streaks::sc_ready_count();

    has_cqc = 0;
    curw = self getcurrentweapon();
    prims = self getweaponslistprimaries();
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( w == curw || self getammocount( w ) <= 0 ) continue;
        wc = maps\mp\_utility::getweaponclass( w );
        if ( wc == "weapon_pistol" || wc == "weapon_machine_pistol" || wc == "weapon_shotgun" ) { has_cqc = 1; break; }
    }

    // the gun really in hand
    hwc = brain_gun_class( curw );
    sidearm = hwc == "weapon_pistol" || hwc == "weapon_machine_pistol";
    ol_held = maps\mp\bots\_bot_streaks::t2d_is_offensive_launcher( curw ) ||
              ( hwc == "weapon_projectile" && curw != "stinger_mp" && curw != "javelin_mp" );
    hold_sec = 0;
    if ( sidearm || ol_held || ( isdefined( self.bot_swap_to ) && curw == self.bot_swap_to ) ) hold_sec = 1;
    hold_close = 0;
    if ( sidearm || hwc == "weapon_shotgun" ) hold_close = 1;
    main_ok = 0;
    if ( isdefined( self brain_main_gun( curw ) ) ) main_ok = 1;

    has_aa = 0;
    if ( brain_sky_on() ) la = self brain_sky_launcher();
    else la = self maps\mp\bots\_bot_script::bot_launcher_lockon();
    if ( isdefined( la ) && !( la == "javelin_mp" && isdefined( self.team ) && self.team != "spectator" && self maps\mp\_utility::isemped() ) ) has_aa = 1;

    is_car = 0;
    if ( ( isdefined( self.isbombcarrier ) && self.isbombcarrier ) ||
         ( isdefined( level.sdbomb ) && isdefined( self.carryobject ) && self.carryobject == level.sdbomb ) ||
         ( isdefined( level.sabbomb ) && isdefined( self.carryobject ) && self.carryobject == level.sabbomb ) ||
         ( isdefined( level.gametype ) && level.gametype == "sd" && isdefined( level.multibomb ) && level.multibomb &&
           isdefined( game[ "attackers" ] ) && isdefined( self.team ) && self.team == game[ "attackers" ] ) )
        is_car = 1;

    role_ov = 0;
    if ( isdefined( level.gametype ) &&
         ( level.gametype == "sd" || ( level.gametype == "dd" && !maps\mp\_utility::inovertime() ) ) &&
         isdefined( game[ "defenders" ] ) && isdefined( self.team ) && self.team == game[ "defenders" ] )
        role_ov = 1;
    else if ( isdefined( level.gametype ) && level.gametype == "infect" &&
              getdvarint( "bots_mode_strategy" ) < 1 &&
              isdefined( level.infect_chosefirstinfected ) && level.infect_chosefirstinfected &&
              isdefined( self.team ) && self.team == "allies" )
        role_ov = 1;

    has_lmg = 0;
    if ( brain_sky_on() )
    {
        prims = self getweaponslistprimaries();
        for ( i = 0; i < prims.size; i++ )
        {
            w = prims[ i ];
            if ( brain_gun_class( w ) == "weapon_projectile" ) continue;
            if ( weaponclipsize( w ) >= 75 && self getweaponammoclip( w ) > 0 )
            {
                has_lmg = 1;
                break;
            }
        }
    }

    has_therm = 0;
    if ( isdefined( curw ) && issubstr( curw, "_thermal" ) &&
         !( ( ( isdefined( self.team ) && self.team != "spectator" && self maps\mp\_utility::isemped() ) || self maps\mp\_utility::isnuked() ) &&
            !( isdefined( self.perks ) && self maps\mp\_utility::_hasperk( "specialty_empimmune" ) ) ) )
    {
        has_therm = 1;
        eq += 16777216;
    }
    if ( isdefined( curw ) && issubstr( curw, "_silencer" ) ) eq += 33554432;

    return [ eq, smask, scnt, has_cqc, has_aa, is_car, role_ov, hold_sec, main_ok, hold_close, has_lmg, has_therm ];
}

brain_push_profile()
{
    if ( !self body_brain_on() || !isplayer( self ) ) return;
    self.bot_swap_from = undefined;     // a new life: no doorway swap yet
    self.bot_swap_to = undefined;
    base = self maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
    if ( !isdefined( base ) ) base = 2;
    sb = int( ( base - 1 ) * 2 + 1 );
    if ( sb < 0 ) sb = 0;
    if ( sb > 7 ) sb = 7;
    arch = self maps\mp\bots\_bot_personality::bot_effective_personality();
    eq = self brain_equip_snapshot();
    nt = int( isdefined( self.bot_never_tilts ) && self.bot_never_tilts );
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 403 /* brain_profile_v2 */, self getentitynumber(), arch, sb, eq[ 0 ], eq[ 1 ], eq[ 2 ], eq[ 3 ], eq[ 4 ], eq[ 5 ], eq[ 6 ], nt );
    if ( isdefined( self.bot_episode ) ) self.bot_brain_life = self.bot_episode;
    else self.bot_brain_life = -1;
}

// Living Bots D2.3: change-only sync of bot_mood / bot_nemesis / bot_mood_target via existing botnav_op_v2.
brain_living_sync()
{
    if ( getdvarint( "bots_living_rework" ) <= 0 ) return;
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
    res = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 411 /* brain_living_sync_v1 */, self getentitynumber() );
    if ( !isdefined( res ) || !isarray( res ) || res.size < 3 ) return;
    self.bot_mood = res[ 0 ];
    nem_ent = res[ 1 ];
    tgt_ent = res[ 2 ];
    self.bot_nemesis = undefined;
    self.bot_mood_target = undefined;
    if ( ( nem_ent >= 0 || tgt_ent >= 0 ) && isdefined( level.players ) )
    {
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( !isdefined( p ) ) continue;
            pe = p getentitynumber();
            if ( pe == nem_ent ) self.bot_nemesis = p;
            if ( pe == tgt_ent ) self.bot_mood_target = p;
        }
    }
}

brain_push_equip()
{
    if ( !self body_brain_on() || !isplayer( self ) ) return;
    eq = self brain_equip_snapshot();
    packed = eq[ 1 ] + eq[ 2 ] * 256 + eq[ 3 ] * 65536 + eq[ 4 ] * 131072 + eq[ 5 ] * 262144 + eq[ 6 ] * 524288;
    packed += eq[ 7 ] * 2097152 + eq[ 8 ] * 4194304 + eq[ 9 ] * 8388608;     // bits 21 to 23
    packed += eq[ 10 ] * 16777216;                                           // bit 24: sky gunner LMG ready
    packed += eq[ 11 ] * 33554432;                                           // bit 25: active thermal optic (Smoke v2)
    [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 404 /* brain_equip_v1 */, self getentitynumber(), eq[ 0 ], packed );
    self brain_push_sky_bot();
    self brain_living_sync();
    self brain_push_mode_ctx();
}

// Per-bot ~1 Hz mode and tactical utility context push (opcode 418 via botnav_op_v2).
brain_push_mode_ctx()
{
    if ( ( getdvarint( "bots_mode_strategy" ) < 1 && getdvarint( "bots_tactical_utility" ) < 1 ) ||
         !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ||
         !isplayer( self ) )
        return;

    gt = "";
    if ( isdefined( level.gametype ) ) gt = level.gametype;

    gun_tier = 1;
    if ( gt == "gun" && isdefined( self.gungamegunindex ) )
    {
        gun_tier = int( self.gungamegunindex ) + 1;
        if ( gun_tier < 1 ) gun_tier = 1;
        if ( gun_tier > 18 ) gun_tier = 18;
    }

    curw = self getcurrentweapon();
    gun_wclass = 3;
    if ( isdefined( curw ) && curw != "" && curw != "none" )
    {
        if ( curw == "javelin_mp" || issubstr( curw, "javelin" ) )
        {
            gun_wclass = 6;
        }
        else
        {
            wc = brain_gun_class( curw );
            if ( wc == "weapon_pistol" || wc == "weapon_machine_pistol" ) gun_wclass = 0;
            else if ( wc == "weapon_smg" ) gun_wclass = 1;
            else if ( wc == "weapon_shotgun" ) gun_wclass = 2;
            else if ( wc == "weapon_assault" ) gun_wclass = 3;
            else if ( wc == "weapon_lmg" ) gun_wclass = 4;
            else if ( wc == "weapon_sniper" ) gun_wclass = 5;
        }
    }

    oic_lives = 3;
    if ( isdefined( self.pers ) && isdefined( self.pers[ "lives" ] ) )
        oic_lives = int( self.pers[ "lives" ] );

    oic_ammo = 1;
    if ( gt == "oic" && isdefined( curw ) && curw != "" && curw != "none" )
        oic_ammo = self getweaponammoclip( curw );

    flags = 0;
    if ( gt == "infect" )
    {
        if ( isdefined( self.team ) && self.team == "axis" ) flags += 1;
        if ( isdefined( level.infect_chosefirstinfected ) && level.infect_chosefirstinfected )
        {
            flags += 2;
            if ( isdefined( level.infect_teamscores ) && isdefined( level.infect_teamscores[ "allies" ] ) &&
                 level.infect_teamscores[ "allies" ] == 1 )
                flags += 4;
        }
    }

    tb = isdefined( level.teambased ) && level.teambased;
    vis_e = undefined;
    if ( isdefined( self.bot_body_vis_ent ) && self.bot_body_vis_ent >= 0 && isdefined( level.players ) )
    {
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( !isdefined( p ) || p == self || !isalive( p ) ) continue;
            if ( p getentitynumber() == self.bot_body_vis_ent )
            {
                vis_e = p;
                break;
            }
        }
    }

    if ( isdefined( vis_e ) )
    {
        ew = vis_e getcurrentweapon();
        if ( isdefined( ew ) && ( ew == "riotshield_mp" || issubstr( ew, "riotshield" ) ) )
            flags += 32;
        if ( vis_e maps\mp\_utility::isjuggernaut() )
            flags += 128;
    }

    if ( getdvarint( "bots_tactical_utility" ) >= 1 && isdefined( self.origin ) && isalive( self ) )
    {
        eye = self geteye();
        fwd = anglestoforward( self getplayerangles() );

        if ( isdefined( level.players ) )
        {
            for ( i = 0; i < level.players.size; i++ )
            {
                p = level.players[ i ];
                if ( !isdefined( p ) || p == self ) continue;
                if ( tb && isdefined( p.team ) && isdefined( self.team ) && p.team == self.team ) continue;
                if ( !isdefined( p.setspawnpoint ) || !isdefined( p.setspawnpoint.origin ) ) continue;
                if ( isdefined( p.setspawnpoint.notti ) && p.setspawnpoint.notti ) continue;

                ti_pt = p.setspawnpoint.origin + ( 0, 0, 12 );
                d2 = distancesquared( self.origin, ti_pt );
                if ( d2 > 650 * 650 ) continue;
                if ( vectordot( fwd, vectornormalize( ti_pt - eye ) ) > 0.35 &&
                     sighttracepassed( eye, ti_pt, false, self ) )
                {
                    flags += 8;
                    if ( !isdefined( vis_e ) && d2 <= 420 * 420 ) flags += 16;
                    break;
                }
            }
        }

        turrets = getentarray( "misc_turret", "classname" );
        for ( i = 0; i < turrets.size; i++ )
        {
            t = turrets[ i ];
            if ( !isdefined( t ) || !isdefined( t.origin ) || isdefined( t.carriedby ) ) continue;
            if ( isdefined( t.owner ) && t.owner == self ) continue;
            if ( tb && isdefined( t.team ) && isdefined( self.team ) && t.team == self.team ) continue;
            tpt = t.origin + ( 0, 0, 28 );
            if ( distancesquared( self.origin, tpt ) > 1200 * 1200 ) continue;
            if ( sighttracepassed( eye, tpt, false, self ) )
            {
                flags += 64;
                break;
            }
        }
    }

    if ( isalive( self ) && isdefined( level.mines ) )
    {
        mkeys = getarraykeys( level.mines );
        for ( i = 0; i < mkeys.size; i++ )
        {
            m = level.mines[ mkeys[ i ] ];
            if ( !isdefined( m ) || !isdefined( m.origin ) ) continue;
            if ( isdefined( m.disabled ) && m.disabled ) continue;
            if ( !isdefined( m.owner ) || m.owner != self ) continue;
            if ( !isdefined( m.weaponname ) ) continue;
            wn = m.weaponname;
            if ( wn == "claymore_mp" || wn == "claymore" || wn == "bouncingbetty_mp" || wn == "bouncingbetty" )
            {
                flags += 256;
                break;
            }
        }
    }

    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 418 /* brain_mode_ctx_v1 */, self getentitynumber(),
        gun_tier, gun_wclass, oic_lives, oic_ammo, flags );
}

// An enemy's aircraft: another team's, or in a free-for-all anyone else's
brain_air_enemy( team, owner )
{
    if ( isdefined( level.teambased ) && level.teambased ) return isdefined( team ) && team != self.team;
    return !isdefined( owner ) || owner != self;
}

brain_air_target_pos()
{
    tb = isdefined( level.teambased ) && level.teambased;
    if ( isdefined( level.chopper ) && isdefined( level.chopper.origin ) && ( !tb || !isdefined( level.chopper.team ) || level.chopper.team != self.team ) )
        return level.chopper.origin;
    if ( isdefined( level.littlebird ) && isdefined( level.littlebird.origin ) && ( !tb || !isdefined( level.littlebird.team ) || level.littlebird.team != self.team ) )
        return level.littlebird.origin;
    // level.ac130 is the rig that the plane circles, and the plane is there, hidden, for the whole match. Only its
    // player shows that an AC-130 is up.
    if ( isdefined( level.ac130player ) && isdefined( level.ac130 ) && isdefined( level.ac130.planemodel ) &&
         self brain_air_enemy( level.ac130player.team, level.ac130player ) )
        return level.ac130.planemodel.origin;
    if ( isdefined( level.remote_mortar ) && self brain_air_enemy( level.remote_mortar.team, level.remote_mortar.owner ) )
        return level.remote_mortar.origin;
    return undefined;
}

brain_bomb_interact_trigger()
{
    if ( !isdefined( level.gametype ) || !isdefined( self.team ) ) return undefined;
    gt = level.gametype;
    if ( gt == "sd" )
    {
        if ( isdefined( level.bombplanted ) && level.bombplanted &&
             !( isdefined( level.bombdefused ) && level.bombdefused ) &&
             !( isdefined( level.bombexploded ) && level.bombexploded ) )
        {
            facts = sddef_facts();
            if ( isdefined( facts ) && isdefined( facts.native_trigger ) &&
                 self.team == facts.defenders && self istouching( facts.native_trigger ) )
            {
                r = spawnstruct(); r.trig = facts.native_trigger; r.site = facts.site; r.is_plant = false;
                return r;
            }
            return undefined;
        }
        if ( !isdefined( level.bombzones ) ) return undefined;
        keys = getarraykeys( level.bombzones );
        for ( i = 0; i < keys.size; i++ )
        {
            site = level.bombzones[ keys[ i ] ];
            if ( !isdefined( site ) || !isdefined( site.trigger ) ) continue;
            if ( !self istouching( site.trigger ) ) continue;
            if ( !site maps\mp\gametypes\_gameobjects::caninteractwith( self.team ) ) continue;
            if ( isdefined( site.keyobject ) && ( !isdefined( self.carryobject ) || self.carryobject != site.keyobject ) ) continue;
            r = spawnstruct(); r.trig = site.trigger; r.site = site; r.is_plant = true;
            return r;
        }
        return undefined;
    }

    if ( gt == "sab" && isdefined( level.bombzones ) )
    {
        pl = isdefined( level.bombplanted ) && level.bombplanted && !( isdefined( level.bombexploded ) && level.bombexploded );
        keys = getarraykeys( level.bombzones );
        for ( i = 0; i < keys.size; i++ )
        {
            site = level.bombzones[ keys[ i ] ];
            if ( !isdefined( site ) || !isdefined( site.trigger ) ) continue;
            if ( !self istouching( site.trigger ) ) continue;
            if ( !site maps\mp\gametypes\_gameobjects::caninteractwith( self.team ) ) continue;
            if ( !pl && isdefined( site.keyobject ) && ( !isdefined( self.carryobject ) || self.carryobject != site.keyobject ) ) continue;
            r = spawnstruct(); r.trig = site.trigger; r.site = site; r.is_plant = !pl;
            return r;
        }
        return undefined;
    }

    if ( gt == "dd" && isdefined( level.bombzones ) )
    {
        keys = getarraykeys( level.bombzones );
        for ( i = 0; i < keys.size; i++ )
        {
            site = level.bombzones[ keys[ i ] ];
            if ( !isdefined( site ) || !isdefined( site.trigger ) ) continue;
            if ( !isdefined( site.visibleteam ) || site.visibleteam == "none" ) continue;
            if ( isdefined( site.bombplanted ) && site.bombplanted )
            {
                if ( self istouching( site.trigger ) &&
                     site maps\mp\gametypes\_gameobjects::caninteractwith( self.team ) )
                {
                    r = spawnstruct(); r.trig = site.trigger; r.site = site; r.is_plant = false;
                    return r;
                }
            }
            else if ( self istouching( site.trigger ) &&
                      site maps\mp\gametypes\_gameobjects::caninteractwith( self.team ) &&
                      isdefined( self.isbombcarrier ) && self.isbombcarrier )
            {
                r = spawnstruct(); r.trig = site.trigger; r.site = site; r.is_plant = true;
                return r;
            }
        }
        return undefined;
    }

    return undefined;
}

brain_bomb_mate_busy( site, trig )
{
    if ( isdefined( site ) && isdefined( site.inuse ) && site.inuse &&
         ( !isdefined( self.claimtrigger ) || !isdefined( trig ) || self.claimtrigger != trig ) )
        return true;
    if ( !isdefined( level.players ) || !isdefined( self.team ) ) return false;
    dd_mode = isdefined( level.gametype ) && level.gametype == "dd";
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( !isdefined( p ) || p == self || !isalive( p ) || !isdefined( p.team ) || p.team != self.team ) continue;
        p_busy = p isDefusing() || p isPlanting() ||
            ( isdefined( p.isdefusing ) && p.isdefusing ) ||
            ( isdefined( p.isplanting ) && p.isplanting ) ||
            ( isdefined( trig ) && isdefined( p.claimtrigger ) && p.claimtrigger == trig );
        if ( !p_busy ) continue;
        if ( !dd_mode || !isdefined( trig ) || p istouching( trig ) ||
             ( isdefined( p.claimtrigger ) && p.claimtrigger == trig ) )
            return true;
    }
    return false;
}

brain_action_clear()
{
    if ( !isdefined( self.bot_brain_act ) ) return;
    a = self.bot_brain_act;
    if ( isdefined( a.held_key ) )
    {
        if ( a.held_key == "activate" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-activate" );
        else if ( a.held_key == "frag" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-frag" );
        else if ( a.held_key == "smoke" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-smoke" );
        else if ( a.held_key == "ads" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" );
        else if ( a.held_key == "fire" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" );
        else if ( a.held_key == "melee" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-melee" );
        else if ( a.held_key == "gocrouch" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-gocrouch" );
        else if ( a.held_key == "goprone" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-goprone" );
        else if ( a.held_key == "reload" ) self maps\mp\bots\_bot_engine::engine_brain_key( "-reload" );
    }
    if ( isdefined( a.held_ads ) && a.held_ads ) self maps\mp\bots\_bot_engine::engine_brain_key( "-ads" );
    was_place_mine = isdefined( a.kind ) && a.kind == 3;
    self brain_sky_gun_back( a );
    self.bot_brain_act = undefined;
    if ( was_place_mine && isalive( self ) )
        self brain_push_equip();
}

/* Anti-air launcher logic (bots_sky_guns 1 or 2).
   It replaces action 5's timer. One try goes for the aircraft the DLL named in target_ent (-1 falls back to the nearest
   enemy aircraft from modes_sky_list()), and fire is pressed only while stingerstage is 2 AND stingertarget is that
   aircraft. An earlier press starts the Stinger's 1.059 s fire timer and sends no rocket. A try ends when the rocket has
   left, the aircraft is gone, an enemy is in view, the bot is hurt (except an aircraft hit on a Bold bot with health >= 40),
   or 5 s pass without a full lock. However it ends, the bot gets its gun back. Never the Javelin. */
brain_sky_on()
{
    return maps\mp\bots\_bot_modes::modes_fix_launcher();
}

// Mirrors botsky::hit_by() in botnav_sky.hpp so a Bold bot ignores hits from aircraft (plan 3.5, Step 4).
brain_sky_is_air_weapon( w )
{
    if ( !isdefined( w ) ) return false;
    switch ( w )
    {
        case "cobra_20mm_mp":
        case "harrier_ffar_mp":
        case "harrier_FFAR_mp":
        case "pavelow_minigun_mp":
        case "osprey_minigun_mp":
        case "osprey_player_minigun_mp":
        case "littlebird_guard_minigun_mp":
        case "ac130_25mm_mp":
        case "ac130_40mm_mp":
        case "ac130_105mm_mp":
        case "remote_mortar_missile_mp":
            return true;
    }
    return false;
}

brain_push_sky_bot()
{
    if ( !( self brain_sky_on() || maps\mp\bots\_bot_modes::modes_sky_shadow_on() ) || !self body_brain_on() || !isplayer( self ) ) return;
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
    la = self brain_sky_launcher();
    can_lock = 0;
    loaded = 0;
    spare = 0;
    if ( isdefined( la ) )
    {
        can_lock = 1;
        clip = self getweaponammoclip( la );
        if ( clip > 0 ) loaded = 1;
        spare = self getammocount( la ) - clip;
        if ( spare < 0 ) spare = 0;
    }
    sp = 0;
    if ( isdefined( self.spawnperk ) && self.spawnperk ) sp = 1;
    busy = 0;
    if ( self isPlanting() || ( isdefined( self.isplanting ) && self.isplanting ) ) busy += 1;
    if ( self isDefusing() || ( isdefined( self.isdefusing ) && self.isdefusing ) ) busy += 2;
    if ( self inLastStand() ) busy += 4;
    if ( self maps\mp\_utility::isusingremote() ) busy += 8;
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 408 /* brain_sky_bot_v1 */, self getentitynumber(), loaded, spare, can_lock, sp, busy );
}

brain_sky_launcher()
{
    if ( self getammocount( "stinger_mp" ) > 0 ) return "stinger_mp";
    if ( self getammocount( "iw5_smaw_mp" ) > 0 ) return "iw5_smaw_mp";
    return undefined;
}

// Target aircraft named by target_ent (>= 0), or fallback to the nearest enemy aircraft (-1 from an older DLL).
brain_sky_target( want_ent )
{
    best = undefined;
    best_d = 0;
    list = maps\mp\bots\_bot_modes::modes_sky_list();
    if ( isdefined( want_ent ) && want_ent >= 0 )
    {
        for ( i = 0; i < list.size; i++ )
        {
            s = list[ i ];
            if ( !maps\mp\bots\_bot_modes::modes_sky_enemy( s, self ) ) continue;
            if ( isdefined( s.ent ) && s.ent getentitynumber() == want_ent ) return s;
        }
    }
    for ( i = 0; i < list.size; i++ )
    {
        s = list[ i ];
        if ( !maps\mp\bots\_bot_modes::modes_sky_enemy( s, self ) ) continue;
        d = distancesquared( self.origin, s.pos );
        if ( isdefined( best ) && d >= best_d ) continue;
        best = s; best_d = d;
    }
    return best;
}

// True when any enemy heavy aircraft is currently tracked in modes_sky_list() (always preempts UAV shots).
brain_uav_heavy_up()
{
    list = maps\mp\bots\_bot_modes::modes_sky_list();
    for ( i = 0; i < list.size; i++ )
    {
        if ( maps\mp\bots\_bot_modes::modes_sky_enemy( list[ i ], self ) ) return true;
    }
    return false;
}

// Scans stock level.uavmodels for an enemy UAV/CUAV with clear sky LOS (ignoring the UAV's own mesh like _stinger.gsc).
brain_uav_find_enemy()
{
    if ( !isdefined( level.uavmodels ) ) return undefined;
    tb = isdefined( level.teambased ) && level.teambased;
    eye = self geteye();
    best = undefined;
    best_d = 0;
    if ( tb )
    {
        if ( !isdefined( level.otherteam ) || !isdefined( self.team ) || !isdefined( level.otherteam[ self.team ] ) )
            return undefined;
        other = level.otherteam[ self.team ];
        if ( !isdefined( level.uavmodels[ other ] ) ) return undefined;
        arr = level.uavmodels[ other ];
        keys = getarraykeys( arr );
        for ( i = 0; i < keys.size; i++ )
        {
            u = arr[ keys[ i ] ];
            if ( !isdefined( u ) || !isdefined( u.origin ) ) continue;
            if ( !sighttracepassed( eye, u.origin, false, u ) ) continue;
            d = distancesquared( eye, u.origin );
            if ( !isdefined( best ) || d < best_d ) { best = u; best_d = d; }
        }
    }
    else
    {
        keys = getarraykeys( level.uavmodels );
        for ( i = 0; i < keys.size; i++ )
        {
            u = level.uavmodels[ keys[ i ] ];
            if ( !isdefined( u ) || !isdefined( u.origin ) ) continue;
            if ( isdefined( u.owner ) && u.owner == self ) continue;
            if ( !sighttracepassed( eye, u.origin, false, u ) ) continue;
            d = distancesquared( eye, u.origin );
            if ( !isdefined( best ) || d < best_d ) { best = u; best_d = d; }
        }
    }
    if ( !isdefined( best ) ) return undefined;
    s = spawnstruct();
    s.kind = "uav";
    s.ent = best;
    s.pos = best.origin;
    return s;
}

// Opportunistic Stinger vs enemy UAV/CUAV (bots_sky_uav >= 1, OFF by default):
// Keeps UAVs out of modes_sky_list()/modes_air_threat(); Stinger-only, idle outdoors, max 1 shooter/team.
brain_sky_uav_try( now )
{
    if ( getdvarint( "bots_sky_uav" ) < 1 ) return undefined;
    if ( !self hasweapon( "stinger_mp" ) || self getammocount( "stinger_mp" ) <= 0 ) return undefined;
    if ( self brain_sky_sighted() || self.health < 60 || !self isonground() || self isonladder() ) return undefined;
    if ( isdefined( self.bot_sky_last_hit_t ) && now - self.bot_sky_last_hit_t < 3000 ) return undefined;
    if ( self isPlanting() || self isDefusing() || ( isdefined( self.iscarrying ) && self.iscarrying ) ) return undefined;
    if ( isdefined( self.bot_uav_cd ) && now < self.bot_uav_cd ) return undefined;
    if ( self brain_uav_heavy_up() ) return undefined;

    tb = isdefined( level.teambased ) && level.teambased;
    if ( tb && isdefined( level.bots ) )
    {
        for ( i = 0; i < level.bots.size; i++ )
        {
            b = level.bots[ i ];
            if ( !isdefined( b ) || b == self || !isalive( b ) ) continue;
            if ( !isdefined( b.team ) || !isdefined( self.team ) || b.team != self.team ) continue;
            if ( isdefined( b.bot_brain_act ) && isdefined( b.bot_brain_act.sky_uav ) && b.bot_brain_act.sky_uav )
                return undefined;
        }
    }

    s = self brain_uav_find_enemy();
    if ( !isdefined( s ) ) return undefined;

    self.bot_uav_cd = now + randomintrange( 8000, 10001 );
    if ( self maps\mp\bots\_bot_personality::BotPersonality() == "bot" ) return undefined;
    if ( randomint( 100 ) >= 30 ) return undefined;

    a = spawnstruct(); a.kind = 5; a.t0 = now; a.stage = 0; a.item = "stinger_mp";
    a.ret_w = self brain_sky_gun( "stinger_mp" ); a.aim_pt = s.pos;
    a.sky = true; a.sky_uav = true; a.sky_kind = "uav"; a.sky_ent = s.ent;
    a.sky_t = now; a.hp0 = self.health;
    self switchtoweapon( "stinger_mp" );
    return a;
}

// This try's aircraft in the newest list, or undefined if it is gone or no longer an enemy's.
brain_sky_find( a )
{
    if ( !isdefined( a.sky_ent ) ) return undefined;
    if ( isdefined( a.sky_uav ) && a.sky_uav )
    {
        if ( self brain_uav_heavy_up() ) return undefined;
        if ( !isdefined( a.sky_ent.origin ) || !isdefined( level.uavmodels ) ) return undefined;
        found = false;
        tb = isdefined( level.teambased ) && level.teambased;
        if ( tb )
        {
            if ( isdefined( level.otherteam ) && isdefined( self.team ) && isdefined( level.otherteam[ self.team ] ) )
            {
                other = level.otherteam[ self.team ];
                if ( isdefined( level.uavmodels[ other ] ) )
                {
                    arr = level.uavmodels[ other ];
                    keys = getarraykeys( arr );
                    for ( i = 0; i < keys.size; i++ )
                    {
                        if ( isdefined( arr[ keys[ i ] ] ) && arr[ keys[ i ] ] == a.sky_ent ) { found = true; break; }
                    }
                }
            }
        }
        else
        {
            keys = getarraykeys( level.uavmodels );
            for ( i = 0; i < keys.size; i++ )
            {
                u = level.uavmodels[ keys[ i ] ];
                if ( isdefined( u ) && u == a.sky_ent && !( isdefined( u.owner ) && u.owner == self ) ) { found = true; break; }
            }
        }
        if ( !found ) return undefined;
        s = spawnstruct(); s.kind = "uav"; s.ent = a.sky_ent; s.pos = a.sky_ent.origin;
        return s;
    }
    list = maps\mp\bots\_bot_modes::modes_sky_list();
    for ( i = 0; i < list.size; i++ )
    {
        s = list[ i ];
        if ( s.kind != a.sky_kind || !maps\mp\bots\_bot_modes::modes_sky_same( s.ent, a.sky_ent ) ) continue;
        if ( !maps\mp\bots\_bot_modes::modes_sky_enemy( s, self ) ) return undefined;
        return s;
    }
    return undefined;
}

// The gun to go back to: the one in hand, or else a main gun with ammo.
brain_sky_gun( la )
{
    curw = self getcurrentweapon();
    prims = self getweaponslistprimaries();
    other = undefined;
    for ( i = 0; i < prims.size; i++ )
    {
        w = prims[ i ];
        if ( w == la || brain_gun_class( w ) == "weapon_projectile" ) continue;
        if ( w == curw ) return w;
        if ( !isdefined( other ) && self getammocount( w ) > 0 ) other = w;
    }
    return other;
}

// The body had an enemy in view at its last step.
brain_sky_sighted()
{
    return isdefined( self.bot_body ) && self.bot_body.size >= 9 && self.bot_body[ 8 ];
}

brain_sky_start( now, want_ent, group )
{
    la = self brain_sky_launcher();
    s = self brain_sky_target( want_ent );
    if ( !isdefined( la ) || !isdefined( s ) || self brain_sky_sighted() ) return;
    grp = 1;
    if ( isdefined( want_ent ) && want_ent >= 0 && isdefined( group ) && ( group == 0 || group == 1 || group == 2 ) )
        grp = group;
    a = spawnstruct(); a.kind = 5; a.t0 = now; a.stage = 0; a.item = la; a.ret_w = self brain_sky_gun( la ); a.aim_pt = s.pos;
    a.sky = true; a.sky_kind = s.kind; a.sky_ent = s.ent; a.sky_group = grp; a.sky_t = now; a.hp0 = self.health;
    self switchtoweapon( la );
    self.bot_brain_act = a;
}

brain_sky_step( a, now )
{
    s = self brain_sky_find( a );
    hurt_stop = false;
    if ( self.health < a.hp0 )
    {
        bold_air = isdefined( a.sky_group ) && a.sky_group == 0 && self.health >= 40 &&
            isdefined( self.bot_sky_last_hit_t ) && now - self.bot_sky_last_hit_t <= 200 &&
            brain_sky_is_air_weapon( self.bot_sky_last_hit_w );
        if ( !bold_air ) hurt_stop = true;
    }
    if ( !isdefined( s ) || self brain_sky_sighted() || hurt_stop || self getammocount( a.item ) <= 0 )
    {
        self brain_action_clear();
        return;
    }
    a.hp0 = self.health;
    a.aim_pt = s.pos;
    up = self getcurrentweapon() == a.item && !self isswitchingweapon();

    if ( a.stage == 0 && up )
    {
        self maps\mp\bots\_bot_engine::engine_brain_key( "+ads" ); a.held_ads = true;
        a.stage = 1; a.sky_t = now;
    }

    if ( a.stage == 1 && up )
    {
        if ( self getweaponammoclip( a.item ) > 0 ) a.sky_loaded = true;
        else if ( isdefined( a.sky_loaded ) )
        {
            self brain_action_clear();      // the rocket has left
            return;
        }
        else a.sky_t = now;                 // it is still reloading
    }

    locked = up && isdefined( self.stingerstage ) && self.stingerstage == 2 &&
        isdefined( self.stingertarget ) && self.stingertarget == s.ent;
    if ( locked ) a.sky_t = now;

    if ( isdefined( a.held_key ) )
    {
        // Let go at once when the lock is lost, and after 1.2 s without a rocket, to press again.
        if ( !locked || now - a.t2 >= 1200 )
        {
            self maps\mp\bots\_bot_engine::engine_brain_key( "-fire" ); a.held_key = undefined;
        }
    }
    else if ( locked )
    {
        self maps\mp\bots\_bot_engine::engine_brain_key( "+fire" ); a.held_key = "fire";
        a.t2 = now;
    }

    if ( now - a.sky_t > 5000 || now - a.t0 > 12000 ) self brain_action_clear();
}

// However a try ends, the bot gets its gun back.
brain_sky_gun_back( a )
{
    if ( !isdefined( a.sky ) || !isdefined( a.ret_w ) || !isalive( self ) ) return;
    if ( self maps\mp\_utility::isusingremote() || self inLastStand() || !self hasweapon( a.ret_w ) ) return;
    if ( self getcurrentweapon() != a.ret_w ) self switchtoweapon( a.ret_w );
}

/* ============================================================================
   Non-Streak Equipment Placement & Own C4 Detonation
   Infected Kit (Throwing Knife + TI + Melee-Rush Posture)
   ============================================================================ */

bot_is_infected_rusher()
{
    return isdefined( level.gametype ) && level.gametype == "infect" &&
           isdefined( self.team ) && self.team == "axis" &&
           !( isdefined( self.isinitialinfected ) && self.isinitialinfected );
}

equip_is_enemy_player( p )
{
    if ( !isdefined( p ) || p == self || !isalive( p ) ) return false;
    if ( isdefined( p.sessionstate ) && p.sessionstate != "playing" ) return false;
    if ( isdefined( level.teambased ) && level.teambased )
        return isdefined( p.team ) && isdefined( self.team ) && p.team != self.team;
    return true;
}

equip_near_objective( pos, rad )
{
    r2 = rad * rad;
    if ( isdefined( level.flags ) )
    {
        for ( i = 0; i < level.flags.size; i++ )
        {
            f = level.flags[ i ];
            if ( isdefined( f ) && isdefined( f.origin ) && distancesquared( pos, f.origin ) <= r2 ) return true;
        }
    }
    if ( isdefined( level.bombzones ) )
    {
        for ( i = 0; i < level.bombzones.size; i++ )
        {
            bz = level.bombzones[ i ];
            if ( isdefined( bz ) && isdefined( bz.curorigin ) && distancesquared( pos, bz.curorigin ) <= r2 ) return true;
        }
    }
    if ( isdefined( level.radioobject ) && isdefined( level.radioobject.curorigin ) &&
         distancesquared( pos, level.radioobject.curorigin ) <= r2 )
        return true;
    if ( isdefined( level.grnd_zone ) && isdefined( level.grnd_zone.origin ) &&
         distancesquared( pos, level.grnd_zone.origin ) <= r2 )
        return true;
    if ( isdefined( level.sabbomb ) && isdefined( level.sabbomb.curorigin ) &&
         distancesquared( pos, level.sabbomb.curorigin ) <= r2 )
        return true;
    return false;
}

equip_ti_allowed()
{
    if ( isdefined( level.gametype ) && level.gametype == "sd" ) return false;
    if ( isdefined( level.numlives ) && level.numlives == 1 ) return false;
    if ( isdefined( level.gametype ) && level.gametype == "infect" &&
         !( isdefined( level.infect_chosefirstinfected ) && level.infect_chosefirstinfected ) )
        return false;
    if ( isdefined( self.setspawnpoint ) && !( isdefined( self.setspawnpoint.notti ) && self.setspawnpoint.notti ) )
        return false;
    if ( !self isonground() || !canspawn( self.origin ) || self maps\mp\_utility::touchingbadtrigger() )
        return false;
    return true;
}

equip_ground_below_ok()
{
    tr = bullettrace( self.origin, self.origin - ( 0, 0, 40 ), false, self );
    return tr[ "fraction" ] < 1.0;
}

equip_friendly_trophy_near( rad )
{
    if ( !isdefined( level.players ) ) return false;
    r2 = rad * rad;
    tb = isdefined( level.teambased ) && level.teambased;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( !isdefined( p ) || !isdefined( p.trophyarray ) ) continue;
        if ( p != self && ( !tb || !isdefined( p.team ) || p.team != self.team ) ) continue;
        for ( j = 0; j < p.trophyarray.size; j++ )
        {
            tr = p.trophyarray[ j ];
            if ( isdefined( tr ) && isdefined( tr.origin ) && distancesquared( self.origin, tr.origin ) <= r2 )
                return true;
        }
    }
    return false;
}

/* Detonate own placed or freshly-thrown combat C4 when an enemy enters blast range with a fair cue.
   Stock _weapons.gsc:1680 listens for self notify("alt_detonate") whenever current weapon != "c4_mp",
   detonating every c4 in self.c4array that stock watchC4Usage has marked c4.activated = true.
   Decoupled from bots_play_nade: gated on bots_mine_tempo > 0 and !utility_mode_disabled(). */
equip_c4_detonate_step( now )
{
    if ( ( getdvar( "bots_mine_tempo" ) != "" && getdvarint( "bots_mine_tempo" ) <= 0 ) || utility_mode_disabled() ) return false;
    if ( !isdefined( self.c4array ) || !self.c4array.size ) return false;
    if ( isdefined( self.bot_c4_chk_t ) && now < self.bot_c4_chk_t ) return false;

    // Poll at 100 ms cadence whenever any own C4 is < 3.0 s old (fresh combat C4), else 250 ms idle.
    has_fresh = false;
    for ( i = 0; i < self.c4array.size; i++ )
    {
        c4f = self.c4array[ i ];
        if ( !isdefined( c4f ) ) continue;
        if ( !isdefined( c4f.bot_c4_t0 ) ) c4f.bot_c4_t0 = now;
        if ( now - c4f.bot_c4_t0 < 3000 ) has_fresh = true;
    }
    if ( has_fresh ) self.bot_c4_chk_t = now + 100;
    else self.bot_c4_chk_t = now + 250;

    if ( self getcurrentweapon() == "c4_mp" ) return false;
    if ( !isdefined( level.players ) ) return false;

    ff_on = isdefined( level.teambased ) && level.teambased && isdefined( level.friendlyfire ) && level.friendlyfire != 0;
    is_hc = ( isdefined( level.hardcoremode ) && level.hardcoremode ) || getdvarint( "g_hardcore" ) == 1;
    has_blast = self maps\mp\_utility::_hasperk( "_specialty_blastshield" ) ||
                self maps\mp\_utility::_hasperk( "specialty_blastshield" );
    eye = self geteye();
    sighted = self brain_sky_sighted();
    c4_delay_trap = 0;
    c4_delay_combat = 0;
    if ( getdvarint( "bots_skill_sheet" ) >= 1 )
    {
        prof = self maps\mp\bots\_bot_difficulty::diff_profile();
        if ( prof.unfair_override )
        {
            c4_delay_trap = 100;
            c4_delay_combat = 100;
        }
        else
        {
            c4_delay_trap = int( maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.reflexes, 750.0, 350.0, 180.0 ), 150.0, 800.0 ) + 0.5 );
            c4_delay_combat = int( maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.reflexes, 400.0, 240.0, 150.0 ), 150.0, 400.0 ) + 0.5 );
        }
    }

    for ( i = 0; i < self.c4array.size; i++ )
    {
        c4 = self.c4array[ i ];
        if ( !isdefined( c4 ) || !isdefined( c4.origin ) ) continue;
        if ( isdefined( c4.disabled ) && c4.disabled ) continue;

        // Verified against stock MW3 _weapons.gsc:1680-1706 & 1813-1819: watchc4altdetonation() calls
        // waitanddetonate(0.1) -> waittillenabled() -> detonate() WITHOUT requiring c4.activated (missile_stuck).
        // Allow fresh combat C4 (< 3 s old, >= 150 ms in flight) to airburst cleanly; require c4.activated for older traps.
        c4_age = 3000;
        if ( isdefined( c4.bot_c4_t0 ) ) c4_age = now - c4.bot_c4_t0;
        is_combat_c4 = ( c4_age < 3000 );
        is_act = ( isdefined( c4.activated ) && c4.activated );
        if ( !is_act && !( is_combat_c4 && c4_age >= 150 ) ) continue;

        if ( !self equip_c4_one_safe( c4, eye, ff_on, has_blast, is_hc ) ) continue;

        c4_delay = c4_delay_trap;
        if ( is_combat_c4 ) c4_delay = c4_delay_combat;

        near_obj = equip_near_objective( c4.origin, 260 );
        for ( j = 0; j < level.players.size; j++ )
        {
            e = level.players[ j ];
            if ( !self equip_is_enemy_player( e ) ) continue;
            if ( distancesquared( e.origin, c4.origin ) > 210 * 210 ) continue;
            if ( !bullettracepassed( c4.origin + ( 0, 0, 8 ), e.origin + ( 0, 0, 32 ), false, c4 ) ) continue;

            // Fair awareness gate (zero telepathy): direct sight, guarding objective, fresh combat throw, or audible/close combat.
            aware = near_obj || is_combat_c4;
            if ( !aware && distancesquared( eye, e geteye() ) <= 900 * 900 &&
                 bullettracepassed( eye, e geteye(), false, self ) )
                aware = true;
            if ( !aware && distancesquared( self.origin, e.origin ) <= 620 * 620 &&
                 ( sighted || lengthsquared( e getvelocity() ) > 140 * 140 ) )
                aware = true;

            if ( aware )
            {
                // alt_detonate blows EVERY armed own C4 simultaneously: verify ALL own C4s pass self & ally safety.
                if ( !self equip_c4_all_safe( eye, ff_on, has_blast, is_hc ) )
                    return false;
                if ( c4_delay > 0 )
                {
                    if ( !isdefined( c4.bot_det_seen_t ) || now - c4.bot_det_seen_t > 2000 )
                    {
                        c4.bot_det_seen_t = now;
                        return false;
                    }
                    if ( now - c4.bot_det_seen_t < c4_delay )
                        return false;
                }
                self notify( "alt_detonate" );
                self.bot_c4_chk_t = now + 400;
                return true;
            }
        }
    }
    return false;
}

equip_c4_one_safe( c4, eye, ff_on, has_blast, is_hc )
{
    // Self-blast safety:
    //   - Core: >= 245 u open LOS; allow 185..245 u ONLY with Blast Shield or solid world occlusion.
    //   - Hardcore: strictly >= 280 u open LOS (NO 185 u open-LOS Blast Shield drop in Hardcore!).
    d2_self = distancesquared( self.origin, c4.origin );
    if ( d2_self < 185 * 185 ) return false;
    if ( is_hc )
    {
        if ( d2_self < 280 * 280 && bullettracepassed( eye, c4.origin + ( 0, 0, 8 ), false, c4 ) )
            return false;
    }
    else if ( d2_self < 245 * 245 )
    {
        if ( !has_blast && bullettracepassed( eye, c4.origin + ( 0, 0, 8 ), false, c4 ) )
            return false;
    }

    if ( ff_on )
    {
        ally_r2 = 245 * 245;
        if ( is_hc ) ally_r2 = 280 * 280;
        for ( m = 0; m < level.players.size; m++ )
        {
            mp = level.players[ m ];
            if ( !isdefined( mp ) || mp == self || !isalive( mp ) ) continue;
            if ( isdefined( mp.team ) && mp.team == self.team && distancesquared( mp.origin, c4.origin ) <= ally_r2 )
                return false;
        }
    }
    return true;
}

equip_c4_all_safe( eye, ff_on, has_blast, is_hc )
{
    if ( !isdefined( self.c4array ) ) return true;
    for ( k = 0; k < self.c4array.size; k++ )
    {
        c = self.c4array[ k ];
        if ( !isdefined( c ) || !isdefined( c.origin ) ) continue;
        if ( isdefined( c.disabled ) && c.disabled ) continue;
        if ( !self equip_c4_one_safe( c, eye, ff_on, has_blast, is_hc ) )
            return false;
    }
    return true;
}

// Tactical Utility v2.0 Sec 6: hard-OFF utility gate for Gun Game (gun) and One in the Chamber (oic).
utility_mode_disabled()
{
    return isdefined( level.gametype ) && ( level.gametype == "gun" || level.gametype == "oic" );
}

/* Proactive placement of Tactical Insertion, Trophy System, Portable Radar, Scrambler, and C4. */
equip_deploy_start( now )
{
    if ( !getdvarint( "bots_play_nade" ) || utility_mode_disabled() ) return undefined;
    // Tactical Utility v2.0 Play 2 (Sec 3): suppress blind 8-14 s GSC deployable timers when bots_tactical_utility == 1
    // so all deployables are Brain-directed (keep OFF path 100% untouched).
    if ( getdvarint( "bots_tactical_utility" ) >= 1 ) return undefined;
    if ( isdefined( self.bot_eq_cd ) && now < self.bot_eq_cd ) return undefined;
    if ( self brain_sky_sighted() || !self isonground() ) return undefined;
    if ( ( isdefined( self.iscarrying ) && self.iscarrying ) || self isPlanting() || self isDefusing() ) return undefined;

    // Difficulty v3.2 Sec 5.1 #9: scale proactive equipment deploy rate via curve3(game_sense) when bots_skill_sheet >= 1.
    if ( getdvarint( "bots_skill_sheet" ) >= 1 )
    {
        prof = self maps\mp\bots\_bot_difficulty::diff_profile();
        dep_rate = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( prof.game_sense, 0.10, 0.55, 0.95 ), 0.05, 1.0 );
        if ( randomfloat( 1.0 ) >= dep_rate )
        {
            self.bot_eq_cd = now + 4000;
            return undefined;
        }
    }

    alive_ms = 0;
    if ( isdefined( self.bot_spawn_t ) ) alive_ms = now - self.bot_spawn_t;
    moved2 = 0;
    if ( isdefined( self.bot_spawn_origin ) ) moved2 = distancesquared( self.origin, self.bot_spawn_origin );
    is_inf = self bot_is_infected_rusher();

    item = undefined;
    use_key = "smoke";

    // 1. Tactical Insertion (flare_mp, +smoke): drop once out of spawn (faster for Infected rushers).
    // Retire blind Infected TI timer when bots_mode_strategy == 1 (native mode strategy places TI tactically).
    if ( self hasweapon( "flare_mp" ) && self getammocount( "flare_mp" ) > 0 && self equip_ti_allowed() )
    {
        if ( !( is_inf && getdvarint( "bots_mode_strategy" ) >= 1 ) )
        {
            ti_ready = ( is_inf && ( moved2 >= 260 * 260 || alive_ms >= 5000 ) ) ||
                       ( moved2 >= 420 * 420 || alive_ms >= 9000 );
            if ( ti_ready )
            {
                item = "flare_mp";
                use_key = "smoke";
            }
        }
    }

    // 2. Trophy System (trophy_mp, +smoke): drop near objectives or when holding cover on solid ground.
    if ( !isdefined( item ) && self hasweapon( "trophy_mp" ) && self getammocount( "trophy_mp" ) > 0 )
    {
        own_none = !isdefined( self.trophyarray ) || self.trophyarray.size == 0;
        if ( own_none && self equip_ground_below_ok() && !self equip_friendly_trophy_near( 280 ) )
        {
            near_obj = equip_near_objective( self.origin, 320 );
            slow_hold = lengthsquared( self getvelocity() ) < 120 * 120 && alive_ms >= 8000;
            if ( near_obj || slow_hold || alive_ms >= 14000 )
            {
                item = "trophy_mp";
                use_key = "smoke";
            }
        }
    }

    // 3. Portable Radar (portable_radar_mp, +smoke): drop once out in the field.
    if ( !isdefined( item ) && self hasweapon( "portable_radar_mp" ) && self getammocount( "portable_radar_mp" ) > 0 &&
         !isdefined( self.deployedportableradar ) )
    {
        if ( moved2 >= 320 * 320 || alive_ms >= 8000 )
        {
            item = "portable_radar_mp";
            use_key = "smoke";
        }
    }

    // 4. Scrambler (scrambler_mp, +smoke): drop on solid ground once out in the field.
    if ( !isdefined( item ) && self hasweapon( "scrambler_mp" ) && self getammocount( "scrambler_mp" ) > 0 &&
         !isdefined( self.deployedscrambler ) && self equip_ground_below_ok() )
    {
        if ( moved2 >= 320 * 320 || alive_ms >= 8000 )
        {
            item = "scrambler_mp";
            use_key = "smoke";
        }
    }

    // 5. C4 Trap (c4_mp, +frag): plant near objective or choke once active, then detonate via equip_c4_detonate_step.
    if ( !isdefined( item ) && self hasweapon( "c4_mp" ) && self getammocount( "c4_mp" ) > 0 )
    {
        no_c4 = !isdefined( self.c4array ) || self.c4array.size == 0;
        if ( no_c4 && ( equip_near_objective( self.origin, 260 ) || ( moved2 >= 380 * 380 && alive_ms >= 11000 ) ) )
        {
            item = "c4_mp";
            use_key = "frag";
        }
    }

    if ( !isdefined( item ) ) return undefined;

    yaw = self getplayerangles()[ 1 ];
    a = spawnstruct();
    a.kind = 12;
    a.t0 = now;
    a.stage = 0;
    a.item = item;
    a.use_key = use_key;
    a.hp0 = self.health;
    a.aim_pt = self geteye() + anglestoforward( ( 28, yaw, 0 ) ) * 96;
    return a;
}

equip_deploy_step( a, now )
{
    if ( self brain_sky_sighted() || self.health < a.hp0 )
    {
        self.bot_eq_cd = now + 2000;
        return true;
    }
    dt = now - a.t0;
    if ( a.stage == 0 && dt >= 150 )
    {
        self maps\mp\bots\_bot_engine::engine_brain_key( "+" + a.use_key );
        a.held_key = a.use_key;
        a.stage = 1;
        a.t1 = now;
    }
    else if ( a.stage == 1 && now - a.t1 >= 250 )
    {
        self.bot_eq_cd = now + 4500;
        return true;
    }
    else if ( dt > 1800 )
    {
        self.bot_eq_cd = now + 4000;
        return true;
    }
    return false;
}

/* Infected Kit: ballistic Throwing Knife aim & throw for Infected rushers and melee-only bots. */
equip_tknife_aim( e, base_pt )
{
    eye = self geteye();
    if ( !isdefined( base_pt ) ) base_pt = e.origin + ( 0, 0, 42 );
    d = distance( eye, base_pt );
    t = d / 1400.0;
    vel = e getvelocity();
    return base_pt + vel * ( t * 0.65 ) + ( 0, 0, 400.0 * t * t * 0.65 );
}

equip_tknife_start( now )
{
    if ( !getdvarint( "bots_play_nade" ) ) return undefined;
    if ( isdefined( self.bot_tk_cd ) && now < self.bot_tk_cd ) return undefined;
    if ( !self hasweapon( "throwingknife_mp" ) || self getammocount( "throwingknife_mp" ) <= 0 ) return undefined;
    if ( ( isdefined( self.iscarrying ) && self.iscarrying ) || self isPlanting() || self isDefusing() ) return undefined;

    curw = self getcurrentweapon();
    melee_only = ( curw == "none" || issubstr( curw, "riotshield" ) ||
                   ( self getweaponammoclip( curw ) <= 0 && self getweaponammostock( curw ) <= 0 ) );
    is_inf = self bot_is_infected_rusher();
    if ( !is_inf && !melee_only && self getweaponammoclip( curw ) > 2 ) return undefined;
    if ( !isdefined( level.players ) ) return undefined;

    eye = self geteye();
    ang = self getplayerangles();
    best_e = undefined;
    best_pt = undefined;
    best_d2 = 720 * 720;
    min_d2 = 115 * 115;

    for ( i = 0; i < level.players.size; i++ )
    {
        e = level.players[ i ];
        if ( !self equip_is_enemy_player( e ) ) continue;
        pt = e.origin + ( 0, 0, 42 );
        d2 = distancesquared( eye, pt );
        if ( d2 < min_d2 || d2 >= best_d2 ) continue;
        if ( getConeDot( pt, eye, ang ) < 0.60 ) continue;
        if ( !bullettracepassed( eye, pt, false, self ) )
        {
            pt = e geteye();
            if ( !isdefined( pt ) ) pt = e.origin + ( 0, 0, 58 );
            if ( getConeDot( pt, eye, ang ) < 0.60 || !bullettracepassed( eye, pt, false, self ) ) continue;
        }
        best_d2 = d2;
        best_e = e;
        best_pt = pt;
    }

    if ( !isdefined( best_e ) ) return undefined;

    a = spawnstruct();
    a.kind = 13;
    a.t0 = now;
    a.stage = 0;
    a.target_ent = best_e;
    a.aim_pt = self equip_tknife_aim( best_e, best_pt );
    return a;
}

equip_tknife_step( a, now )
{
    if ( !isdefined( a.target_ent ) || !self equip_is_enemy_player( a.target_ent ) )
    {
        self.bot_tk_cd = now + 800;
        return true;
    }
    eye = self geteye();
    pt = a.target_ent.origin + ( 0, 0, 42 );
    d2 = distancesquared( eye, pt );
    if ( a.stage == 0 )
    {
        if ( d2 < 95 * 95 || d2 > 820 * 820 )
        {
            self.bot_tk_cd = now + 500;
            return true;
        }
        if ( !bullettracepassed( eye, pt, false, self ) )
        {
            pt = a.target_ent geteye();
            if ( !isdefined( pt ) ) pt = a.target_ent.origin + ( 0, 0, 58 );
            if ( !bullettracepassed( eye, pt, false, self ) )
            {
                self.bot_tk_cd = now + 500;
                return true;
            }
        }
    }
    else if ( !bullettracepassed( eye, pt, false, self ) )
    {
        pt = a.target_ent geteye();
        if ( !isdefined( pt ) ) pt = a.target_ent.origin + ( 0, 0, 58 );
    }
    a.aim_pt = self equip_tknife_aim( a.target_ent, pt );
    dt = now - a.t0;
    dot = getConeDot( a.aim_pt, eye, self getplayerangles() );
    if ( a.stage == 0 && ( dot > 0.92 || dt >= 250 ) )
    {
        self maps\mp\bots\_bot_engine::engine_brain_key( "+frag" );
        a.held_key = "frag";
        a.stage = 1;
        a.t1 = now;
    }
    else if ( a.stage == 1 && now - a.t1 >= 200 )
    {
        self.bot_tk_cd = now + 1500;
        return true;
    }
    else if ( dt > 1200 )
    {
        self.bot_tk_cd = now + 1000;
        return true;
    }
    return false;
}

/* Infected Kit: melee-rush posture for Infected bots instead of passive gun-cover AI.
   Uses the script_goal_mode == 2 seam while no enemy is sighted (native melee_rush takes over on sight). */
infect_rush_goal( now )
{
    // Retire legacy GSC infect_rush_goal() cleanly when bots_mode_strategy == 1 (native mode playbook owns Infected routing).
    if ( getdvarint( "bots_mode_strategy" ) >= 1 ) return undefined;
    if ( !self bot_is_infected_rusher() ) return undefined;
    if ( self brain_sky_sighted() || !isdefined( level.players ) ) return undefined;

    if ( isdefined( self.bot_inf_goal ) && isdefined( self.bot_inf_t ) && now - self.bot_inf_t < 1500 &&
         distancesquared( self.origin, self.bot_inf_goal ) > 64 * 64 )
    {
        g = spawnstruct();
        g.pt = self.bot_inf_goal;
        g.rad = 48;
        g.kind = "infect_rush";
        return g;
    }

    best = undefined;
    best_d2 = 99999999;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( !self equip_is_enemy_player( p ) ) continue;
        d2 = distancesquared( self.origin, p.origin );
        if ( d2 < best_d2 )
        {
            best_d2 = d2;
            best = p;
        }
    }
    if ( !isdefined( best ) ) return undefined;

    pt = best.origin;
    final_surv = isdefined( level.infect_teamscores ) && isdefined( level.infect_teamscores[ "allies" ] ) &&
                 level.infect_teamscores[ "allies" ] == 1;
    if ( !final_surv && best_d2 > 800 * 800 )
    {
        // Slight area fuzz at long range so Infected swarm the holdout region rather than pixel-tracking.
        ox = ( ( self getentitynumber() * 73 + int( now / 3000 ) * 41 ) % 240 ) - 120;
        oy = ( ( self getentitynumber() * 37 + int( now / 3000 ) * 59 ) % 240 ) - 120;
        pt = ( pt[ 0 ] + ox, pt[ 1 ] + oy, pt[ 2 ] );
    }

    self.bot_inf_goal = pt;
    self.bot_inf_t = now;
    g = spawnstruct();
    g.pt = pt;
    g.rad = 48;
    g.kind = "infect_rush";
    return g;
}

/* Thin non-blocking effect sink for native brain actions (direct botaction("+activate") without _bot_frame). */
brain_action_step( life )
{
    if ( !self body_brain_on() || !isalive( self ) || self maps\mp\_utility::isusingremote() ||
         self isStunned() || self isArtShocked() || self inLastStand() )
    {
        self brain_action_clear();
        self.bot_ks_move = undefined;
        if ( self body_brain_on() && isalive( self ) && self inLastStand() )
            [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 406 /* brain_action_v1 */, self getentitynumber(), 1 );
        return;
    }

    now = gettime();
    if ( !isdefined( self.bot_spawn_life ) || self.bot_spawn_life != life )
    {
        self.bot_spawn_life = life;
        self.bot_spawn_origin = self.origin;
        self.bot_spawn_t = now;
        self.bot_inf_goal = undefined;
        self.bot_inf_t = undefined;
        self.bot_ol_last_tgt_pt = undefined;
        self.bot_ol_last_tgt_t = undefined;
        self.bot_ol_hurt_t = undefined;
        self.bot_ol_hp_prev = self.health;
        self.bot_ol_cd_until = undefined;
        self.bot_ol_predraw = undefined;
        self.bot_ol_predraw_contact = undefined;
        self.bot_ol_ammo0 = undefined;
        self.bot_ol_draw_t = undefined;
        self.bot_ub_cd_until = undefined;
        self.bot_ub_ammo0 = undefined;
    }

    // Check own placed C4 detonation continuously (even while moving/fighting).
    self equip_c4_detonate_step( now );

    // Highest-priority survival reflex — crouch-duck a triggered enemy Bouncing Betty immediately!
    cur_duck = isdefined( self.bot_brain_act ) && self.bot_brain_act.kind == 11 &&
               isdefined( self.bot_brain_act.mode ) && self.bot_brain_act.mode == "duck";
    if ( !cur_duck && ( !isdefined( self.bot_brain_act ) || self.bot_brain_act.kind != 4 ) )
    {
        duck = self maps\mp\bots\_bot_streaks::ks_pick_betty_duck( now );
        if ( isdefined( duck ) )
        {
            self brain_action_clear();
            self.bot_ks_move = undefined;
            self.bot_brain_act = duck;
        }
    }

    if ( self brain_sky_on() || maps\mp\bots\_bot_modes::modes_sky_shadow_on() )
    {
        sky_list = maps\mp\bots\_bot_modes::modes_sky_list();
        if ( sky_list.size > 0 || !isdefined( self.bot_sky_bot_t ) || now - self.bot_sky_bot_t >= 500 )
        {
            self.bot_sky_bot_t = now;
            self brain_push_sky_bot();
        }
    }
    if ( isdefined( self.bot_brain_act ) )
    {
        a = self.bot_brain_act;
        dt = now - a.t0;
        if ( a.kind == 3 )
        {
            if ( a.stage == 0 && dt >= 150 )
            {
                uk = "frag";
                if ( isdefined( a.use_key ) ) uk = a.use_key;
                self maps\mp\bots\_bot_engine::engine_brain_key( "+" + uk ); a.held_key = uk;
                a.stage = 1; a.t1 = now;
            }
            else if ( a.stage == 1 && now - a.t1 >= 250 )
            {
                self brain_action_clear();
            }
            else if ( dt > 2000 ) self brain_action_clear();
            return;
        }
        if ( a.kind == 4 && isdefined( a.sc ) )
        {
            if ( self maps\mp\bots\_bot_streaks::sc_step( a ) ) self brain_action_clear();
            return;
        }
        if ( a.kind == 4 )
        {
            self brain_action_clear();
            return;
        }
        if ( a.kind == 5 && isdefined( a.sky ) )
        {
            self brain_sky_step( a, now );
            return;
        }
        if ( a.kind == 5 )
        {
            ap = self brain_air_target_pos();
            if ( !isdefined( ap ) || self getammocount( a.item ) <= 0 )
            {
                if ( isdefined( a.ret_w ) && self hasweapon( a.ret_w ) ) self switchtoweapon( a.ret_w );
                self brain_action_clear();
                return;
            }
            a.aim_pt = ap;
            if ( a.stage == 0 && self getcurrentweapon() == a.item && !self isswitchingweapon() )
            {
                self maps\mp\bots\_bot_engine::engine_brain_key( "+ads" ); a.held_ads = true;
                a.stage = 1; a.t1 = now;
            }
            else if ( a.stage == 1 && now - a.t1 >= 2100 )
            {
                self maps\mp\bots\_bot_engine::engine_brain_key( "+fire" ); a.held_key = "fire";
                a.stage = 2; a.t2 = now;
            }
            else if ( a.stage == 2 && now - a.t2 >= 200 )
            {
                if ( isdefined( a.ret_w ) && self hasweapon( a.ret_w ) ) self switchtoweapon( a.ret_w );
                self brain_action_clear();
            }
            else if ( dt > 5000 )
            {
                if ( isdefined( a.ret_w ) && self hasweapon( a.ret_w ) ) self switchtoweapon( a.ret_w );
                self brain_action_clear();
            }
            return;
        }
        if ( a.kind == 7 )
        {
            gt = level.gametype;
            if ( gt == "dd" )
            {
                if ( isdefined( a.site ) )
                {
                    svis = isdefined( a.site.visibleteam ) && a.site.visibleteam != "none";
                    spl = isdefined( a.site.bombplanted ) && a.site.bombplanted;
                    if ( !svis || ( a.is_plant && spl ) || ( !a.is_plant && !spl ) ) { self brain_action_clear(); return; }
                }
            }
            else if ( gt == "sab" )
            {
                pl = isdefined( level.bombplanted ) && level.bombplanted;
                if ( ( a.is_plant && pl ) || ( !a.is_plant && !pl ) ) { self brain_action_clear(); return; }
            }
            else if ( gt == "sd" )
            {
                if ( !a.is_plant && isdefined( level.bombdefused ) && level.bombdefused ) { self brain_action_clear(); return; }
                if ( a.is_plant && isdefined( level.bombplanted ) && level.bombplanted ) { self brain_action_clear(); return; }
            }
            if ( isdefined( a.trig ) && !self istouching( a.trig ) ) { self brain_action_clear(); return; }
            sighted = isdefined( self.bot_body ) && self.bot_body.size >= 9 && self.bot_body[ 8 ];
            if ( sighted || self.health < a.hp0 ) { self brain_action_clear(); return; }
            eng = self isPlanting() || self isDefusing() ||
                ( isdefined( self.isplanting ) && self.isplanting ) ||
                ( isdefined( self.isdefusing ) && self.isdefusing ) ||
                ( isdefined( a.trig ) && isdefined( self.claimtrigger ) && self.claimtrigger == a.trig );
            if ( !eng && self brain_bomb_mate_busy( a.site, a.trig ) ) { self brain_action_clear(); return; }
            if ( a.stage == 0 )
            {
                if ( self isonground() && lengthsquared( self getvelocity() ) <= 1 )
                {
                    self maps\mp\bots\_bot_engine::engine_brain_key( "+activate" ); a.held_key = "activate";
                    a.stage = 1; a.t1 = now; a.engaged = false;
                }
                else if ( dt > 600 ) self brain_action_clear();
            }
            else if ( a.stage == 1 )
            {
                if ( eng ) a.engaged = true;
                else if ( a.engaged ) { self brain_action_clear(); return; }
                else if ( now - a.t1 >= 600 ) { self brain_action_clear(); return; }
                if ( now - a.t1 >= a.hold_ms ) self brain_action_clear();
            }
            return;
        }
        if ( a.kind == 8 )
        {
            if ( dt >= 100 ) self brain_action_clear();
            return;
        }
        if ( a.kind == 10 )
        {
            if ( self maps\mp\bots\_bot_streaks::ks_interact_step( a, now ) ) self brain_action_clear();
            return;
        }
        if ( a.kind == 11 )
        {
            if ( self maps\mp\bots\_bot_streaks::ks_hazard_step( a, now ) ) self brain_action_clear();
            return;
        }
        if ( a.kind == 12 )
        {
            if ( self equip_deploy_step( a, now ) ) self brain_action_clear();
            return;
        }
        if ( a.kind == 13 )
        {
            if ( self equip_tknife_step( a, now ) ) self brain_action_clear();
            return;
        }
        self brain_action_clear();
        return;
    }

    self.bot_ks_move = undefined;
    act = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 406 /* brain_action_v1 */, self getentitynumber(), 1 );
    has_act = isdefined( act ) && isarray( act ) && act.size >= 5 && act[ 0 ] > 0 &&
              !( isdefined( self.bot_brain_last_seq ) && self.bot_brain_last_seq == act[ 4 ] );
    if ( !has_act )
    {
        tka = self equip_tknife_start( now );
        if ( isdefined( tka ) )
        {
            self.bot_brain_act = tka;
            return;
        }
        ha = self maps\mp\bots\_bot_streaks::ks_hazard_start( now );
        if ( isdefined( ha ) )
        {
            self.bot_brain_act = ha;
            return;
        }
        ig = self maps\mp\bots\_bot_streaks::ks_interact_goal( now );
        if ( isdefined( ig ) )
        {
            ia = self maps\mp\bots\_bot_streaks::ks_interact_try_capture( ig, now );
            if ( isdefined( ia ) )
                self.bot_brain_act = ia;
            else
                self.bot_ks_move = ig;
            return;
        }
        eqa = self equip_deploy_start( now );
        if ( isdefined( eqa ) )
        {
            self.bot_brain_act = eqa;
            return;
        }
        uava = self brain_sky_uav_try( now );
        if ( isdefined( uava ) )
        {
            self.bot_brain_act = uava;
            return;
        }
        irg = self infect_rush_goal( now );
        if ( isdefined( irg ) )
        {
            self.bot_ks_move = irg;
        }
        return;
    }
    self.bot_brain_last_seq = act[ 4 ];

    k = act[ 0 ];
    pt = act[ 1 ];
    param = act[ 3 ];

    if ( k == 6 )
    {
        curw = self getcurrentweapon();
        prims = self getweaponslistprimaries();
        for ( i = 0; i < prims.size; i++ )
        {
            w = prims[ i ];
            if ( w == curw || self getammocount( w ) <= 0 ) continue;
            wc = maps\mp\_utility::getweaponclass( w );
            if ( wc == "weapon_pistol" || wc == "weapon_machine_pistol" || wc == "weapon_shotgun" )
            {
                self.bot_swap_from = curw;
                self.bot_swap_to = w;
                self switchtoweapon( w );
                break;
            }
        }
        return;
    }

    if ( k == 9 )
    {
        w = self brain_main_gun( self getcurrentweapon() );
        if ( isdefined( w ) ) self switchtoweapon( w );
        return;
    }

    if ( k == 8 )
    {
        a = spawnstruct(); a.kind = 8; a.t0 = now; a.stage = 0;
        self maps\mp\bots\_bot_engine::engine_brain_key( "+reload" ); a.held_key = "reload";
        self.bot_brain_act = a;
        return;
    }

    if ( k == 3 )
    {
        if ( utility_mode_disabled() ) return;
        pkind = 0;
        pyaw = 0;
        if ( isdefined( param ) )
        {
            if ( param >= 0 )
            {
                pkind = ( int( param ) >> 12 ) & 15;
                pyaw = int( param ) & 4095;
                if ( pyaw > 180 ) pyaw -= 360;
            }
            else
            {
                pyaw = param;
            }
        }
        mine_on = ( getdvar( "bots_mine_tempo" ) == "" || getdvarint( "bots_mine_tempo" ) > 0 );
        use_key = "frag";
        item = undefined;
        if ( pkind == 1 )
        {
            if ( !mine_on ) return;
            item = self brain_pick_weapon( [ "claymore_mp", "bouncingbetty_mp" ] );
        }
        else if ( pkind == 2 )
        {
            if ( !mine_on ) return;
            item = self brain_pick_weapon( [ "c4_mp" ] );
        }
        else if ( pkind == 4 )
        {
            use_key = "smoke";
            item = self brain_pick_weapon( [ "trophy_mp" ] );
        }
        else if ( pkind == 5 )
        {
            use_key = "smoke";
            item = self brain_pick_weapon( [ "portable_radar_mp" ] );
        }
        else if ( pkind == 6 )
        {
            use_key = "smoke";
            item = self brain_pick_weapon( [ "scrambler_mp" ] );
        }
        else if ( pkind == 7 )
        {
            use_key = "smoke";
            item = self brain_pick_weapon( [ "flare_mp" ] );
            if ( isdefined( item ) && !self equip_ti_allowed() ) item = undefined;
        }
        else
        {
            if ( mine_on )
                item = self brain_pick_weapon( [ "claymore_mp", "bouncingbetty_mp", "c4_mp" ] );
            if ( !isdefined( item ) )
            {
                use_key = "smoke";
                item = self brain_pick_weapon( [ "trophy_mp", "portable_radar_mp", "scrambler_mp", "flare_mp" ] );
                if ( isdefined( item ) && item == "flare_mp" && !self equip_ti_allowed() ) item = undefined;
            }
        }
        if ( !isdefined( item ) ) return;
        a = spawnstruct(); a.kind = 3; a.t0 = now; a.stage = 0; a.item = item; a.use_key = use_key;
        a.aim_pt = self geteye() + anglestoforward( ( 20, pyaw, 0 ) ) * 96;
        self.bot_brain_act = a;
        return;
    }

    if ( k == 4 )
    {
        a = self maps\mp\bots\_bot_streaks::sc_start( pt );
        if ( isdefined( a ) ) self.bot_brain_act = a;
        return;
    }

    if ( k == 5 && brain_sky_on() )
    {
        self brain_sky_start( now, act[ 2 ], param );
        return;
    }

    if ( k == 5 )
    {
        la = self maps\mp\bots\_bot_script::bot_launcher_lockon();
        ap = self brain_air_target_pos();
        if ( !isdefined( la ) || !isdefined( ap ) || ( la == "javelin_mp" && isdefined( self.team ) && self.team != "spectator" && self maps\mp\_utility::isemped() ) ) return;
        a = spawnstruct(); a.kind = 5; a.t0 = now; a.stage = 0; a.item = la; a.ret_w = self getcurrentweapon(); a.aim_pt = ap;
        self switchtoweapon( la );
        self.bot_brain_act = a;
        return;
    }

    if ( k == 7 )
    {
        bi = undefined;
        trig = undefined;
        site = undefined;
        is_plant = true;
        if ( isdefined( level.gametype ) && ( level.gametype == "sd" || level.gametype == "sab" || level.gametype == "dd" ) )
        {
            bi = self brain_bomb_interact_trigger();
            if ( !isdefined( bi ) ) return;
            trig = bi.trig; site = bi.site; is_plant = bi.is_plant;
            if ( self brain_bomb_mate_busy( site, trig ) ) return;
        }
        if ( isdefined( self.bot_body ) && self.bot_body.size >= 9 && self.bot_body[ 8 ] ) return;
        hm = param;
        if ( isdefined( hm ) && !is_plant && hm >= 350 && hm <= 1200 )
        {
            // Brief 1v1 fake-defuse tap (~650 ms) triggers MP_bomb_defuse & releases cleanly
        }
        else
        {
            if ( !isdefined( hm ) || hm < 1500 ) hm = 5200;
            max_hm = 7500;
            if ( isdefined( trig ) )
            {
                t_sec = 5.0;
                if ( is_plant && isdefined( level.planttime ) && level.planttime > 0 ) t_sec = level.planttime;
                else if ( !is_plant && isdefined( level.defusetime ) && level.defusetime > 0 ) t_sec = level.defusetime;
                req_hm = int( t_sec * 1000 ) + 2500;
                if ( req_hm < 7500 ) req_hm = 7500;
                if ( req_hm > 23000 ) req_hm = 23000;
                if ( hm < req_hm ) hm = req_hm;
                max_hm = req_hm;
            }
            if ( hm > max_hm ) hm = max_hm;
        }
        a = spawnstruct(); a.kind = 7; a.t0 = now; a.stage = 0; a.hold_ms = hm; a.aim_pt = pt;
        a.trig = trig; a.site = site; a.is_plant = is_plant; a.hp0 = self.health; a.engaged = false;
        self.bot_brain_act = a;
        return;
    }
}

body_push_profile()
{
    if ( !self body_native_on() || !isplayer( self ) ) return;
    base = self maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
    if ( !isdefined( base ) ) base = 2;
    sb = int( ( base - 1 ) * 2 + 1 );
    if ( sb < 0 ) sb = 0;
    if ( sb > 7 ) sb = 7;
    at = self maps\mp\bots\_bot_difficulty::bot_skill_get( "aim_time" );
    if ( !isdefined( at ) ) at = 0.25;
    am = self maps\mp\bots\_bot_difficulty::bot_skill_get( "ads_aimspeed_multi" );
    if ( !isdefined( am ) ) am = 0.2;
    sa = self maps\mp\bots\_bot_difficulty::bot_skill_get( "shoot_after_time" );
    if ( !isdefined( sa ) ) sa = 0.65;
    fc = self maps\mp\bots\_bot_difficulty::bot_skill_get( "fov" );
    if ( !isdefined( fc ) ) fc = 0.5;
    rt = self maps\mp\bots\_bot_difficulty::bot_skill_get( "reaction_time" );
    if ( !isdefined( rt ) ) rt = 220;
    arch = self maps\mp\bots\_bot_personality::bot_effective_personality();
    sa_ms = int( sa * 1000 );
    if ( arch == "heavy" && sa_ms < 950 ) sa_ms = 950;
    sm = maps\mp\bots\_bot_personality::BotPF( arch, "semi_mult" );
    if ( !isdefined( sm ) || sm <= 0 ) sm = 1.0;
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 302 /* body_profile_v2 */, self getentitynumber(), sb, at, am, sa_ms, fc, int( rt ), 0, arch, sm );
    if ( !isdefined( self.bot_body ) || self.bot_body.size < 9 ) self.bot_body = [ 0, -1, 0, 0, 0, 0, 0, -1, 0 ];
    if ( isdefined( self.bot_episode ) ) self.bot_body[ 1 ] = self.bot_episode;
    else self.bot_body[ 1 ] = -1;
    if ( self body_brain_on() ) self brain_push_profile();
}

body_ks_gseq( pt )
{
    if ( !isdefined( self.bot_ks_gseq ) ) self.bot_ks_gseq = 1;
    if ( !isdefined( self.bot_ks_gpt ) || distancesquared( self.bot_ks_gpt, pt ) > 32 * 32 )
    {
        self.bot_ks_gseq++;
        if ( self.bot_ks_gseq >= 1000000 ) self.bot_ks_gseq = 1;
        self.bot_ks_gpt = pt;
    }
    return self.bot_ks_gseq;
}

body_tick_step( life )
{
    if ( !isplayer( self ) || !isdefined( self.bot ) ) return;
    if ( !self body_native_on() )
    {
        self brain_action_clear();
        if ( isdefined( self.bot_body ) && self.bot_body[ 0 ] != 0 )
        {
            if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 300 /* body_goal_v2 */, self getentitynumber(), 0, ( 0, 0, 0 ), 64, 0, 0, 0, 0, ( 0, 0, 0 ), 16, 1, 0 );
            self.bot_body = [ 0, -1, 0, 0, 0, 0, 0, -1, 0 ];
        }
        return;
    }
    if ( !isdefined( self.bot_body ) || self.bot_body.size < 9 ) self.bot_body = [ 0, -1, 0, 0, 0, 0, 0, -1, 0 ];
    if ( !isdefined( self.bot_body[ 1 ] ) || self.bot_body[ 1 ] != life ) self body_push_profile();
    br_on = self body_brain_on();
    if ( br_on && ( !isdefined( self.bot_brain_life ) || self.bot_brain_life != life ) ) self brain_push_profile();
    remote = self maps\mp\_utility::isusingremote();
    if ( br_on )
    {
        if ( remote )
        {
            self brain_action_clear();
            self.bot_ks_move = undefined;
        }
        else
        {
            self brain_action_step( life );
        }
    }
    else
    {
        self brain_action_clear();
        self.bot_ks_move = undefined;
    }

    g_on = 0;
    g_pt = self.origin;
    g_rad = 64;
    g_seq = 0;
    st_pref = 0;
    pc_pref = 1;

    if ( !remote && br_on )
    {
        if ( isdefined( self.bot_brain_act ) && ( self.bot_brain_act.kind == 11 || self.bot_brain_act.kind == 4 ) &&
             isdefined( self.bot_brain_act.move_pt ) )
        {
            g_on = 2;
            g_pt = self.bot_brain_act.move_pt;
            g_rad = 32;
            g_seq = self body_ks_gseq( g_pt );
        }
        else if ( isdefined( self.bot_brain_act ) && isdefined( self.bot_brain_act.sky_uav ) && self.bot_brain_act.sky_uav )
        {
            g_on = 2;
            g_pt = self.origin;
            g_rad = 32;
            g_seq = self body_ks_gseq( g_pt );
        }
        else if ( !isdefined( self.bot_brain_act ) && isdefined( self.bot_ks_move ) )
        {
            g_on = 2;
            g_pt = self.bot_ks_move.pt;
            g_rad = self.bot_ks_move.rad;
            g_seq = self body_ks_gseq( g_pt );
        }
    }

    fp = 8; // b3: allow hold breath
    if ( getdvarint( "bots_play_fire" ) ) fp += 1;
    if ( getdvarint( "bots_play_ads" ) ) fp += 2;
    if ( getdvarint( "bots_play_knife" ) ) fp += 4;
    is_duck = isdefined( self.bot_brain_act ) && self.bot_brain_act.kind == 11 &&
              isdefined( self.bot_brain_act.mode ) && self.bot_brain_act.mode == "duck";
    is_laptop_tuck = isdefined( self.bot_brain_act ) && self.bot_brain_act.kind == 4 &&
                     isdefined( self.bot_brain_act.ks_mode ) && self.bot_brain_act.ks_mode == "camera" &&
                     self.bot_brain_act.stage >= 1;
    hands_busy = isdefined( self.bot_brain_act ) && !is_duck;
    if ( remote || hands_busy || ( isdefined( self.bot ) && isdefined( self.bot.isfrozen ) && self.bot.isfrozen ) ) fp += 16;

    sf = 0;
    if ( remote ) sf += 1;
    if ( self isPlanting() || self isDefusing() || is_duck || is_laptop_tuck ||
         ( isdefined( self.bot_brain_act ) && ( self.bot_brain_act.kind == 7 || self.bot_brain_act.kind == 10 ) ) )
        sf += 2;
    if ( isdefined( self.iscarrying ) && self.iscarrying ) sf += 4;
    if ( self isStunned() || self isArtShocked() ) sf += 8;
    if ( self inLastStand() ) sf += 16;
    if ( self maps\mp\_flashgrenades::isflashbanged() ) sf += 32;
    if ( isdefined( level.teambased ) && level.teambased && isdefined( level.friendlyfire ) && level.friendlyfire != 0 ) sf += 64;
    if ( isdefined( self.perks ) && self maps\mp\_utility::_hasperk( "specialty_thermal" ) ) sf += 128;

    lmode = 0;
    lpt = ( 0, 0, 0 );
    if ( !remote && !is_duck && isdefined( self.bot_brain_act ) && self.bot_brain_act.kind != 7 && isdefined( self.bot_brain_act.aim_pt ) )
    {
        lmode = 2;
        lpt = self.bot_brain_act.aim_pt;
    }
    else if ( !remote && !isdefined( self.bot_brain_act ) && isdefined( self.bot_ride_glance_t ) &&
              gettime() < self.bot_ride_glance_t && isdefined( self.bot_ride_glance_pt ) )
    {
        lmode = 1;
        lpt = self.bot_ride_glance_pt;
    }

    ent = self getentitynumber();
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 300 /* body_goal_v2 */, ent, g_on, g_pt, g_rad, 0.5, st_pref, pc_pref, lmode, lpt, fp, sf, g_seq );
    st = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 301 /* body_state_v1 */, ent );
    self.bot_body[ 0 ] = 1;
    self.bot_body[ 7 ] = g_seq;
    if ( isdefined( st ) && isarray( st ) && st.size >= 8 && st[ 0 ] == 1 )
    {
        self.bot_body[ 2 ] = st[ 3 ];
        self.bot_body[ 3 ] = ( st[ 2 ] & 8 ) != 0;
        self.bot_body[ 4 ] = st[ 1 ];
        self.bot_body[ 5 ] = st[ 2 ];
        self.bot_body[ 6 ] = st[ 7 ];
        self.bot_body[ 8 ] = ( st[ 5 ] >= 0 );
        self.bot_body_vis_ent = st[ 5 ];
        if ( self.bot_body[ 8 ] ) self.bot_last_enemy_vis_t = gettime();
        if ( !remote && isalive( self ) )
        {
            in_ls = self inLastStand();
            is_reload_act = isdefined( self.bot_brain_act ) && isdefined( self.bot_brain_act.kind ) && self.bot_brain_act.kind == 8;
            if ( is_reload_act && !in_ls && st.size >= 10 && st[ 8 ] == 1 && st[ 9 ] == 9 )
                self brain_action_clear();
            if ( !isdefined( self.bot_brain_act ) )
            {
                swapped = false;
                if ( st.size >= 10 && st[ 8 ] == 1 && ( !in_ls || self getcurrentweapon() != "c4death_mp" ) )
                    swapped = self maps\mp\bots\_bot_streaks::t2d_exec_secondary_swap( st[ 9 ], gettime() );
                if ( !in_ls )
                {
                    if ( !swapped && st.size >= 11 && st[ 10 ] == 1 &&
                         ( getdvar( "bots_low_clip_reload" ) == "" || getdvarint( "bots_low_clip_reload" ) != 0 ) )
                    {
                        a = spawnstruct();
                        a.kind = 8;
                        a.t0 = gettime();
                        a.stage = 0;
                        self maps\mp\bots\_bot_engine::engine_brain_key( "+reload" );
                        a.held_key = "reload";
                        self.bot_brain_act = a;
                    }
                    else
                    {
                        if ( !swapped )
                            swapped = self maps\mp\bots\_bot_streaks::t2d_underbarrel_step( gettime(), st[ 5 ] );
                        if ( !swapped )
                        {
                            hot_room = ( st.size >= 12 && st[ 11 ] == 1 );
                            self maps\mp\bots\_bot_streaks::t2d_offensive_launcher_step( gettime(), st[ 5 ], hot_room );
                        }
                    }
                }
            }
        }
    }
    else
    {
        self.bot_body[ 2 ] = 0;
        self.bot_body[ 3 ] = 0;
        self.bot_body[ 4 ] = 0;
        self.bot_body[ 5 ] = 0;
        self.bot_body[ 6 ] = 0;
        self.bot_body[ 8 ] = 0;
        self.bot_body_vis_ent = -1;
    }
}

body_status_text()
{
    cfg = "cfg=" + getdvarint( "bots_native_body" ) + "/" + getdvarint( "bots_native_corridor" ) + "/" +
        getdvarint( "bots_native_brain" ) + "/" + getdvarint( "bots_aim_curve" ) + "/" +
        getdvarint( "bots_combat_view_mode" ) + "/" + getdvarint( "bots_hip_step_stride" );
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        return "body: plugin not loaded (" + cfg + ")";
    s = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 303 /* body_status_v1 */ );
    if ( !isdefined( s ) ) return "body: unavailable (" + cfg + ")";
    return "body: " + s + " (" + cfg + ")";
}

brain_status_text()
{
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        return "brain: plugin not loaded";
    s = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 412 /* brain_status_v1 */ );
    if ( !isdefined( s ) ) return "brain: unavailable";
    return "brain: " + s;
}


episode_note( connection, life, event, physical, release )
{
    context = connection.context; context.event_seq++;
    f = spawnstruct(); f.connection = connection; f.life = life; f.event = event; f.physical = physical;
    f.release = release; f.seq = context.event_seq; f.t = gettime(); f.open = self.bot_episode_open;
    self notify( "bot_episode_fact", f );
}


/* Fresh connection data only; this creates no input/goal or episode. */
episode_connection_state( origin )
{
    state = spawnstruct();
    state.target = undefined;
    // The key leases (_bot_action). Readers index it bare, and before a bot's
    // first lease an undefined keys array is a script error every tick.
    state.keys = [];
    state.script_goal = undefined;
    state.isfrozen = false;
    state.is_cur_full_auto = false;
    state.cur_weap_dist_multi = 1;
    state.is_cur_sniper = false;
    state.is_cur_akimbo = false;
    state.cur_weap_cal = level.bot_cal_default;
    return state;
}
