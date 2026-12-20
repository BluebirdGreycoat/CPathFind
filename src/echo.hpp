#pragma once

// PoC echo job. Copy this pair (echo.hpp / echo.cpp) when adding a real job:
// params struct, post() from the server thread, work on the worker, to_lua on
// poll, register_* for Lua fields, one call from luaopen_cpathfind, and keep
// the why/what/how on the Lua `suspended` vs JobReturn.suspend split.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_echo(lua_State* L);

} // namespace cpp
