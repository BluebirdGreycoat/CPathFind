#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct lua_State;

namespace cpp {

using JobId = std::uint64_t;

// Default when Lua omits cpathfind.THREAD_COUNT or the value is invalid.
constexpr std::size_t kWorkerThreadCount = 2;

struct JobReturn {
	bool suspend = false;
};

struct PostStatus {
	bool success = false;
	JobId job_id = 0;
};

struct JobItem {
	using ParamsPtr = std::unique_ptr<void, void(*)(void*)>;
	// The params structs MUST be heap-stable objects.
	ParamsPtr params {nullptr, +[](void*) {}};
	std::function<JobReturn(void* params, JobId id)> work;
	JobId id = 0;
};

struct JobResult {
	using PayloadPtr = std::unique_ptr<void, void(*)(void*)>;
	PayloadPtr payload {nullptr, +[](void*) {}};
	std::function<void(lua_State* L, void* payload)> to_lua;
	JobId job_id = 0;
};

// This class is a Meyer Singleton.
class WorkerManager {
public:
	static WorkerManager& instance();

	void start(std::size_t thread_count = kWorkerThreadCount);
	void stop();
	bool closed() const;

	template<typename T>
	PostStatus post_job(std::unique_ptr<T> params,
		JobReturn (*fn)(T&, JobId));

	PostStatus resume_job(JobId id);

	// A single job may `post_result` multiple times if it's doing long-running
	// work that can produce intermediate results.
	template<typename T, typename F>
	bool post_result(std::unique_ptr<T> payload, F fn);

	std::vector<JobResult> drain_results();

private:
	WorkerManager() = default;
	WorkerManager(const WorkerManager&) = delete;
	WorkerManager& operator=(const WorkerManager&) = delete;

	void loop();
	void settle_after_work(JobItem job, JobReturn jr);

	std::atomic<bool> closed_ {false};
	std::atomic<bool> started_ {false};
	std::atomic<JobId> next_id_ {1};
	std::size_t thread_count_ = kWorkerThreadCount;
	std::vector<std::thread> threads_;

	static thread_local JobId current_job_id_;

	std::mutex jobs_mu_;
	std::condition_variable jobs_cv_;
	std::queue<JobItem> jobs_;
	std::unordered_map<JobId, JobItem> parked_;
	std::unordered_set<JobId> pending_resume_;
	std::unordered_set<JobId> in_flight_;

	std::mutex results_mu_;
	std::queue<JobResult> results_;
};

template<typename T>
PostStatus WorkerManager::post_job(std::unique_ptr<T> params,
	JobReturn (*fn)(T&, JobId))
{
	if (closed_.load(std::memory_order_acquire) || !params) {
		return {false, 0};
	}
	T* raw = params.release();
	JobItem job;
	const JobId id = next_id_.fetch_add(1, std::memory_order_relaxed);
	job.id = id;
	job.params = JobItem::ParamsPtr(raw, [](void* p) {
		delete static_cast<T*>(p);
	});
	job.work = [fn](void* p, JobId job_id) {
		return fn(*static_cast<T*>(p), job_id);
	};
	{
		std::lock_guard<std::mutex> lock(jobs_mu_);
		jobs_.push(std::move(job));
	}
	jobs_cv_.notify_one();
	return {true, id};
}

template<typename T, typename F>
bool WorkerManager::post_result(std::unique_ptr<T> payload, F fn)
{
	if (closed_.load(std::memory_order_acquire) || !payload) {
		return false;
	}
	T* raw = payload.release();
	JobResult result;
	result.job_id = current_job_id_;
	result.payload = JobResult::PayloadPtr(raw, [](void* p) {
		delete static_cast<T*>(p);
	});
	result.to_lua = [fn = std::move(fn)](lua_State* L, void* p) {
		fn(L, *static_cast<T*>(p));
	};
	{
		std::lock_guard<std::mutex> lock(results_mu_);
		results_.push(std::move(result));
	}
	return true;
}

// Module table must be at stack top. Adds this manager's Lua fields.
void register_worker(lua_State* L);

} // namespace cpp
