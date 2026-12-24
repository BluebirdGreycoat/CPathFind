extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "worker.hpp"
#include "l_utils.hpp"
#include "macro_common.hpp"

#include <chrono>

namespace cpp {

thread_local JobId WorkerManager::current_job_id_ = 0;
thread_local JobItem* WorkerManager::current_job_ = nullptr;

WorkerManager& WorkerManager::instance()
{
	static WorkerManager manager;
	return manager;
}

bool WorkerManager::closed() const
{
	return closed_.load(std::memory_order_acquire);
}

void WorkerManager::start(std::size_t thread_count)
{
	bool expected = false;
	if (!started_.compare_exchange_strong(expected, true)) {
		return;
	}
	if (thread_count == 0) {
		thread_count = kWorkerThreadCount;
	}
	thread_count_ = thread_count;
	closed_.store(false, std::memory_order_release);
	threads_.reserve(thread_count_);
	for (std::size_t i = 0; i < thread_count_; ++i) {
		threads_.emplace_back([this] { loop(); });
	}
}

// Session teardown.
//
// Why: Host Game leave calls shutdown without unmapping the .so. The
// Meyer singleton stays; started_ must go false so a later initialize
// can spawn threads. Leftover results_ would be drained into a new Lua
// JOBS table.
//
// What: closed_ stays true until start(). After join, drop queues,
// reset next_id_, then store started_ false.
//
// How: Lua start/stop run on the server thread; stop() is blocked in
// join so they cannot overlap. Workers drain jobs_ until empty then
// exit; parked jobs are dropped with no result.
void WorkerManager::stop()
{
	closed_.store(true, std::memory_order_release);
	jobs_cv_.notify_all();
	for (std::thread& thread : threads_) {
		if (thread.joinable()) {
			thread.join();
		}
	}
	threads_.clear();
	{
		std::lock_guard<std::mutex> lock(jobs_mu_);
		parked_.clear();
		pending_resume_.clear();
		in_flight_.clear();
		jobs_ = {};
	}
	{
		std::lock_guard<std::mutex> lock(results_mu_);
		results_ = {};
	}
	next_id_.store(1, std::memory_order_relaxed);
	started_.store(false, std::memory_order_release);
}

void WorkerManager::loop()
{
	for (;;) {
		JobItem job;
		{
			std::unique_lock<std::mutex> lock(jobs_mu_);
			jobs_cv_.wait(lock, [this] {
				return closed_.load(std::memory_order_acquire)
					|| !jobs_.empty();
			});
			if (closed_.load(std::memory_order_acquire) && jobs_.empty()) {
				return;
			}
			if (jobs_.empty()) {
				continue;
			}
			job = std::move(jobs_.front());
			jobs_.pop();
			in_flight_.insert(job.id);
		}
		JobReturn jr;
		if (job.work) {
			current_job_id_ = job.id;
			current_job_ = &job;
			job.runtime.slice_start = std::chrono::steady_clock::now();
			jr = job.work(job.params.get(), job.id);
			job.runtime.work_acc += std::chrono::duration_cast<
				std::chrono::milliseconds>(
				std::chrono::steady_clock::now()
					- job.runtime.slice_start);
			current_job_ = nullptr;
			current_job_id_ = 0;
		}
		settle_after_work(std::move(job), jr);
	}
}

// Requeue a parked job, or remember the resume if work() has not parked
// yet.
//
// Why: post_result runs mid-work(), so Lua can poll and call resume_job
// in the same globalstep before settle_after_work parks. That is allowed.
// A parked_-only lookup would miss and fail.
//
// What: Under jobs_mu_: parked_ requeues; in_flight_ records the id in
// pending_resume_ (a second in-flight resume of the same slice fails);
// otherwise fail (finished, unknown, or still queued). closed_ or id 0
// fail before the lock.
//
// How: in_flight_ is set before work() and erased only at the end of
// settle_after_work, still under this lock, so a park payload from this
// slice cannot be visible while the id is in neither set. Combinations:
// resume-then-park fills pending_resume_ and settle requeues; park-then-
// resume hits parked_; resume concurrent with settle is one lock winner
// (mailbox or parked_, never a gap). A pending id is dropped if the
// slice does not suspend. See settle_after_work.
PostStatus WorkerManager::resume_job(JobId id)
{
	if (closed_.load(std::memory_order_acquire) || id == 0) {
		return {false, id};
	}
	{
		std::lock_guard<std::mutex> lock(jobs_mu_);
		if (auto parked = parked_.find(id); parked != parked_.end()) {
			JobItem job = std::move(parked->second);
			parked_.erase(parked);
			jobs_.push(std::move(job));
			jobs_cv_.notify_one();
			return {true, id};
		}
		if (in_flight_.contains(id)) {
			if (pending_resume_.contains(id)) {
				return {false, id};
			}
			pending_resume_.insert(id);
			return {true, id};
		}
	}
	return {false, id};
}

// Resume-race mailbox.
//
// Why: Lua can poll a need-data result and call resume_job before this
// thread has parked the JobItem. That is allowed (Lua may delay, or it
// may fulfill in the same globalstep). A resume that only looked in
// parked_ would miss and fail.
//
// What: After work() returns, either drop the job, park it until a later
// resume_job, or requeue immediately if resume_job already ran.
//
// How: in_flight_ holds ids currently in work() on any pool thread, so
// resume_job records the id in pending_resume_ instead of failing. This
// helper, under jobs_mu_, consumes that id or parks, then erases only this
// job's in_flight_ entry. closed_ or !suspend drops the job (in-flight
// post_result is a no-op once the worker is shut down).
void WorkerManager::settle_after_work(JobItem job, JobReturn jr)
{
	std::lock_guard<std::mutex> lock(jobs_mu_);
	const bool closed = closed_.load(std::memory_order_acquire);
	if (closed || !jr.suspend) {
		pending_resume_.erase(job.id);
	} else {
		++job.runtime.parks;
		if (pending_resume_.erase(job.id)) {
			jobs_.push(std::move(job));
			jobs_cv_.notify_one();
		} else {
			parked_.emplace(job.id, std::move(job));
		}
	}
	in_flight_.erase(job.id);
}

void WorkerManager::fill_worker_stats(StatsTable& t)
{
	if (!current_job_) {
		return;
	}
	using std::chrono::duration_cast;
	using std::chrono::milliseconds;
	using std::chrono::steady_clock;
	const auto now = steady_clock::now();
	const JobRuntime& rt = current_job_->runtime;
	t.set("ms", static_cast<std::uint32_t>(
		duration_cast<milliseconds>(now - rt.posted).count()));
	t.set("work_ms", static_cast<std::uint32_t>(
		(rt.work_acc + duration_cast<milliseconds>(
			now - rt.slice_start)).count()));
	t.set("parks", rt.parks);
}

bool post_job_result(std::unique_ptr<JobResult> payload)
{
	return WorkerManager::instance().post_result(std::move(payload));
}

namespace detail {

void to_lua(lua_State* L, const JobResult& r)
{
	r.stats.to_lua(L);
}

JobId job_id(const JobResult& r)
{
	return r.job_id;
}

void set_job_id(JobResult& r, JobId id)
{
	r.job_id = id;
}

StatsTable& stats(JobResult& r)
{
	return r.stats;
}

} // namespace detail

bool WorkerManager::post_result(std::unique_ptr<JobResult> payload)
{
	if (closed_.load(std::memory_order_acquire) || !payload) {
		return false;
	}
	detail::set_job_id(*payload, current_job_id_);
	fill_worker_stats(detail::stats(*payload));
	collect_stats(detail::stats(*payload));
	{
		std::lock_guard<std::mutex> lock(results_mu_);
		results_.push(std::move(payload));
	}
	return true;
}

std::vector<std::unique_ptr<JobResult>> WorkerManager::drain_results()
{
	std::vector<std::unique_ptr<JobResult>> out;
	std::lock_guard<std::mutex> lock(results_mu_);
	out.reserve(results_.size());
	while (!results_.empty()) {
		out.push_back(std::move(results_.front()));
		results_.pop();
	}
	return out;
}

extern "C" {

static int l_resume_job(lua_State* L)
{
	using namespace lua;
	CPATHFIND_LIBRARY_CHECK(L);

	const JobId id = static_cast<JobId>(luaL_checknumber(L, 1));
	const PostStatus st = WorkerManager::instance().resume_job(id);
	return push_job_id(L, st.success, st.job_id, LERR_FAILED_TO_RESUME);
}

} // extern "C"

void register_worker(lua_State* L)
{
	using namespace lua;
	set_cfunction(L, "resume_job", l_resume_job);
}

} // namespace cpp
