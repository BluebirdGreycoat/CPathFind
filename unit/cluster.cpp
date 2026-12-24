#include <boost/test/unit_test.hpp>

#include "cluster.hpp"
#include "floodfill.hpp"

#include <cstdint>
#include <limits>
#include <unordered_set>
#include <vector>

using cpp::ClusterFilter;
using cpp::WorldPos;
using cpp::cluster_centroid;
using cpp::cluster_hits;
using cpp::filter_clusters;
using cpp::floodfill_faces;
using cpp::for_each_face_neighbor;
using cpp::WorldPosHash;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cpp::WorldPos)

namespace {

WorldPos P(int x, int y, int z)
{
	return WorldPos {
		static_cast<cpp::MapInt>(x),
		static_cast<cpp::MapInt>(y),
		static_cast<cpp::MapInt>(z),
	};
}

bool has_pos(const std::vector<WorldPos>& v, WorldPos p)
{
	for (WorldPos q : v) {
		if (q == p) {
			return true;
		}
	}
	return false;
}

} // namespace

BOOST_AUTO_TEST_CASE(singleton)
{
	const auto hits = std::vector<WorldPos> { P(1, 2, 3) };
	const auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 1);
	BOOST_TEST(cs[0].nodes[0] == P(1, 2, 3));
	BOOST_TEST(cs[0].centroid == P(1, 2, 3));
}

BOOST_AUTO_TEST_CASE(face_adjacent_one_cluster)
{
	const auto hits = std::vector<WorldPos> { P(0, 0, 0), P(1, 0, 0) };
	const auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 2);
	BOOST_TEST(has_pos(cs[0].nodes, P(0, 0, 0)));
	BOOST_TEST(has_pos(cs[0].nodes, P(1, 0, 0)));
}

BOOST_AUTO_TEST_CASE(diagonal_two_clusters)
{
	const auto hits = std::vector<WorldPos> { P(0, 0, 0), P(1, 1, 0) };
	const auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 2);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[1].nodes.size(), 1);
}

BOOST_AUTO_TEST_CASE(disjoint_blobs)
{
	const auto hits = std::vector<WorldPos> {
		P(0, 0, 0), P(1, 0, 0),
		P(10, 0, 0), P(11, 0, 0), P(12, 0, 0),
	};
	const auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 2);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 2);
	BOOST_REQUIRE_EQUAL(cs[1].nodes.size(), 3);
}

BOOST_AUTO_TEST_CASE(min_size_drops_singletons)
{
	const auto hits = std::vector<WorldPos> {
		P(0, 0, 0),
		P(5, 0, 0), P(6, 0, 0),
	};
	auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 2);
	filter_clusters(&cs, ClusterFilter { 2 });
	BOOST_REQUIRE_EQUAL(cs.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 2);
}

BOOST_AUTO_TEST_CASE(max_size_drops_large)
{
	const auto hits = std::vector<WorldPos> {
		P(0, 0, 0),
		P(5, 0, 0), P(6, 0, 0),
		P(10, 0, 0), P(11, 0, 0), P(12, 0, 0),
	};
	auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 3);
	filter_clusters(&cs, ClusterFilter { 1, 2 });
	BOOST_REQUIRE_EQUAL(cs.size(), 2);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[1].nodes.size(), 2);
}

BOOST_AUTO_TEST_CASE(min_and_max_keep_middle)
{
	const auto hits = std::vector<WorldPos> {
		P(0, 0, 0),
		P(5, 0, 0), P(6, 0, 0),
		P(10, 0, 0), P(11, 0, 0), P(12, 0, 0),
	};
	auto cs = cluster_hits(hits);
	filter_clusters(&cs, ClusterFilter { 2, 2 });
	BOOST_REQUIRE_EQUAL(cs.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 2);
}

BOOST_AUTO_TEST_CASE(vertical_column)
{
	const auto hits = std::vector<WorldPos> {
		P(0, 0, 0), P(0, 1, 0), P(0, 2, 0),
	};
	const auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 3);
	BOOST_TEST(cs[0].centroid == P(0, 1, 0));
}

BOOST_AUTO_TEST_CASE(face_neighbor_skips_mapint_overflow)
{
	const auto hi = std::numeric_limits<cpp::MapInt>::max();
	const auto lo = std::numeric_limits<cpp::MapInt>::min();
	std::vector<WorldPos> n_hi;
	for_each_face_neighbor(P(hi, 0, 0), [&](WorldPos p) {
		n_hi.push_back(p);
	});
	BOOST_REQUIRE_EQUAL(n_hi.size(), 5);
	for (WorldPos p : n_hi) {
		BOOST_TEST(p.x != lo);
	}
	std::vector<WorldPos> n_lo;
	for_each_face_neighbor(P(lo, 0, 0), [&](WorldPos p) {
		n_lo.push_back(p);
	});
	BOOST_REQUIRE_EQUAL(n_lo.size(), 5);
	for (WorldPos p : n_lo) {
		BOOST_TEST(p.x != hi);
	}
}

BOOST_AUTO_TEST_CASE(square_centroid_is_member)
{
	const auto hits = std::vector<WorldPos> {
		P(0, 0, 0), P(1, 0, 0),
		P(0, 0, 1), P(1, 0, 1),
	};
	const auto cs = cluster_hits(hits);
	BOOST_REQUIRE_EQUAL(cs.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 4);
	BOOST_TEST(has_pos(cs[0].nodes, cs[0].centroid));
}

BOOST_AUTO_TEST_CASE(floodfill_respects_seen)
{
	std::unordered_set<WorldPos, WorldPosHash> members {
		P(0, 0, 0), P(1, 0, 0), P(2, 0, 0),
	};
	std::unordered_set<WorldPos, WorldPosHash> seen;
	std::vector<WorldPos> visited;
	auto is_member = [&](WorldPos p) {
		return members.contains(p);
	};
	floodfill_faces(P(0, 0, 0), is_member, seen, [&](WorldPos p) {
		visited.push_back(p);
	});
	BOOST_REQUIRE_EQUAL(visited.size(), 3);
	visited.clear();
	floodfill_faces(P(1, 0, 0), is_member, seen, [&](WorldPos p) {
		visited.push_back(p);
	});
	BOOST_REQUIRE_EQUAL(visited.size(), 0);
}

BOOST_AUTO_TEST_CASE(empty_hits)
{
	const auto cs = cluster_hits({});
	BOOST_TEST(cs.empty());
	BOOST_TEST((cluster_centroid({}) == WorldPos {}));
}
