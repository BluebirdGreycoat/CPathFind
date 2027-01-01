function cpathfind.begin_bulk_raycast(opts, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.begin_bulk_raycast(opts)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

-- Client callback sees the final envelope table, or nil on API misuse.
local function bulk_raycast_callback(status, params)
	local stats = status.stats
	if stats and stats.error then
		params.finisher(nil, params.userdata, stats)
		return
	end
	local result = {
		distances = status.distances or {},
	}
	if status.cids then
		result.cids = status.cids
	end
	params.finisher(result, params.userdata, stats)
end

-- Client docs: mods/cpathfind/API.md (`cpathfind.bulk_raycast`).

function cpathfind.bulk_raycast(args, finisher, userdata)
	if not cpathfind.native then
		return nil, "cpathfind: not loaded"
	end
	if type(args) ~= "table" then
		return nil, "cpathfind: expected argument table"
	end
	if type(finisher) ~= "function" then
		return nil, "cpathfind: expected callback"
	end

	return cpathfind.begin_bulk_raycast(args, bulk_raycast_callback, {
		finisher = finisher,
		userdata = userdata,
	})
end
