-- Operator smoke test for cpathfind.bulk_raycast.

local chat_msg = cpathfind.test_chat

local function callback(result, pname, stats)
	chat_msg(pname, "bulk_raycast " .. cpathfind.format_stats(stats or {}))
	if not result then
		chat_msg(pname, "bulk_raycast error "
			.. tostring((stats or {}).error))
		return
	end
	local n = #(result.distances or {})
	local hits = 0
	for i = 1, n do
		if result.distances[i] >= 0 then
			hits = hits + 1
		end
	end
	chat_msg(pname, ("rays %d hits %d"):format(n, hits))
	if n > 0 then
		chat_msg(pname, "first d " .. tostring(result.distances[1]))
	end
end

if not cpathfind.bulk_raycast_test then
	cpathfind.bulk_raycast_test = true

	minetest.register_chatcommand("cpathfind_bulk_raycast", {
		params = "[distance] [count]",
		description = "Bulk-raycast from your eye along look (native worker).",
		privs = {server = true},
		func = function(name, param)
			local player = minetest.get_player_by_name(name)
			if not player then
				return false, "player is not connected"
			end
			local distance = 64
			local count = 1
			local nums = {}
			for token in (param or ""):gmatch("%S+") do
				local n = tonumber(token)
				if n then
					nums[#nums + 1] = n
				end
			end
			if nums[1] then
				distance = nums[1]
			end
			if nums[2] then
				count = math.floor(nums[2])
			end
			if distance <= 0 then
				distance = 1
			elseif distance > 256 then
				distance = 256
			end
			if count < 1 then
				count = 1
			elseif count > 32 then
				count = 32
			end
			local eye = player:get_pos()
			eye.y = eye.y + 1.5
			local look = player:get_look_dir()
			local rays = {}
			for _ = 1, count do
				rays[#rays + 1] = eye.x
				rays[#rays + 1] = eye.y
				rays[#rays + 1] = eye.z
				rays[#rays + 1] = look.x
				rays[#rays + 1] = look.y
				rays[#rays + 1] = look.z
			end
			local job_id, err = cpathfind.bulk_raycast({
				rays = rays,
				distance = distance,
			}, callback, name)
			if not job_id then
				return false, err or "cpathfind: worker unavailable."
			end
			return true, ("Test queued: job " .. job_id)
		end,
	})
end
