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

local function format_stats(r)
	local s = r.stats
	if not s then
		return ""
	end
	return ("open=%d closed=%d heap=%d mapblocks=%d expansions=%d parks=%d need=%d path_len=%d ms=%d work_ms=%d hits=%d misses=%d cache_hits=%d cache_misses=%d last_hits=%d heuristic=%s weight=%s side_pick=%s"):format(
		s.open or 0, s.closed or 0, s.heap or 0, s.mapblocks or 0,
		s.expansions or 0, s.parks or 0, s.need or 0, s.path_len or 0,
		s.ms or 0, s.work_ms or 0, s.hits or 0, s.misses or 0,
		s.cache_hits or 0, s.cache_misses or 0, s.last_hits or 0,
		r.heuristic or "Default", tostring(r.heuristic_weight or 1),
		r.side_pick or "Cardinality")
end

-- on_done owns resume. The worker globalstep must not.
-- This is a test function used only by the test tool.
local function on_result(r, pname)
	if pname then
		chat_msg(pname, ("BiA* job %s: %s"):format(
			tostring(r.id), format_stats(r)))
	end
	if cpathfind.finish_or_resume(r, cpathfind.resume_biastar) then
		return
	end
	if r.path and #r.path > 0 then
		cpathfind.highlight_path(r.path, pname)
		return
	end
	if pname and r.fail and r.fail ~= "" then
		chat_msg(pname, r.fail)
	end
end

function cpathfind.biastar_tool_on_use(itemstack, user, pointed_thing)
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
		chat_pos(pname, "BiA* start", goal)
		return itemstack
	end

	local start = minetest.string_to_pos(start_s)
	meta:set_string("start", "")
	if not start then
		chat_msg(pname, "BiA* start was invalid; punch start again.")
		return itemstack
	end

	chat_pos(pname, "BiA* goal", goal)
	local job_id, err = cpathfind.begin_biastar({
		start = start,
		goal = goal,
	}, function(r)
		on_result(r, pname)
	end)
	if not job_id then
		chat_msg(pname, err or "cpathfind: worker unavailable.")
		return itemstack
	end
	chat_msg(pname, "BiA* job " .. job_id)
	return itemstack
end

if not cpathfind.biastar_tool then
	cpathfind.biastar_tool = true

	minetest.register_tool("cpathfind:biastar", {
		description = "Bidirectional A* Path Test Tool (Punch Start, Then Goal)",
		inventory_image = "bubble.png",
		on_use = function(...)
			return cpathfind.biastar_tool_on_use(...)
		end,
	})
end
