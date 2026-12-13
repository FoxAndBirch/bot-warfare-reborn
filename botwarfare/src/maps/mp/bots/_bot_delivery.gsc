// Prepared ordinary kits after observed native completion; stock owns class/life/earned bookkeeping.
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\gametypes\_hud_util;
#include maps\mp\bots\_bot_utility;

delivery_value( value, fallback )
{
    if ( !isdefined( value ) || value == "" ) return fallback;
    return value;
}

delivery_weapon( name )
{
    weapon = spawnstruct();
    weapon.weapon = name;
    weapon.atts = []; weapon.atts[ 0 ] = "none"; weapon.atts[ 1 ] = "none";
    weapon.buff = "specialty_null"; weapon.camo = "none"; weapon.reticle = "none";
    return weapon;
}

delivery_empty()
{
    record = spawnstruct();
    record.weapons = []; record.weapons[ 0 ] = delivery_weapon( "none" ); record.weapons[ 1 ] = delivery_weapon( "none" );
    record.perks = [];
    for ( slot = 0; slot < 6; slot++ ) record.perks[ slot ] = "specialty_null";
    record.perks[ 5 ] = "streaktype_assault"; record.perks[ 6 ] = "none";
    record.deathstreak = "specialty_null"; record.streaks = [];
    record.source = "table"; record.index = 10; record.juggernaut = false;
    record.restricted = false; record.dry = false; record.restoreHealth = false;
    record.explicitStreaks = false;
    return record;
}

delivery_table( index )
{
    record = delivery_empty(); record.index = index;
    for ( slot = 0; slot < 2; slot++ )
    {
        w = record.weapons[ slot ];
        w.weapon = maps\mp\gametypes\_class::table_getweapon( level.classtablename, index, slot );
        for ( att = 0; att < 2; att++ ) w.atts[ att ] = maps\mp\gametypes\_class::table_getweaponattachment( level.classtablename, index, slot, att );
        w.buff = maps\mp\gametypes\_class::table_getweaponbuff( level.classtablename, index, slot );
        w.camo = maps\mp\gametypes\_class::table_getweaponcamo( level.classtablename, index, slot );
        w.reticle = maps\mp\gametypes\_class::table_getweaponreticle( level.classtablename, index, slot );
    }
    record.perks[ 0 ] = maps\mp\gametypes\_class::table_getequipment( level.classtablename, index, 0 );
    indices = strtok( "1,2,3,5", "," );
    for ( n = 0; n < indices.size; n++ )
    {
        slot = int( indices[ n ] );
        record.perks[ slot ] = maps\mp\gametypes\_class::table_getperk( level.classtablename, index, slot );
    }
    record.perks[ 6 ] = maps\mp\gametypes\_class::table_getoffhand( level.classtablename, index );
    record.deathstreak = maps\mp\gametypes\_class::table_getdeathstreak( level.classtablename, index );
    return record;
}

delivery_recipe( team, index )
{
    record = delivery_empty(); record.source = "recipe"; record.restricted = true; record.index = index;
    for ( slot = 0; slot < 2; slot++ )
    {
        w = record.weapons[ slot ];
        w.weapon = getmatchrulesdata( "defaultClasses", team, index, "class", "weaponSetups", slot, "weapon" );
        for ( att = 0; att < 2; att++ ) w.atts[ att ] = getmatchrulesdata( "defaultClasses", team, index, "class", "weaponSetups", slot, "attachment", att );
        w.buff = getmatchrulesdata( "defaultClasses", team, index, "class", "weaponSetups", slot, "buff" );
        w.camo = getmatchrulesdata( "defaultClasses", team, index, "class", "weaponSetups", slot, "camo" );
        w.reticle = getmatchrulesdata( "defaultClasses", team, index, "class", "weaponSetups", slot, "reticle" );
    }
    indices = strtok( "0,1,2,3,5,6", "," );
    for ( n = 0; n < indices.size; n++ )
    {
        slot = int( indices[ n ] );
        record.perks[ slot ] = getmatchrulesdata( "defaultClasses", team, index, "class", "perks", slot );
    }
    record.deathstreak = getmatchrulesdata( "defaultClasses", team, index, "class", "deathstreak" );
    record.juggernaut = getmatchrulesdata( "defaultClasses", team, index, "juggernaut" );
    record.explicitStreaks = true;
    for ( n = 0; n < 3; n++ )
    {
        record.streaks[ n ] = "none";
        if ( record.perks[ 5 ] != "specialty_null" )
            record.streaks[ n ] = maps\mp\gametypes\_class::recipe_getkillstreak( team, index, record.perks[ 5 ], n );
    }
    return record;
}









delivery_normalize( record )
{
    for ( slot = 0; slot < 2; slot++ )
    {
        w = record.weapons[ slot ];
        w.weapon = delivery_value( w.weapon, "none" ); w.buff = delivery_value( w.buff, "specialty_null" );
        w.camo = delivery_value( w.camo, "none" ); w.reticle = delivery_value( w.reticle, "none" );
        for ( att = 0; att < 2; att++ ) w.atts[ att ] = delivery_value( w.atts[ att ], "none" );
    }
    for ( slot = 0; slot < 4; slot++ ) record.perks[ slot ] = delivery_value( record.perks[ slot ], "specialty_null" );
    record.perks[ 5 ] = delivery_value( record.perks[ 5 ], "streaktype_assault" );
    record.perks[ 6 ] = delivery_value( record.perks[ 6 ], "none" );
    if ( record.perks[ 6 ] == "specialty_null" ) record.perks[ 6 ] = "none";
    record.deathstreak = delivery_value( record.deathstreak, "specialty_null" );
    record.juggernaut = isdefined( record.juggernaut ) && record.juggernaut;
    if ( record.source != "recipe" && record.source != "gamemode" ) return record;
    primary = record.weapons[ 0 ].weapon;
    if ( primary == "throwingknife" || primary == "none" )
    {
        if ( record.weapons[ 1 ].weapon != "none" )
        {
            record.weapons[ 0 ] = record.weapons[ 1 ]; record.weapons[ 1 ] = delivery_weapon( "none" );
        }
        else
        {
            record.weapons[ 0 ] = delivery_weapon( "iw5_usp45" ); record.weapons[ 0 ].atts[ 0 ] = "tactical"; record.dry = true;
        }
    }
    if ( record.weapons[ 1 ].weapon != "none" && !maps\mp\gametypes\_class::isvalidsecondary( record.weapons[ 1 ].weapon, record.perks[ 2 ], record.perks[ 3 ], 0 ) )
        record.weapons[ 1 ] = delivery_weapon( maps\mp\gametypes\_class::table_getweapon( level.classtablename, 10, 1 ) );
    return record;
}

delivery_rules()
{
    rules = spawnstruct();
    rules.deathstreaks = getdvarint( "bots_loadout_deathstreaks" );
    rules.launchers = getdvarint( "bots_loadout_offensive_launchers" );
    rules.tubes = getdvarint( "bots_loadout_weapon_tubes" );
    rules.mines = getdvarint( "bots_loadout_mines" );
    rules.stealth = getdvarint( "bots_loadout_stealth_perks" );
    rules.packages = getdvarint( "bots_loadout_alt_streaks" );
    rules.shields = getdvarint( "bots_loadout_riot_shields" );
    rules.perks = getdvarint( "scr_game_perks" );
    return rules;
}

delivery_is_cheese_deathstreak( perk )
{
    return isdefined( perk ) &&
        ( perk == "specialty_finalstand" || perk == "specialty_grenadepulldeath" || perk == "specialty_c4death" );
}

delivery_gates( record, rules, fallback, ordinary )
{
    if ( !rules.deathstreaks ) record.deathstreak = "specialty_null";
    else if ( rules.deathstreaks == 2 && delivery_is_cheese_deathstreak( record.deathstreak ) )
        record.deathstreak = "specialty_null";
    secondary = record.weapons[ 1 ].weapon;
    if ( !rules.launchers && ( secondary == "iw5_smaw" || secondary == "rpg" || secondary == "m320" || secondary == "xm25" || secondary == "javelin" ) )
        record.weapons[ 1 ] = fallback.weapons[ 1 ];
    if ( !rules.mines && isdefined( ordinary ) && ordinary && !record.restricted &&
         ( record.perks[ 0 ] == "claymore_mp" || record.perks[ 0 ] == "bouncingbetty_mp" || record.perks[ 0 ] == "c4_mp" ) )
        record.perks[ 0 ] = "frag_grenade_mp";
    if ( !rules.tubes )
    {
        for ( att = 0; att < 2; att++ )
        {
            value = record.weapons[ 0 ].atts[ att ];
            if ( value == "gl" || value == "gp25" || value == "m320" ) record.weapons[ 0 ].atts[ att ] = "none";
        }
    }
    if ( !rules.stealth )
    {
        blocked = strtok( "specialty_blindeye,specialty_coldblooded,specialty_quieter", "," );
        for ( slot = 1; slot < 4; slot++ )
        {
            if ( record.perks[ slot ] == blocked[ slot - 1 ] ) record.perks[ slot ] = "specialty_null";
        }
    }
    if ( !rules.packages && ( record.perks[ 5 ] == "streaktype_support" || record.perks[ 5 ] == "streaktype_specialist" ) )
    {
        record.perks[ 5 ] = "streaktype_assault";
        for ( n = 0; n < 3; n++ ) record.streaks[ n ] = maps\mp\gametypes\_class::table_getkillstreak( level.classtablename, 0, n + 1 );
    }
    if ( !rules.shields )
    {
        for ( slot = 0; slot < 2; slot++ )
        {
            if ( record.weapons[ slot ].weapon == "riotshield" ) record.weapons[ slot ].weapon = "iw5_m4";
        }
    }
    return record;
}

delivery_validate_weapon( record, slot, fallback )
{
    w = record.weapons[ slot ]; f = fallback.weapons[ slot ];
    if ( slot == 0 && !maps\mp\gametypes\_class::isvalidprimary( w.weapon ) ) w.weapon = f.weapon;
    if ( slot == 1 && !maps\mp\gametypes\_class::isvalidsecondary( w.weapon, record.perks[ 2 ] ) )
    {
        w = delivery_weapon( f.weapon ); record.weapons[ slot ] = w;
    }
    for ( att = 0; att < 2; att++ )
    {
        if ( !maps\mp\gametypes\_class::isvalidattachment( w.atts[ att ] ) ) w.atts[ att ] = f.atts[ att ];
    }
    two = record.perks[ 2 ] == "specialty_twoprimaries";
    if ( ( slot == 0 || two ) && !maps\mp\gametypes\_class::isvalidweaponbuff( w.buff, w.weapon ) ) w.buff = f.buff;
    if ( !maps\mp\gametypes\_class::isvalidcamo( w.camo ) ) w.camo = f.camo;
    if ( !maps\mp\gametypes\_class::isvalidreticle( w.reticle ) ) w.reticle = f.reticle;
    if ( slot == 1 && !two ) w.buff = "specialty_null";
    if ( w.buff != "specialty_bling" || ( slot == 1 && !two ) ) w.atts[ 1 ] = "none";
}

delivery_validate( record, fallback )
{
    if ( record.restricted ) return record;
    for ( slot = 0; slot < 2; slot++ ) delivery_validate_weapon( record, slot, fallback );
    if ( !maps\mp\gametypes\_class::isvalidequipment( record.perks[ 0 ] ) ) record.perks[ 0 ] = fallback.perks[ 0 ];
    if ( !maps\mp\gametypes\_class::isvalidperk1( record.perks[ 1 ] ) ) record.perks[ 1 ] = fallback.perks[ 1 ];
    if ( !maps\mp\gametypes\_class::isvalidperk2( record.perks[ 2 ] ) ) record.perks[ 2 ] = fallback.perks[ 2 ];
    if ( !maps\mp\gametypes\_class::isvalidperk3( record.perks[ 3 ] ) ) record.perks[ 3 ] = fallback.perks[ 3 ];
    if ( !maps\mp\gametypes\_class::isvaliddeathstreak( record.deathstreak ) ) record.deathstreak = fallback.deathstreak;
    if ( !maps\mp\gametypes\_class::isvalidoffhand( record.perks[ 6 ] ) ) record.perks[ 6 ] = fallback.perks[ 6 ];
    return record;
}

// Every perk a bot carries comes with its Pro upgrade; no per-perk unlock progression is modelled.
delivery_perk_upgrade( perk )
{
    return delivery_value( tablelookup( "mp/perktable.csv", 1, perk, 8 ), "specialty_null" );
}

delivery_perks( equipment, first, second, third, primaryBuff, secondaryBuff )
{
    assists = self.pers[ "assistsToKill" ]; extra = self _hasperk( "specialty_extraammo" );
    ordinary = second != "specialty_twoprimaries";
    if ( ordinary ) secondaryBuff = "specialty_null";
    changed = !maps\mp\bots\_bot_utility::bot_same( self.loadoutperkequipment, equipment ) ||
        !maps\mp\bots\_bot_utility::bot_same( self.loadoutperk1, first ) ||
        !maps\mp\bots\_bot_utility::bot_same( self.loadoutperk2, second ) ||
        !maps\mp\bots\_bot_utility::bot_same( self.loadoutperk3, third ) ||
        !maps\mp\bots\_bot_utility::bot_same( self.loadoutprimarybuff, primaryBuff ) ||
        ( !ordinary && !maps\mp\bots\_bot_utility::bot_same( self.loadoutsecondarybuff, secondaryBuff ) );
    // Stock leaves the former Overkill buff behind on an ordinary secondary.
    if ( ordinary || changed ) self.loadoutsecondarybuff = "specialty_null";
    if ( changed )
    {
        // Stock _class.gsc:836 resets primary offhand class to "other" before
        // loadoutallperks() because giveperk() only sets "frag"/"throwingknife"
        // and leaves "other" (claymore/betty/semtex/c4) untouched.
        self setoffhandprimaryclass( "other" );
        self maps\mp\gametypes\_class::loadoutallperks( equipment, first, second, third, primaryBuff, secondaryBuff );
    }
    self delivery_pro();
    // Stock's reset occurs before a locked Pro can add specialty_assists.
    if ( self _hasperk( "specialty_assists" ) && isdefined( assists ) ) self.pers[ "assistsToKill" ] = assists;
    return !extra && self _hasperk( "specialty_extraammo" );
}

delivery_streaks( record )
{
    package = record.perks[ 5 ]; bank = 0;
    if ( package == "streaktype_support" ) bank = 2;
    if ( package == "streaktype_specialist" ) bank = 1;
    if ( record.source == "table" )
        for ( n = 0; n < 3; n++ ) record.streaks[ n ] = maps\mp\gametypes\_class::table_getkillstreak( level.classtablename, bank, n + 1 );
    valid = true;
    for ( n = 0; n < 3; n++ )
    {
        record.streaks[ n ] = delivery_value( record.streaks[ n ], "none" );
        if ( !maps\mp\gametypes\_class::isvalidkillstreak( record.streaks[ n ] ) ) valid = false;
    }
    if ( !valid )
    {
        record.perks[ 5 ] = "streaktype_assault";
        for ( n = 0; n < 3; n++ ) record.streaks[ n ] = maps\mp\gametypes\_class::table_getkillstreak( level.classtablename, 0, n + 1 );
    }
    if ( !level.killstreakrewards )
        for ( n = 0; n < 3; n++ ) record.streaks[ n ] = "none";
    return record;
}



delivery_deathstreak( record )
{
    if ( self _hasperk( record.deathstreak ) ) return;
    if ( !isdefined( self.pers[ "cur_death_streak" ] ) || self.pers[ "cur_death_streak" ] <= 0 || record.deathstreak == "specialty_null" ) return;
    needed = int( tablelookup( "mp/perkTable.csv", 1, record.deathstreak, 6 ) );
    for ( slot = 1; slot < 4; slot++ )
    {
        if ( self delivery_perk_upgrade( record.perks[ slot ] ) == "specialty_rollover" ) { needed--; break; }
    }
    if ( self.pers[ "cur_death_streak" ] < needed ) return;
    if ( ( record.deathstreak == "specialty_carepackage" || record.deathstreak == "specialty_uav" ) && self.pers[ "cur_death_streak" ] > needed ) return;
    self thread giveperk( record.deathstreak, true );
    self thread maps\mp\gametypes\_hud_message::splashnotify( record.deathstreak );
}

delivery_stat_name( name )
{
    tokens = strtok( name, "_" );
    if ( tokens[ 0 ] == "iw5" ) return "iw5_" + tokens[ 1 ];
    if ( tokens[ 0 ] == "alt" ) return tokens[ 1 ] + "_" + tokens[ 2 ];
    return tokens[ 0 ];
}

delivery_grant_weapon( name )
{
    if ( name == "none" ) return;
    self _giveweapon( name );
    key = delivery_stat_name( name );
    rank = self maps\mp\gametypes\_rank::getweaponrank( key );
    if ( rank != self getplayerdata( "weaponRank", key ) ) self setplayerdata( "weaponRank", key, rank );
}

delivery_weapon_names( record )
{
    names = [];
    for ( slot = 0; slot < 2; slot++ )
    {
        w = record.weapons[ slot ];
        if ( !isdefined( w.camoIndex ) )
        {
            w.camoIndex = 0; w.reticleIndex = 0;
            if ( issubstr( w.weapon, "iw5" ) )
            {
                w.camoIndex = int( tablelookup( "mp/camoTable.csv", 1, w.camo, 0 ) );
                w.reticleIndex = int( tablelookup( "mp/reticleTable.csv", 1, w.reticle, 0 ) );
            }
        }
        names[ slot ] = "none";
        if ( w.weapon == "none" ) continue;
        if ( isdefined( w.native_name ) && isdefined( w.native_key ) && w.native_key == delivery_weapon_key( w ) ) names[ slot ] = w.native_name;
        else names[ slot ] = maps\mp\gametypes\_class::buildweaponname( w.weapon, w.atts[ 0 ], w.atts[ 1 ], w.camoIndex, w.reticleIndex );
    }
    // Copycat transient primary override (bots_living_rework=1, bots_antics_envy=1).
    // Never mutates frozen custom1..custom13 role classes or kit_class_preview determinism!
    if ( isdefined( self.bot_copycat_weap ) && self.bot_copycat_weap != "" && getdvarint( "bots_living_rework" ) > 0 )
        names[ 0 ] = self.bot_copycat_weap;
    return names;
}

delivery_offhand_class( item )
{
    if ( item == "none" ) return "none";
    if ( item == "smoke_grenade_mp" || item == "concussion_grenade_mp" ) return "smoke";
    return "flash";
}

delivery_offhand_kind( item )
{
    if ( item == "none" ) return "none";
    if ( item == "trophy_mp" || item == "specialty_portable_radar" || item == "specialty_scrambler" || item == "specialty_tacticalinsertion" ) return "perk";
    return "weapon";
}

delivery_offhand_count( item )
{
    if ( item == "flash_grenade_mp" || item == "concussion_grenade_mp" ) return 2;
    return 1;
}

delivery_offhand( item )
{
    self setoffhandsecondaryclass( delivery_offhand_class( item ) );
    kind = delivery_offhand_kind( item );
    if ( kind == "perk" ) self giveperk( item, false );
    if ( kind == "weapon" )
    {
        self giveweapon( item );
        self setweaponammoclip( item, delivery_offhand_count( item ) );
    }
}

delivery_model_key( type, ghillie )
{
    if ( type == "weapon_sniper" && ghillie ) return "GHILLIE";
    types = strtok( "weapon_smg,weapon_assault,weapon_sniper,weapon_lmg,weapon_riot,weapon_shotgun", "," );
    keys = strtok( "SMG,ASSAULT,SNIPER,LMG,RIOT,SHOTGUN", "," );
    for ( n = 0; n < types.size; n++ ) { if ( type == types[ n ] ) return keys[ n ]; }
    return "ASSAULT";
}

delivery_model( weapon, secondary )
{
    // Native completion has already attached its character parts. Replacing
    // that cosmetic model must not append another copy of the same head/gear.
    // Shield tracking is separate; do not reset its flags or start new jobs.
    self detachall();
    team = self.team; models = game[ team + "_model" ];
    if ( isdefined( models[ weapon ] ) ) { [[ models[ weapon ] ]](); return; }
    ghillie = level.environment != "" && game[ team ] != "opforce_africa" &&
        isdefined( self.pers[ "bots" ][ "unlocks" ][ "ghillie" ] ) && self.pers[ "bots" ][ "unlocks" ][ "ghillie" ];
    key = delivery_model_key( tablelookup( "mp/statstable.csv", 4, weapon, 2 ), ghillie );
    if ( isdefined( models[ key ] ) ) [[ models[ key ] ]]();
    if ( isjuggernaut() && isdefined( models[ "JUGGERNAUT" ] ) ) [[ models[ "JUGGERNAUT" ] ]]();
}





// The items a record names, in a fixed order: the two guns, their four attachments, their two camos, the
// equipment, the three perks, the deathstreak and the tactical (delivery_open_line's sub count compares them).
delivery_open_names( record )
{
    n = [];
    for ( slot = 0; slot < 2; slot++ )
    {
        n[ n.size ] = record.weapons[ slot ].weapon;
        n[ n.size ] = record.weapons[ slot ].atts[ 0 ]; n[ n.size ] = record.weapons[ slot ].atts[ 1 ];
        n[ n.size ] = record.weapons[ slot ].camo;
    }
    for ( slot = 0; slot < 4; slot++ ) n[ n.size ] = record.perks[ slot ];
    n[ n.size ] = record.deathstreak; n[ n.size ] = record.perks[ 6 ];
    return n;
}

delivery_open_none( item )
{
    return !isdefined( item ) || item == "" || item == "none" || item == "specialty_null";
}

/* kitopen (bots_loadout_debug): one line per delivery. Every item is unlocked for bots regardless of rank,
   so delivery grants what the bot chose even though stock's ranked spawn swaps locked items for
   class 10's: per kind, how many items it DELIVERED that this bot has not unlocked (gun, att, camo, eq the lethal,
   tac the tactical, perk the three, ds the deathstreak, ks the three streaks), pro the Pro upgrades it gave, and
   sub how many of the class's items the delivery's own validation replaced (the record before and after). With
   rank and prestige, which are only for show now. */
delivery_open_line( class, record, before )
{
    gun = 0; att = 0; camo = 0; eq = 0; tac = 0; perk = 0; ds = 0; ks = 0; pro = 0; sub = 0; w = undefined; item = "";
    i = 0; slot = 0; a = 0; // before the loops: a continue below their block skips the removal (NOTES, localbalance)
    after = delivery_open_names( record );
    for ( i = 0; i < after.size; i++ )
    {
        if ( !maps\mp\bots\_bot_utility::bot_same( before[ i ], after[ i ] ) ) sub++;
    }
    for ( slot = 0; slot < 2; slot++ )
    {
        w = record.weapons[ slot ];
        if ( delivery_open_none( w.weapon ) ) continue;
        if ( !self isitemunlocked( w.weapon ) ) gun++;
        for ( a = 0; a < 2; a++ )
        {
            if ( !delivery_open_none( w.atts[ a ] ) && !self maps\mp\gametypes\_class::isattachmentunlocked( w.weapon, w.atts[ a ] ) ) att++;
        }
        if ( !delivery_open_none( w.camo ) && !self maps\mp\gametypes\_class::iscamounlocked( w.weapon, w.camo ) ) camo++;
    }
    if ( !delivery_open_none( record.perks[ 0 ] ) && !self isitemunlocked( record.perks[ 0 ] ) ) eq++;
    if ( !delivery_open_none( record.perks[ 6 ] ) && !self isitemunlocked( record.perks[ 6 ] ) ) tac++;
    for ( slot = 1; slot < 4; slot++ )
    {
        item = record.perks[ slot ];
        if ( delivery_open_none( item ) ) continue;
        if ( !self isitemunlocked( item ) ) perk++;
        if ( !delivery_open_none( self delivery_perk_upgrade( item ) ) ) pro++;
    }
    if ( !delivery_open_none( record.deathstreak ) && !self isitemunlocked( record.deathstreak ) ) ds++;
    if ( isdefined( record.streaks ) )
    {
        for ( slot = 0; slot < record.streaks.size; slot++ )
        {
            if ( !delivery_open_none( record.streaks[ slot ] ) && !self isitemunlocked( record.streaks[ slot ] ) ) ks++;
        }
    }
    f = [];
    f[ f.size ] = maps\mp\bots\_bot_utility::bot_str( self.name );
    f[ f.size ] = " e " + self getentitynumber() + " t " + gettime() + " cls " + class + " src " + record.source;
    f[ f.size ] = " rank " + self maps\mp\bots\_bot_loadout::kit_rank() + " pres " + self getplayerdata( "prestige" );
    f[ f.size ] = " gun " + gun + " att " + att + " camo " + camo + " eq " + eq + " tac " + tac;
    f[ f.size ] = " perk " + perk + " ds " + ds + " ks " + ks + " pro " + pro + " sub " + sub;
    reason = "external"; previous = "undef"; requested = "none"; chosen = class; build = 0;
    if ( isdefined( self.bot_kit_build ) ) build = self.bot_kit_build;
    if ( maps\mp\bots\_bot_utility::bot_same( self.bot_kit_chosen, class ) &&
         maps\mp\bots\_bot_utility::bot_same( self.bot_kit_choice_build, build ) )
    {
        reason = self.bot_kit_choice_reason;
        previous = maps\mp\bots\_bot_utility::bot_str( self.bot_kit_previous );
        requested = self.bot_kit_requested;
    }
    f[ f.size ] = " reason " + reason + " prev " + previous + " req " + requested;
    f[ f.size ] = " chosen " + chosen + " build " + build;
    BotPrintFields( "kitopen", f );
    f = undefined;
}



delivery_plan_refusal()
{
    f = [];
    f[ f.size ] = "e " + self getentitynumber();
    f[ f.size ] = " t " + gettime();
    f[ f.size ] = " reason delivery slot custom status blocked_delivery fallback refuse";
    BotPrintFields( "kitplanfail", f );
}

delivery_weapon_key( weapon )
{
    return weapon.weapon + "|" + weapon.atts[ 0 ] + "|" + weapon.atts[ 1 ] + "|" + weapon.camoIndex + "|" + weapon.reticleIndex;
}

// A completion is observed without inventing arguments for stock's noarg event.
// This connection is allowed before the first spawned_player/episode_open.
delivery_capture( connection )
{
    if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ||
         !self maps\mp\bots\_bot_episode::episode_observed_alive() ||
         !isdefined( self.curclass ) || !isdefined( self.class ) ||
         !isdefined( self.primaryweapon ) || !isdefined( self.secondaryweapon ) ) return undefined;
    if ( ( self.primaryweapon != "none" && !self hasweapon( self.primaryweapon ) ) ||
         ( self.secondaryweapon != "none" && !self hasweapon( self.secondaryweapon ) ) ) return undefined;
    observed = spawnstruct(); observed.connection = connection;
    observed.stamp = self.lastspawntime; observed.klass = self.class; observed.curclass = self.curclass;
    observed.saved = self.pers[ "class" ]; observed.team = self.team; observed.build = self.bot_kit_build;
    observed.primary = self.primaryweapon; observed.secondary = self.secondaryweapon;
    observed.oma = isdefined( self.omaclasschanged ) && self.omaclasschanged;
    observed.jugg = self isjuggernaut(); observed.rules = delivery_rules();
    observed.facts = self delivery_native_facts();
    observed.kind = self delivery_kind( observed );
    return observed;
}

delivery_kind( observed )
{
    if ( observed.jugg ) return "juggernaut";
    if ( observed.oma ) return "oma";
    if ( observed.curclass == "copycat" ) return "copycat";
    if ( observed.curclass == "gamemode" || observed.klass == "gamemode" ||
         !maps\mp\bots\_bot_utility::bot_same( observed.curclass, observed.klass ) ||
         !maps\mp\bots\_bot_utility::bot_same( observed.saved, observed.klass ) || !allowclasschoice() ) return "native";
    // Membership, not selection: never choose another candidate or request a spawn.
    options = self maps\mp\bots\_bot_loadout::kit_class_options();
    for ( n = 0; n < options.size; n++ )
        if ( options[ n ].name == observed.curclass ) return "ordinary";
    return "native";
}

delivery_rules_same( first, second )
{
    return first.deathstreaks == second.deathstreaks && first.launchers == second.launchers &&
        first.tubes == second.tubes && first.mines == second.mines && first.stealth == second.stealth &&
        first.packages == second.packages && first.shields == second.shields && first.perks == second.perks;
}

delivery_native_facts()
{
    facts = [];
    facts = delivery_fact_append( facts, self.loadoutprimary );
    facts = delivery_fact_append( facts, self.loadoutsecondary );
    facts = delivery_fact_append( facts, self.loadoutprimarybuff );
    facts = delivery_fact_append( facts, self.loadoutsecondarybuff );
    facts = delivery_fact_append( facts, self.loadoutprimarycamo );
    facts = delivery_fact_append( facts, self.loadoutsecondarycamo );
    facts = delivery_fact_append( facts, self.loadoutprimaryreticle );
    facts = delivery_fact_append( facts, self.loadoutsecondaryreticle );
    facts = delivery_fact_append( facts, self.loadoutperkequipment );
    facts = delivery_fact_append( facts, self.loadoutperk1 );
    facts = delivery_fact_append( facts, self.loadoutperk2 );
    facts = delivery_fact_append( facts, self.loadoutperk3 );
    facts = delivery_fact_append( facts, self.streaktype );
    if ( isdefined( self.perks ) )
    {
        keys = getarraykeys( self.perks );
        for ( n = 0; n < keys.size; n++ )
            if ( self _hasperk( keys[ n ] ) ) facts = delivery_fact_append( facts, "perk:" + keys[ n ] );
    }
    if ( isdefined( self.killstreaks ) )
        foreach ( name in self.killstreaks ) facts = delivery_fact_append( facts, "streak:" + name );
    return facts;
}

delivery_facts_same( first, second )
{
    if ( first.size != second.size ) return false;
    for ( n = 0; n < first.size; n++ )
        if ( !maps\mp\bots\_bot_utility::bot_same( first[ n ], second[ n ] ) ) return false;
    return true;
}

delivery_current( observed )
{
    oma = isdefined( self.omaclasschanged ) && self.omaclasschanged;
    if ( !isdefined( observed ) || !self maps\mp\bots\_bot_episode::episode_connection_live( observed.connection ) ||
         !self maps\mp\bots\_bot_episode::episode_observed_alive() || self.lastspawntime != observed.stamp ||
         !maps\mp\bots\_bot_utility::bot_same( self.bot_kit_build, observed.build ) ||
         !maps\mp\bots\_bot_utility::bot_same( self.class, observed.klass ) ||
         !maps\mp\bots\_bot_utility::bot_same( self.curclass, observed.curclass ) ||
         !maps\mp\bots\_bot_utility::bot_same( self.pers[ "class" ], observed.saved ) ||
         !maps\mp\bots\_bot_utility::bot_same( self.team, observed.team ) ||
         !maps\mp\bots\_bot_utility::bot_same( self.primaryweapon, observed.primary ) ||
         !maps\mp\bots\_bot_utility::bot_same( self.secondaryweapon, observed.secondary ) ||
         oma != observed.oma || ( self isjuggernaut() ) != observed.jugg ||
         !delivery_facts_same( observed.facts, self delivery_native_facts() ) ||
         !delivery_rules_same( observed.rules, delivery_rules() ) ||
         self delivery_kind( observed ) != observed.kind ) return false;
    return ( observed.primary == "none" || self hasweapon( observed.primary ) ) &&
        ( observed.secondary == "none" || self hasweapon( observed.secondary ) );
}

// Scalar replay suppression. Never retain a connection/player/plan back-reference.
delivery_dyn_flush( op2, ent, tag, buf )
{
    n = buf.size;
    for ( i = n; i < 15; i++ ) buf[ i ] = "";
    [[ op2 ]]( "s4_deliv_dyn_v2", ent, tag, n,
        buf[ 0 ], buf[ 1 ], buf[ 2 ], buf[ 3 ], buf[ 4 ],
        buf[ 5 ], buf[ 6 ], buf[ 7 ], buf[ 8 ], buf[ 9 ],
        buf[ 10 ], buf[ 11 ], buf[ 12 ], buf[ 13 ], buf[ 14 ] );
}

delivery_stage_native( observed, prim, sec )
{
    ent = self getentitynumber();
    op2 = level.bot_builtins[ "botnav_op_v2" ];
    r = observed.rules;
    bld_def = int( isdefined( observed.build ) );
    bld = 0;
    if ( bld_def ) bld = observed.build;
    tubes_mines = 0;
    if ( r.tubes ) tubes_mines += 1;
    if ( r.mines ) tubes_mines += 2;
    [[ op2 ]]( "s4_deliv_stage_v2", ent, observed.connection.serial, observed.stamp,
        observed.klass, observed.curclass, observed.kind, prim, sec,
        bld_def, bld, r.deathstreaks, r.launchers, tubes_mines, r.stealth, r.packages, r.shields, r.perks );
    [[ op2 ]]( "s4_deliv_base_v2", ent,
        self.loadoutprimary, self.loadoutsecondary, self.loadoutprimarybuff, self.loadoutsecondarybuff,
        self.loadoutprimarycamo, self.loadoutsecondarycamo, self.loadoutprimaryreticle, self.loadoutsecondaryreticle,
        self.loadoutperkequipment, self.loadoutperk1, self.loadoutperk2, self.loadoutperk3, self.streaktype );
    if ( isdefined( self.perks ) )
    {
        keys = getarraykeys( self.perks );
        buf = [];
        for ( n = 0; n < keys.size; n++ )
        {
            if ( self _hasperk( keys[ n ] ) )
            {
                buf[ buf.size ] = keys[ n ];
                if ( buf.size == 15 )
                {
                    self delivery_dyn_flush( op2, ent, 0, buf );
                    buf = [];
                }
            }
        }
        if ( buf.size > 0 ) self delivery_dyn_flush( op2, ent, 0, buf );
    }
    if ( isdefined( self.killstreaks ) )
    {
        buf = [];
        foreach ( name in self.killstreaks )
        {
            buf[ buf.size ] = name;
            if ( buf.size == 15 )
            {
                self delivery_dyn_flush( op2, ent, 1, buf );
                buf = [];
            }
        }
        if ( buf.size > 0 ) self delivery_dyn_flush( op2, ent, 1, buf );
    }
}

delivery_repeated( observed )
{
    if ( maps\mp\bots\_bot_loadout::s4_ready() )
    {
        self delivery_stage_native( observed, observed.primary, observed.secondary );
        r = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_deliv_cmp_v1", self getentitynumber() );
        return isdefined( r ) && !isstring( r ) && r == 1;
    }
    last = self.bot_delivery_last;
    return isdefined( last ) && last.connection == observed.connection.serial && last.stamp == observed.stamp &&
        last.klass == observed.klass && last.curclass == observed.curclass && last.kind == observed.kind &&
        last.primary == observed.primary && last.secondary == observed.secondary &&
        delivery_facts_same( last.facts, observed.facts ) &&
        maps\mp\bots\_bot_utility::bot_same( last.build, observed.build ) &&
        last.rules == delivery_rules_key( observed.rules );
}

// Serialize delivery_rules into a single short key string to minimize child script variables per bot.
// Equal keys hold iff delivery_rules_same holds.
delivery_rules_key( r )
{
    return r.deathstreaks + "," + r.launchers + "," + r.tubes + "," + r.mines + "," + r.stealth + "," + r.packages + "," + r.shields +
        "," + r.perks;
}

// Native special classes are read from delivered fields and actual inventory,
// not re-decoded from copycat/gamemode/jugg/OMA schemas or guessed class arguments.
delivery_native_record( observed )
{
    record = delivery_empty(); record.source = "native"; record.restricted = true;
    names = []; names[ 0 ] = observed.primary; names[ 1 ] = observed.secondary;
    bases = []; bases[ 0 ] = self.loadoutprimary; bases[ 1 ] = self.loadoutsecondary;
    buffs = []; buffs[ 0 ] = self.loadoutprimarybuff; buffs[ 1 ] = "specialty_null";
    if ( self.loadoutperk2 == "specialty_twoprimaries" ) buffs[ 1 ] = self.loadoutsecondarybuff;
    camos = []; camos[ 0 ] = self.loadoutprimarycamo; camos[ 1 ] = self.loadoutsecondarycamo;
    reticles = []; reticles[ 0 ] = self.loadoutprimaryreticle; reticles[ 1 ] = self.loadoutsecondaryreticle;
    for ( slot = 0; slot < 2; slot++ )
    {
        if ( !isdefined( bases[ slot ] ) || !isdefined( buffs[ slot ] ) ||
             !isdefined( camos[ slot ] ) || !isdefined( reticles[ slot ] ) ) return undefined;
        w = delivery_weapon( bases[ slot ] ); atts = getweaponattachments( names[ slot ] );
        if ( atts.size > 2 ) return undefined;
        for ( a = 0; a < atts.size; a++ ) w.atts[ a ] = atts[ a ];
        w.buff = buffs[ slot ]; w.camoIndex = camos[ slot ]; w.reticleIndex = reticles[ slot ];
        w.native_name = names[ slot ]; w.native_key = delivery_weapon_key( w ); record.weapons[ slot ] = w;
    }
    if ( !isdefined( self.loadoutperkequipment ) || !isdefined( self.loadoutperk1 ) ||
         !isdefined( self.loadoutperk2 ) || !isdefined( self.loadoutperk3 ) ) return undefined;
    record.perks[ 0 ] = self.loadoutperkequipment; record.perks[ 1 ] = self.loadoutperk1;
    record.perks[ 2 ] = self.loadoutperk2; record.perks[ 3 ] = self.loadoutperk3;
    record.perks[ 5 ] = maps\mp\gametypes\_class::getloadoutstreaktypefromstreaktype( self.streaktype );
    return record;
}

delivery_prepare( observed )
{
    if ( !self delivery_current( observed ) || self delivery_repeated( observed ) ) return undefined;
    ordinary = observed.kind == "ordinary"; index = undefined; record = undefined;
    if ( ordinary )
    {
        if ( observed.primary == "none" ) return undefined;
        if ( isdefined( self.bot_kit_plan_failed ) && self.bot_kit_plan_failed )
        { self delivery_plan_refusal(); return undefined; }
        if ( issubstr( observed.curclass, "custom" ) )
        {
            index = maps\mp\gametypes\_class::getclassindex( observed.curclass );
            if ( !isdefined( observed.build ) || !isdefined( self.pers[ "bots" ] ) ||
                 !self maps\mp\bots\_bot_loadout::kit_class_has( index ) ) return undefined;
        }
        record = self maps\mp\bots\_bot_loadout::kit_class_record( observed.curclass );
        if ( !isdefined( record ) ) return undefined;
        if ( issubstr( observed.curclass, "custom" ) )
        {
            record.source = "custom"; record.index = index; record.restricted = false;
            record.juggernaut = false; record.restoreHealth = false; record.explicitStreaks = false; record.dry = false;
        }
        record = delivery_normalize( record );
    }
    else record = self delivery_native_record( observed );
    if ( !isdefined( record ) ) return undefined;
    fallback = delivery_table( 10 );
    record = delivery_gates( record, observed.rules, fallback, ordinary );
    before = delivery_open_names( record );
    if ( ordinary ) record = delivery_streaks( delivery_validate( record, fallback ) );
    plan = spawnstruct(); plan.observed = observed; plan.record = record; plan.before = before;
    plan.ordinary = ordinary; plan.names = delivery_weapon_names( record );
    return plan;
}

delivery_keep_perk( record, perk )
{
    if ( !isdefined( perk ) || perk == "specialty_null" ) return true;
    for ( n = 0; n < 4; n++ )
    {
        if ( record.perks[ n ] == perk ) return true;
        if ( n > 0 && delivery_perk_upgrade( record.perks[ n ] ) == perk ) return true;
    }
    if ( record.weapons[ 0 ].buff == perk ) return true;
    return record.perks[ 2 ] == "specialty_twoprimaries" && record.weapons[ 1 ].buff == perk;
}

delivery_remove_perk( perk )
{
    if ( !isdefined( perk ) || perk == "specialty_null" || !self _hasperk( perk ) ) return;
    self _unsetextraperks( perk ); self _unsetperk( perk );
}

delivery_trim_perks( record )
{
    old = []; old[ 0 ] = self.loadoutperkequipment; old[ 1 ] = self.loadoutperk1;
    old[ 2 ] = self.loadoutperk2; old[ 3 ] = self.loadoutperk3;
    old[ 4 ] = self.loadoutprimarybuff; old[ 5 ] = self.loadoutsecondarybuff;
    for ( n = 0; n < old.size; n++ )
    {
        if ( delivery_keep_perk( record, old[ n ] ) ) continue;
        self delivery_remove_perk( old[ n ] );
        if ( n > 0 && n < 4 )
        {
            upgrade = delivery_perk_upgrade( old[ n ] );
            if ( !delivery_keep_perk( record, upgrade ) ) self delivery_remove_perk( upgrade );
        }
    }
}

delivery_pro()
{
    perks = []; perks[ 0 ] = self.loadoutperk1; perks[ 1 ] = self.loadoutperk2; perks[ 2 ] = self.loadoutperk3;
    for ( n = 0; n < perks.size; n++ )
    {
        if ( !isdefined( perks[ n ] ) || !self _hasperk( perks[ n ] ) ) continue;
        upgrade = delivery_perk_upgrade( perks[ n ] );
        if ( upgrade != "specialty_null" && !self _hasperk( upgrade ) ) self giveperk( upgrade, true );
    }
}

// Restrictions remove actual carried deathstreak effects; they never replay
// stock's death/life bookkeeping or fabricate progress/earned rewards.
delivery_trim_deathstreaks( wanted )
{
    perks = getarraykeys( self.perks );
    for ( n = 0; n < perks.size; n++ )
    {
        perk = perks[ n ];
        if ( perk != wanted && maps\mp\gametypes\_class::isvaliddeathstreak( perk ) ) self delivery_remove_perk( perk );
    }
}

delivery_publish_weapons( record, names )
{
    self.loadoutprimary = record.weapons[ 0 ].weapon; self.loadoutsecondary = record.weapons[ 1 ].weapon;
    self.loadoutprimarycamo = record.weapons[ 0 ].camoIndex; self.loadoutsecondarycamo = record.weapons[ 1 ].camoIndex;
    self.loadoutprimaryreticle = record.weapons[ 0 ].reticleIndex; self.loadoutsecondaryreticle = record.weapons[ 1 ].reticleIndex;
    self.primaryweapon = names[ 0 ]; self.secondaryweapon = names[ 1 ];
    self.pers[ "primaryWeapon" ] = delivery_stat_name( names[ 0 ] );
    self.issniper = weaponclass( names[ 0 ] ) == "sniper";
}

// Stock _perks.gsc::giveblindeyeafterspawn() only endons death/disconnect and unconditionally calls
// _unsetperk("specialty_blindeye") once avoidkillstreakonspawntimer hits 0 (~5 s later). When our
// delivered class truly owns permanent specialty_blindeye, zero the timer so stock exits on the
// next 0.05 s tick and restore specialty_blindeye at frame-end (before ClientEndFrame/heli scans).
delivery_keep_blindeye()
{
    self endon( "death" );
    self endon( "disconnect" );
    level endon( "game_ended" );
    self notify( "delivery_keep_blindeye_replaced" );
    self endon( "delivery_keep_blindeye_replaced" );
    waittillframeend;
    if ( !isdefined( self.loadoutperk1 ) || self.loadoutperk1 != "specialty_blindeye" )
        return;
    if ( !self _hasperk( "specialty_blindeye" ) )
        self giveperk( "specialty_blindeye", true );
    self.spawnperk = 0;
    wait 0.05;
    waittillframeend;
    if ( !isdefined( self.loadoutperk1 ) || self.loadoutperk1 != "specialty_blindeye" )
        return;
    if ( !self _hasperk( "specialty_blindeye" ) )
        self giveperk( "specialty_blindeye", true );
    self.spawnperk = 0;
}

delivery_commit( plan )
{
    if ( !isdefined( plan ) || !self delivery_current( plan.observed ) || self delivery_repeated( plan.observed ) ) return false;
    record = plan.record; observed = plan.observed; names = plan.names;
    old = []; old[ 0 ] = observed.primary; old[ 1 ] = observed.secondary;
    changed = false; current = self getcurrentweapon();
    for ( slot = 0; slot < 2; slot++ )
    {
        if ( names[ slot ] != old[ slot ] ) changed = true;
        // Remove only displaced native class guns, after considering BOTH new
        // slots. A swapped Overkill pair must not delete its new primary.
        if ( old[ slot ] == "none" || old[ slot ] == names[ 0 ] || old[ slot ] == names[ 1 ] ) continue;
        if ( getweaponclass( old[ slot ] ) == "weapon_riot" ) self maps\mp\gametypes\_class::_detachall();
        if ( self hasweapon( old[ slot ] ) ) self takeweapon( old[ slot ] );
    }
    for ( slot = 0; slot < 2; slot++ )
    {
        if ( names[ slot ] == "none" || self hasweapon( names[ slot ] ) ) continue;
        changed = true;
        self delivery_grant_weapon( names[ slot ] );
    }
    if ( changed && !plan.ordinary )
    {
        if ( current == observed.primary ) self switchtoweapon( names[ 0 ] );
        else if ( current == observed.secondary && names[ 1 ] != "none" ) self switchtoweapon( names[ 1 ] );
    }
    self delivery_trim_perks( record );
    extra = self delivery_perks( record.perks[ 0 ], record.perks[ 1 ], record.perks[ 2 ], record.perks[ 3 ],
        record.weapons[ 0 ].buff, record.weapons[ 1 ].buff );
    if ( isdefined( self.loadoutperk1 ) && self.loadoutperk1 == "specialty_blindeye" &&
         self _hasperk( "specialty_blindeye" ) && isdefined( self.spawnperk ) && self.spawnperk )
    {
        self.spawnperk = 0;
        self.avoidkillstreakonspawntimer = 0;
        self thread delivery_keep_blindeye();
    }
    if ( self _hasperk( "specialty_extraammo" ) && ( changed || extra ) )
    {
        for ( slot = 0; slot < 2; slot++ )
            if ( names[ slot ] != "none" && getweaponclass( names[ slot ] ) != "weapon_projectile" ) self givemaxammo( names[ slot ] );
    }
    if ( plan.ordinary )
    {
        // Only the proven ordinary spawn/menu-class path has this contract.
        // Jugg/OMA/mode/copycat never enter it or acquire an invented spawn flag.
        offhands = self getweaponslistoffhands();
        for ( n = 0; n < offhands.size; n++ )
            if ( offhands[ n ] != record.perks[ 0 ] && offhands[ n ] != record.perks[ 6 ] ) self takeweapon( offhands[ n ] );
        tactical_kind = delivery_offhand_kind( record.perks[ 6 ] );
        if ( tactical_kind == "none" || ( tactical_kind == "perk" && !self _hasperk( record.perks[ 6 ] ) ) ||
             ( tactical_kind == "weapon" && !self hasweapon( record.perks[ 6 ] ) ) ) self delivery_offhand( record.perks[ 6 ] );
        self delivery_trim_deathstreaks( record.deathstreak ); self delivery_deathstreak( record );
        self maps\mp\gametypes\_class::loadoutfakeperks( record.perks[ 5 ] );
        // Stock has finished this physical spawn's stand-in loadout. Its fake
        // perk setter only changes package; setkillstreaks clears the old names
        // before querying new costs. Publish the matching bank between them,
        // without yielding, rather than while planning a future living kit.
        if ( record.source == "custom" && record.perks[ 5 ] == "streaktype_specialist" )
            self maps\mp\bots\_bot_loadout::kit_save_streak_bank( self.class_num, record );
        self maps\mp\gametypes\_class::setkillstreaks( record.streaks[ 0 ], record.streaks[ 1 ], record.streaks[ 2 ] );
        self setspawnweapon( names[ 0 ] ); self switchtoweapon( names[ 0 ] );
        if ( record.dry ) { self setweaponammoclip( names[ 0 ], 0 ); self setweaponammostock( names[ 0 ], 0 ); }
        self maps\mp\bots\_bot_personality::bot_lethal_report( "spawn", self.loadoutperkequipment, "-", -1, -1, observed.curclass );
        if ( getdvarint( "bots_loadout_debug" ) ) self delivery_open_line( observed.curclass, record, plan.before );
    }
    else
    {
        if ( !observed.rules.deathstreaks ) self delivery_trim_deathstreaks( "specialty_null" );
        else if ( observed.rules.deathstreaks == 2 )
        {
            self delivery_remove_perk( "specialty_finalstand" );
            self delivery_remove_perk( "specialty_grenadepulldeath" );
            self delivery_remove_perk( "specialty_c4death" );
        }
        if ( record.perks[ 5 ] != maps\mp\gametypes\_class::getloadoutstreaktypefromstreaktype( self.streaktype ) )
        {
            self maps\mp\gametypes\_class::loadoutfakeperks( record.perks[ 5 ] );
            self maps\mp\gametypes\_class::setkillstreaks( record.streaks[ 0 ], record.streaks[ 1 ], record.streaks[ 2 ] );
        }
    }
    self delivery_publish_weapons( record, names );
    self delivery_model( self.pers[ "primaryWeapon" ], getbaseweaponname( names[ 1 ] ) );
    self maps\mp\gametypes\_weapons::updatemovespeedscale();
    self delivery_observed_receipt( plan );
    self notify( "changed_kit" );
    return true;
}

delivery_bank_package( name )
{
    if ( !isdefined( name ) || name == "none" ) return "none";
    if ( maps\mp\killstreaks\_killstreaks::isspecialistkillstreak( name ) ) return "specialist";
    if ( maps\mp\killstreaks\_killstreaks::issupportkillstreak( name ) ) return "support";
    if ( maps\mp\killstreaks\_killstreaks::isassaultkillstreak( name ) ) return "assault";
    return "unknown";
}

// Read-only diagnostic values. This never modifies a bank, awards a streak,
// clears an AA pending requirement or stands in for physical/earned acceptance.
delivery_bank_witness()
{
    out = spawnstruct(); out.curclass = self.curclass; out.stamp = self.lastspawntime;
    out.package = self.streaktype; out.chosen = []; out.slots = []; out.ready = false; out.mismatch = undefined;
    if ( isdefined( self.killstreaks ) ) foreach ( name in self.killstreaks ) out.chosen[ out.chosen.size ] = name;
    if ( !isdefined( self.pers[ "killstreaks" ] ) ) return out;
    out.ready = isdefined( self.pers[ "killstreaks" ][ 0 ] );
    if ( out.ready ) out.mismatch = false;
    for ( n = 1; n <= 3; n++ )
    {
        slot = spawnstruct(); item = self.pers[ "killstreaks" ][ n ];
        slot.name = undefined; slot.available = undefined; slot.specialist = undefined; slot.package = "none";
        if ( isdefined( item ) )
        {
            slot.name = item.streakname; slot.available = item.available; slot.specialist = item.isspecialist;
            slot.package = delivery_bank_package( slot.name );
        }
        out.slots[ out.slots.size ] = slot;
        if ( out.ready && !maps\mp\bots\_bot_utility::bot_same( slot.name, out.chosen[ n - 1 ] ) ) out.mismatch = true;
    }
    return out;
}

delivery_observed_receipt( plan )
{
    observed = plan.observed;
    if ( maps\mp\bots\_bot_loadout::s4_ready() )
    {
        self delivery_stage_native( observed, self.primaryweapon, self.secondaryweapon );
        [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_deliv_commit_v1", self getentitynumber() );
        self delivery_receipt_note( observed );
        return;
    }
    last = spawnstruct();
    last.connection = observed.connection.serial; last.stamp = observed.stamp;
    last.klass = observed.klass; last.curclass = observed.curclass; last.kind = observed.kind;
    last.build = observed.build; last.rules = delivery_rules_key( observed.rules );
    last.primary = self.primaryweapon; last.secondary = self.secondaryweapon;
    last.facts = self delivery_native_facts(); self.bot_delivery_last = last;
    self delivery_receipt_note( observed );
}

// Debug-only (bots_loadout_debug): records delivery receipts for test fixtures; omitted when the dvar
// is off to avoid ~35 extra child script variables per bot in 18-player lobbies.
delivery_receipt_note( observed )
{
    if ( !getdvarint( "bots_loadout_debug" ) ) { self.bot_delivery_receipt = undefined; return; }
    receipt = spawnstruct(); receipt.t = gettime(); receipt.life = observed.stamp;
    receipt.class = observed.curclass; receipt.team = observed.team; receipt.source = observed.kind;
    receipt.primary = self.primaryweapon; receipt.secondary = self.secondaryweapon;
    receipt.primary_present = self hasweapon( receipt.primary ); receipt.secondary_present = false;
    if ( receipt.secondary != "none" ) receipt.secondary_present = self hasweapon( receipt.secondary );
    receipt.bank = self delivery_bank_witness();
    self.bot_delivery_receipt = receipt;
}

delivery_native_watch( connection )
{
    self endon( "disconnect" ); level endon( "game_ended" );
    for ( ;; )
    {
        self waittill( "giveLoadout" );
        if ( !self maps\mp\bots\_bot_episode::episode_connection_live( connection ) ) return;
        observed = self delivery_capture( connection );
        if ( !isdefined( observed ) )
        {
            if ( self maps\mp\_utility::_hasperk( "specialty_tacticalinsertion" ) )
                self maps\mp\bots\_bot_script::bot_s5b_ti_dedup();
            continue;
        }
        plan = self delivery_prepare( observed );
        if ( isdefined( plan ) ) self delivery_commit( plan );
        if ( self maps\mp\_utility::_hasperk( "specialty_tacticalinsertion" ) )
            self maps\mp\bots\_bot_script::bot_s5b_ti_dedup();
        plan = undefined; observed = undefined;
    }
}

// Both entries are defined, even when the observed native value is absent.
// Return/rebind the array: GSC arrays are copied at a function boundary.
delivery_fact_append( facts, value )
{
    present = isdefined( value );
    facts[ facts.size ] = present;
    if ( !present ) value = 0;
    facts[ facts.size ] = value;
    return facts;
}
