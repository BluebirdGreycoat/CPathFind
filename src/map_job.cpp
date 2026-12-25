
#include "map_job.hpp"
#include "map_ingest.hpp"
#include "stats_table.hpp"
#include "voxel_common.hpp"

#include <cstdint>
#include <cstddef>
#include <span>
#include <vector>
#include <utility>

#include <boost/coroutine2/coroutine.hpp>

namespace cpp {

namespace detail {

void ensure_need_blocks(MapJob& p)
{
	const MapBlockPtrs pulled = p.view.ensure(p.need_blocks);
	std::vector<BlockPos> still;
	still.reserve(p.need_blocks.size());
	for (std::size_t i = 0; i < p.need_blocks.size(); ++i) {
		if (!pulled[i]) {
			still.push_back(p.need_blocks[i]);
		}
	}
	p.need_blocks = std::move(still);
	p.need_seen.clear();
	for (BlockPos bp : p.need_blocks) {
		p.need_seen.insert(bp);
	}
}

} // namespace detail

// Park until MapIngest has the missing mapblocks.
//
// Why: workers cannot fetch from the engine. The wait list goes to
// MapIngest so overlapping jobs share one VoxelManip; Lua never sees
// a suspended job result.
//
// What: request() skips already-cached BlockPos. If nothing remains,
// return without yielding. Otherwise park_map so settle_after_work
// parks until resume_job. After resume, ensure leftover misses and
// loop if a drop raced the push.
//
// How: MapIngest::on_pushed / regions call WorkerManager::resume_job.
// pending_resume_ covers resume-before-park. See settle_after_work.
void yield_for_blocks(MapJob& p)
{
	for (;;) {
		if (p.need_blocks.empty()) {
			return;
		}
		if (!MapIngest::instance().request(p.job_id, p.need_blocks)) {
			return;
		}
		p.park_map = true;
		(*p.yield)();
		detail::ensure_need_blocks(p);
		if (p.need_blocks.empty()) {
			return;
		}
	}
}

void yield_slice(MapJob& p)
{
	p.park_map = false;
	(*p.yield)();
}

bool have_missing_blocks(MapJob& p)
{ return !p.need_blocks.empty(); }

void mark_block_missing(MapJob& p, BlockPos bp)
{
	if (p.need_seen.insert(bp).second) {
		p.need_blocks.push_back(bp);
	}
}

void ensure_block_cuboid(MapJob& p, WorldPos wmin, WorldPos wmax)
{
	BlockPosList positions;
	for_each_block_cuboid(world_to_block(wmin), world_to_block(wmax),
		[&](BlockPos bp) { positions.push_back(bp); });
	ensure_block_list(p, positions);
}

void ensure_block_list(MapJob& p, std::span<const BlockPos> blocks)
{
	p.need_blocks.clear();
	p.need_seen.clear();
	const MapBlockPtrs pulled = p.view.ensure(blocks);
	for (std::size_t i = 0; i < blocks.size(); ++i) {
		if (!pulled[i]) {
			if (p.need_seen.insert(blocks[i]).second) {
				p.need_blocks.push_back(blocks[i]);
			}
		}
	}
}

void fill_stats(const MapJob& p, StatsTable& t)
{
	p.fill_stats(t);
}

void MapJob::fill_stats(StatsTable& t) const
{
	t.set("need", static_cast<std::uint32_t>(need_blocks.size()));
}

// Map-wait park vs time-slice requeue.
//
// Why: need-block waits must park until MapIngest resume_job; time-slices
// should yield the pool thread without Lua. Completions still post their
// own JobResult; parks do not.
//
// What: park_map is set by yield_for_blocks and cleared at the start of
// this slice and by yield_slice. JobReturn.suspend means the coroutine
// is still alive; park means wait for resume_job.
//
// How: yield_for_blocks registers with MapIngest then yield()s;
// yield_slice only yield()s. settle_after_work requeues !park.
JobReturn mapjob_worker(MapJob& p, JobId id)
{
	p.job_id = id;
	p.park_map = false;
	StatsScope view_scope(p.view);
	StatsScope job_scope(p);
	if (!p.coroutine) {
		// The params struct is a heap object and its address never dangles.
		// However, we must NOT capture any function locals by reference.
		// Emplace coroutine into the std::optional on first job initialization.
		p.coroutine.emplace([&p](coro_t::pull_type& source) {
			p.yield = &source; // So the yield function can find it later.
			p.worker(p);
		});
	}
	(*p.coroutine)(); // Run coroutine until finish or yield.
	if (!*p.coroutine) {
		return {};
	}
	return {.suspend = true, .park = p.park_map};
}

std::optional<NodeInfo> map_lookup(MapJob& p, WorldPos pos)
{
	if (auto info = p.view.index(pos)) {
		return info;
	}
	const BlockPos bp = world_to_block(pos);
	if (!p.view.ensure(bp)) {
		mark_block_missing(p, bp);
		return std::nullopt;
	}
	return p.view.index(pos);
}

const MapBlock* block_lookup(MapJob& p, BlockPos bp)
{
	return p.view.block(bp);
}

MapBlockSnap snap_lookup(MapJob& p, BlockPos bp)
{
	return p.view.snap(bp);
}

} // namespace cpp
