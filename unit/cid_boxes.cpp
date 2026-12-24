#include <boost/test/unit_test.hpp>

#include "aabb.hpp"
#include "cid_boxes.hpp"

#include <cmath>

using cpp::Aabb;
using cpp::CidBoxIntern;
using cpp::CidBoxShape;
using cpp::NodeBoxKind;
using cpp::ParamType2;
using cpp::Vec3f;
using cpp::aabb_intersect_segment;
using cpp::kFullNodeBox;
using cpp::rotate_collision_boxes;

namespace {

Aabb box6(float x1, float y1, float z1, float x2, float y2, float z2)
{
	return cpp::aabb_repaired(Aabb {
		Vec3f { x1, y1, z1 },
		Vec3f { x2, y2, z2 },
	});
}

bool near_eq(float a, float b)
{
	return std::fabs(a - b) < 1e-5f;
}

bool aabb_near(const Aabb& a, const Aabb& b)
{
	return near_eq(a.min.x, b.min.x) && near_eq(a.min.y, b.min.y)
		&& near_eq(a.min.z, b.min.z) && near_eq(a.max.x, b.max.x)
		&& near_eq(a.max.y, b.max.y) && near_eq(a.max.z, b.max.z);
}

} // namespace

BOOST_AUTO_TEST_CASE(intern_regular_is_zero)
{
	CidBoxIntern intern;
	CidBoxShape s;
	s.type = NodeBoxKind::Regular;
	BOOST_TEST(intern.intern(s) == 0);
}

BOOST_AUTO_TEST_CASE(intern_full_cube_fixed_is_zero)
{
	CidBoxIntern intern;
	CidBoxShape s;
	s.type = NodeBoxKind::Fixed;
	s.boxes.push_back(kFullNodeBox);
	BOOST_TEST(intern.intern(s) == 0);
}

BOOST_AUTO_TEST_CASE(intern_dedups_identical_slabs)
{
	CidBoxIntern intern;
	CidBoxShape slab;
	slab.type = NodeBoxKind::Fixed;
	slab.boxes.push_back(box6(-0.5f, -0.5f, -0.5f, 0.5f, 0.f, 0.5f));
	const auto a = intern.intern(slab);
	const auto b = intern.intern(slab);
	BOOST_TEST(a != 0);
	BOOST_TEST(a == b);
	CidBoxShape stair;
	stair.type = NodeBoxKind::Fixed;
	stair.boxes.push_back(box6(-0.5f, -0.5f, -0.5f, 0.5f, 0.f, 0.5f));
	stair.boxes.push_back(box6(-0.5f, 0.f, 0.f, 0.5f, 0.5f, 0.5f));
	const auto c = intern.intern(stair);
	BOOST_TEST(c != a);
}

BOOST_AUTO_TEST_CASE(facedir_yaw_rotates_stair_boxes)
{
	CidBoxShape stair;
	stair.type = NodeBoxKind::Fixed;
	stair.boxes.push_back(box6(-0.5f, -0.5f, -0.5f, 0.5f, 0.f, 0.5f));
	stair.boxes.push_back(box6(-0.5f, 0.f, 0.f, 0.5f, 0.5f, 0.5f));

	Aabb out0[4];
	const int n0 = rotate_collision_boxes(stair, ParamType2::Facedir, 0,
		out0, 4);
	BOOST_TEST(n0 == 2);
	BOOST_TEST(aabb_near(out0[0], stair.boxes[0]));
	BOOST_TEST(aabb_near(out0[1], stair.boxes[1]));

	Aabb out1[4];
	const int n1 = rotate_collision_boxes(stair, ParamType2::Facedir, 1,
		out1, 4);
	BOOST_TEST(n1 == 2);
	// facedir 1: rotateXZBy(-90): (x,z) -> (z, -x)
	BOOST_TEST(aabb_near(out1[0], box6(-0.5f, -0.5f, -0.5f, 0.5f, 0.f, 0.5f)));
	BOOST_TEST(aabb_near(out1[1], box6(0.f, 0.f, -0.5f, 0.5f, 0.5f, 0.5f)));
}

BOOST_AUTO_TEST_CASE(leveled_sets_max_y_from_param2)
{
	CidBoxShape snow;
	snow.type = NodeBoxKind::Leveled;
	snow.leveled = 64;
	snow.boxes.push_back(kFullNodeBox);
	Aabb out[2];
	const int n = rotate_collision_boxes(snow, ParamType2::Leveled, 32,
		out, 2);
	BOOST_TEST(n == 1);
	BOOST_TEST(near_eq(out[0].min.y, -0.5f));
	BOOST_TEST(near_eq(out[0].max.y, -0.5f + 32.f / 64.f));
}

BOOST_AUTO_TEST_CASE(aabb_segment_hits_slab_not_empty_half)
{
	const Aabb slab = box6(-0.5f, -0.5f, -0.5f, 0.5f, 0.f, 0.5f);
	const Aabb world = cpp::aabb_translated(slab, Vec3f { 0.f, 0.f, 0.f });
	BOOST_TEST(aabb_intersect_segment(
		Vec3f { 0.f, -1.f, 0.f }, Vec3f { 0.f, 1.f, 0.f }, world));
	BOOST_TEST(!aabb_intersect_segment(
		Vec3f { 0.f, 0.25f, -1.f }, Vec3f { 0.f, 0.25f, 1.f }, world));
}
