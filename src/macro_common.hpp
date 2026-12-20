#pragma once

#include "lua_errors.hpp"

#define CPATHFIND_LIBRARY_CHECK(_L) \
	if (WorkerManager::instance().closed()) { \
		lua_pushnil(_L); \
		lua_pushliteral(_L, LERR_NOT_INITIALIZED); \
		return 2; \
	} do {} while(false)
