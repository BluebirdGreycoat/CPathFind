
#include "map_job.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "voxel_common.hpp"

extern "C" {
#include <lua.h>
}

#include <chrono>
#include <cstdint>
#include <cstddef>
#include <vector>
#include <utility>
#include <memory>

#include <boost/coroutine2/coroutine.hpp>
#include <boost/scope_exit.hpp>

namespace cpp {
namespace {

struct MapJobResult {
	bool suspended = false;
	std::vector<BlockPos> need_blocks;
};

void result_to_lua(lua_State* L, MapJobResult& r)
{
	lua_pushboolean(L, r.suspended);
	lua_setfield(L, -2, "suspended");
	push_block_array(L, r.need_blocks);
	lua_setfield(L, -2, "need_blocks");
}

} // namespace

namespace detail {

void ensure_need_blocks(MapJob& p)
{
	std::vector<BlockPos> still;
	for (BlockPos bp : p.need_blocks) {
		if (!p.view.ensure(bp)) {
			still.push_back(bp);
		}
	}
	p.need_blocks = std::move(still);
	p.need_seen.clear();
	for (BlockPos bp : p.need_blocks) {
		p.need_seen.insert(bp);
	}
}

void report_need_blocks(MapJob& p)
{
	auto out = std::make_unique<MapJobResult>();
	out->need_blocks = p.need_blocks;
	out->suspended = true;
	WorkerManager::instance().post_result(std::move(out), result_to_lua);
	// TODO: Question. What happens if Lua picks up the result we just posted,
	// and then calls the resume-job function **before** we have actually told
	// the worker manager that we need to be suspended? Race condition!? If this
	// is indeed the case, the only solution would be to find a way to tell the
	// worker manager to suspend the job **before** it posts the message to Lua!
	// Maybe we need a `post_result_and_suspend` function? `suspend_with_result`?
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
	BlockPos bmin = world_to_block(wmin);
	BlockPos bmax = world_to_block(wmax);
	p.need_blocks.clear();
	p.need_seen.clear();
	for_each_block_cuboid(bmin, bmax, [&](BlockPos bp) {
		if (!p.view.ensure(bp)) {
			if (p.need_seen.insert(bp).second) {
				p.need_blocks.push_back(bp);
			}
		}
	});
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
JobReturn mapjob_worker(MapJob& p, MapJobResume*, JobId)
{
	// Keep track of how long we've been running for this timeslice.
	p.work_slice_t0 = steady_clock::now();
	BOOST_SCOPE_EXIT_ALL(&p) {
		const auto dt = steady_clock::now() - p.work_slice_t0;
		p.work_ms += static_cast<std::uint32_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(dt)
				.count());
	};

	if (!p.coroutine) {
		// The params struct is a heap object and its address never dangles.
		// However, we must NOT capture any function locals by reference.
		// Emplace coroutine into the std::optional on first job initialization.
		p.coroutine.emplace([&p](coro_t::pull_type& source) {
			p.yield = &source; // So the yield function can find it later.
			p.worker(p, nullptr);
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
