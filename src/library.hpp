#pragma once

#include "cid.hpp"

#include <chrono>
#include <cstddef>

namespace cpp {

// Session heap objects live in library.cpp. Destroy order is always
// Worker, Ingest, Map, CID so join cannot race ingest/map/CID teardown.
void init_library(std::size_t thread_count, std::chrono::seconds evict_age,
	CidLoadData&& cid);
void shutdown_library();
bool library_ready();

} // namespace cpp
