#include "cluster.hpp"
#include "floodfill.hpp"

#include <cstdint>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cpp {

WorldPos cluster_centroid(const std::vector<WorldPos>& nodes)
{
	if (nodes.empty()) {
		return {};
	}
	const std::int64_t n = static_cast<std::int64_t>(nodes.size());
	std::int64_t sx = 0;
	std::int64_t sy = 0;
	std::int64_t sz = 0;
	for (WorldPos p : nodes) {
		sx += p.x;
		sy += p.y;
		sz += p.z;
	}
	WorldPos best = nodes.front();
	__int128 best_d2 = 0;
	bool first = true;
	for (WorldPos p : nodes) {
		const __int128 dx = static_cast<__int128>(n) * p.x - sx;
		const __int128 dy = static_cast<__int128>(n) * p.y - sy;
		const __int128 dz = static_cast<__int128>(n) * p.z - sz;
		const __int128 d2 = dx * dx + dy * dy + dz * dz;
		if (first || d2 < best_d2) {
			best = p;
			best_d2 = d2;
			first = false;
		}
	}
	return best;
}

std::vector<Cluster> cluster_hits(const std::vector<WorldPos>& hits)
{
	std::unordered_set<WorldPos, WorldPosHash> members(
		hits.begin(), hits.end());
	std::unordered_set<WorldPos, WorldPosHash> seen;
	seen.reserve(hits.size());
	std::vector<Cluster> out;
	auto is_member = [&](WorldPos p) {
		return members.contains(p);
	};
	for (WorldPos start : hits) {
		if (seen.contains(start)) {
			continue;
		}
		Cluster c;
		floodfill_faces(start, is_member, seen, [&](WorldPos p) {
			c.nodes.push_back(p);
		});
		c.centroid = cluster_centroid(c.nodes);
		out.push_back(std::move(c));
	}
	return out;
}

void filter_clusters(std::vector<Cluster>* clusters, ClusterFilter filter)
{
	std::erase_if(*clusters, [filter](const Cluster& c) {
		const auto n = c.nodes.size();
		return n < filter.min_size || n > filter.max_size;
	});
}

} // namespace cpp
