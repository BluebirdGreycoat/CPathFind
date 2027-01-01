#pragma once

// 16³ skip/solid/custom class bytes plus 8³/4³/2³ Open/Closed/Mixed
// mips. Janitor stores two OccupancyMips on MapBlockExtra (walkable
// and liquids). occupancy_index maps a world voxel into that array.
// fill_occupancy_grid is for Extra-vs-fill tests, not a DDA fallback.
// fill_mip_grids reduces occupancy into mip8/mip4/mip2. snap_occludes
// is OccupancyMips class-byte consume for node DDA.

#include "mapblock.hpp"
#include "mapblock_extra.hpp"
#include "raycast.hpp"

#include <cstdint>

namespace cpp {
namespace raycast {

enum class MipClass : std::uint8_t {
	Open = 0,
	Closed = 1,
	Mixed = 2,
};

static_assert(static_cast<std::uint8_t>(VoxelClass::Skip)
	== static_cast<std::uint8_t>(MipClass::Open));
static_assert(static_cast<std::uint8_t>(VoxelClass::Solid)
	== static_cast<std::uint8_t>(MipClass::Closed));
static_assert(static_cast<std::uint8_t>(VoxelClass::Custom)
	== static_cast<std::uint8_t>(MipClass::Mixed));

inline int occupancy_index(std::int32_t x, std::int32_t y, std::int32_t z)
{
	const int lx = x & (kMapBlockSize - 1);
	const int ly = y & (kMapBlockSize - 1);
	const int lz = z & (kMapBlockSize - 1);
	return (lz * kMapBlockSize + ly) * kMapBlockSize + lx;
}

inline int mip8_index(int lx, int ly, int lz)
{
	return ((lz >> 1) * kMip8Size + (ly >> 1)) * kMip8Size + (lx >> 1);
}

inline int mip4_index(int lx, int ly, int lz)
{
	return ((lz >> 2) * kMip4Size + (ly >> 2)) * kMip4Size + (lx >> 2);
}

inline int mip2_index(int lx, int ly, int lz)
{
	return ((lz >> 3) * kMip2Size + (ly >> 3)) * kMip2Size + (lx >> 3);
}

inline MipClass mip_reduce(bool any_open, bool any_closed, bool any_mixed)
{
	if (any_mixed || (any_open && any_closed)) {
		return MipClass::Mixed;
	}
	if (any_open) {
		return MipClass::Open;
	}
	return MipClass::Closed;
}

inline void reduce_mip(const std::uint8_t* src, std::uint8_t* dst, int dst_n)
{
	const int src_n = dst_n * 2;
	for (int cz = 0; cz < dst_n; ++cz) {
		for (int cy = 0; cy < dst_n; ++cy) {
			for (int cx = 0; cx < dst_n; ++cx) {
				bool any_open = false;
				bool any_closed = false;
				bool any_mixed = false;
				for (int dz = 0; dz < 2; ++dz) {
					for (int dy = 0; dy < 2; ++dy) {
						for (int dx = 0; dx < 2; ++dx) {
							const int lx = cx * 2 + dx;
							const int ly = cy * 2 + dy;
							const int lz = cz * 2 + dz;
							const int i = (lz * src_n + ly) * src_n + lx;
							const auto c = static_cast<MipClass>(src[i]);
							if (c == MipClass::Open) {
								any_open = true;
							} else if (c == MipClass::Closed) {
								any_closed = true;
							} else {
								any_mixed = true;
							}
						}
					}
				}
				const int i = (cz * dst_n + cy) * dst_n + cx;
				dst[i] = static_cast<std::uint8_t>(
					mip_reduce(any_open, any_closed, any_mixed));
			}
		}
	}
}

inline void fill_mip_grids(const std::uint8_t* occupancy, std::uint8_t* mip8,
	std::uint8_t* mip4, std::uint8_t* mip2)
{
	reduce_mip(occupancy, mip8, kMip8Size);
	reduce_mip(mip8, mip4, kMip4Size);
	reduce_mip(mip4, mip2, kMip2Size);
}

template<typename Occupancy>
std::uint8_t fill_occupancy_grid(const MapBlock& blk, Occupancy occ,
	std::uint8_t* grid)
{
	const auto& nodes = blk.data();
	std::uint8_t bits = 0;
	for (int i = 0; i < kMapBlockNodes; ++i) {
		grid[i] = static_cast<std::uint8_t>(occ.classify(nodes[i]));
		bits |= grid[i];
	}
	return bits;
}

namespace detail {

template<typename Occupancy>
bool snap_occludes(WorldPos pos, const MapBlock* blk,
	const OccupancyMips* mips, Vec3f orig, Vec3f dest, Occupancy occ)
{
	if (!blk) {
		return true;
	}
	if (mips != nullptr) {
		if (mips->class_bits == 0) {
			return false;
		}
		const auto idx = static_cast<std::size_t>(
			occupancy_index(pos.x, pos.y, pos.z));
		const std::uint8_t c = mips->occupancy[idx];
		if (c == static_cast<std::uint8_t>(VoxelClass::Skip)) {
			return false;
		}
		if (c == static_cast<std::uint8_t>(VoxelClass::Solid)) {
			return true;
		}
	}
	const MapNode& node = blk->node(
		world_local(pos.x), world_local(pos.y), world_local(pos.z));
	return voxel_occludes(pos, node, orig, dest, occ);
}

template<typename Occupancy>
bool snap_hit(WorldPos pos, const MapBlock* blk,
	const OccupancyMips* mips, Vec3f orig, Vec3f dest, Occupancy occ,
	float* t_hit)
{
	if (!blk) {
		return false;
	}
	if (mips != nullptr) {
		if (mips->class_bits == 0) {
			return false;
		}
		const auto idx = static_cast<std::size_t>(
			occupancy_index(pos.x, pos.y, pos.z));
		const std::uint8_t c = mips->occupancy[idx];
		if (c == static_cast<std::uint8_t>(VoxelClass::Skip)) {
			return false;
		}
		if (c == static_cast<std::uint8_t>(VoxelClass::Solid)) {
			return aabb_intersect_segment(orig, dest,
				node_cube(pos.x, pos.y, pos.z), t_hit);
		}
	}
	const MapNode& node = blk->node(
		world_local(pos.x), world_local(pos.y), world_local(pos.z));
	return voxel_hit(pos, node, orig, dest, occ, t_hit);
}

} // namespace detail

} // namespace raycast

inline void fill_occupancy_mips(OccupancyMips* mips)
{
	raycast::fill_mip_grids(mips->occupancy.data(), mips->mip8.data(),
		mips->mip4.data(), mips->mip2.data());
}

// One 4096 pass: uniquify param0s into cids (clear on a 33rd unique)
// and classify walkable + liquids occupancy, then mip each grid.
// Occupancy and mips fill even on CID overflow. Build in place on a
// heap Extra; do not return MapBlockExtra by value.
template<typename WalkOcc, typename LiqOcc>
void fill_mapblock_extra(const MapBlock& block, WalkOcc walk, LiqOcc liq,
	MapBlockExtra* extra)
{
	extra->cids.clear();
	extra->walkable.class_bits = 0;
	extra->liquids.class_bits = 0;
	bool overflow = false;
	const auto& data = block.data();
	for (int i = 0; i < kMapBlockNodes; ++i) {
		const auto idx = static_cast<std::size_t>(i);
		const MapNode& node = data[idx];
		extra->walkable.occupancy[idx] = static_cast<std::uint8_t>(
			walk.classify(node));
		extra->walkable.class_bits |= extra->walkable.occupancy[idx];
		extra->liquids.occupancy[idx] = static_cast<std::uint8_t>(
			liq.classify(node));
		extra->liquids.class_bits |= extra->liquids.occupancy[idx];
		if (overflow) {
			continue;
		}
		const std::uint16_t cid = node.param0;
		bool seen = false;
		for (std::uint16_t have : extra->cids) {
			if (have == cid) {
				seen = true;
				break;
			}
		}
		if (seen) {
			continue;
		}
		if (extra->cids.size() >= kMapBlockExtraCids) {
			extra->cids.clear();
			overflow = true;
			continue;
		}
		extra->cids.push_back(cid);
	}
	fill_occupancy_mips(&extra->walkable);
	fill_occupancy_mips(&extra->liquids);
}

template<typename Occupancy>
void fill_mapblock_extra(const MapBlock& block, Occupancy occ,
	MapBlockExtra* extra)
{
	fill_mapblock_extra(block, occ, occ, extra);
}

} // namespace cpp
