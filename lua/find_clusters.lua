function cpathfind.begin_find_clusters(opts, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.begin_find_clusters(opts)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

-- Parks and resume stay inside this mod. Client callback sees the
-- final result table, or nil on API misuse. Pass native tables through
-- so cluster member {x,y,z} aliases result.positions.
local function find_clusters_callback(status, params)
	if cpathfind.finish_or_resume(status) then
		return
	end
	local stats = status.stats
	if stats and stats.error then
		params.finisher(nil, params.userdata, stats)
		return
	end
	local result = {
		clusters = status.clusters or {},
	}
	if status.positions then
		result.positions = status.positions
	end
	params.finisher(result, params.userdata, stats)
end

-- Client docs: mods/cpathfind/API.md (`cpathfind.find_clusters`).

function cpathfind.find_clusters(args, finisher, userdata)
	if not cpathfind.native then
		return nil, "cpathfind: not loaded"
	end
	if type(args) ~= "table" then
		return nil, "cpathfind: expected argument table"
	end
	if type(finisher) ~= "function" then
		return nil, "cpathfind: expected callback"
	end

	return cpathfind.begin_find_clusters(args, find_clusters_callback, {
		finisher = finisher,
		userdata = userdata,
	})
end
