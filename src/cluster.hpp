#pragma once

// Connected-component clustering over a sparse WorldPos hit list.
// Stage 2 is cluster_hits (6-dir flood-fill). Stage 3 is
// filter_clusters. The find_clusters job sequences these after
// scan_area; they do not know MapJob or Lua.

#include "mapblock.hpp"

#include <cstdint>
#include <vector>

namespace cpp {

struct Cluster {
	std::vector<WorldPos> nodes;
	WorldPos centroid {};
};

struct ClusterFilter {
	std::uint32_t min_size = 1;
};

// Integer member nearest the arithmetic mean. Empty nodes is not
// called; returns {} if it is.
WorldPos cluster_centroid(const std::vector<WorldPos>& nodes);

// Stage 2: 6-dir components of hits. Each pos belongs to one cluster.
// Seed order is the hit list order (scan order).
std::vector<Cluster> cluster_hits(const std::vector<WorldPos>& hits);

// Stage 3: drop clusters with fewer than filter.min_size members.
void filter_clusters(std::vector<Cluster>* clusters, ClusterFilter filter);

} // namespace cpp
