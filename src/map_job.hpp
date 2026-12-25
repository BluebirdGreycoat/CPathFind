#pragma once

// Coroutine and job worker plumbing for voxel algorithms.

#include "map_view.hpp"
#include "stats_table.hpp"
#include "worker.hpp"

#include <vector>
#include <optional>
#include <span>
#include <unordered_set>
#include <cstdint>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

#include <boost/coroutine2/coroutine.hpp>

namespace cpp {

struct MapJob;

namespace detail {

void ensure_need_blocks(MapJob& p);

} // namespace detail

using coro_t = boost::coroutines2::coroutine<void>;

// Base class for map jobs. Derive your job from this.
// Provides a coroutine stack and compatibility with the job manager.
struct MapJob {
	virtual ~MapJob() = default;

	virtual void fill_stats(StatsTable& t) const;

private:
	friend std::optional<NodeInfo> map_lookup(MapJob&, WorldPos);
	friend const MapBlock* block_lookup(MapJob&, BlockPos);
	friend MapBlockSnap snap_lookup(MapJob&, BlockPos);
	friend void detail::ensure_need_blocks(MapJob&);
	friend void yield_for_blocks(MapJob&);
	friend void yield_slice(MapJob&);
	friend JobReturn mapjob_worker(MapJob&, JobId);
	friend bool have_missing_blocks(MapJob&);
	friend void mark_block_missing(MapJob&, BlockPos);
	friend void ensure_block_cuboid(MapJob&, WorldPos, WorldPos);
	friend void ensure_block_list(MapJob&, std::span<const BlockPos>);
	friend void fill_stats(const MapJob&, StatsTable&);

	template<class Derived> friend
	void set_mapjob_worker(MapJob& p, void (*call)(Derived&));

	MapView view;
	std::vector<BlockPos> need_blocks;
	std::unordered_set<BlockPos, BlockPosHash> need_seen;
	std::optional<coro_t::push_type> coroutine;
	coro_t::pull_type* yield = nullptr;
	std::function<void(MapJob&)> worker;
	JobId job_id = 0;
	bool park_map = false;
};

void fill_stats(const MapJob& p, StatsTable& t);
std::optional<NodeInfo> map_lookup(MapJob& p, WorldPos pos);
const MapBlock* block_lookup(MapJob& p, BlockPos bp);
MapBlockSnap snap_lookup(MapJob& p, BlockPos bp);
void mark_block_missing(MapJob& p, BlockPos bp);
void ensure_block_cuboid(MapJob& p, WorldPos wmin, WorldPos wmax);
void ensure_block_list(MapJob& p, std::span<const BlockPos> blocks);
bool have_missing_blocks(MapJob& p);
void yield_for_blocks(MapJob& p);
void yield_slice(MapJob& p);
JobReturn mapjob_worker(MapJob& p, JobId);

template<class Derived>
void set_mapjob_worker(MapJob& p, void (*call)(Derived&))
{
	static_assert(std::is_base_of_v<MapJob, Derived>);
	p.worker = [call](MapJob& p_) {
		auto& p = dynamic_cast<Derived&>(p_);
		call(p);
	};
}

} // namespace cpp
