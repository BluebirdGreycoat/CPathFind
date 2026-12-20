#pragma once

// Bidirectional A* job stats, posted on every result including suspends.
// Combined across both searches. push_stats is server-thread only (lua_*).

#include <cstdint>

struct lua_State;

namespace cpp {

struct BiAStarStats {
	std::uint32_t open = 0;
	std::uint32_t closed = 0;
	std::uint32_t heap = 0;
	std::uint32_t mapblocks = 0;
	std::uint32_t expansions = 0;
	std::uint32_t parks = 0;
	std::uint32_t need = 0;
	std::uint32_t path_len = 0;
	std::uint32_t ms = 0;
	std::uint32_t work_ms = 0;
	std::uint32_t hits = 0;
	std::uint32_t misses = 0;
	std::uint32_t cache_hits = 0;
	std::uint32_t cache_misses = 0;
	std::uint32_t last_hits = 0;
};

void push_stats(lua_State* L, const BiAStarStats& s);

} // namespace cpp
