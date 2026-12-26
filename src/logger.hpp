#pragma once

// Batched health metrics. Callers post an enum plus counters; the
// logger formats text only when flushing to the log file.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cpp {

constexpr std::size_t kLogFlushCount = 1024;
constexpr auto kLogFlushInterval = std::chrono::seconds(60);

enum class LogMessage : std::uint8_t {
	BlocksIngested,
	BlocksDropped,
	BlocksEvicted,
	JobComplete,
};

struct LogMetrics {
	std::uint32_t blocks_ingested = 0;
	std::uint32_t blocks_dropped = 0;
	std::uint32_t blocks_evicted = 0;
	std::uint32_t blocks_refreshed = 0;
	std::uint32_t lifetime_pushes = 0;
	std::uint32_t lifetime_drops = 0;
	std::uint32_t lifetime_evictions = 0;
	std::uint32_t lifetime_refreshes = 0;
	std::uint32_t lifetime_pull_hits = 0;
	std::uint32_t lifetime_pull_misses = 0;
	std::uint32_t blocks_cached = 0;
	std::uint32_t blocks_high_water = 0;
	std::uint32_t extras_cached = 0;
	std::uint32_t janitor_pending = 0;
	std::uint32_t janitor_inflight = 0;
	std::uint32_t jobs = 0;
	std::uint32_t mapblocks = 0;
	std::uint32_t parks = 0;
	std::uint32_t need = 0;
	std::uint32_t ms = 0;
	std::uint32_t work_ms = 0;
	std::uint32_t hits = 0;
	std::uint32_t misses = 0;
	std::uint32_t cache_hits = 0;
	std::uint32_t cache_misses = 0;
	std::uint32_t last_hits = 0;
	std::uint32_t open = 0;
	std::uint32_t closed = 0;
	std::uint32_t heap = 0;
	std::uint32_t expansions = 0;
	std::uint32_t path_len = 0;
	std::uint32_t scanned = 0;
	std::uint32_t matches = 0;
	std::uint32_t skipped = 0;
	std::uint32_t clusters = 0;
	std::uint32_t candidates = 0;
};

void apply_log_metric(LogMetrics* m, std::string_view key,
	std::uint32_t value);

class Logger {
public:
	static Logger& instance();
	static Logger* try_instance();

	explicit Logger(std::string path);
	~Logger();
	Logger(const Logger&) = delete;
	Logger& operator=(const Logger&) = delete;

	void write(LogMessage msg, const LogMetrics& metrics);
	void maybe_flush();

private:
	struct Entry {
		std::chrono::system_clock::time_point wall {};
		LogMessage message {};
		LogMetrics metrics {};
	};

	void flush_if(bool force);
	void emit(std::vector<Entry> batch,
		std::chrono::steady_clock::duration elapsed);

	std::mutex buffer_mu_;
	std::vector<Entry> buffer_;
	std::chrono::steady_clock::time_point last_flush_ {};

	std::mutex file_mu_;
	std::ofstream file_;
};

void write_log(LogMessage msg, const LogMetrics& metrics);
std::string default_log_path();

} // namespace cpp
