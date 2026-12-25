#pragma once

// Find-nodes scan and result payload shared by find_nodes job packages.
// Names that job packages call live in cpp. Scan internals stay in
// cpp::detail. Result to_lua runs on the server thread from poll_results.

#include "content_id_list.hpp"
#include "mapblock.hpp"
#include "mapblock_extra.hpp"
#include "voxel_common.hpp"
#include "common.hpp"
#include "worker.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct lua_State;

namespace cpp {

// One wanted voxel: CID and world position, in scan order.
struct FindHit {
	std::uint16_t cid = 0;
	WorldPos pos {};
};

// Shared find-nodes callback payload. Algorithm stats join JobResult.stats
// through MapJob::fill_stats, not this struct. to_lua runs on the server
// thread from poll_results.
struct FindResult : JobResult {
	bool all_positions = false;
	bool counts_only = false;
	std::vector<GroupQuery> groups;
	std::unordered_map<std::uint16_t, std::uint32_t> counts;
	std::vector<FindHit> hits;

	void to_lua(lua_State* L) override;
};

// Order minp/maxp so min <= max on each axis.
inline void sort_aabb(WorldPos& minp, WorldPos& maxp)
{
	if (minp.x > maxp.x) {
		std::swap(minp.x, maxp.x);
	}
	if (minp.y > maxp.y) {
		std::swap(minp.y, maxp.y);
	}
	if (minp.z > maxp.z) {
		std::swap(minp.z, maxp.z);
	}
}

// Inclusive AABB voxel count. Used as the kMaxWorkingVolume cap.
inline std::uint64_t aabb_volume(WorldPos minp, WorldPos maxp)
{
	const std::uint64_t dx = static_cast<std::uint64_t>(
		static_cast<std::int32_t>(maxp.x) - static_cast<std::int32_t>(minp.x)
			+ 1);
	const std::uint64_t dy = static_cast<std::uint64_t>(
		static_cast<std::int32_t>(maxp.y) - static_cast<std::int32_t>(minp.y)
			+ 1);
	const std::uint64_t dz = static_cast<std::uint64_t>(
		static_cast<std::int32_t>(maxp.z) - static_cast<std::int32_t>(minp.z)
			+ 1);
	return dx * dy * dz;
}

namespace detail {

// Overlap of local [0, 15] with [minp - origin, maxp - origin] on one
// axis. origin is world of local 0 (block << 4). Interior blocks get
// the full 16; edges clip to the AABB. False if this axis misses.
inline bool clip_local(std::int32_t origin, int minp, int maxp, int& lo,
	int& hi)
{
	lo = std::max(0, minp - static_cast<int>(origin));
	hi = std::min(kMapBlockSize - 1, maxp - static_cast<int>(origin));
	return lo <= hi;
}

// One mapblock as a unit: BlockGetter lookup, then CID walk of the AABB
// overlap. Local z, y, x (x-fastest) so loads are sequential in
// MapBlock::data() (index = lz * 256 + ly * 16 + lx). WorldPos is
// origin + local, in int32 so a negative block index << 4 does not wrap
// MapInt early. Match is membership plus tally (MatchCid wraps
// match_cid; the compact index stays in the functor). NeighborPredicate
// is a later-job hook (under air). CountsOnly skips OnHit; Match.tally
// still runs. BlockGetter is get(BlockPos) -> MapBlockSnap; null block
// means the block is not in the view. Extra skip is only for this
// covering block as a source; NeighborPredicate still looks up present
// neighbors through the same getter. A shortlist miss calls
// metrics.add_skip and does not walk voxels.
template<bool CountsOnly, typename BlockGetter, typename Metrics,
	typename Match, typename NeighborPredicate, typename OnHit>
void scan_block(BlockGetter get, WorldPos minp, WorldPos maxp, BlockPos bp,
	Match match, Metrics& metrics, NeighborPredicate pred, OnHit on_hit)
{
	const std::int32_t ox = static_cast<std::int32_t>(bp.x) << kMapBlockSizeBits;
	const std::int32_t oy = static_cast<std::int32_t>(bp.y) << kMapBlockSizeBits;
	const std::int32_t oz = static_cast<std::int32_t>(bp.z) << kMapBlockSizeBits;
	int lx0 = 0;
	int lx1 = 0;
	int ly0 = 0;
	int ly1 = 0;
	int lz0 = 0;
	int lz1 = 0;
	if (!clip_local(ox, minp.x, maxp.x, lx0, lx1)
		|| !clip_local(oy, minp.y, maxp.y, ly0, ly1)
		|| !clip_local(oz, minp.z, maxp.z, lz0, lz1)) {
		return;
	}
	const MapBlockSnap snap = get(bp);
	if (!snap.block) {
		return;
	}
	if (!match.may_contain(snap.extra)) {
		metrics.add_skip();
		return;
	}
	const MapBlock* blk = snap.block;
	const auto& data = blk->data();
	for (int lz = lz0; lz <= lz1; ++lz) {
		for (int ly = ly0; ly <= ly1; ++ly) {
			const std::size_t row = static_cast<std::size_t>(
				(lz * kMapBlockSize + ly) * kMapBlockSize + lx0);
			const MapNode* node = data.data() + row;
			for (int lx = lx0; lx <= lx1; ++lx, ++node) {
				metrics.add_scanned();
				const std::uint16_t cid = node->param0;
				if (!match(cid)) {
					continue;
				}
				const WorldPos pos {
					static_cast<MapInt>(ox + lx),
					static_cast<MapInt>(oy + ly),
					static_cast<MapInt>(oz + lz),
				};
				if (!pred(pos, cid, get)) {
					continue;
				}
				match.tally(cid);
				metrics.add_match();
				if constexpr (!CountsOnly) {
					on_hit(cid, pos);
				}
			}
		}
	}
}

// Covering mapblocks in Z, Y, X. Each 16^3 is looked up once and
// scanned as a unit. This is not a world-linear AABB walk, which would
// hop between snapshots at every 16-node boundary.
template<bool CountsOnly, typename BlockGetter, typename Metrics,
	typename Match, typename NeighborPredicate, typename OnHit>
void scan_area_impl(BlockGetter get, WorldPos minp, WorldPos maxp,
	Match match, Metrics& metrics, NeighborPredicate pred, OnHit on_hit)
{
	for_each_covering_block(minp, maxp, [&](BlockPos bp) {
		scan_block<CountsOnly>(get, minp, maxp, bp, match, metrics, pred,
			on_hit);
	});
}

template<typename BlockGetter, typename Metrics, typename Match,
	typename NeighborPredicate, typename OnHit>
void scan_area_counts(BlockGetter get, WorldPos minp, WorldPos maxp,
	Match match, Metrics& metrics, bool counts_only,
	NeighborPredicate pred, OnHit on_hit)
{
	if (counts_only) {
		scan_area_impl<true>(get, minp, maxp, match, metrics, pred,
			on_hit);
	} else {
		scan_area_impl<false>(get, minp, maxp, match, metrics, pred,
			on_hit);
	}
}

} // namespace detail

// Covering-block CID scan with a Match callable. CountsOnly is picked
// once; do not test that flag in the voxel loop. Match and
// NeighborPredicate stay templates for the same reason.
template<typename BlockGetter, typename Metrics, typename Match,
	typename NeighborPredicate, typename OnHit>
void scan_area(BlockGetter get, WorldPos minp, WorldPos maxp, Match match,
	Metrics& metrics, bool counts_only, NeighborPredicate pred, OnHit on_hit)
{
	detail::scan_area_counts(get, minp, maxp, match, metrics, counts_only,
		pred, on_hit);
}

// Covering-block CID scan of a ContentIDList. Picks compact vs dense
// MatchCid and CountsOnly once after translate. Do not test those flags
// in the voxel loop.
// TODO: this pick uses only unique CID count (kCompactWanted). AABB
// volume can flip the tradeoff: a huge box favors flags[cid] even for
// small N, and a tiny box can make the 64k tables more expensive than
// the scan. Worth measuring if this job is ever a bottleneck.
template<typename BlockGetter, typename Metrics, typename NeighborPredicate,
	typename OnHit>
void scan_area(BlockGetter get, WorldPos minp, WorldPos maxp,
	ContentIDList& wanted, Metrics& metrics, bool counts_only,
	NeighborPredicate pred, OnHit on_hit)
{
	// One-time pick after translate (compact vs dense, and CountsOnly).
	// Do not test those flags in the voxel loop: that would still be
	// two algorithms behind a branch, and a pointer cannot unify
	// list-walk with flags[cid]. MatchCid<true> vs MatchCid<false> are
	// different types, so the scan instantiates two loops. Match and
	// NeighborPredicate stay templates for the same reason.
	if (wanted.compact()) {
		detail::scan_area_counts(get, minp, maxp,
			detail::MatchCid<true> { wanted }, metrics, counts_only,
			pred, on_hit);
	} else {
		detail::scan_area_counts(get, minp, maxp,
			detail::MatchCid<false> { wanted }, metrics, counts_only,
			pred, on_hit);
	}
}

} // namespace cpp
