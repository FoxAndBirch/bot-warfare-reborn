/* Inert in raw source; shipping staging alone introduces callers. */
ensure_default( name, value )
{
    if ( getdvar( name ) == "" ) setdvar( name, value );
}
