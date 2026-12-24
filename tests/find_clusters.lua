-- Operator smoke test for cpathfind.find_clusters.

local chat_msg = cpathfind.test_chat

local function callback(result, pname, stats)
	chat_msg(pname, "find_clusters " .. cpathfind.format_stats(stats or {}))
	if not result then
		chat_msg(pname, "find_clusters error " .. tostring((stats or {}).error))
		return
	end
	local npos = #(result.positions or {})
	local ncl = #(result.clusters or {})
	chat_msg(pname, ("positions %d clusters %d"):format(npos, ncl))
	local show = math.min(ncl, 8)
	for i = 1, show do
		local c = result.clusters[i]
		local cen = c.centroid or {}
		chat_msg(pname, ("cluster %d count=%s centroid=%s,%s,%s"):format(
			i, tostring(c.count),
			tostring(cen.x), tostring(cen.y), tostring(cen.z)))
	end
	if ncl > show then
		chat_msg(pname, ("... %d more"):format(ncl - show))
	end
end

if not cpathfind.find_clusters_test then
	cpathfind.find_clusters_test = true

	minetest.register_chatcommand("cpathfind_find_clusters", {
		params = "[radius] [min_size] [max_size] [nodenames...]",
		description = "Find 6-dir node clusters in a cube around you (native worker).",
		privs = {server = true},
		func = function(name, param)
			local player = minetest.get_player_by_name(name)
			if not player then
				return false, "player is not connected"
			end
			local radius = 8
			local min_size = 1
			local max_size
			local names = {}
			local nums = 0
			for token in (param or ""):gmatch("%S+") do
				local n = tonumber(token)
				if n and nums < 3 then
					nums = nums + 1
					if nums == 1 then
						radius = math.floor(n)
					elseif nums == 2 then
						min_size = math.floor(n)
					else
						max_size = math.floor(n)
					end
				else
					names[#names + 1] = token
				end
			end
			if radius < 0 then
				radius = 0
			elseif radius > 32 then
				radius = 32
			end
			if min_size < 1 then
				min_size = 1
			end
			if max_size and max_size < 1 then
				max_size = 1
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
			local job_id, err = cpathfind.find_clusters({
				minp = minp,
				maxp = maxp,
				nodenames = names,
				min_size = min_size,
				max_size = max_size,
			}, callback, name)
			if not job_id then
				return false, err or "cpathfind: worker unavailable."
			end
			return true, ("Test queued: job " .. job_id)
		end,
	})
end
