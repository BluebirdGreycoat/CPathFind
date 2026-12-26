#pragma once

#include "cid.hpp"

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>

namespace cpp {

// Session heap objects live in library.cpp. Destroy order is always
// Worker, Ingest, Map, CID, Logger so join cannot race ingest/map/CID
// teardown and remaining posts can still flush.

// Defaults match kWorkerThreadCount and kDefaultEvictAge. cid is heap
// because CidLoadData is several MB.
struct LibraryInit {
	std::size_t thread_count = 2;
	std::chrono::seconds evict_age {std::chrono::minutes(30)};
	std::unique_ptr<CidLoadData> cid;
	std::string log_output;
};

void init_library(LibraryInit&& init);
void shutdown_library();
bool library_ready();

} // namespace cpp
