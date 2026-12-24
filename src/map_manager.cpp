// MapBlock cache. Lua bindings run on the server thread; pull_block is for
// worker threads. register_* owns lua_pushcfunction / lua_setfield;
// luaopen_cpathfind only calls that register function.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "map_manager.hpp"
#include "l_utils.hpp"
#include "vmanip.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace cpp {
namespace {

std::array<MapNode, kMapBlockNodes> copy_mapblock_nodes(
	const VmSnapshot& snap, int nminx, int nminy, int nminz)
{
	const int sx = snap.maxx - snap.minx + 1;
	const int sy = snap.maxy - snap.miny + 1;
	std::array<MapNode, kMapBlockNodes> nodes {};
	if (sx == kMapBlockSize && sy == kMapBlockSize) {
		const int src = (nminz - snap.minz) * sy * sx
			+ (nminy - snap.miny) * sx
			+ (nminx - snap.minx);
		std::memcpy(nodes.data(), snap.nodes.data() + src,
			static_cast<std::size_t>(kMapBlockNodes) * sizeof(MapNode));
		return nodes;
	}
	for (int lz = 0; lz < kMapBlockSize; ++lz) {
		for (int ly = 0; ly < kMapBlockSize; ++ly) {
			const int src = ((nminz + lz - snap.minz) * sy
				+ (nminy + ly - snap.miny)) * sx
				+ (nminx - snap.minx);
			std::memcpy(
				nodes.data() + (lz * kMapBlockSize + ly) * kMapBlockSize,
				snap.nodes.data() + src,
				static_cast<std::size_t>(kMapBlockSize) * sizeof(MapNode));
		}
	}
	return nodes;
}

std::vector<MapBlockPush> mapblock_from_snapshot(const VmSnapshot& snap)
{
	const int sx = snap.maxx - snap.minx + 1;
	const int sy = snap.maxy - snap.miny + 1;
	const int sz = snap.maxz - snap.minz + 1;
	if (sx <= 0 || sy <= 0 || sz <= 0) {
		return {};
	}

	const int bminx = snap.minx / kMapBlockSize;
	const int bminy = snap.miny / kMapBlockSize;
	const int bminz = snap.minz / kMapBlockSize;
	const int bmaxx = (snap.maxx + 1) / kMapBlockSize - 1;
	const int bmaxy = (snap.maxy + 1) / kMapBlockSize - 1;
	const int bmaxz = (snap.maxz + 1) / kMapBlockSize - 1;

	std::vector<MapBlockPush> out;
	out.reserve(static_cast<std::size_t>(
		(bmaxx - bminx + 1) * (bmaxy - bminy + 1) * (bmaxz - bminz + 1)));
	for (int bz = bminz; bz <= bmaxz; ++bz) {
		for (int by = bminy; by <= bmaxy; ++by) {
			for (int bx = bminx; bx <= bmaxx; ++bx) {
				MapBlockPush item;
				item.pos = BlockPos {
					static_cast<MapInt>(bx),
					static_cast<MapInt>(by),
					static_cast<MapInt>(bz),
				};
				item.block = std::make_unique<MapBlock>(copy_mapblock_nodes(
					snap, bx * kMapBlockSize, by * kMapBlockSize,
					bz * kMapBlockSize));
				out.push_back(std::move(item));
			}
		}
	}
	return out;
}

} // namespace

MapManager& MapManager::instance()
{
	static MapManager manager;
	return manager;
}

// Cache map lock.
//
// Why: the server thread publishes VoxelManip snapshots while a worker
// (later several) looks up blocks mid-search. Voxel bytes are immutable
// after MapBlock construction, so readers must not hold this lock while
// walking cids. Eviction erases map entries; in-flight shared_ptr copies
// keep the object alive.
//
// What: mu_ guards only blocks_ insert/replace/find/erase. push_blocks
// replaces existing entries (cache refresh) and stamps last_pull to now.
// pull copies the shared_ptr, updates last_pull, or returns null on miss.
// evict_blocks drops entries whose last_pull is older than evict_age_
// (cpathfind.MAPCACHE_TIMEOUT, default 30 minutes, minimum 60 seconds).
// drop_blocks erases listed BlockPos keys (engine dirty-block hook).
//
// How: unique_ptr in is converted to shared_ptr<const MapBlock> under the
// lock, stored in MapBlockEntry beside last_pull. Callers of pull_block
// drop the lock before reading.
//
// TODO: skip-if-present would not save VoxelManip I/O; Lua already
// called read_from_map. Duplicate same-poll requests should be unioned
// in Lua globalstep_poll, if duplicate ingest is ever a bottleneck.
void MapManager::push_blocks(std::vector<MapBlockPush> blocks)
{
	if (blocks.empty()) {
		return;
	}
	const auto now = std::chrono::steady_clock::now();
	std::lock_guard<std::mutex> lock(mu_);
	for (MapBlockPush& item : blocks) {
		if (!item.block) {
			continue;
		}
		MapBlockEntry entry;
		entry.block = std::shared_ptr<const MapBlock>(std::move(item.block));
		entry.last_pull = now;
		blocks_[item.pos] = std::move(entry);
	}
}

std::shared_ptr<const MapBlock> MapManager::pull_block(BlockPos pos)
{
	std::lock_guard<std::mutex> lock(mu_);
	const auto it = blocks_.find(pos);
	if (it == blocks_.end()) {
		return {};
	}
	it->second.last_pull = std::chrono::steady_clock::now();
	return it->second.block;
}

void MapManager::evict_blocks()
{
	const auto cutoff = std::chrono::steady_clock::now() - evict_age_;
	std::lock_guard<std::mutex> lock(mu_);
	std::erase_if(blocks_, [cutoff](const auto& kv) {
		return kv.second.last_pull < cutoff;
	});
}

void MapManager::set_evict_age(std::chrono::seconds age)
{
	if (age < kMinEvictAge) {
		age = kMinEvictAge;
	}
	evict_age_ = age;
}

void MapManager::drop_blocks(std::vector<BlockPos> pos)
{
	if (pos.empty()) {
		return;
	}
	std::lock_guard<std::mutex> lock(mu_);
	for (BlockPos p : pos) {
		blocks_.erase(p);
	}
}

// Drop every cached MapBlock.
//
// Why: Host Game leave does not unmap the .so. Age-based evict keeps
// the same BlockPos from the previous world.
//
// What: erase all cache entries under mu_. Call after workers join so
// no in-flight pull_block holds the lock.
//
// How: unique_ptr-to-shared_ptr entries die with the map; leftover
// shared_ptr copies from a joined worker are already gone.
void MapManager::clear()
{
	std::lock_guard<std::mutex> lock(mu_);
	blocks_.clear();
}

extern "C" {

static int l_push_blocks(lua_State* L)
{
	// TODO: this copies the bulk data twice. Once to read the VM out of the host
	// into the snapshot, and again when splitting out the mapblocks. We could
	// combine these into a single copy step, if copying is ever a bottleneck.
	// Alternatively, we could return to Lua immediately after taking the
	// snapshot, and do the block-splitting on a worker thread. But then we would
	// have to find a way to prevent Lua from resuming jobs before their blocks
	// are ready!
	const VmSnapshot snap = read_voxelmanip(L, 1);
	auto blocks = mapblock_from_snapshot(snap);
	MapManager::instance().push_blocks(std::move(blocks));
	lua_pushboolean(L, 1);
	return 1;
}

static int l_evict_blocks(lua_State* L)
{
	MapManager::instance().evict_blocks();
	lua_pushboolean(L, 1);
	return 1;
}

static int l_drop_blocks(lua_State* L)
{
	using namespace lua;
	luaL_checktype(L, 1, LUA_TTABLE);
	const int n = static_cast<int>(lua_objlen(L, 1));
	std::vector<BlockPos> pos;
	pos.reserve(static_cast<std::size_t>(n));
	for (int i = 1; i <= n; ++i) {
		lua_rawgeti(L, 1, i);
		pos.push_back(check_block_pos(L, -1));
		lua_pop(L, 1);
	}
	MapManager::instance().drop_blocks(std::move(pos));
	lua_pushboolean(L, 1);
	return 1;
}

} // extern "C"

void register_map_manager(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "push_blocks", l_push_blocks);
	set_cfunction(L, "evict_blocks", l_evict_blocks);
	set_cfunction(L, "drop_blocks", l_drop_blocks);
}

} // namespace cpp
