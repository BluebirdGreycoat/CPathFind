
local MESSAGE_PREFIX = "CPathFind: %s"

-- Test chat helper. The "# Server: " prefix lives here so other test
-- leaves do not repeat it. Each test module localizes cpathfind.test_chat
-- before use.
function cpathfind.test_chat(pname, msg)
	minetest.chat_send_player(pname, (MESSAGE_PREFIX):format(msg))
end

-- Helper for the test tools. Paths cannot start or end inside walkable nodes,
-- while the test tools only punch walkable nodes. This helper gives us the
-- (assumed) air node above so we use that as start or goal position.
function cpathfind.waypoint_from_under(under)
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

function cpathfind.chat_pos(pname, label, p)
	cpathfind.test_chat(pname, ("%s (%d, %d, %d)"):format(label, p.x, p.y, p.z))
end

function cpathfind.format_stats(g)
	local t = {}
	for k, v in pairs(g) do
		t[#t + 1] = {name=k, value=v}
	end
	table.sort(t, function(a, b)
		return a.name < b.name
	end)
	local s = ""
	local c = false
	local y = ""
	for k, v in ipairs(t) do
		if c then y = " " end
		s = s .. ("%s%s=%s"):format(y, tostring(v.name), tostring(v.value))
		c = true
	end
	return s
end
