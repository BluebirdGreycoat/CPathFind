#pragma once

#include "map_view.hpp"

#include <vector>
#include <optional>
#include <unordered_set>

#include <boost/coroutine2/coroutine.hpp>

namespace cpp {

using coro_t = boost::coroutines2::coroutine<void>;

struct MapJob {
	MapView view;
	std::vector<BlockPos> need_blocks;
	std::unordered_set<BlockPos, BlockPosHash> need_seen;
	std::optional<coro_t::push_type> coroutine;
	coro_t::pull_type* yield = nullptr;
};

void yield_for_blocks(MapJob& p);

} // namespace cpp
