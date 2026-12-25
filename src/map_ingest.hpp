#pragma once

// Outstanding mapblock waits. MapManager stores snapshots; this sibling
// coalesces job requests, packs VoxelManip regions, and resumes jobs.

#include "mapblock.hpp"
#include "worker.hpp"

#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cpp {

struct NeedRegion {
	WorldPos minp {};
	WorldPos maxp {};
};

class MapIngest {
public:
	static MapIngest& instance();
	static MapIngest* try_instance();

	MapIngest() = default;
	MapIngest(const MapIngest&) = delete;
	MapIngest& operator=(const MapIngest&) = delete;

	// Replace this job's wait set. Skips BlockPos already in MapManager.
	// False: nothing remains; the caller must not park.
	bool request(JobId id, const std::vector<BlockPos>& blocks);

	// MapManager just stored these BlockPos. Resume jobs whose wait
	// sets are now empty.
	void on_pushed(const std::vector<BlockPos>& pos);

	// Resume waiters whose remaining blocks are all cached, then pack
	// unique still-missing BlockPos into node-space regions.
	std::vector<NeedRegion> regions();

private:
	void drop_job_locked(JobId id);

	std::mutex mu_;
	std::unordered_map<JobId, std::unordered_set<BlockPos, BlockPosHash>>
		remaining_;
	std::unordered_map<BlockPos, std::unordered_set<JobId>, BlockPosHash>
		waiters_;
};

} // namespace cpp
