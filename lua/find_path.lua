-- High-level non-blocking find_path. Client callback sees a result
-- table (or nil). Parks and resume stay inside this mod.

local function offset_path_xz(path, dx)
	for i = 1, #path do
		local p = path[i]
		p.x = p.x + dx
		p.z = p.z + dx
	end
end

local function find_path_callback(status, params)
	local resume = params.resume
	if cpathfind.finish_or_resume(status, resume) then
		return
	end
	local finisher = params.finisher
	local userdata = params.userdata
	if status.path and #status.path > 0 then
		local dx = params.dx
		if dx then
			-- We apply of path offset here because the library only handles integers.
			-- This was a design decision to keep it simple.
			offset_path_xz(status.path, dx)
		end
		finisher({ path = status.path }, userdata, status.stats)
	else
		finisher(nil, userdata, status.stats)
	end
end

-- Client docs: mods/cpathfind/API.md (`cpathfind.find_path`).

function cpathfind.find_path(args, finisher, userdata)
	if not cpathfind.native then
		return nil, "cpathfind: not loaded"
	end
	if type(args) ~= "table" then
		return nil, "cpathfind: expected argument table"
	end
	if type(finisher) ~= "function" then
		return nil, "cpathfind: expected callback"
	end

	local algo = args.algorithm
	local post
	local resume
	if algo == "A*" then
		post = cpathfind.begin_astar
		resume = cpathfind.resume_astar
	elseif algo == "Dijkstra" then
		post = cpathfind.begin_dijkstra
		resume = cpathfind.resume_dijkstra
	elseif algo == "Bidirectional A*" then
		post = cpathfind.begin_biastar
		resume = cpathfind.resume_biastar
	else
		return nil, "cpathfind: unknown algorithm"
	end

	local centerline = args.centerline
	if centerline ~= nil and type(centerline) ~= "boolean" then
		return nil, "cpathfind: expected centerline"
	end
	local dx
	if centerline then
		local xz = args.path_xz
		if xz and xz > 1 then
			dx = (xz - 1) / 2
		end
	end

	local opts = table.copy(args)
	opts.algorithm = nil
	opts.centerline = nil

	return post(opts, find_path_callback, {
		finisher = finisher,
		userdata = userdata,
		resume = resume,
		dx = dx,
	})
end
