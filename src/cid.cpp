// CID flag table. Lua bindings run on the server thread; get() is for
// worker threads. register_* owns lua_pushcfunction / lua_setfield;
// luaopen_cpathfind only calls that register function.

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "cid.hpp"
#include "worker.hpp"
#include "macro_common.hpp"

#include <array>
#include <cstdint>

namespace cpp {

CidLibrary& CidLibrary::instance()
{
	static CidLibrary lib;
	return lib;
}

// CID flag publication.
//
// Why: the server thread snapshots node defs once after mods load, then
// several workers read walkability (and later flags) on every A* hop.
// A mutex or hashmap on that path would dominate the search.
//
// What: flags_ is a dense 65536-byte table indexed by content id
// (MapNode.param0). loaded_ is the publication flag. get() returns 0
// until load() succeeds; a second load() is rejected.
//
// How: load() writes flags_ first, then store(true, release). get()
// acquire-loads loaded_ before reading flags_. After publication the
// bytes are immutable, so workers never take a lock. Lua is the only
// writer and is single-threaded.
bool CidLibrary::load(const std::array<std::uint8_t, kCidCount>& src)
{
	if (loaded_.load(std::memory_order_acquire)) {
		return false;
	}
	flags_ = src;
	loaded_.store(true, std::memory_order_release);
	return true;
}

std::uint8_t CidLibrary::get(std::uint16_t cid) const
{
	if (!loaded_.load(std::memory_order_acquire)) {
		return 0;
	}
	return flags_[cid];
}

namespace {

void set_flag(lua_State* L, int table, const char* name, std::uint8_t bit,
	std::uint8_t& bits)
{
	lua_getfield(L, table, name);
	if (lua_toboolean(L, -1)) {
		bits = static_cast<std::uint8_t>(bits | bit);
	}
	lua_pop(L, 1);
}

std::uint8_t flags_from_subtable(lua_State* L, int index)
{
	std::uint8_t bits = 0;
	set_flag(L, index, "walkable", kCidWalkable, bits);
	set_flag(L, index, "climbable", kCidClimbable, bits);
	set_flag(L, index, "hurt", kCidHurt, bits);
	set_flag(L, index, "door", kCidDoor, bits);
	set_flag(L, index, "trapdoor", kCidTrapdoor, bits);
	set_flag(L, index, "liquid", kCidLiquid, bits);
	set_flag(L, index, "corner_entry", kCidCornerEntry, bits);
	return bits;
}

} // namespace

extern "C" {

static int l_load_cid_info(lua_State* L)
{
	CPATHFIND_LIBRARY_CHECK(L);

	luaL_checktype(L, 1, LUA_TTABLE);

	std::array<std::uint8_t, kCidCount> flags {};
	int applied = 0;

	// Lua keys are content_id + 1 (arrays are 1-based; CID 0 is key 1).
	// flags_ is indexed by the engine cid, so store at k - 1. Iterate with
	// lua_next: #/lua_objlen would truncate on holes in 0..124.
	lua_pushnil(L);
	while (lua_next(L, 1) != 0) {
		if (lua_type(L, -2) == LUA_TNUMBER) {
			const lua_Number n = lua_tonumber(L, -2);
			if (n >= 1 && n <= static_cast<lua_Number>(kCidCount)
					&& n == static_cast<lua_Number>(
						static_cast<lua_Integer>(n))) {
				const lua_Integer k = lua_tointeger(L, -2);
				if (!lua_istable(L, -1)) {
					return luaL_error(L, LERR_CID_INFO_MUST_BE_TABLE,
						static_cast<int>(k));
				}
				flags[static_cast<std::size_t>(k - 1)] =
					flags_from_subtable(L, -1);
				++applied;
			}
		}
		lua_pop(L, 1);
	}

	if (!CidLibrary::instance().load(flags)) {
		lua_pushnil(L);
		lua_pushliteral(L, LERR_CID_INFO_ALREADY_LOADED);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(applied));
	return 1;
}

} // extern "C"

void register_cid(lua_State* L)
{
	lua_pushcfunction(L, l_load_cid_info);
	lua_setfield(L, -2, "load_cid_info");
}

} // namespace cpp
