function cpathfind.begin_find_walkable_surfaces(opts, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.begin_find_walkable_surfaces(opts)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

-- Parks and resume stay inside this mod. Client callback sees the
-- final envelope table, or nil on API misuse.
local function walkable_surfaces_callback(status, params)
	if cpathfind.finish_or_resume(status) then
		return
	end
	local stats = status.stats
	if stats and stats.error then
		params.finisher(nil, params.userdata, stats)
		return
	end
	params.finisher({
		positions = status.positions or {},
	}, params.userdata, stats)
end

-- Client docs: mods/cpathfind/API.md (`cpathfind.find_walkable_surfaces`).

function cpathfind.find_walkable_surfaces(args, finisher, userdata)
	if not cpathfind.native then
		return nil, "cpathfind: not loaded"
	end
	if type(args) ~= "table" then
		return nil, "cpathfind: expected argument table"
	end
	if type(finisher) ~= "function" then
		return nil, "cpathfind: expected callback"
	end

	return cpathfind.begin_find_walkable_surfaces(args,
		walkable_surfaces_callback, {
			finisher = finisher,
			userdata = userdata,
		})
end
