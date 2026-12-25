
#include "map_job.hpp"
#include "stats_table.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "voxel_common.hpp"

extern "C" {
#include <lua.h>
}

#include <cstdint>
#include <cstddef>
#include <span>
#include <vector>
#include <utility>
#include <memory>

#include <boost/container/small_vector.hpp>
#include <boost/coroutine2/coroutine.hpp>
#include <boost/scope_exit.hpp>

namespace cpp {
namespace {

struct MapJobResult : JobResult {
	bool suspended = false;
	std::vector<BlockPos> need_blocks;

	void to_lua(lua_State* L) override
	{
		using namespace lua;
		set_bool_field(L, "suspended", suspended);
		set_block_array_field(L, "need_blocks", need_blocks);
	}
};

} // namespace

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

// Post need_blocks before the coroutine yields. Lua may resume before
// this job is parked; that is safe, not a race.
//
// Why: post_result runs mid-work(), so poll_results can see the payload
// and call resume_job in the same globalstep, before work() returns and
// settle_after_work parks. A resume that only looked in parked_ would
// indeed miss.
//
// What: This posts suspended=true and need_blocks. Park is JobReturn
// after yield(), a separate channel from the Lua payload.
//
// However: loop() inserts the id into in_flight_ before work(). resume_job
// stashes into pending_resume_ while the id is in-flight.
// settle_after_work consumes that stash or parks, then erases
// in_flight_ under jobs_mu_. See WorkerManager::settle_after_work.
//
// Result: if Lua resumes before the job was actually parked, we do not
// have a problem: the resume will be noticed and handled.
//
// TODO: need_seen only dedups inside this job. Two workers that miss
// the same mapblock in one poll each post it. A shared "already
// requested" set so the second parks without listing it would break
// resume: empty need_blocks means time-slice, Lua resumes immediately,
// and the job spins. Union the lists in Lua globalstep_poll instead,
// if duplicate ingest is ever a bottleneck.
void report_need_blocks(MapJob& p)
{
	auto out = std::make_unique<MapJobResult>();
	out->need_blocks = p.need_blocks;
	out->suspended = true;
	post_job_result(std::move(out));
}

} // namespace detail

void yield_for_blocks(MapJob& p)
{
	for (;;) {
		detail::report_need_blocks(p);
		(*p.yield)(); // Job should suspend.
		detail::ensure_need_blocks(p);
		if (p.need_blocks.empty()) {
			return;
		}
	}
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
	boost::container::small_vector<BlockPos, kMapBlockPullInline> positions;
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

// Lua `suspended` vs WorkerManager JobReturn.suspend.
//
// Why: Lua must not learn park/resume from C++ internals or job type; the
// WorkerManager must not parse result payloads. post_result runs mid-work();
// JobReturn is the function's return, so neither layer can derive the other.
//
// What: post_result payloads carry Lua `suspended`; JobReturn.suspend tells
// the WorkerManager whether to park. They are independent channels, set in
// the same work() call.
//
// How: The coroutine posts with suspended=true then yield()s; work() returns
// {suspend=true} because the coroutine is still alive. On the final slice the
// coroutine posts suspended=false and returns; work() returns {}.
JobReturn mapjob_worker(MapJob& p, JobId)
{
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
	return {.suspend = static_cast<bool>(*p.coroutine)};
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

} // namespace cpp
