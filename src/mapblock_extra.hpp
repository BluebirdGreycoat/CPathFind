#pragma once

// Sidecar metadata for a cached MapBlock. Built by the map janitor
// after voxel ingest. Read-only once published. extra == nullptr means
// the janitor has not finished; empty cids means unique CIDs overflowed
// the compact list (cannot skip).

#include "mapblock.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

#include <boost/container/small_vector.hpp>

namespace cpp {

constexpr std::size_t kMapBlockExtraCids = 32;

struct MapBlockExtra {
	boost::container::small_vector<std::uint16_t, kMapBlockExtraCids> cids;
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
// Scan BlockGetter returns this; raycast BlockGetter stays MapBlock*.
struct MapBlockSnap {
	const MapBlock* block = nullptr;
	const MapBlockExtra* extra = nullptr;
};

} // namespace cpp
