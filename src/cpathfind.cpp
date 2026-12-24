// Lua 5.1 C ABI module. luaopen_cpathfind is the only exported symbol;
// Lua dlopens this .so and calls it on the server lua_State.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "astar.hpp"
#include "biastar.hpp"
#include "cid.hpp"
#include "dijkstra.hpp"
#include "echo.hpp"
#include "echo_coro.hpp"
#include "find_clusters.hpp"
#include "find_nodes.hpp"
#include "find_nodes_adjacent.hpp"
#include "find_nodes_under_air.hpp"
#include "find_walkable_surfaces.hpp"
#include "find_visible_from.hpp"
#include "library.hpp"
#include "map_manager.hpp"
#include "vmanip.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "macro_common.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

extern "C" {

static int l_initialize(lua_State* L)
{
	auto src = cpp::parse_cid_info(L, 3);

	std::size_t n = cpp::kWorkerThreadCount;
	if (lua_gettop(L) >= 1 && lua_isnumber(L, 1)) {
		const lua_Number v = lua_tonumber(L, 1);
		if (v >= 1.0 && v == std::floor(v)
				&& v <= static_cast<lua_Number>(
					std::numeric_limits<std::size_t>::max())) {
			n = static_cast<std::size_t>(v);
		}
	}
	std::chrono::seconds timeout = cpp::kDefaultEvictAge;
	if (lua_gettop(L) >= 2 && lua_isnumber(L, 2)) {
		const lua_Number v = lua_tonumber(L, 2);
		if (v >= 0.0 && v == std::floor(v)
				&& v <= static_cast<lua_Number>(
					std::numeric_limits<std::int64_t>::max())) {
			timeout = std::chrono::seconds(
				static_cast<std::int64_t>(v));
		}
	}
	cpp::init_library(n, timeout, std::move(*src));
	lua_pushboolean(L, 1);
	return 1;
}

static int l_shutdown(lua_State* L)
{
	cpp::shutdown_library();
	lua_pushboolean(L, 1);
	return 1;
}

// TODO: drain_results sees every park from this poll, but this cannot
// coalesce fetches. WorkerManager must not parse need_blocks, and the
// library cannot call VoxelManip:read_from_map. A union of requests
// belongs in Lua globalstep_poll, which already has the result array
// and can talk to the engine, if duplicate ingest is ever a bottleneck.
static int l_poll_results(lua_State* L)
{
	using cpp::lua::set_number_field;
	if (!cpp::library_ready()) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	auto results = cpp::WorkerManager::instance().drain_results();
	lua_createtable(L, static_cast<int>(results.size()), 0);
	int i = 1;
	for (auto& r : results) {
		lua_createtable(L, 0, 0); // TODO: preallocate table size?
		r->to_lua(L);
		cpp::detail::to_lua(L, *r);
		lua_setfield(L, -2, "stats");
		set_number_field(L, "id",
			static_cast<lua_Number>(cpp::detail::job_id(*r)));
		lua_rawseti(L, -2, i);
		++i;
	}
	return 1;
}

// Library opener.
int luaopen_cpathfind(lua_State* L)
{
	using cpp::lua::set_cfunction;
	lua_createtable(L, 0, 23);
	set_cfunction(L, "initialize", l_initialize);
	set_cfunction(L, "shutdown", l_shutdown);
	set_cfunction(L, "poll_results", l_poll_results);
	cpp::register_worker(L);
	cpp::register_echo(L);
	cpp::register_echo_coro(L);
	cpp::register_vmanip(L);
	cpp::register_map_manager(L);
	cpp::register_dijkstra(L);
	cpp::register_astar(L);
	cpp::register_biastar(L);
	cpp::register_find_nodes(L);
	cpp::register_find_nodes_under_air(L);
	cpp::register_find_nodes_adjacent(L);
	cpp::register_find_walkable_surfaces(L);
	cpp::register_find_clusters(L);
	cpp::register_find_visible_from(L);
	return 1;
}

} // extern "C"
