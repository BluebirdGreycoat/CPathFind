// AVX2 8-wide mapblock packet tracer. Compiled as its own x86-64-v3 TU
// so the rest of the library stays on the baseline ISA. Callers must
// gate on raycast_avx2_supported(); this file is never an SSE 4-wide
// path.

#if !defined(__AVX2__)
#error "raycast_avx.cpp must be compiled with -march=x86-64-v3"
#endif

#include "raycast_bulk.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <immintrin.h>
#include <limits>

namespace cpp {
namespace detail {
namespace {

constexpr int kPacket = 8;

struct alignas(32) Packet {
	float t_max_x[kPacket];
	float t_max_y[kPacket];
	float t_max_z[kPacket];
	float t_delta_x[kPacket];
	float t_delta_y[kPacket];
	float t_delta_z[kPacket];
	std::int32_t voxel_x[kPacket];
	std::int32_t voxel_y[kPacket];
	std::int32_t voxel_z[kPacket];
	std::int32_t step_x[kPacket];
	std::int32_t step_y[kPacket];
	std::int32_t step_z[kPacket];
	std::int32_t skip_x[kPacket];
	std::int32_t skip_y[kPacket];
	std::int32_t skip_z[kPacket];
	std::size_t id[kPacket];
	std::uint32_t active = 0;
};

__m256i mask8(std::uint32_t bits)
{
	const __m256i vbits = _mm256_set1_epi32(static_cast<int>(bits));
	const __m256i lanes = _mm256_setr_epi32(1, 2, 4, 8, 16, 32, 64, 128);
	return _mm256_cmpeq_epi32(_mm256_and_si256(vbits, lanes), lanes);
}

std::uint32_t movemask_i32(const __m256i v)
{
	return static_cast<std::uint32_t>(
		_mm256_movemask_ps(_mm256_castsi256_ps(v)));
}

template<typename Fn>
void for_each_bit(std::uint32_t bits, Fn fn)
{
	while (bits != 0) {
		const int lane = std::countr_zero(bits);
		fn(lane);
		bits &= bits - 1u;
	}
}

std::uint32_t load_packet(const RaySoA& soa, const std::size_t* ids,
	std::size_t n, Packet* p)
{
	std::uint32_t active = 0;
	for (int i = 0; i < kPacket; ++i) {
		if (static_cast<std::size_t>(i) >= n || !soa.alive[ids[i]]) {
			continue;
		}
		const std::size_t r = ids[i];
		p->id[i] = r;
		p->t_max_x[i] = soa.t_max_x[r];
		p->t_max_y[i] = soa.t_max_y[r];
		p->t_max_z[i] = soa.t_max_z[r];
		p->t_delta_x[i] = soa.t_delta_x[r];
		p->t_delta_y[i] = soa.t_delta_y[r];
		p->t_delta_z[i] = soa.t_delta_z[r];
		p->voxel_x[i] = soa.voxel_x[r];
		p->voxel_y[i] = soa.voxel_y[r];
		p->voxel_z[i] = soa.voxel_z[r];
		p->step_x[i] = soa.step_x[r];
		p->step_y[i] = soa.step_y[r];
		p->step_z[i] = soa.step_z[r];
		p->skip_x[i] = soa.skip[r].x;
		p->skip_y[i] = soa.skip[r].y;
		p->skip_z[i] = soa.skip[r].z;
		active |= 1u << i;
	}
	return active;
}

void scatter_lane(RaySoA& soa, const Packet& p, int lane)
{
	const std::size_t r = p.id[static_cast<std::size_t>(lane)];
	soa.t_max_x[r] = p.t_max_x[lane];
	soa.t_max_y[r] = p.t_max_y[lane];
	soa.t_max_z[r] = p.t_max_z[lane];
	soa.voxel_x[r] = p.voxel_x[lane];
	soa.voxel_y[r] = p.voxel_y[lane];
	soa.voxel_z[r] = p.voxel_z[lane];
}

void kill_lanes(RaySoA& soa, Packet* p, std::uint32_t bits)
{
	for_each_bit(bits, [&](int lane) {
		const std::size_t r = p->id[static_cast<std::size_t>(lane)];
		soa.alive[r] = 0;
		soa.vis[r] = 0;
	});
	p->active &= ~bits;
}

std::uint32_t in_range_mask(const Packet& p)
{
	const __m256i lo = _mm256_set1_epi32(
		std::numeric_limits<MapInt>::min());
	const __m256i hi = _mm256_set1_epi32(
		std::numeric_limits<MapInt>::max());
	const __m256i vx = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_x));
	const __m256i vy = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_y));
	const __m256i vz = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_z));
	const __m256i bad_x = _mm256_or_si256(
		_mm256_cmpgt_epi32(lo, vx), _mm256_cmpgt_epi32(vx, hi));
	const __m256i bad_y = _mm256_or_si256(
		_mm256_cmpgt_epi32(lo, vy), _mm256_cmpgt_epi32(vy, hi));
	const __m256i bad_z = _mm256_or_si256(
		_mm256_cmpgt_epi32(lo, vz), _mm256_cmpgt_epi32(vz, hi));
	const __m256i bad = _mm256_or_si256(bad_x, _mm256_or_si256(bad_y, bad_z));
	return ~movemask_i32(bad) & 0xffu;
}

std::uint32_t skip_mask(const Packet& p)
{
	const __m256i vx = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_x));
	const __m256i vy = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_y));
	const __m256i vz = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_z));
	const __m256i sx = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.skip_x));
	const __m256i sy = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.skip_y));
	const __m256i sz = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.skip_z));
	const __m256i eq = _mm256_and_si256(_mm256_cmpeq_epi32(vx, sx),
		_mm256_and_si256(_mm256_cmpeq_epi32(vy, sy),
			_mm256_cmpeq_epi32(vz, sz)));
	return movemask_i32(eq);
}

std::uint32_t in_block_mask(const Packet& p, BlockPos bp)
{
	const __m256i vx = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_x));
	const __m256i vy = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_y));
	const __m256i vz = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_z));
	const __m256i bx = _mm256_srai_epi32(vx, kMapBlockSizeBits);
	const __m256i by = _mm256_srai_epi32(vy, kMapBlockSizeBits);
	const __m256i bz = _mm256_srai_epi32(vz, kMapBlockSizeBits);
	const __m256i eq = _mm256_and_si256(
		_mm256_cmpeq_epi32(bx, _mm256_set1_epi32(bp.x)),
		_mm256_and_si256(
			_mm256_cmpeq_epi32(by, _mm256_set1_epi32(bp.y)),
			_mm256_cmpeq_epi32(bz, _mm256_set1_epi32(bp.z))));
	return movemask_i32(eq);
}

void gather_nodes8(const MapBlock* blk, const Packet& p, std::uint32_t need,
	std::uint32_t* nodes)
{
	const __m256i fifteen = _mm256_set1_epi32(15);
	const __m256i vx = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_x));
	const __m256i vy = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_y));
	const __m256i vz = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p.voxel_z));
	const __m256i lx = _mm256_and_si256(vx, fifteen);
	const __m256i ly = _mm256_and_si256(vy, fifteen);
	const __m256i lz = _mm256_and_si256(vz, fifteen);
	const __m256i idx = _mm256_or_si256(lx,
		_mm256_or_si256(_mm256_slli_epi32(ly, 4),
			_mm256_slli_epi32(lz, 8)));
	const int* base = reinterpret_cast<const int*>(blk->data().data());
	const __m256i g = _mm256_mask_i32gather_epi32(
		_mm256_setzero_si256(), base, idx, mask8(need), 4);
	_mm256_store_si256(reinterpret_cast<__m256i*>(nodes), g);
}

// Matches detail::dda_step: tnext = min(t_max), done if !(tnext < 1),
// else step the first axis whose t_max is the minimum (X, then Y, then Z).
std::uint32_t dda_step8(Packet* p, std::uint32_t mask)
{
	__m256 tmx = _mm256_load_ps(p->t_max_x);
	__m256 tmy = _mm256_load_ps(p->t_max_y);
	__m256 tmz = _mm256_load_ps(p->t_max_z);
	const __m256 tdx = _mm256_load_ps(p->t_delta_x);
	const __m256 tdy = _mm256_load_ps(p->t_delta_y);
	const __m256 tdz = _mm256_load_ps(p->t_delta_z);
	__m256i vx = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p->voxel_x));
	__m256i vy = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p->voxel_y));
	__m256i vz = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p->voxel_z));
	const __m256i sx = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p->step_x));
	const __m256i sy = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p->step_y));
	const __m256i sz = _mm256_load_si256(
		reinterpret_cast<const __m256i*>(p->step_z));

	const __m256 tnext = _mm256_min_ps(tmx, _mm256_min_ps(tmy, tmz));
	const __m256 one = _mm256_set1_ps(1.f);
	const __m256 still = _mm256_cmp_ps(tnext, one, _CMP_LT_OQ);
	const __m256i live_i = _mm256_and_si256(
		_mm256_castps_si256(still), mask8(mask));
	const __m256 live = _mm256_castsi256_ps(live_i);

	const __m256 le_xy = _mm256_cmp_ps(tmx, tmy, _CMP_LE_OQ);
	const __m256 le_xz = _mm256_cmp_ps(tmx, tmz, _CMP_LE_OQ);
	const __m256 le_yz = _mm256_cmp_ps(tmy, tmz, _CMP_LE_OQ);
	const __m256 take_x0 = _mm256_and_ps(le_xy, le_xz);
	const __m256 take_y0 = _mm256_andnot_ps(take_x0, le_yz);
	const __m256 ones = _mm256_castsi256_ps(_mm256_set1_epi32(-1));
	const __m256 take_z0 = _mm256_andnot_ps(take_x0,
		_mm256_andnot_ps(take_y0, ones));
	const __m256 take_x = _mm256_and_ps(take_x0, live);
	const __m256 take_y = _mm256_and_ps(take_y0, live);
	const __m256 take_z = _mm256_and_ps(take_z0, live);
	const __m256i take_xi = _mm256_castps_si256(take_x);
	const __m256i take_yi = _mm256_castps_si256(take_y);
	const __m256i take_zi = _mm256_castps_si256(take_z);

	vx = _mm256_add_epi32(vx, _mm256_and_si256(sx, take_xi));
	vy = _mm256_add_epi32(vy, _mm256_and_si256(sy, take_yi));
	vz = _mm256_add_epi32(vz, _mm256_and_si256(sz, take_zi));
	tmx = _mm256_add_ps(tmx, _mm256_and_ps(tdx, take_x));
	tmy = _mm256_add_ps(tmy, _mm256_and_ps(tdy, take_y));
	tmz = _mm256_add_ps(tmz, _mm256_and_ps(tdz, take_z));

	_mm256_store_ps(p->t_max_x, tmx);
	_mm256_store_ps(p->t_max_y, tmy);
	_mm256_store_ps(p->t_max_z, tmz);
	_mm256_store_si256(reinterpret_cast<__m256i*>(p->voxel_x), vx);
	_mm256_store_si256(reinterpret_cast<__m256i*>(p->voxel_y), vy);
	_mm256_store_si256(reinterpret_cast<__m256i*>(p->voxel_z), vz);

	const std::uint32_t done = ~movemask_i32(_mm256_castps_si256(still))
		& 0xffu;
	return done & mask;
}

void advance_packet(RaySoA& soa, Packet* p, BlockPos bp, const MapBlock* blk,
	RayOccupancyFn occ, std::vector<std::size_t>* out_ids)
{
	int guard = 0;
	while (p->active != 0) {
		if (++guard > 4096) {
			kill_lanes(soa, p, p->active);
			break;
		}

		const std::uint32_t bad = p->active & ~in_range_mask(*p);
		kill_lanes(soa, p, bad);
		if (p->active == 0) {
			break;
		}

		const std::uint32_t skip = skip_mask(*p) & p->active;
		std::uint32_t need = p->active & ~skip;
		if (blk == nullptr) {
			kill_lanes(soa, p, need);
			need = 0;
		}

		alignas(32) std::uint32_t node_u32[kPacket] {};
		if (need != 0 && blk != nullptr) {
			gather_nodes8(blk, *p, need, node_u32);
		}

		std::uint32_t solid = 0;
		std::uint32_t boxes = 0;
		int box_n[kPacket] {};
		Aabb box_buf[kPacket][kMaxRayBoxes];
		for_each_bit(need, [&](int lane) {
			const WorldPos pos {
				static_cast<MapInt>(p->voxel_x[lane]),
				static_cast<MapInt>(p->voxel_y[lane]),
				static_cast<MapInt>(p->voxel_z[lane]),
			};
			const MapNode node = std::bit_cast<MapNode>(node_u32[lane]);
			const int n = occ(pos, node, box_buf[lane], kMaxRayBoxes);
			if (n < 0) {
				solid |= 1u << lane;
			} else if (n > 0) {
				boxes |= 1u << lane;
				box_n[lane] = n;
			}
		});
		kill_lanes(soa, p, solid);

		for_each_bit(boxes & p->active, [&](int lane) {
			const std::size_t r = p->id[static_cast<std::size_t>(lane)];
			const Vec3f orig {
				soa.orig_x[r], soa.orig_y[r], soa.orig_z[r],
			};
			const Vec3f dest {
				soa.dest_x[r], soa.dest_y[r], soa.dest_z[r],
			};
			const Vec3f c = node_center(p->voxel_x[lane], p->voxel_y[lane],
				p->voxel_z[lane]);
			for (int i = 0; i < box_n[lane]; ++i) {
				if (aabb_intersect_segment(orig, dest,
						aabb_translated(box_buf[lane][i], c))) {
					kill_lanes(soa, p, 1u << lane);
					break;
				}
			}
		});

		if (p->active == 0) {
			break;
		}

		const std::uint32_t done = dda_step8(p, p->active);
		for_each_bit(done, [&](int lane) {
			scatter_lane(soa, *p, lane);
			const std::size_t r = p->id[static_cast<std::size_t>(lane)];
			soa.alive[r] = 0;
			soa.vis[r] = 1;
		});
		p->active &= ~done;

		const std::uint32_t stay = in_block_mask(*p, bp) & p->active;
		const std::uint32_t leave = p->active & ~stay;
		for_each_bit(leave, [&](int lane) {
			scatter_lane(soa, *p, lane);
			const std::size_t r = p->id[static_cast<std::size_t>(lane)];
			soa.alive[r] = 1;
			out_ids->push_back(r);
		});
		p->active = stay;
	}
}

} // namespace

void ray_packet_advance_avx2(RaySoA& soa, const std::size_t* ids, std::size_t n,
	BlockPos bp, const MapBlock* blk, RayOccupancyFn occ,
	std::vector<std::size_t>* out_ids)
{
	const std::size_t width = static_cast<std::size_t>(kPacket);
	for (std::size_t off = 0; off < n; off += width) {
		const std::size_t m = std::min(width, n - off);
		Packet p {};
		p.active = load_packet(soa, ids + off, m, &p);
		if (p.active == 0) {
			continue;
		}
		advance_packet(soa, &p, bp, blk, occ, out_ids);
	}
}

} // namespace detail
} // namespace cpp
