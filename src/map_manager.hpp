#pragma once

#include "mapblock.hpp"

#include <chrono>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace cpp {

// Default when Lua omits cpathfind.MAPCACHE_TIMEOUT or the value is invalid.
constexpr auto kDefaultEvictAge = std::chrono::minutes(30);
constexpr auto kMinEvictAge = std::chrono::seconds(60);

struct MapBlockPush {
	BlockPos pos;
	std::unique_ptr<MapBlock> block;
};

// Cache of read-only MapBlocks. Survives until shutdown clear() or
// process exit. Server thread pushes snapshots; worker threads pull
// shared_ptr copies and read after the lock.
class MapManager {
public:
	static MapManager& instance();

	void push_blocks(std::vector<MapBlockPush> blocks);
	std::shared_ptr<const MapBlock> pull_block(BlockPos pos);
	void evict_blocks();
	void drop_blocks(std::vector<BlockPos> pos);
	void clear();
	void set_evict_age(std::chrono::seconds age);

private:
	MapManager() = default;
	MapManager(const MapManager&) = delete;
	MapManager& operator=(const MapManager&) = delete;

	struct MapBlockEntry {
		std::shared_ptr<const MapBlock> block;
		std::chrono::steady_clock::time_point last_pull {};
	};

	std::mutex mu_;
	std::unordered_map<BlockPos, MapBlockEntry, BlockPosHash> blocks_;
	std::chrono::steady_clock::duration evict_age_ {kDefaultEvictAge};
};

// Module table must be at stack top. Adds this package's Lua fields.
void register_map_manager(lua_State* L);

} // namespace cpp
