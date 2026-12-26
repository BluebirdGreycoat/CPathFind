#include "logger.hpp"

#define BOOST_DLL_USE_STD_FS
#include <boost/dll/runtime_symbol_info.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <iterator>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace cpp {
namespace {

enum : unsigned {
	kLogTotal = 1,
	kLogPerSec = 2,
	kLogPerJob = 4,
	// Snapshot / high-water: print the last posted value in the
	// flush summary, not the sum of every line in the window.
	kLogGauge = 8,
};

struct LogField {
	std::uint32_t LogMetrics::* member;
	const char* name;
	unsigned flags;
};

constexpr LogField kLogFields[] = {
	{&LogMetrics::blocks_ingested, "blocks_ingested", kLogTotal | kLogPerSec},
	{&LogMetrics::blocks_dropped, "blocks_dropped", kLogTotal | kLogPerSec},
	{&LogMetrics::blocks_evicted, "blocks_evicted", kLogTotal | kLogPerSec},
	{&LogMetrics::blocks_refreshed, "blocks_refreshed", kLogTotal | kLogPerSec},
	{&LogMetrics::lifetime_pushes, "lifetime_pushes", kLogGauge},
	{&LogMetrics::lifetime_drops, "lifetime_drops", kLogGauge},
	{&LogMetrics::lifetime_evictions, "lifetime_evictions", kLogGauge},
	{&LogMetrics::lifetime_refreshes, "lifetime_refreshes", kLogGauge},
	{&LogMetrics::lifetime_pull_hits, "lifetime_pull_hits", kLogGauge},
	{&LogMetrics::lifetime_pull_misses, "lifetime_pull_misses", kLogGauge},
	{&LogMetrics::blocks_cached, "blocks_cached", kLogGauge},
	{&LogMetrics::blocks_high_water, "blocks_high_water", kLogGauge},
	{&LogMetrics::extras_cached, "extras_cached", kLogGauge},
	{&LogMetrics::janitor_pending, "janitor_pending", kLogGauge},
	{&LogMetrics::janitor_inflight, "janitor_inflight", kLogGauge},
	{&LogMetrics::jobs, "jobs", kLogTotal | kLogPerSec},
	{&LogMetrics::mapblocks, "mapblocks", kLogTotal | kLogPerJob},
	{&LogMetrics::parks, "parks", kLogTotal | kLogPerJob},
	{&LogMetrics::need, "need", kLogTotal | kLogPerJob},
	{&LogMetrics::ms, "ms", kLogTotal | kLogPerJob},
	{&LogMetrics::work_ms, "work_ms", kLogTotal | kLogPerJob},
	{&LogMetrics::hits, "hits", kLogTotal | kLogPerJob},
	{&LogMetrics::misses, "misses", kLogTotal | kLogPerJob},
	{&LogMetrics::cache_hits, "cache_hits", kLogTotal | kLogPerJob},
	{&LogMetrics::cache_misses, "cache_misses", kLogTotal | kLogPerJob},
	{&LogMetrics::last_hits, "last_hits", kLogTotal | kLogPerJob},
	{&LogMetrics::open, "open", kLogTotal | kLogPerJob},
	{&LogMetrics::closed, "closed", kLogTotal | kLogPerJob},
	{&LogMetrics::heap, "heap", kLogTotal | kLogPerJob},
	{&LogMetrics::expansions, "expansions",
		kLogTotal | kLogPerSec | kLogPerJob},
	{&LogMetrics::path_len, "path_len", kLogTotal | kLogPerJob},
	{&LogMetrics::scanned, "scanned", kLogTotal | kLogPerSec | kLogPerJob},
	{&LogMetrics::matches, "matches", kLogTotal | kLogPerSec | kLogPerJob},
	{&LogMetrics::skipped, "skipped", kLogTotal | kLogPerJob},
	{&LogMetrics::clusters, "clusters", kLogTotal | kLogPerJob},
	{&LogMetrics::candidates, "candidates", kLogTotal | kLogPerJob},
};

const char* message_name(LogMessage msg)
{
	switch (msg) {
	case LogMessage::BlocksIngested:
		return "BlocksIngested";
	case LogMessage::BlocksDropped:
		return "BlocksDropped";
	case LogMessage::BlocksEvicted:
		return "BlocksEvicted";
	case LogMessage::JobComplete:
		return "JobComplete";
	}
	return "Unknown";
}

void append_metrics(std::ostream& os, const LogMetrics& m)
{
	for (const auto& f : kLogFields) {
		const std::uint32_t v = m.*(f.member);
		if (v != 0) {
			os << "  " << f.name << "=" << v;
		}
	}
}

void append_rate(std::ostream& os, const char* name, double value)
{
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%.3f", value);
	os << "  " << name << "=" << buf;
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

void apply_log_metric(LogMetrics* m, std::string_view key,
	std::uint32_t value)
{
	if (!m) {
		return;
	}
	for (const auto& f : kLogFields) {
		if (key == f.name) {
			m->*(f.member) = value;
			return;
		}
	}
}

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
	std::uint64_t sum[std::size(kLogFields)] {};
	std::uint32_t last[std::size(kLogFields)] {};
	for (const auto& e : batch) {
		append_wall(os, e.wall);
		os << "  " << message_name(e.message);
		append_metrics(os, e.metrics);
		os << '\n';
		for (std::size_t i = 0; i < std::size(kLogFields); ++i) {
			const std::uint32_t v = e.metrics.*(kLogFields[i].member);
			sum[i] += v;
			last[i] = v;
		}
	}
	append_wall(os, std::chrono::system_clock::now());
	os << "  flush";
	std::uint64_t jobs = 0;
	for (std::size_t i = 0; i < std::size(kLogFields); ++i) {
		if (kLogFields[i].member == &LogMetrics::jobs) {
			jobs = sum[i];
			break;
		}
	}
	const double secs = std::chrono::duration<double>(elapsed).count();
	for (std::size_t i = 0; i < std::size(kLogFields); ++i) {
		const auto& f = kLogFields[i];
		if (f.flags & kLogGauge) {
			if (last[i] != 0) {
				os << "  " << f.name << "=" << last[i];
			}
			continue;
		}
		if (sum[i] == 0) {
			continue;
		}
		if (f.flags & kLogTotal) {
			os << "  " << f.name << "=" << sum[i];
		}
		if ((f.flags & kLogPerSec) && secs > 0.0) {
			char name[64];
			std::snprintf(name, sizeof(name), "%s_per_sec", f.name);
			append_rate(os, name, static_cast<double>(sum[i]) / secs);
		}
		if ((f.flags & kLogPerJob) && jobs > 0) {
			char name[64];
			std::snprintf(name, sizeof(name), "%s_per_job", f.name);
			append_rate(os, name, static_cast<double>(sum[i])
				/ static_cast<double>(jobs));
		}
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
