// MapBlock cache. Lua bindings run on the server thread; pull_block is for
// worker threads. register_* owns lua_pushcfunction / lua_setfield;
// luaopen_cpathfind only calls that register function.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "map_manager.hpp"
#include "logger.hpp"
#include "map_ingest.hpp"
#include "map_janitor.hpp"
#include "l_utils.hpp"
#include "macro_common.hpp"
#include "vmanip.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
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

MapManager::MapManager(std::chrono::seconds evict_age)
{
	if (evict_age < kMinEvictAge) {
		evict_age = kMinEvictAge;
	}
	evict_age_ = evict_age;
}

void MapManager::fill_cache_metrics(LogMetrics* m) const
{
	if (!m) {
		return;
	}
	m->lifetime_pushes = stats_.lifetime_pushes;
	m->lifetime_drops = stats_.lifetime_drops;
	m->lifetime_evictions = stats_.lifetime_evictions;
	m->lifetime_refreshes = stats_.lifetime_refreshes;
	m->lifetime_pull_hits = stats_.lifetime_pull_hits;
	m->lifetime_pull_misses = stats_.lifetime_pull_misses;
	m->blocks_cached = static_cast<std::uint32_t>(blocks_.size());
	m->blocks_high_water = stats_.high_water;
	m->extras_cached = stats_.extras_cached;
	m->janitor_pending = static_cast<std::uint32_t>(
		janitor_pending_.size());
	m->janitor_inflight = janitor_inflight_ ? 1u : 0u;
}

void MapManager::note_high_water()
{
	const auto n = static_cast<std::uint32_t>(blocks_.size());
	if (n > stats_.high_water) {
		stats_.high_water = n;
	}
}

void MapManager::forget_extra(const MapBlockEntry& entry)
{
	if (entry.extra && stats_.extras_cached > 0) {
		stats_.extras_cached--;
	}
}

// Cache map lock.
//
// Why: the server thread publishes VoxelManip snapshots while a worker
// (later several) looks up blocks mid-search. Voxel bytes are immutable
// after MapBlock construction, so readers must not hold this lock while
// walking cids. Extra is a sidecar installed later; in-flight MapBlockRef
// copies freeze the extra pointer they pulled. Eviction erases map
// entries; in-flight shared_ptr copies keep the objects alive.
//
// What: mu_ guards blocks_ insert/replace/find/erase, Extra install,
// generation assign, the janitor pending/inflight flags, and CacheStats.
// push_blocks replaces existing entries (cache refresh), stamps
// last_pull, assigns a process-global generation, and queues janitor
// work with extra null. pull copies MapBlockRef (block + extra).
// install_extras stores Extra only when generation still matches.
// has_block / has_blocks do not touch last_pull. evict_blocks drops
// entries whose last_pull is older than evict_age_
// (cpathfind.MAPCACHE_TIMEOUT, default 30 minutes, minimum 60 seconds).
// drop_blocks erases listed BlockPos keys (engine dirty-block hook).
// A log snapshot is copied under the lock; write_log runs after unlock.
//
// How: unique_ptr in is set_generation then converted to
// shared_ptr<const MapBlock> under the lock. Callers of pull drop the
// lock before reading. After the lock drops, MapIngest is notified so
// it can resume waiters, then kick_map_janitor may post a one-shot job.
void MapManager::push_blocks(std::vector<MapBlockPush> blocks)
{
	if (blocks.empty()) {
		return;
	}
	std::vector<BlockPos> pushed;
	pushed.reserve(blocks.size());
	LogMetrics log;
	bool do_log = false;
	const auto now = std::chrono::steady_clock::now();
	{
		std::lock_guard<std::mutex> lock(mu_);
		std::uint32_t refreshed = 0;
		for (MapBlockPush& item : blocks) {
			if (!item.block) {
				continue;
			}
			if (auto it = blocks_.find(item.pos); it != blocks_.end()) {
				refreshed++;
				stats_.lifetime_refreshes++;
				forget_extra(it->second);
			}
			item.block->set_generation(next_generation_++);
			pushed.push_back(item.pos);
			stats_.lifetime_pushes++;
			MapBlockEntry entry;
			entry.block = std::shared_ptr<const MapBlock>(
				std::move(item.block));
			entry.last_pull = now;
			janitor_pending_.push_back(JanitorItem {
				item.pos, entry.block });
			blocks_[item.pos] = std::move(entry);
		}
		note_high_water();
		if (!pushed.empty()) {
			log.blocks_ingested = static_cast<std::uint32_t>(
				pushed.size());
			log.blocks_refreshed = refreshed;
			fill_cache_metrics(&log);
			do_log = true;
		}
	}
	if (MapIngest* ingest = MapIngest::try_instance()) {
		ingest->on_pushed(pushed);
	}
	if (do_log) {
		write_log(LogMessage::BlocksIngested, log);
	}
	kick_map_janitor();
}

bool MapManager::has_block(BlockPos pos) const
{
	std::lock_guard<std::mutex> lock(mu_);
	return blocks_.contains(pos);
}

BlockPresent MapManager::has_blocks(std::span<const BlockPos> pos) const
{
	BlockPresent out;
	out.resize(pos.size());
	if (pos.empty()) {
		return out;
	}
	std::lock_guard<std::mutex> lock(mu_);
	for (std::size_t i = 0; i < pos.size(); ++i) {
		out[i] = blocks_.contains(pos[i]);
	}
	return out;
}

MapBlockRef MapManager::pull_block(BlockPos pos)
{
	std::lock_guard<std::mutex> lock(mu_);
	const auto it = blocks_.find(pos);
	if (it == blocks_.end()) {
		stats_.lifetime_pull_misses++;
		return {};
	}
	stats_.lifetime_pull_hits++;
	it->second.last_pull = std::chrono::steady_clock::now();
	return MapBlockRef { it->second.block, it->second.extra };
}

MapBlockPtrs MapManager::pull_blocks(std::span<const BlockPos> pos)
{
	MapBlockPtrs out;
	out.resize(pos.size());
	if (pos.empty()) {
		return out;
	}
	const auto now = std::chrono::steady_clock::now();
	std::lock_guard<std::mutex> lock(mu_);
	for (std::size_t i = 0; i < pos.size(); ++i) {
		const auto it = blocks_.find(pos[i]);
		if (it == blocks_.end()) {
			stats_.lifetime_pull_misses++;
			continue;
		}
		stats_.lifetime_pull_hits++;
		it->second.last_pull = now;
		out[i] = MapBlockRef { it->second.block, it->second.extra };
	}
	return out;
}

std::vector<JanitorItem> MapManager::take_janitor_batch()
{
	std::lock_guard<std::mutex> lock(mu_);
	if (janitor_inflight_ || janitor_pending_.empty()) {
		return {};
	}
	janitor_inflight_ = true;
	std::vector<JanitorItem> batch;
	batch.swap(janitor_pending_);
	return batch;
}

void MapManager::install_extras(std::span<const MapBlockExtraInstall> extras)
{
	if (extras.empty()) {
		return;
	}
	std::lock_guard<std::mutex> lock(mu_);
	for (const auto& item : extras) {
		if (!item.extra) {
			continue;
		}
		const auto it = blocks_.find(item.pos);
		if (it == blocks_.end()) {
			continue;
		}
		if (it->second.block->generation() != item.generation) {
			continue;
		}
		if (!it->second.extra) {
			stats_.extras_cached++;
		}
		it->second.extra = item.extra;
	}
}

bool MapManager::janitor_finished()
{
	std::lock_guard<std::mutex> lock(mu_);
	janitor_inflight_ = false;
	return !janitor_pending_.empty();
}

void MapManager::evict_blocks()
{
	const auto cutoff = std::chrono::steady_clock::now() - evict_age_;
	LogMetrics log;
	bool do_log = false;
	{
		std::lock_guard<std::mutex> lock(mu_);
		std::uint32_t evicted = 0;
		std::erase_if(blocks_, [&](const auto& kv) {
			if (kv.second.last_pull >= cutoff) {
				return false;
			}
			forget_extra(kv.second);
			evicted++;
			stats_.lifetime_evictions++;
			return true;
		});
		if (evicted > 0) {
			log.blocks_evicted = evicted;
			fill_cache_metrics(&log);
			do_log = true;
		}
	}
	if (do_log) {
		write_log(LogMessage::BlocksEvicted, log);
	}
}

void MapManager::drop_blocks(std::vector<BlockPos> pos)
{
	if (pos.empty()) {
		return;
	}
	LogMetrics log;
	bool do_log = false;
	{
		std::lock_guard<std::mutex> lock(mu_);
		std::uint32_t dropped = 0;
		for (BlockPos p : pos) {
			auto it = blocks_.find(p);
			if (it == blocks_.end()) {
				continue;
			}
			forget_extra(it->second);
			blocks_.erase(it);
			dropped++;
			stats_.lifetime_drops++;
		}
		if (dropped > 0) {
			log.blocks_dropped = dropped;
			fill_cache_metrics(&log);
			do_log = true;
		}
	}
	if (do_log) {
		write_log(LogMessage::BlocksDropped, log);
	}
}

extern "C" {

static int l_push_blocks(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);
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
	CPATHFIND_LIBRARY_CHECK(L);
	MapManager::instance().evict_blocks();
	lua_pushboolean(L, 1);
	return 1;
}

static int l_drop_blocks(lua_State* L)
{
	using namespace lua;
	CPATHFIND_LIBRARY_CHECK(L);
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
