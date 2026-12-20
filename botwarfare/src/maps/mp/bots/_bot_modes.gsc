/* Thin GSC mode adapter (all 20 stock IW5 gametypes).
   Pushes public match HUD state (brain_mode_v2), up to 32 generic spatial
   ObjectiveDescriptors (brain_obj_v2), and round-start public opposing-spawn
   priors (brain_spawn_prior_v2) into botnav.dll when bots_native_brain == 1.
   Canonical IW5 team_id everywhere (Lock #1): 0=neutral/none, 1=axis, 2=allies.
   CTF/oneflag strictly read level.teamflags + level.capzones. */

modes_native_supported()
{
    if ( !isdefined( level.gametype ) ) return false;
    gt = level.gametype;
    return gt == "war" || gt == "dm" || gt == "conf" || gt == "dom" || gt == "sd" ||
        gt == "ctf" || gt == "ctfpro" || gt == "oneflag" || gt == "koth" ||
        gt == "sab" || gt == "dd" || gt == "grnd" || gt == "tdef" ||
        gt == "gtnw" || gt == "arena" || gt == "vip" || gt == "infect" ||
        gt == "gun" || gt == "oic" || gt == "jugg" || gt == "tjugg";
}

modes_team_id( team )
{
    if ( !isdefined( team ) ) return 0;
    if ( team == "axis" ) return 1;
    if ( team == "allies" ) return 2;
    return 0;
}

// bots_sky_guns: 1 is sky guns, 2 is sky guns and the sky class. The aircraft list, the warning and the launcher rule are on
// at both. Anything else is off, as in the DLL (set_sky_guns).
modes_sky_on()
{
    v = getdvarint( "bots_sky_guns" );
    return v == 1 || v == 2;
}

// The plan's fixes that will always be on (section 2, "The interim step" in section 4). For now they're off unless sky guns
// are on, until they have passed verification. To turn one on by itself, replace its
// modes_sky_on() with 1. Both use the aircraft list, so the list is used when either is on.

// bots_sky_shadow: 1 enables indoor roof-shadow sky cover queries.
modes_sky_shadow_on()
{
    return getdvarint( "bots_sky_shadow" ) == 1;
}

// Either sky guns or sky shadow needs the live aircraft list pushed to the DLL.
modes_sky_list_on()
{
    return modes_sky_on() || modes_sky_shadow_on();
}

// The warning sees the AH-6 (1) and leaves out an AC-130 that isn't in use or has crashed (what is left of 2).
modes_fix_warning()
{
    return modes_sky_list_on();
}

// The launcher action waits for the lock (5) and stops for an enemy (6). They are one action, so they go together. Its
// choice of target also sees the AH-6 (1), checks ac130inuse (2) and never takes the bot's own aircraft (3).
modes_fix_launcher()
{
    return modes_sky_on();
}

modes_air_threat( for_team )
{
    if ( modes_fix_warning() ) return modes_sky_threat( for_team );
    lvl = 0;
    if ( isdefined( level.ac130player ) && ( for_team == "none" || ( isdefined( level.ac130player.team ) && level.ac130player.team != for_team ) ) )
        return 2;
    if ( isdefined( level.remote_mortar ) && ( for_team == "none" || ( isdefined( level.remote_mortar.team ) && level.remote_mortar.team != for_team ) ) )
        return 2;
    if ( isdefined( level.chopper ) && ( for_team == "none" || ( isdefined( level.chopper.team ) && level.chopper.team != for_team ) ) )
        lvl = 1;
    if ( isdefined( level.littlebird ) && ( for_team == "none" || ( isdefined( level.littlebird.team ) && level.littlebird.team != for_team ) ) )
        lvl = 1;
    return lvl;
}

/* THE ONE AIRCRAFT LIST. With bots_sky_guns 1 or 2
   (off by default), modes_air_threat and the launcher (brain_sky_* in _bot_episode.gsc) use it. Otherwise nothing does.
   Rides and helicopter calls will share it, and it replaces the two old readers (modes_air_threat and
   brain_air_target_pos) when its DLL op is there.
   modes_sky_list() returns an array with one struct for each aircraft that is up, on BOTH sides. Each user filters it:
   modes_sky_enemy() says whether one is an enemy's. Don't change the structs: everyone in this frame gets the same ones.
     kind   1 attack helicopter, 2 helicopter flown by a player, 3 Pave Low, 4 escort Osprey, 5 Osprey gunner, 6 AH-6,
            7 AC-130, 8 Reaper
     ent    the thing to aim at. For the AC-130, that is its plane model, not level.ac130 (the rig it circles on)
     team   "allies", "axis" or "none", and owner, the caller (undefined if they have left)
     t0     when this list first saw it. The game doesn't store it, so call this at least every 250 ms
     pos    its place, and vel, its velocity from the last list (units a second; zero if that is over 500 ms old)
     left   health left (the game counts damage up in damagetaken, so .health means nothing), -1 if it isn't known
     flares flares left. An attack helicopter and an AH-6 have none (the AH-6 dodges its first rocket instead)
   Verified against IW5 stock scripts: _helicopter.gsc, _escortairdrop, _ac130,
   _helicopter_guard, and _remotemortar.
   - level.chopper is every helicopter and Osprey, one at a time. It ends when one dies, crashes or leaves, and is then
     the next helicopter in the queue at once, so entities are compared, not only whether there is one.
   - The AH-6 is level.littlebirdguard. level.littlebird doesn't exist, and level.littlebirds also holds care packages,
     strafe runs and drones.
   - The AC-130's plane is there, hidden, for the whole match, and the setup code makes players[0] its player. So it
     needs ac130inuse too, and a crashed plane doesn't count.
   Left out on purpose: UAVs, strafe runs, care-package helicopters and drones (plan, 3.5). */
modes_sky_list()
{
    now = gettime();
    old = [];

    if ( isdefined( level.bot_sky ) )
    {
        if ( level.bot_sky.t == now ) return level.bot_sky.list;
        old = level.bot_sky.list;
    }

    list = [];
    c = level.chopper;
    if ( isdefined( c ) )
        list = modes_sky_add( list, old, now, modes_sky_heli( c ), c, c.team, c.owner, c.numflares );
    c = level.littlebirdguard;
    if ( isdefined( c ) )
        list = modes_sky_add( list, old, now, 6, c, c.team, c.owner, undefined );
    c = level.ac130player;
    if ( isdefined( c ) && isdefined( level.ac130inuse ) && level.ac130inuse && isdefined( level.ac130 ) &&
         isdefined( level.ac130.planemodel ) && !( isdefined( level.ac130.planemodel.crashed ) && level.ac130.planemodel.crashed ) )
        list = modes_sky_add( list, old, now, 7, level.ac130.planemodel, c.team, c, level.ac130.numflares );
    c = level.remote_mortar;
    if ( isdefined( c ) )
        list = modes_sky_add( list, old, now, 8, c, c.team, c.owner, c.numflares );

    level.bot_sky = spawnstruct();
    level.bot_sky.t = now;
    level.bot_sky.list = list;
    return list;
}

// Which of level.chopper's kinds this is. The attack helicopter's helitype is "" or "helicopter".
modes_sky_heli( c )
{
    if ( !isdefined( c.helitype ) ) return 1;
    if ( c.helitype == "minigun" ) return 2;
    if ( c.helitype == "flares" ) return 3;
    if ( c.helitype == "osprey" ) return 4;
    if ( c.helitype == "osprey_gunner" ) return 5;
    return 1;
}

modes_sky_add( list, old, now, kind, ent, team, owner, flares )
{
    if ( !isdefined( ent.origin ) ) return list;
    left = -1;
    if ( isdefined( ent.maxhealth ) )
    {
        left = ent.maxhealth;
        if ( isdefined( ent.damagetaken ) ) left -= ent.damagetaken;
        if ( left <= 0 ) return list;       // it has just been destroyed, and the game hasn't cleared it yet
    }

    a = spawnstruct();
    a.kind = kind; a.ent = ent; a.team = "none"; a.owner = owner;
    if ( isdefined( team ) ) a.team = team;
    a.t = now; a.t0 = now; a.pos = ent.origin; a.vel = ( 0, 0, 0 );
    a.left = left; a.flares = 0;
    if ( isdefined( flares ) ) a.flares = flares;

    for ( i = 0; i < old.size; i++ )
    {
        o = old[ i ];
        if ( o.kind != kind || !modes_sky_same( o.ent, ent ) || !modes_sky_same( o.owner, owner ) ) continue;
        a.t0 = o.t0;
        dt = now - o.t;
        if ( dt > 0 && dt <= 500 ) a.vel = ( a.pos - o.pos ) * ( 1000 / dt );
        break;
    }

    list[ list.size ] = a;
    return list;
}

// The same entity, or neither is there any more. Comparing an undefined one is a script error.
modes_sky_same( a, b )
{
    if ( !isdefined( a ) || !isdefined( b ) ) return !isdefined( a ) && !isdefined( b );
    return a == b;
}

// Whether an aircraft from the list is an enemy of this player or bot. In free-for-all, only its caller's isn't. One whose
// team isn't known is nobody's enemy, so nobody shoots at their own.
modes_sky_enemy( a, who )
{
    if ( isdefined( level.teambased ) && level.teambased )
        return isdefined( who.team ) && a.team != "none" && a.team != who.team;
    return !isdefined( a.owner ) || a.owner != who;
}

// modes_air_threat with bots_sky_guns 1 or 2, from the list: 2 for an AC-130 or Reaper, 1 for any other, 0 for none. Unlike the
// old reader, it sees the AH-6 and leaves out an AC-130 that isn't in use or has crashed. In free-for-all ("none"), every
// aircraft counts, as before. The launcher still never goes for the bot's own.
modes_sky_threat( for_team )
{
    lvl = 0;
    list = modes_sky_list();
    for ( i = 0; i < list.size; i++ )
    {
        a = list[ i ];
        if ( for_team != "none" && ( a.team == "none" || a.team == for_team ) ) continue;
        if ( a.kind >= 7 ) return 2;
        lvl = 1;
    }
    return lvl;
}

/* Lock #2: multi-spawn accumulation (mode=1 clear+add, mode=0 add, mode=2 add+commit ONCE). */
modes_commit_spawn_list( team_id, ents )
{
    if ( team_id != 1 && team_id != 2 ) return;
    if ( !isdefined( ents ) || !ents.size ) return;
    pts = [];
    for ( i = 0; i < ents.size; i++ )
    {
        if ( isdefined( ents[ i ] ) && isdefined( ents[ i ].origin ) )
            pts[ pts.size ] = ents[ i ].origin;
    }
    n = pts.size;
    if ( n <= 0 ) return;
    if ( n == 1 )
    {
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 402 /* brain_spawn_prior_v2 */, team_id, pts[ 0 ], 1 );
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 402 /* brain_spawn_prior_v2 */, team_id, pts[ 0 ], 2 );
        return;
    }
    for ( i = 0; i < n; i++ )
    {
        m = 0;
        if ( i == 0 ) m = 1;
        else if ( i == n - 1 ) m = 2;
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 402 /* brain_spawn_prior_v2 */, team_id, pts[ i ], m );
    }
}

modes_has_fixed_spawns( gt )
{
    return gt == "sd" || gt == "dd" || gt == "dom" || gt == "ctf" || gt == "ctfpro" ||
        gt == "oneflag" || gt == "sab" || gt == "grnd" || gt == "gtnw" ||
        gt == "war" || gt == "tdef" || gt == "arena" || gt == "vip" || gt == "tjugg";
}

modes_push_spawn_prior()
{
    gt = level.gametype;
    if ( gt == "sd" && isdefined( game[ "attackers" ] ) && isdefined( game[ "defenders" ] ) )
    {
        atk_id = modes_team_id( game[ "attackers" ] );
        def_id = modes_team_id( game[ "defenders" ] );
        modes_commit_spawn_list( atk_id, getentarray( "mp_sd_spawn_defender", "classname" ) );
        modes_commit_spawn_list( def_id, getentarray( "mp_sd_spawn_attacker", "classname" ) );
    }
    else if ( gt == "dd" && isdefined( game[ "attackers" ] ) && isdefined( game[ "defenders" ] ) )
    {
        atk_id = modes_team_id( game[ "attackers" ] );
        def_id = modes_team_id( game[ "defenders" ] );
        modes_commit_spawn_list( atk_id, getentarray( "mp_dd_spawn_defender_start", "classname" ) );
        modes_commit_spawn_list( def_id, getentarray( "mp_dd_spawn_attacker_start", "classname" ) );
    }
    else if ( gt == "dom" )
    {
        modes_commit_spawn_list( 1, getentarray( "mp_dom_spawn_allies_start", "classname" ) );
        modes_commit_spawn_list( 2, getentarray( "mp_dom_spawn_axis_start", "classname" ) );
    }
    else if ( gt == "ctf" || gt == "ctfpro" || gt == "oneflag" || gt == "gtnw" )
    {
        modes_commit_spawn_list( 1, getentarray( "mp_ctf_spawn_allies_start", "classname" ) );
        modes_commit_spawn_list( 2, getentarray( "mp_ctf_spawn_axis_start", "classname" ) );
    }
    else if ( gt == "sab" || gt == "grnd" )
    {
        modes_commit_spawn_list( 1, getentarray( "mp_sab_spawn_allies_start", "classname" ) );
        modes_commit_spawn_list( 2, getentarray( "mp_sab_spawn_axis_start", "classname" ) );
    }
    else if ( gt == "war" || gt == "tdef" || gt == "arena" || gt == "vip" || gt == "tjugg" )
    {
        modes_commit_spawn_list( 1, getentarray( "mp_tdm_spawn_allies_start", "classname" ) );
        modes_commit_spawn_list( 2, getentarray( "mp_tdm_spawn_axis_start", "classname" ) );
    }
}

modes_init()
{
    if ( !modes_native_supported() ) return;
    if ( isdefined( level.gametype ) && level.gametype == "infect" )
        level thread modes_infect_init();
    level thread modes_sync_think();
    level thread modes_sky_sync_think();
}

// Sky guns (plan 3.1): push modes_sky_list() to brain_sky_v2 every 50 ms while aircraft are up,
// every 250 ms while clear, and once with count 0 when the sky clears. Also tracks aircraft for
// brain_sky_down_v1 (Sec 3.6) and bots_class_change_debug skyrow telemetry (Sec 4).
modes_sky_debug_log( ev, tr, now, how, killer_ent )
{
    if ( getdvarint( "bots_class_change_debug" ) <= 0 ) return;
    dur = now - tr.t0;
    if ( dur < 0 ) dur = 0;
    f = [];
    f[ f.size ] = "e " + tr.ent_num + " t " + now + " ev " + ev + " num " + tr.num + " kind " + tr.kind;
    f[ f.size ] = " team " + tr.team + " own " + tr.owner_ent + " dur_ms " + dur + " how " + how + " killer " + killer_ent;
    maps\mp\bots\_bot_utility::BotPrintFields( "skyrow", f );
}

modes_sky_track_step( list, now )
{
    if ( !isdefined( level.bot_sky_tracked ) ) level.bot_sky_tracked = [];
    if ( !isdefined( level.bot_sky_seq ) ) level.bot_sky_seq = 0;
    tr = undefined; a = undefined; found = undefined;

    for ( i = 0; i < list.size; i++ )
    {
        a = list[ i ];
        found = undefined;
        for ( j = 0; j < level.bot_sky_tracked.size; j++ )
        {
            tr = level.bot_sky_tracked[ j ];
            if ( !tr.active ) continue;
            if ( tr.kind == a.kind && modes_sky_same( tr.ent, a.ent ) ) { found = tr; break; }
        }
        if ( !isdefined( found ) )
        {
            level.bot_sky_seq++;
            tr = spawnstruct();
            tr.num = level.bot_sky_seq;
            tr.kind = a.kind;
            tr.ent = a.ent;
            tr.ent_num = -1;
            if ( isdefined( a.ent ) ) tr.ent_num = a.ent getentitynumber();
            tr.team = "none";
            if ( isdefined( a.team ) ) tr.team = a.team;
            tr.owner = a.owner;
            tr.owner_ent = -1;
            tr.owner_human = 0;
            if ( isdefined( a.owner ) && isplayer( a.owner ) )
            {
                tr.owner_ent = a.owner getentitynumber();
                tr.owner_human = int( !( a.owner maps\mp\bots\_bot_utility::is_bot() ) );
            }
            tr.t0 = a.t0;
            tr.active = true;
            tr.ended_ms = 0;
            tr.shot_down = false;
            tr.killer_ent = -1;
            tr.seen_t = now;
            level.bot_sky_tracked[ level.bot_sky_tracked.size ] = tr;
            modes_sky_debug_log( "start", tr, now, "active", -1 );
        }
        else
        {
            found.seen_t = now;
        }
    }

    kept = [];
    for ( j = 0; j < level.bot_sky_tracked.size; j++ )
    {
        tr = level.bot_sky_tracked[ j ];
        if ( tr.active && tr.seen_t != now )
        {
            tr.active = false;
            tr.ended_ms = now;
            how = "expired";
            if ( tr.shot_down ) how = "shot_down";
            modes_sky_debug_log( "end", tr, now, how, tr.killer_ent );
        }
        if ( tr.active || now - tr.ended_ms < 2500 ) kept[ kept.size ] = tr;
    }
    level.bot_sky_tracked = kept;
}

// Sec 3.6: called on destroyed_helicopter / destroyed_killstreak; deduplicates AH-6 double-notify per aircraft.
modes_sky_note_down( shooter )
{
    if ( !isdefined( shooter ) || !isplayer( shooter ) || !( shooter maps\mp\bots\_bot_utility::is_bot() ) ) return;
    if ( !modes_sky_on() && getdvarint( "bots_class_change_debug" ) <= 0 ) return;
    if ( !isdefined( level.bot_sky_tracked ) || !level.bot_sky_tracked.size ) return;

    now = gettime();
    picked = undefined; tr = undefined;
    for ( j = level.bot_sky_tracked.size - 1; j >= 0; j-- )
    {
        tr = level.bot_sky_tracked[ j ];
        if ( tr.shot_down ) continue;
        if ( !tr.active && now - tr.ended_ms > 2000 ) continue;
        if ( isdefined( level.teambased ) && level.teambased )
        {
            if ( isdefined( shooter.team ) && tr.team == shooter.team ) continue;
        }
        else if ( isdefined( tr.owner ) && tr.owner == shooter ) continue;
        picked = tr;
        break;
    }
    if ( !isdefined( picked ) ) return;

    picked.shot_down = true;
    picked.killer_ent = shooter getentitynumber();
    if ( !picked.active ) modes_sky_debug_log( "end", picked, now, "shot_down", picked.killer_ent );

    if ( !modes_sky_on() ) return;
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
    pilot = picked.owner;
    pilot_present = int( isdefined( pilot ) && isplayer( pilot ) );
    pilot_ent = -1;
    if ( pilot_present ) pilot_ent = pilot getentitynumber();
    res = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 410 /* brain_sky_down_v1 */, shooter getentitynumber(),
        pilot_ent, picked.owner_human, pilot_present );
    if ( !isdefined( res ) || !isarray( res ) || res.size < 3 ) return;
    if ( res[ 0 ] == 6 )
    {
        if ( res[ 1 ] && pilot_present ) shooter maps\mp\bots\_bot_banter::banter_event( "sky_down", "hit", pilot );
        else shooter maps\mp\bots\_bot_banter::banter_event( "sky_down", "hit" );
    }
}

modes_sky_sync_think()
{
    level endon( "game_ended" );
    had_air = false;
    for ( ;; )
    {
        sky_on = modes_sky_list_on();
        dbg_on = getdvarint( "bots_class_change_debug" ) > 0;
        if ( !sky_on && !dbg_on )
        {
            had_air = false;
            wait 0.25;
            continue;
        }

        list = modes_sky_list();
        now = gettime();
        modes_sky_track_step( list, now );
        can_push = sky_on && getdvarint( "bots_native_brain" ) == 1 && isdefined( level.bot_builtins ) &&
                   isdefined( level.bot_builtins[ "botnav_op_v2" ] );

        if ( list.size > 0 )
        {
            if ( can_push )
            {
                n = list.size;
                if ( n > 4 ) n = 4;
                for ( i = 0; i < n; i++ )
                {
                    a = list[ i ];
                    ent_num = -1;
                    if ( isdefined( a.ent ) ) ent_num = a.ent getentitynumber();
                    own_num = -1;
                    if ( isdefined( a.owner ) ) own_num = a.owner getentitynumber();
                    age = now - a.t0;
                    if ( age < 0 ) age = 0;
                    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 407 /* brain_sky_v2 */, i, n, a.kind, ent_num,
                        modes_team_id( a.team ), own_num, a.pos, a.vel, a.left, a.flares, age );
                }
                had_air = true;
            }
            wait 0.05;
        }
        else
        {
            if ( had_air && can_push )
            {
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 407 /* brain_sky_v2 */, 0, 0 );
                had_air = false;
            }
            wait 0.25;
        }
    }
}

modes_sync_think()
{
    level endon( "game_ended" );
    pushed_round = -1;
    belief_tick = 0;
    for ( ;; )
    {
        if ( getdvarint( "bots_native_brain" ) != 1 || !isdefined( level.bot_builtins ) ||
             !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) || !modes_native_supported() )
        {
            wait 0.5;
            continue;
        }

        gt = level.gametype;
        rnd = 0;
        if ( isdefined( game[ "roundsPlayed" ] ) ) rnd = game[ "roundsPlayed" ];
        if ( pushed_round != rnd && maps\mp\_utility::gameflag( "prematch_done" ) )
        {
            modes_push_spawn_prior();
            pushed_round = rnd;
        }

        tb = isdefined( level.teambased ) && level.teambased;
        mflags = 0;
        if ( tb ) mflags += 1;
        // Sabotage Sudden Death (level.inovertime || level.disablespawning) sets kModeFlagFiniteLives.
        sab_sd = ( gt == "sab" ) && ( ( isdefined( level.inovertime ) && level.inovertime ) ||
                                      ( isdefined( level.disablespawning ) && level.disablespawning ) );
        if ( gt == "sd" || gt == "arena" || gt == "vip" || gt == "oic" || sab_sd ) mflags += 2;
        if ( modes_has_fixed_spawns( gt ) ) mflags += 4;
        planted = false;
        if ( gt == "dd" )
            planted = isdefined( level.bombsplanted ) && level.bombsplanted > 0;
        else if ( gt == "sd" || gt == "sab" )
            planted = isdefined( level.bombplanted ) && level.bombplanted &&
                !( isdefined( level.bombdefused ) && level.bombdefused ) &&
                !( isdefined( level.bombexploded ) && level.bombexploded );
        if ( planted ) mflags += 8;

        sc_ax = 0;
        sc_al = 0;
        // FFA (dm/gun/oic) and FFA Juggernaut (jugg, which sets level.teambased=1 in stock IW5)
        // pass top-2 player scores (leader vs runner-up) so 28-27 reads as a 1-point nail-biter instead of 28-0.
        is_ffa_scores = !tb || gt == "dm" || gt == "jugg" || gt == "gun" || gt == "oic";
        if ( is_ffa_scores && isdefined( level.players ) )
        {
            for ( i = 0; i < level.players.size; i++ )
            {
                p = level.players[ i ];
                if ( !isdefined( p ) || !isdefined( p.score ) ) continue;
                ps = p.score;
                if ( ps > sc_ax )
                {
                    sc_al = sc_ax;
                    sc_ax = ps;
                }
                else if ( ps > sc_al )
                {
                    sc_al = ps;
                }
            }
        }
        else if ( tb )
        {
            sc_ax = getteamscore( "axis" );
            sc_al = getteamscore( "allies" );
            if ( !isdefined( sc_ax ) && isdefined( game[ "teamScores" ] ) && isdefined( game[ "teamScores" ][ "axis" ] ) )
                sc_ax = game[ "teamScores" ][ "axis" ];
            if ( !isdefined( sc_al ) && isdefined( game[ "teamScores" ] ) && isdefined( game[ "teamScores" ][ "allies" ] ) )
                sc_al = game[ "teamScores" ][ "allies" ];
            if ( !isdefined( sc_ax ) ) sc_ax = 0;
            if ( !isdefined( sc_al ) ) sc_al = 0;
        }

        sl = maps\mp\_utility::getscorelimit();
        if ( ( gt == "sd" || gt == "dd" || gt == "sab" || gt == "arena" || gt == "vip" ) && sl <= 0 )
        {
            sl = maps\mp\_utility::getwatcheddvar( "winlimit" );
            if ( !isdefined( sl ) || sl <= 0 ) sl = 4;
        }
        tlim = int( maps\mp\_utility::gettimelimit() * 60000 );
        tleft = int( maps\mp\gametypes\_gamelogic::gettimeremaining() );
        if ( tleft < 0 ) tleft = 0;

        air_ax = 0;
        air_al = 0;
        if ( tb )
        {
            air_ax = modes_air_threat( "axis" );
            air_al = modes_air_threat( "allies" );
        }
        else
        {
            air_ax = modes_air_threat( "none" );
            air_al = air_ax;
        }

        bleft = 0;
        if ( planted )
        {
            if ( gt == "dd" && isdefined( level.bombzones ) )
            {
                // Demolition sets per-site ui_bombtimer_a / ui_bombtimer_b (and z.waittime); report soonest planted site.
                dd_keys = getarraykeys( level.bombzones );
                for ( i = 0; i < dd_keys.size; i++ )
                {
                    dz = level.bombzones[ dd_keys[ i ] ];
                    if ( !isdefined( dz ) || !( isdefined( dz.bombplanted ) && dz.bombplanted ) ) continue;
                    dl = modes_dd_site_bleft( dz, 0 );
                    if ( dl > 0 && ( bleft == 0 || dl < bleft ) ) bleft = dl;
                }
            }
            if ( bleft == 0 )
            {
                end_t = getdvarint( "ui_bomb_timer_endtime" );
                if ( end_t > gettime() ) bleft = end_t - gettime();
                else if ( gt == "sab" && isdefined( level.bombtimer ) && level.bombtimer > 0 )
                    bleft = int( level.bombtimer * 1000 );
            }
        }

        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 400 /* brain_mode_v2 */, mflags, sc_ax, sc_al, sl, tleft, tlim, rnd, air_ax, air_al, bleft );
        push_belief = ( belief_tick % 4 == 0 ) && maps\mp\bots\_bot_episode::belief_ready();
        if ( belief_tick % 4 == 0 && getdvarint( "bots_mode_strategy" ) >= 1 )
        {
            modes_banter_shift_step( gt );
            modes_push_human_ctx( gt );
        }
        belief_tick++;
        modes_push_objectives( gt, planted, bleft, push_belief );
        wait 0.25;
    }
}

// Per-team ~1 Hz human teammate context push (opcode 419 via botnav_op_v2).
// Uses canonical IW5 team_id via modes_team_id(): 1=axis, 2=allies.
modes_push_human_ctx( gt )
{
    if ( !isdefined( level.players ) || !isdefined( level.bot_builtins ) ||
         !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
        return;

    dz_crates = 0;
    crates = [];
    if ( gt == "grnd" )
    {
        crates = getentarray( "care_package", "targetname" );
        for ( i = 0; i < crates.size; i++ )
        {
            c = crates[ i ];
            if ( isdefined( c ) && isdefined( c.droptype ) && c.droptype == "airdrop_grnd" &&
                 isdefined( c.origin ) && !( isdefined( c.inuse ) && c.inuse ) )
                dz_crates++;
        }
    }

    if ( !isdefined( level.bot_human_ctx_pushed ) )
        level.bot_human_ctx_pushed = [];

    teams = [ "axis", "allies" ];
    for ( ti = 0; ti < 2; ti++ )
    {
        team = teams[ ti ];
        tid = modes_team_id( team );
        best = undefined;
        best_alive = false;
        best_ks = -1;

        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( !isdefined( p ) || !isplayer( p ) || p maps\mp\bots\_bot_utility::is_bot() ) continue;
            if ( !isdefined( p.team ) || p.team != team ) continue;
            palive = isalive( p ) && !( isdefined( p.fauxdead ) && p.fauxdead );
            pks = 0;
            if ( isdefined( p.pers ) && isdefined( p.pers[ "cur_kill_streak" ] ) )
                pks = int( p.pers[ "cur_kill_streak" ] );
            if ( !isdefined( best ) || ( palive && !best_alive ) || ( palive == best_alive && pks > best_ks ) )
            {
                best = p;
                best_alive = palive;
                best_ks = pks;
            }
        }

        if ( !isdefined( best ) )
        {
            if ( isdefined( level.bot_human_ctx_pushed[ team ] ) && level.bot_human_ctx_pushed[ team ] )
            {
                level.bot_human_ctx_pushed[ team ] = false;
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 419 /* brain_human_ctx_v1 */, tid, 0, 0, 0, 0, 0, dz_crates );
            }
            continue;
        }

        level.bot_human_ctx_pushed[ team ] = true;
        ks = best_ks;
        if ( ks < 0 ) ks = 0;
        ox = 0;
        oy = 0;
        oz = 0;
        if ( isdefined( best.origin ) )
        {
            ox = best.origin[ 0 ];
            oy = best.origin[ 1 ];
            oz = best.origin[ 2 ];
        }

        hflags = 1;
        if ( best_alive ) hflags += 2;

        if ( best_alive && isdefined( best.origin ) )
        {
            vel = best getvelocity();
            spd2 = vel[ 0 ] * vel[ 0 ] + vel[ 1 ] * vel[ 1 ];
            if ( spd2 >= 150 * 150 )
            {
                sprinting_pickup = false;
                if ( gt == "conf" && isdefined( level.dogtags ) )
                {
                    tkeys = getarraykeys( level.dogtags );
                    for ( i = 0; i < tkeys.size; i++ )
                    {
                        tag = level.dogtags[ tkeys[ i ] ];
                        if ( !isdefined( tag ) || !isdefined( tag.trigger ) || !isdefined( tag.curorigin ) ||
                             !isdefined( tag.interactteam ) || tag.interactteam == "none" ) continue;
                        if ( distancesquared( best.origin, tag.curorigin ) <= 380 * 380 )
                        {
                            sprinting_pickup = true;
                            break;
                        }
                    }
                }
                if ( !sprinting_pickup )
                {
                    if ( crates.size == 0 ) crates = getentarray( "care_package", "targetname" );
                    for ( i = 0; i < crates.size; i++ )
                    {
                        c = crates[ i ];
                        if ( !isdefined( c ) || !isdefined( c.origin ) || ( isdefined( c.inuse ) && c.inuse ) ) continue;
                        if ( distancesquared( best.origin, c.origin ) <= 380 * 380 )
                        {
                            sprinting_pickup = true;
                            break;
                        }
                    }
                }
                if ( sprinting_pickup ) hflags += 4;
            }
        }

        if ( ( isdefined( best.isbombcarrier ) && best.isbombcarrier ) ||
             isdefined( best.carryflag ) || isdefined( best.carryobject ) )
            hflags += 8;

        if ( gt == "grnd" && isdefined( level.grnd_zone ) && isdefined( level.grnd_zone.origin ) &&
             isdefined( best.origin ) && distancesquared( best.origin, level.grnd_zone.origin ) <= 600 * 600 )
            hflags += 16;

        stealth = false;
        if ( isdefined( best.perks ) &&
             ( best maps\mp\_utility::_hasperk( "specialty_blindeye" ) ||
               best maps\mp\_utility::_hasperk( "specialty_coldblooded" ) ||
               best maps\mp\_utility::_hasperk( "specialty_quieter" ) ) )
            stealth = true;
        if ( !stealth && best_alive )
        {
            bw = best getcurrentweapon();
            if ( isdefined( bw ) && issubstr( bw, "_silencer" ) ) stealth = true;
        }
        if ( stealth ) hflags += 32;

        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 419 /* brain_human_ctx_v1 */, tid, ks, ox, oy, oz, hflags, dz_crates );
    }
}

// 1 Hz transition check for rare Mode Banter callouts (strictly OFF when bots_mode_strategy == 0).
modes_banter_shift_step( gt )
{
    if ( !isdefined( level.bot_ms_prev ) ) level.bot_ms_prev = spawnstruct();
    st = level.bot_ms_prev;

    if ( gt == "dom" && isdefined( level.flags ) )
    {
        ax = 0;
        al = 0;
        for ( i = 0; i < level.flags.size; i++ )
        {
            f = level.flags[ i ];
            if ( !isdefined( f ) || !isdefined( f.useobj ) || !isdefined( f.useobj.ownerteam ) ) continue;
            if ( f.useobj.ownerteam == "axis" ) ax++;
            else if ( f.useobj.ownerteam == "allies" ) al++;
        }
        if ( isdefined( st.dom_ax ) && st.dom_ax < 2 && ax == 2 )
            maps\mp\bots\_bot_banter::banter_mode_shift( "axis", "dom_hold2" );
        if ( isdefined( st.dom_al ) && st.dom_al < 2 && al == 2 )
            maps\mp\bots\_bot_banter::banter_mode_shift( "allies", "dom_hold2" );
        st.dom_ax = ax;
        st.dom_al = al;
        return;
    }

    if ( ( gt == "ctf" || gt == "ctfpro" ) && isdefined( level.teamflags ) )
    {
        axf = level.teamflags[ "axis" ];
        alf = level.teamflags[ "allies" ];
        standoff = isdefined( axf ) && isdefined( alf ) && isdefined( axf.carrier ) && isdefined( alf.carrier );
        if ( standoff && !( isdefined( st.ctf_standoff ) && st.ctf_standoff ) )
        {
            maps\mp\bots\_bot_banter::banter_mode_shift( "allies", "ctf_standoff" );
            maps\mp\bots\_bot_banter::banter_mode_shift( "axis", "ctf_standoff" );
        }
        st.ctf_standoff = standoff;
        return;
    }

    if ( gt == "koth" && isdefined( level.radioobject ) && isdefined( level.radioobject.ownerteam ) )
    {
        own = level.radioobject.ownerteam;
        if ( ( own == "axis" || own == "allies" ) && ( !isdefined( st.hq_own ) || st.hq_own != own ) )
        {
            atk = "allies";
            if ( own == "allies" ) atk = "axis";
            maps\mp\bots\_bot_banter::banter_mode_shift( atk, "hq_flood" );
        }
        st.hq_own = own;
        return;
    }

    if ( gt == "grnd" && isdefined( level.grnd_zone ) && isdefined( level.grnd_zone.origin ) )
    {
        org = level.grnd_zone.origin;
        if ( isdefined( st.dz_org ) && distancesquared( st.dz_org, org ) > 64 * 64 )
            maps\mp\bots\_bot_banter::banter_mode_shift( "allies", "dz_shift" );
        st.dz_org = org;
        return;
    }

    if ( gt == "infect" && isdefined( level.infect_chosefirstinfected ) && level.infect_chosefirstinfected &&
         isdefined( level.infect_teamscores ) && isdefined( level.infect_teamscores[ "allies" ] ) )
    {
        last_surv = ( level.infect_teamscores[ "allies" ] == 1 );
        if ( last_surv && !( isdefined( st.inf_last ) && st.inf_last ) )
            maps\mp\bots\_bot_banter::banter_mode_shift( "axis", "last_survivor" );
        st.inf_last = last_surv;
    }
}

modes_obj_pos( obj )
{
    if ( !isdefined( obj ) || isarray( obj ) ) return undefined;
    if ( isdefined( obj.curorigin ) ) return obj.curorigin;
    if ( isdefined( obj.trigger ) && isdefined( obj.trigger.origin ) ) return obj.trigger.origin;
    if ( isdefined( obj.origin ) ) return obj.origin;
    return undefined;
}

// Cached ground-snap for floating/sunken capture origins (koth HQ, grnd Dropzone).
// At most 1-2 traces per spawn location; 0 per-tick cost on subsequent frames.
modes_ground_pos( pos )
{
    if ( !isdefined( pos ) ) return undefined;
    if ( !isdefined( level.bot_ground_pos_cache ) )
        level.bot_ground_pos_cache = [];
    key = "" + int( pos[ 0 ] ) + "_" + int( pos[ 1 ] ) + "_" + int( pos[ 2 ] );
    if ( isdefined( level.bot_ground_pos_cache[ key ] ) )
        return level.bot_ground_pos_cache[ key ];
    out = pos;
    tr = bullettrace( pos, pos - ( 0, 0, 320 ), false, undefined );
    if ( isdefined( tr ) && isdefined( tr[ "fraction" ] ) )
    {
        if ( tr[ "fraction" ] > 0 && tr[ "fraction" ] < 1 && isdefined( tr[ "position" ] ) )
            out = tr[ "position" ];
        else if ( tr[ "fraction" ] == 0 )
        {
            tr2 = bullettrace( pos + ( 0, 0, 40 ), pos - ( 0, 0, 16 ), false, undefined );
            if ( isdefined( tr2 ) && isdefined( tr2[ "fraction" ] ) &&
                 tr2[ "fraction" ] > 0 && tr2[ "fraction" ] < 1 && isdefined( tr2[ "position" ] ) )
                out = tr2[ "position" ];
        }
    }
    level.bot_ground_pos_cache[ key ] = out;
    return out;
}

// Per-site Demolition remaining bomb timer in ms (ui_bombtimer_a / ui_bombtimer_b + z.waittime).
modes_dd_site_bleft( z, fallback )
{
    now = gettime();
    if ( isdefined( z.label ) && z.label != "" )
    {
        end_t = getdvarint( "ui_bombtimer" + z.label );
        if ( end_t > now ) return end_t - now;
    }
    if ( isdefined( z.waittime ) && z.waittime > 0 )
        return int( z.waittime * 1000 );
    return fallback;
}

modes_push_objectives( gt, planted, bleft, push_belief )
{
    z3 = ( 0, 0, 0 );
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, -1, 0, z3, 0, 0, 0, 0, 0, -1, z3, 0, 0, 0 );

    if ( gt == "war" || gt == "dm" || gt == "gun" || gt == "oic" || gt == "infect" )
    {
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, z3, 0, 0, 0 );
        return;
    }

    slot = 0;
    if ( gt == "dom" && isdefined( level.flags ) )
    {
        ax_want = [];
        al_want = [];
        for ( i = 0; i < level.flags.size && slot < 32; i++ )
        {
            f = level.flags[ i ];
            if ( !isdefined( f ) || !isdefined( f.origin ) ) continue;
            own_s = f maps\mp\gametypes\dom::getflagteam();
            own = modes_team_id( own_s );
            if ( push_belief )
            {
                if ( own_s != "axis" && ax_want.size < 4 ) ax_want[ ax_want.size ] = f.origin;
                if ( own_s != "allies" && al_want.size < 4 ) al_want[ al_want.size ] = f.origin;
            }
            prog = 0.0;
            oflags = 0;
            if ( isdefined( f.useobj ) )
            {
                if ( isdefined( f.useobj.curprogress ) && isdefined( f.useobj.usetime ) && f.useobj.usetime > 0 )
                    prog = f.useobj.curprogress / f.useobj.usetime;
                if ( ( isdefined( f.useobj.claimteam ) && f.useobj.claimteam != "none" && f.useobj.claimteam != own_s ) ||
                     ( isdefined( level.dom_fl_t ) && isdefined( level.dom_fl_t[ i ] ) && level.dom_fl_t[ i ] > 0 ) )
                    oflags += 1;
            }
            urg = 0.80;
            if ( ( oflags & 1 ) != 0 ) urg = 0.95;
            else if ( own == 0 ) urg = 0.85;
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 1, f.origin, 96, own, prog, oflags, urg, -1, z3, 0, 1, 3 );
            slot++;
        }
        if ( push_belief )
        {
            belief_obj_push( 1, al_want );
            belief_obj_push( 2, ax_want );
        }
        return;
    }

    if ( gt == "conf" && isdefined( level.dogtags ) )
    {
        keys = getarraykeys( level.dogtags );
        for ( i = 0; i < keys.size && slot < 32; i++ )
        {
            tag = level.dogtags[ keys[ i ] ];
            if ( !isdefined( tag ) || !isdefined( tag.trigger ) || !isdefined( tag.curorigin ) ||
                 !isdefined( tag.interactteam ) || tag.interactteam == "none" || !isdefined( tag.victimteam ) ) continue;
            own = modes_team_id( tag.victimteam );
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 3, tag.curorigin, 40, own, 0, 0, 0.75, -1, z3, 0, 0, 2 );
            slot++;
        }
        return;
    }

    if ( gt == "sd" && isdefined( game[ "attackers" ] ) && isdefined( game[ "defenders" ] ) )
    {
        atk_id = modes_team_id( game[ "attackers" ] );
        def_id = modes_team_id( game[ "defenders" ] );
        b_pts = [];
        if ( planted )
        {
            pt = undefined;
            if ( isdefined( level.sdbombmodel ) && isdefined( level.sdbombmodel.origin ) )
                pt = level.sdbombmodel.origin;
            else if ( isdefined( level.bombzones ) && level.bombzones.size > 0 )
                pt = modes_obj_pos( level.bombzones[ 0 ] );
            if ( isdefined( pt ) )
            {
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 2, pt, 20, def_id, 0, 2, 1.0, -1, z3, bleft, 2, 3 );
                if ( push_belief ) b_pts[ 0 ] = pt;
            }
            if ( push_belief ) belief_obj_push( 0, b_pts );
            return;
        }

        mb = isdefined( level.multibomb ) && level.multibomb;
        if ( !mb && isdefined( level.sdbomb ) && !isdefined( level.sdbomb.carrier ) &&
             isdefined( level.sdbomb.curorigin ) && isdefined( level.sdbomb.interactteam ) && level.sdbomb.interactteam != "none" )
        {
            // oflags bit 7 (128 = kObjFlagDroppedBomb): distinguishes S&D dropped bomb from KC dog tags (bots_sd_fix).
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 3, level.sdbomb.curorigin, 20, def_id, 0, 128, 0.92, -1, z3, 0, 1, 2 );
            slot++;
            if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = level.sdbomb.curorigin;
        }

        if ( isdefined( level.bombzones ) )
        {
            keys = getarraykeys( level.bombzones );
            for ( i = 0; i < keys.size && slot + 1 < 32; i++ )
            {
                zp = modes_obj_pos( level.bombzones[ keys[ i ] ] );
                if ( !isdefined( zp ) ) continue;
                pflags = 4;
                if ( mb ) pflags = 0;
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 20, atk_id, 0, pflags, 0.88, -1, z3, 0, 0, 3 );
                slot++;
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 128, def_id, 0, 16, 0.85, -1, z3, 0, 2, 0 );
                slot++;
                if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = zp;
            }
        }
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( ( gt == "ctf" || gt == "ctfpro" || gt == "oneflag" ) && isdefined( level.teamflags ) )
    {
        for_ax = [];
        for_al = [];
        for_all = [];
        keys = getarraykeys( level.teamflags );
        for ( i = 0; i < keys.size && slot + 1 < 32; i++ )
        {
            k = keys[ i ];
            f = level.teamflags[ k ];
            fp = modes_obj_pos( f );
            if ( !isdefined( fp ) ) continue;
            t_id = modes_team_id( k );
            if ( push_belief )
            {
                if ( gt == "oneflag" )
                {
                    if ( for_all.size < 4 ) for_all[ for_all.size ] = fp;
                }
                else if ( t_id == 1 && for_ax.size < 4 )
                    for_ax[ for_ax.size ] = fp;
                else if ( t_id == 2 && for_al.size < 4 )
                    for_al[ for_al.size ] = fp;
            }
            if ( isdefined( f.carrier ) && isplayer( f.carrier ) && isdefined( f.carrier.team ) )
            {
                ct = f.carrier.team;
                c_id = modes_team_id( ct );
                del = 0;
                if ( isdefined( level.capzones ) && isdefined( level.capzones[ ct ] ) )
                {
                    dp = modes_obj_pos( level.capzones[ ct ] );
                    if ( isdefined( dp ) )
                    {
                        del = dp;
                        if ( push_belief )
                        {
                            if ( gt == "oneflag" )
                            {
                                if ( for_all.size < 4 ) for_all[ for_all.size ] = dp;
                            }
                            else if ( c_id == 2 && for_ax.size < 4 )
                                for_ax[ for_ax.size ] = dp;
                            else if ( c_id == 1 && for_al.size < 4 )
                                for_al[ for_al.size ] = dp;
                        }
                    }
                }
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 4, fp, 40, c_id, 0, 0, 0.95, f.carrier getentitynumber(), del, 0, 1, 3 );
                slot++;
            }
            else if ( f maps\mp\gametypes\_gameobjects::ishome() )
            {
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 3, fp, 20, t_id, 0, 32, 0.85, -1, 0, 0, 0, 3 );
                slot++;
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, fp, 128, t_id, 0, 16, 0.72, -1, 0, 0, 2, 0 );
                slot++;
            }
            else
            {
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 3, fp, 20, t_id, 0, 0, 0.92, -1, 0, 0, 1, 3 );
                slot++;
            }
        }
        if ( push_belief )
        {
            if ( gt == "oneflag" )
                belief_obj_push( 0, for_all );
            else
            {
                belief_obj_push( 1, for_ax );
                belief_obj_push( 2, for_al );
            }
        }
        return;
    }

    if ( gt == "koth" )
    {
        ro = level.radioobject;
        rp = modes_obj_pos( ro );
        if ( !isdefined( ro ) || !isdefined( ro.trigger ) || !isdefined( rp ) )
        {
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
            if ( push_belief ) belief_obj_push( 0, [] );
            return;
        }
        // Anchor trace start Z to actual radio prop height (+24 u) when below floating trigger so overhead decks are not hit.
        if ( isdefined( ro.visuals ) && ro.visuals.size > 0 && isdefined( ro.visuals[ 0 ] ) && isdefined( ro.visuals[ 0 ].origin ) )
            rp = ( rp[ 0 ], rp[ 1 ], min( rp[ 2 ], ro.visuals[ 0 ].origin[ 2 ] + 24 ) );
        rp = modes_ground_pos( rp );
        if ( push_belief )
        {
            hq = [];
            hq[ 0 ] = rp;
            belief_obj_push( 0, hq );
        }
        if ( !isdefined( ro.interactteam ) || ro.interactteam == "none" )
        {
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 1, rp, 112, 0, 0, 0, 0.55, -1, 0, 0, 1, 3 );
            return;
        }
        own_s = ro.ownerteam;
        own = modes_team_id( own_s );
        prog = 0.0;
        if ( isdefined( ro.curprogress ) && isdefined( ro.usetime ) && ro.usetime > 0 )
            prog = ro.curprogress / ro.usetime;
        oflags = 0;
        if ( own != 0 )
        {
            oflags += 8;
            if ( obj_flashing( ro, own_s ) == 1 ) oflags += 1;
        }
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 1, rp, 112, own, prog, oflags, 0.95, -1, 0, 0, 2, 4 );
        return;
    }

    if ( gt == "sab" )
    {
        b_pts = [];
        if ( planted && isdefined( level.bombzones ) )
        {
            keys = getarraykeys( level.bombzones );
            for ( i = 0; i < keys.size && slot < 32; i++ )
            {
                z = level.bombzones[ keys[ i ] ];
                if ( !isdefined( z ) || !isdefined( z.visibleteam ) || z.visibleteam == "none" ) continue;
                zp = modes_obj_pos( z );
                if ( !isdefined( zp ) ) continue;
                def_id = modes_team_id( z.ownerteam );
                sab_bleft = modes_dd_site_bleft( z, bleft );
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 20, def_id, 0, 2, 1.0, -1, 0, sab_bleft, 2, 3 );
                slot++;
                if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = zp;
            }
            if ( push_belief ) belief_obj_push( 0, b_pts );
            return;
        }
        if ( isdefined( level.sabbomb ) )
        {
            sp = modes_obj_pos( level.sabbomb );
            if ( !isdefined( level.sabbomb.carrier ) && isdefined( sp ) )
            {
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 3, sp, 20, 0, 0, 0, 0.95, -1, 0, 0, 0, 3 );
                slot++;
                if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = sp;
            }
            else if ( isdefined( level.sabbomb.carrier ) && isplayer( level.sabbomb.carrier ) && isdefined( level.sabbomb.carrier.team ) )
            {
                ct = level.sabbomb.carrier.team;
                c_id = modes_team_id( ct );
                et = maps\mp\_utility::getotherteam( ct );
                e_id = modes_team_id( et );
                if ( isdefined( sp ) )
                {
                    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 4, sp, 48, c_id, 0, 0, 0.85, level.sabbomb.carrier getentitynumber(), 0, 0, 1, 3 );
                    slot++;
                    if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = sp;
                }
                if ( isdefined( level.bombzones ) && isdefined( level.bombzones[ et ] ) )
                {
                    zp = modes_obj_pos( level.bombzones[ et ] );
                    if ( isdefined( zp ) )
                    {
                        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 20, c_id, 0, 4, 0.92, -1, 0, 0, 0, 3 );
                        slot++;
                        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 128, e_id, 0, 16, 0.85, -1, 0, 0, 2, 0 );
                        slot++;
                        if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = zp;
                    }
                }
            }
        }
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "dd" && isdefined( level.bombzones ) )
    {
        atk_id = 0;
        def_id = 0;
        b_pts = [];
        if ( isdefined( game[ "attackers" ] ) ) atk_id = modes_team_id( game[ "attackers" ] );
        if ( isdefined( game[ "defenders" ] ) ) def_id = modes_team_id( game[ "defenders" ] );
        keys = getarraykeys( level.bombzones );
        for ( i = 0; i < keys.size && slot + 1 < 32; i++ )
        {
            z = level.bombzones[ keys[ i ] ];
            if ( !isdefined( z ) || !isdefined( z.trigger ) ) continue;
            if ( !isdefined( z.visibleteam ) || z.visibleteam == "none" ) continue;
            if ( isdefined( z.bombplanted ) && z.bombplanted )
            {
                dp = modes_obj_pos( z );
                if ( !isdefined( dp ) ) continue;
                d_id = def_id;
                if ( isdefined( z.ownerteam ) && z.ownerteam != "neutral" ) d_id = modes_team_id( z.ownerteam );
                site_bleft = modes_dd_site_bleft( z, bleft );
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, dp, 20, d_id, 0, 2, 1.0, -1, 0, site_bleft, 2, 3 );
                slot++;
                if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = dp;
            }
            else if ( isdefined( z.interactteam ) && z.interactteam != "none" )
            {
                zp = modes_obj_pos( z );
                if ( !isdefined( zp ) ) continue;
                if ( isdefined( z.ownerteam ) && z.ownerteam == "neutral" )
                {
                    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 20, 0, 0, 4, 0.95, -1, 0, 0, 0, 4 );
                    slot++;
                }
                else
                {
                    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 20, atk_id, 0, 4, 0.88, -1, 0, 0, 0, 3 );
                    slot++;
                    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, zp, 128, def_id, 0, 16, 0.82, -1, 0, 0, 2, 0 );
                    slot++;
                }
                if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = zp;
            }
        }
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "grnd" )
    {
        b_pts = [];
        if ( isdefined( level.grnd_zone ) && isdefined( level.grnd_zone.origin ) )
        {
            gp = modes_ground_pos( level.grnd_zone.origin );
            // Stock grnd.gsc scoring circle radius is 300 u.
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 1, gp, 290, 0, 0, 0, 0.90, -1, 0, 0, 1, 5 );
            if ( push_belief ) b_pts[ 0 ] = gp;
        }
        else
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "tdef" )
    {
        b_pts = [];
        if ( isdefined( level.gameflag ) )
        {
            fp = modes_obj_pos( level.gameflag );
            if ( !isdefined( level.gameflag.carrier ) && isdefined( fp ) )
            {
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 3, fp, 20, 0, 0, 0, 0.90, -1, 0, 0, 0, 3 );
                if ( push_belief ) { b_pts[ 0 ] = fp; belief_obj_push( 0, b_pts ); }
                return;
            }
            if ( isdefined( level.gameflag.carrier ) && isplayer( level.gameflag.carrier ) && isdefined( fp ) )
            {
                c_id = modes_team_id( level.gameflag.carrier.team );
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 4, fp, 64, c_id, 0, 0, 0.90, level.gameflag.carrier getentitynumber(), 0, 0, 2, 3 );
                if ( push_belief ) { b_pts[ 0 ] = fp; belief_obj_push( 0, b_pts ); }
                return;
            }
        }
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "gtnw" )
    {
        b_pts = [];
        np = modes_obj_pos( level.nukesite );
        if ( isdefined( np ) && isdefined( level.nukesite.interactteam ) && level.nukesite.interactteam != "none" )
        {
            // Stock gtnw.gsc is a continuous 0..100 teamscore hill-hold (flips ownerteam at 1/100); keep own=0 so scorers hold through 100%.
            prog = max( getteamscore( "axis" ), getteamscore( "allies" ) ) / 100.0;
            if ( prog < 0.0 ) prog = 0.0;
            else if ( prog > 1.0 ) prog = 1.0;
            oflags = 0;
            if ( ( isdefined( level.nukesite.numtouching ) &&
                   isdefined( level.nukesite.numtouching[ "axis" ] ) && level.nukesite.numtouching[ "axis" ] > 0 &&
                   isdefined( level.nukesite.numtouching[ "allies" ] ) && level.nukesite.numtouching[ "allies" ] > 0 ) ||
                 ( isdefined( level.nukesite.touchlist ) &&
                   isdefined( level.nukesite.touchlist[ "axis" ] ) && level.nukesite.touchlist[ "axis" ].size > 0 &&
                   isdefined( level.nukesite.touchlist[ "allies" ] ) && level.nukesite.touchlist[ "allies" ].size > 0 ) )
                oflags += 1;
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 1, np, 96, 0, prog, oflags, 0.95, -1, 0, 0, 1, 6 );
            if ( push_belief ) b_pts[ 0 ] = np;
        }
        else
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "arena" )
    {
        b_pts = [];
        ap = modes_obj_pos( level.arenaflag );
        if ( isdefined( ap ) && isdefined( level.arenaflag.interactteam ) && level.arenaflag.interactteam != "none" )
        {
            own_s = "neutral";
            if ( isdefined( level.arenaflag.ownerteam ) ) own_s = level.arenaflag.ownerteam;
            own = modes_team_id( own_s );
            prog = 0.0;
            if ( isdefined( level.arenaflag.curprogress ) && isdefined( level.arenaflag.usetime ) && level.arenaflag.usetime > 0 )
                prog = level.arenaflag.curprogress / level.arenaflag.usetime;
            oflags = 0;
            if ( ( isdefined( level.arenaflag.numtouching ) &&
                   isdefined( level.arenaflag.numtouching[ "axis" ] ) && level.arenaflag.numtouching[ "axis" ] > 0 &&
                   isdefined( level.arenaflag.numtouching[ "allies" ] ) && level.arenaflag.numtouching[ "allies" ] > 0 ) ||
                 ( own != 0 &&
                   ( ( isdefined( level.arenaflag.claimteam ) && level.arenaflag.claimteam != "none" && level.arenaflag.claimteam != own_s ) ||
                     obj_flashing( level.arenaflag, own_s ) == 1 ) ) )
                oflags += 1;
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 1, ap, 80, own, prog, oflags, 0.95, -1, 0, 0, 1, 4 );
            if ( push_belief ) b_pts[ 0 ] = ap;
        }
        else
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "vip" )
    {
        atk_id = 0;
        def_id = 0;
        b_pts = [];
        if ( isdefined( game[ "attackers" ] ) ) atk_id = modes_team_id( game[ "attackers" ] );
        if ( isdefined( game[ "defenders" ] ) ) def_id = modes_team_id( game[ "defenders" ] );
        ex = modes_obj_pos( level.extractionzone );
        if ( isdefined( ex ) )
        {
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 2, ex, 128, def_id, 0, 16, 0.85, -1, 0, 0, 2, 0 );
            slot++;
            if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = ex;
        }
        if ( isdefined( level.players ) )
        {
            for ( i = 0; i < level.players.size; i++ )
            {
                p = level.players[ i ];
                if ( !isdefined( p ) || !isalive( p ) || !isdefined( p.isvip ) || !p.isvip ) continue;
                del = 0;
                if ( isdefined( ex ) ) del = ex;
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 4, p.origin, 64, atk_id, 0, 64, 0.95, p getentitynumber(), del, 0, 2, 0 );
                slot++;
                if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = p.origin;
                break;
            }
        }
        if ( slot == 0 )
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "jugg" )
    {
        b_pts = [];
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
        slot++;
        pub = ( isdefined( level.matchrules_showjuggworldicon ) && level.matchrules_showjuggworldicon ) ||
              ( isdefined( level.matchrules_showjuggradaricon ) && level.matchrules_showjuggradaricon );
        if ( pub && isdefined( level.jugg_juggernaut ) && isalive( level.jugg_juggernaut ) )
        {
            j_id = modes_team_id( level.jugg_juggernaut.team );
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 4, level.jugg_juggernaut.origin, 96, j_id, 0, 0, 0.80, level.jugg_juggernaut getentitynumber(), 0, 0, 0, 4 );
            if ( push_belief ) b_pts[ 0 ] = level.jugg_juggernaut.origin;
        }
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    if ( gt == "tjugg" )
    {
        b_pts = [];
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
        slot++;
        if ( isdefined( level.jugg_currjugg ) )
        {
            teams = [ "axis", "allies" ];
            for ( i = 0; i < teams.size; i++ )
            {
                t = teams[ i ];
                jp = level.jugg_currjugg[ t ];
                if ( !isdefined( jp ) || !isalive( jp ) ) continue;
                [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, slot, 4, jp.origin, 96, modes_team_id( t ), 0, 64, 0.80, jp getentitynumber(), 0, 0, 2, 0 );
                slot++;
                if ( push_belief && b_pts.size < 4 ) b_pts[ b_pts.size ] = jp.origin;
            }
        }
        if ( push_belief ) belief_obj_push( 0, b_pts );
        return;
    }

    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 401 /* brain_obj_v2 */, 0, 5, z3, 0, 0, 0, 0, 0.5, -1, 0, 0, 0, 0 );
}

obj_flashing( uo, team )
{
    if ( !isdefined( uo ) || !isdefined( uo.objpoints ) || !isdefined( uo.objpoints[ team ] ) || !isdefined( uo.objpoints[ team ].isflashing ) )
        return -1;
    if ( uo.objpoints[ team ].isflashing )
        return 1;
    return 0;
}

belief_obj_push( team_id, pts )
{
    n = pts.size;
    if ( n <= 0 )
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 202 /* belief_obj_v2 */, team_id );
    else if ( n == 1 )
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 202 /* belief_obj_v2 */, team_id, pts[ 0 ] );
    else if ( n == 2 )
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 202 /* belief_obj_v2 */, team_id, pts[ 0 ], pts[ 1 ] );
    else if ( n == 3 )
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 202 /* belief_obj_v2 */, team_id, pts[ 0 ], pts[ 1 ], pts[ 2 ] );
    else
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 202 /* belief_obj_v2 */, team_id, pts[ 0 ], pts[ 1 ], pts[ 2 ], pts[ 3 ] );
}

/* Classic MW3 Online Infected parity in Private Match / LAN.
   1. When Game Setup Default Classes are NOT customized (stock infect.gsc inUse checks),
      replaces stock's broken offline fallback (FMG9 Infected, fixed SPAS-12 Survivors, no TI)
      with authentic MW3 online Infected loadouts (empty USP .45 Tac Knife + Throwing Knife + TI
      for regular Infected; rotating classic Survivor + matching First Infected presets with Specialist).
      Strictly honors any custom class edited in Game Setup (checked independently per slot).
   2. When !matchMakingGame(), mirrors the 4 matchmaking-gated rules from stock infect.gsc:
      Pro perk upgrades + Survivor Scavenger Pro, Infected zero fall damage, Infected 1.2x speed,
      and Final Survivor periodic radar ping (10 s cycle / 4 s sweep when holding < 200 u). */
modes_infect_init()
{
    level endon( "game_ended" );
    tries = 0;
    while ( !isdefined( level.infect_loadouts ) && tries < 40 )
    {
        tries++;
        wait 0.05;
    }
    if ( isdefined( level.infect_loadouts ) )
        modes_infect_apply_loadouts();
    if ( maps\mp\_utility::matchmakinggame() ) return;
    level thread modes_infect_connect_watch();
    level thread modes_infect_radar_watch();
}

modes_infect_make_class( prim, patt1, patt2, pbuff, sec, satt1, equip, offhand, p1, p2, p3, stype, ks1, ks2, ks3 )
{
    c = [];
    c[ "loadoutPrimary" ] = prim;
    c[ "loadoutPrimaryAttachment" ] = patt1;
    c[ "loadoutPrimaryAttachment2" ] = patt2;
    c[ "loadoutPrimaryBuff" ] = pbuff;
    c[ "loadoutPrimaryCamo" ] = "none";
    c[ "loadoutPrimaryReticle" ] = "none";
    c[ "loadoutSecondary" ] = sec;
    c[ "loadoutSecondaryAttachment" ] = satt1;
    c[ "loadoutSecondaryAttachment2" ] = "none";
    c[ "loadoutSecondaryBuff" ] = "specialty_null";
    c[ "loadoutSecondaryCamo" ] = "none";
    c[ "loadoutSecondaryReticle" ] = "none";
    c[ "loadoutEquipment" ] = equip;
    c[ "loadoutOffhand" ] = offhand;
    c[ "loadoutPerk1" ] = p1;
    c[ "loadoutPerk2" ] = p2;
    c[ "loadoutPerk3" ] = p3;
    c[ "loadoutStreakType" ] = stype;
    c[ "loadoutKillstreak1" ] = ks1;
    c[ "loadoutKillstreak2" ] = ks2;
    c[ "loadoutKillstreak3" ] = ks3;
    c[ "loadoutDeathstreak" ] = "specialty_null";
    c[ "loadoutJuggernaut" ] = 0;
    return c;
}

modes_infect_apply_loadouts()
{
    using_rules = isusingmatchrulesdata();
    custom_inf = using_rules && getmatchrulesdata( "defaultClasses", "axis", 0, "class", "inUse" );
    custom_init = using_rules && getmatchrulesdata( "defaultClasses", "axis", 5, "class", "inUse" );
    custom_surv = using_rules && getmatchrulesdata( "defaultClasses", "allies", 0, "class", "inUse" );

    if ( !custom_inf )
    {
        // Stock _class.gsc: loadoutPrimary "throwingknife" + loadoutSecondary "none" gives
        // iw5_usp45_mp_tactical with 0/0 ammo natively, plus Throwing Knife + Tactical Insertion.
        level.infect_loadouts[ "axis" ] = modes_infect_make_class(
            "throwingknife", "none", "none", "specialty_null",
            "none", "none",
            "throwingknife_mp", "specialty_tacticalinsertion",
            "specialty_longersprint", "specialty_quickdraw", "specialty_quieter",
            "streaktype_assault", "none", "none", "none" );
    }

    if ( custom_surv && custom_init ) return;

    pick = randomint( 8 );
    prim = "iw5_striker"; patt1 = "grip"; pbuff = "specialty_moredamage";
    sec = "iw5_mp9"; satt1 = "none";
    equip = "claymore_mp"; offhand = "flash_grenade_mp";
    p3 = "specialty_bulletaccuracy";
    ks1 = "specialty_fastreload_ks"; ks2 = "specialty_longersprint_ks"; ks3 = "specialty_hardline_ks";

    if ( pick == 1 )
    {
        prim = "iw5_type95"; patt1 = "reflex"; pbuff = "specialty_marksman";
        sec = "iw5_fnfiveseven"; satt1 = "tactical";
        equip = "claymore_mp"; offhand = "concussion_grenade_mp";
        p3 = "specialty_quieter";
        ks1 = "specialty_fastreload_ks"; ks2 = "specialty_hardline_ks"; ks3 = "specialty_bulletaccuracy_ks";
    }
    else if ( pick == 2 )
    {
        prim = "iw5_pp90m1"; patt1 = "silencer"; pbuff = "specialty_longerrange";
        sec = "iw5_fnfiveseven"; satt1 = "tactical";
        equip = "bouncingbetty_mp"; offhand = "flash_grenade_mp";
        p3 = "specialty_bulletaccuracy";
        ks1 = "specialty_fastreload_ks"; ks2 = "specialty_longersprint_ks"; ks3 = "specialty_quieter_ks";
    }
    else if ( pick == 3 )
    {
        prim = "iw5_barrett"; patt1 = "xmags"; pbuff = "specialty_lightweight";
        sec = "iw5_fnfiveseven"; satt1 = "tactical";
        equip = "claymore_mp"; offhand = "flash_grenade_mp";
        p3 = "specialty_bulletaccuracy";
        ks1 = "specialty_fastreload_ks"; ks2 = "specialty_hardline_ks"; ks3 = "specialty_quieter_ks";
    }
    else if ( pick == 4 )
    {
        prim = "iw5_1887"; patt1 = "none"; pbuff = "specialty_moredamage";
        sec = "iw5_mp9"; satt1 = "none";
        equip = "bouncingbetty_mp"; offhand = "concussion_grenade_mp";
        p3 = "specialty_bulletaccuracy";
        ks1 = "specialty_fastreload_ks"; ks2 = "specialty_longersprint_ks"; ks3 = "specialty_hardline_ks";
    }
    else if ( pick == 5 )
    {
        prim = "iw5_p90"; patt1 = "xmags"; pbuff = "specialty_longerrange";
        sec = "iw5_fnfiveseven"; satt1 = "tactical";
        equip = "claymore_mp"; offhand = "flash_grenade_mp";
        p3 = "specialty_stalker";
        ks1 = "specialty_fastreload_ks"; ks2 = "specialty_longersprint_ks"; ks3 = "specialty_bulletaccuracy_ks";
    }
    else if ( pick == 6 )
    {
        prim = "iw5_mk14"; patt1 = "reflex"; pbuff = "specialty_marksman";
        sec = "iw5_fnfiveseven"; satt1 = "tactical";
        equip = "bouncingbetty_mp"; offhand = "flash_grenade_mp";
        p3 = "specialty_stalker";
        ks1 = "specialty_fastreload_ks"; ks2 = "specialty_hardline_ks"; ks3 = "specialty_bulletaccuracy_ks";
    }
    else if ( pick == 7 )
    {
        prim = "iw5_spas12"; patt1 = "grip"; pbuff = "specialty_moredamage";
        sec = "iw5_mp9"; satt1 = "none";
        equip = "claymore_mp"; offhand = "flash_grenade_mp";
        p3 = "specialty_quieter";
        ks1 = "specialty_fastreload_ks"; ks2 = "specialty_longersprint_ks"; ks3 = "specialty_bulletaccuracy_ks";
    }

    if ( !custom_surv )
    {
        level.infect_loadouts[ "allies" ] = modes_infect_make_class(
            prim, patt1, "none", pbuff,
            sec, satt1,
            equip, offhand,
            "specialty_scavenger", "specialty_quickdraw", p3,
            "streaktype_specialist", ks1, ks2, ks3 );
    }

    if ( !custom_init )
    {
        level.infect_loadouts[ "axis_initial" ] = modes_infect_make_class(
            prim, patt1, "none", pbuff,
            sec, satt1,
            "specialty_null", "none",
            "specialty_longersprint", "specialty_quickdraw", "specialty_bulletaccuracy",
            "streaktype_assault", "none", "none", "none" );
    }
}

modes_infect_connect_watch()
{
    level endon( "game_ended" );
    if ( isdefined( level.players ) )
    {
        for ( i = 0; i < level.players.size; i++ )
        {
            p = level.players[ i ];
            if ( isdefined( p ) && isplayer( p ) )
                p thread modes_infect_player_watch();
        }
    }
    for ( ;; )
    {
        level waittill( "connected", p );
        if ( isdefined( p ) && isplayer( p ) )
            p thread modes_infect_player_watch();
    }
}

modes_infect_player_watch()
{
    self notify( "bw_infect_watch_replaced" );
    self endon( "bw_infect_watch_replaced" );
    self endon( "disconnect" );
    level endon( "game_ended" );
    if ( isalive( self ) )
        self thread modes_infect_on_spawn();
    for ( ;; )
    {
        self waittill( "spawned_player" );
        self thread modes_infect_on_spawn();
    }
}

modes_infect_on_spawn()
{
    self endon( "death" );
    self endon( "disconnect" );
    level endon( "game_ended" );
    // One frame past stock infect.gsc::onspawnfinished() (0.05 s) so movscale & perks stick cleanly.
    wait 0.1;
    if ( !isdefined( self ) || !isalive( self ) || !isdefined( self.pers ) || !isdefined( self.pers[ "team" ] ) )
        return;

    if ( isdefined( level.infect_perks ) )
    {
        for ( i = 0; i < level.infect_perks.size; i++ )
        {
            pk = level.infect_perks[ i ];
            if ( self maps\mp\_utility::_hasperk( pk ) )
            {
                pro = tablelookup( "mp/perktable.csv", 1, pk, 8 );
                if ( isdefined( pro ) && pro != "" && pro != "specialty_null" && !self maps\mp\_utility::_hasperk( pro ) )
                    self maps\mp\_utility::giveperk( pro, 0 );
            }
        }
    }

    tm = self.pers[ "team" ];
    if ( tm == "allies" )
    {
        if ( !self maps\mp\_utility::_hasperk( "specialty_scavenger" ) )
        {
            self maps\mp\_utility::giveperk( "specialty_scavenger", 0 );
            pro = tablelookup( "mp/perktable.csv", 1, "specialty_scavenger", 8 );
            if ( isdefined( pro ) && pro != "" && pro != "specialty_null" && !self maps\mp\_utility::_hasperk( pro ) )
                self maps\mp\_utility::giveperk( pro, 0 );
        }
    }
    else if ( tm == "axis" )
    {
        if ( isdefined( self.isinitialinfected ) && !self maps\mp\_utility::_hasperk( "specialty_longersprint" ) )
        {
            self maps\mp\_utility::giveperk( "specialty_longersprint", 0 );
            pro = tablelookup( "mp/perktable.csv", 1, "specialty_longersprint", 8 );
            if ( isdefined( pro ) && pro != "" && pro != "specialty_null" && !self maps\mp\_utility::_hasperk( pro ) )
                self maps\mp\_utility::giveperk( pro, 0 );
        }

        if ( !self maps\mp\_utility::_hasperk( "specialty_falldamage" ) )
            self maps\mp\_utility::giveperk( "specialty_falldamage", 0 );

        if ( self maps\mp\_utility::_hasperk( "specialty_longersprint" ) )
        {
            self maps\mp\_utility::giveperk( "specialty_lightweight", 0 );
            self setmovespeedscale( 1.2 );
        }
    }
}

modes_infect_radar_watch()
{
    level endon( "game_ended" );
    radar_on = 0;
    level.infect_axis_radar_on = 0;
    tracked = undefined;
    last_pos = ( 0, 0, 0 );
    phase_t = 0;
    for ( ;; )
    {
        wait 0.25;
        ready = isdefined( level.infect_chosefirstinfected ) && level.infect_chosefirstinfected &&
                isdefined( level.infect_teamscores ) && isdefined( level.infect_teamscores[ "allies" ] ) &&
                level.infect_teamscores[ "allies" ] == 1;
        surv = undefined;
        if ( ready && isdefined( level.players ) )
        {
            for ( i = 0; i < level.players.size; i++ )
            {
                p = level.players[ i ];
                if ( isdefined( p ) && isplayer( p ) && isdefined( p.team ) && p.team == "allies" )
                {
                    surv = p;
                    break;
                }
            }
        }
        if ( !isdefined( surv ) || !isalive( surv ) || surv maps\mp\_utility::isjuggernaut() )
        {
            if ( radar_on )
            {
                setteamradar( "axis", 0 );
                level.infect_axis_radar_on = 0;
                radar_on = 0;
            }
            tracked = undefined;
            continue;
        }
        now = gettime();
        if ( !isdefined( tracked ) || tracked != surv )
        {
            tracked = surv;
            last_pos = surv.origin;
            phase_t = now;
            level.radarmode[ "axis" ] = "normal_radar";
            setteamradarstrength( "axis", 1 );
            if ( isdefined( level.players ) )
            {
                for ( i = 0; i < level.players.size; i++ )
                {
                    p = level.players[ i ];
                    if ( isdefined( p ) && isdefined( p.team ) && p.team == "axis" )
                        p.radarmode = "normal_radar";
                }
            }
            continue;
        }
        if ( radar_on && now - phase_t >= 4000 )
        {
            setteamradar( "axis", 0 );
            level.infect_axis_radar_on = 0;
            radar_on = 0;
        }
        if ( now - phase_t >= 10000 )
        {
            if ( distance( last_pos, surv.origin ) < 200 )
            {
                level.radarmode[ "axis" ] = "normal_radar";
                setteamradarstrength( "axis", 1 );
                setteamradar( "axis", 1 );
                level.infect_axis_radar_on = 1;
                radar_on = 1;
                if ( isdefined( level.players ) )
                {
                    for ( i = 0; i < level.players.size; i++ )
                    {
                        p = level.players[ i ];
                        if ( !isdefined( p ) ) continue;
                        if ( isdefined( p.team ) && p.team == "axis" )
                            p.radarmode = "normal_radar";
                        p playlocalsound( "recondrone_tag" );
                    }
                }
            }
            last_pos = surv.origin;
            phase_t = now;
        }
    }
}
