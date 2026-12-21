// Stackful-coroutine find-nodes-adjacent job. Work runs on the worker
// thread and must not call lua_*. to_lua runs on the server thread from
// poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.
//
// Scan, CID membership, and covering-block ensure live in find_common.
// This package keeps job/Lua/result wiring and passes Adjacent so a
// wanted CID counts only if any cardinal neighbor is in nearby. Lua
// copies nodenames and nearby as-is; name/group -> CID runs on the
// worker. to_lua still maps CID -> name on the server thread.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "find_nodes_adjacent.hpp"
#include "find_common.hpp"
#include "cid.hpp"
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
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cpp {
namespace {

using coro_t = boost::coroutines2::coroutine<void>;
using detail::Adjacent;
using detail::CidWanted;
using detail::GroupQuery;
using detail::kApiMisuse;
using detail::kMaxWorkingVolume;

struct FindAdjacentStats {
	std::uint32_t mapblocks = 0;
	std::uint32_t parks = 0;
	std::uint32_t need = 0;
	std::uint32_t ms = 0;
	std::uint32_t work_ms = 0;
	std::uint32_t scanned = 0;
	std::uint32_t matches = 0;
	std::string error;
};

struct FindAdjacentHit {
	std::uint16_t cid = 0;
	WorldPos pos {};
};

struct FindAdjacentParams {
	WorldPos minp {};
	WorldPos maxp {};
	bool all_positions = false;
	bool counts_only = false;
	MapView view;
	std::vector<std::string> queries;
	std::vector<std::string> nearby_queries;
	std::string error;
	CidWanted wanted;
	CidWanted nearby;
	std::vector<FindAdjacentHit> hits;
	std::vector<GroupQuery> groups;
	std::vector<GroupQuery> nearby_groups;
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

struct FindAdjacentResult {
	bool suspended = false;
	bool all_positions = false;
	bool counts_only = false;
	std::vector<BlockPos> need_blocks;
	std::vector<GroupQuery> groups;
	std::unordered_map<std::uint16_t, std::uint32_t> counts;
	std::vector<FindAdjacentHit> hits;
	FindAdjacentStats stats;
};

// Empty dummy. Needed BlockPoses live on params.need_blocks across park.
// Do not keep pointers into resume (use-after-free after settle).
struct FindAdjacentResume {};

// Copy query strings only. Name/group -> CID is translate_queries on
// the worker. Bad types set params.error; do not luaL_error so the
// callback can report API misuse.
void copy_nodenames(lua_State* L, int table, const char* field,
	std::vector<std::string>& out, std::string& error)
{
	lua_getfield(L, table, field);
	const int t = lua_type(L, -1);
	if (t == LUA_TSTRING) {
		std::size_t n = 0;
		const char* s = lua_tolstring(L, -1, &n);
		out.emplace_back(s, n);
		lua_pop(L, 1);
		return;
	}
	if (t != LUA_TTABLE) {
		error = kApiMisuse;
		lua_pop(L, 1);
		return;
	}
	const int n = static_cast<int>(lua_objlen(L, -1));
	out.reserve(static_cast<std::size_t>(n));
	for (int i = 1; i <= n; ++i) {
		lua_rawgeti(L, -1, i);
		if (lua_type(L, -1) != LUA_TSTRING) {
			error = kApiMisuse;
			lua_pop(L, 2);
			return;
		}
		std::size_t len = 0;
		const char* s = lua_tolstring(L, -1, &len);
		out.emplace_back(s, len);
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
}

void clear_need(FindAdjacentParams& p)
{
	p.need_blocks.clear();
	p.need_seen.clear();
}

void push_stats(lua_State* L, const FindAdjacentStats& s)
{
	lua_createtable(L, 0, s.error.empty() ? 7 : 8);
	set_number_field(L, "mapblocks", s.mapblocks);
	set_number_field(L, "parks", s.parks);
	set_number_field(L, "need", s.need);
	set_number_field(L, "ms", s.ms);
	set_number_field(L, "work_ms", s.work_ms);
	set_number_field(L, "scanned", s.scanned);
	set_number_field(L, "matches", s.matches);
	if (!s.error.empty()) {
		lua_pushlstring(L, s.error.data(), s.error.size());
		lua_setfield(L, -2, "error");
	}
}

FindAdjacentStats snapshot_stats(const FindAdjacentParams& p)
{
	using std::chrono::duration_cast;
	using std::chrono::milliseconds;
	using std::chrono::steady_clock;

	const auto elapsed = steady_clock::now() - p.started_at;
	const auto live = steady_clock::now() - p.work_slice_t0;
	const auto total_ms = duration_cast<milliseconds>(elapsed).count();
	const auto work_ms = p.work_ms + duration_cast<milliseconds>(live).count();

	FindAdjacentStats s;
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

void find_adjacent_to_lua(lua_State* L, FindAdjacentResult& r)
{
	lua_pushboolean(L, r.suspended);
	lua_setfield(L, -2, "suspended");
	push_block_array(L, r.need_blocks);
	lua_setfield(L, -2, "need_blocks");
	push_stats(L, r.stats);
	lua_setfield(L, -2, "stats");
	if (r.suspended) {
		return;
	}
	if (!r.stats.error.empty()) {
		return;
	}

	CidLibrary& lib = CidLibrary::instance();
	const int result_i = lua_gettop(L);

	lua_createtable(L, 0, static_cast<int>(r.counts.size()));
	if (r.counts_only) {
		for (const auto& kv : r.counts) {
			const std::string_view name = lib.name(kv.first);
			if (name.empty()) {
				continue;
			}
			lua_pushlstring(L, name.data(), name.size());
			lua_pushnumber(L, static_cast<lua_Number>(kv.second));
			lua_settable(L, -3);
		}
	} else {
		const int nodes_i = lua_gettop(L);
		int pos_i = 0;
		if (r.all_positions) {
			lua_createtable(L, static_cast<int>(r.hits.size()), 0);
			pos_i = lua_gettop(L);
		}

		// One {x,y,z} table per hit. If all_positions is on, the same table
		// is stored in result.positions (scan order) and in result.nodes[name]
		// (lua_pushvalue alias, not a second allocation).
		std::unordered_map<std::uint16_t, int> name_len;
		name_len.reserve(r.counts.size());
		int flat_i = 0;
		for (const FindAdjacentHit& hit : r.hits) {
			const std::string_view name = lib.name(hit.cid);
			if (name.empty()) {
				continue;
			}
			push_xyz(L, hit.pos.x, hit.pos.y, hit.pos.z);
			if (pos_i != 0) {
				lua_pushvalue(L, -1);
				lua_rawseti(L, pos_i, ++flat_i);
			}
			lua_pushlstring(L, name.data(), name.size());
			lua_rawget(L, nodes_i);
			if (lua_type(L, -1) == LUA_TNIL) {
				lua_pop(L, 1);
				std::uint32_t hint = 0;
				if (const auto it = r.counts.find(hit.cid); it != r.counts.end()) {
					hint = it->second;
				}
				lua_createtable(L, static_cast<int>(hint), 0);
				lua_pushlstring(L, name.data(), name.size());
				lua_pushvalue(L, -2);
				lua_rawset(L, nodes_i);
			}
			lua_insert(L, -2);
			lua_rawseti(L, -2, ++name_len[hit.cid]);
			lua_pop(L, 1);
		}
		if (pos_i != 0) {
			lua_setfield(L, result_i, "positions");
		}
	}
	lua_setfield(L, result_i, "nodes");

	lua_createtable(L, 0, static_cast<int>(r.groups.size()));
	for (const GroupQuery& g : r.groups) {
		std::uint32_t n = 0;
		for (std::uint16_t cid : g.members) {
			if (const auto it = r.counts.find(cid); it != r.counts.end()) {
				n += it->second;
			}
		}
		lua_pushlstring(L, g.key.data(), g.key.size());
		lua_pushnumber(L, static_cast<lua_Number>(n));
		lua_settable(L, -3);
	}
	lua_setfield(L, result_i, "groups");
}

void find_adjacent_post(FindAdjacentParams& p, bool park)
{
	auto out = std::make_unique<FindAdjacentResult>();
	out->suspended = park;
	if (park) {
		++p.parks;
		out->need_blocks = p.need_blocks;
	} else if (p.error.empty()) {
		out->all_positions = p.all_positions && !p.counts_only;
		out->counts_only = p.counts_only;
		out->groups = p.groups;
		if (!p.counts_only) {
			out->hits = std::move(p.hits);
		}
		detail::copy_wanted_counts(p.wanted, out->counts);
	}
	out->stats = snapshot_stats(p);
	if (park) {
		out->stats.need = static_cast<std::uint32_t>(out->need_blocks.size());
	} else {
		out->stats.need = 0;
	}
	WorkerManager::instance().post_result(std::move(out), find_adjacent_to_lua);
}

void finish_ok(FindAdjacentParams& p)
{
	clear_need(p);
	find_adjacent_post(p, false);
}

void finish_error(FindAdjacentParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	clear_need(p);
	find_adjacent_post(p, false);
}

void park_need_data(FindAdjacentParams& p)
{
	find_adjacent_post(p, true);
}

void reensure_need_blocks(FindAdjacentParams& p)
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

void yield_park(FindAdjacentParams& p, coro_t::pull_type& yield)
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

// Per-mapblock sparse scan of the AABB, grown by one node on all six
// sides so Adjacent can read cardinal neighbors (including faces
// outside the search box). Missing cache entries go into need_blocks
// for one park.
void ensure_coverage(FindAdjacentParams& p)
{
	WorldPos emin = p.minp;
	WorldPos emax = p.maxp;
	const auto lo = std::numeric_limits<std::int16_t>::min();
	const auto hi = std::numeric_limits<std::int16_t>::max();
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
	detail::ensure_block_cuboid(p.view, world_to_block(emin),
		world_to_block(emax), p.need_blocks, p.need_seen);
}

void scan_area(FindAdjacentParams& p)
{
	auto on_hit = [&](std::uint16_t cid, WorldPos pos) {
		p.hits.push_back(FindAdjacentHit { cid, pos });
	};
	detail::scan_area(p.view, p.minp, p.maxp, p.wanted, p.scanned, p.matches,
		p.counts_only, Adjacent { &p.view, &p.nearby }, on_hit);
}

void find_adjacent_main(FindAdjacentParams& p, coro_t::pull_type& yield)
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
	detail::translate_queries(p.nearby_queries, p.nearby, p.nearby_groups);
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
JobReturn find_adjacent_job(FindAdjacentParams& p, FindAdjacentResume*, JobId)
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
			find_adjacent_main(p, source);
		});
	}
	(*p.coroutine)(); // Run coroutine until finish or yield.
	return {.suspend = static_cast<bool>(*p.coroutine)};
}

PostStatus begin_find_nodes_adjacent(std::unique_ptr<FindAdjacentParams> params)
{
	return WorkerManager::instance().post_job(
		std::move(params), find_adjacent_job);
}

PostStatus resume_find_nodes_adjacent(JobId id)
{
	return WorkerManager::instance().resume_job(
		id, std::make_unique<FindAdjacentResume>());
}

} // namespace

extern "C" {

static int l_begin_find_nodes_adjacent(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindAdjacentParams>();
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	detail::sort_aabb(params->minp, params->maxp);
	copy_nodenames(L, 1, "nodenames", params->queries, params->error);
	if (params->error.empty()) {
		copy_nodenames(L, 1, "nearby", params->nearby_queries, params->error);
	}
	params->all_positions = optional_bool(L, 1, "all_positions", false);
	params->counts_only = optional_bool(L, 1, "counts_only", false);

	const PostStatus st = begin_find_nodes_adjacent(std::move(params));
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

static int l_resume_find_nodes_adjacent(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = resume_find_nodes_adjacent(id);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_RESUME);
}

} // extern "C"

void register_find_nodes_adjacent(lua_State* L)
{
	set_cfunction(L, "begin_find_nodes_adjacent", l_begin_find_nodes_adjacent);
	set_cfunction(L, "resume_find_nodes_adjacent",
		l_resume_find_nodes_adjacent);
}

} // namespace cpp
