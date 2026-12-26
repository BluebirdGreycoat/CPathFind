#include <boost/test/unit_test.hpp>

#include "logger.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace {

std::string slurp(const std::filesystem::path& path)
{
	std::ifstream in(path);
	return std::string(std::istreambuf_iterator<char>(in),
		std::istreambuf_iterator<char>());
}

struct TempLog {
	std::filesystem::path path;

	explicit TempLog(const char* name)
		: path(std::filesystem::temp_directory_path() / name)
	{
		std::filesystem::remove(path);
	}

	~TempLog()
	{
		std::error_code ec;
		std::filesystem::remove(path, ec);
	}
};

} // namespace

BOOST_AUTO_TEST_CASE(logger_flush_on_destroy)
{
	TempLog tmp("cpathfind_logger_destroy.log");
	{
		cpp::Logger log(tmp.path.string());
		cpp::LogMetrics m;
		m.blocks_ingested = 16;
		log.write(cpp::LogMessage::BlocksIngested, m);
		m.blocks_ingested = 4;
		log.write(cpp::LogMessage::BlocksIngested, m);
	}
	const std::string text = slurp(tmp.path);
	BOOST_TEST(text.find("BlocksIngested") != std::string::npos);
	BOOST_TEST(text.find("blocks_ingested=16") != std::string::npos);
	BOOST_TEST(text.find("blocks_ingested=4") != std::string::npos);
	BOOST_TEST(text.find("flush  blocks_ingested=20") != std::string::npos);
	BOOST_TEST(text.find("blocks_ingested_per_sec=") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(logger_flush_at_count)
{
	TempLog tmp("cpathfind_logger_count.log");
	{
		cpp::Logger log(tmp.path.string());
		cpp::LogMetrics m;
		m.blocks_ingested = 1;
		for (std::size_t i = 0; i < cpp::kLogFlushCount; ++i) {
			log.write(cpp::LogMessage::BlocksIngested, m);
		}
		const std::string text = slurp(tmp.path);
		BOOST_TEST(!text.empty());
		BOOST_TEST(text.find("flush  blocks_ingested=1024")
			!= std::string::npos);
	}
}

BOOST_AUTO_TEST_CASE(logger_job_complete_flush)
{
	TempLog tmp("cpathfind_logger_jobs.log");
	{
		cpp::Logger log(tmp.path.string());
		cpp::LogMetrics a;
		a.jobs = 1;
		a.mapblocks = 4;
		a.ms = 100;
		a.scanned = 50;
		a.expansions = 20;
		log.write(cpp::LogMessage::JobComplete, a);
		cpp::LogMetrics b;
		b.jobs = 1;
		b.mapblocks = 6;
		b.ms = 300;
		b.scanned = 150;
		b.expansions = 80;
		log.write(cpp::LogMessage::JobComplete, b);
	}
	const std::string text = slurp(tmp.path);
	BOOST_TEST(text.find("JobComplete") != std::string::npos);
	BOOST_TEST(text.find("flush  jobs=2") != std::string::npos);
	BOOST_TEST(text.find("jobs_per_sec=") != std::string::npos);
	BOOST_TEST(text.find("mapblocks=10") != std::string::npos);
	BOOST_TEST(text.find("mapblocks_per_job=5.000") != std::string::npos);
	BOOST_TEST(text.find("ms=400") != std::string::npos);
	BOOST_TEST(text.find("ms_per_job=200.000") != std::string::npos);
	BOOST_TEST(text.find("scanned=200") != std::string::npos);
	BOOST_TEST(text.find("scanned_per_sec=") != std::string::npos);
	BOOST_TEST(text.find("scanned_per_job=100.000") != std::string::npos);
	BOOST_TEST(text.find("expansions=100") != std::string::npos);
	BOOST_TEST(text.find("expansions_per_job=50.000") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(apply_log_metric_maps_stats_keys)
{
	cpp::LogMetrics m;
	cpp::apply_log_metric(&m, "mapblocks", 3);
	cpp::apply_log_metric(&m, "work_ms", 12);
	cpp::apply_log_metric(&m, "lifetime_pushes", 7);
	cpp::apply_log_metric(&m, "unknown", 9);
	BOOST_TEST(m.mapblocks == 3);
	BOOST_TEST(m.work_ms == 12);
	BOOST_TEST(m.lifetime_pushes == 7);
	BOOST_TEST(m.jobs == 0);
}

BOOST_AUTO_TEST_CASE(logger_cache_gauges_use_last)
{
	TempLog tmp("cpathfind_logger_cache.log");
	{
		cpp::Logger log(tmp.path.string());
		cpp::LogMetrics a;
		a.blocks_ingested = 16;
		a.lifetime_pushes = 16;
		a.blocks_cached = 16;
		a.blocks_high_water = 16;
		log.write(cpp::LogMessage::BlocksIngested, a);
		cpp::LogMetrics b;
		b.blocks_dropped = 4;
		b.lifetime_pushes = 16;
		b.lifetime_drops = 4;
		b.blocks_cached = 12;
		b.blocks_high_water = 16;
		log.write(cpp::LogMessage::BlocksDropped, b);
		cpp::LogMetrics c;
		c.blocks_evicted = 2;
		c.lifetime_pushes = 16;
		c.lifetime_drops = 4;
		c.lifetime_evictions = 2;
		c.blocks_cached = 10;
		c.blocks_high_water = 16;
		log.write(cpp::LogMessage::BlocksEvicted, c);
	}
	const std::string text = slurp(tmp.path);
	BOOST_TEST(text.find("BlocksDropped") != std::string::npos);
	BOOST_TEST(text.find("BlocksEvicted") != std::string::npos);
	BOOST_TEST(text.find("flush  blocks_ingested=16") != std::string::npos);
	BOOST_TEST(text.find("blocks_dropped=4") != std::string::npos);
	BOOST_TEST(text.find("blocks_evicted=2") != std::string::npos);
	BOOST_TEST(text.find("lifetime_pushes=48") == std::string::npos);
	BOOST_TEST(text.find("blocks_high_water=48") == std::string::npos);
	BOOST_TEST(text.find("blocks_cached=38") == std::string::npos);
	BOOST_TEST(text.find("lifetime_pushes=16") != std::string::npos);
	BOOST_TEST(text.find("blocks_high_water=16") != std::string::npos);
	BOOST_TEST(text.find("blocks_cached=10") != std::string::npos);
	BOOST_TEST(text.find("lifetime_drops=4") != std::string::npos);
	BOOST_TEST(text.find("lifetime_evictions=2") != std::string::npos);
}
