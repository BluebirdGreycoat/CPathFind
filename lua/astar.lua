function cpathfind.begin_astar(opts, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.begin_astar(opts)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

function cpathfind.resume_astar(job_id)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	return E.resume_astar(job_id)
end
