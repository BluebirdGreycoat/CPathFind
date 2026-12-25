#include <boost/test/unit_test.hpp>

#include "cluster.hpp"
#include "common.hpp"
#include "fake_blocks.hpp"
#include "find_common.hpp"
#include "mapblock_extra.hpp"
#include "metrics_recorder.hpp"
#include "neighbor_predicates.hpp"

#include <cstdint>
#include <limits>
#include <vector>

BOOST_TEST_DONT_PRINT_LOG_VALUE(cpp::WorldPos)

using cpp::ContentIDList;
using cpp::FindHit;
using cpp::MetricsRecorder;
using cpp::WorldPos;
using cpp::cluster_hits;
using cpp::kContentAir;
using cpp::neighbor_predicates::Adjacent;
using cpp::neighbor_predicates::AlwaysHit;
using cpp::neighbor_predicates::UnderAir;
using cpp::scan_area;
using test::FakeBlocks;
using test::P;
using test::compact_wanted;
using test::dense_wanted;

namespace {

constexpr std::uint16_t kStone = 1;
constexpr std::uint16_t kDirt = 2;

struct Scan {
	FakeBlocks blocks;
	ContentIDList wanted;
	MetricsRecorder metrics;
	std::vector<FindHit> hits;
	bool counts_only = false;

	template<typename Pred>
	void run(WorldPos minp, WorldPos maxp, Pred pred)
	{
		auto get = [this](cpp::BlockPos bp) {
			return blocks.snap(bp);
		};
		auto on_hit = [this](std::uint16_t cid, WorldPos pos) {
			hits.push_back(FindHit { cid, pos });
		};
		scan_area(get, minp, maxp, wanted, metrics, counts_only, pred,
			on_hit);
	}
};

bool has_hit(const std::vector<FindHit>& hits, WorldPos p)
{
	for (const auto& h : hits) {
		if (h.pos == p) {
			return true;
		}
	}
	return false;
}

} // namespace

BOOST_AUTO_TEST_CASE(one_wanted_voxel)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 4096);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_TEST(s.metrics.skipped() == 0);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].cid == kStone);
	BOOST_TEST(s.hits[0].pos == P(3, 4, 5));
}

BOOST_AUTO_TEST_CASE(missing_block_scanned_zero)
{
	Scan s;
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 0);
	BOOST_TEST(s.metrics.matches() == 0);
	BOOST_TEST(s.metrics.skipped() == 0);
	BOOST_TEST(s.hits.empty());
}

BOOST_AUTO_TEST_CASE(aabb_clip_across_two_blocks)
{
	Scan s;
	s.blocks.set(P(15, 0, 0), kStone);
	s.blocks.set(P(16, 0, 0), kStone);
	s.wanted = compact_wanted({ kStone });
	s.run(P(15, 0, 0), P(16, 0, 0), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 2);
	BOOST_TEST(s.metrics.matches() == 2);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 2);
	BOOST_TEST(has_hit(s.hits, P(15, 0, 0)));
	BOOST_TEST(has_hit(s.hits, P(16, 0, 0)));
}

BOOST_AUTO_TEST_CASE(counts_only_skips_on_hit)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	s.wanted = compact_wanted({ kStone });
	s.counts_only = true;
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 4096);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_TEST(s.hits.empty());
	BOOST_TEST(s.wanted.list_counts[0] == 1);
}

BOOST_AUTO_TEST_CASE(dense_wanted_without_promote)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	s.wanted = dense_wanted({ kStone });
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.wanted.compact() == false);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].pos == P(3, 4, 5));
	BOOST_TEST(s.wanted.counts[kStone] == 1);
}

BOOST_AUTO_TEST_CASE(under_air_same_block)
{
	Scan s;
	s.blocks.set(P(0, 0, 0), kStone);
	s.blocks.set(P(0, 1, 0), kContentAir);
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(0, 0, 0), UnderAir {});
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].pos == P(0, 0, 0));
}

BOOST_AUTO_TEST_CASE(under_air_next_block)
{
	Scan s;
	s.blocks.set(P(0, 15, 0), kStone);
	s.blocks.set(P(0, 16, 0), kContentAir);
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 15, 0), P(0, 15, 0), UnderAir {});
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].pos == P(0, 15, 0));
}

BOOST_AUTO_TEST_CASE(under_air_missing_above_is_not_air)
{
	Scan s;
	s.blocks.set(P(0, 15, 0), kStone);
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 15, 0), P(0, 15, 0), UnderAir {});
	BOOST_TEST(s.metrics.scanned() == 1);
	BOOST_TEST(s.metrics.matches() == 0);
	BOOST_TEST(s.hits.empty());
}

BOOST_AUTO_TEST_CASE(under_air_mapint_max_y_is_not_air)
{
	const auto hi = std::numeric_limits<cpp::MapInt>::max();
	Scan s;
	s.blocks.set(P(0, hi, 0), kStone);
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, hi, 0), P(0, hi, 0), UnderAir {});
	BOOST_TEST(s.metrics.scanned() == 1);
	BOOST_TEST(s.metrics.matches() == 0);
	BOOST_TEST(s.hits.empty());
}

BOOST_AUTO_TEST_CASE(under_air_wanted_air_still_matches)
{
	Scan s;
	s.blocks.set(P(0, 0, 0), kContentAir);
	s.blocks.set(P(0, 1, 0), kContentAir);
	s.wanted = compact_wanted({ kContentAir });
	s.run(P(0, 0, 0), P(0, 0, 0), UnderAir {});
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].cid == kContentAir);
}

BOOST_AUTO_TEST_CASE(adjacent_cardinal_hits)
{
	Scan s;
	s.blocks.set(P(5, 5, 5), kStone);
	s.blocks.set(P(6, 5, 5), kDirt);
	s.wanted = compact_wanted({ kStone });
	auto nearby = compact_wanted({ kDirt });
	s.run(P(5, 5, 5), P(6, 5, 5), Adjacent<true> { &nearby });
	BOOST_TEST(s.metrics.scanned() == 2);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].pos == P(5, 5, 5));
}

BOOST_AUTO_TEST_CASE(adjacent_diagonal_does_not_hit)
{
	Scan s;
	s.blocks.set(P(5, 5, 5), kStone);
	s.blocks.set(P(6, 6, 5), kDirt);
	s.wanted = compact_wanted({ kStone });
	auto nearby = compact_wanted({ kDirt });
	s.run(P(5, 5, 5), P(5, 5, 5), Adjacent<true> { &nearby });
	BOOST_TEST(s.metrics.scanned() == 1);
	BOOST_TEST(s.metrics.matches() == 0);
	BOOST_TEST(s.hits.empty());
}

BOOST_AUTO_TEST_CASE(adjacent_neighbor_outside_aabb)
{
	Scan s;
	s.blocks.set(P(5, 5, 5), kStone);
	s.blocks.set(P(6, 5, 5), kDirt);
	s.wanted = compact_wanted({ kStone });
	auto nearby = compact_wanted({ kDirt });
	s.run(P(5, 5, 5), P(5, 5, 5), Adjacent<true> { &nearby });
	BOOST_TEST(s.metrics.matches() == 1);
}

BOOST_AUTO_TEST_CASE(adjacent_missing_neighbor_is_not_a_match)
{
	Scan s;
	s.blocks.set(P(15, 5, 5), kStone);
	s.wanted = compact_wanted({ kStone });
	auto nearby = compact_wanted({ kDirt });
	s.run(P(15, 5, 5), P(15, 5, 5), Adjacent<true> { &nearby });
	BOOST_TEST(s.metrics.scanned() == 1);
	BOOST_TEST(s.metrics.matches() == 0);
	BOOST_TEST(s.hits.empty());
}

BOOST_AUTO_TEST_CASE(adjacent_dense_nearby)
{
	Scan s;
	s.blocks.set(P(5, 5, 5), kStone);
	s.blocks.set(P(5, 6, 5), kDirt);
	s.wanted = compact_wanted({ kStone });
	auto nearby = dense_wanted({ kDirt });
	s.run(P(5, 5, 5), P(5, 5, 5), Adjacent<false> { &nearby });
	BOOST_TEST(s.metrics.matches() == 1);
}

BOOST_AUTO_TEST_CASE(scan_hits_one_cluster)
{
	Scan s;
	s.blocks.set(P(0, 0, 0), kStone);
	s.blocks.set(P(1, 0, 0), kStone);
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(1, 0, 0), AlwaysHit {});
	BOOST_REQUIRE_EQUAL(s.hits.size(), 2);
	std::vector<WorldPos> pos;
	for (const auto& h : s.hits) {
		pos.push_back(h.pos);
	}
	const auto cs = cluster_hits(pos);
	BOOST_REQUIRE_EQUAL(cs.size(), 1);
	BOOST_REQUIRE_EQUAL(cs[0].nodes.size(), 2);
}

BOOST_AUTO_TEST_CASE(extra_miss_skips_block)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	cpp::MapBlockExtra extra;
	extra.cids.push_back(kDirt);
	s.blocks.set_extra(cpp::world_to_block(P(3, 4, 5)), std::move(extra));
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 0);
	BOOST_TEST(s.metrics.matches() == 0);
	BOOST_TEST(s.metrics.skipped() == 1);
	BOOST_TEST(s.hits.empty());
}

BOOST_AUTO_TEST_CASE(extra_skip_counts_one_of_two_blocks)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	s.blocks.set(P(19, 4, 5), kStone);
	cpp::MapBlockExtra miss;
	miss.cids.push_back(kDirt);
	s.blocks.set_extra(cpp::world_to_block(P(3, 4, 5)), std::move(miss));
	cpp::MapBlockExtra hit;
	hit.cids.push_back(kStone);
	s.blocks.set_extra(cpp::world_to_block(P(19, 4, 5)), std::move(hit));
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(31, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 4096);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_TEST(s.metrics.skipped() == 1);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].pos == P(19, 4, 5));
}

BOOST_AUTO_TEST_CASE(empty_extra_does_not_skip)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	s.blocks.set_extra(cpp::world_to_block(P(3, 4, 5)), cpp::MapBlockExtra {});
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 4096);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_TEST(s.metrics.skipped() == 0);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].pos == P(3, 4, 5));
}

BOOST_AUTO_TEST_CASE(extra_hit_still_scans)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	cpp::MapBlockExtra extra;
	extra.cids.push_back(kStone);
	s.blocks.set_extra(cpp::world_to_block(P(3, 4, 5)), std::move(extra));
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 4096);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_TEST(s.metrics.skipped() == 0);
	BOOST_REQUIRE_EQUAL(s.hits.size(), 1);
	BOOST_TEST(s.hits[0].pos == P(3, 4, 5));
}

BOOST_AUTO_TEST_CASE(overflow_empty_does_not_skip)
{
	Scan s;
	s.blocks.set(P(3, 4, 5), kStone);
	s.blocks.set_extra(cpp::world_to_block(P(3, 4, 5)), cpp::MapBlockExtra {});
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(15, 15, 15), AlwaysHit {});
	BOOST_TEST(s.metrics.scanned() == 4096);
	BOOST_TEST(s.metrics.matches() == 1);
	BOOST_TEST(s.metrics.skipped() == 0);
}

BOOST_AUTO_TEST_CASE(scan_hits_two_diagonal_clusters)
{
	Scan s;
	s.blocks.set(P(0, 0, 0), kStone);
	s.blocks.set(P(1, 1, 0), kStone);
	s.wanted = compact_wanted({ kStone });
	s.run(P(0, 0, 0), P(1, 1, 0), AlwaysHit {});
	BOOST_REQUIRE_EQUAL(s.hits.size(), 2);
	std::vector<WorldPos> pos;
	for (const auto& h : s.hits) {
		pos.push_back(h.pos);
	}
	const auto cs = cluster_hits(pos);
	BOOST_REQUIRE_EQUAL(cs.size(), 2);
}
