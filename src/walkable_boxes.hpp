#pragma once

// Occupancy for walkable collision LOS. Non-walkable skips; regular
// (shape_id 0) is a solid cube; otherwise rotate_collision_boxes fills
// the caller's AABB buffer. The raycast kernel slab-tests those boxes.

#include "cid.hpp"
#include "cid_boxes.hpp"
#include "mapblock.hpp"

namespace cpp {

struct WalkableBoxes {
	int operator()(WorldPos, const MapNode& node, Aabb* out, int cap) const
	{
		const auto flags = CidLibrary::instance().get(node.param0);
		if ((flags & kCidWalkable) == 0) {
			return 0;
		}
		const CidCollision col = CidLibrary::instance().collision(node.param0);
		if (col.shape_id == 0) {
			return -1;
		}
		return rotate_collision_boxes(
			CidLibrary::instance().shape(col.shape_id),
			col.paramtype2, node.param2, out, cap);
	}
};

} // namespace cpp
