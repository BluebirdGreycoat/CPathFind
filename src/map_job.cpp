
#include "map_job.hpp"
#include "worker.hpp"
#include "l_utils.hpp"

extern "C" {
#include <lua.h>
}

#include <vector>
#include <utility>
#include <memory>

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

} // namespace

void yield_for_blocks(MapJob& p)
{
	for (;;) {
		report_need_blocks(p);
		(*p.yield)(); // Job should suspend.
		ensure_need_blocks(p);
		if (p.need_blocks.empty()) {
			return;
		}
	}
}

} // namespace cpp
