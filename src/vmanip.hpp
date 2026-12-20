#pragma once

// VoxelManip snapshot for the worker. Server thread only; never call lua_*
// from the worker thread.
//
// MapBlock / BlockPos / MapNode / MapManager: mapblock.hpp, map_manager.hpp.
// Host path bulk-memcpys MMVManip::m_data as MapNode[], then a flags pass
// writes CONTENT_IGNORE into param0. Splitting a multi-block VM into
// MapBlocks still copies 16 X-nodes per (ly, lz) because VoxelArea stride
// is the VM X extent, not 16. Snapshots are stale hints. Never call Map /
// lua_* from the worker.
//
// Engine (sibling checkout minetest/):
// - src/constants.h MAP_BLOCKSIZE 16
// - src/mapblock.h nodecount, ystride=16, zstride=256, copyTo into a VM
// - src/map.h MMVManip, getCoveredBlocks (throws if not block-aligned)
// - src/voxel.h VoxelArea::index [z*h*w + y*w + x], m_data layout
// - src/script/lua_api/l_vmanip.cpp Lua surface; userdata is
//   *(void**)ud = LuaVoxelManip*
// - src/mapnode.h MapNode (u16 content, u8 param1, u8 param2), CONTENT_IGNORE 127
// The .so does not include those headers. src/deps/host_probe.cpp does,
// via src/deps/Makefile (build.sh runs `make -C src/deps` first), and writes
// vmanip_layout.hpp into CPATHFIND_INCLUDEDIR (offsetof/sizeof).
// read_voxelmanip then peeks m_data via those offsets when
// CPATHFIND_HAVE_HOST_LAYOUT is 1.

#include "mapblock.hpp"

#include <vector>

struct lua_State;

namespace cpp {

struct VmSnapshot {
	int minx = 0;
	int miny = 0;
	int minz = 0;
	int maxx = -1;
	int maxy = -1;
	int maxz = -1;
	std::vector<MapNode> nodes; // volume = nodes.size(), x-fastest
	bool host_layout = false;
};

// Server thread. VM userdata at index. Host-probed m_data, else Lua get_data.
VmSnapshot read_voxelmanip(lua_State* L, int index);

// Module table must be at stack top.
void register_vmanip(lua_State* L);

} // namespace cpp
