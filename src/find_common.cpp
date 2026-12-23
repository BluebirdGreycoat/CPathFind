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

void FindResult::to_lua(lua_State* L)
{
	using namespace lua;
	CidLibrary& lib = CidLibrary::instance();
	const int result_i = absindex(L, -1);

	const int nodes_i = push_table(L, 0, static_cast<int>(counts.size()));
	if (counts_only) {
		for (const auto& kv : counts) {
			const std::string_view name = lib.name(kv.first);
			if (name.empty()) {
				continue;
			}
			set_number_field(L, name, static_cast<lua_Number>(kv.second));
		}
	} else {
		int pos_i = 0;
		if (all_positions) {
			pos_i = push_table(L, static_cast<int>(hits.size()), 0);
		}

		// One {x,y,z} table per hit. If all_positions is on, the same table
		// is stored in result.positions (scan order) and in result.nodes[name]
		// (lua_pushvalue alias, not a second allocation).
		std::unordered_map<std::uint16_t, int> name_len;
		name_len.reserve(counts.size());
		int flat_i = 0;
		for (const FindHit& hit : hits) {
			const std::string_view name = lib.name(hit.cid);
			if (name.empty()) {
				continue;
			}
			push_xyz(L, hit.pos.x, hit.pos.y, hit.pos.z);
			if (pos_i != 0) {
				dup_rawseti(L, pos_i, ++flat_i);
			}
			std::uint32_t hint = 0;
			if (const auto it = counts.find(hit.cid); it != counts.end()) {
				hint = it->second;
			}
			append_named_array(L, nodes_i, name, static_cast<int>(hint),
				++name_len[hit.cid]);
		}
		if (pos_i != 0) {
			set_field(L, result_i, "positions");
		}
	}
	set_field(L, result_i, "nodes");

	push_table(L, 0, static_cast<int>(groups.size()));
	for (const GroupQuery& g : groups) {
		std::uint32_t n = 0;
		for (std::uint16_t cid : g.members) {
			if (const auto it = counts.find(cid); it != counts.end()) {
				n += it->second;
			}
		}
		set_number_field(L, g.key, static_cast<lua_Number>(n));
	}
	set_field(L, result_i, "groups");
}

} // namespace cpp
