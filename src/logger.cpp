#include "logger.hpp"

#define BOOST_DLL_USE_STD_FS
#include <boost/dll/runtime_symbol_info.hpp>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <ostream>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace cpp {
namespace {

const char* message_name(LogMessage msg)
{
	switch (msg) {
	case LogMessage::BlocksIngested:
		return "BlocksIngested";
	}
	return "Unknown";
}

void append_metrics(std::ostream& os, const LogMetrics& m)
{
	if (m.blocks_ingested != 0) {
		os << "  blocks_ingested=" << m.blocks_ingested;
	}
}

void append_wall(std::ostream& os,
	std::chrono::system_clock::time_point tp)
{
	const auto t = std::chrono::system_clock::to_time_t(tp);
	auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
		tp - std::chrono::system_clock::from_time_t(t)).count();
	if (ms < 0) {
		ms += 1000;
	}
	std::tm local {};
	localtime_r(&t, &local);
	char buf[80];
	std::snprintf(buf, sizeof(buf),
		"%04d-%02d-%02d %02d:%02d:%02d.%03d",
		local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
		local.tm_hour, local.tm_min, local.tm_sec,
		static_cast<int>(ms));
	os << buf;
}

} // namespace

std::string default_log_path()
{
	std::error_code ec;
	auto so = boost::dll::this_line_location(ec);
	if (ec || so.empty()) {
		return {};
	}
	so.replace_extension(".log");
	return so.string();
}

Logger::Logger(std::string path)
{
	last_flush_ = std::chrono::steady_clock::now();
	if (path.empty()) {
		return;
	}
	file_.open(path, std::ios::out | std::ios::app);
}

Logger::~Logger()
{
	flush_if(true);
}

void Logger::write(LogMessage msg, const LogMetrics& metrics)
{
	{
		std::lock_guard<std::mutex> lock(buffer_mu_);
		buffer_.push_back(Entry {
			std::chrono::system_clock::now(),
			msg,
			metrics,
		});
	}
	flush_if(false);
}

void Logger::maybe_flush()
{
	flush_if(false);
}

// Copy the buffer, format off-lock, then write the file in one batch.
//
// Why: posts come from the server thread (ingest) and later from worker
// threads (job stats). Formatting under the buffer lock would stall
// every writer for the whole batch. The file lock is a second mutex so
// a flush cannot hold up new posts while it waits on disk.
//
// What: buffer_mu_ guards buffer_ and last_flush_. file_mu_ guards
// file_. Flush copies, clears, and stamps last_flush_ under the buffer
// lock, then formats, then writes under the file lock. The two mutexes
// are never held together.
//
// How: write() and maybe_flush() flush at kLogFlushCount or when
// kLogFlushInterval has elapsed. The destructor always flushes. emit
// skips the write if the file failed to open.
void Logger::flush_if(bool force)
{
	std::vector<Entry> batch;
	std::chrono::steady_clock::duration elapsed {};
	{
		std::lock_guard<std::mutex> lock(buffer_mu_);
		const auto now = std::chrono::steady_clock::now();
		if (buffer_.empty()) {
			return;
		}
		if (!force && buffer_.size() < kLogFlushCount
				&& now - last_flush_ <= kLogFlushInterval) {
			return;
		}
		batch = buffer_;
		buffer_.clear();
		elapsed = now - last_flush_;
		last_flush_ = now;
	}
	emit(std::move(batch), elapsed);
}

void Logger::emit(std::vector<Entry> batch,
	std::chrono::steady_clock::duration elapsed)
{
	std::ostringstream os;
	std::uint64_t blocks = 0;
	for (const auto& e : batch) {
		append_wall(os, e.wall);
		os << "  " << message_name(e.message);
		append_metrics(os, e.metrics);
		os << '\n';
		blocks += e.metrics.blocks_ingested;
	}
	append_wall(os, std::chrono::system_clock::now());
	os << "  flush  blocks_ingested=" << blocks;
	const double secs = std::chrono::duration<double>(elapsed).count();
	if (secs > 0.0) {
		char rate[32];
		std::snprintf(rate, sizeof(rate), "%.3f",
			static_cast<double>(blocks) / secs);
		os << "  blocks_ingested_per_sec=" << rate;
	}
	os << '\n';
	const std::string text = os.str();
	std::lock_guard<std::mutex> lock(file_mu_);
	if (!file_.is_open()) {
		return;
	}
	file_ << text;
	file_.flush();
}

} // namespace cpp
