#pragma once

// Occupancy for walkable collision LOS. Non-walkable skips; regular
// (shape_id 0) is a solid cube; otherwise rotate_collision_boxes fills
// the caller's AABB buffer. The raycast kernel slab-tests those boxes.

#include "cid.hpp"
#include "cid_boxes.hpp"
#include "mapblock.hpp"
#include "occupancy_grid.hpp"
#include "raycast.hpp"

namespace cpp {
namespace raycast {

struct WalkableBoxes {
	VoxelClass classify(const MapNode& node) const
	{
		const auto flags = CidLibrary::instance().get(node.param0);
		if ((flags & kCidWalkable) == 0) {
			return VoxelClass::Skip;
		}
		if (CidLibrary::instance().collision(node.param0).shape_id == 0) {
			return VoxelClass::Solid;
		}
		return VoxelClass::Custom;
	}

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

inline std::uint8_t fill_occupancy_grid(const MapBlock& blk, WalkableBoxes,
	std::uint8_t* grid)
{
	const auto& lib = CidLibrary::instance();
	const std::uint8_t* flags = lib.flags_data();
	const std::uint16_t* shape = lib.shape_id_data();
	const auto& nodes = blk.data();
	std::uint8_t bits = 0;
	for (int i = 0; i < kMapBlockNodes; ++i) {
		const std::uint16_t cid = nodes[i].param0;
		if ((flags[cid] & kCidWalkable) == 0) {
			grid[i] = static_cast<std::uint8_t>(VoxelClass::Skip);
		} else if (shape[cid] == 0) {
			grid[i] = static_cast<std::uint8_t>(VoxelClass::Solid);
		} else {
			grid[i] = static_cast<std::uint8_t>(VoxelClass::Custom);
		}
		bits |= grid[i];
	}
	return bits;
}

} // namespace raycast
} // namespace cpp
