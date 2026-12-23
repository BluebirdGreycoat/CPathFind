-- Operator smoke test for cpathfind.find_walkable_surfaces.

local chat_msg = cpathfind.test_chat

local function callback(result, pname, stats)
	chat_msg(pname, "find_walkable_surfaces " .. cpathfind.format_stats(stats or {}))
	if not result then
		chat_msg(pname, "find_walkable_surfaces error "
			.. tostring((stats or {}).error))
		return
	end
	if result.positions and #result.positions > 0 then
		cpathfind.highlight_path(result.positions, pname)
	end
	chat_msg(pname, ("positions %d"):format(#(result.positions or {})))
end

if not cpathfind.find_walkable_surfaces_test then
	cpathfind.find_walkable_surfaces_test = true

	minetest.register_chatcommand("cpathfind_find_walkable_surfaces", {
		params = "[radius] [path_height] [path_xz]",
		description = "Find walkable surfaces in a cube around you (native worker).",
		privs = {server = true},
		func = function(name, param)
			local player = minetest.get_player_by_name(name)
			if not player then
				return false, "player is not connected"
			end
			local radius = 8
			local path_height = 1
			local path_xz = 1
			local nums = {}
			for token in (param or ""):gmatch("%S+") do
				local n = tonumber(token)
				if n then
					nums[#nums + 1] = math.floor(n)
				end
			end
			if nums[1] then
				radius = nums[1]
			end
			if nums[2] then
				path_height = nums[2]
			end
			if nums[3] then
				path_xz = nums[3]
			end
			if radius < 0 then
				radius = 0
			elseif radius > 32 then
				radius = 32
			end
			local pos = vector.round(player:get_pos())
			local minp = {
				x = pos.x - radius,
				y = pos.y - radius,
				z = pos.z - radius,
			}
			local maxp = {
				x = pos.x + radius,
				y = pos.y + radius,
				z = pos.z + radius,
			}
			local job_id, err = cpathfind.find_walkable_surfaces({
				minp = minp,
				maxp = maxp,
				path_height = path_height,
				path_xz = path_xz,
			}, callback, name)
			if not job_id then
				return false, err or "cpathfind: worker unavailable."
			end
			return true, ("Test queued: job " .. job_id)
		end,
	})
end
