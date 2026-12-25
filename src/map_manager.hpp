#pragma once

#include "mapblock.hpp"

#include <chrono>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

#include <boost/container/small_vector.hpp>

struct lua_State;

namespace cpp {

// Default when Lua omits cpathfind.MAPCACHE_TIMEOUT or the value is invalid.
constexpr auto kDefaultEvictAge = std::chrono::minutes(30);
constexpr auto kMinEvictAge = std::chrono::seconds(60);

// Inline capacity for a batch pull/ensure. Typical scan AABBs fit;
// larger cuboids spill to the heap.
constexpr std::size_t kMapBlockPullInline = 256;

using BlockPosList = boost::container::small_vector<
	BlockPos, kMapBlockPullInline>;
using MapBlockPtrs = boost::container::small_vector<
	std::shared_ptr<const MapBlock>, kMapBlockPullInline>;
using BlockPresent = boost::container::small_vector<
	bool, kMapBlockPullInline>;

struct MapBlockPush {
	BlockPos pos;
	std::unique_ptr<MapBlock> block;
};

// Cache of read-only MapBlocks. Lives until the session unique_ptr is
// reset. Server thread pushes snapshots; worker threads pull
// shared_ptr copies and read after the lock.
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
	std::shared_ptr<const MapBlock> pull_block(BlockPos pos);
	// One lock for the whole span. Result[i] is empty when pos[i] is missing.
	MapBlockPtrs pull_blocks(std::span<const BlockPos> pos);
	void evict_blocks();
	void drop_blocks(std::vector<BlockPos> pos);

private:
	struct MapBlockEntry {
		std::shared_ptr<const MapBlock> block;
		std::chrono::steady_clock::time_point last_pull {};
	};

	mutable std::mutex mu_;
	std::unordered_map<BlockPos, MapBlockEntry, BlockPosHash> blocks_;
	std::chrono::steady_clock::duration evict_age_ {kDefaultEvictAge};
};

// Module table must be at stack top. Adds this package's Lua fields.
void register_map_manager(lua_State* L);

} // namespace cpp
