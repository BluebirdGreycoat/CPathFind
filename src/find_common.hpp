#pragma once

// Find-nodes scan and result payload shared by find_nodes job packages.
// Names that job packages call live in cpp. Scan internals stay in
// cpp::detail. Result to_lua runs on the server thread from poll_results.

#include "content_id_list.hpp"
#include "mapblock.hpp"
#include "voxel_common.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct lua_State;

namespace cpp {

// Inclusive AABB voxel cap, same as engine MAX_WORKING_VOLUME.
constexpr std::uint64_t kMaxWorkingVolume = 150000000ULL;

// One wanted voxel: CID and world position, in scan order.
struct FindHit {
	std::uint16_t cid = 0;
	WorldPos pos {};
};

// Timing and scan counters for the client stats table.
struct FindStats {
	std::uint32_t mapblocks = 0;
	std::uint32_t parks = 0;
	std::uint32_t need = 0;
	std::uint32_t ms = 0;
	std::uint32_t work_ms = 0;
	std::uint32_t scanned = 0;
	std::uint32_t matches = 0;
	std::string error;
};

// Shared find-nodes callback payload. Each job Result holds this plus
// a FindStats member.
struct FindResult {
	bool suspended = false;
	bool all_positions = false;
	bool counts_only = false;
	std::vector<BlockPos> need_blocks;
	std::vector<GroupQuery> groups;
	std::unordered_map<std::uint16_t, std::uint32_t> counts;
	std::vector<FindHit> hits;
};

namespace detail {

// Engine CONTENT_AIR (mapnode.h). Reserved CID, not cid_of("air").
constexpr std::uint16_t kContentAir = 126;

void find_result_to_lua(lua_State* L, FindResult& r, const FindStats& stats);

} // namespace detail

// Unpack job Result { result, stats } into find_result_to_lua.
template<typename Result>
void find_to_lua(lua_State* L, Result& r)
{
	detail::find_result_to_lua(L, r.result, r.stats);
}

// Order minp/maxp so min <= max on each axis.
void sort_aabb(WorldPos& minp, WorldPos& maxp);
// Inclusive AABB voxel count. Used as the kMaxWorkingVolume cap.
std::uint64_t aabb_volume(WorldPos minp, WorldPos maxp);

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
// int16 early. NeighborPredicate is a later-job hook (under air). CountsOnly skips
// OnHit; match_cid still counts. BlockGetter is get(BlockPos) ->
// const MapBlock*; nullptr means the block is not in the view.
template<bool Compact, bool CountsOnly, typename BlockGetter, typename Metrics,
	typename NeighborPredicate, typename OnHit>
void scan_block(BlockGetter get, WorldPos minp, WorldPos maxp, BlockPos bp,
	ContentIDList& wanted, Metrics& metrics, NeighborPredicate pred, OnHit on_hit)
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
	const MapBlock* blk = get(bp);
	if (!blk) {
		return;
	}
	const auto& data = blk->data();
	for (int lz = lz0; lz <= lz1; ++lz) {
		for (int ly = ly0; ly <= ly1; ++ly) {
			const std::size_t row = static_cast<std::size_t>(
				(lz * kMapBlockSize + ly) * kMapBlockSize + lx0);
			const MapNode* node = data.data() + row;
			for (int lx = lx0; lx <= lx1; ++lx, ++node) {
				metrics.add_scanned();
				const std::uint16_t cid = node->param0;
				std::size_t wi = 0;
				if (!match_cid<Compact>(wanted, cid, &wi)) {
					continue;
				}
				const WorldPos pos {
					static_cast<std::int16_t>(ox + lx),
					static_cast<std::int16_t>(oy + ly),
					static_cast<std::int16_t>(oz + lz),
				};
				if (!pred(pos, cid, get)) {
					continue;
				}
				if constexpr (Compact) {
					++wanted.list_counts[wi];
				} else {
					++wanted.counts[cid];
				}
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
template<bool Compact, bool CountsOnly, typename BlockGetter, typename Metrics,
	typename NeighborPredicate, typename OnHit>
void scan_area_impl(BlockGetter get, WorldPos minp, WorldPos maxp,
	ContentIDList& wanted, Metrics& metrics, NeighborPredicate pred, OnHit on_hit)
{
	for_each_covering_block(minp, maxp, [&](BlockPos bp) {
		scan_block<Compact, CountsOnly>(get, minp, maxp, bp, wanted,
			metrics, pred, on_hit);
	});
}

template<bool Compact, typename BlockGetter, typename Metrics,
	typename NeighborPredicate, typename OnHit>
void scan_area_counts(BlockGetter get, WorldPos minp, WorldPos maxp,
	ContentIDList& wanted, Metrics& metrics, bool counts_only,
	NeighborPredicate pred, OnHit on_hit)
{
	if (counts_only) {
		scan_area_impl<Compact, true>(get, minp, maxp, wanted, metrics,
			pred, on_hit);
	} else {
		scan_area_impl<Compact, false>(get, minp, maxp, wanted, metrics,
			pred, on_hit);
	}
}

} // namespace detail

// Covering-block CID scan. Picks compact vs dense and CountsOnly once
// after translate. Do not test those flags in the voxel loop.
// TODO: this pick uses only unique CID count (kCompactWanted). AABB
// volume can flip the tradeoff: a huge box favors flags[cid] even for
// small N, and a tiny box can make the 64k tables more expensive than
// the scan. Worth measuring if this job is ever a bottleneck.
template<typename BlockGetter, typename Metrics, typename NeighborPredicate,
	typename OnHit>
void scan_area(BlockGetter get, WorldPos minp, WorldPos maxp, ContentIDList& wanted,
	Metrics& metrics, bool counts_only, NeighborPredicate pred, OnHit on_hit)
{
	// One-time pick after translate (compact vs dense, and CountsOnly).
	// Do not test those flags in the voxel loop: that would still be
	// two algorithms behind a branch, and a pointer cannot unify
	// list-walk with flags[cid]. NeighborPredicate stays a template for
	// the same reason (later under-air jobs).
	if (wanted.compact()) {
		detail::scan_area_counts<true>(get, minp, maxp, wanted, metrics,
			counts_only, pred, on_hit);
	} else {
		detail::scan_area_counts<false>(get, minp, maxp, wanted, metrics,
			counts_only, pred, on_hit);
	}
}

} // namespace cpp
