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

namespace detail {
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
