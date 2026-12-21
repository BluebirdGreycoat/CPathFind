#pragma once

// Per-job window onto MapManager snapshots. One job owns a MapView in
// its params; the view is not shared and has no mutex.

#include "cid.hpp"
#include "mapblock.hpp"

#include <memory>
#include <optional>
#include <unordered_map>

namespace cpp {

struct NodeFlags {
	std::uint8_t bits = 0;

	bool walkable() const
	{
		return (bits & kCidWalkable) != 0;
	}
	bool climbable() const
	{
		return (bits & kCidClimbable) != 0;
	}
	bool hurt() const
	{
		return (bits & kCidHurt) != 0;
	}
	bool door() const
	{
		return (bits & kCidDoor) != 0;
	}
	bool trapdoor() const
	{
		return (bits & kCidTrapdoor) != 0;
	}
	bool liquid() const
	{
		return (bits & kCidLiquid) != 0;
	}
	bool avoid() const
	{
		return (bits & kCidAvoid) != 0;
	}
	bool corner_entry() const
	{
		return (bits & kCidCornerEntry) != 0;
	}
};

struct NodeInfo {
	NodeFlags flags;
	std::uint16_t cid = 0;
	std::uint8_t param2 = 0;
};

// Lifetime counters for one job's MapView. hits/misses are index();
// cache_hits/cache_misses are ensure() vs MapManager; last_hits is the
// in-block shortcut inside block().
struct MapViewCacheStats {
	std::uint32_t hits = 0;
	std::uint32_t misses = 0;
	std::uint32_t cache_hits = 0;
	std::uint32_t cache_misses = 0;
	std::uint32_t last_hits = 0;
};

class MapView {
public:
	void add_block(BlockPos pos, std::shared_ptr<const MapBlock> block);

	// Pull from MapManager if this view does not already hold pos.
	// Returns false when the cache has no snapshot yet (job should park).
	bool ensure(BlockPos pos);

	// Local lookup only. Empty means the block is not in this view;
	// call ensure, then index again. A present CONTENT_IGNORE node is
	// still a hit (cid flags, usually unwalkable).
	std::optional<NodeInfo> index(WorldPos pos);

	// Local lookup only. Nullptr means the block is not in this view;
	// call ensure, then block again. Does not copy CID flags (unlike
	// index). Use this for CID-only scans of MapBlock::data().
	const MapBlock* block(BlockPos pos);

	std::size_t block_count() const
	{
		return blocks_.size();
	}

	const MapViewCacheStats& cache_stats() const
	{
		return cache_stats_;
	}

private:
	std::unordered_map<BlockPos, std::shared_ptr<const MapBlock>, BlockPosHash>
		blocks_;
	BlockPos last_pos_ {};
	const MapBlock* last_block_ = nullptr;
	MapViewCacheStats cache_stats_ {};
};

} // namespace cpp
