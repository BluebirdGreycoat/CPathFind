#pragma once

#include "mapblock.hpp"
#include "mapblock_extra.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

#include <boost/container/small_vector.hpp>

struct lua_State;

namespace cpp {

struct LogMetrics;

// Default when Lua omits cpathfind.MAPCACHE_TIMEOUT or the value is invalid.
constexpr auto kDefaultEvictAge = std::chrono::minutes(30);
constexpr auto kMinEvictAge = std::chrono::seconds(60);

// Inline capacity for a batch pull/ensure. Typical scan AABBs fit;
// larger cuboids spill to the heap.
constexpr std::size_t kMapBlockPullInline = 256;

using BlockPosList = boost::container::small_vector<
	BlockPos, kMapBlockPullInline>;
using MapBlockPtrs = boost::container::small_vector<
	MapBlockRef, kMapBlockPullInline>;
using BlockPresent = boost::container::small_vector<
	bool, kMapBlockPullInline>;

struct MapBlockPush {
	BlockPos pos;
	std::unique_ptr<MapBlock> block;
};

struct JanitorItem {
	BlockPos pos {};
	std::shared_ptr<const MapBlock> block;
};

struct MapBlockExtraInstall {
	BlockPos pos {};
	std::uint64_t generation = 0;
	std::shared_ptr<const MapBlockExtra> extra;
};

// Cache of read-only MapBlocks. Lives until the session unique_ptr is
// reset. Server thread pushes snapshots; worker threads pull
// MapBlockRef copies and read after the lock. Extra is a sidecar
// installed by the janitor, not by push_blocks.
class MapManager {
public:
	static MapManager& instance();

	explicit MapManager(std::chrono::seconds evict_age);
	MapManager(const MapManager&) = delete;
	MapManager& operator=(const MapManager&) = delete;

	void push_blocks(std::vector<MapBlockPush> blocks);
	bool has_block(BlockPos pos) const;
	// One lock for the whole span. Result[i] is true when pos[i] is cached.
	BlockPresent has_blocks(std::span<const BlockPos> pos) const;
	MapBlockRef pull_block(BlockPos pos);
	// One lock for the whole span. Result[i] is empty when pos[i] is missing.
	MapBlockPtrs pull_blocks(std::span<const BlockPos> pos);
	void evict_blocks();
	void drop_blocks(std::vector<BlockPos> pos);

	// Steal pending janitor work. Empty if a janitor is already in
	// flight or the queue is empty. Sets inflight when it returns items.
	std::vector<JanitorItem> take_janitor_batch();
	// Attach Extra when entry.block->generation() still matches.
	void install_extras(std::span<const MapBlockExtraInstall> extras);
	// Clear inflight. True if more pending work should kick a follow-up.
	bool janitor_finished();

private:
	struct MapBlockEntry {
		std::shared_ptr<const MapBlock> block;
		std::shared_ptr<const MapBlockExtra> extra;
		std::chrono::steady_clock::time_point last_pull {};
	};

	struct CacheStats {
		std::uint32_t lifetime_pushes = 0;
		std::uint32_t lifetime_drops = 0;
		std::uint32_t lifetime_evictions = 0;
		std::uint32_t lifetime_refreshes = 0;
		std::uint32_t lifetime_pull_hits = 0;
		std::uint32_t lifetime_pull_misses = 0;
		std::uint32_t extras_cached = 0;
		std::uint32_t high_water = 0;
	};

	// mu_ must be held. Copies occupancy gauges into *m.
	void fill_cache_metrics(LogMetrics* m) const;
	void note_high_water();
	void forget_extra(const MapBlockEntry& entry);

	mutable std::mutex mu_;
	std::unordered_map<BlockPos, MapBlockEntry, BlockPosHash> blocks_;
	std::vector<JanitorItem> janitor_pending_;
	bool janitor_inflight_ = false;
	std::uint64_t next_generation_ = 1;
	std::chrono::steady_clock::duration evict_age_ {kDefaultEvictAge};
	CacheStats stats_ {};
};

// Module table must be at stack top. Adds this package's Lua fields.
void register_map_manager(lua_State* L);

} // namespace cpp
