#include "map_ingest.hpp"
#include "map_manager.hpp"
#include "worker.hpp"

#include <cstddef>
#include <tuple>
#include <utility>

namespace cpp {
namespace {

void resume_fulfilled(const std::vector<JobId>& ids)
{
	if (ids.empty()) {
		return;
	}
	WorkerManager& wm = WorkerManager::instance();
	for (JobId id : ids) {
		wm.resume_job(id);
	}
}

NeedRegion cuboid_to_region(int x0, int y0, int z0, int x1, int y1, int z1)
{
	return NeedRegion {
		WorldPos {
			static_cast<MapInt>(x0 * kMapBlockSize),
			static_cast<MapInt>(y0 * kMapBlockSize),
			static_cast<MapInt>(z0 * kMapBlockSize),
		},
		WorldPos {
			static_cast<MapInt>(x1 * kMapBlockSize + (kMapBlockSize - 1)),
			static_cast<MapInt>(y1 * kMapBlockSize + (kMapBlockSize - 1)),
			static_cast<MapInt>(z1 * kMapBlockSize + (kMapBlockSize - 1)),
		},
	};
}

bool contains_block(const std::unordered_set<BlockPos, BlockPosHash>& s,
	int x, int y, int z)
{
	return s.contains(BlockPos {
		static_cast<MapInt>(x),
		static_cast<MapInt>(y),
		static_cast<MapInt>(z),
	});
}

bool face_x(const std::unordered_set<BlockPos, BlockPosHash>& s,
	int x, int y0, int y1, int z0, int z1)
{
	for (int z = z0; z <= z1; ++z) {
		for (int y = y0; y <= y1; ++y) {
			if (!contains_block(s, x, y, z)) {
				return false;
			}
		}
	}
	return true;
}

bool face_y(const std::unordered_set<BlockPos, BlockPosHash>& s,
	int y, int x0, int x1, int z0, int z1)
{
	for (int z = z0; z <= z1; ++z) {
		for (int x = x0; x <= x1; ++x) {
			if (!contains_block(s, x, y, z)) {
				return false;
			}
		}
	}
	return true;
}

bool face_z(const std::unordered_set<BlockPos, BlockPosHash>& s,
	int z, int x0, int x1, int y0, int y1)
{
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			if (!contains_block(s, x, y, z)) {
				return false;
			}
		}
	}
	return true;
}

std::vector<NeedRegion> pack_block_cuboids(
	std::unordered_set<BlockPos, BlockPosHash> pts)
{
	std::vector<NeedRegion> out;
	while (!pts.empty()) {
		BlockPos seed = *pts.begin();
		for (BlockPos bp : pts) {
			if (std::tie(bp.x, bp.y, bp.z)
				< std::tie(seed.x, seed.y, seed.z)) {
				seed = bp;
			}
		}
		int x0 = seed.x;
		int y0 = seed.y;
		int z0 = seed.z;
		int x1 = x0;
		int y1 = y0;
		int z1 = z0;
		while (face_x(pts, x1 + 1, y0, y1, z0, z1)) {
			++x1;
		}
		while (face_y(pts, y1 + 1, x0, x1, z0, z1)) {
			++y1;
		}
		while (face_z(pts, z1 + 1, x0, x1, y0, y1)) {
			++z1;
		}
		out.push_back(cuboid_to_region(x0, y0, z0, x1, y1, z1));
		for (int z = z0; z <= z1; ++z) {
			for (int y = y0; y <= y1; ++y) {
				for (int x = x0; x <= x1; ++x) {
					pts.erase(BlockPos {
						static_cast<MapInt>(x),
						static_cast<MapInt>(y),
						static_cast<MapInt>(z),
					});
				}
			}
		}
	}
	return out;
}

} // namespace

// Wait-map lock.
//
// Why: worker threads post missing BlockPos while the server thread
// packs regions and MapManager notifies newly stored snapshots.
// resume_job takes WorkerManager's mutex, so this lock must not be
// held across that call, and has_blocks must not run under this lock
// (push_blocks takes the map lock then notifies here).
//
// What: remaining_ is JobId to still-needed BlockPos. waiters_ is the
// reverse so one ingest can resume every job waiting on a BlockPos.
// request replaces a job's previous set. on_pushed and regions resume
// jobs whose remaining set is empty.
//
// How: collect fulfilled ids under mu_, drop the lock, then
// WorkerManager::resume_job. Skip already-cached BlockPos in request
// via MapManager::has_blocks before taking mu_. regions concatenates
// remaining BlockPos and tests them under one map lock.
void MapIngest::drop_job_locked(JobId id)
{
	const auto it = remaining_.find(id);
	if (it == remaining_.end()) {
		return;
	}
	for (BlockPos bp : it->second) {
		const auto w = waiters_.find(bp);
		if (w == waiters_.end()) {
			continue;
		}
		w->second.erase(id);
		if (w->second.empty()) {
			waiters_.erase(w);
		}
	}
	remaining_.erase(it);
}

bool MapIngest::request(JobId id, const std::vector<BlockPos>& blocks)
{
	const BlockPresent present = MapManager::instance().has_blocks(blocks);
	std::vector<BlockPos> missing;
	missing.reserve(blocks.size());
	for (std::size_t i = 0; i < blocks.size(); ++i) {
		if (!present[i]) {
			missing.push_back(blocks[i]);
		}
	}
	{
		std::lock_guard<std::mutex> lock(mu_);
		drop_job_locked(id);
		if (missing.empty()) {
			return false;
		}
		auto& rem = remaining_[id];
		for (BlockPos bp : missing) {
			if (rem.insert(bp).second) {
				waiters_[bp].insert(id);
			}
		}
	}
	return true;
}

void MapIngest::on_pushed(const std::vector<BlockPos>& pos)
{
	std::vector<JobId> ready;
	{
		std::lock_guard<std::mutex> lock(mu_);
		for (BlockPos bp : pos) {
			const auto w = waiters_.find(bp);
			if (w == waiters_.end()) {
				continue;
			}
			const std::vector<JobId> jobs(w->second.begin(), w->second.end());
			waiters_.erase(w);
			for (JobId id : jobs) {
				const auto rem = remaining_.find(id);
				if (rem == remaining_.end()) {
					continue;
				}
				rem->second.erase(bp);
				if (rem->second.empty()) {
					remaining_.erase(rem);
					ready.push_back(id);
				}
			}
		}
	}
	resume_fulfilled(ready);
}

std::vector<NeedRegion> MapIngest::regions()
{
	std::vector<std::pair<JobId, std::vector<BlockPos>>> snapshot;
	{
		std::lock_guard<std::mutex> lock(mu_);
		snapshot.reserve(remaining_.size());
		for (const auto& kv : remaining_) {
			snapshot.emplace_back(kv.first,
				std::vector<BlockPos>(kv.second.begin(), kv.second.end()));
		}
	}
	BlockPosList all;
	std::size_t n = 0;
	for (const auto& kv : snapshot) {
		n += kv.second.size();
	}
	all.reserve(n);
	for (const auto& kv : snapshot) {
		all.insert(all.end(), kv.second.begin(), kv.second.end());
	}
	const BlockPresent present = MapManager::instance().has_blocks(all);
	std::vector<JobId> ready;
	std::unordered_set<BlockPos, BlockPosHash> missing;
	std::size_t i = 0;
	for (const auto& kv : snapshot) {
		bool all_cached = true;
		for (BlockPos bp : kv.second) {
			if (present[i++]) {
				continue;
			}
			all_cached = false;
			missing.insert(bp);
		}
		if (all_cached) {
			ready.push_back(kv.first);
		}
	}
	if (!ready.empty()) {
		std::lock_guard<std::mutex> lock(mu_);
		for (JobId id : ready) {
			drop_job_locked(id);
		}
	}
	resume_fulfilled(ready);
	return pack_block_cuboids(std::move(missing));
}

} // namespace cpp
