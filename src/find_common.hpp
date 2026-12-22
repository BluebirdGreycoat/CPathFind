#pragma once

// Find-nodes scan and result payload shared by find_nodes job packages.
// Scan templates and CidWanted are worker-thread (no lua_*). Result
// to_lua runs on the server thread from poll_results. Later "find under
// conditions" jobs reuse the covering-block walk and replace Extra
// rather than rewriting scan_block.

#include "cid.hpp"
#include "map_view.hpp"
#include "mapblock.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct lua_State;

namespace cpp {
namespace detail {

// Same cap as engine MAX_WORKING_VOLUME (inclusive AABB).
constexpr std::uint64_t kMaxWorkingVolume = 150000000ULL;
// Compact wanted-CID array. Raise this to keep larger specialized groups
// on the list-walk scan; unique CIDs beyond it promote to the 64k tables.
constexpr std::size_t kCompactWanted = 8;
constexpr std::string_view kGroupPrefix = "group:";
constexpr std::string_view kApiMisuse = "API misuse";
// Engine CONTENT_AIR (mapnode.h). Reserved CID, not cid_of("air").
constexpr std::uint16_t kContentAir = 126;

struct GroupQuery {
	std::string key;
	std::vector<std::uint16_t> members;
};

struct FindHit {
	std::uint16_t cid = 0;
	WorldPos pos {};
};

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

void find_result_to_lua(lua_State* L, FindResult& r, const FindStats& stats);

template<typename Result>
void find_to_lua(lua_State* L, Result& r)
{
	find_result_to_lua(L, r.result, r.stats);
}

// Dense 64k tables and the compact CID array live together. Translate
// starts on the array (specialized groups: lava, chest) and promotes to
// dense if unique CIDs exceed kCompactWanted. Scan instantiates two
// loops and picks once; the representations are different algorithms,
// so they cannot share a pointer and do not branch per voxel.
struct CidWanted {
	std::vector<std::uint8_t> flags;
	std::vector<std::uint32_t> counts;
	std::array<std::uint16_t, kCompactWanted> list {};
	std::array<std::uint32_t, kCompactWanted> list_counts {};
	std::size_t list_n = 0;

	bool compact() const
	{
		return flags.empty();
	}
};

struct AlwaysHit {
	bool operator()(WorldPos, std::uint16_t) const
	{
		return true;
	}
};

// Match only if the node at (x, y+1, z) is air. y+1 may sit outside the
// AABB (and in the next mapblock). Missing blocks and INT16_MAX y are
// not air; do not wrap.
struct UnderAir {
	MapView* view = nullptr;

	bool operator()(WorldPos pos, std::uint16_t) const
	{
		if (!view || pos.y == std::numeric_limits<std::int16_t>::max()) {
			return false;
		}
		const WorldPos above {
			pos.x,
			static_cast<std::int16_t>(
				static_cast<std::int32_t>(pos.y) + 1),
			pos.z,
		};
		const MapBlock* blk = view->block(world_to_block(above));
		if (!blk) {
			return false;
		}
		return blk->cid(world_local(above.x), world_local(above.y),
			world_local(above.z)) == kContentAir;
	}
};

void sort_aabb(WorldPos& minp, WorldPos& maxp);
std::uint64_t aabb_volume(WorldPos minp, WorldPos maxp);
bool starts_with_group(std::string_view s);
void promote_dense(CidWanted& w);
void mark_wanted(CidWanted& w, std::uint16_t cid);
void add_named_query(CidWanted& w, std::string_view name);
void add_group_query(CidWanted& w, std::vector<GroupQuery>& groups,
	std::string_view query);
void translate_queries(const std::vector<std::string>& queries, CidWanted& w,
	std::vector<GroupQuery>& groups);
void copy_wanted_counts(const CidWanted& w,
	std::unordered_map<std::uint16_t, std::uint32_t>& out);
void ensure_block_cuboid(MapView& view, BlockPos bmin, BlockPos bmax,
	std::vector<BlockPos>& need_blocks,
	std::unordered_set<BlockPos, BlockPosHash>& need_seen);

// Inclusive mapblock cuboid. Arithmetic >> (world_to_block) is monotonic,
// so bmin <= bmax on each axis after sort_aabb. int loops avoid wrapping
// int16 at the world edge.
template<typename Fn>
void for_each_block_cuboid(BlockPos bmin, BlockPos bmax, Fn&& fn)
{
	const int x0 = bmin.x;
	const int x1 = bmax.x;
	const int y0 = bmin.y;
	const int y1 = bmax.y;
	const int z0 = bmin.z;
	const int z1 = bmax.z;
	for (int bz = z0; bz <= z1; ++bz) {
		for (int by = y0; by <= y1; ++by) {
			for (int bx = x0; bx <= x1; ++bx) {
				const BlockPos bp {
					static_cast<std::int16_t>(bx),
					static_cast<std::int16_t>(by),
					static_cast<std::int16_t>(bz),
				};
				fn(bp);
			}
		}
	}
}

template<typename Fn>
void for_each_covering_block(WorldPos minp, WorldPos maxp, Fn&& fn)
{
	for_each_block_cuboid(world_to_block(minp), world_to_block(maxp),
		std::forward<Fn>(fn));
}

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

// Compact: linear walk of the CID list. Dense: flags[cid]. Compile-time
// Compact picks one algorithm. Does not increment counts; scan_block
// counts after Extra so a later under-air reject does not tally.
template<bool Compact>
bool match_cid(const CidWanted& w, std::uint16_t cid, std::size_t& i)
{
	if constexpr (Compact) {
		for (i = 0; i < w.list_n; ++i) {
			if (w.list[i] == cid) {
				return true;
			}
		}
		return false;
	} else {
		return w.flags[cid] != 0;
	}
}

// Match if any cardinal (6-dir) neighbor CID is in nearby. Neighbors
// may sit outside the AABB. Missing blocks and int16 overflow are not
// matches; do not wrap. Extra is per wanted hit, so compact vs dense
// nearby is a runtime pick (not a scan-loop instantiation).
template<bool Compact>
struct Adjacent {
	MapView* view = nullptr;
	const CidWanted* nearby = nullptr;

	bool operator()(WorldPos pos, std::uint16_t) const
	{
		if (!view || !nearby) {
			return false;
		}
		static constexpr int kDelta[6][3] = {
			{1, 0, 0}, {-1, 0, 0},
			{0, 1, 0}, {0, -1, 0},
			{0, 0, 1}, {0, 0, -1},
		};
		const auto lo = std::numeric_limits<std::int16_t>::min();
		const auto hi = std::numeric_limits<std::int16_t>::max();
		for (const auto& d : kDelta) {
			const std::int32_t nx = static_cast<std::int32_t>(pos.x) + d[0];
			const std::int32_t ny = static_cast<std::int32_t>(pos.y) + d[1];
			const std::int32_t nz = static_cast<std::int32_t>(pos.z) + d[2];
			if (nx < lo || nx > hi || ny < lo || ny > hi
				|| nz < lo || nz > hi) {
				continue;
			}
			const WorldPos npos {
				static_cast<std::int16_t>(nx),
				static_cast<std::int16_t>(ny),
				static_cast<std::int16_t>(nz),
			};
			const MapBlock* blk = view->block(world_to_block(npos));
			if (!blk) {
				continue;
			}
			const std::uint16_t cid = blk->cid(
				world_local(npos.x), world_local(npos.y),
				world_local(npos.z));
			std::size_t i = 0;
			// The choice of whether the "nearby" set is a compact list or a 64k cid
			// array is made once, when this callable is instantiated. NOT per voxel.
			if constexpr (Compact) {
				if (match_cid<true>(*nearby, cid, i)) {
					return true;
				}
			} else if (match_cid<false>(*nearby, cid, i)) {
				return true;
			}
		}
		return false;
	}
};

// One mapblock as a unit: local lookup, then CID walk of the AABB
// overlap. Local z, y, x (x-fastest) so loads are sequential in
// MapBlock::data() (index = lz * 256 + ly * 16 + lx). WorldPos is
// origin + local, in int32 so a negative block index << 4 does not wrap
// int16 early. Extra is a later-job hook (under air). CountsOnly skips
// OnHit; match_cid still counts.
template<bool Compact, bool CountsOnly, typename Extra, typename OnHit>
void scan_block(MapView& view, WorldPos minp, WorldPos maxp, BlockPos bp,
	CidWanted& wanted, std::uint32_t& scanned, std::uint32_t& matches,
	Extra extra, OnHit on_hit)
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
	const MapBlock* blk = view.block(bp);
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
				++scanned;
				const std::uint16_t cid = node->param0;
				std::size_t wi = 0;
				if (!match_cid<Compact>(wanted, cid, wi)) {
					continue;
				}
				const WorldPos pos {
					static_cast<std::int16_t>(ox + lx),
					static_cast<std::int16_t>(oy + ly),
					static_cast<std::int16_t>(oz + lz),
				};
				if (!extra(pos, cid)) {
					continue;
				}
				if constexpr (Compact) {
					++wanted.list_counts[wi];
				} else {
					++wanted.counts[cid];
				}
				++matches;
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
template<bool Compact, bool CountsOnly, typename Extra, typename OnHit>
void scan_area_impl(MapView& view, WorldPos minp, WorldPos maxp,
	CidWanted& wanted, std::uint32_t& scanned, std::uint32_t& matches,
	Extra extra, OnHit on_hit)
{
	for_each_covering_block(minp, maxp, [&](BlockPos bp) {
		scan_block<Compact, CountsOnly>(view, minp, maxp, bp, wanted,
			scanned, matches, extra, on_hit);
	});
}

template<bool Compact, typename Extra, typename OnHit>
void scan_area_counts(MapView& view, WorldPos minp, WorldPos maxp,
	CidWanted& wanted, std::uint32_t& scanned, std::uint32_t& matches,
	bool counts_only, Extra extra, OnHit on_hit)
{
	if (counts_only) {
		scan_area_impl<Compact, true>(view, minp, maxp, wanted, scanned,
			matches, extra, on_hit);
	} else {
		scan_area_impl<Compact, false>(view, minp, maxp, wanted, scanned,
			matches, extra, on_hit);
	}
}

// TODO: this pick uses only unique CID count (kCompactWanted). AABB
// volume can flip the tradeoff: a huge box favors flags[cid] even for
// small N, and a tiny box can make the 64k tables more expensive than
// the scan. Worth measuring if this job is ever a bottleneck.
template<typename Extra, typename OnHit>
void scan_area(MapView& view, WorldPos minp, WorldPos maxp, CidWanted& wanted,
	std::uint32_t& scanned, std::uint32_t& matches, bool counts_only,
	Extra extra, OnHit on_hit)
{
	// One-time pick after translate (compact vs dense, and CountsOnly).
	// Do not test those flags in the voxel loop: that would still be
	// two algorithms behind a branch, and a pointer cannot unify
	// list-walk with flags[cid]. Extra stays a template for the same
	// reason (later under-air jobs).
	if (wanted.compact()) {
		scan_area_counts<true>(view, minp, maxp, wanted, scanned, matches,
			counts_only, extra, on_hit);
	} else {
		scan_area_counts<false>(view, minp, maxp, wanted, scanned, matches,
			counts_only, extra, on_hit);
	}
}

} // namespace detail
} // namespace cpp
