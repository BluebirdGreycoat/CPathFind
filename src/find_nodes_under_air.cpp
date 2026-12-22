// Stackful-coroutine find-nodes-in-area-under-air job. Work runs on the
// worker thread and must not call lua_*. to_lua runs on the server thread
// from poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.
//
// Scan, CID membership, covering-block ensure, and result to_lua live in
// find_common. This package keeps job/Lua wiring and passes UnderAir so
// a wanted CID counts only if y+1 is CONTENT_AIR. Lua copies nodenames
// as-is; name/group -> CID runs on the worker.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "find_nodes_under_air.hpp"
#include "find_common.hpp"
#include "map_view.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "lua_errors.hpp"
#include "macro_common.hpp"
#include "map_job.hpp"

#include <chrono>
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

using coro_t = boost::coroutines2::coroutine<void>;
using detail::CidWanted;
using detail::FindHit;
using detail::FindResult;
using detail::FindStats;
using detail::GroupQuery;
using detail::kApiMisuse;
using detail::kMaxWorkingVolume;
using detail::UnderAir;

struct FindUnderAirParams : public MapJob {
	WorldPos minp {};
	WorldPos maxp {};
	bool all_positions = false;
	bool counts_only = false;
	std::vector<std::string> queries;
	std::string error;
	CidWanted wanted;
	std::vector<FindHit> hits;
	std::vector<GroupQuery> groups;
	std::uint32_t scanned = 0;
	std::uint32_t matches = 0;
	std::uint32_t parks = 0;
};

struct FindUnderAirResult {
	FindResult result;
	FindStats stats;
};

FindStats snapshot_stats(const FindUnderAirParams& p)
{
	using std::chrono::duration_cast;
	using std::chrono::milliseconds;
	using std::chrono::steady_clock;

	const auto elapsed = steady_clock::now() - p.started_at;
	const auto live = steady_clock::now() - p.work_slice_t0;
	const auto total_ms = duration_cast<milliseconds>(elapsed).count();
	const auto work_ms = p.work_ms + duration_cast<milliseconds>(live).count();

	FindStats s;
	s.mapblocks = static_cast<std::uint32_t>(p.view.block_count());
	s.parks = p.parks;
	s.ms = static_cast<std::uint32_t>(total_ms);
	s.work_ms = static_cast<std::uint32_t>(work_ms);
	s.scanned = p.scanned;
	s.matches = p.matches;
	s.error = p.error;
	return s;
}

void find_under_air_post(FindUnderAirParams& p)
{
	auto out = std::make_unique<FindUnderAirResult>();
	if (p.error.empty()) {
		out->result.all_positions = p.all_positions && !p.counts_only;
		out->result.counts_only = p.counts_only;
		out->result.groups = p.groups;
		if (!p.counts_only) {
			out->result.hits = std::move(p.hits);
		}
		detail::copy_wanted_counts(p.wanted, out->result.counts);
	}
	out->stats = snapshot_stats(p);
	WorkerManager::instance().post_result(std::move(out),
		detail::find_to_lua<FindUnderAirResult>);
}

void finish_ok(FindUnderAirParams& p)
{
	clear_need(p);
	find_under_air_post(p);
}

void finish_error(FindUnderAirParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	clear_need(p);
	find_under_air_post(p);
}

// Per-mapblock sparse scan of the AABB, plus the mapblock row that
// holds y+1 of maxp so UnderAir can read air above the top layer.
// Missing cache entries go into need_blocks for one park.
void ensure_coverage(FindUnderAirParams& p)
{
	WorldPos emin = p.minp;
	WorldPos emax = p.maxp;
	const auto hi = std::numeric_limits<std::int16_t>::max();
	if (emax.y < hi) { ++emax.y; }
	ensure_block_cuboid(p, emin, emax);
}

void scan_area(FindUnderAirParams& p)
{
	auto on_hit = [&](std::uint16_t cid, WorldPos pos) {
		p.hits.push_back(FindHit { cid, pos });
	};
	detail::scan_area(p.view, p.minp, p.maxp, p.wanted, p.scanned, p.matches,
		p.counts_only, UnderAir { &p.view }, on_hit);
}

void find_under_air_main(FindUnderAirParams& p, MapJobResume*)
{
	if (!p.error.empty()) {
		finish_error(p);
		return;
	}
	if (detail::aabb_volume(p.minp, p.maxp) > kMaxWorkingVolume) {
		p.error = kApiMisuse;
		finish_error(p);
		return;
	}
	detail::translate_queries(p.queries, p.wanted, p.groups);
	ensure_coverage(p);
	if (have_missing_blocks(p)) {
		yield_for_blocks(p);
	}
	scan_area(p);
	finish_ok(p);
}

} // namespace

extern "C" {

static int l_begin_find_nodes_under_air(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindUnderAirParams>();
	set_mapjob_worker(*params, find_under_air_main);
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	detail::sort_aabb(params->minp, params->maxp);
	if (!copy_named_string_list(L, 1, "nodenames", params->queries)) {
		params->error = detail::kApiMisuse;
	}
	params->all_positions = optional_bool(L, 1, "all_positions", false);
	params->counts_only = optional_bool(L, 1, "counts_only", false);

	std::unique_ptr<MapJob> thunk = std::move(params);
	const PostStatus st = WorkerManager::instance().post_job(
		std::move(thunk), mapjob_worker);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

static int l_resume_find_nodes_under_air(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = WorkerManager::instance().resume_job(
		id, std::make_unique<MapJobResume>());
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_RESUME);
}

} // extern "C"

void register_find_nodes_under_air(lua_State* L)
{
	set_cfunction(L, "begin_find_nodes_under_air",
		l_begin_find_nodes_under_air);
	set_cfunction(L, "resume_find_nodes_under_air",
		l_resume_find_nodes_under_air);
}

} // namespace cpp
