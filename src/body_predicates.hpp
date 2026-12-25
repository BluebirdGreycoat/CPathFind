#pragma once

// NeighborPredicate functors that use pathfinder body-space checks.
// Lives apart from neighbor_predicates.hpp so find-nodes TUs do not
// include path_common.hpp.

#include "path_common.hpp"

#include <cstdint>
#include <limits>
#include <optional>

namespace cpp {
namespace neighbor_predicates {

// Floor P matches if it is valid_walkable and the standing origin
// (P.x, P.y+1, P.z) passes valid_bodyspace. When path_xz and
// path_height are 1, that bodyspace is a single valid_bodycell of
// the node above; do not special-case that scan. Missing blocks and
// MapInt overflow are not matches; do not wrap. BlockGetter is
// get(BlockPos) -> MapBlockSnap.
struct WalkableSurface {
	const PathOpts* opts = nullptr;

	template<typename BlockGetter>
	bool operator()(WorldPos pos, std::uint16_t cid, BlockGetter&& get) const
	{
		if (!opts) {
			return false;
		}

		NodeInfo self;
		self.cid = cid;
		self.flags.bits = CidLibrary::instance().get(cid);
		if (!detail::valid_walkable(*opts, self)) {
			return false;
		}

		const auto hi = std::numeric_limits<MapInt>::max();
		const std::int32_t max_x = static_cast<std::int32_t>(pos.x)
			+ static_cast<std::int32_t>(opts->path_xz) - 1;
		const std::int32_t max_y = static_cast<std::int32_t>(pos.y)
			+ static_cast<std::int32_t>(opts->path_height);
		const std::int32_t max_z = static_cast<std::int32_t>(pos.z)
			+ static_cast<std::int32_t>(opts->path_xz) - 1;
		if (max_x > hi || max_y > hi || max_z > hi) {
			return false;
		}

		const WorldPos above {
			pos.x,
			static_cast<MapInt>(
				static_cast<std::int32_t>(pos.y) + 1),
			pos.z,
		};

		auto lookup = [&](WorldPos p) -> std::optional<NodeInfo> {
			const MapBlock* blk = get(world_to_block(p)).block;
			if (!blk) {
				return std::nullopt;
			}
			NodeInfo info;
			info.cid = blk->cid(world_local(p.x), world_local(p.y),
				world_local(p.z));
			info.flags.bits = CidLibrary::instance().get(info.cid);
			return info;
		};

		const auto ok = detail::valid_bodyspace(*opts, above, lookup);
		return ok && *ok;
	}
};

} // namespace neighbor_predicates
} // namespace cpp
