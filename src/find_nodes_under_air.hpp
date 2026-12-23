#pragma once

// Find-nodes-in-area-under-air job package. Copy of the find_nodes pair:
// params, post() from the server thread, work on the worker, to_lua on
// poll, register_* for Lua fields, one call from luaopen_cpathfind, and
// the why/what/how on the Lua `suspended` vs JobReturn.suspend split.
//
// Scan and result to_lua live in find_common. This package replaces
// NeighborPredicate with UnderAir and extends the ensure cuboid by one
// node in +Y. Lua
// copies nodenames as-is; name/group -> CID runs on the worker.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_find_nodes_under_air(lua_State* L);

} // namespace cpp
