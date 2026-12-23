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
#include <utility>

#include <boost/coroutine2/coroutine.hpp>

namespace cpp {

struct MapJob;

namespace detail {

void report_need_blocks(MapJob& p);
void ensure_need_blocks(MapJob& p);

} // namespace detail

using coro_t = boost::coroutines2::coroutine<void>;
using std::chrono::steady_clock;

struct MapJobResume {};

// Base class for map jobs. Derive your job from this.
// Provides a coroutine stack and compatibility with the job manager.
struct MapJob {
	std::uint32_t work_ms = 0;
	steady_clock::time_point started_at {steady_clock::now()};
	steady_clock::time_point work_slice_t0 {steady_clock::now()};

	virtual ~MapJob() = default;

private:
	friend std::optional<NodeInfo> map_lookup(MapJob&, WorldPos);
	friend const MapBlock* block_lookup(MapJob&, BlockPos);
	friend void detail::ensure_need_blocks(MapJob&);
	friend void detail::report_need_blocks(MapJob&);
	friend void yield_for_blocks(MapJob&);
	friend JobReturn mapjob_worker(MapJob&, MapJobResume*, JobId);
	friend bool have_missing_blocks(MapJob&);
	friend void mark_block_missing(MapJob&, BlockPos);
	friend void ensure_block_cuboid(MapJob&, WorldPos, WorldPos);

	template<class Derived> friend
	void set_mapjob_worker(MapJob& p, void (*call)(Derived&, MapJobResume*));

	MapView view; // TODO: finished job needs a way to report stats.
	std::vector<BlockPos> need_blocks;
	std::unordered_set<BlockPos, BlockPosHash> need_seen;
	std::optional<coro_t::push_type> coroutine;
	coro_t::pull_type* yield = nullptr;
	std::function<void(MapJob&, MapJobResume*)> worker;
};

std::optional<NodeInfo> map_lookup(MapJob& p, WorldPos pos);
const MapBlock* block_lookup(MapJob& p, BlockPos bp);
void mark_block_missing(MapJob& p, BlockPos bp);
void ensure_block_cuboid(MapJob& p, WorldPos wmin, WorldPos wmax);
bool have_missing_blocks(MapJob& p);
void yield_for_blocks(MapJob& p);
JobReturn mapjob_worker(MapJob& p, MapJobResume* d, JobId);

template<class Derived>
void set_mapjob_worker(MapJob& p, void (*call)(Derived&, MapJobResume*))
{
	p.worker = [call](MapJob& p_, MapJobResume*) {
		auto& p = dynamic_cast<Derived&>(p_);
		call(p, nullptr);
	};
}

} // namespace cpp
