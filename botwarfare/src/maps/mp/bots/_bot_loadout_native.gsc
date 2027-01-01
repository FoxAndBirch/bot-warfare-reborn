// Lab-only operands and receipts for the loadout shadow.
kit_shadow_mode()
{
    if ( getdvar( "bots_loadout_shadow_probe" ) == "" ) setdvar( "bots_loadout_shadow_probe", 0 );
    return getdvarint( "bots_loadout_shadow_probe" );
}

kit_shadow_round()
{
    if ( isdefined( game[ "roundsPlayed" ] ) ) return game[ "roundsPlayed" ];
    return 0;
}

kit_shadow_class_tie( class, ordinal, taste, source )
{
    if ( !isdefined( level.bot_builtins ) ) return;
    mode = kit_shadow_mode();
    if ( mode <= 0 || self getentitynumber() % 4 ) return;
    value = "off"; us = 0;
    if ( mode > 1 )
    {
        value = "missing";
        if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        {
            pair = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "loadout_class_tie_shadow_v1", taste, class, ordinal );
            if ( isdefined( pair ) && pair.size == 2 ) { value = pair[ 0 ]; us = pair[ 1 ]; }
        }
    }
    ord = maps\mp\bots\_bot_utility::bot_str( ordinal );
    logprint( "L4T|e=" + self getentitynumber() + "|round=" + kit_shadow_round() + "|t=" + gettime() + "|class=" + class +
              "|ordinal=" + ord + "|seed=" + taste + "|source=" + source +
              "|native=" + value + "|us=" + us + "\n" );
}

kit_shadow_rng( entity, site )
{
    if ( !isdefined( level.bot_builtins ) ) return;
    if ( kit_shadow_mode() <= 0 ) return;
    logprint( "L4R|e=" + entity + "|round=" + kit_shadow_round() + "|t=" + gettime() + "|site=" + site + "\n" );
}

kit_shadow_build( phase, reason, ok )
{
    if ( !isdefined( level.bot_builtins ) ) return;
    if ( kit_shadow_mode() <= 0 ) return;
    logprint( "L4B|" + phase + "|e=" + self getentitynumber() + "|round=" + kit_shadow_round() +
        "|t=" + gettime() + "|reason=" + reason + "|ok=" + int( ok ) + "\n" );
}

kit_shadow_pick( chosen, reason, mode )
{
    if ( !isdefined( level.bot_builtins ) ) return;
    if ( kit_shadow_mode() <= 0 ) return;
    logprint( "L4C|e=" + self getentitynumber() + "|round=" + kit_shadow_round() + "|t=" + gettime() +
        "|chosen=" + chosen + "|reason=" + reason + "|mode=" + mode + "\n" );
}

kit_shadow_list( items )
{
    out = "";
    for ( i = 0; i < items.size; i++ )
    {
        if ( i ) out += "/";
        out += items[ i ];
    }
    return out;
}

kit_wire_equipment_members( items )
{
    if ( items.size <= 8 ) return kit_shadow_list( items );

    // GSC has already drawn from the original weighted list. Native only needs membership.
    seen = [];
    unique = [];
    for ( i = 0; i < items.size; i++ )
    {
        name = items[ i ];
        if ( isdefined( seen[ name ] ) ) continue;
        seen[ name ] = true;
        unique[ unique.size ] = name;
    }
    return kit_shadow_list( unique );
}

kit_shadow_record( record )
{
    if ( !isdefined( record ) ) return "-";
    out = "";
    for ( slot = 0; slot < 2; slot++ )
    {
        gun = record.weapons[ slot ];
        if ( slot ) out += "/";
        out += gun.weapon + "/" + gun.buff + "/" + gun.atts[ 0 ] + "/" + gun.atts[ 1 ] + "/" + gun.camo + "/" + gun.reticle;
    }
    out += "/" + record.perks[ 0 ] + "/" + record.perks[ 1 ] + "/" + record.perks[ 2 ] + "/" + record.perks[ 3 ];
    out += "/" + record.perks[ 5 ] + "/" + record.perks[ 6 ] + "/" + record.deathstreak;
    return out + "/" + record.streaks[ 0 ] + "/" + record.streaks[ 1 ] + "/" + record.streaks[ 2 ];
}

kit_shadow_ctx( ticket, ctx, forced, snapshot )
{
    op = level.bot_builtins[ "botnav_op_v2" ];
    [[ op ]]( "loadout_shadow_v1_text", ticket, ctx.primary_request, ctx.primary_exclude, ctx.primary_pref, ctx.primary_atts,
        ctx.secondary_required, ctx.secondary_pref, ctx.secondary_atts, ctx.tactical, ctx.lethal, ctx.tactical_want, ctx.lethal_want, ctx.intents );
    [[ op ]]( "loadout_shadow_v1_numbers", ticket, int( ctx.job_needs ), ctx.mag_floor, ctx.mag_weight, ctx.reach_min,
        int( ctx.zoom_want ), ctx.want_range, ctx.want_hip, ctx.range_tol, int( ctx.overkill_known ), ctx.overkill,
        int( ctx.carry_weight ), ctx.zoom_lean, int( ctx.aa_role ) );
    [[ op ]]( "loadout_shadow_v1_pool", ticket, "primary", kit_shadow_list( ctx.pools[ "primary" ] ) );
    [[ op ]]( "loadout_shadow_v1_force", ticket, "primary", kit_shadow_list( ctx.force_primary ), forced.primary );
    if ( snapshot ) return;
    kinds = strtok( "secondary,tactical,lethal,perk1,perk2,perk3,perk4,perk5", "," );
    for ( i = 0; i < kinds.size; i++ )
        [[ op ]]( "loadout_shadow_v1_pool", ticket, kinds[ i ], kit_shadow_list( ctx.pools[ kinds[ i ] ] ) );
    [[ op ]]( "loadout_shadow_v1_force", ticket, "secondary", kit_shadow_list( ctx.force_secondary ), forced.secondary );
    [[ op ]]( "loadout_shadow_v1_force", ticket, "tactical", kit_wire_equipment_members( ctx.force_tactical ), forced.tactical );
    [[ op ]]( "loadout_shadow_v1_force", ticket, "lethal", kit_wire_equipment_members( ctx.force_lethal ), forced.lethal );
}

kit_shadow_gun( ticket, weapon, attachments, buffs )
{
    cal = maps\mp\bots\_bot_weaponcal::bot_cal( weapon );
    type = maps\mp\bots\_bot_personality::bot_weapon_type( weapon );
    range = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( weapon );
    long_reach = maps\mp\bots\_bot_weaponcal::bot_cal_long_reach_of( weapon );
    clip = weaponclipsize( weapon + "_mp" );
    weight = int( cal.weight * 1000 + 0.5 );
    zoom = maps\mp\bots\_bot_weaponcal::bot_cal_zoom_of( weapon );
    class_zoom = maps\mp\bots\_bot_weaponcal::bot_cal_zoom_class( weapon );
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( "loadout_shadow_v1_gun", ticket, weapon, type, cal.range, range, long_reach,
        cal.hip, cal.kick, int( clip ), weight, int( zoom ), int( class_zoom ), kit_shadow_list( buffs ), kit_shadow_list( attachments ) );
}

kit_shadow_guns( ticket, ctx, snapshot )
{
    sources = [ ctx.pools[ "primary" ], ctx.force_primary ];
    if ( !snapshot )
    {
        sources[ sources.size ] = ctx.pools[ "secondary" ];
        sources[ sources.size ] = ctx.force_secondary;
    }
    seen = []; att_seen = []; opts = []; buffs = []; name = ""; type = "";
    for ( k = 0; k < sources.size; k++ )
    {
        tokens = sources[ k ];
        for ( i = 0; i < tokens.size; i++ )
        {
            name = tokens[ i ];
            if ( isdefined( seen[ name ] ) ) continue;
            seen[ name ] = true;
            opts = []; buffs = [];
            if ( !snapshot )
            {
                opts = maps\mp\bots\_bot_loadout::kit_attachment_pool( name );
                type = maps\mp\bots\_bot_personality::bot_weapon_type( name );
                buffs = maps\mp\bots\_bot_weaponcal::bot_cal_excl_filter( maps\mp\bots\_bot_loadout::kit_proficiencies( type ), name );
                buffs[ buffs.size ] = "specialty_null";
                for ( att = 0; att < opts.size; att++ )
                    if ( opts[ att ] != "none" ) att_seen[ opts[ att ] ] = true;
            }
            kit_shadow_gun( ticket, name, opts, buffs );
        }
    }
    return getarraykeys( att_seen );
}

kit_shadow_catalog( ticket, ctx, snapshot )
{
    opts = kit_shadow_guns( ticket, ctx, snapshot );
    if ( snapshot ) return;
    op = level.bot_builtins[ "botnav_op_v2" ];
    for ( i = 0; i < opts.size; i++ )
    {
        pass = [];
        for ( j = 0; j < opts.size; j++ )
            if ( maps\mp\bots\_bot_loadout::kit_attachments_compatible( opts[ i ], opts[ j ] ) )
                pass[ pass.size ] = opts[ j ];
        [[ op ]]( "loadout_shadow_v1_compatible", ticket, opts[ i ], kit_shadow_list( pass ) );
    }
    names = maps\mp\bots\_bot_loadout::kit_catalog( "streak" );
    empty = [];
    for ( i = 0; i < names.size; i++ )
    {
        token = names[ i ];
        assault = maps\mp\bots\_bot_loadout::kit_streak_group( "streaktype_assault", token, empty );
        support = maps\mp\bots\_bot_loadout::kit_streak_group( "streaktype_support", token, empty );
        specialist = maps\mp\bots\_bot_loadout::kit_streak_group( "streaktype_specialist", token, empty );
        cost = maps\mp\bots\_bot_loadout::kit_streak_cost( token );
        [[ op ]]( "loadout_shadow_v1_streak", ticket, token, assault, support, specialist, cost );
    }
    wants = maps\mp\bots\_bot_loadout::kit_words( ctx.intents + ",sustain,close" );
    for ( i = 0; i < wants.size; i++ )
        [[ op ]]( "loadout_shadow_v1_intent", ticket, wants[ i ], maps\mp\bots\_bot_personality::intent_perks( wants[ i ] ) );
}

kit_shadow_result( ctx, kind, forced, expected, outcome, plan, source )
{
    mode = kit_shadow_mode();
    if ( mode <= 0 || ctx.entity % 4 ) return;
    ticket = 0; answer = "off"; us = 0; native_us = 0; status = "off";
    got_mode = "-";
    if ( mode > 1 )
    {
        answer = "-"; status = "missing";
        if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) &&
             ( isdefined( level.bot_weapon_types ) || ( isdefined( level.bot_weapon_types_native ) && level.bot_weapon_types_native ) ) &&
             isdefined( level.bot_cal_default ) )
        {
            op = level.bot_builtins[ "botnav_op_v2" ];
            ticket = [[ op ]]( "loadout_shadow_v1_begin", ctx.seed, kind );
            if ( isdefined( ticket ) )
            {
                reply = kit_submit_sample( ticket, ctx, kind, forced, plan, source, mode == 3, false );
                if ( isdefined( reply ) )
                {
                    got_mode = reply[ 0 ]; answer = reply[ 1 ]; us = reply[ 2 ]; native_us = reply[ 3 ];
                    status = "different";
                    if ( answer == expected && ( kind != "vary" || got_mode == outcome ) ) status = "equal";
                }
            }
        }
    }
    key = "|e=" + ctx.entity + "|round=" + kit_shadow_round() + "|t=" + gettime() + "|reason=" + ctx.reason +
        "|seed=" + ctx.seed + "|kind=" + kind + "|ticket=" + maps\mp\bots\_bot_utility::bot_str( ticket );
    logprint( "L4P|src" + key + "|out=" + outcome + "|value=" + expected + "\n" );
    logprint( "L4P|nat" + key + "|out=" + got_mode + "|value=" + answer + "|status=" + status + "|us=" + us + "|native_us=" + native_us + "\n" );
}

kit_shadow_snapshot( ctx, forced, picked )
{
    if ( !isdefined( level.bot_builtins ) ) return;
    if ( kit_shadow_mode() <= 0 || ctx.entity % 4 ) return;
    offered = spawnstruct(); offered.primary = forced;
    selected = "-";
    if ( isdefined( picked ) ) selected = picked;
    kit_shadow_result( ctx, "snapshot", offered, selected, "snapshot" );
}

kit_shadow_plan( ctx, forced, record )
{
    if ( !isdefined( level.bot_builtins ) ) return;
    if ( kit_shadow_mode() <= 0 || ctx.entity % 4 ) return;
    outcome = "plan";
    if ( !isdefined( record ) ) outcome = "undefined";
    kit_shadow_result( ctx, "plan", forced, kit_shadow_record( record ), outcome );
}

kit_shadow_variation( ctx, plan, source, varied )
{
    if ( !isdefined( level.bot_builtins ) ) return;
    if ( kit_shadow_mode() <= 0 || ctx.entity % 4 ) return;
    kit_shadow_result( ctx, "vary", spawnstruct(), kit_shadow_record( varied ), ctx.vary, plan, source );
}

kit_native_ready()
{
    if ( getdvarint( "bots_loadout_shadow_probe" ) > 0 || !isdefined( level.bot_builtins ) ||
         !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return false;
    if ( !isdefined( level.bot_loadout_native ) )
    {
        ready = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( "loadout_live_v1" );
        if ( !isdefined( ready ) || ready != 1 ) return false;
        level.bot_loadout_native = true;
    }
    return true;
}

kit_planner_available()
{
    if ( kit_native_ready() ) return true;
    // The uncut archive can still run the reference bodies.
    return true;
}

kit_missing_planner()
{
    if ( isdefined( level.bot_loadout_missing_planner ) ) return;
    level.bot_loadout_missing_planner = true;
    println( "BW loadout WARNING planner unavailable (DLL pairing or shadow probe enabled)" );
}

kit_native_warning( kind, op, arg, check )
{
    if ( !isdefined( level.bot_loadout_native_failures ) ) level.bot_loadout_native_failures = 0;
    level.bot_loadout_native_failures++;
    if ( level.bot_loadout_native_failures == 1 )
        println( "BW loadout WARNING kind=" + kind + " op=" + op + " arg=" + arg + " check=" + check );
}

kit_direct_seed()
{
    level.bot_loadout_direct = false;
    level.bot_loadout_direct_tried = true;
    level.bot_loadout_direct_tubes = getdvarint( "bots_loadout_weapon_tubes" );
    level.bot_loadout_direct_excl = getdvarint( "bots_cal_exclude" );
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
        return false;
    // Ensure dbglue::g_weapon_types is populated before committing the direct wdglue catalog.
    maps\mp\bots\_bot_personality::bot_weapon_type( "iw5_m4" );
    op = level.bot_builtins[ "botnav_op_v2" ];
    ok = [[ op ]]( 657 /* loadout_seed_reset_v1 */ );
    if ( !isdefined( ok ) || ok != 1 ) return false;
    sources = [ maps\mp\bots\_bot_loadout::kit_catalog( "primary" ),
                maps\mp\bots\_bot_loadout::kit_catalog( "secondary" ) ];
    seen = [];
    att_seen = [];
    for ( k = 0; k < sources.size; k++ )
    {
        tokens = sources[ k ];
        for ( i = 0; i < tokens.size; i++ )
        {
            name = tokens[ i ];
            if ( isdefined( seen[ name ] ) ) continue;
            seen[ name ] = true;
            opts = maps\mp\bots\_bot_loadout::kit_attachment_pool( name );
            clip = int( weaponclipsize( name + "_mp" ) );
            ok = [[ op ]]( 658 /* loadout_seed_gun_v1 */, name, clip, kit_shadow_list( opts ) );
            if ( !isdefined( ok ) || ok != 1 ) return false;
            for ( att = 0; att < opts.size; att++ )
                if ( opts[ att ] != "none" ) att_seen[ opts[ att ] ] = true;
        }
    }
    atts = getarraykeys( att_seen );
    for ( i = 0; i < atts.size; i++ )
    {
        pass = [];
        for ( j = 0; j < atts.size; j++ )
            if ( maps\mp\bots\_bot_loadout::kit_attachments_compatible( atts[ i ], atts[ j ] ) )
                pass[ pass.size ] = atts[ j ];
        ok = [[ op ]]( 659 /* loadout_seed_compatible_v1 */, atts[ i ], kit_shadow_list( pass ) );
        if ( !isdefined( ok ) || ok != 1 ) return false;
    }
    names = maps\mp\bots\_bot_loadout::kit_catalog( "streak" );
    empty = [];
    for ( i = 0; i < names.size; i++ )
    {
        token = names[ i ];
        assault = maps\mp\bots\_bot_loadout::kit_streak_group( "streaktype_assault", token, empty );
        support = maps\mp\bots\_bot_loadout::kit_streak_group( "streaktype_support", token, empty );
        specialist = maps\mp\bots\_bot_loadout::kit_streak_group( "streaktype_specialist", token, empty );
        cost = maps\mp\bots\_bot_loadout::kit_streak_cost( token );
        ok = [[ op ]]( 660 /* loadout_seed_streak_v1 */, token, assault, support, specialist, cost );
        if ( !isdefined( ok ) || ok != 1 ) return false;
    }
    ok = [[ op ]]( 661 /* loadout_seed_commit_v1 */ );
    if ( !isdefined( ok ) || ok != 1 ) return false;
    level.bot_loadout_direct = true;
    return true;
}

kit_direct_ensure()
{
    tubes = getdvarint( "bots_loadout_weapon_tubes" );
    excl = getdvarint( "bots_cal_exclude" );
    if ( isdefined( level.bot_loadout_direct_tried ) && level.bot_loadout_direct_tried &&
         isdefined( level.bot_loadout_direct_tubes ) && level.bot_loadout_direct_tubes == tubes &&
         isdefined( level.bot_loadout_direct_excl ) && level.bot_loadout_direct_excl == excl )
        return isdefined( level.bot_loadout_direct ) && level.bot_loadout_direct;
    return kit_direct_seed();
}

kit_submit_sample( ticket, ctx, kind, forced, plan, source, mutant, live )
{
    op = level.bot_builtins[ "botnav_op_v2" ];
    snapshot = kind == "snapshot";
    kit_shadow_ctx( ticket, ctx, forced, snapshot );
    direct = live && kit_direct_ensure();
    if ( !direct )
        kit_shadow_catalog( ticket, ctx, snapshot );
    if ( kind == "vary" )
    {
        [[ op ]]( "loadout_shadow_v1_record", ticket, "plan", kit_shadow_record( plan ) );
        [[ op ]]( "loadout_shadow_v1_record", ticket, "source", kit_shadow_record( source ) );
    }
    style_on = isdefined( ctx.style_enabled ) && ctx.style_enabled;
    if ( style_on )
    {
        arch_id = "";
        if ( isdefined( ctx.archetype_id ) ) arch_id = ctx.archetype_id;
        stier = 2;
        if ( isdefined( ctx.skill_tier ) ) stier = int( ctx.skill_tier );
        mid = "";
        if ( isdefined( ctx.mode_id ) ) mid = ctx.mode_id;
        grem = int( isdefined( ctx.is_gremlin ) && ctx.is_gremlin );
        if ( direct )
            reply = [[ op ]]( 656 /* loadout_plan_direct_v1 */, ticket, int( mutant ), int( live ), arch_id, stier, mid, grem, 1 );
        else
            reply = [[ op ]]( "loadout_shadow_v1_solve", ticket, int( mutant ), int( live ), arch_id, stier, mid, grem, 1 );
    }
    else
    {
        if ( direct )
            reply = [[ op ]]( 656 /* loadout_plan_direct_v1 */, ticket, int( mutant ), int( live ) );
        else
            reply = [[ op ]]( "loadout_shadow_v1_solve", ticket, int( mutant ), int( live ) );
    }
    if ( !isdefined( reply ) || !isarray( reply ) || reply.size != 4 ||
         !isstring( reply[ 0 ] ) || !isstring( reply[ 1 ] ) ) return undefined;
    return reply;
}

kit_native_request( ctx, kind, forced, plan, source )
{
    op = level.bot_builtins[ "botnav_op_v2" ];
    ticket = [[ op ]]( "loadout_shadow_v1_begin", ctx.seed, kind );
    if ( !isdefined( ticket ) )
    {
        kit_native_warning( kind, "begin", -1, "no_ticket" );
        return undefined;
    }
    reply = kit_submit_sample( ticket, ctx, kind, forced, plan, source, false, true );
    if ( !isdefined( reply ) )
    {
        kit_native_warning( kind, "solve", -1, "invalid_reply" );
        return undefined;
    }
    if ( reply[ 0 ] == "refused" )
    {
        kit_native_warning( kind, reply[ 1 ], reply[ 2 ], reply[ 3 ] );
        return undefined;
    }
    return reply;
}

kit_native_primary( ctx, forced )
{
    offered = spawnstruct();
    offered.primary = forced;
    reply = kit_native_request( ctx, "snapshot", offered, undefined, undefined );
    if ( !isdefined( reply ) ) return undefined;
    if ( reply[ 0 ] != "snapshot" )
    {
        kit_native_warning( "snapshot", "decode", 0, "invalid_mode" );
        return undefined;
    }
    if ( reply[ 1 ] == "-" ) return undefined;
    return reply[ 1 ];
}

kit_native_plan( ctx, forced )
{
    reply = kit_native_request( ctx, "plan", forced, undefined, undefined );
    if ( !isdefined( reply ) ) return undefined;
    // A legal selection refusal carries its rule name and no record.
    if ( reply[ 1 ] == "-" && reply[ 0 ] != "plan" ) return undefined;
    record = kit_native_record( reply[ 1 ] );
    if ( reply[ 0 ] != "plan" || !isdefined( record ) )
    {
        kit_native_warning( "plan", "decode", 1, "invalid_record" );
        return undefined;
    }
    return record;
}

kit_native_variation( ctx, plan, source )
{
    reply = kit_native_request( ctx, "vary", spawnstruct(), plan, source );
    if ( !isdefined( reply ) ) return undefined;
    record = kit_native_record( reply[ 1 ] );
    mode = reply[ 0 ];
    if ( !isdefined( record ) || ( mode != "plan" && mode != "none" && mode != "perk1" &&
         mode != "perk3" && mode != "tactical" && mode != "lethal" ) )
    {
        kit_native_warning( "vary", "decode", 1, "invalid_variation" );
        return undefined;
    }
    ctx.vary = mode;
    return record;
}

kit_native_record( encoded )
{
    if ( !isdefined( encoded ) || encoded == "-" ) return undefined;
    cells = strtok( encoded, "/" );
    if ( cells.size != 22 ) return undefined;

    record = spawnstruct();
    record.weapons = [];
    for ( slot = 0; slot < 2; slot++ )
    {
        start = slot * 6;
        weapon = spawnstruct();
        weapon.weapon = cells[ start ];
        weapon.buff = cells[ start + 1 ];
        weapon.atts = [ cells[ start + 2 ], cells[ start + 3 ] ];
        weapon.camo = cells[ start + 4 ];
        weapon.reticle = cells[ start + 5 ];
        record.weapons[ slot ] = weapon;
    }
    record.perks = [];
    record.perks[ 0 ] = cells[ 12 ];
    record.perks[ 1 ] = cells[ 13 ];
    record.perks[ 2 ] = cells[ 14 ];
    record.perks[ 3 ] = cells[ 15 ];
    record.perks[ 5 ] = cells[ 16 ];
    record.perks[ 6 ] = cells[ 17 ];
    record.deathstreak = cells[ 18 ];
    record.streaks = [ cells[ 19 ], cells[ 20 ], cells[ 21 ] ];
    return record;
}
