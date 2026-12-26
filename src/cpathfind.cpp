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
#include "logger.hpp"
#include "map_ingest.hpp"
#include "map_manager.hpp"
#include "vmanip.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "macro_common.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

extern "C" {

static int l_initialize(lua_State* L)
{
	using cpp::lua::absindex;
	luaL_checktype(L, 1, LUA_TTABLE);
	const int table = absindex(L, 1);

	lua_getfield(L, table, "cid");
	auto src = cpp::parse_cid_info(L, -1);
	lua_pop(L, 1);

	cpp::LibraryInit init;
	init.thread_count = cpp::kWorkerThreadCount;
	init.evict_age = cpp::kDefaultEvictAge;

	lua_getfield(L, table, "thread_count");
	if (lua_isnumber(L, -1)) {
		const lua_Number v = lua_tonumber(L, -1);
		if (v >= 1.0 && v == std::floor(v)
				&& v <= static_cast<lua_Number>(
					std::numeric_limits<std::size_t>::max())) {
			init.thread_count = static_cast<std::size_t>(v);
		}
	}
	lua_pop(L, 1);

	lua_getfield(L, table, "timeout");
	if (lua_isnumber(L, -1)) {
		const lua_Number v = lua_tonumber(L, -1);
		if (v >= 0.0 && v == std::floor(v)
				&& v <= static_cast<lua_Number>(
					std::numeric_limits<std::int64_t>::max())) {
			init.evict_age = std::chrono::seconds(
				static_cast<std::int64_t>(v));
		}
	}
	lua_pop(L, 1);

	lua_getfield(L, table, "log_output");
	if (lua_type(L, -1) == LUA_TSTRING) {
		std::size_t len = 0;
		const char* s = lua_tolstring(L, -1, &len);
		if (len > 0) {
			init.log_output = std::string_view(s, len);
		}
	}
	lua_pop(L, 1);

	init.cid = std::move(src);
	cpp::init_library(std::move(init));
	lua_pushboolean(L, 1);
	return 1;
}

static int l_shutdown(lua_State* L)
{
	cpp::shutdown_library();
	lua_pushboolean(L, 1);
	return 1;
}

static void push_poll_results(lua_State* L,
	std::vector<std::unique_ptr<cpp::JobResult>> results)
{
	using cpp::lua::set_number_field;
	lua_createtable(L, static_cast<int>(results.size()), 0);
	int i = 1;
	for (auto& r : results) {
		lua_createtable(L, 0, 0);
		r->to_lua(L);
		cpp::detail::to_lua(L, *r);
		lua_setfield(L, -2, "stats");
		set_number_field(L, "id",
			static_cast<lua_Number>(cpp::detail::job_id(*r)));
		lua_rawseti(L, -2, i);
		++i;
	}
}

static int l_poll(lua_State* L)
{
	using cpp::lua::set_pos_field;
	lua_createtable(L, 0, 2);
	if (!cpp::library_ready()) {
		lua_createtable(L, 0, 0);
		lua_setfield(L, -2, "need_blocks");
		lua_createtable(L, 0, 0);
		lua_setfield(L, -2, "results");
		return 1;
	}
	if (cpp::Logger* log = cpp::Logger::try_instance()) {
		log->maybe_flush();
	}
	const std::vector<cpp::NeedRegion> regions =
		cpp::MapIngest::instance().regions();
	lua_createtable(L, static_cast<int>(regions.size()), 0);
	int i = 1;
	for (const cpp::NeedRegion& region : regions) {
		lua_createtable(L, 0, 2);
		set_pos_field(L, "minp", region.minp);
		set_pos_field(L, "maxp", region.maxp);
		lua_rawseti(L, -2, i);
		++i;
	}
	lua_setfield(L, -2, "need_blocks");
	push_poll_results(L,
		cpp::WorkerManager::instance().drain_results());
	lua_setfield(L, -2, "results");
	return 1;
}

// Library opener.
int luaopen_cpathfind(lua_State* L)
{
	using cpp::lua::set_cfunction;
	lua_createtable(L, 0, 23);
	set_cfunction(L, "initialize", l_initialize);
	set_cfunction(L, "shutdown", l_shutdown);
	set_cfunction(L, "poll", l_poll);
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
