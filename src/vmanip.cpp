// Copy a Lua VoxelManip into a MapNode vector on the server thread.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "vmanip.hpp"
#include "vmanip_layout.hpp"
#include "lua_errors.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cpp {
namespace {

int absindex(lua_State* L, int index)
{
	if (index > 0 || index <= LUA_REGISTRYINDEX) {
		return index;
	}
	return lua_gettop(L) + index + 1;
}

int field_int(lua_State* L, int index, const char* name)
{
	lua_getfield(L, index, name);
	if (!lua_isnumber(L, -1)) {
		return luaL_error(L, LERR_EXPECTED_VECTOR_FIELD, name);
	}
	const int v = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return v;
}

void read_vec3(lua_State* L, int index, int& x, int& y, int& z)
{
	x = field_int(L, index, "x");
	y = field_int(L, index, "y");
	z = field_int(L, index, "z");
}

void push_vec3(lua_State* L, int x, int y, int z)
{
	lua_createtable(L, 0, 3);
	lua_pushinteger(L, x);
	lua_setfield(L, -2, "x");
	lua_pushinteger(L, y);
	lua_setfield(L, -2, "y");
	lua_pushinteger(L, z);
	lua_setfield(L, -2, "z");
}

bool block_aligned(int minv, int maxv)
{
	return minv % kMapBlockSize == 0 && (maxv + 1) % kMapBlockSize == 0;
}

void finish_extents(lua_State* L, VmSnapshot& snap)
{
	const int sx = snap.maxx - snap.minx + 1;
	const int sy = snap.maxy - snap.miny + 1;
	const int sz = snap.maxz - snap.minz + 1;
	if (sx <= 0 || sy <= 0 || sz <= 0) {
		return;
	}
	if (!block_aligned(snap.minx, snap.maxx)
			|| !block_aligned(snap.miny, snap.maxy)
			|| !block_aligned(snap.minz, snap.maxz)) {
		luaL_error(L, LERR_VMANIP_NOT_ALIGNED);
	}
}

#if CPATHFIND_HAVE_HOST_LAYOUT

static_assert(sizeof(MapNode) == host_layout::kMapNodeSize);
static_assert(host_layout::kMapNodeParam0 == 0);

// Native-endian copies. Avoids unaligned MapNode/v3s16 loads and
// strict-aliasing. Pointer width and endian must match the running
// server; host_probe does not catch a compiler / libstdc++ mismatch.
std::int16_t load_s16(const std::uint8_t* p)
{
	std::int16_t v;
	std::memcpy(&v, p, sizeof(v));
	return v;
}

void* load_ptr(const std::uint8_t* p)
{
	void* v;
	std::memcpy(&v, p, sizeof(v));
	return v;
}

void read_v3s16(const std::uint8_t* p, int& x, int& y, int& z)
{
	x = load_s16(p + host_layout::kV3s16X);
	y = load_s16(p + host_layout::kV3s16Y);
	z = load_s16(p + host_layout::kV3s16Z);
}

// Host peek of MMVManip internals. lua_vm is LuaVoxelManip* from the
// userdata unwrap in read_voxelmanip, not the Lua userdata payload.
// host_probe can lock C++ offsets and member types; it cannot lock how
// the engine boxed that pointer into Lua (see read_voxelmanip).
VmSnapshot read_voxelmanip_host(lua_State* L, void* lua_vm)
{
	const auto* base = static_cast<const std::uint8_t*>(lua_vm);
	// offsetof(LuaVoxelManip, vm). Probe static_assert: still MMVManip*.
	// A Lua boxing change does not land here; a member-type change does.
	void* mmv = load_ptr(base + host_layout::kLuaVoxelManipVm);
	if (!mmv) {
		luaL_error(L, LERR_VMANIP_VM_NULL);
	}

	const auto* vm = static_cast<const std::uint8_t*>(mmv);
	// VoxelManipulator offsets applied to MMVManip* with no adjustment.
	// Valid while MMVManip is a single non-virtual derived class
	// (subobject at 0). Probe static_assert: offsetof equality on
	// m_area/m_data/m_flags. Virtual inheritance is a hard offsetof error; extra
	// leading base fails the equality.
	const std::uint8_t* area = vm + host_layout::kVoxelManipulatorArea;
	VmSnapshot snap;
	snap.host_layout = true;
	read_v3s16(area + host_layout::kVoxelAreaMinEdge,
		snap.minx, snap.miny, snap.minz);
	read_v3s16(area + host_layout::kVoxelAreaMaxEdge,
		snap.maxx, snap.maxy, snap.maxz);
	finish_extents(L, snap);

	const int sx = snap.maxx - snap.minx + 1;
	const int sy = snap.maxy - snap.miny + 1;
	const int sz = snap.maxz - snap.minz + 1;
	if (sx <= 0 || sy <= 0 || sz <= 0) {
		return snap;
	}

	const std::size_t volume = static_cast<std::size_t>(sx)
		* static_cast<std::size_t>(sy) * static_cast<std::size_t>(sz);
	void* data = load_ptr(vm + host_layout::kVoxelManipulatorData);
	void* flags = load_ptr(vm + host_layout::kVoxelManipulatorFlags);
	if (!data || !flags) {
		luaL_error(L, LERR_VMANIP_DATA_NULL);
	}

	snap.nodes.resize(volume);
	// Unofficial ABI memcpy: volume * sizeof(MapNode), x-fastest like
	// VoxelArea::index. Probe locks MapNode 4 bytes / param0 at 0.
	// Wrong ENGINE_ROOT or compiler vs the running server is
	// crash/garbage, not a compile error. Confirm in-game via /cpathfind_vmanip.
	std::memcpy(snap.nodes.data(), data, volume * sizeof(MapNode));
	const auto* fl = static_cast<const std::uint8_t*>(flags);
	for (std::size_t i = 0; i < volume; ++i) {
		// Match l_get_data: VOXELFLAG_NO_DATA -> CONTENT_IGNORE on
		// param0 only. param1/param2 stay from memcpy. Unioned
		// read_from_map holes are ignore, not air. Live test is the
		// host vs Lua MapNode compare in l_read_voxelmanip.
		if (fl[i] & host_layout::kVoxelFlagNoData) {
			snap.nodes[i].param0 = host_layout::kContentIgnore;
		}
	}
	return snap;
}

#endif // CPATHFIND_HAVE_HOST_LAYOUT

void fill_nodes_from_lua_table(lua_State* L, int vm_index, const char* method,
	std::vector<MapNode>& nodes, void (*store)(MapNode&, int))
{
	lua_getfield(L, vm_index, method);
	if (!lua_isfunction(L, -1)) {
		luaL_error(L, LERR_VMANIP_METHOD_MISSING, method);
	}
	lua_pushvalue(L, vm_index);
	lua_call(L, 1, 1);
	if (!lua_istable(L, -1)) {
		luaL_error(L, LERR_VMANIP_METHOD_NOT_TABLE, method);
	}
	const std::size_t volume = nodes.size();
	const std::size_t n = static_cast<std::size_t>(lua_objlen(L, -1));
	if (n != volume) {
		luaL_error(L, LERR_VMANIP_LENGTH_MISMATCH,
			method, static_cast<unsigned>(n), static_cast<unsigned>(volume));
	}
	for (std::size_t i = 0; i < volume; ++i) {
		lua_rawgeti(L, -1, static_cast<int>(i + 1));
		store(nodes[i], lua_tointeger(L, -1));
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
}

// Public Lua boundary (get_emerged_area / get_data / get_light_data /
// get_param2_data). Slow, but does not depend on userdata boxing or
// C++ layout. The test hook compares the host peek against this.
VmSnapshot read_voxelmanip_lua(lua_State* L, int index)
{
	lua_getfield(L, index, "get_emerged_area");
	if (!lua_isfunction(L, -1)) {
		luaL_error(L, LERR_VMANIP_GET_EMERGED_AREA_MISSING);
	}
	lua_pushvalue(L, index);
	lua_call(L, 1, 2);
	VmSnapshot snap;
	read_vec3(L, -2, snap.minx, snap.miny, snap.minz);
	read_vec3(L, -1, snap.maxx, snap.maxy, snap.maxz);
	lua_pop(L, 2);
	finish_extents(L, snap);

	const int sx = snap.maxx - snap.minx + 1;
	const int sy = snap.maxy - snap.miny + 1;
	const int sz = snap.maxz - snap.minz + 1;
	if (sx <= 0 || sy <= 0 || sz <= 0) {
		return snap;
	}

	const std::size_t volume = static_cast<std::size_t>(sx)
		* static_cast<std::size_t>(sy) * static_cast<std::size_t>(sz);
	snap.nodes.resize(volume);
	fill_nodes_from_lua_table(L, index, "get_data", snap.nodes,
		[](MapNode& n, int v) {
			n.param0 = static_cast<std::uint16_t>(v);
		});
	fill_nodes_from_lua_table(L, index, "get_light_data", snap.nodes,
		[](MapNode& n, int v) {
			n.param1 = static_cast<std::uint8_t>(v);
		});
	fill_nodes_from_lua_table(L, index, "get_param2_data", snap.nodes,
		[](MapNode& n, int v) {
			n.param2 = static_cast<std::uint8_t>(v);
		});
	return snap;
}

} // namespace

// Lua VoxelManip -> VmSnapshot.
//
// Why: The worker must not touch Map or lua_*. Snapshots are copied on the
// server thread. l_get_data already has MMVManip::m_data inside the engine
// binary; that pointer is not a C ABI this .so can call. host_probe measures
// offsetof against this host's engine headers (same compiler) so we can
// memcpy MapNode[] without building Lua tables.
//
// What: userdata -> LuaVoxelManip* -> MMVManip* -> m_area / m_data / m_flags
// into a flat x-fastest MapNode vector plus inclusive min/max. read_from_map
// VMs are complete 16^3 MapBlocks (node AABB rounded to blocks).
// VOXELFLAG_NO_DATA becomes CONTENT_IGNORE (127) on param0 only, matching
// l_get_data. If the probe did not run, fall back to Lua get_emerged_area /
// get_data / get_light_data / get_param2_data.
//
// How: luaL_checkudata "VoxelManip". Host path memcpy's m_data then a
// flags pass. Empty volume is allowed. Non-empty extents must be 0 mod 16
// / 15 mod 16. Packed native-endian uint16 string of param0 is for the
// Lua test hook only.
//
// Careful: two unofficial ABIs. (1) Lua boxing: engine
// ModApiBase::checkObject stores LuaVoxelManip* in a sizeof(void*) userdata
// (l_vmanip.cpp create_object). That is not the Lua C API and is not
// measured by host_probe. Matching Lua versions does not make the unwrap
// safe. Inlined object: drop the deref. Extra header: add an offset.
// Handle/index: cannot peek. (2) C++ layout: host_probe static_asserts
// catch virtual/extra bases and pointer/MapNode types, not a compiler
// mismatch with the running server. Confirm in-game: native.read_voxelmanip
// vs get_data (/cpathfind_vmanip). Host LuaJIT cannot construct engine
// VoxelManip userdata.
VmSnapshot read_voxelmanip(lua_State* L, int index)
{
	index = absindex(L, index);
	luaL_checkudata(L, index, "VoxelManip");
	// Engine boxing, not Lua ABI: *(void**)ud = LuaVoxelManip*.
	// userdata size is not checked (engine allocates sizeof(void*)).
	// takeObjectForGC writes nullptr here after delete. host_probe
	// never sees this hole.
	void** ud = static_cast<void**>(lua_touserdata(L, index));
	if (!ud || !*ud) {
		luaL_error(L, LERR_VMANIP_DELETED);
	}
#if CPATHFIND_HAVE_HOST_LAYOUT
	return read_voxelmanip_host(L, *ud);
#else
	return read_voxelmanip_lua(L, index);
#endif
}

extern "C" {

// Test hook only, not the production path. Production copies with
// cpp::read_voxelmanip and keeps the vector in the .so. This binding
// pushes min/max/volume/cids/host_layout back to Lua so callers can inspect
// a snapshot. cids is packed param0. When the host probe ran, also compare
// against Lua get_data/get_light_data/get_param2_data so a wrong MapNode
// layout fails here instead of in the worker.
//
// Live ABI test: host LuaJIT cannot construct engine VoxelManip userdata.
// After an engine rebuild, run this (or /cpathfind_vmanip) in-game. The
// compare covers param0/param1/param2; /cpathfind_vmanip only checks
// param0 vs get_data. Production ingest does not pay for this compare.
static int l_read_voxelmanip(lua_State* L)
{
	VmSnapshot snap = read_voxelmanip(L, 1);
#if CPATHFIND_HAVE_HOST_LAYOUT
	// In-game confirmation of both unofficial ABIs (Lua boxing + C++
	// layout). A compiler mismatch with the running server, a userdata
	// boxing change, or a stale ENGINE_ROOT all fail here.
	VmSnapshot via_lua = read_voxelmanip_lua(L, 1);
	if (via_lua.minx != snap.minx || via_lua.miny != snap.miny
			|| via_lua.minz != snap.minz
			|| via_lua.maxx != snap.maxx || via_lua.maxy != snap.maxy
			|| via_lua.maxz != snap.maxz
			|| via_lua.nodes != snap.nodes) {
		luaL_error(L, LERR_VMANIP_HOST_COPY_MISMATCH);
	}
#endif

	lua_createtable(L, 0, 5);
	push_vec3(L, snap.minx, snap.miny, snap.minz);
	lua_setfield(L, -2, "min");
	push_vec3(L, snap.maxx, snap.maxy, snap.maxz);
	lua_setfield(L, -2, "max");
	lua_pushnumber(L, static_cast<lua_Number>(snap.nodes.size()));
	lua_setfield(L, -2, "volume");
	if (snap.nodes.empty()) {
		lua_pushlstring(L, "", 0);
	} else {
		std::vector<std::uint16_t> cids(snap.nodes.size());
		for (std::size_t i = 0; i < snap.nodes.size(); ++i) {
			cids[i] = snap.nodes[i].param0;
		}
		lua_pushlstring(L, reinterpret_cast<const char*>(cids.data()),
			cids.size() * sizeof(std::uint16_t));
	}
	lua_setfield(L, -2, "cids");
	lua_pushboolean(L, snap.host_layout);
	lua_setfield(L, -2, "host_layout");
	return 1;
}

} // extern "C"

void register_vmanip(lua_State* L)
{
	lua_pushcfunction(L, l_read_voxelmanip);
	lua_setfield(L, -2, "read_voxelmanip");
#if CPATHFIND_HAVE_HOST_LAYOUT
	lua_pushboolean(L, 1);
#else
	lua_pushboolean(L, 0);
#endif
	lua_setfield(L, -2, "host_layout");
}

} // namespace cpp
