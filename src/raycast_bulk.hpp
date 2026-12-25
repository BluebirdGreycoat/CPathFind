#pragma once

// Mapblock wavefront over many origins → one dest. Ray state is SoA.
// One MapBlockSnap is pinned while live rays in that block are stepped.
// Large buckets use Extra occupancy (or classify the 16³) then lockstep
// DDA in place on RaySoA (dead mask; compact vis/leavers at block end).
// Tiny buckets and Scalar keep per-voxel occupancy.

#include "mapblock.hpp"
#include "mapblock_extra.hpp"
#include "occupancy_grid.hpp"
#include "raycast.hpp"
#include "walkable_boxes.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

namespace cpp {
namespace raycast {

struct RaySoA {
	std::size_t n = 0;
	std::vector<float> orig_x;
	std::vector<float> orig_y;
	std::vector<float> orig_z;
	std::vector<float> dest_x;
	std::vector<float> dest_y;
	std::vector<float> dest_z;
	std::vector<float> dir_x;
	std::vector<float> dir_y;
	std::vector<float> dir_z;
	std::vector<float> t_max_x;
	std::vector<float> t_max_y;
	std::vector<float> t_max_z;
	std::vector<float> t_delta_x;
	std::vector<float> t_delta_y;
	std::vector<float> t_delta_z;
	std::vector<std::int32_t> voxel_x;
	std::vector<std::int32_t> voxel_y;
	std::vector<std::int32_t> voxel_z;
	std::vector<std::int8_t> step_x;
	std::vector<std::int8_t> step_y;
	std::vector<std::int8_t> step_z;
	std::vector<std::uint8_t> alive;
	std::vector<std::uint8_t> vis;
	std::vector<WorldPos> skip;
	std::vector<std::uint8_t> skip_on;

	void resize(std::size_t count)
	{
		n = count;
		orig_x.assign(count, 0.f);
		orig_y.assign(count, 0.f);
		orig_z.assign(count, 0.f);
		dest_x.assign(count, 0.f);
		dest_y.assign(count, 0.f);
		dest_z.assign(count, 0.f);
		dir_x.assign(count, 0.f);
		dir_y.assign(count, 0.f);
		dir_z.assign(count, 0.f);
		t_max_x.assign(count, 0.f);
		t_max_y.assign(count, 0.f);
		t_max_z.assign(count, 0.f);
		t_delta_x.assign(count, 0.f);
		t_delta_y.assign(count, 0.f);
		t_delta_z.assign(count, 0.f);
		voxel_x.assign(count, 0);
		voxel_y.assign(count, 0);
		voxel_z.assign(count, 0);
		step_x.assign(count, 1);
		step_y.assign(count, 1);
		step_z.assign(count, 1);
		alive.assign(count, 1);
		vis.assign(count, 0);
		skip.assign(count, WorldPos {});
		skip_on.assign(count, 0);
	}
};

inline void soa_load_dda(RaySoA& soa, std::size_t i, const detail::DdaState& s,
	WorldPos skip)
{
	soa.orig_x[i] = s.orig.x;
	soa.orig_y[i] = s.orig.y;
	soa.orig_z[i] = s.orig.z;
	soa.dest_x[i] = s.dest.x;
	soa.dest_y[i] = s.dest.y;
	soa.dest_z[i] = s.dest.z;
	soa.dir_x[i] = s.dir.x;
	soa.dir_y[i] = s.dir.y;
	soa.dir_z[i] = s.dir.z;
	soa.t_max_x[i] = s.t_max[0];
	soa.t_max_y[i] = s.t_max[1];
	soa.t_max_z[i] = s.t_max[2];
	soa.t_delta_x[i] = s.t_delta[0];
	soa.t_delta_y[i] = s.t_delta[1];
	soa.t_delta_z[i] = s.t_delta[2];
	soa.voxel_x[i] = s.voxel[0];
	soa.voxel_y[i] = s.voxel[1];
	soa.voxel_z[i] = s.voxel[2];
	soa.step_x[i] = s.step[0];
	soa.step_y[i] = s.step[1];
	soa.step_z[i] = s.step[2];
	soa.skip[i] = skip;
}

inline detail::DdaState soa_store_dda(const RaySoA& soa, std::size_t i)
{
	detail::DdaState s;
	s.orig = Vec3f { soa.orig_x[i], soa.orig_y[i], soa.orig_z[i] };
	s.dest = Vec3f { soa.dest_x[i], soa.dest_y[i], soa.dest_z[i] };
	s.dir = Vec3f { soa.dir_x[i], soa.dir_y[i], soa.dir_z[i] };
	s.t_max[0] = soa.t_max_x[i];
	s.t_max[1] = soa.t_max_y[i];
	s.t_max[2] = soa.t_max_z[i];
	s.t_delta[0] = soa.t_delta_x[i];
	s.t_delta[1] = soa.t_delta_y[i];
	s.t_delta[2] = soa.t_delta_z[i];
	s.voxel[0] = soa.voxel_x[i];
	s.voxel[1] = soa.voxel_y[i];
	s.voxel[2] = soa.voxel_z[i];
	s.step[0] = soa.step_x[i];
	s.step[1] = soa.step_y[i];
	s.step[2] = soa.step_z[i];
	s.done = soa.alive[i] == 0;
	return s;
}

inline BlockPos soa_block(const RaySoA& soa, std::size_t i)
{
	const std::int32_t v[3] = {
		soa.voxel_x[i], soa.voxel_y[i], soa.voxel_z[i],
	};
	WorldPos p {};
	if (!detail::voxel_to_world(v, &p)) {
		return BlockPos {};
	}
	return world_to_block(p);
}

enum class Simd : unsigned char {
	Auto,
	Scalar,
	Avx2,
};

inline bool avx2_supported() noexcept
{
#if defined(__GNUC__)
	return __builtin_cpu_supports("avx2") != 0;
#else
	return false;
#endif
}

// Grid fill classifies all 4096 voxels in the pinned block. Short
// rays (a 4–12 node AABB, lava clumps) do not break even below a
// full 16³ bucket; see perf lava_* / lava_n* / beam_n*. Auto stays
// on Scalar under this count.
constexpr std::size_t kGridMinRays = 4096;

namespace detail {

struct LockstepScratch {
	std::vector<std::uint8_t> dead;
	std::vector<std::uint8_t> vis;
	std::vector<std::uint8_t> leave;
	std::vector<std::uint8_t> custom;

	void ensure(std::size_t n)
	{
		if (dead.size() < n) {
			dead.resize(n);
			vis.resize(n);
			leave.resize(n);
			custom.resize(n);
		}
	}
};

template<typename Occupancy>
void lockstep_grid_advance(RaySoA& soa, const std::vector<std::size_t>& ids,
	BlockPos bp, const MapBlock* blk, const std::uint8_t* grid,
	std::uint8_t class_bits, Occupancy occ, LockstepScratch* scratch,
	std::vector<std::size_t>* leavers)
{
	const std::size_t n = ids.size();
	scratch->ensure(n);
	auto& dead = scratch->dead;
	auto& vis = scratch->vis;
	auto& leave = scratch->leave;
	auto& custom = scratch->custom;
	std::fill(dead.begin(), dead.begin() + static_cast<std::ptrdiff_t>(n), 0);
	std::fill(vis.begin(), vis.begin() + static_cast<std::ptrdiff_t>(n), 0);
	std::fill(leave.begin(), leave.begin() + static_cast<std::ptrdiff_t>(n),
		0);
	std::fill(custom.begin(), custom.begin() + static_cast<std::ptrdiff_t>(n),
		0);

	const bool has_solid = (class_bits
		& static_cast<std::uint8_t>(VoxelClass::Solid)) != 0;
	const bool has_custom = (class_bits
		& static_cast<std::uint8_t>(VoxelClass::Custom)) != 0;
	const int lo = std::numeric_limits<MapInt>::min();
	const int hi = std::numeric_limits<MapInt>::max();
	const std::uint8_t kSolid = static_cast<std::uint8_t>(VoxelClass::Solid);
	const std::uint8_t kCustom = static_cast<std::uint8_t>(VoxelClass::Custom);

	int guard = 0;
	int live = static_cast<int>(n);
	while (live > 0) {
		if (++guard > 4096) {
			for (std::size_t i = 0; i < n; ++i) {
				const int active = (dead[i] == 0 && leave[i] == 0) ? 1 : 0;
				dead[i] = static_cast<std::uint8_t>(dead[i] | active);
			}
			break;
		}

		if (has_solid || has_custom) {
			int any_custom = 0;
			for (std::size_t i = 0; i < n; ++i) {
				const std::size_t r = ids[i];
				const int active = (dead[i] == 0 && leave[i] == 0) ? 1 : 0;
				const int in_range = (soa.voxel_x[r] >= lo
					&& soa.voxel_x[r] <= hi
					&& soa.voxel_y[r] >= lo && soa.voxel_y[r] <= hi
					&& soa.voxel_z[r] >= lo && soa.voxel_z[r] <= hi)
					? 1 : 0;
				dead[i] = static_cast<std::uint8_t>(
					dead[i] | (active & (1 - in_range)));
				const int still = (dead[i] == 0 && leave[i] == 0) ? 1 : 0;
				const int idx = occupancy_index(soa.voxel_x[r],
					soa.voxel_y[r], soa.voxel_z[r]);
				const std::uint8_t c = grid[idx];
				const int is_skip = soa.skip_on[r]
					& ((soa.voxel_x[r] == soa.skip[r].x
						&& soa.voxel_y[r] == soa.skip[r].y
						&& soa.voxel_z[r] == soa.skip[r].z) ? 1 : 0);
				const int test = still & (1 - is_skip);
				dead[i] = static_cast<std::uint8_t>(
					dead[i] | (test & ((c == kSolid) ? 1 : 0)));
				custom[i] = static_cast<std::uint8_t>(
					test & ((c == kCustom) ? 1 : 0));
				any_custom |= custom[i];
			}
			if (any_custom != 0) {
				for (std::size_t i = 0; i < n; ++i) {
					if (custom[i] == 0 || dead[i] != 0 || leave[i] != 0) {
						custom[i] = 0;
						continue;
					}
					const std::size_t r = ids[i];
					const WorldPos pos {
						static_cast<MapInt>(soa.voxel_x[r]),
						static_cast<MapInt>(soa.voxel_y[r]),
						static_cast<MapInt>(soa.voxel_z[r]),
					};
					const MapNode& node = blk->node(
						world_local(pos.x), world_local(pos.y),
						world_local(pos.z));
					const Vec3f orig {
						soa.orig_x[r], soa.orig_y[r], soa.orig_z[r],
					};
					const Vec3f destv {
						soa.dest_x[r], soa.dest_y[r], soa.dest_z[r],
					};
					if (voxel_occludes(pos, node, orig, destv, occ)) {
						dead[i] = 1;
					}
					custom[i] = 0;
				}
			}
		}

		live = 0;
		for (std::size_t i = 0; i < n; ++i) {
			const std::size_t r = ids[i];
			const int mask = (dead[i] == 0 && leave[i] == 0) ? 1 : 0;
			const int done = dda_step_masked(&soa.t_max_x[r], &soa.t_max_y[r],
				&soa.t_max_z[r], &soa.voxel_x[r], &soa.voxel_y[r],
				&soa.voxel_z[r], soa.t_delta_x[r], soa.t_delta_y[r],
				soa.t_delta_z[r], soa.step_x[r], soa.step_y[r],
				soa.step_z[r], mask);
			vis[i] = static_cast<std::uint8_t>(vis[i] | done);
			dead[i] = static_cast<std::uint8_t>(dead[i] | done);
			const int still = (dead[i] == 0 && leave[i] == 0) ? 1 : 0;
			const int in_range = (soa.voxel_x[r] >= lo && soa.voxel_x[r] <= hi
				&& soa.voxel_y[r] >= lo && soa.voxel_y[r] <= hi
				&& soa.voxel_z[r] >= lo && soa.voxel_z[r] <= hi) ? 1 : 0;
			dead[i] = static_cast<std::uint8_t>(
				dead[i] | (still & (1 - in_range)));
			const int stay = (dead[i] == 0 && leave[i] == 0) ? 1 : 0;
			const int bx = soa.voxel_x[r] >> kMapBlockSizeBits;
			const int by = soa.voxel_y[r] >> kMapBlockSizeBits;
			const int bz = soa.voxel_z[r] >> kMapBlockSizeBits;
			const int in_block = (bx == bp.x && by == bp.y && bz == bp.z)
				? 1 : 0;
			leave[i] = static_cast<std::uint8_t>(
				leave[i] | (stay & (1 - in_block)));
			live += (dead[i] == 0 && leave[i] == 0) ? 1 : 0;
		}
	}

	leavers->clear();
	leavers->reserve(n);
	for (std::size_t i = 0; i < n; ++i) {
		const std::size_t r = ids[i];
		if (vis[i] != 0) {
			soa.alive[r] = 0;
			soa.vis[r] = 1;
		} else if (dead[i] != 0) {
			soa.alive[r] = 0;
			soa.vis[r] = 0;
		} else {
			soa.alive[r] = 1;
			leavers->push_back(r);
		}
	}
}

} // namespace detail

// visible->size() == origins.size(); visible[i] != 0 iff origins[i] can
// see dest. Missing mapblocks occlude. BlockGetter returns MapBlockSnap.
// simd=Auto uses Extra occupancy or a job-local grid fill and lockstep
// DDA when the bucket is large enough. skip is optional per-ray voxels
// that are not occupancy-tested (null tests every voxel, including the
// DDA start).
template<typename BlockGetter, typename Occupancy>
void ray_clear_many(const std::vector<Vec3f>& origins, Vec3f dest,
	BlockGetter get, Occupancy occ, std::vector<char>* visible,
	const std::vector<WorldPos>* skip = nullptr,
	Simd simd = Simd::Auto)
{
	RaySoA soa;
	soa.resize(origins.size());
	std::unordered_map<BlockPos, std::vector<std::size_t>, BlockPosHash>
		buckets;
	std::vector<BlockPos> work;
	work.reserve(origins.size());

	for (std::size_t i = 0; i < origins.size(); ++i) {
		detail::DdaState s;
		detail::dda_init(&s, origins[i], dest);
		const WorldPos skip_pos = (skip != nullptr) ? (*skip)[i]
			: WorldPos {};
		soa_load_dda(soa, i, s, skip_pos);
		soa.skip_on[i] = (skip != nullptr) ? 1 : 0;
		soa.alive[i] = 1;
		soa.vis[i] = 0;
		const BlockPos bp = soa_block(soa, i);
		if (buckets[bp].empty()) {
			work.push_back(bp);
		}
		buckets[bp].push_back(i);
	}

	std::array<std::uint8_t, kMapBlockNodes> grid {};
	detail::LockstepScratch scratch;

	while (!work.empty()) {
		const BlockPos bp = work.back();
		work.pop_back();
		auto it = buckets.find(bp);
		if (it == buckets.end()) {
			continue;
		}
		std::vector<std::size_t> ids = std::move(it->second);
		buckets.erase(it);
		const MapBlockSnap snap = get(bp);
		const MapBlock* blk = snap.block;
		const bool use_grid = blk != nullptr
			&& (simd == Simd::Avx2
				|| (simd != Simd::Scalar
					&& ids.size() >= kGridMinRays));
		if (use_grid) {
			const std::uint8_t* grid_ptr = grid.data();
			std::uint8_t class_bits = 0;
			if (snap.extra != nullptr) {
				grid_ptr = snap.extra->occupancy.data();
				class_bits = snap.extra->class_bits;
			} else {
				class_bits = fill_occupancy_grid(*blk, occ, grid.data());
			}
			std::vector<std::size_t> leavers;
			detail::lockstep_grid_advance(soa, ids, bp, blk, grid_ptr,
				class_bits, occ, &scratch, &leavers);
			for (const std::size_t i : leavers) {
				if (!soa.alive[i]) {
					continue;
				}
				const BlockPos nbp = soa_block(soa, i);
				if (buckets[nbp].empty()) {
					work.push_back(nbp);
				}
				buckets[nbp].push_back(i);
			}
			continue;
		}
		for (const std::size_t i : ids) {
			if (!soa.alive[i]) {
				continue;
			}
			int guard = 0;
			while (soa.alive[i] && soa_block(soa, i) == bp) {
				if (++guard > 4096) {
					soa.alive[i] = 0;
					soa.vis[i] = 0;
					break;
				}
				detail::DdaState s = soa_store_dda(soa, i);
				WorldPos pos {};
				if (!detail::voxel_to_world(s.voxel, &pos)) {
					soa.alive[i] = 0;
					soa.vis[i] = 0;
					break;
				}
				const Vec3f orig { soa.orig_x[i], soa.orig_y[i],
					soa.orig_z[i] };
				const Vec3f dst { soa.dest_x[i], soa.dest_y[i],
					soa.dest_z[i] };
				if (!(soa.skip_on[i] && pos == soa.skip[i])) {
					if (!blk) {
						soa.alive[i] = 0;
						soa.vis[i] = 0;
						break;
					}
					const MapNode& node = blk->node(
						world_local(pos.x), world_local(pos.y),
						world_local(pos.z));
					if (detail::voxel_occludes(pos, node, orig, dst, occ)) {
						soa.alive[i] = 0;
						soa.vis[i] = 0;
						break;
					}
				}
				detail::dda_step(&s);
				soa_load_dda(soa, i, s, soa.skip[i]);
				if (s.done) {
					soa.alive[i] = 0;
					soa.vis[i] = 1;
					break;
				}
			}
			if (soa.alive[i]) {
				const BlockPos nbp = soa_block(soa, i);
				if (buckets[nbp].empty()) {
					work.push_back(nbp);
				}
				buckets[nbp].push_back(i);
			}
		}
	}

	visible->assign(origins.size(), 0);
	for (std::size_t i = 0; i < origins.size(); ++i) {
		(*visible)[i] = static_cast<char>(soa.vis[i]);
	}
}

// Node-center origins; skip[i] is sources[i] so the emitting node does
// not occlude itself.
template<typename BlockGetter, typename Occupancy>
void ray_clear_many(const std::vector<WorldPos>& sources, Vec3f dest,
	BlockGetter get, Occupancy occ, std::vector<char>* visible,
	Simd simd = Simd::Auto)
{
	std::vector<Vec3f> origins;
	origins.reserve(sources.size());
	for (WorldPos p : sources) {
		origins.push_back(node_center(p.x, p.y, p.z));
	}
	ray_clear_many(origins, dest, get, occ, visible, &sources, simd);
}

} // namespace raycast
} // namespace cpp
