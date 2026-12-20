// Stackful-coroutine A* pathfind job. Work runs on the worker thread and
// must not call lua_*. to_lua runs on the server thread from poll_results
// and fills an existing table. register_* owns lua_pushcfunction /
// lua_setfield; luaopen_cpathfind only calls that register function. Keep
// the why/what/how on the two-flag park split with the job() that sets
// both.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "astar.hpp"
#include "astar_stats.hpp"
#include "map_view.hpp"
#include "path_opts.hpp"
#include "worker.hpp"
#include "path_common.hpp"
#include "l_utils.hpp"
#include "macro_common.hpp"

#include <boost/coroutine2/coroutine.hpp>
#include <boost/scope_exit.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cpp {
namespace {

using coro_t = boost::coroutines2::coroutine<void>;

struct OpenNode {
	float f = 0;
	float g = 0;
	WorldPos pos {};
};

// Min-heap by f, then max g (toward the goal on f ties).
inline bool operator>(const OpenNode& a, const OpenNode& b)
{
	if (a.f != b.f) {
		return a.f > b.f;
	}
	return a.g < b.g;
}

struct AStarParams {
	PathOpts opts;
	MapView view;
	std::unordered_map<WorldPos, float, WorldPosHash> dist;
	std::unordered_map<WorldPos, WorldPos, WorldPosHash> came_from;
	std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>>
		open;
	std::vector<BlockPos> need_blocks;
	std::unordered_set<BlockPos, BlockPosHash> need_seen;
	std::vector<WorldPos> path;
	std::string fail;
	std::uint32_t expansions = 0;
	std::uint32_t parks = 0;
	std::uint32_t work_ms = 0;
	std::chrono::steady_clock::time_point started_at {
		std::chrono::steady_clock::now()};
	std::chrono::steady_clock::time_point work_slice_t0 {
		std::chrono::steady_clock::now()};
	std::optional<coro_t::push_type> coroutine;
};

struct AStarResult {
	WorldPos start;
	WorldPos goal;
	bool suspended = false;
	std::vector<BlockPos> need_blocks;
	std::vector<WorldPos> path;
	std::string fail;
	HeuristicKind heuristic = HeuristicKind::Default;
	float heuristic_weight = kDefaultHeuristicWeight;
	AStarStats stats;
};

// Empty dummy. Needed BlockPoses live on params.need_blocks across park.
// Do not keep pointers into resume (use-after-free after settle).
struct AStarResume {};

OpenNode make_open(float g, WorldPos pos, const AStarParams& p)
{
	const float h = heuristic::heuristic(pos, p.opts.goal, p.opts);
	return OpenNode {
		g + p.opts.heuristic_weight * h,
		g, pos
	};
}

void note_need(AStarParams& p, BlockPos bp)
{
	if (p.need_seen.insert(bp).second) {
		p.need_blocks.push_back(bp);
	}
}

void clear_need(AStarParams& p)
{
	p.need_blocks.clear();
	p.need_seen.clear();
}

std::optional<NodeInfo> map_lookup(AStarParams& p, WorldPos pos)
{
	if (p.opts.avoid.contains(pos)) {
		NodeInfo info;
		info.flags.bits = kCidAvoid;
		return info;
	}
	if (auto info = p.view.index(pos)) {
		return info;
	}
	const BlockPos bp = world_to_block(pos);
	if (!p.view.ensure(bp)) {
		note_need(p, bp);
		return std::nullopt;
	}
	return p.view.index(pos);
}

bool check_path_cost(AStarParams& p, WorldPos cur, WorldPos nxt,
	float cur_g, float* out_g)
{
	const float ng = cur_g + heuristic::edge_cost(cur, nxt, p.opts);
	*out_g = ng;

	const auto it = p.dist.find(nxt);
	if (it != p.dist.end() && ng >= it->second) {
		return true; // skip
	}
	return false;
}

// Expand cur. Missing neighbors are noted for need-data, not treated as
// walls. Returns false if any neighbor's block is absent: cur is not
// closed (caller must push it back and park). Partial neighbor inserts
// are fine; resume re-expands cur and the dist check skips duplicates.
bool expand(AStarParams& p, WorldPos cur, float cur_g)
{
	std::array<WorldPos, kMaxNeighbors> nbs {};
	const auto lookup = [&](WorldPos pos) { return map_lookup(p, pos); };
	const auto n = valid_neighbors(p.opts, cur, nbs.data(), nbs.size(), lookup);
	if (!n) { return false; }

	const std::size_t total = *n;
	for (std::size_t i = 0; i < total; ++i) {
		const WorldPos nxt = nbs[i];

		float newcost = 0;
		if (check_path_cost(p, cur, nxt, cur_g, &newcost)) {
			continue;
		}

		p.dist[nxt] = newcost;
		p.came_from[nxt] = cur;
		p.open.push(make_open(newcost, nxt, p));
	}

	// Neighbor expansion succeeded.
	// No map data was missing.
	return true;
}

void reconstruct_path(AStarParams& p)
{
	p.path.clear();
	WorldPos cur = p.opts.goal;
	p.path.push_back(cur);
	while (!(cur == p.opts.start)) {
		const auto it = p.came_from.find(cur);
		if (it == p.came_from.end()) {
			p.path.clear();
			p.fail = "cpathfind: broken came_from";
			return;
		}
		cur = it->second;
		p.path.push_back(cur);
	}
	std::reverse(p.path.begin(), p.path.end());
}

AStarStats snapshot_stats(const AStarParams& p)
{
	AStarStats s;
	s.closed = p.expansions;
	s.expansions = p.expansions;
	const auto discovered = static_cast<std::uint32_t>(p.dist.size());
	s.open = discovered > s.closed ? discovered - s.closed : 0;
	s.heap = static_cast<std::uint32_t>(p.open.size());
	s.mapblocks = static_cast<std::uint32_t>(p.view.block_count());
	s.parks = p.parks;
	s.need = static_cast<std::uint32_t>(p.need_blocks.size());
	s.path_len = static_cast<std::uint32_t>(p.path.size());
	const auto elapsed = std::chrono::steady_clock::now() - p.started_at;
	s.ms = static_cast<std::uint32_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
	const auto live = std::chrono::steady_clock::now() - p.work_slice_t0;
	s.work_ms = p.work_ms + static_cast<std::uint32_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(live).count());
	const MapViewCacheStats& c = p.view.cache_stats();
	s.hits = c.hits;
	s.misses = c.misses;
	s.cache_hits = c.cache_hits;
	s.cache_misses = c.cache_misses;
	s.last_hits = c.last_hits;
	return s;
}

void astar_to_lua(lua_State* L, AStarResult& r)
{
	push_xyz(L, r.start.x, r.start.y, r.start.z);
	lua_setfield(L, -2, "start");
	push_xyz(L, r.goal.x, r.goal.y, r.goal.z);
	lua_setfield(L, -2, "goal");
	lua_pushboolean(L, r.suspended);
	lua_setfield(L, -2, "suspended");
	push_block_array(L, r.need_blocks);
	lua_setfield(L, -2, "need_blocks");
	push_pos_array(L, r.path);
	lua_setfield(L, -2, "path");
	lua_pushlstring(L, r.fail.data(), r.fail.size());
	lua_setfield(L, -2, "fail");
	lua_pushstring(L, heuristic_name(r.heuristic));
	lua_setfield(L, -2, "heuristic");
	lua_pushnumber(L, r.heuristic_weight);
	lua_setfield(L, -2, "heuristic_weight");
	push_stats(L, r.stats);
	lua_setfield(L, -2, "stats");
}

void astar_post(AStarParams& p, bool park)
{
	auto out = std::make_unique<AStarResult>();
	out->start = p.opts.start;
	out->goal = p.opts.goal;
	out->heuristic = p.opts.heuristic;
	out->heuristic_weight = p.opts.heuristic_weight;
	out->suspended = park;
	if (park) {
		++p.parks;
		out->need_blocks = p.need_blocks;
	} else {
		out->path = p.path;
		out->fail = p.fail;
	}
	out->stats = snapshot_stats(p);
	WorkerManager::instance().post_result(std::move(out), astar_to_lua);
}

void finish_fail(AStarParams& p, std::string reason)
{
	clear_need(p);
	p.path.clear();
	p.fail = std::move(reason);
	astar_post(p, false);
}

void finish_path(AStarParams& p)
{
	clear_need(p);
	p.fail.clear();
	reconstruct_path(p);
	astar_post(p, false);
}

void park_need_data(AStarParams& p)
{
	p.path.clear();
	p.fail.clear();
	astar_post(p, true);
}

void reensure_need_blocks(AStarParams& p)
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

void yield_park(AStarParams& p, coro_t::pull_type& yield)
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

std::optional<bool> seed_terminals(AStarParams& p)
{
	auto lookup = [&](WorldPos pos) { return map_lookup(p, pos); };
	WorldPos start {};
	WorldPos goal {};
	std::optional<bool> start_ok = snap_standable(
		p.opts, p.opts.start, lookup, start);
	std::optional<bool> goal_ok = snap_standable(
		p.opts, p.opts.goal, lookup, goal);

	if (!start_ok || !goal_ok) {
		return std::nullopt;
	}
	if (!*start_ok) {
		p.fail = "cpathfind: start is not standable";
		return false;
	}
	if (!*goal_ok) {
		p.fail = "cpathfind: goal is not standable";
		return false;
	}

	p.opts.start = start;
	p.opts.goal = goal;
	fill_search_aabb(p.opts);
	p.dist[p.opts.start] = 0;
	p.open.push(make_open(0, p.opts.start, p));
	return true;
}

// The actual coroutine body.
void astar_main(AStarParams& p, coro_t::pull_type& yield)
{
	for (;;) {
		auto seed_res = seed_terminals(p);
		if (!seed_res) {
			yield_park(p, yield);
			continue;
		}
		if (!*seed_res) {
			finish_fail(p, p.fail);
			return;
		}
		break;
	}

	std::uint32_t slice = 0;
	for (;;) {
		if (p.expansions >= p.opts.max_expansions) {
			finish_fail(p, "cpathfind: expansion limit");
			return;
		}
		if (p.open.empty()) {
			finish_fail(p, "cpathfind: no path");
			return;
		}
		const OpenNode node = p.open.top();
		p.open.pop();
		const auto dit = p.dist.find(node.pos);
		// No need to check dit == end. Every open node has an entry in dist.
		if (node.g > dit->second) {
			continue;
		}
		if (node.pos == p.opts.goal) {
			++p.expansions;
			finish_path(p);
			return;
		}
		if (!expand(p, node.pos, node.g)) {
			p.open.push(node);
			yield_park(p, yield);
			slice = 0;
			continue;
		}
		++p.expansions;
		++slice;
		if (slice >= p.opts.expansions_per_slice) {
			yield_park(p, yield);
			slice = 0;
		}
	}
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
JobReturn astar_job(AStarParams& p, AStarResume*, JobId)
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
			astar_main(p, source);
		});
	}
	(*p.coroutine)(); // Run coroutine until finish or yield.
	return {.suspend = static_cast<bool>(*p.coroutine)};
}

PostStatus begin_astar(const PathOpts& opts)
{
	auto params = std::make_unique<AStarParams>();
	params->opts = opts;
	params->opts.heuristic = heuristic::resolve_heuristic(params->opts);
	return WorkerManager::instance().post_job(std::move(params), astar_job);
}

PostStatus resume_astar(JobId id)
{
	return WorkerManager::instance().resume_job(
		id, std::make_unique<AStarResume>());
}

} // namespace

extern "C" {

static int l_begin_astar(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const PathOpts opts = check_path_request(L, 1);
	const PostStatus st = begin_astar(opts);
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_QUEUE);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

static int l_resume_astar(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = resume_astar(id);
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_RESUME);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

} // extern "C"

void register_astar(lua_State* L)
{
	lua_pushcfunction(L, l_begin_astar);
	lua_setfield(L, -2, "begin_astar");
	lua_pushcfunction(L, l_resume_astar);
	lua_setfield(L, -2, "resume_astar");
}

} // namespace cpp
