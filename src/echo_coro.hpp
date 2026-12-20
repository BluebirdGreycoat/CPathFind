#pragma once

// Stackful-coroutine echo PoC. Copy of the echo pair: params, post() from
// the server thread, work on the worker, to_lua on poll, register_* for Lua
// fields, one call from luaopen_cpathfind, and the why/what/how on the Lua
// `suspended` vs JobReturn.suspend split. suspends lives on the coroutine
// stack across yield(); WorkerManager is unchanged.

struct lua_State;

namespace cpp {

// Module table must be at stack top. Adds this package's Lua fields.
void register_echo_coro(lua_State* L);

} // namespace cpp
