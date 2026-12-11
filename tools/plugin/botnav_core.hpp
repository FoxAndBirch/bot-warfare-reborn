// botnav_core -- the navigation plugin's memory and its route search.
//
// Built to NAV-PLUGIN-INTERFACE.md. Plain C++ with no engine call and no SDK
// type in it, on purpose: the same source is linked into the plugin DLL and into
// botnav_host.exe, so a route computed offline is computed by the code the game
// runs.
//
// THE MODEL. The ground is a lattice of CELLS, `cell` units apart in x and y
// (16). A cell is a place a player hull was SEEN TO STAND: script traced a step
// onto it. Two cells in one lattice column whose floors differ by more than
// `tol` are two floors (a bridge and the street under it). Each cell records,
// for its eight neighbours, what the traced step in that direction found --
// never traced, walked onto a cell, a wall (and how far off), or an edge -- and
// which cell a walked step joined. Joins are ONE-WAY knowledge: a step up 18 and
// a step down 48 are different steps.
//
// So everything here is a statement about what the tracer reported. It is not a
// statement about what a bot can do: a straight hull walk stops at a wall a bot
// slides along, and passes a line a bot is not on (BOT-PATHING.md, "Why a
// scanned shortcut wedges a bot" and the leg audit under it). That is why a
// route is asked for with CLEARANCE and why a leg is pulled straight only
// through solid squares.

#pragma once

#include <bitset>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace botnav {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

// What a traced step found. The numbers are the script interface's and the file's.
// kFell is never traced: a bake writes it into a file. It is a one-way FALL from this
// cell to the cell in to[d] (any column, any lower floor), and walld[d] holds the
// landing's damage in whole health points, 1..99. A drop that does no damage is a
// kWalked join. The search prices a fall by its 3D line plus fall_price x damage and
// refuses it at fall_limit; it is never part of a walk (solid squares, clearance,
// runs, pulls), so a route keeps its edge cell and its landing cell as two points.
// kGlass is never traced either: a step the walk rule passes once a breakable pane is
// gone. to[d] is the first standable cell beyond the pane on the ray along d, orthogonal
// only and at most kMaxPaneReach away (no cell stands within 15 u of an intact pane, so it
// is k >= 1 lattice steps out); walld[d] is the pane's glass piece index, brush+2 - 1, 0..255.
// The search prices it as its 3D line plus glass_price, the time to break it; like a fall it
// is never part of a walk, so a route keeps the cells on both sides of the pane as two
// points, and the walker meets the pane there (the bot's glass act, _bot_glass.gsc).
// kGlassDrop (Underground windows): a pane at a walkway's edge with the
// ground below it. to[d] is the LANDING cell, anywhere, strictly lower and not the source, as a fall's;
// d is orthogonal only, as a pane's; walld[d] is the piece index. Damage-free only (the bake keeps it
// under SAFE_DROP): priced as its 3D line plus glass_price, never part of a walk, two route points.
enum Code : std::uint8_t { kUntraced = 0, kWalked = 1, kWall = 2, kEdge = 3, kFell = 4, kGlass = 5, kGlassDrop = 6 };
constexpr int kMaxFallDamage = 99;   // a landing of 100 or more kills: never written
constexpr float kMaxPaneReach = 64.0f;   // a pane's far cell, centre to centre

// Direction d is (kDX[d], kDY[d]) lattice columns, counter-clockwise from +x.
enum Dir : int { E = 0, NE = 1, N = 2, NW = 3, W = 4, SW = 5, S = 6, SE = 7 };
extern const int kDX[8];
extern const int kDY[8];

// Version 2 (stage (c), NAV-PLUGIN-INTERFACE.md): after the cells, the link stamp and the
// links. Version 1 files still load, with no links.
constexpr std::uint32_t kFileVersion = 2;
// Version 3 (11 maps have glass pieces over 255, bootleg up to 956): version 2
// plus the PANE-PIECE TABLE after the links. The header's npieces (the last 4 bytes, padding before) counts the
// file's code-5/6 steps; then npieces u16, each step's glass piece index 0..65534, in cell order and, within a cell,
// direction 0..7; then a u32 FNV-1a over those u16 bytes; nothing after. Each such step's walld keeps piece & 0xFF,
// and the loader refuses a table whose low byte disagrees with it. A file with no pane step is written as version 2.
constexpr std::uint32_t kPaneFileVersion = 3;
// Version 4 (glass-stack optimization): version 3 with the table holding each pane
// step's PANE SET, every pane a standing body enters on that step (Estate's stacked windows: 2 or 3). Per code-5/6
// step, in the same order: u8 n (1..kMaxPaneSet), then n times (u16 piece 0..65534, i16 aim: the height above the
// step's source floor where that pane is struck, the middle of its overlap with the body's 0..70); then a u32 FNV-1a
// over the table's bytes; nothing after. The header's npieces counts the steps. Each step's walld keeps its FIRST
// piece's low byte. A version-3 or -2 step reads as its one piece at kDefaultPaneAim.
constexpr std::uint32_t kPaneSetFileVersion = 4;
constexpr unsigned kMaxPaneSet = 4;
constexpr std::int16_t kDefaultPaneAim = 50;
// The live glass set's size (RouteOptions::broken): a piece at or past it is priced as intact.
constexpr int kMaxGlassPieces = 2048;
// The step rule a "walked" means: lift 18, sweep to the neighbour, drop 66
// (bot_area_link in _bot_area.gsc). Bump it when that rule changes.
constexpr std::uint32_t kRuleVersion = 1;
constexpr int kMaxRoutePoints = 1024;

// ---- links: the graph's moves the lattice's step rule cannot walk (stage (c))
//
// A one-way move from one cell to another. The script feeds them between the flood
// and its save; the search takes one as one more edge out of its from cell. Kinds are
// the contract's integers; which graph rows become which kind is the script's.
enum LinkKind : std::int32_t { kLinkWalk = 1, kLinkDrop = 2, kLinkJump = 3, kLinkMantle = 4, kLinkLadder = 5 };
constexpr int kMaxLinks = 8192;
// An octile distance is at most this many times the straight line (sqrt(4 - 2 sqrt 2) =
// 1.08239...). A link may cost as little as its straight line, so with links the
// search's bound is divided by this.
constexpr float kOctileOverEuclid = 1.0824f;

struct Link {
    std::int32_t from, to;   // cells
    std::int32_t kind;       // LinkKind
    float cost;              // at least the straight 2D line between the two cells
};
static_assert(sizeof(Link) == 16, "Link is written to the .nav file as it lies in memory");

// Why botnav_link refused, by the contract's words, in this order.
enum LinkRefusal : int { kRefNocell = 0, kRefKind, kRefState, kRefSame, kRefDup, kRefCap, kLinkRefusals };
extern const char* const kLinkRefusalNames[kLinkRefusals];

struct Cell {
    std::int32_t ix, iy;     // lattice column; the cell stands at (ix*cell, iy*cell, z)
    float z;                 // the ground point the hull stood on
    std::int32_t to[8];      // the cell a walked step in that direction joined, or a fall's landing, or -1
    std::uint8_t code[8];    // what that step found
    std::uint8_t walld[8];   // for a wall, how far the hull got in 2D; for a fall, its damage; else 0
    std::int32_t node;       // the waypoint that seeded this cell, or -1
};
static_assert(sizeof(Cell) == 64, "Cell is written to the .nav file as it lies in memory");

struct Params {
    float cell = 16.0f;      // lattice pitch
    float up = 18.0f;        // the tracer's step rule, recorded so a reader knows
    float down = 48.0f;      //   what "walked" meant when the file was made
    float tol = 24.0f;       // floors closer than this in one column are one cell
    float reach = 512.0f;    // a cell further than this (2D) from every seed is not expanded
    std::int32_t nodes = 0;  // level.waypoints.size when the flood ran
    std::int32_t cap = 200000;   // NOT in the file: the flood stops itself here
};

struct FileHeader {
    char magic[4];           // "BNAV"
    std::uint32_t version;   // kFileVersion
    std::uint32_t rule;      // kRuleVersion
    float cell, up, down, tol, reach;
    std::int32_t nodes;
    std::uint32_t ncells, nseeds, capped;
    std::uint32_t fnv;       // FNV-1a over the cell bytes
    char map[64];
    std::uint32_t nlinks;    // version 2: the link records after the stamp; 0 in version 1
    std::uint32_t link_fnv;  // version 2: FNV-1a over the link records
    std::uint32_t npieces;   // version 3: the pane-piece records after the links; ignored before (padding)
};
static_assert(sizeof(FileHeader) == 128, "the .nav header is 128 bytes");
constexpr int kStampBytes = 64;      // version 2: after the cells, NUL-padded

struct Stats {
    int cells = 0, frontier = 0, seeds = 0, capped = 0;
    int puts = 0, joins = 0, walls = 0, edges = 0;
    int rejected = 0;        // a seed off the lattice, a put with no current cell, a bad
                             //   direction or code, a "walked" whose end is not the neighbour
    int seed_dup = 0;        // a waypoint whose seed cell another waypoint already made
    int beyond = 0;          // cells stored and not expanded: further than `reach` from every seed
    int links = 0;           // links stored
    int link_refused[kLinkRefusals] = {};
    int raised = 0;          // links whose cost was raised to the straight line
};

// Planning-only, directed extra adjacency. Cells are exact known ground anchors.
// cost is the supplied geometric connector+program distance, at least the
// straight 2D anchor distance. No LinkKind, serialized row or actor permit.
struct DirectedProgramEdge {
    int from_cell=-1,to_cell=-1;
    float cost=0;
    int damage=0;   // 0..99: the landing's damage (a running flight); priced and limited like a FALL step
};

struct RoutePoint {
    Vec3 p;
    int cell = -1;
    int clear = 0;
    int node = -1;           // the waypoint whose seed cell reaches this cell by the shortest walk
    int kind = 0;            // how the bot gets here from the point before: 0 along cells, else a LinkKind
    int program = -1;        // extra-edge INPUT index; not a LinkKind or executable family reference
    int damage = 0;          // > 0: the point before is a fall's edge and this is its landing, at this damage
    int pane = -1;           // >= 0: a pane stands between the point before and this one; its walld,
                             //   the engine's glass piece index (brush+2 - 1)
};

struct RouteOptions {
    int clear = 2;           // the room asked for, in cells
    bool soft = false;       // false: the contract's strict levels. true: one search, room priced
    float penalty = 1.0f;    // soft only: a step onto a cell costs (1 + penalty * missing clearance)
    bool pull = true;        // false: corners only where the cell path turns
    bool bound = true;       // false: no distance bound (Dijkstra) -- the host's admissibility check
    float bound_scale = 0;   // 0: the rule (1, or 1 / kOctileOverEuclid with links). Anything else
                             //   forces it: the host's control that an overestimating bound is caught
    bool link_room = true;   // soft only. true: a link is priced as clearance 0, (1 + penalty * clear)
                             //   times its cost -- the contract as agreed, option (a). false: a link
                             //   costs what was fed, option (c), the risk being in the fed price.
                             // Open between 28 and c5 until the Rust file measures both.
    float fall_price = 8.0f; // a fall costs its 3D line plus this many units per health point it takes
    int fall_limit = 100;    // a fall is taken only while its damage is below this: the bot's health
    float glass_price = 128.0f;  // a pane costs its step plus this: about the second the glass act takes
    // LIVE GLASS (optimization, glass-live-price): with live_glass, bit p of broken says the engine
    // reads glass piece p (a pane step's walld) broken NOW, and a pane step through it costs its line alone, with
    // no glass_price: there is nothing left to break. The plugin fills both from the engine before each search
    // (botnav_glass_live.hpp); live_glass false prices every pane as intact, the rule before this. Dropping a
    // price only lowers a step's cost, so the search's distance bound, which never counted it, stays a bound.
    bool live_glass = false;
    std::bitset<kMaxGlassPieces> broken{};
};

struct Route {
    bool found = false;
    int from_cell = -1, to_cell = -1;
    int level = -1;          // strict: the clearance level that answered; soft: -1
    float length = 0;        // the cell path's real length, before pulling, no penalty in it
    int cells = 0;           // cells on that path
    int expanded = 0;        // cells the search expanded, all levels together
    int min_clear = 0;       // the smallest clearance on the path, ends excluded
    float below = 0;         // share of the path's length walked onto cells under opts.clear
    bool truncated = false;  // more than kMaxRoutePoints points; the tail was dropped
    float cost = 0;          // what the search paid, penalties included
    int links = 0;           // link legs on the path
    int programs = 0;        // planning-only legs; clearance metrics describe ground anchors
    int falls = 0;           // kFell steps on the path
    int damage = 0;          // their damage, summed
    int panes = 0;           // kGlass steps on the path
    int panes_open = 0;      // of those, the ones through a pane read broken (live_glass): no glass_price paid
    std::vector<RoutePoint> pts;
};

class Nav {
public:
    // ---- the flood: script traces, this remembers
    void begin(const Params& p, const std::string& map);
    bool seed(const Vec3& origin, int node);       // true if it made a new cell
    bool next(Vec3* origin);                       // false: frontier empty, or capped
    void put(int dir, int code, const Vec3& end);
    void finalize();                               // solid squares and clearance
    Stats stats() const;
    // "cells N frontier M joins J capped C rejected R links L linkrefused R2"
    std::string stats_line() const;

    // ---- links (stage (c)), only between begin() and a save()
    // Each end is taken to its cell by the route's end rule (nearest()). `cost` null means
    // "none given": the 3D distance between the two cells. A cost under the straight 2D
    // line between them (or not a finite number) is raised to it and counted. True when
    // stored; otherwise false, `why` says which LinkRefusal, and the refusal is counted.
    bool link(const Vec3& from, const Vec3& to, int kind, const float* cost, int* why);
    // 1..63 characters from A-Z a-z 0-9 _ . - ; stored in the file, never interpreted.
    bool set_stamp(const std::string& text);
    const std::vector<Link>& links() const { return links_; }
    const std::string& stamp() const { return stamp_text_; }
    bool flooding() const { return flooding_; }
    // Certified unbound floor data from a successful nodes0 v2 load, not actor capability.
    bool geometry_only() const { return geometry_only_; }
    std::uint32_t link_checksum() const;
    // The version of the file last loaded or saved; 0 for a flood not yet saved.
    std::uint32_t file_version() const { return file_version_; }
    // A loaded file opened for links again, as if its flood had not been saved: the offline
    // host's `addlinks`. The plugin never calls it -- in the game links come only from a flood.
    void reopen_for_links() { geometry_only_ = false; flooding_ = true; }

    // ---- the file
    bool save(const std::string& path, std::string* err);
    bool load(const std::string& path, std::string* err);
    std::uint32_t checksum() const;
    FileHeader header() const;

    // ---- queries
    int find(int ix, int iy, float z) const;       // the cell in that column on that floor, or -1
    // The cell with the smallest 3D distance among those within 64 u in 2D and in z; -1 if none.
    int nearest(const Vec3& p) const;
    bool solid(int lower_left) const;              // the lattice square with this lower-left cell
    bool interior(int cell) const;                 // all four squares round it are solid
    // A leg the route may return: a straight run of identical walked steps, or a
    // segment every lattice square it crosses is solid and whose squares' corners
    // all have clearance >= floor. A statement about cells, never about a bot.
    bool leg(int a, int b, int floor) const;
    Route route(const Vec3& from, const Vec3& to, const RouteOptions& opts) const;
    // The SAME search, with explicit finite extra edges borrowed only during
    // this call. Results retain indices, not pointers. Caller must retain exact
    // immutable family/connector/epoch/pins alongside those input indices.
    // Malformed edges refuse the entire call. No cache or wire registers it.
    Route route_programs(const Vec3& from, const Vec3& to, const RouteOptions& opts,
                         const std::vector<DirectedProgramEdge>& programs) const;
    // THE EARLY REFUSAL. Whether the search CAN find cell b from cell a with these program edges and
    // this fall limit, answered without searching. The search's last pass lets every cell in (strict level 0, or soft),
    // so it finds b exactly when b is reachable over walked joins, panes, glass drops and links (always open) plus falls
    // and program edges whose damage is under fall_limit. Built once per edge set (a fingerprint with the floor's own):
    // the strongly connected components of the always-open graph, and the condensed graph with every other crossing
    // labelled by its damage; a query is then a walk over the components. route_programs refuses an unreachable goal
    // with the search's own empty result, so a refused search no longer runs to exhaustion once per strict level.
    bool reachable(const std::vector<DirectedProgramEdge>& programs, int a, int b, int fall_limit) const;
    // The last build's size, for the hosts: components and condensed edges (0, 0 before the first build).
    std::pair<int, int> reach_size() const { return {static_cast<int>(reach_.head.size()), static_cast<int>(reach_.to.size())}; }

    const std::vector<Cell>& cells() const { return cells_; }
    const Params& params() const { return params_; }
    const std::string& map() const { return map_; }
    bool loaded() const { return !cells_.empty(); }
    int clearance(int cell) const { return clear_.empty() ? 0 : clear_[cell]; }
    // kFell steps in the loaded file; 0 for a flood, which never makes one.
    int falls() const { return falls_; }
    // kGlass steps in the loaded file; 0 for a flood.
    int panes() const { return panes_; }
    // The glass piece a code-5/6 step from cell in direction d crosses: the version-3 table's entry, else walld.
    // For a version-4 floor, the first piece of the step's set.
    int pane_piece(int cell, int d) const;
    // Every pane the step enters, with its aim height (version 4); one piece at kDefaultPaneAim for a version-2/3
    // pane step; empty for a step that is no pane step.
    std::vector<std::pair<std::uint16_t, std::int16_t>> pane_set(int cell, int d) const;
    // A pane step the live glass reads open: EVERY piece of its set broken (opts.live_glass, opts.broken).
    bool pane_open(int cell, int d, const RouteOptions& opts) const;
    // The waypoint whose seed cell reaches this cell by the shortest walk along joins;
    // -1 only in a file with no seeds. Derived at finalize, not stored in the file.
    int near_node(int cell) const { return near_node_.empty() ? -1 : near_node_[cell]; }
    Vec3 origin(int cell) const;

private:
    int snap(float v) const;
    int add(int ix, int iy, float z);
    void rebuild_columns();
    int walked(int cell, int dir) const {
        const Cell& c = cells_[cell];
        return c.code[dir] == kWalked ? c.to[dir] : -1;
    }
    struct ProgramGraph;
    bool search(int a, int b, int level, const RouteOptions& opts, int* expanded,
                const ProgramGraph* programs) const;
    Route route_search(const Vec3& from, const Vec3& to, const RouteOptions& opts,
                       const ProgramGraph* programs) const;
    struct Reach {
        bool built = false;
        std::uint64_t key = 0;
        std::vector<int> comp;                     // per cell: its component of the always-open graph
        std::vector<int> head, next, to, damage;   // the condensed graph; damage -1: always open, else the edge's damage
        std::vector<unsigned> seen;                // per component: the query generation that reached it
        std::vector<int> queue;
        unsigned gen = 0;
    };
    mutable Reach reach_;
    std::uint64_t reach_key(const std::vector<DirectedProgramEdge>& programs) const;
    void reach_build(const std::vector<DirectedProgramEdge>& programs, std::uint64_t key) const;
    bool run(int a, int b) const;
    bool through_squares(int a, int b, int floor) const;
    Vec3 origin_of(int ix, int iy, float z) const;
    void rebuild_links();                          // the per-cell chains, from links_

    Params params_;
    std::string map_;
    std::vector<Cell> cells_;
    std::vector<int> next_in_col_;                 // other floors of the same column
    std::unordered_map<std::uint64_t, int> col_head_;
    std::deque<int> frontier_;
    std::vector<Vec3> seeds_;
    int current_ = -1;
    Stats stats_;
    std::vector<std::uint8_t> solid_;              // per cell: the square it is lower-left of
    std::vector<std::uint8_t> clear_;
    std::vector<std::int32_t> near_node_;

    std::vector<Link> links_;
    std::vector<std::int32_t> link_first_;         // per cell: its first outgoing link, or -1
    std::vector<std::int32_t> link_next_;          // per link: the next one out of the same cell
    std::string stamp_text_;
    bool flooding_ = false;                        // between begin() and a save()
    bool geometry_only_ = false;                   // cleared by load attempts or mutation
    std::uint32_t file_version_ = 0;
    int falls_ = 0;                                // kFell steps, counted at load
    int panes_ = 0;                                // kGlass steps, counted at load
    // version 3: each code-5/6 step's piece, keyed cell * 8 + d; empty for versions 1 and 2 (piece = walld)
    std::unordered_map<std::uint32_t, std::uint16_t> pieces_;
    // version 4: each code-5/6 step's pane set, keyed cell * 8 + d; empty for versions 1 to 3
    std::unordered_map<std::uint32_t, std::vector<std::pair<std::uint16_t, std::int16_t>>> sets_;

    // search scratch, reused between routes; a generation stamp saves clearing it
    mutable std::vector<float> g_;
    mutable std::vector<int> parent_;
    mutable std::vector<std::uint8_t> pdir_;
    mutable std::vector<std::int32_t> plink_;      // the link that reached a cell, or -1
    mutable std::vector<std::int32_t> pprogram_;   // directed-program input index, or -1
    mutable std::vector<std::uint8_t> pfall_;      // the damage of the fall that reached a cell, or 0
    mutable std::vector<std::int32_t> ppane_;      // the piece of the pane step that reached a cell, or -1
    mutable std::vector<std::uint32_t> stamp_;
    mutable std::uint32_t gen_ = 0;
};

}  // namespace botnav
