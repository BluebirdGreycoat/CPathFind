#pragma once

// Post-scan vis origins: one center ray, or AABB-culled face rays.
// Does not raycast. Fold vis bits back onto hits via owner[ray].

#include "aabb.hpp"
#include "mapblock.hpp"

#include <cstddef>
#include <vector>

namespace cpp {
namespace raycast {

// Slightly outside the node so voxel_axis of a -X/-Y/-Z face is the
// neighbor, not the source: floor(p+0.5) ties inward on negative faces.
constexpr float kFaceRayOutset = 1e-4f;

inline void emit_center_rays(const std::vector<WorldPos>& hits,
	std::vector<Vec3f>* origins, std::vector<WorldPos>* skip,
	std::vector<std::size_t>* owner)
{
	origins->clear();
	skip->clear();
	owner->clear();
	origins->reserve(hits.size());
	skip->reserve(hits.size());
	owner->reserve(hits.size());
	for (std::size_t i = 0; i < hits.size(); ++i) {
		const WorldPos p = hits[i];
		origins->push_back(node_center(p.x, p.y, p.z));
		skip->push_back(p);
		owner->push_back(i);
	}
}

// Front faces only: target strictly outside [center±0.5] on that axis.
// At most three rays per hit; none if target is inside the node.
inline void emit_face_rays(const std::vector<WorldPos>& hits, Vec3f target,
	std::vector<Vec3f>* origins, std::vector<std::size_t>* owner)
{
	origins->clear();
	owner->clear();
	origins->reserve(hits.size() * 3);
	owner->reserve(hits.size() * 3);
	const float o = 0.5f + kFaceRayOutset;
	for (std::size_t i = 0; i < hits.size(); ++i) {
		const float x = static_cast<float>(hits[i].x);
		const float y = static_cast<float>(hits[i].y);
		const float z = static_cast<float>(hits[i].z);
		if (target.x < x - 0.5f) {
			origins->push_back(Vec3f { x - o, y, z });
			owner->push_back(i);
		}
		if (target.x > x + 0.5f) {
			origins->push_back(Vec3f { x + o, y, z });
			owner->push_back(i);
		}
		if (target.y < y - 0.5f) {
			origins->push_back(Vec3f { x, y - o, z });
			owner->push_back(i);
		}
		if (target.y > y + 0.5f) {
			origins->push_back(Vec3f { x, y + o, z });
			owner->push_back(i);
		}
		if (target.z < z - 0.5f) {
			origins->push_back(Vec3f { x, y, z - o });
			owner->push_back(i);
		}
		if (target.z > z + 0.5f) {
			origins->push_back(Vec3f { x, y, z + o });
			owner->push_back(i);
		}
	}
}

inline void fold_ray_vis(const std::vector<char>& vis,
	const std::vector<std::size_t>& owner, std::size_t n_hits,
	std::vector<char>* hit_vis)
{
	hit_vis->assign(n_hits, 0);
	const std::size_t n = vis.size() < owner.size() ? vis.size()
		: owner.size();
	for (std::size_t i = 0; i < n; ++i) {
		if (vis[i] && owner[i] < n_hits) {
			(*hit_vis)[owner[i]] = 1;
		}
	}
}

} // namespace raycast
} // namespace cpp
