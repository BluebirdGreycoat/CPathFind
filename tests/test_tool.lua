local chat_msg = cpathfind.test_chat

local function waypoint_from_under(under)
	local node = minetest.get_node(under)
	local def = minetest.registered_nodes[node.name]
	if def and def.walkable then
		return {
			x = under.x,
			y = under.y + 1,
			z = under.z,
		}
	end
	return under
end

local function chat_pos(pname, label, p)
	chat_msg(pname, ("%s (%d, %d, %d)"):format(label, p.x, p.y, p.z))
end

local function format_stats(s)
	if not s then
		return ""
	end
	return ("open=%d closed=%d heap=%d mapblocks=%d expansions=%d parks=%d need=%d path_len=%d ms=%d work_ms=%d hits=%d misses=%d cache_hits=%d cache_misses=%d last_hits=%d"):format(
		s.open or 0, s.closed or 0, s.heap or 0, s.mapblocks or 0,
		s.expansions or 0, s.parks or 0, s.need or 0, s.path_len or 0,
		s.ms or 0, s.work_ms or 0, s.hits or 0, s.misses or 0,
		s.cache_hits or 0, s.cache_misses or 0, s.last_hits or 0)
end

local function find_path_callback(result, params, stats)
	if type(params) ~= "table" then return end
	if type(params.pname) ~= "string" then return end
	local pname = params.pname
	if type(stats) == "table" then
		chat_msg(pname, ("Path results: %s"):format(format_stats(stats)))
	end
	if result then
		local path = result.path
		chat_msg(pname, "Found path: length " .. #path)
		cpathfind.highlight_path(path, pname)
		return
	end
	chat_msg(pname, "A* failed to find path.")
end

function cpathfind.test_tool_on_use(itemstack, user, pointed_thing)
	if not user or not user:is_player() then
		return
	end
	if not minetest.check_player_privs(user, {server = true}) then
		return
	end
	if pointed_thing.type ~= "node" or not pointed_thing.under then
		return
	end

	local pname = user:get_player_name()
	local goal = waypoint_from_under(pointed_thing.under)
	local meta = itemstack:get_meta()
	local start_s = meta:get_string("start")
	if start_s == "" then
		meta:set_string("start", minetest.pos_to_string(goal))
		chat_pos(pname, "A* start", goal)
		return itemstack
	end

	local start = minetest.string_to_pos(start_s)
	meta:set_string("start", "")
	if not start then
		chat_msg(pname, "A* start was invalid; punch start again.")
		return itemstack
	end

	chat_pos(pname, "A* goal", goal)

	local job_id, err = cpathfind.find_path({
		start = start,
		goal = goal,
		algorithm = "Bidirectional A*",
		heuristic_weight = 2,
		diagonal_paths = true,
		heuristic = "Distance",
		step_cost = "Euclidean",

		-- Just a sampling of the options available:
		--[[
		heuristic = "Distance",
		step_cost = "Euclidean",
		heuristic_weight = 1.5,
		max_jump = 1,
		max_drop = 3,
		path_height = 2,
		diagonal_paths = true,
		closed_diagonals = true,
		closed_verticals = true,
		flying_paths = false,
		enable_climbing = true,
		path_xz = 1,
		jump_climb = true,
		jump_drop = true,
		centerline = true,
		pass_doors = true,
		--]]
	}, find_path_callback, {pname=pname})

	if not job_id then
		chat_msg(pname, (err or "cpathfind: worker unavailable."))
		return itemstack
	end
	chat_msg(pname, "A* job " .. job_id)
	return itemstack
end

if not cpathfind.test_tool then
	cpathfind.test_tool = true

	minetest.register_tool("cpathfind:test_tool", {
		description = "Generic Path Test Tool (Punch Start, Then Goal)",
		inventory_image = "air.png",
		range = 20,
		on_use = function(...)
			return cpathfind.test_tool_on_use(...)
		end,
	})
end
