#include "library.hpp"
#include "map_ingest.hpp"
#include "map_manager.hpp"
#include "worker.hpp"

#include <memory>
#include <utility>

namespace cpp {
namespace {

// Definition order CID, Map, Ingest, Worker so atexit runs ~Worker,
// ~Ingest, ~Map, ~CID if Lua never called shutdown.
std::unique_ptr<CidLibrary> g_cid;
std::unique_ptr<MapManager> g_map;
std::unique_ptr<MapIngest> g_ingest;
std::unique_ptr<WorkerManager> g_worker;

} // namespace

// Session pointers.
//
// Why: Host Game leave and a dirty server crash both leave the .so
// mapped. Meyer static objects cannot be rebuilt. Heap unique_ptrs
// reset, then init constructs a new session.
//
// What: shutdown_library() joins workers first, then drops ingest wait
// maps, the map cache, and CID tables. init_library() always shutdowns,
// then allocates CID, Map, Ingest, Worker. library_ready() is all four.
//
// How: Lua initialize parses CID before this runs so a bad table
// leaves the previous session intact. Workers only exist after CID
// is published. Ingest dies after join so it cannot resume into a
// dead pool; Map dies after Ingest so push_blocks cannot notify it.
void shutdown_library()
{
	g_worker.reset();
	g_ingest.reset();
	g_map.reset();
	g_cid.reset();
}

void init_library(std::size_t thread_count, std::chrono::seconds evict_age,
	CidLoadData&& cid)
{
	shutdown_library();
	g_cid = std::make_unique<CidLibrary>(std::move(cid));
	g_map = std::make_unique<MapManager>(evict_age);
	g_ingest = std::make_unique<MapIngest>();
	g_worker = std::make_unique<WorkerManager>(thread_count);
}

bool library_ready()
{
	return g_worker && g_cid && g_map && g_ingest;
}

CidLibrary& CidLibrary::instance()
{
	return *g_cid;
}

MapManager& MapManager::instance()
{
	return *g_map;
}

MapIngest& MapIngest::instance()
{
	return *g_ingest;
}

MapIngest* MapIngest::try_instance()
{
	return g_ingest.get();
}

WorkerManager& WorkerManager::instance()
{
	return *g_worker;
}

} // namespace cpp
