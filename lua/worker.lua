-- Native worker poll loop.

cpathfind.job_callbacks = cpathfind.job_callbacks or {}
local JOBS = cpathfind.job_callbacks -- Localize.

function cpathfind.poll_results()
	local E = cpathfind.native
	if not E then
		return {}
	end
	return E.poll_results()
end

function cpathfind.resume_job(job_id)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	return E.resume_job(job_id)
end

function cpathfind.record_job_callback(job_id, on_done, userdata)
	if not job_id or type(on_done) ~= "function" then
		return
	end
	JOBS[job_id] = {func=on_done, user=userdata}
end

-- TODO: parked jobs in this drain each load need_blocks from their own
-- callback via finish_or_resume, so two jobs that miss the same mapblock
-- VoxelManip it twice. This loop is the only place that has the whole
-- batch and can call read_from_map. We could union need_blocks here,
-- load once, then let finish_or_resume skip the load and only resume,
-- if duplicate ingest is ever a bottleneck. The library cannot fetch:
-- there is no C API for the engine map, and WorkerManager must not
-- parse result payloads.
function cpathfind.globalstep_poll()
	-- We have to poll to get async results from the C++ binary.
	-- This involves locking a mutex. Cheap unless there is lots of contention.
	-- Each result table includes the ID of the job that it came from.
	local results = cpathfind.poll_results()
	for _, r in ipairs(results) do
		local J = JOBS[r.id]
		local fn = J.func
		local userdata = J.user
		if not r.suspended then
			JOBS[r.id] = nil
		end
		if fn then
			fn(r, userdata)
		end
	end
end
