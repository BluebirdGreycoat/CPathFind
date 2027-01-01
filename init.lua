
--------------------------------------------------------------------------------
-- A library for async map operations: pathfinding, scans, raycasts, etc.
-- Author: BluebirdGreycoat
-- License: MIT
--
-- Developed in tandem with the Enyekala server, and released to the public in
-- the hope that it might prove useful; but as the line often goes: there is no
-- warranty of fitness.
--------------------------------------------------------------------------------

if not minetest.global_exists("cpathfind") then cpathfind = {} end
cpathfind.modpath = minetest.get_modpath("cpathfind")

-- Core Lua (public API wrappers). Test chat commands, tools, and PoC
-- wrappers live in tests/ so they stay out of this list.
local LEAVES = {
	"utils.lua",
	"build.lua",
	"worker.lua",
	"map.lua",
	"cid.lua",
	"dijkstra.lua",
	"astar.lua",
	"biastar.lua",
	"find_path.lua",
	"find_nodes.lua",
	"find_walkable_surfaces.lua",
	"find_clusters.lua",
	"find_visible_from.lua",
	"bulk_raycast.lua",
}
for k, v in ipairs(LEAVES) do
	dofile(cpathfind.modpath .. "/lua/" .. v)
end

-- Development tests, tools, chatcommands.
local TESTS = {
	"utils.lua",
	"echo.lua",
	"echo_coro.lua",
	"find_nodes.lua",
	"find_nodes_under_air.lua",
	"find_nodes_adjacent.lua",
	"find_walkable_surfaces.lua",
	"find_clusters.lua",
	"find_visible_from.lua",
	"bulk_raycast.lua",
	"vmanip_test.lua",
	"path_highlight.lua",
	"dijkstra_tool.lua",
	"astar_tool.lua",
	"biastar_tool.lua",
	"test_tool.lua",
}
for k, v in ipairs(TESTS) do
	dofile(cpathfind.modpath .. "/tests/" .. v)
end

if not cpathfind.registered then
	-- Engine: only from init.lua main scope, not a function or another file.
	local secenv = minetest.request_insecure_environment()
	cpathfind.load_native(secenv)

	if cpathfind.native then
		minetest.register_on_shutdown(function() cpathfind.shutdown() end)
		minetest.register_globalstep(function() cpathfind.globalstep_poll() end)
		minetest.register_on_mods_loaded(function() cpathfind.initialize() end)
	end

	-- My custom game has a `reload` mod for hot-patching.
	-- Only the `init.lua` needs to be registered.
	-- Soft hook: optional, not a hard dependency.
	if minetest.global_exists("reload") and reload.register_file then
		reload.register_file("cpathfind:core",
			cpathfind.modpath .. "/init.lua", false)
	end

	cpathfind.registered = true
end
