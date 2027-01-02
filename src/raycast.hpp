#pragma once

// Scalar Amanatides-Woo DDA in node units. Occupancy is a duck type:
// VoxelClass classify(const MapNode&) — skip / solid / custom, no AABBs.
// int operator()(WorldPos, const MapNode&, Aabb* out, int cap)
//   0 = skip (non-walkable), -1 = solid full cube, n > 0 = n AABBs
//   written node-center-relative. This kernel slab-tests those boxes;
//   it does not rotate param2 (see rotate_collision_boxes).

#include "aabb.hpp"
#include "mapblock.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace cpp {
namespace raycast {

constexpr int kMaxRayBoxes = 32;

enum class VoxelClass : std::uint8_t {
	Skip = 0,
	Solid = 1,
	Custom = 2,
};

namespace detail {

struct DdaState {
	Vec3f orig {};
	Vec3f dest {};
	Vec3f dir {};
	float t_max[3] {};
	float t_delta[3] {};
	std::int32_t voxel[3] {};
	std::int8_t step[3] {};
	bool done = false;
};

inline std::int32_t voxel_axis(float p)
{
	return static_cast<std::int32_t>(std::floor(p + 0.5f));
}

inline bool voxel_to_world(const std::int32_t v[3], WorldPos* out)
{
	const int lo = std::numeric_limits<MapInt>::min();
	const int hi = std::numeric_limits<MapInt>::max();
	if (v[0] < lo || v[0] > hi || v[1] < lo || v[1] > hi
			|| v[2] < lo || v[2] > hi) {
		return false;
	}
	*out = WorldPos {
		static_cast<MapInt>(v[0]),
		static_cast<MapInt>(v[1]),
		static_cast<MapInt>(v[2]),
	};
	return true;
}

inline void dda_init(DdaState* s, Vec3f orig, Vec3f dest)
{
	s->orig = orig;
	s->dest = dest;
	s->dir = Vec3f {
		dest.x - orig.x,
		dest.y - orig.y,
		dest.z - orig.z,
	};
	s->voxel[0] = voxel_axis(orig.x);
	s->voxel[1] = voxel_axis(orig.y);
	s->voxel[2] = voxel_axis(orig.z);
	s->done = false;
	const float o[3] = { orig.x, orig.y, orig.z };
	const float d[3] = { s->dir.x, s->dir.y, s->dir.z };
	const float inf = std::numeric_limits<float>::infinity();
	for (int a = 0; a < 3; ++a) {
		if (d[a] > 0.f) {
			s->step[a] = 1;
			s->t_delta[a] = 1.f / d[a];
			const float boundary = static_cast<float>(s->voxel[a]) + 0.5f;
			s->t_max[a] = (boundary - o[a]) / d[a];
		} else if (d[a] < 0.f) {
			s->step[a] = -1;
			s->t_delta[a] = -1.f / d[a];
			const float boundary = static_cast<float>(s->voxel[a]) - 0.5f;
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

// packed is a direction, or a world endpoint when packed_is_position.
// Position path writes dest = packed and |packed-orig|. Direction path
// writes orig + unit(packed)*max_dist. False on zero length.
inline bool packed_ray_dest(Vec3f orig, Vec3f packed, bool packed_is_position,
	float max_dist, Vec3f* dest, float* out_max)
{
	if (packed_is_position) {
		const Vec3f dir {
			packed.x - orig.x,
			packed.y - orig.y,
			packed.z - orig.z,
		};
		const float len2 = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
		if (!(len2 > 0.f)) {
			return false;
		}
		*dest = packed;
		*out_max = std::sqrt(len2);
		return true;
	}
	const float len2 = packed.x * packed.x + packed.y * packed.y
		+ packed.z * packed.z;
	if (!(len2 > 0.f) || !(max_dist > 0.f)) {
		return false;
	}
	const float len = std::sqrt(len2);
	*dest = Vec3f {
		orig.x + packed.x / len * max_dist,
		orig.y + packed.y / len * max_dist,
		orig.z + packed.z / len * max_dist,
	};
	*out_max = max_dist;
	return true;
}

inline void dda_step(DdaState* s)
{
	const float tnext = std::min(s->t_max[0],
		std::min(s->t_max[1], s->t_max[2]));
	if (!(tnext < 1.f)) {
		s->done = true;
		return;
	}
	if (s->t_max[0] <= s->t_max[1] && s->t_max[0] <= s->t_max[2]) {
		s->voxel[0] += s->step[0];
		s->t_max[0] += s->t_delta[0];
	} else if (s->t_max[1] <= s->t_max[2]) {
		s->voxel[1] += s->step[1];
		s->t_max[1] += s->t_delta[1];
	} else {
		s->voxel[2] += s->step[2];
		s->t_max[2] += s->t_delta[2];
	}
}

inline void block_dda_init(DdaState* s, Vec3f orig, Vec3f dest)
{
	dda_init(s, orig, dest);
	s->voxel[0] >>= kMapBlockSizeBits;
	s->voxel[1] >>= kMapBlockSizeBits;
	s->voxel[2] >>= kMapBlockSizeBits;
	const float o[3] = { orig.x, orig.y, orig.z };
	const float d[3] = { s->dir.x, s->dir.y, s->dir.z };
	const float inf = std::numeric_limits<float>::infinity();
	const float cell = static_cast<float>(kMapBlockSize);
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

template<typename Occupancy>
bool voxel_hit(WorldPos pos, const MapNode& node, Vec3f orig, Vec3f dest,
	Occupancy occ, float* t_hit)
{
	Aabb tmp[kMaxRayBoxes];
	const int n = occ(pos, node, tmp, kMaxRayBoxes);
	if (n < 0) {
		return aabb_intersect_segment(orig, dest,
			node_cube(pos.x, pos.y, pos.z), t_hit);
	}
	if (n == 0) {
		return false;
	}
	const Vec3f c = node_center(pos.x, pos.y, pos.z);
	float best = 2.f;
	bool hit = false;
	for (int i = 0; i < n; ++i) {
		float t = 0.f;
		if (aabb_intersect_segment(orig, dest, aabb_translated(tmp[i], c),
				&t)) {
			if (!hit || t < best) {
				best = t;
				hit = true;
			}
		}
	}
	if (hit && t_hit != nullptr) {
		*t_hit = best;
	}
	return hit;
}

template<typename Occupancy>
bool voxel_occludes(WorldPos pos, const MapNode& node, Vec3f orig, Vec3f dest,
	Occupancy occ)
{
	Aabb tmp[kMaxRayBoxes];
	const int n = occ(pos, node, tmp, kMaxRayBoxes);
	if (n < 0) {
		return true;
	}
	if (n == 0) {
		return false;
	}
	const Vec3f c = node_center(pos.x, pos.y, pos.z);
	for (int i = 0; i < n; ++i) {
		if (aabb_intersect_segment(orig, dest, aabb_translated(tmp[i], c))) {
			return true;
		}
	}
	return false;
}

} // namespace detail

enum class RayMarchStatus : std::uint8_t {
	Hit,
	Miss,
	NeedBlock,
	Yield,
};

struct RayMarch {
	RayMarchStatus status = RayMarchStatus::Miss;
	float t = -1.f;
	// Snapshot param0 of the hit node. -1 if not a hit.
	std::int32_t cid = -1;
	BlockPos need {};
};

using detail::DdaState;

// Single-ray LOS is scalar Amanatides-Woo. SIMD does not apply.
//
// Why: t_max is loop-carried along one ray, so DDA cannot autovec
// along the step. Across rays this is still one origin, not a
// coherent wavefront; find_visible_from's many-to-one scatter is
// ray_clear_many's problem, not this function's.
//
// What: step voxels orig→dest. skip is not occupancy-tested (the
// emitting node). A missing MapBlock occludes. Occupancy is occ()
// per voxel; Extra class bytes live on ray_clear_many.
//
// How: dda_init / dda_step; voxel_occludes calls occ() then slab.
template<typename BlockGetter, typename Occupancy>
bool ray_clear(Vec3f orig, Vec3f dest, WorldPos skip, BlockGetter get,
	Occupancy occ)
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
		if (!(pos == skip)) {
			const MapBlock* blk = get(world_to_block(pos));
			if (!blk) {
				return false;
			}
			const MapNode& node = blk->node(
				world_local(pos.x), world_local(pos.y), world_local(pos.z));
			if (detail::voxel_occludes(pos, node, orig, dest, occ)) {
				return false;
			}
		}
		detail::dda_step(&s);
	}
	return true;
}

// Visit each mapblock the segment orig→dest enters (block-grid DDA).
template<typename Fn>
void for_each_block_on_segment(Vec3f orig, Vec3f dest, Fn fn)
{
	detail::DdaState s;
	detail::block_dda_init(&s, orig, dest);
	int guard = 0;
	while (!s.done) {
		if (++guard > 100'000) {
			return;
		}
		WorldPos dummy {};
		if (!detail::voxel_to_world(s.voxel, &dummy)) {
			return;
		}
		fn(BlockPos { dummy.x, dummy.y, dummy.z });
		detail::dda_step(&s);
	}
}

} // namespace raycast
} // namespace cpp
