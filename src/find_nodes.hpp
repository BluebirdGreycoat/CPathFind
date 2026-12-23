#pragma once

// Find-nodes-in-area job package. Copy of the echo_coro pair: params, post()
// from the server thread, work on the worker, to_lua on poll, register_*
// for Lua fields, one call from luaopen_cpathfind, and the why/what/how on
// the Lua `suspended` vs JobReturn.suspend split.
//
// Scan and result to_lua live in find_common. Copy this package for later
// "find nodes under conditions" jobs: reuse find_common and pass a
// NeighborPredicate from neighbor_predicates.hpp.
// Lua copies nodenames as-is; name/group -> CID runs on the worker.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_find_nodes(lua_State* L);

} // namespace cpp
