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
#include "find_nodes.hpp"
#include "map_manager.hpp"
#include "vmanip.hpp"
#include "worker.hpp"
#include "macro_common.hpp"

#include <cmath>
#include <limits>
#include <vector>

extern "C" {

static int l_initialize(lua_State* L)
{
	std::size_t n = cpp::kWorkerThreadCount;
	if (lua_gettop(L) >= 1 && lua_isnumber(L, 1)) {
		const lua_Number v = lua_tonumber(L, 1);
		if (v >= 1.0 && v == std::floor(v)
				&& v <= static_cast<lua_Number>(
					std::numeric_limits<std::size_t>::max())) {
			n = static_cast<std::size_t>(v);
		}
	}
	cpp::WorkerManager::instance().start(n);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_shutdown(lua_State* L)
{
	cpp::WorkerManager::instance().stop();
	lua_pushboolean(L, 1);
	return 1;
}

static int l_poll_results(lua_State* L)
{
	std::vector<cpp::JobResult> results = cpp::WorkerManager::instance().drain_results();
	lua_createtable(L, static_cast<int>(results.size()), 0);
	int i = 1;
	for (cpp::JobResult& r : results) {
		lua_createtable(L, 0, 0);
		if (r.to_lua) {
			r.to_lua(L, r.payload.get());
		}
		lua_pushnumber(L, static_cast<lua_Number>(r.job_id));
		lua_setfield(L, -2, "id");
		lua_rawseti(L, -2, i);
		++i;
	}
	return 1;
}

// Library opener.
int luaopen_cpathfind(lua_State* L)
{
	lua_createtable(L, 0, 24);
	lua_pushcfunction(L, l_initialize);
	lua_setfield(L, -2, "initialize");
	lua_pushcfunction(L, l_shutdown);
	lua_setfield(L, -2, "shutdown");
	lua_pushcfunction(L, l_poll_results);
	lua_setfield(L, -2, "poll_results");
	cpp::register_echo(L);
	cpp::register_echo_coro(L);
	cpp::register_vmanip(L);
	cpp::register_map_manager(L);
	cpp::register_cid(L);
	cpp::register_dijkstra(L);
	cpp::register_astar(L);
	cpp::register_biastar(L);
	cpp::register_find_nodes(L);
	return 1;
}

} // extern "C"
