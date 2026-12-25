// Stackful-coroutine find-clusters job. Work runs on the worker
// thread and must not call lua_*. to_lua runs on the server thread from
// poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.
//
// Scan lives in find_common. Clustering is cluster_hits then
// filter_clusters. This package keeps job/Lua wiring. Lua copies
// nodenames as-is; name/group -> CID runs on the worker.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "common.hpp"
#include "cluster.hpp"
#include "content_id_list.hpp"
#include "find_clusters.hpp"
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
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cpp {
namespace {

using neighbor_predicates::AlwaysHit;

struct FindClustersParams : public MapJob {
	WorldPos minp {};
	WorldPos maxp {};
	bool counts_only = false;
	std::uint32_t min_size = 1;
	std::uint32_t max_size = std::numeric_limits<std::uint32_t>::max();
	std::vector<std::string> queries;
	std::string error;
	ContentIDList wanted;
	std::vector<FindHit> hits;
	std::vector<GroupQuery> groups;
	std::vector<Cluster> clusters;
	std::uint32_t cluster_n = 0;
	MetricsRecorder metrics;

	void fill_stats(StatsTable& t) const override
	{
		MapJob::fill_stats(t);
		t.set("scanned", metrics.scanned());
		t.set("matches", metrics.matches());
		t.set("skipped", metrics.skipped());
		t.set("clusters", cluster_n);
		if (!error.empty()) {
			t.set("error", error);
		}
	}
};

struct FindClustersResult : JobResult {
	bool counts_only = false;
	std::vector<WorldPos> positions;
	std::vector<Cluster> clusters;

	void to_lua(lua_State* L) override;
};

void FindClustersResult::to_lua(lua_State* L)
{
	using namespace lua;
	const int result_i = absindex(L, -1);

	int pos_i = 0;
	std::unordered_map<WorldPos, int, WorldPosHash> idx;
	if (!counts_only) {
		pos_i = push_table(L, static_cast<int>(positions.size()), 0);
		int i = 0;
		for (WorldPos p : positions) {
			push_xyz(L, p.x, p.y, p.z);
			dup_rawseti(L, pos_i, ++i);
			lua_pop(L, 1);
			idx[p] = i;
		}
	}

	const int clusters_i = push_table(L,
		static_cast<int>(clusters.size()), 0);
	int id = 0;
	for (const auto& c : clusters) {
		const int n = static_cast<int>(c.nodes.size());
		const int narr = counts_only ? 0 : n;
		const int cluster_i = push_table(L, narr, 2);
		set_number_field(L, "count", static_cast<lua_Number>(n));
		if (counts_only) {
			set_pos_field(L, "centroid", c.centroid);
		} else {
			int j = 0;
			for (WorldPos p : c.nodes) {
				lua_rawgeti(L, pos_i, idx[p]);
				lua_rawseti(L, cluster_i, ++j);
			}
			lua_rawgeti(L, pos_i, idx[c.centroid]);
			lua_setfield(L, cluster_i, "centroid");
		}
		lua_rawseti(L, clusters_i, ++id);
	}
	set_field(L, result_i, "clusters");
	if (pos_i != 0) {
		set_field(L, result_i, "positions");
	}
}

void find_clusters_post(FindClustersParams& p)
{
	auto out = std::make_unique<FindClustersResult>();
	if (p.error.empty()) {
		out->counts_only = p.counts_only;
		if (!p.counts_only) {
			out->positions.reserve(p.hits.size());
			for (const auto& hit : p.hits) {
				out->positions.push_back(hit.pos);
			}
		}
		out->clusters = std::move(p.clusters);
	}
	post_job_result(std::move(out));
}

void finish_ok(FindClustersParams& p)
{
	find_clusters_post(p);
}

void finish_error(FindClustersParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	find_clusters_post(p);
}

void scan_area(FindClustersParams& p)
{
	auto on_hit = [&](std::uint16_t cid, WorldPos pos) {
		p.hits.push_back(FindHit { cid, pos });
	};
	auto get = [&p](BlockPos bp) { return snap_lookup(p, bp); };
	// Always collect hits: stage 2 needs the set. counts_only only
	// drops member positions in to_lua.
	scan_area(get, p.minp, p.maxp, p.wanted, p.metrics,
		false, AlwaysHit {}, on_hit);
}

void find_clusters_main(FindClustersParams& p)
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
	ensure_block_cuboid(p, p.minp, p.maxp);
	if (have_missing_blocks(p)) {
		yield_for_blocks(p);
	}
	scan_area(p);
	std::vector<WorldPos> hits;
	hits.reserve(p.hits.size());
	for (const auto& hit : p.hits) {
		hits.push_back(hit.pos);
	}
	p.clusters = cluster_hits(hits);
	filter_clusters(&p.clusters, ClusterFilter { p.min_size, p.max_size });
	p.cluster_n = static_cast<std::uint32_t>(p.clusters.size());
	finish_ok(p);
}

} // namespace

extern "C" {

static int l_begin_find_clusters(lua_State* L)
{
	using namespace lua;
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindClustersParams>();
	set_mapjob_worker(*params, find_clusters_main);
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	sort_aabb(params->minp, params->maxp);
	if (!copy_named_string_list(L, 1, "nodenames", params->queries)) {
		params->error = kApiMisuse;
	}
	params->counts_only = optional_bool(L, 1, "counts_only", false);
	params->min_size = optional_u32(L, 1, "min_size", 1, 1,
		std::numeric_limits<std::uint32_t>::max());
	params->max_size = optional_u32(L, 1, "max_size",
		std::numeric_limits<std::uint32_t>::max(), 1,
		std::numeric_limits<std::uint32_t>::max());

	std::unique_ptr<MapJob> thunk = std::move(params);
	const PostStatus st = WorkerManager::instance().post_job(
		std::move(thunk), mapjob_worker);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

} // extern "C"

void register_find_clusters(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "begin_find_clusters", l_begin_find_clusters);
}

} // namespace cpp
