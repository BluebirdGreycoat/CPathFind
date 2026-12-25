#pragma once

// Mapblock wavefront over many origins → one dest. Ray state is SoA.
// One MapBlockSnap is pinned while live rays in that block are stepped.

#include "mapblock.hpp"
#include "mapblock_extra.hpp"
#include "occupancy_grid.hpp"
#include "raycast.hpp"

#include <cstdint>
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

enum class OccupancyGrid : unsigned char {
	Off,
	On,
};

namespace detail {

template<typename Occupancy>
bool snap_occludes(WorldPos pos, const MapBlock* blk,
	const MapBlockExtra* extra, Vec3f orig, Vec3f dest, Occupancy occ)
{
	if (!blk) {
		return true;
	}
	if (extra != nullptr) {
		if (extra->class_bits == 0) {
			return false;
		}
		const auto idx = static_cast<std::size_t>(
			occupancy_index(pos.x, pos.y, pos.z));
		const std::uint8_t c = extra->occupancy[idx];
		if (c == static_cast<std::uint8_t>(VoxelClass::Skip)) {
			return false;
		}
		if (c == static_cast<std::uint8_t>(VoxelClass::Solid)) {
			return true;
		}
	}
	const MapNode& node = blk->node(
		world_local(pos.x), world_local(pos.y), world_local(pos.z));
	return voxel_occludes(pos, node, orig, dest, occ);
}

} // namespace detail

// Bulk LOS is scalar Amanatides-Woo per live ray. Extra class bytes
// skip occ() on Skip/Solid; Custom still slabs. SIMD DDA does not
// fit this scan.
//
// Why: find_visible_from is scattered many-to-one. Rays leave the
// origin block immediately and fragment into small mixed-terrain
// buckets. Lockstep DDA pays n * max_steps with dead lanes.
// Handwritten 8-wide packets were ~0.83x vs scalar (occupancy
// gather / type-erasure). Occupancy-grid lockstep stayed ~0.40x on
// large_mixed even after Extra removed classify. Coherent air
// beams can win; this workload does not.
//
// What: bucket rays by MapBlock. OccupancyGrid::On reads Extra class
// bytes when present (class_bits == 0 skips occupancy; Skip / Solid /
// Custom otherwise). OccupancyGrid::Off and missing Extra use
// per-voxel occ() (do not classify all 4096). Missing MapBlock
// occludes. skip is optional per-ray voxels that are not tested.
//
// How: BlockGetter returns MapBlockSnap. Alive rays dda_step until
// they leave the block, die, or reach dest, then rebucket.
template<typename BlockGetter, typename Occupancy>
void ray_clear_many(const std::vector<Vec3f>& origins, Vec3f dest,
	BlockGetter get, Occupancy occ, std::vector<char>* visible,
	const std::vector<WorldPos>* skip = nullptr,
	OccupancyGrid grid = OccupancyGrid::On)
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
		const MapBlockExtra* extra = (grid == OccupancyGrid::On)
			? snap.extra : nullptr;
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
					if (detail::snap_occludes(pos, snap.block, extra, orig,
							dst, occ)) {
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
	OccupancyGrid grid = OccupancyGrid::On)
{
	std::vector<Vec3f> origins;
	origins.reserve(sources.size());
	for (WorldPos p : sources) {
		origins.push_back(node_center(p.x, p.y, p.z));
	}
	ray_clear_many(origins, dest, get, occ, visible, &sources, grid);
}

} // namespace raycast
} // namespace cpp
