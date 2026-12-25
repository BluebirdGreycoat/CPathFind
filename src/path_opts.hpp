#pragma once

// Shared pathfind request fields and neighbor generation.
// PathOpts is parsed from Lua on the server thread, then stored on
// Dijkstra/A* job params for the job lifetime. Lua table parse is
// server-thread only (lua_*).

#include "mapblock.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

struct lua_State;

namespace cpp {

constexpr std::uint16_t kDefaultJumpDrop = 1;
constexpr std::uint16_t kDefaultPathHeight = 1;
constexpr std::uint16_t kDefaultPathXZ = 1;
constexpr float kDefaultHeuristicWeight = 1.f;
constexpr std::uint32_t kDefaultMaxExpansions = 50000;
constexpr std::uint32_t kDefaultExpansionsPerSlice = 4096;
constexpr std::uint16_t kMaxJumpDrop = 32;
constexpr std::uint16_t kMaxPathHeight = 16;
constexpr std::uint16_t kMaxPathXZ = 16;
constexpr std::uint16_t kMaxClimbCells = 2;
// Flat 8-dir plus 4 cardinals per Y offset in [-max_drop, -1] U [1, max_jump].
constexpr std::size_t kMaxGroundNeighbors =
	8 + 4 * (static_cast<std::size_t>(kMaxJumpDrop)
		+ static_cast<std::size_t>(kMaxJumpDrop))
			+ static_cast<std::size_t>(kMaxClimbCells);
// 3^3 minus origin: 6 faces, 12 edges, 8 corners.
constexpr std::size_t kMaxAirNeighbors = 26;
constexpr std::size_t kMaxNeighbors =
	(kMaxGroundNeighbors > kMaxAirNeighbors)
		? kMaxGroundNeighbors : kMaxAirNeighbors;

enum class HeuristicKind : std::uint8_t {
	Default,
	Manhattan,
	Chebyshev,
	Distance,
};

enum class StepCostKind : std::uint8_t {
	Fixed,
	Euclidean,
};

// Bidirectional A* only: which OPEN to expand next, then min-f on that
// side. Omit is Cardinality (Pohl). A* / Dijkstra parse and ignore.
enum class SidePickKind : std::uint8_t {
	Cardinality,
	Alternating,
	MinF,
	MinG,
};

const char* heuristic_name(HeuristicKind k);
const char* side_pick_name(SidePickKind k);

// Sorted unique WorldPos. Empty is the unused-job fast path.
struct AvoidSet {
	std::vector<WorldPos> pos;

	bool contains(WorldPos p) const
	{
		return !pos.empty() && contains_sorted(p);
	}
	bool contains_sorted(WorldPos p) const;
};

struct PathOpts {
	WorldPos start;
	WorldPos goal;
	std::uint16_t max_jump = kDefaultJumpDrop;
	std::uint16_t max_drop = kDefaultJumpDrop;
	std::uint16_t path_height = kDefaultPathHeight;
	std::uint16_t path_xz = kDefaultPathXZ;
	bool dangerous_paths = false;
	bool diagonal_paths = false;
	// When diagonal_paths is on, skip same-Y diagonals whose two
	// adjacent body columns both fail valid_standable.
	// Default on: only specialized uses want closed-corner squeezes.
	bool closed_diagonals = true;
	// Works whether diagonal_paths is on or off. Disables pathing through
	// vertically-challenged drops/jumps that block body cells. Default on:
	// very few use-cases for intentional vertical squeezes.
	bool closed_verticals = true;
	bool enable_climbing = false;
	bool jump_climb = true;
	bool jump_drop = true;
	// Exclusive with the ground lattice: collect_neighbors emits a
	// 6-dir or 26-dir unit neighborhood instead of jump/drop/climb.
	// probe() uses probe_air only; expand skips jump/drop vertical
	// gates and uses air_corner_gate when closed_diagonals is on.
	bool flying_paths = false;
	// Geometric A* h. Omit (Default) keeps neighborhood auto.
	// A* reverts an inadmissible name to Default.
	HeuristicKind heuristic = HeuristicKind::Default;
	// Fixed: every neighbor costs 1. Euclidean: 3D length of the
	// WorldPos delta (cardinal 1, face diagonal sqrt(2), jump
	// (1,3,0) ~3.16). Omit is Fixed.
	StepCostKind step_cost = StepCostKind::Fixed;
	// Weighted A*: f = g + heuristic_weight * h. Omit is 1
	// (classic A*). Dijkstra ignores it. Must be finite and > 0.
	float heuristic_weight = kDefaultHeuristicWeight;
	// Bidirectional A* direction-selection. Omit is Cardinality.
	// A* and Dijkstra ignore it.
	SidePickKind side_pick = SidePickKind::Cardinality;
	// Hard cap on fully resolved closes. Omit is 50000.
	std::uint32_t max_expansions = kDefaultMaxExpansions;
	// Expansions before yielding the pool thread. Omit is 4096.
	// yield_slice requeues inside WorkerManager; Lua is not involved.
	std::uint32_t expansions_per_slice = kDefaultExpansionsPerSlice;
	// Luanti searchdistance: padding around AABB(start, goal).
	// Omit / 0: unlimited (no cuboid prune). 1: box is the AABB.
	std::uint16_t search_distance = 0;
	// Min/max precalculated based on `search_distance`, not Lua parameters.
	WorldPos search_min {};
	WorldPos search_max {};
	// Exact nodes that fail walkable, body, and climb. Omit / empty:
	// no extra blocked cells. Lua field avoid_positions.
	AvoidSet avoid;
	bool open_doors = false;
	bool pass_doors = false;
};

// Rebuild search_min/search_max from start/goal and search_distance.
// No-op when search_distance is 0. Worker-safe (no lua_*).
void fill_search_aabb(PathOpts& opts);

// Table at index: required start/goal, optional jump/drop/height/bools.
PathOpts check_path_request(lua_State* L, int index);

// Optional body-size and dangerous_paths. Does not require start/goal.
// Used by find_walkable_surfaces. Other PathOpts fields stay at defaults.
void fill_surface_opts(lua_State* L, int index, PathOpts& opts);

} // namespace cpp
