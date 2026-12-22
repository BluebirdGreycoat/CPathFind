#pragma once

#include "mapblock.hpp"

#include <cstdint>
#include <cstddef>
#include <utility>

namespace cpp {

// Inclusive mapblock cuboid. Arithmetic >> (world_to_block) is monotonic,
// so bmin <= bmax on each axis after sort_aabb. int loops avoid wrapping
// int16 at the world edge.
template<typename Fn>
void for_each_block_cuboid(BlockPos bmin, BlockPos bmax, Fn&& fn)
{
	const int x0 = bmin.x;
	const int x1 = bmax.x;
	const int y0 = bmin.y;
	const int y1 = bmax.y;
	const int z0 = bmin.z;
	const int z1 = bmax.z;
	for (int bz = z0; bz <= z1; ++bz) {
		for (int by = y0; by <= y1; ++by) {
			for (int bx = x0; bx <= x1; ++bx) {
				const BlockPos bp {
					static_cast<std::int16_t>(bx),
					static_cast<std::int16_t>(by),
					static_cast<std::int16_t>(bz),
				};
				fn(bp);
			}
		}
	}
}

template<typename Fn>
void for_each_covering_block(WorldPos minp, WorldPos maxp, Fn&& fn)
{
	for_each_block_cuboid(world_to_block(minp), world_to_block(maxp),
		std::forward<Fn>(fn));
}

} // namespace cpp
