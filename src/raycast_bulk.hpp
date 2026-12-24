#pragma once

// Mapblock wavefront over many origins → one dest. Ray state is SoA.
// One MapBlock* is pinned while live rays in that block are stepped.
// AVX2 8-wide packets (wavefront, not direction) overlay that layout
// when raycast_avx2_supported(); scalar is the fallback. The library
// is compiled as x86-64-v3; CPUID still selects packet vs scalar.

#include "mapblock.hpp"
#include "raycast.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace cpp {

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

enum class RaycastSimd : unsigned char {
	Auto,
	Scalar,
	Avx2,
};

inline bool raycast_avx2_supported() noexcept
{
#if defined(__GNUC__)
	static const bool ok = __builtin_cpu_supports("avx2") != 0;
	return ok;
#else
	return false;
#endif
}

namespace detail {

struct RayOccupancyFn {
	int (*call)(void* ctx, WorldPos pos, const MapNode& node, Aabb* out,
		int cap);
	void* ctx;

	int operator()(WorldPos pos, const MapNode& node, Aabb* out, int cap) const
	{
		return call(ctx, pos, node, out, cap);
	}
};

// Advance soa rays ids[0,n) while they remain in bp. Updates alive/vis
// and DDA fields. Appends still-alive leavers onto out_ids.
void ray_packet_advance_avx2(RaySoA& soa, const std::size_t* ids, std::size_t n,
	BlockPos bp, const MapBlock* blk, RayOccupancyFn occ,
	std::vector<std::size_t>* out_ids);

} // namespace detail

// visible->size() == sources.size(); visible[i] != 0 iff sources[i] can
// see dest. Missing mapblocks occlude. simd=Auto uses AVX2 packets when
// the CPU supports them.
template<typename BlockGetter, typename Occupancy>
void ray_clear_many(const std::vector<WorldPos>& sources, Vec3f dest,
	BlockGetter get, Occupancy occ, std::vector<char>* visible,
	RaycastSimd simd = RaycastSimd::Auto)
{
	RaySoA soa;
	soa.resize(sources.size());
	std::unordered_map<BlockPos, std::vector<std::size_t>, BlockPosHash>
		buckets;
	std::vector<BlockPos> work;
	work.reserve(sources.size());

	for (std::size_t i = 0; i < sources.size(); ++i) {
		const Vec3f orig = node_center(sources[i].x, sources[i].y,
			sources[i].z);
		detail::DdaState s;
		detail::dda_init(&s, orig, dest);
		soa_load_dda(soa, i, s, sources[i]);
		soa.alive[i] = 1;
		soa.vis[i] = 0;
		const BlockPos bp = soa_block(soa, i);
		if (buckets[bp].empty()) {
			work.push_back(bp);
		}
		buckets[bp].push_back(i);
	}

	const bool use_avx = simd != RaycastSimd::Scalar
		&& raycast_avx2_supported();
	Occupancy occ_local = occ;
	const detail::RayOccupancyFn occ_fn {
		[](void* ctx, WorldPos pos, const MapNode& node, Aabb* out, int cap) {
			return (*static_cast<Occupancy*>(ctx))(pos, node, out, cap);
		},
		&occ_local,
	};

	while (!work.empty()) {
		const BlockPos bp = work.back();
		work.pop_back();
		auto it = buckets.find(bp);
		if (it == buckets.end()) {
			continue;
		}
		std::vector<std::size_t> ids = std::move(it->second);
		buckets.erase(it);
		const MapBlock* blk = get(bp);
		if (use_avx) {
			std::vector<std::size_t> leavers;
			leavers.reserve(ids.size());
			detail::ray_packet_advance_avx2(soa, ids.data(), ids.size(),
				bp, blk, occ_fn, &leavers);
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
				if (!(pos == soa.skip[i])) {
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

	visible->assign(sources.size(), 0);
	for (std::size_t i = 0; i < sources.size(); ++i) {
		(*visible)[i] = static_cast<char>(soa.vis[i]);
	}
}

} // namespace cpp
