#pragma once

// Dijkstra job stats, posted on every result including suspends.
// push_stats is server-thread only (lua_*).

#include <cstdint>

struct lua_State;

namespace cpp {

struct DijkstraStats {
	std::uint32_t open = 0;
	std::uint32_t closed = 0;
	std::uint32_t heap = 0;
	std::uint32_t expansions = 0;
	std::uint32_t path_len = 0;
	std::uint32_t ms = 0;
	std::uint32_t work_ms = 0;
};

void push_stats(lua_State* L, const DijkstraStats& s);

} // namespace cpp
