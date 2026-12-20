#pragma once

#include "mapblock.hpp"

#include <cstdint>
#include <cstddef>
#include <vector>

struct lua_State;

namespace cpp {

void push_xyz(lua_State* L, std::int16_t x, std::int16_t y, std::int16_t z);
void push_pos_array(lua_State* L, const std::vector<WorldPos>& v);
void push_block_array(lua_State* L, const std::vector<BlockPos>& v);

} // namespace cpp
