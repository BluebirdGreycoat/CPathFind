// Stackful-coroutine Bidirectional A* pathfind job. Work runs on the
// worker thread and must not call lua_*. to_lua runs on the server
// thread from poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "biastar.hpp"
#include "biastar_stats.hpp"
#include "map_view.hpp"
#include "path_opts.hpp"
#include "worker.hpp"
#include "path_common.hpp"
#include "l_utils.hpp"
#include "macro_common.hpp"

#include <boost/coroutine2/coroutine.hpp>
#include <boost/scope_exit.hpp>

#include <algorithm>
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

using DistMap = std::unordered_map<WorldPos, float, WorldPosHash>;
using CameFrom = std::unordered_map<WorldPos, WorldPos, WorldPosHash>;
using OpenQ = std::priority_queue<OpenNode, std::vector<OpenNode>,
	std::greater<OpenNode>>;

enum class Side { Fwd, Bwd };

struct BiAStarParams {
	PathOpts opts;
	MapView view;
	DistMap dist_f;
	DistMap dist_b;
	CameFrom came_from_f;
	CameFrom came_from_b;
	OpenQ open_f;
	OpenQ open_b;
	std::vector<BlockPos> need_blocks;
	std::unordered_set<BlockPos, BlockPosHash> need_seen;
	std::vector<WorldPos> path;
	std::string fail;
	std::uint32_t exp_f = 0;
	std::uint32_t exp_b = 0;
	std::uint32_t parks = 0;
	std::uint32_t work_ms = 0;
	float mu = std::numeric_limits<float>::infinity();
	WorldPos meet {};
	Side next_side = Side::Fwd;
	std::chrono::steady_clock::time_point started_at {
		std::chrono::steady_clock::now()};
	std::chrono::steady_clock::time_point work_slice_t0 {
		std::chrono::steady_clock::now()};
	std::optional<coro_t::push_type> coroutine;
};

struct BiAStarResult {
	WorldPos start;
	WorldPos goal;
	bool suspended = false;
	std::vector<BlockPos> need_blocks;
	std::vector<WorldPos> path;
	std::string fail;
	HeuristicKind heuristic = HeuristicKind::Default;
	float heuristic_weight = kDefaultHeuristicWeight;
	SidePickKind side_pick = SidePickKind::Cardinality;
	BiAStarStats stats;
};

// Empty dummy. Needed BlockPoses live on params.need_blocks across park.
// Do not keep pointers into resume (use-after-free after settle).
struct BiAStarResume {};

OpenNode make_open_fwd(float g, WorldPos pos, const BiAStarParams& p)
{
	const float h = heuristic::heuristic(pos, p.opts.goal, p.opts);
	return OpenNode {
		g + p.opts.heuristic_weight * h,
		g, pos
	};
}

OpenNode make_open_bwd(float g, WorldPos pos, const BiAStarParams& p)
{
	const float h = heuristic::heuristic(p.opts.start, pos, p.opts);
	return OpenNode {
		g + p.opts.heuristic_weight * h,
		g, pos
	};
}

void note_need(BiAStarParams& p, BlockPos bp)
{
	if (p.need_seen.insert(bp).second) {
		p.need_blocks.push_back(bp);
	}
}

void clear_need(BiAStarParams& p)
{
	p.need_blocks.clear();
	p.need_seen.clear();
}

std::optional<NodeInfo> map_lookup(BiAStarParams& p, WorldPos pos)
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

bool check_path_cost(DistMap& dist, WorldPos cur, WorldPos nxt,
	float cur_g, float* out_g, const PathOpts& opts)
{
	const float ng = cur_g + heuristic::edge_cost(cur, nxt, opts);
	*out_g = ng;

	const auto it = dist.find(nxt);
	if (it != dist.end() && ng >= it->second) {
		return true; // skip
	}
	return false;
}

void maybe_update_mu(BiAStarParams& p, WorldPos n)
{
	const auto fit = p.dist_f.find(n);
	const auto bit = p.dist_b.find(n);
	if (fit == p.dist_f.end() || bit == p.dist_b.end()) {
		return;
	}
	const float c = fit->second + bit->second;
	if (c < p.mu) {
		p.mu = c;
		p.meet = n;
	}
}

// Expand cur in G. Missing neighbors are noted for need-data, not treated
// as walls. Returns false if any neighbor's block is absent: cur is not
// closed (caller must push it back and park). Partial neighbor inserts
// are fine; resume re-expands cur and the dist check skips duplicates.
bool expand_fwd(BiAStarParams& p, WorldPos cur, float cur_g)
{
	std::array<WorldPos, kMaxNeighbors> nbs {};
	const auto lookup = [&](WorldPos pos) { return map_lookup(p, pos); };
	const auto n = valid_neighbors(p.opts, cur, nbs.data(), nbs.size(), lookup);
	if (!n) { return false; }

	const std::size_t total = *n;
	for (std::size_t i = 0; i < total; ++i) {
		const WorldPos nxt = nbs[i];

		float newcost = 0;
		if (check_path_cost(p.dist_f, cur, nxt, cur_g, &newcost, p.opts)) {
			continue;
		}

		p.dist_f[nxt] = newcost;
		p.came_from_f[nxt] = cur;
		p.open_f.push(make_open_fwd(newcost, nxt, p));
		maybe_update_mu(p, nxt);
	}

	return true;
}

// Expand cur in G^R (incoming edges in G).
bool expand_bwd(BiAStarParams& p, WorldPos cur, float cur_g)
{
	std::array<WorldPos, kMaxNeighbors> nbs {};
	const auto lookup = [&](WorldPos pos) { return map_lookup(p, pos); };
	const auto n = valid_reverse_neighbors(
		p.opts, cur, nbs.data(), nbs.size(), lookup);
	if (!n) { return false; }

	const std::size_t total = *n;
	for (std::size_t i = 0; i < total; ++i) {
		const WorldPos nxt = nbs[i];

		float newcost = 0;
		if (check_path_cost(p.dist_b, cur, nxt, cur_g, &newcost, p.opts)) {
			continue;
		}

		p.dist_b[nxt] = newcost;
		p.came_from_b[nxt] = cur;
		p.open_b.push(make_open_bwd(newcost, nxt, p));
		maybe_update_mu(p, nxt);
	}

	return true;
}

void reconstruct_path(BiAStarParams& p)
{
	p.path.clear();
	WorldPos cur = p.meet;
	p.path.push_back(cur);
	while (!(cur == p.opts.start)) {
		const auto it = p.came_from_f.find(cur);
		if (it == p.came_from_f.end()) {
			p.path.clear();
			p.fail = "cpathfind: broken came_from";
			return;
		}
		cur = it->second;
		p.path.push_back(cur);
	}
	std::reverse(p.path.begin(), p.path.end());

	cur = p.meet;
	while (!(cur == p.opts.goal)) {
		const auto it = p.came_from_b.find(cur);
		if (it == p.came_from_b.end()) {
			p.path.clear();
			p.fail = "cpathfind: broken came_from";
			return;
		}
		cur = it->second;
		p.path.push_back(cur);
	}
}

BiAStarStats snapshot_stats(const BiAStarParams& p)
{
	BiAStarStats s;
	s.closed = p.exp_f + p.exp_b;
	s.expansions = s.closed;
	const auto disc_f = static_cast<std::uint32_t>(p.dist_f.size());
	const auto disc_b = static_cast<std::uint32_t>(p.dist_b.size());
	const auto open_f = disc_f > p.exp_f ? disc_f - p.exp_f : 0;
	const auto open_b = disc_b > p.exp_b ? disc_b - p.exp_b : 0;
	s.open = open_f + open_b;
	s.heap = static_cast<std::uint32_t>(p.open_f.size() + p.open_b.size());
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

void biastar_to_lua(lua_State* L, BiAStarResult& r)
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
	lua_pushstring(L, side_pick_name(r.side_pick));
	lua_setfield(L, -2, "side_pick");
	push_stats(L, r.stats);
	lua_setfield(L, -2, "stats");
}

void biastar_post(BiAStarParams& p, bool park)
{
	auto out = std::make_unique<BiAStarResult>();
	out->start = p.opts.start;
	out->goal = p.opts.goal;
	out->heuristic = p.opts.heuristic;
	out->heuristic_weight = p.opts.heuristic_weight;
	out->side_pick = p.opts.side_pick;
	out->suspended = park;
	if (park) {
		++p.parks;
		out->need_blocks = p.need_blocks;
	} else {
		out->path = p.path;
		out->fail = p.fail;
	}
	out->stats = snapshot_stats(p);
	WorkerManager::instance().post_result(std::move(out), biastar_to_lua);
}

void finish_fail(BiAStarParams& p, std::string reason)
{
	clear_need(p);
	p.path.clear();
	p.fail = std::move(reason);
	biastar_post(p, false);
}

void finish_path(BiAStarParams& p)
{
	clear_need(p);
	p.fail.clear();
	if (p.path.empty()) {
		reconstruct_path(p);
	}
	biastar_post(p, false);
}

void park_need_data(BiAStarParams& p)
{
	p.path.clear();
	p.fail.clear();
	biastar_post(p, true);
}

void reensure_need_blocks(BiAStarParams& p)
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

void yield_park(BiAStarParams& p, coro_t::pull_type& yield)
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

std::optional<bool> seed_terminals(BiAStarParams& p)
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
	p.dist_f[p.opts.start] = 0;
	p.open_f.push(make_open_fwd(0, p.opts.start, p));
	p.dist_b[p.opts.goal] = 0;
	p.open_b.push(make_open_bwd(0, p.opts.goal, p));
	maybe_update_mu(p, p.opts.start);
	maybe_update_mu(p, p.opts.goal);
	return true;
}

void skip_stale(OpenQ& open, const DistMap& dist)
{
	while (!open.empty()) {
		const OpenNode& node = open.top();
		const auto it = dist.find(node.pos);
		if (node.g > it->second) {
			open.pop();
			continue;
		}
		break;
	}
}

bool side_done(const OpenQ& open, float mu)
{
	if (open.empty()) {
		return true;
	}
	return !(open.top().f < mu);
}

// Pick a side, then the caller expands that heap's min-f. Empty OPEN
// always yields to the live side. Tie → forward.
Side pick_side(const BiAStarParams& p)
{
	if (p.open_f.empty()) {
		return Side::Bwd;
	}
	if (p.open_b.empty()) {
		return Side::Fwd;
	}
	switch (p.opts.side_pick) {
	case SidePickKind::Alternating:
		return p.next_side;
	case SidePickKind::MinF:
		if (p.open_b.top().f < p.open_f.top().f) {
			return Side::Bwd;
		}
		return Side::Fwd;
	case SidePickKind::MinG:
		if (p.open_b.top().g < p.open_f.top().g) {
			return Side::Bwd;
		}
		return Side::Fwd;
	case SidePickKind::Cardinality:
	default: {
		// Unexpanded discovered nodes, not lazy heap size (stale
		// entries sit below the top). Lower-f-first starves a tiny
		// disconnected start while flooding a vast goal plain.
		const auto open_f = p.dist_f.size() > p.exp_f
			? p.dist_f.size() - p.exp_f : 0;
		const auto open_b = p.dist_b.size() > p.exp_b
			? p.dist_b.size() - p.exp_b : 0;
		if (open_b < open_f) {
			return Side::Bwd;
		}
		return Side::Fwd;
	}
	}
}

// The actual coroutine body.
void biastar_main(BiAStarParams& p, coro_t::pull_type& yield)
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

	if (p.opts.start == p.opts.goal) {
		p.exp_f = 1;
		p.path.push_back(p.opts.start);
		finish_path(p);
		return;
	}

	std::uint32_t slice = 0;
	for (;;) {
		if (p.exp_f + p.exp_b >= p.opts.max_expansions) {
			finish_fail(p, "cpathfind: expansion limit");
			return;
		}
		skip_stale(p.open_f, p.dist_f);
		skip_stale(p.open_b, p.dist_b);
		// One frontier empty before any meeting: that side closed every
		// reachable node without joining the other tree. Further work on
		// the live side cannot create a start–goal path.
		if ((p.open_f.empty() || p.open_b.empty())
			&& !(p.mu < std::numeric_limits<float>::infinity())) {
			finish_fail(p, "cpathfind: no path");
			return;
		}
		if (p.mu < std::numeric_limits<float>::infinity()
			&& side_done(p.open_f, p.mu)
			&& side_done(p.open_b, p.mu)) {
			finish_path(p);
			return;
		}
		const Side side = pick_side(p);
		OpenQ& open = side == Side::Fwd ? p.open_f : p.open_b;
		const DistMap& dist = side == Side::Fwd ? p.dist_f : p.dist_b;
		const OpenNode node = open.top();
		open.pop();
		const auto dit = dist.find(node.pos);
		if (node.g > dit->second) {
			continue;
		}
		maybe_update_mu(p, node.pos);
		const bool ok = side == Side::Fwd
			? expand_fwd(p, node.pos, node.g)
			: expand_bwd(p, node.pos, node.g);
		if (!ok) {
			open.push(node);
			yield_park(p, yield);
			slice = 0;
			continue;
		}
		if (side == Side::Fwd) {
			++p.exp_f;
		} else {
			++p.exp_b;
		}
		p.next_side = side == Side::Fwd ? Side::Bwd : Side::Fwd;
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
JobReturn biastar_job(BiAStarParams& p, BiAStarResume*, JobId)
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
			biastar_main(p, source);
		});
	}
	(*p.coroutine)(); // Run coroutine until finish or yield.
	return {.suspend = static_cast<bool>(*p.coroutine)};
}

PostStatus begin_biastar(const PathOpts& opts)
{
	auto params = std::make_unique<BiAStarParams>();
	params->opts = opts;
	params->opts.heuristic = heuristic::resolve_heuristic(params->opts);
	return WorkerManager::instance().post_job(std::move(params), biastar_job);
}

PostStatus resume_biastar(JobId id)
{
	return WorkerManager::instance().resume_job(
		id, std::make_unique<BiAStarResume>());
}

} // namespace

extern "C" {

static int l_begin_biastar(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const PathOpts opts = check_path_request(L, 1);
	const PostStatus st = begin_biastar(opts);
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_QUEUE);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

static int l_resume_biastar(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = resume_biastar(id);
	if (!st.success) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_FAILED_TO_RESUME);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(st.job_id));
	return 1;
}

} // extern "C"

void register_biastar(lua_State* L)
{
	lua_pushcfunction(L, l_begin_biastar);
	lua_setfield(L, -2, "begin_biastar");
	lua_pushcfunction(L, l_resume_biastar);
	lua_setfield(L, -2, "resume_biastar");
}

} // namespace cpp
