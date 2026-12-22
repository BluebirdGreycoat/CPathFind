#pragma once

// Coroutine and job worker plumbing for voxel algorithms.

#include "map_view.hpp"
#include "worker.hpp"

#include <vector>
#include <optional>
#include <unordered_set>
#include <cstdint>
#include <cstddef>
#include <chrono>
#include <functional>

#include <boost/coroutine2/coroutine.hpp>

namespace cpp {

using coro_t = boost::coroutines2::coroutine<void>;
using std::chrono::steady_clock;

struct MapJobResume {};

// Base class for map jobs. Derive your job from this.
// Provides a coroutine stack and compatibility with the job manager.
struct MapJob {
	MapView view;
	std::vector<BlockPos> need_blocks;
	std::unordered_set<BlockPos, BlockPosHash> need_seen;
	std::optional<coro_t::push_type> coroutine;
	coro_t::pull_type* yield = nullptr;
	std::uint32_t work_ms = 0;
	steady_clock::time_point started_at {steady_clock::now()};
	steady_clock::time_point work_slice_t0 {steady_clock::now()};
	std::function<void(MapJob&, MapJobResume*)> worker;

	virtual ~MapJob() = default;
};

void clear_need(MapJob& p);
void yield_for_blocks(MapJob& p);
JobReturn mapjob_worker(MapJob& p, MapJobResume* d, JobId);

} // namespace cpp
