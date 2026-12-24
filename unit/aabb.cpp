#include <boost/test/unit_test.hpp>

#include "common.hpp"
#include "find_common.hpp"
#include "fake_blocks.hpp"

BOOST_TEST_DONT_PRINT_LOG_VALUE(cpp::WorldPos)

using cpp::aabb_volume;
using cpp::kMaxWorkingVolume;
using cpp::sort_aabb;
using test::P;

BOOST_AUTO_TEST_CASE(sort_aabb_swaps_each_axis)
{
	auto minp = P(5, 4, 3);
	auto maxp = P(1, 2, 0);
	sort_aabb(minp, maxp);
	BOOST_TEST(minp == P(1, 2, 0));
	BOOST_TEST(maxp == P(5, 4, 3));
}

BOOST_AUTO_TEST_CASE(sort_aabb_keeps_ordered_corners)
{
	auto minp = P(-2, 0, 8);
	auto maxp = P(3, 1, 9);
	sort_aabb(minp, maxp);
	BOOST_TEST(minp == P(-2, 0, 8));
	BOOST_TEST(maxp == P(3, 1, 9));
}

BOOST_AUTO_TEST_CASE(aabb_volume_inclusive)
{
	BOOST_TEST(aabb_volume(P(0, 0, 0), P(0, 0, 0)) == 1);
	BOOST_TEST(aabb_volume(P(0, 0, 0), P(15, 15, 15)) == 4096);
	BOOST_TEST(aabb_volume(P(0, 0, 0), P(1, 0, 0)) == 2);
	BOOST_TEST(aabb_volume(P(-1, -1, -1), P(0, 0, 0)) == 8);
}

BOOST_AUTO_TEST_CASE(aabb_volume_after_sort)
{
	auto minp = P(3, 1, 4);
	auto maxp = P(1, 2, 0);
	sort_aabb(minp, maxp);
	BOOST_TEST(aabb_volume(minp, maxp) == 3 * 2 * 5);
}

BOOST_AUTO_TEST_CASE(aabb_volume_working_cap)
{
	// 531^3 = 149721291; 532^3 = 150568768.
	BOOST_TEST(aabb_volume(P(0, 0, 0), P(530, 530, 530))
		<= kMaxWorkingVolume);
	BOOST_TEST(aabb_volume(P(0, 0, 0), P(531, 531, 531))
		> kMaxWorkingVolume);
}
