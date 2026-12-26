#pragma once

// 16³ skip/solid/custom class bytes plus 8³/4³/2³ Open/Closed/Mixed
// mips. Janitor stores them on MapBlockExtra. occupancy_index maps a
// world voxel into that array. fill_occupancy_grid is for Extra-vs-fill
// tests, not a DDA fallback. fill_mip_grids reduces occupancy into
// mip8/mip4/mip2. snap_occludes is Extra class-byte consume for node
// DDA.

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

inline MipClass mip_from_voxels(bool any_skip, bool any_solid,
	bool any_custom)
{
	if (any_custom || (any_skip && any_solid)) {
		return MipClass::Mixed;
	}
	if (any_skip) {
		return MipClass::Open;
	}
	return MipClass::Closed;
}

inline MipClass mip_from_children(bool any_open, bool any_closed,
	bool any_mixed)
{
	if (any_mixed || (any_open && any_closed)) {
		return MipClass::Mixed;
	}
	if (any_open) {
		return MipClass::Open;
	}
	return MipClass::Closed;
}

inline void fill_mip_grids(const std::uint8_t* occupancy, std::uint8_t* mip8,
	std::uint8_t* mip4, std::uint8_t* mip2)
{
	const auto skip = static_cast<std::uint8_t>(VoxelClass::Skip);
	const auto solid = static_cast<std::uint8_t>(VoxelClass::Solid);
	for (int cz = 0; cz < kMip8Size; ++cz) {
		for (int cy = 0; cy < kMip8Size; ++cy) {
			for (int cx = 0; cx < kMip8Size; ++cx) {
				bool any_skip = false;
				bool any_solid = false;
				bool any_custom = false;
				for (int dz = 0; dz < 2; ++dz) {
					for (int dy = 0; dy < 2; ++dy) {
						for (int dx = 0; dx < 2; ++dx) {
							const int lx = cx * 2 + dx;
							const int ly = cy * 2 + dy;
							const int lz = cz * 2 + dz;
							const int idx = (lz * kMapBlockSize + ly)
								* kMapBlockSize + lx;
							const std::uint8_t c = occupancy[idx];
							if (c == skip) {
								any_skip = true;
							} else if (c == solid) {
								any_solid = true;
							} else {
								any_custom = true;
							}
						}
					}
				}
				const int i = (cz * kMip8Size + cy) * kMip8Size + cx;
				mip8[i] = static_cast<std::uint8_t>(
					mip_from_voxels(any_skip, any_solid, any_custom));
			}
		}
	}
	for (int cz = 0; cz < kMip4Size; ++cz) {
		for (int cy = 0; cy < kMip4Size; ++cy) {
			for (int cx = 0; cx < kMip4Size; ++cx) {
				bool any_open = false;
				bool any_closed = false;
				bool any_mixed = false;
				for (int dz = 0; dz < 2; ++dz) {
					for (int dy = 0; dy < 2; ++dy) {
						for (int dx = 0; dx < 2; ++dx) {
							const int ix = cx * 2 + dx;
							const int iy = cy * 2 + dy;
							const int iz = cz * 2 + dz;
							const int i = (iz * kMip8Size + iy)
								* kMip8Size + ix;
							const auto c = static_cast<MipClass>(mip8[i]);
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
				const int i = (cz * kMip4Size + cy) * kMip4Size + cx;
				mip4[i] = static_cast<std::uint8_t>(
					mip_from_children(any_open, any_closed, any_mixed));
			}
		}
	}
	for (int cz = 0; cz < kMip2Size; ++cz) {
		for (int cy = 0; cy < kMip2Size; ++cy) {
			for (int cx = 0; cx < kMip2Size; ++cx) {
				bool any_open = false;
				bool any_closed = false;
				bool any_mixed = false;
				for (int dz = 0; dz < 2; ++dz) {
					for (int dy = 0; dy < 2; ++dy) {
						for (int dx = 0; dx < 2; ++dx) {
							const int ix = cx * 2 + dx;
							const int iy = cy * 2 + dy;
							const int iz = cz * 2 + dz;
							const int i = (iz * kMip4Size + iy)
								* kMip4Size + ix;
							const auto c = static_cast<MipClass>(mip4[i]);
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
				const int i = (cz * kMip2Size + cy) * kMip2Size + cx;
				mip2[i] = static_cast<std::uint8_t>(
					mip_from_children(any_open, any_closed, any_mixed));
			}
		}
	}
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
	const MapBlockExtra* extra, Vec3f orig, Vec3f dest, Occupancy occ)
{
	if (!blk) {
		return true;
	}
	if (extra != nullptr) {
		if (extra->class_bits == 0) {
			return false;
		}
		const auto idx = static_cast<std::size_t>(
			occupancy_index(pos.x, pos.y, pos.z));
		const std::uint8_t c = extra->occupancy[idx];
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

} // namespace detail

} // namespace raycast

// One 4096 pass: uniquify param0s into cids (clear on a 33rd unique)
// and Occupancy::classify into occupancy / class_bits, then
// mip8/mip4/mip2. Occupancy and mips fill even on CID overflow. Build
// in place on a heap Extra; do not return MapBlockExtra by value.
template<typename Occupancy>
void fill_mapblock_extra(const MapBlock& block, Occupancy occ,
	MapBlockExtra* extra)
{
	extra->cids.clear();
	extra->class_bits = 0;
	bool overflow = false;
	const auto& data = block.data();
	for (int i = 0; i < kMapBlockNodes; ++i) {
		const auto idx = static_cast<std::size_t>(i);
		const MapNode& node = data[idx];
		extra->occupancy[idx] = static_cast<std::uint8_t>(
			occ.classify(node));
		extra->class_bits |= extra->occupancy[idx];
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
	raycast::fill_mip_grids(extra->occupancy.data(), extra->mip8.data(),
		extra->mip4.data(), extra->mip2.data());
}

} // namespace cpp
