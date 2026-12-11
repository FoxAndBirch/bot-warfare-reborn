// SOURCE PILOT ONLY. Constructor-generated ASCII schema, <=90 bytes, eight fields.
// Value types are passed untouched. Use the same GSC string + value operation.
// Arrays passed to GSC functions are copied: return/rebind the augmented array.
append8( fields, schema, a0, a1, a2, a3, a4, a5, a6, a7 )
{
    if ( !isdefined( schema ) || !isstring( schema ) || schema.size > 90 ) return fields;
    labels = []; cursor = 0;
    for ( i = 0; i < 8; i++ )
    {
        start = cursor;
        while ( cursor < schema.size && getsubstr( schema, cursor, cursor + 1 ) != ":" ) cursor++;
        if ( cursor == start || cursor >= schema.size ) return fields;
        n = int( getsubstr( schema, start, cursor ) ); cursor++;
        if ( n < 0 || cursor + n > schema.size ) return fields;
        prefix = "";
        if ( n > 0 ) prefix = getsubstr( schema, cursor, cursor + n );
        labels[ i ] = prefix; cursor += n;
    }
    if ( cursor != schema.size ) return fields;
    values = [];
    values[ 0 ] = a0; values[ 1 ] = a1; values[ 2 ] = a2; values[ 3 ] = a3;
    values[ 4 ] = a4; values[ 5 ] = a5; values[ 6 ] = a6; values[ 7 ] = a7;
    for ( i = 0; i < 8; i++ ) fields[ fields.size ] = labels[ i ] + values[ i ];
    return fields;
}
