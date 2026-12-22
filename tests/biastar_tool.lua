local chat_msg = cpathfind.test_chat
local waypoint_from_under = cpathfind.waypoint_from_under
local chat_pos = cpathfind.chat_pos
local format_stats = cpathfind.format_stats

-- on_done owns resume. The worker globalstep must not.
-- This is a test function used only by the test tool.
local function on_result(r, pname)
	if pname and r.stats then
		chat_msg(pname, ("BiA* job %s: %s"):format(
			tostring(r.id), format_stats(r.stats)))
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

function cpathfind._biastar_tool(itemstack, user, pointed_thing)
	if not user or not user:is_player() then return end
	if not minetest.check_player_privs(user, {server = true}) then return end
	if pointed_thing.type ~= "node" or not pointed_thing.under then return end

	local pname = user:get_player_name()
	local goal = waypoint_from_under(pointed_thing.under)
	local meta = itemstack:get_meta()
	local start_s = meta:get_string("start")
	if start_s == "" then
		meta:set_string("start", minetest.pos_to_string(goal))
		chat_pos(pname, "BiA* Start", goal)
		return itemstack
	end

	local start = minetest.string_to_pos(start_s)
	meta:set_string("start", "")
	if not start then
		chat_msg(pname, "BiA* start was invalid; punch start again.")
		return itemstack
	end

	chat_pos(pname, "BiA* Goal", goal)
	local job_id, err = cpathfind.begin_biastar({
		start = start,
		goal = goal,
	}, function(r)
		on_result(r, pname)
	end)
	if not job_id then
		chat_msg(pname, err or "worker unavailable.")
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
		range = 20,
		on_use = function(...)
			return cpathfind._biastar_tool(...)
		end,
	})
end
