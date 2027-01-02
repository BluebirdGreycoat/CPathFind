#pragma once

// Occupancy for walkable collision LOS. Non-walkable skips; regular
// (shape_id 0) is a solid cube; otherwise rotate_collision_boxes fills
// the caller's AABB buffer. The raycast kernel slab-tests those boxes.
// WalkableOrLiquidBoxes is the liquids=true Extra-null / Custom leftover.
// OverrideBoxes is job-local open/closed CID policy; Extra must be
// stripped when either list is nonempty (mips cannot encode it).

#include "cid.hpp"
#include "cid_boxes.hpp"
#include "content_id_list.hpp"
#include "mapblock.hpp"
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

// WalkableBoxes plus kCidLiquid. Non-walkable water is typically
// shape_id 0 (full cube). Custom liquid boxes still slab. Extra-null
// and Custom leftover use this when liquids=true. Do not use it to
// fill the walkable Extra grid.
struct WalkableOrLiquidBoxes {
	VoxelClass classify(const MapNode& node) const
	{
		const auto flags = CidLibrary::instance().get(node.param0);
		if ((flags & (kCidWalkable | kCidLiquid)) == 0) {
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
		if ((flags & (kCidWalkable | kCidLiquid)) == 0) {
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

// Closed-override collider: collision boxes, or a full cube if the
// node has none (shape_id 0). Same leftover as a walkable regular.
inline VoxelClass classify_collider(const MapNode& node)
{
	if (CidLibrary::instance().collision(node.param0).shape_id == 0) {
		return VoxelClass::Solid;
	}
	return VoxelClass::Custom;
}

inline int fill_collider_boxes(const MapNode& node, Aabb* out, int cap)
{
	const CidCollision col = CidLibrary::instance().collision(node.param0);
	if (col.shape_id == 0) {
		return -1;
	}
	return rotate_collision_boxes(
		CidLibrary::instance().shape(col.shape_id),
		col.paramtype2, node.param2, out, cap);
}

// Job-local occupancy. Open CIDs skip (no slab). Closed CIDs collide.
// Open wins if a CID is in both. Neither: WalkableBoxes, or
// WalkableOrLiquidBoxes when liquids is set.
struct OverrideBoxes {
	const ContentIDList& open;
	const ContentIDList& closed;
	bool liquids = false;

	VoxelClass classify(const MapNode& node) const
	{
		if (contains_cid(open, node.param0)) {
			return VoxelClass::Skip;
		}
		if (contains_cid(closed, node.param0)) {
			return classify_collider(node);
		}
		if (liquids) {
			return WalkableOrLiquidBoxes {}.classify(node);
		}
		return WalkableBoxes {}.classify(node);
	}

	int operator()(WorldPos pos, const MapNode& node, Aabb* out, int cap) const
	{
		if (contains_cid(open, node.param0)) {
			return 0;
		}
		if (contains_cid(closed, node.param0)) {
			return fill_collider_boxes(node, out, cap);
		}
		if (liquids) {
			return WalkableOrLiquidBoxes {}(pos, node, out, cap);
		}
		return WalkableBoxes {}(pos, node, out, cap);
	}
};

} // namespace raycast
} // namespace cpp
