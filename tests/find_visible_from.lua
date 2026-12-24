-- Operator smoke test for cpathfind.find_visible_from.

local chat_msg = cpathfind.test_chat

local function callback(result, pname, stats)
	chat_msg(pname, "find_visible_from " .. cpathfind.format_stats(stats or {}))
	if not result then
		chat_msg(pname, "find_visible_from error "
			.. tostring((stats or {}).error))
		return
	end
	if result.positions and #result.positions > 0 then
		cpathfind.highlight_path(result.positions, pname)
	end
	chat_msg(pname, ("positions %d names %s candidates %s"):format(
		#(result.positions or {}),
		result.names and #result.names or "-",
		tostring((stats or {}).candidates)))
	if result.names and result.names[1] then
		chat_msg(pname, "first name " .. result.names[1])
	end
end

if not cpathfind.find_visible_from_test then
	cpathfind.find_visible_from_test = true

	minetest.register_chatcommand("cpathfind_find_visible_from", {
		params = "[radius] [faces] [nodenames...]",
		description = "Find named nodes in a cube that can see you (native worker).",
		privs = {server = true},
		func = function(name, param)
			local player = minetest.get_player_by_name(name)
			if not player then
				return false, "player is not connected"
			end
			local radius = 8
			local names = {}
			local got_radius = false
			local face_rays = false
			for token in (param or ""):gmatch("%S+") do
				if token == "faces" then
					face_rays = true
				else
					local n = tonumber(token)
					if n and not got_radius then
						radius = math.floor(n)
						got_radius = true
					else
						names[#names + 1] = token
					end
				end
			end
			if radius < 0 then
				radius = 0
			elseif radius > 32 then
				radius = 32
			end
			if #names == 0 then
				names = {"air"}
			end
			local pos = vector.round(player:get_pos())
			local eye = player:get_pos()
			eye.y = eye.y + 1.5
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
			local job_id, err = cpathfind.find_visible_from({
				minp = minp,
				maxp = maxp,
				nodenames = names,
				target = eye,
				want_names = true,
				face_rays = face_rays,
			}, callback, name)
			if not job_id then
				return false, err or "cpathfind: worker unavailable."
			end
			return true, ("Test queued: job " .. job_id)
		end,
	})
end
