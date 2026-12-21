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

#include <boost/coroutine2/coroutine.hpp>
#include <boost/scope_exit.hpp>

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

struct FindUnderAirParams {
	WorldPos minp {};
	WorldPos maxp {};
	bool all_positions = false;
	bool counts_only = false;
	MapView view;
	std::vector<std::string> queries;
	std::string error;
	CidWanted wanted;
	std::vector<FindHit> hits;
	std::vector<GroupQuery> groups;
	std::vector<BlockPos> need_blocks;
	std::unordered_set<BlockPos, BlockPosHash> need_seen;
	std::uint32_t scanned = 0;
	std::uint32_t matches = 0;
	std::uint32_t parks = 0;
	std::uint32_t work_ms = 0;
	std::chrono::steady_clock::time_point started_at {
		std::chrono::steady_clock::now()};
	std::chrono::steady_clock::time_point work_slice_t0 {
		std::chrono::steady_clock::now()};
	std::optional<coro_t::push_type> coroutine;
};

struct FindUnderAirResult {
	FindResult result;
	FindStats stats;
};

// Empty dummy. Needed BlockPoses live on params.need_blocks across park.
// Do not keep pointers into resume (use-after-free after settle).
struct FindUnderAirResume {};

void clear_need(FindUnderAirParams& p)
{
	p.need_blocks.clear();
	p.need_seen.clear();
}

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
	s.need = static_cast<std::uint32_t>(p.need_blocks.size());
	s.ms = static_cast<std::uint32_t>(total_ms);
	s.work_ms = static_cast<std::uint32_t>(work_ms);
	s.scanned = p.scanned;
	s.matches = p.matches;
	s.error = p.error;
	return s;
}

void find_under_air_post(FindUnderAirParams& p, bool park)
{
	auto out = std::make_unique<FindUnderAirResult>();
	out->result.suspended = park;
	if (park) {
		++p.parks;
		out->result.need_blocks = p.need_blocks;
	} else if (p.error.empty()) {
		out->result.all_positions = p.all_positions && !p.counts_only;
		out->result.counts_only = p.counts_only;
		out->result.groups = p.groups;
		if (!p.counts_only) {
			out->result.hits = std::move(p.hits);
		}
		detail::copy_wanted_counts(p.wanted, out->result.counts);
	}
	out->stats = snapshot_stats(p);
	if (park) {
		out->stats.need = static_cast<std::uint32_t>(out->result.need_blocks.size());
	} else {
		out->stats.need = 0;
	}
	WorkerManager::instance().post_result(std::move(out),
		detail::find_to_lua<FindUnderAirResult>);
}

void finish_ok(FindUnderAirParams& p)
{
	clear_need(p);
	find_under_air_post(p, false);
}

void finish_error(FindUnderAirParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	clear_need(p);
	find_under_air_post(p, false);
}

void park_need_data(FindUnderAirParams& p)
{
	find_under_air_post(p, true);
}

void reensure_need_blocks(FindUnderAirParams& p)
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

void yield_park(FindUnderAirParams& p, coro_t::pull_type& yield)
{
	for (;;) {
		park_need_data(p);
		yield();
		reensure_need_blocks(p);
		if (p.need_blocks.empty()) {
			return;
		}
	}
}

// Per-mapblock sparse scan of the AABB, plus the mapblock row that
// holds y+1 of maxp so UnderAir can read air above the top layer.
// Missing cache entries go into need_blocks for one park.
void ensure_coverage(FindUnderAirParams& p)
{
	const BlockPos bmin = world_to_block(p.minp);
	BlockPos bmax = world_to_block(p.maxp);
	if (p.maxp.y < std::numeric_limits<std::int16_t>::max()) {
		const WorldPos above_maxp {
			p.maxp.x,
			static_cast<std::int16_t>(
				static_cast<std::int32_t>(p.maxp.y) + 1),
			p.maxp.z,
		};
		const std::int16_t by = world_to_block(above_maxp).y;
		if (by > bmax.y) {
			bmax.y = by;
		}
	}
	detail::ensure_block_cuboid(p.view, bmin, bmax, p.need_blocks,
		p.need_seen);
}

void scan_area(FindUnderAirParams& p)
{
	auto on_hit = [&](std::uint16_t cid, WorldPos pos) {
		p.hits.push_back(FindHit { cid, pos });
	};
	detail::scan_area(p.view, p.minp, p.maxp, p.wanted, p.scanned, p.matches,
		p.counts_only, UnderAir { &p.view }, on_hit);
}

void find_under_air_main(FindUnderAirParams& p, coro_t::pull_type& yield)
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
	if (!p.need_blocks.empty()) {
		yield_park(p, yield);
	}
	scan_area(p);
	finish_ok(p);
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
JobReturn find_under_air_job(FindUnderAirParams& p, FindUnderAirResume*, JobId)
{
	p.work_slice_t0 = std::chrono::steady_clock::now();
	BOOST_SCOPE_EXIT_ALL(&p) {
		const auto dt = std::chrono::steady_clock::now() - p.work_slice_t0;
		p.work_ms += static_cast<std::uint32_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(dt)
				.count());
	};

	if (!p.coroutine) {
		// The params struct is a heap object and its address never dangles.
		// However, we must NOT capture any function locals by reference.
		// Emplace coroutine into the std::optional on first job initialization.
		p.coroutine.emplace([&p](coro_t::pull_type& source) {
			find_under_air_main(p, source);
		});
	}
	(*p.coroutine)(); // Run coroutine until finish or yield.
	return {.suspend = static_cast<bool>(*p.coroutine)};
}

PostStatus begin_find_nodes_under_air(std::unique_ptr<FindUnderAirParams> params)
{
	return WorkerManager::instance().post_job(
		std::move(params), find_under_air_job);
}

PostStatus resume_find_nodes_under_air(JobId id)
{
	return WorkerManager::instance().resume_job(
		id, std::make_unique<FindUnderAirResume>());
}

} // namespace

extern "C" {

static int l_begin_find_nodes_under_air(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindUnderAirParams>();
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	detail::sort_aabb(params->minp, params->maxp);
	if (!copy_named_string_list(L, 1, "nodenames", params->queries)) {
		params->error = detail::kApiMisuse;
	}
	params->all_positions = optional_bool(L, 1, "all_positions", false);
	params->counts_only = optional_bool(L, 1, "counts_only", false);

	const PostStatus st = begin_find_nodes_under_air(std::move(params));
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

static int l_resume_find_nodes_under_air(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = resume_find_nodes_under_air(id);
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
