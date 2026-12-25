#pragma once

// Per-job window onto MapManager snapshots. One job owns a MapView in
// its params; the view is not shared and has no mutex.

#include "cid.hpp"
#include "mapblock.hpp"
#include "mapblock_extra.hpp"
#include "map_manager.hpp"
#include "stats_table.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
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

class MapView {
public:
	void add_block(BlockPos pos, MapBlockRef ref);

	// Pull from MapManager if this view does not already hold pos.
	// Returns false when the cache has no snapshot yet (job should park).
	bool ensure(BlockPos pos);

	// Same, for many BlockPos. One MapManager lock. Result[i] is empty
	// when positions[i] is not in this view and not in the cache.
	MapBlockPtrs ensure(std::span<const BlockPos> positions);

	// Local lookup only. Empty means the block is not in this view;
	// call ensure, then index again. A present CONTENT_IGNORE node is
	// still a hit (cid flags, usually unwalkable).
	std::optional<NodeInfo> index(WorldPos pos);

	// Local lookup only. Nullptr means the block is not in this view;
	// call ensure, then block again. Does not copy CID flags (unlike
	// index). Use this for CID-only scans of MapBlock::data().
	const MapBlock* block(BlockPos pos);

	const MapBlockExtra* extra(BlockPos pos);

	MapBlockSnap snap(BlockPos pos);

private:
	friend void fill_stats(const MapView&, StatsTable&);

	void remember(BlockPos pos, const MapBlockRef& ref);

	// hits/misses are index(); cache_hits/cache_misses are ensure() vs
	// MapManager; last_hits is the in-block shortcut inside snap().
	struct CacheStats {
		std::uint32_t hits = 0;
		std::uint32_t misses = 0;
		std::uint32_t cache_hits = 0;
		std::uint32_t cache_misses = 0;
		std::uint32_t last_hits = 0;
	};

	std::unordered_map<BlockPos, MapBlockRef, BlockPosHash> blocks_;
	BlockPos last_pos_ {};
	const MapBlock* last_block_ = nullptr;
	const MapBlockExtra* last_extra_ = nullptr;
	CacheStats cache_stats_ {};
};

void fill_stats(const MapView& v, StatsTable& t);

} // namespace cpp
