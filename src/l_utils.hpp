#pragma once

// Shared Lua C stack helpers. Server-thread only (lua_*).

#include "aabb.hpp"
#include "mapblock.hpp"

extern "C" {
#include <lua.h>
}

#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cpp {
namespace lua {

int absindex(lua_State* L, int index);

lua_Number field_number(lua_State* L, int index, const char* name);
int field_int(lua_State* L, int index, const char* name);

WorldPos check_world_pos(lua_State* L, int index);
BlockPos check_block_pos(lua_State* L, int index);
WorldPos check_named_pos(lua_State* L, int table, const char* name);
Vec3f check_vec3f(lua_State* L, int index);
Vec3f check_named_vec3f(lua_State* L, int table, const char* name);

bool optional_bool(lua_State* L, int table, const char* name, bool def);

// Nil/missing yields empty. Wrong type raises.
std::string optional_string(lua_State* L, int table, const char* name);

// String or dense 1-based string array at index. False on any other
// type (including nil) or a non-string array slot. Does not luaL_error;
// find-nodes jobs report that as stats.error "API misuse".
bool copy_string_list(lua_State* L, int index, std::vector<std::string>& out);
bool copy_named_string_list(lua_State* L, int table, const char* name,
	std::vector<std::string>& out);
// Nil/missing leaves out empty and returns true. Present string or
// dense string array copies. Wrong type returns false (no luaL_error).
bool optional_named_string_list(lua_State* L, int table, const char* name,
	std::vector<std::string>& out);

// Dense 1-based number array. Wrong type, non-number slot, or
// non-finite raises luaL_error. Does not pop the value at index.
void copy_number_list(lua_State* L, int index, std::vector<float>& out,
	const char* name);
void copy_named_number_list(lua_State* L, int table, const char* name,
	std::vector<float>& out);

std::uint16_t optional_u16(lua_State* L, int table, const char* name,
	std::uint16_t def, std::uint16_t lo, std::uint16_t hi);
std::uint32_t optional_u32(lua_State* L, int table, const char* name,
	std::uint32_t def, std::uint32_t lo, std::uint32_t hi);

void push_xyz(lua_State* L, int x, int y, int z);
void push_pos_array(lua_State* L, const std::vector<WorldPos>& v);
void push_string_array(lua_State* L, const std::vector<std::string_view>& v);
void push_block_array(lua_State* L, const std::vector<BlockPos>& v);
void push_number_array(lua_State* L, const std::vector<float>& v);
void push_integer_array(lua_State* L, const std::vector<std::int32_t>& v);
int push_table(lua_State* L, int narr, int nrec);

void set_number_field(lua_State* L, const char* name, lua_Number v);
void set_number_field(lua_State* L, std::string_view name, lua_Number v);
void set_bool_field(lua_State* L, const char* name, bool v);
void set_string_field(lua_State* L, const char* name, std::string_view v);
void set_pos_field(lua_State* L, const char* name, WorldPos p);
void set_pos_array_field(lua_State* L, const char* name,
	const std::vector<WorldPos>& v);
void set_string_array_field(lua_State* L, const char* name,
	const std::vector<std::string_view>& v);
void set_block_array_field(lua_State* L, const char* name,
	const std::vector<BlockPos>& v);
void set_number_array_field(lua_State* L, const char* name,
	const std::vector<float>& v);
void set_integer_array_field(lua_State* L, const char* name,
	const std::vector<std::int32_t>& v);
void set_field(lua_State* L, int table, const char* name);
void set_cfunction(lua_State* L, const char* name, lua_CFunction fn);
int push_job_id(lua_State* L, bool ok, std::uint64_t id, const char* fail);

// Duplicate the top value into array[i]; the original stays on the stack.
void dup_rawseti(lua_State* L, int array, int i);
// Pop the top value into table[name][i], creating table[name] as an
// array of `hint` if missing.
void append_named_array(lua_State* L, int table, std::string_view name,
	int hint, int i);

} // namespace lua
} // namespace cpp
