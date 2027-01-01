#pragma once

// Sidecar metadata for a cached MapBlock. Built by the map janitor
// after voxel ingest. Read-only once published. extra == nullptr means
// the janitor has not finished; empty cids means unique CIDs overflowed
// the compact list (cannot skip). OccupancyMips walkable is
// WalkableBoxes (skip/solid/custom). liquids is walkable | liquid so
// nested Open-skip does not jump water. Nested DDA picks one grid.
// cids is the find-nodes compact list. Occupancy and mips fill even
// on CID overflow.
// Raycast bulk BlockGetter returns MapBlockSnap. fill_mapblock_extra
// lives in occupancy_grid.hpp.

#include "mapblock.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include <boost/container/small_vector.hpp>

namespace cpp {

constexpr std::size_t kMapBlockExtraCids = 32;

struct OccupancyMips {
	std::array<std::uint8_t, kMapBlockNodes> occupancy {};
	std::uint8_t class_bits = 0;
	std::array<std::uint8_t, kMip8Cells> mip8 {};
	std::array<std::uint8_t, kMip4Cells> mip4 {};
	std::array<std::uint8_t, kMip2Cells> mip2 {};
};

struct MapBlockExtra {
	boost::container::small_vector<std::uint16_t, kMapBlockExtraCids> cids;
	OccupancyMips walkable;
	OccupancyMips liquids;
};

inline const OccupancyMips* extra_mips(const MapBlockExtra* extra,
	bool liquids)
{
	if (extra == nullptr) {
		return nullptr;
	}
	return liquids ? &extra->liquids : &extra->walkable;
}

// Pulled cache pair. extra is null until the janitor installs it.
struct MapBlockRef {
	std::shared_ptr<const MapBlock> block;
	std::shared_ptr<const MapBlockExtra> extra;

	explicit operator bool() const
	{
		return static_cast<bool>(block);
	}
};

// Raw pointers into a MapBlockRef held by MapView (or a test FakeBlocks).
// Scan and raycast bulk BlockGetters return this.
struct MapBlockSnap {
	const MapBlock* block = nullptr;
	const MapBlockExtra* extra = nullptr;
};

} // namespace cpp
