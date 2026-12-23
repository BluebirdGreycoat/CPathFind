#pragma once

// Generic BFS flood-fill over a discrete WorldPos graph. Unit-cost
// 6-dir membership is Dijkstra with every edge cost 1. No Lua, no
// MapJob: later jobs reuse this without the cluster package.

#include "mapblock.hpp"

#include <cstdint>
#include <limits>
#include <vector>

namespace cpp {

// Face-adjacent offsets (±X, ±Y, ±Z). 18/26 later pass a different
// neighbor callable into floodfill; this table stays 6-dir.
inline constexpr int kFaceDelta[6][3] = {
	{1, 0, 0}, {-1, 0, 0},
	{0, 1, 0}, {0, -1, 0},
	{0, 0, 1}, {0, 0, -1},
};

// Call fn(WorldPos) for each face neighbor that still fits in MapInt.
// Overflow is skipped, not wrapped.
template<typename Fn>
void for_each_face_neighbor(WorldPos pos, Fn fn)
{
	const auto lo = std::numeric_limits<MapInt>::min();
	const auto hi = std::numeric_limits<MapInt>::max();
	for (const auto& d : kFaceDelta) {
		const std::int32_t nx = static_cast<std::int32_t>(pos.x) + d[0];
		const std::int32_t ny = static_cast<std::int32_t>(pos.y) + d[1];
		const std::int32_t nz = static_cast<std::int32_t>(pos.z) + d[2];
		if (nx < lo || nx > hi || ny < lo || ny > hi
			|| nz < lo || nz > hi) {
			continue;
		}
		fn(WorldPos {
			static_cast<MapInt>(nx),
			static_cast<MapInt>(ny),
			static_cast<MapInt>(nz),
		});
	}
}

struct FaceNeighbors {
	template<typename Fn>
	void operator()(WorldPos pos, Fn fn) const
	{
		for_each_face_neighbor(pos, fn);
	}
};

// BFS from start. Neighbors(pos, push) enumerates candidates; IsMember
// is the open set; Seen::insert returns {it, inserted} like
// unordered_set. OnVisit runs once per newly reached node, including
// start. Seen is stateful (Metrics-style); the rest are by value.
template<typename Neighbors, typename IsMember, typename Seen,
	typename OnVisit>
void floodfill(WorldPos start, Neighbors neighbors, IsMember is_member,
	Seen& seen, OnVisit on_visit)
{
	if (!seen.insert(start).second) {
		return;
	}
	on_visit(start);
	std::vector<WorldPos> q { start };
	std::size_t h = 0;
	while (h < q.size()) {
		const WorldPos cur = q[h++];
		neighbors(cur, [&](WorldPos nxt) {
			if (!is_member(nxt)) {
				return;
			}
			if (!seen.insert(nxt).second) {
				return;
			}
			on_visit(nxt);
			q.push_back(nxt);
		});
	}
}

template<typename IsMember, typename Seen, typename OnVisit>
void floodfill_faces(WorldPos start, IsMember is_member, Seen& seen,
	OnVisit on_visit)
{
	floodfill(start, FaceNeighbors {}, is_member, seen, on_visit);
}

} // namespace cpp
