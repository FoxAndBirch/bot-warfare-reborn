// botnav_poly_tu.cpp -- /EHsc pure-math TU for polygon navmesh parsing and A* routing
// (AreaFile::parse, Planner::route_projected, steer, route_next, build_line_start_nodes).
// Zero SEH, zero Windows/Plutonium/engine headers.

#define BOTNAV_USE_SPLIT_TU 1
#define BOTNAV_TU_POLY_IMPL 1

#include "botnav_common.hpp"
#include "botnav_poly.hpp"
