#pragma once

// Find-clusters job package. Copy of the find_nodes pair: params, post()
// from the server thread, work on the worker, to_lua on poll, register_*
// for Lua fields, one call from luaopen_cpathfind, and the why/what/how
// on the Lua `suspended` vs JobReturn.suspend split.
//
// Stage 1 is find_common scan_area. Stages 2–3 live in cluster.hpp
// (cluster_hits, filter_clusters) and flood through floodfill.hpp.
// Lua copies nodenames as-is; name/group -> CID runs on the worker.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_find_clusters(lua_State* L);

} // namespace cpp
