-- Native worker poll loop.

cpathfind.job_callbacks = cpathfind.job_callbacks or {}
local JOBS = cpathfind.job_callbacks -- Localize.

function cpathfind.poll()
	local E = cpathfind.native
	if not E then
		return {need_blocks = {}, results = {}}
	end
	return E.poll()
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

function cpathfind.globalstep_poll()
	-- We have to poll to get async results from the C++ binary.
	-- This involves locking a mutex. Cheap unless there is lots of contention.
	local batch = cpathfind.poll()
	for _, region in ipairs(batch.need_blocks or {}) do
		local vm = minetest.get_voxel_manip()
		vm:read_from_map(region.minp, region.maxp)
		cpathfind.push_blocks(vm)
	end
	for _, r in ipairs(batch.results or {}) do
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
