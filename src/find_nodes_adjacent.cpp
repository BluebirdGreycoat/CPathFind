// Stackful-coroutine find-nodes-adjacent job. Work runs on the worker
// thread and must not call lua_*. to_lua runs on the server thread from
// poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.
//
// Scan, CID membership, covering-block ensure, and result to_lua live in
// find_common. This package keeps job/Lua wiring and passes Adjacent so
// a wanted CID counts only if any cardinal neighbor is in nearby. Lua
// copies nodenames and nearby as-is; name/group -> CID runs on the
// worker.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "common.hpp"
#include "content_id_list.hpp"
#include "find_nodes_adjacent.hpp"
#include "find_common.hpp"
#include "neighbor_predicates.hpp"
#include "metrics_recorder.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "lua_errors.hpp"
#include "macro_common.hpp"
#include "map_job.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cpp {
namespace {

using neighbor_predicates::Adjacent;

struct FindAdjacentParams : public MapJob {
	WorldPos minp {};
	WorldPos maxp {};
	bool all_positions = false;
	bool counts_only = false;
	std::vector<std::string> queries;
	std::vector<std::string> nearby_queries;
	std::string error;
	ContentIDList wanted;
	ContentIDList nearby;
	std::vector<FindHit> hits;
	std::vector<GroupQuery> groups;
	std::vector<GroupQuery> nearby_groups;
	MetricsRecorder metrics;

	void fill_stats(StatsTable& t) const override
	{
		MapJob::fill_stats(t);
		t.set("scanned", metrics.scanned());
		t.set("matches", metrics.matches());
		t.set("skipped", metrics.skipped());
		if (!error.empty()) {
			t.set("error", error);
		}
	}
};

void find_adjacent_post(FindAdjacentParams& p)
{
	auto out = std::make_unique<FindResult>();
	if (p.error.empty()) {
		out->all_positions = p.all_positions && !p.counts_only;
		out->counts_only = p.counts_only;
		out->groups = p.groups;
		if (!p.counts_only) {
			out->hits = std::move(p.hits);
		}
		copy_wanted_counts(p.wanted, out->counts);
	}
	post_job_result(std::move(out));
}

void finish_ok(FindAdjacentParams& p)
{
	find_adjacent_post(p);
}

void finish_error(FindAdjacentParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	find_adjacent_post(p);
}

// Per-mapblock sparse scan of the AABB, grown by one node on all six
// sides so Adjacent can read cardinal neighbors (including faces
// outside the search box). Missing cache entries go into need_blocks
// for one park.
void ensure_coverage(FindAdjacentParams& p)
{
	WorldPos emin = p.minp;
	WorldPos emax = p.maxp;
	const auto lo = std::numeric_limits<MapInt>::min();
	const auto hi = std::numeric_limits<MapInt>::max();
	if (emin.x > lo) {
		--emin.x;
	}
	if (emin.y > lo) {
		--emin.y;
	}
	if (emin.z > lo) {
		--emin.z;
	}
	if (emax.x < hi) {
		++emax.x;
	}
	if (emax.y < hi) {
		++emax.y;
	}
	if (emax.z < hi) {
		++emax.z;
	}
	ensure_block_cuboid(p, emin, emax);
}

void scan_area(FindAdjacentParams& p)
{
	auto on_hit = [&](std::uint16_t cid, WorldPos pos) {
		p.hits.push_back(FindHit { cid, pos });
	};
	auto get = [&p](BlockPos bp) { return snap_lookup(p, bp); };

	if (p.nearby.compact()) {
		scan_area(get, p.minp, p.maxp, p.wanted, p.metrics,
			p.counts_only, Adjacent<true> { &p.nearby }, on_hit);
	}
	else {
		scan_area(get, p.minp, p.maxp, p.wanted, p.metrics,
			p.counts_only, Adjacent<false> { &p.nearby }, on_hit);
	}
}

void find_adjacent_main(FindAdjacentParams& p)
{
	if (!p.error.empty()) {
		finish_error(p);
		return;
	}
	if (aabb_volume(p.minp, p.maxp) > kMaxWorkingVolume) {
		p.error = kApiMisuse;
		finish_error(p);
		return;
	}
	translate_queries(p.queries, p.wanted, p.groups);
	translate_queries(p.nearby_queries, p.nearby, p.nearby_groups);
	ensure_coverage(p);
	if (have_missing_blocks(p)) {
		yield_for_blocks(p);
	}
	scan_area(p);
	finish_ok(p);
}

} // namespace

extern "C" {

static int l_begin_find_nodes_adjacent(lua_State* L)
{
	using namespace lua;
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindAdjacentParams>();
	set_mapjob_worker(*params, find_adjacent_main);
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	sort_aabb(params->minp, params->maxp);
	if (!copy_named_string_list(L, 1, "nodenames", params->queries)
		|| !copy_named_string_list(L, 1, "nearby", params->nearby_queries)) {
		params->error = kApiMisuse;
	}
	params->all_positions = optional_bool(L, 1, "all_positions", false);
	params->counts_only = optional_bool(L, 1, "counts_only", false);

	std::unique_ptr<MapJob> thunk = std::move(params);
	const PostStatus st = WorkerManager::instance().post_job(
		std::move(thunk), mapjob_worker);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

} // extern "C"

void register_find_nodes_adjacent(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "begin_find_nodes_adjacent", l_begin_find_nodes_adjacent);
}

} // namespace cpp
