#pragma once

// Read-only 16^3 MapNode snapshot. Does not know its BlockPos or any
// cache metadata; those live beside it (MapManager, later composition).

#include "common.hpp"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace cpp {

constexpr int kMapBlockSize = 16;
constexpr int kMapBlockSizeBits = 4;
constexpr int kMapBlockNodes = kMapBlockSize * kMapBlockSize * kMapBlockSize;
static_assert(kMapBlockSize == (1 << kMapBlockSizeBits));
constexpr int kMip8Size = 8;
constexpr int kMip8Cells = kMip8Size * kMip8Size * kMip8Size;
constexpr int kMip4Size = 4;
constexpr int kMip4Cells = kMip4Size * kMip4Size * kMip4Size;
constexpr int kMip2Size = 2;
constexpr int kMip2Cells = kMip2Size * kMip2Size * kMip2Size;
static_assert(kMip8Size * 2 == kMapBlockSize);
static_assert(kMip4Size * 4 == kMapBlockSize);
static_assert(kMip2Size * 8 == kMapBlockSize);

// Engine MapNode layout: u16 content, u8 param1, u8 param2.
struct MapNode {
	std::uint16_t param0 = 0;
	std::uint8_t param1 = 0;
	std::uint8_t param2 = 0;

	friend bool operator==(const MapNode&, const MapNode&) = default;
};

static_assert(sizeof(MapNode) == 4);
static_assert(offsetof(MapNode, param0) == 0);
static_assert(offsetof(MapNode, param1) == 2);
static_assert(offsetof(MapNode, param2) == 3);

// Node coordinates, matching engine v3s16. The engine world edge is
// MAX_MAP_GENERATION_LIMIT (31007), so a neighbor of a legal node still
// fits in MapInt (int16, 32767). Open/closed sets can store this
// without widening. Widen MapInt if the engine widens map coordinates.
//
// WorldPos and BlockPos must stay distinct types and must not be
// implicitly convertible in either direction. Node 16 is not mapblock
// 16; convert with world_to_block. This is an API safety requirement.
struct WorldPos {
	MapInt x = 0;
	MapInt y = 0;
	MapInt z = 0;

	friend bool operator==(const WorldPos&, const WorldPos&) = default;
	friend auto operator<=>(const WorldPos&, const WorldPos&) = default;
};

// Mapblock coordinates (node pos / 16), matching engine v3s16.
struct BlockPos {
	MapInt x = 0;
	MapInt y = 0;
	MapInt z = 0;

	friend bool operator==(const BlockPos&, const BlockPos&) = default;
};

static_assert(!std::is_convertible_v<WorldPos, BlockPos>);
static_assert(!std::is_convertible_v<BlockPos, WorldPos>);

// Floor-div by 16. Arithmetic >> matches engine getContainerPos
// (p.X >> MAP_BLOCKSIZE_BITS). Do not use toward-zero / 16: node -1
// belongs in block -1.
inline BlockPos world_to_block(WorldPos p)
{
	return BlockPos {
		static_cast<MapInt>(p.x >> kMapBlockSizeBits),
		static_cast<MapInt>(p.y >> kMapBlockSizeBits),
		static_cast<MapInt>(p.z >> kMapBlockSizeBits),
	};
}

// Local 0..15 inside the mapblock. Two's complement & 15 matches engine
// (p.X & (MAP_BLOCKSIZE - 1)).
inline int world_local(MapInt n)
{
	return n & (kMapBlockSize - 1);
}

// Packing three axes into size_t assumes 16-bit MapInt.
static_assert(sizeof(MapInt) == 2);

struct BlockPosHash {
	std::size_t operator()(BlockPos p) const noexcept
	{
		using MapUInt = std::make_unsigned_t<MapInt>;
		const auto ux = static_cast<MapUInt>(p.x);
		const auto uy = static_cast<MapUInt>(p.y);
		const auto uz = static_cast<MapUInt>(p.z);
		return static_cast<std::size_t>(
			static_cast<std::uint64_t>(ux)
			| (static_cast<std::uint64_t>(uy) << 16)
			| (static_cast<std::uint64_t>(uz) << 32));
	}
};

struct WorldPosHash {
	std::size_t operator()(WorldPos p) const noexcept
	{
		using MapUInt = std::make_unsigned_t<MapInt>;
		const auto ux = static_cast<MapUInt>(p.x);
		const auto uy = static_cast<MapUInt>(p.y);
		const auto uz = static_cast<MapUInt>(p.z);
		return static_cast<std::size_t>(
			static_cast<std::uint64_t>(ux)
			| (static_cast<std::uint64_t>(uy) << 16)
			| (static_cast<std::uint64_t>(uz) << 32));
	}
};

// VoxelArea / x-fastest layout: index = lz * 256 + ly * 16 + lx.
class MapBlock {
public:
	explicit MapBlock(std::array<MapNode, kMapBlockNodes> nodes)
		: nodes_(std::move(nodes))
	{
	}

	std::uint64_t generation() const
	{
		return generation_;
	}

	// MapManager only, on unique_ptr before shared_ptr publish.
	void set_generation(std::uint64_t generation)
	{
		generation_ = generation;
	}

	std::uint16_t cid(int lx, int ly, int lz) const
	{
		return node(lx, ly, lz).param0;
	}

	const MapNode& node(int lx, int ly, int lz) const
	{
		return nodes_[static_cast<std::size_t>(
			(lz * kMapBlockSize + ly) * kMapBlockSize + lx)];
	}

	const std::array<MapNode, kMapBlockNodes>& data() const
	{
		return nodes_;
	}

private:
	// Before nodes_ so a generation load does not touch the 16 KiB array.
	std::uint64_t generation_ = 0;
	std::array<MapNode, kMapBlockNodes> nodes_ {};
};

} // namespace cpp
