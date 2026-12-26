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
