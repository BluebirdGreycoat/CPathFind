#pragma once

// Find-nodes-adjacent job package. Copy of the find_nodes pair: params,
// post() from the server thread, work on the worker, to_lua on poll,
// register_* for Lua fields, one call from luaopen_cpathfind, and the
// why/what/how on the Lua `suspended` vs JobReturn.suspend split.
//
// Scan and result to_lua live in find_common. This package replaces
// NeighborPredicate with Adjacent and grows the ensure cuboid by one
// node on all six sides.
// Lua copies nodenames and nearby as-is; name/group -> CID runs on the
// worker.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_find_nodes_adjacent(lua_State* L);

} // namespace cpp
