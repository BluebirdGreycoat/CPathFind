#pragma once

#include "library.hpp"
#include "lua_errors.hpp"

#define CPATHFIND_LIBRARY_CHECK(_L) \
	if (!library_ready()) { \
		lua_pushnil(_L); \
		lua_pushliteral(_L, LERR_NOT_INITIALIZED); \
		return 2; \
	} do {} while(false)
