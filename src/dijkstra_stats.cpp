// Lua table for DijkstraStats. Server-thread only (lua_*).

#include "dijkstra_stats.hpp"
#include "l_utils.hpp"

extern "C" {
#include <lua.h>
}

namespace cpp {

void push_stats(lua_State* L, const DijkstraStats& s)
{
	lua_createtable(L, 0, 15);
	set_number_field(L, "open", s.open);
	set_number_field(L, "closed", s.closed);
	set_number_field(L, "heap", s.heap);
	set_number_field(L, "mapblocks", s.mapblocks);
	set_number_field(L, "expansions", s.expansions);
	set_number_field(L, "parks", s.parks);
	set_number_field(L, "need", s.need);
	set_number_field(L, "path_len", s.path_len);
	set_number_field(L, "ms", s.ms);
	set_number_field(L, "work_ms", s.work_ms);
	set_number_field(L, "hits", s.hits);
	set_number_field(L, "misses", s.misses);
	set_number_field(L, "cache_hits", s.cache_hits);
	set_number_field(L, "cache_misses", s.cache_misses);
	set_number_field(L, "last_hits", s.last_hits);
}

} // namespace cpp
