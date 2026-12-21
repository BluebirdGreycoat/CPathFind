-- Test chat helper. The "# Server: " prefix lives here so other test
-- leaves do not repeat it. Each test module localizes cpathfind.test_chat
-- before use.

function cpathfind.test_chat(pname, msg)
	minetest.chat_send_player(pname, ("# Server: %s"):format(msg))
end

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
