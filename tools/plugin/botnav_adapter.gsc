// botnav_adapter.gsc -- the loose adapter of the navigation plugin.
//
// NOT part of the mod and never inside the iwd. It is installed to
// storage/iw5/scripts/mp/ ONLY together with the DLL that registers these names, by the
// queue's plugin job, and removed with it. The game compiles it from source at load, never
// through gsc-tool, which does not know these names.
//
// LEFT BEHIND WITHOUT ITS DLL THIS FILE STOPS EVERY MAP FROM LOADING, gameplay game
// included: a call to a builtin nobody registered restarts the map load forever (verified
// the spike). Nobody places it by hand.
//
// It holds no logic: one line a builtin, so the mod can call the plugin through
// level.bot_builtins behind isdefined and stay loadable without it. The names are c5's,
// exactly as the DLL registers them (NAV-PLUGIN-INTERFACE.md).

init()
{
	level.bot_builtins[ "botnav_poly_project" ] = ::pq1;
	level.bot_builtins[ "botnav_poly_route" ] = ::pq2;
	level.bot_builtins[ "botnav_poly_next" ] = ::pq3;
	level.bot_builtins[ "botnav_poly_why" ] = ::pq8;
	level.bot_builtins[ "botnav_flood_begin" ] = ::do_botnav_flood_begin;
	level.bot_builtins[ "botnav_flood_seed" ] = ::do_botnav_flood_seed;
	level.bot_builtins[ "botnav_flood_next" ] = ::do_botnav_flood_next;
	// one generic native call for modules that answer on botnav_flood_next ops (botchat, weapondata):
	// four params always, the unused ones undefined
	level.bot_builtins[ "botnav_op_v1" ] = ::do_botnav_op_v1;
	// the same call, wider: op plus 18, the unused ones undefined. 19 parameters
	// is the widest function the game's own compiler is known to take (stock _createfx.gsc createfx_showorigin).
	// A call wider than its wrapper loses its extra arguments (OP_checkclearparams; botwarfare/tools/callshape.py).
	level.bot_builtins[ "botnav_op_v2" ] = ::do_botnav_op_v2;
	level.bot_builtins[ "botnav_flood_put" ] = ::do_botnav_flood_put;
	level.bot_builtins[ "botnav_flood_stats" ] = ::do_botnav_flood_stats;
	level.bot_builtins[ "botnav_flood_save" ] = ::do_botnav_flood_save;
	level.bot_builtins[ "botnav_route" ] = ::do_botnav_route;
	level.bot_builtins[ "botnav_route_clear" ] = ::do_botnav_route_clear;
	level.bot_builtins[ "botnav_route_nodes" ] = ::do_botnav_route_nodes;
	level.bot_builtins[ "botnav_info" ] = ::do_botnav_info;
	level.bot_builtins[ "botnav_link" ] = ::do_botnav_link;
	level.bot_builtins[ "botnav_link_stamp" ] = ::do_botnav_link_stamp;
	level.bot_builtins[ "botnav_route_kinds" ] = ::do_botnav_route_kinds;
}

do_botnav_flood_begin( cell, up, down, tol, reach, nodes )
{
	return botnav_flood_begin( cell, up, down, tol, reach, nodes );
}

do_botnav_flood_seed( origin, node )
{
	return botnav_flood_seed( origin, node );
}

do_botnav_flood_next()
{
	return botnav_flood_next();
}

do_botnav_op_v1( op, a, b, c )
{
	return botnav_flood_next( op, a, b, c );
}

do_botnav_op_v2( op, a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r )
{
	return botnav_flood_next( op, a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r );
}

do_botnav_flood_put( dir, code, end )
{
	botnav_flood_put( dir, code, end );
}

do_botnav_flood_stats()
{
	return botnav_flood_stats();
}

do_botnav_flood_save()
{
	return botnav_flood_save();
}

// soft: absent or 1 the priced search, 0 the strict levels. penalty: the soft search's price
// for a step short of room, default 1.0 -- a taste number for how wide bots swing. An
// argument the caller leaves undefined is passed on as undefined, which the DLL reads as
// its default.
do_botnav_route( from, to, clear, soft, penalty, context )
{
	return botnav_route( from, to, clear, soft, penalty, context );
}

do_botnav_route_clear()
{
	return botnav_route_clear();
}

do_botnav_route_nodes()
{
	return botnav_route_nodes();
}

do_botnav_info()
{
	return botnav_info();
}

// Stage (c): the graph's moves joined into the cells. cost may be left undefined: the DLL
// then takes the 3D distance between the two cells.
do_botnav_link( from, to, kind, cost )
{
	return botnav_link( from, to, kind, cost );
}

do_botnav_link_stamp( text )
{
	return botnav_link_stamp( text );
}

do_botnav_route_kinds()
{
	return botnav_route_kinds();
}

pq1( pos, radius )
{
	return botnav_poly_project( pos, radius );
}

pq2( from, to, opts, avoid )
{
	return self botnav_poly_route( from, to, opts, avoid );
}

pq3( pos, vel, ahead )
{
	return self botnav_poly_next( pos, vel, ahead );
}

pq8()
{
	return botnav_poly_why();
}
