// Stackful-coroutine find-walkable-surfaces job. Work runs on the
// worker thread and must not call lua_*. to_lua runs on the server thread
// from poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.
//
// Scan and covering-block ensure live in find_common. This package
// keeps job/Lua wiring and passes MatchWalkable plus WalkableSurface so
// a walkable floor counts only if y+1 is a valid bodyspace. PathOpts
// body size grows the ensure cuboid.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "common.hpp"
#include "find_walkable_surfaces.hpp"
#include "find_common.hpp"
#include "body_predicates.hpp"
#include "match_predicates.hpp"
#include "metrics_recorder.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "lua_errors.hpp"
#include "macro_common.hpp"
#include "map_job.hpp"
#include "path_opts.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cpp {
namespace {

using match_predicates::MatchWalkable;
using neighbor_predicates::WalkableSurface;

struct FindWalkableSurfacesParams : public MapJob {
	WorldPos minp {};
	WorldPos maxp {};
	PathOpts opts;
	std::string error;
	std::vector<WorldPos> hits;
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

struct WalkableSurfacesResult : JobResult {
	std::vector<WorldPos> positions;

	void to_lua(lua_State* L) override
	{
		using namespace lua;
		set_pos_array_field(L, "positions", positions);
	}
};

void find_walkable_surfaces_post(FindWalkableSurfacesParams& p)
{
	auto out = std::make_unique<WalkableSurfacesResult>();
	if (p.error.empty()) {
		out->positions = std::move(p.hits);
	}
	post_job_result(std::move(out));
}

void finish_ok(FindWalkableSurfacesParams& p)
{
	find_walkable_surfaces_post(p);
}

void finish_error(FindWalkableSurfacesParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	find_walkable_surfaces_post(p);
}

MapInt sat_add_u16(MapInt a, std::uint16_t d)
{
	const int v = static_cast<int>(a) + static_cast<int>(d);
	const int hi = static_cast<int>(std::numeric_limits<MapInt>::max());
	if (v > hi) {
		return std::numeric_limits<MapInt>::max();
	}
	return static_cast<MapInt>(v);
}

// Per-mapblock sparse scan of the AABB, plus every mapblock the body
// prism can touch: +X/+Z by path_xz-1 and +Y by path_height. Missing
// cache entries go into need_blocks for one park.
void ensure_coverage(FindWalkableSurfacesParams& p)
{
	WorldPos emin = p.minp;
	WorldPos emax = p.maxp;
	emax.x = sat_add_u16(emax.x, static_cast<std::uint16_t>(
		p.opts.path_xz - 1));
	emax.z = sat_add_u16(emax.z, static_cast<std::uint16_t>(
		p.opts.path_xz - 1));
	emax.y = sat_add_u16(emax.y, p.opts.path_height);
	ensure_block_cuboid(p, emin, emax);
}

void scan_area(FindWalkableSurfacesParams& p)
{
	auto on_hit = [&](std::uint16_t, WorldPos pos) {
		p.hits.push_back(pos);
	};
	auto get = [&p](BlockPos bp) { return snap_lookup(p, bp); };
	scan_area(get, p.minp, p.maxp, MatchWalkable {}, p.metrics,
		false, WalkableSurface { &p.opts }, on_hit);
}

void find_walkable_surfaces_main(FindWalkableSurfacesParams& p)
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
	ensure_coverage(p);
	if (have_missing_blocks(p)) {
		yield_for_blocks(p);
	}
	scan_area(p);
	finish_ok(p);
}

} // namespace

extern "C" {

static int l_begin_find_walkable_surfaces(lua_State* L)
{
	using namespace lua;
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindWalkableSurfacesParams>();
	set_mapjob_worker(*params, find_walkable_surfaces_main);
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	sort_aabb(params->minp, params->maxp);
	fill_surface_opts(L, 1, params->opts);

	std::unique_ptr<MapJob> thunk = std::move(params);
	const PostStatus st = WorkerManager::instance().post_job(
		std::move(thunk), mapjob_worker);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

} // extern "C"

void register_find_walkable_surfaces(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "begin_find_walkable_surfaces",
		l_begin_find_walkable_surfaces);
}

} // namespace cpp
