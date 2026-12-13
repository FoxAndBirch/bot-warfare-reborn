/* pIW5 terminal engine interface (native shell).
   gsctool isolates botaction / botangles / botmovement / botremoteangles / botstop to this module. */
#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

/* Thin effect-sink key actuator for native brain decisions. */
engine_brain_key( action )
{
    if ( !isdefined( action ) ) return false;
    if ( action != "+activate" && action != "-activate" &&
         action != "+frag" && action != "-frag" &&
         action != "+smoke" && action != "-smoke" &&
         action != "+ads" && action != "-ads" &&
         action != "+fire" && action != "-fire" &&
         action != "+melee" && action != "-melee" &&
         action != "+gocrouch" && action != "-gocrouch" &&
         action != "+goprone" && action != "-goprone" &&
         action != "+gostand" && action != "-gostand" &&
         action != "+sprint" && action != "-sprint" &&
         action != "+remote" && action != "-remote" &&
         action != "+reload" && action != "-reload" ) return false;
    self botaction( action );
    return true;
}

engine_brain_remote( pitch, yaw )
{
    self botremoteangles( pitch, yaw );
    return true;
}

engine_brain_angles( angles )
{
    if ( !isdefined( angles ) ) return false;
    self botangles( angles[ 0 ], angles[ 1 ], angles[ 2 ] );
    return true;
}

engine_brain_move( fwd, right )
{
    self botmovement( int( fwd ), int( right ) );
    return true;
}

engine_stop( p )
{
    if ( !self bot_bootstrap_live( p ) ) return false;
    p.used = true;
    self botstop();
    return true;
}
