#pragma once

// Sidecar metadata for a cached MapBlock. Built by the map janitor
// after voxel ingest. Read-only once published. extra == nullptr means
// the janitor has not finished; empty cids means unique CIDs overflowed
// the compact list (cannot skip). occupancy / class_bits are
// skip/solid/custom class bytes (VoxelClass) filled even on CID
// overflow. Raycast bulk BlockGetter returns MapBlockSnap.

#include "mapblock.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include <boost/container/small_vector.hpp>

namespace cpp {

constexpr std::size_t kMapBlockExtraCids = 32;

struct MapBlockExtra {
	boost::container::small_vector<std::uint16_t, kMapBlockExtraCids> cids;
	std::array<std::uint8_t, kMapBlockNodes> occupancy {};
	std::uint8_t class_bits = 0;
};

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

// One 4096 pass: uniquify param0s into cids (clear on a 33rd unique)
// and Occupancy::classify into occupancy / class_bits. Build in place
// on a heap Extra; do not return MapBlockExtra by value.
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
}

} // namespace cpp
