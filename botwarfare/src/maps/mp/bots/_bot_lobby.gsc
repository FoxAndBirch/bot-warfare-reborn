// One level controller owns roster requests. Engine callbacks retain actor logic.
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

/*
	level.bots, the connected bots that the pack's readers walk: a bot joins it when its connection is set up
	(_bot::bot_player_connected) and leaves it at its disconnect.
*/
lobby_roster_join( bot )
{
    level.bots = lobby_roster_without( bot );
    level.bots[ level.bots.size ] = bot;
    bot thread lobby_roster_leave();
}

lobby_roster_leave()
{
    self waittill( "disconnect" );
    level.bots = lobby_roster_without( self );
}

lobby_roster_without( bot )
{
    kept = [];
    if ( !isdefined( level.bots ) ) return kept;
    for ( i = 0; i < level.bots.size; i++ )
        if ( isdefined( level.bots[ i ] ) && level.bots[ i ] != bot ) kept[ kept.size ] = level.bots[ i ];
    return kept;
}

/* A bot's marks in its pers (which a fast restart keeps): Bot Warfare's own, and the engine-era isBot. */
lobby_mark_bot( actor )
{
    actor.pers[ "isBotWarfare" ] = true;
    actor.pers[ "isBot" ] = true;
}

lobby_bot( actor )
{
    if ( !isdefined( actor ) || !isplayer( actor ) ) return false;
    if ( isdefined( actor.pers[ "isBotWarfare" ] ) && actor.pers[ "isBotWarfare" ] ) return true;
    if ( isdefined( actor.pers[ "isBot" ] ) && actor.pers[ "isBot" ] ) return true;
    return issubstr( actor getguid() + "", "bot" );
}

lobby_host_policy( bot, engineHost, first, listed )
{
    return !bot && ( engineHost || first || listed );
}

lobby_bind_host()
{
    self.pers[ "bot_host" ] = false;
    if ( lobby_bot( self ) ) return;
    guid = self getguid() + "";
    first = getdvar( "bots_main_firstIsHost" );
    if ( first == "1" )
    {
        setdvar( "bots_main_firstIsHost", guid );
        first = guid;
    }
    listed = false;
    allowed = strtok( getdvar( "bots_main_GUIDs" ), "," );
    for ( n = 0; n < allowed.size; n++ )
    {
        if ( allowed[ n ] == guid ) listed = true;
    }
    self.pers[ "bot_host" ] = lobby_host_policy( false, self ishost(), first != "0" && first == guid, listed );
}

lobby_host()
{
    if ( !isdefined( self ) || !isplayer( self ) ) return false;
    if ( lobby_bot( self ) ) return false;
    return isdefined( self.pers[ "bot_host" ] ) && self.pers[ "bot_host" ];
}

lobby_host_player()
{
    if ( !isdefined( level.players ) ) return undefined;
    for ( n = 0; n < level.players.size; n++ )
    {
        actor = level.players[ n ];
        if ( isdefined( actor ) && actor lobby_host() ) return actor;
    }
    return undefined;
}

lobby_wait_host()
{
    player = undefined;
    duration = getdvarfloat( "bots_main_waitForHostTime" ) * 1000;
    if ( duration < 0 ) duration = 0;
    for ( phase = 0; phase < 3; phase++ )
    {
        deadline = gettime() + duration;
        while ( gettime() < deadline )
        {
            if ( phase == 0 ) player = GetHostPlayer();
            if ( isdefined( player ) )
            {
                if ( phase == 0 ) break;
                if ( isdefined( player.pers[ "team" ] ) )
                {
                    if ( phase == 1 || player.pers[ "team" ] == "axis" || player.pers[ "team" ] == "allies" ) break;
                }
            }
            wait 0.05;
        }
        if ( !isdefined( player ) ) return;
    }
}

lobby_state()
{
    if ( isdefined( level.bot_lobby_state ) ) return level.bot_lobby_state;
    state = spawnstruct();
    state.running = false;
    state.key = spawnstruct();
    state.ending = false;
    state.requests = [];
    state.read = 0;
    state.manual = 0;
    state.serial = 0;
    state.connections = 0;
    state.created = 0;
    state.kicked = 0;
    state.moved = 0;
    state.rejected = 0;
    state.blocked = false;
    state.nextManage = 0;
    level.bot_lobby_state = state;
    return state;
}

// A disconnect witness records the captured connection only. It never clears
// fields on an entity slot that a later connection may now occupy.
lobby_disconnect_witness( connection )
{
    self waittill( "disconnect" );
    connection.gone = true;
}

lobby_connection( actor )
{
    state = lobby_state();
    if ( isdefined( actor.bot_lobby_connection ) )
    {
        held = actor.bot_lobby_connection;
        if ( held.owner == state.key && !held.gone ) return held;
    }
    connection = spawnstruct();
    connection.owner = state.key;
    connection.gone = false;
    state.connections++;
    connection.serial = state.connections;
    actor.bot_lobby_connection = connection;
    actor thread lobby_disconnect_witness( connection );
    return connection;
}

lobby_bots()
{
    bots = [];
    if ( !isdefined( level.players ) ) return bots;
    for ( n = 0; n < level.players.size; n++ )
    {
        if ( lobby_bot( level.players[ n ] ) ) bots[ bots.size ] = level.players[ n ];
    }
    return bots;
}

lobby_snapshot()
{
    view = spawnstruct();
    view.players = [];
    view.bots = [];
    view.records = [];
    view.humans = 0;
    view.spectators = 0;
    view.axisHumans = 0;
    view.alliesHumans = 0;
    view.axisBots = 0;
    view.alliesBots = 0;
    view.capacity = getdvarint( "sv_maxclients" );
    if ( view.capacity <= 0 ) view.capacity = 64;
    if ( !isdefined( level.players ) ) return view;
    for ( n = 0; n < level.players.size; n++ )
    {
        actor = level.players[ n ];
        if ( !isdefined( actor ) ) continue;
        view.players[ view.players.size ] = actor;
        team = "none";
        hasTeam = isdefined( actor.pers[ "team" ] );
        if ( hasTeam ) team = actor.pers[ "team" ];
        if ( !lobby_bot( actor ) )
        {
            if ( team == "axis" || team == "allies" ) view.humans++;
            else view.spectators++;
            if ( team == "axis" ) view.axisHumans++;
            if ( team == "allies" ) view.alliesHumans++;
            continue;
        }
        record = spawnstruct();
        record.actor = actor;
        record.connection = lobby_connection( actor );
        record.slot = actor getentitynumber();
        record.team = team;
        record.hasTeam = hasTeam;
        record.observedTeam = "u";
        if ( isdefined( actor.team ) ) record.observedTeam = actor.team;
        record.playing = isdefined( actor.sessionstate ) && actor.sessionstate == "playing";
        record.scorePlaying = record.playing && isalive( actor );
        record.eligible = record.observedTeam == team && actor maps\mp\bots\_bot::teamBots_may_move();
        base_v = actor maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
        record.ready = isdefined( base_v );
        record.skill = 1;
        if ( record.ready ) record.skill = base_v;
        record.streak = 0;
        if ( isdefined( actor.pers[ "cur_kill_streak" ] ) ) record.streak = actor.pers[ "cur_kill_streak" ];
        view.records[ view.records.size ] = record;
        view.bots[ view.bots.size ] = actor;
        if ( team == "axis" ) view.axisBots++;
        if ( team == "allies" ) view.alliesBots++;
    }
    return view;
}

lobby_fill_count( mode, amount, humans, spectators, countSpec, watch, axisHumans, alliesHumans, capacity )
{
    counted = humans;
    if ( countSpec ) counted += spectators;
    target = amount;
    if ( mode == 0 || mode == 2 ) target -= counted;
    if ( mode == 4 || mode == 5 )
    {
        target -= counted;
        gap = abs( axisHumans - alliesHumans );
        if ( target < gap ) target = gap;
    }
    if ( watch && counted <= 0 ) target = 0;
    if ( capacity < 0 ) capacity = 0;
    return int( clamp( target, 0, capacity ) );
}

lobby_settings()
{
    settings = spawnstruct();
    settings.mode = getdvarint( "bots_manage_fill_mode" );
    settings.amount = getdvarint( "bots_manage_fill" );
    settings.countSpec = getdvarint( "bots_manage_fill_spec" );
    settings.watch = getdvarint( "bots_manage_fill_watchplayers" );
    settings.kick = getdvarint( "bots_manage_fill_kick" );
    settings.team = getdvar( "bots_team" );
    settings.force = getdvarint( "bots_team_force" );
    settings.botOnly = getdvarint( "bots_team_mode" );
    settings.axisAmount = getdvarint( "bots_team_amount" );
    settings.bias = getdvarint( "bots_team_human_bias" );
    settings.teambased = level.teambased;
    settings.gametype = getdvar( "g_gametype" );
    if ( isdefined( level.gametype ) && level.gametype != "" ) settings.gametype = level.gametype;
    return settings;
}

lobby_team_plan( view, settings )
{
    plan = spawnstruct();
    plan.to = "";
    plan.from = "";
    plan.path = "none";
    plan.unassignedOnly = false;
    if ( !settings.teambased ) return plan;
    // Infected and FFA Juggernaut own asymmetric team assignments inside stock infect.gsc / jugg.gsc;
    // never transfer bots via custom/bias/force (prevents spawning extra friendly Juggernauts on allies).
    if ( ( isdefined( settings.gametype ) && ( settings.gametype == "infect" || settings.gametype == "jugg" ) ) ||
        ( isdefined( level.gametype ) && ( level.gametype == "infect" || level.gametype == "jugg" ) ) ||
        getdvar( "g_gametype" ) == "infect" || getdvar( "g_gametype" ) == "jugg" ) return plan;
    axis = view.axisBots;
    allies = view.alliesBots;
    if ( !settings.botOnly )
    {
        axis += view.axisHumans;
        allies += view.alliesHumans;
    }
    if ( settings.team == "custom" )
    {
        plan.path = "custom";
        if ( axis > settings.axisAmount )
        {
            plan.to = "allies";
            plan.from = "axis";
        }
        else if ( axis < settings.axisAmount ) plan.to = "axis";
        else
        {
            plan.to = "allies";
            plan.unassignedOnly = true;
        }
        return plan;
    }
    if ( settings.team == "autoassign" && !settings.botOnly && settings.bias && view.axisHumans + view.alliesHumans > 0 )
    {
        if ( axis > allies && ( axis - allies > 1 || view.axisHumans > view.alliesHumans ) ) plan.to = "allies";
        if ( allies > axis && ( allies - axis > 1 || view.alliesHumans > view.axisHumans ) ) plan.to = "axis";
        if ( plan.to != "" ) plan.path = "bias";
    }
    if ( plan.to == "" && settings.force )
    {
        plan.path = "force";
        if ( settings.team != "autoassign" ) plan.to = settings.team;
        else if ( axis - allies > 1 ) plan.to = "allies";
        else if ( allies - axis > 1 ) plan.to = "axis";
    }
    if ( settings.team == "autoassign" )
    {
        if ( plan.to == "allies" ) plan.from = "axis";
        else if ( plan.to == "axis" ) plan.from = "allies";
    }
    return plan;
}

lobby_transfer_index( records, plan )
{
    best = -1;
    if ( plan.to == "" ) return best;
    for ( n = 0; n < records.size; n++ )
    {
        item = records[ n ];
        if ( !item.hasTeam || item.observedTeam == "u" || item.team == plan.to || !item.eligible ) continue;
        if ( plan.unassignedOnly && ( item.team == "axis" || item.team == "allies" ) ) continue;
        if ( plan.from != "" && item.team != plan.from ) continue;
        if ( best < 0 || ( records[ best ].scorePlaying && !item.scorePlaying ) ||
            ( records[ best ].scorePlaying == item.scorePlaying && item.streak < records[ best ].streak ) ) best = n;
    }
    return best;
}

lobby_kick_index( records, preferred )
{
    best = -1;
    for ( n = 0; n < records.size; n++ )
    {
        item = records[ n ];
        inactive = item.team != "axis" && item.team != "allies";
        wanted = item.team == preferred;
        if ( best < 0 ) best = n;
        else
        {
            old = records[ best ];
            oldInactive = old.team != "axis" && old.team != "allies";
            oldWanted = old.team == preferred;
            if ( ( inactive && !oldInactive ) || ( inactive == oldInactive && wanted && !oldWanted ) ||
                ( inactive == oldInactive && wanted == oldWanted && item.skill < old.skill ) ||
                ( inactive == oldInactive && wanted == oldWanted && item.skill == old.skill && item.slot > old.slot ) ) best = n;
        }
    }
    return best;
}

lobby_kick_candidate()
{
    view = lobby_snapshot();
    team = getdvar( "bots_team" );
    gt = getdvar( "g_gametype" );
    if ( isdefined( level.gametype ) ) gt = level.gametype;
    preferred = "axis";
    if ( gt != "jugg" )
    {
        if ( team == "axis" || team == "custom" ) preferred = "allies";
        else if ( team == "autoassign" )
        {
            preferred = "allies";
            if ( view.axisBots > view.alliesBots ) preferred = "axis";
        }
    }
    index = lobby_kick_index( view.records, preferred );
    if ( index >= 0 ) return view.records[ index ].actor;
    return undefined;
}

lobby_publish( view )
{
    maps\mp\bots\_bot::teamBots_probe_init();
    level.bots_team_pass++;
    level.bots_team_ab = view.alliesBots;
    level.bots_team_xb = view.axisBots;
    level.bots_team_ap = view.alliesHumans;
    level.bots_team_xp = view.axisHumans;
    for ( n = 0; n < view.records.size; n++ )
    {
        item = view.records[ n ];
        if ( !item.hasTeam ) continue;
        if ( isdefined( item.actor.pers[ "bots_team_seen" ] ) && item.actor.pers[ "bots_team_seen" ] != item.team )
            maps\mp\bots\_bot::teamBots_probe( "ext", "none", item.actor, item.actor.pers[ "bots_team_seen" ], item.team );
        item.actor.pers[ "bots_team_seen" ] = item.team;
    }
    if ( level.bots_team_pass % 20 == 1 ) maps\mp\bots\_bot::teamBots_probe( "hb", "none" );
}

lobby_skill_pass( view )
{
    count = maps\mp\bots\_bot_difficulty::diff_count();
    global_res = maps\mp\bots\_bot_difficulty::diff_resolve_raw( getdvar( "bots_skill" ) );
    allReady = true;
    for ( n = 0; n < view.records.size; n++ )
    {
        if ( !view.records[ n ].ready ) allReady = false;
    }
    has_mix_counts = ( getdvar( "bots_skill_mix_axis" ) != "" || getdvar( "bots_skill_mix_allies" ) != "" );
    if ( global_res.band < 1 && allReady && has_mix_counts )
    {
        maps\mp\bots\_bot::diff_apply_counts( "axis" );
        maps\mp\bots\_bot::diff_apply_counts( "allies" );
    }
    lower = int( clamp( getdvarint( "bots_skill_min" ), 1, count ) );
    upper = getdvarint( "bots_skill_max" );
    if ( upper <= 0 ) upper = count;
    upper = int( clamp( upper, 1, count ) );
    if ( lower > upper ) lower = upper;
    sheet_on = maps\mp\bots\_bot_difficulty::diff_sheet_active();
    for ( n = 0; n < view.records.size; n++ )
    {
        item = view.records[ n ];
        if ( !item.ready ) continue;
        bot = item.actor;
        res = bot maps\mp\bots\_bot_difficulty::diff_effective_resolved();
        if ( res.band >= 1 )
        {
            target_band = int( clamp( res.band, lower, upper ) );
            target_name = res.canonical;
            if ( target_band != res.band )
                target_name = maps\mp\bots\_bot_difficulty::diff_preset_from_legacy_band( target_band );
            old_base = bot maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
            old_name = bot maps\mp\bots\_bot_difficulty::bot_skill_get( "level_name" );
            changed = ( !isdefined( old_base ) || old_base != target_band || !isdefined( old_name ) || old_name != target_name );
            bot maps\mp\bots\_bot_difficulty::bot_skill_set( "base", target_band );
            bot maps\mp\bots\_bot_difficulty::bot_skill_set( "level_name", target_name );
            bot.bot_skill_src = target_name;
            if ( changed )
            {
                sp = maps\mp\bots\_bot_difficulty::diff_stage12_spec( target_name );
                if ( isdefined( sp ) ) bot.bot_never_tilts = sp.never_tilts;
                bot maps\mp\bots\_bot_difficulty::diff_push_native_profile();
                bot maps\mp\bots\_bot_identity::identity_rebind_difficulty();
                bot notify( "bot_reapply_skill" );
            }
            continue;
        }
        if ( !isdefined( bot.bot_skill_src ) || bot.bot_skill_src != "mixed" )
        {
            bot.bot_skill_src = "mixed";
            if ( !has_mix_counts )
            {
                if ( sheet_on )
                {
                    sp = undefined;
                    lobby_tier = bot maps\mp\bots\_bot_identity::identity_lobby_tier();
                    if ( isdefined( lobby_tier ) )
                        sp = maps\mp\bots\_bot_difficulty::diff_stage12_spec( lobby_tier );
                    if ( !isdefined( sp ) )
                        sp = bot maps\mp\bots\_bot_difficulty::diff_roll_v32();
                    else if ( sp.unc_roster )
                    {
                        if ( !isdefined( bot.bot_unc_cameo ) || !bot.bot_unc_cameo )
                        {
                            bot.bot_unc_cameo = true;
                            if ( !isdefined( level.bot_unc_cameos ) ) level.bot_unc_cameos = 0;
                            level.bot_unc_cameos++;
                        }
                    }
                    bot maps\mp\bots\_bot_difficulty::bot_skill_set( "base", int( clamp( sp.legacy_band, lower, upper ) ) );
                    bot maps\mp\bots\_bot_difficulty::bot_skill_set( "level_name", sp.name );
                    bot.bot_never_tilts = sp.never_tilts;
                }
                else
                {
                    bot maps\mp\bots\_bot_difficulty::bot_skill_set( "base", int( clamp( maps\mp\bots\_bot_difficulty::diff_roll(), lower, upper ) ) );
                }
                bot maps\mp\bots\_bot_difficulty::diff_push_native_profile();
                bot maps\mp\bots\_bot_identity::identity_rebind_difficulty();
                bot notify( "bot_reapply_skill" );
                continue;
            }
        }
        value = bot maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
        clamped = int( clamp( value, lower, upper ) );
        bot maps\mp\bots\_bot_difficulty::bot_skill_set( "base", clamped );
        if ( has_mix_counts )
        {
            want_name = maps\mp\bots\_bot_difficulty::diff_preset_from_legacy_band( clamped );
            old_name = bot maps\mp\bots\_bot_difficulty::bot_skill_get( "level_name" );
            if ( !isdefined( old_name ) || old_name != want_name )
            {
                bot maps\mp\bots\_bot_difficulty::bot_skill_set( "level_name", want_name );
                bot maps\mp\bots\_bot_difficulty::diff_push_native_profile();
                bot maps\mp\bots\_bot_identity::identity_rebind_difficulty();
                bot notify( "bot_reapply_skill" );
            }
        }
    }
}

lobby_request( state, kind, actor, connection )
{
    request = spawnstruct();
    state.serial++;
    request.serial = state.serial;
    request.kind = kind;
    request.actor = actor;
    request.slot = -1;
    if ( isdefined( actor ) ) request.slot = actor getentitynumber();
    request.connection = connection;
    request.started = gettime();
    request.deadline = request.started + 10000;
    request.status = "requested";
    return request;
}



lobby_present( players, actor )
{
    for ( n = 0; n < players.size; n++ )
    {
        if ( players[ n ] == actor ) return true;
    }
    return false;
}

lobby_receipt( state, request, status )
{
    receipt = spawnstruct();
    receipt.serial = request.serial;
    receipt.kind = request.kind;
    receipt.started = request.started;
    receipt.finished = gettime();
    receipt.status = status;
    receipt.slot = request.slot;
    receipt.connection = 0;
    receipt.bots = lobby_bots().size;
    receipt.present = false;
    receipt.gone = false;
    receipt.team = "none";
    receipt.observedTeam = "u";
    receipt.classes = false;
    if ( isdefined( request.actor ) && isdefined( request.connection ) && !request.connection.gone &&
        isdefined( request.actor.bot_lobby_connection ) && request.actor.bot_lobby_connection == request.connection )
    {
        receipt.present = lobby_present( level.players, request.actor );
        if ( isdefined( request.actor.pers[ "team" ] ) ) receipt.team = request.actor.pers[ "team" ];
        if ( isdefined( request.actor.team ) ) receipt.observedTeam = request.actor.team;
        receipt.classes = isdefined( request.actor.bot_classes_built ) && request.actor.bot_classes_built;
    }
    if ( isdefined( request.connection ) ) receipt.connection = request.connection.serial;
    if ( isdefined( request.connection ) ) receipt.gone = request.connection.gone;
    request.receipt = receipt;
    state.last = receipt;
}

lobby_service_pending( state, view )
{
    if ( !isdefined( state.pending ) ) return false;
    request = state.pending;
    done = false;
    gone = request.connection.gone || !isdefined( request.actor );
    if ( gone )
    {
        done = true;
        if ( request.kind == "kick" ) state.kicked++;
        else state.rejected++;
        request.status = "disconnected";
    }
    else if ( !isdefined( request.actor.bot_lobby_connection ) ||
        request.actor.bot_lobby_connection != request.connection || request.connection.owner != state.key )
    {
        done = true;
        state.rejected++;
        request.status = "stale";
    }
    else if ( request.kind == "add" && lobby_present( view.players, request.actor ) &&
        isdefined( request.actor.bot_classes_built ) && request.actor.bot_classes_built )
    {
        done = true;
        state.created++;
        request.status = "admitted";
    }
    else if ( request.kind == "team" && isdefined( request.actor.team ) && request.actor.team == request.to &&
        isdefined( request.actor.pers[ "team" ] ) && request.actor.pers[ "team" ] == request.to )
    {
        done = true;
        state.moved++;
        request.status = "transferred";
    }
    if ( done )
    {
        lobby_receipt( state, request, request.status );
        state.pending = undefined;
        state.blocked = false;
        return false;
    }
    // An unconfirmed operation retains its connection reservation. A clock
    // cannot authorize a second add/kick against an unknown first outcome.
    if ( gettime() >= request.deadline )
    {
        request.status = "unconfirmed";
        state.blocked = true;
    }
    return true;
}

lobby_create( state, view, request )
{
    if ( view.players.size >= view.capacity )
    {
        request.status = "full";
        lobby_receipt( state, request, request.status );
        state.rejected++;
        return;
    }
    request.started = gettime();
    request.deadline = request.started + 10000;
    actor = addtestclient();
    if ( !isdefined( actor ) )
    {
        request.status = "engine_refused";
        lobby_receipt( state, request, request.status );
        state.rejected++;
        return;
    }
    actor.pers[ "isBot" ] = true;
    actor.pers[ "isBotWarfare" ] = true;
    if ( isdefined( request.personality ) &&
        maps\mp\bots\_bot_personality::bot_personality_exists( request.personality ) ) actor.bot_forced_personality = request.personality;
    request.actor = actor;
    request.slot = actor getentitynumber();
    request.connection = lobby_connection( actor );
    state.pending = request;
    // _bot::bot_player_connected runs added on the bot's own episode connection, which does not exist
    // yet here; the request is admitted when that has built its classes.
}

lobby_tick( state )
{
    if ( !isdefined( level.bot_lobby_state ) || state != level.bot_lobby_state || state.ending ) return;
    view = lobby_snapshot();
    settings = lobby_settings();
    if ( gettime() >= state.nextManage )
    {
        lobby_publish( view );
        lobby_skill_pass( view );
        state.nextManage = gettime() + 1500;
    }
    if ( lobby_service_pending( state, view ) ) return;
    manual = getdvarint( "bots_manage_add" );
    if ( manual > 0 )
    {
        state.manual += int( clamp( manual, 0, 64 ) );
        if ( state.manual > 64 ) state.manual = 64;
        setdvar( "bots_manage_add", 0 );
    }
    if ( state.requests.size > 0 )
    {
        request = state.requests[ 0 ];
        remaining = [];
        for ( n = 1; n < state.requests.size; n++ ) remaining[ remaining.size ] = state.requests[ n ];
        state.requests = remaining;
        if ( request.kind == "add" ) lobby_create( state, view, request );
        else if ( request.kind == "kick" ) lobby_manual_kick( state, view, settings, request );
        else
        {
            request.status = "unsupported";
            lobby_receipt( state, request, request.status );
            state.rejected++;
        }
        return;
    }
    state.requests = [];
    state.read = 0;
    if ( state.manual > 0 )
    {
        state.manual--;
        request = lobby_request( state, "add", undefined, undefined );
        request.personality = undefined;
        lobby_create( state, view, request );
        return;
    }
    reserve = 0;
    if ( view.humans == 0 && getdvar( "bw_ded_nonce" ) != "" ) reserve = 1;
    available = view.capacity - view.humans - view.spectators - reserve;
    target = lobby_fill_count( settings.mode, settings.amount, view.humans, view.spectators,
        settings.countSpec, settings.watch, view.axisHumans, view.alliesHumans, available );
    if ( view.bots.size < target )
    {
        request = lobby_request( state, "add", undefined, undefined );
        request.personality = undefined;
        lobby_create( state, view, request );
        return;
    }
    trim = ( maps\mp\bots\_bot_nextmatch::nm_get( "trim" ) == "1" );
    if ( view.bots.size > target && ( settings.kick || trim ) )
    {
        actor = getBotToKick();
        if ( isdefined( actor ) && lobby_bot( actor ) )
        {
            request = lobby_request( state, "kick", actor, lobby_connection( actor ) );
            state.pending = request;
            kick( actor getentitynumber(), "EXE_PLAYERKICKED" );
        }
        return;
    }
    if ( trim && view.bots.size <= target )
        maps\mp\bots\_bot_nextmatch::nm_set( "trim", "" );
    plan = lobby_team_plan( view, settings );
    index = lobby_transfer_index( view.records, plan );
    if ( index >= 0 )
    {
        item = view.records[ index ];
        if ( isdefined( item.actor ) && !item.connection.gone && isdefined( item.actor.bot_lobby_connection ) &&
            item.actor.bot_lobby_connection == item.connection &&
            isdefined( item.actor.team ) && item.actor maps\mp\bots\_bot::teamBots_may_move() )
        {
            request = lobby_request( state, "team", item.actor, item.connection );
            request.to = plan.to;
            state.pending = request;
            item.actor maps\mp\bots\_bot::teamBots_do_move( plan.to, plan.path );
        }
    }
    else if ( plan.to != "" )
    {
        for ( n = 0; n < view.records.size; n++ )
        {
            item = view.records[ n ];
            if ( item.team != plan.to && ( plan.from == "" || item.team == plan.from ) && !item.eligible )
            {
                maps\mp\bots\_bot::teamBots_note_held( plan.path );
                break;
            }
        }
    }
}

lobby_finish_watch( state )
{
    level waittill( "game_ended" );
    if ( !isdefined( level.bot_lobby_state ) || state != level.bot_lobby_state ) return;
    state.ending = true;
    if ( isdefined( state.pending ) ) lobby_receipt( state, state.pending, "level_end" );
    state.pending = undefined;
    state.requests = [];
    state.read = 0;
    state.manual = 0;
    state.blocked = false;
    if ( !getdvarint( "bots_main_kickBotsAtEnd" ) ) return;
    bots = lobby_bots();
    // Carry only when these clients are actually being removed. Ordinary
    // connected clients must not also receive a second manual-add carry.
    setdvar( "bots_manage_add", bots.size );
    for ( n = 0; n < bots.size; n++ )
    {
        if ( isdefined( bots[ n ] ) && lobby_bot( bots[ n ] ) ) kick( bots[ n ] getentitynumber() );
    }
}

lobby_run()
{
    state = lobby_state();
    if ( state.running || state.ending ) return;
    state.running = true;
    level thread lobby_finish_watch( state );
    level endon( "game_ended" );
    bot_wait_for_host();
    for ( ;; )
    {
        lobby_tick( state );
        wait 0.25;
    }
}

/* One queue and one in-flight engine transition. Menu requests retain their own
   exact completion receipt; state.last remains available to existing probes. */
lobby_queue( kind, personality )
{
    state = lobby_state();
    if ( state.ending || state.requests.size >= 64 || ( kind != "add" && kind != "kick" ) ) return undefined;
    request = lobby_request( state, kind, undefined, undefined );
    request.personality = personality;
    state.requests[ state.requests.size ] = request;
    return request;
}

lobby_manual( requester, connection, kind, count, personality )
{
    accepted = [];
    state = lobby_state();
    if ( !isdefined( requester ) || lobby_bot( requester ) || !requester lobby_host() ||
        !isdefined( connection ) || connection.gone || connection.owner != state.key ||
        !isdefined( requester.bot_lobby_connection ) || requester.bot_lobby_connection != connection ||
        state.ending || ( kind != "add" && kind != "kick" ) ) return accepted;
    count = int( clamp( count, 0, 64 ) );
    for ( n = 0; n < count; n++ )
    {
        request = lobby_queue( kind, personality );
        if ( !isdefined( request ) ) break;
        request.requester = connection;
        accepted[ accepted.size ] = request;
    }
    return accepted;
}

lobby_manual_kick( state, view, settings, request )
{
    // Select from the actual current dispatch snapshot, after the previous ACK.
    // Queuing 'kick all' never captures the same still-connected bot repeatedly.
    gt = getdvar( "g_gametype" );
    if ( isdefined( level.gametype ) ) gt = level.gametype;
    if ( isdefined( settings.gametype ) ) gt = settings.gametype;
    preferred = "axis";
    if ( gt != "jugg" )
    {
        if ( settings.team == "axis" || settings.team == "custom" ) preferred = "allies";
        else if ( settings.team == "autoassign" && view.axisBots <= view.alliesBots ) preferred = "allies";
    }
    index = lobby_kick_index( view.records, preferred );
    if ( index < 0 )
    {
        request.status = "no_bots";
        lobby_receipt( state, request, request.status );
        state.rejected++;
        return;
    }
    item = view.records[ index ];
    actor = item.actor;
    if ( !isdefined( actor ) || !lobby_bot( actor ) || item.connection.gone ||
        !isdefined( actor.bot_lobby_connection ) || actor.bot_lobby_connection != item.connection )
    {
        request.status = "stale";
        lobby_receipt( state, request, request.status );
        state.rejected++;
        return;
    }
    request.actor = actor;
    request.slot = item.slot;
    request.connection = item.connection;
    request.started = gettime();
    request.deadline = request.started + 10000;
    state.pending = request;
    kick( item.slot, "EXE_PLAYERKICKED" );
}
