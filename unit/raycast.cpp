#include <boost/test/unit_test.hpp>

#include "aabb.hpp"
#include "cid_boxes.hpp"
#include "content_id_list.hpp"
#include "face_rays.hpp"
#include "fake_blocks.hpp"
#include "occupancy_grid.hpp"
#include "raycast.hpp"
#include "raycast_bulk.hpp"
#include "raycast_nested.hpp"

#include <cmath>
#include <cstdint>
#include <cstddef>
#include <utility>
#include <vector>

BOOST_TEST_DONT_PRINT_LOG_VALUE(cpp::WorldPos)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cpp::raycast::RayMarchStatus)

using cpp::Aabb;
using cpp::CidBoxShape;
using cpp::MapNode;
using cpp::NodeBoxKind;
using cpp::ParamType2;
using cpp::Vec3f;
using cpp::WorldPos;
using cpp::node_center;
using cpp::raycast::OccupancyGrid;
using cpp::raycast::VoxelClass;
using cpp::raycast::emit_face_rays;
using cpp::raycast::fold_ray_vis;
using cpp::raycast::for_each_block_on_segment;
using cpp::raycast::kFaceRayOutset;
using cpp::raycast::DdaState;
using cpp::raycast::RayMarch;
using cpp::raycast::RayMarchStatus;
using cpp::raycast::detail::packed_ray_dest;
using cpp::raycast::ray_clear;
using cpp::raycast::ray_clear_grid;
using cpp::raycast::ray_clear_many;
using cpp::raycast::ray_clear_nested;
using cpp::raycast::ray_clear_nested_many;
using cpp::raycast::ray_march;
using cpp::raycast::ray_march_nested;
using cpp::rotate_collision_boxes;
using test::FakeBlocks;
using test::P;

namespace {

constexpr std::uint16_t kAir = 0;
constexpr std::uint16_t kSolid = 1;
constexpr std::uint16_t kSlab = 2;
constexpr std::uint16_t kStair = 3;
constexpr std::uint16_t kGhost = 4;
constexpr std::uint16_t kLiquid = 5;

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

struct TestOverride {
	cpp::ContentIDList open;
	cpp::ContentIDList closed;

	VoxelClass classify(const MapNode& node) const
	{
		if (cpp::contains_cid(open, node.param0)) {
			return VoxelClass::Skip;
		}
		if (cpp::contains_cid(closed, node.param0)) {
			const auto c = TestOcc {}.classify(node);
			return c == VoxelClass::Skip ? VoxelClass::Solid : c;
		}
		return TestOcc {}.classify(node);
	}

	int operator()(WorldPos pos, const MapNode& node, Aabb* out, int cap) const
	{
		if (cpp::contains_cid(open, node.param0)) {
			return 0;
		}
		if (cpp::contains_cid(closed, node.param0)) {
			const int n = TestOcc {}(pos, node, out, cap);
			return n == 0 ? -1 : n;
		}
		return TestOcc {}(pos, node, out, cap);
	}
};

struct TestOccLiquid {
	VoxelClass classify(const MapNode& node) const
	{
		if (node.param0 == kLiquid) {
			return VoxelClass::Solid;
		}
		return TestOcc {}.classify(node);
	}

	int operator()(WorldPos pos, const MapNode& node, Aabb* out, int cap) const
	{
		if (node.param0 == kLiquid) {
			return -1;
		}
		return TestOcc {}(pos, node, out, cap);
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
	Vec3f dest, OccupancyGrid grid = OccupancyGrid::On)
{
	std::vector<char> vis;
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	ray_clear_many(sources, dest, get, TestOcc {}, &vis, grid);
	return vis;
}

std::vector<char> vis_many_orig(FakeBlocks& b,
	const std::vector<Vec3f>& origins, Vec3f dest,
	const std::vector<WorldPos>* skip = nullptr,
	OccupancyGrid grid = OccupancyGrid::On)
{
	std::vector<char> vis;
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	ray_clear_many(origins, dest, get, TestOcc {}, &vis, skip, grid);
	return vis;
}

std::vector<char> vis_nested_many(FakeBlocks& b,
	const std::vector<WorldPos>& sources, Vec3f dest)
{
	std::vector<Vec3f> origins;
	origins.reserve(sources.size());
	for (WorldPos p : sources) {
		origins.push_back(node_center(p.x, p.y, p.z));
	}
	std::vector<char> vis;
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	ray_clear_nested_many(origins, dest, get, TestOcc {}, &vis, &sources);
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

void install_liquid_occupancy(FakeBlocks& b)
{
	for (const auto& [bp, block] : b.blocks) {
		cpp::MapBlockExtra extra;
		cpp::fill_mapblock_extra(*block, TestOcc {}, TestOccLiquid {},
			&extra);
		b.set_extra(bp, std::move(extra));
	}
}

void check_extra_matches_live(FakeBlocks& b,
	const std::vector<WorldPos>& sources, Vec3f dest)
{
	install_test_occupancy(b);
	const auto live = vis_many(b, sources, dest, OccupancyGrid::Off);
	const auto extra = vis_many(b, sources, dest, OccupancyGrid::On);
	BOOST_TEST(extra == live);
}

void check_extra_matches_live_orig(FakeBlocks& b,
	const std::vector<Vec3f>& origins, Vec3f dest,
	const std::vector<WorldPos>* skip = nullptr)
{
	install_test_occupancy(b);
	const auto live = vis_many_orig(b, origins, dest, skip,
		OccupancyGrid::Off);
	const auto extra = vis_many_orig(b, origins, dest, skip,
		OccupancyGrid::On);
	BOOST_TEST(extra == live);
}

void check_nested_matches(FakeBlocks& b, WorldPos src, Vec3f dest)
{
	auto get_blk = [&](cpp::BlockPos bp) { return b.get(bp); };
	const Vec3f orig = node_center(src.x, src.y, src.z);
	const bool live = ray_clear(orig, dest, src, get_blk, TestOcc {});
	install_test_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const bool grid = ray_clear_grid(orig, dest, &src, get, TestOcc {});
	const bool nested = ray_clear_nested(orig, dest, &src, get, TestOcc {});
	BOOST_TEST(grid == live);
	BOOST_TEST(nested == live);
}

void check_nested_matches_orig(FakeBlocks& b, Vec3f orig, Vec3f dest,
	WorldPos skip)
{
	auto get_blk = [&](cpp::BlockPos bp) { return b.get(bp); };
	const bool live = ray_clear(orig, dest, skip, get_blk, TestOcc {});
	install_test_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const bool grid = ray_clear_grid(orig, dest, &skip, get, TestOcc {});
	const bool nested = ray_clear_nested(orig, dest, &skip, get, TestOcc {});
	BOOST_TEST(grid == live);
	BOOST_TEST(nested == live);
}

constexpr float kMarchEps = 1e-4f;

void init_march(DdaState* s, Vec3f orig, Vec3f dir, float max_dist)
{
	const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y
		+ dir.z * dir.z);
	const Vec3f dest {
		orig.x + dir.x / len * max_dist,
		orig.y + dir.y / len * max_dist,
		orig.z + dir.z / len * max_dist,
	};
	cpp::raycast::detail::dda_init(s, orig, dest);
}

RayMarch march_nested(FakeBlocks& b, DdaState* s, float max_dist,
	const WorldPos* skip = nullptr, bool liquids = false)
{
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	std::uint32_t scanned = 0;
	std::uint32_t budget = 1'000'000;
	for (;;) {
		const RayMarch r = liquids
			? ray_march_nested(s, max_dist, get, TestOccLiquid {},
				&scanned, &budget, skip, true)
			: ray_march_nested(s, max_dist, get, TestOcc {},
				&scanned, &budget, skip, false);
		if (r.status != RayMarchStatus::Yield) {
			return r;
		}
		budget = 1'000'000;
	}
}

RayMarch march_nested(FakeBlocks& b, Vec3f orig, Vec3f dir, float max_dist,
	const WorldPos* skip = nullptr, bool liquids = false)
{
	DdaState s;
	init_march(&s, orig, dir, max_dist);
	return march_nested(b, &s, max_dist, skip, liquids);
}

RayMarch march_grid(FakeBlocks& b, Vec3f orig, Vec3f dir, float max_dist,
	const WorldPos* skip = nullptr)
{
	DdaState s;
	init_march(&s, orig, dir, max_dist);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	std::uint32_t scanned = 0;
	std::uint32_t budget = 1'000'000;
	for (;;) {
		const RayMarch r = ray_march(&s, max_dist, get, TestOcc {},
			&scanned, &budget, skip);
		if (r.status != RayMarchStatus::Yield) {
			return r;
		}
		budget = 1'000'000;
	}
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
	check_extra_matches_live(b, sources, Vec3f { 8.f, 0.f, 0.f });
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
	const auto vis = vis_many(b, sources, dest);
	BOOST_REQUIRE_EQUAL(vis.size(), 8);
	BOOST_TEST(vis[0] == 0);
	BOOST_TEST(vis[1] == 0);
	BOOST_TEST(vis[2] == 0);
	BOOST_TEST(vis[3] == 0);
	BOOST_TEST(vis[4] != 0);
	BOOST_TEST(vis[5] != 0);
	BOOST_TEST(vis[6] != 0);
	BOOST_TEST(vis[7] != 0);
	check_extra_matches_live(b, sources, dest);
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
	check_extra_matches_live(b, sources, Vec3f { 8.f, 0.f, 0.f });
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
	check_extra_matches_live(b, sources, Vec3f { 4.f, 0.25f, 0.f });
	check_extra_matches_live(b, sources, Vec3f { 4.f, -0.25f, 0.f });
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
	check_extra_matches_live(b, sources, Vec3f { 20.f, 0.f, 0.f });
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
	check_extra_matches_live(b, sources, Vec3f { 8.f, 0.f, 0.f });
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
		&skip);
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] != 0);
	check_extra_matches_live_orig(b, origins, Vec3f { 3.f, 0.f, 0.f },
		&skip);
}

BOOST_AUTO_TEST_CASE(vec3f_start_skip_off_tests_solid_origin)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(3, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	const std::vector<Vec3f> origins { node_center(0, 0, 0) };
	const auto vis = vis_many_orig(b, origins, Vec3f { 3.f, 0.f, 0.f });
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] == 0);
	check_extra_matches_live_orig(b, origins, Vec3f { 3.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(vec3f_fractional_start_is_not_node_center)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(4, 0, 0));
	const std::vector<Vec3f> origins { Vec3f { 0.2f, 0.f, 0.f } };
	const auto vis = vis_many_orig(b, origins, Vec3f { 4.f, 0.f, 0.f });
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] != 0);
	check_extra_matches_live_orig(b, origins, Vec3f { 4.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(skip_off_front_face_through_source_dies)
{
	FakeBlocks b;
	fill_air(b, P(-4, -1, -1), P(1, 1, 1));
	b.set(P(0, 0, 0), kSolid);
	const std::vector<Vec3f> origins {
		Vec3f { 0.5f + kFaceRayOutset, 0.f, 0.f },
	};
	const auto vis = vis_many_orig(b, origins, Vec3f { -3.f, 0.f, 0.f });
	BOOST_REQUIRE_EQUAL(vis.size(), 1);
	BOOST_TEST(vis[0] == 0);
	check_extra_matches_live_orig(b, origins, Vec3f { -3.f, 0.f, 0.f });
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

	const auto vis = vis_many_orig(b, origins, dest);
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
	check_extra_matches_live_orig(b, origins, dest);
}

BOOST_AUTO_TEST_CASE(extra_occupancy_matches_live_occ)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(16, 0, 0));
	b.set(P(12, 0, 0), kSolid);
	b.set(P(8, 0, 0), kSlab);
	std::vector<WorldPos> sources { P(0, 0, 0), P(16, 0, 0) };
	const Vec3f dest { 8.f, 0.25f, 0.f };
	install_test_occupancy(b);
	const auto live = vis_many(b, sources, dest, OccupancyGrid::Off);
	const auto extra = vis_many(b, sources, dest, OccupancyGrid::On);
	BOOST_TEST(extra == live);
}

BOOST_AUTO_TEST_CASE(nested_many_matches_extra_occupancy)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(16, 0, 0));
	b.set(P(12, 0, 0), kSolid);
	b.set(P(8, 0, 0), kSlab);
	std::vector<WorldPos> sources { P(0, 0, 0), P(16, 0, 0) };
	const Vec3f dest { 8.f, 0.25f, 0.f };
	install_test_occupancy(b);
	BOOST_TEST(vis_nested_many(b, sources, dest)
		== vis_many(b, sources, dest, OccupancyGrid::On));
}

BOOST_AUTO_TEST_CASE(nested_many_extra_null_matches_live)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(16, 0, 0));
	b.set(P(12, 0, 0), kSolid);
	b.set(P(8, 0, 0), kSlab);
	std::vector<WorldPos> sources { P(0, 0, 0), P(16, 0, 0) };
	const Vec3f dest { 8.f, 0.25f, 0.f };
	BOOST_TEST(vis_nested_many(b, sources, dest)
		== vis_many(b, sources, dest, OccupancyGrid::Off));
}

BOOST_AUTO_TEST_CASE(nested_matches_live_air_and_solid)
{
	FakeBlocks b;
	fill_air(b, P(-2, 0, 0), P(5, 0, 0));
	check_nested_matches(b, P(0, 0, 0), Vec3f { 5.f, 0.f, 0.f });
	b.set(P(2, 0, 0), kSolid);
	check_nested_matches(b, P(0, 0, 0), Vec3f { 5.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(nested_matches_live_slab_and_stair)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, -1), P(4, 0, 0));
	b.set(P(2, 0, 0), kSlab);
	check_nested_matches_orig(b, Vec3f { 0.f, 0.25f, 0.f },
		Vec3f { 4.f, 0.25f, 0.f }, P(0, 0, 0));
	check_nested_matches_orig(b, Vec3f { 0.f, -0.25f, 0.f },
		Vec3f { 4.f, -0.25f, 0.f }, P(0, 0, 0));
	b.set(P(2, 0, 0), kStair, 0);
	check_nested_matches_orig(b, Vec3f { 0.f, 0.25f, -0.25f },
		Vec3f { 4.f, 0.25f, -0.25f }, P(0, 0, 0));
}

BOOST_AUTO_TEST_CASE(nested_matches_live_skip_start)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(3, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	check_nested_matches(b, P(0, 0, 0), Vec3f { 3.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(nested_missing_block_occludes)
{
	FakeBlocks b;
	b.set(P(0, 0, 0), kAir);
	install_test_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const Vec3f orig = node_center(0, 0, 0);
	const WorldPos skip = P(0, 0, 0);
	BOOST_TEST(!ray_clear_nested(orig, Vec3f { 20.f, 0.f, 0.f }, &skip, get,
		TestOcc {}));
	BOOST_TEST(!ray_clear_grid(orig, Vec3f { 20.f, 0.f, 0.f }, &skip, get,
		TestOcc {}));
}

BOOST_AUTO_TEST_CASE(nested_mixed_2cube_air_corridor_is_clear)
{
	FakeBlocks b;
	fill_air(b, P(-2, -1, -1), P(4, 2, 2));
	for (int z = 0; z <= 1; ++z) {
		for (int y = 0; y <= 1; ++y) {
			for (int x = 0; x <= 1; ++x) {
				if (y == 0 && z == 0) {
					continue;
				}
				b.set(P(x, y, z), kSolid);
			}
		}
	}
	check_nested_matches(b, P(-2, 0, 0), Vec3f { 3.f, 0.f, 0.f });
	install_test_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const WorldPos src = P(-2, 0, 0);
	BOOST_TEST(ray_clear_nested(node_center(-2, 0, 0), Vec3f { 3.f, 0.f, 0.f },
		&src, get, TestOcc {}));
}

BOOST_AUTO_TEST_CASE(nested_closed_4cube_occludes)
{
	FakeBlocks b;
	fill_air(b, P(-2, 0, 0), P(8, 3, 3));
	for (int z = 0; z <= 3; ++z) {
		for (int y = 0; y <= 3; ++y) {
			for (int x = 0; x <= 3; ++x) {
				b.set(P(x, y, z), kSolid);
			}
		}
	}
	check_nested_matches(b, P(-2, 0, 0), Vec3f { 8.f, 0.f, 0.f });
	install_test_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const WorldPos src = P(-2, 0, 0);
	BOOST_TEST(!ray_clear_nested(node_center(-2, 0, 0),
		Vec3f { 8.f, 0.f, 0.f }, &src, get, TestOcc {}));
}

BOOST_AUTO_TEST_CASE(nested_skip_in_closed_then_occludes)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(8, 3, 3));
	for (int z = 0; z <= 3; ++z) {
		for (int y = 0; y <= 3; ++y) {
			for (int x = 0; x <= 3; ++x) {
				b.set(P(x, y, z), kSolid);
			}
		}
	}
	check_nested_matches(b, P(0, 0, 0), Vec3f { 8.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(nested_negative_axis_closed_occludes)
{
	FakeBlocks b;
	fill_air(b, P(-4, 0, 0), P(8, 3, 3));
	for (int z = 0; z <= 3; ++z) {
		for (int y = 0; y <= 3; ++y) {
			for (int x = 0; x <= 3; ++x) {
				b.set(P(x, y, z), kSolid);
			}
		}
	}
	check_nested_matches(b, P(8, 0, 0), Vec3f { -4.f, 0.f, 0.f });
	install_test_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const WorldPos src = P(8, 0, 0);
	BOOST_TEST(!ray_clear_nested(node_center(8, 0, 0),
		Vec3f { -4.f, 0.f, 0.f }, &src, get, TestOcc {}));
}

BOOST_AUTO_TEST_CASE(nested_negative_axis_mixed_corridor_is_clear)
{
	FakeBlocks b;
	fill_air(b, P(-2, -1, -1), P(4, 2, 2));
	for (int z = 0; z <= 1; ++z) {
		for (int y = 0; y <= 1; ++y) {
			for (int x = 0; x <= 1; ++x) {
				if (y == 0 && z == 0) {
					continue;
				}
				b.set(P(x, y, z), kSolid);
			}
		}
	}
	check_nested_matches(b, P(4, 0, 0), Vec3f { -2.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(nested_open_8cube_is_clear)
{
	FakeBlocks b;
	fill_air(b, P(-2, 0, 0), P(16, 0, 0));
	for (int z = 0; z <= 15; ++z) {
		for (int y = 0; y <= 15; ++y) {
			for (int x = 8; x <= 15; ++x) {
				b.set(P(x, y, z), kSolid);
			}
		}
	}
	check_nested_matches(b, P(-2, 0, 0), Vec3f { 7.f, 0.f, 0.f });
	check_nested_matches(b, P(-2, 0, 0), Vec3f { 16.f, 0.f, 0.f });
}

BOOST_AUTO_TEST_CASE(nested_extra_null_matches_live)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	auto get_blk = [&](cpp::BlockPos bp) { return b.get(bp); };
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const WorldPos src = P(0, 0, 0);
	const Vec3f orig = node_center(0, 0, 0);
	const Vec3f dest { 5.f, 0.f, 0.f };
	const bool live = ray_clear(orig, dest, src, get_blk, TestOcc {});
	BOOST_TEST(!live);
	BOOST_TEST(ray_clear_nested(orig, dest, &src, get, TestOcc {}) == live);
	BOOST_TEST(ray_clear_grid(orig, dest, &src, get, TestOcc {}) == live);
}

// Crossing a 4-cell +Y face when x sits on a node +0.5 plane: voxel_axis
// of the exact face would jump to x+1 still inside the 4-cell. That
// neighbor may be solid while node DDA stays in x. skip_open keeps the
// node DDA sequence so nested matches.
BOOST_AUTO_TEST_CASE(nested_enter_nudge_plus_face_stays_on_path)
{
	FakeBlocks b;
	fill_air(b, P(40, 20, 60), P(80, 46, 65));
	b.set(P(58, 36, 63), kSolid);
	const Vec3f orig { 80.f, 22.f, 65.f };
	const Vec3f dest { 40.f, 46.f, 62.f };
	check_nested_matches_orig(b, orig, dest, P(80, 22, 65));
}

BOOST_AUTO_TEST_CASE(march_air_is_miss)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(8, 0, 0));
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 5.f);
	BOOST_TEST(r.status == RayMarchStatus::Miss);
	BOOST_TEST(r.t < 0.f);
}

BOOST_AUTO_TEST_CASE(march_solid_cube_hit_t)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 10.f);
	BOOST_TEST(r.status == RayMarchStatus::Hit);
	BOOST_TEST(std::abs(r.t - 1.5f) < kMarchEps);
}

BOOST_AUTO_TEST_CASE(march_start_inside_solid_is_zero)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f);
	BOOST_TEST(r.status == RayMarchStatus::Hit);
	BOOST_TEST(std::abs(r.t) < kMarchEps);
	BOOST_TEST(r.cid == static_cast<std::int32_t>(kSolid));
}

BOOST_AUTO_TEST_CASE(march_skip_start_inside_solid_hits_next)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	b.set(P(2, 0, 0), kSolid);
	install_test_occupancy(b);
	const WorldPos skip = P(0, 0, 0);
	const RayMarch nested = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f, &skip);
	const RayMarch grid = march_grid(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f, &skip);
	BOOST_TEST(nested.status == RayMarchStatus::Hit);
	BOOST_TEST(grid.status == RayMarchStatus::Hit);
	BOOST_TEST(std::abs(nested.t - 1.5f) < kMarchEps);
	BOOST_TEST(std::abs(grid.t - 1.5f) < kMarchEps);
}

BOOST_AUTO_TEST_CASE(march_skip_start_inside_solid_is_miss)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	const WorldPos skip = P(0, 0, 0);
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f, &skip);
	BOOST_TEST(r.status == RayMarchStatus::Miss);
	BOOST_TEST(r.t < 0.f);
}

BOOST_AUTO_TEST_CASE(march_skip_start_still_hits_later_solid)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	const WorldPos skip = P(0, 0, 0);
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 10.f, &skip);
	BOOST_TEST(r.status == RayMarchStatus::Hit);
	BOOST_TEST(std::abs(r.t - 1.5f) < kMarchEps);
}

BOOST_AUTO_TEST_CASE(march_hit_reports_node_cid)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	install_test_occupancy(b);
	const RayMarch nested = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 10.f);
	const RayMarch grid = march_grid(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 10.f);
	BOOST_TEST(nested.status == RayMarchStatus::Hit);
	BOOST_TEST(grid.status == RayMarchStatus::Hit);
	BOOST_TEST(nested.cid == static_cast<std::int32_t>(kSolid));
	BOOST_TEST(grid.cid == static_cast<std::int32_t>(kSolid));
}

BOOST_AUTO_TEST_CASE(march_miss_cid_is_sentinel)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f);
	BOOST_TEST(r.status == RayMarchStatus::Miss);
	BOOST_TEST(r.cid == -1);
}

BOOST_AUTO_TEST_CASE(march_skip_start_hit_cid_is_later_voxel)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(0, 0, 0), kSolid);
	b.set(P(2, 0, 0), kSlab);
	const WorldPos skip = P(0, 0, 0);
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f, &skip);
	BOOST_TEST(r.status == RayMarchStatus::Hit);
	BOOST_TEST(r.cid == static_cast<std::int32_t>(kSlab));
}

BOOST_AUTO_TEST_CASE(nested_liquid_open_skip_when_walkable)
{
	FakeBlocks b;
	// dest is west of the 8-cube; fill its mapblock so a miss is occupancy,
	// not nested_missing_block_occludes.
	fill_air(b, P(-2, 0, 0), P(15, 0, 0));
	for (int lz = 0; lz < 8; ++lz) {
		for (int ly = 0; ly < 8; ++ly) {
			for (int lx = 0; lx < 8; ++lx) {
				b.set(P(lx, ly, lz), kLiquid);
			}
		}
	}
	install_liquid_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	const Vec3f orig { 9.f, 0.f, 0.f };
	const Vec3f dest { -1.f, 0.f, 0.f };
	BOOST_TEST(ray_clear_nested(orig, dest, nullptr, get, TestOcc {},
		false));
	BOOST_TEST(!ray_clear_nested(orig, dest, nullptr, get, TestOccLiquid {},
		true));
}

BOOST_AUTO_TEST_CASE(march_liquid_hits_surface)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kLiquid);
	install_liquid_occupancy(b);
	const RayMarch off = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 10.f, nullptr, false);
	BOOST_TEST(off.status == RayMarchStatus::Miss);
	const RayMarch on = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 10.f, nullptr, true);
	BOOST_TEST(on.status == RayMarchStatus::Hit);
	BOOST_TEST(std::abs(on.t - 1.5f) < kMarchEps);
	BOOST_TEST(on.cid == static_cast<std::int32_t>(kLiquid));
}

BOOST_AUTO_TEST_CASE(nested_los_through_liquid_stays_clear)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kLiquid);
	install_liquid_occupancy(b);
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	BOOST_TEST(ray_clear_nested(Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 5.f, 0.f, 0.f }, nullptr, get, TestOcc {}, false));
}

BOOST_AUTO_TEST_CASE(march_slab_hit_and_miss)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, -1), P(4, 0, 0));
	b.set(P(2, 0, 0), kSlab);
	const RayMarch hit = march_nested(b, Vec3f { 0.f, -0.25f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f);
	BOOST_TEST(hit.status == RayMarchStatus::Hit);
	BOOST_TEST(hit.t >= 0.f);
	const RayMarch miss = march_nested(b, Vec3f { 0.f, 0.25f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 8.f);
	BOOST_TEST(miss.status == RayMarchStatus::Miss);
	BOOST_TEST(miss.t < 0.f);
}

BOOST_AUTO_TEST_CASE(march_max_range_miss)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(16, 0, 0));
	b.set(P(8, 0, 0), kSolid);
	const RayMarch r = march_nested(b, Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 1.f, 0.f, 0.f }, 4.f);
	BOOST_TEST(r.status == RayMarchStatus::Miss);
	BOOST_TEST(r.t < 0.f);
}

BOOST_AUTO_TEST_CASE(march_missing_block_is_need)
{
	FakeBlocks b;
	b.set(P(0, 0, 0), kAir);
	DdaState s;
	const float max_dist = 20.f;
	init_march(&s, Vec3f { 0.f, 0.f, 0.f }, Vec3f { 1.f, 0.f, 0.f },
		max_dist);
	const RayMarch need = march_nested(b, &s, max_dist);
	BOOST_TEST(need.status == RayMarchStatus::NeedBlock);
	BOOST_TEST(need.need.x == 1);
	fill_air(b, P(16, 0, 0), P(31, 0, 0));
	const RayMarch done = march_nested(b, &s, max_dist);
	BOOST_TEST(done.status == RayMarchStatus::Miss);
	BOOST_TEST(done.t < 0.f);
}

BOOST_AUTO_TEST_CASE(march_nested_open_matches_grid_t)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(31, 0, 0));
	b.set(P(20, 0, 0), kSolid);
	install_test_occupancy(b);
	const Vec3f orig { 0.f, 0.f, 0.f };
	const Vec3f dir { 1.f, 0.f, 0.f };
	const float max_dist = 40.f;
	const RayMarch nested = march_nested(b, orig, dir, max_dist);
	const RayMarch grid = march_grid(b, orig, dir, max_dist);
	BOOST_TEST(nested.status == RayMarchStatus::Hit);
	BOOST_TEST(grid.status == RayMarchStatus::Hit);
	BOOST_TEST(std::abs(nested.t - grid.t) < kMarchEps);
	BOOST_TEST(std::abs(nested.t - 19.5f) < kMarchEps);
}

BOOST_AUTO_TEST_CASE(packed_ray_dest_endpoint_equals_packed)
{
	Vec3f dest {};
	float md = 0.f;
	const Vec3f orig { 1.f, 2.f, 3.f };
	const Vec3f end { 4.f, 6.f, 3.f };
	BOOST_TEST(packed_ray_dest(orig, end, true, 99.f, &dest, &md));
	BOOST_TEST(dest.x == end.x);
	BOOST_TEST(dest.y == end.y);
	BOOST_TEST(dest.z == end.z);
	BOOST_TEST(std::abs(md - 5.f) < kMarchEps);
}

BOOST_AUTO_TEST_CASE(packed_ray_dest_coincident_points_fail)
{
	Vec3f dest {};
	float md = 0.f;
	const Vec3f orig { 1.f, 2.f, 3.f };
	BOOST_TEST(!packed_ray_dest(orig, orig, true, 8.f, &dest, &md));
}

BOOST_AUTO_TEST_CASE(packed_ray_dest_direction_scales_by_max)
{
	Vec3f dest {};
	float md = 0.f;
	BOOST_TEST(packed_ray_dest(Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 3.f, 0.f, 4.f }, false, 10.f, &dest, &md));
	BOOST_TEST(std::abs(dest.x - 6.f) < kMarchEps);
	BOOST_TEST(std::abs(dest.y) < kMarchEps);
	BOOST_TEST(std::abs(dest.z - 8.f) < kMarchEps);
	BOOST_TEST(md == 10.f);
}

BOOST_AUTO_TEST_CASE(contains_cid_compact_and_dense)
{
	const cpp::ContentIDList empty {};
	BOOST_TEST(!cpp::contains_cid(empty, 1));
	BOOST_TEST(!cpp::has_cids(empty));
	const auto compact = test::compact_wanted({ 1, 2, 5 });
	BOOST_TEST(cpp::contains_cid(compact, 1));
	BOOST_TEST(cpp::contains_cid(compact, 5));
	BOOST_TEST(!cpp::contains_cid(compact, 3));
	BOOST_TEST(cpp::has_cids(compact));
	const auto dense = test::dense_wanted({ 1, 40000 });
	BOOST_TEST(cpp::contains_cid(dense, 1));
	BOOST_TEST(cpp::contains_cid(dense, 40000));
	BOOST_TEST(!cpp::contains_cid(dense, 2));
	BOOST_TEST(cpp::has_cids(dense));
}

BOOST_AUTO_TEST_CASE(override_open_needs_extra_null)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	install_test_occupancy(b);
	TestOverride occ;
	occ.open = test::compact_wanted({ kSolid });
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	auto get_null = [&](cpp::BlockPos bp) {
		auto s = b.snap(bp);
		s.extra = nullptr;
		return s;
	};
	const Vec3f orig { 0.f, 0.f, 0.f };
	const Vec3f dest { 5.f, 0.f, 0.f };
	BOOST_TEST(!ray_clear_nested(orig, dest, nullptr, get, occ, false));
	BOOST_TEST(ray_clear_nested(orig, dest, nullptr, get_null, occ, false));
}

BOOST_AUTO_TEST_CASE(override_closed_needs_extra_null)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kGhost);
	install_test_occupancy(b);
	TestOverride occ;
	occ.closed = test::compact_wanted({ kGhost });
	auto get = [&](cpp::BlockPos bp) { return b.snap(bp); };
	auto get_null = [&](cpp::BlockPos bp) {
		auto s = b.snap(bp);
		s.extra = nullptr;
		return s;
	};
	const Vec3f orig { 0.f, 0.f, 0.f };
	const Vec3f dest { 5.f, 0.f, 0.f };
	BOOST_TEST(ray_clear_nested(orig, dest, nullptr, get, occ, false));
	BOOST_TEST(!ray_clear_nested(orig, dest, nullptr, get_null, occ, false));
}

BOOST_AUTO_TEST_CASE(override_open_wins_over_closed)
{
	FakeBlocks b;
	fill_air(b, P(0, 0, 0), P(5, 0, 0));
	b.set(P(2, 0, 0), kSolid);
	TestOverride occ;
	occ.open = test::compact_wanted({ kSolid });
	occ.closed = test::compact_wanted({ kSolid });
	auto get_null = [&](cpp::BlockPos bp) {
		auto s = b.snap(bp);
		s.extra = nullptr;
		return s;
	};
	BOOST_TEST(ray_clear_nested(Vec3f { 0.f, 0.f, 0.f },
		Vec3f { 5.f, 0.f, 0.f }, nullptr, get_null, occ, false));
}
