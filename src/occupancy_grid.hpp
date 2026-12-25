#pragma once

// 16³ skip/solid/custom class bytes. Janitor stores them on
// MapBlockExtra. occupancy_index maps a world voxel into that
// array. fill_occupancy_grid is for Extra-vs-fill tests, not a
// DDA fallback.

#include "mapblock.hpp"
#include "raycast.hpp"

#include <cstdint>

namespace cpp {
namespace raycast {

inline int occupancy_index(std::int32_t x, std::int32_t y, std::int32_t z)
{
	const int lx = x & (kMapBlockSize - 1);
	const int ly = y & (kMapBlockSize - 1);
	const int lz = z & (kMapBlockSize - 1);
	return (lz * kMapBlockSize + ly) * kMapBlockSize + lx;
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

} // namespace raycast
} // namespace cpp
