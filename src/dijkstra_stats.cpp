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
	set_number_field(L, "expansions", s.expansions);
	set_number_field(L, "path_len", s.path_len);
	set_number_field(L, "ms", s.ms);
	set_number_field(L, "work_ms", s.work_ms);
}

} // namespace cpp
