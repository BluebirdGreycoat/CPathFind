#include <boost/test/unit_test.hpp>

#include "aabb.hpp"
#include "cid_boxes.hpp"
#include "face_rays.hpp"
#include "fake_blocks.hpp"
#include "raycast.hpp"
#include "raycast_bulk.hpp"

#include <cstdint>
#include <cstddef>
#include <utility>
#include <vector>

BOOST_TEST_DONT_PRINT_LOG_VALUE(cpp::WorldPos)

using cpp::Aabb;
using cpp::CidBoxShape;
using cpp::MapNode;
using cpp::NodeBoxKind;
using cpp::ParamType2;
using cpp::Vec3f;
using cpp::WorldPos;
using cpp::node_center;
using cpp::raycast::Simd;
using cpp::raycast::VoxelClass;
using cpp::raycast::avx2_supported;
using cpp::raycast::emit_face_rays;
using cpp::raycast::fold_ray_vis;
using cpp::raycast::for_each_block_on_segment;
using cpp::raycast::kFaceRayOutset;
using cpp::raycast::ray_clear;
using cpp::raycast::ray_clear_many;
using cpp::rotate_collision_boxes;
using test::FakeBlocks;
using test::P;

namespace {

constexpr std::uint16_t kAir = 0;
constexpr std::uint16_t kSolid = 1;
constexpr std::uint16_t kSlab = 2;
constexpr std::uint16_t kStair = 3;
constexpr std::uint16_t kGhost = 4;

CidBoxShape stair_shape()
{
	CidBoxShape s;
	s.type = NodeBoxKind::Fixed;
	s.boxes.push_back(Aabb {
		Vec3f { -0.5f, -0.5f, -0.5f },
		Vec3f { 0.5f, 0.f, 0.5f },
	});
	s.boxes.push_back(Aabb {
		Vec3f { -0.5f, 0.f, 0.f },
		Vec3f { 0.5f, 0.5f, 0.5f },
	});
	return s;
}

struct TestOcc {
	VoxelClass classify(const MapNode& node) const
	{
		if (node.param0 == kAir || node.param0 == kGhost) {
			return VoxelClass::Skip;
		}
		if (node.param0 == kSolid) {
			return VoxelClass::Solid;
		}
		if (node.param0 == kSlab || node.param0 == kStair) {
			return VoxelClass::Custom;
		}
		return VoxelClass::Skip;
	}

	int operator()(WorldPos, const MapNode& node, Aabb* out, int cap) const
	{
		if (node.param0 == kAir || node.param0 == kGhost) {
			return 0;
		}
		if (node.param0 == kSolid) {
			return -1;
		}
		if (node.param0 == kSlab) {
			if (cap < 1) {
				return 0;
			}
			out[0] = Aabb {
				Vec3f { -0.5f, -0.5f, -0.5f },
				Vec3f { 0.5f, 0.f, 0.5f },
			};
			return 1;
		}
		if (node.param0 == kStair) {
			return rotate_collision_boxes(stair_shape(), ParamType2::Facedir,
				node.param2, out, cap);
		}
		return 0;
	}
};

void fill_air(FakeBlocks& b, WorldPos minp, WorldPos maxp)
{
	for (int z = minp.z; z <= maxp.z; ++z) {
		for (int y = minp.y; y <= maxp.y; ++y) {
			for (int x = minp.x; x <= maxp.x; ++x) {
				b.set(P(x, y, z), kAir);
			}
		}
	}
}

bool clear_from(FakeBlocks& b, WorldPos src, Vec3f dest)
{
	auto get = [&](cpp::BlockPos bp) { return b.get(bp); };
	return ray_clear(node_center(src.x, src.y, src.z), dest, src, get,
		TestOcc {});
}

std::vector<char> vis_many(FakeBlocks& b, const std::vector<WorldPos>& sources,
	Vec3f dest, Simd simd)
{
	std::vector<char> vis;
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	ray_clear_many(sources, dest, get, TestOcc {}, &vis, simd);
	return vis;
}

void check_simd_matches_scalar(FakeBlocks& b,
	const std::vector<WorldPos>& sources, Vec3f dest)
{
	const auto scalar = vis_many(b, sources, dest, Simd::Scalar);
	const auto auto_v = vis_many(b, sources, dest, Simd::Auto);
	BOOST_TEST(auto_v == scalar);
	if (!avx2_supported()) {
		return;
	}
	const auto avx = vis_many(b, sources, dest, Simd::Avx2);
	BOOST_TEST(avx == scalar);
}

std::vector<char> vis_many_orig(FakeBlocks& b,
	const std::vector<Vec3f>& origins, Vec3f dest, Simd simd,
	const std::vector<WorldPos>* skip = nullptr)
{
	std::vector<char> vis;
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	ray_clear_many(origins, dest, get, TestOcc {}, &vis, skip, simd);
	return vis;
}

void install_test_occupancy(FakeBlocks& b)
{
	for (const auto& [bp, block] : b.blocks) {
		cpp::MapBlockExtra extra;
		cpp::fill_mapblock_extra(*block, TestOcc {}, &extra);
		b.set_extra(bp, std::move(extra));
	}
}

void check_simd_matches_scalar_orig(FakeBlocks& b,
	const std::vector<Vec3f>& origins, Vec3f dest,
	const std::vector<WorldPos>* skip = nullptr)
{
	const auto scalar = vis_many_orig(b, origins, dest, Simd::Scalar,
		skip);
	const auto auto_v = vis_many_orig(b, origins, dest, Simd::Auto,
		skip);
	BOOST_TEST(auto_v == scalar);
	if (!avx2_supported()) {
		return;
	}
	const auto avx = vis_many_orig(b, origins, dest, Simd::Avx2, skip);
	BOOST_TEST(avx == scalar);
}

} // namespace

BOOST_AUTO_TEST_CASE(ray_dest_in_start_voxel_is_visible)
{
	FakeBlocks b;
	auto get = [&](cpp::BlockPos bp) { return b.get(bp); };
	BOOST_TEST(ray_clear(Vec3f { 0.f, 0.f, 0.f }, Vec3f { 0.2f, 0.1f, 0.f },
		P(0, 0, 0), get, TestOcc {}));
}

BOOST_AUTO_TEST_CASE(ray_axis_aligned_air_is_clear)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	BOOST_TEST(clear_from(b, P(0, 0, 0), Vec3f { 5.f, 0.f, 0.f }));
}

BOOST_AUTO_TEST_CASE(ray_diagonal_air_is_clear)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(4, 4, 4));
	BOOST_TEST(clear_from(b, P(0, 0, 0), Vec3f { 4.f, 4.f, 4.f }));
}

BOOST_AUTO_TEST_CASE(ray_skips_start_voxel)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(3, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	BOOST_TEST(clear_from(b, P(0, 0, 0), Vec3f { 3.f, 0.f, 0.f }));
}

BOOST_AUTO_TEST_CASE(ray_solid_cube_occludes)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	BOOST_TEST(!clear_from(b, P(0, 0, 0), Vec3f { 5.f, 0.f, 0.f }));
}

BOOST_AUTO_TEST_CASE(ray_non_walkable_with_box_does_not_occlude)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kGhost);
	BOOST_TEST(clear_from(b, P(0, 0, 0), Vec3f { 5.f, 0.f, 0.f }));
}

BOOST_AUTO_TEST_CASE(ray_slab_empty_half_passes)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, -1), P(4, 0, 0));
	b.set(P(2, 0, 0), kSlab);
	auto get = [&](cpp::BlockPos bp) { return b.get(bp); };
	BOOST_TEST(ray_clear(Vec3f { 0.f, 0.25f, 0.f }, Vec3f { 4.f, 0.25f, 0.f },
		P(0, 0, 0), get, TestOcc {}));
}

BOOST_AUTO_TEST_CASE(ray_slab_solid_half_blocks)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(4, 0, 0));
	b.set(P(2, 0, 0), kSlab);
	auto get = [&](cpp::BlockPos bp) { return b.get(bp); };
	BOOST_TEST(!ray_clear(Vec3f { 0.f, -0.25f, 0.f },
		Vec3f { 4.f, -0.25f, 0.f }, P(0, 0, 0), get, TestOcc {}));
}

BOOST_AUTO_TEST_CASE(ray_stair_facedir_miss_then_hit)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, -1), P(4, 0, 0));
	b.set(P(2, 0, 0), kStair, 0);
	auto get = [&](cpp::BlockPos bp) { return b.get(bp); };
	const Vec3f orig { 0.f, 0.25f, -0.25f };
	const Vec3f dest { 4.f, 0.25f, -0.25f };
	BOOST_TEST(ray_clear(orig, dest, P(0, 0, 0), get, TestOcc {}));
	b.set(P(2, 0, 0), kStair, 1);
	BOOST_TEST(!ray_clear(orig, dest, P(0, 0, 0), get, TestOcc {}));
}

BOOST_AUTO_TEST_CASE(ray_missing_block_occludes)
{
	FakeBlocks b;
	b.set(P(0, 0, 0), kAir);
	BOOST_TEST(!clear_from(b, P(0, 0, 0), Vec3f { 20.f, 0.f, 0.f }));
}

BOOST_AUTO_TEST_CASE(block_segment_covers_two_mapblocks)
{
	std::vector<cpp::BlockPos> seen;
	for_each_block_on_segment(Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 20.f, 0.f, 0.f }, [&](cpp::BlockPos bp) {
			seen.push_back(bp);
		});
	BOOST_TEST(seen.size() >= 2);
	BOOST_TEST(seen.front().x == 0);
	BOOST_TEST(seen.back().x == 1);
}

BOOST_AUTO_TEST_CASE(wavefront_two_sources_one_blocked)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(16, 0, 0));
	b.set(P(12, 0, 0), kSolid);
	std::vector<WorldPos> sources { P(0, 0, 0), P(16, 0, 0) };
	std::vector<char> vis;
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	ray_clear_many(sources, Vec3f { 8.f, 0.f, 0.f }, get, TestOcc {}, &vis);
	BOOST_REQUIRE_EQUAL(vis.size(), 2);
	BOOST_TEST(vis[0] != 0);
	BOOST_TEST(vis[1] == 0);
	check_simd_matches_scalar(b, sources, Vec3f { 8.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(wavefront_packet8_mixed_occlusion)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(8, 0, 0));
	b.set(P(4, 0, 0), kSolid);
	std::vector<WorldPos> sources;
	sources.reserve(8);
	for (int x = 0; x < 8; ++x) {
		sources.push_back(P(x, 0, 0));
	}
	const Vec3f dest { 8.f, 0.f, 0.f };
	const auto vis = vis_many(b, sources, dest, Simd::Scalar);
	BOOST_REQUIRE_EQUAL(vis.size(), 8);
	BOOST_TEST(vis[0] == 0);
	BOOST_TEST(vis[1] == 0);
	BOOST_TEST(vis[2] == 0);
	BOOST_TEST(vis[3] == 0);
	BOOST_TEST(vis[4] != 0);
	BOOST_TEST(vis[5] != 0);
	BOOST_TEST(vis[6] != 0);
	BOOST_TEST(vis[7] != 0);
	check_simd_matches_scalar(b, sources, dest);
}

BOOST_AUTO_TEST_CASE(wavefront_packet9_remainder_matches_scalar)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(8, 0, 0));
	b.set(P(4, 0, 0), kSolid);
	std::vector<WorldPos> sources;
	for (int x = 0; x < 9; ++x) {
		sources.push_back(P(x, 0, 0));
	}
	check_simd_matches_scalar(b, sources, Vec3f { 8.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(wavefront_packet_custom_boxes_match_scalar)
{
	FakeBlocks b;
	fill_air(b, P(0, -1, -1), P(4, 1, 1));
	b.set(P(2, 0, 0), kSlab);
	std::vector<WorldPos> sources;
	for (int z = -1; z <= 1; ++z) {
		for (int y : { -1, 0, 1 }) {
			sources.push_back(P(0, y, z));
		}
	}
	check_simd_matches_scalar(b, sources, Vec3f { 4.f, 0.25f, 0.f });
	check_simd_matches_scalar(b, sources, Vec3f { 4.f, -0.25f, 0.f });
}

BOOST_AUTO_TEST_CASE(wavefront_packet_cross_block_matches_scalar)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(20, 1, 3));
	b.set(P(12, 0, 0), kSolid);
	std::vector<WorldPos> sources;
	for (int y = 0; y < 2; ++y) {
		for (int z = 0; z < 4; ++z) {
			sources.push_back(P(0, y, z));
		}
	}
	check_simd_matches_scalar(b, sources, Vec3f { 20.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(wavefront_opposite_directions_in_one_packet)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(16, 0, 0));
	b.set(P(6, 0, 0), kSolid);
	const std::vector<WorldPos> sources {
		P(0, 0, 0), P(1, 0, 0), P(2, 0, 0), P(3, 0, 0),
		P(16, 0, 0), P(15, 0, 0), P(14, 0, 0), P(13, 0, 0),
	};
	check_simd_matches_scalar(b, sources, Vec3f { 8.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(wavefront_avx2_forced_when_supported)
{
	if (!avx2_supported()) {
		BOOST_TEST_MESSAGE("AVX2 not supported; scalar fallback only");
		return;
	}
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	const std::vector<WorldPos> sources { P(0, 0, 0), P(5, 0, 0) };
	const auto vis = vis_many(b, sources, Vec3f { 3.f, 0.f, 0.f },
		Simd::Avx2);
	BOOST_REQUIRE_EQUAL(vis.size(), 2);
	BOOST_TEST(vis[0] == 0);
	BOOST_TEST(vis[1] != 0);
}

BOOST_AUTO_TEST_CASE(face_cull_inside_emits_nothing)
{
	std::vector<WorldPos> hits { P(0, 0, 0) };
	std::vector<Vec3f> origins;
	std::vector<std::size_t> owner;
	emit_face_rays(hits, Vec3f { 0.2f, 0.f, 0.f }, &origins, &owner);
	BOOST_TEST(origins.empty());
	BOOST_TEST(owner.empty());
}

BOOST_AUTO_TEST_CASE(face_cull_minus_x_never_emits_plus_x)
{
	std::vector<WorldPos> hits { P(0, 0, 0) };
	std::vector<Vec3f> origins;
	std::vector<std::size_t> owner;
	emit_face_rays(hits, Vec3f { -2.f, 0.f, 0.f }, &origins, &owner);
	BOOST_REQUIRE_EQUAL(origins.size(), 1);
	BOOST_TEST(owner[0] == 0);
	BOOST_TEST(origins[0].x == 0.f - (0.5f + kFaceRayOutset));
	BOOST_TEST(origins[0].y == 0.f);
	BOOST_TEST(origins[0].z == 0.f);
}

BOOST_AUTO_TEST_CASE(face_cull_minus_x_and_plus_y)
{
	std::vector<WorldPos> hits { P(0, 0, 0) };
	std::vector<Vec3f> origins;
	std::vector<std::size_t> owner;
	emit_face_rays(hits, Vec3f { -2.f, 2.f, 0.f }, &origins, &owner);
	BOOST_REQUIRE_EQUAL(origins.size(), 2);
	BOOST_TEST(origins[0].x == 0.f - (0.5f + kFaceRayOutset));
	BOOST_TEST(origins[1].y == 0.f + (0.5f + kFaceRayOutset));
}

BOOST_AUTO_TEST_CASE(fold_ray_vis_ors_by_owner)
{
	const std::vector<char> vis { 1, 0, 1 };
	const std::vector<std::size_t> owner { 0, 0, 1 };
	std::vector<char> hit_vis;
	fold_ray_vis(vis, owner, 2, &hit_vis);
	BOOST_REQUIRE_EQUAL(hit_vis.size(), 2);
	BOOST_TEST(hit_vis[0] != 0);
	BOOST_TEST(hit_vis[1] != 0);
}

BOOST_AUTO_TEST_CASE(vec3f_start_skip_on_clears_solid_origin)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(3, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	const std::vector<Vec3f> origins { node_center(0, 0, 0) };
	const std::vector<WorldPos> skip { P(0, 0, 0) };
	const auto vis = vis_many_orig(b, origins, Vec3f { 3.f, 0.f, 0.f },
		Simd::Scalar, &skip);
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] != 0);
	check_simd_matches_scalar_orig(b, origins, Vec3f { 3.f, 0.f, 0.f },
		&skip);
}

BOOST_AUTO_TEST_CASE(vec3f_start_skip_off_tests_solid_origin)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(3, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	const std::vector<Vec3f> origins { node_center(0, 0, 0) };
	const auto vis = vis_many_orig(b, origins, Vec3f { 3.f, 0.f, 0.f },
		Simd::Scalar, nullptr);
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] == 0);
	check_simd_matches_scalar_orig(b, origins, Vec3f { 3.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(vec3f_fractional_start_is_not_node_center)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(4, 0, 0));
	const std::vector<Vec3f> origins { Vec3f { 0.2f, 0.f, 0.f } };
	const auto vis = vis_many_orig(b, origins, Vec3f { 4.f, 0.f, 0.f },
		Simd::Scalar);
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] != 0);
	check_simd_matches_scalar_orig(b, origins, Vec3f { 4.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(skip_off_front_face_through_source_dies)
{
	FakeBlocks b;
	fill_air(b, P(-4, -1, -1), P(1, 1, 1));
	b.set(P(0, 0, 0), kSolid);
	const std::vector<Vec3f> origins {
		Vec3f { 0.5f + kFaceRayOutset, 0.f, 0.f },
	};
	const auto vis = vis_many_orig(b, origins, Vec3f { -3.f, 0.f, 0.f },
		Simd::Scalar, nullptr);
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] == 0);
	check_simd_matches_scalar_orig(b, origins, Vec3f { -3.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(shallow_sea_center_blocked_top_face_clear)
{
	FakeBlocks b;
	fill_air(b, P(-1, -1, -1), P(6, 2, 1));
	for (int x = 2; x <= 5; ++x) {
		b.set(P(x, 0, 0), kSolid);
	}
	const Vec3f dest { 0.f, 1.5f, 0.f };
	const WorldPos interior = P(4, 0, 0);
	BOOST_TEST(!clear_from(b, interior, dest));

	std::vector<WorldPos> hits { interior };
	std::vector<Vec3f> origins;
	std::vector<std::size_t> owner;
	emit_face_rays(hits, dest, &origins, &owner);
	BOOST_REQUIRE_EQUAL(origins.size(), 2);
	const float outset = 0.5f + kFaceRayOutset;
	bool has_minus_x = false;
	bool has_plus_y = false;
	for (const auto& o : origins) {
		if (o.x == 4.f - outset) {
			has_minus_x = true;
		}
		if (o.y == outset) {
			has_plus_y = true;
		}
	}
	BOOST_TEST(has_minus_x);
	BOOST_TEST(has_plus_y);

	const auto vis = vis_many_orig(b, origins, dest, Simd::Scalar);
	BOOST_REQUIRE_EQUAL(vis.size(), 2);
	char any = 0;
	char minus_x_vis = 0;
	char plus_y_vis = 0;
	for (std::size_t i = 0; i < origins.size(); ++i) {
		if (origins[i].x == 4.f - outset) {
			minus_x_vis = vis[i];
		}
		if (origins[i].y == outset) {
			plus_y_vis = vis[i];
		}
		any = static_cast<char>(any | vis[i]);
	}
	BOOST_TEST(minus_x_vis == 0);
	BOOST_TEST(plus_y_vis != 0);
	BOOST_TEST(any != 0);
	check_simd_matches_scalar_orig(b, origins, dest);
}

BOOST_AUTO_TEST_CASE(extra_occupancy_avx2_matches_live_fill)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(16, 0, 0));
	b.set(P(12, 0, 0), kSolid);
	b.set(P(8, 0, 0), kSlab);
	std::vector<WorldPos> sources { P(0, 0, 0), P(16, 0, 0) };
	const Vec3f dest { 8.f, 0.25f, 0.f };
	const auto live_avx = vis_many(b, sources, dest, Simd::Avx2);
	const auto scalar = vis_many(b, sources, dest, Simd::Scalar);
	install_test_occupancy(b);
	const auto extra_avx = vis_many(b, sources, dest, Simd::Avx2);
	BOOST_TEST(extra_avx == live_avx);
	BOOST_TEST(extra_avx == scalar);
}
