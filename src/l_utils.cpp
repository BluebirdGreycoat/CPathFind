
#include "l_utils.hpp"
#include "mapblock.hpp"

#include <cstdint>
#include <cstddef>
#include <vector>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace cpp {

void push_xyz(lua_State* L, std::int16_t x, std::int16_t y, std::int16_t z)
{
	lua_createtable(L, 0, 3);
	lua_pushinteger(L, x);
	lua_setfield(L, -2, "x");
	lua_pushinteger(L, y);
	lua_setfield(L, -2, "y");
	lua_pushinteger(L, z);
	lua_setfield(L, -2, "z");
}

void push_pos_array(lua_State* L, const std::vector<WorldPos>& v)
{
	lua_createtable(L, static_cast<int>(v.size()), 0);
	int i = 1;
	for (WorldPos p : v) {
		push_xyz(L, p.x, p.y, p.z);
		lua_rawseti(L, -2, i);
		++i;
	}
}

void push_block_array(lua_State* L, const std::vector<BlockPos>& v)
{
	lua_createtable(L, static_cast<int>(v.size()), 0);
	int i = 1;
	for (BlockPos p : v) {
		push_xyz(L, p.x, p.y, p.z);
		lua_rawseti(L, -2, i);
		++i;
	}
}

} // namespace cpp
