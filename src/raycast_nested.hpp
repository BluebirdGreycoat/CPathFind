#pragma once

// Nested occupancy skip on Extra mip2/mip4/mip8. One node DDA; Open
// 8-node / 4-node / 2-node cells jump to the cell exit. Mixed/Closed
// test the node. Separate from OccupancyGrid node DDA. Do not change
// dda_init.

#include "mapblock.hpp"
#include "mapblock_extra.hpp"
#include "occupancy_grid.hpp"
#include "raycast.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

namespace cpp {
namespace raycast {
namespace detail {

inline void mip_dda_init(DdaState* s, Vec3f orig, Vec3f dest, int cell_bits,
	const std::int32_t* start_voxel)
{
	s->orig = orig;
	s->dest = dest;
	s->dir = Vec3f {
		dest.x - orig.x,
		dest.y - orig.y,
		dest.z - orig.z,
	};
	s->done = false;
	if (start_voxel != nullptr) {
		s->voxel[0] = start_voxel[0];
		s->voxel[1] = start_voxel[1];
		s->voxel[2] = start_voxel[2];
	} else {
		s->voxel[0] = voxel_axis(orig.x) >> cell_bits;
		s->voxel[1] = voxel_axis(orig.y) >> cell_bits;
		s->voxel[2] = voxel_axis(orig.z) >> cell_bits;
	}
	const float o[3] = { orig.x, orig.y, orig.z };
	const float d[3] = { s->dir.x, s->dir.y, s->dir.z };
	const float inf = std::numeric_limits<float>::infinity();
	const float cell = static_cast<float>(1 << cell_bits);
	for (int a = 0; a < 3; ++a) {
		if (d[a] > 0.f) {
			s->step[a] = 1;
			s->t_delta[a] = cell / d[a];
			const float boundary =
				static_cast<float>(s->voxel[a] + 1) * cell - 0.5f;
			s->t_max[a] = (boundary - o[a]) / d[a];
		} else if (d[a] < 0.f) {
			s->step[a] = -1;
			s->t_delta[a] = cell / -d[a];
			const float boundary =
				static_cast<float>(s->voxel[a]) * cell - 0.5f;
			s->t_max[a] = (boundary - o[a]) / d[a];
		} else {
			s->step[a] = 1;
			s->t_delta[a] = inf;
			s->t_max[a] = inf;
		}
		if (s->t_max[a] < 0.f) {
			s->t_max[a] = 0.f;
		}
	}
}

inline bool cell_contains_skip(const std::int32_t cell[3], int cell_bits,
	const WorldPos* skip)
{
	if (skip == nullptr) {
		return false;
	}
	return (static_cast<std::int32_t>(skip->x) >> cell_bits) == cell[0]
		&& (static_cast<std::int32_t>(skip->y) >> cell_bits) == cell[1]
		&& (static_cast<std::int32_t>(skip->z) >> cell_bits) == cell[2];
}

inline MipClass mip2_at(const OccupancyMips& mips, const std::int32_t v8[3])
{
	const int lx = (v8[0] * 8) & (kMapBlockSize - 1);
	const int ly = (v8[1] * 8) & (kMapBlockSize - 1);
	const int lz = (v8[2] * 8) & (kMapBlockSize - 1);
	return static_cast<MipClass>(
		mips.mip2[static_cast<std::size_t>(mip2_index(lx, ly, lz))]);
}

inline MipClass mip4_at(const OccupancyMips& mips, const std::int32_t v4[3])
{
	const int lx = (v4[0] * 4) & (kMapBlockSize - 1);
	const int ly = (v4[1] * 4) & (kMapBlockSize - 1);
	const int lz = (v4[2] * 4) & (kMapBlockSize - 1);
	return static_cast<MipClass>(
		mips.mip4[static_cast<std::size_t>(mip4_index(lx, ly, lz))]);
}

inline MipClass mip8_at(const OccupancyMips& mips, const std::int32_t v2[3])
{
	const int lx = (v2[0] * 2) & (kMapBlockSize - 1);
	const int ly = (v2[1] * 2) & (kMapBlockSize - 1);
	const int lz = (v2[2] * 2) & (kMapBlockSize - 1);
	return static_cast<MipClass>(
		mips.mip8[static_cast<std::size_t>(mip8_index(lx, ly, lz))]);
}

// Skip occupancy through an Open parent. Same node DDA steps as
// ray_clear_grid, so vis matches; Extra Skip tests are the cost saved.
inline void skip_open(DdaState* s, const std::int32_t parent[3],
	int parent_bits)
{
	int guard = 0;
	while (!s->done) {
		if (++guard > 4096) {
			s->done = true;
			return;
		}
		if ((s->voxel[0] >> parent_bits) != parent[0]
				|| (s->voxel[1] >> parent_bits) != parent[1]
				|| (s->voxel[2] >> parent_bits) != parent[2]) {
			return;
		}
		dda_step(s);
	}
}

} // namespace detail

// Single-ray node Extra DDA. OccupancyGrid::On without MapBlock buckets.
//
// Why: nested DDA must A/B against the same Extra class bytes without
// ray_clear_many's many-to-one wavefront. ray_clear stays MapBlock*.
//
// What: step nodes orig→dest. Extra Skip/Solid skip occ(); Custom
// slabs. Missing MapBlock occludes. skip nullptr tests the start voxel.
//
// How: dda_init / dda_step; snap_occludes.
template<typename BlockGetter, typename Occupancy>
bool ray_clear_grid(Vec3f orig, Vec3f dest, const WorldPos* skip,
	BlockGetter get, Occupancy occ, bool liquids = false)
{
	detail::DdaState s;
	detail::dda_init(&s, orig, dest);
	int guard = 0;
	while (!s.done) {
		if (++guard > 1'000'000) {
			return false;
		}
		WorldPos pos {};
		if (!detail::voxel_to_world(s.voxel, &pos)) {
			return false;
		}
		if (!(skip != nullptr && pos == *skip)) {
			const MapBlockSnap snap = get(world_to_block(pos));
			if (detail::snap_occludes(pos, snap.block,
					extra_mips(snap.extra, liquids), orig, dest, occ)) {
				return false;
			}
		}
		detail::dda_step(&s);
	}
	return true;
}

// Nested Open-cell skip on Extra mips. Mixed/Closed stay node DDA.
//
// Why: empty 8-node / 4-node / 2-node cells can skip occupancy tests.
// Node DDA still walks every voxel. This is a separate kernel so both
// stay A/B-able; not a flag on ray_clear_many. Coarse-face re-init
// disagrees with node DDA on exact ±0.5 planes, so Open cells keep
// the same dda_step sequence and only skip snap_occludes.
//
// What: node-step orig→dest. Extra Open mip2/mip4/mip8 dda_steps to
// the cell exit without occupancy. Mixed/Closed and Extra-null test
// the node (snap_occludes). Missing MapBlock occludes. skip nullptr
// tests the start voxel. class_bits==0 is all-Open. A coarse cell that
// contains skip is not skipped.
//
// How: dda_init; skip_open on Open; dda_step + snap_occludes otherwise.
template<typename BlockGetter, typename Occupancy>
bool ray_clear_nested(Vec3f orig, Vec3f dest, const WorldPos* skip,
	BlockGetter get, Occupancy occ, bool liquids = false)
{
	detail::DdaState s;
	detail::dda_init(&s, orig, dest);
	int guard = 0;
	while (!s.done) {
		if (++guard > 1'000'000) {
			return false;
		}
		WorldPos pos {};
		if (!detail::voxel_to_world(s.voxel, &pos)) {
			return false;
		}
		const MapBlockSnap snap = get(world_to_block(pos));
		if (!snap.block) {
			return false;
		}
		const OccupancyMips* mips = extra_mips(snap.extra, liquids);
		const bool skip_here = skip != nullptr && pos == *skip;
		if (mips != nullptr && !skip_here) {
			const std::int32_t v8[3] = {
				s.voxel[0] >> 3,
				s.voxel[1] >> 3,
				s.voxel[2] >> 3,
			};
			MipClass m2 = MipClass::Mixed;
			if (mips->class_bits == 0) {
				m2 = MipClass::Open;
			} else {
				m2 = detail::mip2_at(*mips, v8);
			}
			if (m2 == MipClass::Open
					&& !detail::cell_contains_skip(v8, 3, skip)) {
				detail::skip_open(&s, v8, 3);
				continue;
			}
			const std::int32_t v4[3] = {
				s.voxel[0] >> 2,
				s.voxel[1] >> 2,
				s.voxel[2] >> 2,
			};
			const MipClass m4 = detail::mip4_at(*mips, v4);
			if (m4 == MipClass::Open
					&& !detail::cell_contains_skip(v4, 2, skip)) {
				detail::skip_open(&s, v4, 2);
				continue;
			}
			const std::int32_t v2[3] = {
				s.voxel[0] >> 1,
				s.voxel[1] >> 1,
				s.voxel[2] >> 1,
			};
			const MipClass m8 = detail::mip8_at(*mips, v2);
			if (m8 == MipClass::Open
					&& !detail::cell_contains_skip(v2, 1, skip)) {
				detail::skip_open(&s, v2, 1);
				continue;
			}
		}
		if (!skip_here) {
			if (detail::snap_occludes(pos, snap.block, mips, orig,
					dest, occ)) {
				return false;
			}
		}
		detail::dda_step(&s);
	}
	return true;
}

// Many independent orig→dest LOS with nested Open-cell skip.
//
// Why: find_visible_from is scattered origins to one dest. Nested
// won independent-ray A/B vs node Extra DDA. Extra-null is already
// snap_occludes leftover inside ray_clear_nested (live occ()). Do
// not add OccupancyGrid::Nested; this is not a MapBlock wavefront.
//
// What: one ray_clear_nested per origin. skip[i] is that ray's skip
// voxel; skip nullptr tests every voxel, including DDA start.
//
// How: loop origins; write vis bits. Missing MapBlock occludes.
template<typename BlockGetter, typename Occupancy>
void ray_clear_nested_many(const std::vector<Vec3f>& origins, Vec3f dest,
	BlockGetter get, Occupancy occ, std::vector<char>* visible,
	const std::vector<WorldPos>* skip = nullptr, bool liquids = false)
{
	visible->assign(origins.size(), 0);
	for (std::size_t i = 0; i < origins.size(); ++i) {
		const WorldPos* s = (skip != nullptr) ? &(*skip)[i] : nullptr;
		(*visible)[i] = static_cast<char>(
			ray_clear_nested(origins[i], dest, s, get, occ, liquids)
				? 1 : 0);
	}
}

namespace detail {

inline std::int32_t block_cid(const MapBlock& blk, WorldPos pos)
{
	return static_cast<std::int32_t>(
		blk.cid(world_local(pos.x), world_local(pos.y), world_local(pos.z)));
}

inline RayMarch make_hit(float t_param, float max_dist, std::int32_t cid)
{
	RayMarch r;
	r.status = RayMarchStatus::Hit;
	r.t = t_param * max_dist;
	r.cid = cid;
	return r;
}

inline RayMarch make_need(BlockPos bp)
{
	RayMarch r;
	r.status = RayMarchStatus::NeedBlock;
	r.need = bp;
	return r;
}

inline bool take_occ_budget(std::uint32_t* scanned, std::uint32_t* occ_budget)
{
	if (occ_budget != nullptr && *occ_budget == 0) {
		return false;
	}
	if (scanned != nullptr) {
		++*scanned;
	}
	if (occ_budget != nullptr) {
		--*occ_budget;
	}
	return true;
}

} // namespace detail

// Node Extra first-hit DDA. Missing MapBlock is NeedBlock, not a hit.
//
// Why: bulk_raycast parks for cache misses instead of treating them
// as occluders. Boolean ray_clear* stay unchanged.
//
// What: resume DdaState orig→dest. Extra Skip/Solid/Custom via
// snap_hit. occ_budget 0 yields so the job can time-slice. skip
// nullptr tests the start voxel.
//
// How: dda_step; snap_hit writes parametric t; Euclidean is t*max_dist.
// Hit cid is snapshot param0 of that voxel.
template<typename BlockGetter, typename Occupancy>
RayMarch ray_march(DdaState* s, float max_dist, BlockGetter get,
	Occupancy occ, std::uint32_t* scanned = nullptr,
	std::uint32_t* occ_budget = nullptr, const WorldPos* skip = nullptr,
	bool liquids = false)
{
	int guard = 0;
	while (!s->done) {
		if (++guard > 1'000'000) {
			s->done = true;
			return {};
		}
		WorldPos pos {};
		if (!detail::voxel_to_world(s->voxel, &pos)) {
			s->done = true;
			return {};
		}
		if (skip != nullptr && pos == *skip) {
			detail::dda_step(s);
			continue;
		}
		const MapBlockSnap snap = get(world_to_block(pos));
		if (!snap.block) {
			return detail::make_need(world_to_block(pos));
		}
		if (!detail::take_occ_budget(scanned, occ_budget)) {
			RayMarch r;
			r.status = RayMarchStatus::Yield;
			return r;
		}
		float t_param = 0.f;
		if (detail::snap_hit(pos, snap.block,
				extra_mips(snap.extra, liquids), s->orig, s->dest,
				occ, &t_param)) {
			s->done = true;
			return detail::make_hit(t_param, max_dist,
				detail::block_cid(*snap.block, pos));
		}
		detail::dda_step(s);
	}
	return {};
}

// Nested Open-cell first-hit DDA. class_bits==0 skips the 16³.
//
// Why: long sparse rays spend most steps in air. Nested skip_open
// avoids occupancy there; a missing block must park, not occlude.
//
// What: resume DdaState. Open mip2/4/8 and all-Open mapblocks
// dda_step without snap_hit. Mixed/Closed/Extra-null test the node.
// skip nullptr tests the start voxel; a skipped voxel is not
// occupancy-tested and does not park.
//
// How: dda_step the skip voxel; skip_open on Open; snap_hit leftover;
// NeedBlock if get() empty. Hit cid is snapshot param0 of that voxel.
template<typename BlockGetter, typename Occupancy>
RayMarch ray_march_nested(DdaState* s, float max_dist, BlockGetter get,
	Occupancy occ, std::uint32_t* scanned = nullptr,
	std::uint32_t* occ_budget = nullptr, const WorldPos* skip = nullptr,
	bool liquids = false)
{
	int guard = 0;
	while (!s->done) {
		if (++guard > 1'000'000) {
			s->done = true;
			return {};
		}
		WorldPos pos {};
		if (!detail::voxel_to_world(s->voxel, &pos)) {
			s->done = true;
			return {};
		}
		if (skip != nullptr && pos == *skip) {
			detail::dda_step(s);
			continue;
		}
		const MapBlockSnap snap = get(world_to_block(pos));
		if (!snap.block) {
			return detail::make_need(world_to_block(pos));
		}
		const OccupancyMips* mips = extra_mips(snap.extra, liquids);
		if (mips != nullptr) {
			if (mips->class_bits == 0) {
				const std::int32_t vb[3] = {
					s->voxel[0] >> kMapBlockSizeBits,
					s->voxel[1] >> kMapBlockSizeBits,
					s->voxel[2] >> kMapBlockSizeBits,
				};
				detail::skip_open(s, vb, kMapBlockSizeBits);
				continue;
			}
			const std::int32_t v8[3] = {
				s->voxel[0] >> 3,
				s->voxel[1] >> 3,
				s->voxel[2] >> 3,
			};
			if (detail::mip2_at(*mips, v8) == MipClass::Open) {
				detail::skip_open(s, v8, 3);
				continue;
			}
			const std::int32_t v4[3] = {
				s->voxel[0] >> 2,
				s->voxel[1] >> 2,
				s->voxel[2] >> 2,
			};
			if (detail::mip4_at(*mips, v4) == MipClass::Open) {
				detail::skip_open(s, v4, 2);
				continue;
			}
			const std::int32_t v2[3] = {
				s->voxel[0] >> 1,
				s->voxel[1] >> 1,
				s->voxel[2] >> 1,
			};
			if (detail::mip8_at(*mips, v2) == MipClass::Open) {
				detail::skip_open(s, v2, 1);
				continue;
			}
		}
		if (!detail::take_occ_budget(scanned, occ_budget)) {
			RayMarch r;
			r.status = RayMarchStatus::Yield;
			return r;
		}
		float t_param = 0.f;
		if (detail::snap_hit(pos, snap.block, mips, s->orig, s->dest,
				occ, &t_param)) {
			s->done = true;
			return detail::make_hit(t_param, max_dist,
				detail::block_cid(*snap.block, pos));
		}
		detail::dda_step(s);
	}
	return {};
}

} // namespace raycast
} // namespace cpp
