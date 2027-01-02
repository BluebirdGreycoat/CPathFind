// Stackful-coroutine bulk-raycast job. Work runs on the worker
// thread and must not call lua_*. to_lua runs on the server thread from
// poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function.
//
// Each ray is origin + direction with a Euclidean max distance, either
// args.distance for every ray or a packed per-ray max. Optional
// args.position packs only dirs. Dirs are normalized on the worker.
// directions_are_positions treats packed dx,dy,dz as world endpoints
// and uses |endpoint-origin| as that ray's max (distance unused).
// WalkableBoxes occupancy; nested DDA with Open skip. Missing
// mapblocks park; max-range is a miss. skip_start skips each ray's
// start voxel and keeps marching. want_cids fills a parallel CID
// array (-1 on a miss). liquids uses Extra liquids occupancy so
// non-walkable water blocks. open_nodes / closed_nodes are job-local
// CID occupancy overrides; Extra and mips are stripped when either
// list is nonempty.
//
// Stage 1 fills origs, dests, and per-ray max travel. Stage 2 inits
// DDA from those dests. Stage 3 marches live rays and parks for
// missing mapblocks.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "aabb.hpp"
#include "bulk_raycast.hpp"
#include "common.hpp"
#include "content_id_list.hpp"
#include "l_utils.hpp"
#include "lua_errors.hpp"
#include "macro_common.hpp"
#include "map_job.hpp"
#include "map_manager.hpp"
#include "raycast.hpp"
#include "raycast_nested.hpp"
#include "walkable_boxes.hpp"
#include "worker.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cpp {
namespace {

using raycast::DdaState;
using raycast::OverrideBoxes;
using raycast::RayMarchStatus;
using raycast::WalkableBoxes;
using raycast::WalkableOrLiquidBoxes;
using raycast::ray_march_nested;

constexpr std::uint32_t kRayStepsPerSlice = 4096;

std::size_t bulk_ray_stride(bool has_origin, bool shared_dist,
	bool dirs_are_positions)
{
	const std::size_t base = has_origin ? 3 : 6;
	if (dirs_are_positions) {
		return base;
	}
	return shared_dist ? base : base + 1;
}

struct BulkRaycastParams : public MapJob {
	std::vector<float> flat;
	Vec3f origin {};
	bool has_origin = false;
	bool shared_dist = false;
	bool dirs_are_positions = false;
	bool skip_start = false;
	bool want_cids = false;
	bool liquids = false;
	std::vector<std::string> open_queries;
	std::vector<std::string> closed_queries;
	ContentIDList open_cids;
	ContentIDList closed_cids;
	float max_dist = 0.f;
	std::vector<float> max_dists;
	std::vector<DdaState> dda;
	std::vector<char> live;
	std::vector<float> distances;
	std::vector<std::int32_t> cids;
	std::size_t live_n = 0;
	std::uint32_t scanned = 0;
	std::uint32_t match_n = 0;
	std::string error;

	void fill_stats(StatsTable& t) const override
	{
		MapJob::fill_stats(t);
		t.set("scanned", scanned);
		t.set("matches", match_n);
		if (!error.empty()) {
			t.set("error", error);
		}
	}
};

struct BulkRaycastResult : JobResult {
	bool want_cids = false;
	std::vector<float> distances;
	std::vector<std::int32_t> cids;

	void to_lua(lua_State* L) override
	{
		using namespace lua;
		set_number_array_field(L, "distances", distances);
		if (want_cids) {
			set_integer_array_field(L, "cids", cids);
		}
	}
};

void bulk_raycast_post(BulkRaycastParams& p)
{
	auto out = std::make_unique<BulkRaycastResult>();
	if (p.error.empty()) {
		out->distances = std::move(p.distances);
		out->want_cids = p.want_cids;
		if (p.want_cids) {
			out->cids = std::move(p.cids);
		}
	}
	post_job_result(std::move(out));
}

void finish_ok(BulkRaycastParams& p)
{
	bulk_raycast_post(p);
}

void finish_error(BulkRaycastParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	bulk_raycast_post(p);
}

void read_packed(const BulkRaycastParams& p, const float* r, Vec3f* orig,
	Vec3f* packed)
{
	*orig = p.has_origin ? p.origin : Vec3f { r[0], r[1], r[2] };
	*packed = p.has_origin
		? Vec3f { r[0], r[1], r[2] }
		: Vec3f { r[3], r[4], r[5] };
}

bool fill_rays(BulkRaycastParams& p, std::size_t stride, std::size_t n,
	std::vector<Vec3f>& origs, std::vector<Vec3f>& dests)
{
	using raycast::detail::packed_ray_dest;
	origs.assign(n, {});
	dests.assign(n, {});
	p.max_dists.assign(n, 0.f);
	double travel = 0.0;
	for (std::size_t i = 0; i < n; ++i) {
		const float* r = p.flat.data() + i * stride;
		Vec3f orig {};
		Vec3f packed {};
		read_packed(p, r, &orig, &packed);
		const float given_md = p.dirs_are_positions ? 0.f
			: (p.shared_dist ? p.max_dist : r[stride - 1]);
		Vec3f dest {};
		float md = 0.f;
		const bool ok = packed_ray_dest(orig, packed, p.dirs_are_positions,
			given_md, &dest, &md);
		origs[i] = orig;
		dests[i] = ok ? dest : orig;
		if (p.dirs_are_positions) {
			if (ok) {
				p.max_dists[i] = md;
				travel += static_cast<double>(md);
			}
		} else {
			p.max_dists[i] = given_md;
			travel += static_cast<double>(given_md);
		}
	}
	if (travel > static_cast<double>(kMaxWorkingVolume)) {
		p.error = kApiMisuse;
		return false;
	}
	return true;
}

void init_rays(BulkRaycastParams& p, std::size_t n,
	const std::vector<Vec3f>& origs, const std::vector<Vec3f>& dests)
{
	using raycast::detail::dda_init;
	p.distances.assign(n, -1.f);
	if (p.want_cids) {
		p.cids.assign(n, -1);
	}
	p.dda.resize(n);
	p.live.assign(n, 0);
	p.live_n = 0;
	for (std::size_t i = 0; i < n; ++i) {
		if (origs[i] == dests[i]) {
			continue;
		}
		dda_init(&p.dda[i], origs[i], dests[i]);
		p.live[i] = 1;
		++p.live_n;
	}
}

// March live rays; park once for the wave's missing mapblocks.
//
// Why: rays are long and sparse. A covering AABB or full-segment
// ensure would load mapblocks the DDA never enters. Parking per ray
// would be one VoxelManip round-trip each.
//
// What: keep DdaState on params. Advance every unfinished ray until
// hit, miss, NeedBlock, or the slice budget. Collect unique missing
// BlockPos, ensure_block_list, yield_for_blocks once. Time-slice
// with yield_slice when occupancy tests exhaust the budget.
//
// How: MapJob friends ensure_block_list / yield_for_blocks /
// yield_slice. settle_after_work parks on park_map.
void march_rays(BulkRaycastParams& p, std::size_t n)
{
	using raycast::detail::voxel_axis;
	using raycast::detail::voxel_to_world;
	const bool ignore_extra = has_cids(p.open_cids) || has_cids(p.closed_cids);
	auto get = [&p, ignore_extra](BlockPos bp) {
		MapBlockSnap s = snap_lookup(p, bp);
		if (ignore_extra) {
			s.extra = nullptr;
		}
		return s;
	};
	while (p.live_n > 0) {
		std::unordered_set<BlockPos, BlockPosHash> need;
		std::uint32_t budget = kRayStepsPerSlice;
		for (std::size_t i = 0; i < n; ++i) {
			if (!p.live[i]) {
				continue;
			}
			if (budget == 0) {
				break;
			}
			WorldPos skip_pos {};
			const WorldPos* skip = nullptr;
			if (p.skip_start) {
				const std::int32_t v[3] = {
					voxel_axis(p.dda[i].orig.x),
					voxel_axis(p.dda[i].orig.y),
					voxel_axis(p.dda[i].orig.z),
				};
				if (voxel_to_world(v, &skip_pos)) {
					skip = &skip_pos;
				}
			}
			raycast::RayMarch r;
			if (ignore_extra) {
				r = ray_march_nested(&p.dda[i], p.max_dists[i], get,
					OverrideBoxes { p.open_cids, p.closed_cids, p.liquids },
					&p.scanned, &budget, skip, p.liquids);
			} else if (p.liquids) {
				r = ray_march_nested(&p.dda[i], p.max_dists[i], get,
					WalkableOrLiquidBoxes {}, &p.scanned, &budget, skip,
					true);
			} else {
				r = ray_march_nested(&p.dda[i], p.max_dists[i], get,
					WalkableBoxes {}, &p.scanned, &budget, skip, false);
			}
			if (r.status == RayMarchStatus::Hit) {
				p.distances[i] = r.t;
				if (p.want_cids) {
					p.cids[i] = r.cid;
				}
				p.live[i] = 0;
				--p.live_n;
				++p.match_n;
			} else if (r.status == RayMarchStatus::Miss) {
				p.live[i] = 0;
				--p.live_n;
			} else if (r.status == RayMarchStatus::NeedBlock) {
				need.insert(r.need);
			}
		}
		if (!need.empty()) {
			BlockPosList list;
			list.reserve(need.size());
			for (BlockPos bp : need) {
				list.push_back(bp);
			}
			ensure_block_list(p, list);
			if (have_missing_blocks(p)) {
				yield_for_blocks(p);
			}
		} else if (p.live_n > 0) {
			yield_slice(p);
		}
	}
}

void bulk_raycast_main(BulkRaycastParams& p)
{
	if (!p.error.empty()) {
		finish_error(p);
		return;
	}
	const std::size_t stride = bulk_ray_stride(p.has_origin, p.shared_dist,
		p.dirs_are_positions);
	if (p.flat.size() % stride != 0) {
		p.error = kApiMisuse;
		finish_error(p);
		return;
	}
	const std::size_t n = p.flat.size() / stride;
	std::vector<GroupQuery> unused;
	translate_queries(p.open_queries, p.open_cids, unused);
	translate_queries(p.closed_queries, p.closed_cids, unused);
	std::vector<Vec3f> origs;
	std::vector<Vec3f> dests;
	if (!fill_rays(p, stride, n, origs, dests)) {
		finish_error(p);
		return;
	}
	init_rays(p, n, origs, dests);
	march_rays(p, n);
	finish_ok(p);
}

} // namespace

extern "C" {

static int l_begin_bulk_raycast(lua_State* L)
{
	using namespace lua;
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<BulkRaycastParams>();
	set_mapjob_worker(*params, bulk_raycast_main);
	copy_named_number_list(L, 1, "rays", params->flat);
	lua_getfield(L, 1, "position");
	if (!lua_isnil(L, -1)) {
		if (!lua_istable(L, -1)) {
			return luaL_error(L, LERR_EXPECTED_FIELD, "position");
		}
		params->origin = check_vec3f(L, -1);
		params->has_origin = true;
	}
	lua_pop(L, 1);
	params->dirs_are_positions = optional_bool(L, 1,
		"directions_are_positions", false);
	if (!params->dirs_are_positions) {
		lua_getfield(L, 1, "distance");
		if (lua_isnil(L, -1)) {
			lua_pop(L, 1);
		} else {
			if (!lua_isnumber(L, -1)) {
				return luaL_error(L, LERR_EXPECTED_FIELD, "distance");
			}
			params->max_dist = static_cast<float>(lua_tonumber(L, -1));
			lua_pop(L, 1);
			if (!std::isfinite(params->max_dist)
					|| !(params->max_dist > 0.f)) {
				return luaL_error(L, LERR_FIELD_OUT_OF_RANGE, "distance");
			}
			params->shared_dist = true;
		}
	}
	params->skip_start = optional_bool(L, 1, "skip_start", false);
	params->want_cids = optional_bool(L, 1, "want_cids", false);
	params->liquids = optional_bool(L, 1, "liquids", false);
	if (!optional_named_string_list(L, 1, "open_nodes",
			params->open_queries)) {
		return luaL_error(L, LERR_EXPECTED_FIELD, "open_nodes");
	}
	if (!optional_named_string_list(L, 1, "closed_nodes",
			params->closed_queries)) {
		return luaL_error(L, LERR_EXPECTED_FIELD, "closed_nodes");
	}
	const std::size_t stride = bulk_ray_stride(params->has_origin,
		params->shared_dist, params->dirs_are_positions);
	if (params->flat.size() % stride != 0) {
		return luaL_error(L, LERR_FIELD_OUT_OF_RANGE, "rays");
	}
	if (!params->shared_dist && !params->dirs_are_positions) {
		const std::size_t n = params->flat.size() / stride;
		for (std::size_t i = 0; i < n; ++i) {
			const float md = params->flat[i * stride + (stride - 1)];
			if (!(md > 0.f)) {
				return luaL_error(L, LERR_FIELD_OUT_OF_RANGE, "rays");
			}
		}
	}

	std::unique_ptr<MapJob> thunk = std::move(params);
	const PostStatus st = WorkerManager::instance().post_job(
		std::move(thunk), mapjob_worker);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

} // extern "C"

void register_bulk_raycast(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "begin_bulk_raycast", l_begin_bulk_raycast);
}

} // namespace cpp
