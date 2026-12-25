// One-shot Extra builder. Work runs on a worker thread and must not
// call lua_*. No JobResult: install_extras writes the sidecar under
// MapManager::mu_.

#include "map_janitor.hpp"
#include "map_manager.hpp"
#include "mapblock_extra.hpp"
#include "worker.hpp"

#include <memory>
#include <utility>
#include <vector>

namespace cpp {
namespace {

struct JanitorParams {
	std::vector<JanitorItem> items;
};

MapBlockExtra uniquify_cids(const MapBlock& block)
{
	MapBlockExtra extra;
	const auto& data = block.data();
	for (int i = 0; i < kMapBlockNodes; ++i) {
		const std::uint16_t cid = data[static_cast<std::size_t>(i)].param0;
		bool seen = false;
		for (std::uint16_t have : extra.cids) {
			if (have == cid) {
				seen = true;
				break;
			}
		}
		if (seen) {
			continue;
		}
		if (extra.cids.size() >= kMapBlockExtraCids) {
			extra.cids.clear();
			return extra;
		}
		extra.cids.push_back(cid);
	}
	return extra;
}

// Extra janitor.
//
// Why: voxel snapshots must stay immutable after pull, so Extra is a
// sidecar. Building it on the ingest thread would stall Lua; overlapping
// pushes must not spawn one job per mapblock.
//
// What: params hold the MapBlock shared_ptrs from take_janitor_batch.
// uniquify walks 4096 param0s into at most kMapBlockExtraCids; a 33rd
// unique CID clears the list (cannot skip). install_extras drops stale
// generations. janitor_finished then kick_map_janitor drains leftovers.
//
// How: post_job from kick_map_janitor; work returns JobReturn{} so
// settle_after_work completes with no Lua payload. See MapManager
// push_blocks / install_extras.
JobReturn janitor_work(JanitorParams& p, JobId)
{
	std::vector<MapBlockExtraInstall> installs;
	installs.reserve(p.items.size());
	for (const auto& item : p.items) {
		if (!item.block) {
			continue;
		}
		MapBlockExtraInstall out;
		out.pos = item.pos;
		out.generation = item.block->generation();
		out.extra = std::make_shared<const MapBlockExtra>(
			uniquify_cids(*item.block));
		installs.push_back(std::move(out));
	}
	MapManager::instance().install_extras(installs);
	if (MapManager::instance().janitor_finished()) {
		kick_map_janitor();
	}
	return {};
}

} // namespace

void kick_map_janitor()
{
	if (WorkerManager::instance().closed()) {
		return;
	}
	auto batch = MapManager::instance().take_janitor_batch();
	if (batch.empty()) {
		return;
	}
	auto params = std::make_unique<JanitorParams>();
	params->items = std::move(batch);
	const PostStatus st = WorkerManager::instance().post_job(
		std::move(params), janitor_work);
	if (!st.success) {
		MapManager::instance().janitor_finished();
	}
}

} // namespace cpp
