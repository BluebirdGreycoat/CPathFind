#pragma once

// Find-walkable-surfaces job package. Copy of the find_nodes pair:
// params, post() from the server thread, work on the worker, to_lua on
// poll, register_* for Lua fields, one call from luaopen_cpathfind, and
// the why/what/how on the Lua `suspended` vs JobReturn.suspend split.
//
// Scan lives in find_common. This package passes MatchWalkable and
// WalkableSurface, grows the ensure cuboid by body XZ/height, and
// returns a positions envelope instead of nodes/groups.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_find_walkable_surfaces(lua_State* L);

} // namespace cpp
