// Owned loadout documents and finite legal candidate selection. Runtime proof pending.
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

// Engine table contracts, cached without permissions so menu changes remain live.
kit_catalog( kind )
{
    // S2 childvar-17bots: transient local catalog (called only on class build; frees 162 comb slots on level).

    data = [];
    file = "mp/perktable.csv";
    count = 100;
    column = 1;
    if ( kind == "primary" || kind == "secondary" )
    {
        file = "mp/statstable.csv";
        count = 160;
        column = 4;
    }
    else if ( kind == "camo" )
    {
        file = "mp/camoTable.csv";
        count = 15;
    }
    else if ( kind == "reticle" )
    {
        file = "mp/reticleTable.csv";
        count = 10;
    }
    else if ( kind == "streak" )
    {
        file = "mp/killstreakTable.csv";
        count = 65;
    }

    for ( row = 0; row < count; row++ )
    {
        token = tablelookupbyrow( file, row, column );
        if ( token == "" || token == "none" || token == "specialty_null" ) continue;
        if ( kind == "primary" || kind == "secondary" )
        {
            type = tablelookupbyrow( file, row, 2 );
            if ( issubstr( token, "jugg" ) || token == "gl" ) continue;
            if ( !kit_weapon_slot( type, kind ) ) continue;
        }
        else if ( file == "mp/perktable.csv" )
        {
            if ( tablelookupbyrow( file, row, 5 ) != kind || token == "specialty_uav" ) continue;
        }
        else if ( kind == "streak" )
        {
            // Reward-only/delivery aliases are not selectable class slots.
            if ( token == "b1" || token == "sentry" || token == "remote_tank" ||
                token == "nuke" || token == "all_perks_bonus" ||
                ( issubstr( token, "specialty_" ) && issubstr( token, "_pro" ) ) ) continue;
        }
        if ( !kit_contains( data, token ) )
        {
            data[ data.size ] = token;
        }
    }
    return data;
}

kit_weapon_slot( type, slot )
{
    if ( slot == "secondary" ) return type == "weapon_pistol" ||
        type == "weapon_machine_pistol" || type == "weapon_projectile";
    return type == "weapon_assault" || type == "weapon_riot" ||
        type == "weapon_smg" || type == "weapon_sniper" ||
        type == "weapon_lmg" || type == "weapon_shotgun";
}

kit_rank()
{
    return self maps\mp\gametypes\_rank::getrankforxp( self getplayerdata( "experience" ) );
}

kit_unlock_level( token )
{
    return int( tablelookup( "mp/unlocktable.csv", 0, token, 2 ) );
}

kit_permission( token, kind )
{
    if ( token == "riotshield" && !getdvarint( "bots_loadout_riot_shields" ) ) return false;
    if ( !getdvarint( "bots_loadout_offensive_launchers" ) &&
        ( token == "iw5_smaw" || token == "rpg" || token == "m320" || token == "xm25" || token == "javelin" ) ) return false;
    if ( !getdvarint( "bots_loadout_stealth_perks" ) &&
        ( token == "specialty_coldblooded" || token == "specialty_blindeye" || token == "specialty_quieter" ) ) return false;
    ds = getdvarint( "bots_loadout_deathstreaks" );
    if ( kind == "perk4" && !ds ) return false;
    if ( kind == "perk4" && ds == 2 &&
        ( token == "specialty_finalstand" || token == "specialty_grenadepulldeath" || token == "specialty_c4death" ) ) return false;
    if ( !getdvarint( "bots_loadout_alt_streaks" ) &&
        ( token == "streaktype_specialist" || token == "streaktype_support" ) ) return false;
    if ( kind == "lethal" && !getdvarint( "bots_loadout_mines" ) &&
        ( token == "claymore_mp" || token == "bouncingbetty_mp" || token == "c4_mp" ) ) return false;
    if ( kind == "tactical" ) return token != "emp_grenade_mp" &&
        maps\mp\gametypes\_class::isvalidoffhand( token );
    if ( kind == "lethal" ) return token != "specialty_portable_radar" &&
        maps\mp\gametypes\_class::isvalidequipment( token );
    return true;
}

kit_pool( kind )
{
    source = kind;
    if ( kind == "tactical" || kind == "lethal" ) source = "equipment";
    candidates = kit_catalog( source );
    if ( source != "primary" && source != "secondary" )
        candidates = maps\mp\bots\_bot_weaponcal::bot_cal_excl_filter( candidates, undefined );
    legal = []; forced = maps\mp\bots\_bot_personality::bot_forced_pool( "primary" );
    // Every item is unlocked for bots regardless of rank (weapons, killstreaks, equipment, and perks):
    // best score and archetype taste choose, while kit_save_class keeps stock from building an invalid weapon.
    for ( n = 0; n < candidates.size; n++ )
    {
        token = candidates[ n ];
        if ( !kit_permission( token, kind ) ) continue;
        if ( kind == "perk2" && token == "specialty_twoprimaries" &&
            forced.size > 0 ) continue;
        legal[ legal.size ] = token;
    }
    return legal;
}

// Variation is a single draw from a finite legal set, never rejection sampling.
kit_sample( candidates, empty, entity, slot )
{
    if ( !candidates.size ) return empty;
    selected = randomint( candidates.size );
    maps\mp\bots\_bot_loadout_native::kit_shadow_rng( entity, slot );
    return candidates[ selected ];
}



kit_attachment_pool( gun )
{
    row = tablelookuprownum( "mp/statstable.csv", 4, gun );
    pool = [];
    if ( row >= 0 )
    {
        shotgun = tablelookupbyrow( "mp/statstable.csv", row, 2 ) == "weapon_shotgun";
        for ( column = 11; column < 21; column++ )
        {
            token = tablelookupbyrow( "mp/statstable.csv", row, column );
            if ( token == "" || token == "none" ) continue;
            if ( shotgun && issubstr( token, "silencer" ) ) continue;
            if ( !getdvarint( "bots_loadout_weapon_tubes" ) &&
                ( token == "gl" || token == "gp25" || token == "m320" ) ) continue;
            pool[ pool.size ] = token;
        }
    }
    pool = maps\mp\bots\_bot_weaponcal::bot_cal_excl_filter( pool, gun );
    pool[ pool.size ] = "none";
    return pool;
}

kit_attachments_compatible( first, second )
{
    if ( first == "none" || second == "none" ) return true;
    if ( first == second ) return false;
    column = tablelookuprownum( "mp/attachmentCombos.csv", 0, first );
    if ( column < 0 ) return false;
    return tablelookup( "mp/attachmentCombos.csv", 0, second, column ) != "no";
}



kit_streak_cost( token )
{
    return int( tablelookup( "mp/killstreakTable.csv", 1, token, 4 ) );
}

kit_streak_conflicts( chosen, token )
{
    cost = kit_streak_cost( token );
    for ( n = 0; n < chosen.size; n++ )
    {
        if ( chosen[ n ] == token ) return true;
        if ( cost > 0 && kit_streak_cost( chosen[ n ] ) == cost ) return true;
    }
    return false;
}

kit_specialist_perk( token )
{
    // Match complete engine perk/streak tokens, without delimiter assumptions.
    for ( slot = 1; slot < 4; slot++ )
    {
        group = kit_perk_catalog( "perk" + slot );
        for ( n = 0; n < group.size; n++ )
        {
            if ( token == group[ n ] + "_ks" || token == "_" + group[ n ] + "_ks" ) return group[ n ];
        }
    }
    return "";
}



kit_contains( values, value )
{
    for ( n = 0; n < values.size; n++ )
    {
        if ( values[ n ] == value ) return true;
    }
    return false;
}

kit_perk_catalog( kind )
{
    return maps\mp\bots\_bot_weaponcal::bot_cal_excl_filter( kit_catalog( kind ), undefined );
}

kit_cosmetic( kind, entity )
{
    return kit_sample( kit_catalog( kind ), "none", entity, kind );
}

// Legality data cross-checked against stock _class::isValidWeaponBuff,
// SHA256 56343f6dcc575ec5122d1ba14831561ce11779a5c4509925ebcf11eddf0590eb.
// Do not call that validator speculatively: a refusal writes detectedexploit.
kit_proficiencies( type )
{
    matrix = [];
    matrix[ "weapon_assault" ] = "bling,bulletpenetration,marksman,sharp_focus,holdbreathwhileads,reducedsway";
    matrix[ "weapon_smg" ] = "bling,marksman,sharp_focus,reducedsway,longerrange,fastermelee";
    matrix[ "weapon_lmg" ] = "bling,bulletpenetration,marksman,sharp_focus,reducedsway,lightweight";
    matrix[ "weapon_sniper" ] = "bling,bulletpenetration,marksman,sharp_focus,reducedsway,lightweight";
    matrix[ "weapon_shotgun" ] = "bling,marksman,sharp_focus,longerrange,fastermelee,moredamage";
    matrix[ "weapon_riot" ] = "fastermelee,lightweight";
    result = [];
    if ( !isdefined( matrix[ type ] ) ) return result;
    names = strtok( matrix[ type ], "," );
    for ( n = 0; n < names.size; n++ ) result[ n ] = "specialty_" + names[ n ];
    return result;
}

// One persistent equipment experience per actor, rather than a new upgrade coin
// for every failed personality retry. Rebuilding classes cannot grind upgrades.
kit_fitted()
{
    if ( !isdefined( self.pers[ "bots" ][ "kit_training" ] ) )
    {
        self.pers[ "bots" ][ "kit_training" ] = randomint( level.maxrank + 1 );
        maps\mp\bots\_bot_loadout_native::kit_shadow_rng( self getentitynumber(), "training" );
    }
    return self kit_rank() >= self.pers[ "bots" ][ "kit_training" ];
}







kit_storage()
{
    // Every profile consumer must see the same native store, including
    // competition/systemlink/dedicated matches, not just private matches.
    return maps\mp\gametypes\_class::cac_getcustomclassloc();
}





kit_streak_storage( package )
{
    if ( package == "streaktype_support" ) return "defenseStreaks";
    if ( package == "streaktype_specialist" ) return "specialistStreaks";
    return "assaultStreaks";
}

/* THE CLASS A BOT FIGHTS WITH lives in self.pers (kit_read_class reads it back); the player data under it is only
   what stock _class::giveloadout reads at each spawn, before the owned delivery gives the bot its real class.
   Stock in a ranked match (level.rankedmatch: every server that is not private) replaces a gun the bot has not
   unlocked with class 10's and KEEPS that gun's attachments, so a locked MSR with its sniper-only silencer03 was
   asked for as iw5_m4_mp_silencer03, a weapon that does not exist: giveweapon, switchtoweapon and setspawnweapon
   refused at every such spawn. Because bots can carry every gun regardless of rank,
   nothing is filtered: a slot whose gun the bot has not unlocked is written to player data with no
   attachments so stock's stand-in builds cleanly, and the bot still receives its full class from delivery (the
   kitopen line counts, per kind, what it delivered that the bot has not unlocked). Stock's other substitutes
   (perks, equipment, a deathstreak, streaks: class 10's) are valid items and the delivery replaces them too. */
s4_ready()
{
    if ( isdefined( level.bot_s4_native ) ) return level.bot_s4_native;
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v1" ] ) ||
         !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return false;
    r = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_ping_v1" );
    if ( isdefined( r ) && !isstring( r ) && r == 1 )
    {
        level.bot_s4_native = true;
        return true;
    }
    level.bot_s4_native = false;
    return false;
}

s4_tok()
{
    if ( isdefined( self.bot_s4_tok ) ) return self.bot_s4_tok;
    if ( !s4_ready() ) return 0;
    p = self.pers;
    if ( !isdefined( p ) ) return 0;
    if ( isdefined( p[ "s4_tok" ] ) )
    {
        if ( isdefined( p[ "bots" ] ) ) self.bot_s4_tok = p[ "s4_tok" ];
        return p[ "s4_tok" ];
    }
    t = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_tok_alloc_v1" );
    if ( !isdefined( t ) || isstring( t ) || t <= 0 ) return 0;
    self.pers[ "s4_tok" ] = t;
    if ( isdefined( p[ "bots" ] ) ) self.bot_s4_tok = t;
    return t;
}

kit_snap_ready()
{
    if ( s4_ready() )
    {
        tok = self s4_tok();
        if ( tok <= 0 ) return false;
        r = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_snap_has_v1", tok );
        return isdefined( r ) && !isstring( r ) && r == 1;
    }
    return isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "kit_snap" ] );
}

kit_snap_read()
{
    if ( !s4_ready() )
    {
        if ( isdefined( self.pers[ "bots" ] ) ) return self.pers[ "bots" ][ "kit_snap" ];
        return undefined;
    }
    tok = self s4_tok();
    if ( tok <= 0 ) return undefined;
    a = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_snap_all_v1", tok );
    if ( !isdefined( a ) || isstring( a ) ) return undefined;
    snap = [];
    for ( i = 0; i + 1 < a.size; i += 2 ) snap[ a[ i ] ] = a[ i + 1 ];
    return snap;
}

kit_snap_save( snap )
{
    if ( s4_ready() )
    {
        tok = self s4_tok();
        if ( tok > 0 )
        {
            op1 = level.bot_builtins[ "botnav_op_v1" ];
            [[ op1 ]]( "s4_snap_clear_v1", tok );
            keys = getarraykeys( snap );
            for ( i = 0; i < keys.size; i++ ) [[ op1 ]]( "s4_snap_set_v1", tok, keys[ i ], snap[ keys[ i ] ] );
            [[ op1 ]]( "s4_snap_commit_v1", tok );
            return;
        }
    }
    self.pers[ "bots" ][ "kit_snap" ] = snap;
}

kit_snap_clear()
{
    if ( s4_ready() )
    {
        tok = self s4_tok();
        if ( tok > 0 ) [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_snap_clear_v1", tok );
        return;
    }
    if ( isdefined( self.pers[ "bots" ] ) ) self.pers[ "bots" ][ "kit_snap" ] = undefined;
}

kit_class_rev( index )
{
    if ( !s4_ready() ) return 0;
    tok = self s4_tok();
    if ( tok <= 0 ) return 0;
    r = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_kit_rev_v1", tok, index );
    if ( isdefined( r ) && !isstring( r ) ) return r;
    return 0;
}

kit_class_has( index )
{
    if ( s4_ready() ) return self kit_class_rev( index ) > 0;
    return isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "kit_class" ] ) &&
        isdefined( self.pers[ "bots" ][ "kit_class" ][ index ] );
}

kit_class_store_ready()
{
    if ( s4_ready() ) return self s4_tok() > 0;
    return isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "kit_class" ] );
}

kit_class_save_slot( index, record )
{
    if ( s4_ready() )
    {
        tok = self s4_tok();
        if ( tok > 0 )
        {
            op2 = level.bot_builtins[ "botnav_op_v2" ];
            for ( ws = 0; ws < 2; ws++ )
            {
                w = record.weapons[ ws ];
                [[ op2 ]]( "s4_kit_save_w_v2", tok, index, ws,
                    w.weapon, w.buff, w.camo, w.reticle, w.atts[ 0 ], w.atts[ 1 ] );
            }
            [[ op2 ]]( "s4_kit_save_p_v2", tok, index,
                record.perks[ 0 ], record.perks[ 1 ], record.perks[ 2 ], record.perks[ 3 ],
                record.perks[ 5 ], record.perks[ 6 ], record.deathstreak,
                record.streaks[ 0 ], record.streaks[ 1 ], record.streaks[ 2 ] );
            return;
        }
    }
    if ( !isdefined( self.pers[ "bots" ][ "kit_class" ] ) ) self.pers[ "bots" ][ "kit_class" ] = [];
    kept = self kit_kept_same( record );
    if ( isdefined( kept ) ) self.pers[ "bots" ][ "kit_class" ][ index ] = kept;
    else self.pers[ "bots" ][ "kit_class" ][ index ] = kit_copy_record( record );
}

kit_class_read_slot( index )
{
    if ( !s4_ready() )
    {
        if ( isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "kit_class" ] ) &&
             isdefined( self.pers[ "bots" ][ "kit_class" ][ index ] ) )
            return kit_copy_record( self.pers[ "bots" ][ "kit_class" ][ index ] );
        return undefined;
    }
    tok = self s4_tok();
    if ( tok <= 0 ) return undefined;
    a = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_kit_get_v1", tok, index );
    if ( !isdefined( a ) || isstring( a ) || a.size != 23 ) return undefined;
    mask = a[ 22 ];
    record = spawnstruct();
    record.weapons = [];
    for ( slot = 0; slot < 2; slot++ )
    {
        base = slot * 6;
        w = spawnstruct();
        if ( mask & ( 1 << ( base + 0 ) ) ) w.weapon = a[ base + 0 ];
        if ( mask & ( 1 << ( base + 1 ) ) ) w.buff = a[ base + 1 ];
        if ( mask & ( 1 << ( base + 2 ) ) ) w.camo = a[ base + 2 ];
        if ( mask & ( 1 << ( base + 3 ) ) ) w.reticle = a[ base + 3 ];
        w.atts = [];
        if ( mask & ( 1 << ( base + 4 ) ) ) w.atts[ 0 ] = a[ base + 4 ];
        if ( mask & ( 1 << ( base + 5 ) ) ) w.atts[ 1 ] = a[ base + 5 ];
        record.weapons[ slot ] = w;
    }
    record.perks = [];
    if ( mask & ( 1 << 12 ) ) record.perks[ 0 ] = a[ 12 ];
    if ( mask & ( 1 << 13 ) ) record.perks[ 1 ] = a[ 13 ];
    if ( mask & ( 1 << 14 ) ) record.perks[ 2 ] = a[ 14 ];
    if ( mask & ( 1 << 15 ) ) record.perks[ 3 ] = a[ 15 ];
    if ( mask & ( 1 << 16 ) ) record.perks[ 5 ] = a[ 16 ];
    if ( mask & ( 1 << 17 ) ) record.perks[ 6 ] = a[ 17 ];
    if ( mask & ( 1 << 18 ) ) record.deathstreak = a[ 18 ];
    record.streaks = [];
    if ( mask & ( 1 << 19 ) ) record.streaks[ 0 ] = a[ 19 ];
    if ( mask & ( 1 << 20 ) ) record.streaks[ 1 ] = a[ 20 ];
    if ( mask & ( 1 << 21 ) ) record.streaks[ 2 ] = a[ 21 ];
    return record;
}

kit_class_drop( index )
{
    if ( s4_ready() )
    {
        tok = self s4_tok();
        if ( tok > 0 ) [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_kit_drop_v1", tok, index );
        return;
    }
    if ( isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "kit_class" ] ) )
        self.pers[ "bots" ][ "kit_class" ][ index ] = undefined;
}

kit_class_clear_from( from_idx )
{
    if ( s4_ready() )
    {
        tok = self s4_tok();
        if ( tok > 0 ) [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_kit_clear_from_v1", tok, from_idx );
        return;
    }
    if ( isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "kit_class" ] ) )
        for ( i = from_idx; i < 15; i++ ) self.pers[ "bots" ][ "kit_class" ][ i ] = undefined;
}

kit_save_class( index, record )
{
    store = kit_storage();
    if ( isdefined( self.pers[ "bots" ] ) )
        self kit_class_save_slot( index, record );
    for ( slot = 0; slot < 2; slot++ )
    {
        weapon = record.weapons[ slot ];
        // In a ranked match no slot carries attachments into the player data, unlocked or not: the engine's unlock
        // answer changes after a class is written (roothold3: an MSR that passed isitemunlocked at the save failed
        // it at later spawns), so a save-time test let 20261029-rootstage4 build iw5_m4_mp_silencer03 again, 6 spawns,
        // once the death-time re-pick went with the every-gun rule. Stock's build is only a stand-in; the owned
        // delivery gives the bot its full class from the kept record.
        safe = !level.rankedmatch || weapon.weapon == "none";
        self setplayerdata( store, index, "weaponSetups", slot, "weapon", weapon.weapon );
        self setplayerdata( store, index, "weaponSetups", slot, "buff", weapon.buff );
        self setplayerdata( store, index, "weaponSetups", slot, "camo", weapon.camo );
        self setplayerdata( store, index, "weaponSetups", slot, "reticle", weapon.reticle );
        for ( att = 0; att < 2; att++ )
        {
            a = weapon.atts[ att ];
            if ( !safe ) a = "none";
            self setplayerdata( store, index, "weaponSetups", slot, "attachment", att, a );
        }
    }
    indices = strtok( "0,1,2,3,5,6", "," );
    for ( n = 0; n < indices.size; n++ )
    {
        slot = int( indices[ n ] );
        self setplayerdata( store, index, "perks", slot, record.perks[ slot ] );
    }
    self setplayerdata( store, index, "deathstreak", record.deathstreak );
    // Future class plans must not replace the Specialist profile bank that
    // stock still queries for the current life, including its death callback.
    // The owned delivery publishes the new bank at the actual loadout boundary.
    if ( record.perks[ 5 ] == "streaktype_specialist" && self kit_current_specialist_bank( index ) ) return;
    self kit_save_streak_bank( index, record );
}

kit_current_specialist_bank( index )
{
    return isdefined( self.streaktype ) && self.streaktype == "specialist" &&
        isdefined( self.curclass ) && issubstr( self.curclass, "custom" ) &&
        isdefined( self.class_num ) && self.class_num == index;
}

// Mechanical profile publication. Only the new actual loadout may replace a
// protected current-life bank; kit_save_class otherwise retains it unchanged.
kit_save_streak_bank( index, record )
{
    store = kit_storage();
    group = kit_streak_storage( record.perks[ 5 ] );
    for ( slot = 0; slot < 3; slot++ )
    {
        self setplayerdata( store, index, group, slot, record.streaks[ slot ] );
        // Native Specialist sorting reads these profile requirements. Leaving
        // them at0 collapses three choices into the same cost key. Stock's
        // ordinary tiers are2/4/6; its helper applies actual Hardline itself.
        if ( record.perks[ 5 ] == "streaktype_specialist" )
            self setplayerdata( store, index, "specialistStreakKills", slot, 2 * ( slot + 1 ) );
    }
}

// Frozen class set on (class-changes-and-sky-guns 3.4): true when roles, sky class (bots_sky_guns 2), or class changes are on.
kit_roles_on()
{
    return getdvarint( "bots_loadout_roles" ) > 0 || getdvarint( "bots_sky_guns" ) >= 2 || getdvarint( "bots_class_change" ) > 0;
}

kit_change_enabled()
{
    return getdvarint( "bots_sky_guns" ) >= 2 || getdvarint( "bots_class_change" ) > 0;
}

kit_build_classes()
{
    self endon( "disconnect" );
    reason = self.bot_kit_build_reason; self.bot_kit_build_reason = undefined;
    if ( !isdefined( reason ) )
    {
        reason = "rebuild";
        if ( !isdefined( self.bot_classes_built ) ) reason = "initial";
    }
    self maps\mp\bots\_bot_loadout_native::kit_shadow_build( "begin", reason, false );
    ctx = self kit_context( undefined, undefined, undefined, undefined, reason );
    count = 5; index = 0; roles = self is_bot() && kit_roles_on();
    if ( !self is_bot() ) count = 15;
    else if ( roles ) count = 1;
    records = kit_plan_records( ctx, count );
    if ( !isdefined( records ) )
    {
        self maps\mp\bots\_bot_loadout_native::kit_shadow_build( "end", reason, false );
        return self kit_reject_plan( ctx, count );
    }
    self.pers[ "bots" ][ "unlocks" ][ "ghillie" ] = self kit_fitted();
    // One plan copied into every class (kit_plan_records): decorated once, so the classes are equal field for field
    // and kit_save_class keeps one record for all of them to save child script variables in 18-player lobbies.
    shared = undefined;
    if ( !kit_force_multi( ctx ) ) shared = kit_decorate( records[ 0 ], undefined, ctx.entity );
    for ( index = 0; index < count; index++ )
    {
        if ( isdefined( shared ) ) self kit_save_class( index, shared );
        else self kit_save_class( index, kit_decorate( records[ index ], undefined, ctx.entity ) );
    }
    self.bot_kit_reason = reason; self.bot_kit_plan_failed = undefined;
    self.bot_classes_built = true;
    if ( !isdefined( self.bot_kit_build ) ) self.bot_kit_build = 0;
    self.bot_kit_build++;
    self.bot_change_class = undefined;
    self.bot_kit_vsrc = undefined;
    self maps\mp\bots\_bot_loadout_native::kit_shadow_build( "end", reason, true );
    if ( roles )
    {
        // A rebuild (an archetype re-roll, the menu) takes a new snapshot and forgets every planned job class.
        self kit_class_clear_from( 1 );
        self kit_snap_clear(); self.pers[ "bots" ][ "kit_held" ] = undefined;
        self thread kit_build_snapshot();
    }
    return true;
}

/* bots_loadout_roles 1: frozen per-bot class set, each class a pure function of the bot at connect.
   custom1 (general class) is planned immediately and kept; this thread takes a lightweight snapshot of the other
   twelve roles (one question per server frame): team-counter fallback, anti-air flag, each job's primary, and
   variation sources. Each role/variation class is realized lazily on death (kit_class_ready) from this snapshot
   so the same class is produced every time while keeping at most two materialized classes per bot to stay well
   under the GSC child variable pool ceiling. Nothing mutates a frozen class: kit_rekit and anti-air rewrites
   are disabled when bots_loadout_roles == 1. */
kit_build_snapshot()
{
    self notify( "kit_build_spread" );
    self endon( "kit_build_spread" );
    self endon( "disconnect" );
    start = gettime(); fails = 0; n = 0; k = 0; best = -1; ctx = undefined; gun = undefined;
    j = maps\mp\bots\_bot_kitjobs::kit_job( 0 ); jobs = j.jobs; variations = j.variations;
    snap = []; snap[ "counter" ] = self team_counter_weapons();
    snap[ "aa" ] = int( self maps\mp\bots\_bot_streaks::ks_aa_is_carrier() );
    g0 = self kit_class_read_slot( 0 );
    snap[ "g0" ] = g0.weapons[ 0 ].weapon;
    score = []; tie = []; used = [];
    for ( n = 1; n <= jobs; n++ )
    {
        wait 0.05;
        j = maps\mp\bots\_bot_kitjobs::kit_job( n );
        ctx = self kit_job_context( j, "snap_" + j.name, undefined, snap );
        gun = kit_snapshot_primary( ctx );
        if ( !isdefined( gun ) ) { fails++; continue; }
        snap[ "g" + n ] = gun;
        score[ n ] = self kit_gun_fit( gun, snap[ "counter" ] ); tie[ n ] = self kit_class_tie( "custom" + ( n + 1 ) );
    }
    // The variations' sources: the general class, then the jobs with the best personality fit on the job's primary,
    // ties by the bot's taste (kit_class_tie), ties of both by index.
    snap[ "v0" ] = 0; self.bot_kit_vsrc = ",general,";
    for ( k = 1; k < variations; k++ )
    {
        best = -1;
        for ( n = 1; n <= jobs; n++ )
        {
            if ( isdefined( used[ n ] ) || !isdefined( score[ n ] ) ) continue;
            if ( best < 0 || score[ n ] > score[ best ] || ( score[ n ] == score[ best ] && tie[ n ] > tie[ best ] ) ) best = n;
        }
        if ( best < 0 ) break;
        used[ best ] = true; snap[ "v" + k ] = best;
        self.bot_kit_vsrc += maps\mp\bots\_bot_kitjobs::kit_job( best ).name + ",";
    }
    self kit_snap_save( snap );
    self kit_push_bag( snap );
    self kit_build_line( "done", self kit_class_options().size, "none", "none", "none", undefined, start, jobs, fails );
    self thread kit_class_preview();
}

// The planner's own primary question, alone (kit_plan_atoms' first step): a force's item, else kit_pick_weapon.
kit_snapshot_primary( ctx )
{
    forced = kit_calibration_pick( ctx.force_primary, ctx.entity, "snapshot_force_primary" );
    picked = kit_snapshot_primary_source( ctx, forced );
    if ( !isdefined( picked ) && !isdefined( maps\mp\bots\_bot_loadout_native::kit_planner_available() ) )
        maps\mp\bots\_bot_loadout_native::kit_missing_planner();
    maps\mp\bots\_bot_loadout_native::kit_shadow_snapshot( ctx, forced, picked );
    return picked;
}

kit_snapshot_primary_source( ctx, forced )
{
    if ( maps\mp\bots\_bot_loadout_native::kit_native_ready() ) return maps\mp\bots\_bot_loadout_native::kit_native_primary( ctx, forced );
    picked = forced;
    if ( !isdefined( picked ) )
    {
        offer = kit_pick_weapon( ctx, "primary", undefined );
        if ( isdefined( offer ) ) picked = offer.value;
    }
    return picked;
}

// kit_class_fit's score for a gun: its type in the personality's weapons (else the snapshot's counter fallback), or
// the personality's measured profile. A personality with a reach floor takes no counter fallback (kit_context).
kit_gun_fit( gun, counter )
{
    p = self maps\mp\bots\_bot_personality::BotPersonality(); pref = "";
    if ( isdefined( p ) ) pref = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "weapons" ) );
    if ( pref == "" && !maps\mp\bots\_bot_personality::bot_reach_floor( p ) ) pref = counter;
    match = pref != "" && maps\mp\bots\_bot_personality::bot_prefers( maps\mp\bots\_bot_personality::bot_weapon_type( gun ), pref );
    return int( match || self maps\mp\bots\_bot_personality::bot_profile_fits( gun ) );
}

// bots_loadout_roles 1: class index (custom index + 1) planned from the snapshot. A job (1..jobs) is its job's plan; a
// variation (after the jobs) is its source's job re-planned without the source's primary and varied against the
// source's record (the general class kept, or the source job planned again from the snapshot). Prints one kitjob row
// (at "demand" or "preview"); returns the decorated record, or undefined when no plan exists.
kit_plan_class( index, snap, at )
{
    j = maps\mp\bots\_bot_kitjobs::kit_job( 0 ); jobs = j.jobs; v = 0; s = -1; src = "none"; name = "";
    source = undefined; exclude = undefined; ctx = undefined; plan = undefined; record = undefined; vary = "none";
    if ( index <= jobs ) { j = maps\mp\bots\_bot_kitjobs::kit_job( index ); name = j.name; }
    else
    {
        v = index - jobs - 1;
        if ( !isdefined( snap[ "v" + v ] ) ) return undefined;
        s = snap[ "v" + v ]; j = maps\mp\bots\_bot_kitjobs::kit_job( s ); src = "custom" + ( s + 1 ); name = j.name + "_v";
        if ( s == 0 ) source = self kit_class_read_slot( 0 );
        else
        {
            ctx = self kit_job_context( j, "job_" + j.name, undefined, snap );
            source = kit_plan( ctx );
        }
        if ( !isdefined( source ) ) return undefined;
        exclude = source.weapons[ 0 ].weapon;
    }
    ctx = self kit_job_context( j, "job_" + j.name, exclude, snap );
    if ( s >= 0 ) ctx.reason = "var_" + j.name;
    plan = kit_plan( ctx );
    if ( !isdefined( plan ) ) return undefined;
    if ( s >= 0 ) { plan = self kit_vary( ctx, plan, source ); vary = ctx.vary; }
    record = kit_decorate( plan, undefined, ctx.entity );
    self kit_build_line( at, index, name, src, vary, record, 0, 0, 0 );
    return record;
}

// bots_loadout_roles 1: the class a request asks for, planned from the snapshot at its admission (while the bot is
// dead, before stock applies it) into its own slot; the job slot it replaces is cleared. True when the class has its
// record; false when it cannot be planned (the bot keeps its class).
kit_class_ready( class )
{
    if ( !self is_bot() || !kit_roles_on() || !issubstr( class, "custom" ) ) return true;
    index = maps\mp\gametypes\_class::getclassindex( class );
    if ( !isdefined( index ) || index == 0 ) return true;
    held = self.pers[ "bots" ][ "kit_held" ];
    if ( isdefined( held ) && held == index && self kit_class_has( index ) ) return true;
    snap = self kit_snap_read();
    if ( !isdefined( snap ) ) return false;
    record = self kit_plan_class( index, snap, "demand" );
    if ( !isdefined( record ) ) return false;
    if ( isdefined( held ) && held != index ) self kit_class_drop( held );
    self kit_save_class( index, record );
    self.pers[ "bots" ][ "kit_held" ] = index;
    return true;
}

// PROBE ONLY (bots_loadout_debug): verifies that each class is a pure function of the connect-time snapshot (
// 11-08). One bot in four plans all twelve job and variation classes from its snapshot, one a server frame, and prints
// each as a kitjob row at "preview"; nothing is kept. The classes planned on demand print at "demand"; the two must be
// equal field by field. The diagnostics catalog stubs everything after the guard.
kit_class_preview()
{
    if ( !getdvarint( "bots_loadout_debug" ) ) return;
    self endon( "kit_build_spread" );
    self endon( "disconnect" );
    if ( self getentitynumber() % 4 ) return;
    snap = self kit_snap_read(); n = 0;
    self kit_build_line( "preview", 0, "general", "none", "none", self kit_class_read_slot( 0 ), 0, 0, 0 );
    for ( n = 1; n < 13; n++ )
    {
        wait 0.05;
        self kit_plan_class( n, snap, "preview" );
    }
}

// A job is the bot's personality context with the job's fields laid over it; an empty field keeps the personality's.
// exclude: a variation's source primary, which the re-plan may not take (a force keeps its gun). snap: the connect-time
// snapshot, whose counter fallback and anti-air flag replace the live ones, so a job class is the same whenever planned.
kit_job_context( j, reason, exclude, snap )
{
    ctx = self kit_context( undefined, undefined, undefined, undefined, reason );
    p = undefined;
    if ( isdefined( snap ) )
    {
        p = self maps\mp\bots\_bot_personality::BotPersonality(); ctx.primary_pref = "";
        if ( isdefined( p ) ) ctx.primary_pref = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "weapons" ) );
        if ( ctx.primary_pref == "" && !ctx.job_needs ) ctx.primary_pref = snap[ "counter" ];
        ctx.aa_role = snap[ "aa" ];
    }
    if ( j.types != "" ) ctx.primary_pref = j.types;
    // A job's own reach, as a band or a floor, replaces the personality's reach, floor and sight want together.
    if ( j.reach > 0 || j.reach_min > 0 )
    {
        ctx.want_range = j.reach; ctx.want_hip = j.hip; ctx.reach_min = j.reach_min; ctx.zoom_want = j.sight > 0;
    }
    // No gun class locks: a job with stat needs and no named class picks its primary by what it
    // needs from each gun's live mod stats (kit_need_score), ignoring the personality's class list.
    if ( j.types == "" && ( j.reach > 0 || j.reach_min > 0 || j.mag > 0 ) ) { ctx.primary_pref = ""; ctx.job_needs = true; }
    if ( j.intents != "" ) ctx.intents = j.intents;
    // The magazine balances both archetype taste and job requirements. A job that requires a large magazine
    // (such as anti-air) weights it above every other need; a hold or lockdown job counts it as one need unless
    // the bot's own personality is agile ("mobile" intent), in which case it drops the mag weight and keeps its
    // "mobile" intent so an LMG still carries the Speed proficiency.
    if ( j.mag > 0 )
    {
        ctx.mag_floor = j.mag;
        if ( !isdefined( p ) ) p = self maps\mp\bots\_bot_personality::BotPersonality();
        if ( j.mag_req ) ctx.mag_weight = 4;
        else if ( isdefined( p ) && issubstr( "," + kit_text( maps\mp\bots\_bot_personality::BotPF( p, "intents" ) ) + ",", ",mobile," ) )
            ctx.intents = maps\mp\bots\_bot_personality::bot_add_intent( ctx.intents, "mobile" );
        else ctx.mag_weight = 1;
    }
    if ( j.tactical != "" ) ctx.tactical_want = j.tactical;
    if ( j.lethal != "" ) ctx.lethal_want = j.lethal;
    if ( j.atts != "" ) ctx.primary_atts = j.atts;
    if ( j.secondary != "" ) self kit_set_secondary_requirement( ctx, j.secondary );
    if ( j.perk1 != "" && kit_contains( ctx.pools[ "perk1" ], j.perk1 ) )
    {
        p1 = []; p1[ 0 ] = j.perk1;
        ctx.pools[ "perk1" ] = p1;
    }
    if ( isdefined( exclude ) && !ctx.force_primary.size ) ctx.primary_exclude = exclude;
    return ctx;
}

// True when b differs from a in any slot besides the primary weapon and its configuration.
kit_differs( a, b )
{
    keys = strtok( "0,1,2,3,5,6", "," ); n = 0; k = 0;
    if ( a.weapons[ 1 ].weapon != b.weapons[ 1 ].weapon || a.weapons[ 1 ].buff != b.weapons[ 1 ].buff ) return true;
    for ( n = 0; n < 2; n++ ) if ( a.weapons[ 1 ].atts[ n ] != b.weapons[ 1 ].atts[ n ] ) return true;
    for ( n = 0; n < keys.size; n++ )
    {
        k = int( keys[ n ] );
        if ( a.perks[ k ] != b.perks[ k ] ) return true;
    }
    if ( a.deathstreak != b.deathstreak ) return true;
    for ( n = 0; n < 3; n++ ) if ( a.streaks[ n ] != b.streaks[ n ] ) return true;
    return false;
}

/* A variation is never an identical copy with only a swapped gun: at least one other slot must differ.
   The re-plan around the new gun is kept when it differs from its source
   besides the gun (vary "plan"). Where it does not, each of perk1, perk3, the tactical and the lethal offers its best
   other item; the slot whose item scores closest to the one it replaces takes it (gap: the kept item's score less
   the other's, field by field; ties in that order), if the record stays valid (vary is that slot). With every slot
   forced, the plan stands (vary "none"). No draw anywhere: scores and the bot's taste decide. */
kit_vary( ctx, plan, source )
{
    varied = self kit_vary_source( ctx, plan, source );
    if ( !isdefined( varied ) )
    {
        if ( !isdefined( maps\mp\bots\_bot_loadout_native::kit_planner_available() ) )
            maps\mp\bots\_bot_loadout_native::kit_missing_planner();
        ctx.vary = "none";
        varied = plan;
    }
    maps\mp\bots\_bot_loadout_native::kit_shadow_variation( ctx, plan, source, varied );
    return varied;
}

kit_vary_source( ctx, plan, source )
{
    if ( maps\mp\bots\_bot_loadout_native::kit_native_ready() ) return maps\mp\bots\_bot_loadout_native::kit_native_variation( ctx, plan, source );
    ctx.vary = "plan";
    if ( kit_differs( plan, source ) ) return plan;
    kinds = strtok( "perk1,perk3,tactical,lethal", "," ); slots = strtok( "1,3,6,0", "," );
    gun = plan.weapons[ 0 ].weapon; intents = kit_weapon_intents( ctx, gun ); best = undefined; best_gap = undefined;
    style_on = isdefined( ctx.style_enabled ) && ctx.style_enabled;
    if ( style_on && !isdefined( ctx.synergy ) ) ctx.synergy = kit_style_roll_synergy( ctx, gun );
    n = 0; i = 0; kind = ""; slot = 0; have = ""; alt = undefined; own = undefined; gap = undefined; trial = undefined;
    want = undefined; eff_want = ""; pref = ""; sc = 0; closer = false;
    for ( n = 0; n < kinds.size; n++ )
    {
        kind = kinds[ n ]; slot = int( slots[ n ] ); have = plan.perks[ slot ]; alt = undefined;
        if ( kind == "perk1" || kind == "perk3" )
        {
            alt = kit_pick_perk_offer( ctx, kind, gun, have );
            sc = kit_intent_score( have, intents );
            if ( style_on ) sc += kit_style_perk_bonus( ctx, kind, have );
            own = kit_vector( sc, 0, 0 );
        }
        else
        {
            if ( ( kind == "tactical" && ctx.force_tactical.size ) || ( kind == "lethal" && ctx.force_lethal.size ) ) continue;
            want = ctx.tactical_want; pref = ctx.tactical;
            if ( kind == "lethal" ) { want = ctx.lethal_want; pref = ctx.lethal; }
            alt = kit_pick_equipment( ctx, kind, want, have );
            eff_want = "";
            if ( isdefined( want ) && want != "" ) eff_want = want;
            if ( style_on && eff_want == "" && isdefined( ctx.synergy ) )
            {
                if ( kind == "lethal" && ctx.synergy.lethal != "" ) eff_want = ctx.synergy.lethal;
                else if ( kind == "tactical" && ctx.synergy.tactical != "" ) eff_want = ctx.synergy.tactical;
            }
            own = kit_vector( 0, 0, 0 );
            if ( eff_want != "" ) own[ 0 ] = int( maps\mp\bots\_bot_personality::bot_prefers( have, eff_want ) );
            if ( pref != "" ) own[ 1 ] = int( maps\mp\bots\_bot_personality::bot_prefers( have, pref ) );
        }
        if ( !isdefined( alt ) ) continue;
        gap = [];
        for ( i = 0; i < 4; i++ ) gap[ i ] = own[ i ] - alt.score[ i ];
        trial = kit_copy_record( plan ); trial.perks[ slot ] = alt.value;
        if ( !kit_record_valid( ctx, trial ) ) continue;
        closer = !isdefined( best_gap );
        for ( i = 0; i < 4 && !closer; i++ )
        {
            if ( gap[ i ] == best_gap[ i ] ) continue;
            closer = gap[ i ] < best_gap[ i ];
            break;
        }
        if ( closer ) { best = trial; best_gap = gap; ctx.vary = kind; }
    }
    if ( !isdefined( best ) ) { ctx.vary = "none"; return plan; }
    return best;
}

// PROBE ONLY (bots_loadout_debug): one kitjob line per class planned, ev "demand" when a request is admitted or
// "preview" in kit_class_preview's shadow (the job, the variation's source, how it was varied and the record), and
// one kitbuild line, ev "done", when the snapshot is taken (classes offered, the primaries asked, failures, the
// window). The diagnostics catalog stubs everything after the guard.
kit_build_line( ev, index, job, src, vary, r, start, plans, fails )
{
    if ( !getdvarint( "bots_loadout_debug" ) ) return;
    if ( ev == "done" )
    {
        b = [];
        b[ b.size ] = "e " + self getentitynumber() + " t " + gettime() + " built " + index + " plans " + plans;
        b[ b.size ] = " fails " + fails + " t0 " + start + " vsrc " + self.bot_kit_vsrc;
        BotPrintFields( "kitbuild", b );
        return;
    }
    f = [];
    f[ f.size ] = "e " + self getentitynumber() + " t " + gettime() + " at " + ev + " idx " + index + " job " + job;
    f[ f.size ] = " src " + src + " vary " + vary + " g " + r.weapons[ 0 ].weapon + " " + r.weapons[ 0 ].buff;
    f[ f.size ] = " " + r.weapons[ 0 ].atts[ 0 ] + " " + r.weapons[ 0 ].atts[ 1 ];
    f[ f.size ] = " s " + r.weapons[ 1 ].weapon + " " + r.weapons[ 1 ].buff;
    f[ f.size ] = " " + r.weapons[ 1 ].atts[ 0 ] + " " + r.weapons[ 1 ].atts[ 1 ];
    f[ f.size ] = " p0 " + r.perks[ 0 ] + " p1 " + r.perks[ 1 ] + " p2 " + r.perks[ 2 ];
    f[ f.size ] = " p3 " + r.perks[ 3 ] + " p5 " + r.perks[ 5 ] + " p6 " + r.perks[ 6 ];
    f[ f.size ] = " ds " + r.deathstreak + " k " + r.streaks[ 0 ];
    f[ f.size ] = " " + r.streaks[ 1 ] + " " + r.streaks[ 2 ];
    BotPrintFields( "kitjob", f );
}

kit_recipe_flags( team )
{
    recipes = [];
    if ( !isusingmatchrulesdata() ) return recipes;
    for ( index = 0; index < 5; index++ )
        recipes[ index ] = getmatchrulesdata( "defaultClasses", team, index, "class", "inUse" );
    return recipes;
}



// Explicit operands make stock/recipe/rank boundaries runnable in a tiny native fixture.
kit_class_candidates( team, rank, rules, custom, stock, recipes )
{
    candidates = [];
    recipe = false;
    for ( n = 0; n < recipes.size; n++ )
    {
        if ( recipes[ n ] ) recipe = true;
    }
    if ( team != "axis" && team != "allies" ) return candidates;
    useCustom = !rules || custom; // custom classes open at every rank (stock opens them at rank 4)
    for ( index = 0; index < 5; index++ )
    {
        if ( useCustom )
        {
            entry = spawnstruct();
            entry.name = "custom" + ( index + 1 );
            candidates[ candidates.size ] = entry;
        }
        if ( useCustom && !stock ) continue;
        name = "";
        if ( recipe )
        {
            if ( recipes[ index ] ) name = team + "_recipe" + ( index + 1 );
        }
        else name = "class" + index;
        if ( name == "" ) continue;
        entry = spawnstruct();
        entry.name = name;
        candidates[ candidates.size ] = entry;
    }
    return candidates;
}

// These readers construct local records; unlike delivery_document they never
// change class_num or apply a loadout. No copied stock selection code.
kit_class_options()
{
    if ( !isdefined( self.team ) ) return [];
    rules = isusingmatchrulesdata(); custom = true;
    if ( rules ) custom = level.matchrules_allowcustomclasses;
    // Stock preset classes are skipped whenever custom classes are allowed;
    // only when match rules forbid custom classes does kit_class_candidates list them.
    out = kit_class_candidates( self.team, self kit_rank() + 1, rules, custom, false, kit_recipe_flags( self.team ) );
    i = 0; entry = undefined; snap = undefined; jobs = 0;
    if ( !self is_bot() || !custom || !kit_roles_on() ) return out;
    // bots_loadout_roles 1: custom1, then, once kit_build_snapshot has taken the snapshot, every class it can plan:
    // a job whose primary it found, and each variation it named a source for.
    out = []; entry = spawnstruct(); entry.name = "custom1"; out[ 0 ] = entry;
    snap = self kit_snap_read();
    if ( !isdefined( snap ) ) return out;
    jobs = maps\mp\bots\_bot_kitjobs::kit_job( 0 ).jobs;
    for ( i = 1; i < 15; i++ )
    {
        if ( i <= jobs && !isdefined( snap[ "g" + i ] ) ) continue;
        if ( i > jobs && !isdefined( snap[ "v" + ( i - jobs - 1 ) ] ) ) continue;
        entry = spawnstruct(); entry.name = "custom" + ( i + 1 ); out[ out.size ] = entry;
    }
    return out;
}

kit_class_record( class )
{
    index = maps\mp\gametypes\_class::getclassindex( class );
    if ( !isdefined( index ) ) return undefined;
    // bots_loadout_roles 1: a job class not planned yet has no record (kit_class_ready plans it at its admission); the
    // player data under its slot is not it.
    if ( issubstr( class, "custom" ) && index > 0 && self is_bot() && kit_roles_on() &&
         !self kit_class_has( index ) ) return undefined;
    if ( issubstr( class, "custom" ) ) return self kit_read_class( index );
    if ( issubstr( class, "recipe" ) ) return maps\mp\bots\_bot_delivery::delivery_recipe( self.team, index );
    return maps\mp\bots\_bot_delivery::delivery_table( index );
}

kit_class_fit( class )
{
    result = spawnstruct(); result.gun = "none"; result.pref = "";
    result.match = false; result.profile = false; result.score = 0;
    p = self maps\mp\bots\_bot_personality::BotPersonality();
    if ( isdefined( p ) ) result.pref = maps\mp\bots\_bot_personality::BotPF( p, "weapons" );
    if ( result.pref == "" && !maps\mp\bots\_bot_personality::bot_reach_floor( p ) )
        result.pref = self team_counter_weapons();
    record = self kit_class_record( class );
    if ( !isdefined( record ) || !isdefined( record.weapons[ 0 ] ) ) return result;
    result.gun = record.weapons[ 0 ].weapon;
    if ( !isdefined( result.gun ) || result.gun == "none" ) return result;
    if ( isdefined( result.pref ) && result.pref != "" )
        result.match = maps\mp\bots\_bot_personality::bot_prefers(
            maps\mp\bots\_bot_personality::bot_weapon_type( result.gun ), result.pref );
    result.profile = self maps\mp\bots\_bot_personality::bot_profile_fits( result.gun );
    result.score = int( result.match || result.profile );
    return result;
}

kit_class_tie( class )
{
    // One identity trait per connection. Never reseeded by a name, a rebuild,
    // a class admission or the personality menu's mutable bot_hash_offset.
    if ( !isdefined( self.bot_kit_taste ) )
    {
        self.bot_kit_taste = randomint( 65521 );
        maps\mp\bots\_bot_loadout_native::kit_shadow_rng( self getentitynumber(), "class_taste" );
    }
    ordinal = maps\mp\gametypes\_class::getclassindex( class );
    if ( !isdefined( ordinal ) )
    {
        self maps\mp\bots\_bot_loadout_native::kit_shadow_class_tie( class, ordinal, self.bot_kit_taste, -1 );
        return -1;
    }
    stock_ordinal = ordinal;
    if ( issubstr( class, "custom" ) ) ordinal += 5;
    else if ( issubstr( class, "axis" ) ) ordinal += 10;
    else if ( issubstr( class, "allies" ) ) ordinal += 15;
    tie = self.bot_kit_taste; i = 0;
    // Every intermediate product fits a signed32 integer. Class index is a
    // hash input, never the priority; only genuine suitability ties reach it.
    for ( i = 0; i <= ordinal; i++ ) tie = ( tie * 25173 + 13849 ) % 65521;
    self maps\mp\bots\_bot_loadout_native::kit_shadow_class_tie( class, stock_ordinal, self.bot_kit_taste, tie );
    return tie;
}

// Queues an explicit class request; true is admission, never delivery/carry ACK.
// The watcher still enforces the mode and this death's stock respawn timer.
kit_request_class( class, reason )
{
    if ( isdefined( self.bot_kit_plan_failed ) && self.bot_kit_plan_failed ) return false;
    if ( ( isdefined( self.class ) && self.class == "gamemode" ) ||
         ( isdefined( self.pers ) && isdefined( self.pers[ "class" ] ) && self.pers[ "class" ] == "gamemode" ) ||
         ( isdefined( level.gametype ) && level.gametype == "infect" ) ) return false;
    if ( !isdefined( reason ) || reason == "" )
    {
        kit_refuse( "class", reason, class, "missing_reason", "retain_or_select" );
        return false;
    }
    options = self kit_class_options(); found = false; n = 0;
    for ( n = 0; n < options.size; n++ )
        if ( maps\mp\bots\_bot_utility::bot_same( options[ n ].name, class ) ) found = true;
    if ( !found || !allowclasschoice() )
    {
        kit_refuse( "class", reason, class, "invalid_class", "retain_or_select" );
        return false;
    }
    self.bot_kit_request_class = class; self.bot_kit_request_reason = reason;
    self.bot_change_class = undefined;
    return true;
}

kit_class_line( candidates, previous, requested, chosen, reason, mode, build )
{
    if ( !getdvarint( "bots_loadout_debug" ) ) return;
    f = []; n = 0; c = undefined; pref = "";
    for ( n = 0; n < candidates.size; n++ )
    {
        c = candidates[ n ]; pref = c.fit.pref;
        if ( !isdefined( pref ) || pref == "" ) pref = "none";
        f = [];
        f[ f.size ] = "e " + self getentitynumber() + " t " + gettime();
        f[ f.size ] = " reason " + reason + " prev " + maps\mp\bots\_bot_utility::bot_str( previous );
        f[ f.size ] = " req " + requested + " chosen " + chosen + " mode " + mode;
        f[ f.size ] = " build " + build + " seed " + self.bot_kit_taste;
        f[ f.size ] = " cand " + c.name + " gun " + maps\mp\bots\_bot_utility::bot_str( c.fit.gun ) + " pref " + pref;
        f[ f.size ] = " match " + int( c.fit.match ) + " profile " + int( c.fit.profile );
        f[ f.size ] = " fit " + c.fit.score + " tie " + c.tie;
        BotPrintFields( "kitchoice", f );
    }
}

// Debug-only (bots_loadout_debug): logs role-selection telemetry (kitclass lines) on first class and death,
// showing which role bots_loadout_roles 1 would choose and why. Not used by gameplay.
// ev "first": its first class. "death": self died to other with weapon. "kill": self, a bot, killed other (state only).
// The band is the held primary's reach (bot_cal_range_of) +- the personality's range_tol; kd lists this life's kills.
kit_class_shadow( ev, other, weapon )
{
    if ( !getdvarint( "bots_loadout_debug" ) ) return;
    if ( ev == "death" && isdefined( other ) && isplayer( other ) && other != self && other is_bot() )
        other kit_class_shadow( "kill", self, weapon );
    if ( !self is_bot() || !isdefined( self.pers[ "bots" ] ) ) return;
    s = self.pers[ "bots" ][ "kitclass" ];
    if ( ev == "first" && isdefined( s ) ) return;
    if ( !isdefined( s ) )
    {
        s = []; s[ "job" ] = "general"; s[ "back" ] = "general"; s[ "life" ] = 0; s[ "cshift" ] = -1;
        s[ "gun" ] = ""; s[ "kd" ] = ""; s[ "msw" ] = 0; s[ "left" ] = ",";
    }
    p = self maps\mp\bots\_bot_personality::BotPersonality(); record = undefined; gun = "none";
    if ( isdefined( self.class ) ) record = self kit_class_record( self.class );
    if ( isdefined( record ) && isdefined( record.weapons[ 0 ] ) && isdefined( record.weapons[ 0 ].weapon ) )
        gun = record.weapons[ 0 ].weapon;
    if ( s[ "gun" ] != gun )
    {
        s[ "gun" ] = gun; s[ "lives" ] = 0; s[ "born" ] = gettime(); s[ "kin" ] = 0; s[ "kout" ] = 0; s[ "kx" ] = 0;
        s[ "din" ] = 0; s[ "dout" ] = 0; s[ "dsum" ] = 0; s[ "vr" ] = 0; s[ "vc" ] = 0;
    }
    tol = 0.25; lo = -1; hi = -1; d = -1; base = ""; type = ""; reach = 0;
    prt = maps\mp\bots\_bot_personality::BotPF( p, "range_tol" );
    if ( isdefined( prt ) && prt > 0 ) tol = prt;
    if ( gun != "none" )
    {
        reach = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( gun );
        lo = int( reach * ( 1 - tol ) ); hi = int( reach * ( 1 + tol ) );
    }
    if ( isdefined( other ) && isplayer( other ) && other != self ) d = int( distance( self.origin, other.origin ) );
    if ( isdefined( weapon ) && weapon != "" && weapon != "none" )
    {
        base = getbaseweaponname( weapon ); type = maps\mp\bots\_bot_personality::bot_weapon_type( base );
    }
    if ( ev == "kill" )
    {
        if ( base == gun && d >= 0 && lo >= 0 )
        {
            if ( d >= lo && d <= hi ) s[ "kin" ]++;
            else s[ "kout" ]++;
        }
        else s[ "kx" ]++;
        if ( d >= 0 && s[ "kd" ].size < 60 )
        {
            if ( s[ "kd" ] != "" ) s[ "kd" ] += ",";
            s[ "kd" ] += d;
        }
        self.pers[ "bots" ][ "kitclass" ] = s;
        return;
    }
    job = s[ "job" ]; decided = "first"; would = "general"; lean = "none"; rank = -1; adapts = -1; need = 3;
    // vok: the held job has a variation (at roles 1 the spread built one; at roles 0 every job is imagined with one).
    mcap = 2; vok = 1; misfit = ""; isaa = false;
    if ( isdefined( self.bot_kit_vsrc ) ) vok = int( issubstr( self.bot_kit_vsrc, "," + job + "," ) );
    mates = 0; vote = ""; c = undefined; e = undefined; t = undefined; q = undefined; n = 0; mine = 0; theirs = 0;
    taken = 0; answer = ""; arch = "none"; carrier = int( self maps\mp\bots\_bot_streaks::ks_aa_is_carrier() );
    if ( level.gametype == "sd" || level.gametype == "sr" ) need = 5;
    else if ( level.gametype == "koth" ) need = 4;
    pad = maps\mp\bots\_bot_personality::BotPF( p, "adapts" );
    if ( isdefined( pad ) ) adapts = pad;
    if ( isdefined( p ) ) arch = p;
    if ( ev == "first" )
    {
        if ( carrier ) would = "antiair";
    }
    else
    {
        s[ "life" ]++; s[ "lives" ]++; decided = "keep"; would = job;
        if ( d >= 0 && lo >= 0 && type != "" && type != "weapon_projectile" )
        {
            if ( d >= lo && d <= hi ) s[ "din" ]++;
            else { s[ "dout" ]++; s[ "dsum" ] += d; }
        }
        // The counter's own vote (_bot_social): the killer's gun type, else the distance.
        if ( issubstr( type, "sniper" ) || issubstr( type, "lmg" ) ) vote = "range";
        else if ( issubstr( type, "shotgun" ) || issubstr( type, "smg" ) ) vote = "close";
        else if ( d > 1200 ) vote = "range";
        else if ( d >= 0 && d < 600 ) vote = "close";
        if ( vote == "range" ) s[ "vr" ]++;
        else if ( vote == "close" ) s[ "vc" ]++;
        if ( isdefined( level.bot_counter ) && isdefined( self.team ) ) c = level.bot_counter[ self.team ];
        if ( isdefined( c ) && isdefined( c.lean ) ) lean = c.lean;
        // J1: a carrier is moved by nothing but aa_back, and antiair_v is the antiair job.
        isaa = job == "antiair" || job == "antiair_v";
        if ( carrier && !isaa ) { decided = "aa"; would = "antiair"; s[ "back" ] = job; }
        else if ( carrier ) decided = "keep";
        else if ( isaa ) { decided = "aa_back"; would = s[ "back" ]; }
        else if ( ( lean == "range" || lean == "close" ) && s[ "cshift" ] != c.last_shift )
        {
            // J2 at roles 1: the two most dying to the lean's kind of fight, weighted by p.adapts, no roll.
            answer = "close"; mine = s[ "vr" ];
            if ( lean == "close" ) { answer = "defend"; mine = s[ "vc" ]; }
            if ( adapts > 0 ) mine *= adapts;
            else mine = 0;
            rank = 0;
            for ( n = 0; n < level.players.size; n++ )
            {
                e = level.players[ n ];
                if ( e == self || !isdefined( e.team ) || e.team != self.team || !e is_bot() ) continue;
                if ( !isdefined( e.pers[ "bots" ] ) || !isdefined( e.pers[ "bots" ][ "kitclass" ] ) ) continue;
                t = e.pers[ "bots" ][ "kitclass" ];
                if ( t[ "cshift" ] == c.last_shift ) { taken++; continue; }
                if ( t[ "job" ] == answer ) continue;
                theirs = t[ "vr" ];
                if ( lean == "close" ) theirs = t[ "vc" ];
                q = e maps\mp\bots\_bot_personality::BotPersonality();
                qad = maps\mp\bots\_bot_personality::BotPF( q, "adapts" );
                if ( isdefined( qad ) && qad > 0 ) theirs *= qad;
                else theirs = 0;
                if ( theirs > mine || ( theirs == mine && e getentitynumber() < self getentitynumber() ) ) rank++;
            }
            if ( job != answer && taken + rank < 2 ) { decided = "counter"; would = answer; s[ "cshift" ] = c.last_shift; }
        }
        // R3: at least one kill in the class, in-band kills strictly below half, at most mcap
        // misfit switches a match, and a class left for misfits is marked and never its destination again.
        else if ( s[ "lives" ] >= need && lo >= 0 && s[ "dout" ] * 2 > s[ "din" ] + s[ "dout" ] &&
                  s[ "kin" ] + s[ "kout" ] >= 1 && s[ "kin" ] * 2 < s[ "kin" ] + s[ "kout" ] && s[ "msw" ] < mcap )
        {
            misfit = "misfit_job"; would = "support";
            if ( !issubstr( job, "_v" ) && vok ) { misfit = "misfit_variation"; would = job + "_v"; }
            else if ( s[ "dsum" ] < 600 * s[ "dout" ] ) would = "close";
            else if ( s[ "dsum" ] > 1100 * s[ "dout" ] ) would = "long";
            if ( would == job || issubstr( s[ "left" ], "," + would + "," ) ) would = job;
            else { decided = misfit; s[ "left" ] += job + ","; s[ "msw" ]++; }
        }
    }
    for ( n = 0; n < level.players.size; n++ )
    {
        e = level.players[ n ];
        if ( e == self || !isdefined( e.team ) || !isdefined( self.team ) || e.team != self.team || !e is_bot() ) continue;
        if ( isdefined( e.pers[ "bots" ] ) && isdefined( e.pers[ "bots" ][ "kitclass" ] ) &&
             e.pers[ "bots" ][ "kitclass" ][ "job" ] == would ) mates++;
    }
    kd = s[ "kd" ];
    if ( kd == "" ) kd = "none";
    f = [];
    f[ f.size ] = "e " + self getentitynumber() + " t " + gettime() + " ev " + ev + " life " + s[ "life" ];
    f[ f.size ] = " mode " + level.gametype + " team " + bot_str( self.team ) + " arch " + arch;
    f[ f.size ] = " held " + bot_str( self.class ) + " gun " + gun + " job " + job;
    f[ f.size ] = " decided " + decided + " would " + would + " applied 0 mates " + mates;
    f[ f.size ] = " lives " + s[ "lives" ] + " secs " + int( ( gettime() - s[ "born" ] ) / 1000 ) + " need " + need;
    f[ f.size ] = " kin " + s[ "kin" ] + " kout " + s[ "kout" ] + " kx " + s[ "kx" ];
    f[ f.size ] = " din " + s[ "din" ] + " dout " + s[ "dout" ] + " dsum " + s[ "dsum" ];
    f[ f.size ] = " d0 " + d + " lo " + lo + " hi " + hi + " aa " + carrier + " lean " + lean;
    f[ f.size ] = " vr " + s[ "vr" ] + " vc " + s[ "vc" ] + " rank " + rank + " adapts " + adapts;
    f[ f.size ] = " kd " + kd;
    f[ f.size ] = " msw " + s[ "msw" ] + " mcap " + mcap + " vok " + vok + " left " + s[ "left" ];
    BotPrintFields( "kitclass", f );
    s[ "kd" ] = "";
    if ( decided != "keep" )
    {
        s[ "job" ] = would; s[ "lives" ] = 0; s[ "born" ] = gettime(); s[ "kin" ] = 0; s[ "kout" ] = 0; s[ "kx" ] = 0;
        s[ "din" ] = 0; s[ "dout" ] = 0; s[ "dsum" ] = 0; s[ "vr" ] = 0; s[ "vc" ] = 0;
    }
    self.pers[ "bots" ][ "kitclass" ] = s;
}

kit_class_choice()
{
    candidates = self kit_class_options();
    if ( !candidates.size ) return "";
    previous = self.class; requested = self.bot_kit_request_class;
    reason = self.bot_kit_reason; mode = "fit"; chosen = "";
    keep = ""; request = ""; best = undefined; n = 0; c = undefined; build = 0;
    if ( isdefined( self.bot_kit_build ) ) build = self.bot_kit_build;
    if ( !isdefined( reason ) || reason == "" ) reason = "refresh";
    if ( !isdefined( previous ) || previous == "" ) reason = "initial";
    for ( n = 0; n < candidates.size; n++ )
    {
        c = candidates[ n ]; c.fit = self kit_class_fit( c.name ); c.tie = self kit_class_tie( c.name );
        if ( maps\mp\bots\_bot_utility::bot_same( previous, c.name ) ) keep = c.name;
        if ( maps\mp\bots\_bot_utility::bot_same( requested, c.name ) ) request = c.name;
        if ( !isdefined( best ) || c.fit.score > best.fit.score ||
             ( c.fit.score == best.fit.score && c.tie > best.tie ) ) best = c;
    }
    if ( isdefined( requested ) && isdefined( self.bot_kit_request_reason ) && self.bot_kit_request_reason != "" )
    {
        reason = self.bot_kit_request_reason;
        if ( request != "" ) { chosen = request; mode = "request"; }
        else kit_refuse( "class", reason, requested, "invalid_class", "retain_or_select" );
    }
    if ( chosen == "" && keep != "" ) { chosen = keep; mode = "keep"; }
    // bots_loadout_roles 1: a bot starts in its general class (custom1).
    if ( chosen == "" && kit_roles_on() && self is_bot() && candidates[ 0 ].name == "custom1" )
    { chosen = "custom1"; mode = "general"; }
    if ( chosen == "" ) chosen = best.name;
    if ( !isdefined( requested ) ) requested = "none";
    self.bot_kit_previous = previous; self.bot_kit_requested = requested;
    self.bot_kit_chosen = chosen; self.bot_kit_choice_reason = reason; self.bot_kit_choice_build = build;
    self.bot_kit_request_class = undefined; self.bot_kit_request_reason = undefined; self.bot_kit_reason = undefined;
    if ( reason == "initial" ) self thread kit_class_shadow( "first", undefined, undefined );
    self kit_class_line( candidates, previous, requested, chosen, reason, mode, build );
    self maps\mp\bots\_bot_loadout_native::kit_shadow_pick( chosen, reason, mode );
    return chosen;
}

// Rejected item names are visible even with loadout diagnostics off. Only value
// strings/booleans are cached; no owner or record back-reference survives.
kit_force_state( slot, raw )
{
    if ( !isdefined( level.bot_kit_refused ) ) level.bot_kit_refused = [];
    note = level.bot_kit_refused[ slot ];
    if ( !isdefined( note ) || !maps\mp\bots\_bot_utility::bot_same( note.raw, raw ) )
    {
        note = spawnstruct(); note.raw = raw; note.tokens = [];
        level.bot_kit_refused[ slot ] = note;
    }
    return note;
}

kit_refuse( slot, raw, token, why, fallback )
{
    if ( slot != "class" )
    {
        note = kit_force_state( slot, raw );
        if ( isdefined( note.tokens[ token ] ) ) return;
        note.tokens[ token ] = true;
    }
    f = [];
    f[ f.size ] = "slot " + slot + " raw " + maps\mp\bots\_bot_utility::bot_str( raw );
    f[ f.size ] = " token " + maps\mp\bots\_bot_utility::bot_str( token ) + " why " + why + " fallback " + fallback;
    BotPrintFields( "loadoutrefuse", f );
}

kit_force_bad_kind( token, slot )
{
    if ( token == "segmented" || token == "launcher" ||
         maps\mp\bots\_bot_personality::bot_weapon_type( token ) != "" ) return "wrong_slot";
    if ( tablelookup( "mp/perktable.csv", 1, token, 1 ) != "" )
    {
        if ( slot == "tactical" && maps\mp\gametypes\_class::isvalidoffhand( token ) ) return "unsupported";
        if ( slot == "lethal" && maps\mp\gametypes\_class::isvalidequipment( token ) ) return "unsupported";
        return "wrong_slot";
    }
    // The engine's name of a statstable gun (iw5_mp5_mp for iw5_mp5): the force takes the statstable name.
    base = ""; type = "";
    if ( token.size > 3 && getsubstr( token, token.size - 3, token.size ) == "_mp" )
        base = getsubstr( token, 0, token.size - 3 );
    if ( base != "" ) type = maps\mp\bots\_bot_personality::bot_weapon_type( base );
    if ( type != "" )
    {
        if ( kit_weapon_slot( type, slot ) ) return "engine_name";
        return "wrong_slot";
    }
    return "unknown";
}

kit_class_watch_step()
{
    self kit_admit_class();
}

kit_class_watch()
{
    self notify( "kit_class_watch_replaced" );
    self endon( "kit_class_watch_replaced" );
    self endon( "disconnect" );
    level endon( "game_ended" );
    for ( ;; )
    {
        self kit_class_watch_step();
        wait 0.25;
    }
}

kit_admit_class()
{
    if ( isdefined( self.bot_kit_plan_failed ) && self.bot_kit_plan_failed ) return;
    if ( !isdefined( self.pers[ "team" ] ) ) return;
    saved = self.pers[ "team" ];
    is_asym_gt = ( isdefined( level.gametype ) && ( level.gametype == "infect" || level.gametype == "jugg" ) ) ||
                 getdvar( "g_gametype" ) == "infect" || getdvar( "g_gametype" ) == "jugg";
    if ( !isdefined( self.team ) )
    {
        if ( !is_asym_gt && getdvarint( "bots_team_keep_restart" ) && ( saved == "axis" || saved == "allies" ) )
        {
            if ( getdvarint( "bots_team_debug" ) )
                maps\mp\bots\_bot::teamBots_probe( "cw", "keep", self, saved, "u" );
            return;
        }
        if ( allowteamchoice() ) self kit_team_request( saved, "u" );
        return;
    }
    if ( self.team != "axis" && self.team != "allies" )
    {
        if ( allowteamchoice() ) self kit_team_request( saved, self.team );
        return;
    }
    if ( !allowclasschoice() ) return;
    if ( ( isdefined( self.class ) && self.class == "gamemode" ) ||
         ( isdefined( self.pers ) && isdefined( self.pers[ "class" ] ) && self.pers[ "class" ] == "gamemode" ) ||
         is_asym_gt ) return;
    valid = isvalidclass( self.class );
    eligible = false; options = self kit_class_options(); n = 0;
    for ( n = 0; n < options.size; n++ )
        if ( maps\mp\bots\_bot_utility::bot_same( options[ n ].name, self.class ) ) eligible = true;
    if ( valid && eligible && isdefined( self.bot_change_class ) ) return;
    // Stock must first refresh this death's respawn timer; HQ owners and limited
    // lives must never bypass their mode's respawn restriction through a re-kit.
    if ( valid && getdvarint( "bots_class_repick_hold" ) && !isalive( self ) && isdefined( self.deathtime ) )
    {
        if ( !isdefined( self.respawntimerstarttime ) || self.respawntimerstarttime < self.deathtime ) return;
    }
    choice = self kit_class_choice();
    if ( choice == "" ) return;
    // bots_loadout_roles 1: a job class is planned here, at its admission, from the connect-time snapshot. If it cannot
    // be, the request is refused and the next pass keeps the class the bot holds.
    if ( !self kit_class_ready( choice ) )
    {
        kit_refuse( "class", self.bot_kit_choice_reason, choice, "unplanned", "retain" );
        return;
    }
    self notify( "menuresponse", game[ "menu_changeclass" ], choice );
    self.bot_change_class = true;
    if ( self maps\mp\_utility::isinkillcam() && isdefined( self.killcam ) && self.killcam )
        self thread kit_keep_killcam_spectate();
}

// Stock _menus.gsc::menuclass() calls _spectating::setspectatepermissions() even during killcam,
// revoking enemy-team spectate under team-only spectatetype=1; SpectatorClientEndFrame (0x4f97f0)
// then drains archivetime to 0 on player kills and aborts killcam ~1.5 s early. Restore
// _killcam.gsc's spectate mask at waittillframeend (after menuclass ran, before ClientEndFrame).
kit_keep_killcam_spectate()
{
    self endon( "disconnect" );
    self endon( "spawned" );
    self endon( "killcam_ended" );
    level endon( "game_ended" );
    self notify( "kit_keep_killcam_spectate_replaced" );
    self endon( "kit_keep_killcam_spectate_replaced" );
    waittillframeend;
    if ( !self maps\mp\_utility::isinkillcam() || !isdefined( self.killcam ) || !self.killcam )
        return;
    self allowspectateteam( "allies", 1 );
    self allowspectateteam( "axis", 1 );
    self allowspectateteam( "freelook", 1 );
    self allowspectateteam( "none", 1 );
}

kit_team_request( saved, current )
{
    req = getdvar( "bots_team" );
    if ( ( isdefined( level.gametype ) && ( level.gametype == "infect" || level.gametype == "jugg" ) ) ||
         getdvar( "g_gametype" ) == "infect" || getdvar( "g_gametype" ) == "jugg" )
        req = "autoassign";
    if ( getdvarint( "bots_team_debug" ) )
        maps\mp\bots\_bot::teamBots_probe( "cw", req, self, saved, current );
    self notify( "menuresponse", game[ "menu_team" ], req );
}

// A copy, so a reader that edits what it gets (the delivery's validation, a re-kit) never edits the kept class.
kit_copy_record( r )
{
    c = spawnstruct();
    c.weapons = [];
    for ( slot = 0; slot < r.weapons.size; slot++ )
    {
        w = r.weapons[ slot ]; x = spawnstruct();
        x.weapon = w.weapon; x.buff = w.buff; x.camo = w.camo; x.reticle = w.reticle;
        x.atts = [];
        for ( att = 0; att < w.atts.size; att++ ) x.atts[ att ] = w.atts[ att ];
        c.weapons[ slot ] = x;
    }
    c.perks = [];
    keys = getarraykeys( r.perks );
    for ( n = 0; n < keys.size; n++ ) c.perks[ keys[ n ] ] = r.perks[ keys[ n ] ];
    c.deathstreak = r.deathstreak;
    c.streaks = [];
    for ( slot = 0; slot < r.streaks.size; slot++ ) c.streaks[ slot ] = r.streaks[ slot ];
    return c;
}

// A kept record equal to r in every field (weapons with their buffs, attachments, camo and reticle; perks; the
// deathstreak; the streaks), or undefined. kit_save_class shares it instead of keeping another copy.
kit_kept_same( r )
{
    kept = self.pers[ "bots" ][ "kit_class" ]; keys = getarraykeys( kept ); n = 0;
    for ( n = 0; n < keys.size; n++ )
        if ( isdefined( kept[ keys[ n ] ] ) && kit_record_equal( kept[ keys[ n ] ], r ) ) return kept[ keys[ n ] ];
    return undefined;
}

kit_record_equal( a, b )
{
    slot = 0; att = 0; n = 0; keys = undefined; wa = undefined; wb = undefined;
    if ( a.weapons.size != b.weapons.size || a.streaks.size != b.streaks.size || a.deathstreak != b.deathstreak ) return false;
    for ( slot = 0; slot < a.weapons.size; slot++ )
    {
        wa = a.weapons[ slot ]; wb = b.weapons[ slot ];
        if ( wa.weapon != wb.weapon || wa.buff != wb.buff || wa.camo != wb.camo || wa.reticle != wb.reticle ||
             wa.atts.size != wb.atts.size ) return false;
        for ( att = 0; att < wa.atts.size; att++ ) if ( wa.atts[ att ] != wb.atts[ att ] ) return false;
    }
    keys = getarraykeys( a.perks );
    if ( keys.size != getarraykeys( b.perks ).size ) return false;
    for ( n = 0; n < keys.size; n++ )
        if ( !isdefined( b.perks[ keys[ n ] ] ) || a.perks[ keys[ n ] ] != b.perks[ keys[ n ] ] ) return false;
    for ( n = 0; n < a.streaks.size; n++ ) if ( a.streaks[ n ] != b.streaks[ n ] ) return false;
    return true;
}

kit_read_class( index )
{
    // The kept class (see kit_save_class); player data only for a class this connection never saved.
    kept = self kit_class_read_slot( index );
    if ( isdefined( kept ) ) return kept;
    store = kit_storage();
    record = spawnstruct();
    record.weapons = [];
    for ( slot = 0; slot < 2; slot++ )
    {
        weapon = spawnstruct();
        weapon.weapon = self getplayerdata( store, index, "weaponSetups", slot, "weapon" );
        weapon.buff = self getplayerdata( store, index, "weaponSetups", slot, "buff" );
        weapon.camo = self getplayerdata( store, index, "weaponSetups", slot, "camo" );
        weapon.reticle = self getplayerdata( store, index, "weaponSetups", slot, "reticle" );
        weapon.atts = [];
        for ( att = 0; att < 2; att++ )
            weapon.atts[ att ] = self getplayerdata( store, index, "weaponSetups", slot, "attachment", att );
        record.weapons[ slot ] = weapon;
    }
    record.perks = [];
    indices = strtok( "0,1,2,3,5,6", "," );
    for ( n = 0; n < indices.size; n++ )
    {
        slot = int( indices[ n ] );
        record.perks[ slot ] = self getplayerdata( store, index, "perks", slot );
    }
    record.deathstreak = self getplayerdata( store, index, "deathstreak" );
    record.streaks = [];
    group = kit_streak_storage( record.perks[ 5 ] );
    for ( slot = 0; slot < 3; slot++ ) record.streaks[ slot ] = self getplayerdata( store, index, group, slot );
    return record;
}



kit_repair_duplicate_primary( record )
{
    if ( record.perks[ 2 ] != "specialty_twoprimaries" ||
        record.weapons[ 0 ].weapon != record.weapons[ 1 ].weapon ) return record;
    ctx = self kit_context( record.weapons[ 0 ].weapon, undefined, undefined, undefined, "repair" );
    plan = kit_plan( ctx );
    if ( !isdefined( plan ) ) return undefined;
    return kit_decorate( plan, record, ctx.entity );
}

kit_rekit( primary, preferences, tacticalWant, lethalWant, announce )
{
    self endon( "disconnect" );
    level endon( "game_ended" );
    reason = "counter";
    if ( announce ) reason = "envy";
    // Frozen classes (bots_loadout_roles 1): nothing rewrites them; the switches become picks in step 3.
    if ( self is_bot() && kit_roles_on() ) return false;
    ctx = self kit_context( primary, preferences, tacticalWant, lethalWant, reason );
    if ( ctx.force_primary.size ) return false;
    if ( isdefined( primary ) && !kit_contains( ctx.pools[ "primary" ], primary ) ) return false;
    records = kit_plan_records( ctx, 5 ); index = 0; previous = undefined;
    if ( !isdefined( records ) ) return self kit_reject_plan( ctx, 5 );
    for ( index = 0; index < 5; index++ )
    {
        previous = self kit_read_class( index );
        records[ index ] = kit_decorate( records[ index ], previous, ctx.entity );
    }
    for ( index = 0; index < 5; index++ ) self kit_save_class( index, records[ index ] );
    self.bot_kit_reason = reason; self.bot_kit_plan_failed = undefined;
    self.bot_classes_built = true; self.bot_change_class = undefined;
    if ( !isdefined( self.bot_kit_build ) ) self.bot_kit_build = 0;
    self.bot_kit_build++;
    if ( announce ) self BotNotifyBotEvent( "envy", "start", primary );
    return true;
}

kit_plan_records( ctx, count )
{
    records = []; plan = undefined; n = 0; separate = kit_force_multi( ctx );
    if ( !separate ) plan = kit_plan( ctx );
    for ( n = 0; n < count; n++ )
    {
        if ( separate ) plan = kit_plan( ctx );
        if ( !isdefined( plan ) ) return undefined;
        records[ n ] = kit_copy_record( plan );
    }
    return records;
}

// Derived caches contain only scalar character/token codes, never owners.
kit_char_code( char )
{
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
        return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_kit_char_v1", char );
    alphabet = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~"; i = 0; key = "";
    if ( !isdefined( level.bot_kit_chars ) )
    {
        level.bot_kit_chars = [];
        for ( i = 0; i < alphabet.size; i++ )
        {
            key = getsubstr( alphabet, i, i + 1 );
            level.bot_kit_chars[ key ] = i + 1;
        }
    }
    if ( !isdefined( level.bot_kit_chars[ char ] ) ) return 0;
    return level.bot_kit_chars[ char ];
}

kit_token_code( token )
{
    if ( !isdefined( level.bot_kit_codes ) ) level.bot_kit_codes = [];
    if ( isdefined( level.bot_kit_codes[ token ] ) ) return level.bot_kit_codes[ token ];
    h = 0; i = 0;
    for ( i = 0; i < token.size; i++ )
        h = ( h * 251 + kit_char_code( getsubstr( token, i, i + 1 ) ) ) % 65521;
    level.bot_kit_codes[ token ] = h;
    return h;
}

kit_key_less( first, second )
{
    i = 0; a = 0; b = 0; size = first.size;
    if ( second.size < size ) size = second.size;
    for ( i = 0; i < size; i++ )
    {
        a = kit_char_code( getsubstr( first, i, i + 1 ) );
        b = kit_char_code( getsubstr( second, i, i + 1 ) );
        if ( a != b ) return a < b;
    }
    return first.size < second.size;
}

kit_vector( first, second, third )
{
    score = []; score[ 0 ] = first; score[ 1 ] = second; score[ 2 ] = third; score[ 3 ] = 0;
    return score;
}

kit_offer( ctx, slot, value, score, tokens )
{
    out = spawnstruct(); out.value = value; out.score = score; out.key = slot; out.mode = "normal"; out.tokens = tokens;
    out.tie = ctx.seed; out.tie2 = ( ctx.seed + 97 ) % 65521;
    code = kit_token_code( slot ); i = 0;
    out.tie = ( out.tie * 25173 + code ) % 65521;
    out.tie2 = ( out.tie2 * 173 + code ) % 65521;
    for ( i = 0; i < tokens.size; i++ )
    {
        code = kit_token_code( tokens[ i ] ); out.key += "|" + tokens[ i ];
        out.tie = ( out.tie * 25173 + code ) % 65521;
        out.tie2 = ( out.tie2 * 173 + code ) % 65521;
    }
    // Mix both folds with Chris Wellons's public-domain lowbias32 permutation.
    // https://nullprogram.com/blog/2018/07/31/
    // Mask the right shifts for GSC's signed, wrapping integers.
    mixed = ( out.tie << 16 ) | out.tie2;
    mixed = ( mixed ^ ( ( mixed >> 16 ) & 65535 ) ) * 2146121005;
    mixed = ( mixed ^ ( ( mixed >> 15 ) & 131071 ) ) * -2073254261;
    out.tie = ( mixed ^ ( ( mixed >> 16 ) & 65535 ) ) & 2147483647;
    return out;
}

kit_better( candidate, incumbent )
{
    if ( !isdefined( candidate ) ) return false;
    if ( !isdefined( incumbent ) ) return true;
    i = 0;
    for ( i = 0; i < candidate.score.size; i++ )
        if ( candidate.score[ i ] != incumbent.score[ i ] ) return candidate.score[ i ] > incumbent.score[ i ];
    if ( candidate.tie != incumbent.tie ) return candidate.tie > incumbent.tie;
    if ( candidate.tie2 != incumbent.tie2 ) return candidate.tie2 > incumbent.tie2;
    return kit_key_less( candidate.key, incumbent.key );
}

kit_words( text )
{
    out = []; words = []; i = 0;
    if ( isdefined( text ) && text != "" ) words = strtok( text, "," );
    for ( i = 0; i < words.size; i++ )
        if ( !kit_contains( out, words[ i ] ) ) out[ out.size ] = words[ i ];
    return out;
}

kit_intent_score( item, intents )
{
    score = 0; i = 0; fragments = "";
    for ( i = 0; i < intents.size; i++ )
    {
        fragments = maps\mp\bots\_bot_personality::intent_perks( intents[ i ] );
        if ( fragments != "" && maps\mp\bots\_bot_personality::bot_prefers( item, fragments ) ) score++;
    }
    return score;
}

kit_data_trace( ctx, slot, candidate, selected, count )
{
    if ( ctx.debug <= 0 || !isdefined( candidate ) ) return;
    if ( !selected && ctx.debug < 2 ) return;
    f = []; n = 0;
    f[ f.size ] = "e " + ctx.entity + " t " + gettime() + " reason " + ctx.reason;
    f[ f.size ] = " slot " + slot + " n " + count + " chosen " + int( selected ) + " mode " + candidate.mode;
    f[ f.size ] = " keys " + candidate.tokens.size + " s0 " + candidate.score[ 0 ];
    f[ f.size ] = " s1 " + candidate.score[ 1 ] + " s2 " + candidate.score[ 2 ] + " s3 " + candidate.score[ 3 ];
    f[ f.size ] = " seed " + ctx.seed + " tie " + candidate.tie + " tie2 " + candidate.tie2;
    for ( n = 0; n < candidate.tokens.size; n++ ) f[ f.size ] = " k" + n + " " + candidate.tokens[ n ];
    BotPrintFields( "kitplan", f );
}

kit_empty_trace( ctx, slot )
{
    f = [];
    f[ f.size ] = "e " + ctx.entity + " t " + gettime() + " reason " + ctx.reason;
    f[ f.size ] = " slot " + slot + " status empty_pool fallback refuse";
    BotPrintFields( "kitplanfail", f );
}

kit_pick_perk_offer( ctx, kind, gun, excluded )
{
    pool = ctx.pools[ kind ]; intents = kit_weapon_intents( ctx, gun );
    if ( isdefined( ctx.style_enabled ) && ctx.style_enabled && kind == "perk4" )
        return kit_style_pick_deathstreak( ctx, excluded );
    best = undefined; current = undefined; item = ""; keys = []; score = 0; i = 0;
    for ( i = 0; i < pool.size; i++ )
    {
        item = pool[ i ];
        if ( !isdefined( excluded ) || item != excluded )
        {
            score = 0;
            if ( kind != "perk4" && kind != "perk5" ) score = kit_intent_score( item, intents );
            if ( isdefined( ctx.style_enabled ) && ctx.style_enabled )
                score += kit_style_perk_bonus( ctx, kind, item );
            keys = []; keys[ 0 ] = item;
            current = kit_offer( ctx, kind, item, kit_vector( score, 0, 0 ), keys );
            kit_data_trace( ctx, kind, current, false, pool.size );
            if ( kit_better( current, best ) ) best = current;
        }
    }
    if ( isdefined( best ) ) kit_data_trace( ctx, kind, best, true, pool.size );
    return best;
}

kit_pick_equipment( ctx, kind, want, excluded )
{
    pool = ctx.pools[ kind ]; pref = ctx.tactical;
    if ( isdefined( ctx.style_enabled ) && ctx.style_enabled )
        return kit_style_pick_equipment( ctx, kind, want, excluded );
    if ( kind == "lethal" ) pref = ctx.lethal;
    best = undefined; current = undefined; item = ""; keys = []; explicit = 0; affinity = 0; i = 0;
    for ( i = 0; i < pool.size; i++ )
    {
        item = pool[ i ]; explicit = 0; affinity = 0;
        if ( isdefined( excluded ) && item == excluded ) continue;
        if ( isdefined( want ) && want != "" ) explicit = int( maps\mp\bots\_bot_personality::bot_prefers( item, want ) );
        if ( pref != "" ) affinity = int( maps\mp\bots\_bot_personality::bot_prefers( item, pref ) );
        keys = []; keys[ 0 ] = item;
        current = kit_offer( ctx, kind, item, kit_vector( explicit, affinity, 0 ), keys );
        kit_data_trace( ctx, kind, current, false, pool.size );
        if ( kit_better( current, best ) ) best = current;
    }
    if ( isdefined( best ) ) kit_data_trace( ctx, kind, best, true, pool.size );
    return best;
}

kit_text( value )
{
    if ( !isdefined( value ) ) return "";
    return value;
}

kit_context( primary, preference, tactical_want, lethal_want, reason )
{
    ctx = spawnstruct(); ctx.entity = self getentitynumber();
    if ( !isdefined( self.bot_kit_taste ) )
    {
        self.bot_kit_taste = randomint( 65521 );
        maps\mp\bots\_bot_loadout_native::kit_shadow_rng( ctx.entity, "context_taste" );
    }
    ctx.seed = self.bot_kit_taste; ctx.debug = getdvarint( "bots_loadout_debug" );
    ctx.reason = reason;
    if ( !isdefined( ctx.reason ) || ctx.reason == "" ) ctx.reason = "build";
    ctx.primary_request = ""; ctx.primary_pref = ""; ctx.secondary_pref = "";
    ctx.secondary_atts = ""; ctx.tactical = ""; ctx.lethal = ""; ctx.intents = "";
    ctx.primary_atts = ""; ctx.primary_exclude = ""; // a job's (kit_job_context); empty in every other plan
    ctx.job_needs = false; // a job that picks its primary by need, not by weapon class (kit_job_context)
    ctx.mag_floor = 0; ctx.mag_weight = 0; // a job's magazine need and what meeting it counts (kit_need_score)
    ctx.reach_min = 0; ctx.zoom_want = false; // a reach floor (a need) and a sight-line want (a lean: kit_zoom_factor)
    ctx.want_range = 0; ctx.want_hip = 0; ctx.range_tol = 0;
    ctx.overkill_known = false; ctx.overkill = 0;
    ctx.style_enabled = false; ctx.archetype_id = ""; ctx.is_gremlin = false;
    ctx.skill_tier = 2; ctx.mode_id = ""; ctx.synergy = undefined; ctx.offensive_launcher = false;
    if ( getdvarint( "bots_skill_sheet" ) >= 1 )
    {
        ctx.style_enabled = true;
        dprof = self maps\mp\bots\_bot_difficulty::diff_profile();
        if ( isdefined( dprof ) && isdefined( dprof.preset_id ) ) ctx.skill_tier = dprof.preset_id;
    }
    if ( isdefined( level.gametype ) ) ctx.mode_id = level.gametype;
    ctx.tactical_want = tactical_want; ctx.lethal_want = lethal_want;
    if ( isdefined( primary ) ) ctx.primary_request = primary;
    p = self maps\mp\bots\_bot_personality::BotPersonality();
    if ( isdefined( p ) )
    {
        ctx.archetype_id = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "id" ) );
        ctx.is_gremlin = ( ctx.archetype_id == "gremlin" || ( isdefined( self.bot_personality ) && self.bot_personality == "gremlin" ) );
        ctx.primary_pref = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "weapons" ) );
        pa = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "prim_atts" ) );
        if ( pa != "" ) ctx.primary_atts = pa;
        ctx.secondary_pref = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "secondary" ) );
        ctx.secondary_atts = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "sec_atts" ) );
        ctx.intents = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "intents" ) );
        pv = maps\mp\bots\_bot_personality::BotPF( p, "want_range" );
        if ( isdefined( pv ) ) ctx.want_range = pv;
        pv = maps\mp\bots\_bot_personality::BotPF( p, "want_hip" );
        if ( isdefined( pv ) ) ctx.want_hip = pv;
        pv = maps\mp\bots\_bot_personality::BotPF( p, "range_tol" );
        if ( isdefined( pv ) ) ctx.range_tol = pv;
        ctx.lethal = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "lethal" ) );
        if ( getdvarint( "bots_equip_loadout" ) )
        {
            ctx.tactical = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "tactical" ) );
            if ( ctx.lethal == "" ) ctx.lethal = kit_text( maps\mp\bots\_bot_personality::BotPF( p, "lethal_equip" ) );
        }
        pv = maps\mp\bots\_bot_personality::BotPF( p, "overkill" );
        if ( isdefined( pv ) && pv >= 0 )
        {
            ctx.overkill_known = true; ctx.overkill = clamp( pv, 0, 100 );
        }
        // No gun class locks: an archetype with a reach floor (sniper types) picks its
        // primary by need from any weapon meeting that reach, with zoom-lean favoring optics (kit_lean_pick).
        if ( maps\mp\bots\_bot_personality::bot_reach_floor( p ) )
        {
            psight = maps\mp\bots\_bot_personality::BotPF( p, "sight" );
            ctx.reach_min = maps\mp\bots\_bot_personality::BotPF( p, "reach_min" );
            ctx.zoom_want = isdefined( psight ) && psight;
            ctx.job_needs = true;
        }
    }
    // A request (envy, a counter rekit) names what it wants, as it always did: the archetype's needs stand aside.
    if ( isdefined( preference ) && preference != "" )
    {
        ctx.primary_pref = preference; ctx.job_needs = false; ctx.reach_min = 0; ctx.zoom_want = false;
    }
    if ( ctx.primary_pref == "" && !ctx.job_needs ) ctx.primary_pref = self team_counter_weapons();
    if ( !isdefined( ctx.primary_pref ) ) ctx.primary_pref = "";
    ctx.carry_weight = getdvarint( "bots_cal" ) && getdvarint( "bots_cal_pick" );
    // The sight-line lean's strength, percent (kit_zoom_factor). At most 400: a weight of 3,000 times a 10-degree
    // scope's factor there (17,000) over about 40 tied guns stays inside a signed 32-bit sum.
    ctx.zoom_lean = clamp( getdvarint( "bots_loadout_zoom_lean" ), 0, 400 );
    ctx.aa_role = self maps\mp\bots\_bot_streaks::ks_aa_is_carrier();
    ctx.force_primary = maps\mp\bots\_bot_personality::bot_forced_pool( "primary" );
    ctx.force_secondary = maps\mp\bots\_bot_personality::bot_forced_pool( "secondary" );
    ctx.force_tactical = maps\mp\bots\_bot_personality::bot_forced_pool( "tactical" );
    ctx.force_lethal = maps\mp\bots\_bot_personality::bot_forced_pool( "lethal" );
    ctx.pools = []; kinds = strtok( "primary,secondary,tactical,lethal,perk1,perk2,perk3,perk4,perk5", "," ); n = 0;
    for ( n = 0; n < kinds.size; n++ ) ctx.pools[ kinds[ n ] ] = self kit_pool( kinds[ n ] );
    if ( !getdvarint( "bots_loadout_deathstreaks" ) || !ctx.pools[ "perk4" ].size ) ctx.pools[ "perk4" ][ 0 ] = "specialty_null";
    ctx.secondary_required = "";
    kit = self.pers[ "bot_ks_kit" ];
    if ( isdefined( kit ) && isdefined( kit[ "required" ] ) && kit[ "required" ] == "stinger" &&
         !ctx.force_primary.size && !ctx.force_secondary.size ) ctx.secondary_required = "stinger";
    self kit_set_secondary_requirement( ctx, ctx.secondary_required );
    return ctx;
}

kit_calibration_pick( pool, entity, slot )
{
    // Explicit test distribution only. Never a normal functional fallback.
    if ( !pool.size ) return undefined;
    if ( pool.size == 1 ) return pool[ 0 ];
    selected = randomint( pool.size );
    maps\mp\bots\_bot_loadout_native::kit_shadow_rng( entity, slot );
    return pool[ selected ];
}

kit_force_multi( ctx )
{
    return ctx.force_primary.size > 1 || ctx.force_secondary.size > 1 ||
        ctx.force_tactical.size > 1 || ctx.force_lethal.size > 1;
}

kit_neutral_offer( ctx, slot, value )
{
    tokens = []; tokens[ 0 ] = value;
    return kit_offer( ctx, slot, value, kit_vector( 0, 0, 0 ), tokens );
}

kit_profile_values( gun, want_range, tolerance, want_hip )
{
    if ( want_range <= 0 ) return false;
    cal = maps\mp\bots\_bot_weaponcal::bot_cal( gun );
    if ( cal.range > 0.9 && cal.range < 1.1 ) return false;
    if ( want_hip > 0 && cal.hip < want_hip ) return false;
    reach = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( gun );
    slack = want_range * tolerance;
    return reach >= want_range - slack && reach <= want_range + slack;
}

// Score how well a gun meets a job's stat needs from the active mod's stats (no weapon class locks): reach in the
// job's band, hipfire floor where required, and magazine size (weaponclipsize, from the loaded mod) against the
// job's floor, counted ctx.mag_weight (kit_job_context). A reach floor (long, the sniper types) counts any gun that
// kills in two hits that far (bot_cal_long_reach_of: the table's two-shot reach, its range on a table without one).
// The sum is the primary's fit field: a gun meeting more wins.
kit_need_score( ctx, gun )
{
    // A riot shield fires nothing: its 850 u "reach" is bot_cal_class_of's rifle fallthrough for the shield, not a
    // range, so it meets no need (it stays open to the general class, under bots_loadout_riot_shields).
    if ( maps\mp\bots\_bot_personality::bot_weapon_type( gun ) == "weapon_riot" ) return 0;
    score = 0; reach = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( gun ); slack = ctx.want_range * ctx.range_tol;
    if ( ctx.want_range > 0 && reach >= ctx.want_range - slack && reach <= ctx.want_range + slack ) score++;
    if ( ctx.reach_min > 0 && maps\mp\bots\_bot_weaponcal::bot_cal_long_reach_of( gun ) >= ctx.reach_min ) score++;
    if ( ctx.want_hip > 0 && maps\mp\bots\_bot_weaponcal::bot_cal( gun ).hip >= ctx.want_hip ) score++;
    if ( ctx.mag_weight > 0 && weaponclipsize( gun + "_mp" ) >= ctx.mag_floor ) score += ctx.mag_weight;
    return score;
}

kit_weapon_intents( ctx, gun )
{
    text = ctx.intents; cal = maps\mp\bots\_bot_weaponcal::bot_cal( gun );
    if ( cal.kick > 1.25 ) text = maps\mp\bots\_bot_personality::bot_add_intent( text, "sustain" );
    if ( cal.range < 0.8 ) text = maps\mp\bots\_bot_personality::bot_add_intent( text, "close" );
    return kit_words( text );
}

kit_player_coverage( primary, secondary )
{
    type = maps\mp\bots\_bot_personality::bot_weapon_type( secondary );
    if ( type == "weapon_projectile" ) return 0;
    before = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( primary );
    after = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( secondary );
    return abs( after - before );
}

kit_weapon_offer( ctx, slot, gun, primary )
{
    fit = 0; coverage = 0; request = 0; keys = []; score = undefined; pref = ctx.primary_pref;
    type = maps\mp\bots\_bot_personality::bot_weapon_type( gun );
    if ( slot == "primary" )
    {
        if ( pref != "" ) fit = int( maps\mp\bots\_bot_personality::bot_prefers( type, pref ) );
        if ( ctx.job_needs ) fit = kit_need_score( ctx, gun );
        else if ( kit_profile_values( gun, ctx.want_range, ctx.range_tol, ctx.want_hip ) ) fit = 1;
        if ( ctx.primary_request != "" ) request = int( gun == ctx.primary_request );
        score = kit_vector( request, fit, 0 );
    }
    else
    {
        pref = ctx.secondary_pref;
        if ( pref != "" ) fit = int( maps\mp\bots\_bot_personality::bot_prefers( type, pref ) ||
            maps\mp\bots\_bot_personality::bot_prefers( gun, pref ) );
        if ( ctx.aa_role && gun == "stinger" ) request = 1;
        coverage = kit_player_coverage( primary, gun );
        // AA role is an explicit existing requirement. Ordinary preferences
        // rank before known complementary range; the carry weight is a lean
        // among what is left (kit_lean_pick), never a score field.
        score = []; score[ 0 ] = request; score[ 1 ] = fit;
        score[ 2 ] = coverage; score[ 3 ] = 0;
    }
    keys[ 0 ] = gun;
    return kit_offer( ctx, slot, gun, score, keys );
}

kit_pick_weapon( ctx, slot, primary )
{
    pool = ctx.pools[ slot ]; best = undefined; current = undefined; offers = [];
    gun = ""; i = 0;
    for ( i = 0; i < pool.size; i++ )
    {
        gun = pool[ i ];
        if ( ( !isdefined( primary ) || gun != primary ) && ( slot != "primary" || gun != ctx.primary_exclude ) )
        {
            current = kit_weapon_offer( ctx, slot, gun, primary );
            kit_data_trace( ctx, slot, current, false, pool.size );
            offers[ offers.size ] = current;
            if ( kit_better( current, best ) ) best = current;
        }
    }
    best = kit_lean_pick( ctx, slot, offers, best );
    if ( isdefined( best ) ) kit_data_trace( ctx, slot, best, true, pool.size );
    return best;
}

// The calibration weight is a LEAN, not a score (botcal CONVERGENCE, w = m * q^k). As a score
// field, 10-31 to this fix, the heaviest of equally liked guns took every bot. Among the offers
// equal to the best on every score field, a gun's share is its weight's share of the group's,
// drawn from this bot's fixed taste and the slot alone: u is kit_offer's mixed tie for
// "lean_" + slot with no keys, and the group is in key order. Weights carry three decimals
// and every sum is an integer, so lobbysim.lean_pick reproduces the pick exactly. The line
// prints at bots_cal_pick 0 as well, with the draw that arm would have made; it keeps the argmax.
kit_lean_pick( ctx, slot, offers, best )
{
    if ( !isdefined( best ) ) return best;
    group = []; w = []; keys = []; o = undefined; same = false; i = 0; j = 0; total = 0;
    for ( i = 0; i < offers.size; i++ )
    {
        o = offers[ i ]; same = true;
        for ( j = 0; j < o.score.size; j++ ) if ( o.score[ j ] != best.score[ j ] ) same = false;
        if ( !same ) continue;
        j = group.size;
        while ( j > 0 )
        {
            if ( !kit_key_less( o.key, group[ j - 1 ].key ) ) break;
            group[ j ] = group[ j - 1 ]; j--;
        }
        group[ j ] = o;
    }
    if ( group.size < 2 ) return best;
    for ( i = 0; i < group.size; i++ )
    {
        w[ i ] = int( maps\mp\bots\_bot_weaponcal::bot_cal( group[ i ].value ).weight * 1000 + 0.5 );
        if ( slot == "primary" && ctx.zoom_want ) w[ i ] = w[ i ] * kit_zoom_factor( ctx, group[ i ].value );
        total += w[ i ];
    }
    if ( total <= 0 ) return best;
    u = kit_offer( ctx, "lean_" + slot, slot, kit_vector( 0, 0, 0 ), keys ).tie;
    draw = u % total; pick = 0; sum = w[ 0 ];
    while ( draw >= sum ) { pick++; sum += w[ pick ]; }
    if ( ctx.debug > 0 ) kit_lean_line( ctx, slot, u, total, draw, pick, group, w );
    if ( !ctx.carry_weight ) return best;
    return group[ pick ];
}

// Sight-line zoom lean: scales a weapon's pick weight by base FOV over its ADS FOV (base 50 deg, rifle iron
// sight), in thousandths, at strength bots_loadout_zoom_lean percent: at 100 a 15-degree scope counts 3,333 and an
// iron sight 1,000, at 0 every gun 1,000. A gun with no zoom figure counts as its class's median (never
// penalised in a lean), and 1,000 when its class has none. Each division is int()-ed, so lobbysim.zoom_factor
// reproduces it exactly. Only kit_lean_pick reads it, so it never outranks a need.
kit_zoom_factor( ctx, gun )
{
    fov = maps\mp\bots\_bot_weaponcal::bot_cal_zoom_of( gun );
    if ( fov <= 0 ) fov = maps\mp\bots\_bot_weaponcal::bot_cal_zoom_class( gun );
    if ( ctx.zoom_lean <= 0 || fov <= 0 ) return 1000;
    f = 1000 + int( ctx.zoom_lean * ( int( 50000 / fov ) - 1000 ) / 100 );
    if ( f < 1 ) return 1;
    return f;
}

// PROBE ONLY (bots_loadout_debug): kit_lean_pick's draw, built here from its raw operands so the pick itself builds
// no string. The diagnostics catalog stubs everything after the guard.
kit_lean_line( ctx, slot, u, total, draw, pick, group, w )
{
    if ( ctx.debug <= 0 ) return;
    f = [];
    f[ f.size ] = "e " + ctx.entity + " t " + gettime() + " reason " + ctx.reason;
    f[ f.size ] = " slot " + slot + " on " + int( ctx.carry_weight ) + " seed " + ctx.seed;
    f[ f.size ] = " u " + u + " total " + total + " draw " + draw;
    f[ f.size ] = " n " + group.size + " pick " + pick;
    for ( i = 0; i < group.size; i++ ) f[ f.size ] = " w" + i + " " + w[ i ] + " " + group[ i ].value;
    BotPrintFields( "kitlean", f );
}

kit_config_need( buff, gun )
{
    cal = maps\mp\bots\_bot_weaponcal::bot_cal( gun ); score = 0;
    if ( cal.kick > 1.15 && maps\mp\bots\_bot_personality::bot_prefers( buff, "marksman,sharp_focus,reducedsway" ) ) score++;
    if ( cal.range < 0.85 && maps\mp\bots\_bot_personality::bot_prefers( buff, "longerrange,moredamage" ) ) score++;
    if ( cal.hip > 1.25 && maps\mp\bots\_bot_personality::bot_prefers( buff, "bling,bulletpenetration" ) ) score++;
    return score;
}

kit_config( ctx, gun, secondary_slot, ordinary_secondary, max_slots )
{
    buffs = []; buffs[ 0 ] = "specialty_null";
    if ( isdefined( ctx.style_enabled ) && ctx.style_enabled && !secondary_slot )
        return kit_style_primary_config( ctx, gun, ordinary_secondary, max_slots );
    if ( !ordinary_secondary )
    {
        buffs = maps\mp\bots\_bot_weaponcal::bot_cal_excl_filter(
            kit_proficiencies( maps\mp\bots\_bot_personality::bot_weapon_type( gun ) ), gun );
        buffs[ buffs.size ] = "specialty_null";
    }
    pool = kit_attachment_pool( gun ); best = undefined; current = undefined;
    intents = kit_weapon_intents( ctx, gun ); buff = ""; first = ""; second = ""; swap = "";
    slots = 0; wanted = 0; intent = 0; need = 0; config = undefined; keys = [];
    b = 0; a = 0; d = 0; usable = false; config_slot = "primary_config";
    if ( secondary_slot ) config_slot = "secondary_config";
    for ( b = 0; b < buffs.size; b++ )
    {
        buff = buffs[ b ]; slots = 1;
        if ( buff == "specialty_bling" ) slots = 2;
        if ( max_slots < slots ) slots = max_slots;
        for ( a = 0; a < pool.size; a++ )
        {
            for ( d = 0; d < pool.size; d++ )
            {
                first = pool[ a ]; second = pool[ d ];
                usable = kit_attachments_compatible( first, second );
                if ( slots < 2 && second != "none" ) usable = false;
                if ( slots < 1 && first != "none" ) usable = false;
                if ( usable )
                {
                    // Canonical actual surviving slots, not catalogue order.
                    if ( first == "none" && second != "none" ) { swap = first; first = second; second = swap; }
                    else if ( first != "none" && second != "none" && kit_key_less( second, first ) &&
                        kit_attachments_compatible( second, first ) )
                    { swap = first; first = second; second = swap; }
                    wanted = 0;
                    if ( secondary_slot && ctx.secondary_atts != "" )
                        wanted = int( maps\mp\bots\_bot_personality::bot_prefers( first, ctx.secondary_atts ) ||
                            maps\mp\bots\_bot_personality::bot_prefers( second, ctx.secondary_atts ) );
                    else if ( !secondary_slot && ctx.primary_atts != "" )
                        wanted = int( maps\mp\bots\_bot_personality::bot_prefers( first, ctx.primary_atts ) ||
                            maps\mp\bots\_bot_personality::bot_prefers( second, ctx.primary_atts ) );
                    intent = kit_intent_score( buff, intents ); need = kit_config_need( buff, gun );
                    config = spawnstruct(); config.weapon = gun; config.buff = buff;
                    config.atts = []; config.atts[ 0 ] = first; config.atts[ 1 ] = second;
                    config.camo = "none"; config.reticle = "none";
                    keys = []; keys[ 0 ] = gun; keys[ 1 ] = buff; keys[ 2 ] = first; keys[ 3 ] = second;
                    current = kit_offer( ctx, config_slot, config, kit_vector( wanted, intent, need ), keys );
                    kit_data_trace( ctx, "config", current, false, buffs.size * pool.size * pool.size );
                    if ( kit_better( current, best ) ) best = current;
                }
            }
        }
    }
    if ( isdefined( best ) ) kit_data_trace( ctx, "config", best, true, buffs.size * pool.size * pool.size );
    return best;
}

kit_secondary_offer( ctx, primary, forced, two )
{
    if ( !two && isdefined( forced ) )
    {
        best = kit_neutral_offer( ctx, "secondary", forced ); best.mode = "forced";
        kit_data_trace( ctx, "secondary", best, true, ctx.force_secondary.size );
        return best;
    }
    if ( ctx.secondary_required != "" )
    {
        if ( two || !kit_contains( ctx.pools[ "secondary" ], ctx.secondary_required ) ) return undefined;
        return kit_weapon_offer( ctx, "secondary", ctx.secondary_required, primary );
    }
    pool = ctx.pools[ "secondary" ];
    if ( two ) pool = ctx.pools[ "primary" ];
    want_ol = !two && isdefined( ctx.offensive_launcher ) && ctx.offensive_launcher;
    best = undefined; candidate = undefined; n = 0; gun = ""; offers = [];
    for ( n = 0; n < pool.size; n++ )
    {
        gun = pool[ n ];
        if ( want_ol && !kit_is_offensive_launcher( gun ) ) continue;
        if ( !two || gun != primary )
        {
            candidate = kit_weapon_offer( ctx, "secondary", gun, primary );
            kit_data_trace( ctx, "secondary", candidate, false, pool.size );
            offers[ offers.size ] = candidate;
            if ( kit_better( candidate, best ) ) best = candidate;
        }
    }
    best = kit_lean_pick( ctx, "secondary", offers, best );
    if ( isdefined( best ) ) kit_data_trace( ctx, "secondary", best, true, pool.size );
    return best;
}

kit_streak_group( package, token, equipped )
{
    perk = ""; cost = 0;
    if ( package == "streaktype_specialist" )
    {
        perk = kit_specialist_perk( token );
        if ( perk == "" || isdefined( equipped[ perk ] ) ) return "";
        if ( !kit_permission( perk, "specialist" ) ) return "";
        if ( !maps\mp\killstreaks\_killstreaks::isspecialistkillstreak( token ) ) return "";
        return perk;
    }
    if ( package == "streaktype_support" )
    {
        if ( !maps\mp\killstreaks\_killstreaks::issupportkillstreak( token ) ) return "";
    }
    else if ( !maps\mp\killstreaks\_killstreaks::isassaultkillstreak( token ) ) return "";
    // Only equip killstreaks bots can currently call (keeps GSC + native loadout in sync).
    if ( !maps\mp\bots\_bot_streaks::sc_allowed( token ) ) return "";
    cost = kit_streak_cost( token );
    if ( cost <= 0 ) return "";
    return "cost_" + cost;
}

kit_streak_rank( ctx, package, gun )
{
    pool = kit_catalog( "streak" );
    groups = []; ranked = []; empty = [];
    intents = kit_weapon_intents( ctx, gun ); slot = 0; n = 0; token = ""; group = "";
    benefit = 0; best = undefined; current = undefined; keys = []; data = undefined;
    for ( n = 0; n < pool.size; n++ )
    {
        token = pool[ n ]; group = kit_streak_group( package, token, empty );
        if ( group != "" )
        {
            benefit = 0;
            if ( package == "streaktype_specialist" ) benefit = kit_intent_score( group, intents );
            data = spawnstruct(); data.token = token; data.group = group;
            keys = []; keys[ 0 ] = package; keys[ 1 ] = token;
            current = kit_offer( ctx, "streak", data, kit_vector( benefit, 0, 0 ), keys );
            kit_data_trace( ctx, "streak", current, false, pool.size );
            if ( kit_better( current, groups[ group ] ) ) groups[ group ] = current;
        }
    }
    keys = getarraykeys( groups ); used = [];
    for ( slot = 0; slot < keys.size; slot++ )
    {
        best = undefined;
        for ( n = 0; n < keys.size; n++ )
            if ( !isdefined( used[ keys[ n ] ] ) && kit_better( groups[ keys[ n ] ], best ) ) best = groups[ keys[ n ] ];
        ranked[ ranked.size ] = best; used[ best.value.group ] = true;
    }
    return ranked;
}

kit_plan_streak_set( ctx, package, equipped, gun, ranked )
{
    if ( !isdefined( ranked ) ) ranked = kit_streak_rank( ctx, package, gun );
    selected = []; result = spawnstruct(); n = 0; candidate = undefined; eligible = false;
    result.benefit = 0;
    // Unary eligibility plus one item per cost/base-perk partition, rank3.
    // Ranked group representatives are computed once for the weapon/package;
    // equipped base perks only delete Specialist partitions from this order.
    // The greedy maximum is exact under these constraints alone.
    for ( n = 0; n < ranked.size; n++ )
    {
        candidate = ranked[ n ]; eligible = true;
        if ( package == "streaktype_specialist" && isdefined( equipped[ candidate.value.group ] ) ) eligible = false;
        if ( eligible && selected.size < 3 )
        {
            selected[ selected.size ] = candidate.value.token;
            result.benefit += candidate.score[ 0 ];
        }
    }
    if ( selected.size != 3 ) return undefined;
    result.streaks = selected;
    return result;
}

kit_config_valid( weapon, ordinary_secondary, max_slots )
{
    if ( !isdefined( weapon ) || !isdefined( weapon.weapon ) || !isdefined( weapon.buff ) ||
        !isdefined( weapon.atts ) || weapon.atts.size != 2 ) return false;
    buffs = []; buffs[ 0 ] = "specialty_null";
    if ( !ordinary_secondary )
    {
        buffs = maps\mp\bots\_bot_weaponcal::bot_cal_excl_filter(
            kit_proficiencies( maps\mp\bots\_bot_personality::bot_weapon_type( weapon.weapon ) ), weapon.weapon );
        buffs[ buffs.size ] = "specialty_null";
    }
    if ( !kit_contains( buffs, weapon.buff ) ) return false;
    pool = kit_attachment_pool( weapon.weapon ); slots = 1;
    if ( weapon.buff == "specialty_bling" ) slots = 2;
    if ( max_slots < slots ) slots = max_slots;
    if ( !kit_contains( pool, weapon.atts[ 0 ] ) || !kit_contains( pool, weapon.atts[ 1 ] ) ) return false;
    if ( slots < 1 && weapon.atts[ 0 ] != "none" ) return false;
    if ( slots < 2 && weapon.atts[ 1 ] != "none" ) return false;
    return kit_attachments_compatible( weapon.atts[ 0 ], weapon.atts[ 1 ] );
}

kit_slot_valid( ctx, kind, item )
{
    forced = [];
    if ( kind == "primary" ) forced = ctx.force_primary;
    if ( kind == "secondary" ) forced = ctx.force_secondary;
    if ( kind == "tactical" ) forced = ctx.force_tactical;
    if ( kind == "lethal" ) forced = ctx.force_lethal;
    if ( forced.size ) return kit_contains( forced, item );
    if ( kind == "secondary" && ctx.secondary_required != "" && item != ctx.secondary_required ) return false;
    return kit_contains( ctx.pools[ kind ], item );
}

// This predicate validates a retained complete record, never manufactures one.
// It uses the same current pools, configuration budgets and set partitions.
kit_record_valid( ctx, record )
{
    if ( !isdefined( record ) || !isdefined( record.weapons ) || record.weapons.size != 2 ||
        !isdefined( record.perks ) || !isdefined( record.streaks ) || record.streaks.size != 3 ||
        !isdefined( record.deathstreak ) ) return false;
    if ( !isdefined( record.weapons[ 0 ] ) || !isdefined( record.weapons[ 1 ] ) ) return false;
    primary = record.weapons[ 0 ].weapon; secondary = record.weapons[ 1 ].weapon;
    if ( !isdefined( primary ) || !isdefined( secondary ) || !kit_slot_valid( ctx, "primary", primary ) ) return false;
    if ( ctx.primary_request != "" && primary != ctx.primary_request && !ctx.force_primary.size ) return false;
    keys = strtok( "1,2,3,5", "," ); n = 0; slot = 0; two = false;
    for ( n = 0; n < keys.size; n++ )
    {
        slot = int( keys[ n ] );
        if ( !isdefined( record.perks[ slot ] ) || !kit_contains( ctx.pools[ "perk" + slot ], record.perks[ slot ] ) ) return false;
    }
    two = record.perks[ 2 ] == "specialty_twoprimaries";
    if ( two )
    {
        if ( ctx.force_primary.size || ctx.force_secondary.size || primary == secondary ||
            !kit_contains( ctx.pools[ "primary" ], secondary ) ) return false;
    }
    else if ( !kit_slot_valid( ctx, "secondary", secondary ) ) return false;
    if ( !kit_config_valid( record.weapons[ 0 ], false, 2 ) ) return false;
    budget = 1;
    if ( two ) budget = 2; // actual delivery grants Overkill Pro at every level
    if ( !kit_config_valid( record.weapons[ 1 ], !two, budget ) ) return false;
    if ( !isdefined( record.perks[ 0 ] ) || !kit_slot_valid( ctx, "lethal", record.perks[ 0 ] ) ) return false;
    if ( !isdefined( record.perks[ 6 ] ) || !kit_slot_valid( ctx, "tactical", record.perks[ 6 ] ) ) return false;
    if ( !kit_contains( ctx.pools[ "perk4" ], record.deathstreak ) ) return false;
    equipped = []; groups = []; chosen = []; group = ""; token = "";
    pool = kit_catalog( "streak" );
    for ( n = 1; n < 4; n++ ) equipped[ record.perks[ n ] ] = true;
    for ( n = 0; n < 3; n++ )
    {
        token = record.streaks[ n ];
        if ( !isdefined( token ) || !kit_contains( pool, token ) || kit_contains( chosen, token ) ) return false;
        group = kit_streak_group( record.perks[ 5 ], token, equipped );
        if ( group == "" || isdefined( groups[ group ] ) ) return false;
        groups[ group ] = true; chosen[ n ] = token;
    }
    return true;
}

kit_reject_plan( ctx, count )
{
    valid = isdefined( self.bot_classes_built ) && self.bot_classes_built;
    request = ctx.primary_request; ctx.primary_request = "";
    index = 0; record = undefined;
    for ( index = 0; index < count; index++ )
    {
        record = self kit_class_read_slot( index );
        if ( !kit_record_valid( ctx, record ) ) valid = false;
    }
    ctx.primary_request = request;
    self.bot_kit_plan_failed = !valid;
    if ( !valid )
    {
        self.bot_classes_built = undefined;
        self.bot_change_class = undefined;
        self.bot_kit_request_class = undefined; self.bot_kit_request_reason = undefined;
    }
    f = []; fallback = "refuse";
    if ( valid ) fallback = "retain";
    f[ f.size ] = "e " + ctx.entity + " t " + gettime() + " reason " + ctx.reason;
    f[ f.size ] = " slot complete status impossible fallback " + fallback;
    BotPrintFields( "kitplanfail", f );
    return false;
}

kit_decorate( record, previous, entity )
{
    result = kit_copy_record( record ); slot = 0; two = result.perks[ 2 ] == "specialty_twoprimaries";
    for ( slot = 0; slot < 2; slot++ )
    {
        result.weapons[ slot ].camo = kit_cosmetic( "camo", entity );
        result.weapons[ slot ].reticle = kit_cosmetic( "reticle", entity );
        if ( slot == 1 && !two ) { result.weapons[ slot ].camo = "none"; result.weapons[ slot ].reticle = "none"; }
    }
    if ( isdefined( previous ) )
    {
        result.weapons[ 0 ].camo = previous.weapons[ 0 ].camo;
        result.weapons[ 0 ].reticle = "none";
        if ( two && previous.weapons[ 1 ].weapon == result.weapons[ 1 ].weapon )
        {
            result.weapons[ 1 ].camo = previous.weapons[ 1 ].camo;
            result.weapons[ 1 ].reticle = previous.weapons[ 1 ].reticle;
        }
    }
    return result;
}

kit_force_snapshot( ctx )
{
    forced = spawnstruct();
    forced.primary = kit_calibration_pick( ctx.force_primary, ctx.entity, "force_primary" );
    forced.secondary = kit_calibration_pick( ctx.force_secondary, ctx.entity, "force_secondary" );
    forced.tactical = kit_calibration_pick( ctx.force_tactical, ctx.entity, "force_tactical" );
    forced.lethal = kit_calibration_pick( ctx.force_lethal, ctx.entity, "force_lethal" );
    return forced;
}

kit_equipment_offer( ctx, kind, forced, want )
{
    if ( !isdefined( forced ) ) return kit_pick_equipment( ctx, kind, want, undefined );
    selected = kit_neutral_offer( ctx, kind, forced ); selected.mode = "forced";
    count = ctx.force_tactical.size;
    if ( kind == "lethal" ) count = ctx.force_lethal.size;
    kit_data_trace( ctx, kind, selected, true, count );
    return selected;
}

// Independent category maxima. No appearance/engine writes occur here.
kit_plan_atoms( ctx, forced )
{
    atoms = spawnstruct(); atoms.forced = forced;
    atoms.primary = undefined;
    if ( isdefined( atoms.forced.primary ) )
    {
        atoms.primary = kit_neutral_offer( ctx, "primary", atoms.forced.primary ); atoms.primary.mode = "forced";
        kit_data_trace( ctx, "primary", atoms.primary, true, ctx.force_primary.size );
    }
    else atoms.primary = kit_pick_weapon( ctx, "primary", undefined );
    if ( !isdefined( atoms.primary ) ) { kit_empty_trace( ctx, "primary" ); return undefined; }
    gun = atoms.primary.value;
    if ( isdefined( ctx.style_enabled ) && ctx.style_enabled )
    {
        ctx.synergy = kit_style_roll_synergy( ctx, gun );
        ctx.offensive_launcher = kit_style_roll_offensive_launcher( ctx );
    }
    atoms.config = kit_config( ctx, gun, false, false, 2 );
    atoms.tactical = kit_equipment_offer( ctx, "tactical", atoms.forced.tactical, ctx.tactical_want );
    atoms.lethal = kit_equipment_offer( ctx, "lethal", atoms.forced.lethal, ctx.lethal_want );
    atoms.deathstreak = kit_pick_perk_offer( ctx, "perk4", gun, undefined );
    if ( !isdefined( atoms.config ) ) { kit_empty_trace( ctx, "primary_config" ); return undefined; }
    if ( !isdefined( atoms.tactical ) ) { kit_empty_trace( ctx, "tactical" ); return undefined; }
    if ( !isdefined( atoms.lethal ) ) { kit_empty_trace( ctx, "lethal" ); return undefined; }
    if ( !isdefined( atoms.deathstreak ) ) { kit_empty_trace( ctx, "perk4" ); return undefined; }
    return atoms;
}

kit_plan_shapes( ctx, atoms )
{
    shapes = []; two = false; slot = 0; secondary = undefined; config = undefined; shape = undefined; budget = 1;
    for ( slot = 0; slot < 2; slot++ )
    {
        two = slot == 1;
        if ( !two || ( !ctx.force_primary.size && !ctx.force_secondary.size && ctx.secondary_required == "" &&
             !( isdefined( ctx.offensive_launcher ) && ctx.offensive_launcher ) ) )
        {
            secondary = kit_secondary_offer( ctx, atoms.primary.value, atoms.forced.secondary, two );
            if ( isdefined( secondary ) )
            {
                budget = 1;
                if ( two ) budget = 2; // real always-Pro delivery; no unlock writes
                config = kit_config( ctx, secondary.value, true, !two, budget );
                if ( isdefined( config ) )
                {
                    shape = spawnstruct(); shape.secondary = config.value; shape.weapon = secondary;
                    shape.two = two; shapes[ slot ] = shape;
                }
            }
        }
    }
    return shapes;
}

kit_base_alternative( ctx, primary, shape, first, second, third, set )
{
    intents = kit_weapon_intents( ctx, primary );
    benefit = kit_intent_score( first, intents ) + kit_intent_score( second, intents ) + kit_intent_score( third, intents );
    if ( isdefined( ctx.style_enabled ) && ctx.style_enabled )
        benefit += kit_style_perk_bonus( ctx, "perk1", first ) + kit_style_perk_bonus( ctx, "perk2", second ) +
            kit_style_perk_bonus( ctx, "perk3", third );
    // Distinct declared secondary preference and the retained AA role are real
    // intents. Unknown range and package utility never become synthetic tags.
    gun = shape.secondary.weapon; type = maps\mp\bots\_bot_personality::bot_weapon_type( gun );
    ol_pref = !shape.two && isdefined( ctx.offensive_launcher ) && ctx.offensive_launcher && kit_is_offensive_launcher( gun );
    if ( ol_pref || ( ctx.secondary_pref != "" && ( maps\mp\bots\_bot_personality::bot_prefers( type, ctx.secondary_pref ) ||
        maps\mp\bots\_bot_personality::bot_prefers( gun, ctx.secondary_pref ) ) ) ) benefit++;
    if ( ctx.aa_role && gun == "stinger" ) benefit++;
    affinity = 0;
    if ( ctx.overkill_known )
    {
        affinity = 100 - ctx.overkill;
        if ( shape.two ) affinity = ctx.overkill;
    }
    value = spawnstruct(); value.first = first; value.second = second; value.third = third;
    value.secondary = shape.secondary; value.streaks = set.streaks;
    keys = []; keys[ 0 ] = primary; keys[ 1 ] = first; keys[ 2 ] = second; keys[ 3 ] = third;
    keys[ 4 ] = gun; keys[ 5 ] = shape.secondary.buff;
    keys[ 6 ] = shape.secondary.atts[ 0 ]; keys[ 7 ] = shape.secondary.atts[ 1 ];
    n = 0;
    for ( n = 0; n < set.streaks.size; n++ ) keys[ keys.size ] = set.streaks[ n ];
    return kit_offer( ctx, "base_shape", value, kit_vector( benefit, affinity, kit_player_coverage( primary, gun ) ), keys );
}

kit_plan_base( ctx, primary, package, shapes )
{
    first = kit_pick_perk_offer( ctx, "perk1", primary, undefined );
    third = kit_pick_perk_offer( ctx, "perk3", primary, undefined );
    if ( !isdefined( first ) || !isdefined( third ) ) return undefined;
    firsts = []; firsts[ 0 ] = first.value; thirds = []; thirds[ 0 ] = third.value;
    if ( package == "streaktype_specialist" )
    {
        // Only this package's feasibility couples the equipped base perks.
        // All actual perk1 x perk3 pairs are considered for each perk2 shape;
        // weapons/configurations are already category maxima, never a blind
        // global inventory Cartesian product.
        firsts = ctx.pools[ "perk1" ]; thirds = ctx.pools[ "perk3" ];
    }
    ranked = kit_streak_rank( ctx, package, primary ); seconds = ctx.pools[ "perk2" ];
    use_ws = isdefined( ctx.style_enabled ) && ctx.style_enabled && package != "streaktype_specialist" &&
        !kit_style_mode_dropzone( ctx.mode_id );
    wset = undefined;
    if ( use_ws )
    {
        wset = kit_style_weighted_streaks( ctx, package );
        if ( !isdefined( wset ) ) return undefined;
    }
    best = undefined; candidate = undefined; shape = undefined; equipped = []; set = undefined;
    a = 0; b = 0; d = 0; shape_slot = 0; second = "";
    for ( b = 0; b < seconds.size; b++ )
    {
        second = seconds[ b ]; shape_slot = 0;
        if ( second == "specialty_twoprimaries" )
        {
            if ( isdefined( ctx.offensive_launcher ) && ctx.offensive_launcher ) continue;
            shape_slot = 1;
        }
        shape = shapes[ shape_slot ];
        if ( isdefined( shape ) )
        {
            for ( a = 0; a < firsts.size; a++ )
            {
                for ( d = 0; d < thirds.size; d++ )
                {
                    equipped = []; equipped[ firsts[ a ] ] = true; equipped[ second ] = true; equipped[ thirds[ d ] ] = true;
                    if ( use_ws ) set = wset;
                    else set = kit_plan_streak_set( ctx, package, equipped, primary, ranked );
                    if ( isdefined( set ) )
                    {
                        candidate = kit_base_alternative( ctx, primary, shape, firsts[ a ], second, thirds[ d ], set );
                        kit_data_trace( ctx, "base_shape", candidate, false, firsts.size * seconds.size * thirds.size );
                        if ( kit_better( candidate, best ) ) best = candidate;
                    }
                }
            }
        }
    }
    if ( isdefined( best ) ) kit_data_trace( ctx, "base_shape", best, true, firsts.size * seconds.size * thirds.size );
    return best;
}

kit_plan_package( ctx, primary, shapes )
{
    pool = ctx.pools[ "perk5" ]; best = undefined; current = undefined;
    package = ""; alternative = undefined; value = undefined; keys = []; n = 0;
    feasible = []; fkeys = []; fweights = [];
    for ( n = 0; n < pool.size; n++ )
    {
        package = pool[ n ]; alternative = kit_plan_base( ctx, primary, package, shapes );
        if ( isdefined( alternative ) )
        {
            value = spawnstruct(); value.package = package; value.base = alternative.value;
            // Unlike package utilities remain unknown. Each package brings its
            // own best feasible base and set; only package identity breaks this
            // genuine equality, never a fabricated Specialist-vs-UAV score.
            keys = []; keys[ 0 ] = package;
            current = kit_offer( ctx, "package", value, kit_vector( 0, 0, 0 ), keys );
            kit_data_trace( ctx, "package", current, false, pool.size );
            if ( isdefined( ctx.style_enabled ) && ctx.style_enabled )
            {
                feasible[ feasible.size ] = current;
                fkeys[ fkeys.size ] = current.key;
                fweights[ fweights.size ] = kit_style_package_weight( ctx.archetype_id, ctx.mode_id, package );
            }
            if ( kit_better( current, best ) ) best = current;
        }
    }
    if ( isdefined( ctx.style_enabled ) && ctx.style_enabled && feasible.size >= 2 )
        best = feasible[ kit_style_weighted_pick( ctx, "style_package", fkeys, fweights ) ];
    if ( isdefined( best ) ) kit_data_trace( ctx, "package", best, true, pool.size );
    return best;
}

// =============================================================================
// Archetype & Weapon Expression loadout planner
// Exact bit-for-bit mirror of botnav_loadout_planner.hpp & codlab/games/iw5/lobbysim.py.
// =============================================================================

kit_style_mode_obj_hold( m )
{
    return m == "dom" || m == "hq" || m == "grnd" || m == "dz" || m == "dd";
}

kit_style_mode_dropzone( m )
{
    return m == "grnd" || m == "dz";
}

kit_style_weighted_pick( ctx, slot, keys, weights )
{
    if ( keys.size <= 1 ) return 0;
    ord = []; i = 0; j = 0; idx = 0;
    for ( i = 0; i < keys.size; i++ )
    {
        idx = i;
        ord[ ord.size ] = idx;
        j = ord.size - 1;
        while ( j > 0 && kit_key_less( keys[ idx ], keys[ ord[ j - 1 ] ] ) )
        {
            ord[ j ] = ord[ j - 1 ];
            ord[ j - 1 ] = idx;
            j--;
        }
    }
    total = 0; w = 0;
    for ( i = 0; i < ord.size; i++ )
    {
        w = weights[ ord[ i ] ];
        if ( w > 0 ) total += w;
    }
    if ( total <= 0 ) return ord[ 0 ];
    empty = [];
    u = kit_offer( ctx, slot, slot, kit_vector( 0, 0, 0 ), empty ).tie;
    draw = u % total; sum = 0;
    for ( i = 0; i < ord.size; i++ )
    {
        w = weights[ ord[ i ] ];
        if ( w > 0 ) sum += w;
        if ( draw < sum ) return ord[ i ];
    }
    return ord[ 0 ];
}

kit_style_package_weight( arch, mode_id, package )
{
    if ( kit_style_mode_dropzone( mode_id ) )
    {
        if ( package == "streaktype_support" ) return 45;
        if ( package == "streaktype_specialist" ) return 45;
        return 10;
    }
    ass = 45; sup = 35; spec = 20;
    if ( arch == "sweat" || arch == "quickscoper" ) { ass = 40; sup = 5; spec = 55; }
    else if ( arch == "femboy" || arch == "lurker" ) { ass = 70; sup = 5; spec = 25; }
    else if ( arch == "rambo" || arch == "rusher" || arch == "demolitionist" || arch == "streamer" ||
              arch == "loudmouth" || arch == "pointman" || arch == "sniper" || arch == "marksman" ||
              arch == "camper" || arch == "gremlin" ) { ass = 80; sup = 15; spec = 5; }
    else if ( arch == "teamplayer" || arch == "heavy" || arch == "coward" || arch == "bot" ) { ass = 30; sup = 60; spec = 10; }
    if ( package == "streaktype_support" ) return sup;
    if ( package == "streaktype_specialist" ) return spec;
    return ass;
}

kit_style_streak_theme( arch, tok )
{
    if ( arch == "camper" || arch == "rat" || arch == "sniper" || arch == "marksman" )
    {
        if ( tok == "ims" || tok == "airdrop_sentry_minigun" || tok == "airdrop_trap" ||
             tok == "remote_mg_turret" || tok == "sam_turret" || tok == "uav" ||
             tok == "uav_support" || tok == "counter_uav" ) return 3;
        return 1;
    }
    if ( arch == "teamplayer" || arch == "heavy" || arch == "pointman" || arch == "coward" || arch == "bot" )
    {
        if ( tok == "uav" || tok == "uav_support" || tok == "counter_uav" || tok == "deployable_vest" ||
             tok == "sam_turret" || tok == "airdrop_sentry_minigun" || tok == "emp" ||
             tok == "triple_uav" || tok == "escort_airdrop" || tok == "airdrop_juggernaut_recon" ||
             tok == "remote_mg_turret" ) return 3;
        return 1;
    }
    if ( arch == "rusher" || arch == "rambo" || arch == "femboy" || arch == "sweat" ||
         arch == "quickscoper" || arch == "streamer" || arch == "loudmouth" || arch == "lurker" )
    {
        if ( tok == "uav" || tok == "predator_missile" || tok == "precision_airstrike" ||
             tok == "helicopter" || tok == "littlebird_flock" || tok == "littlebird_support" ||
             tok == "helicopter_flares" || tok == "ac130" || tok == "uav_support" ||
             tok == "counter_uav" || tok == "triple_uav" || tok == "stealth_airstrike" || tok == "emp" ) return 3;
        return 1;
    }
    if ( arch == "demolitionist" || arch == "gremlin" )
    {
        if ( tok == "predator_missile" || tok == "precision_airstrike" || tok == "ims" ||
             tok == "remote_mortar" || tok == "ac130" || tok == "airdrop_trap" ||
             tok == "stealth_airstrike" || tok == "airdrop_remote_tank" || tok == "osprey_gunner" ||
             tok == "airdrop_assault" ) return 3;
        return 1;
    }
    if ( tok == "uav" || tok == "predator_missile" || tok == "airdrop_assault" ||
         tok == "helicopter" || tok == "uav_support" || tok == "counter_uav" ||
         tok == "deployable_vest" || tok == "sam_turret" || tok == "triple_uav" ) return 3;
    return 1;
}

kit_style_streak_cost_w( arch, tier, cost )
{
    if ( tier <= 0 || arch == "bot" )
    {
        if ( cost <= 5 ) return 10;
        if ( cost <= 7 ) return 6;
        if ( cost <= 10 ) return 2;
        return 1;
    }
    if ( tier == 1 )
    {
        if ( cost <= 6 ) return 8;
        if ( cost <= 9 ) return 5;
        if ( cost <= 12 ) return 2;
        return 1;
    }
    if ( tier <= 3 )
    {
        if ( cost <= 5 ) return 6;
        if ( cost <= 9 ) return 7;
        if ( cost <= 12 ) return 4;
        return 2;
    }
    if ( cost <= 4 ) return 5;
    if ( cost <= 8 ) return 7;
    if ( cost <= 15 ) return 7;
    return 4;
}

kit_style_streak_weight( ctx, tok, cost )
{
    if ( ctx.is_gremlin || ctx.archetype_id == "gremlin" )
    {
        if ( tok == "airdrop_trap" || tok == "ims" || tok == "remote_mortar" ||
             tok == "airdrop_remote_tank" || tok == "airdrop_juggernaut" ||
             tok == "osprey_gunner" || tok == "escort_airdrop" ) return 4;
        return 2;
    }
    return kit_style_streak_theme( ctx.archetype_id, tok ) * kit_style_streak_cost_w( ctx.archetype_id, ctx.skill_tier, cost );
}

kit_style_weighted_streaks( ctx, package )
{
    pool = kit_catalog( "streak" ); empty = [];
    en_tok = []; en_grp = []; en_w = [];
    n = 0; tok = ""; grp = ""; cost = 0;
    for ( n = 0; n < pool.size; n++ )
    {
        tok = pool[ n ];
        grp = kit_streak_group( package, tok, empty );
        if ( grp != "" )
        {
            cost = kit_streak_cost( tok );
            en_tok[ en_tok.size ] = tok;
            en_grp[ en_grp.size ] = grp;
            en_w[ en_w.size ] = kit_style_streak_weight( ctx, tok, cost );
        }
    }
    selected = []; used = []; pick_i = 0;
    for ( pick_i = 0; pick_i < 3; pick_i++ )
    {
        cidx = []; ckeys = []; cw = [];
        for ( n = 0; n < en_tok.size; n++ )
        {
            if ( isdefined( used[ en_grp[ n ] ] ) ) continue;
            cidx[ cidx.size ] = n;
            ckeys[ ckeys.size ] = en_tok[ n ];
            cw[ cw.size ] = en_w[ n ];
        }
        if ( !cidx.size ) return undefined;
        win = cidx[ kit_style_weighted_pick( ctx, "style_streak_" + pick_i, ckeys, cw ) ];
        selected[ pick_i ] = en_tok[ win ];
        used[ en_grp[ win ] ] = true;
    }
    res = spawnstruct(); res.benefit = 0; res.streaks = selected;
    return res;
}

kit_style_deathstreak_weight( ctx, item )
{
    arch = ctx.archetype_id;
    if ( ctx.is_gremlin || arch == "demolitionist" || arch == "gremlin" || arch == "rambo" || arch == "loudmouth" )
    {
        if ( item == "specialty_grenadepulldeath" || item == "specialty_c4death" ) return 3;
        return 1;
    }
    if ( arch == "camper" || arch == "coward" || arch == "heavy" || arch == "rat" || arch == "bot" )
    {
        if ( item == "specialty_finalstand" || item == "specialty_juiced" ) return 3;
        return 1;
    }
    if ( arch == "sweat" || arch == "quickscoper" || arch == "sniper" || arch == "marksman" || arch == "lurker" )
    {
        if ( item == "specialty_stopping_power" || item == "specialty_revenge" ) return 3;
        return 1;
    }
    if ( item == "specialty_juiced" || item == "specialty_revenge" ) return 3;
    return 1;
}

kit_style_pick_deathstreak( ctx, excluded )
{
    pool = ctx.pools[ "perk4" ];
    cands = []; keys = []; weights = []; i = 0; item = "";
    for ( i = 0; i < pool.size; i++ )
    {
        item = pool[ i ];
        if ( isdefined( excluded ) && item == excluded ) continue;
        k = []; k[ 0 ] = item;
        o = kit_offer( ctx, "perk4", item, kit_vector( 0, 0, 0 ), k );
        cands[ cands.size ] = o;
        keys[ keys.size ] = o.key;
        weights[ weights.size ] = kit_style_deathstreak_weight( ctx, item );
    }
    if ( !cands.size ) return undefined;
    if ( cands.size == 1 ) return cands[ 0 ];
    return cands[ kit_style_weighted_pick( ctx, "style_perk4", keys, weights ) ];
}

kit_style_roll_synergy( ctx, gun )
{
    syn = spawnstruct(); syn.id = 0;
    syn.primary_att = ""; syn.tactical = ""; syn.lethal = ""; syn.perk1 = ""; syn.perk2 = "";
    tac_free = ( !ctx.force_tactical.size && ( !isdefined( ctx.tactical_want ) || ctx.tactical_want == "" ) );
    leth_free = ( !ctx.force_lethal.size && ( !isdefined( ctx.lethal_want ) || ctx.lethal_want == "" ) );
    has_smoke = tac_free && kit_contains( ctx.pools[ "tactical" ], "smoke_grenade_mp" );
    has_trophy = tac_free && kit_contains( ctx.pools[ "tactical" ], "trophy_mp" );
    has_fs = tac_free && ( kit_contains( ctx.pools[ "tactical" ], "flash_grenade_mp" ) ||
        kit_contains( ctx.pools[ "tactical" ], "concussion_grenade_mp" ) );
    has_c4 = leth_free && kit_contains( ctx.pools[ "lethal" ], "c4_mp" );
    has_therm = kit_contains( kit_attachment_pool( gun ), "thermal" );
    has_qd = kit_contains( ctx.pools[ "perk2" ], "specialty_quickdraw" );
    has_bs = kit_contains( ctx.pools[ "perk2" ], "_specialty_blastshield" );
    has_rec = kit_contains( ctx.pools[ "perk1" ], "specialty_paint" );

    empty = [];
    u = kit_offer( ctx, "style_synergy", "style_synergy", kit_vector( 0, 0, 0 ), empty ).tie % 100;
    arch = ctx.archetype_id;
    if ( arch == "lurker" || arch == "marksman" )
    {
        if ( u < 30 && has_therm && has_smoke ) { syn.id = 1; syn.primary_att = "thermal"; syn.tactical = "smoke_grenade_mp"; }
    }
    else if ( arch == "demolitionist" )
    {
        if ( u < 30 && has_qd && has_c4 ) { syn.id = 2; syn.perk2 = "specialty_quickdraw"; syn.lethal = "c4_mp"; }
    }
    else if ( arch == "pointman" )
    {
        if ( u < 30 && has_bs && has_trophy ) { syn.id = 3; syn.perk2 = "_specialty_blastshield"; syn.tactical = "trophy_mp"; }
    }
    else if ( arch == "teamplayer" )
    {
        if ( u < 18 && has_bs && has_trophy ) { syn.id = 3; syn.perk2 = "_specialty_blastshield"; syn.tactical = "trophy_mp"; }
        else if ( u >= 18 && u < 35 && has_rec && has_fs ) { syn.id = 4; syn.perk1 = "specialty_paint"; syn.tactical = "flash_grenade_mp,concussion_grenade_mp"; }
    }
    else if ( arch == "sweat" )
    {
        if ( u < 18 && has_qd && has_c4 ) { syn.id = 2; syn.perk2 = "specialty_quickdraw"; syn.lethal = "c4_mp"; }
        else if ( u >= 18 && u < 35 && has_rec && has_fs ) { syn.id = 4; syn.perk1 = "specialty_paint"; syn.tactical = "flash_grenade_mp,concussion_grenade_mp"; }
    }
    else if ( ctx.skill_tier == 6 )
    {
        if ( u < 25 && has_bs && has_trophy ) { syn.id = 3; syn.perk2 = "_specialty_blastshield"; syn.tactical = "trophy_mp"; }
    }
    return syn;
}

kit_is_offensive_launcher( gun )
{
    return gun == "iw5_smaw" || gun == "rpg" || gun == "m320" || gun == "xm25";
}

kit_style_roll_offensive_launcher( ctx )
{
    if ( !isdefined( ctx.style_enabled ) || !ctx.style_enabled ) return false;
    if ( ctx.aa_role || ctx.secondary_required != "" || ctx.force_secondary.size > 0 ) return false;
    rate = 0;
    arch = ctx.archetype_id;
    if ( arch == "demolitionist" ) rate = 75;
    else if ( arch == "heavy" ) rate = 45;
    else if ( arch == "gremlin" ) rate = 35;
    else if ( arch == "rambo" || arch == "loudmouth" ) rate = 30;
    else if ( arch == "rifleman" ) rate = 25;
    else if ( arch == "teamplayer" || arch == "pointman" || arch == "bot" ) rate = 20;
    if ( rate <= 0 ) return false;
    pool = ctx.pools[ "secondary" ];
    has_ol = false;
    for ( i = 0; i < pool.size; i++ )
    {
        if ( kit_is_offensive_launcher( pool[ i ] ) ) { has_ol = true; break; }
    }
    if ( !has_ol ) return false;
    empty = [];
    u = kit_offer( ctx, "launcher_sec", "launcher_sec", kit_vector( 0, 0, 0 ), empty ).tie % 100;
    return u < rate;
}

kit_style_perk_bonus( ctx, kind, item )
{
    bonus = 0; syn = ctx.synergy;
    if ( kind == "perk1" && isdefined( syn ) && syn.perk1 != "" && item == syn.perk1 ) bonus += 2;
    if ( kind == "perk2" )
    {
        if ( isdefined( syn ) && syn.perk2 != "" && item == syn.perk2 ) bonus += 2;
        else if ( ( !isdefined( syn ) || syn.perk2 == "" ) && kit_style_mode_obj_hold( ctx.mode_id ) && item == "_specialty_blastshield" )
            bonus += 1;
    }
    if ( kind == "perk3" && ctx.mode_id == "sd" && ( item == "specialty_quieter" || item == "specialty_detectexplosive" ) )
        bonus += 1;
    return bonus;
}

kit_style_pick_equipment( ctx, kind, want, excluded )
{
    pool = ctx.pools[ kind ]; pref = ctx.tactical; eff_want = "";
    if ( isdefined( want ) && want != "" ) eff_want = want;
    if ( kind == "lethal" )
    {
        pref = ctx.lethal;
        if ( eff_want == "" && isdefined( ctx.synergy ) && ctx.synergy.lethal != "" ) eff_want = ctx.synergy.lethal;
    }
    else if ( eff_want == "" && isdefined( ctx.synergy ) && ctx.synergy.tactical != "" )
    {
        eff_want = ctx.synergy.tactical;
    }
    best = undefined; current = undefined; item = ""; keys = []; explicit = 0; affinity = 0; i = 0;
    all = []; use_mt = ( kind == "tactical" && ( kit_style_mode_obj_hold( ctx.mode_id ) || ctx.mode_id == "sd" ) );
    for ( i = 0; i < pool.size; i++ )
    {
        item = pool[ i ]; explicit = 0; affinity = 0;
        if ( isdefined( excluded ) && item == excluded ) continue;
        if ( eff_want != "" ) explicit = int( maps\mp\bots\_bot_personality::bot_prefers( item, eff_want ) );
        if ( pref != "" ) affinity = int( maps\mp\bots\_bot_personality::bot_prefers( item, pref ) );
        keys = []; keys[ 0 ] = item;
        current = kit_offer( ctx, kind, item, kit_vector( explicit, affinity, 0 ), keys );
        if ( use_mt ) all[ all.size ] = current;
        if ( kit_better( current, best ) ) best = current;
    }
    if ( isdefined( best ) && use_mt && all.size >= 2 )
    {
        top = []; tkeys = []; tw = [];
        for ( i = 0; i < all.size; i++ )
        {
            c = all[ i ];
            if ( c.score[ 0 ] == best.score[ 0 ] && c.score[ 1 ] == best.score[ 1 ] && c.score[ 2 ] == best.score[ 2 ] )
            {
                top[ top.size ] = c;
                tkeys[ tkeys.size ] = c.key;
                w = 1;
                if ( kit_style_mode_obj_hold( ctx.mode_id ) && ( c.value == "trophy_mp" || c.value == "smoke_grenade_mp" ) ) w = 3;
                else if ( ctx.mode_id == "sd" && c.value == "smoke_grenade_mp" ) w = 3;
                tw[ tw.size ] = w;
            }
        }
        if ( top.size >= 2 ) best = top[ kit_style_weighted_pick( ctx, "style_tactical", tkeys, tw ) ];
    }
    return best;
}

kit_style_att_hit( a0, a1, list )
{
    return maps\mp\bots\_bot_personality::bot_prefers( a0, list ) || maps\mp\bots\_bot_personality::bot_prefers( a1, list );
}

kit_style_soft_att_w( ctx, wtype, a0, a1 )
{
    w = 1;
    if ( a0 != "none" ) w += 1;
    arch = ctx.archetype_id;
    if ( ctx.is_gremlin || arch == "gremlin" )
    {
        if ( ( wtype == "weapon_shotgun" || wtype == "weapon_smg" ) && kit_style_att_hit( a0, a1, "acog,thermal,heartbeat,hybrid,hamrhybrid" ) ) w += 6;
        else if ( wtype == "weapon_sniper" && kit_style_att_hit( a0, a1, "acog,silencer,heartbeat" ) ) w += 5;
        else if ( kit_style_att_hit( a0, a1, "thermal,heartbeat,gl,gp25,m320,shotgun" ) ) w += 5;
        return w;
    }
    if ( arch == "heavy" && kit_style_att_hit( a0, a1, "grip,xmags,reflex,eotech" ) ) w += 3;
    else if ( arch == "demolitionist" && kit_style_att_hit( a0, a1, "gl,gp25,m320,xmags" ) ) w += 3;
    else if ( arch == "marksman" && kit_style_att_hit( a0, a1, "acog,hybrid,hamrhybrid,reflex,eotech" ) ) w += 3;
    else if ( arch == "sniper" && kit_style_att_hit( a0, a1, "vzscope,thermal,silencer,xmags" ) ) w += 3;
    else if ( ( arch == "lurker" || arch == "rat" || arch == "coward" ) && kit_style_att_hit( a0, a1, "silencer,heartbeat,xmags" ) ) w += 3;
    else if ( ( arch == "rusher" || arch == "pointman" || arch == "femboy" || arch == "sweat" ) &&
              kit_style_att_hit( a0, a1, "xmags,rof,silencer,reflex,eotech,grip" ) ) w += 3;
    else if ( ( arch == "rifleman" || arch == "teamplayer" ) &&
              kit_style_att_hit( a0, a1, "reflex,eotech,hybrid,hamrhybrid,xmags,silencer" ) ) w += 2;
    return w;
}

kit_style_primary_config( ctx, gun, ordinary_secondary, max_slots )
{
    buffs = []; buffs[ 0 ] = "specialty_null";
    wtype = maps\mp\bots\_bot_personality::bot_weapon_type( gun );
    if ( !ordinary_secondary )
    {
        buffs = maps\mp\bots\_bot_weaponcal::bot_cal_excl_filter( kit_proficiencies( wtype ), gun );
        buffs[ buffs.size ] = "specialty_null";
    }
    pool = kit_attachment_pool( gun ); best = undefined; all = []; seen = [];
    intents = kit_weapon_intents( ctx, gun ); syn_att = "";
    if ( isdefined( ctx.synergy ) && ctx.synergy.primary_att != "" ) syn_att = ctx.synergy.primary_att;
    b = 0; a = 0; d = 0;
    for ( b = 0; b < buffs.size; b++ )
    {
        buff = buffs[ b ]; slots = 1;
        if ( buff == "specialty_bling" ) slots = 2;
        if ( max_slots < slots ) slots = max_slots;
        for ( a = 0; a < pool.size; a++ )
        {
            for ( d = 0; d < pool.size; d++ )
            {
                first = pool[ a ]; second = pool[ d ];
                usable = kit_attachments_compatible( first, second );
                if ( slots < 2 && second != "none" ) usable = false;
                if ( slots < 1 && first != "none" ) usable = false;
                if ( usable )
                {
                    if ( first == "none" && second != "none" ) { swap = first; first = second; second = swap; }
                    else if ( first != "none" && second != "none" && kit_key_less( second, first ) &&
                        kit_attachments_compatible( second, first ) )
                    { swap = first; first = second; second = swap; }
                    ph = 0;
                    if ( ctx.primary_atts != "" ) ph = int( kit_style_att_hit( first, second, ctx.primary_atts ) );
                    sh = 0;
                    if ( syn_att != "" ) sh = int( kit_style_att_hit( first, second, syn_att ) );
                    wanted = ph;
                    if ( sh ) wanted = sh * 2 + ph;
                    intent = kit_intent_score( buff, intents ); need = kit_config_need( buff, gun );
                    cfg = spawnstruct(); cfg.weapon = gun; cfg.buff = buff;
                    cfg.atts = []; cfg.atts[ 0 ] = first; cfg.atts[ 1 ] = second;
                    cfg.camo = "none"; cfg.reticle = "none";
                    keys = []; keys[ 0 ] = gun; keys[ 1 ] = buff; keys[ 2 ] = first; keys[ 3 ] = second;
                    cur = kit_offer( ctx, "primary_config", cfg, kit_vector( wanted, intent, need ), keys );
                    if ( !isdefined( seen[ cur.key ] ) ) { seen[ cur.key ] = true; all[ all.size ] = cur; }
                    if ( kit_better( cur, best ) ) best = cur;
                }
            }
        }
    }
    if ( !isdefined( best ) ) return undefined;
    top = []; tkeys = []; tw = []; i = 0;
    for ( i = 0; i < all.size; i++ )
    {
        c = all[ i ];
        if ( c.score[ 0 ] == best.score[ 0 ] && c.score[ 1 ] == best.score[ 1 ] && c.score[ 2 ] == best.score[ 2 ] )
        {
            top[ top.size ] = c;
            tkeys[ tkeys.size ] = c.key;
            tw[ tw.size ] = kit_style_soft_att_w( ctx, wtype, c.value.atts[ 0 ], c.value.atts[ 1 ] );
        }
    }
    if ( top.size >= 2 ) best = top[ kit_style_weighted_pick( ctx, "style_primary_config", tkeys, tw ) ];
    return best;
}

kit_plan( ctx )
{
    forced = kit_force_snapshot( ctx );
    record = kit_plan_source( ctx, forced );
    if ( !isdefined( record ) && !isdefined( maps\mp\bots\_bot_loadout_native::kit_planner_available() ) )
        maps\mp\bots\_bot_loadout_native::kit_missing_planner();
    maps\mp\bots\_bot_loadout_native::kit_shadow_plan( ctx, forced, record );
    return record;
}

kit_plan_source( ctx, forced )
{
    if ( maps\mp\bots\_bot_loadout_native::kit_native_ready() ) return maps\mp\bots\_bot_loadout_native::kit_native_plan( ctx, forced );
    atoms = kit_plan_atoms( ctx, forced );
    if ( !isdefined( atoms ) ) return undefined;
    shapes = kit_plan_shapes( ctx, atoms );
    package = kit_plan_package( ctx, atoms.primary.value, shapes );
    if ( !isdefined( package ) ) { kit_empty_trace( ctx, "base_package_set" ); return undefined; }
    base = package.value.base; record = spawnstruct(); record.weapons = [];
    record.weapons[ 0 ] = atoms.config.value; record.weapons[ 1 ] = base.secondary;
    record.perks = []; record.perks[ 0 ] = atoms.lethal.value; record.perks[ 1 ] = base.first;
    record.perks[ 2 ] = base.second; record.perks[ 3 ] = base.third;
    record.perks[ 5 ] = package.value.package; record.perks[ 6 ] = atoms.tactical.value;
    record.deathstreak = atoms.deathstreak.value; record.streaks = base.streaks;
    if ( !kit_record_valid( ctx, record ) ) { kit_empty_trace( ctx, "record_validation" ); return undefined; }
    keys = []; keys[ 0 ] = record.weapons[ 0 ].weapon; keys[ 1 ] = record.weapons[ 1 ].weapon;
    keys[ 2 ] = record.perks[ 0 ]; keys[ 3 ] = record.perks[ 1 ]; keys[ 4 ] = record.perks[ 2 ];
    keys[ 5 ] = record.perks[ 3 ]; keys[ 6 ] = record.perks[ 5 ]; keys[ 7 ] = record.perks[ 6 ]; keys[ 8 ] = record.deathstreak;
    kit_data_trace( ctx, "complete", kit_offer( ctx, "complete", record, kit_vector( 0, 0, 0 ), keys ), true, 1 );
    return record;
}

// Presence only: no context, calibration draw or engine mutation.
kit_pending_key()
{
    kit = self.pers[ "bot_ks_kit" ];
    if ( !isdefined( kit ) ) return undefined;
    return kit[ "key" ];
}

kit_set_secondary_requirement( ctx, required )
{
    ctx.secondary_required = required;
    if ( ctx.force_primary.size || ctx.force_secondary.size ) ctx.secondary_required = "";
    // Re-derive the normal pool when a transaction removes a prior requirement.
    ctx.pools[ "perk2" ] = self kit_pool( "perk2" );
    if ( ctx.secondary_required == "" ) return;
    ordinary = []; n = 0;
    for ( n = 0; n < ctx.pools[ "perk2" ].size; n++ )
        if ( ctx.pools[ "perk2" ][ n ] != "specialty_twoprimaries" ) ordinary[ ordinary.size ] = ctx.pools[ "perk2" ][ n ];
    ctx.pools[ "perk2" ] = ordinary;
}

kit_record_complete( record )
{
    if ( !isdefined( record ) || !isdefined( record.weapons ) || record.weapons.size != 2 ||
         !isdefined( record.perks ) || !isdefined( record.streaks ) || record.streaks.size != 3 ||
         !isdefined( record.deathstreak ) ) return false;
    slot = 0; att = 0; w = undefined; keys = strtok( "0,1,2,3,5,6", "," );
    for ( slot = 0; slot < 2; slot++ )
    {
        w = record.weapons[ slot ];
        if ( !isdefined( w ) || !isdefined( w.weapon ) || !isdefined( w.buff ) ||
             !isdefined( w.camo ) || !isdefined( w.reticle ) || !isdefined( w.atts ) || w.atts.size != 2 ) return false;
        for ( att = 0; att < 2; att++ ) if ( !isdefined( w.atts[ att ] ) ) return false;
    }
    for ( slot = 0; slot < keys.size; slot++ ) if ( !isdefined( record.perks[ int( keys[ slot ] ) ] ) ) return false;
    for ( slot = 0; slot < 3; slot++ ) if ( !isdefined( record.streaks[ slot ] ) ) return false;
    return true;
}

kit_saved_secondary_count( item )
{
    if ( !isdefined( self.bot_classes_built ) || !self.bot_classes_built ||
         ( isdefined( self.bot_kit_plan_failed ) && self.bot_kit_plan_failed ) ||
         !self kit_class_store_ready() ) return 0;
    count = 0; n = 0; r = undefined;
    for ( n = 0; n < 5; n++ )
    {
        r = self kit_class_read_slot( n );
        if ( kit_record_complete( r ) && r.perks[ 2 ] != "specialty_twoprimaries" && r.weapons[ 1 ].weapon == item ) count++;
    }
    return count;
}

// Forecast ONLY a currently legal custom delivery the watcher can actually
// select. An identity or a suspended AA marker is not an inventory receipt.
kit_planned_secondary()
{
    out = spawnstruct(); out.valid = false; out.weapon = ""; out.class = "";
    out.pending = false; out.suspended = false;
    if ( !isdefined( self.bot_classes_built ) || !self.bot_classes_built ||
         ( isdefined( self.bot_kit_plan_failed ) && self.bot_kit_plan_failed ) ||
         !self kit_class_store_ready() ) return out;
    ctx = self kit_context( undefined, undefined, undefined, undefined, "aa_forecast" );
    kit = self.pers[ "bot_ks_kit" ];
    out.suspended = isdefined( kit ) && ( ctx.force_primary.size > 0 || ctx.force_secondary.size > 0 );
    options = self kit_class_options(); name = ""; current = ""; requested = ""; n = 0;
    for ( n = 0; n < options.size; n++ )
    {
        name = options[ n ].name;
        if ( !issubstr( name, "custom" ) ) continue;
        if ( maps\mp\bots\_bot_utility::bot_same( name, self.class ) ) current = name;
        if ( maps\mp\bots\_bot_utility::bot_same( name, self.bot_kit_request_class ) &&
             isdefined( self.bot_kit_request_reason ) && self.bot_kit_request_reason != "" ) requested = name;
    }
    name = current;
    if ( requested != "" ) name = requested;
    if ( name == "" ) return out;
    index = maps\mp\gametypes\_class::getclassindex( name );
    if ( !isdefined( index ) ) return out;
    record = self kit_class_read_slot( index );
    if ( !kit_record_complete( record ) || !kit_record_valid( ctx, record ) ||
         record.perks[ 2 ] == "specialty_twoprimaries" ) return out;
    out.valid = true; out.weapon = record.weapons[ 1 ].weapon; out.class = name;
    out.pending = isdefined( kit ) && !out.suspended && ctx.secondary_required == "stinger" && out.weapon == "stinger";
    return out;
}

kit_secondary_destination()
{
    options = self kit_class_options(); chosen = ""; best = undefined; fit = undefined;
    tie = 0; best_tie = -1; n = 0; name = ""; current = ""; requested = "";
    for ( n = 0; n < options.size; n++ )
    {
        name = options[ n ].name;
        if ( !issubstr( name, "custom" ) ) continue;
        if ( maps\mp\bots\_bot_utility::bot_same( name, self.class ) ) current = name;
        if ( maps\mp\bots\_bot_utility::bot_same( name, self.bot_kit_request_class ) &&
             isdefined( self.bot_kit_request_reason ) && self.bot_kit_request_reason != "" ) requested = name;
        fit = self kit_class_fit( name ); tie = self kit_class_tie( name );
        if ( !isdefined( best ) || fit.score > best.score ||
             ( fit.score == best.score && ( tie > best_tie ||
               ( tie == best_tie && kit_key_less( name, chosen ) ) ) ) )
        { best = fit; best_tie = tie; chosen = name; }
    }
    if ( requested != "" ) return requested;
    if ( current != "" ) return current;
    return chosen;
}

// Only a synchronous, actual dead actor may promote this data transaction.
// No prepared document is retained on the actor or copied into a kit record.
kit_prepare_secondary( required, reason )
{
    if ( isreallyalive( self ) || !isdefined( self.bot_classes_built ) || !self.bot_classes_built ||
         !isdefined( self.bot_kit_build ) || !isdefined( self.bot_episode_connection ) ||
         !self kit_class_store_ready() ||
         ( required != "" && required != "stinger" ) ) return undefined;
    // Frozen classes (bots_loadout_roles 1): the anti-air carrier's class becomes a pick in step 3.
    if ( self is_bot() && kit_roles_on() ) return undefined;
    ctx = self kit_context( undefined, undefined, undefined, undefined, reason );
    if ( required != "" && ( ctx.force_primary.size || ctx.force_secondary.size ||
         !kit_contains( ctx.pools[ "secondary" ], required ) ) ) return undefined;
    destination = self kit_secondary_destination();
    if ( destination == "" ) return undefined;
    self kit_set_secondary_requirement( ctx, required );
    q = spawnstruct(); q.who = self; q.connection = self.bot_episode_connection;
    q.native_stamp = self.lastspawntime; q.before_build = self.bot_kit_build;
    q.pending_present = isdefined( self.pers[ "bot_ks_kit" ] ); q.before_pending = self kit_pending_key();
    if ( q.pending_present && !isdefined( q.before_pending ) ) return undefined;
    q.required = required; q.reason = reason;
    q.before_request_class = self.bot_kit_request_class; q.before_request_reason = self.bot_kit_request_reason;
    q.destination = destination; q.records = []; q.original = []; q.heads = [];
    primary_force = ctx.force_primary;
    plans = []; plan = undefined; record = undefined; primary = ""; n = 0;
    for ( n = 0; n < 5; n++ )
    {
        record = self kit_class_read_slot( n );
        if ( !kit_record_complete( record ) ) return undefined;
        if ( s4_ready() ) q.heads[ n ] = self kit_class_rev( n );
        else q.heads[ n ] = self.pers[ "bots" ][ "kit_class" ][ n ];
        q.original[ n ] = kit_copy_record( record );
        primary = record.weapons[ 0 ].weapon; ctx.primary_request = primary;
        if ( primary_force.size )
        {
            if ( !kit_contains( primary_force, primary ) ) return undefined;
            ctx.force_primary = []; ctx.force_primary[ 0 ] = primary;
        }
        else if ( !kit_contains( ctx.pools[ "primary" ], primary ) ) return undefined;
        if ( !isdefined( plans[ primary ] ) )
        {
            plan = kit_plan( ctx );
            if ( !isdefined( plan ) ) return undefined;
            plans[ primary ] = plan;
        }
        q.records[ n ] = kit_copy_record( plans[ primary ] );
        if ( q.records[ n ].weapons[ 0 ].weapon != primary ) return undefined;
        if ( required != "" && ( q.records[ n ].perks[ 2 ] == "specialty_twoprimaries" ||
             q.records[ n ].weapons[ 1 ].weapon != required ) ) return undefined;
    }
    // No cosmetic or save progress until ALL functional records exist.
    for ( n = 0; n < 5; n++ ) q.records[ n ] = kit_decorate( q.records[ n ], q.original[ n ], ctx.entity );
    return q;
}

kit_commit_secondary( q )
{
    if ( !isdefined( q ) || q.who != self || isreallyalive( self ) ||
         !isdefined( q.connection ) || !maps\mp\bots\_bot_utility::bot_same( q.connection, self.bot_episode_connection ) ||
         !maps\mp\bots\_bot_utility::bot_same( q.native_stamp, self.lastspawntime ) ||
         !maps\mp\bots\_bot_utility::bot_same( q.before_build, self.bot_kit_build ) ||
         q.pending_present != isdefined( self.pers[ "bot_ks_kit" ] ) ||
         !maps\mp\bots\_bot_utility::bot_same( q.before_pending, self kit_pending_key() ) ||
         !maps\mp\bots\_bot_utility::bot_same( q.before_request_class, self.bot_kit_request_class ) ||
         !maps\mp\bots\_bot_utility::bot_same( q.before_request_reason, self.bot_kit_request_reason ) ||
         !isdefined( q.records ) || q.records.size != 5 ) return false;
    ctx = self kit_context( undefined, undefined, undefined, undefined, q.reason );
    if ( q.required != "" && ( ctx.force_primary.size || ctx.force_secondary.size ) ) return false;
    self kit_set_secondary_requirement( ctx, q.required );
    options = self kit_class_options(); found = false; n = 0;
    for ( n = 0; n < options.size; n++ ) if ( options[ n ].name == q.destination ) found = true;
    if ( !found ) return false;
    for ( n = 0; n < 5; n++ )
    {
        head_ok = false;
        if ( s4_ready() ) head_ok = ( self kit_class_rev( n ) == q.heads[ n ] );
        else head_ok = maps\mp\bots\_bot_utility::bot_same( self.pers[ "bots" ][ "kit_class" ][ n ], q.heads[ n ] );
        if ( !head_ok || !kit_record_complete( q.records[ n ] ) ) return false;
        ctx.primary_request = q.records[ n ].weapons[ 0 ].weapon;
        if ( !kit_record_valid( ctx, q.records[ n ] ) ) return false;
        if ( q.required != "" && ( q.records[ n ].perks[ 2 ] == "specialty_twoprimaries" ||
             q.records[ n ].weapons[ 1 ].weapon != q.required ) ) return false;
    }
    for ( n = 0; n < 5; n++ ) self kit_save_class( n, q.records[ n ] );
    self.bot_kit_build++; self.bot_kit_reason = q.reason;
    self.bot_classes_built = true; self.bot_kit_plan_failed = undefined; self.bot_change_class = undefined;
    // Data request only; kit_admit_class still owns every mode/respawn gate.
    // A stock incumbent cannot consume a changed custom record by retaining it.
    if ( !maps\mp\bots\_bot_utility::bot_same( self.class, q.destination ) &&
         ( !maps\mp\bots\_bot_utility::bot_same( self.bot_kit_request_class, q.destination ) ||
           !isdefined( self.bot_kit_request_reason ) || self.bot_kit_request_reason == "" ) )
    { self.bot_kit_request_class = q.destination; self.bot_kit_request_reason = q.reason; }
    return true;
}

bot_counter_init()
{
    level.bot_counter = [];
}

team_counter_weapons()
{
    if ( !getdvarint( "bots_social" ) || !getdvarint( "bots_social_counter" ) ) return "";
    if ( !isdefined( level.bot_counter ) || !isdefined( self.team ) ) return "";
    c = level.bot_counter[ self.team ];
    if ( !isdefined( c ) ) return "";
    if ( c.lean == "range" ) return "smg,shotgun";
    if ( c.lean == "close" ) return "lmg,assault";
    return "";
}

note_counter_death( attacker, sWeapon )
{
    if ( !getdvarint( "bots_social" ) || !getdvarint( "bots_social_counter" ) ) return;
    if ( !isdefined( attacker ) || !isdefined( self.team ) ) return;
    if ( self.team != "allies" && self.team != "axis" ) return;
    if ( !isdefined( level.bot_counter ) ) level.bot_counter = [];
    if ( !isdefined( level.bot_counter[ self.team ] ) )
    {
        lean = spawnstruct();
        lean.close = 0; lean.range = 0; lean.lean = "none"; lean.last_shift = 0;
        level.bot_counter[ self.team ] = lean;
    }
    c = level.bot_counter[ self.team ];
    type = "";
    if ( isdefined( sWeapon ) && sWeapon != "" )
        type = self maps\mp\bots\_bot_personality::bot_weapon_type( getbaseweaponname( sWeapon ) );
    vote = "";
    if ( issubstr( type, "sniper" ) || issubstr( type, "lmg" ) ) vote = "range";
    else if ( issubstr( type, "shotgun" ) || issubstr( type, "smg" ) ) vote = "close";
    else
    {
        dist = distancesquared( self.origin, attacker.origin );
        if ( dist > 1200 * 1200 ) vote = "range";
        else if ( dist < 600 * 600 ) vote = "close";
    }
    if ( vote == "range" ) c.range = c.range + 1;
    else if ( vote == "close" ) c.close = c.close + 1;
    else return;
    if ( c.close > 20 || c.range > 20 )
    {
        c.close = int( c.close / 2 );
        c.range = int( c.range / 2 );
    }
    need = getdvarint( "bots_social_counter_deaths" );
    want = "none";
    if ( c.range >= c.close + need ) want = "range";
    else if ( c.close >= c.range + need ) want = "close";
    if ( want != "none" && want != c.lean && gettime() - c.last_shift >= 45000 )
    {
        c.lean = want;
        c.last_shift = gettime();
    }
}

// =============================================================================
// Dynamic class changes & anti-air sky class switching
// =============================================================================

kit_bit( cls )
{
    bit = 1; i = 0;
    for ( i = 0; i < cls; i++ ) bit *= 2;
    return bit;
}

kit_gun_can_silencer( gun )
{
    if ( !isdefined( gun ) || gun == "" || gun == "none" ) return false;
    pool = kit_attachment_pool( gun ); i = 0;
    for ( i = 0; i < pool.size; i++ )
    {
        if ( issubstr( pool[ i ], "silencer" ) ) return true;
    }
    return false;
}

// Sec 3.2: notify DLL which job classes (custom2..custom9) are really different from main.
kit_push_bag( snap )
{
    if ( !self is_bot() || !isdefined( snap ) ) return;
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
    tok = self s4_tok();
    if ( tok <= 0 ) return;
    g0 = self kit_class_read_slot( 0 );
    main_gun = snap[ "g0" ];
    if ( !isdefined( main_gun ) ) main_gun = "";
    main_type = maps\mp\bots\_bot_personality::bot_weapon_type( main_gun );
    main_sil = false;
    if ( isdefined( g0 ) && isdefined( g0.weapons[ 0 ] ) && isdefined( g0.weapons[ 0 ].atts ) )
    {
        if ( isdefined( g0.weapons[ 0 ].atts[ 0 ] ) && issubstr( g0.weapons[ 0 ].atts[ 0 ], "silencer" ) ) main_sil = true;
        if ( isdefined( g0.weapons[ 0 ].atts[ 1 ] ) && issubstr( g0.weapons[ 0 ].atts[ 1 ], "silencer" ) ) main_sil = true;
    }
    jobs = maps\mp\bots\_bot_kitjobs::kit_job( 0 ).jobs;
    diff_mask = 0; n = 0; gun = ""; gtype = "";
    for ( n = 1; n <= jobs; n++ )
    {
        if ( n == 6 ) continue;
        if ( !isdefined( snap[ "g" + n ] ) ) continue;
        if ( n == 3 )
        {
            // Sneaky keeps main gun: counts only if main gun can take a silencer and main doesn't already have one.
            if ( !main_sil && kit_gun_can_silencer( main_gun ) ) diff_mask += kit_bit( n + 1 );
            continue;
        }
        gun = snap[ "g" + n ];
        gtype = maps\mp\bots\_bot_personality::bot_weapon_type( gun );
        if ( gtype != "" && gtype != main_type ) diff_mask += kit_bit( n + 1 );
    }
    has_sky = int( isdefined( snap[ "g6" ] ) );
    arch = "rusher";
    if ( isdefined( self.pers ) && isdefined( self.pers[ "bots" ] ) && isdefined( self.pers[ "bots" ][ "personality" ] ) )
        arch = self.pers[ "bots" ][ "personality" ];
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 420 /* kit_bag_v1 */, self getentitynumber(), tok, arch, diff_mask, has_sky );
}

// Sec 3.3: classify killer's weapon into botkit::WeaponGroup (0=Other, 1=Sniper, 2=Close, 3=Lmg, 4=Explosive, 5=Aircraft).
kit_weapon_group( mod, sWeapon )
{
    if ( isdefined( sWeapon ) && maps\mp\bots\_bot_episode::brain_sky_is_air_weapon( sWeapon ) ) return 5;
    if ( isdefined( mod ) )
    {
        if ( mod == "MOD_MELEE" ) return 2;
        if ( mod == "MOD_GRENADE" || mod == "MOD_GRENADE_SPLASH" || mod == "MOD_EXPLOSIVE" ||
             mod == "MOD_PROJECTILE" || mod == "MOD_PROJECTILE_SPLASH" ) return 4;
    }
    if ( !isdefined( sWeapon ) || sWeapon == "" || sWeapon == "none" ) return 0;
    base = getbaseweaponname( sWeapon );
    wt = maps\mp\bots\_bot_personality::bot_weapon_type( base );
    if ( wt == "weapon_sniper" ) return 1;
    if ( wt == "weapon_smg" || wt == "weapon_shotgun" ) return 2;
    if ( wt == "weapon_lmg" ) return 3;
    if ( wt == "weapon_projectile" || wt == "weapon_explosive" || wt == "weapon_grenade" ) return 4;
    return 0;
}

// Sec 3.1: record enemy kill into kit_death_v1 (called from _bot_script::bot_death_note).
kit_note_death( eAttacker, sMeansOfDeath, sWeapon )
{
    if ( !self is_bot() ) return;
    if ( !kit_change_enabled() && getdvarint( "bots_class_change_debug" ) <= 0 ) return;
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
    tok = self s4_tok();
    if ( tok <= 0 ) return;
    killer_ent = -1; killer_tok = 0; killer_human = 0;
    if ( isdefined( eAttacker ) && isplayer( eAttacker ) )
    {
        killer_ent = eAttacker getentitynumber();
        killer_tok = eAttacker s4_tok();
        killer_human = int( !( eAttacker is_bot() ) );
    }
    wgrp = kit_weapon_group( sMeansOfDeath, sWeapon );
    if ( isdefined( sWeapon ) && sWeapon != "" && sWeapon != "none" )
        self.bot_kit_last_killer_gun = getbaseweaponname( sWeapon );
    // Copycat transient override (bots_living_rework=1, bots_antics_envy=1): capture exact primary + attachments + camo
    // from the killer (never killstreak/melee/launcher/alt/riotshield/infected).
    if ( isdefined( eAttacker ) && isplayer( eAttacker ) && eAttacker is_bot() )
        eAttacker kit_note_copycat_revenge( self );
    if ( getdvarint( "bots_living_rework" ) > 0 && getdvarint( "bots_antics" ) > 0 && getdvarint( "bots_antics_envy" ) > 0 &&
         isdefined( eAttacker ) && isplayer( eAttacker ) && eAttacker != self &&
         isdefined( sWeapon ) && kit_copycat_valid_primary( sWeapon ) )
    {
        if ( !isdefined( level.teambased ) || !level.teambased || !isdefined( eAttacker.team ) || eAttacker.team != self.team )
        {
            base_w = getbaseweaponname( sWeapon );
            if ( isdefined( self.bot_envy_killer ) && self.bot_envy_killer == eAttacker &&
                 isdefined( self.bot_envy_base ) && self.bot_envy_base == base_w )
            {
                self.bot_envy_deaths++;
                self.bot_envy_full_weap = sWeapon;
            }
            else
            {
                self.bot_envy_killer = eAttacker;
                self.bot_envy_base = base_w;
                self.bot_envy_full_weap = sWeapon;
                self.bot_envy_deaths = 1;
            }
        }
    }
    [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 421 /* kit_death_v1 */, self getentitynumber(), tok,
        killer_ent, killer_tok, killer_human, wgrp );
}

kit_copycat_valid_primary( sWeapon )
{
    if ( !isdefined( sWeapon ) || sWeapon == "" || sWeapon == "none" ) return false;
    if ( !issubstr( sWeapon, "iw5_" ) ) return false;
    if ( issubstr( sWeapon, "alt_" ) || issubstr( sWeapon, "riotshield" ) ||
         issubstr( sWeapon, "throwingknife" ) || issubstr( sWeapon, "killstreak" ) ) return false;
    wt = weaponclass( sWeapon );
    if ( !isdefined( wt ) ) return false;
    return ( wt == "rifle" || wt == "smg" || wt == "mg" || wt == "sniper" || wt == "spread" );
}

kit_try_copycat_envy( support, support_pts, p, is_ffa )
{
    if ( getdvarint( "bots_living_rework" ) <= 0 || getdvarint( "bots_antics" ) <= 0 || getdvarint( "bots_antics_envy" ) <= 0 )
        return false;
    if ( isdefined( self.bot_copycat_used_match ) && self.bot_copycat_used_match ) return false;
    if ( isdefined( self.bot_copycat_weap ) ) return false;
    if ( support && support_pts >= 3 ) return false;
    if ( !isdefined( self.bot_envy_full_weap ) || !isdefined( self.bot_envy_deaths ) ) return false;
    need = getdvarint( "bots_antics_envy_deaths" );
    if ( need < 1 ) need = 3;
    if ( self.bot_envy_deaths < need ) return false;
    envy_w = 0;
    if ( isdefined( p ) )
    {
        pe = maps\mp\bots\_bot_personality::BotPF( p, "envy" );
        if ( isdefined( pe ) ) envy_w = int( pe );
    }
    if ( envy_w < 40 ) return false;
    now = gettime();
    cd_ms = is_ffa ? 45000 : 90000;
    if ( !isdefined( level.bot_copycat_team_cd ) ) level.bot_copycat_team_cd = [];
    tkey = is_ffa ? "ffa" : ( isdefined( self.team ) ? self.team : "all" );
    if ( isdefined( level.bot_copycat_team_cd[ tkey ] ) && ( now - level.bot_copycat_team_cd[ tkey ] ) < cd_ms )
        return false;
    if ( randomint( 100 ) >= int( envy_w * 0.55 ) ) return false;
    self.bot_copycat_weap = self.bot_envy_full_weap;
    self.bot_copycat_base = self.bot_envy_base;
    self.bot_copycat_killer = self.bot_envy_killer;
    self.bot_copycat_lives = 2;
    self.bot_copycat_announced = false;
    self.bot_copycat_used_match = true;
    self.bot_envy_deaths = 0;
    level.bot_copycat_team_cd[ tkey ] = now;
    return true;
}

kit_note_copycat_revenge( victim )
{
    if ( !isdefined( self.bot_copycat_weap ) || !isdefined( self.bot_copycat_killer ) ) return;
    if ( isdefined( victim ) && victim == self.bot_copycat_killer )
    {
        self.bot_copycat_weap = undefined;
        self.bot_copycat_base = undefined;
        self.bot_copycat_killer = undefined;
        self.bot_copycat_lives = 0;
    }
}

kit_has_test_force()
{
    return getdvar( "bots_loadout_force_primary" ) != "" || getdvar( "bots_loadout_force_secondary" ) != "" ||
           getdvar( "bots_loadout_force_tactical" ) != "" || getdvar( "bots_loadout_force_lethal" ) != "";
}

kit_class_num( cls_name )
{
    if ( !isdefined( cls_name ) || cls_name == "" ) return 1;
    idx = maps\mp\gametypes\_class::getclassindex( cls_name );
    if ( !isdefined( idx ) ) return 1;
    return idx + 1;
}

kit_player_by_ent( ent_num )
{
    if ( !isdefined( ent_num ) || ent_num < 0 || !isdefined( level.players ) ) return undefined;
    i = 0; p = undefined;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( isdefined( p ) && p getentitynumber() == ent_num ) return p;
    }
    return undefined;
}

kit_team_count( team )
{
    if ( !isdefined( level.players ) ) return 1;
    if ( !isdefined( level.teambased ) || !level.teambased ) return 1;
    n = 0; i = 0; p = undefined;
    for ( i = 0; i < level.players.size; i++ )
    {
        p = level.players[ i ];
        if ( isdefined( p ) && isdefined( p.team ) && p.team == team ) n++;
    }
    if ( n < 1 ) n = 1;
    return n;
}

// Sec 3.4 & 8.2: request and admit immediately with ZERO wait; stock _menus.gsc::onmenuresponse()
// applies self.class asynchronously on the same frame, so check kit_admit_class()'s admission
// (bot_change_class restored + bot_kit_chosen == target). On any non-delivery, IMMEDIATELY clear
// request AND restore self.bot_change_class = true so the 0.25 s watcher never delivers outside killcam.
kit_try_immediate_class( cls, reason )
{
    target = "custom" + cls;
    if ( !self kit_request_class( target, reason ) ) return false;
    self kit_admit_class();
    if ( isdefined( self.bot_change_class ) && maps\mp\bots\_bot_utility::bot_same( self.bot_kit_chosen, target ) )
        return true;
    self.bot_kit_request_class = undefined;
    self.bot_kit_request_reason = undefined;
    self.bot_change_class = true;
    return false;
}

// Sec 3.4 & 8.2: called once per death (0.1 s into killcam, or future respawn timer when killcams off).
kit_ask_on_death( via )
{
    if ( !self is_bot() ) return;
    if ( ( isdefined( self.class ) && self.class == "gamemode" ) ||
         ( isdefined( self.pers ) && isdefined( self.pers[ "class" ] ) && self.pers[ "class" ] == "gamemode" ) ||
         ( isdefined( level.gametype ) && level.gametype == "infect" ) ) return;
    if ( !kit_change_enabled() && getdvarint( "bots_class_change_debug" ) <= 0 ) return;
    if ( !isdefined( game[ "state" ] ) || game[ "state" ] != "playing" ) return;
    if ( ( isdefined( level.gameended ) && level.gameended ) ||
         ( isdefined( level.showingfinalkillcam ) && level.showingfinalkillcam ) ) return;
    if ( isdefined( level.hostmigrationtimer ) ) return;
    if ( ( isdefined( self.fauxdead ) && self.fauxdead ) || self maps\mp\_utility::isusingremote() ) return;
    if ( isdefined( self.sessionstate ) && self.sessionstate == "playing" ) return;
    if ( !isdefined( self.deathtime ) ) return;
    if ( isdefined( self.bot_kit_asked_death ) && self.bot_kit_asked_death == self.deathtime ) return;
    self.bot_kit_asked_death = self.deathtime;

    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
    tok = self s4_tok();
    if ( tok <= 0 ) return;

    held = kit_class_num( self.class );
    support = int( isdefined( self.streaktype ) && self.streaktype == "support" );
    support_pts = 0;
    if ( isdefined( self.adrenaline ) ) support_pts = int( self.adrenaline );
    snap = self kit_snap_read();
    may_choose = int( allowclasschoice() && !kit_has_test_force() && isdefined( snap ) );
    has_sky = int( isdefined( snap ) && isdefined( snap[ "g6" ] ) );
    one_life = int( maps\mp\_utility::getgametypenumlives() > 0 );
    p = self maps\mp\bots\_bot_personality::BotPersonality();
    adapts = 0; likes_lmg = 0;
    if ( isdefined( p ) )
    {
        pad = maps\mp\bots\_bot_personality::BotPF( p, "adapts" );
        if ( isdefined( pad ) ) adapts = int( pad );
        pw = maps\mp\bots\_bot_personality::BotPF( p, "weapons" );
        if ( isdefined( pw ) && issubstr( pw, "lmg" ) ) likes_lmg = 1;
    }
    is_ffa = int( !isdefined( level.teambased ) || !level.teambased );
    side = maps\mp\bots\_bot_modes::modes_team_id( self.team );
    team_sz = kit_team_count( self.team );

    ans = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 423 /* kit_ask_v1 */, self getentitynumber(), tok,
        held, support, support_pts, may_choose, has_sky, one_life, adapts, likes_lmg, side, team_sz, is_ffa );
    if ( !isdefined( ans ) || !isarray( ans ) || ans.size < 8 ) return;

    want_cls = ans[ 0 ];
    why = ans[ 1 ];
    delivered = 0;
    if ( want_cls >= 1 )
    {
        why_str = "kit_change";
        if ( why == 2 ) why_str = "sky_job";
        else if ( why == 4 ) why_str = "sky_back";
        else if ( why == 5 ) why_str = "switched_off";
        else if ( why == 7 ) why_str = "fav_failed";
        else if ( why == 8 ) why_str = "fav_settled";
        else if ( why == 9 ) why_str = "reason_player";
        else if ( why == 10 ) why_str = "reason_weapon";
        if ( self kit_try_immediate_class( want_cls, why_str ) )
            delivered = 1;
        else
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 422 /* kit_refused_v1 */, self getentitynumber(), tok );
    }
    else if ( may_choose )
    {
        // Evaluated strictly below Sky Rules 2-3 and Tactical Counter-Class Rule 5!
        self kit_try_copycat_envy( support, support_pts, p, is_ffa );
    }

    if ( getdvarint( "bots_class_change_debug" ) > 0 )
    {
        f = [];
        f[ f.size ] = "e " + self getentitynumber() + " t " + gettime() + " via " + via + " held " + held;
        f[ f.size ] = " ask " + want_cls + " why " + why + " ac " + ans[ 2 ] + " ckind " + ans[ 3 ];
        f[ f.size ] = " subj " + ans[ 4 ] + " wgrp " + ans[ 5 ] + " sh_cls " + ans[ 6 ] + " sh_blk " + ans[ 7 ];
        f[ f.size ] = " ok " + delivered;
        BotPrintFields( "kitask", f );
    }
}

// Sec 3.1 & 3.6: once per life, report actual spawned class to DLL (only this confirms change, grudge & chat).
kit_on_spawned()
{
    if ( !self is_bot() ) return;
    if ( !kit_change_enabled() && getdvarint( "bots_class_change_debug" ) <= 0 ) return;
    if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
    tok = self s4_tok();
    if ( tok <= 0 ) return;

    held = kit_class_num( self.class );
    is_ffa = int( !isdefined( level.teambased ) || !level.teambased );
    side = maps\mp\bots\_bot_modes::modes_team_id( self.team );
    res = [[ level.bot_builtins[ "botnav_op_v2" ] ]]( 424 /* kit_spawned_v1 */, self getentitynumber(), tok, side, is_ffa, held );
    if ( !isdefined( res ) || !isarray( res ) || res.size < 6 ) return;

    chat = res[ 3 ];
    subj_ent = res[ 4 ];
    if ( chat == 1 )
    {
        subj = kit_player_by_ent( subj_ent );
        if ( isdefined( subj ) ) self maps\mp\bots\_bot_banter::banter_event( "counter", "player", subj );
    }
    else if ( chat == 2 )
        self maps\mp\bots\_bot_banter::banter_event( "counter", "close" );
    else if ( chat == 3 )
        self maps\mp\bots\_bot_banter::banter_event( "counter", "range" );
    else if ( chat == 4 && isdefined( self.bot_kit_last_killer_gun ) && self.bot_kit_last_killer_gun != "" )
        self maps\mp\bots\_bot_banter::banter_event( "envy", "start", self.bot_kit_last_killer_gun );
    else if ( chat == 5 )
        self maps\mp\bots\_bot_banter::banter_event( "counter", "sky" );

    // Copycat banter + 2-life automatic expiry back to normal role class
    if ( isdefined( self.bot_copycat_weap ) && getdvarint( "bots_living_rework" ) > 0 )
    {
        if ( !( isdefined( self.bot_copycat_announced ) && self.bot_copycat_announced ) &&
             isdefined( self.bot_copycat_base ) && self.bot_copycat_base != "" )
        {
            self.bot_copycat_announced = true;
            self maps\mp\bots\_bot_banter::banter_event( "envy", "start", self.bot_copycat_base );
        }
        if ( !isdefined( self.bot_copycat_lives ) ) self.bot_copycat_lives = 1;
        self.bot_copycat_lives--;
        if ( self.bot_copycat_lives <= 0 )
        {
            self.bot_copycat_weap = undefined;
            self.bot_copycat_base = undefined;
            self.bot_copycat_killer = undefined;
        }
    }

    if ( getdvarint( "bots_class_change_debug" ) > 0 )
    {
        has_lmg = 0; prims = self getweaponslistprimaries(); i = 0; w = "";
        for ( i = 0; i < prims.size; i++ )
        {
            w = prims[ i ];
            if ( maps\mp\bots\_bot_episode::brain_gun_class( w ) != "weapon_projectile" && weaponclipsize( w ) >= 75 )
            {
                has_lmg = 1;
                break;
            }
        }
        has_be = int( self maps\mp\_utility::_hasperk( "specialty_blindeye" ) && !( isdefined( self.spawnperk ) && self.spawnperk ) );
        has_stg = int( self getammocount( "stinger_mp" ) > 0 );
        f = [];
        f[ f.size ] = "e " + self getentitynumber() + " t " + gettime() + " held " + held;
        f[ f.size ] = " chg " + res[ 0 ] + " sky " + res[ 1 ] + " rsn " + res[ 2 ];
        f[ f.size ] = " chat " + chat + " subj " + subj_ent + " grd " + res[ 5 ];
        f[ f.size ] = " lmg " + has_lmg + " be " + has_be + " stg " + has_stg;
        BotPrintFields( "kitheld", f );
    }
}
