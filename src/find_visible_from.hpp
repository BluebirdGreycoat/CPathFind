#pragma once

// Find-visible-from job package. Copy of the find_nodes pair: params,
// post() from the server thread, work on the worker, to_lua on poll,
// register_* for Lua fields, one call from luaopen_cpathfind, and the
// why/what/how on the Lua `suspended` vs JobReturn.suspend split.
//
// Stage 1 is find_common scan_area. Stage 2 emits center or culled
// face origins. Stage 3 is nested DDA LOS (Extra mips when present;
// Extra-null is per-voxel occ()). open_nodes / closed_nodes strip
// Extra and use OverrideBoxes when either list has CIDs. Lua
// copies nodenames as-is; name/group -> CID runs on the worker.
// Optional want_names fills result.names from CidLibrary::name
// (registered nodenames, not group query strings).

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_find_visible_from(lua_State* L);

} // namespace cpp
