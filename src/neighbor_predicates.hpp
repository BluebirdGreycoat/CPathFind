#pragma once

// NeighborPredicate functors for find-nodes scans. Scan templates live
// in find_common; jobs pass AlwaysHit, UnderAir, or Adjacent.

#include "content_id_list.hpp"
#include "common.hpp"
#include "find_common.hpp"

#include <cstdint>
#include <limits>

namespace cpp {
namespace neighbor_predicates {

struct AlwaysHit {
	template<typename BlockGetter>
	bool operator()(WorldPos, std::uint16_t, BlockGetter&&) const
	{
		return true;
	}
};

// Match only if the node at (x, y+1, z) is air. y+1 may sit outside the
// AABB (and in the next mapblock). Missing blocks and INT16_MAX y are
// not air; do not wrap. BlockGetter is get(BlockPos) -> const MapBlock*.
struct UnderAir {
	template<typename BlockGetter>
	bool operator()(WorldPos pos, std::uint16_t, BlockGetter&& get) const
	{
		if (pos.y == std::numeric_limits<std::int16_t>::max()) {
			return false;
		}
		const WorldPos above {
			pos.x,
			static_cast<std::int16_t>(
				static_cast<std::int32_t>(pos.y) + 1),
			pos.z,
		};
		const MapBlock* blk = get(world_to_block(above));
		if (!blk) {
			return false;
		}
		return blk->cid(world_local(above.x), world_local(above.y),
			world_local(above.z)) == kContentAir;
	}
};

// Match if any cardinal (6-dir) neighbor CID is in nearby. Neighbors
// may sit outside the AABB. Missing blocks and int16 overflow are not
// matches; do not wrap. NeighborPredicate is per wanted hit, so compact vs dense
// nearby is a runtime pick (not a scan-loop instantiation).
// BlockGetter is get(BlockPos) -> const MapBlock*.
template<bool Compact>
struct Adjacent {
	const ContentIDList* nearby = nullptr;

	template<typename BlockGetter>
	bool operator()(WorldPos pos, std::uint16_t, BlockGetter&& get) const
	{
		if (!nearby) {
			return false;
		}
		static constexpr int kDelta[6][3] = {
			{1, 0, 0}, {-1, 0, 0},
			{0, 1, 0}, {0, -1, 0},
			{0, 0, 1}, {0, 0, -1},
		};
		const auto lo = std::numeric_limits<std::int16_t>::min();
		const auto hi = std::numeric_limits<std::int16_t>::max();
		for (const auto& d : kDelta) {
			const std::int32_t nx = static_cast<std::int32_t>(pos.x) + d[0];
			const std::int32_t ny = static_cast<std::int32_t>(pos.y) + d[1];
			const std::int32_t nz = static_cast<std::int32_t>(pos.z) + d[2];
			if (nx < lo || nx > hi || ny < lo || ny > hi
				|| nz < lo || nz > hi) {
				continue;
			}
			const WorldPos npos {
				static_cast<std::int16_t>(nx),
				static_cast<std::int16_t>(ny),
				static_cast<std::int16_t>(nz),
			};
			const MapBlock* blk = get(world_to_block(npos));
			if (!blk) {
				continue;
			}
			const std::uint16_t cid = blk->cid(
				world_local(npos.x), world_local(npos.y),
				world_local(npos.z));
			std::size_t i = 0; // Unused.
			// The choice of whether the "nearby" set is a compact list or a 64k cid
			// array is made once, when this callable is instantiated. NOT per voxel.
			if constexpr (Compact) {
				if (detail::match_cid<true>(*nearby, cid, &i)) {
					return true;
				}
			} else if (detail::match_cid<false>(*nearby, cid, &i)) {
				return true;
			}
		}
		return false;
	}
};

} // namespace neighbor_predicates
} // namespace cpp
