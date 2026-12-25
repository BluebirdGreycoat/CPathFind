#pragma once

// Hand-built 16^3 MapBlocks and a BlockGetter for scan_area tests.
// MapBlock is immutable after construction; set() copies, patches, and
// replaces the snapshot so later get() sees the new voxel.

#include "cid.hpp"
#include "content_id_list.hpp"
#include "mapblock.hpp"
#include "mapblock_extra.hpp"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <unordered_map>

namespace test {

inline cpp::WorldPos P(int x, int y, int z)
{
	return cpp::WorldPos {
		static_cast<cpp::MapInt>(x),
		static_cast<cpp::MapInt>(y),
		static_cast<cpp::MapInt>(z),
	};
}

inline void set_world(std::array<cpp::MapNode, cpp::kMapBlockNodes>& nodes,
	cpp::WorldPos p, std::uint16_t cid, std::uint8_t param2 = 0)
{
	const int lx = cpp::world_local(p.x);
	const int ly = cpp::world_local(p.y);
	const int lz = cpp::world_local(p.z);
	auto& node = nodes[static_cast<std::size_t>(
		(lz * cpp::kMapBlockSize + ly) * cpp::kMapBlockSize + lx)];
	node.param0 = cid;
	node.param2 = param2;
}

struct FakeBlocks {
	std::unordered_map<cpp::BlockPos, std::shared_ptr<const cpp::MapBlock>,
		cpp::BlockPosHash> blocks;
	std::unordered_map<cpp::BlockPos, std::shared_ptr<const cpp::MapBlockExtra>,
		cpp::BlockPosHash> extras;

	void set(cpp::WorldPos p, std::uint16_t cid, std::uint8_t param2 = 0)
	{
		const cpp::BlockPos bp = cpp::world_to_block(p);
		std::array<cpp::MapNode, cpp::kMapBlockNodes> nodes {};
		if (const auto it = blocks.find(bp); it != blocks.end()) {
			nodes = it->second->data();
		}
		set_world(nodes, p, cid, param2);
		blocks[bp] = std::make_shared<cpp::MapBlock>(std::move(nodes));
		extras.erase(bp);
	}

	void set_extra(cpp::BlockPos bp, cpp::MapBlockExtra extra)
	{
		extras[bp] = std::make_shared<const cpp::MapBlockExtra>(
			std::move(extra));
	}

	const cpp::MapBlock* get(cpp::BlockPos bp) const
	{
		const auto it = blocks.find(bp);
		if (it == blocks.end()) {
			return nullptr;
		}
		return it->second.get();
	}

	cpp::MapBlockSnap snap(cpp::BlockPos bp) const
	{
		cpp::MapBlockSnap out;
		out.block = get(bp);
		if (const auto it = extras.find(bp); it != extras.end()) {
			out.extra = it->second.get();
		}
		return out;
	}
};

inline cpp::ContentIDList compact_wanted(
	std::initializer_list<std::uint16_t> cids)
{
	cpp::ContentIDList w;
	for (const auto cid : cids) {
		w.list[w.list_n] = cid;
		w.list_counts[w.list_n] = 0;
		++w.list_n;
	}
	return w;
}

// Dense 64k tables without calling detail::promote_dense.
inline cpp::ContentIDList dense_wanted(
	std::initializer_list<std::uint16_t> cids)
{
	cpp::ContentIDList w;
	w.flags.assign(cpp::kCidCount, 0);
	w.counts.assign(cpp::kCidCount, 0);
	for (const auto cid : cids) {
		w.flags[cid] = 1;
	}
	return w;
}

} // namespace test
