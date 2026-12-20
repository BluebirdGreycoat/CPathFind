// Path request parse (server thread) and neighbor generation
// (worker-safe, no lua_*).

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "path_opts.hpp"
#include "lua_errors.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace cpp {
namespace {

int absindex(lua_State* L, int index)
{
	return (index > 0 || index <= LUA_REGISTRYINDEX)
		? index
		: lua_gettop(L) + index + 1;
}

lua_Number field_number(lua_State* L, int index, const char* name)
{
	lua_getfield(L, index, name);
	if (!lua_isnumber(L, -1)) {
		return luaL_error(L, LERR_EXPECTED_VECTOR_FIELD, name);
	}
	const lua_Number v = lua_tonumber(L, -1);
	lua_pop(L, 1);
	return v;
}

WorldPos check_world_pos(lua_State* L, int index)
{
	luaL_checktype(L, index, LUA_TTABLE);
	const lua_Number nx = field_number(L, index, "x");
	const lua_Number ny = field_number(L, index, "y");
	const lua_Number nz = field_number(L, index, "z");
	const lua_Number lo = static_cast<lua_Number>(
		std::numeric_limits<std::int16_t>::min());
	const lua_Number hi = static_cast<lua_Number>(
		std::numeric_limits<std::int16_t>::max());
	if (nx < lo || nx > hi || ny < lo || ny > hi || nz < lo || nz > hi) {
		luaL_error(L, LERR_WORLDPOS_OUT_OF_RANGE);
	}
	return WorldPos {
		static_cast<std::int16_t>(nx),
		static_cast<std::int16_t>(ny),
		static_cast<std::int16_t>(nz),
	};
}

WorldPos check_named_pos(lua_State* L, int table, const char* name)
{
	lua_getfield(L, table, name);
	if (!lua_istable(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const WorldPos pos = check_world_pos(L, -1);
	lua_pop(L, 1);
	return pos;
}

std::uint16_t optional_u16(lua_State* L, int table, const char* name,
	std::uint16_t def, std::uint16_t lo, std::uint16_t hi)
{
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return def;
	}
	if (!lua_isnumber(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const lua_Number v = lua_tonumber(L, -1);
	lua_pop(L, 1);
	if (v != std::floor(v) || v < static_cast<lua_Number>(lo)
		|| v > static_cast<lua_Number>(hi)) {
		luaL_error(L, LERR_FIELD_OUT_OF_RANGE, name);
	}
	return static_cast<std::uint16_t>(v);
}

std::uint32_t optional_u32(lua_State* L, int table, const char* name,
	std::uint32_t def, std::uint32_t lo, std::uint32_t hi)
{
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return def;
	}
	if (!lua_isnumber(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const lua_Number v = lua_tonumber(L, -1);
	lua_pop(L, 1);
	if (v != std::floor(v) || v < static_cast<lua_Number>(lo)
		|| v > static_cast<lua_Number>(hi)) {
		luaL_error(L, LERR_FIELD_OUT_OF_RANGE, name);
	}
	return static_cast<std::uint32_t>(v);
}

bool optional_bool(lua_State* L, int table, const char* name, bool def)
{
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return def;
	}
	if (!lua_isboolean(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const auto v = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return static_cast<bool>(v);
}

HeuristicKind optional_heuristic(lua_State* L, int table)
{
	lua_getfield(L, table, "heuristic");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return HeuristicKind::Default;
	}
	if (lua_type(L, -1) != LUA_TSTRING) {
		luaL_error(L, LERR_EXPECTED_HEURISTIC);
	}
	const char* s = lua_tostring(L, -1);
	HeuristicKind k = HeuristicKind::Default;
	if (std::strcmp(s, "Manhattan") == 0) {
		k = HeuristicKind::Manhattan;
	} else if (std::strcmp(s, "Chebyshev") == 0) {
		k = HeuristicKind::Chebyshev;
	} else if (std::strcmp(s, "Distance") == 0) {
		k = HeuristicKind::Distance;
	} else {
		luaL_error(L, LERR_UNKNOWN_HEURISTIC);
	}
	lua_pop(L, 1);
	return k;
}

StepCostKind optional_step_cost(lua_State* L, int table)
{
	lua_getfield(L, table, "step_cost");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return StepCostKind::Fixed;
	}
	if (lua_type(L, -1) != LUA_TSTRING) {
		luaL_error(L, LERR_EXPECTED_STEP_COST);
	}
	const char* s = lua_tostring(L, -1);
	StepCostKind k = StepCostKind::Fixed;
	if (std::strcmp(s, "Fixed") == 0) {
		k = StepCostKind::Fixed;
	} else if (std::strcmp(s, "Euclidean") == 0) {
		k = StepCostKind::Euclidean;
	} else {
		luaL_error(L, LERR_UNKNOWN_STEP_COST);
	}
	lua_pop(L, 1);
	return k;
}

float optional_heuristic_weight(lua_State* L, int table)
{
	lua_getfield(L, table, "heuristic_weight");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return kDefaultHeuristicWeight;
	}
	if (!lua_isnumber(L, -1)) {
		luaL_error(L, LERR_EXPECTED_HEURISTIC_WEIGHT);
	}
	const lua_Number v = lua_tonumber(L, -1);
	lua_pop(L, 1);
	if (!std::isfinite(v) || v <= 0) {
		luaL_error(L, LERR_HEURISTIC_WEIGHT_OUT_OF_RANGE);
	}
	return static_cast<float>(v);
}

SidePickKind optional_side_pick(lua_State* L, int table)
{
	lua_getfield(L, table, "side_pick");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return SidePickKind::Cardinality;
	}
	if (lua_type(L, -1) != LUA_TSTRING) {
		luaL_error(L, LERR_EXPECTED_SIDE_PICK);
	}
	const char* s = lua_tostring(L, -1);
	SidePickKind k = SidePickKind::Cardinality;
	if (std::strcmp(s, "Cardinality") == 0) {
		k = SidePickKind::Cardinality;
	} else if (std::strcmp(s, "Alternating") == 0) {
		k = SidePickKind::Alternating;
	} else if (std::strcmp(s, "Min-f") == 0) {
		k = SidePickKind::MinF;
	} else if (std::strcmp(s, "Min-g") == 0) {
		k = SidePickKind::MinG;
	} else {
		luaL_error(L, LERR_UNKNOWN_SIDE_PICK);
	}
	lua_pop(L, 1);
	return k;
}

std::int16_t sat_add_u16(std::int16_t a, std::uint16_t d)
{
	const int v = static_cast<int>(a) + static_cast<int>(d);
	const int hi = static_cast<int>(std::numeric_limits<std::int16_t>::max());
	if (v > hi) {
		return std::numeric_limits<std::int16_t>::max();
	}
	return static_cast<std::int16_t>(v);
}

std::int16_t sat_sub_u16(std::int16_t a, std::uint16_t d)
{
	const int v = static_cast<int>(a) - static_cast<int>(d);
	const int lo = static_cast<int>(std::numeric_limits<std::int16_t>::min());
	if (v < lo) {
		return std::numeric_limits<std::int16_t>::min();
	}
	return static_cast<std::int16_t>(v);
}

AvoidSet optional_avoid_positions(lua_State* L, int table)
{
	lua_getfield(L, table, "avoid_positions");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return {};
	}
	if (!lua_istable(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, "avoid_positions");
	}
	const int n = static_cast<int>(lua_objlen(L, -1));
	AvoidSet avoid;
	avoid.pos.reserve(static_cast<std::size_t>(n));
	for (int i = 1; i <= n; ++i) {
		lua_rawgeti(L, -1, i);
		avoid.pos.push_back(check_world_pos(L, -1));
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
	std::sort(avoid.pos.begin(), avoid.pos.end());
	avoid.pos.erase(std::unique(avoid.pos.begin(), avoid.pos.end()),
		avoid.pos.end());
	return avoid;
}

} // namespace

void fill_search_aabb(PathOpts& opts)
{
	if (opts.search_distance == 0) {
		return;
	}
	const std::uint16_t d = opts.search_distance;
	opts.search_min = WorldPos {
		sat_sub_u16(std::min(opts.start.x, opts.goal.x), d),
		sat_sub_u16(std::min(opts.start.y, opts.goal.y), d),
		sat_sub_u16(std::min(opts.start.z, opts.goal.z), d),
	};
	opts.search_max = WorldPos {
		sat_add_u16(std::max(opts.start.x, opts.goal.x), d),
		sat_add_u16(std::max(opts.start.y, opts.goal.y), d),
		sat_add_u16(std::max(opts.start.z, opts.goal.z), d),
	};
}

const char* heuristic_name(HeuristicKind k)
{
	switch (k) {
	case HeuristicKind::Manhattan:
		return "Manhattan";
	case HeuristicKind::Chebyshev:
		return "Chebyshev";
	case HeuristicKind::Distance:
		return "Distance";
	case HeuristicKind::Default:
	default:
		return "Default";
	}
}

const char* side_pick_name(SidePickKind k)
{
	switch (k) {
	case SidePickKind::Alternating:
		return "Alternating";
	case SidePickKind::MinF:
		return "Min-f";
	case SidePickKind::MinG:
		return "Min-g";
	case SidePickKind::Cardinality:
	default:
		return "Cardinality";
	}
}

bool AvoidSet::contains_sorted(WorldPos p) const
{
	return std::binary_search(pos.begin(), pos.end(), p);
}

PathOpts check_path_request(lua_State* L, int index)
{
	luaL_checktype(L, index, LUA_TTABLE);
	const int table = absindex(L, index);
	PathOpts opts;
	opts.start = check_named_pos(L, table, "start");
	opts.goal = check_named_pos(L, table, "goal");
	opts.max_jump = optional_u16(L, table, "max_jump", kDefaultJumpDrop, 0,
		kMaxJumpDrop);
	opts.max_drop = optional_u16(L, table, "max_drop", kDefaultJumpDrop, 0,
		kMaxJumpDrop);
	opts.path_height = optional_u16(L, table, "path_height",
		kDefaultPathHeight, 1, kMaxPathHeight);
	opts.path_xz = optional_u16(L, table, "path_xz",
		kDefaultPathXZ, 1, kMaxPathXZ);
	opts.dangerous_paths = optional_bool(L, table, "dangerous_paths", false);
	opts.diagonal_paths = optional_bool(L, table, "diagonal_paths", false);
	opts.closed_diagonals = optional_bool(L, table, "closed_diagonals", true);
	opts.closed_verticals = optional_bool(L, table, "closed_verticals", true);
	opts.enable_climbing = optional_bool(L, table, "enable_climbing", false);
	opts.flying_paths = optional_bool(L, table, "flying_paths", false);
	opts.jump_climb = optional_bool(L, table, "jump_climb", true);
	opts.jump_drop = optional_bool(L, table, "jump_drop", true);
	opts.heuristic = optional_heuristic(L, table);
	opts.step_cost = optional_step_cost(L, table);
	opts.heuristic_weight = optional_heuristic_weight(L, table);
	opts.side_pick = optional_side_pick(L, table);
	opts.max_expansions = optional_u32(L, table, "max_expansions",
		kDefaultMaxExpansions, 0,
		std::numeric_limits<std::uint32_t>::max());
	opts.expansions_per_slice = optional_u32(L, table, "expansions_per_slice",
		kDefaultExpansionsPerSlice, 1,
		std::numeric_limits<std::uint32_t>::max());
	opts.search_distance = optional_u16(L, table, "search_distance", 0, 0,
		std::numeric_limits<std::uint16_t>::max());
	opts.avoid = optional_avoid_positions(L, table);
	opts.open_doors = optional_bool(L, table, "open_doors", false);
	opts.pass_doors = optional_bool(L, table, "pass_doors", false);
	fill_search_aabb(opts);
	return opts;
}

} // namespace cpp
