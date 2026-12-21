#pragma once

// Shared Lua C stack helpers. Server-thread only (lua_*).

#include "mapblock.hpp"

extern "C" {
#include <lua.h>
}

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace cpp {

int absindex(lua_State* L, int index);

lua_Number field_number(lua_State* L, int index, const char* name);
int field_int(lua_State* L, int index, const char* name);

WorldPos check_world_pos(lua_State* L, int index);
BlockPos check_block_pos(lua_State* L, int index);
WorldPos check_named_pos(lua_State* L, int table, const char* name);

bool optional_bool(lua_State* L, int table, const char* name, bool def);

// String or dense 1-based string array at index. False on any other
// type (including nil) or a non-string array slot. Does not luaL_error;
// find-nodes jobs report that as stats.error "API misuse".
bool copy_string_list(lua_State* L, int index, std::vector<std::string>& out);
bool copy_named_string_list(lua_State* L, int table, const char* name,
	std::vector<std::string>& out);

std::uint16_t optional_u16(lua_State* L, int table, const char* name,
	std::uint16_t def, std::uint16_t lo, std::uint16_t hi);
std::uint32_t optional_u32(lua_State* L, int table, const char* name,
	std::uint32_t def, std::uint32_t lo, std::uint32_t hi);

void push_xyz(lua_State* L, int x, int y, int z);
void push_pos_array(lua_State* L, const std::vector<WorldPos>& v);
void push_block_array(lua_State* L, const std::vector<BlockPos>& v);

void set_number_field(lua_State* L, const char* name, lua_Number v);
void set_cfunction(lua_State* L, const char* name, lua_CFunction fn);
int push_job_id(lua_State* L, bool ok, std::uint64_t id, const char* fail);

} // namespace cpp
