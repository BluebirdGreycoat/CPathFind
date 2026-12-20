// Lua table for DijkstraStats. Server-thread only (lua_*).

#include "dijkstra_stats.hpp"

extern "C" {
#include <lua.h>
}

namespace cpp {

void push_stats(lua_State* L, const DijkstraStats& s)
{
	lua_createtable(L, 0, 15);
	lua_pushnumber(L, static_cast<lua_Number>(s.open));
	lua_setfield(L, -2, "open");
	lua_pushnumber(L, static_cast<lua_Number>(s.closed));
	lua_setfield(L, -2, "closed");
	lua_pushnumber(L, static_cast<lua_Number>(s.heap));
	lua_setfield(L, -2, "heap");
	lua_pushnumber(L, static_cast<lua_Number>(s.mapblocks));
	lua_setfield(L, -2, "mapblocks");
	lua_pushnumber(L, static_cast<lua_Number>(s.expansions));
	lua_setfield(L, -2, "expansions");
	lua_pushnumber(L, static_cast<lua_Number>(s.parks));
	lua_setfield(L, -2, "parks");
	lua_pushnumber(L, static_cast<lua_Number>(s.need));
	lua_setfield(L, -2, "need");
	lua_pushnumber(L, static_cast<lua_Number>(s.path_len));
	lua_setfield(L, -2, "path_len");
	lua_pushnumber(L, static_cast<lua_Number>(s.ms));
	lua_setfield(L, -2, "ms");
	lua_pushnumber(L, static_cast<lua_Number>(s.work_ms));
	lua_setfield(L, -2, "work_ms");
	lua_pushnumber(L, static_cast<lua_Number>(s.hits));
	lua_setfield(L, -2, "hits");
	lua_pushnumber(L, static_cast<lua_Number>(s.misses));
	lua_setfield(L, -2, "misses");
	lua_pushnumber(L, static_cast<lua_Number>(s.cache_hits));
	lua_setfield(L, -2, "cache_hits");
	lua_pushnumber(L, static_cast<lua_Number>(s.cache_misses));
	lua_setfield(L, -2, "cache_misses");
	lua_pushnumber(L, static_cast<lua_Number>(s.last_hits));
	lua_setfield(L, -2, "last_hits");
}

} // namespace cpp
