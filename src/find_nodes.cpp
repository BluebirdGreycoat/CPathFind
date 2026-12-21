// Stackful-coroutine find-nodes-in-area job. Work runs on the worker
// thread and must not call lua_*. to_lua runs on the server thread from
// poll_results and fills an existing table. register_* owns
// lua_pushcfunction / lua_setfield; luaopen_cpathfind only calls that
// register function. Keep the why/what/how on the two-flag park split
// with the job() that sets both.
//
// Copy this package for later "find nodes under conditions" jobs: keep
// bulk-ensure and the CID-only voxel walk, and replace the predicate
// inside scan_block. Lua copies nodenames as-is; name/group -> CID runs
// on the worker. to_lua still maps CID -> name on the server thread.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "find_nodes.hpp"
#include "cid.hpp"
#include "map_view.hpp"
#include "worker.hpp"
#include "l_utils.hpp"
#include "lua_errors.hpp"
#include "macro_common.hpp"

#include <boost/coroutine2/coroutine.hpp>
#include <boost/scope_exit.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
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

// Same cap as engine MAX_WORKING_VOLUME (inclusive AABB).
constexpr std::uint64_t kMaxWorkingVolume = 150000000ULL;
// Compact wanted-CID array. Raise this to keep larger specialized groups
// on the list-walk scan; unique CIDs beyond it promote to the 64k tables.
constexpr std::size_t kCompactWanted = 8;
constexpr std::string_view kGroupPrefix = "group:";
constexpr std::string_view kApiMisuse = "API misuse";

struct GroupQuery {
	std::string key;
	std::vector<std::uint16_t> members;
};

struct FindNodesStats {
	std::uint32_t mapblocks = 0;
	std::uint32_t parks = 0;
	std::uint32_t need = 0;
	std::uint32_t ms = 0;
	std::uint32_t work_ms = 0;
	std::uint32_t scanned = 0;
	std::uint32_t matches = 0;
	std::string error;
};

struct FindNodesHit {
	std::uint16_t cid = 0;
	WorldPos pos {};
};

// Dense 64k tables and the compact CID array live together. Translate
// starts on the array (specialized groups: lava, chest) and promotes to
// dense if unique CIDs exceed kCompactWanted. Scan instantiates two
// loops and picks once; the representations are different algorithms,
// so they cannot share a pointer and do not branch per voxel.
struct CidWanted {
	std::vector<std::uint8_t> flags;
	std::vector<std::uint32_t> counts;
	std::array<std::uint16_t, kCompactWanted> list {};
	std::array<std::uint32_t, kCompactWanted> list_counts {};
	std::size_t list_n = 0;

	bool compact() const
	{
		return flags.empty();
	}
};

struct FindNodesParams {
	WorldPos minp {};
	WorldPos maxp {};
	bool all_positions = false;
	bool counts_only = false;
	MapView view;
	std::vector<std::string> queries;
	std::string error;
	CidWanted wanted;
	std::vector<FindNodesHit> hits;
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

struct FindNodesResult {
	bool suspended = false;
	bool all_positions = false;
	bool counts_only = false;
	std::vector<BlockPos> need_blocks;
	std::vector<GroupQuery> groups;
	std::unordered_map<std::uint16_t, std::uint32_t> counts;
	std::vector<FindNodesHit> hits;
	FindNodesStats stats;
};

// Empty dummy. Needed BlockPoses live on params.need_blocks across park.
// Do not keep pointers into resume (use-after-free after settle).
struct FindNodesResume {};

void sort_aabb(WorldPos& minp, WorldPos& maxp)
{
	if (minp.x > maxp.x) {
		std::swap(minp.x, maxp.x);
	}
	if (minp.y > maxp.y) {
		std::swap(minp.y, maxp.y);
	}
	if (minp.z > maxp.z) {
		std::swap(minp.z, maxp.z);
	}
}

std::uint64_t aabb_volume(WorldPos minp, WorldPos maxp)
{
	const std::uint64_t dx = static_cast<std::uint64_t>(
		static_cast<std::int32_t>(maxp.x) - static_cast<std::int32_t>(minp.x)
			+ 1);
	const std::uint64_t dy = static_cast<std::uint64_t>(
		static_cast<std::int32_t>(maxp.y) - static_cast<std::int32_t>(minp.y)
			+ 1);
	const std::uint64_t dz = static_cast<std::uint64_t>(
		static_cast<std::int32_t>(maxp.z) - static_cast<std::int32_t>(minp.z)
			+ 1);
	return dx * dy * dz;
}

bool starts_with_group(std::string_view s)
{
	return s.size() >= kGroupPrefix.size()
		&& s.substr(0, kGroupPrefix.size()) == kGroupPrefix;
}

void promote_dense(CidWanted& w)
{
	w.flags.assign(kCidCount, 0);
	w.counts.assign(kCidCount, 0);
	for (std::size_t i = 0; i < w.list_n; ++i) {
		w.flags[w.list[i]] = 1;
	}
	w.list_n = 0;
}

void mark_wanted(CidWanted& w, std::uint16_t cid)
{
	if (!w.compact()) {
		w.flags[cid] = 1;
		return;
	}
	for (std::size_t i = 0; i < w.list_n; ++i) {
		if (w.list[i] == cid) {
			return;
		}
	}
	if (w.list_n >= kCompactWanted) {
		promote_dense(w);
		w.flags[cid] = 1;
		return;
	}
	w.list[w.list_n] = cid;
	w.list_counts[w.list_n] = 0;
	++w.list_n;
}

void add_named_query(FindNodesParams& p, std::string_view name)
{
	const auto cid = CidLibrary::instance().cid_of(name);
	if (!cid) {
		return;
	}
	mark_wanted(p.wanted, *cid);
}

void add_group_query(FindNodesParams& p, std::string_view query)
{
	for (const GroupQuery& g : p.groups) {
		if (g.key == query) {
			return;
		}
	}
	GroupQuery g;
	g.key = query;
	const std::string_view group = query.substr(kGroupPrefix.size());
	CidLibrary& lib = CidLibrary::instance();
	// Worker-thread translation: expand this group to member CIDs once.
	// Unused slots have empty names and are skipped. The voxel scan never
	// calls in_group.
	for (std::uint32_t cid = 0; cid < kCidCount; ++cid) {
		const auto c = static_cast<std::uint16_t>(cid);
		if (lib.name(c).empty()) {
			continue;
		}
		if (!lib.in_group(c, group)) {
			continue;
		}
		mark_wanted(p.wanted, c);
		g.members.push_back(c);
	}
	p.groups.push_back(std::move(g));
}

void add_nodenames_query(FindNodesParams& p, std::string_view query)
{
	if (starts_with_group(query)) {
		add_group_query(p, query);
	} else {
		add_named_query(p, query);
	}
}

// Worker-thread translation: expand nodenames / group: queries into
// CidWanted and GroupQuery members. The voxel scan never calls in_group.
void translate_queries(FindNodesParams& p)
{
	for (const std::string& q : p.queries) {
		add_nodenames_query(p, q);
	}
}

// Copy query strings only. Name/group -> CID is translate_queries on
// the worker. Bad types set params.error; do not luaL_error so the
// callback can report API misuse.
void copy_nodenames(lua_State* L, int table, FindNodesParams& p)
{
	lua_getfield(L, table, "nodenames");
	const int t = lua_type(L, -1);
	if (t == LUA_TSTRING) {
		std::size_t n = 0;
		const char* s = lua_tolstring(L, -1, &n);
		p.queries.emplace_back(s, n);
		lua_pop(L, 1);
		return;
	}
	if (t != LUA_TTABLE) {
		p.error = kApiMisuse;
		lua_pop(L, 1);
		return;
	}
	const int n = static_cast<int>(lua_objlen(L, -1));
	p.queries.reserve(static_cast<std::size_t>(n));
	for (int i = 1; i <= n; ++i) {
		lua_rawgeti(L, -1, i);
		if (lua_type(L, -1) != LUA_TSTRING) {
			p.error = kApiMisuse;
			lua_pop(L, 2);
			return;
		}
		std::size_t len = 0;
		const char* s = lua_tolstring(L, -1, &len);
		p.queries.emplace_back(s, len);
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
}

void note_need(FindNodesParams& p, BlockPos bp)
{
	if (p.need_seen.insert(bp).second) {
		p.need_blocks.push_back(bp);
	}
}

void clear_need(FindNodesParams& p)
{
	p.need_blocks.clear();
	p.need_seen.clear();
}

void push_stats(lua_State* L, const FindNodesStats& s)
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

FindNodesStats snapshot_stats(const FindNodesParams& p)
{
	using std::chrono::duration_cast;
	using std::chrono::milliseconds;
	using std::chrono::steady_clock;

	const auto elapsed = steady_clock::now() - p.started_at;
	const auto live = steady_clock::now() - p.work_slice_t0;
	const auto total_ms = duration_cast<milliseconds>(elapsed).count();
	const auto work_ms = p.work_ms + duration_cast<milliseconds>(live).count();

	FindNodesStats s;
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

void find_nodes_to_lua(lua_State* L, FindNodesResult& r)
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
		for (const FindNodesHit& hit : r.hits) {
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

void find_nodes_post(FindNodesParams& p, bool park)
{
	auto out = std::make_unique<FindNodesResult>();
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
		if (p.wanted.compact()) {
			for (std::size_t i = 0; i < p.wanted.list_n; ++i) {
				const std::uint32_t n = p.wanted.list_counts[i];
				if (n != 0) {
					out->counts[p.wanted.list[i]] = n;
				}
			}
		} else {
			for (std::size_t cid = 0; cid < kCidCount; ++cid) {
				if (!p.wanted.flags[cid]) {
					continue;
				}
				const std::uint32_t n = p.wanted.counts[cid];
				if (n != 0) {
					out->counts[static_cast<std::uint16_t>(cid)] = n;
				}
			}
		}
	}
	out->stats = snapshot_stats(p);
	if (park) {
		out->stats.need = static_cast<std::uint32_t>(out->need_blocks.size());
	} else {
		out->stats.need = 0;
	}
	WorkerManager::instance().post_result(std::move(out), find_nodes_to_lua);
}

void finish_ok(FindNodesParams& p)
{
	clear_need(p);
	find_nodes_post(p, false);
}

void finish_error(FindNodesParams& p)
{
	if (p.error.empty()) {
		p.error = kApiMisuse;
	}
	clear_need(p);
	find_nodes_post(p, false);
}

void park_need_data(FindNodesParams& p)
{
	find_nodes_post(p, true);
}

void reensure_need_blocks(FindNodesParams& p)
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

void yield_park(FindNodesParams& p, coro_t::pull_type& yield)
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

// Per-mapblock sparse scan of the AABB, not a scan of every world
// position. Converts minp/maxp to covering BlockPos (16^3) and
// ensure()s each once. Missing cache entries go into need_blocks for
// one park. scan_area does the dense CID voxel walk after this.
void ensure_coverage(FindNodesParams& p)
{
	clear_need(p);
	const BlockPos bmin = world_to_block(p.minp);
	const BlockPos bmax = world_to_block(p.maxp);
	// Inclusive mapblock cuboid covering the node AABB. Arithmetic >>
	// (world_to_block) is monotonic, so bmin <= bmax on each axis after
	// sort_aabb. int loops avoid wrapping int16 at the world edge.
	const int x0 = bmin.x;
	const int x1 = bmax.x;
	const int y0 = bmin.y;
	const int y1 = bmax.y;
	const int z0 = bmin.z;
	const int z1 = bmax.z;
	for (int bz = z0; bz <= z1; ++bz) {
		for (int by = y0; by <= y1; ++by) {
			for (int bx = x0; bx <= x1; ++bx) {
				const BlockPos bp {
					static_cast<std::int16_t>(bx),
					static_cast<std::int16_t>(by),
					static_cast<std::int16_t>(bz),
				};
				if (!p.view.ensure(bp)) {
					note_need(p, bp);
				}
			}
		}
	}
}

// Overlap of local [0, 15] with [minp - origin, maxp - origin] on one
// axis. origin is world of local 0 (block << 4). Interior blocks get
// the full 16; edges clip to the AABB. False if this axis misses.
bool clip_local(std::int32_t origin, int minp, int maxp, int& lo, int& hi)
{
	lo = std::max(0, minp - static_cast<int>(origin));
	hi = std::min(kMapBlockSize - 1, maxp - static_cast<int>(origin));
	return lo <= hi;
}

// Compact: linear walk of the CID list. Dense: flags[cid]. Compile-time
// Compact picks one algorithm; this is the predicate later "find under
// conditions" jobs replace.
template<bool Compact>
bool match_cid(CidWanted& w, std::uint16_t cid)
{
	if constexpr (Compact) {
		for (std::size_t i = 0; i < w.list_n; ++i) {
			if (w.list[i] != cid) {
				continue;
			}
			++w.list_counts[i];
			return true;
		}
		return false;
	} else {
		if (!w.flags[cid]) {
			return false;
		}
		++w.counts[cid];
		return true;
	}
}

// One mapblock as a unit: local lookup, then dense CID walk of the AABB
// overlap. Local z, y, x (x-fastest) so loads are sequential in
// MapBlock::data() (index = lz * 256 + ly * 16 + lx). WorldPos is
// origin + local, in int32 so a negative block index << 4 does not wrap
// int16 early. CountsOnly skips hits.push_back; match_cid still counts.
template<bool Compact, bool CountsOnly>
void scan_block(FindNodesParams& p, BlockPos bp)
{
	const std::int32_t ox = static_cast<std::int32_t>(bp.x) << kMapBlockSizeBits;
	const std::int32_t oy = static_cast<std::int32_t>(bp.y) << kMapBlockSizeBits;
	const std::int32_t oz = static_cast<std::int32_t>(bp.z) << kMapBlockSizeBits;
	int lx0 = 0;
	int lx1 = 0;
	int ly0 = 0;
	int ly1 = 0;
	int lz0 = 0;
	int lz1 = 0;
	if (!clip_local(ox, p.minp.x, p.maxp.x, lx0, lx1)
		|| !clip_local(oy, p.minp.y, p.maxp.y, ly0, ly1)
		|| !clip_local(oz, p.minp.z, p.maxp.z, lz0, lz1)) {
		return;
	}
	const MapBlock* blk = p.view.block(bp);
	if (!blk) {
		return;
	}
	const auto& data = blk->data();
	for (int lz = lz0; lz <= lz1; ++lz) {
		for (int ly = ly0; ly <= ly1; ++ly) {
			const std::size_t row = static_cast<std::size_t>(
				(lz * kMapBlockSize + ly) * kMapBlockSize + lx0);
			const MapNode* node = data.data() + row;
			for (int lx = lx0; lx <= lx1; ++lx, ++node) {
				++p.scanned;
				const std::uint16_t cid = node->param0;
				if (!match_cid<Compact>(p.wanted, cid)) {
					continue;
				}
				++p.matches;
				if constexpr (!CountsOnly) {
					p.hits.push_back(FindNodesHit {
						cid,
						WorldPos {
							static_cast<std::int16_t>(ox + lx),
							static_cast<std::int16_t>(oy + ly),
							static_cast<std::int16_t>(oz + lz),
						},
					});
				}
			}
		}
	}
}

// Covering mapblocks in Z, Y, X. Each 16^3 is looked up once and
// scanned as a unit. This is not a world-linear AABB walk, which would
// hop between snapshots at every 16-node boundary.
template<bool Compact, bool CountsOnly>
void scan_area_impl(FindNodesParams& p)
{
	const BlockPos bmin = world_to_block(p.minp);
	const BlockPos bmax = world_to_block(p.maxp);
	const int x0 = bmin.x;
	const int x1 = bmax.x;
	const int y0 = bmin.y;
	const int y1 = bmax.y;
	const int z0 = bmin.z;
	const int z1 = bmax.z;
	for (int bz = z0; bz <= z1; ++bz) {
		for (int by = y0; by <= y1; ++by) {
			for (int bx = x0; bx <= x1; ++bx) {
				const BlockPos bp {
					static_cast<std::int16_t>(bx),
					static_cast<std::int16_t>(by),
					static_cast<std::int16_t>(bz),
				};
				scan_block<Compact, CountsOnly>(p, bp);
			}
		}
	}
}

template<bool Compact>
void scan_area_counts(FindNodesParams& p)
{
	if (p.counts_only) {
		scan_area_impl<Compact, true>(p);
	} else {
		scan_area_impl<Compact, false>(p);
	}
}

// TODO: this pick uses only unique CID count (kCompactWanted). AABB
// volume can flip the tradeoff: a huge box favors flags[cid] even for
// small N, and a tiny box can make the 64k tables more expensive than
// the scan. Worth measuring if this job is ever a bottleneck.
void scan_area(FindNodesParams& p)
{
	// One-time pick after translate (compact vs dense, and CountsOnly).
	// Do not test those flags in the voxel loop: that would still be
	// two algorithms behind a branch, and a pointer cannot unify
	// list-walk with flags[cid].
	if (p.wanted.compact()) {
		scan_area_counts<true>(p);
	} else {
		scan_area_counts<false>(p);
	}
}

void find_nodes_main(FindNodesParams& p, coro_t::pull_type& yield)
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
	translate_queries(p);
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
JobReturn find_nodes_job(FindNodesParams& p, FindNodesResume*, JobId)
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
			find_nodes_main(p, source);
		});
	}
	(*p.coroutine)(); // Run coroutine until finish or yield.
	return {.suspend = static_cast<bool>(*p.coroutine)};
}

PostStatus begin_find_nodes(std::unique_ptr<FindNodesParams> params)
{
	return WorkerManager::instance().post_job(
		std::move(params), find_nodes_job);
}

PostStatus resume_find_nodes(JobId id)
{
	return WorkerManager::instance().resume_job(
		id, std::make_unique<FindNodesResume>());
}

} // namespace

extern "C" {

static int l_begin_find_nodes(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);
	auto params = std::make_unique<FindNodesParams>();
	params->minp = check_named_pos(L, 1, "minp");
	params->maxp = check_named_pos(L, 1, "maxp");
	sort_aabb(params->minp, params->maxp);
	copy_nodenames(L, 1, *params);
	params->all_positions = optional_bool(L, 1, "all_positions", false);
	params->counts_only = optional_bool(L, 1, "counts_only", false);

	const PostStatus st = begin_find_nodes(std::move(params));
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_QUEUE);
}

static int l_resume_find_nodes(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = resume_find_nodes(id);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_RESUME);
}

} // extern "C"

void register_find_nodes(lua_State* L)
{
	set_cfunction(L, "begin_find_nodes", l_begin_find_nodes);
	set_cfunction(L, "resume_find_nodes", l_resume_find_nodes);
}

} // namespace cpp
