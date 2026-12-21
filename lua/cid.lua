-- This file loads all content IDs after all mods are loaded, and passes
-- a definition table for each one to the C++ binary for internal use.

local function in_group(def, group)
	local g = (def.groups or {})[group]
	if g and g > 0 then return true end
	return false
end

local function info_from_def(def, name)
	def = def or {}
	local liqd_t = def.liquidtype -- Liquid T.

	local cdef = {
		name = name or "",
		groups = def.groups or {},
		walkable = not not def.walkable,
		climbable = not not def.climbable,
		hurt = (def.damage_per_second or 0) > 0,
		liquid = (liqd_t ~= nil and liqd_t ~= "none") or in_group(def, "liquid"),
		corner_entry = true,
	}

	if in_group(def, "door") or in_group(def, "door_hidden") then
		cdef.door = true
		cdef.corner_entry = false
	end
	if in_group(def, "trapdoor") then
		-- Trapdoors might be in group "door" so we must remove the flag.
		-- We must not lie to the C++ by telling the binary they're the same.
		cdef.door = false
		cdef.trapdoor = true
	end
	-- Mobs never use locked doors (but keep `corner_entry=false`).
	if def.protected then
		cdef.door = false
		cdef.trapdoor = false
	end

	return cdef
end

local function build_cid_info()
	local info = {}
	local registered = minetest.registered_nodes
	if not registered then
		return info
	end
	for name, def in pairs(registered) do
		local cid = minetest.get_content_id(name)
		-- See load_cid_info: Lua 1-based key, engine cid is key - 1.
		info[cid + 1] = info_from_def(def, name)
	end
	local unknown = minetest.CONTENT_UNKNOWN
	if unknown ~= nil and info[unknown + 1] == nil then
		local name = minetest.get_name_from_content_id
			and minetest.get_name_from_content_id(unknown)
		local def = name and registered[name]
		if def then
			info[unknown + 1] = info_from_def(def, name)
		else
			info[unknown + 1] = info_from_def({ walkable = true }, name or "unknown")
		end
	end
	return info
end

-- `info` is keyed by content_id + 1: engine CIDs are 0-based, Lua array
-- slots start at 1, so CID 0 is info[1]. Native load_cid_info subtracts 1.
-- Do not key by raw cid (0 is not a Lua array index). cid_info(cid) still
-- takes the engine content id.
local function load_cid_info(info)
	local native = cpathfind.native
	if not native then
		return nil, "cpathfind: not loaded"
	end
	return native.load_cid_info(info)
end

if not cpathfind.cid_info_hook then
	cpathfind.cid_info_hook = true
	minetest.register_on_mods_loaded(function()
		load_cid_info(build_cid_info())
	end)
end
