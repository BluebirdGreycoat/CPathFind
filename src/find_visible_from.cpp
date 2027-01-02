// Stackful-coroutine find-visible-from job. Work runs on the worker
// thread and must not call lua_*. to_lua runs on the server thread from
// poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.
//
// Stage 1 reuses scan_area. Stage 2 emits center or culled face
// origins. Stage 3 nested-DDA raycasts those origins to args.target
// (Extra mips when present; Extra-null is per-voxel occ()) and keeps
// nodes with a clear collision line. liquids uses Extra liquids
// occupancy so non-walkable water occludes. open_nodes / closed_nodes
// strip Extra and use OverrideBoxes when either list has CIDs.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "aabb.hpp"
#include "cid.hpp"
#include "common.hpp"
#include "content_id_list.hpp"
#include "find_visible_from.hpp"
#include "face_rays.hpp"
#include "find_common.hpp"
#include "neighbor_predicates.hpp"
#include "metrics_recorder.hpp"
#include "raycast.hpp"
#include "raycast_nested.hpp"
#include "walkable_boxes.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "lua_errors.hpp"
#include "macro_common.hpp"
#include "map_job.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cpp {
namespace {

using neighbor_predicates::AlwaysHit;
using raycast::OverrideBoxes;
using raycast::WalkableBoxes;
using raycast::WalkableOrLiquidBoxes;
using raycast::emit_center_rays;
using raycast::emit_face_rays;
using raycast::fold_ray_vis;
using raycast::for_each_block_on_segment;
using raycast::ray_clear_nested_many;

struct FindVisibleFromParams : public MapJob {
	WorldPos minp {};
	WorldPos maxp {};
	Vec3f target {};
	bool want_names = false;
	bool face_rays = false;
	bool liquids = false;
	std::vector<std::string> queries;
	std::vector<std::string> open_queries;
	std::vector<std::string> closed_queries;
	ContentIDList open_cids;
	ContentIDList closed_cids;
	std::string error;
	ContentIDList wanted;
	std::vector<GroupQuery> groups;
	std::vector<WorldPos> hits;
	std::vector<std::uint16_t> hit_cids;
	std::vector<Vec3f> origins;
	std::vector<WorldPos> ray_skip;
	std::vector<std::size_t> ray_owner;
	std::vector<WorldPos> visible;
	std::vector<std::uint16_t> visible_cids;
	std::uint32_t candidate_n = 0;
	std::uint32_t match_n = 0;
	MetricsRecorder metrics;

	void fill_stats(StatsTable& t) const override
	{
		MapJob::fill_stats(t);
		t.set("scanned", metrics.scanned());
		t.set("matches", match_n);
		t.set("skipped", metrics.skipped());
		t.set("candidates", candidate_n);
		if (!error.empty()) {
			t.set("error", error);
		}
	}
};

struct FindVisibleFromResult : JobResult {
	bool want_names = false;
	std::vector<WorldPos> positions;
	std::vector<std::uint16_t> cids;

	void to_lua(lua_State* L) override
	{
		using namespace lua;
		set_pos_array_field(L, "positions", positions);
		if (!want_names) {
			return;
		}
		CidLibrary& lib = CidLibrary::instance();
		std::vector<std::string_view> names;
		names.reserve(cids.size());
		for (std::uint16_t cid : cids) {
			names.push_back(lib.name(cid));
		}
		set_string_array_field(L, "names", names);
	}
};

void find_visible_from_post(FindVisibleFromParams& p)
{
	auto out = std::make_unique<FindVisibleFromResult>();
	if (p.error.empty()) {
		out->positions = std::move(p.visible);
		out->want_names = p.want_names;
		if (p.want_names) {
			out->cids = std::move(p.visible_cids);
		}
	}
	post_job_result(std::move(out));
}

void finish_ok(FindVisibleFromParams& p)
{
	find_visible_from_post(p);
}

void finish_error(FindVisibleFromParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	find_visible_from_post(p);
}

void scan_area(FindVisibleFromParams& p)
{
	auto on_hit = [&](std::uint16_t cid, WorldPos pos) {
		p.hits.push_back(pos);
		if (p.want_names) {
			p.hit_cids.push_back(cid);
		}
	};
	auto get = [&p](BlockPos bp) { return snap_lookup(p, bp); };
	scan_area(get, p.minp, p.maxp, p.wanted, p.metrics,
		false, AlwaysHit {}, on_hit);
}

void build_rays(FindVisibleFromParams& p)
{
	if (p.face_rays) {
		p.ray_skip.clear();
		emit_face_rays(p.hits, p.target, &p.origins, &p.ray_owner);
	} else {
		emit_center_rays(p.hits, &p.origins, &p.ray_skip, &p.ray_owner);
	}
}

void ensure_ray_blocks(FindVisibleFromParams& p)
{
	std::unordered_set<BlockPos, BlockPosHash> need;
	for (Vec3f orig : p.origins) {
		for_each_block_on_segment(orig, p.target, [&](BlockPos bp) {
			need.insert(bp);
		});
	}
	BlockPosList list;
	list.reserve(need.size());
	for (BlockPos bp : need) {
		list.push_back(bp);
	}
	ensure_block_list(p, list);
}

void filter_visible(FindVisibleFromParams& p)
{
	if (p.origins.empty()) {
		p.visible.clear();
		p.visible_cids.clear();
		p.match_n = 0;
		return;
	}
	const bool ignore_extra = has_cids(p.open_cids) || has_cids(p.closed_cids);
	auto get = [&p, ignore_extra](BlockPos bp) {
		MapBlockSnap s = snap_lookup(p, bp);
		if (ignore_extra) {
			s.extra = nullptr;
		}
		return s;
	};
	std::vector<char> vis;
	const std::vector<WorldPos>* skip = p.face_rays ? nullptr
		: &p.ray_skip;
	if (ignore_extra) {
		ray_clear_nested_many(p.origins, p.target, get,
			OverrideBoxes { p.open_cids, p.closed_cids, p.liquids },
			&vis, skip, p.liquids);
	} else if (p.liquids) {
		ray_clear_nested_many(p.origins, p.target, get,
			WalkableOrLiquidBoxes {}, &vis, skip, true);
	} else {
		ray_clear_nested_many(p.origins, p.target, get, WalkableBoxes {},
			&vis, skip, false);
	}
	std::vector<char> hit_vis;
	fold_ray_vis(vis, p.ray_owner, p.hits.size(), &hit_vis);
	p.visible.clear();
	p.visible_cids.clear();
	p.visible.reserve(p.hits.size());
	if (p.want_names) {
		p.visible_cids.reserve(p.hits.size());
	}
	for (std::size_t i = 0; i < p.hits.size(); ++i) {
		if (hit_vis[i]) {
			p.visible.push_back(p.hits[i]);
			if (p.want_names) {
				p.visible_cids.push_back(p.hit_cids[i]);
			}
		}
	}
	p.match_n = static_cast<std::uint32_t>(p.visible.size());
}

void find_visible_from_main(FindVisibleFromParams& p)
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
	std::vector<GroupQuery> unused;
	translate_queries(p.open_queries, p.open_cids, unused);
	translate_queries(p.closed_queries, p.closed_cids, unused);
	ensure_block_cuboid(p, p.minp, p.maxp);
	if (have_missing_blocks(p)) {
		yield_for_blocks(p);
	}
	scan_area(p);
	p.candidate_n = static_cast<std::uint32_t>(p.hits.size());
	if (!p.hits.empty()) {
		build_rays(p);
		if (!p.origins.empty()) {
			ensure_ray_blocks(p);
			if (have_missing_blocks(p)) {
				yield_for_blocks(p);
			}
			filter_visible(p);
		}
	}
	finish_ok(p);
}

} // namespace

extern "C" {

static int l_begin_find_visible_from(lua_State* L)
{
	using namespace lua;
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindVisibleFromParams>();
	set_mapjob_worker(*params, find_visible_from_main);
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	sort_aabb(params->minp, params->maxp);
	params->target = check_named_vec3f(L, 1, "target");
	params->want_names = optional_bool(L, 1, "want_names", false);
	params->face_rays = optional_bool(L, 1, "face_rays", false);
	params->liquids = optional_bool(L, 1, "liquids", false);
	if (!copy_named_string_list(L, 1, "nodenames", params->queries)) {
		params->error = kApiMisuse;
	}
	if (!optional_named_string_list(L, 1, "open_nodes", params->open_queries)
			|| !optional_named_string_list(L, 1, "closed_nodes",
				params->closed_queries)) {
		params->error = kApiMisuse;
	}

	std::unique_ptr<MapJob> thunk = std::move(params);
	const PostStatus st = WorkerManager::instance().post_job(
		std::move(thunk), mapjob_worker);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

} // extern "C"

void register_find_visible_from(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "begin_find_visible_from", l_begin_find_visible_from);
}

} // namespace cpp
