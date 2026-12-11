// Shipping-stage data only. Raw generated weapon source never calls this module.
// The stage supplies the original compile-time ctor CODEPOS, never a name lookup.
// V3 preserves exact C9/C16, K15/K16, T11 widths and original typed numeric lexemes.
// Source/model verified only; retail float(string) precision/type/cache proof remains required.
operand_number( token )
{
    if ( !isdefined( token ) || !isstring( token ) || token.size < 2 || token.size > 49 ) return undefined;
    kind = getsubstr( token, 0, 1 );
    if ( kind != "I" && kind != "F" ) return undefined;
    text = getsubstr( token, 1, token.size ); at = 0;
    if ( getsubstr( text, 0, 1 ) == "-" ) at = 1;
    if ( at >= text.size ) return undefined;
    point = -1; ep = -1; digits = 0; ch = "";
    for ( i = at; i < text.size; i++ )
    {
        ch = getsubstr( text, i, i + 1 );
        if ( ch == "." )
        {
            if ( kind != "F" || point != -1 ) return undefined;
            point = i;
        }
        else if ( ch == "e" || ch == "E" )
        {
            if ( kind != "F" || digits < 1 ) return undefined;
            ep = i; break;
        }
        else
        {
            if ( !issubstr( "0123456789", ch ) ) return undefined;
            digits++;
        }
    }
    if ( kind == "I" )
    {
        if ( point != -1 || digits < 1 || digits > 9 ||
             ( digits > 1 && getsubstr( text, at, at + 1 ) == "0" ) ) return undefined;
        return int( text ); // -0 is the original integer-zero spelling.
    }
    stop = text.size;
    if ( ep != -1 ) stop = ep;
    if ( point != -1 )
    {
        if ( point <= at || point >= stop - 1 ||
             ( point > at + 1 && getsubstr( text, at, at + 1 ) == "0" ) ) return undefined;
    }
    else if ( ep == -1 ) return undefined;
    if ( ep != -1 )
    {
        before = ep;
        if ( point != -1 ) before = point;
        if ( before != at + 1 || getsubstr( text, at, at + 1 ) == "0" ) return undefined;
        start = ep + 1; sign = 1;
        if ( start >= text.size ) return undefined;
        ch = getsubstr( text, start, start + 1 );
        if ( ch == "+" || ch == "-" )
        {
            if ( ch == "-" ) sign = -1;
            start++;
        }
        if ( text.size - start < 1 || text.size - start > 3 ) return undefined;
        for ( i = start; i < text.size; i++ )
            if ( !issubstr( "0123456789", getsubstr( text, i, i + 1 ) ) ) return undefined;
        exponent = int( getsubstr( text, start, text.size ) ) * sign;
        if ( exponent < -324 || exponent > 38 ) return undefined;
    }
    value = float( text );
    // Producer preflights exact finite F32; this also rejects a nonfinite result.
    // Literal-vs-string exponent, signed-zero and underflow bits need native proof.
    if ( !isdefined( value ) || value != value || abs( value ) > 340282346638528859811704183484516925440.0 ) return undefined;
    return value;
}

operand_row( packed, family, count, other, other_count )
{
    if ( !isdefined( packed ) || !isstring( packed ) || packed.size < 1 || packed.size > 1024 ) return undefined;
    fields = strtok( packed, "|" );
    if ( fields.size < 2 ) return undefined;
    if ( fields[ 0 ] != family )
    {
        if ( !isdefined( other ) || fields[ 0 ] != other ) return undefined;
        count = other_count;
    }
    if ( fields.size != count + 2 ) return undefined;
    joined = fields[ 0 ];
    for ( i = 1; i < fields.size; i++ ) joined += "|" + fields[ i ];
    if ( joined != packed ) return undefined; // strtok must not hide an empty field
    mask = operand_number( "I" + fields[ 1 ] ); limit = 1;
    for ( i = 0; i < count; i++ ) limit *= 2;
    if ( !isdefined( mask ) || fields[ 1 ].size > 5 || getsubstr( fields[ 1 ], 0, 1 ) == "-" || mask < 0 || mask >= limit ) return undefined;
    out = []; value = undefined; bit = 1; kind = "I";
    for ( i = 0; i < count; i++ )
    {
        kind = "I";
        if ( ( mask & bit ) != 0 ) kind = "F";
        value = operand_number( kind + fields[ i + 2 ] ); bit *= 2;
        if ( !isdefined( value ) ) return undefined;
        out[ i ] = value;
    }
    return out;
}

bot_cal_row( ctor, packed )
{
    if ( !isdefined( ctor ) ) return undefined;
    row = operand_row( packed, "C9", 9, "C16", 16 );
    if ( !isdefined( row ) ) row = operand_row( packed, "C17", 17, "C18", 18 ); // + zoom; + two-shot reach
    if ( !isdefined( row ) ) return undefined;
    if ( row.size == 9 )
        return [[ ctor ]]( row[ 0 ], row[ 1 ], row[ 2 ], row[ 3 ], row[ 4 ], row[ 5 ], row[ 6 ], row[ 7 ], row[ 8 ] );
    if ( row.size == 18 )
        return [[ ctor ]]( row[ 0 ], row[ 1 ], row[ 2 ], row[ 3 ], row[ 4 ], row[ 5 ], row[ 6 ], row[ 7 ], row[ 8 ], row[ 9 ], row[ 10 ], row[ 11 ], row[ 12 ], row[ 13 ], row[ 14 ], row[ 15 ], row[ 16 ], row[ 17 ] );
    if ( row.size == 17 )
        return [[ ctor ]]( row[ 0 ], row[ 1 ], row[ 2 ], row[ 3 ], row[ 4 ], row[ 5 ], row[ 6 ], row[ 7 ], row[ 8 ], row[ 9 ], row[ 10 ], row[ 11 ], row[ 12 ], row[ 13 ], row[ 14 ], row[ 15 ], row[ 16 ] );
    return [[ ctor ]]( row[ 0 ], row[ 1 ], row[ 2 ], row[ 3 ], row[ 4 ], row[ 5 ], row[ 6 ], row[ 7 ], row[ 8 ], row[ 9 ], row[ 10 ], row[ 11 ], row[ 12 ], row[ 13 ], row[ 14 ], row[ 15 ] );
}

bot_weapondata_kickrow( ctor, packed )
{
    if ( !isdefined( ctor ) ) return undefined;
    row = operand_row( packed, "K15", 15, "K16", 16 );
    if ( !isdefined( row ) ) return undefined;
    if ( row.size == 16 )
        return [[ ctor ]]( row[ 0 ], row[ 1 ], row[ 2 ], row[ 3 ], row[ 4 ], row[ 5 ], row[ 6 ], row[ 7 ], row[ 8 ], row[ 9 ], row[ 10 ], row[ 11 ], row[ 12 ], row[ 13 ], row[ 14 ], row[ 15 ] );
    return [[ ctor ]]( row[ 0 ], row[ 1 ], row[ 2 ], row[ 3 ], row[ 4 ], row[ 5 ], row[ 6 ], row[ 7 ], row[ 8 ], row[ 9 ], row[ 10 ], row[ 11 ], row[ 12 ], row[ 13 ], row[ 14 ] );
}

bot_weapondata_timerow( ctor, packed )
{
    if ( !isdefined( ctor ) ) return undefined;
    row = operand_row( packed, "T11", 11 );
    if ( !isdefined( row ) ) return undefined;
    return [[ ctor ]]( row[ 0 ], row[ 1 ], row[ 2 ], row[ 3 ], row[ 4 ], row[ 5 ], row[ 6 ], row[ 7 ], row[ 8 ], row[ 9 ], row[ 10 ] );
}

