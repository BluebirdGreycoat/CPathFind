#include <boost/test/unit_test.hpp>

#include "mapblock.hpp"
#include "mapblock_extra.hpp"
#include "occupancy_grid.hpp"
#include "raycast.hpp"

#include <array>
#include <cstdint>

using cpp::MapBlock;
using cpp::MapBlockExtra;
using cpp::MapNode;
using cpp::fill_mapblock_extra;
using cpp::kMapBlockExtraCids;
using cpp::kMapBlockNodes;
using cpp::raycast::VoxelClass;
using cpp::raycast::fill_occupancy_grid;

namespace {

constexpr std::uint16_t kAir = 0;
constexpr std::uint16_t kSolid = 1;
constexpr std::uint16_t kSlab = 2;

struct Occ {
	VoxelClass classify(const MapNode& node) const
	{
		if (node.param0 == kAir) {
			return VoxelClass::Skip;
		}
		if (node.param0 == kSolid) {
			return VoxelClass::Solid;
		}
		if (node.param0 == kSlab) {
			return VoxelClass::Custom;
		}
		return VoxelClass::Skip;
	}
};

MapBlock make_block(const std::array<MapNode, kMapBlockNodes>& nodes)
{
	return MapBlock { nodes };
}

} // namespace

BOOST_AUTO_TEST_CASE(extra_cids_unique_under_cap)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	nodes[0].param0 = kSolid;
	nodes[1].param0 = kSlab;
	nodes[2].param0 = kSolid;
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	BOOST_REQUIRE_EQUAL(extra.cids.size(), 3);
	BOOST_TEST(extra.cids[0] == kSolid);
	BOOST_TEST(extra.cids[1] == kSlab);
	BOOST_TEST(extra.cids[2] == kAir);
}

BOOST_AUTO_TEST_CASE(extra_cids_overflow_clears_but_occupancy_fills)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	for (int i = 0; i < static_cast<int>(kMapBlockExtraCids) + 1; ++i) {
		nodes[static_cast<std::size_t>(i)].param0 =
			static_cast<std::uint16_t>(i + 1);
	}
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	BOOST_TEST(extra.cids.empty());
	BOOST_TEST(extra.occupancy[0]
		== static_cast<std::uint8_t>(VoxelClass::Solid));
	BOOST_TEST(extra.occupancy[1]
		== static_cast<std::uint8_t>(VoxelClass::Custom));
	BOOST_TEST(extra.occupancy[2]
		== static_cast<std::uint8_t>(VoxelClass::Skip));
	const std::size_t last = static_cast<std::size_t>(kMapBlockExtraCids);
	BOOST_TEST(extra.occupancy[last]
		== static_cast<std::uint8_t>(VoxelClass::Skip));
	BOOST_TEST(extra.occupancy[last + 1]
		== static_cast<std::uint8_t>(VoxelClass::Skip));
	BOOST_TEST((extra.class_bits
		& static_cast<std::uint8_t>(VoxelClass::Solid)) != 0);
	BOOST_TEST((extra.class_bits
		& static_cast<std::uint8_t>(VoxelClass::Custom)) != 0);
}

BOOST_AUTO_TEST_CASE(extra_occupancy_matches_fill_occupancy_grid)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	nodes[0].param0 = kAir;
	nodes[1].param0 = kSolid;
	nodes[2].param0 = kSlab;
	nodes[100].param0 = kSolid;
	nodes[200].param0 = kSlab;
	const MapBlock block = make_block(nodes);
	MapBlockExtra extra;
	fill_mapblock_extra(block, Occ {}, &extra);
	std::array<std::uint8_t, kMapBlockNodes> grid {};
	const std::uint8_t bits = fill_occupancy_grid(block, Occ {},
		grid.data());
	BOOST_TEST(extra.class_bits == bits);
	const bool occ_match = extra.occupancy == grid;
	BOOST_TEST(occ_match);
}
