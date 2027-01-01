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
using cpp::kMapBlockSize;
using cpp::kMip2Cells;
using cpp::kMip4Cells;
using cpp::kMip8Cells;
using cpp::raycast::MipClass;
using cpp::raycast::VoxelClass;
using cpp::raycast::fill_mip_grids;
using cpp::raycast::fill_occupancy_grid;
using cpp::raycast::mip2_index;
using cpp::raycast::mip4_index;
using cpp::raycast::mip8_index;

namespace {

constexpr std::uint16_t kAir = 0;
constexpr std::uint16_t kSolid = 1;
constexpr std::uint16_t kSlab = 2;
constexpr std::uint16_t kLiquid = 3;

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

struct OccLiquid {
	VoxelClass classify(const MapNode& node) const
	{
		if (node.param0 == kLiquid) {
			return VoxelClass::Solid;
		}
		return Occ {}.classify(node);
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
	BOOST_TEST(extra.walkable.occupancy[0]
		== static_cast<std::uint8_t>(VoxelClass::Solid));
	BOOST_TEST(extra.walkable.occupancy[1]
		== static_cast<std::uint8_t>(VoxelClass::Custom));
	BOOST_TEST(extra.walkable.occupancy[2]
		== static_cast<std::uint8_t>(VoxelClass::Skip));
	const std::size_t last = static_cast<std::size_t>(kMapBlockExtraCids);
	BOOST_TEST(extra.walkable.occupancy[last]
		== static_cast<std::uint8_t>(VoxelClass::Skip));
	BOOST_TEST(extra.walkable.occupancy[last + 1]
		== static_cast<std::uint8_t>(VoxelClass::Skip));
	BOOST_TEST((extra.walkable.class_bits
		& static_cast<std::uint8_t>(VoxelClass::Solid)) != 0);
	BOOST_TEST((extra.walkable.class_bits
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
	BOOST_TEST(extra.walkable.class_bits == bits);
	const bool occ_match = extra.walkable.occupancy == grid;
	BOOST_TEST(occ_match);
	std::array<std::uint8_t, kMip8Cells> mip8 {};
	std::array<std::uint8_t, kMip4Cells> mip4 {};
	std::array<std::uint8_t, kMip2Cells> mip2 {};
	fill_mip_grids(extra.walkable.occupancy.data(), mip8.data(), mip4.data(),
		mip2.data());
	BOOST_TEST(extra.walkable.mip8 == mip8);
	BOOST_TEST(extra.walkable.mip4 == mip4);
	BOOST_TEST(extra.walkable.mip2 == mip2);
}

BOOST_AUTO_TEST_CASE(extra_mip_all_air_is_open)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	const auto open = static_cast<std::uint8_t>(MipClass::Open);
	for (std::uint8_t c : extra.walkable.mip8) {
		BOOST_TEST(c == open);
	}
	for (std::uint8_t c : extra.walkable.mip4) {
		BOOST_TEST(c == open);
	}
	for (std::uint8_t c : extra.walkable.mip2) {
		BOOST_TEST(c == open);
	}
}

BOOST_AUTO_TEST_CASE(extra_mip_all_solid_is_closed)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	for (auto& n : nodes) {
		n.param0 = kSolid;
	}
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	const auto closed = static_cast<std::uint8_t>(MipClass::Closed);
	for (std::uint8_t c : extra.walkable.mip8) {
		BOOST_TEST(c == closed);
	}
	for (std::uint8_t c : extra.walkable.mip4) {
		BOOST_TEST(c == closed);
	}
	for (std::uint8_t c : extra.walkable.mip2) {
		BOOST_TEST(c == closed);
	}
}

BOOST_AUTO_TEST_CASE(extra_mip_one_air_in_2cube_is_mixed)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	for (auto& n : nodes) {
		n.param0 = kSolid;
	}
	nodes[0].param0 = kAir;
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	BOOST_TEST(extra.walkable.mip8[static_cast<std::size_t>(mip8_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Mixed));
	BOOST_TEST(extra.walkable.mip8[static_cast<std::size_t>(mip8_index(2, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Closed));
	BOOST_TEST(extra.walkable.mip4[static_cast<std::size_t>(mip4_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Mixed));
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(mip2_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Mixed));
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(mip2_index(8, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Closed));
}

BOOST_AUTO_TEST_CASE(extra_mip_all_slab_2cube_is_mixed)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	const int idxs[] = { 0, 1, 16, 17, 256, 257, 272, 273 };
	for (int i : idxs) {
		nodes[static_cast<std::size_t>(i)].param0 = kSlab;
	}
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	BOOST_TEST(extra.walkable.mip8[static_cast<std::size_t>(mip8_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Mixed));
	BOOST_TEST(extra.walkable.mip8[static_cast<std::size_t>(mip8_index(2, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Open));
	BOOST_TEST(extra.walkable.mip4[static_cast<std::size_t>(mip4_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Mixed));
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(mip2_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Mixed));
}

BOOST_AUTO_TEST_CASE(extra_mip_air_8cube_is_open)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	for (auto& n : nodes) {
		n.param0 = kSolid;
	}
	for (int lz = 0; lz < 8; ++lz) {
		for (int ly = 0; ly < 8; ++ly) {
			for (int lx = 0; lx < 8; ++lx) {
				const int idx = (lz * kMapBlockSize + ly)
					* kMapBlockSize + lx;
				nodes[static_cast<std::size_t>(idx)].param0 = kAir;
			}
		}
	}
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(mip2_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Open));
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(mip2_index(8, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Closed));
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(mip2_index(0, 8, 0))]
		== static_cast<std::uint8_t>(MipClass::Closed));
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(mip2_index(0, 0, 8))]
		== static_cast<std::uint8_t>(MipClass::Closed));
}

BOOST_AUTO_TEST_CASE(extra_overflow_still_fills_mips)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	for (int i = 0; i < static_cast<int>(kMapBlockExtraCids) + 1; ++i) {
		nodes[static_cast<std::size_t>(i)].param0 =
			static_cast<std::uint16_t>(i + 1);
	}
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, &extra);
	BOOST_TEST(extra.cids.empty());
	std::array<std::uint8_t, kMip8Cells> mip8 {};
	std::array<std::uint8_t, kMip4Cells> mip4 {};
	std::array<std::uint8_t, kMip2Cells> mip2 {};
	fill_mip_grids(extra.walkable.occupancy.data(), mip8.data(), mip4.data(),
		mip2.data());
	BOOST_TEST(extra.walkable.mip8 == mip8);
	BOOST_TEST(extra.walkable.mip4 == mip4);
	BOOST_TEST(extra.walkable.mip2 == mip2);
}

BOOST_AUTO_TEST_CASE(extra_liquid_8cube_open_walkable_closed_liquids)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	for (int lz = 0; lz < 8; ++lz) {
		for (int ly = 0; ly < 8; ++ly) {
			for (int lx = 0; lx < 8; ++lx) {
				const int idx = (lz * kMapBlockSize + ly)
					* kMapBlockSize + lx;
				nodes[static_cast<std::size_t>(idx)].param0 = kLiquid;
			}
		}
	}
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, OccLiquid {}, &extra);
	BOOST_TEST(extra.walkable.mip2[static_cast<std::size_t>(
		mip2_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Open));
	BOOST_TEST(extra.liquids.mip2[static_cast<std::size_t>(
		mip2_index(0, 0, 0))]
		== static_cast<std::uint8_t>(MipClass::Closed));
}

BOOST_AUTO_TEST_CASE(extra_walkable_solid_closed_on_both)
{
	std::array<MapNode, kMapBlockNodes> nodes {};
	for (auto& n : nodes) {
		n.param0 = kSolid;
	}
	MapBlockExtra extra;
	fill_mapblock_extra(make_block(nodes), Occ {}, OccLiquid {}, &extra);
	const auto closed = static_cast<std::uint8_t>(MipClass::Closed);
	for (std::uint8_t c : extra.walkable.mip2) {
		BOOST_TEST(c == closed);
	}
	for (std::uint8_t c : extra.liquids.mip2) {
		BOOST_TEST(c == closed);
	}
}
