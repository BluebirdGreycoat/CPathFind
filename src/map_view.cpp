// Per-job MapBlock window. Lives on JobItem params. No lua_*.

#include "map_view.hpp"
#include "map_manager.hpp"

#include <cstddef>
#include <span>

#include <boost/container/small_vector.hpp>

namespace cpp {

// Job-local MapBlock window.
//
// Why: a parked pathfind cannot keep voxels on the C++ stack, and
// MapManager may evict or replace snapshots while the job is parked.
// The job holds shared_ptrs so eviction cannot free in-use blocks, and
// first-sighting freeze keeps walkability and Extra stable under a live
// A* heap. The view is not shared across jobs, so it has no mutex.
//
// What: blocks_ is the job's map of BlockPos to MapBlockRef. Extra is
// whatever the pull saw; later janitor installs do not update this view.
// last_pos_/last_block_/last_extra_ skip the hash when a job stays in
// one 16^3. add_block ignores null and does not replace. ensure pulls
// from MapManager on a local miss. The span overload pulls every miss
// under one lock. index, block, extra, and snap only read the view.
//
// How: work() on a given job is never concurrent with itself
// (WorkerManager in_flight_). Parked params are untouched. pull_block
// and pull_blocks take MapManager's mutex; voxel reads and
// CidLibrary::get happen after that lock is dropped. last_block_ and
// last_extra_ are pointers into map-owned shared_ptrs; the view never
// erases entries.

void MapView::remember(BlockPos pos, const MapBlockRef& ref)
{
	last_pos_ = pos;
	last_block_ = ref.block.get();
	last_extra_ = ref.extra.get();
}

void MapView::add_block(BlockPos pos, MapBlockRef ref)
{
	if (!ref.block) {
		return;
	}
	const auto [it, inserted] = blocks_.emplace(pos, std::move(ref));
	if (!inserted) {
		return;
	}
	remember(pos, it->second);
}

bool MapView::ensure(BlockPos pos)
{
	if (block(pos)) {
		return true;
	}
	MapBlockRef pulled = MapManager::instance().pull_block(pos);
	if (!pulled.block) {
		++cache_stats_.cache_misses;
		return false;
	}
	++cache_stats_.cache_hits;
	add_block(pos, std::move(pulled));
	return true;
}

MapBlockPtrs MapView::ensure(std::span<const BlockPos> positions)
{
	MapBlockPtrs out;
	out.resize(positions.size());
	BlockPosList need;
	boost::container::small_vector<std::size_t, kMapBlockPullInline> need_i;
	for (std::size_t i = 0; i < positions.size(); ++i) {
		const BlockPos pos = positions[i];
		const auto it = blocks_.find(pos);
		if (it != blocks_.end()) {
			if (last_block_ && last_pos_ == pos) {
				++cache_stats_.last_hits;
			} else {
				remember(pos, it->second);
			}
			out[i] = it->second;
			continue;
		}
		need.push_back(pos);
		need_i.push_back(i);
	}
	if (need.empty()) {
		return out;
	}
	MapBlockPtrs pulled = MapManager::instance().pull_blocks(need);
	for (std::size_t j = 0; j < need.size(); ++j) {
		if (!pulled[j].block) {
			++cache_stats_.cache_misses;
			continue;
		}
		++cache_stats_.cache_hits;
		add_block(need[j], pulled[j]);
		out[need_i[j]] = std::move(pulled[j]);
	}
	return out;
}

std::optional<NodeInfo> MapView::index(WorldPos pos)
{
	const MapBlock* blk = block(world_to_block(pos));
	if (!blk) {
		++cache_stats_.misses;
		return std::nullopt;
	}
	++cache_stats_.hits;
	const MapNode& node = blk->node(
		world_local(pos.x), world_local(pos.y), world_local(pos.z));
	NodeInfo info;
	info.cid = node.param0;
	info.param2 = node.param2;
	info.flags.bits = CidLibrary::instance().get(node.param0);
	return info;
}

MapBlockSnap MapView::snap(BlockPos pos)
{
	if (last_block_ && last_pos_ == pos) {
		++cache_stats_.last_hits;
		return MapBlockSnap { last_block_, last_extra_ };
	}
	const auto it = blocks_.find(pos);
	if (it == blocks_.end()) {
		return {};
	}
	remember(pos, it->second);
	return MapBlockSnap { last_block_, last_extra_ };
}

const MapBlock* MapView::block(BlockPos pos)
{
	return snap(pos).block;
}

const MapBlockExtra* MapView::extra(BlockPos pos)
{
	return snap(pos).extra;
}

void fill_stats(const MapView& v, StatsTable& t)
{
	t.set("mapblocks", static_cast<std::uint32_t>(v.blocks_.size()));
	t.set("hits", v.cache_stats_.hits);
	t.set("misses", v.cache_stats_.misses);
	t.set("cache_hits", v.cache_stats_.cache_hits);
	t.set("cache_misses", v.cache_stats_.cache_misses);
	t.set("last_hits", v.cache_stats_.last_hits);
}

} // namespace cpp
