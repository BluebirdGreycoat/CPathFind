-- Operator smoke test for cpathfind.find_nodes_in_area.

local chat_msg = cpathfind.test_chat

local function format_counts(t)
	local parts = {}
	for k, v in pairs(t) do
		parts[#parts + 1] = {name = k, value = v}
	end
	table.sort(parts, function(a, b)
		return a.name < b.name
	end)
	local s = ""
	for i, kv in ipairs(parts) do
		if i > 1 then
			s = s .. " "
		end
		s = s .. ("%s=%s"):format(tostring(kv.name), tostring(kv.value))
	end
	return s
end

local function callback(result, pname, stats)
	chat_msg(pname, "find_nodes " .. cpathfind.format_stats(stats or {}))
	chat_msg(pname, "node_counts " .. format_counts(result.node_counts or {}))
	chat_msg(pname, "group_counts " .. format_counts(result.group_counts or {}))
	local npos = 0
	for _, list in pairs(result.node_positions or {}) do
		npos = npos + #list
	end
	chat_msg(pname, ("node_positions %d"):format(npos))
end

if not cpathfind.find_nodes_test then
	cpathfind.find_nodes_test = true

	minetest.register_chatcommand("cpathfind_find_nodes", {
		params = "[radius] [nodenames...]",
		description = "Find nodes in a cube around you (native worker).",
		privs = {server = true},
		func = function(name, param)
			local player = minetest.get_player_by_name(name)
			if not player then
				return false, "player is not connected"
			end
			local radius = 8
			local names = {}
			local saw_radius = false
			for token in (param or ""):gmatch("%S+") do
				local n = tonumber(token)
				if not saw_radius and n then
					radius = math.floor(n)
					saw_radius = true
				else
					names[#names + 1] = token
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
			local job_id, err = cpathfind.find_nodes_in_area({
				minp = minp,
				maxp = maxp,
				nodenames = names,
			}, callback, name)
			if not job_id then
				return false, err or "cpathfind: worker unavailable."
			end
			return true, ("Test queued: job " .. job_id)
		end,
	})
end
