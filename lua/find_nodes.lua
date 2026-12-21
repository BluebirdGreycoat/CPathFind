function cpathfind.begin_find_nodes(opts, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.begin_find_nodes(opts)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

function cpathfind.resume_find_nodes(job_id)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	return E.resume_find_nodes(job_id)
end

-- Parks and resume stay inside this mod. Client callback sees the
-- final result table, or nil on API misuse.
local function find_nodes_callback(status, params)
	local resume = params.resume
	if cpathfind.finish_or_resume(status, resume) then
		return
	end
	local stats = status.stats
	if stats and stats.error then
		params.finisher(nil, params.userdata, stats)
		return
	end
	-- Pass the native tables through so result.positions[i] aliases
	-- the same {x,y,z} as result.nodes[name][j] when all_positions is on.
	local result = {
		nodes = status.nodes or {},
		groups = status.groups or {},
	}
	if status.positions then
		result.positions = status.positions
	end
	params.finisher(result, params.userdata, stats)
end

-- Client docs: mods/cpathfind/API.md (`cpathfind.find_nodes_in_area`).

function cpathfind.find_nodes_in_area(args, finisher, userdata)
	if not cpathfind.native then
		return nil, "cpathfind: not loaded"
	end
	if type(args) ~= "table" then
		return nil, "cpathfind: expected argument table"
	end
	if type(finisher) ~= "function" then
		return nil, "cpathfind: expected callback"
	end

	return cpathfind.begin_find_nodes(args, find_nodes_callback, {
		finisher = finisher,
		userdata = userdata,
		resume = cpathfind.resume_find_nodes,
	})
end

function cpathfind.begin_find_nodes_under_air(opts, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.begin_find_nodes_under_air(opts)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

function cpathfind.resume_find_nodes_under_air(job_id)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	return E.resume_find_nodes_under_air(job_id)
end

-- Client docs: mods/cpathfind/API.md (`cpathfind.find_nodes_in_area_under_air`).

function cpathfind.find_nodes_in_area_under_air(args, finisher, userdata)
	if not cpathfind.native then
		return nil, "cpathfind: not loaded"
	end
	if type(args) ~= "table" then
		return nil, "cpathfind: expected argument table"
	end
	if type(finisher) ~= "function" then
		return nil, "cpathfind: expected callback"
	end

	return cpathfind.begin_find_nodes_under_air(args, find_nodes_callback, {
		finisher = finisher,
		userdata = userdata,
		resume = cpathfind.resume_find_nodes_under_air,
	})
end

function cpathfind.begin_find_nodes_adjacent(opts, on_done, userdata)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	local job_id, err = E.begin_find_nodes_adjacent(opts)
	cpathfind.record_job_callback(job_id, on_done, userdata)
	return job_id, err
end

function cpathfind.resume_find_nodes_adjacent(job_id)
	local E = cpathfind.native
	if not E then
		return nil, "cpathfind: not loaded"
	end
	return E.resume_find_nodes_adjacent(job_id)
end

-- Client docs: mods/cpathfind/API.md (`cpathfind.find_nodes_adjacent`).

function cpathfind.find_nodes_adjacent(args, finisher, userdata)
	if not cpathfind.native then
		return nil, "cpathfind: not loaded"
	end
	if type(args) ~= "table" then
		return nil, "cpathfind: expected argument table"
	end
	if type(finisher) ~= "function" then
		return nil, "cpathfind: expected callback"
	end

	return cpathfind.begin_find_nodes_adjacent(args, find_nodes_callback, {
		finisher = finisher,
		userdata = userdata,
		resume = cpathfind.resume_find_nodes_adjacent,
	})
end
