#pragma once

// Dijkstra pathfind job package. Copy of the echo pair: params, post() from
// the server thread, work on the worker, to_lua on poll, register_* for Lua
// fields, one call from luaopen_cpathfind, and the why/what/how on the Lua
// `suspended` vs JobReturn.suspend split.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_dijkstra(lua_State* L);

} // namespace cpp
