
-- Same idea as mobs.highlight_path: one particle per waypoint, no
-- collision, heart.png. Player-scoped; lasts 60 seconds.
function cpathfind.highlight_path(way, playername)
	if not way or #way == 0 or not playername then
		return
	end
	for _, pos in ipairs(way) do
		minetest.add_particle({
			playername = playername,
			pos = pos,
			velocity = {x = 0, y = 0, z = 0},
			acceleration = {x = 0, y = 0, z = 0},
			expirationtime = 60,
			size = 4,
			collisiondetection = false,
			vertical = false,
			texture = "heart.png",
		})
	end
end
