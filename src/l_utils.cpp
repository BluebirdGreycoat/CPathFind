
#include "l_utils.hpp"
#include "lua_errors.hpp"
#include "mapblock.hpp"

#include <cmath>
#include <cstdint>
#include <cstddef>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace cpp {
namespace lua {
namespace {

void check_map_xyz(lua_State* L, int index, MapInt& x, MapInt& y,
	MapInt& z, const char* range_err)
{
	index = absindex(L, index);
	luaL_checktype(L, index, LUA_TTABLE);
	const lua_Number nx = field_number(L, index, "x");
	const lua_Number ny = field_number(L, index, "y");
	const lua_Number nz = field_number(L, index, "z");
	const lua_Number lo = static_cast<lua_Number>(
		std::numeric_limits<MapInt>::min());
	const lua_Number hi = static_cast<lua_Number>(
		std::numeric_limits<MapInt>::max());
	if (nx < lo || nx > hi || ny < lo || ny > hi || nz < lo || nz > hi) {
		luaL_error(L, range_err);
	}
	x = static_cast<MapInt>(nx);
	y = static_cast<MapInt>(ny);
	z = static_cast<MapInt>(nz);
}

lua_Number optional_integer(lua_State* L, int table, const char* name,
	lua_Number def, lua_Number lo, lua_Number hi)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return def;
	}
	if (!lua_isnumber(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const lua_Number v = lua_tonumber(L, -1);
	lua_pop(L, 1);
	if (v != std::floor(v) || v < lo || v > hi) {
		luaL_error(L, LERR_FIELD_OUT_OF_RANGE, name);
	}
	return v;
}

} // namespace

int absindex(lua_State* L, int index)
{
	return (index > 0 || index <= LUA_REGISTRYINDEX)
		? index
		: lua_gettop(L) + index + 1;
}

lua_Number field_number(lua_State* L, int index, const char* name)
{
	index = absindex(L, index);
	lua_getfield(L, index, name);
	if (!lua_isnumber(L, -1)) {
		return luaL_error(L, LERR_EXPECTED_VECTOR_FIELD, name);
	}
	const lua_Number v = lua_tonumber(L, -1);
	lua_pop(L, 1);
	return v;
}

int field_int(lua_State* L, int index, const char* name)
{
	index = absindex(L, index);
	lua_getfield(L, index, name);
	if (!lua_isnumber(L, -1)) {
		return luaL_error(L, LERR_EXPECTED_VECTOR_FIELD, name);
	}
	const int v = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return v;
}

WorldPos check_world_pos(lua_State* L, int index)
{
	WorldPos p {};
	check_map_xyz(L, index, p.x, p.y, p.z, LERR_WORLDPOS_OUT_OF_RANGE);
	return p;
}

BlockPos check_block_pos(lua_State* L, int index)
{
	BlockPos p {};
	check_map_xyz(L, index, p.x, p.y, p.z, LERR_BLOCKPOS_OUT_OF_RANGE);
	return p;
}

WorldPos check_named_pos(lua_State* L, int table, const char* name)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	if (!lua_istable(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const WorldPos pos = check_world_pos(L, -1);
	lua_pop(L, 1);
	return pos;
}

Vec3f check_vec3f(lua_State* L, int index)
{
	index = absindex(L, index);
	luaL_checktype(L, index, LUA_TTABLE);
	Vec3f p {
		static_cast<float>(field_number(L, index, "x")),
		static_cast<float>(field_number(L, index, "y")),
		static_cast<float>(field_number(L, index, "z")),
	};
	if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
		luaL_error(L, LERR_FIELD_OUT_OF_RANGE, "vector");
	}
	return p;
}

Vec3f check_named_vec3f(lua_State* L, int table, const char* name)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	if (!lua_istable(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const Vec3f pos = check_vec3f(L, -1);
	lua_pop(L, 1);
	return pos;
}

bool optional_bool(lua_State* L, int table, const char* name, bool def)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return def;
	}
	if (!lua_isboolean(L, -1)) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const auto v = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return static_cast<bool>(v);
}

std::string optional_string(lua_State* L, int table, const char* name)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return {};
	}
	if (lua_type(L, -1) != LUA_TSTRING) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	std::size_t len = 0;
	const char* s = lua_tolstring(L, -1, &len);
	std::string out(s, len);
	lua_pop(L, 1);
	return out;
}

bool copy_string_list(lua_State* L, int index, std::vector<std::string>& out)
{
	index = absindex(L, index);
	const int t = lua_type(L, index);
	if (t == LUA_TSTRING) {
		std::size_t n = 0;
		const char* s = lua_tolstring(L, index, &n);
		out.emplace_back(s, n);
		return true;
	}
	if (t != LUA_TTABLE) {
		return false;
	}
	const int n = static_cast<int>(lua_objlen(L, index));
	out.reserve(out.size() + static_cast<std::size_t>(n));
	for (int i = 1; i <= n; ++i) {
		lua_rawgeti(L, index, i);
		if (lua_type(L, -1) != LUA_TSTRING) {
			lua_pop(L, 1);
			return false;
		}
		std::size_t len = 0;
		const char* s = lua_tolstring(L, -1, &len);
		out.emplace_back(s, len);
		lua_pop(L, 1);
	}
	return true;
}

bool copy_named_string_list(lua_State* L, int table, const char* name,
	std::vector<std::string>& out)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	const bool ok = copy_string_list(L, -1, out);
	lua_pop(L, 1);
	return ok;
}

bool optional_named_string_list(lua_State* L, int table, const char* name,
	std::vector<std::string>& out)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return true;
	}
	const bool ok = copy_string_list(L, -1, out);
	lua_pop(L, 1);
	return ok;
}

void copy_number_list(lua_State* L, int index, std::vector<float>& out,
	const char* name)
{
	index = absindex(L, index);
	if (lua_type(L, index) != LUA_TTABLE) {
		luaL_error(L, LERR_EXPECTED_FIELD, name);
	}
	const int n = static_cast<int>(lua_objlen(L, index));
	out.reserve(out.size() + static_cast<std::size_t>(n));
	for (int i = 1; i <= n; ++i) {
		lua_rawgeti(L, index, i);
		if (!lua_isnumber(L, -1)) {
			lua_pop(L, 1);
			luaL_error(L, LERR_EXPECTED_FIELD, name);
		}
		const lua_Number v = lua_tonumber(L, -1);
		lua_pop(L, 1);
		if (!std::isfinite(v)) {
			luaL_error(L, LERR_FIELD_OUT_OF_RANGE, name);
		}
		out.push_back(static_cast<float>(v));
	}
}

void copy_named_number_list(lua_State* L, int table, const char* name,
	std::vector<float>& out)
{
	table = absindex(L, table);
	lua_getfield(L, table, name);
	copy_number_list(L, -1, out, name);
	lua_pop(L, 1);
}

std::uint16_t optional_u16(lua_State* L, int table, const char* name,
	std::uint16_t def, std::uint16_t lo, std::uint16_t hi)
{
	return static_cast<std::uint16_t>(optional_integer(L, table, name,
		static_cast<lua_Number>(def),
		static_cast<lua_Number>(lo),
		static_cast<lua_Number>(hi)));
}

std::uint32_t optional_u32(lua_State* L, int table, const char* name,
	std::uint32_t def, std::uint32_t lo, std::uint32_t hi)
{
	return static_cast<std::uint32_t>(optional_integer(L, table, name,
		static_cast<lua_Number>(def),
		static_cast<lua_Number>(lo),
		static_cast<lua_Number>(hi)));
}

void push_xyz(lua_State* L, int x, int y, int z)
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

void push_string_array(lua_State* L, const std::vector<std::string_view>& v)
{
	lua_createtable(L, static_cast<int>(v.size()), 0);
	int i = 1;
	for (std::string_view s : v) {
		lua_pushlstring(L, s.data(), s.size());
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

int push_table(lua_State* L, int narr, int nrec)
{
	lua_createtable(L, narr, nrec);
	return lua_gettop(L);
}

void set_number_field(lua_State* L, const char* name, lua_Number v)
{
	lua_pushnumber(L, v);
	lua_setfield(L, -2, name);
}

void set_number_field(lua_State* L, std::string_view name, lua_Number v)
{
	lua_pushlstring(L, name.data(), name.size());
	lua_pushnumber(L, v);
	lua_settable(L, -3);
}

void set_bool_field(lua_State* L, const char* name, bool v)
{
	lua_pushboolean(L, v);
	lua_setfield(L, -2, name);
}

void set_string_field(lua_State* L, const char* name, std::string_view v)
{
	lua_pushlstring(L, v.data(), v.size());
	lua_setfield(L, -2, name);
}

void set_pos_field(lua_State* L, const char* name, WorldPos p)
{
	push_xyz(L, p.x, p.y, p.z);
	lua_setfield(L, -2, name);
}

void set_pos_array_field(lua_State* L, const char* name,
	const std::vector<WorldPos>& v)
{
	push_pos_array(L, v);
	lua_setfield(L, -2, name);
}

void set_string_array_field(lua_State* L, const char* name,
	const std::vector<std::string_view>& v)
{
	push_string_array(L, v);
	lua_setfield(L, -2, name);
}

void set_block_array_field(lua_State* L, const char* name,
	const std::vector<BlockPos>& v)
{
	push_block_array(L, v);
	lua_setfield(L, -2, name);
}

void push_number_array(lua_State* L, const std::vector<float>& v)
{
	lua_createtable(L, static_cast<int>(v.size()), 0);
	int i = 1;
	for (float x : v) {
		lua_pushnumber(L, static_cast<lua_Number>(x));
		lua_rawseti(L, -2, i);
		++i;
	}
}

void set_number_array_field(lua_State* L, const char* name,
	const std::vector<float>& v)
{
	push_number_array(L, v);
	lua_setfield(L, -2, name);
}

void push_integer_array(lua_State* L, const std::vector<std::int32_t>& v)
{
	lua_createtable(L, static_cast<int>(v.size()), 0);
	int i = 1;
	for (std::int32_t x : v) {
		lua_pushinteger(L, static_cast<lua_Integer>(x));
		lua_rawseti(L, -2, i);
		++i;
	}
}

void set_integer_array_field(lua_State* L, const char* name,
	const std::vector<std::int32_t>& v)
{
	push_integer_array(L, v);
	lua_setfield(L, -2, name);
}

void set_field(lua_State* L, int table, const char* name)
{
	lua_setfield(L, absindex(L, table), name);
}

void set_cfunction(lua_State* L, const char* name, lua_CFunction fn)
{
	lua_pushcfunction(L, fn);
	lua_setfield(L, -2, name);
}

void dup_rawseti(lua_State* L, int array, int i)
{
	array = absindex(L, array);
	lua_pushvalue(L, -1);
	lua_rawseti(L, array, i);
}

void append_named_array(lua_State* L, int table, std::string_view name,
	int hint, int i)
{
	table = absindex(L, table);
	lua_pushlstring(L, name.data(), name.size());
	lua_rawget(L, table);
	if (lua_type(L, -1) == LUA_TNIL) {
		lua_pop(L, 1);
		lua_createtable(L, hint, 0);
		lua_pushlstring(L, name.data(), name.size());
		lua_pushvalue(L, -2);
		lua_rawset(L, table);
	}
	lua_insert(L, -2);
	lua_rawseti(L, -2, i);
	lua_pop(L, 1);
}

int push_job_id(lua_State* L, bool ok, std::uint64_t id, const char* fail)
{
	if (!ok) {
		lua_pushnil(L);
		lua_pushstring(L, fail);
		return 2;
	}
	lua_pushnumber(L, static_cast<lua_Number>(id));
	return 1;
}

} // namespace lua
} // namespace cpp
