// Shared find-nodes scan (worker-thread, no lua_*) and result to_lua
// (server-thread).

#include "find_common.hpp"
#include "cid.hpp"
#include "l_utils.hpp"

extern "C" {
#include <lua.h>
}

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cpp {
namespace detail {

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

void add_named_query(CidWanted& w, std::string_view name)
{
	const auto cid = CidLibrary::instance().cid_of(name);
	if (!cid) {
		return;
	}
	mark_wanted(w, *cid);
}

void add_group_query(CidWanted& w, std::vector<GroupQuery>& groups,
	std::string_view query)
{
	for (const GroupQuery& g : groups) {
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
		mark_wanted(w, c);
		g.members.push_back(c);
	}
	groups.push_back(std::move(g));
}

void translate_queries(const std::vector<std::string>& queries, CidWanted& w,
	std::vector<GroupQuery>& groups)
{
	for (const std::string& q : queries) {
		if (starts_with_group(q)) {
			add_group_query(w, groups, q);
		} else {
			add_named_query(w, q);
		}
	}
}

void copy_wanted_counts(const CidWanted& w,
	std::unordered_map<std::uint16_t, std::uint32_t>& out)
{
	if (w.compact()) {
		for (std::size_t i = 0; i < w.list_n; ++i) {
			const std::uint32_t n = w.list_counts[i];
			if (n != 0) {
				out[w.list[i]] = n;
			}
		}
		return;
	}
	for (std::size_t cid = 0; cid < kCidCount; ++cid) {
		if (!w.flags[cid]) {
			continue;
		}
		const std::uint32_t n = w.counts[cid];
		if (n != 0) {
			out[static_cast<std::uint16_t>(cid)] = n;
		}
	}
}

void ensure_block_cuboid(MapView& view, BlockPos bmin, BlockPos bmax,
	std::vector<BlockPos>& need_blocks,
	std::unordered_set<BlockPos, BlockPosHash>& need_seen)
{
	need_blocks.clear();
	need_seen.clear();
	for_each_block_cuboid(bmin, bmax, [&](BlockPos bp) {
		if (!view.ensure(bp)) {
			if (need_seen.insert(bp).second) {
				need_blocks.push_back(bp);
			}
		}
	});
}

namespace {

void push_stats(lua_State* L, const FindStats& s)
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

} // namespace

void find_result_to_lua(lua_State* L, FindResult& r, const FindStats& stats)
{
	lua_pushboolean(L, r.suspended);
	lua_setfield(L, -2, "suspended");
	push_block_array(L, r.need_blocks);
	lua_setfield(L, -2, "need_blocks");
	push_stats(L, stats);
	lua_setfield(L, -2, "stats");
	if (r.suspended) {
		return;
	}
	if (!stats.error.empty()) {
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
		for (const FindHit& hit : r.hits) {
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

} // namespace detail
} // namespace cpp
