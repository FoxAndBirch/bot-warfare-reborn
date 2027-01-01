// Actor identity is bound once; class/name rebuilds consume the captured profile.
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

identity_catalog( kind, allow_prestige )
{
    // S2 childvar-17bots: transient local catalog (called twice per bot connect; frees 866 comb slots on level).
    if ( !isdefined( allow_prestige ) ) allow_prestige = true;
    file = "mp/cardTitleTable.csv";
    prefix = "cardtitle_";
    def_tok = "cardtitle_default";
    shader_col = 2;
    limit = 600;
    if ( kind == "icon" )
    {
        file = "mp/cardIconTable.csv";
        prefix = "cardicon_";
        def_tok = "cardicon_default";
        shader_col = 1;
        limit = 400;
    }
    candidates = [];
    row = 1;
    token = "";
    shader = "";
    tok_low = "";
    sh_low = "";
    for ( row = 1; row < limit; row++ )
    {
        token = tablelookupbyrow( file, row, 0 );
        if ( !isdefined( token ) || token == "" || token == def_tok || !issubstr( token, prefix ) ) continue;
        shader = tablelookupbyrow( file, row, shader_col );
        if ( !isdefined( shader ) || shader == "" ) continue;
        tok_low = tolower( token );
        sh_low = tolower( shader );
        if ( kind == "icon" && issubstr( sh_low, "rank_" ) ) continue;
        if ( !allow_prestige && ( issubstr( tok_low, "prestige" ) || issubstr( sh_low, "prestige" ) ) ) continue;
        candidates[ candidates.size ] = row;
    }
    return candidates;
}

identity_sample( candidates, empty )
{
    if ( candidates.size ) return candidates[ randomint( candidates.size ) ];
    return empty;
}

// Fixed work, no rejection loop and no auxiliary ranks invented for the lobby.
// Twelve uniform samples give a centered, bounded approximation to unit noise.
identity_noise()
{
    noise = -6;
    for ( sample = 0; sample < 12; sample++ ) noise += randomfloatrange( 0, 1 );
    return noise;
}

identity_rank_value( mode, spread, maximum, humanMean, humanSpread, noise )
{
    if ( maximum < 0 ) maximum = 0;
    if ( spread < 0 ) spread = 0 - spread;
    value = 45 + noise * 20;
    if ( mode == -2 ) value = maximum - abs( noise ) * spread;
    else if ( mode == -1 ) value = humanMean + noise * humanSpread;
    else if ( mode > 0 ) value = mode + noise * 5;
    return int( clamp( value, 0, maximum ) + 0.5 );
}

identity_prestige_value( mode, humanPrestige )
{
    value = mode;
    if ( mode == -1 ) value = humanPrestige;
    else if ( mode == -2 )
    {
        // Full prestige range supported by the client (0 to 20).
        candidates = [];
        for ( value = 0; value <= 20; value++ ) candidates[ value ] = value;
        return identity_sample( candidates, 0 );
    }
    return int( clamp( value, 0, 20 ) );
}

/*
    Difficulty-to-rank/prestige brackets (internal IW5 rank 0..79 = Level 1..80; prestige 0..20).
    Unknown or empty tiers fall back cleanly to regular (Level 35-68, Prestige 0-2).
*/
identity_difficulty_bracket( tier_name )
{
    b = spawnstruct();
    b.rank_min = 34;
    b.rank_max = 67;
    b.prestige_min = 0;
    b.prestige_max = 2;

    if ( !isdefined( tier_name ) || tier_name == "" ) return b;
    needle = tolower( tier_name );

    if ( needle == "rookie" || needle == "easiest" )
    {
        b.rank_min = 0; b.rank_max = 17; b.prestige_min = 0; b.prestige_max = 0;
    }
    else if ( needle == "casual" || needle == "easy" )
    {
        b.rank_min = 18; b.rank_max = 41; b.prestige_min = 0; b.prestige_max = 0;
    }
    else if ( needle == "regular" || needle == "medium" )
    {
        b.rank_min = 34; b.rank_max = 67; b.prestige_min = 0; b.prestige_max = 2;
    }
    else if ( needle == "veteran" || needle == "hard" )
    {
        b.rank_min = 44; b.rank_max = 79; b.prestige_min = 2; b.prestige_max = 6;
    }
    else if ( needle == "elite" )
    {
        b.rank_min = 54; b.rank_max = 79; b.prestige_min = 6; b.prestige_max = 10;
    }
    else if ( needle == "legend" || needle == "hardest" )
    {
        b.rank_min = 69; b.rank_max = 79; b.prestige_min = 10; b.prestige_max = 15;
    }
    else if ( needle == "unc" )
    {
        b.rank_min = 34; b.rank_max = 79; b.prestige_min = 0; b.prestige_max = 10;
    }
    else if ( needle == "unfair" || needle == "aim_only" ||
              needle == "perfect aim no brain" || needle == "perfect aim, no brain" )
    {
        b.rank_min = 79; b.rank_max = 79; b.prestige_min = 20; b.prestige_max = 20;
    }

    return b;
}

identity_roll_bracket( tier_name, maximum, prestigeMode, humanPrestige )
{
    out = spawnstruct();
    if ( !isdefined( maximum ) || maximum < 0 ) maximum = 79;
    b = identity_difficulty_bracket( tier_name );
    rmin = int( clamp( b.rank_min, 0, maximum ) );
    rmax = int( clamp( b.rank_max, rmin, maximum ) );
    if ( rmax > rmin ) out.rank = randomintrange( rmin, rmax + 1 );
    else out.rank = rmin;

    if ( prestigeMode == -2 )
    {
        pmin = int( clamp( b.prestige_min, 0, 20 ) );
        pmax = int( clamp( b.prestige_max, pmin, 20 ) );
        if ( pmax > pmin ) out.prestige = randomintrange( pmin, pmax + 1 );
        else out.prestige = pmin;
    }
    else
    {
        out.prestige = identity_prestige_value( prestigeMode, humanPrestige );
    }
    return out;
}

identity_bot_tier()
{
    lname = self maps\mp\bots\_bot_difficulty::bot_skill_get( "level_name" );
    if ( isdefined( lname ) && lname != "" ) return tolower( lname );
    base = self maps\mp\bots\_bot_difficulty::bot_skill_get( "base" );
    return maps\mp\bots\_bot_difficulty::diff_preset_from_legacy_band( base );
}

/*
    Reads pre-rolled lobby roster slots bw_lobby_bot1..bw_lobby_bot17
    ("name|tier|rank|prestige" or 8-field "name|tier|rank|prestige|trow|irow|arch|clan")
    passed from the LAN lobby shim so in-match names, tags, calling cards, emblems,
    badges, archetypes, and Mixed tiers match 1-for-1.
*/
identity_lobby_lookup()
{
    if ( !isdefined( self.name ) || self.name == "" ) return undefined;
    me = tolower( self.name );
    maxr = 79;
    if ( isdefined( level.maxrank ) && level.maxrank > 0 ) maxr = level.maxrank;

    for ( i = 1; i <= 17; i++ )
    {
        raw = getdvar( "bw_lobby_bot" + i );
        if ( !isdefined( raw ) || raw == "" ) continue;
        parts = strtok( raw, "|" );
        if ( parts.size < 4 ) continue;
        base_lo = tolower( parts[ 0 ] );
        clan = "";
        if ( parts.size >= 8 && parts[ 7 ] != "" && parts[ 7 ] != "-" )
            clan = parts[ 7 ];
        matched = ( base_lo == me );
        if ( !matched && clan != "" )
        {
            clan_lo = tolower( clan );
            if ( me == "[" + clan_lo + "] " + base_lo || me == "[" + clan_lo + "]" + base_lo )
                matched = true;
        }
        if ( !matched ) continue;
        entry = spawnstruct();
        entry.name = parts[ 0 ];
        entry.tier = tolower( parts[ 1 ] );
        entry.rank = int( clamp( int( parts[ 2 ] ), 0, maxr ) );
        entry.prestige = int( clamp( int( parts[ 3 ] ), 0, 20 ) );
        entry.title_row = 0;
        entry.icon_row = 0;
        entry.archetype = "";
        entry.clantag = clan;
        if ( parts.size >= 8 )
        {
            tr = int( parts[ 4 ] );
            ir = int( parts[ 5 ] );
            if ( tr > 0 ) entry.title_row = tr;
            if ( ir > 0 ) entry.icon_row = ir;
            if ( parts[ 6 ] != "" && parts[ 6 ] != "-" )
                entry.archetype = tolower( parts[ 6 ] );
        }
        return entry;
    }
    return undefined;
}

identity_valid_card_row( kind, row, allow_prestige )
{
    if ( !isdefined( row ) || row <= 0 ) return false;
    if ( !isdefined( allow_prestige ) ) allow_prestige = true;
    file = "mp/cardTitleTable.csv";
    prefix = "cardtitle_";
    def_tok = "cardtitle_default";
    shader_col = 2;
    if ( kind == "icon" )
    {
        file = "mp/cardIconTable.csv";
        prefix = "cardicon_";
        def_tok = "cardicon_default";
        shader_col = 1;
    }
    token = tablelookupbyrow( file, row, 0 );
    if ( !isdefined( token ) || token == "" || token == def_tok || !issubstr( token, prefix ) ) return false;
    shader = tablelookupbyrow( file, row, shader_col );
    if ( !isdefined( shader ) || shader == "" ) return false;
    tok_low = tolower( token );
    sh_low = tolower( shader );
    if ( kind == "icon" && issubstr( sh_low, "rank_" ) ) return false;
    if ( !allow_prestige && ( issubstr( tok_low, "prestige" ) || issubstr( sh_low, "prestige" ) ) ) return false;
    return true;
}

identity_lobby_tiers_stale()
{
    cur_skill = tolower( getdvar( "bots_skill" ) );
    cur_unc = "" + getdvarint( "bots_skill_unc_cameo" );
    if ( getdvar( "bots_lobby_init_skill" ) == "" )
        setdvar( "bots_lobby_init_skill", cur_skill );
    if ( getdvar( "bots_lobby_init_unc" ) == "" )
        setdvar( "bots_lobby_init_unc", cur_unc );
    if ( getdvarint( "bots_lobby_tiers_stale" ) )
        return true;
    if ( tolower( getdvar( "bots_lobby_init_skill" ) ) != cur_skill ||
         getdvar( "bots_lobby_init_unc" ) != cur_unc )
    {
        setdvar( "bots_lobby_tiers_stale", 1 );
        return true;
    }
    return false;
}

identity_lobby_tier()
{
    if ( identity_lobby_tiers_stale() ) return undefined;
    entry = self identity_lobby_lookup();
    if ( !isdefined( entry ) || !isdefined( entry.tier ) || entry.tier == "" ) return undefined;
    sp = maps\mp\bots\_bot_difficulty::diff_stage12_spec( entry.tier );
    if ( !isdefined( sp ) ) return undefined;
    return sp.name;
}

identity_parse_row( val, fallback )
{
    if ( !isdefined( val ) ) return fallback;
    if ( isstring( val ) )
    {
        if ( val == "" ) return fallback;
        n = int( val );
        if ( n <= 0 ) return fallback;
        return n;
    }
    if ( val <= 0 ) return fallback;
    return int( val );
}

identity_store_profile( profile )
{
    if ( maps\mp\bots\_bot_loadout::s4_ready() )
    {
        tok = self maps\mp\bots\_bot_loadout::s4_tok();
        if ( tok > 0 )
        {
            [[ level.bot_builtins[ "botnav_op_v2" ] ]]( "s4_ident_set_v2", tok,
                profile.mode, profile.spread, profile.maximum,
                profile.humanMean, profile.humanSpread, profile.humanCount,
                profile.noise, profile.rank, profile.xp,
                profile.prestigeMode, profile.prestige,
                "" + profile.title, "" + profile.icon, profile.born, profile.generation );
            return;
        }
    }
    self.pers[ "bot_identity" ] = profile;
}

identity_humans()
{
    facts = spawnstruct();
    facts.count = 0;
    facts.mean = 0;
    facts.m2 = 0;
    facts.spread = 20;
    facts.prestige = 0;
    foundPrestige = false;
    for ( n = 0; n < level.players.size; n++ )
    {
        player = level.players[ n ];
        if ( !isdefined( player ) || player == self || player is_bot() ) continue;
        if ( !foundPrestige && isdefined( player.team ) )
        {
            facts.prestige = player getplayerdata( "prestige" );
            foundPrestige = true;
        }
        if ( !isdefined( player.pers[ "rank" ] ) ) continue;
        rank = player maps\mp\gametypes\_rank::getrankforxp( player getplayerdata( "experience" ) );
        facts.count++;
        delta = rank - facts.mean;
        facts.mean += delta / facts.count;
        facts.m2 += delta * ( rank - facts.mean );
    }
    if ( !facts.count ) facts.mean = 45;
    else
    {
        variance = facts.m2 / facts.count;
        if ( variance < 0 ) variance = 0;
        facts.spread = sqrt( variance );
        if ( facts.spread < 5 ) facts.spread = 5;
    }
    return facts;
}

identity_profile()
{
    if ( maps\mp\bots\_bot_loadout::s4_ready() )
    {
        tok = self maps\mp\bots\_bot_loadout::s4_tok();
        if ( tok > 0 )
        {
            a = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_ident_get_v1", tok );
            if ( isdefined( a ) && !isstring( a ) && a.size == 15 )
            {
                p = spawnstruct();
                p.mode = a[ 0 ]; p.spread = a[ 1 ]; p.maximum = a[ 2 ];
                p.humanMean = a[ 3 ]; p.humanSpread = a[ 4 ]; p.humanCount = a[ 5 ];
                p.noise = a[ 6 ]; p.rank = a[ 7 ]; p.xp = a[ 8 ];
                p.prestigeMode = a[ 9 ]; p.prestige = a[ 10 ];
                p.title = identity_parse_row( a[ 11 ], 1 );
                p.icon = identity_parse_row( a[ 12 ], 42 );
                p.born = a[ 13 ]; p.generation = a[ 14 ];
                return p;
            }
        }
    }
    else if ( isdefined( self.pers[ "bot_identity" ] ) )
    {
        return self.pers[ "bot_identity" ];
    }
    facts = self identity_humans();
    profile = spawnstruct();
    profile.mode = getdvarint( "bots_loadout_rank" );
    profile.spread = getdvarfloat( "bots_loadout_rank_spread" );
    profile.maximum = 79;
    if ( isdefined( level.maxrank ) && level.maxrank > 0 ) profile.maximum = level.maxrank;
    profile.humanMean = facts.mean;
    profile.humanSpread = facts.spread;
    profile.humanCount = facts.count;
    profile.noise = identity_noise();
    profile.prestigeMode = getdvarint( "bots_loadout_prestige" );
    lobby = self identity_lobby_lookup();
    if ( isdefined( lobby ) && isdefined( lobby.clantag ) && lobby.clantag != "" )
    {
        self.bot_clantag = lobby.clantag;
        if ( isdefined( self.pers ) ) self.pers[ "bot_clantag" ] = lobby.clantag;
    }

    if ( profile.mode == -3 )
    {
        tier = self identity_bot_tier();
        if ( isdefined( lobby ) && ( lobby.tier == "" || lobby.tier == tier ) )
        {
            profile.rank = int( clamp( lobby.rank, 0, profile.maximum ) );
            if ( profile.prestigeMode == -2 )
                profile.prestige = int( clamp( lobby.prestige, 0, 20 ) );
            else
                profile.prestige = identity_prestige_value( profile.prestigeMode, facts.prestige );
        }
        else
        {
            rolled = identity_roll_bracket( tier, profile.maximum, profile.prestigeMode, facts.prestige );
            profile.rank = rolled.rank;
            profile.prestige = rolled.prestige;
        }
        self.bot_identity_tier = tier;
    }
    else
    {
        lrm = getdvar( "bw_lobby_rank_mode" );
        if ( isdefined( lobby ) && profile.mode != -1 && lrm != "" && int( lrm ) == profile.mode )
            profile.rank = int( clamp( lobby.rank, 0, profile.maximum ) );
        else
            profile.rank = identity_rank_value( profile.mode, profile.spread, profile.maximum,
                profile.humanMean, profile.humanSpread, profile.noise );

        if ( isdefined( lobby ) && profile.prestigeMode == -2 )
            profile.prestige = int( clamp( lobby.prestige, 0, 20 ) );
        else
            profile.prestige = identity_prestige_value( profile.prestigeMode, facts.prestige );
    }

    profile.xp = maps\mp\gametypes\_rank::getrankinfominxp( profile.rank );
    allow_prestige = ( profile.prestige > 0 );
    if ( isdefined( lobby ) && identity_valid_card_row( "title", lobby.title_row, allow_prestige ) )
        profile.title = lobby.title_row;
    else
        profile.title = identity_sample( identity_catalog( "title", allow_prestige ), 1 );
    if ( isdefined( lobby ) && identity_valid_card_row( "icon", lobby.icon_row, allow_prestige ) )
        profile.icon = lobby.icon_row;
    else
        profile.icon = identity_sample( identity_catalog( "icon", allow_prestige ), 42 );
    profile.born = gettime();
    if ( !isdefined( self.pers[ "bot_identity_seq" ] ) ) self.pers[ "bot_identity_seq" ] = 0;
    self.pers[ "bot_identity_seq" ]++;
    profile.generation = self.pers[ "bot_identity_seq" ];
    self identity_store_profile( profile );
    return profile;
}

/*
    Syncs scoreboard rank/prestige + persistent XP so bots never show Level 1 on connect,
    round restarts (S&D), or after earning in-match XP.
*/
identity_sync_scoreboard( profile )
{
    if ( !isdefined( profile ) ) profile = self identity_profile();
    if ( !isdefined( profile ) ) return;
    maxr = 79;
    if ( isdefined( level.maxrank ) && level.maxrank > 0 ) maxr = level.maxrank;
    r = int( clamp( profile.rank, 0, maxr ) );
    p = int( clamp( profile.prestige, 0, 20 ) );
    xp = profile.xp;
    if ( !isdefined( xp ) || xp < 0 ) xp = maps\mp\gametypes\_rank::getrankinfominxp( r );

    if ( isdefined( self.pers ) )
    {
        self.pers[ "rankxp" ] = xp;
        self.pers[ "rank" ] = r;
        self.pers[ "prestige" ] = p;
    }
    self setplayerdata( "experience", xp );
    self setplayerdata( "prestige", p );
    self setrank( r, p );
    self identity_sync_cards( profile );
    self identity_sync_clantag();
}

identity_name_has_clantag_prefix( name, tag )
{
    if ( !isdefined( name ) || !isdefined( tag ) || name == "" || tag == "" ) return false;
    pref = "[" + tolower( tag ) + "]";
    if ( name.size < pref.size ) return false;
    return tolower( getsubstr( name, 0, pref.size ) ) == pref;
}

/*
    Replicates a real CoD clan tag onto a dedicated-server bot via botnav_op_v2
    ("bot_set_clantag_v1", slot, tag). Safely no-ops on older DLLs without the op
    and skips if self.name already begins with "[TAG]" (prevents double tags).
*/
identity_sync_clantag()
{
    if ( !isdefined( self.bot_clantag ) )
    {
        if ( isdefined( self.pers ) && isdefined( self.pers[ "bot_clantag" ] ) )
        {
            self.bot_clantag = self.pers[ "bot_clantag" ];
        }
        else
        {
            lobby = self identity_lobby_lookup();
            if ( isdefined( lobby ) && isdefined( lobby.clantag ) && lobby.clantag != "" )
            {
                self.bot_clantag = lobby.clantag;
                if ( isdefined( self.pers ) ) self.pers[ "bot_clantag" ] = lobby.clantag;
            }
            else if ( isdefined( self.name ) && self.name != "" )
            {
                self.bot_clantag = "";
            }
        }
    }
    if ( !isdefined( self.bot_clantag ) || self.bot_clantag == "" ) return;
    if ( identity_name_has_clantag_prefix( self.name, self.bot_clantag ) ) return;
    if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v2" ] ) )
    {
        [[ level.bot_builtins[ "botnav_op_v2" ] ]]( "bot_set_clantag_v1", self getentitynumber(), self.bot_clantag );
    }
}

/*
    Applies replicated calling card & emblem via setcardtitle/setcardicon (same engine path
    as stock _playercards.gsc::onplayerconnect). Called both in identity_apply() and after
    waittillframeend in identity_sync_scoreboard() so bots always beat stock's connect-frame
    default-row stamp and stay synced across round restarts.
*/
identity_sync_cards( profile )
{
    if ( !isdefined( profile ) ) profile = self identity_profile();
    if ( !isdefined( profile ) ) return;

    trow = identity_parse_row( profile.title, 1 );
    tref = tablelookupbyrow( "mp/cardTitleTable.csv", trow, 0 );
    if ( !isdefined( tref ) || tref == "" || tref == "cardtitle_default" )
    {
        trow = 1;
        tref = "cardtitle_ssdd";
    }
    self setplayerdata( "cardTitle", trow );
    self setcardtitle( tref );

    irow = identity_parse_row( profile.icon, 42 );
    iref = tablelookupbyrow( "mp/cardIconTable.csv", irow, 0 );
    if ( !isdefined( iref ) || iref == "" || iref == "cardicon_default" )
    {
        irow = 42;
        iref = "cardicon_cod4";
    }
    self setplayerdata( "cardIcon", irow );
    self setcardicon( iref );
}

identity_sync_after_connect()
{
    self endon( "disconnect" );
    waittillframeend;
    self identity_sync_scoreboard();
}

/*
    Rebinds a bot's rank/prestige when its effective difficulty tier changes mid-match
    (Own-Team Level, per-team mix, or live difficulty edits) while bots_loadout_rank == -3.
*/
identity_rebind_difficulty()
{
    if ( getdvarint( "bots_loadout_rank" ) != -3 ) return;
    tier = self identity_bot_tier();
    if ( isdefined( self.bot_identity_tier ) && self.bot_identity_tier == tier ) return;

    profile = self identity_profile();
    if ( !isdefined( profile ) ) return;

    maxr = 79;
    if ( isdefined( level.maxrank ) && level.maxrank > 0 ) maxr = level.maxrank;
    profile.mode = -3;
    profile.maximum = maxr;
    profile.prestigeMode = getdvarint( "bots_loadout_prestige" );

    lobby = self identity_lobby_lookup();
    if ( isdefined( lobby ) && ( lobby.tier == "" || lobby.tier == tier ) )
    {
        profile.rank = int( clamp( lobby.rank, 0, maxr ) );
        if ( profile.prestigeMode == -2 )
            profile.prestige = int( clamp( lobby.prestige, 0, 20 ) );
        else
        {
            facts = self identity_humans();
            profile.prestige = identity_prestige_value( profile.prestigeMode, facts.prestige );
        }
    }
    else
    {
        facts_p = 0;
        if ( profile.prestigeMode == -1 )
        {
            facts = self identity_humans();
            facts_p = facts.prestige;
        }
        rolled = identity_roll_bracket( tier, maxr, profile.prestigeMode, facts_p );
        profile.rank = rolled.rank;
        profile.prestige = rolled.prestige;
    }

    profile.xp = maps\mp\gametypes\_rank::getrankinfominxp( profile.rank );
    profile.generation++;
    self.bot_identity_tier = tier;
    self identity_store_profile( profile );
    self identity_sync_scoreboard( profile );
}

identity_apply()
{
    profile = self identity_profile();
    self identity_sync_scoreboard( profile );
    self thread identity_sync_after_connect();
}
