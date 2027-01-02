#pragma once

// Bulk-raycast job package. Copy of the find_visible_from pair: params,
// post() from the server thread, work on the worker, to_lua on poll,
// register_* for Lua fields, one call from luaopen_cpathfind.
// Independent origin+direction rays. Missing mapblocks park; there is
// no covering AABB ensure. Lua copies the flat rays array; direction
// normalize runs on the worker. directions_are_positions treats packed
// dx,dy,dz as world endpoints; max travel is |endpoint-origin|.
// open_nodes / closed_nodes are optional nodename lists; Extra-null
// OverrideBoxes occupancy when either list has CIDs.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_bulk_raycast(lua_State* L);

} // namespace cpp
