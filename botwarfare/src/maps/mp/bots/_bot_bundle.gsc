/* Made by tools/bundle_row.py from tools/playtest_bundle.json. Don't edit it by hand: change the JSON and run the tool.
   The "Tactical bundle" row (bots_tactical_bundle, 1 by default). _bot.gsc calls bundle_start() at each map start, after
   the settings' defaults. Only 1 does anything: each switch in the list becomes 1, whatever it was, even over --set.
   Anything else sets nothing, and it turns no part off either. So going back to 0 needs the session to end and START
   GAME again. Tests that need exact switches have to send 0. Empty until the JSON's list is locked (list_locked). */
bundle_start()
{
    if ( getdvar( "bots_tactical_bundle" ) != "1" ) return;
    bundle_on( "bots_trade_gap" );
    bundle_on( "bots_route_split" );
    bundle_on( "bots_attack_roles" );
    bundle_on( "bots_corner_pace" );
    bundle_on( "bots_lost_sight" );
    bundle_on( "bots_belief_motion" );
    bundle_on( "bots_room_check" );
    bundle_on( "bots_view_hold" );
}

bundle_on( name )
{
    setdvar( name, 1 );
    maps\mp\bots\_bot_utility::BotBuiltinPrintConsole( "Tactical bundle: " + name + " is now " + getdvar( name ) );
}
